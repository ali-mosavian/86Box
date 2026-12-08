# NVIDIA test matrix: every NV3-NV15 feature, whether we model it, and which guest case reaches it

`nvidia-matrix.tsv` lists the NVIDIA features from the RIVA 128 (NV3) to the GeForce2 GTS (NV15) that the emulator
models or NVIDIA's drivers use: class methods per class, registers and fields per engine, display and system paths.
It ties the chip references (`doc/hardware/nvidia-*.md`) to the guest programs beside it (`nvclass/`, `nvreg/`,
`nvdisp/`). Rows without a case are the work list for those programs.

## Columns

| column | meaning |
| --- | --- |
| `id` | area prefix and number; numbers can move when rows are added |
| `area` | `common` (methods every class has), `nv3-class`, `2d`, `video`, `m2mf`, `sw` (RM software classes), `d3d` (48h, 54h/55h, 94h/95h), `celsius` (56h/96h), then the engines and display blocks |
| `chips` | `NV3 NV4 NV5 NV10 NV15`: chips whose hardware (or RM, for software classes) has the feature |
| `feature` | class and method, or register and field, then what it does |
| `source` | chip doc section; envytools or nouveau file; NVIDIA driver function and version that sends or reads it |
| `status` | `implemented`; an open id of the NVIDIA gap list; or `not-modelled: why` |
| `cases` | guest case ids, as shell globs, that exercise the row; empty when none does |
| `program` | the program kind that reaches it: `nvc` (class object through NVIDIA's RM), `reg` (BAR0, BAR1, VGA ports), `disp` (an OS call that makes the driver program the chip), `drv` (only the driver, seen in a trace) |
| `key` | join key: `m:CC:SSSS-EEEE` methods of NV4-NV15 PGRAPH class CC, `n3:CC:` the same for NV3, `r:` BAR0 registers, `crtc:`, `seq:`, `gr:`, `attr:`, `io:`, `pci:` |

## How cases are listed

- From traces: the class trace of each case (`NV4_TRACE`, `NV_TRACE_RECORD`: RM class, PGRAPH class, methods) on
  a chip of the row hits the row's key, and the case ran there with a verdict other than SKIP or REFUSED.
- By hand, after reading the source: register and path cases (`greg-*`, `gsys-*`) and the NV3 PIO, notify and
  channel cases.
- Rows that share a method but differ by value (formats, operations, combiner maps, light and fog modes) list only
  the cases whose source sends that value. A row about an error path is not covered by a case that sends valid data.
- When more than 40 cases qualify, the row lists about 12 that together ran on every chip the full set ran on.
- Only ids this tree's guest sources produce are listed; cases from unmerged branches are left out.

## Counts

Covered: a listed case ran (any verdict but SKIP) on a chip of the row. Uncovered: no case, or its cases never ran on
the row's chips.

| area | rows | implemented | gap | not modelled | covered | uncovered |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| common | 48 | 42 | 1 | 5 | 19 | 29 |
| nv3-class | 191 | 178 | 0 | 13 | 111 | 80 |
| 2d | 335 | 307 | 15 | 13 | 265 | 70 |
| video | 56 | 39 | 14 | 3 | 30 | 26 |
| m2mf | 16 | 14 | 1 | 1 | 10 | 6 |
| sw | 19 | 17 | 2 | 0 | 2 | 17 |
| d3d | 289 | 248 | 18 | 23 | 179 | 110 |
| celsius | 332 | 195 | 98 | 39 | 251 | 81 |
| pmc | 26 | 21 | 0 | 5 | 10 | 16 |
| pbus | 18 | 3 | 0 | 15 | 3 | 15 |
| pfifo | 98 | 76 | 8 | 14 | 47 | 51 |
| ptimer | 10 | 9 | 0 | 1 | 1 | 9 |
| pci | 25 | 14 | 1 | 10 | 3 | 22 |
| pramin | 10 | 9 | 0 | 1 | 7 | 3 |
| pextdev | 5 | 1 | 0 | 4 | 0 | 5 |
| nv3-misc | 12 | 9 | 0 | 3 | 0 | 12 |
| pgraph | 154 | 116 | 3 | 35 | 72 | 82 |
| pfb | 26 | 9 | 1 | 16 | 6 | 20 |
| pcrtc | 13 | 9 | 0 | 4 | 0 | 13 |
| pramdac | 24 | 9 | 1 | 14 | 3 | 21 |
| pvideo | 46 | 37 | 4 | 5 | 17 | 29 |
| cursor | 17 | 12 | 1 | 4 | 5 | 12 |
| vga | 50 | 35 | 2 | 13 | 16 | 34 |
| display | 30 | 22 | 5 | 3 | 13 | 17 |
| all | 1850 | 1431 | 175 | 244 | 1070 | 780 |

## Reading it

- `implemented` with no case: modelled but untested; write a case of the row's `program` kind.
- A gap id with cases: the cases reach the method; the gap's condition may still need a case of its own.
- `not-modelled` with cases: a driver or case uses it and the model ignores it.
- Verdicts per OS and driver: match the `cases` globs against the `RESULT` lines of `nvclass.log`, the
  `greg RESULT` lines of the serial log, and the `gsys` check output of each run.

## Sources

Method and register meanings follow envytools (`rnndb`, the `hwtest` class tests, `nvhw`) and nouveau (`nvkm`,
the Mesa nouveau driver), with xf86-video-nv for the overlay and display paths. The per-chip class lists come from
envytools' `hwtest` through `src/video/nvidia/vid_nv_methods.c`. NVIDIA driver functions are named as sources only;
no driver code is copied.
