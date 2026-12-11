# tdreg

Register-level guest cases for 3dfx's Voodoo Graphics, Voodoo2, Banshee and Voodoo3, for what Glide (`tdglide`)
does not reach. `TDREG.EXE` is a DOS/32A program on the guest DOS runtime (`../../dos`). It finds the board on PCI,
maps its BARs through DPMI and drives the chip directly, with no driver. Build with `sh build.sh OUTDIR`.

    tdreg [-o OUTDIR] [SUITE...]

Each case names its source: the chip's specification (SST-1 r1.61, Voodoo2 r1.16, Banshee r1.1, Voodoo3 r1.0), or
3dfx's driver where it and the specification differ. A value no source decides is logged as `INFO`.

| Suite | Chips | Cases |
| --- | --- | --- |
| `pci` | all | configuration space: IDs, which bits keep a write, fixed bits, BAR sizes and types, the ROM BAR, `cfgStatus` against the status register, `cfgScratch`, `fabID`, the AGP and ACPI capabilities, the ACPI power state |
| `init` | all | initEnable's gate on fbiInit writes, an external DAC register read back through fbiInit2's remap (Voodoo Graphics, Voodoo2), an idle chip's status register |
| `2d` | Banshee, Voodoo3 | every 2D register's read-back; fills, pattern fills and blits at 8, 15, 16, 24 and 32 bpp; every ROP3; clip windows; colour conversion; both colorkeys; host blits of each source format, packing, swizzle and alignment; stretches; lines, polylines and stipples; polygon fills; tiled surfaces. Then the paths 3dfx's Banshee drivers (9x, NT 4.0, 2000, the DirectDraw HAL) take, from their code: launch-area blits, glyph caches, host rows by stride and offset, GradientFill, styled pens and strips, polygons by vertex, stretches. Each is checked pixel by pixel against a model of the specification |
| `2dfifo` | Banshee, Voodoo3 | the `2d` cases again through CMDFIFO 0, brought up as the NT driver's CmdFifo0Init does, registers by packet 2 and launches by packet 1 (`2d-fifo-*`); then packet 4 with a launch and a 3D NOP, packet 5 with byte disables, and the FIFO wrapping by a jump |
| `timing` | all | how long the chip takes by the guest's clock: a 640x480 FASTFILL keeps the status register busy for its pixels at two a graphics clock; a swap waiting for a retrace stays pending until it and is done in it |

## Running

The compat library's `tdg.py` puts `TDREG.EXE` and `DOS32A.EXE` on a DOS volume (`vol --name TDREG --file
DOS32A.EXE`) and runs it on each board, with the board's "Accurate chip timing" option on, which the `timing` suite
needs. Every log line also goes to port E9h behind `tdreg `.

## Output

`tdreg.log` opens with `BOARD`, then for each case `CASE id` and its source, a `RESULT id PASS|FAIL|INFO|SKIP what
expected got` line per check, and ends with `SUMMARY` and `TDREG DONE` (`TDREG NO-BOARD` without a board).
