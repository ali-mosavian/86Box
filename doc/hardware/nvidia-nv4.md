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
modes, `00100100h` for 32-bit ones and `00000110h` for 8-bit ones.

PCRTC `CONFIG` (`600804h`): NVIDIA's TNT drivers write 1, then 2 with
DirectDraw; 71.84 then writes `START` = `97000h` for its desktop after
DirectDraw's page-flipping test. Any of bits 0–2 makes scanout start at
PCRTC `START` ([display chapter](nvidia-nv15-display.md)).

`AR13` pel panning: the BIOS's VBE display start (`C000:6DE1h` onwards)
writes 2 × (x mod 4) in 8 bpp modes and 4 × (x mod 2) in 16 bpp modes, a
pan of whole bytes; 32 bpp modes get none. NVIDIA's Linux 71.86 leaves 8,
from text mode, in its 32 bpp mode.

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
clear.

## 2D

NV4's 2D classes are the shared ones ([2D chapter](nvidia-nv15-2d.md)) and
draw into 8-, 16- and 32-bit surfaces. XP's in-box driver runs its desktop at
32 bpp: images from the CPU (class 61) in X8R8G8B8 into an X8R8G8B8 surface
pair (class 42 format 6), blits (class 5F) and GDI text (class 4A) there,
A8R8G8B8 images into an A8R8G8B8 pair (class 42 format 10), and GDI
rectangles into a Y32 pair (class 42 format 11) for its clears, and indexed
images (class 60) with A8R8G8B8 palettes into R5G6B5 surfaces. Detonator
3.68 at 32 bpp fills GDI rectangles with pattern ROPs (ROP object class 43,
pattern class 44, operation ROP_AND), and at 8 bpp draws X8R8G8B8 lines into
a Y8 surface pair.
Detonator 3.68's 16-bit desktop draws lines with class 5C (colour `304h`,
point pairs from `400h`). Linux 2.4's rivafb 0.9.2a sets its pattern through
NV1's class 18 (object `01008018h`), which the TNT still takes: shape
`308h`, colours `310h`/`314h`, bitmap `318h`/`31Ch`.

The surfaces' `BLIMIT` registers (`400684h`–`400698h`) reset with
`TYPE_NULL` (bit 31) and `BBASE` with 0 (NVIDIA's `nv4ref.h`):
xf86-video-nv 2.1.17 binds no DMA object to its class 42 surfaces, writes
`CTX_VALID` (`400710h`) = `FFFFFFFFh` and draws on that reset state.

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

## Driver behaviour

Where the Linux drivers differ from these: [Linux drivers](nvidia-linux-drivers.md).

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

## Model choices

- A machine reset (PCIRST#, which XP's and Win98's Restart assert through
  the chipset) returns every register to its power-on value
  (`nv_device_reset`, all NV boards): PMC, PFIFO, PGRAPH, PCRTC, PRAMDAC,
  the extended CRTC registers and PCI configuration. Before, a warm restart
  after installing an NVIDIA driver over XP's in-box one kept the driver's
  extended CRTC and PRAMDAC state: XP's VGA boot logo showed as a 1280×480
  frame in two grey levels, and the new driver did not start.
- CR19, CR25 and CR2D extend the start address, offset and timings
  (`crtc_timing_extensions`), as on NV3. With PCRTC `CONFIG` set
  (`START_ADDRESS_NON_VGA`), scanout starts at PCRTC `START` and the VGA
  start bits are not added. Without the extension, VBE modes `106h`, `107h`
  and `11Ah` drew 1280×200 and modes `145h` and `146h` 1600×176. CR34–35 do
  not read the scan line (`crtc_scanline`, NV3 only): nothing shows NV4
  doing so.
- The horizontal blank end compares seven bits, with bit 6 from CR25 bit 4,
  whenever that end comes within the line. NVIDIA's drivers end the blank at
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
- NV4's 2D takes NV10's surface formats (`graph_2d_formats`): X8R8G8B8
  sources into 8-, 16- and 32-bit surfaces, 8- and 32-bit blits; and its class 61 takes NV10's image formats and operations
  (`NV_CLASS_FORMATS_2D`): R5G6B5, A8R8G8B8 and X8R8G8B8 into R5G6B5,
  32-bit, Y8 and Y32 surfaces, as does its class 60 for palette entries
  (`nv4_iifc_class`; NV10 keeps its own). Its solid classes (4A, 5C, 5D,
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
  (`nv1_ctx_beta_class`; BLEND_AND itself is not modelled). Missing,
  nouveau's NV04 EXA on Debian 7 left the method in CACHE1 and X stopped.
- Class 18 runs class 44's monochrome pattern methods (`nv1_ctx_pattern_class`;
  NV5 gains it too). Missing, it refused method `308h` and rivafb spun on
  the FIFO's free count at modprobe.
- NV4's class 5C draws lines as NV10's does, the class being the same on
  both (NV5 shares NV4's classes and gains it too). Without a method it
  refused its colour, and 3.68's desktop stopped drawing at its first line.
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
  draws; `NV4.3D` shows it with two triangles.
- Class `54h`'s texture map (BLEND bits 3:0) follows Direct3D 5's
  TEXTUREMAPBLEND ([Celsius chapter](nvidia-nv15-celsius.md)). DECAL (1)
  takes the texel's alpha, as COPY (7) does. The TNT's GL driver in
  Utah-GLX uses DECAL for GL_REPLACE. XP's in-box driver, 72.14 and 3.68
  draw 3DMark2000's smoke puffs with DECAL: A4R4G4B4 texels fading in alpha,
  an opaque white vertex colour and SRCALPHA/INVSRCALPHA blending. With the
  vertex alpha, every puff drew as an opaque white square, in software and
  on Vulkan. MODULATEMASK and ADD keep the vertex alpha through the class
  `55h` combiner. The mask modes ignore the mask; no traced driver uses
  them. Found by logging each new 54h/55h state with its fetched texels
  during 3DMark's helicopter test.
- M2MF's pitches (class 39h, `314h` and `318h`) are signed 16-bit values
  ([2D chapter](nvidia-nv15-2d.md)). NVIDIA's Linux 71.86 reads OpenGL's back
  buffer bottom-up with PITCH_IN `FFFFFB00h` (−1280) for `glReadPixels`.
  Masked to `7FFFh`, every line read 31488 bytes on instead of 1280 back, and
  Quake III's screenshots came out black with bands of unrelated VRAM. Found
  by tracing the class 39h methods (`NV4_TRACE`) of a screenshot.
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
- Extended scanout (CR28 bits 1:0 set) does not pan by `AR13`, which
  reads back as written ([display chapter](nvidia-nv15-display.md)); the
  BIOS's byte pans in 8 and 16 bpp are not modelled. The svga core panned
  71.86's 32 bpp desktop by 3 pixels into a left border of 0 and wrote
  before its line buffer (AddressSanitizer, at X's exit).
- Extended scanout and the `A0000h` window address video memory linearly
  (the svga core's `fb_only`), whatever `CR14` and `CR17` say. Detonator
  6.50 for Windows 2000 leaves `CR17` = `A3h` (word mode) at 1024×768×32,
  where 72.14 writes `E3h`; the svga core applied word-mode addressing and
  6.50's desktop showed as two side-by-side copies with doubled lines after
  its first mode switch. Found by comparing both drivers' CRTC writes for the
  same mode (`NV4_TRACE`).
- `CR1A` bits 7:6 (sync off) put the display in DPMS: a black frame of
  the screen's last size ([display chapter](nvidia-nv15-display.md)), and
  extended scanout with the screen off keeps the mode's width. nouveau's DPMS
  off (Debian 7, `xset dpms force off`) writes `SR01` bit 5, then `CR17` bit
  7 clear and `CR1A` = `C4h`. Before, the stopped CRTC left the old 640×480
  picture on screen, and the screen-off width, in character clocks, made it
  80 pixels wide. Found by reading the VGA registers before and after through
  `/dev/port`.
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
