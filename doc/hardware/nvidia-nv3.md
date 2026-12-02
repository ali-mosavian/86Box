# NVIDIA NV3 / RIVA 128

The RIVA 128 and RIVA 128ZX run on the shared NVIDIA model described in the
[NV15 reference](nvidia-nv15.md). This page lists what NV3 does differently and
the choices the model makes for it.

## Boards

| Board | Device | PCI ID, revision | Memory | BIOS |
| --- | --- | --- | --- | --- |
| RIVA 128 PCI | `nv3_pci` | `12D2:0018`, `10h` | 4 MB | `ver15500._rv` |
| RIVA 128ZX PCI | `nv3t_pci` | `12D2:0019`, `20h` | 8 MB | `nv3t182b.rom` (not available: unit tests only) |
| Creative Graphics Blaster RIVA 128ZX (CT6730) | `nv3_ct6730` | `12D2:0018`, `20h`, AGP 1.0 | 8 MB | `creative-ct6730.vbi` |

## The model

[`vid_nv3.c`](../../src/video/nvidia/vid_nv3.c) describes the three boards:
NV3's BAR0 blocks, classes, interrupt sources, straps, PLLs, cursor and the
masks the RIVA 128ZX widens, as descriptor fields of the shared engines. The
blocks only NV3 has are in their own files:

- [`vid_nv3_prm.c`](../../src/video/nvidia/vid_nv3_prm.c) and
  [`vid_nv3_pme.c`](../../src/video/nvidia/vid_nv3_pme.c): PRM, the real-mode
  access window, PRMFB and PME.
- [`vid_nv3_pfifo.c`](../../src/video/nvidia/vid_nv3_pfifo.c): CACHE0 and CACHE1
  with Gray-code pointers (32 entries, 64 on the RIVA 128ZX), RAMHT, RAMFC,
  RAMRO and the DMA pusher.
- [`vid_nv3_pgraph.c`](../../src/video/nvidia/vid_nv3_pgraph.c): the register
  file and its masks, context switching, traps, notifiers through NV3 DMA
  objects, and work that takes guest time: a pixel per 100 MHz cycle and the
  memory traffic at the memory clock less scanout, overlapping.
- [`vid_nv3_classes.c`](../../src/video/nvidia/vid_nv3_classes.c): classes
  `01h`–`1Ch` but `17h`, decoded into the 2D operations NV4 and later use;
  class `17h` (Direct3D 5) is in [`vid_nv_d3d.c`](../../src/video/nvidia/vid_nv_d3d.c).

## Real mode access

Ports `3D0h`–`3D3h` show four bytes of an RMA register, picked by CR38 bits
3–1; CR38 bit 0 lets writes through. The ports answer only while SR06
holds the extended registers unlocked; locked, they read `FFh`. The registers are SIG (`2B16D065h`),
ADDR (below 16 MB BAR0, above it BAR1), DATA, DATA_PARTIAL and their
auto-incrementing forms. The BIOS reaches BAR0 this way:

- Its dword read sets ADDR, picks DATA (CR38 5) and reads `3D2h` before
  `3D0h`, so every DATA read reaches the address.
- Around every access it saves ADDR and DATA's low half, read at the old
  address, and puts them back through DATA_PARTIAL (CR38 7, `3D0h` only).
- VBE `PhysBasePtr` comes from BAR1's mirror at `1814h` read this way.

Found by tracing XP's boot (`BOX_VIDEO_TRACE`, `NV3_TRACE`) and reading the
ELSA BIOS's helpers at `C000:3663h`–`3736h`.

## VGA window banks

CR1D (writes) and CR1E (reads) move the `A0000h` window in 32 KB steps of
plane address in every memory mode. The ELSA BIOS's write pixel
(INT 10h `0Ch`) in VBE mode `104h` (1024×768, 4 bpp planar) sets both to 2
from line 512, 64 KB into each plane. Found by a VBE probe that draws every
mode, with `NV3_TRACE` logging the CRTC writes.

## Horizontal blank

xf86-video-nv's `riva_dac.c` writes horizontal blank end bit 6 to CR25 bit 4
and blank start bit 8 to CR2D bit 2, with the end at the line's last
character. The BIOS's VBE modes `145h` and `146h` blank from character 199
(`C7h`) to 7 (CR25 bit 4 clear) in a 264-character line: 64 characters, so
the end compare starts after the first blanked character. Its 640-wide
modes leave CR25 bit 4 clear with an end of `22h` after a start of `50h`,
which needs the six-bit compare.

## Line compare

The BIOS's VBE modes `145h` and `146h` (1600×1200) leave the VGA line
compare at `3FFh` (CR18 `FFh`, CR7 bit 4, CR9 bit 6) and set CR25 to `0Fh`
for the vertical timings' bit 10; the X server's `vgaHWInit`, which
xf86-video-nv uses, also sets the line compare to `3FFh` for every mode.
Their pictures run past line 1023, so the split does not restart the scanout
there.

## DDC

The monitor's DDC lines are bit-banged through the extended CRTC: CR3F bit 5
drives SCL and bit 4 SDA, CR3E bit 2 reads SCL and bit 3 SDA, as
xf86-video-nv's `riva_dac.c` and envytools have it. The ELSA BIOS's VBE
`4F15h` sets CR3F bit 0 while it runs, waits up to 400 polls for SCL to go
high (clock stretching) and 40 for SDA, and reports DDC2 (`BL` = 2).

## DMA pusher

The pusher reads its pushbuffer over the host bus: `CACHE1_DMA_TARGET` 2 for
PCI, 3 for AGP, whose page table holds aperture addresses the bridge's GART
translates. NVIDIA 3.37 uses 2 on PCI boards; on an AGP board Direct3D's
pushbuffer is in AGP memory (target 3, aperture `E2000000h` on the 440BX).

## AGP

Strap bit 5 picks the host bus: 0 PCI, 1 AGP; on the RIVA 128ZX bit 9 adds
AGP 2x, and bit 3 picks PCI ID `0019h` and a power management capability
(envytools). The CT6730 is a RIVA 128ZX (`PMC_BOOT_0` revision `20h`) with
8 MB of SDRAM on AGP 2x (The Retro Web), and its BIOS's PCI data names
`0018h`: bit 3 clear, straps `272h`. It has an AGP 1.0 capability at `44h`
(the PCI boards have no capability list): `AGP_STATUS` `04000003h` (1x and
2x, no SBA or fast writes), `AGP_COMMAND` at `4Ch`, mirrored at
`MMIO 184Ch`, taking a rate, AGP enable and `RQ_DEPTH`.

## Driver behaviour

Where the Linux drivers differ from these: [Linux drivers](nvidia-linux-drivers.md).

- **BIOS** (ELSA 1.55.00 on the RIVA 128, Creative 1.72.3D on the CT6730):
  unlocks the extended CRTC with SR6 = `57h` when `3D0h` reads `FFFFh`
  (locked); otherwise (unlocked) it writes `5706h` to `3D0h`, a no-op. It probes
  `PMC_BOOT_0` and `PFB_BOOT_0` through RMA on every VBE call. At POST it
  writes `PFB_BOOT_0`, which the drivers then read: ELSA `06h` (4 MB SGRAM,
  128-bit), Creative `23h` (bit 5 SDRAM, `RAM_AMOUNT` 3: 8 MB to
  `riva_hw.c`). Creative's VBE `4F00h` still reports 4 MB: it maps
  `RAM_AMOUNT` 1 to 2 MB and every other value to 4 MB. Creative's POST
  writes `AA0Dh` to the CRTC pair Miscellaneous Output bit 0 does not
  select and expects `FFh` back; another value means a second adapter.
- **Win98's boot logo** read-modify-writes CR09, CR14 and CR17 through
  `3D5h`; reads of `FFh` there gave a 640×800 logo, cut off on the right.
- **XP `vga.sys`** (VgaSave, used during boot, in Safe Mode and until the
  board's driver loads): VBE `4F00h`, `4F01h` for every mode, then `4F02h`
  with `4112h` (640×480, 32 bpp, linear), `4F03h` and `4F01h` `4112h`, and
  draws at `PhysBasePtr`. With a wrong `PhysBasePtr` it clears physical
  memory and the machine resets.
- **XP in-box `nv3`** (`nv3.sys`/`nv3.dll` 3.43, NVIDIA's Windows 2000
  driver): the miniport reads the monitor's EDID through
  `VideoPortDDCMonitorHelper` on CR3E–3F and writes
  `HardwareInformation.ChipType`, `DacType`, `MemorySize` and `BiosString`,
  which DxDiag shows ("NV3", "Integrated RAMDAC", 4 MB). It reaches the CRTC
  and sequencer through BAR0's PRMCIO and PRMVIO aliases (`6013D4h`,
  `0C03C4h`): over a million SR6 unlock and CR index writes in a short
  session.
  GDI drawing goes by PIO into channel 0's user area at `800000h`, mostly
  long image-from-CPU runs (methods `400h`–`47Ch`). DirectDraw only: the
  display driver has no Direct3D callbacks and names an OpenGL ICD,
  `nv3oglnt.dll`, that XP does not ship.
- **NVIDIA 3.37 for Windows 9x** (`nv3disp.drv`, `nv3.vxd`, `nv3rm.vxd`,
  `nv3dd32.dll`, `nv3ogl.dll`): PIO into channel 0 as well. Methods for
  objects the hardware does not take raise PFIFO's cache error; the resource
  manager then handles them: `PMC_INTR_EN` off, `PFIFO_CACHES` and
  `CACHE1_PULL0` off, `PFIFO_INTR` cleared, `CACHE1_GET` stepped on, pulling
  and reassignment back on. A DxDiag Direct3D 7 test runs on class `17h`
  (about 300,000 methods for 10,700 triangles, 24 dwords each at
  `1000h`–`105Ch`); GDI uses classes `0Ch`, `1Ch`, `11h`, `15h`, `05h`,
  `02h`, `06h`, `10h` and `0Dh`, with notifies (`104h`) on `0Ch`. The INF
  writes no `INFO` values, so Win98's DxDiag shows Chip and DAC Type "n/a",
  as it does for NVIDIA's later Win9x drivers. `nv3rm.vxd` takes the bus
  type from strap bit 5 (1 PCI, 4 AGP). With an `NVAGP` aperture address in
  the registry and an AGP strap, it programs an Intel 440LX (`8086:7180`)
  itself, GART included, and writes `04000101h` (RQ 4, AGP on, 1x) to
  `MMIO 184Ch`. Without one it leaves the GART to Windows: Win98 SE's own
  440BX GART miniport (`PCIMP.PCI`) is enough, and DxDiag shows AGP texture
  acceleration "Enabled" with the PCI package on an AGP board. The AGP
  package only adds Intel's `VGARTD.VXD`; its binaries are the PCI
  package's. On AGP, Direct3D's pushbuffer and textures share one DMA
  object: flags `03010000h` (AGP, page table), limit about 4 MB, page
  table entries aperture pages from `E2000000h`; the pushbuffer is at its
  start, the textures from `400000h`.
- **NVIDIA 3.37 OpenGL ICD** (`nv3ogl.dll`, "RIVA 128/RIVA 128 ZX", "(AGP)"
  on the CT6730): draws through class `17h` alone. In a window of Quake
  III's `demo four`, 3,000,000 class `17h` methods carried 370,000 vertices
  drawing 123,000 triangles. Other classes (`0Ch`, `11h`, `1Ch`, `15h`, `07h`)
  draw the console and clears. It submits through the DMA pusher, not PIO:
  two pushbuffers at `0` and `41400h` of one DMA object, about 9.8 KB a kick,
  `CACHE1_DMA_TARGET` 2 on the PCI board and 3 (AGP memory) on the CT6730.
  Textures go straight into video memory: the CPU writes them through BAR1,
  in the layout class `17h` reads, and `TEXTURE_OFFSET` (`304h`) points at
  them.

## Model choices

- A machine reset returns every register to its power-on value, as on the
  other NV boards ([NV4 reference](nvidia-nv4.md)). Before, a warm restart
  from Win98 with 3.37 kept `PRAMDAC_GENERAL_CONTROL` at `00100100h`, and
  the boot logo came up garbled.
- A DATA read reaches the address at each byte, for both orders the BIOS
  reads in. A latch filled at `3D0h` gave the high half the previous
  address's (`PMC_BOOT_0`'s): `PhysBasePtr` read `30000h` on both boards,
  and XP's `vga.sys` cleared memory from there and reset the machine.
- CR1D–1E count 32 KB in planar modes too (`vga_bank_planar_32k`). The
  shared VGA core's 8 KB planar unit, NV4's, cut planar VBE modes off at
  64 KB a plane.
- The blank end compares six bits, seven with CR25 bit 4 set, from the
  character after the blank starts: an end equal to the start blanks 64 (or
  128) characters. The svga core compares from the first character, so the
  model moves such an end a cycle on. Ending where it started, modes `145h`
  and `146h` blanked nothing, shifted the picture right by 512 pixels and
  lost its last 64 columns. With CR25 bit 4 clear the end also compares
  seven bits when it then comes within the line. NVIDIA's drivers end the
  blank at the line's last character, over 64 characters on in their
  1600-wide modes ([NV4](nvidia-nv4.md#model-choices)).
- A line compare of `3FFh` never matches; any other value splits the screen
  as on a VGA. Matching at line 1024 repeated the top of 1600×1200 modes
  over their last 176 lines. No register is known to extend the line
  compare past bit 9.
- 2D pixels are gfx3d blits: colours at 10 bits a channel, dithered into
  15 bits with NV3's ordered dither, the ROP's result compared with the chroma
  key, and its high bit from `CTX_SWITCH` bit 9. Beta blends weigh at 5 bits.
  A Z point is a one-pixel blit that weighs at 4 bits at the destination's
  channel bits, with gfx3d's depth stage.
- Direct3D 5 triangles keep their vertices in PGRAPH's TLV and vertex
  registers. Their gfx3d state is translated again when `D3D0_CONFIG`,
  `D3D0_ALPHA`, the texture format, the fog colour, `DEBUG_3` or `CTX_SWITCH`
  change. The zeta and colour write conditions are approximated by a depth
  and an alpha test, NV3's source colour stage is gfx3d's `color_op`, and
  point sampling with ZOH_MS samples at a texel offset of 0, the other filters
  at 0.5. Texels stay in VRAM where the texture DMA object maps them in one
  run, else they are fetched through it.
- The RMA ports follow the SR06 lock (FFh while locked). Answering while
  locked, `3D0h` showed the signature after xf86-video-nv locked the chip
  on exit, the ELSA BIOS took its "unlocked" branch, CR3E stayed locked
  (reading 0), and Linux `vesa` started after `nv` spun in VBE `4F15h`.
  The ELSA BIOS's VBE `4F00h` also reported 2048 kB then: its memory size
  comes from `PFB_BOOT_0` read through RMA after the same unlock (`RAM_AMOUNT`
  0, 1 and 2–3 give 1, 2 and 4 MB).
- Pusher targets 0 and 1 (video memory) stop it with `DMA_PUSHER`; what
  the chip does with them is not known. A pusher that took only target 2
  stopped at once on the CT6730 with AGP on, and DxDiag's Direct3D test
  waited forever on a notifier.
- The CT6730's AGP status asks for a queue of 5 requests (RQ 4, what 3.37
  writes). 3.37 does not read strap bit 9; its own 440LX setup programs 1x.
  With strap bit 5 clear and no capability, 3.37 ran the board as PCI:
  DxDiag showed AGP texture acceleration "Not Available".
- A DDC monitor with the shared EDID answers on CR3E–3F, as on NV4 and
  later. Without one, CR3E read back what CR3F drove: VBE `4F15h` returned
  `014Fh` and XP named the monitor "Default Monitor".
- The cursor is 32×32 A1R5G5B5 in instance memory: a clear alpha bit XORs its
  colour, and its channels widen by repeating their top bits.
- `PFB_BOOT_0` keeps what is written to it, every bit; its reset value is
  the ELSA BIOS's for the RIVA 128 and `04h` for the 128ZX boards. Read-only,
  it kept the CT6730 at `04h`, which the drivers read as 8 MB SGRAM.
- Unknown PFB, PEXTDEV and PRAMDAC registers do not read back, and the PLL
  registers take every bit.
- Cases left undefined, where the model's output is not checked: pattern
  shape 3; beta blends into 8- or 16-bit index surfaces; one draw into
  surfaces of different sizes; blits between surface sizes; Z points on
  surfaces that are not 16-bit; a SIFM whose source overlaps what it draws
  (the model reads every texel first, as a DMA fetch would); M2MF and ITM
  copies whose source and destination overlap inside one copy piece.
- Kept as found: Direct3D 5 ignores exclude-mode clip rectangles and draws a
  triangle once for each include rectangle, so overlaps blend twice; ROP
  `AAh` with `DEBUG_0` bit 20 and `CTX_SWITCH` bit 14 clear writes nothing; a
  YUV SIFM into an 8-bit surface stores index 0.
- Switches: as in the [NV15 reference](nvidia-nv15.md#verify), with
  `NV3_TRACE` and `NV3_VRAM_DUMP` the old names of `NV4_TRACE` and
  `NV_VRAM_DUMP`. The trace logs each method PGRAPH takes with its class
  (`NV3 PGRAPH … class=17`), so a run shows which classes a driver uses. The boards' `gpu` option off draws 3D in software.

## Open hardware checks

- The DMA pusher's video memory targets.

## Verify

- `NV3.Card`, `NV3.Ramdac`, `NV3.Pfifo`, `NV3.Pgraph` and `NV3.D3D0`
  ([`vid_nv3_test.c`](../../tests/video/vid_nv3_test.c)) drive the board at
  register level, objects and channels set up as the NVIDIA-written
  xf86-video-nv `riva_hw.c` sets them up.
- `NV3.Vectors2D` and `NV3.VectorsD3D0`
  ([`vid_nv3_vectors_test.c`](../../tests/video/vid_nv3_vectors_test.c)) replay
  seeded random method streams of every class, recorded from an independent
  NV3 model. The 816 2D vectors must match exactly: video and system memory,
  wakeups, interrupts and PGRAPH registers. The 48 Direct3D 5 vectors' 32×32
  targets must be within a mean of 0.5 per channel and 0.5% of pixels more
  than 8 off; they match exactly.
- `tests/video/nv3_win98_{desktop,direct3d,nfs3,splash}_smoke.py` boot
  Windows 98 with NVIDIA's drivers.

## Sources

- envytools: PSTRAPS (NV3 strap bits).
- The Retro Web: Creative Graphics Blaster RIVA 128ZX (CT6730), 8 MB SDRAM,
  AGP 2x.
- envytools: `nvhw/pgraph.c` (draw-time checks), `hwtest/pgraph_class_d3d0.cc`
  and `nvhw/pgraph_d3d_nv3.c` (Direct3D 5 methods and float conversions).
- xf86-video-nv `riva_hw.c`: initialisation and object setup.
- NVIDIA's Windows 98 drivers, which settle disagreements.
