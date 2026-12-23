// Item 93, tournaments of BT3 (mod with a Tournament folder): BT3's movies played by the port over the background of the multiplayer menu
#include "ui/fod.h"

enum { TNN_LOAD = 60, TNN_PAK, TNN_ANIM, TNN_DRAW };
enum { TP_LOAD, TP_WAIT, TP_IN, TP_MENU, TP_OUT, TP_DONE };
enum { TL_TOP, TL_TOUR, TL_INFO, TL_LEVEL, TL_NUM, TL_N };
enum { TH_BG, TH_LAYERS, TH_FIRE, TH_ROOT, TH_N };
static const int TN_TITLE = 196;   // title of the header in the multiplayer pak (AGS, then a texture per language)

struct TnMovie { fod::Movie m; std::vector<std::vector<std::string>> t; bool on = false; };
struct TnData {
    bool ok = false; int lang = -1;
    std::map<std::string, std::vector<std::pair<int, std::vector<std::string>>>> movies;
    std::vector<std::string> line;
    int cpu[15] = {}, prize[5][21] = {};
};
static TnData tn_d;
// the mode's clock and open tournament, as BT3 keeps them in its save
struct TnSave { int hour = 7, open = -1, level = 0, seen = 0; };
static TnSave tn_s;

static uint32_t tn_w = 0, tn_loader = 0, tn_hnd[TH_N], tn_hld[TH_N], tn_hdr = 0, tn_nav = 0, tn_mem = 0, tn_vb = 0, tn_seen = 0;
static int tn_phase = TP_LOAD, tn_lv = 0, tn_cur[TL_N] = {}, tn_seq = 0, tn_say = -1, tn_sayt = 0, tn_blink = 90, tn_wait = 0, tn_icon = 0;
static int tn_age = 0, tn_back = 0;   // frames since the button bar was made / until the main menu is shown again
float psp_gpu_fade_now();
static bool tn_want = false, tn_invite = false, tn_chosen = false;
static TnMovie tn_menu, tn_msg, tn_inv;

static bool tn_on() {
    static int v = -1; static uint32_t at = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (v < 0 || vb - at > 600) { v = !psp_cr_file("Tournament/movies.txt").empty(); at = vb; }
    return v > 0;
}
static bool tn_busy() { return tn_w || tn_want; }
static bool tn_shown() { return tn_w && psp_l32(0x08A78E14u) - tn_seen <= 3; }
static void tn_ask() { tn_want = true; }
static void tn_menu_back() { tn_back = 10; }

static uint32_t tn_desc(uint32_t lang) {
    static const char* T[2] = {"Enter the tournaments and fight your way to the final.", "Participa en los torneos y llega hasta la final."};
    cr_setup();
    return cr_u16(T[mpm_li(lang)], 14);
}

static std::string tn_file(const std::string& rel) {
    std::string f = psp_cr_file(std::string("Tournament/") + (tn_d.lang ? "es/" : "en/") + rel);
    if (f.empty()) f = psp_cr_file("Tournament/common/" + rel);
    if (f.empty()) f = psp_cr_file(std::string("Tournament/") + (tn_d.lang ? "en/" : "es/") + rel);
    return f;
}
static std::vector<uint8_t> tn_read(const std::string& f) {
    std::vector<uint8_t> d;
    if (FILE* fp = f.empty() ? nullptr : fopen(f.c_str(), "rb")) {
        fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
        d.resize(n > 0 ? (size_t)n : 0);
        if (fread(d.data(), 1, d.size(), fp) != d.size()) d.clear();
        fclose(fp);
    }
    return d;
}
static std::vector<std::string> tn_lines(const std::string& f) {
    std::vector<std::string> v(1);
    for (uint8_t ch : tn_read(f)) { if (ch == '\n') v.emplace_back(); else if (ch != '\r') v.back() += (char)ch; }
    return v;
}
static void tn_ints(const std::string& s, int* o, int n) { const char* p = s.c_str(); char* e; for (int i = 0; i < n; i++, p = e) { o[i] = (int)strtol(p, &e, 10); if (e == p) break; } }
static bool tn_data(int lang) {
    if (tn_d.ok && tn_d.lang == lang) return true;
    tn_d = TnData(); tn_d.lang = lang;
    std::vector<std::pair<int, std::vector<std::string>>>* mv = nullptr;
    for (auto& l : tn_lines(psp_cr_file("Tournament/movies.txt"))) {
        size_t q = l.find('=');
        if (l.size() > 2 && l[0] == '[') mv = &tn_d.movies[l.substr(1, l.size() - 2)];
        else if (mv && q != std::string::npos) {
            std::vector<std::string> n(1);
            for (char ch : l.substr(q + 1)) { if (ch == ' ') n.emplace_back(); else n.back() += ch; }
            mv->push_back({atoi(l.c_str()), n});
        }
    }
    std::string tx = psp_cr_file(lang ? "Tournament/es.txt" : "Tournament/en.txt");
    if (tx.empty()) tx = psp_cr_file(lang ? "Tournament/en.txt" : "Tournament/es.txt");
    for (auto& l : tn_lines(tx)) if (!l.compare(0, 5, "line.")) {
        size_t q = l.find('='); int k = atoi(l.c_str() + 5);
        if (q == std::string::npos || k < 0 || k > 999) continue;
        if ((int)tn_d.line.size() <= k) tn_d.line.resize((size_t)k + 1);
        tn_d.line[(size_t)k] = l.substr(q + 1);
    }
    for (auto& l : tn_lines(psp_cr_file("Tournament/tables.txt"))) {
        size_t q = l.find('=');
        if (!l.compare(0, 4, "cpu=")) tn_ints(l.substr(4), tn_d.cpu, 15);
        else if (!l.compare(0, 6, "prize.") && q != std::string::npos && l[6] >= '0' && l[6] < '5') tn_ints(l.substr(q + 1), tn_d.prize[l[6] - '0'], 21);
    }
    tn_d.ok = !tn_d.movies.empty();
    printf("torneo: mod leido, %d peliculas, %d textos (%s)\n", (int)tn_d.movies.size(), (int)tn_d.line.size(), lang ? "es" : "en");
    return tn_d.ok;
}
static bool tn_open_movie(TnMovie& v, const std::string& name) {
    v = TnMovie();
    std::vector<uint8_t> d = tn_read(tn_file(name + ".fod"));
    auto it = tn_d.movies.find(name);
    if (it == tn_d.movies.end() || !v.m.load(d.data(), d.size())) { printf("torneo: la pelicula %s no se pudo leer (%u bytes)\n", name.c_str(), (unsigned)d.size()); return false; }
    v.t.resize(v.m.imgs.size());
    for (auto& s : it->second) if (s.first >= 0 && s.first < (int)v.t.size()) v.t[(size_t)s.first] = s.second;
    return true;
}
// BT3 keeps its transparent texels white: they take the colour of the drawing beside them (the filter mixed that white into the edges)
static void tn_edges(std::vector<uint32_t>& px, int w, int h) {
    std::vector<uint8_t> f(px.size());
    for (size_t i = 0; i < px.size(); i++) f[i] = px[i] >> 24 ? 1 : 0;
    for (uint8_t pass = 1; pass <= 2; pass++) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        size_t i = (size_t)y * w + x;
        if (f[i]) continue;
        uint32_t r = 0, g = 0, b = 0, n = 0;
        for (int v = std::max(0, y - 1); v <= std::min(h - 1, y + 1); v++) for (int u = std::max(0, x - 1); u <= std::min(w - 1, x + 1); u++) {
            size_t k = (size_t)v * w + u;
            if (!f[k] || f[k] > pass) continue;
            uint32_t p = px[k], a = pass == 1 ? p >> 24 : 1;
            r += (p & 255) * a; g += (p >> 8 & 255) * a; b += (p >> 16 & 255) * a; n += a;
        }
        if (n) { px[i] = r / n | g / n << 8 | b / n << 16; f[i] = pass + 1; }
    }
    for (size_t i = 0; i < px.size(); i++) if (!f[i]) px[i] = 0;
}
static const BhTex* tn_tex(const std::string& n) {
    return sm_get("p:trn/" + n, [n](std::vector<uint32_t>& px, int* w, int* h) { if (!sm_file(tn_file(n + ".png"), px, w, h)) return false; tn_edges(px, *w, *h); return true; });
}
static bool tn_ready(const TnMovie& v) { bool r = true; for (auto& s : v.t) for (auto& n : s) if (!tn_tex(n)) r = false; return r; }

// ---- drawing: x = sx * x + ox, y = sy * y + oy in 480x272 units
struct TnXf { float sx, ox, sy, oy; };
static const float TN_SX = 480.0f / 512.0f * 0.7555556f, TN_SY = 272.0f / 448.0f, TN_RX = 480.0f - 512.0f * TN_SX;   // BT3's 4:3 picture
static void tn_prim(const BhTex* t, const fod::Quad& q, const TnXf& f, uint32_t col, bool add) {
    float x[4], y[4], u0 = q.uv[0], u1 = q.uv[2], v0 = q.uv[1], v1 = q.uv[3];
    if (q.img < 0) { u0 = v0 = 1; u1 = v1 = 7; }
    for (int i = 0; i < 4; i++) { x[i] = q.p[i][0] * f.sx + f.ox; y[i] = q.p[i][1] * f.sy + f.oy; }
    if (std::max(std::max(x[0], x[1]), std::max(x[2], x[3])) <= 0 || std::min(std::min(x[0], x[1]), std::min(x[2], x[3])) >= 480) return;
    if (std::fabs(y[1] - y[0]) < 0.02f && std::fabs(x[2] - x[0]) < 0.02f) {
        if (x[1] < x[0]) { std::swap(x[0], x[1]); std::swap(u0, u1); }
        if (y[2] < y[0]) { std::swap(y[0], y[2]); std::swap(v0, v1); }
        bh_quad(t, u0, u1, v0, v1, x[0], x[1], y[0], y[2], col, add);
        return;
    }
    bh_quad(t, 0, 0, 0, 0, 0, 0, 0, 0, 0, add);   // binds the texture and the blend
    uint32_t v = bh_vbuf + bh_vpos;
    bh_vpos = (bh_vpos + 96) % (4 * 0x8000);
    static const int O[4] = {0, 1, 3, 2};
    for (int k = 0; k < 4; k++) {
        int i = O[k]; uint32_t b = v + 24 * k;
        float a[2] = {i & 1 ? u1 : u0, i & 2 ? v1 : v0}, p[3] = {x[i], y[i], 0};
        memcpy(psp_p(b), a, 8); psp_s32(b + 8, col); memcpy(psp_p(b + 12), p, 12);
    }
    bh_w(0x10, ((v >> 24) & 0xF) << 16); bh_w(0x01, v); bh_w(0x04, (5u << 16) | 4);
}
static void tn_quad(const TnMovie& v, const fod::Quad& q, const TnXf& f) {   // PS2 colours: 128 = the texture as it is, more adds light
    const BhTex* t = nullptr;
    if (q.img < 0) t = sm_white();
    else if (!v.t[(size_t)q.img].empty()) { auto& n = v.t[(size_t)q.img]; t = tn_tex(n[(size_t)std::min(std::max(q.sub, 0), (int)n.size() - 1)]); }
    if (!t) return;
    uint32_t c[3], over = 0, col = 0, a = (uint32_t)std::min(255, q.c[3] * 255 / 128);
    for (int i = 0; i < 3; i++) { c[i] = (uint32_t)std::min(255, q.c[i] * 255 / 128); col |= c[i] << (8 * i); over |= (uint32_t)std::min(255, std::max(0, q.c[i] - 128) * 2) << (8 * i); }
    tn_prim(t, q, f, col | a << 24, false);
    if (over) tn_prim(t, q, f, over | a << 24, true);
}
static std::vector<fod::Quad> tn_q;

// ---- the guide's window (BT3's movie, TTT's font)
static void tn_talk(int l) { tn_say = l; tn_sayt = 0; }
static int tn_saylen() { return tn_say >= 0 && tn_say < (int)tn_d.line.size() ? 90 + 3 * (int)tn_d.line[(size_t)tn_say].size() : 0; }
static void tn_msg_draw(const Ctx& c) {
    if (!tn_msg.on) return;
    TnXf f{480.0f / 512.0f, 0, TN_SY, 0};
    tn_q.clear(); tn_msg.m.draw(tn_q);
    bh_begin();
    float tx = -1, ty = 0;
    for (auto& q : tn_q) { if (q.img == -2) { tx = q.p[0][0] * f.sx; ty = q.p[0][1] * f.sy; } else tn_quad(tn_msg, q, f); }
    bh_end();
    uint32_t font = psp_l32(0x08A78EECu);
    if (tx < 0 || !font || tn_say < 0 || tn_say >= (int)tn_d.line.size()) return;
    mpm_call(c, 0x08832448u, font);
    static CrWrap wk;
    const std::vector<std::string>& ls = cr_wrap(c, font, tn_d.line[(size_t)tn_say], 344, 1.0f, wk);
    int n = std::min(3, (int)ls.size());
    for (int i = 0; i < n; i++) mpm_call(c, 0x08832530u, font, (uint32_t)(int)tx, (uint32_t)((int)ty + 15 * i), cr_u16(ls[(size_t)i], 10 + i), 0xFFFFFFFFu, 0xFFFFFFFFu);
    mpm_call(c, 0x08832500u, font);
}

// ---- tournament menu (BT3 mode 33)
static void tn_num(fod::Movie& m, const char* parent, const char* fmt, int first, int count, int value, float cell, int mode) {   // mode 0 blank zeros, 1 zeros, 2 dashes
    char n[48];
    bool on = false;
    int d[10] = {}, x = std::max(0, value);
    for (int i = 0; i < count && i < 10; i++, x /= 10) d[i] = x % 10;
    for (int i = count - 1; i >= 0; i--) {
        snprintf(n, sizeof n, fmt, i + first);
        int k = mode == 2 ? 10 : d[i];
        on = on || d[i] || mode || !i;
        m.show(n, on, parent);
        m.uv(n, (float)(k % 4) * cell, (float)(k / 4) * cell, cell, cell, parent);
    }
}
static void tn_menu_set() {
    fod::Movie& m = tn_menu.m;
    char n[48];
    int top = tn_cur[TL_TOP], t = tn_cur[TL_TOUR], k = tn_cur[TL_NUM] + 1;
    bool talk = tn_say >= 0 && tn_sayt < tn_saylen();
    m.tex("mc_guide_satan_mouth", talk && tn_sayt / 6 % 2 == 0 ? 0 : 1);
    m.show("mc_guide_satan_eye", tn_blink <= 12); m.tex("mc_guide_satan_eye", tn_blink > 4 && tn_blink <= 8 ? 1 : 0);
    tn_num(m, "mc_timer", "mc_timer_num%02d", 2, 2, tn_s.hour, 64, 1);
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_menu_text_zenny%d", i); tn_num(m, n, "menu_text_num%d", 0, 7, tn_d.prize[t][3 * i + tn_s.level], 32, top == 1 ? 2 : 0); }
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_menu_plate_%02d", i + 1); m.uv("mc_menu_text_off", 0, i * 32.0f, 512, 32, n); m.uv("mc_menu_text_on", 0, i * 32.0f, 512, 32, n); }
    m.uv("mc_icon_ship", (float)(tn_icon / 4 % 4) * 64, 0, 64, 64);
    for (int i = 0; i < 5; i++) {
        snprintf(n, sizeof n, "mc_taikai_plate_%02d", i + 1);
        m.color(n, top == 1 || tn_s.open == i ? 1.0f : 0.5f);
        m.uv("mc_taikai_text_off", 0, i * 32.0f + 64, 512, 32, n); m.uv("mc_taikai_text_on", 0, i * 32.0f + 64, 512, 32, n);
        m.uv("mc_taikai_icon_s", i * 64.0f, 0, 64, 64, n);
    }
    m.uv("mc_taikaititle_text", 0, (float)(t % 4) * 64, 512, 64, "mc_taikaititle_plate"); m.tex("mc_taikaititle_text", t / 4, "mc_taikaititle_plate");
    m.uv("mc_plate_icon_mark", (float)(t % 4) * 64, (float)(t / 4) * 64, 64, 64, "mc_taikaititle_plate");
    m.tex("mc_taikai_icon", t);
    for (int i = 0; i < 2; i++) { const char* a = i ? "mc_yajirusi_l" : "mc_yajirusi_r"; m.uv(a, i * 64.0f, 0, 64, 64, "mc_yajirusi_u_l"); m.show(a, top == 1, "mc_yajirusi_u_l"); }
    for (int i = 0; i < 3; i++) { snprintf(n, sizeof n, "mc_dragonball_off_%02d", i + 1); m.uv("mc_dragonball_off", i * 64.0f, 0, 64, 64, n); m.uv("mc_dragonball_on", i * 64.0f, 0, 64, 64, n); }
    m.uv("mc_suji_01", (float)(k % 4) * 64, (float)(k / 4) * 64, 64, 64);
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_plate_text_01_%d", i + 1); m.uv(n, 0, (i ^ 1) * 32.0f, 256, 32); }
    for (int i = 1; i < 3; i++) { snprintf(n, sizeof n, "mc_menu_text_01_%d", i); m.uv(n, 0, i * 32.0f, 256, 32); }
}
static void tn_clip(int kind, const char* label) {
    char n[48];
    if (kind == TL_INFO) snprintf(n, sizeof n, "mc_taikaititle_plate");
    else snprintf(n, sizeof n, kind == TL_TOP ? "mc_menu_plate_%02d" : kind == TL_TOUR ? "mc_taikai_plate_%02d" : "mc_dragonball_off_%02d", tn_cur[kind] + 1);
    tn_menu.m.clip_go(n, label);
}
// which tournament is held at the hour of the mode's clock; a new one sends its invitation and gets a random level
static void tn_check_open() {
    int h = tn_s.hour, o = h >= 7 && h <= 12 ? 0 : h >= 13 && h <= 18 ? 1 : h >= 19 ? 2 : h <= 4 ? 3 : 4;
    if (tn_s.open == o) return;
    tn_s.open = o; tn_s.level = rand() % 3; tn_invite = true;
}
static void tn_step_cur(int n, int d) { tn_clip(tn_lv, "fl_off_start"); tn_cur[tn_lv] = (tn_cur[tn_lv] + d + n) % n; tn_clip(tn_lv, "fl_on_start"); }
static void tn_input(const Ctx& c) {
    fod::Movie& m = tn_menu.m;
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    bool ok = pr & psp_l32(0x08A793D4u), back = pr & psp_l32(0x08A793D0u), real = tn_cur[TL_TOP] == 0;
    int v = rep & 8 ? -1 : rep & 4 ? 1 : 0, h = rep & 1 ? -1 : rep & 2 ? 1 : 0;
    if (!m.pad) return;
    auto snd = [&](int k) { mpm_sfx(c, 1, (uint32_t)k); };
    switch (tn_lv) {
        case TL_TOP:
            if (v) { tn_step_cur(2, v); tn_talk(tn_cur[TL_TOP] + 14); snd(3); }
            else if (ok) { m.go("fl_taikaisentaku_in"); tn_clip(TL_TOP, "fl_ok"); tn_clip(TL_TOUR, "fl_on_start"); if (real) tn_talk(17); tn_lv = TL_TOUR; snd(6); }
            else if (back) { m.go("fl_menu_cancel"); tn_phase = TP_OUT; snd(0); }
            break;
        case TL_TOUR:
            if (v) { tn_step_cur(5, v); snd(3); }
            else if (ok && (!real || tn_s.open == tn_cur[TL_TOUR])) {
                m.go("fl_taikai_setumei_in"); tn_clip(TL_TOUR, "fl_ok"); tn_clip(TL_INFO, "fl_on_start");
                tn_talk(18 + 2 * tn_cur[TL_TOUR]); tn_lv = TL_INFO; snd(6);
            } else if (ok) { tn_talk(28); snd(0); }
            else if (back) { m.go("fl_taikaisentaku_cancel"); tn_clip(TL_TOUR, "fl_off_start"); tn_clip(TL_TOP, "fl_on_start"); tn_talk(tn_cur[TL_TOP] + 14); tn_lv = TL_TOP; snd(0); }
            break;
        case TL_INFO:
            if (tn_sayt >= tn_saylen() && tn_say == 18 + 2 * tn_cur[TL_TOUR]) tn_talk(tn_say + 1);
            if (ok) { m.go("fl_nanidoi_in"); if (real) tn_cur[TL_LEVEL] = tn_s.level; tn_clip(TL_LEVEL, "fl_on_start"); tn_talk(real ? 30 : 29); tn_lv = TL_LEVEL; snd(6); }
            else if (back) { m.go("fl_taikai_setumei_cancel"); tn_clip(TL_INFO, "fl_off_start"); tn_talk(real ? 17 : 15); tn_lv = TL_TOUR; snd(0); }
            break;
        case TL_LEVEL:
            if (h && !real) { tn_step_cur(3, h); snd(3); }
            else if (ok) { m.go("fl_ninzu_in"); if (real) tn_cur[TL_NUM] = 0; tn_clip(TL_LEVEL, "fl_ok"); tn_talk(real ? 32 : 31); tn_lv = TL_NUM; snd(6); }
            else if (back) { m.go("fl_nanidoi_cancel"); tn_clip(TL_LEVEL, "fl_off_start"); tn_talk(18 + 2 * tn_cur[TL_TOUR]); tn_lv = TL_INFO; snd(0); }
            break;
        case TL_NUM:
            if (h && !real) { tn_cur[TL_NUM] = (tn_cur[TL_NUM] + h + 8) % 8; snd(3); }
            else if (ok) { tn_talk(33); tn_seq = 90; tn_chosen = true; snd(6); }
            else if (back) { m.go("fl_ninzu_cancel"); tn_talk(real ? 30 : 29); tn_lv = TL_LEVEL; snd(0); }
            break;
    }
}
static void tn_menu_in() { tn_talk(3); tn_menu.m.go("fl_menu_in"); tn_clip(TL_TOP, "fl_on_start"); tn_seq = 0; }
// the guide's speech before the menu: first visit (lines 0..2), then the invitation of a new tournament
static void tn_sequence(const Ctx& c) {
    bool ok = psp_l32(0x08B4E990u + 0x30) & psp_l32(0x08A793D4u), next = tn_sayt >= tn_saylen() || ok;
    if (ok && tn_seq != 20 && tn_seq != 22) mpm_sfx(c, 1, 6);
    switch (tn_seq) {
        case 1: case 2: if (next) { tn_talk(tn_seq); tn_seq++; } break;
        case 3: if (!next) break; tn_s.seen = 1; if (!tn_invite) { tn_menu_in(); break; } [[fallthrough]];
        case 10: tn_inv.on = true; tn_inv.m.go("fl_taikai_syotai_in"); tn_say = -1; tn_seq = 20; break;
        case 20: if (tn_inv.m.trig & 1) { tn_talk(4); tn_seq = 21; } break;
        case 21: if (next) { tn_inv.m.go("fl_taikai_syotai_out"); tn_seq = 22; } break;
        case 22: if (tn_inv.m.trig & 1) { tn_inv.on = false; tn_invite = false; tn_menu_in(); } break;
        case 90: if (next) { tn_phase = TP_OUT; tn_seq = 0; } break;
    }
}

// ---- screen
static uint32_t tn_vt() { return tn_mem; }
static void tn_loaded(const Ctx& c, uint32_t w) {
    uint32_t pak = psp_l32(tn_loader + 0x14), lang = mpm_lang(c);
    if (!psp_l32(0x08B48A08u)) { psp_s32(0x08B48A08u, 1); mpm_call(c, 0x088402C0u, 0x08B48200u); }
    static const int AGS[TH_N] = {67, 69, 71, 97}, LAST[TH_N] = {1, 3, 4, 2};
    for (int k = 0; k < TH_N; k++) {
        tn_hnd[k] = mpm_call(c, 0x088404D8u, 0x08B48200u, pak, (uint32_t)AGS[k], k == TH_ROOT ? 98 + lang : (uint32_t)AGS[k] + 1);
        uint32_t h = tn_hnd[k] ? mpm_alloc(c, 0x54) : 0;
        if (h) mpm_call(c, 0x089D1EE8u, h, tn_hnd[k], 0, (uint32_t)LAST[k]);
        tn_hld[k] = h;
        mpm_state(c, h, k == TH_ROOT ? 1 : 0);
    }
    uint32_t nt = tn_mem + 0x100, tt = tn_mem + 0x140;
    if (hud_has(pak, (uint32_t)TN_TITLE + 4)) {
        psp_s32(tt, (uint32_t)TN_TITLE); psp_s32(tt + 4, (uint32_t)TN_TITLE + 1 + lang); psp_s32(tt + 8, 0); psp_s32(tt + 12, 0);
        tn_hdr = mpm_alloc(c, 0x1FC);
        if (tn_hdr) { mpm_call(c, 0x08A2D7B4u, tn_hdr, pak, 74, 75, tt, 1); mpm_call(c, 0x089D0310u, w, tn_hdr, 0x80, 0); mpm_call(c, 0x08A2E0BCu, tn_hdr, 0, 0); }
    }
    psp_s32(nt, 6); psp_s32(nt + 4, 1); mpm_wf(nt + 8, 1.0f);
    psp_s32(nt + 12, 5); psp_s32(nt + 16, 0); mpm_wf(nt + 20, 1.0f);
    tn_nav = mpm_alloc(c, 0x25C);
    if (tn_nav) { mpm_call(c, 0x08A104B4u, tn_nav, pak, 73); mpm_call(c, 0x089D0310u, w, tn_nav, 0x80, 0); mpm_call(c, 0x08A10CFCu, tn_nav, mpm_slot(c, tn_hld[TH_ROOT], S_GUIDE), 2, nt); }
    tn_phase = TP_WAIT; tn_wait = 0;
    printf("torneo: pantalla cargada, fondo 0x%08X, cabecera 0x%08X%s, botones 0x%08X\n", tn_hnd[TH_BG], tn_hdr, tn_hdr ? "" : " (pak sin el titulo)", tn_nav);
}
static void tn_open(const Ctx& c) {
    cr_setup();
    mpm_setup_mem();
    if (!tn_mem) {
        tn_mem = psp_reserve(0x200);
        memcpy(psp_p(tn_vt()), psp_p(0x08A70E08u), 0xB0);
        psp_s32(tn_vt() + 0x14, MPM_NAT + 4 * TNN_LOAD);
        psp_s32(tn_vt() + 0x64, MPM_NAT + 4 * TNN_ANIM);
        psp_s32(tn_vt() + 0x6C, MPM_NAT + 4 * TNN_DRAW);
    }
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    sm_hold = false;
    tn_check_open();
    if (!tn_data(sm_lang()) || !tn_open_movie(tn_menu, "menu") || !tn_open_movie(tn_msg, "msg") || !tn_open_movie(tn_inv, "invite_" + std::to_string(tn_s.open))) { cr_ret_to(c, CR_ITEM + 1); return; }
    uint32_t w = mpm_alloc(c, 0x80);
    if (!w) { printf("torneo: sin memoria para la pantalla\n"); cr_ret_to(c, CR_ITEM + 1); return; }
    mpm_call(c, 0x089D1538u, w);
    psp_s32(w + 0x40, tn_vt());
    tn_w = w; tn_phase = TP_LOAD; tn_lv = TL_TOP; tn_seq = 0; tn_say = -1; tn_age = 0; tn_chosen = false; tn_hdr = tn_nav = 0;
    for (int k = 0; k < TH_N; k++) tn_hnd[k] = tn_hld[k] = 0;
    for (int& k : tn_cur) k = 0;
    tn_vb = psp_l32(0x08A78E14u);
    mpm_call(c, 0x089D0310u, mpm_root(), w, 0xFF, 0);
    printf("torneo: pantalla abierta (widget 0x%08X), hora %d, torneo abierto %d\n", w, tn_s.hour, tn_s.open);
}
static void tn_destroy(const Ctx& c) {
    uint32_t w = tn_w;
    cr_music(c, false);
    mpm_call(c, 0x089CFD08u, mpm_root(), w);
    for (uint32_t ch : {tn_hdr, tn_nav}) {
        if (!ch) continue;
        mpm_call(c, 0x089CFD08u, w, ch);
        uint32_t v = psp_l32(ch + 0x40) + 8;
        mpm_call(c, psp_l32(v + 4), ch + (uint32_t)(int32_t)(int16_t)psp_l16(v), 3);
    }
    for (int k = 0; k < TH_N; k++) {
        if (tn_hld[k]) mpm_call(c, 0x089D248Cu, tn_hld[k], 3);
        if (tn_hnd[k]) mpm_call(c, 0x08840640u, 0x08B48200u, tn_hnd[k]);
        tn_hld[k] = tn_hnd[k] = 0;
    }
    if (tn_loader) mpm_call(c, 0x089D27D0u, tn_loader, 3);
    psp_s32(w + 0x60, 0);
    mpm_call(c, 0x089D1590u, w, 3);
    tn_w = tn_loader = tn_hdr = tn_nav = 0;
    sm_release("torneo cerrado");
    tn_menu = tn_msg = tn_inv = TnMovie();
    if (tn_chosen) printf("torneo: elegido %s, torneo %d, nivel %d, %d participantes\n", tn_cur[0] ? "libre" : "abierto", tn_cur[TL_TOUR], tn_cur[TL_LEVEL], tn_cur[TL_NUM] + 1);
    printf("torneo: pantalla cerrada\n");
    cr_ret_to(c, CR_ITEM + 1);
}
static void tn_bg_tick(const Ctx& c) {   // as the multiplayer menu: layers and fire chain their states
    int bs = mpm_cur_state(tn_hld[TH_BG]), ls = mpm_cur_state(tn_hld[TH_LAYERS]), fs = mpm_cur_state(tn_hld[TH_FIRE]);
    if (bs == 0 && mpm_ended(c, tn_hld[TH_BG])) mpm_state(c, tn_hld[TH_BG], 1);
    if (ls >= 0 && mpm_ended(c, tn_hld[TH_LAYERS])) mpm_state(c, tn_hld[TH_LAYERS], ls == 1 ? 2 : 1);
    if (fs >= 0 && mpm_ended(c, tn_hld[TH_FIRE])) mpm_state(c, tn_hld[TH_FIRE], (fs + 1) % 4);
    for (int k = 0; k < TH_N; k++) mpm_advance(c, tn_hld[k]);
}
// once per frame, from the pad read
static void tn_frame(const Ctx& c) {
    if (tn_back > 0 && !tn_w && --tn_back == 0) psp_gpu_fade(0, 300);
    if (tn_want && !tn_w) { tn_want = false; if (tn_on()) tn_open(c); }
    if (!tn_w) return;
    uint32_t vb = psp_l32(0x08A78E14u), dv = vb - tn_vb;
    tn_vb = vb;
    if (tn_phase <= TP_WAIT || tn_phase == TP_DONE) psp_gpu_fade(1, 1);
    if (tn_phase == TP_LOAD) return;
    if (tn_phase == TP_DONE) { tn_destroy(c); return; }
    int n = (int)std::min(dv, 6u);
    tn_seen = vb;
    tn_bg_tick(c);
    if (tn_phase == TP_WAIT) {
        bool rdy = tn_ready(tn_menu); rdy = tn_ready(tn_msg) && rdy; rdy = tn_ready(tn_inv) && rdy;
        if ((!rdy || ++tn_age < 16) && ++tn_wait < 200) return;   // the bar's own start blackens the screen once: it stays unseen
        if (!rdy) printf("torneo: faltan texturas despues de %d fotogramas\n", tn_wait);
        tn_msg.on = tn_menu.on = true;
        tn_msg.m.go("fl_l_in"); tn_phase = TP_IN;
        psp_gpu_fade(0, 300);
        printf("torneo: texturas listas en %d fotogramas\n", tn_wait);
        return;
    }
    cr_music(c, true, 0x112A);
    if (tn_phase == TP_OUT) { psp_gpu_fade(1, 300); if (psp_gpu_fade_now() >= 1 || ++tn_wait > 400) { tn_phase = TP_DONE; return; } }
    tn_icon += n; tn_sayt += n; tn_blink = tn_blink > n ? tn_blink - n : 90 + rand() % 150;
    if (tn_phase == TP_IN && tn_menu.m.pad) {
        tn_phase = TP_MENU;
        if (!tn_s.seen) { tn_talk(0); tn_seq = 1; } else if (tn_invite) tn_seq = 10; else tn_menu_in();
    } else if (tn_phase == TP_MENU) { if (tn_seq) tn_sequence(c); else tn_input(c); }
    for (TnMovie* v : {&tn_menu, &tn_msg, &tn_inv}) if (v->on) { uint32_t tr = 0; for (int i = 0; i < n; i++) { v->m.advance(); tr |= v->m.trig; } v->m.trig = tr; }
    tn_msg.m.mark("mc_message_text");
    tn_menu_set();
}
static void tn_draw(const Ctx& c) {
    if (tn_phase == TP_LOAD) return;
    for (int k : {TH_BG, TH_LAYERS, TH_FIRE}) mpm_draw_holder(c, tn_hld[k]);
    sm_frame++;
    if (tn_phase == TP_WAIT || tn_phase == TP_DONE) return;
    TnXf l{TN_SX, 0, TN_SY, 0}, r{TN_SX, TN_RX, TN_SY, 0}, m{TN_SX, TN_RX / 2, TN_SY, 0}, full{480.0f / 512.0f, 0, TN_SY, 0};
    bh_begin();
    tn_q.clear(); tn_menu.m.draw(tn_q);
    for (auto& q : tn_q) tn_quad(tn_menu, q, q.top >= 0 && !tn_menu.m.clips[(size_t)q.top].name.compare(0, 8, "mc_guide") ? l : r);
    if (tn_inv.on) { tn_q.clear(); tn_inv.m.draw(tn_q); for (auto& q : tn_q) tn_quad(tn_inv, q, q.img == 0 || q.img == 1 || q.img == 5 ? full : m); }   // rays and band over the whole width
    bh_end();
    tn_msg_draw(c);
}
static void tn_native(Ctx& c, int k) {
    switch (k) {
        case TNN_LOAD:
            tn_loader = mpm_alloc(c, 0x28);
            if (!tn_loader) { tn_phase = TP_DONE; break; }
            mpm_call(c, 0x089D26A0u, tn_loader);
            mpm_call(c, 0x089D2828u, tn_loader, 56);
            mpm_call(c, 0x089D28A0u, tn_loader, MPM_NAT + 4 * TNN_PAK, c.r[4]);
            psp_s32(c.r[4] + 0x60, tn_loader);
            break;
        case TNN_PAK: tn_loaded(c, c.r[4]); break;
        case TNN_DRAW: tn_draw(c); break;
    }
}
