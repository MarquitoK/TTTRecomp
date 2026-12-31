#pragma once

// OpenGL ES 3.2 engine: phones, and the test build without a window. The port keeps speaking OpenGL 3.3; what ES
// writes in another way is translated here, one shared context per drawing thread.
#include <EGL/egl.h>
#include <dlfcn.h>
#include <vector>
#include <string>
#include <filesystem>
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
static std::string es_glsl(const char* src, int kind = 0) {   // kind: 0 as asked, 1 without reading the target, 2 also without discard
    static const char HEAD[] = "#version 330 core";
    if (strncmp(src, HEAD, sizeof(HEAD) - 1)) return src;
    std::string s = src + sizeof(HEAD) - 1, ext;
    for (const char* k : {"(gl_VertexID & 1) *", "(gl_VertexID >> 1) *"})   // ES does not turn an integer into a float by itself
        for (size_t p = 0; (p = s.find(k, p)) != std::string::npos; p += 6) if (!p || !isalnum((unsigned char)s[p - 1])) s.insert(p, "float");
    if (s.find("index=1") != std::string::npos) {
        if (kind) {
            es_rep(s, "layout(location=0, index=0) out vec4 salida;", "layout(location=0) out vec4 es_o; vec4 salida;"); es_rep(s, "layout(location=0, index=1) out vec4 salida_mezcla;", "vec4 salida_mezcla;"); es_rep(s, "void main(){", "void es_main(){");
            if (kind == 2) for (size_t p = 0; (p = s.find("discard;", p)) != std::string::npos;) s.replace(p, 8, ";");
            s += "void main(){ es_main(); es_o = salida; }\n";
        } else if (es_two == ES_DUAL) ext = "#extension GL_EXT_blend_func_extended : require\n";
        else {
            es_rep(s, "layout(location=0, index=0) out vec4 salida;", es_two == ES_FETCH_EXT ? "layout(location=0) inout highp vec4 es_o; vec4 salida;" : "layout(location=0) out vec4 es_o; vec4 salida;");
            es_rep(s, "layout(location=0, index=1) out vec4 salida_mezcla;", "vec4 salida_mezcla;");
            es_rep(s, "void main(){", "void es_main(){");
            if (es_two == ES_NONE) s += "void main(){ es_main(); es_o = salida; }\n";
            else {
                ext = es_two == ES_FETCH_EXT ? "#extension GL_EXT_shader_framebuffer_fetch : require\n" : "#extension GL_ARM_shader_framebuffer_fetch : require\n";
                for (size_t p; (p = s.find("texelFetch(dst0, ivec2(gl_FragCoord.xy), 0)")) != std::string::npos;) s.replace(p, 43, "es_d");
                es_rep(s, "void es_main(){", "vec4 es_d; void es_main(){");
                s += ES_BLEND; s += es_two == ES_FETCH_EXT ? "void main(){ vec4 d = es_o; " : "void main(){ vec4 d = gl_LastFragColorARM; ";
                s += "es_d = d; es_main(); if(es_bl != 0) salida.rgb = es_mix(d); es_o = salida; }\n";
            }
        }
    }
    for (size_t p = 0; (p = s.find("textureGrad(texm[", p)) != std::string::npos;) { const size_t e = s.find(", gx, gy)", p); s.erase(e, 8); s.replace(p, 11, "texture"); }   // one page per triangle: the plain read gives the same and costs far less on phones
    return "#version 320 es\n" + ext + "precision highp float; precision highp int; precision highp sampler2D; precision highp samplerBuffer; precision highp sampler2DMS;" + s;
}

#ifdef TTT_LINUX
// TTT_ES_TRACE=frame: what the GPU is asked for in that frame, pass by pass
static long et_at = -2, et_f = 0; static GLuint et_fb = 0; static int et_n = 0; static long et_v = 0, et_k[4] = {0, 0, 0, 0}; static std::string et_why;
static bool et_on() { if (et_at == -2) { const char* e = getenv("TTT_ES_TRACE"); et_at = e ? atol(e) : -1; } return et_f == et_at; }
static void et_end(const char* w) { if (et_n) printf("traza: destino %u, %d dibujos, %ld vertices -> %s\n", et_fb, et_n, et_v, w); else printf("traza: destino %u, vacio -> %s\n", et_fb, w); et_n = 0; et_v = 0; }
#endif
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
// A shader that reads the target, or that may discard, makes a tile GPU give up on skipping hidden pixels. Only the fighters' layers read it,
// so those programs get simple twins, used for every draw that needs neither; the uniforms go to all of them.
struct EsTwin { GLuint p = 0, v[2] = {0, 0}; GLint at = -1, rd[2] = {-1, -1}; int atv = 0, rdv[2] = {0, 0}; std::vector<GLint> m[2]; };
static EsTwin es_tw[8]; static std::atomic<int> es_twn{0}; static std::mutex es_twm;
static thread_local GLuint es_real = 0; static thread_local EsTwin* es_cur = nullptr;
static EsTwin* es_twin(GLuint p) { for (int i = 0, n = es_twn; i < n; i++) if (es_tw[i].p == p) return &es_tw[i]; return nullptr; }
static void es_bind(GLuint p) { static T_glUseProgram f; if (es_real != p) { es_fn(f, "glUseProgram")(p); es_real = p; } }
static void es_apply() {
    EsBlend& b = es_b; b.dirty = false;
    static T_glEnable en; static T_glDisable di; static T_glBlendFuncSeparate fs; static T_glGetUniformLocation ul; static T_glUniform1i u1; static T_glUniform4fv u4;
    es_fn(en, "glEnable"); es_fn(di, "glDisable"); es_fn(fs, "glBlendFuncSeparate"); es_fn(ul, "glGetUniformLocation"); es_fn(u1, "glUniform1i"); es_fn(u4, "glUniform4fv");
    const bool two = b.on && (es_src1(b.s) || es_src1(b.d)); int v = 0;
    auto one = [](GLenum f) -> GLenum { return f == 0x8589 ? GL_SRC_ALPHA : f == 0x88FB ? GL_ONE_MINUS_SRC_ALPHA : f; };
    if (two && es_two != ES_NONE) { v = es_code(b.s) | es_code(b.d) << 4 | (b.eq == GL_FUNC_SUBTRACT ? 1 : b.eq == GL_FUNC_REVERSE_SUBTRACT ? 2 : b.eq == GL_MIN ? 3 : b.eq == GL_MAX ? 4 : 0) << 8 | 1 << 12; di(GL_BLEND); }
    else { if (b.on) en(GL_BLEND); else di(GL_BLEND); if (b.on) { if (two) fs(one(b.s), one(b.d), GL_ZERO, GL_ONE); else fs(b.s, b.d, b.sa, b.da); } }
    if (es_cur) { const bool rd = v || es_cur->rdv[0] || es_cur->rdv[1]; es_bind(rd ? es_cur->p : es_cur->v[es_cur->at >= 0 && !es_cur->atv ? 1 : 0]); if (!rd) return; }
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
static void e_glUseProgram(GLuint p) { if (es_b.p != p) { es_b.p = p; es_b.dirty = true; es_cur = es_twin(p); } if (!es_cur) es_bind(p); }
// compiled programs are kept in cache_gl: compiling them all takes seconds on a phone
static uint64_t es_hash(uint64_t h, const std::string& t) { for (unsigned char c : t) h = (h ^ c) * 0x100000001B3ull; return (h ^ t.size()) * 0x100000001B3ull; }
static GLuint es_build(const std::string& vs, const std::string& fs) {
    static T_glCreateShader cs; static T_glShaderSource ss; static T_glCompileShader cc; static T_glDeleteShader ds; static T_glCreateProgram cp; static T_glDeleteProgram dp; static T_glAttachShader at; static T_glLinkProgram lk; static T_glGetProgramiv gp; static T_glGetString gs;
    static void (*pb)(GLuint, GLenum, const void*, GLsizei); static void (*gb)(GLuint, GLsizei, GLsizei*, GLenum*, void*); static void (*pp)(GLuint, GLenum, GLint);
    es_fn(cs, "glCreateShader"); es_fn(ss, "glShaderSource"); es_fn(cc, "glCompileShader"); es_fn(ds, "glDeleteShader"); es_fn(cp, "glCreateProgram"); es_fn(dp, "glDeleteProgram"); es_fn(at, "glAttachShader"); es_fn(lk, "glLinkProgram"); es_fn(gp, "glGetProgramiv"); es_fn(gs, "glGetString");
    es_fn(pb, "glProgramBinary"); es_fn(gb, "glGetProgramBinary"); es_fn(pp, "glProgramParameteri");
    static const uint64_t H0 = es_hash(0xCBF29CE484222325ull, gs(GL_VERSION) ? (const char*)gs(GL_VERSION) : "");
    char path[64]; snprintf(path, sizeof path, "cache_gl/%016llx.bin", (unsigned long long)es_hash(es_hash(H0, vs), fs)); GLint ok = 0; const GLuint p = cp();
    if (FILE* f = fopen(path, "rb")) {
        fseek(f, 0, SEEK_END); const long n = ftell(f); rewind(f); std::vector<char> d(n > 4 ? (size_t)n : 0); const bool rd = n > 4 && fread(d.data(), 1, d.size(), f) == d.size(); fclose(f);
        if (rd) { GLenum fm; memcpy(&fm, d.data(), 4); pb(p, fm, d.data() + 4, (GLsizei)(n - 4)); gp(p, GL_LINK_STATUS, &ok); if (ok) return p; }
        remove(path);
    }
    const GLchar* q[2] = {vs.c_str(), fs.c_str()}; const GLuint a[2] = {cs(GL_VERTEX_SHADER), cs(GL_FRAGMENT_SHADER)};
    for (int k = 0; k < 2; k++) { ss(a[k], 1, &q[k], nullptr); cc(a[k]); at(p, a[k]); }
    pp(p, 0x8257, 1); lk(p); for (GLuint x : a) ds(x);
    gp(p, GL_LINK_STATUS, &ok); if (!ok) { dp(p); return 0; }
    GLint n = 0; gp(p, 0x8741, &n);
    if (n > 0) {
        std::vector<char> d((size_t)n + 4); GLenum fm = 0; GLsizei got = 0; gb(p, n, &got, &fm, d.data() + 4); memcpy(d.data(), &fm, 4);
        std::error_code ec; std::filesystem::create_directory("cache_gl", ec); const std::string t = std::string(path) + "t";
        if (got > 0) if (FILE* f = fopen(t.c_str(), "wb")) { const bool w = fwrite(d.data(), 1, (size_t)got + 4, f) == (size_t)got + 4; if (fclose(f) || !w) remove(t.c_str()); else rename(t.c_str(), path); }
    }
    return p;
}
static void es_twins(GLuint p, const std::string& vs, const char* fs) {
    std::lock_guard<std::mutex> g(es_twm); if (es_twn >= 8) return;
    static T_glGetProgramiv gp; static T_glGetUniformLocation ul; static void (*au)(GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, GLchar*); es_fn(gp, "glGetProgramiv"); es_fn(ul, "glGetUniformLocation"); es_fn(au, "glGetActiveUniform");
    EsTwin& t = es_tw[es_twn]; t = EsTwin();
    for (int k = 0; k < 2; k++) if (!(t.v[k] = es_build(vs, es_glsl(fs, k + 1)))) { printf("es: programa simple %d no disponible\n", k + 1); return; }
    GLint n = 0; gp(p, 0x8B86, &n);
    for (GLint i = 0; i < n; i++) {
        char nm[128]; GLint z = 0; GLenum ty = 0; au(p, (GLuint)i, sizeof nm, nullptr, &z, &ty, nm); std::string b = nm; const size_t c = b.find('['); if (c != std::string::npos) b.resize(c);
        for (GLint j = 0; j < z; j++) {
            const std::string e = c == std::string::npos ? b : b + "[" + std::to_string(j) + "]"; const GLint l = ul(p, e.c_str()); if (l < 0) continue;
            for (int k = 0; k < 2; k++) { if (t.m[k].size() <= (size_t)l) t.m[k].resize((size_t)l + 1, -1); t.m[k][(size_t)l] = ul(t.v[k], e.c_str()); }
        }
    }
    t.at = ul(p, "at_on"); t.rd[0] = ul(p, "pm_on"); t.rd[1] = ul(p, "mezcla_prog"); t.p = p; es_twn++;
}
GLuint gfx_program(const char* vs, const char* fs) {
#ifdef TTT_LINUX
    if (const char* e = getenv("TTT_ES_DESKTOP")) if (*e == '1') return 0;
#endif
    const std::string v = es_glsl(vs); const GLuint p = es_build(v, es_glsl(fs));
    if (p && (es_two == ES_FETCH_EXT || es_two == ES_FETCH_ARM) && strstr(fs, "index=1")) es_twins(p, v, fs);
    return p;
}
bool gfx_fetch(GLuint p) { return (es_two == ES_FETCH_EXT || es_two == ES_FETCH_ARM) && es_twin(p); }   // that program reads the target by itself: no copies
static GLint es_loc(const EsTwin* t, int k, GLint l) { return l >= 0 && (size_t)l < t->m[k].size() ? t->m[k][(size_t)l] : -1; }
#define ES_U(name, type, decl, args) \
    static void es_p##name(GLuint p, EsTwin* t, GLint l, decl) { static void (*f)(GLuint, GLint, type); es_fn(f, "glProgramUniform" #name); f(p, l, args); if (t) for (int k = 0; k < 2; k++) { const GLint q = es_loc(t, k, l); if (q >= 0) f(t->v[k], q, args); } } \
    static void e_glUniform##name(GLint l, decl) { static void (*f)(GLint, type); if (l < 0) return; if (es_cur) es_p##name(es_cur->p, es_cur, l, args); else es_fn(f, "glUniform" #name)(l, args); }
#define ES_C ,
ES_U(1f, GLfloat, GLfloat a, a)
ES_U(2f, GLfloat ES_C GLfloat, GLfloat a ES_C GLfloat b, a ES_C b)
ES_U(4f, GLfloat ES_C GLfloat ES_C GLfloat ES_C GLfloat, GLfloat a ES_C GLfloat b ES_C GLfloat c ES_C GLfloat d, a ES_C b ES_C c ES_C d)
ES_U(4fv, GLsizei ES_C const GLfloat*, GLsizei n ES_C const GLfloat* a, n ES_C a)
ES_U(Matrix4fv, GLsizei ES_C GLboolean ES_C const GLfloat*, GLsizei n ES_C GLboolean x ES_C const GLfloat* a, n ES_C x ES_C a)
#undef ES_C
#undef ES_U
static void es_p1i(GLuint p, EsTwin* t, GLint l, GLint a) {
    static void (*f)(GLuint, GLint, GLint); es_fn(f, "glProgramUniform1i"); f(p, l, a); if (!t) return;
    for (int k = 0; k < 2; k++) { const GLint q = es_loc(t, k, l); if (q >= 0) f(t->v[k], q, a); }
    if (l == t->at && a != t->atv) { t->atv = a; if (es_cur == t) es_b.dirty = true; }
    for (int k = 0; k < 2; k++) if (l == t->rd[k] && a != t->rdv[k]) { t->rdv[k] = a; if (es_cur == t) es_b.dirty = true; }
}
static void e_glUniform1i(GLint l, GLint a) { static T_glUniform1i f; if (l < 0) return; if (es_cur) es_p1i(es_cur->p, es_cur, l, a); else es_fn(f, "glUniform1i")(l, a); }
static void e_glProgramUniform1i(GLuint p, GLint l, GLint a) { if (l >= 0) es_p1i(p, es_twin(p), l, a); }
static void e_glProgramUniform1f(GLuint p, GLint l, GLfloat a) { if (l >= 0) es_p1f(p, es_twin(p), l, a); }
static void e_glGetIntegerv(GLenum n, GLint* v) { static T_glGetIntegerv f; if (n == GL_CURRENT_PROGRAM) *v = (GLint)es_b.p; else es_fn(f, "glGetIntegerv")(n, v); }
static void e_glDeleteProgram(GLuint p) { static T_glDeleteProgram f; es_fn(f, "glDeleteProgram")(p); if (es_real == p) es_real = 0; for (size_t i = 0; i < es_progs.size(); i++) if (es_progs[i].p == p) { es_progs.erase(es_progs.begin() + (long)i); break; } }
static void e_glDrawArrays(GLenum m, GLint a, GLsizei n) { static T_glDrawArrays f; if (es_b.dirty) es_apply(); es_fn(f, "glDrawArrays")(m, a, n);
#ifdef TTT_LINUX
    if (et_on()) { et_n++; et_v += n; et_k[es_cur ? (es_real == es_cur->p ? 0 : es_real == es_cur->v[0] ? 1 : 2) : 3] += n; if (n <= 6) printf("traza:     pasada completa, programa %u\n", es_b.p); }
#endif
}
static void e_glDrawElements(GLenum m, GLsizei n, GLenum t, const void* i) { static T_glDrawElements f; if (es_b.dirty) es_apply(); es_fn(f, "glDrawElements")(m, n, t, i);
#ifdef TTT_LINUX
    if (et_on()) { et_n++; et_v += n; et_k[es_cur ? (es_real == es_cur->p ? 0 : es_real == es_cur->v[0] ? 1 : 2) : 3] += n; }
#endif
}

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
static void t_bind(GLenum t, GLuint f) { static void (*p)(GLenum, GLuint); es_fn(p, "glBindFramebuffer"); if (et_on()) { char b[60]; if (t != 0x8CA8) { if (f != et_fb || et_n) { snprintf(b, sizeof b, "cambia a %u", f); et_end(b); } et_fb = f; } else { snprintf(b, sizeof b, "traza:   lee de %u\n", f); printf("%s", b); } } p(t, f); }
static void t_copy(GLenum t, GLint l, GLint a, GLint b, GLint x, GLint y, GLsizei w, GLsizei h) { static void (*p)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei); es_fn(p, "glCopyTexSubImage2D"); if (et_on()) { char c[80]; snprintf(c, sizeof c, "COPIA %dx%d (%d,%d)", w, h, x, y); et_end(c); } p(t, l, a, b, x, y, w, h); }
static void t_blit(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum i) { static void (*p)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum); es_fn(p, "glBlitFramebuffer"); if (et_on()) { char q[80]; snprintf(q, sizeof q, "BLIT %dx%d m %X", c - a, d - b, m); et_end(q); } p(a, b, c, d, e, f, g, h, m, i); }
static void t_clear(GLbitfield m) { static void (*p)(GLbitfield); es_fn(p, "glClear"); if (et_on()) printf("traza:   borra %X\n", m); p(m); }
static void t_flush() { static void (*p)(); es_fn(p, "glFlush"); if (et_on()) et_end("FLUSH"); p(); }
static void t_view(GLint x, GLint y, GLsizei w, GLsizei h) { static void (*p)(GLint, GLint, GLsizei, GLsizei); es_fn(p, "glViewport"); if (et_on()) printf("traza:   vista %d %d %d %d\n", x, y, w, h); p(x, y, w, h); }
static void* t_fence(GLenum c, GLbitfield f) { static void* (*p)(GLenum, GLbitfield); es_fn(p, "glFenceSync"); if (et_on()) printf("traza:   valla\n"); return p(c, f); }
static bool es_desk() { const char* e = getenv("TTT_ES_DESKTOP"); return e && *e == '1'; }   // the PC's OpenGL without translation, to compare pictures
#endif
static void* es_proc(const char* n) {
#ifdef TTT_LINUX
    if (es_desk()) return strncmp(n, "gl", 2) ? nullptr : (void*)eglGetProcAddress(n);
#endif
#ifdef TTT_LINUX
    if (getenv("TTT_ES_TRACE")) { if (!strcmp(n, "glBindFramebuffer")) return (void*)t_bind; if (!strcmp(n, "glCopyTexSubImage2D")) return (void*)t_copy; if (!strcmp(n, "glBlitFramebuffer")) return (void*)t_blit; if (!strcmp(n, "glClear")) return (void*)t_clear; if (!strcmp(n, "glFlush")) return (void*)t_flush; if (!strcmp(n, "glViewport")) return (void*)t_view; if (!strcmp(n, "glFenceSync")) return (void*)t_fence; }
#endif
    if (strncmp(n, "gl", 2)) return nullptr;   // the extra functions of the Vulkan and DirectX engines
#define E(x) if (!strcmp(n, #x)) return (void*)e_##x;
    E(glShaderSource) E(glClearDepth) E(glDrawBuffer) E(glEnable) E(glDisable) E(glIsEnabled) E(glTexParameterf) E(glTexImage2D)
    E(glTexSubImage2D) E(glTexImage2DMultisample) E(glReadPixels) E(glGetBufferSubData)
    E(glBlendFunc) E(glBlendFuncSeparate) E(glBlendEquation) E(glBlendColor) E(glUseProgram) E(glDeleteProgram) E(glDrawArrays) E(glDrawElements)
    E(glUniform1i) E(glUniform1f) E(glUniform2f) E(glUniform4f) E(glUniform4fv) E(glUniformMatrix4fv) E(glProgramUniform1i) E(glProgramUniform1f) E(glGetIntegerv)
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
#ifdef TTT_LINUX
    if (et_on()) { et_end("PRESENTA"); printf("traza: vertices: lee el destino %ld, con descarte %ld, simple %ld, otros %ld\n", et_k[0], et_k[1], et_k[2], et_k[3]); } et_f++;
#endif
    gfx_window_apply();
    const int v = es_vs.exchange(-1); if (v >= 0) eglSwapInterval(es_dpy, v);
    eglSwapBuffers(es_dpy, es_srf);
}
static void es_vsync(int v) { es_vs = v; }
static bool es_no_open(HWND) { return false; }
static bool es_no_begin() { return false; }
static void es_no() {}

static const GfxBackend GFX_OPENGL = {"opengl", es_init, es_here, es_swap, es_vsync, es_proc, es_no_open, es_no_begin, es_no, es_no, nullptr};
