# tdglide

A DOS guest program that drives a 3dfx board through 3dfx's own Glide 2 library (`glide2x.ovl`), draws cases,
reads the colour and auxiliary buffers and the pixel counters back and compares them with a CPU model of the
Voodoo pixel pipeline. The model follows 3dfx's specifications (SST-1 r1.61, Voodoo2 r1.16, Voodoo3 r1.0) and the
Glide 2.4 reference; what Glide writes for each call comes from disassembly of 3dfx's Voodoo Graphics, Voodoo2
and Voodoo3 Glide 2 libraries. The overlay decides what reaches the chip; the emulator decides what it draws. On
Voodoo Banshee and Voodoo3, where Glide places the texels itself, the model samples the texture memory Glide's
writers leave, partial downloads that start off a word included (`tdglide_texmem.c`).

A case is data: a pipeline state, what the buffers hold before it and the primitive drawn. Suites sweep the state
from a base case with every stage off; nothing below the suites knows a particular case.

| Suite | Reaches |
| --- | --- |
| `clear`, `clip`, `prim`, `origin` | FASTFILL under every mask, the clip window, triangles, fans (culled one triangle at a time, and longer than a packet), lines, points, culling, antialiasing, the Y origin |
| `cc`, `ac`, `itrgb` | colour and alpha combine: every function, factor, local and other |
| `atest`, `chroma`, `depth`, `fog`, `blend`, `mask`, `dither` | the per-pixel tests and effects, the depth modes and bias, the alpha planes |
| `texfmt`, `texaddr`, `mip`, `texcomb`, `detail` | every texture format, NCC tables, the palette, clamping, mip mapping, LOD bias and dither, both TMUs |
| `texmem` | texture memory: each level downloaded in bands of rows, multibase addressing (`tLOD` bit 24, `texBaseAddr1`, `2`, `3_8`), a mip map at the top of the unit's memory, each also split (`tLOD` bits 18, 19: a unit's even or odd levels alone) |
| `trilinear` | a mip map split across two TMUs (`lod_tsplit`, `lod_odd`) and the trilinear blend's reversal at odd LODs; with the LOD dither asked for too, which only Voodoo Graphics' Glide keeps |
| `texpal` | partial palette downloads over a whole palette, every index in the cell, on either unit; unit 1's under a paletted unit 0, whose palette Voodoo2's and Voodoo3's Glide write to both units, and under an RGB one |
| `stw` | each unit's own W and S, T (`grHints(GR_HINT_STWHINT)`): chip-addressed W and S, T writes, the setup unit's `W0`, `W1`, `S1T1`, and an idle unit 0 |
| `lfbread` | the cell read through `grLfbLock`, 16 or 32 bits at a time and with the lower left origin, from each buffer |
| `buffers` | the front and back colour buffers drawn, LFB-written and read, the scene put there by none, one or two swaps |
| `lfb` | linear frame buffer writes: every format, lane order, packing and swap, bypassing the pipeline and through every stage of it |

Build with `sh build.sh OUTDIR` (Open Watcom 1.9 and the Glide 2.4 SDK's DOS import library; see the script).

## Running

    tdglide [-o OUTDIR] [-bmp] [-list] [-resume CASE] [SUITE...]

The program finds the board through Glide, runs the named suites (all without names) and writes `tdglide.log`
and, for each case whose pixels differ, a BMP of the read-back cell, the model's and the difference. Each line
also goes to the debug port E9h. A BMP that does not fit the disk ends the captures (`CAPTURES OFF`); the run
goes on.

## Verdicts

`RESULT n id VERDICT conv=c color=d/n aux=d/n mean=m counts=... in= out= chroma= z= a= ms=`

| Verdict | Meaning |
| --- | --- |
| `PASS` | pixels and counters match under one of the model's conventions |
| `DIFFER` | pixels differ; the log names the first one, its value and the model's |
| `COUNTS` | the pixels match and only the counters (`grSstPerfStats`) differ |
| `SKIP` | the board lacks what the case needs (a second TMU) |
| `UNCHECKED` | the case asks for a buffer (colour or aux) but the model is sure of none of the pixels it draws there, so it shows nothing of it |

Where the specifications leave a reading open (a texel edge or a bilinear weight's step, a test a step from
flipping, an edge pixel, the LOD formula), the model runs every choice and leaves out of the comparison the pixels
the choice changes. A convention under which the model is sure of none of the drawn pixels never wins over one
that checks them.
