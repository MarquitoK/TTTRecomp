// Item 98, dragon balls of BT3 (mod with a DragonBalls folder): the balls owned, drawn in the main menu
struct DbSave { int balls = 0; };   // bits 0-6, as BT3's unlockFlags
static DbSave db_s;
static std::string db_path() { const char* e = getenv("TTT_SAVE_DIR"); return std::string(e && *e ? e : "save") + "/dragonballs.txt"; }
static bool db_on() {
    static int v = -1; static uint32_t at = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (v < 0 || vb - at > 600) { v = !psp_cr_file("DragonBalls/balls.png").empty(); at = vb; }
    return v > 0;
}
static void db_store() {
    if (FILE* f = fopen(db_path().c_str(), "w")) { fprintf(f, "%d\n", db_s.balls); fclose(f); }
    else printf("esferas: no se pudo guardar %s\n", db_path().c_str());
}
static void db_load() {
    static bool read = false;
    if (read) return;
    read = true;
    if (FILE* f = fopen(db_path().c_str(), "r")) { int b = 0; if (fscanf(f, "%d", &b) == 1) db_s.balls = b & 0x7F; fclose(f); }
}
// TTT_DB_BALLS=N or N+M (tests, never saved): the first N balls, M more at each visit to the main menu
static int db_test = -1;
static int db_balls() { db_load(); return db_test >= 0 ? (1 << db_test) - 1 : db_s.balls; }
static bool db_seven() { return db_on() && db_balls() == 0x7F; }
static bool db_visit() {
    if (!db_on()) return false;
    if (const char* e = getenv("TTT_DB_BALLS")) if (*e) {
        int n = 0, m = 0;
        sscanf(e, "%d+%d", &n, &m);
        db_test = std::max(0, std::min(7, db_test < 0 ? n : db_test + m));
    }
    int b = db_balls(), n = 0;
    for (int i = 0; i < 7; i++) n += b >> i & 1;
    printf("esferas: %d de 7 en el menu principal (0x%02X)%s\n", n, b, db_test >= 0 ? ", de prueba" : "");
    return b == 0x7F;
}
static uint32_t db_desc(uint32_t lang) {
    static const char* T[2] = {"The seven Dragon Balls are together.|Summon Shenron and make a wish.", "Las siete Esferas del Dragón están reunidas.|Invoca a Shenlong y pide un deseo."};
    cr_setup();
    uint32_t a = cr_u16(T[mpm_li(lang)], 13);
    for (uint32_t p = a; psp_l16(p); p += 2) if (psp_l16(p) == '|') psp_s16(p, '\n');
    return a;
}

static BhTex db_tex{0, 0, 0};
static uint32_t db_w = 0, db_vb = 0;
static float db_a = 0;
static void db_seen_menu(uint32_t w) { db_w = w; db_vb = psp_l32(0x08A78E14u); }
// BT3's tray (256x64) and balls (256x128) at twice their size on one 512x512 texture: smooth edges on a big window
static void db_twice(const std::vector<uint32_t>& s, int w, int h, uint32_t* d, int stride) {
    static const float K[2][4] = {{-0.0703125f, 0.8671875f, 0.2265625f, -0.0234375f}, {-0.0234375f, 0.2265625f, 0.8671875f, -0.0703125f}};
    for (int y = 0; y < 2 * h; y++) for (int x = 0; x < 2 * w; x++) {
        int bx = (x + 1) / 2 - 1, by = (y + 1) / 2 - 1;   // the pixel at the left of this half
        const float *kx = K[x & 1 ? 0 : 1], *ky = K[y & 1 ? 0 : 1];
        float c[4] = {0, 0, 0, 0};
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
            int X = bx - 1 + i, Y = by - 1 + j;
            if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
            uint32_t p = s[(size_t)Y * w + X];
            float a = kx[i] * ky[j] * (float)(p >> 24);
            c[3] += a;
            for (int q = 0; q < 3; q++) c[q] += a * (float)(p >> 8 * q & 0xFF);
        }
        uint32_t o = 0;
        if (c[3] >= 0.5f) {
            for (int q = 0; q < 3; q++) o |= (uint32_t)std::max(0.0f, std::min(255.0f, c[q] / c[3] + 0.5f)) << 8 * q;
            o |= (uint32_t)std::min(255.0f, c[3] + 0.5f) << 24;
        }
        d[(size_t)y * stride + x] = o;
    }
}
static bool db_pic() {
    if (db_tex.a) return true;
    static bool bad = false;
    if (bad) return false;
    std::vector<uint32_t> tray, balls, px(512 * 512, 0);
    int w = 0, h = 0, W = 0, H = 0;
    if (!sm_file(psp_cr_file("DragonBalls/tray.png"), tray, &w, &h) || w != 256 || h != 64 || !sm_file(psp_cr_file("DragonBalls/balls.png"), balls, &W, &H) || W != 256 || H != 128) {
        bad = true;
        printf("esferas: tray.png o balls.png no se pudo leer\n");
        return false;
    }
    uint32_t a = psp_alloc_try(512 * 512 * 4);
    if (!a) return false;
    db_twice(tray, w, h, px.data(), 512);
    db_twice(balls, W, H, px.data() + 128 * 512, 512);
    tn_edges(px, 512, 512);
    memcpy(psp_p(a), px.data(), px.size() * 4);
    db_tex = {a, 512, 512, 512, 512};
    return true;
}
// after the frame's scene: BT3's tray under the wheel, right of its arrow, with a slot per ball
static void db_draw(Ctx& c) {
    if (!db_w) return;
    if (psp_l32(0x08A78E14u) - db_vb > 3 || cr_w || tn_busy()) {   // out of the main menu: the texture goes back to the pool
        if (db_tex.a) { psp_free(db_tex.a); db_tex.a = 0; }
        db_w = 0; db_a = 0;
        return;
    }
    int own = db_balls(), st = mpm_cur_state(psp_l32(db_w + 0x78));
    db_a = st == 1 ? std::min(1.0f, db_a + 0.08f) : std::max(0.0f, db_a - 0.12f);
    if (db_a <= 0 || !db_pic()) return;
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    uint32_t list = mpm_call(c, 0x08838054u, 0);
    if (!list) return;
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
    float t = (float)(psp_time_us() / 1000 % 3600000) / 1000.0f;
    uint32_t al = (uint32_t)(255 * db_a) << 24;
    const float SX = 0.79f, SY = SX * 6.0f / 7.0f, X0 = 106.0f - 3 * SX, Y0 = 161.6f - 13 * SY + (1.0f - db_a) * 6.0f;   // screen units per BT3 pixel, corner of the tray's image
    bh_begin();
    bh_quad(&db_tex, 0, 512, 0, 128, X0, X0 + 256 * SX, Y0, Y0 + 64 * SY, al | 0xFFFFFFu);
    for (int pass = 0; pass < (own == 0x7F ? 2 : 1); pass++) for (int i = 0; i < 7; i++) {
        if (!(own >> i & 1)) continue;
        float k = own == 0x7F ? std::max(0.0f, std::sin(t * 4.0f - i * 0.7f)) : 0.0f;   // the seven together shine in turn
        float x = X0 + (46.0f + 21.8f * i) * SX, y = Y0 + 34.0f * SY, u = (float)(i % 4 * 128), v = (float)(128 + i / 4 * 128);
        uint32_t g = (uint32_t)(150 * k), col = pass ? al | g << 16 | g << 8 | g : al | 0xFFFFFFu;
        if (!pass || g) bh_quad(&db_tex, u, u + 128, v, v + 128, x - 32 * SX, x + 32 * SX, y - 32 * SY, y + 32 * SY, col, pass != 0);
    }
    bh_end();
    mpm_call(c, 0x08838120u, list);
    mpm_call(c, 0x08837F54u, 0x08B4E690u, list, 0);
}
