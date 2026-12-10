/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's PFIFO cases: the PIO pusher's refusals and the RAMRO
 *          runout ring, interrupt enables, CACHE1 registers, the
 *          timeslice and the USER area, on the RIVA 128 (its own PFIFO)
 *          and on NV4 to NV15. They cover the pfifo rows of
 *          tests/video/guest/nvidia/nvidia-matrix.tsv (row ids in each
 *          case's comment) and the greg side of gap F4. Called from
 *          nvr_run_registers (nvreg.c); each case puts back what it
 *          changes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

/* A channel's USER page: 64 KiB per channel, 8 KiB per subchannel. */
#define CHUSER(ch, subc, m) (0x800000u + ((u32) (ch) << 16) + ((u32) (subc) << 13) + (m))

/* A RAMRO entry's first word (envytools rnndb fifo/nv1_pfifo.xml NV1_RAMRO): the USER offset (channel 22:16,
   subchannel 15:13, method 12:2), bit 23 a read, bits 27:24 the byte lanes not written, bits 31:28 the reason
   (0 illegal access, 1 no cache, 2 cache ran out, 3 free count overrun, 5 reserved access). */
static u32
ro_word(u32 channel, u32 subc, u32 method, u32 reason, int read)
{
    return channel << 16 | subc << 13 | method | (read ? 1u << 23 : 0) | reason << 28;
}

static void
entry_check(nvr *n, const char *id, const char *what, u32 ramro, u32 index, u32 word0, u32 data, int nv3)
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
static void
case_runout(nvr *n)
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
    u32       taken     = 0;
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
static void
case_fifo_regs(nvr *n)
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
static void
case_nv3_fifo(nvr *n)
{
    static const char *src = "envytools hwtest/pfifo.cc, nv1_pfifo.xml; NT4 nv3_mini stateFifo, fifoAlloc";
    if (!n->bar1) {
        skip(n, "greg-nv3-pfifo", "BAR1 not mapped");
        return;
    }
    static const u32 regs[] = { 0x2140, 0x2500, 0x3200, 0x3204, 0x3240, 0x3210, 0x3270, 0x2410, 0x2420 };
    u32              saved[sizeof(regs) / sizeof(regs[0])];
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        saved[i] = rd32(n, regs[i]);
    const u32  ramro = rd32(n, 0x2218) & 0xfe00;
    const u32  ramfc = rd32(n, 0x2214) & 0xfe00;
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

    const u32 r       = rd32(n, USER(0, 0x104));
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

/* ---- the RIVA 128's channel: PFI074, PFI075, PFI087, PFI088, PFI094, PMC018 ---- */

/* A channel of its own in instance memory: a 4 KiB RAMHT (256 buckets of two entries) at 8000h, RAMFC at 9000h and
   eight objects at instances A00h-A07h, each saved first and put back after, with every PFIFO register a PFIFO reset
   clears and the PGRAPH registers a bind loads. */
#define NV3_CH_RAMHT     0x8000u
#define NV3_CH_RAMFC     0x9000u
#define NV3_CH_OBJ       0xa00u
#define NV3_CH_HANDLE    0x4e3c0000u
#define NV3_CH_FIRST_CTX 0x3280u /* CACHE1's subchannel contexts, every 10h */

/* In the order they go back: the pushers, pullers and REASSIGN last, so nothing moves while the rest is written. */
static const u32 nv3_ch_fifo[]  = { 0x2040, 0x2140, 0x2200, 0x2210, 0x2214, 0x2218, 0x2410, 0x2420, 0x3100, 0x3104,
                                    0x3080, 0x3010, 0x3070, 0x3004, 0x3218, 0x3224, 0x3228, 0x322c, 0x3230, 0x3234,
                                    0x3238, 0x3220, 0x3280, 0x3290, 0x32a0, 0x32b0, 0x32c0, 0x32d0, 0x32e0, 0x32f0,
                                    0x3204, 0x3250, 0x3210, 0x3270, 0x3040, 0x3000, 0x3240, 0x3200, 0x2500 };
static const u32 nv3_ch_graph[] = { 0x400084, 0x400140, 0x400180, 0x400190, 0x400194, 0x4006a4 };
static u32       nv3_ch_fifo_saved[sizeof(nv3_ch_fifo) / sizeof(nv3_ch_fifo[0])];
static u32       nv3_ch_graph_saved[sizeof(nv3_ch_graph) / sizeof(nv3_ch_graph[0])], nv3_ch_cache[8], nv3_ch_pmc;
static u32       nv3_ch_ramht[0x1000 / 4], nv3_ch_ramfc[0x40 / 4], nv3_ch_obj[0x80 / 4];

/* NT4 nv3_mini fifoHashEntry and fifoAddHashEntry: the bucket is the handle's four bytes and the channel XORed; an
   entry is the handle and the context, the channel in bits 30:24. */
static void
nv3_ch_ramht_put(nvr *n, u32 handle, u32 channel, u32 context)
{
    const u32 hash = (handle ^ handle >> 8 ^ handle >> 16 ^ handle >> 24 ^ (channel & 0x7f)) & 0xff;
    const u32 at = NV3_CH_RAMHT + hash * 16, entry = ramin3_rd(n, at) ? at + 8 : at;
    ramin3_wr(n, entry, handle);
    ramin3_wr(n, entry + 4, (context & 0xffffff) | (channel & 0x7f) << 24);
}

static void
nv3_ch_copy(nvr *n, u32 base, u32 *words, u32 bytes, int restore)
{
    for (u32 o = 0; o < bytes; o += 4) {
        if (restore)
            ramin3_wr(n, base + o, words[o / 4]);
        else
            words[o / 4] = ramin3_rd(n, base + o);
    }
}

/* Channel 0 with CACHE1, pushing and not pulling, no interrupt routed; PGRAPH enabled and on channel 0 as the RM
   leaves it after a switch (CTX_CONTROL 10010000h: DEVICE_ENABLED, CHID_VALID), with DEBUG_1 bit 20
   (CTX_SWITCH_ENABLE, envytools nv3_pgraph.xml) so a bind loads CTX_SWITCH. */
static void
nv3_ch_open(nvr *n)
{
    for (unsigned i = 0; i < sizeof(nv3_ch_fifo) / sizeof(nv3_ch_fifo[0]); i++)
        nv3_ch_fifo_saved[i] = rd32(n, nv3_ch_fifo[i]);
    for (unsigned i = 0; i < sizeof(nv3_ch_graph) / sizeof(nv3_ch_graph[0]); i++)
        nv3_ch_graph_saved[i] = rd32(n, nv3_ch_graph[i]);
    for (unsigned s = 0; s < 8; s++)
        nv3_ch_cache[s] = rd32(n, 0x4001a0 + 4 * s);
    nv3_ch_pmc = rd32(n, 0x200);
    nv3_ch_copy(n, NV3_CH_RAMHT, nv3_ch_ramht, sizeof(nv3_ch_ramht), 0);
    nv3_ch_copy(n, NV3_CH_RAMFC, nv3_ch_ramfc, sizeof(nv3_ch_ramfc), 0);
    nv3_ch_copy(n, NV3_CH_OBJ << 4, nv3_ch_obj, sizeof(nv3_ch_obj), 0);

    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3240, 0);
    for (u32 o = 0; o < sizeof(nv3_ch_ramht); o += 4)
        ramin3_wr(n, NV3_CH_RAMHT + o, 0);
    for (u32 o = 0; o < sizeof(nv3_ch_ramfc); o += 4)
        ramin3_wr(n, NV3_CH_RAMFC + o, 0);
    for (u32 o = 0; o < sizeof(nv3_ch_obj); o += 4)
        ramin3_wr(n, (NV3_CH_OBJ << 4) + o, 0);
    wr32(n, 0x2210, NV3_CH_RAMHT);
    wr32(n, 0x2214, NV3_CH_RAMFC);
    wr32(n, 0x2140, 0);
    wr32(n, 0x2100, 0xffffffffu);
    wr32(n, 0x3204, 0);
    wr32(n, 0x3250, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x3270, 0);
    for (unsigned s = 0; s < 8; s++)
        wr32(n, NV3_CH_FIRST_CTX + 16 * s, 0);
    wr32(n, 0x200, nv3_ch_pmc | 0x1000u);
    wr32(n, 0x400140, 0);
    wr32(n, 0x400100, 0xffffffffu);
    wr32(n, 0x400190, 0x10010000u);
    wr32(n, 0x400194, 0);
    wr32(n, 0x400084, nv3_ch_graph_saved[0] | 0x100000u);
    wr32(n, 0x4006a4, 1);
    wr32(n, 0x3200, 1);
}

static void
nv3_ch_close(nvr *n)
{
    wr32(n, 0x2500, 0);
    wr32(n, 0x3240, 0);
    wr32(n, 0x3040, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3000, 0);
    wr32(n, 0x3270, rd32(n, 0x3210));
    nv3_ch_copy(n, NV3_CH_RAMHT, nv3_ch_ramht, sizeof(nv3_ch_ramht), 1);
    nv3_ch_copy(n, NV3_CH_RAMFC, nv3_ch_ramfc, sizeof(nv3_ch_ramfc), 1);
    nv3_ch_copy(n, NV3_CH_OBJ << 4, nv3_ch_obj, sizeof(nv3_ch_obj), 1);
    /* CTX_CACHE takes writes only with PGRAPH's FIFO off */
    wr32(n, 0x4006a4, 0);
    for (unsigned s = 0; s < 8; s++)
        wr32(n, 0x4001a0 + 4 * s, nv3_ch_cache[s]);
    wr32(n, 0x400100, 0xffffffffu);
    for (unsigned i = 0; i < sizeof(nv3_ch_graph) / sizeof(nv3_ch_graph[0]); i++)
        wr32(n, nv3_ch_graph[i], nv3_ch_graph_saved[i]);
    wr32(n, 0x2100, 0xffffffffu);
    for (unsigned i = 0; i < sizeof(nv3_ch_fifo) / sizeof(nv3_ch_fifo[0]); i++)
        wr32(n, nv3_ch_fifo[i], nv3_ch_fifo_saved[i]);
    wr32(n, 0x200, nv3_ch_pmc);
}

/* envytools nv1-pfifo.rst (RAMHT, RAMFC: 20h bytes a channel) and nv3_pgraph.xml (CTX_USER, CTX_CACHE, DEBUG_1);
   NT4 nv3_mini fifoHashEntry, fifoService and fifoFlush, the nvidia-nv3.md model choices:
   - FREE (USER +10h) counts CACHE1's free entries times four, 31 of them when empty (PFI094);
   - a method 0 looks its handle up in RAMHT and binds the object: PGRAPH loads CTX_CACHE from the instance's first
     word and, with CTX_SWITCH_ENABLE, CTX_SWITCH (PFI074); a handle in no bucket sets PULL0 bit 4 and INTR bit 0
     (CACHE_ERROR) and stops the puller (PFI087);
   - a bind sets PULL1 bit 4; a channel switch through REASSIGN saves the eight contexts in RAMFC (all of them since
     PULL1 bit 4 is set), loads the new channel's and clears the bit (PFI075, PFI088);
   - clearing PMC_ENABLE bit 8 resets PFIFO: CACHE1 empty, PUT and GET 0 (PMC018; NT4 nv3_mini stateMc). */
static void
case_nv3_channel(nvr *n)
{
    static const char *src = "envytools nv1-pfifo.rst, nv3_pgraph.xml; NT4 nv3_mini fifoHashEntry, fifoService, fifoFlush";
    if (!n->bar1) {
        skip(n, "greg-nv3-channel", "BAR1 not mapped");
        return;
    }
    nv3_ch_open(n);
    nvr_logf("  ENABLE %08x; RAMHT 8000h (was %08x), RAMFC 9000h (was %08x); CACHE1 DMA_CONTROL %08x", nv3_ch_pmc,
             nv3_ch_fifo_saved[3], nv3_ch_fifo_saved[4], nv3_ch_fifo_saved[21]);

    /* PFI094: FREE, with the puller off so the methods stay */
    const u32 free_empty = rd32(n, USER(0, 0x10));
    for (u32 i = 0; i < 3; i++)
        wr32(n, USER(0, 0x104), i);
    const u32 free_three = rd32(n, USER(0, 0x10));
    wr32(n, 0x3270, rd32(n, 0x3210));
    nvr_logf("  FREE with CACHE1 empty %x, after three methods %x", free_empty, free_three);
    begin("greg-nv3-free", src);
    verdict(n, "greg-nv3-free", free_empty == 0x7c && free_three == 0x70, "FREE empty (7Ch) and after three methods (70h)",
            0x7c70, free_empty << 8 | free_three);

    /* PFI074: a bind through RAMHT; objects of class 07h, the first word the RM's rectangle context */
    for (u32 s = 0; s < 8; s++) {
        ramin3_wr(n, (NV3_CH_OBJ + s) << 4, 0x17200000u | s);
        nv3_ch_ramht_put(n, NV3_CH_HANDLE + s, 0, 0x00870000u | (NV3_CH_OBJ + s));
    }
    wr32(n, 0x3240, 1);
    wr32(n, USER(0, 0), NV3_CH_HANDLE);
    const u32 bind_status = poll32(n, 0x3214, 0x10, 0x10, 100000);
    const u32 bind_intr = rd32(n, 0x2100), bind_pull0 = rd32(n, 0x3240), cache0 = rd32(n, 0x4001a0);
    const u32 ctx_switch = rd32(n, 0x400180), ctx_user = rd32(n, 0x400194);
    nvr_logf("  bind of %08x: PFIFO INTR %08x, PULL0 %08x, CACHE1 STATUS %08x; CTX_CACHE 0 %08x, CTX_SWITCH %08x, "
             "CTX_USER %08x",
             NV3_CH_HANDLE, bind_intr, bind_pull0, bind_status, cache0, ctx_switch, ctx_user);
    begin("greg-nv3-ramht", src);
    verdict(n, "greg-nv3-ramht",
            !(bind_intr & 1) && !(bind_pull0 & 0x110) && (bind_status & 0x10) && cache0 == 0x17200000u && ((ctx_user >> 16) & 0x1f) == 7,
            "CTX_CACHE 0 after a bind through RAMHT (no cache error, CTX_USER class 07h)", 0x17200000u, cache0);
    begin("greg-nv3-ctx-switch", src);
    verdict(n, "greg-nv3-ctx-switch", ctx_switch == 0x17200000u, "CTX_SWITCH after the bind (DEBUG_1 bit 20)",
            0x17200000u, ctx_switch);

    /* the other seven subchannels, then PULL1 */
    for (u32 s = 1; s < 8; s++)
        wr32(n, USER(s, 0), NV3_CH_HANDLE + s);
    poll32(n, 0x3214, 0x10, 0x10, 100000);
    const u32 pull1_bound = rd32(n, 0x3250);
    u32       bound       = 0;
    for (u32 s = 0; s < 8; s++)
        if (rd32(n, NV3_CH_FIRST_CTX + 16 * s) == (0x870000u | (NV3_CH_OBJ + s)))
            bound++;

    /* PFI087: a handle in no bucket */
    wr32(n, USER(0, 0), NV3_CH_HANDLE | 0xff);
    const u32 hf_pull0 = poll32(n, 0x3240, 0x10, 0x10, 100000), hf_intr = rd32(n, 0x2100), hf_status = rd32(n, 0x3214);
    wr32(n, 0x3240, 0);
    wr32(n, 0x3270, rd32(n, 0x3210));
    wr32(n, 0x2100, 1);
    nvr_logf("  unknown handle %08x: PULL0 %08x, INTR %08x, CACHE1 STATUS %08x", NV3_CH_HANDLE | 0xff, hf_pull0, hf_intr,
             hf_status);
    begin("greg-nv3-pull-hash", src);
    verdict(n, "greg-nv3-pull-hash", (hf_pull0 & 0x10) && (hf_intr & 1) && !(hf_status & 0x10),
            "PULL0 bit 4 and INTR bit 0 with the method left in CACHE1", 0x11, (hf_pull0 & 0x10) | (hf_intr & 1));

    /* PFI075, PFI088: channel 1 takes CACHE1 through REASSIGN (puller off, so its method stays) */
    for (u32 s = 0; s < 8; s++)
        ramin3_wr(n, NV3_CH_RAMFC + 0x20 + 4 * s, 0x00870a10u + s);
    wr32(n, 0x2500, 1);
    wr32(n, CHUSER(1, 0, 0x100), 0);
    const u32 channel = rd32(n, 0x3204) & 0x7f, pull1_switched = rd32(n, 0x3250);
    u32       saved = 0, loaded = 0;
    for (u32 s = 0; s < 8; s++) {
        const u32 fc = ramin3_rd(n, NV3_CH_RAMFC + 4 * s), ctx = rd32(n, NV3_CH_FIRST_CTX + 16 * s);
        nvr_logf("  subchannel %u: RAMFC channel 0 %08x, CACHE1 context %08x", s, fc, ctx);
        saved += fc == (0x870000u | (NV3_CH_OBJ + s));
        loaded += ctx == 0x00870a10u + s;
    }
    wr32(n, 0x3270, rd32(n, 0x3210));
    wr32(n, 0x2500, 0);
    nvr_logf("  CACHE1 contexts after the binds: %u of 8; PULL1 %08x, after the switch to channel %u %08x", bound,
             pull1_bound, channel, pull1_switched);
    begin("greg-nv3-ramfc-save", src);
    verdict(n, "greg-nv3-ramfc-save", channel == 1 && saved == 8, "channel 0's contexts in RAMFC after the switch", 8,
            saved);
    begin("greg-nv3-ramfc-load", src);
    verdict(n, "greg-nv3-ramfc-load", loaded == 8, "channel 1's contexts from RAMFC in CACHE1", 8, loaded);
    begin("greg-nv3-pull-context", src);
    verdict(n, "greg-nv3-pull-context", (pull1_bound & 0x10) && !(pull1_switched & 0x10),
            "PULL1 bit 4 after the binds (set) and after the switch (clear)", 0x10, pull1_bound & 0x10);

    /* PMC018: three methods in CACHE1, then a PFIFO reset through PMC_ENABLE bit 8 */
    begin("greg-nv3-pmc-enable-pfifo", "NT4 nv3_mini stateMc; envytools pmc.xml ENABLE (bit 8 PFIFO)");
    if (nv3_ch_fifo_saved[21] & 1) {
        skip(n, "greg-nv3-pmc-enable-pfifo", "the DMA pusher was running");
    } else {
        wr32(n, 0x3204, 0);
        for (u32 i = 0; i < 3; i++)
            wr32(n, USER(0, 0x104), i);
        const u32 put = rd32(n, 0x3210), pmc = rd32(n, 0x200);
        wr32(n, 0x200, pmc & ~0x100u);
        wr32(n, 0x200, pmc);
        const u32 r_put = rd32(n, 0x3210), r_get = rd32(n, 0x3270), r_status = rd32(n, 0x3214);
        nvr_logf("  PUT %x with three methods; after ENABLE bit 8 cleared and set: PUT %x, GET %x, STATUS %08x, PUSH0 "
                 "%08x, RAMHT %08x",
                 put, r_put, r_get, r_status, rd32(n, 0x3200), rd32(n, 0x2210));
        verdict(n, "greg-nv3-pmc-enable-pfifo", put != 0 && r_put == 0 && r_get == 0 && (r_status & 0x10),
                "CACHE1 PUT, GET and STATUS bit 4 after the reset", 0x10, r_put | r_get | (r_status & 0x10));
    }
    nv3_ch_close(n);
}

void
nvr_run_fifo(nvr *n)
{
    if (n->chipset == 3) {
        case_nv3_fifo(n);
        case_nv3_channel(n);
        return;
    }
    case_runout(n);
    case_fifo_regs(n);
}
