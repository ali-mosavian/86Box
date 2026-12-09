# ATI R100 test matrix: every Radeon 7000 and 7200 behaviour, whether we model it, and which guest case reaches it

`ati-matrix.tsv` lists the behaviours of the Radeon R100 family that the emulator models or ATI's drivers use. It
covers the Radeon 7000 PCI (RV100) and the Radeon 7200 AGP (R100), with one row per behaviour a guest case can pass
or fail on its own. It ties the chip references (`doc/hardware/ati-radeon*.md`) to the guest programs beside it:
`rreg/`, `atiprobe/` and `atidrv/`.

## Columns

| column | meaning |
| --- | --- |
| `id` | block letter and number |
| `block` | `B` bus, memory, clocks, firmware; `V` VGA, CRTC1, scanout, DAC, cursor, PPLL, DDC; `O` overlay; `P` power; `C` command processor; `D` 2D engine; `E` 3D outside the TCL; `T` TCL; `M` MPEG-2 motion compensation and IDCT |
| `boards` | `7000`, `7200`: the boards that have the behaviour |
| `feature` | register field, packet or path, and what it does |
| `status` | see below |
| `source` | manual page (`M6 RRG` and `RRG` are both ATI's Mobility M6 Register Reference Guide), Linux, DDX or Mesa file, ATI driver trace (`7189 trace`, `Cat 6.2 trace`, `XP in-box trace`) or decompiled function, `model` when nothing outside says |
| `unit_test` | the test functions in `tests/video/ati/vid_ati_radeon_test.c` that check it |
| `cases` | the guest cases that reach it, `;` between them |
| `kind` | `reg` (registers), `pm4` (through the CP), `probe` (a Windows probe through ATI's driver), `drv` (an ATI driver run, checked in its trace), `x` (a Linux X, Xv or GL run), `none` |

## Status

- `done`: modelled and checked by a unit test or a guest run. A commit in brackets is the fix; text after `:` says how.
- `closed (N)`: no manual, driver, trace or dump settles more. It is modelled as the text says, and its case reports
  the value as INFO.
- `design`: left out on purpose (CRTC2, TV-out, DVI, video capture).
- `gap`: open.

## Cases

- `rreg-*`: a case of `rreg/`, which drives the chip by register and CP packet with no driver bound (Debian 6.0).
- `MSTAGE 2.1` and the like: a case of a probe in `atiprobe/`, through ATI's Direct3D, DirectDraw or OpenGL driver.
  TEXSTATE.EXE and GLSTATE.EXE check their own frames.
- `drv-*`: a check of `atidrv/` over the trace of an ATI driver doing its own work.
- `drv:<workload>`: a driver workload watched in its trace with no check written yet.
- `= Xn`: row Xn's case covers this row. `win:<name>`: a Windows probe still to write.

## Cells

| Board | OS | Driver | Programs |
| --- | --- | --- | --- |
| 7000, 7200 | Debian 6.0 | none bound | rreg |
| 7000 | Windows 98 SE | Catalyst 6.2 | probes, drv |
| 7200 | Windows 98 SE | ATI 4.13.7189 | probes, drv |
| 7000, 7200 | Windows XP SP3 | in-box 6.14.10.6462 | probes, drv |
| 7000, 7200 | Windows XP SP3 | Catalyst 6.11 | probes, drv |
| 7200 | Windows XP SP3 | ATI 6.13.3276 | probes, drv |
| 7000, 7200 | Debian 6.0 | radeon KMS (Mesa 7.7.1), UMS with DRI1 | x, drv |

## Counts

818 rows: 616 done, 184 closed (N), 17 design, 1 gap (DXVA playback through ATI's driver, which has no guest run).
By kind: 395 pm4, 316 reg, 40 probe, 36 drv, 14 x, 17 none. 53 rows have an `atidrv` check, 10 a self-checking
probe case; 46 still name a driver workload with no check written (POST, DOS, Linux X and a few Windows desktop
paths).
