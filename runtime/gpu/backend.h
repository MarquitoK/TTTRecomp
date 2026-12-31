#pragma once
#include "gpu/gl.h"

// a graphics engine: owns the device and the window's image, and gives the functions of TTT_GL_FUNCS by name
struct GfxBackend {
    const char* id;                    // value of TTT_GFX
    bool (*init)(HWND);                // leaves nothing attached to the window when it fails
    bool (*here)();                    // makes the calling thread able to draw
    void (*swap)();
    void (*vsync)(int);
    void* (*proc)(const char*);
    bool (*second_open)(HWND);
    bool (*second_begin)();
    void (*second_present)();
    void (*second_close)();
    void (*swap_at)(int, double);      // null: no thread that shows the pictures
};

bool gfx_load(void* (*proc)(const char*));   // fills the function table; false if one is missing
