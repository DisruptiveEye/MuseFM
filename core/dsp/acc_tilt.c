/* SPDX-License-Identifier: MPL-2.0 */
#include "acc_tilt.h"
#include "fixed.h"

#define ACC_LP_Q8 55                    /* ~2.1 Hz low-pass at 52 Hz (Q8 alpha) */
#define ACC_ENV_Q8 64                   /* movement envelope, ~0.25 per sample */
#define ACC_BASE_Q8 4                   /* slow movement baseline, ~0.016 per sample */
#define ACC_SHAKE_HOLD 9u               /* ~173 ms at 52 Hz */
#define ACC_SHAKE_DEFAULT 1200          /* raw counts above baseline */

void dsp_acc_init(struct dsp_acc *a)
{
    a->lx = a->ly = a->lz = 0;
    a->env = a->base = a->motion = 0;
    a->shake_level = ACC_SHAKE_DEFAULT;
    a->hold = 0;
    a->shake_count = 0;
    a->dx = a->dy = 0;
    a->dz = 0;
    a->primed = 0;
}

void dsp_acc_set_shake_level(struct dsp_acc *a, int32_t level)
{
    a->shake_level = level < 0 ? 0 : level;
}

int dsp_acc_step(struct dsp_acc *a, int16_t x, int16_t y, int16_t z)
{
    int32_t ix, iy, iz, jerk;
    uint32_t sum, m;
    int event = 0;

    if (!a->primed) {
        a->primed = 1;
        a->lx = (int32_t)x << 8;
        a->ly = (int32_t)y << 8;
        a->lz = (int32_t)z << 8;
        a->env = a->base = 0;
        a->hold = 0;
    } else {
        a->lx += ((((int32_t)x << 8) - a->lx) * ACC_LP_Q8) >> 8;
        a->ly += ((((int32_t)y << 8) - a->ly) * ACC_LP_Q8) >> 8;
        a->lz += ((((int32_t)z << 8) - a->lz) * ACC_LP_Q8) >> 8;
    }
    ix = a->lx >> 8;
    iy = a->ly >> 8;
    iz = a->lz >> 8;

    jerk = dsp_abs((int32_t)x - ix) + dsp_abs((int32_t)y - iy) + dsp_abs((int32_t)z - iz);
    a->env += ((jerk - a->env) * ACC_ENV_Q8) >> 8;
    a->base += ((jerk - a->base) * ACC_BASE_Q8) >> 8;
    a->motion = a->env - a->base;
    if (a->motion < 0)
        a->motion = 0;

    if (a->hold > 0) {
        a->hold--;
    } else if (a->env > a->base + a->shake_level) {
        a->hold = ACC_SHAKE_HOLD;
        a->shake_count++;
        event = 1;
    }

    /* direction cosines of gravity (skip when the magnitude is implausibly small) */
    ix = dsp_clamp(ix, -32768, 32767);
    iy = dsp_clamp(iy, -32768, 32767);
    iz = dsp_clamp(iz, -32768, 32767);
    {
        int32_t ax = dsp_abs(ix), ay = dsp_abs(iy), az = dsp_abs(iz);
        sum = (uint32_t)ax * (uint32_t)ax + (uint32_t)ay * (uint32_t)ay + (uint32_t)az * (uint32_t)az;
    }
    m = dsp_isqrt(sum);
    if (m < 512u) {
        a->dx = a->dy = a->dz = 0;
    } else {
        int32_t mi = (int32_t)m;
        a->dx = dsp_sat16((ix * 32767) / mi);
        a->dy = dsp_sat16((iy * 32767) / mi);
        a->dz = dsp_sat16((iz * 32767) / mi);
    }
    return event;
}
