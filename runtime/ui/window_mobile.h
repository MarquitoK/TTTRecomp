#pragma once

// Window of the systems without Windows: a phone's surface, or a picture in memory for the test build (TTT_LINUX).
// The game side is the same as in the Windows window: it leaves a finished texture and this shows it.
#include "platform/platform.h"
#include "gpu/gl.h"
#include "ui/window_mobile_api.h"
static bool completa = true, window_centered = false;
static int vista_var = -1;
static int modo_vista() { if (vista_var < 0) { const char* e = getenv("TTT_FIT"); vista_var = e ? atoi(e) : 2; } return vista_var; }
#include "ui/settings_file.h"
#include "input/input.h"
#include "input/icons.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <thread>
#ifdef TTT_LINUX
#include "ui/window_test.h"
#endif

void psp_boot_mark(const char* what);
void gfx_window_apply();

static uint32_t mb_btn = 0; static uint8_t mb_sx = 128, mb_sy = 128; static std::atomic<int> mb_w{1280}, mb_h{720}, mb_hz{60};
static std::atomic<HWND> mb_wnd{nullptr}; static std::atomic<bool> mb_away{false}, mb_quit{false};
static void (*mb_shake)(float, float, int) = nullptr;
static int rumble_level = 100;
static double mb_away_t0 = 0, mb_away_sum = 0, mb_start_to = 0; static void (*mb_ended)() = nullptr;
int psp_input_context();
#ifdef __ANDROID__
void psp_sound_away(bool on);
#else
static void psp_sound_away(bool) {}
#endif

void mobile_surface(HWND w, int cw, int ch, int hz) { mb_w = cw; mb_h = ch; if (hz > 1) mb_hz = hz; mb_wnd = w; if (gl_ready()) gfx_window(w); }
void mobile_language(int l) { if (FILE* f = fopen(settings_path(), "r")) fclose(f); else { language = l == 3 ? 3 : 1; settings_save(); } }   // the language of the phone, until the player has a settings file
void mobile_away(bool on) { mb_away = on; }
bool psp_window_asleep() { return mb_away; }
void mobile_quit() { mb_quit = true; }
void mobile_on_end(void (*f)()) { mb_ended = f; }
void mobile_end() { if (mb_ended) mb_ended(); }
void mobile_rumble(void (*f)(float, float, int)) { mb_shake = f; }

static double mb_raw() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double psp_window_clock() { return (mb_away_t0 > 0 ? mb_away_t0 : mb_raw()) - mb_away_sum; }
unsigned psp_window_ms() { return (unsigned)(uint64_t)(mb_raw() * 1000.0); }
void psp_window_sleep(int ms) { if (ms > 0) { timespec t{ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&t, nullptr); } }
uint32_t psp_window_ram_mb() { return (uint32_t)((uint64_t)sysconf(_SC_PHYS_PAGES) * (uint64_t)sysconf(_SC_PAGESIZE) >> 20); }

static const char* MB_VS =
    "#version 330 core\n"
    "out vec2 uv;\n"
    "void main(){ vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); uv = vec2(p.x, 1.0 - p.y); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n";
static const char* MB_FS =
    "#version 330 core\n"
    "in vec2 uv; uniform sampler2D src; uniform vec2 su; out vec4 o;\n"
    "void main(){ o = vec4(texture(src, uv * su).rgb, 1.0); }\n";
static GLuint mb_prog = 0, mb_vao = 0, mb_own = 0, mb_tex = 0, mb_mid = 0; static GLint mb_su = -1; static int mb_mode = 0, mb_ow = 0, mb_oh = 0;
static float mb_u = 1, mb_v = 1; static GLsync mb_fence = nullptr;
static volatile bool mb_new = false; static volatile int mb_n = 0; static unsigned mb_t = 0; static double mb_fps = 0;
static double mb_read = 0;
void psp_window_sample();
static bool mb_pend = false, mb_show = false; static double mb_due = 0, mb_prev = 0, mb_per = 1.0 / 30.0;

static void mb_rect(int* x, int* y, int* w, int* h) {
    const int cw = mb_w, ch = mb_h; *x = *y = 0; *w = cw; *h = ch;
    if (modo_vista()) return;
    int k = (int)(cw * 272.0 / 480.0 + 0.5), q = cw;
    if (k > ch) { k = ch; q = (int)(ch * 480.0 / 272.0 + 0.5); }
    *x = (cw - q) / 2; *y = (ch - k) / 2; *w = q; *h = k;
}
static void mb_draw(GLuint t, float u, float v) {
    int x, y, w, h; mb_rect(&x, &y, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, mb_w, mb_h); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (t) {
        glViewport(x, mb_h - y - h, w, h);
        glUseProgram(mb_prog); glUniform2f(mb_su, u, v); glBindVertexArray(mb_vao);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
}
static void mb_paint() {
    GLuint t = mb_show && mb_mid ? mb_mid : mb_tex; float u = mb_u, v = mb_v;
    if (!t) {   // drawn by the processor
        if (!mb_own) glGenTextures(1, &mb_own);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t = mb_own); u = v = 1;
        if (mb_ow != lien_w || mb_oh != lien_h) { mb_ow = lien_w; mb_oh = lien_h; glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, mb_ow, mb_oh, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr); }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, mb_ow, mb_oh, GL_BGRA, GL_UNSIGNED_BYTE, pixeles);
    }
    if (mb_fence) { glWaitSync(mb_fence, 0, GL_TIMEOUT_IGNORED); glDeleteSync(mb_fence); mb_fence = nullptr; }
    mb_draw(t, u, v);
#ifdef TTT_LINUX
    test_frame(mb_w, mb_h);
#endif
    PERF(PZ_SWAP); gl_swap();
}

bool psp_window_init(int esc) {
    escala = esc < 1 ? 1 : esc;
#ifdef TTT_LINUX
    int a = 0, b = 0; const char* e = getenv("TTT_WINDOW"); if (e && sscanf(e, "%dx%d", &a, &b) == 2) { mb_w = a; mb_h = b; }
    test_boot();
#else
    while (!mb_wnd && !mb_quit) psp_window_sleep(5);
    if (mb_quit) return false;
#endif
    if (!gl_init(mb_wnd)) return false;
    mb_prog = gl_program(MB_VS, MB_FS);
    if (!mb_prog) return false;
    mb_su = glGetUniformLocation(mb_prog, "su"); glUseProgram(mb_prog); glUniform1i(glGetUniformLocation(mb_prog, "src"), 0);
    glGenVertexArrays(1, &mb_vao);
    escala = psp_scale_refine((const char*)glGetString(GL_VENDOR), (const char*)glGetString(GL_RENDERER));
    settings_load(); input_mode = 0;
    input_init();
    rumble_level = cfg.rumble;
    return abierta = true;
}

// loading wheel: 8 dots at the bottom right, drawn with scissored clears
void psp_window_wait(volatile bool* done) {
    while (!*done) {
        if (mb_quit) { mobile_end(); _exit(0); }
        mb_draw(0, 1, 1);
        const int r = mb_h / 28, cx = mb_w - r * 3, cy = r * 3, d = std::max(2, r / 5), now = (int)(mb_raw() * 10.0) & 7;
        glEnable(GL_SCISSOR_TEST);
        for (int i = 0; i < 8; i++) {
            const float a = i * 0.7853982f, k = 1.0f - ((now - i) & 7) / 9.0f;
            glScissor(cx + (int)(cosf(a) * r) - d, cy - (int)(sinf(a) * r) - d, d * 2, d * 2); glClearColor(k, k * 0.66f, k * 0.2f, 1); glClear(GL_COLOR_BUFFER_BIT);
        }
        glDisable(GL_SCISSOR_TEST); gl_swap(); psp_window_sleep(15);
    }
}

void psp_window_scale(int n) { escala = n; }
void psp_window_texture(unsigned t, int tw, int th, int uw, int uh, void* fence) {
    mb_tex = (GLuint)t; mb_u = tw ? (float)uw / (float)tw : 1.0f; mb_v = th ? (float)uh / (float)th : 1.0f;
    if (mb_fence) glDeleteSync(mb_fence);
    mb_fence = (GLsync)fence;
}
void psp_window_texture_dual(unsigned) {}
void psp_window_texture_mid(unsigned t, int mode) { mb_mid = (GLuint)t; mb_mode = t ? mode : 0; }
double psp_window_mid_due() { return mb_pend ? mb_due : 0.0; }
void psp_window_mid_paint() { if (mb_pend) { mb_pend = false; mb_show = !mb_show; mb_paint(); } }
void psp_window_mid_stats(int* n, double* avg, double* mx) { *n = 0; *avg = *mx = 0; }
void psp_window_frame_ready() { psp_touch_frame_end(); mb_new = true; mb_n = mb_n + 1; }
bool psp_window_hook_due() { return abierta && (mb_new || (mb_pend && psp_window_clock() >= mb_due)); }

void psp_window_paint() {
    if (!abierta) return;
    PERF_N(PC_HOOK, 1);
    if (mb_quit) { abierta = false; return; }
    if (mb_away) {   // the player left the app: the game waits, and its clock too
        mb_away_t0 = mb_raw(); psp_sound_away(true);
        watchdog_pause = 1; while (mb_away && !mb_quit) { gfx_window_apply(); psp_window_sleep(10); } watchdog_pause = 0;
        mb_away_sum += mb_raw() - mb_away_t0; mb_away_t0 = 0; psp_sound_away(false);
        if (psp_input_context() == 1 && (!getenv("TTT_BENCHMARK") || getenv("TTT_TEST_AWAY"))) mb_start_to = psp_window_clock() + 0.25;   // back in a battle: its pause menu
    }
    if (mb_pend && !mb_new && psp_window_clock() >= mb_due) { psp_window_mid_paint(); return; }
    if (psp_window_clock() - mb_read > 0.02) psp_window_sample();   // the game reads the controls itself; this is for its pauses
    if (mb_new) {
        static int first = 0; if (first < 2) psp_boot_mark(first++ ? "segundo cuadro" : "primer cuadro");
        const double now = psp_window_clock();
        if (mb_prev > 0) { const double d = now - mb_prev; if (d > 0.010 && d < 0.1) mb_per += (d - mb_per) * 0.2; }
        mb_prev = now; mb_pend = mb_mode && mb_mode != 3 && mb_tex && mb_mid; mb_show = mb_pend && mb_mode == 1; mb_due = now + mb_per * 0.5;
        mb_new = false;
        PERF(PZ_PRES); mb_paint();
    }
    const unsigned t = psp_window_ms(); if (!mb_t) mb_t = t;
    if (t - mb_t >= 500) { mb_fps = mb_n * 1000.0 / (double)(t - mb_t); mb_t = t; mb_n = 0; }
}

double psp_window_present_gpu(bool) { return -1.0; }
double psp_window_fps() { return mb_fps; }
int psp_window_hz() { return mb_hz; }
void psp_window_repeat(int) {}
void psp_window_target(int* w, int* h) { int x, y; mb_rect(&x, &y, w, h); }
double psp_window_aspect() { int x, y, w, h; mb_rect(&x, &y, &w, &h); return h > 0 ? (double)w / h : 480.0 / 272.0; }
uint32_t psp_window_buttons() { touch_served(); return mb_btn; }
void psp_window_stick(uint8_t* x, uint8_t* y) { *x = mb_sx; *y = mb_sy; }
void psp_window_sample() { mb_read = psp_window_clock(); if (abierta) input_read(&mb_btn, &mb_sx, &mb_sy, true); if (mb_start_to > 0) { if (psp_window_clock() < mb_start_to) mb_btn |= 8; else mb_start_to = 0; } }
void psp_window_lat(int, int) {}
int psp_window_language() { return language; }
void psp_window_busy(int, int, int) {}
void psp_window_rumble(float a, float b, int ms) { if (mb_shake) mb_shake(a * rumble_level / 100, b * rumble_level / 100, ms); }
void psp_window_rumble_set(int k, float a, float b, int ms) { if (!k) psp_window_rumble(a, b, ms); }
void psp_link_queue(const char*) {}
void psp_window_notice(const char* utf8) { if (utf8 && *utf8) printf("aviso: %s\n", utf8); }
bool psp_window_report_requested() { return false; }
bool psp_window_capture_requested() { return false; }
int psp_window_debug() { return 0; }
int psp_window_aniso() { return 0; }
int psp_window_bias() { return 0; }
bool psp_window_dump_requested() { return false; }
bool psp_window_scene_requested() { return false; }
bool psp_window_lod_toggle() { return false; }
bool psp_window_clock_requested() { return false; }
bool psp_window_rate_requested() { return false; }
bool psp_window_pos_requested() { return false; }
void psp_window_osk_open(const char*, const char*, int) {}
int psp_window_osk_state(char* s, int) { if (s) *s = 0; return 2; }
void psp_window_text_capture(int) {}
int psp_window_text_pop() { return 0; }
void psp_window_bm_end(const char*) { abierta = false; }
int psp_ui_activity() { return 0; }
void psp_cheat_menu() {}
int psp_cheat_take() { return 0; }
void psp_cheat_done() {}
// the second copy of the game of a ranked change is a thing of Windows
bool psp_swap_hidden() { return false; }
int psp_swap_gain() { return 256; }
bool psp_swap_cut() { return false; }
void psp_swap_sound_on() {}
bool psp_swap_failed() { return false; }
bool psp_swap_args(int*, int*, int*, int*) { return false; }
void psp_swap_request(bool, int, int, int) {}
void psp_swap_ready() {}
