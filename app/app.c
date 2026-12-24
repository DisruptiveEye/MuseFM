/* SPDX-License-Identifier: MPL-2.0 */
/* MuseFM — Fase 1: spike BLE GATT Muse 2 <-> FM-1.
 *
 * BLE: the FM-1 is central (fm1.toml ble_central = true, ble_stack = "own"); app.h selects the
 * Muse client in bt/ble/ble_muse_gattc.c. The app scans, connects to the first Muse found,
 * drains the 20-byte notifications from plat_muse_pop and draws them live.
 * Audio: a continuous fixed-point FM tone (no float, no 64-bit division) proves the audio path
 * stays stable while the radio receives notifications. */
#include "muse_pkt.c"
#include "dsp.c"
#include "gen_all.c"
#include "sine_q15.h"
#include "splash_img.h"

/* MuseFM screen palette: white background, navy primary text, three secondary accents. */
#define MC_BG      RGB(255, 255, 255)
#define MC_INK     RGB(13, 27, 62)
#define MC_CYAN    RGB(0, 210, 255)
#define MC_VIOLET  RGB(138, 43, 226)
#define MC_MAGENTA RGB(224, 36, 194)
#undef C_BLACK
#define C_BLACK MC_BG
#undef C_WHITE
#define C_WHITE MC_INK
#undef C_LINE
#define C_LINE MC_INK
#undef C_DIM
#define C_DIM MC_VIOLET
#undef C_GRAY
#define C_GRAY MC_INK
#undef C_AMB
#define C_AMB MC_MAGENTA
#undef C_HI
#define C_HI MC_CYAN

static uint16_t splash_strip[240u * 16u];

void app_splash(void)
{
    uint32_t p = 0, y = 0, run = 0, idx = 0, i;
    while (y < SPLASH_IMG_H) {
        uint32_t rows = (SPLASH_IMG_H - y) < 16u ? (SPLASH_IMG_H - y) : 16u;
        uint32_t n = rows * SPLASH_IMG_W;
        for (i = 0; i < n; i++) {
            if (run == 0) {
                run = splash_rle[p];
                idx = splash_rle[p + 1u];
                p += 2u;
            }
            splash_strip[i] = splash_pal[idx];
            run--;
        }
        lcd_blit(0, y, SPLASH_IMG_W, rows, splash_strip);
        y += rows;
    }
}

/* ---------------------------------------------------------------- UI text --- */
static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)     /* signed, no padding */
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

/* --------------------------------------------------------------- audio --- */
static struct gen_engine eng;
static volatile uint32_t audio_peak;     /* largest |sample| of the last block, 24-bit */

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, mx = 0;
    gen_engine_render(&eng, lr, n, master_q12);
    for (i = 0; i < 2u * n; i++) {
        int32_t s = lr[i];
        uint32_t a = (uint32_t)(s < 0 ? -s : s);
        if (a > mx)
            mx = a;
    }
    audio_peak = mx;
}

void app_panic(void)
{
    gen_engine_set_muted(&eng, 1);
    audio_peak = 0;
}

/* ------------------------------------------------------------- Muse data --- */
#define HIST_N 32u
#define EEG_N 4u

static struct {
    uint32_t rx[MUSE_CH_N], dropped, total;
    uint16_t seq[MUSE_CH_N];
    uint16_t latest[EEG_N];
    uint16_t hist[EEG_N][HIST_N];
    uint32_t hist_n[EEG_N];
    int16_t ax, ay, az;
    uint8_t have[MUSE_CH_N];
    char name[21];
    uint8_t prev_dev, paused, fail;
    uint32_t fail_code, next_scan_at, connect_at;
} m;

/* Fase 2: fixed-point DSP extracted from the live Muse stream. */
static struct dsp_eeg eeg;
static struct dsp_eog eog;                     /* one detector on the AF7/AF8 average */
static struct dsp_acc acc;
static struct dsp_hr hr_ir, hr_red;
static uint32_t blink_count, shake_count;
static uint32_t last_blink_ms, blink_flash_until;
static uint8_t blink_seen, user_mute;
static int16_t last_blink_strength;
static uint16_t af7_buf[MUSE_EEG_SAMPLES_PER_PKT];
static uint8_t af7_valid;
/* smoothed copies for the display only (the DSP keeps its faster envelopes for music) */
static int32_t band_disp[DSP_BAND_N], motion_disp, alpha_disp[EEG_N], contact_disp[EEG_N];
static int16_t tiltx_disp, tilty_disp, tiltz_disp;

/* development log ring (APP_LOG): last 32 s, alternating band and channel-alpha lines */
#define ALOG_N 32u
static char alog[ALOG_N][40];
static uint32_t alog_w, alog_next_ms, alog_last_eeg;
static uint8_t alog_toggle;

static char *cat_u(char *p, const char *prefix, uint32_t v)
{
    char t[12];
    int n = 0;
    while (*prefix)
        *p++ = *prefix++;
    do
        t[n++] = (char)('0' + v % 10u);
    while ((v /= 10u) && n < 11);
    while (n)
        *p++ = t[--n];
    return p;
}

static uint32_t hr_bpm(void)
{
    if (hr_ir.bpm)
        return hr_ir.bpm;
    return hr_red.bpm;
}

/* Persisted settings (OBJ_SETTINGS): mode, scale, root and blink threshold survive power-off. */
#define SET_MAGIC 0x4D534631u                /* "MSF1" */
typedef struct {
    uint32_t magic;
    uint8_t mode, scale, root, reserved;
    int32_t blink_floor;
    int32_t base[DSP_BAND_N];
} settings_t;
static settings_t set;
static uint8_t set_dirty;
static uint32_t set_save_at;

static void settings_mark_dirty(uint32_t now)
{
    set_dirty = 1;
    set_save_at = now + 1500u;               /* debounce encoder movement before writing flash */
}

static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.mode = GEN_MODE_AMBIENT;
    set.scale = GEN_SCALE_PENT_MINOR;
    set.root = 48;
    set.reserved = 0;
    set.blink_floor = 1400;
    set.base[DSP_BAND_DELTA] = 200;
    set.base[DSP_BAND_THETA] = 300;
    set.base[DSP_BAND_ALPHA] = 320;
    set.base[DSP_BAND_BETA] = 960;
    set.base[DSP_BAND_GAMMA] = 1760;
}

static void settings_apply(void)
{
    gen_engine_set_mode(&eng, set.mode);
    gen_engine_set_scale(&eng, set.scale);
    gen_engine_set_root(&eng, set.root);
    gen_engine_set_baseline(&eng, set.base);
    dsp_eog_set_floor(&eog, set.blink_floor);
}

static void settings_load(void)
{
    int ok;
    uint32_t b;
    ok = plat_store_load(OBJ_SETTINGS, &set, sizeof set) == (int)sizeof set && set.magic == SET_MAGIC &&
         set.mode < GEN_MODE_N && set.scale < gen_scale_count() && set.root <= 96u &&
         set.blink_floor >= 400 && set.blink_floor <= 6000;
    if (ok)
        for (b = 0; b < DSP_BAND_N; b++)
            if (set.base[b] < 32 || set.base[b] > 32768)
                ok = 0;
    if (!ok)
        settings_defaults();
    settings_apply();
}

static int settings_save(void)
{
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) != 0)
        return -1;
    set_dirty = 0;
    return 0;
}

#ifdef PLAT_HOST
/* Host simulator: synthetic Muse-format notifications once the stand-in BLE device is connected,
 * so the UI and the parser run without hardware. */
static struct {
    uint32_t rx[MUSE_CH_N], next_ms, seq;
    uint32_t ppg_seq[3];
} hs;

static int plat_muse_pop(uint8_t *ch, uint8_t data[20], uint8_t *len)
{
    uint32_t now = plat_ms(), i;
    uint8_t c;
    if (plat_ble_device() != BLE_DEV_READY || now < hs.next_ms)
        return 0;
    hs.next_ms = now + 10u;
    c = (uint8_t)(1u + hs.seq % 8u);
    hs.seq++;
    for (i = 0; i < 20u; i++)
        data[i] = 0;
    data[0] = (uint8_t)(hs.seq >> 8);
    data[1] = (uint8_t)hs.seq;
    if (c <= MUSE_CH_TP10) {
        for (i = 0; i < 6u; i++) {
            uint32_t i0 = (hs.seq * 7u + i * 2u + (uint32_t)c * 37u) & 255u;
            uint32_t i1 = (i0 + 1u) & 255u;
            uint32_t s0 = (uint32_t)((sine_q15[i0] + 32768) >> 4);
            uint32_t s1 = (uint32_t)((sine_q15[i1] + 32768) >> 4);
            data[2u + i * 3u] = (uint8_t)(s0 >> 4);
            data[3u + i * 3u] = (uint8_t)(((s0 & 15u) << 4) | ((s1 >> 8) & 15u));
            data[4u + i * 3u] = (uint8_t)(s1 & 255u);
        }
    } else if (c == MUSE_CH_ACC) {
        int16_t x = (int16_t)(1000 + (int16_t)((hs.seq * 13u) & 255u) - 128);
        int16_t y = (int16_t)(-500 + (int16_t)((hs.seq * 29u) & 255u) - 128);
        int16_t z = (int16_t)(200 + (int16_t)((hs.seq * 53u) & 255u) - 128);
        for (i = 0; i < 3u; i++) {
            uint8_t *p = data + 2u + i * 6u;
            p[0] = (uint8_t)((uint16_t)x >> 8);
            p[1] = (uint8_t)x;
            p[2] = (uint8_t)((uint16_t)y >> 8);
            p[3] = (uint8_t)y;
            p[4] = (uint8_t)((uint16_t)z >> 8);
            p[5] = (uint8_t)z;
        }
    } else if (c >= MUSE_CH_PPG_AMBIENT && c <= MUSE_CH_PPG_RED) {
        uint32_t pi = (uint32_t)(c - MUSE_CH_PPG_AMBIENT);
        uint32_t ps = hs.ppg_seq[pi];
        int32_t amp = c == MUSE_CH_PPG_RED ? 12000 : 20000;
        for (i = 0; i < MUSE_PPG_SAMPLES_PER_PKT; i++) {
            uint32_t idx = ((ps * 48u) / 10u) & 255u;       /* 1.2 Hz at 64 Hz -> 72 BPM */
            int32_t s = 500000 + (sine_q15[idx] * amp) / 32767 + (sine_q15[(ps * 31u) & 255u] >> 4);
            uint8_t *p = data + 2u + i * 3u;
            p[0] = (uint8_t)((uint32_t)s >> 16);
            p[1] = (uint8_t)((uint32_t)s >> 8);
            p[2] = (uint8_t)s;
            ps++;
        }
        hs.ppg_seq[pi] = ps;
    }
    *ch = c;
    *len = MUSE_PKT_MAX;
    hs.rx[c]++;
    return 1;
}

static void plat_muse_stats(uint32_t rx[9], uint32_t *dropped)
{
    uint32_t i;
    if (rx)
        for (i = 0; i < MUSE_CH_N; i++)
            rx[i] = hs.rx[i];
    if (dropped)
        *dropped = 0;
}
#endif

static void muse_poll(void)
{
    uint8_t ch, len, data[MUSE_PKT_MAX];
    uint32_t n = 0, rx[MUSE_CH_N], dropped = 0;
    while (n < 64u && plat_muse_pop(&ch, data, &len)) {
        n++;
        if (ch >= MUSE_CH_N)
            continue;
        m.rx[ch]++;
        m.total++;
        m.have[ch] = 1;
        if (ch >= MUSE_CH_TP9 && ch <= MUSE_CH_TP10) {
            uint16_t seq, s[MUSE_EEG_SAMPLES_PER_PKT];
            if (muse_unpack_eeg(data, len, &seq, s) == (int)MUSE_EEG_SAMPLES_PER_PKT) {
                uint32_t ci = (uint32_t)(ch - MUSE_CH_TP9), k;
                m.seq[ch] = seq;
                m.latest[ci] = s[MUSE_EEG_SAMPLES_PER_PKT - 1u];
                for (k = 0; k < MUSE_EEG_SAMPLES_PER_PKT; k++) {
                    m.hist[ci][m.hist_n[ci] & (HIST_N - 1u)] = s[k];
                    m.hist_n[ci]++;
                    dsp_eeg_sample(&eeg, (uint8_t)ci, s[k]);
                }
                if (ch == MUSE_CH_AF7) {
                    for (k = 0; k < MUSE_EEG_SAMPLES_PER_PKT; k++)
                        af7_buf[k] = s[k];
                    af7_valid = 1;
                } else if (ch == MUSE_CH_AF8 && af7_valid) {
                    for (k = 0; k < MUSE_EEG_SAMPLES_PER_PKT; k++) {
                        int32_t q7 = ((int32_t)af7_buf[k] - 2048) << 4;
                        int32_t q8 = ((int32_t)s[k] - 2048) << 4;
                        int16_t b = dsp_eog_step(&eog, (int16_t)((q7 + q8) >> 1));
                        if (b > 0) {
                            uint32_t now = plat_ms();
                            if (!blink_seen || now - last_blink_ms >= 280u) {
                                blink_seen = 1;
                                last_blink_ms = now;
                                last_blink_strength = b;
                                blink_count++;
                                blink_flash_until = now + 260u;
                                gen_engine_blink(&eng, b);
                            }
                        }
                    }
                }
            }
        } else if (ch == MUSE_CH_ACC) {
            struct muse_acc_sample a[MUSE_ACC_SAMPLES_PER_PKT];
            uint16_t seq;
            if (muse_unpack_acc(data, len, &seq, a) == (int)MUSE_ACC_SAMPLES_PER_PKT) {
                uint32_t k;
                m.seq[ch] = seq;
                m.ax = a[MUSE_ACC_SAMPLES_PER_PKT - 1u].x;
                m.ay = a[MUSE_ACC_SAMPLES_PER_PKT - 1u].y;
                m.az = a[MUSE_ACC_SAMPLES_PER_PKT - 1u].z;
                for (k = 0; k < MUSE_ACC_SAMPLES_PER_PKT; k++) {
                    if (dsp_acc_step(&acc, a[k].x, a[k].y, a[k].z)) {
                        shake_count++;
                        gen_engine_shake(&eng);
                    }
                }
            }
        } else if (ch >= MUSE_CH_PPG_AMBIENT && ch <= MUSE_CH_PPG_RED) {
            uint32_t p[MUSE_PPG_SAMPLES_PER_PKT];
            uint16_t seq;
            if (muse_unpack_ppg(data, len, &seq, p) == (int)MUSE_PPG_SAMPLES_PER_PKT) {
                uint32_t k;
                m.seq[ch] = seq;
                if (ch == MUSE_CH_PPG_INFRARED) {
                    for (k = 0; k < MUSE_PPG_SAMPLES_PER_PKT; k++)
                        dsp_hr_step(&hr_ir, p[k]);
                } else if (ch == MUSE_CH_PPG_RED) {
                    for (k = 0; k < MUSE_PPG_SAMPLES_PER_PKT; k++)
                        dsp_hr_step(&hr_red, p[k]);
                }
            }
        } else if (len >= 2u) {
            m.seq[ch] = (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
        }
    }
    plat_muse_stats(rx, &dropped);
    m.dropped = dropped;
}

/* ------------------------------------------------------------ UI state --- */
static struct {
    uint32_t btn;
    uint32_t msg_until, last_draw, splash_until;
    char msg[2][24];
    uint8_t redraw, page, calib_seen, boot_splash_done;
} ui;

/* ----------------------------------------------------------- BLE control --- */
static const char *state_word(int dev)
{
    switch (dev) {
    case BLE_DEV_OFF: return "OFF";
    case BLE_DEV_SCANNING: return "SCAN";
    case BLE_DEV_CONNECTING: return "CONN";
    case BLE_DEV_SEARCHING: return "SETUP";
    case BLE_DEV_READY: return "READY";
    default: return "?";
    }
}

static const char *fail_word(uint8_t why)
{
    switch (why) {
    case PLAT_BLE_CF_LOST: return "LOST";
    case PLAT_BLE_CF_NO_MIDI: return "NO MUSE";
    case PLAT_BLE_CF_PAIRING: return "PAIR FAIL";
    case PLAT_BLE_CF_AUTH: return "AUTH FAIL";
    case PLAT_BLE_CF_GATT: return "GATT FAIL";
    case PLAT_BLE_CF_NEED_MITM: return "NEEDS PASSKEY";
    case PLAT_BLE_CF_KEY: return "KEY FAIL";
    case PLAT_BLE_CF_NEED_PAIR: return "NEEDS PAIR";
    default: return "FAILED";
    }
}

static void ble_step(void)
{
    uint32_t now = plat_ms();
    int dev = plat_ble_device();
    if (dev != (int)m.prev_dev) {
        if ((m.prev_dev == BLE_DEV_READY || m.prev_dev == BLE_DEV_CONNECTING ||
             m.prev_dev == BLE_DEV_SEARCHING) && dev == BLE_DEV_OFF) {
#ifndef PLAT_HOST
            uint32_t code = 0;
            int why = plat_muse_fail(&code);
            m.fail = (uint8_t)(why > 0 ? why : PLAT_BLE_CF_LOST);
            m.fail_code = code;
#else
            m.fail = PLAT_BLE_CF_LOST;
            m.fail_code = 0;
#endif
            m.connect_at = 0;
            m.next_scan_at = now + 1500u;
        }
        if (dev == BLE_DEV_READY) {
            m.fail = 0;
            m.connect_at = 0;
            app_say("MUSE", "READY");
            gen_engine_calib_start(&eng);
            ui.calib_seen = 0;
        } else if (dev == BLE_DEV_CONNECTING) {
            m.connect_at = now;
        }
        m.prev_dev = (uint8_t)dev;
        ui.redraw = 1;
    }
    if (m.paused)
        return;
    if (dev == BLE_DEV_OFF) {
        if (now >= m.next_scan_at) {
            plat_ble_scan(1);
            m.next_scan_at = now + 500u;
        }
        return;
    }
    if (dev == BLE_DEV_SCANNING) {
        char name[21];
        int rssi = 0;
        if (plat_ble_found(0, name, &rssi)) {
            uint32_t i;
            for (i = 0; i < 20u && name[i]; i++)
                m.name[i] = name[i];
            m.name[i] = 0;
            if (plat_ble_connect(0) == 0) {
                m.connect_at = now;
                app_say("MUSE", m.name);
            } else {
                m.next_scan_at = now + 500u;
            }
        }
    } else if (dev == BLE_DEV_CONNECTING || dev == BLE_DEV_SEARCHING) {
        if (m.connect_at && now - m.connect_at > 20000u) {
            plat_ble_disconnect();
            m.connect_at = 0;
            m.next_scan_at = now + 800u;
            m.fail = 0;
            app_say("BLE", "TIMEOUT");
        }
    }
}

/* ------------------------------------------------------------ UI state --- */
void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void input(void)
{
    uint32_t btn = plat_buttons();
    uint32_t pressed = btn & ~ui.btn;
    int32_t e;
    if (pressed & (1u << B_PLAY)) {
        ui.page = (uint8_t)((ui.page + 1u) % 3u);
        ui.redraw = 1;
    }
    if (pressed & (1u << B_SAVE)) {
        if (!settings_save())
            app_say("SETTINGS", "SAVED");
        else
            app_say("SAVE", "FAILED");
        ui.redraw = 1;
    }
    if (pressed & (1u << B_SEL)) {
        user_mute = (uint8_t)!user_mute;
        gen_engine_set_muted(&eng, user_mute);
        app_say("SOUND", user_mute ? "MUTE" : "ON");
        ui.redraw = 1;
    }
    if (pressed & (1u << B_EDIT)) {
        gen_engine_calib_start(&eng);
        ui.calib_seen = 0;
        app_say("CAL", "5S");
        ui.redraw = 1;
    }
    e = plat_enc(EN_ALGO);
    if (e) {
        int32_t m = eng.mode;
        while (e > 0) { m = (m + 1) % GEN_MODE_N; e--; }
        while (e < 0) { m = (m + GEN_MODE_N - 1) % GEN_MODE_N; e++; }
        gen_engine_set_mode(&eng, (uint8_t)m);
        set.mode = (uint8_t)m;
        settings_mark_dirty(plat_ms());
        app_say("MODE", gen_engine_mode_name((uint8_t)m));
        ui.redraw = 1;
    }
    e = plat_enc(EN_PRESET);
    if (e) {
        int32_t sc = eng.scale, n = gen_scale_count();
        while (e > 0) { sc = (sc + 1) % n; e--; }
        while (e < 0) { sc = (sc + n - 1) % n; e++; }
        gen_engine_set_scale(&eng, (uint8_t)sc);
        set.scale = (uint8_t)sc;
        settings_mark_dirty(plat_ms());
        app_say("SCALE", gen_scale_name((uint8_t)sc));
        ui.redraw = 1;
    }
    e = plat_enc(EN_SELECT);
    if (e) {
        int32_t f = eog.floor + e * 200;
        char t[16], t2[8];
        dsp_eog_set_floor(&eog, f);
        set.blink_floor = eog.floor;
        settings_mark_dirty(plat_ms());
        t[0] = 0;
        text_cat(t, "THR ");
        int_text(eog.floor >> 5, t2);
        text_cat(t, t2);
        text_cat(t, "uV");
        app_say("BLINK", t);
        ui.redraw = 1;
    }
    if (pressed & (1u << B_REC)) {
        m.paused = (uint8_t)!m.paused;
        if (m.paused) {
            plat_ble_scan(0);
            plat_ble_disconnect();
            app_say("BLE", "PAUSED");
        } else {
            m.next_scan_at = 0;
            m.fail = 0;
            app_say("BLE", "SCANNING");
        }
        ui.redraw = 1;
    }
    if (btn != ui.btn)
        ui.redraw = 1;
    ui.btn = btn;
}

void app_input_only(void) { input(); }

/* --------------------------------------------------------------- drawing --- */
static const char *const EEG_NAME[EEG_N] = {"TP9", "AF7", "AF8", "TP10"};
static const char *const BAND_NAME[DSP_BAND_N] = {"DELTA", "THETA", "ALPHA", "BETA", "GAMMA"};

static void draw_spark(uint32_t ci, int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    uint32_t n = m.hist_n[ci] < HIST_N ? m.hist_n[ci] : HIST_N;
    int32_t base = y0 + h - 1, step = (int32_t)(w / (int32_t)(HIST_N - 1u));
    int32_t i, px = 0, py = 0;
    cv_rect(x0, base, w, 1, MC_VIOLET);
    if (!n)
        return;
    for (i = 0; i < (int32_t)n; i++) {
        uint32_t idx = (m.hist_n[ci] - n + (uint32_t)i) & (HIST_N - 1u);
        int32_t v = (int32_t)m.hist[ci][idx];
        int32_t x = x0 + i * step;
        int32_t y = base - (int32_t)(((uint32_t)v * (uint32_t)h) >> 12);
        if (i)
            cv_line(px, py, x, y, C_HI);
        px = x;
        py = y;
    }
}

static void draw_header(uint32_t now)
{
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(10, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        int dev = plat_ble_device();
        int32_t x = cv_text(10, 6, &FONT_B, APP_NAME, C_WHITE);
        uint16_t c = dev == BLE_DEV_READY ? C_HI : dev == BLE_DEV_OFF ? C_DIM : C_AMB;
        x = cv_text(x + 8, 10, &FONT_XS, state_word(dev), c);
        (void)x;
        cv_text(236 - text_w(&FONT_XS, MUSE_PRESET_NAME), 10, &FONT_XS, MUSE_PRESET_NAME, C_DIM);
    }
    cv_blit(0, 0);
}

static void draw_dsp_main(void)
{
    char t[40], t2[16];
    uint32_t b;
    cv_begin(240, 144, C_BLACK);
    t[0] = 0;
    text_cat(t, gen_engine_mode_name(eng.mode));
    text_cat(t, " ");
    text_cat(t, gen_scale_short(eng.scale));
    cv_text(4, 1, &FONT_XS, t, C_HI);
    t[0] = 0;
    text_cat(t, "BLINK ");
    int_text((int32_t)blink_count, t2);
    text_cat(t, t2);
    cv_text(236 - text_w(&FONT_XS, t), 1, &FONT_XS, t,
            plat_ms() < blink_flash_until ? MC_MAGENTA : MC_VIOLET);
    cv_rect(4, 17, 232, 1, C_LINE);
    for (b = 0; b < DSP_BAND_N; b++) {
        int32_t y = 20 + (int32_t)b * 20;
        int32_t env = band_disp[b], w;
        cv_text(4, y + 2, &FONT_XS, BAND_NAME[b], C_GRAY);
        if (b == DSP_BAND_ALPHA) {
            char v[32], *vp = v;
            uint32_t k;
            /* per-channel alpha: TP9/AF7/AF8/TP10, so a noisy channel cannot hide another's response */
            vp = cat_u(vp, "", (uint32_t)(alpha_disp[0] >> 5));
            for (k = 1; k < EEG_N; k++)
                vp = cat_u(vp, "/", (uint32_t)(alpha_disp[k] >> 5));
            *vp = 0;
            cv_text(42, y + 3, &FONT_T, v, MC_VIOLET);
        } else {
            int_text(env >> 5, t);                 /* ~uV: Q15 envelope / 32 */
            cv_text(46, y + 2, &FONT_XS, t, C_HI);
        }
        cv_rect(104, y + 4, 128, 10, MC_BG);
        w = (int32_t)(((uint32_t)env * (128u * 8u)) >> 15);   /* 8x scale, saturates at the bar width */
        if (w > 128)
            w = 128;
        if (w > 0)
            cv_rect(104, y + 4, w, 10, C_HI);
    }
    cv_rect(4, 121, 232, 1, C_LINE);
    t[0] = 0;
    text_cat(t, "TILT ");
    int_text((int32_t)tiltx_disp, t2);
    text_cat(t, t2);
    text_cat(t, " ");
    int_text((int32_t)tilty_disp, t2);
    text_cat(t, t2);
    text_cat(t, " ");
    int_text((int32_t)tiltz_disp, t2);
    text_cat(t, t2);
    cv_text(4, 124, &FONT_XS, t, MC_VIOLET);
    cv_blit(0, 36);
}

static void draw_dsp_footer(void)
{
    char t[48], t2[16];
    uint32_t bpm = hr_bpm();
    cv_begin(240, 60, C_BLACK);
    cv_text(6, 4, &FONT_XS, "PLAY: NEXT PAGE", C_WHITE);
    t[0] = 0;
    text_cat(t, "EOG ");
    int_text((int32_t)eog.mag, t2);
    text_cat(t, t2);
    text_cat(t, "/");
    int_text((int32_t)eog.thr, t2);
    text_cat(t, t2);
    cv_text(234 - text_w(&FONT_XS, t), 4, &FONT_XS, t, MC_VIOLET);
    t[0] = 0;
    text_cat(t, "MOTION ");
    int_text(motion_disp, t2);
    text_cat(t, t2);
    text_cat(t, "  SHAKE ");
    int_text((int32_t)shake_count, t2);
    text_cat(t, t2);
    cv_text(6, 22, &FONT_XS, t, C_GRAY);
    t[0] = 0;
    text_cat(t, "BLINK ");
    int_text((int32_t)blink_count, t2);
    text_cat(t, t2);
    text_cat(t, "  STR ");
    int_text((int32_t)last_blink_strength, t2);
    text_cat(t, t2);
    text_cat(t, "  BPM ");
    if (bpm)
        int_text((int32_t)bpm, t2);
    else {
        t2[0] = '-';
        t2[1] = '-';
        t2[2] = 0;
    }
    text_cat(t, t2);
    if (bpm && eng.mode != GEN_MODE_AMBIENT)
        text_cat(t, " SYNC");
    cv_text(6, 40, &FONT_XS, t, C_HI);
    cv_blit(0, 180);
}

static void draw_setup_main(void)
{
    char t[40], t2[16];
    uint32_t i;
    cv_begin(240, 144, C_BLACK);
    cv_text(4, 1, &FONT_XS, "SETUP  CONTACT", C_HI);
    t[0] = 0;
    text_cat(t, "CAL ");
    if (gen_engine_calib_state(&eng) == 1u)
        text_cat(t, "5S");
    else if (gen_engine_calib_state(&eng) == 2u)
        text_cat(t, "OK");
    else
        text_cat(t, "--");
    cv_text(236 - text_w(&FONT_XS, t), 1, &FONT_XS, t, C_GRAY);
    cv_rect(4, 17, 232, 1, C_LINE);
    for (i = 0; i < EEG_N; i++) {
        int32_t y = 21 + (int32_t)i * 22;
        int32_t lvl = contact_disp[i], w;
        cv_text(4, y + 2, &FONT_XS, EEG_NAME[i], C_GRAY);
        cv_rect(46, y + 4, 144, 10, MC_BG);
        w = (lvl * 9) >> 4;                 /* ~144 px at lvl 256 (approx uV sum) */
        if (w > 144)
            w = 144;
        if (w > 0)
            cv_rect(46, y + 4, w, 10, lvl >= 20 ? C_HI : C_AMB);
        int_text(lvl, t);
        cv_text(198, y + 3, &FONT_T, t, lvl >= 20 ? C_WHITE : C_AMB);
    }
    cv_rect(4, 108, 232, 1, C_LINE);
    t[0] = 0;
    text_cat(t, "BLINK THR ");
    int_text(eog.floor >> 5, t2);
    text_cat(t, t2);
    text_cat(t, "uV");
    cv_text(4, 111, &FONT_XS, t, C_HI);
    cv_text(236 - text_w(&FONT_XS, "EN-SELECT"), 111, &FONT_XS, "EN-SELECT", C_DIM);
    t[0] = 0;
    text_cat(t, "SEL: ");
    text_cat(t, user_mute ? "MUTE ON" : "MUTE OFF");
    cv_text(4, 127, &FONT_XS, t, user_mute ? C_AMB : C_GRAY);
    cv_text(236 - text_w(&FONT_XS, "EDIT: CAL"), 127, &FONT_XS, "EDIT: CAL", C_GRAY);
    cv_blit(0, 36);
}

static void draw_setup_footer(void)
{
    char t[48], t2[16];
    uint32_t bpm = hr_bpm();
    cv_begin(240, 60, C_BLACK);
    cv_text(6, 4, &FONT_XS, "PLAY: NEXT PAGE", C_WHITE);
    cv_text(234 - text_w(&FONT_XS, "SAVE: STORE"), 4, &FONT_XS, "SAVE: STORE", C_GRAY);
    t[0] = 0;
    text_cat(t, "ALGO: ");
    text_cat(t, gen_engine_mode_name(eng.mode));
    cv_text(6, 22, &FONT_XS, t, C_HI);
    t[0] = 0;
    text_cat(t, "SCALE: ");
    text_cat(t, gen_scale_short(eng.scale));
    cv_text(234 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_HI);
    t[0] = 0;
    text_cat(t, "BPM ");
    if (bpm)
        int_text((int32_t)bpm, t2);
    else {
        t2[0] = '-';
        t2[1] = '-';
        t2[2] = 0;
    }
    text_cat(t, t2);
    if (bpm && eng.mode != GEN_MODE_AMBIENT)
        text_cat(t, " SYNC");
    cv_text(6, 40, &FONT_XS, t, C_HI);
    cv_text(200, 40, &FONT_XS, user_mute ? "MUTED" : "SOUND", user_mute ? C_AMB : C_GRAY);
    cv_blit(0, 180);
}

/* ---------------------------------------------------------------- home ---- */
static const uint16_t HEART_MASK[14] = {
    0x0000, 0x3E7C, 0x7FFE, 0x7FFE, 0x7FFE, 0x7FFE, 0x7FFE,
    0x3FFC, 0x07E0, 0x07E0, 0x03C0, 0x03C0, 0x0180, 0x0000
};

static void home_fill_circle(int32_t cx, int32_t cy, int32_t r, uint16_t col)
{
    int32_t dy;
    for (dy = -r; dy <= r; dy++) {
        int32_t dx = (int32_t)dsp_isqrt((uint32_t)(r * r - dy * dy));
        cv_rect(cx - dx, cy + dy, 2 * dx + 1, 1, col);
    }
}

static void home_eye_open(int32_t cx, int32_t cy, uint16_t col)
{
    int32_t t, px = 0, py = 0;
    for (t = -8; t <= 8; t++) {
        int32_t x = cx + ((t * 9) >> 1);
        int32_t y = cy - 10 + ((t * t * 10) >> 6);
        if (t > -8)
            cv_line(px, py, x, y, col);
        px = x;
        py = y;
    }
    for (t = -8; t <= 8; t++) {
        int32_t x = cx + ((t * 9) >> 1);
        int32_t y = cy + 10 - ((t * t * 10) >> 6);
        if (t > -8)
            cv_line(px, py, x, y, col);
        px = x;
        py = y;
    }
    home_fill_circle(cx, cy, 6, MC_CYAN);
    home_fill_circle(cx, cy, 2, MC_INK);
}

static void home_eye_closed(int32_t cx, int32_t cy, uint16_t col)
{
    int32_t t, px = 0, py = 0;
    for (t = -8; t <= 8; t++) {
        int32_t x = cx + ((t * 9) >> 1);
        int32_t y = cy + 12 - ((t * t * 12) >> 6);
        if (t > -8)
            cv_line(px, py, x, y, col);
        px = x;
        py = y;
    }
    for (t = -6; t <= 6; t += 3) {
        int32_t x = cx + ((t * 9) >> 1);
        int32_t y = cy + 12 - ((t * t * 12) >> 6);
        cv_line(x, y, x + (t > 0 ? 2 : t < 0 ? -2 : 0), y + 7, col);
    }
}

static void home_heart(int32_t x, int32_t y, int32_t scale, uint16_t col)
{
    uint32_t row;
    for (row = 0; row < 14u; row++) {
        uint16_t bits = HEART_MASK[row];
        int32_t c = 0;
        while (c < 16) {
            if (bits & (1u << (15 - c))) {
                int32_t run = 0;
                while (c + run < 16 && (bits & (1u << (15 - (c + run)))))
                    run++;
                cv_rect(x + c * scale, y + (int32_t)row * scale, run * scale, scale, col);
                c += run;
            } else {
                c++;
            }
        }
    }
}

static void draw_home_header(void)
{
    uint16_t mc = eng.mode == GEN_MODE_AMBIENT ? MC_CYAN : eng.mode == GEN_MODE_MELODIC ? MC_VIOLET : MC_MAGENTA;
    int32_t x;
    cv_begin(240, 32, MC_BG);
    x = cv_text(6, 8, &FONT_S, "Mode: ", MC_INK);
    cv_text(x + 2, 8, &FONT_S, gen_engine_mode_name(eng.mode), mc);
    cv_text(236 - text_w(&FONT_B, "MuseFM"), 8, &FONT_B, "MuseFM", MC_INK);
    cv_rect(0, 31, 240, 1, MC_INK);
    cv_blit(0, 0);
}

static const uint16_t HOME_WAVE_COLOR[DSP_BAND_N] = {MC_VIOLET, MC_CYAN, MC_MAGENTA, MC_CYAN, MC_VIOLET};

static void draw_home_eeg(void)
{
    int32_t b;
    cv_text(4, 1, &FONT_T, "EEG", MC_INK);
    for (b = 0; b < DSP_BAND_N; b++) {
        int32_t y = 15 + b * 18, mid = y + 6;
        int32_t env = (int32_t)band_disp[b];
        int32_t gain = 196608 / (env + 1);        /* fit the wave to ~6 px using the current envelope */
        int32_t px = 0, py = 0, k;
        if (gain < 32)
            gain = 32;
        if (gain > 4000)
            gain = 4000;
        cv_text(4, y + 1, &FONT_T, BAND_NAME[b], MC_INK);
        for (k = 0; k < 64; k++) {
            uint32_t wi = ((uint32_t)eeg.wave_pos + (uint32_t)k * 2u) & (DSP_EEG_WAVE_N - 1u);
            int32_t s = eeg.wave[b][wi];
            int32_t v = (s * gain) >> 15;
            int32_t x = 48 + k;
            int32_t yy;
            if (v > 6)
                v = 6;
            if (v < -6)
                v = -6;
            yy = mid - v;
            if (k)
                cv_line(px, py, x, yy, HOME_WAVE_COLOR[b]);
            px = x;
            py = yy;
        }
    }
}

static void draw_home_acc(void)
{
    static const char *const AX[3] = {"X", "Y", "Z"};
    static const uint16_t AXCOL[3] = {MC_CYAN, MC_VIOLET, MC_MAGENTA};
    int32_t vals[3] = {tiltx_disp, tilty_disp, tiltz_disp};
    int32_t i;
    cv_text(124, 1, &FONT_T, "ACC", MC_INK);
    for (i = 0; i < 3; i++) {
        int32_t y = 22 + i * 26;
        int32_t av = vals[i] < 0 ? -vals[i] : vals[i];
        int32_t half = 6 + ((av * 18) >> 15);
        int32_t dir = vals[i] >= 0 ? 1 : -1;
        int32_t tip;
        char t[16];
        if (half > 24)
            half = 24;
        tip = 204 + dir * half;
        cv_text(124, y + 1, &FONT_T, AX[i], MC_INK);
        int_text(vals[i], t);
        cv_text(140, y + 1, &FONT_T, t, MC_INK);
        cv_rect(178, y + 6, 54, 1, MC_VIOLET);
        cv_line(204, y + 6, tip, y + 6, AXCOL[i]);
        cv_line(tip, y + 6, tip - dir * 5, y + 2, AXCOL[i]);
        cv_line(tip, y + 6, tip - dir * 5, y + 10, AXCOL[i]);
    }
}

static void draw_home_top(void)
{
    cv_begin(240, 104, MC_BG);
    cv_rect(119, 0, 1, 104, MC_INK);
    cv_rect(0, 103, 240, 1, MC_INK);
    draw_home_eeg();
    draw_home_acc();
    cv_blit(0, 32);
}

static void draw_home_bottom(void)
{
    char t[16];
    uint32_t bpm = hr_bpm();
    cv_begin(240, 104, MC_BG);
    cv_rect(119, 0, 1, 104, MC_INK);
    cv_text(6, 4, &FONT_T, "BLINK", MC_INK);
    if (plat_ms() < blink_flash_until)
        home_eye_closed(60, 58, MC_MAGENTA);
    else
        home_eye_open(60, 58, MC_INK);
    home_heart(132, 34, 2, MC_MAGENTA);
    if (bpm)
        int_text((int32_t)bpm, t);
    else {
        t[0] = '-';
        t[1] = '-';
        t[2] = 0;
    }
    cv_text(172, 34, &FONT_L, t, MC_CYAN);
    cv_text(176, 72, &FONT_XS, "BPM", MC_INK);
    cv_blit(0, 136);
}

static void draw_all(uint32_t now)
{
    if (ui.page == 0u) {
        draw_home_header();
        draw_home_top();
        draw_home_bottom();
        return;
    }
    draw_header(now);
    if (ui.page == 1u) {
        draw_dsp_main();
        draw_dsp_footer();
    } else {
        draw_setup_main();
        draw_setup_footer();
    }
}

/* ------------------------------------------------------------- platform --- */
void app_init(void)
{
    uint32_t b;
    audio_peak = 0;
    m.next_scan_at = 0;
    dsp_eeg_init(&eeg);
    dsp_eog_init(&eog);
    dsp_acc_init(&acc);
    dsp_hr_init(&hr_ir);
    dsp_hr_init(&hr_red);
    gen_engine_init(&eng);
    user_mute = 0;
    gen_engine_set_muted(&eng, 0);
    settings_load();
    blink_count = shake_count = 0;
    blink_seen = 0;
    af7_valid = 0;
    last_blink_ms = 0;
    last_blink_strength = 0;
    for (b = 0; b < DSP_BAND_N; b++)
        band_disp[b] = 0;
    for (b = 0; b < EEG_N; b++) {
        alpha_disp[b] = 0;
        contact_disp[b] = 0;
    }
    motion_disp = 0;
    tiltx_disp = tilty_disp = tiltz_disp = 0;
    alog_w = 0;
    alog_next_ms = 0;
    alog_last_eeg = 0;
    alog_toggle = 0;
    set_dirty = 0;
    set_save_at = 0;
    ui.calib_seen = 0;
}

void app_ui_init(void)
{
    if (!ui.boot_splash_done) {
        ui.boot_splash_done = 1;
        ui.splash_until = plat_ms() + APP_SPLASH_MS;     /* keep images/screen.png up 2.2 s more */
    } else {
        ui.splash_until = 0;
        lcd_fill(0, 0, 240, 240, C_BLACK);
    }
    ui.redraw = 1;
}

void app_frame(void)
{
    uint32_t now = plat_ms();
    uint32_t b;
    int32_t bands[DSP_BAND_N];
    muse_poll();
    ble_step();
    input();
    ann_tick(now);
    for (b = 0; b < DSP_BAND_N; b++) {
        bands[b] = dsp_eeg_band_env_max(&eeg, (uint8_t)b);
        band_disp[b] += (bands[b] - band_disp[b]) >> 5;        /* ~0.5 s display smoothing at 60 Hz */
    }
    gen_engine_set_bands(&eng, bands);
    gen_engine_set_tilt(&eng, acc.dx, acc.dy, acc.dz);
    gen_engine_set_heart_rate(&eng, hr_bpm());
    gen_engine_calib_tick(&eng, bands, now);
    if (gen_engine_calib_state(&eng) == 2u && !ui.calib_seen) {
        uint32_t k;
        ui.calib_seen = 1;
        for (k = 0; k < DSP_BAND_N; k++)
            set.base[k] = eng.base[k];
        settings_mark_dirty(now);
        app_say("CAL", "DONE");
    }
    if (set_dirty && now >= set_save_at) {
        if (settings_save())
            set_save_at = now + 5000u;        /* store busy: retry later, keep set_dirty */
    }
    for (b = 0; b < EEG_N; b++)
        alpha_disp[b] += ((int32_t)eeg.env[b][DSP_BAND_ALPHA] - alpha_disp[b]) >> 5;
    for (b = 0; b < EEG_N; b++) {
        uint32_t k;
        int32_t sum = 0;
        for (k = 0; k < DSP_BAND_N; k++)
            sum += eeg.env[b][k];
        sum >>= 5;                                   /* approximate uV sum: contact/activity proxy */
        contact_disp[b] += (sum - contact_disp[b]) >> 4;
    }
    motion_disp += (acc.motion - motion_disp) >> 4;
    tiltx_disp = (int16_t)(tiltx_disp + (((int32_t)acc.dx - tiltx_disp) >> 5));
    tilty_disp = (int16_t)(tilty_disp + (((int32_t)acc.dy - tilty_disp) >> 5));
    tiltz_disp = (int16_t)(tiltz_disp + (((int32_t)acc.dz - tiltz_disp) >> 5));
    if (plat_ble_device() == BLE_DEV_READY && now >= alog_next_ms) {
        char *p = alog[alog_w % ALOG_N];
        char *q = p;
        uint32_t eeg_now = m.rx[MUSE_CH_TP9];
        uint32_t eeg_rate = eeg_now - alog_last_eeg;
        alog_last_eeg = eeg_now;
        alog_next_ms = now + 1000u;
        if (!alog_toggle) {
            /* "B d/t/a/be/ga r<eeg packets per second>" in approximate uV from smoothed band envelopes */
            q = cat_u(q, "B ", (uint32_t)(band_disp[DSP_BAND_DELTA] >> 5));
            for (b = 1; b < DSP_BAND_N; b++) {
                q = cat_u(q, "/", (uint32_t)(band_disp[b] >> 5));
            }
            q = cat_u(q, " r", eeg_rate);
        } else {
            /* "A tp9/af7/af8/tp10 E env/thr" */
            q = cat_u(q, "A ", (uint32_t)(alpha_disp[0] >> 5));
            for (b = 1; b < EEG_N; b++)
                q = cat_u(q, "/", (uint32_t)(alpha_disp[b] >> 5));
            {
                q = cat_u(q, " E ", (uint32_t)(eog.mag >> 5));
                q = cat_u(q, "/", (uint32_t)(eog.thr >> 5));
            }
        }
        *q = 0;
        alog_w++;
        alog_toggle = (uint8_t)!alog_toggle;
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (ui.splash_until) {
        if (now < ui.splash_until)
            return;
        ui.splash_until = 0;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = 1;
    }
    if (ui.redraw || now - ui.last_draw >= 50u) {
        ui.redraw = 0;
        ui.last_draw = now;
        draw_all(now);
    }
}

void app_log(void (*line)(const char *t))
{
    uint32_t start = alog_w > ALOG_N ? alog_w - ALOG_N : 0;
    uint32_t i;
    for (i = start; i < alog_w; i++)
        line(alog[i % ALOG_N]);
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{    if (!strcmp(what, "pkts"))
        *got = (int)m.total;
    else if (!strcmp(what, "dropped"))
        *got = (int)m.dropped;
    else if (!strcmp(what, "ch1"))
        *got = (int)m.rx[MUSE_CH_TP9];
    else if (!strcmp(what, "acc"))
        *got = (int)m.rx[MUSE_CH_ACC];
    else if (!strcmp(what, "paused"))
        *got = (int)m.paused;
    else if (!strcmp(what, "peak"))
        *got = (int)(audio_peak >> 8);
    else if (!strcmp(what, "blinks"))
        *got = (int)blink_count;
    else if (!strcmp(what, "shakes"))
        *got = (int)shake_count;
    else if (!strcmp(what, "alpha"))
        *got = (int)dsp_eeg_band_env(&eeg, DSP_BAND_ALPHA);
    else if (!strcmp(what, "motion"))
        *got = (int)acc.motion;
    else if (!strcmp(what, "bpm"))
        *got = (int)hr_bpm();
    else if (!strcmp(what, "ppg"))
        *got = (int)(m.rx[MUSE_CH_PPG_AMBIENT] + m.rx[MUSE_CH_PPG_INFRARED] + m.rx[MUSE_CH_PPG_RED]);
    else if (!strcmp(what, "page"))
        *got = (int)ui.page;
    else if (!strcmp(what, "mute"))
        *got = (int)user_mute;
    else if (!strcmp(what, "eogfloor"))
        *got = (int)eog.floor;
    else
        return 0;
    return 1;
}
#endif
