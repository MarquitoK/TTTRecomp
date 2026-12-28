// ranked with mods that are not allowed: the game changes to a session without them and back when the player leaves the ranked tabs (ui/session_swap.h)
bool psp_ranked_env();
bool psp_swap_hidden();
bool psp_swap_failed();
bool psp_swap_args(int* rank, int* mode, int* partner, int* row);
void psp_swap_request(bool rank, int mode, int partner, int row);
void psp_swap_ready();
extern volatile uint32_t psp_ctrl_inject;

static bool sw_ranked(const Ctx& c) {
    if (psp_ranked_env() || !strcmp(net_online_rank_mods(), "0") || psp_swap_failed()) return false;
    if (!*net_online_account()) { mo_deny(c, MM_NEEDACC); return true; }
    mpm_sfx(c, 1, 6);
    mo_grp_leave("cambia a la sesion clasificatoria");
    net_online_stop();
    psp_swap_request(true, mo_omode, mo_ogrp, mo_osel);
    return true;
}

// back to the session with every mod: 0 main menu, 1 Multiplayer, 2 the rooms tab
static bool sw_leave(int to) {
    if (!psp_ranked_env() || psp_swap_failed()) return false;
    psp_swap_request(false, to, 0, 0);
    return true;
}

enum { SW_START, SW_MENU, SW_SCREEN, SW_ACT, SW_PRESS, SW_IDLE };
static void sw_tick(Ctx& c) {
    static int st = -1, f = 0, mode = 0, partner = 0, row = 0, rank = 0, out = 0, away = 0;
    static std::chrono::steady_clock::time_point t0;
    if (st < 0) { st = psp_swap_hidden() ? SW_START : SW_IDLE; psp_swap_args(&rank, &mode, &partner, &row); t0 = std::chrono::steady_clock::now(); }
    static uint32_t vb0 = 0;   // once per frame, whichever of its callers runs
    uint32_t vb = psp_l32(0x08A78E14u);
    if (vb == vb0) return;
    vb0 = vb;
    int b = psp_bank_current(), idx = b >= 0 ? BANKS[b].indice : -1;
    f++;
    if (st == SW_IDLE) {   // any other way back to the main menu
        if (!psp_ranked_env() || psp_swap_failed()) return;
        // the rooms tab is not ranked; a search or a group keeps the session, and passing over the tab to the ranking does not count
        bool rooms = mpm_w && mpm_phase == PH_NORMAL && ((mpm_scr == 2 && mo_tab == TB_ROOMS) || mpm_scr == 3) && !mo_mm && !mo_mm_wgrp && !mo_mm_grp && mo_op == MOP_NONE && mo_kph == KP_OFF && !mo_role;
        away = rooms ? away + 1 : 0;
        if (away == 20) { net_online_stop(); sw_leave(2); return; }
        bool menu = idx == 16 && mpm_mode == MP_OFF && !mpm_w && !mpm_battle && !mpm_back_local && !mpm_back_online && !mpm_after_surv && !lmp_cfg_on && !net_online_on() && !mo_role;
        out = menu ? out + 1 : 0;
        if (out == 90) { printf("cambio: menu principal en la sesion clasificatoria\n"); sw_leave(0); }
        return;
    }
    if (st < SW_ACT && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > 25) {
        printf("cambio: sin llegar al menu tras 25 s (paso %d, banco %d)\n", st, idx);
        psp_ctrl_inject = 0; psp_swap_ready(); st = SW_IDLE;
        return;
    }
    switch (st) {
    case SW_START: {
        if (idx == 16) { psp_ctrl_inject = 0; st = SW_MENU; f = 0; break; }
        int ph = f % 40;   // Start, then Cross: credits, press start, Continue
        psp_ctrl_inject = (idx == 6 || idx == 12) && !ac_busy() ? (ph < 4 ? 0x0008u : ph >= 20 && ph < 24 ? 0x4000u : 0u) : 0u;
        break;
    }
    case SW_MENU:
        if (idx != 16) { f = 0; break; }
        if (f < 45 || ac_busy()) break;
        if (!rank && !mode) { psp_swap_ready(); st = SW_IDLE; break; }
        {
            uint32_t mgr = psp_l32(0x08A7EA50u);
            mpm_back_online = rank || mode == 2;
            mpm_callf(c, 0x0883A6E8u, psp_l32(0x08A78EE8u), 0, 1000.0f);
            mpm_scene_prep(c, mgr, 4);
            st = SW_SCREEN; f = 0;
            mpm_call(c, 0x089C34ACu, mgr, 4);
        }
        break;
    case SW_SCREEN:
        if (mpm_scr != (rank || mode == 2 ? 2 : 0) || mpm_phase != PH_NORMAL || !mpm_w) { f = 0; break; }
        if (f == 1) {
            if (rank) { mo_omode = mode; mo_ogrp = partner; mo_osel = row; }
            else if (mode == 2) mo_tab = TB_ROOMS;
            else if (!mpm_online_locked()) mpm_sel = 2;
        }
        if (f < 4) break;
        psp_swap_ready(); st = rank ? SW_ACT : SW_IDLE; f = 0;
        break;
    case SW_ACT:   // the button that asked for the change is pressed again, now without the blocked mods
        if (psp_swap_hidden()) { f = 0; break; }
        if (mpm_scr != 2 || mpm_phase != PH_NORMAL || mo_tab != TB_RANKED || f > 300) { st = SW_IDLE; break; }
        if (f < 20 || !*net_online_account()) break;
        psp_ctrl_inject = 0x4000u; st = SW_PRESS; f = 0;
        break;
    case SW_PRESS:
        if (f >= 3) { psp_ctrl_inject = 0; st = SW_IDLE; }
        break;
    }
}
