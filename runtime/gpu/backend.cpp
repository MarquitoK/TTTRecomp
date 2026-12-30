#include "gpu/backend.h"

#ifdef _WIN32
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

#include "gpu/backend_gl.h"

// OpenGL stays last: it is the engine every PC falls back to
extern const GfxBackend GFX_VULKAN, GFX_DX12;
#include "gpu/backend_cmp.h"
static const GfxBackend* const GFX_ALL[] = {&GFX_VULKAN, &GFX_DX12, &GFX_COMPARE, &GFX_OPENGL};
static const GfxBackend* gfx = nullptr;
static int gfx_vsync_early = -1;

bool gl_init(HWND h) {
    printf("gfx: runtime compilado %s %s\n", __DATE__, __TIME__);
    const char* want = getenv("TTT_GFX");
    if (!want || !*want) want = "opengl";
    const GfxBackend* first = nullptr;
    for (const GfxBackend* b : GFX_ALL) if (!strcmp(b->id, want)) first = b;
    if (!first) printf("gfx: motor \"%s\" desconocido, uso opengl\n", want);
    if (first && first->init(h)) gfx = first;
    if (!gfx && first != &GFX_OPENGL) {
        if (first) printf("gfx: el motor %s no arranco, uso opengl\n", first->id);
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
void gl_swap() { if (gfx) gfx->swap(); }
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
