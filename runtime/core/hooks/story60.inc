// Story field at 60 fps (items 110, 122): its script and world logic count ticks of 30 Hz, so they keep that rate (one tick every 2 vblanks);
// windows (they use the step), model animation, positions and camera run on every frame, the last two halfway between ticks on the first one
struct S60Ent { uint32_t ent = 0, chibi = 0, vb = 0; float q[3] = {}, m[3] = {}, b = 0, ma = 0; bool mv = false; };   // q, b: place of the tick; m, ma: halfway from the one before
static S60Ent s60_e[64];
static struct { uint32_t last = 0, vb = 0, cam_vb = 0, world_vb = 0, press[2][4] = {}; bool tick = true, on = false, cam = false; float t[3] = {}; } s60;   // t: camera target of the tick
static const uint32_t S60_PAD = 0x08B4E990u, S60_BITS[4] = {0x14, 0x18, 0x30, 0x34};   // pressed and repeat, raw and mapped

static uint32_t s60_stage() { uint32_t s = psp_l32(0x08AEF73Cu); return guest_ptr(s) ? s : 0; }
static bool s60_active() {   // the chapter selection has no stage and runs at 60 in the original too
    if (!patch_story60.val || !psp_fps60() || psp_l32(0x08A78E0Cu) != 1u || battle_active()) return false;
    int b = psp_bank_current();
    return b >= 0 && BANKS[b].indice == 13932 && s60_stage();
}
// presses of the skipped frames reach the next tick; k: 0 script, 1 world
static void s60_keep(int k) { for (int i = 0; i < 4; i++) s60.press[k][i] |= psp_l32(S60_PAD + S60_BITS[i]); }
template <class F> static void s60_give(int k, F run) {
    uint32_t was[4], put[4];
    for (int i = 0; i < 4; i++) {
        was[i] = psp_l32(S60_PAD + S60_BITS[i]); put[i] = was[i] | s60.press[k][i]; s60.press[k][i] = 0;
        if (put[i] != was[i]) psp_s32(S60_PAD + S60_BITS[i], put[i]);
    }
    s60_at(2, run);
    for (int i = 0; i < 4; i++) if (put[i] != was[i] && psp_l32(S60_PAD + S60_BITS[i]) == put[i]) psp_s32(S60_PAD + S60_BITS[i], was[i]);
}
static void s60_rate(int n) { fps30_now = n == 2; psp_s32(0x08A78E0Cu, (uint32_t)n); }
template <class F> static void s60_at(int n, F run) {   // n: vblanks per frame that the game code sees
    int was = (int)psp_l32(0x08A78E0Cu);
    if (was == n) { run(); return; }
    s60_rate(n);
    run();
    if ((int)psp_l32(0x08A78E0Cu) == n) s60_rate(was); else fps30_now = false;
}
template <class F> static void s60_chibis(F f) {
    uint32_t s = s60_stage(), h = s ? psp_l32(s + 4) : 0;
    if (!guest_ptr(h)) return;
    int n = 0;
    for (uint32_t q = psp_l32(h); guest_ptr(q) && q != h && n < 64; q = psp_l32(q), n++) {
        uint32_t ch = psp_l32(q + 8), sl = guest_ptr(ch) ? psp_l32(ch + 16) : 64, e = sl < 64 ? psp_l32(0x08B61178u + 4 * sl) : 0;
        if (guest_ptr(e)) f(ch, e, s60_e[sl]);
    }
}
static void s60_put(const Ctx& c, uint32_t e, const float* p, float a) {
    for (int i = 0; i < 3; i++) ef(e + 0x950 + 4 * i, p[i]);
    ef(e + 0x964, a);
    mpm_call(c, 0x089B2740u, e);
}
static void s60_models(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t vb = s60.vb;
    if (s60.tick) s60.world_vb = vb;
    s60_chibis([&](uint32_t ch, uint32_t e, S60Ent& s) {
        if (!s60.tick) { if (s.mv && s.ent == e && s.chibi == ch && s.vb == s60.last) s60_put(c, e, s.q, s.b); return; }
        float p[3], a = lf(e + 0x964);
        for (int i = 0; i < 3; i++) p[i] = lf(e + 0x950 + 4 * i);
        bool same = s.ent == e && s.chibi == ch && vb - s.vb <= 6u;
        if (same && p[0] == s.m[0] && p[1] == s.m[1] && p[2] == s.m[2] && a == s.ma) { for (int i = 0; i < 3; i++) p[i] = s.q[i]; a = s.b; }   // still the drawn one: not moved
        float d = 0, r = a - s.b;
        for (int i = 0; i < 3; i++) d += (p[i] - s.q[i]) * (p[i] - s.q[i]);
        while (r > 3.14159265f) r -= 6.2831853f;
        while (r < -3.14159265f) r += 6.2831853f;
        bool cut = !same || d > 100.0f * 100.0f;
        for (int i = 0; i < 3; i++) { s.m[i] = cut ? p[i] : (s.q[i] + p[i]) * 0.5f; s.q[i] = p[i]; }
        s.b = a; s.ma = cut ? a : a - r * 0.5f;
        s.ent = e; s.chibi = ch; s.vb = vb;
        s.mv = !cut && (d != 0 || r != 0);
        if (s.mv) s60_put(c, e, s.m, s.ma);
    });
    float sp[64]; uint32_t en[64];
    for (uint32_t i = 0; i < 64; i++) {
        en[i] = psp_l32(0x08B61178u + 4 * i);
        if (!guest_ptr(en[i])) { en[i] = 0; continue; }
        sp[i] = lf(en[i] + 0xCA0); ef(en[i] + 0xCA0, sp[i] * 0.5f);
    }
    orig(c);
    for (uint32_t i = 0; i < 64; i++) if (en[i] && psp_l32(0x08B61178u + 4 * i) == en[i] && lf(en[i] + 0xCA0) == sp[i] * 0.5f) ef(en[i] + 0xCA0, sp[i]);
}
static void s60_camera(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t s = c.r[4], t = s + 752;
    if (c.r[31] != 0x08A85224u) { orig(c); return; }   // field window: follows the player on every frame, before the world
    float p[3], d = 0;
    for (int i = 0; i < 3; i++) { p[i] = lf(t + 4 * i); d += (p[i] - s60.t[i]) * (p[i] - s60.t[i]); }
    bool mid = s60.cam && s60.vb - s60.cam_vb <= 6u && !psp_l8(s + 780) && d > 0 && d <= 100.0f * 100.0f;
    if (mid) for (int i = 0; i < 3; i++) ef(t + 4 * i, (p[i] + s60.t[i]) * 0.5f);
    orig(c);
    if (mid) for (int i = 0; i < 3; i++) ef(t + 4 * i, p[i]);
    memcpy(s60.t, p, sizeof p);
    s60.cam = true; s60.cam_vb = s60.vb;
}
static void s60_between(Ctx& c) {   // the frame between two ticks
    uint32_t dw = psp_l32(0x08A7F778u), ui = psp_l32(0x08A7F768u), s = s60_stage();
    if (guest_ptr(dw) && guest_ptr(ui)) mpm_call(c, 0x089D06ECu, ui, psp_l32(dw + 4024));
    s60_keep(1);
    if (!s || s60.world_vb != s60.last) return;   // paused
    if (s60.cam && s60.cam_vb == s60.last && !psp_l8(s + 780)) {
        float p[3];
        for (int i = 0; i < 3; i++) { p[i] = lf(s + 752 + 4 * i); ef(s + 752 + 4 * i, s60.t[i]); }
        s60.on = false; mpm_call(c, 0x08A84694u, s); s60.on = true;
        for (int i = 0; i < 3; i++) ef(s + 752 + 4 * i, p[i]);
    }
    mpm_call(c, 0x089AF124u);
}
static void s60_draw(Ctx& c, void (*orig)(Ctx&)) {   // what is drawn from the character itself (labels, marks) uses the same place
    struct Was { uint32_t ch; float p[3]; } w[64]; int n = 0;
    if (s60.tick) s60_chibis([&](uint32_t ch, uint32_t e, S60Ent& s) {
        if (s.ent != e || s.chibi != ch || s.vb != s60.vb || n >= 64) return;
        for (int i = 0; i < 3; i++) if (lf(ch + 20 + 4 * i) != s.q[i]) return;
        w[n].ch = ch;
        for (int i = 0; i < 3; i++) { w[n].p[i] = s.q[i]; ef(ch + 20 + 4 * i, s.m[i]); }
        n++;
    });
    orig(c);
    for (int k = 0; k < n; k++) for (int i = 0; i < 3; i++) ef(w[k].ch + 20 + 4 * i, w[k].p[i]);
}
static bool s60_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    if (dir == 0x0884EAE4u) {   // scripts: first in the frame, it decides the tick
        s60.on = s60_active();
        s60.vb = psp_l32(0x08A78E14u);
        s60.tick = !s60.on || s60.vb - s60.last >= 2u;
        if (s60.tick) s60.last = s60.vb;
        if (!s60.on) { memset(s60.press, 0, sizeof s60.press); orig(c); }
        else if (s60.tick) s60_give(0, [&] { orig(c); });
        else s60_keep(0);
        return true;
    }
    if (dir == 0x089CFA54u && c.r[31] == 0x089BFB78u && (s60.on || s60_active())) c.f[12].f *= 2.0f;   // screen fades: they advance on every frame
    if (dir != 0x08A87B54u && dir != 0x08A87BACu && dir != 0x08A84694u && dir != 0x089AF124u && dir != 0x089D06ECu) return false;
    if (!s60.on) return false;
    if (dir == 0x08A87B54u) { if (s60.tick) s60_give(1, [&] { orig(c); }); else s60_between(c); return true; }
    if (dir == 0x08A87BACu) { s60_draw(c, orig); return true; }
    if (dir == 0x08A84694u) { s60_camera(c, orig); return true; }
    if (dir == 0x089D06ECu) s60_at(1, [&] { orig(c); });   // windows
    else s60_at(1, [&] { s60_models(c, orig); });
    return true;
}
