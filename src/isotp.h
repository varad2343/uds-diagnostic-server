/* ISO 15765-2 transport over classic CAN (8-byte frames, normal addressing). */
#ifndef ISOTP_H
#define ISOTP_H
#include <stdint.h>

#define ISOTP_MAX     256u      /* largest message this node accepts or sends */
#define ISOTP_TIMEOUT 1000u     /* N_Bs and N_Cr, ms */
#define ISOTP_PAD     0xAAu

typedef struct {
    /* reception */
    uint8_t  rx[ISOTP_MAX];
    uint32_t rx_len, rx_got, rx_time, rx_ready;
    uint8_t  rx_sn, rx_active;
    /* transmission */
    uint8_t  tx[ISOTP_MAX];
    uint32_t tx_len, tx_sent, tx_time;
    uint8_t  tx_sn, tx_state, block_size, block_left, st_min;
    /* flow-control frame waiting to go out */
    uint8_t  fc_pending, fc_status;
} isotp_t;

void     isotp_init(isotp_t *t);
void     isotp_receive(isotp_t *t, const uint8_t *frame, uint8_t dlc, uint32_t now);
/* Returns 0 on success, -1 when busy or the message is too long. */
int      isotp_send(isotp_t *t, const uint8_t *data, uint32_t len);
/* Fills the next frame to put on the bus; returns 1 if there is one. Call repeatedly. */
int      isotp_poll(isotp_t *t, uint8_t frame[8], uint32_t now);
/* Length of a completely received message (0 = none); the data is in t->rx. Clears the flag. */
uint32_t isotp_take(isotp_t *t);

#endif
