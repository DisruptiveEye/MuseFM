/* SPDX-License-Identifier: MPL-2.0 */
#include "fm_voice.h"
#include "gen_sine.h"

static int32_t sine_at(uint32_t ph)
{
    uint32_t i = ph >> 24;
    int32_t f = (int32_t)((ph >> 9) & 0x7FFFu);
    int32_t a = gen_sine_q15[i], b = gen_sine_q15[i + 1u];
    return a + (((b - a) * f) >> 15);
}

static uint32_t ms_to_samples(uint32_t ms)
{
    return (ms * 44100u) / 1000u;
}

void gen_voice_reset(struct gen_voice *v)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)v;
    for (i = 0; i < sizeof *v; i++)
        p[i] = 0;
}

void gen_voice_trigger(struct gen_voice *v, uint8_t midi_note, uint16_t attack_ms, uint16_t decay_ms,
                       uint16_t sustain_q12, uint16_t release_ms, uint8_t mod_mult, int16_t depth,
                       int16_t pan, uint16_t vel_q15)
{
    uint32_t atk_n, dec_n, rel_n;
    uint16_t vel = vel_q15 > 32767u ? 32767u : vel_q15;
    int32_t peak = (int32_t)vel << 9;           /* Q24: 32767*512 ~= 1<<24 */
    if (peak <= 0) {
        gen_voice_reset(v);
        return;
    }
    v->ph_car = 0;
    v->ph_mod = 0;
    v->inc = gen_note_inc[midi_note & 127u];
    v->peak = peak;
    v->env = 0;
    if (sustain_q12 > 4096u)
        sustain_q12 = 4096u;
    v->sustain = (peak >> 12) * (int32_t)sustain_q12;
    if (v->sustain > peak)
        v->sustain = peak;
    atk_n = ms_to_samples(attack_ms);
    dec_n = ms_to_samples(decay_ms);
    rel_n = ms_to_samples(release_ms);
    if (atk_n < 1u)
        atk_n = 1u;
    if (dec_n < 1u)
        dec_n = 1u;
    if (rel_n < 1u)
        rel_n = 1u;
    v->atk_step = (uint32_t)peak / atk_n;
    if (v->atk_step == 0)
        v->atk_step = 1;
    v->dec_step = (uint32_t)(peak - v->sustain) / dec_n;
    if (v->dec_step == 0)
        v->dec_step = 1;
    v->rel_samples = rel_n;
    v->rel_step = v->sustain / rel_n;
    if (v->rel_step == 0)
        v->rel_step = 1;
    v->pan = pan;
    v->depth = depth;
    v->mod_mult = mod_mult > 7u ? 7u : mod_mult;
    v->stage = GEN_ENV_ATTACK;
}

void gen_voice_release(struct gen_voice *v)
{
    if (v->stage == GEN_ENV_IDLE)
        return;
    v->rel_step = (uint32_t)v->env / v->rel_samples;
    if (v->rel_step == 0)
        v->rel_step = 1;
    v->stage = GEN_ENV_RELEASE;
}

int16_t gen_voice_sample(struct gen_voice *v, int32_t bend_q15)
{
    uint32_t inc;
    int32_t m, s, amp;
    uint32_t off;

    if (v->stage == GEN_ENV_IDLE)
        return 0;
    switch (v->stage) {
    case GEN_ENV_ATTACK:
        v->env += (int32_t)v->atk_step;
        if (v->env >= v->peak) {
            v->env = v->peak;
            v->stage = (v->sustain >= v->peak) ? GEN_ENV_SUSTAIN : GEN_ENV_DECAY;
        }
        break;
    case GEN_ENV_DECAY:
        if (v->env > v->sustain) {
            v->env -= (int32_t)v->dec_step;
            if (v->env <= v->sustain) {
                v->env = v->sustain;
                v->stage = (v->sustain == 0) ? GEN_ENV_IDLE : GEN_ENV_SUSTAIN;
            }
        } else {
            v->env = v->sustain;
            v->stage = (v->sustain == 0) ? GEN_ENV_IDLE : GEN_ENV_SUSTAIN;
        }
        break;
    case GEN_ENV_RELEASE:
        v->env -= (int32_t)v->rel_step;
        if (v->env <= 0) {
            v->env = 0;
            v->stage = GEN_ENV_IDLE;
        }
        break;
    default:
        break;
    }
    if (v->stage == GEN_ENV_IDLE)
        return 0;

    m = sine_at(v->ph_mod);
    v->ph_mod += v->inc * (uint32_t)v->mod_mult;
    off = (((uint32_t)(int16_t)m) * (uint32_t)(uint16_t)v->depth) << 2;   /* Q15 m * depth (cycles) */
    s = sine_at(v->ph_car + off);

    inc = v->inc;
    if (bend_q15) {
        int32_t d = (int32_t)(inc >> 15) * bend_q15;
        inc = (uint32_t)((int32_t)inc + d);
    }
    v->ph_car += inc;

    amp = v->env >> 12;                         /* Q12 0..4096 */
    s = (s * amp) >> 12;                        /* Q15 */
    return (int16_t)s;
}
