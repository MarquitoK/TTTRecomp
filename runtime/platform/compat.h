#pragma once

// The few names of the Windows API that shared files (controls, icons) use, for the other systems.
#ifndef _WIN32
#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <cwchar>
#include <mutex>

typedef int LONG; typedef uint32_t DWORD; typedef uint16_t WORD; typedef uint8_t BYTE; typedef int16_t SHORT; typedef unsigned UINT;
#ifndef WINAPI
#define WINAPI
#endif
typedef std::recursive_mutex CRITICAL_SECTION;
static inline void InitializeCriticalSection(CRITICAL_SECTION*) {}
static inline void EnterCriticalSection(CRITICAL_SECTION* c) { c->lock(); }
static inline void LeaveCriticalSection(CRITICAL_SECTION* c) { c->unlock(); }
static inline LONG InterlockedAdd(volatile LONG* p, LONG v) { return __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedAnd(volatile LONG* p, LONG v) { return __atomic_fetch_and(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchange(volatile LONG* p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedIncrement(volatile LONG* p) { return InterlockedAdd(p, 1); }
static inline uint64_t GetTickCount64() { return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static inline unsigned GetTickCount() { return (unsigned)GetTickCount64(); }

enum { VK_LBUTTON = 1, VK_RBUTTON = 2, VK_MBUTTON = 4, VK_XBUTTON1 = 5, VK_XBUTTON2 = 6, VK_BACK = 8, VK_TAB = 9, VK_RETURN = 13, VK_SHIFT = 16, VK_CONTROL = 17, VK_MENU = 18,
       VK_ESCAPE = 27, VK_SPACE = 32, VK_PRIOR = 33, VK_NEXT = 34, VK_END = 35, VK_HOME = 36, VK_LEFT = 37, VK_UP = 38, VK_RIGHT = 39, VK_DOWN = 40, VK_HELP = 47, VK_DIVIDE = 111,
       VK_F1 = 112, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F10 = 121, VK_F11, VK_F12, VK_NUMLOCK = 144,
       VK_LSHIFT = 160, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU };
#endif
