/* SPDX-License-Identifier: MPL-2.0 */
#include "scales.h"

struct scale_def {
    const char *name;
    const char *short_name;
    uint8_t n;
    int8_t deg[7];
};

static const struct scale_def SCALES[GEN_SCALE_N] = {
    {"PENTATONIC MINOR", "PMIN", 5, {0, 3, 5, 7, 10}},
    {"PENTATONIC MAJOR", "PMAJ", 5, {0, 2, 4, 7, 9}},
    {"DORIAN", "DOR", 7, {0, 2, 3, 5, 7, 9, 10}},
    {"LYDIAN", "LYD", 7, {0, 2, 4, 6, 7, 9, 11}},
    {"HARMONIC MINOR", "HARM", 7, {0, 2, 3, 5, 7, 8, 11}},
    {"MAJOR", "MAJ", 7, {0, 2, 4, 5, 7, 9, 11}}
};

uint8_t gen_scale_count(void) { return GEN_SCALE_N; }

const char *gen_scale_name(uint8_t scale) { return SCALES[scale < GEN_SCALE_N ? scale : 0].name; }

const char *gen_scale_short(uint8_t scale) { return SCALES[scale < GEN_SCALE_N ? scale : 0].short_name; }

uint8_t gen_scale_pitch(uint8_t scale, uint8_t root, int16_t degree)
{
    const struct scale_def *s = &SCALES[scale < GEN_SCALE_N ? scale : 0];
    int32_t d = degree, oct = 0, note;
    while (d < 0) {
        d += s->n;
        oct--;
    }
    while (d >= s->n) {
        d -= s->n;
        oct++;
    }
    note = (int32_t)root + oct * 12 + s->deg[d];
    if (note < 0)
        note = 0;
    if (note > 127)
        note = 127;
    return (uint8_t)note;
}

static int in_scale(const struct scale_def *s, int32_t pc)
{
    uint8_t i;
    for (i = 0; i < s->n; i++)
        if (pc == s->deg[i])
            return 1;
    return 0;
}

uint8_t gen_quantize(uint8_t scale, uint8_t note)
{
    const struct scale_def *s = &SCALES[scale < GEN_SCALE_N ? scale : 0];
    int32_t d;
    if (note > 127)
        note = 127;
    if (in_scale(s, (int32_t)note % 12))
        return note;
    for (d = 1; d <= 6; d++) {
        int32_t lo = (int32_t)note - d, hi = (int32_t)note + d;
        if (lo >= 0) {
            int32_t m = lo % 12;
            if (m < 0)
                m += 12;
            if (in_scale(s, m))
                return (uint8_t)lo;
        }
        if (hi <= 127 && in_scale(s, hi % 12))
            return (uint8_t)hi;
    }
    return note;
}
