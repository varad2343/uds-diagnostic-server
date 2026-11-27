/* One ECU: transport plus services. This is the interface the tests call. */
#include "isotp.h"
#include "uds.h"

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static isotp_t transport;
static uds_t server;

EXPORT void node_init(uint32_t random_seed)
{
    isotp_init(&transport);
    uds_init(&server, random_seed);
}

EXPORT int node_set_tx_dl(uint8_t tx_dl) { return isotp_set_tx_dl(&transport, tx_dl); }

EXPORT void node_rx(const uint8_t *frame, uint8_t len, uint32_t now)
{
    uint8_t response[ISOTP_MAX];
    uds_tick(&server, now);
    isotp_receive(&transport, frame, len, now);
    uint32_t n = isotp_take(&transport);
    if (!n) return;
    uint32_t m = uds_handle(&server, transport.rx, n, response, sizeof response, now);
    if (m) (void)isotp_send(&transport, response, m);   /* a busy transport drops the reply */
}

EXPORT int node_tx(uint8_t frame[ISOTP_FRAME], uint32_t now)
{
    uds_tick(&server, now);
    return isotp_poll(&transport, frame, now);
}
