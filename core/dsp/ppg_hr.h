/* SPDX-License-Identifier: MPL-2.0 */
/* Heart rate from a Muse 2 PPG channel (64 Hz, 6 x 24-bit unsigned samples per notification).
 * Pipeline: coarse DC removal -> AGC shift -> two 0.5 Hz high-pass biquads + 4 Hz low-pass biquad
 * (all Q14) -> 4 s ring buffer -> autocorrelation over 3 s for lags 21..85 (45..180 BPM).
 * A result is accepted after three consistent estimates (1.5 s) with confidence >= 0.44; BPM is
 * held for 3 s without a valid estimate. No float, no 64-bit division. */
#pragma once
#include <stdint.h>
#include "eeg_bands.h"

#define DSP_HR_FS 64u
#define DSP_HR_BUF 256u
#define DSP_HR_SEG 192u
#define DSP_HR_LAG_MIN 21u       /* 180 BPM at 64 Hz */
#define DSP_HR_LAG_MAX 85u       /* 45 BPM at 64 Hz */
#define DSP_HR_CONF_MIN 450      /* 0.44 in Q10 */

struct dsp_hr {
    dsp_biquad hp1, hp2, lp;
    int32_t dc, amp;             /* raw baseline and AGC envelope */
    int32_t buf[DSP_HR_BUF];     /* filtered Q15 samples (int32 to keep shifts simple) */
    uint32_t pos, count, n;
    uint32_t last_good, last_lag, stable;
    uint32_t bpm;                /* 0 while no reliable pulse */
    uint16_t conf;               /* last confidence in Q10 (0..1024) */
    uint8_t primed;
};

void dsp_hr_init(struct dsp_hr *h);
void dsp_hr_step(struct dsp_hr *h, uint32_t raw24);
