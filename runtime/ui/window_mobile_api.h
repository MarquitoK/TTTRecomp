#pragma once
#include <cstdint>

// What the app of the phone tells the game
void mobile_pad(int slot, bool on, uint32_t buttons, float lt, float rt, float lx, float ly, float rx, float ry);   // input/input_mobile.h
void mobile_surface(void* window, int w, int h, int hz);        // null when it goes away
void mobile_language(int l);
void mobile_away(bool on);
void mobile_quit();
void mobile_end();                                              // the game ended: the app closes its screen before the process goes
void mobile_on_end(void (*f)());
void psp_sound_mute(bool on);
void mobile_rumble(void (*f)(float strong, float weak, int ms));
void gfx_window(void* window);

// Screen controls (input/touch.h, input/touch_state.h)
enum { TS_CLASH = 1, TS_REVENGE = 2, TS_PROMPT = 4, TS_WHEEL = 8, TS_WHEEL_OPEN = 0x10, TS_FOES = 0x20, TS_MATE = 0x40, TS_PD = 0x80, TS_PD_PANEL = 0x100, TS_CAM = 0x200, TS_VIEWER = 0x400, TS_TITLE = 0x800, TS_PADS = 0x1000, TS_PLAIN_TR = 0x2000, TS_LIVE = 0x4000, TS_COMBO = 0x8000 };
struct TouchState {
    int ctx = -1, phase = -1, flags = 0, lang = 0, n = 0, row[6] = {}, cost[6] = {}, lock[6] = {}; char name[6][64] = {};
    int nt = 0, tr[10] = {}, tcost[10] = {}, tok[10] = {}, tface[10] = {}; char tname[10][64] = {};   // transformations: action, cost, available, whose portrait
    float fit = 1;   // part of the width that a menu takes
    int ng = 0, g[24] = {}; float gr[24][4] = {};   // buttons pictured on the screen: what they do and where they are (0..1)
};
int mobile_action(const char* id);           // number of an action by its name in input.h, -1 if there is none
void mobile_touch(int code, float v);        // a finger holds it (v > 0) or leaves it
void mobile_look(float dx, float dy, float zoom);
void mobile_wheel(int d);
void mobile_tap(float x, float y);           // menus: a finger on an option (0..1)
bool mobile_face(int id, uint32_t* px, int n);   // square portrait of n x n
void mobile_state(TouchState* o);
