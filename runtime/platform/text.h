#pragma once

// Text outside Windows: grey coverage of one centred line, with the font of the system.
#ifndef _WIN32
#include <cstdio>
#include <string>
#include <vector>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "third_party/stb_truetype.h"

static const stbtt_fontinfo* plat_font() {
    static stbtt_fontinfo f; static std::vector<uint8_t> d; static int ok = -1;
    if (ok >= 0) return ok ? &f : nullptr;
    ok = 0;
    for (const char* p : {"/system/fonts/Roboto-Bold.ttf", "/system/fonts/Roboto-Medium.ttf", "/system/fonts/Roboto-Regular.ttf", "/system/fonts/DroidSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"}) {
        FILE* h = fopen(p, "rb"); if (!h) continue;
        fseek(h, 0, SEEK_END); d.resize((size_t)ftell(h)); fseek(h, 0, SEEK_SET); const size_t n = fread(d.data(), 1, d.size(), h); fclose(h);
        if (n == d.size() && stbtt_InitFont(&f, d.data(), stbtt_GetFontOffsetForIndex(d.data(), 0))) { ok = 1; break; }
    }
    if (!ok) printf("texto: no encuentro una letra del sistema\n");
    return ok ? &f : nullptr;
}
static int plat_text_w(const wchar_t* s, int px) {
    const stbtt_fontinfo* f = plat_font(); if (!f) return 0;
    const float k = stbtt_ScaleForMappingEmToPixels(f, (float)px); float w = 0;
    for (; *s; s++) { int a, l; stbtt_GetCodepointHMetrics(f, (int)*s, &a, &l); w += a * k; if (s[1]) w += stbtt_GetCodepointKernAdvance(f, (int)s[0], (int)s[1]) * k; }
    return (int)(w + 0.5f);
}
static std::vector<uint8_t> plat_text(const wchar_t* s, int px, int w, int h) {
    std::vector<uint8_t> o((size_t)w * h, 0);
    const stbtt_fontinfo* f = plat_font(); if (!f) return o;
    const float k = stbtt_ScaleForMappingEmToPixels(f, (float)px); int as, de, lg; stbtt_GetFontVMetrics(f, &as, &de, &lg);
    float x = (w - plat_text_w(s, px)) * 0.5f; const float base = (h - (as - de) * k) * 0.5f + as * k;
    for (; *s; s++) {
        int a, l, x0, y0, gw, gh; stbtt_GetCodepointHMetrics(f, (int)*s, &a, &l);
        if (uint8_t* b = stbtt_GetCodepointBitmapSubpixel(f, k, k, x - floorf(x), base - floorf(base), (int)*s, &gw, &gh, &x0, &y0)) {
            for (int j = 0; j < gh; j++) for (int i = 0; i < gw; i++) {
                const int u = (int)floorf(x) + x0 + i, v = (int)floorf(base) + y0 + j;
                if (u >= 0 && v >= 0 && u < w && v < h && b[j * gw + i] > o[(size_t)v * w + u]) o[(size_t)v * w + u] = b[j * gw + i];
            }
            stbtt_FreeBitmap(b, nullptr);
        }
        x += a * k; if (s[1]) x += stbtt_GetCodepointKernAdvance(f, (int)s[0], (int)s[1]) * k;
    }
    return o;
}
#endif
