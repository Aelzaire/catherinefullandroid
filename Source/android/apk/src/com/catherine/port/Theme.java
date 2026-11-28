package com.catherine.port;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.TypedValue;
import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.ImageView;

// The pink look shared by the start screen (LauncherActivity) and the in-game menu (CatherineActivity).
final class Theme {
    static final int PINK = Color.rgb(255, 43, 125), PINK_DEEP = Color.rgb(200, 24, 94),
            PINK_LIGHT = Color.rgb(255, 208, 228), TEXT = Color.rgb(255, 236, 244), MUTED = Color.rgb(201, 169, 188);

    private Theme() {}

    static float dp(Context c, float v) {
        return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, c.getResources().getDisplayMetrics());
    }

    static Drawable background(Context c) {
        GradientDrawable base = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] { Color.rgb(46, 14, 38), Color.rgb(24, 8, 22), Color.rgb(10, 5, 12) });
        GradientDrawable glow = new GradientDrawable();
        glow.setGradientType(GradientDrawable.RADIAL_GRADIENT);
        glow.setColors(new int[] { Color.argb(90, 255, 43, 125), Color.argb(0, 255, 43, 125) });
        glow.setGradientRadius(dp(c, 520));
        glow.setGradientCenter(0.3f, 0.45f);
        return new LayerDrawable(new Drawable[] { base, glow });
    }

    static Drawable card(Context c, int alpha) {
        GradientDrawable d = new GradientDrawable();
        d.setCornerRadius(dp(c, 18));
        d.setColor(Color.argb(alpha, 20, 6, 18));
        d.setStroke((int) dp(c, 1), Color.argb(110, 255, 111, 174));
        return d;
    }

    static GradientDrawable pill(Context c, int[] fill, int stroke, int strokeColor) {
        GradientDrawable d = fill.length > 1
                ? new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, fill) : new GradientDrawable();
        if (fill.length == 1) d.setColor(fill[0]);
        d.setCornerRadius(dp(c, 26));
        if (stroke > 0) d.setStroke(stroke, strokeColor);
        return d;
    }

    static Drawable buttonBackground(Context c, boolean primary) {
        StateListDrawable s = new StateListDrawable();
        int ring = (int) dp(c, 3);
        if (primary) {
            int[] fill = { Color.rgb(255, 92, 158), PINK_DEEP };
            int[] lit = { Color.rgb(255, 140, 192), Color.rgb(232, 48, 122) };
            s.addState(new int[] { -android.R.attr.state_enabled }, pill(c, new int[] { Color.argb(90, 200, 24, 94) }, 0, 0));
            s.addState(new int[] { android.R.attr.state_pressed }, pill(c, lit, ring, Color.WHITE));
            s.addState(new int[] { android.R.attr.state_focused }, pill(c, lit, ring, Color.WHITE));
            s.addState(new int[] { android.R.attr.state_selected }, pill(c, lit, ring, Color.WHITE));
            s.addState(new int[] {}, pill(c, fill, 0, 0));
        } else {
            int line = (int) dp(c, 2);
            s.addState(new int[] { -android.R.attr.state_enabled }, pill(c, new int[] { Color.argb(30, 255, 111, 174) }, line, Color.argb(60, 255, 111, 174)));
            s.addState(new int[] { android.R.attr.state_pressed }, pill(c, new int[] { PINK }, ring, Color.WHITE));
            s.addState(new int[] { android.R.attr.state_focused }, pill(c, new int[] { PINK }, ring, Color.WHITE));
            s.addState(new int[] { android.R.attr.state_selected }, pill(c, new int[] { PINK }, ring, Color.WHITE));
            s.addState(new int[] {}, pill(c, new int[] { Color.argb(40, 255, 111, 174) }, line, PINK));
        }
        return s;
    }

    static Drawable focusRing(Context c) {
        StateListDrawable s = new StateListDrawable();
        GradientDrawable on = new GradientDrawable();
        on.setCornerRadius(dp(c, 14));
        on.setColor(Color.argb(60, 255, 43, 125));
        on.setStroke((int) dp(c, 2), PINK);
        s.addState(new int[] { android.R.attr.state_focused }, on);
        s.addState(new int[] { android.R.attr.state_pressed }, on);
        s.addState(new int[] { android.R.attr.state_selected }, on);
        s.addState(new int[] {}, new GradientDrawable());
        return s;
    }

    static ColorStateList textColors(int normal, int lit) {
        return new ColorStateList(new int[][] { { -android.R.attr.state_enabled }, { android.R.attr.state_focused },
                { android.R.attr.state_pressed }, { android.R.attr.state_selected }, {} },
                new int[] { Color.argb(110, 255, 236, 244), lit, lit, lit, normal });
    }

    static Button button(Context c, String text, boolean primary, View.OnClickListener click) {
        Button b = new Button(c);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(primary ? 22 : 17);
        b.setTypeface(Typeface.create("sans-serif-medium", primary ? Typeface.BOLD : Typeface.NORMAL));
        b.setTextColor(primary ? textColors(Color.WHITE, Color.WHITE) : textColors(PINK_LIGHT, Color.WHITE));
        b.setBackground(buttonBackground(c, primary));
        b.setStateListAnimator(null);
        b.setPadding((int) dp(c, 18), (int) dp(c, primary ? 16 : 12), (int) dp(c, 18), (int) dp(c, primary ? 16 : 12));
        b.setFocusable(true);
        b.setOnClickListener(click);
        return b;
    }

    static Button link(Context c, String text, View.OnClickListener click) {
        Button b = button(c, text, false, click);
        b.setBackground(focusRing(c));
        b.setTextColor(textColors(MUTED, Color.WHITE));
        b.setTextSize(14);
        return b;
    }

    static CheckBox checkBox(Context c, String text) {
        CheckBox box = new CheckBox(c);
        box.setText(text);
        box.setTextColor(TEXT);
        box.setTextSize(16);
        box.setButtonTintList(new ColorStateList(new int[][] { { android.R.attr.state_checked }, {} },
                new int[] { PINK, MUTED }));
        box.setBackground(focusRing(c));
        box.setPadding((int) dp(c, 6), (int) dp(c, 8), (int) dp(c, 12), (int) dp(c, 8));
        box.setFocusable(true);
        return box;
    }

    // The Catherine: Full Body logo (res/drawable-nodpi/logo.png), with a soft glow behind it.
    static ImageView logo(Context c) {
        ImageView logo = new ImageView(c);
        logo.setImageResource(R.drawable.logo);
        logo.setAdjustViewBounds(true);
        logo.setScaleType(ImageView.ScaleType.FIT_CENTER);
        logo.setContentDescription("Catherine: Full Body");
        return logo;
    }
}
