# nvreg

Register-level guest cases for NVIDIA's RIVA 128 to GeForce2 GTS, for behaviour no class object reaches. `greg` is
a static Linux i386 program without a C library. It maps BAR0 and BAR1 through the board's sysfs `resource0` and
`resource1`, and reaches the VGA ports through `iopl`. Run it as root, before any NVIDIA driver binds the board.
Build with `sh build.sh OUTDIR` (needs `gcc -m32`).

    greg RESOURCE0 RESOURCE1 [-o LOG] [-cursor on|off]

| Case | Chips | Source | Expected |
| --- | --- | --- | --- |
| `greg-pramin-rom-copy` | NV4-NV15 | board ROM POST (CR1C bit 7 set, 64 KiB copied to A000:0, cleared) | PRAMIN 0 holds the ROM (55 AA, size byte, at most 1% off PROM) |
| `greg-pmc-intr-ln-*` | all | envytools `pmc.rst` (INTR_LINE_HOST) | 160h bit 0: 1 with INTR_EN 0, 0 with a pending software interrupt and INTR_EN 2, 1 once it is cleared |
| `greg-pfb-wr-prot-*` | NV10, NV15 | envytools `nv10_pfb.xml` PRAMIN_WR_PROT | 100214h keeps 11h; BAR1 writes into the top 128 KiB are dropped; the ones below it, and PRAMIN writes, land |
| `greg-pfb-tile-*` | NV10, NV15 | envytools `nvhw/tile.c`, checked on hardware by `hwtest/nv10_tile.cc` | BAR1 reads through tile region 0 follow the formula, with the 16-byte swap on 128-bit DDR after NV10 |
| `greg-pgraph-patch-*` | NV4, NV5 | envytools `nv4_pgraph.xml` (PATCH_VALID, IGNORE_PATCHVALID, PATCH_EXCEPTION) | a 4Ah draw without PATCH_VALID raises NSOURCE bit 10 and draws nothing, unless NV5's DEBUG_3 bit 31 is set |
| `greg-pbus-1084-rmw` | all | NVIDIA's RMs: nv3rm 3.37 clears 1084h bits 4:3, nv4_mini 29.57 `RMVideoResetDevice` sets bit 28 | 1084h keeps the bits set by read-modify-write; 1080h-10FCh as POST left them are logged |
| `greg-pgraph-debug0-reset` | NV4-NV15 | envytools `hwtest/pgraph_state.cc` `Nv4DebugARegister` | after DEBUG_0 1 then 0: VALID 0, XY clip 55555555h, SURF_OFFSET 0 on NV4/NV5; INFO on NV10/NV15 (no source) |
| `greg-pfifo-dma-tlb-*` | NV5-NV15 | envytools `nv4_pfifo.xml` (DMA_TLB_TAG, DMA_TLB_PTE), NVIDIA's RMs clear 323Ch | a paged VRAM pushbuffer: the words of page 0, 323Ch holds the PTE of the page fetched; the tag, a PTE changed under a cached entry and 3238h's readback are INFO |
| `greg-cursor-image` | NV4-NV15 | NVIDIA's `riva_hw.c` (rivafb) and `nv_hw.c` (nvidiafb) | a 32x32 red cursor image at (64,64), from instance memory on NV4/NV5 (CR30 bit 7 clear) |

`-cursor` runs only the last case. It needs a mode with the cursor address already set, and nvidiafb or rivafb
sets both. It returns after two vertical retraces (3DAh bit 3), so the screenshot the job takes next shows a frame
scanned out after the change. The screenshot decides the result.

## Running

`job.sh` is the body of a job CD for the compat library's Linux images (`mkjob.sh`, run by `lxrun.py`). The first
line gives `GREG_DRIVER`:

- `nvidiafb` loads nvidiafb with `hwcur=1` and takes screenshots of its own text cursor and of the cursor case,
  shown and hidden. Debian's lenny and squeeze kernels have no rivafb.
- `nouveau` loads nouveau and logs which VBIOS source it takes. It tries PRAMIN first.
- `none` runs only the register cases.

Run the emulator with `NV4_TRACE=1`; its log then shows each BAR0 write and FIFO method.

## Output

The log has `BOARD`, then for each case `CASE id`, its source, detail lines, and
`RESULT id PASS|FAIL|INFO|SKIP what expected got`. It ends with `SUMMARY`. Every line also goes to port E9 with
the prefix `greg `. `INFO` means the source leaves the outcome open; the value is logged.
