# ATI Mach64 GX, CT, VT and VT3

The Mach64 chips before the 3D Rage share the code in `src/video/ati` with
the Rage family. Each chip definition states what the chip has. This page
records where the earlier chips differ and the evidence for it.

## VT3 (264VT3, a VT-B)

- Like the GT-B, it has the 4K auxiliary register aperture at PCI BAR2:
  block 1 at the start and block 0 at 400h. The X driver
  (xf86-video-mach64) sets BUS_APER_REG_DIS on the 264VTB and later. It
  then reads the registers from BAR2 alone, and gives up on the card when
  BAR2 does not answer. From the VT-B on, BUS_APER_REG_DIS (BUS_CNTL bit
  4) takes the register blocks out of the linear aperture, and their 2K
  there is memory again (RRG-G03300 2-13).
- At power-on it loads the VT's PLL register defaults (VT RRG B-2, B-3).
- It has the VT-B draw engine additions: DST_X_Y, DST_WIDTH_HEIGHT,
  DP_FRGD_CLR_MIX, DP_FRGD_BKGD_CLR, SRC_8x8x8_BRUSH and
  DP_SET_GUI_ENGINE.

## VGA disable

From the CT on, CFG_VGA_DIS (CONFIG_CNTL bit 19) turns the VGA off: its
ports and memory window stop answering, and the class code (PCI 0Ah and
CONFIG_CHIP_ID 23:16) reads 80h (RRG-G02700 4-16, 4-17). The small
apertures stay. A BIOS sets the bit to make its card a secondary one.

## VGA sleep

From the VT on, every chip has GENENA (46E8h) and GENVS (102h). PCI 40h
bit 3 turns off the decoding of GENENA (RRG-G02700 7-4 and 10-24). The VGA
decodes its ports and memory window only while GENENA bit 3 and GENVS bit
0 are both set. GENVS takes writes only while GENENA bit 4 is set
(10-22, 10-24). The two ports stay decoded, so that software can wake the
VGA. At
power-up, PCI 40h has bit 2 set, block I/O, as the boards' strap sets
it. The GX and CT have no GENENA or GENVS.

## Integrated VGA and DAC

From the CT on, the sequencer index at 3C4h is 3 bits wide (RRG-G02700
10-25). The DAC state at 3C7h reads bit 0 alone: 1 after a write to 3C7h,
0 after one to 3C8h (10-29).

The card handles GDC 6 itself, for its memory map. A change of bit 0,
graphics or alphanumeric, recalculates the timings, as the VGA core does,
so the renderer follows it.

## CRTC

From the CT on, the VGA shares the accelerator's CRTC. CRTC_ENABLE
(CRTC_GEN_CNTL bit 25) defaults to 0, which holds the CRTC in reset: no
picture, CRTC_CRNT_VLINE at 0, and no blank or line status or interrupts
(RRG-G02700 4-27). The video BIOS sets it before it shows anything. The
GX's VGA has a CRTC of its own and runs regardless.

CRTC_VLINE_INT latches as the CRTC_VLINE line starts, line 0 included, on
every chip. svga starts a frame's first line with its line count still at
vtotal, and the card takes that count as line 0.

The VGA's vertical retrace interrupt reaches the card's interrupt line on
every chip: INTA on PCI, the jumpered IRQ on ISA and VLB. CR11 bit 4 clear
holds it clear, CR11 bit 5 disables it, and GENS0 bit 7 shows it pending
(RRG-G02700 10-13, 10-27).

The picture goes off while CRTC_HSYNC_DIS or CRTC_VSYNC_DIS stops a sync,
and from the CT on while DAC_PDWN (DAC_CNTL bit 15) powers the internal DAC
down (RRG-G02700 4-34). This holds in VGA modes too.

From the CT on, a VGA mode's dot clock is the PLL's VCLK that GENMO bits
3:2 select (RRG-G02700 4-38). The BIOS's 132-column modes program VCLK2
for it. Until the BIOS sets up the PLL, VCLK_SRC_SEL picks the bus clock.

From the VT on, 15 and 16 bpp pixels go through the palette, each
component through its own channel: red through red, blue through blue.
VBE 4F09h loads the channels apart.

A line of the accelerator CRTC is CRTC_PITCH units of 8 pixels. At 4 bpp
a unit is 4 bytes, so an odd pitch is a whole number of dwords but not of
qwords; the line and its start are counted in bytes there. Interlace at
4 bpp is not modelled.

## GP_IO

From the VT on, GP_IO (block 0, 1Eh) also answers at sparse I/O select 1Eh,
which is 7AECh at the 2ECh base (RRG-G02700 4-4).

## DDC

The CT, VT and 3D Rage drive and read the DDC lines through DAC_CNTL bits
24-29. The GX has no DDC there, and a write to those bits leaves the bus
alone. The VT3's DDC is on GP_IO instead, and from the 3D Rage II on it is
on GP_IO or LT_GIO: DAC_CNTL keeps those bits as written.

## Draw engine

On every chip, a write to any draw engine register other than HOST_DATA
ends a draw that is still waiting for host data. The manual says the draw
"will panic and complete the draw operation with a garbage color"
(RRG-G02700 4-80). Here the rest is drawn from zero host data, and
BUS_HOST_ERR_INT (BUS_CNTL bit 23) sets. A 1 written to that bit, or to the
FIFO error bit 21, acknowledges it, and a 0 leaves it (RRG-G02700 4-8).

### Drawing

The 2D engine draws through gfx3d's blits. An operation's registers make one
blit:
- the destination and clip, with MEM_BNDRY as exclude rectangles;
- the mono bit and the source and mix of each of its values;
- the pattern, CLR_CMP, the write mask and mix 17h's pieces;
- the polygon boundary and packed 24 bpp.

The engine's walk gives the rectangles: a piece of a row up to where its
source wraps, a block of whole rows, or a pixel of a line. Host data is
staged by rows, drawn when the staging fills or the operation ends. A mono
bit that is always set, or that picks between two colours under one mix,
becomes the blit's own source, so fills, copies and text take gfx3d's fast
paths. A line of a fixed source without a polygon outline is one gfx3d line.

Drawing the old pixel code and the blits from the same 20,000 random
register states (about 9,000 drew) leaves these differences:
- DST_24_ROT_EN on a destination wider than 8 bpp draws unrotated. Packed 24
  bpp is defined only at 8 bpp.
- A polygon fill whose source column wraps within a row restarts its fill at
  the wrap.
- Host colour in one value's source and the blit source in the other's both
  read the foreground's. The VT-B's 8x8x8 brush in one and a colour pattern
  in the other both read the brush.
- MEM_BNDRY over a destination that wraps past the end of memory guards only
  the rows that lie below it unwrapped.

## Overlay

The overlay takes its window from OVERLAY_Y_X_START and _END at the
vertical sync. On the VT2 (VT-A4), writing either register with bit 31,
OVERLAY_Y_X_LOCK, set holds the window it has. Writing either with the
bit clear lets the next sync take the new pair (RRG-G02700 5-6).

The overlay and the hardware cursor are composed onto each display line by
gfx3d (gfx3d_compose_overlay, _cursor), and so are the lines of a 4 bpp
mode: gfx3d_compose_frame reads them as I4, two pixels a byte, the high
nibble first unless CRTC_BYTE_PIX_ORDER (CRTC_GEN_CNTL 11) is set,
through the palette under DAC_MASK. The overlay:
- reads its source at 4.12 steps held at the last pixel and line;
- blends YUV with a five-bit multiplier, lines first, U and V at half the
  step, a 50-50 blend where the next sample is two or more on;
- holds each step for ECP_DIV's 2 or 4 pixels;
- widens a 15 or 16-bit source by SCALE_PIX_EXPAND (OVERLAY_SCALE_CNTL
  bit 0, RRG-G02700 5-8): set, "dynamic range correct", each channel's top
  bits repeated below it; clear, zero low bits. Before, it always repeated;
- keys the frame buffer's pixel as stored and the scaled pixel, mixed by
  OVERLAY_CMP_MIX's 16 functions (the GT-B's bit 8). The GT-B's video key
  compares the source's own bits, whichever way it widens.

Source types:
- YUV9 and YUV12 are planar from the Rage Pro on (PRG-215R3 8.6), their U
  and V planes at SCALER_BUF0_OFFSET_U and _V.
- On the VT and the 3D Rage those types come through the host aperture's
  planar-to-packed conversion (HOST_MEM_MODE, RRG-G02700 5-16), which is
  not modelled, and show nothing.
- Before, YUV12 was read as a packed layout no guide gives, YUV9 and the
  unknown types drew magenta, and the frame buffer key could read past
  video memory.

## YUV conversion

The overlay, the engine's scaler and the Rage Pro's textures convert YUV by
PRG-215R3 8-7 (CCIR-601). At 9300 K:

- R = 9Y/8 + 25V/16 - 218
- G = 9Y/8 - 13V/16 - 25U/64 + 136
- B = 9Y/8 + 2U - 274

With the overlay's SCALE_Y2R_TEMP (OVERLAY_SCALE_CNTL bit 1) or the
engine's DP_CONVERSION_TEMP (DP_PIX_WIDTH bit 25) clear, red is
R = 9Y/8 + 25V/8 - 418, at 6500 K. Set, all three are at 9300 K
(RRG-G02700 5-8 says 9800 K). Both reset to 0.

What no guide or capture settles:

- How the chip rounds. The emulator works in 64ths and rounds down.
- The 6500 K red has twice the V gain of the 9300 K one; a grey is the same
  under both. No capture of a real card confirms it.
- The guide wants Y in 16-235 and U and V in 16-240 "for optimal
  results". The emulator does not clamp them.
- An RGB source into a YUV 422 destination, which RRG-G03300 table 5-9
  does not list, is converted by full-range BT.601. AYUV goes into YUV 422
  unconverted, each pixel with its own U or V.
- SCALE_SIGNED_UV and SCALE_GAMMA_SEL (OVERLAY_SCALE_CNTL bits 4 and 6:5)
  and SCALE_Y2R_DIS (SCALER_TEST bit 1) are not modelled.

## Driver behaviour

What guest software does with these chips, by OS and program. It comes from
traces, disassembly or the driver's source, as each entry says. The 3D Rage
and Rage II drivers are in [ati-rage.md](ati-rage.md), and the Rage Pro
family's in [ati-ragepro.md](ati-ragepro.md).

- **GX video BIOSes.**
  - The ISA BIOS sets ATI20 bits 6:5 to 40h, then 60h, around its DAC
    set-up. This picks the 68860's RS3:2 through the VGA ports
    (disassembly, C000:5B00).
  - Every GX BIOS writes the default extended-register address, 1CEh
    offset 2, through GDC 50h/51h.
  - A mode's memory need comes from the VRAM or DRAM column of the mode
    table, chosen by CFG_MEM_TYPE.
  - The VLB BIOS 113-26900-103 clears video memory through the small VGA
    apertures before the CRTC is in accelerator mode (0BDFh).
  - The BIOS kit's clock table 2 puts the VGA clocks at clock-chip entries
    0 and 1.
- **VT BIOS 113-34004-104** (disassembly).
  - It reads CFG_MEM_AP_LOC as CONFIG_CNTL bits 13:4 times 4 MB
    (C000:4D49).
  - Its VESA window call pages 64K of the planar modes as bank × 8 and
    bank × 8 + 4, and with VGA_ATI_LINEAR as bank × 2 and bank × 2 + 1
    (C000:467C, C000:463B).
- **Video BIOSes from the CT on.** They set CRTC_ENABLE before they show
  anything. Their 132-column modes program VCLK2 and select it through
  GENMO bits 3:2.
- **A second card's BIOS** sets BUS_ROM_DIS (BUS_CNTL bit 12) to move its
  ROM out of the first card's way.
- **DOS, ATI INSTALL** (mach64 driver CD, release 435). On a GX it writes
  an EEPROM image in the 88800CX layout: write count 0, checksum 0BEh in
  word 1, table revision 2 in word 3, word 9 = 0040h, and no aperture,
  monitor or CRT table chosen. The VLB and PCI cards get the same image
  (read from the files INSTALL wrote).
- **DOS, ATI M64DIAG.**
  - Its register tests hold a width table for each revision: VT-A3 at image
    offset 641BCh, VT-A4 at 64330h. The A4's has OVERLAY_Y_X_LOCK.
  - It looks for PCI class 03h/00h, or subclass 80h with the VGA off.
  - It switches GDC 6 between the 128K and 64K windows around each access
    to the registers at B000:FC00.
  - On ISA it reads every engine register a byte at a time.
  - Like INSTALL, it calls an erased EEPROM invalid and reads its aperture
    location as 4095 MB.
- **Windows 98, ATIM64 mini-VDD (VT).** While installing the card it
  reads the registers at the top of the big-endian aperture, and polls a
  status bit there.
- **Windows NT 4.0, ATI miniport.** In packed 24 bpp with mono host data,
  it sends 32 bits of HOST_DATA for a 96-byte-wide glyph row, then waits
  for the engine.
- **Linux, X.Org xf86-video-mach64** (source).
  - From the 264VTB on, it sets BUS_APER_REG_DIS and reaches the registers
    through BAR2 alone. It gives up on the card when BAR2 does not answer.
  - It programs PLL 0Bh bits 7:4 (VCLK0-3_XDIV) the same way as XFree86
    3.3.6 and Haiku do.
  - Drivers multiply OVERLAY_SCALE_INC's horizontal step by the ECP_DIV
    scaler clock divider.
  - Its Xv overlay writes OVERLAY_SCALE_CNTL as SCALE_PIX_EXPAND,
    OVERLAY_EN and SCALE_EN, so the overlay's red is at 6500 K, with
    unsigned U and V and no gamma. Nothing in it sets DP_CONVERSION_TEMP.

### Driver bugs

- The ATIM64 mini-VDD's status poll has no timeout. Where that window
  reads as memory, installation hangs.
- The GX BIOS's VESA window call keeps ATI32 bit 0, which the VGA Register
  Guide says must be zero.

## Developer switches

| Variable | Values | Effect |
|---|---|---|
| `MACH64_GFX3D` | unset, `1`, a backend name | The backend gfx3d draws the Rage Pro's triangles on: software, unset or `1`, else the one named. |
| `MACH64_JIT` | `0`, `1`, `verify` | Overrides the 3D boards' "recompiler" option, which compiles gfx3d's software spans. `verify` draws every compiled row with the interpreter too and keeps its bytes; it draws on one thread. |

## Before the VT-B

The GX, CT, VT and VT2 have no DP_SET_GUI_ENGINE and no BAR2 (RRG-G02700),
so they ignore a write to either.

Hardware reference: [ATI-264VT and 3D RAGE Register Reference Guide, 1996](https://www.bitsavers.org/components/ati/RRG-G02700_mach64_Register_Reference_Guide_ATI-264VT_and_3D_RAGE_1996.pdf).
