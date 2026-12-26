// Item 98, wish screen of the dragon balls (BT3 mode 70): its movies played by the port, 30 steps per second, under TTT's header and button bar
static const int WI_TITLE = 207;   // title of the header in the multiplayer pak, as TN_TITLE
enum { WP_OFF, WP_LOAD, WP_TALK, WP_SELECT, WP_CONFIRM, WP_DETAIL, WP_GET, WP_BYE, WP_CLOSE, WP_OUT };
enum { WK_ITEM, WK_MAP, WK_CHARA, WK_MONEY };
struct Wish { int kind, id; std::string name, desc; int cls, cost, type; bool own = false; std::string form; };   // own: already given, dimmed
struct WishScreen {
    int ph = WP_OFF, dragon = 0, most = 1, granted = 0, cur = 0, top = 0, out = 0, yes = 1, wait = 0, timer = 0, frames = 0, draws = 0, age = 0, bar = 0;
    bool want = false, scrolled = false, loaded = false, failed = false, shut = false, paid = false;
    uint32_t me = 0, loader = 0, hnd = 0, root = 0, hdr = 0, nav = 0, vb = 0, acc = 0, seen = 0;
    std::vector<Wish> w;
    TnMovie list, conf, help;
};
static WishScreen wi;
static bool wi_busy() { return wi.want || wi.ph != WP_OFF; }
static bool wi_shown() { return wi.ph != WP_OFF && psp_l32(0x08A78E14u) - wi.seen <= 3; }
static void wi_ask() { wi.want = true; }
static int wi_n() { return (int)wi.w.size(); }
static int wi_at(int i) { int n = wi_n(); return ((i % n) + n) % n; }
static void wi_say(int l) {
    char b[16];
    snprintf(b, sizeof b, "dbw_line_%02d", l);
    tn_say = l; tn_sayt = 0; tn_voiced = psp_cr_voice(b) >= 0;
    if (tn_voiced) cr_vplay_file(b, 5);
}
static void wi_music(const Ctx& c, bool on) { int id = psp_cr_voice("dbw_wish"); cr_music(c, on, id >= 0 ? (uint32_t)id : 0x112Au); }
static void wi_close(const Ctx& c, const char* why) {
    printf("esferas: pantalla de deseos cerrada (%s), %d fotogramas, %d dibujos\n", why, wi.frames, wi.draws);
    if (cr_vplay && psp_l32(CR_SND)) mpm_call(c, 0x0883A5A4u, psp_l32(CR_SND), 1);
    cr_vstop(); cr_vkill = false;
    wi_music(c, false);
    if (wi.me) {
        mpm_call(c, 0x089CFD08u, mpm_root(), wi.me);
        for (uint32_t ch : {wi.hdr, wi.nav}) {
            if (!ch) continue;
            mpm_call(c, 0x089CFD08u, wi.me, ch);
            uint32_t v = psp_l32(ch + 0x40) + 8;
            mpm_call(c, psp_l32(v + 4), ch + (uint32_t)(int32_t)(int16_t)psp_l16(v), 3);
        }
        if (wi.root) mpm_call(c, 0x089D248Cu, wi.root, 3);
        if (wi.hnd) mpm_call(c, 0x08840640u, 0x08B48200u, wi.hnd);
        if (wi.loader) mpm_call(c, 0x089D27D0u, wi.loader, 3);
        psp_s32(wi.me + 0x60, 0);
        mpm_call(c, 0x089D1590u, wi.me, 3);
    }
    wi = WishScreen();
    gw = TnMovie(); gw_list.clear(); gw_i = 0;
    tn_msg = TnMovie(); tn_d = TnData(); tn_dir = "Tournament/"; tn_say = -1;
    sm_release("deseos cerrado");
    cr_ret_to(c, CR_ITEM + 2);
}
// TTT's item (number from 1) that takes the place of BT3's one
static int wi_item(int id) {
    static const int M[6][2] = {{110, 68}, {58, 44}, {55, 40}, {122, 93}, {123, 94}, {124, 92}};
    for (auto& m : M) if (m[0] == id) return m[1];
    return 0;
}
// what they do in TTT, which has no texts for it (by item number)
static const char* wi_desc(int k) {
    static const struct { int k; const char* t[2]; } D[] = {
        {68, {"You cannot transform during battle.", "No puedes transformarte durante el combate."}},
        {44, {"Your maximum health goes up by 20000.", "Tu salud m\xC3\xA1xima aumenta en 20000."}},
        {40, {"Your health is steadily restored during battle.", "Tu salud se recupera poco a poco durante el combate."}},
        {93, {"Your aura becomes that of a Super Saiyan.", "Tu aura pasa a ser la de un S\xC3\xBAper Saiyajin."}},
        {94, {"Your aura becomes that of a Super Saiyan 3.", "Tu aura pasa a ser la de un S\xC3\xBAper Saiyajin 3."}},
        {92, {"Your aura turns violet-blue.", "Tu aura cambia a color violeta azulado."}}};
    for (auto& d : D) if (d.k == k) return d.t[sm_lang()];
    return "";
}
// id of the mod's folder of a map or character of BT3 (from 1)
static std::string wi_key(int kind, int id) {
    if (kind == WK_MAP) return id >= 1 && id <= 35 ? TR_MAPS[id - 1] : "";
    if (kind == WK_CHARA) for (auto& ch : roster::defs().chars) if (ch.sysid == id - 1) return ch.id;
    return "";
}
static bool wi_own(int kind, int id) {   // what no mod brings cannot be given: it counts as owned
    uint32_t s = psp_l32(0x08A7F708u);
    if (kind == WK_MONEY || !guest_ptr(s)) return false;
    if (kind == WK_ITEM) return psp_l8(s + 0x84 + (uint32_t)id - 1) != 0;
    if (kind == WK_MAP) {
        auto& d = stages::defs().maps;
        for (size_t j = 0; j < d.size(); j++) if (d[j].id == wi_key(kind, id)) return !st_closed(stages::OLD + (int)j);
        return true;
    }
    int m = roster::menu_of(id - 1);
    if (m < 0 || !ro_valid((uint32_t)m)) return true;
    if (int f = ro_force(m)) return f > 0;
    return psp_l32(s + 0x184 + ((uint32_t)m >> 5) * 4) >> (m & 31) & 1;
}
static void wi_give() {
    Wish& w = wi.w[(size_t)wi_at(wi.top + wi.cur)];
    static const int SECOND = 160;   // Future Gohan comes with his Super Saiyan
    gw_list.clear(); gw_i = 0;
    if (!wi.granted++ && db_test < 0) db_s.balls = 0;
    if (w.kind == WK_MONEY) gw_points(w.id);
    else if (w.kind == WK_ITEM) {
        uint32_t s = psp_l32(0x08A7F708u);
        if (guest_ptr(s)) psp_s8(s + 0x84 + (uint32_t)w.id - 1, 1);
        gw_list.push_back({w.type == 0 ? GW_SLOT : w.type == 1 ? GW_TEAM : GW_PLAN, 0, w.name, ""});
    } else {
        db_s.got.insert(wi_key(w.kind, w.id));
        gw_list.push_back({w.kind == WK_MAP ? GW_MAP : GW_CHARA, 0, w.name, ""});
        if (w.kind == WK_CHARA && w.id == SECOND && !wi_own(WK_CHARA, SECOND + 1)) { db_s.got.insert(wi_key(WK_CHARA, SECOND + 1)); gw_list.push_back({GW_CHARA, 0, w.name, w.form}); }
    }
    db_store(); db_sync(); tn_paid = false;
    w.own = wi_own(w.kind, w.id); wi.paid = true;
    printf("esferas: deseo concedido %s (%d de %d), en la partida %s, esferas 0x%02X\n", w.name.c_str(), wi.granted, wi.most, w.kind == WK_MONEY || w.own ? "si" : "NO", db_s.balls);
}
// the menu's unlock code opens the wishes too
static void wi_all() {
    db_load();
    if (db_on()) for (auto& l : tn_lines(psp_cr_file("DragonBalls/tables.txt"))) {
        size_t q = l.compare(0, 7, "dragon.") ? std::string::npos : l.find(' ');
        if (q == std::string::npos) continue;
        const char* p = l.c_str() + q;
        for (int kind, id, n = 0; sscanf(p, " %d:%d%n", &kind, &id, &n) == 2; p += n)
            for (int k = id; k <= id + (kind == WK_CHARA && id == 160); k++) { std::string s = wi_key(kind, k); if (!s.empty()) db_s.got.insert(s); }
        db_store();
    }
    db_sync();
}
static bool wi_list(const Ctx& c) {
    std::map<std::string, std::string> kv;
    for (const char* f : {sm_lang() ? "DragonBalls/es.txt" : "DragonBalls/en.txt", "DragonBalls/tables.txt"}) for (auto& l : tn_lines(psp_cr_file(f))) { size_t q = l.find('='); if (q != std::string::npos) kv[l.substr(0, q)] = l.substr(q + 1); }
    // TTT_DB_DRAGON=N (tests): the first dragon, the next one at each visit
    static int test = -1;
    const char* e = getenv("TTT_DB_DRAGON");
    if (e && *e) wi.dragon = test = test < 0 ? std::min(2, std::max(0, atoi(e))) : (test + 1) % 3;
    else wi.dragon = rand() % 100 < 50 ? 0 : 1;
    std::string t = kv["dragon." + std::to_string(wi.dragon)];
    const char* p = t.c_str(); char* q;
    wi.most = std::max(1, (int)strtol(p, &q, 10));
    uint32_t r = psp_l32(0x08A7F280u), pak = guest_ptr(r) ? psp_l32(r) : 0, tab = guest_ptr(pak) ? pak + (__builtin_bswap32(psp_l32(pak + 0x98)) & ~3u) : 0;
    static const int FIRST[3] = {0, 4, 11};
    for (int kind, id, n = 0; sscanf(q, " %d:%d%n", &kind, &id, &n) == 2 && wi_n() < 16; q += n) {
        Wish w{kind, id, kv["wish." + std::to_string(FIRST[wi.dragon] + wi_n())], "", 0, 0, 0};
        if (kind == WK_MONEY) w.name = std::to_string(id) + (sm_lang() ? " puntos D" : " D-Points");
        int k = kind == WK_ITEM ? wi_item(id) : 0;
        if (k) {
            std::string g = sm_u16(mpm_call(c, 0x0883EE74u, 0x16B3u + (uint32_t)k - 1, 0xFFFFFFFFu));
            if (!g.empty()) w.name = g;
            w.desc = wi_desc(k); w.id = k;
            if (guest_ptr(tab)) { uint32_t a = tab + (uint32_t)(k - 1) * 0x40; w.type = psp_l8(a); w.cls = psp_l8(a + 2); w.cost = std::min<int>(psp_l8(a + 3), 7); }
        }
        w.own = kind == WK_ITEM && !k ? true : wi_own(kind, w.id);
        if (kind == WK_CHARA) w.form = kv["form." + std::to_string(id)];   // of the next one, as numbered from 0
        printf("esferas: deseo %d, tipo %d, numero %d, %s%s\n", wi_n() + 1, kind, w.id, w.name.c_str(), w.own ? " (ya lo tiene)" : "");
        wi.w.push_back(w);
    }
    return wi_n() >= 4;
}
static void wi_open(const Ctx& c) {
    tn_setup();
    wi.ph = WP_LOAD; wi.vb = wi.seen = psp_l32(0x08A78E14u);
    tn_dir = "DragonBalls/"; tn_d = TnData(); tn_say = -1;
    if (!tn_data(sm_lang()) || !wi_list(c) || !tn_open_movie(wi.list, "list") || !tn_open_movie(wi.conf, "confirm") || !tn_open_movie(wi.help, "help") || !tn_open_movie(tn_msg, "msg")) { wi_close(c, "faltan archivos del mod"); return; }
    if (tn_d.movies.count("get")) tn_open_movie(gw, "get");
    uint32_t w = mpm_alloc(c, 0x80);
    if (!w) { wi_close(c, "sin memoria"); return; }
    mpm_call(c, 0x089D1538u, w);
    psp_s32(w + 0x40, tn_vt());
    wi.me = w;
    mpm_call(c, 0x089D0310u, mpm_root(), w, 0xFF, 0);
    printf("esferas: pantalla de deseos abierta, dragon %d, %d deseos, concede %d\n", wi.dragon, wi_n(), wi.most);
}
// button bar: confirm; confirm and back with the question open; back in the details
static void wi_bar(const Ctx& c, bool first = false) {
    int k = wi.ph == WP_CONFIRM ? 2 : wi.ph == WP_DETAIL ? 3 : 1;
    if (!wi.nav || (!first && k == wi.bar)) return;
    wi.bar = k;
    mpm_call(c, first ? 0x08A10CFCu : 0x08A10DE8u, wi.nav, mpm_slot(c, wi.root, S_GUIDE), k == 2 ? 2 : 1, tn_mem + (k == 1 ? 0x18C : 0x180));
}
static void wi_loaded(const Ctx& c, uint32_t w) {
    uint32_t pak = psp_l32(wi.loader + 0x14), lang = mpm_lang(c), tt = tn_mem + 0x140, nt = tn_mem + 0x180;
    if (!psp_l32(0x08B48A08u)) { psp_s32(0x08B48A08u, 1); mpm_call(c, 0x088402C0u, 0x08B48200u); }
    wi.hnd = mpm_call(c, 0x088404D8u, 0x08B48200u, pak, 97, 98 + lang);
    wi.root = wi.hnd ? mpm_alloc(c, 0x54) : 0;
    if (wi.root) { mpm_call(c, 0x089D1EE8u, wi.root, wi.hnd, 0, 2); mpm_state(c, wi.root, 1); }
    if (hud_has(pak, (uint32_t)WI_TITLE + 4)) {
        psp_s32(tt, (uint32_t)WI_TITLE); psp_s32(tt + 4, (uint32_t)WI_TITLE + 1 + lang); psp_s32(tt + 8, 0); psp_s32(tt + 12, 0);
        wi.hdr = mpm_alloc(c, 0x1FC);
        if (wi.hdr) { mpm_call(c, 0x08A2D7B4u, wi.hdr, pak, 74, 75, tt, 1); mpm_call(c, 0x089D0310u, w, wi.hdr, 0x80, 0); mpm_call(c, 0x08A2E0BCu, wi.hdr, 0, 0); }
    }
    psp_s32(nt, 6); psp_s32(nt + 4, 1); mpm_wf(nt + 8, 1.0f);
    psp_s32(nt + 12, 5); psp_s32(nt + 16, 0); mpm_wf(nt + 20, 1.0f);
    wi.nav = wi.root ? mpm_alloc(c, 0x25C) : 0;
    if (wi.nav) { mpm_call(c, 0x08A104B4u, wi.nav, pak, 73); mpm_call(c, 0x089D0310u, w, wi.nav, 0x80, 0); wi_bar(c, true); }
    wi.loaded = true;
    printf("esferas: cabecera 0x%08X%s, botones 0x%08X\n", wi.hdr, wi.hdr ? "" : " (el pak no tiene el titulo)", wi.nav);
}
static void wi_draw(const Ctx& c);
static bool wi_native(const Ctx& c, int k) {
    if (!wi.me) return false;
    if (k == TNN_LOAD) {
        wi.loader = mpm_alloc(c, 0x28);
        if (!wi.loader) { wi.loaded = wi.failed = true; return true; }
        mpm_call(c, 0x089D26A0u, wi.loader);
        mpm_call(c, 0x089D2828u, wi.loader, 56);
        mpm_call(c, 0x089D28A0u, wi.loader, MPM_NAT + 4 * TNN_PAK, c.r[4]);
        psp_s32(c.r[4] + 0x60, wi.loader);
    } else if (k == TNN_PAK) wi_loaded(c, c.r[4]);
    else if (k == TNN_DRAW) wi_draw(c);
    return true;
}
static void wi_plates(TnMovie& v, const char* fmt, int n, int on) {
    char s[32];
    for (int i = 0; i < n; i++) { snprintf(s, sizeof s, fmt, i + 1); v.m.clip_go(s, i == on ? "fl_on_start" : "fl_off"); }
}
static void wi_plate(TnMovie& v, const char* fmt, int i, const char* label) { char s[32]; snprintf(s, sizeof s, fmt, i + 1); v.m.clip_go(s, label); }
static const char *const WI_ROW = "mc_menu_plate_%d", *const WI_ASK = "mc_reconfir_plate_%d";
static void wi_move(const Ctx& c, int d) {
    wi_plate(wi.list, WI_ROW, wi.cur, "fl_off_start");
    wi.cur += d;
    if (wi.cur < 0 || wi.cur > 3) {   // the row that leaves goes on in the fifth plate
        wi.cur = d < 0 ? 0 : 3;
        wi.top = wi_at(wi.top + d); wi.out = wi_at(d < 0 ? wi.top + 4 : wi.top - 1);
        wi.list.m.go(d < 0 ? "fl_list_down" : "fl_list_up"); wi.list.m.advance();
        wi_plates(wi.list, WI_ROW, 5, -1);
        wi.scrolled = true;
    }
    wi_plate(wi.list, WI_ROW, wi.cur, "fl_on_start");
    mpm_sfx(c, 1, 3);
}
static const Wish& wi_cur() { return wi.w[(size_t)wi_at(wi.top + wi.cur)]; }
static void wi_no(const Ctx& c) { if (!tn_play("1_07")) mpm_sfx(c, 1, 0); }   // a dimmed answer
static void wi_input(const Ctx& c) {
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    bool ok = pr & psp_l32(0x08A793D4u), back = pr & psp_l32(0x08A793D0u), item = wi_cur().kind == WK_ITEM;
    int v = rep & 8 ? -1 : rep & 4 ? 1 : 0;
    switch (wi.ph) {
        case WP_TALK:
            if (!wi.list.on) { if (tn_idle() || ok) { wi.list.on = true; if (ok) mpm_sfx(c, 1, 6); } }
            else if (wi.list.m.pad) { wi_plate(wi.list, WI_ROW, 0, "fl_on_start"); wi.ph = WP_SELECT; }
            break;
        case WP_SELECT:
            if (v) wi_move(c, v);
            else if (ok) {
                wi_plate(wi.list, WI_ROW, wi.cur, "fl_ok");
                wi.yes = 1; wi.conf.on = true;
                wi.conf.m.go("fl_window_in"); wi.conf.m.advance(); wi_plates(wi.conf, WI_ASK, 3, wi.yes);
                wi.ph = WP_CONFIRM; mpm_sfx(c, 1, 6);
            }
            break;
        case WP_CONFIRM:
            if (v) { wi_plate(wi.conf, WI_ASK, wi.yes, "fl_off_start"); wi.yes = (wi.yes + v + 3) % 3; wi_plate(wi.conf, WI_ASK, wi.yes, "fl_on_start"); mpm_sfx(c, 1, 3); }
            else if (ok && wi.yes == 2) {
                wi_plate(wi.conf, WI_ASK, 2, "fl_ok");
                if (!item) { wi_no(c); break; }
                wi.help.on = true; wi.help.m.go("fl_details_in"); wi.ph = WP_DETAIL; mpm_sfx(c, 1, 6);
            } else if (ok && wi.yes == 0 && wi_cur().own) { wi_plate(wi.conf, WI_ASK, 0, "fl_ok"); wi_no(c); }
            else if (ok || back) {
                bool yes = ok && wi.yes == 0;
                if (ok) wi_plate(wi.conf, WI_ASK, wi.yes, "fl_ok");
                wi.conf.m.go("fl_window_out");
                if (yes) { wi_give(); if (gw_open()) gw.m.advance(); wi.shut = false; wi_say((wi.dragon == 1 ? 12 : 4) + rand() % 2); }
                wi.ph = yes ? WP_GET : WP_SELECT; mpm_sfx(c, 1, yes ? 6 : 0);
            }
            break;
        case WP_DETAIL:
            if (ok || back) { wi.help.m.go("fl_details_out"); wi.ph = WP_CONFIRM; mpm_sfx(c, 1, 0); }
            break;
        case WP_GET:
            if (gw.on) {
                if (!gw_end()) break;
                if (!wi.shut) {
                    if (!ok && !back) break;
                    mpm_sfx(c, 1, 6);
                    if (gw_more()) gw_open(); else { gw.m.go("fl_get_out"); wi.shut = true; }
                    gw.m.advance();
                    break;
                }
                gw.on = false;
            } else if (!ok && !back && !tn_idle()) break;
            if (wi.granted < wi.most) { wi.ph = WP_SELECT; break; }
            wi_say(wi.dragon == 1 ? 15 : 7);
            wi.list.m.go("fl_out"); wi.scrolled = false; wi.ph = WP_BYE;
            break;
        case WP_BYE:
            if (!ok && !tn_idle()) break;
            tn_msg.m.go("fl_l_out"); wi.timer = 40; wi.ph = WP_CLOSE;
            break;
    }
}
// once per frame, from the pad read
static void wi_frame(const Ctx& c) {
    if (wi.want) { wi.want = false; if (wi.ph == WP_OFF) wi_open(c); }
    if (wi.ph == WP_OFF) return;
    uint32_t vb = psp_l32(0x08A78E14u), dv = std::min(vb - wi.vb, 8u);
    wi.vb = wi.seen = vb; wi.frames++;
    cr_vtick(c);
    if (wi.ph != WP_LOAD) wi_music(c, wi.ph != WP_OUT);
    if (wi.ph == WP_LOAD) {
        psp_gpu_fade(1, 1);
        if (!wi.loaded) return;
        if (wi.failed) { wi_close(c, "sin memoria"); return; }
        mpm_advance(c, wi.root);
        bool rdy = !psp_l32(0x08A79400u) && sm_white() != nullptr;
        for (const TnMovie* v : {&wi.list, &wi.conf, &wi.help, &tn_msg, &gw}) rdy = tn_ready(*v) && rdy;
        if ((!rdy || ++wi.age < 16) && ++wi.wait < 300) return;   // the bar's own start blackens the screen once: it stays unseen
        printf("esferas: texturas de los deseos %s en %d fotogramas\n", rdy ? "listas" : "incompletas", wi.wait);
        tn_msg.on = true; tn_msg.m.go("fl_l_in");
        wi_say(wi.dragon == 1 ? 8 + rand() % 2 : 2 * (rand() % 2));
        wi.ph = WP_TALK;
        psp_gpu_fade(0, 667);
        return;
    }
    if (wi.paid && !psp_l32(0x08A79400u)) { wi.paid = false; mpm_call(c, 0x088512ACu, 0); }   // the game's own autosave
    mpm_advance(c, wi.root);
    if (wi.ph == WP_OUT) {
        psp_gpu_fade(1, 667);
        if ((psp_gpu_fade_now() >= 1 && !wi.paid) || ++wi.wait > 700) wi_close(c, "fin");
        return;
    }
    tn_sayt += (int)dv;
    wi_input(c);
    wi_bar(c);
    wi.acc += dv;
    for (; wi.acc >= 2; wi.acc -= 2) {
        for (TnMovie* v : {&wi.list, &wi.conf, &wi.help, &tn_msg, &gw}) if (v->on) v->m.advance();
        if (wi.ph == WP_CLOSE && --wi.timer < 0) { wi.ph = WP_OUT; wi.wait = 0; }
    }
}

// half a texel inside its cell: the smoothing took the colour of the next cell, or of the opposite edge, into a thin line
static void wi_quad(const TnMovie& v, fod::Quad q, const TnXf& f) {
    if (q.img >= 0) { q.uv[0] += 0.5f; q.uv[1] += 0.5f; q.uv[2] -= 0.5f; q.uv[3] -= 0.5f; }
    tn_quad(v, q, f);
}
static const TnXf WI_MID = {TN_SX, TN_RX / 2, TN_SY, 0};
static uint32_t wi_col(const fod::Quad& q, float k = 1) { uint32_t g = (uint32_t)(255 * k); return (uint32_t)std::min(255, q.c[3] * 255 / 128) << 24 | g << 16 | g << 8 | g; }
static void wi_text(const Ctx& c, const fod::Quad& q, const std::string& s, float x, float y, float room, int buf, float k = 1) {   // x, y = middle of the line's left edge
    uint32_t font = psp_l32(0x08A78EECu);
    uint32_t col = wi_col(q, k), st = cr_scratch() + 0x40;
    if (!font || s.empty() || (col >> 24) < 8) return;   // a movie that has gone out leaves its text slots there, transparent
    mpm_call(c, 0x08832448u, font);
    uint32_t a = cr_u16(s, buf);
    float w = (float)(int)mpm_call(c, 0x08831F68u, font, a), z = w > room ? room / w : 1.0f;
    psp_s32(st, 0); psp_s32(st + 4, 0); psp_s32(st + 8, col); psp_s32(st + 0xC, 1);
    psp_s32(st + 0x10, 1); psp_s32(st + 0x14, 1); psp_s32(st + 0x18, (col & 0xFF000000u) | 0x404040u); psp_s32(st + 0x1C, 2);
    mpm_call(c, 0x088321ECu, font, st);
    float ksx = cl_sx, ksy = cl_sy, kax = cl_ax, kay = cl_ay;
    int X = (int)x, Y = (int)(y - 7.5f * z);
    cl_sx = cl_sy = z; cl_ax = (float)X; cl_ay = (float)Y; cl_gu_on = z != 1.0f;
    mpm_call(c, 0x08832530u, font, (uint32_t)X, (uint32_t)Y, a, 0xFFFFFFFFu, 0xFFFFFFFFu);
    cl_gu_on = false; cl_sx = ksx; cl_sy = ksy; cl_ax = kax; cl_ay = kay;
    psp_s32(st + 8, 0xFFFFFFFFu); psp_s32(st + 0xC, 0); psp_s32(st + 0x18, 0xFF404040u); psp_s32(st + 0x1C, 0);
    mpm_call(c, 0x088321ECu, font, st);
    mpm_call(c, 0x08832500u, font);
}
static void wi_list_draw(const Ctx& c) {
    if (!wi.list.on) return;
    fod::Movie& m = wi.list.m;
    char s[32];
    m.uv("mc_yajirusi_icon_up", 0, 32, 32, 32); m.uv("mc_yajirusi_icon_down", 32, 32, 32, 32); m.mark("mc_menu_text_off");
    auto row = [&](int i) { return wi_at(i == 4 ? wi.out : wi.top + i); };
    for (int i = 0; i < 5; i++) {
        const Wish& w = wi.w[(size_t)row(i)];
        snprintf(s, sizeof s, WI_ROW, i + 1);
        float u = w.kind == WK_MAP ? 64.0f : w.kind == WK_ITEM ? (w.cls == 0 ? 192.0f : w.cls == 2 ? 64.0f : 128.0f) : 0.0f, v = w.kind == WK_MAP || w.kind == WK_CHARA ? 64.0f : 0.0f;
        m.uv("mc_icon_play", u, v, 64, 64, s);
        m.show(s, i < 4 || wi.scrolled); m.color(s, w.own ? 0.5f : 1.0f);
    }
    tn_q.clear(); m.draw(tn_q);
    auto plate = [&](const fod::Quad& q) { int r = 0; return q.top >= 0 && sscanf(m.clips[(size_t)q.top].name.c_str(), WI_ROW, &r) == 1 ? r : 0; };
    const uint32_t Y0 = (uint32_t)(106 * TN_SY), H = (uint32_t)(180 * TN_SY + 0.5f);
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2 && !plate(q)) wi_quad(wi.list, q, WI_MID);
    bh_end();
    mpm_call(c, 0x08A6495Cu, 0, Y0, 480, H);
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2 && plate(q)) wi_quad(wi.list, q, WI_MID);
    bh_end();
    for (auto& q : tn_q) if (int r = q.img == -2 ? plate(q) : 0) { const Wish& w = wi.w[(size_t)row(r - 1)]; wi_text(c, q, w.name, q.p[0][0] * TN_SX + WI_MID.ox + 4, (q.p[0][1] + 9) * TN_SY, 262, r - 1, w.own ? 0.5f : 1.0f); }
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
}
static void wi_conf_draw() {
    if (!wi.conf.on) return;
    fod::Movie& m = wi.conf.m;
    char s[32];
    for (int i = 0; i < 3; i++) {
        snprintf(s, sizeof s, WI_ASK, i + 1);
        m.uv("mc_reconfir_text_on", 0, 32.0f * i, 256, 32, s); m.uv("mc_reconfir_text_off", 0, 32.0f * i, 256, 32, s);
        m.color(s, i == 2 ? (wi_cur().kind == WK_ITEM ? 1.0f : 0.5f) : i == 0 && wi_cur().own ? 0.5f : 1.0f);
    }
    tn_q.clear(); m.draw(tn_q);
    bh_begin();
    for (auto& q : tn_q) wi_quad(wi.conf, q, WI_MID);
    bh_end();
}
static void wi_help_draw(const Ctx& c) {
    if (!wi.help.on) return;
    fod::Movie& m = wi.help.m;
    const Wish& w = wi_cur();
    m.mark("mc_dammy_text_1"); m.mark("mc_dammy_text_2");
    m.uv("mc_icon_item_potara", std::min(w.cls, 3) * 64.0f, 0, 64, 64);
    m.show("mc_icon_item_cost", w.cost > 0); m.uv("mc_icon_item_cost", (w.cost - 1) * 32.0f, w.type * 42.0f, 32, 42);
    m.show("mc_item_details_icon", false);
    tn_q.clear(); m.draw(tn_q);
    const TnXf full{480.0f / 512.0f, 0, TN_SY, 0};
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2) wi_quad(wi.help, q, q.img == 0 ? full : WI_MID);
    bh_end();
    uint32_t font = psp_l32(0x08A78EECu);
    for (auto& q : tn_q) {
        if (q.img != -2 || !font) continue;
        float x = q.p[0][0] * TN_SX + WI_MID.ox, y = q.p[0][1] * TN_SY;
        if (m.clips[(size_t)q.clip].name == "mc_dammy_text_1") { wi_text(c, q, w.name, x + 16, y + 4, 220, 5); continue; }
        static CrWrap wk;
        mpm_call(c, 0x08832448u, font);
        std::vector<std::string> ls = cr_wrap(c, font, w.desc, 296, 1.0f, wk);
        mpm_call(c, 0x08832500u, font);
        for (size_t i = 0; i < ls.size() && i < 8; i++) wi_text(c, q, ls[i], x, y + 10 + 17.0f * (float)i, 300, 20 + (int)i);
    }
}
static void wi_draw(const Ctx& c) {
    if (wi.root) mpm_draw_holder(c, wi.root);   // shows nothing: it places the button bar
    if (wi.ph <= WP_LOAD) return;
    wi.draws++; sm_frame++;
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
    bh_begin();
    if (const BhTex* t = sm_white()) bh_quad(t, 1, 7, 1, 7, 0, 480, 0, 272, 0xFF1C100Au);   // until the dragon's scene is behind
    bh_end();
    wi_list_draw(c);
    tn_msg.m.mark("mc_message_text");
    tn_msg_draw(c);
    wi_conf_draw();
    wi_help_draw(c);
    if (gw.on) { gw_set(); bh_begin(); gw_draw(); bh_end(); }
}
