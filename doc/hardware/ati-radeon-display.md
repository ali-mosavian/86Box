# ATI Radeon R100 display and video overlay

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · Display · [CP](ati-radeon-cp.md) ·
[2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) · [Drivers](ati-radeon-drivers.md) ·
[Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

This chapter covers everything between a frame in video memory and the VGA connector of the Radeon 7200 AGP (R100)
and Radeon 7000 PCI (RV100): VGA compatibility, the primary CRTC and its scanout, the DAC and palette, the hardware
cursor, the pixel clock PLL, the DDC pads and the hardware I2C master, the display interrupts and the OV0 video
overlay. It also records what the second CRTC, flat-panel and TV-out blocks are and what drivers probe there; the
boards do not use them and the model does not emulate them. The display reads memory by memory-controller (MC)
address. MC_FB_LOCATION, the apertures, the CLOCK_CNTL_INDEX access protocol, the tile layouts and the engine and
memory clocks are in [Bus and memory](ati-radeon-bus.md). Flips queued from the ring (WAIT_UNTIL) are in
[CP](ati-radeon-cp.md), and each driver's use of this block in full is in [Drivers](ati-radeon-drivers.md).

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| CRTC | Timing generator and scanout fetch. CRTC1 drives the primary DAC. CRTC2 exists on the RV100 only, at CRTC1 + 100h (Linux radeon_legacy_crtc.c). |
| Extended display | CRTC_GEN_CNTL.CRTC_EXT_DISP_EN = 1: the CRTC_* registers time and fetch the display. With it clear, the VGA core does. |
| Character | 8 pixels. Horizontal CRTC fields count characters, vertical fields count lines. |
| MC address | An address in the memory controller's space. Video memory sits at MC_FB_LOCATION; Catalyst 6.2 and the 7189 driver put it at MC E0000000h. |
| PPLL | The pixel clock PLL, PLL 02h to 07h, reached through CLOCK_CNTL_INDEX/CLOCK_CNTL_DATA. |
| OV0 | The back-end video scaler (overlay). ECP is its clock. |
| Programmed and active sets | OV0 keeps two copies of its registers: the one the CPU writes and the one in force. OV0_REG_LOAD_CNTL.OV0_LOCK holds the copy. |
| Macro tile | A 2 KB block of 256 bytes by 8 lines; tiles run side by side along 8-line bands (model, DDX legacy_crtc.c). |
| 10-bit space | The overlay colour path's units, 0 to 3FFh, four times the 8-bit value. |

### Display path

```text
 video memory (MC_FB_LOCATION)
 +-------------------+    +-------------------+    +------------------+    +-----------------+
 | frame (rows or    |--->| CRTC1 fetch       |--->| depth expand,    |--->| graphics key,   |
 | macro tiles)      |    | DISPLAY_BASE_ADDR |    | palette lookup   |    | OV0 over        |
 | cursor image      |    | + CRTC_OFFSET     |    | (DAC_CNTL)       |    | graphics, then  |
 | overlay buffers   |    | CRTC_PITCH        |    +------------------+    | cursor on top   |
 +-------------------+    +---------+---------+                            +--------+--------+
          |                         ^                                               |
          |  OV0_BASE_ADDR          | CRTC_H/V timing, OVR border                    v
          +-->  OV0 scaler: fetch, filters, LIN_TRANS, gamma  ------------->  primary DAC --> VGA
 XTALIN 27 MHz --> PPLL (REF_DIV, FB_DIV, post) --> VCLK_ECP_CNTL --> pixel clock; ECP = pixel clock / 2^ECP_DIV
 monitor EDID <---- GPIO_*_DDC pads (bit-banged I2C)
```

The VGA core, when it drives the display, shares the palette and DAC. The model composes the overlay over graphics
and the cursor over both (svga core order), and the overscan border round the active area.

### Chip differences

| Item | R100 (7200, 5144h-5147h) | RV100 (7000, 5159h/515Ah) | Source |
| --- | --- | --- | --- |
| CRTCs | 1 | 2 (CRTC2 not modelled) | Linux radeon_legacy_crtc.c |
| DACs | Primary | Primary and TV DAC (TV_DAC_CNTL 88Ch) | Linux radeon_legacy_encoders.c |
| TV encoder | None | Yes | Linux radeon_legacy_tv.c |
| OV0_LIN_TRANS coefficients | S3.11 | S3.8 | DDX radeon_video.c, model |
| GRPH_BUFFER_CNTL.STOP_REQ limit | 7Ch | 5Ch | DDX legacy_crtc.c |
| PLL access erratum | None | Wait after each PLL access (CHIP_ERRATA_PLL_DELAY) | DDX radeon_driver.c, Linux r100.c |
| Board monitor DDC pad | GPIO_VGA_DDC | GPIO_VGA_DDC | model (BIOS connector table) |

## VGA compatibility

The VGA core answers at ports 3B0h to 3DFh and at the same offsets in the register aperture (MMIO 3B0h to 3DFh,
DDX radeon_reg.h). MISC bit 0, GENMO_MONO_ADDRESS_B, puts the CRTC ports at 3D4h/3D5h, clear at 3B4h/3B5h (M6 RRG
p. 2-16); the CRTC index has six bits (p. 2-172); CR11 bit 7, C0T7_WR_ONLY, protects CR00 to CR06 and CR07 but its
bit 4 (pp. 2-174, 2-178; vid_ati_vga.c, `vga_crtc_tests`). What indices past CR18h hold the guide does not say. Linux turns VGA memory decode off by clearing GENMO_WT (MMIO 3C2h) bit 1 (Linux r100.c).

| MMIO | Register | Bits | Reset | Acc | Meaning | Source |
| --- | --- | --- | --- | --- | --- | --- |
| E0h | CONFIG_CNTL | [8] CFG_VGA_RAM_EN | 0 | RW | VGA memory enable; the model ORs in MISC bit 1 on reads | M6 RRG p. 2-6, model |
| | | [9] CFG_VGA_IO_DIS | 0 | RW | 1 turns the legacy VGA I/O decode off | M6 RRG p. 2-6, model |
| | | [19:16] CFG_ATI_REV_ID | chip | R | Revision; see [Bus and memory](ati-radeon-bus.md) | M6 RRG p. 2-6 |

### VGA CRTC mirror bits

CR00 to CR12 hold no timing of their own for these fields: they are mirror bits of the extended CRTC's timing
registers, so a write at either side reads back at both (M6 RRG pp. 2-172 to 2-179). The model mirrors both ways,
in VGA and extended modes; CR11 bit 7 protects the VGA side only.

| VGA | Bits | Extended field | Bits |
| --- | --- | --- | --- |
| CR00 | [7:0] | CRTC_H_TOTAL_DISP.CRTC_H_TOTAL | [7:0] |
| CR01 | [7:0] | CRTC_H_TOTAL_DISP.CRTC_H_DISP | [23:16] |
| CR04 | [7:0] | CRTC_H_SYNC_STRT_WID.CRTC_H_SYNC_STRT_CHAR | [10:3] |
| CR05 | [4:0] | CRTC_H_SYNC_STRT_WID.CRTC_H_SYNC_WID | [20:16] |
| CR06 | [7:0] | CRTC_V_TOTAL_DISP.CRTC_V_TOTAL | [7:0] |
| CR07 | 0, 5 | CRTC_V_TOTAL bits 8, 9 | [9:8] |
| CR07 | 1, 6 | CRTC_V_DISP bits 8, 9 | [25:24] |
| CR07 | 2, 7 | CRTC_V_SYNC_STRT bits 8, 9 | [9:8] |
| CR10 | [7:0] | CRTC_V_SYNC_STRT_WID.CRTC_V_SYNC_STRT | [7:0] |
| CR11 | [3:0] | CRTC_V_SYNC_STRT_WID.CRTC_V_SYNC_WID | [19:16] |
| CR12 | [7:0] | CRTC_V_TOTAL_DISP.CRTC_V_DISP | [23:16] |

The blanking registers CR02, CR03, CR15 and CR16 have no mirror; the extended bits above each field's range keep
their value at a VGA write. Not modelled: the guide's other mirror bits (CR0C/CR0D into CRTC_OFFSET, CR13 into
CRTC_PITCH, CR18 and the line-compare bits into CRTC_VLINE) and the shadow set CR40h up, which VCRTC_IDX bit 6
selects and FP_CRTC_* mirrors.

Both BIOSes depend on it: at every mode set they write CR12 = V_DISP − 1 and read CRTC_V_TOTAL_DISP back (7000
c000:2192). A mismatch sets BIOS_0_SCRATCH bit 7, and with it set the BIOS skips the VGA setup that turns
VGA_MEM_PS_EN and VGA_ATI_LINEAR on (c000:6ca5) and leaves CRTC_EXT_DISP_EN set after a return to a VGA mode
(`vga_crtc_mirror_tests`).

### CRTC_EXT_CNTL (MMIO 54h)

RW, reset 0, model mask 7F0EBF7Fh. MMIO 55h is a byte alias of bits [15:8] (CRTC_EXT_CNTL_DPMS_BYTE, DDX
radeon_reg.h). M6 RRG p. 2-212.

| Bits | Field | Meaning | Model |
| --- | --- | --- | --- |
| 0 | VGA_XOVERSCAN | Extended VGA overscan | Stored |
| [2:1] | VGA_BLINK_RATE | VGA text blink rate | Stored |
| 3 | VGA_ATI_LINEAR | Linear VGA memory addressing (NetBSD sets it at mode set; the BIOSes with chain 4) | Packs chain 4 in VGA modes, for the window and the display (the RRG marks it HDP and DISPLAY); sets the window's page unit |
| 4 | VGA_128KAP_PAGING | 128 KB VGA aperture paging | Stored |
| 5 | VGA_TEXT_132 | 132-column text | Stored |
| 6 | VGA_XCRT_CNT_EN | Extended CRTC counters; DDX and Linux set it at mode set | Stored |
| 8 | CRTC_HSYNC_DIS | No horizontal sync (DPMS) | Display sleeps |
| 9 | CRTC_VSYNC_DIS | No vertical sync (DPMS) | Display sleeps |
| 10 | CRTC_DISPLAY_DIS | Force blank | Blanks |
| 11 | CRTC_SYNC_TRISTATE | Tristate both sync pins | Stored |
| 12 | CRTC_HSYNC_TRISTATE | Tristate HSYNC | Stored |
| 13 | CRTC_VSYNC_TRISTATE | Tristate VSYNC | Stored |
| 15 | CRT_ON | Primary output on. Linux sets it on single-CRTC parts at DPMS on | Stored |
| 17 | VGA_CUR_B_TEST | Test | Stored |
| 18 | VGA_PACK_DIS | VGA packing off | Stored |
| 19 | VGA_MEM_PS_EN | VGA page select enable: MEM_VGA_WP_SEL and _RP_SEL page the window | Pages the window ([Bus](ati-radeon-bus.md#vga-window-pages)) |
| [30:24] | VCRTC_IDX_MASTER | Bits 5:0 are the VGA CRTC index (3B4h/3D4h); bit 6 selects the master or shadow set | Bits 5:0 are the index both ways; bit 6 stored |

DPMS by the DDX 6.9.0: standby = DISPLAY_DIS + HSYNC_DIS, suspend = DISPLAY_DIS + VSYNC_DIS, off = all three plus
CRTC_GEN_CNTL.DISP_REQ_EN_B (legacy_crtc.c). Linux and the DDX 6.13 set the off state for all three, CRTC_EN clear,
and power the primary DAC down with DAC_PDWN and DAC_PDWN_R/G/B (radeon_legacy_crtc.c, radeon_legacy_encoders.c,
legacy_crtc_dpms). Each blanks the screen and stops the syncs it names; on undoes it (`dpms_modes_tests`).

The guide recommends DISP_PWR_MAN (D08h) over the two sync bits: DISP_PWR_MAN_DPMS [9:8] is 0 on, 1 standby (no
HSYNC), 2 suspend (no VSYNC), 3 off (M6 RRG pp. 2-147, 2-212). The model blocks the syncs for either. The register's
D3hot and D1/D2 reset bits are stored only.

### VGA mode versus extended mode

| Item | EXT_DISP_EN = 0 (VGA) | EXT_DISP_EN = 1 | Source |
| --- | --- | --- | --- |
| Timing and fetch | VGA CRTC, sequencer, GC, AC | CRTC_* registers below | M6 RRG p. 2-209 |
| Pixel depth | The VGA's own: GC mode, sequencer memory mode, AC mode | CRTC_GEN_CNTL.CRTC_PIX_WIDTH | M6 RRG p. 2-209 |
| PPLL set used | MISC [3:2] (GENMO_WT.VGA_CKSEL) | CLOCK_CNTL_INDEX.PPLL_DIV_SEL [9:8] | M6 RRG p. 2-42 |
| PPLL atomic update | PPLL_CNTL.PPLL_VGA_ATOMIC_UPDATE_EN | PPLL_CNTL.PPLL_ATOMIC_UPDATE_EN | M6 RRG p. 2-34 |
| DAC_CNTL.DAC_MASK [31:24] | Mirrors the VGA pel mask (3C6h) | No effect | M6 RRG p. 2-151, model |
| VGA DAC ports 3C7h-3C9h | Reach the palette | Reach it only with DAC_CNTL.DAC_VGA_ADR_EN | M6 RRG p. 2-151 |
| VGA start address CR0C/CR0D, panning | Active | Off: the frame starts at DISPLAY_BASE_ADDR + CRTC_OFFSET | M6 RRG p. 2-204, model |

The model clocks the VGA core from the PPLL when VCLK_ECP_CNTL.VCLK_SRC_SEL = 3 and keeps the core's own clock
otherwise. The 7000 BIOS's VGA modes write CRTC_GEN_CNTL 02000200h, EXT_DISP_EN clear (c000:6ccb, trace). The
model keeps an extended mode's depth to the extended display: handed to the VGA core, a 32 bpp VBE mode's depth drew
Quake's mode 13h as four squeezed copies (`vga_depth_tests`).

## CRTC1

### Registers

| MMIO | Register | Acc | Reset | Model mask | Page |
| --- | --- | --- | --- | --- | --- |
| 50h | CRTC_GEN_CNTL | RW | 04000000h | 07778F13h | M6 RRG p. 2-209 |
| 54h | CRTC_EXT_CNTL | RW | 0 | 7F0EBF7Fh | p. 2-212 |
| 5Ch | CRTC_STATUS | R, bit 1 W1C | 0 | | p. 2-223 |
| 200h | CRTC_H_TOTAL_DISP | RW | 0 | 01FF03FFh | p. 2-200 |
| 204h | CRTC_H_SYNC_STRT_WID | RW | 0 | 17BF1FFFh | p. 2-200 |
| 208h | CRTC_V_TOTAL_DISP | RW | 0 | 0FFF0FFFh | p. 2-201 |
| 20Ch | CRTC_V_SYNC_STRT_WID | RW | 0 | 009F0FFFh | p. 2-201 |
| 210h | CRTC_VLINE_CRNT_VLINE | RW, [27:16] R | 0 | 00000FFFh | p. 2-202 |
| 214h | CRTC_CRNT_FRAME | R | 0 | | p. 2-202 |
| 218h | CRTC_GUI_TRIG_VLINE | RW, bit 31 R | 0 | 4FFF8FFFh | p. 2-202 |
| 220h | CRTC_OFFSET_RIGHT | RW | 0 | 07FFFFF8h | p. 2-203 |
| 224h | CRTC_OFFSET | RW, bit 30 R | 0 | 07FFFFF8h | p. 2-204 |
| 228h | CRTC_OFFSET_CNTL | RW, bit 21 R | 10000000h | 301FC0FFh | p. 2-205 |
| 22Ch | CRTC_PITCH | RW | 0 | 07FF07FFh | p. 2-207 |
| 230h | OVR_CLR | RW | 0 | 00FFFFFFh | p. 2-259 |
| 234h | OVR_WID_LEFT_RIGHT | RW | 0 | 007F007Fh | p. 2-260 |
| 238h | OVR_WID_TOP_BOTTOM | RW | 0 | 03FF03FFh | p. 2-260 |
| 23Ch | DISPLAY_BASE_ADDR | RW | 0 | FFC00000h | p. 2-142 |
| 27Ch | CRTC_MORE_CNTL | RW | 0 | 0000003Fh | p. 2-208 |
| 2B0h | ICON_OFFSET | RW, [4:0] 0 | 0 | 9FFFFFE0h | p. 2-260 |
| 2F0h | GRPH_BUFFER_CNTL | RW | 20205C5Ch | F07F7C7Ch | p. 2-163 |
| D08h | DISP_PWR_MAN | RW | 03FF0011h | 07FF0311h | p. 2-147 |

GRPH_BUFFER_CNTL's reset is assembled from the guide's field defaults (START_REQ 5Ch, STOP_REQ 5Ch, CRITICAL_POINT
20h, BUFFER_SIZE 1); no video BIOS write to it is traced. "Storage" means the model declares no fields: the register keeps what is written,
reads 0 after reset, and BOX_VIDEO_TRACE marks the first access unclaimed.

### CRTC_GEN_CNTL (MMIO 50h)

| Bits | Field | Meaning | Source |
| --- | --- | --- | --- |
| 0 | CRTC_DBL_SCAN_EN | Each line shown twice: the pitch is added every second line, the cursor's too; the vertical programming unchanged | M6 RRG p. 2-209 |
| 1 | CRTC_INTERLACE_EN | Interlaced scan; the vertical registers hold whole-frame counts | p. 2-209; Linux radeon_legacy_mode_fixup, radeon_set_crtc_timing |
| 4 | CRTC_C_SYNC_EN | Composite sync | p. 2-209 |
| [11:8] | CRTC_PIX_WIDTH | Depth: 0 off, 1 4 bpp, 2 8 bpp, 3 aRGB1555, 4 RGB565, 5 RGB888, 6 aRGB8888, 7 aRGB4444, 8 aIndex88 | p. 2-209 |
| 15 | CRTC_ICON_EN | Hardware icon (not modelled: its image format and size are not in the guide) | p. 2-209 |
| 16 | CRTC_CUR_EN | Cursor on; held by CUR_LOCK like the cursor registers | p. 2-209, model |
| [18:17] | CRTC_VSTAT_MODE | Outside VGA only bit 18 counts: 0 the last line of the retrace, 1 the leading edge of VSYNC | p. 2-209 |
| [22:20] | CRTC_CUR_MODE | Cursor format, see [Hardware cursor](#hardware-cursor) | p. 2-209 |
| 24 | CRTC_EXT_DISP_EN | Extended display | p. 2-209 |
| 25 | CRTC_EN | CRTC runs; clear holds the counters in reset | p. 2-209 |
| 26 | CRTC_DISP_REQ_EN_B | 1 stops the graphics' and VGA text's memory requests (not the cursor's, overlay's or subpicture's); reset 1. The model blanks extended modes | p. 2-212 |

ICON_OFFSET's BLANK_SCREEN1 (27) blanks the screen but for the icon (p. 2-260); the model blanks an extended display
with it, the icon not drawn.

radeonfb names bit 14 BYPASS_LUT_EN; the M6 RRG lists no field there and the model does not keep it. Linux keeps
CRTC_GEN_CNTL & 00718000h (icon, cursor, VSTAT_MODE, CUR_MODE) when it reprograms the CRTC (Linux
radeon_legacy_crtc.c).

### Timing registers

| Register | Bits | Field | Value | Source |
| --- | --- | --- | --- | --- |
| CRTC_H_TOTAL_DISP | [9:0] | CRTC_H_TOTAL | Characters per line − 1 | M6 RRG p. 2-200 |
| | [24:16] | CRTC_H_DISP | Displayed characters − 1 | p. 2-200 |
| CRTC_H_SYNC_STRT_WID | [2:0] | CRTC_H_SYNC_STRT_PIX | Sync start pixel within the character | p. 2-200 |
| | [12:3] | CRTC_H_SYNC_STRT_CHAR | Sync start character | p. 2-200 |
| | [21:16] | CRTC_H_SYNC_WID | Sync width in characters | p. 2-200 |
| | 23 | CRTC_H_SYNC_POL | 1 = active low | p. 2-200 |
| | [26:24] | CRTC_H_SKEW_TUNE | Sync skew | p. 2-200 |
| | 28 | CRTC_H_SKEW_TUNE_MODE | Skew mode | p. 2-200 |
| CRTC_V_TOTAL_DISP | [11:0] | CRTC_V_TOTAL | Lines per frame − 1 | p. 2-201 |
| | [27:16] | CRTC_V_DISP | Displayed lines − 1 | p. 2-201 |
| CRTC_V_SYNC_STRT_WID | [11:0] | CRTC_V_SYNC_STRT | Sync start line | p. 2-201 |
| | [20:16] | CRTC_V_SYNC_WID | Sync width in lines | p. 2-201 |
| | 23 | CRTC_V_SYNC_POL | 1 = active low | p. 2-201 |

The CRTC has no blank start or end registers: blanking follows the display end, and the model takes the horizontal
blank to be the sync pulse. The model's geometry (vid_ati_crtc.c):

```text
htotal_chars = H_TOTAL + 1          hdisp_px  = (H_DISP + 1) * 8
vtotal_lines = V_TOTAL + 1          vdisp     = V_DISP + 1
vsync_start  = V_SYNC_STRT          (counted as the VGA core counts CR10)
pixel clock  = PPLL output (VCLK_SRC_SEL 3) or the bus clock (VCLK_SRC_SEL 0)
frame rate   = pixel clock / (htotal_chars * 8 * vtotal_lines)
```

Sync start: the M6 RRG's example gives the start exactly (656 / 8 = 82 for a 656-pixel start). The DDX and Linux
write `hsync_start − 8` as a 13-bit pixel value into [12:0] and `vsync_start − 1` into V_SYNC_STRT, and a width of
0 as 1 (DDX legacy_crtc.c, Linux radeon_legacy_crtc.c). The model follows the guide. The DDX and Linux field widths for
V_TOTAL, V_DISP and CRNT_VLINE are 11 bits; the guide's and the model's are 12.

Interlace: the vertical fields hold whole-frame counts, and the model halves them per field. Linux programs them so on
the R100 (radeon_legacy_mode_fixup sets the mode's timings without CRTC_INTERLACE_HALVE_V, radeon_set_crtc_timing writes
crtc_vtotal − 1), as the Rage 128's XP driver does for an interlaced 800x600 (vid_ati_crtc.c). Double scan shows each
line twice and leaves the vertical programming alone (M6 RRG p. 2-209; `crtc_gen_cntl_tests`).

### Overscan

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| OVR_CLR | [7:0] B, [15:8] G, [23:16] R | Border colour | M6 RRG p. 2-259 |
| OVR_WID_LEFT_RIGHT | [6:0] right, [22:16] left | Border widths in characters | p. 2-260 |
| OVR_WID_TOP_BOTTOM | [9:0] bottom, [25:16] top | Border heights in lines | p. 2-260 |

The border sits inside the blank round the active area. The model draws the left and top borders each at their own
width (clamped to 2048), black while DAC_PDWN is set. Linux and the DDX write all three 0; Catalyst 6.2 writes
OVR_WID_LEFT_RIGHT 10001h and OVR_WID_TOP_BOTTOM 80008h with a black border (trace).

### CRTC_MORE_CNTL (MMIO 27Ch)

Bits 0 and 1 select fixed or traditional horizontal and vertical retrace, 2 and 3 enable auto-centring, 4 and 5 force
the active size (M6 RRG p. 2-208). The DDX sets bit 4 on RS100/RS200 only.

CRTC_H_CUTOFF_ACTIVE_EN (4) and CRTC_V_CUTOFF_ACTIVE_EN (5) force the active width and height to the panel's,
FP_HORZ_STRETCH.FP_HORZ_PANEL_SIZE [24:16] characters and FP_VERT_STRETCH.FP_VERT_PANEL_SIZE [23:12] lines, each less
one, "by stretching or cutting off CRTC timings" (pp. 2-208, 2-296, 2-297). The model cuts an extended mode's active
area to a smaller panel; a larger panel needs the RMX's stretch, which is not modelled, so the size stays. Bits 0 to 3
are stored only.

## Scanout

### Address

```text
mc_start   = DISPLAY_BASE_ADDR [31:22] + CRTC_OFFSET taken [26:3]
vram_start = (mc_start − (MC_FB_LOCATION[15:0] << 16)) & (vram_size − 1)
```

DISPLAY_BASE_ADDR is 4 MB aligned and normally MC_FB_START (M6 RRG p. 2-142; Linux writes the VRAM base,
radeon_legacy_crtc.c). CRTC_OFFSET and CUR_OFFSET are relative to it. Linux keeps the frame below 1 << 27 because the
offset has 27 bits. A start outside the frame-buffer window shows nothing in the model.

CRTC_OFFSET alignment (M6 RRG p. 2-204): 8 bytes at 4, 8 and 24 bpp, 16 bytes at 16 bpp, 32 bytes at 32 bpp; bits
[2:0] are 0.

### Formats and pitch

| CRTC_PIX_WIDTH | Format | Bytes per pixel | Model |
| --- | --- | --- | --- |
| 1 | 4 bpp index, nibble order by DAC_CNTL.DAC_4BPP_PIX_ORDER | 1/2 | Shown |
| 2 | 8 bpp index | 1 | Shown |
| 3 | aRGB1555 | 2 | Shown |
| 4 | RGB565 | 2 | Shown |
| 5 | RGB888 | 3 | Shown |
| 6 | aRGB8888 | 4 | Shown |
| 7 | aRGB4444 | 2 | Shown (`alpha_depth_tests`) |
| 8 | aIndex88, low byte the index | 2 | Shown through the palette |

```text
pitch_bytes = CRTC_PITCH[10:0] * 8 * bpp / 8      (units of 8 pixels at every depth)
DDX/Linux:   CRTC_PITCH = (width * bpp + bpp * 8 − 1) / (bpp * 8), copied to [26:16]
```

Colour channels of 4, 5 and 6 bits widen to 8 by DAC_CNTL.DAC_EXPAND_MODE: 0 appends zeros, 1 repeats the top bits
(M6 RRG p. 2-151), then go through the palette; aRGB4444's 4-bit channels too (p. 2-209). 1- and 4-bit alpha always
widen by repeating (p. 2-209); the alpha is not shown, and the overlay's keyer compares it. CRTC_PITCH [26:16] is the
right-eye pitch; drivers copy the left one there.

### Macro tiling

CRTC_OFFSET_CNTL.CRTC_TILE_EN scans a macro-tiled frame: 2 KB tiles of 256 bytes by 8 lines, side by side along
8-line bands. The pitch must be a multiple of 256 bytes. Tiling does not work with double scan or interlace (M6 RRG
p. 2-205). The DDX computes a tiled start for pixel (x, y) as (legacy_crtc.c, RADEONInitCrtcBase):

```text
byteshift  = bpp >> 4                                  (0 at 8 bpp, 1 at 16, 2 at 32)
tile       = ((y >> 3) * width_px + x) >> (8 − byteshift)
CRTC_OFFSET = base + (tile << 11) + ((x << byteshift) % 256) + ((y % 8) << 8)
CRTC_OFFSET_CNTL.CRTC_TILE_LINE [3:0] = y % 16
```

The model decodes a start s the same way: the tile is s & ~7FFh, the column (s & FFh) × 8 / bpp, the row
(s >> 8) & 7. Example at 8 bpp with a 768-byte pitch (Catalyst 6.2's desktop): pixel (100, 10) is tile 3, so
CRTC_OFFSET = base + 1800h + 64h + 200h = base + 1A64h and TILE_LINE = 10. Where the pitch holds an even number of
tiles, the tiles of each pair swap on odd bands ([3D](ati-radeon-3d.md#colour-buffer-tiling)); the guide's
TILE_LINE "must contain ((start line) MOD 16) in order to do the checkerboarding correctly" (p. 2-205). The model
reads TILE_LINE's bit 3 as the start band's parity and scans paired tiles from the pair's first tile. Its other
bits repeat the start's row.

### CRTC_OFFSET_CNTL (MMIO 228h)

RW, reset 10000000h (GUI_TRIG_OFFSET_LEFT_EN). M6 RRG p. 2-205.

| Bits | Field | Meaning |
| --- | --- | --- |
| [3:0] | CRTC_TILE_LINE | Start line mod 16 of a tiled start |
| [7:4] | CRTC_TILE_LINE_RIGHT | Right eye |
| 14 | CRTC_TILE_EN_RIGHT | Right eye tiled |
| 15 | CRTC_TILE_EN | Frame macro tiled |
| 16 | CRTC_OFFSET_FLIP_CNTL | Take a new offset at any horizontal blank, not only at vertical sync (can tear) |
| 17 | CRTC_STEREO_OFFSET_EN | Frames alternate between the left eye and CRTC_OFFSET_RIGHT, CRTC_PITCH_RIGHT, TILE_EN_RIGHT |
| [19:18] | CRTC_STEREO_SYNC_EN | STEREOSYNC: 0 low, 1 high on left frames, 2 high, 3 high on right frames |
| 20 | CRTC_STEREO_SYNC_OUT_EN | Stereo sync output; the model's read-back ignores it |
| 21 | CRTC_STEREO_SYNC | Read-only STEREOSYNC |
| 28 | CRTC_GUI_TRIG_OFFSET_LEFT_EN | Left offset triggers GUI_TRIG_OFFSET; reset 1 |
| 29 | CRTC_GUI_TRIG_OFFSET_RIGHT_EN | Right offset likewise |
| 31 | CRTC_OFFSET_LOCK | Mirror of CRTC_OFFSET's lock (p. 2-206) |

A DDX comment (legacy_crtc.c: with FLIP_CNTL the CRTC picks up a new offset at the end of each scanline) agrees with
the guide; the model follows both. In stereo the model shows the left eye on even frames (CRTC_CRNT_FRAME) and the
right on odd ones; CRTC_OFFSET_RIGHT applies from the next frame start. Only bit 3 of each TILE_LINE field is read.

### Start address latch

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| CRTC_OFFSET | [26:3] | Frame start, bytes from DISPLAY_BASE_ADDR | M6 RRG p. 2-204 |
| | 30 CRTC_GUI_TRIG_OFFSET | Read-only: 1 from an offset write until the CRTC takes it | M6 RRG, model, Linux r100.c |
| | 31 CRTC_OFFSET_LOCK | While 1 the CRTC keeps its current offset, right offset and tile lines | M6 RRG p. 2-204 |
| CRTC_OFFSET_RIGHT | [26:3] | Right-eye start | p. 2-203 |

Rules (model, checked against Linux's and Catalyst's flips):

- The lock is one bit; it reads and writes as bit 31 of CRTC_OFFSET, CRTC_OFFSET_RIGHT and CRTC_OFFSET_CNTL alike: the
  guide calls the other two mirrors of CRTC_OFFSET's (pp. 2-203 to 2-206; `offset_lock_tests`).
- A written offset is taken in the next vertical retrace while the lock is clear: at the start of its last line, or at
  the leading edge of VSYNC with CRTC_GEN_CNTL.CRTC_VSTAT_MODE's upper bit (M6 RRG p. 2-210); with FLIP_CNTL set, at the
  end of the line instead (p. 2-205).
- CRTC_GUI_TRIG_OFFSET reads 1 until the offset is taken. A CP stream held by WAIT_UNTIL.WAIT_CRTC_PFLIP (bit 0)
  goes on at the take ([CP](ati-radeon-cp.md)).
- At the take the model lands the 2D/3D engines' pending writes to the bytes the display scans.

## Status, vblank and interrupts

### CRTC_STATUS (MMIO 5Ch)

| Bits | Field | Acc | Meaning | Source |
| --- | --- | --- | --- | --- |
| 0 | CRTC_VBLANK_CUR | R | 1 in vertical blank | M6 RRG p. 2-223 |
| 1 | CRTC_VBLANK_SAVE | R, W1C | Set at each vertical blank start, held until written 1 | p. 2-223, model |
| 2 | CRTC_VLINE_SYNC | R | Odd line | p. 2-223, model |
| 3 | CRTC_FRAME | R | Odd frame | p. 2-223, model |

### Raster position and line triggers

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| CRTC_VLINE_CRNT_VLINE | [11:0] CRTC_VLINE | Line that raises GEN_INT_STATUS.CRTC_VLINE_STAT | M6 RRG p. 2-202 |
| | [27:16] CRTC_CRNT_VLINE | Read-only: current line | p. 2-202 |
| CRTC_CRNT_FRAME | [20:0] | Read-only frame counter | p. 2-202 |
| CRTC_GUI_TRIG_VLINE | [11:0] START, [27:16] END | Line window | p. 2-202 |
| | 15 INV | Invert the window | p. 2-202 |
| | 30 STALL | Stall the GUI engine on the window | p. 2-202 |
| | 31 VLINE | Read-only: START ≤ line ≤ END, XOR INV | p. 2-202, model |

The DDX can measure the reference crystal by timing CRTC_CRNT_FRAME against the programmed mode
(radeon_driver.c), so the counter must count frames. A CP stream's WAIT_UNTIL VLINE conditions wait on bit 31's signal, looked at as the svga core starts each line
([CP](ati-radeon-cp.md)); STALL is stored only.

### Display interrupts

GEN_INT_CNTL (MMIO 40h) enables; GEN_INT_STATUS (MMIO 44h) latches events whether enabled or not and is W1C. The
interrupt line follows the enabled latched events. The whole register pair, with the engine and DMA bits, is in
[CP](ati-radeon-cp.md).

| Bit | GEN_INT_STATUS | Set when | Model | Source |
| --- | --- | --- | --- | --- |
| 0 | CRTC_VBLANK_STAT | Vertical blank starts | Yes | M6 RRG p. 2-86 |
| 1 | CRTC_VLINE_STAT | The raster reaches CRTC_VLINE | Yes | p. 2-86 |
| 2 | CRTC_VSYNC_STAT | VSYNC starts | Yes | p. 2-86 |
| 3 | SNAPSHOT_STAT | Snapshot point | Latch only | p. 2-86 |
| 4 | FP_DETECT_STAT | Panel hot-plug | Latch only | p. 2-86 |
| 5, 6, 7, 9 | CRTC2_VLINE, CRTC2_VSYNC, SNAPSHOT2, CRTC2_VBLANK | CRTC2 events | Latch only | p. 2-86 |
| 10 | FP2_DETECT_STAT | Second panel hot-plug | Latch only | p. 2-86 |
| 11 | VSYNC_DIFF_OVER_LIMIT_STAT | TV-out sync drift | Latch only | p. 2-86 |

Model event mask FA080EFFh. An RV100 left idle under the VESA driver reads GEN_INT_STATUS 00080C07h (radeontool
dump, Launchpad bug 272991). Linux flips the hot-plug polarity (FP_GEN_CNTL bit 9) after each FP_DETECT event
(Linux r100.c).

Model order per frame: at vertical blank start it sets VBLANK_SAVE, runs the overlay's vblank, then raises
CRTC_VBLANK; at vertical sync it counts the frame, raises CRTC_VSYNC, applies a PPLL update waiting for sync, takes
the offset under VSTAT_MODE 1x (or arms the take at the retrace's last line), lands pending engine writes, and arms
the CRTC_VLINE event; an offset taken at the last line lands them again.

CRTC_EN clear holds the extended CRTC in reset: the horizontal counter at 0 and the vertical at CRTC_V_DISP (M6 RRG
p. 2-212). With its counters stopped it latches none of bits 0 to 2, sets no VBLANK_SAVE and counts no frames;
CRTC_CRNT_VLINE, CRTC_GUI_TRIG_VLINE's window and CRTC_STATUS read the held CRTC_V_DISP: the display's end, so
VBLANK_CUR reads 1. Linux's
X server (xf86-video-ati, UMS) enables the vertical blank interrupt (GEN_INT_CNTL 02000001h), then selects the
extended CRTC with it off (CRTC_GEN_CNTL 05000000h, CRTC_EXT_CNTL 700h) while the timing registers still hold their
reset zeros: the console is VGA text, and the video BIOS that X's int10 module runs sets only the VGA CRTC. Before
be5df56a72 the model ran its raster on those zeros: a 1x1 frame, the interrupt every 2 µs, and X stuck in the DRM's
handler (trace).

### Display FIFO: GRPH_BUFFER_CNTL (MMIO 2F0h)

| Bits | Field | Reset | Meaning | Source |
| --- | --- | --- | --- | --- |
| [6:0] | GRPH_START_REQ | 5Ch | Refill start level, bits [1:0] 0 | M6 RRG p. 2-163 |
| [14:8] | GRPH_STOP_REQ | 5Ch | Refill stop level, bits [1:0] 0 | p. 2-163 |
| [22:16] | GRPH_CRITICAL_POINT | 20h | Level that raises the fetch priority | p. 2-163 |
| 28 | GRPH_CRITICAL_CNTL | 0 | Critical mode | p. 2-163 |
| 29 | GRPH_BUFFER_SIZE | 1 | Buffer of 64 or 96 entries | p. 2-163 |
| 30 | GRPH_CRITICAL_AT_SOF | 0 | Critical at frame start | p. 2-163 |
| 31 | GRPH_STOP_CNTL | 0 | Stop control | p. 2-163 |

DDX and Linux: STOP_REQ = START_REQ = min(hdisplay × bytes_per_pixel / 16, limit), limit 5Ch on RV100-class parts
and 7Ch otherwise; BUFFER_SIZE 1; CRITICAL_POINT from the memory latencies, or 0 when within 4 of the limit (Linux
r100.c r100_bandwidth_update). No driver reads back a derived value; the model keeps the fields without acting on them.

## DAC and palette

### DAC_CNTL (MMIO 58h)

RW. The guide's field defaults give FF00000Ah (RANGE 2, CMP_EN, DAC_MASK FFh); the model stores 0000000Ah and reads
DAC_MASK from the VGA pel mask. Model mask FF7EE70Fh; the guide names [23] and no [10]. DAC_RANGE_CNTL and
DAC_BLANKING are analogue levels: the model keeps them and the colours do not change (`dac_cntl_tests`). M6 RRG
p. 2-151.

| Bits | Field | Reset | Meaning |
| --- | --- | --- | --- |
| [1:0] | DAC_RANGE_CNTL | 2 | Output range: 2 PS/2 levels, 3 YPbPr |
| 2 | DAC_BLANKING | 0 | Blanking pedestal |
| 3 | DAC_CMP_EN | 1 | Comparators on (monitor sense) |
| [6:4] | DAC_CMP_OUT_R, _G, _B | 0 | Read-only: 1 = the channel sees a 37.5 Ω load |
| 7 | DAC_CMP_OUTPUT | 0 | Read-only AND of the three |
| 8 | DAC_8BIT_EN | 0 | 8-bit palette channels at PALETTE_DATA and 3C9h; 0 = 6-bit, shifted by 2 |
| 9 | DAC_4BPP_PIX_ORDER | 0 | Nibble order at 4 bpp |
| 13 | DAC_VGA_ADR_EN | 0 | Palette reachable at the VGA DAC ports in extended mode |
| 14 | DAC_EXPAND_MODE | 0 | Widening of 4-, 5- and 6-bit channels: 0 zeros, 1 repeat top bits |
| 15 | DAC_PDWN | 0 | DAC powered down |
| 16 | DAC_CRT_SENSE | 0 | Read-only monitor sense: 1 connected; the model reads 1 while CRT_DETECTION_ON is set |
| 17 | DAC_CRT_DETECTION_ON | 0 | Monitor detection on |
| 18 | DAC_CRC_CONT_EN | 0 | CRC every frame instead of once |
| 19 | DAC_CRC_EN | 0 | CRC of the DAC input from the next VSYNC; clear resets it |
| 20 | DAC_CRC_FIELD | 0 | Field polarity for interlaced one-shot CRC |
| [22:21] | DAC_LUT_COUNTER_LIMIT | 0 | Palette access hiding timeout |
| 23 | DAC_LUT_READ_SEL | 0 | Host palette reads from the secondary palette |
| [31:24] | DAC_MASK | FFh | VGA pel mask mirror; no effect in extended mode |

The Linux and DDX mode sets write DAC_CNTL with DAC_MASK FFh, DAC_VGA_ADR_EN and DAC_8BIT_EN, keeping RANGE and
BLANKING (Linux radeon_legacy_encoders.c, DDX legacy_output.c). The model blanks the display, border included, while
DAC_PDWN is set or the chip is outside D0, where the DAC powers down by itself (M6 RRG p. 2-20), in VGA and extended
modes alike.

### DAC CRC

DAC_CRC_EN starts a CRC of the DAC's input (graphics, cursor, overlay, border) at the first pixel of the line where
VSYNC goes active and runs it a frame; DAC_CRC_CONT_EN repeats it each frame. One-shot results hold until DAC_CRC_EN is
cleared (pp. 2-151, 2-152). DAC_CRC_SIG1 (D18h) holds blue [9:0] and green [25:16], DAC_CRC_SIG2 (D1Ch) red [9:0] and
the controls [21:16] (p. 2-155). Each pixel clock, from all ones:

```text
CRC(n-1:1) = CRC(n-2:0) ^ d(n-1:1)
CRC(0)     = CRC(n-1) ^ CRC(2) ^ d(0)      data, n = 10
CRC(0)     = CRC(5) ^ CRC(0) ^ d(0)        controls, n = 6
controls   = not blank, display enable, HSYNC, VSYNC, AUXWIN, STEREOSYNC (bits 0 to 5)
```

The model walks an extended mode's vtotal lines of htotal pixels from the VSYNC line at each VSYNC: the frame the core
drew in the active area, the border colour in the border, 0 in the blank; each 8-bit channel is the 10-bit input's top
bits. The signatures read 0 while DAC_CRC_EN is clear. Linux names a DAC_CRC_SIG at 2CCh with no layout; it stays
storage.

### DAC_EXT_CNTL (MMIO 280h)

RW, reset 0, model mask 0003FFF3h. M6 RRG p. 2-155.

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | DAC2_FORCE_BLANK_OFF_EN | TV DAC: no blanking while forcing |
| 1 | DAC2_FORCE_DATA_EN | TV DAC: force data |
| 4 | DAC_FORCE_BLANK_OFF_EN | Primary DAC: no blanking while forcing |
| 5 | DAC_FORCE_DATA_EN | Primary DAC: force data |
| [7:6] | DAC_FORCE_DATA_SEL | Channels forced: 0 R, 1 G, 2 B, 3 all |
| [17:8] | DAC_FORCE_DATA | 10-bit level forced |

With DAC_FORCE_DATA_EN the DAC's input is the forced level on the selected channels and black on the others (p. 2-155),
so the screen shows it. The model puts the DAC's output in the core's palette lookup: each entry as the palette holds
it, then forced and with powered-down guns dark (DAC_MACRO_CNTL). The VGA renderers, the frame, the VGA border and
OVR_CLR take it; the palette keeps its entries. The hardware cursor and the overlay do not go through it (model).

### DAC_CNTL2 (MMIO 7Ch)

RW, reset 80h, model mask 007E40A3h. M6 RRG p. 2-157. On the R100 only the palette select is meaningful (no CRTC2).

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | DAC_CLK_SEL | Primary DAC source: 0 CRTC1, 1 CRTC2 |
| 1 | DAC2_CLK_SEL | TV DAC source: 0 TV out, 1 CRT2 |
| 5 | PALETTE_ACCESS_CNTL | PALETTE_INDEX/DATA reach 0 the primary, 1 the secondary palette |
| 7 | DAC2_CMP_EN | TV DAC comparators; reset 1 |
| [11:8] | DAC2_CMP_OUT | Read-only TV DAC comparator results (bit 11 the AND) |
| 14 | DAC2_EXPAND_MODE | As DAC_EXPAND_MODE, for CRTC2 |
| 16 | DAC2_CRT2_SENSE | Read-only |
| 17 | CRT2_DETECTION_ON | Detection on |
| [20:18] | DAC_CRC2 controls | As DAC_CNTL [20:18] |
| [22:21] | DAC2_LUT_COUNTER_LIMIT | As DAC_CNTL [22:21] |

DAC_MACRO_CNTL (MMIO D04h): DAC_WHITE_CNTL [3:0] and DAC_BG_ADJ [11:8], reset 8 each, and DAC_PDWN_R, _G and _B
(16 to 18), model mask 00070F0Fh (M6 RRG p. 2-159). DAC_PDWN asks for the three power-downs too (p. 2-151); Linux sets
them for DPMS off and clears them to turn the CRT on (radeon_legacy_encoders.c). A powered-down gun shows black on its
channel (the DAC's output, above). The BIOS writes 6 at POST (trace).

### Load detection

Linux, the DDX and radeonfb sense a monitor on the primary DAC this way (Linux radeon_legacy_encoders.c):

1. Save VCLK_ECP_CNTL, CRTC_EXT_CNTL, DAC_EXT_CNTL, DAC_CNTL, DAC_MACRO_CNTL.
2. Clear VCLK_ECP_CNTL.PIXCLK_ALWAYS_ONb and PIXCLK_DAC_ALWAYS_ONb; set CRTC_EXT_CNTL.CRT_ON.
3. DAC_EXT_CNTL = FORCE_BLANK_OFF_EN | FORCE_DATA_EN | FORCE_DATA_SEL 3 | level << 8; level 180h (R100) or 1ACh
   (RV100). The guide recommends 1ACh (M6 RRG p. 2-151).
4. DAC_CNTL = RANGE 2 | CMP_EN, PDWN clear; DAC_MACRO_CNTL with the R, G, B power-downs clear.
5. Wait (2 ms in Linux; the guide asks for 1 µs), read DAC_CNTL bit 7: 1 = monitor present. Restore.

The model reads each forced channel's comparator as 1 while DAC_EXT_CNTL forces data and DAC_CMP_EN is set (the
monitor is always on the primary DAC): DAC_FORCE_DATA_SEL 0, 1 and 2 force red, green and blue, read in
DAC_CMP_OUT_R, _G and _B (bits 4, 5, 6), and bit 7 when all three are forced (M6 RRG pp. 2-151, 2-155). Forced data is not shown on screen.

### Palette

| MMIO | Register | Bits | Meaning | Source |
| --- | --- | --- | --- | --- |
| B0h | PALETTE_INDEX | [7:0] W_INDEX | Write: sets the index for writes. Read: the index | M6 RRG p. 2-303 |
| | | [23:16] R_INDEX | Write: sets the index for reads. Read: the index | p. 2-303 |
| B4h | PALETTE_DATA | [7:0] B, [15:8] G, [23:16] R | Entry, 8 bits a channel; 6 bits with DAC_8BIT_EN clear | p. 2-303 |
| B8h | PALETTE_30_DATA | [9:0] B, [19:10] G, [29:20] R | Entry, 10 bits a channel | p. 2-303 |

There is one internal index: a byte write of either field sets it, a write of both sets the write index's, both fields
read it, and each PALETTE_DATA or PALETTE_30_DATA access moves it on by one (M6 RRG p. 2-303). The guide recommends
byte writes; the open drivers write the index and then 256 data words in a row, or set R_INDEX then read (Linux
radeon_display.c, DDX radeon_driver.c).

With DAC_8BIT_EN clear a 6-bit PALETTE_DATA or DAC_DATA (3C9h) channel goes into the RAM shifted left by 2 and reads
back shifted right by 2 (M6 RRG p. 2-152). The VGA ports 3C7h to 3C9h reach the same RAM: the model gives the svga
core an 8-bit RAMDAC and its shift flag while DAC_8BIT_EN is clear.

At PALETTE_DATA the two boards' BIOSes differ, with DAC_8BIT_EN clear in both:

| Board | VGA mode (EXT_DISP_EN 0) | Extended mode | BIOS code (RE) |
| --- | --- | --- | --- |
| Radeon 7000 (RV100) | Writes 6-bit values | Shifts them left by 2 itself, writes 8-bit values | 113-85534-101 c000:7043 (mode set's palette), c000:52d5 (VBE 4F09h) |
| Radeon 7200 (R100) | Writes 6-bit values | Writes 6-bit values | 113-70702-100 c000:6402, c000:4723 |

So the model takes PALETTE_DATA 8 bits wide on the RV100 while the extended display is on, a chip property
(`pal6_vga`), and reads it back at the width it takes writes: the 7000's DAC state save and restore read and write
the values unchanged (c000:70a1, c000:70cc). 3C9h keeps the 6-bit shift on both: VGA programs that set the
palette there after a VBE set show the right colours on both boards (`palette_6bit_tests`).

### Palette at each depth

The display always goes through the palette (model, vid_ati_palette.c):

| Depth | Lookup |
| --- | --- |
| 4 and 8 bpp | The pixel is the index; red, green and blue come from the entry |
| 15, 16 bpp | Each channel widens to 8 bits by DAC_EXPAND_MODE, then indexes its own channel of the palette (a gamma ramp) |
| 24, 32 bpp | Each 8-bit channel indexes its own channel of the palette |

Drivers load an identity ramp at direct-colour depths; a game's gamma setting loads another (Quake III's r_gamma).
Linux loads all 256 entries at every depth (radeon_display.c legacy_crtc_load_lut, from radeon_crtc_dpms and the
gamma set), so the direct depths go through them (`direct_palette_tests`). The model keeps 8 bits a channel for display and keeps
PALETTE_30_DATA's two low bits for read-back until a VGA write changes the entry's high bits.

The secondary palette (DAC_CNTL2.PALETTE_ACCESS_CNTL, DAC_LUT_READ_SEL) belongs to CRTC2 and is not modelled.

## Hardware cursor

| MMIO | Register | Bits | Reset | Model mask | Meaning | Source |
| --- | --- | --- | --- | --- | --- | --- |
| 260h | CUR_OFFSET | [26:0] | 0 | 07FFFFFFh | Image offset from DISPLAY_BASE_ADDR; 16-byte aligned (mono) or 256-byte (colour) | M6 RRG p. 2-253 |
| | | 31 CUR_LOCK | 0 | | Hold all cursor registers | p. 2-253 |
| 264h | CUR_HORZ_VERT_POSN | [11:0] VERT, [29:16] HORZ | 0 | 3FFF0FFFh | Screen position of the image's first shown pixel; bit 31 reads CUR_LOCK | p. 2-253 |
| 268h | CUR_HORZ_VERT_OFF | [5:0] VERT, [21:16] HORZ | 0 | 003F003Fh | Rows dropped from the height (64 − VERT_OFF shown); columns skipped at the left | p. 2-254 |
| 26Ch | CUR_CLR0 | [23:0] | 0 | 00FFFFFFh | Mono colour 0, 00RRGGBBh | p. 2-255 |
| 270h | CUR_CLR1 | [23:0] | 0 | 00FFFFFFh | Mono colour 1 | p. 2-255 |

Formats by CRTC_GEN_CNTL.CRTC_CUR_MODE (64 × 64 pixels):

| CUR_MODE | Format | Row | Model | Source |
| --- | --- | --- | --- | --- |
| 0 | Mono: 64 AND bits then 64 XOR bits a row, leftmost pixel in the top bit. AND 0 XOR 0 → CUR_CLR0, 0/1 → CUR_CLR1, 1/0 → transparent, 1/1 → inverted | 16 bytes | Drawn | M6 RRG p. 2-209, NetBSD radeonfb.c |
| 1 | Colour AND/XOR: ARGB8888 with the AND bit in bit 31: 0 shows the colour (23:0), 1 XORs it onto the screen | 256 bytes | Drawn | M6 RRG p. 2-211 |
| 2 | Premultiplied ARGB8888: c + d·(255 − a) / 255. Linux's ARGB cursor; DCE4 shows the same image as CURSOR_24_8_PRE_MULT | 256 bytes | Drawn | M6 RRG p. 2-211, Linux radeon_cursor.c |
| 3 | Unmultiplied ARGB8888: (c·a + d·(255 − a)) / 255 | 256 bytes | Drawn | M6 RRG p. 2-209 |

Rules:

- CUR_LOCK is one flag, read as bit 31 of all three registers. While it is set, writes change only the programmed
  copies of CUR_OFFSET, CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF and CRTC_CUR_EN; clearing it puts all four in force
  (M6 RRG, model).
- To show a cursor partly off the top or left edge, drivers set the OFF fields and move CUR_OFFSET down by
  rows × row bytes themselves (M6 RRG p. 2-254, Linux radeon_cursor.c).
- Double scan adds the cursor's row pitch every second line, so each row shows twice and VERT_POSN counts physical
  lines; drivers double it. Interlace shows every other row; the DDX halves VERT_POSN (M6 RRG, DDX radeon_cursor.c,
  model).
- The model redraws a line under the cursor every frame and once after the cursor leaves it, so a translucent pixel
  blends over the frame once.

## Pixel clock PLL

PLL registers are indexed through CLOCK_CNTL_INDEX (MMIO 08h) and CLOCK_CNTL_DATA (MMIO 0Ch); the access protocol
and the RV100's PLL access erratum are in [Bus and memory](ati-radeon-bus.md). CLOCK_CNTL_INDEX also holds the PPLL
set for extended modes.

| Register | Bits | Field | Reset | Meaning | Source |
| --- | --- | --- | --- | --- | --- |
| CLOCK_CNTL_INDEX (MMIO 08h) | [5:0] | PLL_ADDR | 0 | PLL register index | M6 RRG p. 2-42 |
| | 7 | PLL_WR_EN | 0 | Allow writes to CLOCK_CNTL_DATA | p. 2-42 |
| | [9:8] | PPLL_DIV_SEL | 0 | PPLL_DIV_n used in extended mode | p. 2-42 |
| PPLL_CNTL (PLL 02h) | 0 | PPLL_RESET | 1 | PLL held in reset | p. 2-34, Linux radeon_reg.h |
| | 1 | PPLL_SLEEP | 1 | PLL powered down | p. 2-34, Linux |
| | 2 | PPLL_TST_EN | 0 | Test mode | p. 2-34 |
| | 4, 5 | PPLL_REFCLK_SEL, FBCLK_SEL | 0 | Flop the reference and feedback clocks | p. 2-34 |
| | 6, 7 | PPLL_TCPOFF, TVCOMAX | 0 | Test | p. 2-34 |
| | [10:8] | PPLL_PCP | 4 | Charge pump gain | p. 2-34 |
| | [13:11] | PPLL_PVG | 4 | VCO gain | p. 2-34 |
| | [15:14] | PPLL_PDC | 1 | Duty cycle | p. 2-34 |
| | 16 | PPLL_ATOMIC_UPDATE_EN | 0 | Double-buffer the dividers in extended mode | p. 2-34 |
| | 17 | PPLL_VGA_ATOMIC_UPDATE_EN | 0 | The same in VGA mode | p. 2-34 |
| | 18 | PPLL_ATOMIC_UPDATE_SYNC | 0 | 0 update at once, 1 at the next VSYNC | p. 2-34 |
| PPLL_REF_DIV (PLL 03h) | [9:0] | PPLL_REF_DIV | 3Fh | Reference divider; 0 and 1 not allowed | p. 2-35 |
| | 15 | PPLL_ATOMIC_UPDATE_W / _R | 0 | Write 1: move pending dividers to active. Read: 1 while pending | p. 2-35 |
| | [17:16] | PPLL_REF_DIV_SRC | 0 | Reference: 0 XTALIN, 1 PLLSCLK/2, 2 PLLSCLK/4, 3 second reference | p. 2-35 |
| PPLL_DIV_0..3 (PLL 04h-07h) | [10:0] | PPLL_FBn_DIV | 1BBh, 1F2h, 1BBh, 1BBh | Feedback divider, ≥ 4 | pp. 2-42 to 2-44 |
| | 15 | ATOMIC_UPDATE_W / _R | 0 | Mirror of PPLL_REF_DIV bit 15 | p. 2-42 |
| | [18:16] | PPLL_POSTn_DIV | 0 | Post-divider code | p. 2-42 |
| VCLK_ECP_CNTL (PLL 08h) | [1:0] | VCLK_SRC_SEL | 0 | Pixel clock source: 0 CPUCLK (bus clock), 1 PSCANCLK, 2 BYTE_CLK, 3 PPLL | p. 2-62 |
| | 4 | VCLK_INVERT | 0 | Invert the PPLL clock (divide-by-1 only) | p. 2-62 |
| | 6 | PIXCLK_ALWAYS_ONb | 0 | 1: pixel clock off while CRTC_PIX_WIDTH is 0 | p. 2-62 |
| | 7 | PIXCLK_DAC_ALWAYS_ONb | 0 | 1: DAC clock off in blank | p. 2-62 |
| | [9:8] | ECP_DIV | 0 | Overlay clock: 0 pixel clock, 1 pixel clock / 2 | p. 2-62 |
| | 18, 19 | ECP_FORCE_ON, SUBCLK_FORCE_ON | 0 | Keep the overlay or subpicture clock running | p. 2-62 |
| HTOTAL_CNTL (PLL 09h) | [3:0] | HTOT_PIX_SLIP | 0 | Extra pixels added to each line, 0-15 | p. 2-45 |
| | [18:16] | HTOT_PPLL_SLIP | 0 | PLL phase slips per HSYNC | p. 2-45 |
| | 24, 28 | HTOT_CNTL_EDGE, HTOT_CNTL_VGA_EN | 0 | Slip edge; slips in VGA mode too | p. 2-45 |
| PIXCLKS_CNTL (PLL 2Dh) | [1:0] | PIX2CLK_SRC_SEL | 0 | CRTC2 pixel clock source (RV100) | p. 2-63 |

The guide's descriptions of PPLL_CNTL bits 0 and 1 read as if swapped; this chapter uses the open drivers' names.
Model masks: PPLL_CNTL 0007FFF7h, PPLL_REF_DIV 000303FFh, PPLL_DIV_n 000707FFh, CLOCK_CNTL_INDEX 3BFh, HTOTAL_CNTL
11070F0Fh. PIXCLKS_CNTL is storage. DDX and Linux write HTOTAL_CNTL = htotal & 7, the pixels CRTC_H_TOTAL's characters
cannot hold (Linux radeon_legacy_crtc.c). HTOT_PIX_SLIP lengthens each line by that many pixel clocks in extended
modes, and in VGA modes with HTOT_CNTL_VGA_EN, where under SEQ_PCLKBY2 a step is half a character pixel (M6 RRG
p. 2-45). HTOT_PPLL_SLIP is stored only: the guide gives its size in VCO periods but not its direction.

### Frequency

```text
f_vco = f_ref * PPLL_FBn_DIV / PPLL_REF_DIV         f_ref = XTALIN = 27.00 MHz on both boards
f_pix = f_vco / post[PPLL_POSTn_DIV]
post  = { 1, 2, 4, 8, 3, 16, 6, 12 } for codes 0..7  (Linux, DDX legacy_crtc.c, model)
```

Limits: the guide asks for a VCO of 125 to 350 MHz, FB ≥ 4 and f_ref / REF_DIV between 400 kHz and 1 MHz (M6 RRG
pp. 2-35, 2-42). The DDX and Linux search REF_DIV 2 to 3FFh, FB 4 to 7FFh, VCO 125 to 350 MHz and an input of 0.4 to
5 MHz, skip post codes for 5, 7, 9, 10 and 11 in legacy mode, and pick PVG 7 for a VCO ≥ 300 MHz, 4 for ≥ 180 MHz,
else 1 (DDX legacy_crtc.c). Catalyst 6.2's mode set runs the input at 5.4 MHz (below). The 27 MHz reference comes
from the BIOS PLL table (header word 48h, table at header + 30h, +0Eh in the table) (model, Linux
radeon_combios.c).

Model: f_pix comes from VCLK_SRC_SEL 0 (bus clock) or 3 (PPLL, XTALIN reference only); PSCANCLK, BYTE_CLK and the
other reference sources give no clock. REF_DIV < 2 or FB < 4 stops the PPLL; the line timer then keeps the
reference rate. PPLL_RESET and PPLL_SLEEP are not modelled. A new PPLL_DIV_SEL alone switches an extended mode to that
set at once.

### Atomic update

With PPLL_ATOMIC_UPDATE_EN (extended mode) or PPLL_VGA_ATOMIC_UPDATE_EN (VGA mode) set, writes to PPLL_REF_DIV and
PPLL_DIV_n are held pending. Writing 1 to bit 15 of PPLL_REF_DIV or any PPLL_DIV_n asks for the update, and bit 15
reads 1 until it is done: at once, or at the next VSYNC with PPLL_ATOMIC_UPDATE_SYNC. With the update disabled,
writes reach the PLL at once (M6 RRG pp. 2-34, 2-35; model; ppll_tests).

### PPLL programming

DDX and Linux, CRTC1 (DDX legacy_crtc.c RADEONRestorePLLRegisters, Linux radeon_legacy_crtc.c radeon_set_pll):

1. VCLK_ECP_CNTL.VCLK_SRC_SEL = 0 (bus clock), so the CRTC keeps a clock.
2. PPLL_CNTL |= PPLL_RESET | ATOMIC_UPDATE_EN | VGA_ATOMIC_UPDATE_EN, PVG = gain.
3. CLOCK_CNTL_INDEX.PPLL_DIV_SEL = 3.
4. PPLL_REF_DIV [9:0] = ref; PPLL_DIV_3 [10:0] = fb, then [18:16] = post code.
5. Wait while PPLL_REF_DIV bit 15 reads 1, write bit 15 = 1, then wait (up to 10000 reads) for it to read 0.
6. HTOTAL_CNTL = htotal & 7; clear PPLL_CNTL RESET, SLEEP, ATOMIC_UPDATE_EN, VGA_ATOMIC_UPDATE_EN.
7. Wait 50 ms (radeonfb 5 ms) for lock, then VCLK_SRC_SEL = 3.

Catalyst 6.2 on the Radeon 7000 under Windows 98, 640x480 (trace, through the video BIOS):

| Step | Write | Meaning |
| --- | --- | --- |
| 1 | VCLK_ECP_CNTL = 80h | Bus clock, DAC clock off in blank |
| 2 | PPLL_CNTL = 1A701h | RESET, PCP 7, PVG 4, PDC 2, ATOMIC_UPDATE_EN |
| 3 | PPLL_REF_DIV = 5 | Pending |
| 4 | PPLL_DIV_3 = 38038h, then 78038h | FB 38h, post code 3 then 7, each with bit 15 (asks for the update) |
| 5 | PPLL_REF_DIV = 8005h | Asks for the update |
| 6 | Poll PPLL_REF_DIV until bit 15 reads 0 | |

27 MHz × 38h / 5 = 302.4 MHz VCO; / 12 (code 7) = 25.2 MHz. The PLL input, 27 / 5 = 5.4 MHz, is outside both the
guide's and the open drivers' ranges.

The Radeon 7000's video BIOS programs, in order: SCLK_CNTL, MCLK_CNTL, VCLK_ECP_CNTL, PIXCLKS_CNTL, PPLL_REF_DIV,
X_MPLL_REF_FB_DIV, MPLL_CNTL, XDLL_CNTL, PPLL_CNTL, the MDLL registers, PLL_PWRMGT_CNTL, PPLL_DIV_0 to _3 and
CLK_PIN_CNTL (trace). SCLK and MCLK are in [Bus and memory](ati-radeon-bus.md).

## DDC and I2C

### GPIO pads

| MMIO | Register | Pad use | Page |
| --- | --- | --- | --- |
| 60h | GPIO_VGA_DDC | VGA connector DDC ("DDC1") | M6 RRG p. 2-224 |
| 64h | GPIO_DVI_DDC | DVI connector DDC ("DDC2") | p. 2-224 |
| 68h | GPIO_MONID | Monitor ID; external TMDS transmitter on some boards ("DDC3") | p. 2-225 |
| 6Ch | GPIO_CRT2_DDC | CRT2 DDC (GPIO_MONIDB) | p. 2-226 |

Each register, RW, reset 0, model mask 00030003h:

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | A_0 | Data output value |
| 1 | A_1 | Clock output value |
| 8 | Y_0 | Read-only data pin level |
| 9 | Y_1 | Read-only clock pin level |
| 16 | EN_0 | Drive the data pin |
| 17 | EN_1 | Drive the clock pin |
| [22:20] | (GPIO_DVI_DDC only) | Software and hardware arbitration of the DVI I2C engine; not modelled |

Open-source headers add MASK_0 and MASK_1 at bits 24 and 25, which Linux sets around a transfer (Linux
radeon_reg.h, radeon_i2c.c); the guide does not list them and the model does not keep them.

Each pad pair is an open-drain I2C bus (model): a pin reads low while its output is enabled with A = 0 or a device
pulls it low, and high otherwise. Drivers clear A once and toggle EN: SCL low = EN_1 1, SCL released = EN_1 0; SDA
likewise with EN_0; reads come from Y_1 and Y_0 (Linux radeon_i2c.c, DDX radeon_output.c). The monitor's EDID (I2C
address 50h) answers on the pad its connector uses; on both modelled boards that is GPIO_VGA_DDC. The Radeon 7000's
BIOS connector table puts the VGA connector on the primary DAC with GPIO_VGA_DDC and a DVI-I connector on the TV DAC
with GPIO_DVI_DDC (model).

| Reader | Pad it bit-bangs | Source |
| --- | --- | --- |
| Radeon 7000 video BIOS | GPIO_DVI_DDC | trace |
| XP in-box ati2mtag | GPIO_VGA_DDC | trace |
| Linux, DDX | The connector's pad from the BIOS connector table | Linux radeon_combios.c |

The DDX runs a DDC wake-up sequence for old monitors before each EDID read (DDX radeon_output.c). Linux probes by
reading 8 bytes at offset 0 and accepting 6 or more header bytes (Linux radeon_i2c.c).

### Hardware I2C master

MMIO 90h to 98h is the multimedia I2C master, laid out as the M6 RRG's DVI copy at 2E0h (pp. 2-287, 2-288) and as
on the Rage 128.

| MMIO | Register | Bits | Field | Acc | Meaning |
| --- | --- | --- | --- | --- | --- |
| 90h | I2C_CNTL_0 | 0 | I2C_DONE | R, W1C | Transfer finished |
| | | 1 | I2C_NACK | R, W1C | A byte was not acknowledged |
| | | 2 | I2C_HALT | R, W1C | Time-out; transfer halted |
| | | 5 | I2C_SOFT_RST | W | Reset the master |
| | | 6 | I2C_DRIVE_EN | RW | Drive the lines actively instead of relying on pull-ups |
| | | 7 | I2C_DRIVE_SEL | RW | Drive length |
| | | 8 | I2C_START | RW | Send a start |
| | | 9 | I2C_STOP | RW | Send a stop |
| | | 10 | I2C_RECEIVE | RW | Receive the data bytes |
| | | 11 | I2C_ABORT | RW | Abort and release the bus |
| | | 12 | I2C_GO | RW | Start; reads 1 while busy |
| | | [31:16] | I2C_PRESCALE | RW | Bit clock divider |
| 94h | I2C_CNTL_1 | [3:0] | I2C_DATA_COUNT | RW | Data bytes |
| | | [10:8] | I2C_ADDR_COUNT | RW | Address bytes |
| | | 16 | I2C_SEL | RW | Bus select |
| | | 17 | I2C_EN | RW | Master on |
| | | [31:24] | I2C_TIME_LIMIT | RW | Time-out |
| 98h | I2C_DATA | [7:0] | | RW | Byte queue: address bytes then data; reads return received bytes |

Model: I2C_CNTL_0 keeps FFFF0FC0h, I2C_CNTL_1 FF03070Fh; a 16-byte queue (Linux: the hardware buffers up to 15).
A transfer runs at the GO write and GO reads 0 after it; GO with I2C_EN clear does nothing. No device sits on the
bus, so a transfer ends with NACK set and DONE clear. No interrupt is raised: GEN_INT_STATUS has a bit only for the
DVI copy (DVI_I2C_INT, bit 29), which the model leaves out because no traced ATI driver touches 2E0h to 2E8h on
these boards. ADDR_COUNT is at [10:8] on the R100 and RV100 and moved to [7:4] on the RV200 (M6 RRG p. 2-287; the
DDX writes 100h on R100/RV100).

Linux per byte (radeon_i2c.c): I2C_CNTL_0 = DONE | NACK | HALT | SOFT_RST; I2C_DATA = address << 1 (| 1 to read),
then the byte for a write; I2C_CNTL_1 = counts | I2C_EN | 48 << 24; I2C_CNTL_0 = prescale << 16 | DRIVE_EN | START |
STOP | GO (| RECEIVE); poll until GO clears, then require DONE or write ABORT. Prescale for R1xx:
`nm = sclk_10kHz * 10 / (60 * 4)`, the smallest `loop` with `nm / loop < loop`,
`prescale = (loop − 2) | (loop − 1) << 8`.

ATI 4.13.7189's miniVDD on the Radeon 7200 under Windows 98 (trace) stops the bus at start-up: byte writes of 03h then
02h to I2C_CNTL_1 + 2 (I2C_SEL and I2C_EN, then I2C_EN), A7h then A0h to I2C_CNTL_0 (clear status, soft reset), then
18h to I2C_CNTL_0 + 1 (ABORT | GO), and it polls that byte until GO falls, with no time-out.

## CRTC2, flat panel, TV-out and routing (not modelled)

The R100 has one CRTC, no TV encoder and no TV DAC; the RV100 adds CRTC2, the TV DAC and the TV encoder. The
modelled boards drive one CRT from CRTC1 and the primary DAC. All registers below are storage in the model. Catalyst
6.11's XP miniport reads the FP, LVDS, TMDS, CRTC2 and TV-out registers and gets 0 (trace). 6.13.3276's miniport
also writes them once it finds a panel, a TV or a second head by its device mask (decompiled); the modelled boards
report none.

| MMIO | Registers | What they are | Source |
| --- | --- | --- | --- |
| 300h-32Ch, 33Ch, 3F0h | CRTC2_* timing, offset, pitch, DISPLAY2_BASE_ADDR, GRPH2_BUFFER_CNTL | CRTC1's at + 100h | Linux radeon_legacy_crtc.c, M6 RRG pp. 2-214 to 2-222 |
| 3F8h | CRTC2_GEN_CNTL | Own layout: CRT2_ON 7, PIX_WIDTH [11:8], CUR_EN 16, CUR_MODE [22:20], DISP_DIS 23, CRTC2_EN 25, DISP_REQ_EN_B 26, HSYNC_DIS 28, VSYNC_DIS 29 | Linux r100d.h |
| 360h-370h | CUR2_* | Cursor 2, CUR_* + 100h | DDX radeon_reg.h |
| 250h, 254h, 278h, 2C4h, 2C8h | FP_CRTC_*, FP_HORZ_VERT_ACTIVE, FP_H/V_SYNC_STRT_WID | Ratiometric expander (RMX) timing copies | DDX radeon_reg.h, M6 RRG pp. 2-289 to 2-300 |
| 284h, 288h | FP_GEN_CNTL, FP2_GEN_CNTL | Panel outputs: FP_FPON 0, FP_TMDS_EN 2, FP_DETECT_SENSE 8 (hot-plug), FP_SEL_CRTC2 13; FP2_ON 2, FP2_SRC_SEL [14:13], FP2_DVO_EN 25 | Linux radeon_reg.h |
| 28Ch, 290h | FP_HORZ_STRETCH, FP_VERT_STRETCH | RMX ratios, 4096 = 1.0; the panel sizes CRTC_MORE_CNTL's cut-off reads (modelled) | Linux radeon_reg.h, M6 RRG pp. 2-296, 2-297 |
| 294h-2A8h | TMDS_CNTL, TMDS_CRC, TMDS_TRANSMITTER_CNTL, TMDS_PLL_CNTL | Internal TMDS. Drivers enabling it set TMDS_PLLEN (TRANSMITTER_CNTL bit 0) on RV parts and clear it on the R100 | M6 RRG pp. 2-281 to 2-283, Linux radeon_legacy_encoders.c |
| 2D0h, 2D4h, 2ECh | LVDS_GEN_CNTL, LVDS_PLL_CNTL, LVDS_SS_GEN_CNTL | LVDS (mobility M6) | M6 RRG pp. 2-284 to 2-286 |
| 2E0h-2E8h | DVI_I2C_CNTL_0/1, DVI_I2C_DATA | Second I2C master on GPIO_DVI_DDC | M6 RRG pp. 2-287, 2-288 |
| 800h-8ACh | TV_* | TV encoder; TV_DAC_CNTL 88Ch, TV_PRE_DAC_MUX_CNTL 888h | M6 RRG pp. 2-309 to 2-329, Linux radeon_legacy_tv.c |
| D00h | DISP_MISC_CNTL | Display soft resets, SYNC_STRENGTH [9:8] (reset 2), memory margins | M6 RRG p. 2-144 |
| D14h | DISP_HW_DEBUG | Bit 5 CRT2_DISP1_SEL: TV DAC fed from CRTC1 | Linux radeon_reg.h |
| D64h | DISP_OUTPUT_CNTL | DAC_SOURCE [1:0], RMX_SOURCE 8, RMX_DITH_EN 10 (reset 1), TV_EVEN_FLAG [28:27]; R200 semantics in the open drivers | M6 RRG p. 2-142 |

Routing on RV100-class parts: the primary DAC source is DAC_CNTL2.DAC_CLK_SEL; the TV DAC's is DAC_CNTL2.DAC2_CLK_SEL
with DISP_HW_DEBUG.CRT2_DISP1_SEL; panels by FP_GEN_CNTL [13], FP2_GEN_CNTL [14:13] and LVDS_GEN_CNTL [23]. On the
R100 the one CRTC feeds the primary DAC and TMDS (Linux radeon_legacy_encoders.c). Linux never writes TV_DAC_CNTL on
the R100. The Rage Theater (on the 7200's board table) sits on the VIP bus, not here; see
[Drivers](ati-radeon-drivers.md).

## OV0 video overlay

OV0 fetches a YUV or RGB surface from memory, scales it with four-tap horizontal and four- or two-tap vertical
filters, converts it to RGB through a programmable matrix and a gamma unit, and shows it in a screen window where the
colour keys allow. The scaler is the Rage 128 Pro's with wider fields, a base address, the linear transform and gamma
in place of the Pro's colour controls, and range keys; see [Rage 128](ati-rage128.md) for that chip (model,
vid_ati_ov0.c). The shared block is ported from skiretic's Rage 128 overlay.

### Registers

All RW unless marked. "Latched" lists the bits taken from the programmed set at an unlocked vertical blank while
OV0_SCALE_CNTL.DOUBLE_BUFFER_REGS is set; the other bits go into force when the lock clears (model, from the guide's
OV0_DOUBLE_BUFFER_REGS list). Pages are M6 RRG.

| MMIO | Register | Reset | Latched | Page |
| --- | --- | --- | --- | --- |
| 400h | OV0_Y_X_START | 0 | | 2-227 |
| 404h | OV0_Y_X_END | 0 | | 2-227 |
| 408h | OV0_PIPELINE_CNTL | 8 | | 2-227 |
| 410h | OV0_REG_LOAD_CNTL | 0 | | 2-228 |
| 420h | OV0_SCALE_CNTL | 807F0000h | 007F8000h | 2-229 |
| 424h | OV0_V_INC | 0 | 03FFFF00h | 2-232 |
| 428h | OV0_P1_V_ACCUM_INIT | 1 | 03FF8003h | 2-232 |
| 42Ch | OV0_P23_V_ACCUM_INIT | 1 | 01FF8003h | 2-232 |
| 430h | OV0_P1_BLANK_LINES_AT_TOP | FFFh | 0FFF0FFFh | 2-233 |
| 434h | OV0_P23_BLANK_LINES_AT_TOP | 7FFh | 07FF07FFh | 2-233 |
| 43Ch | OV0_BASE_ADDR | 0 | | 2-234 |
| 440h-454h | OV0_VID_BUF0..5_BASE_ADRS | 0 | | 2-234 to 2-236 |
| 460h, 464h | OV0_VID_BUF_PITCH0_VALUE, PITCH1_VALUE | 0 | | 2-236, 2-237 |
| 470h | OV0_AUTO_FLIP_CNTRL | 0 | SOFT_EOF_TOGGLE | 2-237 |
| 474h | OV0_DEINTERLACE_PATTERN | 0 | F00FFFFFh | 2-239 |
| 478h | OV0_SUBMIT_HISTORY (R) | 0 | | 2-240 |
| 480h | OV0_H_INC | 0 | 3FFF3FFFh | 2-240 |
| 484h | OV0_STEP_BY | 0 | 00000707h | 2-240 |
| 488h | OV0_P1_H_ACCUM_INIT | 20000000h | F00F8000h | 2-241 |
| 48Ch | OV0_P23_H_ACCUM_INIT | 20000000h | 700F8000h | 2-242 |
| 494h | OV0_P1_X_START_END | 0 | 000F0FFFh | 2-242 |
| 498h, 49Ch | OV0_P2_X_START_END, P3 | 0 | 000F07FFh | 2-242, 2-243 |
| 4A0h | OV0_FILTER_CNTL | 0 | | 2-243 |
| 4B0h-4C0h | OV0_FOUR_TAP_COEF_0..4 | 0 | | 2-244, 2-245 |
| 4DCh | OV0_FLAG_CNTRL | 8; 108h after POST | | 2-246 |
| 4E0h | OV0_SLICE_CNTL | 0 | | 2-246 |
| 4E4h, 4E8h | OV0_VID_KEY_CLR_LOW, HIGH | 0 | | 2-246, 2-247 |
| 4ECh, 4F0h | OV0_GRPH_KEY_CLR_LOW, HIGH | 0 | | 2-247 |
| 4F4h | OV0_KEY_CNTL | 0 | | 2-248 |
| 4F8h | OV0_TEST | 0 | | 2-248 |
| 540h-588h | SUBPIC_*, see [Subpicture](#subpicture) | 0 | | 2-265 to 2-273 |
| D20h-D34h | OV0_LIN_TRANS_A..F | see [Colour](#colour-transform) | | 2-249, 2-250 |
| D40h-D54h | OV0_GAMMA_0_F .. OV0_GAMMA_3C0_3FF | see [Gamma](#gamma) | | 2-250 to 2-252 |
| D60h | DISP_MERGE_CNTL | FFFF0000h | | 2-143 |
| 600h, 604h | OV1_Y_X_START, OV1_Y_X_END | 0 | | 2-252 |
| 608h | OV1_PIPELINE_CNTL | 8 | | 2-252 |

The DDX names 408h OV0_EXCLUSIVE_HORZ and 40Ch OV0_EXCLUSIVE_VERT and writes 408h 0; 4E0h is its OV0_COLOUR_CNTL.
Both video BIOSes write OV0_FLAG_CNTRL 108h (FORCE) at POST (traced).
Bits outside the guide's fields read 0 in OV0_Y_X_START and _END ([12:0], [28:16]), OV0_PIPELINE_CNTL ([3:0]) and
their OV1 copies, OV0_BASE_ADDR ([31:22]) and OV0_FOUR_TAP_COEF_0 to _4 ([3:0], [14:8], [22:16], [27:24]); the
other registers keep every bit written.
OV1_* place the overlay on CRTC2 (with OV0_SCALE_CNTL.CRTC_SEL); kept, not shown.

### OV0_SCALE_CNTL (MMIO 420h)

M6 RRG p. 2-229, plus DDX names marked.

| Bits | Field | Meaning | Model |
| --- | --- | --- | --- |
| 1 | NO_READ_BEHIND_SCAN | Fetch timing | Stored |
| 2 | HORZ_PICK_NEAREST | Horizontal phase fixed at 0 ("FIX H_ALPHA = 0"); no driver sets it | Yes: phase-0 taps at each output's position (`overlay_pick_nearest_tests`) |
| 3 | VERT_PICK_NEAREST | Vertical phase fixed at 0; no driver sets it | Yes, as bit 2 (`overlay_pick_nearest_tests`) |
| 4 | SIGNED_UV | Chroma is signed, "the signed UV source format needed by Apple"; no PC driver sets it | Yes: Cb and Cr two's complement, as Apple's 'yuv2' stores them, each byte's top bit flipped ahead of the filters (`overlay_signed_uv_tests`; encoding and place inferred) |
| [7:5] | GAMMA_SEL | Hard-coded curve: 0 1.0, 1 0.85, 2 1.1, 3 1.2, 4 1.45, 5 1.7, 6 2.2, 7 2.5 | Yes |
| [11:8] | SURFACE_FORMAT | See [Formats](#buffers-and-formats) | Yes |
| 12 | ADAPTIVE_DEINT | Adaptive deinterlace | Stored |
| 13 | TEMPORAL_DEINT (DDX, R200 on) | | Stored |
| 14 | CRTC_SEL | 1 = overlay on CRTC2 | Logged, not shown |
| 15 | SMART_SWITCH (DDX) | | Latched, stored |
| [22:16] | BURST_PER_PLANE | Fetch burst; reset 7Fh | Latched, stored |
| 24 | DOUBLE_BUFFER_REGS | Latch the double-buffered fields at vblank; clear, they go into force at unlock | Yes |
| 26 | BANDWIDTH | Read-only bandwidth status, 0 NORMAL (p. 2-231) | Reads 0 |
| 27 | DIS_LIMIT (DDX) | | Stored |
| 28 | LIN_TRANS_BYPASS | Bypass the colour conversion, for any source (p. 2-231); the DDX sets it for RGB sources only | Yes: each lane on its own channel, see [Colour](#colour-transform) (`overlay_bypass_tests`) |
| 29 | INT_EMU | Interrupt emulation | Stored |
| 30 | OVERLAY_EN | Overlay on | Yes |
| 31 | SOFT_RESET | Scaler held in reset; reset 1 | Yes |

The guide also lists an older GAMMA_SEL table (0 brightness, 1 2.2, 2 1.8, 3 1.4); the DDX and the 7189 driver use the
eight-entry one. The DDX's GAMMA_SEL mask is 60h, but it writes the 3-bit index << 5 on R100-class parts.

### Register latch and flips

| Bits | OV0_REG_LOAD_CNTL field | Acc | Meaning |
| --- | --- | --- | --- |
| 0 | OV0_LOCK | RW | Hold the active set; writes go to the programmed set only |
| 1 | OV0_VBLANK_DURING_LOCK | R | A vertical blank passed while locked |
| 2 | OV0_STALL_GUI_UNTIL_FLIP | RW | Stall the GUI engine until the flip is taken |
| 3 | OV0_LOCK_READBACK | R | The lock has taken effect |
| 4 | OV0_FLIP_READBACK | R | 0 after reset and from a toggle write until the flip is taken (R100 addition) |

Model rules (vid_ati_ov0.c, from the guide and the drivers' sequences):

- LOCK_READBACK follows LOCK at once. VBLANK_DURING_LOCK latches on the falling edge of vertical blank while locked.
- Clearing the lock puts the programmed set in force, except the latched bits, which wait for the next vertical blank.
- A change of OV0_AUTO_FLIP_CNTRL.SOFT_EOF_TOGGLE submits a flip: at the next unlocked vertical blank the scaler takes
  SOFT_BUF_NUM, SOFT_BUF_ODD and SOFT_REPEAT_FIELD for the next field and keeps the last three (NEXT, CURR, PREV,
  readable in OV0_SUBMIT_HISTORY [2:0], [10:8], [18:16], each odd flag four bits up).
- With STALL_GUI_UNTIL_FLIP, OV0_SURFACE_IS_FREE goes low at unlock and high at the vblank that takes it; the CP's
  WAIT_OV0_FLIP holds the stream while it is low ([CP](ati-radeon-cp.md)).
- The overlay shows while OVERLAY_EN is set, SOFT_RESET is clear and the window has lines.

### Buffers and formats

```text
buffer MC address = OV0_BASE_ADDR [31:22] + (OV0_VID_BUFn_BASE_ADRS & 07FFFFF0h)
pitch             = OV0_VID_BUF_PITCHn_VALUE [19:4] bytes; BUFn bit 0 selects PITCH1
```

OV0_BASE_ADDR is 4 MB aligned in MC space (MC_FB_START or MC_AGP_START, M6 RRG p. 2-234), so [21:0] read 0 and
move no buffer, as in DISPLAY_BASE_ADDR; the DDX aligns it down to the buffers to keep offsets under 128 MB. A buffer
address names the 16-byte word holding the first pixel. The R100 has no overlay tiling (M6 RRG pp. 2-234 to 2-237):
BUFn bit 1 and [31:28] are reserved for tiling info, PITCHn [27:26] SKIP_LINES applies to tiled sources only and
PITCHn [31:28] is unused, so the model ignores them all (overlay_untiled_tests).
OV0_AUTO_FLIP_CNTRL.SOFT_BUF_NUM picks the buffer: 0 to 5 for packed surfaces; planar surfaces use BUF0 or BUF3,
with the next two registers holding U and V (M6 RRG p. 2-234).

OV0_BASE_ADDR is added to every overlay request to the memory controller (M6 RRG p. 2-234), so a buffer can sit
wherever the MC reaches: the AGP aperture or the PCI GART as well as video memory (MC address space on the
[bus page](ati-radeon-bus.md)). The subpicture's buffers lie from the same base. ATI's drivers and the DDX keep
the overlay in video memory (the DDX allocates it in the VRAM domain). The model reads a buffer outside video
memory through the MC and the GART, as it reads textures there: it copies every buffer the scaler reads, as far
as the steps' limits reach, once a vertical blank, so a change to one in system memory shows from the next frame.
A held bus master reads 0; more than 64 MB of buffers is not shown and is logged under BOX_VIDEO_TRACE
(`overlay_gart_tests`, `overlay_gart_subpic_tests`).

| SURFACE_FORMAT | Format | Bytes in memory | Model |
| --- | --- | --- | --- |
| 3 | aRGB1555 | 2 per pixel | Widened by repeating top bits |
| 4 | RGB565 | 2 | Widened by repeating top bits |
| 6 | aRGB8888 | 4 | Yes |
| 9 | YUV9 planar (4:1:0) | Y plane, U and V quarter size each way | Yes |
| 10 | YUV12 planar (4:2:0) | Y plane, U and V half size each way | Yes |
| 11 | VYUY422 (YUY2) | Y0 U Y1 V | Yes |
| 12 | YVYU422 (UYVY) | U Y0 V Y1 | Yes |
| 13 | Two-plane YUV12 | Y plane, interleaved UV plane | Logged, not shown |

Formats 3, 4 and 6 are the guide's (M6 RRG p. 2-230); the DDX shows them with LIN_TRANS_BYPASS set (radeon_video.c
RADEONDisplayVideo). Without it an RGB source goes through the transform, red as Cr, green as Y and blue as Cb (see
[Colour](#colour-transform)). The guide does not say how RGB15/16 widen; the model repeats the top bits, as the Mach64's
SCALE_PIX_EXPAND does when set. overlay_rgb_format_tests checks the three layouts, not the widening.

### OV0_AUTO_FLIP_CNTRL and deinterlace

| Register | Bits | Field | Meaning |
| --- | --- | --- | --- |
| OV0_AUTO_FLIP_CNTRL | [2:0] | SOFT_BUF_NUM | Buffer of the submitted field |
| | 3 | SOFT_REPEAT_FIELD | The field repeats the previous one |
| | 4 | SOFT_BUF_ODD | Odd field |
| | 5 | IGNORE_REPEAT_FIELD | Ignore repeats |
| | 6 | SOFT_EOF_TOGGLE | Change to submit |
| | [9:8] | VID_PORT_SELECT | Field source: 0 capture port 0, 2 software |
| | 16 | P1_FIRST_LINE_EVEN | |
| | 18, 19 | SHIFT_EVEN_DOWN, SHIFT_ODD_DOWN | Move that field half a line down |
| | 23 | FIELD_POL_SOURCE | |
| OV0_DEINTERLACE_PATTERN | [19:0] | DEINT_PAT | Ten 2-bit directives, from bits [1:0] |
| | [27:24] | DEINT_PAT_PNTR | Read-only current directive |
| | [31:28] | DEINT_PAT_LEN_M1 | Pattern length − 1 |

A buffer number takes effect only with a SOFT_EOF_TOGGLE change. The pointer steps once per field and wraps after
LEN_M1. With VID_PORT_SELECT 2 every field counts as a repeat unless IGNORE_REPEAT_FIELD is set, and the field after a
repeat uses directive 0. Directives: 0 weave NEXT with CURR, 1 weave CURR with PREV, 2 bob NEXT, 3 bob CURR (M6 RRG
pp. 2-237 to 2-239; overlay_deinterlace_tests). The guide gives no weave line order and no LEN_M1 above 9; the model
shows 0 and 1 as frames and caps LEN_M1 at 9. The DDX's patterns are AAAAAh, EEEEEh |
9 << 28 and 11111h | 9 << 28; the 7189 driver writes 000AAAAAh (bob, length 1).

### Window

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| OV0_Y_X_START | [12:0] X, [28:16] Y | Window top-left | M6 RRG p. 2-227 |
| OV0_Y_X_END | [12:0] X, [28:16] Y | Window bottom-right, inclusive | p. 2-227, model |
| OV0_PIPELINE_CNTL | [3:0] DISP_PIPE_DELAY | Pipeline delay; reset 8 | p. 2-227 |

```text
window x on screen = OV0_X_START + DISP_PIPE_DELAY − 8      (model)
```

Both drivers agree with this: the 7189 driver leaves DISP_PIPE_DELAY at 8 and writes the destination
rectangle as is (less one at right and bottom); the DDX writes 408h = 0 and adds 8 to X on R100, RV100 and RV200
(x_off; 0 on R200 and later). The DDX writes its exclusive right and bottom edges into OV0_Y_X_END, so its window is
one pixel wider and taller than the drawable. The window is not double-buffered. Under double scan the DDX doubles Y.
The scaler shows blank lines above and below the active lines (see Vertical scaling); the vertical taps hold at the
first line of the window's source and the horizontal taps at the END pixel.

### Horizontal scaling

| Register | Bits | Field | Format |
| --- | --- | --- | --- |
| OV0_H_INC | [13:0] | P1_H_INC | Luma step, 2.12 source pixels per output |
| | [29:16] | P23_H_INC | Chroma step, 2.12 |
| OV0_STEP_BY | [2:0], 4 | P1_H_STEP_BY, P1_PREDWNSC | Luma decimation code, pre-downscale by 2 |
| | [10:8], 12 | P23_H_STEP_BY, P23_PREDWNSC | Chroma |
| OV0_P1_H_ACCUM_INIT | [19:15] | P1_H_ACCUM_INIT | Start fraction, 5 bits |
| | [31:28] | PRESHIFT_P1_TO | Start integer: pixels shifted in before the first output; reset 2 |
| OV0_P23_H_ACCUM_INIT | [19:15], [30:28] | | Chroma start, reset 2 |
| OV0_P1_X_START_END | [11:0] END, [19:16] START | | Last pixel; first pixel within the first 16-byte word |
| OV0_P2/P3_X_START_END | [10:0] END, [19:16] START | | Cb and Cr planes, programmed alike |

STEP_BY codes (M6 RRG p. 2-240): 0 steps by 1 with the four-tap vertical filter; 1 steps by 1; 2 by 2; 3 by 4;
4 by 8; 5 by 16. The four-tap mode is not allowed for RGB15/16. The model decimates by 2^(n − 1) for n ≥ 1 ahead of
the H_INC scaler. PREDWNSC pre-downscales that plane 2:1 ahead of the decimation (p. 2-240); the guide does not say
whether it drops or averages, and the model drops, doubling the tap spacing.

Overlay clock: the scaler makes one output per ECP clock and ECP_DIV (VCLK_ECP_CNTL [9:8]) repeats each output over
2^ECP_DIV screen pixels. The guide asks for ECP_DIV 1 above a 175 MHz pixel clock; the DDX uses 0 below 175 MHz,
else 1, and multiplies H_INC by 2^ECP_DIV (M6 RRG p. 2-63; DDX radeon_video.c RADEONDisplayVideo, `h_inc = 1 <<
(12 + ecp_div)`; overlay_ecp_div_tests).

Model arithmetic (vid_ati_ov0.c):

```text
step (.20)        = P1_H_INC << 8                       (1000h at 1:1 gives 1.0)
acc (.20)         = PRESHIFT << 20 | P1_H_ACCUM_INIT [19:15] << 15
x_src(output i)   = acc − 3.0 + i * step                (source pixels from the fetch group's first pixel)
fetch group       = 2 pixels for RGB15/16 or four-tap mode, else 4; chroma 2
```

Chroma steps the same way on the P23 fields: planar U and V, and packed YUV's pairs, counted from the luma origin's
pair and held at P2_X_END. The guide gives P23 for U and V in YUV (p. 2-240) but P23_H_ACCUM_INIT for planar modes
only (p. 2-242); the DDX and the 7189 driver (trace) program P23 for packed sources too, which the model follows.

The four-tap filter interpolates between its second and third taps, so an accumulator of 3.0 puts output 0 on the
group's first pixel at phase 0. The DDX loads 2.5 plus half a step, which centres each output on the source:

```text
DDX: h_inc     = (1 << (12 + ecp_div)) * src_w / drw_w, with STEP_BY raised while h_inc ≥ 2.0
     H_INC     = h_inc | (YUV ? h_inc_uv >> 1 : h_inc_uv) << 16
     tmp       = (left & 3FFFFh) + 28000h + (h_inc << 3)            (16.16)
     P1_H_ACCUM_INIT  = ((tmp << 4) & F8000h) | ((tmp << 12) & F0000000h)
     tmp       = ((left >> 1) & 1FFFFh) + 28000h + (h_inc_uv << 2)
     P23_H_ACCUM_INIT = ((tmp << 4) & F8000h) | ((tmp << 12) & 70000000h)
```

The R100 and RV100 scaler line buffer is 1536 pixels wide (1920 on R200); the DDX pre-downscales wider sources by 2
and limits downscaling to 16:1 (DDX radeon_video.c).

### Vertical scaling

| Register | Bits | Field | Format |
| --- | --- | --- | --- |
| OV0_V_INC | [25:8] | V_INC | 6.12 source lines per output line |
| OV0_P1_V_ACCUM_INIT | [1:0] | MAX_LN_IN_PER_LN_OUT | Lines loaded per output line; reset 1 |
| | [25:15] | P1_V_ACCUM_INIT | Start, 6.5 |
| OV0_P23_V_ACCUM_INIT | [1:0], [24:15] | | Chroma, 5.5 |
| OV0_P1_BLANK_LINES_AT_TOP | [11:0] | P1_BLNK_LN_AT_TOP_M1 | Blank lines − 1, signed; reset FFFh (none) |
| | [27:16] | P1_ACTIVE_LINES_M1 | Source height − 1 |
| OV0_P23_BLANK_LINES_AT_TOP | [10:0], [26:16] | | The same for a planar source's U and V |

```text
model:  V_INC read whole is .20;  line(o) = acc − 3.0 + o * V_INC   (four-tap, STEP_BY code 0)
                                  line(o) = acc − 2.0 + o * V_INC   (two-tap blend)
        chroma steps at V_INC / 2 (YUV12) or V_INC / 4 (YUV9)
DDX:    V_INC = (src_h << 20) / drw_h   (<< 21 interlaced, << 19 double scan)
        P1_V_ACCUM_INIT = (((top & FFFFh) + 18000h) << 4) & 3FF8000h | (weave or RGB ? 1 : 3)
```

The accumulator steps once per line the CRTC scans, as the DDX's V_INC shift implies (radeon_video.c
RADEONDisplayVideo: one more interlaced, one less double-scanned); under interlace each field starts it over (model;
overlay_vscan_tests).

For DVD letterboxing the scaler shows BLNK_LN_AT_TOP_M1 + 1 blank source lines, then ACTIVE_LINES_M1 + 1 lines of the
surface, then blank lines to the window's end, scaling them all (M6 RRG p. 2-233); a value below −1 starts the surface
that many lines in. P23 is for a planar source's U and V: a packed source's chroma lies in its P1 lines, and the DDX
writes P23 7FFh (one active line) for YUY2, 7189 007707FFh, both showing colour on every line. The guide says only
"black": the model's blank is the source's black in the lanes, YCbCr black (Y 10h, Cb Cr 80h), which the drivers'
transforms make black, or RGB 0, black bypassed, each through the transform and gamma as a texel (inferred). The
vertical filter weighs a blank line as any other, so the line under the surface's last one blends into black when its
taps reach past it (a planar source's last luma line at 1:1); above the first line the taps hold at it
(`overlay_blank_lines_tests`, `overlay_gart_tests`).

### Filters

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| OV0_FILTER_CNTL | 0, 1, 2, 3 | Use the hard-coded taps for horizontal Y, horizontal UV, vertical Y, vertical UV | M6 RRG p. 2-243 |
| OV0_FOUR_TAP_COEF_n | [3:0] tap0 (signed), [14:8] tap1, [22:16] tap2, [27:24] tap3 (signed) | One phase in 1/32 units | p. 2-244 |

COEF_0 is phase 0/8 and COEF_4 phase 4/8. The guide gives COEF_1, COEF_2 and COEF_3 for phases 1/8, 2/8 and 3/8,
and with the taps swapped for 5/8, 6/8 and 7/8 (M6 RRG pp. 2-244, 2-245). Mirroring a phase would pair 1/8 with 7/8
and 3/8 with 5/8; the model does that (phases 5 to 7 are phases 3 to 1 reversed).

The DDX picks a set by the downscale ratio from its TapCoeffs table, index
(clamp(4096 / h_inc, 0.25, 1) − 0.25) × 100, and packs each phase as
`c0 & F | (c1 & 7F) << 8 | (c2 & 7F) << 16 | (c3 & F) << 24`; its 1:1 set gives 00002000h, 00051D0Eh, 0F091B0Dh,
0E0E180Ch, 0D13130Dh. The DDX writes OV0_FILTER_CNTL 0 (programmable taps).

Model: the hard-coded set is the DDX's 1:1 set; the two-tap vertical blend at phase f (eighths) is 32 − 4f and 4f;
pick-nearest uses phase 0 for every phase.

### Colour transform

OV0_LIN_TRANS_A to F convert Y, Cb, Cr in 10-bit space (each input four times the 8-bit value) to R, G, B:

```text
R = A.Y * Y + A.Cb * Cb + B.Cr * Cr + B.off / 2
G = C.Y * Y + C.Cb * Cb + D.Cr * Cr + D.off / 2
B = E.Y * Y + E.Cb * Cb + F.Cr * Cr + F.off / 2
```

| Register | [31:17] (R100) | [15:1] (R100) | [12:0] |
| --- | --- | --- | --- |
| A (D20h) | Y to R | Cb to R | |
| B (D24h) | Cr to R | | R offset |
| C (D28h) | Y to G | Cb to G | |
| D (D2Ch) | Cr to G | | G offset |
| E (D30h) | Y to B | Cb to B | |
| F (D34h) | Cr to B | | B offset |

Coefficients are S3.11 at [31:17] and [15:1] on the R100 and S3.8 at [31:20] and [15:4] on the RV100; the model
drops the R100's three low bits on the RV100. Offsets are S11.1 at [12:0] (DDX radeon_video.c, model). The M6 RRG
(an RV100-class part) gives S3.8 for both. The DDX writes `(int)(v × 2048) & 7FFFh` at << 17 or << 1 for
CHIP_FAMILY_RADEON and `(int)(v × 256) & FFFh` at << 20 or << 4 otherwise. ATI's 7189 driver on the R100 writes
coefficients with non-zero S3.11 low bits (B: CA3h at [31:17]).

The pipe has three lanes, which the video key's limits name "Cr or red" [29:20], "Y or green" [19:10] and "Cb or blue"
[9:0] (M6 RRG pp. 2-246, 2-247). Every source goes through the transform in them: a YUV source's Cr, Y and Cb, an RGB
source's red, green and blue (model, from the lane names; overlay_bypass_tests). OV0_SCALE_CNTL.LIN_TRANS_BYPASS
bypasses the conversion for any source (p. 2-231): each lane shows on its own channel, Cr or red on red, Y or green on
green, Cb or blue on blue, as LIN_TRANS_A to _F of 0, 10000000h, 10000000h, 0, 1000h, 0 would. OV0_TEST.SWAP_UV swaps
"the U and V components (and also the R and B components in RGB modes)" (p. 2-248): the model swaps the Cb and Cr
columns of the transform, an RGB source's blue and red, bypassed or not. The guide does not place the swap in the
pipe; the video key, ahead of the transform, sees the lanes unswapped (model). Order: filters, key, transform, gamma
(p. 2-246: the key is on "the data before color conversion or gamma adjustment").

DDX offsets (Loff 64, Coff 512, contrast c, brightness b, the gamma's OvGammaCont g):

```text
luma = c * RefLuma * g
off  = c * RefLuma * b * 1023 * g + intensity − luma * 64 − (CbCoef + CrCoef) * 512, clipped to [−2048, 2047.5]
reg  = (int)(off * 2) & 1FFFh
BT.601: RefLuma 1.1678, RCr 1.6007, GCb −0.3929, GCr −0.8154, BCb 2.0232
BT.709: RefLuma 1.1678, RCr 1.7980, GCb −0.2139, GCr −0.5345, BCb 2.1186
```

Resets and the DDX's defaults (RADEONResetVideo):

| Register | R100 | RV100 and later (DDX) | M6 RRG reset |
| --- | --- | --- | --- |
| A | 12A00000h | 12A20000h | Y 12Ah (S3.8) |
| B | 1990190Eh | 198A190Eh | Cr 199h, off 190Eh |
| C | 12A0F9C0h | 12A2F9DAh | Y 12Ah, Cb F9Ch |
| D | F3000442h | F2FE0442h | Cr F30h, off 442h |
| E | 12A02040h | 12A22046h | Y 12Ah, Cb 204h |
| F | 0000175Fh | 0000175Fh | Cr 0, off 175Fh |

The R100 column is the same bits as the guide's resets. Model register masks: A, C, E FFFEFFFEh; B, D, F FFFE1FFFh.

Worked example, ATI 7189's values (trace): A 12700000h, B 1946191Ah, C 1270F9CAh, D F31E0431h, E 12701FF2h, F 176Fh
decode to Y 1.1523, R.Cr 1.5796, G.Cb −0.3882, G.Cr −0.8052, B.Cb 1.9966 and offsets −883.0, +536.5, −1096.5.
Y = 235, Cb = Cr = 128 (8-bit) gives R = 1.1523 × 940 + 1.5796 × 512 − 883 ≈ 1009 of 1023, about 252 in 8 bits;
Y = 16 gives about 0.

### Gamma

The gamma unit follows the transform, on its 10-bit output, for every source: an RGB source meets it after the
filters, halfway between black and white rows at 128 shows 136 under gamma 1.1 (`overlay_bypass_tests`). Inputs 80h to
37Fh follow the curve OV0_SCALE_CNTL.GAMMA_SEL picks; the rest follow six programmable segments, each an offset at
its base input and a slope (M6 RRG pp. 2-250 to 2-252).

| MMIO | Register | Inputs | Offset field | Slope field | Reset | Model mask |
| --- | --- | --- | --- | --- | --- | --- |
| D40h | OV0_GAMMA_0_F | 0-Fh | [8:0] 8.1 | [26:16] 3.8 | 01000000h | 07FF01FFh |
| D44h | OV0_GAMMA_10_1F | 10h-1Fh | [8:0] 8.1 | [26:16] 3.8 | 01000020h | 07FF01FFh |
| D48h | OV0_GAMMA_20_3F | 20h-3Fh | [9:0] 9.1 | [25:16] 2.8 | 01000040h | 03FF03FFh |
| D4Ch | OV0_GAMMA_40_7F | 40h-7Fh | [9:0] 9.1 | [24:16] 1.8 | 01000080h | 01FF03FFh |
| D50h | OV0_GAMMA_380_3BF | 380h-3BFh | [8:0] 8.1, + 300h | [24:16] 1.8 | 01000100h | 01FF01FFh |
| D54h | OV0_GAMMA_3C0_3FF | 3C0h-3FFh | [8:0] 8.1, + 300h, at 380h | [24:16] 1.8 | 01000100h | 01FF01FFh |

```text
out(x) = add + offset / 2 + slope / 256 * (x − base)          10-bit units
segment  0_F 10_1F 20_3F 40_7F 380_3BF 3C0_3FF
base     0   10h   20h   40h   380h    380h
add      0   0     0     0     300h    300h
curve    out(x) = 1023 * (x / 1023) ^ (1 / gamma) for 80h ≤ x < 380h        (model)
```

OV0_GAMMA_3C0_3FF's offset sits at 380h, like OV0_GAMMA_380_3BF's. The guide does not say so; with base 3C0h the
reset values would jump by 40h at 3C0h, and the DDX's and the 7189 driver's segments (the same slope and offset in
both registers) continue the curve only that way. The chip's own curves are not documented: 1023 (x / 1023)^(1/γ)
fits the DDX's segments for every γ, so the model uses it.

The DDX's segments, register = offset | slope << 16 (gamma_curve_r100), and its matching OvGammaCont:

| GAMMA_SEL | γ | 0_F | 10_1F | 20_3F | 40_7F | 380_3BF | 3C0_3FF | OvGammaCont |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 1.0 | 100h, 0 | 100h, 20h | 100h, 40h | 100h, 80h | 100h, 100h | 100h, 100h | 1.0 |
| 1 | 0.85 | 75h, 0 | A2h, Fh | ACh, 23h | C6h, 4Eh | 129h, D6h | 12Bh, D5h | 1.0 |
| 2 | 1.1 | 180h, 0 | 13Ch, 30h | 13Ch, 57h | 123h, A5h | EAh, 116h | EAh, 116h | 0.9913 |
| 3 | 1.2 | 21Bh, 0 | 16Dh, 43h | 172h, 71h | 13Dh, CDh | D9h, 128h | D6h, 12Ah | 0.9827 |
| 4 | 1.45 | 404h, 0 | 1B9h, 81h | 1EEh, B8h | 16Ah, 133h | B7h, 14Bh | B2h, 14Eh | 0.9567 |
| 5 | 1.7 | 658h, 0 | 1B5h, CBh | 25Fh, 102h | 181h, 199h | 9Ch, 165h | 98h, 167h | 0.9394 |
| 6 | 2.2 | 7FFh, 0 | 625h, 100h | 1E4h, 1C4h | 1BDh, 23Dh | 79h, 187h | 76h, 188h | 0.9135 |
| 7 | 2.5 | 7FFh, 0 | 7FFh, 100h | 2ADh, 200h | 1A2h, 2ABh | 6Eh, 194h | 67h, 197h | 0.9135 |

Slope, offset pairs. The DDX maps a user gamma × 1000 to GAMMA_SEL: ≤ 925 → 1, ≤ 1050 → 0, ≤ 1150 → 2,
≤ 1325 → 3, ≤ 1575 → 4, ≤ 1950 → 5, ≤ 2350 → 6, else 7.

Worked example, γ = 1.1 (GAMMA_SEL 2):

| Input | Segment or curve | Output | Curve value |
| --- | --- | --- | --- |
| Fh | 0_F: 0 + 1.5 × 15 | 22.5 | 22.0 |
| 40h | 40_7F: A5h / 2 | 82.5 | 82.3 |
| 200h | curve | 545.3 | 545.3 |
| 380h | 380_3BF: 300h + 116h / 2 | 907.0 | 906.9 |
| 3C0h | 3C0_3FF: 907.0 + EAh / 256 × 40h | 965.5 | 965.6 |
| 3FFh | 3C0_3FF: 907.0 + EAh / 256 × 7Fh | 1023.1 | 1023.0 |

The model turns the unit into an 8-bit ramp for gfx3d: `ramp[c] = min((out(4c) × 512 + 1024) >> 11, 255)`.

### Keys and merge

| Register | Bits | Meaning | Source |
| --- | --- | --- | --- |
| OV0_GRPH_KEY_CLR_LOW / HIGH | [7:0] B, [15:8] G, [23:16] R, [31:24] A | Graphics key range, on 8-bit channels after the DAC widens them | M6 RRG p. 2-247 |
| OV0_VID_KEY_CLR_LOW / HIGH | [9:0] Cb or B, [19:10] Y or G, [29:20] Cr or R | Video key range, 10 bits a lane, compared before the colour transform and gamma | pp. 2-246, 2-247 |
| OV0_KEY_CNTL | [1:0] VIDEO_KEY_FN | 0 false, 1 true, 2 in range, 3 not in range | p. 2-248 |
| | [5:4] GRAPHICS_KEY_FN | Same codes | p. 2-248 |
| | 8 CMP_MIX | 0 OR, 1 AND of the two results | p. 2-248 |
| DISP_MERGE_CNTL | [1:0] DISP_ALPHA_MODE | 0 key, 1 per-pixel alpha, 2 global alpha | p. 2-143 |
| | 2 DISP_ALPHA_INV | Per-pixel: the graphics' alpha is its transparency, 1 − alpha | p. 2-143 |
| | 3 DISP_ALPHA_PREMULT | Per-pixel: graphics + (1 − alpha) overlay | p. 2-144 |
| | 8 DISP_RGB_OFFSET_EN | Mixing pipe in −1.5 to 1.5, unclamped for YCbCr or YPbPr outputs; RGB outputs are clamped | p. 2-144 |
| | 9 LIN_TRANS_BYPASS (DDX) | Not modelled, not kept: named only in the DDX's header, beside the graphics transform DISP_LIN_TRANS_GRPH_A-F (D80h-D94h), which only R200 code under `#if 0` writes; no source gives its coefficients, formats or reset | DDX radeon_reg.h |
| | [23:16] DISP_GRPH_ALPHA | Graphics alpha; reset FFh | p. 2-143 |
| | [31:24] DISP_OV0_ALPHA | Overlay alpha; reset FFh | p. 2-143 |

The overlay shows inside its window where CMP_MIX's OR or AND of the two key functions is true (M6 RRG p. 2-248;
overlay_key_mix_tests). A graphics key is in range when every channel
lies in [LOW, HIGH]: the alpha of aRGB1555, aRGB4444, aRGB8888 and aIndex88 too, and a graphics format without alpha
needs ALPHA_HIGH FFh (M6 RRG); the DDX and 7189 key alpha 00h to FFh. A 1- or 4-bit alpha widens by repeat whatever DAC_EXPAND_MODE says (p. 2-209; aRGB4444 in `alpha_depth_tests`). At 8 bpp the
index stands in every channel, as the DDX programs it: `r = g = b = index` (radeon_video.c RADEONSetColorKey;
overlay_index_key_tests); aIndex88's index too, its high byte the alpha (model). The DDX keys with
`component << (8 − weight)` per channel, LOW = rgb and HIGH = FF000000h | rgb, KEY_CNTL = GRAPHICS in range | VIDEO
false | OR (20h). With 16 bpp and DAC_EXPAND_MODE 1, white 565 keys as FFh in each channel (model, overlay_tests).

The video key compares "the overlay/subpicture blend unit output ... before color conversion or gamma adjustment"
(M6 RRG pp. 2-246, 2-247): the filtered pixel's lanes, Cr or red, Y or green, Cb or blue, after SIGNED_UV and the
subpicture. VIDEO_KEY_FN 2 holds where all three lanes are in range, 3 where any is not (p. 2-248). A lane holds the
8-bit value times four: the DDX's transform offsets take Y 16 at 64 and chroma 128 at 512 (radeon_video.c
RADEONSetTransform). So an 8-bit v is in range where LOW ≤ 4v ≤ HIGH, from ⌈LOW / 4⌉ to ⌊HIGH / 4⌋; a lane whose
⌈LOW / 4⌉ passes ⌊HIGH / 4⌋ keys nothing (model, `overlay_video_key_tests`). The key sees the filtered pixel: the guide
suggests PICK_NEAREST "if source keying is absolutely needed" (p. 2-229). OV0_FLAG_CNTRL's LUMA_ and CHROMA_10BIT_EN
(p. 2-246) keep two more filter bits, which the model's 8-bit filter drops: under them a key would err by under one
8-bit step at its limits; no driver sets them. The guide does not place SWAP_UV against the key; the model swaps at the
transform, so the key sees the source's own Cb and Cr (inferred). No driver uses the video key: the DDX writes
VIDEO_KEY_FN_FALSE and Catalyst 7189 OV0_KEY_CNTL 10h or 20h (traced).

In key mode the guide weights graphics by GRPH_ALPHA where the key is false and the overlay by OV0_ALPHA where it is
true. Catalyst 7189 writes DISP_MERGE_CNTL FF000000h (graphics alpha 0), which by the guide would black out the
graphics outside the keyed area; the model treats key mode as a plain key switch.

The alpha modes, as the guide gives them (M6 RRG pp. 2-143, 2-144), with g the graphics, o the overlay and a the
graphics pixel's alpha, each channel rounding down (model, `merge_alpha_tests`):

| Mode | Inside the window | Outside |
| --- | --- | --- |
| 1, per pixel | a g + (1 − a) o; a := 1 − a with ALPHA_INV; g + (1 − a) o with ALPHA_PREMULT | g |
| 2, global | (1 − OV0_ALPHA) g + OV0_ALPHA o | GRPH_ALPHA g |

The guide names aRGB8888, aRGB1555, aRGB4444 and aIndex88 for per-pixel alpha; the 1- and 4-bit alphas widen by
repeat (p. 2-209), and a format without alpha is opaque (model). The alpha modes do not key: the guide uses the key
mix in key mode only (p. 2-248), and the DDX's global mode sets both key functions false (radeon_video.c
RADEONSetOverlayAlpha), so a keyed global overlay would never show. While the overlay is off, or on CRTC2, global mode
weighs every graphics pixel by GRPH_ALPHA (inferred: the guide names only the window). Mode 3 is reserved and shows
as key mode. DISP_RGB_OFFSET_EN changes the range only for a YCbCr TV-out: the CRT's RGB output is clamped either
way, so the model keeps the bit and shows nothing for it; the DDX clears it at its mode set (legacy_crtc.c). A
write of DISP_MERGE_CNTL redraws every line.

### Subpicture

The DVD subpicture unit beside the overlay decodes a 2 bpp image and blends it into the overlay's Y, Cb and Cr ahead
of the transform (model: vid_ati_subpic.c, shared with the [Rage 128](ati-rage128.md)). All RW, reset 0; 548h is not
one of them. Pages are M6 RRG.

| MMIO | Register | Fields | Page |
| --- | --- | --- | --- |
| 540h | SUBPIC_CNTL | 0 SUBPIC_ON, 1 BTN_HLI_ON, 4 SP_HORZ_MODE, 5 SP_VERT_MODE (0 blend, 1 replicate), 8 SP_ODD_FIELD, 9 SP_BUF_SELECT, 10 SP_NO_R_EDGE_BLEND | 2-265 |
| 544h | SUBPIC_DEFCOLCON | Class n's contrast [4n+3:4n] and palette entry [4n+19:4n+16]; classes background, pattern, emphasis 1 and 2 | 2-265 |
| 54Ch, 550h | SUBPIC_Y_X_START, _END | X [9:0], Y [25:16] | 2-266 |
| 554h, 558h | SUBPIC_V_INC, SUBPIC_H_INC | Integer [19:16], fraction [15:4] | 2-266 |
| 55Ch, 560h | SUBPIC_BUF0_OFFSET, BUF1 | [31:6] | 2-266, 2-267 |
| 564h, 568h | SUBPIC_LC0_OFFSET, LC1 | [31:6] | 2-267 |
| 56Ch | SUBPIC_PITCH | SUBPIC_BUF_PITCH [11:6], SUBPIC_LC_PITCH [27:22] | 2-267 |
| 570h | SUBPIC_BTN_HLI_COLCON | As SUBPIC_DEFCOLCON | 2-268 |
| 574h, 578h | SUBPIC_BTN_HLI_Y_X_START, _END | X [9:0], Y [25:16] | 2-268 |
| 57Ch, 580h | SUBPIC_PALETTE_INDEX, _DATA | Index [3:0]; the entry, Cb [7:0], Cr [15:8], Y [23:16] | 2-268, 2-269 |
| 584h, 588h | SUBPIC_H_ACCUM_INIT, _V_ACCUM_INIT | Integer [26:16], fraction [15:4] | 2-273 |

Model: the registers and the palette go into force at a vertical blank with OV0_LOCK clear (p. 2-228). With
SUBPIC_ON, window pixel (i, j) shows subpicture pixel ((H_ACCUM_INIT + i H_INC) >> 16, (V_ACCUM_INIT + j V_INC) >>
16), the nearest, inside the Y_X_START to _END area. Its row counts from the area's top in the buffer SP_BUF_SELECT
picks, from OV0_BASE_ADDR as the scaler's buffers; pixels are least significant pair first. Class n at contrast k
gives (video (15 − k) + entry k) / 15; inside the highlight rectangle with BTN_HLI_ON, SUBPIC_BTN_HLI_COLCON stands
in. OV0_SUBPIC_ONLY ("pure subpicture data", p. 2-248) shows every class at contrast 15 and the video as Y 0, Cb and
Cr 80h. The pixel order and row origin are the Rage 128 driver's; the base, the contrast scale and SUBPIC_ONLY's
reading have no source. Not modelled: the blend scaling modes, the line change, SP_ODD_FIELD, the right-edge blend,
a subpicture on an RGB source. No driver is known to use the block: the DDX and Linux write SUBPIC_CNTL 0 at a mode
set, and ATI's XP multimedia player writes only 0 to it.

### OV0_TEST and the other registers

| Register | Bits | Meaning | Model |
| --- | --- | --- | --- |
| OV0_TEST | 1 MIN_OFFSET_EN | | Stored |
| | 3 SUBPIC_ONLY | Show only the subpicture | YUV sources, see [Subpicture](#subpicture); logged for RGB |
| | 5 SWAP_UV | Swap Cb and Cr, and R and B in RGB modes | Yes: the Cb and Cr lanes, an RGB source's blue and red, see [Colour](#colour-transform) |
| | 6 NOROUNDUP | | Stored |
| | [13:12] ADAPTIVE_DEINT_ADJ | | Stored |
| | [22:16] READ_BEHIND_SCAN_MARGIN | | Stored |
| OV0_FLAG_CNTRL | [3:0] HI_PRI_MCREQ (reset 8), 8 FORCE, 12 LUMA_10BIT, 13 CHROMA_10BIT | Fetch priority, 10-bit sources | Stored |
| OV0_SLICE_CNTL | | | Stored |

Not modelled, each logged once under BOX_VIDEO_TRACE: SUBPIC_ONLY or the subpicture with an RGB source, more than
64 MB of buffers outside video memory, and unknown formats. With CRTC_SEL 1 the overlay is CRTC2's, in OV1's window:
nothing shows, as the model shows CRTC1 only (by design: the boards report one CRT).

### Worked example: DDX register values

320x240 YUY2 at buffer offset 0, shown at 640x480 from (100, 50), ECP_DIV 0, not weave (DDX radeon_video.c):

| Register | Value | Derivation |
| --- | --- | --- |
| OV0_H_INC | 04000800h | h_inc 800h (0.5), chroma 400h |
| OV0_STEP_BY | 00000101h | Codes 1, 1 |
| OV0_P1_H_ACCUM_INIT | 200C0000h | 2.5 + 0.25 = 2.75: PRESHIFT 2, fraction 18h/32 |
| OV0_P23_H_ACCUM_INIT | 200A0000h | 2.5 + 0.125 = 2.625 |
| OV0_V_INC | 00080000h | (240 << 20) / 480 |
| OV0_P1_V_ACCUM_INIT | 00180003h | 1.5, MAX_LN 3 |
| OV0_P1_BLANK_LINES_AT_TOP | 00EF0FFFh | 240 active lines − 1; no blank lines (FFFh) |
| OV0_P23_BLANK_LINES_AT_TOP | 000007FFh | |
| OV0_VID_BUF_PITCH0/1_VALUE | 280h | 640 bytes |
| OV0_P1_X_START_END | 0000013Fh | Pixels 0 to 319 |
| OV0_P2/P3_X_START_END | 0000009Fh | 160 chroma samples a line |
| OV0_Y_X_START | 0032006Ch | x 100 + 8, y 50 |
| OV0_Y_X_END | 021202ECh | x 740 + 8, y 530 (exclusive edges) |
| OV0_FOUR_TAP_COEF_0..4 | 1:1 set above | 4096 / h_inc = 2, clamped to 1.0 |
| OV0_SCALE_CNTL | 417F9B00h | ENABLE, DOUBLE_BUFFER, BURST 7Fh, SMART_SWITCH, ADAPTIVE_DEINT, VYUY422, GAMMA_SEL 0 |

In the model output pixel i samples source x = 2.75 − 3.0 + 0.5 i = 0.5 i − 0.25, the pixel-centre mapping.

## Programming sequences

### Mode set

DDX order for CRTC1 (legacy_crtc.c), Linux alike (radeon_legacy_crtc.c), which first turns every CRTC off:

1. Common registers: OVR_* 0, OV0_SCALE_CNTL 0, SUBPIC_CNTL 0, I2C_CNTL_1 0, GEN_INT_CNTL 0 and others.
2. CRTC_GEN_CNTL = new | CRTC_DISP_REQ_EN_B, where new = EXT_DISP_EN | CRTC_EN | PIX_WIDTH << 8 | scan flags.
3. CRTC_EXT_CNTL: keep the DPMS bits, set VGA_XCRT_CNT_EN.
4. The four timing registers.
5. CRTC_OFFSET_CNTL (FLIP_CNTL for page flipping, TILE_EN and TILE_LINE if tiled), CRTC_OFFSET, CRTC_PITCH. Linux
   writes DISPLAY_BASE_ADDR first and sets GUI_TRIG_OFFSET_LEFT_EN.
6. DISP_MERGE_CNTL with RGB_OFFSET_EN clear; CRTC_GEN_CNTL = new.
7. The PPLL ([PPLL programming](#ppll-programming)), then GRPH_BUFFER_CNTL. DPMS on later clears the
   blanking bits and reloads the palette.

640x480 at 60 Hz (800 × 525 total, sync 656-752 and 490-492, both negative) by the DDX formulas:

| Register | Value | Fields |
| --- | --- | --- |
| CRTC_H_TOTAL_DISP | 004F0063h | H_TOTAL 99, H_DISP 79 |
| CRTC_H_SYNC_STRT_WID | 008C0288h | start 648 px (656 − 8), width 12, active low |
| CRTC_V_TOTAL_DISP | 01DF020Ch | V_TOTAL 524, V_DISP 479 |
| CRTC_V_SYNC_STRT_WID | 008201E9h | start 489 (490 − 1), width 2, active low |
| CRTC_PITCH at 8 bpp | 00500050h | 80 × 8 pixels, copied to [26:16] |
| PPLL | REF_DIV 5, FB 38h, post code 7 | 25.2 MHz, Catalyst 6.2's choice |

Catalyst 6.2's desktop on the Radeon 7000 (trace): DISPLAY_BASE_ADDR E0000000h, 640x480x8 macro tiled at 118000h
with CRTC_PITCH 60h (768 bytes), 8-bit DAC, palette loaded through PALETTE_30_DATA with each entry read back.

### Flip

| Driver | Sequence | Source |
| --- | --- | --- |
| Linux KMS | CRTC_OFFSET = base \| OFFSET_LOCK; CRTC_PITCH; poll GUI_TRIG_OFFSET until 1; CRTC_OFFSET = base (unlocked); taken at the next vblank; pending while bit 30 is 1 | Linux r100.c |
| Catalyst 6.2, Windows 98 | CRTC_OFFSET_CNTL = 80008000h (lock, TILE_EN), then CRTC_OFFSET = 118000h, which clears the lock | trace |
| XP in-box | From the ring: CRTC_OFFSET_CNTL, WAIT_UNTIL 2D and 3D idle, CRTC_OFFSET; each frame's indirect buffer starts with WAIT_UNTIL WAIT_CRTC_PFLIP | trace, [CP](ati-radeon-cp.md) |

### Cursor update

| Driver | Sequence | Source |
| --- | --- | --- |
| Linux | CUR_HORZ_VERT_OFF = LOCK \| xorigin << 16 \| yorigin; CUR_HORZ_VERT_POSN = LOCK \| x << 16 \| y; CUR_OFFSET = image + yorigin × 256 (unlocks) | Linux radeon_cursor.c |
| Catalyst 6.2 | Clear CRTC_CUR_EN; write CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF (200020h), CUR_OFFSET (14000h, 18000h or 1C000h, CUR_MODE 1); set CRTC_CUR_EN | trace |
| XP in-box | CRTC_GEN_CNTL 03210600h (CUR_MODE 2, CUR_EN); busy-cursor frames 16 KB apart from 4000h; each step writes CUR_OFFSET and POSN with CUR_LOCK set, then CRTC_GEN_CNTL, then CUR_HORZ_VERT_OFF unlocked | trace |

### Overlay update and hide

ATI 4.13.7189, DirectDraw, 320x240 YUY2 on the Radeon 7200 at 640x480x8 (trace):

1. OV0_REG_LOAD_CNTL = OV0_LOCK.
2. Write the scaler: OV0_BASE_ADDR E0000000h; buffers at offsets from it; OV0_LIN_TRANS as above; the gamma 1.1
   segments; DISP_MERGE_CNTL FF000000h; OV0_SCALE_CNTL 41000B40h (enable, double buffer, VYUY422, GAMMA_SEL 2);
   OV0_DEINTERLACE_PATTERN 000AAAAAh; window = destination less one at right and bottom; OV0_PIPELINE_CNTL left at 8;
   OV0_KEY_CNTL 10h (no key) or 20h with OV0_GRPH_KEY_CLR_LOW 0 and HIGH FF000000h (index 0 at 8 bpp).
3. Toggle OV0_AUTO_FLIP_CNTRL.SOFT_EOF_TOGGLE.
4. OV0_REG_LOAD_CNTL = 0.

Hide: OV0_SCALE_CNTL 01000B40h and a window of 0. The DDX locks and polls LOCK_READBACK, writes the registers in the
worked-example order, writes OV0_SCALE_CNTL, then unlocks; it stops the overlay with OV0_SCALE_CNTL 0 and resets it
(RADEONResetVideo) with OV0_SCALE_CNTL SOFT_RESET, OV0_AUTO_FLIP_CNTRL 0, 408h 0, OV0_FILTER_CNTL 0, OV0_KEY_CNTL 20h
(graphics in range, video false, OR), OV0_TEST 0, the LIN_TRANS defaults and gamma 1.0.

## Driver flows

| Driver | Display use | Source |
| --- | --- | --- |
| Radeon 7000 video BIOS | Programs the clocks in the order above; reads EDID by bit-banging GPIO_DVI_DDC | trace |
| Both video BIOSes, VBE 2.0 under DOS | CR12 probe of the mirror at each mode set; the window paged through MEM_VGA_WP_SEL; PALETTE_DATA 8-bit on the 7000 in extended modes, 6-bit on the 7200 | trace, RE |
| Catalyst 6.2, Windows 98, Radeon 7000 | Mode set through the BIOS with the PPLL sequence above; tiled 8 bpp desktop at 118000h; offset flips through CRTC_OFFSET_CNTL's lock; a one-character border; palette through PALETTE_30_DATA; CUR_MODE 1 cursors | trace |
| ATI 4.13.7189, Windows 98, Radeon 7200 | Stops the I2C master at start-up; DirectDraw overlay as above | trace |
| XP in-box ati2mtag 6.14.10.6462 | 640x480x32 desktop macro tiled at 34000h, pitch 2560; CUR_MODE 2 busy cursor; EDID through GPIO_VGA_DDC; flips from the ring; an 800x600 Direct3D buffer with CRTC_PITCH 70h (896 pixels); on the 7200 it enumerates the board's Rage Theater children | trace |
| Catalyst 6.11, XP | Reads the FP, LVDS, TMDS, CRTC2 and TV-out registers, which read 0 | trace |
| Linux KMS, xf86-video-ati 6.13.1 (Debian 6.0) | Mode set and flips as above; Xv offers textured video only, no OV0 adaptor | trace, Linux, DDX |

Per-driver detail is in [Drivers](ati-radeon-drivers.md).

## Verify

`tests/video/ati/vid_ati_radeon_test.c` builds as `ati_radeon_tests` (ctest `ATI.Radeon`). The display tests:

| Test function | Checks |
| --- | --- |
| `ddc_tests` | Pad read-back, EDID by bit-banging the monitor's pad, the unused pad, the RW mask |
| `i2c_tests` | The 7189 miniVDD's stop sequence, NACK with no device, a two-byte read from an EEPROM |
| `clock_tests` | PLL_TEST_CNTL's counter as the BIOS delay routine uses it |
| `crtc_reset_tests` | CRTC1 with every timing register at its reset zero: no blank, sync or line events, no frames, a blank 640x480 raster (the UMS X server's early CRTC_GEN_CNTL write); CRNT_VLINE, the GUI trigger and CRTC_STATUS at the held CRTC_V_DISP |
| `ppll_tests` | PPLL resets, Catalyst 6.2's 640x480 sequence, atomic update with and without ATOMIC_UPDATE_SYNC, VGA sets, masks |
| `ppll_select_tests` | A PPLL_DIV_SEL write alone retiming an extended mode |
| `htotal_slip_tests` | HTOT_PIX_SLIP in extended and VGA modes, HTOT_CNTL_VGA_EN, SEQ_PCLKBY2; HTOTAL_CNTL's mask |
| `cutoff_tests` | CRTC_MORE_CNTL's active size cut to a smaller panel, each way; a panel size written with the cut on; a larger panel; the mask |
| `display_tests` | Catalyst 6.2's desktop: offset lock and take, vblank and vsync events, palette, tiled and row starts, a tiled start on an odd band by CRTC_TILE_LINE, FLIP_CNTL's take at a line's end, DISPLAY_DIS and DAC_PDWN blanking, cursor lock and drawing; DAC_CNTL's reset; cursor modes 1 (AND/XOR), 2 (premultiplied) and 3 |
| `load_detect_tests` | Linux's load detection: each DAC_FORCE_DATA_SEL's comparator, CMP_OUTPUT, DAC_CMP_EN clear; CRT_SENSE under CRT_DETECTION_ON |
| `vga_port_tests` | The VGA ports against the extended registers: VCRTC_IDX_MASTER and the CRTC index port |
| `vga_crtc_tests` | MISC bit 0 moving the CRTC ports between 3Dxh and 3Bxh, the six-bit index, CR11's protection of CR00-CR07 but CR07 bit 4 |
| `vga_start_tests` | CR0C/CR0D leaving an extended frame's start, moving a VGA mode's |
| `vga_depth_tests` | A VGA mode after a 32 bpp extended mode keeping the VGA core's 8 bpp |
| `vga_page_tests` | VGA_MEM_PS_EN paging the window, VGA_ATI_LINEAR packing chain 4 and setting the page unit ([Bus](ati-radeon-bus.md#vga-window-pages)) |
| `vstat_mode_tests` | The offset taken at the start of the retrace's last line, or at VSYNC with VSTAT_MODE's upper bit |
| `offset_lock_tests` | CRTC_OFFSET_LOCK set and cleared through each of CRTC_OFFSET, _RIGHT and _CNTL, read in all three |
| `vline_tests` | CRTC_VLINE's mask and CRNT_VLINE; CRTC_VLINE_STAT raised at the programmed line, W1C; no event for a line past the total |
| `stereo_tests` | Stereo frames: right offset, pitch and tiling on odd frames; STEREO_SYNC under each STEREO_SYNC_EN |
| `dpms_wake_tests` | A wake from HSYNC_DIS/VSYNC_DIS asking for the screen size and a full redraw, as a mode set ends |
| `crtc_gen_cntl_tests` | DBL_SCAN_EN doubling rows with the vertical programming unchanged; INTERLACE_EN halving whole-frame counts per field; DISP_REQ_EN_B blanking |
| `dpms_modes_tests` | The DDX 6.9.0's standby, suspend and off and Linux's off with the DAC powered down: each blanks and sleeps the display, on undoes it |
| `redraw_tests` | An offset taken and a pitch write redrawing lines whose video memory did not change |
| `disp_pwr_man_tests` | DISP_PWR_MAN's reset and mask; DISP_PWR_MAN_DPMS sleeping and waking the display and blocking the syncs in the CRC |
| `dac_pdwn_vga_tests` | DAC_PDWN blanking a VGA mode and its border; AR11's border back after it |
| `vga_dac_tests` | The VGA DAC port's 8-bit RAMDAC and its 6-bit shift by DAC_8BIT_EN, from reset |
| `vga_dac_gate_tests` | 3C7h to 3C9h closed in an extended mode without DAC_VGA_ADR_EN, open with it and in VGA modes; 3C6h open |
| `palette_index_tests` | PALETTE_INDEX's one index: byte writes of either field, a write of both, data accesses moving it |
| `blank_screen_tests` | BLANK_SCREEN1 blanking an extended display and letting it go; ICON_OFFSET's mask |
| `dac_crc_tests` | The CRC's recurrence and window on a black frame, a red pixel and a border; one-shot and continuous runs; DISPLAY_DIS, the sync widths and STEREOSYNC in the controls; a reset |
| `dac_cntl_tests` | DAC_CNTL's reset and RW fields; RANGE and BLANKING kept through Linux's mode set with the colours unchanged |
| `direct_palette_tests` | 32 and 16 bpp frames through an inverted palette |
| `dac_output_tests` | Forced DAC data on each channel selection; each gun powered down; palette writes under them; VGA and extended borders; DAC_MACRO_CNTL's reset and mask; a reset |
| `display_fifo_tests` | GRPH_BUFFER_CNTL's reset and its hardwired bits |
| `overlay_tests` | OV0 resets, the 7189 lock and flip sequence, its LIN_TRANS, the window delay, graphics keys at 8 and 16 bpp, the RV100's S3.8 coefficients |
| `overlay_gamma_tests` (called from `overlay_tests`) | The 7189 gamma 1.1 segments through the overlay |
| `overlay_flip_readback_tests` | OV0_FLIP_READBACK 0 after reset |
| `overlay_submit_history_tests` | OV0_SUBMIT_HISTORY after three flips, read only |
| `overlay_window_fields_tests` | The window and pipeline registers' fields |
| `ov1_tests` | OV1's window and delay: resets and fields |
| `overlay_base_addr_tests` | OV0_BASE_ADDR's [21:0]: read 0, no offset |
| `overlay_gart_tests`, `overlay_gart_subpic_tests` | Packed and planar buffers and the subpicture through the PCI GART as from video memory, to the last row; a change in system memory shown at the next frame |
| `overlay_coef_fields_tests` | OV0_FOUR_TAP_COEF_0 to _4's tap fields |
| `overlay_bandwidth_tests` | OV0_SCALE_CNTL's read-only BANDWIDTH |
| `overlay_packed_chroma_tests` | Packed YUV chroma on P23_H_STEP_BY, P23_H_INC, P23_H_ACCUM_INIT and P2_X_END |
| `overlay_predownscale_tests` | P1_PREDWNSC and P23_PREDWNSC halving the source |
| `overlay_swap_uv_tests` | OV0_TEST.SWAP_UV swapping Cb and Cr ahead of the transform |
| `overlay_signed_uv_tests` | OV0_SCALE_CNTL.SIGNED_UV reading Cb and Cr as two's complement |
| `overlay_subpic_regs_tests` | The subpicture registers' resets and fields, the palette behind its index |
| `overlay_subpic_tests` | The subpicture over the overlay: taken at an unlocked vertical blank, palette order, BTN_HLI_ON, SP_BUF_SELECT, OV0_SUBPIC_ONLY |
| `overlay_untiled_tests` | BUFn's tiling bits, SKIP_LINES and PITCH_IN_TILES_LSBS leaving the source in place |
| `overlay_rgb_format_tests` | Formats 3, 4 and 6's channel layouts through LIN_TRANS_BYPASS |
| `overlay_bypass_tests` | LIN_TRANS_BYPASS and SWAP_UV on YUY2 and aRGB8888: the lanes through the transform or straight; an RGB source's gamma after the filters |
| `overlay_deinterlace_tests` | SOFT_BUF_NUM taken on the toggle, bob directives 2 and 3, DEINT_PAT_PNTR stepping and wrapping, the software port's repeats, the DDX's EEEEEh pattern |
| `overlay_ecp_div_tests` | ECP_DIV 1 repeating each output over two pixels |
| `overlay_vscan_tests` | The vertical accumulator per field line under interlace, per line under double scan |
| `overlay_index_key_tests` | The 8 bpp graphics key on a nonzero index |
| `overlay_key_mix_tests` | CMP_MIX's OR and AND of the graphics and video key functions |
| `overlay_video_key_tests` | The video key's 10-bit lanes ahead of the transform, VIDEO_KEY_FN 2 and 3, an RGB source's red in the Cr lane |
| `irq_tests` | GEN_INT_CNTL and GEN_INT_STATUS as Linux drives them |
| `trace_tests` | BOX_VIDEO_TRACE lines for MMIO, PLL and VGA accesses, and unclaimed registers |

Environment switches: `BOX_VIDEO_TRACE` logs every register access (MMIO, PLL index, VGA port), marks the first access
to an undeclared register as unclaimed, and logs the first use of each unmodelled overlay setting; with "fb" in its
value it logs video memory accesses too. `RADEON_GFX3D` names the gfx3d backend the 2D and 3D engines draw with
(default auto, a host GPU (Metal, Vulkan, OpenGL) else `software`); the display lands their pending writes at each frame start and offset take.

## Open hardware checks

| Area | What is unknown | Why |
| --- | --- | --- |
| Sync start | Whether CRTC_H_SYNC_STRT_CHAR and CRTC_V_SYNC_STRT are exact (guide) or one less (DDX, Linux) | Sources disagree by one character and one line |
| Start latch | Where FLIP_CNTL takes the offset | Guide text and a DDX comment only |
| CRTC_GEN_CNTL bit 14 | radeonfb's BYPASS_LUT_EN | Not in the guide |
| PPLL | Effect of PPLL_RESET and PPLL_SLEEP; the guide's swapped descriptions; the real input range (ATI runs 5.4 MHz) | Catalyst's recorded sequence leaves 1A701h (RESET set) |
| HTOTAL_CNTL | Which way HTOT_PPLL_SLIP moves the line | Guide text only |
| Cursor | How mode 3's alpha rounds; Catalyst's CUR_HORZ_VERT_OFF 200020h with mode 1 | Guide gives formats only |
| DAC comparator | Real thresholds and settle time | The model reads forced channels as 1 |
| GRPH_BUFFER_CNTL | Underflow behaviour | Not modelled |
| Hardware icon | Image format, size and colours | ICON_* registers only in the guide |
| DAC CRC | Which signature registers the R100 has (Linux 2CCh, M6 D18h/D1Ch); the data in the blank; the 10-bit input's low bits; sync polarity in the controls | Guide gives the recurrence and the window only |
| OV0 gamma | The hard-coded curves; GAMMA_3C0_3FF's base at 380h | Inferred from resets and the DDX segments |
| LIN_TRANS | Whether the R100 uses the S3.11 low bits | The DDX and ATI's driver write them; the guide says S3.8 |
| OV0 filters | Hard-coded taps, rounding, the two-tap blend, the accumulator origin; which phases the swapped COEF_1 to _3 serve (guide: 5/8, 6/8, 7/8; mirroring: 7/8, 6/8, 5/8) | No document, or the guide's pairing is not a mirror |
| Merge | DISP_MERGE_CNTL key mode with GRPH_ALPHA 0 | Catalyst writes it; the guide would black out graphics |
| Graphics key at 8 bpp | Index or palette colour | The model and DDX use the index |
| Video key | YCbCr range test | Not modelled |
| Subpicture | Pixel order, row origin and base; the contrast scale; what OV0_SUBPIC_ONLY shows outside the subpicture | Guide gives the fields only |
| GEN_INT_STATUS | Reset values of the display bits (an idle RV100 reads 00080C07h) | One hardware dump |
| Held CRTC | Whether a PPLL atomic update and an offset write wait for the CRTC to run again | Guide gives the counter values only |

## Model choices

- CUR_OFFSET is not held to CRTC_VSTAT_MODE's point.
- BLANK_SCREEN1 blanks the extended display whether or not CRTC_ICON_EN is set.
- The DAC CRC's raster: the border's left and top parts end the line and the frame, HSYNC and VSYNC count high
  during their pulses whatever their polarity, AUXWIN is 0, and interlaced fields are not told apart.
- The DAC's forcing and gun power-downs act through the core's palette lookup, so the cursor and the overlay escape
  them.
- CRTC_MORE_CNTL's cut-off shortens the extended CRTC's display fields, so the frame and its vertical blank end at the
  panel size, as the core's screen does; VGA modes are left alone.
- PALETTE_30_DATA low bits kept until a VGA write changes the entry.
- In an extended mode without DAC_VGA_ADR_EN, writes to 3C7h to 3C9h are dropped and reads give FFh; the pel mask at
  3C6h stays open. CRTC_EXT_CNTL's VGA bits and the shadow CRTC set bit are stored only, but VGA_MEM_PS_EN, which
  pages the window, and VGA_ATI_LINEAR, which packs chain 4 in VGA modes for the window and the display alike (the
  svga core's packed_chain4; the BIOSes set it only with chain 4).
- The CRTC scans the whole frame each refresh; the core draws a line again only where its video memory changed. So a
  new scan start (an offset taken, the stereo eye) and each write of a register that sets the display redraw every
  line.
- HSYNC_DIS, VSYNC_DIS or DISP_PWR_MAN_DPMS puts the display to sleep, and waking asks the core for the screen size it held back and
  redraws every line; CRTC_EN clear, DISP_REQ_EN_B, DISPLAY_DIS or DAC_PDWN blank it.
- While CRTC_EN holds the CRTC, the svga core runs a fixed blank 640x480 raster at 25.175 MHz (60 Hz), whatever the
  timing registers hold, and raises no raster events; the PPLL update and the offset are still taken in its retrace. The
  registers read the vertical counter as CRTC_V_DISP.
- Interlaced vertical counts are whole-frame, as Linux programs them, and halved per field; the horizontal blank is
  the sync pulse.
- Not modelled: the hardware icon, CRTC2 and the secondary palette, a display outside
  video memory, DAC_CRC_FIELD, CRTC_MORE_CNTL's retrace modes, auto-centring and stretch, the display FIFO, HTOTAL_CNTL's PLL slip, the FP, TMDS,
  LVDS and TV blocks, the DVI I2C master, CRTC_GUI_TRIG_VLINE's stall.
- Cursor mode 3 blends by alpha, rounding down. Modes 4 to 7 show nothing.
- CRTC_DISP_REQ_EN_B blanks extended modes only: the guide has it stop VGA text requests too, but whether the BIOS
  clears its reset 1 before the boot screen is not traced.
- DAC comparators read 1 for forced channels with DAC_CMP_EN set, and CRT_SENSE 1 with CRT_DETECTION_ON: the board's
  monitor is on the primary DAC.
- Pixel clock: VCLK_SRC_SEL 0 is the bus clock; PSCANCLK, BYTE_CLK and non-XTALIN references give none; a stopped PPLL
  leaves the line timer at the reference rate.
- The I2C master has no device on its bus and raises no interrupt.
- OV0: hard-coded taps are the DDX's 1:1 set; phases 5 to 7 mirror phases 3 to 1; two-tap blend 32 − 4f and 4f;
  accumulators read as acc − 3.0 (four-tap) or acc − 2.0 (two-tap); fetch-group origin; packed chroma on P23;
  PREDWNSC as a 2:1 drop;
  window x = X_START + DISP_PIPE_DELAY − 8; RGB15/16 widened by repeat; an RGB source through the transform as Cr red,
  Y green, Cb blue, from the lane names; SWAP_UV at the transform, after the video key; the video key's lanes the 8-bit
  values times four, from ⌈LOW / 4⌉ to ⌊HIGH / 4⌋; gamma curve 1023 (x / 1023)^(1/γ) with GAMMA_3C0_3FF based at 380h; key mode as a plain key
  switch; the alpha modes unkeyed, rounding down, global mode's GRPH_ALPHA on every pixel while the overlay is off; the 8 bpp graphics key on the index; buffers outside video memory copied once a frame, up to 64 MB; blank
  lines the source's black (YCbCr Y 10h, Cb Cr 80h; RGB 0), weighed by the filter, the taps held above the first line; filter sums in
  32nds rounded to nearest and clamped to a byte.
- OV0 and hardware cursor lines compose on gfx3d_scanout's workers (GFX3D_SCANOUT, 2 by default; `defer` for a run
  where a missed finish always shows). The vertical blank finishes them before the frame is shown and its DAC CRC
  taken; a cursor line queues after the overlay line under it, and a stage taken again mid-frame finishes the lines
  queued first. A queued line
  reads video memory as it holds when composed, never past the frame's end.

## Sources

- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM Rev 0.01, August 2000, cited by page
  footer. https://web.archive.org/web/20241107092655id_/https://vgamuseum.info/images/doc/ati/mobility_m6/rrg-216m6-00-01oem.pdf
- ATI Technologies, "Rage 128 Register Reference Guide" and "RAGE 128 Register Reference Supplement: Multimedia
  Registers" (1999): the shared OV0 layout and the palette's 6-bit mode, through the model's citations.
- xf86-video-ati 6.13.1 (radeon_video.c, legacy_crtc.c, legacy_output.c, radeon_cursor.c, radeon_output.c,
  radeon_driver.c, radeon_reg.h) and 6.9.0. https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati
- Linux 6.12 and 2.6.32, drivers/gpu/drm/radeon (r100.c, r100d.h, radeon_reg.h, radeon_legacy_crtc.c,
  radeon_legacy_encoders.c, radeon_legacy_tv.c, radeon_i2c.c, radeon_cursor.c, radeon_display.c, radeon_combios.c,
  radeon_clocks.c), and the radeonfb driver, drivers/video/fbdev/aty.
  https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/radeon?h=v6.12
- NetBSD radeonfb, sys/dev/pci/radeonfb.c. https://github.com/NetBSD/src/blob/trunk/sys/dev/pci/radeonfb.c
- radeontool register dumps of an RV100 (QY, AGP) under VESA, X and DRI.
  https://bugs.launchpad.net/ubuntu/+source/xserver-xorg-video-ati/+bug/272991
- ATI drivers traced on the emulator: Catalyst 6.2 under Windows 98 on the Radeon 7000 PCI; ATI 4.13.7189 under
  Windows 98 on the Radeon 7200 AGP (DirectDraw overlay probe); XP SP3 in-box ati2mtag 6.14.10.6462 and Catalyst
  6.11; the Radeon 7000 PCI (113-85534-101) and Radeon 7200 (113-70702-100) video BIOSes, at POST and under DOS
  VBE programs (X-VESA 1.0.3, Quake 1.06, PC Player), and disassembled; Debian 6.0 with KMS and xf86-video-ati
  6.13.1 on the Radeon 7000.
- The 86Box model: `src/video/ati/vid_ati_radeon_display.c`, `vid_ati_radeon_ov0.c`, `vid_ati_radeon_clock.c`,
  `vid_ati_radeon_gpio.c`, `vid_ati_radeon_i2c.c`, `vid_ati_radeon_irq.c`, and the shared `vid_ati_ov0.c`,
  `vid_ati_subpic.c`, `vid_ati_crtc.c`, `vid_ati_cursor.c`, `vid_ati_palette.c`, `vid_ati_vga.c`, `vid_ati_clock.c`,
  `vid_ati_i2c_master.c`. The shared OV0 scaler, subpicture, CRTC timing, cursor, palette and I2C master blocks are
  ported from skiretic's Rage 128 code.
