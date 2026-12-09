# Chip rules in gfx3d

gfx3d names each rule for what it does. This table names the chips that set the rules only some chips have, and the
evidence for each. A change that adds such a rule adds its row. "None cited" marks evidence still owed.

`Gfx3D.Boundary` counts what still names a chip in gfx3d itself (`tests/video/gfx3d/gfx3d_boundary.txt`).

## Triangles and spans

| Rule | Does | Chips | Evidence |
|---|---|---|---|
| `GFX3D_DITHER_FULL_RANGE` | dithers over the destination's whole range | Voodoo, Banshee, Voodoo 3 | fitted to 86Box's Voodoo renderer's dither tables, no mismatches |
| `GFX3D_DITHER_FULL_RANGE_GREEN` | as full range, a 5-bit green less 1 where bit 3 is set and bit 6 clear | Rage Pro, 15 and 16 bpp | measured on a real card (ATI driver 5.30, 3DCIF 4.11.1.2692), for 555 and 565 |
| `GFX3D_DITHER_FIFTEENTHS` | adds t fifteenths of the step less one | 3D Rage, Rage II; Rage Pro other formats | a 4x4 Bayer stand-in: not measured |
| `dither_subtract` | a blend reads the destination with the dither taken back, whether or not the draw dithers | Voodoo | fitted to the renderer's subtraction tables, no mismatches in the 1920 entries a 16-bit destination reaches |
| `span_keep_equal` | a blended channel equal to the destination keeps its bits | 3D Rage, 15 and 16 bpp | none cited |
| `GFX3D_DEPTH_W_FLOAT16` | depth as the W float16 | Voodoo | as 86Box's Voodoo renderer forms, tests and writes it |
| `GFX3D_DEPTH_W_FLOAT` | depth as W = 1 / w in a float: IEEE in 32 bits, its top 24 in 24, a 4-bit exponent biased by 7 over 12 mantissa bits in 16 | Radeon R100 (RB3D_ZSTENCILCNTL DEPTH_FORMAT 7, 9, 11) | ATI's XP driver 6.13.3276, decompiled: Direct3D's D3DZB_USEW to those formats and ComputeWBufferDepth's clear values; both ATI drivers' traces (XP, Windows 98 4.13.7189) clear W 100 to D900h and 42C800h; below 2^-6 in 16 bits none cited |
| `GFX3D_DEPTH_W_FIXED` | depth as W = 1 / w held to 0 to 1, stored over the depth's range as z | NV4, NV5 W buffer | Direct3D's W buffer (D3DZB_USEW); NVIDIA's driver scales w so the far plane's W is 1 (nvCalcRWFar), so no scale of its own; the span compilers leave it to the interpreter, as `GFX3D_DEPTH_W_FLOAT16` |
| `GFX3D_DEPTH_Z_FLOAT`, `depth_float` | depth as a float of an exponent over a bias, a mantissa and a sign bit or none, as IEEE 754's binary formats: the mantissa truncated, held to the field's largest, so stored values order as the depth does; z by `GFX3D_DEPTH_Z_FLOAT`, W = 1 / w by `GFX3D_DEPTH_W_FLOAT`, in 16, 24 (under the stencil byte too) or 32 bits; all fields 0 the IEEE single, its top 24 bits or {4, 12, 7} by the depth's bits, and W's layouts of before | Radeon R100 (float z of 24 bits under the stencil byte, and of 32); NV2A Kelvin (16 bits {4, 12, 7}, 24 bits {8, 16, 127}, no sign); NV10, NV15 float W buffer (widths unknown) | IEEE 754 for the layout; R100: Mesa's register names only, no driver path writes it; NV2A: xemu's two float depth conversions, both tested as data; truncation and holding none cited |
| `GFX3D_FOG_TABLE_W` | fog from a table by the W float16 | Voodoo | as 86Box's Voodoo renderer applies it |
| `GFX3D_FOG_TABLE_W_UNIT` | fog from the depth table's 256 entries at W = 1 / w held to 0 to 1, per pixel | Radeon R100 (PP_FOG_COLOR FOG_TABLE under SE_COORD_FMT W0_NORMALIZE) | ATI's XP driver 6.13.3276, decompiled: under a W buffer SetupFogTable fills entry i for W = i / 255 times the far plane, writes that far plane to SE_W0_RANGE and sets W0_NORMALIZE; the chip's rounding between entries none cited |
| `GFX3D_BLEND_PREFOG_COLOR` | a blend factor of the colour before fog | Voodoo | Glide's GR_BLEND_PREFOG_COLOR |
| `depth_test_constant` | the depth test compares a constant | Voodoo, fbzMode's depth source | zaColor, as 86Box's Voodoo renderer |
| `alpha_in_depth` | the depth words' low byte holds the destination alpha | Voodoo | as 86Box's Voodoo renderer's alpha planes |
| `gfx3d_attr_t.w` | a W iterated apart from z | Voodoo | its own W iterator registers (startW, dWdX, dWdY) beside Z's |
| `GFX3D_PRODUCT_TRUNCATE` | blend products rounded down | Voodoo; 3D Rage, Rage Pro | Glide 3.0 Reference Manual, grAlphaBlendFunction, gives the sum in 255ths; each term truncated as 86Box's Voodoo renderer and both its recompilers do (Voodoo); none cited (ATI) |
| `GFX3D_BLEND_OP_ADD_SIGNED`, `GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED` | the destination plus, or less, the source read as a two's complement byte, the factors unread | NV2A Kelvin (FUNC_ADD_SIGNED, FUNC_REVERSE_SUBTRACT_SIGNED); NV10, NV15 Celsius BLEND codes 6 and 5 | envytools' pgraph_class_kelvin stores them as BLEND codes 6 and 5; nxdk_pgraph_tests' Blend tests read them on the NV2A; the Celsius reading of the codes none cited |
| `GFX3D_FMT_R8`, `GFX3D_FMT_B8`, `GFX3D_FMT_G8B8` | targets of a colour's red byte, its blue byte, or its green and blue bytes; the channels they lack read FFh | Radeon R100 colour format 9 (R8); NV10, NV15 Celsius targets B8 and code 0Ah (Y8, Y16) | Mesa radeon_blit.c, xf86-video-ati radeon_exa_render.c (Radeon); envytools' Celsius surface format codes 9 and 0Ah, which PGRAPH holds as Y8 and Y16 (NVIDIA) |
| `GFX3D_FMT_RGBA8888` | ARGB8888 rotated right by 8: red in the top byte, alpha in the low; a texel's and a target's | Radeon R100 (a texel format) | Mesa's r100 register header names its layout; Mesa's driver never picks it, so no trace; as a target none cited |
| `mux_lsb` | a register combiner mux selects on the low bit of spare 0's alpha, not its top | NV4, NV5 TNT classes' BLEND MASK_BIT LSB; NV10, NV15 RC_OUT_RGB(1) bit 27 clear | rnndb nv4_3d.xml MASK_BIT (LSB, MSB); envytools' pgraph_class_emu_d3d56 copies BLEND bit 5 into RC_OUT_RGB(1) bit 27 |
| `smooth` | a smoothed point's, line's or polygon's alpha weighed by the share of a 4 x 4 grid of samples it holds, before the alpha test | Radeon R100; NV10, NV15 Celsius LINE_SMOOTH and POLYGON_SMOOTH | OpenGL 1.5, "Antialiasing Application"; the grid, the rounding and the edge rule are gfx3d's, none cited for either chip |
| `GFX3D_BLEND_SUM_ONCE` | a blend's sum rounded once | 3D Rage, Rage Pro; the Mach64 scaler's blend | none cited |
| `GFX3D_BLEND_CONST_COLOR` and the other constant factors | blend factors of the state's `blend_color`, each channel's own or its alpha, or 255 less those | NV15 Celsius (BLEND_COLOR) | OpenGL 1.2's imaging subset and EXT_blend_color: glBlendColor and its four factors; arm64's span compiler leaves them to the interpreter |
| `rop` | a raster operation of the colour as stored and the destination, after the blend and dither, before the write mask | Radeon R100 (RB3D_ROPCNTL); NV15 (COLOR_LOGIC_OP) | OpenGL's per-fragment order: blending, dithering, then the logical operation; ATI's XP driver 6.13.3276, decompiled: Direct3D's ROP2 and OpenGL's glLogicOp to RB3D_ROPCNTL |
| `gfx3d_line_stipple_t` | a line drawn only where a repeated bit pattern is set, walked from its first end, clipped pixels counted, the place carried to the next line | Radeon R100 (RE_LINE_PATTERN, RE_LINE_STATE) | OpenGL's glLineStipple: bit (s / factor) mod 16 for fragment counter s; ATI's XP driver 6.13.3276, decompiled: glLineStipple and Direct3D's LINEPATTERN to RE_LINE_PATTERN |
| `GFX3D_MAX_CLIP_RECTS`, eight | clip rectangles of a draw or blit, each including or excluding | NV10, NV15 Celsius window clip rectangles | none cited |
| `depth_slope_bias` | a triangle's depth offset by a factor times its greater depth step, before `depth_bias`; lines and points take none, or `depth_slope`, the step of a polygon they outline | NV10, NV15 Celsius polygon offset | glPolygonOffset's factor, which offsets a polygon drawn as lines or points by its own slope; Direct3D 9's D3DRS_SLOPESCALEDEPTHBIAS |
| `blend_wrap` | a blended channel wraps, not clamped | Rage 128, triangles and blits | Rage 128 SDK Table 6-17 |
| `dest_zero_extend` | a destination under 8 bits widens with zero bits | Rage 128 | Rage 128 RRG DP_DATATYPE; how the chip widens is not documented |
| `gfx3d_operand_t.quantize` | an operand weighs by its top 4 bits | Rage Pro composite modulate | fitted to 1352 RGB565 combinations; alpha not measured |
| `key_color` | a CI4 or CI8 texel's keys compare its colour from the palette, not its index | NV10, NV15 Celsius (TEX_COLOR_KEY of an INDEX8 texture) | NVIDIA's GeForce Direct3D driver sends the palette entry's colour as TEX_COLOR_KEY for an INDEX8 texture |
| `gfx3d_combine_key_t` | drops a pixel on a combiner source's key | Voodoo chroma key and alpha mask; 3D Rage TEX_AMASK_AEN; Rage Pro alpha test | as 86Box's Voodoo renderer tests them (Voodoo); none cited (ATI) |
| `gfx3d_detail_t` | a detail texture's factor | Voodoo | MAME's Voodoo renderer, no hardware trace |
| `GFX3D_WRAP_MIRROR_COMPLEMENT` | mirrors by complementing, taps wrap | Voodoo, tLOD's mirror bits | S and T complemented in odd repeats, as 86Box's Voodoo renderer and both its recompilers do; no spec or trace |
| `GFX3D_WRAP_MIRROR_ONCE`, `_MIRROR_ONCE_BORDER`, `_CLAMP_GL`, `_MIRROR_ONCE_GL` | mirrors once about 0, then the edge texel or the border; holds the coordinate to the map, the border weighing half at its edge, after \|s\| or not | Radeon R100 (TXFILTER CLAMP_S, CLAMP_T 3, 5, 6, 7) | Mesa 20.3.5 radeonSetTexWrap writes 6 for GL_CLAMP, 3 for GL_MIRROR_CLAMP_TO_EDGE_EXT, 7 for GL_MIRROR_CLAMP_EXT, never 5; the half border at the edge as Mesa's swrast takes GL_CLAMP; the chip's own edge weights none cited |
| `GFX3D_FMT_YUV_PLANAR`, `chroma_filtered` | planar YUV whose U and V bytes cover 1, 2 or 4 texels on each axis; Y, U and V each filtered in its own plane at the stage's coordinates, then converted | Radeon R100 (PP_CNTL PLANAR_YUV: units 1 and 2 give unit 0 its U and V) | xf86-video-ati 6.13.1 radeon_textured_videofuncs.c draws YV12 and I420 as three Y8 textures, U and V at half size, each LINEAR in its own unit, U and V on the second coordinate set; the chip's taps, rounding and border none cited (a border tap reading border_color as AYUV8888 is gfx3d's) |
| `max_aniso` | anisotropic filtering: N = min(ceil(Pmax / Pmin), max_aniso) samples along a minifying pixel's longer derivative at the level of detail log2(Pmax / N), their mean rounded down | Radeon R100 (TXFILTER MIN_FILTER 8-11 with MAX_ANISO 0-4, 1:1 to 16:1); NV10, NV15 Celsius TEX_ENABLE ANISOTROPY | Mesa 20.3.5 radeon_tex.c and ATI's XP driver 6.13.3276 (Rend2Reg_ANISOTROPY) set the bits; the rule is EXT_texture_filter_anisotropic's suggested footprint, an approximation: no source gives either chip's taps, spacing or weights; Celsius 1 as max_aniso 2 none cited |
| `gfx3d_parity_t` | levels of one parity hold texels | Voodoo, tLOD's LOD_SPLIT and LOD_ODD | Glide's grTexSource evenOdd (GR_MIPMAPLEVELMASK_EVEN, _ODD) splits a chain between two TMUs |
| `GFX3D_FILTER_RULE_CELLS` | nearest and linear in 65536ths, scaled by 2^-20 | 3D Rage, Rage Pro | measured on a Rage Pro; the rounding inferred |
| `weight_bits` (texture) | linear weights of fewer bits | Rage Pro (3 for VQ, 4 for the others); Voodoo (4) | measured on a Rage Pro; 86Box's Voodoo renderer takes 4-bit fractions of S and T, no spec or trace (Voodoo) |
| `GFX3D_LOD_TRIANGLE_W` | lod of the first vertex plus -log2 w | Rage Pro | measured (3DCIF 4.11.2692); the reciprocal inferred |
| `GFX3D_LOD_MAX_DERIVATIVE` | lod from the largest derivative | 3D Rage spans | none cited |
| `GFX3D_MIP_OTHER_ALPHA` | one pass of a two-pass trilinear filter | 3D Rage spans | the Windows 95 ATI Direct3D HAL's trilinear (TEX_BLEND_FCN 3) |
| `texel_offset` | coordinates offset by a fraction of a texel | NV3 class 17h, CONFIG bits 1:0 | rnndb nv3_3d.xml D3D0 CONFIG INTERPOLATOR lists ZOH_CORNER, ZOH_CENTER, FOH_CENTER, its values unwritten, taken in list order: 0.5 for 0, 0 for 1; checked against the earlier NV3 renderer's 48 D3D0 vectors, not hardware or a driver trace; FOH_CENTER at 0.5 unverified |
| `gfx3d_fixed_rule_t` | how a span's fixed-point sum reads | 3D Rage spans; the Mach64 scaler's alpha | Mach64 RRG-G02700 ch. 6; the Windows 95 HAL carries a colour outside S.8.12 and back |
| `gfx3d_draw_spans` | spans a trapezoid engine walks | 3D Rage, Rage Pro trapezoids and 3D lines | Mach64 RRG-G02700 ch. 6; VT/RAGE RRG 4-46; ATI3DCIF 4.03.2510 |
| `gfx3d_memory_t` entries' low bits | a page entry's bits below `page_shift` XOR into the offset in its page, swapping blocks of it | NV15, 128-bit DDR tiles | envytools tile_translate_addr |
| `log2_interleave`, `phase` | a buffer holds every 2^n-th row alone; draws and fills leave out the rest, dither and stipple read the screen's row | Voodoo 2, each board of an SLI pair | as 86Box's Voodoo 2 SLI keeps them: the board by initEnable's master/slave bit, screen row y at its row y >> 1; no trace |
| `byte_xor` of `gfx3d_buffer_t` and `gfx3d_texture_t` | byte a lies at a xor byte_xor, 0 to 3, after the layout and before the memory's pages: 1 swaps the bytes of 16-bit words, 3 reverses those of 32-bit words, 2 swaps their halves; draws, fills and blits read and write through it a pixel at a time, a compose layer reads its buffer as stored | Radeon R100 (colour, depth and texture endian swaps: none, of 16-bit words, of 32-bit words and, for textures, of their halves) | as a big-endian buffer is read by a little-endian host; Mesa's r100 driver writes no swap, so no trace; none cited |
| `count_passed`, `gfx3d_renderer_passed` | a count of 64 bits of the pixels a draw's clip, stipple, keys, alpha, stencil and depth tests let through, a test that is off letting all through, written or not; read after `gfx3d_synchronize`, the threads' counts added up there | Radeon R100 (a count of the fragments passing stencil and depth, zeroed by a write and stored to memory on request) | OpenGL's ARB_occlusion_query SAMPLES_PASSED, one sample a pixel; Mesa's r100 query objects (radeon_queryobj.c) clear the count, draw, then store it; whether the chip counts the alpha test's and keys' rejects none cited |

## Blits

| Rule | Does | Chips | Evidence |
|---|---|---|---|
| `rows_first` | a linear filter along y first | Mach64 scaler | Rage Pro PRG §8.9.1: two lines blended vertically, then horizontally |
| `weight_bits` (blit) | linear weights of 4 bits | Mach64 scaler | Rage Pro PRG §8.9.1, 4-bit coefficients |
| `GFX3D_CONVERT_YUV_FILTERED` | filters YUV before it converts | Mach64 scaler | Rage Pro PRG §8.9.1, converted after blending |
| `key_after_blend` | the source key compares the blended, packed pixel | Mach64 scaler, CLR_CMP_SRC 1 | none cited |
| `GFX3D_BLIT_STORE_AVERAGE` | (S + D) / 2 in pieces | Mach64 2D mix 17h; Mach64 scaler; Rage 128 MPEG | Mach64 RRG 3-35 and 3-37; ATI DirectDraw driver (macxdd32 4.11); ATI MPEG driver (atimcraa.dll), rounded up |
| `gfx3d_blit_residual_t` | adds IDCT blocks to a prediction | Rage XL, Rage 128 | XL/XC RRG ALPHA_TST_CNTL 5-19; ATI MPEG drivers (atimcrae.dll, atimcraa.dll) |
| `gfx3d_blit_select_t` | a mono bit picks each pixel's source and mix | Mach64 2D | none cited; the same form as S3's foreground and background mixes, not used by S3 code |
| `gfx3d_blit_boundary_t` | polygon fill by a boundary's bits | Mach64 2D | Rage Pro PRG 2-43 |
| `gfx3d_blit_triples_t` | packed 24 bpp a byte a pixel | Mach64 2D, DST_24_ROT_EN | Rage Pro PRG 4-7 |

## Scan-out

| Rule | Does | Chips | Evidence |
|---|---|---|---|
| `GFX3D_CURSOR_PAIRS`, `nibbles` | 2 bits a pixel, or nibbles two to a byte | Mach64 | as the Mach32's (Programmer's Guide 2-49); nibbles none cited |
| `GFX3D_WIDEN_ZERO` | a 5- or 6-bit channel widened with zero low bits | Voodoo 1 and 2, Banshee, Voodoo 3: 16-bit pixels into the CLUT, and the overlay; Mach64 and Rage 128 overlays with PIX_EXPAND clear | as 86Box's Voodoo display indexes the CLUT; no spec or trace (Voodoo); Mach64 RRG-G02700 5-8, SCALE_PIX_EXPAND 0 "zero extend", the Rage 128's OV0_SCALE_CNTL bit 0 taken as the family's (ATI) |
| `GFX3D_WIDEN_SCALE` | v * 255 / (2^n - 1), rounded down | Banshee, Voodoo 3: the 16 bpp desktop with the CLUT bypassed | 86Box's video_16to32 table, which the SVGA core's 16 bpp renderer showed it through; no hardware evidence |
| `GFX3D_CURSOR_MASK_SELECT` | a set mask bit stores colors[select], a clear one keeps the pixel | Banshee, Voodoo 3, the X11 cursor mode | as 86Box's Banshee code; spec not checked |
| `gfx3d_overlay_keys_t.mix` | which key results show the overlay | Mach64, Rage 128, Banshee, Voodoo 3 | VT/RAGE RRG 5-10; Rage 128 Multimedia supplement and its X driver, function 3 a guess (ati2dvaa.dll); vidProcCfg's chroma-key bits, bit 6 inverting, as 86Box's Banshee code, spec not checked (Banshee, Voodoo 3) |
| `gfx3d_video_gains_t` | brightness and chroma gains in place of the controls | Rage 128 | Rage 128 Multimedia supplement, OV0_COLOUR_CNTL |
| `gfx3d_subpicture_t` | a DVD subpicture blended into the overlay | Rage 128 | modelled from driver writes; a captured subtitle decodes; Rage 128 GCS p. 4-4 |
