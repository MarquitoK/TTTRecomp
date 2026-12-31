#pragma once

// Test build: TTT_PLAY="frame:buttons:frames,..." presses buttons (hex, order of mobile_pad) and TTT_SHOTS="frame,..." saves what the player sees.
#include <map>
struct TestKey { long f; uint32_t b; long n; };
static std::vector<TestKey> test_keys; static std::vector<long> test_shots; static long test_f = 0, test_end = 0;
void touch_dump(long f);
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
        if (getenv("TTT_TOUCH_QUADS")) touch_dump(s);
        if (getenv("TTT_TOUCH_FACES")) { TouchState t; mobile_state(&t); for (int i = 0; i < t.nt; i++) { std::vector<uint32_t> f(192 * 192); char m[40]; snprintf(m, sizeof m, "cara_%d.rgba", t.tface[i]); const bool k = mobile_face(t.tface[i], f.data(), 192); printf("forma %d: accion %d costo %d ok %d cara %d (%d) %s\n", i, t.tr[i], t.tcost[i], t.tok[i], t.tface[i], (int)k, t.tname[i]); if (FILE* o = fopen(m, "wb")) { fwrite(f.data(), 4, f.size(), o); fclose(o); } } }
        std::vector<uint8_t> p((size_t)w * h * 4), o((size_t)w * h * 3); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) memcpy(&o[((size_t)y * w + x) * 3], &p[((size_t)(h - 1 - y) * w + x) * 4], 3);
        char n[64]; snprintf(n, sizeof n, "toma_%05ld.ppm", s);
        if (FILE* f = fopen(n, "wb")) { fprintf(f, "P6 %d %d 255\n", w, h); fwrite(o.data(), 1, o.size(), f); fclose(f); }
        printf("toma: %s\n", n);
    }
    static const char* tp = getenv("TTT_TAP"); if (tp && *tp) { long f; float x, y; int u = 0; if (sscanf(tp, "%ld:%f:%f%n", &f, &x, &y, &u) == 3 && f <= test_f) { printf("toque %ld: %.0f %.0f\n", f, x, y); mobile_tap(x / 480, y / 272); tp += u; if (*tp == ',') tp++; } }   // TTT_TAP="frame:x:y,..." (480x272)
    static const long aw = getenv("TTT_TEST_AWAY") ? atol(getenv("TTT_TEST_AWAY")) : 0; if (aw && test_f == aw) { mobile_away(true); std::thread([] { sleep(2); mobile_away(false); }).detach(); }
    // TTT_TOUCH="frame:action:frames,..." holds an action of the screen controls; TTT_TOUCH_LOG=1 prints what the app would know
    static std::vector<std::pair<long, std::pair<int, long>>> tk; static bool tr = false;
    if (!tr) { tr = true; if (const char* e = getenv("TTT_TOUCH")) for (; *e; ) { char id[40] = ""; long f = 0, n = 2; int u = 0; if (sscanf(e, "%ld:%39[a-z0-9_]:%ld%n", &f, id, &n, &u) < 3) break; tk.push_back({f, {mobile_action(id), n}}); e += u; if (*e != ',') break; e++; } }
    for (auto& k : tk) { if (test_f == k.first) mobile_touch(k.second.first, 1.0f); if (test_f == k.first + k.second.second) mobile_touch(k.second.first, 0.0f); }
    if (getenv("TTT_TOUCH_LOG") && test_f % (atoi(getenv("TTT_TOUCH_LOG")) > 1 ? 4 : 20) == 0) { TouchState s; mobile_state(&s); printf("tactil %ld: ancho %.3f ctx %d fase %d marcas 0x%X filas %d botones %d:", test_f, s.fit, s.ctx, s.phase, s.flags, s.n, s.ng); for (int i = 0; i < s.ng; i++) printf(" %s(%.2f %.2f %.2f %.2f)", s.g[i] < N_ACTIONS ? ACT[s.g[i]].id : "visor", s.gr[i][0], s.gr[i][1], s.gr[i][2], s.gr[i][3]); for (int i = 0; i < s.n; i++) printf(" [%s %s %d%s]", ACT[s.row[i]].id, s.name[i], s.cost[i], s.lock[i] ? " x" : ""); printf("\n"); }
    if (test_end && test_f >= test_end) { printf("fin de la prueba en el cuadro %ld\n", test_f); fflush(stdout); _exit(0); }
}
