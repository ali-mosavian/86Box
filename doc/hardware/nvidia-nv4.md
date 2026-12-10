# NVIDIA NV4 / RIVA TNT

The RIVA TNT runs on the shared NVIDIA model described in the
[NV15 reference](nvidia-nv15.md): NV4's PFIFO, PGRAPH and classes are the
ones NV5 to NV15 build on. This page lists what NV4 does differently and the
choices the model makes for it.

## Board

| Board | Device | PCI ID, revision | Memory | BIOS |
| --- | --- | --- | --- | --- |
| Creative Graphics Blaster RIVA TNT (CT6710), AGP | `nv4_creative_tnt` | `10DE:0020`, `04h` | 16 MB | `creative-tnt-agp.rom` |

`PMC_BOOT_0` reads `20044000h`: foundry TSMC (bits 31–28, 2, NVIDIA's
`nv4ref.h`), major revision 0 and minor revision 4 (bits 23–16, envytools;
the PCI revision), architecture 4 (bits 15–12). `PFB_BOOT_0` is read-write (NVIDIA's
`nv4ref.h`): `RAM_AMOUNT` in bits 1–0 (3: 16 MB), `RAM_WIDTH_128` in bit 2
and `RAM_TYPE` in bits 4–3. The board is described by `nv4_chip` in
[`vid_nv4.c`](../../src/video/nvidia/vid_nv4.c).

## Bus and straps

The straps are latched from TVD[10:0] at reset (TNT datasheet; NVIDIA's
`nv4ref.h` names the same bits): bit 0 66 MHz bus, bit 1 subsystem IDs
from the BIOS (ROM `54h`), bits 3–2 memory type, bit 4 128-bit memory,
bit 5 AGP, bit 6 the 14.318 MHz crystal (clear: 13.5 MHz), bits 8–7 the
TV format (3: none), bits 10–9 the AGP features exposed (0 2x with
sideband, 1 1x with sideband, 2 2x pipelined, 3 1x pipelined), bit 11
OVERWRITE. Strapped for AGP, the chip has an AGP 1.0 capability at `44h`
(`STATUS` bit 4, next 0), with RQ 4, after a power management capability
at `60h` (`CAP_PTR` `60h`, next `44h`); the datasheet draft shows `44h`
alone. The BIOS's init script read-modify-writes the straps: bit 10
clear, OVERWRITE set.

PBUS mirrors PCI configuration space at `1800h`–`18FFh`. XP's in-box
resource manager reads the AGP capability (`1844h`), `AGP_STATUS` (`1848h`)
and `AGP_COMMAND` (`184Ch`) there. NVIDIA's resource managers take the bus
as AGP only when `1860h` bits 15:8 are `44h`, the power management
capability's next pointer.

## BIOS

"Riva TNT BIOS V2.04.6.18", Creative, dated 02/23/99: 32 KB, `55 AA 40`,
checksum 0, PCIR at `2DFh` naming `10DE:0020`, subsystem `1102:1015`.

- It reaches BAR0 through real mode access (CR38 3, 5 and 7 on ports
  `3D0h`–`3D3h`) after unlocking the extended CRTC with CR1F = `57h`.
- POST sizes memory (`C000:75AEh`): it writes `PFB_BOOT_0` = `1Fh`
  (`RAM_TYPE` 3, 128-bit, 16 MB), writes `NV4A` at the start of video
  memory and reads it back; on a mismatch it clears bits 0 and 2 (8 MB,
  64-bit). It leaves `1Fh`, and its sign-on reads "16.0MB SDRAM".
- VBE `4F00h` reports 4 MB (64 blocks of 64 KB) whatever the memory: the
  routine at `C000:0536h` returns the constant `40h`. A real board reports
  the same.
- VBE `4F15h` reads the monitor's EDID over DDC on CR3E–3F.

## Display

The VGA timings take the extended CRTC's high bits, as on NV3: CR25 bits 0–3
the vertical total, display end, retrace start and blank start bit 10, bit 4
the horizontal blank end bit 6; CR2D bits 0–2 the horizontal total, display
end and blank start bit 8. The BIOS's VBE mode `107h` (1280×1024, 8 bpp)
writes CR25 = `15h` for its 1066-line total, and its 1600×1200 modes
(`145h`, `146h`) need display end bit 10. Its display start
(`C000:048Eh`) writes the start address's bits 16–20 to CR19 bits 0–4 and
bit 21 to CR2D bit 5. Found by a VBE probe that draws every mode, with
`BOX_VIDEO_TRACE` and `NV4_TRACE` logging the CRTC writes.

`PRAMDAC_GENERAL_CONTROL` (`680600h`) picks an 8-bit DAC with bit 20 and
RGB565 for 16-bit scanout with bit 12 (NVIDIA's `nv4ref.h`; writable bits
`11131113h`, as on NV3). The BIOS writes `00101100h` for its 16-bit VBE
modes, `00100100h` for 32-bit ones and `00000110h` for 8-bit ones. Bit 4
passes direct colours through the palette, the drivers' gamma ramp
([DAC ports and palette](nvidia-nv15-display.md#dac-ports-and-palette)).

PCRTC `CONFIG` (`600804h`): NVIDIA's TNT drivers write 1, then 2 with
DirectDraw; 71.84 then writes `START` = `97000h` for its desktop after
DirectDraw's page-flipping test. Any of bits 0–2 makes scanout start at
PCRTC `START` ([display chapter](nvidia-nv15-display.md)).

`AR13` pel panning: the BIOS's VBE display start (`C000:6DE1h` onwards)
writes 2 × (x mod 4) in 8 bpp modes and 4 × (x mod 2) in 16 bpp modes, a
pan of whole bytes; 32 bpp modes get none. NVIDIA's Linux 71.86 leaves 8,
from text mode, in its 32 bpp mode.

## Video overlay

One window, from two buffers of 4:2:2 pixels, in PRAMDAC's page (register names from nouveau's `nvreg.h`; the
TNT2's and the RIVA 128's are the same). Interrupt status `680100h` and enable `680140h`, on `PMC_INTR_0` bit 16 (`nv4ref.h`).

| Register | Holds |
| --- | --- |
| `680200h` STEP_SIZE | Source texels a pixel in 2048ths, x in 15:0, y in 31:16. 71.86 writes `03FB0400h` for 320×240 in 640×480 |
| `680204h`, `680208h` CONTROL_Y, CONTROL_X | Filters. CONTROL_Y bit 0 mixes each row with the next, CONTROL_X bit 8 each texel with the next, by the step's fraction. NVIDIA's drivers write `1` and `110h` and nothing else (29.57 `videoInit_NV04`, 71.86, Win98 3.68, NT4's NV3 `class63VideoInit`), nouveau `1` and `111h`; their kickoffs clear CONTROL_Y bit 4. Bit names from nouveau's comments, read from bit 0 up (CONTROL_Y `1` is "BLUR_ON, LINE_HALF"): CONTROL_Y bit 0 BLUR, bit 4 LINE; CONTROL_X bit 0 WEIGHT, bit 4 SHARPENING, bit 8 SMOOTHING. What LINE, WEIGHT and SHARPENING do is not known (not modelled): no driver path varies them, NVIDIA's never sets LINE or WEIGHT and always SHARPENING |
| `68020Ch`, `680210h` | Each buffer's start, a byte offset in video memory |
| `680214h`, `680218h` | Each buffer's pitch |
| `68021Ch`, `680220h` | Each buffer's OFFSET. Bits 5:4 start its rows that many quarter lines down: 29.57's `class047KickoffBuffer_NV04` and 71.86 set bit 5 for a source half a line down (POINT_IN's t, bit 3), `class63KickoffBuffer_NV04` both from the low bits of the class's pitch. Of the drivers run under nvdisp's gsys-ovl, only XP 72.14 set bit 5. The other bits are not modelled (none seen) |
| `680224h` OE_STATE | The overlay engine's state: notify bits 0 and 4, in-use bits 16 and 20 (buffers 0 and 1), bit 24 the buffer shown last |
| `680228h` SU_STATE | The driver's in-use bits 16 and 20 |
| `68022Ch` RM_STATE | The interrupt handler's copies of the notify bits |
| `680230h`, `680234h` | The window's position and size, y and height in the high half |
| `680238h`, `68023Ch` | FIFO threshold and burst |
| `680240h` KEY | The color key, in the screen's pixel format |
| `680244h` OVERLAY | Bit 0 on, bit 4 where the key matches, bit 8 Y0 U Y1 V (clear: U Y0 V Y1) |
| `680280h`–`680288h` | Red, green and blue offsets of the YUV conversion; NVIDIA's defaults `69h`, `3Eh`, `89h`, BT.601's constant terms at about two levels a unit. A unit moves its channel two levels, red and blue down and green up as the offset grows. They carry brightness. XP 29.57's `ColourControl` writes `69h`+t, `3Eh`−t, `89h`+t for `IDirectDrawColorControl` brightness; its `GetTranslatedOffset`, as compiled, gives t = 62 for 749–750 (DirectDraw's default), 0 for 751–10000 and 1 below (the intent, from `GetOffsetTranslated`: 10000 at t = −105, 750 at 0, 0 at 62). When a program has set brightness and then hides the overlay, DirectDraw puts back the brightness the driver first reported (0, `GetOffsetTranslated` of `69h`) through the same callback, and 29.57 writes t = 1 (`6Ah`, `3Dh`, `8Ah`), one unit off its defaults (the program does not call it; `ColourControl` is the only writer of these registers). Contrast, hue and saturation stay in the driver (`vppColourControl` filters the surface). XP 6.50 and 72.14, Win98 3.68 and 71.84 offer no `IDirectDrawColorControl`; Linux 71.86's NV04 Xv adaptor has no colour attributes. nouveau's `XV_BRIGHTNESS` b writes `69h`−62b/512, `3Eh`+62b/512, `89h`−62b/512 |
| `68028Ch` CSC_ADJUST | NVIDIA's drivers write `10000h` once, at initialisation (29.57 `videoInit_NV04`, 71.86, Win98 3.68 and 45.23, W2K 3.75, NT4's NV3 `class63VideoInit`), nouveau 0. No driver path writes anything else, brightness included, so what it adjusts cannot be read from the drivers (not modelled) |

A buffer is free while its OE_STATE and SU_STATE bits differ. The driver hands it over by toggling its SU_STATE bit.
When the engine has shown it, it toggles the buffer's OE_STATE in-use and notify bits and raises the interrupt; the
handler takes the buffer as done when its in-use bits differ and its notify bits in OE_STATE and RM_STATE differ, and
acknowledges by toggling the RM_STATE one. Found by tracing 71.86's Xv overlay on the TNT2 (`NV4_TRACE`) and reading
its resource manager's overlay code (`nv-kernel.o`: initialisation, the buffer programming, the interrupt's two
halves). nouveau's overlay code zeroes the three states, toggles SU_STATE bit 16 and gives both buffers the same
start.

## VGA window banks

CR1D (writes) and CR1E (reads) move the `A0000h` window in 32 KB steps of
plane address in every memory mode, as on NV3. The BIOS's write pixel
(INT 10h `0Ch`) in VBE mode `104h` (1024×768, 4 bpp planar) sets both to 2
from line 512, 64 KB into each plane, and mode `106h` goes on to 4.

## PFIFO

NV4's PFIFO is the shared one ([PFIFO chapter](nvidia-nv15-pfifo.md)),
DMA_CTL VALID included: while PFIFO is enabled, a PIO channel selected in
PUSH1 reads VALID set. XP's in-box resource manager waits for it on NV4 (see
below). A linear DMA object's PTE needs no present bit, for the pusher and
for PGRAPH's DMA alike: nouveau's NV04 pushbuffers and notifiers leave it
clear. Its puller knows no method below `0100h` but the bind at `0000h`, not
REF_CNT (`0050h`): a data word for any other stops the pusher with
INVALID_MTHD (envytools' puller documentation). Its pusher reads no VRAM
(envytools `dma-pusher.rst`: on NV4 the pushbuffer object is in PCI or AGP
memory): a target-0 object raises DMA_PUSHER with MEM_FAULT (6), suspends
the pusher and leaves GET at 0 (`greg-pfifo-dma-tlb-vram-nv4`). CACHE0
holds one method that software hands to PGRAPH, which takes it with FIFO
access off; 3.68's PGRAPH interrupt handler replays methods through it
([PFIFO](nvidia-nv15-pfifo.md#cache0)). Before, CACHE0 read 0 and such a
replay polled its STATUS for good.

## 2D

NV4's 2D classes are the shared ones ([2D chapter](nvidia-nv15-2d.md)) and
draw into 8-, 16- and 32-bit surfaces. XP's in-box driver runs its desktop at
32 bpp: images from the CPU (class 61) in X8R8G8B8 into an X8R8G8B8 surface
pair (class 42 format 6), blits (class 5F) and GDI text (class 4A) there,
A8R8G8B8 images into an A8R8G8B8 pair (class 42 format 10), and GDI
rectangles into a Y32 pair (class 42 format 11) for its clears, and indexed
images (class 60) with A8R8G8B8 palettes into R5G6B5 surfaces. 29.57's
text is GDI group C's transparent data under group E's SIZE_IN, SIZE_OUT
and POINT, rows padded to SIZE_IN's width; before, group C took SIZE_OUT's
width as its row's, which scrambled every XP desktop's text. Detonator
3.68 at 32 bpp fills GDI rectangles with pattern ROPs (ROP object class 43,
pattern class 44, operation ROP_AND), and at 8 bpp draws X8R8G8B8 lines into
a Y8 surface pair.
Detonator 3.68's 16-bit desktop draws lines with class 5C (colour `304h`,
point pairs from `400h`). On the TNT2 at 8 bpp it outlines a rounded rectangle
with a pair and then polyline points from `500h`, wrapping from `57Ch` to
`500h` (39 points), and waits for the notify (`104h`, `100h`) behind them:
read from the stalled CACHE1 over the BAR and `NV4_TRACE=errors`. Linux 2.4's rivafb 0.9.2a sets its pattern through
NV1's class 18 (object `01008018h`), which the TNT still takes: shape
`308h`, colours `310h`/`314h`, bitmap `318h`/`31Ch`. rivafb and XFree86
3.3.6's riva driver draw rectangles and text with NV3's GDI class 4B (object
`0100804Bh`; word 1 `0302h`, `0902h`, `0C02h` or `0E02h` at 8, 15, 16 and
32 bpp: X24Y8, X17R5G5B5, X16R5G6B5 and X8R8G8B8, the lowest bit first) and
set surface offsets through NV3's surface classes 58 to 5B (`30Ch`): the
destination, the source, the colour and the zeta surface. Utah-GLX sets its
back and depth buffers with 5A and 5B before it draws with class 54.

The surfaces' `BLIMIT` registers (`400684h`–`400698h`) reset with
`TYPE_NULL` (bit 31) and `BBASE` with 0 (NVIDIA's `nv4ref.h`):
xf86-video-nv 2.1.17 binds no DMA object to its class 42 surfaces, writes
`CTX_VALID` (`400710h`) = `FFFFFFFFh` and draws on that reset state.

NV4 also has eight operation classes left from NV3's patchcords (envytools'
hardware test of invalid classes, `hwtest/nv04_pgraph.cc`). Two-input:
`10h` (clip), `15h` (colour key), `64h` (SRCCOPY_AND), `65h` (SRCCOPY).
Three-input: `11h` (BLEND_AND), `13h` (ROP_AND), `66h` (SRCCOPY_PREMULT),
`67h` (BLEND_PREMULT). Each takes NOP, NOTIFY and its notifier DMA
(`100h`, `104h`, `180h`). Its outputs, `200h`–`204h` (`200h`–`208h` with
three inputs), raise the missing-hardware interrupt (`PGRAPH_INTR` bit 4)
and turn FIFO access off. Any other method raises ILLEGAL_MTHD. NV5 has
none of them: there `64h`–`66h` are images ([NV5](nvidia-nv5.md)), and the
others are absent. Neither chip has NV10's `62h`, `7Bh` or `89h` (envytools'
`pgraph.cc`); the model took their binds and format methods before. Class 0,
the class of an object whose words read 0, is absent on every chip; the model
held its NOP in CACHE1 with no interrupt before, and now takes it.

Two channels drawing 2D share PGRAPH; the resource manager keeps them apart.
On the context-switch interrupt 29.57's `nvHalGrUnloadChannelContext_NV04`
reads 322 words of the outgoing channel and `nvHalGrLoadChannelContext_NV04`
writes the incoming one's back. Its 2D words are the vertex RAM
(`400400h`–`4004FCh`), `400500h`–`400584h` (the XY logic, `VALID1`,
`SOURCE_COLOR`, `MISC24`, `MISC32` and both clips), `400600h`–`40060Ch`, the
DMA registers `401000h`–`40100Ch`, and `DMA_PITCH`, `DVD_COLORFMT` and
`SCALED_FORMAT` at `400760h`–`400768h`. The model keeps them and draws every
2D class from them as on NV10 ([PGRAPH](nvidia-nv15-pgraph.md)); the clip
vertex is 13. Before, the TNT and TNT2 read 0 there and dropped the restore,
so a second channel's drawing changed the first's colour, its polyline's start
and its image's next row, and every class kept a copy of its own. With the words kept, two
channels' rectangles, GDI rectangles and bitmaps (groups A, C and E),
polylines, blits, triangle meshes and images (`61h`, the stretched `76h`,
the scaled `77h` and the indexed `60h`, the TNT2's `64h`) interleaved across
switches draw as on one channel under 3.68 (Win98), 6.50 and 29.57 (XP) on
the TNT and 71.84 and 72.14 on the TNT2 (nvclass two-channel cases, traced;
those RMs refuse `66h` and the TNT2's `76h`).

Under SRCCOPY_AND (operation 0) an image's source pixels of alpha 0, and an
A8R8G8B8 pair's in a blit, store nothing (envytools' class list, `64h`;
[2D chapter](nvidia-nv15-2d.md), Operations). Solid and GDI colours come in
X formats and never drop. Before, every pixel stored. On the TNT PGRAPH
answers the OPERATION methods with ILLEGAL and the RM sets the operation in
the object (traced). The nvclass `and0` cases (`5Fh` from an A8R8G8B8 pair,
`76h`, `77h`, `60h` with an A8R8G8B8 palette), `61h`'s op-0 cases and the
NV1-style `21h`, `36h` and `37h`, whose plain copy is operation 0, went from
PIXELS-DIFFER to PASS under 3.68 on the TNT and 6.50 (XP) on the TNT2.

## Direct3D

Classes 54h and 55h are the shared ones, drawn through gfx3d
([Celsius chapter](nvidia-nv15-celsius.md)). Their textures come through
DMA object A or B; XP's in-box driver, running the TNT as PCI, put them in
a paged PCI object in system memory (flags `0002103Dh`). 72.14 on XP keeps
NFS III's menu textures in AGP memory. Its DMA object A is linear AGP over
the aperture (flags `0003303Dh`, PTE `E0000003h`). The textures reach that
memory through M2MF from system memory, and draws switch textures often.
Found with `NV4_TRACE` (binds and methods) and `BOX_VIDEO_TRACE` (the
440BX's `ATTBASE` and aperture enable, and the aperture's translations).

Their methods never wait (envytools' `pgraph_class_d3d56.cc`; on the NV10
family `pgraph_class_emu_d3d56.cc`):

- Texture DMA objects A and B (`184h`, `188h`) bind as other DMA objects.
  A limit not ending on `FFh`, or an adjust in word A, is then a protection
  error where the chip checks the object: the TNT every object, NV5 not
  NULL or a wrong class, the NV10 family not NULL (as the surface binds).
- The 3D surface object (`18Ch`) is `53h`, NULL, or for NV10's `94h` and
  `95h` also `93h`. Another class is a data error under DEBUG_3 bit 23, and
  binds without it. The TNT marks only `53h` bound, in its context cache
  also when it raises.
- A value a state method does not take is a data error under DEBUG_3 bit
  20 and is stored all the same: a texture offset off 256 bytes, or a
  FORMAT, FILTER, BLEND, CONTROL, combiner or stencil field out of range.
- A draw without a 3D surface bound, or whose surfaces or texture DMA
  objects are not set up, is taken and draws nothing, as the 2D draws
  without their state ([2D chapter](nvidia-nv15-2d.md)). So is a `55h`
  triangle naming a vertex past its eight. envytools leaves draws untested.
- `55h`'s stencil test draws on a 32-bit target's Z24S8 zeta
  ([Celsius chapter](nvidia-nv15-celsius.md)).
- Vertices: the TNT holds SX and SY to signed 12.4 fixed point (truncated
  toward zero, held to −2048..2047.9375) and clears the low 6 bits of TU,
  TV and RHW; SZ stays a float (envytools' `pgraph_class_d3d56.cc`). The
  model converts the words so as it draws; the NV10 family keeps the floats.
- State: on the TNT family the methods write PGRAPH's Direct3D registers,
  each keeping envytools' bits (`pgraph_d3d56_regs`): the combiners
  (`400590h`–`40059Ch`), texture formats and filters (`4005A8h`–`4005B4h`),
  the TLV words (`4005C0h`–`4005E0h`), CONFIG, STENCIL_FUNC, STENCIL_OP and
  BLEND (`400818h`–`400824h`). The texture offsets go to MISC32_0 and _1,
  `54h`'s colour key to MISC32_2, `55h`'s combine factor to MISC32_3, the
  fog colour to MISC24_0 and CONTROL bit 13 to DVD_FORMAT bit 0. FORMAT
  loses bits 0, 3, 4, 6 and 11 (bit 1 picks B) and `54h`'s Y8 is stored as
  colour 0. A vertex's last word stores it: X, Y and the colour in XY vertex
  n, Z and the specular word in vertex 16 + n (`55h`: 8 + n, with U1 and
  V1), U, V and RHW in the vertex RAM at `400D00h`, `400D40h`, `400D80h`.
  Under `DEBUG_3` bit 5, which NVIDIA's drivers set, the second half goes to
  the vertex `VALID1` bits 19:16 name. An MMIO write of a combiner, CONFIG,
  STENCIL or BLEND word sets its method's `VALID2` bit. NVIDIA's resource
  managers save and load all of these with a channel (6.50
  `nvHalGrLoadChannelContext_NV04`). The volatile reset clears MISC32_0, the
  texture 0 offset, at each object switch, and the 2D classes write the
  MISC words too (a solid colour into MISC32_0). NVIDIA's Direct3D drivers
  send a state word only when it changed, with `53h` and 2D methods on other
  subchannels between draws (`nvSetDx6MultiTextureState`, XP 29.57; the
  RMs set `DEBUG_2` bit 28, so each switch is a volatile reset), so the 3D
  engine must keep its own copy. The model keeps one of each of these six
  words: a 3D method and an MMIO write (a resource manager's load) set it,
  the 2D and DVD methods and the volatile reset do not, and a draw reads it
  (`3d:D3D state across subchannels`). Before, the draw read the registers:
  nvclass's `53-clip-hv` and `53-target-*` cases, which send `53h` methods
  between the `55h` state and the draw, sampled the texel at 0. Whether the
  chip's copy takes an MMIO write is not known. The RMs move the registers
  alone (29.57 `nvHalGrUnloadChannelContext_NV04` reads MISC32_0–3 and
  MISC24_0 with the rest of PGRAPH, `nvHalGrLoadChannelContext_NV04` writes
  them back, nothing else), and XP's Direct3D shares the display driver's
  channel and sends every state word again once subchannel 7 held another
  object (`nvSetDx6MultiTextureState`), so a traced Direct3D 7–9 run on 6.50
  drew nothing after a load before a new offset. The model's copy takes the
  load: in nvclass's `55-chan-texture-offset` a `5Eh` colour leaves the red
  texture's offset in MISC32_0, a second channel takes PGRAPH, the RM loads
  the colour back (`BAR0 WRITE 40050Ch`), and the next draw, vertices only,
  is red where a copy that kept the method's offset gives green (3.68, 6.50,
  71.84, 72.14 and Linux 71.86 on NV4 and NV5). On hardware the case tells
  the two apart.
- W buffer (CONTROL bit 23): the depth is 1/RHW, not SZ, in unsigned fixed
  point over the zeta's range, held to 1. For D3DZB_USEW `nvSetDX6State`
  and `nvSetDx5TriangleState` (XP 29.57; 3.68 `sub_B00DC170`) set bit 23
  with Z format FIXED at 16 bpp and FLOAT at 32 (registry defaults), and
  `nvCalcRWFar` has the inner loop scale RHW by the far W, so 1/RHW is 1 on
  the far plane; only with both formats FLOAT does it scale by far W / 256
  at 16 bpp and by 1 at 32. A far W of 0 becomes 65536 at 16 bpp and 2^24
  at 32 (`nvSetWRange`). `nvClear2` (3.68 alike) fills the zeta with depth
  × FFFFh, or × FFFFFFh << 8, whatever the format.
- FLOAT Z (CONTROL bits 31:30 = 2): how the chip encodes the depth is not
  known; the model stores it as FIXED, which keeps the order. Searched:
  the drivers above (their clears and W setup treat it as FIXED), envytools
  (the name; NV10 moves bit 31 to RASTER `400E88h` bit 29). The one layout
  found is
  [xemu's NV2A](https://github.com/xemu-project/xemu/blob/v0.7.0/hw/xbox/nv2a/pgraph.c)
  (`convert_f16_to_float`, `convert_f24_to_float`): no sign, 0 only at 0;
  16 bits a 4-bit exponent biased by 7 over a 12-bit mantissa (largest
  511.9375), 24 bits the IEEE single's bits 30:7. It fits the drivers'
  ranges (far W / 256 stays under 512) but is not checked on the TNT.
- A swizzled target (`53h` FORMAT type 2, log2 width and height in bits
  23:16 and 31:24) draws in Morton order as the swizzled 2D surfaces lie,
  clipped to its size; it draws only if all of it lies inside its limit
  and video memory. Its zeta is taken as swizzled alike, which is not
  checked. `nvSetRenderTargetDX7` (XP 29.57, W9x 3.68 and 5.32) makes a
  texture target swizzled when it has no Z buffer or one of its depth, and
  `nvSetD3DSurfaceState` then sends type 2; 30.82 always sends type 1.
- X1A7R8G8B8 targets (`53h` color 6 and 7) draw their colour into the low
  24 bits and keep the top byte: gfx3d has no format for the 7-bit alpha
  under the X bit, so alpha writes and DST_ALPHA reads are not modelled.
  NVIDIA's Direct3D driver gives color 6 only to a 32-bit surface whose
  alpha mask is `7F000000h` (`nvCalculateSurfaceParams`,
  `nvSetD3DSurfaceState`, XP 29.57) and never sets `55h`'s alpha write.
- Y8 and Y16 targets, which no `53h` color code selects and only a
  register write sets, draw as the Celsius class draws its B8 and `0Ah`
  targets: a byte of blue, and green and blue bytes, with a Z24S8 and a Z16
  zeta. No driver or test shows the TNT's own; Y32 does not draw.

Class 48h, NV3's Direct3D 5 triangles, is on the TNT, the TNT2 and the
GeForce 256, not on the GeForce2 GTS (envytools' `test_invalid_class`).
PGRAPH takes its methods into 54h's state, for both textures (envytools'
`EmuD3D0`; `EmuEmuD3D0` on the GeForce 256 agrees):

- `304h` takes any texture offset. `308h` FORMAT gives NV3's colour format
  (bits 23:20) as 54h's 2-5, the colour key bit, the levels from bits
  31:28 down to 27:24 and a 2^(bits 31:28) square, and clears bit 1, so the
  texture comes through DMA object A; the TNT keeps the word in MISC32_2.
  `30Ch` FILTER keeps bits 4:1 and 12:9 and the LOD bias of bits 23:17.
  `310h` is the fog colour.
- `314h` CONFIG sets the origin, filters and address modes (0 becomes 9)
  of both textures, BLEND's shading and factors, and CONTROL's Z test and
  write, compare, cull, dithering and colour writes; CONTROL1 and 2 become
  `80h` and `222h`; the TNT keeps the word in MISC32_3. BLEND's texture map
  (bits 3:0) stays as it was (envytools' hwtest `MthdEmuD3D0Config`), and a
  `48h` draw does not read it (`3d:D3D0 texture map`). Before, the model
  wrote 4 there. The source mode
  (bits 11:10) reaches no register but MISC32_3, so a draw reads it there:
  mode 1 inverts the colour and alpha, 2 the alpha, 3 makes the alpha 1, as
  NV3's source colour stage (rnndb `nv3_3d.xml` names) and NV10's combiners
  ([Celsius chapter](nvidia-nv15-celsius.md#legacy-state-and-vertices)) do
  (`3d:D3D0 source modes`, nvclass's `48-source-*`). Before, the TNT drew
  every mode as mode 0. Where the TNT applies it against fog and the alpha
  test is NV3's order (after the test, before fog), a model choice: no
  hardware test covers the TNT's drawing.
  `318h` ALPHA sets CONTROL bits 11:0 and the alpha test.
- The vertex words (`1000h` on, `20h` each) go to the TLV registers;
  FOG_TRI is 54h's specular word with the fog byte inverted. The last word
  stores them in slot FOG_TRI bits 3:0, its bits 23:0 in MISC24_1, and
  draws the triangles of its bits 23:0, two of three indices as 54h's draw
  word.
- `188h`-`190h` bind the clip, the colour surface (`5Ah`, word A bit 25,
  bit 14 for a swizzled `52h`) and the zeta (`5Bh`, bit 26) where PGRAPH
  runs context methods. On the TNT they trap and the RM runs them (29.57
  `class048SetContextSurfaceColor`, `...Zeta`, `...Clip`);
  `class048Validate` sets PATCH_VALID once both surfaces are bound, the
  rule nouveau's NV4 code keeps.
- Model choices, as envytools leaves the draw untested: the texture blend
  is the class's MODULATEALPHA, not BLEND's map (NV10's emulation
  combines texture times diffuse, `08040000h`, as NV3 draws the class),
  and the surfaces are 5Ah's and 5Bh's in rows, swizzled only under word A
  bit 14, whatever 53h's SURFACE_TYPE holds. CONFIG bit 8 is open: NV10's
  emulation multiplies the texel alpha by the vertex's only with it set,
  the TNT model always does.
- Before, the class was missing and its methods raised ILLEGAL_MTHD; the
  nvclass `48-flat` case stopped its channel on every TNT and GeForce 256
  driver.

Open hardware checks for the legacy fields. Searched: envytools' rnndb
`graph/nv4_3d.xml` (names only), `pgraph_class_d3d56.cc` (value checks, no
drawing) and `pgraph_class_emu_d3d56.cc` (what NV10 makes of each word),
and what 3.68's DX5 state (`sub_B00DC170`) and XP 29.57's
`nvSetDX6TextureState` send. None shows how the TNT draws these,
so the guest cases (`tnt-matrix` suite) compare what every reading agrees
on and log the rest:

- Center origins (FORMAT bits 5:4 and 7:6 = 1): how far the texel grid
  moves. ORIGIN_ZOH applies to nearest sampling, ORIGIN_FOH to bilinear.
  Corner (2) is Direct3D's and OpenGL's grid, texel i centred at
  u × size = i + 0.5 ([nearest-point sampling](https://learn.microsoft.com/en-us/windows/win32/direct3d9/nearest-point-sampling)).
  NVIDIA's drivers send it: Direct3D unless TEXELALIGNMENT clears a bit
  (5.32's default 3; 3.68 `sub_B00DC170`, 29.57 `nvSetDX6TextureState`),
  and the OpenGL ICDs in Celsius TEX_FORMAT, where NV10 puts these bits.
  The model takes center as half a texel on, texel i centred at i (gfx3d's
  texel offset 0.5), by rnndb's names; 3.68's one centred draw
  (`sub_B00D3500`, a nearest copy on whole pixels) samples in place under
  that reading, not under one half a texel the other way. No source draws
  it; `*-origin-center` compares it. gfx3d takes one offset a texture, so
  with mixed filters and origins the magnify filter's decides.
  PGRAPH keeps one bit an origin, bit 5 (ZOH) and bit 7 (FOH), CENTER 0
  and CORNER 1 (NVIDIA's NV4 reference, FORMAT0/1); the FORMAT method
  stores the word less bits 0, 3, 4 and 6 (`pgraph_class_d3d56.cc`), so
  the class's 1 leaves the bit clear and 2 sets it. `48h`'s CONFIG writes 2
  for ZOH_MS (0) and 0 for ZOH (1) and FOH (2), and its TEXTURE_FORMAT
  clears bit 7; NV10's translation does the same to its bits 4 and 6
  (`pgraph_class_emu_d3d56.cc`). So `48h` draws ZOH_MS on the corner grid
  and ZOH and FOH centred, as NV3 does
  ([NV3 model choices](nvidia-nv3.md#model-choices)). In the traced nvclass
  runs no driver sends `48h` itself. `48-origin-*` compare the three.
- Address mode 4 (border): what the TNT takes outside the map; the classes
  have no border color. NV10 translates it to clamp, and so does the model.
  No driver sends it.
- MIPMAP_DITHER (FILTER bit 15): the pattern that picks one of two levels.
  3.68 sends it; NV10 drops it; the model blends the levels.
- Kernel sizes (FILTER bits 14:0) and the anisotropic bits 27 and 31. 3.68
  sends `1F1Fh` with both bits for anisotropic filtering; NV10 drops them;
  the model filters bilinear.
- `55h` argument 7 (TEXTURELOD) in stage 0: what it reads. No driver sends
  it; NV10 reads zero (and refuses it in `95h`); so does the model.
- BLEND MASK_BIT 1: rnndb names it LSB, but every driver sends MSB. The
  model tests the MSB either way: gfx3d's combiner mux has no LSB select.

## Driver behaviour

Where the Linux drivers differ from these: [Linux drivers](nvidia-linux-drivers.md).

- **Classes**: every RM's NV4 class list leaves out the TNT2's `63h`-`66h`
  and NV15's `7Ch`, so no driver makes them on the TNT (3.68's one table
  holds `63h`-`66h` and it refuses them with 5; otherwise the RM's
  unknown-class status). The NV5 lists hold `63h`-`65h`, and `66h` up to 45.23 only. How the
  lists were read: [2D chapter](nvidia-nv15-2d.md#what-the-resource-managers-let-a-channel-hold).
- **BIOS** (Creative 2.04.6.18): see above. On every VBE call it unlocks
  with CR1F = `57h` and writes CR2C; it never writes PCRTC `START` or
  `CONFIG`, so VGA and VBE modes scan out from the VGA start address.
- **XP in-box `nv4_disp`** (5.6.7.3, `nv4_mini.sys`): PnP installs it on the
  first boot. Its resource manager starts PTIMER (`NUMERATOR` `24h`,
  `DENOMINATOR` `0Dh`), sets an alarm 3 s ahead with its interrupt enabled,
  and within 0.1 s initialises again: `TIME_1` from the wall clock,
  `TIME_0` 0. It then loads channel 15 as a PIO channel by hand with the
  caches off (PUSH1 `0Fh`, DMA_CTL 0) and polls DMA_CTL bit 31, reading
  `PMC_INTR_0` and timing each poll on PTIMER, 250,000 times (about 6 s).
  Found by recording the board's inputs (`NV_TRACE_RECORD`) up to the crash
  and reading the minidumps on the guest's disk.
- **AGP** (XP in-box 5.6.7.3 and 72.14, Win98 Detonator 3.68 and 71.84):
  XP's `agp440` and Win98's PCI driver enable AGP 2x with sideband on the
  440BX (`A8h` = `302h`) and the TNT (`4Ch`) at boot. Detonator 3.68's
  resource manager sets its bus type to AGP (4) only when PBUS `1860h`
  bits 15:8 are `44h`; only then does it reserve AGP memory through the
  VMM's GART services. Its display driver, like XP's, sizes the AGP heap as
  the smaller of `MAXAGPHEAPSIZE` (default 512 MB, at most half of RAM)
  and the resource manager's configuration value `2Eh` (the AGP limit).
  With 0 at `1860h`, 3.68, 71.84 and XP's 5.6.7.3 showed DxDiag "AGP
  Texture Acceleration: Not Available", and Quake III named "RIVA
  TNT/PCI"; 72.14, which also reads `1860h`, showed "Enabled". None
  programmed the 440BX's GART table (`ATTBASE`) during DxDiag's tests, while
  NV3's 3.37 on the same Win98 does. Found by tracing PCI configuration and
  PBUS accesses (`BOX_VIDEO_TRACE`) under each driver and reading the 3.68
  resource manager's and both XP display drivers' code.
- **PGRAPH `DEBUG_3`** (`40008Ch`): NVIDIA's Linux 71.86 writes `10D4FF31h`
  on the TNT and `FAD4FF31h` on the TNT2; its resource manager adds bits 29
  (context methods), 30 (operation) and 31 for the TNT2 only. With nouveau's
  source, which says NV04 lacks those methods, and envytools' class models,
  that is why the TNT raises ILLEGAL_MTHD for them whatever `DEBUG_3` holds
  ([NV5](nvidia-nv5.md#model-choices)).
  3.68 on Win98 and 72.14 on XP write `10D4FF31h` on the TNT too.
- **Classes `80h`-`87h` on XP** (72.14; 29.57 and later): `nv4_disp`'s
  allocation escape takes them as devices and writes through the caller's
  parameter pointer; with none, Windows stops (`1000008Eh`). With one, 72.14
  refuses them (`1Dh`)
  ([2D](nvidia-nv15-2d.md#what-the-resource-managers-let-a-channel-hold)).
- **Class `48h`** (3.68 and 71.84 on Win98, 6.50 and 72.14 on XP; nvclass
  `48` suite): the RM runs the binds `188h`-`190h` that PGRAPH traps,
  writing word A bit 13 for the clip and PATCH_VALID (bit 24) once both
  surfaces are bound (29.57 `class048Validate`; 3.68 at the zeta bind).
  The RMs after 3.68 give a channel one of `5Ah` and `5Bh` at a time; with
  `5Ah` freed once bound and `5Bh` made after it, both stay bound and `48h`
  draws under 71.84, 6.50 and 72.14 too. 72.14 set PATCH_VALID at the colour
  bind alone in two of four traced runs of the same case, so a draw cannot
  count on it. On the MISSING_HW of `200h` and the PATCH_EXCEPTION of a
  draw, 71.84 and 72.14 write `DEAD000Bh` or `DEAD000Dh` into instance
  memory and stop the channel; 3.68 and 6.50 go on. Found with `NV4_TRACE`.
- **Overlays on Win98** (3.68 traced; the TNT2's 30.82 and 71.84 the same): the display driver scales a YUY2 overlay
  vertically through class `38h` (DVD subpicture, [2D chapter](nvidia-nv15-2d.md#38h-and-88h-dvd-subpicture)) into the
  buffer the overlay shows. Its DirectDraw asks the resource manager whether the overlay
  fits the mode (3.68's `NVCORE.VXD` `44D48h`): the watermarks come from the pixel, core and memory clocks, `100204h`'s
  latencies and the depth, and must stay under 512 and 256. At 1024×768×32 Win98 runs the monitor at 120 Hz
  (VPLL `670Ah`, 139 MHz): the CRTC's watermark comes to 531 on the TNT2 (150 MHz memory, `100204h` `41016293h`) and
  CreateSurface fails with DDERR_NOOVERLAYHW (`88760104h`), on the TNT too. At 1024×768×16 (266) it works. XP runs the
  mode at 60 Hz (65 MHz).
- **72.14 on XP** (and 71.84 on Win98, the same family): XP's `agp440`
  writes `ATTBASE` (`5000h`) once at boot, and it toggles `B0h` bit 7 around
  each mapping. The resource manager writes `BEEFCAFEh` at the start of each
  new AGP allocation and reads it back. Each Direct3D texture is a linear AGP
  DMA object over the aperture (`0003303Dh`, base `E0000000h`). For its
  fences it draws a 1×1 rectangle (class `5Eh`, colour format 1) whose
  colour is a running count into a Y32 surface at VRAM `97000h`, and reads
  it back through BAR1. One subchannel switches between the rectangle and
  class `54h` around every draw. Found with `NV4_TRACE` and
  `BOX_VIDEO_TRACE` during NFS III's menus.
- **72.14 textures on the TNT** (`nv4_disp.dll` 6.14.10.7214; addresses
  from its image base `10000h`): a texture keeps a linear copy, which Lock
  returns, and a swizzled copy in AGP, which class `54h` samples. The
  constructor (`A6F30h`) marks the swizzled copy current (+`F4h`); Unlock
  (`B4920h`) marks the linear copy newer (+`F0h`). A Lock while the
  swizzled copy is newer copies it into a 132 KB `TO_MEMORY` bounce with
  M2MF (`B83C0h`) and deswizzles it on the CPU (`126700h`). The CPU swizzle
  into AGP (`A3560h`, 32×32 blocks written through the aperture) runs only
  in the draw validation (`1C8F00h` → `1C8D80h`), for the context's current
  texture (+`26ECh`). The render state handler (`156F00h`) clears that
  texture on every new `TEXTUREHANDLE` (Direct3D 5), and the validation
  prepares before the state emission (`1F5130h`) looks the handle up again.
  A texture bound through a new handle is therefore drawn unswizzled; only
  one that stays bound across two draws gets swizzled. NFS III's DX5
  renderer binds each menu tile through its own handle: over its menus
  87,067 of 93,479 validations found no current texture, 22 textures were
  swizzled (the font among them), and the tiles' AGP pages were never
  written, so their draws sampled zeros or an earlier texture's pages.
  This is the driver's own logic, the same on a real TNT: NFS III's menu
  backgrounds stay black or garbled under 72.14 (matrix T3). Found with
  watchpoints on those addresses, aperture write logging and the M2MF
  copies' sources.
- **71.84 on Win98, 3DMark2000** (`nvdd32.dll` 7.1.8.4, loaded at
  `B00B1000h`): the default run ends in an unhandled access violation at
  `B0196990h` (`mov ecx,[eax+24h]`, eax = the colour surface's +`18h` = 0)
  as the fullscreen colour and depth surfaces are validated. `B00E7BA0h`
  cleared that link: releasing a cached primary surface object clears the
  shared object's +`18h` without checking that it still points back to the
  releaser, after `B0103507h`–`B0103617h` reused the object for the
  fullscreen chain. DirectDraw bookkeeping in the driver, with no chip
  access on the path; NV15 under 71.84 fails the same way, and without the
  Pentium III plug-in too. Found by logging the exception record at
  KERNEL32's `UnhandledExceptionFilter`.
- **71.84 on Win98, NFS III**: the DX5 renderer fills system-memory
  surfaces whose memory it set with `SetSurfaceDesc` (client memory, flag
  `100h`; `fpVidMem` the game's buffer) and Blts them into its AGP
  textures. The copy (`B0267BD0h`) takes the source from the driver's own
  surface object: its original allocation (heap base from `B00DEA70h` plus
  +`28h`), not `fpVidMem`. All 434 such Blts in the menus read that empty
  allocation, and 183 of the 189 textures the menus sample stayed zero
  (matrix T3). The same `nvdd32` also clears its current texture on every new
  `TEXTUREHANDLE` (`B01AA64Dh`), as 72.14 does. NV15 under 71.84 loses the
  same artwork; Detonator 3.68 draws the menus. Found with watchpoints on
  the Blt entry (`B0131580h`) and the row copy (`B01621D0h`).
- **29.57 on XP, 3DMark2000**: as the CPU speed test's second scene loads, an
  image goes to the screen through the stretched image from the CPU (class
  76h, object `01009076h`, operation ROP_AND). The display driver sets
  COLOR_FORMAT 1 (R5G6B5), SIZE_IN 1024×768 (`03000400h`), DX_DS and DY_DT
  `00100001h`, then sends the pixels through the pushbuffer (1.5 MB left at
  the hang). Found with a log of the last methods the puller took, dumped at
  the hang.

- **Xv blitters on Linux** (NVIDIA 71.86 "NV05 Video Blitter" and nouveau "NV
  Video Blitter" on the TNT2; xf86-video-nv sends the same methods): each
  picture is one scaled image from memory, class `77h`, COLOR_FORMAT 5 (Y0 U
  Y1 V) or 6, SRCCOPY, bilinear with a centre origin (`404h` = `0101xxxxh`),
  from a DMA object into the desktop's linear surface pair; YV12 is repacked
  to 4:2:2 on the CPU. Found with `NV4_TRACE` while a test client played.

- **Xv overlay of NVIDIA's Linux 71.86** ("NV04 Video Overlay", on the TNT2 too): its resource manager starts with both
  buffers free (OE_STATE 0 then `01000000h`, SU_STATE `00110000h`, RM_STATE 0) and the interrupt on, and programs one
  buffer for the first picture. It paints the key `0101FEh`, sets OVERLAY's bits one at a time by reading it back and
  turns the overlay on in a vertical blank. Later pictures wait for the interrupt that frees a buffer, which programs the
  next one or hands the same one over again.

## Model choices

- Clearing PMC_ENABLE bit 8, 12 or 28 resets PFIFO, PGRAPH or the overlay, as on the NV10 family and the RIVA 128
  (envytools `pmc.xml`: disabling a block resets it; nouveau and NVIDIA's drivers pulse the bits to reset the
  engines). Before, the TNT and the TNT2 only stopped the engine and kept its state.
- Host accesses to video memory are priced in AGP clocks (86Box's `VIDEO_AGP` timings, as its other AGP cards):
  the board has an AGP capability (`pci_agp_version`). They were priced in PCI clocks before, twice as long;
  XP's in-box miniport on the GeForce2 GTS clears 4 MB through the banked `A0000h` window with byte writes at
  start-up (64 banks of 64 KB at 4.37 ms each). Guest timing changed with it on every AGP board.
- BAR0 and BAR1 accesses wait for the bus too: once an access, at the timing of its size. Before, only the `A0000h`
  window waited, and BAR0 and BAR1 cost the CPU nothing: on a P2-300 at 66 MHz a dword written through BAR1 took
  1.25 CPU clocks and a BAR0 read 1 (RDTSC from a bare-metal boot floppy), faster than AGP 1x can carry. Now they
  take 5.25 and 95. BAR1, and BAR0 on chips that take whole registers, give word and dword accesses handlers of
  their own, so each is one bus access, not its bytes. The mappings' handlers wait; replays call the ones below
  them. Guest timing changed with it on every board.
- The DMA pusher takes the words a PUT write posts once the bus has carried them, at the board's bus and the AGP
  rate `AGP_COMMAND` enables ([bus](nvidia-nv15-bus.md#model-choices)). Before, it started 2 µs after any PUT
  write. Replays stay bit-exact: only the time the pusher starts changed.
- PGRAPH's M2MF copies, palette and scaled-image reads and notifiers in system memory take the same bus, after the
  pusher's. Before, they took no bus time. A DMA texture there takes a texel a pixel of each triangle, its bytes at
  most ([bus](nvidia-nv15-bus.md#model-choices)); before, none.
- The overlay (`pvideo`, `nv4_pvideo`) shows the buffer handed over last, from the next frame, until another is, whatever
  a driver writes to OE_STATE bit 24 meanwhile: 3.68 on Win98 uses buffer 1 alone and clears the bit in its interrupt
  handler before it hands the buffer over again (traced). Taken from the bit, a frame that started in between showed
  buffer 0, never programmed: a black frame now and then (one of about 30 sampled, in 2 of 30 runs). A
  buffer is done at the vertical blank that ends its first frame. Whether the chip frees it there or at the window's
  end is not known. The conversion is BT.601, with the color offsets moving each channel by two levels a unit from
  their defaults: the defaults fit coefficients near BT.601's at that scale only. A picture's pixels are taken
  nearest unless CONTROL_Y bit 0 and CONTROL_X bit 8 mix them linearly, from OFFSET bits 5:4 quarter lines down
  (see Video overlay). With both ignored, a DirectDraw overlay at twice its size showed its one-texel stripes with no
  shade between black and white under every driver (nvdisp's gsys-ovl). A 15- or 16-bit screen's key is compared as scanout expands it. Without the overlay Xv
  showed its blue color key.
- Class `77h` draws into linear surfaces too, with any of its operations, and
  from 4:2:2 pixels. It took only the swizzled copy of the
  drivers' texture uploads: the Xv blitters' `40Ch` stayed in CACHE1 and X
  hung, with the window black.
- Drawing takes no emulated time yet (`graph_busy` 0; the 2x1 pipeline
  fields and the charge's tests are in place). With it on, 3DMark2000's
  fill-rate test took far longer than it should on the TNT2
  ([NV5](nvidia-nv5.md#model-choices)).
- A method outside its class's envytools model raises ERROR (`INTR` bit 0,
  `NSOURCE` `40h`, `NSTATUS` `4000h`) and clears FIFO access
  ([PGRAPH](nvidia-nv15-pgraph.md)); before, it stayed in CACHE1. PATCH
  (`10Ch`) with data 1, or 0 with `DEBUG_1` bit 8 clear, raises MISSING_HW;
  data 0 with the bit set clears PATCH_VALID (word A bit 24) in the context
  cache. Data above 1 raises DATA_ERROR under `DEBUG_3` bit 20. Unless it
  raised MISSING_HW or DATA_ERROR, RAMIN's word A takes the cached word's
  bits 31–25 with PATCH_VALID clear (envytools' `MthdPatch` and its
  `is_valid_val`). The TNT2 raises MISSING_HW for PATCH whatever the data.
- A `54h`/`55h` vertex's last word (V, V1) without a 3D colour format
  (`SURF_FORMAT` bits 11:8 = 0) raises FORMAT_EXCEPTION (`NSOURCE` `200h`,
  `NSTATUS` `1000h`) under `DEBUG_3` bit 22, which NVIDIA's drivers set; the
  vertex is taken (envytools' `MthdD3D56TlvUv`).
- Classes `54h` and `55h` keep their state in PGRAPH's Direct3D registers
  (see Direct3D), which the resource managers' context save and load move.
  Before, the model kept it by channel ID outside them: the registers read
  0, and a channel's draw after a switch took no state the RM loaded
  (`3d:D3D state across a switch`). The NV10 family keeps the same classes'
  state in the Celsius registers and PIPE
  ([Celsius](nvidia-nv15-celsius.md#legacy-state-and-vertices)). Not
  modelled, as NVIDIA's drivers leave
  both bits clear: the X and Y shift under `DEBUG_0` bit 14 and NV5's RHW
  clamp under `DEBUG_2` bit 9. `48h`'s vertex words keep no `VALID` bits,
  as envytools leaves its last word untested.
- A `54h`/`55h` vertex's last word with some of the vertex's words missing
  (`VALID2` bits 6:0, 8:0 for `55h`) raises METHOD_CNT (`NSOURCE` `4000h`,
  `NSTATUS` `1000h`) when the vertex `VALID1` bits 19:16 name is not valid; a
  whole vertex sets its `VALID1` bit and names itself there (envytools'
  `MthdD3D56TlvUv`). See `VALID2` in [PGRAPH](nvidia-nv15-pgraph.md).
- With `DEBUG_2` bit 28, which NVIDIA's drivers set (`11D5F071h`), every object
  switch (method 0, or a method of another subchannel) does a volatile reset:
  `XY_A`, `XY_B[0]`, `X_MISC`, `Y_MISC` and `MISC32_0` clear, `VALID` keeps
  bits 31:28 and `VALID2` none, the clip codes become `55555555h`; `DEBUG_1`
  bit 0 says whether the last switch did it (envytools' hwtest
  `nv04_pgraph_mthd`, `pgraph_volatile_reset`). See
  [2D vertex and clip state](nvidia-nv15-pgraph.md#2d-vertex-and-clip-state).
- A 2D draw by an object without PATCH_VALID (word A bit 24) raises
  PATCH_EXCEPTION (`INTR` bit 0, `NSOURCE` `400h`, `NSTATUS` `1000h`
  INVALID_STATE), clears FIFO access and draws nothing (envytools rnndb
  `nv4_pgraph.xml`; greg's `greg-pgraph-patch-nv4-*`). The TNT has no
  IGNORE_PATCHVALID: `DEBUG_3` bit 31 does not store. Before, such a draw
  was dropped with no interrupt.
- PGRAPH's vertex state (`400500h`–`400538h`, `400570h`–`400584h`) keeps
  the TNT family's bits (envytools' `pgraph_vstate_regs`): XY_A `F013FFFFh`,
  VALID[1] `1FFFFFFFh`, DVD_FORMAT and SIFM_MODE at `400764h`–`400768h`. A
  DEBUG_0 write with bit 0 or 1 resets it, the clip codes to `55555555h`
  ([PGRAPH](nvidia-nv15-pgraph.md#debug-and-configuration)); NVIDIA's
  drivers pulse DEBUG_0 before every context restore. Before, the TNT kept
  the NV10 family's XY_A and VALID[1] bits and those two words at
  `400774h`–`400778h`, and the pulse cleared only VALID[0]. Found by greg's
  `greg-pgraph-debug0-reset` on NV4 and NV5.
- PRAMDAC TEST_CONTROL keeps bits 12 and 16; bit 16 (DAC power-down)
  blanks the screen, as on the GeForce boards ([display](nvidia-nv15-display.md#model-choices)).
  71.84 writes `10000h` for standby. Before, the picture stayed.
- PBUS ROM_TIMINGS (bits 5:0, envytools `pbus.xml`), PRAMDAC
  TESTPOINT_DATA and the TV block `680700h`–`68073Ch` keep what is
  written, with no effect: 29.57's `initDac` sets `680714h` bits 31:30 by
  read-modify-write. Before, they read 0.
- FFINTFC_ST2 (`400754h`, the method staged after the input queue) keeps
  bits 19:0 and its data (`400758h`) every bit (envytools' register test).
  The resource managers write `80000h` there at start-up (29.57
  `nvHalGrControl_NV04`) and save and restore both with each channel. The
  model never runs a staged method on the TNT family: no source gives the
  TNT's field layout. Before, both read 0.
- Class 76h draws, with NV5's class 66h methods less colour conversion.
  Before, it took only its context binds: 29.57's SIZE_IN stayed in CACHE1,
  the pushbuffer stopped with 1.5 MB to go, and the resource manager spun
  in `nvHalFifoIdleChannel_NV04` (`nv4_mini.sys` RVA `6B542h`–`6B59Bh`, the
  load base inferred from five EIPs) for good. It waits there with interrupts off until `CACHE1_DMA_PUSH` bit 8
  (buffer empty) is set, polling `PMC_INTR_0` itself. The 640×480×16
  frame stayed black.

- A machine reset (PCIRST#, which XP's and Win98's Restart assert through
  the chipset) returns every register to its power-on value
  (`nv_device_reset`, all NV boards): PMC, PFIFO, PGRAPH, PCRTC, PRAMDAC,
  the extended CRTC registers and PCI configuration. The rig tests check the
  reset itself; sampled frames of 72.14 on XP showed no difference between
  builds with and without it. XP's Restart goes through the BIOS screen
  back to the desktop on every chip (nvdrv restart cells: NV3 3.43, NV4 and
  NV5 29.57, NV10 and NV15 71.89). XP's VGA boot logo drawn as a 1280×480
  frame in two grey levels, seen after a restart, is still open.
- CR19, CR25 and CR2D extend the start address, offset and timings
  (`crtc_timing_extensions`), as on NV3. With PCRTC `CONFIG` set
  (`START_ADDRESS_NON_VGA`), extended scanout starts at PCRTC `START` and the
  VGA start bits are not added. A VGA mode starts at CR0C–0D whatever
  `CONFIG` says: Detonator 3.68 for Win9x leaves `CONFIG` 1 and `START` 0 as
  it hands the board to the VGA's modes, and Windows 98's shutdown splash
  then draws from CR0C = `80h` (trace on TNT2, the same frames on the TNT).
  That the board starts there is inferred: the driver depends on it. Before,
  the splash showed the text font at 0. Without the extension, VBE modes `106h`, `107h`
  and `11Ah` drew 1280×200 and modes `145h` and `146h` 1600×176. CR34–35 do
  not read the scan line (`crtc_scanline`, NV3 only): nothing shows NV4
  doing so.
- The horizontal blank end compares seven bits, with bit 6 from CR25 bit 4,
  whenever that end comes within the line: a rule that fits the drivers' and
  BIOSes' values, not documented hardware. NVIDIA's drivers end the blank at
  the line's last character, as xf86-video-nv does (`htotal - 1`). XP's
  in-box 1600×1200 blanks from 199 to 269 in a 270-character line, with
  CR25 bit 4 clear. On six bits the blank ended at 205. The svga core then
  drew the line's other 64 characters as a 512-pixel left border, past its
  2048-pixel lines, and every 1600-wide Windows mode (XP in-box, 3.68,
  71.84) lost its right 64 pixels. VGA text's ends and the BIOSes' 640-wide
  ones still compare six bits: on seven they would come in the next line.
  Found by tracing the CRTC writes (`NV4_TRACE`) of the mode.
- `PMC_BOOT_0` has the foundry bits. Without them (`00044000h`) nouveau,
  which takes `(BOOT_0 & FF00FFF0h) == 20004000h` with major revision 0 as
  an NV04, said "Unsupported chipset". XP's in-box driver and Detonator 3.68
  run the same with either value.
- `PMC_INTR_0` bit 31 is the software interrupt (NVIDIA's `nv4ref.h`:
  read-write), which `PMC_INTR_EN_0` = 2 lets reach INTA (`pmc_soft_intr`).
  NVIDIA's Linux 71.86 resource manager tests the interrupt line that way
  at start-up; without it, it failed `rm_init_adapter` ("does not appear to
  be receiving interrupts").
- `PFB_BOOT_0` keeps what is written to it (`pfb_boot_writable`); its reset
  value is `17h`. Read-only, it kept `17h` (`RAM_TYPE` 2) after the BIOS
  wrote `1Fh`.
- The capability list starts with power management at `60h`, then AGP at
  `44h` (`pci_pm`), as on NV10. Without it NVIDIA's Windows drivers ran the
  board as PCI (see Driver behaviour); NVIDIA's drivers decide over the
  datasheet draft, which ends the list at `44h`.
- D3hot in `PMCSR` leaves BAR0 decoding (BAR1, the VGA memory and ports go
  off). 29.57 enters standby and suspend with D3 at `1864h` and resumes
  through BAR0, writing D0 there last (`mcPowerEnterL1/L2/L3`,
  `mcPowerResume`). With BAR0 off as well, XP 29.57 stayed asleep.
- PBUS mirrors 256 bytes of configuration space (`pbus_mirror_size`), as
  on NV3 and NV10. With 64, the AGP capability read 0 through `1844h` and
  `1848h`.
- The board's straps are `5BFh`: 66 MHz, BIOS subsystem IDs, memory type
  3 (`RAM_TYPE` 3, as the BIOS writes to `PFB_BOOT_0`), 128-bit, AGP,
  13.5 MHz (the model's crystal; the BIOS's PLLs give the TNT's 90 MHz core
  and 110 MHz memory with it), no TV, 2x pipelined; the BIOS leaves `9BFh`
  (2x with sideband). `AGP_STATUS` is `04000203h` to match: RQ 4, sideband,
  1x and 2x. The datasheet's register pages give RQ 4, 1x only and no
  sideband, but its strap table exposes 2x and sideband, it lists sideband
  pins, and the board was sold as AGP 2x. `STATUS` is `0230h`
  (capability list, 66 MHz, medium DEVSEL). With straps 0 and no
  capability the board looked like a PCI card with 64-bit memory.
- DMA_CTL reads VALID for a PIO channel and after reset, and an empty
  pushbuffer with VALID clear loads its DMA object (`fifo_dma_ctl_valid`),
  as on NV10. Without it XP's in-box driver timed out after 6 s, enabled
  interrupts with the 3 s PTIMER alarm pending, and bugchecked
  (`0x100000D1`, a DPC at address 0, IRQL 2) a few seconds after logon.
  A DMA channel reloads it with the pusher off too: 29.57 (XP) frees a
  client with commands pending by switching to its channel by hand and
  polls DMA_CTL bit 31 with no bound
  ([PFIFO](nvidia-nv15-pfifo.md#channels-and-switching)). Before, the free
  never returned.
- NV4's 2D takes NV10's surface formats (`graph_2d_formats`): X8R8G8B8
  sources into 8-, 16- and 32-bit surfaces, 8- and 32-bit blits; and its class 61 takes NV10's image formats and operations
  (`NV_CLASS_FORMATS_2D`): R5G6B5, A8R8G8B8 and X8R8G8B8 into R5G6B5,
  32-bit, Y8 and Y32 surfaces, as does its class 60 for palette entries
  (`nv_iifc_class`). Its solid classes (4A, 5C, 5D,
  5E) carry the same rule: Y8, Y16 and Y32 fills, and X8R8G8B8 colours
  into R5G6B5. Lines into Y8 refused, 3.68's 8-bit desktop stopped at its
  first line. With 16-bit 2D only, XP's in-box driver at
  32 bpp stopped at its first image from the CPU: black icons, half a
  taskbar, then a hang.
- Pattern ROPs work on 32-bit fills and on blits (`graph_2d_rop3`), as
  on NV10. Without them 3.68's 32-bit desktop stopped at its first GDI
  rectangle: no taskbar, then a hang.
- The ROP and pattern classes (43h, 44h, 18h) bind a notifier at `180h`
  (`NV_CLASS_NOTIFY_DMA`), as nouveau's class headers give them. Refused,
  nouveau's NV04 EXA on Debian 7 left the bind in CACHE1 and X hung.
- Class 12, NV1's beta, takes `BETA_1D31` (`300h`) into the beta factor
  (`nv1_ctx_beta_class`), which BLEND_AND weighs by
  ([2D model choices](nvidia-nv15-2d.md#model-choices)). Missing,
  nouveau's NV04 EXA on Debian 7 left the method in CACHE1 and X stopped.
- Class 18 runs class 44's monochrome pattern methods (`nv1_ctx_pattern_class`;
  NV5 gains it too). Missing, it refused method `308h` and rivafb spun on
  the FIFO's free count at modprobe.
- NV4's class 5C draws lines as NV10's does, the class being the same on
  both (NV5 shares NV4's classes and gains it too). Without a method it
  refused its colour, and 3.68's desktop stopped drawing at its first line.
  A polyline point (`500h`–`57Ch`) draws from the last drawn line's end, as
  on NV3: 3.68's polylines need it. Refused, the point stayed in CACHE1 with
  no interrupt and the driver spun on its notifier for good. What a polyline
  with no line before it does is not known; it draws from 0,0. POLYLINE32's
  points (`580h` the x, `584h` the y) draw the same way: XP's 6.50 sends them
  for a polyline on the TNT2 (`NV4_TRACE=errors` shows `580h` blocked). With
  them refused Windows restarted from a serious error. CPOLYLINE's points
  (`604h` + 8i) draw the same way, each in the colour before it (`600h` + 8i);
  no traced driver sends them.
- A monochrome pattern's colour of alpha 0 stores nothing under ROP_AND, also
  when the ROP (`CCh`) reads no pattern: XP's in-box driver and 72.14 draw a
  horizontal dashed pen as class 5Ch lines (`480h`–`48Ch`, 64 pixels each)
  through a 64×1 pattern (`308h` = 1) with colour 0 = `00000000h` and colour 1
  opaque, the bits set before each line (traced on the TNT2 at 1024×768×32).
  Every other pattern colour in the traces has alpha `FFh` (`FFFFh` at 16 bpp).
  Stored, the dashes came out solid (GDITEST page 2). Alpha 0 as opaque under
  other operations is as before. Into Y8, an A8R8G8B8 colour's alpha is bits
  15–8, above the index: XP's in-box driver and 72.14 write `00000000h` for
  the gaps and `0000FF02h` for the pen, Win98's 71.84 `FF0000FBh` for a
  transparent background, `FF00FFFBh` for an opaque one and `0000FF00h` before
  solid lines, which stay solid (traces at 640×480×8; GDITEST page 2 then
  matches GDI's dashes, with 30.82, 71.84, in-box, 61.77 and 72.14). The other
  colour formats are not seen into Y8. A pattern with both colours transparent
  is not modelled (none seen). 29.57 and 6.50 draw those lines elsewhere.
- Antialiased text: in XP's 29.57 GDITEST's text page binds BETA4 (class 72h)
  and the indexed image class 60h 164 times each (traced; the glyph path is
  inferred from it). In-box's raw page shows its antialiased edges as a linear
  16-step coverage ramp, where GDI's own drawing uses a gamma table, so they
  differ on every antialiased cell. 72.14 and 29.57 show the same counts as
  in-box (their edges not read). 6.50 matches GDI at 32 bpp.
- The hardware cursor is a 32×32 A1R5G5B5 image in video memory at the address
  CR2F (bits 31:24), CR30 (23:17, bit 7 set) and CR31 (16:11) give, enabled
  by CR31 bit 0 and placed by `680300h` (`cursor_crtc`). Traced with
  `BOX_VIDEO_TRACE` under 3.68 on Win98 (GDITEST's cursor page): CR30 `FDh`
  on both boards, CR2F `00h` on the TNT (16 MB) and `01h` on the TNT2 (32 MB),
  CR31 `B9h` to `F9h`, at steps 8 (4 KB) apart, `680300h` exactly the cursor's
  position. Without it no cursor showed on Win98. A clear alpha bit XORs the
  colour and channels widen as on NV3: inferred (no image was read). With
  CR30 bit 7 clear the same address is an instance memory offset, whose
  16-byte blocks run down video memory as PRAMIN's do. NVIDIA's Linux code
  puts the image there: nvidiafb's `nv_hw.c` (CR30 `00h`, CR31 `BCh`,
  PRAMIN `17800h`) and rivafb's `riva_hw.c` (CR31 `FCh`, PRAMIN `1F800h`).
  The cursor registers reset before the cursor does, or a warm restart left
  it shown.
- CR31 bit 1 double-scans the cursor: each row on two lines, its `680300h` Y
  in mode lines (29.57's `dacProgramCRTC` sets it with CR09 bit 7; nouveau
  and xf86-video-nv). XP 29.57 on a TNT writes CR31 `02h` in its 320×240
  mode set and keeps the bit in each later write (`7Bh` shown, `7Ah`
  hidden; traced, gsys-mode). Ignored before, XP's pointer showed at half height
  and half way up in 320×240. Where the svga core draws a 320-wide mode on
  400 lines or more twice as wide, the cursor and the overlay cover two
  columns a pixel (`nv_pixel_shift`).
- CR24 bit 7 reads the attribute flip-flop and CR26 the attribute index with
  bit 5 (`crtc_attribute_state`, envytools `nv_vga.xml`); before, both read
  back the last write.
- `680514h` reads the PLL lock bits (`pll_locked`), bit 31 the VPLL's, set:
  the model's PLLs lock at once. After a VPLL write with a smaller P,
  NVIDIA's mode set waits for bit 31 to read set twice running, up to 100
  reads (29.57's `nvHalDacProgramPClk_NV04`; its MPLL and NVPLL routines do
  not wait). Read as 0, each wait ran out: three runs of 100 reads in a
  Linux 71.86 mode set on the TNT and the TNT2 (traced). 71.84 (Windows
  98) and 29.57 (XP) poll it too, on both: four to six polls of two reads
  in nvdisp's mode sets (nvdrv `drv-pll-lock`).
- `PRAMDAC_GENERAL_CONTROL` takes its bits (`pramdac_general`): the DAC
  width and the 16-bit format follow it. Ignored, the DAC stayed 6-bit and
  3.68's 8-bit desktop, which loads an 8-bit palette, lost every colour
  channel above 63: a black desktop and taskbar.
- The surfaces' limits reset to `80FFFFFFh` (`graph_surface_limit_reset`):
  `TYPE_NULL`, no limit until a DMA object is bound. At 0 every draw of
  Debian 6's `nv` was refused, starting with its 1024×768 clear, and X
  hung.
- Direct3D 5 and 6 textures outside VRAM's linear map are fetched through
  their DMA object for each draw, as Celsius fetches them
  (`dma_textures`). Refused, every textured triangle of XP's in-box driver
  was dropped: DxDiag's Direct3D 7 and 9 tests drew nothing. Each fetch gets
  memory of its own, kept until no held draw samples it. Before, a held draw
  sampled the texture fetched last whenever the renderer held draws
  (software on several threads, or a host GPU). Found reading the fetch path
  while tracing 72.14's NFS III menus, which switch AGP textures between
  draws; `NV4.3D` shows it with two triangles. A texture in system memory is
  kept across draws, with its identity, while its RAM reads the same
  ([Celsius chapter](nvidia-nv15-celsius.md)).
- A 3D clip that reaches past the color or depth surface's limit, or past
  video memory, ends at the last row inside them. Utah-GLX leaves it at
  16384×16384 and draws inside its windows. Refused, as before, its first
  class `54h` triangle stayed in CACHE1 and X hung.
- Class `54h`'s texture map (BLEND bits 3:0) follows Direct3D 5's
  TEXTUREMAPBLEND ([Celsius chapter](nvidia-nv15-celsius.md)). DECAL (1)
  takes the texel's alpha, as COPY (7) does. The TNT's GL driver in
  Utah-GLX uses DECAL for GL_REPLACE. XP's in-box driver draws 3DMark2000's
  smoke puffs with DECAL (logged): A4R4G4B4 texels fading in alpha, an opaque
  white vertex colour and SRCALPHA/INVSRCALPHA blending. 72.14 and
  3.68 using it is inferred from their frames. With the
  vertex alpha, every puff drew as an opaque white square; the fix was checked
  in a guest on Vulkan only. Found by logging each new 54h/55h state with its
  fetched texels during 3DMark's helicopter test. DECALMASK (5),
  MODULATEMASK (6) and ADD keep the vertex alpha through the class `55h`
  combiner. 3.68's DX5 state passes TEXTUREMAPBLEND's function through with
  the mask bit MSB (BLEND low byte `A0h`, `sub_B00DC170`); the mask modes mux
  on the texel alpha's MSB, as NV10 translates them, between the diffuse
  colour and the texel or its product with the diffuse colour. MASK_BIT 1
  (BLEND bit 5 clear) muxes on the alpha's LSB, in class `55h`'s MAP 5 too,
  as NV10 copies bit 5 into its combiner's mux select (envytools
  `pgraph_class_emu_d3d56`; rnndb `nv4_3d.xml` names the values). The TNT's
  own reading is not checked.
- Classes 54h and 55h draw on the TNT family with SX and SY as 12.4 fixed
  point and TU, TV and RHW without their low 6 bits (see Direct3D). Before,
  the floats were drawn: a vertex at x 4000 put its edge where the float
  lies, not at 2047.9375 (`54-vertex-fixed`, `55-vertex-fixed`).
- M2MF's pitches (class 39h, `314h` and `318h`) are signed 16-bit values
  ([2D chapter](nvidia-nv15-2d.md)). NVIDIA's Linux 71.86 reads OpenGL's back
  buffer bottom-up with PITCH_IN `FFFFFB00h` (−1280) for `glReadPixels`.
  Masked to `7FFFh`, every line read 31488 bytes on instead of 1280 back, and
  Quake III's screenshots came out black with bands of unrelated VRAM. Found
  by tracing the class 39h methods (`NV4_TRACE`) of a screenshot.
- An M2MF copy past its input or output DMA object is a PGRAPH error,
  `NSOURCE` DMA_R_PROTECTION or DMA_W_PROTECTION, with no record; the NV10
  family writes `4000h` to the record instead ([2D chapter](nvidia-nv15-2d.md)).
  Before, the copy waited in CACHE1, and XP 6.50 restarted the guest when
  the client freed the channel.
- PGRAPH's method access (`PGRAPH_FIFO`, `400720h`) is enabled at reset
  (`graph_fifo_access_reset`; NVIDIA's `nv4ref.h` marks ENABLED the reset
  value). nouveau's NV04 PGRAPH init never writes it: with access off, its
  kernel channel's first method waited in CACHE1 for good, 126 methods
  filled the cache, and fbcon logged a GPU lockup.
- PGRAPH's DMA takes a linear object's PTE without its present bit, as the
  pusher does since 0a7ed783a5. Requiring it, a NOTIFY into an object like
  nouveau's notifier (linear, PTE `00040002h`) wrote no record, and PGRAPH
  held the next method for good.
- On a host GPU, classes 54h and 55h keep VRAM with the renderer across
  their methods (`gpu_safe`, as the 2D classes;
  [Celsius chapter](nvidia-nv15-celsius.md)). Before, every vertex, state
  and draw method waited for the GPU and copied colour and depth back:
  NVIDIA 71.86's glxgears ran 49 times slower on Vulkan than in software,
  nearly all host time in that wait. The image classes (60h, 61h, 76h and
  their NV10 forms), the scaled image from memory (77h, the drivers'
  texture upload), lines (5Ch), triangles (5Dh), the texture from CPU
  class (7Bh), the surface classes (52h, 53h), the context classes
  (18h, 43h, 44h, 57h, 72h) and M2MF (39h) do the same ([2D chapter](nvidia-nv15-2d.md)); before,
  each dword of a desktop icon or glyph waited.
- PCRTC `CONFIG` keeps bits 0–2 (`pcrtc_config_mask`), and any of them
  selects PCRTC `START`. With bits 0 and 2 only (nouveau's NV04 header),
  the 2 that NVIDIA's drivers write read back 0 and scanout fell back to
  the VGA start: after DxDiag's third DirectDraw test, 71.84's desktop at
  `97000h` showed 387 lines down, under black.
- Extended scanout (CR28 bits 1:0 set) pans by whole bytes, not pixels:
  each frame starts (`AR13` >> 1) & 3 bytes past the start address
  ([display chapter](nvidia-nv15-display.md)), and the svga core gets no
  pel panning. When the core panned 71.86's 32 bpp desktop by `AR13` = 8,
  it moved 3 pixels into a left border of 0 and wrote before its line
  buffer (AddressSanitizer, at X's exit). The pan was then dropped, and the
  RIVA 128's 16 bpp desktop under XFree86 3.3.6 sat a pixel right.
- Extended scanout and the `A0000h` window address video memory linearly
  (the svga core's `fb_only`), whatever `CR14` and `CR17` say. Detonator
  6.50 for Windows 2000 leaves `CR17` = `A3h` (word mode) at 1024×768×32,
  where 72.14 writes `E3h`; the svga core applied word-mode addressing and
  6.50's desktop showed as two side-by-side copies with doubled lines after
  its first mode switch. Found by comparing both drivers' CRTC writes for the
  same mode (`NV4_TRACE`).
- `CR1A` bits 7:6 (sync off) put the display in DPMS: a black frame of
  the screen's last size ([display chapter](nvidia-nv15-display.md)), and
  a mode with the screen off keeps its width (text modes too). nouveau's DPMS
  off (Debian 7, `xset dpms force off`) writes `SR01` bit 5, then `CR17` bit
  7 clear and `CR1A` = `C4h`. Before, the stopped CRTC left the old 640×480
  picture on screen, and the screen-off width, in character clocks, made it
  80 pixels wide. Found by reading the VGA registers before and after through
  `/dev/port`. Detonator 6.50 for 2000/XP writes nothing for `SC_MONITORPOWER`
  1 (low power), so the TNT's and the TNT2's screens stay lit, as the
  GeForce boards' do (driver behaviour; display chapter).
- `CR39` other than `FFh` interlaces: the CRTC's vertical timings count a
  frame's lines and each field scans half, the odd field a row on (nouveau,
  xf86-video-nv and rivafb write half the horizontal total there, `FFh` for
  "interlace off"; 29.57's `ActivateInterlacedStereo` doubles every vertical
  timing as it sets it). Its reset value is `FFh`, as every BIOS traced
  writes at POST. Linux 71.86 offers 1200×900i: `CR39` = `3Ah`, VT `3FFh`,
  VDE `383h` (traced); ignored, every field scanned the whole frame. NVIDIA's
  Windows drivers offer no interlaced mode and write only `FFh`. `CR41`
  (nouveau's extra vertical bits) is never written by them.
- Without an extended pixel format (CR28 bits 1:0 clear) the VGA's renderer
  goes by 8 bits a pixel, whatever the mode before left. The svga core kept
  the extended depth: Win98's shutdown splash, a 320×400 VGA mode in 256
  colours after a 16 bpp desktop, showed twice in wrong colours under 71.84
  on NV5. Found by logging the core's depth and renderer at each change of
  the CRTC.
- CR1D–1E count 32 KB in planar modes too (`vga_bank_planar_32k`). With the
  8 KB unit, mode `104h` lost its bottom quarter and mode `106h`'s rows
  overran into the bars above.

## Verify

- `NV4.Card`, `NV4.Pfifo`, `NV4.2D`, `NV4.3D` and `NV4.Display`
  ([`vid_nv4_test.c`](../../tests/video/vid_nv4_test.c)) drive the TNT board
  at register level on the NV3 tests' rig; the 2D tests set up a PIO channel
  and objects as the TNT probes do, and the 3D test draws with the renderer
  holding its work, as a host GPU does.
- [`nv4_bios_smoke.py`](../../tests/video/nv4_bios_smoke.py) boots the real
  BIOS with a small test OS (see the [NV15 reference](nvidia-nv15.md#verify)).

## Sources

- NVIDIA RIVA TNT datasheets (DS-00001-001, 1997, and the 1998 draft),
  The Retro Web: straps, PCI configuration space, AGP capability.
- NVIDIA `nv4ref.h` (Linux `drivers/video/riva`): `PMC_BOOT_0`,
  `PFB_BOOT_0` and `PEXTDEV_BOOT_0` fields; envytools PMC: the NV4 `ID`
  layout.
- nouveau `nouveau_state.c` (Linux 2.6.32 and 3.2): the NV04 test.
- The Creative BIOS's disassembly and traces of it.
- nouveau `nvreg.h` and `nv04_crtc.c`: CR25 and CR2D bits and PCRTC
  `CONFIG` bit 0 on every NV4 and later chip.
- envytools `hwtest/pgraph_state.cc`: the vertex state's masks and what
  DEBUG_0 and DEBUG_1 writes reset; `hwtest/pgraph_class_d3d56.cc` and
  `pgraph_class_emu_d3d56.cc`: class 48h's methods (`EmuD3D0`,
  `EmuEmuD3D0`).
- Linux rivafb `riva_hw.c` (NVIDIA, 1993-1999) and nvidiafb `nv_hw.c`
  and `nv_setup.c` (NVIDIA, 1993-2003): the NV_ARCH_04 cursor in instance
  memory.
- nouveau `nv04_xv_ovl.c`: the overlay's register names, bit names and
  brightness.
- NVIDIA XP 29.57 `nv4_disp.dll` and `nv4_mini.sys`, Linux 71.86
  `nvidia_drv.o` and `nv-kernel.o`, read in a disassembler: the overlay's
  initialisation and colour control, standby and resume; with W9x 3.68
  `nvdd32.dll`, the W buffer's formats, RHW scale and clears.
- xemu `hw/xbox/nv2a/pgraph.c` (v0.7.0): the NV2A's float depth layouts.
