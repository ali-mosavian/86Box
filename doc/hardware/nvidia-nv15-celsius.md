# NV15 Celsius 3D and hardware transform and lighting

[Board and MMIO map](nvidia-nv15.md) · [PFIFO setup](nvidia-nv15-pfifo.md) · [2D and texture uploads](nvidia-nv15-2d.md)

Celsius is NV15's fixed-function 3D engine. Bind class `96h` for the
native interface. NV15 also accepts class `56h` for compatible commands.
In an API driver, selecting hardware T&L means submitting object-space
positions and normals while programming transform and light state.
Selecting software vertex processing means calculating screen-space
vertices on the CPU and submitting X, Y, normalized Z and reciprocal W
to the bypass path. In either case Celsius can assemble, rasterize,
texture and blend the primitive.

```text
 immediate registers      inline packed vertices      indexed / linear DMA
         |                         |                           |
         '------------------> vertex attributes <-------------'
                                      |
                    +-----------------+------------------+
                    |                                    |
               full XF / LT                         bypass XF / LT
          position, normal, eye, light            X/Y/Z/RHW and color
          fog, texgen, texture matrices                     |
                    |                                    |
                    '------------> primitive <-----------'
                                      |
                    clipping / viewport / interpolation
                                      |
                      texture 0 + texture 1 sampling
                                      |
                      general stages -> final combiner
                                      |
                        alpha / stencil / depth tests
                                      |
                        blend / dither / channel masks
                                      |
                           VRAM color and Z surfaces
```

The programming examples below use the tested model. The separate
hardware notes describe behavior established by measurements and identify
where the model diverges. Methods are byte offsets within a Celsius
object. MMIO offsets are relative to BAR0.

## Create a context and bind storage

Allocate a PFIFO channel and a graphics instance with class `96h`,
then bind its handle by method `0000h`. Allocate independent ranges for
color, zeta (depth/stencil), textures, vertices, and the notifier.
Initialize both texture enables and raster state before the first draw.
A fullscreen driver also sets the display mode and allocates scanout
buffers through the [display and flip sequence](nvidia-nv15.md#programming-sequences).

| Method | Payload and expected state |
| --- | --- |
| `0180h` | Handle of writable notifier DMA. |
| `0184h/0188h` | Texture DMA A/B handles. Texture unit selection and DMA selection are independent. |
| `018Ch/0190h` | Vertex read DMA and state DMA handles. Resolved instances read back as low/high halfwords in `400F4Ch`. Use a null object where a binding is unnecessary and accepts it. |
| `0194h/0198h` | Local color and zeta DMA handles. Their base and limit feed PGRAPH surface slots 2 and 3. |
| `0200h/0204h` | Horizontal/vertical clip. Each word packs signed origin low, unsigned extent high. |
| `0208h` | Render target format. Low nibble selects color layout, bits 15:8 surface type (1 linear, 2 swizzled). Width/height exponents occupy 23:16 and 31:24 for the modeled swizzle setter. `00000103h` selects linear RGB565 and reads as color code 5 at `400724h[11:8]`. `00000104h` selects the modeled 32-bit target with color code 7. |
| `020Ch` | Color pitch low, zeta pitch high. Both 64-byte aligned. Read back at `400678h/40067Ch`. |
| `0210h/0214h` | Color/zeta offsets relative to the bound DMA base, both 64-byte aligned. Read back at `400648h/40064Ch`. |

A linear depth-disabled test can keep its zeta storage separate and untouched.
In the modeled depth path, RGB565 uses Z16 and the 32-bit target uses Z24S8.
For Z24S8 depth is the high 24 bits and stencil is the low byte. The emulator
derives depth precision from the active target after both method programming
and direct MMIO restore. Treat PGRAPH tiling, PFB/BAR1 tiling and texture
Morton layout as separate address transformations.

### Class `93h` render surfaces

Bind a class `93h` object to program shared PGRAPH color and zeta
state through the native surface interface. Class `53h` is the
earlier interface.

| Method | Payload and expected state |
| --- | --- |
| `0180h` | Notifier DMA handle. |
| `0184h/0188h` | Color/zeta DMA handles with 64-byte aligned bases. Read the bases at `400660h/400664h` and limits at `40068Ch/400690h`. |
| `0300h` | Color format and linear/swizzled mode. For example, `08090103h` selects RGB565, linear mode and swizzle exponents 9 and 8. The format code is visible in `400724h[11:8]` and the exponents in `40069Ch`. |
| `0304h` | Clip width low, height high. The minimum becomes zero and the maxima appear at `400544h/400548h`. |
| `0308h` | Color pitch low, zeta pitch high. Both pitches must be nonzero and 64-byte aligned. |
| `030Ch/0310h` | Color/zeta offsets, 64-byte aligned. |

With the modeled default clip path, `02F8h/02FCh` trap in order for
driver-assisted clipping. Direct pitch restores through
`400670h–400680h` keep bits 15:4 on NV10/NV15. The class's
64-byte alignment rule applies to method submissions.
[Envytools surface method measurements](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc) · [Envytools pitch-register masks](https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h)

## Feed vertices and choose topology

The vertex state holds eight logical attributes. Set only the attributes the
draw uses. A missing array attribute inherits the corresponding current
value. Initialize inherited values explicitly when changing vertex formats.

| Attribute | Array number | Immediate methods |
| --- | ---: | --- |
| Position | 0 | `0C00h/0C04h/0C08h` write X/Y/Z and submit W=1 on the third word. `0C18h–0C24h` write XYZW and submit on W. |
| Primary color | 1 | Packed ARGB at `0C6Ch`. |
| Secondary color | 2 | Packed color at `0C8Ch`. |
| Texture 0/1 | 3/4 | ST at `0C90h/0C94h` and `0CB8h/0CBCh`. STRQ at `0CA0h–0CACh` and `0CC8h–0CD4h`. |
| Normal | 5 | XYZ at `0C30h–0C38h`. |
| Weight / fog | 6/7 | Weight at `0CE4h`, fog at `0CE0h`. |

Array offset/format are at `0D00h + 8*a` and `0D04h + 8*a` for
attribute `a`. The format's low three bits select component type,
bits 6:4 give component count (0 disables), and bits 15:10 encode
DWORD-aligned byte stride. In the model, fetching an attribute at
index `i` reads `offset + i*stride` through the vertex DMA object.
A paged nonlocal object requires per-page translations for attributes
that cross a boundary. Its vertex offsets already include the initial
page adjustment. Do not add it twice.

```text
 format = byte_stride << 8 | count << 4 | type
 types accepted in model
   0   packed color with red/blue swapped by decoder
   1   signed normalized 16-bit components
   2   IEEE 32-bit float components
   4   packed ARGB color

 example, 16-byte XYZ + ARGB
   0D00h = base + 0       0D04h = 00001032h
   0D08h = base + 12      0D0Ch = 00001044h
   0D14h .. 0D3Ch format words = 0 for unused attributes
```

Packed types 0 and 4 are modeled on primary and secondary color only.
For a first indexed triangle, send `0DFCh=5`, `0E00h=00010000h`
(indices 0 and 1, low half first), `1100h=2`, then `0DFCh=0`.
For a contiguous array, use `13FCh=5`, `1400h=02000000h` (first
0 and count minus one = 2) and END through `13FCh=0`. The raw packed
inline path uses `17FCh` BEGIN/END and data through `1800h`. The
enabled attributes serialize in descending number, fog through
position. Packed colors take one DWORD, normalized shorts take
two components per DWORD, floats take one DWORD per component.

| BEGIN value | Assembly |
| --- | --- |
| 0 | END. Flush the closing edge of a line loop. Discard incomplete primitives. |
| 1, 2 | Points, independent line pairs |
| 3, 4 | Line loop, line strip. Retain the last vertex and, for a loop, the initial vertex. |
| 5, 6, 7 | Triangle list, strip, fan. Alternate strip winding and keep the initial vertex for the fan. |
| 8, 9, 10 | Quad list, quad strip, polygon. The model splits quads into two triangles and emits a fan for a polygon. |

### Worked projected triangle

This is the RGB565 core of the `--nv15-celsius-class` probe. It
assumes the [PIO setup](nvidia-nv15-pfifo.md#pio) and reset graphics state.
Use a class `96h` graphics handle and a local `03Dh` DMA handle with
descriptor flags `0000303Dh`, limit `00003FFFh` and PTE
`00002003h`, mapping VRAM from `2000h`. Initialize the target
to a sentinel such as `5555h`. The probe uses the same descriptor
for its test bindings, with depth disabled for this draw.

| Step | Writes |
| --- | --- |
| Bind target | Bind class through method 0. Bind the DMA handle at `0180h`, `0184h`, `0188h`, `018Ch`, `0190h`, `0194h` and `0198h` as in the probe. |
| Set surfaces and clip | `0208h=00000103h`, `020Ch=00800040h`, `0210h=100h`, `0214h=200h`, `0200h=0204h=00080000h`. Color starts at VRAM `2100h`, with 64-byte pitch and an 8×8 clip. |
| Set transform | `03E8h=0`. Set `0500h/0514h` to `40000000h` (2.0), `0528h/053Ch` to `3F800000h` (1.0), other projection words zero. Set `06E8h/06ECh=C4FFC000h` (-2046.0), Z translation zero. |
| Set color and draw | `0358h=00010101h`, `0C6Ch=FF00FF00h`. Set `0DFCh=5` and send XYZ triples (0,0,0), (2,0,0), (0,2,0) as float words through `0C00h/0C04h/0C08h`. Set `0DFCh=0`. |
| Verify | Screen triangle spans (2,2), (6,2), (2,6). BAR1 word `2184h` becomes `07E0h` at (2,2). Word `2100h` outside the triangle keeps its sentinel. |

The same setup with the light state in [Lights](#lights) produces an
RGB565 red pixel. For a DMA or inline port of this recipe, preserve the
method ordering and use the matching vertex packing above.

## Transform and lighting

### Driver setup order

```text
CPU prepares one draw
   |
   +-> choose full T&L or screen-space bypass
   +-> upload position transform and viewport coefficients
   +-> upload modelview and normal transform
   +-> upload material, scene ambient and enabled light parameters
   +-> program fog and coordinate generation as used
   '--> submit attributes and primitives
             |
             +-> object position -> eye position -> lighting distance
             +-> normal -> normal matrix -> normalize -> dot products
             '-> position coefficient matrix -> divide by W -> window
```

| Methods | Setup |
| --- | --- |
| `03E8h` | Select transformation state. In the exercised model path, write 0 for full transform and 3 for passthrough. Model bit 0 chooses bypass. The hardware method controls multiple PIPE bits and additional combinations need validation. |
| `0400h–043Ch`, `0440h–047Ch` | Modelview matrices 0/1, 16 float words each. |
| `0480h–04BCh`, `04C0h–04FCh` | Inverse modelview storage in the model. Load the first three rows of each normal transform into four-word row slots. |
| `0500h–053Ch`, `06E8h–06F4h` | Projection coefficient matrix followed by the four viewport translation words. |
| `0314h`, `03A4h`, `0328h` | Lighting enable, normalize normal, vertex weighting enable. The model uses lighting and normalization. The weighted transform path needs implementation. |
| `0294h/0298h`, `03A8h–03B4h`, `06A0h–06B4h`, `06C4h–06CCh` | Lighting controls, vertex color material flags, material RGBA, six shininess coefficients, scene ambient RGB. Upload material color factors before enabling lights. |
| `03B8h/03BCh` | Separate specular control and eight light modes packed two bits each. Mode 0 disabled, 1 nonpositional, 2 positional, 3 directional with cutoff (spotlight path). Mode 3 is rejected by the modeled lighting path. |
| `0718h–0724h` | Eye position for PIPE state. Full eye-dependent specular work remains open. |
| `03C0h–03DCh`, `0600h–067Ch` | Texgen selector and coefficients. Current model retains these words. It does not generate all hardware coordinate modes. |
| `03E0h/03E4h`, `0540h–05BCh` | Texture matrix enable per unit and two 4×4 texture matrices. The model applies the selected matrix before dividing S/T by Q. |

The measured transform path uses separate PIPE coefficient matrices for
eye and clip position. For the ordinary unweighted path, the clip
coefficient matrix multiplies the original position. Set it to the
required combined projection/model transform with viewport scale folded
into the coefficients. The eye transform still uses modelview 0. Do not
apply modelview a second time before the clip coefficient matrix. With
weighted positions, the measured pipeline blends two eye transforms before
using the clip matrix, and blends the two normal transforms separately.
The measured implementation also defines finite-value conversion and
fixed-point behavior that a floating-point host shortcut does not reproduce.
[Measured Celsius transform and lighting](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_celsius_xfrm.c)

### Window transform, clipping and interpolation

Matrix words use four coefficients per row. In the tested model use
`C = projection * [x,y,z,w]`, then:
```text
 RHW = 1 / C.w
 X   = C.x * RHW + viewport_x + 2048
 Y   = C.y * RHW + viewport_y + 2048
 Z   = (C.z * RHW + viewport_z) / depth_max
 depth_max = 65535 for Z16 or 16777215 for Z24
```
Bypass consumes screen X/Y, normalized Z and input RHW directly.
The model clips transformed triangles against four homogeneous target
planes before dividing by W. It carries color, fog, and texture attributes
through edge intersections. Avoid converting unbounded projected vertices
to integer scanline bounds before clipping. Perspective interpolation of
an attribute uses `sum(lambda*a*RHW) / sum(lambda*RHW)` for the
perspective path. The footprint, rounding, Z/guard-band clipping and
negative or special W behavior need physical comparisons for a full model.

### Lights

Light `i` uses base `0800h + 80h*i`. Each triple is three float words.
Set light parameters before enabling its field at `03BCh`.

| Relative offsets | Parameters |
| --- | --- |
| `00h/0Ch/18h` | Ambient, diffuse, specular RGB triples |
| `24h` | Local range term |
| `28h/34h` | Distant half-vector and direction triples |
| `40h–58h` | Spotlight coefficients from the hardware method map. Unimplemented in this model. |
| `5Ch–64h`, `68h–70h` | Position and constant/linear/quadratic attenuation triples. Position is staged until the Z write. Positional attenuation and distant half-vector share PIPE storage. |

The tested diffuse path transforms a vertex normal with the upper 3×3 of
inverse modelview 0 and optionally normalizes it. A nonpositional light
uses its programmed direction. A positional light uses
`L = light_position - eye_position`, `d = length(L)`, and a unit
direction. Reject it when `d*range_scale + local_range < 0`. The
attenuation term is `k0 + k1*d + k2*d*d` or its reciprocal when
`0294h[2]` is clear. The modeled range scale is at PIPE address
`6C10h`. Diffuse contribution is
`max(dot(N,Lunit),0) * light_diffuse * attenuation`.
Add scene and per-light ambient. Vertex color can supply emission,
ambient and diffuse according to `0298h` bits 0, 1 and 2. Clamp the
result before pixel interpolation. Full specular, local viewer,
weighting, spotlight curves and hardware arithmetic are separate
requirements for a complete emulator.

A bring-up check extends the projected RGB565 triangle with
`0314h=1`, `03BCh=1`, material alpha `03B4h=3F800000h`,
normal X `0C30h=3F800000h`, inverse-modelview coefficient
`04A0h=3F800000h` (row 2, column 0), light diffuse R
`080Ch=3F800000h` and light direction Z `083Ch=3F800000h`.
The resulting normal and light direction both point along +Z.
With zero ambient, the nonpositional probe expects an interior
`F800h` red pixel. The positional probe expects `7800h` under its
constant attenuation and also checks that position commits on Z.
[Firmware transform and light vectors](../../tests/video/nv4_bios_smoke.asm)

### Fog

Use `029Ch` for fog function, `02A0h` source, `02A4h` enable and
`02A8h` fog color. Coefficients are `0680h–0688h`, plane
`068Ch–0698h`. The model uses explicit fog attribute for source 0,
eye-space distance for 1, signed plane distance for 2 and absolute
plane distance for 3 on transformed vertices. The tested passthrough
exponential W path uses source 2 and incoming RHW. For mode `0800h`
in that path, visibility is `exp2(16*coefficient0/RHW)`. Other
modeled modes include linear `2601h`, exponential `0800h/0802h`
and squared exponential `0801h/0803h`. In register-combiner mode put
fog into the final combiner once.

## Textures, combiner and depth/stencil

Each method pair alternates unit 0 then unit 1. Begin with one
power-of-two RGB565 texture in tightly packed Morton order. Use
the 4×2 example in the [2D chapter](nvidia-nv15-2d.md#cpu-image-indexed-upload-and-stretch)
to verify the byte layout. For a true 2D rectangle use pitch and
explicit dimensions instead. The normalized-coordinate and rectangular
inputs are different driver paths.

| Unit 0 / unit 1 | State |
| --- | --- |
| `0218h/021Ch` | Offset in selected texture DMA |
| `0220h/0224h` | Format. Method DMA selector 1=A, 2=B. Pixel code in 11:7, log2 width/height in 19:16/23:20, wrap S/T fields at 26:24/30:28. Mipmap flag bit 15. The bundle retains selector bit 1. |
| `0228h/022Ch` | Control A. Bit 30 enables unit. The modeled mip chain uses max-level field 17:14. |
| `0230h/0234h`, `0238h/023Ch` | Control B/C. Control B high half is byte pitch for rectangular layout. |
| `0240h/0244h` | Rectangular image width high, height low |
| `0248h/024Ch` | Filter. Minify bits 27:24, magnify bits 31:28. The modeled LOD bias is signed byte in 15:8 divided by 16. |
| `0250h/0254h` | Palette state. Indexed texture decoding needs additional coverage. |

Modeled pixel codes are `00h/01h` Y8, `02h` ARGB1555,
`03h` XRGB1555, `04h` ARGB4444, `05h` RGB565,
`06h` ARGB8888, `07h` XRGB8888 and rectangular
`10h–13h` ARGB1555/RGB565/ARGB8888/Y8.
Swizzled mip levels are consecutive, each dimension shrinking to 1.
Keep a disabled unit at its own sampler index. Paths using unit 1
alone must still resolve the unit 1 coordinates and texture.

```text
general stage input word        general stage output word
  A       B       C       D      [enable/scale/bias/dot][SUM][AB][CD]
 [31:24] [23:16] [15:8]  [7:0]
           |                             |
           +--- A*B, C*D, AB+CD --------+
                                 |
                            writable spare registers
                                 |
                       final RGB = A*B + (1-A)*C + D
                       final alpha = selected G input
```

Methods `0260h/0264h` program stage alpha inputs,
`0268h/026Ch` color inputs, `0270h/0274h` constants,
`0278h/027Ch` alpha outputs, `0280h/0284h` RGB outputs and
`0288h/028Ch` final words. General input bytes select register in bits
3:0, component in bit 4, mapping in bits 7:5. Zero=0, constants=1/2,
fog=3, primary=4, secondary=5, textures=8/9, spares=C/D.
Mappings 0–7 are unsigned identity, unsigned invert, expand,
negated expand, half bias, negated half bias, signed identity and
signed negate. Output fields select CD, AB and sum in nibbles
0, 1 and 2. Bits 12/13 select CD/AB dot product for RGB, bit 14
selects mux, bit 15 applies negative half bias and 17:16 give
scale 1, 2, 4 or 1/2. Stage count is in the second RGB output's
bits 29:28. The final second word carries E/F/G in high-to-low
bytes above the control byte. The model uses E*F as register Fh
and sums spare0 and secondary into Eh, with optional clamp.
A worked state-save/restore magenta test is in the assembly's
`TEST_NV15_HOST_COMBINER` block.
[Combiner implementation and channel mapping](../../src/video/gfx3d/shaders/gfx3d_register_combiner.glsl)

| Methods | Fragment control |
| --- | --- |
| `0300h`, `033Ch/0340h` | Alpha test enable, comparison and reference |
| `0304h`, `0344h/0348h/034Ch/0350h` | Blend enable, source/destination factors, constant color, equation. Use `8006h` for ADD in the tested model. |
| `0308h`, `039Ch/03A0h`, `037Ch` | Cull enable, face/winding, shading. Flat shade uses selected provoking vertex. |
| `030Ch`, `0354h/035Ch` | Depth test, function and write enable. Use `0201h` for LESS and `0207h` for ALWAYS. |
| `032Ch`, `0360h–0378h` | Stencil enable, write mask, function, reference, read mask, stencil-fail/depth-fail/pass operations in order. |
| `0310h/0358h` | Dither and packed channel write mask. Mask bits 0/8/16/24 enable B/G/R/A. |

```text
shade, texture and combine -> alpha fail? -> discard
          |
          '-- alpha passes -> stencil fail -> stencil-fail op, no color
                             stencil pass -> depth fail -> depth-fail op
                             both pass    -> pass op + optional Z write
                                           -> blend -> mask -> color store
```

Compare stencil against the masked reference and stored low byte.
Apply the stencil write mask without changing depth bits. A depth
write preserves the stencil byte. The probe configures write mask `F0h`, read mask `0Fh`,
masked EQUAL with reference `4Dh`, and verifies pass, depth fail,
and stencil fail separately. The comparison enum from
`0200h` to `0207h` is NEVER, LESS, EQUAL, LEQUAL, GREATER,
NOTEQUAL, GEQUAL, ALWAYS. Useful stencil ops are KEEP `1E00h`,
ZERO `0`, REPLACE `1E01h`, INCR `1E02h`, DECR `1E03h`,
and INVERT `150Ah`. Avoid enabling stencil on Z16.

## Compatibility objects for pretransformed triangles

The supported portions of class `54h` (one texture) and `55h` (two
textures) process pretransformed vertices. They use packed draw words
and their own raster state. For a legacy driver or emulator, keep
their state separate from class `96h`.

```text
 create 53h surface pair       create 54h / 55h
  bind color and Z DMA           |
  program layout and clip ------+-> 018Ch surface handle
                                 +-> 0184h / 0188h texture DMA
                                 +-> texture, blend, depth control
                                 +-> XYZRHW, color, specular, ST slots
                                 '--> packed indices -> draw
```

Class `53h` binds color/zeta DMA at `0184h/0188h`. Program format
at `0300h`, clip extent at `0304h`, color pitch low and zeta
pitch high at `0308h`, and color/zeta offsets at `030Ch/0310h`.
The modeled pitch/offset alignment is 32 bytes. Clip extent packs
width low and height high, with origin zero.

| Object | State | Vertex slots and draw |
| --- | --- | --- |
| `54h` | Key `0300h`, texture offset/format/filter `0304h/0308h/030Ch`, blend/control/fog `0310h/0314h/0318h` | Sixteen slots at `0400h+20h*i`. Eight words give XYZRHW, diffuse, specular, S and T. Draw at `0600h–06FCh`. |
| `55h` | Texture offsets `0308h/030Ch`, formats `0310h/0314h`, filters `0318h/031Ch`. Combiner inputs `0320h/0324h/032Ch/0330h`, constant `0334h`, blend/control `0338h/033Ch`, stencil state `0340h/0344h`, fog `0348h`. | Eight slots at `0400h+28h*i`. The final two words give the second S/T pair. Draw at `0540h–05FCh`. Enabled stencil for this class remains unsupported in the model. |

A draw word contains two index triples in its low 24 bits. The least
significant nibble of each 12-bit group is the first vertex. A repeat
within a triple makes it degenerate, so `00000210h` draws only slots
0,1,2. Legacy texture offsets align to 256 bytes. Use
`--textured-triangle` and `--multitex-triangle` for known raster and
texture setup words. [Legacy draw implementation](../../src/video/vid_nv4_render.cpp)

## Driver flows, context restore and verification

```text
Direct3D HAL                                NVIDIA OpenGL ICD
 D3D device -> HWTL or passthrough           WGL context -> render channel
 SetRenderTarget -> color/zeta DMA           texture objects -> upload
 render states -> class 96h methods         transforms/lights -> Celsius state
 VB/indices or inline attributes             begin 0DFCh -> packed 0E00h
 End / mark -> flip                           End -> 9Fh swap -> PCRTC
              \                                /
               +-> context switch on next channel
                       disable ACCESS / drain
                       save active object, DMA, surfaces, PIPE and bundles
                       restore next context, acknowledge interrupt
                       stage resolved DMA bind if requested, resume FIFO
```

Win98 71.84 Fill Rate and XP 71.89 NFS III exercise staged context
restore. With graph access off, provide selected object state, write
staged method at `400764h` and resolved instance at `400768h`, set graph
access at `400720h` and poll `400F4Ch`. The low half must change
before queued vertex fetches. Clear stage-valid on successful execution.
The texture, combiner and blend bundles share their registers with
method-programmed state. Save and restore them in MMIO encoding,
not method encoding. Win98 and XP traces contain that distinction even
when the application uses the same Direct3D interface.

The [firmware runner](../../tests/video/nv4_bios_smoke.py) has
`--nv15-celsius-class`, `--celsius-array`, `--celsius-inline-dma`,
`--celsius-eye-clip`, `--celsius-local-light`, `--celsius-fog`,
`--celsius-stencil`, and `--nv15-host-gpu vulkan`. Each invocation
checks specific pixels, state or host submission. A successful
Windows benchmark establishes exercised paths. A complete physical
model also needs measured matrix-control combinations, transform and
lighting precision, vertex state and texgen modes, packed/compressed
texture formats, all sampler and blend modes, raster edge and dither
rules, PIPE save coverage and timing.

[Hardware method fields](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml) · [Hardware method tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_celsius.cc) · [Model rendering](../../src/video/vid_nv4_render.cpp)
