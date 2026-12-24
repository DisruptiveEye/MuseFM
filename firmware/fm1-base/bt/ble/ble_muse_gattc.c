/* SPDX-License-Identifier: GPL-3.0-only OR MPL-2.0 */
/* ATT/GATT client for Interaxon Muse 2 / Muse S headbands (included by ble_gattc.c when BLE_MUSE_CLIENT is set).
 * Sequence after link-up:
 *   1. Exchange ATT MTU (BLE_ATT_MTU_MAX)
 *   2. Locate primary service 0xFE8D (Find By Type Value, with Read By Group Type fallback)
 *   3. Discover characteristics inside 0xFE8D: Control (0001), TP9 (0003), AF7 (0004), AF8 (0005), TP10 (0006),
 *      ACC (000a), PPG ambient/infrared/red (000f/0010/0011)
 *   4. Find CCCD (0x2902) and enable notifications (0x0001) on each discovered channel
 *   5. Write startup commands to Control: h\n -> p51\n (PPG + EEG + ACC; p21 without PPG) -> s\n -> d\n
 *   6. Mark central ready and push incoming 20-byte notifications into a single-producer ring buffer. */

#define MUSE_RING_N 128u

enum {
    G_IDLE,
    G_MTU,
    G_SVC,
    G_SVC_GRP,
    G_CHR,
    G_DSC,
    G_CCCD,
    G_CMD,
    G_READY,
    G_FAIL
};

enum { GE_AUTHEN = 0x05, GE_NOT_SUPP = 0x06, GE_KEY_SIZE = 0x0C, GE_NOT_FOUND = 0x0A, GE_ENC = 0x0F };

enum {
    MUSE_GC_CTRL = 0,
    MUSE_GC_TP9,
    MUSE_GC_AF7,
    MUSE_GC_AF8,
    MUSE_GC_TP10,
    MUSE_GC_ACC,
    MUSE_GC_PPG_AMBIENT,
    MUSE_GC_PPG_INFRARED,
    MUSE_GC_PPG_RED,
    MUSE_GC_N
};

static const uint8_t MUSE_SVC_128[16] = {
    0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80,
    0x00, 0x10, 0x00, 0x00, 0x8D, 0xFE, 0x00, 0x00
};

/* Base UUID 273e00XX-4c4d-454d-96be-f03bac821358 in little-endian ATT byte order */
static const uint8_t MUSE_CHR_TAIL[12] = {
    0x58, 0x13, 0x82, 0xAC, 0x3B, 0xF0, 0xBE, 0x96, 0x4D, 0x45, 0x4D, 0x4C
};

static void ble_central_gattc_ready(void);
static void ble_central_gattc_fail(uint8_t why, uint8_t code);
static int ble_central_gattc_auth(uint8_t code);

static struct {
    uint8_t st, wait_sec, due, sub_idx, cmd_idx;
    int8_t prev_ch;
    uint8_t req[23], req_n;
    uint32_t t_req;
    uint16_t svc_s, svc_e, cccd;
    uint16_t val[MUSE_GC_N], end[MUSE_GC_N];
    uint8_t props[MUSE_GC_N];                  /* characteristic properties (write, write w/o response, notify) */
} bgc;

static struct {
    uint8_t ch[MUSE_RING_N];
    uint8_t len[MUSE_RING_N];
    uint8_t data[MUSE_RING_N][20];
    volatile uint32_t w, r;
    volatile uint32_t rx_count[MUSE_GC_N];
    volatile uint32_t dropped;
} bmuse;

static int muse_uuid_ch(const uint8_t *u)
{
    if (!ble_eq(u, MUSE_CHR_TAIL, 12) || u[13] != 0x00u || u[14] != 0x3Eu || u[15] != 0x27u)
        return -1;
    switch (u[12]) {
    case 0x01u: return MUSE_GC_CTRL;
    case 0x03u: return MUSE_GC_TP9;
    case 0x04u: return MUSE_GC_AF7;
    case 0x05u: return MUSE_GC_AF8;
    case 0x06u: return MUSE_GC_TP10;
    case 0x0Au: return MUSE_GC_ACC;
    case 0x0Fu: return MUSE_GC_PPG_AMBIENT;
    case 0x10u: return MUSE_GC_PPG_INFRARED;
    case 0x11u: return MUSE_GC_PPG_RED;
    default: return -1;
    }
}

static int gc_send(void)
{
    if (!ble_ll_send(L2CAP_CID_ATT, bgc.req, bgc.req_n)) {
        bgc.due = 1;
        return 0;
    }
    bgc.due = 0;
    bgc.t_req = ble_hw_time_us();
    return 1;
}

static void gc_req_range(uint8_t op, uint16_t s, uint16_t e, uint16_t type)
{
    bgc.req[0] = op;
    ble_wr16(bgc.req + 1, s);
    ble_wr16(bgc.req + 3, e);
    bgc.req_n = 5;
    if (type) {
        ble_wr16(bgc.req + 5, type);
        bgc.req_n = 7;
    }
    gc_send();
}

static void gc_step(uint8_t st)
{
    bgc.st = st;
    BLE_DG(ble_dgc.gc_state = st);
}

static void gc_fail(uint8_t why, uint8_t code)
{
    bgc.st = G_FAIL;
    BLE_DG(ble_dgc.gc_state = G_FAIL);
    ble_central_gattc_fail(why, code);
}

static void gc_find_service(void)
{
    gc_step(G_SVC);
    bgc.req[0] = 0x06;                         /* Find By Type Value: primary service 0xFE8D */
    ble_wr16(bgc.req + 1, 1);
    ble_wr16(bgc.req + 3, 0xFFFF);
    ble_wr16(bgc.req + 5, 0x2800);
    bgc.req[7] = 0x8D;
    bgc.req[8] = 0xFE;
    bgc.req_n = 9;
    gc_send();
}

static void gc_chars(uint16_t from)
{
    gc_step(G_CHR);
    gc_req_range(0x08, from, bgc.svc_e, 0x2803);
}

/* Muse 2's Control characteristic may be Write Request (0x12) or Write Without Response (0x52): follow its property
 * bits (0x08 Write, 0x04 Write Without Response); a write command gets no ATT response, so the next one goes at once. */
static int gc_wcmd(void) { return (bgc.props[MUSE_GC_CTRL] & 0x08u) == 0u; }

static void gc_send_cmd(uint8_t idx)
{
    static const uint8_t C0[] = {0x02, 'h', '\n'};
#ifdef MUSE_PRESET_51
    static const uint8_t C1[] = {0x04, 'p', '5', '1', '\n'};
#else
    static const uint8_t C1[] = {0x04, 'p', '2', '1', '\n'};
#endif
    static const uint8_t C2[] = {0x02, 's', '\n'};
    static const uint8_t C3[] = {0x02, 'd', '\n'};
    static const uint8_t *const CMDS[4] = {C0, C1, C2, C3};
    static const uint8_t CLEN[4] = {sizeof C0, sizeof C1, sizeof C2, sizeof C3};
    uint8_t n;
    gc_step(G_CMD);
    bgc.cmd_idx = idx;
    n = CLEN[idx];
    bgc.req[0] = gc_wcmd() ? 0x52u : 0x12u;    /* Write Command, else Write Request */
    ble_wr16(bgc.req + 1, bgc.val[MUSE_GC_CTRL]);
    ble_cpy(bgc.req + 3, CMDS[idx], n);
    bgc.req_n = (uint8_t)(3u + n);
    if (gc_send() && gc_wcmd()) {
        if (idx + 1u < 4u) {
            gc_send_cmd((uint8_t)(idx + 1u));
        } else {
            gc_step(G_READY);
            ble_central_gattc_ready();
        }
    }
}

static void gc_next_sub(void);

static void gc_descs(uint16_t from)
{
    uint16_t end = bgc.end[bgc.sub_idx];
    if (from > end) {
        if (bgc.sub_idx == MUSE_GC_CTRL) {
            bgc.sub_idx++;
            gc_next_sub();
        } else {
            gc_fail(BLE_CF_GATT, 0);
        }
        return;
    }
    gc_step(G_DSC);
    gc_req_range(0x04, from, end, 0);
}

static void gc_next_sub(void)
{
    while (bgc.sub_idx < MUSE_GC_N && !bgc.val[bgc.sub_idx])
        bgc.sub_idx++;
    if (bgc.sub_idx >= MUSE_GC_N) {
        gc_send_cmd(0);
        return;
    }
    gc_descs((uint16_t)(bgc.val[bgc.sub_idx] + 1u));
}

static void gc_subscribe(void)
{
    gc_step(G_CCCD);
    bgc.req[0] = 0x12;                         /* Write Request */
    ble_wr16(bgc.req + 1, bgc.cccd);
    bgc.req[3] = 0x01;                         /* notifications on */
    bgc.req[4] = 0x00;
    bgc.req_n = 5;
    gc_send();
}

static void gc_service(uint16_t s, uint16_t e)
{
    uint32_t i;
    bgc.svc_s = s;
    bgc.svc_e = e;
    bgc.prev_ch = -1;
    for (i = 0; i < MUSE_GC_N; i++) {
        bgc.val[i] = 0;
        bgc.end[i] = 0;
        bgc.props[i] = 0;
    }
    BLE_DG(ble_dgc.gc_svc_s = s);
    BLE_DG(ble_dgc.gc_svc_e = e);
    gc_chars(s);
}

static void gc_chars_done(void)
{
    if (!bgc.val[MUSE_GC_CTRL] || (!bgc.val[MUSE_GC_AF7] && !bgc.val[MUSE_GC_TP9]) ||
        !(bgc.props[MUSE_GC_CTRL] & 0x0Cu)) {
        gc_fail(BLE_CF_NO_MIDI, 0);
        return;
    }
    bgc.sub_idx = 0;
    gc_next_sub();
}

static void gc_chars_rsp(const uint8_t *p, uint16_t n)
{
    uint16_t i, el = p[1], last = 0;
    if (el < 7u)
        return;
    for (i = 2; i + el <= n; i = (uint16_t)(i + el)) {
        uint16_t decl = ble_rd16(p + i), v = ble_rd16(p + i + 3);
        int ch = -1;
        last = decl;
        if (bgc.prev_ch >= 0 && decl > bgc.val[bgc.prev_ch]) {
            bgc.end[bgc.prev_ch] = (uint16_t)(decl - 1u);
            bgc.prev_ch = -1;
        }
        if (el == 21u)
            ch = muse_uuid_ch(p + i + 5);
        if (ch >= 0) {
            bgc.val[ch] = v;
            bgc.end[ch] = bgc.svc_e;
            bgc.props[ch] = p[i + 2u];
            bgc.prev_ch = (int8_t)ch;
            BLE_DG(ble_dgc.gc_val = v);
        }
    }
    if (last >= bgc.svc_e || !last) {
        gc_chars_done();
        return;
    }
    gc_chars((uint16_t)(last + 1u));
}

static void gc_descs_rsp(const uint8_t *p, uint16_t n)
{
    uint16_t i, el = p[1] == 1u ? 4u : 18u, last = 0;
    for (i = 2; i + el <= n; i = (uint16_t)(i + el)) {
        last = ble_rd16(p + i);
        if (el == 4u && ble_rd16(p + i + 2) == 0x2902u) {
            bgc.cccd = last;
            BLE_DG(ble_dgc.gc_cccd = last);
            gc_subscribe();
            return;
        }
    }
    gc_descs((uint16_t)(last + 1u));
}

static void gc_groups_rsp(const uint8_t *p, uint16_t n)
{
    uint16_t i, el = p[1], last = 0;
    if (el < 6u) {
        gc_fail(BLE_CF_GATT, 0);
        return;
    }
    for (i = 2; i + el <= n; i = (uint16_t)(i + el)) {
        last = ble_rd16(p + i + 2);
        if ((el == 6u && ble_rd16(p + i + 4) == 0xFE8Du) ||
            (el == 20u && ble_eq(p + i + 4, MUSE_SVC_128, 16))) {
            gc_service(ble_rd16(p + i), last);
            return;
        }
    }
    if (!last || last == 0xFFFFu) {
        gc_fail(BLE_CF_NO_MIDI, 0);
        return;
    }
    gc_req_range(0x10, (uint16_t)(last + 1u), 0xFFFF, 0x2800);
}

static void gc_error(const uint8_t *p)
{
    uint8_t code = p[4];
    BLE_DG(ble_dgc.gc_errs++);
    BLE_DG(ble_dgc.gc_last_err_op = p[1]);
    BLE_DG(ble_dgc.gc_last_err_h = ble_rd16(p + 2));
    BLE_DG(ble_dgc.gc_last_err = code);
    if (code == GE_AUTHEN || code == GE_ENC || code == GE_KEY_SIZE) {
        BLE_DG(ble_dgc.gc_auth_errs++);
        if (ble_central_gattc_auth(code))
            bgc.wait_sec = 1;
        else
            gc_fail(BLE_CF_AUTH, code);
        return;
    }
    switch (bgc.st) {
    case G_SVC:
        if (code == GE_NOT_SUPP || code == GE_NOT_FOUND) {
            gc_step(G_SVC_GRP);
            gc_req_range(0x10, 1, 0xFFFF, 0x2800);
        } else {
            gc_fail(BLE_CF_GATT, code);
        }
        return;
    case G_SVC_GRP:
        gc_fail(code == GE_NOT_FOUND ? BLE_CF_NO_MIDI : BLE_CF_GATT, code);
        return;
    case G_CHR:
        if (code == GE_NOT_FOUND && bgc.val[MUSE_GC_CTRL]) {
            gc_chars_done();
        } else {
            gc_fail(code == GE_NOT_FOUND ? BLE_CF_NO_MIDI : BLE_CF_GATT, code);
        }
        return;
    case G_DSC:
        if (code == GE_NOT_FOUND && bgc.sub_idx == MUSE_GC_CTRL) {
            bgc.sub_idx++;
            gc_next_sub();
        } else {
            gc_fail(BLE_CF_GATT, code);
        }
        return;
    default:
        gc_fail(BLE_CF_GATT, code);
        return;
    }
}

BLE_API void ble_gattc_reset(void)
{
    ble_zero((uint8_t *)&bgc, sizeof bgc);
    bgc.prev_ch = -1;
}

BLE_API void ble_gattc_start(void)
{
    ble_gattc_reset();
    ble_zero((uint8_t *)&bmuse, sizeof bmuse);
    BLE_DG(ble_dgc.gc_starts++);
    gc_step(G_MTU);
    bgc.req[0] = 0x02;
    ble_wr16(bgc.req + 1, BLE_ATT_MTU_MAX);
    bgc.req_n = 3;
    gc_send();
}

BLE_API void ble_gattc_retry(void)
{
    if (!bgc.wait_sec)
        return;
    bgc.wait_sec = 0;
    BLE_DG(ble_dgc.gc_retries++);
    gc_send();
}

/* Return 0 so BLE-MIDI TX never writes MIDI packets to Muse 2's control handle. */
BLE_API uint16_t ble_gattc_midi(void) { return 0u; }

BLE_API int ble_muse_pop(uint8_t *ch, uint8_t data[20], uint8_t *len)
{
    uint32_t i, n;
    if (bmuse.r == bmuse.w)
        return 0;
    BLE_BARRIER();
    i = bmuse.r & (MUSE_RING_N - 1u);
    n = bmuse.len[i];
    if (n > 20u)
        n = 20u;
    *ch = bmuse.ch[i];
    *len = (uint8_t)n;
    ble_cpy(data, bmuse.data[i], n);
    BLE_BARRIER();
    bmuse.r++;
    return 1;
}

BLE_API void ble_muse_stats(uint32_t rx[MUSE_GC_N], uint32_t *dropped)
{
    uint32_t i;
    if (rx)
        for (i = 0; i < MUSE_GC_N; i++)
            rx[i] = bmuse.rx_count[i];
    if (dropped)
        *dropped = bmuse.dropped;
}

static void muse_push_ntf(uint16_t handle, const uint8_t *payload, uint16_t n)
{
    uint32_t c, idx;
    int found = -1;
    for (c = 0; c < MUSE_GC_N; c++) {
        if (bgc.val[c] == handle) {
            found = (int)c;
            break;
        }
    }
    if (found < 0)
        return;
    bmuse.rx_count[found]++;
    if (bmuse.w - bmuse.r >= MUSE_RING_N) {
        bmuse.dropped++;
        return;
    }
    idx = bmuse.w & (MUSE_RING_N - 1u);
    bmuse.ch[idx] = (uint8_t)found;
    bmuse.len[idx] = (uint8_t)(n > 20u ? 20u : n);
    ble_cpy(bmuse.data[idx], payload, bmuse.len[idx]);
    BLE_BARRIER();
    bmuse.w++;
}

BLE_API int ble_gattc_rx(const uint8_t *p, uint16_t n)
{
    uint8_t op = p[0];
    if (op == 0x1Bu || op == 0x1Du) {
        if (op == 0x1Du) {
            static const uint8_t conf = 0x1E;
            ble_ll_send(L2CAP_CID_ATT, &conf, 1);
            BLE_DG(ble_dgc.gc_ind_rx++);
        } else {
            BLE_DG(ble_dgc.gc_ntf_rx++);
        }
        if (n >= 3u && (bgc.st == G_CMD || bgc.st == G_READY))
            muse_push_ntf(ble_rd16(p + 1), p + 3, (uint16_t)(n - 3u));
        return 1;
    }
    if (op != 0x01u && (!(op & 1u) || op > 0x19u))
        return 0;
    if (bgc.st == G_IDLE || bgc.st == G_READY || bgc.st == G_FAIL || bgc.wait_sec)
        return 1;
    if (op == 0x01u) {
        if (n == 5u && p[1] == bgc.req[0]) {
            bgc.t_req = 0;
            gc_error(p);
        }
        return 1;
    }
    if (op != (uint8_t)(bgc.req[0] + 1u))
        return 1;
    bgc.t_req = 0;
    switch (bgc.st) {
    case G_MTU:
        if (n == 3u) {
            uint16_t m = ble_rd16(p + 1);
            ble_att_set_mtu(m < 23u ? 23u : m);
            BLE_DG(ble_dgc.gc_mtu = ble_att_mtu());
        }
        gc_find_service();
        return 1;
    case G_SVC:
        if (n >= 5u)
            gc_service(ble_rd16(p + 1), ble_rd16(p + 3));
        else
            gc_fail(BLE_CF_GATT, 0);
        return 1;
    case G_SVC_GRP:
        if (n >= 2u)
            gc_groups_rsp(p, n);
        return 1;
    case G_CHR:
        if (n >= 2u)
            gc_chars_rsp(p, n);
        return 1;
    case G_DSC:
        if (n >= 2u)
            gc_descs_rsp(p, n);
        return 1;
    case G_CCCD:
        BLE_DG(ble_dgc.gc_subscribed++);
        bgc.sub_idx++;
        gc_next_sub();
        return 1;
    case G_CMD:
        if (bgc.cmd_idx + 1u < 4u) {
            gc_send_cmd((uint8_t)(bgc.cmd_idx + 1u));
        } else {
            gc_step(G_READY);
            ble_central_gattc_ready();
        }
        return 1;
    default:
        return 1;
    }
}

BLE_API void ble_gattc_event(uint32_t now)
{
    if (bgc.st == G_IDLE || bgc.st == G_READY || bgc.st == G_FAIL || bgc.wait_sec)
        return;
    if (bgc.due) {
        if (gc_send() && bgc.st == G_CMD && gc_wcmd()) {
            if (bgc.cmd_idx + 1u < 4u) {
                gc_send_cmd((uint8_t)(bgc.cmd_idx + 1u));
            } else {
                gc_step(G_READY);
                ble_central_gattc_ready();
            }
        }
        return;
    }
    if (bgc.t_req && now - bgc.t_req > BLE_GATTC_TIMEOUT_US) {
        BLE_DG(ble_dgc.gc_timeouts++);
        gc_fail(BLE_CF_GATT, 0xFF);
    }
}
