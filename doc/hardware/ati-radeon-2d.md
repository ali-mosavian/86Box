# ATI Radeon R100 2D engine

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · 2D · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) ·
[Drivers](ati-radeon-drivers.md) · [Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

The 2D engine fills rectangles, copies them, expands one-bit bitmaps to colour, draws lines and writes pixels the host
supplies. It is the Rage 128's GUI engine with four R100 changes: surfaces are byte addresses and byte pitches, the
default surface and scissor are taken when an operation runs, the scissor's right and bottom edges are exclusive, and an
8 bpp source can go through a colour lookup table. A driver programs it with MMIO register writes, with type-0 packets
that write the same registers, or with the 2D type-3 packets described here. Every surface is a memory-controller (MC)
address, so the engine reaches video memory and AGP or PCI GART memory alike. The [CP chapter](ati-radeon-cp.md)
covers packet headers, the ring and indirect buffers, WAIT_UNTIL, ISYNC_CNTL and RBBM_STATUS. The [bus and memory
chapter](ati-radeon-bus.md) covers MC_FB_LOCATION, the GART, the macro and micro tile layouts and the SURFACEn
apertures. The [3D chapter](ati-radeon-3d.md) covers the 3D pipe's own scissors, and the [display
chapter](ati-radeon-display.md) covers scanout of a 2D surface. No source separates the R100 (Radeon 7200) from the
RV100 (Radeon 7000) in this block; a fact marked RV200 holds from the Radeon 7500 on. The Rage 128 differences are
listed [below](#rage-128-differences). Citations are short forms of the documents in [Sources](#sources): "M6 RRG" is
ATI's Mobility M6 register guide, "R128 RRG" and "R128 SDK" the Rage 128 guides, "DDX" xf86-video-ati 6.13.1 unless a
version is given, and "model" the 86Box sources listed under [Verify](#verify).

For a first driver, set DEFAULT_PITCH_OFFSET and DEFAULT_SC_BOTTOM_RIGHT once, then send solid fills (PAINT_MULTI)
and copies (BITBLT_MULTI) with GMC bits 0 to 3 clear, as Catalyst does. Add host data, mono expansion and colour keys
after that works.

## Concepts

### Programming model

| Term | Meaning |
| --- | --- |
| GMC | DP_GUI_MASTER_CNTL. It describes an operation: datatypes, brush, ROP3, source, and which surface and scissor to use. A write copies its datatype fields to DP_DATATYPE and its ROP3 and source fields to DP_MIX (M6 RRG pp. 2-93 to 2-95, "mirror of" each field). |
| Register operation | The driver writes the GMC, colours, surfaces, scissor and position, then a size register. That write starts the operation (a trigger). |
| Packet operation | One type-3 packet carries the GMC, the setup dwords it asks for, brush data and geometry. The forms 11h to 1Ch carry no GMC and draw with the state already latched. |
| Host data | Source pixels the CPU or the CP supplies: HOST_DATA0 to HOST_DATA7 and HOST_DATA_LAST, or a packet's data block. |
| Surface | An MC address, a pitch in bytes and a tiling. |
| Defaults | DEFAULT_PITCH_OFFSET and DEFAULT_SC_BOTTOM_RIGHT, used for each GMC control bit 0 to 3 that is clear. |

The M6 RRG lists the 2D "trigger registers" that ISYNC_CNTL's ISYNC_TRIG2D_IDLE3D holds back while the 3D engine is
busy: DST_WIDTH_HEIGHT, DST_HEIGHT_WIDTH, DST_HEIGHT_WIDTH_8, DST_WIDTH_X, DST_WIDTH_X_INCY, DP_GUI_MASTER_CNTL,
DP_DATATYPE, DP_WRITE_MSK, DP_MIX, CLR_CMP_CNTL, RB2D_WRITEBACK_DATA_LO, RB2D_WRITEBACK_DATA_HI, RB2D_WRITEBACK_ADDR and
RB2D_DSTCACHE_CTLSTAT (M6 RRG p. 2-80). Of these, the size registers start a drawing; so do DST_HEIGHT_Y, DST_LINE_END
and DST_BRES_LNTH (tables below).

### Surfaces

A surface has two register forms. The separate form holds the full byte values; the packed form, which is what drivers
write, holds what its fields can. Writing the packed form sets the separate registers; reading it packs them (model;
ati-tests reads DEFAULT_PITCH_OFFSET FFFFFFFFh back unchanged).

| Form | Offset | Pitch | Tiling | Source |
| --- | --- | --- | --- | --- |
| Separate, destination | DST_OFFSET [31:4], bits 3:0 read 0 | DST_PITCH [13:4] bytes, bits 3:0 read 0 | DST_TILE [1:0], or DP_CNTL [4:3] | M6 RRG pp. 2-89, 2-119; ati-tests (11h reads 10h, 22h reads 20h); 7189 trace |
| Separate, source | SRC_OFFSET [31:4] | SRC_PITCH [13:4] bytes | SRC_TILE [0] | M6 RRG pp. 2-111, 2-120 |
| Packed, destination and default | [21:0] = offset >> 10 | [29:22] = pitch / 64 | [31:30] | M6 RRG p. 2-91 |
| Packed, source | [21:0] = offset >> 10 | [29:22] = pitch / 64 | [30] macro only | M6 RRG p. 2-91 |

Tiling values: 0 linear, 1 macro tiled, 2 micro tiled, 3 macro and micro tiled; 2 and 3 are for destinations only (M6
RRG p. 2-91). The Linux KMS checker rejects a micro-tiled blit source (Linux 6.12 r100.c). A macro tile is 256 bytes by
8 lines and a micro tile 16 bytes by 2 lines; tiling 3 puts micro tiles in macro tiles of 128 bytes by 16 lines, as
Catalyst 6.2 uploads Quake III's textures (trace). The [3D chapter](ati-radeon-3d.md#colour-buffer-tiling) gives the
address layouts.

Worked example (model test, `twod_tests`): DST_PITCH_OFFSET C1390010h reads back as DST_OFFSET E4004000h (390010h <<
10), DST_PITCH 256 (04h × 64) and DST_TILE 3. After DST_OFFSET E00003FFh, DST_PITCH FFFFh and DST_TILE 1 it reads
7FF80000h: offset bits 9:0 and pitch bits 5:0 do not fit.

The M6 RRG prose gives the separate offsets in 1 KB units and the pitches in 64-byte units, but each register's note
says only bits 3:0 are hardwired to zero (M6 RRG pp. 2-89, 2-111). ATI's drivers follow the note: ATI 4.13.7189 on the
7200 uploads mip levels at DST_PITCH 10h and 20h and at DST_OFFSET steps of 32 bytes, and Catalyst 6.2 on the 7000
writes DST_OFFSET at 32-byte steps too. ati-tests on real R100 and RV100 boards reads 11h back as 10h.

**Defaults are taken when the operation runs.** With a GMC control bit clear, the operation uses the default at that
moment; the GMC write itself changes no surface or scissor register (ati-tests clipping.c and pitch_offset_cntl.c on
hardware; the QEMU r100 CP thread; Catalyst 6.2 relies on it). A register operation that follows a GMC write with bit 1
clear therefore draws into whatever DEFAULT_PITCH_OFFSET holds when the trigger is written (model test `twod_tests`).

A surface inside MC_FB_LOCATION's window is in video memory. Catalyst 6.2 also blits between GART pages and the desktop
(BITBLT_MULTI, GMC 72CC32F3h), so the engine reads and writes surfaces outside video memory through the MC (Catalyst
6.2 trace). A tiled surface there keeps its tiling: the tiling is the surface's and its offset an MC address (M6 RRG
p. 2-91; model test `gart_tiled_tests`).

### Coordinates

Every coordinate is a 14-bit two's-complement field, −8192 to 8191; widths and heights are 14-bit unsigned (M6 RRG pp.
2-90, 2-92, 2-109). Packed registers come in two orders:

| Order | Low field [13:0] | High field [29:16] | Registers |
| --- | --- | --- | --- |
| _Y_X | x | y | SRC_Y_X, DST_Y_X, SC_TOP_LEFT, SC_BOTTOM_RIGHT, SRC_SC_BOTTOM_RIGHT, DEFAULT_SC_BOTTOM_RIGHT |
| _X_Y | y | x | SRC_X_Y, DST_X_Y |
| HEIGHT_WIDTH | width | height | DST_HEIGHT_WIDTH |
| WIDTH_HEIGHT | height | width | DST_WIDTH_HEIGHT |

Packet geometry uses both orders; each packet table below says which. The DDX writes a negative scissor edge as a
magnitude with a sign bit (RADEONSetClippingRectangle: SC_SIGN_MASK_LO 8000h, SC_SIGN_MASK_HI 80000000h), which
conflicts with the RRG's two's-complement range; see [Open hardware checks](#open-hardware-checks).

### Scissors

| Scissor | Registers | Used when | Rule | Source |
| --- | --- | --- | --- | --- |
| Destination | SC_LEFT, SC_TOP, SC_RIGHT, SC_BOTTOM | GMC[3] set | L ≤ x < R and T ≤ y < B | M6 RRG pp. 2-115, 2-116 |
| Default | (0, 0) and DEFAULT_SC_BOTTOM_RIGHT | GMC[3] clear | 0 ≤ x < right and 0 ≤ y < bottom | M6 RRG p. 2-94; QEMU r100 CP thread |
| Source | SRC_SC_RIGHT, SRC_SC_BOTTOM | GMC[2] set; DEFAULT_SC_BOTTOM_RIGHT when clear | source bound, right and bottom only | M6 RRG p. 2-93 |
| Auxiliary | AUX1 to AUX3 rectangles, AUX_SC_CNTL | each enable bit set | additive (OR) or subtractive (NAND) | DDX 6.9.0 radeon_reg.h; not in the M6 RRG |

The right and bottom edges lie outside the scissor on the R100: Catalyst 6.2 writes DEFAULT_SC_BOTTOM_RIGHT 01E00280h
for its 640x480 desktop, the DDX adds 1 to both in RADEONSetClippingRectangle, and ati-tests host_data.c finds them
exclusive on hardware. Drivers disable clipping with SC_TOP_LEFT 0 and SC_BOTTOM_RIGHT 1FFF1FFFh (DDX
RADEONDisableClipping). In the model a subtractive AUX rectangle cuts its area out of a 2D operation (bounds inclusive)
and an additive one never clips a 2D operation; the source scissor is stored but does not clip.

### Pixel pipeline

For each destination pixel the engine (model, after the R128 RRG datapath):

1. Clips it: the pixel must be inside the scissor and outside every enabled subtractive AUX rectangle.
2. Forms the source: a memory pixel (SRC_SOURCE 2), a host-data pixel (3 or 4), or a mono bit expanded to
   DP_SRC_FRGD_CLR (1) or DP_SRC_BKGD_CLR (0), or skipped where 0 for source datatype 1. Source datatype 5 goes through
   the source CLUT.
3. Forms the pattern from the brush: pattern pixel ((x + brush x) mod w, (y + brush y) mod h), mono bits expanded to
   DP_BRUSH_FRGD_CLR or DP_BRUSH_BKGD_CLR, or skipped where 0 for the odd mono brush types.
4. Combines pattern, source and destination with the ROP3.
5. Runs the colour compare: store, skip, or (source function 7) store the source XOR DP_SRC_FRGD_CLR.
6. Writes under the write mask: dst = (dst & ~DP_WRITE_MASK) | (result & DP_WRITE_MASK), the mask cut to the pixel width.

### Datatypes

DP_DATATYPE [3:0] (GMC [11:8]) gives the destination format; a colour source and a colour brush have the same format.

| Value | Format | Bytes a pixel | Source |
| --- | --- | --- | --- |
| 0, 1 | Reserved (DDX ATI_DATATYPE: VQ, CI4) | — | M6 RRG p. 2-117 |
| 2 | 8 bpp pseudocolour (CI8) | 1 | M6 RRG p. 2-117 |
| 3 | ARGB1555 | 2 | M6 RRG p. 2-117 |
| 4 | RGB565 | 2 | M6 RRG p. 2-117 |
| 5 | RGB888, 24 bpp | 3 | Reserved in the M6 RRG; the DDX's XAA uses it at 24 bpp |
| 6 | ARGB8888 | 4 | M6 RRG p. 2-117 |
| 7 | RGB332 | 1 | DDX radeon_reg.h |
| 8 | Y8 | 1 | DDX radeon_reg.h |
| 9 | RGB8 | 1 | DDX radeon_reg.h |
| 10 | CI16 (DDX ATI_DATATYPE) | model: 1 | DDX radeon_reg.h |
| 11 | VYUY 4:2:2 (model: bytes Y0 U Y1 V) | 2 | DDX radeon_reg.h; model |
| 12 | YVYU 4:2:2 (model: bytes U Y0 V Y1) | 2 | DDX radeon_reg.h; model |
| 13 | Not named by any source | model: 1 | — |
| 14 | AYUV 4:4:4 | 4 | DDX radeon_reg.h |
| 15 | ARGB4444 | 2 | DDX radeon_reg.h |

Source datatypes, DP_DATATYPE [18:16] (GMC [13:12] plus GMC [27] as bit 2; M6 RRG pp. 2-95, 2-117):

| Value | Source | Model |
| --- | --- | --- |
| 0 | Mono, 1 bits to DP_SRC_FRGD_CLR, 0 bits to DP_SRC_BKGD_CLR | drawn |
| 1 | Mono, 1 bits to DP_SRC_FRGD_CLR, 0 bits leave the destination | drawn |
| 2, 4 | Reserved | not drawn |
| 3 | Colour, destination format | drawn |
| 5 | 8 bpp index through the source CLUT | drawn; onto an 8 bpp destination the entry's low byte |
| 6 | 32 bpp through the CLUT | not drawn |
| 7 | "Obuffer", 64 bits in and 32 out | not drawn |

### ROP3

The ROP3 is a Windows ternary raster operation (M6 RRG p. 2-118, DP_MIX). Bit n of the code is the result for pattern
bit p, source bit s and destination bit d with n = 4p + 2s + d, so P = F0h, S = CCh and D = AAh. A code ignores the
destination when ((rop ^ (rop >> 1)) & 55h) == 0 and uses the source when ((rop ^ (rop >> 2)) & 33h) != 0 (model). The
DDX maps the X11 operations to these codes (DDX radeon_accel.c RADEON_ROP):

| X11 | Copy (source) | Fill (pattern) | X11 | Copy | Fill |
| --- | --- | --- | --- | --- | --- |
| GXclear | 00h | 00h | GXequiv | 99h | A5h |
| GXand | 88h | A0h | GXinvert | 55h | 55h |
| GXandReverse | 44h | 50h | GXorReverse | DDh | F5h |
| GXcopy | CCh | F0h | GXcopyInverted | 33h | 0Fh |
| GXandInverted | 22h | 0Ah | GXorInverted | BBh | AFh |
| GXnoop | AAh | AAh | GXnand | 77h | 5Fh |
| GXxor | 66h | 5Ah | GXset | FFh | FFh |
| GXor | EEh | FAh | GXnor | 11h | 05h |

### Brushes

The brush is the pattern operand. GMC [7:4] (DP_DATATYPE [11:8]) selects it. The M6 RRG lists types 0, 1, 6, 7, 10, 13,
14 and 15 and marks the others reserved (M6 RRG p. 2-94); the DDX names 0 to 13 and 15, and the model implements all
of them after the R128 SDK. Mono patterns are one bit a pixel, a byte a row, the leftmost pixel in bit 7 unless
BYTE_PIX_ORDER is set; a 32-pixel row is four such bytes in address order. The 8x8 mono brush is the exception.

On the R100 and RV100 the 8x8 mono brush (types 0 and 1) takes its leftmost pixel from bit 0 with GMC [14] clear,
unlike the M6 RRG's rule for mono data (p. 2-94). ATI's XP 2D driver draws it with GMC [14] clear (GMC templates
520030F0h to 520036F0h) and bit-reverses GDI's rows for chip families 5 to 7, the R100, RV100 and M6, but not for the
R200 (ati2dvag brush realisation; the miniport's family table). The DDX also writes it with GMC [14] clear and tells
XAA the bits are LSB first before the RV200, MSB first from the RV200 on (RADEONAccelInit,
RADEONSetupForMono8x8PatternFill). Neither driver sets GMC [14] for this brush, so with the bit set the model keeps
bit 0, as the M6 RRG gives it.

| Type | Pattern | Held in | Packet brush data | Source |
| --- | --- | --- | --- | --- |
| 0 | 8x8 mono, 0 bits background | BRUSH_DATA0 rows 0-3, BRUSH_DATA1 rows 4-7, byte n = row n | DP_BRUSH_BKGD_CLR, DP_BRUSH_FRGD_CLR, 2 pattern dwords | M6 RRG; DDX accelfuncs |
| 1 | 8x8 mono, 0 bits leave the destination | same | DP_BRUSH_FRGD_CLR, 2 dwords | M6 RRG |
| 2, 3 | 8x1 mono (fg/bg, fg/leave) | low byte of BRUSH_DATA0 | [BKGD], FRGD, 1 dword | DDX; R128 SDK |
| 4, 5 | 1x8 mono | BRUSH_DATA0 | [BKGD], FRGD, 1 dword | DDX; R128 SDK |
| 6, 7 | 32x1 mono, for lines | BRUSH_DATA0 | [BKGD], FRGD, 1 dword | M6 RRG |
| 8, 9 | 32x32 mono | BRUSH_DATA0-31 | [BKGD], FRGD, 32 dwords | DDX; R128 SDK |
| 10 | 8x8 colour, destination format | BRUSH_DATA0 on, 64 pixels packed; at 24 bpp one pixel in the low 3 bytes of each of 64 dwords | 16 × bytes-a-pixel dwords (64 at 24 bpp) | M6 RRG; model |
| 11, 12 | 8x1 and 1x8 colour | 8 pixels packed | 2 × bytes-a-pixel dwords | DDX; R128 SDK |
| 13 | Solid DP_BRUSH_FRGD_CLR | — | FRGD | M6 RRG |
| 14 | Solid DP_BRUSH_FRGD_CLR, for lines | — | FRGD, as 13 | M6 RRG; R5xx Acceleration 6.2.2 |
| 15 | None (DDX BRUSH_NONE); the M6 RRG says solid foreground | — | none | M6 RRG; DDX |

"[BKGD]" is present for the even (background) types only. BRUSH_Y_X sets the pattern origin, added to the screen
coordinate before the modulo. The DDX writes BRUSH_Y_X = pattern y << 8 | pattern x for its 8x8 fills (DDX
radeon_accelfuncs.c). ATI's XP 2D driver sends 8 − (origin & 7) in each field, through GMC [31], so the brush's pixel
(0, 0) lands on GDI's origin only if the field is added; 0808h then acts as 0 (XP 2D sub_1BF50, sub_114B0; test
`brush_origin_tests`).

### Host data

| Property | Behaviour | Source |
| --- | --- | --- |
| Entry | Dwords written to HOST_DATA0 to HOST_DATA7 or HOST_DATA_LAST feed one stream. The DDX writes bursts of up to 8 at consecutive addresses, the last ending at HOST_DATA_LAST; MorphOS writes every dword to HOST_DATA0 and the operation still completes. | DDX radeon_accelfuncs.c; ati-tests host_data.c |
| End | HOST_DATA_LAST marks the last dword. The M6 RRG calls it a mirror of HOST_DATA0 kept "for R128 compatibility". | M6 RRG p. 2-122 |
| Mono, SRC_SOURCE 3 | W bits a row, rows back to back, no padding to a byte or a dword. | ati-tests host_data.c ("bit-packed"); M6 RRG p. 2-118 ("linear trajectory") |
| Mono, SRC_SOURCE 4 | Each row starts on a byte. | M6 RRG p. 2-118 ("byte-aligned") |
| Bit order | Bit 7 of each byte is the leftmost pixel; BYTE_PIX_ORDER (GMC [14]) makes it bit 0. Bytes in address order. | M6 RRG p. 2-117 |
| Colour | W source pixels a row, rows back to back. | model; DDX radeon_accel.c |
| Clipping | Pixels outside the scissor are consumed and not written. The DDX pads mono widths to 32 pixels and colour rows to a dword, and trims the excess with the scissor. | DDX radeon_accelfuncs.c, radeon_accel.c |
| Buffer | A ring of eight dwords: dword i of an operation goes to slot i mod 8. A new operation starts again at slot 0 and keeps the slots; an early HOST_DATA_LAST completes the operation from the slots in turn, wrapping; writes outside an operation are ignored. Fixture rows: AAh to EEh ended at dword 5 of 12 give AA BB CC DD EE 00 00 00 AA BB CC DD; then one dword, 55h, gives 55 BB CC DD EE 00 00 00 55 BB CC DD. | ati-tests host_data.c (a disabled test with its hardware fixture, host_data_256_bit_buffer); model test `hostdata_ring_tests` |
| Direction | Under DST_Y_DIR 0, left to right, the first row lands on DST_Y and the rows after it go up, cut by the scissor as ever: each bottom-to-top fixture is the top-to-bottom picture upside down. Right-to-left host data is undefined (its fixtures follow no rule found); bottom-to-top colour host data gives "strange results" and has no fixture. | ati-tests host_data.c and its host_data_ltr_btt fixtures (the Rage 128 and R100 tests share them); model test `hostdata_btt_tests` |
| Position | DST_X and DST_Y are not advanced by a host-data or memory blit. | ati-tests host_data.c, rop3.c |
| Byte swap | RBBM_GUICNTL HOST_DATA_SWAP [1:0] swaps each dword written to HOST_DATA0 to HOST_DATA_LAST, for big-endian hosts: 0 none, 1 16-bit (AABBCCDDh to BBAADDCCh), 2 32-bit (DDCCBBAAh), 3 half-dword (CCDDAABBh). | M6 RRG p. 2-81; DDX radeon_reg.h; model test `hostdata_swap_tests` |
| Big-endian pixels | DP_DATATYPE [29] HOST_BIG_ENDIAN_EN translates colour host data: the bytes of each 16-bit word swapped at 15 and 16 bpp, the four bytes of each dword reversed at 32 bpp; mono and 8 bpp data pass as written. The model applies it after HOST_DATA_SWAP. | RAGE 128 VR/GL RRG p. 7-36 (the R100 keeps the bit: DDX RADEONEngineRestore, radeonfb); model test `host_big_endian_tests` |

Bits a row: mono source 3, W; mono source 4, 8 × ceil(W / 8); colour, 8 × W × bytes a pixel.

### Colour compare

CLR_CMP_CNTL compares a pixel's source colour (key CLR_CMP_CLR_SRC) or the destination's current colour (key
CLR_CMP_CLR_DST), both under CLR_CMP_MSK cut to the pixel width (M6 RRG pp. 2-112, 2-113).

| Field | Value | Action | Source |
| --- | --- | --- | --- |
| CLR_CMP_FCN_SRC [2:0] | 0 | Always draw | M6 RRG p. 2-112 |
| | 1 | Never draw | |
| | 4 | Draw when the source differs from the key | ATI XP drivers' transparent blits (traces); DDX; `radeon.h`. The M6 RRG has 4 and 5 the other way round |
| | 5 | Draw when the source equals the key | |
| | 7 | Draw; where the source equals the key, store it XOR DP_SRC_FRGD_CLR | M6 RRG p. 2-112 |
| CLR_CMP_FCN_DST [10:8] | 0, 1, 4, 5 | As above, for the destination | `radeon.h` names; M6 RRG p. 2-112 |
| CLR_CMP_SRC [25:24] | 0, 1, 2 | Compare the destination, the source, or both (either can block the store) | M6 RRG p. 2-112; R128 SDK |

ATI's XP drivers (in-box 6.14.10.6462, Catalyst 6.11) send their transparent blits as TRANS_BITBLT with
CLR_CMP_CNTL 01000004h, the transparent colour as CLR_CMP_CLR_SRC and CLR_CMP_MSK 00FFFFFFh (traces): function 4
skips the key. The DDX's XAA transparency does the same, noting the Rage 128 documents the opposite (DDX
radeon_accelfuncs.c RADEONSetTransparency), and ATI's `radeon.h` (Linux include/video/radeon.h) names 4
COMPARE_SRC_NOT_EQUAL and 5 COMPARE_SRC_EQUAL. The Rage 128 keeps the RRG's sense: its DDX and ATI's Windows 2000
driver key with 5. GMC_CLR_CMP_FCN_DIS clears both function fields and keeps CLR_CMP_SRC (R128 RRG; model).

### Source CLUT

R100 only. Source datatype 5 reads one byte a pixel and writes the CLUT entry it indexes (M6 RRG p. 2-117). The CLUT
has 256 entries held in the destination's pixel format and copied as they are (R5xx Acceleration 6.2.2.12: "in
destination format"; the XP in-box driver loads 256 16-bit entries and uploads 8 bpp indices into a datatype-4
destination). Onto an 8 bpp destination, pseudocolour included, an entry's low byte is stored.

- SRC_CLUT_ADDRESS [7:0] sets the index; each SRC_CLUT_DATA write stores an entry and steps the index; each
  SRC_CLUT_DATA_RD read returns one and steps it (M6 RRG p. 2-120 names the registers; the stepping is the model's,
  like PALETTE_DATA's).
- PACKET3 2Ch (LOAD_PALETTE) loads from index 0: body dword 1 is SCALE_DATATYPE (1 for 16 entries, 2 for 256), the entries
  follow (AMD R5xx Acceleration 6.2.2.12, a later generation; matches the XP in-box trace).

### Rage 128 differences

| Area | R100 | Rage 128 ([ati-rage128.md](ati-rage128.md)) |
| --- | --- | --- |
| Surface registers | Byte offset and pitch; packed offset >> 10 in [21:0], pitch / 64 in [29:22], tiling in [31:30] | Packed only: offset in 32-byte units [20:0], pitch in 8-pixel units [30:21], tile bit 31 |
| Default surface | DEFAULT_PITCH_OFFSET 16E0h | DEFAULT_OFFSET 16E0h and DEFAULT_PITCH 16E4h |
| GMC bits 0 to 3 clear | Default used when the operation runs | Default loaded into the registers at the GMC write |
| Scissor right and bottom | Exclusive | Inclusive |
| GMC bit 27 | GMC_SRC_DATATYPE2, source CLUT | GMC_3D_FCN_EN, source from the 3D/scaler pipe |
| SMALLTEXT (93h) | One or two header dwords a glyph, as the loaded microcode build lays it out ([CP chapter](ati-radeon-cp.md#microcode-builds)) | One |
| Colour compare functions 4 and 5 | 4 draws where the colour differs from the key, 5 where it equals it | The RRG's: 4 where equal, 5 where it differs |
| PACKET3 28h | 3D_DRAW_VBUF ([3D chapter](ati-radeon-3d.md)) | 2D BLIT_MULTI |

## Registers

Offsets are MMIO byte offsets. The model decodes MMIO 1400h to 17FCh as the 2D block. Access is the M6 RRG's. The
M6 RRG gives a reset value only for DST_OFFSET, DST_PITCH, SRC_OFFSET and SRC_PITCH (0); every other value in the Reset
columns is the model's power-on value. A real RV100 under the VESA driver, before any OS driver touched it, reads
DEFAULT_SC_BOTTOM_RIGHT 1FFF1FFFh and RB3D_DSTCACHE_MODE and RB2D_DSTCACHE_MODE 300h (radeontool dump, Launchpad bug
272991). The model reads back every register here, write-only ones included.

### Surface registers

| Offset | Register | Acc | Reset | Fields | Source |
| --- | --- | --- | --- | --- | --- |
| 1404h | DST_OFFSET | RW | 0 | [31:4] MC byte address of pixel (0, 0); [3:0] read 0 | M6 RRG p. 2-89 |
| 1408h | DST_PITCH | RW | 0 | [13:4] bytes a line; [3:0] read 0 | M6 RRG p. 2-89 |
| 1700h | DST_TILE | RW | 0 | [1:0] 0 linear, 1 macro, 2 micro, 3 both | M6 RRG p. 2-119 |
| 15ACh | SRC_OFFSET | RW | 0 | as DST_OFFSET | M6 RRG p. 2-111 |
| 15B0h | SRC_PITCH | RW | 0 | as DST_PITCH | M6 RRG p. 2-111 |
| 1704h | SRC_TILE | RW | 0 | [0] macro tiled | M6 RRG p. 2-120 |
| 142Ch | DST_PITCH_OFFSET | W | 0 | [21:0] DST_OFFSET >> 10; [29:22] DST_PITCH / 64; [31:30] DST_TILE | M6 RRG p. 2-91 |
| 1428h | SRC_PITCH_OFFSET | W | 0 | [21:0] SRC_OFFSET >> 10; [29:22] SRC_PITCH / 64; [30] SRC_TILE | M6 RRG p. 2-91 |
| 16E0h | DEFAULT_PITCH_OFFSET | RW | 0 | [21:0] offset >> 10; [29:22] pitch / 64; [31:30] tiling | M6 RRG p. 2-91; ati-tests r100.yaml |
| 16F8h | DEFAULT2_PITCH_OFFSET | RW | 0 | Same fields; no description; the model keeps it unused | M6 RRG p. 2-92 |

The DDX's radeon_reg.h still names 16E0h DEFAULT_OFFSET and 16E4h DEFAULT_PITCH; the file says it was converted from
the Rage 128's header. The M6 RRG has no 16E4h.

### Control registers

DP_GUI_MASTER_CNTL, MMIO 146Ch, W (the model reads it back), reset 0 (M6 RRG pp. 2-93 to 2-95):

| Bits | Field | Meaning | Copied to | Source |
| --- | --- | --- | --- | --- |
| [0] | GMC_SRC_PITCH_OFFSET_CNTL | 0: source is DEFAULT_PITCH_OFFSET; 1: SRC_OFFSET, SRC_PITCH, SRC_TILE. A packet carries a SRC_PITCH_OFFSET dword when set. | — | M6 RRG p. 2-93 |
| [1] | GMC_DST_PITCH_OFFSET_CNTL | Same for the destination; a packet carries DST_PITCH_OFFSET when set. | — | M6 RRG p. 2-93 |
| [2] | GMC_SRC_CLIPPING | 0: source scissor DEFAULT_SC_BOTTOM_RIGHT; 1: SRC_SC_RIGHT and SRC_SC_BOTTOM. A packet carries one dword when set. | — | M6 RRG p. 2-93 |
| [3] | GMC_DST_CLIPPING | 0: scissor (0, 0) to DEFAULT_SC_BOTTOM_RIGHT; 1: SC_LEFT, SC_TOP, SC_RIGHT, SC_BOTTOM. A packet carries two dwords when set. | — | M6 RRG p. 2-94 |
| [7:4] | GMC_BRUSH_DATATYPE | [Brushes](#brushes) | DP_DATATYPE [11:8] | M6 RRG p. 2-94 |
| [11:8] | GMC_DST_DATATYPE | [Datatypes](#datatypes) | DP_DATATYPE [3:0] | M6 RRG p. 2-94 |
| [13:12] | GMC_SRC_DATATYPE | 0 mono fg/bg, 1 mono fg/leave, 3 colour | DP_DATATYPE [17:16] | M6 RRG p. 2-94 |
| [14] | GMC_BYTE_PIX_ORDER | 0 leftmost pixel in bit 7; 1 in bit 0 | DP_DATATYPE [30] | M6 RRG p. 2-94 |
| [15] | GMC_DEFAULT_SEL | No description; the DDX calls it GMC_CONVERSION_TEMP (0 6500 K, 1 9300 K) | model: DP_DATATYPE [31] | M6 RRG p. 2-94; DDX |
| [23:16] | GMC_ROP3 | [ROP3](#rop3) | DP_MIX [23:16] | M6 RRG p. 2-94 |
| [26:24] | GMC_DP_SRC_SOURCE | 2 memory, 3 host data, 4 host data with byte-aligned rows | DP_MIX [10:8] | M6 RRG p. 2-95 |
| [27] | GMC_SRC_DATATYPE2 | Bit 2 of the source datatype | DP_DATATYPE [18] | M6 RRG p. 2-95 |
| [28] | GMC_CLR_CMP_FCN_DIS | 1 clears CLR_CMP_CNTL [2:0] and [10:8] | — | M6 RRG p. 2-95 names it; R128 RRG |
| [29] | GMC_AUX_CLIP_DIS | 1 clears the AUX_SC_CNTL enable bits 0, 2, 4 | — | DDX; R128 RRG; not in the M6 RRG |
| [30] | GMC_WR_MSK_DIS | 1 sets DP_WRITE_MASK and CLR_CMP_MSK to FFFFFFFFh | — | M6 RRG p. 2-95 names it; R128 RRG |
| [31] | GMC_LD_BRUSH_Y_X | A packet carries a BRUSH_Y_X dword after the brush data | — | DDX; R128 SDK |

A GMC write also sets DP_CNTL DST_Y_DIR to 1 (M6 RRG p. 2-116), and DST_X_DIR and POLY_LINE too (R128 RRG pp.
7-33-7-34), leaving the other bits (test `gmc_dp_cntl_tests`).

| Offset | Register | Acc | Reset | Fields | Source |
| --- | --- | --- | --- | --- | --- |
| 16C4h | DP_DATATYPE | RW | 0 | [3:0] destination datatype; [11:8] brush type; [18:16] source datatype; [29] HOST_BIG_ENDIAN_EN (DDX; Rage 128 RRG); [30] BYTE_PIX_ORDER | M6 RRG p. 2-117; DDX |
| 16C8h | DP_MIX | RW | 0 | [10:8] DP_SRC_SOURCE; [23:16] DP_ROP3 | M6 RRG p. 2-118 |
| 16C0h | DP_CNTL | RW | 0 | [0] DST_X_DIR, 1 left to right; [1] DST_Y_DIR, 1 top to bottom; [4:3] DST_TILE, the same tiling as DST_TILE [1:0] (M6 RRG, DDX DP_DST_TILE_*); model: [2] DST_Y_MAJOR, [5] DST_LAST_PEL, [15] DST_POLY_LINE (R128 RRG) | M6 RRG pp. 2-116, 2-117 |
| 16D0h | DP_CNTL_XDIR_YDIR_YMAJOR | W | — | [2] DST_Y_MAJOR (DDX); [15] DST_Y_DIR; [31] DST_X_DIR. The model writes them to DP_CNTL [2:0]. | M6 RRG p. 2-96 |
| 16CCh | DP_WRITE_MSK (DDX DP_WRITE_MASK) | W | FFFFFFFFh | [31:0] bits that may change; cut to the pixel width | M6 RRG p. 2-118 |

The M6 RRG gives DP_MIX's SRC_SOURCE as ignored when SCALE_3D_FCN is non-zero (M6 RRG p. 2-118); the model has no
3D or scaler source for the R100's 2D engine.

### Coordinates and triggers

| Offset | Register | Acc | Fields | Starts an operation | Source |
| --- | --- | --- | --- | --- | --- |
| 140Ch | DST_WIDTH | RW | [13:0] | No (model). The RRG's text calls it an initiator, but its trigger list leaves it out. | M6 RRG p. 2-89 |
| 1410h | DST_HEIGHT | RW | [13:0] | No | M6 RRG p. 2-90 |
| 1414h | SRC_X | RW | [13:0] | No | M6 RRG p. 2-90 |
| 1418h | SRC_Y | RW | [13:0] | No | M6 RRG p. 2-90 |
| 141Ch | DST_X | RW | [13:0] | No | M6 RRG p. 2-90 |
| 1420h | DST_Y | RW | [13:0] | No | M6 RRG p. 2-90 |
| 1434h | SRC_Y_X | W | x [13:0], y [29:16] | No | M6 RRG p. 2-92 |
| 1438h | DST_Y_X | W | x [13:0], y [29:16] | No | M6 RRG p. 2-92 |
| 143Ch | DST_HEIGHT_WIDTH | W | width [13:0], height [29:16] | Yes | M6 RRG p. 2-93 |
| 1588h | DST_WIDTH_X | W | x [13:0], width [29:16] | Yes, with the latched height | M6 RRG p. 2-109 |
| 158Ch | DST_HEIGHT_WIDTH_8 | W | width [23:16], height [31:24]; the RRG's range text, "0 to 256 (ZERO extent)", is unclear, and 0 draws nothing in the model | Yes | M6 RRG p. 2-109; RAGE 128 RRG p. 7-5; model test `height_width_8_tests` |
| 1590h | SRC_X_Y | W | y [13:0], x [29:16] | No | M6 RRG p. 2-109 |
| 1594h | DST_X_Y | W | y [13:0], x [29:16] | No | M6 RRG p. 2-110 |
| 1598h | DST_WIDTH_HEIGHT | W | height [13:0], width [29:16] | Yes | M6 RRG p. 2-110 |
| 159Ch | DST_WIDTH_X_INCY | W | x [13:0], width [29:16] | Yes; the model then adds the height to DST_Y | M6 RRG p. 2-110 |
| 15A0h | DST_HEIGHT_Y | W | y [13:0], height [29:16] | Yes, with the latched width (model) | M6 RRG p. 2-111 |
| 15B4h | DST_WIDTH_BW | — | width [13:0] | The model keeps the Rage 128's block-write fill; not in the M6 RRG | R128 RRG; model |

What the operation does depends on DP_MIX's source: 2 copies from (SRC_X, SRC_Y), 3 or 4 waits for host data, and
anything else paints the brush. Reads of DST_X, DST_Y, SRC_X and SRC_Y return [13:0] (model).

### Scissor registers

| Offset | Register | Acc | Reset | Fields | Source |
| --- | --- | --- | --- | --- | --- |
| 1640h | SC_LEFT | RW | 0 | [13:0] first column inside | M6 RRG p. 2-115 |
| 1644h | SC_RIGHT | RW | 1FFFh | [13:0] first column outside | M6 RRG p. 2-115 |
| 1648h | SC_TOP | RW | 0 | [13:0] first row inside | M6 RRG p. 2-115 |
| 164Ch | SC_BOTTOM | RW | 1FFFh | [13:0] first row outside | M6 RRG p. 2-116 |
| 16ECh | SC_TOP_LEFT | W | 0 | left [13:0], top [29:16] | M6 RRG p. 2-118 |
| 16F0h | SC_BOTTOM_RIGHT | W | 1FFF1FFFh | right [13:0], bottom [29:16] | M6 RRG p. 2-118 |
| 16E8h | DEFAULT_SC_BOTTOM_RIGHT | RW | 1FFF1FFFh | right [13:0], bottom [29:16] | M6 RRG p. 2-119 |
| 16DCh | DEFAULT2_SC_BOTTOM_RIGHT | RW | 0 | Same fields; no description; kept, unused | M6 RRG p. 2-119 |
| 1654h | SRC_SC_RIGHT | RW | 0 | [13:0] | M6 RRG p. 2-116 |
| 165Ch | SRC_SC_BOTTOM | RW | 0 | [13:0] | M6 RRG p. 2-116 |
| 16F4h | SRC_SC_BOTTOM_RIGHT | W | 0 | right [13:0], bottom [29:16] | M6 RRG p. 2-119 |
| 1660h | AUX_SC_CNTL | — | 0 | [0] AUX1 enable, [1] AUX1 mode (0 OR, 1 NAND); [2], [3] AUX2; [4], [5] AUX3 | DDX 6.9.0 radeon_reg.h; R128 RRG |
| 1664h-1670h | AUX1_SC_LEFT, _RIGHT, _TOP, _BOTTOM | — | 0 | [13:0] each, inclusive | model, Rage 128 offsets |
| 1674h-1680h | AUX2_SC_LEFT to _BOTTOM | — | 0 | as AUX1 | model |
| 1684h-1690h | AUX3_SC_LEFT to _BOTTOM | — | 0 | as AUX1 | model |

SC_LEFT, SC_TOP, SC_RIGHT and SC_BOTTOM are the fields of SC_TOP_LEFT and SC_BOTTOM_RIGHT: ati-tests writes
SC_TOP_LEFT 000A000Bh and reads SC_TOP Ah and SC_LEFT Bh, and SRC_SC_BOTTOM_RIGHT 000C000Dh reads SRC_SC_BOTTOM Ch and
SRC_SC_RIGHT Dh. DEFAULT_SC_BOTTOM_RIGHT 0AAA0BBBh reads back as written. X writes AUX_SC_CNTL 0 at 3D set-up (DDX
radeon_commonfuncs.c, 6.9.0).

### Colour, brush and compare registers

| Offset | Register | Acc | Reset | Fields | Source |
| --- | --- | --- | --- | --- | --- |
| 1474h | BRUSH_Y_X | RW | 0 | M6 RRG: BRUSH_X [2:0], BRUSH_Y [10:8]. Model (R128 SDK): x [4:0], y [12:8], line pattern start [20:16] | M6 RRG p. 2-95; R128 SDK |
| 1478h | DP_BRUSH_BKGD_CLR | RW | 0 | [31:0] brush 0-bit colour, destination format | M6 RRG p. 2-95 |
| 147Ch | DP_BRUSH_FRGD_CLR | RW | 0 | [31:0] brush 1-bit and solid colour | M6 RRG p. 2-95 |
| 1480h-157Ch | BRUSH_DATA0-63 | W | 0 | Pattern data, [Brushes](#brushes) | M6 RRG pp. 2-96 to 2-108 |
| 1470h | BRUSH_SCALE | — | — | Named by the DDX only; not modelled | DDX radeon_reg.h |
| 15D8h | DP_SRC_FRGD_CLR | RW | 0 | [31:0] mono source 1-bit colour; flip mask of compare function 7; SMALLTEXT glyph colour | M6 RRG p. 2-114 |
| 15DCh | DP_SRC_BKGD_CLR | RW | 0 | [31:0] mono source 0-bit colour | M6 RRG p. 2-114 |
| 15C0h | CLR_CMP_CNTL | W | 0 | [2:0] FCN_SRC; [10:8] FCN_DST; [25:24] CLR_CMP_SRC | M6 RRG p. 2-112 |
| 15C4h | CLR_CMP_CLR_SRC | W | 0 | [31:0] source key | M6 RRG p. 2-112 |
| 15C8h | CLR_CMP_CLR_DST | W | 0 | [31:0] destination key | M6 RRG p. 2-113 |
| 15CCh | CLR_CMP_MSK | W | 0 | [31:0] bits compared | M6 RRG p. 2-113 |

### Host data, line, CLUT and cache registers

| Offset | Register | Acc | Reset | Fields | Source |
| --- | --- | --- | --- | --- | --- |
| 17C0h | HOST_DATA0 | RW | — | [31:0] host data | M6 RRG p. 2-120 |
| 17C4h-17DCh | HOST_DATA1-7 | W | — | [31:0] host data | M6 RRG pp. 2-121, 2-122 |
| 17E0h | HOST_DATA_LAST | W | — | [31:0] last host data dword | M6 RRG p. 2-122 |
| 172Ch | RBBM_GUICNTL | RW | 0 | [1:0] HOST_DATA_SWAP, the host-data dwords' byte swap | M6 RRG p. 2-81; DDX radeon_reg.h |
| 1600h | DST_LINE_START | RW | model: 0 | x [13:0], y [29:16]; a write clears the pattern counter | M6 RRG p. 2-114 |
| 1604h | DST_LINE_END | RW | model: 0 | x [13:0], y [29:16]; a write draws the line from START, then copies END to START | M6 RRG p. 2-114 |
| 1608h | DST_LINE_PATCOUNT | RW | model: 0 | [4:0] line pattern counter, written after DST_LINE_START. RV200: [15:8] BRES_CNTL, written 55h | M6 RRG p. 2-115; DDX |
| 1628h | DST_BRES_ERR | — | 0 | Model: [19:0] signed initial error | DDX radeon_reg.h; R128 RRG |
| 162Ch | DST_BRES_INC | — | 0 | Model: [19:0] signed, added every pixel | DDX; R128 RRG |
| 1630h | DST_BRES_DEC | — | 0 | Model: [19:0] signed, added on a minor step | DDX; R128 RRG |
| 1634h | DST_BRES_LNTH | — | 0 | Model: [13:0] pixel count; the write draws | DDX; R128 RRG |
| 1638h | DST_BRES_LNTH_SUB | — | — | Named by the DDX only | DDX radeon_reg.h |
| 1780h | SRC_CLUT_ADDRESS | RW | 0 | [7:0] CLUT index | M6 RRG p. 2-120 |
| 1784h | SRC_CLUT_DATA | W | — | [31:0] entry at the index; the index steps | M6 RRG p. 2-120; model |
| 1788h | SRC_CLUT_DATA_RD | R | — | [31:0] entry at the index; the index steps | M6 RRG p. 2-120; model |
| 15D0h | DP_DST_ENDIAN | W | 0 | [1:0] 0 none, 1 16-bit swap, 2 32-bit swap, 3 half-dword swap of each memory dword the engine writes to the destination | M6 RRG p. 2-113 |
| 15D4h | DP_SRC_ENDIAN | W | 0 | as DP_DST_ENDIAN, for each dword it reads from a memory source | M6 RRG p. 2-113 |
| 17F8h | DP_XOP | W | — | [7:0] A, [15:8] B, [23:16] C, [25:24] XOP_OP: 0 normal, 1 D3D/OpenGL blend, 2 alpha blend (32 bpp only); replaces the ROP; not modelled | M6 RRG p. 2-122 |
| 1710h | DSTCACHE_MODE | W | 0 | No fields documented; kept. The DDX names 1710h FLUSH_4 | M6 RRG p. 2-123; DDX radeon_reg.h |
| 1714h | DSTCACHE_CTLSTAT | W | 0 | [1:0] RB2D_DC_FLUSH, [3:2] RB2D_DC_FREE, Fh flushes all; [31] RB2D_DC_BUSY, which radeonfb polls after Fh; reads 0 in the model | M6 RRG p. 2-123; DDX radeon_reg.h; radeonfb |
| 3428h | RB2D_DSTCACHE_MODE | RW | 300h after POST (RV100) | [8] RB2D_DC_AUTOFLUSH_ENABLE, [17] RB2D_DC_DC_DISABLE_IGNORE_PE, which radeonfb sets on the R300; radeonfb and NetBSD write 0 before the R300; kept | Linux 6.12 radeon.h, radeonfb; radeontool dump |
| 342Ch | RB2D_DSTCACHE_CTLSTAT | — | 0 | Same bits as 1714h; not in the M6 RRG. radeonfb calls it broken; the DDX's R300 list says to use 1714h instead; reads 0 in the model | DDX radeon_reg.h; Linux 6.12 radeon.h |
| 1718h | PD2_DATA | W | — | No description; not modelled | M6 RRG p. 2-123 |

The model has no destination cache: DSTCACHE_CTLSTAT and RB2D_DSTCACHE_CTLSTAT read 0 whatever is written, so DC_BUSY is
clear and a driver's poll after Fh ends at once (radeonfb radeon_engine_flush). The M6 RRG lists DSTCACHE_CTLSTAT at
1714h only, write-only with no fields, and names RB2D_DSTCACHE_CTLSTAT with no offset among ISYNC_CNTL's 2D trigger
registers, as it names the RB2D registers the 2D block writes, such as RB2D_WRITEMASK for DP_WRITE_MSK (M6 RRG pp. 2-80,
2-118, 2-123). It does not make 1714h and 342Ch one register; reading 0, the two cannot differ in the model. Every
driver flushes through 1714h. RB2D_DSTCACHE_MODE reads 300h after POST on an RV100 (radeontool dump, Launchpad bug
272991); the video BIOS does not write it (a register trace of the Radeon 7000's POST writes no 2D register), so the
model takes 300h as its reset on both boards. Drivers write 0 there before drawing (radeonfb), so it shows 300h only
until then.

## Packets

A 2D packet is a type-3 packet: header 3 << 30 | COUNT << 16 | opcode << 8, where COUNT is the number of body dwords
less one ([CP chapter](ati-radeon-cp.md)). The CP sends the 3D opcodes to the 3D engine first; the rest below go to the
2D engine (model).

| Opcode | Name | Form without GMC | Sent by | Source |
| --- | --- | --- | --- | --- |
| 91h | CNTL_PAINT | 11h | Catalyst 6.2; XP in-box (3D clears) | DDX radeon_reg.h |
| 92h | CNTL_BITBLT | 12h | Catalyst 6.2 | DDX |
| 93h | CNTL_SMALLTEXT | 13h | Catalyst 6.2; ATI 4.13.7189 | DDX |
| 94h | CNTL_HOSTDATA_BLT | 14h | Catalyst 6.2; XP in-box; DDX | DDX |
| 95h | CNTL_POLYLINE | 15h | Catalyst 6.2 | DDX |
| 98h | CNTL_POLYSCANLINES | 18h | Catalyst 6.2 | DDX |
| 99h | NEXT_CHAR with settings | 19h, NEXT_CHAR | XP in-box (19h) | R128 SDK; DDX names 19h |
| 9Ah | CNTL_PAINT_MULTI | 1Ah | Catalyst 6.2; XP in-box; Linux UMS DRM clears | DDX |
| 9Bh | CNTL_BITBLT_MULTI | 1Bh | Catalyst 6.2; XP in-box; Linux KMS r100_copy_blit | DDX |
| 9Ch | CNTL_TRANS_BITBLT | 1Ch | Catalyst 6.11 | DDX |
| 1Dh | PLY_NEXTSCAN | — | none | DDX; R128 SDK |
| 1Eh | SET_SCISSORS | — | XP in-box | DDX |
| 2Ch | LOAD_PALETTE | — | XP in-box | DDX |

The open-source drivers send only 94h, 9Ah and 9Bh; the Linux UMS checker rejects 19h, 1Dh, 1Eh and 2Ch (Linux 2.6.32
radeon_state.c). No R100 source names the forms 11h to 18h and 1Ah to 1Ch, and no R100 driver sends them; the model
takes them as the Rage 128 does (xf86-video-r128 r128_reg.h pairs R128_CCE_PACKET3_PAINT 11h with CNTL_PAINT 91h, and
so on): the forms with opcode bit 7 clear, carrying only the data block and drawing with the latched state. Each draws
as its CNTL form with the latched GMC and brush (`twod_no_gmc_tests`).

### Settings

Packets 91h to 9Ch start with these dwords, in this order:

| Dword | Present when | Content |
| --- | --- | --- |
| GMC | always | DP_GUI_MASTER_CNTL |
| SRC_PITCH_OFFSET | GMC [0] | packed source surface |
| DST_PITCH_OFFSET | GMC [1] | packed destination surface |
| SRC_SC_BOTTOM_RIGHT | GMC [2] | source scissor, right [13:0], bottom [29:16] |
| SC_TOP_LEFT, SC_BOTTOM_RIGHT | GMC [3] | destination scissor, two dwords |
| Brush data | by GMC [7:4] | [Brushes](#brushes) |
| BRUSH_Y_X | GMC [31] | pattern origin |

Not every packet takes every setup dword (model, checked against the traces): PAINT, PAINT_MULTI, POLYLINE and
POLYSCANLINES read only the GMC [1] and [3] dwords and brush data; SMALLTEXT reads those two and no brush data;
HOSTDATA_BLT reads GMC [1], [2] and [3] but not [0]; BITBLT, BITBLT_MULTI, NEXT_CHAR (99h) and TRANS_BITBLT read all
of them (R128 SDK Table F-1; Catalyst 6.2, 7189 and XP traces).

### PAINT, 91h

| Dword | Content |
| --- | --- |
| Settings | GMC [1], [3] dwords, brush data |
| per rectangle | top-left y << 16 \| x |
| | bottom-right y << 16 \| x, outside the rectangle |

The model reads each corner field as signed 16 bits: the Rage 128's Windows 95 driver sends a right edge of 7FFFh to
mean "to the scissor" ([ati-rage128.md](ati-rage128.md)). The XP in-box Direct3D driver clears with 91h (XP trace).

### PAINT_MULTI, 9Ah

| Dword | Content |
| --- | --- |
| Settings | GMC [1], [3] dwords, brush data |
| per rectangle | x << 16 \| y |
| | width << 16 \| height |

Catalyst 6.2's first desktop fill: C0039A00h, 72F032D0h, 06060606h, 00000000h, 02BC01F4h (GMC: defaults, solid brush,
8 bpp, colour source, PATCOPY; the 700x500 rectangle stops at the default scissor). The Linux UMS DRM clears with
GMC DST_PITCH_OFFSET_CNTL | BRUSH_SOLID | datatype << 8 | SRC_DATATYPE_COLOR | ROP3_P | CLR_CMP_CNTL_DIS, then
DST_PITCH_OFFSET, the colour, x << 16 | y and w << 16 | h (Linux 2.6.32 radeon_state.c).

### BITBLT, 92h, and BITBLT_MULTI, 9Bh

| Dword | Content |
| --- | --- |
| Settings | all setup dwords the GMC asks for, brush data |
| per copy | source x << 16 \| y |
| | destination x << 16 \| y |
| | width << 16 \| height |

The packet carries no direction; see [Blit direction](#blit-direction-and-overlap). The Linux KMS copy sets all four
GMC control bits: GMC, SRC_PITCH_OFFSET, DST_PITCH_OFFSET, SRC_SC_BOTTOM_RIGHT 1FFF1FFFh, SC_TOP_LEFT 0,
SC_BOTTOM_RIGHT 1FFF1FFFh, then one triple, COUNT 8 (Linux 6.12 r100.c r100_copy_blit). The UMS texture upload sends
GMC SRC_PITCH_OFFSET_CNTL | DST_PITCH_OFFSET_CNTL | BRUSH_NONE | datatype << 8 | SRC_DATATYPE_COLOR | ROP3_S |
DP_SRC_SOURCE_MEMORY | CLR_CMP_CNTL_DIS | WR_MSK_DIS, SRC_PITCH_OFFSET = pitch / 64 << 22 | GART address >> 10, the
texture's DST_PITCH_OFFSET, then the triple (Linux 2.6.32 radeon_state.c).

### TRANS_BITBLT, 9Ch

| Dword | Content |
| --- | --- |
| Settings | all setup dwords the GMC asks for, brush data |
| 1 | CLR_CMP_CNTL |
| 2 | CLR_CMP_CLR_SRC |
| 3 | CLR_CMP_CLR_DST |
| 4 | source x << 16 \| y |
| 5 | destination x << 16 \| y |
| 6 | width << 16 \| height |

Exactly six dwords follow the settings. The R128 SDK puts x in [15:0] of dwords 4 and 5; the Rage 128 drivers put it in
[29:16] and the model follows them. Catalyst 6.11 sends 9Ch with GMC 02CC36FBh (source, destination and scissor dwords,
no brush, 32 bpp, SRCCOPY, from memory): 11 body dwords, CLR_CMP_CNTL 01000004h and the transparent colour as the
source key (a 137x86 image keyed on 005A7EDCh, traces). The XP in-box driver sends it with GMC 52CC36FFh as well, the
compare off and a source scissor: 12 body dwords.

### SMALLTEXT, 93h

| Dword | Content |
| --- | --- |
| Settings | GMC, then the GMC [1] and [3] dwords |
| 1 | DP_SRC_FRGD_CLR, the glyph colour |
| 2 | pen position y << 16 \| x; y is the baseline |
| per glyph | header: dX [7:0] signed, the pen step before this glyph; dY [15:8] signed, the glyph top's height above the baseline; W [23:16]; H [31:24] |
| | second header, under a microcode build that takes one (ATI 4.13.7189's): the first with [7:0] and [15:8] swapped; the model reads only the first |
| | ceil(W × H / 32) dwords: rows of W bits back to back, leftmost pixel in bit 7 of each byte |

A glyph with W or H 0 has no bitmap: only the pen moves. The glyph's top-left is (pen x after dX, y − dY). Only 1 bits
are written. How many headers a glyph has is the microcode's: the packet does not say, and the same string comes one
dword longer from ATI 4.13.7189 than from Catalyst 6.2 (both Windows 98 traces, below). Under 7189's build, for a
leading space the first header has dX −1 and the second +1, and only the first keeps the string inside the scissor round
it (7189 trace). A build the model does not know reads one header. dX and dY are signed because the drivers send FFh for
−1 (model, from Rage 128 traces).

### HOSTDATA_BLT, 94h

| Dword | Content |
| --- | --- |
| Settings | GMC, then the GMC [1], [2] and [3] dwords, brush data |
| 1 | DP_SRC_FRGD_CLR |
| 2 | DP_SRC_BKGD_CLR |
| 3 | destination y << 16 \| x |
| 4 | height << 16 \| width |
| 5 | data dwords that follow |
| 6 on | data |

Colour data are W pixels a row back to back (model; the DDX sends rows padded to a dword with the width set to match).
The model sizes colour data by the geometry, not dword 5: the DDX and the Linux DRM count dwords, the Rage 128's Windows
98 Direct3D driver counts pixels. Mono rows start on a byte in this layout (model). With SRC_SOURCE 3 and source
datatype 1 the model takes a glyph form: DP_SRC_FRGD_CLR, an unused background slot, then any number of records y << 16
| x, height << 16 | width, a dword count and rows of W bits back to back (R128 SDK Tables F-12, F-13; a Rage 128 Windows
98 text path). The DDX's mono expansion fits both readings, because its width is a multiple of 32.

The DDX's CP colour expansion: C0000000h | (n + 8) << 16 | 9400h, GMC, DST_PITCH_OFFSET, SC_TOP_LEFT y << 16 | (x +
skipleft), SC_BOTTOM_RIGHT (y + h) << 16 | (x + w), foreground, background, y << 16 | x, h << 16 | width rounded up to
32, n, then n dwords (DDX radeon_accelfuncs.c RADEONCPScanlinePacket).

### NEXT_CHAR, 19h and 99h

| Dword | Content |
| --- | --- |
| Settings | 99h only: all setup dwords the GMC asks for, brush data |
| 1 | y << 16 \| x |
| 2 | height << 16 \| width |
| 3 on | data, the rest of the packet |

Mono rows are W bits back to back; colour rows are W pixels. 19h draws with the state the packet before it set. The XP
in-box driver sends a HOSTDATA_BLT with no data to set up a glyph run, then one 19h a glyph, and writes HOST_PATH_CNTL 0
before each run (XP trace).

### POLYLINE, 95h

| Dword | Content |
| --- | --- |
| Settings | GMC [1], [3] dwords, brush data |
| per point | y << 16 \| x |

Consecutive points are joined; there is no closing segment. Each segment leaves out its last pixel unless DP_CNTL
DST_LAST_PEL is set, so a joint is drawn once; a 32x1 brush's phase carries on from segment to segment and is left in
BRUSH_Y_X [20:16] (R128 RRG p. 7-33; R128 SDK Table F-1; test `polyline_tests`). Catalyst 6.2 and ATI's XP 2D driver
send it (XP 2D sub_1DD4E).

### POLYSCANLINES, 98h

| Dword | Content |
| --- | --- |
| Settings | GMC [1], [3] dwords, brush data |
| 1 | number of entries |
| per entry | number of spans |
| | height << 16 \| y |
| | per span: x_right << 16 \| x_left; x_right is outside the span |

A 98h with only its settings latches state for the PLY_NEXTSCAN packets that follow (model; R128 SDK Tables F-27,
F-28).

### PLY_NEXTSCAN, 1Dh

| Dword | Content |
| --- | --- |
| 1 | height << 16 \| top |
| per dash | end << 16 \| start; end is outside |

No GMC; drawn with the latched state and brush registers (R128 SDK Table F-38; model).

### SET_SCISSORS, 1Eh

| Dword | Content |
| --- | --- |
| 1 | SC_TOP_LEFT |
| 2 | SC_BOTTOM_RIGHT |

Nothing else changes. A later packet uses it only if its GMC [3] is set: the XP in-box driver's taskbar upload (GMC
54CC36F2h, bit 3 clear) follows a SET_SCISSORS round an offscreen icon and is clipped by the default scissor (XP trace).

### LOAD_PALETTE, 2Ch

| Dword | Content |
| --- | --- |
| 1 | SCALE_DATATYPE: 1 for 16 entries, 2 for 256 |
| 2 on | CLUT entries from index 0 |

The XP in-box driver sends C1002C00h, 2 and 256 entries before its palettized texture upload (XP trace).

## Arithmetic

### Blit direction and overlap

DP_CNTL DST_X_DIR 1 walks left to right and DST_Y_DIR 1 top to bottom. With a direction bit 0 the start coordinates
name the first pixel processed, at the far edge: the driver adds w − 1 to the source and destination x for right to
left and h − 1 to y for bottom to top (DDX RADEONCopy, RADEONSubsequentScreenToScreenCopy; ati-tests rop3.c). The
hardware copies in the programmed order without a buffer: a copy whose directions go against the overlap reads rows
it has already written. ati-tests' four overlapping-blit fixtures (a 32x32 box moved 16 pixels each way) match such a
walk pixel for pixel; a copy that reads the whole source first misses two of them by 159 and 160 pixels (model test
`overlap_blit_tests`). Choose DST_Y_DIR = 1 when the destination is above the source or on the same rows,
DST_X_DIR = 1 when it is to the left, and write DP_CNTL after the GMC, whose write sets the direction bits to 1.
Packet blits carry no direction. Catalyst 6.2 never writes DP_CNTL, and ATI's XP 2D driver writes it once, 3, and
sends every copy as a 9Bh of top-left rects whatever the overlap (XP 2D sub_18CBA, sub_114B0), so a packet copy reads
its source as memory held it before the rect (test `packet_overlap_blit_tests`). Catalyst 6.2's type-0 packets under 2D work write only SCRATCH_REG5, WAIT_UNTIL and
RB3D_DSTCACHE_CTLSTAT (Catalyst 6.2 trace).

### Scissor test

With (L, T, R, B) = GMC [3] ? (SC_LEFT, SC_TOP, SC_RIGHT, SC_BOTTOM) : (0, 0, DEFAULT_SC_RIGHT, DEFAULT_SC_BOTTOM),
each a sign-extended 14-bit field, pixel (x, y) is written when

    L ≤ x < R  and  T ≤ y < B  and, for each AUXn with enable and mode set,
    not (AUXn_LEFT ≤ x ≤ AUXn_RIGHT and AUXn_TOP ≤ y ≤ AUXn_BOTTOM)

(model; the AUX rule is the Rage 128's).

### Host data

For a W × H operation, the dwords the engine consumes:

    mono, SRC_SOURCE 3:  ceil(W × H / 32)
    mono, SRC_SOURCE 4:  ceil(H × ceil(W / 8) / 4)
    colour:              ceil(H × W × bytes a pixel / 4)

The DDX's MMIO mono expansion sends H × ceil(W / 32) dwords with the width rounded up to 32.

### Lines

The model draws a packet line from (x0, y0) to (x1, y1) with M = max(|dx|, |dy|), m = min(|dx|, |dy|): error 2m − M,
plus 2m every pixel, minus 2M on each minor step, the minor axis stepping while the error is positive; M pixels, M + 1
with DST_LAST_PEL. A register line uses DST_Y_X as the start, the direction bits, DST_BRES_ERR, DST_BRES_INC and
DST_BRES_DEC, and draws DST_BRES_LNTH pixels when that register is written. A zero error steps the minor axis only for
an X-major line with DST_Y_DIR 0 or a Y-major line with DST_X_DIR 0 (R128 RRG BRES_SIGN), so a line and its reverse
cover the same pixels.

The R100 drivers draw lines with DST_LINE_START and DST_LINE_END instead (DDX RADEONSubsequentSolidTwoPointLine): a
START write latches the start and clears DST_LINE_PATCOUNT; an END write draws from START to END and copies END to
START, so further END writes draw a polyline (M6 RRG p. 2-114). The end pixel is left out: the DDX draws it apart
unless XAA asks to omit it. A dashed line writes START, then PATCOUNT, the pattern position of the first pixel, then
END, with brush 6 or 7 and bits LSB first (DDX RADEONSubsequentDashedTwoPointLine); pixel i takes pattern bit
(PATCOUNT + i) mod 32. The model walks the line as a packet line and leaves the counter past the walk, so a chained
END goes on with the pattern.

### 24 bpp

Datatype 5 has 3-byte pixels; colours and masks use [23:0]. The DDX's XAA programs datatype 5 at 24 bpp (DDX
radeon_accel.c). Its EXA falls back to software for 24 bpp fills and copies (DDX radeon_exa_funcs.c).

### Engine time

The model counts a 2D operation's memory bytes: drawn pixels × bytes a pixel × (1 + 1 if the source is read from memory
and the ROP uses it + 1 if the ROP uses the destination). It keeps the engine busy for bytes × SCLK / (MC bytes a
clock × MCLK) engine clocks; RBBM_STATUS shows GUI_ACTIVE and the 2D blocks until then ([CP: timing](ati-radeon-cp.md#timing),
[Bus: bandwidth](ati-radeon-bus.md#bandwidth-model)).

## Programming sequences

The examples use a 1024x768 32 bpp desktop at MC E0000000h with a 4096-byte pitch: packed pitch-offset
40h << 22 | E0000000h >> 10 = 10380000h.

### Engine set-up

From the DDX (radeon_accel.c RADEONEngineInit) and radeonfb:

| Register | Value | Note |
| --- | --- | --- |
| RB2D_DSTCACHE_MODE | 0 | radeonfb and NetBSD, before R300 |
| DST_PITCH_OFFSET | 10380000h | |
| SRC_PITCH_OFFSET | 10380000h | |
| DEFAULT_PITCH_OFFSET | 10380000h | radeonfb and NetBSD rely on it: they never set GMC bits 0 and 1 |
| DEFAULT_SC_BOTTOM_RIGHT | 1FFF1FFFh | |
| SC_TOP_LEFT, SC_BOTTOM_RIGHT | 0, 1FFF1FFFh | radeonfb |
| DP_GUI_MASTER_CNTL | 100036D2h | datatype 6 << 8, CLR_CMP_CNTL_DIS, DST_PITCH_OFFSET_CNTL, solid brush, colour source |
| DP_BRUSH_FRGD_CLR, DP_BRUSH_BKGD_CLR | FFFFFFFFh, 0 | |
| DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR | FFFFFFFFh, 0 | |
| DP_WRITE_MASK | FFFFFFFFh | |
| AUX_SC_CNTL | 0 | 3D set-up |

### Solid fill

The DDX's EXA, a red rectangle from (100, 50) to (300, 250):

| Register | Value |
| --- | --- |
| DEFAULT_SC_BOTTOM_RIGHT | 1FFF1FFFh |
| DP_GUI_MASTER_CNTL | 10F036D2h: DST_PITCH_OFFSET_CNTL, BRUSH_SOLID_COLOR, datatype 6, SRC_DATATYPE_COLOR, ROP3 F0h, CLR_CMP_CNTL_DIS |
| DP_BRUSH_FRGD_CLR | 00FF0000h |
| DP_BRUSH_BKGD_CLR | 0 |
| DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR | FFFFFFFFh, 0 |
| DP_WRITE_MASK | FFFFFFFFh |
| DP_CNTL | 3 |
| DST_PITCH_OFFSET | 10380000h |
| DST_Y_X | 00320064h |
| DST_HEIGHT_WIDTH | 00C800C8h: draws |
| DSTCACHE_CTLSTAT | Fh |
| WAIT_UNTIL | 00010200h: WAIT_2D_IDLECLEAN, WAIT_DMA_GUI_IDLE |

GMC [3] is clear, so the default scissor (0, 0) to (8191, 8191) applies. XAA uses DST_WIDTH_HEIGHT (w << 16 | h)
instead of DST_HEIGHT_WIDTH (DDX radeon_accelfuncs.c).

### Desktop fill by packet

Catalyst 6.2 on the 7000 at 640x480, 8 bpp (trace; model test `twod_tests`):

    000005B8h 43380460h      type-0: DEFAULT_PITCH_OFFSET, macro tiled, 768 bytes, MC E0118000h
    000005BAh 01E00280h      type-0: DEFAULT_SC_BOTTOM_RIGHT, right 640, bottom 480
    C0039A00h                PAINT_MULTI, 4 body dwords
    72F032D0h                GMC: bits 0-3 clear, brush 13, 8 bpp, colour source, ROP3 F0h, from memory, bits 28-30
    06060606h                DP_BRUSH_FRGD_CLR
    00000000h 02BC01F4h      x 0, y 0; width 700, height 500

Pixels (0, 0) to (639, 479) become 06h; column 640 and row 480 stay as they were.

### Screen-to-screen copy

The DDX's EXA, a 100x100 block from (0, 0) to (10, 10). The destination is below and to the right, so both directions
are reversed and the coordinates name the bottom-right pixels:

| Register | Value |
| --- | --- |
| DEFAULT_SC_BOTTOM_RIGHT | 1FFF1FFFh |
| DP_GUI_MASTER_CNTL | 12CC36F3h: both PITCH_OFFSET_CNTL bits, BRUSH_NONE, datatype 6, SRC_DATATYPE_COLOR, ROP3 CCh, source memory, CLR_CMP_CNTL_DIS |
| DP_BRUSH_FRGD_CLR, DP_BRUSH_BKGD_CLR | FFFFFFFFh, 0 |
| DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR | FFFFFFFFh, 0 |
| DP_WRITE_MASK | FFFFFFFFh |
| DP_CNTL | 0 |
| DST_PITCH_OFFSET, SRC_PITCH_OFFSET | 10380000h, 10380000h |
| SRC_Y_X | 00630063h (99, 99) |
| DST_Y_X | 006D006Dh (109, 109) |
| DST_HEIGHT_WIDTH | 00640064h: draws |
| DSTCACHE_CTLSTAT, WAIT_UNTIL | Fh, 00010200h |

### Mono glyph expansion

The DDX's XAA over MMIO, a 10x16 glyph at (100, 40), white on a transparent background, LSB-first bytes:

| Register | Value |
| --- | --- |
| DP_GUI_MASTER_CNTL | 13CC56FAh: DST_PITCH_OFFSET_CNTL, DST_CLIPPING, BRUSH_NONE, datatype 6, MONO_FG_LA, BYTE_LSB_TO_MSB, ROP3 CCh, HOST_DATA, CLR_CMP_CNTL_DIS |
| DP_WRITE_MASK | FFFFFFFFh |
| DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR | 00FFFFFFh, FFFFFFFFh (−1, unused) |
| DST_PITCH_OFFSET | 10380000h |
| SC_TOP_LEFT | 00280064h |
| SC_BOTTOM_RIGHT | 0038006Eh: right 110, bottom 56, outside |
| DST_Y_X | 00280064h |
| DST_HEIGHT_WIDTH | 00100020h: width rounded up to 32 |
| HOST_DATA7 × 15, then HOST_DATA_LAST | 16 dwords, one a row, bit 0 the leftmost pixel; each burst ends at HOST_DATA7, the last at HOST_DATA_LAST |

The scissor trims the 22 padding columns. Over the CP the same expansion is one HOSTDATA_BLT: C0189400h, 13CC56FAh,
10380000h, 00280064h, 0038006Eh, 00FFFFFFh, FFFFFFFFh, 00280064h, 00100020h, 00000010h and the 16 data dwords.

### SMALLTEXT string

Both Windows 98 drivers draw an 8x7 cross into an 8 bpp offscreen surface at boot (traces). Catalyst 6.2 on the 7000,
one glyph:

    C0089300h                SMALLTEXT, 9 body dwords
    73CC12FAh                GMC: DST_PITCH_OFFSET and DST_CLIPPING dwords follow; brush 15; 8 bpp;
                             mono fg/leave; ROP3 CCh; host data; bits 28-30
    013805D5h                DST_PITCH_OFFSET: 256 bytes a line at MC E0175400h
    00020023h 000C002Dh      scissor (35, 2) to (45, 12), outside
    FFFF00FCh                glyph colour; the 8 bpp pixel is FCh
    000C0023h                pen x 35, baseline y 12
    07080901h                glyph: dX 1, dY 9, 8 wide, 7 high
    183C66C3h 00C3663Ch      rows C3h, 66h, 3Ch, 18h, 3Ch, 66h, C3h

ATI 4.13.7189 on the 7200 sends the same string as C0099300h, with 07080109h after the glyph's header. The model test
`smalltext_tests` draws two such glyphs each way:

    C00D9300h                SMALLTEXT, 14 body dwords (7189's layout)
    73CC12FAh                GMC: DST_PITCH_OFFSET and DST_CLIPPING dwords follow; brush 15; 8 bpp;
                             mono fg/leave; ROP3 CCh; host data; bits 28-30
    013804D4h                DST_PITCH_OFFSET: 256 bytes a line at MC E0135000h
    00000000h 00100040h      scissor (0, 0) to (64, 16), outside
    FFFF00FCh                glyph colour; the 8 bpp pixel is FCh
    000C000Ah                pen x 10, baseline y 12
    07080901h 07080109h      glyph 1: dX 1, dY 9, 8 wide, 7 high; second header swapped
    183C66C3h 00C3663Ch      rows C3h, 66h, 3Ch, 18h, 3Ch, 66h, C3h
    0708090Ah 07080A09h      glyph 2: dX 10, dY 9
    183C66C3h 00C3663Ch

Glyph 1 lands at (11, 3) to (18, 9), glyph 2 at (21, 3) to (28, 9).

### Colour host-data upload

The XP in-box driver's 32 bpp taskbar band: one HOSTDATA_BLT a strip of at most 256x15 (XP trace; model test
`hostdata32_tests` on a 1024x768 desktop at MC E0100000h, DST_PITCH_OFFSET 50380400h):

    CF069400h                HOSTDATA_BLT, COUNT F06h: 3847 body dwords
    54CC36F2h                GMC: DST_PITCH_OFFSET dword only; brush 15; 32 bpp; colour; ROP3 CCh;
                             host data, byte-aligned; bits 28 and 30
    50380400h                DST_PITCH_OFFSET
    00000000h 00000000h      DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR
    02E2006Ah                y 738, x 106
    000F0100h                height 15, width 256
    00000F00h                3840 data dwords
    ...                      256 pixels a row, 15 rows

GMC [3] is clear, so the default scissor applies whatever an earlier SET_SCISSORS left.

### Palettized texture upload

The XP in-box Direct3D driver (trace; model test `clut_tests`):

    C1002C00h 00000002h      LOAD_PALETTE, 257 body dwords: SCALE_DATATYPE 2
    ...                      256 entry dwords, each a 16-bit pixel
    HOSTDATA_BLT header      COUNT = 6 + data dwords
    5CCC14F2h                GMC: DST_PITCH_OFFSET dword; brush 15; datatype 4; source datatype 1 | GMC[27] = 5;
                             ROP3 CCh; host data, byte-aligned; bits 28 and 30
    C2387B8Ch                DST_PITCH_OFFSET: macro and micro tiled, 512 bytes a line
    then                     DP_SRC_FRGD_CLR, DP_SRC_BKGD_CLR, y << 16 | x, height << 16 | width, count,
                             and one index byte a pixel

The texture takes five such packets of 63 rows, 4 in the last.

### Register host-data upload

A mip level in the style of ATI 4.13.7189 on the 7200 (offset and pitch from its trace, the GMC from the model test
`twod_tests`): an 8x8 16 bpp level, micro tiled, 16 bytes a line.

| Register | Value |
| --- | --- |
| DP_GUI_MASTER_CNTL | 53CC34FFh: all four control bits, brush 15, datatype 4, colour source, ROP3 CCh, host data |
| DST_OFFSET | E309F200h |
| DST_PITCH | 10h |
| DST_TILE | 2 |
| SC_LEFT, SC_RIGHT, SC_TOP, SC_BOTTOM | 0, 8, 0, 8 |
| DST_Y_X | 0 |
| DST_HEIGHT_WIDTH | 00080008h: waits for data |
| HOST_DATA0 × 32 | 128 bytes of pixels |

## Driver flows

- **Catalyst 6.2, Windows 98, Radeon 7000.** Packets only. Type-0 packets set DEFAULT_PITCH_OFFSET 43380460h and
  DEFAULT_SC_BOTTOM_RIGHT 01E00280h; most 2D packets leave GMC bits 0 to 3 clear. Under 2D work it sends PAINT_MULTI,
  PAINT, BITBLT, SMALLTEXT (one header a glyph), HOSTDATA_BLT, POLYSCANLINES and POLYLINE; a window's drag outline is
  PAINT_MULTI with ROP 5Ah and a halftone brush. It copies between GART pages and the desktop with BITBLT_MULTI and
  uploads textures by 2D blits into DST_TILE 2 or 3 surfaces, DXT as 32 bpp. It never writes DP_CNTL.
- **ATI 4.13.7189, Windows 98, Radeon 7200.** GDI text is SMALLTEXT into an 8 bpp offscreen surface (DST_PITCH_OFFSET
  013804D4h), GMC 73CC12F8h or 73CC12FAh, one packet a string with a scissor round it, two headers a glyph. Texture
  mips go up by register host data at DST_PITCH 10h or 20h and 32-byte DST_OFFSET steps.
- **XP SP3 in-box (ati2dvag 6.14.10.6462).** PAINT_MULTI, BITBLT_MULTI, HOSTDATA_BLT, SET_SCISSORS and NEXT_CHAR (19h).
  A glyph run is a HOSTDATA_BLT with no data, then one 19h a glyph. At 32 bpp the taskbar is colour host data, GMC
  54CC36F2h. Palettized textures are LOAD_PALETTE plus HOSTDATA_BLT, GMC 5CCC14F2h. Direct3D clears with PAINT. After
  each batch it writes DSTCACHE_CTLSTAT (1714h) Fh, a WAIT_UNTIL for 2D idle and a SCRATCH_REG4 fence. The shutdown
  dialog greys the desktop in 16 steps of HOSTDATA_BLT strips.
- **Catalyst 6.11 and 6.13.3276, XP.** The in-box set plus TRANS_BITBLT (GMC 02CC36FBh); indirect buffers are padded
  with NOP packets.
- **Linux, xf86-video-ati 6.13.1 with EXA under KMS.** Register writes in indirect buffers, as in [Solid
  fill](#solid-fill) and [Screen-to-screen copy](#screen-to-screen-copy); the composite path copies with GMC 12CC36F3h
  (trace). The kernel moves buffers with BITBLT_MULTI (Linux 6.12 r100.c).
- **radeonfb, NetBSD radeonfb, MorphOS.** Register writes with GMC bits 0 and 1 clear, relying on
  DEFAULT_PITCH_OFFSET; MorphOS writes all host data to HOST_DATA0 (ati-tests).

Per-driver detail is in the [Drivers chapter](ati-radeon-drivers.md).

## Verify

`tests/video/ati/vid_ati_radeon_test.c` (ctest `ATI.Radeon`, binary `ati_radeon_tests`; build the target before
running ctest):

| Test function | What it checks |
| --- | --- |
| `twod_tests` | Catalyst's desktop PAINT_MULTI with the defaults and the exclusive scissor; BITBLT_MULTI between GART pages and the tiled desktop; a register fill that takes DEFAULT_PITCH_OFFSET at the trigger; the surface register views; a register host-data mip upload into a micro-tiled level |
| `clut_tests` | LOAD_PALETTE and a HOSTDATA_BLT through the CLUT (GMC 5CCC14F2h); a memory blit through it (5ACC14F3h) and onto an 8 bpp pseudocolour destination; datatype 6 not drawn; SRC_CLUT_DATA and SRC_CLUT_DATA_RD stepping the index |
| `hostdata32_tests` | The XP taskbar's colour HOSTDATA_BLT after a SET_SCISSORS: the default scissor applies |
| `smalltext_tests` | SMALLTEXT with one header a glyph under a microcode build not known (Catalyst 6.2's layout), two under a build that takes two (7189's); a microcode write drops the build |
| `hostdata_ring_tests` | The host-data ring: an operation HOST_DATA_LAST ends short completes from the slots, against ati-tests' fixture |
| `hostdata_btt_tests` | Mono host data under DST_Y_DIR 0: rows go up from DST_Y, whole and scissored, against ati-tests' ltr_btt fixtures; an 8-pixel-wide box drawn several rows at once |
| `hostdata_swap_tests` | RBBM_GUICNTL's four host-data swaps on the RRG's example dword |
| `host_big_endian_tests` | HOST_BIG_ENDIAN_EN at 32, 16 and 8 bpp |
| `endian_tests` | A 32 bpp copy under each DP_SRC_ENDIAN and DP_DST_ENDIAN swap; two 16 bpp pixels at x = 1 under the half-dword swap land at x = 0 and 3 |
| `height_width_8_tests` | DST_HEIGHT_WIDTH_8 starts a 9x5 fill at DST_X and DST_Y |
| `dstcache_mode_tests` | RB2D_DSTCACHE_MODE reads 300h after reset and keeps a write |
| `dstcache_ctlstat_tests` | DSTCACHE_CTLSTAT and RB2D_DSTCACHE_CTLSTAT read 0 after a write of 8000000Fh: DC_BUSY clear |
| `brush_14_tests` | A PAINT_MULTI with brush 14 and one foreground dword fills |
| `brush_8x8_order_tests` | A register fill with the 8x8 mono brush: bit 0 leftmost with GMC [14] clear and set |
| `dp_cntl_tile_tests` | DP_CNTL [4:3] and DST_TILE set each other; a fill after DP_CNTL 0Bh is macro tiled and leaves DST_X |
| `dst_line_tests` | DST_LINE_START clears the counter; DST_LINE_END draws without its end pixel and moves START; a dashed line from PATCOUNT 1 across two ENDs |
| `gart_tiled_tests` | A copy into a macro-tiled GART page across a tile edge, and back out of it into video memory |
| `overlap_blit_tests` | Register-started copies over their own source in each DP_CNTL direction, against ati-tests' fixtures |
| `packet_overlap_blit_tests` | A 9Bh copy of a box 16 pixels right and down, against the walk, comes out whole |
| `gmc_dp_cntl_tests` | A GMC write sets DP_CNTL [1:0] and [15] and keeps DST_LAST_PEL |
| `brush_origin_tests` | A 9Ah with GMC [31]: BRUSH_Y_X = 8 − (origin & 7) puts the brush's pixel (0, 0) on the origin; 0808h acts as 0 |
| `polyline_tests` | 95h: joints drawn once under XOR, no closing segment, the end only with DST_LAST_PEL, the 32x1 phase carried and left in BRUSH_Y_X |
| `trans_blit_tests` | Catalyst 6.11's TRANS_BITBLT: function 4 skips the key, 5 draws only the key, under a mask that leaves alpha out |
| `engine_time_tests` | A 2D paint's engine time: RBBM_STATUS reads 80070140h until it is done |
| `trace_tests` | `BOX_VIDEO_TRACE` lines, unclaimed registers marked |

The shared engine also runs under the Rage 128 register harness (`tests/video/rage128`, ctest `Rage128.Registers.*`).

| Switch | Effect |
| --- | --- |
| `BOX_VIDEO_TRACE` | Logs every register access; with `fb` in the value, video memory too. A register no block declares is marked `unclaimed` on first use. |
| `RADEON_GFX3D` | The gfx3d backend the 2D and 3D engines draw on; auto, a host GPU (Metal, Vulkan, OpenGL) else `software` by default. |
| `RADEON_JIT` | The span compiler: `0` off, non-zero on, `verify` checks it against the interpreter; on by default where the recompiler is built. |

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Colour compare | The destination functions 4 and 5: no driver traced uses them; the model swaps them as the source ones (`radeon.h` names). |
| DP_CNTL | Whether [2], [5] and [15] keep the Rage 128's DST_Y_MAJOR, DST_LAST_PEL and DST_POLY_LINE. |
| Packet blit order | How BITBLT and BITBLT_MULTI order an overlapping copy, given that the GMC sets both direction bits and Catalyst never writes DP_CNTL. |
| Negative scissor edges | Two's complement (M6 RRG range) or sign and magnitude (DDX SC_SIGN_MASK). |
| Source scissor | Whether and how SRC_SC_RIGHT and SRC_SC_BOTTOM clip the source. |
| AUX scissors | Whether the R100's 2D engine has AUX_SC_CNTL and the AUX rectangles (not in the M6 RRG), their offsets, and how an additive rectangle combines with the main scissor. |
| GMC readback | ati-tests reads written values back but disables its check after setting bit 2, noting the GMC looks read-only. |
| Host data | Whether colour host data completes from the ring as mono does (the fixture is mono); whether HOST_DATA_LAST differs from HOST_DATA0 (M6 RRG: a mirror); right-to-left host data; bottom-to-top colour host data. |
| HOSTDATA_BLT mono rows | Byte-aligned or bit-packed rows in the packet form for each SRC_SOURCE and source datatype. |
| SMALLTEXT | What 7189's microcode takes from the second header. |
| Destination position | Whether DST_WIDTH, DST_WIDTH_X and DST_WIDTH_X_INCY advance DST_Y as the RRG text says; ati-tests sees no advance after a host-data or memory blit. |
| Tiling | The pitch and offset restrictions of tiled surfaces; the layout of tiling 3. |
| Brushes | The 8x8 mono brush's bit order with GMC [14] set; reserved types 2-5, 8, 9, 11 and 12, and type 14's packet data, on the R100; BRUSH_Y_X width (M6 RRG [2:0] and [10:8]). |
| Datatypes | Destination datatype 5 and the DDX-only 7 to 15; source datatypes 6 and 7. |
| Lines | DST_LINE_START and DST_LINE_END's zero-error rule (the DDX sets the X server's zero-line bias to octants 5 to 8 to match the hardware), whether the counter goes on past a line, its reset; whether DST_BRES_* exist on the R100. |
| Other registers | DST_HEIGHT_WIDTH_8's zero extent, DP_XOP, DEFAULT2_*, BRUSH_SCALE, PD2_DATA; whether DP_SRC_ENDIAN swaps host data. |
| Destination cache | DSTCACHE_MODE's (1710h) fields and whether it reaches RB2D_DSTCACHE_MODE; RB2D_DSTCACHE_MODE's reset on the R100; whether a write to 1714h shows at 342Ch. |
| Engine time | Real 2D throughput by operation and format. |

## Model choices

The R100's parts are in [`vid_ati_radeon_2d.c`](../../src/video/ati/vid_ati_radeon_2d.c); the datapath is the shared
engine [`vid_ati_2d.c`](../../src/video/ati/vid_ati_2d.c), written by skiretic for the Rage 128. Where no R100
measurement exists:

- The R100 inherits the Rage 128's DP_CNTL bits [2] Y_MAJOR, [5] LAST_PEL and [15] POLY_LINE; [4:3] are DST_TILE
  (M6 RRG), not the Rage 128's position advance. A GMC write sets X_DIR, Y_DIR and POLY_LINE.
- A register-started copy walks pixel by pixel in DP_CNTL's directions, each pixel reading what the walk wrote; a
  copy within the same rows against its direction is not measured.
- The exclusive scissor is the stored edge minus one. Additive AUX rectangles never clip a 2D operation; subtractive
  ones cut with inclusive bounds. The source scissor is stored, not applied.
- Host data: rows are drawn as they complete; writes with no operation waiting, or past its last row, are ignored. At
  HOST_DATA_LAST the operation completes from the ring of eight dwords, colour data as mono. Mono source 3 rows are W
  bits, source 4 rows start on a byte, sources 5 to 7 on a dword. Rows go DST_Y_DIR's way from DST_Y, colour rows as
  mono; under DST_X_DIR 0 they still go right from DST_X.
- DST_X and DST_Y stay after an operation, except DST_WIDTH_X_INCY (y += height).
- HOSTDATA_BLT sizes colour data by the geometry and ignores the count; its mono rows start on a byte; source 3 with
  source datatype 1 takes the multi-record glyph form.
- SMALLTEXT reads one header a glyph, or two under ATI 4.13.7189's microcode build, told by the RAM's hash
  ([CP](ati-radeon-cp.md#microcode-builds)); dX and dY are signed. PAINT corners are signed 16-bit.
  TRANS_BITBLT puts x in [29:16].
- Colour compare: on the R100 function 4 skips a pixel on equal and 5 on unequal, the reverse of the M6 RRG's text
  (Catalyst 6.11's keyed TRANS_BITBLT; `trans_blit_tests`). Function 7 stores the source XOR DP_SRC_FRGD_CLR cut
  to the pixel width; reserved functions and CLR_CMP_SRC 3 always draw.
- The 8x8 mono brush takes bit 0 as its leftmost pixel with GMC [14] set as well as clear.
- Brush types 2-5, 8, 9, 11 and 12 follow the R128 SDK; type 14 is solid, its packet data one foreground dword as the
  R5xx document gives it (a later generation). BRUSH_Y_X is read as x [4:0], y [12:8], line start [20:16].
- Datatype 5 draws 3-byte pixels; 7, 8, 11, 12, 14 and 15 take the DDX's formats; 0, 1, 2, 9, 10 and 13 draw as CI8.
- Tiling 3 is drawn as macro tiled. A surface outside video memory, tiled or not, is copied in through the MC and
  written back.
- The source CLUT index steps on SRC_CLUT_DATA writes and SRC_CLUT_DATA_RD reads. Source datatypes 4, 6 and 7 are not
  drawn.
- The forms 11h to 18h and 1Ah to 1Ch and the DST_BRES_* lines are taken from the Rage 128. DST_WIDTH_BW is a fill.
- DST_LINE_END draws as a packet line does; DST_LINE_PATCOUNT counts every pixel of a line, any brush, and the line
  registers read 0 after a reset.
- RB2D_DSTCACHE_MODE resets to 300h on both boards, the RV100's value after POST. DSTCACHE_MODE (1710h) is a
  register apart from RB2D_DSTCACHE_MODE (3428h). DSTCACHE_CTLSTAT and RB2D_DSTCACHE_CTLSTAT read 0: no cache is kept.
- DP_DST_ENDIAN and DP_SRC_ENDIAN swap the aligned memory dwords of the destination and of a memory source, at every
  depth; the window is staged through the MC, so a copy under a swap reads its source as staged, not as the walk
  wrote it. Host data takes only HOST_DATA_SWAP and HOST_BIG_ENDIAN_EN.
- Not modelled, kept as written: DP_XOP, DEFAULT2_PITCH_OFFSET, DEFAULT2_SC_BOTTOM_RIGHT, DSTCACHE_MODE and
  sign-magnitude scissors.
- Engine time is memory bytes at the MC's rate; no per-operation setup time.

## Sources

- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM Rev 0.01, August 2000: the 2D register
  block, pp. 2-89 to 2-123, and ISYNC_CNTL, p. 2-80.
- ATI Technologies, "RAGE 128 PRO Register Reference Guide", RRG-G04500-C Rev 1.01, January 2000: the shared datapath,
  DP_CNTL, GMC actions, AUX scissors and Bresenham registers.
- ATI Technologies, "RAGE 128 Software Development Guide", SDK-G04000 Rev 0.01, August 1999: CCE packet layouts and
  brush data.
- AMD, "Radeon R5xx Acceleration", Revision 1.5, 2010, BRUSH_TYPE (6.2.2) and LOAD_PALETTE (6.2.2.12), a later
  generation:
  https://www.x.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf
- xf86-video-ati 6.13.1 (radeon_reg.h, radeon_accel.c, radeon_accelfuncs.c, radeon_exa_funcs.c) and 6.9.0
  (radeon_reg.h AUX_SC_CNTL, radeon_commonfuncs.c): https://xorg.freedesktop.org/releases/individual/driver/ and
  https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati
- Linux 2.6.32 drivers/gpu/drm/radeon/radeon_state.c (UMS clears, texture blits, packet checker) and Linux 6.12
  drivers/gpu/drm/radeon/r100.c (r100_copy_blit, source tiling check) and drivers/video/fbdev/aty/radeon_accel.c
  (radeonfb engine set-up): https://github.com/torvalds/linux
- NetBSD sys/dev/pci/radeonfb.c 1.125: https://github.com/NetBSD/src
- Chad Jablonski, ati-tests: bare-metal tests run on real R100 and RV100 boards (tests/r100/clipping.c,
  pitch_offset_cntl.c, host_data.c, rop3.c; ati/registers/r100.yaml; VRAM fixtures): https://codeberg.org/cjab/ati-tests
- Chad Jablonski, "[PATCH 0/9] ati-vga: Implement r100 CP engine" and the 2026-11-30 reply on GMC defaults:
  https://patchew.org/QEMU/20260719161536.774061-1-chad@jablonski.xyz/
- radeontool register dumps of an RV100 (subsystem 1002:053A) under the VESA driver, X and DRI, attached to Launchpad
  bug 272991: https://bugs.launchpad.net/ubuntu/+source/xserver-xorg-video-ati/+bug/272991
- Traces on the emulator: Catalyst 6.2 on Windows 98 (Radeon 7000) under desktop and 2D work; ATI 4.13.7189 on Windows
  98 (Radeon 7200) under desktop work and 3DMark 2000; the Windows XP SP3 in-box driver ati2dvag 6.14.10.6462 (Radeon
  7000 and 7200) from boot to shutdown with DxDiag; Catalyst 6.11 and 6.13.3276 on XP; xf86-video-ati 6.13.1 under KMS
  on the Radeon 7000. Findings are recorded in [Drivers](ati-radeon-drivers.md).
- Emulator: [`vid_ati_2d.c`](../../src/video/ati/vid_ati_2d.c), [`vid_ati_2d.h`](../../src/video/ati/vid_ati_2d.h),
  [`vid_ati_radeon_2d.c`](../../src/video/ati/vid_ati_radeon_2d.c),
  [`vid_ati_radeon_cp.c`](../../src/video/ati/vid_ati_radeon_cp.c), [`vid_ati_pm4.c`](../../src/video/ati/vid_ati_pm4.c),
  [`vid_ati_radeon_engine.c`](../../src/video/ati/vid_ati_radeon_engine.c).
