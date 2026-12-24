/* SPDX-License-Identifier: MPL-2.0 */
/* Musical scales and note quantizer for MuseFM's generative engine. */
#pragma once
#include <stdint.h>

enum {
    GEN_SCALE_PENT_MINOR = 0,
    GEN_SCALE_PENT_MAJOR,
    GEN_SCALE_DORIAN,
    GEN_SCALE_LYDIAN,
    GEN_SCALE_HARMONIC_MINOR,
    GEN_SCALE_MAJOR,
    GEN_SCALE_N
};

uint8_t gen_scale_count(void);
const char *gen_scale_name(uint8_t scale);
const char *gen_scale_short(uint8_t scale);
/* MIDI note (0..127) for a scale degree; negative degrees go down octaves, degrees repeat across octaves. */
uint8_t gen_scale_pitch(uint8_t scale, uint8_t root, int16_t degree);
/* Nearest note in the scale to a MIDI note (0..127). */
uint8_t gen_quantize(uint8_t scale, uint8_t note);
