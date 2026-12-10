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
| `greg-pfifo-dma-tlb-*` | NV4-NV15 | envytools `nv4_pfifo.xml` (DMA_TLB_TAG, DMA_TLB_PTE), `dma-pusher.rst` (NV4 reads no VRAM), NVIDIA's RMs clear 323Ch | a paged VRAM pushbuffer: the words of page 0, 323Ch holds the PTE of the page fetched; the tag, a PTE changed under a cached entry and 3238h's readback are INFO. On the TNT (`-vram-nv4`): DMA_PUSHER, MEM_FAULT (6), the pusher suspended, GET 0 |
| `greg-pmc-boot0` | all | nouveau `device/base.c`, pci.ids | BOOT_0 decodes to the family of the PCI device ID |
| `greg-ptimer-*`, `greg-pmc-intr-ptimer`, `greg-pmc-intr-en-hardware`, `greg-pmc-enable-ptimer`, `greg-pramdac-crystal-*` | all | bus doc PTIMER; envytools `ptimer.xml`, `pstraps.rst`; xf86-video-nv `nv_setup.c` | MUL 0 stops TIME; TIME and DIV/MUL masks; TIME rate 32 x clock x MUL/DIV (MPLL on NV3, NVPLL later, crystal from strap bit 6, and 14.318/13.5 faster with bit 6 overridden on); an alarm across a wrap sets INTR bit 0, PMC bit 20 and INTA; ENABLE bit 16 gates the latch |
| `greg-pbus-*`, `greg-pmc-intr-pbus`, `greg-pmedia-*` | all | envytools `pbus.xml`, `pmc.xml`; 71.86 nv-kernel; 45.23 media port | PBUS INTR_EN bit 0 (0, 4, 8 on NV10/NV15), INTR write-1-to-clear; PMEDIA INTR_EN keeps 1111h, INTR write-1-to-clear |
| `greg-pmc-enable-*` | all | envytools `pmc.xml` | ENABLE bit 4 read-write; PGRAPH state across its reset is logged |
| `greg-pci-*` | all | PCI 2.2; envytools `pci.xml` | I/O and memory decode, bus master, BAR0/BAR1/ROM sizes, 40h writes 2Ch |
| `greg-prom-nv3`, `greg-ramin-bar1-nv3`, `greg-rma-*` | all | NT4 nv3_mini; envytools `bars.rst`, `prma.rst` | PROM image, BAR1 RAMIN window, RMA signature, read and write |
| `greg-pextdev-straps`, `greg-pextdev-override` | all | bus doc PEXTDEV; envytools `pstraps.rst` | the emulated boards' straps; a write with bit 31 overrides them, one without returns to the board's |
| `greg-pfb-debug0-post`, `-timing-rmw`, `-mode-post`, `-boot0-nv10`, `-scramble` | NV4-NV15 | 6.50 `nvHalMcPower_NV04/NV10`; envytools `nv3_pfb.xml` | DEBUG_0 keeps a write (POST leaves 0 on the V6600); 1002C0h as POST left it; 100228h keeps FFE0h; SCRAMBLE reads 0; NV10 PFB BOOT_0 1Ch |
| `greg-pfifo-runout-*`, `greg-pfifo-free`, `greg-pfifo-cache1-ring` | NV4-NV15 | envytools `hwtest/pfifo.cc`; nv4ref.h; 71.86 runout handler; pfifo doc | RAMRO entries for reasons 5, 2, 1 and 3; RUNOUT_STATUS 10h, 1, 101h; STATUS1 bit 0; FREE 1FCh or 0; overflow; CACHE1 takes 127 PIO writes |
| `greg-pfifo-intr-en`, `-dma-timeslice`, `-pull1-engine`, `-cache-error`, `-debug0-error`, `-hash-write`, `-dma-pending` | NV4-NV15 | pfifo doc; 29.57 | INTR_EN 11111h; DMA_TIMESLICE; PULL1; CACHE_ERROR and DEBUG_0; HASH write; DMA_PENDING |
| `greg-nv3-pfifo-*` | NV3 | envytools `hwtest/pfifo.cc` | Gray-code PUT, STATUS, password area, read runout, overflow, REASSIGN |
| `greg-pgraph-*-check`, `-data-force-fail`, `-alt-class`, `-state3d-check`, register masks | NV4-NV15 | pgraph doc; envytools register test, `nvhw/pgraph.c` | DEBUG_3 data, DMA, state and forced checks; register masks; DEBUG_1 swap; class 82h with DEBUG_3 bit 16; INTR bit 13 for a 3D method without STATE3D's flag under DEBUG_3 bit 27; TRAPPED_DATA_HIGH logged |
| `greg-nv3-pgraph-*` | NV3 | envytools `pgraph_state` | masks; FIFO 1 after reset; DEBUG_0 and DEBUG_1 resets |
| `greg-nv3-pmc-enable-boot` | NV3 | NT4 nv3_mini `stateMc` | PMC_ENABLE 11111111h before any case; a value POST wrote is logged (INFO) |
| `greg-nv3-free`, `-ramht`, `-ctx-switch`, `-pull-hash`, `-pull-context`, `-ramfc-save`, `-ramfc-load`, `-pmc-enable-pfifo` | NV3 | envytools `nv1-pfifo.rst`, `nv3_pgraph.xml`; NT4 nv3_mini `fifoHashEntry`, `fifoService`, `stateMc` | FREE 7Ch, 70h after three methods; a bind through RAMHT loads CTX_CACHE and CTX_SWITCH; an unknown handle sets PULL0 bit 4 and INTR bit 0; binds set PULL1 bit 4, a REASSIGN switch saves channel 0's eight contexts in RAMFC, loads channel 1's and clears it; ENABLE bit 8 empties CACHE1 |
| `greg-nv3-pci-mirror`, `-ramin-rule`, `-prm` | NV3 | bus doc PBUS and the VRAM address rule; `nvidia-nv3.md` | 1800h-18FFh read as configuration space, 1840h writes 2Ch; RAMIN o is VRAM o XOR (size - 16); PRM keeps 1024 words, PMC INTR unchanged |
| `greg-vblank-*`, `greg-pmc-enable-pcrtc`, `greg-pcrtc-*` | all, NV4-NV15 | 29.57 dacService; NT4 nv3_mini; nouveau scanoutpos | vertical blank INTR, PMC bit 24, ENABLE bit 24; START, CONFIG, RASTER, 600868h |
| `greg-pvideo-*`, `greg-pramdac-video-*`, `greg-pmc-enable-pvideo` | all | display doc; xf86-video-nv | overlay buffer interrupts and PMC bit 16; PVIDEO reset |
| `greg-cursor-address-crtc`, `greg-cursor-sync`, `greg-cursor-config` | NV10, NV15 | display doc | 60080Ch from CR2F/CR30 (not CR31); CURSYNC bit 25; CURSOR_CONFIG logged |
| `greg-vga-*`, `greg-rma-nv3`, `greg-ddc-b-*` | all | FreeVGA; envytools `nv_vga.xml`; 45.23; nvidiafb `nv_i2c.c` | CR11 protect, 3DAh, flip-flop, CR24/CR26 (CR22 logged), CR1F and SR06 locks, BAR0 port and window aliases, banks, DDC bus B |
| `greg-nv3-bar1-linear`, `greg-nv3-vga-std-*` | NV3 | bus doc BAR1 aperture, VBE banked window; FreeVGA | BAR1 and the banked window of a CR28 packed-pixel mode agree both ways at 7F00h and 100010h; SR01-SR04, GR00-GR08, AR00-AR12, AR14, CR0A, CR0B, CR0E, CR0F keep their defined bits |
| `greg-op-XX-notify`, `greg-op-XX-missing` | NV4 | envytools `hwtest/pgraph_class_op.cc`, `pgraph_mthd.h` (MthdMissing), `pgraph_mthd_misc.cc` (MthdNotify) | the TNT's operation classes 10h, 11h, 13h, 15h, 64h-67h (no RM creates them): NOP, NOTIFY and 180h raise nothing, NOTIFY without a notifier DMA a state error; each patchcord method 200h up raises INTR bit 4 and turns FIFO access off |
| `greg-swz-9e-dma`, `-format`, `-offset` | NV15 | envytools `hwtest/pgraph_class_surf.cc` (SurfSwz, MthdDmaSurf, MthdSurfSwzFormat, MthdSurfOffset) | 9Eh's DMA_IMAGE fills BBASE5/BLIMIT5 (a base not 64-byte aligned a protection error); FORMAT stores BSWIZZLE5 and format code 0; OFFSET 64-byte aligned, else a data error |
| `greg-alt-XX`, `greg-alt-XX-off` | NV10, NV15 | envytools `nvhw/pgraph_class.c`; `hwtest/pgraph_class_surf.cc`, `pgraph_class_sifm.cc` | with DEBUG_3 bit 16 82h, 67h, 87h and 79h take 62h's, 63h's, 89h's and 7Bh's FORMAT: a valid one raises nothing, 0 a data error; without the bit the outcome is logged |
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
