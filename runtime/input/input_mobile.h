#pragma once

// Devices of a phone in the shape of the four XInput slots: slot 0 the screen controls joined with the first controller, 1..3 the other controllers.
struct MobilePad { bool on = false; XiState s = {}; };
static MobilePad mb_pad[4]; static XiState mb_touch = {}; static bool mb_touch_on = true; static std::mutex mb_pad_mx;
static DWORD WINAPI mb_pad_get(DWORD i, XiState* o) {
    std::lock_guard<std::mutex> g(mb_pad_mx);
    if (i > 3 || !(mb_pad[i].on || (i == 0 && mb_touch_on))) return 1;
    *o = mb_pad[i].on ? mb_pad[i].s : XiState{};
    if (i == 0 && mb_touch_on) {
        o->buttons |= mb_touch.buttons; o->lt = std::max(o->lt, mb_touch.lt); o->rt = std::max(o->rt, mb_touch.rt);
        if (mb_touch.lx || mb_touch.ly) { o->lx = mb_touch.lx; o->ly = mb_touch.ly; }
        if (mb_touch.rx || mb_touch.ry) { o->rx = mb_touch.rx; o->ry = mb_touch.ry; }
    }
    return 0;
}
static void mb_pad_bits() { LONG b = 0; for (int i = 0; i < 4; i++) if (mb_pad[i].on || (i == 0 && mb_touch_on)) b |= 1 << i; InterlockedExchange(&xi_present, b); }
static void xi_init() { xi_loaded = true; xi_get = mb_pad_get; mb_pad_bits(); }
// slot -1: the controls of the screen; order of the buttons: up, down, left, right, Start, Select, L3, R3, L1, R1, -, -, A, B, X, Y
void mobile_pad(int slot, bool on, uint32_t buttons, float lt, float rt, float lx, float ly, float rx, float ry) {
    auto ax = [](float v) { return (SHORT)(std::max(-1.0f, std::min(1.0f, v)) * 32767.0f); };
    XiState s = {}; s.buttons = (WORD)buttons; s.lt = (BYTE)(std::min(1.0f, lt) * 255.0f); s.rt = (BYTE)(std::min(1.0f, rt) * 255.0f); s.lx = ax(lx); s.ly = ax(ly); s.rx = ax(rx); s.ry = ax(ry);
    { std::lock_guard<std::mutex> g(mb_pad_mx); if (slot < 0) { mb_touch = s; mb_touch_on = on; } else if (slot < 4) { mb_pad[slot].on = on; mb_pad[slot].s = s; } }
    mb_pad_bits();
}

// what the DirectInput part leaves for the rest of the file
struct DiDevice {}; struct DIJOYSTATE {};
static std::vector<DiDevice> di_list; static DIJOYSTATE di_state; static CRITICAL_SECTION input_cs; static HWND ventana = (HWND)1;
static void di_open(int) {}
static bool di_read() { return false; }
static bool di_sony() { return false; }
static void pad_from_di(const DIJOYSTATE&) {}
static HWND GetForegroundWindow() { return ventana; }
