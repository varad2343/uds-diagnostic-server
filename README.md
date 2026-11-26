# UDS Diagnostic Server over ISO-TP

**Job profile: automotive embedded software engineer**

The diagnostic side of a car control unit in portable C: ISO 15765-2 transport over classic CAN and a subset of ISO 14229 (UDS).

| Layer | Features |
|---|---|
| ISO-TP (`src/isotp.c`) | Single, first, consecutive and flow-control frames, block size, separation time, timeouts, overflow |
| UDS (`src/uds.c`) | `0x10` sessions, `0x3E` tester present, `0x27` security access, `0x22` read, `0x2E` write, `0x31` routine |
| Behaviour | Negative response codes, session timeout, security lockout after 3 wrong keys |

## Verification
25 tests. The C code is built as a shared library; the tester side uses the independent `udsoncan` and `can-isotp` Python libraries, plus hand-built frames for timing and error cases.

```bash
pip install -r requirements.txt
python -m pytest           # needs GCC
```

## Limitations
Runs over a simulated link: no CAN controller driver, transceiver or bit timing. The seed and key algorithm is a demonstration and is not secure. Not a conformance-tested or MISRA-checked implementation.
