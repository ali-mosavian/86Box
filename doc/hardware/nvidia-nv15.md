# NVIDIA NV15 / GeForce2 GTS hardware reference

This reference covers the ASUS AGP-V7700/32M TVR and the programming paths
exercised by its VBIOS, Windows 98 SE and Windows XP SP3. The register tables
describe the emulated interface and identify physical-hardware questions in
[Open hardware checks](#open-hardware-checks). For driver versions, trace
evidence, benchmark results and probes, see [NV15 validation](nvidia-nv15-validation.md).

| Chapter | Start here to implement |
| --- | --- |
| Board and display (this page) | PCI decode, firmware handoff, memory, scanout and display register map |
| [PFIFO and DMA](nvidia-nv15-pfifo.md) | Channels, objects, RAMHT/RAMFC, PIO and DMA packets, retirement and faults |
| [2D object programming](nvidia-nv15-2d.md) | Drawing objects, fills, GDI, blits, raw and indexed uploads, scaling and DMA copies |
| [Celsius hardware T&L and 3D](nvidia-nv15-celsius.md) | Vertex formats, draw commands, transform and lighting, sampling, pixel tests and context restore |

All offsets are hexadecimal. MMIO offsets are relative to BAR0 unless marked
otherwise. A method number addresses the bound FIFO object, while a PCI offset
addresses the GPU function unless marked 440BX. Registers and command words
are little-endian. R is read, W is write, RW is read/write, and W1C clears
the bits written as one.

## Board and address space

| Interface | ASUS AGP-V7700/32M TVR |
| --- | --- |
| PCI identity | NVIDIA `10DE:0150`, ASUS subsystem `1043:4016`, revision `A3`, VGA class `030000`, INTA |
| Local memory | 32 MiB DDR. BAR1 advertises a 128 MiB prefetchable aperture. The model masks offsets to installed VRAM and applies PFB tile translation. |
| BAR0, PCI `10h` | 16 MiB non-prefetchable, 32-bit MMIO |
| BAR1, PCI `14h` | 128 MiB prefetchable, 32-bit framebuffer aperture |
| Expansion ROM, PCI `30h` | 64 KiB aperture, enable at bit 0. The 44,032-byte ASUS 2.15.01.13 image has a zero byte checksum and a PCIR record at `0980h`. |
| Legacy decode | VGA I/O `03B0h–03DFh`, VGA memory at `A0000h–BFFFFh` as selected by VGA state, option ROM starts at `C0000h`. |
| Emulated profile | `nv15_asus_v7700_tvr`, ROM at `roms/video/nvidia/nv15/asus-v7700-tvr.rom` |

ROM SHA-256 is `a2bd9eebe3d96e1ced0817f707b30fecf3def03f5989bd0de03f23893da88604`.
[ASUS board manual](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v7700/v7700-103.pdf) · [Board ROM dump](https://vccollection.ru/?page_id=7965)

```text
CPU -- PCI config ---------------> resource decode, AGP and power control
    |-- BAR0 / VGA RMA ----------> PMC, PFIFO, PGRAPH, display, PRAMIN
    |-- BAR1 --------------------> PFB tile map --> local VRAM
    '-- system RAM / AGP aperture -> pushbuffers, vertices, textures
                                              |
                                      PFIFO DMA pusher
                                              |
                                      CACHE1 + RAMHT
                                              |
                                      PFIFO puller
                                              |
                                PGRAPH 2D / Celsius
                                              |
                                       color/depth in VRAM
                                              |
                                  PCRTC --> PRAMDAC --> display
```

### PCI and AGP

| Offset | Access | Programming contract |
| --- | --- | --- |
| `04h/06h` | RW/R | Command bits 0, 1 and 2 enable I/O, memory and bus mastering. Status bit 4 advertises the capability list. Enable bus mastering before FIFO or graphics DMA accesses system memory. |
| `10h/14h/30h` | RW | Size each resource by writing all ones to its address field and reading the mask, then program aligned bases. Restore command decoding after sizing. ROM decode also needs the ROM enable bit. |
| `34h`, `60h–65h` | R/RW | Capability pointer leads to PM at `60h`, then AGP at `44h`. PMCSR at `64h` controls device decode in the model. |
| `44h/48h/4Ch` | R/R/RW | AGP capability, status and command. Header reports AGP 2.0. The command low word `0102h` seen on both guests enables AGP at 2x. |
| 440BX `10h`, `B0h`, `B4h`, `B8h–BBh` | RW | Host aperture base, GART enable in AGPCTRL bit 7, aperture size and GART table base. Establish the table before enabling translation. Guest and GPU reads from the same aperture page must reach the same backing physical page. |

The bridge aperture is a system-memory mapping. GPU BAR1 maps local VRAM.
For an aperture-relative byte offset `a`, the bridge reads the DWORD at
`ATTBASE + 4*(a >> 12)` and takes bits 31:12 as the backing page address.
It preserves the low 12 bits of `a`.
For example, XP 71.89 configured a 64 MiB aperture at `E8000000h` and wrote
`00048300h` at aperture address `E80FD480h`. The bridge translated it to
`083FD480h`, and the GPU fetched the same word.

## BAR0 register map

| Block / offset | Access | Function |
| --- | --- | --- |
| PMC `000000h`, `000100h`, `000140h`, `000200h` | R/R/RW/RW | BOOT reads `015000A3h`. Interrupt summary, master interrupt control, engine enable. ENABLE bits 8, 12, 16, 24 and 28 gate PFIFO, PGRAPH, PTIMER, PCRTC and PVIDEO. Clearing an enabled PFIFO, PGRAPH or PVIDEO gate resets that engine in the model. |
| PBUS `001800h–0018FFh` | R / selected W | PCI configuration mirror. Implemented writes include cache line/latency at `00180Ch`, AGP command at `00184Ch`, PMCSR at `001864h`. `001850h` is the ROM shadow control, separate from the mirror. |
| PFIFO `002000h–003FFFh` | Mixed | Channel mode, DMA push/pull, CACHE1, interrupts. See [FIFO and DMA](#fifo-and-dma). |
| PVIDEO `008100h/008140h`, `008700h/008704h`, `008900h`, `008B00h` | Mixed | Interrupt / mask, buffer submission / stop, two overlay buffer banks and color key. The model latches a submitted buffer during vertical blank. |
| PTIMER `009100h/009140h`, `009200h/009210h`, `009400h–009420h` | Mixed | Alarm interrupt / mask, divider / multiplier, time low/high and alarm. |
| PFB `100000h`, `100200h/100204h`, `10020Ch` | R/RW/R | BOOT reads `1Ch`. CFG0/1 control framebuffer organization. `10020Ch` reads installed VRAM size in bytes. |
| PFB `100210h` | RW (modeled bit 31) | REFCTRL bit 31 enables automatic VRAM refresh. The model retains the enable bit through BAR0 and RMA. |
| PFB `100240h–1002BCh` | RW / status R | Eight tile regions at stride `10h`. Base at +0, limit at +4, pitch at +8, status at +C. Base bit 31 enables the region. Base/limit address mask is `07FFC000h`, pitch mask `0000FF00h`. This bank affects BAR1 and scanout. |
| PEXTDEV `101000h` | RW | Strap value read during firmware setup. |
| PROM `300000h–30FFFFh` | R | Option ROM contents through BAR0. |
| PGRAPH `400000h–40100Fh` | Mixed | Graphics control, context, traps, surfaces and Celsius restore. See [Graphics and scanout](#graphics-and-scanout). |
| PCRTC `600100h/600140h`, `600800h–600810h` | Mixed | Vblank interrupt / mask, scanout start/config/line and cursor offset/config. |
| PRAMDAC `680300h`, `680500h–68050Ch`, `680600h` | RW | Cursor position, PLLs, DAC control. GENERAL bit 12 selects RGB565 for the 15/16-bit VGA mode. Bit 20 selects 8-bit DAC components. |
| PRAMDAC `680848h/680880h` | RW (documented fields) | Flat-panel timing generator and panel clock/scaler controls. OFF is `20000022h` in FP_TG_CONTROL. FP_DEBUG_0 bit 28 powers down the panel clock. The TVR profile uses analog scanout. |
| VGA MMIO aliases | Mixed | `0C03C0h–0C03CFh`, `6013B0h–6013DFh` and `6813C6h–6813C9h` dispatch to the VGA port in their low 12 bits. |
| PRAMIN `700000h–7FFFFFh` | RW | Instance objects and FIFO tables. For byte offset `n`, backing VRAM address is `n XOR 01FFFFF0h`. This reverses the order of 16-byte blocks at the top of VRAM. |
| USER `800000h–9FFFFFh` | Mixed | 32 channel windows at stride `10000h`. PIO uses eight subchannels at stride `2000h`. In DMA mode, publish PUT at channel +`40h`, read GET at +`44h` and REF at +`48h`. |

### FIFO and DMA

The command path runs from the USER aperture or a DMA pushbuffer through
PFIFO CACHE1, handle lookup and PGRAPH. The [PFIFO chapter](nvidia-nv15-pfifo.md)
gives the register fields and a reset-to-submit sequence, including a
worked packet, expected GET/REF readbacks and driver trap recovery.

### Graphics and scanout

| Offset | Access | Programming contract |
| --- | --- | --- |
| `400100h–400108h`, `400140h` | Mixed | PGRAPH interrupt (W1C), status/source, interrupt mask. Read trap address/data at `400704h/400708h`. `400700h` bit 0 indicates modeled engine busy. |
| `400144h/400148h` | RW | Context control and user. CTX_CONTROL bit 16 marks the active context valid. CTX_USER gives channel in bits 28:24 and subchannel in bits 15:13. A channel mismatch or invalid context raises the PGRAPH context-switch interrupt and disables graph access. |
| `40014Ch–40015Ch`, `400160h–4001FCh` | RW | Selected object's five context DWORDs and cache for eight subchannels. The active register values apply to the selected subchannel. Load the cached values on a subchannel switch. |
| `40053Ch–400548h`, `400560h–40056Ch`, `400604h` | RW | Clip bounds, object clip bounds and raster operation. Each clip tuple is X min, Y min, X max, Y max. |
| `400640h/400658h/400670h/400684h`, `400710h`, `400724h` | RW | Starts of the surface offset/base/pitch/limit arrays, then type with flip banks and surface format. Color and depth use slots 2 and 3. |
| `400714h/400718h` | RW | Surface context validity and notifier state. Class method `0180h` binds the notifier DMA and `0104h` arms the notifier. |
| `40071Ch`, `400720h` | W/RW | Advance read index with value 1 for the 2D bank or 2 for Celsius. ACCESS bit 0 allows graph FIFO execution. |
| `400764h/400768h` | RW | Staged method and resolved data. Method bits 12:2 select the method, 18:16 the subchannel, 24:20 the channel, and 26 marks valid. When graph access permits, execute the pending stage before ordinary PFIFO pulls. Clear valid on completion. |
| `400B00h–400B7Ch` | RW / status R | PGRAPH copy of the eight tile descriptors. Apply this map to graphics surfaces. |
| `400E00h–400E3Ch` | RW | Texture bundle. In each pair of DWORDs, unit 0 precedes unit 1. The pair bases are `400E00h` offset, `400E08h` palette, `400E10h` format, `400E18h/400E20h/400E28h` control A/B/C, `400E30h` rectangle and `400E38h` filter. Format readback retains only bit 1 of the DMA selector. |
| `400E40h–400E6Ch`, `400E80h/400E84h` | RW | Combiner inputs/constants/outputs and final combiner, then packed blend control and blend color. Methods and MMIO update the same state. |
| `400F4Ch`, `400F50h/400F54h` | RW | Vertex DMA instance in bits 15:0, state DMA in 31:16. PIPE address / data. A complete data access advances the address by four bytes. |
| `600100h/600140h`, `600808h` | W1C/RW/R | Vblank interrupt, mask, current line in bits 10:0 and blank status in bit 16. |
| `600800h/600804h` | RW | DWORD-aligned display start in VRAM and source control. CONFIG bit 1 selects HSYNC start address on Celsius. In that mode a write during blanking is sampled before the next active line. |
| `60080Ch/600810h`, `680300h` | RW | Cursor VRAM offset, cursor configuration and X/Y position. VGA CRTC index `31h` also participates in cursor enable. |

In `400710h`, bits 1:0 hold surface type. Each flip field is three bits
wide. The 2D write/read/modulo fields start at bits 8/12/16, and the Celsius
fields start at bits 20/24/28. A render-target format change preserves both
flip banks. [Envytools NV15 blit methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml) · [Nouveau display registers](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h)

For packed YUV overlay, enable PMC bit 28 and program buffer `n`
at `008900h + 4*n`. Fields are eight bytes apart, in order from BASE
through LIMIT, luminance, chrominance, OFFSET, input size, input point,
X/Y increments, output point, output size and FORMAT. FORMAT mask
`0000FFFCh` gives the pitch, bit 16 selects YUYV, bit 20 enables color
key, and bit 24 selects BT.709. Submit the slot with `1 << (4*n)`
at `008700h`. The model latches it at vertical blank and raises the
slot's completion bit in `008100h` after scanning. STOP bit 0
disables immediately and bit 4 stops at the frame boundary.

### VRAM address translation

```text
 CPU BAR1 / scanout --> PFB descriptors ------+
                                              +--> 256-byte physical VRAM block
 graphics surfaces --> PGRAPH descriptors ---+
 PRAMIN ------------> reversed 16-byte instance blocks
 texture Morton -----> texel offset inside texture storage
```

The two tile banks have the same descriptor format and independent
contents. Untiled blocks map to themselves. In the model, PFB CFG0
bits 5:4 pick partition mode and 27:24 pick column bits. For partition
mode 0, 1, or 2, the partition-bit count is 1, 2, or 0 respectively.
Set `bank_shift = 2 + partition_bits + min(column_bits,9)` and
`row_bits = bank_shift - 8`. Mode 3 or a negative row-bit count
disables remapping. For an enabled descriptor whose pitch has a valid
status encoding, remap each 256-byte block with offset `o` into
that region as follows:

```text
 row       = (o / pitch) >> row_bits
 column    = (o % pitch) >> 8
 bank      = (row * (pitch >> 8) + column) XOR (row & 1)
 bank_row  = (o >> pitch_shift) & ((1 << row_bits) - 1)
 mapped    = base + ((bank << bank_shift) | (bank_row << 8))
```

The intra-block byte offset is preserved. The model obtains
`pitch_shift` by removing powers of two from `pitch >> 8` and adding
8 to the resulting exponent. The remaining odd term must be at most 7
and the exponent before adding 8 must be at least 1. Lower-numbered
descriptors take precedence on logical overlap. Program PGRAPH and PFB
coherently for a tiled display surface. The tile probe also deliberately
sets only PGRAPH so linear BAR1 can inspect physical pixel locations.
[Tile map implementation](../../src/video/vid_nv4.c)

## Programming sequences

### Reset, POST and Windows startup

```text
PCI enumeration
  |  Read 00h-0Bh, size BARs and ROM, assign bases, enable decode
  v
ASUS VBIOS POST
  |  VGA CRTC 38h selects RMA (3 address, 5 read, 7 write)
  |  I/O 03D0h-03D3h transfers four little-endian byte lanes
  |  RMA < 01000000h -> registers, >= 01000000h -> VRAM
  |  Probe straps, program PLL/PFB and initialize VGA
  v
INT 10h / VBE
  |  4F00h reports 512 x 64 KiB, 4F01h describes a mode
  |  4F02h sets mode, 4F03h reports it, AX=004Fh on success
  v
Windows driver handoff
  |-- 98 SE: NVMINI / NVCORE -> NVDISP.DRV -> desktop mode
  '-- XP SP3: PCI PnP -> nv4_mini.sys / nv4_disp.dll -> desktop mode
       |
       +-> PMC ENABLE (0200h): 01100011h -> 01110111h -> FFFFFFFFh
       +-> stop pusher/puller -> select DMA modes -> set tables and instance
       |   -> clear DMA PUT/GET -> set fetch -> enable push/pull and graph
       '-- GPU AGP command + bridge GART -> aperture access and DMA fetch
```

The PMC values are an observed driver sequence. For a new driver, enable the
engines required by each stage and keep push/pull disabled until the channel
and object tables are valid. Read back BAR assignments, engine state and
matching idle PUT/GET before publishing the first buffer.

Program RAMHT and RAMFC before enabling channel reassignment. For a
single DMA channel, configure its mode at `2504h`, select it in `3204h`,
set its pushbuffer instance at `322Ch`, initialize `3224h` and
`3240h/3244h`, then enable `3200h`, `3220h` and `3250h`.
Set PGRAPH's current channel and context-valid bit and enable graph access.
On context-switch interrupt, read the trap, install the requested context,
acknowledge `400100h` and re-enable access before retrying the queued method.

### First 2D operation and presentation

```text
GDI or DirectDraw
  -> bind 2D surfaces, clip and copy operation on a subchannel
  -> Win98 upload: class 61h for image data or 66h for stretched image data
     XP VRAM copy: class 9Fh, points at 0300h/0304h, extent at 0308h
  -> wait for retirement and read target pixels through BAR1
  -> program display start at 600800h when changing visible buffer
```

Bind the surface context and set format, pitch and base before submitting
pixels or extent. A clipped blit changes only the destination rectangle.
Class `61h` supports the observed raw Y32 and XRGB8888 paths. Class `66h`
uses FIFO setup at `0304h` for the observed stretched RGB565 transfer.

For a class `62h` RGB565 surface pair, bind source/destination DMA with
`0184h/0188h`, write `0300h=4`, pack source pitch low and destination
pitch high in `0304h`, and set source/destination offsets at
`0308h/030Ch`. Bind the clip and surface pair to class `9Fh` at
`0188h/019Ch`, select copy with `02FCh=3`, and send points and extent.
Points pack X low/Y high. Extent packs width low/height high. With a
four-pixel source row and clip X in `[1,3)`, pixels 1 and 2 copy
and both outside pixels retain their prior values.

For a flip queue on class `96h` or `9Fh`, set read/write/modulo with
`0120h/0124h/0128h`, then advance write with `012Ch`. Method `0130h=0`
waits while the indices match. The display side advances read with MMIO
`40071Ch`, or the class `9Fh` method `0134h=0` for its single display head.
Expect the waiter to retire once indices differ.

### First Celsius draw and context switch

```text
Create FIFO objects -> bind Celsius class 96h (or legacy 56h)
   -> 0184h/0188h texture DMA, 018Ch vertex DMA, 0190h state DMA
   -> 0194h/0198h color/depth surface DMA, 0200h-0214h target layout
   -> 0218h-0254h textures, 0260h-028Ch combiner, 0300h+ raster state
   -> set T&L mode at 03E8h, load transforms/lighting or use passthrough
   -> set array offsets/formats at 0D00h-0D3Ch for DMA vertices
   -> 0DFCh=5 -> 0E00h pairs of 16-bit indices -> 0DFCh=0
   -> wait for completion -> read color/depth or present the target
```

Target layout uses `0200h/0204h` for origin/extent, `0208h` for format,
`020Ch` for color/depth pitches and `0210h/0214h` for offsets. Pitches
and offsets programmed through these methods must be 64-byte aligned.
Set the clip, color mask, depth, blend and viewport explicitly. An
untextured first triangle can use passthrough vertices, an RGB565 target,
disabled depth/blend and a full color mask. The inline path uses
`17FCh` begin/end with data at `1800h`. The DMA path also accepts single
indices at `1100h` and contiguous ranges at `1400h`. For Z24S8 the upper
24 bits store depth and the low byte stores stencil. RGB565 selects
Z16 in the modeled depth path, including after MMIO restore.

For a linear RGB565 target, method `0208h=00000103h` produces
`400724h[11:8]=5` and `400710h[1:0]=1`. Writing `020Ch=00800040h`
sets color pitch `40h` and depth pitch `80h`. Read them back at
`400678h/40067Ch`. A passthrough triangle uses `03E8h=3`,
`0DFCh=5`, primary color at `0C6Ch`, and X/Y/Z float words written
to `0C00h/0C04h/0C08h` for each vertex. The Z write submits the
vertex. End with `0DFCh=0` and verify an interior pixel and an
untouched exterior pixel through BAR1.

For context switches, quiesce the graph and save the selected context,
surface state, DMA, textures, combiners, blend and relevant PIPE words.
Restore the selected object before resuming methods. Win98 71.84 and XP
71.89 can stage an `018Ch` bind through `400764h/400768h`, then set
`400720h=1` and poll `400F4Ch[15:0]` for the new instance. The bind
must retire with ordinary PFIFO pull stopped. [Envytools Celsius method and field definitions](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml) · [Nouveau context restore](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c)

### DirectX, OpenGL and gameplay

```text
DirectDraw / Direct3D HAL              NVIDIA OpenGL ICD
  -> display mode and flip chain        -> WGL pixel format and DMA channel
  -> upload textures, set RT and Z      -> swizzled textures and Celsius state
  -> draw with inline or DMA vertices   -> 0DFCh/0E00h indexed batches
  -> flip queue / PCRTC                 -> class 9Fh swap / PCRTC
                 \                     /
                  '-> visible VRAM <--'
```

| Stage | Win98 SE | XP SP3 |
| --- | --- | --- |
| DirectX mode and return | DxDiag runs D3D7/8/9 through the installed runtime. At D3D8 return, Detonator programs PFB tile base `168000h` with pitch `0800h`, then PCRTC CONFIG `2` and START `168000h`. The desktop must reappear on that page. | Inbox and 71.89 exercise DirectDraw and hardware D3D7/8/9. DirectDraw waits on the flip indices. The inbox DxDiag AGP flag can be unavailable while the PCI command register is programmed. |
| OpenGL startup and draw | The 71.84 Quake III trace binds Celsius on channel 3/subchannel 1 and submits `0DFCh=5`, packed `0E00h` indices, then `0DFCh=0`. | 71.89 loads `nvoglnt.dll`. Quake III on Deschutes uses the NVIDIA hardware ICD, AGP DMA, and the same methods on channel 2/subchannel 1. On Klamath an unsuccessful write-combined mapping can select NVIDIA `forceSW`. The inbox driver uses GDI Generic. |
| Gameplay and teardown | NFS III on 45.23 alternates PCRTC START `0` and `000B4000h` in HSYNC mode. Writes after vblank begins must take effect before active scanout. In 3DMark, follow format, pitch, color/depth target and restore state between tests. | NFS III on 71.89 exercises CACHE1 trap replay at the menu and the staged DMA bind at context restore. Check that geometry and textures reach the race and that returning to the desktop restores the display mode. |

Channel and subchannel numbers above come from the named captures. The
programming interface permits other channels and subchannels.

## Implement and verify

Use the [firmware probe source](../../tests/video/nv4_bios_smoke.py) as an
executable example with [assembly sequences](../../tests/video/nv4_bios_smoke.asm)
for register setup, pushbuffer construction and pixel
checks. Start with `--nv15` for PCI/ROM/VBE and add `--agp-cap`,
`--cache-pull-engine`, `--nv15-blit`, `--nv15-flip-index` and
`--nv15-celsius-class` to cover the interfaces in order. The
`--nv15-host-gpu vulkan` and `opengl` variants verify backend submission
and guest pixel readback. The host bridge uses the reference rasterizer for
states outside its accelerated subset, including stencil operations.

Use `BOX_VIDEO_TRACE=1 NV4_TRACE=errors` to capture PCI/AGP, BAR0/BAR1/RMA,
DMA, methods and software INT 10h with IRET. Use a debugger for direct
ROM far calls. Keep a separate trace for each driver/runtime and application
phase. [Trace controls](../../src/headless/README.md) · [Probe and capture evidence](nvidia-nv15-validation.md)

## Open hardware checks

| Area | Evidence needed |
| --- | --- |
| Reset, PLLs, straps, memory | Physical AGP-V7700 readbacks for reset values, PLLs, PFB timing/scramble programming, and tile layout and timing. REFCTRL manual refresh counters and DRAM timing remain open. |
| PFIFO and PGRAPH | The FIFO retains the retry and timeslice fields and exposes the modeled CACHE1 error in DEBUG_0. Physical reset state, retry and slice clocks, arbitration, DMA faults, context switching and notifier timing remain open. |
| Display and overlay | The flat-panel controls retain the documented fields. Physical reset values, FP_TG_CONTROL bit 13, START/latch timing, legacy cursor address precedence and secondary connector/DDC remain open. PVIDEO draws packed YUV. Planar format bit 0 bypasses overlay drawing in the model. |
| Celsius rendering | Validate fixed-function precision, state combinations, edge/LOD rules and uncommon methods on a physical GTS. Host GPU submission and software reference readback cover the tested states. |
| Guest behavior | Win98 66.94/71.84 stock NFS III texture inputs and 71.84 3DMark2000 multi-buffer exit still need a same-board comparison. XP RTM/SP1 DX8.1 needs a matching fixture. See the validation page for the exact reproductions. |

Implementation references are [NV15 device and register dispatch](../../src/video/vid_nv4.c),
[440BX host bridge](../../src/chipset/intel_4x0.c),
[AGP address translation](../../src/video/agpgart.c) and
[SDL3 graphics adapter](../../src/video/vid_nv4_sdl3.cpp).
