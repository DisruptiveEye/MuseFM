/* SPDX-License-Identifier: MPL-2.0 */
#include "eog_blink.h"
#include "fixed.h"

#define EOG_BASE_ALPHA 400              /* 1 - exp(-2*pi*0.5/256) in Q15: ~0.5 Hz baseline */
#define EOG_LP_ALPHA 5842               /* 1 - exp(-2*pi*8/256) in Q15: ~8 Hz low-pass */
#define EOG_NOISE_SHIFT 9               /* ~2 s noise average (1/512 per sample) */
#define EOG_FLOOR 1400                  /* 87 raw counts (~43 uV): rejects most EEG / muscle noise */
#define EOG_NOISE_CAP 1200              /* keep a blink from raising the threshold permanently */
#define EOG_CEIL 14000
#define EOG_ABOVE_N 4u                  /* ~16 ms above threshold: a blink, not a spike */

void dsp_eog_init(struct dsp_eog *e)
{
    e->slow = 0;
    e->lp = 0;
    e->env = 0;
    e->noise = 0;
    e->hold = 0;
    e->above = 0;
    e->value = 0;
    e->strength = 0;
    e->mag = 0;
    e->thr = EOG_FLOOR;
    e->floor = EOG_FLOOR;
    e->count = 0;
    e->primed = 0;
    e->armed = 1;
}

void dsp_eog_set_floor(struct dsp_eog *e, int32_t floor)
{
    if (floor < 400)
        floor = 400;
    if (floor > 6000)
        floor = 6000;
    e->floor = floor;
}

int16_t dsp_eog_step(struct dsp_eog *e, int16_t x_q15)
{
    int32_t hp, mag, thr;
    if (!e->primed) {
        e->primed = 1;
        e->slow = x_q15;
        e->value = 0;
        return 0;
    }
    e->slow += (((int32_t)x_q15 - e->slow) * EOG_BASE_ALPHA) >> 15;
    hp = (int32_t)x_q15 - e->slow;
    e->lp += ((hp - e->lp) * EOG_LP_ALPHA) >> 15;
    e->value = dsp_sat16(e->lp);
    mag = dsp_abs(e->lp);
    if (mag > e->env)
        e->env += (mag - e->env) >> 2;      /* attack ~4 samples */
    else
        e->env -= e->env >> 5;              /* decay ~32 samples (~125 ms) */
    if (e->env < 0)
        e->env = 0;
    e->mag = dsp_sat16(e->env);
    if (e->hold > 0) {
        e->hold--;
        e->above = 0;
    } else {
        thr = e->noise * 2 + e->floor;
        if (thr > EOG_CEIL)
            thr = EOG_CEIL;
        e->thr = dsp_sat16(thr);
        if (e->env < thr) {
            e->noise += (mag - e->noise) >> EOG_NOISE_SHIFT;
            if (e->noise < 0)
                e->noise = 0;
            if (e->noise > EOG_NOISE_CAP)
                e->noise = EOG_NOISE_CAP;
            thr = e->noise * 2 + e->floor;
            if (thr > EOG_CEIL)
                thr = EOG_CEIL;
            e->thr = dsp_sat16(thr);
        }
        if (!e->armed) {
            e->above = 0;
            if (e->env < (thr >> 1))
                e->armed = 1;                /* the tail has died: ready for another blink */
        } else if (e->env > thr) {
            if (++e->above >= (int32_t)EOG_ABOVE_N) {
                e->above = 0;
                e->hold = (int32_t)DSP_EOG_HOLD_SAMPLES;
                e->armed = 0;
                e->count++;
                e->strength = dsp_sat16(e->env);
                return e->strength;
            }
        } else {
            e->above = 0;
        }
    }
    return 0;
}
