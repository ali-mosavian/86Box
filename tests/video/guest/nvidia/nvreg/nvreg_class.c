/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's class cases: the 2D classes no NVIDIA resource manager
 *          gives a client, driven through a PIO channel of nvreg's own
 *          (chan_open). The TNT's patchcord operation classes (10h, 11h,
 *          13h, 15h, 64h-67h; every RM refuses them), NV15's swizzled
 *          surface 9Eh (refused by every RM) and the NV10 family's
 *          alternative class IDs 82h, 67h, 87h and 79h under DEBUG_3 bit
 *          16 (refused too). They cover rows C2D001-C2D016, C2D057-C2D059
 *          and C2D332-C2D335 of
 *          tests/video/guest/nvidia/nvidia-matrix.tsv. The expected
 *          results are envytools' hardware tests
 *          (hwtest/pgraph_class_op.cc, pgraph_class_surf.cc,
 *          pgraph_mthd.h, pgraph_mthd_misc.cc, nvhw/pgraph_class.c);
 *          called from nvr_run_registers.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

#define I_DMA   0x12000u /* VRAM, base 0 */
#define I_DMA20 0x12010u /* VRAM, base 20h */
#define I_OBJ   0x12020u
#define H_DMA   0x00003d01u
#define H_DMA20 0x00003d02u
#define H_OBJ   0x00000c01u

/* NSOURCE bits (nvidia-nv15-pgraph.md) and PGRAPH INTR's MISSING_HW */
#define NS_DATA_ERROR 0x002u
#define NS_PROTECTION 0x004u
#define NS_STATE      0x800u
#define INTR_MISSING  0x010u

typedef struct step {
    u32 mthd, data;
    int wait; /* wait_graph's answer */
    u32 intr, nsource, access;
} step;

/* A fresh PIO channel with two DMA objects over VRAM (base 0, and base 20h by the adjust in word 0 bits 31:20, as
   nouveau's nv04 DMA objects), one object of class `cls` bound on subchannel 0, then `count` methods. After each the
   PGRAPH INTR, NSOURCE and FIFO access are kept; an interrupt is cleared and FIFO access turned back on, as an RM
   does. A step of a PGRAPH register (400000h on) writes it instead. `regs` are read after the last method into `got`. */
static void
run_steps(nvr *n, u32 debug3, u32 cls, step *s, unsigned count, const u32 *regs, u32 *got, unsigned nregs)
{
    const u32 objects[3][5] = {
        { I_DMA,   0x0000303du, n->bar1_size - 1,    3, 3 },
        { I_DMA20, 0x0200303du, n->bar1_size - 0x21, 3, 3 },
        { I_OBJ,   cls,         0,                   0, 0 },
    };
    chan_open(n);
    graph_channel(n, debug3);
    for (unsigned i = 0; i < 3; i++)
        for (unsigned w = 0; w < 4; w++)
            ramin_wr(n, objects[i][0] + 4 * w, objects[i][1 + w]);
    ramht_put(n, H_DMA, I_DMA);
    ramht_put(n, H_DMA20, I_DMA20);
    ramht_put(n, H_OBJ, I_OBJ);
    wr32(n, USER(0, 0), H_OBJ);
    const int bind      = wait_graph(n);
    const u32 bind_intr = rd32(n, 0x400100);
    nvr_logf("  class %02x DEBUG_3 %08x: bind wait %d INTR %08x", cls, debug3, bind, bind_intr);
    for (unsigned i = 0; i < count; i++) {
        if (s[i].mthd >= 0x400000) { /* a PGRAPH register set before the methods */
            wr32(n, s[i].mthd, s[i].data);
            continue;
        }
        wr32(n, USER(0, s[i].mthd), s[i].data);
        s[i].wait    = wait_graph(n);
        s[i].intr    = rd32(n, 0x400100);
        s[i].nsource = rd32(n, 0x400108);
        s[i].access  = rd32(n, 0x400720);
        nvr_logf("  %04x = %08x: wait %d INTR %08x NSOURCE %08x FIFO access %08x", s[i].mthd, s[i].data, s[i].wait,
                 s[i].intr, s[i].nsource, s[i].access);
        if (s[i].intr) {
            wr32(n, 0x400100, 0xffffffffu);
            wr32(n, 0x2100, 0xffffffffu);
            wr32(n, 0x400720, 1);
        }
    }
    for (unsigned i = 0; i < nregs; i++) {
        got[i] = rd32(n, regs[i]);
        nvr_logf("  %06x = %08x", regs[i], got[i]);
    }
    chan_close(n);
}

/* ---- C2D001-C2D016: the TNT's patchcord operation classes ---- */

/* envytools hwtest/pgraph_class_op.cc: each takes NOP (100h), NOTIFY (104h) and its notifier DMA (180h); 200h and the
   input methods after it (two inputs: 200h, 204h; three: to 208h) are MthdMissing (pgraph_mthd.h): INTR bit 4
   MISSING_HW and FIFO access off. MthdNotify (pgraph_mthd_misc.cc) raises a state error for NOTIFY without a notifier
   DMA, which STATE_CHECK (DEBUG_3 bit 28 on the TNT) makes an interrupt: the control channel without 180h shows the
   check is live, so no interrupt after 180h and 104h means the DMA was taken. */
static void
case_op_classes(nvr *n)
{
    static const u32 ops[8][2] = {
        { 0x10, 2 },
        { 0x11, 3 },
        { 0x13, 3 },
        { 0x15, 2 },
        { 0x64, 2 },
        { 0x65, 2 },
        { 0x66, 3 },
        { 0x67, 3 }
    };
    static const char *src    = "envytools hwtest/pgraph_class_op.cc, pgraph_mthd.h MthdMissing, pgraph_mthd_misc.cc "
                                "MthdNotify";
    const u32          debug3 = 0x0004ff31u | 1u << 28;
    if (n->chipset != 4) {
        skip(n, "greg-op-classes", "the patchcord operation classes are the TNT's alone (NV5 has none)");
        return;
    }
    for (unsigned c = 0; c < 8; c++) {
        const u32 cls  = ops[c][0];
        step      s[4] = {
            { 0x100, 0,     0, 0, 0, 0 },
            { 0x180, H_DMA, 0, 0, 0, 0 },
            { 0x104, 0,     0, 0, 0, 0 },
            { 0x100, 0,     0, 0, 0, 0 }
        };
        step ctl[1] = {
            { 0x104, 0, 0, 0, 0, 0 }
        };
        nvr_logf("CASE greg-op-%02x-notify", cls);
        nvr_logf("  source: %s", src);
        run_steps(n, debug3, cls, s, 4, 0, 0, 0);
        run_steps(n, debug3, cls, ctl, 1, 0, 0, 0);
        {
            const int taken = !s[0].intr && !s[1].intr && !s[2].intr;
            const int live  = (ctl[0].nsource & NS_STATE) != 0;
            n->info++;
            nvr_logf("RESULT greg-op-%02x-notify-done INFO PGRAPH INTR after the NOP that ends the notification "
                     "(the notifier write is not in envytools' test) got %08x",
                     cls, s[3].intr);
            if (taken && live)
                n->pass++;
            else
                n->fail++;
            nvr_logf("RESULT greg-op-%02x-notify %s NOP, DMA_NOTIFY and NOTIFY without an interrupt, NOTIFY without "
                     "the DMA a state error: expected INTR 0 0 0, NSOURCE bit 11 got INTR %08x %08x %08x, NSOURCE "
                     "%08x",
                     cls, taken && live ? "PASS" : "FAIL", s[0].intr, s[1].intr, s[2].intr, ctl[0].nsource);
        }
        nvr_logf("CASE greg-op-%02x-missing", cls);
        nvr_logf("  source: %s", src);
        {
            step m[3];
            int  ok = 1;
            for (unsigned i = 0; i < ops[c][1]; i++) {
                m[i].mthd = 0x200 + 4 * i;
                m[i].data = 0;
                run_steps(n, debug3, cls, &m[i], 1, 0, 0, 0);
                ok = ok && (m[i].intr & INTR_MISSING) && !(m[i].access & 1);
            }
            if (ok)
                n->pass++;
            else
                n->fail++;
            nvr_logf("RESULT greg-op-%02x-missing %s 200h-%03xh: INTR bit 4 and FIFO access off: expected INTR "
                     "00000010 access 0 got INTR %08x %08x %08x access %x %x %x",
                     cls, ok ? "PASS" : "FAIL",
                     0x200 + 4 * (ops[c][1] - 1), m[0].intr, m[1].intr, ops[c][1] > 2 ? m[2].intr : 0,
                     m[0].access & 1, m[1].access & 1, ops[c][1] > 2 ? m[2].access & 1 : 0);
        }
    }
}

/* ---- C2D057-C2D059: NV15's swizzled surface 9Eh ---- */

/* envytools hwtest/pgraph_class_surf.cc, SurfSwz (kind SURF_NV10 for 9Eh): MthdDmaSurf takes the DMA into slot 5's
   BBASE5 (40066Ch) and BLIMIT5 (400698h, limit | Fh), with a base not 64-byte aligned a protection error (NSOURCE
   bit 2); MthdSurfSwzFormat stores the log2 sizes in BSWIZZLE5 (4006A0h), allows a height exponent of 0 on 9Eh and,
   before NV20, a format code of 0 in SURF_FORMAT's slot 5 (400724h bits 23:20); MthdSurfOffset takes a 64-byte
   aligned offset into BOFFSET5 (400654h) and gives any other a data error (DEBUG_3 bit 20 makes it an interrupt). */
static void
case_swz_9e(nvr *n)
{
    static const char *src    = "envytools hwtest/pgraph_class_surf.cc SurfSwz, MthdDmaSurf, MthdSurfSwzFormat, "
                                "MthdSurfOffset";
    const u32          debug3 = 0xf40e0830u | 1u << 20;
    if (n->chipset <= 0x10) {
        skip(n, "greg-swz-9e", "class 9Eh is NV15's (envytools nv04_pgraph_is_nv15p)");
        return;
    }
    {
        step s[2] = {
            { 0x184, H_DMA,   0, 0, 0, 0 },
            { 0x184, H_DMA20, 0, 0, 0, 0 }
        };
        const u32 regs[2] = { 0x40066c, 0x400698 };
        u32       got[2], limit = ((n->bar1_size - 1) & 0x07fffff0u) | 0xf;
        step      first[1] = {
            { 0x184, H_DMA, 0, 0, 0, 0 }
        };
        begin("greg-swz-9e-dma", src);
        run_steps(n, debug3, 0x9e, first, 1, regs, got, 2);
        run_steps(n, debug3, 0x9e, s, 2, 0, 0, 0);
        const int ok = !first[0].intr && got[0] == 0 && got[1] == limit && (s[1].nsource & NS_PROTECTION);
        if (ok)
            n->pass++;
        else
            n->fail++;
        nvr_logf("RESULT greg-swz-9e-dma %s DMA_IMAGE: BBASE5 0, BLIMIT5 the limit, a base of 20h NSOURCE bit 2: "
                 "expected 00000000 %08x NSOURCE 4 got INTR %08x BBASE5 %08x BLIMIT5 %08x NSOURCE %08x",
                 ok ? "PASS" : "FAIL", limit, first[0].intr, got[0], got[1], s[1].nsource);
    }
    {
        /* slot 5's format preset to 5 shows the method writes 0 there */
        step s[3] = {
            { 0x400724, 0x00500000u, 0, 0, 0, 0 },
            { 0x184,    H_DMA,       0, 0, 0, 0 },
            { 0x300,    0x00040003u, 0, 0, 0, 0 }
        };
        const u32 regs[2] = { 0x4006a0, 0x400724 };
        u32       got[2];
        begin("greg-swz-9e-format", src);
        run_steps(n, debug3, 0x9e, s, 3, regs, got, 2);
        const int ok = !s[2].intr && got[0] == 0x00040000u && ((got[1] >> 20) & 0xf) == 0;
        if (ok)
            n->pass++;
        else
            n->fail++;
        nvr_logf("RESULT greg-swz-9e-format %s FORMAT R5G6B5, 16x1: no interrupt, BSWIZZLE5 00040000, SURF_FORMAT "
                 "slot 5 0: got INTR %08x BSWIZZLE5 %08x SURF_FORMAT %08x",
                 ok ? "PASS" : "FAIL", s[2].intr, got[0],
                 got[1]);
    }
    {
        step s[3] = {
            { 0x184, H_DMA, 0, 0, 0, 0 },
            { 0x304, 0x40,  0, 0, 0, 0 },
            { 0x304, 0x20,  0, 0, 0, 0 }
        };
        const u32 regs[1] = { 0x400654 };
        u32       got[1];
        step      ok_only[2] = {
            { 0x184, H_DMA, 0, 0, 0, 0 },
            { 0x304, 0x40,  0, 0, 0, 0 }
        };
        begin("greg-swz-9e-offset", src);
        run_steps(n, debug3, 0x9e, ok_only, 2, regs, got, 1);
        run_steps(n, debug3, 0x9e, s, 3, 0, 0, 0);
        const int ok = !ok_only[1].intr && got[0] == 0x40 && (s[2].nsource & NS_DATA_ERROR);
        if (ok)
            n->pass++;
        else
            n->fail++;
        nvr_logf("RESULT greg-swz-9e-offset %s OFFSET 40h taken into BOFFSET5, 20h a data error: expected 00000040 "
                 "NSOURCE 2 got INTR %08x BOFFSET5 %08x NSOURCE %08x",
                 ok ? "PASS" : "FAIL", ok_only[1].intr, got[0],
                 s[2].nsource);
    }
}

/* ---- C2D332-C2D335: the alternative class IDs ---- */

/* envytools nvhw/pgraph_class.c and nv04_pgraph_prep_mthd: with DEBUG_3 bit 16 the NV10 family takes 82h as 62h,
   67h as 63h, 87h as 89h and 79h as 7Bh. Each alternative ID is checked by its class's own format method: a valid
   value is taken without an interrupt and 0, which every one of these formats refuses (MthdSurf2DFormat,
   MthdSifmFormat, the TFC's format), is a data error under DEBUG_3 bit 20. The same ID without bit 16 is logged:
   envytools gives it no class behaviour. */
static void
case_alt_classes(nvr *n)
{
    static const u32 alt[4][3] = {
        { 0x82, 0x62, 4 },
        { 0x67, 0x63, 7 },
        { 0x87, 0x89, 7 },
        { 0x79, 0x7b, 1 }
    };
    static const char *src    = "envytools nvhw/pgraph_class.c; hwtest pgraph_class_surf.cc, pgraph_class_sifm.cc";
    const u32          debug3 = 0xf40e0830u | 1u << 20;
    if (!is_celsius(n)) {
        skip(n, "greg-alt-classes", "the alternative class IDs are the NV10 family's");
        return;
    }
    for (unsigned i = 0; i < 4; i++) {
        step on[2] = {
            { 0x300, alt[i][2], 0, 0, 0, 0 },
            { 0x300, 0,         0, 0, 0, 0 }
        };
        step off[1] = {
            { 0x300, alt[i][2], 0, 0, 0, 0 }
        };
        nvr_logf("CASE greg-alt-%02x", alt[i][0]);
        nvr_logf("  source: %s", src);
        run_steps(n, debug3 | 1u << 16, alt[i][0], on, 2, 0, 0, 0);
        run_steps(n, debug3, alt[i][0], off, 1, 0, 0, 0);
        const int ok = !on[0].intr && (on[1].nsource & NS_DATA_ERROR);
        if (ok)
            n->pass++;
        else
            n->fail++;
        nvr_logf("RESULT greg-alt-%02x %s class %02xh as %02xh with DEBUG_3 bit 16: format %u taken, 0 a data error: "
                 "expected INTR 0, NSOURCE bit 1 got INTR %08x, NSOURCE %08x",
                 alt[i][0], ok ? "PASS" : "FAIL",
                 alt[i][0], alt[i][1], alt[i][2], on[0].intr, on[1].nsource);
        n->info++;
        nvr_logf("RESULT greg-alt-%02x-off INFO the same ID without DEBUG_3 bit 16 (no source): INTR NSOURCE after "
                 "format %u got %08x %08x",
                 alt[i][0], alt[i][2], off[0].intr, off[0].nsource);
    }
}

void
nvr_run_class(nvr *n)
{
    if (!n->bar1 || n->chipset < 4) {
        skip(n, "greg-class", "a PIO channel needs the NV4 family's PRAMIN and BAR1");
        return;
    }
    case_op_classes(n);
    case_swz_9e(n);
    case_alt_classes(n);
}
