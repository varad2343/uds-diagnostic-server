"""Service tests. The tester side is the independent udsoncan and can-isotp libraries."""
import time

import isotp
import pytest
import udsoncan
from udsoncan.client import Client
from udsoncan.connections import PythonIsoTpConnection
from udsoncan.exceptions import NegativeResponseException

VIN = "MH12ENTC2026DEMO1"


def key(seed):
    x = int.from_bytes(seed, "big") ^ 0xA5A5A5A5
    return (((x << 7) | (x >> 25)) & 0xFFFFFFFF).to_bytes(4, "big")


@pytest.fixture
def client(node):
    start = time.monotonic()

    def now():
        return int((time.monotonic() - start) * 1000)

    def rxfn(timeout):
        data = node.tx(now())
        if data is None:
            time.sleep(min(timeout, 0.001))
            return None
        return isotp.CanMessage(arbitration_id=0x7E8, data=data)

    def txfn(message):
        node.rx(bytes(message.data), now())

    address = isotp.Address(isotp.AddressingMode.Normal_11bits, txid=0x7E0, rxid=0x7E8)
    layer = isotp.TransportLayer(rxfn=rxfn, txfn=txfn, address=address, params={"tx_padding": 0xAA})
    config = dict(udsoncan.configs.default_client_config)
    config["data_identifiers"] = {0xF190: udsoncan.AsciiCodec(17), 0xF187: udsoncan.AsciiCodec(11),
                                  0x0200: udsoncan.DidCodec("2s")}
    config["request_timeout"] = 2
    with Client(PythonIsoTpConnection(layer), config=config) as c:
        yield c


def refused(call, code):
    with pytest.raises(NegativeResponseException) as error:
        call()
    assert error.value.response.code == code


def unlock(client):
    client.change_session(3)
    seed = client.request_seed(1).service_data.seed
    client.send_key(2, key(seed))


def test_read_several_identifiers(client):
    values = client.read_data_by_identifier([0xF190, 0xF187]).service_data.values
    assert values == {0xF190: VIN, 0xF187: "ENTC-ECU-01"}


def test_services_need_the_extended_session(client):
    refused(lambda: client.request_seed(1), 0x7F)
    refused(lambda: client.write_data_by_identifier(0x0200, (b"ab",)), 0x7F)


def test_write_vin_needs_security(client):
    client.change_session(3)
    refused(lambda: client.write_data_by_identifier(0xF190, "A" * 17), 0x33)
    unlock(client)
    client.write_data_by_identifier(0xF190, "A" * 17)
    assert client.read_data_by_identifier(0xF190).service_data.values[0xF190] == "A" * 17


def test_session_change_locks_again(client):
    unlock(client)
    client.change_session(1)
    client.change_session(3)
    refused(lambda: client.start_routine(0x0203), 0x33)


def test_routine(client):
    unlock(client)
    refused(lambda: client.get_routine_result(0x0203), 0x24)
    client.start_routine(0x0203)
    assert client.get_routine_result(0x0203).service_data.routine_status_record == b"\x00"


def test_wrong_keys_lock_out(client):
    client.change_session(3)
    for code in (0x35, 0x35, 0x36):
        client.request_seed(1)
        refused(lambda: client.send_key(2, b"\x00\x00\x00\x00"), code)
    refused(lambda: client.request_seed(1), 0x37)


def test_key_without_seed(client):
    client.change_session(3)
    refused(lambda: client.send_key(2, b"\x00\x00\x00\x00"), 0x24)


def ask(node, now, *request):
    node.rx(bytes([len(request), *request]), now)
    reply = node.tx(now)
    return reply and reply[1:1 + reply[0]]


def test_session_times_out_unless_kept_alive(node):
    assert ask(node, 0, 0x10, 0x03)[0] == 0x50
    assert ask(node, 4000, 0x3E, 0x80) is None                      # keep-alive, no reply
    assert ask(node, 8000, 0x27, 0x01)[0] == 0x67
    assert ask(node, 13001, 0x27, 0x01) == bytes([0x7F, 0x27, 0x7F])


def test_lockout_expires(node):
    ask(node, 0, 0x10, 0x03)
    for _ in range(3):
        ask(node, 0, 0x27, 0x01)
        ask(node, 0, 0x27, 0x02, 0, 0, 0, 0)
    for now in range(4000, 10000, 4000):
        ask(node, now, 0x3E, 0x00)
    assert ask(node, 9999, 0x27, 0x01) == bytes([0x7F, 0x27, 0x37])
    assert ask(node, 10000, 0x27, 0x01)[0] == 0x67


@pytest.mark.parametrize("request_bytes,code", [
    ((0x11, 0x01), 0x11), ((0x10, 0x07), 0x12), ((0x10,), 0x13), ((0x22, 0xF1), 0x13),
    ((0x22, 0x12, 0x34), 0x31), ((0x3E, 0x01), 0x12),
])
def test_negative_responses(node, request_bytes, code):
    assert ask(node, 0, *request_bytes) == bytes([0x7F, request_bytes[0], code])
