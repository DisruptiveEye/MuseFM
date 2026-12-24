/* SPDX-License-Identifier: MPL-2.0 */
/* Host tests for MuseFM's generative FM engine: scales/quantizer, voice envelope, modes, controls, calibration. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gen.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("gen: %-72s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}

static int render_peak(struct gen_engine *e, uint32_t blocks, int32_t *peak_out)
{
    int32_t lr[2 * 256];
    uint32_t b, i;
    int32_t peak = 0;
    for (b = 0; b < blocks; b++) {
        gen_engine_render(e, lr, 256, 4096);
        for (i = 0; i < 512; i++) {
            int32_t v = lr[i] < 0 ? -lr[i] : lr[i];
            if (v > peak)
                peak = v;
        }
    }
    if (peak_out)
        *peak_out = peak;
    return peak > 0;
}

static void test_scales(void)
{
    check("scale count is six", gen_scale_count() == 6);
    check("C major scale pitch", gen_scale_pitch(GEN_SCALE_MAJOR, 60, 2) == 64);    /* E4 */
    check("negative degree goes down an octave", gen_scale_pitch(GEN_SCALE_MAJOR, 60, -7) == 48);
    check("quantize C#4 to C major", gen_quantize(GEN_SCALE_MAJOR, 61) == 60);
    check("pentatonic minor has no D natural", gen_quantize(GEN_SCALE_PENT_MINOR, 62) != 62);
}

static void test_voice(void)
{
    struct gen_voice v;
    int i, peak = 0;
    gen_voice_reset(&v);
    gen_voice_trigger(&v, 69, 5, 500, 2048, 300, 2, 1200, 0, 30000);
    for (i = 0; i < 44100 / 10; i++) {
        int16_t s = gen_voice_sample(&v, 0);
        int a = s < 0 ? -s : s;
        if (a > peak)
            peak = a;
    }
    check("voice produces sound while gated", peak > 2000);
    gen_voice_release(&v);
    for (i = 0; i < 44100 / 2; i++)
        gen_voice_sample(&v, 0);
    check("voice releases to idle", v.stage == GEN_ENV_IDLE);
}

static void test_engine_modes(void)
{
    struct gen_engine e;
    int32_t lr[2 * 256], peak = 0;
    uint32_t i;
    int32_t bands[DSP_BAND_N] = {200, 300, 900, 1000, 1600};

    gen_engine_init(&e);
    gen_engine_set_bands(&e, bands);
    gen_engine_set_tilt(&e, 8000, 16000, 20000);
    check("ambient mode renders audio", render_peak(&e, 80, &peak));
    check("ambient peak is bounded", peak <= 8388607);

    gen_engine_set_mode(&e, GEN_MODE_MELODIC);
    gen_engine_blink(&e, 16000);
    check("melodic mode renders audio after blink", render_peak(&e, 160, &peak));

    gen_engine_set_mode(&e, GEN_MODE_GROOVE);
    gen_engine_set_heart_rate(&e, 90);
    gen_engine_blink(&e, 18000);
    gen_engine_shake(&e);
    check("groove mode renders with heartbeat/blink/shake", render_peak(&e, 200, &peak));

    gen_engine_set_muted(&e, 1);
    gen_engine_render(&e, lr, 256, 4096);
    {
        int nonzero = 0;
        for (i = 0; i < 512; i++)
            nonzero |= lr[i] != 0;
        check("muted engine is silent", !nonzero);
    }
}

static void test_calibration(void)
{
    struct gen_engine e;
    int32_t bands[DSP_BAND_N] = {100, 200, 300, 900, 1500};
    int32_t t;
    gen_engine_init(&e);
    gen_engine_calib_start(&e);
    for (t = 0; t <= 6500; t += 50)
        gen_engine_calib_tick(&e, bands, (uint32_t)t);
    check("calibration completes after 6 s", gen_engine_calib_state(&e) == 2);
    check("calibration keeps the baseline", e.base[DSP_BAND_ALPHA] == 300 && e.base[DSP_BAND_GAMMA] == 1500);
}

static void test_heart_sync(void)
{
    struct gen_engine e;
    gen_engine_init(&e);
    gen_engine_set_heart_rate(&e, 60);
    check("HR 60 BPM -> 1 s beat, 8th/16th steps",
          e.beat_samples == 44100 && e.step8_samples == 22050 && e.step16_samples == 11025);
    gen_engine_set_heart_rate(&e, 120);
    check("HR 120 BPM -> 0.5 s beat", e.beat_samples == 22050 && e.step8_samples == 11025 && e.step16_samples == 5512);
    gen_engine_set_mode(&e, GEN_MODE_MELODIC);
    check("HR-locked melodic renders", render_peak(&e, 40, NULL));
    gen_engine_set_heart_rate(&e, 0);
    check("HR off clears the beat clock", e.beat_samples == 0 && e.step8_samples == 0 && e.step16_samples == 0);
}

int main(void)
{
    test_scales();
    test_voice();
    test_engine_modes();
    test_calibration();
    test_heart_sync();
    printf("gen: %s\n", fails ? "FAILED" : "all passed");
    return fails;
}
