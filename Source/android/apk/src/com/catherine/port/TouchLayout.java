package com.catherine.port;

import android.content.Context;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.Properties;

// The player's changes to the on-screen controls: for each control a move (as a fraction of the screen's width and
// height, so one layout suits the Fold's inner and outer screens), a size and whether it is hidden; and an overall
// size and opacity. Kept in a file rather than SharedPreferences because the game runs in its own process (":game"),
// and the start screen and the in-game menu both edit it.
final class TouchLayout {
    static final float MIN_SIZE = 0.5f, MAX_SIZE = 2f, MIN_OPACITY = 0.15f;

    final Properties values = new Properties();

    static File file(Context c) { return new File(c.getFilesDir(), "touch-layout.properties"); }

    static TouchLayout load(Context c) {
        TouchLayout layout = new TouchLayout();
        try (FileInputStream in = new FileInputStream(file(c))) {
            layout.values.load(in);
        } catch (Exception ignored) {
        }
        return layout;
    }

    boolean save(Context c) {
        File target = file(c), temp = new File(target.getPath() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(temp)) {
            values.store(out, "Catherine on-screen controls");
            out.getFD().sync();
        } catch (Exception e) {
            return false;
        }
        return temp.renameTo(target);
    }

    TouchLayout copy() {
        TouchLayout c = new TouchLayout();
        c.values.putAll(values);
        return c;
    }

    float get(String key, float fallback) {
        try {
            String v = values.getProperty(key);
            return v == null ? fallback : Float.parseFloat(v);
        } catch (NumberFormatException e) {
            return fallback;
        }
    }

    void set(String key, float value) { values.setProperty(key, Float.toString(value)); }

    float offsetX(String id) { return get(id + ".x", 0); }
    float offsetY(String id) { return get(id + ".y", 0); }
    float size(String id) { return clamp(get(id + ".size", 1), MIN_SIZE, MAX_SIZE); }
    boolean hidden(String id) { return get(id + ".hidden", 0) != 0; }
    float overallSize() { return clamp(get("all.size", 1), MIN_SIZE, MAX_SIZE); }
    float opacity() { return clamp(get("all.opacity", 1), MIN_OPACITY, 1); }

    void setOffset(String id, float x, float y) { set(id + ".x", x); set(id + ".y", y); }
    void setSize(String id, float size) { set(id + ".size", clamp(size, MIN_SIZE, MAX_SIZE)); }
    void setHidden(String id, boolean hidden) { set(id + ".hidden", hidden ? 1 : 0); }
    void setOverallSize(float size) { set("all.size", clamp(size, MIN_SIZE, MAX_SIZE)); }
    void setOpacity(float opacity) { set("all.opacity", clamp(opacity, MIN_OPACITY, 1)); }

    void reset(String id) {
        for (String suffix : new String[] { ".x", ".y", ".size", ".hidden" }) values.remove(id + suffix);
    }

    void resetAll() { values.clear(); }

    static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }
}
