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

- [`vid_nv3_prm.c`](../../src/video/nvidia/vid_nv3_prm.c): PRM, the real-mode
  access window and PRMFB. PME is the PMEDIA block every chip shares
  ([`vid_nv_pmedia.c`](../../src/video/nvidia/vid_nv_pmedia.c)).
- [`vid_nv3_pfifo.c`](../../src/video/nvidia/vid_nv3_pfifo.c): CACHE0 and CACHE1
  with Gray-code pointers (32 entries, 64 on the RIVA 128ZX, of which 31
  take methods on both), RAMHT, RAMFC and the DMA pusher. The RAMRO ring is
  shared with NV4 to NV15
  ([`vid_nv_runout.c`](../../src/video/nvidia/vid_nv_runout.c)).
- [`vid_nv3_pgraph.c`](../../src/video/nvidia/vid_nv3_pgraph.c): the register
  file and its masks, context switching, traps, notifiers through NV3 DMA
  objects, and work that takes guest time: a pixel per core clock and the
  memory traffic at the memory clock less scanout, overlapping. The core runs
  from MPLL (`core_from_mpll`), the only core PLL the BIOSes program: ELSA's
  writes `1C40Eh` (100.2 MHz), Creative's CT6730 `1920Bh` (95.0 MHz). Before,
  a fixed 100 MHz put the CT6730's 3DMark2000 fill rate (99.2 MTexels/s)
  above its clock.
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

nvreg's `greg-nv3-rma-*` cases (Linux, no driver bound) check SIG, the SR06
lock, DATA in both byte orders, CR38 bit 0, DATA_PARTIAL and DATA_INC (ADDR
steps 4 a dword) on PGRAPH's pattern bitmaps (`400610h`; the RIVA 128 has no
PRAMIN at `700000h`). Where an ADDR of 16 MB and up goes has no source; the
model takes BAR1 and `greg-nv3-rma-bar1` logs it. `greg-nv3-prmfb` checks
PRMFB (`A0000h`) against the legacy window, `greg-nv3-bar0-lanes` byte and
word writes to `1084h`.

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
Each Direct3D kick writes `DMA_TARGET`, `PAGE_TABLE`, `TLB_TAG`
`FFFFFFFFh`, `TLB_PTE`, `COUNT`, `GET` and `DMA_STATE` 0, then `CONTROL`
1; the end of the count raises `INTR` bit 12, which the RM clears
(3DMark2000 on `nv3_pci`, 3562 kicks, `drv-nv3-d3d-pusher`).

## AGP

Strap bit 5 picks the host bus: 0 PCI, 1 AGP; on the RIVA 128ZX bit 9 adds
AGP 2x, and bit 3 picks PCI ID `0019h` and a power management capability
(envytools). The CT6730 is a RIVA 128ZX (`PMC_BOOT_0` revision `20h`) with
8 MB of SDRAM on AGP (BIOS sign-on "Graphics Blaster RIVA 128ZX (AGP)",
V1.72.3D); 2x per The Retro Web and strap bit 9 (envytools) only. Its BIOS's
PCI data names `0018h`: bit 3 clear, straps `272h`. It has an AGP 1.0
capability at `44h` (the PCI boards have no capability list): `AGP_STATUS`
`04000003h` (1x and 2x, no SBA or fast writes; the model's value, not read
from a card), `AGP_COMMAND` at `4Ch`, mirrored at `MMIO 184Ch`, taking a
rate, AGP enable and `RQ_DEPTH`.

## Video overlay

The registers and the protocol between driver and engine are the TNT's
([NV4](nvidia-nv4.md#video-overlay)): traced from a YUY2 overlay of
NVIDIA's 3.37 for Windows 98 and of XP's `nv3`, which write the same
registers in the same order for a buffer 640 bytes wide. The model showed
the color key instead until it took NV4's overlay for NV3 too.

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
  `nv3oglnt.dll`, that XP does not ship. 3DMark2000 stops at "requires a
  DirectX 7 compatible 3D-accelerator", and the DMA pusher never kicks
  (no `DMA_STATE` write). Its first gamma ramp sets
  `GENERAL_CONTROL` bits 5:4, which show it: the display driver's ramp
  entry sends IOCTL `232050h`, which the miniport answers by ORing `30h`
  into `680600h` ([DAC ports and palette](nvidia-nv15-display.md#dac-ports-and-palette)).
  DirectDraw reports an overlay (stretched, one visible, seven FOURCCs)
  and programs it in `nv4_pvideo`'s order: `680244h` bit 8, the buffer's
  start and pitch, the window, the steps and key, bits 4 and 0 (read,
  changed and written back), `680228h` toggled.
  `DdLock` waits for PGRAPH (a notify on class `0Ch`: `104h` = 0, then
  `3FCh`, spinning on the notifier) only for a primary or video-memory
  surface locked without `DDLOCK_READONLY`, never for a texture.
  A read-only lock reads what PGRAPH has drawn so far: right after a GDI
  repaint, the background, with the later fills still in CACHE1.
  `UpdateOverlay` waits the same way first. Method: `nv3_disp.dll`
  decompile (`DdLock`, `UpdateOverlay`), and gsys-ovl step 7 read back
  `0000FFh` with a read-only lock and the teal with a plain one.
  Its resource manager can stop XP when a client is freed: bug check
  `BAD_POOL_CALLER` (C2h) type 7. A context DMA lists the objects bound
  to it by handle; the list elements are slots of one 16-slot table
  (`osAllocDmaListElement`), but `dmaDelete` frees any element still
  listed with `osFreeMem`, handing a table slot to `ExFreePoolWithTag`.
  Image to memory (class `25h`) drops its element only while its
  channel's context is loaded (`grDeleteImageMem`), so freeing a second
  channel after the first sent the last methods leaves it. `fifoFree`
  zeroes each object's handle before destroying it, and a later
  destroy's unbind (by handle) takes the first element whose object
  reads 0: the freed ITM's too, unless the pool has already written its
  free-list link there. So the stop comes and goes. The free path reads
  no register, and on a board too the RM loads the context of the
  channel that sent the last methods (PGRAPH's context switch
  interrupt): the driver's own bug (NT4's `nv3_mini` has the same
  `dmaDelete`). Method: decompiles of `nv3.sys` and NT4's
  `nv3_mini` (whose names these are), and an emulator watch on the slots
  and the objects' first dwords over nvclass's two-channel cases: 4 runs
  kept the 0 and went on; in 1 the pool wrote the link, and its crash
  dump frees the slot the second channel's ITM held. nvclass syncs its
  second channel before freeing it, which loads that context.
- **NVIDIA 3.37 for Windows 9x** (`nv3disp.drv`, `nv3.vxd`, `nv3rm.vxd`,
  `nv3dd32.dll`, `nv3ogl.dll`): PIO into channel 0 as well. Methods for
  objects the hardware does not take raise PFIFO's cache error; the resource
  manager then handles them: `PMC_INTR_EN` off, `PFIFO_CACHES` and
  `CACHE1_PULL0` off, `PFIFO_INTR` cleared, `CACHE1_GET` stepped on, pulling
  and reassignment back on. A DxDiag Direct3D 7 test runs on class `17h`
  (about 300,000 methods for 10,700 triangles, 24 dwords each at
  `1000h`–`105Ch`); GDI uses classes `0Ch`, `1Ch`, `11h`, `15h`, `05h`,
  `02h`, `06h`, `10h` and `0Dh`, with notifies (`104h`) on `0Ch`. It draws
  GDI's polylines on LIN (class `0Ah`) as a LINE pair (`400h`, `404h`) and
  then the other points at `500h` on, wrapping there after 16, or `600h`
  and `604h` (`608h` and `60Ch`) with a colour each. At 16 and 32
  bpp `SetDeviceGammaRamp` loads the ramp into the palette, but
  `GENERAL_CONTROL` stays `00100100h`: `nv3rm.vxd` sets bit 4 only at 8 bpp
  and in VGA modes and never bit 5, so the ramp does not show (gsys-mode
  m53 and m54: the greys keep their levels; `nv3rm.vxd` decompile). The INF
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
  start, the textures from `400000h`. On `nv3_pci` Direct3D's textures are in
  a PCI object (flags `02010080h`, limit `48B65Fh`) and in video
  memory (limit `3E8000h`).
  Its Direct3D (`nv3dd32.dll`) builds two pushbuffers of 256 KB in PCI
  memory on a PCI board (and on the CT6730 with AGP off, inferred from its
  frames). Each kick starts with 15 words that bind class `1Ch` and `05h`,
  `1Ch` on subchannel 7. The vertex loops (`b00d4bf9`, `b00d507a`,
  `b00d424b`) kick a full buffer in the middle of a primitive and go on with
  vertices without binding class `17h` again: those vertices run as methods
  `1000h`–`101Ch` of class `1Ch`, raise PGRAPH's interrupt and draw nothing
  until the next draw sends its state. 3DMark2000's Helicopter High shows it
  as dark terrain tiles: the second pass of 3 to 7 runs a frame is lost.
  Traced on `nv3_pci` (60 of 60 full buffers, 0 of 920 others; every word
  kicked reached PGRAPH; the RM reads 961 such traps in Helicopter's first
  21 s, `drv-nv3-d3d-midprim`). The driver's own code; a real board running it
  would do the same (inferred).
  Its texture filter is CONFIG's interpolator, from the larger of the
  minify and magnify filters (`sub_B00C2120`, and at each draw
  `sub_B00C3210`). Bilinear sends FOH and moves u and v back by
  `TEXADDRADJ` over the texture's size (default 0.4375 texel,
  `sub_B00D1B50`, `sub_B00CD820`) unless `FOHMODE` is set. Point sampling
  sends ZOH_MS unmoved. `ZOHMODE` (default 1, ZOH) replaces it when no
  texture is bound, when the registry sets it, and for a colour-keyed
  texture of 128 texels or more; a keyed texture is always point sampled.
- **Resource manager on errors** (3.37's `nv3rm.vxd`, 3.43's `nv3.sys`;
  read in NT4's `nv3_mini`, the same code with names; nvclass `trap` and
  `err` cases on both):
  - Once an object's patch is built its methods go to PGRAPH, which traps
    those its hardware class lacks (`INTR` bit 0). `grService` hands
    200h–308h to the class's software method only where its switch lists
    them (classes 01h–05h: 200h; 06h, 0Ch, 0Eh, 12h, 14h: 200h, 300h,
    304h) and error-notifies the rest with `0800010Ah`. So 300h on a built
    image solid (17h, hardware 03h, which has no 300h) leaves its format
    X8R8G8B8 (`17-format-after-patch`), and class 38h's ImageIn at
    500h–514h draws nothing on a built 0Eh, which takes 4:2:0 at 400h–414h
    (`38-sifm-yuv420`). On a built image to memory (25h, hardware 14h)
    neither 300h nor a new input (200h) reaches the context:
    `mthdSetImageInput` invalidates the old patchcord's source, the
    surface, so an X1R5G5B5 patch from an X8R8G8B8 surface keeps failing
    the format check (`25-trap-format`).
  - It resends a method that rebuilds a patch through CACHE0 on the
    subchannel it last recorded for the object (`grForceContext`).
    `fifoUpdateContext` records the last subchannel whose context names the
    object, and its table keeps freed objects, so this can be a subchannel
    the client never used. The client's next method switches back, PGRAPH
    resets its volatile state, and the colour is missing (`INTR` bit 16)
    until the client binds the object again (`mthdSetObject` records its
    subchannel). The RM's own code: a board does the same. A new object
    that gets a freed object's instance inherits its subchannels: after
    nvclass's `err` suite, 3.37 resent `1E-notify-trapped-300`'s colour on
    subchannel 6 while the case used 1.
  - A rectangle never patched to a surface fails `grValidateRender` on its
    colour: the RM error-notifies `0C000117h`, and the notify asked for
    before the patch is never completed (`1E-notify-unwired`).
- **Freed surfaces in patches** (3.37's `nv3rm.vxd`; nvclass's NV3 run on
  Windows 98, `NV4_TRACE` and guest memory dumped at the bind and at the
  reset): an object joins a patch of its channel that shares an input with
  it and differs in none, and fills the patch's empty surface slots. Those
  slots stay when the object goes. Freeing a surface (`3Eh`) clears it only
  from the channel's current patch, and only from the slot of its own
  index; a surface patched into an input (`204h`) sits in another slot. So
  a patch that outlives a surface keeps a pointer to freed memory. Once
  the memory was reused, the RM's next unload of that patch (for a `3Eh`'s
  `300h`) took the object there, with a channel word of `10040001h`, and
  Windows restarted. In nvclass the patch was the sync rectangle's, joined
  by `1F-trap-input`'s blit, whose second source (`4E1001E8h`, index 2)
  sat in slot 3; Windows restarted 175 cases on, at
  `37-trap-output-format`. RM code, so a board does the same; nvclass now
  frees surfaces after every other object and its sync rectangle.
- **Clip state loaded from no record** (3.37's `nv3rm.vxd` `C0035143h`,
  3.43's `nv3_mini` `20A6Bh`; nvclass NV3 runs with `NV4_TRACE` and guest
  memory dumped in the second channel): the RMs do not load a channel's
  canvas and clip rectangles from what was unloaded, but from its current
  patch: `400550h`/`554h` from the record at patch `+28h` (or `+24h`),
  `400558h`/`55Ch`, `4006A0h` (`CLIPRECT_CTRL`) and `400690h`-`69Ch` from
  the record at `+24h`, which neither checks for none. An image to memory
  joined to its channel's drawn sync rectangle has that record; made while
  the channel's sync objects were new and not yet drawn, its patch has only
  `+28h`. 3.37 then reads the real-mode vector table at linear 0:
  `05700028h`, `F000EF6Fh` (vectors 9, 0Ah) for the destination canvas,
  `F000EF6Fh` (vector 0Ch) for `CLIPRECT_CTRL`, vectors 3Eh-41h for the
  rectangles. Bit 8 of that `CLIPRECT_CTRL` raises `INTR` bit 24 on the
  store's `314h` and the store is not done (envytools hwtest
  `MthdIxmOffset`); the RM clears the bit and goes on. 3.43 faults on the
  read: its switch wrote `400550h` = 0 and `554h` = `3FFF07FFh` from `+28h`
  and XP restarted before `400558h`. RM code, so a board does the same. New
  sync objects drawn in the other channel between a channel's two stores
  change nothing (`25-itm-two-channels-new-sync` passes on both).
- **Large modes and the full-screen DOS box** (3.37 and 3.43, `gsys-desk`):
  both list 1600x1200 at 16 bpp and set `CR2D` bit 0 for it (horizontal
  total past 255 characters). Giving the screen to a full-screen DOS box,
  they lock the extended registers (`SR06` `99h`); the video BIOS's VBE
  unlocks them (`57h`) and pans mode `101h` over a 1024-pixel line
  (`CR13` `80h`, start `CR0C`/`CR0D` `0200h`, `AR13` `06h`). Back on the
  desktop, the driver locks them again and restores its mode.
- **NVIDIA 3.37 OpenGL ICD** (`nv3ogl.dll`, "RIVA 128/RIVA 128 ZX", "(AGP)"
  on the CT6730): draws through class `17h` alone. In a window of Quake
  III's `demo four`, 3,000,000 class `17h` methods carried 370,000 vertices
  drawing 123,000 triangles. Other classes (`0Ch`, `11h`, `1Ch`, `15h`, `07h`)
  draw the console and clears. It submits through the DMA pusher, not PIO:
  two pushbuffers at `0` and `41400h` of one DMA object, about 9.8 KB a kick,
  `CACHE1_DMA_TARGET` 2 on the PCI board and 3 (AGP memory) on the CT6730.
  Textures go straight into video memory: the CPU writes them through BAR1
  (trace: BAR1 writes, no upload class); that the layout is the one class
  `17h` reads follows from Quake III's correct frames. `TEXTURE_OFFSET`
  (`304h`) points at them.
- **Classes the RMs create** (3.37 and 3.43): the RM's class table runs
  `01h`-`51h`, one create function each (the NT4 `nv3_mini`'s symbols name
  them; 3.43's table has the same `nopCreate` entries, and 3.37 refuses the
  same classes). `nopCreate` fails, so `01h`, `07h`-`09h`, `14h`, `20h`,
  `23h`, `24h`, `26h`-`30h`, `32h`, `34h`, `35h`, `3Ah`-`3Ch` and `4Ch` are
  refused with 5. `0Bh` (`grCreateVideoSink`) and `0Fh`
  (`grCreateImageToVideo`) check the object's name against the video
  device's (`osValidateVideoSink`, `osValidateImageVideo`) and refuse an
  unnamed one with 5. `4Eh` (`class04ECreate`, 5) needs the media port
  device that the RM looks for on I2C (`24h`-`25h`) at start-up, which the
  boards lack. Classes past `51h` get 4. The nvclass `rm` census matches on
  both RMs.
- **Events**: 3.37 allocates a Win32 event (class `79h`) on an object with
  its call 10 and sets it when a notify completes. 3.43 has no such call: its
  ioctl dispatch takes RM functions 0-8 and `0Bh`-`0Fh` (`nv3_mini`
  decompile; the NT4 one takes 0-8 and `0Ch`-`0Fh`), so the nvclass
  `1E-notify-event` case runs there without the event.

## Model choices

- Host accesses to video memory are priced by the board's bus (86Box's video timings): the PCI RIVA 128 and
  RIVA 128ZX in PCI clocks, Creative's AGP CT6730 in AGP clocks (`VIDEO_AGP`, as 86Box's other AGP cards), chosen
  by the AGP capability (`pci_agp_version`). The CT6730 was priced in PCI clocks before, twice as long.
- BAR0 and BAR1 accesses wait for the bus too: once an access, at the timing of its size. Before, only the `A0000h`
  window waited, and BAR0 and BAR1 cost the CPU nothing. BAR1 gives word and dword accesses handlers of their own,
  so each is one bus access, not its bytes. The mappings' handlers wait; replays call the ones below them. Guest
  timing changed with it on every board.
- The DMA pusher takes the words it is started on (`DMA_COUNT` bytes) once the bus has carried them: at the PCI
  clock on the RIVA 128 and 128ZX, at the AGP clock and the rate `AGP_COMMAND` enables on the CT6730
  ([bus](nvidia-nv15-bus.md#model-choices)). It looks GET up in its page table first, so a missing page faults at
  once. Before, it took every word as it was started.
- PGRAPH's M2MF copies, image-to-memory writes, scaled images (`SIFM`) and notifiers in system memory take the same
  bus, after the pusher's; a scaled image its texels' window, as one transfer. Before, they took no bus time. A D3D0
  texture there takes a texel a pixel of each triangle, its bytes at most, as NV4's DMA textures; before, none.
- PGRAPH's work takes a pixel a core clock, and the core runs from MPLL
  (`core_from_mpll`): the BIOSes program no other core PLL (ELSA `1C40Eh`,
  100.2 MHz; Creative's CT6730 `1920Bh`, 95.0 MHz). Before, a fixed
  100 MHz drew the CT6730 above its clock. The oracle vectors' state
  digests (their wakeup times) were regenerated for it; their drawing
  digests did not change.

- PBUS `1080h`–`10FFh` keep what is written, as on the later chips
  ([bus](nvidia-nv15-bus.md)). nv3rm 3.37 (Win9x) clears `1084h` bits 4:3
  by read-modify-write, and it and NT4's `nv3_mini` write the
  `PBUSOverride` registry value to `1084h`. Before, the block read 0 on
  the RIVA 128 and dropped writes.
- A machine reset returns every register to its power-on value, as on the
  other NV boards ([NV4 reference](nvidia-nv4.md)). The rig tests check the
  reset itself; no difference showed in Win98's frames with 3.37 between
  builds with and without it.
- A DATA read reaches the address at each byte, for both orders the BIOS
  reads in. A latch filled at `3D0h` gave the high half the previous
  address's (`PMC_BOOT_0`'s): `PhysBasePtr` read `30000h` on both boards,
  and XP's `vga.sys` cleared memory from there and reset the machine.
- Extended scanout starts (`AR13` >> 1) & 3 bytes past the start address,
  where `SetStartAddress` of rivafb (Linux 2.4.18) and xf86-video-nv 2.1.17
  puts the start's low two bits (`(start & 3) << 1`), and draws no pel panning
  ([display chapter](nvidia-nv15-display.md)). Without it, the 16 bpp
  desktop under Utah-GLX's server sat one pixel right.
- CR1D–1E count 32 KB in planar modes too (`vga_bank_planar_32k`). The
  shared VGA core's 8 KB planar unit, NV4's, cut planar VBE modes off at
  64 KB a plane.
- The blank end compares six bits, seven with CR25 bit 4 set, from the
  character after the blank starts: an end equal to the start blanks 64 (or
  128) characters. The svga core compares from the first character, so the
  model moves such an end a cycle on. Ending where it started, modes `145h`
  and `146h` blanked nothing, shifted the picture right by 512 pixels and
  lost its last 64 columns. With CR25 bit 4 clear the end also compares
  seven bits when it then comes within the line, a rule that fits the
  drivers' and BIOSes' values, not documented hardware. NVIDIA's drivers end the
  blank at the line's last character, over 64 characters on in their
  1600-wide modes ([NV4](nvidia-nv4.md#model-choices)).
- CACHE1 takes 31 methods on both chips (`fifo_cache1_free`), and USER FREE
  counts down from `7Ch`, for PIO and for the DMA pusher. NVIDIA's 3.37
  (`nv3disp.drv` `61CDh`, `nv3dd32.dll`: `cmp bx,7Ch`, `jl`) and XP's
  `nv3.dll` (`114CDh`: `cmp cx,7Ch`, `jnc`) wait for idle until FREE reads
  `7Ch` or more, on every revision: the count of an empty 32-entry cache,
  which is what the RIVA 128 (PCI board) reads. On the RIVA 128ZX the
  resource manager of the same 3.37 reads CACHE1 as 64 entries: for
  `PMC_BOOT_0` revision `20h` it steps GET through a 7-bit Gray code
  (`nv3rm.vxd` `2AE54h`) and takes entry (GET & `1Fh`) | ((GET ^ GET >> 1)
  & `20h`) at `3400h` (`2D3BAh`), and for other revisions a 5-bit pointer at
  `3300h`. envytools' hwtest has the 64 entries too. So the ZX keeps its
  registers and pointers, and only the count is 32's: whether the real FREE
  stops at `7Ch` is inferred from the drivers. Counting 63, FREE read `FCh`
  when empty, the wait passed with 32 methods queued, and fills still queued
  drew over what the CPU then wrote to device bitmaps: Explorer's web-view
  pane lost rows on `nv3_ct6730`, not on `nv3_pci`.
- Line and triangle vertices follow envytools' hwtest (`MthdVtxXy`,
  `MthdVtxX32`, `MthdVtxY32`) and nvhw (`pgraph_bump_vtxid`,
  `pgraph_prep_draw`): a vertex takes the slot the vertex index
  (`XY_MISC_0` bits 31:28) names, its Y steps the index (0, 1 for lines; 0
  to 2 for triangles), a first vertex (LINE, LINE32 or TRIANGLE's first)
  clears it and `VALID` bits 15:0 and sets bit 21. Each vertex sets its
  slot's held bits (`VALID` 4–6, 12–14); a polyline or mesh vertex draws from
  the other slots only with bit 21 and them held (`213030h`, `217070h`), and
  then clears the next slot's held bits; a missing bit raises `INTR` bit 16
  and nothing draws. So a polyline goes on from a pair's end (3.37's
  polylines, traced) and needs a pair before it; a mesh goes on from a
  TRIANGLE. Both are channel state the RM saves (`1C-polyline-two-channels`).
  Before, a vertex count and a pair-end flag sat outside the registers, one
  set for all channels, and a polyline or mesh after a bind started afresh.
  82 line, LIN and triangle vectors hold this core's drawing since.
- A line compare of `3FFh` never matches; any other value splits the screen
  as on a VGA. Matching at line 1024 repeated the top of 1600×1200 modes
  over their last 176 lines. No register is known to extend the line
  compare past bit 9.
- 2D pixels are gfx3d blits: colours at 10 bits a channel, dithered into
  15 bits with NV3's ordered dither, the ROP's result compared with the chroma
  key, and its high bit from `CTX_SWITCH` bit 9. The RMs build a 2D
  object's context from its patch, colour format and monochrome format and
  never set bit 9, so 3.37 and 3.43 draws clear the high bit
  (`1E-high-bit-*`). Beta blends weigh at 5 bits.
  A Z point is a one-pixel blit that weighs at 4 bits at the destination's
  channel bits, with gfx3d's depth stage.
- Notifies: a method after `104h` writes the object's record (time, status
  0) as it completes; with style 1 it also raises `INTR` bit 28 and leaves
  `NOTIFY`'s instance and style (bits 23:20) for `grService`, which reads
  them and calls `notifyMethodComplete` (9x signals style 1 only). A method
  that traps spends the notify: the next method taken drops it unless the
  handler writes `NOTIFY` again, as `grForceContext` does before a CACHE0
  resend. A draw its checks refuse (`INTR` bits 12, 16, 20, 24) leaves the
  notify pending too: on bit 16 `grService` reads `NOTIFY` bit 16 and
  error-notifies the client itself (`06010113h`). Before, the refused draw
  completed the notify, the RM found none pending, and the client read a
  record with status 0 (`1E-missing-color`); four 2D vectors held that
  record and were regenerated. M2MF's buffer notify (`328h` bit 0, style
  at `401820h`) raises `DMA_INTR` bit 16 and holds PGRAPH until `401200h`
  bit 0 is written, which `grDmaService` (PMC bit 13) does after writing
  the record. A notifier
  without a DMA object raises `DMA_INTR` bit 0 (envytools' INSTANCE).
  NVIDIA's display drivers send style 0, poll the record and write 0 to
  `328h`, so only other NV interface clients raise these. Read from 3.37's
  `nv3rm.vxd` and NT4's `nv3_mini` (the same code; NT4 has the names).
  Before, the style was cleared with the pending bit, a trapped notify wrote
  a second record at the next draw, and the buffer notify raised `INTR`
  bit 28.
- `CACHE_ERROR` (`2080h`), which no write reaches, shows the pullers whose
  `PULL0` holds an error: CACHE0 in bit 0, CACHE1 in bit 4. Each clears when
  the handler writes that `PULL0` again: `fifoService` writes `CACHE1_PULL0`
  1 after a software method, a CACHE0 resend (`fifoResend`, `fbSendCache0`)
  ends with `CACHE0_PULL0` 0. `mcService` loops while bit 0 is set, and the
  resource manager's resends never raise it (their contexts have the engine
  bit). Before, both bits stayed set from the first error; the inference is
  that a register no write reaches follows live state.
- SIFM (`0Eh`) and ITM (`14h`) keep their parameters in PGRAPH's registers,
  where envytools' hwtest finds them: SIFM's output in `VTX_X[0]`, `VTX_X[1]`
  (far X), `VTX_Y[4]` and `VTX_Y[1]` (height), its steps in `MISC32_0` and
  `VTX_Y[3]`, its source size in `MISC24_1` (11 bits each), pitch in
  `DMA_PITCH`, plane offsets in the DMA offsets and point in `MISC32_1`;
  ITM's point in vertex 0, its size in vertex 3 and `MISC24_0`, its far
  corner in vertex 2 and its pitch in `DMA_PITCH`. The
  resource manager's channel switch (`grUnloadCurrentChannelContext`,
  `grLoadChannelContext`) saves and restores them, so they outlive another
  channel's; other classes of the same channel overwrite them, as on the
  chip: a rectangle moves vertices 0 and 1, so SIFM's output and ITM's
  point, not ITM's size. ITM stores a block of vertex 3's size (hwtest does
  not run ITM's store; the size register is the model's choice). Before,
  they sat outside the registers, one set for all channels, and then ITM's
  size sat in vertex 1. The vectors' state digests were regenerated; their
  drawing did not change.
- An image in flight (IFC `11h`, bitmap `12h`, SIFC `15h`, GDI types C–E)
  streams in through the same registers, as envytools' hwtest finds the
  methods put it (`MthdIfcSize`, `MthdSifcXy`, `MthdSifcDiff`): the point
  in vertex 4 (SIFC's 12.4 point shifted to 12.20), the size drawn in
  vertex 5 (SIFC's steps), the size sent in vertex 3 (width, minus the
  height) with the height in `VTX_Y[7]` and the width in `MISC24_0`.
  hwtest does not run the data methods (nvhw: "this steps the IFC
  machine"), so the cursor's place is the model's: vertex 6, its row
  `FFFFFFFFh` when idle. A stretched image draws each word's pixels as they
  come. So an image split between two channels by the resource manager's
  switch draws whole (`21-ifc-two-channels`). Before, the stream sat
  outside the registers, one copy for all channels, and SIFC held its image
  until the last pixel. The vectors' state digests were regenerated again;
  their drawing did not change.
- The bitmap colour 0 (`12h` `308h`, GDI `13ECh`) is kept only as
  `BITMAP_COLOR_0`, A1R10G10B10 of the colour in the object's format
  (envytools' `MthdBitmapColor0`, `pgraph_to_a1r10g10b10`), and drawn from
  it: its alpha one bit, which the object switch's reset clears; into Y8 and
  Y16 surfaces it gives what the pattern and chroma registers give. So it
  is channel state too (`4B-gdi-e-two-channels`, `22-bitmap-two-channels`).
  Before, the colour as written sat outside the registers; a Y16 colour 0
  drew its own 16 bits (one bitmap vector changed).
- Direct3D 5 triangles keep their vertices in PGRAPH's TLV and vertex
  registers. Their gfx3d state is translated again when `D3D0_CONFIG`,
  `D3D0_ALPHA`, the texture format, the fog colour, `DEBUG_3` or `CTX_SWITCH`
  change. The zeta and colour write conditions are approximated by a depth
  and an alpha test, and NV3's source colour stage is gfx3d's `color_op`.
  Texels stay in VRAM where the texture DMA object maps them in one
  run, else they are fetched through it.
- `D3D0_CONFIG`'s interpolator (bits 1:0) sets the filter and the texel
  grid. ZOH_MS (0) samples the nearest texel on Direct3D's grid, texel i
  centred at u × size = i + 0.5 (gfx3d texel offset 0). ZOH (1, nearest) and
  FOH (2, bilinear) centre texel i at i, half a texel on (offset 0.5).
  - Names: NVIDIA's NV4 reference, for its copy of this register
    (`CONTROL_OUT_INTERPOLATOR`: ZOH_MS 0, ZOH 1, FOH 2); rnndb lists
    ZOH_CORNER, ZOH_CENTER, FOH_CENTER in that order, values unwritten.
  - Grids: the TNT's `48h`, which runs NV3's class, turns 0 into ORIGIN
    CORNER and 1 and 2 into origin 0 (envytools `pgraph_class_d3d56.cc`);
    NV10's sets its ZOH corner bit for 0 alone
    (`pgraph_class_emu_d3d56.cc`). NVIDIA's NV4 reference keeps one bit an
    origin, CENTER 0 and CORNER 1.
  - 3.37 agrees: it sends ZOH_MS for point sampling unmoved, and FOH with
    the coordinates 7/16 texel back ([Driver behaviour](#driver-behaviour)).
  - Before, ZOH_MS and ZOH were the other way round, by rnndb's list order
    read with CORNER as half a texel on. `48-origin-*` compare the three.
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
- The model's AGP status gives RQ 4, after the RQ 3.37's 440LX setup writes
  to `AGP_COMMAND`; no card's status was read. 3.37 does not read strap bit
  9; its own 440LX setup programs 1x.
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
- PFB registers without behaviour of their own keep what is written:
  DEBUG_0 and the unknown `100044h` and `100100h` of envytools' nv3_pfb.xml,
  `1000C0h` GREEN_0 (memory power saving: the NT4 miniport's `stateFb`
  writes 1 on load and unload) and `100300h` RTL (arbitration: the miniport
  writes the registry's RTLOverride, else `0` or `00101100h`, and
  `UpdateArbitrationSettings` sets bits 24 and 28 from its calculation). The
  XP and Windows 98 drivers write `0` and `1`, and `0`, to them (traced,
  nvdisp gsys); neither changes what the model draws. Unknown PEXTDEV and
  PRAMDAC registers do not read back, and the PLL registers take every bit.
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
- The plane mask masks nothing. 3.37's resource manager takes class `04h`'s
  `304h` itself, writes `PLANE` (`400628h`: `7FC003FCh` for `00FF00FFh`,
  traced) and saves it with a channel.
  envytools has `PLANE` on NV1 only, and its hwtest runs NV3's ROP with
  `CTX_SWITCH` bit 14 random and expects every plane written
  (`nv03_pgraph_rop`); bit 14 only matters to ROP `AAh` above. So the
  `16-plane` class cases expect every plane written.
- Switches: as in the [NV15 reference](nvidia-nv15.md#verify), with
  `NV3_TRACE` and `NV3_VRAM_DUMP` the old names of `NV4_TRACE` and
  `NV_VRAM_DUMP`. The trace logs each method PGRAPH takes with its class
  (`NV3 PGRAPH … class=17`), so a run shows which classes a driver uses. The boards' `gpu` option off draws 3D in software.

## Open hardware checks

- The DMA pusher's video memory targets.
- Whether a BAR0 read of PRMCIO outside `3B0h`-`3DFh` resets the attribute
  flip-flop. The model ignores it; X's `nv` reads `60100Ah` for Input
  Status 1 once, and the console then keeps AR00 `20h`
  ([Linux drivers](nvidia-linux-drivers.md#riva-128-console-background-after-x-ar00--20h)).
- The texel grids of CONFIG's interpolators come from names, the TNT's
  translation and 3.37, not from a board. Why 3.37 moves bilinear
  coordinates 7/16 texel rather than 1/2, and why it takes ZOH for keyed
  textures of 128 texels or more, is not known.
- PGRAPH class 1Dh: `grService` hands its 300h–308h to software beside
  M2MF's 0Dh, but no RM class creates one (nv3_mini's class tables),
  envytools' hwtest runs no NV3 class 1Dh and rnndb names none. Not modelled.
- Blend ops 1Bh and 1Ch: `grValidateBlend` sets them when a pattern is the
  blend's first or second input. envytools blends the source with the
  pattern by beta on NV1 (`nv01_pgraph_solid_pixel`); its NV3 ROP
  (`nv03_pgraph_rop`) takes only 19h, 1Ah and 1Dh, and hwtest runs no other.
  The model draws 1Bh and 1Ch as 1Dh. 3.37 and 3.43 build both into the
  context (`11-blend-pattern-*`, pixels logged); no driver patches a pattern
  into a blend.
- SIFC steps of 0 or below: envytools has no rule; `36-sifc-steps` logs
  what is drawn and compares only the image below.
- IFC Y16 sources: the RM clears 300h bit 24 (`mthdSetColorFormat` masks
  `FEEFFFFFh`) and envytools reads format 4 as A16Y16, but nothing says how
  many pixels a data word holds; YUV 4:2:2 sources (formats 5, 6) have no
  decoding source. `21-ifc-cf-y16` and `-yuv422` log their pixels.
- Clip rectangles (`400690h`–`4006A0h`): no driver programs them. 3.37 and
  3.43 write them only as context loads, `CLIPRECT_CTRL` 0 and full-screen
  rectangles (traced), but for 3.37's load from no record (above), whose
  bit 8 raises `INTR` bit 24 as envytools' hwtest has it. 3.43 has no
  clip-list code. 3.37 has it (PM API `3F5h`), reached only through
  NV3SYS.DLL's 16-bit `NVSYSSETCANVAS*`, which no 3.37 component calls.
  Exclude mode stays unchecked.
- PRM (`4000h`–`4FFFh`): envytools lists it as `UNK004000` ("???"), and
  nv3_mini reaches none of it (none of the 250 register offsets in its
  decompile). Kept as written (`greg-nv3-prm`).
- PME (`200000h`–`200FFFh`, classes 4Dh–4Fh): the RM's `class04D*`,
  `class04E*`, `class04F*` and `mpService` are the only source; no engine
  is modelled, only its words and `INTR`/`INTR_EN`. Both RMs grant 4Dh and
  4Fh and refuse 4Eh (status 5). 4Fh's Write (`300h`–`308h`) stores at
  `200E00h` + 4 × index, a byte a word for sizes 2–4 and the whole word for
  size 1; Read (`30Ch`–`314h`) gathers them into slot 1's info32
  (`4F-media-write-read`). Its `318h` sets `INTR_EN` bit 16; the interrupts
  need a device on the media port, which the boards lack.
- PMC `ENABLE` (`200h`) at reset: the ELSA BIOS writes it at POST (through
  RMA, a byte at a time: `01000100h`, then `01100100h`), before any other
  access to it, so no guest reads the reset value: `greg-nv3-pmc-enable-boot`
  finds `01100100h` under Linux. Method: a boot with no disk, traced from
  power-on to the system BIOS's setup prompt.
- What GREEN_0 (`1000C0h`) and RTL (`100300h`) read back, and the RTL fields
  other than bits 24 and 28.
- PMC_ENABLE bits 8 and 12 held clear: whether PFIFO and PGRAPH stay in
  reset and ignore register writes. envytools names the bits only; Windows
  98 3.37's resource manager writes ENABLE `0` then `FFFFFFFFh`, a pulse,
  which the model handles: it resets a block when its bit clears, and the
  block keeps running while the bit stays clear.
- PBUS INTR bit 0 (BUS_ERROR): what raises it. envytools names it only,
  and the NT4 and Windows 98 3.37 drivers never access `1100h` or `1140h`;
  the model has no source, so the bit stays 0.
- PCI COMMAND bit 2 (bus master): what the DMA pusher and PGRAPH's
  system-memory DMA do with it clear. The PCI specification forbids a
  master from starting a transaction then, but no source says whether the
  RIVA 128 stalls, faults or fetches anyway. The NV3 model ignores the bit;
  NV4 to NV15 stall the pusher without it.
- PCI COMMAND bit 5 (VGA palette snoop): writable; with one VGA device on
  the bus it changes nothing visible, so the model only stores it.
- The RIVA 128ZX with strap bit 3 set (device `0019h`): envytools says the
  bit adds a power-management capability but gives neither its offset nor
  its PMC value. The CT6730's straps leave bit 3 clear, and the model
  offers no PM capability.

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
  than 8 off; they match exactly. The independent model read ZOH_MS and ZOH
  the other way round, so the 16 targets point sampled with them hold this
  model's pixels.
- `tests/video/nv3_win98_{desktop,direct3d,nfs3,splash}_smoke.py` boot
  Windows 98 with NVIDIA's drivers.

## Sources

- envytools: PSTRAPS (NV3 strap bits).
- The Retro Web: Creative Graphics Blaster RIVA 128ZX (CT6730), 8 MB SDRAM,
  AGP 2x.
- envytools: `nvhw/pgraph.c` (draw-time checks), `hwtest/pgraph_class_d3d0.cc`
  and `nvhw/pgraph_d3d_nv3.c` (Direct3D 5 methods and float conversions).
- envytools: `hwtest/pgraph_class_d3d56.cc` and `pgraph_class_emu_d3d56.cc`
  (the TNT's and NV10's translation of `48h` CONFIG), `rnndb/graph/nv3_3d.xml`.
- NVIDIA's NV4 register reference (`nv4ref.h`), as converted into 86Box's
  `vid_nv4_defines.h` by starfrost013 (commit `5f6efd5742`, since removed):
  the interpolator and origin names.
- envytools: `hwtest/pgraph_class_sifm.cc`, `pgraph_class_ifm.cc` and
  `pgraph_mthd_xy.cc` (the registers SIFM and ITM keep their parameters in).
- xf86-video-nv `riva_hw.c`: initialisation and object setup.
- NVIDIA's Windows 98 drivers, which settle disagreements, and NVIDIA's NT4
  miniport `nv3_mini`, whose resource manager is 3.37's `nv3rm.vxd` code with
  its function names (interrupt handlers, notifies, channel switches), and
  the same code as XP's in-box `nv3.sys` 3.43.
