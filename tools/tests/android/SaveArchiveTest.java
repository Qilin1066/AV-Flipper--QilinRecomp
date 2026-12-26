package io.github.qilin1066.avf;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

// The launcher's saves zip (SaveArchive.java), written and restored, on a desktop JVM
// (android_touch_test.py runs it).
public final class SaveArchiveTest {
    private static int failures;
    private static void check(boolean ok, String what) {
        System.out.println((ok ? "ok " : "FAIL ") + what);
        if (!ok) ++failures;
    }
    private static void put(Path file, String text) throws IOException {
        Files.createDirectories(file.getParent());
        Files.write(file, text.getBytes(StandardCharsets.UTF_8));
    }
    private static String read(Path file) throws IOException {
        return new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
    }
    private static byte[] zip(String... namesAndTexts) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            for (int i = 0; i < namesAndTexts.length; i += 2) {
                zip.putNextEntry(new ZipEntry(namesAndTexts[i]));
                zip.write(namesAndTexts[i + 1].getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
        }
        return bytes.toByteArray();
    }
    private static boolean refused(byte[] archive, Path root) {
        try {
            SaveArchive.restore(new ByteArrayInputStream(archive), root);
            return false;
        } catch (IOException e) {
            return true;
        }
    }
    public static void main(String[] args) throws Exception {
        Path phone = Files.createTempDirectory("saves-phone"), other = Files.createTempDirectory("saves-other");
        put(phone.resolve("qilin/fzerogx/card-a/save.gci"), "career");
        put(phone.resolve("qilin/fzeroax/cabinet/card.bin"), "cards");
        put(phone.resolve("qilin/fzerogx/fzerogx.ini"), "touch=1");
        put(phone.resolve("qilin/fzerogx/fzerogx.log"), "log");
        put(phone.resolve("qilin/fzerogx/pipelines.cache"), "cache");
        put(phone.resolve("qilin/fzerogx/captures/shot.png"), "png");
        ByteArrayOutputStream exported = new ByteArrayOutputStream();
        SaveArchive.write(phone.resolve("qilin").toFile(), exported);

        // Another phone with an older save and a file the zip doesn't hold.
        put(other.resolve("qilin/fzerogx/card-a/save.gci"), "older");
        put(other.resolve("qilin/fzerogx/keep.txt"), "kept");
        int restored = SaveArchive.restore(new ByteArrayInputStream(exported.toByteArray()), other);
        check(restored == 3, "the saves, licence cards and settings restored: " + restored);
        check(read(other.resolve("qilin/fzerogx/card-a/save.gci")).equals("career"), "a save replaces the older one");
        check(read(other.resolve("qilin/fzeroax/cabinet/card.bin")).equals("cards"), "the licence cards come too");
        check(read(other.resolve("qilin/fzerogx/keep.txt")).equals("kept"), "a file the zip doesn't hold is kept");
        check(!Files.exists(other.resolve("qilin/fzerogx/fzerogx.log")) && !Files.exists(other.resolve("qilin/fzerogx/pipelines.cache"))
              && !Files.exists(other.resolve("qilin/fzerogx/captures")), "logs, the pipeline cache and captures are never backed up");
        check(!Files.exists(other.resolve("qilin.restoring")) && !Files.exists(other.resolve("qilin.replaced")), "no staging folder left behind");
        // What was replaced can be had back, and that taken back in its turn.
        check(SaveArchive.canUndo(other) && SaveArchive.undo(other) == 3 && read(other.resolve("qilin/fzerogx/card-a/save.gci")).equals("older")
              && !Files.exists(other.resolve("qilin/fzeroax/cabinet/card.bin")) && read(other.resolve("qilin/fzerogx/keep.txt")).equals("kept"),
              "undone, the replaced save is back and the added files are gone");
        check(SaveArchive.undo(other) == 3 && read(other.resolve("qilin/fzerogx/card-a/save.gci")).equals("career")
              && read(other.resolve("qilin/fzeroax/cabinet/card.bin")).equals("cards"), "undone twice, the restored files are there again");

        // A file that can't be put in its place (a folder with something in it stands there): those before it go back.
        Path broken = Files.createTempDirectory("saves-broken");
        put(broken.resolve("qilin/a/save.gci"), "mine");
        put(broken.resolve("qilin/b"), "a file where the zip has a folder");
        check(refused(zip("qilin/a/save.gci", "theirs", "qilin/b/save.gci", "x"), broken)
              && read(broken.resolve("qilin/a/save.gci")).equals("mine") && Files.isRegularFile(broken.resolve("qilin/b")), "a restore that fails part way puts back what it had replaced");

        check(!SaveArchive.canUndo(broken) && SaveArchive.undo(broken) == 0, "and leaves nothing to undo");

        // Anything but a backup of this app's is refused, and changes nothing.
        check(refused(zip("../evil.so", "x"), other) && !Files.exists(other.getParent().resolve("evil.so")), "a path out of the folder is refused");
        check(refused(zip("qilin/../../evil", "x"), other), "a path that climbs out of qilin/ is refused");
        check(refused(zip("lib/libmain.so", "x"), other), "a file outside qilin/ is refused");
        check(refused(zip("qilin/fzerogx/card-a/save.gci", "new", "other/x", "y"), other)
              && read(other.resolve("qilin/fzerogx/card-a/save.gci")).equals("career"), "a refused zip leaves the saves as they were");
        check(refused(zip(), other), "an empty zip is refused");
        check(refused("not a zip".getBytes(StandardCharsets.UTF_8), other), "a file that isn't a zip is refused");
        // Cut off anywhere before its list of files: also exactly between two files, where no file is cut (WholeZip).
        byte[] whole = zip("qilin/fzerogx/a.bin", "new a", "qilin/fzerogx/b.bin", "new b");
        int list = new String(whole, StandardCharsets.ISO_8859_1).indexOf("PK\1\2"), taken = 0;
        Path cut = other.resolve("cut");
        for (int size = 1; size <= list; ++size) if (!refused(java.util.Arrays.copyOf(whole, size), cut)) ++taken;
        check(taken == 0 && !Files.exists(cut.resolve("qilin/fzerogx/a.bin")), "a zip cut off anywhere is refused, and nothing changed (" + taken + " taken)");
        check(!refused(whole, cut) && read(cut.resolve("qilin/fzerogx/b.bin")).equals("new b"), "... and the whole one restored");
        byte[] odd = zip("qilin/fzerogx/\u00e9.bin", "x");
        for (int i = 0; i < odd.length; ++i) if (odd[i] == (byte) 0xC3 || odd[i] == (byte) 0xA9) odd[i] = (byte) 0xFF;
        check(refused(odd, cut), "a name in no encoding it knows is refused, not an unexpected error");
        check(SaveArchive.target(other, "qilin") == null && SaveArchive.target(other, "qilin/a\\b") == null
              && SaveArchive.target(other, "qilin//a") == null && SaveArchive.target(other, "qilin/a/") == null,
              "the folder itself, backslashes and empty parts have no target");
        check(SaveArchive.leftOut("qilin/fzerogx/x.log") && SaveArchive.leftOut("qilin/fzerogx/captures/a.png")
              && !SaveArchive.leftOut("qilin/fzerogx/card-a/save.gci"), "a log or capture in a zip is skipped, not restored");
        check(SaveArchive.restore(new ByteArrayInputStream(zip("qilin/b/save.bin", "s", "qilin/b/b.log", "l")), other) == 1
              && !Files.exists(other.resolve("qilin/b/b.log")), "a zip with a log restores the rest");
        check(SaveArchive.undo(other) == 1 && !Files.exists(other.resolve("qilin/b/save.bin")), "a restore that only added files is undone too");
        if (failures != 0) throw new AssertionError(failures + " save archive checks failed");
    }
}
