#pragma once
#ifndef _WIN32
// Title with the screen controls: "Pulsa la pantalla" / "Tap to START", made of the letters of the game's own labels
int input_touch_on();
struct TtPiece { int src; float x0, x1, base, y0, y1, k, adv; };   // between two slanted cuts given at the base line; src -1 = space
static std::shared_ptr<gr::Img> tt_make(const std::string& f, bool es, bool psp) {
    static const TtPiece ES[] = {{0, 3, 67.5f, 20, 2, 24, 1, 62}, {-1, 0, 0, 0, 0, 0, 1, 6}, {0, 35.5f, 41.8f, 20, 2, 24, 1, 6.3f}, {0, 54.3f, 68, 20, 2, 24, 1, 12.2f}, {-1, 0, 0, 0, 0, 0, 1, 5}, {1, 124.5f, 136, 18, 4, 23, 1.2f, 13.4f}, {0, 54.3f, 68, 20, 2, 24, 1, 12.2f},
        {0, 151.6f, 165.5f, 20, 2, 24, 1, 12.6f}, {0, 129.8f, 138.6f, 20, 2, 24, 1, 8.2f}, {0, 54.3f, 68, 20, 2, 24, 1, 12.2f}, {0, 35.5f, 41.8f, 20, 2, 24, 1, 6.3f}, {0, 35.5f, 41.8f, 20, 2, 24, 1, 6.3f}, {0, 54.3f, 68, 20, 2, 24, 1, 12.2f}};
    static const TtPiece EN[] = {{0, 98.6f, 112, 20, 2, 24, 1, 12}, {1, 139.4f, 148.2f, 42, 26, 47, 1.2f, 10.6f}, {1, 122.6f, 131.8f, 42, 26, 47, 1.2f, 12.5f}, {-1, 0, 0, 0, 0, 0, 1, 5}, {0, 204, 212.6f, 20, 2, 24, 1, 8.4f}, {0, 212.6f, 224.4f, 20, 2, 24, 1, 12}, {-1, 0, 0, 0, 0, 0, 1, 6}, {0, 83.5f, 158, 20, 2, 24, 1, 75}};
    const size_t p = f.find_last_of("/\\"); gr::Img a, b; if (p == std::string::npos || !gr::load(f, a) || !gr::load(f.substr(0, p + 1) + (es ? "16_menu_labels_es.rhg/01.png" : "15_menu_labels_en.rhg/04.png"), b) || !a.w || !b.w) return nullptr;
    const TtPiece* L = es ? ES : EN; const int n = es ? 13 : 8, K = 4, W = 256 * K, H = 32 * K; const float S = 0.24f; float X = 128; for (int i = 0; i < n; i++) X -= L[i].adv * 0.5f;
    std::vector<float> d((size_t)W * H * 4); auto c01 = [](float v) { return v < 0 ? 0.0f : v > 1 ? 1.0f : v; };
    for (int i = 0; i < n; X += L[i].adv, i++) {
        const TtPiece& t = L[i]; if (t.src < 0) continue; const gr::Img& m = t.src ? b : a; const float mx = m.w / 256.0f, my = m.h / (t.src ? 128.0f : 32.0f);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            const float u = t.x0 + ((x + 0.5f) / K - X) / t.k, v = t.base - (20 - (y + 0.5f) / K) / t.k, c = u - (t.base - v) * S, q = c01((c - t.x0) * 2 + 0.5f) * c01((t.x1 - c) * 2 + 0.5f); if (q <= 0 || v <= t.y0 || v >= t.y1) continue;
            const float su = std::max(0.0f, std::min((float)m.w - 1.001f, u * mx - 0.5f)), sv = std::max(0.0f, std::min((float)m.h - 1.001f, v * my - 0.5f)); const int iu = (int)su, iv = (int)sv; const float fu = su - iu, fv = sv - iv; float s[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; k++) { const uint32_t o = m.px[(size_t)std::min(m.h - 1, iv + (k >> 1)) * m.w + std::min(m.w - 1, iu + (k & 1))]; const float w = (k & 1 ? fu : 1 - fu) * (k >> 1 ? fv : 1 - fv) * (o >> 24) / 255.0f; s[3] += w; for (int j = 0; j < 3; j++) s[j] += w * ((o >> (8 * j)) & 255); }
            float* o = &d[((size_t)y * W + x) * 4]; const float r = 1 - s[3] * q; for (int j = 0; j < 4; j++) o[j] = s[j] * q + o[j] * r;
        }
    }
    auto out = std::make_shared<gr::Img>(); out->w = W; out->h = H; out->px.assign((size_t)W * H, 0);
    for (size_t i = 0; i < out->px.size(); i++) { const float* o = &d[i * 4]; if (o[3] < 0.004f) continue; uint32_t q = (uint32_t)(o[3] * 255 + 0.5f) << 24; for (int j = 0; j < 3; j++) q |= (uint32_t)std::min(255.0f, o[j] / o[3] + 0.5f) << (8 * j); out->px[i] = q; }
    if (psp) gr::psp_alpha(*out); return out;
}
static bool tt_serve(uint32_t id, int* w, int* h, const uint32_t** px) {
    static std::mutex m; static std::map<uint32_t, std::shared_ptr<gr::Img>> made; if (!input_touch_on()) return false;
    std::lock_guard<std::mutex> g(m); auto it = made.find(id);
    if (it == made.end()) { const std::string f = tex_reg[id - 1].fpath; const bool es = f.find("press_start_es") != std::string::npos, en = f.find("press_start_en") != std::string::npos; it = made.emplace(id, es || en ? tt_make(f, es, tex_reg[id - 1].psp) : nullptr).first; if (es || en) printf("titulo: texto de la pantalla tactil %s\n", it->second ? "compuesto" : "no disponible"); }
    if (!it->second) return false; *w = it->second->w; *h = it->second->h; *px = it->second->px.data(); return true;
}
#endif
