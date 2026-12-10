# NV15 bus, memory and firmware

[Overview](nvidia-nv15.md) · [Display](nvidia-nv15-display.md) · [PFIFO](nvidia-nv15-pfifo.md) · [PGRAPH](nvidia-nv15-pgraph.md) · [2D](nvidia-nv15-2d.md) · [Celsius](nvidia-nv15-celsius.md) · [Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

This chapter covers the parts of the NV15 that sit between the host and the
drawing engines: PCI configuration space, AGP and the Intel 440BX graphics
aperture, the two memory BARs, instance memory, and the always-present
control blocks. It also covers the board's option ROM: its tables, the init
scripts it runs, what power-on self test (POST) does, and the INT 10h and
VBE services it installs. Read it first. The display hardware (CRTC, PLLs,
DAC, cursor, overlay) is in the [display chapter](nvidia-nv15-display.md),
command submission in [PFIFO](nvidia-nv15-pfifo.md), and drawing in
[PGRAPH](nvidia-nv15-pgraph.md), [2D](nvidia-nv15-2d.md) and
[Celsius](nvidia-nv15-celsius.md). The board's TV encoder and video-in
chips are out of scope.

Notation follows the other NV15 pages: `PCI 44h` is a byte offset in the
GPU's configuration space, `440BX PCI B0h` one in the host bridge's, `MMIO
100200h` a byte offset in BAR0, `VRAM 168000h` a byte offset in local
memory and `PRAMIN 1000h` a byte offset in instance memory. `CR38` and
`SR01` are VGA CRTC and sequencer indices. R is read, W write, RW
read/write, W1C write one to clear. A reset value of "?" is unknown. A
value marked "(e)" is the emulator profile's value and has not been read
from an NV15. A value marked "(NV10)" was measured on a GeForce 256.

## Board

| Interface | ASUS AGP-V7700/32M TVR |
| --- | --- |
| PCI identity | NVIDIA `10DE:0150`, ASUS subsystem `1043:4016`, revision `A3h`, VGA class `030000h`, INTA |
| Local memory | 32 MiB DDR |
| BAR0, `PCI 10h` | 16 MiB non-prefetchable, 32-bit MMIO |
| BAR1, `PCI 14h` | 128 MiB prefetchable, 32-bit framebuffer aperture |
| Expansion ROM, `PCI 30h` | 64 KiB aperture, enable at bit 0. The 44,032-byte ASUS 2.15.01.13 image has a zero byte checksum and a PCIR record at `0980h`. |
| Legacy decode | VGA I/O `03B0h–03DFh`, VGA memory at `A0000h–BFFFFh` as selected by VGA state, option ROM at `C0000h` |
| Emulated profile | `nv15_asus_v7700_tvr`, ROM at `roms/video/nvidia/nv15/asus-v7700-tvr.rom` |

ROM SHA-256 is `a2bd9eebe3d96e1ced0817f707b30fecf3def03f5989bd0de03f23893da88604`.
[ASUS board manual](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v7700/v7700-103.pdf) · [Board ROM dump](https://vccollection.ru/?page_id=7965)

## Concepts

```text
 +------------------------------ host -------------------------------+
 | CPU: configuration cycles through 0CF8h/0CFCh, memory and I/O     |
 | 440BX: system RAM; AGP aperture at APBASE -> GART -> RAM pages    |
 +-------+--------------------------------------------------^--------+
         | config, BAR0, BAR1, ROM, VGA ports and memory    | DMA
         v                                                  |
 +------------------------------ NV15 ----------------------+--------+
 | PCI config 00h-FFh, mirrored at MMIO 1800h-18FFh                  |
 | BAR0  16 MiB of registers: PMC, PBUS, PFIFO, PTIMER, PFB, ...     |
 |       PRAMIN window at MMIO 700000h -> top of VRAM, reversed      |
 | BAR1  128 MiB window onto VRAM, through the PFB tile regions      |
 | ROM   64 KiB: the EEPROM, or its VRAM shadow when PCI 50h bit 0=1 |
 | VGA   ports 3B0h-3DFh, memory A0000h-BFFFFh, RMA ports 3D0h-3D3h  |
 | DMA   engines read VRAM directly and system RAM by bus address    |
 +-------------------------------------------------------------------+
```

The CPU reaches the card in four ways. PCI configuration cycles identify it
and place its windows. BAR0 holds every engine's registers. BAR1 is a
linear window onto local video memory (VRAM). Real-mode firmware, which
cannot address BAR0 above 1 MiB, uses the RMA window: VGA I/O ports through
which it reads and writes any BAR0 register or VRAM. In the other
direction the GPU is a bus master: its DMA engines fetch command buffers,
textures and vertices from system memory and write notifiers there. AGP is
PCI with a faster data path; the host bridge's aperture lets the GPU see
scattered system RAM pages as one contiguous range.

| Term | Meaning |
| --- | --- |
| PMC | Master control, `MMIO 000000h`: chip identity, interrupt summary, engine enables. |
| PBUS | Bus interface, `MMIO 001000h`: PCI configuration mirror, bus interrupts, ROM shadow control. |
| PTIMER | Timer, `MMIO 009000h`: a 56-bit time counter and an alarm interrupt. |
| PFB | Memory interface, `MMIO 100000h`: VRAM configuration, refresh, tile regions. |
| PEXTDEV | Straps, `MMIO 101000h` (envytools calls the block PSTRAPS). A strap is a board-wired configuration bit sampled at reset. |
| PROM | ROM window, `MMIO 300000h`: the option ROM EEPROM through BAR0. |
| PRAMIN | Instance memory window, `MMIO 700000h`: 1 MiB at the top of VRAM, addressed in reverse. RAMIN is the memory behind it. An instance is a 16-byte block of it; instance number = PRAMIN offset / 16. |
| USER | PFIFO submission windows, `MMIO 800000h`. |
| RMA | Real-mode access: CRTC index `38h` plus ports `3D0h–3D3h`, a window onto BAR0 and VRAM. |
| NVPLL, MPLL, VPLL | Core, memory and pixel clock synthesizers at `MMIO 680500h`, `680504h`, `680508h` ([display chapter](nvidia-nv15-display.md)). NVPLL clocks PTIMER. |
| Tile region | A VRAM range in which PFB stores 256-byte blocks in a bank-interleaved order. |
| Partition | One slice of the memory bus; CFG0's width field gives the number of partition bits used by tiling. |
| BMP | The NVIDIA BIOS table in pre-GeForce4 ROMs, found by the signature `FF 7F 'N' 'V' 00`. Later ROMs use BIT instead; this ROM has no BIT. |
| Init script | A byte-coded register program in the ROM that POST interprets. |
| Aperture, GART | The 440BX's AGP window in physical address space and its page table in system RAM. |

## PCI configuration space

The GPU answers configuration cycles as function 0. All registers are
little-endian. Offsets `00h–3Fh` follow the PCI header layout; `40h–5Fh`
are NVIDIA registers; `44h` and `60h` hold capabilities. The whole space
is mirrored at `MMIO 1800h–18FFh`: `MMIO 1800h + n` is `PCI n`. Use the
mirror for registers that configuration writes may not reach (`PCI 50h`).
Mirror writes reach the configuration registers: NVIDIA's drivers (45.23,
71.84, 71.89, Windows 98 and XP) write COMMAND, the latency timer,
AGP_COMMAND and `PCI 50h` through `MMIO 1804h`, `180Ch`, `184Ch` and
`1850h` (most also the ROM BAR through `1830h`), and never access `PCI
40h`, `50h` or `54h` by configuration cycles.

### Header and NVIDIA registers

| Offset | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `00h` | VENDOR_ID | R | `10DEh` | NVIDIA. |
| `02h` | DEVICE_ID | R | `0150h` | Bits 1:0 come from strap bits 13:12 ([straps](#pextdev-straps)). |
| `04h` | COMMAND | RW | ? (e `0003h`) | Bit 0 I/O: the VGA ports. Bit 1 memory: BAR0, BAR1, the ROM BAR and VGA memory. Bit 2 bus master: set it before PFIFO or PGRAPH DMA touches system memory; NVIDIA's AGP reset clears and restores it through `MMIO 1804h` ([bring-up](#driver-bring-up-of-the-bus-and-engines)). Bits 3–9 have their standard PCI meanings (special cycles, memory write and invalidate, VGA palette snoop, parity, stepping, SERR#, fast back-to-back); a measured NV10 leaves them clear. |
| `06h` | STATUS | R, W1C | `02B0h` (NV10) | Bit 4 capability list, bit 5 66 MHz capable, bit 7 fast back-to-back capable, bits 10:9 DEVSEL timing 1 (medium). Bits 8 and 11–15 are the standard PCI error flags. |
| `08h` | REVISION_ID | R | `A3h` | Matches PMC BOOT_0 bits 7:0. |
| `09h` | PROG_IF | R | `00h` | |
| `0Ah` | SUBCLASS | R | `00h` | VGA-compatible. |
| `0Bh` | CLASS | R | `03h` | Display controller. |
| `0Ch` | CACHE_LINE_SIZE | RW | ? | Standard. |
| `0Dh` | LATENCY_TIMER | RW | ? | Standard. A DWORD write of `0000F800h` to `MMIO 180Ch` sets it to `F8h`; NVIDIA's drivers write exactly that. |
| `0Eh` | HEADER_TYPE | R | `00h` | Type 0, one function. |
| `0Fh` | BIST | R | `00h` | No built-in self test. |
| `10h` | BAR0 | RW | `00000000h` | Bits 31:24 base. Bits 23:4 read 0, so the window is 16 MiB. Bit 3 = 0 non-prefetchable, bits 2:1 = 0 32-bit, bit 0 = 0 memory. |
| `14h` | BAR1 | RW | `00000008h` | Bits 31:27 base. Bits 26:4 read 0, so the window is 128 MiB. Bit 3 = 1 prefetchable, 32-bit memory. |
| `18h–27h` | BAR2–BAR5 | R | `0` | Not present. |
| `28h` | CARDBUS_CIS | R | `0` | |
| `2Ch` | SUBSYSTEM_VENDOR_ID | R | `1043h` | When strap bit 1 is set the chip loads `2Ch–2Fh` from ROM offset `54h` at reset. Otherwise it reads 0 and the system BIOS writes `PCI 40h`. |
| `2Eh` | SUBSYSTEM_ID | R | `4016h` | See `2Ch`. |
| `30h` | ROM_ADDRESS | RW | ? (e `000C0001h`) | Bit 0 enable; decoding also needs COMMAND bit 1. Bits 31:16 base; bits 15:1 read 0, so the window is 64 KiB. It reads the EEPROM or the VRAM shadow, as `PCI 50h` selects. NVIDIA's 45.23 and 71.89 drivers write `0` to `MMIO 1830h` during start-up, turning the window off. |
| `34h` | CAP_PTR | R | `60h` | Power management first. |
| `3Ch` | INTERRUPT_LINE | RW | ? | Written by the system BIOS. |
| `3Dh` | INTERRUPT_PIN | R | `01h` | INTA#. |
| `3Eh` | MIN_GNT | R | `05h` (NV10) | 5 × 250 ns. NVIDIA's drivers use neither `3Eh` nor `3Fh`. |
| `3Fh` | MAX_LAT | R | `01h` (NV10) | 1 × 250 ns. |
| `40h` | SUBSYSTEM_ID_WR | RW | ? | Writable alias of `2Ch`: bits 15:0 vendor, 31:16 subsystem. |
| `44h–4Fh` | AGP capability | — | — | [AGP capability](#agp-capability). |
| `50h` | ROM_SHADOW_ENABLE | RW | ? | Bit 0 = 0: the ROM BAR and PROM read the EEPROM, and video output is off. Bit 0 = 1: the ROM BAR reads the shadow copy at PRAMIN 0, the EEPROM is disabled and PROM returns garbage. Configuration writes may not reach it; write `MMIO 1850h`. |
| `54h` | VGA_ENABLE | RW | ? | Bit 0 = 1 enables legacy VGA I/O and memory decoding; 0 disables it. The BAR0 aliases of the VGA registers keep working. NVIDIA's drivers (71.84 for Windows 98, 71.89 for XP) set bit 0 by read-modify-write through `MMIO 1854h` at start-up and on resume. |
| `60h–67h` | PM capability | — | — | [Power management capability](#power-management-capability). |

Registers that NVIDIA added after the header are 32-bit little-endian
words. A ROM image starts with `55h AAh`; the system BIOS copies it to
`C0000h` and calls its entry point (see [Firmware](#firmware)).

### Capability list

```text
 PCI 34h = 60h
     |
     v
 +-------------------------+      +------------------------------+
 | 60h  PM   ID 01h        |      | 44h  AGP  ID 02h, AGP 2.0    |
 |      next 44h ----------+----->|      next 00h (end of list)  |
 |      PMC 0001h, PMCSR   |      |      status 48h, command 4Ch |
 +-------------------------+      +------------------------------+
```

The order is fixed: power management at `60h`, then AGP at `44h`, then the
end of the list.

### Power management capability

| Offset | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `60h` | CAP_ID | R | `01h` | Power management. |
| `61h` | NEXT_PTR | R | `44h` | AGP capability. |
| `62h` | PMC | R | `0001h` (NV10) | Bits 2:0 version = 1 (PCI PM 1.0). Bit 3 PME clock, bit 5 device-specific init, bits 8:6 aux current, bit 9 D1, bit 10 D2, bits 15:11 PME from D0, D1, D2, D3hot, D3cold: all 0. Only D0 and D3hot exist. |
| `64h` | PMCSR | RW | `0000h` (NV10) | Bits 1:0 power state, 0 = D0, 3 = D3hot. Bit 3 no soft reset, bit 8 PME enable, bits 12:9 data select, bits 14:13 data scale, bit 15 PME status; all 0 on a measured NV10. Mirror `MMIO 1864h`. D3hot leaves BAR0 decoding, so the mirror brings the chip back. |
| `66h` | PMCSR_BSE | R | `00h` | Bridge extensions; not a bridge. |
| `67h` | DATA | R | `00h` | No power data. |

### AGP capability

| Offset | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `44h` | CAP_ID | R | `02h` | AGP. |
| `45h` | NEXT_PTR | R | `00h` | End of list. |
| `46h` | VERSION | R | `20h` | Bits 7:4 major 2, bits 3:0 minor 0: AGP 2.0. |
| `47h` | — | R | `00h` | Reserved. |
| `48h` | AGP_STATUS | R | `1F000017h` (NV10) | Bit 0 1x, bit 1 2x, bit 2 4x, bit 4 FW (fast writes), bit 5 64BIT (addresses above 4 GiB) = 0, bit 9 SBA (sideband addressing) = 0, bits 31:24 RQ = `1Fh`, the maximum queued requests minus one (32). |
| `4Ch` | AGP_COMMAND | RW | ? | Bits 2:0 rate: exactly one bit, also set in the bridge. Bit 4 FW enable. Bit 5 64BIT enable. Bit 8 AGP enable: the master may issue AGP transactions. Bit 9 SBA enable. Bits 31:24 RQ_DEPTH: requests the master may queue, at most the bridge's RQ. Mirror `MMIO 184Ch`. |

An `AGP_COMMAND` whose low word is `0102h` enables AGP at 2x. Strap bits
9, 10 and 11 can disable 4x, SBA and fast writes. A disabled feature must
not be enabled in `AGP_COMMAND`. NVIDIA's drivers expect AGP_STATUS to
follow these straps: when SBA is requested but missing, the 45.23 XP
driver clears strap bit 10 with the override set, re-reads `MMIO 1848h`
and fails if bit 9 is still clear.

On a 440BX, NVIDIA's drivers write `0` to `PCI 4Ch`, `00000002h` then
`00000102h` to `440BX PCI A8h`, and `1F000102h` (RQ `1Fh`, AGP on, 2x, no
SBA, no fast writes) to `PCI 4Ch`. Their AGP reset writes `1F000002h`,
then `1F000102h`, to `MMIO 184Ch`.

### Placing the BARs

A BAR's size is found by writing all ones to it and reading back which
address bits stuck at zero.

```text
 software                                     NV15 config space
 --------                                     -----------------
 COMMAND (04h) &= ~3: stop decoding --------> I/O and memory off
 write FFFFFFFFh to 10h, read --------------> FF000000h: 16 MiB, memory
 write FFFFFFFFh to 14h, read --------------> F8000008h: 128 MiB, prefetch
 write FFFFF800h to 30h, read --------------> FFFF0000h: 64 KiB ROM
 write aligned bases to 10h, 14h, 30h ------> windows placed
 restore COMMAND, set bit 2 for DMA --------> decode and bus master on
```

Worked example: BAR0 at `E0000000h` and BAR1 at `D8000000h` (each aligned
to its size) put register `MMIO 9400h` at physical `E0009400h` and
`VRAM 168000h` at `D8168000h`. To map the ROM at `E1000000h`, write
`E1000001h` to `PCI 30h`; the ROM header then reads `55h AAh` at
`E1000000h`.

## AGP and the 440BX aperture

The reference system is an Intel 440BX. Its AGP port runs at 1x or 2x;
the NV15 can do 4x and fast writes, which the 440BX cannot. The bridge
claims an aperture, a naturally aligned range of physical addresses of
4–256 MiB. Each 4 KiB page of the aperture is redirected through the
graphics address remapping table (GART), an array of 32-bit entries in
system RAM. The translation applies to CPU accesses and to accesses from
PCI and AGP masters alike, so a page reached through the aperture is the
same physical page for the CPU and the GPU. The 440BX caches entries in
its graphics translation lookaside buffer (GTLB).

The GPU does not know about the aperture. A DMA object whose target is
system memory (PCI or AGP) holds bus addresses; when such an address lies
inside the aperture, the bridge translates it. DMA objects are described
in the [PFIFO chapter](nvidia-nv15-pfifo.md). The bridge aperture maps
system memory; GPU BAR1 maps local VRAM.

```text
 aperture address A (from the CPU, or a GPU DMA)
      | a = A - APBASE                           (A inside the aperture)
      v
 GART entry = DWORD at ATTBASE + 4 * (a >> 12)
      | bits 31:12 = backing page
      v
 physical address = entry[31:12] | a[11:0]
```

```text
 31                                        12 11                    0
+--------------------------------------------+-----------------------+
| physical page address bits 31:12           | flags                 |
+--------------------------------------------+-----------------------+
```

The datasheet calls entries valid or invalid. An aperture access that
hits an invalid entry sets ERRSTS bit 8 and, if `440BX PCI 90h` (ERRCMD)
bit 5 is set, asserts SERR#. The datasheet does not say which flag bits
make an entry valid or where such an access goes. Linux's 440BX driver
writes `page | 17h` to every entry: it points unused entries at a scratch
page rather than leaving them invalid, so it never depends on the valid
bit. Software that does the same works whatever the flag layout is.

NVIDIA's drivers leave the GART to the operating system's GART driver
(Intel's VGARTD on Windows 98, agp440.sys on XP, which writes `page |
1`). NVIDIA's 45.23 XP driver also has its own 440BX path, unused on these
systems: it writes `07h` to ERRSTS byte `92h`, then ATTBASE, sets AGPCTRL
bit 7 and NBXCFG bit 9 by read-modify-write, and flushes the GTLB by
clearing and setting AGPCTRL bit 7.

### 440BX registers

These are in the host bridge's own configuration space (bus 0, device 0).

| Offset | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `10h` | APBASE | RW, R | `00000008h` | Aperture base. Bits 31:28 RW. Bits 27:22 RW or forced to 0 by APSIZE. Bits 21:4 read 0 (4 MiB minimum). Bit 3 = 1 prefetchable. |
| `50h` | NBXCFG | RW | ? | Bit 9: aperture access global enable. Until it is 1 no port (CPU, PCI or AGP) can use the aperture; set it after the table is built. Bit 10: 1 stops PCI masters from using the aperture. Both are in byte `51h` (bits 1 and 2). |
| `91h` | ERRSTS | R, W1C | `0000h` | 16 bits at `91h–92h`. Bit 8 AIGATT: an aperture access hit an invalid GART entry. Bit 9 invalid AGP non-snoopable read. Bit 10 AGP access outside the aperture. Writing `07h` to byte `92h` clears all three. |
| `A0h` | ACAPID | R | `00100002h` | AGP capability ID 02h, next 0, AGP 1.0. |
| `A4h` | AGPSTAT | R | `1F000203h` | RQ 31:24 = `1Fh` (32 requests), SBA bit 9 = 1, rates bit 0 1x and bit 1 2x. |
| `A8h` | AGPCMD | RW | `00000000h` | Bit 9 SBA enable. Bit 8 AGP enable; set the other AGP fields first. Bits 1:0 rate: `01b` 1x, `10b` 2x. Bits 31:10 reserved. |
| `B0h` | AGPCTRL | RW | `00000000h` | Bit 7 GTLB enable. Clearing it disables the GTLB and flushes it. Bit 13 AGPRSE: retire posted aperture writes before CPU-to-AGP cycles. Bit 15 AGPDCD (ordering of snooped writes and AGP reads; only 0/0 and 1/1 with bit 13 are legal). Bits 31:16, 14, 12:8 and 6:0 reserved. |
| `B4h` | APSIZE | RW | `00h` | Bits 5:0: `3Fh` 4 MiB, `3Eh` 8 MiB, `3Ch` 16 MiB, `38h` 32 MiB, `30h` 64 MiB, `20h` 128 MiB, `00h` 256 MiB. A 1 makes the matching APBASE bit 27:22 writable. |
| `B8h` | ATTBASE | RW | `00000000h` | Bits 31:12 physical base of the GART; 4 KiB aligned. May change while the aperture is in use. |

A table needs `aperture size / 4096` entries: 16,384 entries (64 KiB) for
a 64 MiB aperture. After changing entries, flush the GTLB by writing
`AGPCTRL = 00002200h` then `00002280h`, as Linux does: bit 7 off
flushes, bit 7 on re-enables, and AGPRSE (bit 13) stays set. The values
also set bit 9, which is reserved on the 440BX; Linux uses the same
values for the 440LX and 440GX. The Windows GART drivers write `00h`, then
`80h`, and NVIDIA's own 440BX code changes only bit 7.

### Choosing the AGP mode

The command is the intersection of what the bridge and the card report.

```text
 bridge AGPSTAT  1F000203h   RQ 32, SBA, 2x, 1x
 card AGP_STATUS 1F000017h   RQ 32, FW, 4x, 2x, 1x
 common                      RQ 32 (minimum), no SBA, no FW, 2x, 1x
 highest rate                2x
 command         1F000102h   RQ 1Fh, AGP enable (bit 8), 2x (bit 1)
```

Write the same command to the bridge (`440BX PCI A8h`, which uses only
bits 9:8 and 1:0) and to the card (`PCI 4Ch` or `MMIO 184Ch`). Linux writes it to every
AGP device in PCI order, bridge first.

### Worked example: one aperture page

APBASE = `E8000000h`, APSIZE = `30h` (64 MiB), ATTBASE = `00100000h`. The
GPU reads bus address `E8012345h`:

1. `a = E8012345h − E8000000h = 00012345h`; page index `12h`.
2. Entry address `00100000h + 4 × 12h = 00100048h`, which holds `03A45017h`.
3. Physical address `03A45000h | 345h = 03A45345h`.

## BAR0 register space

BAR0 is 16 MiB. Its registers are 32-bit and should be accessed with
aligned 32-bit reads and writes. The aliases of the VGA ports are byte
registers. PROM and PRAMIN are memory windows rather than registers.

| MMIO range | Block | PMC_ENABLE bit | PMC_INTR bit | Documented in |
| --- | --- | --- | --- | --- |
| `000000h–000FFFh` | PMC, master control | — | — | [PMC](#pmc-master-control) |
| `001000h–001FFFh` | PBUS, including the PCI mirror at `1800h–18FFh` | — | 28 | [PBUS](#pbus-bus-interface) |
| `002000h–003FFFh` | PFIFO | 8 | 8 | [PFIFO](nvidia-nv15-pfifo.md) |
| `005000h–005FFFh` | Unknown (envytools HOST_DIAG) | — | — | Not documented |
| `007000h–007FFFh` | PRMA, RMA registers | — | — | [RMA window](#rma-window) |
| `008000h–008FFFh` | PVIDEO, video overlay | 28 | 16 | [Display](nvidia-nv15-display.md) |
| `009000h–009FFFh` | PTIMER | 16 | 20 | [PTIMER](#ptimer-timer) |
| `00A000h–00AFFFh` | PCOUNTER, performance counters | — | — | Not documented |
| `0A0000h–0BFFFFh` | PRMVGA, VGA memory window | — | — | [Display](nvidia-nv15-display.md) |
| `0C0000h–0C1FFFh` | PRMVIO; `0C03C0h–0C03CFh` are ports `3C0h–3CFh` | — | — | [Display](nvidia-nv15-display.md) |
| `100000h–100FFFh` | PFB, memory interface | 20 | — | [PFB](#pfb-memory-interface) |
| `101000h–101FFFh` | PEXTDEV, straps | 20 | — | [Straps](#pextdev-straps) |
| `200000h–200FFFh` | PMEDIA, MediaPort to external video chips | 4 | 4 | [Interrupts](#interrupts); the rest out of scope |
| `300000h–30FFFFh` | PROM, ROM window | — | — | [PROM](#prom-rom-window) |
| `400000h–40FFFFh` | PGRAPH | 12 | 12 | [PGRAPH](nvidia-nv15-pgraph.md) |
| `600000h–600FFFh` | PCRTC | 24 | 24 | [Display](nvidia-nv15-display.md) |
| `601000h–601FFFh` | PRMCIO; `6013B0h–6013DFh` are ports `3B0h–3DFh` | — | — | [Display](nvidia-nv15-display.md) |
| `680000h–680FFFh` | PRAMDAC: PLLs, DAC, cursor position | — | — | [Display](nvidia-nv15-display.md) |
| `681000h–681FFFh` | PRMDIO; `6813C6h–6813C9h` are ports `3C6h–3C9h` | — | — | [Display](nvidia-nv15-display.md) |
| `700000h–7FFFFFh` | PRAMIN, instance memory | — | — | [PRAMIN](#pramin-and-the-vram-address-rule) |
| `800000h–9FFFFFh` | USER, 32 channel windows | 8 | — | [PFIFO](nvidia-nv15-pfifo.md) |

The NV15 has one CRTC. The second-head ranges (`602000h`, `682000h`) of
later chips are not present. PFIFO's channel windows are at `800000h +
10000h × channel`, 32 channels, with eight subchannels at stride `2000h`.
In DMA mode a channel's PUT is at window `+40h`, GET at `+44h` and REF at
`+48h`; the [PFIFO chapter](nvidia-nv15-pfifo.md) has the details.

## BAR1 linear aperture

BAR1 is a 128 MiB prefetchable window. On pre-G80 chips without
TurboCache, which includes NV15, a BAR1 offset is a VRAM address; before
NV30 the BAR is never smaller than VRAM. With 32 MiB installed, offsets `0–1FFFFFFh` reach all
of VRAM. The behaviour above the installed size is not documented (see
[Open hardware checks](#open-hardware-checks)).

Accesses through BAR1 pass through the PFB tile regions: an offset inside
an enabled region reaches the bank-interleaved location, so software sees
a linear surface (see [Tile regions](#tile-regions)). Scanout uses the
same regions, and so does the `A0000h` window in an extended mode. PGRAPH has its own copy of the descriptors at `MMIO
400B00h–400B7Ch` ([PGRAPH chapter](nvidia-nv15-pgraph.md)). The top 1 MiB
of VRAM holds instance memory; BAR1 sees it in physical order, which is
the reverse of PRAMIN order.

## PRAMIN and the VRAM address rule

PRAMIN (`MMIO 700000h–7FFFFFh`) is a 1 MiB window onto RAMIN, the
instance memory at the end of VRAM. PFIFO and PGRAPH find their tables and
objects in RAMIN by instance offset, so the driver builds them through
this window. RAMIN grows downward from the end of VRAM: consecutive blocks
of PRAMIN map to descending VRAM blocks, and the bytes inside a block keep
their order.

```text
 PRAMIN offset n, block size B, VRAM size S (S - B aligned to B)

 VRAM address = (S - B) - (n - n mod B) + n mod B
              = n XOR (S - B)                when S is a power of two

 32 MiB, B = 16:   n XOR 01FFFFF0h
     PRAMIN 00000h-0000Fh  ->  VRAM 1FFFFF0h-1FFFFFFh
     PRAMIN 00010h-0001Fh  ->  VRAM 1FFFFE0h-1FFFFEFh
     PRAMIN 17810h         ->  VRAM 1FE87E0h  (= 32 MiB - 17820h)
 64 MiB, B = 16:   n XOR 03FFFFF0h
```

The emulator uses B = 16, matching the 16-byte instance unit. Bochs'
GeForce model uses B = 64. Software that touches RAMIN only through PRAMIN
cannot tell the difference; software that also uses BAR1 or VRAM DMA on
the same bytes can. NVIDIA's drivers (45.23, 71.84, 71.89, XP inbox) are
of the first kind: none of their BAR1 accesses reaches a byte they use
through PRAMIN, so they work with either size. The block size is an
[open hardware check](#open-hardware-checks).

The POST code copies the ROM image into the first 64 KiB of RAMIN (see
[What POST does](#what-post-does)), which is why nouveau reserves
`PRAMIN 0–FFFFh` and places its own tables above it. `MMIO 100214h`
(PRAMIN_WR_PROT) blocks non-PRAMIN writes to the top of VRAM, which is
where instance memory lives; NVIDIA's resource managers turn it on over
their instance memory. The frame buffer DMA object they give a client
ends below it (limit `1FCFFFFh` on a 32 MiB card, under 3.68 to 71.89 and
Linux 71.86), so client drawing never reaches the range.

## PMC: master control

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `000000h` | BOOT_0 | R | `015000A3h` (e) | Chip identity; layout below. |
| `000004h` | BOOT_1 | — | — | The endian switch exists from NV1A on. NV15 is always little-endian. |
| `000100h` | INTR | R; bit 31 RW | ? | Pending interrupts, one bit per source; table below. Bits 30:0 are read-only summaries; bit 31 is the software interrupt, set and cleared by writing it. |
| `000140h` | INTR_EN | RW | ? | Bit 0 HARDWARE: INTA follows any of INTR bits 30:0. Bit 1 SOFTWARE: INTA follows INTR bit 31. NVIDIA's drivers write only `0` and `1`, and never use INTR bit 31 or INTR_LN. |
| `000160h` | INTR_LN | R | — | Bit 0 reads 0 while INTA is asserted and 1 otherwise. |
| `000200h` | ENABLE | RW | ? | One enable bit per block; table below. |

```text
 31     29 28                      20 19      16 15            8 7            0
+---------+--------------------------+----------+---------------+--------------+
| FOUNDRY |         CHIPSET          |DEVICE_ID |       0       |   STEPPING   |
+---------+--------------------------+----------+---------------+--------------+
      0              015h                 0             00h             A3h
```

| Bits | Field | Meaning |
| --- | --- | --- |
| 7:0 | STEPPING | `A3h`, the PCI revision. |
| 19:16 | DEVICE_ID | Low bits of the PCI device ID on NV10–G92 parts. |
| 28:20 | CHIPSET | `015h`: NV15. |
| 31:29 | FOUNDRY | 0 TSMC, 1 UMC, 2 IBM. |

A driver decodes `chipset = (BOOT_0 >> 20) & 1FFh` when `BOOT_0 &
1F000000h` is non-zero. nouveau treats chipsets `10h`, `15h`, `16h` and
`1Ah` as the NV10 family.

### Interrupts

| INTR bit | Source | Acknowledge at |
| --- | --- | --- |
| 4 | PMEDIA | `MMIO 200100h` (W1C), enabled by `200140h`. NVIDIA's 45.23 media port code acknowledges bits 0, 4, 8 and 12 there. |
| 8 | PFIFO | `MMIO 2100h` ([PFIFO](nvidia-nv15-pfifo.md)). |
| 12 | PGRAPH | `MMIO 400100h` ([PGRAPH](nvidia-nv15-pgraph.md)). |
| 16 | PVIDEO | `MMIO 8100h` ([Display](nvidia-nv15-display.md)). |
| 20 | PTIMER | `MMIO 9100h` ([PTIMER](#ptimer-timer)). |
| 24 | PCRTC | `MMIO 600100h` ([Display](nvidia-nv15-display.md)). |
| 28 | PBUS | `MMIO 1100h` ([PBUS](#pbus-bus-interface)). |
| 31 | SOFTWARE | Write 0 to `MMIO 100h` bit 31. |

A hardware bit is 1 while its block has an interrupt that is pending and
enabled in the block's own enable register. It clears when the block's
interrupt is acknowledged. PMC routes the combined result to INTA.

```text
 block status & block enable       PMC_INTR (100h)
 PMEDIA  200100h & 200140h ------> bit 4  --+
 PFIFO   2100h   & 2140h   ------> bit 8  --+
 PGRAPH  400100h & 400140h ------> bit 12 --+
 PVIDEO  8100h   & 8140h   ------> bit 16 --+-- any, & INTR_EN bit 0 --+
 PTIMER  9100h   & 9140h   ------> bit 20 --+                          +--> INTA
 PCRTC   600100h & 600140h ------> bit 24 --+                          |
 PBUS    1100h   & 1140h   ------> bit 28 --+                          |
 software                  ------> bit 31 ----- & INTR_EN bit 1 -------+
```

### Engine enables

Each `ENABLE` bit enables (1) or disables (0) a block. Disabling a block
generally removes it from MMIO space and resets it to its default state,
so a 1→0→1 pulse is the reset for PFIFO and PGRAPH. NVIDIA's drivers
write `FFFFFFFFh` after their AGP reset; ForceWare 71.89 and the XP inbox
driver later pulse bit 12 alone (`FFFFEFFFh`) and bits 8 and 16 together
(`FFFEFEFFh`).

| Bit | Block | Notes |
| --- | --- | --- |
| 0 | Unknown | Reported to relate to I2C; nouveau sets it before using the I2C buses. |
| 4 | PMEDIA | |
| 8 | PFIFO | Clearing it resets PFIFO; drivers pulse it. |
| 12 | PGRAPH | Clearing it resets PGRAPH; drivers pulse it. |
| 16 | PTIMER | Gates the alarm and its interrupt. |
| 20 | PFB | Memory interface; envytools says PEXTDEV also depends on it. |
| 24 | PCRTC | |
| 28 | PVIDEO | Clearing it resets the overlay. |

## PBUS: bus interface

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `001080h` | ? | RW | ? | Written by POST from the memory table: `0` for SDR entries, `07070707h` or `04040404h` for DDR entries. Function unknown. |
| `001084h` | DEBUG_1 | RW | ? | POST writes `00005748h`. Its documented field (bit 28, heads tied) exists only on two-head chips. Other fields unknown. |
| `001088h`, `00108Ch` | ? | RW | ? | POST writes `000011F0h` and `000000D1h`. Function unknown. NVIDIA's drivers read `1084h`, `1088h` and `108Ch` and write them back changed: from a zero read they write `0` or `20h`, `1`, and `50h` or `F0h`. 29.57 calls `108Ch` PbusDebug3: it saves it on entering L3 and restores it on resume (`mcPowerSavePLLs`, `mcPowerRestorePLLs`). |
| `0010B0h–0010BCh`, `0010CCh` | ? | RW | ? | POST writes `0`, `2000h`, `0`, `0` and `0`. Function unknown. |
| `0010C4h`, `0010C8h` | ? | RW | ? | Written from the memory table (for example `58956666h` and `0777FFF0h`). Function unknown. |
| `0010E0h` | ? | RW | ? | POST writes `80800080h`. Function unknown. |
| `0010BCh`, `0010D4h` | ? | RW | ? | 29.57's `dacAdjustCRTC_PH` (the Philips TV encoder) reads both and writes them back changed; it tests `10D4h` bit 26. Function unknown. |
| `0010F0h` | PWM | RW | ? | Panel backlight PWM (29.57 `dacSetFlatPanelBrightness`, `dacSetPWMController`): bit 31 on, bits 30:16 the period in ticks, bits 14:0 the duty. |
| `001310h` | ? | RW | ? | envytools: HWSQ FLAG_0 from NV17. 29.57 sets and clears bits 19:16 of it on resume from L3 and L7, on mobile chips only (`mcPowerResumeFromL3`, `mcPowerResumeFromL7`). On NV10 and NV15 71.84 and 71.89 read it (0) around standby and never write it; 3.68, 5.32 and 6.50 do not touch it (traced, nvdrv `drv-pbus-1310`). |
| `001588h` | ? | RW | ? | envytools: CLOCK_GATING_2 from NV17 (PGRAPH bits 1:0, PCRTC 9:8, PCRTC2 11:10, PVIDEO 13:12). 29.57 reaches it (`mcPowerChipTarget_NV10`, `nvHalVideoFree_NV10`) only on NV17 and later. |
| `001100h` | INTR | W1C | ? | Bit 0 BUS_ERROR (cause unknown), bit 4 GPIO 0 rising edge, bit 8 GPIO 0 falling edge. Any pending, enabled bit raises PMC bit 28. |
| `001104h` | INTR_GPIO | W1C | ? | nouveau's NV10 GPIO code reads per-line edge bits here: bits 15:0 one group of lines, bits 31:16 the other. |
| `001140h` | INTR_EN | RW | ? | Same bits as INTR. nouveau writes `111h`. |
| `001144h` | INTR_GPIO_EN | RW | ? | Enables for `001104h`. |
| `001200h` | ROM_TIMINGS | RW | ? | Bits 5:0 and 7:6, meaning unknown: EEPROM access timing. |
| `001800h–0018FFh` | PCI mirror | as PCI | as PCI | `MMIO 1800h + n` is `PCI n`. For example `180Ch` is cache line and latency, `184Ch` AGP_COMMAND, `1850h` ROM_SHADOW_ENABLE, `1864h` PMCSR. |

The GPIO pins themselves are PCRTC registers `MMIO 600818h`, `60081Ch` and
`600850h` ([display chapter](nvidia-nv15-display.md)).

nouveau's PBUS handler reads `INTR & INTR_EN`, acknowledges bit 0 by
writing `1` and bits 4 and 8 by writing `110h` to `MMIO 1100h`, and masks
anything else in `INTR_EN`. At start it writes `FFFFFFFFh` to `MMIO 1100h`
and `111h` to `MMIO 1140h`. NVIDIA's Windows drivers never enable PBUS
interrupts: 45.23 and 71.89 leave `1100h` and `1140h` alone, and 71.84
writes `1140h = 0` when it turns interrupts off. Linux 71.86 has code that
sets `1140h` bits 4 and 8 and acknowledges `1100h` bits 0, 4, 8 and 16
(`nv008394rm`, `nv008348rm`, `nv002136rm`); which chips run it is not
settled. The same driver reads `1104h & 1144h` in its PBUS service and,
when any bit is set, writes `03FF03FFh` to `1104h` (`nv008381rm`); it sets
or clears `1144h` bit 9 or 25 for one GPIO line (`nv008349rm_0`).

## PTIMER: timer

PTIMER counts at a rate derived from the core clock (NVPLL) and raises an
interrupt when the count reaches an alarm value. Notifiers record its time
([PGRAPH chapter](nvidia-nv15-pgraph.md)).

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `009100h` | INTR | W1C | ? | Bit 0 ALARM. Set when the alarm matches, even if masked. |
| `009140h` | INTR_EN | RW | ? | Bit 0 routes ALARM to PMC_INTR bit 20. |
| `009200h` | CLOCK_DIV | RW | ? | Bits 15:0 divider. Must not be 0. nouveau calls it NUMERATOR. |
| `009210h` | CLOCK_MUL | RW | ? | Bits 15:0 multiplier, at most CLOCK_DIV. 0 stops the counter. nouveau calls it DENOMINATOR. |
| `009400h` | TIME_LOW | RW | ? | Bits 31:5 counter bits 26:0. Bits 4:0 read 0. |
| `009410h` | TIME_HIGH | RW | ? | Bits 28:0 counter bits 55:27. Bits 31:29 read 0. |
| `009420h` | ALARM | RW | ? | Bits 31:5 compared with TIME_LOW bits 31:5. Bits 4:0 read 0. |

```text
          TIME_HIGH (009410h)                   TIME_LOW (009400h)
 63    61 60                        32 31                           5 4     0
+--------+----------------------------+------------------------------+-------+
|   0    |  counter bits 55:27        |  counter bits 26:0           |   0   |
+--------+----------------------------+------------------------------+-------+
```

The counter is 56 bits wide and sits at bits 60:5 of the 64-bit time, so
the time advances by 32 per count:

```text
 count rate = NVCLK * CLOCK_MUL / CLOCK_DIV
 time rate  = 32 * count rate
```

The rate cannot exceed NVCLK. With a count rate of 31.25 MHz the time is
in nanoseconds. When ALARM bits 31:5 equal TIME_LOW bits 31:5, INTR bit 0
sets; the comparison ignores TIME_HIGH, so an alarm up to 2^32 ns ahead
works across a TIME_LOW wrap. Acknowledge by writing 1 to `MMIO 9100h`.

Read the time consistently with this loop; reading in a fixed order can be
off by 2^32 if TIME_LOW wraps between the reads:

```text
 do {
     high = read 009410h
     low  = read 009400h
 } while (read 009410h != high)
 time = high << 32 | low
```

nouveau sets the time by writing TIME_HIGH, then TIME_LOW. NVIDIA's
drivers write TIME_LOW = `0`, then TIME_HIGH, and read the time with the
loop above.

## PFB: memory interface

PFB configures the VRAM controller (bus width, ranks, banks, row and
column bits), refresh, DRAM commands used during initialisation, and the
eight tile regions. POST programs it from the ROM's memory table; a driver
normally only reads the size and programs tile regions.

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `100000h` | BOOT_0 | R | `0000001Ch` (e) | Documented only up to NV5; on NV10-family chips the VRAM size is in `10020Ch`. |
| `100080h` | DEBUG_0 | RW | ? | NV3–NV5 fields: bit 0 page mode disable, bit 4 refresh disable, bits 13:8 refresh count ×64, bit 20 CAS output enable disable, bit 28 CKE invert, bit 29 refresh increment, bit 30 power saving disable. Unverified on NV15. POST writes `00020002h`, then `00020000h` or `00020002h` from the memory table. |
| `100200h` | CFG0 | RW | ? | Memory configuration; [CFG0 fields](#cfg0). NVIDIA's drivers read it and never write it. |
| `100204h` | CFG1 | RW | ? | Documented only from NV20. POST does not write it. NV10-class drivers read bits 3:0 (latency) and bits 7:4 plus bit 31 (page miss) for [FIFO arbitration](nvidia-nv15-display.md#fifo-arbitration). NVIDIA's drivers do not access it during start-up or mode sets. |
| `10020Ch` | MEM_AMOUNT | R | `02000000h` | Installed VRAM in bytes; bits 31:20 give MiB. nouveau masks `FF000000h`, xf86-video-nv `FFF00000h`. nouveau calls it FIFO_DATA. |
| `100210h` | REFCTRL | RW | ? | Bits 7:0 PUT and 15:8 GET (refresh counters, meaning undocumented). Bit 31 AUTO_REFRESH: 1 enables automatic refresh. |
| `100214h` | PRAMIN_WR_PROT | RW | `0` | Bit 0 ENABLE. Bits 7:4 MASK. When enabled, VRAM writes that do not come through PRAMIN (BAR1, RMA, PGRAPH) are ignored from `VRAM size − (MASK + 1) × 64 KiB` to the end. XP 29.57 (`nvHalFbControl_NV10`), Win9x 5.32 and Linux 71.86 set MASK `2` for 192 KiB of instance memory and `1` otherwise, then ENABLE, each by read-modify-write; they clear ENABLE before a power change (`mcPowerChipTarget_NV10`). |
| `100218h` | ? | RW | ? | POST writes `1` before the DRAM commands. |
| `10021Ch` | PAD | W | ? | Bit 0 CKE_NORMAL: drive the DRAM clock enable. POST writes `1`. |
| `100220h–100228h` | Timings | RW | ? | DRAM timing words; fields unknown. Entry 0 of the ROM table writes `33070A0Ah`, `02211150h`, `000009FFh`. NVIDIA's 45.23 XP driver reads bits 15:5 of `100228h` as one field and can rewrite it, keeping bits 4:0. NVIDIA's 6.50 driver (`nvHalMcPower_NV10`) saves `100228h`, sets bits 15:5 before a power change and writes the saved value back after. |
| `100240h–1002BCh` | Tile regions | RW, R | ? | Eight descriptors at stride `10h`; [Tile regions](#tile-regions). |
| `1002C0h` | Mode register | RW | ? | Value for the DRAM mode register: `30h` in SDR entries, `31h` and `131h` in DDR entries. Name inferred from later chips. NVIDIA's 6.50 driver saves it before a power change and writes it back after. |
| `1002C4h` | Extended mode register | RW | ? | DDR only: `0`, `1` or `2` in the ROM table; skipped for SDR. Name inferred from later chips. NVIDIA's 6.50 driver saves it before a power change. |
| `1002D0h` | REF | W | ? | Bit 0 CMD_REFRESH: issue one refresh command. NVIDIA's 6.50 driver saves it and writes it back after a power change; the model keeps the last write. |
| `1002D4h` | PRE | W | ? | Bit 0 CMD_PRECHARGE: issue a precharge-all command. |
| `10033Ch` | CLOSE_PAGE2 | RW | ? | nouveau name; fields unknown. |

### CFG0

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | TYPE | 0 SDR, 1 DDR. |
| 5:4 | WIDTH | 0 64-bit, 1 128-bit, 2 32-bit. Gives the tiling partition bits: 32-bit 0, 64-bit 1, 128-bit 2. |
| 8 | UNK8 | Unknown; 1 in every entry of this ROM's table. |
| 12 | RANKS | 0 one rank, 1 two ranks. |
| 16 | BANKS | 0 two banks, 1 four banks. |
| 23:20 | ROWBITS | Row address bits, 9–12. |
| 27:24 | COLBITS | Column address bits, 8–9. |
| 28 | UNK28 | Unknown; possibly SDR-only. |
| 31:29 | UNK29 | Unknown; NV15 and later. |

envytools lists the address bits a 32-bit VRAM address is split into, from
the bottom: 2 bits of byte within a cell, 1 column bit, 0–2 more byte bits
depending on width, 7–8 more column bits, 1 bank bit, 9–12 row bits, 0–1
more bank bits, and 0–1 rank bits.

Worked example: `08B10111h` (the ROM's DDR entry 8) is DDR, 128-bit, one
rank, four banks, 11 row bits and 8 column bits. `08B11110h` (entry 0) is
the same geometry as SDR with two ranks.

### VRAM size

Read `MMIO 10020Ch`: `02000000h` means 32 MiB. POST's probe adjusts CFG0
until the memory answers ([VRAM sizing](#vram-sizing)); the VBE handler
reports `10020Ch >> 16` blocks of 64 KiB.

### Tile regions

Eight descriptors at `MMIO 100240h + 10h × i`. Each covers a VRAM range in
which 256-byte blocks are stored bank-interleaved so that neighbouring
rows of a surface fall in different banks. The PFB bank serves BAR1 and
scanout; PGRAPH keeps its own copy at `MMIO 400B00h + 10h × i` with the
same format. The two banks hold independent contents; drivers program
both with the same values.

| MMIO | Name | Access | Fields |
| --- | --- | --- | --- |
| `100240h + 10h·i` | BASE (TILE) | RW | Bit 31 enable. Bits 26:14 base; 16 KiB aligned. Writable mask `87FFC000h`. |
| `100244h + 10h·i` | LIMIT (TLIMIT) | RW | Bits 26:14 inclusive limit; bits 13:0 count as ones. Writable mask `07FFC000h`. |
| `100248h + 10h·i` | PITCH (TSIZE) | RW | Bits 15:8 pitch in 256-byte units. Writable mask `0000FF00h`. |
| `10024Ch + 10h·i` | STATUS (TSTATUS) | R | Bit 31 enable. Bits 6:4 SHIFT (1–7 on NV15). Bits 1:0 FACTOR (0–3). Other bits 0. envytools computes `enable << 31 \| shift << 4 \| factor` and checked it on hardware for valid pitches with the region enabled; later chips widen both fields (SHIFT 8 on NV40, FACTOR 4 on NV20 and later). Its model gives 0 for an invalid pitch, which the test does not check. |

```text
 STATUS
 31 30                                7  6      4  3  2  1       0
+--+------------------------------------+---------+-----+----------+
|V |                 0                  |  SHIFT  |  0  |  FACTOR  |
+--+------------------------------------+---------+-----+----------+
 pitch = 256 * F * 2^SHIFT    FACTOR: 0 = F 1, 1 = F 3, 2 = F 5, 3 = F 7
```

A pitch is valid when `p = pitch / 256` is even, `p = F × 2^s` with F one
of 1, 3, 5 or 7 and s from 1 to 7. So `0600h` (p = 6 = 3 × 2) is valid
with SHIFT 1 and FACTOR 1, while `0300h` (p = 3, odd) is not.

NVIDIA's drivers (45.23, 71.84, 71.89, XP inbox) use pitches `0600h`,
`0800h` and `0A00h`, so F = 3 and F = 5 occur in practice. They write
TLIMIT, TSIZE, then TILE with bit 31 set, and the same three values to the
PGRAPH copy; they disable a region by writing TILE = `0`. They read TILE,
TLIMIT and TSIZE back but never read STATUS, and when they reload the
PGRAPH copy they copy PFB's read-back values into it. Example: TLIMIT
`0012FFFFh` (an 800×600 16-bit front buffer at pitch `0800h`), TSIZE
`0800h`, TILE `80000000h`.

The address of a 256-byte block inside an enabled region:

```text
 partbits  = 0, 1 or 2              from CFG0 WIDTH (32-, 64-, 128-bit)
 bankshift = 2 + partbits + min(COLBITS, 9)      rowbits = bankshift - 8
 o         = address - BASE         (BASE <= address <= LIMIT)
 row       = (o / pitch) >> rowbits
 column    = (o % pitch) >> 8
 bank      = (row * (pitch >> 8) + column) XOR (row & 1)
 bank_row  = (o >> (8 + SHIFT)) & ((1 << rowbits) - 1)
 inner     = (bank_row << 8) | (o & FFh)
 inner     = inner XOR 10h      if the NV15 rule below applies
 VRAM      = BASE + ((bank << bankshift) | inner)
```

Untiled blocks map to themselves. WIDTH 3 or a negative `rowbits`
disables remapping. The NV15 rule comes from envytools' hardware-checked
model: on chips after NV10, when `2 + partbits + TYPE > 4` (128-bit DDR)
and `o` has bit 8 set, the 16-byte halves of each 32-byte unit swap.

`bank_row` is not the line number inside the bank group. envytools takes
it from the offset, `o >> (8 + SHIFT)`, which equals
`(o / pitch) mod 2^rowbits` only when F is 1. With F = 3, 5 or 7 the lines
of a group fill the bank's rows in a permuted order. The mapping stays
one-to-one because F is odd. For pitch `0600h` (F 3, SHIFT 1), offset
`0600h` (line 1, column 0) has bank_row 3, not 1. [Tiling
setup](#tiling-setup) has a worked example.

Textures use their own Morton order inside the texture's storage
([Celsius chapter](nvidia-nv15-celsius.md)); that is separate from tiling.

```text
 +-------------------+     +------------------------+
 | CPU through BAR1  |---->| PFB tile regions       |---+
 | PCRTC scanout     |     | 100240h, 8 descriptors |   |    +-----------------+
 +-------------------+     +------------------------+   +--->| VRAM, 256-byte  |
 +-------------------+     +------------------------+   |    | physical blocks |
 | PGRAPH surfaces   |---->| PGRAPH tile regions    |---+    +-----------------+
 +-------------------+     | 400B00h, 8 descriptors |                 ^
                           +------------------------+                 |
 PRAMIN 700000h ---------- n XOR 01FFFFF0h (32 MiB) -------------------+
 textures: Morton order inside the texture's own storage
```

## PEXTDEV: straps

Straps are board-wired pull-up and pull-down resistors on memory bus pins.
The GPU samples them in the first cycles after reset. Some straps
configure the chip; others are only read by the BIOS and drivers.

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `101000h` | STRAPS (BOOT_0) | RW | Board straps | Bits 30:0 the effective straps. Bit 31 OVERRIDE: write 1 to replace the effective straps with the written bits 30:0; they take effect at once. Write 0 to return to the sampled straps. |

```text
  31 30     16  15  14 13  12  11  10  9  8  7  6  5      2  1   0
+---+---------+---+---+------+---+---+---+----+---+--------+---+---+
|OVR|    -    |FPW|BUS|DEVID |FWD|SBD|4XD| TV |XTL| RAMCFG |ROM|PAD|
+---+---------+---+---+------+---+---+---+----+---+--------+---+---+
```

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | PAD (PCI_AD) | PCI AD line order: 0 reversed, 1 normal. |
| 1 | ROM (PCI_SUB_BIOS) | 1: add-in card with a ROM; the subsystem ID comes from ROM offset `54h`. 0: motherboard GPU without a ROM; the subsystem ID starts at 0. |
| 5:2 | RAMCFG | Memory configuration index for the BIOS. POST copies it to `CR3C` bits 7:4 and picks a memory table entry with it. NVIDIA's NV4 reference names bit 4 RAM_WIDTH (1 = 128-bit), and NV10-class Linux drivers still read bit 4 as the memory width for [FIFO arbitration](nvidia-nv15-display.md#fifo-arbitration); NVIDIA's own drivers use CFG0 bits 5:4 instead. |
| 6 | XTL (CRYSTAL) | Reference crystal: 0 13.5 MHz, 1 14.31818 MHz. Bit 22 extends this on NV17 and later only. |
| 8:7 | TV | TV standard: 0 SECAM, 1 NTSC, 2 PAL, 3 none. |
| 9 | 4XD | 1 disables AGP 4x. |
| 10 | SBD | 1 disables AGP sideband addressing. |
| 11 | FWD | 1 disables AGP fast writes. |
| 13:12 | DEVID | PCI device ID bits 1:0. |
| 14 | BUS | 0 PCI, 1 AGP. |
| 15 | FPW | Flat-panel interface width: envytools 0 12-bit, 1 24-bit. |
| 30:16 | — | Not used on NV15. |
| 31 | OVR | Override enable. |

POST sets bit 31 while keeping bits 30:0, which freezes the sampled
values as an override. A driver derives the crystal from bit 6. On NV15
the PLL reference is therefore 13.5 or 14.318 MHz; nouveau keeps 27 MHz
and 25 MHz for chips from NV17.

NVIDIA's drivers (45.23, 71.84, 71.89) read STRAPS at start-up, write `0`
(override off), read `MMIO 1800h`, and write back the value they read.
The 45.23 XP driver takes the crystal from bit 6 (bits 22 and 6 on later
chips), RAMCFG from bits 5:2 and the panel width from bit 15, and treats
TV = 3 as no TV. It changes bits 9–11 and 15 only together with bit 31,
and on resume rewrites the saved straps if they differ.

## PROM: ROM window

`MMIO 300000h–30FFFFh` reads the option ROM EEPROM through BAR0, 64 KiB.
nouveau reads it with 32-bit accesses and accepts images up to 1 MiB. Read
it only while `PCI 50h` bit 0 is 0; with shadowing on, PROM returns
garbage. nouveau clears the bit before reading and sets it afterwards.
NVIDIA's drivers do the same through `MMIO 1850h` and read all 64 KiB
with byte reads.

POST itself reads the ROM through PROM (by RMA) when it copies the image
into the VRAM shadow. With the shadow enabled, the PCI ROM BAR reads the
copy at PRAMIN 0 and the EEPROM is idle.

## Firmware

The ASUS ROM is a 44,032-byte x86 option ROM, version 2.15.01.13, built
on 07/24/00. It contains the VGA BIOS, the VBE 3.0 extensions and the
NVIDIA tables that describe how to initialise this board. All offsets in
this section are ROM image offsets.

### Image layout

| Offset | Size | Content | This ROM |
| --- | --- | --- | --- |
| `00h` | 2 | Signature | `55h AAh` |
| `02h` | 1 | Image size in 512-byte blocks | `56h`: 44,032 bytes |
| `03h` | 3 | Entry point | `EB 4Bh`: jump to `0050h`, which jumps to POST at `0FE6h` |
| `18h` | 2 | Pointer to the PCI data structure | `0980h` |
| `1Eh` | 18 | VGA signature | `IBM VGA Compatible` |
| `38h` | 8 | Build date | `07/24/00` |
| `54h` | 4 | Subsystem vendor and device, loaded into `PCI 2Ch` | `43h 10h 16h 40h`: `1043:4016` |
| `58h`, `5Bh` | 3 each | VBE protected-mode entry and init jumps | `E9h` to `20F0h` and `20FBh` |
| `5Eh` | 20 | VBE 3.0 PMInfoBlock | Below |
| `72h` | 75 | BMP structure | Below |
| `BDh` | — | Sign-on string | `ASUS AGP-V7700 VGA BIOS Version 2.15.01.13` |
| `0980h` | 24 | PCI data structure | Below |
| `099Eh` | — | VBE controller information template | Below |

The byte sum of the whole image is 0. POST patches pointers inside its
RAM copy and then recomputes BMP byte `+8` (`ROM 7Ah`) so that the shadow
still sums to 0.

| PCIR offset | Field | Value |
| --- | --- | --- |
| `+00h` | Signature | `PCIR` |
| `+04h` | Vendor ID | `10DEh` |
| `+06h` | Device ID | `0150h` |
| `+08h` | Vital product data pointer | `0000h` |
| `+0Ah` | Structure length | `0018h` |
| `+0Ch` | Structure revision | `00h` |
| `+0Dh` | Class code | `030000h` |
| `+10h` | Image length in 512-byte blocks | `0056h` |
| `+12h` | Code revision | `0001h` |
| `+14h` | Code type | `00h`, x86 |
| `+15h` | Indicator | `80h`, last image |

| PMID offset | Field | Value |
| --- | --- | --- |
| `+00h` | Signature | `PMID` |
| `+04h` | Protected-mode entry | `0058h` |
| `+06h` | Protected-mode initialisation | `005Bh` |
| `+08h` | BIOS data selector placeholder | `0000h` |
| `+0Ah`, `+0Ch`, `+0Eh` | Selectors for `A0000h`, `B0000h`, `B8000h` | `A000h`, `B000h`, `B800h` |
| `+10h` | Code segment selector | `C000h` |
| `+12h` | In protected mode | `00h` |
| `+13h` | Checksum | `5Bh`; the 20 bytes sum to 0 |

### BMP structure

nouveau finds the BMP by its signature, checks that bytes `+0` to `+7`
sum to 0, and reads the fields below. This ROM's BMP is version 5.06, so
it uses the old-style init tables: two script pointers instead of a table
of scripts, and no BIT.

| BMP offset | ROM offset | Size | Field | This ROM |
| --- | --- | --- | --- | --- |
| `+0` | `72h` | 5 | Signature | `FF 7F 4E 56 00` |
| `+5` | `77h` | 1 | Major version | `05h` |
| `+6` | `78h` | 1 | Minor version | `06h`; length 75 bytes |
| `+7` | `79h` | 1 | Checksum: bytes `+0` to `+7` sum to 0 | `D3h` |
| `+8` | `7Ah` | 1 | Image checksum fixup | `DCh` |
| `+9` | `7Bh` | 1 | Feature byte: bit 4 mobile or Quadro, bit 5 flat-panel tables, bit 6 TV BIOS | `E0h` |
| `+10` | `7Ch` | 4 | BIOS version, little-endian BCD | `13 01 15 02`: 2.15.01.13 |
| `+18` | `84h` | 2 | Init script 0 | `07F6h` |
| `+20` | `86h` | 2 | Init script 1 | `091Bh` |
| `+24` | `8Ah` | 2 | Memory init table | `0222h` |
| `+26` | `8Ch` | 2 | SDR sequence | `015Ah` |
| `+28` | `8Eh` | 2 | DDR sequence | `01CEh` |
| `+30` to `+53` | `90h` | 24 | ROM-internal pointers | e.g. `00BDh` sign-on, `9C13h` video save table |
| `+54` | `A8h` | 3 | Legacy I2C indices: CRT, TV, panel | `00h`, `01h`, `01h` |
| `+58` | `ACh` | 4 | DDC port registers: drive and sense CRTC indices of ports 0 and 1 | `3Fh`, `3Eh`, `37h`, `36h` |
| `+67` | `B5h` | 4 | Maximum PLL VCO frequency, kHz | `500000` |
| `+71` | `B9h` | 4 | Minimum PLL VCO frequency, kHz | `250000` |

The DDC indices name the CRTC registers that drive and read each I2C bus
([display chapter](nvidia-nv15-display.md)). nouveau rejects a BMP whose
major version is below 5 with a minor version other than 1, or whose
major version is above 5. The BIOS version's major byte (`+13`, here 2)
also gates three init opcodes in nouveau, below.

### Init scripts

POST runs script 0 (`07F6h`), then script 1 (`091Bh`), with interrupts
off. Each script is a byte stream of opcodes. The ROM's own interpreter
(at `11D4h`) knows sixteen opcodes; any other byte ends the script. A skip
flag, set by a failed condition, suppresses the register, PLL and I/O
writes until a RESUME. The configure opcodes run regardless of the flag. All
register accesses go through RMA.

| Opcode | Name | Length | Operands | Operation |
| --- | --- | --- | --- | --- |
| `63h` | COMPUTE_MEM | 1 | — | VRAM width and size probe ([VRAM sizing](#vram-sizing)). |
| `65h` | RESET | 13 | reg, data1, data2 (32-bit each) | Save `MMIO 184Ch` and write 0 to it, write data1 then data2 to reg, restore `184Ch`, clear `MMIO 1850h` bit 0. |
| `66h` | CONFIGURE_MEM | 1 | — | Screen off (`SR01` bit 5). Pick the memory table entry `CR3C >> 4`; walk the DDR sequence if the entry's byte 0 bit 0 is set, else the SDR sequence, writing the entry's values. |
| `67h` | CONFIGURE_CLK | 1 | — | Program NVPLL from entry `+4` and MPLL from entry `+2` (10 kHz units); MPLL is doubled for DDR entries. |
| `68h` | CONFIGURE_PREINIT | 1 | — | `CR3C = (straps bits 5:2) << 4 \| straps bit 6`. |
| `69h` | IO | 5 | port (16), mask, data | `port = (in(port) & mask) \| data`. |
| `6Dh` | RAM_CONDITION | 3 | mask, value | Skip unless `(MMIO 100000h & mask) == value` on the low byte. |
| `6Eh` | NV_REG | 13 | reg, mask, data | `R[reg] = (R[reg] & mask) \| data`. |
| `71h` | DONE | 1 | — | End of script. |
| `72h` | RESUME | 1 | — | Clear the skip flag. |
| `73h` | STRAP_CONDITION | 9 | mask, value (32-bit) | Skip unless `(MMIO 101000h & mask) == value`. |
| `74h` | TIME | 3 | count (16) | Delay; see below. |
| `77h` | ZM_REG16 | 7 | reg, data (16) | `R[reg] = data`, zero-extended. |
| `78h` | INDEX_IO | 6 | port, index, mask, data | Indexed VGA register: `reg = (reg & mask) \| data`. |
| `79h` | PLL | 7 | reg, frequency (16) | Program the PLL at reg to frequency × 10 kHz. |
| `7Ah` | ZM_REG | 9 | reg, data | `R[reg] = data`. |

nouveau implements the same opcodes with small differences: RESET masks
only `184Ch` bits 11:8 and waits 10 µs between data1 and data2; ZM_REG
forces bit 0 when it writes `MMIO 200h`; TIME is microseconds; and
CONFIGURE_MEM, CONFIGURE_CLK and CONFIGURE_PREINIT act as DONE when the
BIOS major version is above 2. The ROM's TIME runs its delay primitive,
which writes the calibrated value to `CR40` `count` times; POST calibrates
that loop against PTIMER.

Script 0 of this ROM, decoded:

```text
 ROM    op  operation                                    purpose
 07F6h  65  R[000200h] = 01000000h, then 01110110h       PMC_ENABLE pulse
 0803h  6E  R[101000h] = R[101000h] | 80000000h          freeze straps
 0810h  68  CR3C = RAMCFG << 4 | crystal                 table index
 0811h  78  CR35 = (CR35 & FEh) | 01h
 0817h  78  CR3C = (CR3C & F7h) | 08h
 081Dh  7A  R[000200h] = 01010111h                       PFB off
 0826h  78  SR01 = SR01 | 20h                            screen off
 082Ch  79  PLL 680500h = 100 MHz                        NVPLL
 0833h  79  PLL 680504h = 83 MHz                         MPLL
 083Ah  6E  R[0010B0h] = 0, R[0010B4h] = 2000h,          PBUS, unknown
            R[0010B8h] = 0, R[0010BCh] = 0, R[0010CCh] = 0
 087Bh  7A  R[68050Ch] = 00000700h, then 00000500h       PLL select
 088Dh  67  NVPLL and MPLL from the memory table
 088Eh  7A  R[000200h] = 01110111h                       PFB on
 0897h  6E  R[0010E0h] = 80800080h                       PBUS, unknown
 08A4h  7A  R[001084h] = 00005748h                       PBUS DEBUG_1
 08ADh  7A  R[100080h] = 00020002h                       PFB DEBUG_0
 08B6h  66  memory controller from the memory table
 08B7h  63  VRAM width and size probe
 08B8h  78  SR01 = SR01 & DFh                            screen on
 08BEh  79  PLL 680508h = 36 MHz                         VPLL
 08C5h  7A  R[001088h] = 000011F0h, R[00108Ch] = 000000D1h
 08D7h  6E  R[680880h] = R[680880h] | 10000000h          panel clock off
 08E4h  78  CR38 = 00h, CR1A = 3Fh, CR28 = 00h,
            CR33 = (CR33 & 40h) | 40h, CR21 = FAh,
            CR2B = 00h, CR2C = 00h, CR3A = 00h, CR3B = 00h
 091Ah  71  DONE
```

Script 1 is a single DONE. Display registers in the list (`68050Ch`,
`680880h`, the CRTC indices) are described in the
[display chapter](nvidia-nv15-display.md).

### Memory init table

The memory table at `0222h` has 16 entries of 66 (`42h`) bytes, indexed by
`CR3C` bits 7:4, which CONFIGURE_PREINIT fills from strap RAMCFG.

| Entry offset | Size | Field |
| --- | --- | --- |
| `+0` | 1 | Bit 0: 1 DDR (use the DDR sequence), 0 SDR. |
| `+1` | 1 | `00h` in every entry. |
| `+2` | 2 | MPLL frequency in 10 kHz units; doubled by CONFIGURE_CLK for DDR. |
| `+4` | 2 | NVPLL frequency in 10 kHz units. |
| `+6` | 60 | DWORD values, consumed in sequence order. `FFFFFFFFh` skips that register. |

The SDR sequence (`015Ah`, 27 addresses) and the DDR sequence (`01CEh`, 19
addresses) are lists of register addresses ending in `FFFFFFFFh`. The
command registers `10021Ch`, `1002D0h` and `1002D4h` always get `1` and do
not consume a value. The DDR sequence is:

```text
 001080h, 100210h (refresh off), 100200h (CFG0), 100220h, 100224h,
 100228h, 0010C4h, 0010C8h, 100218h, 10021Ch (CKE), 1002D4h (precharge),
 1002C4h, 1002C0h, 1002D4h (precharge), 1002D0h, 1002D0h (two refreshes),
 1002C0h, 100210h (refresh on), 100080h
```

The SDR sequence has the same first eight addresses, then `1002D4h`,
`100218h`, `10021Ch`, `1002C4h`, `1002C0h`, eight `1002D0h`, three
`1002D4h`, `1002C0h`, `100210h` and `100080h`.

| Entries | Type | MPLL | NVPLL | CFG0 |
| --- | --- | --- | --- | --- |
| 0 | SDR | 166 MHz | 175 MHz | `08B11110h` |
| 1 | SDR | 166 MHz | 175 MHz | `08C11110h` |
| 2, 3 | SDR | 166 MHz | 175 MHz | `08B01110h` |
| 4 | SDR | 166 MHz | 175 MHz | `08A01110h` |
| 5 | SDR | 166 MHz | 175 MHz | `08911110h` |
| 6, 7, 15 | SDR | 166 MHz | 175 MHz | `09C11110h` |
| 8 | DDR | 2 × 166 MHz | 200 MHz | `08B10111h` |
| 9 | DDR | 2 × 166 MHz | 200 MHz | `08B11111h` |
| 10 | DDR | 2 × 166 MHz | 200 MHz | `08C10011h` |
| 11, 12, 14 | DDR | 2 × 166 MHz | 200 MHz | `08A11111h` |
| 13 | DDR | 2 × 166 MHz | 175 MHz | `09C11011h` |

Worked example, entry 8 (DDR): the writes are `001080h = 07070707h`,
`100210h = 0`, `100200h = 08B10111h`, `100220h = 34070D0Bh`, `100224h =
02432160h`, `100228h = 000009FFh`, `0010C4h = 48864444h`, `0010C8h =
04444440h`, `100218h = 1`, `10021Ch = 1`, `1002D4h = 1`, `1002C4h = 2`,
`1002C0h = 31h`, `1002D4h = 1`, `1002D0h = 1` twice, `1002C0h = 131h`,
`100210h = 80000000h`, `100080h = 00020000h`.

### What POST does

The system BIOS copies the image to `C0000h` and far-calls `C000:0003h`.
POST then:

1. Checks that it runs under a PC system BIOS (date string at
   `F000:FFF5h`).
2. Enables the VGA subsystem: port `3C3h = 01h`, MISC (`3C2h`) bit 0 set
   for colour I/O at `3Dxh`, and unlocks the extended CRTC registers: it
   keeps the old lock state in `CR2C` bit 0 and writes `CR1F = 57h` (see
   the [display chapter](nvidia-nv15-display.md#register-table)).
3. Patches its own far pointers with the running segment and installs the
   interrupt vectors: INT 10h and INT 6Dh to `C000:20E6h`, INT 42h to the
   motherboard's `F000:F065h`, INT 1Fh and INT 43h to its fonts, and the
   video save pointer table at `0:4A8h`.
4. Initialises the BIOS data area video bytes and detects a monochrome or
   colour display.
5. Sets `CR38 = 00h`. Programs NVPLL and MPLL to 50 MHz, PTIMER CLOCK_DIV
   = 8 and CLOCK_MUL = 5 (31.25 MHz), clears TIME_LOW, and times 16
   writes to `CR40` to calibrate its delay loop.
6. Runs init scripts 0 and 1 (above): engine reset, strap override, clocks,
   memory controller, VRAM probe, pixel clock and CRTC defaults.
7. Detects attached displays ([display chapter](nvidia-nv15-display.md)).
8. Sets VBE mode `101h`, sets `CR1C` bit 7, copies 64 KiB of the ROM to
   `A0000h` (from PROM through RMA when it runs from `C000h`), clears
   `CR1C` bit 7, and sets `MMIO 1850h` bit 0 to turn the ROM shadow on.
   Bochs maps the VGA window's writes onto RAMIN while `CR1C` bit 7 is
   set, which places the copy at PRAMIN 0, where the ROM BAR then finds
   it. The TNT, TNT2 and GeForce ROMs do this; the RIVA 128's make no
   copy.
9. Sets text mode 3 and prints the sign-on banner.
10. Fixes the shadow checksum, restores the lock state (`CR1F = 99h` if
    `CR2C` bit 0 says the registers were locked) and returns far.

```text
 +----------------------------+      +----------------------------+
 | 1-2 VGA on, CR1F unlock    |----->| 3-4 vectors, BIOS data     |
 +----------------------------+      +--------------+-------------+
                                                    v
 +----------------------------+      +----------------------------+
 | 6 init scripts 0 and 1     |<-----| 5 PLLs 50 MHz, PTIMER 8/5, |
 +--------------+-------------+      |   delay calibration        |
                v                    +----------------------------+
 +----------------------------+      +----------------------------+
 | 7 display detection        |----->| 8 mode 101h, ROM to RAMIN, |
 +----------------------------+      |   MMIO 1850h bit 0 = 1     |
                                     +--------------+-------------+
                                                    v
 +----------------------------+      +----------------------------+
 | 10 checksum, CR1F lock,    |<-----| 9 mode 3, banner           |
 |    return to system BIOS   |      +----------------------------+
 +----------------------------+
```

### RMA window

Real-mode code cannot address BAR0, so the chip exposes a register window
through VGA I/O. `CR38` (RMA_MODE) bit 0 enables ports `3D0h–3D3h`; bits
3:1 select which RMA register the ports show:

| `CR38` | Register | Ports `3D0h–3D3h` |
| --- | --- | --- |
| `01h` | SIG | Reads `2B16D065h`, which proves the window is present. |
| `03h` | ADDR | The 32-bit target address, byte lanes 0–3. |
| `05h` | DATA | Reading performs a 32-bit read at ADDR. |
| `07h` | DATA_PARTIAL | Writing collects byte lanes; the write completes when lane 3 (`3D3h`) is written. |

The ports are four little-endian byte lanes; a 16-bit `OUT` to `3D0h`
covers lanes 0–1 and one to `3D2h` lanes 2–3. Addresses below
`01000000h` reach BAR0 registers. The ROM addresses VRAM as `88000000h +
offset`. envytools also lists the RMA registers at `MMIO 7100h` (SIG),
`7104h` (ADDR) and `710Ch` (DATA_PARTIAL).

```text
 real-mode code              CRTC 3D4h/3D5h          ports 3D0h-3D3h
 --------------              --------------          ---------------
 CR38 = 03h ---------------> ADDR selected
 OUT 3D2h, addr[31:16] ----------------------------> ADDR lanes 2-3
 OUT 3D0h, addr[15:0] -----------------------------> ADDR lanes 0-1
 CR38 = 07h ---------------> DATA_PARTIAL selected
 OUT 3D0h, data[15:0] -----------------------------> lanes 0-1
 OUT 3D2h, data[31:16] ----------------------------> lanes 2-3: write done
 CR38 = 05h ---------------> DATA selected
 IN 3D2h, IN 3D0h <--------------------------------- 32-bit read at ADDR
```

The ROM's routines are at `5118h` (write `EAX` to address `ESI`) and
`5135h` (read address `ESI` into `EAX`). Both save the current RMA address and `CR38` first
(`5072h`) and restore them after (`5099h`), so an interrupted RMA user is
not disturbed. The extended CRTC registers must be unlocked to reach
`CR38`.

Only the VBIOS uses RMA. NVIDIA's drivers never read or write `CR38`,
ports `3D0h–3D3h` or `MMIO 7100h`; RMA traffic after boot comes from VBIOS
code that they or the operating system call.

### INT 10h and VBE services

POST hooks INT 10h. Every call unlocks the extended CRTC registers on
entry and restores the lock state on exit. Functions `AH = 00h–13h` and
`1Ah–1Ch` are the standard VGA BIOS services; `AH = 14h–19h` return
without action.
`AX = 4Fxxh` are VBE 3.0 functions:

| AX | Function | Notes |
| --- | --- | --- |
| `4F00h` | Controller information | VBE 3.0, capabilities `00000001h` (8-bit DAC), total memory `MMIO 10020Ch >> 16` blocks of 64 KiB (512 for 32 MiB). With a `VBE2` request it adds OEM `NVidia`, vendor `NVidia Corporation`, product `NV15 Reference Board`, revision `Chip Rev A3` and software revision `0215h`. |
| `4F01h` | Mode information | |
| `4F02h` | Set mode | |
| `4F03h` | Current mode | |
| `4F04h` | Save or restore state | |
| `4F05h` | Bank window control | |
| `4F06h` | Scan line length | |
| `4F07h` | Display start | |
| `4F08h` | DAC palette width | |
| `4F09h` | Palette data | |
| `4F0Ah` | Protected-mode interface | Together with the PMID block. |
| `4F0Bh` | Pixel clock | |
| `4F10h` | Power management (VBE/PM) | `BL = 00h–02h`. |
| `4F14h` | OEM extensions (NVIDIA) | `BL = 00h–03h` and `7Fh`. |
| `4F15h` | Display data channel (VBE/DDC) | `BL = 00h–04h` and `10h–16h`. |

Successful calls return `AX = 004Fh`. `4F0Ch–4F0Fh` and `4F11h–4F13h`
return with `AX` unchanged (not supported). Function numbers from `4F16h`
up return `AX = 0100h`.

### Primary and secondary cards

The system BIOS runs the option ROM of the primary VGA card only. On the
primary card POST has already programmed the clocks, the memory
controller, refresh, the strap override and the ROM shadow, so a driver
needs no init scripts. nouveau decides whether POST ran by assembling the
horizontal total from `CR06`, `CR07` bits 0 and 5, `CR25` bit 0 and `CR41`
bit 0: zero means the card was never initialised.

A secondary card, or a card whose state was lost, has no working memory
until something runs the init sequence. A driver can execute the ROM's
x86 POST entry in a real-mode environment, or interpret the BMP scripts
itself as nouveau does. An interpreter for this ROM needs the sixteen
opcodes above plus the memory table. A driver that only uses a primary
card can skip all of this.

## Programming sequences

### Reset to POST

```text
 system BIOS              VBIOS (C000:0000)               NV15
 -----------              -----------------               ----
 read 00h-0Bh, size BARs ------------------------------>  IDs, BAR0, BAR1, ROM
 enable ROM BAR, copy the image to C0000h ------------->  ROM BAR (EEPROM)
 far call C000:0003 ----> POST
                          VGA on, CR1F unlock --------->  VGA registers
                          install INT 10h
                          CR38 selects RMA ------------>  3D0h-3D3h window
                          PLLs, PTIMER --------- RMA -->  PRAMDAC, PTIMER
                          RESET, straps -------- RMA -->  PMC, PEXTDEV
                          PLLs, PBUS ----------- RMA -->  PRAMDAC, PBUS
                          memory, REFCTRL ------ RMA -->  PFB 100200h-1002D4h
                          VRAM size ------------ RMA -->  PFB 10020Ch
                          VGA, DAC, CRTC -------------->  VGA registers
                          ROM to RAMIN, shadow on ----->  PRAMIN, MMIO 1850h
                          mode 3, banner, return
 INT 10h 4F00h-4F03h ---> VBE info, mode set ---------->  CRTC, PLL, START
```

RMA: `CR38` selects the access type (3 address, 5 read, 7 write) and
`03D0h–03D3h` carry four little-endian byte lanes. Addresses below
`01000000h` reach registers; higher ones reach VRAM. VBE `4F00h` reports
512 × 64 KiB, `4F01h` describes a mode, `4F02h` sets it and `4F03h`
reports it, each returning `AX=004Fh`.

### Driver bring-up of the bus and engines

```text
 driver                                   NV15
 ------                                   ----
 PCI: place BARs, COMMAND bits 1, 2 --->  decode, bus master
 BOOT_0, 10020Ch, straps -------------->  identity, VRAM size, crystal
 POSTed? CR06/07/25/41 total != 0 ----->  else run the init scripts
 AGP reset: COMMAND bit 2 = 0,
   AGP_COMMAND = 0, ENABLE pulse
   00011100h, restore COMMAND --------->  PFIFO, PGRAPH, PTIMER reset
 PMC_ENABLE in stages ----------------->  e.g. 01100011h, 01110111h, FFFFFFFFh
 MMIO 1850h bit 0 = 1 ----------------->  ROM shadow on
 nouveau only: PBUS 1100h, 1140h ------>  bus interrupts
 PTIMER divider, time, alarm ---------->  PTIMER
 PFB and PGRAPH tile regions ---------->  PFB, PGRAPH
 stop push and pull ------------------->  PFIFO 3200h, 3250h = 0
 RAMHT, RAMFC, instance objects ------->  PRAMIN
 channel mode 2504h, select 3204h ----->  PFIFO
 pushbuffer instance 322Ch, fetch 3224h,
 PUT/GET 3240h/3244h = 0 -------------->  PFIFO
 enable 3200h, 3220h, 3250h ----------->  pusher and puller run
 CTX_USER, CTX_CONTROL bit 16, ACCESS ->  PGRAPH
 AGP command 0102h, bridge GART ------->  aperture DMA works
 PMC_INTR_EN = 1 ---------------------->  INTA
 read BARs, engines, idle PUT=GET ----->  first pushbuffer
```

The order follows the dependencies in this chapter: decode before MMIO,
POST before any VRAM use, the AGP reset before engines are configured,
engine enables before their registers, and interrupts last. Keep push and
pull disabled until the channel and object tables are valid. The
[PFIFO chapter](nvidia-nv15-pfifo.md) gives the register fields and a
worked first submission.

The AGP reset is nouveau's: with fast writes off in the bridge, it clears
bus mastering and `AGP_COMMAND`, pulses PMC_ENABLE bits 8, 12 and 16
(PFIFO, PGRAPH and PTIMER), and restores the command register; restoring
bus mastering resets the AGP interface. nouveau then writes `PMC_ENABLE =
FFFFFFFFh` and `MMIO 1850h = 1`.

NVIDIA's drivers (45.23, 71.84, 71.89, XP inbox) use a similar reset,
through the mirror and by read-modify-write: `1804h` without bit 2,
`184Ch` without bit 8 (`1F000002h`), PMC_ENABLE without bits 8 and 16
(`01100011h` after POST, `FFFEFEFFh` later; bit 12 is kept), the old
PMC_ENABLE, `FFFFFFFFh`, then `184Ch` and `1804h` restored. ForceWare
71.89 polls TIME_LOW while bit 16 is clear and then reprograms PTIMER.
They set `MMIO 1850h` bit 0 just before the reset, and do not touch the
PBUS interrupt registers.

### Interrupt setup

1. Clear `PMC_INTR_EN` to `0`.
2. In each block, acknowledge stale status (write all ones to its W1C
   register) and set its enable mask: for example `MMIO 9100h = 1`,
   `MMIO 9140h = 1`.
3. Set `PMC_INTR_EN = 1`.
4. In the handler, read `PMC_INTR`, service each set bit at its block,
   acknowledge there, and re-read `PMC_INTR` until it is 0. NVIDIA's
   handler also writes `PMC_INTR_EN = 0` on entry and `1` on exit.

### Timer setup

To count nanoseconds, make the count rate 31.25 MHz: `CLOCK_MUL / CLOCK_DIV
= 31.25 MHz / NVCLK`, reduced to fit 16 bits.

| NVCLK | CLOCK_DIV (`9200h`) | CLOCK_MUL (`9210h`) |
| --- | --- | --- |
| 50 MHz (POST calibration) | 8 | 5 |
| 175 MHz | 28 (`1Ch`) | 5 |
| 200 MHz | 32 (`20h`) | 5 |

nouveau's routine is written to take `n = NVCLK` and `d = 31.25 MHz` in
the same units, divide both by 5 and by 2 while possible, halve both
while either exceeds `FFFFh`, and write n to `9200h` and d to `9210h`.
Its NV04 timer code, which NV15 uses, does not know NVCLK, so it reads
back and keeps the values already programmed (1 and 1 if either is 0).

NVIDIA's drivers compute NVCLK from NVPLL and the strap crystal, and use
the same register roles. With NVCLK = 174.75 MHz, 45.23 for XP and 71.84
and 71.89 write `9200h = 2BBh` (699, NVCLK in 250 kHz units) and `9210h =
7Dh` (125, 31.25 MHz in the same units). 45.23 for Windows 98 and the XP
inbox driver use 500 kHz units, rounded: `15Eh` and `3Fh`.

Worked example, an alarm 1 ms ahead with NVCLK = 200 MHz:

```text
 driver                                       PTIMER and PMC
 ------                                       --------------
 9200h = 20h, 9210h = 5 --------------------> 31.25 MHz, time in ns
 read TIME_LOW = 12345660h
 9420h = 12345660h + 000F4240h = 124398A0h -> alarm set
 9100h = 1, 9140h = 1, PMC 140h = 1 --------> armed
                                              TIME_LOW reaches 124398A0h
 INTA, PMC 100h bit 20 <--------------------- INTR bit 0
 9100h = 1 ---------------------------------> acknowledged, bit 20 drops
```

### AGP enable

```text
 driver                     440BX (00:00.0)               NV15
 ------                     ---------------               ----
 APSIZE B4h = 30h --------> 64 MiB aperture
 place APBASE (10h) ------> E8000000h
 build the GART in RAM
 ATTBASE B8h = table -----> GART base
 AGPCTRL B0h = 2280h -----> GTLB on
 NBXCFG 51h bit 1 = 1 ----> aperture on (bit 10 = 0)
 ERRSTS byte 92h = 07h ---> errors cleared
 read A4h, card 48h, form the command
 AGPCMD A8h = 0102h ------> 2x, AGP on
 AGP_COMMAND 4Ch = 1F000102h ---------------------------> 2x, AGP on
 COMMAND (04h) bit 2 = 1 -------------------------------> bus master
 DMA object with aperture addresses --------------------> GPU reads RAM pages
```

Change GART entries only for pages the GPU is not using, then flush the
GTLB (`AGPCTRL = 2200h`, then `2280h`).

### VRAM sizing

POST's probe (ROM `0721h`, the COMPUTE_MEM opcode) runs after
CONFIGURE_MEM has loaded a CFG0 from the memory table:

```text
 ROM POST                                     NV15 (through RMA)
 --------                                     ------------------
 SR01 bit 5 = 1 (screen off) ---------------> VGA
 REFCTRL 100210h = 80000000h ---------------> refresh on
 up to 4 times: write 4E563130h at VRAM 1Ch,
   0 at VRAM 3Ch, read VRAM 1Ch ------------> width test
 all 4 failed: CFG0 bit 4 = 0 --------------> 128-bit to 64-bit
 up to 4 times: S = read 10020Ch,
   write 4E564441h at VRAM S/2, 0 at +20h,
   read VRAM S/2 ---------------------------> upper half test
 all 4 failed: CFG0 bit 12 = 0 -------------> two ranks to one
```

The ROM forms each VRAM address as `88000000h + offset` in the RMA
window. Worked example, 32 MiB with entry 0's CFG0 `08B11110h`: the width
test reads back `4E563130h`; `10020Ch` reads `02000000h`, so the second
pattern goes to `VRAM 1000000h`. A driver then reads `MMIO 10020Ch`,
takes bits 31:20 (`020h`) and uses 32 MiB.

nouveau's probe for an unPOSTed NV10-family card is similar: it sets
REFCTRL bit 31, tries CFG0 WIDTH `10h` then `00h` with pattern `DEADBEEFh`
at `1Ch` (and `0` at `3Ch`), then writes the shifted pattern at
`MMIO 10020Ch − 100000h` and clears CFG0 bit 12 if it does not read back.

### Tiling setup

```text
 driver                                       PFB and PGRAPH
 ------                                       --------------
 choose base (16 KiB aligned), valid pitch
 TLIMIT 100244h + 10h*i = base + size - 1 --> limit
 TSIZE  100248h + 10h*i = pitch ------------> pitch
 TILE   100240h + 10h*i = 80000000h | base -> enabled, written last
 read 100240h + 10h*i (post the write)
 optional: TSTATUS 10024Ch + 10h*i ---------> V, SHIFT, FACTOR
 same values to PGRAPH 400B00h + 10h*i -----> PGRAPH copy
```

Worked example: a 1024×768 RGB565 front buffer at `VRAM 168000h` with
pitch `0800h` in region 0.

1. Limit = `168000h + 768 × 800h − 1 = 2E7FFFh`; write `100244h =
   002E7FFFh` (reads `002E4000h`).
2. Write `100248h = 00000800h` and `100240h = 80168000h`.
3. `10024Ch` reads `80000030h`: valid, SHIFT 3, FACTOR 0 (p = 8 = 1 × 2^3).
4. With CFG0 `08B11110h` (128-bit, 8 column bits): `partbits = 2`,
   `bankshift = 12`, `rowbits = 4`.
5. Region offset `1234h`: row 0, column 2, bank 2, bank_row 2, so
   `VRAM 168000h + 2000h + 200h + 34h = 16A234h`.
6. Region offset `8234h`: row 1, column 2, bank `(8 + 2) XOR 1 = 0Bh`,
   bank_row 0, so `VRAM 173034h`.
7. Region offset `8334h` with the DDR CFG0 `08B10111h`: bank `0Ah`, and
   bit 8 of the offset applies the NV15 rule, so the inner offset `34h`
   becomes `24h`: `VRAM 172024h`. Without the rule it would be `172034h`.

Worked example with F ≠ 1: a 640×480 32-bpp buffer at `VRAM 000000h`
with pitch `0A00h` (2560 bytes) in region 0, same CFG0 `08B11110h`
(`bankshift = 12`, `rowbits = 4`). `p = 10 = 5 × 2^1`, so SHIFT 1 and
F 5. Write `100244h = 0012BFFFh` (480 × `A00h` − 1; reads `00128000h`),
`100248h = 00000A00h` and `100240h = 80000000h`.

| Offset | Line, byte | row | column | bank | bank_row | VRAM |
| --- | --- | --- | --- | --- | --- | --- |
| `0500h` | 0, `500h` | 0 | 5 | 5 | `500h >> 9` = 2 | `005200h` |
| `0A34h` | 1, `034h` | 0 | 0 | 0 | `A34h >> 9` = 5 | `000534h` |
| `1434h` | 2, `034h` | 0 | 0 | 0 | `1434h >> 9` = 10 | `000A34h` |
| `A000h` | 16, `000h` | 1 | 0 | `(10 + 0) XOR 1 = 0Bh` | `50h & Fh` = 0 | `00B000h` |

Lines 1 and 2 of column 0 land in bank rows 5 and 10 of bank 0, not rows
1 and 2.

To show a tiled framebuffer, also program the CRTC start and
horizontal-sync start mode ([display chapter](nvidia-nv15-display.md)).

## Verify

[`tests/video/nv4_bios_smoke.py`](../../tests/video/nv4_bios_smoke.py) and
its [assembly sequences](../../tests/video/nv4_bios_smoke.asm) boot the
real VBIOS with a small test OS. With `--nv15` the default run checks
POST, PCI identity, expansion ROM mapping, INT 10h, VBE `4F00h–4F03h` and
VRAM readback. Probes for this chapter:

| Probe | Checks |
| --- | --- |
| `--agp-cap` | `MMIO 1806h` bit 4, `1834h = 60h`, `1860h = 00014401h`, `1844h = 00200002h`, `1848h = 1F000017h`; writing `1F000314h` to `MMIO 184Ch` reads `1F000114h` there and at `PCI 4Ch`. With `--video-bus-trace`, one 440BX aperture page reaches RAM. |
| `--bar1-aperture` | BAR1 sizing reads `F8000008h`. |
| `--pbus-pci-latency` | `MMIO 180Ch = 0000F800h` sets `PCI 0Dh = F8h`. |
| `--ramin` | PRAMIN and BAR1 see the same bytes at reversed block addresses. |
| `--ptimer-write` | TIME_LOW `13579BDFh` reads `13579BC0h`; TIME_HIGH `F2345678h` reads `12345678h`. |
| `--ptimer-alarm` | The alarm latches in `9100h` while masked and reaches PMC bit 20 when enabled. |
| `--ptimer-pmc-reset` | TIME keeps counting through a PMC_ENABLE write of `FFFEFEFFh`. |
| `--board-controls` | REFCTRL bit 31 through BAR0 and RMA, and an RMA read. |
| `--pfb-tile-address`, `--tiled-scanout`, `--pgraph-tile` | Tile translation through BAR1, scanout, and the separate PGRAPH bank. |
| `--fifo-reset`, `--graph-reset` | PMC_ENABLE bits 8 and 12 reset PFIFO and PGRAPH. |

`BOX_VIDEO_TRACE=1` logs PCI configuration accesses by byte lane, 440BX
aperture and GART activity, BAR0, BAR1 and RMA accesses, DMA, interrupt
edges, and software INT 10h calls with their returns. Far calls into the
ROM need a debugger. The PCI, AGP and INT 10h lines need a build configured
with `-DGPU_TRACING=ON`.

## Model choices

The emulator ([`src/video/nvidia/`](../../src/video/nvidia/), here `vid_nv_pci.c`, `vid_nv_pmc.c`,
`vid_nv_ptimer.c`, `vid_nv_pfb.c` and `vid_nv_mmio.c`) makes
these choices where no NV15 measurement exists:

- Host accesses to video memory are priced in AGP clocks (86Box's `VIDEO_AGP` timings, as its other AGP cards):
  the board has an AGP capability (`pci_agp_version`). They were priced in PCI clocks before, twice as long;
  XP's in-box miniport on the GeForce2 GTS clears 4 MB through the banked `A0000h` window with byte writes at
  start-up (64 banks of 64 KB at 4.37 ms each). Guest timing changed with it on every AGP board.
- BAR0 and BAR1 accesses wait for the bus too: once an access, at the timing of its size. Before, only the `A0000h`
  window waited, and BAR0 and BAR1 cost the CPU nothing: on a P2-300 at 66 MHz a dword written through BAR1 took
  1.25 CPU clocks and a BAR0 read 1 (RDTSC from a bare-metal boot floppy), faster than AGP 1x can carry. Now they
  take 5.25 and 95. BAR1, and BAR0 on chips that take whole registers, give word and dword accesses handlers of
  their own, so each is one bus access, not its bytes. The mappings' handlers wait; replays call the ones below
  them. Guest timing changed with it on every board.
- The DMA pusher takes the words a PUT write posts once the bus has carried them, timed as a bus master on the
  board's bus. AGP transactions, at the rate `AGP_COMMAND` enables, pipeline their requests: a transfer's data come 3
  AGP clocks after its request, or after the data already on the bus if those end later, then move 4 bytes a clock
  times the rate. PCI transactions, and an AGP target's with AGP off, move 32
  bytes each (the fetch size NVIDIA's Windows 98 drivers set in `DMA_FETCH`) in 3 clocks plus one a dword; on an AGP
  board at the AGP clock. The 3 clocks are 86Box's count for an access that does not burst. PUT writes share the bus,
  one after another. Before, the pusher started 2 µs after any PUT write: 256 bytes now take 0.53 µs at AGP 2x and
  2.6 µs at PCI 33 MHz. Replays stay bit-exact: only the time the pusher starts changed.
- PGRAPH's transfers to and from system memory take the same bus, after the pusher's: M2MF copies, a transfer each
  way for each group of bytes moved at once (up to 64 KB); palette entries and scaled-image rows read through DMA;
  16-byte notifiers. They delay the pusher's next fetch, not PGRAPH. Before, they took no bus time.
- A draw reads the texels it samples from a DMA texture in system memory, one transfer a texture: a texel a pixel of
  the triangle's area inside the clip (a point's size squared, a line's length by its width), the texture's bytes at
  most. Celsius reads each array attribute of a vertex as one transfer. Before, neither took bus time.
- PCI: COMMAND resets to `0003h` and keeps only bits 2:0. STATUS is
  read-only. The ROM BAR resets to `000C0001h` (enabled at `C0000h`).
  MIN_GNT and MAX_LAT read 0. Subsystem IDs come from ROM `54h`; `PCI 40h`
  (SUBSYSTEM_ID_WR) is their writable alias on every chip, as envytools'
  `pci.xml` has it (before, only on the RIVA 128; `greg-pci-subsystem-alias`).
  `50h` keeps bit 0. `54h` keeps bit 0 and starts at 1, as the boot VGA must
  decode before its BIOS runs; with it clear the VGA memory and ports go,
  BAR0's VGA aliases stay. Before, `54h` read 0, ignored writes and VGA
  always decoded.
- `PMCSR` at `64h` accepts only D0 and D3hot. D3hot stops BAR1, the ROM,
  the VGA memory and ports, but leaves BAR0: 29.57's `mcPowerEnterL1/L2/L3`
  end with D3 at `1864h`, and `mcPowerResume` runs through BAR0 and writes
  D0 there last (45.23 alike). With BAR0 off too, XP 29.57 on the TNT never
  came back from standby. NVIDIA's Linux 71.86 writes D3 through `64h` and
  wakes the TNT and TNT2 the same way, through `1864h`. On the GeForce boards
  XP's PCI driver writes D3 and D0 through `64h` itself.
- AGP_COMMAND keeps bits 2:0, 4, 8 and 31:24. DMA to system memory needs
  only COMMAND bit 2; AGP_COMMAND's enable and rate set only how long it takes. AGP_STATUS is fixed at
  `1F000017h` and ignores strap bits 9–11 (known divergence: NVIDIA's
  drivers expect SBA, bit 9, to appear when strap bit 10 is cleared).
- The PBUS mirror reads and writes all of `MMIO 1800h–18FFh` as PCI
  configuration (NV4: `1800h–183Fh` and `1850h`), with the same write masks
  as configuration cycles. `PCI 50h` keeps bit 0, but the model has no ROM
  shadow, so the bit changes nothing.
- PBUS `1080h–10FFh` keep the values written to them; their functions are
  not modelled: the emulator has no clock slow-down, TV encoder or panel
  backlight for them to drive. `1310h` and `1588h` read 0 and drop writes;
  clock gating would change nothing it draws.
- BAR0 register writes take effect only as aligned DWORDs; byte writes
  reach only PRAMIN, the VGA port aliases and the PRMVGA window. Byte and
  unaligned reads return the bytes of the aligned registers.
- BAR1 advertises 128 MiB and masks offsets to the installed VRAM.
- PMC: BOOT_0 is `015000A3h` and ENABLE resets to 0. Clearing PMC bit 8,
  12 or 28 clears that engine's model state at once. PCRTC vblank and the
  PTIMER alarm latch only while their enable bits are set. Bits 4 (PMEDIA)
  and 20 (PFB) are kept and gate nothing. INTR_EN keeps
  bits 1:0. INTR bit 31, the software interrupt, is read-write and reaches
  INTA with INTR_EN = 2 (`pmc_soft_intr`), as on NV4, NV5 and NV10: NVIDIA's
  Linux 71.86 tests the interrupt line that way at start-up, and without it
  its X server stopped with "The NVIDIA kernel module does not appear to be
  receiving interrupts generated by the NVIDIA graphics device" (`NVRM:
  rm_init_adapter(0) failed`). INTR_LN (`160h`) bit 0 reads 0 while INTA is
  driven and 1 otherwise, on every chip (envytools `pmc.rst`,
  INTR_LINE_HOST, NV1 to GF100); no NVIDIA driver traced here reads it.
- PBUS INTR and INTR_EN keep bit 0 on NV4 and NV5 and bits 0, 4 and 8 on
  NV10 and NV15 (envytools `pbus.xml`), and reach PMC bit 28. PMEDIA is a
  register file whose INTR (`200100h`, W1C) and INTR_EN (`200140h`) reach
  PMC bit 4, as on NV3. Nothing raises either: there are no bus errors,
  GPIO pins or media port. `1104h` and `1144h` read 0 and drop writes:
  which board line sets which bit is unknown. Linux 71.86 reads them in its
  PBUS service and so finds nothing pending ([PBUS](#pbus-bus-interface)).
- PTIMER counts from NVPLL computed from the crystal strap bit 6 selects
  (13.5 MHz here: the straps read 0), and keeps
  counting while PMC bit 16 is clear (ForceWare 71.89's AGP reset polls
  TIME_LOW in that window). A divider or multiplier of 0 stops it. A
  second alarm cannot latch until INTR is acknowledged.
- PFB: BOOT_0 reads `1Ch`. CFG0 and CFG1 are stored; `10020Ch` returns the
  configured size whatever CFG0 says. REFCTRL keeps only bit 31.
  PRAMIN_WR_PROT keeps bits 7:4 and 0 and drops protected BAR1, RMA and
  PGRAPH notifier writes; gfx3d's own draws are not checked. The other PFB
  registers, the DRAM commands among them, keep what is written and have no
  effect: NVIDIA's 6.50 driver saves DEBUG_0, CFG0, CFG1, the timings and the
  DRAM mode registers before a power change and writes them back after
  (`nvHalMcPower_NV04`, `nvHalMcPower_NV10`), and its NV4 FB code writes
  `100300h` (`nvHalFbControl_NV04`). The 71.84 (Windows 98) and 45.23 (XP)
  drivers read the timings back, 71.84 DEBUG_0 on the TNT. NV4's and NV5's
  SCRAMBLE table (`100400h–10041Ch`) is write-only (envytools) and reads 0;
  its remap is not modelled.
- The tile bank formula follows envytools and driver behaviour; it is not
  a measured layout. The NV15 128-bit DDR swap follows envytools' rule
  (CFG0 TYPE and WIDTH as they read at the time a region or CFG0 is
  written): a tile map entry carries it in its low bits, so BAR1, scanout,
  the cursor, the overlay and PGRAPH's draws all see the halves swapped;
  `greg-pfb-tile-ddr128-*` check it through BAR1. Before, NV15 laid odd
  blocks out as NV10 does. With the straps read 0, POST leaves an SDR CFG0
  (below), so only software that sets TYPE sees the swap. Lower-numbered
  descriptors win where regions overlap: no source gives the priority
  (envytools' `nvhw/tile.c` and hwtest's `nv10_tile.cc` test no overlap,
  and no driver traced sets overlapping regions). PFB regions apply to
  BAR1, RMA VRAM accesses, scanout, the cursor and the overlay, not to
  PRAMIN.
- In an extended mode (`CR28` bits 1:0 set) the `A0000h` window reaches
  VRAM through the PFB regions, as extended scanout does; in a VGA mode
  neither does. 71.84 (Windows 98) hands the screen to a full-screen DOS
  box with tile region 0 still on (base 0, limit `12FFFFh`, pitch `800h`)
  and PCRTC CONFIG 0, and the video BIOS's VBE mode `101h` draws through
  the banked window and is scanned out from `CR0C–0D`. No source says
  whether the window passes the regions; the model keeps the window and
  scanout on one map. Before, window writes landed at their linear
  address while scanout read through the region: the VBE screen showed
  each line as four 256-byte pieces (nvdisp `gsys-desk` step 3). Not
  fixed: the svga core's renderer reads four bytes through one remapped
  address, so with a byte pan (`AR13`) the last one to three pixels before
  each 256-byte block of a region come from the wrong place (the same
  step under 71.84, 3.68 and 5.32).
- PEXTDEV reads 0 at reset (13.5 MHz crystal, RAMCFG 0, PCI bus type). A
  write with bit 31 set overrides the straps with its bits 30:0 and reads
  back with bit 31; one with bit 31 clear returns to the reset value
  (envytools `pstraps.rst`). Before, any write stored the whole value: the
  TNT's POST writes `9BFh` with bit 31 clear, which turned its straps from
  `5BFh` to `9BFh` (AGP fast writes off, sideband on); a greg case checks
  it (`greg-pextdev-override`). POST therefore picks memory table entry
  0, an SDR entry, and leaves CFG0 at `08B11110h`. NVIDIA's drivers work
  with this: they compute NVCLK from a 13.5 MHz crystal, never write
  CFG0, and see TV standard 0 rather than "no TV".
- PROM returns the ROM file for 64 KiB whatever `PCI 50h` says, and the
  ROM BAR always reads the ROM file. With `CR1C` bit 7 set (TNT to
  GeForce2), writes to `A0000h–AFFFFh` go to instance memory at their
  window offset, as in Bochs; the rest of the window and all reads take
  the VGA path.
- PRAMIN's XOR mask is the 32 MiB value, `VRAM size − 16`.
- 440BX ([`intel_4x0.c`](../../src/chipset/intel_4x0.c),
  [`agpgart.c`](../../src/video/agpgart.c)): AGPCTRL keeps bits 7, 13 and
  15, so bit 9 reads 0. GART entry bits 11:0 are ignored: every entry is
  valid and ERRSTS bit 8 never sets. The Windows GART drivers and NVIDIA's
  own 440BX code use only AGPCTRL bit 7, so they work with this.
- RMA: `CR38 & 0Fh` selects 1 signature, 3 address, 5 read, 7 write;
  other values read 0. A write happens on the lane-3 byte. Addresses from
  `01000000h` reach `VRAM (address − 01000000h)` modulo the VRAM size,
  through the PFB tile regions.
- PBUS ROM_TIMINGS keeps what is written (bits 7:0, 5:0 on the TNT family,
  envytools `pbus.xml`), with no effect on the ROM's timing. Before, it read
  0.

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Identity and reset | PMC BOOT_0, PMC_ENABLE, PCI COMMAND, ROM BAR, AGP_COMMAND and `PCI 50h`/`54h` reset values on an AGP-V7700. Whether `000004h` reads 0. |
| PCI header | MIN_GNT/MAX_LAT (`05h`/`01h` on NV10), STATUS, PMC and AGP_STATUS (`1F000017h` on NV10) on NV15, and how AGP_STATUS follows strap bits 9–11 (NVIDIA's drivers assume SBA follows bit 10). Whether configuration writes reach `PCI 50h` (NVIDIA's drivers use only `MMIO 1850h`). |
| Straps | The board's strap value: RAMCFG, crystal, bus type, TV standard, panel width. Bit 15's polarity: envytools says 1 = 24-bit, nouveau names it FP_IFACE_12BIT. |
| RMA | How addresses at and above `01000000h` decode (the ROM uses `88000000h + offset`; Bochs treats bit 31 as the VRAM select), DATA writes, DATA_PARTIAL reads, which lane completes an access, and `CR40`'s role in the ROM's delay loop. |
| BAR1, PRAMIN | BAR1 above the installed VRAM size; the PRAMIN block size (16 or 64 bytes; NVIDIA's drivers cannot tell); whether PRAMIN, cursor and overlay accesses use tile regions; `CR1C` bit 7 mapping the VGA window onto RAMIN; PROM reads with the shadow on. |
| PMC, PBUS | Whether disabled blocks vanish from MMIO, PTIMER counting with bit 16 clear, INTR_LN, the software interrupt, PBUS bus errors, GPIO interrupts at `1104h`/`1144h` (nouveau uses them on NV10; envytools lists them from NV31; Linux 71.86 acknowledges bits 9:0 and 25:16; which board line raises which bit is unknown, so the model keeps neither register), and what raises each PMEDIA INTR bit. What clearing ENABLE bit 4 (PMEDIA) or 20 (PFB) does: envytools names the bits only, and the pulses NVIDIA's drivers make (see [Engine enables](#engine-enables)) leave both set. |
| PTIMER | Writes to TIME_LOW and TIME_HIGH, and alarm timing. |
| PFB | Whether `10020Ch` follows CFG0; PFB BOOT_0 and the NV4-era SCRAMBLE table (`100400h`, documented up to NV5) on NV15; DEBUG_0, `100218h`, `100220h–100228h`, `1002C0h`, `1002C4h` and `10033Ch` fields; whether `1002C0h`, `1002C4h` and `1002D0h` read back; MPLL doubling for DDR; refresh counters; PRAMIN_WR_PROT; tile STATUS (`10024Ch`) for an invalid pitch and for a disabled region (NVIDIA's drivers never read STATUS). |
| Tiling | The physical tile layout on an AGP-V7700 (including the bank_row order for F ≠ 1), the 128-bit DDR swizzle, and overlap priority. Whether the `A0000h` window and VGA-mode scanout pass the PFB regions. |
| 440BX GART | Which entry flag bits make an entry valid (Linux writes `17h`, Windows XP `1`), and where an access through an invalid entry goes. Whether AGPCTRL bit 9 is writable (no Windows or NVIDIA code sets it). |
| PBUS POST writes | Meaning of `1080h`, `1084h`, `1088h`, `108Ch`, `10B0h–10BCh`, `10C4h`, `10C8h`, `10CCh`, `10D4h`, `10E0h` and `ROM_TIMINGS`. 71.84 for Windows 98 writes `1088h` (`1F0h`, `11F0h`) at start-up on the TNT to GeForce2; 29.57 only on NV11, NV15 and NV20 (`Intel_ApplyChipsetUpdates`, `NvSetAGPRate`). |
| PBUS power | Whether `1310h` and `1588h` exist on NV10 and NV15 and what they read (envytools lists them from NV17; 29.57 touches them only on mobile chips and NV17 on); what `10F0h` does on a board without a panel. |
| Other driver registers | What `10D8h` and `1214h`–`1248h` (pad drive and slew; 29.57 `nvHalFbCalcDrvSlw_NV10` writes them, `_nvHalFbInitDrvSlwParms` reads `1214h`), PTIMER `9600h`–`9608h` (29.57 `mcPowerChipTarget_NV10`, class 177Eh) and the PFIFO shadows `32A4h`–`32ACh` (read after a pusher error) hold on NV10 and NV15; none is reached in the traced boots. Searched: envytools rnndb, nouveau, xf86-video-nv, Haiku, the 29.57, 45.23 and 71.84 decompiles. |

## Sources

- [envytools rnndb bus/pci.xml](https://github.com/envytools/envytools/blob/master/rnndb/bus/pci.xml): PCI header, PM and AGP fields, NVIDIA registers `40h`, `50h`, `54h`.
- [envytools rnndb bus/pmc.xml](https://github.com/envytools/envytools/blob/master/rnndb/bus/pmc.xml): BOOT_0 fields, FOUNDRY values, INTR and ENABLE bits.
- [envytools rnndb bus/pbus.xml](https://github.com/envytools/envytools/blob/master/rnndb/bus/pbus.xml): PBUS INTR bits, ROM_TIMINGS, PCI mirror position.
- [envytools rnndb bus/ptimer.xml](https://github.com/envytools/envytools/blob/master/rnndb/bus/ptimer.xml): PTIMER register list.
- [envytools rnndb memory/nv10_pfb.xml](https://github.com/envytools/envytools/blob/master/rnndb/memory/nv10_pfb.xml): CFG0, MEM_AMOUNT, REFCTRL, PRAMIN_WR_PROT, tile regions.
- [envytools rnndb memory/nv3_pfb.xml](https://github.com/envytools/envytools/blob/master/rnndb/memory/nv3_pfb.xml): PFB BOOT_0 and DEBUG_0 fields of earlier chips, NV4's RTL (`100300h`) and write-only SCRAMBLE table.
- [envytools rnndb io/pstraps.xml](https://github.com/envytools/envytools/blob/master/rnndb/io/pstraps.xml): strap fields and override bit.
- [NVIDIA nv4ref.h (Linux 2.6.15)](https://github.com/torvalds/linux/blob/v2.6.15/drivers/video/riva/nv4ref.h): NV4 strap RAM_WIDTH at bit 4.
- [nouveau dispnv04/arb.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/arb.c): CFG1 and strap bit 4 as FIFO arbitration inputs.
- [envytools MMIO map](https://envytools.readthedocs.io/en/latest/hw/mmio.html): block start addresses and chip ranges.
- [envytools PCI page](https://envytools.readthedocs.io/en/latest/hw/bus/pci.html): configuration mirror and NVIDIA registers.
- [envytools PCI BARs](https://envytools.readthedocs.io/en/latest/hw/bus/bars.html): BAR types and sizes, ROM shadow, RAMIN at the end of VRAM.
- [envytools PMC](https://envytools.readthedocs.io/en/latest/hw/bus/pmc.html): interrupt routing, enable semantics, endian switch.
- [envytools PBUS](https://envytools.readthedocs.io/en/latest/hw/bus/pbus.html): PBUS interrupts and DEBUG_1.
- [envytools PTIMER](https://envytools.readthedocs.io/en/latest/hw/bus/ptimer.html): rate formula, alarm, consistent reads.
- [envytools PSTRAPS](https://envytools.readthedocs.io/en/latest/hw/io/pstraps.html): strap sampling, meanings, crystal values.
- [envytools PRMA](https://envytools.readthedocs.io/en/latest/hw/bus/prma.html): RMA registers and signature.
- [envytools NV3 PCRTC](https://envytools.readthedocs.io/en/latest/hw/display/nv3/pcrtc.html): `CR38` RMA_MODE and port `3D0h`.
- [envytools nvhw/tile.c](https://github.com/envytools/envytools/blob/master/nvhw/tile.c): pitch validation and tile translation, including the NV15 swizzle.
- [envytools hwtest/nv10_tile.cc](https://github.com/envytools/envytools/blob/master/hwtest/nv10_tile.cc): CFG0 decoding for tiling, tile register masks and the STATUS word.
- [nouveau device/base.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c): BOOT_0 decoding, NV10 family, crystal selection, NV15 subdevice list.
- [nouveau mc/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/mc/nv04.c): interrupt map and PMC init.
- [nouveau timer/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/timer/nv04.c) and [regsnv04.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/timer/regsnv04.h): PTIMER programming.
- [nouveau bus/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bus/nv04.c) and [gpio/nv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/gpio/nv10.c): PBUS and GPIO interrupts.
- [nouveau pci/agp.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/pci/agp.c), [pci/base.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/pci/base.c), [pci/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/pci/nv04.c): AGP reset, configuration mirror, ROM shadow bit.
- [nouveau fb/nv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/fb/nv10.c) and [fb/ramnv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/fb/ramnv10.c): tile programming order, VRAM size and type.
- [nouveau devinit/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/nv04.c) and [devinit/nv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/nv10.c): POST detection and VRAM probe.
- [nouveau bios/base.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c), [bmp.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/include/nvkm/subdev/bios/bmp.h), [init.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/init.c), [i2c.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/i2c.c), [shadowrom.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/shadowrom.c): BMP fields, script lookup, init opcodes, PROM reads.
- [nouveau nouveau_bios.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nouveau_bios.c): BMP version rules, length and feature byte.
- [nouveau nouveau_reg.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nouveau_reg.h) and [dispnv04/nvreg.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h): register names (PAD, REF, PRE, CLOSE_PAGE2, PCI_NV_19/20) and block sizes.
- [nouveau instmem/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/instmem/nv04.c): PRAMIN window and the reserved VBIOS area.
- [Linux nvidiafb nv_setup.c](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/nvidia/nv_setup.c): crystal and VRAM size as xf86-video-nv reads them.
- [Linux pci_regs.h](https://github.com/torvalds/linux/blob/master/include/uapi/linux/pci_regs.h): PCI, AGP and PM bit definitions.
- [Linux intel-agp.c](https://github.com/torvalds/linux/blob/master/drivers/char/agp/intel-agp.c), [intel-agp.h](https://github.com/torvalds/linux/blob/master/drivers/char/agp/intel-agp.h), [generic.c](https://github.com/torvalds/linux/blob/master/drivers/char/agp/generic.c): 440BX GART setup, GTLB flush, entry mask, scratch-page entries, AGP mode negotiation.
- [Intel 82443BX datasheet](https://stuff.mit.edu/afs/sipb/contrib/doc/specs/unfiled/29063301.pdf): APBASE, NBXCFG, ERRCMD, ERRSTS, ACAPID, AGPSTAT, AGPCMD, AGPCTRL (reserved bits), APSIZE, ATTBASE.
- [VESA VBE 3.0 core functions](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf): PMInfoBlock, VbeInfoBlock capabilities and function numbers.
- [Bochs GeForce model](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/display/geforce.cc): RAMIN block size, RMA decoding and `CR1C` bit 7, for comparison.
- [Captured NV10 SDR PCI configuration](https://lkml.rescloud.iu.edu/hypermail/linux/kernel/0312.1/1256.html): measured NV10 header, PM and AGP values.
- [ASUS board manual](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v7700/v7700-103.pdf) and [board ROM dump](https://vccollection.ru/?page_id=7965): board and ROM image; ROM layout, scripts, tables and POST were read from the image by static disassembly.
- NVIDIA's Detonator 45.23 (Windows 98 `nvcore`) and ForceWare 71.86 (Linux kernel module), by static analysis: the media port's use of PMEDIA INTR and INTR_EN, and the PBUS interrupt code.
- NVIDIA's Detonator 6.50 (Windows 2000 `nv4_mini`), by static analysis: the PFB registers saved and restored across power changes (`nvHalMcPower_NV04`, `nvHalMcPower_NV10`) and NV4's `100300h` write (`nvHalFbControl_NV04`).
- [`vid_nv_pci.c`](../../src/video/nvidia/vid_nv_pci.c), [`vid_nv_pmc.c`](../../src/video/nvidia/vid_nv_pmc.c), [`vid_nv_pmedia.c`](../../src/video/nvidia/vid_nv_pmedia.c), [`vid_nv_pfb.c`](../../src/video/nvidia/vid_nv_pfb.c), [`vid_nv_mmio.c`](../../src/video/nvidia/vid_nv_mmio.c), [`src/chipset/intel_4x0.c`](../../src/chipset/intel_4x0.c), [`src/video/agpgart.c`](../../src/video/agpgart.c): emulator behaviour.
