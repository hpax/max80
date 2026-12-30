#!/usr/bin/env python3
"""Run actual ESP32/RV32 RPC code over a service-owned mock SPI link."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TEST = ROOT / "rv32/test"


def implementation(path):
    return re.sub(r"^#include.*\n", "", path.read_text(), flags=re.M)


def main():
    source = (TEST / "filesystem-host.c").read_text()
    for marker, path in (
        ("LIST", ROOT / "rv32/list.h"),
        ("CACHE", ROOT / "rv32/diskcache.c"),
        ("MUTEX", ROOT / "rv32/fatfs.c"),
    ):
        source = source.replace(f"/* {marker}_IMPLEMENTATION */",
                                implementation(path))
    source = source.replace("int main(void)", "static void filesystem_main(void)")
    source = source.replace("static bool fail_write;",
                            "static _Atomic bool fail_write;")
    fixture = (TEST / "rpc-host.c").read_text()
    server = implementation(ROOT / "rv32/rpc.c")
    server = re.sub(
        r"(static void dispatch\([^;]+?\)\n\{)",
        r"\1\n    observe_dispatch(req);", server, count=1,
    )
    fixture = fixture.replace("/* RV32_IMPLEMENTATION */", server)
    fixture = fixture.replace("/* ESP32_IMPLEMENTATION */",
                              implementation(ROOT / "esp32/max80/rpc.c"))
    http = (ROOT / "esp32/max80/httpd.c").read_text()
    handler = re.search(r"^static esp_err_t httpd_rpc\([^;]+?\)\n\{.*?^\}",
                        http, flags=re.M | re.S).group()
    fixture = fixture.replace("/* HTTP_IMPLEMENTATION */", handler)
    with tempfile.TemporaryDirectory(prefix="max80-rpc-") as directory:
        path, binary = Path(directory) / "test.c", Path(directory) / "test"
        path.write_text(source + "\n" + fixture)
        (Path(directory) / "ioregs.h").write_text(
            "#define SYSCLOCK_DATETIME ((2026 - 1980) << 25 | 1 << 21 | 1 << 16)\n"
        )
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-pthread",
             "-fno-pie", "-no-pie", "-Wall", "-Wextra", "-Werror",
             "-I" + directory, "-I" + str(ROOT / "common"),
             "-I" + str(ROOT / "rv32/fatfs/source"), str(path),
             *[str(ROOT / "rv32/fatfs/source" / name)
               for name in ("ff.c", "ffsystem.c", "ffunicode.c")],
             "-o", str(binary)], check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=30)


if __name__ == "__main__":
    main()
