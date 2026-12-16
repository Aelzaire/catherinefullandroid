package com.catherine.port;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

// Changes the on-screen controls with a live preview: drag a control to move it, tap one to pick it, then change its
// size or hide it; the size and opacity of them all apply at once. Save writes TouchLayout's file. Used by
// TouchEditorActivity (start screen, over the start screen's background) and by CatherineActivity's paused menu
// (over the paused game, so the preview shows the real picture behind).
final class TouchEditor extends FrameLayout {
    interface Done { void onDone(boolean saved); }

    final TouchControls preview;
    final TouchLayout working;
    final Done done;
    final LinearLayout panel;
    final TextView selectedName, sizeValue, allSizeValue, opacityValue;
    final SeekBar size, allSize, opacity;
    final CheckBox hide;
    final Button resetOne;
    boolean updating;

    @SuppressLint("ClickableViewAccessibility")
    TouchEditor(Context c, Done done) {
        super(c);
        this.done = done;
        working = TouchLayout.load(c);
        setClickable(true);  // nothing under the editor takes touches

        preview = new TouchControls(c);
        preview.setLayout(working);
        preview.setEditing(true);
        preview.selectListener = this::showSelected;
        addView(preview, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        panel = new LinearLayout(c);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(Theme.card(c, 230));
        int pad = dp(14);
        panel.setPadding(pad, dp(8), pad, pad);

        // Title bar: drag it to move the panel off the controls being changed.
        TextView title = new TextView(c);
        title.setText("On-screen controls  ·  drag here to move this panel");
        title.setTextColor(Theme.PINK_LIGHT);
        title.setTextSize(13);
        title.setGravity(Gravity.CENTER);
        title.setPadding(0, dp(4), 0, dp(8));
        title.setOnTouchListener(new OnTouchListener() {
            float startX, startY, baseX, baseY;
            @Override
            public boolean onTouch(View v, MotionEvent e) {
                if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                    startX = e.getRawX(); startY = e.getRawY();
                    baseX = panel.getTranslationX(); baseY = panel.getTranslationY();
                } else if (e.getActionMasked() == MotionEvent.ACTION_MOVE) {
                    float maxX = (getWidth() - panel.getWidth()) / 2f, maxY = (getHeight() - panel.getHeight()) / 2f;
                    panel.setTranslationX(TouchLayout.clamp(baseX + e.getRawX() - startX, -maxX, maxX));
                    panel.setTranslationY(TouchLayout.clamp(baseY + e.getRawY() - startY, -maxY, maxY));
                }
                return true;
            }
        });
        panel.addView(title);

        selectedName = label(c, 16, Theme.TEXT);
        panel.addView(selectedName);

        sizeValue = label(c, 13, Theme.MUTED);
        size = slider(c, 30, v -> {
            if (preview.selected == null) return;
            working.setSize(preview.selected.id, 0.5f + v * 0.05f);
            preview.applyLayout();
            sizeValue.setText(percent("Size", working.size(preview.selected.id)));
        });
        panel.addView(sizeValue);
        panel.addView(size, wide());

        LinearLayout row = new LinearLayout(c);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        hide = Theme.checkBox(c, "Hide");
        hide.setOnClickListener(v -> {
            if (preview.selected == null) return;
            working.setHidden(preview.selected.id, hide.isChecked());
            preview.applyLayout();
        });
        row.addView(hide);
        resetOne = Theme.link(c, "Reset this control", v -> {
            if (preview.selected == null) return;
            working.reset(preview.selected.id);
            preview.applyLayout();
            showSelected(preview.selected);
        });
        row.addView(resetOne);
        panel.addView(row);

        View line = new View(c);
        line.setBackgroundColor(Color.argb(70, 255, 111, 174));
        LinearLayout.LayoutParams lineParams = new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, Math.max(1, dp(1)));
        lineParams.topMargin = dp(6);
        lineParams.bottomMargin = dp(6);
        panel.addView(line, lineParams);

        allSizeValue = label(c, 13, Theme.MUTED);
        allSize = slider(c, 30, v -> {
            working.setOverallSize(0.5f + v * 0.05f);
            preview.applyLayout();
            allSizeValue.setText(percent("All controls: size", working.overallSize()));
        });
        panel.addView(allSizeValue);
        panel.addView(allSize, wide());
        opacityValue = label(c, 13, Theme.MUTED);
        opacity = slider(c, 17, v -> {
            working.setOpacity(0.15f + v * 0.05f);
            preview.applyLayout();
            opacityValue.setText(percent("All controls: opacity", working.opacity()));
        });
        panel.addView(opacityValue);
        panel.addView(opacity, wide());

        LinearLayout buttons = new LinearLayout(c);
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        buttons.setPadding(0, dp(10), 0, 0);
        Button resetAll = Theme.button(c, "Reset all", false, v -> {
            working.resetAll();
            preview.applyLayout();
            showAll();
            showSelected(preview.selected);
        });
        Button cancel = Theme.button(c, "Cancel", false, v -> finish(false));
        Button save = Theme.button(c, "Save", true, v -> finish(true));
        save.setTextSize(17);
        buttons.addView(resetAll, weight(0));
        buttons.addView(cancel, weight(8));
        buttons.addView(save, weight(8));
        panel.addView(buttons, wide());

        LayoutParams panelParams = new LayoutParams(dp(380), LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        addView(panel, panelParams);

        showAll();
        showSelected(null);
    }

    void finish(boolean saved) {
        if (saved && !working.save(getContext())) {
            selectedName.setText("Could not save the layout");
            return;
        }
        done.onDone(saved);
    }

    void showAll() {
        updating = true;
        allSize.setProgress(Math.round((working.overallSize() - 0.5f) / 0.05f));
        opacity.setProgress(Math.round((working.opacity() - 0.15f) / 0.05f));
        allSizeValue.setText(percent("All controls: size", working.overallSize()));
        opacityValue.setText(percent("All controls: opacity", working.opacity()));
        updating = false;
    }

    void showSelected(TouchControls.Control c) {
        updating = true;
        boolean on = c != null;
        selectedName.setText(on ? c.name : "Tap a control to change it, or drag it to move it");
        size.setEnabled(on);
        hide.setEnabled(on);
        resetOne.setEnabled(on);
        size.setProgress(on ? Math.round((working.size(c.id) - 0.5f) / 0.05f) : 10);
        sizeValue.setText(on ? percent("Size", working.size(c.id)) : "Size");
        hide.setChecked(on && working.hidden(c.id));
        updating = false;
    }

    static String percent(String what, float v) { return what + ": " + Math.round(v * 100) + "%"; }

    interface Change { void on(int value); }

    SeekBar slider(Context c, int max, Change change) {
        SeekBar bar = new SeekBar(c);
        bar.setMax(max);
        bar.setProgressTintList(ColorStateList.valueOf(Theme.PINK));
        bar.setThumbTintList(ColorStateList.valueOf(Theme.PINK_LIGHT));
        bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar s, int value, boolean user) { if (!updating) change.on(value); }
            @Override public void onStartTrackingTouch(SeekBar s) {}
            @Override public void onStopTrackingTouch(SeekBar s) {}
        });
        return bar;
    }

    TextView label(Context c, int sp, int color) {
        TextView t = new TextView(c);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setPadding(0, dp(2), 0, dp(2));
        return t;
    }

    LinearLayout.LayoutParams wide() {
        return new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
    }

    LinearLayout.LayoutParams weight(int leftMargin) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
        p.leftMargin = dp(leftMargin);
        return p;
    }

    int dp(float v) { return (int) Theme.dp(getContext(), v); }
}
