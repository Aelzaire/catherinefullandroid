package com.catherine.port;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.util.Locale;

// "Choose game files": the extracted game folder (exefs/ and romfs/), or the XCI/NSP files and the optional update with
// the console's prod.keys. The XCI/NSP files are read in place by the game (Source/shader_translator_android/Container.cs).
public class GameFilesActivity extends Activity {
    static final int PICK_FOLDER = 1, PICK_GAME = 2, PICK_UPDATE = 3, PICK_KEYS = 4;
    static final String BUILD_ID = "93A79C77DA81F7F15DB021C5C7431EB46863D89C";

    TextView status;
    Button folder, game, update, keys, use;
    String gamePath, updatePath, keysPath;
    String checkedGame;   // the game file builtIn was worked out for
    boolean builtIn;      // the game file already holds the update (an XCI or NSP with it merged in)

    float dp(float v) { return Theme.dp(this, v); }

    @SuppressWarnings("deprecation")
    SharedPreferences prefs() { return getSharedPreferences(LauncherActivity.PREFS, MODE_MULTI_PROCESS); }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        SharedPreferences p = prefs();
        gamePath = p.getString(LauncherActivity.KEY_GAME_FILE, null);
        updatePath = p.getString(LauncherActivity.KEY_UPDATE_FILE, null);
        keysPath = p.getString(LauncherActivity.KEY_KEYS_FILE, null);

        FrameLayout root = new FrameLayout(this);
        root.setBackground(Theme.background(this));
        boolean wide = getResources().getDisplayMetrics().widthPixels > getResources().getDisplayMetrics().heightPixels;
        int pad = (int) dp(24);

        LinearLayout columns = new LinearLayout(this);
        columns.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        columns.setGravity(Gravity.CENTER);
        columns.setPadding(pad, pad, pad, pad);

        // Left: which release the files must be.
        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.VERTICAL);
        info.setGravity(Gravity.CENTER_HORIZONTAL);
        info.addView(Theme.logo(this), new LinearLayout.LayoutParams((int) dp(260), LinearLayout.LayoutParams.WRAP_CONTENT));

        TextView title = text("Choose game files", 22, Theme.TEXT);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        title.setPadding(0, (int) dp(10), 0, (int) dp(10));
        info.addView(title);

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(Theme.card(this, 130));
        card.setPadding((int) dp(18), (int) dp(14), (int) dp(18), (int) dp(14));
        card.addView(text("Supported versions of the game:", 14, Theme.MUTED));
        TextView release = text("Catherine: Full Body (Nintendo Switch)\nWestern release, with or without the 1.0.1 update\nJapanese release\nChinese / Korean release", 16, Theme.TEXT);
        release.setPadding(0, (int) dp(6), 0, (int) dp(8));
        card.addView(release);
        card.addView(text("Western 1.0.1 build ID", 12, Theme.MUTED));
        TextView build = text(BUILD_ID, 12, Theme.PINK_LIGHT);
        build.setTypeface(Typeface.MONOSPACE);
        build.setTextIsSelectable(false);
        card.addView(build);
        TextView other = text("The game finds the region by itself. Use the game you dumped from your own Switch, as an extracted folder "
                + "(exefs and romfs) or as XCI/NSP files with your console's prod.keys. The update is optional and only "
                + "used by the Western release; an XCI with it built in needs no separate update NSP.", 12, Theme.MUTED);
        other.setPadding(0, (int) dp(8), 0, 0);
        card.addView(other);
        info.addView(card, new LinearLayout.LayoutParams((int) dp(400), LinearLayout.LayoutParams.WRAP_CONTENT));

        // Right: the two ways to give the game.
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.VERTICAL);
        actions.setGravity(Gravity.CENTER_HORIZONTAL);
        int width = (int) dp(360);

        actions.addView(text("Extracted game folder", 13, Theme.MUTED), params(width, 0));
        folder = Theme.button(this, "Choose folder", false, v -> pick(PICK_FOLDER));
        actions.addView(folder, params(width, 6));
        TextView folderNote = text("The folder holding exefs and romfs. A folder with your XCI/NSP files and prod.keys works too.", 12, Theme.MUTED);
        actions.addView(folderNote, params(width, 4));

        actions.addView(text("Or XCI / NSP files", 13, Theme.MUTED), params(width, 20));
        game = Theme.button(this, "", false, v -> pick(PICK_GAME));
        actions.addView(game, params(width, 6));
        update = Theme.button(this, "", false, v -> pick(PICK_UPDATE));
        actions.addView(update, params(width, 10));
        keys = Theme.button(this, "", false, v -> pick(PICK_KEYS));
        actions.addView(keys, params(width, 10));
        use = Theme.button(this, "Use these files", true, v -> useFiles());
        actions.addView(use, params(width, 14));

        status = text("", 13, Theme.TEXT);
        status.setPadding(0, (int) dp(10), 0, 0);
        actions.addView(status, params(width, 0));

        Button back = Theme.link(this, "Back", v -> finish());
        actions.addView(back, params(width, 8));

        ScrollView left = new ScrollView(this), right = new ScrollView(this);
        left.addView(info);
        right.addView(actions);
        if (wide) {
            LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
            half.gravity = Gravity.CENTER_VERTICAL;
            columns.addView(centered(left), half);
            LinearLayout.LayoutParams other2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
            other2.gravity = Gravity.CENTER_VERTICAL;
            columns.addView(centered(right), other2);
            root.addView(columns, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        } else {
            LinearLayout both = new LinearLayout(this);
            both.setOrientation(LinearLayout.VERTICAL);
            both.setGravity(Gravity.CENTER_HORIZONTAL);
            both.setPadding(pad, pad, pad, pad);
            both.addView(info);
            LinearLayout.LayoutParams below = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            below.topMargin = (int) dp(20);
            both.addView(actions, below);
            ScrollView all = new ScrollView(this);
            all.addView(both);
            root.addView(all);
        }
        setContentView(root);
        refresh();
        (LauncherActivity.filesMode(prefs()) ? game : folder).requestFocus();
    }

    FrameLayout centered(View v) {
        FrameLayout holder = new FrameLayout(this);
        holder.addView(v, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        return holder;
    }

    TextView text(String s, float size, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.1f);
        return t;
    }

    LinearLayout.LayoutParams params(int width, int top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT);
        p.topMargin = (int) dp(top);
        return p;
    }

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
    }

    static String label(String what, String path, String empty) {
        return what + ": " + (path != null ? LauncherActivity.name(path) : empty);
    }

    void refresh() {
        game.setText(label("Game", gamePath, "choose XCI or NSP"));
        if (gamePath == null ? checkedGame != null : !gamePath.equals(checkedGame)) {
            checkedGame = gamePath;
            builtIn = gamePath != null && hasBuiltInUpdate(gamePath);
        }
        if (builtIn) {
            updatePath = null;
            update.setText("Update: built into the game file");
            update.setEnabled(false);
        } else {
            update.setText(label("Update (optional)", updatePath, "choose NSP"));
            update.setEnabled(true);
        }
        keys.setText(label("Keys", keysPath, "choose prod.keys"));
        use.setEnabled(gamePath != null && keysPath != null);
        if (!LauncherActivity.hasFileAccess())
            status.setText("Catherine needs \"All files access\" to read the game where it lies. Choosing a file or folder asks for it.");
    }

    boolean askForAccess() {
        if (LauncherActivity.hasFileAccess()) return false;
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (Exception e) {
            startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        }
        status.setText("Allow \"All files access\" for Catherine, then come back and choose again.");
        return true;
    }

    void pick(int what) {
        if (askForAccess()) return;
        Intent intent;
        if (what == PICK_FOLDER) {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        } else {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
        }
        try {
            startActivityForResult(intent, what);
        } catch (Exception e) {
            status.setText("No file picker is available: " + e.getMessage());
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (request == PICK_FOLDER) {
            chooseFolder(LauncherActivity.treeToPath(uri));
            return;
        }
        String path = documentToPath(this, uri);
        if (path == null || !new File(path).isFile()) {
            status.setText("That file can't be opened by path. Pick it from the device's storage (not from Recent), "
                    + "or use Choose folder on the folder that holds it.");
            return;
        }
        String lower = path.toLowerCase(Locale.ROOT);
        if (request == PICK_KEYS) {
            keysPath = path;
        } else if (lower.endsWith(".nsz") || lower.endsWith(".xcz")) {
            status.setText("Compressed NSZ/XCZ files aren't supported. Use the uncompressed NSP or XCI.");
            return;
        } else if (request == PICK_GAME) {
            gamePath = path;
            if (updatePath != null && updatePath.equals(path)) updatePath = null;
            fillFrom(new File(path).getParentFile());
        } else if (request == PICK_UPDATE) {
            updatePath = path;
            if (keysPath == null) fillFrom(new File(path).getParentFile());
        }
        status.setText("");
        refresh();
    }

    // A folder: the extracted game, or one holding the XCI/NSP files (and maybe prod.keys).
    void chooseFolder(String path) {
        String extracted = LauncherActivity.gameFolder(path);
        if (extracted != null) {
            prefs().edit().putString(LauncherActivity.KEY_FOLDER, extracted).remove(LauncherActivity.KEY_SOURCE)
                    .putBoolean(LauncherActivity.KEY_FAILED, false).commit();
            finish();
            return;
        }
        File dir = path == null ? null : new File(path);
        String before = gamePath;
        gamePath = null;
        updatePath = null;
        fillFrom(dir);
        if (gamePath == null) {
            gamePath = before;
            status.setText("This folder has no exefs and romfs folders and no XCI or NSP files:\n" + path);
        } else {
            status.setText(keysPath == null ? "Found the game files. Now choose your prod.keys." : "Found the game files.");
        }
        refresh();
    }

    // Fills in what's missing from the files in dir: the game, the update and prod.keys. Which file is the game and
    // which is the update doesn't matter to the game (it tells them apart by title ID); this only sets the labels.
    void fillFrom(File dir) {
        File[] files = dir == null ? null : dir.listFiles();
        if (files != null) {
            for (File f : files) {
                if (!f.isFile()) continue;
                String n = f.getName().toLowerCase(Locale.ROOT);
                boolean container = n.endsWith(".nsp") || n.endsWith(".xci");
                boolean isUpdate = n.endsWith(".nsp") && (n.contains("update") || n.contains("[upd]") || n.contains("v131072")
                        || n.contains("v65536") || n.contains("0100bf00112c0800"));
                if (isUpdate && updatePath == null && !f.getAbsolutePath().equals(gamePath)) updatePath = f.getAbsolutePath();
                else if (container && !isUpdate && gamePath == null) gamePath = f.getAbsolutePath();
                else if (keysPath == null && (n.equals("prod.keys") || n.equals("keys.txt") || n.equals("keys.dat")))
                    keysPath = f.getAbsolutePath();
            }
        }
        if (gamePath == null && updatePath != null) {  // only one file that looked like an update: call it the game
            gamePath = updatePath;
            updatePath = null;
        }
        if (keysPath == null) {
            File storage = Environment.getExternalStorageDirectory();
            for (String candidate : new String[] { "switch/prod.keys", "Download/prod.keys", "prod.keys" }) {
                File f = new File(storage, candidate);
                if (f.isFile()) { keysPath = f.getAbsolutePath(); break; }
            }
        }
    }

    void useFiles() {
        if (gamePath == null || keysPath == null) return;
        SharedPreferences.Editor e = prefs().edit()
                .putString(LauncherActivity.KEY_SOURCE, LauncherActivity.SOURCE_FILES)
                .putString(LauncherActivity.KEY_GAME_FILE, gamePath)
                .putString(LauncherActivity.KEY_KEYS_FILE, keysPath)
                .putBoolean(LauncherActivity.KEY_FAILED, false);
        if (updatePath != null) e.putString(LauncherActivity.KEY_UPDATE_FILE, updatePath);
        else e.remove(LauncherActivity.KEY_UPDATE_FILE);  // an XCI with the update built in
        e.commit();
        finish();
    }

    // Whether an XCI/NSP also holds the update: a second content meta (.cnmt.nca), or the update's ticket. Only the
    // file tables are read; the game itself tells base and update apart by their contents.
    static boolean hasBuiltInUpdate(String path) {
        try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(path, "r")) {
            long base = 0;
            boolean hfs = false;
            if (f.length() >= 0x200) {
                byte[] magic = new byte[4];
                f.seek(0x100);
                f.readFully(magic);
                if (new String(magic, "US-ASCII").equals("HEAD")) {
                    f.seek(0x130);
                    long root = readLong(f);
                    for (Object[] e : table(f, root, true))
                        if ("secure".equals(e[0])) { base = (Long) e[1]; hfs = true; }
                    if (!hfs) return false;
                }
            }
            int metas = 0;
            for (Object[] e : table(f, base, hfs)) {
                String n = ((String) e[0]).toLowerCase(Locale.ROOT);
                if (n.endsWith(".cnmt.nca")) metas++;
                if (n.startsWith("0100bf00112c0800") && n.endsWith(".tik")) return true;
            }
            return metas >= 2;
        } catch (Exception e) {
            return false;
        }
    }

    static long readLong(java.io.RandomAccessFile f) throws java.io.IOException {
        long v = 0;
        for (int i = 0; i < 8; i++) v |= (long) f.read() << (8 * i);
        return v;
    }

    // A PFS0/HFS0 file table at base: {name, absolute data offset}.
    static java.util.List<Object[]> table(java.io.RandomAccessFile f, long base, boolean hfs) throws java.io.IOException {
        byte[] head = new byte[16];
        f.seek(base);
        f.readFully(head);
        java.nio.ByteBuffer h = java.nio.ByteBuffer.wrap(head).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        int count = h.getInt(4), strings = h.getInt(8), size = hfs ? 0x40 : 0x18;
        if (count < 0 || count > 10000 || strings < 0 || strings > (1 << 20)) throw new java.io.IOException("bad table");
        byte[] t = new byte[count * size + strings];
        f.readFully(t);
        java.nio.ByteBuffer b = java.nio.ByteBuffer.wrap(t).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        long data = base + 16 + t.length;
        java.util.List<Object[]> out = new java.util.ArrayList<>();
        for (int i = 0; i < count; i++) {
            long offset = b.getLong(i * size);
            int name = count * size + b.getInt(i * size + 16), end = name;
            while (end < t.length && t[end] != 0) end++;
            out.add(new Object[] { new String(t, name, end - name, "UTF-8"), data + offset });
        }
        return out;
    }

    // A picked document as a file path: storage volumes (primary:dir/file), and the Downloads provider.
    static String documentToPath(Context c, Uri uri) {
        try {
            String authority = uri.getAuthority(), id = DocumentsContract.getDocumentId(uri);
            if ("com.android.externalstorage.documents".equals(authority)) return LauncherActivity.idToPath(id);
            if ("com.android.providers.downloads.documents".equals(authority)) {
                if (id.startsWith("raw:")) return id.substring(4);
                String name = displayName(c, uri);
                if (name != null) {
                    File f = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), name);
                    if (f.isFile()) return f.getAbsolutePath();
                }
            }
            if (id.startsWith("/") && new File(id).isFile()) return id;  // some file managers use the path as the ID
            int colon = id.indexOf(':');
            if (colon > 0 && id.substring(colon + 1).startsWith("/") && new File(id.substring(colon + 1)).isFile())
                return id.substring(colon + 1);
        } catch (Exception ignored) {
        }
        return null;
    }

    static String displayName(Context c, Uri uri) {
        try (Cursor cursor = c.getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) return cursor.getString(0);
        } catch (Exception ignored) {
        }
        return null;
    }
}
