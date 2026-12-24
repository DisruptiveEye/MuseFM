/* SPDX-License-Identifier: MPL-2.0 */
#include "muse_pkt.h"

int muse_unpack_eeg(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    uint16_t samples[MUSE_EEG_SAMPLES_PER_PKT])
{
    uint32_t g;
    if (!data || len < MUSE_PKT_MAX)
        return 0;
    if (seq_out)
        *seq_out = (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
    for (g = 0; g < 6u; g++) {
        uint8_t b0 = data[2u + g * 3u];
        uint8_t b1 = data[3u + g * 3u];
        uint8_t b2 = data[4u + g * 3u];
        samples[g * 2u] = (uint16_t)(((uint16_t)b0 << 4) | (b1 >> 4));
        samples[g * 2u + 1u] = (uint16_t)(((uint16_t)(b1 & 0x0Fu) << 8) | b2);
    }
    return MUSE_EEG_SAMPLES_PER_PKT;
}

static int16_t rd_be16(const uint8_t *p)
{
    return (int16_t)(((uint16_t)p[0] << 8) | p[1]);
}

int muse_unpack_acc(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    struct muse_acc_sample out[MUSE_ACC_SAMPLES_PER_PKT])
{
    uint32_t i;
    if (!data || len < MUSE_PKT_MAX)
        return 0;
    if (seq_out)
        *seq_out = (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
    for (i = 0; i < MUSE_ACC_SAMPLES_PER_PKT; i++) {
        const uint8_t *p = data + 2u + i * 6u;
        out[i].x = rd_be16(p);
        out[i].y = rd_be16(p + 2u);
        out[i].z = rd_be16(p + 4u);
    }
    return MUSE_ACC_SAMPLES_PER_PKT;
}

int muse_unpack_ppg(const uint8_t *data, uint8_t len, uint16_t *seq_out,
                    uint32_t samples[MUSE_PPG_SAMPLES_PER_PKT])
{
    uint32_t i;
    if (!data || len < MUSE_PKT_MAX)
        return 0;
    if (seq_out)
        *seq_out = (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
    for (i = 0; i < MUSE_PPG_SAMPLES_PER_PKT; i++) {
        const uint8_t *p = data + 2u + i * 3u;
        samples[i] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
    }
    return MUSE_PPG_SAMPLES_PER_PKT;
}
