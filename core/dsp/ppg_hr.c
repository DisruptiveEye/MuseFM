/* SPDX-License-Identifier: MPL-2.0 */
#include "ppg_hr.h"
#include "fixed.h"

/* fs = 64 Hz, Q14, generated for this file:
 * high-pass 0.5 Hz, Q 0.707: b0 15825, b1 -31650, b2 15825, a1 -31631, a2 15285
 * low-pass 4.0 Hz, Q 0.707:  b0 491,   b1 982,    b2 491,   a1 -23826, a2 9405 */
static const int16_t HR_HP[5] = {15825, -31650, 15825, -31631, 15285};
static const int16_t HR_LP[5] = {491, 982, 491, -23826, 9405};

static void hr_set_coef(dsp_biquad *q, const int16_t c[5])
{
    q->b0 = c[0];
    q->b1 = c[1];
    q->b2 = c[2];
    q->a1 = c[3];
    q->a2 = c[4];
    dsp_biquad_reset(q);
}

void dsp_hr_init(struct dsp_hr *h)
{
    uint32_t i;
    hr_set_coef(&h->hp1, HR_HP);
    hr_set_coef(&h->hp2, HR_HP);
    hr_set_coef(&h->lp, HR_LP);
    h->dc = 0;
    h->amp = 0;
    for (i = 0; i < DSP_HR_BUF; i++)
        h->buf[i] = 0;
    h->pos = h->count = h->n = 0;
    h->last_good = h->last_lag = h->stable = 0;
    h->bpm = 0;
    h->conf = 0;
    h->primed = 0;
}

static void hr_correlate(struct dsp_hr *h)
{
    uint32_t start = (h->pos + DSP_HR_BUF - DSP_HR_SEG) & (DSP_HR_BUF - 1u);
    uint32_t k, lag;
    int32_t e0 = 0, best = -1, conf = 0;
    uint32_t best_lag = 0;

    for (k = 0; k < DSP_HR_SEG; k++) {
        int32_t v = h->buf[(start + k) & (DSP_HR_BUF - 1u)];
        e0 += (v * v) >> 8;
    }
    if (e0 < 1024)
        return;
    for (lag = DSP_HR_LAG_MIN; lag <= DSP_HR_LAG_MAX; lag++) {
        int32_t c = 0;
        for (k = 0; k + lag < DSP_HR_SEG; k++) {
            int32_t a = h->buf[(start + k) & (DSP_HR_BUF - 1u)];
            int32_t b = h->buf[(start + k + lag) & (DSP_HR_BUF - 1u)];
            c += (a * b) >> 8;
        }
        if (c > best) {
            best = c;
            best_lag = lag;
        }
    }
    if (best > 0) {
        conf = best / (e0 >> 10);
        if (conf > 1024)
            conf = 1024;
    }
    h->conf = (uint16_t)conf;
    if (conf >= DSP_HR_CONF_MIN) {
        if (h->last_lag && (best_lag + 2u >= h->last_lag) && (best_lag <= h->last_lag + 2u))
            h->stable++;
        else
            h->stable = 0;
        h->last_lag = best_lag;
        if (h->stable >= 2u) {
            int32_t nb = (int32_t)((3840u + (best_lag >> 1)) / best_lag);   /* 60 * 64 / lag */
            if (h->bpm == 0) {
                h->bpm = (uint32_t)nb;
            } else {
                int32_t cur = (int32_t)h->bpm;
                cur += (nb - cur) >> 2;
                cur = dsp_clamp(cur, 30, 210);
                h->bpm = (uint32_t)cur;
            }
            h->last_good = h->n;
        }
    } else {
        h->stable = 0;
    }
}

void dsp_hr_step(struct dsp_hr *h, uint32_t raw24)
{
    int32_t x, ac, mag, xq, y;
    uint32_t div;

    if (!h->primed) {
        h->primed = 1;
        h->dc = (int32_t)raw24;
        return;
    }
    x = (int32_t)raw24;
    h->dc += (x - h->dc) >> 4;                 /* ~0.6 Hz coarse high-pass */
    ac = x - h->dc;
    mag = dsp_abs(ac);
    h->amp += (mag - h->amp) >> 5;
    div = (uint32_t)(h->amp >> 14) + 1u;
    xq = ac / (int32_t)div;
    xq = dsp_clamp(xq, -32768, 32767);

    y = dsp_biquad_step(&h->hp1, (int16_t)xq);
    y = dsp_biquad_step(&h->hp2, (int16_t)y);
    y = dsp_biquad_step(&h->lp, (int16_t)y);
    h->buf[h->pos] = y;
    h->pos = (h->pos + 1u) & (DSP_HR_BUF - 1u);
    if (h->count < DSP_HR_BUF)
        h->count++;
    h->n++;

    if (h->count == DSP_HR_BUF && (h->n & 31u) == 0u)
        hr_correlate(h);
    if (h->bpm && (h->n - h->last_good) > 3u * DSP_HR_FS) {
        h->bpm = 0;
        h->stable = 0;
        h->last_lag = 0;
    }
}
