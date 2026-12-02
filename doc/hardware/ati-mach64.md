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

## VGA sleep

From the VT on, every chip has GENENA (46E8h) and GENVS (102h). PCI 40h
bit 3 turns off the decoding of GENENA (RRG-G02700 7-4 and 10-24). At
power-up, PCI 40h has bit 2 set, block I/O, as the boards' strap sets
it. The GX and CT have no GENENA or GENVS.

## Integrated VGA and DAC

From the CT on, the sequencer index at 3C4h is 3 bits wide (RRG-G02700
10-25). The DAC state at 3C7h reads bit 0 alone: 1 after a write to 3C7h,
0 after one to 3C8h (10-29).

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

## GP_IO

From the VT on, GP_IO (block 0, 1Eh) also answers at sparse I/O select 1Eh,
which is 7AECh at the 2ECh base (RRG-G02700 4-4).

## DDC

The CT, VT and 3D Rage drive the DDC lines from DAC_CNTL bits 24-29. The
GX has no DDC there, and a write to those bits leaves the bus alone. The
VT3's DDC is on GP_IO instead.

## Draw engine

On every chip, a write to any draw engine register other than HOST_DATA
ends a draw that is still waiting for host data. The manual says the draw
"will panic and complete the draw operation with a garbage color"
(RRG-G02700 4-80). Here the rest is drawn from zero host data, and
BUS_HOST_ERR_INT (BUS_CNTL bit 23) sets. A 1 written to that bit, or to the
FIFO error bit 21, acknowledges it, and a 0 leaves it (RRG-G02700 4-8).

## Overlay

The overlay takes its window from OVERLAY_Y_X_START and _END at the
vertical sync. On the VT2 (VT-A4), writing either register with bit 31,
OVERLAY_Y_X_LOCK, set holds the window it has. Writing either with the
bit clear lets the next sync take the new pair (RRG-G02700 5-6).

## Before the VT-B

The GX, CT, VT and VT2 have no DP_SET_GUI_ENGINE and no BAR2 (RRG-G02700),
so they ignore a write to either.

Hardware reference: [ATI-264VT and 3D RAGE Register Reference Guide, 1996](https://www.bitsavers.org/components/ati/RRG-G02700_mach64_Register_Reference_Guide_ATI-264VT_and_3D_RAGE_1996.pdf).
