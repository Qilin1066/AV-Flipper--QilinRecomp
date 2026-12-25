package io.github.qilin1066.avf;

import android.content.Context;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;

// The games this app holds and how each is built, from the descriptions the desktop launcher
// reads too (GameList, the app's assets/games; package-android.py puts them there): a game's
// title as shown, the build `qilin identify --build` is asked for, and its steps.
final class DeviceRecipe {
    private DeviceRecipe() {}

    private static Map<String, Map<String, String>> descriptions;

    private static String asset(Context context, String name) throws IOException {
        try (InputStream in = context.getAssets().open("games/" + name)) {
            ByteArrayOutputStream text = new ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int n = in.read(buffer); n != -1; n = in.read(buffer)) text.write(buffer, 0, n);
            return new String(text.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private static synchronized Map<String, Map<String, String>> descriptions(Context context) {
        if (descriptions != null) return descriptions;
        Map<String, Map<String, String>> found = new LinkedHashMap<>();
        try {
            Map<String, String> base = GameList.parse(asset(context, "game.txt"));
            for (String game : GameList.names(base)) {
                Map<String, String> values = new LinkedHashMap<>(base);
                values.putAll(GameList.parse(asset(context, game + ".txt")));
                found.put(game, values);
            }
        } catch (IOException e) {
            throw new IllegalStateException("The app's list of games is missing. Reinstall the app.", e);
        }
        if (found.isEmpty()) throw new IllegalStateException("The app's list of games is empty. Reinstall the app.");
        descriptions = found;
        return found;
    }

    private static Map<String, String> description(Context context, String game) throws IOException {
        Map<String, String> found = descriptions(context).get(game);
        if (found == null) throw new IOException("Unknown game " + game + ".");
        return found;
    }

    // The games this app holds, in the desktop launcher's order; a personal APK built on a PC is
    // its own game's only.
    static List<String> games(Context context) {
        if (!DeviceBuild.installed(context)) return List.of(context.getString(R.string.qilin_game));
        return new ArrayList<>(descriptions(context).keySet());
    }

    // As the launcher shows it: "F-Zero GX (in development)" (games.sh's GAME_STATE).
    static String title(Context context, String game) {
        if (!DeviceBuild.installed(context)) return context.getString(R.string.app_name);
        Map<String, String> found = descriptions(context).get(game);
        return found != null ? found.getOrDefault("title", game) : game;
    }

    static List<String> compilerFlags() { return List.of(); }

    // What one compiler needs at its peak (game.txt's compile_memory_mb, the desktop launcher's too).
    static long compileMemoryMb(Context context) throws IOException { return megabytes(context, "compile_memory_mb", "1200"); }

    // The free space a build is sure to fit in (game.txt's build_space_mb, the desktop launcher's too).
    static long buildSpaceMb(Context context) throws IOException { return megabytes(context, "build_space_mb", "1024"); }

    private static long megabytes(Context context, String key, String otherwise) throws IOException {
        Map<String, String> any = descriptions(context).values().iterator().next();
        try {
            return Math.max(1, Long.parseLong(any.getOrDefault(key, otherwise)));
        } catch (NumberFormatException e) {
            throw new IOException("The app's description of the games is damaged. Reinstall the app.", e);
        }
    }

    private static Map<String, String> names(Context context, File disc) {
        Map<String, String> values = new LinkedHashMap<>();
        values.put("qilin", DeviceBuild.tool(context, "qilin_lift").getPath());
        values.put("tool:qilin-disc", DeviceBuild.tool(context, "qilin_disc").getPath());
        values.put("tool:qilin-dsp", DeviceBuild.tool(context, "qilin_dsp").getPath());
        values.put("input", disc.getPath());
        return values;
    }

    // What `qilin identify` says of a disc asked whether it is this game: null if it is, else why not.
    // `untried` is given what to tell the player of a release that isn't officially supported.
    private static String refusal(Context context, String game, Path work, File disc, java.util.concurrent.atomic.AtomicBoolean cancel,
                                  java.util.function.Consumer<String> untried) throws IOException, InterruptedException {
        Map<String, String> description = description(context, game);
        Path answer = work.resolve("identify.json");
        int code = DeviceBuild.start(context, work, "Disc check: " + game,
            GameList.command(description.get("identify"), description, names(context, disc)), answer.toFile(), cancel);
        String text = new String(Files.readAllBytes(answer), StandardCharsets.UTF_8);
        Files.deleteIfExists(answer);
        DeviceBuild.appendLog(context, text);
        if (code == 0) {
            String notice = DiscCheck.untried(text);
            if (notice != null) untried.accept(notice);
            return null;
        }
        String said = DiscCheck.message(text);
        return said != null ? said : "The disc check failed (" + code + "). See the troubleshooting log.";
    }

    // Which game the disc is, as the desktop launcher tells (each game's identify, the first that
    // takes it): an IOException with what the disc check says when it is none of them.
    static String gameOf(Context context, Path work, File disc, java.util.concurrent.atomic.AtomicBoolean cancel,
                         java.util.function.Consumer<String> untried) throws IOException, InterruptedException {
        LinkedHashSet<String> reasons = new LinkedHashSet<>();
        for (String game : games(context)) {
            String reason = refusal(context, game, work, disc, cancel, untried);
            if (reason == null) return game;
            reasons.add(reason);
        }
        throw new IOException(DiscCheck.together(reasons));
    }

    // The game's own check of its disc copy, again at each build.
    static void checkDisc(Context context, String game, Path work, File disc) throws IOException, InterruptedException {
        String reason = refusal(context, game, work, disc, null, notice -> {});  // (said when it was chosen)
        if (reason != null) throw new IOException(reason);
    }

    // The desktop launcher's steps for the game, run in the stage folder.
    static void generate(Context context, String game, File disc, Path kit, Path stage, Path output)
            throws IOException, InterruptedException {
        Map<String, String> description = description(context, game);
        Map<String, String> values = names(context, disc);
        values.put("kit", kit.toString());
        values.put("gen", output.toString());
        List<String> steps = GameList.steps(description);
        if (steps.isEmpty()) throw new IOException("No build steps for " + game + ". Reinstall the app.");
        for (int i = 0; i < steps.size(); ++i)
            DeviceBuild.runAgain(context, stage, "Recompiler, step " + (i + 1), stepCommand(steps.get(i), description, values), output);
    }

    private static List<String> stepCommand(String step, Map<String, String> description, Map<String, String> values)
            throws IOException {
        try {
            return GameList.command(step, description, values);
        } catch (IllegalArgumentException e) {
            throw new IOException(e.getMessage() + " Reinstall the app.", e);
        }
    }
}
