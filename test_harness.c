/* Test-only access to a bare transport instance, without the UDS layer. */
#include "isotp.h"
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static isotp_t tp;

EXPORT int  tp_init(uint8_t tx_dl) { isotp_init(&tp); return isotp_set_tx_dl(&tp, tx_dl); }
EXPORT int  tp_send(const uint8_t *data, uint32_t len) { return isotp_send(&tp, data, len); }
EXPORT void tp_rx(const uint8_t *frame, uint8_t len, uint32_t now) { isotp_receive(&tp, frame, len, now); }
EXPORT int  tp_tx(uint8_t *frame, uint32_t now) { return isotp_poll(&tp, frame, now); }

EXPORT uint32_t tp_take(uint8_t *out)
{
    uint32_t n = isotp_take(&tp);
    memcpy(out, tp.rx, n);
    return n;
}
