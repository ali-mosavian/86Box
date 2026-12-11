# ATI Radeon R100 command processor and engine synchronisation

[Overview](ati-radeon.md) · [Bus and memory](ati-radeon-bus.md) · [Display](ati-radeon-display.md) · CP ·
[2D](ati-radeon-2d.md) · [3D](ati-radeon-3d.md) · [TCL](ati-radeon-tcl.md) · [Drivers](ati-radeon-drivers.md) ·
[Validation](ati-radeon-validation.md) · [Glossary](ati-radeon-glossary.md)

The command processor (CP) lets a driver feed the engines without writing their registers itself. The host writes
PM4 packets into a ring buffer in memory and moves a write pointer. The CP fetches the packets by bus mastering,
through the memory controller. It writes the registers named by type-0 and type-1 packets and hands each type-3
packet to the 2D engine, the 3D pipeline or the TCL. A ring packet can start an indirect buffer. Next to the CP, the
register backbone manager (RBBM) does four jobs: it queues the host's register writes, reports which blocks are busy,
soft-resets them, and stalls writes until conditions are met (ISYNC_CNTL, WAIT_UNTIL). The CP copies scratch registers
to memory, and drivers use those copies as fences. This chapter also covers the two descriptor DMA channels, which
sit in the CP's register range. Topics in other chapters:

- MC addresses, the PCI GART, the AGP window and GEN_INT: [Bus and memory](ati-radeon-bus.md).
- What the 2D packets draw: [2D](ati-radeon-2d.md).
- VTX_FMT, VF_CNTL and vertex data: [3D](ati-radeon-3d.md) and [TCL](ati-radeon-tcl.md).

## Concepts

### Terms

| Term | Meaning |
| --- | --- |
| CP | Command processor: fetches and runs PM4 packets |
| ME | Micro engine: the CP's programmable core, running microcode from the ME RAM |
| CSQ | Command stream queue: the CP's internal queue for the primary and the indirect stream |
| Primary stream | The ring buffer (bus master) or the primary PIO aperture |
| Indirect stream | An indirect buffer (IB) that a primary-stream packet starts |
| BM, PIO | Bus master (the CP pulls dwords from memory); programmed I/O (the host pushes dwords into a CSQ aperture) |
| RBBM | Register backbone manager: command FIFO, block status, soft reset, synchronisation |
| Command FIFO | The RBBM's 64-dword queue for the host's register writes (RBBM_STATUS CMDFIFO_AVAIL) |
| PM4 | The packet format of the ring and the IBs |
| Fence | A value written to a scratch register from the stream; the CP copies it to memory, where the host reads it |
| MC address | An address in the chip's 32-bit memory-controller space ([Bus](ati-radeon-bus.md)) |

### Data flow

```
 host CPU ──MMIO──► RBBM command FIFO (64 dwords) ──► register backbone ──► 2D, 3D, TCL, display ... registers
    │                                                        ▲
    │ packets, then CP_RB_WPTR                               │ type 0/1 register writes, type 3 operations
    ▼                                                        │
 ring (CP_RB_BASE), IBs (CP_IB_BASE) ──fetch──► CP: CSQ ──► ME
 in video, AGP or PCI GART memory ◄───────────── RPTR copy (CP_RB_RPTR_ADDR), scratch copies (SCRATCH_ADDR)
```

The host learns progress from CP_RB_RPTR or its copy in memory, from the scratch copies, from RBBM_STATUS, or from a
software interrupt raised by the stream.

### The two chips

- The CP, RBBM and DMA registers are the same on the R100 (Radeon 7200 AGP) and the RV100 (Radeon 7000 PCI) in
  every source. Linux loads one microcode file, R100_cp.bin, for R100, RV100, RS100, RV200 and RS200 (Linux r100.c).
- The register descriptions come from the M6 RRG, a mobile RV100. No trace shows an R100 difference in this block.
- They differ only in engine time (two pixel pipes against one, and the memory width) and in the AGP window, which
  exists on the 7200 only.
- The Rage 128's CCE runs the same packet formats behind different registers (the PM4_* set), with an 11-bit type-0
  BASE_INDEX, and there 28h is BLIT_MULTI. See [Rage 128](ati-rage128.md).

## Register reference

The access column uses R (read only), W (write only), RW, and W1C (write 1 to clear). "Reset" is the value after
reset in the model, which matches the RRG default wherever the RRG gives one. Offsets are `MMIO` byte offsets.

### Ring buffer

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 700h | CP_RB_BASE | RW | 0 | [31:2] | MC address of ring dword 0 (M6 RRG p. 2-127) |
| 704h | CP_RB_CNTL | RW | 0 | below | Ring size, read pointer copy, swap, fetch size (p. 2-126) |
| 70Ch | CP_RB_RPTR_ADDR | RW | 0 | [31:2] RB_RPTR_ADDR, [1:0] RB_RPTR_SWAP | Where the CP copies the read pointer, and the copy's byte swap (p. 2-127) |
| 710h | CP_RB_RPTR | R | 0 | [22:0] | The next ring dword the CP will read (p. 2-127) |
| 714h | CP_RB_WPTR | RW | 0 | [22:0] | One past the last dword the host has written; a write starts the fetch (p. 2-128) |
| 718h | CP_RB_WPTR_DELAY | RW | 0 | [27:0] PRE_WRITE_TIMER, [31:28] PRE_WRITE_LIMIT | Delays a WPTR write by the timer's clocks; after the limit's number of writes the pointer updates anyway (p. 2-128). Linux: limit 0 forces the second write (r100_cp_init). Drivers run the ring with 0 |
| 71Ch | CP_RB_RPTR_WR | RW | 0 | [22:0] | A read pointer to load, for restarting after a power-down (p. 2-127) |

CP_RB_CNTL (M6 RRG p. 2-126; the model's writable mask is 880F3F3Fh):

| Bits | Field | Meaning |
| --- | --- | --- |
| [5:0] | RB_BUFSZ | log2 of the ring size in qwords: the ring holds N = 2^(RB_BUFSZ+1) dwords |
| [13:8] | RB_BLKSZ | log2 of the qwords the CP reads between two updates of the read pointer copy |
| [17:16] | BUF_SWAP | Byte swap of ring and IB dwords: 0 none; 1 bytes within each 16-bit half (AABBCCDDh → BBAADDCCh); 2 whole dword (→ DDCCBBAAh); 3 16-bit halves (→ CCDDAABBh). Only for a buffer in system memory (RRG): dwords from video memory are not swapped |
| [19:18] | MAX_FETCH | Largest CP read request: 0 = 16 bytes, 1 = 32, 2 = 64, 3 reserved |
| 27 | RB_NO_UPDATE | 1 = do not write the read pointer copy; the host reads CP_RB_RPTR instead |
| 31 | RB_RPTR_WR_ENA | 1 = each CP_RB_WPTR write first loads CP_RB_RPTR from CP_RB_RPTR_WR |

Ring arithmetic:

- N = 2^(RB_BUFSZ+1) dwords = 8 × 2^RB_BUFSZ bytes. Pointers are 23 bits, so RB_BUFSZ is at most 22.
- Dword i lies at `CP_RB_BASE + 4 × (i mod N)`, and both pointers wrap modulo N.
- The ring is empty when RPTR equals WPTR. With the free count F = (RPTR − WPTR) mod N, counted as N when they are
  equal, a writer adds at most F − 1 dwords. Neither Linux driver fills the ring completely (Linux radeon_ring.c,
  radeon_drv.h). The R5xx guide says one dword always stays free (hint).
- The read pointer copy is written after every 2^RB_BLKSZ qwords read (RRG). The R5xx guide also has it written when
  the ring runs empty (hint).
- Worked value: CP_RB_CNTL 00080F11h, used by Catalyst 6.2, decodes as RB_BUFSZ 11h (2^18 dwords = 1 MB), RB_BLKSZ
  Fh (a copy every 2^15 qwords = 256 KB), MAX_FETCH 2 (64 bytes), no swap and copy enabled. Linux writes 00040911h:
  1 MB, a copy every 4 KB, 32-byte fetches.

CP_RB_WPTR holds the index after the last dword written. Linux sets it so (radeon_ring.c), the model runs dwords up
to WPTR − 1, and Catalyst runs under the model with that reading. The RRG's text reads as the index of the last
dword itself.

PRE_WRITE_LIMIT is at [31:28] in the RRG and in the Linux KMS code; a Linux header puts it at bit 23. This chapter
follows the RRG.

### Indirect buffers

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 738h | CP_IB_BASE | RW | 0 | [31:2] | MC address of the IB's first dword (M6 RRG p. 2-128) |
| 73Ch | CP_IB_BUFSZ | RW | 0 | [22:0] | IB length in dwords. Writing it starts the IB; when the IB ends the CP returns to the ring (p. 2-128) |

- An IB is started from the ring by a type-0 packet that writes CP_IB_BASE and then CP_IB_BUFSZ: header
  000101CEh, address, length (Linux r100_ring_ib_execute; every traced ATI driver).
- The R5xx guide (hint) gives two rules:
  - The CP_IB_BUFSZ write must be the last register write of its packet.
  - The next packet the interpreter sees is the IB's first.
- The IB uses CP_RB_CNTL's BUF_SWAP (RRG).
- The R100 has one indirect level. The RRG lists no CP_IB2_BASE or CP_IB2_BUFSZ; those registers appear first in the
  R5xx guide (hint).
- No CP_RESYNC_ADDR, CP_RESYNC_DATA or CP_FEED register exists for the R100 in the RRG or in Linux. Linux defines
  CP_RESYNC (778h, 77Ch) for the R300 and later only.

### Command stream queue and CP status

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 740h | CP_CSQ_CNTL | RW | 0 | [7:0] CSQ_CNT_PRIMARY (R), [15:8] CSQ_CNT_INDIRECT (R), [31:28] CSQ_MODE | Free dwords in each queue; the stream modes (M6 RRG p. 2-129) |
| 744h | CP_CSQ_MODE | RW | – | [6:0] INDIRECT2_START, [14:8] INDIRECT1_START | Not in the RRG. Linux KMS writes 1050h and then 4D4Dh. The DDX header also names 744h CRC_CMDFIFO_DOUT |
| 7C0h | CP_STAT | R | 0 | below | Busy bits of the CP's units (p. 2-134) |
| 7ECh | CP_DEBUG | RW | 0 | [31:0] | Reserved for debug (p. 2-134). Kept, acts on nothing (`cp_debug_tests`) |
| 7F0h | CP_CSQ_ADDR | W | – | [9:2] | Debug: CSQ entry to read (p. 2-131) |
| 7F4h | CP_CSQ_DATA | R | 0 | [31:0] | Debug: that entry (p. 2-131) |
| 7F8h | CP_CSQ_STAT | R | 0 | [7:0] RPTR_PRIMARY, [15:8] WPTR_PRIMARY, [23:16] RPTR_INDIRECT, [31:24] WPTR_INDIRECT | CSQ pointers (p. 2-132); they wrap at a queue's 128 dwords, as kdrive's free count assumes |
| 1000h–11FCh | CP_CSQ_APER_PRIMARY | RW | – | [31:0] | PIO window of the primary stream (p. 2-133) |
| 1300h–13FCh | CP_CSQ_APER_INDIRECT | RW | – | [31:0] | PIO window of the indirect stream (p. 2-133) |

CSQ_MODE (M6 RRG p. 2-129; the encodings match the Rage 128's):

| CSQ_MODE | CP_CSQ_CNTL | Primary | Indirect | Linux name | Used by |
| --- | --- | --- | --- | --- | --- |
| 0 | 00000000h | off | off | PRIDIS_INDDIS | every driver, to stop |
| 1 | 10000000h | PIO | off | PRIPIO_INDDIS | X.org kdrive |
| 2 | 20000000h | BM | off | PRIBM_INDDIS | Catalyst 6.13.3276 first start |
| 3, 5, 7 | – | PIO | BM | – | – |
| 4 | 40000000h | BM | BM | PRIBM_INDBM | Linux UMS, KMS |
| 6, 8 | 80000000h for 8 | BM | BM | – | Catalyst 6.2, 6.13.3276, 7189 (mode 8) |
| 9–14 | – | reserved | | | |
| 15 | F0000000h | PIO | PIO | – | – |

The CSQ counts read 7Fh each after a driver writes 40000000h: CP_CSQ_CNTL reads 40007F7Fh in an RV100 dump under DRI
and in an M6 dump under KMS. Under ati-tests on an RV100 they read 0 while the CSQ is disabled. A queue holds 7Fh dwords
in the model, and a count reads its free dwords while CSQ_MODE has the queue on. A stream has one queue with one read
and one write pointer, whether the bus master or the aperture fills it (CP_CSQ_STAT), so a PIO mode after the ring or
an IB finds the queue empty.
The CP_CSQ_STAT fields are 8 bits in the RRG and in the headers; Linux KMS debugfs prints them as 10 bits.

CP_STAT (M6 RRG p. 2-134):

| Bit | Field | Busy unit |
| --- | --- | --- |
| 0 | MRU_BUSY | Memory read unit |
| 1 | MWU_BUSY | Memory write unit |
| 2 | RSIU_BUSY | Register server interface |
| 3 | RCIU_BUSY | Register client interface |
| 9 | CSF_PRIMARY_BUSY | Command stream fetcher, primary stream |
| 10 | CSF_INDIRECT_BUSY | Command stream fetcher, indirect stream |
| 11 | CSQ_PRIMARY_BUSY | Command stream queue, primary |
| 12 | CSQ_INDIRECT_BUSY | Command stream queue, indirect |
| 13 | CSI_BUSY | Command stream interpreter |
| 28 | GUIDMA_BUSY | GUI DMA channel |
| 29 | reserved | Linux names it VIDDMA_BUSY |
| 30 | CMDSTRM_BUSY | The CP's command stream |
| 31 | CP_BUSY | Any CP block |

On an RV100 under ati-tests, CP_STAT reads RSIU_BUSY | CP_BUSY (80000004h) after PIO packets. X.org kdrive puts
CSQ_PRIMARY_BUSY at bit 10 and CSQ_INDIRECT_BUSY at bit 11. This chapter follows the RRG and Linux r100d.h.

### Micro engine

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 7D0h | CP_ME_CNTL | RW | 40000000h | [15:0] ME_STAT (R), [20:16] ME_STATMUX, 29 ME_BUSY (R), 30 ME_MODE, 31 ME_STEP (W) | ME_STATMUX picks what ME_STAT shows; ME_MODE 1 = free running, 0 = single step; writing ME_STEP 1 steps one instruction in single-step mode; ME_BUSY 1 = the micro engine is active (M6 RRG p. 2-130) |
| 7D4h | CP_ME_RAM_ADDR | RW | 0 | [7:0] | ME RAM write address; moves on after each DATAL write (p. 2-130) |
| 7D8h | CP_ME_RAM_RADDR | W | 0 | [7:0] | ME RAM read address (p. 2-131) |
| 7DCh | CP_ME_RAM_DATAH | RW | 0 | [5:0] | High part of an ME RAM word (p. 2-131) |
| 7E0h | CP_ME_RAM_DATAL | RW | 0 | [31:0] | Low part; a write stores the word (p. 2-131) |

Microcode:

- The ME RAM holds 256 words of a 6-bit high part and a 32-bit low part, so 38 bits a word (RRG p. 2-131;
  `cp_tests`). The R5xx guide describes 40-bit words (hint), a later chip's.
- R100_cp.bin is 2048 bytes: 256 big-endian (DATAH, DATAL) pairs. Its largest high part is 21h, which fits 6 bits.
- To load: CP_ME_RAM_ADDR = 0, then 256 × (CP_ME_RAM_DATAH, CP_ME_RAM_DATAL) (Linux r100_cp_load_microcode;
  Catalyst 6.2, 6.13.3276 and 7189 traces).
- To read back: write CP_ME_RAM_RADDR, then read DATAH, then DATAL (R5xx guide, hint). No traced driver reads the RAM
  back.
- What the drivers load:
  - Catalyst 6.2 and 6.13.3276 start with the same entries as R100_cp.bin: (0, 21007000h), (0, 20007000h),
    (4, B4h), (4, B8h), (0, 6F5B4D4Ch), (0, 4C4C427Fh).
  - ATI 4.13.7189 differs from the third entry on: (4, C5h), (4, C9h), (0, 6F5B4D4Ch), (0, 4C4C4290h).
- Every traced ATI driver writes CP_ME_CNTL 401F0000h: ME_MODE 1 and ME_STATMUX 1Fh. Linux leaves the reset value.
  Catalyst 6.2 writes it, and loads the RAM, after it has already set CSQ_MODE 8 with an empty ring.

### Microcode builds

Type-3 packets mean what the loaded microcode makes them mean, and the builds differ. The model runs packets as C code,
so it tells the build by the FNV-1a hash (32-bit offset basis 811C9DC5h, prime 01000193h) of the RAM's entries from 0,
each its 6-bit high half then its low half, little-endian, looked up when a packet needs it after the RAM was written.
Both traced Windows 98 drivers upload all 256 entries:

| Build | Hash of 256 entries | SMALLTEXT headers a glyph |
| --- | --- | --- |
| Catalyst 6.2, Windows 98 (7000) | BC295A5Ah | 1 |
| ATI 4.13.7189, Windows 98 (7200) | 0A478540h | 2, the second the first with [7:0] and [15:8] swapped |
| Any other | — | 1, as the Rage 128 SDK documents |

Both hashes come out of the images: R100_cp.bin (linux-firmware, the same 256 entries as Catalyst 6.2's upload) hashes
to BC295A5Ah, and the 7189 image as its trace uploads it to 0A478540h. `cp_tests` checks the hash, `smalltext_tests`
the two layouts by build; the guest case `rreg-cp-microcode-images` needs the 7189 image on its job CD.

- The packet does not say which layout it has. Both drivers draw the same 8x7 cross at boot; 7189's packet is one dword
  longer ([2D chapter](ati-radeon-2d.md#smalltext-string)). Read with one header, 7189's string still fills its count:
  the second header and the first row dword become the bitmap, and the last row dword a space.
- Before 127eebf9c2 the model read two headers on every R100, and Catalyst 6.2's desktop text showed as stray marks.
- To find a build's hash: trace the boot under `BOX_VIDEO_TRACE` and take the CP_ME_RAM_DATAH and DATAL writes after
  CP_ME_RAM_ADDR 0. The trace folds a repeated run into one line ("the last 2 accesses repeated 22 more times"): each
  folded access repeats the one that period before it, so expand the runs before hashing.

### Scratch registers

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 770h | SCRATCH_UMSK | RW | 0 | [5:0] SCRATCH_UMSK, [17:16] SCRATCH_SWAP | Bit n = 1: a write of SCRATCH_REGn is also copied to memory; byte swap of the copy (M6 RRG p. 2-129) |
| 774h | SCRATCH_ADDR | RW | 0 | [31:5] | MC address of the copies; SCRATCH_REGn goes to SCRATCH_ADDR + 4n (p. 2-130) |
| 15E0h–15F4h | SCRATCH_REG0–5 | RW | 0 | [31:0] | General registers for fences (pp. 2-132 to 2-133) |

- The RRG repeats the UMSK text for SCRATCH_SWAP by mistake. The swap encodings follow BUF_SWAP (Linux r100d.h, model).
- A CPU write by MMIO is copied as well as a stream write. Linux UMS tests writeback this way: it writes SCRATCH_REG1 =
  DEADBEEFh by MMIO, then polls the copy at SCRATCH_ADDR + 4 (Linux radeon_cp.c radeon_test_writeback).
- Catalyst 6.2 writes UMSK FFh. Only [5:0] are defined on the R100. The R5xx guide has eight scratch registers (hint).

### RBBM

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| ECh, E44h | RBBM_CNTL | RW | Fh | [3:0] RB_SETTLE, [6:4] ABORTCLKS_HI, [10:8] ABORTCLKS_CP, [14:12] ABORTCLKS_CFIFO, 17 CPQ_DATA_SWAP, [31:21] NO_ABORT_* | Backbone settle time; clocks before a stalled write from the host, the CP or the command FIFO is aborted; swap of writes into the CSQ; per-block no-abort bits for IDCT, BIOS, FB, CP, HI, HDP, MC, AIC, VIP, DISP, CG (M6 RRG p. 2-77). One register at both offsets; all ones reads FFE2777Fh |
| F0h, E48h | RBBM_SOFT_RESET | RW | 0 | 0 CP, 1 HI, 2 SE, 3 RE, 4 PP, 5 E2, 6 RB, 7 HDP, 8 MC, 9 AIC, 10 VIP, 11 DISP, 12 CG | 1 holds the block in reset (p. 2-78) |
| E40h, 1740h | RBBM_STATUS | R | 140h | below | Command FIFO room and block busy bits (pp. 2-79 to 2-80) |
| 172Ch | RBBM_GUICNTL | RW | 0 | [1:0] HOST_DATA_SWAP | Byte swap of 2D host data, encoded as BUF_SWAP ([2D](ati-radeon-2d.md); p. 2-81) |
| E70h | RBBM_CMDFIFO_ADDR | W | – | [5:0] | Debug: command FIFO entry to read (p. 2-81) |
| E74h | RBBM_CMDFIFO_DATAL | R | – | [31:0] | Debug: that entry's data (p. 2-81) |
| E78h | RBBM_CMDFIFO_DATAH | R | – | [11:0] | Debug: that entry's register address and byte enables (p. 2-82) |
| E7Ch | RBBM_CMDFIFO_STAT | R | – | [5:0] RPTR, [13:8] WPTR | Debug: command FIFO pointers (p. 2-82) |

RBBM_STATUS (M6 RRG pp. 2-79 to 2-80):

| Bits | Field | Set while |
| --- | --- | --- |
| [6:0] | CMDFIFO_AVAIL | Free command FIFO entries, 40h when empty |
| 8 | HIRQ_ON_RBB | A host interface request is on the backbone |
| 9 | CPRQ_ON_RBB | A CP request is on the backbone |
| 10 | CFRQ_ON_RBB | A command FIFO request is on the backbone |
| 11, 12, 13 | HIRQ_, CPRQ_, CFRQ_IN_RTBUF | Such a request waits in the retry buffer |
| 14 | CF_PIPE_BUSY | The command FIFO pipeline is busy |
| 15 | ENG_EV_BUSY | The event engine is busy (a WAIT_UNTIL is pending) |
| 16 | CP_CMDSTRM_BUSY | The CP's command stream is busy |
| 17 | E2_BUSY | 2D engine |
| 18 | RB2D_BUSY | 2D render backend |
| 19 | RB3D_BUSY | 3D render backend |
| 20 | SE_BUSY | Setup engine |
| 21 | RE_BUSY | Raster engine |
| 22 | TAM_BUSY | Texture address module |
| 23 | TDM_BUSY | Texture data module |
| 24 | PB_BUSY | Pixel blender |
| 25, 26, 27 | TIM_BUSY, GA_BUSY, CBA2D_BUSY | Named by Linux only; Linux 2.6.32's 2D reset tests 27 and polls 26 |
| 31 | GUI_ACTIVE | Any of: 2D or 3D busy, command FIFO not empty, ME busy, CSQ not empty, ring not empty |

Real boards read 140h when idle: an RV100 (dumps, and under ati-tests) and an M6. An RV100 dump taken under DRI read
80010140h.

### Synchronisation registers

| MMIO | Register | Access | Reset | Bits | Meaning |
| --- | --- | --- | --- | --- | --- |
| 1720h | WAIT_UNTIL | RW | 0 | below | Explicit sync: the write stalls at the bottom of the command FIFO until all its conditions hold (M6 RRG pp. 2-82 to 2-83). Reads 000FDBF1h, not what was written (dumps) |
| E50h | NQWAIT_UNTIL | W | 0 | 0 WAIT_GUI_IDLE | Stalls at the top of the FIFO until 2D and 3D are idle and the FIFO is empty. Exists only in the CP's address space (p. 2-84). No driver writes it |
| 1724h | ISYNC_CNTL | RW | 0 | below | Implicit sync (pp. 2-80 to 2-81) |

WAIT_UNTIL (M6 RRG pp. 2-82 to 2-83):

| Bits | Field | Waits for |
| --- | --- | --- |
| 0 | WAIT_CRTC_PFLIP | The pending flip to clear: a written CRTC_OFFSET taken at vertical sync ([Display](ati-radeon-display.md)) |
| 1 | WAIT_RE_CRTC_VLINE | A rising edge of CRTC_VLINE |
| 2 | WAIT_FE_CRTC_VLINE | A falling edge of CRTC_VLINE |
| 3 | WAIT_CRTC_VLINE | CRTC_VLINE on |
| 4–7 | WAIT_DMA_VIPH0..3_IDLE | VIP host DMA channels 0–3 idle |
| 8 | WAIT_DMA_VID_IDLE | Video DMA channel idle |
| 9 | WAIT_DMA_GUI_IDLE | GUI DMA channel idle |
| 10 | WAIT_CMDFIFO | At least CMDFIFO_ENTRIES entries occupied in the command FIFO, to batch writes |
| 11 | WAIT_OV0_FLIP | The overlay flip signal: OV0_SURFACE_IS_FREE high, a level ([Display](ati-radeon-display.md)) |
| 12 | WAIT_OV0_SLICEDONE | The overlay slice-done signal |
| 14 | WAIT_2D_IDLE | 2D engine and 2D backend idle |
| 15 | WAIT_3D_IDLE | 3D engine and 3D backend idle |
| 16 | WAIT_2D_IDLECLEAN | 2D idle, and backend and MC clean of 2D destination data |
| 17 | WAIT_3D_IDLECLEAN | 3D idle, and backend and MC clean of 3D destination data |
| 18 | WAIT_HOST_IDLECLEAN | Host interface and host data path idle and clean |
| 19 | WAIT_EXTERN_SIG | The VIP external signal |
| [26:20] | CMDFIFO_ENTRIES | Entry count for WAIT_CMDFIFO |
| 30 | WAIT_BOTH_CRTC_PFLIP | Both CRTCs' pending flips |
| 31 | ENG_DISPLAY_SELECT | Bits 0–3 refer to CRTC2 instead of CRTC1 |

The DDX and Linux headers put CMDFIFO_ENTRIES at [16:10], over WAIT_CMDFIFO itself and the waits they define at bits
11 and 13 to 16, and name bit 13 WAIT_AGP_FLUSH. The Rage 128 RRG also has [26:20] (p. 7-56). This chapter follows the
RRGs.
On real boards WAIT_UNTIL does not read back what was written: an RV100 reads 000FDBF1h, 000FDFF1h or 000FDBF9h, and an
M6 reads 000FDBF1h (hardware dumps).

Common values:

| Value | Bits | Written by |
| --- | --- | --- |
| 00000001h | CRTC_PFLIP | XP in-box Direct3D, at the start of each frame's IB |
| 00010000h | 2D_IDLECLEAN | Catalyst 6.2, 6.11, 7189, XP in-box; after a cache flush in 6.2 and XP in-box |
| 00030000h | 2D_ + 3D_IDLECLEAN | XP in-box before a flip; Linux KMS fence |
| 00040000h | HOST_IDLECLEAN | Catalyst 6.2, 6.11, 6.13.3276, 7189, XP in-box |
| 00050000h, 00060000h | 2D or 3D_IDLECLEAN + HOST_IDLECLEAN | Linux UMS CMD_WAIT (2D, 3D) |
| 00070000h | all three IDLECLEAN | Linux UMS CP start, CMD_WAIT 2D+3D |
| 00050200h | 2D_IDLECLEAN + HOST_IDLECLEAN + DMA_GUI_IDLE | Linux KMS after a copy |

ISYNC_CNTL (M6 RRG pp. 2-80 to 2-81):

| Bit | Field | A write stalls while |
| --- | --- | --- |
| 0 | ISYNC_ANY2D_IDLE3D | (to any 2D register) the 3D engine is busy or 3D destination data is not yet clean |
| 1 | ISYNC_ANY3D_IDLE2D | (to any 3D register) the 2D engine is busy or not clean |
| 2 | ISYNC_TRIG2D_IDLE3D | (to a 2D trigger register) 3D busy or not clean |
| 3 | ISYNC_TRIG3D_IDLE2D | (to a 3D trigger register) 2D busy or not clean |
| 4 | ISYNC_WAIT_IDLEGUI | (to WAIT_UNTIL) 2D or 3D busy |
| 5 | ISYNC_CPSCRATCH_IDLEGUI | (to a scratch register) 2D or 3D busy, for Rage 128 compatibility |

- The 2D trigger registers are DST_WIDTH_HEIGHT, DST_HEIGHT_WIDTH, DST_HEIGHT_WIDTH_8, DST_WIDTH_X, DST_WIDTH_X_INCY,
  DP_GUI_MASTER_CNTL, DP_DATATYPE, DP_WRITE_MSK, DP_MIX, CLR_CMP_CNTL, RB2D_WRITEBACK_DATA_LO, RB2D_WRITEBACK_DATA_HI,
  RB2D_WRITEBACK_ADDR and RB2D_DSTCACHE_CTLSTAT.
- The 3D trigger registers are SE_VF_CNTL, RE_E2_3, PP_CNTL, PP_MC_CONTEXT, the RB3D_WRITEBACK_* registers, RB3D_CNTL,
  RB3D_PLANEMASK, RB3D_BLENDCNTL, RB3D_ROPCNTL and RB3D_DSTCACHE_CTLSTAT.
- Catalyst and 7189 write 3. Linux writes 33h, and a board reads 33h back (hardware dumps).

### Cache and host-path flush registers

The RRG names these registers but describes none of their bits. The bits below come from the drivers.

| MMIO | Register | Bits | Use |
| --- | --- | --- | --- |
| 1714h | DSTCACHE_CTLSTAT | [1:0] DC_FLUSH (3), [3:2] DC_FREE (3), 31 DC_BUSY | 2D destination cache. Fh flushes and frees it. The RRG lists it as W (p. 2-123), but Linux fbdev polls bit 31 (DDX radeon_reg.h, Linux) |
| 342Ch | RB2D_DSTCACHE_CTLSTAT | as 1714h | The same cache. Linux radeonfb calls this offset broken; NetBSD polls its bit 31; XP in-box flushes it from the ring |
| 325Ch | RB3D_DSTCACHE_CTLSTAT | [1:0] DC_FLUSH, [3:2] DC_FREE, 31 DC_BUSY | 3D colour cache; Fh flushes all. Linux UMS and X set Fh and poll bit 31 on R100 to RV280 |
| 3254h | RB3D_ZCACHE_CTLSTAT | 0 ZC_FLUSH, 2 ZC_FREE, 31 ZC_BUSY | Z cache; 5 flushes all; Linux writes it from the ring only (r100_fence_ring_emit) |
| 130h | HOST_PATH_CNTL | 26 HDP_SOFT_RESET, 27 HDP_READ_BUFFER_INVALIDATE, [30:28] WC_TIMEOUT | Host data path; the Linux KMS fence writes bit 27 and then the old value (r100_ring_hdp_flush; [Bus](ati-radeon-bus.md)) |

The model keeps no colour, Z or host-path read cache: a flush has nothing to write back, so the CTLSTAT registers read
0, DC_BUSY and ZC_BUSY clear, after any write, from the ring or the CPU (`dstcache_ctlstat_tests`,
`threed_cache_ctlstat_tests`), and a CPU read after engine writes sees them with or without the HDP flush (`hdp_tests`).

### GUI and video DMA

The two channels copy descriptor lists between memory and registers without the CPU.

| MMIO | Register | Access | Bits | Meaning |
| --- | --- | --- | --- | --- |
| 780h | DMA_GUI_TABLE_ADDR | W | 0 CP_SYNC, [31:4] TABLE_ADDR | Queue a descriptor table at an MC address. With CP_SYNC the ME may not write the backbone while the table runs (M6 RRG p. 2-135). No driver sets CP_SYNC |
| 784h | DMA_GUI_SRC_ADDR | R | [31:0] | Current source address (p. 2-135) |
| 788h | DMA_GUI_DST_ADDR | R | [31:0] | Current destination address (p. 2-135) |
| 78Ch | DMA_GUI_COMMAND | R | as the descriptor command | Current command; BYTE_COUNT is the bytes left (p. 2-135) |
| 790h | DMA_GUI_STATUS | RW | [4:0] DTAQ_AVAIL (R), [11:8] LAST_TABLE_NUM (R), [15:12] CURRENT_TABLE_NUM (R), 20 ABORT_EN, 21 ACTIVE (R), [23:22] SWAP | Free table-queue entries; last queued and current entry; abort; busy; swap of the descriptor fetch (p. 2-136) |
| 794h | DMA_GUI_ACT_DSCRPTR | R | [31:4] | Address of the active descriptor (p. 2-137) |
| 7A0h–7B4h | DMA_VID_* | | the same layout | Video channel. Not in the RRG; used by Haiku (STATUS at 7B0h, ACTIVE bit 21) and by Catalyst 6.2 |

Descriptor (16 bytes, dword aligned): source address, destination address, command, reserved. The command word:

| Bits | Field | Meaning |
| --- | --- | --- |
| [20:0] | BYTE_COUNT | Bytes to move |
| [23:22] | SRC_SWAP | Swap of the source data, encoded as BUF_SWAP |
| [25:24] | DST_SWAP | Swap of the destination data |
| 26 | SAS | 1 = the source is a register-space address |
| 27 | DAS | 1 = the destination is a register-space address |
| 28 | SAIC | 1 = do not advance the source address |
| 29 | DAIC | 1 = do not advance the destination address |
| 30 | INTDIS | 1 = no interrupt at the end of the list |
| 31 | EOL | Last descriptor of the table |

The GUI channel's table queue is 2 deep and the video channel's 8 deep. Catalyst 6.2 waits for DTAQ_AVAIL to read 2
and 8 before it starts the engines. On an R100 (5144h) it then also waits for A10h [15:0] to read 3333h; the RRG has
no register at A10h. XP in-box Direct3D starts a GUI DMA table after each fence.

### Interrupt bits

GEN_INT_CNTL (MMIO 40h) enables and GEN_INT_STATUS (MMIO 44h) latches; a status bit is W1C. Both are in
[Bus and memory](ati-radeon-bus.md). The bits this block raises (M6 RRG pp. 2-84 to 2-87):

| Bit | Status field | Raised by |
| --- | --- | --- |
| 19 | GUI_IDLE_STAT | The engine idle (RRG gives no more); reads 1 after reset |
| 25 | SW_INT | Writing GEN_INT_STATUS with SW_INT_SET (bit 26) = 1, from the CPU or from the stream |
| 30 | GUIDMA_STAT | The GUI DMA channel finishing a descriptor with EOL set and INTDIS clear |
| 31 | VIDDMA_STAT | The same for the video channel |

The RRG lists no ring-empty or packet interrupt. A driver that wants an interrupt from the stream ends a batch with a
type-0 write of SW_INT_SET (Linux).

## CP address space

The CP uses MC addresses for all of these: CP_RB_BASE, CP_IB_BASE, CP_RB_RPTR_ADDR, SCRATCH_ADDR, the DMA tables, and
DMA addresses with SAS or DAS clear. The memory controller routes each address
([Bus and memory](ati-radeon-bus.md)):

| Address in | Goes to |
| --- | --- |
| MC_FB_LOCATION's window | Video memory at (address − window start), wrapping at the memory size |
| MC_AGP_LOCATION's window (AGP board) | The bus at AGP_BASE + (address − window start), which the chipset's GART maps |
| Anything else | The PCI GART: inside AIC_LO_ADDR..AIC_HI_ADDR through its page table, otherwise as AIC_CNTL says |

While bus mastering is off (COMMAND BUS_MASTER_EN clear or BUS_CNTL BUS_MASTER_DIS set), the CP fetches no packet
with a dword on the bus: the ring or the IB holds there, busy, and goes on at the COMMAND or BUS_CNTL write that
opens both ([Bus and memory](ati-radeon-bus.md#bus-interface)).

Where the traced drivers place the ring and the copies:

| Driver | Board | Ring | RPTR copy | Scratch copies | UMSK |
| --- | --- | --- | --- | --- | --- |
| Catalyst 6.2 (Windows 98) | 7000 PCI | E4100000h, 1 MB, PCI GART | E4000020h | E4000000h | FFh |
| ATI 4.13.7189 (Windows 98) | 7200 AGP | EA000000h, the AGP window's start | 0D659030h | 0D659020h | Fh |
| Catalyst 6.13.3276 (Windows XP) | 7200 AGP | E8000000h, the AGP window | 019B2190h | – | 0 |
| XP in-box ati2mtag 6.14.10.6462 | 7200 AGP | runs its IBs from the AGP window at E8000000h | | | |
| Linux UMS | | GART | the rptr page | RPTR copy + 32 | 7 |
| Linux KMS | | GTT | writeback page + 1024 (RB_NO_UPDATE set) | writeback page (not used) | 0 |
| Haiku | | PCI GART | page + 0 | page + 32 | 3Fh |

The 7189 driver puts the RPTR copy at the place SCRATCH_REG4's copy would use. With UMSK Fh, REG4 is not copied.
Linux KMS disables writeback before the R300 ("often unreliable on pre-r300", Linux radeon_device.c), so it polls
CP_RB_RPTR and the scratch registers by MMIO.

## PM4 packets

### Headers

Bits [31:30] of the first dword give the packet type (DDX radeon_reg.h, Linux r100d.h; the Rage 128 SDK CCE pages for
the shared format).

| Type | Header | Body | Dwords in all |
| --- | --- | --- | --- |
| 0 | BASE_INDEX [12:0], ONE_REG_WR 15, COUNT [29:16] | COUNT + 1 values, to the register at BASE_INDEX × 4 and on, 4 bytes apart; all to the one register with ONE_REG_WR | COUNT + 2 |
| 1 | REG_INDEX1 [10:0], REG_INDEX2 [21:11] | Two values: to REG_INDEX1 × 4, then to REG_INDEX2 × 4 | 3 |
| 2 | – | none: a filler (80000000h) | 1 |
| 3 | opcode [15:8], COUNT [29:16] | COUNT + 1 dwords for the operation | COUNT + 2 |

- BASE_INDEX is 13 bits in Linux KMS (R100_CP_PACKET0_GET_REG, mask 1FFFh) and 11 bits in the DDX header (7FFh). The
  traced drivers write RB3D_DSTCACHE_CTLSTAT with index C97h, and Linux writes the TCL ports at 2200h and up, so at
  least 12 bits are decoded. This chapter follows KMS: a type-0 packet reaches MMIO 0h–7FFCh. The R5xx guide calls
  [14:13] reserved (hint). No driver writes an index of 1000h or more; index 1578h writes MMIO 55E0h, not
  SCRATCH_REG0 (`type0_index_tests`).
- Type 1: X shifts REG_INDEX2 by 11 and the Linux DRM header by 15. Their masks agree on [21:11]. No traced driver
  sends type 1, and Linux KMS rejects it.
- COUNT is 14 bits, so a body has at most 16384 dwords. The DDX caps a packet at 4096 dwords
  (RADEON_CP_PACKET_MAX_DWORDS). Catalyst 6.11 pads IBs with NOPs of up to 1567 dwords.

### Type-3 opcodes

A header is `C0000000h | COUNT << 16 | opcode << 8`. The bodies below list dwords from [0]. The 2D fields (GMC,
pitch-offset, colours, coordinates) are in [2D](ati-radeon-2d.md); VTX_FMT, VF_CNTL and vertex data are in
[3D](ati-radeon-3d.md) and [TCL](ati-radeon-tcl.md).

| Opcode | Name | Body | Seen in |
| --- | --- | --- | --- |
| 10h | NOP | COUNT + 1 ignored dwords | 7189 ICD (C00A1000h ahead of state); Catalyst 6.11 IB padding; 6.13.3276's XP 2D driver (decompiled); Mesa KMS (one dword after each packet, its relocation index) |
| 11h–18h, 1Ah–1Ch | non-GMC 2D forms | The 91h–98h, 9Ah–9Ch body without the GMC dword and its settings, using the latched state | Named in the Rage 128 headers; the R5xx guide says opcode bit 7 marks a GMC dword (hint) |
| 19h | NEXT_CHAR | y << 16 \| x, h << 16 \| w, host data | XP in-box glyphs, after an empty 94h |
| 1Dh | PLY_NEXTSCAN | h << 16 \| top, then (end << 16 \| start) dashes | – |
| 1Eh | SET_SCISSORS | SC_TOP_LEFT, SC_BOTTOM_RIGHT | XP in-box |
| 23h | 3D_RNDR_GEN_INDX_PRIM | [0] MC address of the vertices, [1] the largest index (KMS checker; Mesa 7.7.1 sends 0 and draws, so not a limit), [2] VTX_FMT, [3] VF_CNTL, then 16-bit indices two to a dword, the first in the low half | Mesa R100 under Linux (every draw); R100 and R200 only (Linux) |
| 24h | LOAD_MICROCODE | unknown | Named only |
| 25h | (unnamed) | Laid out as 29h: VTX_FMT, VF_CNTL, vertices | Catalyst 6.2 OpenGL; 7189 depth-box clears; Catalyst 6.11 menu fade |
| 26h | WAIT_FOR_IDLE | One dword (0, 11111111h); the stream goes on once the engines are idle: the CP holds every packet until the engines are done, so the next one waits as 26h asks (`wait_for_idle_packet_tests`, `wait_for_idle_tests`) | XP 2D fence (sub_360DA), XP Direct3D FastZClear, ATI OpenGL (decompiled); Linux radeon_drv.h, UMS allow-list |
| 28h | 3D_DRAW_VBUF | [0] VTX_FMT, [1] VF_CNTL; vertices from the 2Fh arrays | Mesa (non-default path) |
| 29h | 3D_DRAW_IMMD | [0] VTX_FMT, [1] VF_CNTL (walk 3), then vertices | Catalyst and XP in-box Direct3D; Linux UMS depth clear; EXA Composite |
| 2Ah | 3D_DRAW_INDX | [0] VTX_FMT, [1] VF_CNTL (walk 1), then 16-bit indices two to a dword | Mesa (non-default path) |
| 2Ch | LOAD_PALETTE | [0] SCALE_DATATYPE: 1 = 16 entries, 2 = 256; then the entries into the source CLUT | XP in-box Direct3D (256 RGB565 entries); layout from the R5xx guide (hint) |
| 2Fh | 3D_LOAD_VBPNTR | [0] array count n (≤ 12 for Linux UMS). Per pair of arrays: size0 [7:0] \| stride0 [15:8] \| size1 [23:16] \| stride1 [31:24], then addr0, addr1. An odd last array: size \| stride << 8, then its address. Sizes and strides in dwords | 7189 Direct3D (loads, draws no VBUF); Mesa |
| 30h, 31h | MPEG_IDCT_MACROBLOCK(_REV) | 31h: one MPEG-2 macroblock for the IDCT and motion-compensation engine, the Rage 128's ([3D](ati-radeon-3d.md#mpeg-2-motion-compensation)) | ATI's XP 2D driver 6.13.3276 and 4.13.7189's Direct3D driver emit 31h for DirectX VA, none 30h (decompiled); both named in Linux UMS |
| 32h | 3D_CLEAR_ZMASK | [0] first tile, [1] tile count, [2] clear mask | Catalyst 6.2 and 7189 each frame; Linux UMS |
| 33h–37h | INDX_BUFFER, 3D_DRAW_*_2, 3D_CLEAR_HIZ | R200 microcode only (Linux UMS) | – |
| 91h | CNTL_PAINT | GMC settings, then rectangles as corner pairs (y << 16 \| x), bottom-right excluded | Catalyst 6.2 |
| 92h | CNTL_BITBLT | GMC settings, then (sx << 16 \| sy, dx << 16 \| dy, w << 16 \| h) triples | Catalyst 6.2 desktop and Direct3D present |
| 93h | CNTL_SMALLTEXT | GMC (destination bits only), foreground colour, base y << 16 \| x, then per glyph one or two header dwords, as the [microcode build](#microcode-builds) has it, and its bitmap | Catalyst 6.2 and 7189 glyphs |
| 94h | CNTL_HOSTDATA_BLT | GMC settings, brush, foreground, background, y << 16 \| x, h << 16 \| w, data dword count, data | Every traced driver |
| 95h | CNTL_POLYLINE | GMC settings, then one y << 16 \| x point per dword | Catalyst 6.2 |
| 98h | CNTL_POLYSCANLINES | GMC settings, count, then per entry: span count, h << 16 \| y, spans (xr << 16 \| xl) | Catalyst 6.2 |
| 9Ah | CNTL_PAINT_MULTI | GMC settings, then (x << 16 \| y, w << 16 \| h) pairs | Every traced driver |
| 9Bh | CNTL_BITBLT_MULTI | GMC settings, then (sx << 16 \| sy, dx << 16 \| dy, w << 16 \| h) triples | Every traced driver; Linux copies |
| 9Ch | CNTL_TRANS_BITBLT | GMC settings, CLR_CMP_CNTL, source reference, destination reference, source xy, destination xy, size | Catalyst 6.11 |

The "GMC settings" are the GMC dword and the optional dwords its low bits select: source and destination
pitch-offset, scissors, then the brush ([2D](ati-radeon-2d.md)). The model also takes 99h as a GMC form of 19h, as the
Rage 128 SDK's CNTL_NEXT_CHAR; no R100 header names it.

### Worked example

This ring is used by the repository's cp_tests. CP_RB_BASE is E4100000h and the IB is at E4002000h.

| Dword | Value | Decodes as |
| --- | --- | --- |
| 0 | 00000579h | Type 0, BASE_INDEX 579h → MMIO 15E4h (SCRATCH_REG1), 1 value |
| 1 | CAFE0001h | SCRATCH_REG1; copied to SCRATCH_ADDR + 4 when UMSK bit 1 is set |
| 2 | 00010004h | Type 0, BASE_INDEX 4 → MMIO 10h (BIOS_0_SCRATCH), COUNT 1: 2 values |
| 3, 4 | 11h, 22h | BIOS_0_SCRATCH, BIOS_1_SCRATCH |
| 5 | 80000000h | Type 2 |
| 6 | C0001000h | Type 3 NOP, COUNT 0: 1 body dword |
| 7 | 0 | NOP body |
| 8 | 000101CEh | Type 0, BASE_INDEX 1CEh → 738h, COUNT 1: CP_IB_BASE, CP_IB_BUFSZ |
| 9, 10 | E4002000h, 2 | The IB: 0000057Ah BEEF0002h (SCRATCH_REG2) runs here |

With CP_RB_WPTR = 11, nothing runs until CP_CSQ_CNTL 80000000h turns the ring on. Then RPTR reads 11, and the copy at
CP_RB_RPTR_ADDR reads 11.

## Execution

- **Start.** The CP fetches when CSQ_MODE enables the stream and ME_MODE is 1. It runs to WPTR, then waits for the
  next WPTR write.
- **Indirect buffers.** A CP_IB_BUFSZ write from the stream switches to the IB. At its end the CP goes on with the
  next ring packet.
- **Restarting.** With RB_RPTR_WR_ENA set, a WPTR write first moves RPTR to CP_RB_RPTR_WR. The R5xx guide's clean
  reset uses this to start somewhere other than dword 0 (hint).
- **PIO mode** (X.org kdrive, CSQ_MODE 1):
  1. Write each dword to 1000h + 4n, wrapping after 11FCh (a 128-dword window).
  2. Compute room from CP_CSQ_STAT: diff = WPTR_PRIMARY − RPTR_PRIMARY; room = −diff if diff < 0, else
     size − diff, where size is CP_CSQ_CNTL [7:0] read after setting the mode.
  3. Copy IBs through the same window; CP_IB_BASE is not used.
  4. To stop: CP_ME_CNTL 0, CP_CSQ_CNTL 0, then an engine reset.
  The R5xx guide adds that in PIO mode CP_IB_BUFSZ must still be written before the queue fills (hint).
- **Unknown opcodes.** The RRG does not say what an unknown type-3 opcode does.

## Synchronisation

### Implicit: ISYNC_CNTL

ISYNC_CNTL makes register writes wait for the other engine, so that the 2D and 3D engines can share surfaces. It acts on
the host's writes, which wait in the command FIFO; the CP's stream already waits for the engines before each packet.
With 3, as Catalyst and 7189 write, a 2D write waits for 3D and a 3D write waits for 2D. With 33h, as Linux writes, a
WAIT_UNTIL write and scratch writes also wait for 2D and 3D idle. That makes a scratch fence mean "engines done", not
just "CP got here". The R5xx guide notes that without such a wait a scratch copy only shows that the CP has parsed up
to that point (hint).

### Explicit: WAIT_UNTIL

A WAIT_UNTIL write stalls in the command FIFO until all its conditions hold, and later writes queue behind it (RRG).
From the stream, it holds every packet after it. The host's writes to 1400h–1EFFh and from 2000h up go through the
command FIFO (R5xx guide 10.1.14); the DDX writes WAIT_UNTIL by MMIO after its fills (radeon_exa_funcs.c). Typical
uses:

- **Flip, then draw** (XP in-box Direct3D):
  1. From the ring: CRTC_OFFSET_CNTL, WAIT_UNTIL 30000h, CRTC_OFFSET.
  2. The next frame's IB starts with WAIT_UNTIL 1, so that it draws into the old front buffer only after the CRTC has
     taken the new one.
- **Flush, then fence**: write the cache CTLSTAT registers, then WAIT_UNTIL the IDLECLEAN bits, then the scratch
  register.

### Idle and flush protocol

A wait for idle has to cover three things:

- the ring and the command FIFO: RPTR reaches WPTR, and CMDFIFO_AVAIL reads 40h;
- the engines: RBBM_STATUS bit 31 clears;
- the destination caches: a flush, and the busy bit clearing.

The sequences are under [Programming sequences](#wait-for-idle-from-the-cpu). The render backends cache destination
data: WAIT_2D_IDLECLEAN and WAIT_3D_IDLECLEAN wait until it is out of the backend and the MC (RRG), and the CTLSTAT
registers flush the caches. Every driver sets the FREE bits together with the FLUSH bits; no source says what FREE
does on its own.

### Fences and ages

- A fence is a scratch register write from the stream. The host compares the copy in memory, or the register itself,
  with the value it expects.
- Linux UMS keeps ages in fixed registers: SCRATCH_REG0 is the frame age (after a swap or flip), REG1 the dispatch age
  (after each DMA buffer), REG2 the clear age, and REG3 the software-interrupt sequence.
- Linux KMS uses one scratch register per ring as the fence sequence.
- XP in-box Direct3D counts up in SCRATCH_REG4. Catalyst 6.2 writes SCRATCH_REG5 from the ring.

## Interrupts

A stream raises an interrupt by writing 04000000h (SW_INT_SET) to GEN_INT_STATUS (type-0 header 00000011h). That
latches SW_INT, bit 25, which raises INTA if GEN_INT_CNTL bit 25 (SW_INT_EN) is set.

- **Linux UMS IRQ_EMIT**: SCRATCH_REG3 = seq, then SW_INT_SET. The waiter sleeps until SCRATCH_REG3 ≥ seq.
- **Linux KMS**: SW_INT_SET at the end of every fence.
- **Acknowledge**: write 02000000h (SW_INT_AK) to GEN_INT_STATUS.

GUI_IDLE (bit 19) and the DMA bits are described under [Interrupt bits](#interrupt-bits). 7189 and 6.13.3276 write
GEN_INT_CNTL 0 while they start the CP.

## Timing

ATI's documents give no timing for the CP or the engines. The R100 has two pixel pipelines and the RV100 one
(Wikipedia, AnandTech). Engine time matters to drivers: with engines that took no time, Catalyst 6.2 under 3DMark99
never waited and submitted frames as fast as the emulated CPU could. The model therefore charges engine time.

| Quantity | Model |
| --- | --- |
| Op cost | clocks = max(F / P, B × SCLK / (W × MCLK)), at SCLK |
| F | Fragments a 3D draw or fill covers (gfx3d coverage); 0 for 2D ops |
| P | Pixel pipelines: 2 on the R100, 1 on the RV100 |
| B | Bytes the op moves in memory (2D: ati_2d_op_bytes; 3D: gfx3d coverage, every texel read counted) |
| W | Bytes per MCLK: 8 × channels reached, ×2 for DDR, ÷2 in the RV100's half mode ([Bus](ati-radeon-bus.md)) |
| Queue | Ops run back to back on one engine timeline. Until the BIOS sets the PLLs, SCLK and MCLK are 0 and ops take no time |
| Status | While the timeline is busy, RBBM_STATUS shows GUI_ACTIVE plus the blocks the work uses: E2 and RB2D (00060000h) for 2D; SE, RE, TAM, TDM, PB and RB3D (01F80000h) for 3D |
| Not modelled | Triangle setup time, the texture cache, HyperZ, and a 2D pixel rate slower than memory |

**The CP hold.** Before each packet the CP checks the engine timeline. If an earlier op is still running, the CP
stops and sets a timer for the op's end, then goes on. So these all move at the engines' pace, not the host CPU's:

- CP_RB_RPTR, and its copy at each RB_BLKSZ block and as the ring empties;
- the scratch fences behind a draw;
- the RBBM_STATUS busy bits.

Worked example (engine_time_tests), on the Radeon 7000 PCI after the BIOS clock setup:

1. SCLK = MCLK = 148.5 MHz. One 64-bit DDR channel gives W = 16.
2. A PAINT_MULTI fill of the 640x480 8 bpp desktop writes 307,200 bytes: 307,200 / 16 = 19,200 clocks, which is
   19,200 / 148.5 MHz = 129.3 µs.
3. While it runs, RBBM_STATUS reads 80070140h (GUI_ACTIVE, RB2D, E2, CP_CMDSTRM_BUSY, HIRQ_ON_RBB, 64 FIFO entries
   free) and CP_STAT reads C0000800h, the fence's dwords waiting in the primary queue.
4. The SCRATCH_REG1 write behind the fill lands 129.3 µs later. Then RBBM_STATUS reads 140h and CP_STAT 0.

On the 7200 with both channels and DDR, W = 32.

## Programming sequences

All values are hex dwords. "Ring:" lines are dwords placed in the ring.

### CP init from reset, Linux KMS (r100_cp_init, 1 MB ring)

1. Wait for GUI idle: RBBM_STATUS [6:0] = 40h, then bit 31 = 0.
2. CP_ME_RAM_ADDR = 0. Then 256 × (CP_ME_RAM_DATAH, CP_ME_RAM_DATAL) from R100_cp.bin.
3. CP_RB_WPTR_DELAY = 64.
4. CP_RB_CNTL = 08040911h: RB_BUFSZ 17, RB_BLKSZ 9, MAX_FETCH 1, RB_NO_UPDATE.
5. CP_RB_BASE = the ring's MC address.
6. CP_RB_CNTL = 88040911h, adding RB_RPTR_WR_ENA. CP_RB_RPTR_WR = 0. CP_RB_WPTR = 0, which sets RPTR to 0.
7. CP_RB_RPTR_ADDR = writeback page + 1024. SCRATCH_ADDR = writeback page.
8. Writeback is off before the R300, so: SCRATCH_UMSK = 0, CP_RB_CNTL = 08040911h, then wait 10 µs.
9. CP_CSQ_MODE (744h) = 1050h. CP_RB_WPTR_DELAY = 0. CP_CSQ_MODE = 4D4Dh. CP_CSQ_CNTL = 40000000h.
10. Turn on PCI bus mastering.
11. Ring: `000005C9 00000033` (ISYNC_CNTL 33h). Commit.
12. Ring test: SCRATCH_REGn = CAFEDEADh by MMIO. Ring: `0000057x DEADBEEF`. Commit, then poll SCRATCH_REGn by MMIO for
    up to 100 ms.

### CP init from reset, Linux UMS (radeon_do_init_cp, then CP_START)

1. Load the microcode as above.
2. CP_RB_BASE = the ring's GART address. CP_RB_WPTR_DELAY = 0. CP_RB_WPTR = CP_RB_RPTR. CP_RB_RPTR_ADDR = the rptr
   page.
3. CP_RB_CNTL = 00040911h (copy on).
4. SCRATCH_ADDR = CP_RB_RPTR_ADDR + 32. SCRATCH_UMSK = 7.
5. Clear BUS_CNTL BUS_MASTER_DIS. Zero SCRATCH_REG0–2 and their copies. ISYNC_CNTL = 33h by MMIO.
6. Engine reset:
   1. Flush RB3D_DSTCACHE_CTLSTAT.
   2. Force the MCLKs on in PLL MCLK_CNTL.
   3. RBBM_SOFT_RESET |= 7Fh, read it back, clear 7Fh, read it back.
   4. Restore MCLK_CNTL.
   5. CP_RB_WPTR = CP_RB_RPTR.
   The ring registers, SCRATCH_* and the ME RAM must survive this reset: CP_START does not program them again.
7. Writeback test: copy of REG1 = 0, SCRATCH_REG1 = DEADBEEFh by MMIO, poll the copy. If the copy never changes, set
   RB_NO_UPDATE and UMSK 0.
8. CP_START: wait for idle, then CP_CSQ_CNTL = 40000000h. Ring: `000005C9 00000033`, `00000C97 0000000F`,
   `00000C95 00000005`, `000005C8 00070000`. Commit.

### CP init, Catalyst 6.2 on Windows 98 (Radeon 7000 PCI, boot)

1. Set up the PCI GART: AIC_PT_BASE, AIC_LO_ADDR E4000000h, AIC_HI_ADDR E7FFFFFFh, AIC_CNTL 2 then 3. MC_FB_LOCATION
   E3FFE000h.
2. CP_CSQ_CNTL = 0 (read back). RBBM_SOFT_RESET = 25h (CP, SE, E2), read back, then 0.
3. CP_RB_CNTL = 00080000h. CP_RB_WPTR_DELAY = 0. CP_RB_CNTL = 00080F11h. CP_RB_BASE = E4100000h. SCRATCH_UMSK = 0.
   SCRATCH_ADDR = E4000000h. SCRATCH_UMSK = FFh. CP_RB_RPTR_ADDR = E4000020h. CP_RB_CNTL = 00080F11h.
4. CP_CSQ_CNTL = 0. Soft reset 25h, then 0. CP_RB_WPTR = CP_RB_RPTR (0). ISYNC_CNTL = 3.
5. CP_CSQ_CNTL = 80000000h. CP_RB_WPTR = 0.
6. CP_ME_CNTL = 401F0000h. CP_ME_RAM_ADDR = 0. 256 words.
7. SCRATCH_REG3, 2, 1, 0 = 0, 1, 0, 1. CP_RB_WPTR = 0. ISYNC_CNTL = 3. The 2D defaults by MMIO. HOST_PATH_CNTL =
   70000000h.
8. Write the first packets. CP_RB_WPTR = 1Ch. Poll the copies in memory, with no register reads.

### CP init, ATI 4.13.7189 on Windows 98 (Radeon 7200 AGP, boot)

1. GEN_INT_CNTL = 0. CP_CSQ_CNTL = 0. RBBM_SOFT_RESET = 25h, read back, then 0. ISYNC_CNTL = 3.
2. MC_FB_LOCATION = E3FFE000h. HOST_PATH_CNTL = 70000000h.
3. CP_ME_CNTL = 401F0000h. CP_ME_RAM_ADDR = 0. 256 words.
4. CP_RB_RPTR_ADDR = 0D659030h. CP_RB_WPTR = 0. CP_RB_WPTR_DELAY = 0. CP_RB_BASE = EA000000h.
5. SCRATCH_ADDR = 0D659020h. SCRATCH_UMSK = Fh. AGP_BASE = EA000000h. MC_AGP_LOCATION = EBFFEA00h.
6. CP_RB_CNTL = 00080F11h. CP_CSQ_CNTL = 80000000h. CP_RB_WPTR = 2. RBBM_STATUS reads 140h.

### CP init, Catalyst 6.13.3276 on Windows XP (Radeon 7200 AGP, install to desktop)

1. CP_RB_WPTR_DELAY = 0. CP_RB_CNTL = 00083F11h (RB_BLKSZ 3Fh). CP_RB_BASE = E8000000h. SCRATCH_UMSK = 0.
   CP_RB_RPTR_ADDR = 019B2190h.
2. Twice: CP_CSQ_CNTL = 0; RBBM_SOFT_RESET = 25h, then 0; CP_RB_WPTR = CP_RB_RPTR; ISYNC_CNTL = 3;
   GEN_INT_CNTL = 0.
3. CP_CSQ_CNTL = 20000000h (ring only). AGP_BASE = E8000000h. MC_AGP_LOCATION = E9EFE800h.
4. CP_ME_CNTL = 401F0000h. Load the ME RAM. SCRATCH_REG3–0 = 0, 1, 0, 1.
5. CP_RB_WPTR = 10h, 20h, ..., reading RBBM_STATUS (140h) after each write.
6. Later it runs the start again with CP_CSQ_CNTL = 80000000h, which also enables IBs.

### Submit packets on the ring

1. Wait until the free count F (see [Ring buffer](#ring-buffer)) exceeds n, plus padding.
2. Write each dword d to `CP_RB_BASE + 4 × (w mod N)`, then w = w + 1.
3. Pad with 80000000h until w is a multiple of 16 (Linux; optional).
4. Memory barrier. CP_RB_WPTR = w mod N.
5. Read CP_RB_WPTR (KMS) or CP_RB_RPTR (UMS) back to post the write.

### Run an indirect buffer

1. Fill the IB with whole packets. Linux UMS pads it to an even dword count with 80000000h.
2. Ring: `000101CE`, the IB's MC address, the IB's length in dwords.
3. Optionally follow it with a fence. Linux KMS first writes `PACKET0(rptr_save_reg) = wptr + 5`.

The Linux KMS IB test uses an 8-dword IB: `0000057x DEADBEEF 80000000 × 6`.

### Wait for idle from the CPU

1. Wait until CP_RB_RPTR, or its copy, equals the WPTR written. With a stream running, first submit the flush
   sequence below.
2. Poll RBBM_STATUS until [6:0] = 40h, then until bit 31 = 0.
3. On the R100 to RV280, Linux UMS and X do a read-modify-write of RB3D_DSTCACHE_CTLSTAT to set Fh, then poll bit 31
   until 0. Linux fbdev uses DSTCACHE_CTLSTAT (1714h) the same way.

### Wait for idle and fence from the stream

```
00000C97 0000000F      ; RB3D_DSTCACHE_CTLSTAT: flush and free the 3D colour cache
00000C95 00000005      ; RB3D_ZCACHE_CTLSTAT: flush and free the Z cache
000005C8 00030000      ; WAIT_UNTIL 2D_IDLECLEAN | 3D_IDLECLEAN
0000004C hpc|08000000  ; HOST_PATH_CNTL with READ_BUFFER_INVALIDATE
0000004C hpc           ; and back
0000057x seq           ; SCRATCH_REGx = seq: the fence
00000011 04000000      ; GEN_INT_STATUS SW_INT_SET: raise SW_INT
```

This is the Linux KMS fence (r100_fence_ring_emit). The 2D-only forms used by the traced Windows drivers:

| Driver | Ring dwords |
| --- | --- |
| XP in-box, after a 2D batch | `00000D0B 0000000F` (RB2D_DSTCACHE_CTLSTAT), `000005C8 00010000`, `0000057C n` (SCRATCH_REG4), PACKET2 padding |
| XP in-box, before host data | `000005C5 0000000F` (DSTCACHE_CTLSTAT), `0000057D 0`, `000005C8 00040000` |
| Catalyst 6.2 | `00000C97 0000000F`, `000005C8 00010000`; and `0000057D n`, two PACKET2, `0000057D 0`, `000005C8 00040000` before a blit |

### Reset the CP

The R5xx guide's sequence (hint), which Linux follows:

1. CP_CSQ_CNTL = 0 (and CP_CSQ_MODE = 0).
2. RBBM_SOFT_RESET = 1 (CP), read it back, then 0.
3. To resume somewhere other than dword 0: set RB_RPTR_WR_ENA and write CP_RB_RPTR_WR.
4. CP_RB_WPTR = the read pointer, so the ring is empty.
5. Clear RB_RPTR_WR_ENA.
6. CP_CSQ_CNTL = the mode.

Linux KMS r100_asic_reset pulses RBBM_SOFT_RESET 5Ch (SE, RE, PP, RB), then 1 (CP), 500 ms each. Before that it sets
CP_CSQ_CNTL 0, RB_RPTR_WR_ENA, CP_RB_RPTR_WR 0 and CP_RB_WPTR 0. Catalyst and 7189 pulse 25h. X pulses 7Dh (no HI) on
R100-class parts, then resets the host data path with HOST_PATH_CNTL bit 26.

## Driver flows

The per-driver detail is in [Drivers](ati-radeon-drivers.md).

- **Catalyst 6.2, Windows 98, Radeon 7000 PCI.**
  - Setup: ring, copies and scratch in the PCI GART window; CSQ_MODE 8.
  - The desktop is drawn by CP packets only. Type-0 packets write DEFAULT_PITCH_OFFSET, DEFAULT_SC_BOTTOM_RIGHT,
    SCRATCH_REG5, WAIT_UNTIL and RB3D_DSTCACHE_CTLSTAT.
  - Outside the ring it writes only CP_RB_WPTR and display registers.
  - Its OpenGL driver draws with 25h; its Direct3D driver with 29h and 2Fh. It clears depth with 32h.
  - With no CP it hangs at the boot logo.
- **ATI 4.13.7189, Windows 98, Radeon 7200 AGP.** The ring is at the start of the AGP window, and the copies are in
  system memory. Its OpenGL ICD on revision 3 and later boards puts NOP C00A1000h ahead of the state.
- **XP SP3 in-box ati2mtag 6.14.10.6462.**
  - 2D batches end in an RB2D flush, WAIT_UNTIL 10000h and a SCRATCH_REG4 count.
  - Direct3D flips from the ring and starts each frame's IB with WAIT_UNTIL 1, then queues a GUI DMA table after each
    fence.
  - Before each glyph run it writes HOST_PATH_CNTL 0 outside the ring.
  - On the 7200 its IBs are in the AGP window.
- **Catalyst 6.11, Windows XP.** The in-box driver's packets plus 9Ch. IBs are padded with NOPs of up to 1567 dwords.
  WAIT_UNTIL 40000h and 10000h.
- **Catalyst 6.13.3276, Windows XP, Radeon 7200.** It starts with the ring only (CSQ_MODE 2), then mode 8. It turns
  scratch copies off and reads RBBM_STATUS after each WPTR write.
- **Linux 2.6.32 UMS and 6.12 KMS, Mesa 7.7.1 R100.**
  - CSQ_MODE 4, ISYNC 33h.
  - Fences go through scratch registers and SW_INT. KMS polls by MMIO, because writeback is off before the R300.
  - Mesa draws only with 23h, each packet followed by a one-dword relocation NOP. On the RV100 its draws leave
    TCL_ENABLE clear (VF_CNTL 164h).

## Verify

The tests are in `tests/video/ati/vid_ati_radeon_test.c` and run as the `ATI.Radeon` ctest (`ati_radeon_tests`).

| Test function | Checks |
| --- | --- |
| `cp_tests` | Reset status (RBBM_STATUS 140h at both offsets, CP_STAT 0, ME_CNTL 40000000h); RBBM_SOFT_RESET and its mirror; WAIT_UNTIL's read value and ISYNC_CNTL's mask; scratch copies, including CPU writes; the ME RAM's 6-bit high part; type 0, type 2, NOP and an IB from the ring; nothing running before CSQ_MODE; partial packets waiting; ME_MODE 0; RB_RPTR_WR_ENA; wrap on an 8-dword ring; RB_NO_UPDATE; BUF_SWAP 2 |
| `max_fetch_tests` | MAX_FETCH 0, 1 and 2 kept in CP_RB_CNTL; a ring runs alike under each |
| `rptr_copy_tests` | The RPTR copy at RB_BLKSZ 1 while held mid-block and when the ring empties; with a block longer than the ring, only as it empties |
| `rbbm_cntl_tests` | RBBM_CNTL at ECh and E44h, Fh at reset, its fields only |
| `csq_stat_tests` | CP_CSQ_STAT's pointers: equal when empty, apart by the dwords behind a hold in the ring or an IB, wrapping at 128 |
| `cp_stat_tests` | CP_STAT's CSQ_PRIMARY_BUSY and CSQ_INDIRECT_BUSY while dwords wait behind a hold |
| `csq_count_tests` | CP_CSQ_CNTL's counts: 0 for a queue that is off, 7Fh empty, less the dwords behind a wait in the ring or an IB |
| `me_busy_tests` | CP_ME_CNTL's ME_BUSY while a hold has the stream, clear once it runs out |
| `me_step_tests` | ME_MODE 0: each ME_STEP write runs the ring's next packet, an IB it starts whole; with ME_MODE 1 the ring runs free |
| `pio_tests` | CSQ_MODE 1: aperture dwords run as whole packets, wait behind a hold, the queue's 7Fh limit, CP_CSQ_CNTL and CP_CSQ_STAT; mode 15: IBs from the indirect aperture |
| `pio_after_bus_master_tests` | Modes 1 and 15 after a ring and an IB ran: both queues empty, the apertures' packets run |
| `eng_ev_busy_tests` | RBBM_STATUS's ENG_EV_BUSY while the stream waits at a WAIT_UNTIL |
| `wait_readback_tests` | WAIT_UNTIL reads 000FDBF1h after a CPU write and after one from the stream |
| `cpu_wait_tests` | A WAIT_UNTIL the host writes holds the host's later writes to queued registers, MM_DATA's too, in order: on a pending flip until vertical sync, on VLINE edges from when it reaches the bottom, on the 2D engine's time (the DDX's 2D_IDLECLEAN); GUI_ACTIVE and ENG_EV_BUSY meanwhile; a write outside the queued range at once; a full FIFO lets the wait go |
| `cmdfifo_avail_tests` | CMDFIFO_AVAIL at both offsets: 40h less the writes held behind a host WAIT_UNTIL, 0 when full, 40h drained |
| `isync_engine_tests` | ISYNC_CNTL bits 0 to 3 on host writes: 2D registers and triggers held while the 3D engine works, 3D ones while the 2D engine does, released at the work's end; a VLINE wait behind a held write counts edges from the bottom |
| `isync_idlegui_tests` | ISYNC_CNTL bits 4 and 5 on host writes: WAIT_UNTIL and SCRATCH_REG0–5 held while either engine works, released with the scratch copy at the work's end; a WAIT_UNTIL it holds sets no ENG_EV_BUSY and counts VLINE edges from its release |
| `wait_vline_tests` | WAIT_CRTC_VLINE, WAIT_RE_CRTC_VLINE and WAIT_FE_CRTC_VLINE line by line: the window, INV, a frame's first line, edges only after the write, ENG_DISPLAY_SELECT met |
| `soft_reset_tests` | SOFT_RESET_CP: nothing runs while it is set, the ring runs when it clears; the reset sequence drops an IB held at a wait, and a new packet runs at once |
| `cp_wait_tests` | WAIT_CRTC_PFLIP in an IB holds the IB and the ring (RBBM_STATUS 80018140h, CP_STAT C0001800h) until vertical sync takes the flip; a wait with no flip pending, and one on CRTC2, pass at once |
| `ov0_flip_wait_tests` | WAIT_OV0_FLIP passes with no stall asked for, holds from an unlock with STALL_GUI_UNTIL_FLIP and goes on at the vertical blank |
| `engine_time_tests` | Engine time and the CP hold: the 129.3 µs fill, RBBM_STATUS 80070140h, the fence landing when the timer fires, the 3D busy bits, 32 bytes a clock on the R100 |
| `wait_for_idle_packet_tests` | 26h after a fill: the scratch write behind it lands with the fill's engine time, the engines idle |
| `threed_cache_ctlstat_tests` | RB3D_DSTCACHE_CTLSTAT and RB3D_ZCACHE_CTLSTAT: Linux's flush from the ring, DC_BUSY and ZC_BUSY reading 0 |
| `hdp_tests` | HOST_PATH_CNTL from the ring as Linux's HDP flush writes it |
| `wait_for_idle_tests` | XP's 26h fence: SCRATCH_REG0-1 behind a 2D fill and 26h land when the fill's time is up |
| `isync_trig3d_tests` | TRIG3D_IDLE2D holds each 3D trigger while 2D works, not while 3D does; in the ring a 3D trigger lands after the 2D fill |
| `dma_tests` | GUI and video DMA tables, DTAQ_AVAIL 2 and 8, register-space destinations, end-of-table interrupts |
| `irq_tests` | GEN_INT latching, enables, W1C and SW_INT_SET |
| `address_space_tests` | MC routing of the addresses the CP and DMA use |
| `bus_master_gate_tests` | Bus mastering off: the ring in the GART held until BUS_MASTER_EN is set; from a ring in video memory, an IB in the GART and the ring behind it held until BUS_MASTER_DIS clears |
| `buf_swap_vram_tests` | BUF_SWAP 2: a ring in video memory runs unswapped, the IB it starts in the GART swapped |
| `ring_page_tests` | A packet to a page's end reads nothing past it (the next page above RAM, no master abort); a packet across a page boundary takes each page's own system page |
| `ring_fetch_tests` | Each packet fetched as it starts, from the ring and from an IB: a packet runs the dword an earlier packet's scratch copy wrote |
| `wptr_delay_tests` | CP_RB_WPTR_DELAY: a WPTR write held its SCLKs, the timer started again by a second write, PRE_WRITE_LIMIT 1 and 0 forcing, timer 0 and SCLK stopped at once |
| `twod_tests`, `clut_tests`, `hostdata32_tests`, `smalltext_tests` | 2D packets (9Ah, 9Bh, 94h, 93h, 1Eh, 2Ch) from the ring; SMALLTEXT under the 7189 build and an unknown one |
| `threed_setup_tests`, `threed_rect_tests`, `threed_pixel_tests`, `threed_depth_tests`, `threed_vertex_buffer_tests` | 3D packets 25h, 29h, 32h, 23h, 28h, 2Ah and 2Fh from the ring |
| `trace_tests` | `BOX_VIDEO_TRACE` lines |

Environment switches:

- `BOX_VIDEO_TRACE=1` logs every register access, and every dword the CP fetches as a `RADEON CP R` line with its MC
  address. With `fb` in the value it also logs video memory accesses. The first access to a register no block
  declares is marked `unclaimed`.
- `RADEON_GFX3D` names the gfx3d backend the engines draw with (default auto, a host GPU (Metal, Vulkan, OpenGL) else `software`). `RADEON_JIT` sets the span
  compiler.

## Open hardware checks

- **PIO mode.** Why an RV100 reads CP_STAT 80000004h after PIO packets. What a write to a full queue does. The
  ME_STAT values.
- **WAIT_UNTIL read-back.** What the read value (000FDBF1h and similar) reports.
- **Opcodes.**
  - 24h and 30h; whether 26h waits for more than the engines. For 31h, which pitch registers the engine reads and
    what a scrambled packet does without a session ([3D](ati-radeon-3d.md#mpeg-2-motion-compensation)).
  - 25h: its name and how it differs from 29h.
  - The non-GMC 2D forms 11h–1Ch on the R100.
  - What an unknown opcode does.
- **RPTR copy.** Whether the R100 also writes it when the ring empties, as the R5xx guide has it.
- **CP_RB_WPTR_DELAY.** Whether a held write starts PRE_WRITE_TIMER again, which clock it counts, and what CP_RB_WPTR
  reads meanwhile.
- **CP_CSQ_MODE (744h).** Whether the R100 has it at all; what 4D4Dh selects.
- **ME RAM.** Width (38 or 40 bits) and read-back. Whether 7189's image and R100_cp.bin behave alike. A full
  comparison of every driver's image with R100_cp.bin.
- **Type-0 BASE_INDEX.** Whether bit 12 decodes on a board; KMS and the R5xx guide say so.
- **Unnamed registers.** CP_STAT bit 29. The video DMA channel's registers at 7A0h–7B4h. MMIO A10h and the 3333h that
  Catalyst 6.2 waits for on the R100.
- **Status under load.** RBBM_STATUS with the CP enabled and the ring empty: an RV100 dump under DRI read 80010140h.
- **GUI_IDLE interrupt.** Whether it latches on every busy-to-idle change.
- **Cache CTLSTAT.** How long DC_BUSY and ZC_BUSY stay set. Whether DSTCACHE_CTLSTAT (1714h) reads back on the R100,
  since the RRG lists it as W.
- **ABORT_EN.** The DMA abort protocol.
- **Command FIFO.** How the RBBM orders the host's writes against the CP's; whether a read of a queued register waits
  behind held writes; what the host's bus does on a full FIFO. How the CP's writes fill it, for WAIT_CMDFIFO from the
  stream: the entries a type-3 packet takes.
- **Engine time.** Real engine and CP throughput, for the timing model.

## Model choices

`src/video/ati/vid_ati_radeon_cp.c`, `vid_ati_pm4.c`, `vid_ati_radeon_engine.c`, `vid_ati_radeon_dma.c`,
`vid_ati_radeon_irq.c`, `vid_ati_timeline.c`.

- **Packets run as C code.** The ME RAM keeps what is written, 6-bit high parts and the address moving after each
  DATAL access, but is never executed. With ME_MODE 0 only ME_STEP runs anything: a step runs the ring's next
  packet, and an IB that packet starts runs whole, since no source gives a packet's instruction count. ME_BUSY reads
  1 while the stream has packets left or is held. ME_STAT reads 0: the RRG gives no table of its values.
- **Streams.** The ring runs in CSQ_MODE 2, 4, 6 and 8, and IBs from memory in modes 3–8. In modes 1, 3, 5, 7 and 15
  each dword written to CP_CSQ_APER_PRIMARY goes on the primary queue, wherever in the window it lands, and the ME
  runs the queue's whole packets as they come. In mode 15 a CP_IB_BUFSZ write takes that many dwords from the
  dwords written to CP_CSQ_APER_INDIRECT; the primary waits for the IB's end. A dword for a full queue (7Fh waiting)
  is lost. CP_STAT reads 0 once the PIO packets have run. Dwords the bus master fetches move the queue's write
  pointer as the ME's reads move its read pointer, so the pointers stay together across a mode change.
- **The CP runs at the write that gives it work.** That is a WPTR write, a CP_IB_BUFSZ write, or a CSQ_MODE or ME_MODE
  change, SOFT_RESET_CP clearing, or bus mastering opening. It runs only whole packets: one whose last dword is not yet before WPTR waits for the next write. A type-3
  body cut short by the end of an IB runs with the dwords present.
- **Ring registers.** The RPTR copy is written as a run reads past the end of an RB_BLKSZ block, with that block's
  end, and as the ring empties, with RPTR, as the R5xx guide has it; between, it keeps its value. MAX_FETCH is
  stored only: the CP fetches whole packets, so a fetch's size shows nowhere (RRG p. 2-126; `max_fetch_tests`).
  BUF_SWAP applies to fetches outside video memory, through the GART or the AGP window, and an IB uses the ring's
  BUF_SWAP.
- **CP_RB_WPTR_DELAY.** A WPTR write takes effect PRE_WRITE_TIMER SCLKs later, each write starting the timer again,
  or at once with the write that passes PRE_WRITE_LIMIT writes held. RB_RPTR_WR_ENA's move comes as it takes
  effect, and CP_RB_WPTR reads the pointer in effect. Timer 0, or SCLK stopped, holds nothing.
- **Bus mastering off.** A packet with a dword on the bus is not fetched; an IB held there counts its dwords in
  the indirect queue, as one held at a wait. The RPTR and scratch copies to the bus are lost.
- **One indirect level.** An IB started from inside an IB is not run, nor one started by a CPU write while the stream
  is held.
- **CSQ.** The CP fetches each packet as it starts, its header and then the rest in one read, so dwords wait in a
  queue only while the stream waits, at a WAIT_UNTIL or for the engines: the primary queue then holds the ring's
  dwords left, the indirect queue an IB's, 7Fh at most each. The rest of a packet whose last dword has not come
  counts as the ME's, not the queue's. CP_CSQ_CNTL's counts read each queue's free dwords.
- **Status.** CP_CSQ_STAT's read pointers count the dwords the ME took from each queue, the write pointers are ahead
  by the dwords waiting, both modulo 128. CMDFIFO_AVAIL reads 40h less the writes the command FIFO holds, and
  HIRQ_ON_RBB 1.
  - With packets left or a hold: RBBM_STATUS adds 80010000h, CP_ME_CNTL ME_BUSY, and CP_STAT reads C0000000h, with
    CSQ_PRIMARY_BUSY and CSQ_INDIRECT_BUSY while dwords wait in their queues. The other unit bits read 0.
  - While the stream, or the command FIFO's bottom, waits at a WAIT_UNTIL: RBBM_STATUS's ENG_EV_BUSY.
  - While the command FIFO holds writes: GUI_ACTIVE.
  - While the timeline is busy: the engine bits and GUI_ACTIVE.
- **WAIT_UNTIL.**
  - From the stream, a pending CRTC1 flip holds it (CRTC_PFLIP without ENG_DISPLAY_SELECT, or BOTH_CRTC_PFLIP).
    The display releases the hold at vertical sync.
  - Without ENG_DISPLAY_SELECT, CRTC1's VLINE conditions hold it on CRTC_GUI_TRIG_VLINE's signal (bit 31), looked at
    as each line starts: WAIT_CRTC_VLINE until it is on, WAIT_RE_CRTC_VLINE and WAIT_FE_CRTC_VLINE until it rises or
    falls after the wait is written. All conditions are looked at together.
  - WAIT_OV0_FLIP holds it while OV0_SURFACE_IS_FREE is low: from an unlock with STALL_GUI_UNTIL_FLIP to the
    vertical blank that takes the overlay's fields, which releases it (M6 RRG pp. 2-82, 2-228). Low only after such
    an unlock, so with none it passes at once.
  - The 2D and 3D idle and idle-clean conditions wait out the engines' time; with no destination caches, idle is
    clean. From the stream they are met, because the CP waits for the engines before every packet. So is
    NQWAIT_UNTIL's WAIT_GUI_IDLE, which is stored only (`wait_for_idle_packet_tests`).
  - CRTC2's flip and VLINE, and the DMA, overlay slice-done, external, host and FIFO conditions count as met.
  - A WAIT_UNTIL the host writes stalls at the command FIFO's bottom.
  - WAIT_UNTIL reads 000FDBF1h, the dumps' value, whatever was written; a wait goes by the written value. The
    RV100's bits 3 and 10, set in some dumps, read 0.
- **Command FIFO.** The host's writes to 1400h–1EFFh and from 2000h up, through MMIO or MM_DATA, go through it; the
  others go at once, past any it holds. It holds writes only while the write at its bottom stalls: it takes no time
  of its own. A held write goes on when the display or the engines signal the change it waits for, the FIFO before
  the CP's stream; it is made, and traced, then. The CP's stream does not go through it, and reads are never held.
  A write to a full FIFO first lets the bottom one go, as though met: no write is lost or reordered, but that wait
  ends early, since the processor cannot be held on its bus.
- **ISYNC_CNTL** holds a host write at the command FIFO's bottom while the other engine's time runs, a WAIT_UNTIL or
  scratch write while either's does; idle counts as clean. A write it holds is not yet made: a WAIT_UNTIL it holds sets
  no ENG_EV_BUSY, and its VLINE edges count from when it goes on. The 2D engine's registers are 1400h–17FFh less the
  RBBM's and the CP's there, and 3400h–34FFh; the 3D engine's are 1800h–1EFFh and 2000h–33FFh (Linux radeon_reg.h). The
  triggers whose offsets no source gives (RB2D_WRITEBACK_*, RE_E2_3, PP_MC_CONTEXT, RB3D_WRITEBACK_*) hold nothing.
- **Stored only.** RBBM_SOFT_RESET keeps [12:0] at both offsets; only SOFT_RESET_CP acts.
- **SOFT_RESET_CP.** While it is set the CP runs nothing. Setting it drops a WAIT_UNTIL hold and the IB, as Linux's
  r100_cp_reset expects when it waits for CP_CMDSTRM_BUSY to clear. The pointers, ring registers, scratch registers
  and ME RAM are kept. Clearing it runs the ring, as turning CSQ_MODE on does.
- **RBBM_CNTL** keeps its fields and has no effect: no write stalls long enough to abort.
- **Undeclared registers.** CP_CSQ_MODE, NQWAIT_UNTIL, DSTCACHE_CTLSTAT and
  RB2D_DSTCACHE_CTLSTAT keep what is written. RB3D_DSTCACHE_CTLSTAT and RB3D_ZCACHE_CTLSTAT read 0. A flush is done
  as soon as it is written.
- **GUI_IDLE** is latched at reset only. INTA is CNTL & STATUS.
- **DMA.**
  - A table runs to its EOL at once, when TABLE_ADDR is written, so CP_SYNC is met: the ME cannot run between its
    descriptors (`dma_cp_sync_tests`).
  - A byte count that is not a multiple of 4 moves its last dword whole. A table gives up after 65536 descriptors.
  - Afterwards the registers show the last descriptor: addresses past its bytes and a count of 0. LAST_TABLE_NUM
    and CURRENT_TABLE_NUM read (tables + depth − 1) mod depth.
- **Engine time** follows the formula in [Timing](#timing). The wake timer fires at most one cycle after the op's
  end. If emulated time runs backwards, queued work counts as done.
- **Unhandled type-3 opcodes** have no effect; they appear only as the CP's fetch lines in the trace.

## Sources

ATI drivers, traced on the emulator under `BOX_VIDEO_TRACE`:

| Driver | OS | Board | Workload |
| --- | --- | --- | --- |
| Catalyst 6.2 | Windows 98 | Radeon 7000 PCI | Boot, desktop and 2D use; Quake III demo four; 3DMark99 |
| ATI 4.13.7189 | Windows 98 | Radeon 7200 AGP | Boot; 3DMark 2000 |
| ati2mtag 6.14.10.6462 (in-box) | Windows XP SP3 | both | Boot to shutdown, DxDiag |
| Catalyst 6.11 (8.252) | Windows XP SP3 | both | Install to desktop, DxDiag |
| Catalyst 6.13.3276 | Windows XP SP3 | Radeon 7200 AGP | Install to desktop, DxDiag |
| Linux KMS, Mesa 7.7.1 R100 | Debian 6.0 | both | Quake III demo four |

Documents:

- ATI Technologies, "Mobility M6 Register Reference Guide", RRG-216M6-00-01OEM, Rev 0.01, August 2000.
  https://vgamuseum.info/images/doc/ati/mobility_m6/rrg-216m6-00-01oem.pdf. Sections 2.10 (RBBM), 2.13 (CP) and 2.14
  (DMA).
- AMD, "Radeon R5xx Acceleration", v1.5, June 2010, chapters 5 and 6 (CP and packets; hints only).
  https://www.x.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf
- ATI Technologies, Rage 128 SDK, CCE packets, pp. F-3 to F-9 (the shared packet format).

Open-source drivers:

- Linux drivers/gpu/drm/radeon, v2.6.32 (UMS radeon_cp.c, radeon_state.c, radeon_drv.h, radeon_irq.c) and v6.12 (KMS
  r100.c, r100d.h, radeon_ring.c, radeon_device.c), GPL-2.0. https://github.com/torvalds/linux
- linux-firmware radeon/R100_cp.bin, 2048 bytes.
  https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/radeon/R100_cp.bin
- xf86-video-ati 6.9.0 and 6.13.1 (radeon_reg.h, radeon_accel.c, radeon_dri.c, radeon_commonfuncs.c).
  https://gitlab.freedesktop.org/xorg/driver/xf86-video-ati
- Mesa classic r100 driver (radeon_ioctl.c, radeon_context.h, radeon_sanity.c), mesa-20.3.5.
  https://gitlab.freedesktop.org/mesa/mesa
- X.org kdrive ati driver (ati_dma.c, ati_reg.h), xorg-server 1.4: PIO mode.
- Haiku radeon driver (CP_setup.c): ring, writeback and video DMA.
- Linux radeonfb and NetBSD radeonfb: cache flush polling.

Hardware register dumps and tests:

- RV100 "QY" register dumps (VESA, X, DRI), https://bugs.launchpad.net/ubuntu/+source/xserver-xorg-video-ati/+bug/272991
- M6 register dumps under KMS, https://bugzilla.kernel.org/show_bug.cgi?id=196563
- ati-tests on an RV100, tests/r100/cce.c, https://codeberg.org/cjab/ati-tests

Pixel pipes: Wikipedia, "Radeon R100 series"; AnandTech, "ATI Radeon VE 32MB" (2001), p. 2.

Model: `src/video/ati/vid_ati_radeon_cp.c`, `vid_ati_pm4.c` (ported from skiretic's Rage 128 CCE parser),
`vid_ati_radeon_engine.c`, `vid_ati_timeline.c`, `vid_ati_radeon_dma.c`, `vid_ati_radeon_irq.c`,
`vid_ati_radeon_mc.c`, `vid_ati_radeon_2d.c`, `vid_ati_2d.c`, `vid_ati_radeon_3d.c`.
