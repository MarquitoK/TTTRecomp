package com.ijue30s.tttrecomp;

import android.content.Context;
import android.graphics.*;
import android.os.*;
import android.view.*;

// Controls of the screen, provisional: a stick that appears under the thumb and the buttons of a controller.
class Touch extends View {
    static final String[] N = {"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "START", "SEL"};
    static final int[] B = {0x1000, 0x2000, 0x4000, 0x8000, 0x100, 0x200, -1, -2, 0x10, 0x20};
    final float[] cx = new float[N.length], cy = new float[N.length], cr = new float[N.length]; final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    final int[] own = new int[12]; int stick = -1; float sx, sy, kx, ky, r; int last = 0; String fps = "";
    Touch(Context c) {
        super(c); java.util.Arrays.fill(own, -1); new Handler(Looper.getMainLooper()).postDelayed(this::tick, 500);
    }
    void tick() { fps = String.format(java.util.Locale.US, "%.0f", Game.fps()); invalidate(); postDelayed(this::tick, 500); }
    @Override protected void onSizeChanged(int w, int h, int a, int b) {
        final float u = h / 100f; r = u * 16; final float x = w - u * 30, y = h - u * 30, k = u * 14;
        set(0, x, y + k, u * 9); set(1, x + k, y, u * 9); set(2, x - k, y, u * 9); set(3, x, y - k, u * 9);
        set(5, w - u * 12, h * 0.36f, u * 8); set(4, w - u * 32, h * 0.36f, u * 8); set(7, x - u * 34, h - u * 12, u * 8); set(6, x - u * 34, h - u * 32, u * 8); set(8, w * 0.5f + u * 12, h - u * 7, u * 6); set(9, w * 0.5f - u * 12, h - u * 7, u * 6);
    }
    void set(int i, float x, float y, float q) { cx[i] = x; cy[i] = y; cr[i] = q; }
    int hit(float x, float y) { int b = -1; float m = 1.35f; for (int i = 0; i < N.length; i++) { final float d = (float) Math.hypot(x - cx[i], y - cy[i]) / cr[i]; if (d < m) { m = d; b = i; } } return b; }
    @Override public boolean onTouchEvent(MotionEvent e) {
        final int a = e.getActionMasked(), i = e.getActionIndex(), id = e.getPointerId(i);
        if (a == MotionEvent.ACTION_CANCEL) { java.util.Arrays.fill(own, -1); stick = -1; }
        else if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) { if (id < own.length) { final int b = hit(e.getX(i), e.getY(i)); own[id] = b; if (b < 0 && stick < 0 && e.getX(i) < getWidth() * 0.45f) { stick = id; sx = kx = e.getX(i); sy = ky = e.getY(i); } } }
        else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) { if (id < own.length) own[id] = -1; if (id == stick) stick = -1; }
        else for (int k = 0; k < e.getPointerCount(); k++) { final int q = e.getPointerId(k); if (q == stick) { kx = e.getX(k); ky = e.getY(k); } else if (q < own.length && own[q] >= 0) { final int b = hit(e.getX(k), e.getY(k)); if (b >= 0) own[q] = b; } }
        send(); return true;
    }
    void send() {
        int b = 0; float lt = 0, rt = 0, x = 0, y = 0; for (int o : own) if (o >= 0) { if (B[o] == -1) lt = 1; else if (B[o] == -2) rt = 1; else b |= B[o]; }
        if (stick >= 0) { x = (kx - sx) / r; y = (ky - sy) / r; final float m = (float) Math.hypot(x, y); if (m > 1) { x /= m; y /= m; } }
        Game.pad(-1, true, b, lt, rt, x, -y, 0, 0); last = b; invalidate();
    }
    boolean held(int i) { for (int o : own) if (o == i) return true; return false; }
    @Override protected void onDraw(Canvas c) {
        p.setTextAlign(Paint.Align.CENTER); p.setTypeface(Typeface.DEFAULT_BOLD);
        for (int i = 0; i < N.length; i++) {
            p.setStyle(Paint.Style.FILL); p.setColor(held(i) ? 0x80FFB347 : 0x30FFFFFF); c.drawCircle(cx[i], cy[i], cr[i], p);
            p.setColor(0xC0FFFFFF); p.setTextSize(cr[i] * (N[i].length() > 2 ? 0.5f : 0.8f)); c.drawText(N[i], cx[i], cy[i] + p.getTextSize() * 0.36f, p);
        }
        if (stick >= 0) { p.setColor(0x28FFFFFF); c.drawCircle(sx, sy, r, p); final float m = Math.max(1, (float) Math.hypot(kx - sx, ky - sy) / r); p.setColor(0x80FFFFFF); c.drawCircle(sx + (kx - sx) / m, sy + (ky - sy) / m, r * 0.45f, p); }
        p.setColor(0xB0FFFFFF); p.setTextSize(getHeight() * 0.035f); c.drawText(fps, getWidth() * 0.5f, getHeight() * 0.05f, p);
    }
}
