# NVIDIA NV5 / RIVA TNT2 Ultra

## Scope

ASUS AGP-V3800 Ultra Deluxe, 32 MiB. NV5 shares the TNT VGA and
accelerator implementation in 86Box. TNT2 M64, Vanta, and other board
ROMs require separate identification and validation.

## Board identity and address space

| Interface | Value in this profile |
| --- | --- |
| PCI vendor/device | 10DE:0029 |
| PCI subsystem | 1043:0200 (ASUS, also embedded in the ROM) |
| PCI revision | 11h (observed on a TNT2 Ultra, pending verification on this board) |
| PMC_BOOT_0 | 20114000h: foundry TSMC (bits 31:28), revision 11h (bits 23:16, the PCI revision), architecture 4. A physical revision 15h TNT2 reports 20154000h. |
| PFB_BOOT_0 | 14h. Low bits 100b encode 32 MiB and a 128-bit bus. Upper strap and config bits need hardware readback. |
| BAR0 | 16 MiB register aperture, including ROM and PRAMIN |
| BAR1 | 32 MiB linear framebuffer |
| Expansion ROM | 64 KiB aperture, 44 KiB image, FFh padding |
| PRAMIN | Shared TNT instance-memory layout at top of VRAM |
| PGRAPH surface mask | 01FFFFF0h (NV4 uses 00FFFFF0h) |

## Bus and straps

The TNT2 latches its straps from TVD[10:0] and MPD[6:4] at reset, in a layout
of its own (RIVA TNT2 datasheet 0.24, section 12): bit 0 the PCI address
pinout (1 normal), bit 1 subsystem IDs from the BIOS (ROM `54h`), bits 5:2
the memory type, bit 6 the 14.318 MHz crystal (clear: 13.5 MHz), bits 8:7 the
TV format (3: none), bits 10:9 the AGP rates (bit 9 adds 4x, bit 10
sideband), bits 13:12 the device ID's bits 1:0, bit 14 a 32 MB BAR1, and bit
15 reserved, strapped high. The ASUS BIOS sets OVERWRITE (bit 31; init script
opcode `6Eh` at ROM `1A5h`) and reads `101000h` four times: bits 5:2 as the
index of its memory table at `4EAh` (`570h`; type 0 gives `24h`), bit 6 for its
PLL tables (`94Dh`), bit 15 for PRAMDAC `680848h` bit 24 (`4525h`) and, since
ROM byte `34h` has bit 7 clear, bits 8:7 for CR2B (`57B0h`; 0 gives 3, else 0).
The model's straps are `D783h` ([model choice](#model-choices)).

The configuration space has `CAP_PTR` `60h`: power management, next `44h`,
then an AGP 2.0 capability (`00200002h`), `AGP_STATUS` `1F000207h` (RQ 32,
sideband, 1x, 2x and 4x). A TNT2 Ultra (revision 11h) shows `STATUS`
`02B0h` under Linux's lspci (capability list, 66 MHz, fast back-to-back,
medium DEVSEL); the datasheet draft leaves fast back-to-back out. PBUS
mirrors the 256 bytes at `1800h`, where NVIDIA's resource managers look for
`44h` in `1860h` bits 15:8 before they run the board as AGP
([NV4](nvidia-nv4.md#bus-and-straps)).

## Firmware

ASUS V3800 BIOS Version 3.05.00.10.AS07, 45,056 bytes. The header is
55 AA 58 and the byte checksum is 00h. PCIR at E8h identifies generic
TNT2 10DE:0028.
The system PCI function identifies TNT2 Ultra 10DE:0029. Keep the original
ROM byte-for-byte at `video/nvidia/nv5/asus-v3800-ultra.rom` in the ROM set.

The SHA-256 is `c8eea9f9d44d0a26583048685df7a3b6bfd85ca224643a38576d9fdd365321a0`.

```text
System BIOS sees 10DE:0029 on the AGP bridge
    |
    v
System BIOS runs ASUS option ROM
    |
    +-> Reads PMC and PEXTDEV BOOT over CRTC RMA
    +-> Programs core/memory PLLs and PTIMER
    +-> Programs memory scramble/config tables and probes VRAM
    |      base 81000000h, upper probe 82F00000h
    v
VGA POST -> INT 10h / VBE -> Windows 98 loader
```

POST tracing and ROM disassembly agree on RMA routines 5048h (write) and
5065h (read). CRTC index 38h selects address, read, and write cycles
(values 3, 5, 7) through 3D0h-3D3h. The first 16 MiB of the RMA address
space addresses registers. VRAM addresses begin at 01000000h. The ROM
uses tagged aliases starting at 81000000h. Subtract the register window
before applying the installed VRAM mask. This keeps the upper and lower
16 MiB distinct and aligns RMA with BAR1.

The ROM writes the PFB scramble table at 100400h-10041Ch, selects a
configuration using straps at 101000h, writes test patterns at the VRAM
base and at +31 MiB, and falls through to smaller sizes on a mismatch.
The tested VBE controller query reports 512 blocks of 64 KiB and sets
640x480x8. The firmware trace records initial NVPLL/MPLL writes
0002A30Bh, then NVPLL 00012502h and MPLL 00006409h. The latter decode to
124.875/150 MHz with the 13.5 MHz crystal the straps pick (bit 6 clear). These are
values from this emulator's POST trace. Physical Ultra strap/PLL
readback and emulated memory bandwidth remain to be verified.

## Driver behaviour

What the drivers do on the TNT2 as on the TNT is under [NV4](nvidia-nv4.md#driver-behaviour): the resource managers, the
classes' methods, 72.14's device classes on XP, the textures of 72.14 and 71.84 and the overlay on Win98. NFS III's
menus under 72.14 and 71.84 and 3DMark2000 under 71.84 fail here too; 71.84's failures come at the same addresses as on the TNT (its exception record, its
434 client-memory Blts). The Linux drivers' gaps are in [Linux drivers](nvidia-linux-drivers.md). Classes each driver used, from `NV4_TRACE` of a boot to DxDiag's DirectDraw and
Direct3D tests (Windows) or to the X desktop and glxgears (71.86):

| Driver | Classes besides `19h`, `39h`, `42h`, `43h`, `44h`, `4Ah`, `52h`–`55h`, `57h`, `5Ch`, `5Eh`, `5Fh`, `61h`, `77h` |
| --- | --- |
| Win98 3.68 | `38h`, `60h` |
| Win98 30.82 | `38h`, `60h`, `76h` |
| Win98 71.84 | `30h`, `38h`, `5Dh`, `60h` |
| XP in-box 5.6.7.3, 6.50 and 29.57 | `38h`, `60h`, `72h`, `76h` |
| XP 72.14 | `30h`, `38h`, `5Dh`, `60h`, `72h` |
| Linux 71.86 | none |

None of them uses NV5's own image classes `64h`, `65h` and `66h`. They are `60h`, `61h` and `76h`, and the model
draws them so; before, it took only their format methods, and their pixels stayed in CACHE1. envytools gives the
same classes a colour conversion method (`3E0h` on `64h`, `2F8h` on the others; `pgraph_class_ifc.cc`) from the
NV10 family on only; on the TNT2 it is an invalid method. `38h` got its DMA binds only, outside
the Win98 overlays ([NV4](nvidia-nv4.md#driver-behaviour)).

- **Context methods**: every Windows driver above and 71.86 set `DEBUG_3` bits 29 and 30 here ([below](#model-choices)).
- **3D clip methods**: 71.84 and 72.14 also set `DEBUG_3` bit 25, so PGRAPH runs `53h`'s `02F8h`/`02FCh` (nvclass
  `pg-surf3d-clip`, no error in the trace). The TNT has no such bit and reports them as ILLEGAL_MTHD.
- **Class `48h`**: PGRAPH runs its binds here, and it draws under every RM (after 3.68 with `5Ah` freed once bound before `5Bh` is made); 71.84 and
  72.14 stop the channel on `200h`'s MISSING_HW as on the TNT (nvclass `48` suite, `NV4_TRACE`).
- **AGP**: all run the board as AGP ("RIVA TNT2/AGP"; DxDiag's AGP Texture Acceleration is Enabled).
- **OpenGL**: Quake III names OpenGL 1.1.4 (3.68), 1.2.1 (6.50), 1.3.1 (29.57, 30.82), 1.4.0 (45.23) and 1.5.3 (71.84, 72.14). XP's
  in-box driver has no ICD: Quake III finds 35 pixel formats and none accelerated, and quits.
- **Overlays**: every Windows driver reports DirectDraw overlays (stretched, FOURCC, one visible). XP's four and 45.23 show one
  at 1024×768×32. On Win98 all three scale it through class `38h` and show it at 800×600×16 and 1024×768×16;
  1024×768×32 runs at 120 Hz there, over the drivers' bandwidth limit.
- **Win98 shutdown splash** (VGA, 320×400 in 256 colours): 3.68 and 71.84 show it. 30.82 sets CR1A to `BDh` (bit 7, the
  horizontal sync off) and SR01 to `21h` as soon as it has drawn it, so the screen stays black (trace).
- **Win98 in-box**: no INF names `10DE:0029`; Plug and Play installs "Standard PCI Graphics Adapter (VGA)" at 640×480×4.

## Firmware probe

`tests/video/nv4_bios_smoke.py --nv5` selects the ASUS ROM and identity and checks PCI identity, the option ROM, INT 10h,
VBE, retrace, RMA PFB state and VGA read and write; `--ramin`, `--ddc`, `--surface2d`, `--surface3d-dma`,
`--surface3d-geometry` and `--swizzled-format` check the rest. Run the probes from the repository root.

## Display

The ASUS BIOS programs the extended CRTC as the TNT's does
([NV4](nvidia-nv4.md#display)): CR25 = `15h` in its 1280×1024 modes (`106h`,
`107h`, `11Ah`), CR25 = `0Fh` and CR2D = `01h` in its 1600×1200 modes (`145h`,
`146h`), and CR19 bits 7:5 the offset's bits 10:8 (`20h` at 1024×768×16,
`40h` at 1024×768×32). Found by tracing the VBE probe's mode sets
(`BOX_VIDEO_TRACE`, `NV4_TRACE`).

`PRAMDAC_GENERAL_CONTROL` (`680600h`): the BIOS writes `00101100h` (8-bit DAC,
RGB565) for its 16-bit VBE modes, `00100100h` for 32-bit ones and `00000110h`
for 8-bit ones, the TNT BIOS's values, in the layout of NVIDIA's `nv4ref.h`.
Drivers add bits 5:4, which pass direct colours through the palette, their
gamma ramp ([DAC ports and palette](nvidia-nv15-display.md#dac-ports-and-palette)).

Its 320- and 400-wide modes (`10Eh`, `10Fh`, `130h`–`136h`) set `SR01` =
`09h` (the VGA half dot clock) and a VPLL of 12.59 MHz (`4C20Dh`), half the
640-wide modes' rate; the TNT's Creative BIOS writes `SR01` = `01h`. The
character clock stays 8 pixels in extended scanout
([display chapter](nvidia-nv15-display.md#sequencer)).

CR1D (writes) and CR1E (reads) move the `A0000h` window by 32 KB of plane
address in the planar modes too: the BIOS steps them by 2 for each 64 KB
window in `102h`, `104h` and `106h`, as in its packed modes.

The video overlay is the TNT's ([NV4](nvidia-nv4.md#video-overlay)).

## Model choices

- Clearing PMC_ENABLE bit 8, 12 or 28 resets PFIFO, PGRAPH or the overlay, as on the TNT
  ([TNT](nvidia-nv4.md#model-choices)). Before, the engine only stopped and kept its state.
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
- PGRAPH runs the 2D classes' context binds (the surface, pattern, ROP, beta,
  clip and chroma methods) itself while `DEBUG_3` (`40008Ch`) bit 29 is set,
  and their operation method while bit 30 is (the per-class method tables,
  [PGRAPH chapter](nvidia-nv15-pgraph.md)); otherwise they are invalid
  methods (ERROR, `NSOURCE` ILLEGAL_MTHD), as always on the TNT. nouveau's source says NV05 sets the bind bits
  of the object itself, where NV04 lacks the methods. xf86-video-nv sets bit
  30 alone (`4004FF31h`) before the operation of its Xv blitter (class `77h`,
  `304h`), which it sends on the TNT2 and later only and has no interrupt
  handler for; NVIDIA's 71.86 and nouveau set both (`FAD4FF31h`,
  `F0D4FF31h`). 71.86's resource manager starts from `10D4FF31h` on every
  NV4-family chip and adds bits 14, 25, 27 and 29–31 on the TNT2 alone
  (traced: `10D4FF31h` on the TNT). Every Windows driver tested sets the three
  bits on the TNT2 too (`FAD4xx31h` and `FBD4xx31h`: XP in-box, 6.50, 29.57,
  72.14; Win98 3.68, 30.82, 71.84). With neither bit set the methods raise
  ILLEGAL_MTHD. Trapped, Xv hung X under `nv`, and Debian 6's nouveau, which
  handles no bind of class `4Ah`, locked up at its first console text. Object
  word A keeps bits 20–22 and 24–30 (`graph_ctx_class_mask`).
- With `DEBUG_3` bit 31 (IGNORE_PATCHVALID) clear, a 2D draw by an object
  without PATCH_VALID (word A bit 24) raises PATCH_EXCEPTION (`INTR` bit 0,
  `NSOURCE` `400h`, `NSTATUS` `1000h` INVALID_STATE), clears FIFO access
  and draws nothing, whatever bit 25 says (envytools rnndb
  `nv4_pgraph.xml`: "PATCH_EXCEPTION never happens" with bit 31 set).
  xf86-video-nv runs with bit 31 clear and patches bit 24 into its
  objects; NVIDIA's Windows drivers and 71.86 set bit 31 (`FAD4xx31h`).
  With bit 31 set no bit of word A gates a draw: bits 25–30 record the
  binds (envytools' `MthdCtxSurf2D` and the other bind methods set them),
  so an object with no surface bound draws on the surface pair PGRAPH holds
  (nvclass `pg-no-surface` on 3.68, 6.50, 71.84, 72.14 and Linux 71.86;
  the TNT's RM sets PATCH_VALID only with a surface bound),
  and the RMs of 6.50, 71.84 and 72.14 clear bit 25 whenever they rewrite
  word A with `DEBUG_3` bits 29–31 set (29.57's
  `nvHalGrSetObjectContext_NV04`). They do so for the colour conversion of
  `63h`, `65h` and `66h` (`63h`'s handler, `class063SetColorConversion`,
  sets word A bits 21:20), and 71.84 and 72.14 for `21h`'s colour key: 71.84
  reads `02000061h` and writes `00200061h`, and the object draws. Before,
  a draw from bit 25 alone went ahead with bit 31 clear, and one with
  neither bit drew nothing with bit 31 set, so those RMs' converted images
  and keyed `21h` images were lost.

- Drawing takes no emulated time (`graph_busy` 0), an open question. The
  charge is there and tested (`NV4.3D` busy time, `NV.Bridge`): a fragment
  takes a core clock of one of two pipelines (`graph_pipes` 2) at NVPLL's
  rate (ASUS `12502h`, 124.875 MHz; the TNT's Creative BIOS 90 MHz), a
  second texture a second pass (`graph_tmus_per_pipe` 1; only the
  single-texture rate has evidence), against its memory traffic. Measured
  with it on (29.57, 3DMark2000's default run, TNT2): the benchmark took
  1466 emulated s instead of 518 (the TNT 528 instead of 524), and at the
  fill-rate test (read off the frames) 190,851 charges of about 131,000
  core clocks each added 200 s of core time in 5 emulated s, after which
  the screen stopped changing. Not settled: whether those charges are too
  large (the coverage was not checked against the clip), and whether the
  guest is missing back-pressure. The code shows the second is possible: a
  busy PGRAPH holds back only notifiers and `WAIT_IDLE`, and other methods
  run at once, so a guest can queue drawing faster than the card could and
  wait for all of it later. NV10 showed the same in 3DMark2000's fill-rate
  test and has the charge off too ([NV10](nvidia-nv10.md#model-choices));
  NV15 still charges.
- The 2D classes keep their state in the PGRAPH registers the resource manager saves with a channel, as on NV4
  ([NV4](nvidia-nv4.md)); the clip vertex is 13. Unlike NV4's, the object clip sets `VALID1` bit 20 only while
  bit 29 is set (envytools' `nv04_pgraph_set_clip`).
- The stretched image from the CPU (class 76h) takes X8R8G8B8 words into a
  Y8 surface pair as four 8-bit pixels, as class 61h does. Detonator 30.82
  for Win9x draws its 1024×768×8 desktop that way (COLOR_FORMAT 5, surface
  format Y8). Refused, its first pixel word (`NV4_TRACE=errors`: class 76h,
  method `400h`, surface `11h`) stopped the FIFO, and the desktop stayed
  black except a half-drawn Welcome window.

- Pattern ROPs work on 32-bit fills and on blits (`graph_2d_rop3`), as on
  NV4 (shared-driver reasoning, not isolated on a TNT2): Detonator 3.68,
  whose `NVAGP.INF` takes the TNT2 as `[NVULTRA]`, fills
  its 32-bit desktop's GDI rectangles with pattern ROPs (ROP class 43h,
  pattern class 44h).

- NV5's 2D takes the TNT's formats (`graph_2d_formats`): X8R8G8B8 and
  A8R8G8B8 images into 32-bit surfaces, Y8, Y16 and Y32 fills, 8- and 32-bit
  blits, A8R8G8B8 palettes into R5G6B5 and lines into Y8
  ([NV4](nvidia-nv4.md#model-choices)). NVIDIA's drivers draw their 32-bit
  desktops with these on the TNT2 as on the TNT: one `nv4_disp` and one
  Detonator family list both. With 16-bit 2D only, XP's in-box driver at
  32 bpp stops at its first image from the CPU.

- The surfaces' limits reset to `81FFFFFFh` (`graph_surface_limit_reset`):
  `TYPE_NULL` (bit 31, `nv4ref.h`), no limit until a DMA object is bound,
  over the TNT2's 32 MB (offsets to `01FFFFF0h`): from the header and the
  shared driver, not isolated on a TNT2. xf86-video-nv's RIVA TNT
  path, which takes the TNT2 too, binds no DMA object to its class 42
  surfaces and draws on that reset state. At 0 every draw is refused, as
  Debian 6's `nv` found on NV4.

- PGRAPH's method access (`PGRAPH_FIFO`, `400720h`) is enabled at reset
  (`graph_fifo_access_reset`; `nv4ref.h` marks ENABLED the reset value), as on
  NV4; not isolated on a TNT2. nouveau runs the TNT2 on its NV04 PGRAPH code, whose init never writes
  it; with access off its kernel channel's first method waits in CACHE1 for
  good.

- DMA_CTL reads VALID for a PIO channel and after reset, and an empty
  pushbuffer with VALID clear loads its DMA object (`fifo_dma_ctl_valid`), as
  on NV4 and NV10. Without it XP's in-box `nv4_disp` bugchecked on the TNT2
  as on the TNT (`0x100000D1`, a DPC at address 0, IRQL 2) a few seconds
  after logon: its resource manager polls DMA_CTL bit 31 of the PIO channel it
  loads by hand ([NV4 driver behaviour](nvidia-nv4.md#driver-behaviour)).
  A DMA channel reloads it with the pusher off too: 71.84 (Win98) and 72.14
  (XP) free a client with commands pending by switching to its channel by
  hand and poll bit 31 200,000 times
  ([PFIFO](nvidia-nv15-pfifo.md#channels-and-switching)); before, each free
  took the whole poll.

- The 2D colour registers (`SOURCE_COLOR`, `MONO_COLOR0`, `BETA_AND`) and the
  2D context words switch with each channel as on NV4
  ([NV4 2D](nvidia-nv4.md#2d)); before, they read 0 and the resource
  manager's restore was dropped.

- `PMC_INTR_0` bit 31 is the software interrupt, which `PMC_INTR_EN_0` = 2
  lets reach INTA (`pmc_soft_intr`), as on NV4 (`nv4ref.h`; not isolated on a
  TNT2). NVIDIA's Linux 71.86, whose legacy branch covers the TNT2, tests the interrupt line that way in
  `rm_init_adapter`; without it the write read back 0 and no interrupt came.

- `PFB_BOOT_0` keeps what is written to it (`pfb_boot_writable`), as NVIDIA's
  `nv4ref.h` gives it; its reset value stays `14h`. The BIOS's memory sizing
  (ROM `592h`) writes `24h` from its table for memory type 0 (32 MB, 128 bits
  wide, bit 5 set), checks patterns at the start of video memory and 31 MB on,
  and writes the result back. Read-only, it kept `14h`, and the drivers saw
  `RAM_TYPE` 2 where the BIOS had left 0: nouveau takes the board for SGRAM
  then, SDRAM with `24h`.

- `PMC_BOOT_0` has the foundry bits, as on NV4 and on real TNT2s. Without
  them (`00114000h`) nouveau, which takes `(BOOT_0 & FF00FFF0h) == 20004000h`
  with a non-zero mask revision as an NV05, said "Unsupported chipset"
  (matrix, Debian 6 and 7). nouveau runs on a real revision 11h TNT2 Ultra
  (Debian bug 683185). The ASUS BIOS reads only the low word.

- The straps (`D783h`): bits 5:2 (memory type 0) match the BIOS's 32 MB and
  its table; the rest are choices within the datasheet draft's layout (bits 0
  and 1 set, a 13.5 MHz crystal, no TV format, all AGP rates, bit 14 a 32 MB
  BAR1, bit 15 high), not read from a board. `STATUS`, the power management
  and AGP 2.0 capabilities, and a 256-byte PBUS mirror follow the datasheet
  and the board (`pci_pm`, `pci_agp_version`, `pci_agp_status`, `pbus_mirror_size`).
  Before, the straps read 0 (memory type 0 and 13.5 MHz by chance, no TV
  bits, bit 15 low), the board had no capabilities and `STATUS` 0, so it
  looked like a PCI card, and `1844h`–`1848h` read 0 through PBUS.

- CR19, CR25 and CR2D extend the start address, offset and timings
  (`crtc_timing_extensions`), as on NV4. Without them the 1280×1024 modes
  drew 1280×200 and the 1600×1200 modes 1600×176, and what showed of
  `106h`, `107h` and `11Ah` changed from run to run: the 200 lines were the
  top of a frame the probe was still drawing.
- `PRAMDAC_GENERAL_CONTROL` takes its bits (`pramdac_general`, writable
  `11131113h` as on NV4): the DAC width and the 16-bit format follow it.
  Ignored, it read 0 and the DAC stayed 6-bit whatever a driver loads.
- PCRTC `CONFIG` keeps bits 0–2 (`pcrtc_config_mask`), and any of them
  selects PCRTC `START`, as on NV4, from shared-driver reasoning (not isolated
  on a TNT2): NVIDIA's TNT and TNT2 drivers are one
  family (Detonator 3.68's `NVAGP.INF` and 71.84's `NVAML.INF` list both), and
  they write 2 there for DirectDraw. With bits 0 and 2 only, the 2 read back
  0 and scanout stayed at the VGA start.
- CR1D–1E count 32 KB in planar modes too (`vga_bank_planar_32k`), as on NV4.
  With the 8 KB unit, mode `104h` lost its bottom 256 lines and mode `106h`'s
  bars were sheared into the rows above.

## Primary and board sources

- ASUS board and ROM
  - <https://staging.theretroweb.com/expansioncards/s/asus-agp-v3800-ultra-deluxe>
  - <https://theretroweb.com/expansioncard/bios/v3800ultra-67d568dde2e29876649967.rom>
- NVIDIA PCI IDs and Windows driver archive
  - <https://download.nvidia.com/developer/SDK/Individual_Samples/DEMOS/common/src/VenderDeviceIDsExample/docs/Device_IDs.pdf>
  - <https://www.nvidia.com/ja-jp/drivers/win9x-archive/>
- Linux PCI subsystem data and TNT2 Ultra revision example
  - <https://kernel.googlesource.com/pub/scm/linux/kernel/git/ralf/linux/%2B/linux-2.5.53/drivers/pci/pci.ids>
  - <https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=683185%3Bmsg%3D22>
- Envytools chipset decoding and register research
  - <https://github.com/envytools/envytools/blob/master/nvhw/chipset.c>
  - <https://github.com/envytools/envytools/blob/master/rnndb/memory/nv3_pfb.xml>
  - <https://github.com/envytools/envytools/blob/master/docs/hw/graph/intro.rst>
  - <https://github.com/envytools/envytools/blob/master/include/nvhw/pgraph.h>
- Physical TNT2 revision 15h BOOT0 capture and ASUS manual
  - <https://mail-index.netbsd.org/current-users/2017/08/17/msg032227.html>
  - <https://ideafix.su/old/video/BREND/asus/agp/v3800/v3800-102.pdf>
- Nouveau BMP and legacy I2C pin definitions
  - <https://kernel.googlesource.com/pub/scm/linux/kernel/git/stable/linux-stable/%2B/cc76ee75a9d3201eeacc576d17fbc1511f673010/drivers/gpu/drm/nouveau/nvkm/subdev/bios/i2c.c>
