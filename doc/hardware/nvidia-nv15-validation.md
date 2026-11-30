# NVIDIA NV15 validation and trace evidence

The [NV15 hardware reference](nvidia-nv15.md) describes the programming model. This page preserves the probes, guest configurations, traces and benchmark results from bring-up.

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
| `--board-controls` | REFCTRL automatic-refresh enable and flat-panel setup through both BAR0 and RMA |
| `--cache-pull-engine` | CACHE1 software trap, replacement method, and GET rewind after DMA refill |
| `--scanout-hsync` | Celsius PCRTC scanout selects the page at the programmed start address |
| `--nv15-celsius-class` | Class `96h` projects and draws a triangle |
| `--celsius-stencil` | The stencil mask and operations are checked for stencil failure, depth failure and a fragment that passes both tests. |
| `--celsius-depth16` | The guest restores RGB565 color format through PGRAPH MMIO and checks Z16 writes at a 16-bit pitch. |
| `--celsius-depth24` | The depth comparator uses the upper 24 bits of Z24S8. A passing fragment updates depth and preserves the low stencil byte. |
| `--celsius-fog` | The probe checks linear and exponential vertex fog, the final combiner’s fog blend before and after fog is disabled, exponential W fog on pretransformed vertices, and signed and absolute eye-space fog planes. |
| `--celsius-line-loop` | The last edge uses the first vertex and appears when the driver ends the loop. |
| `--celsius-polygons` | Quad lists, quad strips and polygon fans cover both halves of a quad and preserve the strip's next pair. |
| `--celsius-points` | A single transformed vertex covers a 3×3 square at the programmed point size and leaves neighboring pixels untouched. |
| `--nv15-flip-index` | Class `96h` waits for the display index, wraps its flip indices, and preserves them across render-target setup |
| `--nv15-blit` | Class `9Fh` blits a clipped row and advances and wraps the 2D display-read index while preserving the Celsius indices. |
| `--sifc-stretch` | Class `66h` stretches a packed RGB565 upload and clips the destination |
| `--nv15-host-gpu vulkan` or `opengl` | SDL3 draws a class `96h` DMA triangle that samples a rectangular Morton texture, and the guest checks the resulting pixels |
| `--nv15-host-gpu vulkan --nv15-tiled-target` | SDL3 writes a PGRAPH-tiled render target and the guest checks its physical locations through BAR1. The same probe accepts `opengl`. |
| `--nv15-host-gpu vulkan --nv15-dma-texture` | A textured draw fetches texels from a DMA object spanning noncontiguous system-memory pages. The same probe accepts `opengl`. |
| `--nv15-host-gpu vulkan --nv15-register-combiner` | A Celsius general stage writes the primary color to spare0. The final stage inverts it, and the guest checks the magenta result. This probe supports both backends and can also use a tiled target. |

The host renderer integrates SDL3 Gfx3D from `a60a0b659d` on
`infra`. NV15 uses automatic backend selection. Set `NV15_GFX3D`
to `vulkan`, `metal`, `opengl` or `software` to record a specific
test configuration. The bridge uploads compact Morton textures and renders
to non-aliasing PGRAPH tile maps. SDL3 runs the two Celsius general
combiner stages and final combiner with up to two textures. The host
shader shares its combiner implementation with the C++ OpenGL backend.
The bridge snapshots system-memory texture pages at draw time. The
backend refreshes cached texels when those snapshots change. Draws with
unsupported state, including stencil operations, use the reference
rasterizer. Confirm the backend used for a draw before recording
accelerated benchmark results.

The staging queue aligns upload offsets to the eight-byte texel size
of the host texture atlas. A regression draws with a fresh RGB565
target clipped to 95×79 and uploads a texture in the same submission.
Before aligning the queue, Vulkan validation reported
`VUID-vkCmdCopyBufferToImage-dstImage-07975` because the preceding
color upload left the atlas upload on a four-byte boundary. The
regression checks the rendered pixels against the reference rasterizer
and passes under the Vulkan validation layer.
[Vulkan buffer-to-image copy requirements](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdCopyBufferToImage.html)

## Driver traces

Start the guest with `BOX_VIDEO_TRACE=1 NV4_TRACE=errors` and capture
the emulator log from power-on. The trace records decoded PCI
configuration reads and writes by byte lane, AGP aperture and GART
settings and transactions, NVIDIA BAR0, BAR1 and RMA MMIO, decoded
PFIFO commands, NVIDIA bus-master DMA reads and writes, device INTA
edges with the PMC pending mask, and software INT 10h calls and
matching IRET returns. AGP memory uses the logged
handlers while tracing is enabled. Use a separate run for performance
measurements.

Run the firmware probe with `--video-bus-trace` to check INT 10h and
RMA logging. Add `--agp-cap` to verify PCI config, both BARs and a translated
AGP write and read. Add `--nv15-flip-index` instead to verify PFIFO
command logging or `--m2mf-copy` to verify bus-master reads and writes.
Use `--vblank-irq` with the same trace flag to check INTA assertion
and acknowledgement.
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

In the NFS III menu trace, Detonator 45.23 alternates PCRTC START
between `00000000h` and `000B4000h` in HSYNC mode. One write
arrived 1,407 guest CPU cycles after vertical sync began on line 481,
while the display remained blank until line 515. The old SVGA latch
had already selected the previous buffer for the next frame. In
Celsius HSYNC mode the display address now latches before the first
active line, and the deferred renderer synchronizes that selected
buffer. Run `--celsius-deferred-flip --celsius-hsync-flip` to write
the back-buffer address after vertical sync starts. The probe changed
from black to green. The existing non-HSYNC flip probe still passes.

[Nouveau PCRTC definitions](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/nvreg.h)

## Windows driver control flow

Use the NV3 bring-up workflow and start each driver/runtime combination from a
separate guest snapshot. In the trace, use PCI bus/device/function
`01:00.0` for the board on the AX6BC. Pair VGA BIOS calls with their
return registers and pair each MMIO operation with the phase in which it was
issued. A read or write seen during POST can come from the BIOS or the OS
enumerator. Use the guest boot or install log and the first display-mode set to
locate the NVIDIA driver takeover. The early traces share the PMC enable
writes `01100011h`, `01110111h`, and `FFFFFFFFh` at BAR0+`0200h`.
CACHE1 initialization stops the puller, clears DMA PUT and GET at
`3240h` and `3244h`, and resets the channel mode at `2504h`.
The driver writes the DMA fetch configuration through `3224h`
before enabling the pusher. Follow the capability header at PCI
offset `44h` and AGP command at `4Ch`, then check the aperture
traffic against the host bridge’s GART settings. The two Win98
captures both write the low AGP command word `0102h` and then
show writes starting at aperture address `EA000000h`. The XP
inbox and 71.89 startup captures program the same low command
word. Use the AGP transaction records and DxDiag’s per-driver
texture-acceleration result to distinguish configuration from use.

| Phase | Windows 98 SE with Detonator 45.23 | Windows XP SP3 with inbox 5.6.7.3 or ForceWare 71.89 |
| --- | --- | --- |
| POST and handoff | The firmware and PCI enumerator identify `10de:0150`, probe the BARs, and use the option ROM. BOOTLOG records successful initialization of `NVMINI` and `NVCORE` and loading of `NVDISP.DRV`. The guest switches to 800×600×16 through the NVIDIA stack. | SetupAPI selects the inbox `[nv4]` entry for `DEV_0150`. DxDiag names `nv4_mini.sys` and `nv4_disp.dll`. For 71.89, SetupAPI selects `C:\XPBENCH\DRIVER\nv4_disp.inf` and requests a reboot after the display device vetoes removal. The rebooted clone has display driver version `6.14.10.7189`. |
| Resource and engine setup | The startup trace contains PCI BAR sizing and programming, AGP aperture traffic, and PFIFO CACHE1 pusher and DMA control writes at BAR0+`3200h` and `3220h`. DxDiag reports AGP Texture Acceleration enabled. | The inbox trace contains the same BAR and CACHE1 setup and AGP aperture/GART configuration. DxDiag reports AGP Texture Acceleration unavailable for this driver. The 71.89 startup capture also includes decoded NVIDIA bus-master DMA reads. DxDiag reports AGP Texture Acceleration enabled with 71.89. |
| 2D drawing | Detonator uses class `66h` method `0304h` for a packed RGB565 stretched CPU upload. The class binds a destination surface and clip, and the stretch test checks pixel placement and clipping. | The inbox driver binds class `9Fh` with a clip and a surface for VRAM-to-VRAM blits. DirectDraw produced the alternating rectangles and the windowed and fullscreen bouncing box. |
| DirectDraw flips | Both traces program the class `96h` indices with `0120h`, `0124h`, and `0128h` and increment with `012Ch`. With both indices equal, `0130h` holds the FIFO until the driver writes `2` to BAR0+`40071Ch`. | The inbox driver issues the same sequence. The flip regression queues a second method behind `0130h` and checks that the register write releases it. |
| Direct3D and mode return | DxDiag rendered the 7, 8 and 9 hardware cubes with 45.23 and 71.84. On the Direct3D 8 return, Detonator writes the framebuffer tile at BAR0+`100240h` with base `168000h` and pitch `0800h`, selects horizontal-sync start-address mode at BAR0+`600804h`, and writes `168000h` at BAR0+`600800h`. The patched capture returns to 800×600. | The inbox driver rendered all three cubes on 9.0c. Its error log records one class `96h` method `1800h` with a zero payload outside a primitive. The sequence recovered and DxDiag completed. ForceWare 71.89 with the June 2010 graphics libraries passed the Direct3D 7 and 8 tests and rendered the Direct3D 9 cube. |
| OpenGL initialization and rendering | Quake III 1.30 switched to 640×480 and played the `four` demo. The application reported 1,260 frames in 26.4 guest seconds, or 47.7 FPS. The separate 71.84 run captured PFIFO channel 3, subchannel 1 issuing `0DFCh=5` for a triangle list, pairs of 16-bit indices via `0E00h`, then `0DFCh=0` to end the list. On the SDL3 Vulkan run, 71.84 reported `GeForce2 GTS/AGP` and completed 1,260 frames in 19.9 guest seconds, or 63.4 FPS at 640×480. The 45.23 result came from an earlier emulator build. | ForceWare 71.89 installs `nvoglnt.dll`. On Klamath, Quake III selected `GeForce2 GTS/AGP/forceSW`. On Deschutes, the stock driver selected `GeForce2 GTS/AGP`, issued Celsius draws, and presented through SDL3 Vulkan. After fixing the class `9Fh` buffer swap, the `four` timedemo completed 1,260 frames in 15.0 guest seconds, or **84.0 FPS at 640×480**. |
| Gameplay and sustained 3D | NFS III's DX5 renderer loaded a single race at Hometown. The Corvette responded to throttle and the road, cars, HUD and mirror rendered. The late PCRTC latch fix corrected intermittent horizontal menu corruption. Detonator 45.23 completed all 20 selected 3DMark2000 tests with D3D hardware T&L and scored **2,762**. | ForceWare 71.89 completed all 20 selected 3DMark2000 tests at 1024×768×16 with hardware T&L and scored **2,361**. Vulkan draws were confirmed. On ForceWare 71.89, NFS III loaded Hometown after the CACHE1 fixes. The Corvette reached 51 KPH at 59.64 seconds of race time with the cockpit, terrain, and HUD visible. |

The XP ForceWare 71.89 Quake III capture includes PCI configuration
reads and writes for `01:00.0`, an INT 10h mode 3 call during startup,
and a 64 MiB AGP aperture at `E8000000h`. During OpenGL initialization
the guest writes `00048300h` through aperture address `E80FD480h`
to physical address `083FD480h`, then the NVIDIA DMA engine fetches
the same word through the aperture. Gameplay uses PFIFO channel 2,
subchannel 1, with `0DFCh=5` followed by packed indices at `0E00h`.
The host trace records an SDL3 Vulkan draw during that interval.

During the ForceWare 71.89 NFS III menu transition, a software-bound subchannel
raises a CACHE1 trap. The driver reads the trapped METHOD and DATA at
`3800h + 2 * GET`, advances GET past the trap, and later stops the pusher
and rewinds GET. It replaces the trapped entry with PFIFO method `0050h`
and the current REF value, then restarts the pusher and puller. Both CACHE1
words are writable. Writing the slot leaves GET where the driver put it
until the puller can retire the replacement method. If the pusher fills
the freed slot before the rewind, the restored GET equals PUT with a
full cache. Treating the cache as empty at this point overwrote queued
geometry commands, leaving inline data without its begin command.
The regression fills the cache, advances and rewinds GET, and verifies
that the replacement and queued data survive the pusher restart.

For comparisons, record a separate interval for each workload. Capture the
display mode set, channel and class binding, DMA object and command submission,
render target format and pitch, textures and combiner state, and the
presentation boundary. For NFS III, record the renderer selected in
`nfs3.ini`, the menu-to-race transition, the first textured frame, and a
frame after steering or throttle. For Quake III, capture `gfxinfo`, the
command for the timedemo, the ICD's renderer string, and the final frame
count and FPS. For 3DMark2000, capture the T&L selection, the first test
transition, and the final score. Keep driver-command evidence distinct
from application screenshots and from host renderer activity. A screenshot
establishes visible behavior. A decoded FIFO trace establishes the submitted
methods.

## Driver and DirectX matrix

Record the exact runtime reported by DxDiag and the file versions of
`ddraw.dll`, `d3d8.dll`, and `d3d9.dll` where present. Record the OS service
pack, display driver version, the application's API or renderer, and the
host backend independently. On the current images, the installed DirectX
runtime is 9.0c (`4.09.0000.0904`). The Direct3D 7, 8, and 9 cubes
exercise three API interfaces through that installed runtime.

| Guest and driver | Installed DirectX | Evidence in this pass |
| --- | --- | --- |
| Windows 98 SE, Detonator 45.23 (`4.14.10.4523`) | 9.0c | Startup and DirectDraw traces, Direct3D 8 mode-return trace, Direct3D 7/8/9 cubes, the Quake III `four` timedemo, NFS III Hometown gameplay, and **2,762 3DMarks** in 3DMark2000 1.1. The benchmark used 1024×768×16, 16-bit textures and depth, triple buffering, and Direct3D hardware T&L. It completed all 20 selected benchmark tests. |
| Windows 98 SE, ForceWare 71.84 | 9.0c | NVIDIA lists GeForce2 GTS support. The package’s `NVAGP.INF` maps `DEV_0150` to its `NV10` install section. A logged normal boot loaded `NVMINI`, `NVCORE` and `NVDISP.DRV` and reached the desktop. DxDiag reports `4.14.10.7184` with all three acceleration flags enabled and reports success for DirectDraw and hardware Direct3D 7, 8 and 9. Quake III completed the `four` timedemo at 63.4 FPS. Its gameplay trace records indexed submission. Stock 3DMark2000 completed all 20 selected tests at 1024×768×16 with hardware T&L and single buffering, scoring **2,656 3DMarks**. |
| Windows 98 SE, ForceWare 71.84 | DirectX 7.0 (`4.07.00.0716`) | On a copy of the DX7.0 fixture, the first reboot after the stock installer stopped after NVMINI and NVCORE initialized. Booting Safe Mode once and then choosing the logged normal boot reached the 800×600×16 desktop. DxDiag reports `4.14.10.7184`, enabled DirectDraw, Direct3D and AGP, and successful DirectDraw, software Direct3D, and hardware Direct3D tests. The NFS III DX5 menu and 3DMark2000 startup failures also reproduce with this runtime. |
| Windows 98 SE, ForceWare 71.84 | DirectX 8.1 (`4.08.01.0881`) | A Safe Mode boot followed by a logged normal boot reached 800×600×16. DxDiag reports `4.14.10.7184` and enabled DirectDraw, Direct3D, and AGP acceleration. The DirectDraw and hardware Direct3D 7 and 8 tests passed. |
| Windows 98 SE, Detonator 45.23 | DirectX 7.0 (`4.07.00.0716`) | DxDiag confirms the installed runtime after a driver install on a clone of the pre-driver Rage 128 image. DirectDraw reports all tests successful. Both the software and hardware Direct3D cubes rendered and DxDiag reported all Direct3D tests successful. NFS III's DX5 renderer reached Hometown and reacted to throttle with a textured Corvette, terrain, HUD and rear-view mirror. |
| Windows 98 SE, ForceWare 66.94 (`4.14.10.6694`) | DirectX 7.0 (`4.07.00.0716`) | The stock driver reached the desktop after adding the legacy class `61h` Y32 copy. DxDiag reports DirectDraw, Direct3D and AGP support enabled, successful DirectDraw tests, and successful software and hardware Direct3D cube tests. NFS III's DX5 menu shows the same missing artwork seen with ForceWare 71.84. Quake III completed 1,260 frames in 19.9 guest seconds, or **63.3 FPS**, through `GeForce2 GTS/AGP` at 640×480 with sound disabled. |
| Windows 98 SE, Detonator 45.23 | DirectX 8.1 (`4.08.01.0881`) | DxDiag confirms the installed runtime on a clone of the Voodoo3 image and reports all DirectDraw tests successful. The hardware DirectX 7 and 8 cubes rendered and DxDiag reported all Direct3D tests successful. NFS III's DX5 renderer reached Hometown and the Corvette reached 42 KPH. |
| Windows XP SP3, inbox 5.6.7.3 (`6.14.10.5673`) | 9.0c | Startup and DirectDraw traces, Direct3D 7/8/9 cubes and NFS III Hometown. NFS rendered the Corvette, terrain, HUD and rear-view mirror at 22 KPH. The menu showed intermittent bands on this earlier build. With GPU diagnostics enabled, 3DMark2000 completed all 20 selected hardware T&L tests at 1024×768×16, 16-bit textures and depth, and triple buffering, scoring **2,398 3DMarks**. A release build run with the same settings and a Vulkan fallback reached **2,402 3DMarks**. Quake III completed all 1,260 frames in 899.5 guest seconds, or **1.4 FPS**, through Microsoft's GDI Generic software OpenGL in a 320×240 window with a 32-bit pixel format and sound disabled. |
| Windows XP SP3, ForceWare 71.89 (`6.14.10.7189`) | 9.0c | Startup and DMA trace, SetupAPI evidence, enabled DxDiag display features, Hometown gameplay, and an 84.0 FPS Quake III hardware timedemo on Deschutes. On Klamath the OpenGL ICD selected `forceSW` after a failed write-combined mapping. The Direct3D hardware T&L run on a 300 MHz Klamath completed 3DMark2000 with **2,361 3DMarks** at 1024×768×16. A separate 450 MHz Deschutes run completed all 20 selected tests and scored **4,034 3DMarks** at 640×480×16. Both used 16-bit textures and depth and triple buffering. |
| Windows XP SP3, ForceWare 71.89 | 9.0c plus June 2010 D3DX9 and D3DCompiler | Both libraries are version `9.29.952.3111`. DxDiag identifies the same 9.0c core and all three acceleration flags. DirectDraw passed. The Direct3D 7 and 8 results reported success, and the Direct3D 9 cube rendered. Quake III selected `GeForce2 GTS/AGP` and completed `four` at **83.9 FPS** (1,260 frames in 15.0 guest seconds) at 640×480 on a 450 MHz Deschutes with sound disabled. After the PGRAPH context restore fixes, NFS III's DX5 renderer reached Hometown. The Corvette reached 49 KPH at 12.28 guest seconds with the cockpit, road, HUD, and mirror visible. This run used the 300 MHz Klamath and the reference host rasterizer, with the opening movies skipped. |
| Windows XP SP3, Detonator 45.23 (`6.14.10.4523`) | 9.0c | SetupAPI installed the driver from its INF. After reboot the miniport and OpenGL ICD files report 45.23. On Deschutes with SDL3 Vulkan, Quake III 1.30 selected `GeForce2 GTS/AGP` and completed the `four` timedemo at **84.1 FPS at 640×480** (1,260 frames in 15.0 guest seconds). |
| Windows XP RTM or SP1 with a matching driver | 8.1 | Requires a pre-SP2 guest image. Hold the driver version fixed when comparing runtimes. |

The Windows 98 ForceWare package used for the second-driver run is
`71.84_win9x_english.exe`, SHA-256
`c0657392fdd4ee41504e35e89f926e3bf174d25662809b7353b135efce588b94`.
Its INF reports `7.1.8.4`. The stock XP package that matches
`PCI\VEN_10DE&DEV_0150` is 71.89. The 72.14 release notes list
GeForce2 GTS in the Release 70 family. The English and international
72.14 XP Media Center downloads both omit `DEV_0150` from
`nv4_disp.inf` and `nv4disp2.inf`. Release 75 drops GeForce2 GTS
from its supported product table for XP and Windows 98/Me.
The later Windows 9x 81.98 supported-product list omits GeForce2 GTS.
[NVIDIA 72.14 package](https://www.nvidia.com/en-us/drivers/winxpmce-7214/)
· [NVIDIA 72.14 release notes](https://download.nvidia.com/Windows/72.14/72.14_ForceWare_Release_70_Notes.pdf)
· [NVIDIA Release 75 support table](https://http.download.nvidia.com/Windows/77.72/77.72_ForceWare_Release_Notes.pdf)
· [NVIDIA 81.98 supported products](https://www.nvidia.com/download/driverResults.aspx/11/en-us/1000/)

Microsoft identifies DirectX 8.1 on XP SP1 and DirectX 9.0c on XP SP2.
Record the June 2010 side-by-side libraries separately from the OS
runtime version. The XP SP3 images before and after installing the
June 2010 graphics libraries had matching SHA-256 values for
`ddraw.dll`, `d3dim700.dll`, `d3d8.dll`, `d3d9.dll`,
`nvoglnt.dll`, `nv4_disp.dll`, and `nv4_mini.sys`.
[Microsoft's XP runtime versions](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2005/ms05-050)
· [Microsoft's June 2010 redistributable](https://www.microsoft.com/en-us/download/details.aspx?id=8109)

The first June 2010 3DMark2000 run reached the 16 MB Texture Rendering
Speed test after completing 13 tests. The host logged a segmentation
fault in `libnvidia-eglcore.so.570.211.01`. An isolated run of the 16 MB
test at 640×480×16 with triple buffering and hardware T&L rendered
the tunnel and saved a native result. It submitted draws through SDL3
Vulkan and logged no PGRAPH rejection. The overall score is N/A for
this single synthetic test. A second run with the upload alignment
fix completed both the 16 MB and 32 MB tests and saved a native
project. Vulkan validation reported no errors in that run.
After rebooting the host into NVIDIA 580.178.04, ForceWare 71.89
processed the 20 selected entries on the texture-state restore build.
It scored **4,037 3DMarks** on a 450 MHz Deschutes at 640×480×16
with 16-bit textures, Z16, triple buffering and hardware T&L.
The run used the system SDL3 Vulkan path on the RTX 3090, saved
a native 3DMark project, and logged zero PGRAPH rejections.
3DMark2000 reported a capability skip for Bump Mapping (Environment).
A published result from a physical GeForce2 GTS also reports N/A
for that test. [Physical GeForce2 GTS 3DMark2000 result](https://forums.anandtech.com/threads/is-5179-3dmark-2000-marks-good-for-a-geforce2-gts-pro.613257/)

Microsoft dropped Win9x support in the December 2006 redistributable.
The Windows 98 SE 9.0c fixture already contains the October 2006
`D3DX9_31.DLL` version `9.15.779.0`. Reapplying the archived
October package completed successfully. SHA-256 values for
`ddraw.dll`, `d3dim700.dll`, `d3d8.dll`, `d3d9.dll`,
`d3dx9_31.dll`, `nvdd32.dll`, and `nvdisp.drv` matched the
original fixture. DxDiag reported all DirectDraw tests successful
and rendered the Direct3D 7, 8, and 9 hardware cubes after the reinstall.
The full ForceWare 71.84 run with these libraries completed all
20 selected 3DMark2000 tests and scored **4,472 3DMarks** on the
texture-state restore build. It used a 450 MHz Deschutes at
640×480×16 with 16-bit textures, Z16, single buffering, hardware
T&L and titles enabled. SDL3 Vulkan submitted draws on the same
580.178.04 host and the run logged zero PGRAPH rejections.
[Microsoft's Win9x support cutoff](https://www.microsoft.com/en-us/download/details.aspx?id=8109)
· [Archived October 2006 redistributable](https://legacyupdate.net/download-center/download/7104/directx-end-user-runtimes-2)

On the XP Pentium II fixture the full June 2010 redistributable logged an
illegal instruction (`0xc000001d`) during XACT registration. A graphics-only
run with the original Microsoft setup engine and the June 2010 x86 D3DX9
and D3DCompiler CABs installed both graphics libraries successfully.
The guest reported DirectX 9.0c (`4.09.0000.0904`) afterwards.

An independent windowed WGL probe on ForceWare 71.89 requested a
double-buffered RGBA pixel format at 16 and 32 bpp, with and without a
stencil buffer. All four contexts named NVIDIA's `forceSW` renderer.
None reported the Windows generic pixel-format flag. The corresponding
trace contains the driver's channel-30 notification and NOP commands
and no Celsius triangle submission from the probe. One-shot breakpoints in the 71.89 ICD show that it
initializes a hardware context and DMA channel. A later 1 MiB allocation
requires a 2 MiB backing allocation from the AGP heap. NVIDIA's memory
allocation call for class `3Eh` returns status `5`, including on retry.
The ICD releases the context and selects its software renderer. The same
pixel-format results were reproduced on the AOpen AX6BC and ASUS P3B-F.
On the AX6BC, the trace shows a 64 MiB aperture at `E8000000h` and a GART
base of `00045000h`. XP initialized all 16,384 GART entries. At the end
of the failed allocation, the aperture enable bit remained clear and the
table still held the driver's default entries. A guest debugger recorded
`VideoPortGetAgpServices` and `VpQueryAgpInterface` returning success.
The ICD's `DrvEscape(7027h)` request reached the NVIDIA miniport as
I/O control `80022000h`. The miniport accepted the AGP capability,
then found its service-ready field clear despite having populated
the video port callback table. It returned internal status
`01000106h` before reaching the reserve and commit callbacks.

On the Pentium II Klamath, the driver initially set the service-ready
field after a successful v2 query. It tried progressively smaller
reservations and obtained the full 64 MiB starting at `E8000000h`.
The subsequent `MmMapIoSpace` request for a 4 KiB write-combined
mapping returned null. XP's MTRR setup returned `C0000001h` at
IRQL zero with `IA32_MTRRCAP=0508h`. The miniport then cleared
the service-ready field.

The guest's MTRR range table listed one write-back range for 256 MiB of
RAM and six write-combined ranges on the GPU's BAR0. The first BAR0
range was `E0000000h` through `E0100FFFh`. Intel requires variable
MTRR ranges to have power-of-two sizes and matching alignment, so this
range alone requires two entries. The existing ranges therefore account
for all eight variable entries. This explains why the additional
write-combined mapping at `E8000000h` could fail on Klamath. The
Deschutes CPU exposes PAT, which XP can use for a page mapping.
[Intel's variable MTRR range rules](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf)
· [Deschutes CPUID with PAT on physical hardware](https://lkml.iu.edu/0105.0/0060.html)

In a separate diagnostic boot, temporarily setting that field in the
guest debugger let the same allocation reach the original video port
reserve callback. The driver reserved aperture ranges beginning at
`E8000000h` and `E8200000h`. After the aperture was enabled, the driver
wrote and read back `BEEFCAFEh` through both mappings. The temporary
debugger change establishes that those allocations can reach the
emulated GART.

With a Pentium II Deschutes 450 MHz on the same AX6BC, the stock
driver enabled the aperture, checked the GART mapping, and selected
`GeForce2 GTS/AGP` for all four WGL pixel formats. The trace recorded
a Vulkan draw and then stopped at `FLIP_HEAD_INCR_READ` (`0134h`)
on the class `9Fh` swap. The class `9Fh` regression checks that
the method advances and wraps the 2D display index, preserving the
Celsius indices.
[Envytools NV15 BLIT method definitions](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml)

For Windows 98 NFS III, matching Direct3D menu submissions use the same
swizzled A1R5G5B5 texture format and combiner state on 45.23 and 71.84.
The 45.23 trace includes populated CPU writes to the menu textures.
The corresponding initial writes are zero on 71.84, and the dark menu
reproduces with the CPU rasterizer and with SDL3 Vulkan. The 71.84
trace includes class `39h` memory-to-memory copies before the menu
uploads. The existing `nv10_win98_texture_load.c` probe also reproduces
on NV15. Both drivers return `07E0h` with a DirectDraw-owned RGB565
source. With the application's buffer passed to `SetSurfaceDesc`,
45.23 returns `07E0h` and 71.84 returns `003Ch`, despite a successful
`IDirect3DTexture2::Load` on both. The NV10 investigation traced its
equivalent mismatch to the input pointer of the driver's CPU swizzle
routine. On ForceWare 71.84, a read-only DirectDraw lock returns the
application's original pointer and the expected `07E0h` sample for
both a static buffer and a page-aligned buffer. The subsequent
`Load` still produces `003Ch`. Physical-card behavior for this
upload remains unverified.
On NV15, a guest breakpoint shows that `D3DIM.DLL` implements
this `Texture2::Load` by calling the DirectDraw surface's `Blt`
with `DDBLT_WAIT`. The blit returns success for both ownership
cases, including the page-aligned application buffer. The bad
sample is already present when DirectDraw locks the destination.
On entry to NVIDIA's Win98 blit callback at `B0131580h`, the
source descriptor carries the correct 16-byte pitch, the expected
RGB565 data, and the original pointer for both client buffers.
The global surface flags are `00000102h` for client buffers and
`00000002h` for a DirectDraw-owned buffer. A guest read watchpoint
sees the driver's CPU copy read the DirectDraw-owned buffer at
`B01B623Ah`. A second trace at that copy shows the driver still
reading the original DirectDraw allocation at `00510010h` after
the callback supplies the application address `00404008h`. The
old address now contains `003Ch` and `0041h`, which propagate to
the destination. The application's buffer still contains `07E0h`.
The input changes within the guest driver before the GPU samples it.
A second capture traces the source back to the driver's private
allocation in its row-copy setup at `B0267C4Fh`. The DirectDraw-owned
and regular application-owned cases use the same private source object
and base `00510010h`, with zero offsets, even after `SetSurfaceDesc`
changes the callback address to `00404008h`. The page-aligned case uses
a different private object but resolves to the same old base.
During `SetSurfaceDesc`, NVIDIA's refresh routine compares the
old private base with the correct new DirectDraw address and takes
the rebuild branch for both application-owned buffers. The API returns
success with the new address still in the DirectDraw descriptor.

DirectDraw reaches the refresh through NVIDIA's `CreateSurfaceEx`
handler, which calls `B012BC80h` at `B012C718h` for a surface handle
it already holds. The rebuild at `B012BB60h` passes the new
DirectDraw address to the allocation update at `B00FEE50h`. That
routine stores the new address record at allocation offset `70h`
and stores it at `6Ch` only when `6Ch` is empty. The copier setup
at `B0266A50h` takes its source from `6Ch`. One ForceWare 71.84
run logged both fields and every driver store to `6Ch`.

```text
CreateSurface   update   6Ch = 70h = record A (00510010h)
SetSurfaceDesc  update   6Ch = A, 70h = record B (00404008h)
PageLock                 no store to 6Ch
Texture2::Load  Blt      copier source = 6Ch = A -> 003Ch
Release         commit   returns early, B00FF6C6h clears 6Ch
```

Only the commit at `B00FF850h` copies `70h` into `6Ch`. It returns
early unless the pending byte at `4Bh` or bits 1:0 at `4Ch` are set.
Both were clear at the copy, and the commit ran only during release.
The page-aligned case follows the same path with `00C60000h` in
`70h`. The branches that keep record A test only these allocation
fields and the address from `SetSurfaceDesc`.
A disposable guest control redirects the rows of the 8×8 probe to
the pointer from the blit callback. Both application-owned sources
then return `07E0h`, matching the DirectDraw-owned control. This
experiment covers the texture upload reproducer.
The unmodified DX5 renderer still opens with missing menu artwork
after the staged PGRAPH context and Z16 restore fixes. The same
symptom reproduces with DxDiag reporting AGP Texture Acceleration
disabled and DirectDraw and Direct3D acceleration enabled.

On an ASUS P5A with a K6-2 500, DX7.0 and ForceWare 71.84,
NFS III reaches Vulkan and returns to the desktop. The guest CPU
records an illegal instruction at `B0174A5Dh`. The loaded driver
bytes at `B0174A5Bh` decode as Intel `PREFETCHT0`
(`0F 18 48 00`). The K6-2 implements AMD's `0F 0D` prefetch
opcode. This alternate CPU has its own driver failure during NFS
startup. [AMD 3DNow! instruction reference](https://www.amd.com/content/dam/amd/en/documents/archived-tech-docs/programmer-references/21928.pdf)

The menus also lose their textures with the DX6 and DX7 renderers.
Selecting the Modern Patch's DX8 renderer restores the menu artwork
and loads Hometown. The menu and HUD text, car body, and some terrain
are missing. The existing `nv10_win98_draw_batch.c` probe reproduces
the 24-to-25-triangle boundary on NV15. Detonator 45.23 draws green
pixels for both calls. ForceWare 71.84 draws the 24-triangle batch
and returns success for the 25-triangle batch, whose sample stays
red. The NV10 investigation found an absent SSE-gated workspace
in the same ForceWare binary on Pentium II. The same native probe
draws green for both batches with 71.84 when the device requests
hardware vertex processing.
[VEG Modern Patch](https://veg.by/en/projects/nfs3/)

A diagnostic copy of the DX8 renderer that requests hardware vertex
processing exposed a separate 32-bit upload failure in 71.84.
Channel 0, subchannel 6 selected class `61h` and sent its first color
word at `0400h`. The object context contained source format `0Eh`
and the PGRAPH surface format was `77h`. Celsius now accepts that
legacy XRGB8888 path through the existing IFC raster operation.
The `--xp-2d-formats` probe programs that class, verifies the RGB
result of ROP `88h`, and checks the adjacent pixel. With the fix,
the diagnostic game displayed the Game Setup and Main Menu labels
and reached Hometown at 35 KPH with the Corvette body, road, terrain,
HUD, and rear-view mirror visible. The diagnostic renderer changes
only the device creation flags from `24h` (software vertex processing
and multithreaded) to `44h` (hardware vertex processing and
multithreaded). On the same emulator build, the unmodified DX8
renderer still omits its menu labels.
[Envytools IFC methods and formats](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifc.xml)

VEG Modern Patch 1.6.1 also requests device flags `24h` through
its DX8 renderer. The stock 1.6.1 menus omit their labels on
71.84, and Hometown draws the sky, wires, lights, and some
untextured geometry. The Corvette body, terrain textures, and
HUD text are missing. Changing the same single device creation flag
to hardware vertex processing restores menu labels and the race HUD.
With the supplied `FogSupport=1` in `DRIVERS/DX8/THRASH.INI`,
the Corvette and terrain still appear gray. A cloned guest with
`FogSupport=0` renders the textured Corvette, road, terrain, HUD,
and rear-view mirror. This isolates the remaining gray geometry to
the fog setting in the diagnostic hardware vertex path.
[VEG Modern Patch versions and renderer options](https://veg.by/en/projects/nfs3/)

With fog enabled, Win98 ForceWare 71.84 programs mode `0800h`
(exponential), fog coordinate source `2`, and passthrough T&L modes
`1` and `3`. All three coefficient words contain the same signed
slope, such as `B9470C70h`. The vertex fog attribute is zero, and the
submitted fourth position component is reciprocal W. Celsius uses
the reciprocal of that component to recover the fog distance. The
emulator previously applied the explicit vertex-fog coefficients,
which produced a negative visibility factor across the track. The
`--celsius-fog` probe covers the W-fog blend at two different
distances. With the fix and `FogSupport=1`, the diagnostic hardware
vertex path renders the textured cars, terrain, trees, and road.
The Corvette reaches 12 KPH at 13.46 seconds of race time with the
HUD and rear-view mirror visible. The unmodified 1.6.1 DX7 renderer
still opens with a dark menu on the same driver.
[Celsius transform pipeline measurements](https://github.com/envytools/envytools/blob/master/nvhw/pgraph_celsius_xfrm.c)
· [NVIDIA fog programming guide](https://developer.download.nvidia.com/assets/gamedev/docs/Fog2.pdf)

Celsius's transformed planar fog coordinates use the four
components of the guest's fog-plane vector. Coordinate source `2`
keeps the signed eye-space dot product, and source `3` uses its
absolute value. The firmware probe programs a plane with Z
coefficient `2` and a vertex at Z `0.25`. It checks the half-fog
blend with source `2`, then reverses the plane and checks that
source `3` gives the same blend.
[Envytools XF context RAM layout](https://envytools.readthedocs.io/en/latest/hw/graph/xf/ctx.html)

During Windows 98 DirectX 7.0 startup, ForceWare 66.94 uses class
`61h` to copy an ARGB source word into a raw Y32 surface. The
setup capture ends at channel 1, subchannel 7, method `0400h`
with operation 3, source format `0Dh` and PGRAPH surface format
`DDh`. Before this path was implemented, Windows Setup stayed at
Updating System Settings. Celsius now shares the raw Y32 copy
validation with class `65h`, and the same guest image proceeds to
the taskbar. The firmware regression checks that all four bytes
of a source word reach VRAM and leave the next pixel intact.
[Envytools IFC format validation](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_ifc.cc)
· [Envytools 2D surface formats](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ctxobj.xml)

The Win98 71.84 3DMark2000 application exits before the first scene.
A separate Direct3D 7 probe on the same machine and driver successfully
enumerates Hardware T&L HAL, sets 1024×768×16, creates a triple-buffered
primary chain and attaches Z16, creates the hardware T&L device, clears
the target, and flips. Its 640×480×16 double-buffered run also succeeds.
Detonator 45.23 passes both configurations. The benchmark exits with
code `FFFFFFFFh` before showing its first scene on 71.84, and
the exit reproduces on a 128 MiB guest. The before-and-after
fullscreen probe on the same boot reports free video memory
`01E98D00h` before the benchmark and zero after it. Both hardware
HALs disappear from enumeration. Creation of the video-memory
depth surface returns `88760233h` (`DDERR_NODIRECTDRAWHW`). On the
next launch, the benchmark reaches its zero-renderer branch.

The failing DX9.0c trace switches PCRTC modes, then channel 1,
subchannel 6 programs a 1024×768 RGB565 render target. It uses
`17FCh=6` to begin a triangle strip and eight `1800h` words for
four pretransformed XY pairs. The X coordinates are zero, zero,
1024 and 1024. The Y coordinates are all `FFC00000h` (NaN). The
GART returns those words from the submitted buffer. The channel
ends the primitive and continues with surface and flip commands.
DirectX 7.0 produces the same four coordinates. Its trace also records
all four guest AGP writes before PFIFO reads and decodes them.
A CPU write trace and a guest breakpoint locate the pushbuffer
store in `NVDD32.DLL` at `B0292B10h`. The CPU copies all four
NaN words from a stack array supplied by the driver's clear routine
at `B026AE0Ch`. The routine enters with six occupied x87 registers
and receives the valid rectangle `(0, 0, 1024, 768)`. Only the first
two of its four `FILD` instructions have room to push. The status
sets C1 and retains the invalid-operation and stack-fault flags,
and the remaining conversions return the masked indefinite value.
The exit also reproduces with CPU interpretation and SoftFloat
enabled. An instruction trace locates the first application stack
fault before the Welcome dialog. The optional 3DMark2000 Pentium III
plug-in executes `MOVQ MM0,[EBP-28h]` at `010373A2h` while probing
the Pentium II. It returns with the eight x87 registers marked
occupied. Windows saves and restores that state. There is no
intervening `EMMS` before the timer in `RLMFC.DLL` executes
`FILD QWORD PTR [ESP+8]` at `005E1A4Bh` and sets the stack-fault
flag. In a separate diagnostic run, clearing the x87 tag and status
words at the NVIDIA clear routine's entry still returned the guest
to the desktop before it displayed a scene. Omitting the optional
Pentium III DLL in a cloned DX7.0 guest also left the benchmark exit.
A breakpoint in that clone confirmed an empty x87 stack and status
`0120h` before the driver's clear. The plug-in's stack fault and
the later benchmark exit are reproducible independently. A Win32
debug-event logger in that clone records the final process exit
`FFFFFFFFh` after loading the D3D plug-in. It reports no unhandled
exception or debug string before the exit.

An interpreter capture records a general-protection fault in
`NVDD32.DLL` at `B0196990h`, about 0.67 guest seconds after the
first clear in the no-plug-in run. A breakpoint confirms that the
driver passes a non-null `NvObSurf` object to the helper at
`B0196970h`. Three earlier calls read a nonzero pointer from the
object's field at offset `18h`. The failing call reads zero from
that field and attempts a load through `[EAX+24h]`. Its caller is
`B013094Eh`. The trace identifies the faulting driver access. The
surface initialization that leaves the pointer zero remains open.
A separate breakpoint run sees the failing object, `CA064880h`,
constructed with a zero pointer at offset `18h` before the benchmark.
The additional surfaces `CA064B80h`, `CA064E80h`, and `CA05FCC0h`
report success through the surface initialization call returned at
`B01036D7h`. The last lookups reproduce the nonzero pointers for
the two newly initialized color surfaces and the zero field in the
original surface.
A later breakpoint capture identifies the original object as the
fullscreen primary surface. DirectDraw passes caps `0000E238h`
for that surface and `0000601Ch` and `00006018h` for its two
attached color surfaces. NVIDIA validates the first attached
surface during device setup. It then validates the second attached
surface and the primary in two calls from `B0196C9Dh`. The
primary fails the link lookup while the Z16 surface is still
bound. A second capture records both `D3DDP2OP_SETRENDERTARGET`
packets at `B01ACF80h`. The color handle changes from 3 to 1,
and both packets carry Z-buffer handle 4. These captures used the
DX7.0 fixture without the optional
Pentium III plug-in and the combiner-restore build.
[Intel x87 status and stack faults](https://cdrdv2-public.intel.com/843827/253665-sdm-vol-1-dec-24.pdf)

The driver's primary creation path installs the same private object
for the benchmark's 800×600 windowed primary and its 1024×768
fullscreen primary. The link at offset `18h` is valid when the
fullscreen primary is installed and zero when the driver subsequently
validates it. A write watchpoint records the following guest CPU
stores in `NVDD32.DLL` while the driver installs the surface group.

```text
Install reused primary  [primary+18h] -> original group
  B00E7CC3h             [primary+18h] <- 0
  B00E7CD2h             [primary+18h] <- new group
  B00E7BA0h             [primary+18h] <- 0  via old group's +28h
Select primary
  B0196990h             dereferences the null group pointer
```

The last store runs inside the old group's release routine while
another attached color surface is moved to the new group. A native
Direct3D 7 control creates, fills, and releases a windowed primary before
opening the fullscreen flip chain. It completes 12 flips, 12
render-target switches, 12 color/depth clears after flipping, and
16 indexed draws across double and triple buffering.

A separate control keeps the windowed primary alive on another
`IDirectDraw7` instance while it opens a triple-buffered fullscreen
chain on the same window. Detonator 45.23 completes all six flips
and render-target switches. ForceWare 71.84 stops at the first
`SetRenderTarget`. The old group clears the link in the same
surface that validation subsequently reads with a null link.
On both drivers, holding the windowed primary on the *same*
DirectDraw instance returns `DDERR_PRIMARYSURFACEALREADYEXISTS`
when creating the fullscreen primary.

In the failing retained-primary case, the fullscreen creation
descriptor has bit 2 set in the driver's field at offset `28h`.
The driver enters its reuse path and takes the cached primary from
the existing group's `28h` field. During the move, the two groups'
`20h` fields match, but the primary's `1Ch` field is 1. This skips
clearing the old group's reverse link. The old group's reference
count falls from four to two as other surfaces move. At two,
the release path follows the old reverse link and clears the
primary's new owner.

The retained-primary probe records the `1Ch` writer at `B00E7D77h`.
The windowed primary starts at zero and the driver's registration
routine assigns it slot 1. The same object carries slot 1 into the
fullscreen move. The driver registers the two added fullscreen
surfaces in slots 2 and 3. The slot is the DirectDraw surface
handle. The `CreateSurfaceEx` handler passes field `64h` of the
surface's `DDRAWI_DDRAWSURFACE_MORE`, the Win9x `dwSurfaceHandle`,
to the registration call at `B012C747h`. The move at `B00E7C70h`
clears the old group's cached primary only for handle 0. The release
at `B00E7B70h` clears `[primary+18h]` through that cached pointer
without checking the primary's current group. DirectDraw assigned
handle 1 to the windowed primary, so no emulated device response
selects this path.

A disposable guest control allows an old group to clear a surface
link only if the link still points to that group. ForceWare 71.84
then completes six flips, six render-target switches, and eight
indexed draws in the retained-primary probe. The same control
allows 3DMark2000 to submit Vulkan draws and render the first
Helicopter scene at 1024×768×16, Z16, triple buffering and
hardware T&L. The control
changes guest driver execution for diagnosis. The stock 71.84
run still exits before that scene.

The Win98 benchmark also returns to the desktop with double buffering
and hardware T&L at 1024×768×16 on both the stock DX9.0c fixture and
the DX7.0 fixture without the Pentium III plug-in. Triple buffering
with software T&L reproduces the exit on the stock fixture. The
stock DX9.0c run also exits at 640×480 with 32-bit color and
textures, a 24-bit Z-buffer, triple buffering, and hardware T&L.
A stock 1024×768×16 triple-buffer run also returns to the desktop
after the PGRAPH context, staged DMA, and upload-alignment fixes.
The alignment retest logged no Vulkan validation error or PGRAPH
rejection before the exit. The same exit reproduces with title
screens disabled on the later texture-state restore build and
with the stock title settings after register-combiner restoration.
The latter run used the October 2006 DirectX libraries at
1024×768×16 with triple buffering and hardware T&L. Single
buffering with hardware T&L loads the Helicopter test with the stock
benchmark and with the Pentium III plug-in omitted. The stock run at
1024×768×16 renders the helicopter, textured landscape, and HUD.
Both 20-test single-buffer runs report a class `96h` method
`0E00h` rejection with data `00010000h` later in the benchmark.
The same method and index pair complete in a standalone Direct3D 7
hardware T&L probe. The probe creates and optimizes a vertex buffer,
issues `DrawIndexedPrimitiveVB`, and calls `Flip`. Both default
video-memory and explicit system-memory buffers return success in
the 1024×768×16 triple-buffer and 640×480×16 double-buffer cases.
A follow-up probe succeeds on six consecutive flips in each mode.
After every flip it sets the back buffer as the render target, clears
color and Z16, and draws an optimized vertex buffer. All 16 indexed
draws and all 12 flips return success across the two modes. The
probe reaches SDL3 Vulkan with validation enabled.
A second probe attaches separate Z16 surfaces to the front and back
buffers and alternates them as render targets after each flip. It
also completes all 12 flips and clears and all 16 indexed draws
across the double- and triple-buffer modes.
A third probe lets DirectDraw rotate its own buffers after setting
the render target once at device creation on the back buffer with
Z16 attached. Its 12 flips, 12 clears and 16 indexed draws also
return success across the two modes on the combiner-restore build.
A fourth probe attaches one shared Z16 surface to the primary and
its attached color surfaces, then explicitly rotates render
targets. All 12 flips, target switches and clears and all 16
indexed draws return success across both modes on SDL3 Vulkan.
The same target rotation also succeeds with Z16 attached only to
the first back buffer. The probe clears color on the other
surfaces and clears color and depth on that back buffer.
The stock DirectX 9.0c run completes all 20 tests despite two
reported rejections. The separate DirectX 7.0 run omits the optional
Pentium III plug-in and uses a 450 MHz Deschutes. It completes all
20 tests at 1024×768×16 with single buffering and hardware T&L,
scoring **3,524 3DMarks**. It reports the same two index rejections.
A separate Adventure-only run completes all three selected Adventure
tests without reproducing the rejection.
An isolated Fill Rate run reproduces the rejection. The captured
triangle-list state has vertex offset `00892200h`, vertex format
`01001842h`, and vertex DMA instance zero. The driver also reads and
writes BAR0+`400F4Ch` during Celsius context switches. That register
exposes the vertex DMA instance in its low half and the state DMA
instance in its high half. The emulator now reads and restores both
instances in the active Celsius channel. The `--celsius-array` probe
round-trips different low and high values and draws using the restored
vertex DMA. In a follow-up run, ForceWare read `14E314E0h` from
`400F4Ch` with channel 1, subchannel 6 selected. During the following
context restore it wrote class `96h` to the active object register
at BAR0+`40014Ch`. The subchannel cache still contained zero. The
emulator now uses the active registers for methods on the selected
subchannel and loads the cache when the method switches subchannels.
The array probe checks a DMA bind through the restored active object
with an empty subchannel cache.
Both Win98 ForceWare 71.84 during Fill Rate and XP ForceWare 71.89
during NFS III context restore write `2C16018Ch` to BAR0+`400764h`
and the resolved vertex DMA instance to `400768h`. The driver clears
the previous vertex DMA binding, writes `1` to `400720h`, then polls
the low half of `400F4Ch` until the injected bind takes effect. The
emulator services the pending PGRAPH method before PFIFO and clears
its valid bit when the method completes. The array probe verifies
that the graph executes the staged DMA bind with its FIFO enabled
and the PFIFO puller stopped.
With the bind restored, Fill Rate fetches the first two indices.
Its next packed draw reaches a restored RGB565 surface with color
and depth pitches both `0800h`. The old emulator cached depth
precision only when the driver submitted Celsius method `0208h`.
Because the driver restored the surface through MMIO, that cached
field was zero and the draw tried to validate a four-byte surface
against the two-byte pitch. The draw now derives the depth precision
from the restored color format. `--celsius-depth16` sets the MMIO
surface registers directly and checks the guest-visible depth write.
Once the depth validation passed, the same packed draw reached the
rasterizer with blending enabled and an invalid equation of zero.
The ForceWare context restore includes `BUNDLE_BLEND` at BAR0+
`400E80h` and its color at `400E84h`. The driver was reading and
restoring zero because these registers had no emulated state.
The Celsius methods, MMIO registers, and renderer now share the
hardware blend word. The array regression reads the enabled additive
word set by methods, restores opposite blend factors through MMIO,
and verifies that the restored factors produce the expected pixel.
The benchmark uses a register combiner with texture unit 1 enabled
and unit 0 disabled. This state previously fell back to the CPU
rasterizer inside the SDL3 adapter. The host path now supplies a
zero texel for the disabled stage, preserving unit 1 as the
combiner's second input. The host combiner probe requires GPU
submission and checks the pixel produced by the sum of both
texture inputs in a tiled render target.
The release build completed both isolated Fill Rate tests at
640×480×16, Z16, with single buffering and hardware T&L on the
450 MHz Deschutes. Vulkan draws were recorded and the method log
contains no PGRAPH rejections. 3DMark2000 reports N/A for the
overall score because only the Fill Rate tests were selected.

A later full run with title screens enabled records an enabled
texture unit 1 with format zero and offset `01EF4000h`. The next
class `96h` draw rejects the packed method `0E00h` with data
`00000002h`. ForceWare saves the texture format at BAR0+
`400E14h`. Both texture units' offsets, formats, control words,
rectangles, filters, and palettes now share state between their
methods and the PGRAPH texture bundle. The format register keeps
only bit 1 of the method's DMA selector. The host combiner probe
reads the register values programmed by the methods, overwrites
the texture, restores it through MMIO, and checks the resulting
magenta pixel on Vulkan and OpenGL.

The driver also reads the register-combiner words in BAR0+
`400E40h` through `400E6Ch` during context saves. Celsius methods
and MMIO now share the inputs, constants, outputs, and final
combiner in the measured hardware encoding. The same firmware probe
changes the selected combiner words through methods, restores them
through MMIO, and verifies the sampled result and host GPU
submission.

The isolated 640×480×16 Fill Rate run uses single buffering and
hardware T&L. On the combiner-restore build, Win98 ForceWare 71.84
finishes both Fill Rate tests on Vulkan and OpenGL without a
PGRAPH rejection. The earlier Win98 captures contain an initial
frame with only the background and fixed labels. The XP ForceWare
71.89 control produces a pixel-identical initial frame and then
renders the changing status values. Faster capture on Win98 Vulkan
also shows the test name, settings, loading status, completion count
and remaining time. The blank values in the first frame are
transient.
[Envytools Celsius register measurements](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_state.cc)
· [Celsius DMA method measurements](https://github.com/envytools/envytools/blob/master/hwtest/pgraph_class_celsius.cc)
· [Nouveau NV10 context restore](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/engine/gr/nv10.c#L779)
A physical i440BX/RIVA TNT2 system running Win98 SE
also reports a 3DMark2000 failure with ForceWare 71.84. Comparison
against a physical GeForce2 GTS with these settings remains open.
[Physical Win98 SE RIVA TNT2 test](https://sandervanderburg.blogspot.com/2025/10/)

On XP, one 3DMark2000 Helicopter workload stalled repeatedly while
the Vulkan path counted covered pixels in a projected triangle.
Two debugger samples found the same guest TSC and a scanline bound of
`7FFFFFFFh`. The triangle walker had converted an out-of-range
projected coordinate to an integer before clipping. The software
rasterizer and Vulkan work accounting now share one coverage routine
that clamps both axes before integer conversion. The regressions
draw a large finite triangle into a four-by-four clip rectangle and
check the rendered pixels and scanline limits.

During the later XP high-polygon test, a host stack sample captured
a vertex DMA page lookup checking queued GPU writes. The range
check skips inactive and clean surface slots before computing their
spans. Eight million unrelated VRAM range checks with a pending
Vulkan batch took 0.53–0.55 host CPU seconds before this change and
0.19–0.20 afterward on the test host. That measurement covers the
lookup only. The GPU regression checks that unrelated reads keep
one batch and that reading its target returns the rendered pixels.
Celsius also reads each vertex attribute by DMA page. The firmware
probe places a vertex across two nonadjacent PCI pages and poisons
the intervening physical page to check that the second translation
is used.

The benchmark guests use an AOpen AX6BC. The captured Win98 Quake III
runs use a 300 MHz Pentium II Klamath. The
XP hardware Quake III runs use a 450 MHz Pentium II Deschutes.
The Vulkan 3DMark runs opened the host GeForce RTX 3090 device.
CPU, guest driver and emulator build all affect the reported scores.

The XP SP3 inbox `nv4_disp.inf` version 5.6.7.3 maps `DEV_0150`
to section `nv4`. That section copies the display driver and
miniport and removes old OpenGL driver files and the RIVATNT ICD
registration. It installs no NVIDIA ICD. Quake III's GDI Generic
result on this fixture follows from that installation.

The complete acceptance run for each applicable row covers DirectDraw and
all hardware Direct3D interfaces in its DxDiag, a sustained textured NFS III
Hometown race, a Quake III `four` timedemo result, and a 3DMark2000
hardware T&L score. Run with tracing once to establish the driver request
sequence, then repeat performance runs with tracing disabled.

### Open compatibility checks

| Configuration | Remaining gap |
| --- | --- |
| Win98 SE, ForceWare 66.94 and 71.84, stock NFS III DX5 renderer | Menu artwork is missing. After `SetSurfaceDesc`, the 71.84 blit source stays on the original DirectDraw allocation, and the 8×8 probe returns `003Ch`. A physical GeForce2 GTS comparison remains open. |
| Win98 SE, ForceWare 71.84, 3DMark2000 | The stock benchmark exits before the first scene with double or triple buffering. A retained windowed primary keeps DirectDraw surface handle 1, and the old surface group later clears its owner link. The full single-buffer run scored 4,472 with zero logged PGRAPH rejections. |
| XP RTM or SP1, DirectX 8.1 | This pairing still needs a matching guest image and run. |

Both 71.84 failures follow guest driver state transitions selected by
DirectDraw runtime inputs, the `SetSurfaceDesc` address and the
`CreateSurfaceEx` surface handle. The branches that select each
failing state test driver memory, not device registers, DMA, or
interrupt state. A physical card running the same driver and runtime
should take the same branches.

Forum reports from physical cards describe the same driver
generation. On a Win98 GeForce2, downgrading from 71.84 to 29.42
made NFS III Direct3D work. On a TNT2 Ultra with 71.84, 3DMark99
and 3DMark2000 returned to the desktop without running tests. A
Win98 GeForce FX run reports a crash to the desktop at the
3DMark2000 default benchmark with 71.84 and a clean run with 77.72
and 81.98. A GeForce2 Ti completed 3DMark2000 on 81.98. None of
these reports gives the buffering mode or the menu symptom in detail.
The Vogons quotes come from search excerpts because the site
refused direct requests.
[Unreal with D3D](https://www.vogons.org/viewtopic.php?t=47394)
· [Bizarre problems with old Nvidia cards](https://www.vogons.org/viewtopic.php?t=28336)
· [GeForce FX driver testing on an Intel 440EX](https://www.vogons.org/viewtopic.php?t=83315)
· [Best driver for GeForce 2 GTS/PRO](https://forums.tomshardware.com/threads/best-driver-for-geforce-2-gts-pro.852078/)
· [3DMark99/2000 results](https://www.voodooalert.de/board/forum/index.php?thread%2F21332-3dmark-99-2000-alle-grafikkarten-alle-plattformen%2F=)

A matched physical-card run with the V7700 32 MiB profile and
ForceWare 71.84 can establish whether the stock driver reproduces
the failure on the card. For NFS III, capture the stock DX5 menu and the
[texture load probe](../../tests/video/nv10_win98_texture_load.c)
results for the DirectDraw-owned and application-owned sources.
For 3DMark2000 1.1, record whether the first Helicopter scene
starts at 1024×768×16 with 16-bit textures, Z16, triple buffering
and hardware T&L. The emulated Win98 DX7.0 trace reaches the
same failure with the optional Pentium III plug-in omitted.

[NVIDIA Detonator 45.23 for Windows 98](https://www.nvidia.com/en-us/drivers/win9x-4523/)
· [NVIDIA ForceWare 66.94 for Windows 98](https://www.nvidia.com/en-us/drivers/win9x-6694/)
· [NVIDIA ForceWare 71.84 for Windows 98](https://www.nvidia.cn/Download/driverResults.aspx/12/1000/)
· [NVIDIA ForceWare 71.89 for Windows XP](https://www.nvidia.com.br/download/driverResults.aspx/1892/br/1000)
· [Celsius methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv10_3d.xml)
· [Image blit methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_blit.xml)
· [Stretched CPU image methods](https://github.com/envytools/envytools/blob/master/rnndb/graph/nv1_ifc.xml)

## Additional observations recovered from the session and traces

The Win98 71.84 and XP 71.89 startup captures show the same PFIFO
setup writes. The table records the driver and firmware values
observed before the register model was added.

| BAR0 offset | Captured transaction | Remaining check |
| --- | --- | --- |
| `002040h` DELAY | Write `000000FFh`. | Retry count clock and effect. |
| `002044h` DMA_TIMESLICE | Write `0101FFFFh`. The Win98 capture also writes zero. | Physical reset state and scheduler effects. |
| `00204Ch` TIMESLICE | Write `001FFFFFh`. The documented timer field is 17:0. | Countdown, reload and arbitration timing. |
| `002080h` DEBUG_0 | Repeated DWORD reads return zero. | Fault assertion, acknowledgement and physical readback timing. |
| `100210h` REFCTRL | VBIOS RMA writes zero, then `80000000h` to enable automatic refresh. | Manual refresh PUT/GET counters and DRAM timing. |
| `680848h` FP_TG_CONTROL | Both Win98 drivers and XP write `20000022h` to disable the digital sync and display-enable signals. Both Win98 3DMark2000 captures and the 71.84 NFS III capture contain the write. | Reset state and bit 13, which the Win98 trace also probes with `00002000h`. |
| `680880h` FP_DEBUG_0 | VBIOS RMA writes `10000000h` to power down the panel clock. | Physical reset state and digital output timing. |

The firmware probes check timing-field readback, the modeled CACHE1
indicator and BAR0/RMA readback of the refresh and flat-panel controls.
After the register changes, the Win98 71.84 stock DX5 menu still loses
artwork and 3DMark2000 still returns to the desktop before the first
scene with triple buffering at 1024×768×16 and hardware T&L.
The ASUS TVR exposes VGA and TV outputs. The flat-panel control writes
therefore target a separate path from the modeled VGA scanout.
[PFIFO register descriptions](https://github.com/envytools/envytools/blob/master/rnndb/fifo/nv4_pfifo.xml) · [PFB register descriptions](https://github.com/envytools/envytools/blob/master/rnndb/memory/nv10_pfb.xml) · [Nouveau flat-panel control](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/dispnv04/dfp.c) · [ASUS V7700 manual](https://dlcdnet.asus.com/pub/ASUS/vga/agp/v7700ti/E879_V7700.pdf)

The raw inputs are `win98-7184-trace.log` and `xp-7189-trace.log`
in the NV15 test workspace. Filter for the eight-digit `off=` field
and retain the access width and the BAR0 or RMA label. A prior NV10
observation can guide the probe design. NV15 needs its own physical
readback before assigning masks or side effects.

The XP inbox Quake III run switched from a dithered 8-bit fullscreen
GDI Generic mode to a 32-bit windowed GDI Generic mode. The timedemo
result in the matrix is from the latter configuration. The Win98
4,472-point run has a score screenshot. The guest later presented
a blank 80×400 text-mode capture and the project could not be
exported from that session. The cause of that display transition
remains unverified.

## Programming reference checks

The [PFIFO worked packet](nvidia-nv15-pfifo.md#dma-packets-and-a-worked-control-example)
was exercised in a scratch firmware probe on the emulated NV15. GET reached
`10h`, REF reached `CAFEBABEh` and the active class read back as `62h`.
The projected triangle and positional and nonpositional light probes
also passed with the native `96h` object. The regular test runner selects
the compatible `56h` object for its lighting options, and the native
lighting checks used a scratch build of those same vectors.

The `--surface2d-notify` fixture uses the Celsius context registers
on NV10 and NV15 for its class `42h` notifier binding assertion.
The NV15 `--notify`, `--notify-method` and `--scaled-notify` probes
also passed.

The `--surface3d-dma`, `--surface3d-format`, `--surface3d-geometry`
and `--surface3d-clip` probes exercise class `93h` on NV10 and NV15,
and class `53h` on TNT. With the corrected fixture, all four
NV15 probes fail on the baseline and pass with the native class
handlers. The geometry probe also tests that a direct write of
`0000A43Fh` to the color pitch register reads back as `0000A430h`.
Before updating the MMIO mask, it reads back as `00000430h`.
The stock Win98 ForceWare 71.84 retest still exits 3DMark2000
before the first scene at 1024×768×16, Z16, triple buffering and
hardware T&L. The stock DX5 NFS III menu still omits artwork.
Neither run logged a blocked PGRAPH method at the reproduced symptom.
