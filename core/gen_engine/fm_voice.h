/* SPDX-License-Identifier: MPL-2.0 */
/* Two-operator FM voice: fixed-point Q15 sine oscillators, Q24 linear ADSR, stereo pan metadata. */
#pragma once
#include <stdint.h>

enum { GEN_ENV_IDLE = 0, GEN_ENV_ATTACK, GEN_ENV_DECAY, GEN_ENV_SUSTAIN, GEN_ENV_RELEASE };

struct gen_voice {
    uint32_t ph_car, ph_mod, inc;
    int32_t env;                 /* Q24, 0..1<<24 */
    int32_t peak;                /* Q24 velocity-scaled peak */
    int32_t sustain;             /* Q24 sustain level */
    uint32_t atk_step, dec_step; /* Q24 per sample */
    uint32_t rel_step, rel_samples;
    int16_t pan;                 /* -32767..32767 */
    int16_t depth;               /* modulator depth in Q15 cycle units: 8192 = 0.25 cycle */
    uint8_t mod_mult;            /* modulator frequency multiplier (0..7) */
    uint8_t stage;
};

void gen_voice_reset(struct gen_voice *v);
/* Trigger a note. attack/decay/release in ms; sustain_q12 0..4096; vel_q15 0..32767. */
void gen_voice_trigger(struct gen_voice *v, uint8_t midi_note, uint16_t attack_ms, uint16_t decay_ms,
                       uint16_t sustain_q12, uint16_t release_ms, uint8_t mod_mult, int16_t depth,
                       int16_t pan, uint16_t vel_q15);
void gen_voice_release(struct gen_voice *v);
/* Render one mono sample, Q15. bend_q15 is a fractional frequency offset (bend/32768, e.g. 3400 = +10%). */
int16_t gen_voice_sample(struct gen_voice *v, int32_t bend_q15);
