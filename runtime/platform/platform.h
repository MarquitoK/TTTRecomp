#pragma once

// What the port asks of the system it runs on. TTT_GL: this system draws with the port's graphics engine.
#include "platform/cpu.h"
#ifdef _WIN32
#include <windows.h>
#define TTT_GL 1
#else
#include <climits>
#include <unistd.h>
#define TTT_GL 1
#ifndef __stdcall
#define __stdcall
#endif
typedef void* HWND;
#define VK_F9 0x78
static inline short GetAsyncKeyState(int) { return 0; }
#endif
