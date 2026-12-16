package com.catherine.port;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

// The on-screen controls editor from the start screen ("On-screen controls"), full screen like the game.
public class TouchEditorActivity extends Activity {
    TouchEditor editor;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (Build.VERSION.SDK_INT >= 28)
            getWindow().getAttributes().layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        editor = new TouchEditor(this, savedLayout -> finish());
        editor.setBackground(Theme.background(this));
        setContentView(editor);
        immersive();
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) immersive();
    }

    void immersive() {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(0x1706);  // immersive sticky, fullscreen, hide navigation
        }
    }

    @Override
    public void onBackPressed() {
        finish();  // Back leaves without saving, like Cancel
    }
}
