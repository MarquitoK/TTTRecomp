#pragma once

// Check engine (TTT_GFX=compare): every call goes to OpenGL, shown in the window, and to Vulkan on a hidden window of the same size.
// The finished pictures are read back and compared; when they differ, the next frames look for the first target and draw that differ.
#include <vector>
#include <unordered_map>

struct CmpTab {
#define X(ret, nombre, args) T_##nombre nombre;
    TTT_GL_FUNCS
#undef X
};
static const GfxBackend* cmp_eng = &GFX_VULKAN;   // the engine compared with OpenGL: TTT_CMP_WITH=vulkan|dx12
static CmpTab cmp_a, cmp_b;   // a OpenGL, b Vulkan

enum { CN_TEX, CN_BUF, CN_VAO, CN_FBO, CN_RBO, CN_PROG, CN_SHADER, CN_N };
static const int CMP_NAMES = 1 << 17;
static std::atomic<GLuint>* cmp_name[CN_N];
static std::mutex cmp_mx;
static std::unordered_map<uint64_t, GLint> cmp_loc;
static std::unordered_map<GLuint, std::string> cmp_src;                       // shader -> source
static std::unordered_map<GLuint, std::vector<GLuint>> cmp_parts;
static std::unordered_map<GLuint, std::string> cmp_code;                      // program -> sources, for the report
static thread_local GLuint cmp_prog = 0, cmp_rfb = 0, cmp_dfb = 0;
static HWND cmp_wnd = nullptr, cmp_main = nullptr;
static DWORD cmp_thread = 0;

static thread_local std::vector<GLuint> cmp_own_name[2];   // vertex arrays and targets are not shared between OpenGL contexts: one table per thread
static GLuint cmp_map(int k, GLuint a) {
    if (k == CN_VAO || k == CN_FBO) { auto& v = cmp_own_name[k == CN_FBO]; return a < v.size() ? v[a] : 0; }
    return a && a < (GLuint)CMP_NAMES ? cmp_name[k][a].load(std::memory_order_relaxed) : 0;
}
static void cmp_set(int k, GLuint a, GLuint b) {
    if (k == CN_VAO || k == CN_FBO) { auto& v = cmp_own_name[k == CN_FBO]; if (a >= v.size()) v.resize((size_t)a + 64, 0); v[a] = b; return; }
    if (a < (GLuint)CMP_NAMES) cmp_name[k][a] = b; else { static int n = 0; if (n++ < 5) printf("cmp: nombre %u fuera de la tabla\n", a); }
}
static GLint cmp_loc_of(GLuint p, GLint l) {
    if (l < 0) return -1;
    std::lock_guard<std::mutex> g(cmp_mx);
    auto it = cmp_loc.find((uint64_t)p << 32 | (uint32_t)l);
    return it == cmp_loc.end() ? -1 : it->second;
}

template <int I, class F> struct CmpFwd;
template <int I, class R, class... P> struct CmpFwd<I, R(__stdcall*)(P...)> {
    static R (__stdcall* a)(P...); static R (__stdcall* b)(P...);
    static R __stdcall f(P... p) { b(p...); return a(p...); }
};
template <int I, class R, class... P> R (__stdcall* CmpFwd<I, R(__stdcall*)(P...)>::a)(P...) = nullptr;
template <int I, class R, class... P> R (__stdcall* CmpFwd<I, R(__stdcall*)(P...)>::b)(P...) = nullptr;
enum {
#define X(ret, nombre, args) CI_##nombre,
    TTT_GL_FUNCS
#undef X
};

#define CMP_GEN(fn, del, k) \
    static void __stdcall c_##fn(GLsizei n, GLuint* o) { cmp_a.fn(n, o); std::vector<GLuint> t((size_t)n); cmp_b.fn(n, t.data()); for (int i = 0; i < n; i++) cmp_set(k, o[i], t[(size_t)i]); } \
    static void __stdcall c_##del(GLsizei n, const GLuint* o) { std::vector<GLuint> t; for (int i = 0; i < n; i++) if (GLuint b = cmp_map(k, o[i])) { t.push_back(b); cmp_set(k, o[i], 0); } if (!t.empty()) cmp_b.del((GLsizei)t.size(), t.data()); cmp_a.del(n, o); }
CMP_GEN(glGenTextures, glDeleteTextures, CN_TEX)
CMP_GEN(glGenBuffers, glDeleteBuffers, CN_BUF)
CMP_GEN(glGenVertexArrays, glDeleteVertexArrays, CN_VAO)
CMP_GEN(glGenFramebuffers, glDeleteFramebuffers, CN_FBO)
CMP_GEN(glGenRenderbuffers, glDeleteRenderbuffers, CN_RBO)
#undef CMP_GEN

static void cmp_after(const char* what);
static void cmp_target(GLuint next);
static void __stdcall c_glBindTexture(GLenum t, GLuint n) { cmp_b.glBindTexture(t, cmp_map(CN_TEX, n)); cmp_a.glBindTexture(t, n); }
static void __stdcall c_glBindBuffer(GLenum t, GLuint n) { cmp_b.glBindBuffer(t, cmp_map(CN_BUF, n)); cmp_a.glBindBuffer(t, n); }
static void __stdcall c_glBindVertexArray(GLuint n) { cmp_b.glBindVertexArray(cmp_map(CN_VAO, n)); cmp_a.glBindVertexArray(n); }
static void __stdcall c_glBindRenderbuffer(GLenum t, GLuint n) { cmp_b.glBindRenderbuffer(t, cmp_map(CN_RBO, n)); cmp_a.glBindRenderbuffer(t, n); }
static void __stdcall c_glBindFramebuffer(GLenum t, GLuint n) {
    if (t != GL_READ_FRAMEBUFFER) cmp_target(n);
    cmp_b.glBindFramebuffer(t, cmp_map(CN_FBO, n)); cmp_a.glBindFramebuffer(t, n);
    if (t != GL_READ_FRAMEBUFFER) cmp_dfb = n;
    if (t != GL_DRAW_FRAMEBUFFER) cmp_rfb = n;
}
static void __stdcall c_glFramebufferTexture2D(GLenum t, GLenum at, GLenum tt, GLuint n, GLint l) { cmp_b.glFramebufferTexture2D(t, at, tt, cmp_map(CN_TEX, n), l); cmp_a.glFramebufferTexture2D(t, at, tt, n, l); }
static void __stdcall c_glFramebufferRenderbuffer(GLenum t, GLenum at, GLenum tt, GLuint n) { cmp_b.glFramebufferRenderbuffer(t, at, tt, cmp_map(CN_RBO, n)); cmp_a.glFramebufferRenderbuffer(t, at, tt, n); }
static GLenum __stdcall c_glCheckFramebufferStatus(GLenum t) { GLenum b = cmp_b.glCheckFramebufferStatus(t), a = cmp_a.glCheckFramebufferStatus(t); if (a != b) printf("cmp: destino %u, estado OpenGL %x, Vulkan %x\n", cmp_dfb, a, b); return a; }

static GLuint __stdcall c_glCreateShader(GLenum t) { GLuint a = cmp_a.glCreateShader(t); cmp_set(CN_SHADER, a, cmp_b.glCreateShader(t)); return a; }
static void __stdcall c_glShaderSource(GLuint s, GLsizei n, const GLchar* const* p, const GLint* l) {
    { std::lock_guard<std::mutex> g(cmp_mx); std::string& q = cmp_src[s]; q.clear(); for (int i = 0; i < n; i++) q += l && l[i] >= 0 ? std::string(p[i], (size_t)l[i]) : std::string(p[i]); }
    cmp_b.glShaderSource(cmp_map(CN_SHADER, s), n, p, l); cmp_a.glShaderSource(s, n, p, l);
}
static void __stdcall c_glCompileShader(GLuint s) { cmp_b.glCompileShader(cmp_map(CN_SHADER, s)); cmp_a.glCompileShader(s); }
static void __stdcall c_glDeleteShader(GLuint s) { cmp_b.glDeleteShader(cmp_map(CN_SHADER, s)); cmp_a.glDeleteShader(s); }
static GLuint __stdcall c_glCreateProgram() { GLuint a = cmp_a.glCreateProgram(); cmp_set(CN_PROG, a, cmp_b.glCreateProgram()); std::lock_guard<std::mutex> g(cmp_mx); cmp_parts[a].clear(); return a; }
static void __stdcall c_glAttachShader(GLuint p, GLuint s) { { std::lock_guard<std::mutex> g(cmp_mx); cmp_parts[p].push_back(s); } cmp_b.glAttachShader(cmp_map(CN_PROG, p), cmp_map(CN_SHADER, s)); cmp_a.glAttachShader(p, s); }
static void __stdcall c_glLinkProgram(GLuint p) {
    { std::lock_guard<std::mutex> g(cmp_mx); std::string c; for (GLuint s : cmp_parts[p]) c += cmp_src[s] + "\n// ----\n"; cmp_code[p] = c; }
    GLuint q = cmp_map(CN_PROG, p);
    cmp_b.glLinkProgram(q); cmp_a.glLinkProgram(p);
    GLint ok = 0; cmp_b.glGetProgramiv(q, GL_LINK_STATUS, &ok);
    if (!ok) { char lg[1024] = ""; cmp_b.glGetProgramInfoLog(q, sizeof lg, nullptr, lg); printf("cmp: Vulkan no enlaza el programa %u: %s\n", p, lg); }
}
static void __stdcall c_glDeleteProgram(GLuint p) { cmp_b.glDeleteProgram(cmp_map(CN_PROG, p)); cmp_a.glDeleteProgram(p); }
static void __stdcall c_glUseProgram(GLuint p) { cmp_prog = p; cmp_b.glUseProgram(cmp_map(CN_PROG, p)); cmp_a.glUseProgram(p); }
static GLint __stdcall c_glGetUniformLocation(GLuint p, const GLchar* n) {
    GLint a = cmp_a.glGetUniformLocation(p, n), b = cmp_b.glGetUniformLocation(cmp_map(CN_PROG, p), n);
    if (a >= 0) { std::lock_guard<std::mutex> g(cmp_mx); cmp_loc[(uint64_t)p << 32 | (uint32_t)a] = b; }
    return a;
}
static void __stdcall c_glUniform1i(GLint l, GLint x) { cmp_b.glUniform1i(cmp_loc_of(cmp_prog, l), x); cmp_a.glUniform1i(l, x); }
static void __stdcall c_glUniform1f(GLint l, GLfloat x) { cmp_b.glUniform1f(cmp_loc_of(cmp_prog, l), x); cmp_a.glUniform1f(l, x); }
static void __stdcall c_glUniform2f(GLint l, GLfloat x, GLfloat y) { cmp_b.glUniform2f(cmp_loc_of(cmp_prog, l), x, y); cmp_a.glUniform2f(l, x, y); }
static void __stdcall c_glUniform4f(GLint l, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { cmp_b.glUniform4f(cmp_loc_of(cmp_prog, l), x, y, z, w); cmp_a.glUniform4f(l, x, y, z, w); }
static void __stdcall c_glUniform4fv(GLint l, GLsizei n, const GLfloat* v) { cmp_b.glUniform4fv(cmp_loc_of(cmp_prog, l), n, v); cmp_a.glUniform4fv(l, n, v); }
static void __stdcall c_glUniformMatrix4fv(GLint l, GLsizei n, GLboolean t, const GLfloat* v) { cmp_b.glUniformMatrix4fv(cmp_loc_of(cmp_prog, l), n, t, v); cmp_a.glUniformMatrix4fv(l, n, t, v); }

// questions about names and errors have one answer: OpenGL's
static void __stdcall c_glGetShaderiv(GLuint s, GLenum e, GLint* o) { cmp_a.glGetShaderiv(s, e, o); }
static void __stdcall c_glGetShaderInfoLog(GLuint s, GLsizei n, GLsizei* l, GLchar* o) { cmp_a.glGetShaderInfoLog(s, n, l, o); }
static void __stdcall c_glGetProgramiv(GLuint s, GLenum e, GLint* o) { cmp_a.glGetProgramiv(s, e, o); }
static void __stdcall c_glGetProgramInfoLog(GLuint s, GLsizei n, GLsizei* l, GLchar* o) { cmp_a.glGetProgramInfoLog(s, n, l, o); }
static void __stdcall c_glGetIntegerv(GLenum e, GLint* o) { cmp_a.glGetIntegerv(e, o); }
static void __stdcall c_glGetFloatv(GLenum e, GLfloat* o) { cmp_a.glGetFloatv(e, o); }
static void __stdcall c_glGetBooleanv(GLenum e, GLboolean* o) { cmp_a.glGetBooleanv(e, o); }
static GLboolean __stdcall c_glIsEnabled(GLenum e) { return cmp_a.glIsEnabled(e); }
static GLenum __stdcall c_glGetError() { return cmp_a.glGetError(); }
static const GLubyte* __stdcall c_glGetString(GLenum e) { return cmp_a.glGetString(e); }
static void __stdcall c_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, void* o) { cmp_b.glFlush(); cmp_a.glReadPixels(x, y, w, h, f, t, o); }

struct CmpSync { GLsync a, b; };
static GLsync __stdcall c_glFenceSync(GLenum c, GLbitfield f) { CmpSync* s = new CmpSync; s->b = cmp_b.glFenceSync(c, f); s->a = cmp_a.glFenceSync(c, f); return (GLsync)s; }
static void __stdcall c_glWaitSync(GLsync s, GLbitfield f, GLuint64 t) { CmpSync* q = (CmpSync*)s; if (!q) return; cmp_b.glWaitSync(q->b, f, t); cmp_a.glWaitSync(q->a, f, t); }
static GLenum __stdcall c_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 t) { CmpSync* q = (CmpSync*)s; if (!q) return 0x911D; cmp_b.glClientWaitSync(q->b, f, t); return cmp_a.glClientWaitSync(q->a, f, t); }
static void __stdcall c_glDeleteSync(GLsync s) { CmpSync* q = (CmpSync*)s; if (!q) return; cmp_b.glDeleteSync(q->b); cmp_a.glDeleteSync(q->a); delete q; }

static void __stdcall c_glDrawArrays(GLenum m, GLint f, GLsizei n) { cmp_b.glDrawArrays(m, f, n); cmp_a.glDrawArrays(m, f, n); if (m != 0) cmp_after("dibujo"); }
static void __stdcall c_glDrawElements(GLenum m, GLsizei n, GLenum t, const void* o) { cmp_b.glDrawElements(m, n, t, o); cmp_a.glDrawElements(m, n, t, o); cmp_after("dibujo con indices"); }
static void __stdcall c_glClear(GLbitfield m) { cmp_b.glClear(m); cmp_a.glClear(m); cmp_after("limpieza"); }
static void __stdcall c_glBlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum t) { cmp_b.glBlitFramebuffer(a, b, c, d, e, f, g, h, m, t); cmp_a.glBlitFramebuffer(a, b, c, d, e, f, g, h, m, t); cmp_after("copia"); }

// optional functions
typedef void (__stdcall *T_cPu1i)(GLuint, GLint, GLint); typedef void (__stdcall *T_cPu1f)(GLuint, GLint, GLfloat);
typedef void (__stdcall *T_cTfv)(GLuint, GLsizei, const GLchar* const*, GLenum); typedef void (__stdcall *T_cEnum)(GLenum); typedef void (__stdcall *T_cVoid)();
typedef void (__stdcall *T_cBbr)(GLenum, GLuint, GLuint, GLintptr, GLsizeiptr); typedef void (__stdcall *T_cTb)(GLenum, GLenum, GLuint);
typedef void (__stdcall *T_cAip)(GLuint, GLint, GLenum, GLsizei, const void*); typedef void (__stdcall *T_cCb)(GLenum, GLenum, GLintptr, GLintptr, GLsizeiptr);
typedef void (__stdcall *T_cGb)(GLenum, GLintptr, GLsizeiptr, void*); typedef void (__stdcall *T_cGuf)(GLuint, GLint, GLfloat*); typedef void (__stdcall *T_cGui)(GLuint, GLint, GLint*);
struct CmpExt { T_cPu1i pu1i; T_cPu1f pu1f; T_cTfv tfv; T_cEnum tfb; T_cVoid tfe; T_cBbr bbr; T_cTb tb; T_cAip aip; T_cCb cb; T_cGb gb; T_cGuf guf; T_cGui gui; };
static CmpExt cmp_xa, cmp_xb;
static void __stdcall c_pu1i(GLuint p, GLint l, GLint x) { cmp_xb.pu1i(cmp_map(CN_PROG, p), cmp_loc_of(p, l), x); cmp_xa.pu1i(p, l, x); }
static void __stdcall c_pu1f(GLuint p, GLint l, GLfloat x) { cmp_xb.pu1f(cmp_map(CN_PROG, p), cmp_loc_of(p, l), x); cmp_xa.pu1f(p, l, x); }
static void __stdcall c_tfv(GLuint p, GLsizei n, const GLchar* const* v, GLenum m) { cmp_xb.tfv(cmp_map(CN_PROG, p), n, v, m); cmp_xa.tfv(p, n, v, m); }
static void __stdcall c_tfb(GLenum m) { cmp_xb.tfb(m); cmp_xa.tfb(m); }
static void __stdcall c_tfe() { cmp_xb.tfe(); cmp_xa.tfe(); }
static void __stdcall c_bbr(GLenum t, GLuint i, GLuint b, GLintptr o, GLsizeiptr n) { cmp_xb.bbr(t, i, cmp_map(CN_BUF, b), o, n); if (b) cmp_xa.bbr(t, i, b, o, n); else cmp_xa.bbr(t, i, 0, 0, 0); }
static void __stdcall c_tb(GLenum t, GLenum f, GLuint b) { cmp_xb.tb(t, f, cmp_map(CN_BUF, b)); cmp_xa.tb(t, f, b); }
static void __stdcall c_aip(GLuint i, GLint n, GLenum t, GLsizei s, const void* p) { cmp_xb.aip(i, n, t, s, p); cmp_xa.aip(i, n, t, s, p); }
static void __stdcall c_cb(GLenum r, GLenum w, GLintptr a, GLintptr b, GLsizeiptr n) { cmp_xb.cb(r, w, a, b, n); cmp_xa.cb(r, w, a, b, n); }
static void __stdcall c_gb(GLenum t, GLintptr o, GLsizeiptr n, void* p) { cmp_xa.gb(t, o, n, p); }
static void __stdcall c_guf(GLuint p, GLint l, GLfloat* o) { cmp_xa.guf(p, l, o); }
static void __stdcall c_gui(GLuint p, GLint l, GLint* o) { cmp_xa.gui(p, l, o); }
static const struct { const char* n; size_t at; void* f; } CMP_EXT[] = {
    {"glProgramUniform1i", offsetof(CmpExt, pu1i), (void*)c_pu1i}, {"glProgramUniform1f", offsetof(CmpExt, pu1f), (void*)c_pu1f}, {"glTransformFeedbackVaryings", offsetof(CmpExt, tfv), (void*)c_tfv},
    {"glBeginTransformFeedback", offsetof(CmpExt, tfb), (void*)c_tfb}, {"glEndTransformFeedback", offsetof(CmpExt, tfe), (void*)c_tfe}, {"glBindBufferRange", offsetof(CmpExt, bbr), (void*)c_bbr},
    {"glTexBuffer", offsetof(CmpExt, tb), (void*)c_tb}, {"glVertexAttribIPointer", offsetof(CmpExt, aip), (void*)c_aip}, {"glCopyBufferSubData", offsetof(CmpExt, cb), (void*)c_cb},
    {"glGetBufferSubData", offsetof(CmpExt, gb), (void*)c_gb}, {"glGetUniformfv", offsetof(CmpExt, guf), (void*)c_guf}, {"glGetUniformiv", offsetof(CmpExt, gui), (void*)c_gui}};

// ---- comparison
struct CmpRes { int w = 0, h = 0, mx = 0, cx = 0, cy = 0; double p2 = 0, p8 = 0, p32 = 0; bool ok = false; };
typedef void (__stdcall *T_cTlp)(GLenum, GLint, GLenum, GLint*); typedef void (__stdcall *T_cFap)(GLenum, GLenum, GLenum, GLint*);
static T_cTlp cmp_tlp = nullptr; static T_cFap cmp_fap = nullptr;
static std::vector<uint8_t> cmp_ia, cmp_ib;
static int cmp_stage = 0, cmp_pass = 0, cmp_bad_pass = -1, cmp_draw = 0, cmp_reports = 0; static bool cmp_found = false;
static long cmp_frame = 0;

static void cmp_measure(CmpRes& r, bool alpha) {
    long n2 = 0, n8 = 0, n32 = 0;
    std::vector<int> cell((size_t)(r.w / 32 + 1) * (r.h / 32 + 1), 0);
    for (int y = 0; y < r.h; y++) for (int x = 0; x < r.w; x++) {
        const uint8_t *a = &cmp_ia[((size_t)y * r.w + x) * 4], *b = &cmp_ib[((size_t)y * r.w + x) * 4];
        int d = 0; for (int k = 0; k < (alpha ? 4 : 3); k++) d = std::max(d, std::abs((int)a[k] - b[k]));
        if (d > r.mx) r.mx = d;
        if (d > 2) { n2++; if (d > 8) { n8++; cell[(size_t)(y / 32) * (r.w / 32 + 1) + x / 32] += d; } if (d > 32) n32++; }
    }
    double t = 100.0 / std::max(1.0, (double)r.w * r.h); r.p2 = n2 * t; r.p8 = n8 * t; r.p32 = n32 * t;
    size_t m = std::max_element(cell.begin(), cell.end()) - cell.begin(); r.cx = (int)(m % (r.w / 32 + 1)) * 32 + 16; r.cy = (int)(m / (r.w / 32 + 1)) * 32 + 16;
    r.ok = true;
}
static CmpRes cmp_read(GLuint fbo) {   // colour of a target in both engines; floating point ones are cut to 0..1
    CmpRes r; bool fl = false;
    if (!fbo) { RECT q, z; GetClientRect(cmp_main, &q); GetClientRect(cmp_wnd, &z); if (q.right != z.right || q.bottom != z.bottom) return r; r.w = q.right; r.h = q.bottom; }
    else {
        if (!cmp_tlp || !cmp_fap) return r;
        cmp_a.glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        GLint ty = 0, nm = 0, f = 0, tb = 0, sm = 0; cmp_fap(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0x8CD0, &ty);
        if (ty == 0x1702) {
            cmp_a.glGetIntegerv(0x80A8, &sm);
            if (!sm) {
                cmp_fap(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0x8CD1, &nm); cmp_a.glGetIntegerv(0x8069, &tb);
                cmp_a.glBindTexture(GL_TEXTURE_2D, (GLuint)nm); cmp_tlp(GL_TEXTURE_2D, 0, 0x1000, &r.w); cmp_tlp(GL_TEXTURE_2D, 0, 0x1001, &r.h); cmp_tlp(GL_TEXTURE_2D, 0, 0x1003, &f);
                cmp_a.glBindTexture(GL_TEXTURE_2D, (GLuint)tb);
                fl = f == 0x8814 || f == 0x881A || f == 0x881B || f == 0x8815 || f == 0x8C3A || f == 0x822E || f == 0x822D || f == 0x8230 || f == 0x822F;
            }
        }
    }
    if (r.w > 0 && r.h > 0) {
        size_t n = (size_t)r.w * r.h * 4; cmp_ia.resize(n); cmp_ib.resize(n);
        std::vector<float> t; if (fl) t.resize(n);
        for (int k = 0; k < 2; k++) {
            CmpTab& c = k ? cmp_b : cmp_a; std::vector<uint8_t>& o = k ? cmp_ib : cmp_ia;
            GLint pa = 4; cmp_a.glGetIntegerv(GL_PACK_ALIGNMENT, &pa);
            c.glBindFramebuffer(GL_READ_FRAMEBUFFER, k ? cmp_map(CN_FBO, fbo) : fbo); c.glPixelStorei(GL_PACK_ALIGNMENT, 4);
            if (fl) { c.glReadPixels(0, 0, r.w, r.h, GL_RGBA, GL_FLOAT, t.data()); for (size_t i = 0; i < n; i++) o[i] = (uint8_t)(std::min(1.0f, std::max(0.0f, t[i])) * 255.0f + 0.5f); }
            else c.glReadPixels(0, 0, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, o.data());
            c.glPixelStorei(GL_PACK_ALIGNMENT, pa);
        }
        cmp_measure(r, fbo != 0);
    }
    cmp_a.glBindFramebuffer(GL_READ_FRAMEBUFFER, cmp_rfb); cmp_b.glBindFramebuffer(GL_READ_FRAMEBUFFER, cmp_map(CN_FBO, cmp_rfb));
    return r;
}

static const char* cmp_dir() {
    static std::string d;
    if (d.empty()) { d = CreateDirectoryA("generated\\comparacion", nullptr) || GetLastError() == ERROR_ALREADY_EXISTS ? "generated\\comparacion\\" : ""; char f[MAX_PATH] = ""; GetFullPathNameA(d.empty() ? "." : d.c_str(), MAX_PATH, f, nullptr); printf("cmp: imagenes en %s\n", f); }
    return d.c_str();
}
static void cmp_png(const std::string& name, const std::vector<uint8_t>& rgb, int w, int h) {
    static uint32_t tab[256]; if (!tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; tab[i] = c; }
    FILE* f = fopen((cmp_dir() + name).c_str(), "wb"); if (!f) return;
    auto be = [](std::vector<uint8_t>& o, uint32_t v) { for (int k = 24; k >= 0; k -= 8) o.push_back((uint8_t)(v >> k)); };
    auto chunk = [&](const char* t, const std::vector<uint8_t>& d) {
        std::vector<uint8_t> o; be(o, (uint32_t)d.size()); o.insert(o.end(), t, t + 4); o.insert(o.end(), d.begin(), d.end());
        uint32_t c = 0xFFFFFFFFu; for (size_t i = 4; i < o.size(); i++) c = tab[(c ^ o[i]) & 255] ^ (c >> 8);
        be(o, ~c); fwrite(o.data(), 1, o.size(), f);
    };
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    std::vector<uint8_t> hd; be(hd, (uint32_t)w); be(hd, (uint32_t)h); hd.insert(hd.end(), {8, 2, 0, 0, 0}); chunk("IHDR", hd);
    std::vector<uint8_t> raw; raw.reserve((size_t)(w * 3 + 1) * h);
    for (int y = 0; y < h; y++) { raw.push_back(0); raw.insert(raw.end(), rgb.begin() + (size_t)y * w * 3, rgb.begin() + (size_t)(y + 1) * w * 3); }
    std::vector<uint8_t> z{0x78, 1}; uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw.size(); i += 65535) { size_t n = std::min<size_t>(65535, raw.size() - i); z.push_back(i + n == raw.size()); z.push_back((uint8_t)n); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)~n); z.push_back((uint8_t)(~n >> 8)); z.insert(z.end(), raw.begin() + i, raw.begin() + i + n); }
    for (uint8_t v : raw) { s1 = (s1 + v) % 65521; s2 = (s2 + s1) % 65521; }
    be(z, s2 << 16 | s1); chunk("IDAT", z); chunk("IEND", {}); fclose(f);
}
static void cmp_save(const CmpRes& r, const std::string& name) {   // OpenGL | Vulkan | difference x8: the whole picture at half size over the worst area at full size
    const int S = std::max(1, (r.w + 959) / 960), hw = r.w / S, hh = r.h / S, cw = std::min(hw, r.w), ch = std::min(400, r.h), W = hw * 3, H = hh + ch;
    std::vector<uint8_t> o((size_t)W * H * 3, 0);
    int x0 = std::max(0, std::min(r.cx - cw / 2, r.w - cw)), y0 = std::max(0, std::min(r.cy - ch / 2, r.h - ch));
    auto px = [&](int k, int x, int y, uint8_t* d) { size_t i = ((size_t)y * r.w + x) * 4; for (int c = 0; c < 3; c++) d[c] = k == 0 ? cmp_ia[i + c] : k == 1 ? cmp_ib[i + c] : (uint8_t)std::min(255, 8 * std::abs((int)cmp_ia[i + c] - cmp_ib[i + c])); };
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < hh; y++) for (int x = 0; x < hw; x++) px(k, x * S, r.h - 1 - y * S, &o[((size_t)y * W + k * hw + x) * 3]);
        for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) px(k, x0 + x, y0 + ch - 1 - y, &o[((size_t)(hh + y) * W + k * hw + x) * 3]);
    }
    cmp_png(name, o, W, H);
}

static void cmp_report(const CmpRes& r, const char* what) {
    GLint bl[4] = {}, eq = 0, df = 0, sc[4] = {}; GLboolean cm[4] = {};
    cmp_a.glGetIntegerv(0x80C9, &bl[0]); cmp_a.glGetIntegerv(0x80C8, &bl[1]); cmp_a.glGetIntegerv(0x80CB, &bl[2]); cmp_a.glGetIntegerv(0x80CA, &bl[3]); cmp_a.glGetIntegerv(0x8009, &eq); cmp_a.glGetIntegerv(GL_DEPTH_FUNC, &df); cmp_a.glGetIntegerv(0x0C10, sc); cmp_a.glGetBooleanv(GL_COLOR_WRITEMASK, cm);
    printf("cmp: PRIMERA DIFERENCIA cuadro %ld, pase %d destino %u %dx%d, %s %d, programa %u | max %d, >2 %.4f%%, >8 %.4f%%, >32 %.4f%% | mezcla %d (%x %x %x %x ec %x) profundidad %d (%x) plantilla %d recorte %d (%d %d %d %d) mascara %d%d%d%d\n",
           cmp_frame, cmp_pass, cmp_dfb, r.w, r.h, what, cmp_draw, cmp_prog, r.mx, r.p2, r.p8, r.p32, cmp_a.glIsEnabled(GL_BLEND), bl[0], bl[1], bl[2], bl[3], eq, cmp_a.glIsEnabled(GL_DEPTH_TEST), df, cmp_a.glIsEnabled(GL_STENCIL_TEST),
           cmp_a.glIsEnabled(GL_SCISSOR_TEST), sc[0], sc[1], sc[2], sc[3], cm[0], cm[1], cm[2], cm[3]);
    cmp_save(r, "origen_" + std::to_string(cmp_reports) + ".png");
    std::string code; { std::lock_guard<std::mutex> g(cmp_mx); code = cmp_code[cmp_prog]; }
    if (FILE* f = fopen((cmp_dir() + ("origen_" + std::to_string(cmp_reports) + "_programa.txt")).c_str(), "wb")) { fwrite(code.data(), 1, code.size(), f); fclose(f); }
    fflush(stdout);
}
static bool cmp_differs(const CmpRes& r) { return r.ok && (r.p32 > 0.05 || r.p8 > 0.5); }
static void cmp_target(GLuint next) {   // stage 1: every finished target of one frame
    if (GetCurrentThreadId() != cmp_thread || !cmp_stage || next == cmp_dfb) return;
    if (cmp_stage == 1 && !cmp_found && cmp_dfb && cmp_draw) {
        CmpRes r = cmp_read(cmp_dfb);
        if (cmp_differs(r)) { cmp_found = true; cmp_bad_pass = cmp_pass; printf("cmp: el pase %d (destino %u, %d dibujos) es el primero distinto\n", cmp_pass, cmp_dfb, cmp_draw); }
    }
    cmp_pass++; cmp_draw = 0;
}
static void cmp_after(const char* what) {   // stage 2: every draw of that target in the next frame
    if (!cmp_stage || GetCurrentThreadId() != cmp_thread) return;
    cmp_draw++;
    if (cmp_stage != 2 || cmp_found || cmp_pass < cmp_bad_pass || !cmp_dfb) return;
    CmpRes r = cmp_read(cmp_dfb);
    if (cmp_differs(r)) { cmp_found = true; cmp_report(r, what); cmp_reports++; }
}

static int cmp_calm = 0;   // frames since the last change of size
static void cmp_swap() {
    cmp_thread = GetCurrentThreadId(); cmp_frame++;
    static int every = -1; if (every < 0) { const char* e = getenv("TTT_CMP_EVERY"); every = e && atoi(e) > 0 ? atoi(e) : 30; }
    static long nc = 0, nbad = 0, last_save = -100000; static int saved = 0; static double worst = 0, sum8 = 0; static int mx = 0;
    if (cmp_stage) {
        if (cmp_stage == 1) { cmp_stage = cmp_found ? 2 : 0; if (!cmp_found) printf("cmp: ningun destino intermedio distinto, la diferencia esta en la imagen de la ventana\n"); }
        else { if (!cmp_found) printf("cmp: la diferencia no se repitio al buscar su dibujo\n"); cmp_stage = 0; }
        cmp_found = false; cmp_pass = cmp_draw = 0;
    } else if (cmp_frame % every == 0 && cmp_calm > 5) {
        CmpRes r = cmp_read(0);
        if (r.ok) {
            nc++; sum8 += r.p8; mx = std::max(mx, r.mx);
            bool bad = cmp_differs(r);
            if (bad) nbad++;
            if (r.p32 + r.p8 * 0.1 > worst) worst = r.p32 + r.p8 * 0.1;
            if (bad || nc % 10 == 1) { static int l = 0; if (l++ < 1500) printf("cmp: cuadro %ld %dx%d max %d, >2 %.4f%%, >8 %.4f%%, >32 %.4f%%%s\n", cmp_frame, r.w, r.h, r.mx, r.p2, r.p8, r.p32, bad ? " DISTINTO" : ""); }
            if (saved < 16 && (bad ? cmp_frame - last_save > 300 : nc % 60 == 0 && saved < 10)) { char b[64]; snprintf(b, sizeof b, "cuadro_%06ld%s.png", cmp_frame, bad ? "_distinto" : ""); cmp_save(r, b); saved++; if (bad) last_save = cmp_frame; }
            if (bad && cmp_reports < 6) { static long next = 0; if (cmp_frame >= next) { next = cmp_frame + 600; cmp_stage = 1; cmp_found = false; cmp_pass = cmp_draw = 0; } }
            if (nc % 20 == 0) { printf("cmp: RESUMEN %ld imagenes comparadas, %ld distintas, max %d, >8 de media %.5f%%, peor %.4f\n", nc, nbad, mx, sum8 / nc, worst); fflush(stdout); }
        }
    }
    RECT q, z; GetClientRect(cmp_main, &q); GetClientRect(cmp_wnd, &z);
    static LONG lw = 0, lh = 0; cmp_calm = q.right == lw && q.bottom == lh && q.right == z.right && q.bottom == z.bottom ? cmp_calm + 1 : 0; lw = q.right; lh = q.bottom;
    if (q.right > 0 && q.bottom > 0 && (q.right != z.right || q.bottom != z.bottom)) SetWindowPos(cmp_wnd, nullptr, 0, 0, q.right, q.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    cmp_eng->swap(); GFX_OPENGL.swap();
}

static void* cmp_proc(const char* n) {
#define X(ret, nombre, args) if (!strcmp(n, #nombre)) { typedef CmpFwd<CI_##nombre, T_##nombre> W; W::a = cmp_a.nombre; W::b = cmp_b.nombre; for (auto& e : cmp_own) if (!strcmp(e.n, n)) return e.f; return (void*)W::f; }
#define O(f) {#f, (void*)c_##f}
    static const struct { const char* n; void* f; } cmp_own[] = {O(glGenTextures), O(glDeleteTextures), O(glGenBuffers), O(glDeleteBuffers), O(glGenVertexArrays), O(glDeleteVertexArrays), O(glGenFramebuffers), O(glDeleteFramebuffers),
        O(glGenRenderbuffers), O(glDeleteRenderbuffers), O(glBindTexture), O(glBindBuffer), O(glBindVertexArray), O(glBindRenderbuffer), O(glBindFramebuffer), O(glFramebufferTexture2D), O(glFramebufferRenderbuffer), O(glCheckFramebufferStatus),
        O(glCreateShader), O(glShaderSource), O(glCompileShader), O(glDeleteShader), O(glCreateProgram), O(glAttachShader), O(glLinkProgram), O(glDeleteProgram), O(glUseProgram), O(glGetUniformLocation), O(glUniform1i), O(glUniform1f), O(glUniform2f),
        O(glUniform4f), O(glUniform4fv), O(glUniformMatrix4fv), O(glGetShaderiv), O(glGetShaderInfoLog), O(glGetProgramiv), O(glGetProgramInfoLog), O(glGetIntegerv), O(glGetFloatv), O(glGetBooleanv), O(glIsEnabled), O(glGetError), O(glGetString),
        O(glReadPixels), O(glFenceSync), O(glWaitSync), O(glClientWaitSync), O(glDeleteSync), O(glDrawArrays), O(glDrawElements), O(glClear), O(glBlitFramebuffer)};
#undef O
    TTT_GL_FUNCS
#undef X
    for (auto& e : CMP_EXT) if (!strcmp(e.n, n)) return *(void**)((char*)&cmp_xa + e.at) && *(void**)((char*)&cmp_xb + e.at) ? e.f : nullptr;
    return nullptr;   // the rest (timers, barriers) stays off: both engines must take the same path
}
static void cmp_keep(CmpTab& t) {
#define X(ret, nombre, args) t.nombre = nombre;
    TTT_GL_FUNCS
#undef X
}
static bool cmp_init(HWND h) {
    if (!GFX_OPENGL.init(h)) return false;
    cmp_keep(cmp_a);
    RECT r; GetClientRect(h, &r);
    cmp_main = h; cmp_wnd = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "STATIC", "TTT compare", WS_POPUP, 0, 0, std::max<LONG>(1, r.right), std::max<LONG>(1, r.bottom), nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    { const char* e = getenv("TTT_CMP_WITH"); if (e && !strcmp(e, GFX_DX12.id)) cmp_eng = &GFX_DX12; printf("cmp: OpenGL contra %s\n", cmp_eng->id); }
    if (!cmp_wnd || !cmp_eng->init(cmp_wnd)) { printf("cmp: %s no arranco, sigo solo con OpenGL\n", cmp_eng->id); gfx_load(gl_find); return false; }
    cmp_keep(cmp_b);
    cmp_eng->vsync(0);
    for (auto& n : cmp_name) { n = new std::atomic<GLuint>[CMP_NAMES]; for (int i = 0; i < CMP_NAMES; i++) n[i] = 0; }
    for (auto& e : CMP_EXT) { *(void**)((char*)&cmp_xa + e.at) = GFX_OPENGL.proc(e.n); *(void**)((char*)&cmp_xb + e.at) = cmp_eng->proc(e.n); }
    cmp_tlp = (T_cTlp)GFX_OPENGL.proc("glGetTexLevelParameteriv"); cmp_fap = (T_cFap)GFX_OPENGL.proc("glGetFramebufferAttachmentParameteriv");
    cmp_thread = GetCurrentThreadId();
    printf("cmp: comparo OpenGL (ventana) con %s (oculto)\n", cmp_eng->id);
    return gfx_load(cmp_proc);
}
static bool cmp_here() { return GFX_OPENGL.here() && cmp_eng->here(); }
static void cmp_vsync(int v) { GFX_OPENGL.vsync(v); }
static bool cmp_no(HWND) { printf("cmp: sin segunda ventana al comparar\n"); return false; }
static bool cmp_no2() { return false; }
static void cmp_nop() {}
static const GfxBackend GFX_COMPARE = {"compare", cmp_init, cmp_here, cmp_swap, cmp_vsync, cmp_proc, cmp_no, cmp_no2, cmp_nop, cmp_nop};
