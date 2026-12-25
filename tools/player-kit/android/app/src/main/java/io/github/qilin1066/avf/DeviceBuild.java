package io.github.qilin1066.avf;

import android.app.ActivityManager;
import android.content.Context;
import android.os.SystemClock;
import java.io.BufferedInputStream;
import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.channels.OverlappingFileLockException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorCompletionService;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;
import java.util.stream.Collectors;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

final class DeviceBuild {
    // The CPU the app's libraries were installed for: ARM64 on a phone, x86_64 in CI's emulator
    // (the self-test APK). Everything the build compiles and links is for that CPU.
    private static final boolean X86_64 = System.getProperty("os.arch", "").contains("x86_64");
    private static final String TRIPLE = X86_64 ? "x86_64-linux-android" : "aarch64-linux-android";
    private static final String PLATFORM = TRIPLE + "33";

    private DeviceBuild() {}

    static File tool(Context context, String name) {
        return new File(context.getApplicationInfo().nativeLibraryDir, "lib" + name + ".so");
    }

    static boolean installed(Context context) { return context.getPackageName().endsWith(".device"); }

    // A game runs in a process of its own (the manifest's :game), which ends itself when the game's
    // screen closes. Before a game starts, the last game's process, should it still be ending, is
    // waited for, and ended if it lingers: a game's library is only ever loaded into a new process,
    // never beside another game's, and SDL never starts twice in one process. The wait outlasts the
    // game's own (GameActivity.EXIT_WAIT_MS), so a game ending normally isn't cut off. False if it
    // would not end.
    static boolean endGameProcess(Context context) throws InterruptedException {
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        String name = context.getPackageName() + ":game";
        long deadline = SystemClock.uptimeMillis() + GameActivity.EXIT_WAIT_MS + 3000;
        boolean ended = false;
        for (;;) {
            int pid = 0;
            List<ActivityManager.RunningAppProcessInfo> processes = manager.getRunningAppProcesses();
            if (processes != null)
                for (ActivityManager.RunningAppProcessInfo process : processes)
                    if (name.equals(process.processName)) pid = process.pid;
            if (pid == 0) return true;
            if (SystemClock.uptimeMillis() >= deadline) {
                if (ended) return false;
                android.os.Process.killProcess(pid);
                ended = true;
                deadline = SystemClock.uptimeMillis() + 3000;
            }
            Thread.sleep(50);
        }
    }

    static File log(Context context) { return new File(context.getFilesDir(), "device-build.log"); }

    // The compiler kit, the build lock and the self-test, which the games share.
    private static Path root(Context context) {
        return context.getDir("recompile", Context.MODE_PRIVATE).toPath();
    }

    // One game's build: its library and the receipt saying what it was built from.
    private static Path work(Context context, String game) {
        return root(context).resolve("games").resolve(game);
    }

    static File library(Context context, String game) { return work(context, game).resolve("libmain.so").toFile(); }

    private static String kitId(Context context) {
        return Long.toString(new File(context.getApplicationInfo().sourceDir).lastModified());
    }

    private static String inputId(Context context, String game) {
        File disc = LauncherActivity.discFile(context, game);
        return kitId(context) + ":" + disc.length() + ":" + disc.lastModified();
    }

    private static String readText(Path file) throws IOException {
        return new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
    }

    private static void writeText(Path file, String contents) throws IOException {
        Files.write(file, contents.getBytes(StandardCharsets.UTF_8));
    }

    static boolean ready(Context context, String game) {
        if (!installed(context)) return true;
        return Durable.whole(library(context, game).toPath(), work(context, game).resolve("complete"), inputId(context, game));
    }

    private static void unpack(Context context, Path kit) throws IOException {
        Path marker = kit.resolve("apk-version");
        String version = kitId(context);
        if (Files.isRegularFile(marker) && readText(marker).equals(version)) return;
        clearJob(kit);  // (an earlier version's files too, or a half-unpacked kit's)
        Files.createDirectories(kit);
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(
                context.getAssets().open("device-kit.zip")))) {
            for (ZipEntry entry = zip.getNextEntry(); entry != null; entry = zip.getNextEntry()) {
                Path output = kit.resolve(entry.getName()).normalize();
                if (!output.startsWith(kit)) throw new IOException("Invalid path in the compiler kit");
                if (entry.isDirectory()) Files.createDirectories(output);
                else {
                    Files.createDirectories(output.getParent());
                    Files.copy(zip, output, StandardCopyOption.REPLACE_EXISTING);
                }
            }
        }
        writeText(kit.resolve("compiler-id"), compilerId(context, kit));
        writeText(marker, version);
    }

    // What the compiled files depend on besides themselves: the compiler, and every header it may read,
    // by their contents (an app update that brings the same ones keeps the files).
    private static String compilerId(Context context, Path kit) throws IOException {
        List<String> parts = new ArrayList<>(List.of(ObjectCache.digest(tool(context, "qilin_clang").toPath())));
        for (String folder : List.of("include", "clang/include", "sysroot/usr/include")) {
            List<Path> headers;
            try (Stream<Path> found = Files.walk(kit.resolve(folder))) {
                headers = found.filter(Files::isRegularFile).sorted().collect(Collectors.toList());
            }
            for (Path header : headers) {
                parts.add(kit.relativize(header).toString());
                parts.add(ObjectCache.digest(header));
            }
        }
        return ObjectCache.key(parts);
    }

    static void run(Context context, Path directory, String stage, List<String> args)
            throws IOException, InterruptedException {
        long before = log(context).length();
        int code = start(context, directory, stage, args, null);
        if (code == 0) return;
        IOException failed = toolFailed(context, stage, code, logSince(context, before));
        if (code == Durable.KILLED) throw new Durable.Killed(failed.getMessage());
        throw failed;
    }

    // As run, for the long steps beside the compilers: one that Android ends for want of memory is started again (Durable).
    // `into`: the folder it writes its files to, or null.
    static void runAgain(Context context, Path directory, String stage, List<String> args, Path into)
            throws IOException, InterruptedException {
        Durable.again(stage, into, line -> appendLog(context, line), () -> run(context, directory, stage, args));
    }

    // What the build log says from a place on (its last 64 KB at most).
    private static String logSince(Context context, long from) throws IOException {
        try (java.io.RandomAccessFile file = new java.io.RandomAccessFile(log(context), "r")) {
            long start = Math.max(from, file.length() - 65536);
            byte[] text = new byte[(int) Math.max(0, file.length() - start)];
            file.seek(start);
            file.readFully(text);
            return new String(text, StandardCharsets.UTF_8);
        }
    }

    private static IOException toolFailed(Context context, String what, int code, String said) {
        return new IOException(ImportCopy.toolProblem(what, code, root(context).toFile().getUsableSpace(), said));
    }

    private static long size(Path folder) throws IOException {
        if (!Files.isDirectory(folder)) return 0;
        try (Stream<Path> files = Files.walk(folder)) {
            return files.mapToLong(file -> Files.isRegularFile(file) ? file.toFile().length() : 0).sum();
        }
    }

    // An IOException if there is clearly too little room for the build (BuildRoom). The compiler's files of
    // another version count: they go before the new ones come.
    private static void checkRoom(Context context, String game) throws IOException {
        Path root = root(context);
        long kit = size(root.resolve("kit")) + size(root.resolve("job")), objects = size(work(context, game).resolve("objects"));
        String refusal = BuildRoom.refusal(LauncherActivity.freeSpace(context, root.toFile()), kit, objects);
        if (refusal != null) throw new IOException(refusal);
        LauncherActivity.makeRoom(context, root.toFile(), BuildRoom.needed(DeviceRecipe.buildSpaceMb(context), kit, objects));
    }

    // What to say before a build that may just fit, or null (also where it is refused: build says so). After an
    // app update the kept files may not be of use any more: they don't count here.
    static String roomWarning(Context context, String game) throws IOException {
        Path root = root(context), marker = root.resolve("kit/apk-version");
        boolean current = Files.isRegularFile(marker) && readText(marker).equals(kitId(context));
        long free = LauncherActivity.freeSpace(context, root.toFile()), kit = size(root.resolve("kit")) + size(root.resolve("job"));
        long objects = size(work(context, game).resolve("objects"));
        if (BuildRoom.refusal(free, kit, objects) != null) return null;
        return BuildRoom.warning(free, DeviceRecipe.buildSpaceMb(context), kit, current ? objects : 0);
    }

    // One file compiled; false if Android ended the compiler for want of memory.
    private static boolean compileOne(Context context, Path stage, String name, List<String> command)
            throws IOException, InterruptedException {
        // Each compiler's words in a file of its own, then in the build log: several write at once.
        Path output = stage.resolve(name + ".txt");
        int code = start(context, stage, "Compiling " + name, command, output.toFile());
        String said = readText(output);
        if (!said.isEmpty()) appendLog(context, name + ": " + said + "\n");
        if (ImportCopy.killed(code)) return false;
        if (code != 0) throw toolFailed(context, "Compiling " + name, code, said);
        return true;
    }

    static synchronized void appendLog(Context context, String text) throws IOException {
        Files.write(log(context).toPath(), text.getBytes(StandardCharsets.UTF_8),
            StandardOpenOption.CREATE, StandardOpenOption.APPEND);
    }

    // A program's exit code, its output appended to the build log, or written to `output` if given.
    static int start(Context context, Path directory, String stage, List<String> args, File output)
            throws IOException, InterruptedException {
        return start(context, directory, stage, args, output, null);
    }

    // As above, stopped when `cancel` is set (looked at every 200 ms): the program is ended and
    // ImportCopy.Cancelled thrown. The disc check of a large compressed image reads all of it.
    static int start(Context context, Path directory, String stage, List<String> args, File output,
                     java.util.concurrent.atomic.AtomicBoolean cancel) throws IOException, InterruptedException {
        // The self-test APK runs each program under its tracer (selftest-trace.c): a call the system
        // call filter refuses is named in the log, and x86_64's older calls are made as their newer ones.
        File tracer = tool(context, "qilin_trace");
        if (BuildConfig.DEBUG && tracer.exists()) {
            List<String> traced = new ArrayList<>(args);
            traced.add(0, tracer.getPath());
            args = traced;
        }
        ProcessBuilder process = new ProcessBuilder(args);
        process.directory(directory.toFile());
        process.environment().put("TMPDIR", directory.toString());
        // An app has no home folder; zig's compiler wants one, and its caches, somewhere it can write.
        String home = context.getFilesDir().getPath();
        process.environment().put("HOME", home);
        process.environment().put("ZIG_GLOBAL_CACHE_DIR", home + "/zig-cache");
        process.environment().put("ZIG_LOCAL_CACHE_DIR", home + "/zig-cache");
        process.redirectErrorStream(true);
        process.redirectOutput(output != null ? ProcessBuilder.Redirect.to(output) : ProcessBuilder.Redirect.appendTo(log(context)));
        appendLog(context, "\n" + stage + "\n");
        Process child = process.start();
        try {
            if (cancel != null) {
                while (!child.waitFor(200, java.util.concurrent.TimeUnit.MILLISECONDS)) {
                    if (cancel.get()) {
                        child.destroyForcibly();
                        child.waitFor();
                        throw new ImportCopy.Cancelled();
                    }
                }
            }
            return child.waitFor();
        } catch (InterruptedException e) {
            child.destroyForcibly();
            // The job's folder and the build's lock stay until the program has ended: a build begun at once met its files.
            for (;;) {
                try {
                    child.waitFor();
                    break;
                } catch (InterruptedException repeated) {
                    e.addSuppressed(repeated);
                }
            }
            throw e;
        }
    }

    // Which game a disc image is (LauncherActivity's import, before it takes its game's place).
    // The player's Cancel stops it; `untried` is given what to say of a release that isn't officially supported.
    static String gameOf(Context context, File disc, java.util.concurrent.atomic.AtomicBoolean cancel, Consumer<String> untried)
            throws IOException, InterruptedException {
        return DeviceRecipe.gameOf(context, root(context), disc, cancel, untried);
    }

    // A disc image in an archive that can't be read in place (.7z, .xz, ...) is unpacked once, here:
    // `disc` is then the image itself. Any other stays as it is. The player's Cancel stops it.
    static void unpack(Context context, File disc, java.util.concurrent.atomic.AtomicBoolean cancel)
            throws IOException, InterruptedException {
        File image = new File(disc.getPath() + ".image");
        Path said = root(context).resolve("unpack.txt");
        try {
            Files.deleteIfExists(image.toPath());
            int code = start(context, root(context), "Unpacking",
                List.of(tool(context, "qilin_disc").getPath(), "unpack", disc.getPath(), image.getPath()), said.toFile(), cancel);
            if (cancel.get()) throw new ImportCopy.Cancelled();
            String text = new String(Files.readAllBytes(said), StandardCharsets.UTF_8);
            appendLog(context, text);
            if (code == 0) {
                Durable.force(image.toPath());
                Files.move(image.toPath(), disc.toPath(), StandardCopyOption.REPLACE_EXISTING);
            }
            else if (code != 3) throw new IOException(DiscCheck.unpackProblem(text, disc.getPath(), code));  // (3: it needs none)
        } finally {
            Files.deleteIfExists(said);
        }
    }

    interface LockedOperation {
        void run() throws IOException, InterruptedException;
    }

    private static void withBuildLock(Path root, LockedOperation operation) throws IOException, InterruptedException {
        try (FileChannel channel = FileChannel.open(root.resolve("build.lock"),
                StandardOpenOption.CREATE, StandardOpenOption.WRITE);
             FileLock lock = channel.tryLock()) {
            if (lock == null) throw new IOException("A build is already running.");
            operation.run();
        } catch (OverlappingFileLockException e) {
            throw new IOException("A build is already running.", e);
        }
    }

    static void build(Context context, String game, Consumer<String> progress) throws IOException, InterruptedException {
        withBuildLock(root(context), () -> buildLocked(context, game, progress));
    }

    private static void clearJob(Path stage) throws IOException {
        if (!Files.isDirectory(stage)) return;
        try (Stream<Path> files = Files.walk(stage)) {
            for (Path file : files.sorted(java.util.Comparator.reverseOrder()).collect(Collectors.toList()))
                Files.deleteIfExists(file);
        }
    }

    // How many compilers run at once: one per core, no more than fit in the memory Android can still
    // give before it starts closing apps (this one among them).
    private static int compilersAtOnce(Context context, int files) throws IOException {
        ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
        context.getSystemService(ActivityManager.class).getMemoryInfo(memory);
        long fit = (memory.availMem - memory.threshold) / (DeviceRecipe.compileMemoryMb(context) << 20);
        return (int) Math.max(1, Math.min(Math.min(fit, files), Runtime.getRuntime().availableProcessors()));
    }

    // The generated code compiled and linked with the runtime into libmain.so in the stage folder:
    // the same steps for the game and for the self-test (which keeps nothing: cache is null).
    private static Path compileAndLink(Context context, Path kit, Path stage, Path generated, String game,
                                       ObjectCache cache, Consumer<String> progress)
            throws IOException, InterruptedException {
        List<Path> sources;
        try (Stream<Path> entries = Files.list(generated)) {
            sources = entries.filter(file -> file.toString().endsWith(".cpp")).sorted()
                .collect(Collectors.toList());
        }
        if (sources.size() < 2) throw new IOException("The recompiler did not generate game code.");
        String clang = tool(context, "qilin_clang").getPath();
        Path include = kit.resolve("sysroot/usr/include");
        // Several at a time, the largest first, as many as the cores and the free memory allow (one
        // compiler's peak is game.txt's compile_memory_mb, as for the desktop launcher).
        String[] objects = new String[sources.size()], keys = new String[sources.size()];
        List<Integer> order = new ArrayList<>();
        List<String> flags = new ArrayList<>(List.of("--target=" + PLATFORM,
            "-std=c++23", "-O2", "-DNDEBUG", "-fPIC", "-ffp-contract=off", "-w", "-nostdinc"));
        flags.addAll(DeviceRecipe.compilerFlags());
        List<String> common = new ArrayList<>(flags);
        if (cache != null) {
            common.add(readText(kit.resolve("compiler-id")));
            try (Stream<Path> entries = Files.list(generated)) {
                for (Path header : entries.filter(file -> file.toString().endsWith(".hpp")).sorted().collect(Collectors.toList())) {
                    common.add(header.getFileName().toString());
                    common.add(ObjectCache.digest(header));
                }
            }
        }
        for (int i = 0; i < sources.size(); ++i) {
            if (cache != null) {
                List<String> parts = new ArrayList<>(common);
                parts.add(sources.get(i).getFileName().toString());
                parts.add(ObjectCache.digest(sources.get(i)));
                keys[i] = ObjectCache.key(parts);
                Path kept = cache.find(keys[i]);
                if (kept != null) {
                    objects[i] = kept.toString();
                    continue;
                }
            }
            order.add(i);
        }
        final int kept = sources.size() - order.size();
        order.sort(java.util.Comparator.comparingLong((Integer i) -> -sources.get(i).toFile().length()));
        int jobs = compilersAtOnce(context, Math.max(1, order.size()));
        appendLog(context, "\nCompiling " + order.size() + " files, " + jobs + " at a time (" + kept + " kept from an earlier build)\n");
        progress.accept("Compiling " + kept + " of " + sources.size() + " files…");
        ExecutorService pool = Executors.newFixedThreadPool(jobs);
        try {
            // (Each says -1, or which file it was that Android ended the compiler of.)
            ExecutorCompletionService<Integer> compiles = new ExecutorCompletionService<>(pool);
            List<Integer> again = new ArrayList<>();
            List<List<String>> commands = new ArrayList<>(java.util.Collections.nCopies(sources.size(), null));
            for (int i : order) {
                String object = stage.resolve("chunk-" + i + ".o").toString();
                objects[i] = object;
                List<String> compile = new ArrayList<>(List.of(clang, "clang"));
                compile.addAll(flags);
                compile.addAll(List.of("-isystem", include.resolve("c++/v1").toString(),
                    "-isystem", kit.resolve("clang/include").toString(),
                    "-isystem", include.resolve(TRIPLE).toString(), "-isystem", include.toString(),
                    "-I", kit.resolve("include").toString(), "-I", generated.toString()));
                compile.addAll(List.of("-c", sources.get(i).toString(), "-o", object));
                String name = sources.get(i).getFileName().toString();
                commands.set(i, compile);
                compiles.submit(() -> {
                    if (!compileOne(context, stage, name, compile)) return i;
                    if (cache != null) objects[i] = cache.keep(keys[i], new java.io.File(object).toPath()).toString();
                    return -1;
                });
            }
            int done = kept;
            for (int ended = 0; ended < order.size(); ++ended) {
                try {
                    int stopped = compiles.take().get();
                    if (stopped >= 0) {
                        again.add(stopped);
                        continue;
                    }
                } catch (ExecutionException e) {
                    if (e.getCause() instanceof IOException) throw (IOException) e.getCause();
                    throw new IOException("Compiling the game failed: " + e.getCause(), e);
                }
                progress.accept("Compiling " + ++done + " of " + sources.size() + " files…");
            }
            // Those whose compiler Android ended, beside the others, for want of memory: one at a time.
            for (int i : again) {
                String name = sources.get(i).getFileName().toString();
                appendLog(context, "\n" + name + ": its compiler was ended for want of memory; again on its own\n");
                if (!compileOne(context, stage, name, commands.get(i))) throw toolFailed(context, "Compiling " + name, 128 + 9, "");
                if (cache != null) objects[i] = cache.keep(keys[i], new java.io.File(objects[i]).toPath()).toString();
                progress.accept("Compiling " + ++done + " of " + sources.size() + " files…");
            }
        } finally {
            // (After a failure: the compilers still running are ended, start's InterruptedException,
            // before the stage folder they write to is cleared.)
            pool.shutdownNow();
            pool.awaitTermination(10, TimeUnit.SECONDS);
        }
        progress.accept("Linking the game runtime…");
        Path abiLib = kit.resolve("sysroot/usr/lib").resolve(TRIPLE);
        Path apiLib = abiLib.resolve("33");
        Path output = stage.resolve("libmain.so");
        List<String> link = new ArrayList<>(List.of(clang, "ld.lld", "-m", X86_64 ? "elf_x86_64" : "aarch64linux",
            "-shared", "--no-undefined", "--eh-frame-hdr"));
        if (!X86_64) link.add("--fix-cortex-a53-843419");
        link.addAll(List.of("-z", "now", "-z", "relro", "-z", "max-page-size=16384", "-soname", "libmain.so",
            "-o", output.toString(), apiLib.resolve("crtbegin_so.o").toString()));
        link.addAll(List.of(objects));
        link.addAll(List.of("--whole-archive", kit.resolve("games").resolve(game + ".a").toString(), kit.resolve("runtime.a").toString(),
            "--no-whole-archive", "-L" + apiLib, "-L" + abiLib,
            "-landroid", "-llog", "-lOpenSLES", "--start-group", "-l:libc++_static.a",
            "-l:libc++abi.a", "-l:libunwind.a", kit.resolve("builtins.a").toString(),
            "--end-group", "-ldl", "-lm", "-lc", apiLib.resolve("crtend_so.o").toString()));
        runAgain(context, stage, "Native linker", link, null);
        return output;
    }

    // The toolchain on this device, end to end, on a program that isn't the game: the recompilers,
    // the compiler and the linker, as a build runs them. CI runs it in an emulator (a debug APK,
    // LauncherActivity's qilin.selftest extra); no game data is needed. It links with the first game's
    // own library: the toolchain is the same for every game.
    static void selfTest(Context context, Consumer<String> progress) throws IOException, InterruptedException {
        Path root = root(context);
        withBuildLock(root, () -> {
            writeText(log(context).toPath(), "Self-test\n");
            Path kit = root.resolve("kit");
            unpack(context, kit);
            Path stage = root.resolve("selftest");
            clearJob(stage);
            Files.createDirectory(stage);
            try {
                // The compiler on its own first, from this app's process (Android's system call
                // filter applies to it, not to a debugging shell's).
                run(context, stage, "Self-test compiler version", List.of(tool(context, "qilin_clang").getPath(), "version"));
                // A DOL of one function at its entry point, 0x80003100: li r3,0 ; blr.
                byte[] dol = new byte[0x108];
                ByteBuffer header = ByteBuffer.wrap(dol);
                header.putInt(0x00, 0x100).putInt(0x48, 0x80003100).putInt(0x90, 8).putInt(0xE0, 0x80003100);
                header.putInt(0x100, 0x38600000).putInt(0x104, 0x4E800020);
                Path program = stage.resolve("main.dol");
                Files.write(program, dol);
                // The DSP's: one instruction, ret.
                Path words = stage.resolve("dsp.txt");
                writeText(words, "0x02DF\n");
                Path generated = Files.createDirectory(stage.resolve("generated"));
                run(context, stage, "Self-test recompiler", List.of(tool(context, "qilin_lift").getPath(),
                    "lift", program.toString(), "-o", generated.toString()));
                run(context, stage, "Self-test audio recompiler", List.of(tool(context, "qilin_dsp").getPath(),
                    "lift", "--words", words.toString(), "-o", generated.resolve("dsp_ucode.cpp").toString()));
                Path output = compileAndLink(context, kit, stage, generated, DeviceRecipe.games(context).get(0), null, progress);
                if (Files.size(output) == 0) throw new IOException("The self-test linked an empty library.");
            } finally {
                clearJob(stage);
            }
        });
    }

    // A game off this device to free its room: the copy of its disc image and its build. Its saves,
    // settings and licence cards (files/qilin) are kept.
    static void removeGame(Context context, String game) throws IOException, InterruptedException {
        withBuildLock(root(context), () -> {
            Path work = work(context, game);
            Files.deleteIfExists(work.resolve("complete"));  // (first: what is left is never taken for ready)
            Files.deleteIfExists(LauncherActivity.discFile(context, game).toPath());
            Files.deleteIfExists(library(context, game).toPath());
            clearJob(work.resolve("objects"));
        });
    }

    private static void buildLocked(Context context, String game, Consumer<String> progress)
            throws IOException, InterruptedException {
        Path root = root(context), kit = root.resolve("kit");
        Path work = Files.createDirectories(work(context, game));
        Path done = work.resolve("complete");
        String input = inputId(context, game);
        checkRoom(context, game);
        writeText(log(context).toPath(), "Preparing " + DeviceRecipe.title(context, game) + " on this device\n");
        File disc = LauncherActivity.discFile(context, game);
        progress.accept("Checking your game image…");
        DeviceRecipe.checkDisc(context, game, root, disc);
        progress.accept("Preparing compiler files…");
        unpack(context, kit);
        Path stage = root.resolve("job");
        clearJob(stage);
        Files.createDirectory(stage);
        try {
            Path generated = Files.createDirectory(stage.resolve("generated"));
            progress.accept("Recompiling your game image…");
            DeviceRecipe.generate(context, game, disc, kit, stage, generated);
            ObjectCache cache = new ObjectCache(work.resolve("objects"));
            Path output;
            try {
                output = compileAndLink(context, kit, stage, generated, game, cache, progress);
            } catch (IOException e) {
                // The compiler's files are unpacked again for the next try: some may be damaged (a phone that
                // went off just after they were written), and nothing else would ever replace them.
                Files.deleteIfExists(kit.resolve("apk-version"));
                throw e;
            }
            if (!input.equals(inputId(context, game))) throw new IOException("The game image changed during compilation.");
            if (Files.size(output) == 0 || !output.toFile().setReadOnly())
                throw new IOException("Could not make the game runtime read-only.");
            // On the storage before the receipt that vouches for it: a phone that went off just after the
            // build could keep the receipt and a cut library, "Ready" and never starting.
            Durable.force(output);
            String receipt = Durable.receipt(input, output);
            // The receipt goes first: a library without one is built again, never taken for the new one.
            Files.deleteIfExists(done);
            Files.move(output, library(context, game).toPath(), StandardCopyOption.REPLACE_EXISTING,
                StandardCopyOption.ATOMIC_MOVE);
            writeText(done, receipt);
            cache.trim();
        } finally {
            clearJob(stage);
        }
    }
}
