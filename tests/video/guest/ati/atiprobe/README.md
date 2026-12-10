# atiprobe

Direct3D and DirectDraw guest programs that reach the Radeon R100 through ATI's own Windows drivers. Each probe sets
known state through the API, draws or shows it, holds each case for a while and logs what the driver answered. A
traced run then shows what the driver wrote to the chip for each case, and the frames show what the emulator drew.
The `cases` column of `../ati-matrix.tsv` names the probe and case numbers (`MSTAGE 2.1`) for the rows they cover.

| Program | API | What it sets | Matrix rows |
| --- | --- | --- | --- |
| `MSTAGE.EXE` | Direct3D 7 | Three texture blend stages, stage 2 without a texture, chains that need a third stage | E57, E110-E113, E115-E117, E120, E121 |
| `RSTATE.EXE` | Direct3D 6 | Polygon stipple, line patterns, ROP2, plane mask, texture colour key | E13, E52, E54, E95, E159, E160 |
| `WDEPTH.EXE` | Direct3D 6 | W buffering on every depth format the driver lists | E34, E142, E143 |
| `BUMPENV.EXE` | Direct3D 7 | Environment bump mapping, every bump format | E86, E87, E122-E124, E127 |
| `CUBEENV.EXE` | Direct3D 7 | Cube maps, face layouts, texgen | E98, E102, T45 |
| `VBLEND.EXE` | Direct3D 7 | Vertex blending through the transform and lighting device | T37, T38, T41, T62 |
| `TWEEN.EXE` | Direct3D 8 | Tweening, with its own vertex blending | T39, T40 |
| `LIGHT.EXE` | Direct3D 7 | Directional, point and spot lights in 42 cells (`cells.h`) | T63-T68 |
| `DDOVL.EXE` | DirectDraw | Overlay capabilities and the rectangles UpdateOverlay takes | O2, O4, O12, O26, O31, O33, O37, O43 |
| `TEXSTATE.EXE` | Direct3D 8 | Address modes, anisotropic filtering, and table fog where the driver lists it, each checked in the guest | E66, E70, E71 |
| `GLSTATE.EXE` | OpenGL 1.1 | Smooth lines and polygons, bitmaps, polygon and line stipples, XOR, each checked in the guest | E52-E54, E62, E159, B74, E134 |

Every probe runs on Windows 98 and XP. None uses a C library: kernel32, user32 and gdi32 are linked, ddraw.dll is
loaded at run time and GLSTATE.EXE links opengl32. On Windows 98 GLSTATE.EXE chooses its pixel format itself, as
ChoosePixelFormat gives none after the depth change (its header). Build with `sh build.sh OUTDIR`, which needs
`i686-w64-mingw32-gcc`.

## Running

    PROBE.EXE OUTFILE [HOLD]

- `OUTFILE` gets the driver's caps, then a line per case with its tick and the answers of the calls it made.
- `HOLD` is how many seconds each case stays on screen (default 2, LIGHT.EXE 4).
- The clear colour carries the phase and case number (565 red is the phase, green the case), so a register trace
  can be cut per case. MSTAGE.EXE also puts them in TEXTUREFACTOR.

The emulator runs under `BOX_VIDEO_TRACE=1`. The trace is piped through a filter that keeps the registers a probe
sets and the 3D packets the CP reads. A frame is taken each emulated second.

## Checks

- In the guest (TEXSTATE.EXE, GLSTATE.EXE): each case reads the back buffer and sets it against a reference worked
  out on the CPU, writing PASS or FAIL with the first wrong pixel; the exit status is the failure count's being
  non-zero. `../atidrv` checks the same runs' register writes.
- Registers: each case's writes in the trace, set against the case's state (`../atidrv` for checks over whole
  driver runs).
- Frames: each frame against the case's expected image, from Direct3D's blend, fog and lighting equations. The frame
  checkers, the trace filters and `cells.py`, which writes `cells.h`, are Python. Like nvdrv's checker, they are kept
  with the shared guest runners, outside the tree.

## Before and after the fixes

Each fix's case on the emulator of ec81a1a878 with that fix's behaviour put back (one line each), then as built; ATI
XP 6.13.3276 on the Radeon 7200 for TEXSTATE.EXE, Catalyst 6.11 for GLSTATE.EXE. B74's "before" is ec81a1a878 itself,
its "after" that with the fix.

| Row | Fix | Case | Before | After |
| --- | --- | --- | --- | --- |
| E70 | c126c4a0b3 | TEXSTATE 1.4, mirror once | FAIL 4347 of 8836 pixels (clamped) | PASS |
| E71 | f1ca76eeaa | TEXSTATE 1.3, border | FAIL 7812 of 8836 (clamped, no border colour) | PASS |
| E66 | 12f509f90e | TEXSTATE 2.4, 2.5, anisotropic 2 and 4 | FAIL 868 of 868 (mip level 2 for 1 and 0) | PASS |
| E62 | 8cf6f16ce6 | GLSTATE 1, 2, smooth lines and polygons | FAIL: no partly lit pixel on the line or the polygon edges | PASS |
| B74 | 9a302093e1 | GLSTATE 1-6 under 6.13.3276, read back on the CPU | FAIL 5 of 6: frames scrambled in 8-line bands | PASS |

## Sources

The probes are built from the Direct3D 6, 7 and 8, DirectDraw and OpenGL 1.1 API definitions in the mingw-w64
headers.
DDOVL.EXE keeps the capability lines of the shared compat tools' DDCAPS.EXE. Each later probe is based on the one
before it, as its header says.
