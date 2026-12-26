#!/usr/bin/env python3
"""Exercise the actual PUN80 callbacks and selection-dependent USB IRQs."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TEST = Path(__file__).resolve().parent


def main():
    devices = (ROOT / "rv32/abcio.h").read_text()
    start = devices.index("struct abc_dev {")
    devices = devices[start:devices.index("\n};", start) + 3]
    registers = (ROOT / "rv32/ioregs.h").read_text()
    registers = registers[registers.index("/* n = 0...7 */"):
                          registers.index("#define CON_DATA")]
    code = re.sub(r"^#include.*\n", "",
                  (ROOT / "rv32/abcpun80.c").read_text(), flags=re.M)
    fixture = (TEST / "pun80-host.c").read_text()
    fixture = fixture.replace("/* DEVICE_STRUCTURE */", devices)
    fixture = fixture.replace("/* TTY_REGISTERS */", registers)
    fixture = fixture.replace("/* IMPLEMENTATION */", code)
    with tempfile.TemporaryDirectory(prefix="max80-pun80-") as directory:
        build = Path(directory)
        src, binary = build / "test.c", build / "test"
        src.write_text(fixture)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
             "-Wall", "-Wextra", "-Werror", str(src), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=20)


if __name__ == "__main__":
    main()
