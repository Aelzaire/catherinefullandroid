package com.catherine.port;

import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.system.Os;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

// The game. Runs in its own process (":game", AndroidManifest.xml) so the menu can end it and go back to the start
// screen. Back (or - and + together) opens a pink menu over the game, which pauses while it is open.
public class CatherineActivity extends SDLActivity {
    // Source/platform/platform_linux.inc: the menu holds the game like the background does; saves are flushed and
    // locked before the process ends.
    static native void nativeMenuOpen(boolean open);
    static native void nativeFreezeSaves();
    // On-screen controls (TouchControls): shown or not, the pad they hold, and the Button Prompts setting (5: Touch).
    static native void nativeTouchShown(boolean shown);
    static native void nativeTouchPad(long buttons, int lx, int ly, int rx, int ry);
    static native int nativePromptStyle();
    // The volume leveler (Source/platform/platform_linux.inc): "Even out volume" in this menu.
    static native void nativeAudioLeveler(boolean on);
    static final String KEY_LEVELER = "audioLeveler";
    static final int PROMPTS_TOUCH = 5;

    final Handler handler = new Handler(Looper.getMainLooper());
    FrameLayout menu;
    Button resume;
    CheckBox auto, leveler;
    boolean minusHeld, plusHeld, nativeReady;
    boolean ignoreKeyUps;  // the menu was opened with Minus+Plus: their releases must not press a menu item

    @Override
    protected void onCreate(Bundle saved) {
        // The game files chosen on the start screen (an extracted folder, or the list of XCI/NSP files and keys);
        // read by imports/base/asset_pak.cpp.
        String folder = getIntent() != null ? getIntent().getStringExtra(LauncherActivity.KEY_FOLDER) : null;
        if (folder == null) folder = LauncherActivity.gameSource(this, prefs());
        try {
            if (folder != null) Os.setenv("CATHERINE_GAME_FOLDER", folder, true);
        } catch (Exception ignored) {
        }
        super.onCreate(saved);
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        nativeReady = !SDLActivity.mBrokenLibraries;
        Window w = getWindow();
        if (Build.VERSION.SDK_INT >= 28)
            w.getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        immersive();
        if (nativeReady) {
            nativeAudioLeveler(prefs().getBoolean(KEY_LEVELER, false));
            touch = new TouchControls(this);
            touch.listener = (buttons, lx, ly, rx, ry) -> nativeTouchPad(buttons, lx, ly, rx, ry);
            touch.setVisibility(View.GONE);
            addContentView(touch, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            handler.post(touchPoll);
        }
    }

    // ---- on-screen controls ----

    TouchControls touch;
    final Runnable touchPoll = this::updateTouch;
    boolean touchGesture;  // the current gesture started on a control: the game does not see it

    // Shown when the Button Prompts setting is Touch, or when no controller is connected; hidden under the menu.
    // Checked twice a second, which also follows controllers coming and going.
    void updateTouch() {
        if (touch == null || isFinishing()) return;
        boolean show = !menuOpen() && !editorOpen() && (nativePromptStyle() == PROMPTS_TOUCH || !controllerConnected());
        boolean shown = touch.getVisibility() == View.VISIBLE;
        if (show != shown) {
            if (!show) touch.releaseAll();
            touch.setVisibility(show ? View.VISIBLE : View.GONE);
            if (show) touch.bringToFront();
            nativeTouchShown(show);
        }
        handler.postDelayed(touchPoll, 500);
    }

    static boolean controllerConnected() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device == null || device.isVirtual()) continue;
            int sources = device.getSources();
            if ((sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                    || (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
        }
        return false;
    }

    // Fingers on a control go to it. A gesture that starts away from the controls reaches the game untouched (taps in
    // menus); fingers that join it on a control still press that control.
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (touch == null || touch.getVisibility() != View.VISIBLE || menuOpen() || editorOpen())
            return super.dispatchTouchEvent(event);
        int action = event.getActionMasked(), index = event.getActionIndex(), id = event.getPointerId(index);
        switch (action) {
        case MotionEvent.ACTION_DOWN:
            touchGesture = touch.down(id, event.getX(index), event.getY(index));
            break;
        case MotionEvent.ACTION_POINTER_DOWN:
            touch.down(id, event.getX(index), event.getY(index));
            break;
        case MotionEvent.ACTION_MOVE:
            touch.moved(event);
            break;
        case MotionEvent.ACTION_POINTER_UP:
            touch.up(id);
            break;
        case MotionEvent.ACTION_UP:
            touch.up(id);
            break;
        case MotionEvent.ACTION_CANCEL:
            touch.releaseAll();
            break;
        }
        if (touchGesture) {
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) touchGesture = false;
            return true;
        }
        return super.dispatchTouchEvent(event);
    }

    // SDL asks for an orientation when the game opens its window: a resizable window got FULL_USER (follows the
    // phone's rotation setting) and a window taller than wide got portrait, which overrode the manifest on phones
    // whose natural orientation is portrait. The game only draws in landscape, so keep it there.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "avutil", "avcodec", "swscale", "main" };
    }

    @SuppressWarnings("deprecation")
    SharedPreferences prefs() { return getSharedPreferences(LauncherActivity.PREFS, MODE_MULTI_PROCESS); }

    // ---- full screen ----

    // Hide the status and navigation bars. Android brings them back after sleep or the home screen, which shrank the
    // game's surface; the renderer re-makes its swapchain when the size changes, and this puts the bars away again.
    @SuppressWarnings("deprecation")
    void immersive() {
        Window w = getWindow();
        if (Build.VERSION.SDK_INT >= 30) {
            w.setDecorFitsSystemWindows(false);
            WindowInsetsController c = w.getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }

    // ---- what Android does to the game, in its log ----

    void note(String text) { LauncherActivity.appendLog(this, text); }

    @Override
    protected void onStart() {
        super.onStart();
        note("game shown (start)");
    }

    @Override
    protected void onStop() {
        super.onStop();
        note("game hidden (stop)" + (isFinishing() ? ", finishing" : ""));
    }

    @Override
    protected void onDestroy() {
        note("game activity destroyed" + (isFinishing() ? " (finishing)" : " (by Android, not finishing)"));
        super.onDestroy();
    }

    @Override
    protected void onUserLeaveHint() {
        super.onUserLeaveHint();
        note("user left the game (home or app switch)");
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        note("Android asked the game to free memory (level " + level + ")");
    }

    @Override
    public void onLowMemory() {
        super.onLowMemory();
        note("Android reports the phone is low on memory");
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration c) {
        super.onConfigurationChanged(c);
        note("configuration changed: " + c);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        note("game started again while running");
    }

    @Override
    public void finish() {
        note("game finishing: " + android.util.Log.getStackTraceString(new Throwable()).replace('\n', ' '));
        super.finish();
    }

    @Override
    protected void onResume() {
        super.onResume();
        note("game resumed");
        if (touch != null && !editorOpen()) touch.setLayout(TouchLayout.load(this));
        immersive();
        handler.postDelayed(this::immersive, 600);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        note(hasFocus ? "game has focus" : "game lost focus");
        if (hasFocus) immersive();
    }

    // ---- vibration ----

    Vibrator vibrator;

    // Called from the game's rumble worker (Source/platform/platform_linux.inc): 0 stops, 1-255 is the strength.
    // A value holds until the next call, like the Switch's vibration values.
    public void vibrate(int strength) {
        try {
            if (vibrator == null) {
                vibrator = Build.VERSION.SDK_INT >= 31
                        ? ((VibratorManager) getSystemService(VIBRATOR_MANAGER_SERVICE)).getDefaultVibrator()
                        : (Vibrator) getSystemService(VIBRATOR_SERVICE);
            }
            if (vibrator == null || !vibrator.hasVibrator()) return;
            if (strength <= 0 || (!vibrator.hasAmplitudeControl() && strength < 96)) {  // on/off motors: skip faint rumble
                vibrator.cancel();
                return;
            }
            int amplitude = vibrator.hasAmplitudeControl() ? Math.min(strength, 255) : VibrationEffect.DEFAULT_AMPLITUDE;
            vibrator.vibrate(VibrationEffect.createOneShot(60000, amplitude));
        } catch (Exception ignored) {
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        note("game paused");
        if (vibrator != null) vibrator.cancel();
        if (touch != null) touch.releaseAll();
        SaveMirror.syncInBackground(this);  // copy the save outside the app's folder (survives an uninstall)
    }

    // ---- confessional polls (Source/polls/client.h, through platform_linux.inc) ----

    // One small POST to the poll service, on the poll's worker thread. No redirects; the reply is at most 48 bytes.
    // Returns null on any failure: the game then shows its built-in results.
    static String httpsPost(String url, String body, int timeoutMs) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setInstanceFollowRedirects(false);
            c.setConnectTimeout(timeoutMs);
            c.setReadTimeout(timeoutMs);
            c.setUseCaches(false);
            c.setRequestMethod("POST");
            c.setRequestProperty("Content-Type", "application/octet-stream");
            c.setRequestProperty("User-Agent", "Catherine-Full-Body/2.0");
            byte[] data = body.getBytes("UTF-8");
            c.setDoOutput(true);
            c.setFixedLengthStreamingMode(data.length);
            try (OutputStream out = c.getOutputStream()) { out.write(data); }
            if (c.getResponseCode() != 200) return null;
            byte[] reply = new byte[49];
            int n = 0;
            try (InputStream in = c.getInputStream()) {
                int r;
                while (n < reply.length && (r = in.read(reply, n, reply.length - n)) > 0) n += r;
            }
            return n > 48 ? null : new String(reply, 0, n, "UTF-8");
        } catch (Exception e) {
            return null;
        } finally {
            if (c != null) c.disconnect();
        }
    }

    // ---- menu ----

    boolean menuOpen() { return menu != null && menu.getVisibility() == View.VISIBLE; }

    // The menu keeps its own selection (the selected state draws the white ring) rather than Android focus: in touch
    // mode, or with a d-pad that reports as a hat axis, focus never reached the buttons and SDL kept the input.
    final java.util.ArrayList<View> items = new java.util.ArrayList<>();
    int selected;
    ScrollView scroll;
    float lastAxis;

    void select(int index) {
        if (items.isEmpty()) return;
        items.get(selected).setSelected(false);
        selected = Math.max(0, Math.min(items.size() - 1, index));
        View item = items.get(selected);
        item.setSelected(true);
        if (scroll != null) {
            android.graphics.Rect r = new android.graphics.Rect();
            item.getDrawingRect(r);
            scroll.offsetDescendantRectToMyCoords(item, r);
            scroll.requestChildRectangleOnScreen(scroll.getChildAt(0), r, false);
        }
    }

    final java.util.HashSet<Integer> selectDevices = new java.util.HashSet<>();

    boolean hasOwnSelect(KeyEvent event) {
        if (selectDevices.contains(event.getDeviceId())) return true;
        InputDevice d = event.getDevice();
        if (d == null) return false;
        boolean[] has = d.hasKeys(KeyEvent.KEYCODE_BUTTON_SELECT);
        return has.length > 0 && has[0];
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getKeyCode();
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
        if (editorOpen()) {
            // The editor works by touch; Back or B leaves it without saving, like its Cancel button.
            if (!down && event.getRepeatCount() == 0 && (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_B
                    || code == KeyEvent.KEYCODE_ESCAPE)) editor.finish(false);
            return true;
        }
        if (menuOpen()) {
            // Held buttons repeat their key-down: only a fresh press ends the ignoring.
            if (down && event.getRepeatCount() == 0) ignoreKeyUps = false;
            else if (ignoreKeyUps) return true;
            switch (code) {
            case KeyEvent.KEYCODE_BACK: case KeyEvent.KEYCODE_BUTTON_B: case KeyEvent.KEYCODE_ESCAPE:
                if (!down) closeMenu();
                return true;
            case KeyEvent.KEYCODE_DPAD_UP: case KeyEvent.KEYCODE_DPAD_LEFT:
                if (down) select(selected - 1);
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN: case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (down) select(selected + 1);
                return true;
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_DPAD_CENTER: case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_BUTTON_START:
                if (!down && !items.isEmpty() && items.get(selected).isEnabled()) items.get(selected).performClick();
                return true;
            default:
                return true;  // nothing reaches the paused game
            }
        }
        // Back from the system (button or gesture), or a gamepad's own Back button: the AYN Thor's built-in
        // "Odin Controller" sends it, and reports itself as an external gamepad. Some gamepads send Back for their
        // Minus button instead, so Back stays with the game on a gamepad that has no Select (Minus) key of its own.
        if (code == KeyEvent.KEYCODE_BUTTON_SELECT) selectDevices.add(event.getDeviceId());
        if (code == KeyEvent.KEYCODE_BACK && (!SDLControllerManager.isDeviceSDLJoystick(event.getDeviceId())
                || hasOwnSelect(event))) {
            if (!down && event.getRepeatCount() == 0) openMenu();
            return true;
        }
        // Minus and Plus together open it too (the game still sees the presses).
        if (code == KeyEvent.KEYCODE_BUTTON_SELECT) minusHeld = down;
        if (code == KeyEvent.KEYCODE_BUTTON_START) plusHeld = down;
        if (down && minusHeld && plusHeld && event.getRepeatCount() == 0) {
            minusHeld = plusHeld = false;
            ignoreKeyUps = true;
            handler.post(this::openMenu);
        }
        return super.dispatchKeyEvent(event);
    }

    // D-pads that report as a hat, and the left stick, move the selection while the menu is open.
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (!menuOpen()) return super.dispatchGenericMotionEvent(event);
        if ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                && event.getAction() == MotionEvent.ACTION_MOVE) {
            float y = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            if (Math.abs(y) < 0.5f) y = event.getAxisValue(MotionEvent.AXIS_Y);
            int step = y > 0.5f ? 1 : y < -0.5f ? -1 : 0;
            int last = lastAxis > 0.5f ? 1 : lastAxis < -0.5f ? -1 : 0;
            if (step != 0 && step != last) select(selected + step);
            lastAxis = y;
            return true;
        }
        return true;
    }

    @Override
    public void onBackPressed() {
        if (editorOpen()) editor.finish(false);
        else if (menuOpen()) closeMenu();
        else openMenu();
    }

    void buildMenu() {
        menu = new FrameLayout(this);
        menu.setBackgroundColor(Color.argb(170, 8, 2, 8));
        menu.setClickable(true);  // keep touches off the game

        // Logo on the left, actions on the right: short landscape screens fit it, and it scrolls if they don't.
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setBackground(Theme.card(this, 235));
        int pad = (int) Theme.dp(this, 24);
        card.setPadding(pad, pad, pad, pad);

        LinearLayout brand = new LinearLayout(this);
        brand.setOrientation(LinearLayout.VERTICAL);
        brand.setGravity(Gravity.CENTER_HORIZONTAL);
        brand.addView(Theme.logo(this), new LinearLayout.LayoutParams((int) Theme.dp(this, 230), LinearLayout.LayoutParams.WRAP_CONTENT));
        TextView paused = new TextView(this);
        paused.setText("Paused");
        paused.setTextColor(Theme.PINK_LIGHT);
        paused.setTextSize(14);
        paused.setLetterSpacing(0.3f);
        paused.setGravity(Gravity.CENTER);
        paused.setPadding(0, (int) Theme.dp(this, 12), 0, 0);
        brand.addView(paused);
        LinearLayout.LayoutParams brandParams = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        brandParams.rightMargin = (int) Theme.dp(this, 24);
        card.addView(brand, brandParams);

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.VERTICAL);
        int width = (int) Theme.dp(this, 300);
        resume = Theme.button(this, "Resume", true, v -> closeMenu());
        actions.addView(resume, params(width, 0));
        Button controls = Theme.button(this, "On-screen controls", false, v -> openEditor());
        actions.addView(controls, params(width, 10));
        auto = Theme.checkBox(this, "Launch straight into the game");
        auto.setOnClickListener(v -> {
            SharedPreferences.Editor edit = prefs().edit().putBoolean(LauncherActivity.KEY_AUTO, auto.isChecked());
            if (auto.isChecked()) edit.putBoolean(LauncherActivity.KEY_FAILED, false);
            edit.commit();
        });
        actions.addView(auto, params(width, 10));
        leveler = Theme.checkBox(this, "Even out volume");
        leveler.setOnClickListener(v -> {
            prefs().edit().putBoolean(KEY_LEVELER, leveler.isChecked()).commit();
            if (nativeReady) nativeAudioLeveler(leveler.isChecked());
        });
        actions.addView(leveler, params(width, 10));
        Button setup = Theme.button(this, "Game files & saves", false, v -> leave(true));
        actions.addView(setup, params(width, 10));
        Button quit = Theme.button(this, "Quit game", false, v -> leave(false));
        actions.addView(quit, params(width, 10));
        items.clear();
        items.add(resume);
        items.add(auto);
        items.add(leveler);
        items.add(setup);
        items.add(quit);
        for (View item : items) item.setFocusable(false);  // the selection above, not Android focus
        card.addView(actions);

        scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.addView(card);
        menu.addView(scroll, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        addContentView(menu, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }

    LinearLayout.LayoutParams params(int width, int top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(width, LinearLayout.LayoutParams.WRAP_CONTENT);
        p.topMargin = (int) Theme.dp(this, top);
        return p;
    }

    // ---- on-screen controls editor, from the paused menu: the game stays paused behind it as the preview ----

    TouchEditor editor;

    boolean editorOpen() { return editor != null; }

    void openEditor() {
        if (editorOpen() || menu == null) return;
        menu.setVisibility(View.GONE);  // still paused: nativeMenuOpen stays true
        editor = new TouchEditor(this, saved -> {
            ViewGroup parent = (ViewGroup) editor.getParent();
            if (parent != null) parent.removeView(editor);
            editor = null;
            if (touch != null) touch.setLayout(TouchLayout.load(this));
            menu.setVisibility(View.VISIBLE);
            menu.bringToFront();
            select(selected);
        });
        editor.setBackgroundColor(android.graphics.Color.argb(60, 0, 0, 0));
        addContentView(editor, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        editor.bringToFront();
    }

    void openMenu() {
        if (menuOpen()) return;
        if (menu == null) buildMenu();
        auto.setChecked(prefs().getBoolean(LauncherActivity.KEY_AUTO, false));
        leveler.setChecked(prefs().getBoolean(KEY_LEVELER, false));
        menu.setVisibility(View.VISIBLE);
        menu.bringToFront();
        lastAxis = 0;
        selected = 0;
        for (View item : items) item.setSelected(false);
        select(0);
        scroll.scrollTo(0, 0);
        if (vibrator != null) vibrator.cancel();
        if (touch != null && touch.getVisibility() == View.VISIBLE) {
            touch.releaseAll();
            touch.setVisibility(View.GONE);
            nativeTouchShown(false);
        }
        if (nativeReady) nativeMenuOpen(true);
    }

    void closeMenu() {
        if (!menuOpen()) return;
        menu.setVisibility(View.GONE);
        if (nativeReady) nativeMenuOpen(false);
        if (SDLActivity.mSurface != null) SDLActivity.mSurface.requestFocus();
        immersive();
        handler.removeCallbacks(touchPoll);
        updateTouch();
    }

    // Ends the game: saves are flushed and locked first (a save being written finishes), then the process exits.
    // With toSetup the start screen opens without starting the game again.
    void leave(boolean toSetup) {
        menu.setEnabled(false);
        new Thread(() -> {
            Thread flush = new Thread(() -> { if (nativeReady) nativeFreezeSaves(); });
            flush.start();
            try { flush.join(3000); } catch (InterruptedException ignored) {}
            runOnUiThread(() -> {
                if (toSetup) {
                    Intent start = new Intent(this, LauncherActivity.class);
                    start.putExtra(LauncherActivity.EXTRA_STAY, true);
                    start.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                    startActivity(start);
                }
                finishAndRemoveTask();
                handler.postDelayed(() -> Process.killProcess(Process.myPid()), 300);
            });
        }).start();
    }
}
