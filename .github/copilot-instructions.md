
# MAX80 repository instructions

## Copyright headers

For this tree, including other clones, do not add per-file copyright headers
for H. Peter Anvin: the global `LICENSE` file already covers these files.
This repository-specific rule overrides any general preference to add those
headers to new or significantly modified files. Existing notices need not be
removed.

## Build and validation

Run commands from the repository root unless noted. The build uses GNU Make,
Perl generators, a locally built GNU cross-toolchain, Arduino CLI, and Intel
Quartus Lite for the Cyclone IV E EP4CE15F17C8.

Build artifacts that `make` can regenerate do not need to be preserved.
Running `make` for any appropriate target in this repository is always permitted.

```sh
make -j16                         # All firmware, FPGA revisions, and .fw images
make -j16 v2                      # Prerequisite firmware, then FPGA revision v2
make -j16 prefpga                 # Common files, ESP32, tools, and RV32; no Quartus
make -j16 common tools rv32 goal=all  # RV32 and its prerequisites; no ESP32/FPGA
make -j16 common esp32 goal=all    # ESP32 and its prerequisites
```

The root Makefile orders `common` before both firmware builds, `tools` before
`rv32`, and both firmware builds before `fpga`. Prefer these root entry points
for complete builds: invoking a subdirectory directly does not prepare all
cross-directory prerequisites or root `version.h`/`version.vh`.

The RV32 compiler prefix is `tools/gnu/bin/riscv32-unknown-elf-`; ABC ROM assembly
uses `tools/gnu/bin/z80-none-elf-`. `tools/Makefile` builds binutils, GCC, newlib,
and its required autotools versions. Its `gnu.src` target can initialize or
update submodules to pinned revisions and remove the installed local
toolchain; inspect submodule changes before invoking it. Preserve the ordered
build sequence in `tools/riscvbuild.sh` rather than parallelizing its stages.

ESP32 compilation goes through `esp32/arduino-wrapper`, which reads
`esp32/max80/properties.txt` and supplies build/output paths and the
`esp32:esp32:esp32s2usb` board selection. Keep this wrapper rather than invoking
Arduino CLI with default options. `ARDUINO_CLI` overrides the CLI executable.
Quartus executables must be on `PATH`; `QU` overrides their `quartus` prefix.

For a single C translation unit, after preparing its prerequisites:

```sh
make -C rv32 console.o            # Compile just this object
make -C rv32 console.s            # Inspect compiler-generated assembly
make -C rv32 console.i            # Inspect preprocessed source
```

The initial MyRISCV firmware port builds but is not yet hardware-tested.
To validate the FPGA alone using the existing firmware images:

```sh
make version
make -C fpga -j16 output/v2.sof
make -C fpga/simulation check-cpu-bus
```

The TCM is initialized from `rv32/sram.bin` via `fpga/mif/sram.mif`.
After rebuilding the firmware, `make -C fpga output/v2.sof` regenerates the MIF
and runs `quartus_cdb --update_mif` followed by assembly, without repeating
synthesis or fitting. The first build after RTL changes still needs both.
Keep the MIF listed as `MIF_FILE` in `fpga/max80.qsf`: `qsfdeps.pl` treats it
as an assembly dependency, not a synthesis dependency.

The focused bus test uses Questa (`vlib`, `vlog`, `vsim`) and covers I/O writes,
wait states, SDRAM handshakes, and instruction-cache write notifications.
`BUILD_DIR` selects its out-of-tree simulation library. Build board revisions
sequentially because Quartus uses a shared project database.

For the existing clock/top-level simulation, use Quartus NativeLink with the
configured Questa Intel FPGA simulator and the `testclk` testbench from
`fpga/simulation/testclk.sv`. `fpga/common.qsf` selects it and a 1 ms run.
This is a clock/top-level simulation, not an assertion-based test suite.
On-board startup diagnostics live in `rv32/system.c`; inspect console output
for SDRAM checksum, clearing, and jump checks. `rv32/test/main.c` contains
additional hardware diagnostics, but the test-image overlay in `max80.ld` is
disabled; do not present `make test` or `make testimg.bin` as a working runner.

Programming commands operate on real hardware:

```sh
make program-v2                  # Transient FPGA programming over JTAG
make flash-v2                    # Persistent FPGA flash programming over JTAG
make upload MAX80_IP=max80.local # Upload fpga/output/max80.fw over HTTP
make upload PORT=/dev/ttyACM0     # Combined update via tools/flashmax.pl
make upload-esp PORT=/dev/ttyACM0 # ESP32-only Arduino upload
```

Use the matching board revision (`v1` or `v2`); `JTAG_CABLE` selects a JTAG
cable. Do not use programming/upload targets as routine build validation.

## Architecture

MAX80 couples an ABC80/ABC800 bus interface to three cooperating components:

- `fpga/max80.sv` integrates MyRISCV, its internal 16K TCM and default 4K
  instruction/data caches, the SDRAM controller, ABC bus/DMA interface, and
  peripherals. Revision-specific Quartus settings,
  pins, and timing constraints select the hardware configuration; `bypass`
  is a separate update-support FPGA image.
- `rv32` is the bare-metal firmware with an initial, untested MyRISCV port.
  Reset and IRQ assembly, the preprocessed linker script, and section attributes
  establish the memory
  layout. `max80.c` runs an IRQ-driven loop handling configuration changes,
  RTC work, and ABC disk I/O. ABC ROMs are assembled and linked into the image.
- `esp32/max80/max80.ino` initializes the ESP32-S2 Arduino/FreeRTOS side:
  configuration, FPGA service, networking, HTTP UI, and firmware updates.
  `main.cpp` customizes Arduino startup to set USB IDs before USB initialization.

`SDRAM_SIZE` is 32 MiB, selected for parts availability rather than payload
requirements. SDRAM capacity is effectively free for both static and heap
allocations. Optimize code and data size to avoid excessive cache footprint,
not to conserve SDRAM capacity.

The ABC80 UFD-DOS source, derived from disassembly, is
`rv32/roms/asmsrc/abc80/ufddos80.asm`. The PUN80 driver sources are
`rv32/roms/asmsrc/abc80/print*.asm` and `print*.inc`. The separate `abc80sim`
project has a behavioral disk controller reference in `disk.c`.

The ESP32 is the upstream side of the link and the FPGA/RV32 side is downstream.
`common/esplink.h` defines the shared SDRAM header, ring descriptors, time
sync, configuration buffers, and interrupt bits. The implementations span
`esp32/max80/esplink.c`, `rv32/esp.c`, and `fpga/esp.sv`; changes to the shared
layout or signalling must agree across them.

`fpga/myriscv.qsf` lists the MyRISCV RTL and device-specific primitives.
The sources come from the root `myriscv` submodule. MyRISCV demultiplexes TCM,
cached memory, and I/O internally. `fpga/cpu_bus.sv` adapts its `bus_if` memory
and I/O ports to MAX80's scalar peripherals and SDRAM port.
MyRISCV's `wrq` is independent of `wbe`; read byte enables are undefined.
Mask them off on reads, and acknowledge zero-byte writes without issuing reads.
The memory bridge uses the synchronous 3:1 SDRAM/CPU clock ratio, tracks
in-flight writes with `busy`, and delivers CPU/DMA/ROM write notifications to
the instruction cache. ROM DMA uses a lowest-priority standard `dram_port`,
not a separate streaming port. Standard transactions leave enough time to
deliver every invalidation; do not reintroduce a faster write path without
lossless notification buffering and backpressure. VJTAG has been removed.

ABC addresses lead their strobes by at least 100 ns. Predecode address-dependent
outputs before the strobe, and keep the memory-strobe synchronizer and DRAM
return path in the SDRAM domain: XMEMFL# to valid data has an approximately
200 ns budget, including an already-running lower-priority DRAM transaction.
`make -C fpga/simulation check` covers 3/6 MHz ABC reads under DMA and refresh
contention as well as the CPU bus and ROM DMA adapters.

DMA coherency is enabled on MyRISCV's `dma` probe port. `fpga/dram_snoop.sv`
runs the probe and SDRAM transaction in parallel, returns cache data on a read
hit, and completes DMA only after both operations finish. It retains the
selected DMA request while allowing CPU traffic needed by a blocked probe to
drain, then retries the SDRAM operation to avoid stale reads or overwritten
writes. Keep the preparation hint asserted until DMA commits, preserve byte
enables and instruction-cache write notifications, and do not acknowledge DMA
writes at transaction start. `mem.busy` and `io.busy` must cover uncompleted
external operations for `FENCE`. `make -C fpga/simulation check-dma-snoop`
tests the arbiter against delayed responses and the actual data cache.
Both arbiters share `dram_priority` and `dram_request_mux` in `sdram.sv`.
Coherent ownership is one-hot; its extra state retains DMA until completion
and permits CPU drain/retry, rather than implementing a second priority policy.
Idle payload capture and response staging are independent of acceptance and
completion enables. Only committed transactions may consume these staged data.
Physical DMA starts from the held probe payload, not the live priority mux;
CPU traffic bypasses that register stage.
Request/prepare control is registered in the CPU domain; return control is
sampled before SDRAM captures the held result. The scoped SDC exceptions give
request payloads four SDRAM periods and response payloads two. Keep the first
control samplers single-cycle and preserve these windows when retiming; the
snoop test checks them at all three synchronous 3:1 clock phases.

RV32 produces `sram.bin`, `dram.bin`, and `dram.hex`; the SRAM image initializes
the 16K MyRISCV TCM. `TCM_INIT_FILE` is a pathname parameter: Quartus uses
MIF/Intel HEX through `ram_init_file` so updates survive fitting; other tools
use `$readmemh` format, with the simulator's `+tcm_init=` override preserved.
Do not replace the Quartus attribute with `$readmemh`, which loses the
external MIF reference needed for firmware-only updates.
The ROM-copy engine loads SDRAM from flash.
`fpga/Makefile` and `tools/mkfwimage.pl` combine FPGA revision images, RV32 data,
and ESP32 application/boot/partition data into compressed `.fw` chunk streams.
`common/fwimg.h`, `common/boardinfo.h`, and `common/matchver.*` define shared
format and board/version matching contracts used by update consumers.

## Cross-component conventions

- Edit `common/iodevs.conf` for device addresses, memory constants, IRQ order,
  and edge/level definitions. `common/iodevs.pl` generates `common/iodevs.h`,
  `common/irqtable.h`, `common/ioconst.sv` and `common/iodevs.vh`; do not independently edit their
  generated definitions. `rv32/ioregs.h` and `ioregsa.pl` supply register symbols.
- Edit `common/sysvars.vars` for configuration/status names, types, and defaults.
  `make -C common` generates `sysvars_gen.c` and `sysvars_gen.h` for both
  processors. Names become C identifiers such as `config_abc_io_hd_enable`.
  Keep firmware consumers and HTML form names aligned with these shared keys.
  ESP32's `src/common` is a build-created symlink to the shared sources.
- For the existing RV32 firmware, preserve SRAM/SDRAM placement using
  `rv32/sections.h` and `max80.ld`.
  IRQ handlers use `IRQHANDLER(device,index)` and SRAM hot sections; constants
  needed there use `hotstr()`/`__string_hot`. The ESP link header must remain
  first in SDRAM at `0x40000000`. Review linker assertions and the `.map` file
  when changing memory placement.
- Preserve the MyRISCV-specific IRQ and atomic helpers in `rv32/irq.h` and
  `rv32/atomic.h`, rather than assuming generic RISC-V semantics. Preserve
  `riscv-opts.mk` ABI/layout flags, including short enums and short `wchar_t`.
  Shared link structures contain target pointers and `size_t`; keep their
  target layouts compatible. `common/esplink.h` is data-structures-only.
- `common/compiler.h` provides shared C/C++ linkage and attribute helpers.
  Use explicit `!!x` when converting non-Boolean values to `bool` in C.
- The web UI is plain HTML/CSS/JavaScript embedded by `www.c` from
  `esp32/max80/data/www.zip`. Edit `esp32/www`, not the archive; the ESP32 build
  packages it. Configuration/status and language data use `key=value` text,
  not JSON. Follow the existing `<x-inc>` includes, `x-box` checkbox behavior,
  and selector-based translations in `www/lang/en` and `www/lang/sv`.
- Root `version.mk`, `version.h`, and `version.vh` derive from Git history.
  Generated outputs include some tracked binaries and headers; regenerate
  from their source inputs rather than hand-editing them.
