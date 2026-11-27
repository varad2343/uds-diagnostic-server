/* ISO 15765-2:2016 transport over classic CAN and CAN FD (frames up to 64 bytes, normal addressing).
   Frame lengths are data lengths in bytes, not the 4-bit DLC code. */
#ifndef ISOTP_H
#define ISOTP_H
#include <stdint.h>

#ifndef ISOTP_MAX
#define ISOTP_MAX     8192u     /* largest message accepted or sent; lower it on small targets */
#endif
#define ISOTP_FRAME   64u       /* largest CAN FD data field */
#define ISOTP_TIMEOUT 1000u     /* N_Bs and N_Cr, ms */
#define ISOTP_PAD     0xAAu

typedef struct {
    /* reception */
    uint8_t  rx[ISOTP_MAX];
    uint32_t rx_len, rx_got, rx_time, rx_ready;
    uint8_t  rx_sn, rx_active, rx_dl;          /* rx_dl: frame length set by the first frame */
    /* transmission */
    uint8_t  tx[ISOTP_MAX];
    uint32_t tx_len, tx_sent, tx_time;
    uint8_t  tx_sn, tx_state, block_size, block_left, st_min, tx_dl;
    /* flow-control frame waiting to go out */
    uint8_t  fc_pending, fc_status;
} isotp_t;

void     isotp_init(isotp_t *t);         /* starts as classic CAN (TX_DL = 8) */
/* TX_DL: 8, 12, 16, 20, 24, 32, 48 or 64. Returns -1 if invalid or a transmission is running. */
int      isotp_set_tx_dl(isotp_t *t, uint8_t tx_dl);
void     isotp_receive(isotp_t *t, const uint8_t *frame, uint8_t len, uint32_t now);
/* Returns 0 on success, -1 when busy or the message is too long. */
int      isotp_send(isotp_t *t, const uint8_t *data, uint32_t len);
/* Fills the next frame to put on the bus; returns its length in bytes, 0 if there is none. */
int      isotp_poll(isotp_t *t, uint8_t frame[ISOTP_FRAME], uint32_t now);
/* Length of a completely received message (0 = none); the data is in t->rx. Clears the flag. */
uint32_t isotp_take(isotp_t *t);

#endif
