package com.catherine.port;

import android.content.Context;
import android.os.Build;
import android.os.Environment;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

// Android deletes the app's own data folder (Android/data/<package>/files) when the app is uninstalled, and save.dat
// lives there. With all-files access a copy is kept in Documents/Catherine Full Body/, which survives an uninstall:
// - the app has no save.dat but the copy exists: the copy is restored (first start after a reinstall);
// - otherwise a newer or different save.dat replaces the copy (the previous copy is kept as save.dat.bak).
final class SaveMirror {
    static final String FOLDER = "Catherine Full Body";

    static File folder() {
        return new File(new File(Environment.getExternalStorageDirectory(), Environment.DIRECTORY_DOCUMENTS), FOLDER);
    }

    static boolean available() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }

    // Returns a short note for the start screen, or null when nothing changed.
    static synchronized String sync(Context c) {
        if (!available()) return null;
        File data = c.getExternalFilesDir(null);
        if (data == null) return null;
        File local = new File(data, "save.dat"), dir = folder(), copy = new File(dir, "save.dat");
        try {
            if (!local.isFile()) {
                if (copy.isFile() && copy.length() == LauncherActivity.SAVE_SIZE) {
                    data.mkdirs();
                    copyAtomic(copy, local);
                    local.setLastModified(copy.lastModified());
                    return "Save restored from Documents/" + FOLDER + ".";
                }
                return null;
            }
            if (local.length() != LauncherActivity.SAVE_SIZE) return null;  // not a complete save; leave the copy alone
            if (copy.isFile() && copy.length() == local.length() && copy.lastModified() >= local.lastModified() &&
                sameBytes(copy, local)) return null;
            if (!dir.isDirectory() && !dir.mkdirs()) return null;
            if (copy.isFile()) {
                File previous = new File(dir, "save.dat.bak");
                previous.delete();
                copy.renameTo(previous);
            }
            copyAtomic(local, copy);
            copy.setLastModified(local.lastModified());
        } catch (Exception e) {
            android.util.Log.w("Catherine", "save copy: " + e);
        }
        return null;
    }

    static void syncInBackground(Context c) {
        final Context app = c.getApplicationContext();
        new Thread(() -> sync(app), "save-mirror").start();
    }

    static void copyAtomic(File from, File to) throws Exception {
        File temporary = new File(to.getParentFile(), to.getName() + ".tmp");
        try (InputStream in = new FileInputStream(from); OutputStream out = new FileOutputStream(temporary)) {
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
            ((FileOutputStream) out).getFD().sync();
        }
        if (!temporary.renameTo(to)) throw new Exception("cannot write " + to);
    }

    static boolean sameBytes(File a, File b) throws Exception {
        if (a.length() != b.length()) return false;
        try (InputStream x = new FileInputStream(a); InputStream y = new FileInputStream(b)) {
            byte[] p = new byte[65536], q = new byte[65536];
            for (;;) {
                int n = fill(x, p), m = fill(y, q);
                if (n != m) return false;
                for (int i = 0; i < n; i++) if (p[i] != q[i]) return false;
                if (n < p.length) return true;
            }
        }
    }

    static int fill(InputStream in, byte[] b) throws Exception {  // API 29: no readNBytes
        int n = 0;
        for (int r; n < b.length && (r = in.read(b, n, b.length - n)) > 0;) n += r;
        return n;
    }
}
