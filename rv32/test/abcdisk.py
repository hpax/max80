#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Exercise disk restart interleavings with the actual ABC IRQ and disk code."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main():
    disk = (ROOT / "abcdisk.c").read_text()
    header = (ROOT / "abcio.h").read_text()
    bus = (ROOT / "abcio.c").read_text()
    fixture = (ROOT / "test/abcdisk-host.c").read_text()
    devices = header[header.index("struct abc_dev {"):
                     header.index("/*\n * The _ versions")]
    helpers = header[header.index("static inline void _abc_set_inp_data"):
                     header.index("static inline bool is_abc800")]
    structures = disk[disk.index("enum drive_flags {"):
                      disk.index("enum controller_types {")]
    functions = []
    for name in (
        "cur_buf", "disk_setup_io", "disk_start_command", "disk_set_error",
        "disk_reset_state", "abcdisk_callback_out_inp", "disk_request_reset",
        "abcdisk_callback_restart", "abcdisk_callback_rst", "do_next_command",
        "abcdisk_io_poll",
    ):
        match = re.search(
            rf"^(?:[^\n]*\b{name}\([^)]*\)"
            rf"|static ABC_CALLBACK\({name}\))\n\{{.*?^\}}",
            disk, re.M | re.S,
        )
        if not match:
            raise RuntimeError(f"Cannot find {name}")
        functions.append(match.group())
    masks = re.search(r"^#define IDLE_CALLBACK_MASK.*$", disk, re.M).group()
    bus = re.sub(r"^#include.*\n", "", bus, flags=re.M)
    bus = bus[:bus.index("/*\n * This can be called")]
    fixture = fixture.replace("/* DEVICE_STRUCTURE */", devices)
    fixture = fixture.replace("/* DEVICE_HELPERS */", helpers)
    fixture = fixture.replace("/* DISK_STRUCTURE */", structures + masks)
    fixture = fixture.replace("/* IMPLEMENTATION */",
                              "\n".join([bus, *functions]))
    with tempfile.TemporaryDirectory(prefix="max80-abcdisk-") as directory:
        source, binary = Path(directory) / "test.c", Path(directory) / "test"
        source.write_text(fixture)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
             "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
             str(source), "-o", str(binary)], check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    main()
