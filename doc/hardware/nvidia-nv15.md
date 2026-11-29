# NVIDIA NV15 bring-up

The first profile is the ASUS AGP-V7700/32M TVR with 32 MiB of DDR.
It uses PCI ID `10de:0150`, subsystem `1043:4016`, and revision
`a3`. The profile shares the VGA, PFIFO, PGRAPH, and Celsius
implementation in `vid_nv4.c`. The guest selects `nv15_asus_v7700_tvr`.

The validated board dump is ASUS VBIOS 2.15.01.13. It has a 44,032-byte
image, a zero byte checksum, and a matching PCIR device ID at offset
`0980h`. Its SHA-256 is
`a2bd9eebe3d96e1ced0817f707b30fecf3def03f5989bd0de03f23893da88604`.
Install it at `roms/video/nvidia/nv15/asus-v7700-tvr.rom`.

[ASUS V7700 manual](https://dlcdnets.asus.com/pub/ASUS/vga/agp/v7700/v7700-103.pdf)
· [Board dump](https://vccollection.ru/?page_id=7965)
· [NVIDIA PCI IDs](https://download.nvidia.com/developer/SDK/Individual_Samples/DEMOS/common/src/VenderDeviceIDsExample/docs/Device_IDs.pdf)

## Probes

Run `tests/video/nv4_bios_smoke.py` with `--nv15`, the headless build,
the AX6BC ROM set, and the board dump. The default probe covers POST,
PCI identity, expansion ROM mapping, INT 10h, VBE, and VRAM readback.

| Probe | Coverage |
| --- | --- |
| `--agp-cap`, `--pfifo-reset-ready` | AGP capability and PFIFO DMA-ready state |
| `--scanout-hsync` | Celsius PCRTC scanout selects the page at the programmed start address |
| `--nv15-celsius-class` | Class `96h` projects and draws a triangle |
| `--nv15-flip-index` | Class `96h` waits for the display index, wraps its flip indices, and preserves them across render-target setup |
| `--nv15-blit` | Class `9Fh` binds a clip and surface and blits a clipped row |
| `--sifc-stretch` | Class `66h` stretches a packed RGB565 upload and clips the destination |
| `--nv15-host-gpu vulkan` or `opengl` | SDL3 takes a class `96h` DMA triangle and the guest reads back its pixels |

The host renderer integrates SDL3 Gfx3D from `a60a0b659d` on
`infra`. NV15 uses automatic backend selection. Set `NV15_GFX3D`
to `vulkan`, `metal`, `opengl` or `software` to record a specific
test configuration. The bridge uses the reference rasterizer for
register combiners, tiled VRAM, Morton textures and other state it
cannot translate yet. Confirm the backend used for a draw before
recording accelerated benchmark results.

## Driver traces

Start the guest with `BOX_VIDEO_TRACE=1 NV4_TRACE=errors` and capture
the emulator log from power-on. The trace records decoded PCI
configuration reads and writes by byte lane, AGP aperture and GART
settings and transactions, NVIDIA BAR0, BAR1 and RMA MMIO, decoded
PFIFO commands, NVIDIA bus-master DMA reads and writes, and software
INT 10h calls and matching IRET returns. AGP memory uses the logged
handlers while tracing is enabled. Use a separate run for performance
measurements.

Run the firmware probe with `--video-bus-trace` to check INT 10h and
RMA logging. Add `--agp-cap` to verify PCI config, both BARs and a translated
AGP write and read. Add `--nv15-flip-index` instead to verify PFIFO
command logging or `--m2mf-copy` to verify bus-master reads and writes.
Direct far calls into the option ROM can be
followed with a debugger using the guest's INT 10h vector.

During Direct3D initialization both Windows drivers submitted class
`96h` method `0120h`. The flip index banks live in PGRAPH
`SURFACE_TYPE` at BAR0+`400710h` and share the register with the
render-target type. In the fullscreen DirectDraw test, method `0130h`
waits when both indices match. Both drivers write `2` to BAR0+
`40071ch` to advance the Celsius display index. That write lets FIFO
resume once the indices differ. The probe also verifies that the
indices wrap and that programming `RT_FORMAT` preserves both banks.

On return from the Windows 98 Direct3D 8 cube, the driver programs
`2` at BAR0+`600804h` and `168000h` in PCRTC START. Celsius
uses bit 1 for the HSYNC start-address selection. The scanout probe
writes distinct colors to VRAM zero and the selected page and checks
that the selected page appears in the captured frame.

[Nouveau PCRTC definitions](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h)

## Windows validation

Use the NV3 bring-up workflow with separate stopped snapshots for
Windows 98 SE and XP SP3. NVIDIA Detonator 45.23's Windows 98 INF
and XP SP3's inbox INF both match `10de:0150`. NVIDIA ForceWare
71.89 is a second XP driver whose INF matches the board.

The acceptance runs cover DirectDraw and all available hardware
Direct3D versions in DxDiag, a sustained textured NFS III Hometown
race, a completed Quake III `four` timedemo with frame count and FPS,
and a completed 3DMark2000 hardware T&L run with a score on both
operating systems. Record the driver, backend and video settings for
each capture. The firmware and command probes do not establish this
guest acceptance on their own.

[NVIDIA Detonator 45.23 for Windows 98](https://www.nvidia.com/en-us/drivers/win9x-4523/)
· [NVIDIA ForceWare 71.89 for Windows XP](https://www.nvidia.com.br/download/driverResults.aspx/1892/br/1000)
· [Celsius methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml)
· [Image blit methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml)
· [Stretched CPU image methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifc.xml)
