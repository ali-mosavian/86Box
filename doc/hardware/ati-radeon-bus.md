# ATI Radeon R100 bus, memory, clocks and firmware

[Overview](ati-radeon.md) · Bus and memory · [Display](ati-radeon-display.md) · [CP](ati-radeon-cp.md) ·
[2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) · [Drivers](ati-radeon-drivers.md) ·
[Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

This chapter covers what sits between the host and the R100's engines: PCI and AGP configuration space, the three
BARs and the expansion ROM, the register aperture and its windows (the I/O BAR, MM_INDEX, the configuration mirror),
the CONFIG and bus-interface registers and the straps, the clock generator behind its PLL index, the memory
controller and the address space the engines see, the PCI GART and AGP, the host data path and its surfaces, the
bus-master DMA channels, the interrupt block, RBBM reset and the BIOS scratch registers. It ends with the video BIOS
(its tables, its init scripts, what POST does) and how the drivers bring the bus, memory and clocks up. The CRTC,
the pixel clock's use, the DACs, DDC and the overlay are in [Display](ati-radeon-display.md); the ring, indirect
buffers, RBBM status detail and WAIT_UNTIL in [CP](ati-radeon-cp.md); drawing in [2D](ati-radeon-2d.md),
[3D](ati-radeon-3d.md) and [TCL](ati-radeon-tcl.md).

Notation: `PCI 44h` is a configuration-space offset, `MMIO 1C38h` a byte offset in the register aperture, `PLL 0Ah`
a PLL register index, `VRAM 70000h` an offset in video memory, `MC E0000000h` an address in the memory controller's
space, `ROM 74h` an offset in the video BIOS image. R is read only, W write only, RW read/write, W1C write one to
clear. A reset of "?" is unknown; "(m)" marks the 86Box model's value where no board has been read; "(RRG)" the M6
RRG's default. Facts carry their source: "M6 RRG p. 2-NNN" (page footer), "M6 pinout", "M6 DSG", a traced driver,
"DDX" (xf86-video-ati 6.13.1), "Linux" (the DRM radeon driver), "dumps" (public register and lspci dumps of real
boards, see Sources), "model".

## Boards

| | Radeon 7000 PCI | Radeon 7200 AGP |
| --- | --- | --- |
| Chip, PCI id | RV100 (Radeon VE), `1002:5159` | R100 (Radeon DDR), `1002:5144` |
| Subsystem | `1002:013Bh`, ROM strap 74h-77h | `1002:001Ah` |
| PCI revision, CFG_ATI_REV_ID | 00h, 1 | 00h, 3 (m) |
| Class, interrupt | `030000h`, INTA | `030000h`, INTA |
| Bus | PCI 33 MHz, STATUS 0290h | AGP 1x/2x/4x with sideband, STATUS 02B0h |
| Memory | 32 or 64 MB (32 by default), one 64-bit DDR channel | 32 or 64 MB (64 by default), two 64-bit DDR channels |
| BAR0, `PCI 10h` | 128 MB prefetchable (AP_SIZE 00): two 64 MB frame-buffer apertures | same |
| BAR1, `PCI 14h` | 256 bytes of I/O: register offsets 00h-FFh | same |
| BAR2, `PCI 18h` | 64 KB: two 32 KB register apertures | 512 KB: the register file repeating |
| Expansion ROM, `PCI 30h` | 128 KB | 128 KB |
| Capabilities | PM at 50h (CAP_PTR 50h); AGP block at 58h, unlinked | AGP at 58h (CAP_PTR 58h), then PM at 50h |
| Reference clock | 27 MHz (XTALIN) | 27 MHz |
| Video BIOS | `radeon7000_pci.bin`: RV100 113-85534-101, built 2006-06-09 | `radeon7200_agp.bin`: 113-70702-100, built 2000-07-13 |
| Legacy decode | VGA I/O 3B0h-3DFh, A0000h-BFFFFh, option ROM at C0000h | same |
| 86Box device | `ati_radeon7000_pci` | `ati_radeon7200_agp` |

Sources: PCI values as lspci shows R100 and RV100 boards (dumps); ROM images; model (`vid_ati_radeon.c`). Two R100
boards in the dumps decode a 64 MB BAR0, which the AP_SIZE ROM strap allows (see [Straps](#straps)); BAR2 is 64 KB
on every RV100 and M6, 512 KB on every R100 (dumps).

The Rage 128 shares the PCI block (`vid_ati_pci.c`, see [ati-rage128.md](ati-rage128.md)): its subsystem strap is
at ROM 70h-73h, its ADAPTER_ID_W is write only, its BAR0 is 64 MB (local memory, then the AGP window), its BAR2
16 KB, and its PCI board lists only PM.

## Concepts

```
 CPU ─ PCI ─┬─ BAR0 128 MB ─ aperture 0 [0, 64 MB) ──┐
            │                aperture 1 [64, 128 MB) ┴─ HDP: surfaces, byte swap ─ VRAM offset (wraps)
            ├─ BAR1 256 B I/O ─ register offsets 00h-FFh ──┐
            ├─ BAR2 ─ register aperture 0, 1 (32 KB each) ─┼─ register file (32 KB)
            │         MM_INDEX / MM_DATA ──────────────────┘   MM_APER set: VRAM instead
            │         CLOCK_CNTL_INDEX / CLOCK_CNTL_DATA ───── PLL file (64 dwords)
            └─ ROM BAR 128 KB ─ video BIOS
 CP, DMA, 2D, 3D, TCL ─ MC address (32 bits) ─┬─ MC_FB_LOCATION window ─ VRAM
                                              ├─ MC_AGP_LOCATION window ─ AGP_BASE + offset, AGP bus
                                              └─ elsewhere ─ PCI GART (AIC_*) ─ system bus
```

- A register is a byte offset in one 32 KB file. BAR2, the I/O BAR (offsets below 100h), MM_INDEX/MM_DATA and the
  CP's type-0 packets all reach the same file (M6 RRG pp. 2-14, 2-15; model).
- The clock generator's registers are a separate space of 64 dwords, reached only through CLOCK_CNTL_INDEX and
  CLOCK_CNTL_DATA (M6 RRG p. 2-42).
- The host reaches video memory through BAR0 by offset. The engines reach it through the memory controller (MC),
  whose 32-bit space places video memory, the AGP window and the bus (M6 RRG pp. 2-66, 2-69).

## PCI configuration space

### Header

| PCI | Name | Access | Value | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 00h | VENDOR_ID | R | 1002h | ATI |
| 02h | DEVICE_ID | R | 5159h, 5144h | RV100, R100. The R100 also exists as 5145h-5147h, the RV100 as 515Ah (Linux pciids) |
| 04h | COMMAND | RW | 0080h | IO_ACCESS_EN [0], MEM_ACCESS_EN [1], BUS_MASTER_EN [2], PAL_SNOOP_EN [5], SERR_EN [8], FAST_B2B_EN [9]; SPECIAL [3], MWI [4], PARITY [6] read 0; AD_STEPPING [7] reads 1 |
| 06h | STATUS | R, W1C | 0290h, 02B0h | CAP_LIST [4] 1, 66 MHz [5] (AGP board only), FAST_BACK [7] 1, DEVSEL [10:9] 1 (medium); error bits [15:11] (target and master aborts, SERR, parity): RECEIVED_TARGET_ABORT [12] and RECEIVED_MASTER_ABORT [13] RW, cleared by writing 1 (PCI 2.2). The model sets [13] when the chip's PCI bus-master cycle (through the PCI GART or past it) reaches an address nothing answers (`master_abort_tests`); the rest read 0. The RRG gives 66 MHz [5] default 1 |
| 08h | REVISION_ID | R | 00h | MAJOR [7:4], MINOR [3:0]. 00h on every board in the dumps; the stepping is CFG_ATI_REV_ID |
| 09h | PROG_IF | R | 00h | |
| 0Ah | SUB_CLASS | R | 00h | 00h VGA compatible; 80h (other display) when the VGA_DISABLE strap is set (M6 RRG p. 2-5) |
| 0Bh | BASE_CLASS | R | 03h | display controller |
| 0Ch | CACHE_LINE | RW | 00h | |
| 0Dh | LATENCY | RW | 00h | |
| 0Eh | HEADER | R | 00h | |
| 0Fh | BIST | R | 00h | |
| 10h | MEM_BASE (BAR0) | RW | 00000008h | Base [31:27] (128 MB; AP_SIZE 01 [31:28], 10 [31:26]), PREFETCH [3] 1, 32-bit memory. The RRG gives [31:25] (the M6's 32 MB) |
| 14h | IO_BASE (BAR1) | RW | 00000001h | Base [31:8], [0] I/O space |
| 18h | REG_BASE (BAR2) | RW | 00000000h | Base [31:16] on the RV100 (64 KB), [31:19] on the R100 (512 KB); not prefetchable |
| 1Ch-28h | | R | 0 | unused |
| 2Ch | ADAPTER_ID | R | strap | SUBSYS_VEN_ID [15:0], SUBSYS_ID [31:16]: loaded from ROM 74h-77h after reset, then whatever ADAPTER_ID_W writes (M6 pinout p. 2-27) |
| 30h | BIOS_ROM | RW | 00000000h | BIOS_ROM_EN [0], BASE [31:17] (128 KB); reads 0 without a ROM (m) |
| 34h | CAP_PTR | R | 50h, 58h | first capability: PM on the PCI board, AGP on the AGP board |
| 3Ch | INTERRUPT_LINE | RW | FFh | |
| 3Dh | INTERRUPT_PIN | R | 01h | INTA (dumps; the RRG field lists 0) |
| 3Eh | MIN_GNT | R | 08h | |
| 3Fh | MAX_LAT | R | 00h | |
| 4Ch | ADAPTER_ID_W | RW | strap | writable alias of 2Ch for a motherboard chip without ROM; reads back on these boards (a Diamond board's raw dump repeats the subsystem at 4Ch) |
| 50h-57h | PM capability | | | [below](#power-management-pci-50h-57h) |
| 58h-63h | AGP capability | | | [below](#agp-pci-58h-63h) |

Sources: M6 RRG pp. 2-2 to 2-9; dumps; model (`vid_ati_pci.c`). Every RW field resets to 0 except INTERRUPT_LINE.

### Capability list

```
7200 AGP:  CAP_PTR 58h ─► AGP (ID 02h, next 50h, v2.0) ─► PM (ID 01h, next 00h)
7000 PCI:  CAP_PTR 50h ─► PM (ID 01h, next 00h)          AGP block still at 58h (next 50h), not in the list
```

The M6 RRG gives CAP_PTR 50h (p. 2-6) and AGP next 50h (p. 2-14): the PCI strap's view. AGP boards read 58h
(dumps). The PCI board keeps the AGP block, with no rates, behind the end of the list (dumps).

### Power management, PCI 50h-57h

| PCI | Name | Access | Value | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 50h | PMI_CAP_ID | R | 01h | |
| 51h | PMI_NXT_CAP_PTR | R | 00h | last |
| 52h | PMI_PMC_REG | R | 0602h | version [2:0] 2 (PCI PM 1.1), D1 [9] and D2 [10] supported, no PME |
| 54h | PMI_STATUS | RW | 0000h | POWER_STATE [1:0] D0-D3; PME_EN [8], DATA_SELECT [12:9], DATA_SCALE [14:13], PME_STATUS [15] |
| 57h | PMI_DATA | R | 00h | |

Sources: M6 RRG pp. 2-28, 2-29; dumps (`01 00 02 06`). The model keeps POWER_STATE only, takes D1 and D2 only as the
PMC allows (PCI PM 1.1 §3.2.4) and ignores the other fields, PMI_DATA among them; the MMIO mirror F54h reads PMCSR and
is read only (`pmcsr_tests`). Outside D0 the DAC powers down by itself (M6 RRG
p. 2-20; [Display](ati-radeon-display.md#dac_cntl-mmio-58h)). In D3hot the chip answers configuration cycles only
(PCI PM 1.1): the BARs, the expansion ROM and the VGA ports and window close until D0. The display resets
DISP_PWR_MAN selects for a move from D3hot to D0 are not modelled: the registers keep their values.

### AGP, PCI 58h-63h

| PCI | Name | Access | Value | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 58h | AGP_CAP_ID | R | 00205002h | CAP_ID [7:0] 02h, NEXT_PTR [15:8] 50h, MINOR [19:16] 0, MAJOR [23:20] 2 |
| 5Ch | AGP_STATUS | R | 2F000207h, 2F000200h | RATE_1X [0], RATE_2X [1], RATE_4X [2], SBA [9] 1, RQ [31:24] 2Fh (48 requests). The PCI board reports no rate |
| 60h | AGP_COMMAND | RW | 00000200h | DATA_RATE [2:0] one-hot, AGP_EN [8], SBA_EN [9] reads 1, RQ_DEPTH [31:24]: writable mask FF000107h, the RRG's RW fields; its MMIO mirror F60h is read only (RRG `:R`) |

Sources: M6 RRG pp. 2-13, 2-14; dumps (00000200h after POST). The OS's AGP driver writes AGP_COMMAND; see [AGP](#agp).
The rate has nothing to time in the model (`agp_regs_tests`).

### Placing the BARs

Sizing writes FFFFFFFFh and reads back: BAR0 F8000008h (AP_SIZE 01 F0000008h, 10 FC000008h), BAR1 FFFFFF01h, BAR2 FFFF0000h (7000) or FFF80000h (7200),
ROM BAR FFFE0001h (model, `config_tests`, `r100_agp_tests`). Memory decode (BAR0, BAR2) opens with COMMAND [1] and a
non-zero base, I/O decode with COMMAND [0]; the ROM follows its BAR and BIOS_ROM_EN (model, `ap_size_tests`).

Example: a 64 MB RV100 whose BIOS placed BAR0 at F0000000h reads CONFIG_APER_0_BASE F0000000h, CONFIG_APER_1_BASE
F4000000h, CONFIG_APER_SIZE 04000000h and CONFIG_REG_1_BASE = BAR2 + 8000h (dumps).

### Configuration mirror, MMIO F00h-FFFh

MMIO F00h + n reads configuration byte n. The RRG lists the capability registers here (AGP_COMMAND at MMIO F60h,
read only; M6 RRG p. 2-13). The model ignores every write to the mirror (`register_tests`).

## Register aperture

### Map

| MMIO | Block | Chapter |
| --- | --- | --- |
| 0000h-00FFh | MM_INDEX, MM_DATA, CLOCK_CNTL_*, BIOS scratch, BUS_CNTL, HI_STAT, GEN_INT_*, CRTC_GEN_CNTL and DAC_CNTL (50h-5Ch), DDC pads (60h-6Ch), multimedia I2C (90h-98h), CONFIG (E0h-FFh), RBBM_CNTL, RBBM_SOFT_RESET | here; CRTC, DAC, DDC in [Display](ati-radeon-display.md) |
| 0100h-01FFh | CONFIG apertures, TEST_DEBUG, HDP, MC, AGP, pads, SEPROM, AIC (PCI GART), MEDIA scratch | here |
| 0200h-03FFh | CRTC, cursor, panel, DISPLAY_BASE_ADDR (23Ch); CRTC2 | [Display](ati-radeon-display.md) |
| 0400h-05FFh | OV0 overlay; subpicture | [Display](ati-radeon-display.md) |
| 0700h-07FFh | CP ring and queue control; GUI and video DMA (780h-7B4h) | [CP](ati-radeon-cp.md); DMA here |
| 0800h-09FFh | TV out; video capture | not modelled |
| 0B00h-0BFFh | surfaces | here |
| 0C00h-0C50h | VIP host port | not modelled (technical reference) |
| 0D00h-0DFFh | display miscellany, OV0 colour (LIN_TRANS, GAMMA) | [Display](ati-radeon-display.md) |
| 0E00h-0EFFh | RBBM status and mirrors, command FIFO | [CP](ati-radeon-cp.md) |
| 0F00h-0FFFh | PCI configuration mirror | here |
| 1000h-13FFh | CP queue windows (CSQ primary 1000h-11FCh, indirect 1300h-13FCh) | [CP](ati-radeon-cp.md) |
| 1400h-17FFh | 2D engine; WAIT_UNTIL (1720h), ISYNC_CNTL (1724h), RBBM_STATUS mirror (1740h); SCRATCH_REG0-5 (15E0h) | [2D](ati-radeon-2d.md), [CP](ati-radeon-cp.md) |
| 1800h-1FFFh | 3D: RB3D, RE, PP, texture units | [3D](ati-radeon-3d.md) |
| 2000h-2FFFh | SE and TCL | [TCL](ati-radeon-tcl.md) |
| 3000h-34FFh | 3D (3230h-3294h); RB2D_DSTCACHE_CTLSTAT (342Ch) | [3D](ati-radeon-3d.md), [2D](ati-radeon-2d.md) |

Sources: M6 RRG register index; the 3D ranges from the open-source drivers' register lists (Mesa, DDX); model.

In the model a block claims its ranges (order: bus, clock, MC, GPIO, I2C, interrupts, GART, DMA, CP, 2D, 3D, TCL,
surfaces, display, OV0); each declared register has a reset value and a writable mask. Every other offset keeps
what is written and is traced once as "unclaimed" (`vid_ati_regs.c`). Accesses are dwords with byte lanes: a byte
or word write changes only its lanes, and an access that crosses a dword goes a byte at a time.

### BAR2 and register aperture 1

BAR2 holds two 32 KB register apertures, 0 at BAR2 and 1 at BAR2 + 8000h (CONFIG_REG_1_BASE, CONFIG_REG_APER_SIZE
8000h; M6 RRG p. 2-7; dumps). The R100's 512 KB BAR2 repeats the file every 32 KB (model: offset = (address − BAR2)
mod 8000h; `r100_agp_tests` reads BIOS_0_SCRATCH at BAR2 + 48010h). The DDX maps the whole BAR; Linux KMS sends
offsets at or above max(BAR2 length, 10000h) through MM_INDEX (Linux radeon_device.c, DDX radeon_driver.c).

### I/O BAR

The 256 I/O ports reach register offsets 00h-FFh (M6 RRG marks these "IOReg"). The video BIOS uses the I/O BAR
only: below 100h directly, the rest through MM_INDEX/MM_DATA at ports +0 and +4 (7000 VBIOS trace). Linux KMS uses
it only for AtomBIOS callbacks.

### MM_INDEX and MM_DATA

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0000h | MM_INDEX | RW | 0 | MM_ADDR [30:0] byte offset; MM_APER [31]: 0 register file, 1 linear aperture 0 (video memory) |
| 0004h | MM_DATA | RW | ? | the dword MM_INDEX selects; a byte or word access reaches its lanes of it |

Sources: M6 RRG pp. 2-14, 2-15; model (`register_tests`). With MM_APER the model reaches VRAM at MM_ADDR rounded
down to a dword, plus the lane. Users: the video BIOS (every register at 100h and above, and its VRAM sizing),
Linux KMS for offsets beyond BAR2, Linux COMBIOS RAM probing.

```
MM_INDEX = 00000154h      MM_DATA reads MEM_INIT_LATENCY_TIMER
MM_INDEX = 80200000h      MM_DATA reaches VRAM 200000h (2 MB), as the 7200 BIOS's sizing does
```

## CONFIG registers

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 00E0h | CONFIG_CNTL | RW | 00010100h (RV100), 00030100h (R100, m) | APER_REG_ENDIAN [5:4] RW (stored, no effect, m); CFG_VGA_RAM_EN [8] R, a copy of GENMO_WT VGA_RAM_EN (MISC bit 1); CFG_VGA_IO_DIS [9] RW, turns the legacy VGA I/O decode off; CFG_ATI_REV_ID [19:16] R, the stepping (Linux: A11 0, A12 1, A13 2). Writable mask 230h (m) |
| 00E4h | CONFIG_XSTRAP | R | straps | The pin straps as latched, see [Straps](#straps). 00600000h on an AGP RV100, 0 on an M6 (dumps); 05600000h on the 7000, 00600000h on the 7200 (m) |
| 00E8h | CONFIG_BONDS | R | 0 | 0 on every dump |
| 00F8h | CONFIG_MEMSIZE | RW | 0 | CONFIG_MEMSIZE [28:24]: the memory size in bytes, 16 MB steps. POST writes it; drivers read it as the size and, when non-zero, as "the BIOS has run" |
| 0100h | CONFIG_APER_0_BASE | R | BAR0 | [31:25] the first frame-buffer aperture |
| 0104h | CONFIG_APER_1_BASE | R | BAR0 + CONFIG_APER_SIZE | [31:24] |
| 0108h | CONFIG_APER_SIZE | R | 04000000h | [27:24] each aperture's size: half of BAR0 (m) |
| 010Ch | CONFIG_REG_1_BASE | R | BAR2 + 8000h | REG_APER_1_SELECT [15] 1, REG_1_BASE [31:16] |
| 0110h | CONFIG_REG_APER_SIZE | R | 00008000h | [15:0] |
| 0114h | CONFIG_MEMSIZE_EMBEDDED | R | 0 | |

Sources: M6 RRG pp. 2-6, 2-7, 2-387; dumps (CONFIG_CNTL 00010100h on an RV100 "QY", 00030100h on an M6;
CONFIG_MEMSIZE 04000000h on 64 MB boards); model (`config_block_tests`, `strap_tests`, `memory_tests`). The read-only registers
ignore writes. Linux sets or clears CFG_VGA_IO_DIS to switch a card's legacy decode (r100_vga_set_state).

### Straps

Pin straps are latched while reset is held and read back in CONFIG_XSTRAP (M6 DSG pp. 45-50; M6 pinout p. 2-27):

| Strap | Pins | CONFIG_XSTRAP | Meaning |
| --- | --- | --- | --- |
| VGA_DISABLE | GPIO[7] | [0] | no VGA: the chip enumerates as an extended-mode controller |
| ENINTB | | [3] | interrupt enable (RRG; no further text) |
| AGPSKEW | GPIO[1:0] | [7:6] | AGP 1x clock phase against PCICLK |
| X1CLK_SKEW | GPIO[3:2] | [9:8] | phase between the 1x and 2x clocks |
| ID_DISABLE | GPIO[8] | [14] | the chip ignores configuration cycles |
| AP_SIZE | ROM 73h | [17:16] | BAR0 size, from the ROM |
| ROMIDCFG | GPIO[13:11] | [22:20] | 0, 1 no ROM (CHG_ID 0, 1); 4 parallel ROM; 5 AT25F1024, 6 ST, 7 ISSI serial ROM; with a ROM the chip reads its ROM straps |
| BUSCFG | GPIO[6:4] | [26:24] | 000-011 AGP (4x at 1.5 V or 1x/2x at 3.3 V, IDSEL AD16 or AD17 by GPIO[4]), 100 PCI 66 MHz, 101 PCI 33 MHz, 110-111 AGP 1x on the reference clock |

With a ROM attached the chip then reads these ROM straps (M6 pinout pp. 2-25, 2-26):

| ROM | Strap | 7000 | 7200 |
| --- | --- | --- | --- |
| 70h [2:0], [6:4] | AGPVCOGAIN, AGPCPGAIN: the AGP PLL's VCO and charge-pump gains | 47h | 47h |
| 71h | APAD_STRENGTH3_3V: N-MOS [7:4], P-MOS [3:0] impedance of the 3.3 V pads | BFh | BFh |
| 72h | APAD_STRENGTH1_5V: the same for 1.5 V (AGP 4x) | 8Eh | 8Eh |
| 73h [0] | CHG_ID: picks one of two device ids | 0 | 0 |
| 73h [5:4] | AP_SIZE: 00 128 MB, 01 256 MB, 10 64 MB | 00 | 00 |
| 74h-75h | SUBSYS_VEN_ID | 1002h | 1002h |
| 76h-77h | SUBSYS_ID | 013Bh | 001Ah |

After reset the chip latches the pin straps, reads the ROM straps, lets the AGP PLL lock for 8192 PCICLKs (skipped
when BUSCFG selects no PLL clock, as PCI 33 MHz does), and answers configuration cycles 12 PCICLKs later (M6 pinout
Table 2-26, p. 2-27). The model takes the subsystem from ROM 74h-77h, or 1002h and the device id with no ROM.
CONFIG_XSTRAP reads the board's pins (BUSCFG 101 on the 7000, a PCI 33 MHz board; 000 on the 7200, an AGP 4x one;
ROMIDCFG 110, the serial ROM), VGA_DISABLE on a secondary card and AP_SIZE from ROM 73h. BAR0 decodes the size
AP_SIZE gives at reset, each aperture half of it (`ap_size_tests`).

## Bus interface

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0030h | BUS_CNTL | RW | 880F4041h (RRG) | DBL_RESYNC [0], MSTR_RESET [1] W, FLUSH_BUF [2] W, STOP_REQ_DIS [3], READ_COMBINE_EN [4], WRT_COMBINE_EN [5], BUS_MASTER_DIS [6], BIOS_ROM_WRT_EN [7], PREFETCH_MODE [9:8], VGA_PREFETCH_EN [10], SGL_READ_DISABLE [11], BIOS_DIS_ROM [12], PCI_READ_RETRY_EN [13], AGP_AD_STEPPING_EN [14], PCI_WRT_RETRY_EN [15], RETRY_WS [19:16], MSTR_RD_MULT [20], MSTR_RD_LINE [21], SUSPEND [22], LAT_16X [23], RD_DISCARD_EN [24], ENFRCWRDY [25], MSTR_WS [26], PARKING_DIS [27], MSTR_DISCONNECT_EN [28], SERR_EN [29], READ_BURST [30], RDY_READ_DLY [31] |
| 0034h | BUS_CNTL1 | RW | 000000F0h (RRG) | PMI_IO/MEM/BM/INT_DISABLE [3:0], BUS2_STALE_DATA_TIMER [7:4], BUS2 coherency disables [11:8] (VGA register, VGA memory, HDP register, GUI initiator), MOBILE_PLATFORM_SEL [27:26], SEND_SBA_LATENCY [30:28], AGPCLK_VALID [31] |
| 004Ch | HI_STAT | RW | 0 (RRG) | HI_STAT [2:0]; AGP_BUSY [3] R |
| 0160h | BM_STATUS | R | 0 (RRG) | bus-master status (no fields given) |
| 0164h | PAD_AGPINPUT_DELAY | RW | 0 (RRG) | AGP input pad delays [31:0] |
| 0168h | PAD_CTLR_STRENGTH | RW | 00010000h (RRG) | N/P_STRENGTH_READ_BACK [7:0] R, N/P_MANUAL_STRENGTH [15:8], PAD_MANUAL_OVERRIDE [16], TEST_OUT [17] R, DUMMY_OUT [18] R, HI_IO controls and overrides [28:19]; both BIOSes clear [16] and set 1200h |
| 016Ch | PAD_CTLR_UPDATE | RW | 08180616h (RRG) | UPDATE_RATE [4:0], SAMPLE_DELAY [12:8], INC_THRESHOLD [20:16], DEC_THRESHOLD [28:24] |
| 0174h | AGP_CNTL | RW | 0 (RRG) | MAX_IDLE_CLK [7:0], HOLD_RD_FIFO [8], HOLD_RQ_FIFO [9], EN_2X_STBB [10], FORCE_FULL_SBA [11], SBA_DIS [12], AGP_REV_ID [13], REG_CRIPPLE_AGP4X [14], REG_CRIPPLE_AGP2X4X [15], FORCE_INT_VREF [16], PENDING_SLOTS_VAL [18:17], PENDING_SLOTS_SEL [19], EN_EXTENDED_AD_STB_2X [20], DIS_QUEUED_GNT_FIX [21], EN_RDATA2X4X_MULTIRESET [22], EN_RBFCALM [23], FORCE_EXT_VREF [24], DIS_RBF [25], AGP_MISC [31:26] |
| 01C0h | SEPROM_CNTL1 | RW | 04FF0000h (RRG) | command bits [5:0], READY_BUSY [7] R, SEPROM_BUSY [8] R, BCNT_OVER_WTE_EN [9], RB_MASKB [10], SOFT_RESET [11], STATE_IDLEb [12] R, BYTE_CNT [23:16], SCK_PRESCALE [31:24]: serial ROM clock period = (prescale + 1) × 2 system clocks |
| 0038h, 003Ch | MEM_VGA_WP_SEL, MEM_VGA_RP_SEL | RW | 0 (RRG) | the VGA window's write and read pages while CRTC_EXT_CNTL.VGA_MEM_PS_EN is set: two 32 KB page numbers, [11:0] for A0000h-A7FFFh and [27:16] for A8000h-AFFFFh ([VGA window pages](#vga-window-pages)); 00010000h on a dump |

Sources: M6 RRG pp. 2-10 to 2-16, 2-336, 2-394; dumps; ROM tables; model (`bus_cntl1_tests`, `bus_cntl_tests`,
`bios_dis_rom_tests`, `pad_tests`, `vga_page_tests`). The model declares BUS_CNTL (MSTR_RESET and FLUSH_BUF read 0;
BIOS_DIS_ROM unmaps the ROM BAR), BUS_CNTL1 (writable mask FC000FFFh), HI_STAT, BM_STATUS, SEPROM_CNTL1, the pad
registers and MEM_VGA_WP_SEL and _RP_SEL (writable mask 0FFF0FFFh);
AGP_BUSY, BM_STATUS, the serial ROM's status bits and the pad readbacks read 0, the bus and ROM idle. The others
keep what is written. BUS_MASTER_DIS gates bus mastering (below).

Notes:
- Both BIOSes write BUS_CNTL 5133A3B0h (ROM ASIC_INIT_1): bus mastering on (BUS_MASTER_DIS 0), read and write
  combining, PREFETCH_MODE 3, read and write retries, RETRY_WS 3, MSTR_RD_MULT, MSTR_RD_LINE, RD_DISCARD_EN,
  MSTR_DISCONNECT_EN, READ_BURST. The 7000's then clears READ_COMBINE_EN. A dump reads 5133A3B0h.
- Bus mastering needs COMMAND's BUS_MASTER_EN [2] set and BUS_MASTER_DIS clear (M6 RRG pp. 2-2, 2-10; PCI 2.2,
  6.2.2); BUS_MASTER_DIS resets 1. Closed, nothing the chip does reaches the bus, the PCI GART's page table reads
  included; video memory is reached. The CP holds before a packet it would fetch from the bus and goes on at the
  COMMAND or BUS_CNTL write that opens both ([CP](ati-radeon-cp.md#cp-address-space); `bus_master_gate_tests`).
- Traces: the machine BIOS writes COMMAND 87h at POST. ATI 4.13.7189 and Catalyst 6.2 (Windows 98), Catalyst
  6.13.3276 and XP's in-box driver keep it, and write BUS_CNTL only with BUS_MASTER_DIS clear (5133A390h, 5133A1B0h,
  5133A190h, 5133A1A0h, 5133A180h), before and after the CP starts. Linux KMS closes both only around a GPU reset
  (r100_bm_disable, r100_enable_bm).
- Linux and the DDX clear BUS_MASTER_DIS before the CP runs. BIOS_DIS_ROM must be clear for the ROM BAR to return
  the image; to read the ROM of a card the BIOS did not run, Linux sets SEPROM_CNTL1 SCK_PRESCALE 0Ch and clears
  BIOS_DIS_ROM (Linux radeon_bios.c).
- BUS_CNTL1: Linux and the DDX name [4] WAIT_ON_LOCK_EN and [5] BUS2_IMMEDIATE_PMI_DISABLE where the RRG has the
  stale-data timer. NetBSD writes F0h, the RRG default; a dump reads F0h. The 7000's ASIC_INIT_2 sets
  AGPCLK_VALID and MOBILE_PLATFORM_SEL 1 (BUS_CNTL1 & 73FFFFFFh | 84000000h).
- AGP_CNTL: the DDX names [5:0] AGP_APER_SIZE (00h 256 MB to 3Fh 4 MB), which the RRG's MAX_IDLE_CLK [7:0]
  contradicts. On parts before the R200 the DDX and Linux OR in 000E0000h as a "hardware bug workaround"; by the
  RRG's fields that is PENDING_SLOTS_SEL with PENDING_SLOTS_VAL 3. The 7000's own ASIC_INIT_2 does the same:
  AGP_CNTL & FFEFFF00h | 001E0000h. Dumps read 00100000h after POST and 001E0000h under the DRI.

### VGA window pages

While CRTC_EXT_CNTL.VGA_MEM_PS_EN [19] is set, MEM_VGA_WP_SEL and MEM_VGA_RP_SEL page the A0000h window's two 32 KB
halves for writes and for reads, each "into 128 MByte video memory" on 32 KB boundaries (M6 RRG pp. 2-213, 2-336).
Clear, the window is the VGA's own. Both BIOSes clear VGA_MEM_PS_EN and VGA_ATI_LINEAR at every INT 10h mode set
and set VGA_MEM_PS_EN for their paged modes, with VGA_ATI_LINEAR and chain 4 for the packed ones (RE: 7000
C000:6C84, C000:6CD9-6D14; 7200 C000:60A0, C000:60E0-610F). Their VBE window function (4F05h) reads VGA_ATI_LINEAR
and writes pages 2N and 2N+1 for 64 KB window N with it, 8N and 8N+4 without (RE: 7000 C000:4FCA, 7200 C000:4789):
a page is 32 KB of memory, which the linear window reaches byte for byte and the planar window spreads over four
planes, 8 KB of the window. The 7000's VBE memory clear pages its 64 KB windows as 2N and 2N+1 (C000:4E1B).

The two clears differ in extent. The 7000 clears (rows × character height × columns × 16) / 64 KB windows from
its mode table, scaled by depth, plus one (C000:4DE6-4E3C): 10 windows (640 KB) for 101h, 8 for 100h. The 7200
counts CONFIG_MEMSIZE in 64 KB windows (C000:13F2, 1024 for 64 MB) with a byte page counter, so it clears the
first 8 MB eight times. PC Player triple-buffers (in 101h, 4F07h starts at lines 0, 480 and 960: 900 KB) and draws
only its status line's glyph pixels, so on the 7000 the line on its third page shows what the last program left
there and on the 7200 it is clean (trace). This is the BIOSes' behaviour, not the model's.

The page select setup sits behind the CR12 mirror probe ([Display](ati-radeon-display.md#vga-crtc-mirror-bits)):
with the probe failed, BIOS_0_SCRATCH bit 7 skips it and the VBE modes run with CRTC_EXT_CNTL 00008000h, every
banked access in the first 64 KB. With the mirror, VGA_MEM_PS_EN is set after all 53 VBE 4F02h sets on both boards:
00088048h on the 7000 and 00080048h on the 7200 for the packed modes (VGA_ATI_LINEAR under the extended display),
VGA_ATI_LINEAR clear for the three 4 bpp planar ones. The window then pages in extended modes as in VGA ones (trace;
`vga_page_tests`).

## Clocks

### PLL index window

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0008h | CLOCK_CNTL_INDEX | RW | 0 | PLL_ADDR [5:0], PLL_WR_EN [7] (CLOCK_CNTL_DATA writes reach the PLL only while set), PPLL_DIV_SEL [9:8] (the pixel PLL divider set in extended modes). Writable mask 3BFh (m) |
| 000Ch | CLOCK_CNTL_DATA | RW | ? | the PLL register PLL_ADDR selects |

Sources: M6 RRG p. 2-42; model (`register_tests`). Driver rules (DDX radeon_driver.c, Linux r100.c):
- RV100, RS100, RS200: wait 5 ms after every CLOCK_CNTL_DATA access, "or the chip could hang" (CHIP_ERRATA_PLL_DELAY).
- RV200, RS200: after every CLOCK_CNTL_INDEX write, read CLOCK_CNTL_DATA and CRTC_GEN_CNTL (PLL_DUMMYREADS).

The model keeps the PLL file as 64 dwords; undeclared indices keep what is written and are traced as "unclaimed".

### PLL registers

| PLL | Name | Reset | Fields and behaviour |
| --- | --- | --- | --- |
| 01h | CLK_PIN_CNTL | 00008005h (RRG) | OSC_EN [0], XTL_LOW_GAIN [2], DONT_USE_XTALIN [4], SLOW_CLOCK_SOURCE [5], CG_CLK_TO_OUTPIN [11], CG_COUNT_UP_TO_OUTPIN [12], SCLK_DYN_START_CNTL [15], XTALIN_ALWAYS_ONb [19], PWRSEQ_DELAY [31:24]. Dumps read 8005h |
| 02h | PPLL_CNTL | 00006403h | [below](#pixel-pll) |
| 03h | PPLL_REF_DIV | 0000003Fh | [below](#pixel-pll) |
| 04h-07h | PPLL_DIV_0-3 | 1BBh, 1F2h, 1BBh, 1BBh | [below](#pixel-pll) |
| 08h | VCLK_ECP_CNTL | 0 (RRG) | VCLK_SRC_SEL [1:0]: 0 CPUCLK (the bus clock), 1 PSCANCLK, 2 BYTE_CLK, 3 the PPLL; VCLK_INVERT [4]; PIXCLK_ALWAYS_ONb [6]; PIXCLK_DAC_ALWAYS_ONb [7]; ECP_DIV [9:8] (0 VCLK, 1 VCLK/2, for pixel clocks above 175 MHz); ECP_FORCE_ON [18]; SUBCLK_FORCE_ON [19] (p. 2-62). Linux's DAC load detection sets the two ALWAYS_ONb bits (radeon_legacy_encoders.c). The model gates no pixel clock |
| 09h | HTOTAL_CNTL | ? | [Display](ati-radeon-display.md) |
| 0Ah | M_SPLL_REF_FB_DIV | 0 (RRG) | REF_DIV [7:0], MPLL_FB_DIV [15:8], SPLL_FB_DIV [23:16], MPLL_REF_SRC_SEL [24]; [31:25] read 0 (p. 2-46). The DDX calls it X_MPLL_REF_FB_DIV |
| 0Bh | AGP_PLL_CNTL | 58000200h (RRG) | the AGP PLL: SLEEP [0], RESET [1], XSEL [3:2], TST_EN [4], TCPOFF [5], TVCOMAX [6], REF_SKEW [9:7], FB_SKEW [12:10], X0-X4 clock skews [24:13], PUMP_GAIN [27:25], VCO_GAIN [30:28]. With a ROM the gains load from ROM 70h (pinout Table 2-27): 78000200h on both boards |
| 0Ch | SPLL_CNTL | 04006403h (RRG) | SLEEP [0], RESET [1] (either set: no SPLL clock), TST_EN [2], REFCLK_SEL [4], FBCLK_SEL [5], TCPOFF [6], TVCOMAX [7], PCP [10:8], PVG [13:11], PDC [15:14], X1_CLK_SKEW [18:16], X2_CLK_SKEW [22:20], SPLL_MODE [27:24], MYCLK_SOURCED_FROM_SPLL_SEL [29:28], ENABLE_MYCLK_FROM_SPLL [30] |
| 0Dh | SCLK_CNTL | FFFFFFF8h (RRG) | SCLK_SRC_SEL [2:0] (below); per-block MAX_DYN_STOP_LAT [14:3] (CP, HDP, TV, E2, SE, IDCT, VIP, RE, PB, TAM, TDM, RB); FORCE_DISP2 [15], FORCE_CP [16], HDP [17], DISP1 [18], TOP [19], E2 [20], SE [21], IDCT [22], VIP [23], RE [24], PB [25], TAM [26], TDM [27], RB [28], TV_SCLK [29], SUBPIC [30], OV0 [31]: each keeps its block's clock running. The 7000's DYN_CLK_1 table writes 00000002h after POST (trace) |
| 0Eh | MPLL_CNTL | 04006403h (RRG) | RESET [0], SLEEP [1] (either set: no MPLL clock), then SPLL_CNTL's layout; MPLL_MODE [27:24] |
| 0Fh | MDLL_CKO | 0000805Bh (RRG, m) | the memory clock DLLs: MCKOA [15:0] (p. 2-53): SLEEP [0], RESET [1], RANGE [3:2], ERSTA_SOUTSEL [5:4], FB_SEL [7:6], REF_SKEW [10:8], FB_SKEW [14:12], BP_SEL [15]; MCKOB [31:16] the same (radeonfb), reset 0 as no source gives it. Bits 11 and 27 read 0. The 7200's BIOS writes 033F033Fh |
| 10h | MDLL_RDCKA | 800B800Bh (RRG) | the read strobe DLLs MRDCKA0 [15:0] and MRDCKA1 [31:16]: SLEEP, RESET, RANGE [3:2], REF_SEL [5:4], FB_SEL [7:6], REF_SKEW [10:8], SINSEL [11], FB_SKEW [14:12], BP_SEL [15] (p. 2-53) |
| 11h | MDLL_RDCKB | 0 (m) | MRDCKB0 and MRDCKB1, MDLL_RDCKA's layout for channel B (radeonfb's include/video/radeon.h); not in the RRG or the DDX, so no reset: 0. The 7200's BIOS writes 08830883h |
| 12h | MCLK_CNTL | 00350000h (RRG) | MCLKA_SRC_SEL [2:0], YCLKA_SRC_SEL [6:4] (below); FORCE_MCLKA [16], FORCE_MCLKB [17], FORCE_YCLKA [18], FORCE_YCLKB [19], FORCE_MC [20], FORCE_AIC [21]; MRDCKA0/1_SOUTSEL [27:24]. [17] and [19] are R100 (DDX) |
| 13h | PLL_TEST_CNTL | 00000200h | [below](#test-counter) |
| 14h | CLK_PWRMGT_CNTL | 00E87000h (RRG, m) | [below](#clock-power-management) |
| 15h | PLL_PWRMGT_CNTL | 0007C000h (RRG) | [below](#clock-power-management) |
| 16h-19h, 1Ah-1Dh | CG_TEST_MACRO_RW_*, DISP_TEST_MACRO_RW_* | 0 (RRG) | test access: WRITE [27:0], READ [31:0], DATA read only, CNTL [17:0] with MISMATCH [15] read only |
| 1Fh | MCLK_MISC | 0 (RRG) | SCLK_SOURCED_FROM_MPLL_SEL [1:0], MCLK_FROM_SPLL_DIV_SEL [2], ENABLE_SCLK_FROM_MPLL [3], DLL_READY_LAT [8], CGM_CLK_TO_OUTPIN [16], CLK_OR_COUNT_SEL [17], CGM_SPARE [18], CGM_SPARE_RD [21:20] read only |
| 20h | TV_PLL_FINE_CNTL | 10000000h (RRG) | TV_M1 [10:0], TV_N1 [21:11], TV_DIVIDER_SEL [22], TV_MNFLIP_REQ [23], TV_MNFLIP_DONE [24] read only, TV_SLIP_REQ [25], TV_SLIP_DONE [26] read only, TV_MNFLIP_EN [27], TV_SLIP_COUNT [31:28] (p. 2-39). The DONE bits read 0 |
| 21h | TV_PLL_CNTL | 0300F939h (RRG) | TV_M0_LO [7:0], TV_N0_LO [16:8], TV_M0_HI [20:18], TV_N0_HI [22:21], TV_SLIP_EN [23], TV_P [27:24], TV_DTO_EN [28], TV_DTO_TYPE [29], TV_REF_CLK_SEL [30] (pp. 2-39, 2-40) |
| 22h | TV_PLL_CNTL1 | 8000640Ah (RRG) | TVPLL_RESET [1], TVPLL_SLEEP [3], REFCLK_SEL [4], FBCLK_SEL [5], TCPOFF [6], TVCOMAX [7], TVPCP [10:8], TVPVG [13:11], TVPDC [15:14], TVCLK_SRC_SEL [30], TVPLL_TEST [31] (p. 2-40) |
| 23h | TV_DTO_INCREMENTS | 0 (RRG) | TV_DTO_INC0 [15:0], TV_DTO_INC1 [31:16] (p. 2-40) |
| 2Ah | P2PLL_CNTL | 00006403h (RRG) | the second pixel PLL, for CRTC2: PPLL_CNTL's layout without [17] (p. 2-41); Linux's radeon_reg.h names [17] P2PLL_VGA_ATOMIC_UPDATE_EN, which the model drops as the RRG does |
| 2Bh | P2PLL_REF_DIV | 0 (RRG) | P2PLL_REF_DIV [9:0], ATOMIC_UPDATE [15] (write: update; read: pending, 0 in the model), P2PLL_REF_DIV_SRC [17:16] (p. 2-41) |
| 2Ch | P2PLL_DIV_0 | 0 (RRG) | P2PLL_FB_DIV [10:0], ATOMIC_UPDATE [15] as in 2Bh, P2PLL_POST_DIV [18:16] (p. 2-47) |
| 2Dh | PIXCLKS_CNTL | 0 (RRG) | PIX2CLK_SRC_SEL [1:0], PIX2CLK_INVERT [4], PIX2CLK_ALWAYS_ONb [6], PIX2CLK_DAC_ALWAYS_ONb [7], PIXCLK_TV_SRC_SEL [8], PIXCLK_BLEND/GV/DIG_TMDS/LVDS/TMDS_ALWAYS_ONb [15:11] (p. 2-63); F8C0h after the 7000's DYN_CLK_1 table |
| 2Eh | HTOTAL2_CNTL | 0 (RRG) | HTOTAL_CNTL's layout for CRTC2: HTOT2_PIX_SLIP [3:0], HTOT2_PIX2CLK_SLIP [11:8], HTOT2_P2PLL_SLIP [18:16], HTOT2_CNTL_EDGE [24], HTOT2_CNTL_UPDATE [28] (p. 2-48) |

Sources: M6 RRG pp. 2-30 to 2-63; DDX radeon_reg.h; Linux radeon_reg.h and radeonfb's include/video/radeon.h; ROM
tables; model (`pll_reset_tests`, `pll_storage_tests`, `pll_declared_tests`, `pll_pwrmgt_tests`, `clk_pwrmgt_tests`,
`dynclk_tests`, `vclk_ecp_tests`). Values with no RRG tag are the model's resets; the model takes the RRG's where
tagged, the five clock registers, VCLK_ECP_CNTL and PIXCLKS_CNTL keeping all 32 bits (the DDX names fields the RRG
lacks). The TV PLL, the P2PLL and HTOTAL2_CNTL are kept and run nothing: CRTC2 and TV-out are not modelled.

Undeclared: 00h, 1Eh, 24h-29h and 2Fh-3Fh, which the RRG does not list. radeonfb's header names 1Eh SCLK_CNTL2,
24h-25h SPLL_AUX_CNTL and MPLL_AUX_CNTL, and 30h-35h (the spread-spectrum PLL, SCLK_MORE_CNTL), with fields of
later chips: Linux writes SCLK_MORE_CNTL from the RV200 on and SCLK_CNTL2 on the R300.

### Pixel PLL

PPLL_CNTL (PLL 02h): RESET [0], SLEEP [1] (DDX names; the RRG's text has the two descriptions the other way round),
TST_EN [2], REFCLK_SEL [4], FBCLK_SEL [5], TCPOFF [6], TVCOMAX [7], PCP [10:8], PVG [13:11], PDC [15:14],
ATOMIC_UPDATE_EN [16], VGA_ATOMIC_UPDATE_EN [17], ATOMIC_UPDATE_SYNC [18]. The DDX sets PVG 7 for a VCO at or above
300 MHz, 4 at or above 180 MHz, else 1 (legacy_crtc.c). Writable mask 7FFF7h (m).

PPLL_REF_DIV (PLL 03h): REF_DIV [9:0]; ATOMIC_UPDATE [15] (write 1 to move pending dividers in, reads 1 while an
update is pending); REF_DIV_SRC [17:16] (0 XTALIN, 1 PLLSCLK/2, 2 PLLSCLK/4, 3 the secondary reference). PPLL_DIV_n
(PLL 04h-07h): FB_DIV [10:0], ATOMIC_UPDATE [15] (a mirror of REF_DIV's), POST_DIV [18:16]. Writable masks 303FFh
and 707FFh (m). Sources: M6 RRG pp. 2-34 to 2-44.

```
f_vco = f_ref × FB_DIV / REF_DIV            f_ref / REF_DIV within 400 kHz-1 MHz, f_vco within 125-350 MHz,
f_pix = f_vco / post[POST_DIV]              FB_DIV ≥ 4, REF_DIV ≥ 2 (M6 RRG pp. 2-35, 2-42)
post[0..7] = 1, 2, 4, 8, 3, 16, 6, 12       (Linux radeon_legacy_crtc.c)
```

The set in use is PPLL_DIV_SEL in extended modes (CRTC_EXT_DISP_EN) and MISC [3:2] in VGA modes; VCLK_SRC_SEL 3
puts the PPLL on the pixel clock, 0 the bus clock (model, `ppll_tests`). Examples:

| Who | REF_DIV | PPLL_DIV_n | f_vco | f_pix |
| --- | --- | --- | --- | --- |
| Both VBIOSes, DIV_0 and DIV_2 | 3Ch (60) | 000381C0h (7000), 000381BFh (7200): FB 448 or 447, post code 3 | 201.6, 201.15 MHz | 25.2, 25.14 MHz |
| Both VBIOSes, DIV_1 and DIV_3 | 3Ch | 000381F7h: FB 503, post code 3 | 226.35 MHz | 28.29 MHz |
| Catalyst 6.2, Windows 98, 640x480 on the 7000 | 5 | 00078038h: FB 38h (56), post code 7 | 302.4 MHz | 25.2 MHz |

Catalyst's comparator input, 27 MHz / 5 = 5.4 MHz, is outside the RRG's range, so the model checks no range: the
divider gives the clock it names (`ppll_tests`). Its sequence: VCLK_ECP_CNTL 80h (pixel clock on the bus clock),
PPLL_CNTL 1A701h (atomic update on), PPLL_REF_DIV 5, PPLL_DIV_3 38038h then 78038h, PPLL_REF_DIV 8005h, then a poll
of PPLL_REF_DIV until bit 15 reads 0 (trace). With ATOMIC_UPDATE_SYNC
the move waits for vertical sync (model). The Display chapter covers mode programming.

### Engine and memory clocks

```
f_spll = 2 × f_ref × SPLL_FB_DIV / REF_DIV        (M_SPLL_REF_FB_DIV; Linux radeon_clocks.c, model)
f_mpll = 2 × f_ref × MPLL_FB_DIV / REF_DIV
SCLK   = f_spll / {1, 2, 4, 8} for SCLK_SRC_SEL 1-4;  0 "not PCICLK", 5 external/scan, 6 test, 7 MPLL (= MCLK in the model)
MCLK   = f_mpll / {1, 2, 4, 8} for MCLKA_SRC_SEL 1-4; 0 PCICLK, 5 external, 6 test, 7 SPLL (= SCLK in the model)
                                                      (YCLKA_SRC_SEL alike)
```

Sources: M6 RRG pp. 2-36, 2-46, 2-54; M6 pinout Tables 2-2, 2-4 (PCICLK is the bus clock, 33 to 66 MHz by bus).
The model reads MCLK code 0 as PCICLK: 33.33 MHz on the 7000, the 66.67 MHz AGP clock on the 7200
(`bus_clock_tests`). The RRG calls SCLK code 0 "not PCICLK"; the model reads it and codes 5 and 6 as the PLL
undivided, as Linux reads codes 0, 5, 6 and 7 in both domains.

A PLL gives no clock while its SLEEP or RESET bit is set, as both are at reset (M6 RRG pp. 2-35, 2-52): codes 1-4,
and the other domain's code 7, read 0 until PLL_INIT wakes it; MCLK code 0 runs on (`pll_power_tests`). Linux sets
SCLK_SRC_SEL 0 before it puts the SPLL to sleep and wakes it again (radeon_legacy_set_engine_clock).

| Board | M_SPLL_REF_FB_DIV | f_spll, f_mpll | SCLK_CNTL | MCLK_CNTL | SCLK, MCLK | BIOS PLL table |
| --- | --- | --- | --- | --- | --- | --- |
| 7000 | 0142420Ch: REF 12, FB 66, 66 | 297, 297 MHz | FFFFFFFAh: code 2 | 0A350012h: code 2 | 148.5, 148.5 MHz | 150.00, 150.00 MHz |
| 7200 | 0151510Ch: REF 12, FB 81, 81 | 364.5, 364.5 MHz | 1FFF0007h: code 7 (MPLL) | AA3F1212h: code 2 | 182.25 (model), 182.25 MHz | 183.00, 183.00 MHz |

Sources: ROM PLL_INIT and PLL_INFO tables; 7000 POST trace. The 7200 runs its engine on the MPLL. The model takes code 7
as the other PLL divided as its own domain divides it, 182.25 MHz, as the PLL table and ATI's equal core and memory
clocks (166/166 in its HyperZ paper) say; Linux reads 364.5 MHz. The PLL wake-up order in both BIOSes, per PLL: write the
control register, clear SLEEP, wait, clear RESET, wait (MPLL and PPLL [1] then [0]; SPLL [0] then [1]).

### Clock power management

CLK_PWRMGT_CNTL (PLL 14h, M6 RRG p. 2-30): MPLL/SPLL/PPLL/P2PLL_PWRMGT_OFF [3:0], M/S/P/P2 CLK_TURNOFF [7:4],
TEST_MODE [9], GLOBAL_PMAN_EN [10], ENGINE_DYNCLK_MODE [12], ACTIVE_HILO_LAT [14:13], DISP_DYN_STOP_LAT [15],
MC_BUSY [16] R, MC_INT_CNTL [17], MC_SWITCH [18], DLL_READY [19] R, DISP_PM [20], DYN_STOP_MODE [23:21],
CG_NO1_DEBUG [29:24], TVPLL_PWRMGT_OFF [30], TVCLK_TURNOFF [31]; [8] and [11] are no field. It resets with
ENGINE_DYNCLK_MODE 1, ACTIVE_HILO_LAT 3 and DYN_STOP_MODE 7, 00E07000h. The R100 BIOS's script interpreter can wait
while MC_BUSY is set and until DLL_READY is set, and its PLL_INIT uses the second (7200 POST trace, ROM; Linux
radeon_combios.c, combios_parse_pll_table waits 3 and 4). An M6 dump reads 00113400h: MC_BUSY 1, DLL_READY 0. The
model reads MC_BUSY 0 and DLL_READY 1, so resets to 00E87000h, ignores writes to both and keeps the other fields
(`clk_pwrmgt_tests`).

PLL_PWRMGT_CNTL (PLL 15h, p. 2-31): M/S/P/P2/TV PLL_TURNOFF [4:0], AGPCLK_DYN_STOP_LAT [8:5], APM_POWER_STATE
[10:9], APM_PWRSTATE_RD [12:11] R, PM_MODE_SEL [13], EN_PWRSEQ_DONE_COND [14], EN_DISP_PARKED_COND [15], MOBILE_SU
[16], SU_SCLK_USE_BCLK [17], SU_MCLK_USE_BCLK [18], SU_SUSTAIN_DISABLE [19], TCL_BYPASS_DISABLE [20],
TCL_CLOCK_ACTIVE_RD [21] R, CG_NO2_DEBUG [31:24]; reset 0007C000h. The 7000 writes 0007C000h, the 7200 01000007h
(ROM PLL_INIT). TCL_BYPASS_DISABLE turns the TCL clock's power management off, so TCL_CLOCK_ACTIVE_RD reads 1
(p. 2-32); Linux sets it only on RV200 and RV250 before A13. The model's writable mask is FF1FE7FFh; APM_PWRSTATE_RD
reads 0 (D0), TCL_CLOCK_ACTIVE_RD 1 under TCL_BYPASS_DISABLE on the R100, else 0 (`pll_pwrmgt_tests`).

The 7000's DYN_CLK_1 table turns dynamic clock gating on: CLK_PWRMGT_CNTL [15:12] 3 (ENGINE_DYNCLK_MODE,
ACTIVE_HILO_LAT 1) and DYN_STOP_MODE 0, CLK_PIN_CNTL SCLK_DYN_START_CNTL, SCLK_CNTL 00000002h (every FORCE bit
clear), PIXCLKS_CNTL F8C0h, VCLK_ECP_CNTL [7:6] set. Linux runs DYN_CLK_1 last in its POST; the VBIOS's use of it
is not traced. Dumps read SCLK_CNTL 7 after POST and 00810007h under X. A gated block's clock starts again as work
reaches it, so the model keeps the fields and gates nothing: SCLK and MCLK keep their rates (`dynclk_tests`).

### Test counter

PLL_TEST_CNTL (PLL 13h, M6 RRG p. 2-46): TST_SRC_SEL [6:0], TST_SRC_INV [7], TST_DIVIDERS [8], PLL_MASK_READ_B
[9] (1 at reset), TESTCLK_MUX_SEL [12], ANALOG_MON [23:15], TEST_COUNT [31:24] R. TEST_DEBUG_MUX (MMIO 124h,
p. 2-392): TEST_DEBUG_SEL [5:0], TEST_CLK0 [12:8], TEST_CLK0_INV [15], TEST_CLK1 [20:16], TEST_CLK1_INV [23].
TEST_COUNT counts edges of the clock TEST_CLK0 selects; code 1 is XTALIN (Rage 128 RRG p. 3-133, whose
TEST_DEBUG_MUX the R100 keeps at 124h). Writable masks 00FF93FFh and 009F9F3Fh (m).

The BIOS delay routine (7000 ROM code C000:6EF9, 7200 C000:62B7) sets TEST_CLK0 1, clears PLL_MASK_READ_B, writes 0
to TEST_COUNT's byte (MMIO 0Fh with PLL_TEST_CNTL selected) and polls that byte until it reaches 27 (1 µs, up to 160
reads) or 135 (5 µs, up to 800 reads); BX times. Linux radeon_wait_pll_lock does the same. A counter that never
moves makes every poll time out, about 117,000 times in a 7000 POST, which still completes (trace). The model counts
the reference only and restarts on a write to TEST_COUNT; PLL_MASK_READ_B set masks the count's three low bits, the
count running on, as the RRG gives it (`clock_tests`).

## Memory controller

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0140h | MEM_CNTL | RW | 0 | MEM_NUM_CHANNELS [0] (R100: both channels, a 128-bit bus); MEM_USE_B_CH_ONLY [1] (R100); DISABLE_AP [2] (auto-precharge off, for detection); RV100_HALF_MODE [3] (RV100: a 32-bit channel); MEM_BANK_MAPPING_A [7:4]; MEM_ADDR_MAPPING_A [15:8]; MEM_ADDR_MAPPING_B [31:24] (R100) |
| 0144h | EXT_MEM_CNTL | RW | 0 | (also MEM_TIMING_CNTL) TRP [1:0], TRCD [3:2], TRAS [6:4], TRRD [9:8], TR2W [11:10], TWR [13:12], TW2R [15:14], TR2R [17:16], each its value + 1 clocks; TWR_MODE [18]; REFRESH_DIS [20]; REFRESH_RATE [31:24]: a refresh every (rate + 1) × 64 MCLK |
| 0148h | MC_FB_LOCATION | RW | 003F0000h | MC_FB_START [15:0], MC_FB_TOP [31:16], in 64 KB units; START [5:0] read 0 and TOP [5:0] read 1, so windows are 4 MB aligned; the video BIOS leaves FFFF0000h, one window over the whole space, address 0 included |
| 014Ch | MC_AGP_LOCATION | RW | 003F0000h | MC_AGP_START [15:0], MC_AGP_TOP [31:16], the same layout. Also MEM_INTF_CNTL (DDX) |
| 0150h | MC_STATUS | R | 7 (idle) | MEM_PWRUP_COMPL_A [0], MEM_PWRUP_COMPL_B [1] (DDX), MC_IDLE [2] (no frame buffer request pending or in process; system memory requests not counted); IMP_N/IMP_P_VALUE_R_BACK [10:3], TEST_OUT_R_BACK [11] (DDX). The model clears MC_IDLE while engine work takes its [time](#bandwidth-model) (`mc_idle_tests`) |
| 0154h | MEM_INIT_LATENCY_TIMER | RW | 0 | per-client 4-bit time-outs in 16 MCLK steps; SAME_PAGE_PRIO [30:28] |
| 0158h | MEM_SDRAM_MODE_REG | RW | 0 | MEM_MODE_REG [14:0] (the SDRAM mode word), RBS_POSITION_A [17:16], CAS_LATENCY [22:20] (1, 2, 3, 5 = 1.5, 6 = 2.5), WR_LAT_EQ_CAS_LAT [23], ERST_POSITION_A [25:24], MC_INIT_COMPLETE [28] (the MC takes no request until set), MEM_NON_JEDEC [29] (DDR without DLL), MEM_CFG_TYPE [30] (1 DDR), MEM_SDRAM_RESET [31] (a rising edge loads the mode word) |
| 015Ch | NB_TOM, AGP_BASE_2 | RW | 0 | IGP stolen memory and the R200's AGP_BASE high bits; unused on these chips (dumps read 0) |
| 0170h | AGP_BASE | RW | 0 | the bus address the AGP window starts at; [21:0] hardwired 0, so 4 MB aligned (RRG) |
| 0178h, 017Ch | MEM_IO_CNTL_A0, _A1 | RW | 0, ? | channel A pad drive and timing; the M6's _A1 resets to 01800000h (CLKA1_ENABLE, CLKAFB_ENABLE), the R100's is not known (model 0) |
| 0180h, 0184h | MEM_IO_CNTL_B0, _B1 | RW | ? | channel B (R100) |
| 0188h | MC_DEBUG | RW | 0 | |
| 018Ch | MEM_IO_OE_CNTL | RW | 0 | |

Sources: M6 RRG pp. 2-66 to 2-76; DDX radeon_reg.h; model (`vid_ati_radeon_mc.c`). Linux decodes the R100's
timing fields differently: tRCD [2:0] + 1, tRP [10:8] + 1, tRAS [15:12] + 4, and both BIOSes set MEM_IO_CNTL_A1 [22],
no M6 field, so the model keeps every bit of the timing, pad and debug registers. They time nothing in the model:
memory timing has no effect software can see (`mc_storage_tests`). Values after POST:

| Register | 7000 ROM tables | 7200 ROM tables | Dump (RV100, other BIOS) |
| --- | --- | --- | --- |
| MEM_CNTL | ORs 2E00h, sizing leaves 2D00h (32 MB) | ORs 20002000h, then sized per channel | AD00h (64 MB) |
| EXT_MEM_CNTL | 1205356Bh | 1605356Ah | 1405356Eh |
| MEM_SDRAM_MODE_REG | 50320032h: DDR, MC_INIT_COMPLETE, CAS 3 | 403A0000h | 50320032h |
| MC_AGP_LOCATION | 000FFFF0h, read back 003FFFC0h: empty | 000FFFF0h | 003FFFC0h |
| MC_FB_LOCATION | FFFF0000h: VRAM at 0, window to 4 GB | FFFF0000h | FFFF0000h |
| MEM_INIT_LATENCY_TIMER | 77777777h | 44334244h | 77777777h |
| MEM_IO_CNTL_A0, _A1 | FF1F7FFFh, FECFBFFFh | FF1F2DDDh, FECF0FFFh (B0, B1 alike) | FF1F7FFFh, FECFBFFFh |
| MEM_IO_OE_CNTL | 00010066h | 00006666h | 66h |

### Channels and address mapping

The R100 has two 64-bit channels, A and B, each holding half the memory; the RV100 has one, which RV100_HALF_MODE
narrows to 32 bits (M6 RRG p. 2-66; Linux r100_vram_get_type). With MEM_NUM_CHANNELS both channels are reached;
clear, only B with MEM_USE_B_CH_ONLY, else only A. MEM_ADDR_MAPPING describes a channel's devices: ranks [7] (1, 2),
banks [6:5] (2, 4, 8), rows [4:2] (2^9 to 2^13), columns [1:0] (128, 256, 512).

Example: 2Dh = one rank, 4 banks, 2^12 rows, 256 columns; on a 64-bit channel 4 × 4096 × 256 × 8 bytes = 32 MB, the
size the ROM's table gives it (10h units of 2 MB). Most table rows decode the same way; 25h and the 7000's last row
(04h, 29h) do not.

In the model an address past the memory the reached channels hold wraps onto it (memory mask = memory / channels ×
channels reached − 1); MEM_ADDR_MAPPING is not decoded. The BIOSes size memory on that wrap (see
[VRAM sizing](#vram-sizing)).

### The engines' address space

```
window(LOC) = [ LOC[15:0] << 16 , (LOC[31:16] << 16) | FFFFh ]       empty when start > end

MC address a ─┬─ in window(MC_FB_LOCATION)  → VRAM (a − start), wrapping on the memory reached
              ├─ in window(MC_AGP_LOCATION) → AGP board: bus address AGP_BASE + (a − start)
              │                               PCI board: nothing (reads 0, writes lost; m)
              └─ elsewhere                  → PCI GART, per 4 KB page (see below)
```

Sources: M6 RRG pp. 2-66, 2-69; Linux r100_mc_program; model (`address_space_tests`, `r100_agp_tests`). The
model tests the FB window first. Every bus address waits while bus mastering is off ([Bus interface](#bus-interface)).

| Who | MC_FB_LOCATION | MC_AGP_LOCATION | AGP_BASE |
| --- | --- | --- | --- |
| Both VBIOSes | FFFF0000h: 0-FFFFFFFFh | 003FFFC0h: empty | 0 |
| Catalyst 6.2, Windows 98, 7000 | E3FFE000h: E0000000h-E3FFFFFFh | (PCI GART at E4000000h) | |
| XP in-box, 7200 | | EBFFE800h: E8000000h-EBFFFFFFh | E8000000h |
| X server (dump) | F3FFF000h: F0000000h-F3FFFFFFh, at BAR0 | FFFFFFC0h: empty | |
| Linux DRI (dump) | | E87FE800h: E8000000h-E87FFFFFh | E8000000h |

The RRG recommends MC_FB_START = CONFIG_APER_0_BASE >> 16, as the X server does. "Empty" values in use: FFFFFFC0h
(X, UMS DRM), FFFFFFFCh (X, briefly), 0FFFFFFFh (KMS on PCI), FFFFE000h (radeonfb).

### DISPLAY_BASE_ADDR

DISPLAY_BASE_ADDR (MMIO 23Ch, M6 RRG p. 2-142) is the MC address the CRTC's graphics, cursor and icon offsets are
added to; drivers keep it equal to MC_FB_START (Catalyst 6.2: E0000000h, with DISPLAY2_BASE_ADDR and the overlay's
OV0_BASE_ADDR). Details are in [Display](ati-radeon-display.md).

### Moving the map

Linux KMS (r100_mc_stop, r100_mc_program, r100_mc_resume):
1. CP_CSQ_CNTL = 0. Save GENMO_WT, CRTC_EXT_CNTL, CRTC_GEN_CNTL, CUR_OFFSET (and the CRTC2 copies).
2. Clear GENMO_WT VGA_RAM_EN; lock the cursor; set CRTC_DISPLAY_DIS and CRTC_DISP_REQ_EN_B, clear CUR_EN; clear
   OV0_OVERLAY_EN; the same on CRTC2.
3. AGP: MC_AGP_LOCATION = (gtt_end & FFFF0000h) | (gtt_start >> 16), AGP_BASE = the aperture's bus address.
   PCI: MC_AGP_LOCATION = 0FFFFFFFh, AGP_BASE = 0.
4. Poll MC_STATUS until MC_IDLE.
5. MC_FB_LOCATION = (vram_end & FFFF0000h) | (vram_start >> 16).
6. DISPLAY_BASE_ADDR = CRTC2_DISPLAY_BASE_ADDR = vram_start; restore the saved registers.

The X server (radeon_driver.c) also waits for vertical sync on each CRTC, sleeps 100 ms, polls MC_IDLE up to 10^6
times and keeps polling after that, writes MC_AGP_LOCATION FFFFFFFCh, MC_FB_LOCATION, MC_AGP_LOCATION, reads
MC_FB_LOCATION back, resets the engine (RBBM and HDP), and sets DISPLAY_BASE_ADDR, DISPLAY2_BASE_ADDR and
OV0_BASE_ADDR. NetBSD does not poll MC_IDLE. MC_IDLE must therefore read 1.

### Bandwidth (model)

Bytes per MCLK = 8 × channels reached, halved by RV100_HALF_MODE, doubled when MEM_CFG_TYPE says DDR: 16 on the
7000 as its BIOS leaves it, 32 on a 7200 with both channels. An engine operation lasts max(fragments / pipes,
bytes × SCLK / (bytes per clock × MCLK)) SCLK cycles, pipes 1 on the RV100 and 2 on the R100, and takes no time
while either clock reads 0. Example: Catalyst 6.2's 640x480 8 bpp desktop fill writes 307,200 bytes, 19,200 clocks
at 16 bytes a clock and 148.5 MHz: 129.3 µs (`engine_time_tests`). RBBM_STATUS shows the engine busy until then
([CP](ati-radeon-cp.md)).

## PCI GART

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 01D0h | AIC_CNTL | RW | 0 | PCIGART_TRANSLATE_EN [0]; DIS_OUT_OF_PCI_GART_ACCESS [1]: drop accesses that fall outside both windows and the GART range (the RRG lists [31:1] as hardware debug bits) |
| 01D4h | AIC_STAT | R | 0 | AIC_TLB_VLD [0], STAT1 [1], STAT0 [2] |
| 01D8h | AIC_PT_BASE | RW | 0 | [31:12] bus address of the page table |
| 01DCh | AIC_LO_ADDR | RW | 0 | [31:12] first MC address translated |
| 01E0h | AIC_HI_ADDR | RW | 0 | [31:12] last page translated, inclusive |
| 01E4h | AIC_TLB_ADDR | R | 0 | MC address of the last translation |
| 01E8h | AIC_TLB_DATA | R | 0 | its page entry |

Sources: M6 RRG pp. 2-25 to 2-27; Linux r100.c; model (`address_space_tests`). The page table is an array of
dwords in system memory: the entry for MC address a is at AIC_PT_BASE + ((a − AIC_LO_ADDR) >> 12) × 4, and holds the
bus address of a 4 KB page, little-endian, with no valid bit. Linux rewrites entries with no flush ("hw only cache
one entry"); the model reads the entry on every page.

Example, Catalyst 6.2 on the 7000: the window is E4000000h-E7FFFFFFh, 16,384 entries (64 KB of table). The ring at
E4100000h uses entry 100h, at AIC_PT_BASE + 400h. The driver writes AIC_CNTL 2, then 3.

Enable order: Linux KMS sets DIS_OUT_OF_PCI_GART_ACCESS, writes LO, HI and PT_BASE, then sets TRANSLATE_EN; the UMS
DRM sets TRANSLATE_EN first, then PT_BASE, LO, HI, MC_AGP_LOCATION FFFFFFC0h and AGP_COMMAND 0 through MMIO F60h,
which the RRG makes read only. Disable (KMS): AIC_CNTL = (AIC_CNTL | 2) & ~1, LO = HI = 0. Both VBIOSes already set
AIC_CNTL [1] in ASIC_INIT_1.

## AGP

The AGP GART is the chipset's. On the 7200 the driver points MC_AGP_LOCATION at an MC range and AGP_BASE at the
chipset's aperture; the card's accesses in that range go to AGP_BASE + offset, which the chipset translates (Linux
r100_mc_program; DDX radeon_dri.c). The OS's AGP driver programs the bridge and AGP_COMMAND. The X server reads
AGP_STATUS (MMIO F5Ch), picks 4x, 2x or 1x, ORs 000E0000h into AGP_CNTL on parts before the R200, binds its memory
and writes AGP_BASE; Linux KMS does the same in radeon_agp_init. XP's in-box driver uses E8000000h for both the
window and AGP_BASE and runs its indirect buffers and Direct3D 7 textures from there (trace). DxDiag reports AGP
texture acceleration on the 7200 and Not Available on the 7000 PCI.

AGP_CNTL (MMIO 174h, RW, reset 0) holds the AGP FIFO and strobe tuning, every bit a field: MAX_IDLE_CLK [7:0],
HOLD_RD_FIFO [8] to DIS_RBF [25], PENDING_SLOTS_VAL [18:17] and _SEL [19], AGP_MISC [31:26] (M6 RRG p. 2-13). The
model keeps it; nothing in it shows to software (`agp_regs_tests`).

The model reaches the AGP window's bytes at the bus address AGP_BASE + offset; engines that sample a texture outside
VRAM, behind the AGP window or the PCI GART, get a copy taken at each draw (`vid_ati_stage.c`), so a change the CPU
makes between two draws shows in the second, as the chip reads its texels at the draw (`threed_bus_texture_tests`).

## Host data path and surfaces

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0130h | HOST_PATH_CNTL | RW | 0 | HDP_APER_CNTL [23] (0: both apertures reach the same memory from MC_FB_START; 1: aperture 1 continues where 0 ends); HP_LIN_RD_CACHE_DIS [24]; HP_RBBM_LOCK_DIS [25]; HDP_SOFT_RESET [26]; HDP_READ_BUFFER_INVALIDATE [27] (Linux); HDP_WRITE_COMBINER_TIMEOUT [30:28] (0-28 BCLK in steps of 4; 7 recommended); HP_TEST_RST_CNTL [31] |
| 0138h | HDP_DEBUG | RW | 0 | HDP_0_DEBUG to HDP_7_DEBUG [7:0], spare bits |
| 013Ch | SW_SEMAPHORE | RW | 0 | [15:0], software's scratch; no effect on the chip |
| 0B00h | SURFACE_CNTL | RW | 00000100h | SURF_TRANSLATION_DIS [8] (no surface tiles; the swaps still follow the surfaces); NONSURF_AP0_SWP [21:20], NONSURF_AP1_SWP [23:22]: byte swap for accesses outside every surface (0 none, 1 16-bit, 2 32-bit) |
| 0B04h + 10h·n | SURFn_LOWER_BOUND | RW | 0 | [27:11] the surface's first byte, as an aperture offset; [10:0] read 0 |
| 0B08h + 10h·n | SURFn_UPPER_BOUND | RW | 000007FFh | [27:11] its last byte; [10:0] read 1 |
| 0B0Ch + 10h·n | SURFn_INFO | RW | 0 | PITCHSEL [9:0] in octwords; TILE_MODE [17:16] (0 macro, 1 macro and micro, 2 32-bit depth, 3 16-bit depth); AP0_SWP [21:20]; AP1_SWP [23:22]; WRITE_FLAG [24] R; READ_FLAG [25] R |
| 0BF8h | SURFACE_ACCESS_FLAGS | R | 0 | write flags [10:0] (surfaces 0-7, non-surface, linear, VGA), read flags [26:16]: a host write or read since the clear (`surface_flags_tests`) |
| 0BFCh | SURFACE_ACCESS_CLR | W | | a 1 clears the flag in the same bit |

Sources: M6 RRG pp. 2-335, 2-336, 2-357 to 2-365; Linux r100.c; DDX radeon_driver.c, legacy_crtc.c; model
(`surface_tests`, `surface_swap_tests`, `surface_flags_tests`, `hdp_scratch_tests`, `hdp_tests`). n is 0-7. The colour
tilings take PITCHSEL in steps of 16 octwords; the depth tilings in steps of 2 (32-bit) or 1 (16-bit). Writable masks:
HOST_PATH_CNTL F7800000h (the RRG's fields), HDP_DEBUG FFh, SW_SEMAPHORE FFFFh, SURFACE_CNTL F00100h, bounds 0FFFF800h,
SURFn_INFO F303FFh (m).

A host access to BAR0 at an offset inside [LOWER, UPPER] of a surface with PITCHSEL ≠ 0, while translation is on,
sees the tiled surface as rows of PITCHSEL × 16 bytes from LOWER. The model translates the colour tilings with the
macro tile of 256 bytes by 8 lines, paired tiles swapped on odd bands
and micro tiles in macro tiles for TILE_MODE 1 ([3D](ati-radeon-3d.md#colour-buffer-tiling)), and the depth tilings with the R100's depth tiles,
pixel (x, y) of the rows at Mesa's tiled address ([3D](ati-radeon-3d.md#depth-buffer-tiling)): the DDX gives the
R100's DRI depth buffer such a surface, PITCHSEL its bytes / 16, "rely on surface regs to translate the addresses"
(radeon_driver.c RADEONChangeSurfaces, radeon_dri.c), and Mesa reads at radeon_fbo.c's addresses only without one.
PITCHSEL bits below a tiling's step are ignored (M6 RRG p. 2-365; `surface_depth_tests`). The model compares bounds
with the offset in BAR0's memory, lets the first matching surface win, and splits an access that crosses an octword
into bytes.

The offset: with HDP_APER_CNTL 0 an access reaches its offset in its aperture, so both apertures reach the same
memory and surfaces; with 1, aperture 1 continues where aperture 0 ends and the bounds cover both (`hdp_aper_tests`).
Linux writes HDP_APER_CNTL only from the RV280 on ("broken on some ASICs" before) and on an older single-function
board takes twice CONFIG_APER_SIZE when the BIOS set it (r100_get_accessible_vram). The rest of HOST_PATH_CNTL is
stored only: the model's host data path holds no read buffer, so a CPU read always sees what the engines wrote, the
state every driver's HDP flush or reset is there to reach, and HP_LIN_RD_CACHE_DIS, HDP_SOFT_RESET and the ring's
HDP_READ_BUFFER_INVALIDATE [27] (no RRG field, not kept) have nothing to act on (`hdp_tests`).

Byte swaps: an access inside a surface's bounds takes its AP0_SWP or AP1_SWP by the aperture, one outside every
surface the NONSURF field; 1 swaps the bytes of each word, 2 reverses each dword. PITCHSEL 0 disables the tiling,
not the surface: the DDX gives its big-endian front buffer's surface the swaps whether tiled or not, and sets the
NONSURF swaps by the pixel size. The model takes the first surface whose bounds hold the access, any PITCHSEL, with
translation on or off (`surface_swap_tests`), and moves each byte to its lane (a word write through a 32-bit swap
lands in the dword's other half).

Access flags: a host access through BAR0 raises LINEAR's flag and that of the surface that holds it (the first whose
bounds hold it, as for the swaps) or NONSURF's; one through the VGA window raises VGA's. SURFn_INFO [24] and [25]
read surface n's write and read flags.

Example, Catalyst 6.2 on the 7000: SURFACE0 118000h-171FFFh, SURF0_INFO 30h (a 768-byte pitch, macro tiled),
SURFACE_CNTL 0. The CPU writes row 10, column 300 at aperture offset 118000h + 10 × 768 + 300. It lands in band 1
(3 tiles of 2 KB, 6144 bytes), tile 1, line 2 of it, byte 44: VRAM 118000h + 6144 + 2048 + 512 + 44. XP's in-box
driver sets SURFACE1 over a texture (TILE_MODE 1) and clears it again with no CPU write between (trace). Linux KMS
writes SURFACE_CNTL 0; NetBSD writes SURF_TRANSLATION_DIS; the DDX sets the NONSURF swaps on big-endian hosts only.

Driver HDP use: the DDX resets the HDP by pulsing HDP_SOFT_RESET in HOST_PATH_CNTL; Linux KMS flushes it from the
ring by writing HOST_PATH_CNTL with HDP_READ_BUFFER_INVALIDATE, then without; XP's in-box driver writes
HOST_PATH_CNTL 0 before each glyph run; NetBSD writes 0.

## Bus-master DMA channels

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 0780h | DMA_GUI_TABLE_ADDR | W | | [31:4] address of a descriptor table; the write queues it |
| 0784h | DMA_GUI_SRC_ADDR | R | 0 | the running descriptor's source |
| 0788h | DMA_GUI_DST_ADDR | R | 0 | its destination |
| 078Ch | DMA_GUI_COMMAND | R | 0 | its command, with the bytes left |
| 0790h | DMA_GUI_STATUS | RW | 2 (m) | DTAQ_AVAIL [4:0] R (free queue entries); LAST_TABLE_NUM [11:8] R; CURRENT_TABLE_NUM [15:12] R; ABORT_EN [20]; ACTIVE [21] R; SWAP [23:22] (descriptor fetch byte swap) |
| 0794h | DMA_GUI_ACT_DSCRPTR | R | 0 | address of the running descriptor |
| 07A0h-07B4h | DMA_VID_* | | 8 (m) | the video channel, the same layout; the status reset is DTAQ_AVAIL |

A descriptor is four dwords: source, destination, command, reserved. Command: BYTE_COUNT [20:0], SRC_SWAP [23:22],
DST_SWAP [25:24] (0 none; 1 bytes in each half, AABBCCDDh → BBAADDCCh; 2 all four, → DDCCBBAAh; 3 halves, →
CCDDAABBh), SAS [26] and DAS [27] (1: a register address), SAIC [28] and DAIC [29] (1: hold the address), INTDIS
[30], EOL [31]. The channel runs descriptors to the one with EOL, then raises GUIDMA_STAT or VIDDMA_STAT unless that
one has INTDIS (M6 RRG pp. 2-135 to 2-137). Addresses are MC addresses.

Catalyst 6.2's VXD waits for DTAQ_AVAIL 2 on the GUI channel and 8 on the video one before starting the engines; its
R200 path waits for 8 on the GUI channel; registry value EnableUseGUIForVIDDMA moves video transfers to the GUI
channel (RE of ATI2VXAG.VXD). XP's in-box driver starts a GUI table after each fence (trace). The model runs a table
whole when TABLE_ADDR is written, so DTAQ_AVAIL always reads the queue's depth and ACTIVE 0; the status keeps
ABORT_EN and SWAP, mask D00000h (RRG p. 2-136); TABLE_ADDR, write only (p. 2-135), reads 0; the other registers show
the last descriptor as it ended, BYTE_COUNT 0; a count that is not a multiple of 4 moves its last dword whole; a
table of 65,536 descriptors without EOL is dropped (`dma_tests`, `dma_regs_tests`). The end state is that of a
finished run; a run's middle would need DMA time.

## Interrupts

| Bit | GEN_INT_CNTL (MMIO 40h, RW, reset 0) | GEN_INT_STATUS (MMIO 44h) | Raised by (model) |
| --- | --- | --- | --- |
| 0 | CRTC_VBLANK_MASK | CRTC_VBLANK_STAT, W1C | display |
| 1 | CRTC_VLINE_MASK | CRTC_VLINE_STAT, W1C | display |
| 2 | CRTC_VSYNC_MASK | CRTC_VSYNC_STAT, W1C | display |
| 3 | SNAPSHOT_MASK | SNAPSHOT_STAT, W1C | |
| 4 | FP_DETECT_MASK | FP_DETECT_STAT, W1C | |
| 5, 6 | CRTC2_VLINE_MASK, CRTC2_VSYNC_MASK | the stats, W1C | |
| 7 | SNAPSHOT2_MASK | SNAPSHOT2_STAT, W1C | |
| 8 | | CAP0_INT_ACTIVE, R | |
| 9 | CRTC2_VBLANK_MASK | CRTC2_VBLANK_STAT, W1C | |
| 10 | FP2_DETECT_MASK | FP2_DETECT_STAT, W1C | |
| 11 | VSYNC_DIFF_OVER_LIMIT_MASK | its stat, W1C | |
| 12-15 | DMA_VIPH0-3_INT_EN (Linux) | DMA_VIPH0-3_INT | |
| 17 | I2C_INT_EN (Linux) | I2C_INT | |
| 19 | GUI_IDLE_MASK | GUI_IDLE_STAT, W1C, 1 at reset | reset only |
| 24 | VIPH_INT_EN (Linux) | VIPH_INT | |
| 25 | SW_INT_EN | SW_INT, W1C | SW_INT_SET |
| 26 | | SW_INT_SET, W: raises SW_INT; reads 0 | |
| 27 | GEYSERVILLE | GEYSERVILLE_STAT, W1C | |
| 28 | HDCP_AUTHORIZED_INT | its stat, W1C | |
| 29 | DVI_I2C_INT | its stat, W1C | |
| 30 | GUIDMA | GUIDMA_STAT, W1C | GUI DMA |
| 31 | VIDDMA (Linux; reserved in the RRG) | VIDDMA_STAT, W1C | video DMA |

Sources: M6 RRG pp. 2-84 to 2-87; Linux r100d.h; model (`irq_tests`). A status bit latches whether or not it is
enabled, and can be polled and acknowledged with the interrupt masked. INTA is asserted while GEN_INT_CNTL &
GEN_INT_STATUS ≠ 0 and PCI allows it. A board left idle reads 00080C07h (dump). The model's GEN_INT_CNTL keeps bits
[7:0], [11:9], 19, 25 and [31:27] (mask FA080EFFh), and its status keeps the same events.

SW_INT_SET must read 0: Linux acknowledges by writing back the whole value it read, which would otherwise raise a
new software interrupt. Linux raises the software interrupt from the ring with a type-0 write of SW_INT_SET
([CP](ati-radeon-cp.md)).

## RBBM

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| 00ECh, 0E44h | RBBM_CNTL | RW | Fh | RB_SETTLE [3:0], ABORTCLKS_HI [6:4], ABORTCLKS_CP [10:8], ABORTCLKS_CFIFO [14:12], CPQ_DATA_SWAP [17], NO_ABORT_IDCT [21], NO_ABORT_BIOS [22], _FB [23], _CP [24], _HI [25], _HDP [26], _MC [27], _AIC [28], _VIP [29], _DISP [30], _CG [31]. The 7000's BIOS writes 4443h, the 7200's 4442h |
| 00F0h, 0E48h | RBBM_SOFT_RESET | RW | 0 | SOFT_RESET_CP [0], HI [1], SE [2], RE [3], PP [4], E2 [5], RB [6], HDP [7], MC [8], AIC [9], VIP [10], DISP [11], CG [12]: each holds its block in reset while set |
| 0E40h, 1740h | RBBM_STATUS | R | 00000140h idle | CMDFIFO_AVAIL [6:0], HIRQ_ON_RBB [8], ..., CP_CMDSTRM_BUSY [16], E2 [17], RB2D [18], RB3D [19], SE [20], RE [21], TAM [22], TDM [23], PB [24], GUI_ACTIVE [31]: see [CP](ati-radeon-cp.md) |

Sources: M6 RRG pp. 2-77 to 2-79; dumps; ROM tables. Drivers set the reset bits, read back, clear them and read back
again. Catalyst 6.2 writes 25h (CP, SE, E2) then 0 before loading the CP; Linux KMS holds SE, RE, PP and RB for
500 ms, then CP for 500 ms; the DDX resets the HDP through HOST_PATH_CNTL instead of bit 7. The model stores
RBBM_SOFT_RESET (both offsets, writable 1FFFh); only SOFT_RESET_CP acts ([CP](ati-radeon-cp.md)).

## BIOS scratch registers

BIOS_0_SCRATCH to BIOS_7_SCRATCH (MMIO 10h-2Ch, RW, 0 at reset; M6 RRG p. 2-390) hold what the VBIOS and the drivers
agree on; MEDIA_0/1_SCRATCH (1F0h, 1F4h; RW [31:0], 0 at reset, p. 2-391) are the multimedia ones
(`media_scratch_tests`).

| Register | Meaning (DDX radeon_reg.h) |
| --- | --- |
| BIOS_0 | FP_PANEL_SCALABLE [16], FP_PANEL_SCALE_EN [17], FP_CHIP_SCALE_EN [18], DRIVER_BRIGHTNESS_EN [26], DISPLAY_ROT [29:28] |
| BIOS_1 | the 7000 BIOS writes its ROM segment and 0048h on entry (ROM code C000:0470) |
| BIOS_4 | displays attached: CRT1 [1:0] (1 mono, 2 colour), LCD1 [2], DFP1 [3], TV1 [5:4], CRT2 [9:8], DFP2 [11] |
| BIOS_5 | displays on [7:0], each display's CRTC [14:8], accelerator-mode requests [23:16] |
| BIOS_6 | ACC_MODE_CHANGE [2], EXT_DESKTOP_MODE [3], lid closed [4], per-display DPMS on [23:20], DPMS state [25:24], SCREEN_BLANKING [26], DRIVER_CRITICAL [27], DISPLAY_SWITCHING_DIS [30] |
| BIOS_7 | SYS_HOTKEY [10], DRV_LOADED [12] |

Both BIOSes' ASIC_INIT_2 sets BIOS_0 [2] (meaning unknown). An RV100 dump after POST reads 0Ch, 0100C000h,
04040400h, 0, 00020002h, 02000022h, 00010000h, 0. NetBSD writes 55555555h and AAAAAAAAh to BIOS_0 and attaches
only if both read back. The model keeps every bit.

## Firmware

### Images

The boards' ROMs and the other R100-family images are catalogued in the overview's
[Supplied ROMs](ati-radeon.md#supplied-roms) (sizes, SHA-256, straps, PLL tables, sources). The 7000's file is the
whole 128 KB flash with one 45,056-byte image; the 7200's is 64 KB with a 49,152-byte image.

### Image layout

| ROM | Contents | 7000 (113-85534-101) | 7200 (113-70702-100) |
| --- | --- | --- | --- |
| 00h | 55h AAh, image size in 512-byte blocks | 58h: 45,056 bytes | 60h: 49,152 bytes |
| 18h | u16 pointer to the PCI data structure | 168h | 178h |
| 30h | ATI signature " 761295520" | present | present |
| 48h | u16 pointer to the COMBIOS header | 108h | 126h |
| 50h | build date | 2006/06/09 11:59 | 2000/07/13 13:17 |
| 70h-77h | ROM straps | [Straps](#straps) | |
| 82h | part string | "RV100 113-85534-101 BIOS" | "RAGE6 P/N 113-70702-100 DDR(with DLL) NTSC BIOS" |
| PCIR | vendor, device, class, code type, revision | 1002:5159, 030000h, x86, 0804h | 1002:5144, 030000h, x86, 0035h |

The COMBIOS header gives its size at +6 (60h on the 7000, 52h on the 7200); "ATOM" or "MOTA" at +4 would mark an
AtomBIOS, which Linux's R100 path refuses. Slots past the size are not part of the header
(both images' later slots fall on the PCIR). Sources: the images; Linux radeon_bios.c, radeon_combios.c; DDX
radeon_bios.c.

### COMBIOS tables

| Header + | Table (Linux name) | 7000 | 7200 |
| --- | --- | --- | --- |
| 0Ch | ASIC_INIT_1 | 1D9h | 1D2h |
| 14h | BIOS_SUPPORT | F5h ("R100PCI DGD1UN") | 113h ("RG6 AGP DGD1UN") |
| 2Ah, 2Ch | DAC_PROGRAMMING, MAX_COLOR_DEPTH | 6FEFh, 655Ah | 63B3h, 5B72h |
| 2Eh | CRTC_INFO | A05h | 64Bh |
| 30h | PLL_INFO | 62Ah | 9BCh |
| 32h | TV_INFO | 0 | A1F7h |
| 34h | DFP_INFO | 412h | 0 |
| 36h | HW_CONFIG_INFO | 400h | 374h |
| 38h | MULTIMEDIA_INFO | 0 | 380h (Rage Theater) |
| 3Eh | TV_STD_PATCH | 0 | A203h |
| 46h | PLL_INIT | 2EBh | 286h |
| 48h | MEM_CONFIG | 3BCh | 349h |
| 4Ah | SAVE_MASK | 75FAh | 673Ah |
| 4Eh | ASIC_INIT_2 | 25Ah | 1FBh |
| 50h | CONNECTOR_INFO | 40Ah | 0 |
| 52h | DYN_CLK_1 | 39Ch | past the header |
| 5Eh | MISC_INFO | 1CEh | past the header |

PLL_INFO (Linux radeon_combios.c): +0 revision, +08h and +0Ah u16 engine and memory clocks in 10 kHz, +0Eh u16
reference in 10 kHz, +10h u16 reference divider, +12h and +16h u32 VCO minimum and maximum in 10 kHz. The 7000's
(revision 10): 150.00 and 150.00 MHz, 27.00 MHz, 60, 120.00-350.00 MHz. The 7200's (revision 8): 183.00 and
183.00 MHz, 27.00 MHz, 60, 120.00-350.00 MHz. The DDX and radeonfb read +08h as SCLK, Linux KMS as MCLK; on these
two images both are equal.

CONNECTOR_INFO (Linux): a header word (1211h on the 7000), then u16 entries until 0: connector type [15:12] (1
proprietary, 2 CRT, 3 DVI-I, 4 DVI-D, 5 composite, 6 S-video), DDC line [11:8] (1 MONID, 2 GPIO_DVI_DDC, 3
GPIO_VGA_DDC, 4 GPIO_CRT2_DDC), external TMDS [4], TV DAC [0]. The 7000's: 2300h, a CRT on the primary DAC with DDC
on GPIO_VGA_DDC; 3201h, a DVI-I on the TV DAC with DDC on GPIO_DVI_DDC and the internal TMDS. The 7200 has no
connector table; Linux then assumes defaults.

MEM_CONFIG: pairs (count of 2 MB units, MEM_ADDR_MAPPING) ending with a 0 byte; both images list (20h, 2Eh),
(20h, ADh), (10h, 2Dh), (10h, A9h), (08h, 29h), (08h, A5h), (08h, 25h), (10h, 8Dh), (08h, 0Dh), (08h, 89h), then
(04h, 29h) on the 7000 and (04h, 09h) on the 7200. Linux reads the first byte as MB, doubled unless the mapping is
25h. The 7000's RAM reset script follows at 3D5h.

### Init scripts

| Script | Encoding |
| --- | --- |
| Register table (ASIC_INIT_1-4) | u16 entries until 0: op [15:13], register offset [12:0]. op 0: u32 write through MM_INDEX/MM_DATA; op 1: u32 direct write; op 2: u32 AND, u32 OR through MM_INDEX; op 3: the same direct; op 4: u16 delay in µs; op 5: u16 wait command |
| PLL table (PLL_INIT, DYN_CLK_1) | u8 entries until 0: op [7:6], PLL index [5:0]. op 0: u32 write; op 1: u8 byte number, u8 AND, u8 OR; op 2: wait, the index naming it: 1 150 µs, 2 5 ms (DDX) or 1 ms (Linux), 3 until MC_BUSY clears, 4 until DLL_READY sets (each up to 1000 reads), 5 if CLK_PWRMGT_CNTL [24] is set, clear it between 10 ms waits (the DDX first sets MCLK_CNTL [15:0] 1111h) |
| RAM reset | u8 entries until FFh: 0Fh waits for MC_STATUS [1:0] = 3 (up to 20,000 reads); any other byte b, followed by a u16 w: MEM_SDRAM_MODE_REG = (v & FFFF0000h) \| w, then (v & 6FFFFFFFh) \| b << 24; b = 80h sets MEM_SDRAM_RESET, which loads the mode word |

Sources: Linux radeon_combios.c, DDX radeon_bios.c, NetBSD radeonfb_bios.c. The drivers disagree on register-table
op 5: the DDX and NetBSD decode its low byte (03h waits for MC_BUSY clear, 08h for MC_STATUS power-up), Linux the
whole offset (8 MC_BUSY, 9 MC_IDLE). The ATI BIOSes run their own interpreters (7000: C000:6A10 for the RAM script;
7200: C000:5E59), whose waits match these.

The two images' tables, decoded:

| Table | 7000 | 7200 |
| --- | --- | --- |
| ASIC_INIT_1 | SEPROM_CNTL1 [31:24] 04h; BUS_CNTL 5133A3B0h; RBBM_CNTL 4443h; AIC_CNTL [1]; CRTC_GEN_CNTL 04000000h (display requests off); DAC_CNTL FF604102h; PAD_CTLR_STRENGTH; MEM_IO_CNTL_A0, _A1; MC_DEBUG; display and TV registers; BUS_CNTL [4] cleared | BUS_CNTL 5133A3B0h; CRTC_GEN_CNTL 04000000h; DAC_CNTL FF604102h; PAD_CTLR_STRENGTH; D00h |
| PLL_INIT | SCLK_CNTL FFFFFFF8h, MCLK_CNTL 0A350000h, VCLK_ECP_CNTL 0, PIXCLKS_CNTL 0, wait; PPLL_REF_DIV 3Ch, M_SPLL_REF_FB_DIV 0142420Ch, MPLL_CNTL 0400FC30h, SPLL_CNTL 0400BC33h, PPLL_CNTL A703h, MDLL_CKO 538h, MDLL_RDCKA 08800880h; wake MPLL, MCLK_CNTL 0A350012h, the DLLs, SPLL; PLL_PWRMGT_CNTL 0007C000h; SCLK_CNTL FFFFFFFAh; PPLL_DIV_0-3; wake PPLL; VCLK_ECP_CNTL source 3; CLK_PIN_CNTL [4] | SCLK_CNTL 1FFF0000h, MCLK_CNTL 003F0000h, PPLL_REF_DIV 3Ch, M_SPLL_REF_FB_DIV 0151510Ch, MPLL_CNTL 0400FC33h, SPLL_CNTL 0400BC33h, PPLL_CNTL A403h, MDLL 0Fh-11h, CLK_PIN_CNTL 0; wake MPLL, MCLK_CNTL AA3F1212h, the DLLs, wait for DLL_READY, SPLL; SCLK_CNTL 1FFF0007h; PPLL_DIV_0-3; wake PPLL; VCLK_ECP_CNTL source 3; CLK_PWRMGT_CNTL [10]; PLL_PWRMGT_CNTL 01000007h |
| ASIC_INIT_2 | MEM_CNTL \| 2E00h; MEM_SDRAM_MODE_REG 50320032h; EXT_MEM_CNTL 1205356Bh; MC_AGP_LOCATION 000FFFF0h; MC_FB_LOCATION FFFF0000h; MEM_INIT_LATENCY_TIMER 77777777h; MEM_IO_OE_CNTL 00010066h; BIOS_0 [2]; BUS_CNTL1 [31], [27:26]; AGP_CNTL [7:0] 0 and [20:17] set | MEM_CNTL \| 20002000h; MEM_SDRAM_MODE_REG 403A0000h; EXT_MEM_CNTL 1605356Ah; MC_AGP_LOCATION, MC_FB_LOCATION as the 7000; MEM_INIT_LATENCY_TIMER 44334244h; MEM_IO_CNTL_A0-B1; MEM_IO_OE_CNTL 6666h; MC_DEBUG; RBBM_CNTL 4442h; BIOS_0 [2] |

### What POST does

Traced from power-on to the system BIOS's "DISK BOOT FAILURE" on an i440BX board.

Radeon 7000 PCI (113-85534-101):
1. On entry it writes its ROM segment and 0048h to BIOS_1_SCRATCH.
2. Every register access first finds the I/O BAR again through PCI configuration mechanism 1, at the bus and device
   it keeps at 11Eh in its shadow, scanning the bus if the id does not match: about 4,600 lookups a POST. Registers
   below 100h it reaches directly, the rest through MM_INDEX and MM_DATA.
3. The ASIC_INIT_1 registers, and the clocks in the PLL_INIT order above, its waits timed on the
   [test counter](#test-counter).
4. Memory init: the RAM reset script at ROM 3D5h, whose 0Fh opcode polls MC_STATUS [1:0] up to 8000h times, then
   MEM_CNTL, EXT_MEM_CNTL, MC_AGP_LOCATION, MC_FB_LOCATION (FFFF0000h) and MEM_INIT_LATENCY_TIMER.
5. VRAM sizing through MM_INDEX with MM_APER (below); CONFIG_MEMSIZE's high word 0200h with 32 MB, 0400h with 64 MB.
6. The monitor's EDID by bit-banging GPIO_DVI_DDC, not the VGA connector's pads ([Display](ati-radeon-display.md)).
7. The system BIOS then sets modes 3 and 12h through INT 10h; POST makes no VBE call.

Radeon 7200 AGP (113-70702-100):
1. Its delay routine is the 7000's: about 235 ms of 1 µs waits in a POST.
2. Its script interpreter (C000:5E59) has two waits on CLK_PWRMGT_CNTL, each up to CX reads: opcode 3 while MC_BUSY
   is set, opcode 4 until DLL_READY is set. A DLL_READY that reads 0 costs 999 reads.
3. It sizes each channel alone (ROM code C000:A216), then sets MEM_NUM_CHANNELS when both hold memory.
4. It probes a Rage Theater through VIPH_REG_ADDR and VIPH_REG_DATA (MMIO 80h, 84h).

Sources: VBIOS traces on the emulator; the ROM images.

### VRAM sizing

The ATI BIOS walk (7200 C000:A2E2 with its MEM_CONFIG table; the 7000 runs the same walk on its one channel):
1. (7200) MEM_CNTL |= 20002000h. For channel A, then (R100) channel B with MEM_USE_B_CH_ONLY:
2. For each (count, mapping) pair in MEM_CONFIG: write the mapping to the channel's MEM_ADDR_MAPPING byte (MEM_CNTL
   byte 1 for A, byte 3 for B); for k = 0 to count − 1 write AAAAAAAAh + k × 11111111h at VRAM k × 2 MB through
   MM_INDEX = 80000000h | k << 21 and MM_DATA; read them all back.
3. The first pair whose patterns all read back sizes the channel: count × 2 MB.
4. CONFIG_MEMSIZE [31:16] = (sum of the channels' counts) × 20h; MEM_CNTL [0] set if both channels have memory.

A pattern past the memory lands on a lower one and overwrites it, so a mapping larger than the memory fails. A 64 MB
7200 sizes 32 MB per channel and reports 64 MB; if each channel reached the whole memory it would report 128 MB, as
an early model did, and the 7189 driver then placed textures past the memory (traces; `mc_channel_tests`).

Linux's COMBIOS path for a card the BIOS did not run walks the same table, writing DEADBEEFh at every MB from the
top down through MM_INDEX | MM_APER and reading each back. With one pattern it cannot see aliasing; it relies on
missing memory not answering (Linux radeon_combios.c).

Drivers then size from the registers: CONFIG_MEMSIZE (an M6 reading 0 is taken as 8 MB and written back); Linux KMS
uses max(CONFIG_MEMSIZE, CONFIG_APER_SIZE, BAR0 length) for the MC window, and the DDX raises the size to the
aperture's when that is larger.

### INT 10h and VBE

Both images carry a VBE 2.0 information block template ("VESA" at ROM 4A38h on the 7000, 3FCAh on the 7200, with
"VBE2" at 4ADBh and 407Bh) and a protected-mode information block ("PMID" at 562Ah and 1A7Ah). The 7000's OEM string
is "ATI RADEON VE" (ROM 180h). On XP the VESA calls (4F00h, 4F01h) come from the VGA save driver, not ATI's
miniport (trace). Catalyst 6.2's Windows 98 mode set runs through the video BIOS (trace).

### Primary and secondary cards

The VGA_DISABLE strap makes a chip an extended-mode controller (SUB_CLASS 80h); CFG_VGA_IO_DIS turns the legacy I/O
decode off at run time and GENMO_WT VGA_RAM_EN the legacy memory. Linux treats a card as posted when CRTC_GEN_CNTL
or CRTC2_GEN_CNTL has CRTC_EN or CONFIG_MEMSIZE ≠ 0; otherwise KMS runs ASIC_INIT_1, PLL_INIT, ASIC_INIT_2,
ASIC_INIT_4, the RAM reset, ASIC_INIT_3, the RAM sizing and DYN_CLK_1 itself, and the X server re-POSTs through
int10 when CONFIG_MEMSIZE reads 0 (Linux radeon_device.c, radeon_combios.c; DDX radeon_driver.c). The model treats
a second instance of the device as secondary, its VGA_DISABLE strap set: CONFIG_XSTRAP [0] reads 1 (RRG p. 2-386),
SUB_CLASS_INF 80h (p. 2-5), its VGA decode and VGA memory mapping are off, CFG_VGA_IO_DIS or not, and its ROM stays
behind its BAR (`secondary_card_tests`). No option sets the strap on the first board.

## Programming sequences

### Driver bring-up (Linux KMS, r100)

1. Map BAR2; read the ROM (clearing BIOS_DIS_ROM if needed). If not posted, run the COMBIOS tables.
2. Size memory (above); place VRAM and the GTT; [move the map](#moving-the-map).
3. PCI board: enable the PCI GART. AGP board: set up AGP, then MC_AGP_LOCATION and AGP_BASE.
4. Clear BUS_CNTL BUS_MASTER_DIS. Save HOST_PATH_CNTL for the HDP flushes.
5. Enable interrupts (below), then start the CP ([CP](ati-radeon-cp.md)).

### Interrupt setup

- Linux KMS: GEN_INT_CNTL = the wanted subset of SW_INT_EN, CRTC_VBLANK, CRTC2_VBLANK, FP_DETECT, FP2_DETECT, read
  back. Handler: s = GEN_INT_STATUS; write s back; act on bits 25, 0, 9, 4, 10; repeat until the masked status is 0.
  Disable: GEN_INT_CNTL = 0, wait 1 ms, write GEN_INT_STATUS back to itself.
- UMS DRM: GEN_INT_CNTL = 0, acknowledge pending SW_INT, CRTC_VBLANK and CRTC2_VBLANK, then set SW_INT_EN; its fence
  is SCRATCH_REG3 then SW_INT_SET through the ring.

### PCI GART enable (Linux KMS)

```
AIC_CNTL    |= 2                 DIS_OUT_OF_PCI_GART_ACCESS
AIC_LO_ADDR  = gtt_start
AIC_HI_ADDR  = gtt_end           inclusive
AIC_PT_BASE  = table bus address table[i] = bus address of page i, little-endian
AIC_CNTL    |= 1                 PCIGART_TRANSLATE_EN
```

### AGP enable (DDX)

```
read AGP_STATUS (MMIO F5Ch); choose 4x, 2x or 1x; the kernel's AGP driver sets bridge and AGP_COMMAND
AGP_CNTL   |= 000E0000h          before the R200
AGP_BASE    = aperture bus base
MC_AGP_LOCATION = ((start + size − 1) & FFFF0000h) | (start >> 16)    (DRM)
```

## Driver flows

- **Video BIOS (both boards):** ASIC_INIT_1, PLL_INIT, the RAM reset, ASIC_INIT_2's memory registers, sizing,
  CONFIG_MEMSIZE; the MC map left as VRAM at MC 0 and no AGP window. All through the I/O BAR.
- **Catalyst 6.2, Windows 98, 7000:** reads the CONFIG block before mapping the frame buffer; checks a board id on
  AMCGPIO (5Ah); MC_FB_LOCATION E3FFE000h, DISPLAY_BASE_ADDR and DISPLAY2_BASE_ADDR E0000000h; PCI GART at
  E4000000h-E7FFFFFFh with AIC_CNTL 2 then 3; ring and write-back copies in the GART window; eight surfaces;
  RBBM_SOFT_RESET 25h then 0; waits for the DMA queues; on an R100 (5144h) also waits for MMIO A10h [15:0] = 3333h.
- **ATI 4.13.7189, Windows 98, 7200:** names the chip from PCI revision << 8 | CFG_ATI_REV_ID through a table in
  ATI2VXAG.VXD: 0-3 give indexes 1-4, 100h gives 5; its OpenGL driver says " Prototype" below 3, " LE" at 3 (CFG 2,
  A13), nothing at 4 (CFG 3) and " SE" above. It trusts CONFIG_MEMSIZE for texture placement.
- **XP in-box ati2mtag 6.14.10.6462:** on the 7200 MC_AGP_LOCATION EBFFE800h and AGP_BASE E8000000h, indirect
  buffers and textures in AGP memory; on the 7000 no AGP; GUI DMA after fences; HOST_PATH_CNTL 0 before glyph runs.
- **Catalyst 6.11 and 6.13.3276, XP:** the miniport saves CONFIG_XSTRAP, BUS_CNTL1, TEST_DEBUG_CNTL, AGP_CNTL and
  MEDIA_0_SCRATCH at start, writes DISPLAY2_BASE_ADDR E0000000h, and writes MMIO A0h 0 and A4h FFFFFFFFh, registers
  in neither the RRG nor the DDX. 6.13.3276 binds the 7200 by subsystem 001A1002h only.
- **Linux, Debian 6.0 KMS:** the bring-up above; vertex buffers at GTT addresses on the 7200.

Per-driver detail is in [Drivers](ati-radeon-drivers.md).

## Verify

Tests in `tests/video/ati/vid_ati_radeon_test.c` (CTest `ATI.Radeon`, target `ati_radeon_tests`):

| Test | Checks |
| --- | --- |
| `config_tests` | 7000 header as lspci shows it, capability chain, BAR sizes, decode opening with COMMAND |
| `r100_agp_tests` | 7200 header, AGP first, 512 KB BAR2 repeating, CFG_ATI_REV_ID 3, AGP_BASE [21:0] reading 0, the AGP window at AGP_BASE, out of reach with BUS_MASTER_DIS |
| `mc_channel_tests` | the BIOS sizing walk on both boards at 32 and 64 MB, per channel and both channels |
| `register_tests` | undeclared registers by lanes, MM_INDEX/MM_DATA with and without MM_APER, PLL_WR_EN, CLOCK_CNTL_INDEX mask, BIOS scratch, the configuration mirror, BAR0 wrapping |
| `config_block_tests` | CONFIG apertures, read-only registers, CONFIG_CNTL and the VGA decode, HOST_PATH_CNTL mask, register aperture 1 |
| `strap_tests` | CONFIG_XSTRAP on both boards, VGA_DISABLE and ROM 73h's AP_SIZE; CONFIG_BONDS 0; both read only |
| `secondary_card_tests` | a second board: VGA_DISABLE, SUB_CLASS 80h, no VGA ports or memory, its ROM at its BAR; the first board VGA |
| `agp_regs_tests` | AGP_COMMAND's mask and SBA_EN, its read-only MMIO mirror; AGP_CNTL reset, Linux's 000E0000h, every bit kept |
| `ap_size_tests` | AP_SIZE 00, 01, 10 sizing BAR0, its decode and CONFIG_APER_SIZE; aperture 1 reaching aperture 0's memory |
| `hdp_aper_tests` | HDP_APER_CNTL 1: aperture 1 above aperture 0 in memory and in the surfaces' bounds; 0: both alike |
| `bus_cntl1_tests` | BUS_CNTL1 reset, the 7000's ASIC_INIT_2 update, writable mask |
| `bus_cntl_tests` | BUS_CNTL reset and write-only bits, HI_STAT and BM_STATUS read-only fields |
| `bios_dis_rom_tests` | BIOS_DIS_ROM hiding the ROM BAR and showing it again; SEPROM_CNTL1 reset and mask |
| `power_state_tests` | D1 blanking the display and border; D3hot closing the BARs, ROM and VGA decodes; D0 opening them and redrawing |
| `pmcsr_tests` | PMI_PMC_REG 0602h; POWER_STATE taking D1, D2 and D3 on both boards; the other fields and PMI_DATA reading 0; the read-only F54h mirror |
| `pad_tests` | PAD_CTLR_STRENGTH, PAD_CTLR_UPDATE, PAD_AGPINPUT_DELAY resets and masks; the BIOSes' strength update |
| `hdp_scratch_tests` | SW_SEMAPHORE and HDP_DEBUG masks |
| `hdp_tests` | HOST_PATH_CNTL reset and mask; a BAR0 read after a fill with no flush, after the DDX's HDP reset; Linux's ring flush |
| `media_scratch_tests` | MEDIA_0/1_SCRATCH reset and storage, declared in the trace |
| `vga_page_tests` | MEM_VGA_WP_SEL and _RP_SEL: their mask and the BIOS's word write; the window unpaged in VGA and extended modes; VGA_MEM_PS_EN paging each half for writes and reads, with VGA_ATI_LINEAR (32 KB) and without (8 KB of the window); the 128 KB window's B0000h half and MISC's RAM enable; a reset |
| `clock_tests` | the test counter as the BIOS delay routine polls it; PLL_MASK_READ_B's three masked bits |
| `ppll_tests` | PPLL resets, Catalyst's atomic update, vsync-synchronous update, VGA set selection, post code 5 |
| `vclk_ecp_tests` | VCLK_ECP_CNTL reset 0, declared in the trace; its gating fields and ECP_DIV kept; the pixel clock's rate unchanged |
| `clk_pwrmgt_tests` | the RRG's reset with DLL_READY; MC_BUSY 0 and DLL_READY 1, read only; the other fields kept |
| `pll_reset_tests` | CLK_PIN_CNTL, SPLL_CNTL, SCLK_CNTL, MPLL_CNTL, MCLK_CNTL resets; the 7000 BIOS's CLK_PIN_CNTL byte write |
| `pll_storage_tests` | AGP_PLL_CNTL reset and ROM gains, MCLK_MISC and test macro masks |
| `pll_pwrmgt_tests` | PLL_PWRMGT_CNTL reset and its read-only readbacks; TCL_CLOCK_ACTIVE_RD under TCL_BYPASS_DISABLE on the 7200 |
| `bus_clock_tests` | MCLK code 0 on the PCI and the AGP bus clock; SCLK code 0 undivided |
| `pll_power_tests` | SPLL and MPLL SLEEP and RESET stopping codes 1-4 and 7, the wake order, MCLK code 0 running on |
| `memory_tests` | MC_STATUS 7, CONFIG_MEMSIZE high-word write and mask |
| `mc_storage_tests` | memory timing, pad and debug registers: RRG resets, both BIOSes' table values kept |
| `mc_idle_tests` | MC_IDLE clear for a fill's time in the bandwidth model |
| `dynclk_tests` | DYN_CLK_1's gating fields kept on both boards: SCLK_CNTL latencies and FORCE bits, MCLK_CNTL FORCE bits, SCLK_DYN_START_CNTL, PIXCLKS_CNTL (reset 0, declared); SCLK and MCLK rates unchanged |
| `master_abort_tests` | RECEIVED_MASTER_ABORT on an unclaimed bus-master read and write, W1C |
| `bus_master_gate_tests` | BUS_MASTER_EN clear and BUS_MASTER_DIS set each stop bus reads, writes and GART table reads, video memory still reached; the CP's ring and an IB in the GART held, then run at the COMMAND or BUS_CNTL write that opens the gate |
| `surface_tests` | Catalyst's macro-tiled desktop through SURFACE0, both apertures, tile-crossing accesses |
| `macro_pair_tests` | Macro tiles at ATI's ICD's addresses: SURFACE0 at 3, 4 and 10 tiles a band, the 3D colour buffer at 32 bpp, a 2D copy across a pair and a band |
| `macro_micro_tests` | Micro tiles in macro tiles at the ICD's addresses: SURFACE0 TILE_MODE 1 at 768 and 1024 bytes a line, the 3D colour buffer paired and unpaired, a 2D copy into tiling 3 across a tile and a band |
| `surface_depth_tests` | TILE_MODE 2 and 3 at Mesa's depth addresses on both chips, a byte inside a pixel, PITCHSEL bit 0 ignored for 32-bit depth; the R100's 3D depth read back as rows |
| `surface_swap_tests` | surface and NONSURF byte swaps per aperture, a surface with PITCHSEL 0, translation off, bytes and words, a dword across a surface's end |
| `surface_flags_tests` | SURFACE_ACCESS_FLAGS for a surface, NONSURF, LINEAR and the VGA window; the SURFn_INFO mirrors; SURFACE_ACCESS_CLR; moved bounds |
| `irq_tests` | GUI_IDLE at reset, latching, W1C, SW_INT_SET, GEN_INT_CNTL mask |
| `address_space_tests` | MC window bits, VRAM wrap, PCI GART translation, TLB registers, DIS_OUT_OF_PCI_GART_ACCESS |
| `dma_tests` | DTAQ_AVAIL depths, a GUI table through the GART to VRAM and to a register with swap, INTDIS |
| `dma_regs_tests` | DMA_*_STATUS mask D00000h and depths 2, 8; TABLE_ADDR reading 0; ACT_DSCRPTR and COMMAND after a table |
| `engine_time_tests` | the BIOS clocks (148.5 MHz), bytes per clock, engine time and RBBM_STATUS |
| `trace_tests` | `BOX_VIDEO_TRACE` lines, "unclaimed" registers and PLL indices, `fb` |

`BOX_VIDEO_TRACE` set to anything logs every register, PLL and VGA access, with the code address
(`RADEON MMIO W [c000:00000042] off=3ff0 size=4 value=00000007 unclaimed`, `RADEON PLL R ... index=3e ...`); with
`fb` in its value video memory accesses too (`RADEON FB W ... addr=00000010 size=1 value=5a`). `RADEON_GFX3D` picks
the renderer backend and does not affect this block.

## Open hardware checks

- CLK_PWRMGT_CNTL on an R100 during and after POST: an M6 reads MC_BUSY 1 and DLL_READY 0 after POST, yet the 7200
  BIOS waits for the opposite.
- CFG_ATI_REV_ID of a retail R100: no public dump.
- The rate SCLK_SRC_SEL 7 (MPLL) gives on the 7200: the model's 182.25 MHz (MCLK) fits its PLL table's 183 MHz.
- SCLK code 0's source: Linux clears CLK_PIN_CNTL's DONT_USE_XTALIN and moves SCLK to it while the SPLL sleeps.
- MEM_ADDR_MAPPING smaller or larger than the devices: which addresses alias; why the table gives 25h 16 MB.
- AGP_CNTL [7:0] (MAX_IDLE_CLK or aperture size) and the effect of PENDING_SLOTS (000E0000h).
- AP_SIZE 01 and 10: does CONFIG_APER_SIZE read half of BAR0? AP_SIZE 11.
- TEST_CLK0 codes other than 1.
- When GUI_IDLE_STAT latches again after reset (each busy-to-idle edge, as on the Rage 128?).
- The HDP read cache, APER_REG_ENDIAN; which of two overlapping surfaces wins.
- Byte swaps while SURF_TRANSLATION_DIS is set: that field says they still follow the surfaces, the NONSURF fields
  say they are "always used" then. Swap code 3.
- What reaches the bus through the PCI board's MC_AGP_LOCATION window; which window wins when FB and AGP overlap.
- RBBM_SOFT_RESET: which registers each bit resets.
- DMA ABORT_EN, ACTIVE, and queue behaviour with more than one table queued.
- The PPLL with a 5.4 MHz comparator input (Catalyst 6.2's REF_DIV 5).
- MMIO A10h, which Catalyst 6.2 polls for 3333h on an R100. 4.13.7189's VxD polls it after a DMA start and after
  a capture event, on chips other than the RV100 and M6, unless CONFIG_XSTRAP bit 13 sets its skip flag: with
  XSTRAP 0 the model's never polls (decompiled). A20h-A50h take DMA table addresses for channels 1-4 beside
  DMA_GUI and DMA_VID, so A10h [15:0] is plausibly four 4-bit VIP queue counts. MMIO A0h and A4h written by
  Catalyst 6.11.
- CONFIG_XSTRAP on the two boards.

## Model choices

- The R100's CFG_ATI_REV_ID is 3, the value the 7189 driver names plain "Radeon"; the RV100's 1 is a dump's.
- MC_STATUS reads 7 but while engine work takes its time, when MC_IDLE reads 0; CP fetches and DMA take no time.
  CLK_PWRMGT_CNTL MC_BUSY 0 and DLL_READY 1.
- PLL_PWRMGT_CNTL's APM_PWRSTATE_RD reads 0, the chip in D0; TCL_CLOCK_ACTIVE_RD reads 0 with the TCL clock's power
  management on, the TCL idle between draws, and on the RV100.
- No clock is gated: CLK_PWRMGT_CNTL, the FORCE and latency fields, VCLK_ECP_CNTL's and PIXCLKS_CNTL's gating bits
  are kept, and SCLK, MCLK and the pixel clock keep their rates.
- Memory wraps by the channels reached; MEM_ADDR_MAPPING, timing and pad registers are stored without effect.
- The pad readbacks read 0 and the ROM's pad strengths (71h, 72h) load nowhere: the pinout ties them to
  PAD_CTLR_STRENGTH's override but names no field.
- The FB window is tested before the AGP window; the PCI board's AGP window reads 0 and drops writes.
- A master abort is latched for the engines' PCI cycles only: the AGP window's requests are the chipset's to answer,
  and the GART's page table reads are not checked.
- The GART page table is read on every page access, no TLB.
- Textures outside VRAM are copied in at each draw that samples them (`vid_ati_stage.c`).
- GEN_INT_CNTL bit 31 is writable (Linux's VIDDMA enable); GUI_IDLE latches only at reset.
- With bus mastering off the CP holds before a packet on the bus; what cannot wait in the model (the engines and
  DMA channels, which run their work at once, and the CP's RPTR and scratch copies) reads 0 from the bus and loses
  its writes there, with no master abort. An address the GART would discard waits too: the gate comes first.
- Undeclared registers keep what is written.
- RBBM_SOFT_RESET is stored only, but for SOFT_RESET_CP ([CP](ati-radeon-cp.md)).
- DMA tables run whole when written; DTAQ_AVAIL reads the full depth; the dword and 65,536-descriptor rules above.
- SCLK and MCLK source code 7 (the other PLL) reads as that PLL divided by its own domain's code, so the 7200's
  engines run at its memory clock; MCLK code 0 is the bus clock; SCLK code 0 and codes 5 and 6 read as the PLL
  undivided, as Linux does, and run on while it sleeps. A PLL runs as soon as SLEEP and RESET are clear, with no
  lock time.
- Engine time as in [Bandwidth](#bandwidth-model); no time while the clocks read 0.
- The test counter counts XTALIN only (TEST_CLK0 1); other codes count nothing.
- CONFIG_APER_SIZE is half of BAR0 under every AP_SIZE; the reserved 11 sizes BAR0 as 00. MM_DATA's MM_ADDR
  takes an aperture as a BAR0 offset does. Of PMCSR only the power state is kept; D1 and D2 change only the DAC.
- ROMIDCFG reads 6 (ST serial ROM) on both boards: the 7000's flash is a Winbond W25P10, an M25P10-compatible part,
  and the AGP RV100 dump reads 6; the 7200's ROM part is not known.
- Surfaces: first match wins; the depth tilings in the R100's depth tiles on the RV100
  too (no source gives the RV100's; its 3D engine keeps depth in rows or the colour tilings); HOST_PATH_CNTL stored but for
  HDP_APER_CNTL.
- Byte swaps follow the surfaces with SURF_TRANSLATION_DIS set, as that field says; code 3 swaps nothing.
- MM_DATA's video memory accesses raise the access flags as BAR0's do.
- The VGA window is paged by VGA_MEM_PS_EN alone, as the RRG says and both BIOSes program it, not also in extended
  modes as the Rage 128 model does. A page is 32 KB of the window with VGA_ATI_LINEAR and 8 KB without, the BIOSes'
  units. VGA_128KAP_PAGING is stored only: a 128 KB window's B0000h half, and a window MISC's RAM enable turns off,
  keep the VGA's decode.
- A second instance of a board is the secondary card: the strap goes with the instance, not a board option.

## Sources

- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM, Rev 0.01, August 2000.
- ATI Technologies, "Mobility M6 Pinout Specifications" (M6 Controller Specifications), preliminary, June 2000:
  ROM based straps (Table 2-25), strap latching (Table 2-26), strap readback (Table 2-27).
- ATI Technologies, "RAGE MOBILITY M6 Graphics Subsystem Design Guide", 2000: interface straps, section 4.7.
- ATI Technologies, "Rage 128 Register Reference Guide": TEST_DEBUG_MUX test clock codes.
- Video BIOS images: ATI Radeon 7000 PCI, RV100 113-85534-101
  ([archive.org](https://archive.org/details/ati-7000-pci-w-25-p-10-soic-8)); ATI Radeon 64MB DDR VIVO,
  113-70702-100 ([The Retro Web](https://theretroweb.com/)).
- Traces on the emulator: both VBIOSes' POST; Catalyst 6.2 (Windows 98 SE) on the 7000 to the desktop and through
  3DMark; ATI 4.13.7189 (Windows 98 SE) on the 7200 under Quake III and 3DMark 2000; XP SP3 in-box ati2mtag
  6.14.10.6462, Catalyst 6.11 and 6.13.3276 on both boards; Debian 6.0 KMS with Mesa 7.7.1 on the 7200.
  Reverse engineering of ATI2VXAG.VXD (Catalyst 6.2) and of the two ROMs.
- Linux, drivers/gpu/drm/radeon (2.6.32 and 6.12): r100.c, r100d.h, radeon_reg.h, radeon_combios.c, radeon_bios.c,
  radeon_device.c, radeon_clocks.c, radeon_legacy_crtc.c, radeon_legacy_tv.c, radeon_agp.c, radeon_cp.c,
  radeon_irq.c; drivers/video/fbdev/aty/radeon_base.c, radeon_pm.c
  ([kernel.org](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/radeon)).
- xf86-video-ati 6.13.1: radeon_reg.h, radeon_driver.c, radeon_bios.c, radeon_dri.c, radeon_accel.c,
  legacy_crtc.c
  ([freedesktop.org](https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati)).
- NetBSD sys/dev/pci/radeonfb.c, radeonfb_bios.c ([NetBSD source](https://github.com/NetBSD/src/tree/trunk/sys/dev/pci)).
- Register and lspci dumps: [linux-hardware.org](https://linux-hardware.org) probes;
  [Launchpad bug 272991](https://bugs.launchpad.net/bugs/272991) (an RV100 "QY");
  [kernel bug 196563](https://bugzilla.kernel.org/show_bug.cgi?id=196563) (an M6); Red Hat bugzilla attachments
  301902, 159379, 124335 and 17647.
- PCI-SIG, "PCI Bus Power Management Interface Specification", revision 1.1.
- The 86Box model: `src/video/ati/vid_ati_radeon.c`, `vid_ati_radeon.h`, `vid_ati_radeon_clock.c`,
  `vid_ati_radeon_mc.c`, `vid_ati_radeon_gart.c`, `vid_ati_radeon_surface.c`, `vid_ati_radeon_irq.c`,
  `vid_ati_radeon_dma.c`, `vid_ati_radeon_engine.c`, `vid_ati_radeon_cp.c`, and the shared `vid_ati_pci.c`,
  `vid_ati_clock.c`, `vid_ati_regs.c`, `vid_ati_stage.c`.
