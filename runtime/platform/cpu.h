#pragma once

#include <cstdio>
#include <cstring>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#include <immintrin.h>
#elif defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

static inline void plat_pause() {
#if defined(__x86_64__) || defined(__i386__)
    _mm_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

static inline void plat_cpu_name(char b[49]) {
    memset(b, 0, 49);
#if defined(__x86_64__) || defined(__i386__)
    unsigned r[4];
    for (unsigned i = 0; i < 3; i++) if (__get_cpuid(0x80000002u + i, &r[0], &r[1], &r[2], &r[3])) memcpy(b + 16 * i, r, 16);
#elif defined(__ANDROID__)
    char v[PROP_VALUE_MAX] = "";
    if (__system_property_get("ro.soc.model", v) <= 0) __system_property_get("ro.hardware", v);
    snprintf(b, 49, "%.48s", v);
#endif
}
