# 3dfx Voodoo graphics cards

The Voodoo Graphics, Voodoo 2, Banshee and Voodoo 3 share one pixel
pipeline (`vid_voodoo_render.c`, with recompilers for x86-64 and arm64
hosts). With the `gpu_renderer` option on, the default, triangles are
drawn through gfx3d instead (`vid_voodoo_gfx3d.c`): on the host GPU
where it draws a state exactly, otherwise in gfx3d's software
interpreter. Without a host GPU that starts, and with SLI, the pipeline
above draws them.

## Pixel pipeline

What each stage does, as the emulator models it, and how that was
established.

- Coverage. A pixel is drawn when its centre lies in the triangle: left
  edges and the top in, right edges and the bottom out (Glide
  Programming Guide, chapter 4). The renderer takes each edge's x at the
  row's centre exactly, rounded up to 16.16, and the first pixel at or
  past x - 1/2. It rounded x by 7/16, a rounding for y's 4 fractional
  bits, and stepped a truncated slope down the rows, so an edge within
  1/16 of a centre missed or took a pixel. Found by the tdglide guest
  program's triangles; gfx3d drew them right.
- Depth. The pixel's depth is `Z >> 12`, or with `FBZ_W_BUFFER` the
  16-bit float of W. `FBZ_DEPTH_BIAS` adds zaColor[15:0] as a signed
  value and holds the sum to 16 bits. `FBZ_DEPTH_SOURCE` tests
  zaColor[15:0] against the stored depth in place of the pixel's depth,
  but a write still stores the pixel's depth. The depth is written only
  when `FBZ_DEPTH_ENABLE` and `FBZ_DEPTH_WMASK` are both set. Found by
  comparing the renderer with gfx3d. The interpreter's `DEPTH_TEST()`
  macro used its operand unparenthesised, so with the depth source every
  pixel passed while zaColor's depth was non-zero. Both recompilers
  compared correctly.
- Detail factor (`tc_mselect` and `tca_mselect` 4). tDetail holds a
  bias (a signed 6-bit LOD), a scale and a max. Below the bias the
  factor is `((bias * 256 - lod) << scale) >> 8`, held to max; from the
  bias on it is 0 (SST-1 and Voodoo2 specifications, tDetail). Here
  `lod` is the TMU's calculated LOD in 8.8, before its bias and clamp:
  Glide's references define the detail factor on "the calculated LOD
  before grTexLodBiasValue is added" (Glide 2 and 3 Reference Manuals,
  `grTexDetailControl`), and tLOD adds the bias before the clamp.
  Whether the LOD dither counts is not documented; it does not here.
  gfx3d counts the same, in software and on the GPU: a stage that
  reads its detail factor derives its LOD even where its sampling needs
  none. The renderer used the LOD's integer part, read the bias as
  unsigned, and went negative past the bias, so distant detail-textured
  pixels blended with garbage. Then it, both recompilers and gfx3d took
  the biased and clamped LOD, as MAME does, so a map magnified past
  lod_min faded by lod_min's distance. Found by tdglide's detail cases.
- Dither. A 5-bit channel is `((c << 1) - (c >> 4) + (c >> 7) + t) >> 4`
  and a 6-bit one is `((c << 2) - (c >> 4) + (c >> 6) + t) >> 4`. `t` is
  the 4x4 Bayer matrix (0 to 15), or the 2x2 matrix {2, 10}, {14, 6}.
  These formulas were fitted against the renderer's dither tables, with
  no mismatches.
- LOD dither (textureMode bit 4). Before the lodmin/lodmax clamp a
  pixel's LOD gains a quarter level for each step of the top two bits of
  the 4x4 matrix above, at the colour dither's place: 0 to 3/4, 3/8 on
  average as the SST-1 spec gives it. The spec has no pattern; this is
  MAME's (BSD-3, Aaron Giles), whose whole sixteenths would average
  15/32, not 3/8, so the step is inferred. Neither pipeline dithered the
  LOD. gfx3d has no LOD dither yet, so the host lane draws it undithered.
- Alpha blending. Glide defines it as `R = min(255, Rs sR + Rd dR)`
  per channel, with factors in 255ths (Glide 3.0 Reference Manual,
  `grAlphaBlendFunction`). The renderer and both recompilers weigh each
  term as `x * f / 255` truncated, matching the specification's
  truncating datapath, and gfx3d's software does the same (a host GPU
  rounds, see Model choices). The alpha channel's
  factors are only zero and one (Voodoo2 specification, `alphaMode`).
  The destination factor `A_COLORBEFOREFOG` (Glide's
  `GR_BLEND_PREFOG_COLOR`) weighs by the source colour before the fog
  unit, for multipass fog.
- Dither subtraction (`FBZ_DITHER_SUB`, with the `dithersub` option on).
  Before a blend, each destination colour channel of b bits that is not
  0 is raised by `2^(8-b) * (8 - t) / 16` rounded down, plus one, and
  held to 255. `t` is the threshold of the dither matrix `FBZ_DITHER_2x2`
  selects, and this applies whether or not the draw itself dithers.
  Fitted against the renderer's subtraction tables, with no mismatches
  in the 1920 entries a 16-bit destination reaches.
- Fog table. Its 64 entries and their deltas are indexed by the 16-bit
  float of W shifted right by 10. The fraction is bits 9-2, and the fog
  is `entry + (delta * fraction >> 10)`. Nothing fogs without `FOG_ENABLE`, not even
  `FOG_CONSTANT`, which otherwise adds the fog colour.
- Chroma key and alpha mask. The chroma key compares the colour path's
  other input (rgb_sel). The alpha mask tests bit 0 of the alpha path's
  other input (a_sel). Either drops the pixel's colour and depth.
- Alpha planes (`FBZ_ALPHA_ENABLE`). The aux buffer holds the
  destination alpha in its words' low byte, and a blend reads it there.
  With `FBZ_DEPTH_WMASK` the pixel's alpha is written to the aux buffer in
  place of its depth, with or without `FBZ_DEPTH_ENABLE`. The alpha blend
  only weighs by 0 or 1 (`AFUNC_AONE`), so the alpha written is 0, the
  source's, the destination's, or their sum held to 255. A depth test
  still reads the aux words as depths.
- Stipple (`FBZ_STIPPLE`). In pattern mode (`FBZ_STIPPLE_PATT`) a pixel
  draws where bit `7 - (x & 7)` of byte `y & 3` of the stipple register
  is set, with x and y the frame buffer's column and row (Voodoo2
  specification, fbzMode). In rotate mode the spec has the pixel test
  bit 31 and then rotate the register left, and the register keeps its
  place across triangles. The renderer and both recompilers rotate
  before they test and reload the register for every triangle. gfx3d
  draws pattern mode and not rotate mode, which depends on the order
  pixels are drawn in.
- Texture mirroring (`tLOD` mirror bits). The TMU holds S and T in
  4096ths of a map and, in odd repeats, complements that integer before
  filtering. The bilinear taps then repeat, so at the mirror's edge they
  read the last texel and the first. gfx3d's `GFX3D_WRAP_MIRROR_COMPLEMENT`
  does the same; point sampling equals a true mirror.
- Perspective-corrected S and T. S/W and T/W are truncated to the
  TMU's 1/16 texels, so point sampling takes the texel whose centre is
  nearest (Glide Programming Guide, chapter 9), as MAME does and as the
  renderer always did without perspective. Both pipelines rounded them
  to the nearest 1/16, which took a coordinate up to 1/32 texel short
  of an edge onto the next texel and moved bilinear weights at coarser
  levels. W's 2^48 reciprocal is truncated; a positive coordinate takes
  one more of it where it is inexact, so a quotient exactly on a texel
  edge stays on it. tdglide's trilinear suite showed it.
- TMU combine. Every TMU combines its texel with the unit upstream by
  all nine bits of its colour and alpha combine (Voodoo2 spec,
  textureMode). TMU1, the last, takes 0 for that input; TMU0 takes
  TMU1's result, or 0 on a one-TMU board. A TMU0 that is not sampled
  (pass-through) passes TMU1's result on. The renderer combined TMU1
  only where it subtracts its texel, never inverted it, and left a TMU
  that samples alone uncombined; gfx3d mapped the same. tdglide's
  texcomb suite showed it: Glide's ZERO on an unused TMU1 still reached
  TMU0's other, and an inverted LOCAL drew the texel.
- Texture cache. A texture is decoded to ARGB once and taken again while
  each level's address, its layout and format bits of tLOD and
  textureMode, and the table it decoded through (the palette or the
  selected NCC table, by an order-sensitive checksum) are the same; the
  hardware decodes each texel as it samples it. The key had no format,
  no NCC table and only texBaseAddr, and an XOR of the palette, so a new
  NCC table, the other one selected, a rotated palette, another format
  or a level moved under tLOD's multiple base addresses left old texels.
  Found by the tdglide guest program's NCC cases.
- Mip level layout. Each level takes its width times its height in
  texels, a side that halves below one texel kept at one, and the next
  level starts after it: Voodoo3's Glide 2 places its levels so (its
  level size table, decompiled), as the other Glides do, and MAME lays
  them out the same. The Voodoo3 layout let a side halve to zero, so an
  8:1 texture's 4x1, 2x1 and 1x1 levels took no room and read the level
  before. tdglide's texmem suite showed it on the last level.
- Split mip maps (tLOD lod_tsplit). The unit holds lod_odd's parity
  alone, and a LOD whose level it lacks reads the next level it holds,
  as MAME takes the next LOD it owns; textureMode's trilinear bit only
  turns the blend. The Voodoo3 layout keyed the levels to the trilinear
  bit, so without it a split map read each level with the one before's
  size, and the odd unit's LOD 1 read level 0. tdglide's texmem suite
  showed it with split maps.
- Banshee and Voodoo3 split layout. A split map holds its own parity's
  levels of 16 bytes or more, each side kept at two texels, and after
  them every level under 16 bytes, of either parity, packed as unsplit:
  the Glide 2 both chips run places a split level so
  (grTexDownloadMipMapLevelPartial and grTexTextureMemRequired,
  decompiled); grTexSource's base agrees but for a 16-bit 8:1 map's 8x1
  level, which it takes a texel high. MAME keeps the own parity's levels
  alone. The layout left the other parity's small levels out, so a
  16-bit square map's 1x1 level on the even unit read 8 bytes early:
  tdglide's trilinear suite drew it black between LOD 7 and 8. Banshee
  kept Voodoo2's layout, so its split maps read levels 6 to 8 from the
  wrong place: tdglide's texmem suite showed it.
- TMU configuration (`trexInit1` bit 18). The TMU sends its configuration
  word in place of its texel, a byte to a channel with blue lowest. Glide
  sets the bit while it probes a board; a Voodoo2's word is 8D1h.
- Clipping (`FBZ_CLIP`). Off, only the triangle's vertices limit the rows
  drawn, whatever the display height. Glide's probe draws before it sets
  a display mode.
- Fast fill. It fills the clip with color1, and the aux buffer with
  zaColor's depth, or with its alpha (bits 31:24) when the alpha planes
  are on. SST-1 spec 5.23 names only the depth, but Glide's
  `grBufferClear` loads the alpha byte to clear the planes. The renderer
  and gfx3d wrote the depth half to the planes.
- Pixel counters. nopCMD clears them only with bit 0 set (SST-1 spec
  5.22). Glide writes 0 to it to wait for idle, between a triangle and
  `grSstPerfStats`, and that write cleared them. A fast fill counts its
  pixels in fbiPixelsOut whatever the RGB mask (5.35), an SLI board the
  rows it keeps; it counted none. Found by the DOS Glide guest cases on
  a Voodoo Graphics. A pixel the alpha mask (fbzMode bit 13) drops
  counts in fbiAfuncFail (5.34); the renderer and both recompilers
  dropped it uncounted.
- Pixel counters on the host GPU. Triangles drawn through gfx3d
  counted nothing. They now count through gfx3d's counters (in from
  walked, chroma from the first combiner key, Z from depth, A from the
  alpha mask's key and the alpha test, out from passed), once a program
  clears or reads a counter. A counted draw falls back to gfx3d's
  software rasterizer, so programs that never read the counters keep the
  GPU. LFB writes through the pixel pipeline on that path still count
  nothing.
- fbiTrianglesOut (Voodoo2 on, 0x25c) counts the triangles walked, by
  either triangle command or the setup unit's for a triangle it does not
  cull, in 24 bits; nopCMD bit 1 clears it (Voodoo2 spec 5.21, 5.34).
  The register read nothing and bit 1 did nothing. No Glide 2 reads it
  (grTriStats keeps its own counts); found going through the register
  list.
- status bits 11:10 name the buffer the monitor shows (SST-1 spec 5.1),
  the one the display starts at. They read 0. Glide's init
  (sst1InitClearSwapPending) reads them to leave buffer 0 shown.
- Each render thread counts into its own set of counters, and a read
  sums the sets. The threads shared one set, unlocked, and lost up to
  two fifths of the counts drawing at once. nopCMD clears them once the
  triangles before it are drawn; it cleared them while the render
  threads still drew. gfx3d counts nothing yet.
- Status busy bits. They stay set while a render thread has a triangle
  queued, not only while it draws: a woken thread marks itself busy only
  once it runs. Glide polls them before reading the frame buffer, which
  Banshee and Voodoo3 read straight from memory, so a read could miss
  one thread's rows. Banshee's status also left out commands from the
  second CMDFIFO. Found by the tdglide guest program on a Voodoo3.
  They also stay set while the PCI FIFO holds writes the FIFO thread has
  not run (SST-1 spec 5.1, Banshee spec 4.1: any FIFO not empty): a 2D
  command read idle before it drew, and a frame buffer read after it
  missed its first pixels. Found by tdreg's 2d suite.
- CMDFIFO packet 5 byte disables. Bits 29:26 of the header disable
  bytes of the first data word and bits 25:22 bytes of the last
  (Voodoo2 spec 11.3.8, Voodoo3 spec 12.1.8); the 3D LFB takes a 16-bit
  half when both its bytes are on. Both command FIFOs wrote whole words.
  Voodoo3's Glide 2 sends a narrow 8-bit mip level's last bytes so, and
  the whole word overwrote the level beside it. Found by tdglide's
  texmem suite on a Voodoo3.
- CMDFIFO packet 5 base address. The chip takes the 32-bit word the
  address lies in (the Voodoo3 spec, 12.1.8, has it aligned; MAME's
  packet_type_5 drops the low two bits). Both command FIFOs wrote from
  the byte address, across two words. Voodoo3's Glide 2 sends such
  bases (below). Found by tdglide's texmem suite on a Voodoo3.
- Narrow texture downloads. A download word to a level under four
  texels wide (8-bit) or two (16-bit) writes only its row's texels; the
  upper ones are inhibited (SST-1 and Voodoo2 specs, Texture Load).
  Voodoo Graphics' Glide 2 sends such a level a row a word, the texel
  zero-extended, so the whole word zeroed the next rows. Found by
  tdglide's texmem suite on a Voodoo Graphics.

## SLI

Each board of an SLI pair draws every other row of the screen, the even
ones with initEnable's master/slave bit clear, and keeps screen row y at
its row y >> 1, colour and depth. Dither and stipple read the screen's
row. On gfx3d the board's buffers say so (`log2_interleave` 1, `phase`
the board), and a fast fill fills the board's rows of the clip. The old
pipeline's fast fill steps two rows from the clip's top whatever its
parity: from an odd top the even rows' board fills a row above the clip,
from an even top to an odd bottom the odd rows' board a row below it.

gfx3d's GPU backends refuse such buffers, so an SLI pair still draws on
the old pipeline. `Voodoo.Gfx3D` holds gfx3d's SLI triangles to it, and
its fast fills to the board's rows. Linear frame buffer writes through
the pipeline dither and stipple by the board's row, y >> 1, on both.

## Linear frame buffer writes

lfbMode bit 12 swizzles the bytes of a write, then bit 11 swaps its 16-bit
halves, except in the 32-bit colour formats (SST-1 spec 5.20). A 16-bit
write is its half of the word, so a swap moves it to the other pixel. The
renderer did neither.

Around the pixel pipeline, a format's alpha goes into the alpha planes
while they are on, its depth into the aux buffer otherwise. The renderer
wrote the depth or nothing. Each pixel written into the colour buffer
counts in fbiPixelsOut, by either path, and each the chroma key drops in
fbiChromaFail (5.32 to 5.35). The renderer counted neither.

With lfbMode's pixel pipeline bit set, a pixel written goes through the
pixel pipeline as if the triangle iterators had made it (Glide 2
reference, `grLfbLock`). The colour and alpha written are the colour
path's other inputs, whatever is selected, and the iterated ones too.
Where the format has none, the colour is color1's, the alpha and depth
zaColor's (5.20). This is the renderer's model, whose colour combine
upstream verified on hardware.

- The clip rectangle applies at the position addressed. The depth is a
  triangle's: Z is the depth written, and W's fraction has it in its top
  16 bits (zaColor's depth with lfbMode bit 14), so the W buffer stores
  W's float; biased, and tested against zaColor's as fbzMode bit 20 says.
  The alpha planes take the alpha and give the blend theirs. The fog
  table is read at W's float. The renderer clipped nothing, tested and
  stored the depth as written, read the fog table at it, and kept no
  alpha.
- No alpha mask or dither subtraction applies.
- The stipple's pattern mode reads the register at the pixel's column, as
  a triangle's pixel does. The renderer read it at the write's byte
  offset in the row, twice the column.
- Fog by alpha takes the alpha written, the iterated one. The renderer
  took the alpha combine's output.
- The sum with a constant fog colour is held to 255. The renderer added
  it in the pixel's bytes, where it wrapped first.
- A write of depths alone draws color1's colour. The renderer drew an
  uninitialised colour, then black.

With gfx3d drawing, such a pixel is shaded by gfx3d's software pipeline
into video memory, once everything drawn is there. It takes 200 to 300 ns
a pixel on one x86-64 host, against the renderer's 25 to 40.

## Voodoo2 2D engine

The four commands of bltCommand draw through `gfx3d_blit`: into video
memory at once without a host GPU, else through the renderer, after what
was drawn before. The model is upstream's blitter, with no hardware trace:

- Pixels are 16 bits, in rows a stride apart from a base, both in bytes,
  or with the tiled bit in pages of 4096 bytes and rows of 64. An address
  wraps at the end of video memory.
- A screen-to-screen and a CPU-to-screen blit put a source pixel onto the
  destination's by one of bltRop's four raster operations, chosen by
  whether the source pixel lies in its chroma range and the destination's
  in its own. A screen-to-screen blit draws size + 1 pixels each way,
  each reading what those before it wrote.
- A rectangle fill draws size + 1 rows of size pixels of the foreground
  and takes no raster operation. An SGRAM fill fills size + 1 pages from
  page Y, whatever the clip rectangle.
- A CPU-to-screen blit takes 32 pixels of a bit from a word, two of 16
  bits or one of 24. A row ends with the word that passes its size, whose
  other bits are lost. A size below 0 draws nothing.
- On a board of an SLI pair a rectangle fill and a CPU-to-screen blit
  draw the board's own rows, a row apart. The clip rectangle's rows are
  the blit's.

A CPU-to-screen blit's pixels wait for their row to end, and each row is
drawn as one blit. Any register write but a data word draws those that
wait first, so nothing reads the registers or video memory ahead of them.
A row left unfinished when the FIFO runs dry waits for the next write.

`Voodoo.Gfx3D` holds the blits to these rules over random registers and
data, in memory and through each renderer. Copies and fills take gfx3d's
fast paths, a keyed blit its raster operation path. At 640 by 480 a keyed
screen-to-screen blit takes 1.1 ms against the old loops' 0.6, and a
CPU-to-screen blit of 16-bit pixels 1.1 ms against 1.5.

## Scan-out

A Voodoo 1 or 2 shows its front buffer through gfx3d's frame layer: each
row of RGB565, its channels widened by zero low bits, through the CLUT
the clutData registers make (33 entries, each 8 values from one to the
next interpolated, rounding down) as a gamma ramp. A row that runs past
the end of video memory wraps to its start; upstream read on past it. The
screen filter (the emulator's dither-undo option) keeps its maths in the
chip: it takes the row's pixels the same way but not through the CLUT,
wrapping too, and its output goes through the CLUT by gfx3d. `Voodoo.Gfx3D`
holds rows, the filter's texels and the CLUT to a model of these rules.

A Banshee's or a Voodoo 3's 16 bpp desktop, in rows or tiles, is gfx3d's
frame a row at a time: each channel widened by zero low bits and through
the desktop CLUT (entries 256 on with DESKTOP_CLUT_SEL) as a gamma ramp,
or bypassing it widened as 86Box's video_16to32. Each channel takes its
own channel of its entry; upstream took blue from the blue entry's red
byte and red from the red entry's blue byte, which only grey ramps hid. Lines
and tiles are drawn when their pages changed, as before. 8, 24 and 32 bpp
desktops stay on the SVGA core's renderers. `Voodoo.Gfx3D` holds desktop
rows of each depth to a model.

A Banshee's or a Voodoo 3's hardware cursor is gfx3d's cursor, a row at a
time: Windows mode as AND and XOR bits, X11 mode as mask and colour bits.
Its pixels go only inside the display line; upstream's X11 mode drew past
the line's ends when the cursor crossed them.

A Banshee's or a Voodoo 3's video overlay, which also shows its 3D
output, is gfx3d's overlay a row at a time: RGB565 through the overlay
CLUT as a ramp (or bypassing it), YUYV and UYVY by the blitter's BT.601,
in rows or tiles, its source row and columns stepped in 12.20, bilinear
when vidProcCfg says, keyed on the desktop pixel by pixel. Departures of
upstream's overlay, each held by a test:

- The chroma key compares red with red: upstream compared the desktop's
  blue bits with the key's red field and the other way round, at 16, 24
  and 32 bpp (the key registers hold red in bits 15:11 and 23:16, as the
  desktop does).
- The key holds pixel by pixel: at 1:1 with point sampling upstream showed
  or hid a whole line by its first pixel.
- 4:2:2 converts with the blitter's numbers in one sum, its red and blue
  coefficients where BT.601 has them; upstream exchanged them.
- Bilinear filtering takes gfx3d's weighing, 8-bit weights in two steps,
  rounded, the YUV channels before their conversion: within a step of
  upstream's single sum of 16-bit products after it.
- A HALF_MODE desktop's key reads the desktop row the line shows.

The emulator's own filter of dithered 16-bit output (the dacfilter
option, off by default) still works on the overlay's texels in the chip,
in the 4x4 and 2x2 dither modes, and its result goes through the key.

## Banshee and Voodoo3 2D engine

The model is 3dfx's Banshee specification (r1.1, 2D chapter), and
upstream's blitter where the specification says nothing. Every command
draws through `gfx3d_blit` or `gfx3d_blit_line`: into video memory at
once without a host GPU, else through the renderer, after what was drawn
before. A host GPU keeps a plain copy of a buffer it holds on the device,
as a swap by a screen-to-screen blit is.

- A surface is rows a stride of bytes apart, or tiles of 128 bytes by 32
  rows. An address wraps at the end of video memory, a source's too.
- A pixel is drawn by one of four raster operations of pattern, source
  and destination, chosen by whether the source pixel lies in the source
  key's range and the destination's in its own. The pattern is 8 by 8,
  of two colours or of the destination's pixels.
- A blit walks in the command's directions, each pixel reading what
  those before it wrote.
- A host blit's rows wait as they complete and are drawn together: when
  the blit has its rows, before a write to any register but the launch
  area, and when the FIFO has run the writes it holds, so an idle engine
  has drawn what it was sent.
- A stretch steps its source by a count along each axis: the error
  falls by the source's size a pixel and steps the source below 0. By
  the engine's own term a pixel reads the texel under its centre. It
  draws to the right, and down the screen or with DY up it.
- A line is a pixel a step along its longer extent. Its stipple picks
  the source the ROP takes, the foreground or the background (nothing
  with TRANS_MONO); P is the pattern, as a fill's. The stipple keeps
  its position from line to line, past each pixel drawn: a line's last
  pixel counts, a polyline segment's, which it does not draw, does not.
- Between 16, 24 and 32 bits a blit converts its source: fewer bits a
  channel widen by their top bits again, more are cut, and a pixel made
  32 bits has a top byte of 0. A 4:2:2 pixel takes the chroma of its
  pair. Indices of 8 bits convert neither way.

`Voodoo.Gfx3D` pins the engine by vectors: digests of video memory over
2048 random commands, taken again when a change means to draw otherwise,
and holds every page a command changes to be marked for the display.
Each move onto gfx3d was held, a case at a time, to the blitter before
it. Departures of upstream's blitter from the specification, each fixed
with a test:

- The source key has no say in a rectangle fill, a line, a polygon or a
  blit of a 1 bpp source ("Enabling source colorkeying with monochrome
  source, or in line, polyline, polygon, or rectangle modes has no
  effect"). The blitter compared the foreground and background colours
  with it as 24-bit pixels.
- The source key compares a source pixel as its own format holds it. In
  a blit that converts, the blitter compared the converted pixel by the
  source format's channels.
- A pixel converted to 32 bits has a top byte of 0 ("the 8msbs of each
  pixel ... are filled with zeros"). From 24 bits the blitter took the
  next pixel's first byte.
- Indices of 8 bits and colours do not convert into each other (the
  conversion table has both "not supported"): such a blit draws
  nothing. The blitter drew an index as blue, and a colour's low byte as
  an index.
- A 4:2:2 source is 16 bits a pixel, and a blit draws as many pixels as
  its width. The blitter read 32 bits a pixel and drew two for each,
  twice the width, with the red and the blue coefficients exchanged.
- A stretch starts each blit from its own error terms: the engine's
  own along an axis, or the term of bresError0 (down) and bresError1
  (across) where the register's bit 31 says to use it ("If this bit is
  0, the line and stretch blt engines will generate the initial error
  term automatically"). The blitter started down the screen from the
  low 16 bits of bresError0, whatever bit 31, less what the stretch
  before had left, and across from half the size alone.
- A line's stipple picks its source, not its pattern ("colorFore will
  be used in the ROP in place of source data"): 3dfx's 9x driver draws
  styled pens by ROPs of S. The blitter took the stipple's colours as P
  and the foreground as S, so dashed pens drew solid and a line ignored
  its pattern. Found by tdreg's 2d-line-styled and 2d-line-strip.
- By its own term a stretch reads the texel under each pixel's centre,
  never outside its source: 3dfx's NT 4.0 driver repeats a row it has
  stretched on the CPU, itself sampling centres, by a stretch of that
  one row (srcSize w by 1). From half the destination's size a stretch
  of one row onto 20 read the row below from the eleventh row on.
  Found by tdreg's 2d-stretch-row.
- A write to the launch area starts a screen-to-screen stretch from the
  source corner it holds, as it starts a blit. The blitter started one
  only from the command's initiate bit.
- A stretch reads a colour pattern as the destination's pixels, and a
  tiled source by its tiles, as a blit does. The blitter read a whole
  pattern register a pixel, and along a tile's first row past its last
  column.
- A host stretch of a 1 bpp source waits for all of a row's bits, from
  the bit srcXY names in the row's first word. The blitter drew a row
  that ended in a later word before the word had come.
- Every register the map gives R/W reads back what was written, but for
  what the engine moves: srcXY, dstXY and lineStyle's stipple position.
  The pattern aliases read colorPattern 0 and 1. The blitter read ten
  registers as all ones and dropped the tiled bit of both base addresses.
- Command bits 11:10 move dstXY on by dstSize after a blt or a fill
  ("dst_x gets dst_x + dst_width"). The blitter left a fill's where it
  was and set a blt's x back to its start.
- A line's stipple position moves past its last pixel too, which line
  mode draws (lineStyle's pseudo-code steps a pixel generated). The
  blitter counted a line as a polyline segment.
- A packed host blit starts at the bit or byte of the first word that
  srcXY names, as one by the stride does, and its rows follow on from
  there ("the srcXY register must be set in order to specify the initial
  alignment of the bitmask"). The blitter started it at the first byte.
  3dfx's Windows 9x driver writes srcXY with the byte-packed srcFormat of
  its glyphs.
- Format code 2 is 15 bpp, ARRR_RRGG_GGGB_BBBB, in srcFormat and
  dstFormat: the code table leaves it out, but the text ("8, 15, 16, 24,
  or 32") and the conversion table have it. No key compares its top bit,
  and a pixel converted to it has a top bit of 0. The blitter had no
  code 2 and drew nothing at 15 bpp.
- A packed host blit's last row is drawn once its pixels have come: its
  padding to the packing is never sent. The blitter counted a row padded
  to words or double words as all its bytes, and waited for that padding.

Upstream's blitter also wrote past the 16384 bytes it holds of a host
blit's row, and never returned from a row packed to no bytes: the words
of such rows are dropped.

In memory at 16 bpp against upstream's loops: a fill, a scroll and a copy
take a hundredth to a twentieth of the time, text of 96 by 16 from the
host 2.6 us against 11.4, a glyph of 8 by 16 0.86 us against 1.14, a
stretch of 160 by 120 onto 320 by 240 0.06 ms against 0.94 on gfx3d's
path for steps that are not 16.16, and a line of 100 pixels the same. An
inversion of 2 by 16 takes twice as long, and a stretch from 4:2:2,
which converts a pixel at a time, twice.

A driver decides against the specification where they differ. The
specification has the direction bits not apply to a stretch, and 3dfx's
Voodoo3 driver for Windows 9x (4.12.01.1213) draws a taskbar icon by a
screen-to-screen stretch of 32 by 32 pixels onto 16 by 16 with DY set,
from the bottom row up: drawn down the screen the icon is lost. In a
session of that desktop the driver sent 12 247 transparent 1 bpp host
blits packed to bytes, 591 screen-to-screen blits of 16-bit pixels by
SRCCOPY and SRCINVERT in every direction, host blits of 16 and 32 bits
onto 16, raster operations with the pattern's row 0, that one stretch,
and neither key.

3dfx's Banshee drivers (Windows 9x kit 1.04.00, Windows NT 4.0 1.04.00,
Windows 2000 1.02.02b), read from their code:

- Every 2D command goes through the CMDFIFO: packet 2 for registers,
  packet 1 into the launch area for host data and into colorPattern,
  packet 4 for dstSize with a launch, and packet 5 to upload glyphs.
  Registers are written directly only at a mode set.
- At 15 bpp the NT 4.0 and 2000 drivers write format code 2, which the
  specification's code table lacks (see the fixes above).
- Lines: the 9x driver draws two points as an initiated polyline from
  srcXY to dstXY, and more points through the launch area. Styled pens
  set lineStipple and lineStyle with command bits 12 and 9. NT and 2000
  break styles up in software and draw each strip as a polyline with a
  pattern of all ones. No driver uses command 6 or bresError.
- A polygon is command 8 without initiate: srcXY and dstXY first, then
  the vertices of the left and right edges through the launch area.
- Glyphs are 1 bpp, byte-packed: host blits, and on NT and 2000 cached
  glyphs as screen-to-screen blits from video memory.
- Host rows: NT and 2000 pad them to double words with srcXY 0, and
  start a 1 bpp blit on a byte boundary with clip0Min hiding the extra
  pixels. The 9x driver sends rows by the stride, srcXY naming the bit,
  and converts 32 bpp to 16 in a host blit.
- NT 4.0's StretchBlt stretches a row on the CPU, then repeats it by a
  stretch of one source row. The 2000 driver stretches video memory
  sources on the chip, with bit 9 when shrinking.
- The 2000 driver's GradientFill sends four dithered rows by host blits
  with INC_Y, then repeats them by copies down: up to 192 pixels wide
  by copies that double the rows and do not overlap, wider by one copy
  onto itself (source y, destination y + 4), each row reading rows the
  copy has just written.
- DirectDraw always clips by clip1. A destination key uses ROP0 AAh and
  the rop register AAAA00h plus the ROP. 4:2:2 sources are YUYV and
  UYVY. A stretch within one surface whose rectangles overlap goes up
  the screen: DY, srcXY and dstXY naming the bottom rows.
- Waits: status bits 11:9 on NT and 2000; on 9x bit 5, then
  cmdFifoDepth, then bit 9.
- Unused: command 6, NOP, bresError, commandExtra bit 2 and byte swizzle.
  Only the 9x driver uses word swizzle.

Where the specification is silent the choice is the model's:

- 4:2:2 becomes red, green and blue by ITU-R BT.601 over the whole of 0
  to 255, with the blitter's numbers (359, 88, 183 and 453 of 256). No
  key compares a 4:2:2 pixel.
- How a term set by bresError counts is the blitter's, held below the
  destination's size. The engine's own term samples pixel centres, as
  3dfx's drivers do on the CPU.
- A stipple position past its mask or its repeat count is undefined in
  the specification; gfx3d's line pattern wraps it.

## Video in

The Voodoo3 3500 TV's capture stores each row of a field into its video-in
buffer, in rows or in 128-byte tile rows. Its stores go in as the CPU's
writes do on gfx3d: what is drawn under them lands first, and the renderer
is told of them, so a host GPU's later draws and copies of the buffer read
the captured pixels. Upstream's capture did neither. `Voodoo.Gfx3D` holds
the layout and both orders.

## PCI configuration

`vid_voodoo_cfg.c` holds each chip's configuration space as a table of
registers from its specification. 3dfx's INF files give the device IDs
where a specification copies another chip's: Voodoo2 2, Voodoo3 5.

- cfgStatus (4Ch) reads the memory-mapped status register. A dword
  read takes it once, at its first byte.
- Voodoo Graphics and Voodoo2 raise INTA# and keep the interrupt line.
  Voodoo2 keeps cfgScratch (50h) and initEnable's 31:20; its 15:12 read
  the second revision (5), its 19:16 the fab.
- Banshee's and Voodoo3's status is read-only. The LFB BAR is
  prefetchable, fabID keeps 31:4 and cfgScratch all 32 bits. The ACPI
  power state takes D0 and D3 only: the capability offers neither D1
  nor D2.
- Where a specification and boards differ and no source decides, the
  model keeps the old values: bus mastering, a latency timer, min_gnt 4
  and max_lat FFh on Banshee and Voodoo3, class 040000h on Voodoo
  Graphics.

Upstream had none of the above. The tdreg guest found each gap and
`Voodoo.Cfg` holds them.

## External DAC

Voodoo Graphics and Voodoo2 reach their RAMDAC through dacData
(`vid_voodoo_dac.c`, SST-1 5.48). A read latches the register it names
into what fbiInit2 returns under initEnable's remap. RS 4, 5 and 7 are
the ICS5342's PLL parameters, which Glide's DAC detection reads first.
Upstream latched register 7 whichever was read; tdreg's init suite
found it and `Voodoo.Dac` holds it.

## Chip time

What the guest reads of the chip's progress follows the chip's clock,
not the host's threads (`vid_voodoo_timing.c`): the status register's
FIFO, busy and swap fields, cmdFifoRdPtr and cmdFifoDepth, and on
Banshee and Voodoo3 the command FIFOs' busy bits. The thread that runs
the FIFO tells the model what it decodes; the CPU thread brings the
model to the guest's time stamp counter before it answers.

The model is the board's "Accurate chip timing" option, off by
default. Off, the answers follow the host's threads: the FIFO entries
they have not run, busy while any of them has work, and a swap due
once more retraces than its interval have passed since the last one
shown. The host then spends what it did without the model, but a
game's speed depends on the host again.

An idle FIFO thread waits 100 us before it runs new writes, to batch
the ones that follow. A guest that reads again without writing in
between is waiting on the chip, which would have run them by then, so
the read has the thread run them first. It does not wait while the
thread waits on a swap's retrace or on the rest of a packet. Glide's
`sst1InitResetTmus` needs this: it polls status 100 times after its
last writes and fails Voodoo Graphics' init if the chip is still
busy. Before this, whether it passed depended on the host.

- A word arrives when the guest wrote it; writes within 1 us of a
  burst's first share its time. The FIFO hands a word over a clock.
- A command runs on the engine after the ones before it: a triangle a
  pixel a clock or its setup, 7 clocks or 16 with subpixel correction
  (SST-1 r1.61 5.18), an SLI board half its lines; a FASTFILL two
  pixels a clock; a linear frame buffer write a pixel a clock.
- Voodoo2's blits run at its performance table's rates: a pixel a
  clock filled or from the CPU, one every 2 clocks screen to screen,
  16 a clock by SGRAM fill. The Banshee's 2D engine moves 16 bytes a
  clock over its 128-bit datapath (8 16-bit pixels filled, Banshee
  r1.1 Memory Architecture), reading a source in video memory through
  it too; a line takes a pixel a clock.
- A swap waits for the retrace past its interval. Double buffered, the
  FIFO waits with it; triple buffered, only a second swap does. The
  display swaps once the model has made the swap.
- The clock is the one the board's PLL makes: Voodoo Graphics' and
  Voodoo2's DAC CLK1 (ICS5342 fA), which Glide's sst1InitSetGrxClk
  programs, and the Banshee's and Voodoo3's pllCtrl1. Until software
  programs it, 50, 90, 100 and 143 MHz.
- The CPU thread waits for the FIFO thread only while words it has not
  decoded could change the answer, so the answers are the same on any
  host. An idle answer waits for the render threads too, so the guest
  then reads what it drew.
- The FIFO thread tells the model a packet's words at once, and most
  triangles' areas come straight from their vertices. In a 3DMark2000
  run on a Voodoo3 the model costs the FIFO thread about 10 s of host
  CPU, and the CPU thread about 50 cycles a status read.

The busy bits used to clear once the host's threads had drawn, and the
swap count followed the host's display thread. Quake III on a Voodoo3
ran faster on a slower host core. `Voodoo.Timing` holds the model,
`Voodoo.Reg` each command's and blit's clocks, `Voodoo.Gfx3D` the
Banshee 2D engine's, and `Voodoo.Dac` the clock's PLL.
tdreg's `timing` suite, with the option on, times a 640x480 FASTFILL
by the guest's clock: busy for the fill's chip time to the
microsecond on all four chips, where it was 27 to 220 % of it before.

Voodoo2's Glide takes the clock from fbiInit7's strap bits 7:2 plus
50 MHz. The emulated Voodoo2 straps 0, so under Glide it runs at
50 MHz, where retail boards ran 90.

## Model choices

- A W whose fraction has none of its top 16 bits set is the depth
  float F001h: exponent Fh and mantissa 1, as the SST-1 and Voodoo2
  depth pipeline diagrams have it. MAME takes it as FFFFh, the
  farthest.

- The detail factor saturates at max. MAME keeps the shifted factor in
  8 bits before comparing it with max, so it wraps past 255.
- The detail factor counts from the calculated LOD, before the LOD bias
  and clamp, as Glide defines it. MAME counts from the clamped LOD.
- On gfx3d a TMU's levels start at whole map lod_min, and tLOD's lod_min
  and lod_max are kept to whole maps. Glide never sets fractional ones.
- The GPU leaves a depth test on zaColor with the depth write on to
  software. Fixed-function depth tests and writes the same value.
- On a host GPU a blend that only truncates is the device's own blending,
  which rounds: within one 565 step of the renderer for a layer. Layers
  add up. Blending it in the shader, as it did, is exact but takes a
  copy of the target for every batch, and Quake III's demo four on a
  Voodoo3 then took 1.5 times as long.
- With gfx3d drawing, a swap starts the read-back of the buffer it shows
  and the next retrace finishes it, waiting for the host GPU. The wait
  is needed: the guest takes its swap as done at that retrace and clears
  the other buffer for its next frame, and that clear goes to video
  memory, so scan-out must have left that buffer by then. Showing a
  buffer only once its frame had arrived, without waiting, left Need for
  Speed III under Windows 98 with frames of the clear alone. An immediate
  swap (swapbufferCMD bit 0 clear) shows the buffer from that retrace,
  where the board shows it at once, so such swaps do not tear. The FIFO
  thread does not wait.
- A Banshee or Voodoo3 scans out its desktop, from vidDesktopStartAddr,
  and its overlay's buffer while the overlay is on. With gfx3d drawing,
  a swap names the overlay's buffer, or none while the overlay is off:
  the buffer Mesa swaps then is the one it is drawing, and reading it
  back at every retrace took 7 to 9 % of real time. What is drawn or
  copied into the desktop has no swap to name it, so each retrace asks
  for what video memory lacks of the desktop's visible bytes, without
  waiting. It does not ask behind an overlay that covers the display:
  3dfx's Windows driver draws into the desktop's memory there, as one of
  the two buffers its overlay shows in turn.
- With gfx3d drawing on a host GPU, a Banshee's or Voodoo3's
  screen-to-screen blit that only copies 16-bit pixels (SRCCOPY, left to
  right and top to bottom, no key, no transparent pattern) from a buffer
  whose drawing the host holds is copied on the host, and waits for
  nothing. A retrace brings the copied pixels to video memory once the
  host has them. Every other blit waits for video memory first, as
  before.
- A Banshee's and a Voodoo3's command FIFO lies in video memory, and
  the guest writes its words through the linear frame buffer, about a
  million a second in Quake III. With gfx3d drawing, an access to a
  command FIFO that is on does not reach the renderer: the words are no
  pixels, and each took the renderer's lock and made it compare its
  copies with video memory again.
- A blend that reads the destination under dither subtraction stays on
  the GPU. The shader blends it against a copy of the target, as
  software blends it, because fixed-function blending reads the
  destination as it is stored.
- The GPU draws the alpha planes only when nothing reads the
  destination alpha and no depth test reads the aux words, writing the
  alpha as the depth. Other alpha-plane draws go to software.
- Banshee's TMU splits mip maps (lod_tsplit) as Voodoo3's does. The
  Banshee spec documents the bit as Voodoo2's spec does, and the one
  Glide of both chips sets it and lays the map out alike, with no
  check of the chip. The Voodoo3 spec (3.5, additions to Avenger from
  Banshee) says tsplit was added back, which would leave Banshee
  without it; no trace settles it.

## Recompilers

- The interpreter put the whole configuration word in blue, where the
  recompilers spread it over the channels. It now does as they do.
- arm64 took no factor for the reserved texture combine selects 6 and 7.
  It now takes 0, as the interpreter and x86-64 do.
- arm64 combined TMU1's alpha from the alpha lane of TMU1's colour
  combine, or from a stale register, and held a negative alpha to 255.
  It now takes the texel's alpha and holds the result to 0-255.
- arm64 inverted TMU0's colour before the clamp, so a combine past
  0-255 came out at the wrong end. It now inverts after, as the spec
  and x86-64 do.
- Both recompilers counted only the pixels in. They now count the
  pixels written and the chroma key's, depth test's and alpha test's
  drops, as the interpreter does.
- Neither recompiler dithers the LOD. A triangle whose sampled TMU has
  textureMode bit 4 is drawn by the interpreter.
- The recompilers combine TMU0 in full only when both TMUs sample,
  TMU1 there only where it subtracts its texel and never inverted, and
  otherwise keep the texel. The interpreter draws a triangle whose
  sampled TMU's combine is none of those.

## Verification

- `Voodoo.Codegen` compares the interpreter with the host's recompiler.
  On x86-64 hosts the arm64 recompiler runs under qemu-aarch64 with a
  cross-built test.
- `Voodoo.Gfx3D.<backend>` compares the renderer with gfx3d on software,
  Vulkan and OpenGL: triangles, and pixels written through the pixel
  pipeline over random register states, byte for byte.
- `Voodoo.Reg` holds register writes to the specifications: the pixel
  counters' clear, a fast fill's count and values, and each command's
  clocks.
- `Voodoo.Timing` holds the chip time model: arrivals, the engine,
  swaps at retraces, and the same answers however late the FIFO thread
  publishes.
- `Voodoo.Gfx3D` also holds linear frame buffer writes to the
  specification on both paths: the swaps, the alpha planes, the clip,
  the depth, table fog and the counters.
- `tests/video/guest/3dfx/tdglide` draws Glide 2 cases on a DOS guest
  through 3dfx's own Glide libraries for Voodoo Graphics, Voodoo2 and
  Voodoo3, and holds the buffers and pixel counters read back to a CPU
  model of the specifications.
- `Voodoo.Cfg` holds each chip's PCI configuration space to its
  specification, `Voodoo.Dac` the external DAC's registers.
- `tests/video/guest/3dfx/tdreg` drives each chip's registers and
  commands directly on a DOS guest, with no driver, and holds them to
  the specifications. Its `pci` suite covers configuration space.

## Driver behaviour

- Mesa's tdfx DRI driver (Debian 6) on a Voodoo3 shows a frame by
  copying. It writes swapbufferCMD with leftOverlayBuf naming the buffer
  it drew, the overlay being off, and then launches a 2D
  screen-to-screen SRCCOPY blit from that buffer, which is tiled, into
  the desktop, which is not. Full screen the blit covers the screen; in
  a window it covers the window, under the window's clip. Found by
  logging the swap command and every 2D launch during Quake III and
  glxgears.
- Every Glide 2 and 3, SST-1 to Voodoo3, sends an alpha factor of the
  alpha channel other than zero or one as one (source) or zero
  (destination); the SST-1 spec lists the full table for it. Found in
  grAlphaBlendFunction of each Glide's decompile.
- grBufferClear differs per Glide 2. Voodoo Graphics' (2.48) fastfills
  the clip whatever it clears. Voodoo2's (2.56), with a clip of the
  screen's width, fills the 32-row tiles it covers (64 under SLI) with
  the 2D blitter, colour cut to 565 and the alpha in both bytes of the
  aux, and fastfills the rows above and below; fbiPixelsOut counts no
  blit. Banshee and Voodoo3's (2.61) fastfills the colour, then points
  colBufferAddr at the aux buffer and fastfills the depth there as a
  colour, also under the alpha planes. Both later ones skip a clear
  with the colour mask off that loads neither depth nor alpha. Found in
  each grBufferClear decompile; the tdglide guest's counters agree.
- Voodoo2's Glide 2 (2.56) clears lfbMode's lane order (bits 10:9) in
  grLfbLock, so its LFB writes take ARGB whatever
  grLfbWriteColorFormat set; Voodoo Graphics' and Voodoo3's keep it.
- grFogTable writes each entry's step as four times its difference to
  the next. Voodoo Graphics' and Voodoo3's Glide keep the low byte;
  Voodoo2's shifts the whole difference in, so a step outside 0 to 63,
  which the Glide reference rules out, carries into the next factor.
- Voodoo Graphics' and Voodoo2's Glide 2 skip grTexDownloadTable for an
  NCC table at the address they last loaded into that table, so a
  program that refills one buffer keeps the old table; Voodoo3's
  always loads it.
- Every Glide 2 downloads a level through texBaseAddr, with a tLOD
  without the multibase bit, from the start address it is given; with
  grTexMultibase, a range's levels go from its own address placed by its
  largest level. The bases grTexMultibaseAddress writes only take part
  in drawing. Found in each grTexDownloadMipMapLevelPartial and
  grTexMultibaseAddress decompile; the tdglide texmem suite agrees.
- Voodoo3's Glide 2 sends a level's rows as packet 5 words by a writer
  for its width (_grTexDownload_Default_8_1 to _16_WIDES). The writers
  for rows of one or two bytes start a band at its first row's byte
  address, off a word for a row t not on one, and read whole words past
  its last row; _16_2 starts at 2t bytes, though a row takes 4. A
  grTexDownloadMipMapLevelPartial from such a row writes its rows a word
  early. Found in the decompile; tdglide models the memory they leave.
- grTexCombine and grTexMipMapMode of every Glide 2 add tLOD's lod_odd
  to what grTexSource's evenOdd set when the unit is trilinear
  (lodBlend) and its colour combine zeroes the other input with a
  1 - factor, the second pass of trilinear on one unit; grTexSource sets
  lod_odd from evenOdd again.
- grLfbLock(READ_ONLY) of Voodoo Graphics' and Voodoo2's Glide reads
  through the LFB, so the lower left origin (lfbMode bit 13) flips the
  rows; Voodoo Banshee's and Voodoo3's hands out the buffer's memory,
  top down whatever the origin. Found in each grLfbLock decompile;
  tdglide's lfbread suite agrees.
- Each Glide 2 sends a GrVertex's W, S and T as its parameter list says:
  the vertex's W to every unit, TMU0's own W to the texture units with
  GR_STWHINT_W_DIFF_TMU0, the first active unit's S and T to it and
  every unit after, TMU1's own W or S and T with its hint; a unit is
  active when grTexCombine takes its texel. Found in each parameter list
  decompile; tdglide's stw suite agrees.
- grTexMipMapMode of every Glide 2 sets textureMode bit 4, the LOD
  dither, only for GR_MIPMAP_NEAREST_DITHER while grHints allows it
  (GR_HINT_ALLOW_MIPMAP_DITHER), with no bias to make up its 3/8.
  Voodoo2's and Voodoo3's Glide clear it again for trilinear
  (lodBlend); Voodoo Graphics' keeps it. Found in each decompile.
- grTexLodBiasValue of every Glide 2 writes tLOD's bias as
  `(bias + 1/8) * 4` truncated toward zero, to 6 bits. A negative bias
  lands a quarter nearer zero: -1.0 is written as -0.75. Found in each
  decompile; tdglide's mip suite shows it under the LOD dither.
- The palette downloads of Voodoo2's and Voodoo3's Glide 2
  (grTexDownloadTable, grTexDownloadTablePartial) ignore the TMU named
  and write every TMU (chip field 0xe and 0x6); Voodoo Graphics' write
  the TMU named. A palette for TMU0 after TMU1's overwrites it. Found in
  each decompile; tdglide's texpal suite shows it.
- Voodoo Graphics' grDrawPlanarPolygonVertexList sends the fan through
  grDrawTriangle up to the first triangle drawn: it skips a degenerate
  one and stops at a culled one. The triangles after the first drawn
  keep its gradients and are not culled. Voodoo2's and Voodoo3's call
  grDrawPolygonVertexList, so each triangle is culled. Found in each
  decompile; tdglide's prim suite agrees.
- 3dfx's Windows 9x driver from the Voodoo3 3000 install CD
  (3dfx32v3.dll 4.12.01.1213, OpenGL ICD 1.0.0.0507) shows a frame
  through the overlay, for Direct3D and OpenGL alike. Under Need for
  Speed III's Direct3D 5 renderer the overlay covers the display, each
  frame ends in swapbufferCMD with bit 0 set (at the retrace), and
  leftOverlayBuf alternates between two buffers, one of them at
  vidDesktopStartAddr. A frame starts with two fastfills, the aux buffer
  and then the colour buffer. Found by logging the swap command, the
  desktop's address, the overlay bit, fastfills, 2D launches and each
  retrace.
