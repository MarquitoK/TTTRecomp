#pragma once

// OpenGL ES 3.2 engine: phones, and the test build without a window. The port keeps speaking OpenGL 3.3; what ES
// writes in another way is translated here, one shared context per drawing thread.
#include <EGL/egl.h>
#include <dlfcn.h>
#include <vector>
#ifdef __ANDROID__
#include <android/native_window.h>
#endif

static EGLDisplay es_dpy = EGL_NO_DISPLAY; static EGLConfig es_cfg = nullptr;
static EGLContext es_ctx = EGL_NO_CONTEXT; static EGLSurface es_srf = EGL_NO_SURFACE;
static const int ES_POOL = 4;
static EGLContext es_pool[ES_POOL]; static EGLSurface es_pool_srf[ES_POOL];
static std::mutex es_mx; static thread_local bool es_mine = false;
static std::atomic<int> es_vs{-1}; static std::atomic<HWND> es_new{nullptr}; static HWND es_win = nullptr; static std::atomic<bool> es_change{false};
static void* es_lib = nullptr;

static void* es_sys(const char* n) {
    void* p = es_lib ? dlsym(es_lib, n) : nullptr;
    return p ? p : (void*)eglGetProcAddress(n);
}
template <class T> static T es_fn(T& f, const char* n) { if (!f) f = (T)es_sys(n); return f; }

// The second colour of the fighters (blend by the pixel's alpha, write the outline layer in the target's alpha): GL_EXT_blend_func_extended
// where the card has it; if not, the shader reads the target and blends by itself (es_bl, es_bc).
enum { ES_DUAL, ES_FETCH_EXT, ES_FETCH_ARM, ES_NONE };
static int es_two = ES_NONE;
static const char* const ES_BLEND =
    "uniform int es_bl; uniform vec4 es_bc;\n"
    "vec3 es_f(int f, vec4 d){ if(f == 0) return vec3(0.0); if(f == 1) return vec3(1.0); if(f == 2) return salida.rgb; if(f == 3) return 1.0 - salida.rgb;\n"
    "  if(f == 4) return salida_mezcla.aaa; if(f == 5) return 1.0 - salida_mezcla.aaa; if(f == 6) return d.aaa; if(f == 7) return 1.0 - d.aaa;\n"
    "  if(f == 8) return d.rgb; if(f == 9) return 1.0 - d.rgb; if(f == 10) return es_bc.rgb; return 1.0 - es_bc.rgb; }\n"
    "vec3 es_mix(vec4 d){ vec3 a = salida.rgb * es_f(es_bl & 15, d), b = d.rgb * es_f((es_bl >> 4) & 15, d); int e = (es_bl >> 8) & 7;\n"
    "  return clamp(e == 1 ? a - b : e == 2 ? b - a : e == 3 ? min(salida.rgb, d.rgb) : e == 4 ? max(salida.rgb, d.rgb) : a + b, 0.0, 1.0); }\n";
static void es_rep(std::string& s, const char* a, const std::string& b) { const size_t p = s.find(a); if (p != std::string::npos) s.replace(p, strlen(a), b); }
static std::string es_glsl(const char* src) {
    static const char HEAD[] = "#version 330 core";
    if (strncmp(src, HEAD, sizeof(HEAD) - 1)) return src;
    std::string s = src + sizeof(HEAD) - 1, ext;
    for (const char* k : {"(gl_VertexID & 1) *", "(gl_VertexID >> 1) *"})   // ES does not turn an integer into a float by itself
        for (size_t p = 0; (p = s.find(k, p)) != std::string::npos; p += 6) if (!p || !isalnum((unsigned char)s[p - 1])) s.insert(p, "float");
    if (s.find("index=1") != std::string::npos) {
        if (es_two == ES_DUAL) ext = "#extension GL_EXT_blend_func_extended : require\n";
        else {
            es_rep(s, "layout(location=0, index=0) out vec4 salida;", es_two == ES_FETCH_EXT ? "layout(location=0) inout highp vec4 es_o; vec4 salida;" : "layout(location=0) out vec4 es_o; vec4 salida;");
            es_rep(s, "layout(location=0, index=1) out vec4 salida_mezcla;", "vec4 salida_mezcla;");
            es_rep(s, "void main(){", "void es_main(){");
            if (es_two == ES_NONE) s += "void main(){ es_main(); es_o = salida; }\n";
            else {
                ext = es_two == ES_FETCH_EXT ? "#extension GL_EXT_shader_framebuffer_fetch : require\n" : "#extension GL_ARM_shader_framebuffer_fetch : require\n";
                s += ES_BLEND; s += es_two == ES_FETCH_EXT ? "void main(){ vec4 d = es_o; " : "void main(){ vec4 d = gl_LastFragColorARM; ";
                s += "es_main(); if(es_bl != 0) salida.rgb = es_mix(d); es_o = salida; }\n";
            }
        }
    }
    return "#version 320 es\n" + ext + "precision highp float; precision highp int; precision highp sampler2D; precision highp samplerBuffer; precision highp sampler2DMS;" + s;
}

// blending as the port asks for it; es_apply leaves it in GL or in the shader before a draw
struct EsBlend { bool on = false, dirty = false, prog = false; GLenum s = 1, d = 0, sa = 1, da = 0, eq = GL_FUNC_ADD; float c[4] = {0, 0, 0, 0}; GLuint p = 0; };
static thread_local EsBlend es_b;
struct EsProg { GLuint p; GLint bl, bc; int last; };
static thread_local std::vector<EsProg> es_progs;
static bool es_src1(GLenum f) { return f == 0x8589 || f == 0x88FB; }
static int es_code(GLenum f) {
    switch (f) { case GL_ZERO: return 0; case GL_ONE: return 1; case GL_SRC_COLOR: return 2; case GL_ONE_MINUS_SRC_COLOR: return 3; case GL_SRC_ALPHA: case 0x8589: return 4;
                 case GL_ONE_MINUS_SRC_ALPHA: case 0x88FB: return 5; case GL_DST_ALPHA: return 6; case GL_ONE_MINUS_DST_ALPHA: return 7; case GL_DST_COLOR: return 8; case GL_ONE_MINUS_DST_COLOR: return 9;
                 case GL_CONSTANT_COLOR: return 10; default: return 11; }
}
static void es_apply() {
    EsBlend& b = es_b; b.dirty = false;
    static T_glEnable en; static T_glDisable di; static T_glBlendFuncSeparate fs; static T_glGetUniformLocation ul; static T_glUniform1i u1; static T_glUniform4fv u4;
    es_fn(en, "glEnable"); es_fn(di, "glDisable"); es_fn(fs, "glBlendFuncSeparate"); es_fn(ul, "glGetUniformLocation"); es_fn(u1, "glUniform1i"); es_fn(u4, "glUniform4fv");
    const bool two = b.on && (es_src1(b.s) || es_src1(b.d)); int v = 0;
    auto one = [](GLenum f) -> GLenum { return f == 0x8589 ? GL_SRC_ALPHA : f == 0x88FB ? GL_ONE_MINUS_SRC_ALPHA : f; };
    if (two && es_two != ES_NONE) { v = es_code(b.s) | es_code(b.d) << 4 | (b.eq == GL_FUNC_SUBTRACT ? 1 : b.eq == GL_FUNC_REVERSE_SUBTRACT ? 2 : b.eq == GL_MIN ? 3 : b.eq == GL_MAX ? 4 : 0) << 8 | 1 << 12; di(GL_BLEND); }
    else { if (b.on) en(GL_BLEND); else di(GL_BLEND); if (b.on) { if (two) fs(one(b.s), one(b.d), GL_ZERO, GL_ONE); else fs(b.s, b.d, b.sa, b.da); } }
    if (es_two == ES_NONE || !b.p) return;
    EsProg* q = nullptr; for (EsProg& x : es_progs) if (x.p == b.p) { q = &x; break; }
    if (!q) { es_progs.push_back({b.p, ul(b.p, "es_bl"), ul(b.p, "es_bc"), 0}); q = &es_progs.back(); }
    if (q->bl < 0) return;
    if (v || q->last) { u1(q->bl, v); q->last = v; }
    if (v && ((v & 15) >= 10 || ((v >> 4) & 15) >= 10)) u4(q->bc, 1, b.c);
}
static void e_glBlendFunc(GLenum s, GLenum d) { es_b.s = es_b.sa = s; es_b.d = es_b.da = d; es_b.dirty = true; }
static void e_glBlendFuncSeparate(GLenum s, GLenum d, GLenum sa, GLenum da) { es_b.s = s; es_b.d = d; es_b.sa = sa; es_b.da = da; es_b.dirty = true; }
static void e_glBlendEquation(GLenum e) { static T_glBlendEquation f; es_fn(f, "glBlendEquation")(e); if (es_b.eq != e) { es_b.eq = e; es_b.dirty = true; } }
static void e_glBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { static T_glBlendColor f; es_fn(f, "glBlendColor")(r, g, b, a); es_b.c[0] = r; es_b.c[1] = g; es_b.c[2] = b; es_b.c[3] = a; es_b.dirty = true; }
static void e_glUseProgram(GLuint p) { static T_glUseProgram f; es_fn(f, "glUseProgram")(p); if (es_b.p != p) { es_b.p = p; es_b.dirty = true; } }
static void e_glDeleteProgram(GLuint p) { static T_glDeleteProgram f; es_fn(f, "glDeleteProgram")(p); for (size_t i = 0; i < es_progs.size(); i++) if (es_progs[i].p == p) { es_progs.erase(es_progs.begin() + (long)i); break; } }
static void e_glDrawArrays(GLenum m, GLint a, GLsizei n) { static T_glDrawArrays f; if (es_b.dirty) es_apply(); es_fn(f, "glDrawArrays")(m, a, n); }
static void e_glDrawElements(GLenum m, GLsizei n, GLenum t, const void* i) { static T_glDrawElements f; if (es_b.dirty) es_apply(); es_fn(f, "glDrawElements")(m, n, t, i); }

static void e_glShaderSource(GLuint sh, GLsizei n, const GLchar* const* src, const GLint* len) {
    static T_glShaderSource f; es_fn(f, "glShaderSource");
    std::string all; for (GLsizei i = 0; i < n; i++) { if (len && len[i] >= 0) all.append(src[i], (size_t)len[i]); else all += src[i]; }
    all = es_glsl(all.c_str()); const GLchar* p = all.c_str(); f(sh, 1, &p, nullptr);
}
static void e_glClearDepth(double d) { static void (*f)(GLfloat); es_fn(f, "glClearDepthf")((GLfloat)d); }
static void e_glDrawBuffer(GLenum b) { static void (*f)(GLsizei, const GLenum*); es_fn(f, "glDrawBuffers")(1, &b); }
static bool es_cap(GLenum c) { return c == GL_DEPTH_CLAMP; }   // capabilities that ES does not have
static void e_glEnable(GLenum c) { static T_glEnable f; if (c == GL_BLEND) { if (!es_b.on) es_b.on = es_b.dirty = true; } else if (!es_cap(c)) es_fn(f, "glEnable")(c); }
static void e_glDisable(GLenum c) { static T_glDisable f; if (c == GL_BLEND) { if (es_b.on) { es_b.on = false; es_b.dirty = true; } } else if (!es_cap(c)) es_fn(f, "glDisable")(c); }
static GLboolean e_glIsEnabled(GLenum c) { static T_glIsEnabled f; return c == GL_BLEND ? es_b.on : es_cap(c) ? 0 : es_fn(f, "glIsEnabled")(c); }
static void e_glTexParameterf(GLenum t, GLenum p, GLfloat v) { static T_glTexParameterf f; if (p != GL_TEXTURE_LOD_BIAS) es_fn(f, "glTexParameterf")(t, p, v); }
static void e_glTexImage2D(GLenum t, GLint l, GLint in, GLsizei w, GLsizei h, GLint b, GLenum fm, GLenum ty, const void* d) {
    static T_glTexImage2D f; static T_glTexParameteri tp; es_fn(f, "glTexImage2D"); es_fn(tp, "glTexParameteri");
    if (fm == GL_BGRA) { tp(t, 0x8E42, 0x1905); tp(t, 0x8E44, 0x1903); fm = GL_RGBA; }   // red and blue change places when it is read
    f(t, l, in, w, h, b, fm, ty, d);
}
static void e_glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fm, GLenum ty, const void* d) {
    static T_glTexSubImage2D f; es_fn(f, "glTexSubImage2D")(t, l, x, y, w, h, fm == GL_BGRA ? GL_RGBA : fm, ty, d);
}
static void e_glTexImage2DMultisample(GLenum t, GLsizei n, GLenum in, GLsizei w, GLsizei h, GLboolean fx) {
    static void (*f)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLboolean); es_fn(f, "glTexStorage2DMultisample")(t, n, in, w, h, fx);
}
static void e_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum fm, GLenum ty, void* d) {
    static T_glReadPixels f; es_fn(f, "glReadPixels")(x, y, w, h, fm == GL_BGRA ? GL_RGBA : fm, ty, d);
    if (fm == GL_BGRA && ty == GL_UNSIGNED_BYTE) { uint32_t* p = (uint32_t*)d; for (size_t i = 0, n = (size_t)w * h; i < n; i++) p[i] = (p[i] & 0xFF00FF00u) | ((p[i] & 0xFF) << 16) | ((p[i] >> 16) & 0xFF); }
}
static void e_glGetBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, void* d) {
    static void* (*mp)(GLenum, GLintptr, GLsizeiptr, GLbitfield); static GLboolean (*um)(GLenum);
    es_fn(mp, "glMapBufferRange"); es_fn(um, "glUnmapBuffer");
    if (void* p = mp(t, o, n, 1)) { memcpy(d, p, (size_t)n); um(t); }
}

#ifdef TTT_LINUX
static bool es_desk() { const char* e = getenv("TTT_ES_DESKTOP"); return e && *e == '1'; }   // the PC's OpenGL without translation, to compare pictures
#endif
static void* es_proc(const char* n) {
#ifdef TTT_LINUX
    if (es_desk()) return strncmp(n, "gl", 2) ? nullptr : (void*)eglGetProcAddress(n);
#endif
    if (strncmp(n, "gl", 2)) return nullptr;   // the extra functions of the Vulkan and DirectX engines
#define E(x) if (!strcmp(n, #x)) return (void*)e_##x;
    E(glShaderSource) E(glClearDepth) E(glDrawBuffer) E(glEnable) E(glDisable) E(glIsEnabled) E(glTexParameterf) E(glTexImage2D)
    E(glTexSubImage2D) E(glTexImage2DMultisample) E(glReadPixels) E(glGetBufferSubData)
    E(glBlendFunc) E(glBlendFuncSeparate) E(glBlendEquation) E(glBlendColor) E(glUseProgram) E(glDeleteProgram) E(glDrawArrays) E(glDrawElements)
#undef E
    if (void* p = es_lib ? dlsym(es_lib, n) : nullptr) return p;
    static const char* const EXT[] = {"glQueryCounter", "glGetQueryObjectiv", "glGetQueryObjectui64v"};
    for (const char* e : EXT) if (!strcmp(n, e)) return (void*)eglGetProcAddress((std::string(n) + "EXT").c_str());
    return (void*)eglGetProcAddress(n);
}

static EGLSurface es_surface(HWND h) {
    if (!h) {
        int w = 1280, k = 720; const char* e = getenv("TTT_WINDOW"); if (e) sscanf(e, "%dx%d", &w, &k);
        const EGLint a[] = {EGL_WIDTH, w, EGL_HEIGHT, k, EGL_NONE};
        return eglCreatePbufferSurface(es_dpy, es_cfg, a);
    }
#ifdef __ANDROID__
    EGLint fm = 0; eglGetConfigAttrib(es_dpy, es_cfg, EGL_NATIVE_VISUAL_ID, &fm);
    ANativeWindow_setBuffersGeometry((ANativeWindow*)h, 0, 0, fm);
    return eglCreateWindowSurface(es_dpy, es_cfg, (EGLNativeWindowType)h, nullptr);
#else
    return EGL_NO_SURFACE;
#endif
}

static bool es_init(HWND h) {
#ifdef __ANDROID__
    es_lib = dlopen("libGLESv3.so", RTLD_NOW);
#else
    es_lib = dlopen("libGLESv2.so.2", RTLD_NOW);
#endif
    es_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(es_dpy, nullptr, nullptr)) { printf("es: EGL no inicia (0x%X)\n", eglGetError()); return false; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint kind = 0x40;
    EGLint xa[] = {0x3098, 3, 0x30FB, 2, EGL_NONE, EGL_NONE, EGL_NONE};
#ifdef TTT_LINUX
    if (es_desk()) { eglBindAPI(0x30A2); kind = 8; xa[3] = 3; xa[4] = 0x30FD; xa[5] = 1; }
#endif
    const EGLint ca[] = {EGL_SURFACE_TYPE, h ? EGL_WINDOW_BIT | EGL_PBUFFER_BIT : EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, kind, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_DEPTH_SIZE, 0, EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(es_dpy, ca, &es_cfg, 1, &n) || !n) { printf("es: sin configuracion de pantalla\n"); return false; }
    es_ctx = eglCreateContext(es_dpy, es_cfg, EGL_NO_CONTEXT, xa);
    if (es_ctx == EGL_NO_CONTEXT) { printf("es: la grafica no tiene OpenGL ES 3.2 (0x%X)\n", eglGetError()); return false; }
    es_srf = es_surface(h);
    if (es_srf == EGL_NO_SURFACE) { printf("es: sin superficie (0x%X)\n", eglGetError()); return false; }
    const EGLint pa[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    for (int i = 0; i < ES_POOL; i++) { es_pool[i] = eglCreateContext(es_dpy, es_cfg, es_ctx, xa); es_pool_srf[i] = eglCreatePbufferSurface(es_dpy, es_cfg, pa); }
    if (!eglMakeCurrent(es_dpy, es_srf, es_srf, es_ctx)) { printf("es: contexto no valido (0x%X)\n", eglGetError()); return false; }
    es_mine = true; es_win = h;
    if (!gfx_load(es_proc)) return false;
    {
        const std::string x = std::string(" ") + (glGetString(0x1F03) ? (const char*)glGetString(0x1F03) : "") + " "; auto has = [&](const char* n) { return x.find(std::string(" ") + n + " ") != std::string::npos; };
        es_two = has("GL_EXT_blend_func_extended") ? ES_DUAL : has("GL_EXT_shader_framebuffer_fetch") ? ES_FETCH_EXT : has("GL_ARM_shader_framebuffer_fetch") ? ES_FETCH_ARM : ES_NONE;
        if (const char* e = getenv("TTT_ES_TWO")) es_two = atoi(e);
        static const char* const N[] = {"mezcla de dos colores", "lectura del destino (EXT)", "lectura del destino (ARM)", "sin ella: el delineado puede fallar"}; printf("es: capas de los luchadores por %s\n", N[es_two & 3]);
    }
    const char* e = getenv("TTT_VSYNC"); eglSwapInterval(es_dpy, e ? atoi(e) : 0);
    printf("gl: %s | %s | %s\n", (const char*)glGetString(GL_VENDOR), (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION));
    return true;
}
static bool es_here() {
    if (es_mine) return true;
    std::lock_guard<std::mutex> g(es_mx);
    for (int i = 0; i < ES_POOL; i++) {
        EGLContext c = es_pool[i]; if (c == EGL_NO_CONTEXT) continue;
        es_pool[i] = EGL_NO_CONTEXT;
        if (!eglMakeCurrent(es_dpy, es_pool_srf[i], es_pool_srf[i], c)) continue;
        return es_mine = true;
    }
    static bool said = false; if (!said) { said = true; printf("es: no queda contexto compartido libre\n"); }
    return false;
}
// the window of a phone goes away when the player leaves the app and comes back as another one
void gfx_window(HWND h) {
    es_new = h; es_change = true;
    if (!h) for (int i = 0; i < 250 && es_change; i++) usleep(2000);   // it may not be touched once this returns
}
void gfx_window_apply() {   // by the thread that owns the context
    if (!es_change) return;
    HWND h = es_new;
    eglMakeCurrent(es_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(es_dpy, es_srf); es_srf = es_surface(h);
    if (es_srf == EGL_NO_SURFACE) es_srf = es_surface(h = nullptr);
    if (!eglMakeCurrent(es_dpy, es_srf, es_srf, es_ctx)) printf("es: no pude volver a la ventana (0x%X)\n", eglGetError());
#ifdef __ANDROID__
    if (es_win && es_win != h) ANativeWindow_release((ANativeWindow*)es_win);
#endif
    es_win = h; if (es_new == h || !h) es_change = false;
}
static void es_swap() {
    gfx_window_apply();
    const int v = es_vs.exchange(-1); if (v >= 0) eglSwapInterval(es_dpy, v);
    eglSwapBuffers(es_dpy, es_srf);
}
static void es_vsync(int v) { es_vs = v; }
static bool es_no_open(HWND) { return false; }
static bool es_no_begin() { return false; }
static void es_no() {}

static const GfxBackend GFX_OPENGL = {"opengl", es_init, es_here, es_swap, es_vsync, es_proc, es_no_open, es_no_begin, es_no, es_no, nullptr};
