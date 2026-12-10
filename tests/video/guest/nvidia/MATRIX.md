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

- A glob followed by `@` and chips (`pg-patch-0@NV4`) counts on those chips only: the case reaches the row
  there and runs another path on the others.
- From traces: the class trace of each case (`NV4_TRACE`, `NV_TRACE_RECORD`: RM class, PGRAPH class, methods) on
  a chip of the row hits the row's key, and the case ran there with a verdict other than SKIP or REFUSED.
- By hand, after reading the source: register and path cases (`greg-*`, `gsys-*`), the PGRAPH and PFIFO probes
  (`pg-*`, `pf-*`) and the NV3 PIO, notify and channel cases.
- A row that NVIDIA's drivers cannot reach on a chip or OS says so in `source`; see the section below.
- Rows that share a method but differ by value (formats, operations, combiner maps, light and fog modes) list only
  the cases whose source sends that value. A row about an error path is not covered by a case that sends valid data.
- When more than 40 cases qualify, the row lists about 12 that together ran on every chip the full set ran on.
- Only ids this tree's guest sources produce are listed; cases from unmerged branches are left out.

## Counts

From the compat library's `matrix.py` over this file and the recorded guest runs. A row is covered on a cell when a
listed case ran there with a verdict other than SKIP or REFUSED; `on Win98`, `on XP`, `on Linux` count rows covered
on a cell of that OS. `refused`: the cases ran but the RM refused their object on every cell; `no run`: they never
ran on the chip; `no case`: none is listed. Per chip, over the rows that name the chip:

| chip | cells | rows | covered on a cell | on Win98 | on XP | on Linux | refused | no run | no case |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| NV3 | 12 | 436 | 422 | 344 | 339 | 157 | 0 | 3 | 11 |
| NV4 | 18 | 753 | 740 | 625 | 624 | 692 | 0 | 2 | 11 |
| NV5 | 16 | 794 | 782 | 680 | 679 | 719 | 0 | 1 | 11 |
| NV10 | 25 | 1268 | 1121 | 994 | 993 | 1046 | 60 | 63 | 24 |
| NV15 | 27 | 1445 | 1298 | 1166 | 1166 | 1224 | 61 | 62 | 24 |

Per area, over all the row's chips:

| area | rows | implemented | not modelled | covered | on Win98 | on XP | on Linux | refused | no run | no case |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| common | 48 | 46 | 2 | 48 | 45 | 45 | 48 | 0 | 0 | 0 |
| 2d | 335 | 326 | 9 | 335 | 312 | 312 | 299 | 0 | 0 | 0 |
| nv3-class | 191 | 184 | 7 | 187 | 187 | 186 | 0 | 0 | 0 | 4 |
| video | 56 | 55 | 1 | 56 | 56 | 56 | 56 | 0 | 0 | 0 |
| m2mf | 16 | 16 | 0 | 16 | 16 | 16 | 14 | 0 | 0 | 0 |
| sw | 19 | 19 | 0 | 19 | 19 | 19 | 18 | 0 | 0 | 0 |
| d3d | 289 | 272 | 17 | 288 | 288 | 288 | 288 | 0 | 0 | 1 |
| celsius | 332 | 311 | 21 | 332 | 332 | 332 | 330 | 0 | 0 | 0 |
| pmc | 26 | 22 | 4 | 24 | 6 | 6 | 23 | 0 | 0 | 2 |
| pbus | 18 | 5 | 13 | 13 | 6 | 6 | 13 | 0 | 0 | 5 |
| pfifo | 98 | 86 | 12 | 94 | 59 | 55 | 83 | 0 | 0 | 4 |
| ptimer | 10 | 9 | 1 | 9 | 1 | 1 | 9 | 0 | 0 | 1 |
| pci | 25 | 17 | 8 | 25 | 14 | 14 | 25 | 0 | 0 | 0 |
| pramin | 10 | 9 | 1 | 10 | 2 | 2 | 10 | 0 | 0 | 0 |
| pextdev | 5 | 2 | 3 | 5 | 4 | 4 | 5 | 0 | 0 | 0 |
| nv3-misc | 12 | 9 | 3 | 11 | 4 | 4 | 9 | 0 | 0 | 1 |
| pgraph | 155 | 132 | 23 | 148 | 122 | 122 | 112 | 0 | 0 | 7 |
| pfb | 26 | 9 | 17 | 24 | 19 | 19 | 22 | 0 | 0 | 2 |
| pcrtc | 13 | 10 | 3 | 12 | 4 | 4 | 10 | 0 | 0 | 1 |
| pramdac | 24 | 12 | 12 | 20 | 19 | 19 | 13 | 0 | 0 | 4 |
| pvideo | 46 | 40 | 6 | 45 | 39 | 39 | 45 | 0 | 0 | 1 |
| cursor | 17 | 15 | 2 | 17 | 13 | 13 | 6 | 0 | 0 | 0 |
| vga | 50 | 38 | 12 | 49 | 28 | 28 | 39 | 0 | 0 | 1 |
| display | 30 | 28 | 2 | 30 | 29 | 29 | 20 | 0 | 0 | 0 |
| all | 1851 | 1672 | 179 | 1817 | 1624 | 1619 | 1497 | 0 | 0 | 34 |

## Not reachable through NVIDIA's drivers

These features stay in the chips column: the hardware has them, and the RM would translate the methods. NVIDIA's
drivers in the compat library never let a guest program reach them on these chips and OSes. Drivers: NV3 3.37
(Win98), 3.43 (XP); NV4/NV5 3.68, 71.84, 6.50, 29.57, 72.14; NV10 3.68, 71.84, 6.50, 71.89; NV15 5.32, 71.84, 6.50,
71.89; Linux 71.86. Statuses are the RM's answers to the object allocation. Register evidence comes from the
recorded driver runs (boot, mode sets, standby, overlay).

| feature | chips, OS | drivers checked | evidence | rows |
| --- | --- | --- | --- | --- |
| 54h/55h triangles | NV10, NV15: all | all NV10/NV15 drivers | refused: 4 (5.32), 5 (3.68, 6.50), 0Bh (71.84, 71.89, 71.86) | D3D041-D3D096, D3D152-D3D221 |
| 1Fh blit (58h and 59h in one channel) | NV4-NV15 XP; NV15 Win98 | 6.50, 29.57, 71.89, 72.14; 5.32, 71.84 | second of 58h/59h refused: 6 (6.50, 29.57), 5 (5.32), 02010106h (71.x, 72.14); only 3.68 grants both | C2D107-C2D110 |
| 60h | NV10 XP; NV15 | 6.50, 71.89; 5.32, 71.84 | refused: 5 (6.50), 4 (5.32), 0Bh (71.84, 71.89) | C2D200 |
| 48h draw | NV4 XP | 6.50, 72.14 | one of 5Ah/5Bh per channel, so NV4's RM never sets PATCH_VALID; the draw raises PATCH_EXCEPTION | D3D011 |
| OPERATION 6-7 | NV4 | 3.68 | 02FCh is ILLEGAL on the TNT; the RM's software method takes it (3.68 draws) | C2D331 |
| PATCH_EXCEPTION | NV5 | 71.84, 29.57; 71.86 (`nvidia-nv5.md`) | DEBUG_3 bit 31 always set (FAD4xx31h, FBD4xx31h) | CMN046, PGR022 |
| software-engine object | NV4, NV5 XP; Win98 71.84 | 6.50, 72.14; 71.84 | 67h and 7Ah refused: 5 (6.50), 0Bh (72.14); 7Ah refused 0Bh (71.84); 3.68 grants 7Ah (`7A-sw-tnt`) | PFI049 |
| class the chip lacks | NV4, NV5, NV10 | 3.68, 71.84, 6.50, 72.14, 71.89, 71.86 | NV4/NV5: 56h, 62h, 7Bh, 88h-8Ah, 93h-96h, 99h, 9Fh refused; NV10: 96h, 99h (4, 5 or 0Bh); also NV4: 63h-66h; NV4-NV10: 7Ch; NV10: 9Fh. Each is missing from the RM's class list for the chip, read from the binaries (`nvidia-nv15-2d.md`, "What the resource managers let a channel hold"); 3.68 refuses a class its one table holds with 5 | CMN023 |
| classes no RM lists: 10h, 11h, 13h, 15h, 79h, 98h, 99h, 9Eh | NV4-NV15: all | all NV4-NV15 drivers | in no NV4-NV15 class list of 3.68, 5.32, 6.50, 29.57, 30.82, 45.23, 71.84 or 71.86; 9Eh is only in the NV20 and later lists, so NV10/NV15 drivers use 52h; refused 4 (3.68, 5.32), 5 (6.50), 0Bh (71.x, 72.14) (`rm` census) | C2D001-C2D008, C2D057-C2D059, C2D335 |
| 36h, 66h, 76h under 71.x and 72.x | NV4-NV15: Win98, XP, Linux | 71.84, 71.89, 72.14, 71.86 | missing from every 71.84 and 71.86 class list (50h and 51h too); refused 0Bh; 3.68, 5.32 and 6.50 grant them (`rm` census) | C2D118-C2D126, C2D243-C2D266 |
| alternate class IDs 82h, 87h (DEBUG_3 bit 16) | NV10, NV15: all | all NV10/NV15 drivers | 80h-87h are device classes to every RM: refused 4 (3.68, 5.32, 6.50), 0Bh (71.84), 1Dh (71.89, XP; its display driver rewrites them as devices, `rm` suite), 08010108h (71.86); no driver sets DEBUG_3 bit 16 (`nvidia-nv15-pgraph.md`) | C2D332, C2D334 |
| interlaced modes | all, Win98 and XP | 3.37, 71.84; 3.43, 29.57, 6.50, 71.89 | no interlaced mode listed; XP answers DM_INTERLACED with -2; CR39 stays FFh | VGA041, DSP006 |
| CR41 | all, Win98 and XP | as above | read, never written | VGA042 |
| registers no driver touches | the row's chips, Win98 and XP | 71.84; 29.57, 6.50, 71.89 | no access in the recordings | PBUS006, PBUS007, PBUS013, PBUS015, PCR011, PDA018, PDA023, PFB018, PFI047, PTM010 |
| DAC load detection | NV4-NV15 Win98 and XP | as above | TEST_CONTROL written 0 or 10000h only; 680610h never read | PDA016 |
| NVPLL, AGP registers | NV3 | 3.37, 3.43 | 680500h and PCI 40h-4Fh never accessed | PDA002, PCI018, PCI020, PCI021 |
| Celsius warning report | NV10, NV15: Win98, XP, Linux | 71.84, 71.89, 71.86 | the RMs take the armed warning's NOTIFICATION as a graphics exception (Xid 13 on Linux), reset PFIFO and PGRAPH and lose the channel; 3.68, 5.32 and 6.50 ack it and the case passes on the same build (`nvidia-nv15-celsius.md`) | CEL001, CEL002, PGR078 |
| CTX_SWITCH_T trap word | NV10, NV15: all | all NV10/NV15 drivers | every 40015Ch write of the RM is 0 (traced nvclass runs) | PGR004 |
| PRAMIN write protection | NV10, NV15: all | all NV10/NV15 drivers | the RM's frame buffer object ends at 1FCFFFFh, below the protected range at 1FD0000h (nvclass start-up log) | PFB013 |
| DMA object over a missing page | NV4-NV15 Win98, XP and Linux | 3.68, 5.32, 71.84, 6.50, 71.89, 72.14, 71.86 | refused: 1 (3.68, 5.32, 6.50), 01020106h (71.84, 71.89, 72.14), FFFFFFFFh (71.86) (`pg-dma-hole`) | PGR005, PFI006 |
| notifier shorter than its record | NV4-NV15 | 71.84, 71.89, 72.14, 71.86 | an 8-byte notifier object gets limit 107h; the record fits (`notify-small`) | CMN009 |
| DMA pusher errors and low methods | NV3 | 3.37, 3.43 | 3.37's Direct3D and OpenGL kick the pusher (3DMark2000: 3562 kicks, `drv-nv3-d3d-pusher`), but no read of INTR shows bit 16 (DMA_PTE); the methods in their pushbuffers were not decoded for 0004h-00FCh (open); 3.43 never sets the pusher up; client channels are PIO | PFI071, PFI098 |
| NV3 classes the RMs do not create | NV3 | 3.37, 3.43 | the create table (NT4 `nv3_mini` symbols; 3.43's matches) gives `nopCreate` to 01h, 07h-09h, 14h, 20h, 23h, 24h, 26h-30h, 32h, 34h, 35h, 3Ah-3Ch, 4Ch; 0Bh and 0Fh need the video device's name, 4Eh a media port device; all refused 5; past 51h, 4 (`rm` census; `nvidia-nv3.md`) | - |
| event on a notify | NV3 XP | 3.43 | no event call: the ioctl dispatch takes RM functions 0-8 and 0Bh-0Fh, not 3.37's call 10 (`nvidia-nv3.md`); `1E-notify-event` runs without the event | - |
| PGRAPH class 1Dh | NV3 | 3.37, 3.43 | the RMs' create functions give classes 01h-03h, 05h-0Eh, 10h-12h, 14h, 15h, 17h, 18h and 1Ch (`grCreateRender` and the other `grInitCommon` callers in nv3_mini, NT4 and XP 3.43); the traces show RM 1Dh as HW 0Bh and no HW 1Dh | N3C029 |
| clip rectangles | NV3 | 3.37, 3.43 | 400690h-4006A0h written only as context loads, CTRL 0 and full-screen rectangles (nvclass and driver recordings); 3.43 has no clip-list code; 3.37's (PM API 3F5h) is reached only through NV3SYS.DLL's 16-bit `NVSYSSETCANVAS*`, which no 3.37 component calls | N3C062, N3C066, N3C173, PGR120 |
| PME interrupts | NV3 | 3.37, 3.43 | 4Dh and 4Fh granted, 4Eh refused (5); 4Dh capture and 4Fh's media port interrupt need a device on the media port, which the boards lack; 4Fh `318h` sets INTR_EN bit 16 and no record follows (`4F-media-interrupt-notify`) | PMC002, N3M002 |
| planar overlay (UVPLANE) | NV10, NV15: Win98, XP, Linux | 3.68, 5.32, 71.84; 6.50, 71.89; 71.86 | a YV12 overlay is granted and shown, but PVIDEO gets packed YUY2: FORMAT bit 0 clear, no 8800h-880Ch write (gsys-desk, gsys-lx-xv) | PVI023 |
| BT.709 overlay matrix | NV10, NV15: Win98, XP | 3.68, 5.32, 71.84; 6.50, 71.89 | PVIDEO FORMAT bit 24 never set, also for a 1280x720 YUY2 overlay (00010A00h, gsys-desk); Linux 71.86 sets it for XV_ITURBT_709 (gsys-lx-xv) | PVI021 |
| PMC_ENABLE reset value | NV3: all | none reach it: the board's video BIOS writes it at POST | a boot with no disk, traced from power-on to the BIOS's F1 prompt: the first access to 000200h is the ELSA BIOS's real-mode access write `NV4 BAR0 WRITE 00000200 00000000 size 1` (trace line 58; bytes 00 01 00 01, then 00 01 10 01: 01000100h, 01100100h); `greg-nv3-pmc-enable-boot` reads 01100100h | N3M012 |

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
