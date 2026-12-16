package com.catherine.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;

// On-screen controls in the Switch's layout, drawn over the game. They hold a pad (NpadButton bits and two sticks)
// that CatherineActivity hands to the game. The view itself never takes touches: CatherineActivity.dispatchTouchEvent
// gives each finger to a control here first, and a gesture that starts away from every control goes to the game as
// before (menus and the title screen take taps).
public class TouchControls extends View {
    // NpadButton bits (Source/imports/graphics/src/platform.h).
    static final long A = 1L, B = 1L << 1, X = 1L << 2, Y = 1L << 3, STICK_L = 1L << 4, STICK_R = 1L << 5,
            L = 1L << 6, R = 1L << 7, ZL = 1L << 8, ZR = 1L << 9, PLUS = 1L << 10, MINUS = 1L << 11,
            LEFT = 1L << 12, UP = 1L << 13, RIGHT = 1L << 14, DOWN = 1L << 15;

    interface Listener { void onPad(long buttons, int lx, int ly, int rx, int ry); }

    static final int BUTTON = 0, DPAD = 1, STICK = 2;

    static final class Control {
        final int kind;
        final long bits;
        final String label, id, name;   // id: key in TouchLayout; name: shown in the editor
        float cx, cy, radius, w, h;   // w/h: pill buttons (shoulders, - and +); 0 for round ones
        float dcx, dcy, dradius, dw, dh;  // the default place and size for this screen
        boolean hidden;
        int pointer = -1;              // the finger holding it (sticks and the d-pad keep theirs)
        long held;                     // d-pad: direction bits now held
        float sx, sy;                  // stick deflection, -1..1 (y up)

        Control(int kind, long bits, String label, String id, String name) {
            this.kind = kind; this.bits = bits; this.label = label; this.id = id; this.name = name;
        }

        boolean hit(float x, float y, float slop) {
            if (w > 0) return Math.abs(x - cx) <= w / 2 + slop && Math.abs(y - cy) <= h / 2 + slop;
            float dx = x - cx, dy = y - cy, r = radius + slop;
            return dx * dx + dy * dy <= r * r;
        }
    }

    final ArrayList<Control> controls = new ArrayList<>();
    final Control stickL = new Control(STICK, STICK_L, "L", "stickL", "Left stick"),
            stickR = new Control(STICK, STICK_R, "R", "stickR", "Right stick");
    final Control dpad = new Control(DPAD, 0, "", "dpad", "D-pad");
    TouchLayout layout = new TouchLayout();
    float opacity = 1;
    // Editor (TouchEditor): touches pick and drag controls instead of pressing them; hidden ones show faintly.
    boolean editing;
    Control selected;
    float grabX, grabY;
    interface SelectListener { void onSelect(Control c); }
    SelectListener selectListener;
    final Paint dashed = new Paint(Paint.ANTI_ALIAS_FLAG);
    final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG),
            text = new Paint(Paint.ANTI_ALIAS_FLAG);
    final RectF rect = new RectF();
    Listener listener;
    long lastButtons;
    int lastLx, lastLy, lastRx, lastRy;
    final float density;

    public TouchControls(Context context) {
        super(context);
        density = context.getResources().getDisplayMetrics().density;
        setWillNotDraw(false);
        setClickable(false);
        setFocusable(false);
        ring.setStyle(Paint.Style.STROKE);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
        controls.add(stickL);
        controls.add(dpad);
        controls.add(stickR);
        controls.add(new Control(BUTTON, A, "A", "a", "A"));
        controls.add(new Control(BUTTON, B, "B", "b", "B"));
        controls.add(new Control(BUTTON, X, "X", "x", "X"));
        controls.add(new Control(BUTTON, Y, "Y", "y", "Y"));
        controls.add(new Control(BUTTON, ZL, "ZL", "zl", "ZL"));
        controls.add(new Control(BUTTON, L, "L", "l", "L"));
        controls.add(new Control(BUTTON, R, "R", "r", "R"));
        controls.add(new Control(BUTTON, ZR, "ZR", "zr", "ZR"));
        controls.add(new Control(BUTTON, MINUS, "−", "minus", "Minus (−)"));
        controls.add(new Control(BUTTON, PLUS, "+", "plus", "Plus (+)"));
        dashed.setStyle(Paint.Style.STROKE);
        dashed.setPathEffect(new android.graphics.DashPathEffect(new float[] { 8 * density, 6 * density }, 0));
        layout = TouchLayout.load(context);
    }

    // Use these changes (the editor's working copy, or the saved file) from now on.
    void setLayout(TouchLayout l) {
        layout = l;
        applyLayout();
    }

    // Places every control at its default spot moved by the player's offset, sized by its own and the overall size,
    // and kept on screen.
    void applyLayout() {
        int width = getWidth(), height = getHeight();
        if (width == 0 || height == 0) return;
        float all = layout.overallSize();
        opacity = layout.opacity();
        for (Control c : controls) {
            float k = all * layout.size(c.id);
            c.radius = c.dradius * k;
            c.w = c.dw * k;
            c.h = c.dh * k;
            float hw = c.w > 0 ? c.w / 2 : c.radius, hh = c.w > 0 ? c.h / 2 : c.radius;
            c.cx = TouchLayout.clamp(c.dcx + layout.offsetX(c.id) * width, hw, Math.max(hw, width - hw));
            c.cy = TouchLayout.clamp(c.dcy + layout.offsetY(c.id) * height, hh, Math.max(hh, height - hh));
            c.hidden = layout.hidden(c.id);
            if (c.hidden) { c.pointer = -1; c.held = 0; c.sx = c.sy = 0; }
        }
        invalidate();
    }

    Control find(long bits) {
        for (Control c : controls) if (c.kind == BUTTON && c.bits == bits) return c;
        return null;
    }

    // Lay the controls out for this screen: sticks and d-pad low on the left, face buttons low on the right, shoulders
    // in the top corners, - and + at the top centre. Sizes follow the shorter side so phones and tablets both fit.
    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        float dp = density;
        float s = Math.max(0.75f, Math.min(1.35f, Math.min(width / (800f * dp), height / (400f * dp)))) * dp;
        float edge = 24 * s;
        // Left: stick in the corner, d-pad beside it towards the centre.
        place(stickL, edge + 70 * s, height - edge - 70 * s, 70 * s);
        place(dpad, edge + 70 * s + 165 * s, height - edge - 58 * s, 58 * s);
        // Right: A/B/X/Y diamond in the corner, the right stick beside it.
        float fx = width - edge - 92 * s, fy = height - edge - 92 * s, gap = 56 * s, br = 30 * s;
        place(find(X), fx, fy - gap, br);
        place(find(B), fx, fy + gap, br);
        place(find(Y), fx - gap, fy, br);
        place(find(A), fx + gap, fy, br);
        place(stickR, fx - 175 * s, height - edge - 50 * s, 50 * s);
        // Shoulders.
        float sw = 72 * s, sh = 38 * s, top = edge + sh / 2;
        pill(find(ZL), edge + sw / 2, top, sw, sh);
        pill(find(L), edge + sw * 1.5f + 12 * s, top, sw, sh);
        pill(find(ZR), width - edge - sw / 2, top, sw, sh);
        pill(find(R), width - edge - sw * 1.5f - 12 * s, top, sw, sh);
        float mw = 50 * s, mh = 32 * s;
        pill(find(MINUS), width / 2f - 50 * s, top, mw, mh);
        pill(find(PLUS), width / 2f + 50 * s, top, mw, mh);
        baseText = 20 * s;
        applyLayout();
    }

    float baseText;

    static void place(Control c, float x, float y, float r) { c.dcx = x; c.dcy = y; c.dradius = r; c.dw = c.dh = 0; }

    static void pill(Control c, float x, float y, float w, float h) { c.dcx = x; c.dcy = y; c.dw = w; c.dh = h; c.dradius = h / 2; }

    // ---- touches (from CatherineActivity.dispatchTouchEvent) ----

    // Returns whether a control took the finger that went down.
    boolean down(int pointer, float x, float y) {
        float slop = 10 * density;
        Control best = null;
        float bestDistance = Float.MAX_VALUE;
        for (Control c : controls) {
            if (c.hidden) continue;
            if (c.pointer >= 0 && c.kind != BUTTON) continue;
            if (!c.hit(x, y, c.kind == BUTTON ? slop : c.radius * 0.35f)) continue;
            float dx = x - c.cx, dy = y - c.cy, d = dx * dx + dy * dy;
            if (d < bestDistance) { bestDistance = d; best = c; }
        }
        if (best == null) return false;
        best.pointer = pointer;
        move(best, x, y);
        performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
        changed();
        return true;
    }

    void moved(MotionEvent event) {
        boolean any = false;
        for (int i = 0; i < event.getPointerCount(); ++i) {
            int id = event.getPointerId(i);
            float x = event.getX(i), y = event.getY(i);
            for (Control c : controls) {
                if (c.pointer != id) continue;
                if (c.kind == BUTTON) {
                    // A finger can slide off a button (released) and onto a neighbouring one, like A to B.
                    if (!c.hit(x, y, 18 * density)) {
                        c.pointer = -1;
                        for (Control other : controls)
                            if (other.kind == BUTTON && !other.hidden && other.pointer < 0 && other.hit(x, y, 0)) {
                                other.pointer = id;
                                performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                                break;
                            }
                    }
                } else {
                    move(c, x, y);
                }
                any = true;
                break;
            }
        }
        if (any) changed();
    }

    void up(int pointer) {
        boolean any = false;
        for (Control c : controls) {
            if (c.pointer != pointer) continue;
            c.pointer = -1;
            c.held = 0;
            c.sx = c.sy = 0;
            any = true;
        }
        if (any) changed();
    }

    void releaseAll() {
        for (Control c : controls) { c.pointer = -1; c.held = 0; c.sx = c.sy = 0; }
        changed();
    }

    boolean owns(int pointer) {
        for (Control c : controls) if (c.pointer == pointer) return true;
        return false;
    }

    void move(Control c, float x, float y) {
        float dx = (x - c.cx) / c.radius, dy = (y - c.cy) / c.radius;
        if (c.kind == STICK) {
            float length = (float) Math.hypot(dx, dy);
            if (length > 1) { dx /= length; dy /= length; }
            c.sx = dx;
            c.sy = -dy;
        } else if (c.kind == DPAD) {
            // Four directions, with diagonals only near 45 degrees: puzzles move one block per press.
            c.held = 0;
            if (Math.hypot(dx, dy) < 0.25f) return;
            double angle = Math.toDegrees(Math.atan2(-dy, dx));  // 0 right, 90 up
            if (angle < 0) angle += 360;
            long cardinal = angle >= 315 || angle < 45 ? RIGHT : angle < 135 ? UP : angle < 225 ? LEFT : DOWN;
            c.held = cardinal;
            double off = angle % 90;
            if (Math.abs(off - 45) <= 15) {
                // Within 15 degrees of a diagonal: both of its directions.
                int quadrant = (int) (angle / 90);  // 0: up-right, 1: up-left, 2: down-left, 3: down-right
                c.held = quadrant == 0 ? (UP | RIGHT) : quadrant == 1 ? (UP | LEFT) : quadrant == 2 ? (DOWN | LEFT) : (DOWN | RIGHT);
            }
        }
    }

    void changed() {
        long buttons = 0;
        for (Control c : controls) {
            if (c.kind == BUTTON && c.pointer >= 0) buttons |= c.bits;
            if (c.kind == DPAD) buttons |= c.held;
        }
        int lx = Math.round(stickL.sx * 32767), ly = Math.round(stickL.sy * 32767);
        int rx = Math.round(stickR.sx * 32767), ry = Math.round(stickR.sy * 32767);
        if (buttons != lastButtons || lx != lastLx || ly != lastLy || rx != lastRx || ry != lastRy) {
            lastButtons = buttons; lastLx = lx; lastLy = ly; lastRx = rx; lastRy = ry;
            if (listener != null) listener.onPad(buttons, lx, ly, rx, ry);
        }
        invalidate();
    }

    // ---- editor ----

    void setEditing(boolean on) {
        editing = on;
        setClickable(on);
        releaseAll();
        invalidate();
    }

    void select(Control c) {
        selected = c;
        if (selectListener != null) selectListener.onSelect(c);
        invalidate();
    }

    // Edit mode only: a touch picks the control under it (hidden ones too) and drags it.
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (!editing) return false;
        float x = event.getX(), y = event.getY();
        switch (event.getActionMasked()) {
        case MotionEvent.ACTION_DOWN: {
            Control best = null;
            float bestDistance = Float.MAX_VALUE;
            for (Control c : controls) {
                if (!c.hit(x, y, 12 * density)) continue;
                float dx = x - c.cx, dy = y - c.cy, d = dx * dx + dy * dy;
                if (d < bestDistance) { bestDistance = d; best = c; }
            }
            select(best);
            if (best != null) {
                grabX = x - best.cx;
                grabY = y - best.cy;
                performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            }
            return true;
        }
        case MotionEvent.ACTION_MOVE:
            if (selected != null) {
                Control c = selected;
                layout.setOffset(c.id, (x - grabX - c.dcx) / getWidth(), (y - grabY - c.dcy) / getHeight());
                applyLayout();
                // Keep the stored offset matching where the control stopped at the screen's edge.
                layout.setOffset(c.id, (c.cx - c.dcx) / getWidth(), (c.cy - c.dcy) / getHeight());
            }
            return true;
        default:
            return true;
        }
    }

    // ---- drawing ----

    int alpha(int a) { return Math.round(a * opacity); }

    @Override
    protected void onDraw(Canvas canvas) {
        float stroke = 2 * density;
        ring.setStrokeWidth(stroke);
        for (Control c : controls) {
            if (c.hidden && !editing) continue;
            int save = c.hidden ? canvas.saveLayerAlpha(null, 90) : -1;
            float k = c.dradius > 0 ? c.radius / c.dradius : 1;
            text.setTextSize(baseText * k);
            boolean pressed = c.pointer >= 0 || c.held != 0;
            fill.setColor(pressed ? Color.argb(alpha(150), 232, 70, 140) : Color.argb(alpha(70), 20, 6, 18));
            ring.setColor(Color.argb(alpha(pressed ? 230 : 140), 255, 255, 255));
            text.setColor(Color.argb(alpha(pressed ? 255 : 190), 255, 255, 255));
            if (c.w > 0) {
                rect.set(c.cx - c.w / 2, c.cy - c.h / 2, c.cx + c.w / 2, c.cy + c.h / 2);
                canvas.drawRoundRect(rect, c.h / 2, c.h / 2, fill);
                canvas.drawRoundRect(rect, c.h / 2, c.h / 2, ring);
                drawLabel(canvas, c.label, c.cx, c.cy);
            } else if (c.kind == BUTTON) {
                canvas.drawCircle(c.cx, c.cy, c.radius, fill);
                canvas.drawCircle(c.cx, c.cy, c.radius, ring);
                drawLabel(canvas, c.label, c.cx, c.cy);
            } else if (c.kind == STICK) {
                fill.setColor(Color.argb(alpha(55), 20, 6, 18));
                canvas.drawCircle(c.cx, c.cy, c.radius, fill);
                ring.setColor(Color.argb(alpha(120), 255, 255, 255));
                canvas.drawCircle(c.cx, c.cy, c.radius, ring);
                float kx = c.cx + c.sx * c.radius * 0.6f, ky = c.cy - c.sy * c.radius * 0.6f, kr = c.radius * 0.45f;
                fill.setColor(pressed ? Color.argb(alpha(170), 232, 70, 140) : Color.argb(alpha(110), 60, 20, 50));
                canvas.drawCircle(kx, ky, kr, fill);
                ring.setColor(Color.argb(alpha(pressed ? 230 : 160), 255, 255, 255));
                canvas.drawCircle(kx, ky, kr, ring);
            } else {
                drawDpad(canvas, c);
            }
            if (save >= 0) canvas.restoreToCount(save);
            if (editing && (c == selected || c.hidden)) {
                dashed.setStrokeWidth((c == selected ? 3 : 1.5f) * density);
                dashed.setColor(c == selected ? Theme.PINK : Color.argb(160, 255, 255, 255));
                float pad = 6 * density;
                if (c.w > 0) rect.set(c.cx - c.w / 2 - pad, c.cy - c.h / 2 - pad, c.cx + c.w / 2 + pad, c.cy + c.h / 2 + pad);
                else rect.set(c.cx - c.radius - pad, c.cy - c.radius - pad, c.cx + c.radius + pad, c.cy + c.radius + pad);
                canvas.drawRoundRect(rect, 10 * density, 10 * density, dashed);
            }
        }
    }

    void drawLabel(Canvas canvas, String label, float x, float y) {
        Paint.FontMetrics m = text.getFontMetrics();
        canvas.drawText(label, x, y - (m.ascent + m.descent) / 2, text);
    }

    void drawDpad(Canvas canvas, Control c) {
        float arm = c.radius, half = c.radius * 0.34f;
        long[] dirs = { UP, DOWN, LEFT, RIGHT };
        for (long dir : dirs) {
            float l, t, r, b;
            if (dir == UP) { l = c.cx - half; r = c.cx + half; t = c.cy - arm; b = c.cy - half * 0.6f; }
            else if (dir == DOWN) { l = c.cx - half; r = c.cx + half; t = c.cy + half * 0.6f; b = c.cy + arm; }
            else if (dir == LEFT) { l = c.cx - arm; r = c.cx - half * 0.6f; t = c.cy - half; b = c.cy + half; }
            else { l = c.cx + half * 0.6f; r = c.cx + arm; t = c.cy - half; b = c.cy + half; }
            boolean on = (c.held & dir) != 0;
            fill.setColor(on ? Color.argb(alpha(170), 232, 70, 140) : Color.argb(alpha(75), 20, 6, 18));
            ring.setColor(Color.argb(alpha(on ? 230 : 140), 255, 255, 255));
            rect.set(l, t, r, b);
            float corner = half * 0.35f;
            canvas.drawRoundRect(rect, corner, corner, fill);
            canvas.drawRoundRect(rect, corner, corner, ring);
        }
    }
}
