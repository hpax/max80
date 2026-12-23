#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Check RV32 IPv6 zero expansion without changing its permissive syntax."""
import ctypes
import os
from pathlib import Path
import socket
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def main():
    with tempfile.TemporaryDirectory(prefix="max80-ipaddr-") as directory:
        library = Path(directory) / "ipaddr.so"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
             "-fno-strict-aliasing", "-fwrapv", "-shared", "-fPIC",
             "-Dinet_pton=rv32_inet_pton", "-Dinet_ntop=rv32_inet_ntop",
             "-I" + str(ROOT / "common"), str(ROOT / "rv32/ipaddr.c"),
             "-o", str(library)], check=True,
        )
        implementation = ctypes.CDLL(str(library))
        parse = implementation.rv32_inet_pton
        parse.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p]
        parse.restype = ctypes.c_int
        count = 0

        def check(text, expected):
            nonlocal count
            storage = (ctypes.c_ubyte * 32)(*([0xa5] * 32))
            destination = ctypes.addressof(storage) + 8
            assert parse(socket.AF_INET6, text.encode(), destination) == 1, text
            actual = bytes(storage[8:24])
            assert actual == expected, (text, actual.hex(), expected.hex())
            assert bytes(storage[:8]) == bytes(storage[24:]) == b"\xa5" * 8
            count += 1

        words = [0x2001, 0xdb8, 0x1234, 0xabcd,
                 0x4567, 0x89ab, 0xcdef, 0x1357]
        for size in (8, 6):
            for first in range(size):
                for length in range(1, size - first + 1):
                    end = first + length
                    prefix = ":".join(f"{v:x}" for v in words[:first])
                    suffix = ":".join(f"{v:x}" for v in words[end:size])
                    text = prefix + "::" + suffix
                    values = words[:first] + [0] * length + words[end:size]
                    expected = b"".join(v.to_bytes(2, "big") for v in values)
                    if size == 6:
                        if suffix:
                            text += ":"
                        text += "192.000.002.001"
                        expected += bytes((192, 0, 2, 1))
                    check(text, expected)

        for text, canonical in (
            ("::1", "::1"),
            ("2001:db8::1", "2001:db8::1"),
            ("::ffff:192.000.002.001", "::ffff:192.0.2.1"),
            ("192.000.002.001", "::ffff:192.0.2.1"),
            ("00002001:00000db8::00000001", "2001:db8::1"),
            ("0000:0001:0002:0003:0004:0005:0006:0007",
             "0:1:2:3:4:5:6:7"),
        ):
            check(text, socket.inet_pton(socket.AF_INET6, canonical))
    print(f"PASS: {count} IPv6 expansion, IPv4-tail and leading-zero cases")


if __name__ == "__main__":
    main()
