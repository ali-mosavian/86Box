# NVIDIA NV3 / RIVA 128

The RIVA 128 and RIVA 128ZX run on the shared NVIDIA model described in the
[NV15 reference](nvidia-nv15.md). This page lists what NV3 does differently and
the choices the model makes for it.

## Boards

| Board | Device | PCI ID, revision | Memory | BIOS |
| --- | --- | --- | --- | --- |
| RIVA 128 PCI | `nv3_pci` | `12D2:0018`, `10h` | 4 MB | `ver15500._rv` |
| RIVA 128ZX PCI | `nv3t_pci` | `12D2:0019`, `20h` | 8 MB | `nv3t182b.rom` (not available: unit tests only) |
| Creative Graphics Blaster RIVA 128ZX (CT6730) | `nv3_ct6730` | `12D2:0018`, `20h`, AGP | 8 MB | `creative-ct6730.vbi` |

## The model

[`vid_nv3.c`](../../src/video/nvidia/vid_nv3.c) describes the three boards:
NV3's BAR0 blocks, classes, interrupt sources, straps, PLLs, cursor and the
masks the RIVA 128ZX widens, as descriptor fields of the shared engines. The
blocks only NV3 has are in their own files:

- [`vid_nv3_prm.c`](../../src/video/nvidia/vid_nv3_prm.c) and
  [`vid_nv3_pme.c`](../../src/video/nvidia/vid_nv3_pme.c): PRM, the real-mode
  access window, PRMFB and PME.
- [`vid_nv3_pfifo.c`](../../src/video/nvidia/vid_nv3_pfifo.c): CACHE0 and CACHE1
  with Gray-code pointers (32 entries, 64 on the RIVA 128ZX), RAMHT, RAMFC,
  RAMRO and the DMA pusher.
- [`vid_nv3_pgraph.c`](../../src/video/nvidia/vid_nv3_pgraph.c): the register
  file and its masks, context switching, traps, notifiers through NV3 DMA
  objects, and work that takes guest time: a pixel per 100 MHz cycle and the
  memory traffic at the memory clock less scanout, overlapping.
- [`vid_nv3_classes.c`](../../src/video/nvidia/vid_nv3_classes.c): classes
  `01h`–`1Ch` but `17h`, decoded into the 2D operations NV4 and later use;
  class `17h` (Direct3D 5) is in [`vid_nv_d3d.c`](../../src/video/nvidia/vid_nv_d3d.c).

## Model choices

- 2D pixels are gfx3d blits: colours at 10 bits a channel, dithered into
  15 bits with NV3's ordered dither, the ROP's result compared with the chroma
  key, and its high bit from `CTX_SWITCH` bit 9. Beta blends weigh at 5 bits.
  A Z point is a one-pixel blit that weighs at 4 bits at the destination's
  channel bits, with gfx3d's depth stage.
- Direct3D 5 triangles keep their vertices in PGRAPH's TLV and vertex
  registers. Their gfx3d state is translated again when `D3D0_CONFIG`,
  `D3D0_ALPHA`, the texture format, the fog colour, `DEBUG_3` or `CTX_SWITCH`
  change. The zeta and colour write conditions are approximated by a depth
  and an alpha test, NV3's source colour stage is gfx3d's `color_op`, and
  point sampling with ZOH_MS samples at a texel offset of 0, the other filters
  at 0.5. Texels stay in VRAM where the texture DMA object maps them in one
  run, else they are fetched through it.
- The cursor is 32×32 A1R5G5B5 in instance memory: a clear alpha bit XORs its
  colour, and its channels widen by repeating their top bits.
- Unknown PFB, PEXTDEV and PRAMDAC registers do not read back, and the PLL
  registers take every bit.
- Cases left undefined, where the model's output is not checked: pattern
  shape 3; beta blends into 8- or 16-bit index surfaces; one draw into
  surfaces of different sizes; blits between surface sizes; Z points on
  surfaces that are not 16-bit; a SIFM whose source overlaps what it draws
  (the model reads every texel first, as a DMA fetch would); M2MF and ITM
  copies whose source and destination overlap inside one copy piece.
- Kept as found: Direct3D 5 ignores exclude-mode clip rectangles and draws a
  triangle once for each include rectangle, so overlaps blend twice; ROP
  `AAh` with `DEBUG_0` bit 20 and `CTX_SWITCH` bit 14 clear writes nothing; a
  YUV SIFM into an 8-bit surface stores index 0.
- Switches: as in the [NV15 reference](nvidia-nv15.md#verify), with
  `NV3_TRACE` and `NV3_VRAM_DUMP` the old names of `NV4_TRACE` and
  `NV_VRAM_DUMP`. The boards' `gpu` option off draws 3D in software.

## Open hardware checks

- The DMA pusher, against what NVIDIA's drivers send.

## Verify

- `NV3.Card`, `NV3.Ramdac`, `NV3.Pfifo`, `NV3.Pgraph` and `NV3.D3D0`
  ([`vid_nv3_test.c`](../../tests/video/vid_nv3_test.c)) drive the board at
  register level, objects and channels set up as the NVIDIA-written
  xf86-video-nv `riva_hw.c` sets them up.
- `NV3.Vectors2D` and `NV3.VectorsD3D0`
  ([`vid_nv3_vectors_test.c`](../../tests/video/vid_nv3_vectors_test.c)) replay
  seeded random method streams of every class, recorded from an independent
  NV3 model. The 816 2D vectors must match exactly: video and system memory,
  wakeups, interrupts and PGRAPH registers. The 48 Direct3D 5 vectors' 32×32
  targets must be within a mean of 0.5 per channel and 0.5% of pixels more
  than 8 off; they match exactly.
- `tests/video/nv3_win98_{desktop,direct3d,nfs3,splash}_smoke.py` boot
  Windows 98 with NVIDIA's drivers.

## Sources

- envytools: `nvhw/pgraph.c` (draw-time checks), `hwtest/pgraph_class_d3d0.cc`
  and `nvhw/pgraph_d3d_nv3.c` (Direct3D 5 methods and float conversions).
- xf86-video-nv `riva_hw.c`: initialisation and object setup.
- NVIDIA's Windows 98 drivers, which settle disagreements.
