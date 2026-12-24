/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>

enum muse_ch_id {
    MUSE_CH_CTRL = 0,
    MUSE_CH_TP9,
    MUSE_CH_AF7,
    MUSE_CH_AF8,
    MUSE_CH_TP10,
    MUSE_CH_ACC,
    MUSE_CH_PPG_AMBIENT,
    MUSE_CH_PPG_INFRARED,
    MUSE_CH_PPG_RED,
    MUSE_CH_N
};

#define MUSE_PKT_MAX 20u
#define MUSE_EEG_SAMPLES_PER_PKT 12u
#define MUSE_ACC_SAMPLES_PER_PKT 3u
#define MUSE_PPG_SAMPLES_PER_PKT 6u

struct muse_pkt {
    uint8_t ch;
    uint8_t len;
    uint8_t data[MUSE_PKT_MAX];
};

struct muse_acc_sample {
    int16_t x;
    int16_t y;
    int16_t z;
};

/* Unpack 12-bit unsigned EEG samples (0..4095) from a 20-byte Muse notification.
 * Returns number of decoded samples (12 on valid packet, 0 otherwise) and optional seq. */
int muse_unpack_eeg(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    uint16_t samples[MUSE_EEG_SAMPLES_PER_PKT]);

/* Unpack 3x 16-bit big-endian XYZ accelerometer triplets from a 20-byte Muse notification.
 * Returns number of triplets decoded (3 on valid packet, 0 otherwise) and optional seq. */
int muse_unpack_acc(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    struct muse_acc_sample out[MUSE_ACC_SAMPLES_PER_PKT]);

/* Unpack 6x unsigned 24-bit big-endian PPG samples from a 20-byte Muse notification.
 * Returns number of samples decoded (6 on valid packet, 0 otherwise) and optional seq. */
int muse_unpack_ppg(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    uint32_t samples[MUSE_PPG_SAMPLES_PER_PKT]);
