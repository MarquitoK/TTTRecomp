#pragma once

// Test build: TTT_PLAY="frame:buttons:frames,..." presses buttons (hex, order of mobile_pad) and TTT_SHOTS="frame,..." saves what the player sees.
#include <map>
struct TestKey { long f; uint32_t b; long n; };
static std::vector<TestKey> test_keys; static std::vector<long> test_shots; static long test_f = 0, test_end = 0;
static void test_boot() {
    if (const char* e = getenv("TTT_PLAY")) for (; *e; ) { TestKey k{0, 0, 4}; char* q; k.f = strtol(e, &q, 10); if (*q == ':') k.b = (uint32_t)strtoul(q + 1, &q, 16); if (*q == ':') k.n = strtol(q + 1, &q, 10); test_keys.push_back(k); if (!*q) break; e = q + 1; }
    if (const char* e = getenv("TTT_SHOTS")) for (; *e; ) { char* q; test_shots.push_back(strtol(e, &q, 10)); if (!*q) break; e = q + 1; }
    if (const char* e = getenv("TTT_FRAMES_MAX")) test_end = atol(e);
}
static void test_frame(int w, int h) {
    test_f++; uint32_t b = 0;
    for (auto& k : test_keys) if (test_f >= k.f && test_f < k.f + k.n) b |= k.b;
    mobile_pad(-1, true, b, 0, 0, 0, 0, 0, 0);
    for (long s : test_shots) if (s == test_f) {
        std::vector<uint8_t> p((size_t)w * h * 4), o((size_t)w * h * 3); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) memcpy(&o[((size_t)y * w + x) * 3], &p[((size_t)(h - 1 - y) * w + x) * 4], 3);
        char n[64]; snprintf(n, sizeof n, "toma_%05ld.ppm", s);
        if (FILE* f = fopen(n, "wb")) { fprintf(f, "P6 %d %d 255\n", w, h); fwrite(o.data(), 1, o.size(), f); fclose(f); }
        printf("toma: %s\n", n);
    }
    static const long aw = getenv("TTT_TEST_AWAY") ? atol(getenv("TTT_TEST_AWAY")) : 0; if (aw && test_f == aw) { mobile_away(true); std::thread([] { sleep(2); mobile_away(false); }).detach(); }
    if (test_end && test_f >= test_end) { printf("fin de la prueba en el cuadro %ld\n", test_f); fflush(stdout); _exit(0); }
}
