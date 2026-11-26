#include "isotp.h"
#include <string.h>

enum { TX_IDLE, TX_SINGLE, TX_FIRST, TX_WAIT_FC, TX_CONSECUTIVE };
enum { FC_CONTINUE = 0, FC_WAIT = 1, FC_OVERFLOW = 2 };

void isotp_init(isotp_t *t) { memset(t, 0, sizeof *t); }

/* STmin byte to milliseconds, rounded up; reserved values mean the maximum. */
static uint8_t st_min_ms(uint8_t raw)
{
    if (raw <= 0x7F) return raw;
    if (raw >= 0xF1 && raw <= 0xF9) return 1;
    return 0x7F;
}

void isotp_receive(isotp_t *t, const uint8_t *f, uint8_t dlc, uint32_t now)
{
    if (dlc == 0 || dlc > 8) return;
    uint8_t type = f[0] >> 4, low = f[0] & 0x0F;

    if (type == 0) {                                          /* single frame */
        if (low == 0 || low > 7 || low >= dlc) return;
        t->rx_active = 0;                                     /* a new message ends the old one */
        memcpy(t->rx, f + 1, low);
        t->rx_ready = low;
    } else if (type == 1) {                                   /* first frame */
        uint32_t len = ((uint32_t)low << 8) | f[1];
        if (dlc != 8 || len < 8) return;
        t->rx_active = 0;
        t->fc_pending = 1;
        if (len > ISOTP_MAX) { t->fc_status = FC_OVERFLOW; return; }
        t->fc_status = FC_CONTINUE;
        memcpy(t->rx, f + 2, 6);
        t->rx_len = len; t->rx_got = 6; t->rx_sn = 1; t->rx_time = now; t->rx_active = 1; t->rx_ready = 0;
    } else if (type == 2) {                                   /* consecutive frame */
        if (!t->rx_active) return;
        if (now - t->rx_time > ISOTP_TIMEOUT || low != t->rx_sn) { t->rx_active = 0; return; }
        uint32_t n = t->rx_len - t->rx_got;
        if (n > 7) n = 7;
        if (n >= dlc) { t->rx_active = 0; return; }
        memcpy(t->rx + t->rx_got, f + 1, n);
        t->rx_got += n; t->rx_sn = (uint8_t)((t->rx_sn + 1) & 0x0F); t->rx_time = now;
        if (t->rx_got == t->rx_len) { t->rx_active = 0; t->rx_ready = t->rx_len; }
    } else if (type == 3) {                                   /* flow control */
        if (t->tx_state != TX_WAIT_FC || dlc < 3) return;
        if (low == FC_CONTINUE) {
            t->block_size = f[1]; t->block_left = f[1]; t->st_min = st_min_ms(f[2]);
            t->tx_state = TX_CONSECUTIVE;
            t->tx_time = now - t->st_min;                     /* first one may go at once */
        } else if (low == FC_WAIT) {
            t->tx_time = now;
        } else {
            t->tx_state = TX_IDLE;                            /* overflow or invalid: abort */
        }
    }
}

int isotp_send(isotp_t *t, const uint8_t *data, uint32_t len)
{
    if (t->tx_state != TX_IDLE || len == 0 || len > ISOTP_MAX) return -1;
    memcpy(t->tx, data, len);
    t->tx_len = len; t->tx_sent = 0;
    t->tx_state = len <= 7 ? TX_SINGLE : TX_FIRST;
    return 0;
}

int isotp_poll(isotp_t *t, uint8_t f[8], uint32_t now)
{
    if (t->rx_active && now - t->rx_time > ISOTP_TIMEOUT) t->rx_active = 0;
    memset(f, ISOTP_PAD, 8);

    if (t->fc_pending) {
        f[0] = (uint8_t)(0x30 | t->fc_status); f[1] = 0; f[2] = 0;
        t->fc_pending = 0;
        return 1;
    }
    switch (t->tx_state) {
    case TX_SINGLE:
        f[0] = (uint8_t)t->tx_len;
        memcpy(f + 1, t->tx, t->tx_len);
        t->tx_state = TX_IDLE;
        return 1;
    case TX_FIRST:
        f[0] = (uint8_t)(0x10 | (t->tx_len >> 8)); f[1] = (uint8_t)t->tx_len;
        memcpy(f + 2, t->tx, 6);
        t->tx_sent = 6; t->tx_sn = 1; t->tx_state = TX_WAIT_FC; t->tx_time = now;
        return 1;
    case TX_WAIT_FC:
        if (now - t->tx_time > ISOTP_TIMEOUT) t->tx_state = TX_IDLE;
        return 0;
    case TX_CONSECUTIVE: {
        if (now - t->tx_time < t->st_min) return 0;
        uint32_t n = t->tx_len - t->tx_sent;
        if (n > 7) n = 7;
        f[0] = (uint8_t)(0x20 | t->tx_sn);
        memcpy(f + 1, t->tx + t->tx_sent, n);
        t->tx_sent += n; t->tx_sn = (uint8_t)((t->tx_sn + 1) & 0x0F); t->tx_time = now;
        if (t->tx_sent == t->tx_len) t->tx_state = TX_IDLE;
        else if (t->block_size && --t->block_left == 0) t->tx_state = TX_WAIT_FC;
        return 1;
    }
    default:
        return 0;
    }
}

uint32_t isotp_take(isotp_t *t)
{
    uint32_t n = t->rx_ready;
    t->rx_ready = 0;
    return n;
}
