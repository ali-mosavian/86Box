# NVIDIA NV15 / GeForce2 GTS hardware reference

These pages document the NVIDIA NV15 graphics processor (GeForce2 GTS, PCI
`10DE:0150`) on the ASUS AGP-V7700/32M TVR board. They are written so that a
reader who knows PCI, MMIO, DMA, interrupts and VGA, but has never programmed
NVIDIA hardware, can write a complete emulator or driver from these pages
alone. Sources are cited for checking, never required. Where sources
disagree, the pages follow what NVIDIA's own Windows drivers write and rely
on: Detonator 45.23 and ForceWare 66.94 and 71.84 on Windows 98, and 45.23
and 71.89 on Windows XP.

The scope is everything inside the NV15 chip and its VGA output. The board's
TV encoder and video-in chips sit on its I2C bus and are out of scope.
Behaviour that no source or measurement establishes for NV15 is listed in each
chapter's *Open hardware checks*. Choices the 86Box model makes without a
measurement are listed in each chapter's *Model choices*.

## Chapters

| Chapter | Contents |
| --- | --- |
| This page | Programming model, notation, class catalogue, structure index, end-to-end walkthrough |
| [Bus, memory and firmware](nvidia-nv15-bus.md) | PCI and AGP, BAR0 map, PMC, PBUS, PTIMER, PFB and tiling, straps, ROM, VBIOS and POST |
| [Display](nvidia-nv15-display.md) | VGA and extended CRTC registers, PCRTC, PLLs, DAC, cursor, DDC, overlay, mode setting |
| [PFIFO and DMA](nvidia-nv15-pfifo.md) | Channels, submission, pushbuffers, RAMHT, RAMFC, DMA objects, the puller, interrupts |
| [PGRAPH core](nvidia-nv15-pgraph.md) | Graphics objects, PGRAPH registers, notifiers, errors, context switching, flip indices |
| [2D objects](nvidia-nv15-2d.md) | Every 2D and memory-copy class with its methods, formats and pixel arithmetic |
| [Celsius 3D](nvidia-nv15-celsius.md) | The 3D classes, transform and lighting, textures, combiners, fragment tests |
| [Validation](nvidia-nv15-validation.md) | Probes, traces, driver and runtime matrix, scores |
| [Driver bring-up guide](nvidia-nv15-bringup.md) | Issues found while running real drivers on the model |
| [Linux drivers](nvidia-linux-drivers.md) | Where the Linux drivers on NV3 and NV4 differ from NVIDIA's Windows drivers |

The RIVA 128 (NV3) shares this model; [its page](nvidia-nv3.md) lists what differs.

To write an **emulator**, read this page, then bus, PFIFO, PGRAPH, display,
2D and Celsius in that order. The firmware and drivers exercise them in the
same order. To write a **driver**, read this page, the walkthrough below, then
bus (bring-up), display (mode set), PFIFO (channel and objects), PGRAPH
(initialisation, notifiers, interrupts), and the 2D and Celsius classes you
need.

## The programming model

### The chip

```text
 +------------- host bridge (440BX) -------------+      +------------------+
 | PCI config 0CF8h/0CFCh   AGP aperture -> GART |----->| system RAM       |
 +-----------------------+-----------------------+      | pushbuffers,     |
                         | AGP 2x                       | notifiers,       |
 +-----------------------+------------ NV15 -----+      | textures         |
 | config: IDs, BAR0 16 MiB, BAR1, ROM, AGP cap  |      +--------+---------+
 |                                               |               ^
 | BAR0 registers                                |               | DMA: pusher,
 | +-------+ +--------+ +----------+ +----------+|               |
 | | PMC   | | PTIMER | | PFIFO    | | PGRAPH   |+---------------+ notifiers,
 | | enable| | 56-bit | | pusher   | | 2D       ||                 textures
 | | INTR  | | alarm  | | CACHE1   | | Celsius  ||
 | +---+---+ +--------+ | puller --+>| contexts ||
 |     |                +----------+ +----+-----+|
 |     v INTA                             v      |
 | VRAM: instance memory (RAMHT, RAMFC),         |
 |       surfaces, textures, PFB tile regions    |
 | BAR1: CPU window onto VRAM                    |
 | PCRTC scanout -> PRAMDAC (PLLs, DAC)          |
 | RMA ports 3D0h-3D3h: VBIOS window onto BAR0   |
 +-----------------------------------------------+
```

The chip is a set of engines, each with its own range in BAR0. The CPU
programs them through BAR0 and writes pixels through BAR1. The firmware uses
the RMA window, a pair of index and data I/O ports that reach BAR0 from real
mode.

| MMIO | Engine | Role |
| --- | --- | --- |
| `000000h` | PMC | Chip identity, engine enables, interrupt routing to INTA |
| `001000h` | PBUS | PCI configuration mirror, bus interrupts |
| `002000h` | PFIFO | Command submission: channels, pushbuffer fetch, command queue |
| `008000h` | PVIDEO | Video overlay |
| `009000h` | PTIMER | 56-bit nanosecond-scale timer and alarm |
| `100000h` | PFB | Memory configuration, refresh, tiling |
| `101000h` | PEXTDEV | Board straps |
| `300000h` | PROM | ROM window |
| `400000h` | PGRAPH | Drawing: 2D objects and the Celsius 3D engine |
| `600000h` | PCRTC | Scanout start, vblank, cursor |
| `680000h` | PRAMDAC | PLLs, DAC, cursor position |
| `700000h` | PRAMIN | Window onto instance memory |
| `800000h` | USER | Per-channel submission windows |

The [bus chapter](nvidia-nv15-bus.md#bar0-register-space) gives the full
map, including the VGA aliases and each engine's enable and interrupt bits.

### Commands: channels, objects, classes and methods

Drawing is not done by writing registers. The driver sends **commands** to
PFIFO, which queues them in **CACHE1**, a 128-entry queue of (subchannel,
method, data), and hands them to the engine that executes them.

```text
 driver: (subchannel s, method m, data d) on channel c
   |
   |  PIO: write d to USER window of channel c, subchannel s, offset m
   |  DMA: write command words to a pushbuffer, then advance channel c's PUT
   v
 +------------------------------- PFIFO -----------------------------------+
 | channel c (one of 32) has 8 subchannels; each holds one bound object     |
 |                                                                          |
 | m = 0000h: bind.  d is a handle H. RAMHT maps (c, H) to an engine and   |
 |            an instance I. Subchannel s now refers to object I.           |
 | m = 0050h: REF.   d is stored in channel c's reference counter.         |
 | otherwise: pass (m, d) to the engine bound to s                          |
 +----------------------------------+---------------------------------------+
                                    v
 +------------------------------ PGRAPH ----------------------------------+
 | object I in instance memory: its class (for example 62h, 2D surfaces)   |
 | decides what method m does with d                                       |
 +--------------------------------------------------------------------------+
```

- A **channel** is an independent command stream. NV15 has 32. One channel
  at a time owns the command queue and the drawing engine; the others wait.
- An **object** is a small block of state in instance memory, created by the
  driver. Its **class** is a number that says what kind of object it is:
  `62h` holds a pair of 2D surfaces, `5Eh` fills rectangles, `96h` is the 3D
  engine. The [class catalogue](#class-catalogue) lists all of them.
- A **method** is a command offset in the object's 8 KiB method space,
  `0000h`–`1FFCh`, with one 32-bit data word. Methods are the object's
  registers. `62h:0300h` means method `0300h` of a class `62h` object; with
  data 4 it sets that surface pair's color format to R5G6B5.
- A **subchannel** is one of a channel's eight slots. Commands name a
  subchannel, not an object, so the driver binds objects to subchannels with
  method `0000h` and a **handle**, a 32-bit name it chose when it entered the
  object in RAMHT.
- Methods `0180h`–`01FCh` carry handles. They attach one object to another,
  for example a surface object to a rectangle object. PFIFO replaces the
  handle with the object's instance before PGRAPH sees it.

### Instance memory

```text
 VRAM, 32 MiB
 +------------------------------------+ VRAM 0000000h
 | framebuffers, textures,            |
 | 3D surfaces, pushbuffers in VRAM   |
 |                                    |
 +------------------------------------+
 | instance memory:                   | <- PRAMIN 0 maps to the last block
 |   RAMHT  handle hash table         |    of VRAM; higher PRAMIN offsets go
 |   RAMFC  saved channel state       |    downward block by block
 |   RAMRO  runout ring               |
 |   graph objects, DMA objects       |
 +------------------------------------+ VRAM 2000000h
```

Instance memory is the top of VRAM, reached through PRAMIN at
`MMIO 700000h`. Objects are addressed by **instance number**: PRAMIN byte
offset divided by 16. Software that reaches instance memory only through
PRAMIN never needs the VRAM address; the
[bus chapter](nvidia-nv15-bus.md#pramin-and-the-vram-address-rule) gives the
mapping and its open block size. Three tables live there, at places the
driver chooses:

| Table | Purpose |
| --- | --- |
| RAMHT | Hash table that maps a channel and a handle to an engine and an instance |
| RAMFC | One 32-byte record per channel holding PFIFO state while the channel is not running |
| RAMRO | Ring where PFIFO stores PIO writes it could not accept |

A **DMA object** is an instance that describes a window of memory: VRAM or
system memory, its base, limit and page table. Every engine access to memory
goes through one: the pushbuffer, notifiers, textures, vertex arrays, copy
sources and destinations. System memory is reached through the AGP aperture
or as PCI memory.

### Completion and interrupts

| Mechanism | How it works |
| --- | --- |
| REF | Method `0050h` stores its data in the channel's reference counter when the puller reaches it. The CPU reads REF in the channel's USER window. |
| Notifier | A 16-byte record in memory. After a method armed by `0104h`, PGRAPH writes the PTIMER time and a status word (`notifier+0Eh`) and can raise an interrupt. |
| Interrupt | Each engine has its own interrupt and enable registers. PMC collects them in `MMIO 000100h` and drives INTA when `MMIO 000140h` bit 0 is set. |

### Context switching and software methods

When the queue holds commands for a different channel, PFIFO saves the old
channel's state to RAMFC and loads the new one by itself. PGRAPH does not:
it raises a context-switch interrupt and the driver saves and restores the
drawing state through MMIO. The driver also completes some methods itself.
PGRAPH raises an interrupt for methods it does not execute, and PFIFO for
objects whose RAMHT entry names the software engine.

## Notation

| Space | Written | Meaning |
| --- | --- | --- |
| PCI config | `PCI 44h` | Byte offset in the GPU's PCI configuration space; `440BX PCI B0h` for the host bridge |
| MMIO | `MMIO 400100h` | Byte offset in BAR0 |
| VRAM | `VRAM 168000h` | Byte offset in local video memory |
| Instance memory | `PRAMIN 1000h` | Byte offset in instance memory; instance number = offset / 16 |
| Method | `62h:0300h` | Method `0300h` of class `62h` |
| Structure field | `RAMFC+0Ch`, `notifier+0Eh` | Byte offset inside a structure |
| VGA registers | `CR38`, `SR01`, `GR05`, `AR10`, port `3D4h` | CRTC, sequencer, graphics and attribute index; I/O port |
| Bits | `[31:24]`, bit 5 | Inclusive ranges |

Numbers with an `h` suffix are hexadecimal. Registers and command words are
little-endian. Access is R (read), W (write), RW, or W1C (write 1 to clear).
Inside a table whose column names the space, offsets appear without the
prefix.

## Class catalogue

Every class NV15 PGRAPH accepts, with the envytools register-database name.
*Native* classes belong to the NV10/NV15 generation. The others are older
interfaces kept for compatibility: they use older surface and context objects
and accept fewer formats. DMA objects are not graph objects, but graph
objects use them.

| Class | envytools name | What it is | Generation | Methods in |
| --- | --- | --- | --- | --- |
| `02h` | NV1_DMA_R | DMA object, read | DMA object | [PFIFO](nvidia-nv15-pfifo.md#dma-objects) |
| `03h` | NV1_DMA_W | DMA object, write | DMA object | [PFIFO](nvidia-nv15-pfifo.md#dma-objects) |
| `3Dh` | NV3_DMA | DMA object, read/write | DMA object | [PFIFO](nvidia-nv15-pfifo.md#dma-objects) |
| `30h` | NV1_NULL | Null object; binding it detaches a context | all | [PGRAPH](nvidia-nv15-pgraph.md) |
| `12h` | NV1_BETA | Context: beta (blend) factor | NV4 | [2D](nvidia-nv15-2d.md) |
| `17h` | NV1_CHROMA | Context: color key for NV1-style objects | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `18h` | NV1_PATTERN | Context: pattern for NV1-style objects | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `19h` | NV1_CLIP | Context: clip rectangle | NV4 | [2D](nvidia-nv15-2d.md) |
| `1Ch` | NV1_LIN | Solid lines | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `1Dh` | NV1_TRI | Solid triangles | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `1Eh` | NV1_RECT | Solid rectangles | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `1Fh` | NV1_BLIT | VRAM-to-VRAM copy | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `21h` | NV1_IFC | Image from CPU | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `36h` | NV1_SIFC | Stretched image from CPU | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `37h` | NV3_SIFM | Scaled image from memory | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `38h` | NV4_DVD_SUBPICTURE | Two-source YUV blend | NV4 | [2D](nvidia-nv15-2d.md) |
| `39h` | NV3_M2MF | Memory-to-memory copy | NV4 | [2D](nvidia-nv15-2d.md) |
| `42h` | NV4_SURF2D | Context: 2D surface pair, 32-byte alignment | NV4 | [2D](nvidia-nv15-2d.md) |
| `43h` | NV1_ROP | Context: raster operation (ROP3) | NV4 | [2D](nvidia-nv15-2d.md) |
| `44h` | NV4_PATTERN | Context: monochrome or color pattern | NV4 | [2D](nvidia-nv15-2d.md) |
| `4Ah` | NV4_GDI | GDI rectangles, bitmaps and text | NV4 | [2D](nvidia-nv15-2d.md) |
| `4Bh` | NV3_GDI | GDI rectangles and bitmaps | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `52h` | NV4_SWZSURF | Context: swizzled surface | NV4 | [2D](nvidia-nv15-2d.md) |
| `53h` | NV4_SURF3D | Context: 3D color and zeta surfaces, 32-byte alignment | NV4 | [Celsius](nvidia-nv15-celsius.md) |
| `54h` | NV4_D3D5 | Direct3D 5 textured triangles | NV4 | [Celsius](nvidia-nv15-celsius.md) |
| `55h` | NV4_D3D6 | Direct3D 6 multitextured triangles | NV4 | [Celsius](nvidia-nv15-celsius.md) |
| `56h` | NV10_3D | Celsius 3D engine, NV10 interface | native | [Celsius](nvidia-nv15-celsius.md) |
| `57h` | NV4_CHROMA | Context: color key | NV4 | [2D](nvidia-nv15-2d.md) |
| `58h`–`5Bh` | NV3_SURF_DST, _SRC, _COLOR, _ZETA | Context: single surfaces | NV1/NV3 | [2D](nvidia-nv15-2d.md) |
| `5Ch` | NV4_LIN | Solid lines | NV4 | [2D](nvidia-nv15-2d.md) |
| `5Dh` | NV4_TRI | Solid triangles and meshes | NV4 | [2D](nvidia-nv15-2d.md) |
| `5Eh` | NV4_RECT | Solid rectangles | NV4 | [2D](nvidia-nv15-2d.md) |
| `5Fh` | NV4_BLIT | VRAM-to-VRAM copy | NV4 | [2D](nvidia-nv15-2d.md) |
| `60h` | NV4_INDEX | Indexed image from CPU | NV4 | [2D](nvidia-nv15-2d.md) |
| `61h` | NV4_IFC | Image from CPU | NV4 | [2D](nvidia-nv15-2d.md) |
| `62h` | NV10_SURF2D | Context: 2D surface pair, 64-byte alignment | native | [2D](nvidia-nv15-2d.md) |
| `63h` | NV5_SIFM | Scaled image from memory | native | [2D](nvidia-nv15-2d.md) |
| `64h` | NV5_INDEX | Indexed image from CPU | NV5 | [2D](nvidia-nv15-2d.md) |
| `65h` | NV5_IFC | Image from CPU | NV5 | [2D](nvidia-nv15-2d.md) |
| `66h` | NV5_SIFC | Stretched image from CPU | NV5 | [2D](nvidia-nv15-2d.md) |
| `72h` | NV4_BETA4 | Context: per-component blend factors | NV4 | [2D](nvidia-nv15-2d.md) |
| `76h` | NV4_SIFC | Stretched image from CPU | NV4 | [2D](nvidia-nv15-2d.md) |
| `77h` | NV4_SIFM | Scaled image from memory | NV4 | [2D](nvidia-nv15-2d.md) |
| `7Bh` | NV10_TEXTURE | Swizzled texture upload from CPU | native | [2D](nvidia-nv15-2d.md) |
| `88h` | NV10_DVD_SUBPICTURE | Two-source YUV blend | native | [2D](nvidia-nv15-2d.md) |
| `89h` | NV10_SIFM | Scaled image from memory | native | [2D](nvidia-nv15-2d.md) |
| `8Ah` | NV10_IFC | Image from CPU, paired data words | native | [2D](nvidia-nv15-2d.md) |
| `93h` | NV10_SURF3D | Context: 3D color and zeta surfaces, 64-byte alignment | native | [Celsius](nvidia-nv15-celsius.md) |
| `94h` | NV10_D3D5 | Direct3D 5 textured triangles | native | [Celsius](nvidia-nv15-celsius.md) |
| `95h` | NV10_D3D6 | Direct3D 6 multitextured triangles | native | [Celsius](nvidia-nv15-celsius.md) |
| `96h` | NV15_3D | Celsius 3D engine with flip methods | native (NV15) | [Celsius](nvidia-nv15-celsius.md) |
| `9Eh` | NV10_SWZSURF | Context: swizzled surface | native | [2D](nvidia-nv15-2d.md) |
| `9Fh` | NV15_BLIT | VRAM-to-VRAM copy with flip methods | native (NV15) | [2D](nvidia-nv15-2d.md) |

NV15 does not accept `48h` (NV3 Direct3D), `98h` (NV11 3D) or `99h` (NV17 3D).
No NVIDIA RM makes `98h`, `99h`, `79h` or `9Eh` on NV15: its class lists
leave them out (`9Eh` is in the NV20 and later lists only), so drivers use
`52h` for swizzled surfaces
([2D chapter](nvidia-nv15-2d.md#what-the-resource-managers-let-a-channel-hold)).
With `DEBUG_3` bit 16 set, `85h`, `82h`, `67h`, `87h` and `79h` stand for `56h`,
`62h`, `63h`, `89h` and `7Bh` ([PGRAPH](nvidia-nv15-pgraph.md)).
The envytools prefix names the chip that introduced the interface. nouveau's
NV15 driver uses `12h`, `19h`, `30h`, `39h`, `43h`, `44h`, `4Ah`, `52h`, `5Fh`,
`62h`, `72h`, `89h`, `8Ah`, `93h`–`96h` and `9Fh`.

## Structures

| Structure | Where it lives | Layout |
| --- | --- | --- |
| Pushbuffer command words | VRAM or system memory | [PFIFO: pushbuffer commands](nvidia-nv15-pfifo.md#pushbuffer-commands) |
| RAMHT entry and hash | Instance memory | [PFIFO: RAMHT](nvidia-nv15-pfifo.md#ramht) |
| RAMFC record | Instance memory | [PFIFO: RAMFC](nvidia-nv15-pfifo.md#ramfc) |
| RAMRO entry | Instance memory | [PFIFO: RAMRO](nvidia-nv15-pfifo.md#ramro) |
| DMA object and page table | Instance memory | [PFIFO: DMA objects](nvidia-nv15-pfifo.md#dma-objects) |
| Graph object (context words A, B, C, T) | Instance memory | [PGRAPH: objects and classes](nvidia-nv15-pgraph.md#objects-and-classes) |
| Notifier record | Memory named by a DMA object | [PGRAPH: notifiers](nvidia-nv15-pgraph.md#notifiers) |
| Color and surface formats | VRAM | [2D: color formats](nvidia-nv15-2d.md#color-formats) |
| Swizzled (Morton) surfaces | VRAM | [2D: swizzled surfaces](nvidia-nv15-2d.md#swizzled-surfaces) |
| Vertex and texture formats | VRAM or system memory | [Celsius](nvidia-nv15-celsius.md) |
| Tile regions | PFB and PGRAPH registers | [Bus: tile regions](nvidia-nv15-bus.md#tile-regions) |
| GART entry | System memory (440BX) | [Bus: AGP and the 440BX aperture](nvidia-nv15-bus.md#agp-and-the-440bx-aperture) |
| ROM image, BMP table, init scripts | Option ROM | [Bus: firmware](nvidia-nv15-bus.md#firmware) |
| Cursor image | VRAM | [Display: hardware cursor](nvidia-nv15-display.md#hardware-cursor) |
| Overlay buffers | VRAM | [Display: PVIDEO overlay](nvidia-nv15-display.md#pvideo-overlay) |

## Programming sequences

### From power-on to a filled rectangle

```text
 driver                      bus, PMC     PFIFO         PGRAPH        VRAM, PCRTC
 ------                      --------     -----         ------        -----------
 VBIOS POST ---------------> PLLs, memory, VGA ---------------------> text mode
 PCI decode, bus master ---> decode on
 PMC_ENABLE, PTIMER -------> engines on
 mode set ----------------------------------------------------------> scanout
 RAMHT, RAMFC, RAMRO -------------------> channel 0
 PGRAPH init, ACCESS ---------------------------------> ready
 objects, RAMHT entries ----------------> lookups
 bind 62h, 19h, 5Eh --------------------> RAMHT hit --> bound
 62h: format, pitch ----------------------------------> surface
 5Eh: color, point, size -----------------------------> fill -------> pixels
 0050h REF, notifier -------------------> REF --------> record
 START = framebuffer -----------------------------------------------> visible
```

| Step | What to do | Details |
| --- | --- | --- |
| 1 | Let the VBIOS POST the card (primary card), or run its init scripts (secondary card) | [Bus: reset to POST](nvidia-nv15-bus.md#reset-to-post), [primary and secondary cards](nvidia-nv15-bus.md#primary-and-secondary-cards) |
| 2 | Enable memory decode and bus mastering; enable the engines in PMC; start PTIMER | [Bus: driver bring-up](nvidia-nv15-bus.md#driver-bring-up-of-the-bus-and-engines) |
| 3 | Set a display mode, or keep the firmware's | [Display: mode set](nvidia-nv15-display.md#mode-set) |
| 4 | Place RAMHT, RAMFC and RAMRO; set up channel 0 | [PFIFO: create a channel](nvidia-nv15-pfifo.md#create-a-channel-from-reset) |
| 5 | Initialise PGRAPH and allow FIFO access | [PGRAPH: initialisation](nvidia-nv15-pgraph.md#initialisation) |
| 6 | Create a VRAM DMA object (`3Dh`) and the `62h`, `19h` and `5Eh` objects; enter them in RAMHT | [PFIFO: DMA objects](nvidia-nv15-pfifo.md#dma-objects), [bind an object](nvidia-nv15-pfifo.md#bind-an-object) |
| 7 | Bind the objects and set the surface and clip | [2D: surface and clip setup](nvidia-nv15-2d.md#surface-and-clip-setup) |
| 8 | Fill the rectangle | [2D: solid fill](nvidia-nv15-2d.md#solid-fill) |
| 9 | Wait for completion | [PFIFO: wait on REF](nvidia-nv15-pfifo.md#wait-on-ref), [PGRAPH: notifiers](nvidia-nv15-pgraph.md#notifiers) |
| 10 | Point scanout at the framebuffer | [Display: page flip](nvidia-nv15-display.md#page-flip) |

Each linked section has exact register values and checkable results. The
3D path continues from step 7 with the Celsius
[first draw](nvidia-nv15-celsius.md#first-draw) and the
[worked projected triangle](nvidia-nv15-celsius.md#worked-projected-triangle).

## Verify

[`nv4_bios_smoke.py`](../../tests/video/nv4_bios_smoke.py) and
[`nv4_bios_smoke.asm`](../../tests/video/nv4_bios_smoke.asm) boot the real VBIOS
with a small test OS and check one interface at a time without Windows. Each
chapter's *Verify* section lists the probes for its engine. The model's
environment switches:

| Switch | Effect |
| --- | --- |
| `NV15_GFX3D` | The gfx3d backend: `software`, `vulkan`, `metal` or `opengl`. Unset, gfx3d picks the host GPU; recorded or replayed inputs draw in software. A board's `gpu` option off also draws in software. |
| `NV4_TRACE` (or `NV3_TRACE`) | Logs register writes, the first register reads, methods, traps and context switches, the interrupt line's changes, and the chip's trace registers as the board closes; `errors` logs refused methods and PGRAPH's errors (NSOURCE, trapped address and data) only. |
| `BOX_VIDEO_TRACE=1` | Logs every bus access and turns off the fast paths that bypass the log. The PCI, AGP and INT 10h lines need a build configured with `-DGPU_TRACING=ON`. |
| `NV_VRAM_DUMP` (or `NV3_VRAM_DUMP`) | Writes video memory to the named file as the board closes. |
| `NV_TRACE_RECORD`, `NV_TRACE_REPLAY` | Record a board's host and device inputs under a prefix, or replay them and check the device's digests. |
| `NV_TRACE_REBASELINE` | On replay: writes the device inputs again under this prefix, with this emulator's digests. |
| `NV_TRACE_FRAMES`, `NV_TRACE_FRAMES_AT` | On replay: writes into this directory the frames of each digest that differs, and of the digest numbers listed. |

The [bring-up guide](nvidia-nv15-bringup.md) shows the traces in use.

## Sources

The chapters cite their sources section by section. The main ones are:

- NVIDIA's Windows drivers listed above: their register, method and
  instance-memory writes on the emulator, and their resource managers'
  initialisation, interrupt and context-switch code. These settle
  disagreements between the other sources.

- [envytools](https://github.com/envytools/envytools): register database
  (`rnndb/`), hardware tests (`hwtest/`) and
  [documentation](https://envytools.readthedocs.io).
- [Linux nouveau](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau):
  NV04/NV10 FIFO, graphics and display code.
- [xf86-video-nv](https://gitlab.freedesktop.org/xorg/driver/xf86-video-nv):
  mode setting and PLL calculation.
- Mesa's classic NV10 driver (Mesa 21.3 and earlier,
  `src/mesa/drivers/dri/nouveau`): 3D state setup.
- [Bochs GeForce model](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/display/geforce.cc).
- The [86Box model](../../src/video/nvidia/) and the ASUS V7700 VBIOS
  2.15.01.13.
