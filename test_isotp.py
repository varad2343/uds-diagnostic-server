"""Frame-level tests written from the ISO 15765-2 frame formats."""

VIN = b"MH12ENTC2026DEMO1"


def frame(*data, pad=0xAA):
    return bytes(data) + bytes([pad]) * (8 - len(data))


def test_single_frame_exchange(node):
    node.rx(frame(0x02, 0x3E, 0x00))
    assert node.tx() == frame(0x02, 0x7E, 0x00)
    assert node.tx() is None


def start_vin_read(node, now=0):
    node.rx(frame(0x03, 0x22, 0xF1, 0x90), now)
    first = node.tx(now)
    assert first == bytes([0x10, 20, 0x62, 0xF1, 0x90]) + VIN[:3]
    assert node.tx(now) is None                      # must wait for flow control


def test_segmented_response(node):
    start_vin_read(node)
    node.rx(frame(0x30, 0x00, 0x00))
    assert node.tx() == bytes([0x21]) + VIN[3:10]
    assert node.tx() == bytes([0x22]) + VIN[10:17]
    assert node.tx() is None


def test_block_size_and_separation_time(node):
    start_vin_read(node)
    node.rx(frame(0x30, 0x01, 0x14), now=10)         # one frame per block, 20 ms apart
    assert node.tx(10)[0] == 0x21
    assert node.tx(100) is None                      # waits for the next flow control
    node.rx(frame(0x30, 0x00, 0x14), now=100)
    assert node.tx(100)[0] == 0x22


def test_flow_control_timeout_aborts(node):
    start_vin_read(node)
    assert node.tx(1001) is None
    node.rx(frame(0x30, 0x00, 0x00), now=1002)
    assert node.tx(1002) is None


def test_wait_extends_the_timeout(node):
    start_vin_read(node)
    node.rx(frame(0x31, 0, 0), now=900)
    node.tx(1500)
    node.rx(frame(0x30, 0, 0), now=1500)
    assert node.tx(1500)[0] == 0x21


def segmented_write(node, sequence=(1, 2), gap=1):
    node.rx(frame(0x02, 0x10, 0x03))
    node.tx()
    payload = bytes([0x2E, 0xF1, 0x90]) + b"X" * 17
    node.rx(bytes([0x10, len(payload)]) + payload[:6])
    assert node.tx() == frame(0x30, 0x00, 0x00)
    node.rx(bytes([0x20 | sequence[0]]) + payload[6:13], now=gap)
    node.rx(bytes([0x20 | sequence[1]]) + payload[13:20], now=2 * gap)
    return node.tx(2 * gap)


def test_segmented_request_is_reassembled(node):
    assert segmented_write(node) == frame(0x03, 0x7F, 0x2E, 0x33)   # complete, but locked


def test_wrong_sequence_number_drops_the_message(node):
    assert segmented_write(node, sequence=(1, 3)) is None


def test_slow_consecutive_frame_drops_the_message(node):
    assert segmented_write(node, gap=1200) is None


def test_oversized_message_is_refused(node):
    node.rx(bytes([0x10, 0x00, 0x00, 0x01, 0x00, 0x00, 1, 2]))      # 65536 bytes announced
    assert node.tx() == frame(0x32, 0x00, 0x00)


def test_malformed_frames_are_ignored(node):
    for bad in (b"", b"\x00", b"\x07\x3e", b"\x21\x00", b"\x10\x02\x00\x00\x00\x00\x00\x00", b"\x40\x00"):
        node.rx(bad)
        assert node.tx() is None
