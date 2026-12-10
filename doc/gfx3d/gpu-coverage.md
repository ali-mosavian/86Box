# What the GPU backends draw

The Vulkan, Metal and OpenGL backends (`gpu/gfx3d_gpu.c`) take an operation only where they store software's bytes,
or software's within a bound named below. Anything else is refused and drawn in memory, between what the backend drew
before and after it (`architecture.md`).

A refusal is by design, or debt with the phase that removes it:

| Phase | Moves to the GPU |
|---|---|
| G0 | nothing new: each approximation in per-pixel arithmetic becomes exact, in the commit that removes it |
| G1 | triangle rules refused today, with their tables in an integer table image |
| G2 | 2D into the GPU's copies: fills across bytes a pixel, ROP fills, keyed and ROP copies, mono, stretch, lines |
| G3 | scan-out from the card: frame, overlay, cursor, then YUV, the scaler and screen filters |

A phase lands only with its exact path: a draw the GPU takes today is never refused on the way.

## Operations

| Operation | On the GPU | Otherwise |
|---|---|---|
| `gfx3d_draw`, `gfx3d_line`, `gfx3d_stippled_line`, `gfx3d_point` | yes, but for the refusals below; a stippled line as the runs its stipple leaves | |
| `gfx3d_draw_spans` | never | by design: spans step wide fixed point sums, and X error diffusion reads the pixel before |
| `gfx3d_wide_line`, `gfx3d_stippled_wide_line` | never | debt, G1: every NV10 and NV15 Celsius line; as the runs of pixels the walk covers, as a thin line is drawn |
| `gfx3d_fill` | into memory when no copy overlaps; into the one overlapping copy of the same buffer and pixel size when it holds the value exactly | refused: G2; into an interleaved buffer that a copy overlaps: debt, until SLI draws on the GPU; into a buffer whose bytes swap (`byte_xor`) that a copy overlaps: debt, as for draws |
| `gfx3d_blit` | a plain copy (`plain_copy`) from a copy holding drawing memory lacks; a blit of motion compensation (`mc_shaped`, below) | nothing held, overlap, or a split page: in memory, by design, as the CPU is cheaper there; from or into a buffer whose bytes swap (`byte_xor`): debt, as for draws; any other blit: G2 |
| `gfx3d_blit_line`, `gfx3d_blit_triangle` | never: the backend has no such operation | G2 |
| `gfx3d_compose_*` | never: compose runs on the CPU | G3 |

## Blits of motion compensation

Only a blit that asks for a residual, `GFX3D_BLIT_STORE_AVERAGE` or a linear filter with `round` and `round_once` is
looked at, so no other blit changes path. `gfx3d_mc.frag` draws one as a block: Y8 rows in video memory, one rect
inside the clip, rop `0xcc` or an average with `average_breaks` 0, from a Y8 source in video memory at a texel a pixel,
nearest or linear, or from one byte of the caller's; the residual's int16 values from the caller's memory. Blocks are
held until something needs what they write, a draw for each copy they write.

| Refused | Why | Kind |
|---|---|---|
| steps other than a texel a pixel, `clamp`, a `limit` with a linear filter | the scaler's stretches and held edges | G2 |
| `weight_bits` 1 to 7, `rows_first` | the scaler's 4-bit weights, along y first | G2 |
| a YUV conversion, `to_yuv`, a reduction, a dither | the scaler's colour paths | G3 |
| keys, `key_taps`, `key_after_blend`, an alpha mask, a pattern, a selector, a boundary, triples, a blend, depth | not motion compensation | G2 |
| `clip_rects`, more than one rect, a rect the clip cuts | | G2 |
| an average with `average_breaks`, as the scaler's YUV422 average | the breaks stop the carry between pieces | G2 |
| an average with a residual | | by design: the engine adds it in a blit of its own |
| `GFX3D_BLIT_WALKED` with a source over the destination but not on it | each pixel reads those before | by design |
| a buffer that interleaves, swaps bytes or lies in paged memory; a row that crosses the end of a pitch | copies hold rows of video memory | by design |
| a source or residual outside its memory | | by design |

A copy that grows left of or above what it holds moves into new images on the device, its old ones released at the
next submit. A region of another pitch over a copy holding drawing, as a frame picture's over a field picture's,
writes that copy back first: a device finish. Both settle once a decoder's pictures have their copies.

## Draws refused

The conditions `begin` tests before a draw, and the predicates it calls.

| Refused | Why | Kind |
|---|---|---|
| a destination alpha drawn apart that its second draw cannot follow (`splits_alpha`), or under a stencil test | the device blends the alpha in a draw of its own | debt, G1 |
| more texture stages than `GFX3D_GPU_TEXTURES`, two, of `GFX3D_MAX_TEXTURES`' three | the shader's stages | debt: a third stage in the shader |
| a bump map (`gfx3d_bumps`) | the shader moves no coordinates | debt: a bump step in the shader |
| a stencil its depth's words do not hold apart (`stencil_fits`) | a depth and stencil image holds them apart | by design |
| `fog_from_table` `GFX3D_FOG_TABLE_DEPTH`, `GFX3D_FOG_TABLE_W_UNIT` | the fog table | debt, G1 |
| `depth_test_constant` with a depth write | | debt, G1 |
| `GFX3D_DEPTH_Z_FLOAT`, or `GFX3D_DEPTH_W_FLOAT` with `depth_float` given, with a depth test or write (`depth_drawable`) | the shader's W encoder holds the widths of before | debt: the widths as data in the shader's encoder |
| `depth_slope_bias` with a depth test or write | the shader writes the depth, which the device's slope bias never reaches | debt: the slope term in the shader |
| `alpha_in_depth` that a blend or test reads (`planes_drawable`) | the alpha planes are the depth image | debt, G1 |
| `dest_key` | the destination key | debt, G1 |
| `color_constant` | | debt, G1 |
| `rop` other than `GFX3D_ROP_SRCCOPY` | the shader has no raster operation | debt, G1 |
| `blend_arithmetic` other than `GFX3D_BLEND_TERMS` | a sum rounded once | debt, G1 |
| a fixed-function blend by a constant's colour and by its alpha, the colour not its alpha in every channel (`constant_drawable`) | the device has one blend constant and no factor of its alpha | by design |
| `GFX3D_DITHER_FULL_RANGE_GREEN`, `dither_red_max`, `GFX3D_DITHER_4X8` with a dither or `dither_subtract` (`dither_drawable`) | the dither tables | debt, G1 |
| `combiner.select_bits`, a combine unit that is not plain, as a quantized operand (`combiner_drawable`) | | debt, G1 |
| a texture keyed on its nearest texel or by a `key_rule`; `GFX3D_FILTER_RULE_CELLS`; `GFX3D_LOD_TRIANGLE_W` (`samplable`) | | debt, G1 |
| `GFX3D_LOD_MAX_DERIVATIVE`, `GFX3D_MIP_OTHER_ALPHA` (`samplable`) | span rules: spans draw in memory | by design |
| a texture chain split between memories (`gfx3d_texture_split`) | | by design |
| a cube map, its faces of the map's size or of their own (`face_sizes`), in their own orders or not (`face_order`) (`samplable`) | the shader samples one face of a 2D map | debt: a cube sampler in the shader |
| `GFX3D_WRAP_CLAMP_GL` or `_MIRROR_ONCE_GL` on a map short of its level (`clamp_width`, `clamp_height`; `samplable`) | the shader holds the coordinate to the level | debt: the map's size in the shader |
| a planar texture with `chroma_filtered` (`samplable`) | the decode converts each texel before the shader filters | debt: the planes in the shader |
| a texture that samples anisotropically (`gfx3d_texture_anisotropic`; `samplable`) | a host GPU's anisotropy is its own rule | debt: the samples in the shader |
| `count_pixels` | the renderer counts the pixels of a draw in memory | debt: a count pass on the device (SDL_gpu fragment shaders get no writable storage) |
| a colour buffer, a depth buffer the draw uses or a texture (`samplable`) whose bytes swap (`byte_xor`) | copies and the texture cache hold bytes as memory stores them | debt: the swap in the copies' and textures' uploads and read-backs |
| a texture of signed channels (`signed_channels`; `samplable`) | the decode reads texels unsigned | debt: the flip in the decode |
| a stage sampling a `GFX3D_FMT_L6V5U5` texture itself (`samplable`) | a bump format, sampled where bumps are | by design, as a bump map |
| a colour or depth buffer in a `gfx3d_memory_t` of its own | copies come from video memory | by design |
| a colour buffer that interleaves, or a depth buffer that does and that the draw uses (`log2_interleave`) | copies hold every row of a buffer | debt, until SLI draws on the GPU |
| a target whose pixels a page splits (`pages_hold`) | copies go a page at a time | by design |
| a target of 10 bits a channel | software clears its low bits | debt, G1 |
| colour and depth in the same bytes | no device interleaves them | by design |
| no image for a copy, a texture or the blend's destination copy | the device's limits | by design |

## Approximations

| Approximation | Bound | Kind |
|---|---|---|
| Interpolation in single precision; software sets up in double | a step in a channel, 1 at 16 bits of depth, and 4 pixels a case beyond (`OUTLIERS`) | kept |
| `GFX3D_PRODUCT_TRUNCATE` in the device's blending, which rounds | a step a layer, two at 8 bits a channel; layers add up | kept: the shader's blend copies the target each batch and took half again as long on a Voodoo 3 |
| `GFX3D_DITHER_FIFTEENTHS` drawn as `GFX3D_DITHER_TRUNCATED` | a step | G0 |
| A dither before a fixed-function blend; software dithers after it | a step, one layer (Voodoo.Gfx3D); no gfx3d test | G0 |
| Depth past 24 bits | exact to 24 bits (`to_depth`) | G0 |

A tolerance in `gfx3d_gpu_test.c` stands for one of these rows.
