package com.ijue30s.tttrecomp;

import android.content.Context;
import android.graphics.*;
import android.os.*;
import android.view.*;
import java.util.*;

// Screen controls. Battle: the left thumb moves and charges; on the right the screen itself is the attack: tap, hold and swipe.
// Menus: a finger on an option goes to it. Each finger holds actions of the game's own input (input/input.h).
class Touch extends View {
    static final int MENU = 0, BATTLE = 1, STORY = 2;
    static final int CLASH = 1, REVENGE = 2, PROMPT = 4, WHEEL = 8, WHEEL_OPEN = 0x10, FOES = 0x20, MATE = 0x40, PD = 0x80, PD_PANEL = 0x100, CAM = 0x200, VIEWER = 0x400, TITLE = 0x800, PADS = 0x1000, PLAIN_TR = 0x2000, LIVE = 0x4000, COMBO = 0x8000;
    static final int INK = 0x070D1E, HOT = 0xFF7A1C, GOLD = 0xFFC233, KI = 0x37C6F4, ULT = 0xFF3D55;
    static final class B {   // place and size in hundredths of the height, from the right (or left) and the bottom
        final String id, act; final int img, ctx; final float x, y, d; final boolean left; float cx, cy, r; boolean on;
        B(int ctx, String id, String act, int img, float x, float y, float d, boolean left) { this.ctx = ctx; this.id = id; this.act = act; this.img = img; this.x = x; this.y = y; this.d = d; this.left = left; }
    }
    static final class Chip { final String act, es, en; final RectF r = new RectF(); boolean on; Chip(String a, String s, String e) { act = a; es = s; en = e; } }
    static final class F { int id, code = -1, dir; B b; Chip c; float x0, y0, x, y, sx, sy; long t, t1; String k; boolean moved, fired; Runnable later; }
    static final class Fx { int k; float x, y, a, b; long t; Fx(int k, float x, float y, float a, float b) { this.k = k; this.x = x; this.y = y; this.a = a; this.b = b; t = SystemClock.uptimeMillis(); } }

    final B[] all = {
        new B(BATTLE, "ki", "battle_blast", R.drawable.c_ki, 15, 43, 25, false), new B(BATTLE, "guardia", "battle_guard", R.drawable.c_guardia, 40, 15, 23, false), new B(BATTLE, "dash", "battle_dash", R.drawable.c_volar, 15, 17, 25, false), new B(BATTLE, "burla", "battle_emote", R.drawable.c_burla, 38, 70, 11, false), new B(BATTLE, "altura", null, 0, 9, 68, 8, false), new B(BATTLE, "rival", "battle_target", R.drawable.c_rival, 25, 72, 12, false),
        new B(BATTLE, "contra", "battle_transform", R.drawable.c_contra, 41, 40, 23, false), new B(BATTLE, "carga", "battle_charge", R.drawable.c_carga, 15, 57, 25, true), new B(BATTLE, "transformar", null, 0, 34, 66, 11, true), new B(BATTLE, "aliado", null, R.drawable.c_aliado, 9, 28, 13, true),
        new B(BATTLE, "empuja", "battle_blast", R.drawable.c_empuja, 34, 38, 60, false),
        new B(STORY, "volar", "story_fly", R.drawable.c_volar, 15, 43, 25, false), new B(STORY, "sigue", "story_next", R.drawable.c_sigue, 15, 17, 25, false), new B(STORY, "habilidad", "story_ability", R.drawable.c_habilidad, 40, 17, 20, false), new B(STORY, "sentir", "story_concentration", R.drawable.c_sentir, 40, 41, 20, false), new B(STORY, "mapa", "story_map", R.drawable.c_mapa, 15, 60, 20, true),
        new B(-1, "pausa", null, R.drawable.c_pausa, 0, 93, 12, false)};
    final Chip[] chips = {new Chip("menu_switch", "Cambiar", "Change"), new Chip("menu_random", "Aleatorio", "Random"), new Chip("menu_start", "Omitir", "Skip"), new Chip("menu_back", "Volver", "Back"), new Chip("menu_accept", "Aceptar", "Confirm")};
    final HashMap<String, B> by = new HashMap<>(); final HashMap<Integer, Bitmap> img = new HashMap<>(), faces = new HashMap<>(); final HashMap<String, Integer> ids = new HashMap<>(); final HashMap<Integer, Long> seen = new HashMap<>(); final HashSet<Integer> asked = new HashSet<>();
    final HashMap<Integer, F> fin = new HashMap<>(); final ArrayList<Fx> fx = new ArrayList<>(); final Handler h = new Handler(Looper.getMainLooper());
    final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG), q = new Paint(Paint.ANTI_ALIAS_FLAG), v = new Paint(Paint.ANTI_ALIAS_FLAG), g = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); final RectF rf = new RectF(), rb = new RectF(); final Rect rs = new Rect(); final Path path = new Path(); final Matrix mx = new Matrix();
    final int[] st = new int[96]; final float[] gr = new float[96]; String[] names = {}, forms = {}; int ctx = -1, phase, flags, rows, glyphs, nt; float u = 7, size = 1, alpha = 1; boolean es = Locale.getDefault().getLanguage().equals("es"), panel; Typeface fight, menu;
    F stick, charge; long tapD, sayT, fpsT, panelT, chargeT, hintT, vsT; String say = "", fps = "", side = "battle_"; float span; final android.content.SharedPreferences pr;

    Touch(Context c) {
        super(c); for (B b : all) by.put(b.id, b); fight = face(c, "texto.ttf"); menu = face(c, "menu.ttf"); pr = c.getSharedPreferences("tactil", 0); h.postDelayed(this::poll, 300);
    }
    static Typeface face(Context c, String f) { try { return Typeface.createFromAsset(c.getAssets(), f); } catch (RuntimeException e) { return Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC); } }
    Bitmap pic(int r) { Bitmap b = img.get(r); if (b == null) img.put(r, b = BitmapFactory.decodeResource(getResources(), r)); return b; }
    int id(String s) { Integer i = ids.get(s); if (i == null) ids.put(s, i = Game.action(s)); return i; }
    void hold(String a, float x) { Game.touch(id(a), x); }
    void pulse(int code) { Game.touch(code, 1); Game.touch(code, 0); }
    void pulse(String a) { pulse(id(a)); }
    void tell(String s, long ms) { say = s; sayT = SystemClock.elapsedRealtime() + ms; invalidate(); }
    void buzz() { performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP, HapticFeedbackConstants.FLAG_IGNORE_GLOBAL_SETTING); }

    void poll() {
        h.postDelayed(this::poll, 40); final int a = ctx, b = flags, c = phase, d = rows, e = marks(); final long s = sum(); final boolean wes = es;
        Game.state(st, gr); ctx = st[0]; phase = st[1]; flags = st[2]; rows = st[3]; glyphs = st[22]; if (st[47] > 0) es = st[47] == 3; nt = st[48]; final long t = sum(), now = SystemClock.elapsedRealtime();
        for (int i = 0; i < glyphs; i++) seen.put(st[23 + i], now);
        if (a != ctx || s != t || names.length != rows) names = rows > 0 ? Game.names().split("\n", -1) : new String[0];
        if (a != ctx || s != t || forms.length != nt) { forms = nt > 0 ? Game.forms().split("\n", -1) : new String[0]; for (int i = 0; i < nt; i++) want(st[52 + i * 4]); }
        if (a != ctx) { drop(); seen.clear(); panel = false; }
        if (panel && (!fight() || nt == 0 || now - panelT > 6000)) panel = false;
        if (c != phase && phase == 4 && ctx == BATTLE && pr.getInt("gestos", 0) < 2) { pr.edit().putInt("gestos", pr.getInt("gestos", 0) + 1).apply(); hintT = now + 7000; }
        if (now > fpsT) { fpsT = now + 500; final String f = String.format(Locale.US, "%.0f", Game.fps()); if (!f.equals(fps)) { fps = f; if (ctx != MENU) invalidate(); } }
        if (wes != es || a != ctx || b != flags || c != phase || s != t || e != marks() || (flags & (PROMPT | REVENGE | CLASH)) != 0 || !say.isEmpty() && now > sayT || hintT > 0) { if (now > sayT) say = ""; if (now > hintT + 400) hintT = 0; invalidate(); }
    }
    long sum() { long s = 0; for (int i = 4; i < 22; i++) s = s * 31 + st[i]; for (int i = 48; i < 49 + nt * 4 && i < 96; i++) s = s * 31 + st[i]; return s; }
    void want(int id) {   // a portrait, read apart
        if (!asked.add(id)) return;
        new Thread(() -> { final int n = 192; final int[] px = new int[n * n]; if (!Game.face(id, px, n)) return; final Bitmap b = Bitmap.createBitmap(px, n, n, Bitmap.Config.ARGB_8888); h.post(() -> { faces.put(id, b); invalidate(); }); }).start();
    }
    boolean pictured(String a) { final Long t = seen.get(id(a)); return t != null && SystemClock.elapsedRealtime() - t < 450; }   // the game shows that button now
    int marks() { if (ctx != MENU) return 0; int m = 0; for (int i = 0; i < chips.length; i++) if (pictured(chips[i].act)) m |= 1 << i; return m; }
    // the screen changed under the fingers: nothing stays held
    void drop() { for (F f : fin.values()) end(f, true); fin.clear(); stick = charge = null; }

    boolean fight() { return ctx == BATTLE && (phase == 3 || phase == 4); }   // 3: the words before the fight
    boolean cards() { return charge != null && rows > 0 && fight() && (flags & (CLASH | PROMPT)) == 0; }
    boolean shown(B b) {
        if ((flags & (PADS | TITLE)) != 0) return false;
        if (b.id.equals("pausa")) return fight() && phase == 4 && (flags & CLASH) == 0 || ctx == STORY;
        if (b.ctx != ctx) return false; if (ctx == STORY) return true;
        if (!fight()) return false; final boolean cl = (flags & CLASH) != 0; if (b.id.equals("empuja")) return cl; if (cl || cards() && !b.left) return false;
        switch (b.id) { case "rival": return (flags & FOES) != 0; case "contra": return (flags & REVENGE) != 0; case "transformar": return nt > 0; case "aliado": return (flags & (MATE | PD)) != 0; default: return true; }
    }
    boolean bar() { return ctx == MENU && (flags & (PADS | TITLE)) == 0; }
    boolean shown(int i) { return bar() && (i >= 3 ? i == 3 || (flags & VIEWER) == 0 : pictured(chips[i].act)); }
    @Override protected void onSizeChanged(int w, int k, int a, int b) { place(); }
    void place() {
        final int w = getWidth(), k = getHeight(); if (w == 0) return; u = Math.min(k, w * 0.62f) / 100f; final float z = u * size;
        for (B x : all) { final boolean mid = x.x == 0; x.r = x.d * z / 2; x.cx = mid ? w * 0.5f : x.left ? x.x * z : w - x.x * z; x.cy = mid ? (100 - x.y) * u : k - x.y * z; }
        lay(); invalidate();
    }
    float band() { return ctx == MENU ? getWidth() * (1 - Math.max(0.2f, st[90] / 10000f)) / 2 : 0; }   // free margin at each side of a menu
    boolean side() { return band() > 15 * u; }
    void lay() {   // in the margin of wide screens; without it the game's own bar is the one to touch
        final float w = band(), z = Math.min(w - 2 * u, 26 * u); float y = getHeight() - 1.6f * u;
        for (int i = chips.length - 1; i >= 0; i--) { if (!shown(i) || !side() && (i < 3 || pictured(chips[i].act))) { chips[i].r.setEmpty(); continue; } if (side()) { chips[i].r.set(getWidth() - 1.2f * u - z, y - 13 * u, getWidth() - 1.2f * u, y); y -= 14.6f * u; } else { final float x = getWidth() - (i == 4 ? 1.5f : 26) * u; chips[i].r.set(x - 24 * u, y - 13 * u, x, y); } }
    }
    B hit(float x, float y) {
        B o = null; float m = 1.18f;
        for (B b : all) { if (!shown(b)) continue; final float dx = (x - b.cx) / (b.id.equals("altura") ? b.r * 1.7f : b.r), dy = (y - b.cy) / (b.id.equals("altura") ? b.r * 3 : b.r), d = (float) Math.hypot(dx, dy); if (d < m) { m = d; o = b; } }
        return o;
    }
    // techniques: a bowed stack of cards for the right thumb, open while the left one charges
    static final float CW = 64, CH = 12, GAP = 1.6f, SKEW = 2.8f;
    void card(int i) { final float z = u * size, mid = (rows - 1) / 2f, k = mid > 0 ? (i - mid) / mid : 0, x = getWidth() - (4 + 8 * (1 - k * k)) * z, y = getHeight() - (39 + rows * (CH + GAP) / 2 - i * (CH + GAP)) * z; rf.set(x - CW * z, y, x, y + CH * z); }
    int cardAt(float x, float y) { for (int i = 0; i < rows; i++) { card(i); if (x > rf.left - 3 * u && y >= rf.top - GAP * u * 0.5f && y <= rf.bottom + GAP * u * 0.5f) return i; } return -1; }
    int row(int i) { return st[4 + i * 3]; } int cost(int i) { return st[5 + i * 3]; } boolean lock(int i) { return st[6 + i * 3] != 0; }
    boolean skill(int i) { final int t = row(i); return t == id("special_skill1") || t == id("special_skill2") || t == id("special_dexplosion"); } boolean ult(int i) { return row(i) == id("special_attack3"); }
    // transformations: portraits beside their button
    static final float FW = 17.5f, FH = 22.5f;
    void form(int i) { final float z = u * size, x = by.get("transformar").cx + (8 + i * (FW - 0.9f)) * z, y = by.get("transformar").cy - 11 * z; rf.set(x, y, x + FW * z, y + FH * z); }
    int formAt(float x, float y) { for (int i = 0; i < nt; i++) { form(i); if (x > rf.left && x < rf.right && y > rf.top && y < rf.bottom) return i; } return -1; }
    boolean ok(int i) { return st[51 + i * 4] != 0; }
    int next() { int o = -1; for (int i = 0; i < nt; i++) if (st[49 + i * 4] != id("special_detransform")) { if (o < 0) o = i; if (ok(i)) return i; } return Math.max(o, 0); }
    void change(int i) { if (ok(i)) { pulse(st[49 + i * 4]); panel = false; buzz(); } else tell(es ? "Aún no disponible" : "Not available yet", 900); }

    // --- fingers
    @Override public boolean onTouchEvent(MotionEvent e) {
        final int a = e.getActionMasked(), i = e.getActionIndex();
        if (a == MotionEvent.ACTION_CANCEL) drop();
        else if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) { final F f = new F(); f.id = e.getPointerId(i); f.x0 = f.x = f.sx = e.getX(i); f.y0 = f.y = f.sy = e.getY(i); f.t = SystemClock.uptimeMillis(); fin.put(f.id, f); begin(f); }
        else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) { final F f = fin.remove(e.getPointerId(i)); if (f != null) { f.x = e.getX(i); f.y = e.getY(i); end(f, false); } }
        else {
            if ((flags & VIEWER) != 0 && fin.size() == 2 && e.getPointerCount() >= 2) pinch(e);
            for (int k = 0; k < e.getPointerCount(); k++) { final F f = fin.get(e.getPointerId(k)); if (f != null) { f.x = e.getX(k); f.y = e.getY(k); move(f); } }
        }
        if (e.getActionMasked() == MotionEvent.ACTION_MOVE) soon(); else invalidate(); return true;
    }
    void pinch(MotionEvent e) { final float d = (float) Math.hypot(e.getX(0) - e.getX(1), e.getY(0) - e.getY(1)); if (span > 0 && d > 0) Game.look(0, 0, d / span); span = d; }
    void begin(F f) {
        span = 0; f.k = "nada"; if ((flags & PADS) != 0) return;
        if ((flags & TITLE) != 0 || ctx == BATTLE && !fight()) { f.k = "toque"; return; }
        if (ctx == MENU) Game.tap(-1, -1);   // a new finger ends what the last one was doing
        if (panel) { final int i = formAt(f.x, f.y); if (i >= 0) { change(i); return; } panel = false; final B b = hit(f.x, f.y); if (b != null && b.id.equals("transformar")) { buzz(); return; } }
        if (cards() && f.x > getWidth() * 0.5f) { final int i = cardAt(f.x, f.y); if (i < 0) return; buzz(); f.k = "tecnica"; f.dir = i; if (lock(i)) { f.fired = true; tell(es ? "Falta energía" : "Not enough energy", 900); } else { f.code = row(i); Game.touch(f.code, 1); } return; }
        if (ctx == MENU) for (int i = 0; i < chips.length; i++) if (!chips[i].r.isEmpty() && f.x > chips[i].r.left - 2 * u && f.y > chips[i].r.top - 0.8f * u && f.y < chips[i].r.bottom + 2 * u && f.x < chips[i].r.right + 3 * u) { f.c = chips[i]; f.c.on = true; f.k = "ficha"; buzz(); hold(f.c.act, 1); return; }
        f.b = hit(f.x, f.y); final boolean l = f.x < getWidth() * 0.5f;
        if (f.b != null) { f.k = f.b.id; f.b.on = true; buzz(); }
        else if ((flags & CLASH) != 0) f.k = "empuja"; else if ((flags & VIEWER) != 0) f.k = "visor"; else if (ctx == MENU) f.k = stick == null ? "opcion" : "nada"; else f.k = l ? stick == null ? "stick" : "nada" : ctx == BATTLE ? "mano" : "zona";
        switch (f.k) {
            case "stick": stick = f; side = ctx == STORY ? "story_" : "battle_"; break;
            case "carga": charge = f; chargeT = f.t; hold("battle_charge", 1); break;
            case "dash": { final long n = SystemClock.uptimeMillis(); if (n - tapD < 380) { tapD = 0; f.fired = true; pulse("battle_grab"); } else { tapD = n; hold("battle_dash", 1); } break; }   // twice: the grab, as on the console
            case "empuja": hold("battle_blast", 1); fx.add(new Fx(0, f.x, f.y, 0, 0)); break;
            case "transformar": if (nt == 1) change(0); else { panel = true; panelT = SystemClock.elapsedRealtime(); } break;
            case "aliado": if ((flags & PD_PANEL) != 0) hold("team", 1); break;
            case "pausa": pulse(ctx == STORY ? "story_skip" : "battle_pause"); break;
            case "mano": {
                for (F o : fin.values()) if (o != f && o.k.equals("mano") && !o.moved && !o.fired && f.t - o.t < 110) { h.removeCallbacks(o.later); o.k = f.k = "nada"; pulse("battle_grab"); fx.add(new Fx(2, (f.x + o.x) / 2, (f.y + o.y) / 2, 0, 0)); buzz(); return; }   // two fingers at once: the grab
                f.later = () -> { if (!f.moved) { f.fired = true; hold("battle_hit", 1); fx.add(new Fx(2, f.x, f.y, 0, 0)); buzz(); invalidate(); } }; h.postDelayed(f.later, 170); break; }
            default: if (f.b != null && f.b.act != null) hold(f.b.act, 1);
        }
    }

    void axes(float x, float y) { hold(side + "right", Math.max(0, x)); hold(side + "left", Math.max(0, -x)); hold(side + "down", Math.max(0, y)); hold(side + "up", Math.max(0, -y)); }
    static final String[] DIR = {null, "menu_up", "menu_down", "menu_left", "menu_right"};
    void cross(F f, int d) { if (d == f.dir) return; if (f.dir > 0) hold(DIR[f.dir], 0); f.dir = d; if (d > 0) { hold(DIR[d], 1); buzz(); } }
    void follow(F f, float far, float dx, float dy, float d) { if (d > far) { final float k = (d - far) / d * u; f.x0 += dx * k; f.y0 += dy * k; } }   // the centre goes after a thumb that goes far
    void move(F f) {
        final float dx = (f.x - f.x0) / u, dy = (f.y - f.y0) / u, d = (float) Math.hypot(dx, dy), ax = Math.abs(dx), ay = Math.abs(dy); if (d > 2.5f && !f.k.equals("mano")) f.moved = true;
        switch (f.k) {
            case "opcion": if (d > 8 && stick == null) { f.k = "cruceta"; stick = f; } else break;
            case "cruceta": {   // one push, one step; held, the game's own repeat. The way only changes when the other one clearly wins
                final boolean v = f.dir == 1 || f.dir == 2, w = f.dir == 0 ? ay >= ax : v ? ay * 1.5f >= ax : ay > ax * 1.5f; final float m = w ? ay : ax;
                cross(f, m < (f.dir == 0 ? 6.5f : 4) ? 0 : w ? (dy < 0 ? 1 : 2) : dx < 0 ? 3 : 4); follow(f, 13, dx, dy, d); break; }
            case "stick": {
                final float R = 15 * size, m = Math.min(1, d / R), n = m < 0.12f ? 0 : (m - 0.12f) / 0.88f; if (d > 0) axes(dx / d * n, dy / d * n); final boolean run = ctx == BATTLE && (f.fired ? d > R * 1.2f : d > R * 1.5f);
                if (run != f.fired) { f.fired = run; hold("battle_dash", run ? 1 : 0); if (run) buzz(); } follow(f, R * 1.9f, dx, dy, d); break; }
            case "mano": if (f.fired || d < 7) break; h.removeCallbacks(f.later); f.moved = true; f.k = "barrido"; f.t1 = SystemClock.uptimeMillis(); side = "battle_"; axes(dx / d, dy / d); hold("battle_dash", 1); buzz(); f.sx = dx / d; f.sy = dy / d; break;   // swipe: quick step that way; held, it goes on flying
            case "barrido": if (d > 7) { f.sx = dx / d; f.sy = dy / d; axes(f.sx, f.sy); follow(f, 16, dx, dy, d); } break;
            case "altura": {
                final String w = dy < -10 ? "battle_rise_fast" : dy < -2.5f ? "battle_rise" : dy > 10 ? "battle_fall_fast" : dy > 2.5f ? "battle_fall" : ""; final int c = w.isEmpty() ? -1 : id(w);
                if (c != f.code) { if (f.code >= 0) Game.touch(f.code, 0); f.code = c; if (c >= 0) Game.touch(c, 1); buzz(); } break; }
            case "aliado": {
                if (f.fired || d < 7) break; f.fired = true; buzz();
                if ((flags & PD_PANEL) != 0) pulse(ax > ay ? (dx < 0 ? "wheel_left" : "wheel_right") : dy < 0 ? "wheel_up" : "wheel_down");
                else if ((flags & PD) != 0) Game.wheel(dy < 0 ? 1 : -1); else pulse(dx < 0 ? "battle_partner_left" : "battle_partner_right");
                break; }
            case "visor": if (fin.size() == 1) Game.look((f.sx - f.x) / getHeight() * 3.6f, (f.y - f.sy) / getHeight() * 2.2f, 1); f.sx = f.x; f.sy = f.y; break;
        }
    }
    void end(F f, boolean lost) {
        final long ms = SystemClock.uptimeMillis() - f.t; final float dx = (f.x - f.x0) / u, dy = (f.y - f.y0) / u, d = (float) Math.hypot(dx, dy); if (f.b != null) f.b.on = false; if (f.c != null) f.c.on = false;
        switch (f.k) {
            case "cruceta": cross(f, 0); stick = null; break;
            case "opcion": if (!lost && ms < 600) { buzz(); fx.add(new Fx(2, f.x, f.y, 0, 0)); if (!glyph(f)) Game.tap(f.x / getWidth(), f.y / getHeight()); } break;
            case "ficha": hold(f.c.act, 0); break;
            case "stick": {
                axes(0, 0); if (f.fired) hold("battle_dash", 0); stick = null; if (lost || ctx != BATTLE || ms > 230) break;
                if (!f.fired && d > 8) { axes(dx / d, dy / d); hold("battle_dash", 1); h.postDelayed(() -> { hold("battle_dash", 0); if (stick == null) axes(0, 0); }, 110); }   // flick: quick step
                break; }
            case "mano": h.removeCallbacks(f.later); if (f.fired) hold("battle_hit", 0); else if (!lost) { pulse("battle_hit"); fx.add(new Fx(0, f.x, f.y, (float) (Math.random() * 60), 0)); if (hintT > 0) hintT = Math.min(hintT, SystemClock.elapsedRealtime() + 1500); } break;
            case "barrido": { fx.add(new Fx(1, f.x, f.y, f.sx, f.sy)); final Runnable r = () -> { hold("battle_dash", 0); if (stick == null) axes(0, 0); else move(stick); }; final long left = 110 - (SystemClock.uptimeMillis() - f.t1); if (lost || left <= 0) r.run(); else h.postDelayed(r, left); break; }
            case "carga": hold("battle_charge", 0); charge = null; break;
            case "tecnica": case "altura": if (f.code >= 0) Game.touch(f.code, 0); break;
            case "zona": if (!lost && !f.moved && !glyph(f)) pulse("story_next"); break;
            case "empuja": hold("battle_blast", 0); break;
            case "aliado": if ((flags & PD_PANEL) != 0) h.postDelayed(() -> hold("team", 0), 200); else if (!f.fired && !lost) pulse((flags & PD) != 0 ? "team" : "battle_partner_right"); break;
            case "toque": if (!lost && !f.moved) pulse(ctx == BATTLE ? "battle_pause" : "menu_accept"); break;
            case "visor": if (!lost && !f.moved && ms < 400) glyph(f); break;
            case "dash": if (!f.fired) hold("battle_dash", 0); break;
            case "nada": case "pausa": case "transformar": break;
            default: if (f.b != null && f.b.act != null) hold(f.b.act, 0);
        }
    }
    // a button pictured by the game: its picture and the text at its right
    boolean glyph(F f) {
        final float x = f.x / getWidth(), y = f.y / getHeight(), py = f.y > getHeight() * 0.86f ? 0.07f : 0.035f; int o = -1; float m = 9;
        for (int i = 0; i < glyphs; i++) {
            final float x0 = gr[i * 4], y0 = gr[i * 4 + 1], x1 = gr[i * 4 + 2], y1 = gr[i * 4 + 3]; if (y < y0 - py || y > y1 + py) continue;
            float lim = x1 + (y0 > 0.88f ? 0.13f : 0.03f); for (int k = 0; k < glyphs; k++) if (k != i && Math.abs(gr[k * 4 + 1] - y0) < 0.05f && gr[k * 4] > x1 - 0.005f) lim = Math.min(lim, gr[k * 4] - 0.012f);
            if (x < x0 - 0.03f || x > Math.max(lim, x1 + 0.01f)) continue; final float d = Math.max(0, x - x1) + Math.max(0, x0 - x); if (d < m) { m = d; o = st[23 + i]; }
        }
        if (o < 0) return false; pulse(o); return true;
    }
    static String at(String[] n, int i) { return i < n.length ? n[i] : ""; }

    // --- drawing
    static int tone(int c, float a) { return c & 0xFFFFFF | (int) (Math.max(0, Math.min(1, a)) * 255) << 24; }
    void fill(int c, float a) { v.setShader(null); v.setStyle(Paint.Style.FILL); v.setColor(tone(c, a * alpha)); }
    void line(int c, float a, float w) { v.setShader(null); v.setStyle(Paint.Style.STROKE); v.setStrokeWidth(w * u); v.setColor(tone(c, a * alpha)); }
    void grad(float x0, float y0, float x1, float y1, int a, int b) { v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new LinearGradient(x0, y0, x1, y1, a, b, Shader.TileMode.CLAMP)); }
    void sign(Canvas c, int r, float x, float y, float k, float a) { p.setAlpha((int) (Math.min(1, a * alpha) * 255)); rb.set(x - k, y - k, x + k, y + k); c.drawBitmap(pic(r), null, rb, p); }
    void text(Canvas c, Typeface f, String s, float x, float y, float z, int col, float a, Paint.Align l, float edge, int ec) {
        q.setTypeface(f); q.setTextSize(z); q.setTextAlign(l); if (edge > 0) { q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(z * edge); q.setStrokeJoin(Paint.Join.ROUND); q.setColor(tone(ec, a)); c.drawText(s, x, y, q); } q.setStyle(Paint.Style.FILL); q.setColor(tone(col, a)); c.drawText(s, x, y, q);
    }
    void slant(RectF r, float k) { path.rewind(); path.moveTo(r.left + k, r.top); path.lineTo(r.right, r.top); path.lineTo(r.right - k, r.bottom); path.lineTo(r.left, r.bottom); path.close(); }
    static float ease(float t) { t = Math.max(0, Math.min(1, t)); return 1 - (1 - t) * (1 - t) * (1 - t); }

    @Override protected void onDraw(Canvas c) {
        if (getWidth() == 0 || ctx < 0 || (flags & PADS) != 0) return;
        final long now = SystemClock.elapsedRealtime(), up = SystemClock.uptimeMillis(); final float beat = now % 800 / 800f, z = u * size; boolean run = false;
        if (ctx == MENU) { if (side() && (flags & LIVE) == 0) margins(c); lay(); if (bar()) for (int i = 0; i < chips.length; i++) if (!chips[i].r.isEmpty()) chip(c, chips[i], i == 4); }
        if (stick != null || (fight() && (flags & CLASH) == 0 || ctx == STORY)) ring(c, z);
        for (B b : all) {
            if (!shown(b)) continue; final boolean call = b.id.equals("contra") || b.id.equals("empuja") || b.id.equals("carga") && (flags & PROMPT) != 0; float k = b.r / 0.8f * (b.on ? 1.08f : 1);
            if (b.id.equals("altura")) { rise(c, b); continue; } if (b.id.equals("transformar")) { medal(c, b); continue; }
            if (call) { run = true; line(b.id.equals("carga") ? GOLD : HOT, 0.9f * (1 - beat), 0.9f * (1 - beat) + 0.2f); c.drawCircle(b.cx, b.cy, b.r * (1 + 0.42f * beat), v); k *= 1 + 0.05f * (float) Math.sin(beat * 6.283f); }
            if (b.on) { v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new RadialGradient(b.cx, b.cy, b.r * 1.5f, tone(0xFFFFFF, 0.55f), 0xFFFFFF, Shader.TileMode.CLAMP)); c.drawCircle(b.cx, b.cy, b.r * 1.5f, v); }
            sign(c, b.id.equals("ki") && (flags & COMBO) != 0 ? R.drawable.c_fuerte : b.img, b.cx, b.cy, k, b.on || call ? 1 : 0.88f); if (b.id.equals("empuja")) text(c, fight, es ? "¡EMPUJA!" : "PUSH!", b.cx, b.cy + b.r * 0.15f, b.r * 0.36f, 0xFFFFFF, 1, Paint.Align.CENTER, 0.16f, 0xB02A00);
        }
        if (cards()) run |= techniques(c, z, up);
        if (panel) run |= gallery(c, z, now);
        for (Iterator<Fx> i = fx.iterator(); i.hasNext(); ) { final Fx f = i.next(); final float t = (up - f.t) / (f.k == 1 ? 260f : 210f); if (t >= 1) { i.remove(); continue; } run = true; effect(c, f, t); }
        if (!say.isEmpty() && now < sayT) text(c, fight, say, getWidth() * 0.5f, getHeight() * 0.25f, 5.6f * u, 0xFFFFFF, 1, Paint.Align.CENTER, 0.14f, INK);
        if (hintT > now && fight() && !cards()) hints(c, Math.min(1, (hintT - now) / 400f));
        if (ctx != MENU && Game.TESTS) text(c, fight, fps, getWidth() * 0.5f + 8 * u, 8.2f * u, 3.4f * u, 0xFFFFFF, 0.8f, Paint.Align.LEFT, 0.16f, INK);
        drawn = up; late = false; if (run) soon();
    }
    // the controls are drawn 30 times per second at most: the game needs the same graphics card
    long drawn; boolean late;
    void soon() { final long w = drawn + 33 - SystemClock.uptimeMillis(); if (w <= 0) invalidate(); else if (!late) { late = true; postInvalidateDelayed(w); } }
    void margins(Canvas c) {   // the menus are 16:9: what is left at the sides of a wider screen
        final float w = band(), W = getWidth(), H = getHeight(); for (int s = 0; s < 2; s++) { final float a = s == 0 ? 0 : W - w, b = s == 0 ? w : W; grad(0, 0, 0, H, 0xFF123C9C, 0xFF07163F); c.drawRect(a, 0, b, H, v); final float e = s == 0 ? w : W - w, k = s == 0 ? -1 : 1; grad(e, 0, e + k * 7 * u, 0, 0x66000820, 0x00000820); c.drawRect(Math.min(e, e + k * 7 * u), 0, Math.max(e, e + k * 7 * u), H, v); fill(0x6FC0FF, 0.8f); c.drawRect(Math.min(e, e + k * 0.35f * u), 0, Math.max(e, e + k * 0.35f * u), H, v); }
    }
    // menu buttons with the look of the game's own bars: blue, and the chosen one's yellow for accept
    void chip(Canvas c, Chip k, boolean yes) {
        final RectF r = k.r; final float s = 2.6f * u; slant(r, s); final String t = es ? k.es : k.en;
        grad(0, r.top, 0, r.bottom, k.on ? 0xFFFFFFFF : yes ? 0xFFFFFDF0 : 0xFF2E8BF2, k.on ? 0xFFFFE9A0 : yes ? 0xFFF5DC4E : 0xFF0B3FA6); c.drawPath(path, v);
        c.save(); c.clipPath(path); rb.set(r.left, r.top, r.right, r.top + r.height() * 0.46f); fill(0xFFFFFF, yes ? 0.55f : 0.16f); c.drawRect(rb, v);
        fill(yes ? 0xF7A71E : 0x57B4FF, 0.9f); rb.set(r.left, r.bottom - 0.9f * u, r.right, r.bottom); c.drawRect(rb, v); c.restore(); line(yes ? 0xE88A10 : 0xBFE1FF, 0.95f, 0.36f); slant(r, s); c.drawPath(path, v);
        q.setTypeface(menu); q.setTextSize(5.8f * u); final float z = 5.8f * u * Math.min(1, (r.width() - 4.4f * u) / q.measureText(t));
        text(c, menu, t, r.centerX() - 0.2f * u, r.centerY() + z * 0.35f, z, yes || k.on ? 0xE2531B : 0xFFFFFF, 1, Paint.Align.CENTER, 0.20f, yes || k.on ? 0xFFFFFF : 0x0A2C74);
    }
    boolean techniques(Canvas c, float z, long up) {
        boolean run = false;
        for (int i = 0; i < rows; i++) {
            boolean on = false; for (F f : fin.values()) if (f.k.equals("tecnica") && f.dir == i && !f.fired) on = true; final boolean l = lock(i); final int col = ult(i) ? ULT : skill(i) ? KI : HOT; final float t = ease((up - chargeT - i * 28) / 170f), a = (l ? 0.5f : 1) * t, k = SKEW * z; run |= t < 1;
            card(i); rf.offset((1 - t) * 26 * z - (on ? 2 * z : 0), 0); final float x0 = rf.left, x1 = rf.right, y0 = rf.top, y1 = rf.bottom, hh = y1 - y0; slant(rf, k); alpha = a;
            grad(x0, 0, x1, 0, on ? tone(col, 1) : tone(INK, 0.86f * a), on ? tone(col, 0.75f) : tone(INK, 0.42f * a)); c.drawPath(path, v); c.save(); c.clipPath(path);
            v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new RadialGradient(x0 + 5 * z, (y0 + y1) / 2, 24 * z, tone(col, on ? 0 : 0.55f * a), col & 0xFFFFFF, Shader.TileMode.CLAMP)); c.drawRect(x0, y0, x0 + 30 * z, y1, v);
            fill(on ? 0xFFFFFF : col, 1); path.rewind(); path.moveTo(x0 + k, y0); path.lineTo(x0 + k + 1.5f * z, y0); path.lineTo(x0 + 1.5f * z, y1); path.lineTo(x0, y1); path.close(); c.drawPath(path, v); fill(0xFFFFFF, 0.5f); c.drawRect(x0, y0, x1, y0 + 0.28f * u, v); c.restore();
            final int n = ult(i) ? 0 : cost(i) / (skill(i) ? 100000 : 20000); float right = x1 - k - 2 * z; for (int j = 0; j < n && j < 9; j++) { final float w = 1.7f * z, h2 = hh * 0.40f; rb.set(right - w - (n - 1 - j) * 2.5f * z, y0 + (hh - h2) / 2, right - (n - 1 - j) * 2.5f * z + 0.9f * z, y0 + (hh + h2) / 2); slant(rb, 0.9f * z); fill(on ? 0xFFFFFF : col, 1); c.drawPath(path, v); }
            right -= n * 2.5f * z + 1.5f * z; final float tx = x0 + k + 3.4f * z; float ts = hh * 0.60f; q.setTypeface(fight); q.setTextSize(ts); final float tw = q.measureText(at(names, i)); if (tw > right - tx) ts *= (right - tx) / tw; text(c, fight, at(names, i), tx, y0 + hh * 0.5f + ts * 0.34f, ts, 0xFFFFFF, a, Paint.Align.LEFT, 0.10f, INK);
        }
        alpha = 1; return run;
    }
    void portrait(Canvas c, int id, RectF r, float a) { final Bitmap b = faces.get(id); if (b == null) return; final float w = r.width(), k = r.height(), s = Math.max(w, k) / b.getWidth(); mx.setScale(s, s); mx.postTranslate(r.centerX() - b.getWidth() * s / 2, r.top); p.setAlpha((int) (a * 255)); c.drawBitmap(b, mx, p); }
    void medal(Canvas c, B b) {   // the next form, ready to be taken
        final int i = next(); final boolean ready = ok(i); final float r = b.r * (b.on ? 1.08f : 1); fill(INK, 0.55f); c.drawCircle(b.cx, b.cy, r, v); c.save(); path.rewind(); path.addCircle(b.cx, b.cy, r * 0.94f, Path.Direction.CW); c.clipPath(path);
        grad(0, b.cy - r, 0, b.cy + r, ready ? 0xCCFFB02E : 0x66203050, ready ? 0x99C23A08 : 0x660A1122); c.drawCircle(b.cx, b.cy, r, v); rb.set(b.cx - r, b.cy - r * 0.92f, b.cx + r, b.cy + r * 1.08f); portrait(c, st[52 + i * 4], new RectF(rb), ready ? 1 : 0.5f); c.restore();
        line(ready ? GOLD : 0xFFFFFF, ready ? 1 : 0.4f, 0.5f); c.drawCircle(b.cx, b.cy, r, v); if (ready) { line(GOLD, 0.8f, 0.3f); rb.set(b.cx - r * 1.16f, b.cy - r * 1.16f, b.cx + r * 1.16f, b.cy + r * 1.16f); c.drawArc(rb, -150, 60, false, v); c.drawArc(rb, 30, 60, false, v); }
    }
    boolean gallery(Canvas c, float z, long now) {
        boolean run = false; final RectF r = new RectF();
        for (int i = 0; i < nt; i++) {
            final float t = ease((now - panelT - i * 35) / 190f), k = 2.4f * z; run |= t < 1; final boolean o = ok(i); final int act = st[49 + i * 4], col = act == id("special_fusion1") || act == id("special_fusion2") || act == id("special_fusion3") ? 0xB46BFF : act == id("special_detransform") ? KI : GOLD; form(i); rf.offset(-(1 - t) * 10 * z, 0); r.set(rf); slant(r, k); alpha = t;
            c.save(); c.clipPath(path); grad(0, r.top, 0, r.bottom, o ? tone(col, 0.95f * t) : tone(0x2A3550, 0.9f * t), tone(INK, 0.95f * t)); c.drawRect(r, v); rb.set(r.left + 1.5f * z, r.top + 0.8f * z, r.right - 1.5f * z, r.top + 0.8f * z + r.width() - 3 * z); portrait(c, st[52 + i * 4], new RectF(rb), t * (o ? 1 : 0.38f));
            grad(0, r.bottom - 12 * z, 0, r.bottom - 5 * z, tone(INK, 0), tone(INK, 0.94f * t)); c.drawRect(r.left, r.bottom - 12 * z, r.right, r.bottom, v); fill(o ? col : 0x64708A, 1); c.drawRect(r.left, r.bottom - 0.9f * z, r.right, r.bottom, v); c.restore();
            line(0xFFFFFF, o ? 0.9f : 0.35f, 0.32f); slant(r, k); c.drawPath(path, v); name(c, at(forms, i), r.centerX() - k * 0.35f, r.bottom - 2.2f * z, r.width() - k - 2 * z, 3.7f * z, (o ? 1 : 0.6f) * t);
            final int n = st[50 + i * 4]; for (int j = 0; j < n && j < 6; j++) { final float x = r.left + k + (1 + j * 2.2f) * z; rb.set(x, r.top + 1.3f * z, x + 2.1f * z, r.top + 4 * z); slant(rb, 0.6f * z); fill(KI, 1); c.drawPath(path, v); line(INK, 0.8f, 0.2f); c.drawPath(path, v); }
        }
        alpha = 1; return run;
    }
    void name(Canvas c, String s, float x, float y, float w, float z, float a) {   // up to two lines
        q.setTypeface(fight); q.setTextSize(z); String s2 = null; if (q.measureText(s) > w) { int m = -1; for (int i = s.indexOf(' '); i > 0; i = s.indexOf(' ', i + 1)) if (m < 0 || Math.abs(i - s.length() / 2) < Math.abs(m - s.length() / 2)) m = i; if (m > 0) { s2 = s.substring(m + 1); s = s.substring(0, m); } }
        final float t = Math.max(q.measureText(s), s2 == null ? 0 : q.measureText(s2)); if (t > w) z *= w / t; if (s2 != null) { text(c, fight, s, x, y - z * 0.95f, z, 0xFFFFFF, a, Paint.Align.CENTER, 0.14f, INK); s = s2; } text(c, fight, s, x, y, z, 0xFFFFFF, a, Paint.Align.CENTER, 0.14f, INK);
    }
    void effect(Canvas c, Fx f, float t) {
        final float e = ease(t);
        if (f.k == 0) { c.save(); c.rotate(f.a, f.x, f.y); sign(c, R.drawable.c_impacto, f.x, f.y, (5 + 7 * e) * u, 1 - t); c.restore(); v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new RadialGradient(f.x, f.y, 6 * u, tone(0xFFF3C8, 0.8f * (1 - t)), 0xFFB02E, Shader.TileMode.CLAMP)); c.drawCircle(f.x, f.y, 6 * u, v); }
        else if (f.k == 1) { final float l = 30 * u, x = f.x + f.a * e * 8 * u, y = f.y + f.b * e * 8 * u, w = 1.7f * u * (1 - t), bx = x - f.a * l, by = y - f.b * l; path.rewind(); path.moveTo(bx, by); path.lineTo(x - f.b * w, y + f.a * w); path.lineTo(x + f.a * w * 2.5f, y + f.b * w * 2.5f); path.lineTo(x + f.b * w, y - f.a * w); path.close(); v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new LinearGradient(bx, by, x, y, 0x0037C6F4, tone(0xE8FBFF, 1 - t), Shader.TileMode.CLAMP)); c.drawPath(path, v); }
        else { line(0xFFFFFF, 0.9f * (1 - t), 0.7f * (1 - t) + 0.1f); c.drawCircle(f.x, f.y, (3 + 8 * e) * u, v); }
    }
    void ring(Canvas c, float z) {
        final boolean on = stick != null, run = on && stick.fired; final float r = 14 * z, x = on ? stick.x0 : 41 * z, y = on ? stick.y0 : getHeight() - 31 * z; float kx = 0, ky = 0;
        if (on) { kx = stick.x - x; ky = stick.y - y; final float m = Math.max(1, (float) Math.hypot(kx, ky) / r); kx /= m; ky /= m; }
        if (!on) { line(0xFFFFFF, 0.24f, 0.28f); c.drawCircle(x, y, r * 0.86f, v); fill(0xFFFFFF, 0.12f); c.drawCircle(x, y, r * 0.34f, v); return; }
        v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new RadialGradient(x, y, r, new int[]{tone(INK, 0.10f), tone(INK, 0.20f), tone(INK, 0.52f)}, new float[]{0, 0.6f, 1}, Shader.TileMode.CLAMP)); c.drawCircle(x, y, r, v); line(0xFFFFFF, 0.45f, 0.28f); c.drawCircle(x, y, r, v);
        final float m = (float) Math.hypot(kx, ky); if (m > r * 0.2f) { final int col = run ? HOT : 0xFFFFFF; line(col, 1, run ? 1.1f : 0.6f); rb.set(x - r, y - r, x + r, y + r); c.drawArc(rb, (float) Math.toDegrees(Math.atan2(ky, kx)) - 30, 60, false, v); }
        final float px = x + kx * 0.8f, py = y + ky * 0.8f, k = r * 0.38f; v.setStyle(Paint.Style.FILL); v.setColor(0xFFFFFFFF); v.setShader(new RadialGradient(px, py, k * 1.9f, new int[]{0xFFFFFFFF, tone(run ? 0xFFB26B : 0xCFEFFF, 0.95f), tone(run ? HOT : KI, 0.45f), tone(run ? HOT : KI, 0)}, new float[]{0, 0.30f, 0.52f, 1}, Shader.TileMode.CLAMP)); c.drawCircle(px, py, k * 1.9f, v);
    }
    void rise(Canvas c, B b) {
        final float w = b.r, k = b.r * 2.9f; float y = 0; int way = 0; for (F f : fin.values()) if (f.b == b) { y = Math.max(-11, Math.min(11, (f.y - f.y0) / u)) * u * 0.7f; way = y < -2 * u ? -1 : y > 2 * u ? 1 : 0; }
        rb.set(b.cx - w, b.cy - k, b.cx + w, b.cy + k); fill(INK, 0.42f); c.drawRoundRect(rb, w, w, v); line(0xFFFFFF, b.on ? 0.95f : 0.4f, 0.28f); c.drawRoundRect(rb, w, w, v); v.setStrokeJoin(Paint.Join.MITER);
        for (int s = -1; s < 2; s += 2) { line(0xFFFFFF, way == s ? 1 : 0.75f, 0.75f); final float cy = b.cy + s * k * 0.62f; path.rewind(); path.moveTo(b.cx - w * 0.42f, cy - s * w * 0.2f); path.lineTo(b.cx, cy + s * w * 0.28f); path.lineTo(b.cx + w * 0.42f, cy - s * w * 0.2f); c.drawPath(path, v); }
        fill(b.on ? KI : 0xFFFFFF, b.on ? 1 : 0.7f); c.drawCircle(b.cx, b.cy + y, w * 0.26f, v);
    }
    void hints(Canvas c, float a) {   // only in the first two battles: what the free part of the screen does
        final String[][] t = es ? new String[][]{{"TOCA", "Golpe"}, {"DESLIZA", "Esquiva y vuela"}, {"MANTÉN", "Golpe fuerte"}, {"DOS DEDOS", "Agarre"}} : new String[][]{{"TAP", "Hit"}, {"SWIPE", "Dodge and fly"}, {"HOLD", "Strong hit"}, {"TWO FINGERS", "Grab"}}; final float x = getWidth() * 0.66f;
        for (int i = 0; i < 4; i++) { final float y = getHeight() * 0.40f + i * 8 * u; text(c, fight, t[i][0], x - 1.5f * u, y, 5.2f * u, GOLD, a, Paint.Align.RIGHT, 0.14f, INK); text(c, fight, t[i][1], x + 1.5f * u, y, 5.2f * u, 0xFFFFFF, a, Paint.Align.LEFT, 0.14f, INK); }
    }
}
