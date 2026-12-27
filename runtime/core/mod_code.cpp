// code mods: mods/<id>/Code/ main.lua (scripts), patches.txt (instructions and data of the EBOOT and overlays), main.o (C compiled for the PSP)
// everything enters through the gate every translated function has at its entry; patched functions and C run in cpu/interp.h
#include "psp.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <atomic>
#include <thread>
#include <chrono>
#include <algorithm>
#include <set>
extern "C" {
#include "third_party/lua/lua.h"
#include "third_party/lua/lauxlib.h"
#include "third_party/lua/lualib.h"
}

uint8_t psp_fn_on = 0;
uint32_t psp_alloc(uint32_t n);
int psp_fps60();
void psp_mod_code_list(std::vector<std::pair<std::string, std::string>>* out);   // active mods with Code/: id, folder; highest priority first
FILE* psp_fopen_u8(const std::string& path, const char* mode);

enum { MC_BEFORE, MC_REPLACE, MC_AFTER };
static const uint32_t MC_LO = 0x08800000u, MC_WORDS = 0x00300000u / 4;
static const size_t MC_MEM = 64u << 20;
static const uint32_t MC_ALLOC = 8u << 20;
static const int MC_LOGS = 2000, MC_DEEP = 32;

struct McMod;
struct McHook { McMod* m; int ref; bool off; uint32_t fn; };   // fn: C function, else ref = Lua function
struct McThread { lua_State* L = nullptr; int ref = 0, pool = 0, depth = 0; Ctx* cur = nullptr; };   // pool: one reusable context per nesting level
struct McMod {
    std::string id, dir;
    lua_State* L = nullptr;
    size_t used = 0;
    uint32_t guest = 0;
    int logs = 0;
    bool loading = false;
    std::unordered_map<int, McThread> th;
    std::vector<McHook> frame;
    std::map<std::string, uint32_t> syms;   // main.o
    InCode code;
};
struct McPoint { std::vector<McHook> k[3]; uint32_t dir = 0; int bank = 0; Fn self = nullptr; bool code = false; };   // code: patched, its body runs in the interpreter
struct McCtx { Ctx* c; uint32_t dir; Fn self; McPoint* p; int next; bool ran; };   // next: index of the replacement below the running one

static std::vector<McMod*> mc_mods, mc_old;   // mc_old: before a reload, kept because a game thread may still be inside them
static std::unordered_map<uint64_t, McPoint*> mc_points;
static std::vector<std::pair<uint32_t, uint32_t>> mc_undo;   // data words of the EBOOT as they were
static uint32_t mc_bits[MC_WORDS / 32 + 1];
static uint32_t mc_skip = 0;
static void mc_original(McPoint* p, Ctx& c, uint32_t dir, Fn self);
static void mc_c(McHook& h, Ctx& c);
static const char MC_META = 0;

static std::atomic<lua_State*> mc_run_l{nullptr};
static std::atomic<uint32_t> mc_serial{0};
static uint32_t mc_kill = 0;
struct McIn {   // a script is running: the watcher counts from here
    lua_State* was;
    McIn(lua_State* l) { was = mc_run_l.load(std::memory_order_relaxed); mc_serial.fetch_add(1, std::memory_order_relaxed); mc_run_l.store(l, std::memory_order_release); }
    ~McIn() { mc_serial.fetch_add(1, std::memory_order_relaxed); mc_run_l.store(was, std::memory_order_release); }
};
static void mc_stop(lua_State* L, lua_Debug*) {
    lua_sethook(L, nullptr, 0, 0);
    if (mc_kill == mc_serial.load()) luaL_error(L, "stopped: the script ran for more than 2 seconds");
}
static void mc_watch() {
    uint32_t last = 0;
    int n = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        lua_State* l = mc_run_l.load(std::memory_order_acquire);
        uint32_t s = mc_serial.load();
        if (!l || s != last) { last = s; n = 0; continue; }
        if (++n == 8) { mc_kill = s; lua_sethook(l, mc_stop, LUA_MASKCOUNT, 1); }
    }
}

static McMod* mc_of(lua_State* L) { return *(McMod**)lua_getextraspace(L); }

static void* mc_lalloc(void* ud, void* p, size_t osz, size_t nsz) {
    McMod* m = (McMod*)ud;
    size_t o = p ? osz : 0;
    if (!nsz) { free(p); m->used -= o; return nullptr; }
    if (nsz > o && m->used + nsz - o > MC_MEM) return nullptr;
    void* q = realloc(p, nsz);
    if (q) m->used += nsz - o;
    return q;
}

static void mc_say(McMod* m, const char* s) {
    if (m->logs > MC_LOGS) return;
    if (m->logs++ == MC_LOGS) { printf("code: %s: log limit reached\n", m->id.c_str()); return; }
    printf("code: %s: %s\n", m->id.c_str(), s);
}

// ---------------- registers ----------------
static const char* MC_GPR[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
                                 "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
static int mc_reg(const char* s) {   // 0..31 gpr, 32..63 fpr
    if (!s || !s[0] || !s[1]) return -1;
    if (s[0] == 'f' && s[1] >= '0' && s[1] <= '9') { int n = atoi(s + 1); return n < 32 && (n < 10 ? !s[2] : s[2] && !s[3]) ? 32 + n : -1; }
    for (int i = 0; i < 32; i++) if (!strcmp(s, MC_GPR[i])) return i;
    return -1;
}
static McCtx* mc_ctx(lua_State* L) {
    McCtx* x = (McCtx*)lua_touserdata(L, 1);
    if (!x || !lua_getmetatable(L, 1)) luaL_error(L, "expected the context of the hook");
    lua_rawgetp(L, LUA_REGISTRYINDEX, &MC_META);
    if (!lua_rawequal(L, -1, -2)) luaL_error(L, "expected the context of the hook");
    lua_pop(L, 2);
    if (!x->c) luaL_error(L, "the context is only valid while its hook runs");
    return x;
}
static uint32_t mc_u32(lua_State* L, int i) { return (uint32_t)luaL_checkinteger(L, i); }

static bool mc_call(McHook& h, Ctx* c, uint32_t dir, Fn self, McPoint* p, int next, const uint32_t* a, bool ret, bool* ran);

// the replacement i or the first one below it that works, else the game's function
static void mc_body(McPoint* p, int i, Ctx& c, uint32_t dir, Fn self) {
    std::vector<McHook>& v = p->k[MC_REPLACE];
    for (; i >= 0; i--) {
        if (v[i].off) continue;
        if (v[i].fn) { mc_c(v[i], c); return; }
        Ctx keep = c;
        uint32_t a[4] = {c.r[4], c.r[5], c.r[6], c.r[7]};
        bool ran = false;
        if (mc_call(v[i], &c, dir, self, p, i - 1, a, true, &ran) || ran) return;
        c = keep;
    }
    mc_original(p, c, dir, self);
}
static int l_orig(lua_State* L) {   // c:orig(): the replacement below, else the game's function with the registers as they are
    McCtx* x = mc_ctx(L);
    if (!x->self) return luaL_error(L, "orig() only works inside replace");
    Ctx& c = *x->c;
    x->ran = true;
    { McIn in(nullptr); mc_body(x->p, x->next, c, x->dir, x->self); }
    lua_pushinteger(L, c.r[2]);
    lua_pushnumber(L, c.f[0].f);
    return 2;
}
static int l_cindex(lua_State* L) {
    McCtx* x = mc_ctx(L);
    const char* s = luaL_checkstring(L, 2);
    if (!strcmp(s, "orig")) { lua_pushcfunction(L, l_orig); return 1; }
    int r = mc_reg(s);
    if (r < 0) return luaL_error(L, "unknown register '%s'", s);
    if (r < 32) lua_pushinteger(L, x->c->r[r]); else lua_pushnumber(L, x->c->f[r - 32].f);
    return 1;
}
static int l_cnewindex(lua_State* L) {
    McCtx* x = mc_ctx(L);
    const char* s = luaL_checkstring(L, 2);
    int r = mc_reg(s);
    if (r < 0) return luaL_error(L, "unknown register '%s'", s);
    if (r == 0 || r == 29 || r == 31 || r == 28) return luaL_error(L, "register '%s' is read only", s);
    if (r < 32) x->c->r[r] = mc_u32(L, 3); else x->c->f[r - 32].f = (float)luaL_checknumber(L, 3);
    return 0;
}

// ---------------- threads ----------------
static McThread& mc_thread(McMod* m) {
    int id = psp_thread_current();
    auto it = m->th.find(id);
    if (it != m->th.end()) return it->second;
    for (auto k = m->th.begin(); k != m->th.end();)   // finished game threads never come back
        if (k->first >= 0 && psp_thread_state(k->first) == 3) { luaL_unref(m->L, LUA_REGISTRYINDEX, k->second.ref); luaL_unref(m->L, LUA_REGISTRYINDEX, k->second.pool); k = m->th.erase(k); } else ++k;
    McThread& t = m->th[id];
    t.L = lua_newthread(m->L);
    t.ref = luaL_ref(m->L, LUA_REGISTRYINDEX);
    lua_newtable(m->L);
    t.pool = luaL_ref(m->L, LUA_REGISTRYINDEX);
    return t;
}
static int mc_trace(lua_State* L) {
    const char* s = lua_tostring(L, 1);
    luaL_traceback(L, L, s ? s : "error", 1);
    return 1;
}
static Ctx* mc_frame_ctx = nullptr;
static bool mc_call(McHook& h, Ctx* c, uint32_t dir, Fn self, McPoint* p, int next, const uint32_t* a, bool ret, bool* ran) {
    McMod* m = h.m;
    McThread& t = mc_thread(m);
    lua_State* L = t.L;
    if (t.depth >= MC_DEEP || !lua_checkstack(L, 16)) {
        h.off = true;
        mc_say(m, "hook turned off: too many nested calls");
        return false;
    }
    int top = lua_gettop(L);
    t.depth++;
    Ctx* was = t.cur;
    t.cur = c ? c : mc_frame_ctx;
    lua_pushcfunction(L, mc_trace);
    lua_rawgeti(L, LUA_REGISTRYINDEX, h.ref);
    McCtx* x = nullptr;
    int n = 0;
    if (c) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, t.pool);
        if (lua_rawgeti(L, -1, t.depth) != LUA_TUSERDATA) {
            lua_pop(L, 1);
            lua_newuserdatauv(L, sizeof(McCtx), 0);
            lua_rawgetp(L, LUA_REGISTRYINDEX, &MC_META);
            lua_setmetatable(L, -2);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, t.depth);
        }
        lua_remove(L, -2);
        x = (McCtx*)lua_touserdata(L, -1);
        *x = McCtx{c, dir, self, p, next, false};
        n = 1;
        for (int i = 0; a && i < 4; i++, n++) lua_pushinteger(L, a[i]);
    }
    int r;
    { McIn in(L); r = lua_pcall(L, n, 1, top + 1); }
    if (x) { x->c = nullptr; if (ran) *ran = x->ran; }
    if (r != LUA_OK) {
        const char* s = lua_tostring(L, -1);
        char b[64] = "frame";
        if (dir) snprintf(b, sizeof b, "0x%08X", dir);
        printf("code: %s: hook %s turned off: %s\n", m->id.c_str(), b, s ? s : "error");
        fflush(stdout);
        h.off = true;
    } else if (ret && c) {
        if (lua_isinteger(L, -1)) c->r[2] = (uint32_t)lua_tointeger(L, -1);
        else if (lua_type(L, -1) == LUA_TNUMBER) c->f[0].f = (float)lua_tonumber(L, -1);
        else if (lua_isboolean(L, -1)) c->r[2] = (uint32_t)lua_toboolean(L, -1);
    }
    lua_settop(L, top);
    t.depth--;
    t.cur = was;
    return r == LUA_OK;
}

// ---------------- gate ----------------
static bool mc_run(uint32_t dir, Ctx& c, Fn self) {
    if (mc_skip == dir) { mc_skip = 0; return false; }
    int b = dir >= PSP_BANK_VA && dir < PSP_BANK_END ? psp_bank_current() : 0;
    auto it = mc_points.find((uint64_t)(uint32_t)b << 32 | dir);
    if (it == mc_points.end()) return false;
    McPoint* p = it->second;
    p->self = self;
    uint32_t a[4] = {c.r[4], c.r[5], c.r[6], c.r[7]};
    for (McHook& h : p->k[MC_BEFORE]) {
        if (h.off) continue;
        if (h.fn) { Ctx t = c; mc_c(h, t); } else mc_call(h, &c, dir, nullptr, p, -1, a, false, nullptr);
    }
    mc_body(p, (int)p->k[MC_REPLACE].size() - 1, c, dir, self);
    for (McHook& h : p->k[MC_AFTER]) {
        if (h.off) continue;
        if (h.fn) { Ctx t = c; memcpy(&t.r[4], a, sizeof a); t.r[8] = c.r[2]; mc_c(h, t); }   // the result goes as fifth argument
        else mc_call(h, &c, dir, nullptr, p, -1, a, true, nullptr);
    }
    return true;
}
bool psp_fn_enter(uint32_t dir, Ctx& c, Fn self) {
    if (psp_fn_on & 1) psp_fn_count_slow(dir, c.r[31]);
    if (!(psp_fn_on & 2)) return false;
    uint32_t i = (dir - MC_LO) >> 2;
    if (i >= MC_WORDS || !(mc_bits[i >> 5] >> (i & 31) & 1u)) return false;
    return mc_run(dir, c, self);
}

// ---------------- library ----------------
static uint32_t mc_addr(lua_State* L, int i, uint32_t n) {
    lua_Integer v = luaL_checkinteger(L, i);
    uint32_t a = (uint32_t)v & psp_mem_mask;
    if (a < 0x00100000u || (uint64_t)a + n > (uint64_t)psp_mem_mask + 1) { char s[32]; snprintf(s, sizeof s, "0x%08llX", (unsigned long long)v); luaL_error(L, "bad address %s", s); }
    return a;
}
template <int N, bool SIGNED> static int l_mem(lua_State* L) {   // mem.u32(addr) reads, mem.u32(addr, value) writes
    uint32_t a = mc_addr(L, 1, N);
    if (N > 1 && (a & (N - 1))) { char s[16]; snprintf(s, sizeof s, "0x%08X", a); return luaL_error(L, "address %s is not aligned to %d", s, N); }
    if (lua_gettop(L) >= 2) {
        uint32_t v = (uint32_t)luaL_checkinteger(L, 2);
        if (N == 1) psp_s8(a, v); else if (N == 2) psp_s16(a, v); else psp_s32(a, v);
        return 0;
    }
    uint32_t v = N == 1 ? psp_l8(a) : N == 2 ? psp_l16(a) : psp_l32(a);
    lua_pushinteger(L, !SIGNED ? (lua_Integer)v : N == 1 ? (lua_Integer)(int8_t)v : N == 2 ? (lua_Integer)(int16_t)v : (lua_Integer)(int32_t)v);
    return 1;
}
static int l_f32(lua_State* L) {
    uint32_t a = mc_addr(L, 1, 4);
    FReg f;
    if (lua_gettop(L) >= 2) { f.f = (float)luaL_checknumber(L, 2); psp_s32(a, f.u); return 0; }
    f.u = psp_l32(a);
    lua_pushnumber(L, f.f);
    return 1;
}
static int l_str(lua_State* L) {   // mem.str(addr [, max]): text up to its zero
    uint32_t a = mc_addr(L, 1, 1), n = 0, cap = (uint32_t)std::min<lua_Integer>(std::max<lua_Integer>(luaL_optinteger(L, 2, 256), 0), 65536);
    while (n < cap && a + n <= psp_mem_mask && psp_l8(a + n)) n++;
    lua_pushlstring(L, (const char*)psp_p(a), n);
    return 1;
}
static int l_bytes(lua_State* L) {   // mem.bytes(addr, n) reads, mem.bytes(addr, string) writes
    if (lua_type(L, 2) == LUA_TSTRING) {
        size_t n;
        const char* s = lua_tolstring(L, 2, &n);
        uint32_t a = mc_addr(L, 1, (uint32_t)std::min<size_t>(n, 0x20000000u));
        memcpy(psp_p(a), s, n);
        return 0;
    }
    lua_Integer n = luaL_checkinteger(L, 2);
    luaL_argcheck(L, n >= 0 && n <= (16 << 20), 2, "size out of range");
    uint32_t a = mc_addr(L, 1, (uint32_t)n);
    lua_pushlstring(L, (const char*)psp_p(a), (size_t)n);
    return 1;
}
static uint32_t mc_alloc(McMod* m, uint64_t n) {   // memory for the mod, zeroed, never freed; 0 over the limit
    if (!n || n > MC_ALLOC - m->guest) return 0;
    uint32_t z = ((uint32_t)n + 15) & ~15u, a = psp_alloc(z);
    if (!a) return 0;
    m->guest += z;
    memset(psp_p(a), 0, z);
    return a;
}
static int l_alloc(lua_State* L) {
    lua_Integer n = luaL_checkinteger(L, 1);
    uint32_t a = n > 0 ? mc_alloc(mc_of(L), (uint64_t)n) : 0;
    if (!a) return luaL_error(L, "no memory for %d bytes (a mod can use up to 8 MB)", (int)n);
    lua_pushinteger(L, a);
    return 1;
}
static int l_log(lua_State* L) {
    int n = lua_gettop(L);
    std::string s;
    for (int i = 1; i <= n; i++) { size_t k; const char* t = luaL_tolstring(L, i, &k); if (i > 1) s += ' '; s.append(t, k); lua_pop(L, 1); }
    mc_say(mc_of(L), s.c_str());
    return 0;
}
static uint32_t mc_fighter(uint32_t i);
static bool mc_ours(uint32_t dir) {
    for (McMod* m : mc_mods) if (dir >= m->code.lo && dir < m->code.hi) return true;
    return false;
}
static int l_call(lua_State* L) {   // call(addr, ...): integers in a0-a3 t0-t3, floats in f12-f19; returns v0, f0
    uint32_t dir = (uint32_t)luaL_checkinteger(L, 1);
    if (!psp_resolve(dir) && !mc_ours(dir)) return luaL_error(L, "there is no function at that address (or its overlay is not loaded)");
    auto it = mc_of(L)->th.find(psp_thread_current());
    Ctx* b = it == mc_of(L)->th.end() ? nullptr : it->second.cur;   // the innermost hook's: its stack pointer is the live one
    if (!b) return luaL_error(L, "call() can't be used while the script loads");
    Ctx c = *b;
    int g = 0, f = 0, n = lua_gettop(L);
    for (int i = 2; i <= n; i++) {
        if (lua_isinteger(L, i)) { if (g > 7) return luaL_error(L, "up to 8 integers"); c.r[4 + g++] = (uint32_t)lua_tointeger(L, i); }
        else if (lua_type(L, i) == LUA_TNUMBER) { if (f > 7) return luaL_error(L, "up to 8 floats"); c.f[12 + f++].f = (float)lua_tonumber(L, i); }
        else if (lua_isboolean(L, i)) { if (g > 7) return luaL_error(L, "up to 8 integers"); c.r[4 + g++] = (uint32_t)lua_toboolean(L, i); }
        else return luaL_argerror(L, i, "number or boolean expected");
    }
    c.r[31] = 0;
    { McIn in(nullptr); psp_call(c, dir); }
    lua_pushinteger(L, c.r[2]);
    lua_pushnumber(L, c.f[0].f);
    return 2;
}
static int mc_bank(const char* s, size_t n) {
    for (int i = 1; i < BANKS_N; i++) if (strlen(BANKS[i].nombre) == n && !strncmp(BANKS[i].nombre, s, n)) return i;
    return 0;
}
static McPoint* mc_point(uint32_t dir, int b) {
    McPoint*& p = mc_points[(uint64_t)(uint32_t)b << 32 | dir];
    if (!p) { p = new McPoint; p->dir = dir; p->bank = b; }
    uint32_t i = (dir - MC_LO) >> 2;
    mc_bits[i >> 5] |= 1u << (i & 31);
    return p;
}
static McPoint* mc_find(uint32_t dir, const std::string& ov, std::string& err) {   // the point of a function, or why it is not one
    int b = 0;
    if (dir >= PSP_BANK_VA && dir < PSP_BANK_END) {
        b = mc_bank(ov.data(), ov.size());
        if (!b) {
            err = "that address belongs to the overlays, their name is needed:";
            for (int i = 1; i < BANKS_N; i++) err += std::string(" ") + BANKS[i].nombre;
            return nullptr;
        }
    }
    const Bank& k = BANKS[b];
    const Entry* e = std::lower_bound(k.tab, k.tab + k.n, dir, [](const Entry& x, uint32_t d) { return x.dir < d; });
    if (e != k.tab + k.n && e->dir == dir) return mc_point(dir, b);
    char s[128];
    snprintf(s, sizeof s, "0x%08X is not the start of a function", dir);
    err = s;
    if (e != k.tab) { snprintf(s, sizeof s, " (the one before starts at 0x%08X)", (e - 1)->dir); err += s; }
    return nullptr;
}
template <int K> static int l_hook(lua_State* L) {   // before / replace / after (addr, fn [, overlay])
    McMod* m = mc_of(L);
    if (!m->loading) return luaL_error(L, "hooks can only be set while main.lua loads");
    uint32_t dir = (uint32_t)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    McPoint* p;
    {
        std::string err;
        p = mc_find(dir, luaL_optstring(L, 3, ""), err);
        if (!p) lua_pushstring(L, err.c_str());
    }
    if (!p) return luaL_error(L, "%s", lua_tostring(L, -1));
    lua_pushvalue(L, 2);
    p->k[K].push_back({m, luaL_ref(L, LUA_REGISTRYINDEX), false, 0});
    return 0;
}
static int l_sym(lua_State* L) {   // sym(name): address of a function or variable of the mod's main.o
    auto& t = mc_of(L)->syms;
    auto it = t.find(luaL_checkstring(L, 1));
    if (it == t.end()) return luaL_error(L, "main.o has no symbol '%s'", lua_tostring(L, 1));
    lua_pushinteger(L, it->second);
    return 1;
}
static int l_frame(lua_State* L) {
    McMod* m = mc_of(L);
    if (!m->loading) return luaL_error(L, "hooks can only be set while main.lua loads");
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_pushvalue(L, 1);
    m->frame.push_back({m, luaL_ref(L, LUA_REGISTRYINDEX), false, 0});
    return 0;
}
static int l_fighter(lua_State* L) {   // game.fighter(i): address of the fighter 0..3 on the field, or nil
    uint32_t f = mc_fighter((uint32_t)luaL_checkinteger(L, 1));
    if (!f) return 0;
    lua_pushinteger(L, f);
    return 1;
}
static uint32_t mc_fighter(uint32_t i) {
    uint32_t t = psp_l32(0x08A7DBC8u), pm = psp_l32(0x08A7D880u);
    auto ok = [](uint32_t a) { return a >= 0x08800000u && a < 0x10000000u; };
    if (!ok(t) || !ok(pm) || i >= std::min(psp_l32(t), 4u)) return 0;
    uint32_t f = psp_l32(t + 4) + 0x1A90u * i;
    return ok(f) && psp_l32(f + 0xC) ? f : 0;
}
static int l_mode(lua_State* L) { lua_pushinteger(L, psp_l32(0x08B48A28u)); return 1; }
static int l_fps(lua_State* L) { lua_pushinteger(L, psp_fps60() ? 60 : 30); return 1; }

static bool mc_file(const std::string& path, std::string& s) {
    FILE* f = psp_fopen_u8(path, "rb");
    if (!f) return false;
    char b[8192];
    for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) s.append(b, n);
    fclose(f);
    if (!s.compare(0, 3, "\xEF\xBB\xBF")) s.erase(0, 3);
    return true;
}
static int mc_load(lua_State* L, McMod* m, const std::string& rel) {
    std::string s;
    if (!mc_file(m->dir + "/" + rel, s)) { lua_pushfstring(L, "%s not found in Code/", rel.c_str()); return LUA_ERRFILE; }
    return luaL_loadbufferx(L, s.data(), s.size(), ("@" + rel).c_str(), "t");
}
static int l_require(lua_State* L) {   // require("lib.util") = Code/lib/util.lua, run once
    McMod* m = mc_of(L);
    if (!m->loading) return luaL_error(L, "require only works while main.lua loads");
    std::string n = luaL_checkstring(L, 1);
    if (n.empty()) return luaL_error(L, "bad module name");
    for (char& ch : n) {
        if (ch == '.') ch = '/';
        else if (!isalnum((unsigned char)ch) && ch != '_' && ch != '-') return luaL_error(L, "bad module name");
    }
    luaL_getsubtable(L, LUA_REGISTRYINDEX, "code.modules");
    if (lua_getfield(L, -1, n.c_str()) != LUA_TNIL) return 1;
    lua_pop(L, 1);
    if (mc_load(L, m, n + ".lua") != LUA_OK) return lua_error(L);
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushboolean(L, 1); }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, n.c_str());
    return 1;
}

static int mc_open(lua_State* L) {
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    for (const char* n : {"dofile", "loadfile", "load", "collectgarbage", "warn"}) { lua_pushnil(L); lua_setglobal(L, n); }
    static const luaL_Reg G[] = {{"before", l_hook<MC_BEFORE>}, {"replace", l_hook<MC_REPLACE>}, {"after", l_hook<MC_AFTER>}, {"frame", l_frame}, {"call", l_call},
                                 {"alloc", l_alloc}, {"sym", l_sym}, {"log", l_log}, {"print", l_log}, {"require", l_require}, {nullptr, nullptr}};
    for (const luaL_Reg* r = G; r->name; r++) lua_register(L, r->name, r->func);
    static const luaL_Reg M[] = {{"u8", l_mem<1, false>}, {"u16", l_mem<2, false>}, {"u32", l_mem<4, false>}, {"s8", l_mem<1, true>}, {"s16", l_mem<2, true>}, {"s32", l_mem<4, true>},
                                 {"f32", l_f32}, {"str", l_str}, {"bytes", l_bytes}, {nullptr, nullptr}};
    luaL_newlib(L, M);
    lua_setglobal(L, "mem");
    static const luaL_Reg A[] = {{"fighter", l_fighter}, {"mode", l_mode}, {"fps", l_fps}, {nullptr, nullptr}};
    luaL_newlib(L, A);
    lua_setglobal(L, "game");
    lua_newtable(L);
    lua_pushcfunction(L, l_cindex); lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, l_cnewindex); lua_setfield(L, -2, "__newindex");
    lua_pushboolean(L, 0); lua_setfield(L, -2, "__metatable");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &MC_META);
    return 0;
}
static void mc_drop(McMod* m) {   // the mod stays in memory, without hooks
    for (auto& e : mc_points) for (auto& v : e.second->k) v.erase(std::remove_if(v.begin(), v.end(), [&](const McHook& h) { return h.m == m; }), v.end());
}


// ---------------- instruction patches ----------------
extern const uint32_t GAME_SITES[][2];
extern const int GAME_SITES_N;
extern const uint32_t GAME_ONLY30[];
extern const int GAME_ONLY30_N;
struct McImg {   // a program image as the translator read it: [0] 60 fps, [1] 30 fps
    std::vector<uint32_t> w[2], orig[2];
    std::vector<uint8_t> site;
    uint32_t lo = 0, hi = 0, xlo = 0, xhi = 0;   // x: executable part
    bool ok = false;
};
static std::string mc_game;   // folder of EBOOT.OLD
static McImg mc_img[16];
static bool mc_elf(const std::string& path, std::vector<uint32_t>& w, McImg& g, bool first) {
    FILE* f = psp_fopen_u8(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t b[65536];
    for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) d.insert(d.end(), b, b + n);
    fclose(f);
    auto u32 = [&](size_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    auto u16 = [&](size_t o) { uint16_t v = 0; if (o + 2 <= d.size()) memcpy(&v, &d[o], 2); return v; };
    if (d.size() < 52 || memcmp(&d[0], "\x7F" "ELF", 4)) return false;
    uint32_t ph = u32(0x1C), sh = u32(0x20);
    int np = u16(0x2C), ns = u16(0x30);
    if (first) {
        g.lo = ~0u; g.hi = 0; g.xlo = ~0u; g.xhi = 0;
        for (int i = 0; i < np; i++) if (u32(ph + 32 * i) == 1 && u32(ph + 32 * i + 16)) { uint32_t a = u32(ph + 32 * i + 8); g.lo = std::min(g.lo, a); g.hi = std::max(g.hi, (a + u32(ph + 32 * i + 16) + 3) & ~3u); }
        if (g.lo >= g.hi || g.hi - g.lo > (16u << 20)) return false;
        for (int i = 0; i < ns; i++) if (u32(sh + 40 * i + 4) == 1 && u32(sh + 40 * i + 8) & 4 && u32(sh + 40 * i + 20)) { uint32_t a = u32(sh + 40 * i + 12); g.xlo = std::min(g.xlo, a); g.xhi = std::max(g.xhi, a + u32(sh + 40 * i + 20)); }
        if (g.xlo >= g.xhi) { g.xlo = g.lo; g.xhi = g.hi; }
    }
    w.assign((g.hi - g.lo) / 4, 0);
    for (int i = 0; i < np; i++) {
        uint32_t a = u32(ph + 32 * i + 8), o = u32(ph + 32 * i + 4), n = u32(ph + 32 * i + 16);
        if (u32(ph + 32 * i) == 1 && n && a >= g.lo && (uint64_t)a + n <= g.hi && (uint64_t)o + n <= d.size()) memcpy((uint8_t*)w.data() + (a - g.lo), &d[o], n);
    }
    return true;
}
static McImg* mc_image(int b) {
    if (b < 0 || b >= 16 || b >= BANKS_N) return nullptr;
    McImg& g = mc_img[b];
    if (g.ok) return &g;
    std::string p = b ? mc_game + "/overlays/" + BANKS[b].nombre + ".elf" : mc_game + "/EBOOT.OLD";
    if (!mc_elf(p, g.w[0], g, true)) return nullptr;
    if (!mc_elf(p + ".60", g.w[1], g, false)) g.w[1] = g.w[0];
    g.orig[0] = g.w[0]; g.orig[1] = g.w[1];
    g.site.assign(g.w[0].size(), 0);
    for (int i = 0; i < GAME_SITES_N; i++) {
        uint32_t a = GAME_SITES[i][0], k = GAME_SITES[i][1];
        if (a >= g.lo && a < g.hi && !(b && k == IN_HALF)) g.site[(a - g.lo) >> 2] |= (uint8_t)k;
    }
    g.ok = true;
    return &g;
}
static InCode mc_view(const McImg& g, int b, uint32_t dir) {
    int k = psp_fps60() ? 0 : 1;
    for (int i = 0; i < GAME_ONLY30_N && !b; i++) if (GAME_ONLY30[i] == dir) k = 1;
    InCode v;
    v.w = g.w[k].data(); v.site = g.site.data(); v.lo = g.lo; v.hi = g.hi; v.st = !b;
    return v;
}
static void mc_original(McPoint* p, Ctx& c, uint32_t dir, Fn self) {
    if (p->code) { in_run(c, dir, mc_view(mc_img[p->bank], p->bank, dir)); return; }
    mc_skip = dir;
    self(c);
}
struct McPatch { int bank; uint32_t a, was, now; int fps; int line; };
struct McData { int bank; uint32_t a, was, now; };
static std::vector<McData> mc_data;   // overlay words that are not code: written once the overlay is in memory

// functions whose instructions include any of the marked words
static void mc_owners(int b, const McImg& g, const std::vector<uint8_t>& mark, std::vector<uint8_t>& done, std::set<uint32_t>& out) {
    const Bank& k = BANKS[b];
    std::vector<uint32_t> seen(g.site.size(), 0), todo;
    for (int v = 0; v < 2; v++)
        for (int i = 0; i < k.n; i++) {
            uint32_t id = (uint32_t)(v * k.n + i + 1);
            todo.assign(1, k.tab[i].dir);
            while (!todo.empty()) {
                uint32_t pc = todo.back(); todo.pop_back();
                for (; pc >= g.xlo && pc < g.xhi && seen[(pc - g.lo) >> 2] != id; pc += 4) {
                    uint32_t x = (pc - g.lo) >> 2, w = g.orig[v][x], op = w >> 26, rt = (w >> 16) & 31, rs = (w >> 21) & 31;
                    seen[x] = id;
                    if (mark[x]) { out.insert(k.tab[i].dir); done[x] = 1; }
                    bool br = (op >= 4 && op <= 7) || (op >= 0x14 && op <= 0x17) || (op == 1 && !(rt & 0xC)) || ((op == 0x11 || op == 0x12) && rs == 8);
                    bool end = op == 2 || (!op && (w & 63) == 8);
                    if (br) todo.push_back(pc + 4 + ((uint32_t)(int32_t)(int16_t)w << 2));
                    if (op == 2) todo.push_back(((pc + 4) & 0xF0000000u) | (w & 0x3FFFFFFu) << 2);
                    if (end) {
                        if (x + 1 < seen.size()) { seen[x + 1] = id; if (mark[x + 1]) { out.insert(k.tab[i].dir); done[x + 1] = 1; } }
                        break;
                    }
                }
            }
        }
}
static bool mc_hex(const std::string& t, uint32_t* v) {
    size_t i = t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X') ? 2 : 0;
    if (t.size() - i < 1 || t.size() - i > 8) return false;
    char* e;
    *v = (uint32_t)strtoul(t.c_str() + i, &e, 16);
    return !*e;
}
// lines "ADDRESS OLD [OLD...] > NEW [NEW...] [@30|@60] [# or | comment]", [overlay] opens the lines of an overlay; "EBOOT.OLD" and
// "overlays/NAME.elf" before the address also work. Nothing is applied when a line is wrong
static bool mc_patches(McMod* m, std::string& err) {
    std::string s;
    if (!mc_file(m->dir + "/patches.txt", s)) return true;
    std::vector<McPatch> v, half;   // half: words that differ between 30 and 60 fps and only one was given
    int sec = 0, ln = 0;
    size_t i = 0;
    auto bad = [&](const std::string& why) { err = "patches.txt:" + std::to_string(ln) + ": " + why; return false; };
    while (i < s.size()) {
        size_t j = s.find('\n', i);
        std::string l = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
        i = j == std::string::npos ? s.size() : j + 1;
        ln++;
        l = l.substr(0, l.find_first_of("#|"));
        std::vector<std::string> t;
        std::string x;
        for (char ch : l + " ") {
            if (ch == '>') { if (!x.empty()) t.push_back(x); x.clear(); t.push_back(">"); }
            else if (isspace((unsigned char)ch)) { if (!x.empty()) t.push_back(x); x.clear(); }
            else x += ch;
        }
        if (t.empty()) continue;
        if (t[0][0] == '[') {
            std::string n = t[0].substr(1, t[0].find(']') == std::string::npos ? std::string::npos : t[0].find(']') - 1);
            sec = n == "EBOOT" ? 0 : mc_bank(n.data(), n.size());
            if (!sec && n != "EBOOT") return bad("unknown overlay '" + n + "'");
            continue;
        }
        int b = sec, fps = 0;
        size_t k = 0;
        if (t[0] == "EBOOT.OLD") { b = 0; k = 1; }
        else if (!t[0].compare(0, 9, "overlays/")) {
            std::string n = t[0].substr(9, t[0].size() > 13 ? t[0].size() - 13 : 0);
            b = mc_bank(n.data(), n.size()); k = 1;
            if (!b) return bad("unknown overlay '" + n + "'");
        }
        if (t.back() == "@30" || t.back() == "@60") { fps = t.back() == "@30" ? 30 : 60; t.pop_back(); }
        uint32_t a = 0;
        if (k >= t.size() || !mc_hex(t[k], &a) || (a & 3)) return bad("expected ADDRESS OLD > NEW, the address in hex and multiple of 4");
        std::vector<uint32_t> o, n;
        bool right = false;
        for (k++; k < t.size(); k++) {
            uint32_t w = 0;
            if (t[k] == ">" && !right) { right = true; continue; }
            if (!mc_hex(t[k], &w)) return bad("'" + t[k] + "' is not a 32 bit hex word");
            (right ? n : o).push_back(w);
        }
        if (o.empty() || o.size() != n.size()) return bad("the same number of words is needed before and after '>'");
        McImg* g = mc_image(b);
        if (!g) return bad("the program image can't be read");
        for (size_t q = 0; q < o.size(); q++) {
            uint32_t p = a + 4 * (uint32_t)q;
            char z[160];
            if (p < g->lo || p >= g->hi) { snprintf(z, sizeof z, "0x%08X is outside %s", p, b ? "the overlay" : "the EBOOT (an overlay address needs its [name])"); return bad(z); }
            uint32_t w6 = g->orig[0][(p - g->lo) >> 2], w3 = g->orig[1][(p - g->lo) >> 2];
            bool on6 = fps != 30 && w6 == o[q], on3 = fps != 60 && w3 == o[q];
            if (!on6 && !on3) { snprintf(z, sizeof z, "0x%08X holds %08X at 60 fps and %08X at 30, not %08X", p, w6, w3, o[q]); return bad(z); }
if (!fps && on6 != on3) half.push_back({b, p, o[q], on6 ? w3 : w6, on6 ? 30 : 60, ln});
            if (on6) v.push_back({b, p, o[q], n[q], 60, ln});
            if (on3) v.push_back({b, p, o[q], n[q], 30, ln});
        }
    }
    for (auto& h : half) if (std::none_of(v.begin(), v.end(), [&](const McPatch& x) { return x.bank == h.bank && x.a == h.a && x.fps == h.fps; }))
        printf("code: %s: patches.txt:%d: not applied at %d fps, where the word is %08X (add a line for it)\n", m->id.c_str(), h.line, h.fps, h.now);
    int code = 0, data = 0;
    std::set<int> banks;
    for (auto& p : v) banks.insert(p.bank);
    for (int b : banks) {
        McImg& g = mc_img[b];
        std::vector<uint8_t> mark(g.site.size(), 0), done(g.site.size(), 0);
        for (auto& p : v) if (p.bank == b && p.a >= g.xlo && p.a < g.xhi) mark[(p.a - g.lo) >> 2] = 1;
        std::set<uint32_t> fn;
        mc_owners(b, g, mark, done, fn);
        const Bank& k = BANKS[b];
        std::set<uint32_t> words;
        for (auto& p : v) {
            if (p.bank != b) continue;
            uint32_t x = (p.a - g.lo) >> 2;
            uint32_t& w = g.w[p.fps == 60 ? 0 : 1][x];
            if (w != g.orig[p.fps == 60 ? 0 : 1][x] && w != p.now) printf("code: %s: patches.txt:%d: 0x%08X was already changed by another mod, this one wins\n", m->id.c_str(), p.line, p.a);
            w = p.now;
            bool first = words.insert(p.a).second;
            if (done[x]) { code += first; continue; }
            if (mark[x]) {   // code reached only through a jump table: its function is the one before
                const Entry* e = std::upper_bound(k.tab, k.tab + k.n, p.a, [](uint32_t d, const Entry& z) { return d < z.dir; });
                if (e != k.tab) fn.insert((e - 1)->dir);
            }
            if (!mark[x] && !b) { data += first; mc_undo.push_back({p.a, psp_l32(p.a)}); psp_s32(p.a, p.now); }
            else { code += first; if (b && first) mc_data.push_back({b, p.a, p.was, p.now}); }
        }
        for (uint32_t d : fn) mc_point(d, b)->code = true;
        if (!fn.empty()) printf("code: %s: %d functions of %s patched\n", m->id.c_str(), (int)fn.size(), b ? BANKS[b].nombre : "the EBOOT");
    }
    if (code + data) printf("code: %s: patches.txt: %d instructions, %d data words\n", m->id.c_str(), code, data);
    return true;
}

// ---------------- C compiled for the PSP ----------------
static const uint32_t MC_API = 0x0BFE0000u, MC_API_ORIG = 64;
static const char* MC_FN[] = {"code_log", "code_logf", "code_alloc", "code_fighter", "code_mode", "code_fps", "memcpy", "memset", "memmove", "memcmp", "strlen", "strcmp", "strcpy",
                              "sinf", "cosf", "tanf", "asinf", "acosf", "atan2f", "sqrtf", "fabsf", "powf", "fmodf", "floorf", "ceilf"};
struct McOrig { McPoint* p; int i; };
static std::vector<McOrig> mc_origs;
static McMod* mc_owner(uint32_t a) {
    for (auto* v : {&mc_mods, &mc_old}) for (McMod* m : *v) if (a >= m->code.lo && a < m->code.hi) return m;
    return nullptr;
}
static std::string mc_text(uint32_t a, size_t cap = 512) {
    std::string s;
    a &= psp_mem_mask;
    while (a >= 0x00100000u && s.size() < cap && a <= psp_mem_mask) { char ch = (char)psp_l8(a++); if (!ch) break; s += ch; }
    return s;
}
static void mc_logf(McMod* m, Ctx& c) {   // %d %i %u %x %X %c %s with width; up to 7 integers
    std::string f = mc_text(c.r[4]), o;
    int k = 5;
    for (size_t i = 0; i < f.size(); i++) {
        if (f[i] != '%') { o += f[i]; continue; }
        if (f[i + 1] == '%') { o += '%'; i++; continue; }
        size_t j = i + 1;
        while (j < f.size() && j - i < 6 && (isdigit((unsigned char)f[j]) || f[j] == '-')) j++;
        std::string spec = f.substr(i, j - i);
        char ch = j < f.size() ? f[j] : 0, b[80];
        uint32_t v = k < 12 ? c.r[k] : 0;
        if (ch == 's') o += mc_text(v);
        else if (ch && strchr("diuxXc", ch)) { snprintf(b, sizeof b, (spec + ch).c_str(), v); o += b; }
        else { o += f[i]; continue; }
        k++;
        i = j;
    }
    mc_say(m, o.c_str());
}
static uint32_t mc_span(uint32_t a, uint32_t n) {   // bytes that can be touched from a
    a &= psp_mem_mask;
    return a < 0x00100000u ? 0 : std::min(n, psp_mem_mask - a + 1);
}
static void mc_native(Ctx& c, uint32_t id) {
    uint32_t a = c.r[4], b = c.r[5], n = c.r[6], &v = c.r[2];
    float x = c.f[12].f, y = c.f[13].f, &r = c.f[0].f;
    McMod* m = mc_owner(c.r[31]);
    if (id >= MC_API_ORIG) {
        if (id - MC_API_ORIG >= mc_origs.size()) return;
        McOrig o = mc_origs[id - MC_API_ORIG];
        if (o.p->self) mc_body(o.p, o.i - 1, c, o.p->dir, o.p->self);
        return;
    }
    switch (id) {
    case 0: if (m) mc_say(m, mc_text(a).c_str()); return;
    case 1: if (m) mc_logf(m, c); return;
    case 2: v = m ? mc_alloc(m, a) : 0; return;
    case 3: v = mc_fighter(a); return;
    case 4: v = psp_l32(0x08B48A28u); return;
    case 5: v = psp_fps60() ? 60 : 30; return;
    case 6: case 8: memmove(psp_p(a), psp_p(b), std::min(mc_span(a, n), mc_span(b, n))); v = a; return;
    case 7: memset(psp_p(a), (int)b, mc_span(a, n)); v = a; return;
    case 9: v = (uint32_t)memcmp(psp_p(a), psp_p(b), std::min(mc_span(a, n), mc_span(b, n))); return;
    case 10: v = (uint32_t)mc_text(a, 65536).size(); return;
    case 11: v = (uint32_t)mc_text(a, 65536).compare(mc_text(b, 65536)); return;
    case 12: { std::string s = mc_text(b, 65536); memcpy(psp_p(a), s.c_str(), mc_span(a, (uint32_t)s.size() + 1)); v = a; return; }
    case 13: r = sinf(x); return;
    case 14: r = cosf(x); return;
    case 15: r = tanf(x); return;
    case 16: r = asinf(x); return;
    case 17: r = acosf(x); return;
    case 18: r = atan2f(x, y); return;
    case 19: r = sqrtf(x); return;
    case 20: r = fabsf(x); return;
    case 21: r = powf(x, y); return;
    case 22: r = fmodf(x, y); return;
    case 23: r = floorf(x); return;
    case 24: r = ceilf(x); return;
    }
}
static void mc_c(McHook& h, Ctx& c) { in_run(c, h.fn, h.m->code); }
// a call or jump the tables do not know: the port's functions for C, a mod's code, or new code a patch wrote in the program
bool psp_code_run(Ctx& c, uint32_t dir) {
    if (!(psp_fn_on & 2)) return false;
    if ((dir & 0xFFFF0000u) == MC_API) { mc_native(c, (dir & 0xFFFFu) >> 2); return true; }
    if (McMod* m = mc_owner(dir)) { in_run(c, dir, m->code); return true; }
    int b = dir >= PSP_BANK_VA && dir < PSP_BANK_END ? psp_bank_current() : 0;
    if (b < 0 || b >= 16) return false;
    McImg& g = mc_img[b];
    if (!g.ok || dir < g.xlo || dir >= g.xhi || (dir & 3)) return false;
    uint32_t x = (dir - g.lo) >> 2;
    int k = psp_fps60() ? 0 : 1;
    if (g.w[k][x] == g.orig[k][x]) return false;
    in_run(c, dir, mc_view(g, b, dir));
    return true;
}

// main.o: relocatable MIPS object (psp-gcc -O2 -G0 -c). before_/replace_/after_<address>[_overlay] and frame are hooks, orig_<address> calls
// what a replace covers, and any other undefined name ending in _<8 hex digits> is that address of the game
static bool mc_object(McMod* m, std::string& err) {
    std::string d;
    if (!mc_file(m->dir + "/main.o", d)) return true;
    auto u32 = [&](uint64_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    auto u16 = [&](uint64_t o) { uint16_t v = 0; if (o + 2 <= d.size()) memcpy(&v, &d[o], 2); return v; };
    auto bad = [&](const std::string& why) { err = "main.o: " + why; return false; };
    if (d.size() < 52 || d.compare(0, 6, "\x7F" "ELF\x01\x01", 6) || u16(16) != 1 || u16(18) != 8) return bad("not a relocatable MIPS object (compile it with psp-gcc -c)");
    uint64_t sh = u32(0x20);
    int ns = u16(0x30);
    struct Sec { uint32_t type, flags, off, size, link, info, align, at; };
    std::vector<Sec> S(ns);
    uint64_t total = 0;
    for (int i = 0; i < ns; i++) {
        uint64_t q = sh + 40 * i;
        S[i] = {u32(q + 4), u32(q + 8), u32(q + 16), u32(q + 20), u32(q + 24), u32(q + 28), std::max(u32(q + 32), 1u), 0};
        if (S[i].type != 8 && S[i].type && (uint64_t)S[i].off + S[i].size > d.size()) return bad("damaged file");
        if (S[i].align > 4096 || (S[i].align & (S[i].align - 1))) return bad("bad section alignment");
        if (S[i].flags & 2) { total = (total + S[i].align - 1) & ~(uint64_t)(S[i].align - 1); S[i].at = (uint32_t)total; total += S[i].size; if (total > MC_ALLOC) return bad("too big"); }
    }
    int st = -1;
    for (int i = 0; i < ns; i++) if (S[i].type == 2) st = i;
    if (st < 0 || S[st].link >= (uint32_t)ns) return bad("no symbols (do not strip it)");
    uint32_t nsym = S[st].size / 16;
    auto name = [&](uint32_t i) { uint64_t o = (uint64_t)S[S[st].link].off + u32(S[st].off + 16ull * i); return o < d.size() ? std::string(d.c_str() + o) : std::string(); };
    std::vector<uint32_t> com(nsym, 0);
    for (uint32_t i = 0; i < nsym; i++) if (u16(S[st].off + 16ull * i + 14) == 0xFFF2) {   // common
        uint64_t q = S[st].off + 16ull * i;
        uint32_t al = std::min(std::max(u32(q + 4), 4u), 4096u);
        if (al & (al - 1)) al = 16;
        total = (total + al - 1) & ~(uint64_t)(al - 1); com[i] = (uint32_t)total; total += u32(q + 8);
        if (total > MC_ALLOC) return bad("too big");
    }
    uint32_t base = mc_alloc(m, total + 4096);
    if (!base) return bad("no memory");
    base = (base + 4095) & ~4095u;
    for (int i = 0; i < ns; i++) if (S[i].flags & 2) { S[i].at += base; if (S[i].type != 8 && S[i].size) memcpy(psp_p(S[i].at), &d[S[i].off], S[i].size); }
    auto suffix = [](const std::string& n, size_t from, uint32_t* a, std::string* ov) {   // <8 hex>[_overlay]
        if (n.size() < from + 8 || n.find_first_not_of("0123456789abcdefABCDEF", from) < from + 8) return false;
        if (n.size() > from + 8 && n[from + 8] != '_') return false;
        *a = (uint32_t)strtoul(n.substr(from, 8).c_str(), nullptr, 16);
        *ov = n.size() > from + 8 ? n.substr(from + 9) : "";
        return true;
    };
    std::vector<uint32_t> V(nsym, 0);
    struct Reg { int kind; uint32_t a; std::string ov; uint32_t fn; };
    std::vector<Reg> regs;
    static const char* const PRE[3] = {"before_", "replace_", "after_"};
    for (uint32_t i = 1; i < nsym; i++) {
        uint64_t q = S[st].off + 16ull * i;
        uint32_t x = u16(q + 14), info = (uint8_t)d[q + 12];
        if (x == 0 || (x >= (uint32_t)ns && x != 0xFFF1 && x != 0xFFF2)) continue;
        V[i] = x == 0xFFF1 ? u32(q + 4) : x == 0xFFF2 ? base + com[i] : S[x].at + u32(q + 4);
        std::string n = name(i);
        if (!(info >> 4) || n.empty()) continue;
        m->syms[n] = V[i];
        for (int k = 0; k < 3; k++) {
            Reg r{k, 0, "", V[i]};
            size_t l = strlen(PRE[k]);
            if (!n.compare(0, l, PRE[k]) && suffix(n, l, &r.a, &r.ov)) regs.push_back(r);
        }
    }
    std::string missing;
    std::map<std::string, McPoint*> rep;
    for (auto& r : regs) {
        std::string e;
        McPoint* p = mc_find(r.a, r.ov, e);
        if (!p) return bad(std::string(PRE[r.kind]) + "...: " + e);
        p->k[r.kind].push_back({m, 0, false, r.fn});
        if (r.kind == MC_REPLACE) { char z[16]; snprintf(z, sizeof z, "%08X", r.a); rep[z + (r.ov.empty() ? "" : "_" + r.ov)] = p; }
    }
    for (uint32_t i = 1; i < nsym; i++) {
        uint64_t q = S[st].off + 16ull * i;
        if (u16(q + 14)) continue;
        std::string n = name(i), ov;
        if (n.empty()) continue;
        uint32_t a = 0;
        if (!n.compare(0, 5, "orig_") && suffix(n, 5, &a, &ov)) {
            char z[16]; snprintf(z, sizeof z, "%08X", a);
            auto it = rep.find(z + (ov.empty() ? "" : "_" + ov));
            if (it == rep.end()) return bad(n + " needs its replace_");
            V[i] = MC_API + 4 * (MC_API_ORIG + (uint32_t)mc_origs.size());
            mc_origs.push_back({it->second, (int)it->second->k[MC_REPLACE].size() - 1});
            continue;
        }
        bool ok = false;
        for (size_t k = 0; k < sizeof MC_FN / sizeof *MC_FN && !ok; k++) if (n == MC_FN[k]) { V[i] = MC_API + 4 * (uint32_t)k; ok = true; }
        if (!ok && n.size() > 9 && n[n.size() - 9] == '_' && suffix(n, n.size() - 8, &a, &ov)) { V[i] = a; ok = true; }
        if (!ok && ((uint8_t)d[q + 12] >> 4) != 2) missing += (missing.empty() ? "" : ", ") + n;
    }
    if (!missing.empty()) return bad("unknown names: " + missing);
    for (int i = 0; i < ns; i++) {
        if ((S[i].type != 9 && S[i].type != 4) || S[i].info >= (uint32_t)ns || !(S[S[i].info].flags & 2)) continue;
        const Sec& t = S[S[i].info];
        uint32_t es = S[i].type == 9 ? 8 : 12;
        std::vector<std::pair<uint32_t, uint32_t>> hi;   // pending HI16: place, symbol
        for (uint32_t o = 0; o + es <= S[i].size; o += es) {
            uint32_t at = u32(S[i].off + o), inf = u32(S[i].off + o + 4), y = inf >> 8, k = inf & 0xFF;
            if (!k) continue;
            if (y >= nsym || (uint64_t)at + 4 > t.size) return bad("bad relocation");
            uint32_t p = t.at + at, w = psp_l32(p), s = V[y];
            bool rela = es == 12;
            uint32_t add = rela ? u32(S[i].off + o + 8) : 0;
            switch (k) {
            case 2: psp_s32(p, s + (rela ? add : w)); break;
            case 4: {
                uint32_t v = s + (rela ? add : (w & 0x3FFFFFFu) << 2);
                psp_s32(p, (w & 0xFC000000u) | (v >> 2 & 0x3FFFFFFu));
                break;
            }
            case 5:
                if (rela) psp_s32(p, (w & 0xFFFF0000u) | (((s + add + 0x8000u) >> 16) & 0xFFFFu));
                else hi.push_back({p, y});
                break;
            case 6: {
                uint32_t lo = rela ? add : (uint32_t)(int32_t)(int16_t)w;
                for (auto& h : hi) {
                    if (h.second != y) return bad("HI16 without its LO16");
                    uint32_t x = psp_l32(h.first), v = s + (x << 16) + lo;
                    psp_s32(h.first, (x & 0xFFFF0000u) | (((v + 0x8000u) >> 16) & 0xFFFFu));
                }
                hi.clear();
                psp_s32(p, (w & 0xFFFF0000u) | ((s + lo) & 0xFFFFu));
                break;
            }
            case 10: psp_s32(p, (w & 0xFFFF0000u) | (((s + (rela ? add : (uint32_t)(int32_t)(int16_t)w << 2) - p) >> 2) & 0xFFFFu)); break;
            case 7: case 12: return bad("compile it with -G0 (it uses gp)");
            default: return bad("relocation type " + std::to_string(k) + " not supported (compile without -fpic)");
            }
        }
        if (!hi.empty()) return bad("HI16 without its LO16");
    }
    uint32_t end = base + (uint32_t)((total + 3) & ~3ull);
    m->code.lo = base; m->code.hi = end; m->code.w = (const uint32_t*)psp_p(base);
    auto fr = m->syms.find("frame");
    if (fr != m->syms.end()) m->frame.push_back({m, 0, false, fr->second});
    printf("code: %s: main.o: %u KB at 0x%08X\n", m->id.c_str(), (end - base + 1023) / 1024, base);
    return true;
}

// before the game's first instruction; lowest priority first, so the top mod of the list has the last word
static void mc_load_all();
void psp_mod_code_boot(const char* eboot) {
    const char* e = getenv("TTT_MOD_CODE");
    if (e && *e == '0') return;
    std::string g = eboot;
    size_t cut = g.find_last_of("/\\");
    mc_game = cut == std::string::npos ? "." : g.substr(0, cut);
    mc_load_all();
}
static std::atomic<bool> mc_again{false};
void psp_mod_code_reload() { mc_again = true; }
static void mc_load_all() {
    std::vector<std::pair<std::string, std::string>> list;
    psp_mod_code_list(&list);
    for (size_t k = list.size(); k-- > 0;) {
        McMod* m = new McMod;
        m->id = list[k].first; m->dir = list[k].second;
        m->L = lua_newstate(mc_lalloc, m);
        if (!m->L) continue;
        *(McMod**)lua_getextraspace(m->L) = m;
        lua_State* L = m->L;
        std::string err, probe;
        bool ok = mc_object(m, err);
        if (ok && mc_file(m->dir + "/main.lua", probe)) {
            lua_pushcfunction(L, mc_open);
            m->loading = true;
            int r = lua_pcall(L, 0, 0, 0);
            if (r == LUA_OK) {
                lua_pushcfunction(L, mc_trace);
                r = mc_load(L, m, "main.lua");
                if (r == LUA_OK) { McIn in(L); r = lua_pcall(L, 0, 0, 1); }
            }
            m->loading = false;
            if (r != LUA_OK) { const char* s = lua_tostring(L, -1); err = s ? s : "error"; ok = false; }
            lua_settop(L, 0);
        }
        if (ok) ok = mc_patches(m, err);
        if (!ok) {
            printf("code: %s: not loaded: %s\n", m->id.c_str(), err.c_str());
            mc_drop(m);
            continue;
        }
        int n[3] = {0, 0, 0};
        for (auto& p : mc_points) for (int i = 0; i < 3; i++) for (auto& h : p.second->k[i]) n[i] += h.m == m;
        printf("code: %s: %d before, %d replace, %d after, %d per frame\n", m->id.c_str(), n[0], n[1], n[2], (int)m->frame.size());
        mc_mods.push_back(m);
    }
    if (mc_mods.empty()) return;
    psp_fn_on |= 2;
    static bool watch = false;
    if (!watch) { watch = true; std::thread(mc_watch).detach(); }
}
static void mc_reload() {   // between two frames: everything is read again and the scripts start from zero
    const char* e = getenv("TTT_MOD_CODE");
    if (e && *e == '0') return;
    psp_fn_on &= ~2;
    for (size_t i = mc_undo.size(); i-- > 0;) psp_s32(mc_undo[i].first, mc_undo[i].second);
    int b = psp_bank_current();
    for (McData& d : mc_data) if (d.bank == b && psp_l32(d.a) == d.now) psp_s32(d.a, d.was);
    mc_undo.clear(); mc_data.clear(); mc_points.clear();
    memset(mc_bits, 0, sizeof mc_bits);
    for (McImg& g : mc_img) if (g.ok) for (int k = 0; k < 2; k++) std::copy(g.orig[k].begin(), g.orig[k].end(), g.w[k].begin());
    mc_old.insert(mc_old.end(), mc_mods.begin(), mc_mods.end());
    mc_mods.clear();
    mc_load_all();
    printf("code: reloaded, %d mods with code\n", (int)mc_mods.size()); fflush(stdout);
}
void psp_mod_code_frame(const Ctx& c0) {
    if (mc_again.exchange(false)) mc_reload();
    if (!(psp_fn_on & 2)) return;
    int b = psp_bank_current();
    for (McData& d : mc_data) if (d.bank == b && psp_l32(d.a) == d.was) psp_s32(d.a, d.now);
    Ctx c = c0;
    mc_frame_ctx = &c;
    for (McMod* m : mc_mods)
        for (McHook& h : m->frame) {
            if (h.off) continue;
            if (h.fn) { Ctx t = c0; t.r[31] = 0; mc_c(h, t); }
            else mc_call(h, nullptr, 0, nullptr, nullptr, -1, nullptr, false, nullptr);
        }
}
