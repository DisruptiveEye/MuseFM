/* SPDX-License-Identifier: MPL-2.0 */
/* Accelerometer tilt and motion for Muse 2 (~52 Hz, 16-bit signed X/Y/Z).
 * Low-pass (~2 Hz) for gravity and direction cosines (Q15); a high-pass magnitude envelope vs a slow
 * baseline gives motion, and a threshold with ~170 ms holdoff gives shake events. */
#pragma once
#include <stdint.h>

#define DSP_ACC_FS 52u

struct dsp_acc {
    int32_t lx, ly, lz;                 /* low-passed acceleration, Q8 raw counts */
    int32_t env, base;                  /* high-pass magnitude envelope and slow baseline, raw counts */
    int32_t motion;                     /* env - base, clamped >= 0 */
    int32_t shake_level;                /* threshold above base for a shake, raw counts */
    uint32_t hold;                      /* shake holdoff samples */
    uint32_t shake_count;
    int16_t dx, dy, dz;                 /* gravity direction cosines, Q15 (-32768..32767) */
    uint8_t primed;
};

void dsp_acc_init(struct dsp_acc *a);
void dsp_acc_set_shake_level(struct dsp_acc *a, int32_t level);
/* One sample in raw accelerometer counts. Returns 1 on a new shake event, else 0. */
int dsp_acc_step(struct dsp_acc *a, int16_t x, int16_t y, int16_t z);
