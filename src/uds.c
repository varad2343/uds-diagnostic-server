#include "uds.h"
#include <string.h>

enum { DEFAULT_SESSION = 1, EXTENDED_SESSION = 3 };
enum {                                        /* negative response codes */
    NRC_SERVICE = 0x11, NRC_SUBFUNCTION = 0x12, NRC_LENGTH = 0x13, NRC_TOO_LONG = 0x14, NRC_SEQUENCE = 0x24,
    NRC_RANGE = 0x31, NRC_SECURITY = 0x33, NRC_KEY = 0x35, NRC_ATTEMPTS = 0x36, NRC_DELAY = 0x37,
    NRC_SERVICE_IN_SESSION = 0x7F
};

void uds_init(uds_t *u, uint32_t random_seed)
{
    memset(u, 0, sizeof *u);
    u->session = DEFAULT_SESSION;
    u->random = random_seed | 1u;
    memcpy(u->vin, "MH12ENTC2026DEMO1", 17);
}

static void enter_session(uds_t *u, uint8_t session)
{
    u->session = session;
    u->unlocked = 0;                          /* every session change locks security again */
    u->seed_sent = 0;
    u->routine_done = 0;
}

void uds_tick(uds_t *u, uint32_t now)
{
    if (u->session != DEFAULT_SESSION && now - u->last_request > UDS_S3_TIMEOUT)
        enter_session(u, DEFAULT_SESSION);
    if (u->locked_out && now - u->lockout_start >= UDS_LOCKOUT) { u->locked_out = 0; u->attempts = 0; }
}

/* Demonstration only: real ECUs use cryptographic challenge-response. */
static uint32_t key_from_seed(uint32_t seed)
{
    uint32_t x = seed ^ 0xA5A5A5A5u;
    return (x << 7) | (x >> 25);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t negative(uint8_t *resp, uint8_t sid, uint8_t code)
{
    resp[0] = 0x7F; resp[1] = sid; resp[2] = code;
    return 3;
}

static uint32_t session_control(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r)
{
    if (n != 2) return negative(r, q[0], NRC_LENGTH);
    uint8_t sub = q[1] & 0x7F;
    if (sub != DEFAULT_SESSION && sub != EXTENDED_SESSION) return negative(r, q[0], NRC_SUBFUNCTION);
    enter_session(u, sub);
    if (q[1] & 0x80) return 0;                /* positive response suppressed */
    const uint8_t ok[6] = { 0x50, sub, 0x00, 0x32, 0x01, 0xF4 };   /* P2 50 ms, P2* 5000 ms */
    memcpy(r, ok, sizeof ok);
    return sizeof ok;
}

static uint32_t tester_present(const uint8_t *q, uint32_t n, uint8_t *r)
{
    if (n != 2) return negative(r, q[0], NRC_LENGTH);
    if (q[1] & 0x7F) return negative(r, q[0], NRC_SUBFUNCTION);
    if (q[1] & 0x80) return 0;
    r[0] = 0x7E; r[1] = 0;
    return 2;
}

static uint32_t security_access(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r, uint32_t now)
{
    if (n < 2) return negative(r, q[0], NRC_LENGTH);
    uint8_t sub = q[1];
    if (sub != 1 && sub != 2) return negative(r, q[0], NRC_SUBFUNCTION);
    if (n != (sub == 1 ? 2u : 6u)) return negative(r, q[0], NRC_LENGTH);
    if (u->locked_out) return negative(r, q[0], NRC_DELAY);
    r[0] = 0x67; r[1] = sub;
    if (sub == 1) {
        uint32_t seed = 0;
        if (!u->unlocked) {                   /* an unlocked server answers with a zero seed */
            u->random ^= u->random << 13; u->random ^= u->random >> 17; u->random ^= u->random << 5;
            seed = u->random ^ (now * 2654435761u);
            if (!seed) seed = 1;
            u->seed = seed; u->seed_sent = 1;
        }
        r[2] = (uint8_t)(seed >> 24); r[3] = (uint8_t)(seed >> 16); r[4] = (uint8_t)(seed >> 8); r[5] = (uint8_t)seed;
        return 6;
    }
    if (!u->seed_sent) return negative(r, q[0], NRC_SEQUENCE);
    u->seed_sent = 0;                         /* each seed can be answered once */
    if (get32(q + 2) != key_from_seed(u->seed)) {
        if (++u->attempts >= 3) { u->locked_out = 1; u->lockout_start = now; return negative(r, q[0], NRC_ATTEMPTS); }
        return negative(r, q[0], NRC_KEY);
    }
    u->unlocked = 1; u->attempts = 0;
    return 2;
}

/* Data identifiers: returns the data length, 0 if unknown. */
static uint32_t did_read(const uds_t *u, uint16_t did, uint8_t *out)
{
    switch (did) {
    case 0xF190: memcpy(out, u->vin, 17); return 17;
    case 0xF187: memcpy(out, "ENTC-ECU-01", 11); return 11;
    case 0x0200: memcpy(out, u->config, 2); return 2;
    default:     return 0;
    }
}

static uint32_t read_data(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r, uint32_t max)
{
    if (n < 3 || (n - 1) % 2) return negative(r, q[0], NRC_LENGTH);
    uint32_t used = 1;
    r[0] = 0x62;
    for (uint32_t i = 1; i < n; i += 2) {
        uint8_t value[17];
        uint32_t size = did_read(u, (uint16_t)(q[i] << 8 | q[i + 1]), value);
        if (!size) return negative(r, q[0], NRC_RANGE);
        if (used + 2 + size > max) return negative(r, q[0], NRC_TOO_LONG);
        r[used++] = q[i]; r[used++] = q[i + 1];
        memcpy(r + used, value, size);
        used += size;
    }
    return used;
}

static uint32_t write_data(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r)
{
    if (n < 4) return negative(r, q[0], NRC_LENGTH);
    uint16_t did = (uint16_t)(q[1] << 8 | q[2]);
    if (did == 0xF190) {
        if (n != 3 + 17) return negative(r, q[0], NRC_LENGTH);
        if (!u->unlocked) return negative(r, q[0], NRC_SECURITY);
        memcpy(u->vin, q + 3, 17);
    } else if (did == 0x0200) {
        if (n != 3 + 2) return negative(r, q[0], NRC_LENGTH);
        memcpy(u->config, q + 3, 2);
    } else {
        return negative(r, q[0], NRC_RANGE);  /* unknown or read-only */
    }
    r[0] = 0x6E; r[1] = q[1]; r[2] = q[2];
    return 3;
}

/* Routine 0x0203: a self-test. 01 starts it, 03 reads the result. */
static uint32_t routine_control(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r)
{
    if (n != 4) return negative(r, q[0], NRC_LENGTH);
    uint8_t sub = q[1] & 0x7F;
    if (sub != 1 && sub != 3) return negative(r, q[0], NRC_SUBFUNCTION);
    if ((q[2] << 8 | q[3]) != 0x0203) return negative(r, q[0], NRC_RANGE);
    if (!u->unlocked) return negative(r, q[0], NRC_SECURITY);
    if (sub == 3 && !u->routine_done) return negative(r, q[0], NRC_SEQUENCE);
    if (sub == 1) u->routine_done = 1;
    r[0] = 0x71; r[1] = sub; r[2] = q[2]; r[3] = q[3];
    if (sub == 3) { r[4] = 0x00; return 5; }  /* 0 = passed */
    return 4;
}

uint32_t uds_handle(uds_t *u, const uint8_t *q, uint32_t n, uint8_t *r, uint32_t max, uint32_t now)
{
    uds_tick(u, now);
    if (n == 0) return 0;
    u->last_request = now;
    switch (q[0]) {
    case 0x10: return session_control(u, q, n, r);
    case 0x3E: return tester_present(q, n, r);
    case 0x22: return read_data(u, q, n, r, max);
    case 0x27: case 0x2E: case 0x31:
        if (u->session != EXTENDED_SESSION) return negative(r, q[0], NRC_SERVICE_IN_SESSION);
        if (q[0] == 0x27) return security_access(u, q, n, r, now);
        if (q[0] == 0x2E) return write_data(u, q, n, r);
        return routine_control(u, q, n, r);
    default:   return negative(r, q[0], NRC_SERVICE);
    }
}
