/* SPDX-License-Identifier: MPL-2.0 */
/* Host tests for MuseFM's fixed-point DSP: EEG band separation, EOG blink detection, accelerometer tilt/shake.
 * Build with core/dsp/tests/run.sh (uses libm only in the test's signal generators). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dsp.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("dsp: %-72s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}

static int feed_eeg_sine(float freq_hz, int band, float amp_raw)
{
    struct dsp_eeg e;
    int i, b, best = 0;
    int32_t peak[DSP_BAND_N] = {0};
    dsp_eeg_init(&e);
    for (i = 0; i < 640; i++) {                      /* 2.5 s at 256 Hz */
        double v = 2048.0 + sin(2.0 * 3.14159265358979 * freq_hz * i / (double)DSP_EEG_FS) * amp_raw;
        uint16_t raw = (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : (int)(v + 0.5));
        dsp_eeg_sample(&e, 0, raw);
        if (i >= 384) {                              /* last second: let the filters settle */
            for (b = 0; b < DSP_BAND_N; b++) {
                int32_t env = e.env[0][b];
                if (env > peak[b])
                    peak[b] = env;
            }
        }
    }
    for (b = 1; b < DSP_BAND_N; b++)
        if (peak[b] > peak[best])
            best = b;
    if (best != band)
        printf("    %.0f Hz: best band %d, expected %d, peaks %d %d %d %d %d\n", (double)freq_hz, best, band,
               peak[0], peak[1], peak[2], peak[3], peak[4]);
    return best == band;
}

static void test_eeg(void)
{
    check("EEG 2 Hz -> Delta", feed_eeg_sine(2.0f, DSP_BAND_DELTA, 500.0f));
    check("EEG 6 Hz -> Theta", feed_eeg_sine(6.0f, DSP_BAND_THETA, 500.0f));
    check("EEG 10 Hz -> Alpha", feed_eeg_sine(10.0f, DSP_BAND_ALPHA, 500.0f));
    check("EEG 20 Hz -> Beta", feed_eeg_sine(20.0f, DSP_BAND_BETA, 500.0f));
    check("EEG 38 Hz -> Gamma", feed_eeg_sine(38.0f, DSP_BAND_GAMMA, 500.0f));
}

static void test_eog(void)
{
    struct dsp_eog e;
    int i, k, before;
    dsp_eog_init(&e);
    for (i = 0; i < 600; i++) {
        int16_t x = (int16_t)(sin(2.0 * 3.14159265 * 10.0 * i / 256.0) * 30.0);
        if (dsp_eog_step(&e, x))
            fails += 1;                              /* background EEG must not trigger a blink */
    }
    check("EOG: background does not trigger", e.count == 0);
    for (k = 0; k < 3; k++) {
        for (i = 0; i < 20; i++) {
            int16_t x = (int16_t)((int)(sin(2.0 * 3.14159265 * 10.0 * i / 256.0) * 30.0) + 8000);
            dsp_eog_step(&e, x);
        }
        for (i = 0; i < 380; i++)
            dsp_eog_step(&e, 0);
    }
    if (e.count != 3 || e.strength <= 3000)
        printf("    EOG count=%u strength=%d\n", (unsigned)e.count, (int)e.strength);
    check("EOG: three separated pulses -> three blinks", e.count == 3 && e.strength > 3000);
    before = (int)e.count;
    for (i = 0; i < 20; i++)
        dsp_eog_step(&e, 8000);
    for (i = 0; i < 10; i++)
        dsp_eog_step(&e, 0);
    for (i = 0; i < 20; i++)
        dsp_eog_step(&e, 8000);
    check("EOG: second pulse inside holdoff -> one blink", (int)e.count == before + 1);
}

static void test_acc(void)
{
    struct dsp_acc a;
    int i, shakes;
    dsp_acc_init(&a);
    for (i = 0; i < 200; i++)
        dsp_acc_step(&a, 0, 0, 16384);
    check("ACC: gravity Z -> direction cosine Z", a.dz > 30000 && abs(a.dx) < 300 && abs(a.dy) < 300);
    check("ACC: static -> no shake", a.shake_count == 0 && a.motion < 50);
    for (i = 0; i < 200; i++)
        dsp_acc_step(&a, 16384, 0, 0);
    check("ACC: gravity X -> direction cosine X", a.dx > 30000 && abs(a.dz) < 300);
    for (i = 0; i < 100; i++)
        dsp_acc_step(&a, 0, 0, 16384);
    shakes = (int)a.shake_count;
    for (i = 0; i < 20; i++)
        dsp_acc_step(&a, (int16_t)((i & 1) ? -6000 : 6000), 0, 16384);
    check("ACC: shaking -> shake event", (int)a.shake_count > shakes && a.motion > 0);
}

static void test_hr(void)
{
    struct dsp_hr h;
    int i;
    double phase = 0.0, phase2 = 0.0;
    unsigned seed = 1;
    dsp_hr_init(&h);
    for (i = 0; i < 64 * 20; i++) {                  /* 20 s at 64 Hz */
        double pulse = sin(phase) + 0.35 * sin(2.0 * phase + 0.4) + 0.15 * sin(3.0 * phase + 1.0);
        int noise = (int)((seed = seed * 1103515245u + 12345u) >> 16) % 4000 - 2000;
        int v = 500000 + (int)(pulse * 20000.0) + noise;
        uint32_t raw = (uint32_t)(v < 0 ? 0 : v);
        dsp_hr_step(&h, raw);
        phase += 2.0 * 3.14159265358979 * 1.2 / 64.0;   /* 72 BPM */
    }
    check("HR: 72 BPM pulse -> ~72 BPM", h.bpm >= 68 && h.bpm <= 76);
    check("HR: confidence above threshold", h.conf >= 500);

    dsp_hr_init(&h);
    seed = 2;
    phase2 = 0.0;
    for (i = 0; i < 64 * 15; i++) {                  /* noise only */
        int noise = (int)((seed = seed * 1103515245u + 12345u) >> 16) % 8000 - 4000;
        uint32_t raw = (uint32_t)(500000 + noise);
        dsp_hr_step(&h, raw);
        phase2 += 0.3;
    }
    (void)phase2;
    check("HR: noise only -> no BPM", h.bpm == 0);
}

int main(void)
{
    test_eeg();
    test_eog();
    test_acc();
    test_hr();
    printf("dsp: %s\n", fails ? "FAILED" : "all passed");
    return fails;
}
