// code mods: mods/<id>/Code/main.lua hooks game functions by address through the gate every translated function has at its entry
#include "psp.h"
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

struct McThread { lua_State* L = nullptr; int ref = 0, pool = 0, depth = 0; Ctx* cur = nullptr; };   // pool: one reusable context per nesting level
struct McMod {
    std::string id, dir;
    lua_State* L = nullptr;
    size_t used = 0;
    uint32_t guest = 0;
    int logs = 0;
    bool loading = false;
    std::unordered_map<int, McThread> th;
    std::vector<int> frame;
};
struct McHook { McMod* m; int ref; bool off; };
struct McPoint { std::vector<McHook> k[3]; };
struct McCtx { Ctx* c; uint32_t dir; Fn self; McPoint* p; int next; bool ran; };   // next: index of the replacement below the running one

static std::vector<McMod*> mc_mods;
static std::unordered_map<uint64_t, McPoint*> mc_points;
static uint32_t mc_bits[MC_WORDS / 32 + 1];
static uint32_t mc_skip = 0;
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
        Ctx keep = c;
        uint32_t a[4] = {c.r[4], c.r[5], c.r[6], c.r[7]};
        bool ran = false;
        if (mc_call(v[i], &c, dir, self, p, i - 1, a, true, &ran) || ran) return;
        c = keep;
    }
    mc_skip = dir;
    self(c);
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
    uint32_t a[4] = {c.r[4], c.r[5], c.r[6], c.r[7]};
    for (McHook& h : p->k[MC_BEFORE]) if (!h.off) mc_call(h, &c, dir, nullptr, p, -1, a, false, nullptr);
    mc_body(p, (int)p->k[MC_REPLACE].size() - 1, c, dir, self);
    for (McHook& h : p->k[MC_AFTER]) if (!h.off) mc_call(h, &c, dir, nullptr, p, -1, a, true, nullptr);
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
static int l_alloc(lua_State* L) {   // memory for the mod, zeroed, never freed
    McMod* m = mc_of(L);
    lua_Integer n = luaL_checkinteger(L, 1);
    luaL_argcheck(L, n > 0 && n <= (lua_Integer)(MC_ALLOC - m->guest), 1, "a mod can use up to 8 MB");
    uint32_t z = ((uint32_t)n + 15) & ~15u, a = psp_alloc(z);
    if (!a) return luaL_error(L, "no memory left");
    m->guest += z;
    memset(psp_p(a), 0, z);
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
static int l_call(lua_State* L) {   // call(addr, ...): integers in a0-a3 t0-t3, floats in f12-f19; returns v0, f0
    uint32_t dir = (uint32_t)luaL_checkinteger(L, 1);
    if (!psp_resolve(dir)) return luaL_error(L, "there is no function at that address (or its overlay is not loaded)");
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
template <int K> static int l_hook(lua_State* L) {   // before / replace / after (addr, fn [, overlay])
    McMod* m = mc_of(L);
    if (!m->loading) return luaL_error(L, "hooks can only be set while main.lua loads");
    uint32_t dir = (uint32_t)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int b = 0;
    bool ov = dir >= PSP_BANK_VA && dir < PSP_BANK_END;
    if (ov) {
        const char* s = luaL_optstring(L, 3, "");
        for (int i = 1; i < BANKS_N; i++) if (!strcmp(BANKS[i].nombre, s)) b = i;
        if (!b) {
            std::string l;
            for (int i = 1; i < BANKS_N; i++) l += std::string(i > 1 ? ", " : "") + BANKS[i].nombre;
            return luaL_error(L, "that address belongs to the overlays: give its name as third argument (%s)", l.c_str());
        }
    }
    const Bank& k = BANKS[b];
    const Entry* e = std::lower_bound(k.tab, k.tab + k.n, dir, [](const Entry& x, uint32_t d) { return x.dir < d; });
    if (e == k.tab + k.n || e->dir != dir) {
        char s[128];
        const Entry* q = e == k.tab ? nullptr : e - 1;
        snprintf(s, sizeof s, "0x%08X is not the start of a function%s", dir, q ? "" : " of the game");
        if (q) snprintf(s + strlen(s), sizeof s - strlen(s), " (the one before starts at 0x%08X)", q->dir);
        return luaL_error(L, "%s", s);
    }
    McPoint*& p = mc_points[(uint64_t)(uint32_t)b << 32 | dir];
    if (!p) p = new McPoint;
    lua_pushvalue(L, 2);
    p->k[K].push_back({m, luaL_ref(L, LUA_REGISTRYINDEX), false});
    uint32_t i = (dir - MC_LO) >> 2;
    mc_bits[i >> 5] |= 1u << (i & 31);
    return 0;
}
static int l_frame(lua_State* L) {
    McMod* m = mc_of(L);
    if (!m->loading) return luaL_error(L, "hooks can only be set while main.lua loads");
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_pushvalue(L, 1);
    m->frame.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
    return 0;
}
static int l_fighter(lua_State* L) {   // game.fighter(i): address of the fighter 0..3 on the field, or nil
    lua_Integer i = luaL_checkinteger(L, 1);
    uint32_t t = psp_l32(0x08A7DBC8u), pm = psp_l32(0x08A7D880u);
    auto ok = [](uint32_t a) { return a >= 0x08800000u && a < 0x10000000u; };
    if (!ok(t) || !ok(pm) || i < 0 || i >= (lua_Integer)std::min(psp_l32(t), 4u)) return 0;
    uint32_t f = psp_l32(t + 4) + 0x1A90u * (uint32_t)i;
    if (!ok(f) || !psp_l32(f + 0xC)) return 0;
    lua_pushinteger(L, f);
    return 1;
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
                                 {"alloc", l_alloc}, {"log", l_log}, {"print", l_log}, {"require", l_require}, {nullptr, nullptr}};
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
static void mc_drop(McMod* m) {
    for (auto& e : mc_points) for (auto& v : e.second->k) v.erase(std::remove_if(v.begin(), v.end(), [&](const McHook& h) { return h.m == m; }), v.end());
}

// before the game's first instruction; lowest priority first, so the top mod of the list has the last word
void psp_mod_code_boot() {
    const char* e = getenv("TTT_MOD_CODE");
    if (e && *e == '0') return;
    std::vector<std::pair<std::string, std::string>> list;
    psp_mod_code_list(&list);
    for (size_t k = list.size(); k-- > 0;) {
        McMod* m = new McMod;
        m->id = list[k].first; m->dir = list[k].second;
        m->L = lua_newstate(mc_lalloc, m);
        if (!m->L) continue;
        *(McMod**)lua_getextraspace(m->L) = m;
        lua_State* L = m->L;
        lua_pushcfunction(L, mc_open);
        m->loading = true;
        int r = lua_pcall(L, 0, 0, 0);
        if (r == LUA_OK) {
            lua_pushcfunction(L, mc_trace);
            r = mc_load(L, m, "main.lua");
            if (r == LUA_OK) { McIn in(L); r = lua_pcall(L, 0, 0, 1); }
        }
        m->loading = false;
        if (r != LUA_OK) {
            const char* s = lua_tostring(L, -1);
            printf("code: %s: not loaded: %s\n", m->id.c_str(), s ? s : "error");
            mc_drop(m);
            continue;
        }
        lua_settop(L, 0);
        int n[3] = {0, 0, 0};
        for (auto& p : mc_points) for (int i = 0; i < 3; i++) for (auto& h : p.second->k[i]) n[i] += h.m == m;
        printf("code: %s: %d before, %d replace, %d after, %d per frame\n", m->id.c_str(), n[0], n[1], n[2], (int)m->frame.size());
        mc_mods.push_back(m);
    }
    if (mc_mods.empty()) return;
    psp_fn_on |= 2;
    std::thread(mc_watch).detach();
}
void psp_mod_code_frame(const Ctx& c0) {
    if (!(psp_fn_on & 2)) return;
    Ctx c = c0;
    mc_frame_ctx = &c;
    for (McMod* m : mc_mods)
        for (size_t i = 0; i < m->frame.size(); i++) {
            McHook h{m, m->frame[i], false};
            if (h.ref == LUA_NOREF) continue;
            mc_call(h, nullptr, 0, nullptr, nullptr, -1, nullptr, false, nullptr);
            if (h.off) m->frame[i] = LUA_NOREF;
        }
}
