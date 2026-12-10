# NVIDIA NV10/NV15 driver bring-up guide

This guide records how the GeForce 256 (NV10) and GeForce2 GTS (NV15)
models in `src/video/nvidia/` were built from the real VBIOS and Windows drivers:
the lab, the instruments, every issue found by stage and how it was
fixed, the driver bugs that remain, and the results. Register details
are in the [NV15 reference](nvidia-nv15.md) and [NV10 notes](nvidia-nv10.md).
Scores, traces and evidence are in [NV15 validation](nvidia-nv15-validation.md).

## 1. The boards

The register map, architecture and programming sequences are in the
[NV15 reference](nvidia-nv15.md#the-chip).

| Board | PCI ID | VBIOS | Model |
| --- | --- | --- | --- |
| ASUS V6600 SDR | `10DE:0100` rev `10h` | 2.10.01.04 | `nv10_asus_v6600` |
| ASUS V7700 TVR 32 MiB DDR | `10DE:0150` rev `A3h` | 2.15.01.13 | `nv15_asus_v7700_tvr` |

## 2. Lab

```text
 +------------------------------ guest -------------------------------+
 | AOpen AX6BC: 440BX, AGP 2x                                         |
 | Pentium II Klamath 300 MHz or Deschutes 450 MHz, 64-256 MiB        |
 | RAM-backed IDE disk, real VBIOS dump in the AGP slot               |
 +--------------------------------------------------------------------+
 host: 86Box-headless, SDL3 Gfx3D on Vulkan (RTX 3090), OpenGL, CPU
```

```text
 Win98 SE (installed on VGA)
  +-- DirectX 7.0   -- Detonator 45.23 | ForceWare 66.94 | ForceWare 71.84
  +-- DirectX 8.1   -- Detonator 45.23 | ForceWare 71.84
  +-- DirectX 9.0c  -- Detonator 45.23 | ForceWare 71.84  (+ Oct 2006 libraries)
 XP SP3 (installed on VGA), DirectX 9.0c
  +-- inbox 5.6.7.3 | ForceWare 71.89 (+ June 2010 D3DX9 CABs) | Detonator 45.23
 NV10: Win98 Detonator 3.68 -> 45.23, ForceWare 71.84; XP inbox, ForceWare 71.89
```

| Item | NV notes |
| --- | --- |
| Driver choice | The INF must name the PCI ID. 71.84 `NVAGP.INF` maps `DEV_0150` to its `NV10` section. XP 72.14 omits `DEV_0150`, and Release 75 drops GeForce2 GTS. |
| Win98 install | `BOOTLOG.TXT` shows NVMINI, NVCORE and NVDISP. On DX7.0 and 8.1, 71.84's first reboot stops: boot Safe Mode once, then normally. |
| XP install | Install ForceWare from the VGA boot option. The full June 2010 redistributable hits an illegal instruction in XACT on a Pentium II; install the D3DX9 and D3DCompiler CABs only. |
| 3DMark2000 | Its InstallShield preparation stalls; extract the cabinet and run the executable. Omit the optional Pentium III plug-in (section 4.8). |
| Guest probes | `tests/video/nv10_win98_*.c`, built as described in [NV10 notes](nvidia-nv10.md#bring-up-sequence). |

## 3. Instruments

| Tap | Where | Line |
| --- | --- | --- |
| PCI config by byte lane | `pci.c` | `PCI CFG W 01:00.0 off=4c len=1 byte=02` |
| AGP aperture and GART | `agpgart.c` | `AGP W addr=e80fd480 phys=083fd480 size=4 value=00048300` |
| INT 10h call and return | `386_common.c` | `INT10 CALL return=CS:EIP ax=4f02 ... vm=1`, `INT10 RETURN ...` |
| BAR0, BAR1, RMA | `vid_nv_device.c`, `vid_nv_vga.c` | `NV MMIO W BAR0 off=00400720 size=4 value=00000001` |
| PFIFO methods | `nv4_fifo_enqueue` | `NV PFIFO W ch=1 subch=6 method=0dfc value=00000005` |
| Bus-master DMA | `nv4_bus_read*/write*` | `NV DMA R addr=083fd480 size=4 value=00048300` |
| Interrupt line | `nv4_update_irq` | `NV IRQ INTA level=1 pending=01000000` |
| Rejected methods | `NV4_TRACE=errors` | `NV4 PGRAPH BLOCKED class=96 ... method=0e00 data=...` |
| PGRAPH errors | `NV4_TRACE=errors` | `NV4 PGRAPH ERROR nsource=00000002 addr=0000410c data=00000002`, `NV4 PGRAPH MISSING_HW addr=... data=...` |

- `BOX_VIDEO_TRACE=1` enables all taps from power-on and turns off DMA
  and AGP fast paths so nothing bypasses the log. `NV4_TRACE=1` adds
  every register, CACHE1, RAMFC and context event for short runs.
- The PCI, AGP and INT 10h taps are core code, built only when CMake is
  configured with `-DGPU_TRACING=ON`. The board's own taps are always built.
- INT 10h returns are matched to calls by CS:EIP and SS:SP. Far calls
  into the ROM are not traced; use the debugger.
- `tests/video/nv4_bios_smoke.py` boots the real VBIOS with a small test
  OS. One flag per feature (`--nv10`, `--nv15`, `--celsius-*` ...).
  `--video-bus-trace` with `--agp-cap`, `--m2mf-copy`, `--nv15-flip-index`
  or `--vblank-irq` checks each tap.
- Driver internals: decrypt `NVDD32.DLL` (section 5), then use the GDB
  stub and an EIP-attributed bus log, as described in
  [Guest driver analysis](nvidia-nv15-validation.md#guest-driver-analysis).

## 4. Stage by stage

### 4.1 Firmware and POST

Flow: [Reset to POST](nvidia-nv15-bus.md#reset-to-post).

| Seen | Cause and fix | Probe |
| --- | --- | --- |
| ROM stops at its framebuffer-size check | Model PFB `10020Ch`, read through RMA | default `--nv10` / `--nv15` run |
| Drivers look for AGP and a large BAR1 | AGP 2.0 capability at `44h` behind PM at `60h`, 128 MiB BAR1 | `--agp-cap`, `--bar1-aperture` |
| 3.68 writes `00101130h` to the DAC | PRMDIO aliases the VGA DAC; RGB565 and 8-bit DAC bits | `--dac-alias`, `--dac-width`, `--rgb555-scanout` |
| PBUS write to `180Ch` lost | Route it to PCI latency at config `0Dh` | `--pbus-pci-latency` |
| Aligned BAR0 dword read split into bytes | One 32-bit transaction | `--ptimer-write` |
| VBIOS writes REFCTRL and panel controls | Keep the refresh enable and flat-panel fields | `--board-controls` |

### 4.2 Driver load and the first desktop

Flow: [Driver bring-up](nvidia-nv15-bus.md#driver-bring-up-of-the-bus-and-engines), [Commands](nvidia-nv15.md#commands-channels-objects-classes-and-methods), [Notifiers](nvidia-nv15-pgraph.md#notifiers), [Interrupts](nvidia-nv15-pgraph.md#interrupts-and-error-handling).

| Driver / OS | Seen | Cause and fix | Probe |
| --- | --- | --- | --- |
| 3.68 Win98 | Black after NVDISP. The PC loops on a notifier. | The TNT model read RAMFC+`08h`, the NV10 reference counter, as the DMA instance. NV10: instance at `0Ch`, 32 channels, per-channel REF, non-increasing packets, method `0050h`. | `--fifo-noninc`, `--fifo-ref` |
| 3.68 Win98 | Context-switch loop | NV10 context registers at `400144h`–`400160h`. Trap address holds subchannel and channel. | context probes |
| 3.68 Win98 | First GDI clear unbound | PGRAPH resolves the surface handle and sets CTX_A bit 25. | surface, fill probes |
| 45.23 Win98 | Waits on `DMA_CTL` bit 31 | Load the DMA context before the first fetch. | `--fifo-empty-context` |
| 45.23 Win98 | Class `5Ch`/`5Dh` surface and clip binds stall | Bind natively instead of trapping to software. | `--line-surface`, `--solid-triangle-setup` |
| 45.23 Win98 | Software-object trap mishandled | `PULL1` at `3254h` reports the trapped subchannel's engine. | `--cache-pull-engine` |
| 71.84 Win98 | Stale `0104h` after reset | PMC bit 8 and 12 pulses reset PFIFO and PGRAPH. | `--fifo-reset`, `--graph-reset` |
| 71.84 Win98 | Polls `3230h` with GET = PUT | Publish the DMA context when the pusher fetches it. | `--fifo-dma-context` |
| 71.84 Win98 | Polls TIME_LOW after PMC `FFFEFEFFh` | PTIMER keeps counting; 56-bit counter, alarm at `9420h` to PMC bit 20. | `--ptimer-pmc-reset`, `--ptimer-alarm` |
| 71.84 Win98 | DirectDraw lock waits 10 s on a notifier | NOTIFY in NSOURCE, latched TRAPPED_ADDR/DATA, ARMED cleared at `400718h`. Any method completes an armed notifier. | `--notify-event`, `--notify-method` |
| 71.84 Win98 (NV10) | NVDISP exception `0E` at `0337:6E5B` | Null display head. Windows recovered 640×480×16 on the next boot. Not changed in the model. | — |
| XP inbox | Bugcheck `D1` during install | `DMA_CTL` VALID never set for PIO channels, then the PTIMER alarm queued a DPC to a null target. | `--pfifo-reset-ready` |
| 66.94 Win98 | Stops before the desktop | Class `61h` ARGB copy into a raw Y32 surface. | `--xp-2d-formats` |

### 4.3 2D and GDI

Objects and sequences: [2D object programming](nvidia-nv15-2d.md).

Each class was added when a driver first used it, with a pixel probe.

| Seen | Fix | Probe |
| --- | --- | --- |
| XP repaints black or partial | Class `8Ah` paired uploads, `64h` palette, `5Fh` Y8 and 32-bit rows | `--xp-2d-formats`, `--ifc-premult` |
| XP desktop colors | Class `44h` pattern formats, class `72h` BETA4 | `--pattern-formats`, `--beta4-notify` |
| GDI lines wrong | Packed 16-bit and signed 32-bit lines, exclusive end | `--xp-gdi-line`, `--xp-gdi-line32` |
| 45.23 GDI on NV15 | Class `66h` stretched upload with clip | `--sifc-stretch` |
| DxDiag Display tab | Class `65h` ARGB to Y32 | `--ifc-y32` |
| Fullscreen D3D2 GDI stall | MMIO restores of surface base and limit | `--surface2d` |
| NFS III and 3DMark splash | ROP3 on Y32, inactive chroma key | `--fill-y32-rop`, `--blit-chroma` |
| Quake III textures | Swizzled `7Bh` uploads, three PFB tile regions | `--scaled-swizzled-*`, `--pfb-tile-address`, `--tiled-blit` |
| DMA copy past its limit | Notifier status `4000h`, no writes; restore registers | `--m2mf-protection`, `--m2mf-context` |
| NV15 blits | Class `9Fh` with clip and surface | `--nv15-blit` |
| Cursor and overlay | 16-bit VRAM cursor, YUY2 overlay latched at vblank | `--nv10-cursor`, `--pvideo` |

### 4.4 DirectDraw and flips

Flow: [Flip indices](nvidia-nv15-pgraph.md#flip-indices), [Scanout and flips](nvidia-nv15-display.md#scanout-start-flips-and-vblank).

| Seen | Cause and fix | Probe |
| --- | --- | --- |
| Fullscreen DirectDraw hangs (both OSs) | `40071Ch` write must advance the Celsius display index | `--nv15-flip-index` |
| XP OpenGL hangs at the first swap | Class `9Fh` `0134h` advances the 2D display-read index | `--nv15-blit` |
| Desktop corrupt after a D3D8 run | PCRTC CONFIG used the TNT's bit 2. Celsius selects HSYNC start with bit 1. | `--scanout-hsync` |
| NFS III menu bands | A START write after vblank begins must reach the next frame | `--celsius-deferred-flip --celsius-hsync-flip` |
| XP D3D8 cube black (deferred host) | Sync the host buffer at the vsync latch, not at the write | `--celsius-deferred-flip` |

### 4.5 Direct3D and DxDiag

Flow: [Celsius 3D](nvidia-nv15-celsius.md), [Context switching](nvidia-nv15-pgraph.md#context-switching).

| Seen | Cause and fix | Probe |
| --- | --- | --- |
| Hardware T&L geometry off screen | Viewport bias of −2048; clip from `0200h`/`0204h`, not class `19h` | `--celsius-xrgb-target`, `--celsius-clip` |
| NFS III wheels show through the body | Bypass depth was divided by W twice | `--celsius-passthrough-depth` |
| Hometown geometry and lines | Eye-plane clipping, line strips | `--celsius-eye-clip`, `--celsius-line-strip` |
| T&L probe vertices shifted | Paged vertex offset added the `0100h` adjust twice | `--celsius-paged-array` |
| First D3D device traps `072Ch`–`0734h` | Software methods: ISR writes lighting context through PIPE DATA | `--celsius-software`, `--celsius-pipe` |
| NFS III menu vertex layout lost | Rebuild component counts from transform word `653Ch` | `--celsius-pipe-components` |
| Depth written with test disabled | Gate zeta layout and writes on depth-test enable | `--celsius-depth-disabled` |
| 3DMark2000 lighting | Positional lights | `--celsius-local-light` |
| Driver busy-waits | PGRAPH busy timed from the PLLs | `--pgraph-timing`, `--celsius-timing` |
| XP cube texture | Opaque X1R5G5B5, textures across noncontiguous pages | `--celsius-xrgb1555-texture`, `--celsius-dma-texture` |
| NV15 render targets | Class `96h` and `93h`, full surface pitch | `--nv15-celsius-class`, `--surface3d-geometry` |
| 3DMark hang after the first draws | Z24S8 depth in the upper 24 bits; stencil operations | `--celsius-depth24`, `--celsius-stencil` |
| Fog, lines, points, quads | Linear and exponential fog, loops, point size, quads and fans | `--celsius-fog`, `--celsius-line-loop`, `--celsius-points`, `--celsius-polygons` |

### 4.6 Quake III and OpenGL

| OS / driver | Seen | Cause and fix | Probe |
| --- | --- | --- | --- |
| Win98 45.23 | Startup traps `1638h`–`1644h` | Same software-method path as `072Ch` (section 4.5) | `--celsius-software-window` |
| Win98 45.23 | Chroma and IFC setup | Class `57h` notifier DMA, class `8Ah` paired uploads | `--chroma-notify`, `--ifc-paired` |
| Win98 45.23 | Texture upload wrong | Class `7Bh` swizzled uploads into class `52h` surfaces, pitch and clip | `--scaled-swizzled-pitch` |
| XP inbox | GDI Generic only | The inbox INF installs no ICD. Not an emulator bug. | — |
| XP 71.89, Klamath | ICD picks `forceSW` | BAR0 write-combined ranges used all eight variable MTRRs, so the AGP mapping failed. Deschutes has PAT. Guest CPU choice. | WGL probe |
| XP 71.89, Deschutes | Hang at the first SwapBuffers | Class `9Fh` `0134h` display-read index (section 4.4) | `--nv15-blit` |

### 4.7 Need for Speed III

| OS / driver | Seen | Cause and fix | Probe |
| --- | --- | --- | --- |
| Win98 71.84 | Black screen | DirectDraw lock waits on a notifier event (section 4.2) | `--notify-event` |
| XP 71.89 | Stall in an inline draw | The driver rewrites a trapped CACHE1 entry and rewinds GET. Keep the rewrite, and treat GET = PUT after a refill as full, not empty. | `--cache-pull-engine` |
| Win98 71.84 patch 1.6.1 | Gray scene with fog on | Fog mode `0800h` takes its distance from RHW, not the unused vertex fog value | `--celsius-fog` |
| Win98 45.23 | Horizontal menu bands | Late PCRTC START latch (section 4.4) | `--celsius-hsync-flip` |
| Win98 66.94, 71.84 | DX5 menu artwork missing | Driver bug (section 5) | `nv10_win98_texture_load.c` |
| Win98 71.84 DX8 | 25-triangle batch not drawn | ForceWare's SSE-gated workspace is absent on a Pentium II. Driver issue; 45.23 and hardware vertex processing draw it. | `nv10_win98_draw_batch.c` |

### 4.8 3DMark2000

| Seen | Cause and fix | Probe |
| --- | --- | --- |
| NaN coordinates, exit | Optional Pentium III plug-in leaves MMX state without `EMMS`. Omit it. Not an emulator bug. | interpreter + SoftFloat check |
| Rejected indexed draws in Fill Rate | Context-restore gaps, fixed in turn: vertex DMA instance at `400F4Ch`; staged PGRAPH method before PFIFO; depth precision from the restored color format; blend bundle `400E80h`; texture bundle `400E14h`; combiner words `400E40h`–`400E6Ch` | `--celsius-array`, `--celsius-depth16`, `--nv15-register-combiner` |
| XP Helicopter loops forever | Triangle walker converted an out-of-range coordinate before clipping | coverage clamp regression |
| Host Vulkan validation error | Texture upload offsets must be 8-byte aligned in the staging queue | upload alignment regression |
| Win98 71.84 exit with double or triple buffering | Driver bug (section 5) | retained-primary Direct3D 7 probe |

### 4.9 Host GPU and speed

```text
 +--------------- src/video/nvidia ---------------+     +------- gfx3d -------+
 | PGRAPH draw: vertices, state, target           |     | software: threads,  |
 |   vid_nv_gfx3d.c bridge ------------------------+---->|   compiled rows     |
 | guest VRAM read -> sync touched range <---------+--+  | or Vulkan, Metal,   |
 +------------------------------------------------+  |  | OpenGL: Morton,     |
                                                     |  | tile maps, combiner |
                                                     +--+ readback            |
                                                        +---------------------+
```

- Every draw goes through gfx3d. The backend is chosen once per board:
  `NV15_GFX3D` names it (`software`, `vulkan`, `metal`, `opengl`);
  unset, gfx3d picks the host GPU. Recorded or replayed inputs draw in
  software. Name the backend when recording a score.
- Speed-ups came from batching triangles, worker threads and compiled
  rows in the software pipeline, keeping blits on the GPU, limiting
  readback (5,181 to 1,523 per run) and skipping idle surfaces in
  vertex DMA lookups (8M lookups: 0.53 s to 0.19 s). On the GPU a
  Quake III frame replay went from 430 ms to 22.8 ms.
- A texture unit 1 draw with unit 0 disabled feeds a zero texel to the
  disabled stage.

## 5. ForceWare 71.84 driver bugs

Two Win98 ForceWare 71.84 failures remain. Detonator 45.23 passes both.
Both follow driver state chosen by DirectDraw inputs, traced with the
method in [Guest driver analysis](nvidia-nv15-validation.md#guest-driver-analysis).

**NFS III DX5 menu artwork** (also 66.94):

```text
 app                 DirectDraw           NVDD32 71.84                 allocation
 ---                 ----------           ------------                 ----------
 CreateSurface ----> CreateSurfaceEx ---> build record A (00510010h)   6Ch=A 70h=A
 SetSurfaceDesc ---> CreateSurfaceEx ---> rebuild: record B (app buf)  6Ch=A 70h=B
   (no card access during this call)
 Texture2::Load ---> Blt ---------------> parameters: vtable[2Ch]() is
                                          xor eax,eax -> source = 6Ch = A
                                          CPU copy reads the old buffer  -> 003Ch
```

Card reads before the copy are FIFO GET, the fence `REF` and notifier
waits. None feeds the source choice.

**3DMark2000 with double or triple buffering:**

```text
 3DMark2000         DirectDraw          NVDD32 71.84                groups
 ----------         ----------          ------------                ------
 windowed primary-> handle 1 ---------> register P in slot 1        G1+28h = P
 fullscreen chain-> CreateSurfaceEx --> reuse P (descriptor 28h bit 2)
                                        move P to G2: handle != 0,
                                        so G1+28h is not cleared    G1+28h = P
 more surfaces ----------------------> G1 references fall 4 -> 2
                                        G1 release: [P+18h] = 0     P group null
 SetRenderTarget --------------------> validate P at B0196990h      fault, exit
```

The move and release read driver memory. The reuse decision before them
is not yet traced to its inputs. Forum reports from physical cards show
the same driver generation failing these applications; a matched
physical-card run remains the final check.

**Decrypting `NVDD32.DLL`.** The driver encrypts most of its code on disk
and decrypts it in `DllMain`. Reimplementing the entry stub's loop
reproduces that offline. The stub's first `mov eax,[moffs32]` gives the
table header.

```text
 table walk (all versions)
   entry = FFFFh  -> done          entry = FFFEh -> skip ahead by a dword
   entry = length -> decrypt one block, then skip a plain 4-byte relocation gap

 45.23         table at header+4    block XOR (length & FFh)
 66.94, 71.84  table at header+8,   block >= 6 bytes: key = first dword,
               table itself         chained byte, word, dword XOR keyed by
               encrypted            rotating the key through carry,
                                    first dword restored as key ^ 'DRUN'
                                    block <= 5 bytes: XOR AAh
```

The decrypted 71.84 image matches a live memory dump except the import
table, run-time data and one 9.5 KB function at `B0133010h`, which has
a second layer the driver removes at run time.

## 6. Results

| Guest | Driver | DxDiag | NFS III | Quake III `four` | 3DMark2000 |
| --- | --- | --- | --- | --- | --- |
| Win98 SE, DX9.0c | Detonator 45.23 | DirectDraw, D3D 7/8/9 | Hometown race | 47.7 FPS | 2,762 (1024×768×16, triple, T&L) |
| Win98 SE, DX9.0c | ForceWare 71.84 | DirectDraw, D3D 7/8/9 | Menu art missing | 63.4 FPS | 4,472 single buffer (640×480×16); exits with double or triple |
| Win98 SE, DX7.0 | ForceWare 66.94 | DirectDraw, D3D | Menu art missing | 63.3 FPS | — |
| XP SP3, DX9.0c | inbox 5.6.7.3 | DirectDraw, D3D 7/8/9 | Hometown, 22 KPH | 1.4 FPS (GDI Generic) | 2,402 (1024×768×16, triple, T&L) |
| XP SP3, DX9.0c | ForceWare 71.89 | DirectDraw, D3D 7/8/9 | Hometown, 51 KPH | 84.0 FPS | 4,037 (640×480×16, triple, T&L) |
| XP SP3, DX9.0c | Detonator 45.23 | — | — | 84.1 FPS | — |

Quake III ran at 640×480: Win98 on a 300 MHz Klamath, XP on a 450 MHz
Deschutes. The Win98 45.23 result came from an earlier build. XP RTM or
SP1 with DirectX 8.1 still needs an image.
