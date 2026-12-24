/* SPDX-License-Identifier: MPL-2.0 */
#include "gen_engine.h"

static const uint8_t BELL_DEG[8] = {0, 2, 4, 7, 5, 3, 9, 4};
static const uint8_t SEQ_PAT[8] = {0, 2, 4, 1, 3, 5, 7, 4};
static const uint8_t BASS_PAT[8] = {0, 0, 4, 2, 0, 5, 4, 2};
static const uint8_t CHORD_ROOT[4] = {0, 3, 4, 2};
static const char *const MODE_NAME[GEN_MODE_N] = {"AMBIENT", "MELODIC", "GROOVE"};

static int32_t clamp_i(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

uint8_t gen_engine_mode_count(void) { return GEN_MODE_N; }
const char *gen_engine_mode_name(uint8_t mode) { return MODE_NAME[mode < GEN_MODE_N ? mode : 0]; }

void gen_engine_init(struct gen_engine *e)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)e;
    for (i = 0; i < sizeof *e; i++)
        p[i] = 0;
    e->mode = GEN_MODE_AMBIENT;
    e->scale = GEN_SCALE_PENT_MINOR;
    e->root = 48;                                   /* C3 */
    e->base[DSP_BAND_DELTA] = 200;
    e->base[DSP_BAND_THETA] = 300;
    e->base[DSP_BAND_ALPHA] = 320;
    e->base[DSP_BAND_BETA] = 960;
    e->base[DSP_BAND_GAMMA] = 1760;
    e->delay_mix_s = 600;
    e->delay_fb_s = 700;
    e->bright_s = 1400;
    e->restart = 1;
}

void gen_engine_set_muted(struct gen_engine *e, uint8_t muted) { e->muted = muted; }
void gen_engine_set_mode(struct gen_engine *e, uint8_t mode) { e->mode = mode % GEN_MODE_N; e->restart++; }
void gen_engine_set_scale(struct gen_engine *e, uint8_t scale) { e->scale = scale % gen_scale_count(); e->restart++; }
void gen_engine_set_root(struct gen_engine *e, uint8_t root) { e->root = root > 96 ? 96 : root; e->restart++; }

void gen_engine_set_baseline(struct gen_engine *e, const int32_t base[DSP_BAND_N])
{
    uint32_t b;
    for (b = 0; b < DSP_BAND_N; b++)
        e->base[b] = clamp_i(base[b], 32, 32768);
}

void gen_engine_set_bands(struct gen_engine *e, const int32_t bands[DSP_BAND_N])
{
    uint32_t b;
    for (b = 0; b < DSP_BAND_N; b++)
        e->raw_band[b] = bands[b];
}

void gen_engine_set_tilt(struct gen_engine *e, int32_t x, int32_t y, int32_t z)
{
    e->tilt_x = x;
    e->tilt_y = y;
    e->tilt_z = z;
}

void gen_engine_blink(struct gen_engine *e, int16_t strength)
{
    e->blink_strength = strength;
    e->blink_seq++;
}

void gen_engine_shake(struct gen_engine *e) { e->shake_seq++; }

void gen_engine_set_heart_rate(struct gen_engine *e, uint32_t bpm)
{
    if (bpm > 200u)
        bpm = 200u;
    if (bpm != 0u && bpm < 35u)
        bpm = 35u;
    if (e->hr_bpm == bpm)
        return;
    e->hr_bpm = bpm;
    if (bpm) {
        uint32_t beat = 2646000u / bpm;           /* 60 s * 44100 / bpm */
        e->beat_samples = beat;
        e->step8_samples = beat >> 1;             /* MELODIC: one 8th note per step */
        if (e->step8_samples < 6000u)
            e->step8_samples = 6000u;
        e->step16_samples = beat >> 2;
        if (e->step16_samples < 3000u)
            e->step16_samples = 3000u;
    } else {
        e->beat_samples = 0;
        e->step8_samples = 0;
        e->step16_samples = 0;
        e->heart_pulse = 0;
        e->heart_phase = 0;
    }
}

void gen_engine_calib_start(struct gen_engine *e)
{
    uint32_t b;
    for (b = 0; b < DSP_BAND_N; b++)
        e->calib_sum[b] = 0;
    e->calib_n = 0;
    e->calib_start_ms = 0;
    e->calib_state = 1;
}

void gen_engine_calib_tick(struct gen_engine *e, const int32_t bands[DSP_BAND_N], uint32_t now_ms)
{
    uint32_t b;
    if (e->calib_state != 1u)
        return;
    if (e->calib_n == 0)
        e->calib_start_ms = now_ms;
    for (b = 0; b < DSP_BAND_N; b++) {
        int32_t v = bands[b];
        e->calib_sum[b] += (uint32_t)(v < 0 ? 0 : v);
    }
    e->calib_n++;
    if (now_ms - e->calib_start_ms >= 6000u && e->calib_n > 10u) {
        for (b = 0; b < DSP_BAND_N; b++) {
            int32_t avg = (int32_t)(e->calib_sum[b] / e->calib_n);
            e->base[b] = avg < 32 ? 32 : avg;
        }
        e->calib_state = 2;
    }
}

uint8_t gen_engine_calib_state(struct gen_engine *e) { return e->calib_state; }

static void voices_reset_all(struct gen_engine *e)
{
    uint32_t i;
    for (i = 0; i < GEN_VOICES; i++)
        gen_voice_reset(&e->voices[i]);
}

static void engine_enter(struct gen_engine *e)
{
    uint8_t mode = e->mode;
    voices_reset_all(e);
    e->clock = 0;
    e->next_step = 0;
    e->step_idx = 0;
    e->bell_idx = 0;
    e->pat_idx = 0;
    e->lp[0] = e->lp[1] = 0;
    e->blink_seen = e->blink_seq;
    e->shake_seen = e->shake_seq;
    if (mode == GEN_MODE_AMBIENT) {
        gen_voice_trigger(&e->voices[0], e->root, 1200, 1000, 2800, 1800, 1, 1200, -11000, 28000);
        gen_voice_trigger(&e->voices[1], gen_scale_pitch(e->scale, e->root, 4), 1400, 1200, 2500, 2000, 2, 900, 11000, 24000);
    }
}

static uint16_t blink_vel(int16_t strength)
{
    int32_t v = 14000 + ((int32_t)strength >> 2);
    if (v < 14000)
        v = 14000;
    if (v > 30000)
        v = 30000;
    return (uint16_t)v;
}

static void trigger_bell(struct gen_engine *e, int16_t strength, uint8_t voice_off, uint8_t degree_base)
{
    uint32_t vi = (uint32_t)(2 + (e->bell_idx + voice_off) % 2u);
    uint8_t note = gen_scale_pitch(e->scale, (uint8_t)(e->root + 12), (int16_t)(BELL_DEG[e->bell_idx & 7u] + degree_base));
    int16_t pan = (e->bell_idx & 1u) ? 9000 : -9000;
    gen_voice_trigger(&e->voices[vi], note, 5, 1200, 0, 700, 3, 1600, pan, blink_vel(strength));
    e->bell_idx++;
}

static void trigger_snare(struct gen_engine *e, int16_t strength)
{
    uint8_t note = gen_scale_pitch(e->scale, (uint8_t)(e->root + 36), (int16_t)(e->bell_idx & 3u));
    int16_t pan = (e->bell_idx & 1u) ? 6000 : -6000;
    gen_voice_trigger(&e->voices[1], note, 1, 140, 0, 60, 5, 3200, pan, blink_vel(strength));
    e->bell_idx++;
}

static void handle_blink(struct gen_engine *e, int16_t strength)
{
    if (e->mode == GEN_MODE_AMBIENT) {
        trigger_bell(e, strength, 0, 0);
    } else if (e->mode == GEN_MODE_MELODIC) {
        e->pat_idx = (uint8_t)((e->pat_idx + 3u) & 7u);
        trigger_bell(e, strength, 1, 7);
    } else {
        trigger_snare(e, strength);
    }
}

static void handle_shake(struct gen_engine *e)
{
    if (e->mode == GEN_MODE_AMBIENT)
        trigger_bell(e, 18000, 1, 7);
    else if (e->mode == GEN_MODE_GROOVE)
        trigger_snare(e, 22000);
}

static uint32_t melodic_step_samples(struct gen_engine *e)
{
    int32_t ms;
    if (e->hr_bpm && e->step8_samples)
        return e->step8_samples;                  /* locked to the heart rate: one 8th per step */
    ms = 340 - (e->act[DSP_BAND_BETA] >> 4) - (e->tilt_s >> 5);
    if (ms < 80)
        ms = 80;
    if (ms > 420)
        ms = 420;
    return (uint32_t)ms * 44u;
}

static uint32_t groove_step_samples(struct gen_engine *e)
{
    if (e->hr_bpm && e->step16_samples)
        return e->step16_samples;
    return 7350u;                                 /* 90 BPM fallback: one 16th note */
}

static void groove_step(struct gen_engine *e)
{
    uint8_t step = e->step_idx & 15u;
    uint8_t bass_root = (uint8_t)(e->root >= 12 ? e->root - 12 : e->root);
    uint32_t k;

    if ((step & 3u) == 0u) {                      /* kick on every beat */
        gen_voice_trigger(&e->voices[0], bass_root, 2, 160, 0, 100, 1, 700, 0, 30000);
    }
    if ((step & 1u) == 0u) {                      /* bass on 8ths */
        uint8_t deg = BASS_PAT[(step >> 1) & 7u];
        if (e->act[DSP_BAND_ALPHA] > 2800)
            deg = (uint8_t)(deg + 2);
        gen_voice_trigger(&e->voices[2], gen_scale_pitch(e->scale, e->root, (int16_t)deg), 6, 220, 0, 100,
                          2, 700, 0, 26000);
    }
    if (step == 0u) {                             /* chord stab at the bar start, 4-bar progression */
        uint8_t prog = (uint8_t)((e->step_idx >> 4) & 3u);
        int16_t base_deg = CHORD_ROOT[prog];
        static const int16_t PAD_PAN[3] = {-12000, 0, 12000};
        for (k = 0; k < 3u; k++) {
            uint8_t note = gen_scale_pitch(e->scale, (uint8_t)(e->root + 12), (int16_t)(base_deg + (int16_t)k * 2));
            gen_voice_trigger(&e->voices[3u + k], note, 12, 900, 0, 300, (uint8_t)(1u + (k & 1u)),
                              (int16_t)(500 + (k * 100)), PAD_PAN[k], 17000);
        }
    }
    e->step_idx++;
}

static void melodic_trigger(struct gen_engine *e)
{
    uint32_t vi = (uint32_t)(e->step_idx & 3u);
    int16_t deg = (int16_t)SEQ_PAT[(e->step_idx + e->pat_idx) & 7u];
    uint8_t base = (uint8_t)(e->root + 12);
    int16_t pan;
    if (e->act[DSP_BAND_ALPHA] > 2800)
        deg += 7;                                   /* higher register with alpha */
    pan = (e->step_idx & 1u) ? 8000 : -8000;
    gen_voice_trigger(&e->voices[vi], gen_scale_pitch(e->scale, base, deg), 5, 380, 0, 250, 2,
                      (int16_t)clamp_i(900 + ((e->act[DSP_BAND_ALPHA] + e->act[DSP_BAND_THETA]) >> 1), 0, 8192),
                      pan, 24000);
    e->step_idx++;
}

void gen_engine_render(struct gen_engine *e, int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, b;
    int32_t master = (int32_t)(master_q12 > 4096u ? 4096u : master_q12);
    int32_t bright_t, mix_t, fb_t, depth;

    if (e->muted) {
        for (i = 0; i < 2u * n; i++)
            lr[i] = 0;
        return;
    }
    if (e->restart != e->restart_seen) {
        e->restart_seen = e->restart;
        engine_enter(e);
    }
    /* smooth controls once per block (5.8 ms) */
    for (b = 0; b < DSP_BAND_N; b++) {
        int32_t raw = e->raw_band[b];
        int32_t d = raw - e->base[b];
        int32_t target = 2048 + (d << (b == DSP_BAND_GAMMA ? 2 : 3));
        target = clamp_i(target, 0, 4095);
        e->act[b] += (target - e->act[b]) >> 3;
    }
    {
        int32_t tn = clamp_i((e->tilt_y + 32768) >> 4, 0, 4095);
        e->tilt_s += (tn - e->tilt_s) >> 3;
    }
    if (e->mode == GEN_MODE_AMBIENT) {
        bright_t = 800 + ((e->act[DSP_BAND_ALPHA] + e->act[DSP_BAND_BETA]) >> 2) + (e->tilt_s >> 1);
        mix_t = 700 + ((e->tilt_s * 2600) >> 12);
        fb_t = 700 + ((e->tilt_s * 1800) >> 12);
    } else if (e->mode == GEN_MODE_MELODIC) {
        bright_t = 900 + ((e->act[DSP_BAND_ALPHA] + e->act[DSP_BAND_THETA]) >> 2) + (e->tilt_s >> 2);
        mix_t = 600 + ((e->tilt_s * 2000) >> 12);
        fb_t = 600 + ((e->tilt_s * 1500) >> 12);
    } else {
        bright_t = 1000 + ((e->act[DSP_BAND_ALPHA] + e->act[DSP_BAND_BETA]) >> 2) + (e->tilt_s >> 1);
        mix_t = 500 + ((e->tilt_s * 1800) >> 12);
        fb_t = 500 + ((e->tilt_s * 1500) >> 12);
    }
    e->bright_s += (clamp_i(bright_t, 0, 4095) - e->bright_s) >> 3;
    e->delay_mix_s += (clamp_i(mix_t, 0, 4095) - e->delay_mix_s) >> 3;
    e->delay_fb_s += (clamp_i(fb_t, 0, 3000) - e->delay_fb_s) >> 3;

    depth = (int32_t)clamp_i(400 + ((e->act[DSP_BAND_ALPHA] + e->act[DSP_BAND_THETA]) >> 1), 0, 8192);
    if (e->mode == GEN_MODE_AMBIENT) {
        e->voices[0].depth = (int16_t)depth;
        e->voices[1].depth = (int16_t)(depth - (depth >> 2));
    }

    if (e->blink_seq != e->blink_seen) {
        e->blink_seen = e->blink_seq;
        handle_blink(e, e->blink_strength);
    }
    if (e->shake_seq != e->shake_seen) {
        e->shake_seen = e->shake_seq;
        handle_shake(e);
    }

    for (i = 0; i < n; i++) {
        int32_t sl = 0, sr = 0, shift, dry_l, dry_r, dl, dr, in_l, in_r, out_l, out_r, g;
        int32_t bend0 = 0, bend1 = 0;
        uint32_t vi;

        if (e->mode == GEN_MODE_AMBIENT) {
            /* very slow opposite detune on the two drones: a soft stereo chorus, no rhythmic pulse */
            uint32_t x = e->lfo_phase >> 16;
            int32_t tri = (int32_t)(x < 32768u ? x : 65535u - x);
            int32_t bend = ((tri - 16384) * 180) >> 15;
            e->lfo_phase += 6817u;                   /* ~0.07 Hz at 44.1 kHz */
            bend0 = bend;
            bend1 = -bend;
        }
        e->clock++;
        if (e->mode == GEN_MODE_MELODIC && e->clock >= e->next_step) {
            melodic_trigger(e);
            e->next_step = e->clock + melodic_step_samples(e);
        } else if (e->mode == GEN_MODE_GROOVE && e->clock >= e->next_step) {
            groove_step(e);
            e->next_step = e->clock + groove_step_samples(e);
        }
        for (vi = 0; vi < GEN_VOICES; vi++) {
            struct gen_voice *v = &e->voices[vi];
            int16_t s;
            int32_t rg, lg, bend;
            if (v->stage == GEN_ENV_IDLE)
                continue;
            bend = vi == 0u ? bend0 : (vi == 1u ? bend1 : 0);
            s = gen_voice_sample(v, bend);
            if (!s)
                continue;
            rg = ((int32_t)v->pan + 32768) >> 1;
            lg = 32767 - rg;
            sl += ((int32_t)s * lg) >> 15;
            sr += ((int32_t)s * rg) >> 15;
        }
        /* brightness: one-pole low-pass whose cutoff follows the controls */
        shift = 5 - (e->bright_s >> 10);
        if (shift < 1)
            shift = 1;
        if (shift > 5)
            shift = 5;
        e->lp[0] += (sl - e->lp[0]) >> shift;
        e->lp[1] += (sr - e->lp[1]) >> shift;
        dry_l = e->lp[0];
        dry_r = e->lp[1];

        dl = e->delay[0][e->delay_pos];
        dr = e->delay[1][e->delay_pos];
        in_l = clamp_i(dry_l + ((dl * e->delay_fb_s) >> 12), -32768, 32767);
        in_r = clamp_i(dry_r + ((dr * e->delay_fb_s) >> 12), -32768, 32767);
        e->delay[0][e->delay_pos] = (int16_t)in_l;
        e->delay[1][e->delay_pos] = (int16_t)in_r;
        e->delay_pos = (e->delay_pos + 1u) & (GEN_DELAY_N - 1u);
        out_l = dry_l + ((dl * e->delay_mix_s) >> 12);
        out_r = dry_r + ((dr * e->delay_mix_s) >> 12);

        g = (out_l * master) >> 12;
        g *= 128;
        if (g > 8388607)
            g = 8388607;
        else if (g < -8388608)
            g = -8388608;
        lr[2u * i] = g;
        g = (out_r * master) >> 12;
        g *= 128;
        if (g > 8388607)
            g = 8388607;
        else if (g < -8388608)
            g = -8388608;
        lr[2u * i + 1u] = g;
    }
}
