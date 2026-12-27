#pragma once
// Character Reference tab of the mod creator (Select screen page): voice actor, introduction and Chi-Chi's comment of a character, EN / ES.
// Only offered while the Character Reference mod runs in the game; saved in CharRef/characters.txt (disc/charref_def.h).
// The texts of an edited mod are kept on save even without the tab.
int psp_cr_pak();
std::string psp_cr_file(const std::string& rel);
static int rc_l = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH ? 1 : 0;   // language being edited
static const int RC_EDIT[charref::KINDS] = {IDR_CRV, IDR_CRP, IDR_CRC};
static const int RC_Y[charref::KINDS] = {192, 256, 508}, RC_H[charref::KINDS] = {30, 218, 104};   // label row, height of the box under it
static const wchar_t* const RC_NAME[charref::KINDS] = {L"Voice actor", L"Introduction", L"Chi-Chi's comment"};
static std::wstring rc_hint[charref::KINDS];   // gray text of an empty box
static WNDPROC rc_ml_old = nullptr;

static bool rc_on() { return psp_cr_pak() >= 0 && (!psp_cr_file("CharRef/en.txt").empty() || !psp_cr_file("CharRef/es.txt").empty()); }
static std::string rc_default(int s, int k, int l) {   // the text of the Character Reference mod, "" for a new character
    static std::map<int, std::array<std::string, charref::KINDS>> t[2];
    static std::string from[2];
    std::string p = psp_cr_file(std::string("CharRef/") + charref::LANG[l] + ".txt");
    if (p != from[l]) { from[l] = p; t[l] = p.empty() ? std::map<int, std::array<std::string, charref::KINDS>>() : charref::base(p); }
    int id = re_final(s);
    if (id < 0 || id >= roster::SYS) return "";
    auto it = t[l].find(id);
    return it == t[l].end() ? "" : it->second[k];
}
static std::string rc_own(int s, int k, int l) { auto it = re_ref.find(s); return it == re_ref.end() ? "" : it->second.t[k][l]; }
static std::string rc_text(int id) {
    HWND e = GetDlgItem(cm, id);
    std::wstring w((size_t)GetWindowTextLengthW(e) + 1, 0);
    w.resize((size_t)GetWindowTextW(e, &w[0], (int)w.size()));
    std::string o;
    for (char ch : mw_u8(w.c_str())) if (ch != '\r') o += ch;
    return charref::trim(o);
}
static void rc_set(int id, const std::string& t) {
    std::string o;
    for (char ch : t) { if (ch == '\n') o += '\r'; o += ch; }
    SetWindowTextW(GetDlgItem(cm, id), mw_w(o).c_str());
}
static LRESULT CALLBACK rc_ml_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    LRESULT r = CallWindowProcW(rc_ml_old, h, m, w, l);
    if (m == WM_PAINT && GetWindowTextLengthW(h) == 0) {
        RECT b; SendMessageW(h, EM_GETRECT, 0, (LPARAM)&b);
        HDC dc = GetDC(h);
        SetBkMode(dc, TRANSPARENT);
        rv_text(dc, rc_hint[GetDlgCtrlID(h) == IDR_CRP ? charref::PROFILE : charref::COMMENT], b, THEME_TEXT2, theme_f_normal, DT_LEFT | DT_TOP | DT_WORDBREAK);
        ReleaseDC(h, dc);
    }
    return r;
}
static void rc_controls() {
    const wchar_t* LN[2] = {TR(L"English"), L"Espa\x00F1ol"};
    for (int l = 0; l < 2; l++) cm_ctl(L"BUTTON", LN[l], BS_OWNERDRAW | WS_TABSTOP, 884 + 100 * l, 152, 94, 28, IDR_CRL0 + l);
    for (int k = 0; k < charref::KINDS; k++) {
        DWORD st = k == charref::VOICE ? ES_AUTOHSCROLL : ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL;
        HWND e = cm_ctl(L"EDIT", L"", st | WS_TABSTOP, 888, RC_Y[k] + 25, 372, RC_H[k] - 6, RC_EDIT[k]);
        SendMessageW(e, EM_SETLIMITTEXT, k == charref::VOICE ? 60 : k == charref::PROFILE ? 3000 : 700, 0);
        if (k != charref::VOICE) { theme_control(e); rc_ml_old = (WNDPROC)SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)rc_ml_proc); }
        cm_ctl(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 1184, RC_Y[k] - 3, 80, 22, IDR_CRR0 + k);
    }
}
static void rc_states(int s, bool all = true) {   // Restore / Clear only on the texts this mod changes
    static int was[charref::KINDS];
    for (int k = 0; k < charref::KINDS; k++) {
        bool own = s >= 0 && !rc_own(s, k, rc_l).empty();
        int now = own + (k == charref::COMMENT ? 2 * (int)charref::pages(rc_text(IDR_CRC)).size() : 0);
        if (!all && now == was[k]) continue;   // typing: the row is painted again only when it changes
        was[k] = now;
        if (own) re_set_text(IDR_CRR0 + k, rc_default(s, k, rc_l).empty() ? TR8("Clear") : TR8("Restore"));
        re_show(IDR_CRR0 + k, own);
        RECT r = {E(884), E(RC_Y[k] - 4), E(1180), E(RC_Y[k] + 20)};
        InvalidateRect(cm, &r, TRUE);
    }
}
static void rc_panel(int s) {   // re_filling is on
    bool on = s >= 0 && rc_on();
    for (int l = 0; l < 2; l++) {
        HWND b = GetDlgItem(cm, IDR_CRL0 + l);
        if (l == rc_l) theme_primary.insert(b); else theme_primary.erase(b);
        re_show(IDR_CRL0 + l, on); InvalidateRect(b, nullptr, TRUE);
    }
    for (int k = 0; k < charref::KINDS; k++) {
        re_show(RC_EDIT[k], on);
        if (!on || re_page != 3) continue;
        std::string v = rc_own(s, k, rc_l), other = rc_own(s, k, 1 - rc_l);
        if (v.empty()) v = rc_default(s, k, rc_l);
        rc_hint[k] = !other.empty() ? mw_w(other) : TR(L"Generic text");
        if (k == charref::VOICE) SendMessageW(GetDlgItem(cm, IDR_CRV), EM_SETCUEBANNER, TRUE, (LPARAM)rc_hint[k].c_str());
        if (rc_text(RC_EDIT[k]) != v) rc_set(RC_EDIT[k], v);
        InvalidateRect(GetDlgItem(cm, RC_EDIT[k]), nullptr, TRUE);
    }
    rc_states(on ? s : -1);
}
static void rc_paint(HDC dc, int s) {
    SetBkMode(dc, TRANSPARENT);
    for (int k = 0; k < charref::KINDS; k++) {
        RECT t = {E(884), E(RC_Y[k] - 2), E(1070), E(RC_Y[k] + 18)};
        rv_text(dc, TR(RC_NAME[k]), t, THEME_TEXT, theme_f_bold);
        theme_frame_e(dc, 884, RC_Y[k] + 22, 380, RC_H[k]);
        if (k != charref::COMMENT) continue;
        int n = (int)charref::pages(rc_text(IDR_CRC)).size();   // how many balloons Chi-Chi needs
        if (n < 2) continue;
        RECT c = {E(1070), t.top, E(rc_own(s, k, rc_l).empty() ? 1264 : 1174), t.bottom};
        rv_text(dc, std::to_wstring(n) + TR(L" messages"), c, THEME_TEXT2, theme_f_normal, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}
static bool rc_command(int id, int code, int s) {
    if (code == BN_CLICKED && (id == IDR_CRL0 || id == IDR_CRL1)) { rc_l = id - IDR_CRL0; re_panel(); return true; }
    if (code == BN_CLICKED && id >= IDR_CRR0 && id < IDR_CRR0 + charref::KINDS) {
        auto it = re_ref.find(s);
        if (it != re_ref.end()) { it->second.t[id - IDR_CRR0][rc_l].clear(); if (!it->second.any()) re_ref.erase(it); }
        re_panel();
        SetFocus(GetDlgItem(cm, RC_EDIT[id - IDR_CRR0]));
        return true;
    }
    for (int k = 0; k < charref::KINDS; k++) {
        if (id != RC_EDIT[k]) continue;
        if (code != EN_CHANGE || s < 0) return true;
        std::string v = rc_text(id);
        if (v == rc_default(s, k, rc_l)) v.clear();
        if (!v.empty()) re_ref[s].t[k][rc_l] = v;
        else { auto it = re_ref.find(s); if (it != re_ref.end()) { it->second.t[k][rc_l].clear(); if (!it->second.any()) re_ref.erase(it); } }
        if (k != charref::VOICE && GetWindowTextLengthW(GetDlgItem(cm, id)) < 2) InvalidateRect(GetDlgItem(cm, id), nullptr, TRUE);
        rc_states(s, false);
        return true;
    }
    return false;
}
static void rc_load(const std::string& dir) {
    for (auto& e : charref::read(dir + "/CharRef/characters.txt")) {
        int s = -1;
        bool num = !e.id.empty() && e.id.find_first_not_of("0123456789") == std::string::npos;
        if (e.orig) { if (num && roster::vanilla(atoi(e.id.c_str()))) s = atoi(e.id.c_str()); }
        else for (auto& c : re_chars) if (c.keyed ? roster::low(c.id) == roster::low(e.id) : num && c.sysid == atoi(e.id.c_str())) s = c.sysid;
        if (s >= 0) re_ref[s] = e.x; else rc_other.push_back(e);
    }
}
static bool rc_export(const ReAdd& add, int& files) {
    std::vector<charref::Entry> v;
    for (auto& x : re_ref) {
        if (!x.second.any()) continue;
        ReChar* c = re_find(x.first);
        if (!c && !roster::vanilla(x.first)) continue;
        charref::Entry e;
        e.orig = !c; e.id = c && c->keyed ? c->id : std::to_string(x.first); e.x = x.second;
        v.push_back(e);
    }
    v.insert(v.end(), rc_other.begin(), rc_other.end());
    if (v.empty()) return true;
    std::string t = charref::write(v);
    files++;
    return add("CharRef/characters.txt", std::vector<uint8_t>(t.begin(), t.end()));
}
