#pragma once

// OpenGL calls of the game and of the window on a thread of their own: the driver takes a good part of a phone's frame, and the wait for the
// picture is there too. Calls without an answer are written to a ring and run in order by the other thread; the few that answer wait for it.
// The game and the window take turns, each with its context. Any other thread keeps calling OpenGL directly. TTT_GL_THREAD=0: as before.
#include <linux/futex.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <climits>
#include <new>
#include <tuple>
#include <type_traits>

typedef void (*GtRun)(void*);
struct GtHead { GtRun run; uint32_t size; };
static const size_t GT_RING = 24u << 20, GT_BIG = 6u << 20;
static char* gt_mem = nullptr; static bool gt_on = false; static pthread_t gt_owner[2]; static int gt_owners = 0, gt_me = 0, gt_ctx = -1;
static uint64_t gt_w = 0, gt_seen = 0; static size_t gt_open = 0;
static std::atomic<uint64_t> gt_head{0}, gt_tail{0}; static std::atomic<int> gt_sleep{0}, gt_bell{0}, gt_wait{0}, gt_done{0}, gt_frames{0};
static std::atomic<int> gt_err{0}; static long gt_syncs = 0, gt_calls = 0; static std::map<std::string, long> gt_who;
static inline bool gt_rec() { if (!gt_on) return false; const pthread_t t = pthread_self(); for (int i = 0; i < gt_owners; i++) if (pthread_equal(t, gt_owner[i])) { gt_me = i; return true; } return false; }
static void gt_fx(std::atomic<int>& a, int op, int v) { syscall(SYS_futex, (int*)&a, op | FUTEX_PRIVATE_FLAG, v, nullptr, nullptr, 0); }
static void gt_publish() {
    gt_open = 0; gt_head.store(gt_w, std::memory_order_seq_cst);
    if (gt_sleep.load(std::memory_order_seq_cst)) { gt_bell.fetch_add(1); gt_fx(gt_bell, FUTEX_WAKE, 1); }
}
template <class F> static void gt_until(F ok) {   // the game's thread waits for the other one
    for (int i = 0; i < 200; i++) if (ok()) return;
    while (!ok()) { const int d = gt_done.load(); gt_wait.store(1, std::memory_order_seq_cst); if (!ok()) gt_fx(gt_done, FUTEX_WAIT, d); gt_wait.store(0); }
}
static void gt_tell() { if (gt_wait.load(std::memory_order_seq_cst)) { gt_done.fetch_add(1); gt_fx(gt_done, FUTEX_WAKE, INT_MAX); } }
struct EsState { EsBlend b; std::vector<EsProg> progs; GLuint real = 0; EsTwin* cur = nullptr; EGLContext c = EGL_NO_CONTEXT; EGLSurface s = EGL_NO_SURFACE; };
static EsState gt_st[2];
static void gt_enter(void* a) {
    static int now = -1; const int k = *(int*)a; auto swp = [](EsState& x) { std::swap(x.b, es_b); std::swap(x.progs, es_progs); std::swap(x.real, es_real); std::swap(x.cur, es_cur); };
    if (now >= 0) swp(gt_st[now]); now = k; swp(gt_st[k]);
    if (k ? !eglMakeCurrent(es_dpy, gt_st[k].s, gt_st[k].s, gt_st[k].c) : !eglMakeCurrent(es_dpy, es_srf, es_srf, es_ctx)) { static int n = 0; if (n++ < 5) printf("es: hilo de dibujo sin contexto %d (0x%X)\n", k, eglGetError()); }
}
static void* gt_put(GtRun run, size_t n) {
    if (gt_ctx != gt_me) { gt_ctx = gt_me; *(int*)gt_put(gt_enter, sizeof(int)) = gt_me; }
    n = (n + sizeof(GtHead) + 15) & ~(size_t)15;
    size_t at = (size_t)(gt_w % GT_RING); const size_t skip = at + n + sizeof(GtHead) > GT_RING ? GT_RING - at : 0;
    if (gt_w + skip + n - gt_seen > GT_RING) { gt_publish(); gt_until([&] { gt_seen = gt_tail.load(std::memory_order_acquire); return gt_w + skip + n - gt_seen <= GT_RING; }); }
    if (skip) { GtHead* h = (GtHead*)(gt_mem + at); h->run = nullptr; h->size = (uint32_t)skip; gt_w += skip; at = 0; }
    GtHead* h = (GtHead*)(gt_mem + at); h->run = run; h->size = (uint32_t)n; gt_w += n; gt_open += n; gt_calls++;
    return h + 1;
}
static inline void gt_push() { if (gt_open >= 16384) gt_publish(); }
static std::atomic<uint64_t> gt_idle{0}, gt_show{0}; static uint64_t gt_t0 = 0;
static uint64_t gt_ns(clockid_t c = CLOCK_MONOTONIC) { struct timespec t; clock_gettime(c, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }
static clockid_t gt_clk; static uint64_t gt_cpu0 = 0;
static void* gt_loop(void*) {
    pthread_setname_np(pthread_self(), "juego-gl"); setpriority(PRIO_PROCESS, 0, -8);
    pthread_getcpuclockid(pthread_self(), &gt_clk); es_mine = true; uint64_t r = 0;
    for (;;) {
        uint64_t h = gt_head.load(std::memory_order_acquire);
        for (int i = 0; r == h && i < 2000; i++) h = gt_head.load(std::memory_order_acquire);
        const bool rest = r == h; const uint64_t i0 = rest ? gt_ns() : 0;
        while (r == h) { const int b = gt_bell.load(); gt_sleep.store(1, std::memory_order_seq_cst); h = gt_head.load(std::memory_order_seq_cst); if (r == h) gt_fx(gt_bell, FUTEX_WAIT, b); gt_sleep.store(0); h = gt_head.load(std::memory_order_acquire); }
        if (rest) gt_idle += gt_ns() - i0;
        while (r != h) {
            GtHead* c = (GtHead*)(gt_mem + r % GT_RING); const uint32_t n = c->size;
            if (c->run) c->run(c + 1);
            r += n; gt_tail.store(r, std::memory_order_seq_cst); gt_tell();
        }
    }
    return nullptr;
}
template <class F> static void gt_sync(F f, const char* who) {   // runs it there and waits
    gt_syncs++;
#ifdef TTT_LINUX
    if (getenv("TTT_GL_THREAD_LOG")) gt_who[who]++;
#endif
    F* p = &f; memcpy(gt_put([](void* a) { (**(F**)a)(); }, sizeof p), &p, sizeof p); gt_publish(); const uint64_t at = gt_w;
    gt_until([&] { gt_seen = gt_tail.load(std::memory_order_acquire); return gt_seen >= at; });
}

#define X(ret, name, args) static T_##name o_##name = nullptr;
TTT_GL_FUNCS
#undef X
template <class... A> struct GtPlain { static const bool v = !(false || ... || std::is_pointer<A>::value); };
// K: 0 by its arguments (a pointer means that it has to wait), 1 the pointer is an offset
template <auto* O, int K, class T> struct GtW;
template <auto* O, int K, class R, class... A> struct GtW<O, K, R (*)(A...)> {
    static const char* who;
    static R call(A... a) {
        if (!gt_rec()) return (*O)(a...);
        if constexpr (std::is_void<R>::value && (K == 1 || GtPlain<A...>::v)) {
            typedef std::tuple<A...> T; new (gt_put([](void* p) { std::apply(*O, *(T*)p); }, sizeof(T))) T(a...); gt_push();
        } else if constexpr (std::is_void<R>::value) gt_sync([&] { (*O)(a...); }, who);
        else { R r{}; gt_sync([&] { r = (*O)(a...); }, who); return r; }
    }
};
template <auto* O, int K, class R, class... A> const char* GtW<O, K, R (*)(A...)>::who = "?";
// arguments followed by a copy of their data
template <auto* O, class... A> static void gt_data(const void* d, size_t n, A... a) {   // the data goes last
    typedef std::tuple<A...> T; struct S { T t; void* big; size_t n; };
    const bool big = n > GT_BIG; S* s = (S*)gt_put([](void* p) {
        S* s = (S*)p; const void* d = !s->n ? nullptr : s->big ? s->big : (void*)(s + 1);
        std::apply([&](auto... a) { (*O)(a..., d); }, s->t); if (s->big) free(s->big); }, sizeof(S) + (big ? 0 : n));
    new (&s->t) T(a...); s->n = d ? n : 0; s->big = nullptr;
    if (d && n) { void* t = big ? (s->big = malloc(n)) : (void*)(s + 1); memcpy(t, d, n); }
    gt_push();
}
static int gt_rows[2] = {0, 0}, gt_als[2] = {4, 4};
static size_t gt_bytes(GLsizei w, GLsizei h, GLenum f, GLenum t) {   // 0: not known, wait for it
    const int gt_row = gt_rows[gt_me], gt_al = gt_als[gt_me];
    const int c = f == GL_RGBA || f == GL_BGRA || f == 0x8D99 ? 4 : f == 0x1907 ? 3 : f == 0x8227 ? 2 : f == 0x1903 || f == 0x8D94 || f == GL_DEPTH_COMPONENT ? 1 : 0;
    const int z = t == GL_UNSIGNED_BYTE || t == GL_BYTE ? 1 : t == 0x1403 || t == 0x140B ? 2 : t == GL_FLOAT || t == GL_UNSIGNED_INT ? 4 : 0;
    if (!c || !z || w <= 0 || h <= 0) return 0;
    const size_t row = ((size_t)(gt_row ? gt_row : w) * c * z + gt_al - 1) / gt_al * gt_al; return row * (h - 1) + (size_t)w * c * z;
}
static void w_glPixelStorei(GLenum p, GLint v) { if (gt_rec()) { if (p == GL_UNPACK_ROW_LENGTH) gt_rows[gt_me] = v; if (p == GL_UNPACK_ALIGNMENT) gt_als[gt_me] = v; } GtW<&o_glPixelStorei, 0, T_glPixelStorei>::call(p, v); }
static void w_glTexImage2D(GLenum t, GLint l, GLint in, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void* d) {
    if (!gt_rec()) return o_glTexImage2D(t, l, in, w, h, b, f, ty, d);
    const size_t n = d ? gt_bytes(w, h, f, ty) : 0; if (d && !n) gt_sync([&] { o_glTexImage2D(t, l, in, w, h, b, f, ty, d); }, "glTexImage2D"); else gt_data<&o_glTexImage2D>(d, n, t, l, in, w, h, b, f, ty);
}
static void w_glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void* d) {
    if (!gt_rec()) return o_glTexSubImage2D(t, l, x, y, w, h, f, ty, d);
    if (w <= 0 || h <= 0) return;
    const size_t n = gt_bytes(w, h, f, ty); if (!n || !d) gt_sync([&] { o_glTexSubImage2D(t, l, x, y, w, h, f, ty, d); }, "glTexSubImage2D"); else gt_data<&o_glTexSubImage2D>(d, n, t, l, x, y, w, h, f, ty);
}
static void gt_bufdata(GLenum t, GLsizeiptr n, GLenum u, const void* d) { o_glBufferData(t, n, d, u); }
static void (*o_gt_bufdata)(GLenum, GLsizeiptr, GLenum, const void*) = gt_bufdata;
static void w_glBufferData(GLenum t, GLsizeiptr n, const void* d, GLenum u) { if (!gt_rec()) return o_glBufferData(t, n, d, u); gt_data<&o_gt_bufdata>(d, d ? (size_t)n : 0, t, n, u); }
static void w_glBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, const void* d) { if (!gt_rec()) return o_glBufferSubData(t, o, n, d); if (n > 0) gt_data<&o_glBufferSubData>(d, (size_t)n, t, o, n); }
static void gt_u4(GLint l, GLsizei n, const void* v) { o_glUniform4fv(l, n, (const GLfloat*)v); }
static void gt_m4(GLint l, GLsizei n, GLboolean x, const void* v) { o_glUniformMatrix4fv(l, n, x, (const GLfloat*)v); }
static void (*o_gt_u4)(GLint, GLsizei, const void*) = gt_u4; static void (*o_gt_m4)(GLint, GLsizei, GLboolean, const void*) = gt_m4;
static void w_glUniform4fv(GLint l, GLsizei n, const GLfloat* v) { if (!gt_rec()) return o_glUniform4fv(l, n, v); if (l >= 0) gt_data<&o_gt_u4>(v, (size_t)n * 16, l, n); }
static void w_glUniformMatrix4fv(GLint l, GLsizei n, GLboolean x, const GLfloat* v) { if (!gt_rec()) return o_glUniformMatrix4fv(l, n, x, v); if (l >= 0) gt_data<&o_gt_m4>(v, (size_t)n * 64, l, n, x); }
// names are asked for by the hundred
#define GT_NAMES(gen, del) \
    static void w_##gen(GLsizei n, GLuint* v) { static std::vector<GLuint> q[2]; if (!gt_rec()) return o_##gen(n, v); std::vector<GLuint>& p = q[gt_me]; \
        for (GLsizei i = 0; i < n; i++) { if (p.empty()) { p.resize(128); gt_sync([&] { o_##gen(128, p.data()); }, #gen); } v[i] = p.back(); p.pop_back(); } } \
    static void gt_##del(GLsizei n, const void* v) { o_##del(n, (const GLuint*)v); } static void (*o_gt_##del)(GLsizei, const void*) = gt_##del; \
    static void w_##del(GLsizei n, const GLuint* v) { if (!gt_rec()) return o_##del(n, v); if (n > 0) gt_data<&o_gt_##del>(v, (size_t)n * 4, n); }
GT_NAMES(glGenTextures, glDeleteTextures)
GT_NAMES(glGenBuffers, glDeleteBuffers)
GT_NAMES(glGenVertexArrays, glDeleteVertexArrays)
GT_NAMES(glGenFramebuffers, glDeleteFramebuffers)
GT_NAMES(glGenRenderbuffers, glDeleteRenderbuffers)
#undef GT_NAMES
struct GtFence { std::atomic<GLsync> s{nullptr}; GLsync get() { GLsync x; while (!(x = s.load(std::memory_order_acquire))) sched_yield(); return x; } };
static GLsync w_glFenceSync(GLenum c, GLbitfield f) {
    GtFence* t = new GtFence; if (!gt_rec()) { t->s = o_glFenceSync(c, f); return (GLsync)t; }
    typedef std::tuple<GtFence*, GLenum, GLbitfield> T; new (gt_put([](void* p) { T& a = *(T*)p; std::get<0>(a)->s.store(o_glFenceSync(std::get<1>(a), std::get<2>(a)), std::memory_order_release); }, sizeof(T))) T(t, c, f);
    return (GLsync)t;
}
static void gt_fwait(GtFence* t, GLbitfield f, GLuint64 n) { o_glWaitSync(t->get(), f, n); }
static void gt_fdel(GtFence* t) { o_glDeleteSync(t->get()); delete t; }
static void (*o_gt_fwait)(GtFence*, GLbitfield, GLuint64) = gt_fwait; static void (*o_gt_fdel)(GtFence*) = gt_fdel;
static void w_glWaitSync(GLsync s, GLbitfield f, GLuint64 n) { if (s) GtW<&o_gt_fwait, 1, decltype(o_gt_fwait)>::call((GtFence*)s, f, n); }
static void w_glDeleteSync(GLsync s) { if (s) GtW<&o_gt_fdel, 1, decltype(o_gt_fdel)>::call((GtFence*)s); }
static GLenum w_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 n) { GtFence* t = (GtFence*)s; if (!gt_rec()) return o_glClientWaitSync(t->get(), f, n); GLenum r = 0; gt_sync([&] { r = o_glClientWaitSync(t->get(), f, n); }, "glClientWaitSync"); return r; }
static void w_glFlush() { GtW<&o_glFlush, 0, T_glFlush>::call(); if (gt_rec()) gt_publish(); }
static GLenum w_glGetError() {   // the answer of the time before
    if (!gt_rec()) return o_glGetError();
    gt_put([](void*) { if (const GLenum e = o_glGetError()) gt_err = (int)e; }, 0); return (GLenum)gt_err.exchange(0);
}

static bool gt_want() { static int v = -1; if (v < 0) { const char* e = getenv("TTT_GL_THREAD"); v = e && *e ? atoi(e) : 1; } return v > 0; }
static void* gt_proc(const char* n) {
    void* p = es_proc(n); if (!gt_want() || !p) return p;
#define F(x) if (!strcmp(n, #x)) { o_##x = (T_##x)p; return (void*)w_##x; }
    F(glPixelStorei) F(glTexImage2D) F(glTexSubImage2D) F(glBufferData) F(glBufferSubData) F(glUniform4fv) F(glUniformMatrix4fv) F(glFenceSync) F(glWaitSync) F(glDeleteSync) F(glClientWaitSync) F(glFlush) F(glGetError)
    F(glGenTextures) F(glDeleteTextures) F(glGenBuffers) F(glDeleteBuffers) F(glGenVertexArrays) F(glDeleteVertexArrays) F(glGenFramebuffers) F(glDeleteFramebuffers) F(glGenRenderbuffers) F(glDeleteRenderbuffers)
#undef F
#define F(x) if (!strcmp(n, #x)) { o_##x = (T_##x)p; return (void*)GtW<&o_##x, 1, T_##x>::call; }
    F(glDrawElements) F(glVertexAttribPointer)
#undef F
#define X(ret, name, args) if (!strcmp(n, #name)) { typedef GtW<&o_##name, 0, T_##name> W; W::who = #name; o_##name = (T_##name)p; return (void*)W::call; }
    TTT_GL_FUNCS
#undef X
#define F(x, K, ...) if (!strcmp(n, #x)) { typedef void (*T)(__VA_ARGS__); static T o; o = (T)p; typedef GtW<&o, K, T> W; W::who = #x; return (void*)W::call; }
    F(glProgramUniform1i, 0, GLuint, GLint, GLint) F(glProgramUniform1f, 0, GLuint, GLint, GLfloat) F(glTexBuffer, 0, GLenum, GLenum, GLuint) F(glVertexAttribIPointer, 1, GLuint, GLint, GLenum, GLsizei, const void*)
    F(glBeginTransformFeedback, 0, GLenum) F(glEndTransformFeedback, 0, void) F(glBindBufferRange, 0, GLenum, GLuint, GLuint, GLintptr, GLsizeiptr) F(glCopyBufferSubData, 0, GLenum, GLenum, GLintptr, GLintptr, GLsizeiptr)
    F(glGetBufferSubData, 0, GLenum, GLintptr, GLsizeiptr, void*) F(glTransformFeedbackVaryings, 0, GLuint, GLsizei, const GLchar* const*, GLenum) F(glGetUniformfv, 0, GLuint, GLint, GLfloat*) F(glGetUniformiv, 0, GLuint, GLint, GLint*)
    F(glGenQueries, 0, GLsizei, GLuint*) F(glBeginQuery, 0, GLenum, GLuint) F(glEndQuery, 0, GLenum) F(glQueryCounter, 0, GLuint, GLenum) F(glGetQueryObjectiv, 0, GLuint, GLenum, GLint*) F(glGetQueryObjectui64v, 0, GLuint, GLenum, unsigned long long*)
#undef F
    if (!strcmp(n, "glGetStringi")) { typedef const unsigned char* (*T)(GLenum, GLuint); static T o; o = (T)p; return (void*)GtW<&o, 0, T>::call; }
    static int k = 0; if (k++ < 10) printf("es: %s no pasa por el hilo de dibujo\n", n);
    return nullptr;
}
static bool gt_init(HWND h) {
    if (!es_init(h)) return false;
    if (!gt_want()) return true;
    if (posix_memalign((void**)&gt_mem, 4096, GT_RING)) gt_mem = nullptr; gt_owner[0] = pthread_self(); gt_owners = 1; eglMakeCurrent(es_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 4u << 20); pthread_t t;
    if (!gt_mem || pthread_create(&t, &a, gt_loop, nullptr)) { eglMakeCurrent(es_dpy, es_srf, es_srf, es_ctx); return true; }
    pthread_detach(t); gt_on = true; printf("es: hilo de dibujo activo\n"); return true;
}
static bool gt_here() {   // the thread that draws the game: its context goes to the drawing thread
    if (!gt_on) return es_here(); if (gt_rec()) return true;
    std::lock_guard<std::mutex> g(es_mx); if (gt_owners > 1 || es_pool[0] == EGL_NO_CONTEXT) return false;
    gt_st[1].c = es_pool[0]; gt_st[1].s = es_pool_srf[0]; es_pool[0] = EGL_NO_CONTEXT; gt_owner[1] = pthread_self(); gt_owners = 2; return true;
}
std::string gfx_thread_stats(int frames);
static void gt_swap() {
    if (!gt_rec()) { es_swap(); return; }
    { static int n = 0; static uint64_t t0 = 0; static const bool bench = getenv("TTT_BENCHMARK") != nullptr; if (!bench && ++n >= 300) { const uint64_t t = gt_ns(); if (t0) printf("hilo gl: %.1f cuadros por segundo en pantalla%s\n", 300e9 / (double)(t - t0), gfx_thread_stats(300).c_str()); t0 = t; n = 0; } }
    gt_frames++; gt_put([](void*) { const uint64_t t = gt_ns(); es_swap(); gt_show += gt_ns() - t; gt_frames--; gt_tell(); }, 0); gt_publish();
    gt_until([] { return gt_frames.load() <= 1; });   // one picture on its way while the next one is prepared
#ifdef TTT_LINUX
    static int f = 0; static long s0 = 0, c0 = 0; if (++f % 300 == 0 && getenv("TTT_GL_THREAD_LOG")) { std::string o; for (auto& x : gt_who) o += " " + x.first + ":" + std::to_string(x.second); gt_who.clear(); printf("hilo gl: %.1f llamadas y %.2f esperas por cuadro |%s\n", (gt_calls - c0) / 300.0, (gt_syncs - s0) / 300.0, o.c_str()); s0 = gt_syncs; c0 = gt_calls; }
#endif
}
std::string gfx_thread_stats(int frames) {   // 0 starts to count
    if (!gt_on) return ""; const uint64_t t = gt_ns(), c = gt_ns(gt_clk), i = gt_idle.exchange(0), w = gt_show.exchange(0), t0 = gt_t0, c0 = gt_cpu0; gt_t0 = t; gt_cpu0 = c; if (frames <= 0) return "";
    static long v0[2]; const long g = es_vn[0] - v0[0], m = es_vn[1] - v0[1]; v0[0] = es_vn[0]; v0[1] = es_vn[1];
    char b[160]; const double k = 1e-6 / frames; snprintf(b, sizeof b, " | hilo GL %.1f ms (procesador %.1f, presentar %.1f), a medida %.0f%%", (double)(t - t0 - std::min(i, t - t0)) * k, (double)(c - c0) * k, (double)w * k, g + m ? 100.0 * m / (g + m) : 0.0); return b;
}
