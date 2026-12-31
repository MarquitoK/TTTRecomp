// Advance of each letter of the game's fonts (.dat) taken from the xadvance of games/ttt/fonts/text_00x/font.fnt, in whole pixels
// (xadvance / scale). Written in the loaded copy of the .dat before the game measures or draws a text; the file is not touched.
// Font object (o = [[0x08A78EEC]] + 0x8800 + 4 * font): +8 .dat, +12 records. The .dat: +0 bits, +1 height, +2 records,
// +4 records of each of the 16 groups (code & 15), +36 records of 10 bytes: u16 code, s8 advance, ...
static bool guest_ptr_t(uint32_t p);   // traces.inc
struct FontAdv {
    std::vector<std::pair<uint32_t, int>> adv;   // code, pixels
    uint32_t dat = 0, mark = 0;                  // .dat already done and one byte changed in it: tells when the game loads it again
    int mark_v = 0;
};
static void font_adv_read(FontAdv& f, const std::string& dir) {
    int scale = 4;
    char line[512];
    if (FILE* fp = fopen((dir + "/style.txt").c_str(), "r")) {
        while (fgets(line, sizeof line, fp)) if (sscanf(line, "scale=%d", &scale) == 1) break;
        fclose(fp);
    }
    if (scale < 1) scale = 1;
    FILE* fp = fopen((dir + "/font.fnt").c_str(), "r");
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        const char* a = strncmp(line, "char id=", 8) ? nullptr : strstr(line, " xadvance=");
        if (a) f.adv.push_back({(uint32_t)atoi(line + 8), std::max(0, std::min(32, (atoi(a + 10) + scale / 2) / scale))});
    }
    fclose(fp);
}
static void font_adv() {
    static FontAdv fonts[3];
    static bool ready = false;
    static const char* NM[3] = {"text_004", "text_005", "text_006"};
    if (!ready) {
        ready = true;
        for (int i = 0; i < 3; i++) font_adv_read(fonts[i], std::string("../../games/ttt/fonts/") + NM[i]);
    }
    uint32_t o = psp_l32(0x08A78EECu);
    if (!guest_ptr_t(o) || !guest_ptr_t(o = psp_l32(o))) return;
    for (int i = 0; i < 3; i++) {
        FontAdv& f = fonts[i];
        uint32_t obj = psp_l32(o + 0x8800u + 4 * i), dat = guest_ptr_t(obj) ? psp_l32(obj + 8) : 0;
        if (!guest_ptr_t(dat)) { f.dat = 0; continue; }
        if (dat == f.dat && (!f.mark || (int8_t)psp_l8(f.mark) == f.mark_v)) continue;
        uint32_t first[17] = {0}, n = psp_l16(dat + 2);
        for (int g = 0; g < 16; g++) first[g + 1] = first[g] + psp_l16(dat + 4 + 2 * g);
        if (psp_l32(obj + 12) != dat + 36 || !n || first[16] != n) { f.dat = 0; continue; }
        f.dat = dat; f.mark = 0;
        int done = 0;
        for (auto& a : f.adv)
            for (uint32_t k = first[a.first & 15]; k < first[(a.first & 15) + 1]; k++) {
                uint32_t r = dat + 36 + 10 * k;
                if (psp_l16(r) != a.first) continue;
                if ((int8_t)psp_l8(r + 2) != a.second) { psp_s8(r + 2, (uint32_t)a.second); f.mark = r + 2; f.mark_v = a.second; done++; }
                break;
            }
        static int logs = 0;
        if (logs++ < 12) printf("fuente: %s, alto %u, %d avances cambiados por el fnt\n", NM[i], psp_l8(dat + 1), done);
    }
}
