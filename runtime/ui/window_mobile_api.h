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
