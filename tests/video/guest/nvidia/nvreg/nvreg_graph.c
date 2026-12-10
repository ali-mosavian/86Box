/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's PGRAPH cases: interrupt enables, the DEBUG_3 checks
 *          (data, DMA, state, forced failure, alternate classes), the
 *          context registers and the NV10 family's status and queue
 *          registers, and the RIVA 128's PGRAPH registers. They cover the
 *          pgraph and common rows of
 *          tests/video/guest/nvidia/nvidia-matrix.tsv that greg owns (row
 *          ids in each case's comment). Called from nvr_run_registers
 *          (nvreg.c); each case puts back what it changes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

#define I_CLIP 0x12000u
#define I_SURF 0x12010u
#define H_CLIP 0x00002019u
#define H_SURF 0x00002042u

/* DEBUG_3 with every check off, the rest as the drivers set it: the TNT's from xf86-video-nv (4004FF31h), the NV10
   family's from NVIDIA's drivers and nouveau (F5DE0830h) less bits 20-24. Bits 29 and 30 stay set on the NV10
   family, so context binds and OPERATION run in hardware. */
static u32
debug3_base(const nvr *n)
{
    return is_celsius(n) ? 0xf40e0830u : 0x4004ff31u;
}

/* A channel with a clip object (19h) and a 2D surface (42h) in RAMHT, the surface bound on subchannel 0, then one
   method; returns NSOURCE (400108h) once PGRAPH is idle or interrupting. INTR and NSOURCE are logged. */
static u32
surf_method(nvr *n, const char *id, u32 debug3, u32 method, u32 data)
{
    chan_open(n);
    graph_channel(n, debug3);
    const u32 objects[2][2] = {
        { I_CLIP, 0x19 },
        { I_SURF, 0x42 }
    };
    for (unsigned i = 0; i < 2; i++) {
        ramin_wr(n, objects[i][0], objects[i][1]);
        for (u32 w = 4; w < 16; w += 4)
            ramin_wr(n, objects[i][0] + w, 0);
    }
    ramht_put(n, H_CLIP, I_CLIP);
    ramht_put(n, H_SURF, I_SURF);
    wr32(n, USER(0, 0), H_SURF);
    const int bind      = wait_graph(n);
    const u32 bind_intr = rd32(n, 0x400100);
    wr32(n, USER(0, method), data);
    const int done = wait_graph(n);
    const u32 intr = rd32(n, 0x400100), nsource = rd32(n, 0x400108), nstatus = rd32(n, 0x400104);
    nvr_logf("  %s: DEBUG_3 %08x (read %08x); bind wait %d INTR %08x; method %04x = %08x: wait %d INTR %08x NSTATUS "
             "%08x NSOURCE %08x",
             id, debug3, rd32(n, 0x40008c), bind, bind_intr, method, data, done, intr, nstatus, nsource);
    chan_close(n);
    return nsource;
}

/* ---- CMN043, CMN044, CMN045, PGR063 ---- */

/* nvidia-nv15-pgraph.md "Debug and configuration" and envytools hwtest/pgraph_mthd.h: DEBUG_3 bit 20 DATA_CHECK makes
   an invalid method value raise ERROR with NSOURCE bit 1 DATA_ERROR (42h FORMAT 0 is invalid); bit 23 DMA_CHECK does
   the same for a bind of an object of the wrong class (42h 0184h given the clip object); STATE_CHECK (bit 28 on
   NV4/NV5, 24 on the NV10 family) raises NSOURCE bit 11 STATE_INVALID for 0104h NOTIFY with no notifier DMA object;
   bit 21 DATA_CHECK_FORCE_FAIL, with bit 20, makes every method but 0000h a DATA_ERROR. */
static void
case_debug3_checks(nvr *n)
{
    static const char *src  = "nvidia-nv15-pgraph.md Debug and configuration; envytools hwtest/pgraph_mthd.h";
    const u32          base = debug3_base(n), state = is_celsius(n) ? 1u << 24 : 1u << 28;
    u32                ns;
    begin("greg-pgraph-data-check", src);
    ns            = surf_method(n, "data check on", base | 1u << 20, 0x300, 0);
    const u32 off = surf_method(n, "data check off", base, 0x300, 0);
    verdict(n, "greg-pgraph-data-check", (ns & 2) && !(off & 2),
            "NSOURCE bit 1 for 42h FORMAT 0 with DEBUG_3 bit 20 (and none without)", 2, (ns & 2) | (off & 2) << 4);
    begin("greg-pgraph-dma-check", src);
    ns                = surf_method(n, "dma check on", base | 1u << 23, 0x184, H_CLIP);
    const u32 dma_off = surf_method(n, "dma check off", base, 0x184, H_CLIP);
    verdict(n, "greg-pgraph-dma-check", (ns & 2) && !(dma_off & 2),
            "NSOURCE bit 1 for 42h 0184h given a clip object with bit 23 (and none without)", 2,
            (ns & 2) | (dma_off & 2) << 4);
    begin("greg-pgraph-state-check", src);
    ns               = surf_method(n, "state check on", base | state, 0x104, 0);
    const u32 st_off = surf_method(n, "state check off", base, 0x104, 0);
    verdict(n, "greg-pgraph-state-check", (ns & 0x800) && !(st_off & 0x800),
            "NSOURCE bit 11 for 0104h without a notifier (STATE_CHECK set, then clear)", 0x800,
            (ns & 0x800) | (st_off & 0x800) << 4);
    begin("greg-pgraph-data-force-fail", src);
    ns = surf_method(n, "forced failure", base | 3u << 20, 0x300, 0xa);
    verdict(n, "greg-pgraph-data-force-fail", ns & 2, "NSOURCE bit 1 for a valid 42h FORMAT (0Ah) with bits 20 and 21",
            2, ns & 2);
}

/* ---- PGR012 and the NV10 family's registers: PGR008, PGR030, PGR033, PGR036, PGR041, PGR044, PGR046, PGR058,
        PGR069, PGR071, PGR072, PGR090, PGR106, CMN002 ---- */

/* Masks from envytools' register test as nvidia-nv15-pgraph.md lists them: INTR_EN 11311h on the TNT and 1113711h
   on the NV10 family; DEBUG_3 FFFFFC70h (NV10) and FFFFFF78h (NV15); CTX_CONTROL 11010003h; CTX_USER 1F00E000h
   (NV10) and 9F00E000h (NV15, bit 31 its own); CTX_CACHE_A 7F33F0FFh (NV10) and 7FB3F0FFh (NV15), ignored while FIFO
   access is set; LIMIT_VIOL_PIX FFFFFFF0h; FIFO_MTHD 01171FFCh; DMA_A_XLATE_INST FFFFh; STATE3D 631FFFFFh (NV15),
   7100FFFFh after FFFFFFFFh (NV10). A DEBUG_1
   write swaps bits 30 and 31 on the NV10 family. */
static void
case_graph_regs(nvr *n)
{
    static const char *src    = "nvidia-nv15-pgraph.md register table (envytools hwtest pgraph register masks)";
    const u32          access = rd32(n, 0x400720);
    rb_check(n, "greg-pgraph-intr-en", src, 0x400140, 0xffffffffu, 0xffffffffu, is_tnt(n) ? 0x11311u : 0x1113711u);
    if (!is_celsius(n)) {
        const u32 old = rd32(n, 0x400170);
        wr32(n, 0x400170, 0xffffffffu);
        info(n, "greg-pgraph-ctx-control-tnt", "CTX_CONTROL (400170h) after FFFFFFFFh", rd32(n, 0x400170));
        wr32(n, 0x400170, old);
        info(n, "greg-pgraph-status", "STATUS (400700h) with PGRAPH idle", rd32(n, 0x400700));
        return;
    }
    const int nv15 = n->chipset == 0x15;
    wr32(n, 0x400720, 0);
    rb_check(n, "greg-pgraph-debug3-mask", src, 0x40008c, 0xffffffffu, 0xffffffffu, nv15 ? 0xffffff78u : 0xfffffc70u);
    // envytools' CtxControlRegister reads past bits 8 and 20, which run on their own.
    rb_check(n, "greg-pgraph-ctx-control", src, 0x400144, 0xffffffffu, 0xffeffeffu, 0x11010003u);
    rb_check(n, "greg-pgraph-ctx-user", src, 0x400148, 0xffffffffu, 0xffffffffu, nv15 ? 0x9f00e000u : 0x1f00e000u);
    rb_check(n, "greg-pgraph-limit-viol-pix", src, 0x400610, 0xffffffffu, 0xffffffffu, 0xfffffff0u);
    rb_check(n, "greg-pgraph-fifo-mthd", src, 0x400730, 0xffffffffu, 0xffffffffu, 0x01171ffcu);
    rb_check(n, "greg-pgraph-dma-a-xlate-inst", src, 0x401040, 0xffffffffu, 0xffffffffu, 0xffffu);
    // envytools' MMIOWriteControlNv4Test: NV10 keeps 0100FFFFh and bit 28 sets 30:28 too.
    rb_check(n, "greg-pgraph-state3d", src, 0x40077c, 0xffffffffu, 0xffffffffu, nv15 ? 0x631fffffu : 0x7100ffffu);
    const u32 cache_mask = nv15 ? 0x7fb3f0ffu : 0x7f33f0ffu;
    rb_check(n, "greg-pgraph-ctx-cache-a", src, 0x400160, 0xffffffffu, 0xffffffffu, cache_mask);
    const u32 cache = rd32(n, 0x400160);
    wr32(n, 0x400720, 1);
    wr32(n, 0x400160, cache ^ 0x42);
    const u32 held = rd32(n, 0x400160);
    wr32(n, 0x400720, 0);
    wr32(n, 0x400160, cache);
    begin("greg-pgraph-ctx-cache-locked", src);
    verdict(n, "greg-pgraph-ctx-cache-locked", held == cache, "CTX_CACHE_A[0] after a write with FIFO access set", cache,
            held);
    const u32 d1 = rd32(n, 0x400084);
    wr32(n, 0x400084, (d1 & 0x3fffffffu) | 0x40000000u);
    const u32 swapped = rd32(n, 0x400084);
    wr32(n, 0x400084, d1);
    begin("greg-pgraph-debug1-swap", "nvidia-nv15-pgraph.md DEBUG_1: a write swaps bits 30 and 31");
    verdict(n, "greg-pgraph-debug1-swap", (swapped >> 30) == 2, "DEBUG_1 bits 31:30 after writing bit 30 alone", 2,
            swapped >> 30);
    info(n, "greg-pgraph-status", "STATUS (400700h) with PGRAPH idle", rd32(n, 0x400700));
    wr32(n, 0x400720, access);

    /* CMN002: with DEBUG_3 bit 16, 82h is the 2D surface class (62h); envytools pgraph_class.c */
    begin("greg-pgraph-alt-class", "nvidia-nv15-pgraph.md Objects and classes; envytools nvhw/pgraph_class.c");
    chan_open(n);
    graph_channel(n, debug3_base(n) | 1u << 16);
    ramin_wr(n, I_SURF, 0x82);
    for (u32 w = 4; w < 16; w += 4)
        ramin_wr(n, I_SURF + w, 0);
    ramht_put(n, H_SURF, I_SURF);
    wr32(n, USER(0, 0), H_SURF);
    wait_graph(n);
    // PGR030: envytools' nv04_pgraph_mthd copies ST2_DH (40076Ch) to TRAPPED_DATA_HIGH at a method it stages
    // itself; whether one from PFIFO leaves ST2_DH alone is not documented, so the value is logged only.
    const u32 st2_dh = rd32(n, 0x40076c);
    wr32(n, 0x40076c, 0x5a5a1234u);
    wr32(n, USER(0, 0x300), 0xa);
    const int alt_wait = wait_graph(n);
    const u32 alt_intr = rd32(n, 0x400100), alt_ns = rd32(n, 0x400108), trapped_high = rd32(n, 0x40070c);
    wr32(n, 0x40076c, st2_dh);
    chan_close(n);
    info(n, "greg-pgraph-trapped-data-high", "TRAPPED_DATA_HIGH (40070Ch) after a method with ST2_DH 5A5A1234h",
         trapped_high);
    nvr_logf("  class 82h with DEBUG_3 bit 16: FORMAT 0Ah: wait %d INTR %08x NSOURCE %08x", alt_wait, alt_intr, alt_ns);
    verdict(n, "greg-pgraph-alt-class", alt_intr == 0, "PGRAPH INTR after 82h FORMAT 0Ah with DEBUG_3 bit 16", 0,
            alt_intr);
}

/* ---- PGR008 ---- */

/* envytools nvhw/pgraph.c pgraph_state3d_ok and hwtest MthdTest::mutate: on the NV10 family, DEBUG_3 bit 27 makes a 3D
   class's method (54h CONTROL, 314h) wait with INTR bit 13 unless STATE3D carries the class's flag (D5, bit 29, with
   DEBUG_3 bit 13 clear); NV10 keeps it through bit 28, which sets bits 30:28 (MMIOWriteControlNv4Test). */
static void
case_state3d_check(nvr *n)
{
    static const char *src   = "nvidia-nv15-pgraph.md STATE3D; envytools nvhw/pgraph.c pgraph_state3d_ok";
    const u32          saved = rd32(n, 0x40077c), d5 = n->chipset == 0x15 ? 0x20000000u : 0x10000000u;
    u32                intr[2];
    for (unsigned owner = 0; owner < 2; owner++) {
        chan_open(n);
        graph_channel(n, debug3_base(n) | 1u << 27);
        wr32(n, 0x40077c, owner ? d5 : 0);
        ramin_wr(n, I_SURF, 0x54);
        for (u32 w = 4; w < 16; w += 4)
            ramin_wr(n, I_SURF + w, 0);
        ramht_put(n, H_SURF, I_SURF);
        wr32(n, USER(0, 0), H_SURF);
        const int bind = wait_graph(n);
        wr32(n, USER(0, 0x314), 0x00100000u);
        const int done = wait_graph(n);
        intr[owner]    = rd32(n, 0x400100);
        nvr_logf("  STATE3D %08x: 54h bind wait %d, CONTROL wait %d, INTR %08x, FIFO access %u", rd32(n, 0x40077c),
                 bind, done, intr[owner], rd32(n, 0x400720));
        chan_close(n);
    }
    wr32(n, 0x40077c, saved);
    begin("greg-pgraph-state3d-check", src);
    verdict(n, "greg-pgraph-state3d-check", (intr[0] & 0x2000) && !(intr[1] & 0x2000),
            "INTR bit 13 for 54h CONTROL with DEBUG_3 bit 27, without D5 (and none with it)", 0x2000,
            (intr[0] & 0x2000) | (intr[1] & 0x2000) << 4);
}

/* ---- the RIVA 128: PGR114, PGR122, PGR124, PGR127, PGR136, PGR137, PGR141 ---- */

/* envytools hwtest pgraph register masks for NV3 (INTR_EN 11111111h, INVALID_EN 11111h, DMA_INTR_EN 11111h, FIFO
   bit 0) and its pgraph_reset: a DEBUG_0 write with bit 0 clears DMA_INTR_EN and XY_MISC_1 but bits 27:24; DEBUG_1
   bit 4 clears XY_MISC_1 bit 0; PGRAPH's reset leaves FIFO (4006A4h) at 1. NT4 nv3_mini grService reads STATUS. */
static void
case_nv3_graph(nvr *n)
{
    static const char *src = "envytools hwtest pgraph_state (NV3 masks, pgraph_reset); NT4 nv3_mini";
    rb_check(n, "greg-nv3-pgraph-intr-en", src, 0x400140, 0xffffffffu, 0xffffffffu, 0x11111111u);
    rb_check(n, "greg-nv3-pgraph-invalid-en", src, 0x400144, 0xffffffffu, 0xffffffffu, 0x11111u);
    rb_check(n, "greg-nv3-pgraph-dma-intr-en", src, 0x401140, 0xffffffffu, 0xffffffffu, 0x11111u);
    // Linux leaves ENABLE bit 12 clear on the RIVA 128 (01100100h): set it first, so clearing it resets PGRAPH.
    const u32 pmc = rd32(n, 0x200), fifo = rd32(n, 0x4006a4);
    wr32(n, 0x200, pmc | 0x1000u);
    wr32(n, 0x4006a4, 0);
    const u32 fifo_off = rd32(n, 0x4006a4);
    wr32(n, 0x200, pmc & ~0x1000u);
    wr32(n, 0x200, pmc | 0x1000u);
    const u32 fifo_reset = rd32(n, 0x4006a4);
    wr32(n, 0x4006a4, fifo);
    wr32(n, 0x200, pmc);
    nvr_logf("  ENABLE %08x; FIFO %08x; after writing 0 %08x; after a PGRAPH reset %08x", pmc, fifo, fifo_off,
             fifo_reset);
    begin("greg-nv3-pgraph-fifo", src);
    verdict(n, "greg-nv3-pgraph-fifo", fifo_off == 0 && fifo_reset == 1, "FIFO after a PGRAPH reset (ENABLE bit 12)", 1,
            fifo_reset);

    const u32 d0 = rd32(n, 0x400080), d1 = rd32(n, 0x400084), xy1 = rd32(n, 0x400518), dien = rd32(n, 0x401140);
    wr32(n, 0x401140, 0x11111);
    wr32(n, 0x400518, 0x0f177331u);
    wr32(n, 0x400080, d0 | 1);
    wr32(n, 0x400080, d0 & ~1u);
    const u32 dien_after = rd32(n, 0x401140), xy1_after = rd32(n, 0x400518);
    wr32(n, 0x400518, 0x1);
    wr32(n, 0x400084, d1 | 0x10);
    const u32 xy1_d1 = rd32(n, 0x400518);
    wr32(n, 0x400084, d1);
    wr32(n, 0x400080, d0);
    wr32(n, 0x400518, xy1);
    wr32(n, 0x401140, dien);
    nvr_logf("  DEBUG_0 pulse: DMA_INTR_EN %08x, XY_MISC_1 %08x; DEBUG_1 bit 4: XY_MISC_1 %08x", dien_after, xy1_after,
             xy1_d1);
    begin("greg-nv3-pgraph-debug0-reset", src);
    verdict(n, "greg-nv3-pgraph-debug0-reset", dien_after == 0 && xy1_after == 0x0f000000u,
            "DMA_INTR_EN and XY_MISC_1 after DEBUG_0 bit 0", 0x0f000000u, dien_after | xy1_after);
    begin("greg-nv3-pgraph-debug1-xy", src);
    verdict(n, "greg-nv3-pgraph-debug1-xy", !(xy1_d1 & 1), "XY_MISC_1 bit 0 after DEBUG_1 bit 4", 0, xy1_d1 & 1);
    info(n, "greg-nv3-pgraph-status", "STATUS (4006B0h) with PGRAPH idle", rd32(n, 0x4006b0));
}

void
nvr_run_graph(nvr *n)
{
    if (n->chipset == 3) {
        case_nv3_graph(n);
        return;
    }
    case_debug3_checks(n);
    case_graph_regs(n);
    if (is_celsius(n))
        case_state3d_check(n);
}
