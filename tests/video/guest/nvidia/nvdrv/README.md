# nvdrv: checks over the traces of NVIDIA's drivers, for the matrix's drv rows

Checks over the traces of NVIDIA's drivers doing their own work: the `drv` rows of `../nvidia-matrix.tsv`, the
registers and paths no guest program can reach directly (PCI and AGP setup, PFB memory configuration, PBUS,
PTIMER, the straps, the PLLs, PCRTC, VGA, PFIFO and PGRAPH set-up, display power). A driver boots, runs the
`nvdisp` programs as its actions, and the emulator records every access; a case says what the driver must have
written and what the emulator must have answered.

## Cases

`cases.tsv`, one case a line:

| column | meaning |
| --- | --- |
| `case` | case id, as the matrix's `cases` column names it |
| `rows` | the matrix rows it covers |
| `chips` | the chips it applies to |
| `cells` | tokens of the cell names it applies to (`w98`, `xp`, `lx`; `w98-337-3dm` names the 3DMark2000 run on 3.37), `*` for all |
| `action` | what makes the driver do it: `boot` (start-up and the first mode set), `dpm`, `ovl`, `pwr` (the `nvdisp` programs), `lx` (the Linux job), `restart` (XP's Restart at the end of the batch), `3dm` (3DMark2000's Helicopter) |
| `expect` | clauses, separated by ` ; ` |
| `source` | the driver function and version that does it, and the source of the expected answer |

Clauses, on a key `r:ADDR[-END]` (BAR0), `pci:XX`, `crtc:XX` (a CRTC register by index), `crtci:0` (the CRTC
index register) or `io:PORT`, with an optional `&MASK`:

| clause | holds when |
| --- | --- |
| `W KEY [=V]` | the driver wrote KEY (with that value under MASK) |
| `R KEY =V` | every read of KEY returned V under MASK |
| `R KEY =last` | every read returned the last value written to that address, under MASK; reads before any write, and reads of PFIFO, PGRAPH and PVIDEO after PMC_ENABLE reset that engine, are left out |
| `R KEY =V\|last` | the same, V before the first write |
| `R KEY =last@ADDR` | the same, with BAR0 ADDR an alias of KEY: the last value written to either |
| `R+ KEY =V` | at least one read returned V (a status bit seen to change) |
| `N KEY [=V]` | no write to KEY (with that value) |

A clause ending in `?` is logged only. Writes count from every path the driver and the video BIOS use: BAR0,
PCI configuration cycles and the BAR0 mirror of PCI space at 1800h (each counts as the other), real-mode access
through ports 3D0h-3D3h, and the VGA ports with their BAR0 aliases. A case is NOT-SEEN when its first clause saw
nothing (an `N` first clause needs nothing), FAIL when an access broke a clause, PASS otherwise.

Expected values come from envytools (rnndb, the `hwtest` register tests), nouveau, xf86-video-nv, rivafb,
Haiku's nv driver and the chip references (`doc/hardware/nvidia-*.md`); where they say nothing, from what
NVIDIA's drivers read back. Driver functions are named as sources only; no driver code is copied.

## Running

A cell is a traced driver boot (`TRACE=1 RECORD=1`) on one chip, OS and driver, run by the `nvdisp` runners with
the programs `dpm`, `ovl` and `pwr` on Windows, or the `nvdisp` Linux job. The checker, `drv-check.py`, lives with
those runners outside the tree. It reads `cases.tsv` and the cell's `rec.host.gz` and prints one line a case:

    RESULT drv-pfb-timings PASS PFB015: W r:100220-100228: 29/29 [...] | R r:100220-100228 =last: 21/21 [...]
