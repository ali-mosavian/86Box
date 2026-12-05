# ATI Rage Pro family

The Rage Pro (GB, GD, GP), Rage LT Pro and Rage XL share the Mach64 code
in `src/video/ati`. Each chip definition states what the chip has. This
page records where the family differs from the earlier Mach64 chips and
what ATI's drivers rely on.

## Clocks

Every Pro has the extended VPLL (PLL 19h-1Ch). With EXT_VPLL_EN (19h bit
2), the pixel clocks take the 10-bit reference and 11-bit feedback
dividers in 1Ah-1Ch, and the feedback is not doubled. ATI's 4.13 Windows 9x
driver sets every mode clock this way. For 640x480 it writes reference 31,
feedback 437 and post divider 8, which gives 25.23 MHz. EXT_VPLL_UPDATE
(1Ch bit 3) reads back clear at once; the driver polls it.

The VGA CRTC's clocks take the extended VPLL only with EXT_VPLL_VGA_EN
(19h bit 3). Without it, a VGA mode's VCLK keeps its own dividers, such as
the VCLK2 the BIOS programs for its 132-column modes.

## Boards

The PCI Rage Pro board defaults to 8 MB, as the AGP board does. A game
at 32 bpp, such as Need for Speed III, needs more than 4 MB.

## Power management

The LT Pro and the XL have POWER_MANAGEMENT (LCD index 8). With
PWR_MGT_ON, STANDBY_NOW (bit 28) or SUSPEND_NOW (bit 29) turns the display
off, and PWR_MGT_STATUS (31:30) reads 1 or 2. Both BIOSes' VBE 4F10h code
sets the bits in LCD_DATA's top byte and waits on the status there.

## Draw engine

SRC_8x8x8_BRUSH tiles an 8 bpp linear source as an 8x8 brush
(RRG-G03300 5-20). The DP_PIX_WIDTH fields take all the 4-bit formats:
7, 8 and 9 as bytes, 11, 12 and 14 as dwords, and 15 as words (XL RRG
5-49). SCALE_3D_CNTL bit 13 is ALPHA_BLEND_SAT. It is not the 3D Rage's
COLOR_OVERRIDE.

With TEX_MAP_AEN set, ALPHA_MOD_MSB (ALPHA_TST_CNTL bit 7) lets the texel
alpha's top bit pick the blend's source alpha: 00h when it is 0, the
interpolated alpha when it is 1 (RRG-G03300 5-18). Setting it together
with TEX_AMASK_AEN is invalid, and the mask then applies alone.

The bus master's FRAME_OFFSET_HOLD (BM_COMMAND bit 30) holds the frame
buffer offset on a copy too, not only on register runs: each dword goes
to, or comes from, the same four bytes (PRG-215R3 8.10.2, RRG-G03300
6-12). The move is shared with the Rage 128 (vid_ati_bm.c).

The I2C engine is the Rage 128's, shared (vid_ati_i2c.c). Bytes go out
from its FIFO's read pointer and come in at its write pointer, as the
Rage 128's Multimedia Registers describe the buffer; no Rage Pro document
gives one. ATI's drivers reset the FIFO before each transfer, so they
see the same either way.

## Triangle states without a measurement

No driver trace or card capture shows these. What the emulator does, and
what it rests on:

- **Dither of RGB332 and ARGB4444** (SCALE_DITHER): the 4x4 Bayer stand-in.
  The card's table was measured for 555 and 565 only. RED_DITHER_MAX holds
  a dithered RGB332 red to 6. RRG-G02700 6-5 says it scales red to 2.75
  bits, for colours 0 to 223, which gives the same largest value.
- **X error diffusion** (DITHER_EN without SCALE_DITHER): not modelled. The
  colour is rounded with ROUND_EN, else truncated.
- **Trapezoids and the scaler**: these reduce by the Pro's rules as well:
  the measured table for 555 and 565, and no diffusion. Trapezoids are the
  3D Rage's DRAW_TRAP, which the Pro keeps. They used to take the 3D Rage's
  Bayer table and its diffusion. A blended channel equal to the destination
  is dithered like any other, as on the Pro's triangles; the 3D Rage keeps
  its bits.
- **TEX_AMASK_AEN with a filter or a composite**: the low bit is that of
  the alpha after both. The guides say only "the low order bit of texture
  map alpha". The alpha test of the texture's alpha sees it unmasked.
- **Destination types with no RGB source in RRG-G03300 table 5-9**: 2
  (pseudo-colour) is written as RGB332 with its low bits dropped, 8 (Y8) as
  luma, and 11 and 14 as 0.
- **YUV textures**: converted as the scaler converts, by DP_CONVERSION_TEMP
  (see "YUV conversion" in [ati-mach64.md](ati-mach64.md)).
- **DP_FRGD_SRC of a colour register** (DP_MONO_SRC 0): the register is
  stored as it is, through the write mask. The alpha test still sees the 3D
  colour's alpha.

## Driver behaviour

What guest software does with the Rage Pro family, by OS and program.
[ati-ragepro-palettes.md](ati-ragepro-palettes.md),
[ati-ragepro-vq.md](ati-ragepro-vq.md) and
[ati-ragelt-display-controls.md](ati-ragelt-display-controls.md) give the
palette, VQ and LT Pro display-control sequences in full.

- **Video BIOSes.**
  - The Rage Pro, XL and LT Pro BIOSes use the DAC comparator (DAC_CNTL bit
    7) to detect a CRT before they set a mode.
  - The Rage Pro BIOS Turbo 3.091 runs VBE 4F15h's DDC with the clock on
    GP_IO pin D and the data on pin C. After it releases the clock, it
    waits for the clock to read high.
  - The Rage Pro "MACH64GB...SDU" BIOSes expect CFG_MEM_TYPE 4 (SDRAM).
    The "SGU" ones, 113-40212-103 and 113-41901-104, expect 5 (SGRAM).
  - The BIOSes check the chip type, not its revision.
- **Windows 9x, ATI 4.13 driver.**
  - It sets every mode clock through the extended VPLL. For 640x480 it
    uses reference 31, feedback 437 and post divider 8, and it polls
    EXT_VPLL_UPDATE.
  - Its VxD, `ati2vxae`, writes MPP_CONFIG and MPP_STROBE_SEQ, reads them
    back, and waits for MPP_BUSY (bit 30) to clear.
- **Windows 2000, ATI Rage Pro driver.**
  - It waits for EXT_VPLL_UPDATE and EXT_V2PLL_UPDATE to clear after it
    writes the dividers.
  - `atidrab` adds half a pixel to Direct3D's vertex coordinates. Checked
    with the alphabox test, which then matches Direct3D's software
    rasteriser pixel for pixel.
- **Windows 9x, `macxw4` 5.30 and `macxdd32` 4.11.**
  - The display driver sets USR_DST_PITCH to 80h at 1024 wide, for
    DP_SET_GUI_ENGINE pitch 0.
  - After a flip, DirectDraw waits on CRTC_VBLANK_BIT2_INT (CRTC_INT_CNTL
    bit 31), not CRTC_VBLANK_INT.
  - The Direct3D HAL waits for 128 free entries in GUI_STAT.
  - The drivers use the bus master as a "virtual FIFO": a ring of
    descriptors in system memory, each pointing at a run of register
    writes. DirectDraw sends its register packets to 7FFFE48h and
    Direct3D to 7FFE48h, so both rely on the chip decoding only bits
    22:11.
  - `macxw4` reads CAPTURE_CONFIG back for the buffer mode and field. It
    probes for a TV encoder at 38h: it sets I2C_CNTL_0 bit 4, resets the
    FIFO with HPTR_RST, pushes 71h with DATA_COUNT 1 and ADDR_COUNT 0,
    writes START alone, then waits on the status nibble.
  - `macxdd32` does MPEG motion compensation on packed YUV surfaces with
    scaler copies, ONE/ONE adds of the error blocks, and DP_MIX 17h
    averages.
  - 16 bpp TEXTURE_TILING textures sit in AGP memory as 4x4 texel tiles
    in Morton order, X first, with x5 XOR y5. 32 bpp textures are wholly
    Morton-ordered, with y4 XOR x5 (de-tiled from 3DMark 99's textures).
  - Every mip-mapped texture has each level straight after the one above.
    Nothing is filled below the smallest level that TEX_SIZE_PITCH 15:12
    names.
- **Windows 98, `ATID3DR3.DLL`** (palettized textures, Forsaken). It
  tiles 8 bpp textures as x0 x1 y0 x2 y1 y2 x3 y3 x4 y4 x5 (y5^x6) x6 y6
  x7 y7. It stages the palette in video memory and loads it with a Y8
  scaler pass. It expects that palette to survive a later texture cache
  flush.
- **ATI3DCIF 4.11.2692.** It sets SETUP_CNTL to 44h (DONT_START_ANY) and
  starts every triangle by writing ONE_OVER_AREA_UC. Its ONE_OVER_AREA is
  rounded either way, not exact (measured on a real card). For VQ textures
  it sets TEX_CNTL bits 21 and 22, clears bit 30, and writes DP_PIX_WIDTH
  31:28 = 2.
- **Linux, X.Org mach64 and the DRI driver** (source).
  - They draw a quad's second half by rewriting vertex 1 and writing
    ONE_OVER_AREA again.
  - The DRI driver sends its 16.1 depth shifted left by 15 into VERTEX_n_Z.
    It waits on FIFO_STAT for "slots <= 0x8000 >> entries".
- **Need for Speed III** needs more than 4 MB of video memory at 32 bpp.

### Rage XL

- **BIOS 113-72301-101.**
  - Its mode set writes CR12 and reads it back through CRTC_V_TOTAL_DISP
    23:16, to confirm a working VGA before it turns CRTC_EXT_DISP_EN off.
    On a mismatch it sets SCRATCH_REG1 bit 18, which stays set for the
    next mode set (disassembly, 16A6h and 15E8h). The LT Pro BIOS makes
    the same check.
  - It leaves the sequencer map mask at 3 in its accelerator modes.
  - After POST it leaves itself as a 32K image in shadow RAM.
- **Windows 2000, `atimpab.sys`.** Before each mode set through the BIOS,
  it tests a few bytes of VGA memory one at a time. If the test fails, mode
  sets fail for good.
- **Windows 98, `atimcrae.dll`** (motion compensation HAL, ATIi9xae
  package, 09/18/2000; reverse engineered).
  - Its command player writes each triplet's RUN to block 1 +380h and both
    LEVELs to +384h.
  - It ends a block with FFFFFFFFh at +380h, writes 40h to +3BCh, and
    waits for the engine to go idle.
  - Its reconstruction sets ALPHA_TST_CNTL 8000h (IDCT_EN), SCALE_3D_CNTL
    98A40h and DP_PIX_WIDTH 80080888h. It adds the residual through scaler
    blits of the reference planes.
  - The native MCAM stream uses the combined scaler aliases (E0 to E4),
    sets IDCT_CONTROL to 420h for intra macroblocks, and queues their Y, U
    and V rectangles before the six coefficient blocks.
- **ATI DVD Player 6.2 and `CINMST32`.**
  - The player pads the last triplet's RUN word with 3Fh, and ends a block
    with an IDCT_FLAGS 00 packet.
  - `ATIMIAAE` maps the IDCT authentication status and data to MM 1_E2 and
    1_E3.
  - `CINMST32` 2.0.36.6152 computes the challenge responses and the key
    with the Rage 128 decoder's code. Once authenticated, it scrambles only
    the IDCT_RUNS word.
  - Planar YUV12 overlays have separate chroma addresses,
    SCALER_BUF0_OFFSET_U and _V.

### LT Pro

- **BIOS 113-55702-100.**
  - It programs the VGA's 25.175 and 28.322 MHz as feedback 218 and 246
    over reference 64, which only the 29.498928 MHz crystal gives.
  - VBE 4F15h runs DDC on LT_GIO, with GPIO_15 as the clock and GPIO_16 as
    the data, the reverse of the XL.
  - The full 64K flash image does a one-shot power-on set-up that the
    shadow dump has already dropped.
  - VBE 4F04h saves and restores both CRTCs' registers, OVR_CLR among
    them, the second CRTC's through CRTC_RW_SELECT.
- **Windows 98 SE, ATI J5.30.1-B02** (4.13.1.2655). The Display
  Properties ATI pages alternate CI8 palette-cache uploads with
  scaler-expanded GDI bitmaps. They write the SCALE_OFF_ACC alias (block 0
  388h) to set the next source and restart both scaler accumulators.

### Driver bugs

- `atimcrae.dll`'s bus-master triplet header, A00001E0h, gives
  GUIREG_COUNTER 0 for one triplet, where the register guide's encoding
  gives 3T-1 = 2.
- `CINMST32`'s native XL stream can leave a preallocated triplet header,
  C00001EF (not a legal RUNS word), before its IDCT_CONTROL packet. It can
  also end in a malformed tail that needs A00201E0 to resynchronise.
- `ATIMIAAE` sends its authentication register packets with
  BUS_MASTER_OP 1 (system to frame buffer) instead of 3 (register). It
  relies on frame-buffer copies into the register window acting as
  register writes.
- `macxw4` 5.30 waits on the I2C status with no timeout.
- J5.30's display pages rely on SCALE_OFF_ACC side effects that the
  register guide does not describe.
- `atimpab.sys` relies on byte writes reaching video memory in linear mode
  with map mask 3.

References: the [3D RAGE LT PRO Register Reference Guide (RRG-G03300),
1998](https://www.bitsavers.org/components/ati/RAGE_PRO/RRG-G03300_Rev2.01x_3D_RAGE_LT_PRO_Register_Reference_Guide_199804.pdf)
and the [RAGE PRO and Derivatives Programmer's Guide (PRG-215R3),
2000](https://www.bitsavers.org/components/ati/RAGE_PRO/PRG-215R3-00-10_RAGE_PRO_and_Derivatives_Programmers_Guide_Rev_1.0_200003.pdf).
