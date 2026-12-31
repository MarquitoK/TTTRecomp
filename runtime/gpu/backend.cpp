#include "gpu/backend.h"

#ifdef TTT_GL
#include <atomic>
#include <algorithm>

#define X(ret, nombre, args) T_##nombre nombre = nullptr;
TTT_GL_FUNCS
#undef X

bool gfx_load(void* (*proc)(const char*)) {
    const char* missing = nullptr;
#define X(ret, nombre, args) nombre = (T_##nombre)proc(#nombre); if (!nombre && !missing) missing = #nombre;
    TTT_GL_FUNCS
#undef X
    if (missing) printf("gfx: falta %s\n", missing);
    return !missing;
}

#ifdef _WIN32
#include "gpu/backend_gl.h"

// OpenGL stays last: it is the engine every PC falls back to
extern const GfxBackend GFX_VULKAN, GFX_DX12;
#include "gpu/backend_cmp.h"
static const GfxBackend* const GFX_ALL[] = {&GFX_VULKAN, &GFX_DX12, &GFX_COMPARE, &GFX_OPENGL};
#else
#include "gpu/backend_es.h"
static const GfxBackend* const GFX_ALL[] = {&GFX_OPENGL};
#endif
static const GfxBackend* gfx = nullptr;
static int gfx_vsync_early = -1;

// an engine chosen in the settings is watched while it starts: the file goes away after its first frames, so finding it means that it hung or closed the game
static const char* const GFX_TRY = "engine_start.txt";
static int gfx_try_n = -1; static std::string gfx_bad; static std::atomic<bool> gfx_lost_v{false};
#ifdef _WIN32
static unsigned long long gfx_born(HANDLE h) { FILETIME c, x, y, z; return GetProcessTimes(h, &c, &x, &y, &z) ? (unsigned long long)c.dwHighDateTime << 32 | c.dwLowDateTime : 0; }   // a process number is used again, its birth is not
static unsigned long long gfx_me() { return gfx_born(GetCurrentProcess()); }
static bool gfx_alive(unsigned long pid, unsigned long long born) {
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return false;
    const bool a = WaitForSingleObject(h, 0) == WAIT_TIMEOUT && gfx_born(h) == born; CloseHandle(h); return a;
}
static unsigned long gfx_pid() { return (unsigned long)GetCurrentProcessId(); }
static void gfx_quit() { TerminateProcess(GetCurrentProcess(), 3); }
#else
static unsigned long long gfx_me() { return 0; }
static bool gfx_alive(unsigned long, unsigned long long) { return false; }   // one copy of the game at a time
static unsigned long gfx_pid() { return (unsigned long)getpid(); }
static void gfx_quit() { _exit(3); }
#endif
static bool gfx_try_failed(const char* id) {
    FILE* f = fopen(GFX_TRY, "r"); if (!f) return false;
    char n[32] = ""; unsigned long pid = 0; unsigned long long born = 0; int k = fscanf(f, "%31s %lu %llu", n, &pid, &born); fclose(f);
    if (k != 3 || strcmp(n, id)) return false;
    return !gfx_alive(pid, born);   // alive: another copy of the game that is starting right now
}
void gfx_settled() { if (gfx_try_n >= 0) { gfx_try_n = -1; remove(GFX_TRY); } }
const char* gfx_failed() { return gfx_bad.empty() ? nullptr : gfx_bad.c_str(); }
bool gfx_lost() { return gfx_lost_v; }
void gfx_device_lost(const char* why) { if (!gfx_lost_v.exchange(true)) { printf("gfx: la tarjeta dejo de responder (%s)\n", why); fflush(stdout); } }
static int gfx_fake() { static int v = -1; if (v < 0) { const char* e = getenv("TTT_GFX_FAIL"); v = !e ? 0 : !strcmp(e, "init") ? 1 : !strcmp(e, "start") ? 2 : !strcmp(e, "lost") ? 3 : 0; } return v; }   // failures on purpose, to test the way back to OpenGL

bool gl_init(HWND h) {
    printf("gfx: runtime compilado %s %s\n", __DATE__, __TIME__);
    const char* want = getenv("TTT_GFX"); const bool forced = want && *want;   // TTT_GFX: tests; TTT_ENGINE: the settings
    if (!forced) want = getenv("TTT_ENGINE");
    if (!want || !*want) want = "opengl";
    const bool watch = !forced && strcmp(want, "opengl");
    if (watch && gfx_try_failed(want)) { printf("gfx: el motor %s no termino de arrancar la vez anterior, uso opengl\n", want); gfx_bad = want; want = "opengl"; remove(GFX_TRY); }
    else if (watch) { if (FILE* f = fopen(GFX_TRY, "w")) { fprintf(f, "%s %lu %llu\n", want, gfx_pid(), gfx_me()); fclose(f); gfx_try_n = 0; } }
    const GfxBackend* first = nullptr;
    for (const GfxBackend* b : GFX_ALL) if (!strcmp(b->id, want)) first = b;
    if (!first) printf("gfx: motor \"%s\" desconocido, uso opengl\n", want);
    if (first && !(gfx_fake() == 1 && first != &GFX_OPENGL) && first->init(h)) gfx = first;
    if (!gfx && first != &GFX_OPENGL) {
        if (first) { printf("gfx: el motor %s no arranco, uso opengl\n", first->id); gfx_bad = first->id; }
        gfx_settled();
        if (GFX_OPENGL.init(h)) gfx = &GFX_OPENGL;
    }
    if (!gfx) { printf("gfx: ningun motor disponible\n"); return false; }
    printf("gfx: motor %s\n", gfx->id);
    if (gfx_vsync_early >= 0) gfx->vsync(gfx_vsync_early);
    return true;
}

const char* gfx_engine() { return gfx ? gfx->id : "none"; }
bool gl_ready() { return gfx != nullptr; }
bool gl_here() { return gfx && gfx->here(); }
void gl_swap() {
    if (!gfx) return;
    gfx->swap();
    static int n = 0; if (gfx_fake() > 1 && gfx != &GFX_OPENGL) { n++; if (gfx_fake() == 2 && n == 30) gfx_quit(); if (gfx_fake() == 3 && n == 900) gfx_device_lost("a proposito"); }
    if (gfx_try_n >= 0 && !gfx_lost_v && ++gfx_try_n >= 120) gfx_settled();
}
void gl_swap_at(int kind, double per) {
    if (!gfx || !gfx->swap_at) { gl_swap(); return; }
    gfx->swap_at(kind, per);
}
void gl_vsync_set(int v) { if (gfx) gfx->vsync(v); else gfx_vsync_early = v; }
void* gl_proc(const char* n) { return gfx ? gfx->proc(n) : nullptr; }
bool gfx_second_open(HWND h) { return gfx && gfx->second_open(h); }
bool gfx_second_begin() { return gfx && gfx->second_begin(); }
void gfx_second_present() { if (gfx) gfx->second_present(); }
void gfx_second_close() { if (gfx) gfx->second_close(); }

static GLuint gl_compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        printf("gl: error compilando shader: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint gl_build(const char* vs, const char* fs);
// programs compiled ahead (gl_prewarm at the first frame) are handed out once to the pass that asks for the same sources
static std::map<std::string, GLuint> gl_warm;
static std::mutex gl_warm_mx;
GLuint gl_program(const char* vs, const char* fs) {
    {
        std::lock_guard<std::mutex> g(gl_warm_mx);
        auto it = gl_warm.find(std::string(vs) + '\x01' + fs);
        if (it != gl_warm.end()) { GLuint p = it->second; gl_warm.erase(it); return p; }
    }
    return gl_build(vs, fs);
}
void gl_prewarm(const char* vs, const char* fs) {
    GLuint p = gl_build(vs, fs);
    if (!p) return;
    std::lock_guard<std::mutex> g(gl_warm_mx);
    gl_warm[std::string(vs) + '\x01' + fs] = p;
}
static GLuint gl_build(const char* vs, const char* fs) {
    PERF_SUB("compilar programa GL");
#ifndef _WIN32
    if (const GLuint q = gfx_program(vs, fs)) return q;
#endif
    GLuint a = gl_compile(GL_VERTEX_SHADER, vs), b = gl_compile(GL_FRAGMENT_SHADER, fs);
    if (!a || !b) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, a); glAttachShader(p, b);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(a); glDeleteShader(b);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        printf("gl: error enlazando programa: %s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}
#endif
