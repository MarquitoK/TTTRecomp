// Bridge between the app (android/java) and the game: one process per game, so leaving it is leaving the process.
#include "ui/window_mobile_api.h"
#include <android/log.h>
#include <atomic>
#include <android/native_window_jni.h>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <jni.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

int ttt_main(int argc, char** argv);
double psp_window_fps();
#define J(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_ijue30s_tttrecomp_Game_##name

static std::string aj_dir; static std::vector<std::string> aj_args;
static std::string aj_str(JNIEnv* e, jstring s) { const char* p = s ? e->GetStringUTFChars(s, nullptr) : nullptr; std::string r = p ? p : ""; if (p) e->ReleaseStringUTFChars(s, p); return r; }

static JavaVM* aj_vm = nullptr; static jclass aj_cls = nullptr;
static std::mutex aj_mx; static std::condition_variable aj_cv; static int aj_ms = 0; static float aj_force = 0; static bool aj_end = false; static std::atomic<bool> aj_done{false};
static void aj_rumble(float a, float b, int ms) { { std::lock_guard<std::mutex> g(aj_mx); aj_force = a > b ? a : b; aj_ms = ms; } aj_cv.notify_one(); }
static void aj_finish() { { std::lock_guard<std::mutex> g(aj_mx); aj_end = true; } aj_cv.notify_one(); for (int i = 0; i < 150 && !aj_done; i++) usleep(10000); }
static void* aj_java_run(void*) {   // Java is only called from here: the threads of the game have their own stacks
    JNIEnv* e = nullptr; aj_vm->AttachCurrentThread(&e, nullptr); jmethodID m = e->GetStaticMethodID(aj_cls, "vibrate", "(FI)V"), q = e->GetStaticMethodID(aj_cls, "ended", "()V");
    for (;;) { float f; int ms; bool end; { std::unique_lock<std::mutex> l(aj_mx); aj_cv.wait(l, [] { return aj_ms > 0 || aj_end; }); f = aj_force; end = aj_end; aj_end = false; ms = aj_ms; aj_ms = 0; }
        if (end) { e->CallStaticVoidMethod(aj_cls, q); aj_done = true; } else e->CallStaticVoidMethod(aj_cls, m, f, ms); }
}
static void* aj_run(void*) {
    std::vector<char*> v; for (auto& s : aj_args) v.push_back(&s[0]); v.push_back(nullptr);
    const int r = ttt_main((int)v.size() - 1, v.data());
    printf("juego: fin %d\n", r); fflush(stdout); aj_finish(); _exit(0);
}

J(void, start)(JNIEnv* e, jclass c, jstring dir, jstring env, jint lang) {
    e->GetJavaVM(&aj_vm); aj_cls = (jclass)e->NewGlobalRef(c);
    aj_dir = aj_str(e, dir) + "/generated/src";
    if (chdir(aj_dir.c_str())) { __android_log_print(ANDROID_LOG_ERROR, "ttt", "sin carpeta %s", aj_dir.c_str()); _exit(1); }
    rename("informe.txt", "informe_anterior.txt");
    const int f = open("informe.txt", O_CREAT | O_TRUNC | O_WRONLY, 0644); if (f >= 0) { dup2(f, 1); dup2(f, 2); close(f); }
    const std::string all = aj_str(e, env);   // NAME=value, one per line
    for (size_t i = 0; i < all.size(); ) { size_t j = all.find('\n', i); if (j == std::string::npos) j = all.size(); const std::string l = all.substr(i, j - i); const size_t q = l.find('='); if (q != std::string::npos) setenv(l.substr(0, q).c_str(), l.c_str() + q + 1, 1); i = j + 1; }
    mobile_language(lang); mobile_rumble(aj_rumble); mobile_on_end(aj_finish);
    std::string fixed = ","; for (size_t i = 0; i < all.size(); ) { size_t j = all.find('\n', i); if (j == std::string::npos) j = all.size(); const size_t q = all.find('=', i); if (q < j) fixed += all.substr(i, q - i) + ","; i = j + 1; }
    if (fixed.size() > 1) setenv("TTT_FIXED", fixed.c_str(), 1);
    aj_args = {"tttrecomp", "../../game/EBOOT.OLD", "--window", "--name", "PLAYER"};
    pthread_t t; pthread_create(&t, nullptr, aj_java_run, nullptr);
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 16u << 20); pthread_create(&t, &a, aj_run, nullptr);
}
J(void, surface)(JNIEnv* e, jclass, jobject s, jint w, jint h, jint hz) { mobile_surface(s ? ANativeWindow_fromSurface(e, s) : nullptr, w, h, hz); }
J(void, pad)(JNIEnv*, jclass, jint slot, jboolean on, jint b, jfloat lt, jfloat rt, jfloat lx, jfloat ly, jfloat rx, jfloat ry) { mobile_pad(slot, on, (uint32_t)b, lt, rt, lx, ly, rx, ry); }
J(jint, action)(JNIEnv* e, jclass, jstring s) { return mobile_action(aj_str(e, s).c_str()); }
J(void, touch)(JNIEnv*, jclass, jint code, jfloat v) { mobile_touch(code, v); }
J(void, look)(JNIEnv*, jclass, jfloat a, jfloat b, jfloat z) { mobile_look(a, b, z); }
J(void, wheel)(JNIEnv*, jclass, jint d) { mobile_wheel(d); }
J(void, tap)(JNIEnv*, jclass, jfloat x, jfloat y) { mobile_tap(x, y); }
J(jstring, forms)(JNIEnv* e, jclass) { TouchState s; mobile_state(&s); std::string o; for (int k = 0; k < s.nt; k++) o += (k ? "\n" : "") + std::string(s.tname[k]); return e->NewStringUTF(o.c_str()); }
J(jboolean, face)(JNIEnv* e, jclass, jint id, jintArray px, jint n) {
    std::vector<uint32_t> b((size_t)n * n); if (!mobile_face(id, b.data(), n)) return false; for (auto& p : b) p = (p & 0xFF00FF00u) | (p & 0xFF) << 16 | (p >> 16 & 0xFF);   // ARGB
    e->SetIntArrayRegion(px, 0, n * n, (const jint*)b.data()); return true;
}
// 0 context, 1 phase, 2 marks, 3 techniques, 4.. (action, cost, locked) x 6, 22 pictured buttons, 23.. their actions, 47 language, 48 transformations, 49.. (action, cost, available, portrait) x 10; f: their places
J(void, state)(JNIEnv* e, jclass, jintArray i, jfloatArray f) {
    TouchState s; mobile_state(&s); jint v[96] = {s.ctx, s.phase, s.flags, s.n}; for (int k = 0; k < 6; k++) { v[4 + k * 3] = s.row[k]; v[5 + k * 3] = s.cost[k]; v[6 + k * 3] = s.lock[k]; }
    v[22] = s.ng; v[47] = s.lang; for (int k = 0; k < 24; k++) v[23 + k] = s.g[k]; v[48] = s.nt; v[90] = (jint)(s.fit * 10000); for (int k = 0; k < 10; k++) { v[49 + k * 4] = s.tr[k]; v[50 + k * 4] = s.tcost[k]; v[51 + k * 4] = s.tok[k]; v[52 + k * 4] = s.tface[k]; } e->SetIntArrayRegion(i, 0, 96, v); e->SetFloatArrayRegion(f, 0, 96, &s.gr[0][0]);
}
J(jstring, names)(JNIEnv* e, jclass) { TouchState s; mobile_state(&s); std::string o; for (int k = 0; k < s.n; k++) o += (k ? "\n" : "") + std::string(s.name[k]); return e->NewStringUTF(o.c_str()); }
J(void, away)(JNIEnv*, jclass, jboolean on) { mobile_away(on); }
J(void, mute)(JNIEnv*, jclass, jboolean on) { psp_sound_mute(on); }
J(void, quit)(JNIEnv*, jclass) { mobile_quit(); }
J(jdouble, fps)(JNIEnv*, jclass) { return psp_window_fps(); }
