# UDS Diagnostic Server over ISO-TP

![uds-diagnostic-server technical overview](docs/figure.jpg)

**Job profile: automotive embedded software engineer**

The diagnostic side of a car control unit in portable C: ISO 15765-2 transport over classic CAN and CAN FD and a subset of ISO 14229 (UDS).

| Layer | Features |
|---|---|
| ISO-TP (`src/isotp.c`) | Single, first, consecutive and flow-control frames, CAN FD frames up to 64 bytes (`TX_DL` 8-64), SF and FF escape sequences, block size, separation time, timeouts, overflow |
| UDS (`src/uds.c`) | `0x10` sessions, `0x3E` tester present, `0x27` security access, `0x22` read, `0x2E` write, `0x31` routine |
| Behaviour | Negative response codes, session timeout, security lockout after 3 wrong keys |

## CAN FD
```c
isotp_init(&tp);                          /* classic CAN, 8-byte frames */
isotp_set_tx_dl(&tp, 64);                 /* CAN FD */
int len = isotp_poll(&tp, frame, now);    /* returns the frame length in bytes */
```
Messages may be up to `ISOTP_MAX` bytes (8192 by default). Lower it on small targets: each instance holds two such buffers and the node uses one more on the stack. STmin values below 1 ms are rounded up to 1 ms.

## Verification
51 tests. The C code is built as a shared library; the tester side uses the independent `udsoncan` and `can-isotp` Python libraries, plus hand-built frames for timing and error cases.

```bash
pip install -r requirements.txt
python -m pytest           # needs GCC
```

## Limitations
Runs over a simulated link: no CAN controller driver, transceiver or bit timing. The seed and key algorithm is a demonstration and is not secure. Not a conformance-tested or MISRA-checked implementation.
