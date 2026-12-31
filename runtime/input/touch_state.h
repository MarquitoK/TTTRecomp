#pragma once
// What the app needs to know to draw the right controls: published once per reading of the game
#include "input/touch_rows.h"
#include "ui/window_mobile_api.h"
bool psp_cr_viewer(); static bool psp_cr_viewer_on() { return psp_cr_viewer(); }
int psp_window_language();
float psp_fit_x();   // part of the width that the menus take (1: all)
extern volatile int tw_ready, tw_shown, tw_pages;
static TouchState tst; static std::mutex tst_mx;
void mobile_state(TouchState* o) { std::lock_guard<std::mutex> g(tst_mx); *o = tst; }
void mobile_wheel(int d) { input_wheel(d); }
void psp_touch_frame_end() { std::lock_guard<std::mutex> g(tch_mx); tch_gl.swap(tch_g); tch_g.clear(); tch_ql.swap(tch_q); tch_q.clear(); tch_frame++; }
#include "input/touch_steer.h"
void touch_dump(long f) { char n[40]; snprintf(n, sizeof n, "piezas_%05ld.txt", f); std::lock_guard<std::mutex> g(tch_mx); if (FILE* o = fopen(n, "w")) { for (auto& k : tch_ql) fprintf(o, "%08X %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f\n", k.tex, k.u[0], k.u[1], k.u[2], k.u[3], k.q[0] * 480, k.q[1] * 272, k.q[2] * 480, k.q[3] * 272); fclose(o); } }
static void touch_publish(int ctx) {
    static uint64_t last = 0; static unsigned served = 0;   // time between two readings of the game
    const uint64_t now = GetTickCount64(); const unsigned sv = tch_served; steer_frame();
    if (sv != served) { if (last && now - last < 200) { const double d = (double)(now - last) * 1.08; STEP_MS += ((d > 40.0 ? d : 40.0) - STEP_MS) * 0.2; } last = now; served = sv; }
    tch_ctx = ctx; if (input_mode == 1) { if (pad_live && (mb_pad[0].on || mb_pad[1].on)) tch_mode = 0; } else tch_mode = 1;
    TouchState s; const uint32_t m = psp_l32(0x08A7D880u); const int ph = m >= 0x08800000u && m < 0x0C000000u ? (int)psp_l32(m) : -1; int codes[12]; uint32_t serial = 0;
    s.lang = psp_window_language(); s.ctx = ctx; s.phase = ctx == CTX_BATTLE ? ph : -1; const TouchRows& r = psp_touch_rows;
    if (ctx == CTX_BATTLE) {
        if (psp_input_clash()) s.flags |= TS_CLASH; if (psp_input_revenge(false)) s.flags |= TS_REVENGE;
        const int n = psp_input_prompt_of(0, codes, 12, &serial); for (int i = 0; i < n && i < 12; i++) if (codes[i] >= 0x10 && codes[i] <= 0x13) s.flags |= TS_PROMPT;
        if (input_wheel_on() && tw_ready) s.flags |= TS_WHEEL; if (tw_shown) s.flags |= TS_WHEEL_OPEN; if (!input_wheel_on()) s.flags |= TS_PLAIN_TR;
        if (r.foes > 1) s.flags |= TS_FOES; if (r.mate) s.flags |= TS_MATE; const int pd = psp_input_pd_mode(0); if (pd) s.flags |= TS_PD; if (pd == 2) s.flags |= TS_PD_PANEL;
        if (const char* e = getenv("TTT_BT3_CAM")) if (*e && *e != '0') s.flags |= TS_CAM;
        s.n = r.n; for (int i = 0; i < r.n; i++) { static const int K[6] = {A_S_SK1, A_S_SK2, A_S_DEX, A_S_AT1, A_S_AT2, A_S_AT3}; s.row[i] = K[r.kind[i]]; s.cost[i] = r.cost[i]; s.lock[i] = r.lock[i]; memcpy(s.name[i], r.name[i], 64); }
        static const int T[4] = {A_S_TR1, A_S_TR2, A_S_TR3, A_S_DETR}; if (tw_ready) for (int i = 0; i < r.nt; i++) { const TouchForm& t = r.form[i]; s.tr[i] = t.act < 4 ? T[t.act] : A_S_FU1 + (t.act - 10); s.tcost[i] = t.cost; s.tok[i] = t.ok; s.tface[i] = t.id; memcpy(s.tname[i], t.name, 64); } s.nt = tw_ready ? r.nt : 0;
    }
    if (psp_cr_viewer_on()) s.flags |= TS_VIEWER; if (icons_title()) s.flags |= TS_TITLE;
    s.fit = psp_fit_x(); if (psp_l8(0x08B4E688u)) s.flags |= TS_LIVE; if (ctx == CTX_BATTLE && psp_touch_rows.combo) s.flags |= TS_COMBO;
    if (!tch_mode) s.flags |= TS_PADS;
    { std::lock_guard<std::mutex> g(tch_mx); for (auto& q : tch_gl) if (s.ng < 24) { s.g[s.ng] = q.code; float* p = s.gr[s.ng++]; p[0] = q.x0; p[1] = q.y0; p[2] = q.x1; p[3] = q.y1; } }
    std::lock_guard<std::mutex> g(tst_mx); tst = s;
}
