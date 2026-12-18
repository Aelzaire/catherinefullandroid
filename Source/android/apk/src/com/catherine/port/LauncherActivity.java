package com.catherine.port;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.DateFormat;
import java.util.Date;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

// Start screen: choose the game files (GameFilesActivity: the extracted exefs/ and romfs/ folder, or the XCI/NSP files
// with prod.keys from your own Switch), then play.
// The files the port itself needs (CathAssets) ship inside the APK and are copied to the app's data folder here.
// Also: launch straight into the game, and import/export of the Switch save (system_dat, kept as save.dat).
public class LauncherActivity extends Activity {
    static final String PREFS = "catherine", KEY_FOLDER = "gameFolder", KEY_AUTO = "autoLaunch",
            KEY_PENDING = "launchPending", KEY_FAILED = "lastLaunchFailed",
            KEY_SOURCE = "gameSource", KEY_GAME_FILE = "gameFile", KEY_UPDATE_FILE = "updateFile", KEY_KEYS_FILE = "keysFile";
    static final String SOURCE_FILES = "files";  // KEY_SOURCE: the XCI/NSP files; anything else: KEY_FOLDER
    static final String SPEC = "game-files.txt";  // the chosen XCI/NSP files for the game (Container.cs)
    static final int IMPORT_SAVE = 2, EXPORT_SAVE = 3;
    // The Switch release's system_dat: 20 slots of 0x8000 bytes plus the shared records.
    static final int SAVE_SIZE = 0xd2000;
    // Written by the game (Source/platform/launch_linux.inc) once it has opened the game files.
    static final String LAUNCH_OK = ".launch-ok";

    static final String EXTRA_STAY = "stayOnMenu";  // from the in-game menu: show this screen, no automatic start

    TextView status, autoNote, saveInfo;
    Button play, choose, controls, usePak, importSave, exportSave;
    CheckBox auto, normalize;
    boolean preparing;

    float dp(float v) { return Theme.dp(this, v); }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        installJavaCrashLog(this);
        recordLastExit();
        checkLastLaunch();

        FrameLayout root = new FrameLayout(this);
        root.setBackground(Theme.background(this));
        boolean wide = getResources().getDisplayMetrics().widthPixels > getResources().getDisplayMetrics().heightPixels;
        int pad = (int) dp(28);

        LinearLayout columns = new LinearLayout(this);
        columns.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        columns.setGravity(Gravity.CENTER);
        columns.setPadding(pad, pad, pad, pad);

        // Left: the logo and what the app is going to do.
        LinearLayout brand = new LinearLayout(this);
        brand.setOrientation(LinearLayout.VERTICAL);
        brand.setGravity(Gravity.CENTER);
        brand.addView(Theme.logo(this), new LinearLayout.LayoutParams((int) dp(380), LinearLayout.LayoutParams.WRAP_CONTENT));

        status = new TextView(this);
        status.setTextColor(Theme.TEXT);
        status.setTextSize(15);
        status.setLineSpacing(0, 1.15f);
        status.setGravity(Gravity.CENTER);
        status.setPadding((int) dp(20), (int) dp(16), (int) dp(20), (int) dp(16));
        status.setBackground(Theme.card(this, 120));
        LinearLayout.LayoutParams statusParams = new LinearLayout.LayoutParams((int) dp(400), LinearLayout.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = (int) dp(24);
        brand.addView(status, statusParams);

        // Right: the actions, all reachable with the d-pad.
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.VERTICAL);
        actions.setGravity(Gravity.CENTER_HORIZONTAL);
        int width = (int) dp(340);

        play = Theme.button(this, "Play", true, v -> play());
        choose = Theme.button(this, "Choose game files", false, v -> startActivity(new Intent(this, GameFilesActivity.class)));
        actions.addView(play, buttonParams(width, 0));
        actions.addView(choose, buttonParams(width, 12));

        LinearLayout saves = new LinearLayout(this);
        saves.setOrientation(LinearLayout.HORIZONTAL);
        importSave = Theme.button(this, "Import save", false, v -> pickSaveToImport());
        exportSave = Theme.button(this, "Export save", false, v -> pickExportTarget());
        saves.addView(importSave, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
        half.leftMargin = (int) dp(10);
        saves.addView(exportSave, half);
        actions.addView(saves, buttonParams(width, 12));
        controls = Theme.button(this, "On-screen controls", false, v -> startActivity(new Intent(this, TouchEditorActivity.class)));
        actions.addView(controls, buttonParams(width, 12));

        saveInfo = new TextView(this);
        saveInfo.setTextColor(Theme.MUTED);
        saveInfo.setTextSize(12);
        saveInfo.setGravity(Gravity.CENTER);
        saveInfo.setPadding(0, (int) dp(6), 0, 0);
        actions.addView(saveInfo, new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT));

        auto = Theme.checkBox(this, "Launch straight into the game");
        auto.setOnClickListener(v -> {
            // Ticking it again after a failed launch is a retry: the pause clears (files still missing keep it paused).
            SharedPreferences.Editor edit = prefs().edit().putBoolean(KEY_AUTO, auto.isChecked());
            if (auto.isChecked()) edit.putBoolean(KEY_FAILED, false);
            edit.apply();
            refresh();
        });
        actions.addView(auto, buttonParams(width, 14));

        autoNote = new TextView(this);
        autoNote.setTextColor(Theme.MUTED);
        autoNote.setTextSize(12);
        autoNote.setGravity(Gravity.CENTER);
        actions.addView(autoNote, new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT));

        // The volume leveler (platform_linux.inc), read by the game when it starts.
        normalize = Theme.checkBox(this, "Audio normalization");
        normalize.setChecked(prefs().getBoolean(CatherineActivity.KEY_LEVELER, false));
        normalize.setOnClickListener(v -> prefs().edit().putBoolean(CatherineActivity.KEY_LEVELER, normalize.isChecked()).apply());
        actions.addView(normalize, buttonParams(width, 14));
        TextView normalizeNote = new TextView(this);
        normalizeNote.setText("Evens out loud music and quiet dialogue.");
        normalizeNote.setTextColor(Theme.MUTED);
        normalizeNote.setTextSize(12);
        normalizeNote.setGravity(Gravity.CENTER);
        actions.addView(normalizeNote, new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT));

        usePak = Theme.link(this, "Use assets.pak instead", v -> {
            prefs().edit().remove(KEY_FOLDER).remove(KEY_SOURCE).apply();
            refresh();
        });
        actions.addView(usePak, buttonParams(width, 8));

        ScrollView scroll = new ScrollView(this);
        scroll.addView(actions);
        if (wide) {
            columns.addView(brand, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
            LinearLayout.LayoutParams right = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
            right.gravity = Gravity.CENTER_VERTICAL;
            FrameLayout holder = new FrameLayout(this);
            holder.addView(scroll, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
            columns.addView(holder, right);
        } else {
            columns.addView(brand);
            LinearLayout.LayoutParams below = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            below.topMargin = (int) dp(24);
            columns.addView(scroll, below);
        }
        root.addView(columns, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        TextView version = new TextView(this);
        version.setText("v" + versionName());
        version.setTextColor(Color.argb(110, 255, 208, 228));
        version.setTextSize(11);
        root.addView(version, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.END));
        version.setPadding(0, 0, (int) dp(14), (int) dp(10));

        setContentView(root);
        refresh();
        boolean stay = getIntent() != null && getIntent().getBooleanExtra(EXTRA_STAY, false);
        if (saved == null && !stay && autoLaunchReady()) play();
    }

    LinearLayout.LayoutParams buttonParams(int width, int top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT);
        p.topMargin = (int) dp(top);
        return p;
    }

    String versionName() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?";
        }
    }

    // ---- state ----

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
    }

    // The game runs in its own process (":game"), which also writes these (its menu's auto-start toggle).
    @SuppressWarnings("deprecation")
    SharedPreferences prefs() { return getSharedPreferences(PREFS, MODE_MULTI_PROCESS); }

    static boolean hasFileAccess() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }

    // A folder holding exefs/main and romfs/data, or one with such a GameData folder inside.
    static String gameFolder(String path) {
        if (path == null) return null;
        File f = new File(path);
        if (new File(f, "exefs/main").isFile() && new File(f, "romfs/data").isDirectory()) return f.getAbsolutePath();
        File inner = new File(f, "GameData");
        if (new File(inner, "exefs/main").isFile() && new File(inner, "romfs/data").isDirectory()) return inner.getAbsolutePath();
        return null;
    }

    static boolean isFile(String path) { return path != null && new File(path).isFile(); }

    static boolean filesMode(SharedPreferences p) { return SOURCE_FILES.equals(p.getString(KEY_SOURCE, null)); }

    // Whether game files were chosen at all (otherwise assets.pak in the data folder is used, if there).
    static boolean hasChoice(SharedPreferences p) { return filesMode(p) || p.getString(KEY_FOLDER, null) != null; }

    // What the game opens (CATHERINE_GAME_FOLDER): the extracted folder, or a list of the chosen XCI/NSP files and keys
    // (written here). Null when the chosen files can't be read.
    static String gameSource(Context c, SharedPreferences p) {
        if (!hasFileAccess()) return null;
        if (!filesMode(p)) return gameFolder(p.getString(KEY_FOLDER, null));
        String game = p.getString(KEY_GAME_FILE, null), update = p.getString(KEY_UPDATE_FILE, null),
               keys = p.getString(KEY_KEYS_FILE, null);
        if (!isFile(game) || !isFile(keys) || (update != null && !isFile(update))) return null;
        File d = c.getExternalFilesDir(null);
        if (d == null) return null;
        d.mkdirs();
        String text = "keys=" + keys + "\nfile=" + game + "\n" + (update != null ? "file=" + update + "\n" : "");
        File spec = new File(d, SPEC);
        if (!text.equals(read(spec))) {
            try {
                File temporary = new File(d, SPEC + ".tmp");
                try (OutputStream out = new FileOutputStream(temporary)) { out.write(text.getBytes("UTF-8")); }
                if (!temporary.renameTo(spec)) return null;
            } catch (Exception e) {
                return null;
            }
        }
        return spec.getAbsolutePath();
    }

    File dataDir() {
        File d = getExternalFilesDir(null);
        if (d != null) d.mkdirs();
        return d;
    }

    boolean hasAssetsPak() {
        File d = dataDir();
        return d != null && new File(d, "assets.pak").isFile();
    }

    File saveFile() {
        File d = dataDir();
        return d == null ? null : new File(d, "save.dat");
    }

    // A line from the Android side in the game's log (the game opens it for appending), with the time.
    static void appendLog(Context c, String text) {
        try {
            File d = c.getExternalFilesDir(null);
            if (d == null) return;
            String time = new java.text.SimpleDateFormat("HH:mm:ss.SSS", java.util.Locale.US).format(new Date());
            try (OutputStream out = new FileOutputStream(new File(d, "catherine-log.txt"), true)) {
                out.write(("Android " + time + ": " + text + "\n").getBytes("UTF-8"));
            }
        } catch (Throwable ignored) {
        }
    }

    static boolean javaCrashLogInstalled;

    // A Java exception ends the process without a native backtrace: append it to the game's log first.
    static void installJavaCrashLog(Context c) {
        if (javaCrashLogInstalled) return;
        final File d = c.getExternalFilesDir(null);
        if (d == null) return;
        javaCrashLogInstalled = true;
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
            @Override
            public void uncaughtException(Thread t, Throwable e) {
                try (OutputStream out = new FileOutputStream(new File(d, "catherine-log.txt"), true)) {
                    StringWriter w = new StringWriter();
                    e.printStackTrace(new PrintWriter(w));
                    out.write(("\n*** Java exception in thread " + t.getName() + "\n" + w + "\n").getBytes("UTF-8"));
                } catch (Throwable ignored) {
                }
                if (previous != null) previous.uncaughtException(t, e);
            }
        });
    }

    static String exitReason(int r) {
        switch (r) {
            case 1: return "the game closed itself";
            case 2: return "stopped by a signal";
            case 3: return "closed by Android for low memory";
            case 4: return "Java crash";
            case 5: return "native crash";
            case 6: return "not responding (ANR)";
            case 7: return "failed to start";
            case 9: return "closed for using too many resources";
            case 10: return "closed by the user";
            case 11: return "stopped by the user";
            case 13: return "closed by Android (other)";
            case 14: return "frozen by Android";
            default: return "reason " + r;
        }
    }

    // Why Android ended the previous run (Android 11+): written to catherine-last-exit.txt, which the game copies to
    // the top of its next log. A crash the game could not record itself (a freeze, a kill) shows up here.
    void recordLastExit() {
        if (Build.VERSION.SDK_INT < 30) return;
        File d = dataDir();
        if (d == null) return;
        try {
            ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            // The game runs in its own process (":game"); the start screen's process ends too, but says nothing.
            List<ApplicationExitInfo> list = am.getHistoricalProcessExitReasons(getPackageName(), 0, 16);
            if (list == null) return;
            ApplicationExitInfo x = null;
            for (ApplicationExitInfo e : list)
                if (e.getProcessName() != null && e.getProcessName().endsWith(":game")) { x = e; break; }
            if (x == null) return;
            SharedPreferences p = prefs();
            if (p.getLong("last_exit_seen", 0) == x.getTimestamp()) return;
            p.edit().putLong("last_exit_seen", x.getTimestamp()).apply();
            StringBuilder s = new StringBuilder();
            s.append("Previous game run ended: ").append(exitReason(x.getReason()))
             .append(" (status ").append(x.getStatus()).append(") at ").append(new Date(x.getTimestamp()))
             .append(", importance ").append(x.getImportance())
             .append(", memory ").append(x.getPss() / 1024).append(" MB PSS, ").append(x.getRss() / 1024).append(" MB RSS\n");
            if (x.getDescription() != null) s.append("  ").append(x.getDescription()).append('\n');
            if (x.getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE && Build.VERSION.SDK_INT >= 31) {
                try (InputStream in = x.getTraceInputStream()) {
                    if (in != null) {
                        ByteArrayOutputStream b = new ByteArrayOutputStream();
                        byte[] buf = new byte[65536];
                        int n;
                        while (b.size() < 8 << 20 && (n = in.read(buf)) > 0) b.write(buf, 0, n);
                        s.append(Tombstone.describe(b.toByteArray()));
                    }
                }
            }
            if (x.getReason() == ApplicationExitInfo.REASON_ANR) {
                try (InputStream in = x.getTraceInputStream()) {
                    if (in != null) {
                        ByteArrayOutputStream b = new ByteArrayOutputStream();
                        byte[] buf = new byte[16384];
                        int n;
                        while (b.size() < 400000 && (n = in.read(buf)) > 0) b.write(buf, 0, n);
                        s.append("--- ANR trace ---\n").append(b.toString("UTF-8")).append("\n--- end of ANR trace ---\n");
                    }
                }
            }
            try (OutputStream out = new FileOutputStream(new File(d, "catherine-last-exit.txt"))) {
                out.write(s.toString().getBytes("UTF-8"));
            }
        } catch (Throwable ignored) {
        }
    }

    // The game writes .launch-ok once it has opened the game files. A launch that never got there pauses the
    // automatic start until a launch succeeds again.
    void checkLastLaunch() {
        SharedPreferences p = prefs();
        if (!p.getBoolean(KEY_PENDING, false)) return;
        File d = dataDir();
        boolean ok = d != null && new File(d, LAUNCH_OK).isFile();
        p.edit().putBoolean(KEY_PENDING, false).putBoolean(KEY_FAILED, !ok).apply();
    }

    // Whether Play would start the game with readable files: the chosen folder, or assets.pak without one.
    boolean launchable() {
        if (hasChoice(prefs())) return gameSource(this, prefs()) != null;
        return hasAssetsPak();
    }

    boolean autoLaunchReady() {
        return prefs().getBoolean(KEY_AUTO, false) && launchable() && !prefs().getBoolean(KEY_FAILED, false);
    }

    void refresh() {
        if (preparing) return;
        SharedPreferences p = prefs();
        String saved = p.getString(KEY_FOLDER, null);
        boolean access = hasFileAccess(), files = filesMode(p);
        if (files) saved = name(p.getString(KEY_GAME_FILE, null));
        String folder = access && !files ? gameFolder(saved) : null;
        if (files && access && gameSource(this, p) != null) {
            String update = p.getString(KEY_UPDATE_FILE, null);
            status.setText("Game files\n" + name(p.getString(KEY_GAME_FILE, null)) + (update != null ? "\n+ " + name(update) : "")
                    + "\nKeys: " + name(p.getString(KEY_KEYS_FILE, null)));
            play.setEnabled(true);
        } else if (files && access) {
            status.setText("Some of the chosen game files are missing.\nChoose the game files again.");
            play.setEnabled(false);
        } else if (folder != null) {
            status.setText("Game folder\n" + folder + (hasAssetsPak() ? "\n\nassets.pak in the app's data folder is no longer needed." : ""));
            play.setEnabled(true);
        } else if (hasAssetsPak() && saved == null) {
            status.setText("Using assets.pak in the app's data folder.\nChoose your game folder to play from your dump instead.");
            play.setEnabled(true);
        } else if (saved != null && !access) {
            status.setText("Allow file access so the game can read\n" + saved);
            play.setEnabled(false);
        } else if (saved != null) {
            status.setText("This folder has no exefs/main and romfs/data:\n" + saved + "\n\nChoose the extracted game folder.");
            play.setEnabled(false);
        } else {
            status.setText("Choose your game files: the extracted game folder,\nor the XCI/NSP files and prod.keys.");
            play.setEnabled(false);
        }
        usePak.setVisibility(hasChoice(p) && hasAssetsPak() ? View.VISIBLE : View.GONE);

        boolean wanted = prefs().getBoolean(KEY_AUTO, false);
        boolean failed = prefs().getBoolean(KEY_FAILED, false);
        boolean paused = wanted && (!launchable() || failed);
        auto.setChecked(wanted && !paused);
        if (paused) {
            autoNote.setText(failed ? "Paused: the game couldn't open its files last time. It switches back on after the game starts again."
                                    : "Paused: the game files can't be read right now. It switches back on once they can.");
            autoNote.setVisibility(View.VISIBLE);
        } else if (wanted) {
            autoNote.setText("Starts the game as soon as the app opens. Press Back in the game to get here.");
            autoNote.setVisibility(View.VISIBLE);
        } else {
            autoNote.setVisibility(View.GONE);
        }

        String restored = SaveMirror.sync(this);  // keeps a copy in Documents that survives an uninstall
        File save = saveFile();
        boolean hasSave = save != null && save.isFile();
        exportSave.setEnabled(hasSave);
        saveInfo.setText((hasSave ? "Save from " + DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT)
                .format(new Date(save.lastModified())) : "No save yet. Import a Switch save (system_dat) to continue one.")
                + (restored != null ? "\n" + restored : SaveMirror.available() && hasSave
                   ? "\nA copy is kept in Documents/" + SaveMirror.FOLDER + "." : ""));
        (play.isEnabled() ? play : choose).requestFocus();
    }

    // ---- game folder ----

    // content://...tree/primary%3AGames%2FCatherine -> /storage/emulated/0/Games/Catherine (SD cards: /storage/<id>/...).
    static String treeToPath(Uri uri) {
        return idToPath(DocumentsContract.getTreeDocumentId(uri));
    }

    static String idToPath(String id) {
        int colon = id.indexOf(':');
        if (colon < 0) return null;
        String volume = id.substring(0, colon), rest = id.substring(colon + 1);
        String base = volume.equalsIgnoreCase("primary") ? Environment.getExternalStorageDirectory().getAbsolutePath()
                                                          : "/storage/" + volume;
        return rest.isEmpty() ? base : base + "/" + rest;
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (request == IMPORT_SAVE) {
            importSave(uri);
        } else if (request == EXPORT_SAVE) {
            exportSave(uri);
        }
    }

    // ---- saves ----

    void pickSaveToImport() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("*/*");
        try {
            startActivityForResult(pick, IMPORT_SAVE);
        } catch (Exception e) {
            status.setText("No file picker is available: " + e.getMessage());
        }
    }

    void pickExportTarget() {
        Intent pick = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("application/octet-stream");
        pick.putExtra(Intent.EXTRA_TITLE, "system_dat");
        try {
            startActivityForResult(pick, EXPORT_SAVE);
        } catch (Exception e) {
            status.setText("No file picker is available: " + e.getMessage());
        }
    }

    static byte[] readAll(InputStream in, int limit) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[1 << 16];
        int n;
        while ((n = in.read(buffer)) > 0) {
            out.write(buffer, 0, n);
            if (out.size() > limit) throw new Exception("the file is too large to be a save");
        }
        return out.toByteArray();
    }

    // A system_dat file, or a zip holding one (JKSV can export zips).
    byte[] readSave(Uri uri) throws Exception {
        byte[] bytes;
        try (InputStream in = getContentResolver().openInputStream(uri)) {
            if (in == null) throw new Exception("the file could not be opened");
            bytes = readAll(in, 64 << 20);
        }
        if (bytes.length >= 4 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3 && bytes[3] == 4) {
            try (ZipInputStream zip = new ZipInputStream(new java.io.ByteArrayInputStream(bytes))) {
                ZipEntry e;
                while ((e = zip.getNextEntry()) != null) {
                    String name = e.getName();
                    if (!e.isDirectory() && (name.equals("system_dat") || name.endsWith("/system_dat")))
                        return readAll(zip, SAVE_SIZE * 2);
                }
            }
            throw new Exception("the zip has no system_dat inside");
        }
        return bytes;
    }

    void importSave(Uri uri) {
        File target = saveFile();
        if (target == null) {
            status.setText("App storage is not available.");
            return;
        }
        try {
            byte[] save = readSave(uri);
            if (save.length != SAVE_SIZE)
                throw new Exception("this isn't a Catherine: Full Body Switch save. That file is system_dat, "
                        + SAVE_SIZE + " bytes; this one is " + save.length + " bytes.");
            String note = "";
            if (target.isFile()) {
                File backup = new File(target.getParentFile(), "save.dat.bak");
                copy(new FileInputStream(target), backup);
                note = "\nYour previous save is kept as save.dat.bak.";
            }
            File temporary = new File(target.getParentFile(), "save.dat.tmp");
            try (OutputStream out = new FileOutputStream(temporary)) { out.write(save); }
            if (!temporary.renameTo(target)) {
                target.delete();
                if (!temporary.renameTo(target)) throw new Exception("cannot write save.dat");
            }
            refresh();
            status.setText("Save imported." + note);
        } catch (Exception e) {
            refresh();
            status.setText("Could not import the save:\n" + e.getMessage());
        }
    }

    void exportSave(Uri uri) {
        File source = saveFile();
        try {
            if (source == null || !source.isFile()) throw new Exception("there is no save yet");
            try (InputStream in = new FileInputStream(source); OutputStream out = getContentResolver().openOutputStream(uri, "wt")) {
                if (out == null) throw new Exception("the destination could not be opened");
                byte[] buffer = new byte[1 << 16];
                int n;
                while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
            }
            refresh();
            status.setText("Save exported as a Switch system_dat.\nRestore it with JKSV or Checkpoint on a Switch, or import it here.");
        } catch (Exception e) {
            refresh();
            status.setText("Could not export the save:\n" + e.getMessage());
        }
    }

    static void copy(InputStream input, File to) throws Exception {
        try (InputStream in = input; OutputStream out = new FileOutputStream(to)) {
            byte[] buffer = new byte[1 << 16];
            int n;
            while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
        }
    }

    // ---- play ----

    void play() {
        if (preparing) return;
        preparing = true;
        play.setEnabled(false);
        choose.setEnabled(false);
        usePak.setEnabled(false);
        importSave.setEnabled(false);
        exportSave.setEnabled(false);
        auto.setEnabled(false);
        normalize.setEnabled(false);
        status.setText("Preparing game files…");
        final String folder = gameSource(this, prefs());
        new Thread(() -> {
            String error = null;
            try {
                copyBundledAssets();
            } catch (Exception e) {
                error = e.toString();
            }
            final String failure = error;
            runOnUiThread(() -> {
                preparing = false;
                if (failure != null) {
                    choose.setEnabled(true);
                    usePak.setEnabled(true);
                    importSave.setEnabled(true);
                    auto.setEnabled(true);
                    normalize.setEnabled(true);
                    refresh();
                    status.setText("Could not copy the game's bundled files:\n" + failure);
                    return;
                }
                File data = dataDir();
                if (data != null) new File(data, LAUNCH_OK).delete();
                prefs().edit().putBoolean(KEY_PENDING, true).apply();
                Intent game = new Intent(this, CatherineActivity.class);
                if (folder != null) game.putExtra(KEY_FOLDER, folder);
                startActivity(game);
                finish();
            });
        }).start();
    }

    // assets/bundled/** in the APK -> the data folder, once per installed version of the app.
    void copyBundledAssets() throws Exception {
        File data = dataDir();
        if (data == null) throw new Exception("external app storage is not available");
        PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
        String version = info.versionCode + "-" + info.lastUpdateTime;
        File stamp = new File(data, ".bundled-version");
        if (stamp.isFile() && version.equals(read(stamp))) return;
        copyTree(getAssets(), "bundled", data);
        try (OutputStream out = new FileOutputStream(stamp)) { out.write(version.getBytes("UTF-8")); }
    }

    static String name(String path) { return path == null ? "" : new File(path).getName(); }

    static String read(File f) {
        try (InputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) f.length()];
            int n = in.read(b);
            return new String(b, 0, Math.max(n, 0), "UTF-8");
        } catch (Exception e) {
            return "";
        }
    }

    static void copyTree(AssetManager assets, String from, File to) throws Exception {
        String[] children = assets.list(from);
        if (children != null && children.length > 0) {
            to.mkdirs();
            for (String child : children) copyTree(assets, from + "/" + child, new File(to, child));
            return;
        }
        File temporary = new File(to.getPath() + ".tmp");
        try (InputStream in = assets.open(from); OutputStream out = new FileOutputStream(temporary)) {
            byte[] buffer = new byte[1 << 16];
            int n;
            while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
        }
        if (!temporary.renameTo(to)) {
            to.delete();
            if (!temporary.renameTo(to)) throw new Exception("cannot write " + to);
        }
    }
}
