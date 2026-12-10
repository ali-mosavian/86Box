# NV15 PGRAPH core

[Overview](nvidia-nv15.md) · [Bus, memory and timer](nvidia-nv15-bus.md) · [Display](nvidia-nv15-display.md) · [PFIFO and DMA](nvidia-nv15-pfifo.md) · [2D objects](nvidia-nv15-2d.md) · [Celsius 3D](nvidia-nv15-celsius.md) · [Validation](nvidia-nv15-validation.md) · [Bring-up](nvidia-nv15-bringup.md)

PGRAPH is the NV15's drawing engine. It takes commands from PFIFO, keeps the
state of the objects each channel uses, runs the 2D, memory-copy and Celsius 3D
units, writes completion records to memory and interrupts the CPU when it needs
the driver. This chapter covers the control half of PGRAPH: how a command
arrives, the object format, every register in `MMIO 400000h`–`401FFFh`,
notifiers, interrupts, context switching and the flip indices, plus the list of
classes NV15 accepts. Read the [PFIFO chapter](nvidia-nv15-pfifo.md) first for
channels, RAMHT, DMA objects and pushbuffers. The
[2D chapter](nvidia-nv15-2d.md) and the
[Celsius chapter](nvidia-nv15-celsius.md) give each class's methods and the
meaning of the Celsius state words. PMC, PTIMER and the PFB tile layout are in
the [bus chapter](nvidia-nv15-bus.md). Behaviour the emulator chooses without a
hardware measurement is in [Model choices](#model-choices); hardware behaviour
nobody has measured on an NV15 is in
[Open hardware checks](#open-hardware-checks).

Most register fields here come from envytools, whose hardware tests read and
write every PGRAPH register on NV10-family boards, and from nouveau's NV10 and
NV15 code. Where a source describes only NV4, NV10 or NV17, the text says so.

## Concepts

| Term | Meaning |
| --- | --- |
| Channel | One independent command stream; NV15 has 32. PFIFO fetches and queues each channel's commands. |
| Method | One command: a byte offset `0000h`–`1FFCh` in an object's 8 KiB method space plus a 32-bit data word. `62h:0300h` is method `0300h` of class `62h`. |
| Object | A 16-byte block in instance memory (PRAMIN) that describes one instance of a class. envytools calls it a graph object (grobj). |
| Class | An 8-bit number in an object's first byte. It selects which methods exist and what they do. |
| Instance | An object's PRAMIN byte offset divided by 16. Registers and methods name objects by instance. |
| Handle | A driver-chosen 32-bit name for an object, translated to an instance through RAMHT by PFIFO. |
| Subchannel | One of eight slots per channel. Method `0000h` binds an object to a subchannel; later methods on that subchannel go to that object. |
| Context | The PGRAPH state that belongs to one channel: bound objects, surfaces, clip, pattern, 3D state. NV15 holds one context at a time. |
| Context object | A class whose methods only set shared state (surfaces, clip, ROP, pattern, chroma key, beta). |
| Operation object | A class that draws or copies, using the state of the context objects attached to it. |
| Notifier | A 16-byte record PGRAPH writes to memory to report that a method completed. |
| DMA object | A PRAMIN descriptor of a memory range (VRAM, PCI or AGP); see the [PFIFO chapter](nvidia-nv15-pfifo.md). |
| PIPE | Celsius internal memories (transform, lighting, vertex state) reached through an address/data register pair. |
| Bundle | Celsius state that also appears directly as MMIO registers at `MMIO 400E00h`–`400EA8h`. |

### PGRAPH in the chip

```text
 PFIFO puller: (channel, subchannel, method, data)
       |
       v
 +------------------------------ PGRAPH ---------------------------------+
 | input queue 400730h-40076Ch, runs while FIFO access 400720h bit 0 = 1 |
 | context check: CTX_CONTROL 400144h, CTX_USER 400148h                  |
 | objects: active words 40014Ch-40015Ch, cache 400160h-4001FCh          |
 |                                                                       |
 | +------------+  +------------+  +-------------+  +-----------------+  |
 | | 2D engine  |  | M2MF copy  |  | Celsius 3D  |  | notifier writer |  |
 | | 400400h-   |  | 401000h-   |  | 400E00h-    |  | NOTIFY 400718h  |  |
 | | 4009FCh    |  | 4010A0h    |  | 400F54h     |  |                 |  |
 | +-----+------+  +-----+------+  +------+------+  +--------+--------+  |
 |       |               |                |                  |           |
 | surfaces 400640h-400724h, tiles 400B00h-400B7Ch, DMA objects          |
 | interrupts: INTR 400100h, NSTATUS 400104h, NSOURCE 400108h            |
 +-------+-----------------------------------------------------+---------+
         |                                                     |
         v                                                     v
 VRAM, PCI and AGP memory: surfaces,             PMC_INTR bit 12 when
 textures, vertices, notifiers                   INTR & INTR_EN is nonzero
```

The CPU programs PGRAPH in two ways. It sends methods through PFIFO, which is
the normal path, and it reads and writes PGRAPH registers directly, which is how
a driver initialises the engine, services interrupts and saves and restores
contexts. Most state registers are both: a method writes them, and the driver
can read or restore them through MMIO.

### How a method reaches PGRAPH

PFIFO's puller takes one method at a time from its queue (CACHE1) and handles it
by method number:

| Method | Puller action |
| --- | --- |
| `0000h` | Looks the data (a handle) up in RAMHT. If the entry's engine is PGRAPH, sends method `0000h` with the object's instance and records PGRAPH as the subchannel's engine. A software entry raises a PFIFO CACHE error instead. |
| `0004h`–`00FCh` | PFIFO's own methods, for example the reference counter `0050h`. They never reach PGRAPH. |
| `0100h`–`017Ch` | Sent unchanged to the subchannel's engine. |
| `0180h`–`01FCh` | The data is a handle. The puller replaces it with the object's instance from RAMHT and sends that to the subchannel's engine. It ignores the entry's engine field, so DMA objects, whose entries use engine 0, work here. These methods bind DMA and context objects. |
| `0200h`–`1FFCh` | Sent unchanged. |

PGRAPH then decides what to do with the method:

```text
 method (channel c, subchannel s, method m, data d) from PFIFO
        |
        v
 +--------------------------+  no
 | FIFO access 400720h[0]?  |-----> wait in the input queue
 +------------+-------------+
              | yes
              v
 +--------------------------+  no   INTR bit 12 CONTEXT_SWITCH,
 | CTX_CONTROL[16] set and  |-----> TRAPPED_ADDR/DATA latched,
 | CTX_USER[28:24] == c?    |       FIFO access cleared, method kept
 +------------+-------------+
              | yes
              v
 +--------------------------+  yes  m = 0: cache[s] = object at d
 | m = 0, or s differs from |-----> active words = cache[s]
 | CTX_USER[15:13]?         |       CTX_USER[15:13] = s
 +------------+-------------+
              | no, or done
              v
 +--------------------------+  yes  INTR bit 4 MISSING_HW,
 | TRAPS bit of m set in    |-----> FIFO access cleared
 | CTX_SWITCH_T?            |
 +------------+-------------+
              | no
              v
 +--------------------------+  bad  INTR bit 20 ERROR, NSOURCE
 | class CTX_SWITCH_A[7:0]  |-----> gives the reason, FIFO access
 | decodes m and d          |       cleared
 +------------+-------------+
              | good
              v
 execute; if a notifier is armed, write it now
```

The channel check is how PGRAPH learns that it holds the wrong context. NV15
has no hardware to save or load a whole channel context: the driver does it in
the interrupt handler ([Context switching](#context-switching)). Switching
between objects of the loaded channel is done in hardware through the subchannel
cache.

### Objects and classes

An object is four words at `PRAMIN instance*16`. PGRAPH loads them when method
`0000h` binds the object and writes them back when a method changes them. The
same words, plus the instance number, form the five context words A, B, C, I
and T that PGRAPH keeps for each subchannel.

| PRAMIN | Context word | Contents |
| --- | --- | --- |
| `+00h` | A | Class, attached context kinds, operation, dither, flags |
| `+04h` | B | Mono format, color format, notifier DMA instance |
| `+08h` | C | DMA A and DMA B instances |
| — | I | The object's instance (the data of method `0000h`) |
| `+0Ch` | T | Per-method trap bits (NV10 and later) |

A new object needs only the class in `+00h` and zero in the other words. nouveau
creates every NV10-family object this way. PGRAPH fills the other fields as
the object's methods run.

```text
 +00h, context word A
  31  30  29  28  27  26  25  24  23  22  21 20 19 18 17 15 14  13  12  11 8 7    0
 +---+---+---+---+---+---+---+---+---+---+-----+-----+-----+---+---+---+----+------+
 | - | B4| B1| RO| PT| S2| S1| PV| SS| - | DIT |  -  |  OP | SW| CL| CH| -  |class |
 +---+---+---+---+---+---+---+---+---+---+-----+-----+-----+---+---+---+----+------+

 +04h, context word B
  31                        16 15 14 13           8 7      2 1    0
 +----------------------------+-----+--------------+--------+------+
 |   notifier DMA instance    |  -  | color format |   -    | mono |
 +----------------------------+-----+--------------+--------+------+

 +08h, context word C
  31                          16 15                           0
 +------------------------------+------------------------------+
 |        DMA B instance        |        DMA A instance        |
 +------------------------------+------------------------------+
```

| Word | Bits | Name | Meaning |
| --- | --- | --- | --- |
| A | 7:0 | Class | The class number. Bits 11:8 are not stored. |
| A | 12 | CHROMA | A chroma-key object (class `17h` or `57h`) is attached. |
| A | 13 | CLIP | A clip object (class `19h`) is attached. |
| A | 14 | SWIZZLE | Draw into the swizzled surface (slot 5) instead of the 2D destination (slot 0). Set when a class `52h`/`9Eh` surface is attached. |
| A | 17:15 | OPERATION | How source, pattern and destination combine: 0 SRCCOPY_AND, 1 ROP_AND, 2 BLEND_AND, 3 SRCCOPY, 4 SRCCOPY_PREMULT, 5 BLEND_PREMULT. |
| A | 19:18 | — | SYNC and ENDIAN on NV11 and NV17; not stored on NV15. |
| A | 21:20 | DITHER | Color conversion. The class's COLOR_CONVERSION method stores its value plus one: 0 DITHER gives 1, 1 TRUNCATE gives 2, 2 SUBTRACT_TRUNCATE gives 3. 0 means no such method has run. Values above 2 are invalid (envytools `MthdDither`, NV10 and later). |
| A | 22 | — | VERSION on NV11 and NV17; not stored on NV15. |
| A | 23 | SINGLE_STEP | Present on the NV10 family. On NV15 the subchannel cache keeps it; on NV10 only the active word does. Its effect is not documented. |
| A | 24 | PATCH_VALID | The object has every context it needs (see below). |
| A | 25 | SURFACE1 | The first surface context is attached: a 2D surface pair (`42h`, `62h`), a swizzled surface (`52h`), an NV3 destination or color surface (`58h`, `5Ah`), or the 3D surface `53h` of classes `54h`/`55h`. |
| A | 26 | SURFACE2 | The second surface context is attached: an NV3 source or zeta surface (`59h`, `5Bh`). |
| A | 27 | PATTERN | A pattern object (`18h` or `44h`) is attached. |
| A | 28 | ROP | A ROP object (`43h`) is attached. |
| A | 29 | BETA1 | A beta object (`12h`) is attached. |
| A | 30 | BETA4 | A BETA4 object (`72h`) is attached. |
| A | 31 | — | Not stored. A write of `CTX_SWITCH_A` with bit 31 set requests a volatile reset when `DEBUG_3` bit 19 allows it. |
| B | 1:0 | MONO_FORMAT | Bit order of monochrome data: 0 invalid, 1 CGA6 (first pixel in the most significant bit of each byte), 2 LE (first pixel in the least significant bit). |
| B | 13:8 | COLOR_FORMAT | Source color format, using the color-format codes below. |
| B | 31:16 | NOTIFY_INST | Instance of the notifier DMA object; 0 means none. |
| C | 15:0 | DMA_A_INST | First DMA object of the class, for example the source of class `39h` or texture DMA A of class `96h`. |
| C | 31:16 | DMA_B_INST | Second DMA object, for example the destination of class `39h`. |
| I | 15:0 | INSTANCE | The object's own instance. |
| T | 31:0 | TRAPS | One bit per trappable method ([trap bits](#trap-bits)). |

Color-format codes for word B bits 13:8 and for `STORED_FMT`:

| Code | Format | Code | Format | Code | Format |
| --- | --- | --- | --- | --- | --- |
| `00h` | invalid | `09h` | X17R5G5B5 | `11h` | X16Y16 |
| `01h` | Y8 | `0Ah` | R5G6B5 | `12h` | V8YB8U8YA8 |
| `02h` | X16A8Y8 | `0Bh` | A16R5G6B5 | `13h` | YB8V8YA8U8 |
| `03h` | X24Y8 | `0Ch` | X16R5G6B5 | `14h` | Y32 |
| `06h` | A1R5G5B5 | `0Dh` | A8R8G8B8 | `15h` | AY8 |
| `07h` | X1R5G5B5 | `0Eh` | X8R8G8B8 | | |
| `08h` | X16A1R5G5B5 | `0Fh` | Y16 | | |

The class's own format method (for example `44h:0300h`) translates its argument
into one of these codes; the [2D chapter](nvidia-nv15-2d.md) gives each class's
table.

#### Attaching context objects

An operation class has one method per context kind, for example `5Fh:0184h` for
the chroma key. Its data is the instance of the context object (PFIFO already
translated the handle). PGRAPH reads that object's class from PRAMIN, checks it
is the expected kind or the null class `30h`, sets or clears the matching bit in
word A (`30h` clears it) and writes word A back to the operation object in
PRAMIN and to the subchannel cache. DMA binds work the same way on words B and
C. envytools describes this as PGRAPH modifying the object options itself on NV5
and later, with `DEBUG_3` bits 29 and 30 (CTX_METHODS, OP_METHODS) enabling the
automatic handling; nouveau sets both.

The state of a context object does not live in the object. Its methods write
shared PGRAPH registers: `43h:0300h` writes `ROP3` at `MMIO 400604h`,
`57h:0304h` writes `CHROMA` at `MMIO 400814h`, and so on. The bits in word A
only say which kinds of shared state an operation uses. So the last method of a
kind wins, whichever object of that kind sent it.

PATCH_VALID says whether the attached contexts are enough to draw. nouveau's
NV4 code computes it in software with this rule: SURFACE1 is required (classes
`1Fh` and `48h` also need SURFACE2); operation 1 needs PATTERN and ROP;
operation 2 needs BETA1; operations 4 and 5 need BETA4; operations 0 and 3 need
nothing more. On NV4 the attach bits 25–30 do not exist in word A, so nouveau
keeps them in `+0Ch`; on NV5 and later they are in word A as shown above.
Whether NV15 computes PATCH_VALID itself with the same rule is not measured.
nouveau sets `DEBUG_3` bit 31 (IGNORE_PATCHVALID) on the NV10 family, so the bit
is not enforced in that configuration.

#### Trap bits

Context word T gives the driver a per-object trap mask. When a method's bit is
set, PGRAPH does not execute it: it raises `INTR` bit 4 (MISSING_HW), latches
the method in `TRAPPED_ADDR`/`TRAPPED_DATA` and clears FIFO access, so the
driver can emulate the method. Each class family has its own bit assignment.
envytools names the bits after the methods; the method offsets are in the
class's method table in the [2D chapter](nvidia-nv15-2d.md) or the
[Celsius chapter](nvidia-nv15-celsius.md).

| Class family | Bits 0, 1, 2, ... |
| --- | --- |
| Beta `12h` | NOTIFY, DMA_NOTIFY, BETA |
| BETA4 `72h` | NOTIFY, DMA_NOTIFY, BETA4 |
| ROP `43h` | NOTIFY, DMA_NOTIFY, ROP |
| Chroma `17h`, `57h` | NOTIFY, DMA_NOTIFY, COLOR_FORMAT, CHROMA |
| Pattern `18h` | NOTIFY, DMA_NOTIFY, COLOR_FORMAT, BITMAP_FORMAT, PATTERN_SHAPE, PATTERN_BITMAP_COLOR_0, _1, PATTERN_BITMAP_0, _1 |
| Pattern `44h` | NOTIFY, DMA_NOTIFY, COLOR_FORMAT, BITMAP_FORMAT, PATTERN_SHAPE, PATTERN_SELECT, PATTERN_BITMAP_COLOR_0, _1, PATTERN_BITMAP_0, _1, PATTERN_COLOR_Y8, _X1R5G5B5, _R5G6B5, _R8G8B8 |
| Clip `19h` | NOTIFY, DMA_NOTIFY, CLIP_XY, CLIP_RECT |
| 2D surfaces `42h`, `62h` | NOTIFY, DMA_NOTIFY, DMA_SURF_SRC, DMA_SURF_DST, SURF_2D_FORMAT, SURF_PITCH_2, SURF_OFFSET_SRC, SURF_OFFSET_DST |
| 3D surfaces `53h`, `93h` | NOTIFY, DMA_NOTIFY, DMA_SURF_COLOR, DMA_SURF_ZETA, CLIP_H, CLIP_V, SURF_2D_FORMAT, CLIP_SIZE, SURF_PITCH_2, SURF_OFFSET_COLOR, SURF_OFFSET_ZETA |
| Swizzled surface `52h`, `9Eh` | NOTIFY, DMA_NOTIFY, DMA_SURF_SWZ, SURF_SWZ_FORMAT, SURF_OFFSET_SWZ |
| NV3 surfaces `58h`–`5Bh` | NOTIFY, DMA_NOTIFY, DMA_SURF, SURF_FORMAT, SURF_PITCH, SURF_OFFSET |
| Lines `1Ch`, `5Ch` | NOTIFY, DMA_NOTIFY, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, SOLID_COLOR, LINE_0_XY, LINE_1_XY, LINE32_0_X, LINE32_0_Y, LINE32_1_X, LINE32_1_Y, POLYLINE_XY, POLYLINE32_X, POLYLINE32_Y, CPOLYLINE_COLOR, CPOLYLINE_XY |
| Triangles `1Dh`, `5Dh` | NOTIFY, DMA_NOTIFY, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, SOLID_COLOR, TRI_0_XY, TRI_1_XY, TRI_2_XY, TRI32_0_X, TRI32_0_Y, TRI32_1_X, TRI32_1_Y, TRI32_2_X, TRI32_2_Y, POLYTRI_XY, POLYTRI32_X, POLYTRI32_Y, CTRI_COLOR, CTRI_0_XY, CTRI_1_XY, CTRI_2_XY, CPOLYTRI_COLOR, CPOLYTRI_XY |
| Rectangles `1Eh`, `5Eh` | NOTIFY, DMA_NOTIFY, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, SOLID_COLOR, RECT_XY, RECT_RECT |
| Blits `1Fh`, `5Fh`, `9Fh` | NOTIFY, DMA_NOTIFY, CTX_CHROMA, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SRC, CTX_DST, OPERATION, BLIT_SRC_XY, BLIT_DST_XY, BLIT_RECT |
| IFC `21h`, `61h`, `65h`, `8Ah` | NOTIFY, DMA_NOTIFY, CTX_CHROMA, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, IFC_XY, IFC_SIZE_OUT, IFC_SIZE_IN, IFC_DATA, DITHER |
| SIFC `36h`, `66h`, `76h` | NOTIFY, DMA_NOTIFY, CTX_CHROMA, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, SIFC_SIZE_IN, SIFC_DX_DU, SIFC_DY_DV, SIFC_CLIP_XY, SIFC_CLIP_RECT, SIFC_XY, SIFC_DATA, DITHER |
| Indexed IFC `60h`, `64h` | NOTIFY, DMA_NOTIFY, DMA_LUT, CTX_CHROMA, CTX_CLIP, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, IDX_FORMAT, LUT_OFFSET, IIFC_XY, IIFC_SIZE_OUT, IIFC_SIZE_IN, IIFC_DATA, DITHER |
| Texture from CPU `7Bh` | NOTIFY, WFI, DMA_NOTIFY, CTX_SURF, DITHER, COLOR_FORMAT, TFC_XY, TFC_SIZE, TFC_CLIP_H, TFC_CLIP_V, TFC_DATA_LO, TFC_DATA_HI |
| GDI `4Ah`, `4Bh` | NOTIFY, DMA_NOTIFY, DMA_FONT, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, OPERATION, COLOR_FORMAT, BITMAP_FORMAT, SOLID_COLOR, BITMAP_COLOR_1, BITMAP_COLOR_0, RECT_NOCLIP_XY, RECT_NOCLIP_RECT, CLIP_0_XY, CLIP_1_XY, RECT_0_XY, RECT_1_XY, BITMAP_XY, BITMAP_SIZE, BITMAP_SIZE_IN, BITMAP_SIZE_OUT, BITMAP_1_DATA, BITMAP_2_DATA, FONT, CHAR_XYC, CHAR_CODE |
| SIFM `37h`, `63h`, `77h`, `89h` | NOTIFY, DMA_NOTIFY, DMA_SRC, CTX_PATTERN, CTX_ROP, CTX_BETA, CTX_BETA4, CTX_SURF, COLOR_FORMAT, OPERATION, CLIP_XY, CLIP_RECT, SIFM_XY, SIFM_RECT, SIFM_DU_DX, SIFM_DV_DY, SIFM_SRC_SIZE, SIFM_SRC_FORMAT, SIFM_SRC_OFFSET, SIFM_SRC_POS, DITHER |
| DVD `38h`, `88h` | NOTIFY, DMA_NOTIFY, DMA_OV, DMA_SRC, DMA_SURF_DVD, DVD_XY, DVD_RECT, SURF_DVD_FORMAT, SURF_DVD_OFFSET, DVD_SRC_DU_DX, DVD_SRC_DV_DY, DVD_SRC_SIZE, DVD_SRC_FORMAT, DVD_SRC_OFFSET, DVD_SRC_POS, DVD_OV_DU_DX, DVD_OV_DV_DY, DVD_OV_SIZE, DVD_OV_FORMAT, DVD_OV_OFFSET, DVD_OV_POS |
| M2MF `39h` | NOTIFY, DMA_NOTIFY, DMA_SRC, DMA_DST, SRC_OFFSET, DST_OFFSET, SRC_PITCH, DST_PITCH, LINE_LENGTH, LINE_COUNT, FORMAT, BUFFER_NOTIFY |
| D3D5 `54h`, `94h` | NOTIFY, DMA_NOTIFY, DMA_TEX_A, DMA_TEX_B, CTX_SURF3D, TEX_COLOR_KEY, TEX_OFFSET, TEX_FORMAT, TEX_FILTER, BLEND, CONFIG, FOG_COLOR, TLV_X, TLV_Y, TLV_Z, TLV_W, TLV_COLOR, TLV_FOG_COL1 (envytools marks the list incomplete) |
| D3D6 `55h`, `95h` | NOTIFY, DMA_NOTIFY, DMA_TEX_A, DMA_TEX_B, CTX_SURF3D, TEX_0_OFFSET, TEX_1_OFFSET, TEX_0_FORMAT, TEX_1_FORMAT, TEX_0_FILTER, TEX_1_FILTER, COMBINE_0_ALPHA, COMBINE_0_COLOR, COMBINE_1_ALPHA, COMBINE_1_COLOR, COMBINE_FACTOR, BLEND, CONFIG, STENCIL_FUNC, STENCIL_OP, FOG_COLOR, TLV_X, TLV_Y, TLV_Z, TLV_W, TLV_COLOR, TLV_FOG_COL1 (incomplete) |
| Celsius `56h`, `96h` | NOTIFY, WFI, WARNING, DMA_NOTIFY, DMA_TEX_A, DMA_TEX_B, DMA_VTX, DMA_STATE, DMA_SURF_COLOR, DMA_SURF_ZETA, CLIP_HV, SURF_3D_FORMAT, SURF_PITCH_2, SURF_OFFSET_COLOR, SURF_OFFSET_ZETA, TEX_OFFSET, TEX_FORMAT, TEX_CONTROL, TEX_PITCH, TEX_UNK238, TEX_RECT, TEX_FILTER, TEX_PALETTE, RC_IN_ALPHA, RC_IN_COLOR, RC_FACTOR, RC_OUT_ALPHA, RC_OUT_COLOR, RC_FINAL_0, RC_FINAL_1, CONFIG, LIGHT_MODEL |

nouveau writes zero to `+0Ch`, so no method traps through this mechanism under
nouveau. Neither do NVIDIA's drivers: traced, 3.68, 5.32, 6.50, 71.84, 71.86 and
71.89 write 0 to word T of every graphics object they create. The trap applies
to methods the class takes; an invalid method raises ILLEGAL_MTHD whatever its
bit. Which method has which bit, per class and chip, comes from envytools'
hwtest method tests (their `trapbit`), generated into `vid_nv_methods.c`.

### Subchannels, the active context and the cache

PGRAPH keeps the five context words for all eight subchannels in the
subchannel cache (`MMIO 400160h`–`4001FCh`) and a copy of the current
subchannel's words in the active context (`MMIO 40014Ch`–`40015Ch`).
`CTX_USER[15:13]` names the current subchannel and `CTX_USER[28:24]` the channel
whose context is loaded.

```text
 PRAMIN object             subchannel cache, s = 0-7         active words
 +-------------------+     +-----------------------------+   +------------+
 | +00h  A           |     | A  400160h + 4*s            |   | A 40014Ch  |
 | +04h  B           |---->| B  400180h + 4*s            |-->| B 400150h  |
 | +08h  C           | (1) | C  4001A0h + 4*s            |(2)| C 400154h  |
 | +0Ch  T           |     | I  4001C0h + 4*s (instance) |   | I 400158h  |
 +---------+---------+     | T  4001E0h + 4*s            |   | T 40015Ch  |
           ^               +-----------------------------+   +-----+------+
           |                                                       |
           +---- (3) a method that patches the object writes back -+

 (1) method 0000h on subchannel s   (2) a method on another subchannel s
```

When a method arrives on a subchannel other than `CTX_USER[15:13]`, PGRAPH sets
`CTX_USER[15:13]` to the new subchannel and copies that subchannel's cache
words to the active words (envytools: when `DEBUG_1` bit 20 is set, which
nouveau sets). Method `0000h` first loads the cache entry from PRAMIN: word I
takes the method data, A, B and C take `+00h`–`+08h` under their masks, and T
takes `+0Ch`. With `DEBUG_3` bit 14 set, envytools observes the reload from
PRAMIN on every subchannel switch, not only on method `0000h`.

A method that changes an object (a DMA bind, a context attach, an operation or
format method) updates the active words, the cache entry and the object in
PRAMIN together, so the three stay consistent. MMIO writes to the cache
registers are ignored while FIFO access (`MMIO 400720h` bit 0) is set
(envytools' `CtxCacheRegister`; the TNT family's cache at `400180h`–`4001FCh`
too); restore the cache with FIFO access off. NVIDIA's drivers do: 6.50 clears
FIFO access before it rewrites a cache word in a software method.

### How the class selects behaviour

For every method except `0000h`, PGRAPH decodes the class in
`CTX_SWITCH_A[7:0]`:

- Methods `0100h` (NOP), `0104h` (NOTIFY) and `0180h` (notifier DMA) mean the
  same in every class that has them ([Notifiers](#notifiers)).
- A context class's methods write the shared state registers listed in the
  [register reference](#register-reference).
- An operation class's methods set its own parameters and trigger drawing,
  which reads the shared registers selected by word A.
- The 3D classes write Celsius state. Classes `54h`, `55h`, `94h` and `95h` run
  on the Celsius hardware; envytools models them as emulated by Celsius and
  checks ownership of the 3D state through `STATE3D` at `MMIO 40077Ch`.
- A method the class does not define, or data out of range, raises `INTR` bit
  20 with the reason in `NSOURCE`.
- A class the chip lacks raises ILLEGAL_MTHD for every method but `0000h`
  and `0100h` (envytools' `test_invalid_class`, which covers class 0 too and
  leaves NOP out). The model takes NOP there. An object whose words read 0, as
  after a load of a cleared context, is class 0.

The class number alone decides the interface. Two classes with the same role
but different numbers, such as `5Fh` and `9Fh`, share hardware and differ in
their method tables. Class `96h` is class `56h` plus the flip methods
`0120h`–`0130h`, the logic-op methods `0D40h`/`0D44h` and a few other
differences listed in the [Celsius chapter](nvidia-nv15-celsius.md). The
[class catalogue](nvidia-nv15.md#class-catalogue) lists every class NV15 accepts.

`DEBUG_3` bit 16 changes the class numbering on the NV10 family. With it set,
envytools treats `85h` instead of `56h` as the Celsius class and `79h`, `82h`
and `87h` instead of `62h`, `7Bh` and `89h` as synchronising classes; its
method tests send `85h`, `82h`, `67h`, `87h` and `79h` for `56h`, `62h`,
`63h`, `89h` and `7Bh`, and 2D objects bind an `82h` surface pair. The model
does the same, and gives the IDs the bit does not select the absent-class
error (inferred: envytools gives them no class behaviour). nouveau and
NVIDIA's drivers leave the bit clear, and this page assumes it is clear.

A synchronising class is one in which, in envytools' model, method `0100h`
can take over the notifier request from `0104h`. With bit 16 clear they are
`56h`, `62h`, `7Bh`, `88h`, `89h`, `8Ah`, `93h`–`96h`, `9Eh` and `9Fh`. When
`DEBUG_3` bit 12 is set (on NV15 also when `CTX_SWITCH_A` bit 26 is set, for a
wider list of classes), `0100h` in such a class accepts data 0–3, needs a
notifier DMA object and copies data bit 0 to `NOTIFY` bit 20, and `0104h`
becomes invalid. nouveau leaves bit 12 clear, so `0100h` is a plain NOP there.

## Register reference

All PGRAPH registers are 32 bits wide at `MMIO 400000h`–`401FFFh`. Access: R
read, W write, RW read/write, W1C write one to clear. The masks are the bits
that store a written value, measured by envytools on the NV10 family with the
NV15 values where they differ. Reset values are not measured on an NV15 and are
written "?". Clearing `PMC_ENABLE` bit 12 (`MMIO 000200h`) resets PGRAPH,
including the active and cached context words; nouveau and envytools reset
the engine this way.

Surface slots used by the surface registers:

| Slot | envytools name | Use |
| --- | --- | --- |
| 0 | DST | 2D destination |
| 1 | SRC | 2D source |
| 2 | COLOR_A | 3D color (Celsius, `53h`, `93h`) |
| 3 | ZETA | 3D depth/stencil |
| 4 | DVD | DVD subpicture output (`38h`, `88h`) |
| 5 | SWZ | Swizzled surface (`52h`, `9Eh`) |

### Debug and configuration

These pages use nouveau's names `DEBUG_0`–`DEBUG_4`. envytools calls the same
registers DEBUG_A–DEBUG_E, so its DEBUG_D is `DEBUG_3` (`MMIO 40008Ch`).

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400080h` | DEBUG_0 | RW | ? | Bit 0 RESET. Drivers pulse it to reset PGRAPH's internal units: nouveau writes `FFFFFFFFh` then `00000000h`. NVIDIA's drivers write 1 then 0 at init and pulse it again before every context restore: 1 then 0 (45.23), or `00030008h` then 0, each followed by a read (71.84, 71.89). Other fields (envytools NV4 names): 18:12, 21:20, 25:24 and 28, all unknown. |
| `400084h` | DEBUG_1 | RW | ? | Mask `FE11F701h` (NV11 and later `FE71F701h`). A write swaps bits 30 and 31 before storing (envytools). Bit 0 LAST_VOLATILE_RESET: set when the last object switch did a volatile reset. Bit 20 loads the active words from the cache on a subchannel switch. The other bits are unnamed in envytools except bit 15 (CTX_ALWAYS_RELOAD in its NV5 description). nouveau writes `00118700h`; NVIDIA's drivers write 1, set bit 4 by read-modify-write, then write `00118700h`. |
| `400088h` | DEBUG_2 | RW | ? | Mask `FFFFFFFFh`. envytools NV4 names: bit 0, 18:4, bit 20, 24:22, bit 28 VOLATILE_RESET_ENABLE (on the NV10 family envytools uses `DEBUG_3` bit 19 instead). nouveau writes `25F92AD9h`; NVIDIA's drivers (45.23, 71.84, 71.89) write `25FD2AD9h`, which also sets bit 18. |
| `40008Ch` | DEBUG_3 | RW | ? | Mask `FFFFFF78h` on NV15 (`FFFFFC70h` on NV10, `FBFFFF73h` on NV5, `11FFFF33h` on NV4; envytools' register test). Bits used by envytools' NV10-family model: 9 checks the `STATE3D` channel (NV15, not NV10); 12 enables the synchronising form of method `0100h` (see [How the class selects behaviour](#how-the-class-selects-behaviour)); 13 disables the per-class `STATE3D` flags; 14 reloads the object from PRAMIN on every subchannel switch; 15 allows method `0140h` (PM_TRIGGER), which otherwise raises ERROR with `NSOURCE` ILLEGAL_MTHD in every NV15 class; 16 selects the alternate class numbers; 19 allows the volatile reset of `CTX_SWITCH_A` bit 31; 20 DATA_CHECK_ENABLE: an invalid method value raises ERROR with `NSOURCE` DATA_ERROR; 21 DATA_CHECK_FORCE_FAIL: with bit 20 set, every method except `0000h` raises DATA_ERROR; 22 enables format checks: a `54h`/`55h`/`94h`/`95h` vertex's last word (V, V1) without a 3D colour format raises ERROR with `NSOURCE` FORMAT_EXCEPTION (envytools' `MthdD3D56TlvUv`); 23 DMA_CHECK_ENABLE: a DMA or context-object bind whose object has the wrong class raises ERROR with `NSOURCE` DATA_ERROR (with the bit clear PGRAPH accepts the bind as if the class were right); 24 STATE_CHECK_ENABLE: a method that arrives without the state it needs, such as `0104h` with no notifier DMA object, raises ERROR with `NSOURCE` STATE_INVALID (envytools' pgraph_state_error reads bit 24 on the NV10 family and bit 28 on NV4/NV5); with the bit clear PGRAPH takes the method; 27 enables the `STATE3D` ownership check; 29 CTX_METHODS: the context-object bind methods (for example `5Fh:0184h`–`019Ch`) run in hardware, and with the bit clear they are invalid methods; 30 OP_METHODS: the same for the OPERATION method. envytools NV4/NV5 names for other bits: 24 PATTERN_COLOR_READ_ENABLE, 25 SURF3D_CLIP_METHODS (gates the 3D clip methods on NV4/NV5; the NV10 family accepts them regardless), 28 STATE_CHECK_ENABLE (missing state raises STATE_INVALID), 31 IGNORE_PATCHVALID. nouveau writes `F5DE0830h` (`55DE0830h` with bits 29 and 31); NVIDIA's drivers (45.23, 71.84, 71.89) write the same `F5DE0830h`, so bits 20, 22, 23, 24, 29, 30 and 31 are set and bits 12, 16 and 27 clear. Bit 8: NVIDIA's drivers set it to stop PGRAPH ([Interrupts](#interrupts), bit 24). |
| `400090h` | DEBUG_4 | RW | ? | Mask `00FFFFFFh` (NV17 `1FFFFFFFh`). nouveau and NVIDIA's drivers write 0 on NV10 and NV15. On NV17 nouveau sets bit 8 for LMA, an NV17-only mode it switches on with class `99h` method `1658h`; no public source says what LMA does or what the letters stand for, and NV15 does not have it. |

The model keeps each register's writable bits and reads them back; DEBUG_0
keeps none on the NV10 family. On the TNT and TNT2 the masks are DEBUG_0
`1337F000h`, DEBUG_1 `72113101h` (TNT2 `F2FFB701h`) and DEBUG_2 `11D7FFF1h`,
there is no DEBUG_4, and a DEBUG_0 write resets state (envytools'
`Nv4DebugARegister`). Bit 0 or 1 resets the
[vertex state](#2d-vertex-and-clip-state): XY_A keeps only bit 20, XY_B, both
VALID words and the three MISC24 words clear, XY_C loses bits 8 and 12, XY_D
its low byte, and the four clip-code words read `55555555h`. Bit 0 or 4 resets
the surfaces (offset, base, pitch and swizzle 0, the limit the offset mask).
Bit 0 or 8 also clears bit 12 of two DMA engine flag words, which the model
does not have. On every chip a DEBUG_1 write with bit 4 clears XY_B[0] bit 0
(envytools' `DebugBRegister`). What DEBUG_0 resets on the NV10 family is not
documented (envytools has no model of it) and is not modelled; drivers
reprogram PGRAPH after it.

### Interrupts

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400100h` | INTR | R/W1C | ? | Pending causes; the table below lists them. Write ones to clear. PMC raises its PGRAPH bit 12 while `INTR & INTR_EN` is nonzero. |
| `400104h` | NSTATUS | RW | ? | Mask `07800000h`. Status of the failing method: bit 23 STATE_IN_USE, 24 INVALID_STATE, 25 BAD_ARGUMENT, 26 PROTECTION_FAULT. NV4 had these at bits 11–14. |
| `400108h` | NSOURCE | R | ? | Reason for a NOTIFY or ERROR interrupt, one bit per reason; see [NSOURCE](#nsource). |
| `400140h` | INTR_EN | RW | ? | Mask `01113711h`, the same bit positions as INTR. nouveau writes `FFFFFFFFh`. |

| INTR bit | Name | Raised when |
| --- | --- | --- |
| 0 | NOTIFY | An armed notifier with WRITE_AND_AWAKEN was written; `NSOURCE` bit 0 is set. |
| 4 | MISSING_HW | A method whose trap bit is set in `CTX_SWITCH_T` arrived. FIFO access is cleared. |
| 8, 9 | TLB_PRESENT_A, _B | NV4 names; the NV10 cause is not documented. |
| 10 | — | Present on the NV10 family; cause not documented. |
| 12 | CONTEXT_SWITCH | A method arrived for a channel other than `CTX_USER[28:24]`, or with `CTX_CONTROL` bit 16 clear. FIFO access is cleared. |
| 13 | — | envytools: a 3D class method failed the `STATE3D` ownership check (`DEBUG_3` bit 27). FIFO access is cleared. |
| 16 | BUFFER_NOTIFY | A class `39h` transfer launched with `0328h=1` completed and wrote its notifier. |
| 20 | ERROR | A method error on the NV10 family (nouveau's name). `NSOURCE` gives the reason. FIFO access is cleared. |
| 24 | — | Present on the NV10 family; no public source names its cause. NVIDIA's drivers (45.23, 71.x) use it with `DEBUG_3` bit 8 to stop PGRAPH: they clear `INTR_EN` bit 24, set `DEBUG_3` bit 8, poll until the input queue is empty (`FFINTFC_FIFO_PTR` pointers equal) or `INTR` reads exactly `01000000h` (any other pending bit counts as failure), then clear FIFO access. To restart they clear `DEBUG_3` bit 8, write `01000000h` to `INTR` and set FIFO access. |

#### NSOURCE

| Bit | Name | Meaning (from the name; nouveau decodes all of them on NV10) |
| --- | --- | --- |
| 0 | NOTIFICATION | A notifier with WRITE_AND_AWAKEN completed (with INTR bit 0). |
| 1 | DATA_ERROR | The method's data is invalid, for example `0104h` with a value above 1. |
| 2 | PROTECTION_ERROR | Access violation: a surface DMA object whose base is off the surface's alignment or outside VRAM (envytools' MthdDmaSurf). `NSTATUS` INVALID_STATE on the NV10 family, PROTECTION_FAULT on NV4/NV5. |
| 3 | RANGE_EXCEPTION | A value is out of range. |
| 4 | LIMIT_COLOR | Drawing exceeded the color surface limit: a 2D draw past it (see [Model choices](#model-choices)); `NSTATUS` PROTECTION_FAULT. |
| 5 | LIMIT_ZETA | Drawing exceeded the zeta surface limit. |
| 6 | ILLEGAL_MTHD | The class has no such method, or the method is reserved for software. |
| 7 | DMA_R_PROTECTION | A read through a DMA object violated it. The model raises it on the TNT and TNT2 for an M2MF copy past its input object ([2D](nvidia-nv15-2d.md), `39h`); no `NSTATUS` bit (nvhw `nv04_pgraph_blowup` maps none). |
| 8 | DMA_W_PROTECTION | A write through a DMA object violated it; the same for the M2MF output. |
| 9 | FORMAT_EXCEPTION | A Direct3D vertex (`54h`/`55h`/`94h`/`95h`, its last word) finished without a 3D colour format (`SURF_FORMAT` bits 11:8 = 0), under `DEBUG_3` bit 22; `NSTATUS` INVALID_STATE (envytools' `MthdD3D56TlvUv`, nvhw `nv04_pgraph_blowup`). |
| 10 | PATCH_EXCEPTION | The object's contexts do not form a valid patch. |
| 11 | STATE_INVALID | Required state was not set. |
| 12 | DOUBLE_NOTIFY | `0104h` arrived while a notifier was already armed. |
| 13 | NOTIFY_IN_USE | `0180h` (DMA_NOTIFY) arrived while a Celsius WARNING (`0108h` 1 or 2, `NOTIFY` bit 24) was armed: PRAMIN takes the new notifier, the context cache keeps the old one; `NSTATUS` STATE_IN_USE (envytools' MthdDmaNotify, nvhw `nv04_pgraph_blowup`). |
| 14 | METHOD_CNT | A Direct3D vertex's last word (`54h`/`55h`/`94h`/`95h`) arrived with some of the vertex's words missing while the vertex `VALID1` bits 19:16 name is not valid (see `VALID2`); `NSTATUS` INVALID_STATE (envytools' `MthdD3D56TlvUv`, nvhw `nv04_pgraph_blowup`). |
| 15 | BFR_NOTIFICATION | Buffer notification. |
| 16 | DMA_VTX_PROTECTION | A vertex fetch through the vertex DMA object violated it (NV10 family). |
| 17 | DMA_WIDTH_A | DMA A width error (NV10 family). |
| 18 | DMA_WIDTH_B | DMA B width error (NV10 family). |

### Context control

```text
 400144h CTX_CONTROL
  31 29 28   27 25 24   23 21 20   19 17 16   15   9 8    7   2 1  0
 +-----+----+-----+----+-----+----+-----+----+------+----+-----+----+
 |  -  | DE |  -  | SB |  -  | CA |  -  | CV |  -   | TI |  -  | MT |
 +-----+----+-----+----+-----+----+-----+----+------+----+-----+----+

 400148h CTX_USER
  31   30 29 28      24 23    16 15   13 12           0
 +----+-----+----------+--------+-------+--------------+
 | ?  |  -  | channel  |   -    | subch |      -       |
 +----+-----+----------+--------+-------+--------------+
```

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400144h` | CTX_CONTROL | RW | ? | Mask `11010003h`. Bit 16 CV (CHID_VALID): the context of `CTX_USER[28:24]` is loaded; a method with this bit clear raises CONTEXT_SWITCH. envytools' NV4 names for the rest (NV4 has the register at `400170h`): 1:0 MT (MINIMUM_TIME: 33 µs, 262 µs, 2 ms, 17 ms), 8 TI (TIME), 20 CA (CHANGE_AVAILABLE), 24 SB (SWITCHING_BUSY), 28 DE (DEVICE_ENABLED). Bits 8 and 20 read as zero on the NV10 family. nouveau writes `10000100h` at init, `10010100h` after loading a context and `10000000h` after saving one. NVIDIA's drivers write the same three values at the same points and otherwise only set bit 16 by read-modify-write before a staged method, so the readback of bits 8 and 20 does not matter to them. |
| `400148h` | CTX_USER | RW | ? | Mask `9F00E000h` on NV15 (`1F00E000h` on NV10). 15:13 current subchannel, 28:24 channel whose context is loaded. Bit 31 exists from NV15 on; its meaning is not documented. nouveau marks "no channel" with channel 31. NVIDIA's drivers do the same (OR `1F000000h`), set the channel by replacing bits 28:24 only, and otherwise write back values they read, so they never set bit 31 themselves. |
| `40014Ch` | CTX_SWITCH_A | RW | ? | Active word A of the current subchannel. Mask `7FB3F0FFh`. A write with bit 31 set causes a volatile reset when `DEBUG_3` bit 19 is set. |
| `400150h` | CTX_SWITCH_B | RW | ? | Active word B. Mask `FFFF3F03h`. |
| `400154h` | CTX_SWITCH_C | RW | ? | Active word C. Mask `FFFFFFFFh`. |
| `400158h` | CTX_SWITCH_I | RW | ? | Active object instance. Mask `0000FFFFh`. |
| `40015Ch` | CTX_SWITCH_T | RW | ? | Active trap word. Mask `FFFFFFFFh`. NVIDIA's RMs (3.68 to 71.89, Linux 71.86) only write 0 here, so no driver raises MISSING_HW (nvclass traces). |
| `400160h + 4*s` | CTX_CACHE_A[s] | RW | ? | Word A of subchannel `s`, 0–7. Mask `7FB3F0FFh` on NV15 (`7F33F0FFh` on NV10). Writes are ignored while FIFO access is set. |
| `400180h + 4*s` | CTX_CACHE_B[s] | RW | ? | Word B. Mask `FFFF3F03h`. |
| `4001A0h + 4*s` | CTX_CACHE_C[s] | RW | ? | Word C. Mask `FFFFFFFFh`. |
| `4001C0h + 4*s` | CTX_CACHE_I[s] | RW | ? | Instance. Mask `0000FFFFh`. |
| `4001E0h + 4*s` | CTX_CACHE_T[s] | RW | ? | Trap word. Mask `FFFFFFFFh`. |

nouveau reads the class of subchannel `s` as `CTX_CACHE_A[s] & FFFh`; with the
mask above that is the 8-bit class.

### 2D vertex and clip state

These registers hold the 2D engine's coordinate and clip state. Most of it is
volatile: a volatile reset (see below) clears it.

| MMIO | Name (nouveau / envytools) | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400400h + 4*i` | ABS_X_RAM / VTX_X[i] | RW | ? | Absolute X of 2D vertex `i`. envytools counts 10 entries (`i` 0–9) on the NV10 family; nouveau saves all 32 words up to `40047Ch`. Vertices 0–2 are the solid classes' points, at the index `XY_A` names: lines take 0 and 1 in turn, triangles and meshes 0–2, rectangles and GDI group A 0, GDI group B and blits 0 and 1 (`POINT_IN` 0); a rectangle's or group A's size adds into 1, the far corner it fills to, held at the 32-bit limits, and a blit's into 2 and 3 (`MthdRect`). Vertices 3–7 hold an image's sizes and point (envytools' `MthdIfcSize`, `MthdVtxXy`, `MthdSifcXy`): SIZE_IN at 3 (the width; Y the height negated) and the height again at 7's Y, POINT at 4 (a stretched image's 12.4 point in the high halves), SIZE_OUT at 5. A joint size (GDI group C, `7Bh`) is SIZE_IN and SIZE_OUT at once; a stretched image keeps DX_DU and DY_DV at 5. Vertex 3 is the image's progress: SIZE_IN loads the counters its units run down, X reloaded from `MISC24_0` (vertex 5's X for a joint size) at each row's end, Y up to 0. The last SIZE_IN method decides which, not the data method: XP's drivers draw GDI group C's data through group E's sizes (see the [2D chapter](nvidia-nv15-2d.md), GDI). No register envytools lists keeps which kind it was, so the model keeps it beside them. envytools leaves the draws untested, so the model keeps its progress in that form, X = width − column and Y = row − height, and the resource manager's save of the vertex RAM keeps an image's place. A scaled image keeps its output X at 0, its Y at 4's Y, its far X and height at 1 and DV_DY at 3's Y (`pgraph_class_sifm.cc`). Vertex 13 (9 on the NV10 family) is the clip vertex both clips go through (`nv04_pgraph_set_clip`). |
| `400480h + 4*i` | ABS_Y_RAM / VTX_Y[i] | RW | ? | Absolute Y, as above, up to `4004FCh`. |
| `400500h` | X_MISC / XY_D[0] | RW | ? | Mask `300000FFh`. X status the XY logic derives (envytools' hwtest, `pgraph_set_xy_d` and `pgraph_vtx_cmp`). Bits 3:0 and 7:4: for vertex `i` of 0–3, the carry out of its last X sum and its X out of 16-bit signed range; only the classes envytools calls new render classes keep them (`1Ch`, `1Dh`, `1Fh`, `21h`, `36h`, `37h`, `4Ah`, `4Bh`, `5Ch`, `5Dh`, `5Fh`–`61h`, `64h`–`66h` from NV5, `76h`, `77h`, `63h`, `7Bh`, `89h` and `8Ah` on the NV10 family (under the alternative classes `67h`, `79h` and `87h`, not `8Ah`), `9Fh` on NV15; the DVD classes `38h` and `88h` too, whose XY effects are not modelled), and the stretched image keeps the sum's signed overflow as the out-of-range bit. Bits 29:28: the sign of the last coordinate compared, 1 negative, 2 positive: a SIZE_OUT's width, SIZE_IN's width, a stretched point's vertex 3, a rectangle's or blit's vertex 8 doubled, the unclipped GDI rectangle's vertex 2 X less 20h, a scaled image's width doubled. A clip point's, far point's or size's carry goes to vertex 0's or 1's bits. |
| `400504h` | Y_MISC / XY_D[1] | RW | ? | Mask `300000FFh`. The same for Y; bits 29:28 from SIZE_OUT's height, SIZE_IN's height (vertex 7's Y), the unclipped GDI rectangle's vertex 2 Y. |
| `400508h` | VALID1 / VALID[0] | RW | ? | Mask `F07FFFFFh`. Validity flags of volatile 2D state. A write to `SURF_PITCH` sets bit 2, to `SURF_OFFSET` bit 3, to `SOURCE_COLOR` bit 16 and to `MONO_COLOR0` bit 17; `MISC32_1`'s colour methods set bit 18, a palette offset or font bit 22, the object clip bit 20. A vertex method's X sets bit `i` and its Y bit 8 + `i` of the vertex `i` it writes (an image's point 4 and 12), but a polyline's or mesh's, which clears bit 21 once any of bits 3:0 and 11:8 is set; a line's or triangle's vertex also sets bits 4 + `i` and 12 + `i`, and a shape's first vertex clears bits 15:0 and sets bit 21: bits 6:4 are the vertices a mesh has (envytools' `MthdVtxXy`). The unclipped GDI rectangle's point sets bit 19 and every other vertex clears it. A rectangle's size sets bits 1 and 9, a blit's bits 2, 3, 10 and 11 (`MthdRect`). |
| `40050Ch` | SOURCE_COLOR / MISC32[0] | RW | ? | Solid or source color of the current operation: COLOR of the solid classes and of GDI groups A and B. Write sets `VALID1` bit 16. Each image data word passes through it (a pair's low word, waiting for the high one), a bitmap's as PGRAPH expands it: under the object's CGA6 bitmap format each byte's bits reversed (envytools' `pgraph_expand_mono`, `MthdBitmapData`). A scaled image keeps DU_DX in it. |
| `400510h` | MISC24_0 | RW | ? | Mask `00FFFFFFh`. An image's width from a SIZE_IN sent alone, the row counter's reload value; a scaled image's source width. |
| `400514h` | XY_LOGIC_MISC0 / XY_A | RW | ? | Mask `F113FFFFh` (TNT family `F013FFFFh`). Bits 31:28 name the vertex the next point goes to (envytools' `pgraph_vtxid`): a pair's first point sets 0, lines then toggle 0 and 1, triangle meshes run 0 to 2. nouveau's initial channel value is `0001FFFFh`. |
| `400518h`, `40051Ch` | XY_LOGIC_MISC1, _2 / XY_B | RW | ? | Mask `00111031h`. Flags the XY logic derives, one word for each clip (envytools' `xy_misc_1`). A vertex sets `XY_B[1]` bit 0 and clears `XY_B[0]`'s, as a rectangle's or blit's size sets the first; an image size does both, but the stretched image's clears `XY_B[1]` bit 0 and 8Ah's under the alternative classes keeps `XY_B[0]`'s; the stretched image's steps and point clear both. A clip point sets `XY_B[1]` bit 0 (the stretched image's clears it), a point or far point clears `XY_B[0]` bit 0, a far point or size clears bits 9:8 and 5:4 of that clip's word, and any of them its bits 12, 16 and 20; `CLIP_HORIZONTAL` and `CLIP_VERTICAL` clear bit 4 or 5 and bits 12, 16 and 20 of their clip's word, clear `XY_B[0]` bit 0 and set `XY_B[1]`'s; `93h`/`53h`'s `CLIP_SIZE` clears bits 5:4, 12, 16 and 20 of `XY_B[0]`. A DEBUG_1 write with bit 4 clears `XY_B[0]` bit 0. |
| `400520h` | XY_LOGIC_MISC3 / XY_C | RW | ? | Mask `7F7F1111h`. More flags (envytools' `xy_misc_3`): bit 12 is set by a bitmap's SIZE_IN narrower than 20h, unless `XY_A` bit 24 (NV10 family) is set, and cleared by a wider one; the stretched image's SIZE_IN leaves it. A data word that draws clears bit 4, a bitmap's only while bit 12 is clear, the stretched image's never. Vertices, sizes, clip points, `CLIP_HORIZONTAL` and `_VERTICAL` and the stretched and scaled images' points clear bit 8. With bit 12 set the unclipped GDI rectangle compares vertex 2's X less 4 (envytools takes 1 for the bytes of a pixel in), else less 20h. |
| `400524h`–`400530h` | CLIPX_0, CLIPX_1, CLIPY_0, CLIPY_1 | RW | ? | Per-vertex clip codes, a nibble a vertex (vertex `i` of 0–7 in bits `4i+3`:`4i` of `CLIPX_0` and `CLIPY_0`): bits 17:0 of the coordinate, signed, against the clip, bit 0 below its minimum, 1 at it, 2 above its maximum, 3 at it (`nv04_pgraph_clip_status`). The object clip's classes (`36h`, `37h`, `4Ah`, `4Bh`, `66h` from NV5, `76h`, `77h`, and `63h`, `7Bh`, `89h` on the NV10 family) compare with the object clip, the others with the user clip. A vertex keeps its X and Y; a stretched image's point its 12.4 integer parts under vertex 0; a clip method its coordinate against the clip as it was, a point under vertex 0 and a far point or size under vertex 1. On the TNT and TNT2 `CLIP_HORIZONTAL` also keeps its right edge under vertex 1 in both nibbles. A volatile reset writes `55555555h`. |
| `400534h`, `400538h` | ABS_ICLIP_XMAX, _YMAX | RW | ? | Mask `0003FFFFh`. Implicit clip. |
| `40053Ch`, `400540h` | ABS_UCLIP_XMIN, _YMIN | RW | ? | Mask `0000FFFFh`. User clip minimum, written by class `19h`. |
| `400544h`, `400548h` | ABS_UCLIP_XMAX, _YMAX | RW | ? | Mask `0003FFFFh`. User clip maximum; right and bottom are exclusive. Class `93h:0304h` writes the 3D clip size here. |
| `400550h`, `400554h` | Celsius target clip XMIN, YMIN / UCLIP_MIN[2] | RW | ? | Mask `0000FFFFh`. NV10 family only. The third user-clip set in envytools, written by Celsius `0200h` (RT_HORIZ, X) and `0204h` (RT_VERT, Y): min = data[15:0], which must have bit 15 clear. nouveau saves `400550h`, `400558h`, `400554h`, `40055Ch` in that order. |
| `400558h`, `40055Ch` | Celsius target clip XMAX, YMAX / UCLIP_MAX[2] | RW | ? | Mask `0003FFFFh`. Written by the same methods: max = data[15:0] + data[31:16] (origin plus size, exclusive). |
| `400560h`, `400564h` | ABS_UCLIPA_XMIN, _YMIN | RW | ? | Mask `0000FFFFh`. Per-operation (object) clip minimum; a volatile reset writes 0. Set by the GDI's clip methods (a second point is the far corner), the stretched and scaled images' and the texture upload's (by axis), through the clip vertex as the user clip; each sets `VALID1` bit 20, on NV5 only while bit 29 is set (`nv04_pgraph_set_clip`). |
| `400568h`, `40056Ch` | ABS_UCLIPA_XMAX, _YMAX | RW | ? | Mask `0003FFFFh`. Object clip maximum; a volatile reset writes `FFFFh`. |
| `400570h`, `400574h` | MISC24_1, MISC24_2 | RW | ? | Mask `00FFFFFFh`. A scaled image's source size in `MISC24_1`: the width in 10:0, the height in 21:11 (`MthdSifmSrcSize`). |
| `400578h` | VALID2 / VALID[1] | RW | ? | Mask `DFFFFFFFh` (TNT family `1FFFFFFFh`). A Direct3D vertex word (`54h`, `55h`, `94h`, `95h`) sets its bit: X 5, Y 4, Z 3, RHW 2, COLOR 1, SPECULAR 0, U (U0) 6, and for `55h`/`95h` V0 7 and U1 8; every word but the last also clears vertex `i`'s `VALID1` bit `i`. The last word (V, V1) completes the vertex when bits 6:0 (8:0 for `55h`/`95h`) are all set: `VALID1` bit `i` set, `VALID1` bits 19:16 = `i`, those `VALID2` bits clear. Otherwise, if the vertex bits 19:16 name is not valid, it raises METHOD_CNT. The vertex is taken either way (envytools' `MthdD3D56TlvUv`). |
| `40057Ch`–`400584h` | PASSTHRU_0–2 / MISC32[1–3] | RW | ? | Mask `FFFFFFFFh`. `MISC32_1`: the GDI's set-bit colour (COLOR1_C to _G, `VALID1` bit 18), a pair's high data word, a scaled image's POINT. |
| `400588h` | DIMX_TEXTURE | RW | ? | Mask `0000FFFFh`. Class `7Bh` state. |
| `40058Ch` | WDIMX_TEXTURE | RW | ? | Mask `0001FFFFh`. Class `7Bh` state. |

A volatile reset, per envytools' NV10-family model, sets `XY_LOGIC_MISC0` to 0,
`XY_LOGIC_MISC1` to 0, keeps only bit 0 of `XY_LOGIC_MISC2`, clears
`SOURCE_COLOR` and `DVD_COLORFMT`, clears bits 0 and 4 of `XY_LOGIC_MISC3`,
clears `X_MISC` and `Y_MISC`, keeps only bits 30 and 28 of `VALID1` and bits
31:30 of `VALID2`, writes `55555555h` to the four clip-code registers, resets
the object clip to 0..`FFFFh` and clears `NOTIFY` bit 16. The TNT and TNT2 do
the same but keep `VALID1` bits 31:28 and the object clip. It happens at every
object switch, method 0 or a method of another subchannel than the last
(hwtest `nv04_pgraph_mthd`), and on a `CTX_SWITCH_A` write with bit 31, while
`DEBUG_3` bit 19 is set (`DEBUG_2` bit 28 on the TNT and TNT2); `DEBUG_1` bit 0
says whether the last switch did it. NVIDIA's resource managers set the bit
(`DEBUG_3` `F5DE0830h`, the TNT's `DEBUG_2` `11D5F071h`) and never write
`CTX_SWITCH_A` bit 31, so their channels lose this state at each switch: a
colour, clip or vertex has to be sent again on the subchannel that draws. The
model does the reset. Two parts it leaves: `DVD_COLORFMT`, whose register goes
with the DVD classes' state, and, at a method's switch, `NOTIFY` bit 16: a
notifier armed before the switch is completed by the method that switches.
envytools' method tests start with no notifier armed, so they leave that
order untested.

### Pattern, ROP, beta and chroma

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400600h` | MONO_COLOR0 / BITMAP_COLOR[0] | RW | ? | Monochrome color 0 of GDI bitmaps. Write sets `VALID1` bit 17. `4Bh`'s COLOR0 stores the colour widened by its format (see the 2D doc's GDI table). |
| `400604h` | ROP3 | RW | ? | Mask `000000FFh`. Raster operation from `43h:0300h`; truth-table index `P*4 + S*2 + D` for pattern, source and destination bits. |
| `400608h` | BETA_AND / BETA1 | RW | ? | Mask `7F800000h`. Beta factor in bits 30:23, from class `12h`. A write with bit 31 set stores 0. |
| `40060Ch` | BETA_PREMULT / BETA4 | RW | ? | Mask `FFFFFFFFh`. Per-component factor from `72h:0300h`. |
| `400610h` | LIMIT_VIOL_PIX | RW | ? | Mask `FFFFFFF0h`: an offset in 26:4 and flags in 31:27. nouveau's name; meaning not documented. |
| `400614h` | (unnamed) | RW | ? | Mask `C7FFFFF0h`: an offset in 26:4 and flags in 31:30. Meaning not documented. |
| `400800h`, `400804h` | PATT_COLOR0, _1 | RW | ? | Monochrome pattern colors 0 and 1 (`44h:0310h/0314h`). |
| `400808h`, `40080Ch` | PATTERN[0], [1] | RW | ? | 64-bit monochrome pattern bitmap (`44h:0318h/031Ch`). |
| `400810h` | PATTERN_SHAPE | RW | ? | Mask `00000013h`. Bits 1:0 pattern shape (`44h:0308h`); bit 4 selects the color pattern instead of the monochrome one (`44h:030Ch` value 2). |
| `400814h` | CHROMA | RW | ? | Color key from `57h:0304h`. |
| `400830h` | STORED_FMT | RW | ? | Mask `3F3F3F3Fh`. Four 6-bit color-format codes of context objects. The emulator keeps the GDI's COLOR0 format in 7:0, the pattern format in 13:8 and 21:16 and the chroma format in 29:24. |
| `400900h + 4*n` | PATT_COLORRAM[n] | RW | ? | Mask `00FFFFFFh`, `n` 0–63. Color pattern pixel `n` as 24-bit RGB, written by `44h:0400h`–`07FCh`. |

### Surfaces

```text
 400710h SURF_TYPE (NV15)
  31  30  28 27  26  24 23  22  20 19  18  16 15  14  12 11  10   8 7   2 1    0
 +---+------+---+------+---+------+---+------+---+------+---+------+-----+------+
 | - |C mod | - | C rd | - | C wr | - |2 mod | - | 2 rd | - | 2 wr |  -  | type |
 +---+------+---+------+---+------+---+------+---+------+---+------+-----+------+
```

| MMIO | Name (nouveau / envytools) | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400640h + 4*n` | BOFFSET0–5 / SURF_OFFSET[n] | RW | ? | Mask `07FFFFF0h`, `n` 0–5. Offset of surface slot `n` from its DMA base. Write sets `VALID1` bit 3. |
| `400658h + 4*n` | BBASE0–5 / SURF_BASE[n] | RW | ? | Mask `07FFFFF0h`. Base of the DMA object bound to slot `n` (page base plus adjustment). |
| `400670h + 4*n` | BPITCH0–4 / SURF_PITCH[n] | RW | ? | Mask `0000FFF0h`, `n` 0–4. Pitch in bytes. Class `62h` and `93h` methods require 64-byte alignment; MMIO keeps bits 15:4. Write sets `VALID1` bit 2. |
| `400684h + 4*n` | BLIMIT0–5 / SURF_LIMIT[n] | RW | ? | Mask `87FFFFF0h`; bits 3:0 always read as `Fh`. Inclusive limit of the slot's DMA object in 26:4. Bit 31 set means the slot is bound to the null object. |
| `40069Ch` | BSWIZZLE2 / SURF_SWIZZLE[0] | RW | ? | Mask `0F0F0000h`. Slot 2 swizzled layout: log2 width in 19:16, log2 height in 27:24. |
| `4006A0h` | BSWIZZLE5 / SURF_SWIZZLE[1] | RW | ? | Mask `0F0F0000h`. The same for slot 5. |
| `400710h` | SURFACE / SURF_TYPE | RW | ? | Mask `77777703h` on NV15 (3 on NV10). Bits 1:0 type of the 3D color surface: 1 pitch (linear), 2 swizzled. Bits 30:8 hold the flip indices of the 2D bank (bits 18:8) and the Celsius bank (bits 30:20); see [Flip indices](#flip-indices). Changing the render-target format keeps both banks. |
| `400714h` | STATE / CTX_VALID | RW | ? | Mask `0F731F3Fh`. Bits 5:0 slot `n` has a valid DMA object; 12:8 slot `n` has a pitch; 16 CHROMA_NV1, the `17h` key set with a format; 17 the `57h` key format, 20 the `44h` color format and 21 its bitmap format, each set unless its method raised DATA_ERROR (unnamed in envytools' register list; its MthdCtxFormat and MthdBitmapFormat set them); 22 PATTERN_NV4_SELECT; 24–27 NV1 pattern mono colors 0, 1 and bitmaps 0, 1 set. nouveau writes `FFFFFFFFh` at init. |
| `400724h` | BPIXEL / SURF_FORMAT | RW | ? | Mask `00FFFFFFh`. One 4-bit format code per slot, slot `n` in bits `4n+3:4n`; codes in [BPIXEL codes](#bpixel-codes). Example: `62h:0300h=4` (RGB565) gives `55h` in bits 7:0. |

#### BPIXEL codes

Each code is named after the surface-format method value that stores it, from
envytools' hardware-checked models of the surface classes; rnndb's name is in
brackets where it differs. "2D" is the format method `0300h` of `42h`/`62h`
(slots 0 and 1) and `52h` (slot 5); "3D" is the color field of `53h`/`93h`
`0300h` and `96h:0208h` (slot 2); "DVD" is `38h`/`88h:0308h` (slot 4). Pixel
layouts are in the [2D chapter](nvidia-nv15-2d.md#color-formats).

| Code | Format | Bytes per pixel | Stored by |
| --- | --- | --- | --- |
| `0h` | invalid | — | No valid method value |
| `1h` | Y8 | 1 | 2D 1; `96h` color 9 (B8) |
| `2h` | X1R5G5B5_Z1R5G5B5 (UNK2_R5G5B5) | 2 | 2D 2; 3D 1 |
| `3h` | X1R5G5B5_X1R5G5B5 (UNK3_R5G5B5) | 2 | 2D 3; 3D 2 |
| `4h` | UNK4_R5G5B5 | 2 by its name | No NV15 method |
| `5h` | R5G6B5 | 2 | 2D 4; 3D 3 |
| `6h` | Y16 | 2 | 2D 5; `96h` color `0Ah` |
| `7h` | X8R8G8B8_Z8R8G8B8 (UNK7_R8G8B8) | 4 | 2D 6; 3D 4 |
| `8h` | undefined | — | No method |
| `9h` | X1A7R8G8B8_Z1A7R8G8B8 (UNK9) | 4 | 2D 8; 3D 6 |
| `Ah` | X1A7R8G8B8_X1A7R8G8B8 (UNKA) | 4 | 2D 9; 3D 7 |
| `Bh` | X8R8G8B8_X8R8G8B8 (UNKB) | 4 | 2D 7; 3D 5 |
| `Ch` | A8R8G8B8 | 4 | 2D `Ah`; 3D 8 |
| `Dh` | Y32 | 4 | 2D `Bh` |
| `Eh` | V8YB8U8YA8 | 2 (4 per pixel pair) | DVD 1 |
| `Fh` | YB8V8YA8U8 | 2 (4 per pixel pair) | DVD 2 |

Slot 3 (zeta) holds a depth format instead: the 3D format methods write 1
(Z16) when bit 4 of the data is set or the color is 8 or 16 bits (3D colors 1,
2, 3, 9, `0Ah`), 2 (Z24S8) otherwise, and 0 with an invalid color. On the NV10
family, class `9Eh`'s format method writes 0 to slot 5 whatever its value
(envytools).

A surface bind method (for example `62h:0184h`) loads `SURF_BASE` and
`SURF_LIMIT` of the slot from the DMA object and sets or clears the slot's
`CTX_VALID` bit. The pixel address is
`SURF_BASE + SURF_OFFSET + y*SURF_PITCH + x*bytes_per_pixel` before PGRAPH
tile translation.

### Status, trap, notify and FIFO interface

```text
 400704h TRAPPED_ADDR
  31    25 24     20 19   18   16 15  13 12             2 1   0
 +--------+---------+----+-------+------+----------------+-----+
 |   -    | channel | -  | subch |  -   |  method[12:2]  |  0  |
 +--------+---------+----+-------+------+----------------+-----+

 400718h NOTIFY
  31   30  28  27  26  25   24   23  21  20   19  17  16   15  9  8   7  1  0
 +----+-------+-------+----+----+-------+----+-------+----+------+---+-----+---+
 | -  |  warn |   -   | W2 | W  |   -   | AW |   -   | AR |  -   | ? |  -  | B |
 +----+-------+-------+----+----+-------+----+-------+----+------+---+-----+---+

 400764h stage 2 method (FFINTFC_ST2)
  31 30 29 27 26   25   24     20 19   18   16 15 13 12            2 1  0
 +-----+-----+----+----+---------+----+-------+-----+---------------+----+
 |  -  |  ?  | V  | ?  | channel | -  | subch |  -  |  method[12:2] | -  |
 +-----+-----+----+----+---------+----+-------+-----+---------------+----+
```

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400700h` | STATUS | R | ? | Zero when PGRAPH is idle, nonzero while any unit is busy. Drivers poll the whole register; nouveau allows 2 s. Bit 0 is set while busy. Per-bit meanings are not documented for NV15. |
| `400704h` | TRAPPED_ADDR | R | ? | The method that raised the last interrupt: 12:2 method, 18:16 subchannel, 24:20 channel. NV4 used 15:13 and 27:24. NVIDIA's NV10-family code also polls `TRAPPED_ADDR`/`TRAPPED_DATA` to see a staged NOP retire, so it expects them to follow the last method taken, not only interrupts. |
| `400708h` | TRAPPED_DATA | R | ? | Its data word. |
| `40070Ch` | TRAPPED_DATA_HIGH | R | ? | The high data word of the stage-2 entry (`400768h`/`40076Ch` pair). |
| `400710h` | SURFACE / SURF_TYPE | RW | ? | Surface type and flip indices (see [Surfaces](#surfaces)). |
| `400714h` | STATE / CTX_VALID | RW | ? | Surface and pattern validity (see [Surfaces](#surfaces)). |
| `400718h` | NOTIFY | RW | ? | Mask `73110101h`. Bit 16 AR (ARMED): a notifier write is pending. Bit 20 AW: the pending write also raises the NOTIFY interrupt (WRITE_AND_AWAKEN). Completion clears bit 16 and keeps bit 20. Bit 0 B: a buffer notifier is pending (envytools). Bit 24 W: set when Celsius `0108h` (WARNING) has nonzero data, that is when it requests a warning notifier (envytools). Bit 25 W2: set when the `0108h` data is 2. The next warning clears bit 24 and, with bit 25, raises NOTIFY with NSOURCE NOTIFICATION (the model's reading of WARNING 2 as WRITE_AND_AWAKEN; envytools tests warnings only with bit 24 clear). Bits 30:28 warn: the first warning since the last `0108h`, which clears the field. A Celsius method that ignores a bad value writes its warning bits here only while the field is zero: 1 (bit 28) an invalid value, 2 (bit 29) a value out of range, 4 (bit 30) a state change while a primitive is open, possibly several at once; see the [Celsius chapter](nvidia-nv15-celsius.md#method-rules). Bit 8: unknown. |
| `40071Ch` | flip read increment | W | — | NV15. A write with bit 1 set advances the Celsius bank's read index; bit 0 advances the 2D bank's read index. Each increment wraps to 0 at the bank's modulus. No public register name. NVIDIA's drivers read it and write the value with bit 1 set; they never set bit 0 ([Flip indices](#flip-indices)). |
| `400720h` | FIFO | RW | 1 on NV4 (`nv4ref.h`; nouveau's NV04 init relies on it), else ? | Bit 0: FIFO access. While set, PGRAPH takes methods from its input queue. PGRAPH clears it when it raises CONTEXT_SWITCH, MISSING_HW or ERROR. The driver writes 1 after servicing; nouveau does so after every PGRAPH interrupt. NVIDIA's drivers (45.23, 71.84, 71.89) never rely on the reset value: they write 0 early in PGRAPH init and 1 at its end, write 1 at the end of every PGRAPH interrupt, and clear bit 0 by read-modify-write before they patch cache words, save the input queue or stop PGRAPH. |
| `400724h` | BPIXEL / SURF_FORMAT | RW | ? | Surface formats (see [Surfaces](#surfaces)). |
| `400730h + 4*i` | FIFO_MTHD[i] | RW | ? | Mask `01171FFCh`, `i` 0–3. Input queue entry: 12:2 method, 18:16 subchannel, bits 20 and 24 unknown flags. |
| `400740h + 4*i` | FIFO_DATA[i] low | RW | ? | Entry data. |
| `400750h + 4*i` | FIFO_DATA[i] high | RW | ? | Entry high data word. nouveau's later-chip name for `400750h`/`400754h` is RDI_INDEX/RDI_DATA; on NV10/NV15 these are queue words, and NV17 moves the queue to `4007A0h`–`4007FCh`. |
| `400760h` | FFINTFC_FIFO_PTR | RW | ? | Mask `00000077h`. Queue pointers in 2:0 and 6:4; equal when the queue is drained. |
| `400764h` | FFINTFC_ST2 | RW | ? | Mask `3FF71FFCh`. Stage-2 method: 12:2 method, 18:16 subchannel, 24:20 channel, 26 V (valid). Bits 25 and 27–29 store values with unknown meaning; nouveau writes `08000000h` at init and clears bits 29:28 after loading a context. See [The staged method](#the-staged-method). |
| `400768h` | FFINTFC_ST2_DL | RW | ? | Stage-2 data. For methods `0180h`–`01FCh` it is the resolved instance, not the handle, because the stage sits after PFIFO's RAMHT lookup. |
| `40076Ch` | FFINTFC_ST2_DH | RW | ? | Stage-2 high data word. |
| `400770h` | DMA_PITCH | RW | ? | M2MF pitches: input in 15:0, output in 31:16 (NV4/NV5 had it at `400760h`). Shared with `39h:0314h/0318h`; a scaled image's PITCH writes its pitch to both halves (`MthdSifmPitch`). |
| `400774h` | DVD_COLORFMT | RW | ? | Mask `0000033Fh` (`400764h` on NV4/NV5). Class `38h`/`88h` format state (envytools): 5:0 the input image's color-format code (`12h` or `13h`, from `031Ch`), 9:8 the overlay format value 1–3 from `0334h`. An indexed image's INDEX_FORMAT writes 5:0, bit 0 for 4-bit indices (`MthdIndexFormat`). |
| `400778h` | SCALED_FORMAT / SIFM_MODE | RW | ? | Mask `01030000h` (`400768h` on NV4/NV5). A scaled image's ORIGIN in 17:16 and FILTER in 24, from its PITCH method (`37h` leaves them). |
| `40077Ch` | STATE3D | RW | ? | Mask `631FFFFFh` on NV15; on NV10 `0100FFFFh` plus bit 28, which sets bits 30:28 (envytools' `MMIOWriteControlNv4Test`). Owner of the Celsius state; see below. NVIDIA's drivers never access it and leave `DEBUG_3` bit 27 clear. |

```text
 40077Ch STATE3D
  31  30   29   28 26 25   24   23 21 20     16 15                   0
 +---+----+----+-----+----+----+-----+---------+----------------------+
 | - | D6 | D5 |  -  | CV | IV |  -  | channel |  3D object instance  |
 +---+----+----+-----+----+----+-----+---------+----------------------+
```

When `DEBUG_3` bit 27 is set and the current class is a 3D class, envytools'
model checks `STATE3D` before executing a method. The state belongs to the
current object if bits 15:0 equal `CTX_SWITCH_I` and IV (bit 24) is set. With
`DEBUG_3` bit 13 clear, the per-class flags decide instead: D5 (bit 29) for
classes `54h`/`94h`, D6 (bit 30) for `55h`/`95h`. On NV15 (not NV10), with
`DEBUG_3` bit 9 set, CV (bit 25) and the channel in 20:16 must match
`CTX_USER[28:24]`. A failed check raises `INTR` bit 13 and clears FIFO access,
so the driver can reload 3D state for the new owner. nouveau leaves bit 27
clear.

### Tile regions

PGRAPH has its own eight tile descriptors, applied to graphics surface accesses.
PFB has a separate set of eight at `MMIO 100240h` for BAR1 and scanout; the two
sets share the format and hold independent contents, so a driver programs both
for a surface that is drawn and displayed. The bank layout and address
mapping are in the [bus chapter](nvidia-nv15-bus.md).

```text
 400B0Ch + 10h*i TSTATUS
  31  30           7 6      4 3   2 1    0
 +---+--------------+--------+-----+------+
 | E |      -       | shift  |  -  | fact |
 +---+--------------+--------+-----+------+
```

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400B00h + 10h*i` | TILE[i] | RW | ? | `i` 0–7. Mask `87FFC000h`: bit 31 enables the region, 26:14 base (16 KiB aligned). |
| `400B04h + 10h*i` | TLIMIT[i] | RW | ? | Mask `07FFC000h`. Inclusive limit. |
| `400B08h + 10h*i` | TSIZE[i] | RW | ? | Mask `0000FF00h`. Pitch in bytes; valid pitches in 256-byte units are even and equal 1, 3, 5 or 7 times a power of two. |
| `400B0Ch + 10h*i` | TSTATUS[i] | R | ? | Computed from TILE and TSIZE as for PFB's `MMIO 10024Ch`: bit 31 enable, 6:4 SHIFT, the power-of-two exponent of `pitch >> 8` (1–7), 1:0 FACTOR, the odd factor shifted right by one (0–3). envytools' model is `enable << 31 \| shift << 4 \| factor`, 0 for an invalid pitch; later chips widen both fields (shift 8 on NV40, factor 4 on NV20 and later). envytools measured the PFB copy with valid pitches only. |

nouveau programs a region with PFIFO paused and PGRAPH idle, writing TLIMIT,
then TSIZE, then TILE.

### Celsius bundle and PIPE

These registers are Celsius 3D state. The meaning of each word is in the
[Celsius chapter](nvidia-nv15-celsius.md); this table gives names, masks and
ranges. Methods and MMIO share this state: a method writes the register, and a
driver saves and restores the register in this MMIO encoding, not in the method
encoding.

| MMIO | Name | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `400E00h`, `400E04h` | TEX_OFFSET[0, 1] | RW | ? | Unit 0, unit 1. Mask `FFFFFFFFh`. |
| `400E08h`, `400E0Ch` | TEX_PALETTE[0, 1] | RW | ? | Mask `FFFFFFC1h`. |
| `400E10h`, `400E14h` | TEX_FORMAT[0, 1] | RW | ? | Mask `FFFFFFD6h`. Of the method's DMA selector in bits 1:0 only bit 1 reads back. |
| `400E18h`, `400E1Ch` | TEX_CONTROL_A[0, 1] | RW | ? | Mask `7FFFFFFFh`. |
| `400E20h`, `400E24h` | TEX_CONTROL_B[0, 1] | RW | ? | Mask `FFFF0000h`. |
| `400E28h`, `400E2Ch` | TEX_CONTROL_C[0, 1] | RW | ? | Mask `FFFFFFFFh`. |
| `400E30h`, `400E34h` | TEX_RECT[0, 1] | RW | ? | Mask `07FF07FFh`. |
| `400E38h`, `400E3Ch` | TEX_FILTER[0, 1] | RW | ? | Mask `77001FFFh`. |
| `400E40h`, `400E44h` | COMBINER0/1_IN_ALPHA | RW | ? | Mask `FFFFFFFFh`. |
| `400E48h`, `400E4Ch` | COMBINER0/1_IN_RGB | RW | ? | Mask `FFFFFFFFh`. |
| `400E50h`, `400E54h` | COMBINER_COLOR0, 1 | RW | ? | Mask `FFFFFFFFh`. |
| `400E58h`, `400E5Ch` | COMBINER0/1_OUT_ALPHA | RW | ? | Mask `0003CFFFh`. |
| `400E60h`, `400E64h` | COMBINER0/1_OUT_RGB | RW | ? | Masks `0003FFFFh`, `3803FFFFh`. |
| `400E68h`, `400E6Ch` | COMBINER_FINAL0, 1 | RW | ? | Masks `3F3F3F3Fh`, `3F3F3FE0h`. |
| `400E70h` | CONFIG_A | RW | ? | Mask `3FCF5FFFh`. |
| `400E74h`, `400E78h` | STENCIL_A, STENCIL_B | RW | ? | Masks `FFFFFFF1h`, `00000FFFh`. |
| `400E7Ch` | CONFIG_B | RW | ? | Mask `00003FF5h`. |
| `400E80h` | BLEND | RW | ? | Mask `0001FFFFh` on NV15. |
| `400E84h` | BLEND_COLOR | RW | ? | Mask `FFFFFFFFh`. |
| `400E88h` | RASTER | RW | ? | Mask `FCFFFFCFh`. nouveau's initial channel value is `08000000h`. |
| `400E8Ch` | FOG_COLOR | RW | ? | Mask `FFFFFFFFh`. |
| `400E90h`, `400E94h` | POLYGON_OFFSET_FACTOR, _UNITS | RW | ? | Mask `FFFFFFFFh`. |
| `400E98h`, `400E9Ch` | DEPTH_RANGE_NEAR, _FAR | RW | ? | Mask `FFFFFFFFh`. nouveau's initial `400E9Ch` is `4B7FFFFFh`. |
| `400EA0h`, `400EA4h` | TEX_COLOR_KEY[0, 1] | RW | ? | Mask `FFFFFFFFh`. |
| `400EA8h` | POINT_SIZE | RW | ? | Mask `000001FFh`. |
| `400F00h + 4*i` | WINDOWCLIP_HORIZONTAL[i] | RW | ? | `i` 0–7. Mask `0FFF0FFFh`. Eight window clip regions. |
| `400F20h + 4*i` | WINDOWCLIP_VERTICAL[i] | RW | ? | Mask `0FFF0FFFh`. |
| `400F40h` | XFMODE0 / XF_MISC_A | RW | ? | Mask `3BFFFFFFh`. Transform mode. |
| `400F44h` | XFMODE1 / XF_MISC_B | RW | ? | Mask `FFFFFFFFh`. |
| `400F48h` | GLOBALSTATE0 / CONFIG_C | RW | ? | Mask `17FF0117h`. |
| `400F4Ch` | GLOBALSTATE1 / CELSIUS_DMA | RW | ? | Instance of the vertex DMA object (`018Ch`) in 15:0 and of the state DMA object (`0190h`) in 31:16. Changes only after the bind method completes. |
| `400F50h` | PIPE_ADDRESS | RW | ? | Byte address in the PIPE space; bits 1:0 are ignored. |
| `400F54h` | PIPE_DATA | RW | ? | Reads or writes the PIPE word at `PIPE_ADDRESS`. Each complete 32-bit access advances `PIPE_ADDRESS` by 4. Poll `STATUS` for zero after writes before relying on them. |

PIPE ranges on NV15, with the word counts envytools reads and nouveau saves:

| PIPE address | envytools name | Size | Contents |
| --- | --- | --- | --- |
| `0000h`–`003Fh` | vertex buffers | 16 words | Offset and format of vertex arrays 0–7, interleaved (the state of methods `0D00h`–`0D3Ch`) |
| `0040h`–`004Fh` | vertex state | 4 words | Primitive (begin/end), edge flag, a control word, vertex state |
| `0200h`–`02BFh` | XVTX | 3 × 16 words | Vertices being assembled |
| `0800h`–`0BFFh` | OVTX | 16 × 16 words | Output vertices, the legacy classes' vertex slots (envytools reads them; nouveau does not save them; 6.50 saves them for a `94h`/`95h` channel) |
| `4400h`–`446Fh` | VTX | 28 words | Current vertex attributes; `4470h`–`447Fh` follow (4 more words, saved by nouveau) |
| `6400h`–`67BFh` | XFRM | 60 × 4 words | Transform constants: matrices, viewport, fog plane, eye position. nouveau saves `6400h`–`67AFh` (236 words). |
| `6800h`–`6AFFh` | LIGHT_V | 48 × 3 words, stride 10h | Light vectors. nouveau saves `6800h`–`6AEFh` (188 words). |
| `6C00h`–`6C2Fh` | LIGHT_SA | 3 entries, stride 10h | Light scalars |
| `7000h`–`712Fh` | LIGHT_SB | 19 entries, stride 10h | Light scalars |
| `7400h`–`74BFh` | LIGHT_SC | 12 entries, stride 10h | Light scalars |
| `7800h`–`78BFh` | LIGHT_SD | 12 entries, stride 10h | Light scalars |

nouveau saves 4 words at `6C00h` stride 4 (12 words) where envytools reads one
word per 16-byte entry; both cover `6C00h`–`6C2Fh`. Before reading the PIPE,
envytools writes `00000056h` to `CTX_SWITCH_A` so that a Celsius class is
current.

### M2MF DMA engine

Class `39h` (memory-to-memory format, M2MF) copies rows between two DMA objects.
These registers are its working state; the class methods write them, and a
context restore writes them back.

| MMIO | Name (nouveau) | Access | Reset | Fields and behaviour |
| --- | --- | --- | --- | --- |
| `401000h` | DMA_START_0 | RW | ? | Input offset (`39h:030Ch`). |
| `401004h` | DMA_START_1 | RW | ? | Output offset (`39h:0310h`). |
| `401008h` | DMA_LENGTH | RW | ? | Mask `003FFFFFh`. Line length in bytes (`39h:031Ch`). |
| `40100Ch` | DMA_MISC | RW | ? | Mask `0077FFFFh`. 15:0 line count (`39h:0320h`), 18:16 input format, 22:20 output format (`39h:0324h`). |
| `401020h`, `401024h` | DMA_DATA_0, _1 | RW | ? | Mask `FFFFFFFFh`. Data words of the copy in flight. |
| `401030h` | DMA_RM | ? | ? | nouveau's name; not in envytools' NV10-family register list. |
| `401040h` | DMA_A_XLATE_INST | RW | ? | Mask `0000FFFFh`. Instance of the DMA object translation unit A has loaded. |
| `401044h` | DMA_A_CONTROL | RW | ? | Mask `FFF33000h`. Cached DMA object flags in the [DMA object's layout](nvidia-nv15-pfifo.md#dma-objects): adjustment 31:20, target 17:16, linear 13, page table present 12. |
| `401048h` | DMA_A_LIMIT | RW | ? | Cached limit. |
| `40104Ch` | DMA_A_TLB_PTE | RW | ? | Mask `FFFFF002h`. Cached page entry: page 31:12, write bit 1. |
| `401050h` | DMA_A_TLB_TAG | RW | ? | Mask `FFFFF000h`. Virtual page of the cached entry. |
| `401054h` | DMA_A_ADJ_OFFSET | RW | ? | Current offset including the adjustment. |
| `401058h` | DMA_A_OFFSET | RW | ? | Current physical address. |
| `40105Ch` | DMA_A_SIZE | RW | ? | Mask `01FFFFFFh`. Bytes remaining. |
| `401060h` | DMA_A_Y_SIZE | RW | ? | Mask `000007FFh`. Lines remaining. |
| `401080h`–`4010A0h` | DMA_B_* | RW | ? | Translation unit B, same layout at `+40h`. |

### Other offsets

envytools lists no other PGRAPH register on NV10 or NV15 in this range. Classes
`54h`/`55h` state registers that NV4 has at `MMIO 400590h`–`4005B4h` and `MMIO
400818h`–`400824h`, the NV4 vertex RAMs at `MMIO 400D00h`–`400DBCh` and the NV17
additions (`MMIO 4006B0h`, `MMIO 400A00h`–`400A10h`, `MMIO 400EACh`–`400EE0h`,
`MMIO 400838h`, `MMIO 40083Ch`) are not part of NV15.

## Notifiers

A notifier is a 16-byte record that PGRAPH writes into memory through the
object's notifier DMA object.

```text
 notifier DMA base + 16*n
 +00h +------------------------------------------+
      | PTIMER TIME_LOW (low 5 bits are zero)    |
 +04h +------------------------------------------+
      | PTIMER TIME_HIGH                         |
 +08h +------------------------------------------+
      | info32: written as 0                     |
 +0Ch +---------------------+--------------------+
      | info16: written 0   | status (+0Eh)      |
 +10h +---------------------+--------------------+
```

Record 0 at `+00h` is the ordinary notifier. Record 1 at `+10h` is the M2MF
buffer notifier of class `39h`. PGRAPH writes the timestamp first and the
status word last, so a reader that sees the status change sees a complete
record.

| Status (`notifier+0Eh`) | Meaning |
| --- | --- |
| `0000h` | Done, success. PGRAPH writes this. |
| `8000h` | Not written by PGRAPH. Drivers store it (or any nonzero value) before arming and wait for 0. |
| `4000h` | Protection fault (NVIDIA's class headers). The emulator writes it for an M2MF DMA fault. |
| `2000h` | Bad argument (NVIDIA's class headers). |

The two error values are the same bits as NV4's `NSTATUS` PROTECTION_FAULT (bit
14) and BAD_ARGUMENT (bit 13); NV4's INVALID_STATE (`1000h`) and STATE_IN_USE
(`0800h`) may also appear, but no source confirms them as notifier values.

Programming:

1. Create a writable DMA object (class `03h` or `3Dh`) covering at least 16
   bytes per record; a notifier record needs the write permission in its PTE.
   Keep the memory mapped and writable until the notifier has been written.
2. Bind it with method `0180h` on the object. PGRAPH stores its instance in
   word B bits 31:16. Class `30h` (null) unbinds it.
3. Write the sentinel to `notifier+0Eh`.
4. Arm with `0104h`: 0 writes the record only, 1 writes it and raises the
   NOTIFY interrupt (WRITE_AND_AWAKEN). Any other value is invalid on NV4 and
   later. PGRAPH sets `NOTIFY` bit 16 and copies the value's bit 0 to bit 20.
5. Send the next method. It runs, and then PGRAPH writes the record, clears
   `NOTIFY` bit 16 and, for value 1, sets `INTR` bit 0 and `NSOURCE` bit 0 and
   latches that method in `TRAPPED_ADDR`/`TRAPPED_DATA`. Method `0100h` (NOP)
   does nothing else, so `0104h` followed by `0100h` is the usual way to fence.
6. Poll `notifier+0Eh` for zero, or wait for the interrupt and acknowledge it by
   writing 1 to `INTR`.

```text
 driver                       PGRAPH                          memory / CPU
 ------                       ------                          ------------
 0180h: bind notifier DMA --> word B[31:16] = instance
 status +0Eh = 8000h ----------------------------------------> pending
 0104h: arm (write+awaken) -> NOTIFY ARMED, bit 20 set
 next method ---------------> execute it, then write -------> +0: PTIMER time
                                                              +0Eh: status 0
                              clear ARMED, keep bit 20
                              INTR NOTIFY, NSOURCE bit 0 ---> handler reads
                              TRAPPED_ADDR/DATA = command     TRAPPED words,
                                                              acks 400100h
```

The record takes the time from PTIMER's TIME_LOW and TIME_HIGH, TIME_LOW
first with its five low zero bits, then TIME_HIGH, then zeros, then the status.
PGRAPH resolves the notifier DMA address before it accepts the method that
completes the notifier. If that method starts drawing, the record and the
interrupt follow the drawing.

Errors (envytools): `0104h` with no notifier DMA bound, or a DMA lookup
failure, is a state error; `0104h` while `NOTIFY` bit 16 is already set raises
DOUBLE_NOTIFY (`NSOURCE` bit 12); a value other than 0 or 1 is invalid.
envytools' class overview also lists CTXSW_NOTIFY, for a subchannel switch or
bind while a notifier is pending, without saying which chips report it.

M2MF (`39h:0328h`) always writes record 1 when a transfer finishes, so class
`39h` needs a notifier DMA object even when nobody waits. With `0328h=1` it
also raises `INTR` bit 16 (BUFFER_NOTIFY).

## Interrupts and error handling

PGRAPH raises an interrupt by setting a bit in `INTR`. PMC bit 12 follows
`INTR & INTR_EN`, and `PMC_INTR_EN` bit 0 routes it to INTA (see the
[bus chapter](nvidia-nv15-bus.md)). For causes that stop PGRAPH, it latches the
method in `TRAPPED_ADDR`/`TRAPPED_DATA` and clears FIFO access, so later methods
of every channel wait. After CONTEXT_SWITCH the method executes once access
returns; after MISSING_HW and ERROR it is consumed, and the driver performs it
in software if it should have an effect.

```text
 PGRAPH interrupt (PMC_INTR bit 12)
        |
        v
 read INTR, NSOURCE, NSTATUS, TRAPPED_ADDR, TRAPPED_DATA, NOTIFY
 channel = ADDR[24:20], subchannel = ADDR[18:16], method = ADDR[12:2]*4
 class = CTX_CACHE_A[subchannel] & FFh
        |
        +-- NOTIFY (bit 0) -------------> wake the waiter of that channel
        +-- MISSING_HW (bit 4) ---------> emulate the trapped method
        +-- CONTEXT_SWITCH (bit 12) ----> save the loaded context, load the
        |                                 context of ADDR[24:20]
        +-- bit 13 ---------------------> reload 3D state, update STATE3D
        +-- BUFFER_NOTIFY (bit 16) -----> wake the M2MF waiter
        +-- ERROR (bit 20) -------------> ILLEGAL_MTHD: run a software method
        |                                 otherwise log class, method, data,
        |                                 NSOURCE, NSTATUS
        v
 write the handled bits to INTR (400100h), then 1 to FIFO (400720h)
```

| Cause | What the driver must do |
| --- | --- |
| NOTIFY, bit 0 | Signal the waiting thread. `NOTIFY` bit 20 still shows that the completed request asked for the interrupt. Clear bit 0. |
| MISSING_HW, bit 4 | The method's trap bit is set in the object's word T. Perform the method in software, using `TRAPPED_DATA`, then clear bit 4 and set FIFO access. PGRAPH does not re-execute the method. |
| CONTEXT_SWITCH, bit 12 | Save the loaded channel's context, load the channel in `TRAPPED_ADDR[24:20]`, set `CTX_USER` and `CTX_CONTROL` bit 16, clear bit 12 and set FIFO access. The method then executes. |
| bit 13 | (envytools model, `DEBUG_3` bit 27) Load the 3D state of the current object and update `STATE3D`, then clear the bit and set FIFO access. |
| BUFFER_NOTIFY, bit 16 | Signal the M2MF waiter and clear the bit. |
| ERROR, bit 20 | Read `NSOURCE`. For ILLEGAL_MTHD, run the driver's software method if it has one for this class and method; otherwise report the error. Clear the bit and set FIFO access; the faulting method is dropped. |
| bits 8, 9, 10, 24 | Not documented for NV15. Log and clear. NVIDIA's drivers keep bit 24 masked while they stop PGRAPH and clear it when they restart ([INTR](#interrupts) bit 24). |

nouveau's NV10-family handler follows this table: it treats ERROR with
ILLEGAL_MTHD as a software method, performs the context switch for bit 12, then
writes the remaining bits back to `INTR` and writes 1 to `MMIO 400720h`.

NVIDIA's NV10-family handler (45.23; the 71.x drivers test the same bits)
does the same, in this order:

1. Read `INTR`, `TRAPPED_ADDR`, word B (notifier instance), the class from
   `CTX_SWITCH_A[7:0]`, `TRAPPED_DATA`, `CTX_SWITCH_I` and `NSOURCE`. It never
   writes `NSOURCE`. The 45.23 handler does not read `NSTATUS`; the 71.x
   drivers read it and `TRAPPED_DATA_HIGH` too.
2. CONTEXT_SWITCH: write `1000h` to `INTR` first, wait up to 1 s for
   `STATUS` = 0, then switch to channel `TRAPPED_ADDR[24:20]`.
3. MISSING_HW: run the software method; on success write `10h` to `INTR`.
4. NOTIFY or ERROR with `NSOURCE` bit 6: run the software method and write
   back bit 0 if it is set, otherwise bit 20. Either bit works with this
   handler.
5. `NSOURCE` DATA_ERROR from Celsius `0230h`/`0234h` (classes `56h`,
   `96h`) whose data has any of bits 31:19 set: write data[31:16] into
   bits 31:16 of `MMIO 400E20h`/`400E24h`, keeping bits 15:0, and drop the
   error. 3.68, 5.32 and 6.50 have no such step: the method is dropped.
6. Write every remaining bit back to `INTR`, report other `NSOURCE` causes
   to the client, handle BUFFER_NOTIFY, then write 1 to `MMIO 400720h`.

What the client sees of a reported error differs by driver (nvclass pgraph
suite on every chip, traced): under 3.68, 5.32 and 6.50 its channel goes on,
under 71.84, 71.89, 72.14 and Linux 71.86.15 the RM stops it. BUFFER_NOTIFY
is cleared (`INTR` = `10000h`) and the channel goes on under all of them.
3.68, 5.32 and 6.50 write back `INTR` bit 10 with bit 20 (`00100400h`) when
a Celsius vertex DMA bind of a context object raises both (nvclass
`pg-celsius-vtx-dma`).

### Software methods

Some methods have no hardware: the class defines them, but PGRAPH reports them
as ILLEGAL_MTHD and the driver performs them. Known cases on the NV10 family:

| Class | Methods | Driver action |
| --- | --- | --- |
| `56h`, `96h` | `072Ch`–`0734h` | NVIDIA's NV10 driver writes the three data words to PIPE `6A80h`–`6A88h` through `PIPE_ADDRESS`/`PIPE_DATA`. |
| `56h`, `96h` | `1638h`–`1644h` | NVIDIA's RM keeps the four words and on `1644h` loads them into PIPE `6790h`, the viewport translation, as `1648h` does below (`nvHalGrSetViewportOffset_NV10`). On NV17 (`99h`), nouveau stores them as the LMA window and loads it into PIPE `6790h` on `1644h`. |
| `56h`, `96h` | `1648h`–`1654h` | `nvHalGrSetViewportOffsetBased_NV10` keeps the four words and on `1654h` loads them into PIPE `64D0h`, the bypass offset (transform row `0Dh`), then moves the vertices under assembly (PIPE `0200h`) by the change and pushes them again in bypass, saving and restoring PIPE `0040h`, `4400h`, `64C0h`, `6A80h` and `6AB0h` around it. The 45.23 GL ICD sends them. |
| `56h` | `1628h`–`1630h` | `nvHalGrSetMaterialEmission_NV10` writes each word to PIPE `6AA0h`–`6AA8h`, the material factor (light row `2Ah`); class `56h`'s own `03A8h`–`03B0h` are warnings. The 3.68 and 45.23 GL ICDs send them. |
| `56h`, `96h` | `010Ch` | Data 6 (1 with a DMA object) saves `MMIO 400E70h`–`400E78h`, `400E80h`, `400F48h` and PIPE `4400h` (32 words), `0200h` (48), `0040h` (4), `0000h` (16) and `653Ch` to the RM's memory; 7 (2) writes them back (`nvHalGrGetState_NV10`, `nvHalGrPutState_NV10`). The GL ICDs send 6 and 7. |
| `99h` (NV17 only) | `1658h` | nouveau sets `DEBUG_4` bit 8 and `MMIO 4006B0h` bit 27 (LMA enable). |

A driver can also make any method a software method by setting its trap bit in
the object's word T; that raises MISSING_HW instead of ERROR.

Which methods an RM performs is its own table, a class and method ranges.
The 5.32 (Windows 98) and 6.50 (Windows 2000/XP) RMs list only `010Ch` and
`072Ch` for `56h`, `96h` and `1196h`, and `1628h` for `56h`: no `1638h` or
`1648h`, which neither version's drivers send. Both read the trap as
hardware reports it (`INTR` bit 20, `NSOURCE` bit 6, `TRAPPED_ADDR`/`DATA`,
the class from `40014Ch` and the instance from `400158h`). 6.50 then
acknowledges an unlisted method and drops it. 5.32 looks the object's class
up in its own method table and sends the method back through PFIFO CACHE0
(`3004h`, `3010h`, `3058h`, `3080h`, `3100h`/`3104h`, `PULL0` on) and waits
for `3014h` bit 4 (empty), with PGRAPH's FIFO access (`400720h`) still off.
The emulation does not model the NV4-family CACHE0, so the RM waits for
ever; on hardware the entry would trap again if it reached PGRAPH at all
(not measured). Of the traced Windows 98 runs only this one writes `3100h`.

## Context switching

PGRAPH holds the context of one channel. Three mechanisms keep it right:

| Level | Done by | How |
| --- | --- | --- |
| Object binding | Hardware | Method `0000h` loads the object into the subchannel cache. |
| Subchannel switch | Hardware | A method on another subchannel copies that subchannel's cache words to the active words. |
| Channel switch | Driver | PGRAPH detects a method for another channel and raises CONTEXT_SWITCH; the driver saves and restores the whole context through MMIO. |

PFIFO switches its own channel state (RAMFC) independently; see the
[PFIFO chapter](nvidia-nv15-pfifo.md).

### Channel switch sequence

```text
 PFIFO puller             PGRAPH                      driver interrupt handler
 ------------             ------                      ------------------------
 method, channel B -----> current channel is A
                          INTR bit 12, FIFO access 0,
                          hold the entry ------------> read TRAPPED_ADDR/DATA
                          <-------------------------- ack 400100h bit 12
                                                      wait for STATUS = 0
                                                      save A through MMIO
                                                      CTX_CONTROL = 10000000h
                                                      restore B through MMIO:
                                                        context 40014Ch-4001FCh
                                                        surfaces, clip, ROP
                                                        PIPE 400F50h/54h
                                                        DMA instances 400F4Ch
                                                        bundles 400E00h-400EA8h
                          <-------------------------- stage the 018Ch bind at
                                                        400764h/768h
                          staged bind runs <--------- FIFO access 1, then 0
                                                      CTX_CONTROL = 10010100h
                                                      CTX_USER[28:24] = B
                          <-------------------------- FIFO access = 1
 entry retires <--------- method for B executes
```

nouveau acknowledges the interrupt before it saves anything and writes FIFO
access 1 and then 0 right after staging the bind. The staged bind must retire
while ordinary PFIFO pulls are stopped. Because PGRAPH executes a valid stage-2
method before it takes the next queued method, staging the bind and then setting
FIFO access once at the end also works. Either way the driver can confirm the
bind by polling `MMIO 400F4Ch[15:0]` for the new vertex DMA instance; it must
change before queued vertex fetches run.

NVIDIA's drivers (45.23, 71.84, 71.89) switch the same way: acknowledge bit
12, wait for `STATUS` = 0, save the old channel, write
`CTX_CONTROL = 10000000h` and `CTX_USER |= 1F000000h`, restore the new one,
write `CTX_CONTROL = 10010100h`, put the channel in `CTX_USER[28:24]`, clear
`FFINTFC_ST2` bits 29:28, and write FIFO access 1 once `INTR` reads 0. Two
additions: they pulse `DEBUG_0` right before the restore (see
[Debug and configuration](#debug-and-configuration)), and 45.23 then rewrites
the eight PGRAPH tile regions (TLIMIT, TSIZE, TILE) before the context
registers.

### What to save and restore

nouveau saves and restores these registers for each NV10/NV15 channel, in this
order. NVIDIA's drivers (45.23, 71.84) use exactly the same list and order,
reading every register on save, so each one must read back what was written
or what methods stored:

| Group | Registers |
| --- | --- |
| Object words | `CTX_SWITCH_A`–`_T` (`MMIO 40014Ch`–`40015Ch`), `CTX_CACHE` (`MMIO 400160h`–`4001FCh`), `CTX_USER` |
| M2MF | `MMIO 401000h`–`40100Ch`, `DMA_PITCH` `MMIO 400770h` |
| Surfaces | `BOFFSET`, `BBASE`, `BLIMIT` for slots 0–5, `BPITCH` 0–4, `SURFACE` `MMIO 400710h`, `STATE` `MMIO 400714h`, `BSWIZZLE2`, `BSWIZZLE5`, `BPIXEL` `MMIO 400724h`, `NOTIFY` `MMIO 400718h` |
| Pattern and ROP | `PATT_COLOR0/1`, `PATT_COLORRAM` `MMIO 400900h`–`4009FCh`, `PATTERN` `MMIO 400808h`/`40080Ch`, `PATTERN_SHAPE`, `MONO_COLOR0`, `ROP3`, `CHROMA`, `BETA_AND`, `BETA_PREMULT` |
| Celsius bundle | `MMIO 400E70h`–`400E8Ch`, `MMIO 400EA0h`–`400EA8h`, `MMIO 400E90h`–`400E9Ch` |
| Window clip | `MMIO 400F00h`–`400F3Ch` |
| Celsius global | `XFMODE0`, `XFMODE1`, `GLOBALSTATE0`, `GLOBALSTATE1` (`MMIO 400F40h`–`400F4Ch`) |
| 2D | `STORED_FMT`, `SOURCE_COLOR`, `ABS_X_RAM`, `ABS_Y_RAM` (32 words each), user clip `MMIO 40053Ch`–`400548h`, Celsius target clip `MMIO 400550h`–`40055Ch`, object clip `MMIO 400560h`–`40056Ch`, `ABS_ICLIP`, `XY_LOGIC_MISC0`–`3`, `CLIPX/CLIPY` |
| Combiners and textures | `MMIO 400E40h`–`400E6Ch`, `MMIO 400E00h`–`400E3Ch` |
| Last | `PASSTHRU_0`–`2`, `DIMX_TEXTURE`, `WDIMX_TEXTURE`, `DVD_COLORFMT`, `SCALED_FORMAT`, `MISC24_0`–`2`, `X_MISC`, `Y_MISC`, `VALID1`, `VALID2` |

Rules for the restore:

- Keep FIFO access off: cache writes are ignored while it is on.
- Write the surface offsets, bases and limits before the pitches and
  `CTX_VALID`, and `VALID1`/`VALID2` last, because writing offsets and pitches
  sets `VALID1` bits.
- Save and restore bundle registers in their MMIO encoding.
- Global state is not per channel: `INTR`, `INTR_EN`, `DEBUG_0`–`_4` and the
  tile registers stay as they are.

6.50 keeps a freed channel's saved context: a channel opened next on the same
ID gets it back. After nvclass `pg-notify-in-use` left a Celsius warning
armed and the channel was freed, the new channel's first switch wrote
`NOTIFY = 01000000h`, and its notifier binds raised NOTIFY_IN_USE.

PIPE is saved and restored separately; NVIDIA's 71.84 driver uses the same
ranges, order and restore steps as nouveau. nouveau saves, in order: `4400h` (32
words), `0200h` (48), `6400h` (236), `6800h` (188), `6C00h` (12), `7000h` (76),
`7400h` (48), `7800h` (48), `0040h` (4), `0000h` (16). Its restore is:

1. Wait for `STATUS` = 0.
2. Save `XFMODE0`/`XFMODE1`, then write `XFMODE0 = 10000000h`, `XFMODE1 = 0`.
3. PIPE `64C0h`: four `3F800000h` (1.0) then four 0. PIPE `6AB0h`: three
   `3F800000h`. PIPE `6A80h`: three 0. PIPE `0040h`: `00000008h`.
4. Restore PIPE `0200h`, wait for idle, restore `XFMODE0`/`XFMODE1`.
5. Restore `6400h`, `6800h`, `6C00h`, `7000h`, `7400h`, `7800h`, `4400h`,
   `0000h`, `0040h`, and wait for idle.

A new channel starts from nouveau's defaults: `MMIO 400E88h = 08000000h`,
`MMIO 400E9Ch = 4B7FFFFFh`, `XY_LOGIC_MISC0 = 0001FFFFh`,
`MMIO 400E10h`/`400E14h = 00001000h`, `MMIO 400E30h`/`400E34h = 00080008h`,
`CTX_USER = channel << 24`, and a PIPE image that is zero except for a few
constants in `6400h`–`6C2Fh` and `7000h`–`712Fh` (`nv10_gr_create_pipe`).
NVIDIA's 45.23 driver seeds a new channel with the same `400E88h`, `400E9Ch`,
`400E10h`/`14h` and `400E30h`/`34h` values but leaves `XY_LOGIC_MISC0` at 0.

### The resource manager's copy of a channel

NVIDIA's RMs keep each channel's context in their own memory (5244 bytes on
3.68, 5144 on 5.32 and 6.50) and save and load it at every switch, the PIPE
ranges only for a channel that holds a 3D object. Making a 3D object (`56h`,
`96h`; `94h` and `95h` on the NV10 family) clears that copy and seeds the
class's defaults in it (`nvHalGrInitCelsius_NV10`, `nvHalGrInitDx5_NV10`):
for Celsius the PIPE values of
[nouveau's initial context](nvidia-nv15-celsius.md#pipe-map), among them
transform rows `35h`–`37h` and `3Ah`, which no method writes.

6.50's copy holds `400E00h`–`400EA8h`, `400F40h`–`400F4Ch` and, of PIPE,
`4400h` (32 words), `6400h`–`7800h`, `0040h` and `0000h` for every channel
with a 3D object, and `0200h` (48 words) or, for a channel with a `94h` or
`95h` object, `0800h` (256 words), where those classes keep their vertices.
An XP 6.50 trace addresses `0800h` at about half the switches and writes
its 256 words back on the load.

3.68, 5.32 and 6.50 leave the copy for the channel's next load. If the channel
holds PGRAPH when the object is made, the next save reads the PIPE over the
seeds first, and the channel keeps what PGRAPH held: the last loaded channel's
PIPE, or with none the chip's contents. Traced on 3.68, 5.32 and 6.50 (nvclass
with 2D cases before the Celsius ones on the same channel): the save after the
`96h` object reads 0 for transform rows `34h`–`38h` and `3Ah`, every later load
writes 0 back, and fog from a plane (factor `k0 × row 36h Z` lost) and vertex
weighting (`k` = 0) come out wrong. The 71.84 RM saves, resets and reloads a
channel that holds PGRAPH right away, so the seeds reach the chip either way.

The clear covers the whole copy, and 6.50's load writes all of it back: the
subchannel cache (`CTX_CACHE1`–`5`), `CTX_SWITCH1`–`5` and the 2D state. A
channel whose copy reaches the chip finds every object bound before the 3D
object at class 0 and its surfaces reset. Traced on 3.68 and 6.50: with a
`94h` object made while another channel held PGRAPH, the next methods on the
`5Eh` subchannel bound before it raised ILLEGAL_MTHD one by one. The model
held the NOP of the case's sync in CACHE1 with no interrupt, and 3.68's guest
hung on it (8166 interrupts, all vblank); it now takes the NOP.
A program that needs the seeds makes its 3D objects while another channel holds
PGRAPH, then binds and sets what it uses; nvclass does for `56h` and `96h`.

### The staged method

Celsius method `018Ch` (vertex DMA) changes internal state that MMIO cannot
restore, so the driver re-sends it through PGRAPH's stage-2 method register.
The stage holds one method with its channel, subchannel and already resolved
data, and PGRAPH executes it before any queued method once FIFO access is set.

```text
 driver                                        PGRAPH
 ------                                        ------
 find the Celsius subchannel s:
   CTX_CACHE_A[s] & FFFh in {56h, 96h}
 save CTX_USER, CTX_SWITCH_A-_T,
   ST2, ST2_DL, ST2_DH, FIFO_PTR, queue
 CTX_SWITCH_A-_T = CTX_CACHE[s] ------------> active object = Celsius
 CTX_USER[15:13] = s
 FIFO_PTR = 0
 ST2 = 2C000000h | c << 20 | s << 16 | 18Ch
 ST2_DL = vertex DMA instance --------------> stage 2 valid (bit 26)
 CTX_CONTROL |= 00010000h
 FIFO access 1, then 0 ---------------------> run 018Ch, clear bit 26,
                                              400F4Ch[15:0] = instance
 restore queue, FIFO_PTR, ST2, ST2_DL,
   ST2_DH, CTX_SWITCH_A-_T, CTX_USER
```

NVIDIA's NV10-family code (45.23, 71.89) stages `018Ch` with the same
`2C000000h` form and polls `MMIO 400F4Ch`. Around the stage it also saves and
clears `NOTIFY` bit 16 and `DEBUG_3` bit 8 and writes `01000000h` to `INTR`,
and restores both bits afterwards. It can stage a NOP (`0100h`) with a marker
data word instead, and then polls `TRAPPED_ADDR`/`TRAPPED_DATA` until they
show it. None of the traced workloads reached this path.

nouveau takes the instance from `GLOBALSTATE1[15:0]` (`MMIO 400F4Ch`) saved with
the context and skips the step when it is 0 or no Celsius object is bound. It
also saves 24 words at `MMIO 4007A0h`; on NV10 and NV15 the queue is at `MMIO
400730h`–`40075Ch`.

## Flip indices

NV15 adds two banks of flip indices to `SURF_TYPE` (`MMIO 400710h`). Each bank
has a write index, a read index and a modulus, three bits each. Class `9Fh`
uses the 2D bank (bits 18:8) and class `96h` the Celsius bank (bits 30:20). They
let the command stream wait until the display has moved off a buffer without a
CPU round trip.

| Bank | Write | Read | Modulus | Methods | CPU read increment |
| --- | --- | --- | --- | --- | --- |
| 2D (`9Fh`) | 10:8 | 14:12 | 18:16 | `0120h`–`0134h` | `MMIO 40071Ch` bit 0 |
| Celsius (`96h`) | 22:20 | 26:24 | 30:28 | `0120h`–`0130h` | `MMIO 40071Ch` bit 1 |

| Method | Effect on the class's bank |
| --- | --- |
| `0120h` | Set the read index (data 0–7). |
| `0124h` | Set the write index. |
| `0128h` | Set the modulus. |
| `012Ch` | Write index + 1, wrapping to 0 when it reaches the modulus. |
| `0130h` | With data 0, stall the FIFO while read index equals write index. |
| `0134h` (`9Fh`) | With data 0 (head 0), read index + 1 with the same wrap at the head's next vertical blank. |

envytools names `0120h` FLIP_WRITE and `0124h` FLIP_READ, but its model sets the
same bit fields as the table above: `0120h` writes bits 26:24 (Celsius bank),
`0124h` bits 22:20, and `012Ch` increments bits 22:20.

NVIDIA's drivers settle which field is the read (display) index. Their
Direct3D drivers (45.23, 71.84) program `96h:0120h = 0`, `0124h = 1` and
`0128h = 2` or 3; the OpenGL driver (71.89, XP) programs `96h` and `9Fh` the
same way. Each frame they send `96h:012Ch`, then `0130h = 0`. At the flip
the CPU writes PCRTC START and then writes `40071Ch` with bit 1 set (71.84
first polls `MMIO 600808h` until it changes). When that channel is not
loaded, the resource manager instead sets bits 26:24 of its saved `SURF_TYPE` to
(bits 26:24 + 1) mod bits 30:28, leaving them unchanged when the modulus is 0.
So the CPU advances bits 26:24, the field envytools' model writes with
`0120h`: bits 26:24 are the read index, as the table above says, and
envytools' two names are swapped. No traced driver sets `40071Ch` bit 0.
Linux 71.86's X driver syncs an Xv blit to the vertical blank on `9Fh`
(`_nv000906X` sets `0120h`–`0128h` to 0, 1, 2; `_nv000487X` sends `012Ch`,
`0134h = 0`, `0100h`, `0130h` before each blit), and Win98 5.32's OpenGL
swaps by blit the same way (`sub_696461A0`). After `012Ch` the indices are
equal, so `0130h` holds until `0134h`'s advance: a wait for the next vblank,
which the attribute's name (XV_SYNC_TO_VBLANK) asks for. envytools leaves
`0134h` untested, so the vblank timing rests on those drivers.

```text
 driver                      PGRAPH (96h or 9Fh)             PCRTC
 ------                      -------------------             -----
 0120h-0128h -------------> read, write, modulo
 draw to the back buffer --> render
 012Ch -------------------> write index + 1
 0130h = 0 ---------------> FIFO waits while read == write
 START = shown buffer -----------------------------------> latched (HSYNC mode)
 40071Ch = 2 (Celsius) or
 9Fh 0134h = 0 (2D), at
 the next vblank ---------> read index + 1, waiter retires
```

NVIDIA's drivers write START before advancing the read index, as drawn.

## Programming sequences

### Initialisation

nouveau's NV10/NV15 initialisation after enabling PMC bit 12:

| Step | Write |
| --- | --- |
| 1 | `INTR = FFFFFFFFh` (clear), `INTR_EN = FFFFFFFFh` |
| 2 | `DEBUG_0 = FFFFFFFFh`, then `DEBUG_0 = 00000000h` |
| 3 | `DEBUG_1 = 00118700h`, `DEBUG_2 = 25F92AD9h`, `DEBUG_3 = F5DE0830h`, `DEBUG_4 = 0` |
| 4 | `CTX_SWITCH_A`–`_T = 0`, `STATE (400714h) = FFFFFFFFh` |
| 5 | `CTX_USER[31:24] = 1Fh` (no channel loaded) |
| 6 | `CTX_CONTROL = 10000100h` |
| 7 | `FFINTFC_ST2 = 08000000h` |
| 8 | Program the PGRAPH tile regions to match PFB, with PFIFO paused. |
| 9 | `FIFO (400720h) = 1`. Not in nouveau's init; see below. |

PGRAPH takes no method, and so cannot raise CONTEXT_SWITCH, until FIFO access
is 1. nouveau's init never writes `MMIO 400720h`: it writes 1 only at the end
of its interrupt handler and when it tears a channel down, so it relies on
FIFO access being 1 after the PMC reset. No source gives that reset value.
xf86-video-nv's NV10-family setup writes `FIFO = 1` itself, after
`INTR_EN = 0`, `INTR = FFFFFFFFh`, `CTX_CONTROL = 10010100h` and
`STATE = FFFFFFFFh`. A driver should therefore write step 9 explicitly.

NVIDIA's drivers (45.23, 71.84, 71.89) also write FIFO access explicitly.
Their sequence after enabling PMC:

| Step | Write |
| --- | --- |
| 1 | `INTR = FFFFFFFFh`, `FIFO = 0` |
| 2 | `DEBUG_1 = 1`, `DEBUG_0 = 1`, set `DEBUG_1` bit 4, `DEBUG_0 = 0`, `DEBUG_1 = 00118700h`, `DEBUG_2 = 25FD2AD9h`, `DEBUG_3 = F5DE0830h`, `DEBUG_4 = 0` |
| 3 | The eight tile regions (TLIMIT, TSIZE, TILE each) |
| 4 | `CTX_SWITCH_A`, `_B`, `_C`, `_I` = 0, `CTX_CONTROL = 10000000h`, `FFINTFC_ST2 = 08000000h` |
| 5 | Stop PGRAPH (`INTR` bit 24 row above), ending with FIFO access 0 |
| 6 | Set `CTX_USER[28:24]` to `1Fh`, `CTX_CONTROL = 10000100h`, `FFINTFC_ST2 = 08000000h` |
| 7 | Restart: `DEBUG_3` bit 8 cleared, `INTR = 01000000h`, FIFO access 1 |
| 8 | `INTR = FFFFFFFFh`, `INTR_EN = FFFFFFFFh` |

They do not write `STATE` (`MMIO 400714h`) at init.

The first method of any channel then raises CONTEXT_SWITCH, and the handler
loads that channel. A simpler single-channel setup, used by the repository's
probes, writes `CTX_USER = channel << 24`, `CTX_CONTROL = 10010000h` and
`FIFO = 1` before the first method.

### Worked example: bind an object and complete a notifier

This is the `--notify-event` probe ([Verify](#verify)) with
`--nv15 --notify-timestamp`. Channel 0 is a DMA channel with RAMHT at
`PRAMIN 10000h` (`MMIO 002210h = 03020100h`: SIZE 2, so the
[RAMHT hash](nvidia-nv15-pfifo.md#ramht) uses 11 bits). All values are
hexadecimal.

| Item | Value |
| --- | --- |
| RAMHT handle `900Dh` | slot `1Fh` (`PRAMIN 100F8h`); context `8001147Ah`: valid, channel 0, engine 1 (PGRAPH), instance `147Ah` |
| RAMHT handle `9001h` | slot `13h` (`PRAMIN 10098h`); context `80001462h`: valid, channel 0, engine 0, instance `1462h`. A DMA object's entry uses engine 0, as nouveau's do; the `0180h` translation ignores the engine. |
| `PRAMIN 147A0h` | `00000019h`: class `19h` (clip); `+4`, `+8`, `+0Ch` zero |
| `PRAMIN 14620h` | `05021003h`: class `003h` (write DMA), P (bit 12, page table present), paged (bit 13 clear), target 2 (PCI), adjustment `050h` |
| `PRAMIN 14624h`, `14628h` | limit `0000000Fh`; PTE `0000A227h` (page `A000h`, present, writable) |
| Record | physical `A000h + 050h = A050h`; status at `A05Eh` set to `FFFFh` first |
| PGRAPH | `CTX_USER = 0`, `CTX_CONTROL = 10010000h`, `FIFO = 1`; PTIMER stopped with `MMIO 009200h = 0`, `TIME_LOW = 13579BC0h`, `TIME_HIGH = 12345678h` |
| Pushbuffer | `00046000h 0000900Dh` (bind on subchannel 3), `00046180h 00009001h` (notifier DMA), `00046104h 00000001h` (arm, awaken), `00046100h 00000000h` (NOP) |

Results to check:

| After | Register or memory | Value |
| --- | --- | --- |
| bind | `CTX_SWITCH_A`, `CTX_SWITCH_I`, `CTX_USER` | `00000019h`, `0000147Ah`, `00006000h` |
| `0180h` | `CTX_SWITCH_B`, `PRAMIN 147A4h` | `14620000h`, `14620000h` |
| `0104h` | `NOTIFY` (`MMIO 400718h`) | `00110000h` |
| `0100h` | `A050h`, `A054h` | `13579BC0h`, `12345678h` |
| `0100h` | `A058h`–`A05Dh`, `A05Eh` | zero, `0000h` |
| `0100h` | `NOTIFY`, `INTR`, `NSOURCE` | `00100000h`, `00000001h`, `00000001h` |
| `0100h` | `TRAPPED_ADDR`, `TRAPPED_DATA` | `00030100h` (channel 0, subchannel 3, method `0100h`), `00000000h` |
| ack `INTR = 1` | `INTR` | `00000000h` |

The variant `--notify-method` replaces the NOP with `19h:0300h = 00020001h`.
The clip method completes the notifier itself: `TRAPPED_ADDR = 00030300h`,
`TRAPPED_DATA = 00020001h`.

### Worked example: context-switch interrupt

The `--graph-context` probe with `--nv15` binds a class `42h` object whose
`+0Ch` word is `01234567h` (instance `1477h`, handle `900Ah`, RAMHT context
`80011477h`) on channel 0, subchannel 1 (`00042000h 0000900Ah`), while
`CTX_USER = 0F000000h` says channel 15 is loaded.

| Step | Value |
| --- | --- |
| PGRAPH stops | `INTR` bit 12 set, `TRAPPED_ADDR = 00010000h` (channel 0, subchannel 1, method 0), FIFO access 0 |
| Driver loads channel 0 | `CTX_USER = 00000000h`, `CTX_CONTROL = 10010000h` |
| Driver acknowledges | `INTR = 00001000h`, then `FIFO = 1` |
| Method executes | `CTX_SWITCH_A[15:0] = 0042h`, `CTX_SWITCH_T = 01234567h` |

### Worked example: flip indices

The `--nv15-flip-index` probe writes `SURF_TYPE = 21131400h`: Celsius modulus
2, read 1, write 1; 2D modulus 3, read 1, write 4; type 0. Then, on a class
`96h` subchannel:

| Step | `SURF_TYPE` | Why |
| --- | --- | --- |
| `0130h = 0`, then `0128h = 3` queued | `21131400h` | Read equals write: the FIFO stalls, `0128h` waits behind it. |
| `MMIO 40071Ch = 2` | `30131400h` | Celsius read 1 + 1 = 2 reaches the modulus 2 and wraps to 0; the wait ends and `0128h` sets the modulus to 3. |
| `0120h = 1`, `0124h = 2` | `31231400h` | Read 1, write 2. |
| `012Ch` | `31031400h` | Write 2 + 1 = 3 reaches the modulus and wraps to 0. |
| `012Ch` | `31131400h` | Write 1. The 2D bank never changed. |

## Verify

The [firmware probe](../../tests/video/nv4_bios_smoke.py) and its
[assembly](../../tests/video/nv4_bios_smoke.asm) check PGRAPH control with
`--nv15` plus one of:

| Flag | Checks |
| --- | --- |
| `--notify`, `--notify-event`, `--notify-method`, `--notify-timestamp` | Notifier record, interrupt source, latched command, timestamp |
| `--graph-context`, `--graph-reset`, `--ctx-instance` | Context-switch interrupt and bind, PMC reset of PGRAPH, instance masks |
| `--graph-software`, `--celsius-software`, `--celsius-software-window` | Software-method traps |
| `--surface2d` | Surface format, pitch, base and limit readback |
| `--nv15-flip-index`, `--nv15-blit` | Flip banks, `0130h` wait, `MMIO 40071Ch` |
| `--pgraph-tile` | PGRAPH tile registers and reset |
| `--pgraph-timing`, `--celsius-timing` | `STATUS` busy interval |
| `--m2mf-context`, `--m2mf-protection` | M2MF registers and the notifier after a DMA fault |
| `--celsius-pipe`, `--celsius-pipe-array`, `--celsius-pipe-vertex-state`, `--celsius-pipe-components`, `--celsius-array` | PIPE access and `MMIO 400F4Ch` |
| `--cache-pull-engine` | PFIFO software traps around PGRAPH bindings |

`--graph-software` leaves `DEBUG_3` at reset, so `5Fh`'s clip bind (`0188h`)
is an invalid method on every chip; the other probes set `DEBUG_3` bits 29 and
30 as the drivers do. `--celsius-timing` fails (`S!:`) with the
drawing charge off (see below): `STATUS` reads idle right after the triangle.
`--pgraph-timing` fails (`S!"z`) for the same reason: the 2D rectangle leaves
`STATUS` idle at once, where the probe expects it busy while the rectangle is
in flight.

## Model choices

The emulator ([`vid_nv_pgraph.c`](../../src/video/nvidia/vid_nv_pgraph.c)) makes these choices
where no NV15 measurement exists:

- `FIFO` (`400720h`) resets to 1, method access on (`graph_fifo_access_reset`),
  as on NV4, NV5 and NV10. nouveau (Linux 3.2, Debian 7) never writes it in
  its NV10-family PGRAPH init, only in its context-switch and error paths
  (`nv10_graph.c`); with access off its kernel channel stopped at the 127th
  method on the GeForce2 GTS, fbcon logged "GPU lockup" and X hung.

- It decodes PGRAPH at `MMIO 400000h`–`4010A3h` and keeps these registers:
  `DEBUG_0`–`DEBUG_4` (their writable bits), `INTR`, `NSTATUS` and `NSOURCE`
  (read only), `INTR_EN`, `CTX_CONTROL`,
  `CTX_USER`, the active and cached context words, `MMIO 400434h`/`4004B4h` (a
  clip vertex kept at vertex index 13), `VALID1`, the user and object clip,
  `ROP3`, `BETA_PREMULT`, the surface registers `MMIO 400640h`–`4006A0h`,
  `STATUS` bit 0, `TRAPPED_ADDR`/`DATA`, `SURF_TYPE`, `CTX_VALID`, `NOTIFY`,
  `MMIO 40071Ch`, `FIFO`, `BPIXEL`, `FFINTFC_ST2`/`_DL`, `DMA_PITCH`, the
  pattern registers `MMIO 400800h`–`400814h`, `STORED_FMT`, `PATT_COLORRAM`, the
  tile registers, the bundle registers `MMIO 400E00h`–`400E84h`, the transform
  mode words and `CONFIG_C` `MMIO 400F40h`–`400F48h`, `MMIO 400F4Ch`, PIPE,
  `MMIO 401000h`–`40100Ch`, the Celsius
  target clip `MMIO 400550h`–`40055Ch`, and the 2D context words the driver
  saves with each channel: the vertex RAM, `MMIO 400500h`–`400584h`,
  `400600h`–`40060Ch` and `DMA_PITCH`, `DVD_COLORFMT` and `SCALED_FORMAT`
  (`400760h`–`400768h` on NV4 and NV5), with the masks in the register
  tables. Storage only, with envytools' masks: `LIMIT_VIOL_PIX` and `400614h`,
  the input queue `400730h`–`400760h`, `FFINTFC_ST2_DH` (each method copies it
  to `TRAPPED_DATA_HIGH`, as envytools' `nv04_pgraph_mthd` has it for a method
  staged through the registers; PFIFO's methods leave `ST2_DH` as it is, which
  no source confirms), `STATE3D` (on NV10 a write's bit 28 sets bits 30:28;
  envytools' `MMIOWriteControlNv4Test`), `MMIO 401020h`/`401024h` and the DMA
  translation units `401040h`–`4010A0h`. `CTX_CACHE_A`/`_B` keep their masks and
  ignore writes while FIFO access is set, and `CTX_USER` keeps bit 31 on NV15.
  Before, these read 0 (the cache took every bit at any time); a greg case
  checks each (`greg-pgraph-*`). Every 2D class keeps its methods' values in
  the context words, as envytools' hwtest models them: the solid colour in
  `SOURCE_COLOR` (which sets its `VALID1` bit, as `MONO_COLOR0` does), points,
  sizes and an image's progress in the vertex RAM, `XY_A` and `MISC24`, the
  GDI's bitmap colours in `MONO_COLOR0` and `MISC32_1`, the object clip, a
  font's or palette's offset in `MMIO 401000h`, an index width in
  `DVD_COLORFMT`, a scaled image's source in `MISC24`, `DMA_PITCH` and
  `SCALED_FORMAT`, a mesh's vertices in `VALID1`, and the DVD subpicture's
  values where `Dvd::mthds` maps them.
  So the resource manager's save and restore moves all 2D state with the
  channel, on NV4 and NV5 too. Before, each class kept a copy of its own for
  all channels: a polyline went on from another channel's point, an image's
  rows landed where another channel's image ended, and a bitmap, blit,
  stretched, scaled or indexed image or mesh went on with the other channel's
  values (nvclass two-channel cases). Now those cases draw as on one channel
  under 71.89 (XP) on NV10 and 6.50 (XP), 5.32 (Win98) and 71.x (Linux) on
  NV15, traced on `4Ah`, `5Ch`–`5Fh`, `61h`, `64h`, `66h` (refused by the
  71.x RMs) and `77h`. `X_MISC`, `Y_MISC`, `XY_B`, `XY_C` and
  `CLIPX`/`CLIPY` are status the XY logic derives from the vertices and clips:
  each method computes them as envytools' hwtest models the TNT and GeForce
  (`MthdVtxXy`, `MthdRect`, `MthdIfcSize`, the clip, stretched and scaled
  methods). The model still clips from the vertices and clips themselves when
  it draws, and a draw, which envytools leaves untested, leaves them as its
  method set them. Every
  other offset reads 0 and ignores writes.
- The Celsius registers and PIPE are one set, as on the chip, whatever
  channel `CTX_USER` names: methods and MMIO reach the same state, and only
  the RM's saves and loads switch it. Classes `54h`/`55h` and `94h`/`95h`
  write the same set ([legacy classes](nvidia-nv15-celsius.md#legacy-state-and-vertices)). A word a load leaves alone keeps the
  last channel's value (6.50's load, nouveau's `nv10_gr_load_context`). One
  part stays per channel: the open primitive's vertices and the words of an
  inline vertex not yet complete. The chip keeps them transformed in PIPE
  `0200h` and the current vertex, which every RM saves and restores; the
  model keeps them untransformed, past `0200h`'s 48 words, so it parks them
  with the channel whose methods left them. Before, the model kept all
  Celsius state per channel and held register writes made with
  `CTX_CONTROL` bit 16 clear for the channel loaded next, so a channel
  whose load skipped a row saw its own old value where the chip shows the
  last channel's, and `400E88h`–`400EA8h` read 0 and dropped writes, so a
  load did not set them. NVIDIA's drivers never access `STATE3D`.
- Power-on and a PMC bit 12 reset set every PGRAPH register, the Celsius state
  and the PGRAPH tile map to 0. That includes FIFO access, so PGRAPH takes no
  method until a driver writes `FIFO = 1`. NVIDIA's drivers write FIFO access
  explicitly, so the choice does not affect them; nouveau's init needs 1.
- Celsius `0200h`/`0204h` keep the target clip in the model's Celsius state,
  not in `MMIO 400550h`–`40055Ch`, and accept an origin with bit 15 set.
- The 3D format methods (`53h`/`93h:0300h`, `96h:0208h`) leave `BPIXEL` slot 3
  unchanged, and `96h:0208h` refuses colors 9 and `0Ah`.
- A DMA object with `DMA+00h` bit 12 clear or target 1, or a system-memory
  object while PCI bus mastering is off, is unusable: methods that need it
  fail.
- Drawing takes no emulated time (`graph_busy` 0), as on NV4, NV5 and NV10;
  the drawing charge and its tests stay (with it on, `STATUS` bit 0 is set
  while a timer derived from the PLLs, the drawing's pixel count and its memory
  traffic runs, and NOP-triggered notifier completion and `0108h` waits follow
  that timer). A busy PGRAPH holds back only notifiers and `WAIT_IDLE`, so with
  the charge on a guest queues drawing faster than the card could and waits for
  all of it later: under Win98 Detonator 5.32, 3DMark2000's loading frame after
  the fill-rate tests stayed up for 334 and 262 emulated s, and 45.23 scored
  2776 3D marks against the GeForce 256's 3200 with the charge off. Whether the
  charges are too large or the model lacks the FIFO's back-pressure is open.
- Any pending `INTR` bit, enabled or not, holds PGRAPH's input; so does a
  deferred notifier.
- The context-switch check uses `CTX_CONTROL` bit 16 and `CTX_USER[28:24]`; a
  failure sets `INTR` bit 12 and clears FIFO access.
- `CTX_SWITCH_*` and `CTX_CACHE_*` store all 32 bits except word I (16 bits)
  and cache words A and B (their masks above); a cache write with FIFO access
  set is dropped. Method `0000h` loads
  word A with mask `7F33F0FFh` and word B with `FFFF3F03h`. `CTX_CONTROL` keeps
  `11010103h`; `CTX_USER` keeps `1F00E000h`. NVIDIA's drivers clear FIFO
  access before writing cache words, read back only the class and the
  channel and subchannel fields, and write back whole words they read, so
  these masks do not change what they do.
- Each class's valid methods come from envytools' hwtest class models, per
  chip (`vid_nv_methods.c`, generated by `tests/video/nv_methods_envytools.py`).
  Any other method raises ERROR (`INTR` bit 20) with `NSOURCE` ILLEGAL_MTHD and
  `NSTATUS` PROTECTION_FAULT, and clears FIFO access; the
  [software methods](#software-methods) are such methods. Methods envytools models as missing hardware raise
  MISSING_HW (`INTR` bit 4) and clear FIFO access. The context-object binds
  need `DEBUG_3` bit 29, OPERATION bit 30 and PM_TRIGGER (`0140h`) bit 15;
  PM_TRIGGER is then taken without effect, as no performance counter is
  modelled. Writing the ERROR or NOTIFY bit to `INTR` clears `NSOURCE` and
  `NSTATUS`. Each error is logged under `NV4_TRACE=errors` ("NV4 PGRAPH ERROR"
  with `NSOURCE`, the trapped address and data; "NV4 PGRAPH MISSING_HW").
- An object switch does the volatile reset of
  [2D vertex and clip state](#2d-vertex-and-clip-state) under `DEBUG_3` bit 19
  (`DEBUG_2` bit 28 on the TNT family), as NVIDIA's resource managers enable
  it, except `DVD_COLORFMT` and, at a method's switch, `NOTIFY` bit 16. Before,
  the state outlived the switch: a colour set before it drew after it (nvclass
  `pg-volatile-color`).
- A method whose [trap bit](#trap-bits) is set in the object's word T raises
  MISSING_HW and does not run (envytools' hwtest). It fails no data check, and
  a trapped bind at `0180h`–`01FFh` gets no `STATE3D` exemption. Before, the
  word was loaded and saved only. The NV10 family does not check
  `PATCH_VALID`; the TNT family's check is in [NV4](nvidia-nv4.md).
- With `DEBUG_3` bit 27 set, a 3D class's method outside `0180h`–`01FFh` from
  an object that does not own `STATE3D` (see `STATE3D` above) waits in the
  queue and raises `INTR` bit 13 with FIFO access off (envytools'
  `pgraph_state3d_ok`). The object's bind is not checked. No driver sets bit
  27. Before, `INTR` bit 13 was never raised (`greg-pgraph-state3d-check`).
- An invalid `0104h` raises DATA_ERROR (value above 1, under `DEBUG_3` bit 20),
  DOUBLE_NOTIFY (already armed) or STATE_INVALID (no notifier DMA, under the
  state check), as envytools' `MthdNotify`; the TNT's `010Ch` above 1 raises
  DATA_ERROR. A valid method the model does not implement and an invalid flip
  method stay at the head of the queue instead of raising an error; in the
  traced workloads NVIDIA's drivers send flip data 0–3 only, so the stalls are
  not exercised by them. Not raised: `NSOURCE` RANGE_EXCEPTION and
  LIMIT_ZETA (the model clips a 3D draw to the surface), DMA_R/W_PROTECTION,
  BFR_NOTIFICATION, DMA_VTX_PROTECTION and DMA_WIDTH_A/B, and
  `INTR` bits 8 and 9 (TLB_PRESENT_A/B): see
  [Open hardware checks](#open-hardware-checks).
- A 2D fill, line, triangle, blit or texel upload whose pixels reach past its
  colour surface's limit or the end of video memory raises LIMIT_COLOR
  (`NSOURCE` bit 4, `NSTATUS` PROTECTION_FAULT) with FIFO access off, and the
  method is taken. nouveau logs this for blits on NV25, NV31 and G71 (class
  `9Fh` at SIZE, `308h`; freedesktop bugs 16911, 40485 and 48954). NVIDIA's
  RMs take it as any error they do not handle: 3.68, 5.32 and 6.50 (and
  29.57's handler) acknowledge it and go on; 71.84, 72.14 and Linux 71.86
  write `DEAD000Dh` to the channel's error notifier and stop the channel
  (nvclass `pg-limit-color`, traced on each). A fill or a blit draws nothing;
  a line, a triangle or a texel upload draws its pixels up to the first one
  past the limit. No source shows which pixels the hardware draws. Images and
  GDI text still clip at the limit. Before, the method stayed in CACHE1 with
  no interrupt, which also held up the display driver's channel: freeing the
  channel hung Windows 98's 3.68 and 5.32, and XP at times restarted.
- With `DEBUG_3` bits 20 and 21 set, every method but `0000h` raises DATA_ERROR
  before it runs, and a method that checks its value stores nothing
  (envytools' `MthdTest::mutate`; no driver sets bit 21). Before, bit 21 was
  kept and did nothing (`greg-pgraph-data-force-fail`).
- A DMA, context or 2D surface bind of the wrong class is taken as if the class
  were right, or raises ERROR with `NSOURCE` DATA_ERROR and `NSTATUS`
  BAD_ARGUMENT when `DEBUG_3` bit 23 is set, the context cache unchanged
  (envytools' `nv04_pgraph_set_ctx`, `MthdCtxSurf2D`, `MthdDmaNotify`). The
  TNT2 writes the object's word to PRAMIN before it raises the error; the TNT
  and the NV10 family do not. A swizzled `52h` sets bit 14 also where the class
  takes no swizzled surface, which counts as a wrong class. A notifier bind
  while a Celsius warning is armed raises NOTIFY_IN_USE after writing PRAMIN
  (unless the class check failed first) and leaves the cache alone.
- Celsius bundle and PIPE registers address the one Celsius state described
  above. PIPE covers the vertex arrays and vertex state
  (`0000h`–`004Fh`), the current attributes `4400h`–`446Fh`, the transform
  staging row `4470h`–`447Fh` (the light position and spot direction
  methods' words before their last), transform rows
  `00h`–`3Ah`, light rows `00h`–`2Eh` and the scalars the class methods set
  ([PIPE map](nvidia-nv15-celsius.md#pipe-map)); `653Ch` holds the arrays'
  component counts. The current colours are kept as bytes: they read as
  byte / 255 and a write converts as LT does (below 0 gives 0, 1 or more 255,
  else rounded). Other PIPE words, among them the vertices under assembly
  (`0200h`–`02BFh`) and the output ring, read 0 and ignore writes: the
  hardware keeps transformed vertices and the rasterizer's command words there
  (envytools' `pgraph_celsius_raw_icmd`), which the resource manager pushes
  through bypass again after a `010Ch` restore or a `1648h` offset change; the
  model keeps the vertices untransformed, so a primitive left open across
  such a restore goes on from the vertices it last assembled.
- `MMIO 400E70h`–`400E7Ch`, `400E88h`–`400EA8h` and `400F40h`–`400F48h`
  read as the method state packed into their bits
  ([bundle encoding](nvidia-nv15-celsius.md#bundle-encoding)), and a write sets
  that state, so the resource manager's `010Ch` save and restore and its
  context switch move it. `400F48h` bit 8 is BEGIN_END's open flag, which the
  state methods' warning 4 tests, apart from the primitive in PIPE `0040h`.
- `MMIO 40071Ch` bit 0 advances the 2D bank's read index; the hardware use of
  bit 0 is not confirmed, and NVIDIA's drivers only set bit 1. The model wraps
  an index when it reaches the modulus; NVIDIA's resource manager, updating a
  saved `SURF_TYPE` for an unloaded channel, computes (index + 1) mod modulus
  and does nothing when the modulus is 0. The two differ only for an index at
  or above the modulus or a modulus of 0.
- Methods `0000h`, `0104h` and `0180h` do not complete an armed notifier; every
  other method does.
- An M2MF DMA fault writes notifier status `4000h`.
- Every class the chips list has method handling, the NV1- and NV3-style
  classes (`12h`, `17h`, `18h`, `1Ch`–`1Fh`, `21h`, `36h`, `37h`, `4Bh`,
  `58h`–`5Bh`, `63h`) and NV15's `9Eh` included. Class `88h` accepts its bind
  methods only.

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Reset | Every PGRAPH register after power-on and after a PMC bit 12 pulse on an NV15, in particular FIFO access (`MMIO 400720h`): nouveau's init works only if it is 1. NVIDIA's drivers write it and do not depend on it. |
| Tiles | `TSTATUS` (`MMIO 400B0Ch`) for an invalid pitch and for a disabled region; envytools checked only valid pitches on the PFB copy. |
| Error reporting | Whether acknowledging ERROR clears `NSOURCE` and `NSTATUS` (the emulator clears them; envytools does not model it). The `INTR` bit (20) and `NSTATUS` follow envytools' NV10-family model and nouveau. NVIDIA's NV10-family handler accepts `NSOURCE` bit 6 under `INTR` bit 0 or 20 and never writes `NSOURCE`, so its drivers do not settle this. |
| Interrupt bits | Causes of `INTR` bits 8, 9, 10, 13 and 24 on NV15 (for bit 24, what exactly `DEBUG_3` bit 8 makes PGRAPH do before NVIDIA's drivers see `INTR = 01000000h`); `NOTIFY` bits 8 and 25; `CTX_USER` bit 31; `CTX_SWITCH_A` bit 23 (SINGLE_STEP). |
| `STATUS` | Per-bit meanings of `MMIO 400700h`, and how long each bit stays set after a method. NVIDIA's drivers (3.68 and 45.23 for Windows 98, 29.57 for XP, 71.86 for Linux) poll it until it reads 0 before touching PGRAPH state; the model finishes each method before the next, so it reads 0 (searched: envytools `nv4_pgraph.xml`, nouveau's idle wait, those drivers). |
| Context switch timer | Whether `CTX_CONTROL` MINIMUM_TIME (bits 1:0) counts and sets TIME (bit 8), and what sets CHANGE_AVAILABLE (bit 20) and SWITCHING_BUSY (bit 24). NVIDIA's 3.68, 29.57 and 71.86 drivers write only `10000000h`, `10000100h` and `10010100h` (3.68 also sets bit 16 by read-modify-write) and test only bit 16 of a read (71.86), so the model stores the register (searched: envytools `nv4_pgraph.xml` names, those drivers). |
| Flip | `MMIO 40071Ch` bit 0 on the 2D bank, what a read returns, and a write with both bits set (NVIDIA's drivers only set bit 1); whether `0120h`–`0128h` reject data above 7 (drivers send 0–3). |
| Stage 2 | Meaning of `MMIO 400764h` bits 25 and 27–29; whether the stage runs with `CTX_CONTROL` bit 16 clear. |
| Queue | Use of the second data word (`FIFO_DATA` high, `ST2_DH`, `TRAPPED_DATA_HIGH`); `FIFO_MTHD` bits 20 and 24. |
| Notifiers | Timing of the record and interrupt relative to drawing; behaviour of `0104h` when the record's DMA object faults or is too small for the record (envytools' `MthdNotify` leaves it untested). nvclass `notify-small` binds an 8-byte notifier object: 5.32 and 6.50 keep its limit 7, and the model writes no record and goes on; 71.84, 71.89, 72.14 and Linux 71.86 make the limit 107h, so the record fits. CTXSW_NOTIFY reporting on NV15. |
| Errors never raised | What raises `NSOURCE` RANGE_EXCEPTION and LIMIT_ZETA, DMA_R/W_PROTECTION, BFR_NOTIFICATION, DMA_VTX_PROTECTION and DMA_WIDTH_A/B, and `INTR` bits 8 and 9 (TLB_PRESENT_A/B). Searched: envytools' hwtest (`pgraph_mthd*.cc`, `pgraph_class_*.cc`) and the callers of nvhw's `nv04_pgraph_blowup` raise none of them, except RANGE_EXCEPTION (with METHOD_CNT) in its model of the M2MF trigger, which it marks "XXX do it right" and which NVIDIA's working transfers contradict; rnndb `nv4_pgraph.xml` and nouveau's decode tables only name them; NVIDIA's TNT handler (29.57 `nvHalGrService_NV04`) acknowledges TLB_PRESENT and does nothing else with it. The model raises none of them. It clips a 3D draw at the surface's limit. LIMIT_COLOR is raised for a 2D draw past the colour surface's limit ([Model choices](#model-choices)); which of its pixels the hardware draws is open. |
| `53h`/`93h` `02F8h`/`02FCh` | The emulator sets the clip as envytools' `MthdClipHv` does (without its data check). NVIDIA's drivers' own 3D paths never send them; nvclass `pg-surf3d-clip` sends both to `53h` through the RMs: the NV10 family, and the TNT2 under 71.84 and 72.14 (`DEBUG_3` bit 25 set), take them without an error; the TNT, whose `DEBUG_3` has no bit 25, reports ILLEGAL_MTHD and its RM goes on. What the clip does to a draw is not checked. |
| Sync form of `0100h` | envytools' model of `0100h` data 0–3 for the synchronising classes (`DEBUG_3` bit 12 or `CTX_SWITCH_A` bit 26), and what `DEBUG_3` bit 14 (reload the object on a subchannel switch) changes. NVIDIA's drivers leave both `DEBUG_3` bits clear, so the model stores them only. |
| Patch | Whether NV15 computes PATCH_VALID itself, with which rule, and what `DEBUG_1` bit 20 and `DEBUG_3` bit 14 change on NV15. |
| Registers | Meaning of `MMIO 400610h`/`400614h`, `MMIO 401030h`, `MMIO 4006BCh` (an NV3 trap register in envytools), and the `DEBUG_0`–`DEBUG_4` fields. |
| Context switching | Physical timing of the context-switch interrupt, and the PIPE ranges a complete NV15 restore needs. |

## Sources
- [envytools hwtest/pgraph_state.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_state.cc): NV10/NV15 register addresses and write masks, FIFO, trap, STATE3D and PIPE layout.
- [envytools include/nvhw/pgraph.h](https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h): chip predicates, vertex count, offset and pitch masks, surface slots.
- [envytools rnndb/graph/nv4_pgraph.xml](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv4_pgraph.xml): names of INTR, NSOURCE, NSTATUS, DEBUG fields, object words, trap bitsets, format codes.
- [envytools rnndb/graph/nv1_2d.xml](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_2d.xml): operation values.
- [envytools hwtest/pgraph_mthd.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd.cc): subchannel switch, object load, trap bits, TRAPPED_ADDR layout.
- [envytools hwtest/pgraph_mthd_misc.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd_misc.cc) and [pgraph_mthd.h](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd.h): NOP, NOTIFY, warning and flip method models.
- [envytools nvhw/pgraph_class.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_class.c): 3D, sync and alternate class numbers.
- [envytools nvhw/pgraph.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph.c): STATE3D ownership check and volatile-reset effects.
- [envytools nvhw/pgraph_grobj.c](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_grobj.c): DMA slots and flag positions in the object words.
- [envytools hwtest/pgraph_mthd_grobj.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_mthd_grobj.cc): wrong-class binds and `DEBUG_3` bit 23, COLOR_CONVERSION values.
- [envytools hwtest/pgraph_class_surf.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_surf.cc): the BPIXEL codes each surface-format method stores.
- [envytools hwtest/pgraph_class_clip.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_clip.cc): the clip methods behind `MMIO 400550h`–`40055Ch`.
- [envytools hwtest/nv10_tile.cc](https://github.com/envytools/envytools/blob/master/hwtest/nv10_tile.cc) and [nvhw/tile.c](https://github.com/envytools/envytools/blob/master/nvhw/tile.c): tile status word and valid pitches.
- [xf86-video-nv nv_hw.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/master/src/nv_hw.c): NV10-family PGRAPH setup that writes FIFO access.
- [nouveau nvkm/engine/fifo/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/fifo/nv04.c): RAMHT engine 0 for DMA objects.
- [envytools hwtest/pgraph.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph.cc): the classes tested on NV15.
- [envytools hwtest/pgraph_class_celsius.cc](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_celsius.cc): Celsius trap bits and flip methods.
- [envytools PGRAPH overview](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html): class table, notifier record, NOTIFY and NOP semantics.
- [envytools PFIFO puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html): how PFIFO hands methods to PGRAPH and translates handles.
- [nouveau nvkm/engine/gr/nv10.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c): init, interrupts, context save/restore, PIPE, staged 018Ch, tiles.
- [nouveau nvkm/engine/gr/nv15.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv15.c): NV15 class list.
- [nouveau nvkm/engine/gr/nv04.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv04.c): object creation, idle wait, PATCH_VALID rule, NV4 trap decode.
- [nouveau nouveau_reg.h](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nouveau_reg.h): register names and NV10 NSTATUS, NSOURCE and INTR bits.
- [NVIDIA cl0039.h in nouveau](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/include/nvhw/class/cl0039.h): M2MF methods and buffer-notify values.
- [NVIDIA open-gpu-doc cl506f.h](https://github.com/NVIDIA/open-gpu-doc/blob/master/classes/host/cl506f.h): notification status values.
- [Emulator PGRAPH implementation](../../src/video/nvidia/vid_nv_pgraph.c): register masks, flip banks, staged method, notifier writes, model choices.
