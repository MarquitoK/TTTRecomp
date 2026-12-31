#pragma once
// A finger on an option of a menu: the game's own cursor walks to it with its own steps, and a finger on the option already chosen accepts it.
// The cursor is whatever 2D piece goes the way of the step; it is learnt with the first one of each screen.
struct SteerKey { uint32_t tex; float u[4]; bool operator==(const SteerKey& o) const { return tex == o.tex && !memcmp(u, o.u, 16); } };
struct SteerBox { float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f; bool ok() const { return x1 > x0; } };
static std::vector<SteerKey> stk; static std::vector<std::vector<SteerKey>> stk_all; static std::atomic<int> steer_req{0}; static std::atomic<float> steer_x{0}, steer_y{0};
void mobile_tap(float x, float y) { steer_x = x < 0 ? -1.0f : x * 480.0f; steer_y = y * 272.0f; steer_req++; }
static SteerBox steer_box(const std::vector<TouchQuad>& v, const std::vector<SteerKey>& stk = ::stk) {
    SteerBox b; for (auto& q : v) if (q.q[0] > -0.05f && q.q[1] > -0.03f && q.q[2] < 1.12f && q.q[3] < 1.05f) for (auto& k : stk) if (k == SteerKey{q.tex, {q.u[0], q.u[1], q.u[2], q.u[3]}}) { b.x0 = std::min(b.x0, q.q[0] * 480); b.y0 = std::min(b.y0, q.q[1] * 272); b.x1 = std::max(b.x1, q.q[2] * 480); b.y1 = std::max(b.y1, q.q[3] * 272); break; }
    return b;
}
static bool steer_same(const TouchQuad& a, const TouchQuad& b) { return a.tex == b.tex && !memcmp(a.u, b.u, 16) && fabsf(a.q[0] - b.q[0]) < 0.006f && fabsf(a.q[1] - b.q[1]) < 0.011f; }   // some cursors beat
// pieces of b that were elsewhere in a, by the way they went: the largest group along the step is the cursor
static void steer_learn(const std::vector<TouchQuad>& a, const std::vector<TouchQuad>& b, const std::vector<TouchQuad>& still, int dir, float least) {
    struct G { float dx, dy, area; std::vector<SteerKey> k; }; std::vector<G> g;
    auto in = [](const std::vector<TouchQuad>& v, const TouchQuad& q) { for (auto& o : v) if (steer_same(o, q)) return true; return false; };
    for (auto& q : b) {
        const float w = (q.q[2] - q.q[0]) * 480, h = (q.q[3] - q.q[1]) * 272; if (w * h < 40 || w > 400 && h > 150 || !q.tex && w * h > 40000 || in(a, q)) continue;
        for (auto& o : a) {
            if (o.tex != q.tex || memcmp(o.u, q.u, 16) || in(b, o) || !in(still, o)) continue;
            const float dx = (q.q[0] - o.q[0]) * 480, dy = (q.q[1] - o.q[1]) * 272, m = dir < 2 ? dy : dx, s = dir < 2 ? dx : dy;
            if ((dir & 1 ? m : -m) < 8 || fabsf(s) > fabsf(m) * 0.6f || fabsf(m) > 200) continue;
            G* t = nullptr; for (auto& e : g) if (fabsf(e.dx - dx) < 5 && fabsf(e.dy - dy) < 5) t = &e; if (!t) { g.push_back({dx, dy, 0, {}}); t = &g.back(); }
            t->area += w * h; t->k.push_back({q.tex, {q.u[0], q.u[1], q.u[2], q.u[3]}}); break;
        }
    }
    const G* best = nullptr; for (auto& e : g) if (!best || e.area > best->area) best = &e; if (best && best->area > least) { stk = best->k; if (stk_all.size() > 15) stk_all.erase(stk_all.begin()); stk_all.push_back(stk); }
}
// a list shows its bars one under another, all alike but the chosen one: the rows and the chosen one are known without moving
struct SteerList { float x0, x1, h, pitch; std::vector<float> y; int at = -1; };
static bool steer_list(const std::vector<TouchQuad>& v, SteerList& l) {
    struct R { float x0, y0, w, h; }; auto rc = [](const TouchQuad& q) { return R{q.q[0] * 480, q.q[1] * 272, (q.q[2] - q.q[0]) * 480, (q.q[3] - q.q[1]) * 272}; };
    for (size_t i = 0; i < v.size(); i++) {
        const R a = rc(v[i]); if (a.w < 60 || a.h < 14 || a.h > 60 || a.x0 < -8 || a.x0 + a.w > 500) continue;
        float pitch = 1e9f; std::vector<float> ys; for (auto& q : v) if (q.tex == v[i].tex && !memcmp(q.u, v[i].u, 16)) { const R b = rc(q); if (fabsf(b.x0 - a.x0) < 1) { ys.push_back(b.y0); const float d = fabsf(b.y0 - a.y0); if (d > 10 && d < pitch) pitch = d; } }
        std::sort(ys.begin(), ys.end()); ys.erase(std::unique(ys.begin(), ys.end(), [](float p, float q) { return fabsf(p - q) < 1; }), ys.end()); if (ys.size() < 2 || pitch > 90) continue;
        for (int half = 0; half < 2; half++, pitch *= 0.5f) {   // the chosen one may be the only one between two others
        if (pitch > 60) continue; if (half && (ys.size() > 2 || pitch < a.h * 0.6f)) break; float row = -1; bool one = true;
        for (auto& q : v) {
            const R b = rc(q); if (q.tex == v[i].tex && !memcmp(q.u, v[i].u, 16) || fabsf(b.h - a.h) > 1.5f || b.w < a.w * 0.3f || fabsf(b.x0 - a.x0) > 7) continue;
            const float s = (b.y0 - a.y0) / pitch; if (fabsf(s - roundf(s)) > 0.05f || fabsf(s) > 7) continue; bool taken = false; for (float y : ys) if (fabsf(y - b.y0) < 1) taken = true;
            if (taken) continue; if (row >= 0 && fabsf(row - b.y0) > 1) one = false; row = b.y0;
        }
        if (row >= 0 && one) { ys.push_back(row); std::sort(ys.begin(), ys.end()); l = {a.x0, a.x0 + a.w, a.h, pitch, ys, (int)(std::find(ys.begin(), ys.end(), row) - ys.begin())}; return true; }
        }
    }
    return false;
}
// a value between two small arrows: -1 on its left half, 1 on its right one, 0 elsewhere
static int steer_arrows(const std::vector<TouchQuad>& v, float tx, float ty) {
    auto small = [](const TouchQuad& q) { const float w = (q.q[2] - q.q[0]) * 480, h = (q.q[3] - q.q[1]) * 272; return q.tex && w > 5 && w < 19 && h > 9 && h < 25; };
    for (auto& a : v) if (small(a)) {
        const TouchQuad* o = nullptr; int n = 0; for (auto& b : v) if (&b != &a && b.tex == a.tex && fabsf(b.q[1] - a.q[1]) < 0.008f) { n++; if (small(b) && memcmp(a.u, b.u, 16)) o = &b; }
        if (n != 1 || !o || o->q[0] < a.q[2] + 0.05f || fabsf((a.q[1] + a.q[3]) * 136 - ty) > 15) continue;
        const float x0 = a.q[0] * 480, x1 = o->q[2] * 480; if (tx > x0 - 16 && tx < x1 + 16) return tx < (x0 + x1) * 0.5f ? -1 : 1;
    }
    return 0;
}
static void steer_frame() {
    static int seen = 0, st = 0, dir = 0, wait = 0, calm = 0, steps = 0, stuck = 0, code[5] = {-1}, goal = -1; static float tx, ty, from = 0; static bool take = false; static uint64_t t0 = 0; static const bool log = getenv("TTT_TOUCH_LOG") != nullptr;
    static std::vector<TouchQuad> was, before, quiet, old, now; static unsigned fr = 0; { std::lock_guard<std::mutex> g(tch_mx); if (fr == tch_frame) return; fr = tch_frame; now = tch_ql; }
    if (code[0] < 0) { static const char* const D[5] = {"menu_up", "menu_down", "menu_left", "menu_right", "menu_accept"}; for (int i = 0; i < 5; i++) code[i] = mobile_action(D[i]); }
    auto push = [&](int d) { mobile_touch(code[d], 1.0f); mobile_touch(code[d], 0.0f); steps++; };
    auto off = [&](const SteerBox& b, float* ox, float* oy) { *ox = tx < b.x0 - 1 ? tx - b.x0 : tx > b.x1 + 1 ? tx - b.x1 : 0; *oy = ty < b.y0 - 1 ? ty - b.y0 : ty > b.y1 + 1 ? ty - b.y1 : 0; };
    auto stop = [&](const char* why) { st = 0; if (log) printf("menu tactil: %s (%d pasos)\n", why, steps); };
    if (tch_ctx != CTX_MENU) { st = 0; seen = steer_req; return; }
    if (st && GetTickCount64() - t0 > 2500) stop("tiempo");
    if (seen != steer_req) {
        seen = steer_req; tx = steer_x; ty = steer_y; steps = stuck = 0; take = false; st = 0; goal = -1; t0 = GetTickCount64(); SteerList l; float ox, oy; int w;
        if (tx < 0) {}   // a new finger: whatever was on its way ends
        else if ((w = steer_arrows(now, tx, ty)) != 0) { push(w < 0 ? 2 : 3); stop("flecha"); }
        else if (steer_list(now, l)) {   // a list: only what is under the finger, or one step on its arrows
            if (tx < l.x0 - 6 || tx > l.x1 + 6) stop("fuera de la lista");
            else { for (size_t i = 0; i < l.y.size(); i++) if (ty >= l.y[i] - 3 && ty < l.y[i] + l.h + 3) goal = (int)i; if (goal == l.at) { push(4); stop("acepta"); } else if (goal >= 0) st = 3; else if (ty < l.y[0] && ty > l.y[0] - 30) { push(0); stop("arriba"); } else if (ty > l.y.back() && ty < l.y.back() + l.h + 30) { push(1); stop("abajo"); } else stop("nada ahi"); }
        } else {
            SteerBox b = steer_box(now); for (size_t i = stk_all.size(); i-- > 0 && !b.ok();) { b = steer_box(now, stk_all[i]); if (b.ok()) stk = stk_all[i]; }
            st = 1; if (b.ok()) { off(b, &ox, &oy); if (!ox && !oy) { push(4); stop("acepta"); } else if (b.x1 - b.x0 > 200 && ox > 24) stop("fuera"); }
        }
    }
    if (st == 3) {   // a list: one step at a time, looking where it is
        SteerList l; if (calm > 0) calm--; else if (!steer_list(now, l)) { if (++stuck > 12) stop("lista perdida"); } else if (l.at == goal) stop("opcion alcanzada"); else if (wait && l.at == wait - 1) { if (++stuck > 12) stop("no avanza"); } else if (steps > 14) stop("demasiados pasos"); else { wait = l.at + 1; stuck = 0; push(goal < l.at ? 0 : 1); calm = 1; }
        if (!st) wait = calm = 0;
    } else if (st == 1) {   // choose the next step
        const SteerBox b = steer_box(now); float ox = 0, oy = 0; if (b.ok()) off(b, &ox, &oy);
        if (b.ok() && !ox && !oy) { if (take) push(4); stop("opcion alcanzada"); }
        else if (steps > 14 || stuck > 1) stop("nada ahi");
        else {
            if (!b.ok()) dir = stuck ? 0 : 1; else if (oy && !stuck || !ox) dir = oy < 0 ? 0 : 1; else dir = ox < 0 ? 2 : 3;
            if (b.ok() && stuck && (dir < 2 ? true : !ox)) stop("nada ahi");
            else { from = dir < 2 ? oy : ox; before = now; quiet = was; push(dir); wait = calm = 0; st = 2; }
        }
    } else if (st == 2) {   // until what the step did settles
        const SteerBox a = steer_box(old), b = steer_box(now); const bool same = a.ok() == b.ok() && fabsf(a.x0 - b.x0) < 2 && fabsf(a.y0 - b.y0) < 2; calm = same ? calm + 1 : 0; wait++;
        const SteerBox p = steer_box(before); const bool gone = p.ok() && b.ok() && (fabsf(p.x0 - b.x0) > 6 || fabsf(p.y0 - b.y0) > 6);
        if (gone && calm >= 1 || wait >= 9) {
            if (!gone) steer_learn(before, now, quiet, dir, p.ok() ? std::max(130.0f, (p.x1 - p.x0) * (p.y1 - p.y0) * 0.5f) : 130.0f);
            const SteerBox n = steer_box(now), q = steer_box(before); float ox = 0, oy = 0; if (q.ok() && !p.ok()) { off(q, &ox, &oy); take = !ox && !oy; ox = oy = 0; }   // it was already on that option
            if (n.ok()) off(n, &ox, &oy); const float to = dir < 2 ? oy : ox, went = !q.ok() ? 0 : dir < 2 ? n.y0 - q.y0 : n.x0 - q.x0; st = 1;
            if (n.ok() && q.ok() && fabsf(went) > 6 && (went > 0) != ((dir & 1) != 0) && !take) { push(dir ^ 1); stop("dio la vuelta"); }
            else if (!n.ok()) stuck++; else if (!gone && p.ok()) stuck++;
            else { stuck = 0; if (from && to && (from > 0) != (to > 0)) { if (fabsf(to) > fabsf(from)) push(dir ^ 1); stop("entre dos"); } }
        }
    }
    was = old; old = now;
}
