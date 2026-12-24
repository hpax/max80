#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Link odd-sized BSS payloads and check the word-only ROM DMA covers them."""
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
LLVM = ROOT.parent / "myriscv/tools/llvm/bin"


def main():
    subprocess.run(["make", "max80.ild"], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory(prefix="max80-dram-bss-") as directory:
        source = Path(directory) / "bss.s"
        obj = Path(directory) / "bss.o"
        elf = Path(directory) / "bss.elf"
        for size in range(1, 9):
            source.write_text(
                f'.section .dram.bss,"aw",@nobits\n'
                f".space {size}\n"
                '.section .dram.noinit,"aw",@nobits\n'
                ".balign 8\n"
                ".globl noinit_marker\nnoinit_marker:\n.space 4\n"
            )
            subprocess.run(
                [str(LLVM / "clang"), "--target=riscv32", "-march=rv32i",
                 "-mabi=ilp32", "-c", str(source), "-o", str(obj)], check=True,
            )
            subprocess.run(
                [str(LLVM / "ld.lld"), "-T", str(ROOT / "max80.ild"),
                 "--defsym=_NULL=0", "--defsym=_reset=0",
                 "--defsym=___reset=0", "--defsym=_irq=0",
                 "--defsym=IODEV_BASE=0",
                 str(obj), "-o", str(elf)], check=True,
            )
            output = subprocess.check_output(
                [str(LLVM / "llvm-nm"), "--defined-only", "--radix=d", str(elf)],
                text=True,
            )
            symbols = {}
            for line in output.splitlines():
                address, _, name = line.split()
                symbols[name] = int(address)
            start = symbols["__dram_bss_start"]
            end = symbols["__dram_bss_end"]
            length = symbols["__dram_bss_len"]
            marker = symbols["noinit_marker"] - start
            assert length == end - start
            memory = bytearray([0xa5]) * (marker + 4)
            memory[:length & ~3] = bytes(length & ~3)
            assert memory[:size] == bytes(size), f"uncleared tail: {size} bytes"
            assert not (start & 3 or end & 3), "unaligned BSS diagnostic bounds"
            assert memory[marker:marker + 4] == bytes([0xa5]) * 4, \
                "BSS DMA overwrites .dram.noinit"
    print("PASS: word DMA clears all BSS tail lengths without touching .dram.noinit")


if __name__ == "__main__":
    main()
