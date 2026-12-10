# NV15 Celsius 3D and hardware transform and lighting

[Overview](nvidia-nv15.md) · [Bus and memory](nvidia-nv15-bus.md) ·
[Display](nvidia-nv15-display.md) · [PFIFO](nvidia-nv15-pfifo.md) ·
[PGRAPH](nvidia-nv15-pgraph.md) · [2D](nvidia-nv15-2d.md) · Celsius ·
[Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

Celsius is NV15's fixed-function 3D engine, part of PGRAPH. It takes vertices,
optionally transforms and lights them, assembles points, lines and polygons,
rasterizes them, samples up to two textures per fragment, combines colors in the
register combiners, applies fog, the alpha, stencil and depth tests, and blends
the result into a color surface and a zeta (depth and stencil) surface. Software
drives it with methods sent to graphics objects. Class `96h` (envytools
NV15_3D) is the native interface and class `56h` (NV10_3D) is also accepted.
NVIDIA's drivers (Direct3D 45.23 to 71.84, OpenGL 66.94 and 71.89) create
only class `96h` on NV15. Their Direct3D driver picks one Celsius class per
chip (`56h`, `96h` or a later variant) and creates the `94h/95h` or `54h/55h`
triangle classes below only when no Celsius class applies.
Class `93h` (NV10_SURF3D, older `53h` NV4_SURF3D) sets up 3D surfaces, and
classes `94h/95h` (NV10_D3D5/NV10_D3D6, older `54h/55h`) draw pretransformed
triangles. This page gives every method of these classes, the data formats and
arithmetic, the indirect PIPE state and the MMIO bundle encoding used to save
and restore it, and worked sequences. From other pages you need a PFIFO channel
that delivers methods and DMA objects in instance memory
([PFIFO](nvidia-nv15-pfifo.md)), the PGRAPH registers, notifiers, interrupts and
context switching ([PGRAPH](nvidia-nv15-pgraph.md)), and the texture upload
classes ([2D](nvidia-nv15-2d.md)).

Besides the notation of the other chapters, this page writes `PIPE 6400h` for a
byte address in the PIPE space, which `MMIO 400F50h` selects and
`MMIO 400F54h` reads or writes.
[Celsius method fields](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml) · [Celsius method tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_celsius.cc)

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| Method | A 32-bit command to an object. Its number is a byte offset `0000h`–`1FFCh` in the object's 8 KiB method space. |
| Bundle | A raster-state word that PGRAPH keeps for the rasterizer. A method updates fields of a bundle; the whole bundle is visible at `MMIO 400E00h`–`400EA8h`. Writing that MMIO word sends the bundle down the pipeline like the method does. |
| PIPE | The transform engine's internal memories (matrices, lights, vertex state), reached indirectly through `MMIO 400F50h`/`400F54h`. |
| XF, LT | The transform unit and the lighting unit (envytools names). |
| T&L mode, bypass | T&L mode transforms object-space vertices with the loaded matrices and lights them. Bypass takes screen-space vertices (X, Y, Z, RHW) from the CPU. |
| RHW | Reciprocal homogeneous W, 1/w, used for perspective-correct interpolation. |
| Attribute | One of eight per-vertex inputs: position, two colors, two texture coordinates, normal, weight, fog. |
| BEGIN/END | A method that opens a primitive with a type (1–10) or closes it with 0. |
| Zeta | The depth and stencil surface (Z16 or Z24S8). |
| Register combiners | The programmable color unit: two general stages and a final combiner (the OpenGL NV_register_combiners model). |
| Spare0, spare1 | Combiner temporary registers. |
| Warning | A rejected Celsius method that does not raise an error interrupt; a code is recorded instead ([Method rules](#method-rules)). |

### Pipeline

```text
 +---------------------+    +----------------------+    +---------------------+
 | vertex input:       |    | XF transform, texgen |    | primitive assembly, |
 | immediate 0C00h,    |--->| and LT lighting, or  |--->| clip, W divide,     |
 | arrays 0D00h-1400h, |    | bypass (03E8h bit 0) |    | window, rasterize   |
 | inline 1800h        |    +----------------------+    +----------+----------+
 +---------------------+                                           |
 +---------------------+    +----------------------+    +----------v----------+
 | alpha test, stencil |<---| final combiner: fog, |<---| textures 0 and 1,   |
 | and depth tests     |    | color sum, alpha     |    | general combiners   |
 +----------+----------+    +----------------------+    | 0 and 1 (0260h-)    |
            |                                           +---------------------+
 +----------v----------+    +----------------------+
 | blend or logic op,  |--->| color write, Z16 or  |
 | dither, color mask  |    | Z24S8 write          |
 +---------------------+    +----------------------+
```

The front end (vertex fetch, XF, LT) keeps its state in the PIPE. The back end
(rasterizer, textures, combiners, tests, blend) keeps its state in bundles.
Methods feed both. A context switch saves both, through different registers
([PIPE and bundle state](#pipe-and-bundle-state)).

### Objects and storage

Allocate a PFIFO channel and a class `96h` graphics object, and bind it to a
subchannel with method `96h:0000h`. Allocate separate ranges for color, zeta
(depth/stencil), textures, vertices and the notifier, each described by a DMA
object. Initialize both texture enables and the raster state before the first
draw. A fullscreen driver also sets the display mode and scanout buffers
([display](nvidia-nv15-display.md)) and paces flips with the flip indices
([PGRAPH](nvidia-nv15-pgraph.md)).

```text
 Celsius object, class 96h (bound by method 0000h)
    |
    +-- 0180h notifier DMA ----------> notifier writes
    +-- 0184h texture DMA A ---+
    +-- 0188h texture DMA B ---+-----> texture fetch, 0220h/0224h pick A or B
    +-- 018Ch vertex DMA ------------> vertex arrays, instance in 400F4Ch[15:0]
    +-- 0190h state DMA -------------> use unknown, instance in 400F4Ch[31:16]
    +-- 0194h color DMA -------------> surface slot 2 --+--> render target,
    '-- 0198h zeta DMA --------------> surface slot 3 --+    laid out by 0200h-0214h
```

Texture unit selection and DMA selection are independent: either unit can read
through DMA A or B. With depth testing disabled, a linear target can keep its
zeta storage separate and untouched. PGRAPH tiling, PFB/BAR1 tiling and texture
Morton layout are separate address transformations.

### Transform and lighting versus bypass

`96h:03E8h` bit 0 chooses the vertex path. In T&L mode an API driver submits
object-space positions and normals and programs matrices and lights; XF
computes clip-space positions, divides by W, adds the viewport translation,
generates texture coordinates, and LT computes vertex colors. In bypass mode
the CPU has already done this: it submits X, Y, a depth value and RHW, and XF
only scales and offsets them. Either way Celsius assembles, rasterizes,
textures and blends the primitive.

```text
 +-------------+
 | 03E8h bit 0 |--- 1, bypass ---> submit X, Y, Z, RHW and colors, then draw
 +------+------+
        | 0, full T&L
 +------v-------------------------------------------------------+
 | 1. projection 0500h-053Ch (viewport scale folded in),        |
 |    viewport translation 06E8h-06F4h                          |
 | 2. modelview 0400h-047Ch, inverse modelview 0480h-04FCh      |
 | 3. material 03A8h-03B4h, 06A0h-06B4h, ambient 06C4h-06CCh    |
 | 4. lights at 0800h+80h*i, then enable 0314h and 03BCh        |
 | 5. fog 029Ch-02A8h, texgen 03C0h-03DCh, texture matrices     |
 | 6. submit attributes and primitives                          |
 +--------------------------------------------------------------+
```

Eye and clip position use separate matrices. Modelview 0 gives the eye-space
position for light vectors, distances, eye-linear texgen and fog. On the
unweighted path the projection matrix multiplies the original object-space
position, so load the combined projection × modelview transform with the
viewport scale folded in, and do not apply modelview again. Weighted vertices
blend two eye-space positions and two normals before the projection matrix.

### Vertex input

The current vertex has eight attributes. Immediate methods (`96h:0C00h`–`0CECh`)
write the current values; a write to the last position component submits a
vertex. Array draws (`96h:0E00h`, `96h:1100h`, `96h:1400h`) fetch the attributes
that have a nonzero component count from memory through the vertex DMA object,
and inline draws (`96h:1800h`) carry the same attributes in the method data. An
attribute without an array keeps its current value, so set the values the draw
inherits. Enable only the attributes the draw uses.

```text
 immediate 0C00h-0CECh ------------------+
                                         v
 vertex DMA 018Ch ---> arrays 0D00h-0D3Ch ---> current vertex (PIPE 4400h)
 index / range 0E00h, 1100h, 1400h --------^         |
 inline words 1800h -----------------------^         v
                                          XF/LT -> output vertex -> assembly
```

| Attribute | Number | Immediate methods | Array components |
| --- | ---: | --- | --- |
| Position | 0 | `0C00h–0C08h` XYZ (W = 1, Z submits), `0C18h–0C24h` XYZW (W submits), `0C10h/0C14h` and `0C28h/0C2Ch` packed shorts | 2, 3 or 4 |
| Primary color | 1 | `0C50h–0C5Ch` RGBA float, `0C60h–0C68h` RGB float, `0C6Ch` packed RGBA bytes | 0, 3 or 4 |
| Secondary color | 2 | `0C70h–0C7Ch` RGBA float, `0C80h–0C88h` RGB float, `0C8Ch` packed bytes | 0, 3 or 4 |
| Texture 0 | 3 | `0C90h/0C94h` ST, `0C98h` ST shorts, `0CA0h–0CACh` STRQ, `0CB0h/0CB4h` STRQ shorts | 0–4 |
| Texture 1 | 4 | `0CB8h/0CBCh`, `0CC0h`, `0CC8h–0CD4h`, `0CD8h/0CDCh` | 0–4 |
| Normal | 5 | `0C30h–0C38h` XYZ float, `0C40h/0C44h` normalized shorts | 0 or 3 |
| Weight | 6 | `0CE4h` | 0 or 1 |
| Fog | 7 | `0CE0h` | 0 or 1 |

### Primitives

A draw opens a primitive with a BEGIN_END method and a type, sends vertices,
and closes it with 0 on the same method. Between them most state methods are
refused ([Method rules](#method-rules)).

| BEGIN value | Assembly |
| --- | --- |
| 0 | END. Flush the closing edge of a line loop. Discard incomplete primitives. |
| 1, 2 | Points, independent line pairs |
| 3, 4 | Line loop, line strip. Retain the last vertex and, for a loop, the initial vertex. |
| 5, 6, 7 | Triangle list, strip, fan. Alternate strip winding and keep the initial vertex for the fan. |
| 8, 9, 10 | Quad list, quad strip, polygon |

Values above 10 are refused. The numbering matches the OpenGL primitive enums
plus one.

### Render target, depth and stencil

The render target is a color surface in DMA `96h:0194h` and a zeta surface in
DMA `96h:0198h`, both laid out by `96h:0200h`–`0214h` and addressed as offset +
y × pitch + x × bytes per pixel. Z16 stores 16-bit depth. Z24S8 holds depth in
the high 24 bits and stencil in the low byte. The target is either linear
(pitched) or swizzled ([Textures](#texture-formats-and-layouts) shows the
swizzle).

### Textures

Each of the two texture units has an offset, a format word, an enable word, a
pitch and size for rectangle textures, a filter and a palette word. Methods come
in pairs, unit 0 then unit 1. A power-of-two texture is stored swizzled with its
mipmap levels one after another. A rectangle texture is a pitched image with
explicit width and height, addressed with texel coordinates. The texel colors
enter the combiners as registers 8 (unit 0) and 9 (unit 1). Begin with one
power-of-two RGB565 texture in tightly packed Morton order.

### Register combiners

```text
 registers: 0 zero, 1/2 constant colors 0270h/0274h, 3 fog, 4 primary,
            5 secondary, 8/9 textures, C/D spare0/spare1
 general stage s (s = 0, 1), RGB and alpha parts computed separately
 +--------------------------------------------------------------------+
 | inputs A, B, C, D: register, component usage, input mapping       |
 | AB = A*B (or A.B dot)   CD = C*D (or C.D dot)   SUM = AB + CD      |
 |   or MUX: spare0.alpha < 0.5 ? AB : CD                             |
 | each result: (x + bias) * scale, clamped to [-1, 1]                |
 | write AB, CD, SUM to chosen registers (or discard)                 |
 +---------------------------------+----------------------------------+
                                   | registers after the last stage
 +---------------------------------v----------------------------------+
 | final combiner                                                     |
 | reg Eh = spare0 + secondary (optional clamp)   reg Fh = E * F      |
 | RGB = min(A*B + (1-A)*C + D, 1)            alpha = G               |
 +--------------------------------------------------------------------+
```

The final combiner's output is the fragment color. Celsius has no other
texture-environment unit, and fog is applied only through the final combiner,
so drivers program the combiners for every draw.

### Fog

With fog enabled, XF computes a fog value per vertex from the fog source
(`96h:02A0h`) and coefficients (`96h:0680h`–`0688h`), the rasterizer
interpolates it and turns it into a fog factor with the fog mode (`96h:029Ch`).
The factor appears as the alpha of combiner register 3 and the fog color
(`96h:02A8h`) as its RGB. A
final combiner `A = fog alpha, B = color, C = fog RGB` applies fog.

### Fragment tests and blending

```text
 fragment  +------------+ pass  +------------+ pass  +------------+ pass
 --------->| alpha test |------>| stencil    |------>| depth test |-----+
           +-----+------+       +-----+------+       +-----+------+     |
                 | fail               | fail               | fail       |
                 v                    v                    v            |
              discard           stencil-fail op,     depth-fail op      |
                                no color                                v
 color store <-- channel mask <-- dither <-- blend <-- pass op, optional Z write
```

Stencil compares the masked reference with the stored low byte. Its write mask
leaves depth bits alone, and a depth write preserves the stencil byte. Avoid
enabling stencil on Z16.

## Class 96h method reference

### Method rules

- A method the class does not define, or a value the hardware refuses, raises
  the PGRAPH error interrupt ([PGRAPH](nvidia-nv15-pgraph.md)).
- Many Celsius state methods do not raise an error for a bad value. They are
  ignored and a warning code is stored in NOTIFY (`MMIO 400718h`) bits 30:28 if
  that field is zero: 1 invalid value, 2 value out of range, 4 state change
  while a primitive is open. Method `96h:0108h` arms and clears this report.
  An armed report completes at the next warning as a notifier does: bit 24
  clears, and with bit 25 (WARNING 2) NOTIFY rises with NSOURCE NOTIFICATION
  after the method is taken. envytools tests warnings only with the report
  disarmed, so this follows NOTIFY's bits 16 and 20; the resource managers
  take the interrupt as a notification with those bits clear
  (`nvHalGrGetNotifyData_NV10`, XP 29.57; the same test in Linux 71.86). What
  follows differs: the 3.68, 5.32 and 6.50 RMs ack it and the channel goes on; the
  71.x RMs (71.84, 71.86, 71.89, traced) log a graphics exception (Linux: Xid
  13 with the trapped method and NSOURCE), dump CACHE1, reset PFIFO and PGRAPH
  through `PMC_ENABLE` and lose the channel. No NVIDIA driver sends `0108h` to
  Celsius.
- A nonzero BEGIN_END sets an "open primitive" flag (`MMIO 400F48h` bit 8) and
  0 clears it. While it is set, methods marked **W** in the tables below are
  ignored with warning 4. Methods marked ok are accepted. Texture and combiner
  methods have no such check. NVIDIA's drivers never write `96h:0108h` and
  send no state methods inside a primitive, so they never rely on warnings.
- The emulation applies these rules to every W method and every value check
  in the tables (envytools' `can_warn` methods): the method warns and the
  state stays as it was. `03F0h` and `03F4h` raise their data error first,
  then warn. Not modelled: VTXBUF_FMT's value warnings (`0D04h + 8a`), and
  ENABLED_LIGHTS' data error for lights that are not contiguous.
- Vectors are staged and committed together: a matrix row on its fourth word,
  an RGB or XYZ triple on its third word, an XYZW vector on its fourth word.
  Writing only part of a vector leaves the PIPE unchanged. NVIDIA's drivers
  write every matrix row, light triple and the whole viewport
  (`06E8h`–`06F4h`); their only lone word is `96h:04FCh`
  ([Matrix methods](#matrix-methods)).
- PIPE light rows and light scalars are stored with the low 10 mantissa bits
  cleared (a 13-bit fraction); transform rows are stored as written.

Class `56h` is the NV10 numbering of the same engine. On NV15 it differs from
`96h` as follows (envytools method lists):

| Method | `56h` | `96h` |
| --- | --- | --- |
| `0114h` | invalid | accepted; meaning unknown |
| `0120h`–`0130h` | invalid | flip index methods |
| `03A8h`–`03B0h` | W | ok |
| `0D04h + 8a` | W | ok |
| `0D40h`/`0D44h` | invalid | color logic op |

The chip, not the class, decides the rest: NV15 keeps nine line-width bits and
the logic-op bundle bits where NV10 does not.

### Object, notify and DMA methods

| Method | Name | Data | Effect | B/E |
| --- | --- | --- | --- | --- |
| `0100h` | NOP | any | No operation. Completes an armed notifier. | ok |
| `0104h` | NOTIFY | 0 or 1 | Arms a notifier write; 1 also requests the NOTIFY interrupt. Larger values are invalid. | ok |
| `0108h` | WARNING | 0–2 | NOTIFY bit 24 = (data ≠ 0), bit 25 = (data = 2), bits 30:28 cleared. Larger values are invalid. | ok |
| `010Ch` | STATE | any | Raises PGRAPH interrupt bit 4 (MISSING_HW) and stops the FIFO for software. | ok |
| `0110h` | SYNC | any | No state effect documented. | ok |
| `0114h` | — | ? | `96h` only, untested by envytools. NVIDIA's drivers never write it. | ? |
| `0120h` | FLIP_SET_READ | 0–7 | `96h`. Read index, `MMIO 400710h` bits 26:24. | ok |
| `0124h` | FLIP_SET_WRITE | 0–7 | `96h`. Write index, bits 22:20. | ok |
| `0128h` | FLIP_MAX | 0–7 | `96h`. Modulus, bits 30:28. | ok |
| `012Ch` | FLIP_INCR_WRITE | ignored | `96h`. Write index + 1, wrapping to 0 at the modulus. | ok |
| `0130h` | FLIP_WAIT | 0 | `96h`. Waits on the flip indices ([PGRAPH](nvidia-nv15-pgraph.md)). | ok |
| `0140h` | PM_TRIGGER | any | Performance-monitor trigger. Valid only while PGRAPH `DEBUG_3` (`MMIO 40008Ch`) bit 15 is set; otherwise an invalid method. | ok |
| `0180h` | DMA_NOTIFY | handle | Notifier DMA: class `03h`, `3Dh` or null `30h`; limit at least `1Fh`. | ok |
| `0184h` | DMA_TEXTURE0 (A) | handle | Texture DMA A: class `02h`, `3Dh` or `30h`. The limit's low byte must be `FFh` and `DMA+00h` bits 27:20 zero, so the object starts on a 256-byte boundary. | ok |
| `0188h` | DMA_TEXTURE1 (B) | handle | Texture DMA B, same rules. | ok |
| `018Ch` | DMA_VTXBUF | handle | Vertex DMA: class `02h`, `3Dh` or `30h`. Resolved instance reads back in `MMIO 400F4Ch` bits 15:0 once the bind completes. Another class is a data error under DEBUG_3 bit 23; an object neither paged nor linear (word 0 bits 13:12 clear) raises PGRAPH_INTR bit 10 with FIFO access off; a limit not ending on FFh, or an adjust in word 0 bits 27:20, is a protection error. The instance is kept in every case (envytools' MthdDmaVtx). | ok |
| `0190h` | DMA_STATE | handle | State DMA: class `03h`, `3Dh` or `30h`. Instance in `MMIO 400F4Ch` bits 31:16, 0 for a null object. No source shows PGRAPH reading or writing through it: rnndb omits the method, envytools' model only stores the instance, and Mesa and the nouveau DDX never bind it. | ok |
| `0194h` | DMA_COLOR | handle | Color surface DMA in local VRAM (`3Dh` or `30h`), base 64-byte aligned. Base and limit feed PGRAPH surface slot 2. | ok |
| `0198h` | DMA_ZETA | handle | Zeta surface DMA, same rules, surface slot 3. | ok |

Use a null object (`30h`) where a binding is unnecessary and the method accepts
it. The flip methods share their state with class `9Fh`'s bank layout; the
[PGRAPH chapter](nvidia-nv15-pgraph.md) describes the indices and the CPU
increment. NVIDIA's Direct3D driver (45.23, 71.84) sets read 0, write 1 and
FLIP_MAX 2 or 3, then sends `012Ch` and `0130h` = 0 for each flip; its OpenGL
ICD (66.94, 71.89) only sets the indices to 0, 1 and 2.

### Render target methods

| Method | Name | Data | Effect | B/E |
| --- | --- | --- | --- | --- |
| `0200h` | RT_HORIZ | [15:0] X origin, bit 15 must be 0; [31:16] width | Horizontal target clip [X, X + width), stored as `MMIO 400550h` = X and `MMIO 400558h` = X + width (the [Celsius target clip](nvidia-nv15-pgraph.md#2d-vertex-and-clip-state), envytools' third user-clip set, masks `FFFFh` and `3FFFFh`). Mesa uses it as the scissor; NVIDIA's OpenGL ICD uses it for small regions, and no NVIDIA driver sets bit 15. | ok |
| `0204h` | RT_VERT | [15:0] Y origin, bit 15 must be 0; [31:16] height | Vertical target clip, stored as `MMIO 400554h` = Y and `MMIO 40055Ch` = Y + height. | ok |
| `0208h` | RT_FORMAT | see below | Color format, zeta format, linear or swizzled. | ok |
| `020Ch` | RT_PITCH | [15:0] color pitch, [31:16] zeta pitch | Both nonzero and 64-byte aligned. Read back at `MMIO 400678h/40067Ch`. | ok |
| `0210h` | COLOR_OFFSET | byte offset | Relative to the color DMA base, 64-byte aligned. Read back at `MMIO 400648h`. | ok |
| `0214h` | ZETA_OFFSET | byte offset | Relative to the zeta DMA base, 64-byte aligned. Read back at `MMIO 40064Ch`. | ok |

```text
 RT_FORMAT (0208h)
 31        24 23        16 15         8 7      4 3      0
+------------+------------+------------+--------+--------+
| log2 H     | log2 W     | type       | zeta   | color  |
| (swizzled) | (swizzled) | 1 lin, 2 sw| 0 NV15 | 1-0Ah  |
+------------+------------+------------+--------+--------+
```

| Color code | envytools name | Internal code (`MMIO 400724h[11:8]`, [BPIXEL codes](nvidia-nv15-pgraph.md#bpixel-codes)) |
| --- | --- | --- |
| 1 | X1R5G5B5_Z1R5G5B5 | 2 |
| 2 | X1R5G5B5_X1R5G5B5 | 3 |
| 3 | R5G6B5 | 5 |
| 4 | X8R8G8B8_Z8R8G8B8 | 7 |
| 5 | X8R8G8B8_X8R8G8B8 | `0Bh` |
| 6 | X1A7R8G8B8_Z1A7R8G8B8 | 9 |
| 7 | X1A7R8G8B8_X1A7R8G8B8 | `0Ah` |
| 8 | A8R8G8B8 | `0Ch` |
| 9 | B8 | 1 (Y8) |
| `0Ah` | — | 6 (Y16) |

`00000103h` selects linear RGB565 and reads as internal code 5; `00000104h`
selects a 32-bit target with code 7. NVIDIA's drivers write `00000103h`, and
the XP OpenGL ICD (71.89) `00000108h` for a 32-bit window; codes 9 and `0Ah`
were not seen. The swizzle exponents are at most `0Bh`.
Bits 15:12 must be 0. Bits 7:4 select the zeta format on NV11 and later
(0 Z24S8, 1 Z16); NV15 refuses any nonzero value there, so the zeta format
cannot be chosen separately on NV15.
[Surface format tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc) · [NV11 predicate](https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h)

### Texture methods

Each pair is unit 0 then unit 1. The MMIO column is the bundle word that holds
the stored value; methods and bundles order the words differently.

| Method | Name | Data | MMIO | B/E |
| --- | --- | --- | --- | --- |
| `0218h/021Ch` | TEX_OFFSET | Byte offset in the selected DMA; bits 6:0 must be 0 (128-byte aligned) | `400E00h/04h` | ok |
| `0220h/0224h` | TEX_FORMAT | Format word, below | `400E10h/14h` (bits 0, 3, 5 dropped) | ok |
| `0228h/022Ch` | TEX_ENABLE (control A) | Enable word, below; bit 31 and bit 5 must be 0 | `400E18h/1Ch` | ok |
| `0230h/0234h` | TEX_NPOT_PITCH (control B) | [31:16] rectangle pitch in bytes; [15:0] must be 0 and bits 29:19 not all 0. When the method raises DATA_ERROR, 29.57, 45.23 and the 71.x resource managers write data[31:16] to `400E20h/24h` themselves; 3.68, 5.32 and 6.50 drop it. | `400E20h/24h` | ok |
| `0238h/023Ch` | control C | 32 bits stored; meaning unknown | `400E28h/2Ch` | ok |
| `0240h/0244h` | TEX_NPOT_SIZE | [10:0] height, [26:16] width; each 1–`7FFh`, width even (bit 16 = 0) | `400E30h/34h` | ok |
| `0248h/024Ch` | TEX_FILTER | Filter word, below | `400E38h/3Ch` | ok |
| `0250h/0254h` | TEX_PALETTE | [31:6] palette offset, bit 0 DMA B, bits 5:1 must be 0 | `400E08h/0Ch` | ok |
| `02ACh/02B0h` | TEX_COLOR_KEY | The keyed texel as its format stores it: `nvCalculateColorKey` sends the DirectDraw key, 16 bits for 16-bit formats, 15 for X1R5G5B5, and for INDEX8 the palette entry | `400EA0h/A4h` | W |

A value outside the rules of `0218h`–`0254h` (and the format word's, below) is a
data error, DATA_ERROR under DEBUG_3 bit 20, which NVIDIA's resource managers
set (`F5DE0830h` on NV15, `F5DE0030h` on NV10), and stores nothing; without the bit it is stored as the
MMIO column says (envytools' MthdCelsiusTexOffset to TexPalette). TEX_FORMAT
stores a level count past the larger side's as that side's (LEVELS below).
29.57, 45.23 and the 71.x resource managers handle the `0230h` error
(matrix case `texture-pitch-error`). 3.68, 5.32 and 6.50 have none (no test of method
`230h` in their decompiles; 6.50 traced: `INTR` cleared, `400E20h` not
written) and drop the method, the pitch left as it was, as 5.32 and 6.50
drop a TEX_FORMAT one (`texture-format-error`); the 71.x ones (71.84, 71.86,
71.89) have no handler for the latter: Xid 13 with the method and data on Linux, then PFIFO
and PGRAPH reset through `PMC_ENABLE`, losing the channel.

```text
 TEX_FORMAT (0220h/0224h)
 31 30  28 27 26  24 23  20 19  16 15  12 11      7 6 5 4 3 2  1   0
+--+------+--+------+------+------+------+---------+---+---+--+-----+
|  |wrap T|  |wrap S|log2 V|log2 U|levels| format  |   |   |cb| DMA |
+--+------+--+------+------+------+------+---------+---+---+--+-----+
```

| Bits | Field | Values |
| --- | --- | --- |
| 1:0 | DMA | 1 = DMA A (`0184h`), 2 = DMA B (`0188h`); 0 and 3 invalid. The bundle keeps bit 1. |
| 2 | CUBE_MAP | 1 = cube map. Needs log2 U = log2 V ≤ `0Ah`, and at `0Ah` not format `06h`, `07h`, `0Bh`, `0Eh` or `0Fh`. |
| 4:3 | ORIGIN_ZOH | 1 or 2; 0 and 3 invalid. The bundle keeps bit 4, where NV10's translation puts the legacy ORIGIN_ZOH's corner bit. NVIDIA's drivers, Mesa and nouveau write 2 (corner), the grid the model draws; 1 is not applied. |
| 6:5 | ORIGIN_FOH | As 4:3, for bilinear; the bundle keeps bit 6. |
| 11:7 | FORMAT | Texture format code ([table](#texture-formats-and-layouts)). `0Dh` and `19h` or above are invalid on `56h/96h`. |
| 15:12 | LEVELS | Mipmap level count 1–12. The bundle stores min(count, max(log2 U, log2 V) + 1). rnndb calls bit 15 MIPMAP, but NVIDIA's drivers (Direct3D 45.23, OpenGL 66.94 and 71.89) write the texture's level count here: 1 without mipmaps, 7 for a full 64×64 chain, 9 for 256×256. |
| 19:16 | BASE_SIZE_U | log2 width, 0–11 |
| 23:20 | BASE_SIZE_V | log2 height, 0–11 |
| 26:24 | WRAP_S | 1–5 ([wrap modes](#texture-formats-and-layouts)) |
| 27 | WRAP_S cylindrical | Not checked. S takes the short way round between a primitive's vertices (D3DRS_WRAPn: `nvSetCelsiusTextureState`, XP 29.57); the legacy classes' FORMAT bit 27, which NV10 carries here |
| 30:28 | WRAP_T | 1–5 |
| 31 | WRAP_T cylindrical | Not checked. As bit 27, for T |

Formats `10h` and above are rectangle formats: bit 2 must be 0, both wraps 3
(clamp to edge) and LEVELS 1.

| TEX_ENABLE bits | Field | Values |
| --- | --- | --- |
| 3:0 | CULL (rnndb) | 0 disabled; 3 TEST_ALL: a texel equal to TEX_COLOR_KEY reads as 0 and a pixel whose texels all are is not drawn. `nvSetCelsiusTextureState` writes 3 for D3DRS_COLORKEYENABLE. 4 TEST_ALPHA: not modelled, no driver seen writing it |
| 5:4 | ANISOTROPY | log2 of the maximum anisotropy; bit 5 must be 0, so 1× or 2× |
| 17:14 | MAX_LOD | Coarsest mipmap level used (Mesa: min(GL max LOD, last level)). NVIDIA's Direct3D driver (45.23) writes the level count − 1; its OpenGL ICD (66.94, 71.89) writes 15 for every mipmapped texture, so MAX_LOD alone does not bound its chains. |
| 29:26 | MIN_LOD | Finest mipmap level used: the level of detail is at least MIN_LOD (Mesa: GL_TEXTURE_MIN_LOD; `nvSetCelsiusTextureState`, XP 29.57: D3DSAMP_MAXMIPLEVEL) |
| 30 | ENABLE | Unit enable. Also enables the unit's texture coordinate output in XF. |
| 31 | — | Must be 0 |

| TEX_FILTER bits | Field | Values |
| --- | --- | --- |
| 12:0 | LOD_BIAS | Signed, in 256ths of a level. `nvTranslateLODBias` (XP 29.57) sends round(bias × 256), held to −4096…4095, for Celsius (eighths for the NV4 classes); rnndb names bits 11:8 and Mesa writes an integer bias there, the same levels. |
| 23:13 | — | Must be 0 |
| 27:24 | MINIFY | 1 NEAREST, 2 LINEAR, 3 NEAREST_MIPMAP_NEAREST, 4 LINEAR_MIPMAP_NEAREST, 5 NEAREST_MIPMAP_LINEAR, 6 LINEAR_MIPMAP_LINEAR |
| 31:28 | MAGNIFY | 1 NEAREST, 2 LINEAR |

Unit 1 can be used alone, with unit 0 disabled.

### Combiner methods

| Method | Name | Data | MMIO | B/E |
| --- | --- | --- | --- | --- |
| `0260h/0264h` | RC_IN_ALPHA(stage) | Four input bytes A, B, C, D | `400E40h/44h` | ok |
| `0268h/026Ch` | RC_IN_RGB(stage) | Four input bytes | `400E48h/4Ch` | ok |
| `0270h` | RC_COLOR0 | Constant color 0 (register 1), A8R8G8B8 | `400E50h` | ok |
| `0274h` | RC_COLOR1 | Constant color 1 (register 2) | `400E54h` | ok |
| `0278h/027Ch` | RC_OUT_ALPHA(stage) | Output word; bits 13:12 and 31:18 must be 0 | `400E58h/5Ch` | ok |
| `0280h/0284h` | RC_OUT_RGB(stage) | Output word; `0284h` also holds the stage count | `400E60h/64h` | ok |
| `0288h` | RC_FINAL0 | Final inputs A, B, C, D | `400E68h` | ok |
| `028Ch` | RC_FINAL1 | Final inputs E, F, G and the color-sum clamp | `400E6Ch` | ok |

The two constant colors are shared by both stages. Mesa uses constant 0 for
texture unit 0's environment color and constant 1 for unit 1's.

```text
 input byte (RC_IN_ALPHA, RC_IN_RGB, RC_FINAL0, RC_FINAL1 [31:8])
 7      5 4     3        0
+--------+-----+----------+
|mapping |usage| register |
+--------+-----+----------+
 RC_IN_*: A in [31:24], B in [23:16], C in [15:8], D in [7:0]

 output word (RC_OUT_ALPHA, RC_OUT_RGB)
 29 27 26  18 17 16 15   14   13   12   11    8 7     4 3     0
+-----+------+-----+----+----+----+----+-------+-------+-------+
|stage| zero |scale|bias|mux |ABdt|CDdt|SUM reg|AB reg |CD reg |
+-----+------+-----+----+----+----+----+-------+-------+-------+

 RC_FINAL1
 31       24 23       16 15        8 7     6       5 4    0
+-----------+-----------+-----------+-----+---------+------+
| E input   | F input   | G input   |clamp| stored  | zero |
+-----------+-----------+-----------+-----+---------+------+
```

| Field | Values |
| --- | --- |
| Register | 0 zero, 1 constant 0, 2 constant 1, 3 fog, 4 primary color, 5 secondary color, 8 texture 0, 9 texture 1, `0Ch` spare0, `0Dh` spare1. In the final combiner A–D also `0Eh` spare0 + secondary, `0Fh` E × F. Other codes are invalid. |
| Usage | RGB inputs: 0 RGB, 1 alpha replicated. Alpha inputs and G: 0 blue, 1 alpha. |
| Mapping | 0 unsigned identity, 1 unsigned invert, 2 expand normal, 3 expand negate, 4 half bias normal, 5 half bias negate, 6 signed identity, 7 signed negate. The final combiner allows only 0 and 1. |
| Output register | 0 discard, 4, 5, 8, 9, `0Ch`, `0Dh`. Other codes are invalid. |
| Dot products | Bit 13 makes AB a dot product, bit 12 CD; RGB only (0 in RC_OUT_ALPHA). |
| Mux | Bit 14: SUM = spare0 alpha < 0.5 ? AB : CD. |
| Bias, scale | Bit 15 subtracts 0.5; bits 17:16 scale by 1, 2, 4 or 1/2. Bias with scale 4 or 1/2 is invalid. |
| Stage count | `0284h` bits 29:28: number of general stages, 1 or 2. Bit 27 is the mux select: set, the mux tests spare0 alpha's top bit, clear its lowest, as PGRAPH copies the legacy classes' BLEND MASK_BIT MSB into it (envytools `pgraph_class_emu_d3d56`). NVIDIA's OpenGL ICD (66.94, 71.89), Mesa and nouveau set it, NVIDIA's Direct3D driver (45.23, 71.84) clears it, and neither NVIDIA driver sets the mux bit. In `0280h` bits 29:27 must be 0. |
| Clamp | RC_FINAL1 bit 7 clamps spare0 + secondary to [0, 1]. Bits 6:5 are stored; bits 4:0 must be 0. The model reads bit 5 as spare0's colour inverted where the final combiner reads it, `0Eh` included (a stage after the general ones inverts it): `48h` sets it with bit 13 (G inverted) for source mode 1, NV3's COLOR_INVERSE (rnndb `nv3_3d.xml`), and PGRAPH sets it where `95h`'s last stage complements its colour (envytools' `pgraph_celsius_icmd`). No hardware test covers it. |

### Configuration, lighting model and fog methods

| Method | Name | Data | Effect | B/E |
| --- | --- | --- | --- | --- |
| `0290h` | CONFIG (rnndb UNK0290) | Only bits 0, 8–11, 12, 16, 20, 24; bit 8 needs bit 16 | Bit 0 → `MMIO 400E70h` bit 25, bit 16 → `MMIO 400E70h` bit 23, bits 11:8 → `MMIO 400E7Ch[13:10]`, bit 20 → `MMIO 400E7Ch` bit 6, bit 24 → `MMIO 400E7Ch` bit 2, bit 12 → `MMIO 400E88h` bit 29. Bit 16 is the W buffer ([depth tests](#depth-stencil-and-alpha-tests)); the other bits' meaning is not documented. NVIDIA's OpenGL ICD (66.94, 71.89), Mesa and nouveau write `00100001h`, NVIDIA's Direct3D driver (45.23, 71.84) `00100000h`, and 30.82's (`sub_B02D1100`) adds bit 16 for D3DZB_USEW, bit 8 with it under a capability flag, bit 0 for stencil and bit 28 on NV17. | ok |
| `0294h` | LIGHT_MODEL | Bit 0 VERTEX_SPECULAR, 1 SEPARATE_SPECULAR, 2 attenuation mode, 16 LOCAL_VIEWER; others invalid | `MMIO 400F40h` bits 19, 20, 18; `MMIO 400F44h` bit 28 | ok |
| `0298h` | COLOR_MATERIAL | Bit 0 emission, 1 ambient, 2 diffuse, 3 specular from the vertex color; other bits warning 1 | `MMIO 400F40h[24:21]` | ok |
| `029Ch` | FOG_MODE | `2601h` linear, `0800h`, `0801h`, `0802h`, `0803h` | Code 0, 1, 3, 5, 7 in `MMIO 400F48h[2:0]`; other values warning 1 | W |
| `02A0h` | FOG_COORD | 0 fog attribute, 1 radial eye distance, 2 eye-plane distance, 3 absolute plane distance | `MMIO 400F40h[17:16]`; above 3 warning 1 | W |
| `02A4h` | FOG_ENABLE | 0 or 1 | `MMIO 400E7Ch` bit 8, `MMIO 400F44h` bit 31 | W |
| `02A8h` | FOG_COLOR | R [7:0], G [15:8], B [23:16], A [31:24] | `MMIO 400E8Ch` stores the same color with B in [7:0] and R in [23:16] | W |
| `02ACh/02B0h` | TEX_COLOR_KEY | See [texture methods](#texture-methods) | | W |
| `02B4h` | VIEWPORT_CLIP_MODE | 0 or 1 | `MMIO 400F48h` bit 4. The emulation takes 0 as drawing inside the rectangles and 1 as drawing outside them. | ok |
| `02C0h + 4i` | VIEWPORT_CLIP_HORIZ(i) | [11:0] left, [27:16] right, 12-bit signed, left ≤ right, other bits 0; otherwise a data error that stores nothing | Writes rectangles i to 7 (`MMIO 400F00h + 4j`) | ok |
| `02E0h + 4i` | VIEWPORT_CLIP_VERT(i) | [11:0] top, [27:16] bottom, same rules | Writes rectangles i to 7 (`MMIO 400F20h + 4j`) | ok |

The eight window clip rectangles use the biased window space described in
[Transform and window math](#transform-and-window-math): pixel x = value + 2048.
Mesa and nouveau write rectangle 0 as left `800h` (−2048) and right
`(width − 1) | 800h`, the other rectangles as 0, and mode 0. NVIDIA's drivers
(Direct3D 45.23 and 71.84, OpenGL 66.94 and 71.89) do the same: all eight
pairs at context setup with rectangles 1–7 = 0, then only rectangle 0, set
to the target size, and always mode 0. With the i-to-7 fill all eight
rectangles end equal to the target. rnndb reads each
field instead as an 11-bit value plus an enable bit (11 or 27) on NV10–NV17;
both readings put Mesa's `08070800h` for width 8 on pixels 0–7.

GL names the fog values `0800h` EXP and `0801h` EXP2; rnndb names `0802h`
EXP_ABS and `0803h` EXP2. The codes show bit 1 as "squared" and bit 2 as the
`0802h/0803h` variant.

### Enable methods

All take 0 or 1; other values give warning 1. All are **W**.

| Method | Name | MMIO |
| --- | --- | --- |
| `0300h` | ALPHA_FUNC_ENABLE | `400E70h` bit 12 |
| `0304h` | BLEND_FUNC_ENABLE | `400E80h` bit 3 |
| `0308h` | CULL_FACE_ENABLE | `400E88h` bit 28 |
| `030Ch` | DEPTH_TEST_ENABLE | `400E70h` bit 14 |
| `0310h` | DITHER_ENABLE | `400E70h` bit 22 |
| `0314h` | LIGHTING_ENABLE | `400F44h` bit 29 |
| `0318h` | POINT_PARAMETERS_ENABLE | `400E7Ch` bit 9, `400F40h` bit 25 |
| `031Ch` | POINT_SMOOTH_ENABLE | `400E88h` bit 9 |
| `0320h` | LINE_SMOOTH_ENABLE | `400E88h` bit 10 |
| `0324h` | POLYGON_SMOOTH_ENABLE | `400E88h` bit 11 |
| `0328h` | VERTEX_WEIGHT_ENABLE | `400F40h` bit 27 |
| `032Ch` | STENCIL_ENABLE | `400E74h` bit 0 |
| `0330h` | POLYGON_OFFSET_POINT_ENABLE | `400E88h` bit 6 |
| `0334h` | POLYGON_OFFSET_LINE_ENABLE | `400E88h` bit 7 |
| `0338h` | POLYGON_OFFSET_FILL_ENABLE | `400E88h` bit 8 |

### Raster state methods

All are **W**. A value the Data column does not list gives warning 1.

| Method | Name | Data | MMIO |
| --- | --- | --- | --- |
| `033Ch` | ALPHA_FUNC_FUNC | Comparison `0200h`–`0207h` | `400E70h[11:8]` (low nibble) |
| `0340h` | ALPHA_FUNC_REF | 0–`FFh` (larger: warning 2) | `400E70h[7:0]` |
| `0344h` | BLEND_FUNC_SRC | Blend factor | `400E80h[7:4]` (code) |
| `0348h` | BLEND_FUNC_DST | Blend factor | `400E80h[11:8]` |
| `034Ch` | BLEND_COLOR | A8R8G8B8 (A [31:24], R [23:16], G [15:8], B [7:0]) | `400E84h` |
| `0350h` | BLEND_EQUATION | `8006h` ADD, `8007h` MIN, `8008h` MAX, `800Ah` SUBTRACT, `800Bh` REVERSE_SUBTRACT | `400E80h[2:0]` = 2, 3, 4, 0, 1 |
| `0354h` | DEPTH_FUNC | Comparison | `400E70h[19:16]` |
| `0358h` | COLOR_MASK | Bit 0 B, 8 G, 16 R, 24 A; other bits warning 1 | `400E70h` bits 29 B, 28 G, 27 R, 26 A |
| `035Ch` | DEPTH_WRITE_ENABLE | 0 or 1 | `400E70h` bit 24 |
| `0360h` | STENCIL_MASK | Write mask [7:0] | `400E74h[31:24]` |
| `0364h` | STENCIL_FUNC_FUNC | Comparison | `400E74h[7:4]` |
| `0368h` | STENCIL_FUNC_REF | 0–`FFh` (larger: warning 2) | `400E74h[15:8]` |
| `036Ch` | STENCIL_FUNC_MASK | Read mask [7:0] | `400E74h[23:16]` |
| `0370h` | STENCIL_OP_FAIL | Stencil op | `400E78h[3:0]` |
| `0374h` | STENCIL_OP_ZFAIL | Stencil op | `400E78h[7:4]` |
| `0378h` | STENCIL_OP_ZPASS | Stencil op | `400E78h[11:8]` |
| `037Ch` | SHADE_MODEL | `1D00h` FLAT, `1D01h` SMOOTH | `400E7Ch` bit 7 |
| `0380h` | LINE_WIDTH | Width in 1/8 pixel, below `200h` (else warning 2) | `400E88h[20:12]` (NV10 keeps 8 bits) |
| `0384h` | POLYGON_OFFSET_FACTOR | float | `400E90h` |
| `0388h` | POLYGON_OFFSET_UNITS | float | `400E94h` |
| `038Ch` | POLYGON_MODE_FRONT | `1B00h` POINT, `1B01h` LINE, `1B02h` FILL | `400E88h[1:0]` = 1, 2, 0 |
| `0390h` | POLYGON_MODE_BACK | Same values | `400E88h[3:2]` |
| `0394h` | DEPTH_RANGE_NEAR | float, in depth units: the view volume's near plane in window Z | `400E98h` |
| `0398h` | DEPTH_RANGE_FAR | float, in depth units: its far plane | `400E9Ch` |
| `039Ch` | CULL_FACE | `0404h` FRONT, `0405h` BACK, `0408h` FRONT_AND_BACK | `400E88h[22:21]` = 1, 2, 3 |
| `03A0h` | FRONT_FACE | `0900h` CW, `0901h` CCW | `400E88h` bit 23 = data bit 0 |
| `03A4h` | NORMALIZE_ENABLE | 0 or 1 | `400F44h` bit 30 |

Comparisons `0200h`–`0207h` are NEVER, LESS, EQUAL, LEQUAL, GREATER, NOTEQUAL,
GEQUAL, ALWAYS. Use `0201h` for LESS and `0207h` for ALWAYS.

| Stencil op | Data | Code |
| --- | --- | --- |
| KEEP | `1E00h` | 1 |
| ZERO | `0000h` | 2 |
| REPLACE | `1E01h` | 3 |
| INCR (saturating) | `1E02h` | 4 |
| DECR (saturating) | `1E03h` | 5 |
| INVERT | `150Ah` | 6 |
| INCR_WRAP | `8507h` | 7 |
| DECR_WRAP | `8508h` | 8 |

| Blend factor | Data | Code |
| --- | --- | --- |
| ZERO | `0000h` | 0 |
| ONE | `0001h` | 1 |
| SRC_COLOR | `0300h` | 2 |
| ONE_MINUS_SRC_COLOR | `0301h` | 3 |
| SRC_ALPHA | `0302h` | 4 |
| ONE_MINUS_SRC_ALPHA | `0303h` | 5 |
| DST_ALPHA | `0304h` | 6 |
| ONE_MINUS_DST_ALPHA | `0305h` | 7 |
| DST_COLOR | `0306h` | 8 |
| ONE_MINUS_DST_COLOR | `0307h` | 9 |
| SRC_ALPHA_SATURATE | `0308h` | `0Ah` |
| CONSTANT_COLOR | `8001h` | `0Ch` |
| ONE_MINUS_CONSTANT_COLOR | `8002h` | `0Dh` |
| CONSTANT_ALPHA | `8003h` | `0Eh` |
| ONE_MINUS_CONSTANT_ALPHA | `8004h` | `0Fh` |

### Material and light enable methods

| Method | Name | Data | Stored in | B/E |
| --- | --- | --- | --- | --- |
| `03A8h`–`03B0h` | MATERIAL_FACTOR R, G, B | float | Light row `2Ah` (`PIPE 6AA0h`), committed on `03B0h` | `56h` W, `96h` ok |
| `03B4h` | MATERIAL_FACTOR A | float | Light scalar SD[11] (`PIPE 78B0h`) | ok |
| `03B8h` | SEPARATE_SPECULAR_ENABLE | 0 or 1 | `MMIO 400E7Ch` bit 5 | W |
| `03BCh` | ENABLED_LIGHTS | Light i mode in bits 2i+1:2i: 0 off, 1 nonpositional, 2 positional, 3 spot (rnndb DIRECTIONAL) | `MMIO 400F40h[15:0]` | W |

Enabled lights must be contiguous from light 0: once a field is 0, all higher
fields must be 0, and bits 31:16 must be 0. Upload the material factors and
the light parameters before enabling lights.

### Texture coordinate, T&L mode and point methods

| Method | Name | Data | MMIO | B/E |
| --- | --- | --- | --- | --- |
| `03C0h`–`03CCh` | TEX_GEN_MODE(0, S/T/R/Q) | Texgen mode | `400F44h` [5:3], [8:6], [11:9], [13:12] | W |
| `03D0h`–`03DCh` | TEX_GEN_MODE(1, S/T/R/Q) | Texgen mode | `400F44h` [19:17], [22:20], [25:23], [27:26] | W |
| `03E0h/03E4h` | TEX_MATRIX_ENABLE(unit) | 0 or 1 | `400F44h` bit 1, bit 15 | W |
| `03E8h` | TL_MODE (rnndb VIEW_MATRIX_ENABLE) | Bits 2:0; others warning 1 | Bit 0 → `400F40h` bit 28 (bypass). Bit 1 → `400F44h` bit 2, bit 2 → `400F44h` bit 16: multiply texture coordinates 0 or 1 by RHW. | W |
| `03ECh` | POINT_SIZE | Size in 1/8 pixel, below `200h` (else warning 2) | `400EA8h` | W |
| `03F0h` | (rnndb UNK03F0) | 0–3 | `400E88h[27:26]`, meaning unknown | W |
| `03F4h` | PROVOKING_VERTEX | 0 last, 1 first | `400E7Ch` bit 0 | W |
| `03F8h` | (envytools old_unk3f8) | 0–3 | `400E88h[31:30]` | W |

| Texgen data | Code | Coordinates | Result |
| --- | --- | --- | --- |
| `0000h` | 0 | S, T, R, Q | Off: use the vertex coordinate |
| `2400h` EYE_LINEAR | 1 | S, T, R, Q | Plane · eye-space position |
| `2401h` OBJECT_LINEAR | 2 | S, T, R, Q | Plane · object-space position |
| `2402h` SPHERE_MAP | 3 | S, T | Sphere map |
| `8511h` NORMAL_MAP | 4 | S, T, R | Eye-space normal |
| `8512h` REFLECTION_MAP | 5 | S, T, R | Reflection vector |
| `855Fh` (GL EMBOSS_MAP_NV) | 6 | S, T, R | Emboss offset |

Other values, and modes not allowed for the coordinate, give warning 1.

`96h:03E8h` = 0 selects full T&L and 3 selects bypass with texture coordinate 0
multiplied by RHW. In T&L mode each enabled unit needs its texture matrix or its
RHW multiply; envytools' model leaves a unit with neither undefined. Mesa and
nouveau write 6 when texturing without a texture matrix. NVIDIA's drivers
set the RHW bit of every enabled unit without a texture matrix: Direct3D
45.23 writes 0, 2 or 6 in T&L mode and 3 in bypass, OpenGL 66.94 and 71.89
always 6.

### Matrix methods

All matrices are 16 floats. Word k is row k / 4, column k mod 4, and
output component r = Σ M[4r + c] × input[c]. Each row commits on its fourth
word. All are **W**.

| Methods | Name | PIPE rows (address) |
| --- | --- | --- |
| `0400h`–`043Ch` | MODELVIEW0 | Transform rows `00h`–`03h` (`6400h`) |
| `0440h`–`047Ch` | MODELVIEW1 | Rows `0Ch`–`0Fh` (`64C0h`); rows `0Ch`/`0Dh` are also the bypass scale and offset |
| `0480h`–`04BCh` | INVERSE_MODELVIEW0 | Rows `04h`–`07h` (`6440h`); rows `04h`–`06h` transform normals |
| `04C0h`–`04FCh` | INVERSE_MODELVIEW1 | Rows `10h`–`13h` (`6500h`) |
| `0500h`–`053Ch` | PROJECTION | Rows `08h`–`0Bh` (`6480h`) |
| `0540h`–`057Ch` | TEX_MATRIX0 | Rows `18h`–`1Bh` (`6580h`) |
| `0580h`–`05BCh` | TEX_MATRIX1 | Rows `20h`–`23h` (`6600h`) |

Load the first three rows of an inverse modelview matrix; rnndb gives it 12
words, but the method space and the PIPE have room for four rows. NVIDIA's
Direct3D driver (45.23, 71.84) writes `96h:04FCh` alone, a small integer such
as `00302003h` rather than a float, before it reprograms the vertex formats.
By the staging rule this commits row `13h`, which envytools' XF model never
reads.

### Plane, fog, material and viewport methods

| Methods | Name | Data | Stored in | B/E |
| --- | --- | --- | --- | --- |
| `0600h`–`063Ch` | TEX_GEN_COEFF(0, S/T/R/Q) | Plane A, B, C, D per coordinate | Transform rows `14h`–`17h` (`PIPE 6540h`) | W |
| `0640h`–`067Ch` | TEX_GEN_COEFF(1, S/T/R/Q) | Plane per coordinate | Rows `1Ch`–`1Fh` (`PIPE 65C0h`) | W |
| `0680h`–`0688h` | FOG_COEFF k0, k1, k2 | floats | Light row `2Bh` (`PIPE 6AB0h`) | W |
| `068Ch`–`0698h` | FOG_PLANE | A, B, C, D | Transform row `38h` (`PIPE 6780h`) | ok |
| `06A0h`–`06B4h` | MATERIAL_SHININESS k0–k5 | floats | SB[1], SC[1], SD[2], SA[2], SC[2], SC[3] | ok |
| `06C4h`–`06CCh` | LIGHT_MODEL_AMBIENT R, G, B | floats | Light row `29h` (`PIPE 6A90h`) | ok |
| `06E8h`–`06F4h` | VIEWPORT_TRANSLATE X, Y, Z, W | floats | Transform row `39h` (`PIPE 6790h`) | W |
| `06F8h`–`0700h` | POINT_PARAMETER 0–2 | floats | Light row `2Dh` (`PIPE 6AD0h`) | W |
| `0704h`–`070Ch` | POINT_PARAMETER 3–5 | floats | Light row `2Eh` (`PIPE 6AE0h`) | W |
| `0710h` | POINT_PARAMETER 6 | float | SB[2] (`PIPE 7020h`) | W |
| `0714h` | POINT_PARAMETER 7 | float | SD[1] (`PIPE 7810h`) | W |
| `0718h`–`0724h` | LIGHT_EYE_POSITION X, Y, Z, W | floats | Transform row `34h` (`PIPE 6740h`) | W |

Methods `96h:0728h`–`07FCh` have no hardware state in the envytools lists.
NVIDIA's driver treats `96h:072Ch`–`0734h` as software methods: its interrupt
handler writes the three words to light row `28h` (`PIPE 6A80h`–`6A88h`), the
eye vector used for infinite-viewer specular
([PGRAPH software methods](nvidia-nv15-pgraph.md)).

### Lights

Light `i` (0–7) uses methods `96h:0800h + 80h*i` to `087Ch + 80h*i`. Triples are
three floats committed on the third word. Set a light's parameters before
enabling it at `96h:03BCh`.

| Relative offset | Name | PIPE storage | B/E |
| --- | --- | --- | --- |
| `00h`–`08h` | AMBIENT R, G, B | Light row 5i (`PIPE 6800h + 50h*i`) | ok |
| `0Ch`–`14h` | DIFFUSE R, G, B | Row 5i + 1 (`6810h + 50h*i`) | ok |
| `18h`–`20h` | SPECULAR R, G, B | Row 5i + 2 (`6820h + 50h*i`) | ok |
| `24h` | LOCAL_RANGE | SB[3 + i] (`7030h + 10h*i`) | W |
| `28h`–`30h` | HALF_VECTOR X, Y, Z | Row 5i + 3 (`6830h + 50h*i`) | W |
| `34h`–`3Ch` | DIRECTION X, Y, Z | Row 5i + 4 (`6840h + 50h*i`) | W |
| `40h` | SPOT_CUTOFF 0 | SB[11 + i] (`70B0h + 10h*i`) | W |
| `44h` | SPOT_CUTOFF 1 | SC[4 + i] (`7440h + 10h*i`) | W |
| `48h` | SPOT_CUTOFF 2 | SD[3 + i] (`7830h + 10h*i`) | W |
| `4Ch`–`58h` | SPOT_CUTOFF 3–6 (spot direction) | Transform row `2Ch + i` (`66C0h + 10h*i`), committed on `58h` | W |
| `5Ch`–`64h` | POSITION X, Y, Z | Transform row `24h + i` (`6640h + 10h*i`), committed on `64h` | W |
| `68h`–`70h` | ATTENUATION constant, linear, quadratic | Row 5i + 3, the same storage as HALF_VECTOR | W |

Position is staged until the Z write; its fourth PIPE word takes whatever the
staging register last held, and XF ignores it. A light uses either the half
vector (nonpositional) or the attenuation (positional), so they can share
storage. The ambient, diffuse and specular colors are the light color already
multiplied by the material color; the [lighting equations](#lighting-equations)
show how LT uses them.

Diffuse lighting transforms the normal with the upper 3×3 of inverse modelview 0
and optionally normalizes it. A nonpositional light uses its programmed
direction. A positional light uses `L = light_position - eye_position`,
`d = length(L)` and a unit direction, and is rejected when
`d*range_scale + local_range < 0` (range scale at `PIPE 6C10h`, −1.0 after
nouveau's initialization). Attenuation is `k0 + k1*d + k2*d*d`, or its
reciprocal when `96h:0294h` bit 2 is clear. Diffuse is
`max(dot(N,Lunit),0) * light_diffuse * attenuation`. Add scene and per-light
ambient. Vertex color can supply emission, ambient and diffuse per `96h:0298h` bits
0, 1 and 2. Clamp the result before pixel interpolation.

### Immediate vertex methods

All are ok inside a primitive except `96h:0CF0h` and `96h:0CF4h`.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0C00h`–`0C08h` | VERTEX_POS_3F | X, Y, Z floats | Sets W = 1; the Z write submits a vertex. |
| `0C10h/0C14h` | VERTEX_POS_3S | X [15:0], Y [31:16]; Z [15:0] signed | Untested by envytools; the emulation sets W = 1 and submits on the Z write, as `0C00h`. |
| `0C18h`–`0C24h` | VERTEX_POS_4F | X, Y, Z, W floats | The W write submits a vertex. |
| `0C28h/0C2Ch` | VERTEX_POS_4S | X, Y; Z, W signed shorts | Untested by envytools; the emulation submits on the Z/W write. |
| `0C30h`–`0C38h` | VERTEX_NOR_3F | X, Y, Z floats | Normal |
| `0C40h/0C44h` | VERTEX_NOR_3S | X [15:0], Y [31:16]; Z [15:0] | Normalized signed shorts: (2v + 1) / 65535 with the mantissa truncated; −32768 and 32767 are −1 and 1 |
| `0C50h`–`0C5Ch` | VERTEX_COL_4F | R, G, B, A floats | Primary color |
| `0C60h`–`0C68h` | VERTEX_COL_3F | R, G, B floats | Primary color |
| `0C6Ch` | VERTEX_COL_4UB | R [7:0], G [15:8], B [23:16], A [31:24] | Primary color, each byte / 255 |
| `0C70h`–`0C7Ch` | VERTEX_COL2_4F | R, G, B, A floats | Secondary color (absent from rnndb) |
| `0C80h`–`0C88h` | VERTEX_COL2_3F | R, G, B floats | Secondary color |
| `0C8Ch` | VERTEX_COL2_4UB | Bytes as `0C6Ch` | Secondary color; the A byte overwrites the fog value |
| `0C90h/0C94h` | VERTEX_TX0_2F | S, T floats | Texture 0 |
| `0C98h` | VERTEX_TX0_2S | S [15:0], T [31:16] signed | R = 0, Q = 1. Shorts convert exactly, but −32768 gives −0.0 on NV10. |
| `0CA0h`–`0CACh` | VERTEX_TX0_4F | S, T, R, Q floats | Texture 0 |
| `0CB0h/0CB4h` | VERTEX_TX0_4S | S, T; R, Q signed shorts | Texture 0 |
| `0CB8h`–`0CDCh` | VERTEX_TX1_* | Same layout as unit 0, from `0CB8h` | Texture 1 |
| `0CE0h` | VERTEX_FOG_1F | float | Fog value (stored as the secondary color's alpha) |
| `0CE4h` | VERTEX_WGH_1F | float | Vertex weight |
| `0CECh` | EDGEFLAG | Bit 0 | Edge flag for the following vertices: LINE and POINT polygon modes draw the edge from a vertex with it set, and that vertex |
| `0CF0h` | VTXBUF_VALIDATE | 0 | No state change; Mesa writes it before each batch. **W** |
| `0CF4h` | (envytools unkcf4) | ? | No state change seen. **W** |
| `0CF8h` | XF_NOP | any | Copied to the PIPE staging words (`PIPE 4478h/447Ch`) |
| `0CFCh` | XF_SYNC | any | Same as `0CF8h` |

For the primary color and both texture units, writing the first or second
component of a float method also sets the third component to 0 and the fourth
to 1.0, and writing the first sets the second to 0 except on NV10. Short
texture coordinates are integers converted to float, not normalized.

### Vertex array and draw methods

| Method | Name | Data | Effect | B/E |
| --- | --- | --- | --- | --- |
| `0D00h + 8a` | VTXBUF_OFFSET(a) | Byte offset in the vertex DMA; bits 1:0 and 31:28 must be 0 | `PIPE 0000h + 8a`; clears vertex state bits 12:8 | ok |
| `0D04h + 8a` | VTXBUF_FMT(a) | Format word ([Vertex formats](#vertex-formats-and-strides)) | `PIPE 0004h + 8a` | `56h` W, `96h` ok |
| `0D40h` | COLOR_LOGIC_OP_ENABLE | 0 or 1 (`96h` only) | `MMIO 400E80h` bit 16 | W |
| `0D44h` | COLOR_LOGIC_OP_OP | `1500h`–`150Fh` (`96h` only) | `MMIO 400E80h[15:12]` = low nibble | W |
| `0DFCh` | VERTEX_BEGIN_END | 0–`0Ah` | Opens or closes a primitive | W if nonzero |
| `0E00h`–`0FFCh` | VTXBUF_ELEMENT_U16 | [15:0] index i0, [31:16] index i1 | Fetches and submits i0, then i1 | ok |
| `10FCh` | BEGIN_END | 0–`0Ah` | Same command as `0DFCh` | W if nonzero |
| `1100h`–`11FCh` | VTXBUF_ELEMENT_U32 | 32-bit index | Fetches and submits one vertex | ok |
| `13FCh` | VTXBUF_BEGIN_END | 0–`0Ah` | Same command as `0DFCh` | W if nonzero |
| `1400h`–`15FCh` | VTXBUF_BATCH | [15:0] first index, [31:24] count − 1 | Fetches and submits first .. first + count − 1 | ok |
| `17FCh` | BEGIN_END | 0–`0Ah` | Same command as `0DFCh` | W if nonzero |
| `1800h`–`1FFCh` | VTXBUF_DATA | Inline vertex words | One vertex per complete group | ok |

The four BEGIN_END methods are one command (envytools tests them as one).
Mesa pairs each with its data range; NVIDIA's drivers do not: Direct3D 45.23
opens with `13FCh` and sends `0E00h`/`1100h` indices, OpenGL sends `1800h`
data after `0DFCh`, and Direct3D 71.84 closes a `17FCh` primitive with
`0DFCh`. The data ranges let a driver send long
non-incrementing method bursts: 128 words at `96h:0E00h`, 64 at `96h:1100h`,
128 at `96h:1400h`, 512 at `96h:1800h`. Methods `96h:0D48h`–`0DF8h`,
`96h:1000h`–`10F8h`, `96h:1200h`–`13F8h` and `96h:1600h`–`17F8h` are not
defined.

```text
 driver                         Celsius                       vertex DMA (018Ch)
 ------                         -------                       ------------------
 0DFCh, 13FCh or 17FCh = p ---> begin primitive type p
 0E00h = i1<<16 | i0 ---------> fetch vertices i0, i1 ---+
 1100h = i -------------------> fetch vertex i ----------+
 1400h = (n-1)<<24 | first ---> fetch first..first+n-1 --+--> attribute a of i
                                                              at offset + i*stride
 1800h = packed words --------> vertex from inline data
                                assemble, transform, rasterize
 same BEGIN method = 0 -------> end: close a line loop,
                                drop an incomplete primitive
```

`96h:0E00h` carries two 16-bit indices, low half first. A first indexed
triangle is `96h:0DFCh=5`, `96h:0E00h=00010000h`, `96h:1100h=2`,
`96h:0DFCh=0`. A contiguous array is `96h:13FCh=5`, `96h:1400h=02000000h`
(first 0, count minus one 2), `96h:13FCh=0`.

envytools leaves the data methods untested. The emulation takes data sent
outside a primitive, without a vertex DMA object, with a vertex format the
class lacks, past the DMA object, or (inline) without a layout the stream can
carry, and draws nothing for it. NVIDIA's drivers set the arrays up first.

## Formats and arithmetic

### Vertex formats and strides

```text
 VTXBUF_FMT (0D04h + 8a)
 31   25 24  23     16 15        10 9  8 7      4 3      0
+-------+---+---------+------------+----+--------+--------+
| zero  | H |  zero   | stride / 4 |zero| count  | type   |
+-------+---+---------+------------+----+--------+--------+
```

| Field | Meaning |
| --- | --- |
| Type [3:0] | 0 packed color, bytes B, G, R, A in memory (D3D color); 1 signed normalized 16-bit; 2 IEEE 32-bit float; 4 packed color, bytes R, G, B, A in memory (GL unsigned bytes). Colors (attributes 1, 2) accept 0, 2, 4; the others accept 1 and 2. |
| Count [7:4] | Components; 0 disables the array. Position 2–4, colors 0, 3, 4, textures 0–4, normal 0 or 3, weight and fog 0 or 1. A packed color is one DWORD for 3 or 4 components. |
| Stride [15:10] | Byte stride / 4, so the stride is a multiple of 4 up to 252 (bits 15:8 read as the byte stride). |
| H [24] | HOMOGENEOUS, position only: required with 4 position components, invalid with 2. Copied into all eight formats. |

Vertex `i` reads attribute `a` at `offset + i*stride` through the vertex DMA
object. A paged nonlocal object needs a translation per page for an attribute
that crosses a page. Its vertex offsets already include the initial page
adjustment, so do not add it twice. Disable an unused attribute with type 2
and count 0 (`00000002h`); 0 is accepted only for the color attributes. Mesa
writes `00000002h` for every unused slot. NVIDIA's drivers write count 0
with type 2, or type 0 for a color, sometimes with a stride (`00000802h`).

Example, a 16-byte vertex with float XYZ and packed bytes R, G, B, A:
`96h:0D00h = base`, `96h:0D04h = 00001032h`, `96h:0D08h = base + 12`,
`96h:0D0Ch = 00001044h`, and the format methods of the unused attributes 2–7,
`96h:0D14h`, `0D1Ch`, `0D24h`, `0D2Ch`, `0D34h` and `0D3Ch`, = `00000002h`.

Inline data at `96h:1800h` serializes the enabled attributes in descending number,
fog through position: one DWORD per packed color, two normalized shorts per
DWORD (low half first) and one DWORD per float. The vertex submits when its
last word arrives. The PIPE keeps a fixed-up form of each format: float types
read back as 6, short types as 5, and color types 0 and 4 unchanged.

### Texture formats and layouts

| Code | rnndb name | Texel | Layout |
| --- | --- | --- | --- |
| `00h` | L8 | 8-bit luminance (Y8) | swizzled |
| `01h` | I8 | 8-bit intensity: the byte as color and alpha. The 5.32 GL ICD gives it GL_ALPHA and GL_INTENSITY textures, Mesa A8 and I8 | swizzled |
| `02h` | A1R5G5B5 | 16 bits | swizzled |
| `03h` | — (X1R5G5B5 in Bochs) | 16 bits | swizzled |
| `04h` | A4R4G4B4 | 16 bits | swizzled |
| `05h` | R5G6B5 | 16 bits | swizzled |
| `06h` | A8R8G8B8 | 32 bits | swizzled |
| `07h` | X8R8G8B8 | 32 bits | swizzled |
| `08h`–`0Ah` | — | accepted, unknown | |
| `0Bh` | INDEX8 | 8-bit palette index | swizzled |
| `0Ch` | DXT1 | 4×4 blocks, 8 bytes | blocks |
| `0Dh` | — | invalid | |
| `0Eh` | DXT3 | 4×4 blocks, 16 bytes | blocks |
| `0Fh` | DXT5 | 4×4 blocks, 16 bytes | blocks |
| `10h` | A1R5G5B5_RECT | 16 bits | pitched |
| `11h` | R5G6B5_RECT | 16 bits | pitched |
| `12h` | A8R8G8B8_RECT | 32 bits | pitched |
| `13h` | I8_RECT | 8 bits, as `01h` | pitched |
| `14h`–`18h` | — | accepted, unknown | |

The format field holds the code shifted left by 7: nouveau writes `280h` for
RGB565, `300h` for A8R8G8B8, `80h` for an 8-bit alpha texture as I8, and
`880h`, `900h`, `980h` for the rectangle versions.

Swizzled (power-of-two) textures use compact Morton indexing: the bits of X and
Y interleave, X in the even bit, while both axes still have bits, then the
longer axis appends its remaining bits. The byte address is offset + index ×
bytes per texel. The [2D chapter](nvidia-nv15-2d.md) shows a 4×2 example and
the classes that write this layout.

```text
 4x2 texture        x=0  x=1  x=2  x=3
             y=0     0    1    4    5     index bit 0 = x0, bit 1 = y0,
             y=1     2    3    6    7     bit 2 = x1
```

Swizzled mip levels are consecutive, each dimension shrinking to 1. Level 0 is
at the texture offset. A rectangle texture uses TEX_NPOT_PITCH and
TEX_NPOT_SIZE instead, addressed as offset + y × pitch + x × bytes, and takes
unnormalized texel coordinates (Mesa's rectangle path and nouveau's
compositing pass texel coordinates). Normalized and rectangular coordinates are
different driver paths. Cube maps store six faces with the same size; Bochs
places the faces one after another, each with its stored chain (TEX_FORMAT's
level count, not MAX_LOD's) at 128-byte alignment, in OpenGL's and Direct3D's
order +X, −X, +Y, −Y, +Z, −Z. The 5.32 GL ICD sets TEX_FORMAT bit 2 for
GL_TEXTURE_CUBE_MAP. A cube unit reads (S, T, R) after its matrix as the
direction, not divided by Q, and picks the face as OpenGL does. INDEX8 texels index a 256-entry palette of 32-bit A8R8G8B8 entries
at TEX_PALETTE bits 31:6, in DMA A, or in DMA B with bit 0 set (Bochs model).
`nvSetCelsiusTexturePalette` writes the palette's offset with its DMA in the
low bits, and the 5.32 GL ICD the offset with bit 0 clear for DMA A. Each draw
reads the palette. The Direct3D driver sends an INDEX8 texture's colour key as
the keyed index's palette entry (`nvCalculateColorKey`), so the texels' palette
colours, not their indices, are compared with it (gfx3d's `key_color`).

| Wrap | Value |
| --- | --- |
| REPEAT | 1 |
| MIRRORED_REPEAT | 2 |
| CLAMP_TO_EDGE | 3 |
| CLAMP_TO_BORDER | 4 |
| CLAMP (OpenGL GL_CLAMP) | 5 |

Mesa's `nv10_state_tex.c` sends each GL wrap mode as its value here; no
NVIDIA driver was seen sending 4 or 5. Both clamp the coordinate to the map,
and both are drawn as CLAMP_TO_EDGE: what the border colour is, which
CLAMP_TO_BORDER samples outside the map and GL_CLAMP blends at its edges when
filtering linearly, is not known (no border colour method or register is
known on the NV10 family).

The filter values are the OpenGL filters of the same names: minify 3 and 4 use
one mipmap level, 5 and 6 blend two, and 2, 4 and 6 filter bilinearly within a
level. MIN_LOD, MAX_LOD, the level count and the LOD bias limit level
selection; how they combine is an open check.

### Combiner arithmetic

The combiners follow the OpenGL NV_register_combiners model. Register values
are signed, in [−1, 1]. Texture registers hold the filtered texel; spare0's
alpha starts as texture 0's alpha; the fog register holds the fog color in RGB
and the fog factor in alpha (1 without fog).

| Mapping | Code | Function of input e |
| --- | --- | --- |
| UNSIGNED_IDENTITY | 0 | max(0, e) |
| UNSIGNED_INVERT | 1 | 1 − min(max(e, 0), 1) |
| EXPAND_NORMAL | 2 | 2·max(0, e) − 1 |
| EXPAND_NEGATE | 3 | 1 − 2·max(0, e) |
| HALF_BIAS_NORMAL | 4 | max(0, e) − 0.5 |
| HALF_BIAS_NEGATE | 5 | 0.5 − max(0, e) |
| SIGNED_IDENTITY | 6 | e |
| SIGNED_NEGATE | 7 | −e |

General stage s, RGB part (alpha part alike, without dot products):

```text
 AB  = A * B             or dot3(A, B) replicated to R, G, B (bit 13)
 CD  = C * D             or dot3(C, D) replicated (bit 12)
 SUM = AB + CD           or, with mux (bit 14): spare0.a < 0.5 ? AB : CD
 out = clamp((x + bias) * scale, -1, 1)     for x in AB, CD, SUM
 write each out to its register (0 discards); RGB writes keep alpha
```

Stage 1 sees the registers stage 0 wrote. The number of stages comes from
`96h:0284h` bits 29:28. A constant one is register 0 with mapping 1 (input byte
`20h`), as nouveau writes. The final combiner reads the registers after the
last stage:

```text
 reg Eh = max(spare0, 0) + max(secondary, 0), clamped to 1 if RC_FINAL1 bit 7
 reg Fh = map(input E) * map(input F)
 RGB    = min(A*B + (1 - A)*C + D, 1)
 alpha  = G (alpha or blue component)
```

The OpenGL default final combiner is A = fog alpha, B = spare0 + secondary,
C = fog RGB, D = 0, G = spare0 alpha, which gives the standard color sum and
fog. Mesa builds A = fog alpha (or one), B = spare0 or primary color, C = fog
RGB (or one), D = E × F with F = secondary color when lighting or color sum is
on. nouveau's compositing passes spare0 with `96h:0288h = 300C0000h` and
`96h:028Ch = 00001C80h`.

### Blending and logic op

With blending enabled the color written is `src × Fs ⊕ dst × Fd`, where ⊕ is
the equation in `MMIO 400E80h[2:0]`: ADD, SUBTRACT (src − dst), REVERSE_SUBTRACT
(dst − src), or MIN/MAX, which ignore the factors. BLEND_EQUATION stores only
those five; codes 5 and 6 come only from a register write, and Kelvin's
BLEND_EQUATION stores FUNC_REVERSE_SUBTRACT_SIGNED (`F005h`) and FUNC_ADD_SIGNED
(`F006h`) as 5 and 6 ([Kelvin method tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_kelvin.cc)). The factors follow the
OpenGL definitions; SRC_ALPHA_SATURATE is min(As, 1 − Ad), and the CONSTANT
factors use BLEND_COLOR. On class `96h`, `96h:0D40h/0D44h` enable one of the 16
OpenGL logic operations (`1500h` CLEAR to `150Fh` SET) on the color bits.
Mesa requires class `96h` or later for logic op.

The logic op replaces the blend, as OpenGL orders them: Mesa's
`nv10_emit_blend_equation` keeps BLEND_FUNC_ENABLE at GL's blend enable while
`nv10_emit_logic_opcode` turns the logic op on, so GL's rule that a logic op
skips blending is the chip's. The result goes through COLOR_MASK like any
color. GL's nibble names the result for each source and destination bit:
bit `3 − (2s + d)`, so AND is 1, COPY 3 and NOOP 5.

### Depth, stencil and alpha tests

- Alpha test: pass when fragment alpha (8 bits) FUNC ALPHA_REF.
- Stencil: pass when (STENCIL_REF & read mask) FUNC (stored & read mask). The
  fail, depth-fail and pass operations update the stored byte under the write
  mask. INCR and DECR saturate at 255 and 0; the WRAP forms wrap.
- Depth: pass when window Z FUNC stored Z. A passing fragment writes Z when
  DEPTH_WRITE_ENABLE is set. With DEPTH_TEST_ENABLE clear, the zeta surface is
  neither tested nor written.
- Z16 stores depth in 16 bits. Z24S8 stores depth in bits 31:8 and stencil in
  bits 7:0. On NV15 the zeta pixel follows the color format (see `96h:0208h`).
- W buffer (`0290h` bit 16, CONFIG_A bit 23, the bit the legacy CONTROL's bit 23
  sets): the depth is 1/win.w, not window Z, in unsigned fixed point over the
  zeta's range, held to 1, as on the TNT
  ([NV4 chapter](nvidia-nv4.md#direct3d)). 30.82's Direct3D sets it for
  D3DZB_USEW; where it sets the W range was not found. The stored word is not
  documented; the `*-wbuffer-s*` class cases log it.

For example, write mask `F0h`, read mask `0Fh` and masked EQUAL against
reference `4Dh` separate the pass, depth-fail and stencil-fail cases.

### Transform and window math

The XF model below comes from envytools' hardware-tested model of the NV10
family. `p` is the position, `n` the normal, `w` the weight, `t0/t1` the texture
coordinates; rows are transform rows ([PIPE map](#transform-and-lighting-rows)).

```text
 full T&L (03E8h bit 0 = 0)
   E0 = M0 . p   (rows 00h-03h)          E1 = M1 . p   (rows 0Ch-0Fh)
   unweighted:  eye = E0,                clip = P . p   (rows 08h-0Bh)
   weighted:    eye.xyz = w*E0 + (k - w)*E1, eye.w = E0.w,  clip = P . eye
                (k = row 3Ah, per component; 1.0 after nouveau's and the RM's
                 initialization)
   rhw     = 1 / clip.w
   win.xyz = clip.xyz * rhw + T.xyz      (T = viewport translation, row 39h)
   win.w   = rhw
   normal  = N0 . n (rows 04h-06h), or w*(N0 . n) + (k - w)*(N1 . n),
             then divided by its length if 03A4h = 1
 bypass (03E8h bit 0 = 1)
   win.xyz = p.xyz * S.xyz + O.xyz       (S = row 0Ch, O = row 0Dh, or 0Eh
                                          with 400F40h bit 29)
   win.w   = p.w * S.w
```

The eye-space position feeds lighting, fog, point size and texgen. NVIDIA's
Direct3D driver writes `0328h` = 1 for D3DRS_VERTEXBLEND other than DISABLE and
0WEIGHTS when no vertex shader runs (`nvSetCelsiusMiscState`), and modelview 1
as World1 × View in `0440h` with its inverse in `04C0h`
(`nvSetCelsiusTransform`); its resource manager writes row `3Ah` (`PIPE 67A0h`)
as 1.0 four times (`_nvHalGrInitCelsius_NV10`).

In both modes window X and Y are biased by −2048: pixel x = win.x + 2048 and
pixel y = win.y + 2048. Mesa subtracts 2048 from the viewport translation and
nouveau's compositing writes `VIEWPORT_TRANSLATE = (-2048, -2048, 0, 0)` with an
identity projection, so vertex (x, y) lands on pixel (x, y); Bochs models the
same offset. Matrix words use four coefficients per row. With `projection` as
the `96h:0500h–053Ch` matrix and `C = projection * [x,y,z,w]`, the window
transform is:

```text
 RHW = 1 / C.w
 X   = C.x * RHW + viewport_x + 2048
 Y   = C.y * RHW + viewport_y + 2048
 Z   = (C.z * RHW + viewport_z) / depth_max
 depth_max = 65535 for Z16 or 16777215 for Z24
```

The Z line gives window Z as a fraction of the depth range. Drivers produce Z
in depth units: Mesa folds the depth scale into the projection matrix and
writes DEPTH_RANGE 0 and 16777216.0 (2^24) for Z24, nouveau 0 and 65536.0.
Nothing whose window Z lies outside DEPTH_RANGE is drawn, in T&L and bypass:
the projection folds the viewport in, so DEPTH_RANGE is the only near and far
plane the chip has. NVIDIA's Direct3D driver (`nvSetCelsiusTransform`) writes
the viewport's MinZ and MaxZ times the Z scale in T&L, and 0 and the Z scale in
bypass or when MinZ equals MaxZ. XF truncates window X and Y toward zero to a
multiple of 1/16 and returns 0 for |value| < 1/16. The hardware defines finite-value conversion and fixed-point
behaviour that plain floating point does not reproduce. In bypass XF applies
only the row `0Ch` scale and row `0Dh` offset (`0Eh` with `MMIO 400F40h`
bit 29) to the submitted screen X/Y, depth and RHW. NVIDIA's Direct3D driver (`nvSetCelsiusTransform`, XP 29.57; the
same words traced from XP 71.89 under Need for Speed) writes `0440h` = (1, 1,
Z scale, 1) and `0450h` = (−2047.53125, −2047.53125, 0, 0), so a vertex lands
0.46875 pixel right of and below its submitted position; with Z off the Z scale
is 0. For a flipped Z24 buffer `0440h.z` is −0.5 × the Z scale and `0450h.z`
the Z scale; with 2x antialiasing X and Y scale by the amplifier and the offset
is −(0.5 / amplifier + 2047.03125) plus the application's offset. Perspective
interpolation of an attribute `a` uses
`sum(lambda*a*RHW) / sum(lambda*RHW)`.

Texture coordinates, per unit u with TEX_ENABLE bit 30 set:

1. Texgen replaces coordinate j (S, T, R, Q) by mode: EYE_LINEAR
   `dot4(eye, plane)`, OBJECT_LINEAR `dot4(p, plane)` with the plane in row
   `14h + 8u + j`; NORMAL_MAP the eye normal; REFLECTION_MAP
   `r = u - 2n(n.u)` with u the unit vector from the eye to the vertex;
   SPHERE_MAP `0.5 + r / (2*length(r + (0,0,1)))` for S and T. The sphere and
   reflection maps use rows `35h`–`37h` as constants (nouveau initializes them
   to (2,2,2,2), (0,0,1,0) and (0.5,0.5,0,0), which give the OpenGL formulas).
2. With TEX_MATRIX_ENABLE the result is multiplied by rows `18h + 8u`–`1Bh + 8u`.
3. With the unit's RHW bit in `96h:03E8h` the coordinates are multiplied by RHW.

In bypass, coordinates pass through, multiplied by `win.w` when the unit's RHW
bit is set. The eye vector for local-viewer lighting, radial fog and the sphere
map is `V = eye_position - eye / eye.w` with the eye position in row `34h`
(`96h:0718h`).

### Lighting equations

LT runs when `96h:0314h` = 1 and T&L mode is on. `c0` and `c1` are the
vertex's primary and secondary colors, mode bits come from `96h:0294h` and
`96h:0298h`.

```text
 base0 = (0298h bit 1) ? c0 * scene_ambient + material_factor
                       : scene_ambient + ((0298h bit 0) ? c0 : 0)
 base1 = light row 2Ch (0 after nouveau's and the RM's initialization)
 for each enabled light i:
   nonpositional: L = direction_i (row 5i+4), att = 1
   positional:    v = position_i - eye/eye.w, d = length(v), L = v / d
                  a = k0 + k1*d + k2*d*d   (row 5i+3)
                  att = (0294h bit 2) ? a : 1 / a
                  att = 0 if d * SA[1] + local_range_i < 0
   spot:          as positional, then att *= power(min(L.D + w, 1), K)
                  D, w = 084Ch-0858h (row 2Ch+i), K = 0840h-0848h
   base0 += att * ambient_i          (* c0 if 0298h bit 1)
   base0 += att * max(N.L, 0) * diffuse_i   (* c0 if 0298h bit 2)
   spec   = att * s * specular_i     (* c1 if 0294h bit 0, else c0, if 0298h bit 3)
   add spec to base1 if 0294h bit 1, else to base0; spec = 0 if N.L < 0
 alpha = (0298h bit 2) ? c0.alpha : material alpha (03B4h)
```

`power(x, k)` is LT's power curve on three words, `(x + k0) / (x*k1 + k2)`,
0 if `x + k0 < 0`.
`scene_ambient` is `96h:06C4h`–`06CCh` and `material_factor` is
`96h:03A8h`–`03B0h`.
Mesa writes the scene ambient as the material's base color and the per-light
colors as light × material products, so the hardware never multiplies by the
material itself.

The specular term s approximates the power function with the six shininess
coefficients:

```text
 nonpositional light, no local viewer (0294h bit 16 clear):
   x = N . H_i (half vector 0828h)
   s = power(x, k0..k2) = (x + k0) / (x*k1 + k2),  0 if x + k0 < 0
 otherwise:
   H = V' + L, V' = unit eye vector (local viewer) or light row 28h
   h = |H|^2,  x = max(N . H, 0)
   s = (x*x + k3*h) / (x*x*k4 + h*k5),  numerator below 0 gives 0
 k0..k5 = 06A0h..06B4h (SB[1], SC[1], SD[2], SA[2], SC[2], SC[3])
```

LT's reciprocal and reciprocal square root give +inf for 0, and its products
give 0 when a factor is 0, also against infinity. NVIDIA's Direct3D driver
(`nvSetCelsiusLights`, XP 29.57) writes `0294h` = 2, plus `10000h` for
D3DRS_LOCALVIEWER, when lit with D3DRS_SPECULARENABLE and 0 without; unlit, 3
with specular and 0 without; and `03B8h` = specular enable.
`nvCelsiusSetSpecularParams` writes `06A0h`–`06A8h` = (a, b, a + 1 − b) from a
table of the material power and `06ACh`–`06B4h` the same for half the power.
Mesa derives the six coefficients from the OpenGL shininess by interpolating a
table, and the seven spot coefficients from the spot exponent and cutoff; the
envytools model leaves the spot cone unimplemented. NVIDIA's Direct3D driver
(`nvLightSetLight`, `nvSetCelsiusLights`, XP 29.57) gives a spot light mode 3,
its range, position and attenuation as a point light's, `0840h`–`0848h` =
(a, b, a + 1 − b) from the power table for the falloff, `084Ch`–`0854h` = the
negated, normalized eye-space direction times s = 1 / (cos(θ/2) − cos(φ/2)),
and `0858h` = −s·cos(φ/2), with 0.999·cos(θ/2) for a cos(φ/2) not below
cos(θ/2). With L the unit
vector from the vertex to the light, t = L · `084Ch` + `0858h` is then 1 at the
inner cone and 0 at the outer. Mesa (`nv10_get_spot_coeff`) sends the same t,
1 on the axis and 0 at the cutoff: `084Ch`–`0854h` = −c × the axis and
`0858h` = 1 − c, c = max(0.9 + 0.278e, 1 / (1 − cos cutoff)), with
`0840h`–`0848h` fitted to the exponent e and c in the specular slots' pattern.
Both encodings fit the power curve on t: under it Mesa's words follow
cos^e (cos α = 0.99, 90° cutoff: e = 8 gives 0.934 against 0.923, e = 128
0.292 against 0.276).
NVIDIA's (a, b, a + 1 − b) gives exactly 1 at t = 1 and can fail past it, so
t is held at 1, which gives Direct3D's 1 inside the inner cone; no measurement
confirms the hold.
Without lighting, c1 passes
through only when `96h:0294h` bits 0 and 1 are both set; otherwise it is light row
`2Ch`; bypass passes it on. Lit colors convert to bytes: negative gives 0,
1.0 or more, infinity and LT's NaN give 255, otherwise round(x × 255). LT arithmetic uses floats with a 13-bit fraction.

### Fog equations

XF computes a per-vertex fog value v from FOG_COORD (`96h:02A0h`) and FOG_COEFF
k0, k1, k2 (`96h:0680h`–`0688h`):

| FOG_COORD | (f0, f1, f2) | Source |
| --- | --- | --- |
| 0 | (c, F, F²) | F = vertex fog (`0CE0h`), c = transform row `36h` Z (1.0 after nouveau's initialization) |
| 1 | (1, d, d²) | d = radial distance from the eye position |
| 2 | (c, q, q²) | q = dot4(eye / eye.w, fog plane `068Ch`) |
| 3 | (c, \|q\|, q²) | absolute plane distance |

```text
 T&L:    v = k0*f0 + k1*f1 + k2*f2
 bypass: v = k0*s + b,  s = vertex fog (sources 0, 3), Z (1) or 1/RHW (2),
         b = sum of light row 28h (sources 0, 3) or row 29h (sources 1, 2)
```

The rasterizer interpolates v and the fog mode turns it into the fog factor in
combiner register 3's alpha: linear `2601h` v − 1, exponential `0800h/0802h`
2^(16·(v − 1.5)), squared exponential `0801h/0803h` 2^(−32·(v − 1.5)²). Both
drivers' constants make these Direct3D's and GL's (end − d)/(end − start),
e^(−density·d) and e^(−(density·d)²):

| Driver | Mode | Words |
| --- | --- | --- |
| Mesa (`get_fog_coeff`, nv10_state_tnl.c) | linear | k0 = 2 + start/(end − start), k1 = −1/(end − start) |
| | EXP, EXP2 | k0 = 1.5; k1 = −0.09·density, −0.21·density |
| NVIDIA Direct3D (`nvCelsiusSetFogMode`), T&L | any | `0680h` = (bias, k, 0); source 1 with range fog, else 2 with plane `068Ch` = (0, 0, 1, 0) |
| NVIDIA Direct3D, bypass | any | `0680h` = (k, k, k), `06C4h` = (bias, 0, 0); source 1 (Z) or 2 (W) |
| | linear | k = −1/(end − start), bias = end/(end − start) + 1 |
| | EXP, EXP2 | bias 1.5; k = −0.090168074·density, −density/(2·√5.5452) |
| | vertex fog | `0680h` = (1, 1, 1), source 0, row `28h` = (0, 0, 1) through `072Ch` |

With W buffering the bypass k is also scaled by 1/Zscale × far. Put fog into
the final combiner once.

### Points and lines

POINT_SIZE and LINE_WIDTH are in 1/8 pixel (Mesa writes size × 8; nouveau and
Mesa initialize both to 8). LINE_WIDTH keeps nine bits from NV15 on and eight on
NV10, whose RASTER still takes nine by MMIO (envytools' MthdCelsiusLineWidth).
nvclass's `56-line-width-110` and `96-line-width-110` draw 110h eighths 34
pixels wide on NV15 and 2 on NV10, and as wide again after a second channel
made the RM save RASTER and load it back. With point parameters enabled (`96h:0318h`), T&L
computes a per-vertex size (envytools' LT model; bypass keeps POINT_SIZE):

```text
 s = clamp(1/sqrt(P0 + P1*d + P2*d*d) + P6, 0, 1) * P3 + (row 2Ch.x + P7)
 d = eye distance;  P0-P2 = 06F8h-0700h, P3 = 0704h, P6 = 0710h, P7 = 0714h
```

A negative clamp term gives 0 and NaN 1; LT's reciprocal square root of 0 or
less is +inf. The size reaches the rasteriser in the nine bits of eighths that
POINT_SIZE uses. NVIDIA's Direct3D driver
(`nvSetCelsiusMiscState`, XP 29.57) writes D3D's point scale this way:
`06F8h`–`0700h` = (A, B, C) × (range / (size × height))², `0704h`–`070Ch` =
range three times, `0710h` = −min / range, `0714h` = min, `03ECh` = size × 8
and `0318h` = D3DRS_POINTSCALEENABLE, with range = max − min, sizes clamped
to 63.87 and height the viewport's. While size < 32 and height > 2 it doubles
size and halves height first, which changes only `03ECh`.

Smoothing (`96h:031Ch`–`0324h`), polygon modes, polygon offset and the edge flag use
the OpenGL meanings of their enums. Polygon offset adds FACTOR (`0384h`) times
the triangle's greater depth step, along a row or down a column, and UNITS
(`0388h`) stored depth steps to a polygon's depth, under the enable of how the
polygon is drawn: `0338h` filled, `0334h` as lines, `0330h` as points; drawn
as lines or points, FACTOR weighs the polygon's step, as glPolygonOffset's
does. Line and point primitives take none. Mesa passes glPolygonOffset's factor and units
unchanged, and the 5.32 GL ICD sends them with the three enables
(`sub_69630CB0`); `nvSetCelsiusMiscState` sends D3DRS_ZBIAS as all three
enables, FACTOR = −bias / 4 and UNITS = −bias.

### Clipping and rasterization

- The target clip (`96h:0200h/0204h`) bounds every write. The window clip
  rectangles (`96h:02C0h`–`02FCh`) and VIEWPORT_CLIP_MODE add up to eight regions.
- FRONT_FACE and CULL_FACE select which winding is culled when `96h:0308h` = 1.
- SHADE_MODEL FLAT takes the color of the provoking vertex (`96h:03F4h`: 0 last,
  1 first); SMOOTH interpolates.
- Celsius has no user clip plane methods; Mesa's clip-plane hook writes
  nothing. NVIDIA's Direct3D driver makes up to two planes on a free texture
  unit (`nvSetCelsiusTextureState`, XP 29.57): EYE_LINEAR S and T from the
  planes (transformed by the inverse view), a texture matrix whose rows add
  0.5 to S and T, a clamped 2x2 texture whose texel (1,1) alone is not 0
  (`nvTextureDefaultAlloc`), and TEX_ENABLE CULL 3 with TEX_COLOR_KEY 0. A
  pixel outside either plane samples only keyed texels and is not drawn.

## Surface classes 53h and 93h

Class `93h` (NV10_SURF3D) programs the shared PGRAPH color and zeta state
through the native surface interface. Class `53h` (NV4_SURF3D) is the earlier
interface. Methods `94h:018Ch` and `95h:018Ch` take either; `54h/55h` take
only `53h`.

| Method | Name | Data and rules |
| --- | --- | --- |
| `0100h` | NOP | |
| `0104h` | NOTIFY | 0 or 1 |
| `0140h` | PM_TRIGGER | As in `96h` |
| `0180h` | DMA_NOTIFY | Notifier DMA |
| `0184h` | DMA_COLOR | `3Dh` or `30h`, VRAM, base 32-byte (`53h`) or 64-byte (`93h`) aligned. Surface slot 2; base at `MMIO 400660h`, limit at `MMIO 40068Ch`. |
| `0188h` | DMA_ZETA | Same rules, surface slot 3; base at `MMIO 400664h`, limit at `MMIO 400690h`. |
| `02F8h` | CLIP_HORIZONTAL | [15:0] X, [31:16] width |
| `02FCh` | CLIP_VERTICAL | [15:0] Y, [31:16] height |
| `0300h` | FORMAT | [3:0] color code 1–8, as `96h:0208h` (whose 9 and `0Ah` these classes do not take: they select no format); [7:4] zeta 0 on NV15; [11:8] 1 pitch or 2 swizzle; [15:12] 0; [23:16]/[31:24] log2 width/height ≤ `0Bh` |
| `0304h` | CLIP_SIZE | [15:0] width, [31:16] height. The minimum becomes zero and the maxima appear at `MMIO 400544h/400548h`. |
| `0308h` | PITCH | [15:0] color, [31:16] zeta; both nonzero. `93h`: multiples of 64. `53h`: bits `E01FE01Fh` must be 0. |
| `030Ch` | OFFSET_COLOR | `93h` 64-byte, `53h` 32-byte aligned |
| `0310h` | OFFSET_ZETA | Same |

For example, `93h:0300h = 08090103h` selects RGB565, linear mode and swizzle
exponents 9 and 8. The format code is visible in `MMIO 400724h[11:8]` and the
exponents in `MMIO 40069Ch`. The alignment rules apply to method submissions.
A value outside these rules is a data error (DATA_ERROR under DEBUG_3 bit 20)
and is taken all the same: FORMAT's bits 3:0 select the format, bits 9:8 the
type and the exponents' low four bits are stored; PITCH stores both halves and
sets its `CTX_VALID` bits 10 and 11 only when it raised nothing; an offset
keeps its aligned bits. A DMA bind follows the 2D surfaces' rules
([2D](nvidia-nv15-2d.md)). `96h:0208h`, `020Ch`, `0210h` and `0214h` take the
same rules.
Direct pitch restores through `MMIO 400670h–400680h` keep bits 15:4 on
NV10/NV15.
[Envytools surface method measurements](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc) · [Envytools pitch-register masks](https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h)

## Legacy triangle classes 54h/94h and 55h/95h

Class `54h` (NV4_D3D5, one texture) and `55h` (NV4_D3D6, two textures) draw
pretransformed vertices with packed draw words and raster state separate from
class `96h`. Classes `94h` (NV10_D3D5) and `95h` (NV10_D3D6) have the same
methods and also accept a `93h` surface. NVIDIA's drivers create none of these
classes, nor `53h/93h`, on NV15; even DirectX 5 games reach class `96h`
through inline vertices. envytools models them as running on
the Celsius hardware.

### Class 54h/94h methods

| Method | Name | Data |
| --- | --- | --- |
| `0100h`, `0104h` | NOP, NOTIFY | |
| `0180h` | DMA_NOTIFY | Notifier DMA |
| `0184h/0188h` | DMA_A, DMA_B | Texture DMA (`02h`, `3Dh` or `30h`; 256-byte start) |
| `018Ch` | SURFACES | `53h` surface object (`94h`: also `93h`), or `30h` |
| `0300h` | COLORKEY | Color key; with FORMAT bit 2, texels equal to the key are transparent |
| `0304h` | OFFSET | Texture offset, 256-byte aligned |
| `0308h` | FORMAT | Texture format, below |
| `030Ch` | FILTER | Filter, below |
| `0310h` | BLEND | Texture function, shading, blend, below |
| `0314h` | CONTROL | Alpha, depth, cull, below |
| `0318h` | FOGCOLOR | B [7:0], G [15:8], R [23:16], A [31:24] |
| `0400h + 20h*n` | TLVERTEX(n), n = 0–15 | SX, SY, SZ, RHW floats; COLOR; SPECULAR; TU, TV floats |
| `0600h`–`06FCh` | DRAWPRIMITIVE | Draw word |

### Class 55h/95h methods

| Method | Name | Data |
| --- | --- | --- |
| `0100h`, `0104h` | NOP, NOTIFY | |
| `0180h`–`018Ch` | DMA_NOTIFY, DMA_A, DMA_B, SURFACES | As `54h` |
| `0308h/030Ch` | OFFSET(0, 1) | 256-byte aligned |
| `0310h/0314h` | FORMAT(0, 1) | As `54h` FORMAT, bits 3:2 must be 0 |
| `0318h/031Ch` | FILTER(0, 1) | As `54h` |
| `0320h` | COMBINE_ALPHA(0) | Stage 0 alpha |
| `0324h` | COMBINE_COLOR(0) | Stage 0 color |
| `032Ch` | COMBINE_ALPHA(1) | Stage 1 alpha |
| `0330h` | COMBINE_COLOR(1) | Stage 1 color |
| `0334h` | COMBINE_FACTOR | Constant, B [7:0], G, R, A [31:24] |
| `0338h` | BLEND | As `54h` BLEND, texture function 0 |
| `033Ch` | CONTROL0 | As `54h` CONTROL plus write masks |
| `0340h` | CONTROL1 | Stencil enable, function, reference, masks |
| `0344h` | CONTROL2 | Stencil operations |
| `0348h` | FOGCOLOR | As `54h` |
| `0400h + 28h*n` | TLMTVERTEX(n), n = 0–7 | SX, SY, SZ, RHW, COLOR, SPECULAR, TU0, TV0, TU1, TV1 |
| `0540h`–`05FCh` | DRAWPRIMITIVE | Draw word |

Each binds a `53h` surface object at `54h:018Ch` (`55h:018Ch`) and texture DMA
at `54h:0184h/0188h`. Class `53h` takes color/zeta DMA at `53h:0184h/0188h`,
format at `53h:0300h`, clip extent at `53h:0304h` (width low, height high,
origin zero), color pitch low and zeta pitch high at `53h:0308h`, and
color/zeta offsets at `53h:030Ch/0310h`.

### Legacy fields

| Word | Bits | Field |
| --- | --- | --- |
| FORMAT | 1:0 | DMA: 1 A, 2 B (0 and 3 invalid) |
| | 2 | `54h`: color key enable; `55h`: 0 |
| | 3 | 0 |
| | 5:4, 7:6 | ORIGIN_ZOH, ORIGIN_FOH: 1 center, 2 corner. NV10 keeps the corner bits in TEX_FORMAT bits 4 and 6. The model draws center half a texel on ([NV4 chapter](nvidia-nv4.md#direct3d)) |
| | 11:8 | Color: 1 Y8, 2 A1R5G5B5, 3 X1R5G5B5, 4 A4R4G4B4, 5 R5G6B5, 6 A8R8G8B8, 7 X8R8G8B8; bit 11 must be 0 |
| | 15:12 | Mipmap levels, nonzero |
| | 19:16, 23:20 | log2 width, height, at most `0Bh` |
| | 26:24, 30:28 | ADDRESSU/V: 1 wrap, 2 mirror, 3 clamp, 4 border |
| | 27, 31 | WRAPU, WRAPV, cylindrical wrapping: the coordinate takes the short way round between vertices; NV10 keeps each only with its address mode 1 |
| FILTER | 7:0, 14:8 | Kernel size X, Y (bits 7:5 and 14:13 must be 0) |
| | 15 | Mipmap dither enable |
| | 23:16 | Mipmap LOD bias, signed, in eighths of a level |
| | 26:24, 30:28 | Minify and magnify filter, each 1–6 (Celsius numbering) |
| | 27, 31 | Anisotropic minify, magnify enable |
| BLEND | 3:0 | `54h` texture function: 1 DECAL, 2 MODULATE, 3 DECALALPHA, 4 MODULATEALPHA, 5 DECALMASK, 6 MODULATEMASK, 7 COPY, 8 ADD |
| | 5:4 | Mask bit of the texel alpha for functions 5 and 6: 1 LSB, 2 MSB |
| | 7:6 | Shade mode: 1 flat, 2 Gouraud, 3 Phong |
| | 8, 12, 16, 20 | Texture perspective, specular, fog, blend enables |
| | 27:24, 31:28 | Source, destination factor: 1 ZERO, 2 ONE, 3 SRC_COLOR, 4 INV_SRC_COLOR, 5 SRC_ALPHA, 6 INV_SRC_ALPHA, 7 DST_ALPHA, 8 INV_DST_ALPHA, 9 DST_COLOR, `0Ah` INV_DST_COLOR, `0Bh` SRC_ALPHA_SAT |
| CONTROL | 7:0 | Alpha reference |
| | 11:8 | Alpha function: 1 NEVER, 2 LESS, 3 EQUAL, 4 LEQUAL, 5 GREATER, 6 NOTEQUAL, 7 GEQUAL, 8 ALWAYS |
| | 12, 14 | Alpha test, Z enable |
| | 13 | Origin: 0 center, 1 corner |
| | 19:16 | Z function (as alpha) |
| | 21:20 | Cull: 1 none, 2 CW, 3 CCW (0 invalid) |
| | 22, 23, 24 | Dither, Z perspective, Z write |
| | 29:25 | `55h`: stencil, alpha, red, green, blue write; `54h`: 0 (hardware sets the color writes) |
| | 31:30 | Z format: 1 fixed, 2 float |
| CONTROL1 | 0, 7:4 | Stencil enable, function 1–8 (bits 3:1 zero) |
| | 15:8, 23:16, 31:24 | Reference, read mask, write mask |
| CONTROL2 | 3:0, 7:4, 11:8 | Fail, Z-fail, Z-pass operations, each 1–8: KEEP, ZERO, REPLACE, INCRSAT, DECRSAT, INVERT, INCR, DECR |
| COMBINE | per argument n = 0–3 | INVERSE bit 8n, ALPHA bit 8n + 1 (color only), ARGUMENT bits 8n + 4:8n + 2 (nonzero); for n = 0–2 bits 8n + 7:8n + 5 must be 0 |
| | 31:29 | MAP, nonzero: 1 identity, 2 ×2, 3 ×4, 4 bias, 5 mux, 6 complement, 7 bias then ×2 |

The `55h` stencil test uses a 32-bit target's Z24S8 zeta, depth in bits 31:8
and stencil in 7:0; the model gives a 16-bit target's Z16 no stencil. NVIDIA's
Direct3D driver enables it only with a Z24S8 buffer (`nvStencilBufferInUse`,
false at 16 bpp), then builds the state for `55h` and sets CONTROL0 bit 25,
CONTROL1 and CONTROL2 from the render states (`nvSetDX6State`, XP 29.57; the
same in W9x 3.68, 5.32, 30.82). `nvClear2` fills the zeta with depth << 8 |
stencil.

Combine arguments are 1 ZERO, 2 CONSTANT (`55h:0334h`), 3 PRIMARY_COLOR, 4 PREVIOUS
(the stage 0 result), 5 TEXTURE0, 6 TEXTURE1, 7 TEXTURELOD (class `55h` stage 0
only; `95h` and stage 1 refuse 7).
COLOR in a vertex is B [7:0], G [15:8], R [23:16], A [31:24]; SPECULAR holds
B, G, R and the fog factor in [31:24]. Write every word of a vertex slot;
`54h:041Ch + 20h*n` (TV) or `55h:0424h + 28h*n` (TV1) completes the slot.
NV4 PGRAPH stores TU, TV and RHW with the low 6 bits cleared; envytools' NV10
model stores them unchanged. NV4 PGRAPH keeps the state and vertices in its own
registers ([NV4](nvidia-nv4.md#direct3d)); NV10 keeps them in the Celsius
registers and PIPE (below).

A draw word holds two index triples in its low 24 bits (I0 [3:0] to I5
[23:20]). The least significant nibble of each 12-bit group is the first vertex.
A repeat within a triple makes it degenerate, so `00000210h` draws only slots
0, 1, 2. Legacy texture offsets align to 256 bytes.

### Legacy state and vertices

The NV10 family has no registers of its own for these classes. Each state
method writes the Celsius registers the translation names, in their bundle
encoding (`400E00h + 4 × command`, envytools' `pgraph_class_emu_d3d56.cc`),
and sets its `VALID2` bit; with a data error it writes nothing. After `95h`
stage 0 argument 7, 3.68, 5.32 and 6.50 clear the error and go on, so the next
draw takes the stage's earlier words; the 71.x RMs stop the channel (nvclass
`95-combine-texturelod`).

| Method | Registers |
| --- | --- |
| TEX_OFFSET, TEX_FORMAT, TEX_FILTER | TEX_OFFSET, TEX_FORMAT, TEX_CONTROL_A, TEX_FILTER of the unit (`54h` OFFSET and FILTER unit 0; FORMAT both units, texture 1 bound off); XF mode A bit 28 and B bits 2/16 (perspective without cylindrical wrap); CONFIG_C bits 16–19 |
| COMBINE_*, COMBINE_FACTOR | RC_IN_ALPHA/RGB, RC_OUT_ALPHA/RGB of the stage, both constant colors; RC_OUT_RGB(1) bits 27 and 29:28; CONFIG_C bits 20–23 (MAP 6) |
| BLEND | BLEND, CONFIG_B, RC_FINAL0/1 |
| CONTROL, CONTROL1/2 | CONFIG_A, RASTER (cull, Z format), XF mode A bit 29 (origin), STENCIL_A/B |
| TEX_COLOR_KEY, FOG_COLOR | Color key 0, FOG_COLOR |

A vertex word goes to the current vertex (PIPE `4400h`), and the vertex's
last word stores it in its ring slot (PIPE `0800h + 40h × slot`, layout in
the [PIPE map](#pipe-map)): position words 12–15, colors 10 and 11, fog in
word 9 as a float, texture 0 in 4, 5, 7 and texture 1 in 0, 1, 3. `48h`
takes vertex slot `fog_tri & 15`. The RM moves the registers and both PIPE
ranges with the channel ([PGRAPH](nvidia-nv15-pgraph.md#the-resource-managers-copy-of-a-channel)).

The model writes the same registers and PIPE rows; a draw reads them back
into the TNT's word layout and translates as [NV4](nvidia-nv4.md#direct3d)
does, with the Celsius remaps (magnify filter 4 as linear, border address
as clamp), but for the colour: the register combiners compute it, fog and
specular in the final stage, as the methods set them. `55h` and `95h`
words pass on as `pgraph_celsius_icmd` changes them with CONFIG_C: stage
1's spare0 inputs inverted where stage 0 complements and stage 1 runs,
RC_FINAL1 bits 13 and 5 where the last stage that runs complements; the
registers keep the words as sent. The inversion holds in the sum with the
specular color (final input `0Eh`) too, as the TNT adds the specular color
to the complemented color (`NV10.Combiner`). Combiners no method or load
set, all 0, leave the colour to the texture function, as the
model's own Celsius draws do. So `48h`'s source mode 3 (RC_IN_ALPHA
`20200000h`) draws alpha 1, modes 2 and 1 invert the alpha (RC_FINAL1 bit
13), mode 1 the colour too (bit 5), and `48h` draws without fog on NV10:
its final combiner reads spare0 alone (`3d:D3D0 source modes`; nvclass's
`48-source-*` under 3.68, 6.50, 71.84, 71.89 and Linux 71.86). Before,
mode 3 matched no `54h` texture function and drew nothing, and modes 1 and
2 drew as mode 0.

Before that, the model kept the methods' words by channel ID outside
PGRAPH, so the registers read 0 and a channel's draw after a switch took
the other channel's state (`3d:D3D state across a switch`, `3d:D3D Celsius
registers`). Not modelled:

- The bypass rows' arithmetic: the ring keeps the method's words. envytools
  leaves the legacy vertices' completion untested, and the RMs' rows do not
  fit its bypass. 29.57's `nvHalGrInitDx5_NV10` sets a `94h`/`95h` channel's
  rows `0Ch`–`0Eh` (`64C0h`) to (1, 1, FFFFFFh, 0), (−2048, −2048, 0, 0) and
  (−2047.5, −2047.5, 0, 0); 6.50, 71.84, 71.89 and Linux 71.86 load them,
  3.68 and 5.32 load zeros. With those rows X and Y come out as the model
  draws them (half a pixel on by XF mode A bit 29, CONTROL bit 13 clear), but
  W and the texture coordinates would be 0 and Z scaled for a 24-bit zeta;
  with zeros nothing would be drawn.

Each bundle command a legacy method sends leaves its number × 4 and its
word as passed on in PIPE `4470h` and `4474h` (envytools'
`pgraph_celsius_raw_icmd`), and TEXTURE_FORMAT, BLEND, CONTROL and `48h`'s
CONFIG end with XF mode A and B in `4478h` and `447Ch`; the model sends
each method's commands in envytools' order, so the last is theirs: BLEND
ends with BLEND, CONTROL with RASTER, and `55h`/`95h` COMBINE with RC_FINAL1
as CONFIG_C passes it on (`3d:D3D staging words`). The current vertex's
colors read as floats, a byte each (`4410h`, `4420h`). The RMs move the
row with the channel; no guest reads it.

### Legacy arithmetic on NV15

The method names and field values above are NV4 definitions (rnndb) and NV4
method checks (envytools). NV10-family PGRAPH, NV15 included, has no separate
NV4 pipeline: it translates each legacy method into class `96h` state, which
envytools' NV10 tests record. The arithmetic below follows from that
translation and the [combiner arithmetic](#combiner-arithmetic).

Cylindrical wrapping comes from D3DRENDERSTATE_WRAPU/V and WRAPn
(`nvSetDX6TextureState`, XP 29.57; 3.68's DX5 state). The model shifts the
second and third vertices' coordinates by whole maps to within half a map
of the first's; which vertex the chip measures from is not known.

The LOD bias is in eighths of a level: `nvTranslateLODBias` (XP 29.57) sends
the bias × 8, rounded and held to −128..127, and adds 4 for the nearest-level
filters 3 and 4 in `54h` (3.68) and for filters 3–6 in `55h`
(`nvSetDX6TextureState`, 30.82). NV10 moves the byte to `96h` FILTER bits
12:5 (envytools). Whether the chip rounds or truncates to the nearest
level is not known; the model rounds.

Texture functions (`54h` BLEND bits 3:0). Cv and Av are the interpolated
COLOR, Ct and At the texel. The color and alpha columns match the DirectX 5
TEXTUREMAPBLEND definitions, which test the LSB in both mask modes.

| Function | Color | Alpha | Stage 0 RC_IN_ALPHA, RC_IN_RGB |
| --- | --- | --- | --- |
| 1 DECAL, 7 COPY | Ct | At | `18200000h`, `08200000h` |
| 2 MODULATE | Ct × Cv | At | `18200000h`, `08040000h` |
| 3 DECALALPHA | Ct × At + Cv × (1 − At) | Av | `14200000h`, `08180438h` |
| 4 MODULATEALPHA | Ct × Cv | At × Av | `18140000h`, `08040000h` |
| 5 DECALMASK | mask ? Ct : Cv | Av | `14201420h`, `04200820h` |
| 6 MODULATEMASK | mask ? Ct × Cv : Cv | Av | `14201420h`, `04200408h` |
| 8 ADD | min(Ct + Cv, 1) | Av | `14200000h`, `08200420h` |

Both RC_OUT words are `00000C00h` (SUM to spare0), or `00004C00h` for functions
5 and 6, where the mux picks CD when spare0 alpha, which starts as the texel
alpha, is at least 0.5 (the alpha MSB) under MASK_BIT 2, or odd (its LSB)
under MASK_BIT 1. PGRAPH also writes `96h:0284h` bits 29:28 = 1 (one stage)
and copies BLEND bit 5 into bit 27, the mux select. The final combiner
comes from BLEND bits 12 (specular) and 16 (fog): RC_FINAL0 = R, or
`13000300h | R << 16` with fog, where R is `0Ch` (spare0) or `0Eh` (spare0 +
SPECULAR); RC_FINAL1 = `00001C80h` (alpha = spare0 alpha, sum clamped). With
fog the color is fog alpha × color + (1 − fog alpha) × FOGCOLOR. The BLEND
factor codes minus 1 are the `96h` factor codes, with equation ADD.

Combine stages (`55h`). Each stage has a color word and an alpha word, with
arguments 0–3 as a, b, c, d:

```text
 arg    = max(source, 0), or 1 - min(max(source, 0), 1) with INVERSE;
          the color word replicates alpha with ALPHA, the alpha word reads alpha
 result = clamp((a*b + c*d + bias) * scale, -1, 1)
          MAP 1: x1, 2: x2, 3: x4, 4: bias -0.5, 7: bias -0.5 then x2
          MAP 5: spare0 alpha < 0.5 ? a*b : c*d
          MAP 6: 1 - clamp(a*b + c*d, 0, 1)
```

NV10 maps the sources to combiner registers: ZERO 0, CONSTANT 2
(COMBINE_FACTOR writes both constant colors), PRIMARY_COLOR 4, PREVIOUS
texture 0 (8) in stage 0 and spare0 in stage 1, TEXTURE0 8, TEXTURE1 9 and
TEXTURELOD 0 (zero). Each stage writes its result to spare0, which stage 1
reads as PREVIOUS. NVIDIA's Direct3D driver sends D3DTA_CURRENT in stage 0
as PRIMARY_COLOR (`nvSetMultiTextureHardwareState`, XP 29.57), never PREVIOUS. NV10 runs MAP 6 as MAP 1 with a CONFIG_C bit (20–23) that
complements the result. NVIDIA's Direct3D drivers send MAP 6 for
D3DTOP_SUBTRACT: `nvSetMultiTextureHardwareState` (XP 29.57; the same
`F1400140h` << 2 in W9x 3.68, 5.32 and 71.84) builds a = arg1 inverted, b = 1,
c = arg2, d = 1, so `C508050Dh` is DIFFUSE − TFACTOR; no traced driver sends
MAP 5. If both stage 1 words masked with `1F1F1F1Fh` equal `04040510h`
(a = PREVIOUS, b = inverted ZERO, c = d = ZERO), only stage 0 runs; otherwise
both do. `55h:0338h` sets the final combiner and blend as `54h` BLEND does.
What TEXTURELOD meant on NV4 is not documented.

Vertex coordinates. SX and SY are window pixel coordinates. Mesa's NV4 driver
writes OpenGL window coordinates with no 2048 bias and sets ORIGIN CORNER
(CONTROL bit 13), the OpenGL convention with pixel centres at +0.5. SZ is
depth normalized to [0, 1] (Mesa divides the viewport Z scale and offset by
the depth maximum) with Z format FIXED, and RHW is 1/w. NV4 converts SX and SY
to signed 12.4 fixed point, truncating toward zero, flushing |x| < 1/16 to 0
and saturating to [−2048, 2047.9375]. NV10 copies the floats unchanged into
the Celsius vertex, and ORIGIN CENTER sets `MMIO 400F40h` bit 29, which takes
the bypass offset from transform row `0Eh` instead of `0Dh`.

On NV10 the CONTROL word becomes CONFIG_A (`MMIO 400E70h`): bits masked with
`3FCF5FFFh`, both comparison codes minus 1 and, for `54h`, bits 29:25 = `1Eh`.
Z format bit 31 (FLOAT) goes to RASTER (`MMIO 400E88h`) bit 29, which
`96h:0290h` bit 12 also sets; bit 23, the W buffer, stays in CONFIG_A
bit 23, which `96h:0290h` bit 16 also sets, and both draw by W. How FLOAT Z is stored is not
documented ([NV4 chapter](nvidia-nv4.md#direct3d), W buffer and FLOAT Z).
[NV4 3D class fields](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv4_3d.xml) · [D3D5/D3D6 method tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_d3d56.cc) · [NV10 translation tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_emu_d3d56.cc) · [TEXTUREMAPBLEND](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/d3dimref_7fs4.htm)

## PIPE and bundle state

A context switch must save and restore both the bundles and the PIPE. The
[PGRAPH chapter](nvidia-nv15-pgraph.md) lists these registers and their masks;
this section gives the meaning of each word. Save and restore them in the MMIO
encoding, not the method encoding: the texture, combiner and blend bundles
share registers with method state but pack it differently.

### Bundle encoding

Writing any word of `MMIO 400E00h`–`400EA8h` stores it and sends it down the
pipeline as bundle command (address − `MMIO 400E00h`) / 4, as the methods do.

| MMIO | Bundle | Fields |
| --- | --- | --- |
| `400E00h/04h` | TEX_OFFSET | As `0218h` |
| `400E08h/0Ch` | TEX_PALETTE | As `0250h` |
| `400E10h/14h` | TEX_FORMAT | As `0220h`, bits 0, 3, 5 clear: bit 1 = DMA B |
| `400E18h/1Ch` | TEX_CONTROL_A | As `0228h` |
| `400E20h/24h` | TEX_CONTROL_B | As `0230h` |
| `400E28h/2Ch` | TEX_CONTROL_C | As `0238h` |
| `400E30h/34h` | TEX_RECT | As `0240h` |
| `400E38h/3Ch` | TEX_FILTER | As `0248h` |
| `400E40h`–`400E6Ch` | Combiners | `0260h`–`028Ch` in method order |
| `400E70h` | CONFIG_A | [7:0] alpha ref, [11:8] alpha func, 12 alpha test, 14 depth test, [19:16] depth func, 22 dither, 23 and 25 from `0290h`, 24 depth write, 26 A, 27 R, 28 G, 29 B write |
| `400E74h` | STENCIL_A | 0 enable, [7:4] function, [15:8] ref, [23:16] read mask, [31:24] write mask |
| `400E78h` | STENCIL_B | [3:0] fail, [7:4] Z-fail, [11:8] Z-pass op codes |
| `400E7Ch` | CONFIG_B | 0 provoking vertex first, 2 and 6 and [13:10] from `0290h`, 5 separate specular, 7 smooth, 8 fog, 9 point parameters |
| `400E80h` | BLEND | [2:0] equation, 3 enable, [7:4] source, [11:8] destination, [15:12] logic op, 16 logic op enable |
| `400E84h` | BLEND_COLOR | A8R8G8B8 |
| `400E88h` | RASTER | [1:0] front mode, [3:2] back mode, 6–8 polygon offset point/line/fill, 9–11 smooth point/line/polygon, [20:12] line width, [22:21] cull face, 23 front face, [27:26] `03F0h`, 28 cull enable, 29 from `0290h`, [31:30] `03F8h` |
| `400E8Ch` | FOG_COLOR | B [7:0], G [15:8], R [23:16], A [31:24] |
| `400E90h`–`400E9Ch` | Polygon offset factor, units; depth range near, far | floats |
| `400EA0h/A4h` | TEX_COLOR_KEY | As `02ACh/02B0h` |
| `400EA8h` | POINT_SIZE | [8:0] |

| MMIO | Register | Fields |
| --- | --- | --- |
| `400550h`–`40055Ch` | Celsius target clip | X min, Y min, X max, Y max from `0200h/0204h` |
| `400F00h + 4i` | Window clip horizontal i | As `02C0h` |
| `400F20h + 4i` | Window clip vertical i | As `02E0h` |
| `400F40h` | XF mode A (XFMODE0) | [15:0] light modes, [17:16] fog source, 18 attenuation mode, 19 vertex specular, 20 separate specular, [24:21] color material, 25 point parameters, 27 weighting, 28 bypass, 29 bypass offset from row `0Eh` instead of `0Dh` |
| `400F44h` | XF mode B (XFMODE1) | 0 texture 0 enable, 1 matrix enable, 2 RHW multiply, [13:3] texgen S/T/R/Q; 14–27 the same for texture 1; 28 local viewer, 29 lighting, 30 normalize, 31 fog |
| `400F48h` | CONFIG_C | [2:0] fog mode code, 4 window clip mode, 8 primitive open; for class `55h` (envytools): 16, 17 stage 0 alpha, color word uses TEXTURE1; 18, 19 stage 1 alpha, color word is the pass-through; 20–23 MAP 6 for stage 0 alpha, color, stage 1 alpha, color |
| `400F4Ch` | Celsius DMA | [15:0] vertex DMA instance, [31:16] state DMA instance |
| `400F50h` | PIPE address | Byte address; each data access advances it by 4 |
| `400F54h` | PIPE data | Reads or writes the selected PIPE word |

A write to `MMIO 400F44h` also copies both XF mode words into the PIPE staging
words at `PIPE 4478h/447Ch`.

Enumerated fields hold codes, not method values (envytools'
`pgraph_class_celsius.cc`): a comparison the low nibble of `0200h`–`0207h`,
stencil ops as in their table, texgen modes 0, EYE_LINEAR, OBJECT_LINEAR,
SPHERE_MAP, NORMAL_MAP, REFLECTION_MAP and EMBOSS as codes 0–6, fog modes as
codes 0, 1, 3, 5, 7, SHADE_MODEL FLAT 0 and SMOOTH 1. `03E8h` bits 0, 1 and 2
go to XF mode A bit 28 and XF mode B bits 2 and 16, and TEX_CONTROL_A bit 30
also to XF mode B bit 0 or 14. NVIDIA's resource manager saves `400E70h`–
`400E78h`, `400E80h` and `400F48h` for `010Ch` = 6 and writes them back for 7;
its context switch moves all of them.

### PIPE map

| PIPE | Contents |
| --- | --- |
| `0000h`–`003Fh` | Vertex array offset and format of attributes 0–7, interleaved |
| `0040h` | Primitive type (BEGIN_END) |
| `0044h` | Edge flag |
| `0048h` | Control word (meaning unknown) |
| `004Ch` | Vertex state: [4:0] last active attribute, [12:8] inline position, [30:28] position within the primitive |
| `0200h`–`02BFh` | Three vertices under assembly, 16 words each |
| `0800h`–`0BFFh` | Ring of 16 transformed vertices, 16 words each: the legacy classes' vertex slots |
| `4400h`–`446Fh` | Current attributes, four words each: position, primary color, secondary color (fog in its fourth word), texture 0, texture 1, normal, weight |
| `4470h`–`447Fh` | Staging words: last bundle command × 4, last bundle value, two staging words |
| `6400h + 10h*r` | Transform row r (`00h`–`3Bh`), four floats |
| `6800h + 10h*r` | Light row r (`00h`–`2Fh`), three floats |
| `6C00h + 10h*i` | Light scalar SA[i], i = 0–2 |
| `7000h + 10h*i` | SB[i], i = 0–18 |
| `7400h + 10h*i` | SC[i], i = 0–11 |
| `7800h + 10h*i` | SD[i], i = 0–11 |

A transformed vertex in the ring holds: words 0, 1, 3 texture 1 S, T, Q; word 2
point size with the edge flag in bit 31; words 4, 5, 7 texture 0 S, T, Q;
word 9 fog; word 10 primary color bytes R, G, B, A; word 11 edge flag in [7:0]
and secondary R, G, B in the upper bytes; words 12–15 X, Y, Z, RHW.

### Transform and lighting rows

| Transform row | Contents | Method |
| --- | --- | --- |
| `00h`–`03h` | Modelview 0 | `0400h` |
| `04h`–`07h` | Inverse modelview 0 (normal matrix) | `0480h` |
| `08h`–`0Bh` | Projection | `0500h` |
| `0Ch`–`0Fh` | Modelview 1; bypass scale (`0Ch`) and offsets (`0Dh`, `0Eh`) | `0440h` |
| `10h`–`13h` | Inverse modelview 1 | `04C0h` |
| `14h`–`17h` | Texgen planes, unit 0 | `0600h` |
| `18h`–`1Bh` | Texture matrix 0 | `0540h` |
| `1Ch`–`1Fh` | Texgen planes, unit 1 (also the emboss vectors) | `0640h` |
| `20h`–`23h` | Texture matrix 1 | `0580h` |
| `24h`–`2Bh` | Light positions 0–7 | `085Ch + 80h*i` |
| `2Ch`–`33h` | Spot directions 0–7 | `084Ch + 80h*i` |
| `34h` | Eye position | `0718h` |
| `35h` | Normal scale for reflections | PIPE only |
| `36h` | Reflection offset; Z is the fog constant | PIPE only |
| `37h` | Sphere map constants | PIPE only |
| `38h` | Fog plane | `068Ch` |
| `39h` | Viewport translation | `06E8h` |
| `3Ah` | Weight base k | PIPE only |

| Light row or scalar | Contents | Method |
| --- | --- | --- |
| Rows 5i to 5i + 4 | Light i ambient, diffuse, specular, half vector or attenuation, direction | `0800h + 80h*i` |
| Row `28h` | Infinite-viewer eye vector; bypass fog bias | PIPE only (software methods `072Ch`–`0734h`) |
| Row `29h` | Scene ambient | `06C4h` |
| Row `2Ah` | Material factor | `03A8h` |
| Row `2Bh` | Fog coefficients | `0680h` |
| Row `2Ch` | Unlit secondary color; point size offset | PIPE only |
| Rows `2Dh`, `2Eh` | Point parameters 0–2, 3–5 | `06F8h`, `0704h` |
| SA[1] | Light range scale | PIPE only |
| SA[2], SB[1], SC[1]–SC[3], SD[2] | Shininess coefficients | `06A0h`–`06B4h` |
| SB[2], SD[1] | Point parameters 6, 7 | `0710h`, `0714h` |
| SB[3 + i] | Local range of light i | `0824h + 80h*i` |
| SB[11 + i], SC[4 + i], SD[3 + i] | Spot coefficients 0–2 of light i | `0840h`–`0848h + 80h*i` |
| SD[11] | Material alpha | `03B4h` |

nouveau initializes a new context's PIPE to zero except: transform row `34h`
word 3 = 1.0, row `35h` = (2, 2, 2, 2), row `36h` = (0, 0, 1, 0), row `37h` =
(0.5, 0.5, 0, 0), row `38h` = (0, 0, 1, 0), row `3Ah` = (1, 1, 1, 1); light row
`28h` = (0, 0, 1); SA[1] = −1.0; SB[3]–SB[10] = `7149F2CAh` (about 10^30, a
very large light range). NVIDIA's RMs seed the same values in their copy of a
channel's context each time a `56h` or `96h` object is made
(`_nvHalGrInitCelsius_NV10`); the chip gets them at the channel's next load,
which before 71.84 they lose when the channel held PGRAPH
([the resource manager's copy](nvidia-nv15-pgraph.md#the-resource-managers-copy-of-a-channel)).
[nouveau NV10 PGRAPH context](https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c) · [Envytools Celsius state save and restore](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_state.cc)

### Restore order

nouveau restores a context's PIPE in this order; envytools' state loader uses
the same preamble. Wait for PGRAPH idle (`MMIO 400700h` = 0) between groups.

```text
 driver                                   PGRAPH
 ------                                   ------
 save 400F40h/400F44h, then write
 400F40h = 10000000h, 400F44h = 0 ------> XF in bypass, no texture output
 PIPE 64C0h: 4 x 3F800000h, 4 x 0 ------> bypass scale 1, offset 0
 PIPE 6AB0h: 3 x 3F800000h -------------> fog coefficients 1, 1, 1
 PIPE 6A80h: 3 x 0 ---------------------> eye vector 0
 PIPE 0040h: 8 -------------------------> primitive mode
 PIPE 0200h: 48 saved words ------------> assembly vertices
 wait idle; write saved 400F40h/44h ----> XF modes back
 PIPE 6400h, 6800h, 6C00h, 7000h,
 7400h, 7800h, 4400h, 0000h, 0040h -----> all saved PIPE state
 wait idle
```

nouveau saves the PIPE blocks in the order `PIPE 4400h`, `PIPE 0200h`,
`PIPE 6400h`, `PIPE 6800h`, `PIPE 6C00h`, `PIPE 7000h`, `PIPE 7400h`,
`PIPE 7800h`, `PIPE 0040h`, `PIPE 0000h`.

## Programming sequences

### First draw

```text
 driver                                   PGRAPH class 96h
 ------                                   ----------------
 0000h handle --------------------------> object bound to the subchannel
 0180h-0198h DMA handles ---------------> notifier, texture, vertex, state,
                                          color and zeta storage
 0200h-0214h ---------------------------> target clip, format, pitch, offsets
 0290h, 0300h-03A4h raster state -------> bundles
 03E8h, matrices, viewport, lights -----> PIPE
 0218h-0254h, 0260h-028Ch --------------> textures and combiners
 0D00h-0D3Ch vertex arrays -------------> PIPE 0000h
 BEGIN_END = type, vertices, 0 ---------> pixels in color and zeta
 0104h, then a method ------------------> notifier written on completion
```

### Worked projected triangle

This RGB565 draw assumes the [PIO setup](nvidia-nv15-pfifo.md#pio) and writes
every state it depends on. Use a class `96h` handle and one local `03Dh` DMA
handle everywhere: flags `0000303Dh`, limit `00003FFFh`, PTE `00002003h`,
mapping VRAM from `2000h`. Fill the target with `5555h` first.

| Step | Writes |
| --- | --- |
| Bind target | Bind the class through method 0. Bind the DMA handle at `0180h`, `0184h`, `0188h`, `018Ch`, `0190h`, `0194h` and `0198h`. |
| Set surfaces and clip | `0208h=00000103h`, `020Ch=00800040h`, `0210h=100h`, `0214h=200h`, `0200h=0204h=00080000h`. Color starts at VRAM `2100h`, with 64-byte pitch and an 8×8 clip. Window clip: `02B4h=0`, `02C0h=02E0h=08070800h` (pixels 0–7 on each axis, Mesa's value for width 8). |
| Set raster state | `0300h`, `0304h`, `0308h`, `030Ch`, `0310h`, `0324h`, `0328h`, `032Ch`, `0338h`, `02A4h`, `0314h`, `0D40h`, `0228h`, `022Ch` = 0: no alpha test, blend, cull, depth, dither, polygon smoothing, vertex weighting, stencil, polygon offset, fog, lighting, logic op or textures. `038Ch=0390h=1B02h` (fill). |
| Set combiners | `0260h=0268h=0278h=0280h=0` (stage 0 writes nothing), `0284h=18000000h` (one stage), `0288h=20042000h` (A = 1, B = primary RGB, C = 1, D = 0), `028Ch=20001400h` (E = 1, F = 0, G = primary alpha). These are Mesa's words for an untextured, unlit, unfogged draw. |
| Set transform | `03E8h=0`. Write all 16 projection words `0500h`–`053Ch`: `0500h=0514h=40000000h` (2.0), `0528h=053Ch=3F800000h` (1.0), the others 0. Write the whole viewport vector: `06E8h=06ECh=C4FFC000h` (−2046.0), `06F0h=06F4h=0`. |
| Set color and draw | `0358h=00010101h`, `0C6Ch=FF00FF00h`. Set `0DFCh=5` and send XYZ triples (0,0,0), (2,0,0), (0,2,0) as float words through `0C00h/0C04h/0C08h`. Set `0DFCh=0`. |
| Verify | Screen triangle spans (2,2), (6,2), (2,6). BAR1 word `2184h` becomes `07E0h` at (2,2). Word `2100h` outside the triangle keeps its sentinel. |

The X arithmetic: vertex (2, 0, 0) gives C = (4, 0, 0, 1), so X = 4 − 2046 +
2048 = 6. The final combiner gives 1 × primary + (1 − 1) × 1 + 0 = primary, so
the pixel is the vertex color, green. Each window clip write also fills
rectangles 1–7, so all eight rectangles are equal and the result does not
depend on VIEWPORT_CLIP_MODE. For a DMA or inline version, keep the method
order and use the matching vertex packing.

### Worked lit triangle

Extend the projected triangle. Write every vector in full: a partial row or
triple never commits ([Method rules](#method-rules)).

| Step | Writes (class `96h`) |
| --- | --- |
| Matrices | Modelview 0 = identity: `0400h`–`043Ch` with `3F800000h` at `0400h`, `0414h`, `0428h`, `043Ch`, 0 elsewhere. Inverse modelview 0 rows 0–2: `0480h`–`04ACh` all 0 except `04A0h=3F800000h` (row 2, column 0). |
| Lighting model | `0294h=2` (specular goes to the secondary color, which this final combiner ignores), `0298h=0` (no color material), scene ambient `06C4h`–`06CCh` = 0, material alpha `03B4h=3F800000h`. |
| Light 0 | Ambient `0800h`–`0808h` = 0. Diffuse `080Ch`–`0814h` = `3F800000h`, 0, 0. Specular `0818h`–`0820h` = 0. Direction `0834h`–`083Ch` = 0, 0, `3F800000h`. |
| Enable and draw | `03BCh=1` (light 0 nonpositional), `0314h=1`. Normal `0C30h`–`0C38h` = `3F800000h`, 0, 0. Draw as before. |

The inverse modelview turns the normal (1, 0, 0) into (0, 0, 1). The light
points along +Z, so N·L = 1, and with zero ambient the color is the light's
diffuse color (1, 0, 0): word `2184h` becomes red `F800h`.

For a positional light at (1, 0, 256), also write the range scale −1.0 at
`PIPE 6C10h` (`MMIO 400F50h=6C10h`, `MMIO 400F54h=BF800000h`), local range
`0824h=44000000h` (512.0), attenuation `0868h`–`0870h` = `40000000h`, 0, 0
(k0 = 2, k1 = k2 = 0; it replaces the half vector), position `085Ch`–`0864h` =
`3F800000h`, 0, `43800000h`, and then `03BCh=2`. With `0294h` bit 2 clear,
att = 1 / k0 = 0.5. The pixel at (2, 2) comes from eye position (0, 0, 0):
v = (1, 0, 256), d = 256.002, N·L = 256 / d = 0.999992, and the range test
gives 512 − 256.002 ≥ 0. Red is 0.5 × 0.999992 = 0.499996, which converts to
round(127.499) = 127 (`7Fh`); its top five bits give `7800h`. The other
vertices give 127 too. The margin is small: N·L = 1 would give 127.5 and
`8000h`.

The staging is visible through the PIPE: after `96h:085Ch=3F800000h` (light 0
position X), `PIPE 6640h` still reads its old value; after `96h:0860h=0` and
`96h:0864h=43800000h` (256.0) it reads `3F800000h`.

### Worked textured and multitexture triangle

Start from the projected triangle. Store a 2×2 RGB565 texture at VRAM `2900h`
(offset `900h` in the DMA object): words `001FF800h`, `FFFF07E0h`, so texel
(0,0) is red `F800h`, (1,0) blue, (0,1) green and (1,1) white. Then:

| Method | Data | Meaning |
| --- | --- | --- |
| `03E8h` | `6` | T&L, texture coordinates multiplied by RHW |
| `0218h` | `900h` | Unit 0 offset |
| `0220h` | `111112D1h` | DMA A, fields 4:3 and 6:5 = 2, RGB565, 1 level, 2×2, wrap S/T 1 |
| `0228h` | `40000000h` | Unit 0 enabled |
| `0248h` | `11000000h` | Nearest minify and magnify |
| `0268h` | `08010000h` | Stage 0 RGB: A = texture 0, B = constant 0 |
| `0270h` | `FFFFFFFFh` | Constant 0 white |
| `0280h` | `000000C0h` | AB to spare0 |
| `0284h` | `10000000h` | One general stage |
| `0288h` | `0000000Ch` | Final D = spare0, A = B = C = 0 |
| `028Ch` | `00001800h` | Final alpha G = texture 0 alpha |
| `0C90h`, `0C94h` | `3E800000h` | S = T = 0.25, then draw as before |

The final combiner computes 0 × 0 + (1 − 0) × 0 + spare0 = texture × white, so
BAR1 word `2184h` becomes `F800h`.

For two textures, store 1×1 textures `07FFh` (cyan) at VRAM `2900h` and `F81Fh`
(magenta) at VRAM `2980h`, and change:

| Method | Data | Meaning |
| --- | --- | --- |
| `0218h`, `0220h` | `900h`, `110012D1h` | Unit 0: 1×1 RGB565 |
| `021Ch`, `0224h` | `980h`, `110012D1h` | Unit 1: 1×1 RGB565 |
| `022Ch`, `024Ch` | `40000000h`, `11000000h` | Unit 1 enabled, nearest |
| `0268h` | `08090000h` | A = texture 0, B = texture 1 |

Cyan (0, 1, 1) times magenta (1, 0, 1) is blue, so word `2184h` becomes
`001Fh`, a color neither texture has.

### Worked context restore

This sequence saves texture unit 1, the combiners and the blend through MMIO,
overwrites them with methods, restores them through MMIO and draws with the
restored state. Start from the multitexture example with unit 0 disabled
(`96h:0228h=0`) and a green `07E0h` texel at VRAM `2980h`.

| Step | Writes and reads |
| --- | --- |
| Program by method | Unit 1 as above. `0268h=00000920h` (C = texture 1, D = one), `0280h=00000C00h` (SUM to spare0), `0284h=10000000h`, `0288h=0000002Ch` (D = 1 − spare0), `028Ch=00002000h` (alpha 1). Blend `0304h=1`, `0344h=0`, `0348h=1`, `0350h=8006h`. |
| Save | Read `MMIO 400E04h=980h`, `400E14h=110012D0h` (bit 0 dropped), `400E1Ch=40000000h`, `400E3Ch=11000000h`, `400E48h=00000920h`, `400E60h=00000C00h`, `400E64h=10000000h`, `400E68h=0000002Ch`, `400E6Ch=00002000h`, `400E80h=0000010Ah` (ADD, enabled, source ZERO, destination ONE). |
| Clobber | Write other values through the same methods. |
| Restore | With graph access off ([PGRAPH](nvidia-nv15-pgraph.md)), write the saved words back to the same MMIO addresses, but `400E80h=0000001Ah` (source ONE, destination ZERO). |
| Verify | Draw. Spare0 is green, the final combiner inverts it, and word `2184h` becomes magenta `F81Fh`. |

When a method arrives for another channel, PGRAPH interrupts and the driver
switches contexts through MMIO:

```text
 PFIFO              PGRAPH                   driver ISR
 -----              ------                   ----------
 method for B ----> channel A is current
                    interrupt, hold -------> ACCESS 400720h = 0, drain
                    <----------------------> save A: object, DMA, surfaces,
                                             PIPE, bundles
                    <----------------------- restore B: PIPE 400F50h/400F54h,
                                             DMA 400F4Ch, bundles
                                             400E00h-400EA8h, object state
                                             acknowledge interrupt
                    <----------------------- optional 018Ch bind: method
                                             400764h, instance 400768h
                    <----------------------- ACCESS 400720h = 1
                    run bind, clear valid
                    400F4Ch[15:0] new -----> poll 400F4Ch
 entry retires <--- resume FIFO
```

Restore with graph access off, including the selected object state and the 3D
target clip at `MMIO 400550h`–`40055Ch`. NVIDIA's resource manager (Windows 98
45.23 and 71.84, XP 71.89) reads and writes back these four words, with the
other clip sets, and the whole BPIXEL word `MMIO 400724h` on every switch,
so the target clip must live in those registers.
`MMIO 400764h` holds the staged method in bits 12:2, the subchannel in 18:16,
the channel in 24:20 and a valid flag in bit 26; `MMIO 400768h` holds the
resolved instance. The staged method runs before ordinary PFIFO pulls, with the
puller stopped, and success clears the valid flag. The low half of
`MMIO 400F4Ch` must change before queued vertex fetches.

### Driver flows

A Direct3D HAL device selects hardware T&L or passthrough, binds color/zeta DMA
in SetRenderTarget, turns render states into class `96h` methods, draws from
vertex buffers and indices or inline attributes, and flips after End and mark.
An OpenGL ICD gives each WGL context a render channel, uploads texture objects,
turns transforms and lights into Celsius state, draws with BEGIN `96h:0DFCh` and
packed indices at `96h:0E00h`, and presents through a class `9Fh` swap and
PCRTC.

Mesa's NV10 driver initializes a context with: notifier, texture (VRAM, GART,
GART) and color (VRAM, VRAM) DMA; `96h:0290h=00100001h`, `96h:03F4h=0`, window
clip rectangle 0 as `07FF0800h` (−2048 to 2047) on both axes and rectangles 1–7
as 0; on class `96h` the flip indices `96h:0120h`–`0128h` = 0, 1, 2; then fog
off, alpha ALWAYS, both texture units off, dither on, blend ONE/ZERO/ADD,
stencil write mask `FFh`, ALWAYS, reference 0, read mask `FFh`, KEEP KEEP KEEP,
SMOOTH, depth LESS with test and write off, POINT_SIZE and LINE_WIDTH 8, FILL
both faces, cull BACK and CCW, texgen and texture matrices off, fog coefficients
1.5 and −0.09 with mode `0802h` and source 2, `96h:03E8h=6`, COLOR_MASK
`01010101h`, default vertex attributes, EDGEFLAG 1 and DEPTH_RANGE 0 and 2^24.

## Verify

The [firmware runner](../../tests/video/nv4_bios_smoke.py) checks pixels, state
or host submission with `--nv15-celsius-class`, `--celsius-array`,
`--celsius-inline-dma`, `--celsius-eye-clip`, `--celsius-local-light`,
`--celsius-fog`, `--celsius-stencil`, `--celsius-combiner`, `--celsius-pipe`,
`--celsius-pipe-array`, `--celsius-pipe-vertex-state`, `--celsius-software`,
`--textured-triangle`, `--multitex-triangle`, the `--surface3d-*` probes and
`--nv15-host-gpu vulkan`. The worked examples follow the [firmware transform and
light vectors](../../tests/video/nv4_bios_smoke.asm), which write fewer words
and rely on the model choices for partial vectors and the combiner default. Its
`TEST_NV15_HOST_COMBINER` block saves and restores combiner state and expects
magenta. Its `TEST_CELSIUS_ARRAY` block checks `MMIO 400E80h = 10Ah` after the
blend methods.

## Model choices

These are choices and limits of the 86Box implementation, not hardware behavior.

- `96h:0D40h`/`0D44h` (COLOR_LOGIC_OP enable and operation) are kept in BLEND bits 16 and 15:12; an operation outside
  `1500h`–`150Fh` is refused. With bit 16 set a draw takes the operation as gfx3d's raster operation of S and D in
  place of the blend, after the dither, before the write mask; the blend equation is then not checked.
- `MMIO 400E70h`–`400E7Ch`, `400E88h`–`400EA8h` and `400F40h`–`400F48h` are
  the method state packed as [Bundle encoding](#bundle-encoding) gives it, and
  a write sets that state; PGRAPH has one set, which the RMs' context switch
  moves. A field two words hold is one value, which the later write
  sets: fog (`400E7Ch` bit 8, `400F44h` bit 31), point parameters (`400E7Ch`
  bit 9, `400F40h` bit 25) and a unit's enable (`400F44h` bit 0 or 14,
  TEX_CONTROL_A bit 30). A code no method value has (stencil op 0 or 9–15, fog
  codes 2, 4 and 6, texgen code 7, polygon mode code 3, cull face code 0) is
  kept and draws as KEEP, no fog, the vertex's coordinate, FILL and no cull. `400E7Ch` bit 4 and `400F48h` bits 16–26 and 28 (class
  `55h`'s) are kept and do nothing. `400F48h` bit 8 is
  BEGIN_END's open flag, which the state methods' warning 4 tests; the
  primitive itself is PIPE `0040h`'s. PIPE `0200h`–`02BFh` is not kept: the
  model keeps the open primitive's vertices untransformed, with the channel
  whose methods left them ([PGRAPH](nvidia-nv15-pgraph.md#model-choices)).
  PIPE `4470h`–`447Fh` is the staging row the light position and spot
  direction methods fill before their last word (envytools'
  `celsius_pipe_junk`); for `56h` and `96h` the bundle commands and the
  copies of the XF mode words into it are not kept (the legacy classes'
  are, [above](#legacy-state-and-vertices)).
- These body values follow envytools and driver behavior and are not measured
  on an NV15: the `96h:0208h` swizzle exponents (23:16, 31:24), the `104h` 32-bit
  target with color code 7, the max mip level (17:14) bits,
  the texture pixel codes, the fog sources and modes, combiner registers Eh/Fh, the `PIPE 6C10h` range scale and the window
  transform formulas.
- Targets: color codes 1–8 draw as the `53h`/`93h` triangles draw them: both
  X1R5G5B5 layouts, R5G6B5, X8R8G8B8, A8R8G8B8, and X1A7R8G8B8 with its top
  byte kept; 16-bit targets with Z16, 32-bit ones with Z24S8.
  `nvSetCelsiusSurfaceFormat` writes code 1 for D3DFMT_X1R5G5B5. Depth
  precision follows the active target format, also after an MMIO restore.
  `96h:0208h` with nonzero bits 7:4 is refused. Codes 9 and `0Ah` (Y8, Y16)
  draw a byte of the colour's blue, and its green and blue bytes, green
  above (gfx3d's B8 and G8B8), as envytools names code 9 B8; their zeta is
  Z24S8 for B8 and Z16 for Y16, by the rule for 16-bit targets, which no
  driver shows, as none writes either code. A refused draw stops the
  channel at the vertex that would draw, inside its primitive (`400F48h`
  bit 8 stays set); the next channel with the same number keeps that open
  primitive (6.50 saves and restores it with the channel's context), and
  its first triangle takes the stopped primitive's vertices (seen in a
  replay of a 6.50 run with a Y8 target, before Y8 drew).
- Class `53h`/`93h` methods `02F8h`/`02FCh` set the clip without envytools'
  data check. Class `53h` pitches and offsets need 32-byte
  alignment. Class `55h` with stencil enabled is unsupported.
- Methods `96h:072Ch`–`0734h` and `96h:1638h`–`1644h` (and the same `56h`
  methods) raise ERROR with `NSOURCE` ILLEGAL_MTHD, as every method outside
  envytools' class model does ([PGRAPH](nvidia-nv15-pgraph.md)). The resource
  managers drop such a method and the channel goes on: 5.32 (NV15) for
  `96h:0134h`, 6.50 and 71.86 (NV15) for it and `56h:0D40h`, 71.84 and 71.89
  (NV10) for `56h:0D40h`. 3.68 and 5.32 replay such a method through PFIFO
  CACHE0 ([PFIFO](nvidia-nv15-pfifo.md#cache0)), `56h:0D40h` and
  `56h:072Ch`–`0734h` among them, on the subchannel their object record
  names. On an empty subchannel the replay raises ILLEGAL_MTHD on class 0,
  the handler finds no object and the channel goes on (traces: subchannel 1
  or 5 on 5.32, 6 or 7 on 3.68). Neither RM sets that word; when it names
  the object's own subchannel (0 in one 3.68 NV10 run), the replay raises the
  same error and the RM replays it for good. The class programs leave out
  the methods those RMs replay (3.68: `56h:0D40h`, `56h:072Ch`–`0734h`;
  5.32: `56h:0D40h`, `48h:0304h`). Before CACHE0 was modelled, every replay
  waited for good.
- Vertex arrays accept types 0, 1, 2 and 4, with packed types 0 and 4 on
  primary and secondary color only. A format word of 0 is accepted for every
  attribute. Quads split into two triangles and a polygon becomes a fan.
- The secondary color's fourth component and the vertex fog are one value
  (`PIPE 442Ch`): `0CE0h`, the fourth float of `0C70h`–`0C7Ch`, and the A byte
  of `0C8Ch` or of a 4-byte secondary array or inline word all write it
  (envytools' MthdCelsiusVtxAttrFloat and MthdCelsiusVtxAttrUByte,
  `celsius_pipe_vtx[11]`); `0C80h`–`0C88h` leave it. Direct3D's fog in the
  specular alpha needs this: `nvSetCelsiusVertexFormat` (XP 29.57) leaves the
  fog array off and `nvCelsiusSetFogMode` sets FOG_COORD 0. With the fog array
  and a 4-component secondary array both on, the arrays end with the fog
  array's value and the inline stream with the secondary's; which lands last on
  hardware is not known.
- `96h:03E8h` bit 0 alone selects bypass, and bits 1 and 2 are ignored. NVIDIA's
  drivers write 0, 1, 2, 3 and 6, with the RHW bit set for every enabled unit,
  so ignoring the bits matches them. Bypass applies rows `0Ch` and `0Dh` as in
  [Transform and window math](#transform-and-window-math), row `0Eh` in place
  of `0Dh` with `MMIO 400F40h` bit 29 (envytools' `pgraph_celsius_xf_bypass`),
  which on `56h`/`96h` only that register's write sets. Lighting with both specular forms, local viewer, the secondary color,
  normalization and vertex weighting (`96h:0328h`) follow
  [Lighting equations](#lighting-equations), lit colors without the rounding.
  Spot lights (mode 3) follow the rule derived from the drivers' words in
  [Lighting equations](#lighting-equations); envytools leaves it out ("XXX
  spotlight") and no hardware run has measured it.
- Texgen makes EYE_LINEAR, OBJECT_LINEAR, SPHERE_MAP, NORMAL_MAP and
  REFLECTION_MAP in T&L as [Transform and window math](#transform-and-window-math)
  gives them; the emboss map keeps the vertex coordinate. NVIDIA's Direct3D
  driver (`nvSetCelsiusTextureState`) writes NORMAL_MAP, EYE_LINEAR with planes
  (1,0,0,0), (0,1,0,0), (0,0,1,0) and REFLECTION_MAP for D3DTSS_TCI
  CAMERASPACENORMAL, CAMERASPACEPOSITION and CAMERASPACEREFLECTIONVECTOR, and
  EYE_LINEAR with D3D's user clip planes as planes. The
  selected texture matrix applies before S/T are divided by Q. Transform and
  lighting use host floating point, not the measured fixed-point arithmetic.
  Matrix rows, light vectors, material and viewport commit per word instead of
  per row or triple; only the light position is staged. NVIDIA's drivers write
  whole vectors, except the lone `96h:04FCh` into unused row `13h`.
- Window primitives are clipped to DEPTH_RANGE with gfx3d's clipper, where Z,
  colours and fog are linear and texture coordinates are cut
  perspective-correct; a polygon with a vertex that is not finite is dropped.
- Transformed triangles are clipped against four homogeneous target planes
  before the W divide, carrying color, fog and texture through edge
  intersections. Unbounded projected vertices never become integer scanline
  bounds before clipping. The window clip rectangles clip through gfx3d,
  all eight; equal rectangles clip as one. A rectangle covers pixels 2048 + left to
  2048 + right inclusive. VIEWPORT_CLIP_MODE 1 is taken as excluding the
  rectangles, which no traced driver sends.
  The target clip (`96h:0200h/0204h`) takes bit 15 as a sign (no NVIDIA driver
  sets it). It is kept with the channel's Celsius state and is visible at
  `MMIO 400550h`–`40055Ch` for the channel in `CTX_USER`.
- TEX_FORMAT bits 27 and 31 wrap S and T cylindrically under any wrap mode, on
  the vertices before clipping, as the legacy classes' bits do with mode 1
  (one shared rule, `nv_texture_cylindrical`); texture coordinates are taken
  after the divide by Q.
- Textures decode only the listed pixel codes. A disabled unit keeps its own
  sampler index, so unit 1 alone
  still resolves its coordinates and texture. The level count is TEX_FORMAT
  bits 15:12 (at least 1), limited to the full chain and to MAX_LOD + 1.
  MIN_LOD, at most the last level, holds the biased level of detail to at
  least it before the magnify filter is chosen, as GL_TEXTURE_MIN_LOD does
  (gfx3d's `min_lod`): a magnified draw under MIN_LOD 1 or more samples that
  level with the minify filter. Whether the chip chooses the filter before
  or after the hold is not known; Mesa's nouveau sends GL_TEXTURE_MIN_LOD.
- Stored and not applied: TEX_ENABLE ANISOTROPY (5:4; gfx3d has no
  anisotropic filter), `0290h` CONFIG bits other than 16 (stencil write, bits
  8–12, 20 and 24), and XF_NOP/XF_SYNC (`0CF8h`/`0CFCh`), whose PIPE staging words `4478h`
  and `447Ch` are not mapped.
- A texture outside VRAM's linear map is fetched through its DMA object into
  memory of its own. That memory stays the same until no held draw samples
  it, so a held draw samples its own texture after later draws fetch others.
  This applies to NV3's and NV4's Direct3D classes too. On NV4 and later a
  texture in system memory is kept across draws, up to 64 textures and
  64 MB, keyed by its DMA object, offset and size. Each draw compares it
  with the RAM it came from (through the GART), where the processor sees
  that RAM, and fetches it again only when the bytes differ; a texture kept
  this way keeps its identity, so a renderer that copies textures does not
  copy it again. XP's 72.14 drew 3DMark2000's textures 42.9M times on the
  TNT, and 0.67% of them had changed. While a trace records or replays the
  board's inputs, every draw fetches. Check: `3d:DMA texture cache`, textures
  A, B and A again keep A's copy, and A rewritten is copied anew.
- Fog follows [Fog equations](#fog-equations) in both modes; `0802h/0803h`
  act as `0800h/0801h`. Fog is applied after the combiners only when no
  combiner method has been written.
- Until a combiner method is written, the fragment color is the primary color
  modulated by the textures. The blend equations draw as gfx3d's blend
  operations, MIN and MAX without the factors as in GL; NVIDIA's Direct3D
  driver (`nvSetCelsiusMiscState`) writes D3DRS_BLENDOP into `0350h` through a
  table. The constant factors (codes `0Ch`–`0Fh`) weigh by BLEND_COLOR
  (gfx3d's `blend_color`): the 5.32 GL ICD's glBlendFunc (`sub_69529350`) sends
  GL's `8001h`–`8004h` and its glBlendColor (`sub_69529090`) `034Ch` as
  A8R8G8B8, each channel clamped to [0, 1] and taken as c × 255 + 0.5; the
  Direct3D driver sends no constant factor. BLEND bits 2:0 of 5 and 6 draw as Kelvin's signed equations,
  gfx3d's signed reverse subtract and add: the source a two's complement byte taken from or added to the
  destination, the factors unread; no NV10 reading of them is known. A draw with code 7, or with a texture format
  it cannot decode, is refused. The combiner mux tests spare0 alpha ≥ 0.5 with
  `96h:0284h` bit 27 set and its lowest bit with it clear (gfx3d's `mux_lsb`).
  NVIDIA's drivers program the combiners at context setup and never use the
  mux; the OpenGL ICD sets bit 27, the Direct3D driver clears it.
- Polygon offset goes to gfx3d's `depth_bias` (UNITS, rounded, one stored
  depth step each) and `depth_slope_bias` (FACTOR). A polygon drawn as lines
  or points weighs FACTOR by the polygon's own greater depth step, which its
  lines and points take as gfx3d's `depth_slope`.
- Points draw as squares, sized as [Points and lines](#points-and-lines)
  says, at least one pixel; lines with the programmed width. LINE_SMOOTH and
  POLYGON_SMOOTH draw through gfx3d's `smooth`: each pixel's alpha weighed by
  the share of a 4 x 4 grid of samples the line's rectangle or the triangle
  holds, as OpenGL applies a smoothed primitive's coverage; an outline's lines
  take LINE_SMOOTH. The grid and the rounding are gfx3d's, not the chip's,
  which is not known. NVIDIA's OpenGL driver sends GL_LINE_SMOOTH and
  GL_POLYGON_SMOOTH to `0320h` and `0324h` (5.32), its Direct3D driver
  EDGEANTIALIAS to `0320h` (`nvSetCelsiusMiscState`, XP 29.57). POINT_SMOOTH
  is stored and not applied: the OpenGL driver sends GL_POINT_SMOOTH to
  `031Ch`, the Direct3D driver POINTSPRITEENABLE, so which the chip draws is
  open. A triangle in POLYGON_MODE LINE or POINT for its facing, after
  culling, draws the edges or vertices whose edge flag is set as lines or
  points. Quads hide the diagonal of their two triangles and a POLYGON its
  fan's inner edges; its last fan triangle draws at END, which closes it.
  Edges that clipping adds are not drawn (an open check). A new channel's
  edge flag is 0: nouveau's context zeroes PIPE `0040h`–`004Fh`, the flag at
  `0044h`. No driver relies on it. NVIDIA's Direct3D driver writes only FILL
  (`CAAState__CelsiusImageModeTexBlt`). NVIDIA's OpenGL driver (5.32) keeps
  GL's flag, 1 in a new context, and sends it as EDGEFLAG with the current
  attributes at its first state validation and with each glEdgeFlag. Mesa
  writes glPolygonMode and EDGEFLAG 1 at setup.
- The flip wait `96h:0130h` succeeds only with data 0 while the read and
  write indices differ; otherwise PFIFO retries it. What nonzero data does is
  unknown: envytools leaves `0130h` untested and no traced driver sends
  anything but 0, so no guest can show it.
- Legacy classes do not use the [NV10 translation](#legacy-arithmetic-on-nv15).
  Class `55h` reads PREVIOUS as the translation does, texture 0 in stage 0,
  on NV4 and NV5 too. A MAP 6 stage writes its sum and the readers of that
  spare0 part, the stage 1 mux included, take its complement. Class `54h`
  functions 5 and 6, and a class `55h` MAP 5 mux, test the alpha's MSB or,
  with BLEND bit 5 clear (MASK_BIT 1), its LSB, as the translation's bit 27
  does; no traced driver asks for the LSB. MODULATE
  uses Av for a texture without alpha. The other functions follow the table.
  DECAL once kept Av, and 3DMark2000's smoke puffs (A4R4G4B4 texels fading
  in alpha) drew as opaque squares on the TNT. DECALMASK, MODULATEMASK and
  ADD go through the class `55h` combiner, which can pair those colours with
  Av. CONTROL
  ORIGIN CORNER puts pixel centres at +0.5, CENTER at integers.
- Drawing: triangles go through the gfx3d bridge to gfx3d's software
  pipeline or to the host GPU backend chosen once per board (see
  [Verify](nvidia-nv15.md#verify)); there is no other renderer.
- On a host GPU no method of `54h` or `55h` gives VRAM back to the CPU, as
  for the 2D classes: drawing stays with the GPU until a CPU or scanout read,
  or a DMA texture fetched from VRAM, synchronizes its bytes.
- Sources: [Celsius methods and PIPE map](../../src/video/nvidia/vid_nv_celsius.c) · [Vertex transform](../../src/video/nvidia/vid_nv_celsius_xf.c) · [Combiner register decoding](../../src/video/nvidia/vid_nv_combiner.c) · [Legacy classes 54h and 55h](../../src/video/nvidia/vid_nv_d3d.c) · [The gfx3d bridge](../../src/video/nvidia/vid_nv_gfx3d.c)

## Open hardware checks

- How a target selects Z16 or Z24S8 on NV15, and `96h:03E8h` values other than 0
  and 3 (the method controls several XF bits; NVIDIA's drivers also write 1, 2
  and 6).
- Window transform footprint, rounding, Z and guard-band clipping, and negative
  or special W. Whether DEPTH_RANGE cuts geometry or pixels, the fill convention,
  winding sign and the pixel center.
- The fog functions' precision (the shapes follow from both drivers'
  constants), the meaning of the `0802h/0803h` variant, and which byte of
  `96h:02A8h` is red on hardware.
- Matrix-control combinations, transform and lighting precision, vertex state and
  texgen modes, packed and compressed texture formats, all sampler and blend
  modes, raster edge and dither rules, PIPE save coverage and timing. A completed
  Windows benchmark shows which paths a driver uses, not that each mode matches.
- Texture format bits 4:3 and 6:5 (compare the DX6 origin fields),
  TEX_CONTROL_C, the TEX_ENABLE CULL field, and the meaning of the level
  count versus MAX_LOD. Whether the cylindrical wrap of bits 27 and 31 needs
  wrap mode 1 on Celsius as the legacy translation does.
- Texture codes `03h`, `08h`–`0Ah` and `14h`–`18h`; L8's alpha (1 here); DXT block
  order; palette DMA selection and entry format; cube face alignment;
  the border color of CLAMP_TO_BORDER and GL_CLAMP; color-key filtering at a keyed texel's edge
  and TEX_ENABLE CULL 4.
- `96h:0290h` bits, `96h:0238h`, `96h:03F0h`, `96h:03F8h`, `96h:0114h`, `96h:0CF4h`, the
  RC_FINAL1 bits 6:5 (bit 5 as the model reads it above), VIEWPORT_CLIP_MODE semantics.
  The legacy translation suggests meanings: `0290h` bits 0 and 12 fill the
  CONFIG_A and RASTER bits of CONTROL's stencil write and FLOAT Z (bit 16, Z
  perspective, is the W buffer). The combiner's bit 27 receives the `54h`
  mask-bit MSB flag; the model takes it as the mux select, the alpha MSB (1) or
  LSB (0), which no guest has shown on the chip yet. NVIDIA's drivers never write `03F8h`, `0114h`
  or `0CF4h`; they write `03F0h` = 3 and `0238h` = 0 (Direct3D), RC_FINAL1 bits 6:5 = 0 and
  mode 0, and never enable the mux. Searched for `0114h`, `0238h`, `03F0h` and
  `03F8h`: envytools rnndb (`nv10_3d.xml` names `03F0h` UNK03F0 and `03F8h`
  ZCLEAR_ENABLE on NV17 only, and has no `0114h` or `0238h`), envytools hwtest
  (storage and value checks only) and Mesa's nv10 driver (writes none of them).
- Legacy classes on NV15: what TEXTURELOD does, how FLOAT Z is stored,
  what transform rows `0Dh` and `0Eh` hold for ORIGIN CORNER and CENTER, and
  whether a 2048 bias applies to SX/SY. The texel alpha of a texture format
  without alpha.
- What PGRAPH reads or writes through the state DMA (`96h:0190h`). NVIDIA's
  Direct3D driver binds a class `03h` object spanning VRAM, the Windows 98
  OpenGL ICD (66.94) a 420-byte class `03h` buffer in system memory, and the
  XP ICD (71.89) none.
- The spot curve (derived from the drivers' words, with t held at 1) and the exact specular approximation on NV15.
- Whether NV15 traps `96h:072Ch`–`0734h` and `96h:1638h`–`1644h` as software
  methods. envytools' hwtest expects ILLEGAL_MTHD for them (its `invalid`
  subtest sends every method outside the class model to the chip); on which
  chips it ran is not recorded. NVIDIA's drivers write both: Direct3D (45.23, 71.84) `072Ch`–`0734h`
  = 0, 0, ±1.0 at setup; OpenGL (66.94, 71.89) `1638h`–`1644h` with the window
  height as a float in `163Ch`.
- DMA class and limit rules for `96h:018Ch/0190h`; the batch first-index width
  (rnndb 15:0, Mesa writes up to 23:0).
- Whether the dither applies before the logic op, as OpenGL orders them.
- The size of a polygon offset unit (OpenGL's r): taken as one stored depth
  step, which Mesa's unscaled UNITS imply; not measured.
- Whether LINE and POINT polygon modes draw the edges and vertices that
  clipping adds.

## Sources

- [envytools nv10_3d.xml](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml): Celsius method names, offsets and fields.
- [envytools nv_3ddefs.xml](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv_3ddefs.xml): enums for formats, filters, wraps, primitives, combiners and GL values.
- [envytools nv4_3d.xml](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv4_3d.xml): classes `53h/54h/55h` and their NV10 variants.
- [envytools pgraph_class_celsius.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_celsius.cc): method lists of `56h/96h`, value checks, warnings, bundle and PIPE effects.
- [envytools pgraph_celsius.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_celsius.c): bundle command injection and vertex format fix-up.
- [envytools pgraph_celsius_xfrm.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_celsius_xfrm.c): transform, texgen, fog, point size and lighting model.
- [envytools pgraph_state.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_state.cc): MMIO bundle registers and PIPE load order.
- [envytools pgraph_class_surf.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc): surface format, pitch and offset rules.
- [envytools pgraph_class_d3d56.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_d3d56.cc): `54h/55h` value checks and NV4 vertex storage.
- [envytools pgraph_class_emu_d3d56.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_emu_d3d56.cc): NV10 translation of `54h/55h` methods into combiner, CONFIG_A, RASTER and CONFIG_C state.
- [envytools pgraph_d3d_nv3.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_d3d_nv3.c): SX/SY float to 12.4 fixed-point conversion.
- [envytools pgraph_class_clip.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_clip.cc): RT_HORIZ/RT_VERT clip storage and validity.
- [Mesa nv04_state_raster.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv04_state_raster.c) and [nv04_render.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv04_render.c): legacy CONTROL and BLEND words, vertex coordinates.
- [DirectX 5 D3DTEXTUREBLEND](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/d3dimref_7fs4.htm): texture function definitions.
- [envytools pgraph_mthd.h](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd.h), [pgraph_mthd_misc.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd_misc.cc), [pgraph_mthd_grobj.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd_grobj.cc): NOP, NOTIFY, WARNING, STATE, flip and DMA binding rules.
- [envytools pgraph.h](https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h) and [pgraph_grobj.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_grobj.c): NV11/NV15 predicates and the zeta-format rule.
- [nouveau gr/nv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c): PIPE save and restore order, initial PIPE values, NV17 software methods.
- [nouveau gr/nv15.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv15.c): classes NV15 exposes.
- [Mesa nv10_context.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_context.c): context initialization sequence.
- [Mesa nv10_state_fb.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_fb.c): render target, viewport 2048 bias, window clip.
- [Mesa nv10_state_tnl.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_tnl.c): lights, materials, shininess and spot coefficients, fog coefficients, matrices.
- [Mesa nv10_state_tex.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_tex.c): texture format, enable, filter, rectangle and texgen words.
- [Mesa nv10_state_frag.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_frag.c): combiner words for texture environments and the final combiner.
- [Mesa nv10_state_raster.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_raster.c) and [nv10_state_polygon.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_state_polygon.c): blend, logic op, stencil, line width and point size encodings.
- [Mesa nv10_render.c](https://android.googlesource.com/platform/external/mesa3d/+/refs/tags/android-10.0.0_r1/src/mesa/drivers/dri/nouveau/nv10_render.c): vertex formats, batch and index encodings.
- [xf86-video-nouveau nv10_exa.c](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nouveau/dist/src/nv10_exa.c): compositing through Celsius, texture and target codes, combiner words.
- [Bochs geforce.cc](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/display/geforce.cc): independent model of the 2048 window offset, texture formats, palettes and cube maps.
- [NV_register_combiners](https://registry.khronos.org/OpenGL/extensions/NV/NV_register_combiners.txt): combiner arithmetic, mappings and final combiner.
