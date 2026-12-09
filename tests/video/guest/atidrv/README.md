# atidrv: checks over the traces of ATI's drivers, for the matrix's driver rows

Checks over the traces of ATI's own drivers doing their own work, for the rows of `../ati-matrix.tsv` that only a
driver reaches or that the decompiled drivers describe: CP start-up, fences, AGP, the registers no driver may touch,
the 2D packets, the TCL state, texture wraps and filters, the OpenGL pixel-pipe state and the MPEG engine. A driver
boots and runs a workload (DxDiag, 3DMark 2000, Quake III, ATI's DVD player, or a probe of `../atiprobe`) under
`BOX_VIDEO_TRACE=1`, and the emulator logs every access (`src/video/ati/vid_ati_trace.c`). A case says what the
driver must have written and what the emulator must have answered.

## Cases

`cases.tsv`, one case a line:

| column | meaning |
| --- | --- |
| `case` | case id, as the matrix's `cases` column names it |
| `rows` | the matrix rows it covers |
| `boards` | `7000`, `7200` |
| `cells` | tokens of the cell names it applies to (`w98`, `w98-7189`, `w98-62`, `xp`, `xp-inbox`, `xp-611`, `xp-3276`), `*` for all |
| `action` | the workload that makes the driver do it: `boot` (start-up, the desktop and every later action), `dxdiag`, `3dm2k`, `q3`, `dvd` (ATI's DVD player on a test disc), `probe-texstate`, `probe-glstate` |
| `expect` | clauses, separated by ` ; ` |
| `source` | the driver function or trace that does it, and the source of the expected answer |

Clauses, on a key `r:OFF[-END]` (registers by byte offset, from MMIO, the I/O window, MM_INDEX and the CP's
register writes), `pll:IDX`, `vga:PORT` or `pkt3:OP` (a type-3 packet header the CP read), with an optional `&MASK`:

| clause | holds when |
| --- | --- |
| `W KEY [=V]` | the driver wrote KEY (with that value under MASK) |
| `W KEY =in:fb`, `=in:agp`, `=in:gart` | the driver wrote an address in video memory, the AGP aperture or the PCI GART window, as MC_FB_LOCATION, MC_AGP_LOCATION or AIC_LO_ADDR and AIC_HI_ADDR last set them |
| `R KEY =V` | every read of KEY returned V under MASK |
| `R KEY =last` | every read returned the last value written, under MASK; reads before any write are left out |
| `R KEY =V\|last` | the same, V before the first write |
| `R+ KEY [=V]` | at least one read returned V (any value without one) |
| `N KEY [=V]` | no write to KEY (with that value) |
| `NR KEY` | no read of KEY |

A clause ending in `?` is logged only. A case is NOT-SEEN when its first clause saw nothing (an `N` or `NR` first
clause needs nothing, but a trace with no access at all makes every case NOT-SEEN), FAIL when an access broke a
clause, PASS otherwise.

## Running

    cc -std=c99 -O2 -o atidrv_check atidrv_check.c
    zstdcat trace.zst | ./atidrv_check cases.tsv BOARD CELL ACTIONS [-p PROFILE]

`BOARD` is `7000` or `7200`, `CELL` the cell's name, `ACTIONS` the run's actions (`boot,dxdiag`). It prints
`TRACE n accesses`, then one line a case:

    RESULT drv-cp-start-3276 PASS C126:  W r:0740&F0000000 =20000000: 1 | W r:0740&F0000000 =80000000: 9 | ...

`-p` writes every register, PLL index, VGA port and type-3 opcode the run touched, with up to 32 values each, for
writing new cases. The runner that boots a cell, runs its workload and pipes the trace through zstd lives with the
shared guest runners outside the tree, as nvdrv's does. A probe's own verdict (its frames against a CPU reference)
is in its log beside the trace.

## Before and after the fixes

A case over the run of the emulator of ec81a1a878 with one fix's behaviour put back, then as built:

| Row | Fix | Case, cell | Before | After |
| --- | --- | --- | --- | --- |
| P17 | ed80162948 | drv-disp-pwr-man, Catalyst 6.11 XP on the 7200, boot | FAIL: the first DISP_PWR_MAN read, before any write, gave 0 | PASS: 03FF0011h |

## Sources

Expected values come from the M6 register guide, Linux and Mesa's r100 code and the chip references
(`doc/hardware/ati-radeon*.md`); what the drivers write comes from their traces and from decompiling ATI's XP
6.13.3276 and Windows 98 4.13.7189 drivers. Driver functions are named as sources only; no driver code is copied.
