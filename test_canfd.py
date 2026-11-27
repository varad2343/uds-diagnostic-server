"""CAN FD tests: hand-built frames, and transfers against the independent can-isotp library."""
import ctypes
import random
import time

import isotp
import pytest

FD_LENGTHS = [8, 12, 16, 20, 24, 32, 48, 64]
VIN = b"MH12ENTC2026DEMO1"


class Transport:
    def __init__(self, library, tx_dl):
        self.lib = library
        assert library.tp_init(tx_dl) == 0

    def send(self, data):
        return self.lib.tp_send(bytes(data), len(data))

    def rx(self, frame, now=0):
        self.lib.tp_rx(bytes(frame), len(frame), now)

    def tx(self, now=0):
        buffer = ctypes.create_string_buffer(64)
        n = self.lib.tp_tx(buffer, now)
        return buffer.raw[:n] if n else None

    def take(self):
        buffer = ctypes.create_string_buffer(16384)
        n = self.lib.tp_take(buffer)
        return buffer.raw[:n] if n else None


def payload(n):
    return bytes(random.Random(n).randrange(256) for _ in range(n))


@pytest.mark.parametrize("size,frame_length", [(7, 8), (8, 12), (10, 12), (11, 16), (30, 32), (47, 64), (62, 64)])
def test_fd_single_frame_format(library, size, frame_length):
    t = Transport(library, 64)
    t.send(payload(size))
    frame = t.tx()
    assert len(frame) == frame_length
    header = bytes([size]) if size <= 7 else bytes([0, size])
    assert frame.startswith(header + payload(size))
    assert set(frame[len(header) + size:]) <= {0xAA}
    t.rx(frame)
    assert t.take() == payload(size)


def test_fd_first_and_consecutive_frames(library):
    t = Transport(library, 64)
    data = payload(150)
    t.send(data)
    assert t.tx() == bytes([0x10, 150]) + data[:62]
    t.rx(bytes([0x30, 0, 0]))
    assert t.tx() == bytes([0x21]) + data[62:125]
    last = t.tx()
    assert len(last) == 32 and last.startswith(bytes([0x22]) + data[125:])


def test_escape_first_frame_above_4095_bytes(library):
    t = Transport(library, 64)
    data = payload(5000)
    t.send(data)
    assert t.tx() == bytes([0x10, 0, 0, 0, 0x13, 0x88]) + data[:58]


@pytest.mark.parametrize("frame", [
    bytes([0x08]) + bytes(11),                         # length nibble used in a frame longer than 8
    bytes([0x00, 11]) + bytes(10),                     # SF_DL too large for 12 bytes
    bytes([0x00, 5]) + bytes(14),                      # SF_DL too small for 16 bytes
    bytes([0x00, 9]) + bytes(11),                      # 13 is not a CAN FD length
    bytes([0x10, 40]) + bytes(62),                     # first frame announcing less than it can carry
    bytes([0x10, 0, 0, 0, 0x0F, 0xFF]) + bytes(58),    # escape sequence used for 4095
])
def test_malformed_fd_frames_are_ignored(library, frame):
    t = Transport(library, 64)
    t.rx(frame)
    assert t.take() is None and t.tx() is None


def test_short_middle_consecutive_frame_is_ignored(library):
    t = Transport(library, 64)
    data = payload(150)
    t.rx(bytes([0x10, 150]) + data[:62])
    t.tx()
    t.rx(bytes([0x21]) + data[62:93])                  # 32-byte frame in the middle
    t.rx(bytes([0x21]) + data[62:125])
    t.rx(bytes([0x22]) + data[125:] + bytes(31 - 25))
    assert t.take() == data


def test_invalid_tx_dl_rejected(library):
    for value in (0, 7, 9, 13, 63, 65):
        assert library.tp_init(value) == -1


def reference_layer(t, tx_dl):
    def now():
        return int(time.monotonic() * 1000) & 0xFFFFFFFF

    def rxfn(timeout):
        data = t.tx(now())
        if data is None:
            time.sleep(0.0005)
            return None
        return isotp.CanMessage(arbitration_id=0x7E8, data=data, is_fd=tx_dl > 8)

    def txfn(message):
        t.rx(message.data, now())

    address = isotp.Address(isotp.AddressingMode.Normal_11bits, txid=0x7E0, rxid=0x7E8)
    return isotp.TransportLayer(rxfn=rxfn, txfn=txfn, address=address, params={
        "tx_data_length": tx_dl, "can_fd": tx_dl > 8, "tx_padding": 0xAA, "max_frame_size": 16384,
        "blocksize": 8, "stmin": 0})


@pytest.mark.parametrize("tx_dl", FD_LENGTHS)
def test_transfers_both_ways_with_can_isotp(library, tx_dl):
    t = Transport(library, tx_dl)
    layer = reference_layer(t, tx_dl)
    layer.start()
    try:
        for size in sorted({1, 7, 8, tx_dl - 2, tx_dl - 1, tx_dl, 200, 4095, 4096, 6000}):
            data = payload(size)
            layer.send(data)                           # reference library -> this code
            deadline, got = time.monotonic() + 10, None
            while got is None and time.monotonic() < deadline:
                got = t.take()
                time.sleep(0.001)
            assert got == data, f"receive {size} bytes with TX_DL {tx_dl}"
            assert t.send(data) == 0                   # this code -> reference library
            assert layer.recv(block=True, timeout=10) == data, f"send {size} bytes with TX_DL {tx_dl}"
    finally:
        layer.stop()


def test_uds_over_can_fd(node):
    assert node.lib.node_set_tx_dl(64) == 0
    node.rx(bytes([0x03, 0x22, 0xF1, 0x90]))
    reply = node.tx()
    assert len(reply) == 24 and reply.startswith(bytes([0, 20, 0x62, 0xF1, 0x90]) + VIN)
