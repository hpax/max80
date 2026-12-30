#!/usr/bin/env python3
"""Exercise the real cache, FatFs and RV32 mutex hooks with host scheduling."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def implementation(path):
    return re.sub(r"^#include.*\n", "", path.read_text(), flags=re.M)


def main():
    fixture = (ROOT / "test/filesystem-host.c").read_text()
    fixture = fixture.replace("/* LIST_IMPLEMENTATION */",
                              implementation(ROOT / "list.h"))
    fixture = fixture.replace("/* CACHE_IMPLEMENTATION */",
                              implementation(ROOT / "diskcache.c"))
    fixture = fixture.replace("/* MUTEX_IMPLEMENTATION */",
                              implementation(ROOT / "fatfs.c"))
    with tempfile.TemporaryDirectory(prefix="max80-filesystem-") as directory:
        source, binary = Path(directory) / "test.c", Path(directory) / "test"
        source.write_text(fixture)
        (Path(directory) / "ioregs.h").write_text(
            "#define SYSCLOCK_DATETIME ((2026 - 1980) << 25 | 1 << 21 | 1 << 16)\n"
        )
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-pthread",
             "-Wall", "-Wextra", "-Werror", "-I" + directory,
             "-I" + str(ROOT / "fatfs/source"),
             str(source), str(ROOT / "fatfs/source/ff.c"),
             str(ROOT / "fatfs/source/ffsystem.c"),
             str(ROOT / "fatfs/source/ffunicode.c"), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=20)


if __name__ == "__main__":
    main()
