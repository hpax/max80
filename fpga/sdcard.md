<!-- Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> -->

# MAX80 SD card controller

The controller uses SPI, with autonomous coherent SDRAM DMA for CMD18
(`READ_MULTIPLE_BLOCK`) and CMD25 (`WRITE_MULTIPLE_BLOCK`). Initialization,
card identification, and other commands use programmed I/O (PIO).

The register base is `SDCARD_BASE`, generated from `common/iodevs.conf`.
Offsets below are **byte offsets**, relative to that base. Registers are
32-bit little-endian CPU words; writes honor byte enables. Register names
in the tables are defined in `rv32/ioregs.h`.

The serial engine and DMA run on the 168 MHz SDRAM clock. CPU requests and
responses cross a held-payload request/acknowledgement mailbox. An MMIO
access stalls until accepted; an SD operation started by that access
usually continues after the access completes. Do not treat completion of
the START store as completion of the transfer.

## Clock and pins

SCLK idles low. MOSI is transmitted most-significant bit first and is stable
before the rising edge seen by the card. The FPGA **samples MISO while
launching falling SCLK**, and changes MOSI at that same FPGA edge.

The seven-bit divider field selects:

```
SCLK frequency = 168 MHz / (4 * (divider_field + 1))
```

| Firmware speed | Divider field | SDRAM cycles/bit | Actual SCLK |
| --- | ---: | ---: | ---: |
| `SD_50MHZ` | 0 | 4 | 42 MHz |
| `SD_25MHZ` | 1 | 8 | 21 MHz |
| `SD_20MHZ` | 2 | 12 | 14 MHz |
| `SD_SLOW` | 127 | 512 | 328.125 kHz |

Intermediate divisors are also supported. Change speed or chip select only
while idle. There can be low-SCLK gaps between transfers and while DMA
waits for memory; software need not keep the serial data pump running.

Card detect is active low. The three output pins are tri-stated when the
physical card-detect input is high. Card-detect and external IRQ status are
synchronized into the serial-engine domain.

## Register map

| Offset | Register | Read | Write |
| ---: | --- | --- | --- |
| `0x00` | `SDCARD_CTL` | Control, busy, IRQ status | Control, IRQ enable, CRC clear |
| `0x04` | `SDCARD_DMA_ADDR` | Configured buffer address | Full CPU SDRAM byte address |
| `0x08` | `SDCARD_DMA_ARG` | Configured command argument | CMD18/CMD25 argument |
| `0x0c` | `SDCARD_DMA_COUNT` | Configured block count | Number of 512-byte sectors |
| `0x10` | CRC read | Receive CRC7/CRC16 | Ignored |
| `0x14` | CRC write | Transmit CRC7/CRC16 | Ignored |
| `0x18` | `SDCARD_DMA_CTRL` | DMA status | START, direction, ABORT |
| `0x1c` | `SDCARD_DMA_DONE` | Completed sector count | Ignored |
| `0x20`-`0x3f` | PIO data | Previous receive latch; optionally start | Load transmit latch; optionally start |
| `0x60`-`0x7f` | PIO data/CRC-clear alias | As above, clearing receive CRCs | As above, clearing transmit CRCs |

Offsets `0x40`-`0x5f` are reserved. Reserved read bits return zero except
where a PIO data latch is explicitly selected. Reserved writes have no
effect. DMA configuration writes while the engine is busy are ignored.

### Control (`0x00`)

| Bits | Read | Write |
| --- | --- | --- |
| 6:0 | Divider field | Divider field, idle only |
| 7 | Chip select active | 1 asserts CS#, 0 deasserts it; idle only |
| 15:8 | IRQ enable mask | IRQ enable mask |
| 16 | Busy: PIO or DMA operation outstanding | Ignored |
| 21:17 | Zero | Ignored |
| 22 | Zero | Write 1 to clear receive CRC7 and CRC16, idle only |
| 23 | Zero | Write 1 to clear transmit CRC7 and CRC16, idle only |
| 31:24 | IRQ status | Ignored |

IRQ status and enable use the following bit numbers *within their byte*:

| Bit | Meaning |
| ---: | --- |
| 0 | READY: neither PIO nor DMA is active |
| 1 | Card present |
| 2 | External interrupt asserted |

The top-level MAX80 configuration implements only READY as an interrupt
source. IRQ is level-sensitive, not a completion pulse. It is suppressed
while a CPU mailbox transaction is pending. Mask the CPU interrupt while
idle/configuring PIO or DMA, otherwise READY causes an interrupt storm.

### DMA descriptor (`0x04`-`0x0c`)

`DMA_ADDR` is a full CPU address in `0x40000000`-`0x41ffffff`, not a physical
SDRAM offset. Any byte alignment is supported. First and last partial
words use byte enables, preserving neighboring bytes.

`DMA_COUNT` must be 1 through 65535. The entire buffer range
`[DMA_ADDR, DMA_ADDR + 512 * DMA_COUNT)` must be within SDRAM.
Descriptors outside these limits fail with error 8 without issuing a card
command or a memory transaction. TCM and other non-SDRAM addresses are not
DMA-accessible; the firmware driver uses a serialized SDRAM bounce buffer
for those callers.

`DMA_ARG` is sent unchanged in the command packet. Software supplies a
sector number for SDHC/SDXC cards, or a byte address for byte-addressed
cards. The engine does not infer card type or check the card's capacity.

### DMA command/status (`0x18`)

| Bits | Read | Write |
| --- | --- | --- |
| 0 | BUSY | START |
| 1 | Last requested direction: 1 write, 0 read | Direction accompanying START |
| 2 | DONE | ABORT |
| 7:3 | Zero | Ignored |
| 15:8 | Error code | Ignored |
| 31:16 | Zero | Ignored |

START is accepted only when the whole unit is idle. It latches the
descriptor and direction, clears DONE, error, and completed count, and
starts CMD18 or CMD25. Configure a suitable clock and assert CS# first.
New descriptor writes cannot alter an active transfer.

DONE remains set until the next accepted START or reset. It is **not**
write-one-to-clear: writing bit 2 requests ABORT. Status and completed-count
reads do not wait for DMA to finish.
The firmware calls the DONE status bit `SDCARD_DMA_COMPLETE`;
`SDCARD_DMA_DONE` names the completed-sector register at `0x1c`.

ABORT, removal, and timeout finish the current SPI byte and drain any
outstanding coherent memory transaction before reporting completion.
They do not withdraw a memory request that could still commit. Errors
deassert CS# when the operation finishes; reinitialize the card before
using it again.

| Error | Meaning |
| ---: | --- |
| 0 | Success |
| 1 | CMD18/CMD25 returned nonzero R1 |
| 2 | Unexpected read-data token |
| 3 | Read-data CRC16 error |
| 4 | Write-data response rejected or malformed |
| 5 | Timeout |
| 6 | Card removed |
| 7 | Software ABORT |
| 8 | Invalid DMA descriptor/range |
| 9 | CMD12 returned nonzero R1 |

The watchdog defaults to approximately one second without progress:
`timeout_ticks * 256 / 168000000` seconds, with `timeout_ticks = 655360`.
Data progress renews it; repeated empty response/token polls and busy
polls do not. Completion can be delayed by an outstanding memory operation:
the controller cannot safely recover from a memory system which never
completes its accepted transaction.

`DMA_DONE` counts complete sectors, not bytes. A read sector is counted only
after its memory writes have committed and its received CRC is valid. A
write sector is counted only after an accepted data response and busy
release. An error can leave data beyond this count partly overwritten;
ignore those sectors. A later stop error can accompany a full completed
count, so inspect the error field as well.

### DMA sequencing and coherence

The engine generates command CRC7 and each block's CRC16. Reads wait for
`0xfe` tokens. On the final block, CMD12 is sent concurrently with data
bytes 508-511 and the two CRC bytes. The engine then consumes the CMD12
stuff byte, R1, and R1b busy interval.

Writes use `0xfc` before each block, check the data-response token, and
wait for busy release. After the last block, `0xfd` stops the stream.
Busy is allowed to begin after eight idle bytes. A rejected write block
is recovered with CMD12 rather than a normal stop token. Read token and
CRC errors also terminate with CMD12 where possible.

DMA uses standard port 3 of the existing coherent SDRAM arbiter at the
lowest refresh priority. It snoops the CPU data cache and participates in
instruction-cache write notifications. CPU traffic required to complete a
blocked probe continues to use the arbiter's existing drain/retry path.

A typical software transaction is:

1. Serialize ownership of the card, and mask its CPU interrupt.
2. Ensure idle, configure the descriptor and command argument, and fence
   preceding memory writes before START.
3. Write START plus direction. The acknowledged START store followed by a
   fence establishes ordering before unmasking the CPU interrupt. A driver
   can also read active/completed status before relying on READY; it was
   already high while idle.
4. Arm the completion interrupt and block on a semaphore. The interrupt
   handler masks the level interrupt before signaling the semaphore.
5. After completion, fence memory accesses, then inspect DONE, error, and
   completed count before consuming or reusing the buffer.

Do not modify, free, or read an in-progress DMA buffer from another thread.
Coherence avoids stale cache contents; it does not provide ownership or
transactional sector updates.

## Programmed I/O

PIO data and CRC accesses wait for the unit to become idle. DMA control,
descriptor reads, and unit-status accesses remain available while busy.
PIO reads return the *previous* receive latch before starting any requested
new transfer; they are not synchronous SPI exchange calls.

The transmit latch shifts left, filling with ones. A passive write can
preload it; the next active read or write starts shifting. Partial writes
only replace the enabled bytes. The receive latch retains the most recent
32 received bits across transfers.

Construct a PIO byte offset as:

```
0x20 | endian | length | clear_crc_alias | byte_lane
```

| Field | Values |
| --- | --- |
| `endian` | `0x00`: little-endian CPU byte order; `0x10`: SPI/big-endian order |
| `length` | `0x00`: passive; `0x04`: 8 bits; `0x08`: 16 bits; `0x0c`: 32 bits |
| `clear_crc_alias` | `0x00`: preserve CRC; `0x40`: clear CRC before the new transfer |
| `byte_lane` | `0`-`3`: normal CPU byte lane |

In little-endian mode, CPU byte lane 0 supplies the first transmitted byte.
In big-endian mode, lane 3 supplies it. Reception is right-aligned in the
SPI-order shift register; the little-endian view reverses its four bytes.
The `sd_readb/h/l()` and `sd_writeb/h/l()` helpers handle lane selection.

CRC registers have CRC7 plus its final one bit in bits 7:0, zero in bits
15:8, and CRC16 in bits 31:16. Default polynomials are CRC7 `0x09` and CRC16
`0x1021`, with zero initial state. All transmitted/received PIO bits
participate until their corresponding CRCs are cleared. Feeding a block
and its received two-byte CRC through the receive CRC16 leaves zero on
success. DMA manages its own CRC boundaries; PIO CRC values after DMA are
not a per-sector DMA result.
