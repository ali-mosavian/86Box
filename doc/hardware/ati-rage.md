# ATI 3D Rage and 3D Rage II

These PCI devices extend the Mach64 implementation. They share its 2D engine,
register-driven 3D engine and front-end scaler with the existing Rage II+ DVD.

| Device | Configuration name | PCI ID | ASIC revision | Memory |
| --- | --- | --- | --- | --- |
| 3D Rage (GT-A2) | `mach64_rage` | `1002:4754` | `40` | 2 or 4 MiB EDO |
| 3D Rage II (GT-B) | `mach64_rage2` | `1002:4754` | `9a` | 2, 4 or 8 MiB EDO |
| Onboard 3D Rage | `mach64_rage_onboard` | `1002:4754` | `40` | 2 or 4 MiB EDO |
| Onboard 3D Rage II | `mach64_rage2_onboard` | `1002:4754` | `9a` | 2 or 4 MiB EDO |

The original GT uses the VT-style video register block and buffer registers.
GT-B uses separate scaler buffer registers and exposes the auxiliary register
BAR. The existing II+ DVD retains its `1002:4755` identity and SGRAM strap.
The Sony VAIO PCV-90 now supplies the original onboard Rage at PCI device 8; its
video BIOS comes from the system firmware.

## Standalone ROMs

ROMs are not included in the source tree. Put these in `roms/video/mach64/`:

| Filename | BIOS | Bytes | SHA-256 |
| --- | --- | --- | --- |
| `3d_rage.bin` | ATI-264GT EDO 113-34003-101 | 32768 | `72cd2246c85f9a8c0df49413024367619e4c1255ea863c81b0f950fe90970f4a` |
| `3d_rage_ii.bin` | ATI MACH64 GTB 113-38500-100 | 32768 | `17842db8fa23cf619f8c6197f1600e5205c4c3a91ef541b8558d8bbcc7b8430c` |

The latter may be distributed as a 65536-byte dump with padding. Its ROM
header and PCI data structure specify a 32768-byte image. Both images above
have a zero byte-sum checksum over that length.

## Rage II ATI3DCIF drivers

Keep the Rage II PCI ID `1002:4754` and ASIC revision `9a`. This combination
is reported by real hardware, including the PCI configuration dumps in
[NetBSD PR 50429](https://gnats.netbsd.org/50429). The Windows driver also
reports the identity as `479a` through ATI's display-driver escape interface.
Changing the revision to `40` makes the card claim to be an original GT;
it does not change its GT-B memory-size encoding or register layout.

The PCV-90 recovery driver belongs to the original Rage configuration above.
Use a Rage II-capable display driver and its matching ATI3DCIF components
for the standalone Rage II. Replacing an ASIC ID check is not a driver update.

A Windows 98 test installation has been verified with the `w82420en.exe`
package: display driver build `4.10.2420`, package `5.21_OEMS_ENU`,
`MACXDD32.DLL` version `4.10.2359`, and `ATI3DCIF.DLL` version `4.10.2690`.
The installed DirectDraw HAL and CIF DLL were checked against the package's
compressed files. The package is available on
[AMD's Rage II driver page](https://www.amd.com/en/support/downloads/drivers.html/graphics/legacy-graphics/rage-series/ati-rage-ii-series.html).
Its INF advertises II+, LT and VT3 models, while the display-driver binary
also recognizes GT/GT-B revision `9a`. The test used the package's `SETUP.EXE`
to update an existing MACXW4 installation; this does not validate automatic
Plug and Play selection of that package on a fresh `4754` installation.
ATI's earlier [4.03.2162 release notes](https://files.mpoli.fi/unpacked/hardware/display/ati/w95-2162.zip/w95-2162.txt)
explicitly list both Rage II and II+ as supported products.

With `9a` unchanged, the tested driver returns interface version `0205` from
escape `73f0`, and `ATI3DCIF_Init` returns zero. MechWarrior 2 ATI 3D Rage
Special Edition installs, reaches Clan Wolf's Nav Computer training mission,
and renders the terrain, sky, other mechs, cockpit and pause menu at 512x384.
This validates this title and driver combination, not every ATI3DCIF game.

The trapezoid renderer also decodes both Bresenham edges' error, increment
and decrement as signed 18-bit fields, as specified by the VT/RAGE register
guide. Treating the full dword as signed made zero-extended negative fields
or reserved high bits change triangle coverage. Regression cases verify
color, depth and continuation in all four directions, including split draws.
This field-decoding fault is reproduced independently of the game; the
captured MechWarrior 2 stream used sign-extended edge values already.

## PCV-90 recovery reproduction

Use the Sony Recovery CD (1996), volume label `SONY_96`, with a **new** test
hard disk. Create an active primary FAT16 partition and format it before
launching the recovery utility. The FAT BPB and partition CHS must use the
BIOS-translated geometry (64 heads for this disk), rather than the native
16-head ATA geometry. Mismatched geometry misdirects writes and eventually
produces SMARTDRV's serious disk error. A blank, unpartitioned disk causes the
utility to return to DOS instead of completing the restore.

The reproduction configuration uses a Pentium 200, 32 MiB RAM, onboard sound
and video, a 2 GiB FAT16 disk (4092 native cylinders, 16 heads, 63 sectors), and the
Sony CDU5225 (`sony_5225`) at 52x on secondary IDE master. Boot the CD's
1.44 MiB El Torito image, then choose Complete Restore, Format and Restore
Original Software. Confirm the DOS FORMAT prompt with `Y`.

For headless Windows automation, static Qt builds with `AUTOMATION=ON`
explicitly link and import the offscreen platform plugin. Both the library
dependency and the import in the main translation unit are necessary; an
unreferenced import object inside a static archive can be discarded.

### VAIO Space playback

The recovery CD's June 1996 ATI driver programs the original GT's legacy
video buffer registers. Using a Rage II with this driver leaves its separate
scaler buffer registers unprogrammed, producing green stripes. The PCV-90
uses the original Rage so the factory software can use its expected layout.
Rage II remains available as a standalone card; playback with a later Rage II
driver has not been validated here.

The apparently frozen or blank desktop had a separate cause. The factory
driver sets `CRTC_DISPLAY_DIS` before a display-mode transition and enables
the display again through VGA `ATTRX` bit 5. The emulator now handles this
VGA display-enable write, including when the palette-enable value itself has
not changed. Attribute data writes do not change this blanking state, and
an index write with bit 5 clear does not set `CRTC_DISPLAY_DIS`: the Windows
XP Rage II driver leaves bit 5 clear after restoring the attribute registers
around its BIOS calls and writes `CRTC_GEN_CNTL` back as it reads it, which
blanked its desktop.

With the factory driver and original Rage, the fullscreen startup movie now
plays and returns to the visible registration dialog. The subsequent movie
plays inside the VAIO interface with the surrounding controls visible, and
the Exit controls return to the Windows desktop.

## PCI

The 3D Rage has no bus master. Its PCI COMMAND bus master enable is
"Always 0" (RRG-G02700 7-1), as on the VT.

## Draw engine

The DP_PIX_WIDTH fields are 4 bits wide from the 3D Rage on (RRG-G02700
4-92). The engine draws Y8 (8) as bytes, and YUV422 (11) and aYUV444 (14)
as dwords. The Rage Pro adds more formats.

The scaler's two packed YUV 422 types store a pixel pair as Y0 U Y1 V
(type 11, VYUY) or U Y0 V Y1 (type 12, YVYU), from the low byte up
(PRG-215R3 8-7). This holds both as a source and as a destination.

CLR_CMP_SRC is 2 bits wide from the 3D Rage on (RRG-G02700 4-100). Value 2
keys on the texel or scaler source. A 2D pixel has neither, so its compares
are false and it is drawn. Value 3 is reserved and draws the same way.

SRC_8x8x8_BRUSH (SRC_CNTL bit 5) tiles an 8 bpp linear source as an 8x8
brush. The Rage II, the VT-B and the Rage Pro have it (RRG-G03300 5-20 and
5.2.2). The 3D Rage lacks the bit and reads the source linearly.

DP_SET_GUI_ENGINE (0_BF) sets up the engine in one write. The Rage II has
it, and ATI's Rage II+ Windows 95 driver writes it before each fill. The
3D Rage has no such register (RRG-G02700) and ignores the write.

COLOR_OVERRIDE (SCALE_3D_CNTL bit 13) works only with TEX_MAP_AEN
(RRG-G02700 6-5). The colour interpolators replace the texel's colour, and
the texel gives only its alpha. On the Rage Pro the same bit is
ALPHA_BLEND_SAT.

## Drawing

The engine's trapezoids and 3D lines go through gfx3d's spans: the edges
are walked here, and each scan line goes to gfx3d with its interpolators at
its first pixel in the chip's own fixed point. Colour reads S.8.12 and depth
S.16.12, a field 0 where its top bit is set. S and T are second order, and
the level of detail comes from the largest derivative. Spans draw on the
emulation thread; the render threads option sets the Rage Pro's triangles.

Drawing the old row code and the spans on 24,000 random register states
leaves these differences:
- A Y8 destination packs as gfx3d's Y8, 77/151/28, not 77/150/29. A
  pseudo-colour destination blends with its RGB332 value, not the DAC
  palette's. The Rage Pro does the same.
- A texel key with bits above the texel's width matches on its low bits.
  The old code never matched one.
- With DP_SRC's constant colour, a destination colour key and X error
  diffusion together, a pixel the key hides does not carry the diffusion on.

The front-end scaler draws a rectangle as one gfx3d blit, on every chip that
has it:
- the accumulators are held steps;
- the filter weighs by 4 bits, between the lines first;
- YUV is filtered before conversion;
- CLR_CMP and DP_MIX are keys and outcomes;
- the dither is the engine's reduction, on the spans' carry;
- the iterated alpha reads through its register's field;
- the Rage XL's IDCT residual is staged by pixel.

The old per-pixel scaler and the blit were drawn on 20,000 random register
states (3D Rage II+, Rage Pro, Rage XL with the IDCT). These differences are
left:
- An accumulator below 0 makes both filter taps the edge pixel; the old code
  weighed in the next one. An odd pixel at the left edge takes its pair's
  chroma, so it is affected too.
- A pseudo-colour destination under a blend is read as RGB332, as the spans
  read it.
- An intra IDCT draw ignores the source's alpha mask.
- With TEX_BLEND_FCN 3 under a blend and TEX_AMASK_AEN, the alpha is the
  filtered one; the old code took the nearest pixel's.
- Two old bugs are fixed:
  - the old code read a packed 24 bpp destination as 0, so the write mask
    lost D's bits;
  - DP_MIX 17h at 32 bpp lost the carry out of the top byte.

## Driver behaviour

What guest software does with the 3D Rage and Rage II, by OS and program.
The Rage IIC's is in [ati-rage2c.md](ati-rage2c.md).

- **Windows 95, Sony PCV-90 recovery CD driver** (June 1996, 3D Rage).
  - It programs the original GT's legacy video buffer registers. On a
    Rage II that leaves the scaler's own buffers unset.
  - Before a mode switch it sets CRTC_DISPLAY_DIS, then turns the display
    on again with VGA ATTRX bit 5 (traced).
  - See [PCV-90 recovery reproduction](#pcv-90-recovery-reproduction).
- **Windows 98, Rage II driver 4.10.2420** (`w82420en.exe`). See [Rage II
  ATI3DCIF drivers](#rage-ii-ati3dcif-drivers). MechWarrior 2's ATI 3D
  Rage edition draws through ATI3DCIF at 512x384, and writes the
  trapezoid Bresenham ERR, INC and DEC fields sign-extended (captured
  stream).
- **Windows XP, Rage II driver.** Around its BIOS calls it saves and
  restores the VGA attribute registers, which leaves ATTRX bit 5 clear. It
  then writes CRTC_GEN_CNTL back as it read it (traced; the desktop
  blanked).
- **Windows 95, Rage II+ driver.**
  - It writes DP_SET_GUI_ENGINE before each fill, which opens the scissors
    with SC_RIGHT 1FFFh: it needs the 14-bit scissors.
  - It uses the register copy in the top 4K of the big-endian aperture. If
    that window reads as memory, it rejects the card ("The adapter type is
    incorrect").
  - ATI's 5.24 driver, which lists the IIC, draws disabled text at 15 bpp
    through DP_FRGD_CLR_MIX and DP_FRGD_BKGD_CLR.
- **Windows NT 3.5, Rage II+ driver.** It opens the scissors over all of
  video memory just before a GEN_GUI_EN engine reset, then caches bitmaps
  below the visible screen (86Box issue 8188).
- **ARS2D, the Rage II+ BIOS.**
  - It sizes its SGRAM by toggling EXT_MEM_CNTL bit 29 and reading it
    back. POST stalls if the write is lost.
  - It sets GENENA and GENVS before it uses the VGA ports.
  - ATI's software bit-bangs I2C on GP_IO: the clock on pin B or A, the
    data on pin 4 or C, each direction bit 16 above its data bit.
- **Windows 95, ATI Direct3D HAL (GT, GT-B).**
  - Before its first draw it waits for more than 32 free entries in
    GUI_STAT, and it reads GUI_STAT's scissor bits while it sets up.
  - It sets up trapezoids through the write-only DST_Y_X alias at 134h.
  - It draws a triangle's second trapezoid with a new TRAIL_X, and leaves
    DST_Y_X and the interpolators where the first trapezoid ended.
  - It draws wireframe edges and points as 3D lines: DP_SRC foreground 5
    with SCALE_3D_FCN 2 or 3. Their Bresenham terms are in accumulator
    form. A line chain starts each line from DST_X/Y as the last pixel
    left them.
  - It passes Direct3D texture coordinates without a half-texel bias. On
    Final Reality's neon entrance, T 0 of a wrapping map blends its last
    and first rows equally.
  - It repeats the smallest mip map's offset in every smaller level's
    TEX_n_OFF.
  - Its alpha-mask pass switches DP_FRGD_SRC to 3D data, with DP_MONO_SRC
    always one. Its two-pass trilinear filter uses TEX_BLEND_FCN 3 with
    alpha blending.
  - With Forsaken, it keys black RGB565 and ARGB1555 textures with
    CLR_CMP_CLR 0 and CLR_CMP_MASK FFFFh.
- **3D WinBench 98** times a Z-buffer clear. The engine's timing is not
  modelled (a guest spinning on GUI_STAT drains the FIFO instead), so it
  reports about 7600 Mpixels/s.

### Driver bugs

The Direct3D HAL depends on behaviour the guide does not document:
- It draws the second trapezoid on the live S/T state without rewriting
  it. This needs 5 fraction bits hidden beyond the register fields.
- It leaves a positive starting Bresenham error, and START can lie
  outside the triangle. Both need the fields to wrap; ATI3DCIF 4.03.2510
  takes these steps in software for older chips. Its set-up can likewise
  carry a colour interpolator outside its S.8.12 field and back.
- It gives a shared edge that only one side may draw the same lead and
  trail, and needs that span to be empty.
- Its multipass filters set TEX_BLEND_FCN 2 or 3 without BILINEAR_TEX_EN,
  and need nothing drawn while magnifying.

## Validation

The Mach64 accelerator tests cover the original GT overlay as well as VT2
and GT-B. The 3D suite runs against both GT and GT-B (2216 draw cases).
Standalone cards have also reached the PCV-90 BIOS screen, with PCI revision
40/9a and the auxiliary BAR absent/present respectively. Headless startup
has been verified with the Qt 5 static Windows build. Live MMIO checks
verified the original GT's byte/word/dword 3D register readback, the 2 MiB
memory-size encodings on GT and GT-B, and distinct memory above 4 MiB on
the 8 MiB Rage II.

Hardware reference: [ATI-264VT and 3D RAGE Register Reference Guide, 1996](https://www.bitsavers.org/components/ati/RRG-G02700_mach64_Register_Reference_Guide_ATI-264VT_and_3D_RAGE_1996.pdf).
