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
The first profile uses provisional revision `10h`, `PMC_BOOT_0=01000010h`
and `PFB_BOOT_0=1Ch`. Verify these values and PCI aperture sizes against
hardware before treating them as board measurements.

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
The captured POST writes `0001A009h` to NVPLL and `00007B0Ah`
to MPLL. With the inherited 13.5 MHz oscillator assumption these
decode to 120 MHz and 166.05 MHz.
Verify RMA aliasing, refresh, tiling and clock timing separately.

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
behavior. Accelerated desktop and games remain validation targets.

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
4. **Legacy 3D.** Run the DxDiag hardware cube, then NFS III through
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
   Record guest FPS, host elapsed time and frame-time percentiles.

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
