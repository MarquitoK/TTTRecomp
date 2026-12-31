#pragma once
// Test tools of the phone: what the game's thread runs (samples of its own processor time), on which cores and at which speed
#if defined(__ANDROID__) || defined(TTT_LINUX)
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <map>
#include <sched.h>
#include <string>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#include <vector>

static const int PF_MAX = 1 << 16;
static uintptr_t* pf_pc = nullptr; static std::atomic<int> pf_n{0}; static std::atomic<int> pf_core[16]; static timer_t pf_timer; static bool pf_on = false;
static void pf_hit(int, siginfo_t*, void* u) {
    const int e = errno, i = pf_n.fetch_add(1, std::memory_order_relaxed); const ucontext_t* c = (const ucontext_t*)u;
#if defined(__aarch64__)
    if (i < PF_MAX) pf_pc[i] = (uintptr_t)c->uc_mcontext.pc;
#else
    if (i < PF_MAX) pf_pc[i] = (uintptr_t)c->uc_mcontext.gregs[REG_RIP];
#endif
    unsigned k = 0; if (!syscall(__NR_getcpu, &k, nullptr, nullptr)) pf_core[k & 15].fetch_add(1, std::memory_order_relaxed);
    errno = e;
}
// from the thread to look at
static void prof_start(int hz) {
    if (pf_on) return;
    if (!pf_pc) pf_pc = (uintptr_t*)calloc(PF_MAX, sizeof *pf_pc);
    pf_n = 0; for (auto& x : pf_core) x = 0;
    struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = pf_hit; a.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK; sigemptyset(&a.sa_mask); sigaction(SIGPROF, &a, nullptr);
    struct sigevent s; memset(&s, 0, sizeof s); s.sigev_notify = SIGEV_THREAD_ID; s.sigev_signo = SIGPROF;
#ifdef __ANDROID__
    s.sigev_notify_thread_id = gettid();
#else
    s._sigev_un._tid = (pid_t)syscall(SYS_gettid);
#endif
    if (timer_create(CLOCK_THREAD_CPUTIME_ID, &s, &pf_timer)) { printf("prof: sin temporizador (%d)\n", errno); return; }
    const long ns = 1000000000L / std::max(1, hz); struct itimerspec t = {{0, ns}, {0, ns}}; timer_settime(pf_timer, 0, &t, nullptr); pf_on = true;
}
// "library offset:samples ..." in steps of 32 bytes; the names are looked up on the PC with the library that keeps its symbols
static void prof_stop() {
    if (!pf_on) return;
    pf_on = false; timer_delete(pf_timer); const int n = std::min(pf_n.load(), PF_MAX);
    std::string c; for (int i = 0; i < 16; i++) if (pf_core[i]) c += " " + std::to_string(i) + ":" + std::to_string(pf_core[i].load());
    printf("prof: %d muestras, nucleos%s\n", n, c.c_str());
    std::map<std::string, std::map<uintptr_t, int>> m; std::map<uintptr_t, int> pg; std::vector<std::pair<std::string, uintptr_t>> lib;
    for (int i = 0; i < n; i++) {
        const uintptr_t p = pf_pc[i] >> 12; auto f = pg.find(p);
        if (f == pg.end()) { Dl_info d; const bool ok = dladdr((void*)pf_pc[i], &d) && d.dli_fname; const char* s = ok ? strrchr(d.dli_fname, '/') : nullptr; lib.push_back({ok ? (s ? s + 1 : d.dli_fname) : "?", ok ? (uintptr_t)d.dli_fbase : 0}); f = pg.emplace(p, (int)lib.size() - 1).first; }
        const auto& l = lib[f->second]; m[l.first][(pf_pc[i] - l.second) >> 5]++;
    }
    for (auto& l : m) {
        int t = 0; for (auto& x : l.second) t += x.second;
        printf("prof: = %s %d\n", l.first.c_str(), t);
        if (l.first.compare(0, 6, "libttt") && l.first.compare(0, 3, "ttt")) continue;
        std::string o; uintptr_t last = 0;
        for (auto& x : l.second) { char b[40]; snprintf(b, sizeof b, x.second > 1 ? " %lx:%d" : " %lx", (unsigned long)(x.first - last), x.second); last = x.first; o += b; if (o.size() > 340) { printf("prof: +%s\n", o.c_str()); o.clear(); } }
        if (!o.empty()) printf("prof: +%s\n", o.c_str());
    }
    fflush(stdout);
}
static long plat_num(const std::string& p) { long v = -1; if (FILE* f = fopen(p.c_str(), "r")) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); } return v; }
// the strong cores: by their capacity, or by their model where the system does not give it
static uint32_t plat_big_cores() {
    static uint32_t m = 0; if (m) return m;
    long c[32], mx = 0; int n = 0;
    for (; n < 32; n++) { c[n] = plat_num("/sys/devices/system/cpu/cpu" + std::to_string(n) + "/cpu_capacity"); if (c[n] < 0) break; mx = std::max(mx, c[n]); }
    if (n) for (int i = 0; i < n; i++) if (c[i] * 10 >= mx * 7) m |= 1u << i;
    if (!n) if (FILE* f = fopen("/proc/cpuinfo", "r")) {
        char l[256]; int k = -1; unsigned p;
        while (fgets(l, sizeof l, f)) { if (sscanf(l, "processor : %d", &k) == 1) continue; if (sscanf(l, "CPU part : %x", &p) == 1 && k >= 0 && k < 32 && p != 0xd03 && p != 0xd04 && p != 0xd05 && p != 0xd46 && p != 0xd80) m |= 1u << k; }
        fclose(f);
    }
    return m ? m : (m = 0xFFFFFFFFu);
}
static bool plat_cores(uint32_t mask) {   // of the calling thread; 0 = any
    cpu_set_t s; CPU_ZERO(&s); for (int i = 0; i < 32; i++) if (!mask || (mask >> i & 1)) CPU_SET(i, &s);
    return !sched_setaffinity(0, sizeof s, &s);
}
static std::string plat_speeds() {
    std::string o; for (int i = 0; i < 16; i++) { const long v = plat_num("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/scaling_cur_freq"); if (v < 0) break; o += (i ? " " : "") + std::to_string(v / 1000); }
    return o.empty() ? "?" : o;
}
#else
#include <string>
static void prof_start(int) {}
static void prof_stop() {}
static unsigned plat_big_cores() { return 0; }
static bool plat_cores(unsigned) { return false; }
static std::string plat_speeds() { return ""; }
#endif
