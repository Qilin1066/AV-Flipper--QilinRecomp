package io.github.qilin1066.avf;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.storage.StorageManager;
import android.provider.OpenableColumns;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

// The games this app holds (DeviceRecipe.games), each with its state (not set up, disc added,
// building, ready) and its Build or Play button. A disc image chosen here is copied in, told
// which game it is and kept as that game's.
public final class LauncherActivity extends Activity {
    private static final int IMPORT = 1, EXPORT_LOG = 2, EXPORT_SAVES = 3, IMPORT_SAVES = 4;
    // One game's lines on the screen.
    private static final class Row {
        final String game;
        final TextView state;
        final Button play;
        Row(String game, TextView state, Button play) { this.game = game; this.state = state; this.play = play; }
    }
    private final List<Row> rows = new ArrayList<>();
    private Button choose, log, stop, remove, backup, restore;
    // A disc image being copied in, by this process (the copy's thread outlives the activity when
    // the player goes back and opens the app again meanwhile).
    private static final java.util.concurrent.atomic.AtomicBoolean importing = new java.util.concurrent.atomic.AtomicBoolean();
    // The player's Cancel for that copy: it stops at its next block and its partial file is removed.
    private static final java.util.concurrent.atomic.AtomicBoolean stopImport = new java.util.concurrent.atomic.AtomicBoolean();
    // The build's thread while one runs, and whether the player has stopped it.
    private static Thread builder;
    private static volatile boolean stopBuild;
    private static Context working;  // the application, while a copy or a build runs (WorkService); main thread only, as shown
    private static boolean shown;    // a launcher screen is in front of the player
    private boolean resumed;
    private boolean leaving;  // a game was started and its screen isn't there yet: a second tap ended it again
    private TextView status;
    // A copy, build or self-test runs on its own thread and can outlast this screen (Android
    // re-creates it for a change it doesn't take in place, or the player leaves and comes back):
    // its state is the process's, and its progress and result go to whichever screen is shown
    // then (main thread only).
    private static boolean busy;
    private static String building;  // the game being built, while busy
    private static String busyStatus = "";
    private static String[] pendingMessage;  // {title, text}: a result that came while no screen was shown
    private static LauncherActivity current;
    private static final Handler main = new Handler(Looper.getMainLooper());
    // (These messages are written in English and said in the player's language where they are shown: Words.)
    private static void progress(String text) {
        main.post(() -> {
            busyStatus = text;
            if (working != null) WorkService.say(Words.say(working, text));
            if (current != null && busy) current.status.setText(Words.say(current, text));
        });
    }
    private static void finished(String title, String text) { finished(title, text, null); }
    // (done: what a copy or a build that went well says to a player who is in another app.)
    private static void finished(String title, String text, String done) {
        main.post(() -> {
            Context app = working;
            boolean stopped = stopBuild || stopImport.get();
            busy = false;
            building = null;
            builder = null;
            working = null;
            busyStatus = "";
            if (app != null) {
                WorkService.end();
                WorkNote.end(app.getFilesDir());
                if (!shown && !stopped && (title != null || done != null))
                    WorkService.done(app, title != null ? Words.say(app, title) : app.getString(R.string.app_name), Words.say(app, title != null ? text : done));
            }
            if (current == null) {
                if (title != null) pendingMessage = new String[] {title, text};
                return;
            }
            current.update();
            if (title != null) current.message(title, text);
        });
    }
    private void start(String text) {
        busy = true;
        busyStatus = text;
        update();
    }
    // A copy or a build goes on while the player is in another app or the screen is off, and says so.
    private void keepGoing(String text) {
        if (checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {android.Manifest.permission.POST_NOTIFICATIONS}, 1);
        working = getApplicationContext();
        WorkService.begin(working, Words.say(this, text));
        WorkNote.begin(getFilesDir(), building != null ? WorkNote.BUILD : WorkNote.COPY);
    }
    // Android's own screens for choosing a file: a few devices have none.
    private void pick(Intent intent, int request) {
        try {
            startActivityForResult(intent, request);
        } catch (ActivityNotFoundException e) {
            message("No file picker", "This device has no app to choose files with. Install a file manager that can, then try again.");
        }
    }
    // The game's reset (or a save restore) ends the game's process after writing this file
    // (flipper/src/restart.cpp): the launcher opens the game again when it is in front again.
    // Touch controls are on by default where there is a touchscreen: on a TV box they only covered the picture.
    private static boolean touchDefault(Context c) { return c.getPackageManager().hasSystemFeature(android.content.pm.PackageManager.FEATURE_TOUCHSCREEN); }
    // A slider for a percentage of the touch controls' looks (100: as they come), with its value in words.
    private void percent(LinearLayout view, android.content.SharedPreferences preferences, String key, int words, int least, int most) {
        TextView said = new TextView(this); view.addView(said);
        android.widget.SeekBar bar = new android.widget.SeekBar(this); view.addView(bar);
        int now = Math.max(least, Math.min(most, preferences.getInt(key, 100)));
        said.setText(getString(words, now));
        bar.setContentDescription(getString(words, now));
        bar.setMax((most - least) / 5); bar.setProgress((now - least) / 5);
        bar.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(android.widget.SeekBar b, int step, boolean byPlayer) {
                said.setText(getString(words, least + step * 5)); b.setContentDescription(said.getText());
                if (byPlayer) preferences.edit().putInt(key, least + step * 5).apply();
            }
            @Override public void onStartTrackingTouch(android.widget.SeekBar b) {}
            @Override public void onStopTrackingTouch(android.widget.SeekBar b) {}
        });
    }
    static File restartMarker(Context c) { return new File(c.getFilesDir(), "restart-game"); }
    // Each game's own copy of its disc image (whatever its format: it is read by its contents).
    private static File discs(Context c) {
        File dir = c.getExternalFilesDir(null);
        return new File(dir != null ? dir : c.getFilesDir(), "discs");
    }
    static File discFile(Context c, String game) { return new File(new File(discs(c), game), "disc.iso"); }
    // An image being copied in, before it is known which game it is.
    private static File incoming(Context c) { return new File(discs(c), "disc.importing"); }
    // It, and what unpacking it left when it was stopped.
    private static void clearIncoming(Context c) {
        File[] left = discs(c).listFiles((folder, name) -> name.startsWith("disc.importing"));
        if (left != null) for (File file : left) file.delete();
    }
    private int vulkanVersion() {
        int best = 0;
        for (FeatureInfo f : getPackageManager().getSystemAvailableFeatures())
            if (PackageManager.FEATURE_VULKAN_HARDWARE_VERSION.equals(f.name)) best = Math.max(best, f.version);
        return best;
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        current = this;
        LinearLayout view = new LinearLayout(this);
        view.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(20 * getResources().getDisplayMetrics().density);
        view.setPadding(pad, pad, pad, pad);
        TextView title = new TextView(this);
        title.setText(getString(R.string.app_name)); title.setTextSize(24);
        title.setTypeface(null, android.graphics.Typeface.BOLD); view.addView(title);
        TextView notice = new TextView(this);
        notice.setText(R.string.notice);
        notice.setTextSize(14); notice.setPadding(0, 8, 0, pad); view.addView(notice);
        status = new TextView(this); status.setTextSize(18);
        status.setTypeface(null, android.graphics.Typeface.BOLD); view.addView(status);
        TextView instruction = new TextView(this);
        instruction.setText(DeviceBuild.installed(this) ? R.string.intro_builder : R.string.intro_personal);
        instruction.setPadding(0, 8, 0, 12); view.addView(instruction);
        choose = new Button(this); choose.setAllCaps(false); view.addView(choose);
        choose.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
            pick(i, IMPORT);
        });
        // A copy of a large image from a slow drive takes minutes: it can be stopped, and nothing changes.
        stop = new Button(this); stop.setText(R.string.cancel_copy); stop.setAllCaps(false); view.addView(stop);
        stop.setOnClickListener(v -> {
            if (importing.get()) stopImport.set(true);
            else if (builder != null) {
                stopBuild = true;
                builder.interrupt();  // (its compilers are ended; what is compiled is kept)
            } else return;
            stop.setEnabled(false);
            progress("Stopping…");
        });
        for (String game : DeviceRecipe.games(this)) {
            TextView name = new TextView(this);
            name.setText(DeviceRecipe.title(this, game)); name.setTextSize(17);
            name.setTypeface(null, android.graphics.Typeface.BOLD); name.setPadding(0, pad / 2, 0, 0); view.addView(name);
            TextView line = new TextView(this); line.setTextSize(14); view.addView(line);
            Button play = new Button(this); play.setAllCaps(false); view.addView(play);
            play.setOnClickListener(v -> {
                if (DeviceBuild.ready(this, game)) startGame(game);
                else buildGame(game);
            });
            rows.add(new Row(game, line, play));
        }
        remove = new Button(this); remove.setText(R.string.remove_game); remove.setAllCaps(false); view.addView(remove);
        remove.setOnClickListener(v -> chooseGameToRemove());
        android.content.SharedPreferences preferences = getSharedPreferences("controls", MODE_PRIVATE);
        CheckBox touch = new CheckBox(this); touch.setText(R.string.use_touch);
        touch.setChecked(preferences.getBoolean("touch", touchDefault(this))); view.addView(touch);
        touch.setOnCheckedChangeListener((button, checked) -> preferences.edit().putBoolean("touch", checked).apply());
        percent(view, preferences, "touchSize", R.string.touch_size, 50, 150);
        percent(view, preferences, "touchOpacity", R.string.touch_opacity, 20, 100);
        Button arrange = new Button(this);
        arrange.setText(R.string.arrange_touch_controls);
        arrange.setAllCaps(false);
        arrange.setOnClickListener(v -> startActivity(new Intent(this, ArrangeActivity.class)));
        view.addView(arrange);
        CheckBox buzz = new CheckBox(this); buzz.setText(R.string.touch_buzz);
        buzz.setChecked(preferences.getBoolean("touchBuzz", false)); view.addView(buzz);
        buzz.setOnCheckedChangeListener((button, checked) -> preferences.edit().putBoolean("touchBuzz", checked).apply());
        Button help = new Button(this); help.setText(R.string.help); help.setAllCaps(false); view.addView(help);
        help.setOnClickListener(v -> message(getString(R.string.help_title),
            getString(DeviceBuild.installed(this) ? R.string.help_builder : R.string.help_personal) + "\n\n" + getString(R.string.help_controls)));
        log = new Button(this); log.setText(R.string.save_log); log.setAllCaps(false); view.addView(log);
        log.setOnClickListener(v -> {
            if (!logFile().isFile()) { message(getString(R.string.no_log), getString(R.string.no_log_text)); return; }
            pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("text/plain")
                .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE, logFile().getName()), EXPORT_LOG);
        });
        // Android deletes the app's saves with the app: a zip where the player chooses, and back from it.
        backup = new Button(this); backup.setText(R.string.back_up_saves); backup.setAllCaps(false); view.addView(backup);
        backup.setOnClickListener(v -> pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/zip")
            .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE, "AV-Flipper-saves.zip"), EXPORT_SAVES));
        restore = new Button(this); restore.setText(R.string.restore_saves); restore.setAllCaps(false); view.addView(restore);
        restore.setOnClickListener(v -> {
            AlertDialog.Builder ask = new AlertDialog.Builder(this).setTitle(R.string.restore_saves).setMessage(R.string.restore_saves_text)
                .setPositiveButton(R.string.choose_file, (dialog, which) -> pick(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .setType("*/*").addCategory(Intent.CATEGORY_OPENABLE), IMPORT_SAVES))
                .setNegativeButton(android.R.string.cancel, null);
            if (SaveArchive.canUndo(getFilesDir().toPath())) ask.setNeutralButton(R.string.undo_restore, (dialog, which) -> undoRestore());
            ask.show();
        });
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(view); setContentView(scroll);
        // From Android 15 the screen reaches under the system's bars: the title was under the clock, and the last
        // button under the navigation buttons. (Before, there is nothing left to keep clear of here.)
        scroll.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return WindowInsets.CONSUMED;
        });
        if (Build.VERSION.SDK_INT >= 35) {  // the bars' own icons, white on this light screen
            int dark = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            getWindow().getInsetsController().setSystemBarsAppearance(dark, dark);
        }
        // A copy cut short by the app being closed or killed leaves its partial file, as large as the
        // disc image: deleted, unless this process is still copying.
        if (!importing.get()) clearIncoming(this);
        update();
        // A copy or a build that the app was ended in the middle of.
        if (!busy && pendingMessage == null) pendingMessage = WorkNote.left(getFilesDir());
        if (pendingMessage != null) {
            String[] m = pendingMessage;
            pendingMessage = null;
            message(m[0], m[1]);
        }
        // CI's check of the toolchain in an emulator (a debug APK only): see DeviceBuild.selfTest.
        // Once per launch: not again when the activity is recreated (a rotation, say).
        if (BuildConfig.DEBUG && state == null && getIntent().getBooleanExtra("qilin.selftest", false)) selfTest();
    }
    @Override protected void onStart() {
        super.onStart();
        current = this;
        shown = true;
        WorkService.seen(this);
    }
    @Override protected void onStop() {
        if (current == this) shown = false;
        super.onStop();
    }
    @Override protected void onPause() {
        resumed = false;
        super.onPause();
    }
    // A game that has just stopped by itself, said once.
    private void tellGameExit() {
        if (!resumed) return;
        List<ApplicationExitInfo> runs = GameExit.last(this);
        if (runs.isEmpty()) return;
        ApplicationExitInfo run = runs.get(0);
        android.content.SharedPreferences seen = getSharedPreferences("launcher", MODE_PRIVATE);
        if (run.getTimestamp() <= seen.getLong("exit", 0)) return;
        seen.edit().putLong("exit", run.getTimestamp()).apply();
        String text = GameExit.text(run.getReason(), run.getStatus(), run.getImportance());
        if (!text.isEmpty() && System.currentTimeMillis() - run.getTimestamp() < 10 * 60 * 1000) message("The game stopped", text);
    }
    @Override protected void onResume() {
        super.onResume();
        current = this;
        resumed = true;
        leaving = false;
        main.postDelayed(this::tellGameExit, 1000);  // (Android notes a process's end a moment after it)
        // Back from the game's process after its reset: the game again, not this screen.
        String last = getSharedPreferences("launcher", MODE_PRIVATE).getString("last", "");
        if (!busy && restartMarker(this).delete() && playable(last)) startGame(last);
        else update();
    }
    @Override protected void onDestroy() {
        if (current == this) current = null;
        super.onDestroy();
    }
    private void selfTest() {
        if (busy) return;
        start("Self-test…");
        Context app = getApplicationContext();
        new Thread(() -> {
            String result;
            try {
                DeviceBuild.selfTest(app, LauncherActivity::progress);
                result = "SELFTEST OK\n";
            } catch (Exception e) {
                result = "SELFTEST FAILED: " + e + "\n";
            }
            try {
                Files.write(DeviceBuild.log(app).toPath(), result.getBytes(java.nio.charset.StandardCharsets.UTF_8),
                    java.nio.file.StandardOpenOption.CREATE, java.nio.file.StandardOpenOption.APPEND);
            } catch (java.io.IOException ignored) {}
            String shown = result.trim();
            main.post(() -> { busy = false; busyStatus = ""; if (current != null) { current.update(); current.status.setText(shown); } });
        }, "self-test").start();
    }
    // The newest of the build log and the games' own logs: the one the last message meant.
    private File logFile() {
        File newest = DeviceBuild.log(this);
        for (String game : DeviceRecipe.games(this)) {
            File log = new File(getFilesDir(), "qilin/" + game + "/" + game + ".log");
            if (log.isFile() && (!newest.isFile() || log.lastModified() > newest.lastModified())) newest = log;
        }
        return newest;
    }
    // The game was built here and its disc's copy is on the shared storage, which Android doesn't give now. The app
    // asked for the disc again, as if it had never been there.
    private boolean storageAway() {
        return getExternalFilesDir(null) == null && DeviceRecipe.games(this).stream().anyMatch(game -> DeviceBuild.library(this, game).isFile());
    }
    private void update() {
        // The screen stays on while a copy or build runs in front of the player; behind another app, or
        // with the screen switched off, WorkService keeps it going.
        if (busy) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        choose.setEnabled(!busy); log.setEnabled(!busy); restore.setEnabled(!busy);
        backup.setEnabled(!busy && new File(getFilesDir(), "qilin").isDirectory());
        boolean copying = busy && importing.get(), builds = busy && builder != null;
        stop.setText(builds ? R.string.stop_build : R.string.cancel_copy);
        stop.setVisibility(copying || builds ? android.view.View.VISIBLE : android.view.View.GONE);
        stop.setEnabled(copying && !stopImport.get() || builds && !stopBuild);
        int vulkan = vulkanVersion();
        boolean supported = VulkanSupport.enough(vulkan), installed = DeviceBuild.installed(this);
        int added = 0;
        for (Row row : rows) {
            boolean has = discFile(this, row.game).isFile(), ready = has && DeviceBuild.ready(this, row.game);
            if (has) ++added;
            row.state.setText(row.game.equals(building) ? R.string.state_building : ready ? R.string.state_ready : has ? R.string.state_added : R.string.state_none);
            row.play.setText(installed && !ready ? R.string.build : R.string.play);
            row.play.setVisibility(has ? android.view.View.VISIBLE : android.view.View.GONE);
            row.play.setEnabled(!busy && supported && !leaving);
        }
        boolean away = added == 0 && !busy && storageAway();
        if (away) choose.setEnabled(false);
        remove.setVisibility(added > 0 ? android.view.View.VISIBLE : android.view.View.GONE);
        remove.setEnabled(!busy);
        choose.setText(added == 0 ? R.string.choose_disc : installed ? R.string.add_disc : R.string.change_disc);
        status.setText(busy ? Words.say(this, busyStatus)
            : !supported ? Words.say(this, VulkanSupport.status(vulkan)) : getString(away ? R.string.storage_away : added == 0 ? R.string.get_started : R.string.your_games));
    }
    private boolean playable(String game) {
        return DeviceRecipe.games(this).contains(game) && discFile(this, game).isFile() && DeviceBuild.ready(this, game);
    }
    private void buildGame(String game) { buildGame(game, false); }
    // (anyway: the player was told that the room is short.)
    private void buildGame(String game, boolean anyway) {
        if (busy) return;
        building = game;
        stopBuild = false;
        stopImport.set(false);
        Context app = getApplicationContext();
        builder = new Thread(() -> {
            try {
                String warning = anyway ? null : DeviceBuild.roomWarning(app, game);
                if (warning != null) {
                    main.post(() -> {
                        finished(null, null);
                        if (current != null) current.askToBuild(game, warning);
                    });
                    return;
                }
                DeviceBuild.build(app, game, LauncherActivity::progress);
                finished(null, null, "Your game is ready to play.");
            } catch (Exception e) {
                if (stopBuild) finished("Build stopped", "What is already compiled is kept: tap Build to go on from there.");
                else finished("Could not build the game", ImportCopy.buildProblem(e));
            }
        }, "device-build");
        start("Starting the build…");
        keepGoing("Starting the build…");
        builder.start();
    }
    private void askToBuild(String game, String warning) {
        if (isFinishing() || isDestroyed()) return;
        new AlertDialog.Builder(this).setTitle(R.string.little_room).setMessage(Words.say(this, warning))
            .setPositiveButton(R.string.build_anyway, (dialog, which) -> buildGame(game, true))
            .setNegativeButton(android.R.string.cancel, null).show();
    }
    // The game in a new :game process: the last game's, should it still be ending, ends first
    // (DeviceBuild.endGameProcess), so that no process ever holds two games' libraries. The game
    // started is kept as the last one, for its reset (restartMarker).
    private void startGame(String game) {
        if (busy) return;
        start("Starting " + DeviceRecipe.title(this, game) + "…");
        getSharedPreferences("launcher", MODE_PRIVATE).edit().putString("last", game).apply();
        Context app = getApplicationContext();
        new Thread(() -> {
            boolean ended;
            try {
                ended = DeviceBuild.endGameProcess(app);
            } catch (InterruptedException e) {
                ended = false;
            }
            boolean start = ended;
            main.post(() -> {
                finished(start ? null : "Could not start the game", "The last game is still closing. Try again in a moment.");
                // (Left meanwhile: nothing is opened over what the player went to.)
                if (start && current != null && current.resumed && !current.isFinishing()) {
                    current.leaving = true;
                    current.update();
                    android.content.SharedPreferences controls = current.getSharedPreferences("controls", MODE_PRIVATE);
                    current.startActivity(new Intent(current, GameActivity.class).putExtra(GameActivity.GAME, game)
                        .putExtra(GameActivity.TOUCH, controls.getBoolean("touch", touchDefault(current)))
                        .putExtra(ArrangeActivity.PLACES, controls.getString("touch-places", null))
                        .putExtra(GameActivity.TOUCH_SIZE, controls.getInt("touchSize", 100))
                        .putExtra(GameActivity.TOUCH_OPACITY, controls.getInt("touchOpacity", 100))
                        .putExtra(GameActivity.TOUCH_BUZZ, controls.getBoolean("touchBuzz", false)));
                }
            });
        }, "game-start").start();
    }
    // An exception's own words ("This is ..., another game.") rather than "java.io.IOException: ...".
    private static String said(Exception e) {
        if (LostSource.is(e)) return LostSource.TEXT;
        return e.getMessage() != null && !e.getMessage().isEmpty() ? e.getMessage() : e.toString();
    }
    // The bytes a copy or a build may take: Android also gives an app what it can clear of other apps' caches.
    static long freeSpace(Context context, File folder) {
        long now = folder.getUsableSpace();
        try {
            StorageManager storage = context.getSystemService(StorageManager.class);
            return Math.max(now, storage.getAllocatableBytes(storage.getUuidForPath(folder)));
        } catch (java.io.IOException | RuntimeException e) {
            return now;
        }
    }
    static void makeRoom(Context context, File folder, long bytes) {
        if (bytes <= folder.getUsableSpace()) return;
        try {
            StorageManager storage = context.getSystemService(StorageManager.class);
            storage.allocateBytes(storage.getUuidForPath(folder), bytes);
        } catch (java.io.IOException | RuntimeException ignored) {}  // (the copy or the build says so if it doesn't fit)
    }
    // The picked file's size, as its provider tells it (-1: not told).
    private static long selectedSize(Context context, Uri uri) {
        try (Cursor c = context.getContentResolver().query(uri, new String[] {OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) return c.getLong(0);
        } catch (RuntimeException ignored) {}
        return -1;
    }
    private void message(String title, String text) {
        // A build or copy can end after Android has closed this screen: no dialog on a closed screen.
        if (isFinishing() || isDestroyed()) return;
        new AlertDialog.Builder(this).setTitle(Words.say(this, title)).setMessage(Words.say(this, text)).setPositiveButton(R.string.ok, null).show();
    }
    // The saves zip written to, or read back from, the file the player chose (SaveArchive). No game runs meanwhile.
    private void saves(boolean out, Uri uri) {
        start(out ? "Backing up the saves…" : "Restoring the saves…");
        Context app = getApplicationContext();
        new Thread(() -> {
            try {
                if (!DeviceBuild.endGameProcess(app)) throw new java.io.IOException("The last game is still closing. Try again in a moment.");
                if (out) {
                    try (OutputStream file = app.getContentResolver().openOutputStream(uri, "wt")) {
                        if (file == null) throw new java.io.IOException("Cannot write the saves file.");
                        SaveArchive.write(new File(app.getFilesDir(), "qilin"), file);
                    }
                    finished("Saves backed up", "The saves and settings of all your games are in the file you chose. Restore saves reads it, also on another phone.");
                } else {
                    try (InputStream file = app.getContentResolver().openInputStream(uri)) {
                        if (file == null) throw new java.io.IOException("Cannot open the selected file.");
                        SaveArchive.restore(file, app.getFilesDir().toPath());
                    }
                    finished("Saves restored", "The saves and settings in the file are back.");
                }
            } catch (Exception e) {
                finished(out ? "Could not back up the saves" : "Could not restore the saves", said(e));
            }
        }, "saves").start();
    }
    private void chooseGameToRemove() {
        if (busy) return;
        List<String> present = new ArrayList<>();
        for (Row row : rows) if (discFile(this, row.game).isFile()) present.add(row.game);
        if (present.isEmpty()) return;
        if (present.size() == 1) { confirmRemove(present.get(0)); return; }
        String[] titles = new String[present.size()];
        for (int i = 0; i < titles.length; ++i) titles[i] = DeviceRecipe.title(this, present.get(i));
        new AlertDialog.Builder(this).setTitle(R.string.remove_game)
            .setItems(titles, (d, which) -> confirmRemove(present.get(which))).setNegativeButton(android.R.string.cancel, null).show();
    }
    private void confirmRemove(String game) {
        if (isFinishing() || isDestroyed()) return;
        long mb = (discFile(this, game).length() + (DeviceBuild.installed(this) ? DeviceBuild.library(this, game).length() : 0)) >> 20;
        new AlertDialog.Builder(this).setTitle(DeviceRecipe.title(this, game)).setMessage(getString(R.string.remove_game_text, mb))
            .setPositiveButton(R.string.remove, (d, which) -> removeGame(game)).setNegativeButton(android.R.string.cancel, null).show();
    }
    private void removeGame(String game) {
        if (busy) return;
        start("Removing the game…");
        Context app = getApplicationContext();
        new Thread(() -> {
            try {
                // (A game still closing holds its disc open.)
                if (!DeviceBuild.endGameProcess(app)) throw new java.io.IOException("The last game is still closing. Try again in a moment.");
                DeviceBuild.removeGame(app, game);
                finished("The game is removed", "Its saves are kept. Add its disc again to play on.");
            } catch (Exception e) {
                finished("Could not remove the game", said(e));
            }
        }, "game-remove").start();
    }
    private void undoRestore() {
        if (busy) return;
        start("Restoring the saves…");
        Context app = getApplicationContext();
        new Thread(() -> {
            try {
                if (!DeviceBuild.endGameProcess(app)) throw new java.io.IOException("The last game is still closing. Try again in a moment.");
                SaveArchive.undo(app.getFilesDir().toPath());
                finished("Saves restored", "The saves and settings the last restore replaced are back.");
            } catch (Exception e) {
                finished("Could not restore the saves", said(e));
            }
        }, "saves").start();
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        if (busy) return;
        if (request == EXPORT_SAVES || request == IMPORT_SAVES) { saves(request == EXPORT_SAVES, data.getData()); return; }
        if (request != IMPORT && request != EXPORT_LOG) return;
        if (request == IMPORT && !importing.compareAndSet(false, true)) {
            message("A copy is under way", "The game image chosen before is still being copied. Wait for it to finish, then choose again.");
            return;
        }
        Uri uri = data.getData();
        if (request == IMPORT) {
            stopImport.set(false);
            stopBuild = false;
        }
        start(request == IMPORT ? "Copying disc image…" : "Exporting log…");
        if (request == IMPORT) keepGoing("Copying disc image…");
        Context app = getApplicationContext();
        File log = logFile();
        new Thread(() -> {
            File temporary = incoming(app);
            String[] untried = {null};
            try {
                if (request == IMPORT) {
                    Files.createDirectories(temporary.getParentFile().toPath());
                    // The whole image is copied before the old one goes: it must fit beside it.
                    // Said before the copy rather than after filling the phone (and ending in "ENOSPC").
                    long size = selectedSize(app, uri), free = freeSpace(app, temporary.getParentFile());
                    String space = ImportCopy.spaceProblem(size, free);
                    if (space != null) throw new java.io.IOException(space);
                    makeRoom(app, temporary.getParentFile(), size);
                    try (InputStream in = DiscStart.checked(app.getContentResolver().openInputStream(uri),
                             "Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX", "GMB", "GM2", "GFZ");
                         FileOutputStream out = new FileOutputStream(temporary)) {
                        if (in == null) throw new java.io.IOException("Cannot open the selected file.");
                        ImportCopy.copy(in, out, size, stopImport, copied -> progress(ImportCopy.progressText(copied, size)));
                        // On the storage before it replaces the old image: a phone switched off just after
                        // the move kept neither whole.
                        out.getFD().sync();
                    }
                    if (DeviceBuild.installed(app)) {
                        progress("Unpacking the disc image…");
                        DeviceBuild.unpack(app, temporary, stopImport);
                    }
                    // Which game it is, as the desktop launcher tells; it then replaces that game's
                    // earlier disc only. A personal APK's disc is its own game's.
                    progress("Checking which game it is…");
                    String game = DeviceBuild.installed(app) ? DeviceBuild.gameOf(app, temporary, stopImport, said -> untried[0] = said) : DeviceRecipe.games(app).get(0);
                    // Cancel pressed during the check: the old image stays, as for one during the copy.
                    if (stopImport.get()) throw new ImportCopy.Cancelled();
                    Files.createDirectories(discFile(app, game).getParentFile().toPath());
                    Files.move(temporary.toPath(), discFile(app, game).toPath(), StandardCopyOption.REPLACE_EXISTING);
                } else {
                    try (InputStream in = new FileInputStream(log);
                         // "wt": some providers open "w" without truncating, so a shorter log over a
                         // longer file kept the old one's tail.
                         OutputStream out = app.getContentResolver().openOutputStream(uri, "wt")) {
                        if (out == null) throw new java.io.IOException("Cannot write the log.");
                        byte[] buffer = new byte[65536]; int n;
                        while ((n = in.read(buffer)) != -1) out.write(buffer, 0, n);
                    }
                }
                if (request == IMPORT) importing.set(false);
                finished(untried[0] == null ? null : "An experimental release", untried[0], request == IMPORT ? "The game image is added." : null);
            } catch (Exception e) {
                if (request == IMPORT) clearIncoming(app);
                if (request == IMPORT) importing.set(false);
                if (e instanceof ImportCopy.Cancelled) finished("Copy stopped", e.getMessage());
                else finished(request == IMPORT ? "Could not use this game image" : "Could not save the log",
                              request == IMPORT ? ImportCopy.explain(e) : said(e));
            }
        }, "disc-copy").start();
    }
}
