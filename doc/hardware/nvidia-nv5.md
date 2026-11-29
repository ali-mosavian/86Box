# NVIDIA NV5 / RIVA TNT2 Ultra

## Scope

ASUS AGP-V3800 Ultra Deluxe, 32 MiB. NV5 shares the TNT VGA and
accelerator implementation in 86Box. Windows driver traces and game
runs determine which NV5-specific behavior to add. TNT2 M64, Vanta,
and other board ROMs require separate identification and validation.

## Board identity and address space

| Interface | Value in this profile |
| --- | --- |
| PCI vendor/device | 10DE:0029 |
| PCI subsystem | 1043:0200 (ASUS, also embedded in the ROM) |
| PCI revision | 11h (observed on a TNT2 Ultra, pending verification on this board) |
| PMC_BOOT_0 | 00114000h (provisional for revision 11h). A physical revision 15h TNT2 reports 20154000h. |
| PFB_BOOT_0 | 14h. Low bits 100b encode 32 MiB and a 128-bit bus. Upper strap and config bits need hardware readback. |
| BAR0 | 16 MiB register aperture, including ROM and PRAMIN |
| BAR1 | 32 MiB linear framebuffer |
| Expansion ROM | 64 KiB aperture, 44 KiB image, FFh padding |
| PRAMIN | Shared TNT instance-memory layout at top of VRAM |
| PGRAPH surface mask | 01FFFFF0h (NV4 uses 00FFFFF0h) |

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
124.875/150 MHz with the current 13.5 MHz crystal assumption. These are
values from this emulator's POST trace. Physical Ultra strap/PLL
readback and emulated memory bandwidth remain to be verified.

## Windows 98 driver

### Detection and setup

Detonator 3.68 matches `PCI\VEN_10DE&DEV_0029` to `[NVULTRA]` in `NVAGP.INF`.
The install section includes shared NVIDIA binaries, VGARTD, and
NVULTRA-specific registry settings. ForceWare 71.84 NVAML.INF lists
the same card under `[NV5]`. The local 81.98 INF has no 0029 match.

```text
PCI enumeration -> INF [NVULTRA] -> install -> logged restart
    |
    v
NVCORE maps BAR0 -> enables engines -> initializes PTIMER
    |
    +-> DDC over CRTC 3Eh/3Fh -> mode setup and VBLANK
    +-> Clears PRAMIN -> programs RAMHT/RAMFC/RAMRO -> enables PFIFO
    v
NVDISP 16-bit desktop -> DirectDraw / Direct3D or OpenGL ICD
```

### Boot and mode setting

The first reboot on the cloned NV4 Windows 98 SE fixture opened
Display Settings with an adapter/settings error. The settings
panel identified Default Monitor on NVIDIA RIVA TNT2 Ultra. Select
640x480 High Color (16 bit), then restart into normal logged mode.
DxDiag reported nvmini.vxd, nvdisp.drv 4.12.01.0368, 31.5 MB, and
DirectDraw/Direct3D acceleration enabled. The desktop was slow to
appear because NVCORE repeatedly delayed in PTIMER while polling DDC.
In the captured boot, NVCORE uses DIV=1F4h, MUL=7Dh, and polls TIME_0
at BAR0+9400h. Its DDC read code selects CRTC 3Eh by writing
BAR0+6013D4h and reads bits 2/3 at BAR0+6013D5h. The ROM BMP table
(version 05.11h at ROM offset 72h) lists both CRTC pairs, primary
3Fh/3Eh and secondary 37h/36h at BMP+3Ah. The profile connects
the monitor EDID to the primary pair and models an independent,
unattached secondary bus. Its clock and data are pulled high at idle.
Windows chose Default Monitor on this fixture. Existing NV4 traces
also show the transient 0147:B9BD illegal-instruction log entry.

### 2D operation

Normal 2D uses class 42h source/destination surface programming and
class 61h/60h uploads, including an icon upload into 01FCF000h.
Reusing the TNT mask truncated bit 24 and produced black icons.
The NV5 mask applies to surface offsets, DMA base/limit, and direct
PGRAPH offset writes. Keep alignment checks independent of the chip's
offset width. The corrected desktop paints the icons, taskbar, and
notification area.

```text
GDI -> Legacy 2D methods -> PFIFO -> PGRAPH -> VRAM
                +-> software patch methods -> NVCORE ISR -> resume
```

NV5 adds native object bindings and distinct image classes 64h
(indexed), 65h (CPU upload), and 66h (stretched CPU upload). The 3.68
desktop trace uses legacy 60h/61h objects. The native NV5 classes still
need their own method tests. AGP capability registers and GART DMA
also need verification against the board.

### 3D submission

```text
Direct3D -> NVDD32.DLL ----+
                          +-> PFIFO -> PGRAPH -> surfaces -> PCRTC
OpenGL   -> NVOPENGL.DLL --+
```

## 3.68 game validation on Windows 98 SE

NFS III, `C:\NFS3\NFS3.EXE` with `ThrashDriver=dx5` and `NoMovies=0`,
played the intro, reached Game Setup and drove a Chevrolet Corvette
at Hometown. The grid and driving captures include the 3D scene,
cars, HUD and mirror. The game run used the widened surface-address
mask with the original primary-only DDC implementation. The sampled
black interval on race entry was NVCORE waiting on PTIMER during DDC
polling. The display recovered as the race started.

Quake III 1.30 uses the stock opengl32 path. The four demo on Q3DM6
completed 1,260 frames in 40.7 guest seconds, 30.9 guest FPS. Normal
settings were 640x480, picmip 1, GL_LINEAR_MIPMAP_NEAREST, and
multitexture enabled. gfxinfo reports NVIDIA Corporation,
RIVA TNT2/PCI, OpenGL 1.1.4, 16-bit color and depth, and two
active texture units. This run includes the secondary DDC
implementation. The result measures guest time. A host-real-time
benchmark and a Windows 98 boot with 71.84 remain to be run.

```text
C:\QUAKE3\QUAKE3.EXE +set logfile 2 +set r_mode 3 +set r_glDriver opengl32 +gfxinfo +set timedemo 1 +demo four
```

```text
NFS III  -> DX5 -> intro -> Game Setup -> Hometown -> race frames
Quake III -> OpenGL ICD -> four.dm_66 -> Q3DM6 -> timedemo result
```

## Initial regression coverage

`tests/video/nv4_bios_smoke.py --nv5` selects the ASUS ROM and identity.
Default probe covers PCI identity, option ROM, INT 10h, VBE, retrace,
RMA PFB state and VGA read/write. `--nv5 --ramin` checks top-of-VRAM
PRAMIN aliases and upper-bank RMA/BAR1 coherence. Run the probes from
the repository root.

```sh
python3 tests/video/nv4_bios_smoke.py --nv5 \
    --emulator /path/to/86Box-headless --roms /path/to/roms \
    --vbios /path/to/asus-v3800-ultra.rom
```

The upper VRAM alias fails with the previous RMA translation.
`--nv5 --ddc` checks the primary EDID acknowledge and independent
secondary GPIO, which fails when its input is treated as a zero register.
Add `--surface2d`, `--surface3d-dma`, `--surface3d-geometry`, or
`--swizzled-format` with `--nv5` to check bit 24 of the relevant surfaces.
The class 42h repro fails with the TNT mask. NV4 firmware, PRAMIN,
and class 42h checks pass with the shared changes. All 63 existing
NV4 firmware, scanout, FIFO, and graphics probe variants pass.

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
