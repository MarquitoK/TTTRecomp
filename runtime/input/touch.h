#pragma once

// Controls of the screen (phones): the app says which action a finger holds, and this gives it to the engine as one more device, in the place of the keyboard.
#define C_TOUCH(v) (0x06000000u | (v))
enum { TC_WHEEL = N_ACTIONS, TC_WPREV = TC_WHEEL + 4, TC_WNEXT, TC_PD, TC_V_UP, TC_V_DOWN, TC_V_LEFT, TC_V_RIGHT, TC_V_FPREV, TC_V_FNEXT, TC_N };
#ifdef _WIN32
static float touch_value(uint32_t) { return 0.0f; }
int input_touch_on() { return 0; }
bool psp_input_look(float*, float*, float*) { return false; }
bool psp_touch_want() { return false; }
void psp_touch_glyph(int, const float*, const float*) {}
void psp_touch_quad(uint32_t, const float*, const float*) {}
#else
struct TouchCell { float v = 0; bool held = false; int todo = 0, st = 0; unsigned mark = 0; };
static TouchCell tch[TC_N]; static float tch_f[TC_N]; static std::mutex tch_mx; static std::atomic<unsigned> tch_served{1};
static float tch_look[3] = {0, 0, 1}; static std::atomic<int> tch_mode{1}, tch_ctx{0};
struct TouchQuad { uint32_t tex; float u[4], q[4]; };
static std::vector<TouchQuad> tch_q, tch_ql;   // 2D pieces of the frame being drawn, and of the last one
static unsigned tch_frame = 0;
void psp_touch_quad(uint32_t tex, const float* u, const float* q) { if (tch_q.size() < 700) { TouchQuad k{tex}; memcpy(k.u, u, 16); memcpy(k.q, q, 16); tch_q.push_back(k); } }
struct TouchGlyph { int code; float x0, y0, x1, y1; };
static std::vector<TouchGlyph> tch_g, tch_gl;   // buttons pictured in the frame being drawn, and in the last one
int input_touch_on() { return tch_mode; }
static float touch_value(uint32_t v) { return v < TC_N ? tch_f[v] : 0.0f; }
void mobile_touch(int code, float v) {
    if (code < 0 || code >= TC_N) return;
    std::lock_guard<std::mutex> g(tch_mx); TouchCell& c = tch[code];
    if (v > 0.0f) { if (!c.held && c.todo < 3) c.todo++; c.held = true; c.v = v; } else c.held = false;
}
void mobile_look(float dx, float dy, float zoom) { std::lock_guard<std::mutex> g(tch_mx); tch_look[0] += dx; tch_look[1] += dy; tch_look[2] *= zoom; }
bool psp_input_look(float* a, float* b, float* z) { std::lock_guard<std::mutex> g(tch_mx); *a = tch_look[0]; *b = tch_look[1]; *z = tch_look[2]; tch_look[0] = tch_look[1] = 0; tch_look[2] = 1; return true; }
void touch_served() { tch_served++; }
// a tap shorter than a frame still reaches the game: pressed and released are each seen at least once
static void touch_frame() {
    std::lock_guard<std::mutex> g(tch_mx); const unsigned s = tch_served;
    for (int i = 0; i < TC_N; i++) {
        TouchCell& c = tch[i]; const bool seen = c.mark != s;
        if (!c.st) { if (c.todo && seen) { c.todo--; c.st = 1; c.mark = s; } }
        else if (seen && (c.todo || !c.held)) { c.st = 0; c.mark = s; }
        tch_f[i] = c.st ? (c.v > 0 ? c.v : 1.0f) : 0.0f;
    }
}
int mobile_action(const char* id) {
    for (int a = 0; a < N_ACTIONS; a++) if (!strcmp(ACT[a].id, id)) return a;
    static const char* const X[] = {"wheel_left", "wheel_up", "wheel_right", "wheel_down", "wheel_prev", "wheel_next", "team", "view_up", "view_down", "view_left", "view_right", "view_prev", "view_next"};
    for (int i = 0; i < TC_N - N_ACTIONS; i++) if (!strcmp(X[i], id)) return N_ACTIONS + i;
    return -1;
}
bool psp_touch_want() { return tch_mode && tch_ctx != CTX_BATTLE; }
void psp_touch_glyph(int code, const float* a, const float* b) { if (tch_g.size() < 64) tch_g.push_back({code, a[0], a[1], b[0], b[1]}); }
#endif
