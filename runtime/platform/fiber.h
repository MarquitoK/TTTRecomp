#pragma once

// Fibers outside Windows, with the names of its API: a user mode switch between stacks of one system thread.
#ifndef _WIN32
#include <cstddef>
#include <cstdint>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/resource.h>
#include <unistd.h>

#define WINAPI
#define FIBER_FLAG_FLOAT_SWITCH 1
#define THREAD_PRIORITY_ABOVE_NORMAL 1

struct PlatFiber { void* sp = nullptr; void* mem = nullptr; size_t size = 0; };
static thread_local PlatFiber* plat_fiber_now = nullptr;

extern "C" void plat_fiber_swap(void** from, void* to);
extern "C" void plat_fiber_enter();
#if defined(__aarch64__)
__asm__(R"(
.text
.p2align 4
.globl plat_fiber_swap
.hidden plat_fiber_swap
.type plat_fiber_swap, %function
plat_fiber_swap:
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mrs x9, fpcr
    str x9, [sp, #160]
    mov x9, sp
    str x9, [x0]
    mov sp, x1
    ldr x9, [sp, #160]
    msr fpcr, x9
    ldp d14, d15, [sp, #144]
    ldp d12, d13, [sp, #128]
    ldp d10, d11, [sp, #112]
    ldp d8, d9, [sp, #96]
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp, #0]
    add sp, sp, #176
    ret
.size plat_fiber_swap, .-plat_fiber_swap
.p2align 4
.globl plat_fiber_enter
.hidden plat_fiber_enter
.type plat_fiber_enter, %function
plat_fiber_enter:
    mov x0, x20
    blr x19
    brk #1
.size plat_fiber_enter, .-plat_fiber_enter
)");
#elif defined(__x86_64__)
__asm__(R"(
.text
.p2align 4
.globl plat_fiber_swap
.hidden plat_fiber_swap
.type plat_fiber_swap, @function
plat_fiber_swap:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.size plat_fiber_swap, .-plat_fiber_swap
.p2align 4
.globl plat_fiber_enter
.hidden plat_fiber_enter
.type plat_fiber_enter, @function
plat_fiber_enter:
    movq %r13, %rdi
    call *%r12
    ud2
.size plat_fiber_enter, .-plat_fiber_enter
)");
#else
#error "falta el cambio de fibra de este procesador"
#endif

static inline void* ConvertThreadToFiber(void*) { return plat_fiber_now = new PlatFiber(); }
static inline void SwitchToFiber(void* f) {
    PlatFiber *me = plat_fiber_now, *to = (PlatFiber*)f;
    if (me == to) return;
    plat_fiber_now = to;
    plat_fiber_swap(&me->sp, to->sp);
}
static inline void* CreateFiberEx(size_t, size_t size, int, void (*fn)(void*), void* arg) {
    const size_t guard = 65536;
    char* m = (char*)mmap(nullptr, size + guard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == (char*)MAP_FAILED) return nullptr;
    mprotect(m, guard, PROT_NONE);
    PlatFiber* f = new PlatFiber(); f->mem = m; f->size = size + guard;
    uint64_t* s = (uint64_t*)(m + size + guard - 256);
#if defined(__aarch64__)
    s[0] = (uint64_t)fn; s[1] = (uint64_t)arg; s[10] = 0; s[11] = (uint64_t)plat_fiber_enter;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(s[20]));
#else
    uint32_t cs = 0; uint16_t cw = 0; __asm__ __volatile__("stmxcsr %0\n\tfnstcw %1" : "=m"(cs), "=m"(cw));
    s[0] = (uint64_t)cs | (uint64_t)cw << 32; s[1] = s[2] = 0; s[3] = (uint64_t)arg; s[4] = (uint64_t)fn; s[5] = s[6] = 0; s[7] = (uint64_t)plat_fiber_enter;
#endif
    f->sp = s;
    return f;
}
static inline void DeleteFiber(void* p) { PlatFiber* f = (PlatFiber*)p; if (f->mem) munmap(f->mem, f->size); delete f; }

static inline unsigned long GetCurrentThreadId() { return (unsigned long)syscall(SYS_gettid); }
static inline int GetCurrentThread() { return 0; }
static inline int SetThreadPriority(int, int) { return !setpriority(PRIO_PROCESS, 0, -8); }
static inline unsigned long GetLastError() { return 0; }
#endif
