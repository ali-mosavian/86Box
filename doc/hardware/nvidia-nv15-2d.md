# NV15 2D object programming

[Overview](nvidia-nv15.md) · [Bus and memory](nvidia-nv15-bus.md) · [Display](nvidia-nv15-display.md) · [PFIFO and DMA](nvidia-nv15-pfifo.md) · [PGRAPH](nvidia-nv15-pgraph.md) · [Celsius 3D](nvidia-nv15-celsius.md) · [Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

PGRAPH, the graphics engine, draws 2D through objects. A driver creates an
object instance in PRAMIN, names it by a handle in the channel's RAMHT, binds
it to one of eight subchannels with method `0000h` and then sends methods to
that subchannel. The object's class fixes what each method does. This chapter
describes every 2D and memory-transfer class that NV15 PGRAPH accepts: the
shared pixel pipeline, each class's methods, and complete programming
sequences. It relies on the [PFIFO chapter](nvidia-nv15-pfifo.md) for
channels, RAMHT, pushbuffers and the DMA object format, on the [PGRAPH
chapter](nvidia-nv15-pgraph.md) for the registers that hold 2D state,
interrupts and context switching, on the [bus and memory
chapter](nvidia-nv15-bus.md) for VRAM and tile regions, and on the [display
chapter](nvidia-nv15-display.md) for scanout. The 3D classes (`53h`–`56h`,
`93h`–`96h`) are in the [Celsius chapter](nvidia-nv15-celsius.md). The board's
TV encoder and video-in chips are out of scope.

For a first driver, use one channel, one linear RGB565 target and source-copy
operations. Add masking, blending, tiling and overlapping source and
destination only after that works.

## Concepts

### Objects, handles and binding

| Term | Meaning |
| --- | --- |
| Class | Number that selects an object type, for example `62h` for a surface pair. |
| Object | A 16-byte instance in PRAMIN. Its words become PGRAPH's context words when the object is bound to a subchannel. |
| Handle | The driver's 32-bit name for an object in RAMHT. |
| Method | Byte offset `0000h`–`1FFCh` in the object's 8 KiB method space, written through PIO or a pushbuffer. |
| Context object | An object that holds state used by other objects: surfaces, clip rectangle, pattern, ROP, beta, BETA4, chroma key and DMA objects. |
| Source object | An object that produces pixels or bytes: solid shapes, GDI, blit, image uploads, scaled image, DVD blend and M2MF. envytools calls these source objects; this page also calls them drawing objects. |
| Binding | Writing a context object's handle to a bind method of a source object. |
| NULL | Class `30h`. Binding it to a bind method disconnects that input. |

A bind method takes a handle. PFIFO resolves the handle of every method in
`0180h`–`01FCh` through RAMHT, as it does for method `0000h`, and hands the
16-bit instance to PGRAPH; a missing handle is a CACHE error (PFIFO chapter).
PGRAPH reads the class at the instance. A context bind expects the right
class or `30h` (a wrong class is described below). It sets the source object's bound bit for that input, or
clears it for `30h`, in the active context word, in the subchannel's cached
copy and in the object's PRAMIN instance, so the binding survives a context
switch. A DMA bind stores the DMA object's instance in context word B or C.

Binding copies no state. PGRAPH keeps one copy of each piece of 2D state: one
user clip rectangle, one ROP, one pattern, one beta, one BETA4, one chroma key
and one set of surfaces. A context object's methods write that copy directly.
Two ROP objects therefore share the ROP register: the last `43h:0300h`
written wins, whichever object is bound. The source classes keep their own
methods' values (colours, points, sizes, clips, an image's progress) in PGRAPH
registers too, not in the object: two objects of a class in one channel share
them ([Where the shared state lives](#where-the-shared-state-lives)). Context
switching between channels saves and restores all of it (PGRAPH chapter).

NV15 accepts two styles of source object. NV1/NV3-style classes (`1Ch`–`1Fh`,
`21h`, `36h`, `37h`, `4Bh`) bind separate destination and source surface
objects (`58h`, `59h`), the NV1-style chroma key `17h` and pattern `18h`, and
accept operations 0–2. NV5-style source objects (`4Ah`, `5Ch`–`5Fh`,
`60h`, `61h`, `63h`–`66h`, `76h`, `77h`, `7Bh`, `89h`, `8Ah`, `9Fh`) bind one
surface-pair object and select one of six operations with an OPERATION
method; the NV4-numbered classes among them use this style from NV5 on. NV4's
separate operation objects do not exist on NV15; from NV5 on, class numbers
`64h`, `65h` and `66h` are image classes.

The context-object binds and the OPERATION method of the NV5-style classes run
in hardware only when PGRAPH `DEBUG_3` (`MMIO 40008Ch`, envytools' DEBUG_D)
bit 29 (binds) and bit 30 (OPERATION) are set. Otherwise they are invalid
methods and trap to the driver, which then patches the object words itself. A
DMA or context bind of the wrong class raises an error interrupt (`NSOURCE`
DATA_ERROR) when `DEBUG_3` bit 23 is set; with bit 23 clear PGRAPH accepts it
like a bind of the right class (envytools). `DEBUG_3`, the interrupt
registers and the trap registers are in the
[PGRAPH chapter](nvidia-nv15-pgraph.md#debug-and-configuration).

```text
 context objects          bind method               source objects
 (one copy of state)      on the source object      (draw pixels or bytes)
+--------------------+                            +----------------------+
| 03h/3Dh DMA        |--- 0180h notifier -------->| 5Ch 5Dh 5Eh solid    |
| 57h chroma key     |--- CHROMA ---------------->| 4Ah GDI              |
| 19h user clip      |--- CLIP ------------------>| 5Fh 9Fh blit         |
| 44h pattern        |--- PATTERN --------------->| 61h 65h 8Ah IFC      |
| 43h ROP            |--- ROP ------------------->| 60h 64h IIFC         |
| 12h beta           |--- BETA1 ----------------->| 76h 66h SIFC         |
| 72h BETA4          |--- BETA4 ----------------->| 7Bh TFC              |
| 42h 62h surfaces   |--- SURFACE --------------->| 77h 63h 89h SIFM     |
| 52h swizzled       |--- SURFACE (IIFC/TFC/SIFM)>| 38h 88h DVD          |
| 02h/3Dh DMA        |--- 0184h image/LUT/font -->| 39h M2MF             |
+---------+----------+                            +-----------+----------+
          |                                                   |
          | 0300h and later methods                           | 0300h and later
          v write the shared PGRAPH state                     v methods draw
 MMIO 400534h-400830h, 400640h-4006A0h,          destination surface in VRAM
 400900h-4009FCh (PGRAPH chapter)                (through the tile regions)
```

Bind offsets of the NV5-style source objects, DVD and M2MF:

| Class | Notifier | Chroma `57h` | Clip `19h` | Pattern `44h` | ROP `43h` | Beta `12h` | BETA4 `72h` | Surface | Other DMA |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `5Ch`, `5Dh`, `5Eh` | `0180h` | — | `0184h` | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | — |
| `4Ah` | `0180h` | — | — | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | `0184h` fonts |
| `5Fh`, `9Fh` | `0180h` | `0184h` | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | `019Ch` | — |
| `61h`, `65h`, `8Ah` | `0180h` | `0184h` | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | `019Ch` | — |
| `60h`, `64h` | `0180h` | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | `019Ch` | `01A0h` | `0184h` palette |
| `76h`, `66h` | `0180h` | `0184h` | — | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | — |
| `77h`, `63h`, `89h` | `0180h` | — | — | `0188h` | `018Ch` | `0190h` | `0194h` | `0198h` | `0184h` image |
| `7Bh` | `0180h` | — | — | — | — | — | — | `0184h` | — |
| `38h`, `88h` | `0180h` | — | — | — | — | — | — | — | `0184h` overlay, `0188h` input, `018Ch` output |
| `39h` | `0180h` | — | — | — | — | — | — | — | `0184h` input, `0188h` output |

The NV1/NV3-style binds are listed with each class below.

### What the resource managers let a channel hold

NVIDIA's resource managers refuse some classes in a channel that already
holds another, whatever PGRAPH could do with both. XP 29.57's `grCreateObj`
keeps a bit per channel for a slot that a class's declaration names, and
refuses a class whose slot is taken. The class programs (nvclass, one channel)
saw these, with the status each RM returns:

| Refused | While the channel holds | 3.68 | 5.32 | 6.50 | 71.84, 71.86, 71.89, 72.14 |
| --- | --- | --- | --- | --- | --- |
| `58h` | `42h` | 5 | 5 | 6 | `02010106h` |
| `17h`, `18h` | `57h`, `44h` | — | — | 6 | `02010106h` |
| `5Bh` | `42h` and `5Ah` | taken | — | 6 | `02010106h` |
| `88h` | `38h` | — | 5 | 6 | `02010106h` |
| a second `38h` | `38h` | 5 | — | — | — |
| `93h` | `5Ah` | — | 5 | 6 | `02010106h` |
| `53h` | `93h` | — | 5 | 6 | `02010106h` |

The last column holds what any of those RMs returned (`17h` and `18h` were
tried on 71.84 and 72.14 only). Those RMs keep, per channel, one bit for each
kind of context object and refuse a second object of a kind with
`02010106h`, whatever its handle; the free clears the bit (Linux 71.86
`nv004150rm`, `nv004152rm`, with one class-to-kind map per chip family,
`nv004046rm`-`nv004048rm`). The kinds: `12h`; `72h`; `17h`, `57h`; `18h`,
`44h`; `19h`; `43h`; `38h`, `88h`; `42h`, `58h`, `59h`, `62h`; `53h`, `5Ah`,
`5Bh`, `93h`; `52h`, `9Eh`. It is not a resource running out: each of the 91
`02010106h` refusals of a full class-program run (NV4 to NV15, Win98, XP and
Linux) came while the channel held an object of the same kind, and with each
case's objects freed when it ends only cases that ask for two of a kind are
refused (`1Fh` blits with `58h` and `59h`, `48h` with `5Ah` and `5Bh`). Those
cases now free the first surface once it is bound: the bind and the surface's
PGRAPH state stay, the free clears the kind bit, and none is refused. On
the GeForce 256, 3.68 gives `93h` beside `5Ah` and `5Bh`, and `53h` beside
`93h`. `42h` is refused once `58h` exists, too
(3.68, status 5). The 71.x and 72.x RMs refuse `66h`
and `76h` with `0Bh`, as they refuse every class their lists leave out
(below); 3.68, 5.32 and 6.50 allocate them. A case that needs
the NV1-style surfaces or the other DVD class runs in a channel of its own
or frees the conflicting object first.

No RM grants classes `80h`-`87h` in a channel: to the RMs they are devices
(NV01_DEVICE_0-7). 3.37, 3.43, 3.68, 5.32 and 6.50 refuse them with 4, 71.84 with
`0Bh` and Linux 71.86 with `08010108h`. On XP, 29.57 and later rewrite them
before their RM sees the call: the display driver's allocation escape
(`702Bh`) changes the class to `FFh` and writes its device reference through
the caller's parameter pointer (`nv4_disp` 72.14 `38DE3h`-`38DFBh`, 71.89
`38DC3h`-`38DDBh`). A null pointer stops Windows there: stop `1000008Eh`,
`C0000005h` at `nv4_disp`+`28DF9h` with ECX 0 on 72.14, from the minidump. With a
pointer, 72.14 and 71.89 return `1Dh`. So `85h`, `82h` and `87h`, the alternate IDs
of `DEBUG_3` bit 16 ([PGRAPH](nvidia-nv15-pgraph.md#how-the-class-selects-behaviour)),
cannot be reached through NVIDIA's drivers.

The slots are per channel: two channels each hold a `38h` on every RM tried
(3.68 and 6.50 on NV4, 71.84 on NV5, 71.89 on NV10, 5.32, 6.50 and 71.86 on
NV15). A channel's DVD methods sent before another channel's DVD draw, and
its `033Ch` OVERLAY_POINT sent after, still draw its own picture: the DVD state
goes with the channel through the context switch (nvclass
`38-chan-split-dvd`).

Which classes a channel can hold at all is a list per chip family in each RM:
32-bit words with the class in bits 15:0, the slot kind in 23:16 and the
engine in 31:24 (29.57's `classBuildDB` builds its class database from them;
its PDB names the HAL module descriptors that point at them). The lists were
read from the 5.32, 6.50, 29.57, 30.82, 45.23 and 71.84 binaries and Linux
71.86. 3.68 keeps one table of 20-byte records for every chip, which ends at
`95h`. A class missing from the list is refused with the status each RM gives
a class it does not know: 4 (3.68, 5.32), 5 (6.50), `0Bh` (71.84, 71.86; 71.89
and 72.14 return the same, their binaries were not read). 3.68 refuses a class
its table holds but the chip lacks with 5 (`56h` and `63h`-`66h` on NV4,
`56h` on NV5). The nvclass `rm` census matches the lists on every cell:

| Class | Left out of | Refused on |
| --- | --- | --- |
| `10h`, `11h`, `13h`, `15h` | every list | NV4-NV15, every RM |
| `79h`, `98h`, `99h` | every list | NV4-NV15, every RM |
| `9Eh` | every NV4-NV15 list: only the NV20 and later lists hold it (beside `97h` on NV20); NV10 and NV15 get `52h` | NV4-NV15, every RM |
| `7Ch`, `96h`, `9Fh` | the NV4, NV5 and NV10 lists and 3.68's table; NV15's and later lists hold them | NV4, NV5, NV10 |
| `63h`-`66h` | the NV4 lists; NV5's and later hold them | NV4 |
| `36h`, `66h`, `76h` | every 71.84 and 71.86 list; 3.68 to 45.23 hold them | NV4-NV15 under 71.x and 72.x |

The 71.x lists also drop `50h` and `51h`, which the census does not ask for.

### Object context words

A PGRAPH object is four words in PRAMIN. Binding it to a subchannel loads
them into PGRAPH as context words A (`+00h`), B (`+04h`), C (`+08h`) and T
(`+0Ch`), plus word I, the instance number. The
[PGRAPH chapter](nvidia-nv15-pgraph.md#objects-and-classes) gives their bit
layout and the color-format codes. The 2D fields are:

| Word | Bits | 2D meaning |
| --- | --- | --- |
| A | 7:0 | Class |
| A | 12, 13, 14 | Chroma key, user clip, swizzled surface attached |
| A | 17:15 | OPERATION value |
| A | 21:20 | COLOR_CONVERSION value plus one (envytools); 0 means no such method has run |
| A | 24 | PATCH_VALID (NV4 meaning; see the PGRAPH chapter) |
| A | 25–30 | Surface 1, surface 2, pattern, ROP, beta, BETA4 attached |
| B | 1:0 | MONOCHROME_FORMAT value |
| B | 13:8 | Color-format code (not the method value; see [Color formats](#color-formats)) |
| B | 31:16 | Notifier DMA instance |
| C | 15:0, 31:16 | First and second DMA instance |

A driver can preset these fields in the PRAMIN instance; method `0000h`
loads them. The active words are at `MMIO 40014Ch`–`40015Ch` and each
subchannel's cached copy at `MMIO 400160h`–`4001FCh`.

### Surfaces and pixel addresses

A surface is a rectangle of pixels in VRAM described by a DMA object, an
offset, a pitch and a format. The surface objects load PGRAPH's surface
arrays: index 0 is the 2D destination, 1 the 2D source, 2 and 3 the 3D color
and zeta surfaces, 4 the DVD output and 5 the swizzled surface.

| Field | Source | MMIO |
| --- | --- | --- |
| Base | DMA object: `(DMA+08h & FFFFF000h) \| DMA+00h[31:20]` (first page entry plus the adjust) | `400658h + 4*index` |
| Limit | `DMA+04h \| 0Fh`; bit 31 set when NULL is bound | `400684h + 4*index` |
| Offset | Surface object offset method | `400640h + 4*index` |
| Pitch | Surface object pitch method (no pitch for index 5) | `400670h + 4*index` |
| Format | Surface object format method, one 4-bit code per index | `400724h` bits `[4*index+3:4*index]` |
| Swizzle exponents | `52h:0300h` | `4006A0h` |

A linear pixel is at `base + offset + y*pitch + x*bytes_per_pixel`. The access
must lie within the limit: `offset + y*pitch + x*bytes_per_pixel` plus the
pixel size, minus one, must not exceed it. The address then passes through
PGRAPH's tile regions at `MMIO 400B00h` ([bus and memory
chapter](nvidia-nv15-bus.md)). A surface's DMA object must target VRAM
(`DMA+00h[17:16] = 0`) and be class `3Dh`; a source surface may also use a
read-only `02h` object. PGRAPH reads the destination for ROPs, blending and
keys, so a write-only `03h` object is not accepted as a destination.

PGRAPH records which surface parts have been programmed in `MMIO 400714h`:
a surface DMA bind sets bit `index`, and the pitch method sets bits 8 and 9
(PGRAPH chapter). The model refuses to draw until the destination DMA bit
and bit 8 are set, or bit 5 alone for a swizzled destination
([Model choices](#model-choices)).

### Swizzled surfaces

A swizzled surface (`52h`) stores a power-of-two image in Morton order, as
textures do. Its width is `1 << U` and height `1 << V`, where U and V come
from `52h:0300h`. The texel index interleaves the X and Y bits while both
axes still have bits: X bit `n` goes to index bit `2n` and Y bit `n` to
`2n+1`. The longer axis then appends its remaining bits above. The byte
address is `base + offset + index*bytes_per_pixel`. Swizzle layout is
independent of the tile regions. A 4×2 image separates this compact
rectangular layout from square tiles with unused slots:

```text
          x=0  x=1  x=2  x=3
   y=0     0    1    4    5      index bit 0 = x0, bit 1 = y0, bit 2 = x1
   y=1     2    3    6    7      texel (2,0) has index 4
```

In an 8×8 image, texel (3,2) has X bits 011 and Y bits 010, so its index is
`1 + 4 + 8 = 13` and it sits at byte 26 (`1Ah`) of an RGB565 surface.

### Pixel pipeline

Every source object feeds the same pipeline. envytools gives the order:
source, clip, color conversion, then either the bitwise path (ROP, then chroma
key) or the blending path, then dither and the destination write.

```text
+------------------------+
| source pixel           |  solid color, CPU stream (IFC, SIFC, TFC, GDI),
|                        |  palette lookup (IIFC), VRAM (blit), DMA (SIFM)
+-----------+------------+
            v
+------------------------+  user clip 19h if bound, object clip (GDI, SIFC,
| clip tests             |  SIFM, TFC), surface bounds; a clipped pixel is
|                        |  skipped but the source still advances
+-----------+------------+
            v
+------------------------+
| convert to internal    |  per the object's color format
| color                  |
+-----------+------------+
            v
      OPERATION value
   0, 1, 3  |          2, 4, 5
    +-------+------------------+
    v                          v
+-------------------+  +-------------------+
| ROP3 of P, S, D   |  | blend with beta   |
| (operation 1)     |  | (2) or BETA4      |
| chroma key test   |  | (4, 5)            |
+-----------+-------+  +---------+---------+
            +--------------------+
            v
+------------------------+
| dither or truncate     |  COLOR_CONVERSION, where the class has it
+-----------+------------+
            v
+------------------------+  base + offset + y*pitch + x*Bpp, limit check,
| destination write      |  PGRAPH tile regions
+------------------------+
```

### Color formats

NVIDIA names list fields from the most significant bit down. X marks bits
that are ignored on input. Formats with a 16-bit or wider prefix (`A16`,
`X16`, `X17`, `X24`) are 32-bit method words that carry a smaller pixel in
their low bits.

A COLOR_FORMAT method never holds the channel. A value outside the class's
range is a data error (DATA_ERROR under DEBUG_3 bit 20), and PGRAPH still
decodes the value's low bits and stores the format they select, or the
invalid format 0 for a code without one: four bits on the solid and GDI
classes, three on the images and stretched images, three on the TNT's scaled
images and four on the GeForce's (envytools' MthdSolidFormat, MthdIfcFormat
and MthdSifmFormat).

| Format | Size | Layout |
| --- | --- | --- |
| Y8 | 8 | Y `[7:0]` |
| Y16 | 16 | Y `[15:0]` |
| Y32 | 32 | Y `[31:0]` |
| R5G6B5 | 16 | R `[15:11]`, G `[10:5]`, B `[4:0]` |
| A1R5G5B5, X1R5G5B5 | 16 | A or X `[15]`, R `[14:10]`, G `[9:5]`, B `[4:0]` |
| A8R8G8B8, X8R8G8B8 | 32 | A or X `[31:24]`, R `[23:16]`, G `[15:8]`, B `[7:0]` |
| X1A7R8G8B8 | 32 | X `[31]`, A `[30:24]`, R, G, B as above (layout from the name) |
| A16R5G6B5, X16R5G6B5 | 32 | A or X `[31:16]`, R5G6B5 in `[15:0]` |
| X16A1R5G5B5 | 32 | X `[31:16]`, A1R5G5B5 in `[15:0]` |
| X17R5G5B5 | 32 | X `[31:15]`, R5G5B5 in `[14:0]` |
| X16A8Y8 | 32 | X `[31:16]`, A `[15:8]`, Y `[7:0]` |
| X24Y8 | 32 | X `[31:8]`, Y `[7:0]` |
| X16Y16 | 32 | X `[31:16]`, Y `[15:0]` |
| V8YB8U8YA8 | 32 per 2 pixels | V `[31:24]`, Y1 `[23:16]`, U `[15:8]`, Y0 `[7:0]`; bytes Y0 U Y1 V (YUY2) |
| YB8V8YA8U8 | 32 per 2 pixels | Y1 `[31:24]`, V `[23:16]`, Y0 `[15:8]`, U `[7:0]`; bytes U Y0 V Y1 (UYVY) |
| A8V8U8Y8 | 32 | A `[31:24]`, V `[23:16]`, U `[15:8]`, Y `[7:0]` |
| AY8 | 8 | One byte `[7:0]` (layout from the name). By its name the byte gives both alpha and Y; no source documents the conversion, and the emulator gives it to alpha and every color channel. SIFM `89h` value 9, object code `15h`. |
| A4V6YB6A4U6YA6 | 32 per 2 pixels | A `[31:28]`, V `[27:22]`, Y1 `[21:16]`, A `[15:12]`, U `[11:6]`, Y0 `[5:0]` (layout from the name; which alpha goes with which pixel is not documented). DVD overlay format 2. |
| TRANSPARENT | — | DVD overlay format 3. It names no pixel layout; by its name the overlay contributes nothing. PGRAPH stores the value in `MMIO 400774h` bits 9:8 like formats 1 and 2 (envytools); its effect is not documented. |

Surface formats are a separate enumeration, shared by `42h`, `62h`, `52h` and
`9Eh`. The internal code is what PGRAPH stores in `MMIO 400724h`; the
[BPIXEL code table](nvidia-nv15-pgraph.md#bpixel-codes) lists every code,
including those of the 3D and DVD classes. On the NV10 family `9Eh` stores
code 0 whatever the value (envytools).

| Method value | Surface format | Internal code | Bytes per pixel |
| --- | --- | --- | --- |
| 1 | Y8 | `1h` | 1 |
| 2 | X1R5G5B5_Z1R5G5B5 | `2h` | 2 |
| 3 | X1R5G5B5_X1R5G5B5 | `3h` | 2 |
| 4 | R5G6B5 | `5h` | 2 |
| 5 | Y16 | `6h` | 2 |
| 6 | X8R8G8B8_Z8R8G8B8 | `7h` | 4 |
| 7 | X8R8G8B8_X8R8G8B8 | `Bh` | 4 |
| 8 | X1A7R8G8B8_Z1A7R8G8B8 | `9h` | 4 |
| 9 | X1A7R8G8B8_X1A7R8G8B8 | `Ah` | 4 |
| `Ah` | A8R8G8B8 | `Ch` | 4 |
| `Bh` | Y32 | `Dh` | 4 |

Object color formats use a third set of internal codes, stored in context
word B bits 13:8. Each class maps its own method values onto them; the
class tables below give the method values.

| Code | Format | Code | Format |
| --- | --- | --- | --- |
| `1h` | Y8 | `Ah` | R5G6B5 |
| `2h` | X16A8Y8 | `Bh` | A16R5G6B5 |
| `3h` | X24Y8 | `Ch` | X16R5G6B5 |
| `6h` | A1R5G5B5 | `Dh` | A8R8G8B8 |
| `7h` | X1R5G5B5 | `Eh` | X8R8G8B8 |
| `8h` | X16A1R5G5B5 | `12h` | V8YB8U8YA8 |
| `9h` | X17R5G5B5 | `13h` | YB8V8YA8U8 |
| `11h` | X16Y16 | `15h` | AY8 |

When PGRAPH widens a color pattern entry to 8 bits per component, a 5-bit
field `v` becomes `(v << 3) | (v >> 2)`, a 6-bit field becomes
`(v << 2) | (v >> 4)` and Y8 becomes `Y * 010101h`. The NV1-style objects
`17h` and `18h` widen their colors by the object's format differently: 5-bit
fields are shifted left by 3 with zero fill, Y8 is copied to R, G and B, X16A8Y8
takes alpha from bits 15:8, X16A1R5G5B5 from bit 15 (FFh or 0), and a format
without alpha stores alpha 1. An object with no format (0) stores the word
unchanged and raises a state error (envytools'
`nv04_pgraph_expand_nv01_ctx_color`).

Monochrome data has two bit orders, selected per object:

| Value | Name | First pixel of each byte | Use |
| --- | --- | --- | --- |
| 1 | CGA6 | Bit 7 (most significant) | Font and glyph data stored MSB first |
| 2 | LE | Bit 0 (least significant) | Bitmaps stored LSB first |

Bytes are taken in little-endian order within each 32-bit word in both cases.
With CGA6, PGRAPH reverses the bits of each byte as it loads the word.

### Operations

NV5-style classes select the operation with an OPERATION method (`02FCh`,
`0304h` in SIFM, `03E4h` in IIFC). NV1/NV3-style classes accept only 0–2.
Another value is a data error, and PGRAPH stores its bits 2:0 in word A bits
17:15 all the same (envytools' MthdOperation). The TNT has no OPERATION method.

| Value | Name | Inputs that must be bound | Result |
| --- | --- | --- | --- |
| 0 | SRCCOPY_AND | Surface | Source copy that discards source pixels whose alpha is 0: an image's or a blit's. Solid and GDI colours have no alpha. |
| 1 | ROP_AND | Surface, ROP, pattern | ROP3 of pattern, source and destination, then the chroma key test. |
| 2 | BLEND_AND | Surface, beta | Source and destination mixed by the beta factor. |
| 3 | SRCCOPY | Surface | Plain source copy. |
| 4 | SRCCOPY_PREMULT | Surface, BETA4 | Source multiplied per component by the BETA4 factors. |
| 5 | BLEND_PREMULT | Surface, BETA4 | Pre-multiplied source blended over the destination. |

Operations 1, 2 and 5 read the destination; operation 1 only when its ROP
depends on D. The chroma key, when bound, applies on the bitwise path
(operations 0, 1 and 3).

### ROP3

A ROP3 code is an 8-bit truth table over pattern P, source S and destination
D. For each bit of the pixel, `index = (P << 2) | (S << 1) | D` and the
result bit is `(rop >> index) & 1`. The ROP depends on P when `rop >> 4`
differs from `rop & 0Fh`, on S when `(rop >> 2) & 33h` differs from
`rop & 33h`, and on D when `(rop >> 1) & 55h` differs from `rop & 55h`.

| Code | Result | Code | Result |
| --- | --- | --- | --- |
| `00h` | 0 (black) | `CCh` | S (copy) |
| `FFh` | all ones (white) | `33h` | NOT S |
| `AAh` | D (no change) | `F0h` | P (pattern copy) |
| `55h` | NOT D | `5Ah` | P XOR D |
| `66h` | S XOR D | `CAh` | P ? S : D (pattern selects source bits) |
| `88h` | S AND D | `EEh` | S OR D |

### Patterns

The pattern supplies P. `44h` holds either a 64-bit monochrome pattern with
two colors or a 64-entry color pattern; `030Ch` selects which. Pattern
coordinates are the absolute destination surface coordinates `(x, y)`.

| Shape (`0308h`) | Monochrome bit index |
| --- | --- |
| 0, 8×8 | `((y & 7) << 3) \| (x & 7)` |
| 1, 64×1 | `x & 63` |
| 2, 1×64 | `y & 63` |

Bit `b` of the monochrome pattern is bit `b & 31` of BITMAP[`b >> 5`]
(`44h:0318h` holds bits 0–31, `031Ch` bits 32–63), after the CGA6 byte
reversal when the bit order is 1. A 0 bit selects BITMAP_COLOR 0 (`0310h`)
and a 1 bit BITMAP_COLOR 1 (`0314h`). The color pattern is 64 R8G8B8 cells in
raster order; pixel `(x, y)` uses cell `((y & 7) << 3) | (x & 7)`. The four
color pattern arrays (`0400h`, `0500h`, `0600h`, `0700h`) all write the same
64 cells: Y8 four a word, R5G6B5 and X1R5G5B5 two a word, low half first, and
R8G8B8 one. A 5- or 6-bit component widens by repeating its top bits, `x *
21h >> 2` for 5 bits (envytools' pattern colour methods).

Under ROP_AND a monochrome pattern's BITMAP_COLOR whose alpha is 0 in the
pattern's color format (`0300h`) stores nothing, whether or not the ROP reads
P; into Y8 surfaces an A8R8G8B8 color's alpha is bits 15–8 (see [Model choices](#model-choices)).

On a 16-bit surface a monochrome color reaches the pixel by the format
`400830h` records for it (bits 13:8 for color 0, 21:16 for color 1), as a
solid color does: an A8R8G8B8 color by its channels' top bits, R5G6B5 or
X1R5G5B5; an A16R5G6B5 or X16A1R5G5B5 color into a surface of its own layout
as it is. NVIDIA's drivers send `44h` colors that way, formats 1 and 2 at 16
and 15 bits. `18h` widens its colors to A8R8G8B8 and records the object's
format (envytools' `nv04_pgraph_set_pattern_mono_color_nv01`), so its format 3
colors convert too. Into Y8 and 32-bit surfaces the color is stored as it is.

### Beta and BETA4

Beta (`12h:0300h`) is a signed fixed-point number with one sign bit and 31
fraction bits. A negative value stores 0; otherwise PGRAPH keeps bits 30:23,
an 8-bit factor. BLEND_AND mixes source and destination by this factor
times the source alpha, `S*f + D*(1-f)` per component. envytools gives the
NV1 and NV3 arithmetic; NV15's rounding is not documented (see
[Model choices](#model-choices)).

BETA4 (`72h:0300h`) holds four 8-bit factors: B `[7:0]`, G `[15:8]`,
R `[23:16]` and A `[31:24]`. SRCCOPY_PREMULT multiplies each source component
by its factor. BLEND_PREMULT adds the destination weighted by one minus the
resulting source alpha. The exact NV15 arithmetic is not documented.

### Chroma key

`57h` holds a key color and its format. When a source object has the key
bound (word A bit 12), a pixel that matches the key leaves the destination
unchanged. On NV1 and NV3 the key is compared after the ROP, and only when the
key's alpha bit is set; envytools does not document NV4 and later beyond the
pipeline order. Binding NULL turns keying off.

### Clipping

| Rectangle | Loaded by | MMIO | Applies to |
| --- | --- | --- | --- |
| User clip | `19h:0300h/0304h` | `40053Ch` X min, `400540h` Y min, `400544h` X max, `400548h` Y max | Source objects with `19h` bound (word A bit 13) |
| Object clip | GDI CLIP_POINT methods, SIFC `0310h/0314h`, SIFM `0308h/030Ch`, `7Bh` `030Ch/0310h` | `400560h`–`40056Ch` in the same order | That object's own drawing |
| Surface bounds | PGRAPH; not documented for NV5-style classes | `400534h`, `400538h` (X and Y max) | All drawing |

Each clip method first moves the current maximum corner into the minimum
corner, then loads the new maximum: a point method sets it to the point, a
size method adds the size to it. Sending POINT then SIZE gives the rectangle
`[x, x+w) × [y, y+h)`; sending two points gives `[x0, x1) × [y0, y1)`. A
pixel passes when `min <= coordinate < max` on both axes: the right and
bottom edges are exclusive. Minimum registers hold signed 16-bit values and
maximum registers signed 18-bit values. Both clips go through one clip vertex
of the vertex RAM, 13 on NV4 and NV5 and 9 on the NV10 family, which keeps
the corner a size adds to (envytools' `nv04_pgraph_set_clip`). `7Bh`'s clip
methods load an axis each: data[15:0] the minimum, plus data[31:16] the
maximum.

### Coordinates and fixed-point formats

| Format | Layout | Used by |
| --- | --- | --- |
| Point | X `[15:0]`, Y `[31:16]`, signed 16-bit | Most point methods |
| Size | W `[15:0]`, H `[31:16]`, unsigned 16-bit | Most size methods |
| GDI A point and size | Y `[15:0]`, X `[31:16]`; H `[15:0]`, W `[31:16]` | `4Ah:0400h`–`04FCh` only |
| 32-bit coordinate | One signed 32-bit integer per method | LIN32, TRIANGLE32, TRIMESH32 |
| 12.4 point | X `[15:0]`, Y `[31:16]`, each 12 integer and 4 fraction bits | SIFC `0318h`, SIFM `040Ch`, DVD points |
| 12.20 ratio | Signed, 12 integer and 20 fraction bits; 1.0 is `00100000h` | SIFC `0308h/030Ch`, SIFM `0318h/031Ch`, DVD deltas |

Solid and blit coordinates are integer pixel positions. Pixel `(x, y)` covers
the unit square whose center is `(x, y)`.

### Notifiers

A notifier is a 16-byte record that PGRAPH writes to memory when a request
completes. Bind a DMA object at `0180h`, arm with `0104h`, and the record is
written after the next method completes; NOP (`0100h`) is enough. Value 0
writes the record only; value 1 also raises the PGRAPH NOTIFY interrupt. With
no notifier DMA object, or one whose limit leaves the record out, the
completion still disarms the notifier and raises the interrupt but writes no
record: envytools leaves that untested, and this is the model's choice. M2MF
(`39h`) additionally writes its own record at +10h after every transfer.

```text
 notifier DMA object (limit at least 0Fh; at least 1Fh for 39h)
 +00h +-------------------------------------+
      | PTIMER TIME_LOW                     |
 +04h +-------------------------------------+
      | PTIMER TIME_HIGH                    |
 +08h +-------------------------------------+
      | info32, written as 0                |
 +0Ch +------------------+------------------+
      | info16, 0        | status, 0        |  +0Eh is written last
 +10h +------------------+------------------+
      | 39h transfer notifier, same layout  |
 +20h +-------------------------------------+
```

The driver writes a nonzero status (NVIDIA uses `8000h`, IN_PROGRESS) before
the request and polls `notifier+0Eh` until it reads 0. PGRAPH writes the time,
then zeros, with the status last. NVIDIA's headers also define `4000h`
protection fault, `2000h` bad argument, `1000h` invalid state and `0800h`
state in use; PGRAPH itself writes 0, and a driver may store these codes. The
following are errors: NOTIFY with no notifier bound, a value above 1, two
NOTIFY methods in a row, and an object bind, `0180h` or subchannel switch
while a notify is pending.

### Where the shared state lives

| State | Set by | MMIO |
| --- | --- | --- |
| ROP | `43h:0300h` | `400604h` |
| Beta | `12h:0300h` | `400608h` |
| BETA4 | `72h:0300h` | `40060Ch` |
| Pattern colors, bitmap | `44h:0310h`–`031Ch` | `400800h`–`40080Ch` |
| Pattern shape and select | `44h:0308h/030Ch` | `400810h` |
| Chroma key | `57h:0304h` | `400814h` |
| Chroma and pattern formats | `57h:0300h`, `44h:0300h` | `400830h` |
| Color pattern | `44h:0400h`–`07FCh` | `400900h`–`4009FCh` |
| Clips | see [Clipping](#clipping) | `400534h`–`40056Ch` |
| Surfaces | surface objects | `400640h`–`4006A0h`, `400710h`, `400714h`, `400724h` |
| M2MF | `39h:030Ch`–`0324h` | `401000h` offset in, `401004h` offset out, `401008h` line length, `40100Ch` line count and format, `400770h` pitches (`400760h` on NV4 and NV5) |
| Scaled image and DVD formats | SIFM, DVD | `400778h`, `400774h` (nouveau register names; `400768h`, `400764h` on NV4 and NV5) |
| Solid colour | COLOR of `5Ch`–`5Eh`, `4Ah` groups A and B | `40050Ch` (`MISC32_0`) |
| Points, sizes, image progress | point and size methods | the vertex RAM `400400h`–`4004FCh`, `400514h` (`XY_A`), `400510h`, `400570h` (`MISC24_0`, `_1`) |
| Mesh vertices | `5Dh` vertices | `400508h` (`VALID1`) bits 6:4 |
| Bitmap colours | `4Ah` COLOR0_E; COLOR1_C to _G | `400600h`; `40057Ch` (`MISC32_1`) |
| Font, palette | `4Ah` FONT_F, FONT_G; `60h`/`64h:03F0h` | `401000h`, `401008h` (the font's glyph size) |
| Index width | `60h`/`64h:03ECh` | `400774h` bits 5:0 |
| Scaled image | SIFM `0310h`–`0408h` | vertices 0, 1, 3 and 4, `MISC32_0`, `MISC24_0`, `_1`, `400770h`, `400778h`, `401000h` |

The [PGRAPH chapter](nvidia-nv15-pgraph.md) gives their fields, reset values
and context-switch handling. A driver that restores a channel writes these
registers through MMIO instead of replaying methods.

## Classes

The [class catalogue](nvidia-nv15.md#class-catalogue) lists every class NV15
accepts. This chapter documents all of its 2D, context and memory-copy
classes. The NV1/NV3, NV4 and NV5 classes are older interfaces kept for
compatibility: they use older surface and context objects and accept fewer
formats or operations. nouveau's NV15 class list exposes `12h`, `19h`, `30h`,
`39h`, `43h`, `44h`, `4Ah`, `52h`, `5Fh`, `62h`, `72h`, `89h`, `8Ah` and
`9Fh` for 2D. [Model choices](#model-choices) lists what the emulator does
not implement.

## Common methods

These methods exist in every 2D class unless the class table says otherwise.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0000h` | OBJECT | Handle | PFIFO resolves the handle and binds the object to the subchannel; PGRAPH loads its context words. |
| `0100h` | NOP | Any | No effect, but counts as a method, so it completes a pending notifier. |
| `0104h` | NOTIFY | 0 WRITE, 1 WRITE_AND_AWAKEN | Arms notifier 0 for the next method. Never waits (envytools' MthdNotify): a value above 1 raises DATA_ERROR under `DEBUG_3` bit 20 and arms nothing (with the bit clear, data bits 1:0 below 2 arm it, bit 0 alone on NV4/NV5); while one is armed it raises DOUBLE_NOTIFY; with no notifier bound at `0180h` it raises STATE_INVALID under `DEBUG_3` bit 24 (bit 28 on NV4/NV5) and arms it all the same. |
| `0108h` | WAIT_FOR_IDLE | Any | Only in `62h`, `7Bh`, `88h`, `89h`, `8Ah` and `9Fh`. Waits until earlier rendering is complete. |
| `010Ch` | PATCH | — | NV4 only. On NV15 it raises the missing-hardware interrupt and disables PGRAPH FIFO access. |
| `0140h` | PM_TRIGGER | Any | Performance-monitor trigger, tested by envytools on NV10 and later. Valid only while PGRAPH `DEBUG_3` bit 15 is set; otherwise an invalid method. |
| `0180h` | DMA_NOTIFY | Handle of `03h`, `3Dh` or `30h` | Selects the notifier DMA object (word B bits 31:16). |
| `0200h` | — | — | Former patchcord output. Raises the missing-hardware interrupt. Surface objects reserve `0200h`–`02FCh` the same way. |

NV5-style classes also share these enumerations:

| Method | Values |
| --- | --- |
| OPERATION | 0 SRCCOPY_AND, 1 ROP_AND, 2 BLEND_AND, 3 SRCCOPY, 4 SRCCOPY_PREMULT, 5 BLEND_PREMULT (NV1/NV3-style classes: 0–2) |
| COLOR_CONVERSION | 0 DITHER, 1 TRUNCATE, 2 SUBTRACT_TRUNCATE; stored in word A bits 21:20 as value + 1; a value above 2 is a data error, and its bits 1:0 are stored the same way, 3 as 3 (envytools' MthdDither, NV10 and later) |

## Context object classes

### DMA objects `02h`, `03h`, `3Dh` and NULL `30h`

The [PFIFO chapter](nvidia-nv15-pfifo.md) gives the DMA object layout: flags
at `DMA+00h`, inclusive limit at `DMA+04h`, page entries from `DMA+08h`.
PGRAPH uses them as follows.

| Use | Accepted classes | Rule |
| --- | --- | --- |
| Notifier (`0180h`) | `03h`, `3Dh`, `30h` | Limit at least `0Fh`; at least `1Fh` for `39h`. |
| Surface destination (`42h`/`62h:0188h`, `52h:0184h`) | `3Dh`, `30h` | Must target VRAM. The base must be aligned like the surface offset. |
| Surface source (`42h`/`62h:0184h`) | `02h`, `3Dh`, `30h` | Must target VRAM. |
| Image, palette, fonts, M2MF input, DVD inputs | `02h`, `3Dh`, `30h` | Any target. |
| M2MF output, DVD output | `03h`, `3Dh`, `30h` | Any target for M2MF; VRAM for the DVD output surface. |

NULL (`30h`) has no methods of its own. Binding it clears the bound bit of a
context input, or marks a surface as absent (limit bit 31).

### `12h` beta

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | BETA | Signed 1.31 fixed point | Negative stores 0; otherwise bits 30:23 are kept. `MMIO 400608h`. |

### `72h` BETA4

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | BETA4 | B `[7:0]`, G `[15:8]`, R `[23:16]`, A `[31:24]` | Stored unchanged. `MMIO 40060Ch`. |

### `43h` ROP

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | ROP | ROP3 code in `[7:0]` | `MMIO 400604h`. envytools' hardware test accepts and ignores bits 31:8; its documentation calls them invalid. |

### `57h` and `17h` chroma key

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | COLOR_FORMAT | `57h`: 1 A16R5G6B5, 2 X16A1R5G5B5, 3 A8R8G8B8. `17h`: 1 X16A8Y8, 2 X16A1R5G5B5, 3 A8R8G8B8 | Format of the key. Internal codes `57h` → `Bh`, `8h`, `Dh`; `17h` → `2h`, `8h`, `Dh`. Another value is a data error, and its bits 1:0 select the format all the same (0: none). `57h` also writes the key byte of `400830h` and sets valid bit 17 unless it raised. |
| `0304h` | COLOR | Key in that format | `57h` stores the word unchanged; `17h` widens it to A8R8G8B8, writes its format to the key byte of `400830h` and sets valid bit 16 when it has one. `MMIO 400814h`. |

Source objects of the NV5 style expect `57h` at their CHROMA input;
NV1/NV3-style objects expect `17h`.

### `44h` and `18h` pattern

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | COLOR_FORMAT | `44h`: 1 A16R5G6B5, 2 X16A1R5G5B5, 3 A8R8G8B8. `18h`: 1 X16A8Y8, 2 X16A1R5G5B5, 3 A8R8G8B8 | Format of the two BITMAP_COLOR words. Another value is a data error, and its bits 1:0 select the format all the same (0: none). `44h` also writes both color bytes of `400830h` and sets valid bit 20 unless it raised. |
| `0304h` | MONOCHROME_FORMAT | 1 CGA6, 2 LE | Bit order applied to `0318h/031Ch`. Another value is a data error and stores nothing; on `44h` valid bit 21 follows whether it raised. |
| `0308h` | SHAPE | 0 8×8, 1 64×1, 2 1×64 | Monochrome index rule. Above 2 is a data error; bits 1:0 are stored all the same. |
| `030Ch` | SELECT (`44h` only) | 1 monochrome, 2 color | Which pattern supplies P: bit 1 of the value. Another value is a data error; valid bit 22 is set unless it raised. |
| `0310h`, `0314h` | BITMAP_COLOR 0, 1 | Color in the `0300h` format | Colors for 0 and 1 bits. `MMIO 400800h`, `400804h`. `44h` stores the word unchanged; `18h` widens it, writes the format to the color's byte of `400830h` (bits 15:8, 23:16) and sets valid bit 24 or 25 unless it raised. |
| `0318h`, `031Ch` | BITMAP 0, 1 | 32 bits each | Pattern bits 0–31 and 32–63. `MMIO 400808h`, `40080Ch`. Under CGA6 each byte's bits are reversed; under any other order they are stored as sent. On `18h` an order other than CGA6 or LE is a state error, and valid bit 26 or 27 is set unless the method raised a data error. |
| `0400h + 4*i`, i < 16 | COLOR_Y8 (`44h`) | Y0 `[7:0]` … Y3 `[31:24]` | Cells 4i to 4i+3. |
| `0500h + 4*i`, i < 32 | COLOR_R5G6B5 (`44h`) | Two pixels, low half first | Cells 2i and 2i+1. |
| `0600h + 4*i`, i < 32 | COLOR_X1R5G5B5 (`44h`) | Two pixels, low half first | Cells 2i and 2i+1. |
| `0700h + 4*i`, i < 64 | COLOR_X8R8G8B8 (`44h`) | B `[7:0]`, G `[15:8]`, R `[23:16]`; `[31:24]` ignored | Cell i. |

The color cells are at `MMIO 400900h + 4*cell` as X8R8G8B8. NV5-style source
objects expect `44h` at their PATTERN input; NV1/NV3-style objects expect
`18h`.

### `19h` clip

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0300h` | POINT | X `[15:0]`, Y `[31:16]`, signed | Maximum corner moves to minimum; maximum = point. |
| `0304h` | SIZE | W `[15:0]`, H `[31:16]`, unsigned | Maximum corner moves to minimum; maximum = maximum + size. |

POINT then SIZE gives `[x, x+w) × [y, y+h)`. Registers: see
[Clipping](#clipping).

### `42h` and `62h` 2D surface pair

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE (`62h` only) | Any | See common methods. |
| `0184h` | DMA_IMAGE_SOURCE | Handle of `02h`, `3Dh`, `30h` | Source base and limit (index 1). |
| `0188h` | DMA_IMAGE_DESTIN | Handle of `3Dh`, `30h` | Destination base and limit (index 0). |
| `0300h` | FORMAT | Surface format, 1–`Bh` | Both indices get the same format (`400724h` bits 7:0). `Ch` and `Dh` are valid and select none. |
| `0304h` | PITCH | Source `[15:0]`, destination `[31:16]` | Both nonzero. `42h`: multiples of 32 below `2000h`. `62h`: multiples of 64. |
| `0308h` | OFFSET_SOURCE | Byte offset | `42h`: 32-byte aligned. `62h`: 64-byte aligned. |
| `030Ch` | OFFSET_DESTIN | Byte offset | Same alignment. |

None of the surface methods holds the channel (envytools' MthdDmaSurf,
MthdSurf2DFormat, MthdSurf2DPitch, MthdSurfOffset, MthdSurfFormat,
MthdSurfPitch and MthdSurfSwzFormat). A value outside the rules above is a
data error and is taken all the same: FORMAT stores the format its low four
bits select (0 for none), PITCH both halves masked, an offset its aligned
bits. PITCH sets `VALID1` bit 2 and its `CTX_VALID` pitch bits (8 and up) only
when it raised nothing; an offset sets `VALID1` bit 3. A DMA bind of another
class is a data error under DEBUG_3 bit 23 and leaves the surface's
`CTX_VALID` bit clear; a base off the surface's alignment (16 bytes for
`58h`–`5Bh`, 32 for `42h`, `52h`, `53h`, 64 for `62h`, `93h`, `9Eh`) or an
object outside VRAM raises `NSOURCE` PROTECTION_ERROR (NV5 not for a wrong
class, NV5 and the NV10 family not for NULL). The base, without its low four
bits, and the limit are stored all the same.

On NV15 the NV5-style source objects accept `42h` or `62h` at their SURFACE
input; `60h` and `77h` are documented with `42h` and `52h` only. The source
and destination may be the same memory: bind one `3Dh` object to both.

### `52h` and `9Eh` swizzled surface

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0184h` | DMA_IMAGE | Handle of `3Dh`, `30h` | Base and limit of index 5. |
| `0300h` | FORMAT | Format `[15:0]` (surface format 1–`Bh`), U `[23:16]`, V `[31:24]` | Width `1 << U`, height `1 << V`. U is 1–11; V is 1–11 (`9Eh` also accepts 0). PGRAPH keeps four bits of each exponent (`4006A0h` bits 19:16 and 27:24). Format code in `400724h` bits 23:20. |
| `0304h` | OFFSET | Byte offset | `52h`: 32-byte aligned. `9Eh`: 64-byte aligned. |

Only IIFC (`60h`, `64h`), TFC (`7Bh`) and SIFM (`77h`, `63h`, `89h`) accept a
swizzled surface at their SURFACE input; binding one sets word A bit 14.
Other 2D classes take it, bit 14 too, only while DEBUG_3 bit 23 is clear;
with the bit set it is a DATA_ERROR and the context cache keeps its word
(NV5 has already written RAMIN's word A) (envytools' MthdCtxSurf2D). Every
traced RM sets bit 23 (3.68 on NV5 `FAD4FF31h`, 6.50 on NV10 `F5DE0030h`),
so there a `5Eh` bound to `52h` draws nothing (2D matrix runs). An object
with bit 14 draws into the swizzled surface, in its format (`400724h` bits
23:20) and inside its width and height: solids, lines, GDI, IFC, IIFC, SIFC,
SIFM and blits alike, SIFM at any scale and filter.
envytools does not model these draws and no traced driver makes them, so
this is the model's choice; `2d:swizzled destinations` covers each class.
envytools' model of `9Eh` stores format 0 on chips before NV20, and the
emulator does the same, so use `52h` on NV15.

### `58h`–`5Bh` NV3 single surfaces

These bind to NV1/NV3-style objects (`58h` destination, `59h` source) and to
NV3-style 3D (`5Ah` color, `5Bh` zeta).

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0184h` | DMA | Handle | Base and limit of this surface. |
| `0200h`, `0204h` | — | — | Missing-hardware interrupt. |
| `0300h` | FORMAT | `01010000h`, `01000000h`, `01010001h` or `00000001h` | Internal surface codes `1h`, `2h`, `6h` and `7h`: Y8, X1R5G5B5_Z1R5G5B5, Y16 and X8R8G8B8_Z8R8G8B8 by the surface table. |
| `0308h` | PITCH | Nonzero multiple of 16, at most `1FF0h` | |
| `030Ch` | OFFSET | 16-byte aligned | |

## Drawing classes

### Solid shapes: `5Ch`/`1Ch` line, `5Dh`/`1Dh` triangle, `5Eh`/`1Eh` rectangle

All three share a head:

| Method | NV5-style (`5Ch`, `5Dh`, `5Eh`) | NV1/NV3-style (`1Ch`, `1Dh`, `1Eh`) |
| --- | --- | --- |
| `0184h` | CLIP: `19h` | CLIP: `19h` |
| `0188h` | PATTERN: `44h` | PATTERN: `18h` |
| `018Ch` | ROP: `43h` | ROP: `43h` |
| `0190h` | BETA1: `12h` | BETA1: `12h` |
| `0194h` | BETA4: `72h` | SURFACE_DST: `58h` |
| `0198h` | SURFACE: `42h` or `62h` (not swizzled) | — |
| `02FCh` | OPERATION: 0–5 | OPERATION: 0–2 |
| `0300h` | COLOR_FORMAT: 1 X16R5G6B5, 2 X17R5G5B5, 3 X8R8G8B8 (internal `Ch`, `9h`, `Eh`) | COLOR_FORMAT: 1 X24Y8, 2 X17R5G5B5, 3 X8R8G8B8, 4 X16Y16 |
| `0304h` | COLOR: 32-bit color in that format | COLOR |

Older generated headers name the NV5-style values A16R5G6B5, X16A1R5G5B5 and
A8R8G8B8; the numbers are the same. Every solid shape writes COLOR as its
source pixel.

Line methods (`5Ch`, `1Ch`):

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0400h + 8*i`, i < 16 | LINE_XY0 | Point | First endpoint. |
| `0404h + 8*i` | LINE_XY1 | Point | Second endpoint; draws. |
| `0480h + 10h*i`, i < 8 | LINE32_X0 | Signed 32-bit | |
| `0484h + 10h*i` | LINE32_Y0 | Signed 32-bit | |
| `0488h + 10h*i` | LINE32_X1 | Signed 32-bit | |
| `048Ch + 10h*i` | LINE32_Y1 | Signed 32-bit | Draws. |
| `0500h + 4*i`, i < 32 | POLYLINE_XY | Point | Next vertex of a polyline; draws from the previous vertex, the first from the last line's second endpoint. |
| `0580h + 8*i`, i < 16 | POLYLINE32_X | Signed 32-bit | |
| `0584h + 8*i` | POLYLINE32_Y | Signed 32-bit | Draws. |
| `0600h + 8*i`, i < 16 | CPOLYLINE_COLOR | Color | Color of the next segment. |
| `0604h + 8*i` | CPOLYLINE_XY | Point | Draws. |

A line uses Bresenham stepping. Its first endpoint is drawn and its second
endpoint is not, so polyline segments do not overlap. On a tie the minor
coordinate increases. Pixels outside the clip are skipped but stepping
continues.

Triangle methods (`5Dh`, `1Dh`):

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0310h`, `0314h`, `0318h` | TRIANGLE_XY0, XY1, XY2 | Point | XY2 draws. |
| `0320h`–`0334h` | TRIANGLE32 X0, Y0, X1, Y1, X2, Y2 | Signed 32-bit | Y2 draws. |
| `0400h + 4*i`, i < 32 | TRIMESH_XY | Point | Replaces the oldest of the last three vertices and draws. |
| `0480h + 8*i`, i < 16 | TRIMESH32_X | Signed 32-bit | |
| `0484h + 8*i` | TRIMESH32_Y | Signed 32-bit | Draws. |
| `0500h + 10h*i`, i < 8 | CTRIANGLE_COLOR | Color | |
| `0504h`, `0508h`, `050Ch` + `10h*i` | CTRIANGLE_XY0, XY1, XY2 | Point | XY2 draws in that color. |
| `0580h + 8*i`, i < 16 | CTRIMESH_COLOR | Color | |
| `0584h + 8*i` | CTRIMESH_XY | Point | Draws. |

The model walks a triangle's edges in float, exact for vertices within
±2<sup>24</sup>; past that a 32-bit vertex loses its low bits. No traced driver
sends the 32-bit or colored forms; the method offsets are envytools' (hwtest
`pgraph_class_solid.cc`).

A triangle is the intersection of three half-planes. A pixel center exactly
on an edge belongs to the triangle for top and left edges and not for bottom
and right edges. A triangle with two equal vertices, or with its third vertex
on the line through the other two, draws nothing.

Rectangle methods (`5Eh`, `1Eh`):

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0400h + 8*i`, i < 16 | RECTANGLE_POINT | Point | Top-left corner. |
| `0404h + 8*i` | RECTANGLE_SIZE | Size | Draws `[x, x+w) × [y, y+h)`. |

NVIDIA's drivers (45.23, 71.84, 71.89) send one rectangle per submission, at
`0400h`/`0404h`.

### `4Ah` and `4Bh` GDI

GDI objects draw rectangles, monochrome bitmaps and (on `4Ah`) text from a
font in memory. Each group has its own color and clip methods. The object
clip methods load the object clip rectangle; POINT0 becomes the minimum and
POINT1 the maximum corner. Drivers program POINT1 as `(x + width,
y + height)`.

| Method (`4Ah`) | Name | Data | Effect |
| --- | --- | --- | --- |
| `0184h` | DMA_FONTS | Handle of `02h`, `3Dh`, `30h` | Font memory for groups F and G (word C bits 15:0). |
| `0188h` | PATTERN | `44h` | |
| `018Ch` | ROP | `43h` | |
| `0190h` | BETA1 | `12h` | |
| `0194h` | BETA4 | `72h` | |
| `0198h` | SURFACE | `42h` or `62h` | |
| `02FCh` | OPERATION | 0–5 | |
| `0300h` | COLOR_FORMAT | `4Ah`: 1 X16R5G6B5, 2 X17R5G5B5, 3 X8R8G8B8. `4Bh` keeps NV1's: 1 X24Y8, 2 X17R5G5B5, 3 X8R8G8B8 (4 X16Y16 is a data error) | Format of every color method. On NV5, `4Ah` also writes the format to `400830h` bits 7:0 (envytools' model, which marks the chip rule unsettled). |
| `0304h` | MONOCHROME_FORMAT | 1 CGA6, 2 LE | Bit order of groups C and E. Another value is a data error and stores nothing. |
| `03FCh` | COLOR1_A | Color | Group A: unclipped rectangles. |
| `0400h + 8*i`, i < 32 | POINT_A | Y `[15:0]`, X `[31:16]` | Note the swapped halves. |
| `0404h + 8*i` | SIZE_A | H `[15:0]`, W `[31:16]` | Draws W×H at (X, Y), no object clip. |
| `05F4h` | CLIP_POINT0_B | Left `[15:0]`, top `[31:16]` | Group B: clipped rectangles. |
| `05F8h` | CLIP_POINT1_B | Right `[15:0]`, bottom `[31:16]` | |
| `05FCh` | COLOR1_B | Color | |
| `0600h + 8*i`, i < 32 | POINT0_B | Left, top | |
| `0604h + 8*i` | POINT1_B | Right, bottom | Draws `[left, right) × [top, bottom)` inside the object clip. |
| `07ECh`, `07F0h` | CLIP_POINT0_C, CLIP_POINT1_C | As group B | Group C: transparent bitmap. |
| `07F4h` | COLOR1_C | Color | Color of 1 bits. |
| `07F8h` | SIZE_C | W `[15:0]`, H `[31:16]` | Bitmap size; restarts the data stream. |
| `07FCh` | POINT_C | X `[15:0]`, Y `[31:16]` | Top-left. |
| `0800h + 4*i`, i < 128 | MONOCHROME_COLOR1_C | 32 bits | 1 bits draw COLOR1_C; 0 bits leave the destination. |
| `0BE4h`, `0BE8h` | CLIP_POINT0_E, CLIP_POINT1_E | As group B | Group E: opaque bitmap. |
| `0BECh` | COLOR0_E | Color | Color of 0 bits, into `MMIO 400600h`; sets VALID1 bit 17 and writes the object's format into `400830h` bits 7:0, but on NV5, where COLOR_FORMAT writes it. `4Bh`'s (`13ECh`) is widened by the format as the NV1 classes' colours: X24Y8 repeats Y and X17R5G5B5 moves each component to the top of 8, both with alpha 1, and X8R8G8B8 keeps 23:0 with alpha 1 (envytools' `MthdBitmapColor0`, `nv04_pgraph_set_bitmap_color_0_nv01`). |
| `0BF0h` | COLOR1_E | Color | Color of 1 bits. |
| `0BF4h` | SIZE_IN_E | W `[15:0]`, H `[31:16]` | Size of the bitmap in the data stream. |
| `0BF8h` | SIZE_OUT_E | W `[15:0]`, H `[31:16]` | Size drawn. |
| `0BFCh` | POINT_E | X `[15:0]`, Y `[31:16]` | Top-left; restarts the data stream. |
| `0C00h + 4*i`, i < 128 | MONOCHROME_COLOR01_E | 32 bits | Each bit draws COLOR0_E or COLOR1_E. |
| `0FF0h` | FONT_F | Offset `[27:0]`, size `[31:28]` | Group F: text. A glyph is 2^n bytes for n 3–9; another n is a data error. Loads the DMA registers M2MF uses (`MMIO 401000h` the value, `401008h` the glyph size) and sets VALID1 bit 22. |
| `0FF4h`, `0FF8h` | CLIP_POINT0_F, CLIP_POINT1_F | As group B | |
| `0FFCh` | COLOR1_F | Color | |
| `1000h + 4*i`, i < 256 | CHARACTER_COLOR1_F | Index `[7:0]`, X `[19:8]`, Y `[31:20]` (signed 12-bit) | Draws glyph `index` at (X, Y). The index goes into `MMIO 40100Ch` bits 15:0. |
| `17F0h` | FONT_G | As FONT_F | Group G: text with 16-bit coordinates. |
| `17F4h`, `17F8h` | CLIP_POINT0_G, CLIP_POINT1_G | As group B | |
| `17FCh` | COLOR1_G | Color | |
| `1800h + 8*i`, i < 256 | CHARACTER_COLOR1_G_POINT | Point | |
| `1804h + 8*i` | CHARACTER_COLOR1_G_INDEX | Index `[15:0]` | Draws. The index goes into `MMIO 40100Ch` bits 15:0. |

`4Bh`, the NV3 GDI, uses NV1/NV3 binds (`0184h` pattern `18h`, `0188h` ROP,
`018Ch` beta, `0190h` destination `58h`), OPERATION 0–2 and COLOR_FORMAT
1 X24Y8, 2 X17R5G5B5, 3 X8R8G8B8. From NV5 on (the TNT has none of these
binds), a bind of another class is a data error under DEBUG_3 bit 23, and
OPERATION 3–7 is one under bit 20, stored all the same (envytools'
MthdCtxSurf, MthdOperation). Its groups sit at different offsets and it
has no text groups:

| `4Bh` group | Methods |
| --- | --- |
| A | `03FCh` color, `0400h + 8*i` point and `0404h + 8*i` size, i < 64 |
| B | `07F4h`, `07F8h` clip, `07FCh` color, `0800h + 8*i` and `0804h + 8*i`, i < 64 |
| C | `0BECh`, `0BF0h` clip, `0BF4h` color, `0BF8h` size, `0BFCh` point, `0C00h + 4*i`, i < 128 |
| D | `0FE8h`, `0FECh` clip, `0FF0h` color, `0FF4h` size in, `0FF8h` size out, `0FFCh` point, `1000h + 4*i`, i < 128 (1 bits only) |
| E | `13E4h`, `13E8h` clip, `13ECh` color 0, `13F0h` color 1, `13F4h` size in, `13F8h` size out, `13FCh` point, `1400h + 4*i`, i < 128 |

The rnndb database places the `4Bh` beta bind at `019Ch`; envytools'
hardware test uses `018Ch`.

Bitmap data is a stream of bits in raster order, 32 per method, in the
object's monochrome bit order. In group E, SIZE_IN gives the bitmap's row
length in the stream and SIZE_OUT the drawn area; bits beyond SIZE_OUT are
consumed but not drawn. Linux's driver pads each glyph row to a multiple of 8
bits in SIZE_IN, sets SIZE_OUT to the real width, and sends the total rounded
up to whole 32-bit words. Group C's data draws through whichever size methods
came last: NVIDIA's XP drivers (29.57, 6.50, 71.89) send group E's SIZE_IN,
SIZE_OUT and POINT, then group C's data, the same padded rows, transparent,
and never SIZE_C; the Windows 98 drivers (3.68, 5.32, 71.84) send SIZE_C and
POINT_C (traced desktop boots). Groups F and G read glyphs from DMA_FONTS starting
at the FONT offset (envytools' MthdFont, MthdCharXyc and MthdCharCode):
glyph `i` at offset + (`i` << n), n FONT bits 31:28, a word of its width |
its height << 16 and then its rows of width bits end to end, in the object's
monochrome bit order. Set bits draw COLOR1 through the object's clip, as
group C's do. envytools leaves the character draws untested; the layout is
the one the NT4 driver's `_NV4_DrawFastGlyphs` writes (slots of 128 bytes,
FONT `7xxxxxxxh`, the width rounded up to 8, GDI's glyph bits copied after
the word) and `NV4DmaPushTextOut` draws from with FONT_F and
CHARACTER_COLOR1_F, the clip and color sent through group C's methods. A
character without the state a draw needs (surface bound and set, a color
format, VALID1 bit 22) draws nothing.

### `5Fh`, `9Fh` and `1Fh` blit

A blit copies a rectangle between two surfaces of the bound surface pair.
`9Fh` adds a wait method and the 2D flip queue.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE (`9Fh`) | 0 | Waits until earlier rendering is complete. |
| `0120h` | FLIP_SET_READ (`9Fh`) | 0–7 | 2D display-read index, `400710h` bits 14:12. |
| `0124h` | FLIP_SET_WRITE (`9Fh`) | 0–7 | 2D render-write index, bits 10:8. |
| `0128h` | FLIP_MAX (`9Fh`) | 0–7 | Number of buffers (modulus), bits 18:16. |
| `012Ch` | FLIP_INCR_WRITE (`9Fh`) | Any | Write index + 1, wrapping to 0 at the modulus. |
| `0130h` | FLIP_WAIT (`9Fh`) | Any | Holds the FIFO while the read index equals the write index. |
| `0134h` | FLIP_HEAD_INCR_READ (`9Fh`) | Head | Head 0: read index + 1, wrapping at the modulus, at the head's next vertical blank. Another head: no effect. |
| `0184h` | COLOR_KEY | `5Fh`, `9Fh`: `57h`; `1Fh`: `17h` | On the TNT and TNT2, `1Fh` binds `57h` (envytools' MthdCtxChroma). |
| `0188h` | CLIP | `19h` | User clip applies to destination pixels. |
| `018Ch` | PATTERN | `5Fh`, `9Fh`: `44h`; `1Fh`: `18h` | |
| `0190h` | ROP | `43h` | |
| `0194h` | BETA1 | `12h` | |
| `0198h` | BETA4 (`5Fh`, `9Fh`) / SURFACE_SRC (`1Fh`, `59h`) | | |
| `019Ch` | SURFACES (`5Fh`, `9Fh`: `42h` or `62h`) / SURFACE_DST (`1Fh`, `58h`) | | |
| `02FCh` | OPERATION | `5Fh`, `9Fh`: 0–5; `1Fh`: 0–2 | |
| `0300h` | POINT_IN | Point (bits 15 and 31 zero) | Source top-left. |
| `0304h` | POINT_OUT | Point | Destination top-left. |
| `0308h` | SIZE | Size | Copies W×H; source and destination advance by their own pitches. |

The source is read from surface index 1 and written to index 0, each in its
own format (see Format pairs below). Pixels outside the clip are left unchanged. The 2D flip indices are
independent of the Celsius indices in `400710h` bits 30:20, which class `96h`
programs with the same method numbers. `MMIO 40071Ch` advances a read index
from the CPU: write 1 for the 2D bank, 2 for the Celsius bank. The indices
only order commands; PCRTC START at `MMIO 600800h` selects the visible page,
so the driver times the START write and the read-index advance to the
page-latch window ([display chapter](nvidia-nv15-display.md)). NVIDIA's
OpenGL driver (71.89, XP) programs `9Fh:0120h = 0`, `0124h = 1` and
`0128h = 2` but sends no `012Ch`–`0134h`; NVIDIA's Direct3D drivers flip through
the Celsius bank and write the START register before setting `40071Ch` bit 1
([PGRAPH flip indices](nvidia-nv15-pgraph.md#flip-indices)).

### CPU image, indexed upload and stretch

These classes take pixels from the command stream. An upload stops consuming
data when its input rectangle is complete; clipped pixels still consume
data.

#### `61h`, `65h`, `8Ah` and `21h` image from CPU (IFC)

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE (`8Ah`) | Any | |
| `0184h` | COLOR_KEY | `57h` (`21h`: `17h`) | |
| `0188h` | CLIP | `19h` | |
| `018Ch` | PATTERN | `44h` (`21h`: `18h`) | |
| `0190h` | ROP | `43h` | |
| `0194h` | BETA1 | `12h` | |
| `0198h` | BETA4 (`61h`, `65h`, `8Ah`) / SURFACE_DST (`21h`, `58h`) | | |
| `019Ch` | SURFACE (`61h`, `65h`, `8Ah`) | `42h` or `62h` | |
| `02F8h` | COLOR_CONVERSION (`65h`, `8Ah`) | 0–2 | |
| `02FCh` | OPERATION | 0–5 (`21h`: 0–2) | |
| `0300h` | COLOR_FORMAT | 1 R5G6B5, 2 A1R5G5B5, 3 X1R5G5B5, 4 A8R8G8B8, 5 X8R8G8B8 (`21h`: 1 is Y8) | Internal codes `Ah`, `6h`, `7h`, `Dh`, `Eh` (`21h` value 1: `1h`). |
| `0304h` | POINT | Point | Destination top-left. |
| `0308h` | SIZE_OUT | Size | Area drawn. |
| `030Ch` | SIZE_IN | Size | Size of the image in the stream; restarts the stream. |
| `0400h + 4*i` | COLOR | Pixels | `61h`, `65h`: i < 1792. `21h`: i < 32. Each word draws. |
| `0400h + 8*i`, i < 896 | COLOR_A (`8Ah`) | Pixels | Latched. |
| `0404h + 8*i` | COLOR_B (`8Ah`) | Pixels | Draws the latched word, then this word. |

Pixels are packed little-endian: a 15- or 16-bit format carries two pixels per
word, the first in bits 15:0; a 32-bit format one pixel per word; `21h`'s Y8
four, the first in bits 7:0. Colour pixels convert by their channels into
R5G6B5 and 32-bit surfaces. Y8 pixels land as they are in a Y8
surface and as grey (Y in each channel) in a colour surface, as NV1 and NV3
expand Y8 (envytools' pgraph_expand_color; envytools leaves NV4-family IFC
draws untested). The stream
runs across SIZE_IN in raster order. Pixels whose column is at or beyond the
SIZE_OUT width, or whose row is at or beyond its height, are consumed but not
drawn. Drivers pad each source row to whole words and set SIZE_IN to the
padded width; nouveau pads rows to 8 bytes so each row fills COLOR_A/COLOR_B
pairs. The index within the method array does not select a position: every
write continues the stream, so a large image reuses the array.

#### `60h` and `64h` indexed image from CPU (IIFC)

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0184h` | DMA_LUT | Handle of `02h`, `3Dh`, `30h` | Palette memory (word C bits 15:0). |
| `0188h` | COLOR_KEY | `57h` | |
| `018Ch` | CLIP | `19h` | |
| `0190h` | PATTERN | `44h` | |
| `0194h` | ROP | `43h` | |
| `0198h` | BETA1 | `12h` | |
| `019Ch` | BETA4 | `72h` | |
| `01A0h` | SURFACE | `42h`, `52h`; `64h` also `62h` | |
| `03E0h` | COLOR_CONVERSION (`64h`) | 0–2 | |
| `03E4h` | OPERATION | 0–5 | |
| `03E8h` | COLOR_FORMAT | 1 R5G6B5, 2 A1R5G5B5, 3 X1R5G5B5, 4 A8R8G8B8, 5 X8R8G8B8 | Format of the palette entries. |
| `03ECh` | INDEX_FORMAT | 0 or 1 | Index width (see Open hardware checks). Above 1 is a data error; bit 0 is stored all the same. |
| `03F0h` | LUT_OFFSET | Byte offset | Start of the palette in DMA_LUT. |
| `03F4h` | POINT | Point | Destination top-left. |
| `03F8h` | SIZE_OUT | Size | |
| `03FCh` | SIZE_IN | Size | Restarts the stream. |
| `0400h + 4*i`, i < 1792 | INDICES | Packed indices | Each index selects palette entry `LUT_OFFSET + index*entry_size`. |

A palette entry has the size of its color format: 2 bytes for the 16-bit
formats, 4 for the 32-bit ones. 8-bit indices are packed little-endian, the
first index in bits 7:0.

#### `76h`, `66h` and `36h` stretched image from CPU (SIFC)

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0184h` | COLOR_KEY | `57h` (`36h`: `17h`) | |
| `0188h` | PATTERN | `44h` (`36h`: `18h`) | |
| `018Ch` | ROP | `43h` | |
| `0190h` | BETA1 | `12h` | |
| `0194h` | BETA4 (`76h`, `66h`) / SURFACE_DST (`36h`, `58h`) | | |
| `0198h` | SURFACE (`76h`, `66h`) | `42h` or `62h` | |
| `02F8h` | COLOR_CONVERSION (`66h`) | 0–2 | |
| `02FCh` | OPERATION | 0–5 (`36h`: 0–2) | |
| `0300h` | COLOR_FORMAT | As IFC | |
| `0304h` | SIZE_IN | Size, in source pixels | |
| `0308h` | DX_DS | 12.20 | Destination pixels per source pixel, horizontally. |
| `030Ch` | DY_DT | 12.20 | Destination pixels per source pixel, vertically. |
| `0310h` | CLIP_POINT | Point | Object clip, top-left. |
| `0314h` | CLIP_SIZE | Size | Object clip size; pixels in `[x, x+w) × [y, y+h)` are drawn. |
| `0318h` | POINT | 12.4 point | Destination of the source's top-left corner; restarts the stream. |
| `0400h + 4*i`, i < 1792 | COLOR | Pixels | Packed as for IFC. |

SIFC has no CLIP input: it clips with its own CLIP_POINT and CLIP_SIZE.
X8R8G8B8 words into a Y8 surface carry four 8-bit pixels, as for IFC:
Detonator 30.82 for Win9x draws its 8 bpp desktop that way on the TNT2.
Source pixel `(u, v)` covers the destination region from
`POINT + (u*DX_DS, v*DY_DT)` to `POINT + ((u+1)*DX_DS, (v+1)*DY_DT)`: the
pixels whose centres lie from the lesser end to before the greater. The
drivers write DX_DS and DY_DT as `(dst << 20) / src + 1` (XP 29.57's
`bltSlowStoVBlt`, Win9x 30.82's DirectDraw, 3DMark2000's `00100001h`), so
an unstretched blit steps a little over 1.0; under the centres each pixel
lands in place, where the left edges took two columns and rows for the
first pixel and moved the image right and down by one. The NV.2D stretch
vectors were recorded again for this rule: run under both rules, 194 of
300 changed (47735 pixels), each pixel where a texel boundary lies in its
left half and nowhere else; mirrored on both axes at the drivers' steps,
none changes. For 2×
horizontal and 1× vertical, write `00200000h` and `00100000h`. A negative
step mirrors: the pixels run leftwards or upwards from POINT, so with
`FFF00000h` and POINT at the right edge (exclusive) the image comes out
reversed in place. A step of 0 covers nothing. XP 29.57's
`bltSlowStoVBlt` mirrors blits from system memory that way
(DDBLTFX_MIRRORLEFTRIGHT and _MIRRORUPDOWN): DX_DS `-((dstW << 20) / srcW
+ 1)` and POINT one past the right edge (the bottom edge for DY_DT), the
clip the destination rectangle, the pixels sent to `0400h` in runs of up
to 63 words. Where that point puts the first column on hardware is open:
under the model's rule it shifts the image right by one pixel, the
first column clipped and the last left as it was.

#### `7Bh` texture from CPU (TFC)

TFC uploads texels into a swizzled surface (`52h`) or a linear surface pair
(`62h`). It has no pixel operations: texels are stored as given into a
surface of their size or a Y surface, and convert by channels as image pixels
do into a surface of the other size (16-bit texels into a 32-bit surface or
back). envytools' `nv04_pgraph_formats` gives `7Bh` on the NV10 family the
source and surface format pair of the IFC classes; its TFC tests stop at the
methods, so the converted values are the model's, as for images.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE | Any | |
| `0184h` | SURFACE | `52h` or `62h` | |
| `02FCh` | COLOR_CONVERSION | 0–2 | |
| `0300h` | COLOR_FORMAT | 1 R5G6B5, 2 A1R5G5B5, 3 X1R5G5B5, 4 A8R8G8B8, 5 X8R8G8B8 | |
| `0304h` | POINT | Point | Destination texel of the first input texel. |
| `0308h` | SIZE | Size | Input image size; restarts the stream. |
| `030Ch` | CLIP_HORIZONTAL | X `[15:0]`, width `[31:16]` | Texels with `X <= x < X + width` are written. |
| `0310h` | CLIP_VERTICAL | Y `[15:0]`, height `[31:16]` | Same for rows. |
| `0400h + 8*i`, i < 896 | COLOR_A | Texels | Latched. |
| `0404h + 8*i` | COLOR_B | Texels | Writes the latched word, then this word. |

A pair carries 8 bytes: four 16-bit texels or two 32-bit texels, first texel
in the low bits of COLOR_A. On a swizzled target, texel `(x, y)` goes to its
Morton address ([Swizzled surfaces](#swizzled-surfaces)).

### `77h`, `63h`, `89h` and `37h` scaled image from memory (SIFM)

SIFM reads an image from a DMA object, resamples it and draws it.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE (`89h`) | Any | |
| `0184h` | DMA_IMAGE | Handle of `02h`, `3Dh`, `30h` | Source image memory (word C bits 15:0). |
| `0188h` | PATTERN | `44h` (`37h`: `18h`) | |
| `018Ch` | ROP | `43h` | |
| `0190h` | BETA1 | `12h` | |
| `0194h` | BETA4 (`77h`, `63h`, `89h`) / SURFACE_DST (`37h`, `58h`) | | |
| `0198h` | SURFACE (`77h`: `42h`, `52h`; `63h`, `89h`: also `62h`) | | |
| `02FCh` | COLOR_CONVERSION (`63h`, `89h`) | 0–2 | |
| `0300h` | COLOR_FORMAT | 1 A1R5G5B5, 2 X1R5G5B5, 3 A8R8G8B8, 4 X8R8G8B8, 5 V8YB8U8YA8, 6 YB8V8YA8U8, 7 R5G6B5, 8 Y8, 9 AY8 | `37h`: 1–6. `77h`, `63h`: 1–7. `89h`: 1–9. Internal codes `6h`, `7h`, `Dh`, `Eh`, `12h`, `13h`, `Ah`, `1h`, `15h`. |
| `0304h` | OPERATION | 0–5 (`37h`: 0–2) | |
| `0308h` | CLIP_POINT | Point | Object clip, top-left. |
| `030Ch` | CLIP_SIZE | Size | Object clip size. |
| `0310h` | OUT_POINT | Point | Destination top-left. |
| `0314h` | OUT_SIZE | Size | Destination size. |
| `0318h` | DU_DX | 12.20 | Source pixels per destination pixel, horizontally. |
| `031Ch` | DV_DY | 12.20 | Source pixels per destination pixel, vertically. |
| `0400h` | IN_SIZE | Size | Width even; each half at most 2047 (`37h`: at most 1024); nonzero. |
| `0404h` | IN_FORMAT | Pitch `[15:0]`, origin `[23:16]`, filter `[31:24]` | Origin 1 CENTER, 2 CORNER. Filter 0 point sample (ZOH), 1 bilinear (FOH). `77h`, `63h`: pitch below `2000h`. `37h`: the whole word below `2000h`; it keeps origin and filter as they were. PGRAPH keeps origin bits 17:16 and filter bit 24 (envytools' MthdSifmPitch). |
| `0408h` | IN_OFFSET | Byte offset | Image start in DMA_IMAGE. |
| `040Ch` | IN_POINT | 12.4, U `[15:0]`, V `[31:16]` | Source position of the destination's top-left; starts the operation. |

Destination pixel `(x, y)` samples the source at
`IN_POINT + ((x - OUT_X)*DU_DX, (y - OUT_Y)*DV_DY)`. Origin selects whether
that position refers to texel centers or texel corners; filter 0 takes one
texel and filter 1 interpolates between four. Source row `v` starts at
`IN_OFFSET + v*pitch`. Only pixels inside both the destination rectangle and
the object clip are drawn. Values the methods take only as data errors are
drawn as stored: origin 0 and 3 sample at the corner, as NV3's SIFM does, and
an IN_SIZE without width or height draws nothing (`2d:SIFM values`).

### `38h` and `88h` DVD subpicture

The DVD class blends a YUV overlay (the subpicture) over a YUV image and
writes a YUV output, each with its own scaling. The output DMA is surface
index 4.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0108h` | WAIT_FOR_IDLE (`88h`) | Any | |
| `0184h` | DMA_OVERLAY | Handle of `02h`, `3Dh`, `30h` | Subpicture memory. |
| `0188h` | DMA_IMAGEIN | Handle of `02h`, `3Dh`, `30h` | Input image memory. |
| `018Ch` | DMA_IMAGEOUT | Handle of `03h`, `3Dh`, `30h` | Output memory (surface index 4). |
| `0300h` | IMAGEOUT_POINT | Point; X even | A negative point is clipped at the surface's origin, as SIFM's: the two take the point through one method (envytools' MthdSifmXy stores it with its clip status). |
| `0304h` | IMAGEOUT_SIZE | Size; W even | |
| `0308h` | IMAGEOUT_FORMAT | Pitch `[15:0]`, color `[31:16]`: 1 V8YB8U8YA8, 2 YB8V8YA8U8 | `88h`: pitch a multiple of 64. `38h`: a multiple of 32 below `2000h`. |
| `030Ch` | IMAGEOUT_OFFSET | Byte offset, 32-byte aligned | |
| `0310h` | IMAGEIN_DELTA_DU_DX | 12.20 | |
| `0314h` | IMAGEIN_DELTA_DV_DY | 12.20 | |
| `0318h` | IMAGEIN_SIZE | Size; each half 1–2047, W even | |
| `031Ch` | IMAGEIN_FORMAT | Pitch `[15:0]`, color `[31:16]`: 1 V8YB8U8YA8, 2 YB8V8YA8U8 | `38h`: pitch below `2000h`. |
| `0320h` | IMAGEIN_OFFSET | Byte offset | |
| `0324h` | IMAGEIN_POINT | 12.4 | |
| `0328h` | OVERLAY_DELTA_DU_DX | 12.20 | |
| `032Ch` | OVERLAY_DELTA_DV_DY | 12.20 | |
| `0330h` | OVERLAY_SIZE | Size; as IMAGEIN_SIZE | |
| `0334h` | OVERLAY_FORMAT | Pitch `[15:0]` below `2000h`, color `[31:16]`: 1 A8V8U8Y8, 2 A4V6YB6A4U6YA6, 3 TRANSPARENT | |
| `0338h` | OVERLAY_OFFSET | Byte offset | |
| `033Ch` | OVERLAY_POINT | 12.4 | Starts the operation. |

A value outside these ranges is a data error under DEBUG_3 bit 20 and is stored all the same (envytools'
`pgraph_class_sifm.cc`).

PGRAPH keeps each value in a context word (envytools' `Dvd::mthds`): IMAGEOUT_POINT at vertex 0's X and vertex 4's Y,
IMAGEOUT_SIZE as vertex 1 (the right edge, the height), IMAGEOUT_FORMAT and _OFFSET as surface 4's pitch, offset and
SURFACE_FORMAT bits 19:16 (`Eh`, `Fh`), the DU_DX steps in `40050Ch` and `400584h`, the DV_DY steps at vertex 3 (Y the
input's, X the overlay's), the sizes in MISC24 (`400510h`, `400570h`, `400574h`), the points in `40057Ch` and `400580h`,
the pitches in DMA_PITCH's halves, the offsets in `401000h` and `401004h`, and the colour formats in DVD_FORMAT
(`400764h`; `400774h` on the NV10 family). The resource managers save and restore all of them with a channel
(`nvHalGrUnloadChannelContext_NV04` and `_NV10`), so a channel switched out between its setup and OVERLAY_POINT draws
its own picture when it returns.

Detonator 3.68, 30.82 and 71.84 for Win98 send one `38h` draw for a YUY2 overlay on the TNT and TNT2 (`NV4_TRACE`):
IMAGEIN is the application's 320×240 surface (`031Ch` `00010280h`), IMAGEOUT the buffer the overlay then shows (`0304h`
`01E00140h`, 480 rows; 3.68 322 wide), DU_DX 1.0, and OVERLAY the same buffer, size and steps as IMAGEIN with format 3 and
OVERLAY_POINT 0, so there is nothing to blend. DV_DY is 3.68's `(((H − 1) << 16) / (N + 1)) << 4` (`N + 2` before NV5),
`7F330h`, and 30.82's and 71.84's `((H − 1) << 20) / (N − 1)`, `7FBB9h`: 239 rows over 479. IMAGEIN_POINT is 0 (3.68), −½
and −½ (30.82, `FFF8FFF8h`) and x −½, y −¼ (71.84, `FFFCFFF8h`, minus half a step each way). Not seen from them: another
overlay format, or columns scaled (3.68's code scales them when the source is wider than the window by more than the
overlay's own reduction; XP 29.57's `vppPreScale` with DU_DX `((W − 1) << 20) / (N − 1)` and IMAGEIN_POINT −½, −½). The
model draws format 3 with columns scaled and either 4:2:2 order ([model choices](#model-choices)).

### `39h` memory to memory format (M2MF)

M2MF copies a rectangle of bytes between two DMA objects, which may be in
VRAM, system memory or the AGP aperture. It always writes the transfer
notifier at `notifier+10h` when a transfer completes, so it needs a notifier
DMA object with a limit of at least `1Fh` even when the driver never polls.

| Method | Name | Data | Effect |
| --- | --- | --- | --- |
| `0180h` | DMA_NOTIFY | Handle of `03h`, `3Dh` | Notifier memory, limit at least `1Fh`. |
| `0184h` | DMA_BUFFER_IN | Handle of `02h`, `3Dh`, `30h` | Source (word C bits 15:0). |
| `0188h` | DMA_BUFFER_OUT | Handle of `03h`, `3Dh`, `30h` | Destination (word C bits 31:16). |
| `030Ch` | OFFSET_IN | Byte offset | Start of the first source line. |
| `0310h` | OFFSET_OUT | Byte offset | Start of the first destination line. |
| `0314h` | PITCH_IN | Signed, 16 bits kept | Bytes from one source line to the next. |
| `0318h` | PITCH_OUT | Signed, 16 bits kept | Bytes between destination lines. |
| `031Ch` | LINE_LENGTH_IN | Below `400000h` | Bytes moved per line. |
| `0320h` | LINE_COUNT | Below `800h` | Lines. |
| `0324h` | FORMAT | Input increment `[2:0]`, output increment `[10:8]`; each 1, 2 or 4; other bits 0 | Bytes between those moved; `0101h` copies bytes. |
| `0328h` | BUFFER_NOTIFY | Any; bit 0 set also interrupts | Starts the transfer. |

Line `n` moves `LINE_LENGTH_IN` bytes: byte `i` from `OFFSET_IN +
n*PITCH_IN + i*in` to `OFFSET_OUT + n*PITCH_OUT + i*out`, `in` and `out`
FORMAT's increments (rnndb's INPUT_INC and OUTPUT_INC); the bytes between
stay. XP 29.57's `vppConvert` (from `VppDoFlip`) packs YV12, YVU9 and the
like into a YUY2 work surface with `0201h` (luma) and `0401h` (chroma),
LINE_LENGTH_IN the plane's width in samples; `vppColourControl` (TNT, TNT2)
takes the luma out with `0102h` and back with `0202h`, and `vppFSMirror`
and `nvMoComp` send `0201h`; 3.68, 5.32 and 30.82 send the same. The model
moves the bytes of a line as gfx3d byte copies, each side's bytes its
increment apart, and reads the system memory bytes between those it writes
first. NVIDIA's headers declare the pitches signed,
and the pitch register keeps 16 bits of each: NVIDIA's Linux 71.86 reads
OpenGL's back buffer bottom-up on the TNT with PITCH_IN `FFFFFB00h`
(−1280). envytools makes a pitch past `7FFFh` a data error; the model
raises none, as no trace shows what NVIDIA's resource manager does with
one. Another value outside the table's ranges is a data error under
DEBUG_3 bit 20, stored masked; the TNT checks FORMAT bits 7:3 only, later
chips every bit but the increments. Binding the output before the input is
a state error. With value 1 the completion also raises the
PGRAPH BUFFER_NOTIFY interrupt (PGRAPH chapter). An access beyond a DMA
object's limit or through an invalid page entry is a DMA fault; the
resulting interrupt and notifier contents are not measured on NV15 (Open
hardware checks). A DMA object that targets system memory needs PCI bus
mastering enabled.

## Programming sequences

### Objects used in the examples

The examples use channel 0 and a 640×480 RGB565 screen at `VRAM 0` with a
pitch of 1280 (`500h`) bytes, so pixel `(x, y)` is at `VRAM y*500h + 2*x`.
Each handle below has a RAMHT entry built as in the
[PFIFO worked example](nvidia-nv15-pfifo.md#dma-packets-and-a-worked-control-example).
A PGRAPH object's instance starts with its class in word A and zeros
elsewhere unless stated.

| Handle | Class | Instance words | Purpose |
| --- | --- | --- | --- |
| `1001h` | `3Dh` | `0000303Dh`, `01FFFFFFh`, `00000003h` | All 32 MiB of VRAM, linear, read/write |
| `1002h` | `3Dh` | `0000303Dh`, `0000001Fh`, `01E00003h` | Notifier at `VRAM 1E00000h`, two records |
| `1019h` | `19h` | `00000019h` | User clip |
| `1043h` | `43h` | `00000043h` | ROP |
| `1044h` | `44h` | `00000044h` | Pattern |
| `1052h` | `52h` | `00000052h` | Swizzled surface |
| `1062h` | `62h` | `00000062h` | Screen surface pair |
| `105Eh` | `5Eh` | `0000005Eh` | Rectangles |
| `104Ah` | `4Ah` | `0001804Ah` | GDI with OPERATION 3 preset in word A |
| `109Fh` | `9Fh` | `0000009Fh` | Blit and flips |
| `1065h`, `1064h`, `1066h`, `1089h`, `107Bh`, `1039h` | as the number | class only | Image classes and M2MF |

The VRAM DMA flags `0000303Dh` are class `3Dh`, page table present (bit 12),
linear (bit 13) and target VRAM ([PFIFO DMA objects](nvidia-nv15-pfifo.md#dma-objects)).
Its page entry `00000003h` is page 0, present and writable.

### Surface and clip setup

```text
 driver                               PFIFO / PGRAPH                    VRAM
 ------                               --------------                    ----
 sub 0: 0000h = 1062h --------------> bind 62h
 0184h, 0188h = 1001h --------------> source, destination base 0,
                                       limit 01FFFFFFh
 0300h = 4 -------------------------> R5G6B5, 400724h[7:0] = 55h
 0304h = 05000500h -----------------> pitches 500h, 500h
 0308h, 030Ch = 0 ------------------> offsets 0, 0
 sub 1: 0000h = 1019h --------------> bind 19h
 0300h = 00000000h,
 0304h = 01E00280h -----------------> clip [0,640) x [0,480)
```

As DMA pushbuffer words (header = count << 18 | subchannel << 13 | method):

```text
 00040000h 00001062h                       sub 0 method 0000h: bind 62h
 00080184h 00001001h 00001001h             sub 0 0184h-0188h: DMA objects
 00100300h 00000004h 05000500h 00000000h 00000000h
                                           sub 0 0300h-030Ch
 00042000h 00001019h                       sub 1 method 0000h: bind 19h
 00082300h 00000000h 01E00280h             sub 1 0300h-0304h: clip
```

### Solid fill

```text
 driver                               PGRAPH 5Eh                        VRAM
 ------                               ----------                        ----
 sub 4: 0000h = 105Eh --------------> bind
 0184h = 1019h, 0198h = 1062h ------> clip and surface bound
 02FCh = 3 -------------------------> SRCCOPY
 0300h = 1, 0304h = 0000F800h ------> X16R5G6B5 red
 0400h = 00140010h -----------------> point (16, 20)
 0404h = 00080004h -----------------> 4 x 8 rectangle ----------------> pixels
```

Pushbuffer words: `00048000h 0000105Eh`, `00048184h 00001019h`,
`00048198h 00001062h`, `000482FCh 00000003h`,
`00088300h 00000001h 0000F800h`, `00088400h 00140010h 00080004h`. The fill
covers X 16–19 and Y 20–27: `VRAM 6420h`–`6427h` and seven more rows at
`500h` steps, ending at `VRAM 8720h`–`8727h`, all reading `F800h` per
pixel (bytes `00h F8h`). `VRAM 641Eh` and `6428h` keep their old values.

A clip test: with `0400h=00020001h` and `0404h=00020003h` the same object
fills X 1–3 and Y 2–3. After `19h:0300h=00000000h` and
`19h:0304h=00100003h`, the clip's right edge is 3, so column 3 keeps its old
value.

### Pattern and ROP fill

ROP `CAh` takes source bits where the pattern is 1 and keeps destination
bits where it is 0. This example paints every eighth row.

```text
 driver                               PGRAPH                            VRAM
 ------                               ------                            ----
 sub 2: 0000h = 1043h, 0300h = CAh -> ROP
 sub 3: 0000h = 1044h --------------> pattern object
 0300h = 1, 0304h = 2 --------------> A16R5G6B5 colors, LE bits
 0308h = 0, 030Ch = 1 --------------> 8x8 monochrome
 0310h = 0, 0314h = 0000FFFFh ------> bit 0 color, bit 1 color
 0318h = 000000FFh, 031Ch = 0 ------> row 0 all ones
 sub 4 (5Eh): 0188h = 1044h,
   018Ch = 1043h, 02FCh = 1 --------> ROP_AND with pattern
 0304h = 000007E0h, 0400h = 0,
   0404h = 00080008h ---------------> 8 x 8 at (0, 0) ----------------> row 0
```

Row 0 of the block reads `07E0h`; rows 1–7 keep their previous contents.

### Text with a GDI bitmap

```text
 driver                               PGRAPH 4Ah                        VRAM
 ------                               ----------                        ----
 sub 5: 0000h = 104Ah --------------> bind, OPERATION 3 from word A
 0198h = 1062h ---------------------> surface
 0300h = 1, 0304h = 1 --------------> X16R5G6B5, CGA6
 07ECh = 0, 07F0h = 01E00280h ------> object clip [0,640) x [0,480)
 07F4h = 0000FFFFh -----------------> white
 07F8h = 00020008h -----------------> 8 x 2 bitmap
 07FCh = 00100020h -----------------> at (32, 16)
 0800h = 0000FF81h -----------------> 16 bits ------------------------> glyph
```

Byte 0 (`81h`) is row 0 and byte 1 (`FFh`) row 1. With CGA6, bit 7 of each
byte is the leftmost pixel. Pixels (32, 16) and (39, 16) and all of row 17
from X 32 to 39 become `FFFFh`: `VRAM 5040h`, `504Eh` and
`5540h`–`554Fh`. Pixels (33, 16) to (38, 16) keep their old values. The
opaque group E works the same way with COLOR0_E for 0 bits.

### Blit

```text
 driver                               PGRAPH 9Fh                        VRAM
 ------                               ----------                        ----
 sub 6: 0000h = 109Fh --------------> bind
 0188h = 1019h, 019Ch = 1062h ------> clip and surface pair
 02FCh = 3 -------------------------> SRCCOPY
 0300h = 00000000h -----------------> source (0, 0)
 0304h = 00010008h -----------------> destination (8, 1)
 0308h = 00020004h -----------------> 4 x 2 --------------------------> copy
 0108h = 0 -------------------------> wait for idle
```

`VRAM 0510h`–`0517h` receive `VRAM 0000h`–`0007h`, and `VRAM 0A10h`–`0A17h`
receive `VRAM 0500h`–`0507h`. A source pixel's word is copied unchanged
because both surfaces are R5G6B5.

### Present with the 2D flip queue

The write index names the buffer being drawn and the read index the buffer
being shown. With two buffers at `VRAM 0` and `VRAM 96000h`:

```text
 driver FIFO             PGRAPH 9Fh                 CPU at vblank       PCRTC
 -----------             ----------                 -------------       -----
 0128h = 2, 0120h = 0,
 0124h = 1 ------------> modulus 2, read 0, write 1
 draw into buffer 1 ---> render to VRAM 96000h
 0108h = 0 ------------> wait for idle
 012Ch ----------------> write = 0 (wraps)
 0130h = 0 ------------> holds: read == write
                                                    START = 96000h ---> 600800h
                         read = 1, FIFO resumes <-- MMIO 40071Ch = 1
 draw into buffer 0 ---> render to VRAM 0
```

A held `0130h` blocks every later method of its channel. A driver that
advances the read index from the command stream with `9Fh:0134h=0` must
queue it before the `0130h` it is meant to release; the index then advances
at the next vertical blank, so the `0130h` waits for it. Linux 71.86's X
driver syncs Xv blits to the vblank that way (`_nv000487X`: `012Ch`,
`0134h = 0`, `0100h`, `0130h`), and Win98 5.32's OpenGL its blit swaps.

| Step | Write | Read | Result |
| --- | --- | --- | --- |
| After setup | 1 | 0 | Draw into buffer 1 while buffer 0 is shown. |
| After `012Ch` | 0 | 0 | `0130h` holds the FIFO: buffer 0 is still visible. |
| After START and `40071Ch=1` | 0 | 1 | `0130h` retires; drawing into buffer 0 starts. |
| Next frame's `012Ch` | 1 | 1 | `0130h` holds until the next flip advances read to 0. |

In HSYNC start-address mode the next active line uses the new START. Check the
destination pixels, the retained source and the visible page.

### CPU upload

```text
 driver                PFIFO               PGRAPH 65h                  VRAM
 ------                -----               ----------                  ----
 0000h = 1065h ------> RAMHT lookup -----> bind on subchannel 7
 019Ch = 1062h ------> RAMHT lookup -----> surface pair bound
 02FCh = 3, 0300h = 1 -------------------> SRCCOPY, R5G6B5 input
 0304h = 00320064h ----------------------> point (100, 50)
 0308h = 00020002h ----------------------> output 2 x 2
 030Ch = 00020002h ----------------------> input 2 x 2, stream reset
 0400h = 07E0F800h ----------------------> row 0 --------------------> pixels
 0404h = FFFF001Fh ----------------------> row 1 --------------------> pixels
```

`VRAM FAC8h` reads `F800h`, `FACAh` `07E0h`, `FFC8h` `001Fh` and `FFCAh`
`FFFFh`. With `8Ah` the same words go to `0400h` and `0404h` as one pair; the
pixels appear after the `0404h` write.

### Indexed upload

A four-entry R5G6B5 palette at `VRAM 100000h` holds `0000h`, `F800h`,
`07E0h` and `001Fh`.

```text
 driver                               PGRAPH 64h                        VRAM
 ------                               ----------                        ----
 sub 7: 0000h = 1064h --------------> bind
 0184h = 1001h, 01A0h = 1062h ------> palette DMA, surface
 03E4h = 3, 03E8h = 1 --------------> SRCCOPY, R5G6B5 palette
 03ECh = 0, 03F0h = 00100000h ------> index format, palette offset
 03F4h = 00640000h -----------------> point (0, 100)
 03F8h = 00010004h,
 03FCh = 00010004h -----------------> 4 x 1
 0400h = 03020100h -----------------> indices 0, 1, 2, 3 -------------> pixels
```

With 8-bit indices (Open hardware checks), `VRAM 1F400h`–`1F407h` read
`0000h`, `F800h`, `07E0h`, `001Fh`.

### Stretched upload

```text
 driver                               PGRAPH 66h                        VRAM
 ------                               ----------                        ----
 sub 7: 0000h = 1066h,
 0198h = 1062h ---------------------> bind, surface
 02FCh = 3, 0300h = 1 --------------> SRCCOPY, R5G6B5
 0304h = 00010002h -----------------> source 2 x 1
 0308h = 00200000h,
 030Ch = 00100000h -----------------> 2.0 across, 1.0 down
 0310h = 0, 0314h = 01E00280h ------> object clip
 0318h = 005000A0h -----------------> point (10.0, 5.0)
 0400h = 07E0F800h -----------------> two source pixels --------------> 4 pixels
```

Source pixel 0 covers X 10–11 and pixel 1 covers X 12–13 of row 5:
`VRAM 1914h` and `1916h` read `F800h`, `1918h` and `191Ah` read `07E0h`.
`1912h` and `191Ch` keep their old values. This integer case does not depend
on edge rounding.

### Scaled image from memory

An 8×8 R5G6B5 image at `VRAM 200000h` with a 16-byte pitch is halved into a
4×4 block at (16, 200).

```text
 driver                               PGRAPH 89h                        VRAM
 ------                               ----------                        ----
 sub 7: 0000h = 1089h --------------> bind
 0184h = 1001h, 0198h = 1062h ------> image DMA, surface
 0300h = 7, 0304h = 3 --------------> R5G6B5 source, SRCCOPY
 0308h = 0, 030Ch = 01E00280h ------> object clip
 0310h = 00C80010h,
 0314h = 00040004h -----------------> output (16, 200), 4 x 4
 0318h = 00200000h,
 031Ch = 00200000h -----------------> 2.0 source pixels per pixel
 0400h = 00080008h -----------------> input 8 x 8
 0404h = 00020010h -----------------> pitch 10h, CORNER, point sample
 0408h = 00200000h -----------------> image offset
 040Ch = 00000000h -----------------> start at source (0, 0) ---------> 16 pixels
```

Destination `(16+i, 200+j)` takes source `(2i, 2j)`: the word at
`VRAM 3E820h + 2*i + 500h*j` equals the word at
`VRAM 200000h + 4*i + 20h*j`.

### Swizzled texture upload

Upload an 8×8 R5G6B5 texture into a swizzled surface at `VRAM 300000h`.

```text
 driver                               PGRAPH                            VRAM
 ------                               ------                            ----
 sub 2: 0000h = 1052h --------------> bind 52h
 0184h = 1001h ---------------------> surface DMA
 0300h = 03030004h -----------------> R5G6B5, U = 3, V = 3
 0304h = 00300000h -----------------> offset
 sub 7: 0000h = 107Bh,
 0184h = 1052h ---------------------> bind TFC to the swizzled surface
 0300h = 1 -------------------------> R5G6B5 texels
 0304h = 0, 0308h = 00080008h ------> point (0, 0), 8 x 8
 030Ch = 00080000h,
 0310h = 00080000h -----------------> clip X 0-7, Y 0-7
 0400h, 0404h ... 0478h, 047Ch -----> 16 pairs, 4 texels each --------> Morton
```

The texels arrive in raster order. Texel (2, 0) is at `VRAM 300008h`,
texel (1, 1) at `300006h` and texel (3, 2) at `30001Ah`. The same upload can
use `89h` with `0198h = 1052h`, SRCCOPY, DU_DX and DV_DY `00100000h`, point
sampling and an integer IN_POINT, reading the texture from memory instead of
the command stream.

### M2MF copy

Copy two 16-byte lines from `VRAM 200000h` (pitch `10h`) to `VRAM 300000h`
(pitch `500h`).

```text
 driver                               PGRAPH 39h                  memory (DMA)
 ------                               ----------                  ------------
 write 8000h at VRAM 1E0001Eh ----------------------------------> pending
 sub 7: 0000h = 1039h --------------> bind
 0180h = 1002h ---------------------> notifier
 0184h = 1001h, 0188h = 1001h ------> input, output DMA
 030Ch = 00200000h,
 0310h = 00300000h -----------------> offsets
 0314h = 10h, 0318h = 500h ---------> pitches
 031Ch = 10h, 0320h = 2 ------------> 16 bytes x 2 lines
 0324h = 0101h ---------------------> byte copy
 0328h = 0 -------------------------> copy ---------------------> lines
                                      write record at +10h -----> notifier
 poll VRAM 1E0001Eh until 0 <------------------------------------ 0 = done
```

`VRAM 300000h`–`30000Fh` receive `VRAM 200000h`–`20000Fh`, and
`VRAM 300500h`–`30050Fh` receive `VRAM 200010h`–`20001Fh`. The record at
`VRAM 1E00010h` holds the PTIMER time in its first 8 bytes and zeros after
it. Bind `0184h` before `0188h`: on `39h` the input bind also clears the
output DMA field.

## Verify

The [firmware probe](../../tests/video/nv4_bios_smoke.py) boots the real
VBIOS and drives one class per run; its
[assembly](../../tests/video/nv4_bios_smoke.asm) shows the object words,
method writes and expected pixels. Select the NV15 board with `--nv15`; the
script rejects probes the board does not support.

| Area | Probes |
| --- | --- |
| Surfaces and clip | `--surface2d`, `--surface2d-notify`, `--2d-setup`, `--clip`, `--swizzled-format`, `--swizzled-dma`, `--tiled-blit` |
| Solid shapes and ROPs | `--draw-rect`, `--rop`, `--pattern`, `--pattern-fill`, `--pattern-formats`, `--color-pattern`, `--fill-y32`, `--fill-y32-rop`, `--fill-y32-pattern-rop`, `--line-surface`, `--xp-gdi-line`, `--xp-gdi-line32`, `--solid-triangle-setup`, `--draw-solid-triangle`, `--draw-solid-mesh` |
| GDI | `--gdi-setup`, `--solid-rect`, `--clipped-rect`, `--gdi-mono`, `--gdi-mask`, `--gdi-pattern-mask`, `--gdi-clear-32`, `--gdi-clear-depth`, `--gdi-rgb888-to-565`, `--gdi-tiled-depth` |
| Blit and flips | `--blit`, `--blit-chroma`, `--blit-xor`, `--blit-y16`, `--blit-notify`, `--nv15-blit`, `--nv15-flip-index` |
| Image uploads | `--cpu-upload`, `--cpu-upload-rop`, `--native-ifc`, `--ifc-paired`, `--ifc-y32`, `--ifc-premult`, `--indexed-upload`, `--indexed-upload-4`, `--sifc-stretch`, `--sifc-context`, `--xp-2d-formats` |
| Textures and scaling | `--tfc-upload`, `--tfc-y8`, `--tfc-linear-y8`, `--tfc-notify`, `--swizzled-upload`, `--scaled-context`, `--scaled-operation`, `--scaled-notify`, `--scaled-linear-bilinear`, `--scaled-swizzled-center`, `--scaled-swizzled-pitch`, `--scaled-swizzled-upload` |
| Context objects and DVD | `--chroma-notify`, `--beta4-notify`, `--dvd-dma` |
| M2MF | `--m2mf-bind`, `--m2mf-copy`, `--m2mf-context`, `--m2mf-protection` |

## Model choices

The emulator (the class files in [`src/video/nvidia/`](../../src/video/nvidia/), drawing through
[`vid_nv_2d.c`](../../src/video/nvidia/vid_nv_2d.c)) makes these choices
where no NV15 measurement exists.

- A 2D object's surface counts as bound with bit 24 or bit 25 of word A
  (`graph_surface2d_bound`), as on NV10. Linux 2.6.32's `nvidiafb`
  objects carry the TNT's bit 24 on the GeForce2 GTS (`0100804Ah`), as
  xf86-video-nv's do on the GeForce 256; with bit 25 alone `nvidiafb`'s glyph
  blits (class `4Ah`, method `0C00h`) were refused (`NV4_TRACE=errors`), it
  logged "DMA Wait Lockup" and its accelerated console text came out garbled.
- The TNT's NV1 and NV3 2D classes are on the GeForce2 GTS's list too
  (envytools' hardware test, as on NV10): NV1's pattern `18h`, NV3's GDI `4Bh`
  and the single surfaces `58h`–`5Bh` take the TNT's definitions. Debian 3.0's
  `rivafb` and XFree86 3.3.6 `XF86_SVGA` bind `18h` and their first SHAPE
  (`308h`) was refused (`NV4_TRACE=errors`: BLOCKED `class=18 method=0308`):
  the console stopped and X drew nothing. XF86_SVGA's tables use `4Bh` and
  `58h`–`5Bh` too (traced on the TNT).
- NV1's beta class (`12h`) is on the GeForce2 GTS's list too, as on the TNT
  and NV10. nouveau's DDX (Debian 6 and 7) creates it and sets `BETA_1D31`
  (`300h` = `7F800000h`); without it that method stayed in CACHE1
  (`NV4_TRACE=errors`: BLOCKED `class=12 method=0300`) and X stopped.
  BLEND_AND weighs by its factor (as on NV4).
- NV5's scaled image from memory (class `63h`) is `77h` with `89h`'s colour
  conversion (`02FCh`), on the GeForce2 GTS as on NV10. NVIDIA's Linux 71.86
  creates it and sets the conversion first; refused there (`NV4_TRACE=errors`:
  BLOCKED `class=63 method=02fc`), X stopped responding.
- Classes a chip does not have (`graph_hw_classes`, the lists of envytools'
  hardware test of invalid classes, `hwtest/nv04_pgraph.cc`): any method but
  the bind and NOP raises an error with `NSOURCE` ILLEGAL_MTHD (`40h`),
  `NSTATUS` `4000h` (`4000000h` on the NV10 family), `PGRAPH_INTR` bit 0 (bit
  20, ERROR, on the NV10 family), and turns FIFO access off; the method is
  taken, and PGRAPH goes on once the driver turns access back on. Linux
  2.6.32's nouveau creates `9Fh` (NV15 and later) on the GeForce 256, logs the
  errors and goes on ([Linux drivers](nvidia-linux-drivers.md)); before, the
  method stayed in CACHE1. NOP and the bind of such a class are not covered by
  the test and are taken as before. An invalid method of a class the chip has
  raises the same error, as in envytools' tests: each class's valid methods
  per chip come from envytools' class models (`vid_nv_methods.c`, generated
  by `tests/video/nv_methods_envytools.py`), and methods those models list as
  missing hardware raise MISSING_HW ([PGRAPH](nvidia-nv15-pgraph.md)). The
  GeForce 256 and GeForce2 GTS have none of NV4's operation classes; the
  GeForce2 GTS has no `48h`.
- Draws without their state: a draw method of an object with no destination
  surface bound (context word A bits 24 or 25; the TNT2 under IGNORE_PATCHVALID
  checks no bind, [NV5](nvidia-nv5.md)) or set up (`CTX_VALID` bits 0
  and 8, and 1 and 9 for the blit's source), with the invalid color format 0,
  or with a GDI bitmap format other than 1 or 2, is taken and draws nothing.
  envytools leaves draws untested on NV4 and later ("XXX test me"), so whether
  hardware raises STATE_INVALID for them under the DEBUG_3 state check is not
  known; NVIDIA's drivers set the state before drawing.
- `18h` FORMAT 2 colors on a 16-bit surface: PGRAPH widens them and records
  X16A1R5G5B5 (8), the code of `44h`'s colors it stores as sent. The emulator
  reads them by that code, as envytools reads a new class's chroma alpha by
  `CTX_FORMAT` (`nv04_pgraph_formats`). No driver traced sends them; hardware
  is not checked.
- Unimplemented work: a valid method the model does not implement, of a class
  the chip has, stays queued in CACHE1, which stalls the channel;
  `NV4_TRACE=errors` logs it as BLOCKED. When the client frees the stalled
  channel, XP 6.50 on the TNT restarts the guest. Windows 98 3.68 on the TNT
  and NV5 frees it after about 3 s late in a run, but about a minute after
  boot, with the Welcome window half drawn, it hung: after the free call the
  RM made no access but its vblank handler's. XP 6.50 on NV5 restarted
  there. NV10 under 3.68, NV15 under 5.32, the NV10 family under 6.50 and
  71.86 free it each time (2D matrix runs). Every method leaves CACHE1 or
  raises an interrupt: the test `2d:methods never wait` sends every method
  `0100h`–`1FFCh` of every class, with no surface bound, on each board.
- Context and operation methods of the NV4-style 2D classes (`4Ah`, `5Ch`–`5Fh`,
  `60h`, `61h`, `76h`, `77h`): PGRAPH runs them itself on NV10 and NV15 while
  `DEBUG_3` bits 29 and 30 are set, as for the native classes. nouveau (Linux 3.2)
  binds `4Ah`'s pattern and ROP (`0188h`, `018Ch`) and sets `4Ah`'s and `5Fh`'s
  operation (`02FCh`) on the GeForce 256 and handles none of them as software
  methods: trapped, its kernel channel locked up at the first console text
  ("PGRAPH - ch 0/3 class 0x004a mthd 0x0188", status `4000h`). NVIDIA's
  drivers send the same methods and complete a trap too (45.23 rewrites word A
  in PRAMIN and, with FIFO access off, in the matching `CTX_CACHE_A` and in
  `CTX_SWITCH_A`), and they and nouveau set `DEBUG_3` bits 29 and 30, which
  select the hardware way on NV5 ([NV5](nvidia-nv5.md#model-choices)). With
  the bits clear they raise ILLEGAL_MTHD (envytools). The clip, chroma
  and other binds of `76h` and `77h`, and `5Dh`–`5Fh`'s, follow from the same
  rule; no NV10 trace was taken of `60h`, `76h` or `77h`.
- Operations: 0 (SRCCOPY_AND) drops a source pixel of alpha 0 before the
  colour key and the ROP (envytools' class list: `64h`, "source copy with
  0-alpha discard"). An image pixel takes the alpha of its format (A8R8G8B8,
  A1R5G5B5, an indexed image's palette entry, SIFM's AY8 byte); a filtered SIFM
  pixel takes its nearest texel's; a blit pixel has alpha only from an A8R8G8B8
  pair. X8R8G8B8, R5G6B5, Y8 and YUV pixels, and X8R8G8B8 and Y32 surfaces,
  count as alpha FFh. Solid shapes and GDI bitmaps (`4Ah`, `4Bh`) take their
  colours in X formats only (envytools' MthdSolidFormat in
  `hwtest/pgraph_class_solid.cc`: X16R5G6B5, X17R5G5B5, X8R8G8B8, NV1's X24Y8
  and X16Y16), so they never drop. Covered by `2d:SRCCOPY_AND alpha 0`;
  before, every pixel stored. SRCCOPY_PREMULT multiplies each 8-bit component
  and the alpha by the BETA4 component with `(s*f + 127)/255`; BLEND_PREMULT then adds
  `(d*(255 - alpha) + 127)/255` and saturates. BLEND_AND weighs by
  `f = (alpha*beta + 127)/255`: each component is `(s*f + 127)/255 +
  (d*(255 - f) + 127)/255`, the alpha's `s` being `f`. A 16-bit destination is
  widened to 8 bits per component first and narrowed afterwards. Every draw
  takes every operation: solid shapes, lines and GDI's bitmaps weigh their
  color with alpha FFh, images their pixels' alpha, and blits their source's,
  which only an A8R8G8B8 surface has. Operations 6 and 7, which OPERATION
  stores as data errors, leave the destination as it is. A blend into a Y8,
  Y16 or Y32 surface weighs its pixels as grey, R5G6B5 and A8R8G8B8 bits,
  untested against anything. NV3's beta blend
  weighs at 5 bits (envytools' `nv03_pgraph_rop`); no driver traced here draws
  with BLEND_AND. Covered by `2d:blend operations`; before, a solid shape, GDI
  bitmap or blit under operation 2, 4 or 5, and an image under 2, stayed in
  CACHE1.
- Format pairs: solid shapes and GDI draw every color format into every 2D
  surface format. Y8, Y16 and Y32 surfaces take the color's low bits, as NV1
  and NV3 write theirs (envytools' `pgraph_expand_color`). A surface of the
  color's own layout takes the color unchanged: R5G6B5 from X16R5G6B5,
  X1R5G5B5 from X17R5G5B5, and the 32-bit RGB surfaces from X8R8G8B8. Other
  pairs convert by channel before the ROP: a channel is widened by repeating
  its top bits or cut to its top bits, an X1R5G5B5 pixel's top bit is 0 and
  a 32-bit pixel's alpha FFh. Images (IFC, IIFC, SIFC, SIFM) draw every pixel
  format into every 2D surface format the same way, except that a 32-bit RGB
  surface takes A8R8G8B8 pixels unchanged, an A1R5G5B5 pixel keeps its alpha
  bit as 00h or FFh, a 16-bit pixel on Y32 is zero-extended, and X8R8G8B8
  words on a Y8 surface carry four 8-bit pixels (IFC and SIFC). envytools
  stops at NV3 here, so the conversion is the model's choice; the tests
  `2d:solid color formats` and `2d:image surface formats` cover every pair.
  Blits read each surface in its own format (SURFACE_FORMAT bits 7:4 for the
  source, 3:0 for the destination): a Y8, Y16 or Y32 destination takes the
  source pixel's low bits, a Y32 source gives its low bits, and surfaces of
  one layout copy pixels as they are (all the 32-bit RGB formats are one);
  other pairs convert by channel as images do, a Y8 or Y16 source's top byte
  in every channel. ROPs and color keys act on the converted pixel, the key
  in the destination's format. A surface without a format draws nothing.
  The model's choice again; `2d:blit surface formats` covers every pair and
  a Y16 ROP. TFC writes texels of a surface's size as they are, the low
  byte of each texel to Y8, and converts 16-bit texels into a 32-bit surface
  or back by channels as images do (`2d:texture from CPU conversion`). BETA4 operations
  apply to IFC, IIFC, SIFC and SIFM; solid shapes, GDI and blits accept
  operations 0, 1 and 3 only.
- Tested coverage: the `5Fh` key and ROP paths and `60h`/`64h` indexed
  uploads with an R5G6B5 palette. Other `5Fh` paths are not known to work.
- Chroma key: the key is compared with the converted source pixel before the
  ROP. On 16-bit surfaces a `57h` A16R5G6B5 key uses its low 16 bits, an
  X16A1R5G5B5 key is widened to R5G6B5 and an A8R8G8B8 key is narrowed; the
  key is active when its alpha (bit 15 for X16A1R5G5B5, bits 31:24 otherwise)
  is nonzero. On 32-bit surfaces the low 24 bits are compared and the alpha is
  bits 31:24. On Y8 the low 8 bits are compared and the alpha is bits 15:8,
  where a one-byte colour (X16A8Y8) holds it, whatever the FORMAT: XP
  29.57's `bltSetSurfaces2D` sets `57h` FORMAT 3 at one and four bytes a
  pixel and 1 at two, and `bltSetBltState` sends COLOR = the key ORed with
  `FF00h`, `FFFF0000h` or `FF000000h` by bytes a pixel, 0 for no key.
- Canvas: drawing is limited to `0 <= x < pitch/bytes_per_pixel` and
  `y >= 0` (raw Y32 rectangles excepted) and to the surface limit. A shape
  that would exceed the limit is refused and stays queued.
- Lines: the minor coordinate is `minor0 + (rise*i + length/2)/length` and
  the final endpoint is excluded. Triangles use the shared gfx3d edge walker.
- Blits: negative points are clipped to 0. Overlapping copies, of equal
  pitches or different ones, are walked pixel by pixel, each pixel reading
  what those before it wrote, rows and pixels backwards when the destination
  starts at a higher address than the source. No source gives the hardware's
  draw for different pitches (see Open hardware checks).
- GDI bitmaps: group C rows follow each other bit by bit; group E rows are
  padded to a multiple of 8 bits of SIZE_IN width. GDI object clip maxima are
  exclusive.
- IIFC: INDEX_FORMAT 0 is 8-bit indices and 1 is 4-bit indices, high nibble
  of each byte first. Tested coverage is R5G6B5 palettes.
- SIFC (`66h`): each source sample maps to an output box whose edges round
  to the nearest pixel centre: `ceil(x - 0.5)` to `ceil(x + DX_DS - 0.5)`,
  as NV3's model does. The box is intersected with the clip
  and the surface and every remaining pixel is written. The clip and stretch
  state is kept inside the model, not in the object clip registers.
- SIFM (`89h`): point sampling adds 0.5 to the source position for CENTER;
  bilinear sampling subtracts 0.5 for CORNER. Samples clamp to the image
  edges. Bilinear weights use 8 fraction bits:
  `(a*(256 - f) + b*f + 128) >> 8`. Source formats are A1R5G5B5, X1R5G5B5,
  R5G6B5, A8R8G8B8, X8R8G8B8, Y8, AY8 and the 4:2:2 pairs V8YB8U8YA8 and
  YB8V8YA8U8, converted by BT.601 with each pixel's pair chroma, which no
  source documents. `77h` is the same: Linux's Xv blitters draw with it
  ([NV4](nvidia-nv4.md#driver-behaviour)).
- `52h`: the setter accepts width and height exponents 1–11 and 32-byte
  aligned offsets.
- `9Fh`: `0108h=0` waits while the model's PGRAPH busy timer runs (also on
  `7Bh`, `89h`, `8Ah`). A FLIP_SET value from 8 is a data error, stored
  masked to three bits (envytools' MthdFlipSet). `010Ch`, `0134h` for a head
  other than 0 and the data of `0130h` have no effect: envytools leaves them
  untested. NVIDIA's drivers send FLIP_SET data 0–3, `0134h` only for head
  0 (Linux 71.86's `_nv000487X`, Win98 5.32's OpenGL), and never `010Ch`.
- `39h`: BUFFER_NOTIFY without its notifier, input or output DMA object is a state
  error and copies nothing, as with a FORMAT taken only as a data error; a
  record the notifier object cannot take is not written. The whole transfer
  is checked against both DMA limits before any write, so a limit fault
  copies nothing; an invalid page entry stops the copy where it occurs. On
  the NV10 family either fault writes status `4000h` to the transfer
  notifier. On the TNT and TNT2 it is a PGRAPH error with no record:
  `NSOURCE` DMA_R_PROTECTION (bit 7) for the input, DMA_W_PROTECTION (bit 8)
  for the output, FIFO access off, the method taken (rnndb's
  `nv4_pgraph.xml` and nouveau's `nv04_gr_nsource` name the bits; NVIDIA's
  `grService` and nouveau's `nv04_gr_intr` acknowledge the error and turn
  FIFO access on again, writing a record only for a pending NOTIFY). The model keeps `40100Ch` as
  line count `[15:0]`, input increment `[18:16]` and output increment
  `[22:20]`. Binding `0184h` clears word C bits 31:16.
- DVD, `38h` with overlay format 3 (TRANSPARENT): output pixel (x, y) takes IMAGEIN's Y at (x0 + x × DU_DX, y0 + y ×
  DV_DY), and its pair the U and V of IMAGEIN's pairs at half its first pixel's x, each bilinear with class `77h`'s
  centre origin and held to the image (gfx3d's YUV_FILTERED, which splits Y from U and V as the ATI Mach64's scaler
  does). x0 is IMAGEIN_POINT's x rounded to a pixel, y0 its y. They are stored in IMAGEOUT's 4:2:2 order, so an input
  of the other order comes out swapped. The geometry is traced (3.68, 30.82, 71.84). None of the filter, the sample
  origin and the chroma siting is established: the drivers' points disagree by half a step and half a texel. 30.82's and 71.84's last row comes to 238.999, which shows row 239 only where rows are interpolated. A
  capture of the output buffer from a real TNT2 with rows of alternating values would settle them, and chroma with them.
  A draw without the output surface bound, or with a value the methods take only as a data error, is taken and draws
  nothing. An overlay of format 1 or 2 (XP 29.57's `vppSubPictureEx`, format 1 as `nvAlphaBlendCombination` sets it)
  is sampled at its own steps from OVERLAY_POINT the same way and blended over the scaled input by its alpha, overlay
  × a + input × (1 − a), each product rounded to the nearest 255th; format 2's 6-bit values and 4-bit alphas widen by
  their top bits again, the low half's alpha the first pixel's, by the name's order. A negative output point is
  clipped at the surface's origin, as SIFM's is. Without this one `0300h` stayed in CACHE1: 3.68 and 30.82 hung
  while an overlay showed, and 71.84's window stayed black.
- DVD (`38h`, `88h`): `0184h` stores the overlay DMA in word C bits 31:16 and
  `0188h` the input DMA in bits 15:0; `018Ch` binds surface index 4 with
  64-byte base alignment on `88h` and 32-byte on `38h`.
- Notifier completion waits for the model's PGRAPH work timer before the
  record is written.
- Drawing: every 2D operation is a gfx3d blit, fill, line or triangle, drawn
  by gfx3d's software pipeline or by the host GPU backend chosen once per
  board (see [Verify](nvidia-nv15.md#verify)). The software pipeline is the
  reference the GPU backends follow.
- On a host GPU a class that draws only through gfx3d gives VRAM back to the
  CPU on none of its methods (`gpu_safe`): CPU and scanout reads, and DMA
  reads from VRAM, synchronize their own bytes. Classes: `42h`, `5Ch`,
  `5Dh`, `5Eh`, `5Fh`, `62h`, `9Fh`, `4Ah` up to method `7E8h`, the image classes
  (`60h`, `61h`, `64h`, `65h`, `66h`, `76h`, `8Ah`), scaled images
  from memory (`77h`, `89h`), textures from the CPU (`7Bh`) and the
  surface classes (`52h`, `53h`, `93h`), whose methods only set where later
  drawing goes, the context classes (`18h`, `43h`, `44h`, `57h`, `72h`;
  `19h` its clip methods) and M2MF (`39h`), whose copies go through gfx3d.
  A notification record written to VRAM, M2MF's or a NOTIFY's, first lands
  the drawing held over its bytes and then tells the renderer the CPU wrote
  them.

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Format and ROP cross-products | Every source and surface format pair with every operation, including the `_Z` and `_X` surface variants (zeroed or preserved high bits). |
| Operations | SRCCOPY_AND's discard on NV4 and later is drawn from envytools' class list alone ("source copy with 0-alpha discard", class `64h`); its pixel model covers NV1 and NV3 only, where every operation drops a pixel of source alpha 0 first (`nv01_pgraph_rop`, `nv03_pgraph_rop`), and its rop tests stop below NV4 (`hwtest/pgraph_rop.cc`). Whether ROP_AND (1) and BLEND_AND (2) drop too: rnndb only names them (`nv1_2d.xml`), the class list describes `11h` and `13h` as blending and raster operation, and `hwtest/pgraph_class_op.cc` tests those classes' methods only. The model leaves them: BLEND_AND weighs by the alpha, so alpha 0 leaves the destination either way, and ROP_AND stores the pixel. A filtered source's alpha: the model takes the nearest texel's. BLEND_AND and BETA4 arithmetic and rounding. |
| COLOR_CONVERSION | DITHER (0) on NV4 and later: envytools has only NV1/NV3's dither (`nv01_pgraph_dither_10to5`) and leaves NV4's ("Dithering") as a todo; nouveau, Mesa and xf86-video-nv send TRUNCATE or nothing. The model stores 0–2 and truncates. The matrix's `-dither` cases draw colours every format holds exactly, so dither and truncate agree. |
| Patterns | A `44h` monochrome color whose 16-bit format is not the surface's (A16R5G6B5 or X16A1R5G5B5 on a 32-bit or Y8 surface, or on the other 16-bit layout): envytools stores the word (`hwtest/pgraph_class_ctx.cc`) and has no NV4-or-later pixel model; NVIDIA's drivers send the surface's own format. The model stores the word as it is; the cases send the drivers' formats. |
| Chroma key | Compare value (source or ROP result), the enable rule and format conversion on NV15. |
| Clipping | Surface bounds (`400534h`, `400538h`) on NV5-style classes; inclusive or exclusive GDI object clip maxima. |
| Lines and triangles | Edge, tie and diamond-exit rules, polyline and mesh chaining, 32-bit coordinates beyond the signed 16-bit range. |
| Blits | Overlapping copies, negative points, copies across tile regions. An overlapped copy whose source and destination pitches differ: no source gives the draw (envytools' blit tests stop at the methods); the model walks it by address as it does equal pitches, and `5F`/`9F-blit-overlap-pitch` compare the destination with that walk. |
| GDI | Row padding of groups C and E, glyph addressing for groups F and G (`FONT` pitch 3–9). |
| IIFC | INDEX_FORMAT value names and nibble order. |
| SIFC and SIFM | Stretch and scale rounding, CENTER and CORNER origin, bilinear weights and edges, YUV source formats. |
| TFC | envytools' hardware test rejects POINT and SIZE values with bits 2:0 set; confirm the alignment rule. Linear-target behaviour. The values of texels of another size than the surface's: the model converts them as images do (`7B-tfc-texel-size-convert`); envytools gives the format pair, not the pixels. |
| DVD | The blending arithmetic of `38h` and `88h`; the scaling's sample origin, filter and chroma; the A4V6YB6A4U6YA6 bit layout and which alpha belongs to which pixel; what overlay format 3 (TRANSPARENT) does. The input sampled for pixels a negative IMAGEOUT point clips: the model steps the input from the point as SIFM does (`2d:DVD negative point`, `38`/`88-dvd-negative-out`). |
| AY8 | How SIFM `89h` value 9 (code `15h`) turns its byte into alpha and color. |
| M2MF | Bus time of increments 2 and 4 (the model charges the bytes each side's run reaches), notifier and interrupt behaviour on a DMA protection fault, the `40100Ch` field layout. Which NSOURCE bit a TNT fault raises comes from the bits' names alone, and envytools' trigger test leaves the DMA untested ("XXX do it right"); `39-m2mf-limit-fault` traces it. |
| `9Fh` flips | `0130h` and `0134h` semantics (envytools leaves them untested). The model advances the read index at head 0's next vertical blank, the timing Linux 71.86's Xv and Win98 5.32's OpenGL swaps rely on (`0134h = 0` before `0130h`). |
| Methods | `0108h` semantics, `0140h` on NV15, and which classes accept `62h` at SURFACE (`60h`, `77h`). NVIDIA's drivers send none of these. |
| Surface validity | Which `400714h` bits NV15 requires before drawing, and the error it raises. |
| `9Eh` | Whether NV15 stores its format; envytools' NV10-family model writes code 0 to `BPIXEL` slot 5. |

## Sources

- [envytools PGRAPH overview](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html): class list and generations, notifier layout, common methods.
- [envytools 2D overview](https://envytools.readthedocs.io/en/latest/hw/graph/2d/intro.html): object styles, pipeline order, operation meanings.
- [envytools context objects](https://envytools.readthedocs.io/en/latest/hw/graph/2d/ctxobj.html): beta, BETA4, chroma, clip semantics.
- [envytools pattern](https://envytools.readthedocs.io/en/latest/hw/graph/2d/pattern.html): pattern shapes, bit order, color cells.
- [envytools solid shapes](https://envytools.readthedocs.io/en/latest/hw/graph/2d/solid.html): rectangle, line and triangle rasterization rules.
- [rnndb context objects](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ctxobj.xml): context class methods and enums.
- [rnndb 2D enums](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_2d.xml): OPERATION and COLOR_CONVERSION values.
- [rnndb solid shapes](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_solid.xml): line, triangle and rectangle methods.
- [rnndb GDI](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv3_gdi.xml): `4Ah` and `4Bh` methods.
- [rnndb blit](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml): blit and NV15 flip methods.
- [rnndb image from CPU](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifc.xml): IFC, SIFC, IIFC and TFC methods and formats.
- [rnndb image from memory](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifm.xml): SIFM methods and formats.
- [rnndb DVD](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv4_dvd.xml): DVD subpicture methods.
- [rnndb M2MF](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv_m2mf.xml): M2MF methods.
- [envytools class tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph.cc): which classes exist on NV15.
- [envytools method rules](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd.h): method availability, `DEBUG_3` gating, value ranges.
- [envytools bind tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd_grobj.cc): bind classes, bound bits, DMA rules.
- [envytools surface tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc): surface format codes, alignment, swizzle fields.
- [envytools context tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_ctx.cc): beta, ROP, chroma and pattern behaviour.
- [envytools solid tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_solid.cc): solid, GDI and blit method lists.
- [envytools image tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_ifc.cc): IFC, SIFC, IIFC and TFC method lists and format codes.
- [envytools SIFM tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_sifm.cc): SIFM and DVD method lists and limits.
- [envytools M2MF tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_m2mf.cc): M2MF limits.
- [envytools object words](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_grobj.c): word A and word B bit positions.
- [envytools NV1/NV3 pixel model](https://github.com/envytools/envytools/blob/master/nvhw/pgraph.c): ROP evaluation, pattern index, NV1 chroma rule.
- [envytools NV4 formats](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_xy4.c): `nv04_pgraph_formats`, the source and surface format pair each class draws with (TFC's is IFC's on the NV10 family).
- [NVIDIA class 0039h](https://github.com/NVIDIA/open-gpu-doc/blob/master/classes/memory-to-memory-format/cl0039.h): M2MF fields and notifier status codes.
- [NVIDIA 2D classes](https://github.com/NVIDIA/open-gpu-doc/tree/master/classes/twod): `65h`, `66h`, `77h` and `7Bh` field formats.
- [Nouveau NV04 graphics](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv04.c): objects each operation needs, object word layout.
- [Nouveau NV15 graphics](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv15.c): NV15 class list.
- [Nouveau PGRAPH registers](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/regs.h): MMIO names of the shared 2D state.
- [Nouveau M2MF copy](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nouveau_bo0039.c): M2MF usage.
- [Nouveau NV04 console acceleration](https://sources.debian.org/src/linux/6.1.8-1/drivers/gpu/drm/nouveau/nv04_fbcon.c): GDI rectangle and bitmap usage.
- [xf86-video-nouveau NV04 EXA](https://ftp.riken.jp/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-nouveau/dist/src/nv04_exa.c): IFC row padding.
- [Emulator 2D operations](../../src/video/nvidia/vid_nv_2d.c), [Morton index](../../src/include/86box/gfx3d.h): model behaviour.
