# ATI Radeon R100 3D engine

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) ·
[CP](ati-radeon-cp.md) · [2D](ati-radeon-2d.md) · 3D · [TCL](ati-radeon-tcl.md) ·
[Drivers](ati-radeon-drivers.md) · [Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

The 3D engine takes vertices from draw packets, sets them up (divide by W, viewport, snap, cull, shade), rasterizes
points, lines, triangles and rectangles inside a clip window, samples up to three textures per fragment, combines
them in three blend stages, adds specular and fog, runs the alpha, stencil and depth tests, blends, dithers and
writes a colour buffer and a depth buffer in video memory. On the R100 (Radeon DDR, 7200; PCI 5144h-5147h) a draw
can first pass through the TCL, which transforms, clips and lights its vertices: that block has its own chapter,
[TCL](ati-radeon-tcl.md). The RV100 (Radeon VE, 7000; 5159h, 515Ah) has no TCL and one pixel pipeline. No public
ATI document describes the 3D registers; this page builds them from ATI's drivers as traced, the 86Box model, the
M6 register guide's synchronisation registers, ATI's Radeon SDK and the open-source drivers. From other chapters
you need: the ring, indirect buffers and the type-0 and type-3 packet framing ([CP](ati-radeon-cp.md)); MC
addresses, MC_FB_LOCATION, the AGP aperture, the PCI GART and the SURFACE registers ([Bus and
memory](ati-radeon-bus.md)); texture uploads, colour clears, DST_TILE and the shared destination cache
([2D](ati-radeon-2d.md)); scanout of a colour buffer ([Display](ati-radeon-display.md)). The Rage 128's 3D engine
is a different block with its own registers and packets ([Rage 128](ati-rage128.md)); the R100 keeps only a
"Rage 128 compatible" vertex format behind VF_CNTL bit 8 (Mesa radeon_reg.h).

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| VF | Vertex fetch: reads a draw's vertices from the packet, from vertex arrays or by index (VF_CNTL). |
| SE | Setup engine: divides by W, applies the viewport, snaps, culls, shades and biases Z (`SE_*`). |
| RE | Raster engine: the clip window, scissors, stipple and line pattern (`RE_*`). |
| PP | Pixel pipe: three texture units, three blend stages, specular, fog, alpha test (`PP_*`). |
| RB3D | 3D render backend: depth and stencil, alpha blend, ROP, plane mask, dither, caches (`RB3D_*`). |
| TCL | Transform, clip and lighting unit between VF and SE; R100 only ([TCL](ati-radeon-tcl.md)). |
| Unit, stage | Texture unit *n* fetches and filters texels; blend stage *n* combines arguments (PP_TXCBLEND_n). |
| VTX_FMT | A vertex format dword: which fields a vertex carries, in a fixed order. |
| VF_CNTL | A draw control dword: primitive, walk, colour byte order, TCL enable, vertex count. |
| AOS arrays | Vertex arrays loaded by 3D_LOAD_VBPNTR; MAOS is VF_CNTL's "multiple arrays of structures" bit. |
| Z-mask | Per-tile state the HyperZ unit keeps for the depth buffer; 3D_CLEAR_ZMASK sets tiles to "cleared". |
| HiZ | Hierarchical Z: a reduced-resolution depth kept per tile (R100 only). |
| Macro, micro tile | 2 KB tiles of 256 bytes by 8 lines; 32-byte tiles of 16 bytes by 2 lines ([memory layouts](#memory-layouts)). |
| Context block | The run of state registers a driver writes ahead of draws (`PP_MISC` to `RB3D_ZSTENCILCNTL` and more). |

### Pipeline

```text
 draw packet (23h 25h 28h 29h 2Ah) ──> VF ──┬─> TCL (VF_CNTL bit 9, R100) ─┐
                                            └───────────────────────────────┴─> SE: 1/W, viewport, snap,
                                                                                cull, face mode, shade, Z bias
 ──> RE: window (RE_TOP_LEFT, RE_WIDTH_HEIGHT), auxiliary scissors, stipple
 ──> PP: units 0-2 fetch ─> stages 0-2 combine ─> + specular ─> fog ─> alpha test
 ──> RB3D: stencil test ─> depth test ─> alpha blend ─> ROP, plane mask ─> dither ─> colour, depth, stencil writes
```

ATI's SDK orders the per-pixel steps as: blend units 0-2, specular add, fog, scissor test, alpha test, stencil test,
depth test, alpha blend, dither, then the colour, depth and stencil writes (ATI Radeon SDK, RadeonPixelPipeline).

### Chips

| | R100 (7200) | RV100 (7000) | Source |
| --- | --- | --- | --- |
| TCL | yes | no; SE_CNTL_STATUS TCL_BYPASS set by Mesa and the DDX | Mesa radeon_screen.c, DDX radeon_commonfuncs.c |
| Pixel pipelines | 2 | 1 | model (Wikipedia "Radeon R100 series"; AnandTech "ATI Radeon VE 32MB") |
| Texture units, blend stages | 3, 3 | 3, 3 | SDK; Mesa |
| Hierarchical Z | yes | no | Linux radeon_cp.c (RADEON_HAS_HIERZ) |
| Z-mask entry | a dword: two 8×8 tiles | one 16×16 tile | Catalyst traces; Linux radeon_state.c |
| Depth buffer | always tiled | linear unless HyperZ | Mesa radeon_screen.c; DDX radeon_driver.c |
| Stencil op bug | yes (see [depth and stencil](#depth-and-stencil)) | no | Mesa radeon_state.c |

The M6 is a mobile RV100. The RV200 (7500) has a TCL like the R100 (Mesa, xf86-video-ati) but not its stencil bug
(Mesa).

## Register map

Every 3D register is a plain stored value in the model, reset to 0 and readable as written, except the two cache
CTLSTAT registers, RE_WIDTH_HEIGHT and RB3D_DSTCACHE_MODE. On hardware the 3D context is not initialised by POST: a real RV100 read
`MMIO 1C80h` as FCB4DEEFh after POST (Launchpad bug 272991 register dump). The same dump reads RE_WIDTH_HEIGHT as
07FF07FFh, the whole 2048x2048 window, and RB3D_DSTCACHE_MODE as 300h, as RB2D_DSTCACHE_MODE; the video BIOS
leaves the 3D registers alone, so the model takes those as their resets on both boards. Drivers write every register they use. Type-0 packets
reach all of them (BASE_INDEX [12:0] on the R100, Linux r100d.h). Fields are in the sections linked.

| Offset | Register | Reset | Access | Use | Fields |
| --- | --- | --- | --- | --- | --- |
| 1C14h | PP_MISC | 0 | RW | Alpha test reference and function, chroma key, shadow compare | [PP_MISC](#pp_misc-and-pp_fog_color) |
| 1C18h | PP_FOG_COLOR | 0 | RW | Fog colour, table or vertex fog, fog source | [PP_FOG_COLOR](#pp_misc-and-pp_fog_color) |
| 1C1Ch | RE_SOLID_COLOR | 0 | RW | Colour of SOLID shading | [Shading](#se_cntl) |
| 1C20h | RB3D_BLENDCNTL | 0 | RW | Blend function and factors | [Blend](#rb3d_blendcntl) |
| 1C24h | RB3D_DEPTHOFFSET | 0 | RW | Depth buffer MC address | [Depth](#depth-and-stencil) |
| 1C28h | RB3D_DEPTHPITCH | 0 | RW | Depth pitch in pixels, endian | [Depth](#depth-and-stencil) |
| 1C2Ch | RB3D_ZSTENCILCNTL | 0 | RW | Depth format, Z and stencil tests, HyperZ enables | [Depth](#depth-and-stencil) |
| 1C30h | RB3D_DEPTHCLEARVALUE (alias) | 0 | RW | Same register as 3230h | [HyperZ](#hyperz) |
| 1C34h | RB3D_ZMASKOFFSET (alias) | 0 | RW | Same register as 3234h | [HyperZ](#hyperz) |
| 1C38h | PP_CNTL | 0 | RW | Unit and stage enables, scissor, specular, fog, alpha test | [PP_CNTL](#pp_cntl) |
| 1C3Ch | RB3D_CNTL | 0 | RW | Blend, plane mask, dither, ROP, stencil, Z enables; colour format | [RB3D_CNTL](#rb3d_cntl) |
| 1C40h | RB3D_COLOROFFSET | 0 | RW | Colour buffer MC address [31:4] | [Colour](#colour-buffer) |
| 1C44h | RE_WIDTH_HEIGHT | 07FF07FFh | RW | Inclusive bottom-right of the clip window | [Window](#clip-window) |
| 1C48h | RB3D_COLORPITCH | 0 | RW | Colour pitch in pixels, tiling, endian | [Colour](#colour-buffer) |
| 1C4Ch | SE_CNTL | 0 | RW | Culling, shading, Z bias, viewport, pixel centre, rounding | [SE_CNTL](#se_cntl) |
| 1C50h | SE_COORD_FMT | 0 | RW | Which coordinates arrive divided by W | [SE_COORD_FMT](#se_coord_fmt) |
| 1C54h+18h·n | PP_TXFILTER_n | 0 | RW | Filters, LOD bias, mip count, wraps | [PP_TXFILTER](#pp_txfilter) |
| 1C58h+18h·n | PP_TXFORMAT_n | 0 | RW | Texel format, size, coordinate set, perspective | [PP_TXFORMAT](#pp_txformat) |
| 1C5Ch+18h·n | PP_TXOFFSET_n | 0 | RW | Texture MC address [31:5], tiling, endian | [PP_TXOFFSET](#pp_txoffset) |
| 1C60h+18h·n | PP_TXCBLEND_n | 0 | RW | Blend stage n, colour | [Blend stages](#blend-stages) |
| 1C64h+18h·n | PP_TXABLEND_n | 0 | RW | Blend stage n, alpha | [Blend stages](#blend-stages) |
| 1C68h+18h·n | PP_TFACTOR_n | 0 | RW | Stage n constant colour, ARGB8888 | [Blend stages](#blend-stages) |
| 1CC4h | RE_MISC | 0 | RW | RE_MISC at a second address | [Stipple](#stipple-and-line-pattern) |
| 1CC8h | RE_STIPPLE_ADDR | 0 | RW | Stipple RAM index | [Stipple](#stipple-and-line-pattern) |
| 1CCCh | RE_STIPPLE_DATA | 0 | W | Stipple RAM port | [Stipple](#stipple-and-line-pattern) |
| 1CD0h | RE_LINE_PATTERN | 0 | RW | Line stipple pattern | [Stipple](#stipple-and-line-pattern) |
| 1CD4h | RE_LINE_STATE | 0 | RW | Line stipple position | [Stipple](#stipple-and-line-pattern) |
| 1CD8h+8n | SCISSOR_TL_n | 0 | RW | Auxiliary scissor n top-left, inclusive | [Scissors](#auxiliary-scissors) |
| 1CDCh+8n | SCISSOR_BR_n | 0 | RW | Auxiliary scissor n bottom-right, inclusive | [Scissors](#auxiliary-scissors) |
| 1D00h | PP_LUM_MATRIX | 0 | RW | Bump map luminance scale and offset | [Bump](#bump-mapping-registers) |
| 1D04h+8n | PP_TEX_SIZE_n | 0 | RW | NON_POWER2 size | [NPOT](#pp_tex_size-and-pp_tex_pitch) |
| 1D08h+8n | PP_TEX_PITCH_n | 0 | RW | NON_POWER2 pitch − 32 | [NPOT](#pp_tex_size-and-pp_tex_pitch) |
| 1D24h+4n | PP_CUBIC_FACES_n | 0 | RW | Cube faces 1-4 sizes | [Cube maps](#cube-maps-and-border-colour) |
| 1D38h, 1D3Ch | PP_CHROMA_COLOR, PP_CHROMA_MASK (names ours) | 0 | RW | Texture colour key and its mask, in the texel's format | [PP_MISC](#pp_misc-and-pp_fog_color) |
| 1D40h+4n | PP_BORDER_COLOR_n | 0 | RW | Border colour, ARGB8888 | [Border](#cube-maps-and-border-colour) |
| 1D58h, 1D5Ch | PP_ROT_MATRIX_0, _1 | 0 | RW | Bump map 2×2 matrix, a shared exponent per register | [Bump](#bump-mapping-registers) |
| 1D7Ch | RB3D_STENCILREFMASK | 0 | RW | Stencil reference, mask, write mask | [Depth](#depth-and-stencil) |
| 1D80h | RB3D_ROPCNTL | 0 | RW | Raster operation | [ROP](#rop-plane-mask-and-dither) |
| 1D84h | RB3D_PLANEMASK | 0 | RW | Colour write mask | [ROP](#rop-plane-mask-and-dither) |
| 1D98h-1DACh | SE_VPORT_XSCALE, XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET | 0 | RW | Viewport, IEEE floats | [Viewport](#viewport-z-bias-lines-and-points) |
| 1DB0h, 1DB4h | SE_ZBIAS_FACTOR, SE_ZBIAS_CONSTANT | 0 | RW | Polygon offset, floats | [Viewport](#viewport-z-bias-lines-and-points) |
| 1DB8h | SE_LINE_WIDTH | 0 | RW | Line width, U6.4 | [Viewport](#viewport-z-bias-lines-and-points) |
| 1DBCh | SE_W0_RANGE | 0 | RW | The W buffer's W range, float (name ours) | [Depth](#depth-and-stencil) |
| 1DD0h-1DE0h, 1E00h-1E10h, 1E14h-1E24h | PP_CUBIC_OFFSET_T0_0-4, T1_0-4, T2_0-4 | 0 | RW | Cube face addresses | [Cube maps](#cube-maps-and-border-colour) |
| 2000h | SE_PORT_DATA0 | — | W | Vertex data port for MMIO draws | [MMIO draws](#se_port_data0-and-mmio-draws) |
| 2080h | SE_VTX_FMT | 0 | RW | Vertex format of MMIO draws | [Vertex format](#vertex-format) |
| 2084h | SE_VF_CNTL | 0 | RW | Draw control of MMIO draws; a 3D trigger | [VF_CNTL](#vf_cntl) |
| 2140h | SE_CNTL_STATUS | 0 | RW | Vertex byte swap, TCL bypass | [SE_CNTL_STATUS](#se_cntl_status) |
| 2200h-2284h | SE_TCL_* | — | — | TCL block | [TCL](ati-radeon-tcl.md) |
| 26C0h | RE_TOP_LEFT | 0 | RW | Top-left of the clip window, under SCISSOR_ENABLE | [Window](#clip-window) |
| 26C4h | RE_MISC | 0 | RW | Stipple offsets and bit order | [Stipple](#stipple-and-line-pattern) |
| 26F0h | AUX_SCISSOR_CNTL | 0 | RW | Auxiliary scissor enables and modes | [Scissors](#auxiliary-scissors) |
| 3230h | RB3D_DEPTHCLEARVALUE | 0 | RW | Depth and stencil value of cleared tiles | [HyperZ](#hyperz) |
| 3234h | RB3D_ZMASKOFFSET | 0 | RW | Z-mask offset; drivers write 0 | [HyperZ](#hyperz) |
| 3250h | RB3D_ZCACHE_MODE | 0 | RW | Z cache mode (no fields known) | [Caches](#caches-and-synchronisation) |
| 3254h | RB3D_ZCACHE_CTLSTAT | 0 | W; R bit 31 | Z cache flush, free, busy | [Caches](#caches-and-synchronisation) |
| 3258h | RB3D_DSTCACHE_MODE | 300h | RW | Colour cache mode, shared with 2D | [Caches](#caches-and-synchronisation) |
| 325Ch | RB3D_DSTCACHE_CTLSTAT | 0 | W; R bit 31 | Colour cache flush, free, busy; a 3D trigger | [Caches](#caches-and-synchronisation) |
| 3290h | RB3D_ZPASS_DATA | 0 | RW | Occlusion count; a write sets it | [Occlusion](#occlusion-count) |
| 3294h | RB3D_ZPASS_ADDR | 0 | RW | Writing it stores the count to that MC address; reads what was written | [Occlusion](#occlusion-count) |
| 1810h, 1814h, 181Ch | FOG_3D_TABLE_START, _END, _DENSITY | 0 | RW | Table fog (no driver writes them) | [Fog](#pp_misc-and-pp_fog_color) |
| 1A14h, 1A18h | FOG_TABLE_INDEX, FOG_TABLE_DATA | 0 | RW | The Rage 128's fog table port (Mesa names); no R100 driver writes it | [Fog](#pp_misc-and-pp_fog_color) |
| 1D50h, 1D54h | (none; called FOG_TABLE_INDEX, _DATA here) | 0 | RW; data reads 0 | Fog table port: the index, then an entry [7:0] each data write, the index stepping | [Fog](#pp_misc-and-pp_fog_color) |

Reset is the model's (hardware: undefined, see above). Offsets and names follow Mesa radeon_reg.h, Linux
radeon_drv.h and xf86-video-ati radeon_reg.h; SCISSOR_TL/BR_n and AUX_SCISSOR_CNTL carry their R200 names
(xf86-video-ati `R200_RE_SCISSOR_*`, `R200_RE_AUX_SCISSOR_CNTL`), but Catalyst writes them on the RV100 (trace).
Catalyst 6.2 also writes 1D60h, 2D64h and 3260h, whose meaning is unknown; the model keeps what
is written. The cache CTLSTAT registers read 0 in the model (their flush is done when written), so the DRM's flush,
which polls DC_BUSY until clear, ends at its first read (Linux radeon_cp.c radeon_do_pixcache_flush;
`threed_cache_ctlstat_tests`). The model takes
the FOG_3D_TABLE_* and cube-offset registers as plain storage too.

## Vertex input

### Vertex format

One layout serves the draw packets' VTX_FMT dword, SE_VTX_FMT (`MMIO 2080h`) and the TCL's
SE_TCL_OUTPUT_VTX_FMT (Mesa radeon_reg.h, radeon_context.h). X and Y (two floats) are always present.

| Bit | Field | Dwords | Content |
| --- | --- | --- | --- |
| 0 | W0 | 1 | W or 1/W (SE_COORD_FMT bit 16) |
| 1 | FPCOLOR | 3 | Diffuse R, G, B, floats 0.0-1.0 |
| 2 | FPALPHA | 1 | Diffuse alpha, float |
| 3 | PKCOLOR | 1 | Diffuse, packed bytes (order by VF_CNTL bit 6) |
| 4 | FPSPEC | 3 | Specular R, G, B, floats |
| 5 | FPFOG | 1 | Fog factor, float |
| 6 | PKSPEC | 1 | Specular, packed; the alpha byte is the fog factor |
| 7 | ST0 | 2 | S, T of set 0 |
| 8 | ST1 | 2 | Set 1 |
| 9 | Q1 | 1 | Q of set 1 |
| 10 | ST2 | 2 | Set 2 |
| 11 | Q2 | 1 | Q of set 2 |
| 12 | ST3 | 2 | Set 3 (no unit reads it on the R100) |
| 13 | Q3 | 1 | Q of set 3 |
| 14 | Q0 | 1 | Q of set 0 |
| [17:15] | BLND_WEIGHT_CNT | n | Vertex blend weights (TCL input) |
| 18 | N0 | 3 | Normal (TCL input) |
| [26:19] | — | | Not defined |
| 27 | XY1 | 2 | Second position (tweening, VERTEX_BLEND_SRC) |
| 28 | Z1 | 1 | |
| 29 | W1 | 1 | |
| 30 | N1 | 3 | Second normal: 3 in both Direct3D drivers' tween arrays (traces); the KMS checker counts 1 dword (Linux r100.c) |
| 31 | Z | 1 | Z, float |

A vertex holds its fields in this order, not in bit order. Size = 2 + the dwords of every field set, a dword a
weight.

| Position | Fields | Evidence |
| --- | --- | --- |
| 1 | X, Y | all drivers |
| 2 | Z | all drivers |
| 3 | W0 | Catalyst 6.2 OpenGL (80004087h = X Y Z W R G B A S T Q); Mesa radeon_maos_vbtmp.h |
| 4 | The blend weights | XP 6.13.3276 Direct3D (80008008h = X Y Z weight C); after W0 inferred |
| 5 | N0 | Mesa radeon_maos_vbtmp.h; 7189 Direct3D lit draws of 80040088h draw right with it here |
| 6 | FPCOLOR, then FPALPHA | Catalyst 6.2 OpenGL trace |
| 7 | PKCOLOR | all Direct3D traces |
| 8 | FPSPEC, FPFOG | Mesa's TCL arrays (radeon_maos_arrays.c); `threed_vertex_order_tests` |
| 9 | PKSPEC | Catalyst 6.2 Direct3D (800005C9h), Mesa radeon_swtcl.c |
| 10 | ST0, Q0; ST1, Q1; ST2, Q2; ST3, Q3 | Catalyst 6.2 OpenGL (Q0 after ST0, 80004387h adds S1 T1 Q1); 3DMark99 (three sets) |
| 11 | XY1, Z1, W1, N1 | after PKCOLOR in both Direct3D drivers' tween draws (D8040008h, two arrays of 7 and 6 dwords); after the texture sets inferred |

Vertex formats the traced drivers send:

| VTX_FMT | Layout | Driver |
| --- | --- | --- |
| 80000049h | X Y Z RHW C Spec | model tests (Direct3D style) |
| 80000089h | X Y Z RHW C S T | XP in-box Direct3D; Mesa 7.7.1 on the RV100 (software TCL) |
| 800005C9h | X Y Z RHW C Spec S0 T0 S1 T1 S2 T2 | Catalyst 6.2 Direct3D, 3DMark99 |
| 80004087h | X Y Z W R G B A S T Q | Catalyst 6.2 OpenGL, Quake III |
| 80004387h | as above, then S1 T1 Q1 | Catalyst 6.2 OpenGL, lightmaps |
| 80000001h | X Y Z W | Catalyst 6.2 OpenGL, Z-only quads |
| 80000006h | X Y Z R G B A | 7189 OpenGL box depth clear |
| 80000088h, 80000188h | X Y Z C S T (+ S1 T1) | 7189 OpenGL and Mesa 7.7.1 TCL input |
| 80040088h | X Y Z N C S T | 7189 Direct3D TCL input, 3DMark2000 |
| 80008008h, 80010008h, 80018008h | X Y Z, 1-3 weights, C | XP 6.13.3276 Direct3D TCL input, vertex blending |
| 80048000h | X Y Z weight N | XP 6.13.3276 Direct3D TCL input, lit vertex blending |
| D8040008h | X Y Z N C, X1 Y1 Z1 N1 | XP 6.13.3276 and 7189 Direct3D TCL input, tweening |
| 00008000h | X Y weight | XP 6.13.3276 and 7189 Direct3D: six vertices at one point that set the tween factor |
| 00000080h, 00000180h | X Y S T (+ S1 T1) | xf86-video-ati 6.13.1 EXA and Xv |

### VF_CNTL

The draw control dword of the packets and SE_VF_CNTL (`MMIO 2084h`) (Mesa radeon_reg.h, xf86-video-ati
radeon_reg.h).

| Bits | Field | Meaning |
| --- | --- | --- |
| [3:0] | PRIM_TYPE | [Primitive types](#primitive-types) |
| [5:4] | PRIM_WALK | 0 state (meaning unknown; Linux r100.c refuses it; draws nothing), 1 indices, 2 list (vertices in order), 3 data (vertices in the packet) |
| 6 | COLOR_ORDER | 0: a packed colour is B [7:0], G [15:8], R [23:16], A [31:24]; 1: R, G, B, A from bit 0 |
| 7 | MAOS_ENABLE | Multiple arrays of structures; every R100 Mesa and DRM draw sets it, Catalyst's 25h does not |
| 8 | RADEON_MODE | 1: the Radeon vertex format above; 0: the Rage 128 compatible one (Mesa header) |
| 9 | TCL_ENABLE | The draw runs through the TCL ([TCL](ati-radeon-tcl.md)) |
| 10 | PROG_STREAM_ENA | R200 only (xf86-video-ati header) |
| [15:11] | — | INDEX_SIZE at bit 11 is R200 only |
| [31:16] | NUM_VERTICES | Vertices, or indices for WALK 1 |

VF_CNTL values from traces: 01B4h (triangle list, data, MAOS, Radeon, BGRA: Catalyst Direct3D), 0174h (triangle
list, data, RGBA: Catalyst OpenGL), 03D4h (indices, MAOS, Radeon, RGBA, TCL: 7189 OpenGL), 0354h (indices, Radeon, RGBA,
TCL: Mesa on the R100), 0164h (list, Radeon, RGBA: Mesa on the RV100), 0138h and 01B8h (rectangle list, data:
7189 and xf86-video-ati). The model ignores MAOS and RADEON_MODE.

### Primitive types

| Code | Name | Vertices (DRM, Mesa sanity) | Model |
| --- | --- | --- | --- |
| 0 | NONE | ≥ 1 | nothing |
| 1 | POINT_LIST | ≥ 1 | a point each |
| 2 | LINE_LIST | even | pairs |
| 3 | LINE_STRIP | ≥ 2 | each vertex to the next |
| 4 | TRI_LIST | multiple of 3 | triples |
| 5 | TRI_FAN | ≥ 3 | (0, i, i+1) |
| 6 | TRI_STRIP | ≥ 3 | (i, i+1, i+2) for even i, (i+1, i, i+2) for odd i: the strip's winding, as Mesa's hardware-culled GL strips need (radeon_swtcl.c, radeon_state.c; `threed_strip_winding_tests`) |
| 7 | TRI_TYPE_2 (X: TRIANGLE_FLAG) | — | nothing |
| 8 | RECT_LIST | multiple of 3 | [rectangles](#rectangle-lists) |
| 9 | 3VRT_POINT_LIST | multiple of 3 | nothing |
| 10 | 3VRT_LINE_LIST | multiple of 3 | nothing |
| 11-15 | SPIRIT, LINE_LOOP, QUAD_LIST, QUAD_STRIP, POLYGON | — | nothing; xf86-video-ati header only, Mesa's R100 sanity check rejects codes above 10 |

### SE_COORD_FMT

`MMIO 1C50h` (Mesa radeon_reg.h).

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | VTX_XY_PRE_MULT_1_OVER_W0 | X and Y arrive divided by W: not multiplied by 1/W0 |
| 1 | VTX_Z_PRE_MULT_1_OVER_W0 | Z arrives divided |
| [7:2] | — | |
| [11:8] | VTX_STn_NONPARAMETRIC | Set n's S and T are in texels, not 0.0-1.0 |
| 12 | VTX_W0_NORMALIZE | The W buffer's W divided by SE_W0_RANGE (ATI's drivers, see [Depth](#depth-and-stencil)) |
| [15:13] | — | |
| 16 | VTX_W0_IS_NOT_1_OVER_W0 | W0 holds W; the SE takes 1/W0. Clear: W0 holds 1/W |
| 17, 19, 21, 23 | VTX_STn_PRE_MULT_1_OVER_W0 | Set n's S and T arrive multiplied by 1/W; no driver sets them (`threed_perspective_tests`) |
| 26 | TEX1_W_ROUTING | 1: set 1 divides by its own Q1; 0: by W0 alone |

Traced values: 00000003h (Catalyst and XP Direct3D: screen coordinates, W0 = RHW), 04010000h (Catalyst 6.2 and
7189 OpenGL, Mesa init: clip coordinates divided by the SE, Q1 routed), 00000001h (xf86-video-ati 6.13.1 3D init).

### SE_CNTL

`MMIO 1C4Ch` (Mesa radeon_reg.h).

| Bits | Field | Values |
| --- | --- | --- |
| 0 | FFACE_CULL_DIR | 0 CW, 1 CCW: the winding of a front face |
| [2:1] | BFACE | Back face: 0 cull, 1 points, 2 lines, 3 solid |
| [4:3] | FFACE | Front face, as BFACE |
| 5 | BADVTX_CULL_DISABLE | (Mesa header; not modelled) |
| [7:6] | FLAT_SHADE_VTX | Provoking vertex: 0, 1, 2, 3 the last |
| [9:8] | DIFFUSE_SHADE | 0 solid (RE_SOLID_COLOR), 1 flat, 2 Gouraud |
| [11:10] | ALPHA_SHADE | as DIFFUSE_SHADE |
| [13:12] | SPECULAR_SHADE | as DIFFUSE_SHADE |
| [15:14] | FOG_SHADE | as DIFFUSE_SHADE |
| 16, 17, 18 | ZBIAS_ENABLE_POINT, _LINE, _TRI | Apply the Z bias to that kind |
| 20 | WIDELINE_ENABLE | Lines use SE_LINE_WIDTH |
| 24 | VPORT_XY_XFORM_ENABLE | Apply the X and Y viewport |
| 25 | VPORT_Z_XFORM_ENABLE | Apply the Z viewport |
| 27 | VTX_PIX_CENTER | 0 Direct3D, 1 OpenGL |
| [29:28] | ROUND_MODE | 0 truncate, 1 round, 2 round to even, 3 round to odd (Mesa radeon_reg.h; `threed_snap_tests`) |
| [31:30] | ROUND_PREC | 0 1/16, 1 1/8, 2 1/4, 3 1/2 pixel |

| Value | Decoded | Driver |
| --- | --- | --- |
| 2000AA3Eh | CW, both faces solid, bit 5, Gouraud, D3D centres, round to even, 1/16 | Catalyst 6.2 Direct3D |
| 1B00AADFh | CCW, both solid, flat from the last, Gouraud, viewport XY and Z, GL centres, round, 1/16 | Catalyst 6.2 OpenGL |
| 1B00AAC7h | as 1B00AADFh with front faces culled (its mirrored view) | Catalyst 6.2 OpenGL |
| 4B00AADFh | as 1B00AADFh but truncate, 1/8 | Mesa init |
| 9800021Eh | both solid, Gouraud diffuse, GL centres, round, 1/4 | xf86-video-ati 6.13.1 |

### SE_CNTL_STATUS

`MMIO 2140h` (Mesa radeon_reg.h).

| Bits | Field | Meaning |
| --- | --- | --- |
| [1:0] | VC_SWAP | Vertex data byte swap: 0 none, 1 16-bit, 2 32-bit, 3 half-dword |
| 8 | TCL_BYPASS | Set on chips without TCL by Mesa and xf86-video-ati; 0 on the R100 and RV200. ATI's Windows drivers set it only on the way into VIDEO_POWER_STATE 3-5, on every chip (decompiled) |

A real RV100 read 0 after POST and 100h under X and DRI (Launchpad bug 272991). Mesa sets VC_32BIT_SWAP on a
big-endian host (radeon_state_init.c), whose vertex arrays it fills in host order: the model swaps the vertex dwords
read from memory (2Fh arrays, 23h) by VC_SWAP, as RBBM_GUICNTL's swaps go, and not a packet's own vertices, which
come through the CP's swap. It does not act on TCL_BYPASS.

### SE_PORT_DATA0 and MMIO draws

Without the CP a driver writes SE_VTX_FMT, then SE_VF_CNTL with WALK 3, then every vertex dword to SE_PORT_DATA0
(`MMIO 2000h`) (xf86-video-ati radeon_exa_render.c and radeon_textured_videofuncs.c, MMIO path; DirectFB's radeon
driver does the same). SE_VF_CNTL is a 3D trigger register (M6 RRG pp. 2-80 to 2-81). The model starts a draw at
each SE_VF_CNTL with WALK 3, of its count of SE_VTX_FMT's vertices, and draws it at the last dword written to
SE_PORT_DATA0; a new SE_VF_CNTL drops a draw not yet whole.

### Viewport, Z bias, lines and points

| Register | Format | Use |
| --- | --- | --- |
| SE_VPORT_XSCALE, XOFFSET (1D98h, 1D9Ch) | float | X = x·XSCALE + XOFFSET under VPORT_XY |
| SE_VPORT_YSCALE, YOFFSET (1DA0h, 1DA4h) | float | Y = y·YSCALE + YOFFSET under VPORT_XY |
| SE_VPORT_ZSCALE, ZOFFSET (1DA8h, 1DACh) | float | Z = z·ZSCALE + ZOFFSET under VPORT_Z |
| SE_ZBIAS_FACTOR (1DB0h) | float | Times a triangle's depth slope |
| SE_ZBIAS_CONSTANT (1DB4h) | float | Added in depth units (0.0-1.0) |
| SE_LINE_WIDTH (1DB8h) | U6.4 in [9:0], 1.0 = 10h | Width with WIDELINE_ENABLE |

Mesa's window viewport (radeon_state.c): XSCALE = w/2, XOFFSET = x + w/2 + 0.125, YSCALE = −h/2, YOFFSET =
window height − (y + h/2) + 0.125, ZSCALE and ZOFFSET from the depth range (0.5 and 0.5 for 0 to 1, as Catalyst and
the 7189 driver write). Mesa's ZBIAS_FACTOR is glPolygonOffset's factor and ZBIAS_CONSTANT its units divided by the
depth buffer's maximum. Mesa sets WIDELINE_ENABLE only for widths above 1.0. No register sets a point size; Mesa
offers no wide points, and the model draws points one pixel wide.

## Draw packets

A type-3 header is C0000000h | (count − 1) << 16 | opcode << 8; payload dwords are numbered from [0]
([CP](ati-radeon-cp.md)). The CP hands each type-3 packet to the 3D engine first; opcodes it does not take go to
the 2D engine ([2D](ati-radeon-2d.md)).

| Opcode | Name | Payload | Users | Model |
| --- | --- | --- | --- | --- |
| 23h | 3D_RNDR_GEN_INDX_PRIM | [0] MC address of whole vertices, [1] the highest index (the DRM checker's bound, Linux r100.c), [2] VTX_FMT, [3] VF_CNTL, [4..] indices for WALK 1 | Mesa 7.7.1, every draw ([1] = 0 in the trace, and it draws) | stride = vertex size; [1] ignored |
| 25h | (no open-source name) | as 29h | Catalyst 6.2 OpenGL, every draw; 7189 OpenGL non-TCL draws; XP Catalyst 6.11 menu fade | as 29h |
| 26h | WAIT_FOR_IDLE | one dword: 0 before the XP 2D driver's SCRATCH_REG0-1 fence (sub_360DA), 11111111h after XP Direct3D's FastZClear and in ATI's OpenGL | ATI's XP 2D, Direct3D and OpenGL drivers; DRM allows it | nothing more: the CP holds every packet until the engines are done (`wait_for_idle_tests`) |
| 28h | 3D_DRAW_VBUF | [0] VTX_FMT, [1] VF_CNTL, [2..] indices for WALK 1 | Mesa non-legacy path (WALK 2); 7189 OpenGL with WALK 1 and indices | vertices from the 2Fh arrays |
| 29h | 3D_DRAW_IMMD | [0] VTX_FMT, [1] VF_CNTL (WALK 3), [2..] vertices; count = 2 + n·size | Catalyst and XP Direct3D, DRM depth clear, xf86-video-ati | as given |
| 2Ah | 3D_DRAW_INDX | [0] VTX_FMT, [1] VF_CNTL (WALK 1), [2..] indices; count = 2 + ceil(n/2) | Mesa; 7189 Direct3D | vertices from the 2Fh arrays |
| 2Fh | 3D_LOAD_VBPNTR | [0] array count, then per pair of arrays a size/stride dword and two addresses | 7189; Catalyst 6.2 loads but never draws from them | up to 12 arrays |
| 32h | 3D_CLEAR_ZMASK | [0] first, [1] count, [2] mask | Catalyst 6.2, 7189, DRM | fills the depth ([HyperZ](#hyperz)) |
| 33h | INDX_BUFFER | [0] & 8000FFFFh = 80000810h, [1] address, ... | DRM: R200 only | not taken (`threed_r200_packets_tests`) |
| 34h-36h | 3D_DRAW_VBUF_2, _IMMD_2, _INDX_2 | as 28h-2Ah without VTX_FMT | DRM refuses them with R100 microcode | not taken (`threed_r200_packets_tests`) |
| 37h | 3D_CLEAR_HIZ | [0] first, [1] count (DRM 3CC0h), [2] mask | DRM: R200 microcode only ("r100 ... have no high-level z-buffer") | not taken, the depth kept (`threed_r200_packets_tests`) |

Sources: Linux radeon_drv.h, radeon_state.c (radeon_check_and_fixup_packet3), r100d.h and r100.c; Mesa
radeon_ioctl.c and radeon_sanity.c; traces. Mesa puts a type-2 packet ahead of each type-3; Mesa 7.7.1 under KMS
follows each draw with a NOP (10h) holding its relocation, which the kernel leaves in the stream (trace). Mesa sends
at most 300 indices a packet; a packet is at most 4096 dwords; coordinates stay within 2048×2048 (xf86-video-ati
radeon_exa_render.c).

### Indices and arrays

Indices are 16-bit, two to a dword, the first in [15:0] (Mesa EMIT_TWO_ELTS). A WALK 1 draw uses
min(NUM_VERTICES, 2 × index dwords) of them (model).

3D_LOAD_VBPNTR:

| Dword | Content |
| --- | --- |
| [0] | Array count in [13:0] (the DRM masks [15:14] off and allows 12 arrays; KMS uses [4:0], up to 16) |
| [1 + 3k] | Arrays 2k and 2k+1: size [7:0], stride [15:8], size [23:16], stride [31:24], all in dwords |
| [2 + 3k] | MC address of array 2k |
| [3 + 3k] | MC address of array 2k+1 (absent for an odd last array) |

Total dwords = 1 + 3·floor(n/2) + 2·(n mod 2). Vertex i is the size dwords at address + i·stride·4 of each array,
the arrays one after another; together they must give the VTX_FMT layout. Mesa loads one array
(`1, size | size << 8, address`); the 7189 driver loads position (3 dwords), PKCOLOR (1) and ST0 (2) apart. The
model reads 0 for dwords no array gives.

### Rectangle lists

A RECT_LIST rectangle is three corners; the fourth completes a parallelogram. The drivers list the corners in
different orders, with the right angle first or in the middle:

| Driver | Corners |
| --- | --- |
| Linux DRM depth clear (radeon_state.c) | (x1, y1), (x1, y2), (x2, y2) |
| Windows XP in-box Direct3D (trace) | (x2, y1), (x1, y1), (x1, y2) |
| 7189 OpenGL box depth clear (trace) | (x1, y1), (x1, y2), (x2, y1) |
| xf86-video-ati 6.13.1 EXA composite and Xv | (x1, y2), (x2, y2), (x2, y1) |

The model takes the right angle as the corner opposite the longest edge, mirrors it across that edge for the
fourth corner, every attribute alike (d = a + b − e), and draws (c0, c1, c2) and (c[r+2], c[r+1], d), r the
right angle's index. This fills each traced rectangle exactly (`threed_rect_tests`).

## Rasterizer

### Clip window

| Register | Bits | Meaning |
| --- | --- | --- |
| RE_TOP_LEFT (26C0h) | [10:0] left, [26:16] top | Inclusive top-left; applies only while PP_CNTL SCISSOR_ENABLE (bit 1) is set |
| RE_WIDTH_HEIGHT (1C44h) | [10:0] right, [26:16] bottom | Inclusive bottom-right; always applies |

Despite its name RE_WIDTH_HEIGHT holds the last pixel: the DRM and Mesa write ((y2 − 1) << 16) | (x2 − 1), and X
initialisation writes 07FF07FFh (Linux radeon_state.c, Mesa radeon_state_init.c); xf86-video-ati 6.13.1's EXA
writes the width and height themselves, one pixel past. RE_TOP_LEFT is ignored without SCISSOR_ENABLE: under
3DMark 2000 Game 2 on the 7200 the XP drivers (in-box, Catalyst 6.11 and 6.13.3276) draw with PP_CNTL 1032h and an
81×81 window, then the scene with PP_CNTL 1030h, RE_TOP_LEFT left at that window's corner and RE_WIDTH_HEIGHT
02FF03FFh, and expect the whole 1024×768 frame (traces). The xf86-video-ati r200 code clears SCISSOR_ENABLE to avoid
writing RE_TOP_LEFT (commit 9243791322). Mesa sets SCISSOR_ENABLE in every PP_CNTL and writes both. The Linux DRM's
depth clear writes RE_TOP_LEFT with PP_CNTL 0, which suggested RE_TOP_LEFT always clips; the traces decide.
Neither register bounds 3D_CLEAR_ZMASK ([HyperZ](#hyperz)).

### Auxiliary scissors

| Register | Bits | Meaning |
| --- | --- | --- |
| SCISSOR_TL_n (1CD8h + 8n) | [10:0] x, [26:16] y | Inclusive top-left of scissor n (0-2) |
| SCISSOR_BR_n (1CDCh + 8n) | [10:0] x, [26:16] y | Inclusive bottom-right |
| AUX_SCISSOR_CNTL (26F0h) | [26:24] EXCLUSIVE_n, [30:28] SCISSOR_ENABLE_n | Enable scissor n; with EXCLUSIVE_n draw only outside it |

Catalyst 6.2 on the RV100 writes SCISSOR_BR_0 017F01FFh (511, 383 for 512×384) with AUX_SCISSOR_CNTL 10000000h
(trace). Field layout: xf86-video-ati radeon_reg.h (R200 names), model. The Rage 128-era AUX_SC_CNTL at
`MMIO 1660h` (AUX1-3_SC_EN, modes; xf86-video-ati) is a different register, written 0 by X; it belongs to the 2D
engine ([2D](ati-radeon-2d.md)).

### Stipple and line pattern

| Register | Bits | Meaning (Mesa radeon_reg.h, Linux radeon_state.c) |
| --- | --- | --- |
| RE_STIPPLE_ADDR (1CC8h) | [4:0] | The polygon stipple RAM row RE_STIPPLE_DATA writes next; drivers write 0 |
| RE_STIPPLE_DATA (1CCCh) | [31:0] | Port; each write moves the index on (modelled; reads 0) |
| RE_MISC (26C4h, 1CC4h) | [4:0] X offset, [12:8] Y offset, 16 bit order (0 little, 1 big) | Stipple alignment |
| RE_LINE_PATTERN (1CD0h) | [15:0] pattern, [23:16] repeat count, [27:24] start, 28 bit order, 29 auto reset | Line stipple; Mesa default 0001FFFFh |
| RE_LINE_STATE (1CD4h) | [3:0] current pointer, [15:8] current count | Mesa default 00000100h |

PP_CNTL STIPPLE_ENABLE (bit 0) and PATTERN_ENABLE (bit 2) turn them on. The model draws both.

A stippled pixel is kept where RAM row `(y + Y_OFFSET) & 31` has column `(x + X_OFFSET) & 31`'s bit set: bit c for
column c, or bit 31 − c in big bit order. x and y are the colour buffer's. Method: ATI's XP OpenGL driver
(6.13.3276's atioglxx.dll, decompiled) and Mesa both place the pattern exactly only under this rule:

- ATI OpenGL writes RE_MISC only at 1CC4h, in one type-0 packet with RE_STIPPLE_ADDR, and never 26C4h. It writes
  the offsets negated: −left and −bottom of the window for glPolygonStipple, its rows turned over; −left and −top of
  the bitmap for glBitmap, which it draws as a stippled quad. It sets big order and packs row bytes big-endian.
  The rows go to the port in one ONE_REG_WR burst.
- Mesa writes RE_MISC only at 26C4h, 00010000h (big order, no offsets), and never 1CC4h. It turns the rows over
  and leaves the window offsets as a FIXME.
- ATI Direct3D (ati3d1ag, decompiled) maps D3DRS_STIPPLEDPOLYGON to STIPPLE_ENABLE. It loads
  STIPPLEPATTERN00-31 with RE_STIPPLE_ADDR 0, then 32 single writes to the port. It writes RE_MISC at neither
  address.

Both drivers get their big order only if the hardware has one register at both addresses, so the model aliases
1CC4h to RE_MISC (inferred).

A line's pixel i, walked from its first vertex, clipped or not, is drawn where the pattern bit at pointer p is set:
bit p, or bit 15 − p in big order. Each pointer holds for the repeat count of pixels (0 means 256), then moves on,
back to 0 after 15. A line starts at RE_LINE_STATE's pointer and count, or at the start pointer under auto reset,
and leaves its place in RE_LINE_STATE. Wide lines step by their major pixels. Method: ATI's XP drivers
(6.13.3276, decompiled) and Mesa:

- ATI OpenGL writes glLineStipple's pattern and factor (256 as 0) to RE_LINE_PATTERN. Before each line primitive it
  sends RE_LINE_PATTERN and RE_LINE_STATE in one two-register packet (10734h), auto reset set for GL_LINES and
  clear for strips and loops, RE_LINE_STATE's bits [3:0] cleared and its count byte 1.
- Mesa resets RE_LINE_STATE to pointer 0, count 1; r200 sets auto reset for GL_LINES alone.
- ATI Direct3D writes D3DRS_LINEPATTERN's pattern and repeat (256 as 0) and PATTERN_ENABLE, and turns it off for
  a repeat of 0 or over 256 or a pattern of FFFFh. It writes neither RE_LINE_STATE nor the top byte, which its
  init sets to auto reset, start 0 (InitHWRegistersToD3DRenderStates): every Direct3D line, in lists and strips,
  starts the pattern again. Windows 98's 4.13.7189 sends 200200F3h for pattern F3h, repeat 2 (trace).

Count n as the pointer's n-th pixel is inferred: both drivers reset it to 1, and GL holds the first bit for the
whole factor.

## Pixel pipe

### PP_CNTL

`MMIO 1C38h` (Mesa radeon_reg.h). It is a 3D trigger register (M6 RRG pp. 2-80 to 2-81).

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | STIPPLE_ENABLE | Polygon stipple |
| 1 | SCISSOR_ENABLE | RE_TOP_LEFT clips ([Clip window](#clip-window)) |
| 2 | PATTERN_ENABLE | Line pattern |
| 3 | SHADOW_ENABLE | Shadow (depth texture) compare, PP_MISC [22:20] |
| [7:4] | TEX_n_ENABLE | Texture unit n; bit 7 (unit 3) does not exist on the R100 |
| [15:12] | TEX_BLEND_n_ENABLE | Blend stage n; bit 15 unused |
| 20 | PLANAR_YUV_ENABLE | Units 1 and 2 give unit 0 its U and V ([planar YUV](#yuv-textures)) |
| 21 | SPECULAR_ENABLE | Add the specular colour after the stages |
| 22 | FOG_ENABLE | Fog |
| 23 | ALPHA_TEST_ENABLE | Alpha test, PP_MISC |
| [25:24] | ANTI_ALIAS | 0 none, 1 lines, 2 polygons, 3 both ([Anti-aliasing](#anti-aliasing)) |
| 26 | BUMP_MAP_ENABLE | Unit 2's du/dv texel moves BUMPED_MAP's coordinates ([bump](#bump-mapping-registers)) |
| [28:27] | BUMPED_MAP | Unit whose coordinates the bump map moves: 0 or 1 in ATI's draws |
| 29, 30 | TEX_3D_ENABLE_0, _1 | Volume textures on units 0, 1 |
| 31 | MC_ENABLE | (Mesa header; meaning unknown) |

Traced values: 1012h, 1032h, 1030h (Catalyst, XP), 3032h and 3070h in 3DMark 2000, Quake III and DxDiag; 1010h and
00107070h (xf86-video-ati Xv); 2 (Mesa init); 0 (DRM depth clear). Mesa draws untextured primitives with every
TEX and TEX_BLEND enable clear (radeon_texstate.c), so with no stage enabled the diffuse colour goes on.

### Anti-aliasing

Mesa sets ANTI_ALIAS 1 for GL_LINE_SMOOTH and 2 for GL_POLYGON_SMOOTH (radeon_state.c, radeonEnable) and has no
case for GL_POINT_SMOOTH. ATI's XP OpenGL driver (6.13.3276, decompiled) builds the field from the same two enables,
lines only under its enableAALines option (on by default, `__ATI_ENABLE_AALINES` overrides it); with line smoothing
it writes SE_LINE_WIDTH as the width × 16 and sets WIDELINE_ENABLE for any width but 1.0, without it the rounded
width. Neither driver touches the blend: GL weighs the fragment's alpha by its coverage and the application's blend
applies it (SRC_ALPHA, ONE_MINUS_SRC_ALPHA for lines; SRC_ALPHA_SATURATE, ONE for polygons; OpenGL 1.5,
"Antialiasing Application"). ATI's XP Direct3D driver never sets the field: D3DRS_EDGEANTIALIAS goes to an empty
handler, and D3DRS_ANTIALIAS draws the scene into supersampled surfaces (Rend2Reg_ANTIALIAS, EnableAARendering).

The model is gfx3d's smoothing (gfx3d G35): ANTI_ALIAS 1 smooths lines, 2 triangles and rectangles, 3 both; each
pixel the primitive holds any of a 4×4 grid of samples of draws, its alpha weighed by the samples held, before the
alpha test and the blend. Points stay one whole pixel. The grid and the rounding are gfx3d's; that the chip weighs
the alpha as GL does is inferred from the drivers passing GL's enables straight to the field
(`threed_anti_alias_tests`).

### Texture unit registers

Unit n's six registers are at 1C54h + 18h·n (TXFILTER, TXFORMAT, TXOFFSET, TXCBLEND, TXABLEND, TFACTOR): unit 0 at
1C54h-1C68h, unit 1 at 1C6Ch-1C80h, unit 2 at 1C84h-1C98h. PP_TEX_SIZE_n and PP_TEX_PITCH_n are at 1D04h + 8n and
1D08h + 8n, PP_CUBIC_FACES_n at 1D24h + 4n, PP_BORDER_COLOR_n at 1D40h + 4n.

### PP_TXFILTER

| Bits | Field | Meaning (Mesa radeon_reg.h, radeon_tex.c) |
| --- | --- | --- |
| 0 | MAG_FILTER | 0 nearest, 1 linear |
| [4:1] | MIN_FILTER | [Filter codes](#filters-lod-and-wraps) |
| [7:5] | MAX_ANISO | 0 1:1, 1 2:1, 2 4:1, 3 8:1, 4 16:1; read with MIN_FILTER 8-11 ([anisotropy](#filters-lod-and-wraps)) |
| [15:8] | LOD_BIAS | Signed; −1.0 to just under 4.0 ([LOD bias](#filters-lod-and-wraps)) |
| [19:16] | MAX_MIP_LEVEL | Levels beyond the base (Mesa writes the level count − 1) |
| 20 | YUV_TO_RGB | Convert 4:2:2 or planar YUV texels to RGB |
| 21 | YUV_TEMPERATURE | 0 cool, 1 hot |
| 22 | WRAPEN_S | Direct3D's texture wrap of S: ATI's XP Direct3D driver sets it for D3DRS_WRAPn's U on unit n ([wraps](#filters-lod-and-wraps)) |
| [25:23] | CLAMP_S | [Wrap codes](#filters-lod-and-wraps) |
| 26 | WRAPEN_T | The same of T, for D3DRS_WRAPn's V |
| [29:27] | CLAMP_T | As CLAMP_S |
| 31 | BORDER_MODE | 0 OpenGL, 1 Direct3D (Mesa sets it for GL_CLAMP_TO_BORDER and GL_MIRROR_CLAMP_TO_BORDER, radeonSetTexWrap; ATI's XP Direct3D driver on every unit) |

xf86-video-ati's Xv writes 11100003h: linear, clamp to the last texel, YUV_TO_RGB.

### PP_TXFORMAT

| Bits | Field | Meaning (Mesa radeon_reg.h, radeon_texstate.c) |
| --- | --- | --- |
| [4:0] | FORMAT | [Texel formats](#texel-formats) |
| 5 | APPLE_YUV_MODE | |
| 6 | ALPHA_IN_MAP | The texels carry alpha; clear: alpha reads 1 (except I8, below) |
| 7 | NON_POWER2 | Size from PP_TEX_SIZE, pitch from PP_TEX_PITCH, one level |
| [11:8] | WIDTH | log2 width |
| [15:12] | HEIGHT | log2 height |
| [19:16] | F5_WIDTH | log2 width of cube face 5 |
| [23:20] | F5_HEIGHT | log2 height of cube face 5 |
| [25:24] | ST_ROUTE | Coordinate set the unit reads: 0-2; Mesa and X write the unit number, X's planar U and V read set 1 |
| [27:26] | ENDIAN | 0 none, 1 16-bit, 2 32-bit, 3 half-dword swap of the texels' bytes, as the [endian swaps](#endian-swaps) |
| 28 | ALPHA_MASK_ENABLE | |
| 29 | CHROMA_KEY_ENABLE | The unit's texels are keyed ([PP_MISC](#pp_misc-and-pp_fog_color)) |
| 30 | CUBIC_MAP_ENABLE | ATI's XP Direct3D driver sets it (C0555506h); Mesa: "fglrx does not set it" |
| 31 | PERSPECTIVE_ENABLE | Divide S and T by Q per pixel; every Catalyst and Mesa unit sets it |

Traced values: 80008803h (256×256 ARGB1555, XP in-box on AGP memory), 86h and C6h (NON_POWER2 ARGB8888), 8Ah and
8Bh (NON_POWER2 VYUY422, YVYU422), Mesa init 80002200h | n << 24.

### Texel formats

| Code | Format | Bytes | Expansion | Model |
| --- | --- | --- | --- | --- |
| 0 | I8 | 1 | (I, I, I, I) with or without ALPHA_IN_MAP | drawn |
| 1 | AI88 | 2 | luminance and alpha | drawn |
| 2 | RGB332 | 1 | | drawn |
| 3 | ARGB1555 | 2 | | drawn |
| 4 | RGB565 | 2 | | drawn |
| 5 | ARGB4444 | 2 | | drawn |
| 6 | ARGB8888 | 4 | B in byte 0 | drawn |
| 7 | RGBA8888 | 4 | R in byte 3, A in byte 0; Mesa maps A8B8G8R8 and R8G8B8A8 here, but picks ARGB8888 for every 8888 texture ("r100 can only do this") | drawn (`threed_rgba8888_tests`) |
| 8 | Y8 | 1 | (Y, Y, Y, 1) | drawn |
| 9 | — | | KMS checker: invalid | not drawn |
| 10 | VYUY422 | 2 | bytes Y0 U Y1 V; X uses it for YUY2 | drawn |
| 11 | YVYU422 | 2 | bytes U Y0 V Y1; X uses it for UYVY | drawn |
| 12 | DXT1 | 8 a 4×4 block | KMS: at least 4 blocks wide | drawn |
| 13 | — | | KMS checker: invalid | not drawn |
| 14 | DXT23 | 16 a block | KMS: at least 2 blocks wide | drawn as DXT3 (`threed_dxt35_tests`) |
| 15 | DXT45 | 16 a block | KMS: at least 2 blocks wide | drawn as DXT5 (`threed_dxt35_tests`) |
| 16, 17 | SHADOW16, SHADOW32 | 2, 4 | depth textures | not drawn |
| 18 | DUDV88 | 2 | bump map (Mesa name) | drawn as 20 |
| 19 | LDUDV655 | 2 | bump map with a luminance (Mesa name) | not drawn |
| 20 | LDUDUV8888 (Mesa) | 2 | du in byte 0, dv in byte 1: ATI's XP driver stores V8U8 under it ([bump](#bump-mapping-registers)) | drawn |
| 21 | L6V5U5 (ATI) | 2 | du [4:0], dv [9:5], two's complement, luminance [15:10] ([bump](#bump-mapping-registers)) | drawn (`threed_bump_luminance_tests`) |
| 22 | X8L8V8U8 (ATI) | 4 | | not drawn |

Sources: Mesa radeon_reg.h, radeon_tex.h and radeon_texstate.c (alpha forced to 1 without ALPHA_IN_MAP, which "doesn't
work for luminance textures realized with I8 and ALPHA_IN_MAP not set"); xf86-video-ati radeon_exa_render.c (I8 with
ALPHA_IN_MAP), radeon_reg.h (Y8) and radeon_textured_videofuncs.c (YUY2, UYVY); Linux r100.c (sizes). Codes 21 and 22:
the surface tables of ATI's Direct3D drivers (XP 6.13.3276, Windows 98 4.13.7189, decompiled) map V8U8, L6V5U5 and
X8L8V8U8 to 20, 21 and 22. Neither driver enumerates L6V5U5, so no trace holds 21 and its layout is Direct3D's
(inferred).

### PP_TXOFFSET

| Bits | Field | Meaning (Mesa radeon_reg.h) |
| --- | --- | --- |
| [1:0] | ENDIAN | 0 none, 1 byte, 2 word, 3 half-dword swap: taken as TXFORMAT's codes (inferred) |
| 2 | MACRO_TILE | Levels whose rows fill 256 bytes are macro tiled |
| [4:3] | MICRO_TILE | 0 linear, 1 TILE_X2, 2 TILE_OPT: smaller levels are micro tiled |
| [31:5] | OFFSET | MC address of level 0, 32-byte aligned |

Catalyst and the XP in-box driver set bits 2 and 3 (macro and micro, e.g. E01DB00Ch for a DXT1 texture); the 7189
Direct3D driver's micro-tiled RGB565 shadow texture is at E309F008h (traces). A TXOFFSET outside MC_FB_LOCATION's
window reads system memory through the AGP aperture or the PCI GART ([Bus and memory](ati-radeon-bus.md)); the XP
in-box driver on the 7200 puts a texture at E884D000h in the AGP window (trace).

### PP_TEX_SIZE and PP_TEX_PITCH

| Register | Bits | Meaning (Mesa radeon_reg.h, xf86-video-ati) |
| --- | --- | --- |
| PP_TEX_SIZE_n | [10:0] width − 1, [26:16] height − 1, 30 SIGNED_RGB, 31 SIGNED_ALPHA | Used with NON_POWER2 |
| PP_TEX_PITCH_n | [13:5] | Row pitch in bytes − 32, a multiple of 32; every driver writes pitch − 32 |

XP Catalyst 6.11's menu fade samples an ARGB8888 NON_POWER2 texture with TEX_SIZE 006F017Fh (384×112) (trace).

No driver sets SIGNED_RGB or SIGNED_ALPHA: Mesa writes PP_TEX_SIZE for NON_POWER2 textures only, ATI's drivers for
every texture, sizes alone (traces). The model reads them for any texture as gfx3d's signed channels: a byte b, two's
complement, reads as (b + 128) / 255, so −128 is 0, 0 is one half and 127 is 1, the DOT3 bias taking it back to
−1..1. That the bits apply without NON_POWER2, and how the stages read such a texel, are inferred
(`threed_signed_texel_tests`).

### Cube maps and border colour

PP_CUBIC_FACES_n holds log2 width and height of faces 1-4: [3:0], [7:4] face 1; [11:8], [15:12] face 2; [19:16],
[23:20] face 3; [27:24], [31:28] face 4. Face 0 takes TXFORMAT's size and face 5 its F5 fields. Faces 0-4 lie at
PP_CUBIC_OFFSET_Tn_0-4 (bits [31:5]) and face 5 at PP_TXOFFSET_n, its tiling bits for every face (Mesa
radeon_state_init.c; XP 6.13.3276 trace and video memory). Mesa clears CUBIC_MAP_ENABLE on a disabled unit 2 because
leaving it set breaks every other mip level on unit 0 (hardware bug, Mesa radeon_texstate.c). PP_BORDER_COLOR_n is
ARGB8888 (Mesa radeonPackColor).

The XP Direct3D driver (6.13.3276) for a 32x32 ARGB8888 cube map, one level, from a probe that draws it with each
face's directions, the edges between faces and Direct3D's texgen modes (trace, then video memory read at the faces'
addresses):

| Register | Value | Meaning |
| --- | --- | --- |
| TXFORMAT_0 | C0555506h | ARGB8888, 32x32, F5 32x32, CUBIC_MAP_ENABLE, PERSPECTIVE_ENABLE |
| TXFILTER_0 | 91000000h, 91000003h | CLAMP_S and CLAMP_T 2, BORDER_MODE Direct3D; nearest, then linear |
| TXOFFSET_0 | E3FB8008h | Face 5 (−Z), micro tiled |
| CUBIC_FACES_0 | 55555555h | Faces 1-4 32x32 |
| CUBIC_OFFSET_T0_0-4 | E3FBD000h down to E3FB9000h | Faces 0-4 (+X, −X, +Y, −Y, +Z), 4 KB apart, descending |
| PP_MISC | 00030700h | RIGHT_HAND_CUBE clear (Direct3D) |
| OUTPUT_VTX_FMT | 00004089h | ST0 and Q0: the direction's third component rides in Q0 |

The Windows 98 driver (4.13.7189) writes the same values, TEXTURE_PROC_CTL and OUTPUT_VTX_SEL too, but lays the
faces out ascending, 8 KB apart: CUBIC_OFFSET_T0_0-4 E3000000h up to E3008000h, TXOFFSET_0 E300A008h (trace).

Direct3D's and GL's face tables agree, so what RIGHT_HAND_CUBE changes on the chip is not known (not read). The model
draws a cube map as gfx3d's: the unit's S, T and Q, times 1/W as the setup engine leaves them, are the direction,
interpolated as they are; the face is that of its largest component, x before y before z on a tie, at GL's face
coordinates, sampled with the unit's filters and wraps, no filter reading across faces. Every face holds a whole chain
of TXFORMAT's size, laid out as a texture's. The faces are read as one span, from the lowest to past the highest face's
chain.

No driver writes faces of different sizes: Mesa and ATI's XP driver write every face at TXFORMAT's size. When F5 or a
CUBIC_FACES field differs from TXFORMAT's size, the model samples each face at its own size, level 0 only, laid out as
a texture of that size: rows padded to 32 bytes, or macro or micro tiles by its own width under TXOFFSET's tiling, each
face read through a texel order of its own (gfx3d's `face_order`; `threed_cube_face_size_tests`). PP_CUBIC_OFFSET holds
bits [31:5] alone (Mesa radeon_reg.h), the XP driver's micro tiled faces carry no tile bits there, and Linux 6.12's
r100_packet0_check sets TXOFFSET's tile bits from the buffer's while it relocates the face addresses as written. That
a face of its own size is laid out as a texture of that size is inferred.

### Blend stages

Stage n runs while PP_CNTL TEX_BLEND_n_ENABLE is set. PP_TXCBLEND_n (Mesa radeon_reg.h):

| Bits | Field | Meaning |
| --- | --- | --- |
| [4:0] | COLOR_ARG_A | Colour argument code (below) |
| [9:5] | COLOR_ARG_B | |
| [14:10] | COLOR_ARG_C | |
| 15, 16, 17 | COMP_ARG_A, _B, _C | Use 1 − the argument |
| [20:18] | BLEND_CTL | 0 ADD, 1 SUBTRACT, 2 ADDSIGNED, 3 BLEND, 4 DOT3 |
| [22:21] | SCALE | 0 ×1, 1 ×2, 2 ×4 |
| 23 | CLAMP_TX | Clamp the result to 0.0-1.0 |
| [27:24] | T0-T3_EQ_TCUR | The stage's output goes to Tn as well as on (xf86-video-ati radeon_reg.h names); ATI's XP Direct3D driver sets one of bits 24-26 for D3DTA_TEMP (decompiled, not traced). Modelled for T0-T2 in both registers; T3 open |

PP_TXABLEND_n has 4-bit alpha arguments at [3:0], [7:4], [11:8] and the same COMP_ARG, BLEND_CTL, SCALE and CLAMP_TX
bits. DOT_ALPHA_DONT_REPLICATE is bit 12 in Mesa's header and bit 9 in xf86-video-ati's and the kernel's, where it
would fall in ALPHA_ARG_C. Mesa sets bit 12 for GL_DOT3_RGB, the alpha its own, and leaves it clear for GL_DOT3_RGBA,
the alpha the sum (radeon_texstate.c). ATI's Direct3D drivers set it in a DOTPRODUCT3 stage's alpha unit (00811001h),
so that unit's alpha stays its ALPHAOP's (traces).

T0-T3_EQ_TCUR sits in TXABLEND too. ATI's XP Direct3D driver writes a stage's D3DTA_TEMP result through one bit, the
stage's own texture register or the highest one free, and reads TEMP as that Tn after it: colour codes 10, 12, 14,
alpha codes 5, 6, 7 (GetColorBlenderOutputReg, GetAlphaBlenderOutputReg). It reads CURRENT after a TEMP stage as the
diffuse colour or a register it saved the stage before into, so the stage's output is CURRENT too. The model writes
the output to CURRENT and to each Tn whose bit is set, colour and alpha apart; later reads of Tn get it, not the
texel. Such stages run on gfx3d's register combiners.

| Colour code | Argument | Alpha code | Argument |
| --- | --- | --- | --- |
| 0 | zero | 0 | zero |
| 2, 3 | current colour, alpha | 1 | current alpha |
| 4, 5 | diffuse colour, alpha | 2 | diffuse alpha |
| 6, 7 | specular colour, alpha | 3 | specular alpha |
| 8, 9 | TFACTOR colour, alpha | 4 | TFACTOR alpha |
| 10, 11 | T0 colour, alpha | 5 | T0 alpha |
| 12, 13 | T1 colour, alpha | 6 | T1 alpha |
| 14, 15 | T2 colour, alpha | 7 | T2 alpha |
| 16, 17 | T3 colour, alpha | 8 | T3 alpha |

"Current" is the previous enabled stage's output, the diffuse colour in the first stage; colour and alpha are two
chains, so a colour stage's current alpha is the alpha stage before's (the model; ATI's drivers fold colour and alpha
apart, [Drivers](ati-radeon-drivers.md#3d-use-2)). PP_TFACTOR_n is the stage's constant, ARGB8888. Mesa's default
stage is a pass-through: TXCBLEND 00800800h (C = current), TXABLEND 00800100h. Arithmetic: [Blend stage
arithmetic](#blend-stage-arithmetic).

| TXCBLEND | Decoded | Driver |
| --- | --- | --- |
| 0080008Ah | T0 colour × diffuse | model tests, Catalyst-style modulate |
| 00800182h | current × T1 colour | second stage of a lightmap |
| 0081300Ah | T0 × 1 + T1 | 3DMark 2000 (13% of its draws) |
| 0081080Eh | T2 × 1 + current | 3DMark 2000's multi-texturing fill rate test, stage 1 after 0081300Ah: T0 + T1 + T2 |
| 0080308Ah | T0 × diffuse + T1 | ATI's Direct3D drivers: MODULATE, then ADD of CURRENT, in one unit |
| 0080004Eh | T2 × current | their third Direct3D stage, on unit 1 |
| 008C25C2h | current to T2 by TFACTOR alpha | their BLENDFACTORALPHA |
| 00D0004Eh | DOT3 of T2 and current, ×4 | their DOTPRODUCT3 |
| 0081000Ah | T0 × 1 | replace |
| 00800800h | 0 × 0 + current | Mesa pass-through |
| C = T0_COLOR, A = B = 0, CLAMP_TX | T0 | xf86-video-ati Xv, every planar stage |

### PP_MISC and PP_FOG_COLOR

| Register | Bits | Meaning (Mesa radeon_reg.h) |
| --- | --- | --- |
| PP_MISC (1C14h) | [7:0] REF_ALPHA | Alpha test reference |
| | [10:8] ALPHA_TEST_OP | 0 fail, 1 less, 2 lequal, 3 equal, 4 gequal, 5 greater, 6 nequal, 7 pass |
| | [17:16] CHROMA_FUNC | 0 fail, 1 pass, 2 nequal, 3 equal |
| | 18 CHROMA_KEY | 0 nearest, 1 zero |
| | 20 SHADOW_ID_AUTO_INC, 21 SHADOW_FUNC, 22 SHADOW_PASS | Shadow compare |
| | 24 RIGHT_HAND_CUBE | 0 Direct3D, 1 OpenGL |
| PP_FOG_COLOR (1C18h) | [23:0] | Fog colour, R [23:16], G [15:8], B [7:0] |
| | 24 FOG_TABLE | 0 vertex fog, 1 table fog |
| | [26:25] FOG_USE | Fog factor source: 0 depth (under vertex fog the specular alpha), 2 diffuse alpha, 3 specular alpha |

Mesa initialises PP_MISC to 700h (always pass) and PP_FOG_COLOR to 0, commenting that the source bits are unused
for vertex fog, and puts its fog factor in the specular alpha (radeon_swtcl.c): the model reads source 0 under vertex
fog as the specular alpha. Catalyst writes source 3: 06808080h (Catalyst 6.2 Direct3D), 06B0B0B0h (7189 Direct3D with the TCL's
fog) (traces). ATI's XP Direct3D driver loads a 256-entry table fog through 1D50h (index 0) and 1D54h (one byte per
write) when table fog is on (SetupFogTable, Rad1SetRenderStateToHw); no driver writes FOG_3D_TABLE_* or 1A14h/1A18h.
The 256 data writes after one index write step the index, as the Rage 128 SDK documents for that chip's
FOG_TABLE_INDEX and _DATA. The driver sets FOG_TABLE with FOG_USE 0 (Rend2Reg_FOGTABLEMODE). Under a Z buffer entry i
is the fog at depth i/255, FFh none; under a W buffer it writes SE_W0_RANGE as the fog end, sets SE_COORD_FMT's
W0_NORMALIZE, and entry i is the fog at W = i/255 times that end (decompiled). The driver ties the index to the depth
buffer: for fog by W, SetupFogTable turns D3DZB_TRUE into USEW and Rad1SetRenderStateToHw writes SE_W0_RANGE and
W0_NORMALIZE only under USEW; for fog by Z it turns USEW back into TRUE, FOG_USE 0 in both (decompiled). The model
reads the table at the pixel's depth: z under a Z buffer, and under a W buffer (DEPTH_FORMAT 7, 9, 11) W over
SE_W0_RANGE, perspective-correct (gfx3d's depth table by W). That the depth format picks the index is inferred from
the driver; no source names the chip's bit.

A unit with TXFORMAT's CHROMA_KEY_ENABLE keys its texels. A texel is keyed where CHROMA_FUNC holds between the texel
and PP_CHROMA_COLOR (1D38h), both masked by PP_CHROMA_MASK (1D3Ch) in the texel's format. Under CHROMA_KEY 0 a pixel
whose nearest texel is keyed is dropped; under 1 the filter reads keyed texels as 0 (modelled: dropped when all are).
Method: ATI's XP Direct3D driver (6.13.3276's ati3d1ag.dll, decompiled) writes CHROMA_FUNC 3 at init, the surface's
colour key to 1D38h and its format's R, G and B masks to 1D3Ch (FFFFFFFFh at init), and sets bit 29 on the unit of
the keyed texture for D3DRS_COLORKEYENABLE. Direct3D drops the texels equal to the key, so 3 (EQUAL) names the dropping
test, as the Rage 128's CLR_CMP_FCN 3 does. Catalyst 6.2 writes both registers in 3DMark99's state (trace).

### Bump mapping registers

Environment bump mapping, Direct3D's BUMPENVMAP: with PP_CNTL's BUMP_MAP_ENABLE, the du/dv texel of the map on
unit 2 moves the coordinates of the unit BUMPED_MAP names before that unit samples. Decoded from ATI's XP driver
6.13.3276 on the 7200 under a Direct3D 7 probe that sets known matrices and luminance values, one per draw, with
the full state traced ([validation](ati-radeon-validation.md#driver-traces)).

PP_ROT_MATRIX_0 (1D58h) holds M00 and M10, PP_ROT_MATRIX_1 (1D5Ch) M01 and M11 of Direct3D's BUMPENVMAT
(s' = s + M00·du + M10·dv, t' = t + M01·du + M11·dv). A register's two values share an exponent:

| Bits | Field |
| --- | --- |
| [31:27] | Exponent e, two's complement |
| 26 | Sign of the first value (M00, M01) |
| [25:16] | Its magnitude m |
| [15:11] | 0 |
| 10 | Sign of the second value (M10, M11) |
| [9:0] | Its magnitude |

A value is (−1)^sign · m · 2^(e − 9), so 1.0 is e = 1, m = 100h. The driver takes the larger value's exponent, with
its magnitude in 100h-1FFh, truncates both, and keeps e at −8 or above (0.001 gives C0830000h); a zero pair is
08000000h, the value the driver also writes at init.

| Matrix (M00, M01, M10, M11) | ROT_0 | ROT_1 |
| --- | --- | --- |
| (1, 0, 0, 1) | 09000000h | 08000100h |
| (0.5, 0, 0, 0.5) | 01000000h | 00000100h |
| (1.5, −1.5, 0.75, −0.75) | 098000C0h | 0D8004C0h |
| (0.3, 0.6, −0.9, 1.2) | 009905CCh | 08990133h |
| (−8, 0, 0, 0) | 25000000h | 08000000h |

PP_LUM_MATRIX (1D00h): [7:0] the luminance scale in sixteenths, two's complement (1.0 is 10h, −1.0 F0h, 0.3 is 4);
[15:8] the offset in 256ths, as the low byte of offset × 256 (0.5 and −0.5 both give 80h, 1.0 gives 0). The driver
writes 10h for plain BUMPENVMAP. It does not report D3DTEXOPCAPS_BUMPENVMAPLUMINANCE, and it programs that operation
as BUMPENVMAP with the scale and offset in this register. Traced draws hold 0, 4h, 8h, 10h, 20h, 40h, F0h, 4000h,
4018h, 8000h and 9904h with a format-20 map; blend stage 0 stays off and the colour does not change.

The decompiled state emit of both ATI drivers (XP Rad1SetRenderStateToHw, and the Windows 98 driver's) treats a map
of format 21 or 22 differently. It turns blend stage 0 on as the bumped unit's colour times T2's alpha, written back
to that unit (TXCBLEND_0 018001EAh for unit 0: T0_EQ_TCUR). The model takes this as the chip carrying the map's
luminance, after PP_LUM_MATRIX, in T2's alpha (inferred). It applies the register only to an L6V5U5 map (21), as
gfx3d's luminance: each bumped texel is multiplied by L × scale + offset, L the map's 6 bits over 63. T2 then reads
one, so the drivers' stage 0 draws the same colour. Under V8U8 the register changes nothing, as the traces show. The
offset's sign is inferred from the scale's, and the bumped texel's alpha is scaled too (`threed_bump_luminance_tests`).

How the driver lays out a draw (traces):

| Direct3D stages | PP_CNTL | Units | Blend stages |
| --- | --- | --- | --- |
| bump map, then environment map | 04002050h: BUMPED_MAP 0 | 0 environment (coordinate set 1), 2 bump map (set 0) | 1: unit 0's colour |
| base, bump map, environment map | 0C006070h: BUMPED_MAP 1 | 0 base, 1 environment (set 2), 2 bump map (set 1) | 1: base × diffuse + environment (ADD folded in), 2: CURRENT |

- The bump map always takes unit 2, and blend stage 0 stays off.
- The only bump format the driver enumerates is V8U8. It programs it as format 20 (Mesa's LDUDUV8888, 4 bytes in
  Linux's checker), but video memory holds the V8U8 texels as they are: 2 bytes, du in byte 0 and dv in byte 1,
  two's complement, micro-tiled, 8 KB for a 64×64 map (a dump of the aperture while the probe drew). Format 20
  then has no luminance.
- At each change of layout one state block with BUMPED_MAP 2 or BUMP_MAP_ENABLE off comes before the new
  layout's blocks.

## Render backend

### RB3D_CNTL

`MMIO 1C3Ch` (Mesa radeon_reg.h). A 3D trigger register (M6 RRG pp. 2-80 to 2-81).

| Bits | Field | Meaning |
| --- | --- | --- |
| 0 | ALPHA_BLEND_ENABLE | RB3D_BLENDCNTL applies |
| 1 | PLANE_MASK_ENABLE | RB3D_PLANEMASK applies |
| 2 | DITHER_ENABLE | Dither to the colour format |
| 3 | ROUND_ENABLE | Round instead of truncate (Mesa's "round" colour reduction) |
| 4 | SCALE_DITHER_ENABLE | Mesa's "ordered 2D color dithering" |
| 5 | DITHER_INIT | Mesa's "reset error at line start" |
| 6 | ROP_ENABLE | RB3D_ROPCNTL applies |
| 7 | STENCIL_ENABLE | Stencil test and writes |
| 8 | Z_ENABLE | Depth test |
| 9 | DEPTH_XZ_OFFSET_ENABLE | (meaning unknown) |
| [13:10] | COLOR_FORMAT | [Colour formats](#colour-buffer) |
| 14 | CLRCMP_FLIP_ENABLE | (meaning unknown) |
| 15 | ZBLOCK16 | Set by Mesa and the DRM on every R100 draw; meaning unknown |

Mesa's dither option (radeon_screen.h) names the three modes: DITHER_ENABLE alone is horizontal error diffusion,
with DITHER_INIT the error resets at each line, with SCALE_DITHER_ENABLE the dither is ordered. Traced values:
9016h (XP in-box: RGB565, plane mask, dither, scale dither, ZBLOCK16, no depth), 9107h (Mesa: blend, plane mask,
dither, Z, RGB565, ZBLOCK16), 1801h (XP Catalyst 6.11: blend, ARGB8888), 8002h (Mesa init).

### Colour buffer

| Register | Bits | Meaning (Mesa radeon_reg.h, xf86-video-ati) |
| --- | --- | --- |
| RB3D_COLOROFFSET (1C40h) | [31:4] | MC address, 16-byte aligned (X falls back to software otherwise) |
| RB3D_COLORPITCH (1C48h) | [12:3] | Pitch in pixels, a multiple of 8 |
| | 16 COLOR_TILE_ENABLE | Macro tiled |
| | 17 COLOR_MICROTILE_ENABLE | Micro tiled |
| | [19:18] COLOR_ENDIAN | 0 none, 1 word, 2 dword swap; 3 unnamed ([endian swaps](#endian-swaps)) |

| COLOR_FORMAT | Format | Bytes | Model |
| --- | --- | --- | --- |
| 2 | CI8 | 1 | not drawn; no driver draws it |
| 3 | ARGB1555 | 2 | drawn (`threed_color_format_tests`) |
| 4 | RGB565 | 2 | drawn |
| 6 | ARGB8888 | 4 | drawn |
| 7 | RGB332 | 1 | drawn (`threed_color_format_tests`) |
| 8 | Y8 | 1 | drawn; a grey's level checked (`threed_color_format_tests`), other colours open |
| 9 | RGB8 | 1 | drawn: the colour's red byte (`threed_color_format_tests`, `threed_a8_mask_tests`) |
| 11, 12 | YUV422_VYUY, YUV422_YVYU | | not drawn; no driver draws them |
| 14 | aYUV444 | | not drawn; no driver draws it, the KMS checker rejects it |
| 15 | ARGB4444 | 2 | drawn (`threed_color_format_tests`) |

RGB8 keeps a byte of the colour, not of the alpha. The X server draws its A8 pictures in it (glyph masks for
anti-aliased text) with the alpha routed into the colour: "If the destination is a8, we have to route the alpha to
red" (xf86-video-ati `radeon_exa_render.c` R100PrepareComposite, TXCBLEND 0081000Bh traced). It falls back for a
blend by an A8 target's alpha, which misrendered on the chip ("Can't dst alpha blend A8"; ChangeLog 2008-11-27,
"r100/r200: EXA misrenders dst == a8 + dst alpha use"). Mesa blits A8, L8 and I8 in it by the texel's colour
(`radeon_blit.c`). Every driver writes one value to red, green and blue, so the model keeps the red, as the DDX's
comment names it; a blend reads the byte back as red and FFh as the alpha.

COLORPITCH 10380h is a macro-tiled 896-pixel buffer (Catalyst 6.2 and XP in-box Direct3D at 800×600). The model
draws nothing when the format is not drawn or the colour offset lies outside MC_FB_LOCATION's window.

### Depth and stencil

| Register | Bits | Meaning (Mesa radeon_reg.h) |
| --- | --- | --- |
| RB3D_DEPTHOFFSET (1C24h) | [31:0] | MC address of the depth buffer |
| RB3D_DEPTHPITCH (1C28h) | [12:3] | Pitch in pixels |
| | [17:16] DEPTH_HYPERZ (3) | Mesa header only |
| | [19:18] DEPTH_ENDIAN | 0 none, 1 word, 2 dword swap; 3 unnamed ([endian swaps](#endian-swaps)) |
| RB3D_ZSTENCILCNTL (1C2Ch) | [3:0] DEPTH_FORMAT | 0 16-bit, 2 24-bit with 8-bit stencil, 3 24-bit float, 4 32-bit, 5 32-bit float, 7/9/11 16/24/32-bit float W |
| | [6:4] Z_TEST | 0 never, 1 less, 2 lequal, 3 equal, 4 gequal, 5 greater, 6 nequal, 7 always |
| | 8 Z_HIERARCHY_ENABLE | HiZ test (R100). Stored only: HiZ rejects only what fails the depth test, so the picture is the same (`threed_hiz_tests`) |
| | [14:12] STENCIL_TEST | as Z_TEST |
| | [18:16] STENCIL_FAIL | 0 keep, 1 zero, 2 replace, 3 increment, 4 decrement, 5 invert, 6 increment wrap, 7 decrement wrap |
| | [22:20] STENCIL_ZPASS | as STENCIL_FAIL |
| | [26:24] STENCIL_ZFAIL | as STENCIL_FAIL |
| | 28 Z_COMPRESSION_ENABLE | Write compressed tiles |
| | 29 FORCE_Z_DIRTY | |
| | 30 Z_WRITE_ENABLE | Write depth |
| | 31 Z_DECOMPRESSION_ENABLE | Read compressed and cleared tiles |
| RB3D_STENCILREFMASK (1D7Ch) | [7:0] ref, [23:16] mask, [31:24] write mask | Mesa default FFFF0000h |

Z buffers use depth formats 0, 2 and 4 (ATI's drivers offer 16, 24 and 24 with 8 of stencil). W buffers, ATI's
drivers under Direct3D's D3DZB_USEW, use 7, 9 and 11: W = 1/W0 as a float. 32-bit is the IEEE single, 24-bit its top 24
bits, 16-bit a 4-bit exponent biased by 7 over 12 mantissa bits, W from 2^-6 to 2^9, FFFFh above. With
SE_COORD_FMT's W0_NORMALIZE set, W is divided by SE_W0_RANGE (1DBCh, float). The drivers write the W far plane there,
or W far/256 for 16 bits when W far > 256; 16-bit W with W far ≤ 256 leaves the bit clear. Their clears write W far
in the buffer's format: W 100 is D900h (16) and 4242C800h (24, the top byte the float's). Below 2^-6 the 16-bit
form is the model's (W × 2^18). Float Z (3, 5) no driver writes, and nothing gives its layout but Mesa's names
(24BIT_FLOAT_Z, 32BIT_FLOAT_Z): the model stores Z as the W formats store W, the IEEE single in 5 and its top 24 bits
(sign, 8 exponent, 15 mantissa bits, truncated) in 3, Z 0.5 as 3F000000h and 3F0000h (inferred;
`threed_float_z_tests`). In formats 2 and 3 the depth is [23:0] and the stencil [31:24] (DRM clear value
depth | stencil << 24). Stencil is 8 bits (SDK). On the R100, but not the RV200, decrement and increment-wrap both
decrement with wrap, and decrement-wrap and invert both invert (Mesa radeon_state.c, radeonStencilOpSeparate; its
radeon_screen.c flags QD to QG); the model does so on the 7200 (the chip's `stencil_bug`). Stencil codes 6 and 7 are
in Mesa's header only. Traced ZSTENCILCNTL: C0000070h (always, written, decompression: 7189 box clear), C0000020h
(lequal) and 80000030h (equal, no write) for the 7189's world passes; Mesa init 40007010h (less, written, stencil
always).

### RB3D_BLENDCNTL

`MMIO 1C20h`. A 3D trigger register (M6 RRG pp. 2-80 to 2-81).

| Bits | Field | Meaning |
| --- | --- | --- |
| [13:12] | COMB_FCN | 0 add, clamped; 1 add, unclamped; 2 subtract, clamped; 3 subtract, unclamped |
| [21:16] | SRC_BLEND | Source factor |
| [29:24] | DST_BLEND | Destination factor |

The factor fields take two encodings. OpenGL codes 32-42 are Mesa's; Catalyst's Direct3D drivers write Direct3D's
D3DBLEND values 1-13 in the same fields, and those draw right only read that way (traces: 01020000h, 06050000h,
02020000h, 01090000h).

| GL code | Factor | D3D code | Factor |
| --- | --- | --- | --- |
| 32 | zero | 1 | zero |
| 33 | one | 2 | one |
| 34 | src colour | 3 | src colour |
| 35 | 1 − src colour | 4 | 1 − src colour |
| 36 | dst colour | 5 | src alpha |
| 37 | 1 − dst colour | 6 | 1 − src alpha |
| 38 | src alpha | 7 | dst alpha |
| 39 | 1 − src alpha | 8 | 1 − dst alpha |
| 40 | dst alpha | 9 | dst colour |
| 41 | 1 − dst alpha | 10 | 1 − dst colour |
| 42 | src alpha saturate (source only) | 11 | src alpha saturate |
| | | 12 | BOTHSRCALPHA: src = src alpha, dst = 1 − src alpha (as source) |
| | | 13 | BOTHINVSRCALPHA: src = 1 − src alpha, dst = src alpha (as source) |

The SDK lists the same eleven factors and says the two BOTH shorthands work as the source factor. GL examples:
27260000h (src alpha, 1 − src alpha), 21240000h (dst colour, one) from Catalyst 6.2 OpenGL; Mesa init 20210000h
(one, zero). Mesa uses COMB_FCN 0 and 2 only.

### ROP, plane mask and dither

| Register | Bits | Meaning |
| --- | --- | --- |
| RB3D_ROPCNTL (1D80h) | [11:8] ROP | GL logic op order: 0 clear, 1 nor, 2 and inverted, 3 copy inverted, 4 and reverse, 5 invert, 6 xor, 7 nand, 8 and, 9 equiv, 10 noop, 11 or inverted, 12 copy, 13 or reverse, 14 or, 15 set (Mesa, and ATI's XP OpenGL driver alike): bit (s << 1 \| d) is the result for source bit s and destination bit d; Mesa default C00h |
| RB3D_PLANEMASK (1D84h) | [31:0] | Colour write mask in the buffer's pixel format (Mesa radeonPackColor); 0 masks every colour write |

ATI Direct3D takes D3DRS_PLANEMASK as an ARGB8888 mask and writes a channel whole where its byte is not 0: 07E0h
becomes 07FF07FFh at RGB565, green and blue (Rend2Reg_PLANEMASK; Windows 98 and XP traces).

Both apply only under their RB3D_CNTL enables. ATI's SDK warns that a pixel blended several times is dithered each
time, which shows the dither pattern; Mesa leaves dithering on, and Enemy Territory's alpha-0 crosshair texels lift
the sky a dither step behind them on Linux (trace), as the SDK describes. The model runs the ROP on the colour as
stored after the blend and dither, before the plane mask, as OpenGL orders them (gfx3d `rop`; the GPU backends
hand such draws to software).

### HyperZ

| Register | Bits | Meaning |
| --- | --- | --- |
| RB3D_DEPTHCLEARVALUE (3230h, also 1C30h) | [31:0] | Value a cleared tile reads: depth, with stencil in [31:24] for format 2 |
| RB3D_ZMASKOFFSET (3234h, also 1C34h) | [31:0] | Z-mask offset; the DRM always writes 0 |

The two registers answer at two addresses. The 7189 driver writes its clear value only at 1C30h (FFFFh, with every
context block, and 0 at 1C34h), never at 3230h; Catalyst 6.2 writes 1C30h and 3230h alike (traces). The Linux DRM
had ZMASKOFFSET at 1C34h until its HyperZ support moved it to 3234h (Linux commit d524c813, 2005). With the value
taken from 3230h alone, the 7189 driver's cleared depth reads 0 and its LEQUAL world draws nothing. The model maps
1C30h-1C34h onto 3230h-3234h.

3D_CLEAR_ZMASK (32h) sets Z-mask entries to "cleared": [0] first entry (in chip units), [1] entry count, [2] the
mask written to each entry. Entries run along rows of the depth pitch, a row being ceil(DEPTHPITCH / entry width)
entries.

| | RV100 | R100 |
| --- | --- | --- |
| Entry | one 16×16 tile | one dword: two 8×8 tiles side by side (16×8 pixels) |
| [0] units | 32 per entry (DRM: tile offset × 128 per 64 pixels) | 2 per entry, i.e. 8×8 tiles (DRM: × 8 per 64 pixels) |
| A tile is cleared when | the mask is 0 (Catalyst sends FFFFFFFFh over a whole buffer and expects its depth kept) | its state bits are 00: [15:14] for the left tile, [31:30] for the right |
| Other bits | — | HiZ data of each tile ([13:0], [29:16]) |
| Driver masks | 0 (DRM, Catalyst 6.2) | 3FFF3FFFh (DRM with HiZ), 0 (DRM without), 3FC03FC0h (7189) |

Traced clears: Catalyst 6.2 on the RV100 (0, 300h, 0) for 512×384 (32×24 tiles) and (0, 7B8h, 0) for 800×600 at
an 832-pixel pitch (52×38 tiles); the 7189 driver on the R100 (0, 600h, 3FC03FC0h) for 512×384 (1536 entries of
16×8). With the RV100's rule the 7189's clear does nothing and its world fails the depth test, so the R100's entry
is the dword above (Linux radeon_state.c: "R100 seems to operate on 2x1 8x8 tiles"; for the RV100 the DRM says the
mask "covers 2x8 4x1 tiles, but one clear still covers 256 pixels").

The DRM's clear on the R100: tileoffset = ((y1 >> 3)·dppl + x1) >> 6, [0] = tileoffset·8, [1] = nrtilesx + 4 with
nrtilesx = ((x2 & ~63) − (x1 & ~63)) >> 4, one packet per 8-line row, dppl = pitch / 2 for 16-bit depth and pitch
/ 4 otherwise. On the RV100 rows are 16 lines (y1 >> 4) and [0] = tileoffset·128.

Z compression works per 8×8 block, compressed to a half or a quarter, lossless (Morein, "ATI Radeon HyperZ
Technology"); Mesa enables Z_COMPRESSION and Z_DECOMPRESSION with HyperZ, adds FORCE_Z_DIRTY on TCL chips "otherwise
get lots of lockups with q3", and leaves Z_HIERARCHY_ENABLE off for "slight rendering errors with glxgears" (Mesa
radeon_state_init.c). The Z-mask RAM, its size and the compressed tile format are not documented. No driver clears
the R100's HiZ with 37h. ATI's Windows 98 drivers read registry values DisableHyperZ, DisableHierarchicalZ,
FastZClearEnabled and ZMaskEnable. The model keeps depth uncompressed in its layout and fills a cleared tile's depth with
RB3D_DEPTHCLEARVALUE at the packet.

The clip window does not bound the clear. Under 3DMark 2000 Game 2 on the RV100, Catalyst 6.2 (Windows 98) and 6.11 (XP)
send each frame's (0, C00h, 0) for 1024×768 with the last frame's scissored draw still set (PP_CNTL 3032h, RE_TOP_LEFT
01C70000h, RE_WIDTH_HEIGHT 020F0015h), then set the whole window and draw the frame under LEQUAL (ZSTENCILCNTL
C0007020h); the XP in-box driver clears with the whole window set (traces). Clipped to the window, the clear left the
earlier frames' depth in place, the scene failed the depth test and drew mostly black from 4 s on. The model fills whole
entries, so a buffer whose height is no multiple of the entry's (800×600: 38 rows of 16 lines) gets the lines past it
written, which the chip's Z-mask would leave alone.

### Occlusion count

RB3D_ZPASS_DATA (3290h) counts pixels that pass the depth and stencil tests. Writing an MC address to RB3D_ZPASS_ADDR
(3294h) makes the chip store the count dword there. Mesa's occlusion query writes 0 to ZPASS_DATA before its draws
(radeon_state_init.c), and at each command buffer flush and at the query's end the address of its next dword to
ZPASS_ADDR (radeon_context.c, r100_emit_query_finish), zeroing again after each flush; the result is the sum of the
dwords stored (radeon_queryobj.c). Linux r100.c relocates the address. No register enables the count; the R3xx's
ZB_ZPASS_DATA counts "since the last write to this location. Writing this location resets the count to the value
written", and its ZB_ZPASS_ADDR, read-write, takes a dword address [31:2] (Radeon R3xx 3D Register Reference
Guide). The M6 RRG lists neither register.

The model is gfx3d's count of fragments passed (each pixel past the clip, stipple, keys, alpha, stencil and depth
tests, written or not): a write to ZPASS_DATA sets the count to the value written (the R3xx's rule, inferred), a
read gives it once the draws before are in memory, and a write to ZPASS_ADDR stores it, little-endian, at the
address's [31:2] (`threed_zpass_tests`). Draws count from a ZPASS_DATA write to the next store, so draws outside a
query keep gfx3d's span compilers (modelled: the chip may count always; a store made again without a write misses
the draws between, which Mesa never does).

### Endian swaps

COLORPITCH's COLOR_ENDIAN, DEPTHPITCH's DEPTH_ENDIAN, TXFORMAT's ENDIAN and TXOFFSET's ENDIAN swap the bytes of the
buffer or the texels in memory. Their codes are the chip's other endian converters' (M6 RRG p. 2-113, "for all the
endian converters"): 1 a 16-bit swap (AABBCCDDh becomes BBAADDCCh), 2 a 32-bit swap (DDCCBBAAh), 3 a half-dword
swap (CCDDAABBh). Mesa names 1 and 2 for the colour and depth (word, dword) and all three for TXFORMAT; 3 for the
colour and depth and TXOFFSET's codes are taken as the same (inferred), and a unit whose TXFORMAT and TXOFFSET both
swap swaps by one after the other (inferred). No driver sets any of them: Mesa writes ENDIAN_NO_SWAP and no swap in
its pitches, the X server none. The model reads and writes every pixel through the swap, the blend's destination
read and the Z-mask's clear too: an RGB565 pixel under the 32-bit swap lies in the other half of its dword, its bytes
turned (gfx3d byte_xor; `threed_color_endian_tests`, `threed_depth_endian_tests`, `threed_texture_endian_tests`).
The planes of a planar YUV texture must swap alike, else it is not drawn (modelled).

### Caches and synchronisation

| Register | Bits | Meaning (Linux radeon_drv.h, xf86-video-ati radeon_reg.h) |
| --- | --- | --- |
| RB3D_DSTCACHE_CTLSTAT (325Ch) | [1:0] FLUSH (3), [3:2] FREE (3), 31 BUSY | Write 0Fh to flush and free; poll bit 31 |
| RB3D_ZCACHE_CTLSTAT (3254h) | 0 FLUSH, 2 FREE, 31 BUSY | Write 05h to flush and free |
| RB3D_DSTCACHE_MODE (3258h) | [1:0] cache disable (1 2D, 2 3D), [3:2] 128-byte lines (1 2D, 2 3D), [9:8] autoflush, [11:10] autofree (1 2D, 2 3D), 16 FORCE_RMW, 24 DISABLE_RI_FILL, 25 DISABLE_RI_READ | Shared with the 2D engine; a real RV100 read 300h after POST (Launchpad bug 272991), the model's reset; kept, not acted on |
| RB3D_ZCACHE_MODE (3250h) | — | No fields known |

The DRM's CP start sends ISYNC_CNTL 33h, DSTCACHE_CTLSTAT 0Fh, ZCACHE_CTLSTAT 05h and WAIT_UNTIL 70000h
(2D, 3D and host idle-clean); a KMS fence sends DSTCACHE_CTLSTAT 0Fh, ZCACHE_CTLSTAT 05h and WAIT_UNTIL
2D_IDLECLEAN | 3D_IDLECLEAN (Linux radeon_cp.c, r100.c). The DRM writes ZCACHE_CTLSTAT 05h before a Z-mask clear,
"otherwise get some strange black flickering". Catalyst 6.2's 2D stream writes RB3D_DSTCACHE_CTLSTAT too (trace).
No texture cache flush exists (Mesa).

ISYNC_CNTL (`MMIO 1724h`) bit 3 (TRIG3D_IDLE2D) stalls a write to any 3D trigger register while the 2D engine is
busy or the render backend or memory controller still holds 2D destination data; the triggers are SE_VF_CNTL,
RE_E2_3, PP_CNTL, PP_MC_CONTEXT, RB3D_WRITEBACK_DATA_LO/HI, RB3D_WRITEBACK_ADDR, RB3D_CNTL, RB3D_PLANEMASK,
RB3D_BLENDCNTL, RB3D_ROPCNTL and RB3D_DSTCACHE_CTLSTAT (M6 RRG pp. 2-80 to 2-81). WAIT_UNTIL (`MMIO 1720h`) bit 15
waits for the 3D engine and its render backend to be idle and bit 17 for it to be idle and clean (M6 RRG pp. 2-82
to 2-83). RBBM_STATUS shows RB3D_BUSY (19), SE_BUSY (20), RE_BUSY (21), TAM_BUSY (22), TDM_BUSY (23) and PB_BUSY
(24), with GUI_ACTIVE (31) (M6 RRG pp. 2-78 to 2-79). The model shows those six bits from a 3D draw's packet until
the draw's time has passed: the longer of its fragments over the pixel pipelines (a fragment a pipeline a clock) and
its memory bytes at the memory's peak rate, at SCLK ([CP](ati-radeon-cp.md)).

## MPEG-2 motion compensation

Method: Hex-Rays decompile of ATI's Windows XP display driver `ati2dvag.dll` 6.13.3276, its DirectX VA (DXVA) path,
checked against the 4.13.7189 Windows 98 Direct3D driver, which has the same code; then ATI's DVD player under
6.13.3276, traced, its frames compared with ffmpeg's ([Drivers](ati-radeon-drivers.md#directx-va-decompiled-traced)).

The R100 keeps the Rage 128's MPEG-2 engine: packet 31h carries one macroblock, the records write the same motion
compensation (MC) registers, and the chip runs the inverse DCT, fetches the prediction, adds the two and writes the
result ([Rage 128](ati-rage128.md); the model shares the engine, `vid_ati_mpeg.c`). DXVA's "MPEG-2 C" and "D" modes
use it: the host parses the bitstream and sends run-level coefficients; the chip does IDCT and motion compensation.

| Offset | Register | Contents |
| --- | --- | --- |
| 1840h-1868h, 1880h | Source 1 slots 0-11 | Forward Y, Y + pitch, U, U + pitch, V, V + pitch, then the backward picture's six |
| 1884h-1898h | Source 2 slots 0-5 | The second reference's six planes |
| 1980h, 199Ch | SECONDARY_SCALE_PITCH, SCALE_PITCH | Base pitch >> 3: half the luma pitch; written by 6.13.3276, not by XP's in-box driver, and not read by the model |
| 19D4h-19E0h | MC_SRC2_CNTL, MC_SRC1_CNTL, MC_DST_CNTL, MC_START_CNTL | Half-pel positions, pitch adjust [31:30] (x1, x2, x4), IDCT_EN, the launch |
| 19E4h | (no name) | The surfaces' base: the 16 MB-aligned MC address under them |
| 1F80h | IDCT_RUNS | RUNS_0 [31:24] to RUNS_3 [7:0]: record 1's runs as a register (M6 RRG p. 2-124; RW, reset 0) |
| 1F84h | IDCT_LEVELS | LEVEL_LO [31:16], LEVEL_HI [15:0]: a pair of levels (M6 RRG p. 2-124; RW, reset 0) |
| 1F88h, 1F8Ch | Authentication STATUS and DATA | The DVD decoder's handshake |
| 1FBCh | IDCT_CONTROL | The mode word below (M6 RRG pp. 2-124, 2-125; RW, reset 0) |

Every surface address, slot or MC_START_CNTL's DST_OFFSET [24:4], is an offset from 19E4h's base; the driver fails a
frame whose surfaces end more than 32 MB above it. Luma launches use pitch adjust 1 (frame) or 2 (field), chroma 0
or 1.

The packet body is a mode word laid out as IDCT_CONTROL (1FBCh): [1:0] LUMA_RD_FORMAT, the luma row order (0
sequential, 1 even rows then odd, 2 0, 8, 1, 9 ..., 3 reserved); [3:2] CHROMA_RD_FORMAT (0 sequential, 1 even then
odd, 2 and 3 reserved), which the model reads as bit 2 alone, the same outside the reserved codes
(`mpeg_row_order_tests`); 4 SCAN_PATTERN, alternate scan; 5 INTRA (+128, clamped); 6 FLUSH; 7 PASSTHRU; 8 SW_RESET; 9
CONSTREQ; 10 SCRAMBLE. The RRG describes none of the three IDCT registers further. They are the CP's only
non-queued registers (NQWAIT_UNTIL, p. 2-83). The model stores MMIO writes to 1FBCh, 1F80h and 1F84h; what
they do outside packet 31h is not documented (rreg-m-idct-control logs it), and PASSTHRU, CONSTREQ and the reserved
row orders are not modelled.
Records follow:

| Code | Arguments | Use |
| --- | --- | --- |
| 0 | – | Ends a block: transform it; the sixth ends the macroblock |
| 1 | Runs, then two words of levels | Four run-level pairs, a DXVA_TCoef4Group copied as it is: first run in [31:24], first level in the third word's [31:16] |
| 3 | MC_START_CNTL | The last launch: V |
| 5 | SRC2, SRC1, DST, START; twice | Two references: luma, then chroma |
| 6 | SRC1, DST, START; twice | One reference: luma, then chroma |
| 7 | DST, START | Intra: no reference |

ATI's driver sends one packet per macroblock: intra `7` (16x16 luma), `7` (U), `3` (V), or inter `5` or `6` then `3`;
then every block's records, each block ended by `0`, uncoded blocks too. A group short of four is padded with run
63, which falls past the block. Each buffer opens with a prefix: PP_CNTL 80000000h (bit 31, MC_ENABLE in Mesa's
header), RB3D_CNTL 2000h (Y8), RB3D_COLORPITCH the base pitch, three texture units in Y8 with bilinear filtering,
19E4h and MC_SRC1_CNTL IDCT_EN. A frame preamble loads the slots and the three pitches, DST_PITCH among them. The
buffer ends `31h[40h]`, 70 writes to DP_WRITE_MSK as a delay, `31h[100h]`, `31h[0]`.

The R100 seems to run the MC through its pixel pipe (I): the prefix sets the render backend and three texture units
to Y8 at the base pitch. Its DST_PITCH keeps bits 13:4 only ([2D](ati-radeon-2d.md#surfaces)), so the base pitch
>> 3 survives there only for a luma pitch that is a multiple of 256; the model takes the destination pitch from
RB3D_COLORPITCH and the sources' from texture units 0 and 1's PP_TEX_PITCH + 32 (which unit is which source is
inferred). XP's in-box driver (6.14.10.6462) plays DVDs on a Radeon 7000 without ever writing the scaler pitches, so the
chip takes the sources' pitch elsewhere (I); 6.13.3276 writes them equal to the rest (`mpeg_source_pitch_tests`).

Authentication is off unless the DXVA client asks for ATI's encryption protocol. With it, the driver opens a session
on the port as the Rage 128's drivers do (write 4 then 0 to STATUS; read the challenge; write its response and a
host key; read the key's response) but waits for STATUS to read 0 between the 4 and the 0. Intra packets then carry
mode bit 400h and scrambled run words: XOR with the running key & 7F7F7F7Fh, the key stepping once a block, and six
steps per macroblock packet. The RV200 and M7 descramble in the driver instead.

The model runs launches as gfx3d blits of Y8 planes, timed as the 3D engine's. Open: which pitch registers the chip
reads; what a SCRAMBLE packet does with no session (the driver's DVD_SWDECRYPT setting sends one); packet 30h.

## Memory layouts

### Colour buffer tiling

A buffer lies in rows of pitch × bytes, or in 2 KB macro tiles of 256 bytes by 8 lines, or in 32-byte micro tiles of
16 bytes by 2 lines, the tiles side by side along bands of their height (M6 RRG CRTC_OFFSET_CNTL p. 2-205, CRTC_PITCH
p. 2-207, SURFACE registers pp. 2-357 to 2-370; Mesa radeon_span.c; Linux radeon_state.c). Byte (x, y) of a
macro-tiled buffer with pitch p bytes is at tile ((y >> 3)·p + x) >> 8 (2 KB each), then (x mod 256) + (y mod 8)·256
inside it (xf86-video-ati 6.9.0 legacy_crtc.c, the display start). Where a band holds an even number of tiles (p / 256
even), the tiles of each pair swap on odd bands: tile index XOR 1 when y & 8. That is the guide's 16-line
"checkerboarding" (M6 RRG p. 2-205), from ATI's XP OpenGL driver, which reads its back buffer on the CPU this way
(6.13.3276's atioglxx.dll, decompiled). A micro-tiled byte (x, y) at pitch p is at (y >> 1)·2p + (x >> 4)·32 +
(y & 1)·16 + (x & 15) (Mesa commit 4837ea30, Linux radeon_state.c; `threed_texture_tests`). A buffer both macro and
micro tiled holds micro tiles in macro tiles of 128 bytes by 16 lines: byte (x, y) at pitch p lies where the macro
layout at pitch 2p puts byte (x & 15) + ((x & ~15) << 1) + (y & 1)·16 of line y >> 1, so the pairs (p / 128 even) swap
on bit 4 of y (the same driver's general address function; `macro_micro_tests`, rreg `rreg-e-color-macro-micro`).
Every block reads both bits this way: SURFn TILE_MODE 1, the 2D engine's tiling 3, RB3D_COLORPITCH's bits 16 and 17
and TXOFFSET's bits 2 and 3. The CPU reaches a tiled buffer as rows
through a SURFACE aperture ([Bus and memory](ati-radeon-bus.md)). Catalyst 6.2 keeps its 640×480 desktop macro tiled
at VRAM 118000h, pitch 768 (trace).

### Depth buffer tiling

On the R100 the 3D engine always writes depth tiled; the pitch must be a multiple of 32 pixels and the height of
16 lines (xf86-video-ati radeon_accel.c). Mesa's CPU address of pixel (x, y), pitch in bytes (radeon_fbo.c):

```text
32-bit: ba = (y >> 4)·(pitch >> 6) + (x >> 4)
        a  = (x & 7) << 2 | (y & 3) << 5 | (((x & 10h) >> 2) ^ (y & 4)) << 5 | (ba & 3) << 8
           | (y & 8) << 7 | (((x & 8) << 1) ^ (y & 10h)) << 7 | (ba & ~3) << 10
16-bit: ba = (y / 16)·(pitch >> 6) + (x / 32)
        a  = (x & 7) << 1 | (y & 7) << 4 | (x & 8) << 4 | (ba & 3) << 8 | (y & 8) << 7
           | ((x & 10h) ^ (y & 10h)) << 7 | (ba & ~3) << 10
```

The X server gives the CPU a linear view through a SURFACEn with SURF_TILE_DEPTH_16BPP/32BPP on the R100 and RV200
only (xf86-video-ati radeon_driver.c). The RV100 keeps depth linear without HyperZ (Mesa radeon_screen.c gives it no
DEPTH_ALWAYS_TILED; xf86-video-ati: "rv100 and probably the derivative igps don't have depth tiling on all the
time?"). ATI's drivers tile it in the colour tilings instead: on the RV100's device IDs alone, ATI's XP OpenGL driver
sets RB3D_DEPTHPITCH's bits 16 and 17 from the depth buffer's macro and micro tiling, as COLORPITCH's, and reads the
buffer back at the colour buffer's addresses (6.13.3276's atioglxx.dll, decompiled); Catalyst 6.2 writes 30200h in
Quake III and Catalyst 6.11 30100h in OpenGL on the 7000 (traces), both bits. The model draws, tests and clears the
R100's depth at these addresses, gfx3d's block swizzle (32-bit blocks of 16×16 pixels, 16-bit of 32×16,
`vid_ati_radeon_surface.c`), and the RV100's in rows or as DEPTHPITCH's bits tile it (`threed_depth_tiling_tests`,
`rv100_depth_tiling_tests`; rreg `rreg-e-depth-rv100-tiled`).

### Textures

Levels follow each other from TXOFFSET with no gap beyond the row and tile alignment; Catalyst uploads its
textures this way (traces), Mesa likewise (radeon_mipmap_tree.c). Per level i of a 2^w × 2^h texture:

| Step | Rule |
| --- | --- |
| Size | width = max(1, 2^(w − i)), height likewise; DXT counts 4×4 blocks, rounded up |
| Row bytes | width × texel bytes (block bytes for DXT) |
| Macro | TXOFFSET bit 2 set and row bytes ≥ 256: pitch = row bytes, rows rounded up to 8; with [4:3] non-zero too, micro tiles in macro tiles, rows rounded up to 16 |
| Micro | else TXOFFSET [4:3] non-zero: pitch = row bytes rounded up to 16 (at least 16), rows rounded up to 2 |
| Linear | else pitch = row bytes rounded up to 32 |
| Next level | offset + pitch × rows |

Mesa turns macro tiling off per level below 256-byte rows and finds MICRO_TILE_X2 right at 32 and 16 bpp (Mesa
commit 4837ea30); Mesa rounds each level's height up to a power of two. The DXT row blocks of a tiled level are
placed as texels of the tile. Cube maps store all levels of face 0, then of face 1, and so on (Mesa). A NON_POWER2
texture is one level of TEX_SIZE texels, rows TEX_PITCH + 32 bytes apart.

Worked layout, Catalyst 6.2's 256×256 DXT1 texture at E01DB00Ch (macro and micro): level 0 at +0 (512-byte rows,
macro and micro, uploaded with DST_TILE 3), level 1 at +8000h (256, macro and micro), level 2 at +A000h (128, micro,
DST_TILE 2), then +A800h, +AA00h, +AA80h, +AAA0h,
+AAC0h and level 8 at +AAE0h. A 32×32 ARGB4444 texture at E0206008h (micro): +0, +800h, +A00h, +A80h, +AC0h,
+AE0h (`threed_level_tests`).

### YUV textures

A 4:2:2 texture (VYUY422, YVYU422) is a NON_POWER2 unit with YUV_TO_RGB (xf86-video-ati Xv: TXFORMAT 8Ah or 8Bh,
TXFILTER 11100003h, PP_CNTL 1010h, stage 0 passing T0). Planar YV12 and I420 use PP_CNTL 00107070h: three Y8
NON_POWER2 units, unit 0 the full-size Y plane from set 0, units 1 and 2 the U and V planes at half size from set
1 (TEX_SIZE ((w+1)/2 − 1) | ((h+1)/2 − 1) << 16, TEX_PITCH align(pitch/2, 64) − 32), YUV_TO_RGB on unit 0 only,
every stage passing T0, all three TXFILTERs linear (MAG_FILTER and MIN_FILTER 1). X sends two identical coordinate
sets because the chip "can't premultiply same coord set by different texture size" (xf86-video-ati
radeon_textured_videofuncs.c): each unit scales its set by its own size and filters its own plane.

The model draws the three units as one gfx3d planar texture (GFX3D_FMT_YUV_PLANAR). U and V, of one size, are
subsampled on each axis by their ratio to Y's, 1, 2 or 4 rounded up, so 4:2:0, 4:2:2 planar, 4:1:0 and the mixes
draw; other sizes do not. With units 1 and 2 linear, as X sets them, U and V are filtered bilinearly in their own
planes at Y's coordinates over that ratio, then converted (gfx3d's chroma_filtered); with them nearest, each Y texel
takes the U and V it lies in, converted before Y's filter (`threed_planar_chroma_tests`,
`threed_planar_subsampling_tests`). The chroma takes unit 0's filter, and an odd size's chroma coordinate is Y's
over 2, not set 1's scaled by the chroma's own size.

## Formats and arithmetic

### Setup

Per vertex (model, from Mesa radeon_reg.h field meanings; checked against every traced driver's output):

```text
W0  = the W0 dword, or 1.0 when VTX_FMT has no W0
rhw = SE_COORD_FMT bit 16 ? 1 / W0 : W0
x'  = bit 0 ? x : x·rhw      y' likewise      z' = bit 1 ? z : z·rhw
X   = x'·XSCALE + XOFFSET     Y = y'·YSCALE + YOFFSET          (SE_CNTL bit 24)
Z   = z'·ZSCALE + ZOFFSET                                       (SE_CNTL bit 25)
X, Y snapped to steps of 2^-(4 − ROUND_PREC) pixel:
     mode 0 floor(v·s)/s, mode 1 floor(v·s + 0.5)/s, modes 2 and 3 to the nearest step, ties to the even or odd step
set n: s' = STn_PRE_MULT ? s : s·rhw   t' likewise   q' = q·rhw   (q = 1 when absent; set 1 uses q = 1 unless
       TEX1_W_ROUTING)
```

A unit with PERSPECTIVE_ENABLE divides the interpolated s' and t' by q' per pixel; without it the unit reads them
as interpolated. Coordinates 0.0-1.0 span the texture; with STn_NONPARAMETRIC they count texels. The pixel centre
is at the integer coordinate under Direct3D (SE_CNTL bit 27 clear) and at +0.5 under OpenGL (model).

Worked example (`threed_setup_tests`): viewport (128, 128, −128, 128, 0.5, 0.5), SE_COORD_FMT 00010000h, vertex
(−1, 1, 0, W 2): rhw = 0.5, (x', y') = (−0.5, 0.5), X = −0.5·128 + 128 = 64, Y = 0.5·(−128) + 128 = 64.

### Culling, shading and Z bias

Area A = Σ over the fan from vertex 0 of (v_i − v_0) × (v_{i+1} − v_0) in screen pixels (Y down). With
FFACE_CULL_DIR 1 (CCW) a polygon is a front face when A < 0, with 0 (CW) when A > 0; the face's mode then culls it
or draws its corners, its edges or its area (model). Mesa sets CCW for GL's CCW, its viewport flipping Y
(radeonFrontFace).

Each colour group (diffuse RGB, diffuse alpha, specular RGB, fog) is interpolated (Gouraud), taken from the
provoking vertex (flat: FLAT_SHADE_VTX, clamped to the primitive's last vertex), or solid: RE_SOLID_COLOR for
diffuse (packed B [7:0], G, R, A [31:24]) and 0 for specular and fog (model).

Z bias (model, after Direct3D's and OpenGL's polygon offsets; Mesa's units): for triangles under ZBIAS_ENABLE_TRI,
Z += ZBIAS_FACTOR × max(|∂Z/∂X|, |∂Z/∂Y|) + ZBIAS_CONSTANT, the slope term gfx3d's slope-scaled depth bias, taken
per triangle; for lines and points under their enables, and a face drawn as its edges or corners, Z +=
ZBIAS_CONSTANT.

### Filters, LOD and wraps

| MIN code | Mesa name | Texel filter | Mip filter | GL mode Mesa maps to it |
| --- | --- | --- | --- | --- |
| 0 | NEAREST | nearest | none | GL_NEAREST |
| 1 | LINEAR | linear | none | GL_LINEAR |
| 2 | NEAREST_MIP_NEAREST | nearest | nearest | GL_NEAREST_MIPMAP_NEAREST |
| 3 | NEAREST_MIP_LINEAR | linear | nearest | GL_LINEAR_MIPMAP_NEAREST |
| 6 | LINEAR_MIP_NEAREST | nearest | linear | GL_NEAREST_MIPMAP_LINEAR |
| 7 | LINEAR_MIP_LINEAR | linear | linear | GL_LINEAR_MIPMAP_LINEAR |
| 8, 9 | ANISO_NEAREST, ANISO_LINEAR | anisotropic | none | GL_NEAREST, GL_LINEAR with anisotropy |
| 10 | ANISO_NEAREST_MIP_NEAREST | anisotropic | nearest | mipmap-nearest modes with anisotropy |
| 11 | ANISO_NEAREST_MIP_LINEAR | anisotropic | linear | mipmap-linear modes with anisotropy |

Mesa's names put the filter between levels first; GL names it last, so codes 3 and 6 read swapped (Mesa
radeon_tex.c). The level count is min(MAX_MIP_LEVEL, max(w, h)) + 1 with a mip filter, else 1 (model).

Anisotropy: Mesa's radeonSetTexFilter writes codes 8-11 when MAX_ANISO is above 1:1 and the plain codes at 1:1 and
on cube maps, MAX_ANISO left set (radeon_tex.c). ATI's XP Direct3D driver writes D3DTSS_MAXANISOTROPY into MAX_ANISO
and, for D3DTEXF_ANISOTROPIC with linear mips, MIN_FILTER 11 above 1 and 7 at 1 (6.13.3276's ati3d1ag.dll,
SetTexFilter0-2, Rend2Reg_ANISOTROPY and MinFilterOverride, decompiled). The model reads MAX_ANISO only under codes
8-11, each its plain kin's texel and mip filters (8 and 9 of one level, 10 of nearest mips, 11 of linear mips), 5-7 as
16:1. It draws them by EXT_texture_filter_anisotropic's footprint rule (gfx3d's max_aniso): with Pmax and Pmin the
longer and shorter pixel derivatives in texels, N = min(ceil(Pmax / Pmin), MAX_ANISO's ratio) samples along the
longer one at LOD log2(Pmax / N), their mean. No source gives the chip's taps, spacing or weights; the rule is an
approximation (`threed_anisotropy_tests`).

LOD bias: the byte is signed, −1.0 ≤ bias < 4.0; Mesa maps [−1, 0] onto [−128, 0] and [0, 4] onto [0, 127]
(radeon_tex.c). The model reads a byte v as v·2/255 when negative and v·8/255 otherwise. ATI's OpenGL driver (Catalyst
6.5, Windows XP) reports a maximum anisotropy of 16 and a maximum LOD bias of 1 on both boards (vgamuseum caps dumps).

| CLAMP code | Mesa name | GL mode | Model |
| --- | --- | --- | --- |
| 0 | WRAP | GL_REPEAT | repeat |
| 1 | MIRROR | GL_MIRRORED_REPEAT | mirror |
| 2 | CLAMP_LAST | GL_CLAMP_TO_EDGE | clamp to the last texel |
| 3 | MIRROR_CLAMP_LAST | GL_MIRROR_CLAMP_TO_EDGE | mirror once (texel c < 0 is −1 − c), then the last texel |
| 4 | CLAMP_BORDER | (unused) | border colour |
| 5 | MIRROR_CLAMP_BORDER | (unused) | mirror once, then the border colour |
| 6 | CLAMP_GL | GL_CLAMP; with BORDER_MODE 1 GL_CLAMP_TO_BORDER | S held to 0-1 before the filter: nearest the last texel, bilinear half the border at the edge; with BORDER_MODE 1 border colour |
| 7 | MIRROR_CLAMP_GL | GL_MIRROR_CLAMP; with BORDER_MODE 1 GL_MIRROR_CLAMP_TO_BORDER | \|S\|, then as 6; with BORDER_MODE 1 mirror once, then the border colour |

BORDER_MODE changes only codes 6 and 7 (Mesa radeon_tex.c, radeonSetTexWrap). ATI's XP Direct3D driver sets it on
all three units at init and maps D3DTEXTUREADDRESS through a table: WRAP 0, MIRROR 1, CLAMP 2, BORDER 6, MIRRORONCE 3
(6.13.3276's ati3d1ag.dll, InitHWRegistersToD3DRenderStates, InitD3DDevice and SetTexFilter0-2, decompiled). No
driver writes 4 or 5; the model reads them alike under either mode. The half border at a GL_CLAMP edge is OpenGL
1.x's GL_CLAMP as Mesa's swrast draws it; the chip's own edge weights are not documented. Each code is gfx3d's wrap
of the same rule (`threed_wrap_once_tests`).

WRAPEN_S and WRAPEN_T are Direct3D's texture wrapping: ATI's XP Direct3D driver writes D3DRS_WRAPn's U and V bits into
unit n's bits 22 and 26 (6.13.3276's ati3d1ag.dll, SetWrapModeByCoordSet and SetTexFilter_WrapUVW0-2, decompiled), and
Direct3D defines the wrap as taking the shorter way round the texture's 0-1 range between the vertices. The model
moves each vertex of a triangle or line past the first by a whole range when its S or T lies more than half a range
from the first's.

### Blend stage arithmetic

Arguments are 0.0-1.0 per channel; COMP_ARG replaces an argument x with 1 − x (Mesa radeon_texstate.c; "BLEND_CTL_ADD
is A * B + C", xf86-video-ati radeon_exa_render.c):

```text
ADD        r = a·b + c
SUBTRACT   r = a·b − c
ADDSIGNED  r = a·b + c − 0.5
BLEND      r = a·(1 − c) + b·c
DOT3       r = Σ over R, G, B of (a − 0.5)(b − 0.5), copied to every channel and to alpha unless
           DOT_ALPHA_DONT_REPLICATE; Mesa adds 2 to SCALE (×4) to get GL's 4·Σ
r = r × (1, 2 or 4 by SCALE), clamped to 0.0-1.0 with CLAMP_TX
```

Mesa programs GL_INTERPOLATE (a0·a2 + a1·(1 − a2)) as BLEND with A = a1, B = a0, C = a2. Worked example
(`threed_combine_tests`): T0 = 808080h, T1 = FF00FFh, diffuse white; stage 0 0080008Ah gives T0 × diffuse = 808080h,
stage 1 00800182h gives current × T1 = 800080h: RGB565 8010h.

### Specular, fog and alpha test

After the stages (SDK pipeline): with SPECULAR_ENABLE the colour gains the specular RGB. With FOG_ENABLE,
c = c·f + FOG_COLOR·(1 − f), f the interpolated fog factor: the specular alpha for source 3 and for source 0 under
vertex fog, the diffuse alpha for source 2, FPFOG when the vertex has it (SDK RadeonFog: Direct3D puts its fog factor in the specular alpha; Mesa
radeon_maos_vbtmp.h puts it in PKSPEC's alpha). Worked example (`threed_pixel_tests`): PP_FOG_COLOR 060000FFh, red
vertices; specular alpha 0 draws blue (001Fh), FFh draws red (F800h). The alpha test passes a pixel whose alpha
compares true with REF_ALPHA: PP_MISC 580h passes alpha > 80h.

### Alpha blend

dst' = src·Fs + dst·Fd (COMB_FCN 0, 1) or src·Fs − dst·Fd (2, 3), per channel; the clamped forms hold the result to
0.0-1.0. SRC_ALPHA_SATURATE is (f, f, f, 1), f = min(src alpha, 1 − dst alpha) (SDK). Worked example: RB3D_CNTL
1001h, BLENDCNTL 06050000h (D3D) or 27260000h (GL), red under green with alpha 80h: (127, 128, 0).

### Depth and stencil values

A 16-bit depth stores Z × FFFFh (Z 0.5 stores 7FFEh-8000h in `threed_depth_tests`), format 2 Z × FFFFFFh in
[23:0], format 4 Z × FFFFFFFFh (model). The stencil test compares (ref & mask) with (stencil & mask) by
STENCIL_TEST; the chosen operation's result is written under the write mask.

## Programming sequences

### First triangle from reset

An untextured Direct3D-style triangle on either board, 16 bpp, no depth (`threed_setup_tests`). It assumes video
memory at MC E0000000h (MC_FB_LOCATION E3FFE000h, [Bus and memory](ati-radeon-bus.md)) and a running ring
([CP](ati-radeon-cp.md)). Registers can be written by MMIO or by type-0 packets.

| Step | Register | Value | Effect |
| --- | --- | --- | --- |
| 1 | RB3D_COLOROFFSET (1C40h) | E0200000h | colour buffer at VRAM 200000h |
| 2 | RB3D_COLORPITCH (1C48h) | 00000100h | 256 pixels, linear |
| 3 | RB3D_CNTL (1C3Ch) | 00001000h | RGB565 (4 << 10); no blend, depth or dither |
| 4 | RE_TOP_LEFT (26C0h) | 00000000h | |
| 5 | RE_WIDTH_HEIGHT (1C44h) | 00FF00FFh | window to (255, 255) inclusive |
| 6 | SE_CNTL (1C4Ch) | 2000AA3Eh | Direct3D: CW fronts, both faces solid, Gouraud, round to even, 1/16 |
| 7 | SE_COORD_FMT (1C50h) | 00000003h | X, Y, Z arrive divided; W0 is 1/W |
| 8 | PP_CNTL (1C38h) | 00000000h | no units or stages: the diffuse colour goes on |
| 9 | Packet below | | |

```text
C0132900h                                   PACKET3 29h, 20 dwords
80000049h                                   VTX_FMT: Z, W0, PKCOLOR, PKSPEC (6 dwords a vertex)
000301B4h                                   VF_CNTL: 3 vertices, triangle list, walk 3, MAOS, Radeon, BGRA
41200000h 41200000h 3F000000h 3F800000h FF00FF00h FF000000h     (10, 10), Z 0.5, RHW 1, green
42480000h 41200000h 3F000000h 3F800000h FF00FF00h FF000000h     (50, 10)
41200000h 42480000h 3F000000h 3F800000h FF00FF00h FF000000h     (10, 50)
```

Check: the word at VRAM 202828h (pixel (20, 20)) and the corners (10, 10) and (48, 10) read 07E0h; (45, 45), (9,
20) and (20, 9) keep their old value; CP_RB_RPTR reaches the packet's end.

### Multitexture quad

Continue from the first triangle. Two 16×16 ARGB8888 textures in rows: grey FF808080h at VRAM 380000h, magenta
FFFF00FFh at VRAM 381000h (`threed_combine_tests`).

| Register | Value | Effect |
| --- | --- | --- |
| PP_TXFILTER_0 (1C54h), PP_TXFILTER_1 (1C6Ch) | 00000000h | nearest, repeat |
| PP_TXFORMAT_0 (1C58h), PP_TXFORMAT_1 (1C70h) | 00004406h | ARGB8888, 16×16, set 0 |
| PP_TXOFFSET_0 (1C5Ch) | E0380000h | linear |
| PP_TXOFFSET_1 (1C74h) | E0381000h | linear |
| PP_TXCBLEND_0 (1C60h) | 0080008Ah | T0 colour × diffuse colour, clamped |
| PP_TXABLEND_0 (1C64h) | 00800025h | T0 alpha × diffuse alpha |
| PP_TXCBLEND_1 (1C78h) | 00800182h | current × T1 colour |
| PP_TXABLEND_1 (1C7Ch) | 00800061h | current alpha × T1 alpha |
| PP_CNTL (1C38h) | 00003030h | units 0 and 1, stages 0 and 1 |

Then PACKET3 29h, header C0312900h, [0] 800000C9h (the first triangle's format plus ST0, 8 dwords a vertex), [1]
000601B4h, and six white vertices X, Y, 3F000000h, 3F800000h, FFFFFFFFh, FF000000h, S, T forming two triangles:
(0, 0, 0, 0), (16, 0, 1, 0), (0, 16, 0, 1), (16, 0, 1, 0), (16, 16, 1, 1), (0, 16, 0, 1), with 16.0 = 41800000h. Pixel
(8, 8) reads 8010h (80h, 00h, 80h).

### Z clear with 3D_CLEAR_ZMASK

| Step | RV100, Catalyst 6.2, 512×384 | R100, 7189, 512×384 |
| --- | --- | --- |
| Depth buffer | DEPTHOFFSET, DEPTHPITCH 200h, ZSTENCILCNTL format 0 | the same |
| Clear value | 3230h (and 1C30h) = 0000FFFFh | 1C30h = 0000FFFFh, 1C34h = 0 in the context block |
| Packet | C0023200h, 0, 300h, 0 | C0023200h, 0, 600h, 3FC03FC0h |
| Result | 768 16×16 tiles read FFFFh | 1536 16×8 entries read FFFFh |

The Linux DRM brackets its fast clear with WAIT_UNTIL 50000h (2D and host idle-clean), DEPTHCLEARVALUE = depth |
stencil << 24, ZMASKOFFSET 0 and ZCACHE_CTLSTAT 05h, then one 32h packet per row ([HyperZ](#hyperz)). Without HyperZ
the DRM clears depth with a draw: PP_CNTL 0, RB3D_CNTL PLANE_MASK | format | ZBLOCK16 (+ Z, stencil), ZSTENCILCNTL
always with replace and Z_WRITE, PLANEMASK 0, SE_CNTL CW, both faces solid, flat, OpenGL centres, truncate, 1/8, and
PACKET3 29h of 14 dwords (header C00D2900h): [0] 80000008h, [1] RECT_LIST | WALK 3 | MAOS | RADEON_MODE | 3 << 16,
then three vertices (x, y, z, 0). The 7189 driver clears a box the same way with PACKET3 25h (header C0162500h):
ZSTENCILCNTL C0000070h, RB3D_PLANEMASK 0, RE_WIDTH_HEIGHT the box, [0] 80000006h, [1] 00030138h and three vertices (X,
Y, Z 1.0, R, G, B, A) at (0, 0), (0, h), (w, 0) (trace; `threed_rect_tests`).

### Context-block state packets

The Linux DRM's state packets (radeon_state.c; Mesa radeon_state_init.c keeps a copy) are the open-source form of
a context block; each is a type-0 packet of n dwords from the first register.

| Id | First register | Dwords | Registers |
| --- | --- | --- | --- |
| 0 | PP_MISC 1C14h | 7 | PP_MISC, PP_FOG_COLOR, RE_SOLID_COLOR, RB3D_BLENDCNTL, RB3D_DEPTHOFFSET, RB3D_DEPTHPITCH, RB3D_ZSTENCILCNTL |
| 1 | PP_CNTL 1C38h | 3 | PP_CNTL, RB3D_CNTL, RB3D_COLOROFFSET |
| 2 | RB3D_COLORPITCH 1C48h | 1 | |
| 3 | RE_LINE_PATTERN 1CD0h | 2 | + RE_LINE_STATE |
| 4 | SE_LINE_WIDTH 1DB8h | 1 | |
| 5 | PP_LUM_MATRIX 1D00h | 1 | |
| 6 | PP_ROT_MATRIX_0 1D58h | 2 | |
| 7 | RB3D_STENCILREFMASK 1D7Ch | 3 | + RB3D_ROPCNTL, RB3D_PLANEMASK |
| 8 | SE_VPORT_XSCALE 1D98h | 6 | viewport |
| 9 | SE_CNTL 1C4Ch | 2 | + SE_COORD_FMT |
| 10 | SE_CNTL_STATUS 2140h | 1 | |
| 11 | RE_MISC 26C4h | 1 | |
| 12, 14, 16 | PP_TXFILTER_0/1/2 | 6 | TXFILTER to TFACTOR |
| 13, 15, 17 | PP_BORDER_COLOR_0/1/2 | 1 | |
| 18 | SE_ZBIAS_FACTOR 1DB0h | 2 | + SE_ZBIAS_CONSTANT |
| 19, 20 | SE_TCL_OUTPUT_VTX_FMT 2254h, SE_TCL_MATERIAL 2210h | 11, 17 | [TCL](ati-radeon-tcl.md) |
| 73, 74, 75 | PP_TEX_SIZE_0/1/2 | 2 | + PP_TEX_PITCH_n |
| 78, 80, 82 | PP_CUBIC_FACES_0/1/2 | 1 | |
| 79, 81, 83 | PP_CUBIC_OFFSET_T0/T1/T2_0 | 5 | |

ATI's 7189 driver sends 1C14h-1C34h as one block, nine dwords, with 1C30h = 0000FFFFh and 1C34h = 0 (trace); as one
type-0 packet that is header 00080705h (count 9, BASE_INDEX 1C14h >> 2). When the display driver reports a board
revision of 3 or more it puts a type-3 NOP C00A1000h ahead of the state ([Drivers](ati-radeon-drivers.md)). Each 7189
OpenGL state block also sets SE_COORD_FMT 04010000h and the TCL state ([TCL](ati-radeon-tcl.md)). Mesa's KMS context
atom writes PP_MISC to ZSTENCILCNTL, PP_CNTL, RB3D_CNTL, COLOROFFSET, COLORPITCH, then RE_TOP_LEFT 0 and
RE_WIDTH_HEIGHT, with the DEPTHOFFSET and COLOROFFSET relocated (Mesa radeon_state_init.c).

## Driver flows

The per-driver detail is in [Drivers](ati-radeon-drivers.md).

- **Catalyst 6.2, Windows 98, Radeon 7000.** OpenGL (Quake III) draws only with 25h from clip coordinates
  (SE_COORD_FMT 04010000h, viewport Z 0.5/0.5, SE_CNTL 1B00AAC7h or 1B00AADFh), every unit with
  PERSPECTIVE_ENABLE, GL blend codes, DXT1/RGB565/ARGB4444 textures uploaded by 2D blits into tiled levels, and a
  CLEAR_ZMASK (0, 300h, 0) a frame inside SCISSOR_BR_0 017F01FFh. Direct3D (3DMark99) draws with 29h in screen
  coordinates (800005C9h, SE_CNTL 2000AA3Eh), D3D blend codes, fog in the specular alpha (PP_FOG_COLOR 06808080h),
  macro-tiled buffers (COLORPITCH 10380h); it loads 2Fh arrays it never draws from.
- **ATI 4.13.7189, Windows 98, Radeon 7200.** OpenGL draws through the TCL with 28h by index from 2Fh arrays (VF_CNTL
  3D4h), the context block 1C14h-1C34h with the clear value at 1C30h, CLEAR_ZMASK (0, 600h, 3FC03FC0h) and 25h
  rectangle box clears; the world draws LEQUAL, later passes EQUAL, with Z_DECOMPRESSION. Direct3D (3DMark2000) uses
  2Ah TCL draws, PP_FOG_COLOR 06B0B0B0h and a DESTCOLOR × ZERO shadow (01090000h).
- **Windows XP in-box (ati2mtag 6.14.10.6462).** Direct3D at 16 bpp with two macro-tiled colour buffers, no depth
  (RB3D_CNTL 9016h), 29h with 80000089h, 2D PAINT clears, macro and micro tiled textures; on the 7200 a texture in
  the AGP window.
- **Windows XP Catalyst 6.11 and 6.13.3276.** The GDI menu fade is a 25h NON_POWER2 quad (RB3D_CNTL 1801h, PP_CNTL
  1012h, TFACTOR_0 alpha). 3DMark 2000 Game 2 relies on RE_TOP_LEFT being ignored without SCISSOR_ENABLE.
- **Linux, Mesa 7.7.1 R100 DRI under KMS.** Every draw is 23h: TCL VF_CNTL 354h on the 7200, software TCL 164h on
  the 7000; RB3D_CNTL 9107h with dither on. xf86-video-ati 6.13.1 composites with a 29h rectangle (VF_CNTL
  000301B8h, TXFORMAT C6h) and plays Xv through NON_POWER2 4:2:2 or planar units.

## Verify

`ctest -R '^ATI\.Radeon$'` runs `tests/video/ati/vid_ati_radeon_test.c` ([Validation](ati-radeon-validation.md)).
The 3D functions:

| Function | Checks |
| --- | --- |
| `threed_reset_tests` | RE_WIDTH_HEIGHT reads 07FF07FFh after reset on both boards and keeps a write |
| `mpeg_row_order_tests` | Packet 31h's mode word: luma row orders 0-2 and chroma order 1 by bit 2 |
| `mpeg_source_pitch_tests` | An inter macroblock with no scaler pitch written, as XP's in-box driver sends it: the sources' pitch from PP_TEX_PITCH |
| `threed_dstcache_mode_tests` | RB3D_DSTCACHE_MODE reads 300h after reset on both boards and keeps a write |
| `threed_setup_tests` | Direct3D triangle (first sequence), OpenGL 25h through W and the viewport, flat shading, culling by winding |
| `threed_threads_tests` | Batched draws on render threads land at frame start and CPU reads |
| `threed_reads_tests` | A held draw stays held through reads of its texture (aperture, engine) and of bytes between its buffers and textures; a read of its colour or a store to its texture lands it |
| `threed_depth_tests` | 16-bit depth test and write, RV100 and R100 Z-mask clears, the 1C30h/1C34h alias |
| `threed_rect_tests` | The three traced rectangle corner orders |
| `threed_pixel_tests` | D3D and GL blend codes, alpha test, auxiliary scissors, RE_TOP_LEFT under SCISSOR_ENABLE, fog, TFACTOR stage |
| `threed_fog_source_tests` | FOG_USE 0 under vertex fog fogs by the specular alpha (0, 80h, FFh) |
| `threed_fog_table_tests` | The XP driver's table load through 1D50h/1D54h; table fog by depth under a Z buffer, an index restart, FOG_USE 3; by W over SE_W0_RANGE under a W buffer: W 25 and 75 of 100 at one z, the perspective-correct W across a triangle |
| `threed_texture_tests` | Micro-tiled RGB565 texture |
| `threed_vertex_order_tests` | FPSPEC and FPFOG after the diffuse colour, before ST0: the specular colour added, the texel S and T pick |
| `threed_strip_winding_tests` | A culled strip's three triangles: none with back faces culled, all with front faces culled |
| `threed_snap_tests` | ROUND_MODE and ROUND_PREC: a left edge at 10.25 and 10.0625 under each mode and step |
| `threed_fill_rule_tests` | Centres on top and left edges drawn, on right and bottom not; a shared diagonal drawn once |
| `threed_wrapen_tests` | WRAPEN_S and WRAPEN_T alone and together: S and T from 0.875 to 0.125 run through 1.0; a line too |
| `threed_border_mode_tests` | CLAMP 6 and 7 with BORDER_MODE read the border colour past S or T 1; 6 without it the last texel |
| `threed_wrap_once_tests` | CLAMP_S and CLAMP_T 3, 5, 6 and 7, with and without BORDER_MODE, bilinear a map before and a map past the texture |
| `threed_route_tests` | ST_ROUTE and a texture behind the GART |
| `threed_combine_tests` | Two modulating stages, T0 + T1, BLEND, ADDSIGNED, SUBTRACT, SUBTRACT reading unit 2, DOT3 at ×4, its sum in alpha but with DOT_ALPHA_DONT_REPLICATE |
| `threed_bus_texture_tests` | Textures outside VRAM re-read at each draw |
| `threed_bump_tests` | PP_ROT_MATRIX's rows and halves, the bump map's own set, behind the GART, 3DMark 2000's shared set, three sets |
| `threed_bump_luminance_tests` | An L6V5U5 map under the drivers' stage 0: PP_LUM_MATRIX scale 1, 0.5, −1, offset 0.25 and −0.25; a V8U8 map unchanged |
| `threed_three_units_tests` | 3DMark 2000's multi-texturing fill rate: one texture on three units over sets 0, 1 and 2, T0 + T1 + T2 |
| `threed_three_stages_tests` | Three stages as ATI's drivers fold them, T1 read twice; a TFACTOR a stage, two values on combine units, three on register combiners |
| `threed_temp_tests` | T0-T2_EQ_TCUR: a stage's output read as T0 (textured) and T1 (not), CURRENT too, kept past a later stage, the alpha alone, a DOT3 sum in T0's alpha |
| `threed_mixed_level_tests`, `threed_padded_level_tests`, `threed_level_tests` | Level offsets, pitches and tilings |
| `threed_macro_micro_texture_tests` | A 128x128 RGB565 texture under TXOFFSET 0Ch read at the ICD's micro-in-macro addresses |
| `threed_dxt_tiled_tests` | DXT levels in tiles |
| `threed_dxt35_tests` | DXT23 and DXT45 blocks: four colours with c0 < c1, DXT3's 4-bit alpha, DXT5's eight-level alpha |
| `threed_yuv_texture_tests`, `threed_planar_yuv_texture_tests` | 4:2:2 byte orders, planar 4:2:0 |
| `threed_planar_chroma_tests`, `threed_planar_subsampling_tests` | The X server's YV12 units: a U edge bilinear in its plane with units 1 and 2 linear, nearest without; U and V of 4x8 and 2x4 under an 8x8 Y |
| `threed_anisotropy_tests` | MIN_FILTER 9-11 at MAX_ANISO 1:1 to 16:1 on a 4:1 minified map: the level and the samples' mean; a plain filter ignores MAX_ANISO |
| `threed_npot_texture_tests` | NON_POWER2 size and pitch |
| `threed_perspective_tests` | PERSPECTIVE_ENABLE on and off |
| `threed_stipple_tests` | The polygon stipple RAM through RE_STIPPLE_ADDR/DATA, RE_MISC offsets, little and big bit order, the 1CC4h alias |
| `threed_line_pattern_tests` | RE_LINE_PATTERN's bits, repeat counts, AUTO_RESET, big order, RE_LINE_STATE carried to the next line |
| `threed_anti_alias_tests` | ANTI_ALIAS 2: a triangle's diagonal and top-left edges half covered, grey; 1: a line between two rows half in each; each code leaves the other's primitives hard; points whole under 3 |
| `threed_rop_tests` | RB3D_ROPCNTL under ROP_ENABLE: XOR, COPY_INVERTED, COPY, off |
| `threed_color_format_tests` | COLOR_FORMAT 3, 7, 8, 9 and 15: a flat colour packed per format, alpha included |
| `threed_a8_mask_tests` | EXA's anti-aliased glyph: coverage added into an A8 mask in COLOR_FORMAT 9, then read on unit 1 under PictOpOver |
| `threed_cache_ctlstat_tests` | The DRM's pixel cache flush: RB3D_DSTCACHE_CTLSTAT and ZCACHE_CTLSTAT read 0, busy clear |
| `threed_color_key_tests` | Texture colour keys: CHROMA_FUNC equal and not equal, the nearest texel's test, the zero rule under a linear filter |
| `threed_i8_alpha_tests` | I8's alpha is I with and without ALPHA_IN_MAP, through an alpha test |
| `threed_stencil_tests` | Stencil ops 3-7 on the RV100 as Mesa's header has them, and on the R100 with its stencil-op bug |
| `threed_depth_tiling_tests` | The R100's depth at Mesa's tiled addresses in formats 0, 2 and 4 and through a Z-mask clear; the RV100's in rows |
| `rv100_depth_tiling_tests` | The RV100's depth under DEPTHPITCH's bits 16 and 17: macro, micro and both, at the colour buffer's addresses |
| `threed_zbias_tests` | ZBIAS_FACTOR as gfx3d's slope-scaled depth bias under ZBIAS_ENABLE_TRI only, the constant added on top |
| `threed_w_buffer_tests` | DEPTH_FORMAT 7, 9, 11, SE_W0_RANGE under W0_NORMALIZE, the drivers' W clears |
| `threed_cube_map_tests` | Faces at PP_CUBIC_OFFSET and TXOFFSET on each unit, both face orders, faces behind the GART, a bump map on a cube map's set |
| `threed_cube_face_size_tests` | Faces of six sizes from TXFORMAT, CUBIC_FACES and F5, each at its own size, in rows, micro tiled and padded |
| `threed_vertex_buffer_tests` | 2Fh with 28h and 2Ah, two arrays, 23h listed and indexed, with [1] 4 and 0, a TCL draw on the RV100 |
| `threed_vc_swap_tests` | VC_SWAP 1-3 on vertex arrays stored swapped; a packet's own vertices unswapped |
| `threed_mmio_draw_tests` | SE_VTX_FMT, SE_VF_CNTL WALK 3 and the vertex dwords through SE_PORT_DATA0 draw at the last; a new SE_VF_CNTL restarts; WALK 2 starts nothing |
| `threed_walk0_tests` | PRIM_WALK 0 draws nothing from arrays (28h) or the packet (29h); WALK 3 draws |
| `engine_time_tests` | 3D busy bits in RBBM_STATUS until the draw's time passes |
| `isync_trig3d_tests` | ISYNC_CNTL TRIG3D_IDLE2D holds each 3D trigger while 2D works; a 3D trigger in the ring behind a 2D fill lands after it |

The TCL functions (`tcl_*_tests`) are listed in [TCL](ati-radeon-tcl.md). Switches: `BOX_VIDEO_TRACE` logs every
register access with the guest's CS:EIP (with `fb` in it, video memory too); `RADEON_GFX3D` picks the gfx3d
backend (`software`, `opengl`, `vulkan`, `metal`; auto when unset); `RADEON_JIT` turns gfx3d's span compiler on (1), off (0) or
`verify` (both, compared).

## Open hardware checks

- Reset values of the 3D registers (POST leaves them undefined on the RV100; the model resets 0 where the RV100 dump
  gives no value); RE_WIDTH_HEIGHT's on the R100.
- Where blend weights and the secondary inputs sit with W0 and texture sets; the Rage 128 vertex format behind RADEON_MODE = 0; what MAOS changes.
- PRIM_TYPE 7, 9 and 10 and PRIM_WALK 0; packet 25h against 29h (no difference seen); whether WAIT_FOR_IDLE (26h)
  waits for more than the engines.
- How the chip picks the fourth corner of a rectangle (all traced orders have the right angle first or second) and
  its rasterization rules: snapping detail and the pixel centre. The fill convention is Direct3D's top-left rule,
  which the part's Direct3D drivers must meet (DirectX 7 SDK, Rasterization Rules; `threed_fill_rule_tests`).
- The Z bias slope (the model uses the larger of the two screen-space slopes) and whether a face drawn as its edges
  or corners takes it; BADVTX_CULL_DISABLE.
- SOLID shading of specular and fog; MMIO draws of walks other than 3, a draw cut short, SE_PORT_DATA0 reads.
- TCL_BYPASS against VF_CNTL TCL_ENABLE: which one routes a draw, and what a TCL draw does on the RV100.
- Whether the R100 family honours AUX_SCISSOR_CNTL as the R200 headers define it (Catalyst programs it on the RV100).
- Whether source 2 reads the diffuse alpha under vertex fog, the source bits being "unused" there (Mesa). Table fog:
  what picks W over SE_W0_RANGE as the index (modelled: a W depth format), FOG_USE 2 and 3 with FOG_TABLE, the
  interpolation between entries, and what 1D54h reads.
- The edge weights of CLAMP 6 and 7 (modelled as GL_CLAMP: half the border), and 4 and 5 under BORDER_MODE.
- The RV100 Z-mask: which mask bits keep a tile (Catalyst's FFFFFFFFh keeps, 0 clears), and the DRM's "2x8 4x1
  tiles"; the R100 HiZ data encoding; ZMASKOFFSET; Z-mask RAM size; the compressed tile format; whether 1C30h-1C34h
  are the same flip-flops as 3230h-3234h; what memory past a buffer's last full entry row the chip writes.
- Catalyst's unknown registers 1D60h, 2D64h, 3260h.
- MICRO_TILE_OPT.
- The dither matrices and error diffusion; ZBLOCK16, DEPTH_XZ_OFFSET, CLRCMP_FLIP, MC_ENABLE.
- T0-T2_EQ_TCUR on hardware (decompiled only); T3_EQ_TCUR and what T3 reads on a three-unit chip.
- Whether the bump map can sit on unit 0 or 1; formats 18 and 19 and whether the luminance applies; whether du and
  dv are over 127 or 128; shadow compare; which texels a CHROMA_KEY 1 filter reads; ANTI_ALIAS's samples and
  rounding, and a pattern on a smoothed line; 3D textures.
- DOT_ALPHA_DONT_REPLICATE at bit 12 (Mesa) or 9 (X, kernel).
- The R100 stencil-op bug as Mesa describes it (modelled so).
- The anisotropic filter's taps, spacing and weights (modelled by the footprint rule), LOD selection,
  YUV_TEMPERATURE and the YUV matrix; planar chroma at odd sizes and of filters other than unit 0's.
- Colour formats 2, 11, 12 and 14 (no driver draws them); which colour byte RGB8 keeps and the alpha a blend reads
  of it; the float Z layouts of depth formats 3 and 5; the 16-bit W below 2^-6; endian code 3 of the colour and
  depth, TXOFFSET's endian codes and both texture swaps at once; whether the occlusion count counts always, and
  the alpha test's and keys' rejects.

## Model choices

These are 86Box's choices where no source decides, not hardware behaviour.

- Registers: plain storage reset to 0, RE_WIDTH_HEIGHT to 07FF07FFh and RB3D_DSTCACHE_MODE to 300h on both boards
  (the RV100's after POST); the cache CTLSTAT registers read 0; 1C30h-1C34h are 3230h-3234h.
- Vertices: a vertex without colour is opaque white, without W or W1
  has W 1, without Q has Q 1, without weights the last ones a vertex carried (see [TCL](ati-radeon-tcl.md#vertex-blending)).
  Array dwords past the arrays read 0; VC_SWAP swaps array dwords only.
- Primitives: codes 7 and 9-15 and WALK 0 draw nothing; MAOS and RADEON_MODE are ignored; an MMIO SE_VF_CNTL of a
  walk other than 3 starts no draw, and SE_PORT_DATA0 reads 0; a TCL draw on the RV100 draws nothing.
- Rectangles: the fourth corner from the right angle, every attribute linear across the rectangle.
- Setup: snapping, winding by area, face modes, provoking vertex clamp, solid specular and fog 0, Z bias slope as in
  [Formats and arithmetic](#culling-shading-and-z-bias), none for a face's edges or corners; points one pixel; wide
  lines only with WIDELINE_ENABLE and widths above 1.
- Colour: formats 3, 4, 6, 7, 8, 9, 15, 9 the red byte, its alpha read FFh; a buffer outside MC_FB_LOCATION draws
  nothing; macro tiles as eight 256-byte rows, paired on odd bands, and both bits as micro tiles in macro tiles
  (ATI's XP OpenGL driver's addresses). Dither is an ordered 4×4 dither for every mode; ROUND_ENABLE rounds.
- Depth: the R100's tiles count from RB3D_DEPTHOFFSET, aligned or not; the RV100's depth is in rows, or in the colour
  tilings under DEPTHPITCH's bits 16 and 17, whatever DEPTH_HYPERZ says; formats 0 and 7 are 16-bit, 2, 3 and 9 24-bit with the stencil byte above, 4, 5 and 11 32-bit
  (7, 9 and 11 W as a float, 3 and 5 Z as the same floats); stencil on the 24-bit formats. Z compression and HiZ
  are not modelled; 3D_CLEAR_ZMASK fills the depth of whole entries at the packet, whatever the clip window; on the
  RV100 any mask bit keeps a tile.
- Blend: factor codes outside 1-13 and 32-42 read as zero; clamped and unclamped forms alike.
- Pixel pipe: gfx3d draws the three textures and the three stages, on its interpreter. SUBTRACT, DOT3, specular
  arguments, a texture two units read and TFACTORs of three values run on gfx3d's register combiners, a stage each,
  its TFACTOR its constant. A colour stage reading current alpha after a DOT3 sum in alpha reads the alpha stage's
  own result, as gfx3d's colour inputs read no blue. A stage with T0-T2_EQ_TCUR runs there too: its output goes to
  a spare or texture register no value read later holds, and CURRENT and those Tn name that register after it.
  T3_EQ_TCUR is ignored.
- Bump: gfx3d's interpreter draws it. du and dv are over 128; the bumped unit's LOD comes from its unmoved
  coordinates. The map reads the coordinates of unit 2's ST_ROUTE set in each traced layout: ATI's two-stage one,
  3DMark 2000's shared set and three sets (`threed_bump_tests`); which gfx3d slot carries them is the model's
  plumbing, not the chip's; a map of a format other than 18, 20 or 21 is not
  drawn. An L6V5U5 map's luminance under PP_LUM_MATRIX scales the bumped texel; T2 then reads one. A stage sampling a
  du/dv texture reads du + 128 as red and dv + 128 as green.
- Textures: codes 9, 13, 16, 17, 19 and 22 not drawn; PP_TEX_SIZE's SIGNED_RGB and SIGNED_ALPHA read biased by half; anisotropic filters by the footprint rule, MAX_ANISO
  5-7 as 16:1; one NON_POWER2 level, no NON_POWER2 DXT, a NON_POWER2 map repeating, mirroring and meeting the
  border (codes 0, 1, 4, 6 under BORDER_MODE) at the next power of two; 4:2:2 texels take their own pair's chroma and
  convert by BT.601 whatever YUV_TO_RGB and YUV_TEMPERATURE say; planar U and V subsampled 1, 2 or 4 on each axis,
  filtered in their own planes by unit 0's filter when units 1 and 2 are linear; cube maps of faces of their own sizes
  at level 0, each laid out at its own size in TXOFFSET's tiles (inferred); no filter across faces, RIGHT_HAND_CUBE not read; WRAPEN wraps from a primitive's first vertex, and not on cube maps.
  Textures outside VRAM are copied through the memory controller at each draw that samples them.
- Fog: FPFOG overrides the source. Table fog (FOG_TABLE, FOG_USE 0) takes the table at the depth, z or under a W
  buffer W over SE_W0_RANGE, interpolated between entries; FOG_USE 2 and 3 keep their vertex source. Shadow compare
  is stored, not drawn. The occlusion count counts from a ZPASS_DATA write to the next store.
- Anti-aliasing: gfx3d's 4×4 coverage in the alpha ([Anti-aliasing](#anti-aliasing)); a smoothed line draws without
  the line pattern, which still moves on (gfx3d's smoothed lines are unstippled).
- Time: a draw lasts the longer of fragments ÷ pipes and bytes at the memory's peak, at SCLK; the setup engine's
  per-triangle time and the texture cache are not modelled.
- Code: [3D engine and packets](../../src/video/ati/vid_ati_radeon_3d.c) ·
  [registers](../../src/video/ati/vid_ati_radeon_3d.h) ·
  [pixel pipe on gfx3d](../../src/video/ati/vid_ati_radeon_gfx3d.c) ·
  [blend stages](../../src/video/ati/vid_ati_radeon_combine.c) ·
  [tiling](../../src/video/ati/vid_ati_radeon_surface.c) ·
  [engine time](../../src/video/ati/vid_ati_radeon_engine.c) · [bus textures](../../src/video/ati/vid_ati_stage.c)

## Sources

- ATI driver traces on the 86Box model, recorded in [ati-radeon.md](ati-radeon.md) (Driver behaviour): Catalyst 6.2
  (Windows 98, C5_30314.INF) on the Radeon 7000 PCI under Quake III demo four and 3DMark99; ATI 4.13.7189 (Windows
  98) on the Radeon 7200 AGP under Quake III and 3DMark 2000; Windows XP SP3 in-box ati2mtag 6.14.10.6462 under
  DxDiag; Catalyst 6.11 and 6.13.3276 (Windows XP) under the desktop and 3DMark 2000; Debian 6.0 with Mesa 7.7.1 and
  xf86-video-ati 6.13.1 under Quake III, Enemy Territory, EXA composite and Xv.
- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM Rev 0.01, August 2000: RBBM_STATUS
  pp. 2-78 to 2-79, ISYNC_CNTL pp. 2-80 to 2-81, WAIT_UNTIL pp. 2-82 to 2-83, DP_DST_ENDIAN p. 2-113 (the endian
  converters' codes), CRTC_OFFSET_CNTL p. 2-205, CRTC_PITCH p. 2-207, SURFACE registers pp. 2-357 to 2-370.
- ATI Technologies, ATI Radeon SDK (2000), HTML pages RadeonPixelPipeline, Fog, Dither, Stencil and the blend
  factor page.
- Steve Morein (ATI), "ATI Radeon HyperZ Technology", Hot 3D session, Graphics Hardware 2000.
- AMD, "Radeon R3xx 3D Register Reference Guide", Revision 1.0, February 2008, p. 97: ZB_ZPASS_ADDR and
  ZB_ZPASS_DATA, the R100's occlusion registers' successors.
- Mesa 20.3.5 classic R100 driver, src/mesa/drivers/dri/radeon (server/radeon_reg.h, radeon_state.c,
  radeon_state_init.c, radeon_tex.c, radeon_tex.h, radeon_texstate.c, radeon_texture.c, radeon_swtcl.c,
  radeon_maos_vbtmp.h, radeon_ioctl.c, radeon_sanity.c, radeon_mipmap_tree.c, radeon_fbo.c, radeon_screen.c,
  radeon_screen.h, radeon_queryobj.c, radeon_context.c),
  https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-20.3.5/src/mesa/drivers/dri/radeon; Mesa commits 4837ea30
  and 3d51c790 (texture and depth tiling).
- Linux 2.6.32 DRM radeon (radeon_state.c, radeon_cp.c, radeon_drv.h, radeon_drm.h),
  https://github.com/torvalds/linux/tree/v2.6.32/drivers/gpu/drm/radeon; Linux 6.12 (r100.c, r100d.h,
  reg_srcs/r100), https://github.com/torvalds/linux/tree/v6.12/drivers/gpu/drm/radeon; Linux commit d524c813
  "drm: radeon hyperz support.." (Roland Scheidegger, Stephane Marchesin; Dave Airlie, 2005).
- xf86-video-ati 6.13.1 (radeon_reg.h, radeon_commonfuncs.c, radeon_exa_render.c, radeon_textured_videofuncs.c,
  radeon_accel.c, radeon_driver.c), 6.9.0 (legacy_crtc.c), and commit 9243791322 "r200: fixup scissors for DDX"
  (Dave Airlie, 2009), https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati.
- DirectFB gfxdrivers/radeon (Claudio Ciccani, 2006), https://github.com/deniskropp/DirectFB: the MMIO vertex port.
- ATI `ati2dvag.dll` 6.13.3276 (Windows XP) and `ati3d1ag.dll` 4.13.7189 (Windows 98), decompiled: the DXVA
  motion-compensation path and the authentication port. Microsoft, `dxva.h` and the DXVA_TCoef4Group reference page.
- ATI `atioglxx.dll` and `ati3d1ag.dll` of the Windows XP driver 6.13.3276, decompiled: the stipple RAM loads,
  RE_MISC at 1CC4h, glBitmap through the stipple, D3DRS_STIPPLEDPOLYGON (Rend2Reg_STIPPLEENABLE,
  Rad1SetRenderStateToHw), the texture colour key (UpdateTextureContext, SetChromaKey,
  InitHWRegistersToD3DRenderStates), the line pattern (glLineStipple and its per-primitive reset,
  Rend2Reg_LINEPATTERN), anti-aliasing (GL_LINE_SMOOTH, GL_POLYGON_SMOOTH and the enableAALines option into
  ANTI_ALIAS; Rend2Reg_ANTIALIAS, EnableAARendering, Rend2Reg_EDGEANTIALIAS).
- The OpenGL Graphics System: A Specification, version 1.5 (Mark Segal, Kurt Akeley, 2003): "Antialiasing
  Application", and antialiasing under "Line Segments" and "Polygons": a smoothed primitive's coverage in the
  fragment's alpha.
- RV100 register dumps after POST, under X and under DRI, Launchpad bug 272991,
  https://bugs.launchpad.net/ubuntu/+source/xserver-xorg-video-ati/+bug/272991.
- OpenGL and DirectX caps dumps of the Radeon 7200 and 7000, Windows XP, Catalyst 6.5:
  https://vgamuseum.info/images/doc/ati/radeon7200.txt, https://vgamuseum.info/images/doc/ati/radeon7000.txt.
- Wikipedia, "Radeon R100 series"; AnandTech, "ATI Radeon VE 32MB" (2001), p. 2: pixel pipelines per chip.
