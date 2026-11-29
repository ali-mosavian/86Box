# NVIDIA NV10 / GeForce 256

## Board and firmware

The first target is the **ASUS AGP-V6600 SDRAM** with 32 MiB. The
GeForce 256 SDR and DDR use PCI device IDs `10DE:0100` and `10DE:0101`
respectively. DDR and Quadro are separate board profiles.

| Item | ASUS AGP-V6600 SDRAM |
| --- | --- |
| ROM origin | `Nv10sd.rom` extracted as data from ASUS `66SD104.EXE`, preserved without edits |
| BIOS banner | ASUS V6600 BIOS V2.10.01.04 |
| Size and checksum | 65,536 bytes, header `55 AA 80`, byte sum zero |
| PCI data structure | `PCIR` at `08CDh`, `10DE:0100`, VGA class, legacy x86 image |
| Subsystem bytes | `43 10 01 02` at ROM offset `54h`, interpreted as `1043:0201` |
| BMP table | Version 4.1 at `72h`, with DDC pin pairs `3Fh/3Eh` and `37h/36h` |
| ROM location | `video/nvidia/nv10/asus-v6600-sdram.rom` relative to the ROM set |
| ROM SHA-256 | `d00325f81beaf022e7e3e201db8198b7ef7916add9a3680bf8bb79cadd22164e` |
| Archive SHA-256 | `a076ee6543cbd8431f68d99c993bbf856c91e576bf49fe12ee8acfddb8f3f3a7` |

The archive catalog labels the update 2.10.02.04. Its included README
and the ROM banner both identify it as **2.10.01.04** for SDRAM.
The profile uses revision `10h`, `PMC_BOOT_0=01000010h` and
`PFB_BOOT_0=1Ch`. The revision agrees with NV10 captures. The straps
and reset values await measurement on an AGP-V6600 SDRAM.

PCI BAR0 exposes 16 MiB of registers. BAR1 advertises a 128 MiB
prefetchable window backed by 32 MiB of SDRAM. The emulator aliases
the extra space onto VRAM. The PCI capability list starts at `60h`
with Power Management 1.0, then links to AGP 2.0 at `44h`. AGP_STATUS
advertises 1× through 4×, Fast Writes and 32 queued requests. PCI
config and PBUS share AGP_COMMAND at `4Ch` and `184Ch`. The focused
probes check PCI BAR sizing and both views of the AGP registers.
[Captured NV10 SDR PCI configuration](https://lkml.rescloud.iu.edu/hypermail/linux/kernel/0312.1/1256.html)
[ASUS AGP-V6600 specifications](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v6800/E803_V6000.pdf#page=7)
[Envytools PCI configuration map](https://envytools.readthedocs.io/en/latest/hw/bus/pci.html)

```text
System PCI scan -> ASUS option ROM -> CRTC RMA reads and writes
                                    |
                                    +-> PFB_REFCTRL at 100210h
                                    +-> test writes near 88000000h
                                    +-> PFB_CSTATUS at 10020Ch
                                    |
                                    v
                            VGA POST -> INT 10h / VBE
```

Static disassembly finds the RMA write/read routines at ROM offsets
`4CC0h` and `4CDDh`. The memory probe at `069Bh` sets bit 31 in
`PFB_REFCTRL`, writes test words, reads `PFB_CSTATUS` and uses that
size to choose a second probe address. A separate routine at `0B9Eh`
reads that size and converts it to 64 KiB units for the POST banner.
VBE `4F00h` instead calls the fixed-size helper at `0BB2h`, which
returns 64 blocks of 64 KiB. The hardware-size register at
BAR0+`10020Ch` reports `02000000h` for the 32 MiB profile.
PRMDIO at BAR0+`6813C6h`–`6813C9h` and VGA ports `03C6h`–`03C9h`
share the palette mask, index, and data. The alias probe writes the
mask through PRMDIO and reads it through the VGA port.
[Envytools PRMDIO register map](https://github.com/envytools/envytools/blob/f102b823/rnndb/display/nv3_pramdac.xml)

PRAMDAC GENERAL_CONTROL at `680600h` selects the high-color
format and palette width. When CRTC pixel format is 2, bit 12
selects RGB565 and clearing it selects RGB555. Bit 20 enables
eight-bit DAC components. Detonator 3.68 writes `00101130h` for
RGB565. ForceWare's recovery path writes `00000110h` over RMA.
Separate probes check a displayed `7C00h` pixel and a palette
component whose high bits would be lost in six-bit mode.
[Nouveau scanout mode programming](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/crtc.c)

The captured POST writes `0001A009h` to NVPLL and `00007B0Ah`
to MPLL. With the inherited 13.5 MHz oscillator assumption these
decode to 120 MHz and 166.05 MHz.
ASUS documents four pixel pipelines and a peak rate of 480 million
pixels per second. The emulator uses NVPLL for PTIMER and VPLL for
scanout. Rectangle completion uses the greater of the estimated
core time at one pixel per NVPLL cycle and its read/write traffic
at 16 bytes per MPLL cycle. The model subtracts the programmed
scanout demand from the available SDR bandwidth when that leaves
positive bandwidth. PGRAPH STATUS bit 0 at `400700h` stays set
until the estimated time elapses. NOP-triggered notifications
and SYNC wait for that deadline. `--pgraph-timing` checks the
busy interval and the resulting pixels.

Celsius counts covered fragments before depth and alpha rejection,
with a peak rate of four fragments per NVPLL cycle. Each fragment
charges an estimated color write, destination read for blending,
enabled zeta traffic and one texel per active unit against MPLL
bandwidth. This is a throughput model. Texture cache behavior and
filter footprints need measurements on hardware. The serial renderer
and the worker bands produce the same counts. `--celsius-timing`
observes busy and idle around one triangle, and `NV10.RasterBatch`
compares both fragment and byte counts.

Quake III programs three
PFB tile regions at `100240h`–`10026Ch` for front, back and depth
surfaces. The eight programmable regions store a 16 KiB-aligned base
and inclusive limit, with BASE bit 31 enabling the region. A valid
pitch in 256-byte units is even and factors into 1, 3, 5 or 7 times
a power of two. STATUS reports enable, shift and factor. The tile
probe checks masks, the observed `0600h` pitch, and invalid `0300h`.
Detonator mirrors active regions into the separate PGRAPH tile
registers at `400B00h`–`400B7Ch`. BAR1, RMA and scanout use the
PFB regions. PGRAPH memory accesses use the graphics regions.
`CFG0` supplies the partition and column bits. NV10 maps 256-byte
chunks into VRAM banks and swaps adjacent banks in alternating row
groups. A region change updates address translation while preserving
the physical contents of VRAM.

`--pfb-tile-address` checks bank and row selection, the inclusive
limit and writes through BAR1. `--pgraph-tile` checks separate state
and PGRAPH reset. `--tiled-blit` crosses a tile block boundary.
`--celsius-tiled` tests color and Z16 writes and rejects an occluded
triangle. `--tiled-scanout` checks a pixel stored at its bank-mapped
address. Quake III renders textured Q3DM6 gameplay with both tile
maps active.
[ASUS V6600/V6800 hardware specifications](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v6800/E803_V6000.pdf#page=7)
[Envytools tile hardware tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/nv10_tile.cc) · [Envytools tile translation](https://github.com/envytools/envytools/blob/f102b823/nvhw/tile.c) · [Nouveau PGRAPH tile programming](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c)

## Technical sources

| Area | Source and scope |
| --- | --- |
| Board and option ROM | [ASUS V6600/V6800 manual](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v6800/E803_V6000.pdf) · [ASUS support](https://www.asus.com/au/supportonly/agp-v6600/helpdesk_download/) · [Archived SDRAM updater](https://apajalista.net/tiedostot/PC/Ajurit/Windows_98/Naytonohjaimet/66SD104.EXE) |
| Original hardware architecture | [NVIDIA transform and lighting paper](https://developer.download.nvidia.com/assets/gamedev/docs/TransformAndLighting.pdf) · [NVIDIA GPU evolution](https://download.nvidia.com/developer/presentations/2004/Perfect_Kitchen_Art/English_Evolution_of_GPUs.pdf) · [NVIDIA GeForce 256 technical papers and data sheet mirrors](https://help.vgamuseum.info/index.php/technologies/item/239-nvidia-geforce-256) |
| Device identification and address map | [Envytools chip families](https://envytools.readthedocs.io/en/latest/hw/gpu.html) · [PCI IDs](https://envytools.readthedocs.io/en/latest/hw/pciid.html) · [MMIO map](https://envytools.readthedocs.io/en/latest/hw/mmio.html) · [PMC and stepping fields](https://github.com/envytools/envytools/blob/f102b823/rnndb/bus/pmc.xml) |
| DMA and interrupts | [PFIFO register database](https://github.com/envytools/envytools/blob/f102b823/rnndb/fifo/nv4_pfifo.xml) · [DMA pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html) · [Nouveau NV04/NV10 register definitions](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nouveau_reg.h) |
| VRAM and tiling | [Nouveau NV10 firmware initialization](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/nv10.c) · [NV10 memory controller and tile fields](https://github.com/envytools/envytools/blob/f102b823/rnndb/memory/nv10_pfb.xml) · [Hardware tile tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/nv10_tile.cc) |
| Display and video | [PRAMDAC registers](https://github.com/envytools/envytools/blob/f102b823/rnndb/display/nv3_pramdac.xml) · [NV10 overlay registers](https://github.com/envytools/envytools/blob/f102b823/rnndb/display/nv10_pvideo.xml) |
| 2D and legacy 3D classes | [PGRAPH class list](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html) · [Hardware-checked surface masks](https://github.com/envytools/envytools/blob/f102b823/include/nvhw/pgraph.h) |
| Native Celsius 3D | [Class 56h method database](https://github.com/envytools/envytools/blob/f102b823/rnndb/graph/nv10_3d.xml) · [Method tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_celsius.cc) · [Pipeline state research](https://github.com/envytools/envytools/blob/f102b823/nvhw/pgraph_celsius.c) · [Transform and lighting research](https://github.com/envytools/envytools/blob/f102b823/nvhw/pgraph_celsius_xfrm.c) |
| Guest drivers | [NVIDIA Windows 9x archive](https://www.nvidia.com/ja-jp/drivers/win9x-archive/) · [ForceWare 71.84 release notes](https://download.nvidia.com/Windows/71.84/NVWinRel70Notes_7184.pdf) |

For undocumented behavior, prefer a physical board dump or a hardware
test. Vendor feature descriptions and legacy class IDs establish what
to test. They leave reset values, register masks and timing to be checked.

## NV5 reuse and NV10 differences

- Reuse VGA, ROM mapping, DDC and shared rendering primitives where the
  NV10 trace agrees. Verify PCI, MMIO, RMA, PRAMIN and display independently.
- NV10 retains legacy classes `42h`, `53h`, `54h` and `55h`. It adds
  NV10 surface and legacy triangle variants `62h`, `93h`, `94h` and
  `95h`, plus Celsius `56h`. Capture actual class bindings before
  routing methods. NV10 surface offsets have mask `07FFFFF0h`.
- NV10 exposes 32 USER channels in Nouveau's register definitions.
  The inherited TNT FIFO models 16. Verify channel masks, RAMFC save
  and restore, GET/PUT/REF, DMA target types and context switches.
- NV10 adds hardware transform and lighting through Celsius. Separate
  method and vertex state from transform/lighting and rasterization so
  legacy and native paths can reuse the same pixel operations.
- Verify PFB and PGRAPH tiling state and address translation with a
  small surface. Check notifier visibility, VBLANK, page flips and IRQ
  acknowledgements before changing performance.

## Windows 98 driver and bring-up recipe

Detonator 3.68's stock `NVAGP.INF` selects `[NV10]` for `0100`
and `[NV10DDR]` for `0101`. ForceWare 71.84's `NVAML.INF` maps
both to `[NV10]`. The inspected 81.98 package has neither PCI match.
The first Windows 98 SE run reached the new-hardware restart prompt.
On logged restart, `BOOTLOG.TXT` records successful dynamic
initialization of NVMINI and NVCORE, followed by loading NVDISP.DRV.
The display then stays black. A guest sample put 2,011 of 2,014
samples at `801ECC36h`. The instruction bytes match NVDISP.DRV at
file offset `11D6h`. It writes to `ES:[8040h]`, then polls a word at
`ES:[ESI+15Eh]` for a change from `FFFFh`. Correlate those accesses
with the FIFO trace before changing command retirement or notifier
behavior.

The boot trace resolves the first wait to USER DMA PUT `906Ch` on
channel 0. Detonator saves the NV10 DMA instance at RAMFC+`0Ch`.
The TNT model loaded RAMFC+`08h`, which holds the NV10 reference
counter, and faulted on instance zero. NV10 now uses 32 USER channels,
its RAMFC field layout, and per-channel references. It also accepts
non-increasing DMA packets and retires method `0050h` as a FIFO
reference marker. [Nouveau NV10 RAMFC layout](https://android.googlesource.com/kernel/common/+/e32795503de02da4e7e74a5e039cc268f6a0ecfb/drivers/gpu/drm/nouveau/core/engine/fifo/nv10.c)

The resumed boot reached a PGRAPH context-switch loop. NV10 control
and user registers live at `400144h` and `400148h`. The active
context bank starts at `40014Ch`. The cache starts at `400160h`
and includes the object trap word. The trap address encodes the
subchannel at bit 16 and the channel at bit 20. After these changes
the driver acknowledged the switch and reached accelerated 2D setup.

The 2D setup uses class `62h` for source and destination surfaces
and class `64h` for indexed uploads. Class `62h` recognizes the
NV10 DMA bindings and 64-byte surface and pitch alignment. The
`64h` upload shares the RGB565 palette and upload path used by
`60h`.

Detonator's first GDI operation clears a 640×480 RGB565 rectangle
with class `4Ah` method `0404h`. The application object is initialized
without a surface link. On NV10, PGRAPH must resolve the object handle
and set bit 25 of CTX_A. The TNT software-patch path leaves that link
unset because the NV10 ISR expects hardware to set it. The surface
methods are `0198h` for GDI, `019Ch` for class `5Fh` blits and
class `61h` bitmap uploads, and `01A0h` for class `64h` indexed bitmap
uploads. Matching this behavior allows the driver to compose the desktop.
[Envytools PGRAPH object binding tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_mthd_grobj.cc)

```text
NVDISP submits USER DMA PUT
  |
  v
PFIFO loads RAMFC, decodes packet and resolves RAMHT handles
  |
  v
PGRAPH requests a context switch if the DMA channel changed
  |
  +--> NVIDIA ISR installs current and cached A/B/C/I/T, then resumes FIFO
  |
  v
class 62h programs VRAM DMA, RGB565 format and two pitches
  |
  v
class 4Ah binds surface and clears the screen
  |
  v
class 61h / 64h binds surface and streams bitmap data
  |
  v
class 5Fh blits the prepared desktop pixels to the visible surface
```

The NV10 ROM probe and the RAMFC, packet, context, surface, fill,
and upload probes check these stages in isolation. Windows 98 SE
reaches a 640×480, 16-bit desktop. DirectX 6.1a DxDiag identifies
GeForce 256, NVDISP.DRV 4.12.01.0368, NVMINI.VXD and a 31.5 MB
video memory estimate. DirectDraw and Direct3D acceleration are
enabled in DxDiag. Its software and hardware spinning-cube tests both
render and report success.

### DirectDraw video overlay

NV10 moves the video overlay from PRAMDAC to PVIDEO at BAR0+`8000h`.
Detonator 3.68 accepts a `YUY2` surface in video RAM and writes slot 1
at `8904h`–`895Ch`. A 64×32 source at VRAM `01000000h` uses a
128-byte pitch and a 128×64 destination at (160,100). The driver sets
`FORMAT=00010080h` and submits the slot by writing `10h` to `8700h`.
`DDOVER_HIDE` writes `11h` to `8704h` for an outstanding buffer or
clears STOP when both buffers have completed.

```text
DirectDraw UpdateOverlay
  -> program source, scale, destination and format in PVIDEO slot
  -> write BUFFER (01h or 10h)
  -> latch on vblank
  -> sample packed YUYV or UYVY and compose over primary scanout
  -> report that slot at the next vblank, then driver acknowledges INTR
  -> STOP restores the primary pixels
```

The `--pvideo` probe displays a two-pixel YUYV color-key pattern,
switches to a scaled UYVY pair, and checks the restored desktop pixels.
`--pvideo-irq` also verifies slot status, interrupt masking, and
write-one-to-clear acknowledgement. PVIDEO is enabled by PMC bit 28
and signals PMC interrupt bit 16. Detonator 3.68 on DirectDraw 7
showed a red-and-white YUY2 frame, flipped to green and back, and
hid the overlay. The trace shows queueing and acknowledgement of
slots 1, 0 and 1. Sampling currently uses nearest neighbors. Exact
filtering and interrupt timing remain unverified on hardware.
[Nouveau overlay programming](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/overlay.c) · [Envytools PVIDEO register map](https://github.com/envytools/envytools/blob/f102b823/rnndb/display/nv10_pvideo.xml)

[Envytools PMC routing](https://envytools.readthedocs.io/en/latest/hw/bus/pmc.html)

### Driver startup after Detonator 3.68

Detonator 45.23 selects the normally inactive DMA channel 30 in
CACHE1, installs PCI DMA context `1482h`, clears `DMA_CTL`, and
enables the pusher with both PUT and GET at zero. Its NVCORE loops
on bit 31 of `DMA_CTL` and waits on PTIMER between reads. At this
point the context descriptor is `0002903Dh` with limit `0200h`.
PFIFO now loads that context before fetching any words. The
`--fifo-empty-context` probe reproduces the same channel and
descriptor with no backing pushbuffer page. The driver proceeds
past the wait into GDI object setup. The next trace shows class `5Ch`
sending `0198h` to bind its class `62h` surface, then waiting while
the emulated software trap leaves the surface unbound. The same
hardware surface patch used by class `5Eh` now handles this binding.
`--line-surface` checks the CTX_A bit and the absence of a software
trap. The following object is the class `5Dh` solid triangle. Its
`0184h` clip binding first stalled the puller. Classes `5Ch`–`5Eh`
now share native clip, pattern, ROP, beta, and `0198h` surface
binding. `--solid-triangle-setup` also checks operation and solid
color format. The driver retires that setup sequence. The
`--draw-solid-triangle` probe submits three packed vertices and checks
integer top-left coverage on an RGB565 surface.

The 45.23 interrupt handler compares CACHE1 PULL1 at `3254h` with
the subchannel nibble in ENGINE at `3280h` before servicing a
software-object trap. PGRAPH submissions update PULL1 to engine 1.
A software trap reports the engine already bound to its subchannel.
A software OBJECT bind over PGRAPH therefore reports 1 until the
handler changes that binding. A later software method or a bind on
an unused subchannel reports 0. The trap leaves CACHE1 GET on the
current entry until the driver advances it.
`--cache-pull-engine` checks all three cases.

```text
RAMHT software OBJECT or method on a software subchannel
  -> PFIFO PULL0.DEVICE_SOFTWARE, PULL1 = trapped subchannel's engine
  -> NVCORE checks PULL1 against ENGINE[subchannel]
  -> driver binds the software object or executes its method
  -> driver advances CACHE1 GET and re-enables the puller
```

A fresh 45.23 boot reaches the 800×600 Windows 98 desktop and accepts
keyboard input. On the first Direct3D application launch, NVCORE
creates classes `65h` and `61h` on DMA channel 1 and sends
`0180h` to install the notifier on both. Class `65h` also has
native clip and other image contexts at `0184h`–`0198h`, a surface
handle at `019Ch`, and dither, operation and color format at
`02F8h`–`0300h`. Both classes share the pitched RGB565 upload path.
`--native-ifc` and `--cpu-upload` check notifier binding and
the output of a two-row upload, including untouched padding.

When it first creates a class `56h` Direct3D device, 45.23 submits
`072Ch`–`0734h` with the words `0, 0, 3F800000h`. NVCORE lists
these methods in its software method tables. On NV10 the interrupt
handler writes the payloads to PIPE DATA at `400F54h` after selecting
`6A80h`, `6A84h` and `6A88h` at `400F50h`. That is lighting
context slot `28h`, which supplies the distant eye vector during
lighting and can also contribute a fog bias. The driver retires all
three traps and then sends the native fog-plane methods
`068Ch`–`0698h`. Those four words appear at PIPE address `6780h`.
PIPE DATA advances the address by four bytes on each dword
access. The modeled eye, fog-plane and viewport registers share
the current Celsius channel's transform state.

```text
class 56h 072Ch–0734h -> PGRAPH software interrupt
  -> NVCORE sets PIPE ADDRESS and writes PIPE DATA -> lighting context 28h
  -> NVCORE acknowledges the interrupt -> PFIFO resumes
  -> class 56h 068Ch–0698h -> transform context 38h (fog plane)
```

Quake III with 45.23 also issues class `56h` method `1638h` after
texture DMA. NVCORE includes `1638h`–`1644h` alongside the
`072Ch`–`0734h` software methods in its dispatch tables. On NV10
these commands follow the same PGRAPH trap and acknowledgement path.
`--celsius-software` and `--celsius-software-window` each check one
method, its payload and FIFO continuation.
`--celsius-pipe` checks indirect reads, writes, and address advance.
`--celsius-fog-plane` checks native method writes through the same
indirect register interface. Fog rasterization still needs validation.

The first 45.23 Direct3D hardware T&L draw submits three vertices
through `1400h` to a 64×64 RGB565 target with a 512-byte color
pitch. It disables the depth test (`030Ch = 0`) while leaving the
depth write mask on (`035Ch = 1`). The bound zeta pitch is only
64 bytes. Zeta layout validation and writes are gated by the
depth-test enable. `--celsius-depth-disabled` checks one triangle
with those pitches and verifies that the sampled zeta word is preserved.
Detonator 45.23 then passes the Direct3D 7 hardware T&L probe,
including the lit green RGB565 interior and black exterior pixel checks.

The 45.23 state restore also visits PIPE address `0000h`. Its first
16 words hold the eight interleaved vertex offsets and formats
accessed by methods `0D00h`–`0D3Ch`. Both paths feed the same
Celsius vertex fetch state. `--celsius-pipe-array` programs one
attribute through PIPE and checks the triangle drawn from its array.

Class `56h` PIPE addresses `0040h`–`004Ch` follow the eight
vertex offset/format pairs. They expose primitive mode, edge flag,
an additional control word and vertex state. Programming a format
updates the last active attribute in the low five bits of state;
programming a new offset clears the inline position field.
The NFS III driver writes mode 8 before saving and restoring the
vertex registers around PGRAPH context switches.
`--celsius-pipe-vertex-state` checks the mode and one active
attribute.

NVCORE 45.23 reconstructs the low byte of each class `56h`
vertex format immediately before restoring the 16 PIPE words at
`0000h`. The component counts come from the eight nibbles in
transform word `653Ch`, with attribute 0 in the low nibble.
For each attribute the driver preserves the format type and
puts the count in bits 4–7. Its first NFS III menu uses
`00002444h` for XYZW, packed primary and secondary colors, and
two texture coordinates. A zero result clears every count and
leaves the next `1800h` inline stream without a vertex layout.
`--celsius-pipe-components` checks one texture attribute's nibble.

```text
PGRAPH context switch
  -> NVCORE saves vertex formats and transform word 653Ch
  -> NVCORE reconstructs the eight component counts
  -> PIPE restores offsets, formats, and primitive state
  -> PFIFO resumes the Celsius inline stream
```

[Envytools Celsius register save and restore tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_state.cc)

At Quake III startup, 45.23 binds the class `57h` chroma object's
notifier DMA through `0180h`. `--chroma-notify` checks the
resolved DMA instance in the active object on NV10 and NV4.
It also initializes native IFC class `8Ah`. The class uses the
`65h` setup and adds SYNC at `0108h` and paired uploads from
`0400h`. The low write latches a word and the high write commits
both in order. `--ifc-paired` checks the notifier and the pixels
before and after the high write.

Some 45.23 startup runs for either game encounter a class `39h` transfer
that exceeds the source DMA limit. The command requests 32 rows of 64 bytes and the bound
source object's limit is `003Fh`. The trace shows the driver
replacing a local read DMA descriptor with a 64-byte write DMA
descriptor before repeating the trigger. The preceding copy had
used the same methods with the local descriptor.
A recognized copy with an out-of-range address completes slot 1
with status `4000h` (protection fault). The range check precedes any
writes. `--m2mf-protection` reduces the source limit to one byte,
requests a two-byte row and checks the notifier and destination.
[NVIDIA class 39 method definitions](https://linux.googlesource.com/linux/kernel/git/tip/tip/+/refs/heads/x86/apic/drivers/gpu/drm/nouveau/include/nvhw/class/cl0039.h)

45.23 also restores PGRAPH's volatile DMA registers. The input and
output offsets, line length and row count/format are at
`401000h`–`40100Ch`. The paired pitches are at `400770h` on NV10
and `400760h` on NV4/NV5. These registers share state with class
`39h` methods. `--m2mf-context` reads back that setup, restores a
one-row count through MMIO, and checks a single copied row and its
notifier. On a run that reaches level startup, 45.23 clears a Y16
depth stripe with a clipped class `4Ah` GDI B rectangle
(`05F4h`–`05FCh` for clip and fill value, then
`0600h/0604h` for the rectangle corners). The class `62h`
surface uses Y16 and the source is the raw word `FFFFh`.
`--gdi-clear-depth` clears one word and checks the adjacent word
and the next row.
[Envytools PGRAPH register hardware tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_state.cc)

At Need for Speed III startup, the driver submits a class `5Eh`
rectangle to a raw Y32 surface with operation 1, zero source,
and ROP `CAh`. The pattern selects bits to take from the source
and preserves destination bits elsewhere. Both paths use the same
ROP3 evaluator for 16- and 32-bit rectangles.
`--fill-y32-rop` and `--fill-y32-pattern-rop` check one pixel
and its neighbors for the unmasked and patterned clear.

[Envytools class 5C method tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_solid.cc) · [Envytools PFIFO puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html)
[Envytools IFC class hardware tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_ifc.cc)
[Envytools chroma methods](https://envytools.readthedocs.io/en/latest/hw/graph/2d/ctxobj.html)
[Envytools PIPE access on hardware](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_state.cc)
[Envytools Celsius transform and lighting](https://github.com/envytools/envytools/blob/f102b823/nvhw/pgraph_celsius_xfrm.c)

ForceWare 71.84 is the newest inspected Windows 9x package whose
INF matches `0100` and `0101`. Neither 77.72 nor 81.98 matches them.
The original 71.84 installer finishes and logged boot records
successful loading of NVMINI, NVCORE and NVDISP. It enumerates
`10DE:0100` with ASUS subsystem `1043:0201` and briefly reaches
Explorer. On the DirectX 6.1a fixture, Windows then raises exception
`0E` at selector:offset `0337:00006E5B`, including on a restart
without launching DxDiag. A separate clone with DirectX 9.0c installed
before ForceWare reproduces the same exception after reboot.
A first-time 71.84 install on a clone of the Windows 98 SE ATI fixture
also reproduces it. That disk had never loaded a vendor NVIDIA driver.
The faulting instruction is in NVDISP.DRV segment 3 at offset
`6E5Bh` (file offset `1053Bh`). Windows correctly converts the
temporary stack address `00C7:1A6A` to linear `0001AF7Ah`.
The other argument is derived from a null display-head pointer.
The driver reads the word at `NULL + 3Ch` as a pointer, adds
`34h`, and faults at unmapped linear address `00700499h`.
NVIDIA lists DirectX 5 as the minimum for Windows 98.
[ForceWare 71.84 system requirements](https://download.nvidia.com/Windows/71.84/NVWinRel70Notes_7184.pdf#page=33)

Earlier in that trace, channel 30 binds class `19h` and its
notifier. ForceWare then clears PMC enable bit 8 and sets it again.
The earlier implementation kept the pending `0104h` notifier
commands across the reset. Their later execution found a cleared
class `00h` context. NV10 now clears PFIFO state and cancels posted
DMA when the enable bit is cleared. A one-method PIO regression
checks that the cache is empty after the pulse. The stale command
disappeared from the ForceWare trace, while the display-head fault
still reproduced.

ForceWare also toggles PMC bit 12 to reset PGRAPH. Clearing that
bit resets the PGRAPH registers, current context, and cached
subchannel contexts. The regression seeds one current and one
cached context word and checks that both clear. Detonator 3.68
still boots and draws the expected lit RGB565 triangle through
the Direct3D 7 hardware T&L HAL with both reset paths enabled.
ForceWare still faults at the same instruction after the resets and
with the PRMDIO VGA palette alias in place.
[Envytools PMC engine reset semantics](https://envytools.readthedocs.io/en/latest/hw/bus/pmc.html)

During startup ForceWare writes both halves of PTIMER at `9400h` and
`9410h`, then programs `9420h` and clears or unmasks the alarm using
`9100h` and `9140h`. The time counter is 56 bits. TIME_LOW contains
27 bits shifted left by five. An alarm matches TIME_LOW across wrap,
latches even when masked and reaches PMC bit 20 when unmasked.
Independent probes verify counter writes and alarm delivery without
polling the time counter.
[Envytools PTIMER reference](https://envytools.readthedocs.io/en/latest/hw/bus/ptimer.html)

PGRAPH writes TIME_LOW and TIME_HIGH, including the five zero bits
in TIME_LOW, into the first eight bytes of a notifier. It writes the
completion field last. The focused notifier probe freezes PTIMER,
submits Notify and Nop through PCI DMA, and compares both words.
[Envytools PGRAPH notifier format](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html#notifiers)

With PTIMER running, a ForceWare restart reached an NVCORE wait with
CACHE1 GET and PUT both `20h`. NVCORE polls bit 31 of DMA_CTL at
`3230h` before checking CACHE1 status. The emulator now publishes
VALID, target, page-table flags, adjustment and DMA_LIMIT when the
pusher fetches the descriptor. A new instance or channel selection
invalidates the old context. The regression retires a one-word
pushbuffer and reads back the context before changing the instance.
[Envytools PFIFO register definitions](https://github.com/envytools/envytools/blob/f102b823/rnndb/fifo/nv4_pfifo.xml)

After that change NVCORE passes the DMA_CTL wait and reaches a
delay in its PFIFO reset routine. It writes `FFFEFEFFh` to PMC
ENABLE, clearing both PFIFO and PTIMER bits, then polls TIME_LOW
before re-enabling them. TIME_LOW now advances through that pulse,
while PMC bit 16 gates the alarm and its interrupt. A dedicated
probe checks that the counter continues after the exact write.
ForceWare then reproduces the NVDISP display-head fault. This also
reproduces after exposing the AGP capability and larger BAR1 window.

A later 71.84 clone reached the NVIDIA GeForce 256 desktop after
Windows recovered the display configuration and selected
640×480 at 16 bpp. A subsequent boot reached Explorer with that
mode already selected. Logged boot confirmed NVMINI, NVCORE and
NVDISP, and the device files matched the original 71.84 install.
This run used DirectX 6.1a. Selecting the Display tab in DxDiag
submits native IFC class `65h` in DMA channel 1. It programs an
ARGB8888 source and a Y32 class `62h` target, operation 3 and
a `1000h` pitch. Each `0400h` word supplies one raw destination
pixel. `--ifc-y32` checks one four-byte value and its neighbors.
The Display tab then reports version `4.14.10.7184`, 31.5 MiB
usable video memory and enabled DirectDraw and Direct3D acceleration.
A separate 71.84 clone with DirectX 9.0c passes the Direct3D 7 hardware
T&L pixel probe after recovering to 640×480 at 16 bpp.
The original `IDirectDraw` interface in that clone also succeeds
at exclusive fullscreen, a 640×480 RGB565 mode set, creation of a
primary surface with one back buffer, and a blocking page flip.
NFS III originally went black with the 71.84 driver and DirectX 9.0c.
It reproduced with its DX5 and DX7 renderers and with both
640×480 and 800×600 desktop starting modes. The 800×600 run
switches to 640×480 before the black screen.
A guest stack sample located the wait in DirectDraw's lock and
blit callbacks. ForceWare submits a class `4Ah` Notify with value 1
followed by Nop, then reads PGRAPH INTR and NSOURCE. The interrupt
must identify a normal notification with NSOURCE bit 0. An
acknowledgement of INTR.NOTIFY clears that reason.
PGRAPH also latches the current command in TRAPPED_ADDR and
TRAPPED_DATA. ForceWare reads both in its interrupt handler. The
Nop completion must expose the Nop's channel, subchannel, and
payload. `--notify-event` checks the source, command, and acknowledgement.
[Envytools PGRAPH interrupt sources](https://github.com/envytools/envytools/blob/f102b823/rnndb/graph/nv4_pgraph.xml) · [Envytools PGRAPH method dispatch](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_mthd.cc)

Disassembly of the ForceWare DirectDraw lock callback shows it marking
the notifier status at offset `0Eh` as `8000h`, submitting the channel's
subchannel 2 Notify and Nop, and waiting on the associated event for up
to 10 guest seconds. The blit callback also enters the driver's wait
path. In the failing run, PGRAPH found the pending `8000h` status at
the translated PCI DMA address and completed the notifier. ForceWare
acknowledged INTR.NOTIFY roughly 46 guest microseconds later. GDI
notifications still recurred about 10 guest seconds apart.
The interrupt handler also reads the NV10 NOTIFY register at
`400718h` before acknowledgement. Completion clears ARMED at bit
16 and retains the requested WRITE_AND_AWAKEN type at bit 20.
`--notify-event` checks both bits immediately after completion.
With that change, the same ForceWare 71.84 and DX5 game fixture
with `NoMovies=1` advances beyond the wait and draws the blue edges
of the menu. DirectDraw alternates PCRTC flip addresses `0h` and
`01F14000h` at a `600h` stride, and Celsius continuously submits
textured draws against both buffers. Most sampled texture regions
contain zero bytes and the menu remains incomplete.
The same partial menu appears with Modern Patch 1.6.1's DX7
renderer. Class `39h` reads these textures from local VRAM into
a PCI staging buffer and retires successfully. The DX5 renderer
supplies texture pixels through `SetSurfaceDesc` on a system-memory
surface, brackets `IDirect3DTexture2::Load` with PageLock and
PageUnlock, and binds the video texture's handle. On 71.84 a
standalone 8×8 RGB565 probe following that sequence returns success
from Load and draws `002Ch` where the source holds `07E0h`. Writing
directly to the video texture through Lock and Unlock draws the
expected `07E0h`. A direct 256×256 ARGB1555 upload also passes.
Locking and writing the DirectDraw-allocated system-memory source
before the same PageLock and Load sequence also draws `07E0h` on
71.84. This isolates the failing input path to supplying the source
pointer through SetSurfaceDesc.
Detonator 45.23 draws `07E0h` through the same Load probe with
the same DirectDraw DLL. In the game on 71.84, SetSurfaceDesc
succeeds and Texture2::Load returns DirectDraw's `DDERR_EXCEPTION`
(`88760037h`). The loader passes nonzero source data for some
textures. In the standalone 71.84 probe, the driver writes
`002Ch` and `0041h` through BAR1, and Celsius reads back those
same texels. The two incorrect words are already present at the
source pointer that the driver passes into its CPU swizzle routine
at guest linear address `B0174410h`. At that point the probe's
application buffer still holds `07E0h`. The subsequent staging
copy, swizzle, BAR1 write and Celsius fetch propagate the driver's
input. This narrows the remaining investigation to the source
address before swizzling. Physical-card behavior for this upload
sequence remains unverified.

A diagnostic change to the DX5 renderer in a scratch copy fills
the DirectDraw-owned source surface using Lock and Unlock. The
rest of the upload and rendering sequence stays the same.
With the original ForceWare 71.84 binaries, this restores the
menus, race loading, and keyboard driving in Hometown. The car
body is missing from the chase camera and some track geometry
has gaps in this run. The unmodified game fixture remains
verified on Detonator 45.23, including the car body.
Selecting `ThrashDriver=dx8` in the unmodified Modern Patch
1.5.3 build bypasses the DX5 source-buffer path. With 71.84 it
also loads and drives Hometown, with missing menu and HUD text,
similar track gaps, and the car shadow visible under the missing
body. The remaining race defect therefore also occurs outside
the DX5 renderer. Disabling Celsius alpha testing, depth
rejection, and face culling independently and together left the
missing body and terrain gaps visible in a diagnostic run.
Disabling alpha blending during driving exposes the shadow and
HUD rectangles as opaque quads, while the body and terrain gaps
remain. The same game executable, DX8 renderer and Direct3D 8 DLL
show the Corvette on Detonator 45.23. Its race trace contains draws
with 256×256 ARGB1555 textures. That texture size and format is absent
from the sampled 71.84 race draws. On 71.84 the game successfully
creates and fills 256×256 managed ARGB1555 textures. The allocation
and rendering results match at 64 and 128 MiB of guest RAM.
The DX8 renderer reports successful SetTexture and DrawPrimitive
calls for the vehicle. Direct3D 8 queues a `DRAWPRIMITIVE2` packet
after computing zero clip flags for the in-bounds vertices in a
standalone probe. For the affected draws, the 71.84 command stream
sets the car's texture format and offset before moving to the next
texture without a Celsius Begin or vertex submission for the car.

The first probe uses a dynamic vertex buffer and a 256×256 managed
ARGB1555 texture. Both drivers draw a single green triangle. The
311-triangle call returns success, but its last pixel is green on
45.23 and red on 71.84. On the Pentium II fixture, 71.84 renders 24
triangles and loses the entire 25-triangle draw at 20-, 28- and
36-byte strides. Splitting the larger draw into groups of up to 16
restores the two test pixels. `DrawPrimitiveUP`, removing the texture
and disabling alpha blending reproduce the loss independently. So do
the interpreter, SoftFloat and a diagnostic build that hides MMX.

The runtime flush passes both native `DRAWPRIMITIVE2` commands to
`NVDD32.DLL`. The one-triangle command uses byte offset `0h`. The
311-triangle command uses offset `54h` and count `137h`. The driver
parses both and returns success. For the large draw, the internal
driver function at `B0163AA0h` returns early because the workspace at
`B03E8E68h` is null. Its initializer uses the same capability flag
as its SSE routines, which contain `MOVUPS`, `MULPS` and `RSQRTSS`.
The stock Pentium II fixture lacks SSE. The hardware result with an
SSE-capable CPU remains to be verified.
[Microsoft Direct3D driver command reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_dp2drawprimitive2) · [86Box CPU support](https://86box.readthedocs.io/en/stable/usage/faq.html)

```text
DrawPrimitive -> D3D8 clip and queue -> DrawPrimitives2 callback
  -> NVDD32 command dispatch
       +-> small draw -> class 56h Begin and vertex writes
       +-> large draw -> SSE-gated workspace absent -> no geometry
```

```text
Game texture -> DirectDraw system-memory surface
                |
                +-> SetSurfaceDesc -> 71.84 takes unrelated source bytes
                |
                +-> Lock / copy rows / Unlock -> Load -> BAR1 -> Celsius
```

[VEG Modern Patch](https://veg.by/en/projects/nfs3/)

```text
DirectDraw Lock / Blt -> class 4A Notify + Nop
                              -> DMA status 8000h to 0h
                              -> IRQ, retain WRITE_AND_AWAKEN
                              -> driver acknowledges and releases wait
                      -> class 56 draws -> PCRTC page flip
```

A normal PGRAPH method can also complete an armed notifier. The
engine resolves the notifier's DMA address before admitting the
method. If that method starts timed graphics work, completion and the
optional interrupt wait for the work timer. `--notify-method` uses one
class `19h` clip write to check completion and the latched command
on NV4 and NV10. `--celsius-timing` arms the notifier before the last
vertex of one triangle and checks that its status remains pending
while PGRAPH reports BUSY.
[Envytools notifier sequence](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html#notifiers)

The fullscreen Direct3D 2 probe also reproduced a GDI stall at
`0404h` on class `4Ah` after creating a hardware device and viewport.
ForceWare's NVCORE context restore at file offset `28938Fh`
writes all six PGRAPH surface offsets, bases and limits before
restoring pitches and CTX_VALID. SURF_BASE starts at `400658h`.
SURF_LIMIT starts at `400684h` and reads with its low four bits
set. Ignoring those writes left a valid surface with a zero limit.
The `--surface2d` probe checks aligned base writes and inclusive
limit readback. [Envytools PGRAPH surface registers](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_state.cc)
After the fix, an x86 probe compiled for the fixture's Pentium II
created a fullscreen Direct3D 2 HAL device, drew a green triangle
on a red RGB565 back buffer, locked both buffers, and flipped.
The back buffer read `07E0h` inside the triangle and `F800h` outside.
The new front buffer also read `F800h` outside the triangle.

ForceWare's OpenGL startup links the class `72h` BETA4 object's
notifier at `0180h`. Its 2D cleanup also uses class `4Ah` to fill
an RGB565 surface with an XRGB8888 source value and a ROP. The
source is converted to RGB565 before evaluation of the ROP.
`--beta4-notify` and `--gdi-rgb888-to-565` cover those two operations.
[PGRAPH context objects and notifier methods](https://envytools.readthedocs.io/en/latest/hw/graph/intro.html)

Opening Explorer's Recycle Bin on 71.84 submits class `5Dh`
TRIMESH_XY at `0400h`. The packed vertex replaces the oldest of
the last three and draws with the same solid-triangle coverage.
`--draw-solid-mesh` appends one vertex to a triangle and checks a
pixel covered by the new triangle.
[Envytools solid triangle methods](https://envytools.readthedocs.io/en/latest/hw/graph/2d/solid.html#tri)

```text
71.84 INF match -> NVMINI and NVCORE initialization
                -> program PTIMER and service first alarm
                -> channel 30 Notify and Nop
                -> poll DMA_CTL.VALID, then wait for CACHE1 idle
                -> pulse PMC PFIFO/PTIMER enable and wait on TIME_LOW
                -> resume device setup and initialize the Windows display
                -> select a valid 16-bit display mode
                -> DxDiag display enumeration submits class 65h IFC
```

NV5 and NV10 can fetch pushbuffers directly from VRAM, in addition
to PCI and AGP memory. The probe uses a local linear DMA descriptor
to fetch one method and reads its data from the FIFO cache. The
pusher exposes the fetched page-table entry at CACHE1.DMA_TLB_PTE
(`323Ch`), which the ForceWare resource manager reads and clears
while saving or resetting FIFO state. The probe checks that entry
and its software clear. Local pushbuffer reads wait for raster
writes when their physical VRAM ranges overlap.
[Envytools DMA pusher target types](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html#nv4-style-mode)

### Driver setup after the desktop

| Guest workload | Observed command sequence |
| --- | --- |
| DxDiag Direct3D test | Detonator creates a PIO channel, binds DVD class `88h`, then issues Notify DMA `0180h`, overlay DMA `0184h`, input DMA `0188h` and output DMA `018Ch`. NV10's output DMA base is aligned to 64 bytes. |
| NFS III with DX5 renderer | The driver creates DMA channel 1 and binds classes `56h`, `66h` and `89h`. Classes `66h` and `89h` both take pattern at `0188h` and a surface at `0198h`. Class `89h` sets operation through `0304h`. When these methods were trapped as software commands, Detonator attempted to replay them through PFIFO CACHE0 and stalled. |
| Quake III with the NVIDIA ICD | The driver allocates class `52h` swizzled surfaces, `7Bh` texture uploads and `56h` Celsius on DMA channel 1. It binds the texture upload target at `0184h`, programs point, size and clip origin plus extent at `0304h–0310h`, then commits pairs of DWORDs starting at `0400h`. The ICD uses RGB565 source packing for RGB565 and Y8, including pitched `62h` Y8 uploads with a nonzero clip origin. |
| Celsius class `56h` setup | The ICD binds Notify, state, texture A/B and color/zeta DMA objects before selecting RT format `0103h` for a linear RGB565 color surface. It programs the eight clip regions, clip mode `02B4h`, config `0290h` and provoking vertex `03F4h`. |

[NVIDIA class 7B method header in Mesa](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/nouveau/headers/nvidia/classes/cl007b.h) · [Dither and context-object method tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_mthd_grobj.cc) · [Celsius method tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_celsius.cc)

```text
OpenGL ICD
  |
  +--> class 52h sets a swizzled texture destination
  |       |
  |       v
  |    class 7Bh binds the surface and commits upload pairs
  |
  +--> class 56h binds texture, color, zeta, state and notifier DMA
          |
          v
       immediate vertex or DMA array
          -> model-view/projection and viewport
          -> directional lighting and primitive assembly
          -> texture sampling and register combiners
          -> color/zeta surfaces
```

The class `7Bh` probes verify clip origin and extent, pitched Y8
destinations and Morton-order texture writes. The class `56h` probes
verify render-target setup, matrix projection and viewport translation,
a directional light applied after transforming a normal, DMA vertex
fetch, and texture sampling through the general and final combiners.
The Direct3D 7 hardware T&L test on Detonator 3.68 with DirectX 9.0c
opens the T&L HAL, uploads directional-light state and submits
untransformed vertices using `1400h`. The setup writes specular RGB
at `0818h–0820h`, range at `0824h`, and the half vector at
`0828h–0830h`. The range is `7149F2CAh` and this driver submits NaN
half-vector words for its zero-specular directional light. Individual
method probes confirm command retirement.

The driver supplies a paged PCI vertex DMA object with flags
`10021002h` and a vertex offset of `0200h` in the page. That offset
already includes the initial `0100h` page displacement. Applying
it a second time fetched zeroes at page offset `0300h`. Celsius
rebases paged PCI vertex offsets before resolving the DMA span and
checking its limit. The paged-array regression checks three projected
vertices and the resulting pixels. The Direct3D 7 test now draws 496
covered pixels and verifies a lit green RGB565 interior and a black
pixel outside the triangle.
The guest can fold viewport scale and the model-view-projection product
into the projection matrix. In transform mode, Celsius encodes the
viewport origin with a −2048 bias on X and Y. Detonator programs
approximately −1727.97 and −1808.03 for the 640×480 mode. Removing
this bias after projection restores the expected screen origin near
(320, 240). The inverse model-view matrix handles normal
transformation separately. The legacy and Celsius paths share the
rasterizer. The Celsius target clip comes from its own `0200h` and
`0204h` methods. Class `19h` 2D clip changes leave those bounds intact.
A transformed triangle that straddles the eye plane is clipped against
the target's homogeneous side planes before division by W. Its
generated vertices interpolate color and texture coordinates.
[Mesa NV10 viewport setup](https://chromium.googlesource.com/chromiumos/third_party/mesa/+/refs/heads/stabilize-13982.70.B-chromeos-amd/src/mesa/drivers/dri/nouveau/nv10_state_fb.c) · [Mesa NV10 transform state](https://chromium.googlesource.com/chromiumos/third_party/mesa/+/refs/heads/stabilize-13982.70.B-chromeos-amd/src/mesa/drivers/dri/nouveau/nv10_state_tnl.c) · [Envytools clip method tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_clip.cc)

The game traces show both renderers reaching native texture setup.
The Direct3D path uses class `5Eh` with a class `62h` surface to
clear depth before the NFS III intro. The Dolby and car intro frames
are visible after the clear retires. The game then uploads ARGB8888
textures via class `77h` into class `52h` swizzled surfaces. Its
raster setup includes a Celsius `03F0h` command
before an inline vertex list. The Hometown race switches to Celsius
target format `0104h`, a packed XRGB8888 surface. The target probe
checks RGB writes and preservation of the masked upper byte.
Hometown's introduction renders the track and cars, then starts
submitting line strips with `17FCh = 4`. A connected-strip probe checks
two rasterized segments and verifies that the neighboring pixel stays
untouched. On NV10 the line-width register retains eight bits of
fixed-point state, with three fractional bits.
[Envytools primitive IDs](https://github.com/envytools/envytools/blob/f102b823/rnndb/graph/nv_3ddefs.xml) · [Envytools Celsius line-width test](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_celsius.cc)

Later Detonator 45.23 traces show the same type of ARGB8888 texture
upload using class `89h`. The source and destination are 256×256,
with a 1024-byte input pitch, unit steps and corner sampling. Driver
operation 3 copies the packed words. NV10 sets CTX_A bit 25 for the
bound destination and bit 14 for its swizzled class `52h` layout.
`--scaled-swizzled-upload` sends two adjacent pixels through that
setup and checks their alpha bytes and the neighboring pixel.
ForceWare uses the same class to copy RGB565 textures with center
origin (`0001h` in the upper half of `0404h`). Corner origin is
`0002h`. Both preserve the packed texels for integer coordinates,
unit steps and nearest sampling. `--scaled-swizzled-center` runs
a two-pixel RGB565 transfer. During the Quake III timedemo,
71.84 uploads 128 RGB565 pixels from X=4 on a 144-pixel surface
with a 256-byte pitch. The pitch advances between rows, while the
input extent and DMA descriptor bound the reads.
`--scaled-swizzled-pitch` checks two texels spanning a row pitch.
[Envytools SIFM hardware tests](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_sifm.cc)

Hometown enters the race and accepts steering and acceleration.
Detonator's pretransformed stream uses screen coordinates and
normalized Z in bypass mode (`03E8h` bit 0). Dividing that Z by the
depth buffer's maximum again collapses different depths to the
same stored value. The two-triangle probe verifies that a farther
triangle fails the depth test and the near Z16 value stays `3FFFh`.
After the fix, the same Hometown camera sequence and chase view
verify that the Corvette's body occludes its far-side wheels.
A later comparison played the same intro on two identical guest disk
clones across the RAMDAC and PFIFO changes. The newer build also
rendered a controllable Redrock Ridge race with the chase view and HUD.
After adding VRAM tiling, the 3.68 fixture again reached a controllable
Hometown race with the track, cars, rear-view mirror and HUD visible.
Detonator 45.23 also drove the Corvette at Hometown after the
Celsius PIPE vertex-count fix. That run skipped the intro movies
with `NoMovies=1`. A separate 45.23 run verified the intro frames.

Quake III 1.30 completed the `four` timedemo through the NVIDIA
OpenGL ICD with 45.23 and 71.84. Both reached the CD-key prompt
after the demo. The 71.84 run also captured the final scoreboard
after the SIFM pitch fix. The fixture uses mode 3 (640×480),
`r_picmip = 1`, multitexture enabled, and default color, depth
and texture precision. Guest console FPS is recorded below for
3.68. The 45.23 and 71.84 console logs remained empty.

A later run of the experimental host OpenGL backend on Apple M3
completed the same demo with stock ForceWare 71.84. The console showed
1,260 frames in 37.6 guest seconds (33.5 guest FPS). This run verified
completion and gameplay on the accelerated path. Host presentation
timestamps were unavailable for this run.

Both drivers use Celsius inline vertices. After programming the
formats at `0D04h + 8 × attribute`, OpenGL uses `0DFCh` to start a
triangle strip and Direct3D uses `17FCh` to start a triangle list.
Each inline vertex at `1800h` streams enabled attributes in descending
attribute order. In the first OpenGL strip, texture coordinates
precede packed color and three floating-point position values.

Detonator configures Quake III's 640×480 RGB565 target with
`0208h = 0103h` and `020Ch = 06000600h`. The 1536-byte depth pitch
is valid for Z16. NV10 selects depth storage from the color format.
Hardware tests reserve the separate Z-format field on NV10 Celsius.
[Envytools surface format validation](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_surf.cc)

The shared GPU tests also exercise a triangle on channel 31 under
Clang array-bounds instrumentation. The 16-entry per-channel triangle
state traps after probe boot. The 32-entry state completes the draw.

Quake III renders Q3DM6 through the NVIDIA ICD at 640×480 with the
fixture's normal texture settings (`r_picmip 1`, detail textures and
multitexturing enabled). Quake III 1.30 reports NVIDIA Corporation and
`GeForce 256/PCI`. The untraced `four` run completes 1,260 frames in
30.7 guest seconds at 41.0 guest FPS before the tiling change.
With tiled VRAM, it completes 1,260 frames in 31.6 guest seconds at
39.9 guest FPS. A separate host-timed pre-tiling run reports
31.0 guest seconds at 40.7 FPS. Timing the middle 1,000 full-frame
640×480 blits gives 4.59 host FPS, median 197.4 ms and p95 352.9 ms
between presentations. The run used synchronous software rasterization
with the other test guests paused.

The Celsius software combiner now evaluates RGB in parallel on hosts
with SSE2 or AArch64 and retains a scalar path for other hosts. A
comparison against the original evaluator matched 250,000 randomized
inputs in both paths with FMA contraction disabled.
In the same 400-presentation window of `four`, the prototype went from
4.07 to 4.42 host FPS and p95 fell from 428.1 to 369.0 ms. A shorter
reverse-order comparison went from 3.71 to 4.00 FPS. Its matching window
in the first run was effectively flat, so the gain varies with the scene
and host load.
[NVIDIA GeForce 256 and TNT combiner reference](https://developer.download.nvidia.com/assets/gamedev/docs/combiners.pdf)

With tiled VRAM, a 220-presentation window of the same timedemo
measured 3.71 host FPS and 430.7 ms p95 on the serial renderer.
A prototype measured 6.91 host FPS and 245.8 ms p95. The
per-device implementation, with the AGP and VRAM read barriers,
measured 5.00 host FPS, median 182.2 ms and p95 297.9 ms.

A later software build with the PGRAPH clock model and contiguous
2D fills measured 3.01 host FPS during a run with multiple guests
active. Skipping triangles outside each worker's row band measured
5.53 host FPS in a separate run, with a 158.2 ms median and
329.9 ms p95. The software renderer later reached 7.37 host FPS,
with a 127.5 ms median and 213.6 ms p95, after workers began taking
small row ranges from a shared queue. It also reuses the programmed
inline vertex word count and determines texel storage once per
sampled mip level. Host load differed between these runs.

The experimental host OpenGL branch runs two texture units and the
same Celsius combiner registers and preserves pixels through mapped
VRAM. Its deferred renderer reached 6.00 host FPS. Restricting blit
readback to the source and destination reached 7.42 host FPS
with a 132.9 ms median and 169.1 ms p95, using the same
220-presentation window under Detonator 3.68. The deferred
coherency paths remain under validation.
An instrumented run reached 7.64 host FPS with a 126.5 ms median
and 168.2 ms p95. At 1.4 million submitted triangles it recorded
5,360 surface readbacks, 4,202 from the general PGRAPH method
barrier, and no software raster fallback. OpenGL pixel transfers
took 19.6 seconds out of 29.7 seconds spent in readback.
The method trace identified Celsius Nop without a pending
notification and class `19h` clip writes as redundant barriers.
Keeping draws queued across those operations cut readbacks from 5,181 to 1,523 at
1.3 million submitted triangles. The measured window reached
8.94 host FPS with a 103.1 ms median and 166.2 ms p95.
Restricting packed scanout synchronization to its visible region
cut readbacks to 458 at the same triangle count. The timed window
reached 10.82 host FPS with an 88.1 ms median and 131.0 ms p95.
Interlaced, split, cursor and overlay paths retain full synchronization.

The experimental GPU copy now keeps the RGB565 blit on the host
GPU and rounds the destination before the next draw. A complete
copied target uses one 16-bit readback. Partial writes and
overlapping surfaces retain the existing synchronization path.
The one-pixel GL test checks copy rounding with a subsequent blend,
preservation of an adjacent word and the partial-write fallback.
The tested window reached 11.16 host FPS, with an 87.0 ms median and
124.1 ms p95. Its separate control run measured 10.25 FPS and
140.0 ms p95. At 1.3 million triangles the instrumented time
spent in readback was 6.93 seconds for the packed copy and
8.99 seconds for the control. Other host workloads were active.
A separate FIFO batching and packed-copy experiment reached
13.68 host FPS with a 70.2 ms median and 98.9 ms p95. A diagnostic
run suppressing host raster draws measured 14.42 host FPS while
still processing guest CPU and FIFO work. These measurements
use the same Normal timedemo window under concurrent host workloads.

Each PFIFO service batches compatible Celsius triangles. The workers
rasterize separate row ranges and preserve primitive order within
each range. Texture or target overlap and aliased tile maps select
the serial path. A RAMIN read that overlaps pending physical writes
flushes the batch, as do reads through unresolved bus handlers.
PFIFO flushes before returning to the CPU. `NV10.RasterBatch`
compares tiled color and depth byte for byte with serial draws
and exercises a read barrier through the physical tile mapping.

### Performance parity with hardware

Compare the accelerated backend on a modern host GPU with a physical
AOpen AX6BC, Pentium II 300, 64 MiB SDRAM and an ASUS AGP-V6600 SDR at
120 MHz core and 166 MHz memory. Match the Win98 SE build, NVIDIA
driver, Quake III executable and demo, display and texture settings,
sound, and sync settings. Run `four` at 640×480 on both machines and
record the full timedemo's frame count and elapsed wall time. On the
emulator, also record guest elapsed time and p50 and p95 host times
between presentations. Keep the software path as a correctness
control. Hardware parity remains unverified until a matched
physical run is available.

HardWare.fr measured 60.9 FPS at 640×480×16 on a Celeron 300A and
Guillemot GeForce 256 SDR at 120/166 MHz. Their review used Detonator
3.47, a different motherboard and `demo1`. That run provides period
context for the hardware's capacity.
[HardWare.fr benchmark](https://www.hardware.fr/articles/41-8/performances-opengl-quake-iii.html) · [Test configuration](https://www.hardware.fr/articles/41-5/config-test-compatibilite-stabilite.html)

#### Direct3D benchmarks

| Benchmark | NV10 paths to check |
| --- | --- |
| 3DMark 99 MAX | DirectX 6 game scenes and the legacy Direct3D HAL. |
| 3DMark2000 | DirectX 7 Helicopter and Adventure at low, medium and high detail. Use the NVIDIA hardware T&L device. Check single-texture and multitexture fill rate and the T&L feature tests. |
| 3DMark2001 SE | DirectX 8.1 fixed-function portions of Car Chase, Dragothic and Lobby. Record capability-based skips such as Nature. |
| 3DMark03 | Optional capability check. Record any fixed-function tests offered by the stock driver and the tests skipped because of shader requirements. |

Start with 3DMark2000 on a Win98 SE clone with stock Detonator 45.23.
Keep the installed DirectX runtime fixed. Record the benchmark build,
rendering device, resolution, color, depth and texture formats, sync
and each scene's FPS. Compare the same test on the physical machine
and record host-wall FPS and p50/p95 present intervals for the
accelerated emulator. Preserve the benchmark score for reproducibility.
For any rendering fault, reduce the first failing scene to a method
or API probe with a pixel or state assertion.
[UL benchmark descriptions](https://benchmarks.ul.com/legacy-benchmarks) · [Period AGP-V6600 Deluxe results](https://www.tomshardware.com/reviews/asus-agp,153-7.html)

3DMark2000 v1.1 starts a 420×170 RGB565 splash blit on channel 1,
subchannel 3. Detonator 45.23 submits class `5Fh` method `0308h`
with `CTX_SWITCH_A = 0200905Fh`, ROP `CCh`, and CHROMA and stored
format both zero. PGRAPH must execute this copy with the inactive
key. An active key compares the source color and preserves matching
destination pixels. The `--blit-chroma` probe checks both states.
[CHROMA hardware tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_ctx.cc)

The v1.1 InstallShield preparation screen stalled on the Win98 SE
fixture. To exercise the benchmark, extract the outer cabinet with
7-Zip and the inner `data1.cab` with Unshield. Copy the complete
`Program_Executable_Files` group to a guest directory and launch
`3DMark2000.exe` with that working directory. This kept the existing
DirectX runtime in place. On the accelerated build, the original
benchmark executable displayed its splash after the class `5Fh` fix.
[Unshield](https://github.com/twogood/unshield)

The default 3DMark2000 run selects Direct3D hardware T&L with
1024×768 RGB565 color, Z16, 16-bit textures and triple buffering.
The first Helicopter scenes rendered terrain, aircraft and the HUD
through the host OpenGL backend. Detonator programs positional lights
with class `56h` at `085Ch–0864h` for position and `0868h–0870h`
for attenuation, with an `80h` stride per light. The Z write commits
the position vector to PIPE. Attenuation and the
directional half vector share a PIPE slot. Positional lighting applies
the model-view transform, the PIPE range test and the distance
polynomial. Light model bit 2 selects direct or reciprocal attenuation.
The `--celsius-local-light` probe checks a lit RGB565 triangle.
[Celsius hardware tests](https://github.com/envytools/envytools/blob/f102b823/hwtest/pgraph_class_celsius.cc) · [Celsius lighting model](https://github.com/envytools/envytools/blob/f102b823/nvhw/pgraph_celsius_xfrm.c)

The focused rerun completed both selected tests without a PGRAPH
block. 3DMark2000 v1.1 (build 340) exported 45.6 guest FPS for Helicopter Low
and 42.5 guest FPS for Adventure Low. The export identifies
`NVDD32.DLL` version `4.14.10.4523`, AGP, the Pentium II at
300 MHz, 64 MiB RAM, sound enabled and a 114 Hz mode. The two-test
selection has no overall score.

Frequent screenshots stalled the emulation thread in PNG compression.
Capture screenshots outside measured intervals. The OpenGL scanout
trace counts VRAM color readbacks. Measure displayed frame intervals
with a presentation counter. Hardware parity remains unverified.

3DMark99 MAX opened its main window on the same Win98 SE and Detonator
45.23 configuration. Its benchmark results are pending.
The extracted 3DMark2001 SE executable exited with a C++ runtime
error. Its complete installer reached the license agreement on
a clean clone. Its Direct3D tests remain unverified.

### Firmware and Windows register audit

Capture from reset on the AOpen AX6BC i440BX with the original ASUS
AGP-V6600 SDR ROM. Split the capture at Windows driver start, desktop,
and entry to the Direct3D workload. Trace PCI configuration byte
lanes, PBUS and RMA, MMIO register dispatch, AGP aperture and GART
activity, PFIFO/PGRAPH methods, and executed software INT 10h.
Record the returned values and register offsets even when the
emulator uses its default handler.

```text
Award PCI scan -> ASUS ROM -> VGA/RMA -> PFB, PBUS, PRAMDAC
                    |
                    +-> INT 10h / VBE
                    |
                    v
Win98 PCI enumeration -> NVIDIA VxDs -> AGP command / i440BX GART
                              |
                              +-> NVDISP mode setup and GDI commands
                              |
                              v
D3D7 HAL -> PFIFO DMA -> Celsius class 56h -> color/zeta -> display
```

| Path | Trace evidence and status |
| --- | --- |
| PCI and PBUS | The BIOS writes PCI latency timer byte `0Dh` with `20h`. Detonator 45.23 writes the same register through PBUS with DWORD `0000F800h` at `180Ch`. The old MMIO path discarded it. Route the cache-line/latency DWORD through the shared PCI configuration handler. `--pbus-pci-latency` writes the driver DWORD and checks PCI byte `0Dh` for `F8h`. |
| AGP | NVIDIA writes GPU AGP_COMMAND through PCI and PBUS. The i440BX enables a 64 MiB aperture at `E8000000h` and programs nonzero GART bases. At Direct3D startup, the bridge driver clears and restores AGPCTRL bit 7 around an ATTBASE update at `B8h–BBh`. The workload exercises CPU aperture access and GPU DMA translations. |
| ASUS POST | RMA writes to `100210h` toggle REFCTRL auto-refresh. Additional PFB writes at `100080h`, `100218h–100228h`, `1002C0h`, `1002D0h` and `1002D4h` use the default path. SDRAM programming and timing effects need physical NV10 validation. |
| NVIDIA display setup | The emulator handles the traced 16-bit VRAM hardware cursor sequence described below. Flat-panel and PRAMDAC setup also accesses unmodeled offsets, including `680848h` and `680880h`. |
| NVIDIA engine setup | PFIFO setup writes DELAY and timeslice registers `2040h`, `2044h` and `204Ch`. ForceWare 71.84 reads PFIFO DEBUG_0 at `2080h` 600,095 times and receives zero from the default handler. PGRAPH setup pulses DEBUG_0 bit 0 at `400080h` and touches defaulted state around `400400h–4005FFh` and `400E00h–400F4Fh`. Use the register inventory to test readback, masks and state effects on hardware before assigning semantics. |
| Firmware services | The ASUS ROM smoke probe checks PCI identity, ROM mapping, INT 10h, VBE `4F00h–4F03h`, 640×480×8 and VRAM readback. Capture interrupt attempts and dispatch targets. Far-call BIOS entry and returns through the Windows VMM require additional tracing. |

Detonator 45.23 programs the cursor position at `680300h` with X in
the low half and Y in the high half, writes `02000100h` to PCRTC cursor
configuration `600810h`, and writes the VRAM bitmap offset to `60080Ch`.
It then sets bit 0 of VGA CRTC index `31h`. ForceWare 71.84 also writes
the MMIO position and offset, and uses bit 0 of `600810h` to enable the
cursor. The scanout model uses the MMIO offset throughout these sequences
and treats either enable bit as sufficient for the 16-bit VRAM bitmap.

The `--nv10-cursor` probe shows an opaque ARGB1555 pixel and a transparent
neighbor over a blue RGB565 framebuffer. It clears CRTC index `31h` bit 0
and checks that the background returns, then enables the cursor through
MMIO and checks both pixels again. The legacy bitmap address fields in
CRTC indices `2Fh–31h` and their address precedence against `60080Ch`
still need physical NV10 validation.

[Nouveau cursor register definitions](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h)

The traced 3DMark2000 v1.1 run completed Helicopter Low and Adventure
Low at 1024×768×16 with Z16 and NVIDIA hardware T&L. The benchmark
phase recorded 44,792,397 PGRAPH methods and 725,134,915 successful
AGP pointer resolutions. These are emulator operation counts. It
recorded no PGRAPH blocks, AGP translation failures on the instrumented
routes, or executed software INT 10h. The i440BX received 12 PCI
configuration read byte lanes and 16 write byte lanes. GPU register
dispatch fell through on 9,831 reads across 179 offsets and 3,919 writes
across 172 offsets. Setup and restore traffic account for many of these
accesses. The aggregate trace retained every event count with zero
collector drops. The trace cannot establish physical register values,
refresh timing or performance parity.

The stock Detonator 45.23 installer completed an upgrade from 3.68
on Windows 98 SE. The following logged boot initialized NVMINI and
NVCORE and loaded NVDISP. The desktop appeared and the installed
NVDD32.DLL reported version 4.14.10.4523.

Detonator 45.23 and ForceWare 71.84 both passed the native Direct3D 7
pixel probe on the same Pentium II fixture. The PBUS regression fails on
the captured implementation and passes with the shared handler change.
NV10 ROM, BAR1 and AGP capability probes also pass with the change.

[PBUS register map](https://envytools.readthedocs.io/en/latest/hw/bus/pbus.html) · [NVIDIA PCI_NV_3 description, p. 77](https://manuals.plus/m/d790a9d91ef1763ce684194080beaf79c8de855ac80ab4c635d8595126cfb5cc) · [PFB register definitions](https://github.com/envytools/envytools/blob/f102b823/rnndb/memory/nv10_pfb.xml) · [PRAMDAC register definitions](https://github.com/envytools/envytools/blob/f102b823/rnndb/display/nv3_pramdac.xml) · [PFIFO registers](https://github.com/envytools/envytools/blob/f102b823/rnndb/fifo/nv4_pfifo.xml) · [PGRAPH registers](https://github.com/envytools/envytools/blob/f102b823/rnndb/graph/nv4_pgraph.xml)

### Linux host validation

The headless Linux OpenGL build on alim-omen used the RTX 3090
through EGL. All 17 Gfx3D OpenGL regressions passed. The ASUS ROM,
PBUS latency timer, AGP capability, BAR1, RGB565 color key,
Celsius positional-light, RGB555 scanout and PVIDEO probes passed.
Under Detonator 45.23, NFS III reached the Hometown race and
responded to driving input. Quake III 1.30 ran the `four` timedemo
at 640×480 and reported 1,260 frames in 39.3 guest seconds, or
32.0 guest FPS. NVIDIA process monitoring confirmed GPU work
from both guests. A matched physical NV10 run is still needed
for FPS and frame-time parity.

### Windows XP SP3 inbox driver initialization and control flow

On XP Professional SP3 x86, Plug and Play matches the ASUS V6600
(`PCI\VEN_10DE&DEV_0100`) to the `[nv4]` section of `nv4_disp.inf`.
The inbox driver is version 5.6.7.3, reported by DxDiag as
6.14.0010.5673. `nv4_mini.sys` is the video miniport that programs
the GPU during initialization. `nv4_disp.dll` is the display driver.
The sequence below comes from SetupAPI and the guest MMIO and
interrupt traces on the emulated card. Offsets are relative to BAR0.

1. **Arm the timer and configure the engines.** The miniport reads
   PTIMER time, writes the alarm target to `9420h`, clears the
   alarm status at `9100h` and enables the alarm at `9140h`.
   The subsequent engine setup programs PGRAPH and stops the
   PFIFO CACHE1 pusher by writing zero to PUSH0 at `3200h`.
2. **Wait for CACHE1 after reset.** With the pusher stopped, the
   miniport polls DMA_CTL at `3230h` for VALID (bit 31). It
   then saves the previous channel's CACHE1 state and selects
   PIO channel 31 by writing `0000001Fh` to PUSH1 at `3204h`.
   Bit 8 of PUSH1 is clear for PIO. After restoring the channel
   state, the miniport writes zero to DMA_CTL and polls VALID
   again. NV10 emulation supplies a valid reset context and
   restores VALID for selected PIO channels while PFIFO is enabled.
   PIO channels have no pushbuffer descriptor to fetch. DMA
   channels update VALID through the descriptor path.
3. **Complete installation and initialize the desktop.** With both
   waits satisfied, SetupAPI records a successful device install.
   Desktop setup uploads the shared class `44h` color-pattern table
   in Y8, RGB565, X1R5G5B5 and X8R8G8B8 formats, then programs
   the class `72h` BETA4 factor at method `0300h`.

On the failing build, the driver stalled at the first DMA_CTL poll.
A build with only the reset correction passed that poll but stalled
after the PIO DMA_CTL write. In both cases, the delay allowed the PTIMER
alarm to become pending. When the miniport enabled hardware
interrupts at PMC `0140h`, PMC status at `0100h` reported the
PTIMER source (`00100000h`). The interrupt path reached
`VideoPortQueueDpc`. Deferred processing then attempted to
execute at address zero, producing bugcheck `0x100000D1 (0, 2, 0, 0)`.
Satisfying both PFIFO waits let installation complete with the
existing PTIMER behavior. The local captures are
`logs/windows-xp-nv10-diag.log.gz` for the original failure,
`logs/windows-xp-nv10-fixed-diag.log.gz` for the reset-only build,
and `logs/windows-xp-nv10-validated.log` for the validated build.

`--pfifo-reset-ready` covers both VALID checks,
`--fifo-dma-context` exercises the DMA descriptor path,
and `--ptimer-alarm` checks alarm delivery. `--pattern-formats`
checks the converted pattern entries and `--beta4-notify`
checks the factor register.

XP reached Device Manager with the CPU rasterizer and completed
driver installation with host OpenGL enabled. Neither test produced
a new bugcheck dump. DxDiag on the OpenGL clone identified the
GeForce 256 and reported DirectDraw and Direct3D as enabled.

#### Desktop drawing and the first 3D workloads

XP SP3 and ForceWare 71.89 use class `8Ah` paired CPU uploads
for keyed RGB565, premultiplied ARGB and packed Y8 surfaces.
Class `64h` expands indices through a DMA palette, including a
packed RGB565 table. Class `5Fh` copies Y8 and 32-bit rows,
and class `4Ah` fills and draws glyphs on those surfaces.
`--xp-2d-formats` checks these paths with VRAM readback.
`--ifc-premult` checks BETA4 per-channel factors and that neither
word takes effect until the high word of the pair is submitted.
DirectDraw also uses class `5Ch` for GDI lines. `--xp-gdi-line`
checks the packed 16-bit commands. `--xp-gdi-line32` checks the
four-word command with signed coordinates, clipping and an exclusive
end point.

Class `89h` also writes linear surfaces on XP. The driver uses
corner-origin bilinear filtering when loading the Quake III
`four` demo. `--scaled-linear-bilinear` checks fractional
sampling and clamping at the texture edge. DxDiag's Direct3D 7
cube submits an inline Celsius draw with texture format `03h`.
`--celsius-xrgb1555-texture` checks this opaque X1R5G5B5 path.
ForceWare also binds textures through system-memory DMA.
`--celsius-dma-texture` checks a texture that crosses a page
boundary in a noncontiguous DMA object.

ForceWare's Direct3D 8 path can change `PCRTC_START` after vblank
starts and before vsync latches the next framebuffer address. With
deferred OpenGL, synchronize the new framebuffer at vsync so scanout
can see the completed draw. `--celsius-deferred-flip` selects a back
buffer inside that interval and checks its pixels in a headless capture.

The XP inbox installation contains the Microsoft OpenGL library.
Quake III's default pixel-format selection requires an OpenGL
driver that this installation lacks. ForceWare installs the NVIDIA
ICD (`nvoglnt.dll`). With the inbox driver, Quake can reach its demo
using `r_allowSoftwareGL 1` and a windowed Microsoft GDI Generic
renderer.

[Envytools PFIFO registers](https://github.com/envytools/envytools/blob/master/rnndb/fifo/nv4_pfifo.xml)
· [Color pattern methods](https://envytools.readthedocs.io/en/latest/hw/graph/2d/pattern.html)
· [BETA4](https://envytools.readthedocs.io/en/latest/hw/graph/2d/ctxobj.html#beta4)

### Bring-up sequence

1. **Firmware.** Use the original ROM and AX6BC. Check PCI and PCIR
   identity, INT 10h vector, VGA retrace, VBE memory and mode, and VRAM
   readback. Compare the ROM's first unsupported I/O with disassembly.
2. **Install and boot.** Clone a Windows 98 SE fixture. Install stock
   3.68 and select Logged boot. Record INF selection and the VMM's
   mini-VDD and resource manager loads from BOOTLOG.TXT. Capture V86
   INT 10h calls, BAR setup, PLL/PTIMER, DDC, and the first real mode set.
   Test ForceWare 71.84 on a separate clone once 3.68 works.
3. **2D.** Verify an accelerated 16-bit desktop, GDI fills, copies and
   uploads, DirectDraw surfaces and flips. Follow USER to PFIFO to
   PGRAPH and trace the notifier or scanout change.
4. **Direct3D.** Run the DxDiag hardware cube, then NFS III through
   the intro, menus and a Hometown race. Record the HAL, color/depth
   formats, DMA, class IDs, flip completion and a rendered frame.
5. **OpenGL and native 3D.** Record Quake III `gfxinfo`, a Q3DM6 frame
   and the normal-settings `four` timedemo. Run a separate Direct3D 7
   hardware T&L test that submits untransformed vertices and checks
   a projected, lit result through class `56h`. Driver strings and a
   legacy game frame alone cannot establish T&L coverage.
6. **Regression and timing.** Reduce every fixed issue to the smallest
   failing register, method, pixel or guest sequence. Require a failure
   before and a pass after the fix. Keep NV4 and NV5 smoke tests green.
   Compare accelerated host FPS with a physical system running the
   matched settings. Record guest FPS and host frame-time percentiles.

```text
PCI match -> mini-VDD / resource manager -> INT 10h and mode set
          -> GDI / DirectDraw -> PFIFO -> PGRAPH -> visible desktop
          -> Direct3D HAL / OpenGL ICD -> legacy or Celsius object
          -> color and depth surfaces -> flip / VBLANK -> next frame
```

Run the firmware probe from the repository root.

```sh
python3 tests/video/nv4_bios_smoke.py --nv10 \
    --emulator /path/to/86Box-headless --roms /path/to/rom-set \
    --vbios /path/to/Nv10sd.rom
```

The NV10 firmware probe passed PCI identity, ROM mapping, INT 10h,
VBE 640×480×8 and VRAM readback. Removing `PFB_CSTATUS` fails at the
RMA framebuffer size checkpoint. The NV4 and NV5 probes also passed.

Set `NV4_TRACE=errors` to capture unsupported PGRAPH methods without
logging every command. Set `NV4_TRACE=1` for full MMIO and FIFO tracing
during a reduced reproduction.

The Windows hardware T&L probe is `tests/video/nv10_win98_tnl.c`.
Build an IA-32 Windows GUI executable targeting Pentium II without SSE.
Use `entry` as the freestanding entry point and link the Win32
`kernel32`, `user32` and `ddraw` import libraries. Run it on the
Detonator 3.68 fixture with DirectX 9.0c and a 16-bit desktop.

Build `tests/video/nv10_win98_texture_load.c` the same way to isolate
the Direct3D 2 upload. It transfers one 8×8 RGB565 texture per
source allocation path and locks the destination to check its first
pixel. It writes `C:\UPLOAD.TXT` and requires `07E0h` from both
paths to pass. On 71.84 the application-owned case returned success
with a wrong pixel, while the DirectDraw-owned case returned `07E0h`.

Build `tests/video/nv10_win98_draw_batch.c` with `-ld3d8` in place of
`-lddraw`. It writes `C:\DRAWS.TXT` and checks one green pixel from
each of two nonindexed draws, at 24 and 25 triangles. Both are green
on Detonator 45.23. On ForceWare 71.84 with the Pentium II, the first
is green and the second stays red.
