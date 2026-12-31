#pragma once
#include <cstdint>
// What the techniques fan of the screen controls shows; written by the battle (charge_list.inc)
struct TouchForm { int act, cost, ok, id; char name[64]; };
struct TouchRows {
    int n = 0, kind[6] = {}, cost[6] = {};   // kind: 0..2 skill plain, up, down; 3..5 attack plain, up, down
    bool lock[6] = {}; char name[6][64] = {};
    int nt = 0; TouchForm form[10] = {};   // transformations (0..3) and fusions (10..12) of the fighter
    bool combo = false; int foes = 0; bool mate = false; uint32_t vb = 0;
};
inline TouchRows psp_touch_rows;
