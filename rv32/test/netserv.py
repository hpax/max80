#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Exercise the actual TCP state machine and ABC register implementation."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TEST = Path(__file__).resolve().parent


def main():
    devices = (ROOT / "rv32/abcio.h").read_text()
    devices = devices[devices.index("struct abc_dev {"):
                      devices.index("\n};", devices.index("struct abc_dev {")) + 3]
    for name, source in (
        ("tcp", ROOT / "esp32/max80/netserv.c"),
        ("abc", ROOT / "rv32/abcnetserv.c"),
        ("config", ROOT / "rv32/config.c"),
    ):
        fixture = (TEST / f"netserv-{name}-host.c").read_text()
        code = re.sub(r"^#include.*\n", "", source.read_text(), flags=re.M)
        if name == "config":
            marshall = (ROOT / "esp32/max80/sysvars_marshall.c").read_text()
            code = re.sub(r"^#include.*\n", "", marshall, flags=re.M) + code
        fixture = fixture.replace("/* DEVICE_STRUCTURE */", devices)
        fixture = fixture.replace("/* IMPLEMENTATION */", code)
        with tempfile.TemporaryDirectory(prefix="max80-netserv-") as directory:
            build = Path(directory)
            src, binary = build / "test.c", build / "test"
            src.write_text(fixture)
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
                 "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "common"),
                 str(src), "-o", str(binary)], check=True,
            )
            subprocess.run([str(binary)], check=True, timeout=20)


if __name__ == "__main__":
    main()
