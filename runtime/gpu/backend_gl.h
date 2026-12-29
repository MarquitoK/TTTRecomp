#pragma once

// OpenGL engine: WGL context of the window, one shared context per drawing thread. Everything comes from
// opengl32.dll at run time, so -lopengl32 is not needed.

#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x0001

typedef HGLRC(__stdcall* T_create_attribs)(HDC, HGLRC, const int*);
typedef BOOL(__stdcall* T_swap_interval)(int);
typedef PROC(__stdcall* T_getproc)(LPCSTR);
typedef HGLRC(__stdcall* T_wglCreate)(HDC);
typedef BOOL(__stdcall* T_wglMakeCurrent)(HDC, HGLRC);
typedef BOOL(__stdcall* T_wglDelete)(HGLRC);

static HMODULE gl_dll = nullptr;
static HDC gl_dc = nullptr;
static HGLRC gl_rc = nullptr;
static T_getproc gl_getproc = nullptr;

// every drawing thread needs its own context; objects are shared with the main one
static T_create_attribs gl_create_attr = nullptr;
static T_wglCreate gl_create_basic = nullptr;
static T_wglMakeCurrent gl_activate = nullptr;
static unsigned long gl_main_thread = 0;
static std::mutex gl_mtx;
static thread_local HGLRC gl_rc_thread = nullptr;
#define GL_RESERVA 4
static HGLRC gl_pool[GL_RESERVA] = {nullptr, nullptr, nullptr, nullptr};
static bool gl_pool_warned = false;

static void* gl_find(const char* n) {
    void* p = nullptr;
    if (gl_getproc) p = (void*)gl_getproc(n);
    if (p == nullptr || p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1)
        p = (void*)GetProcAddress(gl_dll, n);
    return p;
}

static T_swap_interval gl_interval = nullptr;
static std::atomic<int> gl_vs_want{-1};
static int gl_vs_now = 0;
static void gl_vsync_apply(int v) {
    if (!gl_interval) return;
    typedef const char*(__stdcall* T_wgl_ext)(void);
    T_wgl_ext ext = (T_wgl_ext)gl_getproc("wglGetExtensionsStringEXT");
    const char* tv = getenv("TTT_VSYNC_TEAR");
    const char* es = ext ? ext() : nullptr;
    bool tear = v > 0 && (!tv || !*tv || atoi(tv) != 0) && es && strstr(es, "WGL_EXT_swap_control_tear");
    BOOL ok = gl_interval(tear ? -v : v);
    if (!ok && tear) { tear = false; gl_interval(v); }
    gl_vs_now = v;
    printf("gl: sincronia vertical %d%s\n", v, tear ? ", adaptativa (un cuadro tarde se muestra sin esperar)" : v > 0 ? ", fija" : "");
}
static void wgl_vsync(int v) { gl_vs_want = v; }   // applied by the thread that swaps
static void wgl_swap() {
    int v = gl_vs_want.exchange(-1);
    if (v >= 0 && v != gl_vs_now) gl_vsync_apply(v);
    SwapBuffers(gl_dc);
}

static bool wgl_init(HWND h) {
    gl_dll = LoadLibraryA("opengl32.dll");
    if (!gl_dll) { printf("gl: no encuentro opengl32.dll\n"); return false; }
    gl_getproc = (T_getproc)GetProcAddress(gl_dll, "wglGetProcAddress");
    T_wglCreate create = (T_wglCreate)GetProcAddress(gl_dll, "wglCreateContext");
    T_wglMakeCurrent activate = (T_wglMakeCurrent)GetProcAddress(gl_dll, "wglMakeCurrent");
    T_wglDelete clear_fb = (T_wglDelete)GetProcAddress(gl_dll, "wglDeleteContext");
    if (!gl_getproc || !create || !activate || !clear_fb) { printf("gl: opengl32.dll incompleta\n"); return false; }

    gl_dc = GetDC(h);
    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    int pf = ChoosePixelFormat(gl_dc, &pfd);
    if (!pf || !SetPixelFormat(gl_dc, pf, &pfd)) { printf("gl: sin formato de pixel\n"); return false; }

    HGLRC old = create(gl_dc);
    if (!old || !activate(gl_dc, old)) { printf("gl: no puedo crear el contexto inicial\n"); return false; }

    T_create_attribs create_attr = (T_create_attribs)gl_getproc("wglCreateContextAttribsARB");
    if (create_attr) {
        const int attr[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                            WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0};
        HGLRC created = create_attr(gl_dc, nullptr, attr);
        // shared contexts must be created now, while the main one is not current yet
        if (created) {
            int n = 0;
            for (int i = 0; i < GL_RESERVA; i++) { gl_pool[i] = create_attr(gl_dc, created, attr); if (gl_pool[i]) n++; }
            if (!n) printf("gl: sin contextos compartidos (error %lu)\n", (unsigned long)GetLastError());
            activate(nullptr, nullptr); clear_fb(old); activate(gl_dc, created); gl_rc = created;
        } else gl_rc = old;
    } else gl_rc = old;

    if (!gfx_load(gl_find)) return false;

    gl_interval = (T_swap_interval)gl_getproc("wglSwapIntervalEXT");
    if (gl_interval) { const char* e = getenv("TTT_VSYNC"); gl_vsync_apply(e ? atoi(e) : 0); }
    else printf("gl: sincronia vertical sin control (wglSwapIntervalEXT no disponible)\n");

    printf("gl: %s | %s | %s\n", (const char*)glGetString(GL_VENDOR),
           (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION));
    gl_create_attr = create_attr; gl_create_basic = create; gl_activate = activate;
    gl_main_thread = GetCurrentThreadId();
    gl_rc_thread = gl_rc;
    return true;
}

static bool wgl_here() {
    if (gl_rc_thread) return true;
    if (GetCurrentThreadId() == gl_main_thread) { gl_rc_thread = gl_rc; return true; }
    std::lock_guard<std::mutex> g(gl_mtx);
    for (int i = 0; i < GL_RESERVA; i++) {
        if (!gl_pool[i]) continue;
        HGLRC r = gl_pool[i];
        gl_pool[i] = nullptr;
        if (!gl_activate(gl_dc, r)) continue;
        gl_rc_thread = r;
        printf("gl: contexto compartido %d para el hilo %lu\n", i, (unsigned long)GetCurrentThreadId());
        return true;
    }
    if (!gl_pool_warned) { gl_pool_warned = true; printf("gl: no queda contexto compartido libre (error %lu)\n", (unsigned long)GetLastError()); }
    return false;
}

static HWND gl_second_w = nullptr;
static HDC gl_second_dc = nullptr;
static bool wgl_second_open(HWND h) {
    HDC dc = GetDC(h);
    PIXELFORMATDESCRIPTOR pfd;
    int pf = GetPixelFormat(gl_dc);
    if (!pf || !DescribePixelFormat(gl_dc, pf, sizeof(pfd), &pfd) || !SetPixelFormat(dc, pf, &pfd)) {
        printf("ventana: la segunda ventana no acepta el formato de pixel (error %lu)\n", (unsigned long)GetLastError());
        ReleaseDC(h, dc);
        return false;
    }
    gl_second_w = h; gl_second_dc = dc;
    return true;
}
static bool wgl_second_begin() { return gl_second_dc && gl_activate(gl_second_dc, gl_rc_thread); }
static void wgl_second_present() {
    SwapBuffers(gl_second_dc);
    gl_activate(gl_dc, gl_rc_thread);
}
static void wgl_second_close() {
    if (gl_second_dc) ReleaseDC(gl_second_w, gl_second_dc);
    gl_second_w = nullptr; gl_second_dc = nullptr;
}

static const GfxBackend GFX_OPENGL = {"opengl", wgl_init, wgl_here, wgl_swap, wgl_vsync, gl_find,
                                      wgl_second_open, wgl_second_begin, wgl_second_present, wgl_second_close};
