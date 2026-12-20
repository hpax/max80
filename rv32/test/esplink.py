#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Run both real ring implementations with a service-owned mock SPI link."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TEST = Path(__file__).resolve().parent


def function(source, name):
    match = re.search(r"^[^\n]*\b" + name + r"\([^;]*?\)\n\{.*?^\}",
                      source, re.M | re.S)
    if not match:
        raise RuntimeError(f"Cannot find {name}")
    return match.group()


def main():
    service = (ROOT / "esp32/max80/fpgasvc.c").read_text()
    ring = (ROOT / "esp32/max80/esplink.c").read_text()
    rv32 = (ROOT / "rv32/esp.c").read_text()
    fpga = (ROOT / "esp32/max80/fpga.h").read_text()
    definitions = "\n".join(
        line for line in fpga.splitlines()
        if line.startswith(("#define FPGA_CMD_", "#define ELQUEUE_",
                            "#define ELWAIT_"))
    )
    requests = service[service.index("struct fpga_request {"):
                       service.index("static void ARDUINO_ISR_ATTR fpga_interrupt")]
    transfer = service[service.index("struct fpga_iov_request {"):
                       service.index("esp_err_t fpga_io_write(")]
    rv32_ring = rv32[rv32.index("static size_t esp_rb_read_direct"):
                     rv32.index("enum esp_request_type {")]
    sources = [
        definitions, (TEST / "esplink-host.h").read_text(), requests, transfer,
        re.sub(r"^#include.*\n", "", ring, flags=re.M), rv32_ring,
        (TEST / "esplink-host.c").read_text(),
    ]
    with tempfile.TemporaryDirectory(prefix="max80-esplink-") as directory:
        build = Path(directory)
        fixture = build / "esplink.c"
        binary = build / "esplink"
        fixture.write_text("\n".join(sources))
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-pthread",
             "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "common"),
             str(fixture), "-o", str(binary)], check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=15)


if __name__ == "__main__":
    main()
