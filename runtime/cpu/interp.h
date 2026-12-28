#pragma once
// MIPS interpreter for patched game functions and code compiled for the PSP: the same semantics as recompiler/emitter.py
#include "psp.h"
#include <cstdio>

enum { IN_AFTER = 1, IN_HALF = 2, IN_PROBE = 4, IN_HOOK = 8, IN_HOLD60 = 16, IN_HALF60 = 32 };
static inline void in_tick60(Ctx& c, uint32_t w, uint8_t st) {
    uint32_t& r = c.r[(w >> 16) & 31];
    if ((st & IN_HOLD60) && (psp_t60 & 2)) { if (w >> 26) r -= (uint32_t)(int32_t)(int16_t)w; else c.r[(w >> 11) & 31] -= r; }
    if ((st & IN_HALF60) && (psp_t60 & 1)) r = (uint32_t)((int32_t)r >> 1);
}
struct InCode {   // words of [lo, hi); site: port points of each word (null in a mod's own code); st: main image, its stores go through PSP_ST
    const uint32_t* w = nullptr;
    const uint8_t* site = nullptr;
    uint32_t lo = 0, hi = 0;
    bool st = false;
};
uint32_t psp_half(uint32_t pc, uint32_t dir, uint32_t v);

static inline int in_v(uint32_t r) { return (int)(((r >> 2) & 7) * 4 + (r & 3) + ((r >> 5) & 3) * 32); }
static inline int in_vq(uint32_t r, int i) {
    uint32_t col = r & 3, fila = ((r >> 5) & 2) + (uint32_t)i;
    return (int)(((r >> 2) & 7) * 4 + ((r >> 5) & 1 ? (fila & 3) + col * 32 : col + (fila & 3) * 32));
}
static inline void in_store(const InCode& k, uint32_t pc, uint32_t a, uint32_t v, int sz, bool stack, bool half) {
    if (half) v = psp_half(pc, a, v);
    else if (k.st && !stack) v = PSP_ST(sz, pc, a, v);
    if (sz == 4) psp_s32(a, v); else if (sz == 2) psp_s16(a, v); else psp_s8(a, v);
}

// every instruction but jumps and branches; false = unknown
static bool in_exec(Ctx& c, const InCode& k, uint32_t pc, uint32_t w, uint8_t site) {
    uint32_t op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31, sa = (w >> 6) & 31, fn = w & 63;
    uint32_t imm = w & 0xFFFF, sim = (uint32_t)(int32_t)(int16_t)imm;
    uint32_t S = rs ? c.r[rs] : 0, T = rt ? c.r[rt] : 0, v;
    #define RD(e) { v = (uint32_t)(e); if (rd) c.r[rd] = v; return true; }
    #define RT(e) { if (rt) c.r[rt] = (uint32_t)(e); return true; }
    switch (op) {
    case 0:
        switch (fn) {
        case 0x00: RD(T << sa)
        case 0x02: RD(rs == 1 ? psp_rotr(T, sa) : T >> sa)
        case 0x03: RD((int32_t)T >> sa)
        case 0x04: RD(T << (S & 31))
        case 0x06: RD(sa == 1 ? psp_rotr(T, S & 31) : T >> (S & 31))
        case 0x07: RD((int32_t)T >> (S & 31))
        case 0x0A: if (!T && rd) c.r[rd] = S; return true;
        case 0x0B: if (T && rd) c.r[rd] = S; return true;
        case 0x0C: psp_syscall(c, (w >> 6) & 0xFFFFF); return true;
        case 0x0D: psp_break(c, (w >> 6) & 0xFFFFF); return true;
        case 0x0F: return true;
        case 0x10: RD(c.hi)
        case 0x11: c.hi = S; return true;
        case 0x12: RD(c.lo)
        case 0x13: c.lo = S; return true;
        case 0x16: RD(psp_clz(S))
        case 0x17: RD(psp_clz(~S))
        case 0x18: psp_mult(c, (int32_t)S, (int32_t)T); return true;
        case 0x19: psp_multu(c, S, T); return true;
        case 0x1A: psp_div(c, (int32_t)S, (int32_t)T); return true;
        case 0x1B: psp_divu(c, S, T); return true;
        case 0x1C: psp_madd(c, (int32_t)S, (int32_t)T); return true;
        case 0x1D: psp_maddu(c, S, T); return true;
        case 0x20: case 0x21: RD(S + T)
        case 0x22: case 0x23: RD(S - T)
        case 0x24: RD(S & T)
        case 0x25: RD(S | T)
        case 0x26: RD(S ^ T)
        case 0x27: RD(~(S | T))
        case 0x2A: RD((int32_t)S < (int32_t)T)
        case 0x2B: RD(S < T)
        case 0x2C: RD((int32_t)S > (int32_t)T ? S : T)
        case 0x2D: RD((int32_t)S < (int32_t)T ? S : T)
        case 0x2E: psp_msub(c, (int32_t)S, (int32_t)T); return true;
        case 0x2F: psp_msubu(c, S, T); return true;
        }
        return false;
    case 0x08: case 0x09: RT(S + sim)
    case 0x0A: RT((int32_t)S < (int32_t)sim)
    case 0x0B: RT(S < sim)
    case 0x0C: RT(S & imm)
    case 0x0D: RT(S | imm)
    case 0x0E: RT(S ^ imm)
    case 0x0F: RT(imm << 16)
    case 0x10: case 0x1C: return true;
    case 0x11: {
        FReg* f = c.f;
        uint32_t fs = rd, ft = rt, fd = sa;
        switch (rs) {
        case 0: RT(f[fs].u)
        case 2: RT(psp_cfc1(c, fs))
        case 4: f[fs].u = T; return true;
        case 6: psp_ctc1(c, fs, T); return true;
        case 0x14: if (fn != 0x20) return false; f[fd].f = (float)f[fs].i; return true;
        case 0x10: break;
        default: return false;
        }
        float a = f[fs].f, b = f[ft].f;
        switch (fn) {
        case 0x00: f[fd].f = a + b; return true;
        case 0x01: f[fd].f = a - b; return true;
        case 0x02: f[fd].f = a * b; return true;
        case 0x03: f[fd].f = a / b; return true;
        case 0x04: f[fd].f = psp_sqrt(a); return true;
        case 0x05: f[fd].u = f[fs].u & 0x7FFFFFFFu; return true;
        case 0x06: f[fd].u = f[fs].u; return true;
        case 0x07: f[fd].u = f[fs].u ^ 0x80000000u; return true;
        case 0x0C: f[fd].i = psp_fcvt_R(a); return true;
        case 0x0D: f[fd].i = psp_fcvt_T(a); return true;
        case 0x0E: f[fd].i = psp_fcvt_C(a); return true;
        case 0x0F: f[fd].i = psp_fcvt_F(a); return true;
        case 0x24: f[fd].i = psp_fcvt_N(a); return true;
        case 0x30: case 0x38: c.fcc = false; return true;
        case 0x31: case 0x39: c.fcc = psp_cmp_un(a, b); return true;
        case 0x32: case 0x3A: c.fcc = psp_cmp_eq(a, b); return true;
        case 0x33: case 0x3B: c.fcc = psp_cmp_ueq(a, b); return true;
        case 0x34: case 0x3C: c.fcc = psp_cmp_olt(a, b); return true;
        case 0x35: case 0x3D: c.fcc = psp_cmp_ult(a, b); return true;
        case 0x36: case 0x3E: c.fcc = psp_cmp_ole(a, b); return true;
        case 0x37: case 0x3F: c.fcc = psp_cmp_ule(a, b); return true;
        }
        return false;
    }
    case 0x1F:
        if (fn == 0) RT(psp_ext(S, sa, rd + 1))
        if (fn == 4) RT(psp_ins(T, S, sa, rd + 1 - sa))
        if (fn != 0x20) return false;
        switch (sa) {
        case 0x02: RD(psp_wsbh(T))
        case 0x03: RD(psp_wsbw(T))
        case 0x10: RD((int32_t)(int8_t)T)
        case 0x14: RD(psp_bitrev(T))
        case 0x18: RD((int32_t)(int16_t)T)
        }
        return false;
    case 0x20: RT((int32_t)(int8_t)psp_l8(S + sim))
    case 0x21: RT((int32_t)(int16_t)psp_l16(S + sim))
    case 0x22: RT(psp_lwl(T, S + sim))
    case 0x23: RT(psp_l32(S + sim))
    case 0x24: RT(psp_l8(S + sim))
    case 0x25: RT(psp_l16(S + sim))
    case 0x26: RT(psp_lwr(T, S + sim))
    case 0x28: in_store(k, pc, S + sim, T, 1, rs == 29, false); return true;
    case 0x29: in_store(k, pc, S + sim, T, 2, rs == 29, false); return true;
    case 0x2A: psp_swl(S + sim, T); return true;
    case 0x2B: in_store(k, pc, S + sim, T, 4, rs == 29, false); return true;
    case 0x2E: psp_swr(S + sim, T); return true;
    case 0x2F: return true;
    case 0x31: c.f[rt].u = psp_l32(S + sim); return true;
    case 0x39: in_store(k, pc, S + sim, c.f[rt].u, 4, rs == 29, site & IN_HALF); return true;
    case 0x32: c.v[in_v(rt | (w & 3) << 5)].u = psp_l32(S + (sim & ~3u)); return true;
    case 0x3A: in_store(k, pc, S + (sim & ~3u), c.v[in_v(rt | (w & 3) << 5)].u, 4, false, site & IN_HALF); return true;
    case 0x36: { uint32_t a = S + (sim & ~3u), r = rt | (w & 1) << 5; for (int i = 0; i < 4; i++) c.v[in_vq(r, i)].u = psp_l32(a + 4 * i); return true; }
    case 0x3E: { uint32_t a = S + (sim & ~3u), r = rt | (w & 1) << 5; for (int i = 0; i < 4; i++) in_store(k, pc, a + 4 * i, c.v[in_vq(r, i)].u, 4, false, site & IN_HALF); return true; }
    case 0x12:
        if (rs == 3 && (w & 0xFF) < 144) RT((w & 0xFF) < 128 ? c.v[in_v(w & 0x7F)].u : c.vctrl[(w & 0xFF) - 128])
        if (rs == 7 && (w & 0xFF) < 144) { ((w & 0xFF) < 128 ? c.v[in_v(w & 0x7F)].u : c.vctrl[(w & 0xFF) - 128]) = T; return true; }
        psp_vfpu(c, pc, w); return true;
    case 0x18: case 0x19: case 0x1B: case 0x34: case 0x35: case 0x37: case 0x3C: case 0x3D: case 0x3F:
        psp_vfpu(c, pc, w); return true;
    }
    #undef RD
    #undef RT
    return false;
}

static void in_bad(uint32_t pc, uint32_t w, const char* what) {
    static int n = 0;
    if (n++ < 20) printf("code: %s at 0x%08X (0x%08X)\n", what, pc, w);
}

// runs from pc until the function returns; calls go through psp_call, so the game's functions stay native and hooks work
static void in_run(Ctx& c, uint32_t start, const InCode& k) {
    c.fn = start; c.llamadas++;
    uint32_t pc = start, link[8];
    int links = 0;
    auto at = [&](uint32_t p) { return k.w[(p - k.lo) >> 2]; };
    auto site = [&](uint32_t p) { return k.site ? k.site[(p - k.lo) >> 2] : (uint8_t)0; };
    if (start < k.lo || start >= k.hi || (start & 3)) { in_bad(start, 0, "bad address"); return; }
    if (site(start) & IN_HOOK) psp_hook(start, c);
    for (;;) {
        if (pc < k.lo || pc >= k.hi) { in_bad(pc, 0, "execution out of the code"); return; }
        uint32_t w = at(pc), op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31;
        uint8_t st = site(pc);
        if (st & IN_PROBE) psp_probe(pc, c);
        bool jump = false, likely = false, take = false;
        uint32_t S = rs ? c.r[rs] : 0;
        enum { BR, J, JAL, JR, JALR } kind = BR;
        switch (op) {
        case 0: if ((w & 63) == 8) { jump = true; kind = JR; } else if ((w & 63) == 9) { jump = true; kind = JALR; } break;
        case 1:
            if ((rt & 0xC) || (rt & 0x10 && (rt & 0xF) > 3) || rt > 0x13) break;
            jump = true; likely = rt & 2; take = rt & 1 ? (int32_t)S >= 0 : (int32_t)S < 0;
            if (rt & 0x10) { c.r[31] = pc + 8; if (links < 8) link[links++] = pc + 8; }
            break;
        case 2: jump = true; kind = J; break;
        case 3: jump = true; kind = JAL; break;
        case 4: case 0x14: jump = true; likely = op == 0x14; take = S == (rt ? c.r[rt] : 0); break;
        case 5: case 0x15: jump = true; likely = op == 0x15; take = S != (rt ? c.r[rt] : 0); break;
        case 6: case 0x16: jump = true; likely = op == 0x16; take = (int32_t)S <= 0; break;
        case 7: case 0x17: jump = true; likely = op == 0x17; take = (int32_t)S > 0; break;
        case 0x11: if (rs == 8) { jump = true; likely = rt & 2; take = c.fcc == (bool)(rt & 1); } break;
        case 0x12: if (rs == 8) { jump = true; likely = rt & 2; take = psp_vfpu_cc(c, (w >> 18) & 7) == (bool)(rt & 1); } break;
        }
        if (!jump) {
            if (!in_exec(c, k, pc, w, st)) { in_bad(pc, w, "unknown instruction"); if (!k.site) return; }
            if (st & IN_AFTER) psp_after(pc, c);
            if (st & (IN_HOLD60 | IN_HALF60)) in_tick60(c, w, st);
            pc += 4;
            continue;
        }
        uint32_t next = pc + 8, tgt = 0;
        switch (kind) {
        case BR: tgt = pc + 4 + ((uint32_t)(int32_t)(int16_t)w << 2); break;
        case J: case JAL: tgt = ((pc + 4) & 0xF0000000u) | (w & 0x3FFFFFFu) << 2; if (kind == JAL) c.r[31] = next; break;
        case JR: case JALR: tgt = S; if (kind == JALR && ((w >> 11) & 31)) c.r[(w >> 11) & 31] = next; break;
        }
        if (!(kind == BR && likely && !take)) {
            uint32_t d = pc + 4, dw = d < k.hi ? at(d) : 0;
            uint8_t ds = d < k.hi ? site(d) : 0;
            if (!in_exec(c, k, d, dw, ds)) { in_bad(d, dw, "unknown instruction"); if (!k.site) return; }
            if (ds & IN_AFTER) psp_after(d, c);
            if (ds & (IN_HOLD60 | IN_HALF60)) in_tick60(c, dw, ds);
        }
        if (kind == JAL || kind == JALR) { psp_call(c, tgt); pc = next; continue; }
        if (kind == BR) { pc = take ? tgt : next; continue; }
        if (kind == JR && rs == 31) {
            uint32_t ra = c.r[31];
            bool in = false;
            for (int i = 0; i < links; i++) in = in || link[i] == ra;
            if (!in) return;
            pc = ra;
            continue;
        }
        if (tgt < k.lo || tgt >= k.hi || (kind == JR && psp_resolve(tgt))) { psp_jump(c, tgt); return; }
        pc = tgt;
    }
}
