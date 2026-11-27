#include "isotp.h"
#include <string.h>

enum { TX_IDLE, TX_SINGLE, TX_FIRST, TX_WAIT_FC, TX_CONSECUTIVE };
enum { FC_CONTINUE = 0, FC_WAIT = 1, FC_OVERFLOW = 2 };

/* data lengths a CAN FD frame can have from 8 bytes upwards */
static const uint8_t LENGTHS[] = { 8, 12, 16, 20, 24, 32, 48, 64 };

/* Smallest valid frame length holding n bytes (never below 8: frames are padded). */
static uint8_t frame_len(uint32_t n)
{
    uint32_t i = 0;
    while (LENGTHS[i] < n) i++;
    return LENGTHS[i];
}

static int valid_len(uint32_t len) { return len >= 8 && len <= ISOTP_FRAME && frame_len(len) == len; }

/* Smallest SF_DL allowed in a frame longer than 8 bytes: shorter data belongs in a shorter frame. */
static uint32_t sf_dl_min(uint8_t len)
{
    uint32_t i = 1;
    while (LENGTHS[i] < len) i++;
    return LENGTHS[i - 1] == 8 ? 8u : LENGTHS[i - 1] - 1u;
}

void isotp_init(isotp_t *t) { memset(t, 0, sizeof *t); t->tx_dl = 8; }

int isotp_set_tx_dl(isotp_t *t, uint8_t tx_dl)
{
    if (!valid_len(tx_dl) || t->tx_state != TX_IDLE) return -1;
    t->tx_dl = tx_dl;
    return 0;
}

/* STmin byte to milliseconds, rounded up; reserved values mean the maximum. */
static uint8_t st_min_ms(uint8_t raw)
{
    if (raw <= 0x7F) return raw;
    if (raw >= 0xF1 && raw <= 0xF9) return 1;
    return 0x7F;
}

void isotp_receive(isotp_t *t, const uint8_t *f, uint8_t len, uint32_t now)
{
    if (len == 0 || (len > 8 && !valid_len(len))) return;
    uint8_t type = f[0] >> 4, low = f[0] & 0x0F;

    if (type == 0) {                                          /* single frame */
        uint32_t size, header;
        if (len <= 8) {                                       /* length in the low nibble */
            size = low; header = 1;
            if (size == 0 || size > 7 || size >= len) return;
        } else {                                              /* CAN FD escape: 00 SF_DL */
            size = f[1]; header = 2;
            if (low != 0 || size < sf_dl_min(len) || size > len - 2u) return;
        }
        if (size > ISOTP_MAX) return;
        t->rx_active = 0;                                     /* a new message ends the old one */
        memcpy(t->rx, f + header, size);
        t->rx_ready = size;
    } else if (type == 1) {                                   /* first frame */
        if (!valid_len(len)) return;
        uint32_t size = ((uint32_t)low << 8) | f[1], header = 2;
        if (size == 0) {                                      /* escape: 32-bit FF_DL */
            size = (uint32_t)f[2] << 24 | (uint32_t)f[3] << 16 | (uint32_t)f[4] << 8 | f[5];
            header = 6;
            if (size <= 4095u) return;
        }
        if (size < (len == 8 ? 8u : len - 1u)) return;        /* FF_DLmin */
        t->rx_active = 0;
        t->fc_pending = 1;
        if (size > ISOTP_MAX) { t->fc_status = FC_OVERFLOW; return; }
        t->fc_status = FC_CONTINUE;
        memcpy(t->rx, f + header, len - header);
        t->rx_len = size; t->rx_got = len - header; t->rx_dl = len;
        t->rx_sn = 1; t->rx_time = now; t->rx_active = 1; t->rx_ready = 0;
    } else if (type == 2) {                                   /* consecutive frame */
        if (!t->rx_active) return;
        if (now - t->rx_time > ISOTP_TIMEOUT || low != t->rx_sn) { t->rx_active = 0; return; }
        uint32_t n = t->rx_len - t->rx_got;
        if (n > t->rx_dl - 1u) n = t->rx_dl - 1u;
        /* every frame but the last must be exactly RX_DL long; wrong lengths are ignored */
        int last = t->rx_got + n == t->rx_len;
        if (n >= len || len > t->rx_dl || (!last && len != t->rx_dl)) return;
        memcpy(t->rx + t->rx_got, f + 1, n);
        t->rx_got += n; t->rx_sn = (uint8_t)((t->rx_sn + 1) & 0x0F); t->rx_time = now;
        if (t->rx_got == t->rx_len) { t->rx_active = 0; t->rx_ready = t->rx_len; }
    } else if (type == 3) {                                   /* flow control */
        if (t->tx_state != TX_WAIT_FC || len < 3) return;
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
    t->tx_state = len <= (t->tx_dl == 8 ? 7u : t->tx_dl - 2u) ? TX_SINGLE : TX_FIRST;
    return 0;
}

int isotp_poll(isotp_t *t, uint8_t f[ISOTP_FRAME], uint32_t now)
{
    if (t->rx_active && now - t->rx_time > ISOTP_TIMEOUT) t->rx_active = 0;
    memset(f, ISOTP_PAD, ISOTP_FRAME);

    if (t->fc_pending) {
        f[0] = (uint8_t)(0x30 | t->fc_status); f[1] = 0; f[2] = 0;
        t->fc_pending = 0;
        return 8;
    }
    switch (t->tx_state) {
    case TX_SINGLE: {
        uint32_t header = 1;
        if (t->tx_len <= 7) {
            f[0] = (uint8_t)t->tx_len;
        } else {                                              /* CAN FD escape */
            f[0] = 0; f[1] = (uint8_t)t->tx_len; header = 2;
        }
        memcpy(f + header, t->tx, t->tx_len);
        t->tx_state = TX_IDLE;
        return frame_len(t->tx_len + header);
    }
    case TX_FIRST: {
        uint32_t header = 2;
        if (t->tx_len <= 4095u) {
            f[0] = (uint8_t)(0x10 | (t->tx_len >> 8)); f[1] = (uint8_t)t->tx_len;
        } else {                                              /* escape: 32-bit FF_DL */
            f[0] = 0x10; f[1] = 0;
            f[2] = (uint8_t)(t->tx_len >> 24); f[3] = (uint8_t)(t->tx_len >> 16);
            f[4] = (uint8_t)(t->tx_len >> 8);  f[5] = (uint8_t)t->tx_len;
            header = 6;
        }
        memcpy(f + header, t->tx, t->tx_dl - header);
        t->tx_sent = t->tx_dl - header; t->tx_sn = 1; t->tx_state = TX_WAIT_FC; t->tx_time = now;
        return t->tx_dl;
    }
    case TX_WAIT_FC:
        if (now - t->tx_time > ISOTP_TIMEOUT) t->tx_state = TX_IDLE;
        return 0;
    case TX_CONSECUTIVE: {
        if (now - t->tx_time < t->st_min) return 0;
        uint32_t n = t->tx_len - t->tx_sent;
        if (n > t->tx_dl - 1u) n = t->tx_dl - 1u;
        f[0] = (uint8_t)(0x20 | t->tx_sn);
        memcpy(f + 1, t->tx + t->tx_sent, n);
        t->tx_sent += n; t->tx_sn = (uint8_t)((t->tx_sn + 1) & 0x0F); t->tx_time = now;
        if (t->tx_sent == t->tx_len) t->tx_state = TX_IDLE;
        else if (t->block_size && --t->block_left == 0) t->tx_state = TX_WAIT_FC;
        return frame_len(n + 1u);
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
