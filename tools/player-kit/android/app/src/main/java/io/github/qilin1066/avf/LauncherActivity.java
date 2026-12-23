package io.github.qilin1066.avf;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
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
    private static final int IMPORT = 1, EXPORT_LOG = 2;
    // One game's lines on the screen.
    private static final class Row {
        final String game;
        final TextView state;
        final Button play;
        Row(String game, TextView state, Button play) { this.game = game; this.state = state; this.play = play; }
    }
    private final List<Row> rows = new ArrayList<>();
    private Button choose, log, stop;
    // A disc image being copied in, by this process (the copy's thread outlives the activity when
    // the player goes back and opens the app again meanwhile).
    private static final java.util.concurrent.atomic.AtomicBoolean importing = new java.util.concurrent.atomic.AtomicBoolean();
    // The player's Cancel for that copy: it stops at its next block and its partial file is removed.
    private static final java.util.concurrent.atomic.AtomicBoolean stopImport = new java.util.concurrent.atomic.AtomicBoolean();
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
    private static void progress(String text) {
        main.post(() -> {
            busyStatus = text;
            if (current != null && busy) current.status.setText(text);
        });
    }
    private static void finished(String title, String text) {
        main.post(() -> {
            busy = false;
            building = null;
            busyStatus = "";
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
    // The game's reset (or a save restore) ends the game's process after writing this file
    // (flipper/src/restart.cpp): the launcher opens the game again when it is in front again.
    static File restartMarker(Context c) { return new File(c.getFilesDir(), "restart-game"); }
    // Each game's own copy of its disc image (whatever its format: it is read by its contents).
    private static File discs(Context c) {
        File dir = c.getExternalFilesDir(null);
        return new File(dir != null ? dir : c.getFilesDir(), "discs");
    }
    static File discFile(Context c, String game) { return new File(new File(discs(c), game), "disc.iso"); }
    // An image being copied in, before it is known which game it is.
    private static File incoming(Context c) { return new File(discs(c), "disc.importing"); }
    private boolean hasVulkan13() {
        for (FeatureInfo f : getPackageManager().getSystemAvailableFeatures())
            if (PackageManager.FEATURE_VULKAN_HARDWARE_VERSION.equals(f.name) && f.version >= 0x00403000) return true;
        return false;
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
        notice.setText("Experimental Android build\nAndroid 13+ · ARM64 · Vulkan 1.3");
        notice.setTextSize(14); notice.setPadding(0, 8, 0, pad); view.addView(notice);
        status = new TextView(this); status.setTextSize(18);
        status.setTypeface(null, android.graphics.Typeface.BOLD); view.addView(status);
        TextView instruction = new TextView(this);
        instruction.setText(DeviceBuild.installed(this)
            ? "Choose your own disc image of any of these games. The app copies it and tells which game it is; then build that game on this device. A game in development may stop, show errors or not start."
            : "Choose the same disc image you used on your PC. It is saved on this phone, so allow space for a full copy.");
        instruction.setPadding(0, 8, 0, 12); view.addView(instruction);
        choose = new Button(this); choose.setAllCaps(false); view.addView(choose);
        choose.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
            startActivityForResult(i, IMPORT);
        });
        // A copy of a large image from a slow drive takes minutes: it can be stopped, and nothing changes.
        stop = new Button(this); stop.setText("Cancel copy"); stop.setAllCaps(false); view.addView(stop);
        stop.setOnClickListener(v -> {
            if (!importing.get()) return;
            stopImport.set(true);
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
        android.content.SharedPreferences preferences = getSharedPreferences("controls", MODE_PRIVATE);
        CheckBox touch = new CheckBox(this); touch.setText("Use touch controls");
        touch.setChecked(preferences.getBoolean("touch", true)); view.addView(touch);
        touch.setOnCheckedChangeListener((button, checked) -> preferences.edit().putBoolean("touch", checked).apply());
        Button help = new Button(this); help.setText("Controls & setup help"); help.setAllCaps(false); view.addView(help);
        help.setOnClickListener(v -> message("Controls and setup",
            (DeviceBuild.installed(this)
              ? "Disc images (ISO, GCM, CISO, GCZ, RVZ or WIA): Super Monkey Ball (USA, GMBE8P), Super Monkey Ball 2 (USA, GM2E8P), F-Zero GX (USA, GFZE01) and F-Zero AX (Japan, GFZJ8P). The app copies the image you choose, so it needs that much free space, and keeps it for its game with that game's build, settings and saves. Then tap the game's Build button, and keep the app open during the build: the screen stays on meanwhile.\n\n"
              + "The games are in development: they play in tests on Windows, and no real phone has been tried yet.\n\n"
              : "Game image: choose the disc image used to create this app (ISO, GCM, CISO, GCZ, RVZ or WIA).\n\n")
            + "Touch controls: the stick is at the bottom left. A, B, X and Y sit as on a GameCube controller at the bottom right, with Z above them; L and R are at the sides and Start at the top. Drag anywhere else on the right half to move the C-stick. In F-Zero AX, Z puts in a coin, Start starts, R accelerates, L brakes, A boosts and Y puts the licence card in or takes it out.\n\n"
            + "Tap Settings in-game for the touch-operated settings menu.\n\n"
            + "Switch off touch controls to use a controller. Settings stays available either way.\n\n"
            + "Android's Back opens and closes the settings menu (Quit the game is there). The game's reset and restoring a save close the game for a moment and open it again. Device testing is still needed."));
        log = new Button(this); log.setText("Save troubleshooting log"); log.setAllCaps(false); view.addView(log);
        log.setOnClickListener(v -> {
            if (!logFile().isFile()) { message("No log yet", "Build or start the game first."); return; }
            startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("text/plain")
                .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE, logFile().getName()), EXPORT_LOG);
        });
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(view); setContentView(scroll);
        // A copy cut short by the app being closed or killed leaves its partial file, as large as the
        // disc image: deleted, unless this process is still copying.
        if (!importing.get()) incoming(this).delete();
        update();
        if (pendingMessage != null) {
            String[] m = pendingMessage;
            pendingMessage = null;
            message(m[0], m[1]);
        }
        // CI's check of the toolchain in an emulator (a debug APK only): see DeviceBuild.selfTest.
        // Once per launch: not again when the activity is recreated (a rotation, say).
        if (BuildConfig.DEBUG && state == null && getIntent().getBooleanExtra("qilin.selftest", false)) selfTest();
    }
    @Override protected void onResume() {
        super.onResume();
        current = this;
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
    private void update() {
        // The screen stays on while a copy or build runs: a phone that goes to sleep stops the
        // app's work, and Android may close it in the background, losing the build.
        if (busy) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        choose.setEnabled(!busy); log.setEnabled(!busy);
        stop.setVisibility(busy && importing.get() ? android.view.View.VISIBLE : android.view.View.GONE);
        stop.setEnabled(busy && importing.get() && !stopImport.get());
        boolean supported = hasVulkan13(), installed = DeviceBuild.installed(this);
        int added = 0;
        for (Row row : rows) {
            boolean has = discFile(this, row.game).isFile(), ready = has && DeviceBuild.ready(this, row.game);
            if (has) ++added;
            row.state.setText(row.game.equals(building) ? "Building" : ready ? "Ready" : has ? "Disc added, not built yet" : "Not set up: choose its disc image");
            row.play.setText(installed && !ready ? "Build" : "Play");
            row.play.setVisibility(has ? android.view.View.VISIBLE : android.view.View.GONE);
            row.play.setEnabled(!busy && supported);
        }
        choose.setText(added == 0 ? "Choose a disc image" : installed ? "Add or change a disc image" : "Change the disc image");
        status.setText(busy ? busyStatus : !supported ? "This device needs a Vulkan 1.3 driver to play."
            : added == 0 ? "Choose a disc image to get started" : "Your games");
    }
    private boolean playable(String game) {
        return DeviceRecipe.games(this).contains(game) && discFile(this, game).isFile() && DeviceBuild.ready(this, game);
    }
    private void buildGame(String game) {
        if (busy) return;
        building = game;
        start("Starting the build…");
        Context app = getApplicationContext();
        new Thread(() -> {
            try {
                DeviceBuild.build(app, game, LauncherActivity::progress);
                finished(null, null);
            } catch (Exception e) {
                finished("Could not build the game", ImportCopy.buildProblem(e));
            }
        }, "device-build").start();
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
                if (start && current != null && !current.isFinishing())
                    current.startActivity(new Intent(current, GameActivity.class).putExtra(GameActivity.GAME, game)
                        .putExtra(GameActivity.TOUCH, current.getSharedPreferences("controls", MODE_PRIVATE).getBoolean("touch", true)));
            });
        }, "game-start").start();
    }
    // An exception's own words ("This is ..., another game.") rather than "java.io.IOException: ...".
    private static String said(Exception e) {
        return e.getMessage() != null && !e.getMessage().isEmpty() ? e.getMessage() : e.toString();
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
        new AlertDialog.Builder(this).setTitle(title).setMessage(text).setPositiveButton("OK", null).show();
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        if (busy || (request != IMPORT && request != EXPORT_LOG)) return;
        if (request == IMPORT && !importing.compareAndSet(false, true)) {
            message("A copy is under way", "The game image chosen before is still being copied. Wait for it to finish, then choose again.");
            return;
        }
        Uri uri = data.getData();
        if (request == IMPORT) stopImport.set(false);
        start(request == IMPORT ? "Copying disc image…" : "Exporting log…");
        Context app = getApplicationContext();
        File log = logFile();
        new Thread(() -> {
            File temporary = incoming(app);
            try {
                if (request == IMPORT) {
                    Files.createDirectories(temporary.getParentFile().toPath());
                    // The whole image is copied before the old one goes: it must fit beside it.
                    // Said before the copy rather than after filling the phone (and ending in "ENOSPC").
                    long size = selectedSize(app, uri), free = temporary.getParentFile().getUsableSpace();
                    String space = ImportCopy.spaceProblem(size, free);
                    if (space != null) throw new java.io.IOException(space);
                    try (InputStream in = app.getContentResolver().openInputStream(uri);
                         FileOutputStream out = new FileOutputStream(temporary)) {
                        if (in == null) throw new java.io.IOException("Cannot open the selected file.");
                        ImportCopy.copy(in, out, size, stopImport, copied -> progress(ImportCopy.progressText(copied, size)));
                        // On the storage before it replaces the old image: a phone switched off just after
                        // the move kept neither whole.
                        out.getFD().sync();
                    }
                    // Which game it is, as the desktop launcher tells; it then replaces that game's
                    // earlier disc only. A personal APK's disc is its own game's.
                    progress("Checking which game it is…");
                    String game = DeviceBuild.installed(app) ? DeviceBuild.gameOf(app, temporary, stopImport) : DeviceRecipe.games(app).get(0);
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
                finished(null, null);
            } catch (Exception e) {
                if (request == IMPORT) temporary.delete();
                if (request == IMPORT) importing.set(false);
                if (e instanceof ImportCopy.Cancelled) finished("Copy stopped", e.getMessage());
                else finished(request == IMPORT ? "Could not use this game image" : "Could not save the log",
                              request == IMPORT ? ImportCopy.explain(e) : said(e));
            }
        }, "disc-copy").start();
    }
}
