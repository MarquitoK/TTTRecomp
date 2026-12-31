// Story map with the BT3 / SZ bars (item 126): the battle panels fed with the map's own values, player top left and companion bottom left as TTT;
// ki = the vigour, energy = the union stock; TTT's action icon stays. Bars slide with TTT's own ones. Original (Full): TTT's bars with the names
static const uint32_t SHU_BANK = 13932;
static struct { uint32_t hud = 0, vb[2] = {0, 0}; int mode = 0, want = -1; } shu_h;
int psp_story_sys(int ch);   // renders.h: roster number of a map character

struct ShuFace { int s = -1; bool asked = false; };
struct ShuFaceRes { int s = -1; std::shared_ptr<BhPng> p; };
static ShuFace shu_fc[2];
static ShuFaceRes shu_fr[2];
static std::mutex shu_fmx;
bool psp_hud_face_raw(int s, std::vector<uint32_t>& px, int* w, int* h);
static bool shu_face(const BhPng** raw) {   // false while the render is being read
    int k = bh_pn & 1, s = shu_v.s;
    if (s < 0) return true;
    if (!shu_fc[k].asked || shu_fc[k].s != s) {
        shu_fc[k].asked = true; shu_fc[k].s = s; bh_fc[k].gen = 0;
        std::thread([k, s] {
            auto p = std::make_shared<BhPng>();
            p->ok = psp_hud_face_raw(s, p->px, &p->w, &p->h);
            std::lock_guard<std::mutex> g(shu_fmx);
            shu_fr[k].s = s; shu_fr[k].p = p;
        }).detach();
    }
    static std::shared_ptr<BhPng> hold[2];
    { std::lock_guard<std::mutex> g(shu_fmx); if (shu_fr[k].s != s) return false; hold[k] = shu_fr[k].p; }
    if (hold[k]->ok) *raw = hold[k].get();
    return true;
}

static void shu_begin() {
    const char* e = getenv("TTT_HUD_BT3");
    shu_h.want = e ? atoi(e) : 0;
    shu_h.mode = shu_h.want == 3 && sz_mod() && sz_load() ? 3 : shu_h.want == 2 && bh_mod() ? 2 : 0;
    shu_h.vb[0] = shu_h.vb[1] = 0;
    shu_fc[0] = shu_fc[1] = ShuFace();
    if (shu_h.mode) bh_kit(shu_h.mode == 3, true);
    if (shu_h.mode == 2 && !bh_ok) shu_h.mode = 0;
    static int logs = 0;
    if (logs++ < 20) printf("hud historia: barras del mapa %s (memoria del HUD %u KB)\n", shu_h.mode == 3 ? "SZ" : shu_h.mode == 2 ? "BT3" : "originales", psp_alloc_used() / 1024);
}
static int shu_mode() {
    const char* e = getenv("TTT_HUD_BT3");
    if ((e ? atoi(e) : 0) != shu_h.want) shu_begin();
    else if (shu_h.mode && (shu_h.mode == 3 ? !bh_sz_kit : !bh_loaded || bh_sz_kit)) shu_begin();   // a menu took the textures out of the pool
    return shu_h.mode;
}
static int shu_count(uint32_t p) { int t = guest_ptr(p) ? (int)psp_l32(p) : 0; return t ? t : guest_ptr(p) ? (int)psp_l32(p + 8) : 0; }   // animated counter: its goal, or the value at rest
static uint32_t shu_virtual(const Ctx& c, uint32_t o, uint32_t vt, uint32_t slot) {
    uint32_t fn = guest_ptr(vt) ? psp_l32(vt + slot + 4) : 0;
    return guest_ptr(fn) ? hud_guest(c, fn, o + (uint32_t)(int16_t)psp_l16(vt + slot)) : 0;
}
static bool shu_closing() {   // state 2 of the HUD root
    uint32_t h = psp_l32(shu_h.hud + 104), tab = guest_ptr(h) ? psp_l32(h + 4) : 0;
    int n = guest_ptr(tab) ? (int)psp_l32(h + 12) : 0;
    for (int i = 0; i < n && i < 8; i++) if (psp_l32(tab + 8 * i) == 2) return psp_l32(tab + 8 * i + 4) == psp_l32(h);
    return false;
}
static uint32_t shu_name(const Ctx& c, int s) {
    uint32_t g = s < 0 ? 0xFFu : hud_guest(c, 0x08852B58u, (uint32_t)s) & 0xFF, id = g == 0xFF ? 0x10000u : psp_l32(ro_name_tab_b() + 4 * g), t = id > 0xFFFF ? 0 : hud_guest(c, 0x0883EE74u, id, 0xFFFFFFFFu);
    return t && psp_l16(t) ? t : 0;
}
static void shu_senzu(const Ctx& c) {   // icon and count under the blast digit, as the battle ones
    float x0 = 1e9f, x1 = -1e9f;
    uint32_t hi = psp_l32(shu_h.hud + 112), hb = psp_l32(shu_h.hud + 128), hd = psp_l32(shu_h.hud + 156), sl = guest_ptr(hi) ? psp_l32(hi + 8) : 0;
    int r[4];
    bh_sz_edge[0] = -1;
    if (!bh_sz_rect(sl, r) || !psp_l8(hi + 0x15)) return;
    bh_sz_piece(c, psp_l32(hi), sl, 3 + (int)lroundf(bh_dx) - r[0], 39 - r[1], 0.85f, 0.85f, &x0, &x1);
    if (guest_ptr(hb) && psp_l8(hb + 0x15)) bh_sz_piece(c, psp_l32(hb), psp_l32(hb + 8), 0, 0, 0.85f, 0.85f, &x0, &x1);   // the bean: the first piece only holds the places
    if (guest_ptr(hd) && psp_l8(hd + 0x15)) bh_sz_piece(c, psp_l32(hd), psp_l32(hd + 8), 0, 0, 0.85f, 0.85f, &x0, &x1);
    if (x1 > x0) bh_sz_edge[0] = x1 - bh_dx;
}
static bool shu_shown(const Ctx& c, uint32_t o, int* k, int* r) {   // the bar is on screen: its side and TTT's rect
    uint32_t h = psp_l32(o + 136), sl = guest_ptr(h) ? psp_l32(h + 8) : 0;
    *k = (int)psp_l32(o + 236);
    return *k >= 0 && *k <= 1 && psp_l8(o + 248) && bh_sz_rect(sl, r) && psp_l8(h + 0x15) && !shu_virtual(c, o, psp_l32(o + 64), 64);
}
static void shu_full_name(const Ctx& c, uint32_t o) {   // under TTT's life bar, sliding with it
    int k, r[4];
    uint32_t font = psp_l32(0x08A78EECu);
    if (!shu_h.hud || shu_h.want != 1 || !nm_want() || !font || !shu_shown(c, o, &k, r)) return;
    if (uint32_t str = shu_name(c, psp_story_sys((int)psp_l32(o + 240)))) bh_name_put(c, font, str, r[0] + (k ? 72 : 73), r[1] + (k ? 23 : 21));
}
static bool shu_bar(const Ctx& c, uint32_t o) {
    int mode = shu_h.hud ? shu_mode() : 0, k, r[4];
    if (!mode) return false;
    if (!shu_shown(c, o, &k, r)) return true;
    uint32_t link = psp_l32(shu_h.hud + 188), who = guest_ptr(link) ? psp_l32(link + 8 * (uint32_t)k) : 0, v = guest_ptr(who) ? shu_virtual(c, who, psp_l32(who + 8), 168) : 0;
    if (!guest_ptr(v)) return true;
    float ki = lf(v + 12), kim = lf(v + 16);
    bool closing = shu_closing();
    shu_v.hp = std::max(0, (int)psp_l32(v + 4)); shu_v.hpm = (int)psp_l32(v + 8);
    if (shu_v.hpm <= 0) return true;
    shu_v.ki = kim > 0 ? (int)lroundf(100000 * std::max(0.0f, std::min(1.0f, ki / kim))) : 0;
    shu_v.en = std::max(0, std::min(500000, shu_count(psp_l32(shu_h.hud + 184))));
    shu_v.senzu = std::max(0, shu_count(psp_l32(shu_h.hud + 176)));
    shu_v.s = psp_story_sys((int)psp_l32(o + 240));
    shu_v.name = shu_name(c, shu_v.s);
    uint32_t vb = psp_l32(0x08A78E14u);
    if (!shu_h.vb[k] || vb - shu_h.vb[k] > 10u) { bh_hp_shown[k] = bh_ki_shown[k] = -1; bh_hp_drain[k] = 100; bh_ki_drain[k] = 400; bh_vb_last[k] = 0; bh_aura[k] = 0; }
    shu_h.vb[k] = vb;
    bh_dx = mode == 3 && !closing ? 0.0f : std::min(0.0f, (r[0] - (k ? 0 : 7)) * 1.3f);
    shu_v.on = true;
    bh_pn = k; bh_cur_bar = o; bh_oy = k ? BH_BOT : 0;
    if (mode == 3) sz_panel(c, 0, 0, k, k ? SZ_BOT : 0);
    else {
        bh_begin(); bh_panel(c, 0, 0); bh_end();
        if (!k) shu_senzu(c);
        bh_name(c, 0, 0, k == 1);
    }
    shu_v.on = false;
    bh_oy = 0; bh_dx = 0;
    static int logs[2] = {0, 0};
    if (logs[k]++ < 3) printf("hud historia: barra %d personaje %d (%d) vida %d/%d ki %d energia %d semillas %d x %d\n", k, (int)psp_l32(o + 240), shu_v.s, shu_v.hp, shu_v.hpm, shu_v.ki, shu_v.en, shu_v.senzu, r[0]);
    return true;
}
static bool shu_hud_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    if (dir != 0x08AD3C94u && dir != 0x08AD49C0u && dir != 0x08AD4E74u && dir != 0x08AD6310u) return false;
    int b = psp_bank_current();
    if (b < 0 || BANKS[b].indice != SHU_BANK) return false;
    uint32_t o = c.r[4];
    if (dir == 0x08AD3C94u) { if (!shu_bar(c, o)) { orig(c); shu_full_name(c, o); } return true; }
    if (dir == 0x08AD4E74u) { shu_h.hud = 0; orig(c); return true; }
    if (dir == 0x08AD49C0u) { orig(c); shu_h.hud = o; shu_begin(); return true; }
    if (!shu_h.hud || !shu_mode()) { orig(c); return true; }
    static const uint8_t P[6] = {112, 128, 132, 136, 152, 156};   // senzu, vigour, union stock: inside the panels
    uint8_t was[6];
    for (int i = 0; i < 6; i++) if (uint32_t h = psp_l32(o + P[i])) { was[i] = psp_l8(h + 0x15); psp_s8(h + 0x15, 0); }
    orig(c);
    for (int i = 0; i < 6; i++) if (uint32_t h = psp_l32(o + P[i])) psp_s8(h + 0x15, was[i]);
    return true;
}
