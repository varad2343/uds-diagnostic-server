"""Builds the C server as a shared library and gives tests access to it."""
import ctypes
import os
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent


@pytest.fixture(scope="session")
def library():
    gcc = os.environ.get("CC") or shutil.which("gcc")
    assert gcc, "gcc not found: add it to PATH or set CC"
    (ROOT / "build").mkdir(exist_ok=True)
    out = ROOT / "build" / ("node.dll" if os.name == "nt" else "node.so")
    flags = ["-static-libgcc"] if os.name == "nt" else ["-fPIC"]
    subprocess.run([gcc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-shared", *flags,
                    "-Isrc", "src/isotp.c", "src/uds.c", "src/node.c", "test_harness.c", "-o", str(out)], cwd=ROOT, check=True)
    lib = ctypes.CDLL(str(out))
    lib.node_init.argtypes = [ctypes.c_uint32]
    lib.node_rx.argtypes = [ctypes.c_char_p, ctypes.c_uint8, ctypes.c_uint32]
    lib.node_tx.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
    lib.node_set_tx_dl.argtypes = [ctypes.c_uint8]
    lib.tp_init.argtypes = [ctypes.c_uint8]
    lib.tp_send.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
    lib.tp_rx.argtypes = [ctypes.c_char_p, ctypes.c_uint8, ctypes.c_uint32]
    lib.tp_tx.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
    lib.tp_take.argtypes = [ctypes.c_char_p]
    lib.tp_take.restype = ctypes.c_uint32
    return lib


class Node:
    def __init__(self, lib):
        self.lib = lib
        lib.node_init(1234)

    def rx(self, data, now=0):
        self.lib.node_rx(bytes(data), len(data), now)

    def tx(self, now=0):
        frame = ctypes.create_string_buffer(64)
        n = self.lib.node_tx(frame, now)
        return frame.raw[:n] if n else None


@pytest.fixture
def node(library):
    return Node(library)
