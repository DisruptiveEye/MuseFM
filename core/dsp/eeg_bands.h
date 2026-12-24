/* SPDX-License-Identifier: MPL-2.0 */
/* EEG band filters and envelopes for Muse 2 (4 channels, 256 Hz).
 * Five RBJ band-pass biquads in Q14, Direct Form I, Q15 samples and states; envelopes are one-pole
 * absolute-value followers at ~15 Hz (Q15). Coefficients are generated for fs = 256 Hz:
 *   band     f0 (Hz)  Q     b0     b1  b2      a1      a2      (Q14)
 *   Delta       2.0  0.71   549    0   -549  -31631  15285
 *   Theta       6.0  1.20   944    0   -944  -30546  14496
 *   Alpha      10.0  1.60  1156    0  -1156  -29543  14071
 *   Beta       20.0  1.20  2690    0  -2690  -24154  11004
 *   Gamma      38.0  2.00  2740    0  -2740  -16256  10904 */
#pragma once
#include <stdint.h>

#define DSP_EEG_FS 256u
#define DSP_EEG_CHANNELS 4u
#define DSP_EEG_WAVE_N 128u          /* last 0.5 s of channel 0 for the home-screen waveforms */

enum dsp_band {
    DSP_BAND_DELTA = 0,
    DSP_BAND_THETA,
    DSP_BAND_ALPHA,
    DSP_BAND_BETA,
    DSP_BAND_GAMMA,
    DSP_BAND_N
};

typedef struct {
    int16_t b0, b1, b2, a1, a2;     /* Q14 coefficients */
    int16_t x1, x2, y1, y2;         /* Q15 history */
} dsp_biquad;

struct dsp_eeg {
    dsp_biquad bp[DSP_EEG_CHANNELS][DSP_BAND_N];
    int32_t env[DSP_EEG_CHANNELS][DSP_BAND_N];   /* Q15 envelope, 0..32768 */
    int16_t wave[DSP_BAND_N][DSP_EEG_WAVE_N];    /* channel 0 band waveforms, Q15, ring */
    uint8_t wave_pos;
};

void dsp_biquad_reset(dsp_biquad *b);
int16_t dsp_biquad_step(dsp_biquad *b, int16_t x);

void dsp_eeg_init(struct dsp_eeg *e);
/* ch: 0..3 = TP9, AF7, AF8, TP10. raw12: unsigned 12-bit Muse sample (0..4095). */
void dsp_eeg_sample(struct dsp_eeg *e, uint8_t ch, uint16_t raw12);
/* Average envelope of a band across the four channels, Q15 (0..32768). */
int32_t dsp_eeg_band_env(const struct dsp_eeg *e, uint8_t band);
/* Largest envelope of a band among the four channels, Q15 (0..32768). */
int32_t dsp_eeg_band_env_max(const struct dsp_eeg *e, uint8_t band);
