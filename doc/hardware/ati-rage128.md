# ATI Rage 128 graphics cards

Three devices are available in the Display settings. The Rage Fury MAXX
is listed only in builds configured with `DEV_BRANCH` or `RAGE128_MAXX`
on:

| Device | Configuration name | Bus | Chip | Video memory |
| --- | --- | --- | --- | --- |
| ATI Xpert 128 PCI | `ati_xpert128_pci` | PCI | Rage 128 GL, PCI id 1002:5245 | 16 MB or 32 MB |
| ATI Rage Fury Pro AGP | `ati_rage128_pro` | AGP | Rage 128 Pro, PCI id 1002:5046 | 16 MB or 32 MB |
| ATI Rage Fury MAXX AGP | `ati_rage128_maxx` | AGP | two Rage 128 Pro chips, each 1002:5046 | 16 MB or 32 MB per chip |

The three boards share one option table: memory size (default 32 MB),
render threads (1, 2, 3 or 4, default 2; a saved value above 4 is migrated
to 4 in the configuration and logged), the span recompiler (on by default,
offered only on arm64 and x86-64 hosts) and the GPU renderer (off by
default). A Rage Fury Pro
or Xpert 128 added as a second video card is strapped as "not the system
VGA controller": it decodes no legacy VGA I/O or memory and the driver
reaches it through its PCI apertures only. The Rage Fury MAXX follows
the same rule: as the first video card its first chip decodes VGA, as a
second video card neither chip does.

## Supplied ROMs

Place the files under `video/ati_rage128/` in an 86Box ROM directory:

| Card | Filename | Dump size | SHA-256 | Subsystem id |
| --- | --- | --- | --- | --- |
| ATI Xpert 128 PCI | `Rage128gl_xpert128pci_zerostate.VBI` | 36864 bytes | `81a6e7807a3b7c03bbdd6b65ddcb5764bf00838e06026dd7f9384c451f994207` | 1002:0008 |
| ATI Rage Fury Pro AGP | `Rage128progl_zerostate.VBI` | 49152 bytes | `30728a143bc6fd8069eed50993463c4f0fa7d8289a241700541c054fa321e407` | 1002:0018 |
| ATI Rage Fury MAXX AGP | `FuryMAXX_zerostate.VBI` | 34816 bytes | `bacc8f370075256421a771f85543b954b529e974ed2ec4ba1470988da2f3957a` | 1002:2000 |

The 86Box/roms repository records where each image came from. The AGP
image is a Rage 128 Pro GL board, part number 113-63211-100, dumped from
a real card. The PCI image is a Rage 128 GL board, part number
113-57403-102, BIOS version BK1.0.13, from the theretroweb "ATI RAGE 128
GL PCI" BIOS dump. The MAXX image is part number 113-67308-100, from the
vgamuseum Rage Fury MAXX BIOS dump. All three are shadow-RAM copies taken
after the BIOS had run, restored to power-on state: the words the BIOS
writes into its own image at POST (the card's bus, device and function,
its ROM segment and its I/O base, and on the MAXX the second chip's bus,
device and function) are zeroed and the checksum byte is corrected. With
those words zero the BIOS takes its first-run path, which asks the PCI
BIOS for the card's I/O base. The supplied files are used unchanged; the
ROM binaries are not part of the source patch.

After PCI reset the chip loads its subsystem vendor and id from bytes
0x70 to 0x73 of the ROM (the Chip Specification, "ROM Based Straps"), so
each board reports the id its image holds. ATI's Windows 98 and Windows
2000 drivers list 1002:0018 as "Rage Fury Pro/Xpert 2000 Pro" and
1002:0008 as "Xpert 128". Each image sits behind the PCI expansion ROM
BAR in a 64 KB window padded with 0xff, mapped by the system BIOS during
POST.

The MAXX puts two chips on one AGP board. On AGP a chip's IDSEL strap
picks AD16 or AD17, that is device 0 or 1 on the AGP bus (the Chip
Specification, "External Straps"); the board is modeled with chip A as
device 0 and chip B as device 1. Since a machine registers one AGP slot,
the board registers a sibling slot at the next device number on the same
bus (an addition to `src/pci.c`), and chip B takes it. Chip A is the
system VGA and has the one BIOS image behind its expansion ROM BAR; chip
B is strapped as an extended-mode-only controller with no ROM, so the
board model supplies its subsystem id, 1002:2001, the id ATI's Windows
98 INF binds as the secondary device.

## Implementation

The device lives in `src/video/ati/`, beside the Mach64, one file per functional block:
the device shell, the legacy VGA path, the display block, surface
access, the overlay, the 2D engine, the command processor, the 3D
engine, primitive submission, the translation of 3D draws onto the
shared gfx3d triangle pipeline, the MPEG block, the multimedia I2C
master, the descriptor-list bus master and the MAXX pairing. Register
behavior follows the RAGE 128 PRO Register Reference Guide, the RAGE 128
Software Development Guide, the RAGE 128 VR / RAGE 128 GL Graphics
Controller Specifications (the chip specification, for the board straps
and the block overviews) and the three 1999 register supplements
(Multimedia Registers, Bus Master Registers, and Registers for CCE 3D
Packets). Where those
leave a datapath detail out, the sources say which earlier document (the
RAGE PRO Programmer's Guide) or which open-source driver supplied it:
the Linux r128 DRM, Mesa's r128 driver and xf86-video-r128, the XFree86
driver. Behavior that no public document describes is marked "modeled"
or "not documented" in the source and below.

`vid_ati_rage128.c` is the device shell: PCI configuration space, the
three base address registers (a 64 MB linear framebuffer aperture whose
lower half is local memory and whose upper half is the AGP window, a
256-byte I/O register block and a 16 KB memory-mapped register block),
the AGP and power management capability blocks (the PCI board lists only
power management), the expansion ROM BAR and the ROM straps, chip reset,
the dispatch that hands each register offset to the block that owns it,
the interrupt line, and the device definitions and options. Interrupts
are raised on INTA for vertical blank, vertical sync, the programmed
scan line, the snapshot and engine idle; the engine-idle interrupt is
raised on the engine's busy-to-idle edge, which the guide does not
describe and is modeled.

`vid_ati_rage128_vga.c` is the legacy VGA path. The card answers the
standard VGA ports and the A0000h window as a plain VGA through the
emulator's SVGA core, so the video BIOS POSTs and INT 10h text and
graphics modes render. The two 32 KB halves of the window are paged
independently from the chip's VGA page-select registers, and the chip's
own registers reach into the VGA core only where the guide says they do.
Extended overscan in VGA modes is not modeled.

`vid_ati_rage128_display.c` is the display block: the PLL register file
and clocks (the reference oscillator and dividers come from the PLL
information block of each board's BIOS image, 27 MHz on the AGP boards
and 29.5 MHz on the PCI board), the extended CRTC, the DAC and palette,
the hardware cursor, page flips, scanout and the emulation speed window
that measures the emulation speed at a vertical sync once at least 250 ms
of wall time has passed, and logs it when `RAGE128_LOG` is on. In VGA mode the core's own timings drive the
display; in extended mode this file derives the core's timings, pixel
format and scan address from the chip's CRTC registers, including
interlaced and double-scanned modes and tiled scanout. The pixel clock
is the bus clock (PCICLK, the reset source) or the PPLL, through the
selected post divider; a PLL divider below its minimum stops its clock,
and the internal clocks the test counter can select are counted. The 256-entry
palette stays in the pixel path at every depth, which is how gamma ramps
reach 15 and 16 bpp modes. 4 to 32 bpp lines, linear or tiled, doubled
or not, are drawn by gfx3d's frame layer through the palette; 24 bpp
tiled, whose 64-byte tile rows hold no whole number of pixels, still uses
the core's renderer. The 64x64 hardware cursor uses the image format the Software Development
Guide gives, gfx3d's AND_XOR, and is composed through gfx3d by the block it shares with the Mach64
(vid_ati_cursor.c), each pixel over two columns in the doubled
320-pixel modes. Those modes are drawn 320 wide when the emulator's pixel
and line doubling is disabled. A page flip through the
CRTC offset register is latched at the flip point, with the offset lock
honored. The monitor DDC channel is bit-banged through the monitor id
GPIO register, so the driver reads the monitor's mode list from its EDID.
The video input port is not emulated: its
field counters read zero and automatic snapshots never fire, while a
manual snapshot works. The memory checkerboarding controls are stored
and read back only.

By default every Rage 128 board, both MAXX chips included, presents a
monitor of its own on that channel, the high-resolution CRT EDID kept in
the shared DDC code (`src/video/vid_ddc.c`), in place of 86Box's regular
built-in monitor, which other cards keep. It describes a CRT
named "86Box R128v6" in one EDID 1.3 block: preferred timing 1600x1200
at 75 Hz, standard timings up to 2048x1536 at 60 Hz, and range limits of
50-150 Hz vertical, 30-108 kHz horizontal and a 300 MHz pixel clock.
With it the Windows 98, Windows 2000 and Windows XP drivers offer
2048x1536 and scan it unpanned. The 128-byte block sits in a 128-byte
EEPROM, so a read past its end repeats it. A custom EDID file chosen
under Settings, Display, Monitor EDID, Custom still takes precedence; if
that file cannot be read, 86Box reports it and the board falls back to
its own monitor. To give a Rage 128 the regular 86Box monitor instead,
use Export next to Default to save the regular EDID to a file, then pick
Custom and select that file.

`vid_ati_rage128_mem.c` and the bus helpers in `vid_ati_rage128_pm4.c`
give the engines one 64 MB card address space: the lower 32 MB is the
frame buffer and the upper 32 MB is system memory at the AGP base plus
the low 25 bits of the address. Bus mastering is gated by the PCI
command register's bus master enable and by the bus control register's
bus master disable bit, and goes one of two ways, as the driver set it
up: through the chipset's AGP aperture, or through the chip's own PCI
GART, an 8192-entry table of 4 KB pages at the page-table base register
that the PCI board's drivers use and that the Windows drivers also use
for the command buffers. The 3D draws run on threads that may not touch
the bus, so a color, depth or texture surface in system
memory, and any tiled 2D window, is copied into a host-side staging
arena on the submitting thread and written back after the work.

`vid_ati_rage128_ov0.c` is the OV0 video overlay: the register latch
model (a shadow set and an active set with the register-load lock
between them) and a per-scanline compositor that scales the YUV or RGB
source window onto the screen under the graphics and video color keys,
with the brightness and saturation controls and the DVD subpicture
blend. The subpicture's registers live in `vid_ati_subpic.c`, which
the Radeon shares. The Pro register guide describes only the color
conversion register from this block; the field layouts come from the
Multimedia Registers supplement and from what xf86-video-r128 writes for
Xv, and the subpicture registers, which no Rage 128 document lays out,
are modeled from what ATI's Windows driver writes; the Radeon's M6 guide
gives the same offsets and colour, contrast and rectangle fields. The
compositor is a model of the result, not of the chip's datapath. It
runs the chip's filters: four-tap horizontally, four-tap or a two-tap
blend vertically by OV0_STEP_BY,
eight phases from OV0_FOUR_TAP_COEF_0 to 4 or the hard-coded set
OV0_FILTER_CNTL picks, the vertical filter first. Packed 4:2:2 chroma
takes the chroma kernels on the luma lines, at half the luma position
and with the luma decimation; planar chroma has its own steps and
STEP_BY code. The rounding and the hard-coded coefficients are not
documented; the model rounds to nearest and takes ATI's own upscaling
set. The pick-nearest bits of OV0_SCALE_CNTL fix a direction's phase at
0. The programmable color conversion matrix and tiled source surfaces
are not modeled. The deinterlace pattern picks the field shown: its
pointer steps once per submitted field, weave shows Next or Curr as a
frame, and bob shows a field, moved down half a line by the SHIFT bits;
weaving two field buffers line by line is not documented and not
modeled. The scaler makes one output per ECP clock, held for
2^ECP_DIV screen pixels (RRG: VCLK_ECP_CNTL), and the subpicture steps
with it. Each line composes through gfx3d (gfx3d_compose_overlay): the
chip's DDAs become steps held at the X_START_END ends, the filters
gfx3d's four-tap kernels, OV0_COLOUR_CNTL the gains, the
key functions and OV0_CMP_MIX a truth table, and the subpicture registers
gfx3d's subpicture. 15 and 16 bpp sources widen by OV0_SCALE_CNTL's
PIX_EXPAND, the Mach64 family's SCALE_PIX_EXPAND (Mach64 RRG-G02700 5-8):
set, each channel's top bits repeated below it; clear, zero low bits. The
model had taken 86Box's v * 255 / 31 tables, then always repeated; no
manual gives the tables. A composed pixel keeps the line's top byte,
which neither the DAC nor its CRC reads.

`vid_ati_2d.c` is the 2D GUI engine the Rage 128 shares with the
Radeon, a C interpreter for the 2D datapath: solid and pattern paints,
screen-to-screen and host-data blits, mono expansion, Bresenham lines
and dashed lines, polyscanlines, color compare, the write mask and the
full ROP3 stage. `vid_ati_rage128_2d.c` holds the Rage 128's parts: its
surface latches, pitch encoding and AGP and tiled windows, the scaler
and stretch blits, gradient fills, the engine timeline, and the chip
descriptor (`ati_2d_chip_t`) that binds them to the shared engine. It runs both from direct register writes,
the path the XFree86 driver uses, and from the command processor's
type-3 packets, whose grammar is modeled from captured Windows traffic
where the Software Development Guide leaves it open. The packed YUV
byte order, the YUV to RGB equations and the effect of the destination
tile bits are taken from the RAGE PRO Programmer's Guide, which the
Rage 128 guides leave out, and the source says so at each spot.
PAINT packets read each corner coordinate as signed 16-bit, so a right
edge of 0x7fff clips to the scissor, as ATI's Windows 95 driver expects.
The SDK's sign-extended -8192 to 8191 coordinates retain their values;
the wider decode is modeled. Register-started host data puts its first
row on DST_Y and walks DP_CNTL DST_Y_DIR's way (ati-tests' bottom-to-top
fixtures, shared by its Rage 128 and R100 tests).

`vid_ati_rage128_pm4.c` is the CCE command processor. The drivers submit
2D and 3D work as PM4 packets in a ring buffer in system memory; the
device reads the ring by bus mastering, parses type 0, 1, 2 and 3
packets, follows indirect buffers, and writes its read pointer back to
the host address the driver polls. The written-back pointer is the
retire pointer, held before the oldest deferred draw until its raster
batch is flushed, so a driver that recycles a command buffer once the
pointer has passed it does not overwrite work not yet drawn. The pointer
catches up after the idle flush, on starvation inside a packet and in a
WAIT_UNTIL stall; a draw that resumes after starvation starts its hold
at the released position. Command-stream GUI_SCRATCH_REG0-5 fences,
including writes through MM_INDEX / MM_DATA, become visible after the
batch flush and its AGP color and depth write-back. GUI reset, full PM4
reset and read-pointer writes clear the retirement hold atomically. Full
PM4 reset clears pending scratch fences under the raster flush lock; GUI
reset drops them with the abandoned batch while the executor is parked.
Execution is split across two threads, as the Voodoo command FIFO is: on
every write to the ring's write pointer the CPU thread copies the new
ring dwords into a FIFO inside the device, and a CCE thread pops, parses
and runs them. The busy bits the drivers poll account for FIFO,
executing, hung and deferred raster work, plus unfetched ring work; the
engine-idle interrupt follows FIFO exhaustion and the deferred-batch
flush. An indirect-buffer chain that submits itself again is treated as
a hung engine until the driver resets it. The CCE microcode RAM is not
modeled: the drivers' microcode loads are accepted and read back as
zero, and packets run as C code. The write-pointer delay register is
stored but the delay is not modeled, since the fetch happens at the
write itself.

`vid_ati_rage128_3d.c` is the 3D engine: the CCE 3D state registers and
the 3D type-3 packets, the register latch and the vertex walks of the
draw packets (inline vertices and indexed vertex buffers read over the
bus). Every submitted primitive carries a snapshot of the engine state
it was submitted under, and a flat decode of every register field the
3D pipeline uses is derived from that snapshot. Setup driven by CPU
writes of the vertex registers is not modeled, since every driver seen
submits 3D work through packets. A PLANE_3D_MASK_C write also loads
DP_WRITE_MASK, as the guide says, so the OpenGL drivers' depth clear keeps
the stencil byte; a DP_WRITE_MASK write leaves the 3D mask alone, which is
modeled from the Windows 98 Direct3D driver's clears. Rows of a 3D target
past the end of local memory are dropped; whether the chip wraps them is
not documented, and no driver seen draws there.
`vid_ati_rage128_raster.c` submits each primitive, and `vid_ati_rage128_gfx3d.c` translates the decoded state
onto gfx3d, the triangle pipeline the emulator's 3D cards share: two
texture stages (4 and 8 bpp palette, ARGB 1555, RGB 565, ARGB 8888,
ARGB 4444, 24-bit RGB, RGB 332, 8-bit gray, packed YUV 422, AYUV 444
and S3TC texels; the 16-bit pseudocolor type has no decoder and samples
as opaque white), mipmapping with a per-pixel level of detail, the
texture combine and lighting pass, specular, vertex and table fog, the
alpha test, 16-, 24- and 32-bit depth with stencil, alpha blending,
dithering, polygon stipple, chroma key, scissors and plane masks, into
ARGB 1555, RGB 565, ARGB 4444 and ARGB 8888 targets.

`vid_ati_mpeg.c` is the MPEG-2 macroblock assist, the IDCT and
motion-compensation back end that ATI's DVD player uses, shared with the
Radeon; `vid_ati_rage128_mpeg.c` places it in the chip. One type-3
packet carries one macroblock: writes to the four motion-compensation
control registers followed by the run-level coefficients of its six 8x8
blocks; the device expands them, runs the inverse DCT, fetches the
prediction from the frame buffer, adds the two and writes the result
back. It also models the authentication port between the DVD decoder
and the chip. The chip specification gives the block overview and the
register guide only the field bit ranges; what the fields mean, the
packet grammar and the prediction arithmetic are reverse engineered from
the software model inside ATI's Windows 98 motion-compensation driver,
and the source cites the routine for each piece. The inverse DCT is the
double-precision reference transform IEEE 1180 measures against: the
driver's model carries two different integer routines, so neither is
taken as the chip's. It and the authentication port are shared with the
Rage XL (vid_ati_idct.c). A launch draws as gfx3d blits of 8 bpp planes,
its half-pel taps rounded once and two predictions averaged up, as
MPEG-2 rounds; the harness checks random launches against the driver's
arithmetic.

`vid_ati_rage128_i2c.c` is the chip's hardware-assisted I2C master, the
bus the chip uses to program multimedia parts such as video decoders and
TV tuners: a 16-entry byte buffer behind I2C_DATA, byte counts and an
enable in I2C_CNTL_1, and a GO bit plus DONE, NACK and HALT status in
I2C_CNTL_0, with the I2C interrupt in GEN_INT_STATUS. A transfer runs to
its end inside the write that starts it. The master has its own I2C bus,
separate from the monitor DDC lines, and no board has anything on it, so
every transfer that sends a byte ends with the address not acknowledged,
the way a card with no tuner or decoder answers, so a client sees no part
at that address. The field layouts come from the Multimedia Registers
supplement and the programming sequence from the Video Capture
programmer's guide supplement.

`vid_ati_rage128_bm.c` is the chip's descriptor-list bus master, which
moves blocks between system memory and the frame buffer without the CPU.
A client builds a table of four-dword descriptors in system memory (frame
buffer offset, physical system address, a command dword with the byte
count and an end-of-list bit, and a reserved dword), then writes the
table's address and a trigger to one of the four VIP channel registers,
BM_VIP0_BUF to BM_VIP3_BUF. Trigger 0 copies system memory to the frame
buffer and trigger 1 the other way; the end of the list sets the bus
master interrupt in GEN_INT_STATUS. The list runs to its end inside the
write that starts it, only while the PCI command register and BUS_CNTL
allow bus mastering, and its frame buffer stores take the same path as
CPU stores through the linear aperture, so the screen and the GPU
backend see them. A start written by a ring packet runs on
the emulation thread at its next register read. The other triggers, the
capture buffers and the GUI channel are stored and start nothing. The
register fields come from the Bus Master Registers supplement and the
descriptor layout and start sequence from the Software Development
Guide.

`vid_ati_rage128_maxx.c` is the MAXX board: two chip instances plus the
logic between them. The two chips share one monitor connector, and the
chip documents do not describe the board logic that picks which chip's
CRTC drives it, so it is modeled from what ATI's Windows 98 driver does
with the general-purpose I/O pads of both chips: a flip strobes a pad
to hand the connector to the chip that rendered the frame, and the
driver's inter-chip module locks chip B's raster to chip A's. The switch
is made at the wanted chip's next vertical sync so every frame on the
connector is whole; the two rasters are not phase-locked, so the new
chip starts at its own frame boundary. In the emulator Windows 98
re-POSTs chip B from chip A's image.

## 3D rendering

gfx3d draws on its software renderer by default: an interpreter, with
a span compiler on arm64 and x86-64 hosts (the recompiler option), and
with more than one render thread the draws are batched and spread over
the threads. The GPU renderer option draws on gfx3d's first host GPU
backend that starts, and on the software renderer where none does. A
draw state the GPU backend cannot draw moves the device to the
software renderer for the rest of the session. On a GPU, video memory
the 3D engine drew is brought back before the CPU, the 2D engine, the
scanout or a bus master reads it, and video memory written elsewhere is
sent to the GPU before the next draw reads it.

## Environment switches

Every Rage 128 environment switch the device reads, taken from the
source. All are development switches; none is needed to use the device.

Logging:

| Variable | Values | Effect |
| --- | --- | --- |
| `RAGE128_LOG` | `1`, `0` | Turns the device's routine log lines on or off for the session: mode changes, the emulation speed window line, startup and close summaries, and the lines the profiling switches below produce. Off by default; a build configured with `ENABLE_RAGE128_LOG` defaults to on. Failures (no GPU backend, a stuck fence, a verify mismatch, an unhandled packet) are logged either way. |

Renderer selection:

| Variable | Values | Effect |
| --- | --- | --- |
| `R128_JIT` | `0`, `1`, `verify` | Overrides the recompiler option. `verify` draws every row both compiled and on the interpreter, compares the bytes and keeps the interpreter's, on one thread. |
| `R128_GPU` | `0`, other | Overrides the GPU renderer option; any value other than `0` means on. |

Verify modes:

| Variable | Values | Effect |
| --- | --- | --- |
| `R128_CONV_VERIFY` | set to anything | Each extended-mode line gfx3d's frame layer draws is drawn again by the svga core's renderer and compared; a difference is logged. |

Profiling:

| Variable | Values | Effect |
| --- | --- | --- |
| `R128_MMIO_PROF` | nonzero | Times register reads and writes into the register fields of the emulation speed window's log line. |
| `R128_SLICE_PROF` | nonzero | Times scanout rendering, the SVGA poll and the ring pump into the matching fields of the emulation speed window's log line. |
| `R128_MAXX_LOG` | nonzero | On the MAXX, logs the pad writes, connector switches, raster-lock changes and the BIOS scratch register of both chips. |

Capture and dumps:

| Variable | Values | Effect |
| --- | --- | --- |
| `RAGE128_CAPTURE` | output path | Records the device's command stream and bus reads from the start of the session for the offline replay tool; a path ending in `.zst` streams through `zstd`, a multi-chip board writes one tagged file per chip, and an armed tap forces one render thread. See `tests/video/rage128/replay-harness/README.md`. |
| `RAGE128_MCDUMP` | output path | Writes every MPEG macroblock packet of an authenticated session as the device receives it, one line per packet with the key in force; a relative path is taken from the machine's folder. Diagnostic only. |

## Driver behaviour

What guest software does with the card, by OS and program. Entries come
from disassembly ("RE" and an address), captured command streams,
traces, or the open drivers' source.

### Video BIOSes

- At POST each BIOS writes the card's PCI bus, device and function, ROM
  segment and I/O base into its shadow image at 126h-12Bh (the MAXX writes
  chip B's too). If those words are zero it asks the PCI BIOS for BAR1
  and leaves its ROM segment and a signature in BIOS_1_SCRATCH. It finds
  its I/O base again by that signature, scanning I/O space if it must (RE
  c000:01be, c000:028e).
- The VBE window call writes MEM_VGA_WP_SEL and _RP_SEL as 8N and 8N+4
  (8 KB units), or as 2N and 2N+1 with VGA_ATI_LINEAR set (RE c000:45a6).
- The mode set writes CR12 and reads it back through CRTC_V_DISP before
  the extended-to-VGA hand-off, which clears CRTC_EXT_DISP_EN (RE
  c000:50cf, c000:64d0).
- On the AGP boards POST changes only MEM_ADDR_CONFIG's MEM_BUS_WIDTH.
  The Xpert 128 PCI BIOS sizes memory: it sets MEM_BUS_WIDTH and keeps
  the first 128-bit geometry whose pattern test passes (RE c000:7df2).
  Its ROM image does not run the sizer, so the reset value is that row:
  0003012Ch with 32 MB, 00020102h with 16 MB. With the 64-bit value the
  Windows 98 driver set 1920x1200 at 32 bpp with a 1600-wide CRTC. POST
  never writes CONFIG_MEMSIZE. It programs MCLK to 120 MHz.
- POST sets up the VIP port (VIPH_CONTROL 0C40h, VIPH_TIMEOUT_STAT 0C50h,
  the register port at 80h/84h) and reads each slave's register 0 for the
  Rage Theater's ID (RE c000:9438).
- The PLL block (ROM word 48h, then header + 30h) gives 27.00 MHz, divider
  60 and XCLK 120 MHz on the AGP Pro image, and 29.50 MHz, 65 and 90 MHz on
  the Xpert 128 PCI's.
- The MAXX BIOS installs INT 10h and 6Dh without checking a strap (RE
  c000:0378). Its INT 10h AX=A005h answers with the answering chip's own
  I/O base (c000:55b4). It checks BIOS_1_SCRATCH's high word, the bus and
  device and function, before it uses a chip's I/O base. POST leaves the
  AMCGPIO pads 0-3 driven high.

### Windows 98 (ATI 4.13.7192 unless named)

- **Install.** `ati2vxaa.vxd` looks up (device ID, CFG_ATI_REV_ID) in an
  ASIC table at file offset 7040h, counting the revision down to 0. With
  no match, hardware init fails (Device Manager code 24): 5046h has rev 1,
  5245h revs 2 and 3. `Atii9xaa.inf` binds by exact subsystem only. It
  lists 1002:0018 as the Rage Fury Pro/Xpert 2000 Pro and 1002:0008 as the
  Xpert 128. The 1999-2000 INFs bind the bare device IDs.
- **CCE.** The driver sets PM4_MICRO_CNTL FREERUN to start the CCE, and
  clears the PM4_BUFFER_CNTL mode to stop it. It reads PM4_BUFFER_DL_RPTR
  to reuse indirect buffers. It counts ring space from the DL_WPTR
  readback, and waits for its RPTR copy to equal it. It writes one
  GUI_SCRATCH_REG fence per draw. The PLL calibration loop restarts the
  PLL_TEST_CNTL count and reads TEST_COUNT back.
- **2D, `ati2draa.drv`.**
  - It sets ONE_REG_WR on every type-0 header and streams palette entries
    that way. Its ring has no type-1 packets.
  - Brushes: mono 8x8 rows 0-3 in the first dword. It uses brush types 0,
    1, 6, 7, 10, 13 and 15; patterned 16 bpp fills are type-10 stamps with
    ROP E2h.
  - PAINT 11h is sent with 2 dwords. POLYLINE 95h has one dword per GDI
    point, with no closing point. POLYSCANLINES 98h can carry a span count
    of 0.
  - HOSTDATA_BLT 94h: colour rows are packed w × bpp bytes, padded only at
    the end; mono stamps count packed dwords; the size dword is (w<<16)|h
    rotated by 16. Large-font text uses 94h with srcdt 1.
  - SCALING 96h is always opened with the undocumented type-3 26h (payload
    11111111h) and PURGE 2Dh. The block carries MISC_3D_STATE 100h or 500h
    and increments with the low 4 bits clear.
- **DirectDraw and Direct3D, `ati3draa.dll`.**
  - It fills a command buffer, waits on its 256-entry fence ring, then
    submits it, and never writes a submitted buffer (RE b00cc100).
  - It presents with WAIT_UNTIL EVENT_CRTC_OFFSET behind the flip, and the
    blit is CNTL_BITBLT 92h. PM4_IW_INDOFF is relative to the AGP aperture.
  - TRANS_BITBLT 9Ch is a fixed 12 dwords with x in bits 29:16. TRANS_SCALING
    97h (source key plus stretch) is 20 dwords and always replicates.
  - Texture palettes go through 1968h/196Ch, the fog table through
    FOG_TABLE_INDEX/DATA, the second stage's combine through 1A34h, and
    the stencil reference and masks through 1AD0h. None of these
    registers is in the public guides.
  - DXTn textures are datatype 0 with PRIM/SEC_TEX_CNTL bits 27:26 = 1, 2
    or 3. Every draw sets TEX_MAP_ALPHA_IN_TEXTURE. LOD_BIAS is 0Fh, or 7Fh
    for nearest-map filtering. A 32-bit Z clears to FFFFFF00h. It draws
    with 3D_RNDR_GEN_PRIM 25h.
  - The overlay: it sets OV0_LOCK and spins on OV0_LOCK_READBACK, and
    writes OV0_KEY_CNTL as 11h (no key), 114h (source key), OR 50h
    (destination key) or 0 (hidden).
- **OpenGL ICD (Quake III).** It uses vertex formats 87h (10 dwords) and
  387h (13), and sets shading only through PM4_COLOR_FCN. ICD 4.11.1274 is
  the fastest Win9x OpenGL on the Rage 128 Pro.
- **DVD and motion compensation.**
  - `ATIMCRAA.DLL` carries a software model of the MPEG block. Packet 31h
    is a mode word plus records: 0 ends a block, 1 holds coefficients, 3
    is MC_START_CNTL, and 5-7 are register lists.
  - It sets MC_START_CNTL bit 25 only for blocks with a residual, with a
    ONE+ONE blend.
  - Its subpicture parser programs 540h-588h: SUBPIC_CNTL DISPLAY_EN,
    SHOW, and the forced-display pair.
  - `cinmst32.dll` builds the 31h packets and runs the M2IA exchange on
    1F88h/1F8Ch: write 4 then 0, expect status 8, answer the challenge
    with H, send the host key, expect 9 and then 1Ah.
- **Games.** Age of Empires II copies on-screen areas into overlapping
  offscreen buffers with TRANS_BITBLT. The 4.13.7192 driver distorts
  textures under table fog in Thief 2.

### Windows 2000 (ATI 5.13.3279)

- `ATII2KAA.INF` lists the same two subsystems as the Win98 INF. The
  miniport `ati2mtaa.sys` looks up the POSTed MEM_ADDR_CONFIG in its
  memory tables. With no match it sizes memory as 0, and Windows falls
  back to VGA (RE 408d0).
- The miniport loads the microcode and starts the ring in mode 2
  without FREERUN. It writes the ring size before its SOFT_RESET_GUI
  pulses, then changes only the mode.
- The driver writes a FLUSH_n register for every draw, and Direct3D sends
  SET_SCISSORS 1Eh for every draw block (about 900 a second).
- `ati2dvaa.dll`:
  - Colour-keyed blits use CLR_CMP_CNTL 02000005h. BRUSH_Y_X is 8 - (origin
    & 7).
  - The gradient fill draws through the scaler. It writes the unnamed
    1A40h-1A60h as a 9-dword burst of per-channel slopes and starts, and
    zeroes them after each op.
  - AlphaBlend writes the unnamed 1A88h-1A90h as (0, 0, alpha<<16).
  - The overlay subtracts 1 from right and bottom, doubles OV0_V_INC when
    interlaced, and alternates buffer sets 0 and 3.
- `atioglaa.dll` presents every frame with BITBLT_MULTI 1Bh, and its swap
  chain stalls if the packet is dropped. Direct3D keys RGB565 textures
  with 07FFh.

### Windows XP

- The display driver programs interlaced 800x600 at 36 MHz with
  whole-frame line counts (total 703, display 600).
- Direct3D writes PM4_VC_DEBUG_CONFIG about 700 times a second after its
  flip.
- The Windows drivers read the monitor's EDID over DDC on GPIO_MONID, and
  offer modes up to the EDID's largest unpanned. Without an EDID, one
  defaults to 1600x1200 and pans larger modes.

### Linux

- **xf86-video-r128.**
  - It reads the frame buffer through BAR0 (base masked with FC000000h)
    and the registers through BAR2, and sizes memory from CONFIG_MEMSIZE.
  - It parses the ROM's PLL block, falling back to 29.50 MHz, divider 65
    and XCLK 103 MHz.
  - DDC is on GPIO_MONID: clock pad 2 and data pad 1 for VGA, pads 0 and 3
    for DVI.
  - For the DRI it writes AGP_BASE, turns the on-chip GART off and clears
    BUS_MASTER_DIS.
  - XAA draws through the registers, EXA through DST_WIDTH_HEIGHT and
    DST_HEIGHT_WIDTH. It waits on GUI_STAT, and on a timeout it pulses
    SOFT_RESET_GUI and resets the CCE.
  - Xv locks the overlay, folds ECP_DIV into OV0_H_INC, and only ever
    writes key 50h.
- **r128 DRM.**
  - The start sequence: GART page, ring offset ORed with 02000000h, WPTR =
    RPTR = 0, watermarks (16, 8, 8, 128), 256 microcode pairs, an engine
    reset with MCLK forced on, then the mode, size and NOUPDATE and
    FREERUN. It accepts only the bus-master modes.
  - The idle check waits for both busy bits clear and a full FIFO count.
    Flush sets DL_DONE on the current WPTR.
  - Indirect buffers go by PACKET0(PM4_IW_INDOFF, 1) with a bus address,
    padded with a type-2 packet.
  - Context comes as PACKET0(DST_PITCH_OFFSET_C, 11). The swap is
    BITBLT_MULTI 9Bh per clip rect, the clear CNTL_PAINT_MULTI.
    HOSTDATA_BLT counts dwords.
- **Mesa r128 (up to 7.11).** It sets PM4_VC_FPU_SETUP before the first
  draw and culls per pass with bit 18 clear. glColorMask goes into
  PLANE_3D_MASK_C. Points and lines are drawn as triangles. Stencil needs
  24-bit Z, and is in software otherwise.
- `aty128fb` checks the PCIR pointer at ROM 18h, and reads the revision
  from CONFIG_CNTL 20:16.

### Rage Fury MAXX (Windows 98, MAXX 4.12.7942)

- The generic drivers run one chip. The MAXX INF binds 5046h's
  subsystems 20001002h and 20011002h ("Secondary"), and sets
  `Desktop MAXX=1` and CmdThrottle 100000h. No MAXX driver exists for
  Windows 2000 or XP.
- `ATI3DRAU.DLL` sets AMCGPIO_MASK 000FF0FFh and AMCGPIO_EN FFh on both
  chips. A DirectDraw flip queues AMCGPIO_A = V then V & ~1 in the
  rendering chip's stream. It reads chip B's AMCGPIO_Y bit 14 to know
  which chip is shown (RE b00bf810).
- `ATI2I9AU.DLL` locks chip B's raster to chip A's, either by restarting
  the CRTCs or by HTOT_PPLL_SLIP. It finds the pair through INT 10h
  AX=A005h.
- The driver programs a PCF8591 through chip B's I2C (address 98h, control
  40h), and maps chip B's command buffers through its on-chip PCI GART.
  Windows re-POSTs chip B from chip A's image.

### Windows 95, DOS and the rest

- The Windows 95 display driver erases a text line with a PAINT whose
  right edge is 7FFFh. Its Direct3D driver writes a rising count to
  GUI_SCRATCH_REG0 behind a game's self-test draws.
- Commander Keen 4-6 write the VGA pel panning in mid-frame.
- The OpenGL driver under Quake III flips by writing CRTC_OFFSET without
  WAIT_UNTIL, and draws every triangle as 3D_RNDR_GEN_INDX_PRIM 23h from
  GART vertex buffers.
- Every driver seen submits 3D only through CCE packets. None sends type-2
  triangles, VQ textures or the 3D save and play context packets.

### Driver bugs

- **BIOS.**
  - It pages the VGA window with VGA_MEM_PS_EN clear, the bit the guide
    makes the enable, and a later text mode keeps the stale selects.
  - Its delay loop uses the undocumented PLL TEST_COUNT as a timer.
  - The MAXX BIOS's INT 10h hook has no strap check, so whichever chip's
    BIOS runs last owns INT 10h.
- **Windows 98.**
  - Setup rejects OEM and Pro Ultra boards through its R1289x.dat list
    ("display driver is not compatible").
  - The PLL calibration loop has no timeout.
  - `ati2draa.drv` sends its blit scissors one past the rectangle, unlike
    its other builders (harmless).
  - `ati3draa.dll`:
    - TRANS_SCALING leaves an earlier blit's source in its SRC_PITCH_OFFSET
      slot.
    - The antialiasing resize writes 10001h into a scaler slot the SDK
      reserves.
    - Its smallest mip uploads declare an 8-pixel tile but carry only the
      real pixels.
    - HOSTDATA_BLT's count is in pixels where the other drivers use
      dwords.
    - It uses SECONDARY_TEXTURE_COMBINE_CNTL (1A34h), which the RRG lists
      as deleted.
    - Reserved bits: TEX_CNTL_C bit 6 for SUBTRACT, PM4_VC_FPU_SETUP bit
      18 (it culls on the CPU and needs both windings drawn), and the
      PRIM/SEC_TEX_CNTL 27:26 it leaves stale.
    - It never writes PLANE_3D_MASK_C, relying on its reset value.
  - The 4.12 Direct3D driver writes Z_PITCH_C 81 for a 640-wide Z, and
    tiles Z with a pitch that is not a multiple of the 64-byte tile.
  - `cinmst32.dll` ignores the coefficient copy's error return before
    authentication, so the packets carry stale data (413,137 stale dwords
    in one capture).
  - `ATIMIAXX.DLL` and `ati3draa.dll` carry on when the M2IA status polls
    time out.
  - A 3D_RNDR_GEN_PRIM sender builds its header once per batch loop, so
    the last, shorter batch's COUNT claims the earlier ones' length.
- **Windows 2000.**
  - The driver expects PM4_BUFFER_CNTL's ring size to survive
    SOFT_RESET_GUI, which the supplement says resets it.
  - It waits for PM4_STAT idle with no timeout after stopping the CCE with
    a packet unfetched.
  - The miniport never sets FREERUN.
  - `ati2dvaa.dll`'s gradient fill can run a later caption on the zeroed
    registers. It writes OV0_KEY_CNTL video key function 3, a reserved
    code, and an SDK-reserved scaler slot, and leaves garbage in
    TRANS_BITBLT's unused slot.
- **Linux.**
  - xf86-video-r128's Xv writes the exclusive edge to OV0_Y_X_END, one past
    the end.
  - Its `r128_reg.h` numbers the key-function EQ and NE macros opposite
    to the supplement.
  - The DRM's `r128_do_cce_reset` resets the ring pointers on a running
    CCE.
- **Other.**
  - The Windows 95 driver's PAINT right edge of 7FFFh breaks the SDK's rule
    that bits 14-15 copy bit 13.
  - The Quake III OpenGL driver clears Z with an 801x609 paint while a
    full-screen AUX3 scissor is still on.

## Guests and limits

The source records what has been run against the device, not a
guarantee for any title: the video BIOS and DOS programs through INT 10h
and the legacy VGA path; Windows 98 with ATI's driver package (the
display driver, the Direct3D and DirectDraw drivers and the DVD player's
motion-compensation driver); Windows 2000 with ATI's display driver,
miniport and OpenGL driver, Quake III included; the Windows XP driver;
and Linux with the XFree86 r128 driver, the r128 DRM and Mesa's r128
driver under the DRI, including the PCI GART mode the PCI board's
drivers use. The comments in the sources name the driver and the
observed behavior wherever a modeling decision rests on one.

Known limits:

- Timing is not cycle accurate. The device models the busy and idle
  states the drivers poll, not the chip's throughput, and the command
  fetch happens at the write-pointer write.
- The CCE microcode RAM is not modeled; packets run as C code.
- Setup driven by CPU writes of the 3D vertex registers is not modeled.
- The overlay's color matrix and tiled sources are not modeled, and its
  filters' rounding and hard-coded coefficients are modeled, not
  documented.
- The video input port is not emulated, and extended overscan in VGA
  modes and memory checkerboarding are not modeled.
- The 16-bit pseudocolor texture type samples as opaque white.
- The MAXX connector logic and raster lock are modeled from the Windows
  98 driver's use of the pads; the chip documents do not describe them.
- The Rage Fury MAXX is particular about the machine it sits in, as the
  real board was. In 86Box it is developed and verified on the Intel
  440BX machines; on other AGP chipsets it may not come up at all, and
  that is not a bug report for the emulator. It needs the MAXX release of
  ATI's Windows 98 driver (4.12.7942) to drive both chips; the generic
  Rage 128 drivers run one chip.
- The recompiler needs an arm64 or x86-64 host; the GPU renderer needs a
  build with SDL3 and a host where one of gfx3d's GPU backends (Vulkan
  or Metal through SDL_gpu, or OpenGL 4.1) starts.

## Verification

With `BUILD_TESTING=ON` and GCC or Clang, `tests/README.md` describes
four CTest rows (ReplaySynth needs Python 3): `Rage128.Registers.Stock`,
`Rage128.Registers.JitVerify` and `Rage128.Registers.Gpu` run the
host-side register harness, which instantiates the device on the host and
checks register readback, reset state and 2D and 3D output against the
documentation and the open-source drivers, on gfx3d's interpreter, with
its span compiler verified against the interpreter, and on a host GPU;
`Rage128.ReplaySynth` replays synthetic command streams, generated
without a guest, through the device sources and checks their pixels. On
a host GPU, filtered and blended pixels may differ by a step a channel,
gfx3d's documented GPU approximations; every other check stays exact. An
emulator-run test proves that the device is consistent with the
documentation and the drivers; it does not
establish what real silicon does.
