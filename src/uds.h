/* Unified Diagnostic Services (ISO 14229-1) server, a teaching subset. */
#ifndef UDS_H
#define UDS_H
#include <stdint.h>

#define UDS_S3_TIMEOUT  5000u     /* non-default session ends after this much silence, ms */
#define UDS_LOCKOUT    10000u     /* delay after too many wrong keys, ms */

typedef struct {
    uint8_t  session, unlocked, seed_sent, attempts, locked_out, routine_done;
    uint32_t seed, random, last_request, lockout_start;
    uint8_t  vin[17];
    uint8_t  config[2];
} uds_t;

void     uds_init(uds_t *u, uint32_t random_seed);
void     uds_tick(uds_t *u, uint32_t now);
/* Handle one request; returns the response length (0 = send nothing). resp needs ISOTP_MAX bytes. */
uint32_t uds_handle(uds_t *u, const uint8_t *req, uint32_t len, uint8_t *resp, uint32_t max, uint32_t now);

#endif
