// High resolution letters for the game's font engine (0x08832530). It draws each letter as a 16x16 quad from a 32x16 T4 texture
// whose palette is white with the coverage in alpha. The texture is replaced by the letter of a BMFont atlas (fill.png, font.fnt,
// style.txt: Exo 2 fitted to the original metrics) and, when there is none, by the original scaled with a Mitchell filter and a steep edge.
// Position and advance stay the game's: the atlas letter must fit the 16x16 cell.
static const uint32_t FONT_CLUT = 0x08A78DC0u;    // palette of the letters
static const uint32_t FONT_OBJ = 0x08A78EECu;     // font object -> letter cache: 128 slots of 272 bytes, 256 of pixels, +256 code, +258 font
static const int FONT_N = 3, FONT_UP = 4;

static bool font_glyph(const Tex& t) {
    return t.fmt == 4 && t.w == 32 && t.h == 16 && (clut_dir & 0x0FFFFFFFu) == FONT_CLUT;
}
// code | font << 16 of the cache slot the texture lives in, 0 when it is a loose buffer (cache full)
static uint32_t font_code(const Tex& t) {
    uint32_t o = psp_l32(FONT_OBJ), b = o ? psp_l32(o) & 0x0FFFFFFFu : 0, a = t.dir & 0x0FFFFFFFu;
    if (!b || a < b || a >= b + 128u * 272u || (a - b) % 272u) return 0;
    uint32_t code = psp_l16(t.dir + 256), font = psp_l16(t.dir + 258);
    return code && font < (uint32_t)FONT_N ? code | font << 16 : 0;
}
static const ft::Font& font_atlas(uint32_t i) {
    static ft::Font f[FONT_N];
    static bool ready = false;
    if (!ready) {
        ready = true;
        static const char* NM[FONT_N] = {"text_004", "text_005", "text_006"};
        for (int k = 0; k < FONT_N; k++) {
            f[k] = ft::load(std::string("../../assets/fonts_hd/") + NM[k]);   // the user's own, not in git
            if (!f[k].ok) f[k] = ft::load(std::string("../../games/ttt/fonts/") + NM[k]);
            for (auto it = f[k].g.begin(); it != f[k].g.end();) {   // an edited font.fnt may point outside the image
                const ft::Glyph& g = it->second;
                bool in = g.x >= 0 && g.y >= 0 && g.w >= 0 && g.h >= 0 && g.x + g.w <= f[k].fw && g.y + g.h <= f[k].fh;
                it = in ? std::next(it) : f[k].g.erase(it);
            }
            if (f[k].scale > 16) f[k].ok = false;
            if (f[k].ok) printf("fuente hd: %s, %d letras a %dx\n", NM[k], (int)f[k].g.size(), f[k].scale);
            else printf("fuente hd: %s no esta, letras originales escaladas\n", NM[k]);
        }
    }
    return f[i];
}
static void font_scale(std::vector<uint32_t>& px, int& w, int& h) {
    const int n = FONT_UP, W = w * n, H = h * n;
    float k[FONT_UP][4]; int o[FONT_UP];
    for (int q = 0; q < n; q++) {
        float s = (q + 0.5f) / n - 0.5f, f = floorf(s);
        o[q] = (int)f - 1;
        for (int i = 0; i < 4; i++) {
            float d = fabsf(s - f - (float)(i - 1));
            k[q][i] = d < 1.0f ? (7.0f * d * d * d - 12.0f * d * d + 16.0f / 3.0f) / 6.0f
                    : d < 2.0f ? (-7.0f / 3.0f * d * d * d + 12.0f * d * d - 20.0f * d + 32.0f / 3.0f) / 6.0f : 0.0f;
        }
    }
    std::vector<float> row((size_t)W * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < W; x++) {
            float v = 0;
            for (int i = 0; i < 4; i++) { int sx = x / n + o[x % n] + i; if (sx >= 0 && sx < w) v += k[x % n][i] * (float)(px[(size_t)y * w + sx] >> 28) / 15.0f; }
            row[(size_t)y * W + x] = v;
        }
    px.resize((size_t)W * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float v = 0;
            for (int i = 0; i < 4; i++) { int sy = y / n + o[y % n] + i; if (sy >= 0 && sy < h) v += k[y % n][i] * row[(size_t)sy * W + x]; }
            v = std::max(0.0f, std::min(1.0f, (v - 0.42f) * n / 1.6f + 0.5f));
            px[(size_t)y * W + x] = 0xFFFFFFu | (uint32_t)(v * 255.0f + 0.5f) << 24;
        }
    w = W; h = H;
}
// px: the decoded 32x16 letter, replaced by the high resolution one of the same proportions
static void font_hd(uint32_t code, std::vector<uint32_t>& px, int& w, int& h) {
    if (code) {
        const ft::Font& f = font_atlas(code >> 16);
        auto it = f.g.find(code & 0xFFFFu);
        if (f.ok && it != f.g.end()) {
            const ft::Glyph& g = it->second;
            const int W = w * f.scale, H = h * f.scale, cell = 16 * f.scale;
            px.assign((size_t)W * H, 0x00FFFFFFu);
            for (int y = 0; y < g.h; y++)
                for (int x = 0; x < g.w; x++) {
                    int X = g.xo + x, Y = g.yo + y;
                    if (X < 0 || Y < 0 || X >= cell || Y >= H) continue;
                    px[(size_t)Y * W + X] = 0xFFFFFFu | (f.fill[(size_t)(g.y + y) * f.fw + g.x + x] & 0xFF000000u);
                }
            w = W; h = H;
            return;
        }
    }
    font_scale(px, w, h);
}
