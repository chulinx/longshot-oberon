/* (2026-12-31, MIC1) The ocarina's microphone. The game's analysis of it (the 0x8338 module, on its low-priority sound thread) runs every sample through circular filters of
   513 and 1025 taps. Lifted, a tap is some 40 instructions with a look at the thread's schedule in between, and while a loud note lasted the thread filled its core and took
   the frame rate with it: 30 to 50 fps for 4 to 5 s (longshot-oberon #84; chulinx found where the time goes). Here all the taps but the last go eight at a time, and the
   game's own loop does the last one, so that every register and flag it leaves is its own (recomp/game_patches.py puts the call in front of the loop).
   HOS_PS5_MIC_FIR=0: the game's loop does them all */
#include <immintrin.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "hos.h"

/* the sum over k of coef[k] * ring[(at - k) mod taps], for k below n (n <= taps) */
__attribute__((target("avx2,fma"))) static float ring_dot(const float *coef, const float *ring, uint32_t at, uint32_t taps, uint32_t n) {
    const __m256i back = _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0);
    __m256 a = _mm256_setzero_ps(), b = a, c = a, d = a;
    float rest = 0.0f;
    uint32_t k = 0;
    while (k < n) {   /* (down to the ring's start, then from its end: two runs) */
        uint32_t run = at + 1 < n - k ? at + 1 : n - k;
        const float *r = ring + at + 1, *q = coef + k;   /* (r: behind the run's newest sample) */
        k += run, at = taps - 1;
        for (; run >= 32; run -= 32, r -= 32, q += 32) {
            a = _mm256_fmadd_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(r - 8), back), _mm256_loadu_ps(q), a);
            b = _mm256_fmadd_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(r - 16), back), _mm256_loadu_ps(q + 8), b);
            c = _mm256_fmadd_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(r - 24), back), _mm256_loadu_ps(q + 16), c);
            d = _mm256_fmadd_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(r - 32), back), _mm256_loadu_ps(q + 24), d);
        }
        for (; run >= 8; run -= 8, r -= 8, q += 8) a = _mm256_fmadd_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(r - 8), back), _mm256_loadu_ps(q), a);
        for (; run; run--, r--, q++) rest = __builtin_fmaf(r[-1], *q, rest);
    }
    a = _mm256_add_ps(_mm256_add_ps(a, b), _mm256_add_ps(c, d));
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(a), _mm256_extractf128_ps(a, 1));
    s = _mm_add_ps(s, _mm_movehl_ps(s, s));
    return _mm_cvtss_f32(_mm_add_ss(s, _mm_movehdup_ps(s))) + rest;
}

/* coef, ring: the game's addresses. *count: the loop's counter, a tap's worth `unit`, 0 as it comes; *at: the newest sample's place; *sum: the sum's register. Left as the
   loop has them before its last tap */
void hos_mic_fir(uint64_t coef, uint64_t ring, uint64_t *count, uint32_t unit, uint64_t *at, uint64_t *sum, uint32_t taps) {
    static int on = -1;
    int v = __atomic_load_n(&on, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("HOS_PS5_MIC_FIR");
        v = !(e && *e == '0');
        __atomic_store_n(&on, v, __ATOMIC_RELAXED);
    }
    const uint32_t from = (uint32_t)*at;
    if (!v || *count || from >= taps || taps < 2 || (uint32_t)*sum) return;
    const float f = ring_dot((const float *)GP(coef), (const float *)GP(ring), from, taps, taps - 1);
    uint32_t bits;
    memcpy(&bits, &f, 4);
    *sum = (*sum & ~0xffffffffull) | bits;
    *count = (uint64_t)(taps - 1) * unit;
    *at = from + 1 == taps ? 0 : from + 1;
}
