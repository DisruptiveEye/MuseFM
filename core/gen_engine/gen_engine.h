/* SPDX-License-Identifier: MPL-2.0 */
/* MuseFM's generative FM engine (Fase 3): shared scales/quantizer, voices and three modes.
 * Runs entirely in fixed point; the audio ISR calls gen_engine_render(), the main loop feeds controls. */
#pragma once
#include <stdint.h>
#include "fm_voice.h"
#include "scales.h"
#include "../dsp/eeg_bands.h"

#define GEN_VOICES 6
#define GEN_DELAY_N 4096u

enum { GEN_MODE_AMBIENT = 0, GEN_MODE_MELODIC, GEN_MODE_GROOVE, GEN_MODE_N };

struct gen_engine {
    struct gen_voice voices[GEN_VOICES];
    volatile uint8_t mode, scale, root, muted;
    volatile uint32_t restart, restart_seen;
    volatile int32_t raw_band[DSP_BAND_N];
    volatile int32_t tilt_x, tilt_y, tilt_z;
    volatile uint32_t blink_seq, shake_seq;
    volatile int16_t blink_strength;
    /* heart-rate sync: beat period, 8th-note (MELODIC) and 16th-note (GROOVE) steps in samples */
    volatile uint32_t hr_bpm, beat_samples, step8_samples, step16_samples;
    uint32_t heart_phase;
    int32_t heart_pulse;
    /* quick resting calibration */
    volatile uint8_t calib_state;          /* 0 idle, 1 collecting 6 s, 2 done */
    volatile uint32_t calib_start_ms, calib_n;
    volatile uint32_t calib_sum[DSP_BAND_N];
    volatile int32_t base[DSP_BAND_N];
    /* smoothed musical controls (written only by render) */
    int32_t act[DSP_BAND_N];
    int32_t tilt_s, bright_s, delay_mix_s, delay_fb_s, bend_s;
    /* mode state */
    uint32_t clock, next_step, lfo_phase;
    uint8_t step_idx, bell_idx, pat_idx;
    uint32_t blink_seen, shake_seen;
    /* stereo delay and brightness low-pass */
    int16_t delay[2][GEN_DELAY_N];
    uint32_t delay_pos;
    int32_t lp[2];
};

void gen_engine_init(struct gen_engine *e);
void gen_engine_set_muted(struct gen_engine *e, uint8_t muted);
void gen_engine_set_mode(struct gen_engine *e, uint8_t mode);
void gen_engine_set_scale(struct gen_engine *e, uint8_t scale);
void gen_engine_set_root(struct gen_engine *e, uint8_t root);
void gen_engine_set_baseline(struct gen_engine *e, const int32_t base[DSP_BAND_N]);
void gen_engine_set_bands(struct gen_engine *e, const int32_t bands[DSP_BAND_N]);
void gen_engine_set_tilt(struct gen_engine *e, int32_t x, int32_t y, int32_t z);
void gen_engine_blink(struct gen_engine *e, int16_t strength);
void gen_engine_shake(struct gen_engine *e);
/* Heart rate in BPM (0 = unavailable): MELODIC locks its 16th-note clock to it; AMBIENT pulses the drones. */
void gen_engine_set_heart_rate(struct gen_engine *e, uint32_t bpm);
void gen_engine_calib_start(struct gen_engine *e);
void gen_engine_calib_tick(struct gen_engine *e, const int32_t bands[DSP_BAND_N], uint32_t now_ms);
uint8_t gen_engine_calib_state(struct gen_engine *e);
uint8_t gen_engine_mode_count(void);
const char *gen_engine_mode_name(uint8_t mode);
/* Audio ISR: fill n stereo frames (24-bit values in lr[2*i], lr[2*i+1]). */
void gen_engine_render(struct gen_engine *e, int32_t *lr, uint32_t n, uint32_t master_q12);
