package com.ijue30s.tttrecomp;

import android.app.Activity;
import android.content.Context;
import android.media.*;
import android.os.*;
import android.view.*;
import android.widget.FrameLayout;
import android.widget.Toast;
import java.io.File;
import java.util.ArrayList;
import java.util.Locale;
import java.util.concurrent.*;

// The game: its picture, the controls and the life of the app. It lives in its own process, which ends with the game.
public class Game extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("ttt"); }
    static native void start(String dir, String env, int language);
    static native void surface(Surface s, int w, int h, int hz);
    static native void pad(int slot, boolean on, int buttons, float lt, float rt, float lx, float ly, float rx, float ry);
    static native void away(boolean on);
    static native int action(String id);
    static native void touch(int code, float v);
    static native void look(float yaw, float pitch, float zoom);
    static native void wheel(int d);
    static native void tap(float x, float y);
    static native String forms();
    static native boolean face(int id, int[] px, int n);
    static native void state(int[] i, float[] f);
    static native String names();
    static native void quit();
    static native void mute(boolean on);
    static native double fps();
    static final boolean TESTS = true;   // the number of frames beside the pause, while the port is being made
    static Vibrator vib; static boolean begun; static volatile Game now;

    // the game ended: its screen closes first, then the process goes
    static void ended() {
        final Game g = now; final CountDownLatch l = new CountDownLatch(1); if (g == null) return;
        g.runOnUiThread(() -> { g.finish(); l.countDown(); });
        try { l.await(600, TimeUnit.MILLISECONDS); Thread.sleep(250); } catch (InterruptedException e) { }
    }

    static void vibrate(float force, int ms) {
        final Vibrator v = vib; if (v == null || force <= 0.02f) return;
        try { v.vibrate(VibrationEffect.createOneShot(Math.max(10, Math.min(ms, 1000)), Math.max(1, Math.min(255, (int) (force * 255))))); } catch (Exception e) { }
    }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b); now = this; am = (AudioManager) getSystemService(Context.AUDIO_SERVICE); setVolumeControlStream(AudioManager.STREAM_MUSIC); getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); vib = (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
        SurfaceView s = new SurfaceView(this); s.getHolder().addCallback(this); FrameLayout f = new FrameLayout(this); f.addView(s); f.addView(new Touch(this)); setContentView(f); hide();
        if (!begun) {
            begun = true; pictures(getIntent().getStringExtra("dir")); start(getIntent().getStringExtra("dir"), getIntent().getStringExtra("env"), Locale.getDefault().getLanguage().equals("es") ? 3 : 1);
        }
    }
    // the pictures of the screen controls inside the game's texts and bars
    void pictures(String dir) {
        try {
            final File d = new File(dir, "assets/Icons"), v = new File(d, ".tactil"); d.mkdirs(); if (Tests.read(v, 40).equals(Tests.ver())) return;
            try (java.util.zip.ZipInputStream i = new java.util.zip.ZipInputStream(getAssets().open("iconos.zip"))) {
                final byte[] b = new byte[8192]; for (java.util.zip.ZipEntry e; (e = i.getNextEntry()) != null; ) try (java.io.FileOutputStream o = new java.io.FileOutputStream(new File(d, new File(e.getName()).getName()))) { for (int k; (k = i.read(b)) > 0; ) o.write(b, 0, k); }
            }
            Main.text(v, Tests.ver());
        } catch (java.io.IOException e) { }
    }
    void hide() { getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION); }
    @Override public void onWindowFocusChanged(boolean on) { super.onWindowFocusChanged(on); if (on) hide(); }
    @Override protected void onStart() { super.onStart(); away(false); focus(true); }
    @Override protected void onStop() { super.onStop(); away(true); focus(false); }
    @Override protected void onDestroy() { super.onDestroy(); if (isFinishing()) quit(); }
    long back;
    @Override public void onBackPressed() {
        final String t = getIntent().getStringExtra("stop"); final long n = SystemClock.elapsedRealtime();
        if (t == null && n - back > 2500) { back = n; Toast.makeText(this, "Toca otra vez para salir", Toast.LENGTH_SHORT).show(); return; }
        if (t != null) try { new File(t).createNewFile(); } catch (java.io.IOException e) { }
        quit();
    }
    AudioManager am; AudioFocusRequest fr;
    void focus(boolean on) {
        if (fr == null) fr = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN).setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setOnAudioFocusChangeListener(c -> mute(c == AudioManager.AUDIOFOCUS_LOSS || c == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT)).build();
        if (on) mute(am.requestAudioFocus(fr) == AudioManager.AUDIOFOCUS_REQUEST_FAILED); else am.abandonAudioFocusRequest(fr);
    }
    @Override public void surfaceCreated(SurfaceHolder h) { }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int k) { surface(h.getSurface(), w, k, Math.round(getWindowManager().getDefaultDisplay().getRefreshRate())); }
    @Override public void surfaceDestroyed(SurfaceHolder h) { surface(null, 1280, 720, 0); }

    // controllers: up to four, in the order in which they are used
    final ArrayList<Integer> ids = new ArrayList<>(); final int[] bt = new int[4]; final float[][] ax = new float[4][6]; final int[] hat = new int[4];
    int slot(int id) { int i = ids.indexOf(id); if (i < 0 && ids.size() < 4) { ids.add(id); i = ids.size() - 1; } return i; }
    void send(int i) { pad(i, true, bt[i] | hat[i], ax[i][4], ax[i][5], ax[i][0], ax[i][1], ax[i][2], ax[i][3]); }
    static int bit(int k) {
        switch (k) {
            case KeyEvent.KEYCODE_DPAD_UP: return 1; case KeyEvent.KEYCODE_DPAD_DOWN: return 2; case KeyEvent.KEYCODE_DPAD_LEFT: return 4; case KeyEvent.KEYCODE_DPAD_RIGHT: return 8;
            case KeyEvent.KEYCODE_BUTTON_START: return 0x10; case KeyEvent.KEYCODE_BUTTON_SELECT: return 0x20; case KeyEvent.KEYCODE_BUTTON_THUMBL: return 0x40; case KeyEvent.KEYCODE_BUTTON_THUMBR: return 0x80;
            case KeyEvent.KEYCODE_BUTTON_L1: return 0x100; case KeyEvent.KEYCODE_BUTTON_R1: return 0x200; case KeyEvent.KEYCODE_BUTTON_A: return 0x1000; case KeyEvent.KEYCODE_BUTTON_B: return 0x2000;
            case KeyEvent.KEYCODE_BUTTON_X: return 0x4000; case KeyEvent.KEYCODE_BUTTON_Y: return 0x8000; default: return 0;
        }
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        final int k = e.getKeyCode(), b = bit(k); final boolean pad = (e.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (e.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
        if (pad && (b != 0 || k == KeyEvent.KEYCODE_BUTTON_L2 || k == KeyEvent.KEYCODE_BUTTON_R2)) {
            final int i = slot(e.getDeviceId()); if (i < 0) return true; final boolean on = e.getAction() == KeyEvent.ACTION_DOWN;
            if (b != 0) bt[i] = on ? bt[i] | b : bt[i] & ~b; else ax[i][k == KeyEvent.KEYCODE_BUTTON_L2 ? 4 : 5] = on ? 1 : 0; send(i); return true;
        }
        return super.dispatchKeyEvent(e);
    }
    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return super.onGenericMotionEvent(e);
        final int i = slot(e.getDeviceId()); if (i < 0) return true; final float[] a = ax[i]; final InputDevice v = e.getDevice();
        a[0] = e.getAxisValue(MotionEvent.AXIS_X); a[1] = -e.getAxisValue(MotionEvent.AXIS_Y); a[2] = e.getAxisValue(MotionEvent.AXIS_Z); a[3] = -e.getAxisValue(MotionEvent.AXIS_RZ);
        if (v != null && (v.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null || v.getMotionRange(MotionEvent.AXIS_BRAKE) != null)) { a[4] = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)); a[5] = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)); }
        final float x = e.getAxisValue(MotionEvent.AXIS_HAT_X), y = e.getAxisValue(MotionEvent.AXIS_HAT_Y); hat[i] = (y < -0.5f ? 1 : 0) | (y > 0.5f ? 2 : 0) | (x < -0.5f ? 4 : 0) | (x > 0.5f ? 8 : 0); send(i); return true;
    }
}
