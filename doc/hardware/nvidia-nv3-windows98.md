# Graphics card emulation bring-up

The [NV3 and NV3T technical reference](nvidia-nv3.txt) documents hardware
and BIOS behavior. Section 9.12 covers NVIDIA 3.37 setup, boot, 2D and 3D.

Use a real board ROM, the vendor's Windows driver, and a game that uses
hardware rendering. Advance only when the current stage has an observable
pass. Keep one known working graphics adapter as a control.

## 1. Make the boot reproducible

- Record the board, bus, PCI IDs, revision, VRAM, ROM and driver hashes,
  emulator revision, and renderer. Match the ROM's PCI image header and the
  driver's INF to the emulated board.
- Clone a stopped guest with its configuration, NVR and ROM overrides. Keep
  a pre-driver image and a post-install image. Use logged normal boot and
  check the screen after each restart. Run Safe Mode or stock VGA on a
  separate clone to check that the same Windows image can reach Explorer.
- Use the emulator's debug socket, screenshots, and emulated timestamps.
  Verify the expected screen before injecting keys or measuring anything.

## 2. Trace the ROM

- Validate the option ROM header, checksum, PCI data and entry jump.
  Disassemble from the actual entry and follow POST through its register
  writes. Read back the mapped ROM and the installed INT 10h vector at
  `0000:0040`. Keep a record of the PCI BARs and legacy VGA decode.
- Trace INT 10h at both the caller and the ROM. Include V86 reflection
  and direct far calls. Pair entry and return and record registers, flags,
  and any returned buffer. Compare probe, mode, pitch, depth, clock and
  framebuffer address with what the driver reads and what scanout uses.
- **Pass:** firmware POST works and the guest can set a mode, draw a
  known pattern, and read it back.

## 3. Follow the vendor driver into Windows

- Start with BOOTLOG.TXT. Disassemble VxDs as LE, display DRVs as NE and
  32-bit HALs as PE. Resolve relocations and find the runtime entries from
  code signatures or selector bases on each boot. Break before the
  detection, enable, or mode path. Decode INT 20h VxD service IDs and record
  the branch that consumes each BIOS or PCI result.
- Trace physical mapping arguments and return values. Translate the
  driver's actual selector or linear address back to physical space.
  Verify that it reaches the expected BAR, register alias or VRAM page.
  Check the test instrument by reading a known register through the same path.
- At a stall, capture the waiting PC and the value or event it expects.
  Correlate PCI, I/O, MMIO, FIFO, DMA notifier and IRQ activity. Compare
  command output in VRAM with the displayed frame. Reduce the first wrong
  result to a regression that fails before the fix. Reboot a fresh clone
  after each fix.
- **ATI example:** ATIR3.VXD checked the I/O base returned by INT 10h
  A012h with two scratch-register writes. ATIR3.DRV then exposed the
  protected-mode selector, mode-table and pitch gaps. Tracing VMM
  `_MapPhysToLinear` showed why a missing table pointer gave physical
  `62A00000h` instead of BAR0 `E0000000h`. A later FIFO poll exposed
  the missing register alias in the upper half of the aperture.
- **Pass:** normal boot with the vendor driver active, a visible desktop,
  input response, a mode switch, and a correct 2D repaint.

## 4. Verify hardware DirectX

- Use DxDiag's Display tab. Run DirectDraw and the Direct3D hardware test
  one dialog at a time. Save screenshots of moving output and confirm
  hardware submissions. Record the actual host backend and any fallback.
- If a hardware test is black, replay a short register stream into the core.
  Compare replay VRAM, live VRAM, and scanout. Trace target, pitch, clear,
  flip, VBLANK and presentation order. On ATI, replay drew the cube while
  the live driver cleared the frame after VBLANK but before presentation.
  Presenting the finished frame before that interrupt fixed the test.
- **Pass:** visible output on each backend being claimed. Keep software and
  host GPU results separate.

## 5. Run a real game

1. Put the game and its required media in the verified Windows clone.
   Record the patch, renderer setting, resolution, depth and VRAM.
   For the historical NFS III run, the patched game was in `C:\NFS3`.
   Set `ThrashDriver=dx5` in `nfs3.ini` for the ATI reference.
   Run `C:\NFS3GO.BAT` once from Start → Run, or let its Startup
   copy launch it. The launcher changes into `C:\NFS3` and starts
   `nfs3.exe`. Two copies corrupted the shared buffers.
2. Wait for the intro or press Esc once. Dismiss prompts as they appear.
   Use arrow keys to select Single Race, verify the Race button is
   focused, then press Enter. Capture the menu, the grid and an active
   race. The old 86Box script sent Enter twice, Down 12 times, Up twice
   and Enter. That sequence sometimes landed in Options. Screenshot
   checkpoints and wall-clock input waits made the successful runs repeatable.
3. Start at 640×480. Check the card's reported VRAM and the actual
   surface allocations before debugging an allocation failure. The ATI
   reference used 8 MiB. Record colour and depth buffer bases, pitch,
   texture addresses, renderer decisions, and targeted register writes.
4. Compare screenshots, VRAM and traces at the **same race time** across
   builds and backends. Sample long enough to catch delayed corruption.
   Count displayed flips per emulated second and report emulated seconds
   per wall second separately. Repeat A/B in reverse order with the same
   scene. Drop runs that landed in Safe Mode, Options, an install prompt,
   or on a black screen before the race.
5. **Pass:** a textured menu, a correct sustained race and a working HUD
   on the requested backend. Verify audio and the intro separately if
   those are in scope. Record the exact game and driver settings.

### How the ATI NFS III gaps were isolated

| Symptom | Check that isolated it and result |
|---|---|
| Depth allocation failed | Mode trace showed a saved 1152×864 mode. Lowered to 640×480. The failing run's colour depth was unconfirmed. Separately, 4 MiB gave white menu quads at 32 bpp in 86Box. Restoring the reference 8 MiB made them render. |
| Striped menus and trails | Dumped textures from VRAM, re-resolving the aperture after reboot. Traced S/T/W, mip offsets and blend state. Unprogrammed smaller mip levels sampled the front buffer. Sampling the programmed level removed stripes. Multiplying texture alpha by interpolated alpha removed title trails. |
| Washed-out race | Traced triangle register bursts and 32-byte Direct3D vertices. The DX6 path submitted zero diffuse RGB and fog-colour specular values. Switching only to DX5 produced correct road, car, sky and HUD. The DX6 root cause stayed open. |
| Slow race | Counted full syncs, GPU upload/readback and target changes. Retaining GPU copies, syncing scanout only, and routing fills and minimap lines through the GPU removed repeated full syncs. The line fix took the 86Box race from 0.69× to 0.94× real time. Further A/B tests isolated predictor and pixel-access costs. |
| White sky band late in a race | Logged fills, draws, syncs and both target offsets. A fill could clear the wrong retained GPU copy. Replayed two targets in a CPU/GPU comparison and fixed selection and stale-copy refresh. Before the fix, 3 of 8 screenshots showed the band. Afterward, 24 of 24 were clean through 4:50. |
| Suspected frame-rate cap | Counted real flips with the car at the grid. Both PII 300 and 233 were near 20 fps in emulated time at 60 Hz. Guest profiling found DirectDraw polling, consistent with one new frame per three refreshes. Final host throughput was about 0.99× in the measured ATI run. |
| Black intro | Compared the same guest on both Rage Pro implementations. Sampled screenshots, VRAM and register writes through the intro and got no drawing on either. The movie file was present. The ATI driver exposed RGB555 and `dxati.inf` supplied neither `ColourWeight16` nor `Five6Five`. The transcript proposed an A/B test with `Five6Five=1` under `[display]` in a disposable guest. Record the actual surface masks and movie frames for both runs. The independent 320×240 YUY2 Media Player overlay test reproduced and verified the overlay fix. |

## 6. Audit the hardware the game did not exercise

Cross-check the matching register manual, ROM, vendor driver, reference
emulator and current code. Split the review by bus/PCI, VGA/CRTC/PLL,
2D/FIFO, 3D/textures and multimedia. For each gap, record the register or
method, variant, source, current behaviour, minimal repro and status.
Verify questionable manual fields against the original bit diagram.
Prioritize missing behaviour that affects the guest, then untested
hardware functions. Add a failing-first regression for each diagnosed
defect. The ATI audit found additional scaler, paging, cursor, IRQ, PCI,
texture and bus-master gaps even after the game raced correctly.

## Current NV3 checkpoint

The Creative CT6730 profile uses the supplied `creative-ct6730.vbi`,
BIOS 1.72.3D, and NVIDIA's 3.37 AGP driver target `12D2:0018`. The mapped
ROM matched the file and its INT 10h vector was `C000:020F`. The trace
found NV3.VXD and NV3RM.VXD control entries at LE object 1 offsets
`DE50` and `56AEF`. After both received control `03h`, the ROM accepted
VBE mode request `AX=4F02h BX=4003h` and returned `AX=004Fh`.
NV3RM later wrote `0180h` to CACHE1 GET and read `0080h`. Preserving the
ZX phase bit fixed that recovery loop. A fresh trace then showed USER.EXE
finishing Display Resources. Moving the inherited NFS III launcher out
of Startup on a clone exposed a working normal desktop. Ctrl+Esc opened
the Start menu, and DxDiag 6.1a identified NVIDIA driver 4.11.01.0337.

For a distorted boot splash, compare the raw guest frame and trace VGA port
reads before the driver loads. Standard CRTC reads at `3D5h` returned `FFh`,
so Windows preserved the wrong scan and addressing bits. The color CRTC
ports also responded in monochrome mode and misled the BIOS display probe.
Fix both readback and port decoding. The splash smoke test caught the
original 640×800 frame and passed with the full logo at 640×400.

The original hardware cube test stalled in NV3DD32 at linear `B00B1FCDh`,
polling a notifier's final byte for a change from `FFh`. The HAL had enabled a 300-byte CACHE1 DMA buffer at GET `180h`,
page-table base `9888h` and PCI target 2. The port now fetches and decodes
those packets through CACHE1 and signals completion. The fetch and page
retry regressions failed on the storage-only implementation. All 40 core
tests passed after the change. DirectDraw's primary-surface, back-buffer
and fullscreen tests passed. Direct3D then submitted valid triangles
but displayed black. NVIDIA sent a vertex fog byte of zero for no fog.
The port inverted its meaning. Correcting the fog conversion made the
hardware cube visibly rotate. The hardware-cube smoke test fails on the
pre-fog build and passes on the corrected build.

For NFS III Modern Patch 1.5.3, trace `EnumDisplayModes`, the game's
mode table, `SetDisplayMode` and `CreateDevice`. NVIDIA enumerates RGB555
with 16 bits of storage. The game labels it 15-bit and requests 640×480×32
despite `Use32bitModeInMenu=0`. Its Direct3D HAL rejects the surface
with `88760091h` (`DDERR_INVALIDPIXELFORMAT`). The trace found
a second 32-bit request when a race starts. [DirectDraw error definitions](https://sources.debian.org/src/wine/0.0.20000109-3/include/ddraw.h)

Use `ThrashDriver=dx5` and `Use32bitModeInMenu=0`. Set `NoMovies=1`
for repeatable race setup, or `NoMovies=0` to exercise the intro. In a
disposable game copy, the two edits below let the game select RGB555
in both places. They apply to `drivers\dx5\dx5a.dll` with SHA-256
`3b75c8448c6a4ad2d0d7d4b74c986243b2475f47fea878e72002567b973c8c84`.
Preserve the original. The edits affect only the game's renderer.

| File offset | Original bytes | Replacement | Effect |
|---|---|---|---|
| `0x0C25` | `B9 0F 00 00 00` | `90 90 90 90 90` | Keep RGB555 at 16 bits in the game's mode table. |
| `0x1A96` | `B8 06 00 00 00` | `31 C0 90 90 90` | Skip 32-bit surfaces in the game's mode enumeration. |

For this NFS III build, test the two affected instructions on the actual
VM disk before a game run. From the checkout, run
`python3 tests/video/nv3_win98_nfs3_smoke.py --image /path/to/c.img`.
Either missing fix fails independently. The Quake III guest had the
original DLL and reproduced the black screen with an hourglass. The
same guest with both fixes reached the intro and menu.

On a fresh profile, launch the game, accept One Player, Single Race and
the player name. Move to the bottom row and confirm Race is highlighted
before pressing Enter. Let the Hometown countdown finish and hold Up.
The Creative profile rendered the track, HUD, mirror and minimap,
reached 90 KPH and kept drawing at 26.8 seconds of race time. With movies enabled, the intro showed
multiple video frames, including the Dolby logo, and Esc returned to
the menu. Desktop and hardware cube smoke tests passed on both the
Creative 128ZX and the RIVA 128 PCI profiles. Both also passed the
Hometown acceleration smoke test.

The game checks uncovered Morton texture addressing, texture and vertex
alpha, source alpha override, screen-depth ordering, NV3 texel
centres, and perspective weighting applied twice. Core regressions
cover each. DMA and GDI regressions verify that operations can leave
unrelated triangles queued. OpenGL tests check fresh system textures
without a framebuffer readback and distinct cache entries for textures
staged through the same scratch buffer.

Run `ctest --test-dir build -R '^(NV3.Core|Gfx3D.OpenGL)$'` from the
checkout. Use the desktop and hardware-cube smoke scripts with prepared
Windows fixtures. Run the NFS III smoke script from the Hometown grid
to check visible race detail and a response to acceleration. The NV3
suite has 63 core cases. For Quake III, count full-screen presentation
blits and compare guest time, wall-clock FPS and frame-time p95. See §§9.8–9.10
in the unified reference for the exact timedemo and live-map settings.

For real-time Quake III on the CT6730, use the 3.37 ICD, a 166 MHz
Klamath, 128 MB, SB16 PnP, and the 640×480 lean audio profile in §9.9.
On the tested M3 host, use the tuned Release build in §9.10 and normal
emulator timing. Set `cg_draw3dIcons 0` and `cg_shadows 0`, then launch
with `+set timedemo 0 +set com_maxfps 36 +map q3dm1`. Arena Gate held
about 36 FPS with sound enabled, both solo and with one bot.

The Arena Gate frame-rate data predates guest-time PGRAPH timing. See §9.11
for the engine clock, VRAM bandwidth budget and completion regressions.

The procedure draws on the DOSBox-X and 86Box ATI bring-up. Key fixes include
`fa5febd3c` (VBLANK presentation), `fd8664df5` (mip sampling),
`e681021f2` (alpha), `eec43aea8` (sync), `c0f52a60d` (minimap),
`e30743be8` and `d715e70e8` (GPU copies), and `6e72bc8d1` (overlay).
