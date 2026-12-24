/* SPDX-License-Identifier: MPL-2.0 */
#include "eeg_bands.h"
#include "fixed.h"

/* b0, b1, b2, a1, a2 in Q14; see the table in eeg_bands.h. */
static const int16_t EEG_COEF[DSP_BAND_N][5] = {
    {549, 0, -549, -31631, 15285},
    {944, 0, -944, -30546, 14496},
    {1156, 0, -1156, -29543, 14071},
    {2690, 0, -2690, -24154, 11004},
    {2740, 0, -2740, -16256, 10904}
};

#define EEG_ENV_ALPHA 10090      /* 1 - exp(-2*pi*15/256) in Q15 (~15 Hz follower) */

void dsp_biquad_reset(dsp_biquad *b)
{
    b->x1 = b->x2 = b->y1 = b->y2 = 0;
}

int16_t dsp_biquad_step(dsp_biquad *b, int16_t x)
{
    int32_t acc = ((int32_t)b->b0 * x) >> 14;
    acc += ((int32_t)b->b1 * b->x1) >> 14;
    acc += ((int32_t)b->b2 * b->x2) >> 14;
    acc -= ((int32_t)b->a1 * b->y1) >> 14;
    acc -= ((int32_t)b->a2 * b->y2) >> 14;
    b->x2 = b->x1;
    b->x1 = x;
    b->y2 = b->y1;
    b->y1 = dsp_sat16(acc);
    return b->y1;
}

void dsp_eeg_init(struct dsp_eeg *e)
{
    uint32_t ch, b;
    e->wave_pos = 0;
    for (ch = 0; ch < DSP_EEG_CHANNELS; ch++) {
        for (b = 0; b < DSP_BAND_N; b++) {
            dsp_biquad *q = &e->bp[ch][b];
            q->b0 = EEG_COEF[b][0];
            q->b1 = EEG_COEF[b][1];
            q->b2 = EEG_COEF[b][2];
            q->a1 = EEG_COEF[b][3];
            q->a2 = EEG_COEF[b][4];
            q->x1 = q->x2 = q->y1 = q->y2 = 0;
            e->env[ch][b] = 0;
        }
    }
    for (b = 0; b < DSP_BAND_N; b++) {
        uint32_t i;
        for (i = 0; i < DSP_EEG_WAVE_N; i++)
            e->wave[b][i] = 0;
    }
}

void dsp_eeg_sample(struct dsp_eeg *e, uint8_t ch, uint16_t raw12)
{
    int16_t x;
    uint32_t b;
    if (ch >= DSP_EEG_CHANNELS)
        return;
    if (raw12 > 4095u)
        raw12 = 4095u;
    x = (int16_t)(((int32_t)raw12 - 2048) << 4);     /* 12-bit unsigned -> Q15 signed around midscale */
    for (b = 0; b < DSP_BAND_N; b++) {
        int16_t y = dsp_biquad_step(&e->bp[ch][b], x);
        int32_t mag = dsp_abs((int32_t)y);
        int32_t env = e->env[ch][b];
        env += ((mag - env) * EEG_ENV_ALPHA) >> 15;
        e->env[ch][b] = env < 0 ? 0 : env > 32768 ? 32768 : env;
        if (ch == 0u)
            e->wave[b][e->wave_pos] = y;
    }
    if (ch == 0u)
        e->wave_pos = (uint8_t)((e->wave_pos + 1u) & (DSP_EEG_WAVE_N - 1u));
}

int32_t dsp_eeg_band_env(const struct dsp_eeg *e, uint8_t band)
{
    uint32_t ch;
    int32_t sum = 0;
    if (band >= DSP_BAND_N)
        return 0;
    for (ch = 0; ch < DSP_EEG_CHANNELS; ch++)
        sum += e->env[ch][band];
    return sum >> 2;
}

int32_t dsp_eeg_band_env_max(const struct dsp_eeg *e, uint8_t band)
{
    uint32_t ch;
    int32_t mx = 0;
    if (band >= DSP_BAND_N)
        return 0;
    for (ch = 0; ch < DSP_EEG_CHANNELS; ch++)
        if (e->env[ch][band] > mx)
            mx = e->env[ch][band];
    return mx;
}
