/* SPDX-License-Identifier: MPL-2.0 */
/* Single-channel EOG blink detector for Muse 2's AF7/AF8 (256 Hz, Q15 samples).
 * High-pass ~0.5 Hz removes DC/drift; low-pass ~8 Hz removes muscle and high-frequency noise; the
 * magnitude feeds a fast-attack/slow-decay envelope. An adaptive threshold (2 * noise + ~49 uV floor,
 * noise capped) must be exceeded for 4 consecutive samples; one blink per ~281 ms holdoff, rearm by hysteresis.
 * Run one detector per frontal channel; the app requires both channels to coincide. */
#pragma once
#include <stdint.h>

#define DSP_EOG_HOLD_SAMPLES 72u        /* ~281 ms at 256 Hz */

struct dsp_eog {
    int32_t slow;                       /* baseline, Q15 */
    int32_t lp;                         /* high-passed + ~8 Hz low-passed EOG, Q15 */
    int32_t env;                        /* fast-attack / slow-decay envelope, Q15 */
    int32_t noise;                      /* average |lp|, Q15 */
    int32_t hold;                       /* samples left before another blink */
    int32_t above;                      /* consecutive samples above threshold */
    int16_t value;                      /* last filtered sample, Q15 */
    int16_t strength;                   /* last blink magnitude, Q15 */
    int16_t mag;                        /* current envelope (display), Q15 */
    int16_t thr;                        /* current trigger threshold (display), Q15 */
    int32_t floor;                      /* adjustable threshold floor (Q15); default EOG_FLOOR */
    uint32_t count;
    uint8_t primed;
    uint8_t armed;                      /* 0 until the signal falls back below the threshold */
};

void dsp_eog_init(struct dsp_eog *e);
/* Adjust the blink threshold floor (Q15; ~32 units per uV). Clamped to 400..6000. */
void dsp_eog_set_floor(struct dsp_eog *e, int32_t floor);
/* One sample (Q15, signed around EEG midscale). Returns the blink strength (> 0) on a new blink, else 0. */
int16_t dsp_eog_step(struct dsp_eog *e, int16_t x_q15);
