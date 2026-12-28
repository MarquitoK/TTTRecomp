// change to the ranked session and back: another process with the other mod set starts hidden and muted while this window shows the
// loading screen; when it reaches its menu it takes the place of this window and this process ends
// TTT_SWAP: window, event, ranked, mode (not ranked: 0 main menu, 1 Multiplayer, 2 rooms), partner, row, fullscreen, normal rectangle
static bool sw_hidden = false, sw_muted = false, sw_fail = false;
static volatile bool sw_req = false, sw_reveal = false;
static int sw_a[4] = {0, 0, 0, 0}, sw_full = 0;   // sw_a: ranked, mode, partner, row
static RECT sw_rc = {0, 0, 0, 0};
static HWND sw_old = nullptr;
static HANDLE sw_ev = nullptr;
static DWORD sw_t0 = 0, sw_on_t = 0, sw_on_max = 0;   // sw_on_t: the sound comes in; sw_on_max: at the latest
static bool sw_cut = false;

bool psp_swap_hidden() { return sw_hidden; }
bool psp_swap_cut() { bool r = sw_cut; sw_cut = false; return r; }
void psp_swap_sound_on() { if (sw_muted && !sw_hidden && !sw_req && !sw_on_t && sw_on_max) sw_on_t = GetTickCount() | 1; }
int psp_swap_gain() {
    if (!sw_muted) return 256;
    if (!sw_on_t && sw_on_max && (int)(GetTickCount() - sw_on_max) >= 0) sw_on_t = GetTickCount() | 1;
    if (!sw_on_t) return 0;
    int d = (int)(GetTickCount() - sw_on_t);
    if (d >= 400) { sw_muted = false; return 256; }
    return d < 0 ? 0 : d * 256 / 400;
}
bool psp_swap_failed() { return sw_fail; }
bool psp_swap_args(int* rank, int* mode, int* partner, int* row) {
    *rank = sw_a[0]; *mode = sw_a[1]; *partner = sw_a[2]; *row = sw_a[3];
    return sw_ev != nullptr;
}
void psp_swap_request(bool rank, int mode, int partner, int row) {
    if (sw_req || sw_hidden) return;
    sw_a[0] = rank; sw_a[1] = mode; sw_a[2] = partner; sw_a[3] = row;
    sw_req = true;
}
void psp_swap_ready() { sw_reveal = true; }

static void sw_boot() {
    const char* e = getenv("TTT_SWAP");
    if (!e || !*e) return;
    unsigned long long w = 0, ev = 0;
    long r[4] = {0, 0, 0, 0};
    int n = sscanf(e, "%llu,%llu,%d,%d,%d,%d,%d,%ld,%ld,%ld,%ld", &w, &ev, &sw_a[0], &sw_a[1], &sw_a[2], &sw_a[3], &sw_full, &r[0], &r[1], &r[2], &r[3]);
    SetEnvironmentVariableA("TTT_SWAP", nullptr);
    if (n != 11 || !IsWindow((HWND)(uintptr_t)w)) return;
    sw_old = (HWND)(uintptr_t)w; sw_ev = (HANDLE)(uintptr_t)ev;
    sw_rc = {r[0], r[1], r[2], r[3]};
    sw_hidden = sw_muted = true;
    sw_t0 = GetTickCount();
    printf("cambio: sesion %s, arranca oculta\n", sw_a[0] ? "clasificatoria" : "normal");
}

static void sw_place() {
    if (!sw_full && !IsIconic(sw_old) && !IsZoomed(sw_old)) GetWindowRect(sw_old, &sw_rc);
    if (sw_rc.right > sw_rc.left) SetWindowPos(ventana, nullptr, sw_rc.left, sw_rc.top, sw_rc.right - sw_rc.left, sw_rc.bottom - sw_rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void sw_show() {
    sw_reveal = false;
    if (!sw_hidden) return;
    bool alive = IsWindow(sw_old), icon = alive && IsIconic(sw_old), fore = !alive || GetForegroundWindow() == sw_old;
    sw_place();
    if (icon) ShowWindow(ventana, SW_SHOWMINNOACTIVE);
    else {
        if (sw_full) alternar_completa();   // it shows the window itself
        else if (alive && IsZoomed(sw_old)) ShowWindow(ventana, SW_SHOWMAXIMIZED);
        else ShowWindow(ventana, fore ? SW_SHOW : SW_SHOWNOACTIVATE);
        if (fore) SetForegroundWindow(ventana);
    }
    if (usar_gl) pintar_gl();
    sw_hidden = false; sw_cut = true;
    sw_on_max = GetTickCount() + (sw_a[0] || sw_a[1] ? 3000 : 250);   // Multiplayer: silent until its own music starts
    SetEvent(sw_ev);
    printf("cambio: sesion %s a la vista tras %.1f s\n", sw_a[0] ? "clasificatoria" : "normal", (GetTickCount() - sw_t0) / 1000.0);
    fflush(stdout);
}

static void wait_wheel(int w, int h);
static void sw_paint() {
    if (!usar_gl) return;
    RECT rc; GetClientRect(ventana, &rc);
    if (rc.right < 1 || rc.bottom < 1) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, rc.right, rc.bottom);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (ov_gl_begin(rc.right, rc.bottom)) {
        ov_fs = std::min(rc.right / 480.0f, rc.bottom / 272.0f);
        ov_fx = (rc.right - 480 * ov_fs) * 0.5f; ov_fy = (rc.bottom - 272 * ov_fs) * 0.5f;
        ov_txt(1, 1.0f, sw_a[0] ? ov_s("RANKED", "CLASIFICATORIA") : sw_a[1] ? ov_s("MULTIPLAYER", "MULTIJUGADOR") : ov_s("MAIN MENU", "MENÚ PRINCIPAL"), 90, 122, 300, 24, 1, 0xFFFFFF);
        glDisable(GL_BLEND);
        glUseProgram(0);
    }
    wait_wheel(rc.right, rc.bottom);
    gl_swap();
}

static bool sw_launch(PROCESS_INFORMATION* pi, HANDLE* ev) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    *ev = CreateEventA(&sa, TRUE, FALSE, nullptr);
    if (!*ev) return false;
    RECT r = antes_completa;
    if (!completa) { WINDOWPLACEMENT wp = {sizeof(wp)}; GetWindowPlacement(ventana, &wp); r = wp.rcNormalPosition; }
    char s[256];
    snprintf(s, sizeof(s), "%llu,%llu,%d,%d,%d,%d,%d,%ld,%ld,%ld,%ld", (unsigned long long)(uintptr_t)ventana, (unsigned long long)(uintptr_t)*ev, sw_a[0], sw_a[1], sw_a[2], sw_a[3],
             (int)completa, (long)r.left, (long)r.top, (long)r.right, (long)r.bottom);
    SetEnvironmentVariableA("TTT_SWAP", s);
    char was[8] = "";
    GetEnvironmentVariableA("TTT_RANKED_ENV", was, sizeof(was));
    SetEnvironmentVariableA("TTT_RANKED_ENV", sw_a[0] ? "1" : nullptr);
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    fflush(stdout);
    bool ok = CreateProcessA(nullptr, GetCommandLineA(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, pi) != 0;
    DWORD err = GetLastError();
    SetEnvironmentVariableA("TTT_SWAP", nullptr);
    SetEnvironmentVariableA("TTT_RANKED_ENV", *was ? was : nullptr);
    if (!ok) { printf("cambio: no se pudo lanzar la sesion nueva (error %lu)\n", err); CloseHandle(*ev); }
    return ok;
}

static void sw_run() {
    sw_req = false;
    PROCESS_INFORMATION pi;
    HANDLE ev = nullptr;
    printf("cambio: pide la sesion %s\n", sw_a[0] ? "clasificatoria (sin los mods no permitidos)" : "normal (con todos los mods)");
    if (!sw_launch(&pi, &ev)) { sw_fail = true; if (!sw_a[0]) restart_requested = true; return; }
    sw_muted = true; sw_on_t = sw_on_max = 0;
    pause_begin();
    DWORD t0 = GetTickCount(), done = 0;
    bool bad = false;
    while (abierta && !bad) {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { abierta = false; break; }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!abierta) break;
        if (!done && GetForegroundWindow() == ventana) AllowSetForegroundWindow(pi.dwProcessId);
        if (!done && WaitForSingleObject(ev, 0) == WAIT_OBJECT_0) done = GetTickCount() | 1;
        if (done && GetTickCount() - done > 300) break;
        if (!done && (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0 || GetTickCount() - t0 > 40000)) bad = true;
        sw_paint();
        Sleep(15);
    }
    if (!done) TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(ev);
    if (done) { ShowWindow(ventana, SW_HIDE); abierta = false; printf("cambio: sesion anterior cerrada\n"); return; }
    if (bad) { printf("cambio: la sesion nueva no llego al menu, sigue esta\n"); fflush(stdout); sw_fail = true; sw_muted = false; pause_end(); if (!sw_a[0]) restart_requested = true; }
}
