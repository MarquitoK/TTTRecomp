// item 71: planet destruction. A technique whose definition carries BT3's flag 0x200000 (kept in TTT's parameter files) hits a
// fighter below half life -> the game's own mid-battle stage change (0x088540C4) to the destroyed version of the map.
// Destination and transition of every map: stages.txt, else those of its type (disc/stages_def.h). Active through a mod: the planet's
// transition pack (BT3 files 0x1C0 / 0x1BF) at Packfile/Planet/earth.pak / namek.pak of an enabled mod (Map Destruction).
#include <mutex>
#include <map>
#include <memory>
#include <thread>
#include <chrono>
std::atomic<int> psp_dbg_planet{0};
static bool pl_net();   // lockstep battle (wrappers60.inc): the change loads files at its own pace, never online
static uint32_t pl_task[64];
static int32_t pl_life[4];   // life at the previous tick: the hit's damage is already applied in the tick that sees it
static int pl_logs = 0;

std::string psp_cr_file(const std::string& rel);
void psp_burst_load(const std::string& path);   // gpu/burst.h: the explosion drawn during the transition
static std::string pl_pak(bool namek) { return psp_cr_file(namek ? "Packfile/Planet/namek.pak" : "Packfile/Planet/earth.pak"); }
static std::mutex pl_mx;
static std::map<std::string, std::shared_ptr<const std::vector<uint8_t>>> pl_files;   // planet packs read once (ahead of the change when possible)
static std::shared_ptr<const std::vector<uint8_t>> pl_bytes(const std::string& fn) {
    { std::lock_guard<std::mutex> lk(pl_mx); auto it = pl_files.find(fn); if (it != pl_files.end()) return it->second; }
    FILE* fp = fn.empty() ? nullptr : fopen(fn.c_str(), "rb");
    if (!fp) return nullptr;
    auto d = std::make_shared<std::vector<uint8_t>>();
    uint8_t buf[65536]; size_t k;
    while ((k = fread(buf, 1, sizeof(buf), fp)) > 0) d->insert(d->end(), buf, buf + k);
    fclose(fp);
    std::lock_guard<std::mutex> lk(pl_mx);
    return pl_files.emplace(fn, d).first->second;
}

static bool pl_tour(int i) { auto& t = st_get().tour; return i >= 0 && (size_t)i < t.size() && t[(size_t)i]; }   // ring rules: this map is never left, destroyed nor fallen to
static const stages::Plan* pl_plan(int cur) {
    auto& d = stages::defs();
    if (cur >= 0 && cur < stages::OLD) return &d.oplan[cur];
    size_t j = (size_t)(cur - stages::OLD);
    return cur >= stages::OLD && j < d.maps.size() ? &d.maps[j].plan : nullptr;
}
// w 0: planet destroyed, 1: leaving it or falling to it. Map index (-1 none) and index in stages::ANIMS; a random type is drawn on each call
static int pl_goal(int cur, int w, int* anim) {
    auto& d = stages::defs();
    const stages::Plan* P = pl_plan(cur);
    *anim = 0;
    if (!P || pl_tour(cur)) return -1;
    bool old = cur < stages::OLD;
    int ty = stages::type_of(cur);
    std::string def = stages::def_to(ty, old, old || d.maps[(size_t)(cur - stages::OLD)].breaks, w, stages::pool_of(d)), to = P->to[w].empty() ? def : P->to[w];
    int a = stages::anim_id(P->anim[w]);
    *anim = a >= 0 ? a : stages::def_anim(ty, w);
    if (to == "none") return -1;
    if (to.compare(0, 7, "random_") == 0) {
        int want = stages::type_id(to.substr(7));
        std::vector<int> v;
        for (int i = 0; i < stages::OLD + (int)d.maps.size(); i++) if (i != cur && stages::type_of(i) == want && !st_closed(i) && !pl_tour(i)) v.push_back(i);
        static uint32_t seed = (uint32_t)std::chrono::steady_clock::now().time_since_epoch().count() | 1u;
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return v.empty() ? -1 : v[seed % v.size()];
    }
    int t = stages::index_of(to);
    if (t < 0 && to != def && def != "none") t = stages::index_of(def);   // the chosen map is not installed
    return t == cur || pl_tour(t) ? -1 : t;
}

static uint32_t pl_guest(const Ctx& c, uint32_t fn, uint32_t a0, uint32_t a1 = 0) {
    Ctx c2 = c;
    c2.r[4] = a0; c2.r[5] = a1; c2.r[31] = 0;
    psp_call(c2, fn);
    return c2.r[2];
}

// transition pack of the game's fade change ([0x08B41A24], entries 1-3 with big endian offsets): the BT3 pack's camera (CMAn) as
// entry 1, a dummy entry 2 (TTT never reads the model) and an empty 6-texture ATEX as entry 3 (only relocated, never drawn)
static uint32_t pl_pack(const Ctx& c, bool namek) {
    std::string fn = pl_pak(namek);
    const char* nm = fn.c_str();
    auto dp = pl_bytes(fn);
    if (!dp) { printf("planeta: sin paquete de transicion de %s en los mods, cambio directo\n", namek ? "Namek" : "la Tierra"); return 0; }
    const std::vector<uint8_t>& d = *dp;
    auto rd = [&](size_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    uint32_t o1 = rd(4), o2 = rd(8);
    if (rd(0) != 3 || o1 >= o2 || o2 > d.size() || memcmp(&d[o1], "CMAn", 4)) { printf("planeta: %s no es un paquete de transicion de BT3\n", nm); return 0; }
    uint32_t cl = (o2 - o1 + 15) & ~15u, e1 = 0x40, e2 = e1 + cl, e3 = e2 + 0x10, tot = e3 + 0x20 + 6 * 0x60;
    uint32_t p = pl_guest(c, 0x089BFD60u, tot, 0x40);
    if (!guest_ptr(p)) { printf("planeta: sin memoria para la transicion (%u bytes)\n", tot); return 0; }
    uint8_t* g = (uint8_t*)psp_p(p);
    memset(g, 0, tot);
    auto be = [&](uint32_t o, uint32_t v) { g[o] = (uint8_t)(v >> 24); g[o + 1] = (uint8_t)(v >> 16); g[o + 2] = (uint8_t)(v >> 8); g[o + 3] = (uint8_t)v; };
    g[0] = 3; be(4, e1); be(8, e2); be(12, e3);
    memcpy(g + e1, &d[o1], o2 - o1);
    g[e3] = 6; g[e3 + 4] = 8;
    return p;
}

static bool pl_an_namek(int anim);
static void pl_look(int anim);
static void pl_change(const Ctx& c, int tgt, int anim) {
    bool nmk = pl_an_namek(anim);
    pl_look(anim);
    auto ms = [](std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); };
    auto t0 = std::chrono::steady_clock::now();
    uint32_t pk = psp_l32(0x08B41A24u) ? 0 : pl_pack(c, nmk);
    if (pk) {
        double a = ms(t0); auto t1 = std::chrono::steady_clock::now();
        psp_s32(0x08B41A24u, pk);
        uint32_t ok = pl_guest(c, 0x088541CCu, (uint32_t)tgt);
        double b = ms(t1); auto t2 = std::chrono::steady_clock::now();
        if (ok) psp_burst_load(pl_pak(nmk));
        printf("planeta: cambio con transicion al mapa %d (%s), paquete 0x%08X, %s | ms: paquete %.1f, juego %.1f, explosion %.1f\n", tgt, nmk ? "Namek" : "Tierra", pk, ok ? "aceptado" : "rechazado", a, b, ms(t2));
        fflush(stdout);
        if (ok) return;
        pl_guest(c, 0x089BFDB0u, pk);
        psp_s32(0x08B41A24u, 0);
    }
    pl_guest(c, 0x088540C4u, (uint32_t)tgt);
}

// ---- E5: leaving the planet. A launched rival below half life that reaches the map's top while his attacker is in sparking: both fly
// (and then the partners of the attacker and of the launched one) out of the map (flag 0x3A = no stage limits, action 0x10 = flight), then the same transition as the destruction with the leaving picture.
// From a space map the same thing downwards, at its lowest point, to a map of the planet below
void psp_burst_planet(const std::string& png);   // gpu/burst.h: texture that replaces the planet's
extern std::atomic<int> psp_burst_leave;         // 0 explosion, 1 Earth, 2 Namek, 3 destroyed Namek, 4..6 falling to them
extern float psp_burst_col[4][3];
extern std::atomic<int> psp_burst_n;
static bool pl_an_namek(int anim) { return anim == 1 || anim == 3 || anim == 4 || anim >= 6; }
static void pl_look(int anim) {
    psp_burst_leave = anim >= 2 ? anim - 1 : 0;
    if (anim == 4 || anim == 7) psp_burst_planet(psp_cr_file("Packfile/Planet/namek_destroyed.png"));
}

// f: 0 launched, 1 his attacker, then the attacker's partner and the launched one's, when they are fighting
struct PlFly { int st = 0, tgt = -1, anim = 0, n = 2, tries[4] = {}; bool run[4] = {}; uint32_t f[4] = {}, tab = 0; float t = 0, end = 2.0f, p[4][3], side[4] = {}, yaw = 0, base[3], sh = 13.5f, dir = 1.0f, k = 1.0f; std::chrono::steady_clock::time_point last; };
static PlFly lv;
static uint32_t lv_node[8];   // aura node of each slot (0x088B540C)
static int lv_logs = 0;
static std::chrono::steady_clock::time_point lv_free;   // no other change of planet until then (3 s after an arrival)
static float pl_top(int k = 1) {   // stage limits of the loaded map: 0 radius, 1 top, 2 floor
    uint32_t m = psp_l32(0x08A7E678u), l = guest_ptr(m) ? psp_l32(m + 0x54) : 0;
    return guest_ptr(l) ? lf(l + 4u * k) : 0.0f;
}
static float lv_rise(float t) { t = std::max(0.0f, t); return 110.0f * t + 45.0f * (1.0f - std::exp(-6.0f * t)) + 60.0f * t * t; }
static float lv_sm(float x) { x = std::min(1.0f, std::max(0.0f, x)); return x * x * (3.0f - 2.0f * x); }
static void lv_flag(uint32_t f, uint8_t on) { psp_s8(f + 0xDC8u + 0x3A, on); psp_s8(f + 0xF6Au + 0x3A, on); }
static void lv_end() { if (lv.st) { for (int i = 0; i < lv.n; i++) { lv_flag(lv.f[i], 0); if (i) ef(lv.f[i] + 0x50, 0.0f); } lv.st = 0; } }
// visible colour of a fighter's own aura: node +0x410 (EBOOT_TTT 115.1), pure hue with 30 % of white as the port's sparking flames
static void lv_color(uint32_t f, int k) {
    uint32_t s = psp_l32(f + 0x2C), nd = s < 8 ? lv_node[s] : 0;
    if (!guest_ptr(nd)) return;
    float q[3], m = 0;
    for (int i = 0; i < 3; i++) { q[i] = lf(nd + 0x410 + 4u * i); if (!(q[i] >= 0.0f && q[i] <= 4.0f)) return; m = std::max(m, q[i]); }
    if (m > 0.02f) for (int i = 0; i < 3; i++) psp_burst_col[k][i] = 0.30f + 0.70f * q[i] / m;
}
static void lv_start(uint32_t v, uint32_t a, int tgt, int anim) {
    uint32_t t = psp_l32(0x08A7DBC8u), n = psp_l32(t), b = psp_l32(t + 4);
    lv = PlFly(); lv.st = 1; lv.f[0] = v; lv.f[1] = a; lv.tgt = tgt; lv.anim = anim; lv.tab = b;
    for (int w = 0; w < 2; w++) for (uint32_t k = 0; k < n && k < 4 && lv.n < 4; k++) {   // partners: the attacker's first
        uint32_t f = b + 0x1A90u * k;
        if (f == v || f == a || !psp_l32(f + 0xC) || (int32_t)psp_l32(f + 0x1A34) <= 0 || (psp_l32(f + 4) & 1u) != (psp_l32((w ? v : a) + 4) & 1u)) continue;
        lv.side[lv.n] = w ? -1.0f : 1.0f; lv.f[lv.n++] = f;
    }
    lv.end = 2.0f + 0.25f * (lv.n - 2);
    lv.dir = stages::type_of((int)psp_l32(0x08B48A4Cu)) >= stages::T_SP_EARTH ? -1.0f : 1.0f;
    if (lv.dir < 0) lv.k = std::min(1.0f, 470.0f / lv_rise(lv.end));   // the planet of the space maps starts some 500 units under their floor
    psp_burst_n = lv.n;
    for (auto& q : psp_burst_col) { q[0] = 0.6f; q[1] = 0.75f; q[2] = 1.0f; }
    for (int i = 0; i < lv.n; i++) { lv_color(lv.f[i], i); for (int k = 0; k < 3; k++) lv.p[i][k] = lf(lv.f[i] + 0x40 + 4u * k); }
    lv.last = std::chrono::steady_clock::now();
    const float* V = lv.p[0];
    float dx = lv.p[1][0] - V[0], dz = lv.p[1][2] - V[2], l = std::sqrt(dx * dx + dz * dz);
    if (l < 0.5f) { dx = std::sin(lf(v + 0x54)); dz = std::cos(lf(v + 0x54)); l = 1.0f; }
    dx /= l; dz /= l;
    lv.yaw = std::atan2(dx, dz);   // the launched one faces his attacker
    uint32_t en = entity_of(v); float h = en ? lf(en + 0x1034) : 0.0f; if (h > 5.0f) lv.sh = std::min(h, 40.0f);
    float D = 3.6f * lv.sh * (1.0f + 0.36f * (lv.n - 2)), best = 1e30f, r = pl_top(0);
    for (int s = -1; s <= 1; s += 2) {   // to one side of both, the one nearer the middle of the map
        float x = V[0] + (dx * 0.45f + dz * s * 0.89f) * D, z = V[2] + (dz * 0.45f - dx * s * 0.89f) * D, q = std::sqrt(x * x + z * z);
        if (q < best) { best = q; lv.base[0] = x; lv.base[2] = z; }
    }
    if (r > 1.0f && best > 0.97f * r) { lv.base[0] *= 0.97f * r / best; lv.base[2] *= 0.97f * r / best; }
    lv.base[1] = lv.dir > 0 ? std::min(V[1] + 0.35f * lv.sh, -0.35f * lv.sh) : V[1] - 1.10f * lv.sh;
    pl_look(anim);
    std::string fn = pl_pak(pl_an_namek(anim));
    std::thread([fn] { pl_bytes(fn); psp_burst_load(fn); }).detach();
}
static void lv_place(const Ctx& c) {   // the fight goes on in the air of the new map, face to face, each partner beside his own
    const float *V = lv.p[0], *A = lv.p[1];
    float y = 0.3f * pl_top(), r = 0.5f * pl_top(0), x = V[0], z = V[2], h = std::sqrt(x * x + z * z);
    if (r > 1.0f && h > r) { x *= r / h; z *= r / h; }
    float dx = A[0] - V[0], dz = A[2] - V[2], d = std::sqrt(dx * dx + dz * dz);
    if (d < 0.5f) { dx = 0; dz = d = 1; }
    dx /= d; dz /= d;
    lv_free = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    {   // the reaction of the hit ends here: left running, its next step (0xE7) drops him to the floor of the new map
        uint32_t f = lv.f[0], act = psp_l32(f + 0x984), h = act < 0x14E ? psp_l32(0x08A7DC98u + 4u * act) : 0;
        if (guest_ptr(h)) pl_guest(c, h, f, 3);
        psp_s32(f + 0x98C, act); psp_s32(f + 0x984, 0xC);
    }
    for (int i = 0; i < lv.n; i++) {
        uint32_t f = lv.f[i]; float s = i == 1 || lv.side[i] > 0 ? 1.0f : -1.0f, o = i > 1 ? 26.0f : 0.0f;
        ef(f + 0x40, x + dx * 22.0f * s + dz * o); ef(f + 0x44, y); ef(f + 0x48, z + dz * 22.0f * s - dx * o);
        float yw = std::atan2(-dx * s, -dz * s);
        ef(f + 0x50, 0.0f); ef(f + 0x54, yw); ef(f + 0xD0, 0.0f); ef(f + 0xD4, yw);
        for (uint32_t q = 0; q < 12; q += 4) ef(f + 0xC0 + q, 0.0f);
        psp_s32(f + 0x988, 0xC);
    }
    printf("espacio: en el mapa %d, altura %.1f\n", (int)psp_l32(0x08B48A4Cu), y); fflush(stdout);
}
// place of fighter i at time T: the launched one leaves at full speed and keeps speeding up; the others wait their turn, turn after him in a
// curve and close in, one behind another
static float lv_wait(int i) { return i ? 0.22f + 0.18f * (i - 1) : 0.0f; }
static void lv_pos(int i, float T, float* o) {
    const float* P = lv.p[i];
    float V[3] = {lv.p[0][0], lv.p[0][1] - lv_rise(T) * lv.k * lv.dir, lv.p[0][2]};
    if (!i) { for (int k = 0; k < 3; k++) o[k] = V[k]; return; }
    float ta = std::max(0.0f, T - lv_wait(i)), ey = lv_sm(ta / 0.95f), ex = lv_sm(ta / 0.80f);
    float sx = std::cos(lv.yaw), sz = -std::sin(lv.yaw), off = lv.side[i] * 1.1f * lv.sh * ex + std::sin(ta * 5.0f + i - 1.0f) * 0.28f * lv.sh * std::min(1.0f, ta * 2.0f);
    o[0] = P[0] + (V[0] - P[0]) * ex + sx * off;
    o[1] = P[1] + (V[1] + (2.1f + 1.7f * (i - 1)) * lv.sh * lv.dir - P[1]) * ey;
    o[2] = P[2] + (V[2] - P[2]) * ex + sz * off;
}
// view of the flight for every camera. Leaving: beside them, rising a bit lower, until it falls behind and they get away into the sky.
// Falling: it swings over them and looks down, so the whole way they go away towards the planet below
static bool lv_cam(uint32_t pe, uint32_t pa) {
    if (!lv.st || lv.tab != psp_l32(psp_l32(0x08A7DBC8u) + 4)) return false;
    float V[3], L[3], T = std::min(lv.t, lv.end + 0.2f), ta = std::max(0.0f, T - lv_wait(1));
    lv_pos(0, T, V); lv_pos(lv.n - 1, T, L);
    float z = std::max(0.0f, T - (lv.end - 0.65f)), e[3] = {lv.base[0], 0, lv.base[2]}, chain = 1.7f * (lv.n - 2);
    if (lv.dir > 0) e[1] = lv.base[1] - (lv.p[0][1] - V[1]) + lv.sh * (2.2f * lv_sm(T / 0.9f) + 34.0f * z * z);
    else {
        float w = lv_sm(T / 0.75f), q = 1.0f - 0.45f * w;
        for (int i = 0; i < 3; i += 2) e[i] = lv.p[0][i] + (lv.base[i] - lv.p[0][i]) * q;
        e[1] = V[1] - lv.sh * (1.10f + (3.6f + chain) * w + 22.0f * z * z);
    }
    float m = (0.45f + 0.025f * (lv.n - 2)) * lv_sm((ta - 0.40f - 0.18f * (lv.n - 2)) / 0.60f), k = 0.55f * std::exp(-7.0f * T) + (ta > 0 ? 0.40f * std::exp(-5.0f * ta) : 0.0f);
    float t[3] = {V[0] + (L[0] - V[0]) * m, V[1] - 0.45f * lv.sh + (L[1] - V[1]) * m, V[2] + (L[2] - V[2]) * m};
    float dx = t[0] - e[0], dy = t[1] - e[1], dz = t[2] - e[2], l = std::sqrt(dx * dx + dz * dz);
    if (l < 1.0f) return false;
    for (int i = 0; i < 3; i++) ef(pe + 4u * i, e[i] + k * std::sin(T * 61.0f + i * 2.1f));
    ef(pa, std::atan2(-dy, l)); ef(pa + 4, std::atan2(dx, dz)); ef(pa + 8, 0.05f * std::sin(T * 2.0f));
    return true;
}
// action update 0x0894DA3C of the fighters of the sequence: only the running half of their action (no input, no reactions)
static bool lv_update(Ctx& c, void (*orig)(Ctx&)) {
    if (!lv.st) return false;
    uint32_t cb = c.r[4], t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(t) || psp_l32(t + 4) != lv.tab || pl_net() || !psp_l32(lv.f[0] + 0xC) || !psp_l32(lv.f[1] + 0xC)) { lv.st = 0; return false; }
    int me = -1;
    for (int i = 0; i < lv.n; i++) if (lv.f[i] == cb) me = i;
    if (me < 0) return false;
    auto now = std::chrono::steady_clock::now();
    double gap = std::chrono::duration<double>(now - lv.last).count();
    lv.last = now;
    if (lv.st == 2 && (gap > 1.0 || lv.t > 8.0f)) { lv_end(); if (gap > 1.0) lv_place(c); return false; }
    if (lv.st == 1 && (int32_t)psp_l32(lv.f[0] + 0x1A34) <= 0) { lv_end(); return false; }
    if (me == 1) lv.t += battle60() ? 1.0f / 60.0f : 1.0f / 30.0f;
    uint32_t act = psp_l32(cb + 0x984);
    if (!me) {   // the fall of the hit goes on (reactions 0xE2..0xE7: 0xBD and 0xC0 with their loops, 0xC3..0xC7); without one, that of 0xE2
        uint32_t an = psp_l32(cb + 0x9B0);
        if (an < 0xBD || an > 0xC7) { Ctx c2 = c; c2.r[4] = cb; c2.r[5] = 0xBE; c2.f[12].f = 0.12f; c2.r[31] = 0; psp_call(c2, 0x089155B0u); }
        else if (an == 0xBD || an == 0xC0) { Ctx c2 = c; c2.r[4] = cb; c2.r[5] = an + 1; c2.r[6] = 0; c2.f[12].f = 0.1f; c2.r[31] = 0; psp_call(c2, 0x08915FC0u); }
        else pl_guest(c, 0x08916004u, cb, 0);
    } else if (!lv.run[me]) {
        psp_s32(cb + 0x988, 0x10);
        orig(c);
        if (psp_l32(cb + 0x984) == 0x10u || ++lv.tries[me] > 12) lv.run[me] = true;
    } else {
        uint32_t h = act < 0x14E ? psp_l32(0x08A7DC98u + 4u * act) : 0;
        if (guest_ptr(h)) pl_guest(c, h, cb, 1);
    }
    lv_flag(cb, 1);
    lv_color(cb, me);
    float T = lv.t, P[3];
    lv_pos(me, T, P);
    for (int i = 0; i < 3; i++) ef(cb + 0x40 + 4u * i, P[i]);
    if (!me) {
        ef(cb + 0x50, -1.15f * lv.dir * lv_sm(T / 0.22f)); ef(cb + 0x54, lv.yaw); ef(cb + 0xD0, 0.0f); ef(cb + 0xD4, lv.yaw);
        return true;
    }
    float P2[3]; lv_pos(me, T + 0.05f, P2);
    float dx = P2[0] - P[0], dy = P2[1] - P[1], dz = P2[2] - P[2], l = std::sqrt(dx * dx + dz * dz), tx = lv.p[0][0] - lv.p[me][0], tz = lv.p[0][2] - lv.p[me][2];
    float yw = tx * tx + tz * tz > 0.25f ? std::atan2(tx, tz) : lv.yaw + 3.14159265f;
    yw = std::atan2(std::sin(yw), std::cos(yw));
    ef(cb + 0x50, std::min(1.40f, std::max(-1.40f, std::atan2(-dy, l + 0.01f))) * std::min(1.0f, std::max(0.0f, T - lv_wait(me)) * 4.0f)); ef(cb + 0x54, yw); ef(cb + 0xD4, yw);
    float sp = std::sqrt(l * l + dy * dy);
    psp_s8(cb + 0x160A, 0);
    if (sp > 0.5f && T > lv_wait(me)) {   // flight aura: the game (0x0892B550) asks for a real speed, here the place is given, so it is called by hand
        ef(cb + 0xC0, dx / sp); ef(cb + 0xC4, dy / sp); ef(cb + 0xC8, dz / sp);
        pl_guest(c, 0x088B07A8u, psp_l32(cb + 0x2C));
    }
    if (me == 1 && lv.st == 1 && T >= lv.end) {
        printf("espacio: %s del mapa %d hacia %d (%s), %d luchadores, rival en y %.1f con animacion 0x%X\n", lv.dir > 0 ? "sale" : "cae", (int)psp_l32(0x08B48A4Cu), lv.tgt, stages::ANIMS[lv.anim], lv.n, lf(lv.f[0] + 0x44), psp_l32(lv.f[0] + 0x9B0)); fflush(stdout);
        lv.st = 2;
        pl_change(c, lv.tgt, lv.anim);
    }
    return true;
}
// a rival next to the limit takes a blow that sends him against it: its direction (+0xC0) tells, also when he was already touching it.
// 0xE7 (falling by himself) and the recoveries are not blows
static void lv_check(uint32_t n, uint32_t b) {
    static float py[4], pv[4]; static uint32_t pa[4]; static bool in[4];
    float top = pl_top();
    if (lv.st || pl_net() || top > -20.0f) return;
    int cur = (int)psp_l32(0x08B48A4Cu);
    bool down = stages::type_of(cur) >= stages::T_SP_EARTH;
    float lim = down ? pl_top(2) : top;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t f = b + 0x1A90u * k, e = psp_l32(f + 0xC) ? entity_of(f) : 0, a = psp_l32(f + 0x984);
        if (!e) { in[k] = false; continue; }
        float y = lf(f + 0x44), v = down ? y - py[k] : py[k] - y, h = lf(e + 0x1034), dir = down ? lf(f + 0xC4) : -lf(f + 0xC4);
        bool hit = a >= 0xD9u && a <= 0xF3u && a != 0xE6u && a != 0xE7u, near_ = down ? y > lim - 1.5f * h - 10.0f : y < lim + 1.5f * h + 10.0f;
        bool at = hit && near_ && dir > 0.3f, look = hit && near_ && a != pa[k], first = at && (!in[k] || a != pa[k]);
        float v0 = pv[k];
        py[k] = y; pv[k] = v; in[k] = at; pa[k] = a;
        if ((!first && !look) || std::chrono::steady_clock::now() < lv_free) continue;
        int32_t life = (int32_t)psp_l32(f + 0x1A34), mx = (int32_t)psp_l32(f + 0x1A38);
        uint32_t who = 0;
        for (int w = 0; w < 2; w++) for (uint32_t j = 0; j < n && !who; j++) {   // his attacker: in sparking, locked on him or hitting beside him
            uint32_t o = b + 0x1A90u * j, oa = psp_l32(o + 0x984);
            if (!psp_l32(o + 0xC) || (psp_l32(o + 4) & 1u) == (psp_l32(f + 4) & 1u) || !(psp_l8(o + 0xDDB) | psp_l8(o + 0xF7D))) continue;
            float d = 0; for (uint32_t q = 0; q < 12; q += 4) d += (lf(o + 0x40 + q) - lf(f + 0x40 + q)) * (lf(o + 0x40 + q) - lf(f + 0x40 + q));
            bool blow = oa >= 0x49u && oa <= 0xBBu && d < 6400.0f;
            if (w ? psp_l32(o + 0x14) == k : blow) who = o;
        }
        int anim = 2, tgt = pl_goal(cur, 1, &anim);
        bool pak = tgt >= 0 && !pl_pak(pl_an_namek(anim)).empty(), go = at && who && life > 0 && (int64_t)life * 2 <= mx && pak;
        if (go || lv_logs < 80) { lv_logs++; printf("espacio: luchador %u golpeado junto al %s %.1f (y %.1f, accion 0x%X, animacion 0x%X, avance %.2f/%.2f, direccion %.2f, vida %d de %d), rival en sparking %s, mapa %d -> %d%s\n", k, down ? "suelo" : "techo", lim, y, a, psp_l32(f + 0x9B0), v0, v, dir, life, mx, who ? "si" : "no", cur, tgt, go ? down ? ", cae al planeta" : ", sale del planeta" : ""); fflush(stdout); }
        if (go) { lv_start(f, who, tgt, anim); return; }
    }
}
static void planet_tick(const Ctx& c) {
    uint32_t L = psp_l32(0x08A7BBE0u), t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(L) || !guest_ptr(t)) return;
    uint32_t n = psp_l32(t), b = psp_l32(t + 4);
    if (!n || n > 4 || !guest_ptr(b)) return;
    {   // the planet pack of this map read and parsed off the game thread, once per map
        static int ahead = -1; static int last = -1;
        if (ahead < 0) { const char* e = getenv("TTT_PLANET_AHEAD"); ahead = e && *e ? atoi(e) : 1; }
        int cur = (int)psp_l32(0x08B48A4Cu);
        if (ahead > 0 && cur != last && !pl_net()) {
            last = cur; int an = 0, w = 0, tgt = pl_goal(cur, 0, &an);
            if (tgt < 0) tgt = pl_goal(cur, w = 1, &an);
            std::string fn = tgt >= 0 ? pl_pak(pl_an_namek(an)) : std::string();
            if (!fn.empty()) std::thread([fn] { auto t0 = std::chrono::steady_clock::now(); pl_bytes(fn); psp_burst_load(fn);
                printf("planeta: paquete leido por adelantado (%s) en %.0f ms\n", fn.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); fflush(stdout); }).detach();
        }
    }
    lv_check(n, b);
    int32_t prev[4];
    for (uint32_t k = 0; k < 4; k++) { prev[k] = pl_life[k]; pl_life[k] = k < n ? (int32_t)psp_l32(b + 0x1A90u * k + 0x1A34) : 0; }
    for (int i = 0; i < 64; i++) {
        uint32_t r = L + 0x1A0u * i;
        uint32_t src = psp_l32(r + 0x74), def = guest_ptr(src) ? psp_l32(src + 0x28) : 0, node = psp_l32(r + 0x70);
        uint32_t tf = psp_l32(r + 0x10) == 1 && guest_ptr(def) && guest_ptr(node) ? psp_l32(node + 4) : 0;
        bool hit = (tf & 1u) && !(pl_task[i] & 1u);
        pl_task[i] = tf;
        if (!hit || !(psp_l32(def + 0x3C) & 0x200000u) || pl_net()) continue;
        uint32_t own = psp_l32(r), team = 2;
        for (uint32_t k = 0; k < n; k++) { uint32_t f = b + 0x1A90u * k; if (psp_l32(f + 0xC) && (psp_l32(f + 0x2C) & 3u) == own && team == 2) team = psp_l32(f + 4) & 1u; }
        int vk = -1; int32_t vl = 0, vm = 0;
        for (uint32_t k = 0; k < n && vk < 0; k++) {
            uint32_t f = b + 0x1A90u * k;
            int32_t life = (int32_t)psp_l32(f + 0x1A34), mx = (int32_t)psp_l32(f + 0x1A38), was = prev[k];
            if ((psp_l32(f + 4) & 1u) != team && psp_l32(f + 0xC) && life > 0 && was > 0 && (int64_t)was * 2 < mx) { vk = (int)k; vl = was; vm = mx; }
        }
        int id = (int)(int16_t)psp_l16(def), cur = (int)psp_l32(0x08B48A4Cu), an = 0;
        if (lv.st) continue;
        if (vk < 0) {
            if (pl_logs < 20) {
                pl_logs++;
                printf("planeta: tecnica %d golpeo (dueno %u, equipo %u), ningun rival por debajo de la mitad:", id, own, team);
                for (uint32_t k = 0; k < n; k++) { uint32_t f = b + 0x1A90u * k; printf(" [%u: ranura %u equipo %u activo %u vida %d (antes %d) de %d]", k, psp_l32(f + 0x2C), psp_l32(f + 4), psp_l32(f + 0xC), (int32_t)psp_l32(f + 0x1A34), prev[k], (int32_t)psp_l32(f + 0x1A38)); }
                printf("\n"); fflush(stdout);
            }
            continue;
        }
        int tgt = pl_goal(cur, 0, &an);
        if (tgt < 0) { if (pl_logs < 20) { pl_logs++; printf("planeta: tecnica %d, el mapa %d (%s) no tiene version destruida\n", id, cur, stages::TYPES[stages::type_of(cur)]); fflush(stdout); } continue; }
        if (pl_pak(pl_an_namek(an)).empty()) { if (pl_logs < 20) { pl_logs++; printf("planeta: tecnica %d, sin mod de destruccion de mapas para %s\n", id, stages::ANIMS[an]); fflush(stdout); } continue; }
        if (pl_logs < 40) { pl_logs++; printf("planeta: destruido por la tecnica %d (luchador %u), rival %d con vida %d de %d, mapa %d (%s) -> %d (%s)\n", id, own, vk, vl, vm, cur, stages::TYPES[stages::type_of(cur)], tgt, stages::ANIMS[an]); fflush(stdout); }
        pl_change(c, tgt, an);
        break;
    }
}

// test key (Home, offline): the change to the map's destroyed version, the same rule as a real hit
static void pl_key(const Ctx& c) {
    int key = psp_dbg_planet.exchange(0);
    if (!key || pl_net() || lv.st) return;
    if (key == 2) {   // Shift + Home: leaving the planet without its conditions
        uint32_t t = psp_l32(0x08A7DBC8u), n = guest_ptr(t) ? psp_l32(t) : 0, b = n ? psp_l32(t + 4) : 0, a = 0;
        for (uint32_t k = 0; k < n && k < 4 && !a; k++) if (psp_l32(b + 0x1A90u * k + 0xC) && !psp_l8(b + 0x1A90u * k + 0x1690)) a = b + 0x1A90u * k;
        int cur = (int)psp_l32(0x08B48A4Cu), anim = 2, tgt = pl_goal(cur, 1, &anim);
        printf("espacio: tecla Mayus + Inicio, mapa %d -> %d\n", cur, tgt); fflush(stdout);
        if (a && tgt >= 0 && psp_l32(a + 0x14) < n && !pl_pak(pl_an_namek(anim)).empty()) lv_start(b + 0x1A90u * psp_l32(a + 0x14), a, tgt, anim);
        return;
    }
    int cur = (int)psp_l32(0x08B48A4Cu), an = 0, tgt = pl_goal(cur, 0, &an);
    printf("planeta: tecla Inicio, mapa %d (%s) -> %d%s\n", cur, stages::TYPES[stages::type_of(cur)], tgt, tgt < 0 ? " (sin version destruida, nada que hacer)" : "");
    fflush(stdout);
    if (tgt >= 0) pl_change(c, tgt, an);
}
