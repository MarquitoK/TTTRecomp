#pragma once

// Sound output of Android (AAudio): the same queue of blocks as waveOut; the device takes the samples from its own thread.
#include <aaudio/AAudio.h>
#include <atomic>
#include <dlfcn.h>
static AAudioStream* snd_dev = nullptr;
static int16_t* snd_mem = nullptr;
static std::atomic<long long> snd_wr{0}, snd_rd{0};   // samples delivered by the mix and taken by the device
static std::atomic<bool> snd_lost{false}, snd_mute{false}; static int snd_asleep = 0, snd_burst = 0, snd_gap = 0;

static aaudio_data_callback_result_t snd_pull(AAudioStream*, void*, void* out, int32_t n) {
    int16_t* o = (int16_t*)out; const long long cap = (long long)SND_NBUF * snd_block, g = snd_rd.load(std::memory_order_relaxed);
    const int k = (int)std::min<long long>(n, snd_wr.load(std::memory_order_acquire) - g);
    for (int i = 0; i < k; ) { const int a = (int)((g + i) % cap), c = std::min(k - i, (int)cap - a); memcpy(o + i * 2, snd_mem + a * 2, (size_t)c * 4); i += c; }
    if (k < n) memset(o + k * 2, 0, (size_t)(n - k) * 4);
    if (snd_mute.load(std::memory_order_relaxed)) memset(o, 0, (size_t)n * 4);   // another app has the sound (a call)
    snd_rd.store(g + k, std::memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void snd_gone(AAudioStream*, void*, aaudio_result_t) { snd_lost = true; }   // headphones in or out

static bool snd_stream() {
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(b, 2); AAudioStreamBuilder_setSampleRate(b, snd_rate);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY); AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(b, snd_pull, nullptr); AAudioStreamBuilder_setErrorCallback(b, snd_gone, nullptr);
    if (auto use = (void (*)(AAudioStreamBuilder*, int32_t))dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setUsage")) use(b, 14);   // a game (Android 9)
    AAudioStream* s = nullptr; const aaudio_result_t r = AAudioStreamBuilder_openStream(b, &s); AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK) { printf("sound: AAudio no abre a %d Hz (%s)\n", snd_rate, AAudio_convertResultToText(r)); return false; }
    snd_burst = AAudioStream_getFramesPerBurst(s); snd_gap = 0; AAudioStream_setBufferSizeInFrames(s, snd_burst * 2);
    if (AAudioStream_requestStart(s) != AAUDIO_OK) { AAudioStream_close(s); return false; }
    snd_dev = s; return true;
}
static int snd_open() {
    if (snd_dev && snd_lost.exchange(false)) { AAudioStream_close(snd_dev); snd_dev = nullptr; printf("sound: cambio de salida\n"); }
    if (snd_dev) {
        static unsigned n = 0;   // the phone did not arrive in time: one burst more of margin
        if (!(++n & 63)) { const int x = AAudioStream_getXRunCount(snd_dev); if (x > snd_gap) { snd_gap = x; const int k = AAudioStream_getBufferSizeInFrames(snd_dev); if (k < snd_burst * 8) AAudioStream_setBufferSizeInFrames(snd_dev, k + snd_burst); } }
        return 1;
    }
    if (!snd_mem) snd_mem = (int16_t*)calloc((size_t)SND_NBUF * snd_block * 2, 2);
    if (!snd_stream()) { snd_enabled = 0; fflush(stdout); return 0; }
    printf("sound: AAudio abierto a %d Hz, bloque %d muestras, cola %d, rafaga %d\n", snd_rate, snd_block, snd_queue, AAudioStream_getFramesPerBurst(snd_dev)); fflush(stdout);
    return 1;
}
static int snd_pending() { return (int)((snd_wr.load() - snd_rd.load() + snd_block - 1) / snd_block); }
static long long snd_played() { return snd_rd.load(std::memory_order_acquire); }
static int snd_send(const int16_t* pcm) {
    if (snd_pending() >= SND_NBUF) return 0;
    const long long p = snd_wr.load(std::memory_order_relaxed);
    memcpy(snd_mem + (p % ((long long)SND_NBUF * snd_block)) * 2, pcm, (size_t)snd_block * 4);
    snd_wr.store(p + snd_block, std::memory_order_release);
    return 1;
}
void psp_sound_mute(bool on) { snd_mute = on; }
// the player is out of the app: the device rests and the queue waits
void psp_sound_away(bool on) {
    if (!snd_dev || snd_asleep == (int)on) return;
    snd_asleep = on; const aaudio_result_t r = on ? AAudioStream_requestPause(snd_dev) : AAudioStream_requestStart(snd_dev);
    if (r != AAUDIO_OK && !on) snd_lost = true;
}
static void snd_mobile_report() { if (snd_dev) printf("sound: cortes del dispositivo %d, margen %d de %d muestras\n", AAudioStream_getXRunCount(snd_dev), AAudioStream_getBufferSizeInFrames(snd_dev), snd_burst); }
