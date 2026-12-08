/* SPDX-License-Identifier: GPL-2.0-or-later */
/* nvreg's PFIFO cases: the PIO pusher's refusals and the RAMRO runout ring, interrupt enables, CACHE1 registers, the
   timeslice and the USER area, on the RIVA 128 (its own PFIFO) and on NV4 to NV15. They cover the pfifo rows of
   tests/video/guest/nvidia-matrix.tsv (row ids in each case's comment) and the greg side of gap F4. Called from
   nvr_run_registers (nvreg.c); each case puts back what it changes. */
#include "nvreg.h"

/* A channel's USER page: 64 KiB per channel, 8 KiB per subchannel. */
#define CHUSER(ch, subc, m) (0x800000u + ((u32) (ch) << 16) + ((u32) (subc) << 13) + (m))

/* A RAMRO entry's first word (envytools rnndb fifo/nv1_pfifo.xml NV1_RAMRO): the USER offset (channel 22:16,
   subchannel 15:13, method 12:2), bit 23 a read, bits 27:24 the byte lanes not written, bits 31:28 the reason
   (0 illegal access, 1 no cache, 2 cache ran out, 3 free count overrun, 5 reserved access). */
static u32 ro_word(u32 channel, u32 subc, u32 method, u32 reason, int read)
{
    return channel << 16 | subc << 13 | method | (read ? 1u << 23 : 0) | reason << 28;
}

static void entry_check(nvr *n, const char *id, const char *what, u32 ramro, u32 index, u32 word0, u32 data, int nv3)
{
    const u32 off = ramro + 8 * index;
    const u32 w0 = nv3 ? ramin3_rd(n, off) : ramin_rd(n, off), w1 = nv3 ? ramin3_rd(n, off + 4) : ramin_rd(n, off + 4);
    nvr_logf("  RAMRO entry %u: %08x %08x (expected %08x %08x)", index, w0, w1, word0, data);
    begin(id, "envytools nv1_pfifo.xml NV1_RAMRO and hwtest/pfifo.cc; 71.86 nv-kernel runout handler (NV4-NV15)");
    verdict(n, id, w0 == word0 && w1 == data, what, word0, w0);
}

/* ---- F4 on NV4 to NV15: PFI002, PFI003, PFI021, PFI031, PFI053, PFI054, PFI055 ---- */

/* envytools hwtest/pfifo.cc (the PIO checks, run on NV1 and NV3) gives the order: a reserved method (0004h-00FCh) is
   reason 5; with CACHE1 PUSH0 off, reason 1; a channel that does not own CACHE1 when no switch is allowed, reason 1;
   the owner after a refusal, reason 2 until software drains RAMRO; no room, reason 3. NVIDIA's 71.86 runout handler
   decodes the same entries on NV4 to NV15, and nv4ref.h gives RUNOUT_STATUS (2400h: 0 RANOUT, 4 EMPTY, 8 FULL) and
   the RANOUT flag in CACHE1 STATUS1 (3218h bit 0). A 512-byte ring holds 63 entries; one more raises
   RUNOUT_OVERFLOW (INTR bit 8) and is lost. FREE (USER +10h) reads 0 while the owner is ran out and CACHE1's free
   bytes otherwise. */
static void case_runout(nvr *n)
{
    static const char *src = "envytools hwtest/pfifo.cc; nv4ref.h RUNOUT_STATUS, CACHE1 STATUS1; 71.86 runout handler";
    chan_open(n);
    wr32(n, 0x3250, 0); /* puller off: CACHE1 keeps what the pusher takes */
    wr32(n, 0x2410, 0);
    wr32(n, 0x2420, 0);
    wr32(n, 0x2100, 0xffffffffu);
    for (u32 o = 0; o < 0x200; o += 4)
        ramin_wr(n, RAMRO_BASE + o, 0xdeadbeefu);
    const u32 empty = rd32(n, 0x2400), free0 = rd32(n, USER(0, 0x10)), free1 = rd32(n, CHUSER(1, 0, 0x10));
    nvr_logf("  RAMRO %08x; RUNOUT_STATUS %08x; FREE channel 0 %08x, channel 1 %08x", rd32(n, 0x2218), empty, free0,
             free1);
    begin("greg-pfifo-runout-empty", src);
    verdict(n, "greg-pfifo-runout-empty", empty == 0x10, "RUNOUT_STATUS with the ring empty", 0x10, empty);
    begin("greg-pfifo-free", "nvidia-nv15-pfifo.md USER area: FREE 1FCh when CACHE1 is empty or a switch is allowed");
    verdict(n, "greg-pfifo-free", free0 == 0x1fc && free1 == 0x1fc, "FREE of the owner (and channel 1, switch allowed)",
            0x1fc, free0 == 0x1fc ? free1 : free0);

    /* reason 5 */
    wr32(n, USER(0, 0x08), 0xa5a50005u);
    const u32 intr5 = rd32(n, 0x2100), status5 = rd32(n, 0x2400), put5 = rd32(n, 0x2410);
    const u32 status1 = rd32(n, 0x3218), free_out = rd32(n, USER(0, 0x10));
    wr32(n, 0x2140, 0x10);
    const u32 pmc = rd32(n, 0x100);
    wr32(n, 0x2140, 0);
    nvr_logf("  reserved method: INTR %08x STATUS %08x PUT %x STATUS1 %08x FREE %x PMC INTR %08x", intr5, status5, put5,
             status1, free_out, pmc);
    entry_check(n, "greg-pfifo-runout-reserved", "entry 0 for a write to method 0008h", RAMRO_BASE, 0,
                ro_word(0, 0, 0x08, 5, 0), 0xa5a50005u, 0);
    begin("greg-pfifo-runout-intr", src);
    verdict(n, "greg-pfifo-runout-intr", (intr5 & 0x110) == 0x10 && (pmc & 0x100), "INTR bit 4 (and PMC bit 8)", 0x10,
            intr5 & 0x110);
    begin("greg-pfifo-runout-status", src);
    verdict(n, "greg-pfifo-runout-status", status5 == 1 && put5 == 8, "RUNOUT_STATUS with one entry (PUT 8)", 1,
            status5);
    begin("greg-pfifo-runout-ranout", src);
    verdict(n, "greg-pfifo-runout-ranout", (status1 & 1) && free_out == 0, "CACHE1 STATUS1 bit 0 and FREE 0", 1,
            (status1 & 1) | free_out);

    /* reason 2 while ran out, then the drain */
    wr32(n, USER(0, 0x100), 0xa5a50002u);
    entry_check(n, "greg-pfifo-runout-ran-out", "entry 1 for the owner while ran out", RAMRO_BASE, 1,
                ro_word(0, 0, 0x100, 2, 0), 0xa5a50002u, 0);
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0x110);
    const u32 drained = rd32(n, 0x2400), status1_after = rd32(n, 0x3218), free_after = rd32(n, USER(0, 0x10));
    begin("greg-pfifo-runout-drain", src);
    verdict(n, "greg-pfifo-runout-drain", drained == 0x10 && !(status1_after & 1) && free_after == 0x1fc,
            "RUNOUT_STATUS after GET = PUT (STATUS1 bit 0 clear, FREE 1FCh)", 0x10, drained);

    /* reason 1: PUSH0 off */
    wr32(n, 0x3200, 0);
    wr32(n, USER(0, 0x104), 0xa5a50001u);
    wr32(n, 0x3200, 1);
    entry_check(n, "greg-pfifo-runout-no-cache", "entry 2 for a write with PUSH0 off", RAMRO_BASE, 2,
                ro_word(0, 0, 0x104, 1, 0), 0xa5a50001u, 0);
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0x110);

    /* reason 3: CACHE1 full. PFI031: CACHE1 is a 128-slot ring with PUT and GET in bytes, one slot kept free, so the
       puller-less pusher takes 127 writes and PUT ends 1FCh past GET (nvidia-nv15-pfifo.md CACHE1, PIO credit). */
    const u32 cache_get = rd32(n, 0x3270);
    u32 taken = 0;
    while (rd32(n, USER(0, 0x10)) && taken < 512)
        wr32(n, USER(0, 0x100), taken++);
    const u32 put_before = rd32(n, 0x2410), cache_put = rd32(n, 0x3210);
    wr32(n, USER(0, 0x104), 0xa5a50003u);
    nvr_logf("  CACHE1 took %u writes before FREE read 0; GET %x, PUT %x", taken, cache_get, cache_put);
    begin("greg-pfifo-cache1-ring", "nvidia-nv15-pfifo.md CACHE1 PUT/GET and PIO credit (128 slots, one kept free)");
    verdict(n, "greg-pfifo-cache1-ring", taken == 127 && ((cache_put - cache_get) & 0x1fcu) == 0x1fcu,
            "PIO writes CACHE1 took before FREE read 0 (PUT 1FCh past GET)", 127, taken);
    entry_check(n, "greg-pfifo-runout-overrun", "the entry for a write past the free count", RAMRO_BASE,
                put_before / 8, ro_word(0, 0, 0x104, 3, 0), 0xa5a50003u, 0);
    /* reason 1: another channel while CACHE1 holds entries */
    wr32(n, CHUSER(1, 0, 0x100), 0xa5a50011u);
    entry_check(n, "greg-pfifo-runout-other-channel", "the entry for channel 1 while channel 0 holds CACHE1",
                RAMRO_BASE, put_before / 8 + 1, ro_word(1, 0, 0x100, 1, 0), 0xa5a50011u, 0);

    /* the ring fills: 63 entries, then RUNOUT_OVERFLOW */
    for (unsigned i = 0; i < 70; i++)
        wr32(n, USER(0, 0x08), i);
    const u32 intr_full = rd32(n, 0x2100), status_full = rd32(n, 0x2400), put_full = rd32(n, 0x2410);
    nvr_logf("  after 70 more refused writes: INTR %08x STATUS %08x PUT %x GET %x", intr_full, status_full, put_full,
             rd32(n, 0x2420));
    begin("greg-pfifo-runout-overflow", src);
    verdict(n, "greg-pfifo-runout-overflow", (intr_full & 0x100) && status_full == 0x101 && put_full == ((rd32(n, 0x2420) - 8) & 0x1f8),
            "INTR bit 8 and RUNOUT_STATUS full (PUT one entry behind GET)", 0x101, status_full);
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0x110);
    chan_close(n);
}

/* ---- PFI007, PFI008, PFI011, PFI012, PFI026, PFI044, PFI045 ---- */

/* nvidia-nv15-pfifo.md: INTR_EN keeps bits 0, 4, 8, 12, 16 (29.57 stateFifo enables them); DEBUG_0 (2080h) bit 4
   reads set while a CACHE error is pending on the NV10 family (29.57 fifoService); the puller sets PULL1 to the
   engine of the object it bound and HASH (3258h) to the RAMHT result of a trapped lookup, and a HASH write clears
   PULL0's status bits (29.57 fifoService); a USER DMA_PUT write to a DMA channel that does not hold CACHE1 sets its
   DMA_PENDING bit (2508h; 29.57 fifoIdleChip). DMA_TIMESLICE keeps SELECT and TIMEOUT on the NV10 family
   (envytools nv4_pfifo.xml lists it from NV4; NVIDIA's drivers write 0101FFFFh). */
static void case_fifo_regs(nvr *n)
{
    static const char *src = "nvidia-nv15-pfifo.md; envytools nv4_pfifo.xml; 29.57 stateFifo, fifoService, fifoIdleChip";
    rb_check(n, "greg-pfifo-intr-en", src, 0x2140, 0xffffffffu, 0xffffffffu, 0x11111);
    const u32 ts = rd32(n, 0x2044);
    wr32(n, 0x2044, 0x0101ffffu);
    const u32 ts_rb = rd32(n, 0x2044);
    wr32(n, 0x2044, ts);
    if (is_celsius(n)) {
        begin("greg-pfifo-dma-timeslice", src);
        verdict(n, "greg-pfifo-dma-timeslice", ts_rb == 0x0101ffffu, "DMA_TIMESLICE after writing 0101FFFFh",
                0x0101ffffu, ts_rb);
    } else
        info(n, "greg-pfifo-dma-timeslice", "DMA_TIMESLICE after writing 0101FFFFh (TNT: no source reads it back)",
             ts_rb);

    chan_open(n);
    graph_channel(n, is_celsius(n) ? 0xf5de0830u : 0xf0d4ff31u);
    /* a graph object (class 19h, clip) bound on subchannel 0: PULL1 shows the graph engine */
    ramin_wr(n, 0x12000, 0x19);
    ramin_wr(n, 0x12004, 0);
    ramin_wr(n, 0x12008, 0);
    ramin_wr(n, 0x1200c, 0);
    ramht_put(n, 0x00001019u, 0x12000);
    wr32(n, USER(0, 0), 0x00001019u);
    const int bound = wait_graph(n);
    const u32 pull1 = rd32(n, 0x3254), hash_ok = rd32(n, 0x3258);
    nvr_logf("  bound class 19h: wait %d, PULL1 %08x HASH %08x, PFIFO INTR %08x PGRAPH INTR %08x", bound, pull1,
             hash_ok, rd32(n, 0x2100), rd32(n, 0x400100));
    begin("greg-pfifo-pull1-engine", src);
    verdict(n, "greg-pfifo-pull1-engine", (pull1 & 1) == 1, "PULL1 bit 0 after binding a graph object", 1, pull1 & 1);
    /* a handle RAMHT does not hold: CACHE_ERROR */
    wr32(n, USER(1, 0), 0x0badf00du);
    const u32 t0 = plat_ms();
    while (!(rd32(n, 0x2100) & 1) && plat_ms() - t0 < 200)
        ;
    const u32 intr = rd32(n, 0x2100), pull0 = rd32(n, 0x3250), debug0 = rd32(n, 0x2080), hash = rd32(n, 0x3258);
    wr32(n, 0x3258, 0);
    const u32 pull0_after = rd32(n, 0x3250);
    nvr_logf("  unknown handle: INTR %08x PULL0 %08x DEBUG_0 %08x HASH %08x; PULL0 after a HASH write %08x", intr,
             pull0, debug0, hash, pull0_after);
    begin("greg-pfifo-cache-error", src);
    verdict(n, "greg-pfifo-cache-error", (intr & 1) && (pull0 & 0x10), "INTR bit 0 and PULL0 bit 4 (hash failed)", 0x11,
            (intr & 1) | (pull0 & 0x10));
    if (is_celsius(n)) {
        begin("greg-pfifo-debug0-error", src);
        verdict(n, "greg-pfifo-debug0-error", debug0 == 0x10, "DEBUG_0 while the CACHE error is pending", 0x10, debug0);
    }
    begin("greg-pfifo-hash-write", src);
    verdict(n, "greg-pfifo-hash-write", !(pull0_after & 0x10), "PULL0 status after a HASH write", 0, pull0_after & 0x110);
    chan_close(n);

    /* DMA_PENDING: channel 1 in DMA mode, REASSIGN off so it stays pending */
    chan_open(n);
    wr32(n, 0x2500, 0);
    wr32(n, 0x2504, 2);
    wr32(n, CHUSER(1, 0, 0x40), 0x100);
    const u32 pending = rd32(n, 0x2508);
    wr32(n, 0x2508, 0);
    wr32(n, 0x2504, 0);
    nvr_logf("  DMA_PENDING after channel 1's DMA_PUT %08x", pending);
    begin("greg-pfifo-dma-pending", src);
    verdict(n, "greg-pfifo-dma-pending", (pending & 2) == 2, "DMA_PENDING bit 1 after a USER DMA_PUT write", 2,
            pending & 2);
    chan_close(n);
}

/* ---- the RIVA 128: PFI069, PFI072, PFI079, PFI081, PFI082, PFI083, PFI096, PFI097 ---- */

/* envytools hwtest/pfifo.cc (NV1 and NV3) and nv1_pfifo.xml: CACHE1 PUT and GET count in Gray code above bit 2;
   CACHE1 STATUS (3214h) bit 0 RANOUT, bit 4 EMPTY; a USER read other than FREE runs out as a read (reason 0, bit
   23); the NV1 password area (USER +20h-2Ch) takes a write without an interrupt; REASSIGN (2500h bit 0) lets a write
   from another channel move CACHE1 to it when CACHE1 and RAMRO are empty; the ring overflows after 63 entries. NT4
   nv3_mini stateFifo enables INTR bits 0, 4, 8, 12, 16. */
static void case_nv3_fifo(nvr *n)
{
    static const char *src = "envytools hwtest/pfifo.cc, nv1_pfifo.xml; NT4 nv3_mini stateFifo, fifoAlloc";
    if (!n->bar1) {
        skip(n, "greg-nv3-pfifo", "BAR1 not mapped");
        return;
    }
    static const u32 regs[] = { 0x2140, 0x2500, 0x3200, 0x3204, 0x3240, 0x3210, 0x3270, 0x2410, 0x2420 };
    u32 saved[sizeof(regs) / sizeof(regs[0])];
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        saved[i] = rd32(n, regs[i]);
    const u32 ramro = rd32(n, 0x2218) & 0xfe00;
    const u32 ramfc = rd32(n, 0x2214) & 0xfe00;
    static u32 ring[0x200 / 4], fc[0x40 / 4];
    for (u32 o = 0; o < 0x200; o += 4)
        ring[o / 4] = ramin3_rd(n, ramro + o);
    for (u32 o = 0; o < 0x40; o += 4)
        fc[o / 4] = ramin3_rd(n, ramfc + o);
    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3240, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x3270, 0);
    wr32(n, 0x2410, 0);
    wr32(n, 0x2420, 0);
    wr32(n, 0x2100, 0xffffffffu);
    wr32(n, 0x2140, 0);
    wr32(n, 0x3204, 0);
    wr32(n, 0x3200, 1);
    wr32(n, 0x2500, 1);
    nvr_logf("  RAMRO at RAMIN %x; CACHE1 STATUS %08x", ramro, rd32(n, 0x3214));

    rb_check(n, "greg-nv3-pfifo-intr-en", src, 0x2140, 0xffffffffu, 0xffffffffu, 0x11111);
    begin("greg-nv3-pfifo-push", src);
    wr32(n, 0x3200, 0);
    const u32 push0_off = rd32(n, 0x3200);
    wr32(n, 0x3200, 1);
    const u32 push0_on = rd32(n, 0x3200), push1 = rd32(n, 0x3204);
    verdict(n, "greg-nv3-pfifo-push", push0_off == 0 && push0_on == 1 && (push1 & 0x7f) == 0,
            "PUSH0 0 then 1, PUSH1 channel 0", 1, push0_on);

    u32 put[3];
    for (unsigned i = 0; i < 3; i++) {
        wr32(n, USER(0, 0x100), i);
        put[i] = rd32(n, 0x3210);
    }
    const u32 status_full = rd32(n, 0x3214);
    nvr_logf("  CACHE1 PUT after 1, 2, 3 writes: %x %x %x; STATUS %08x", put[0], put[1], put[2], status_full);
    begin("greg-nv3-pfifo-gray-put", src);
    verdict(n, "greg-nv3-pfifo-gray-put", put[0] == 4 && put[1] == 0xc && put[2] == 8, "PUT after three writes (4 C 8)",
            0x04c8, put[0] << 8 | put[1] << 4 | put[2]);
    wr32(n, 0x3210, 0);
    const u32 status_empty = rd32(n, 0x3214);
    begin("greg-nv3-pfifo-status", src);
    verdict(n, "greg-nv3-pfifo-status", !(status_full & 0x10) && (status_empty & 0x10),
            "CACHE1 STATUS bit 4 with entries (clear) and with PUT = GET (set)", 0x10, status_empty & 0x10);

    wr32(n, USER(0, 0x20), 0x12345678u);
    const u32 pw_intr = rd32(n, 0x2100), pw_put = rd32(n, 0x2410);
    begin("greg-nv3-pfifo-password", src);
    verdict(n, "greg-nv3-pfifo-password", !(pw_intr & 0x10) && pw_put == 0, "PFIFO INTR bit 4 after a password write",
            0, pw_intr & 0x10);
    wr32(n, 0x3210, 0);

    const u32 r = rd32(n, USER(0, 0x104));
    const u32 rd_intr = rd32(n, 0x2100), rd_status = rd32(n, 0x3214);
    nvr_logf("  USER read of 104h: %08x; INTR %08x, CACHE1 STATUS %08x", r, rd_intr, rd_status);
    entry_check(n, "greg-nv3-pfifo-read-runout", "entry 0 for a USER read of method 0104h", ramro, 0,
                ro_word(0, 0, 0x104, 0, 1), 0, 1);
    begin("greg-nv3-pfifo-ranout", src);
    verdict(n, "greg-nv3-pfifo-ranout", (rd_intr & 0x10) && (rd_status & 1), "INTR bit 4 and CACHE1 STATUS bit 0", 0x11,
            (rd_intr & 0x10) | (rd_status & 1));

    for (unsigned i = 0; i < 70; i++)
        wr32(n, USER(0, 0x08), i);
    const u32 ov_intr = rd32(n, 0x2100), ov_status = rd32(n, 0x2400);
    begin("greg-nv3-pfifo-overflow", src);
    verdict(n, "greg-nv3-pfifo-overflow", (ov_intr & 0x100) && ov_status == 0x101, "INTR bit 8 and RUNOUT_STATUS full",
            0x101, ov_status);
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0x110);
    wr32(n, 0x3210, 0);

    wr32(n, 0x2500, 0);
    wr32(n, CHUSER(1, 0, 0x100), 0);
    const u32 held = rd32(n, 0x3204) & 0x7f;
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0x110);
    wr32(n, 0x3210, 0);
    wr32(n, 0x2500, 1);
    wr32(n, CHUSER(1, 0, 0x100), 0);
    const u32 moved = rd32(n, 0x3204) & 0x7f;
    nvr_logf("  channel 1 write: REASSIGN 0 -> channel %u; REASSIGN 1 -> channel %u", held, moved);
    begin("greg-nv3-pfifo-reassign", src);
    verdict(n, "greg-nv3-pfifo-reassign", held == 0 && moved == 1, "CACHE1 channel after channel 1 writes (0 then 1)",
            1, moved | held << 4);

    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x3270, 0);
    wr32(n, 0x2420, rd32(n, 0x2410));
    wr32(n, 0x2100, 0xffffffffu);
    for (u32 o = 0; o < 0x200; o += 4)
        ramin3_wr(n, ramro + o, ring[o / 4]);
    for (u32 o = 0; o < 0x40; o += 4)
        ramin3_wr(n, ramfc + o, fc[o / 4]);
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        wr32(n, regs[i], saved[i]);
}

void nvr_run_fifo(nvr *n)
{
    if (n->chipset == 3) {
        case_nv3_fifo(n);
        return;
    }
    case_runout(n);
    case_fifo_regs(n);
}
