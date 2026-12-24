/* SPDX-License-Identifier: MPL-2.0 */
/* Fixed-point helpers for MuseFM's portable DSP (no float, no 64-bit division). */
#pragma once
#include <stdint.h>

static inline int32_t dsp_abs(int32_t v) { return v < 0 ? -v : v; }

static inline int32_t dsp_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline int16_t dsp_sat16(int32_t v)
{
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

/* floor(sqrt(n)) for a 32-bit unsigned integer (bitwise restoring, no divide). */
static inline uint32_t dsp_isqrt(uint32_t n)
{
    uint32_t res = 0, bit = 1u << 30;
    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}
