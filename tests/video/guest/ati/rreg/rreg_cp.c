/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg-cp-*: the command processor, the register backbone
 *          manager and the engines' time, one case per row C of the R100
 *          matrix (doc/hardware/ati-radeon-cp.md). The ring buffer's
 *          registers, its read pointer copy and swaps, indirect buffers,
 *          the CSQ modes and the PIO apertures, the micro engine's RAM
 *          and the microcode builds, the scratch registers and their
 *          copies, RBBM_STATUS and its debug registers, WAIT_UNTIL,
 *          ISYNC_CNTL and the cache flushes, the PM4 packet types and the
 *          type-3 opcodes as packets (the 3D draws only as packets: their
 *          drawing is the 3D blocks'), the three routes to memory (video
 *          memory, the PCI GART, the AGP window), and the engines' time.
 *
 *          Most cases run their own ring (cr_*) and put the core's back
 *          (rr_cp_start) when they end; cases that can wedge the CP run
 *          last and recover with rr_engine_reset and rr_cp_start.
 *          Sources: ATI's M6 Register Reference Guide
 *          (RRG-216M6-00-01OEM), Linux radeon (r100.c, r100d.h,
 *          radeon_cp.c, radeon_ring.c), xf86-video-ati, the X.org kdrive
 *          ati driver (ati_dma.c, PIO mode), AMD's R5xx Acceleration
 *          guide (hints), and Windows driver traces as the chip reference
 *          cites them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- registers only this block uses (M6 RRG; Linux radeon_reg.h, r100d.h) ---- */

#define RBBM_CNTL             0x00ec
#define AIC_CNTL              0x01d0 /* 0 PCIGART_TRANSLATE_EN, 1 DIS_OUT_OF_PCI_GART_ACCESS */
#define AIC_PT_BASE           0x01d8
#define AIC_LO_ADDR           0x01dc
#define AIC_HI_ADDR           0x01e0
#define CRTC_VLINE_CRNT_VLINE 0x0210 /* [27:16] the current line */
#define CRTC_GUI_TRIG_VLINE   0x0218 /* [11:0] START, 15 INV, [27:16] END, 31 VLINE */
#define CRTC_OFFSET           0x0224 /* [26:3] offset, 30 GUI_TRIG_OFFSET, 31 lock */
#define OV0_SCALE_CNTL        0x0420
#define CP_CSQ_MODE           0x0744
#define DMA_GUI_TABLE_ADDR    0x0780
#define DMA_GUI_STATUS        0x0790 /* [4:0] DTAQ_AVAIL, 21 ACTIVE */
#define CP_DEBUG              0x07ec
#define CP_CSQ_ADDR           0x07f0
#define CP_CSQ_DATA           0x07f4
#define RBBM_CNTL_2           0x0e44
#define RBBM_SOFT_RESET_2     0x0e48
#define NQWAIT_UNTIL          0x0e50
#define RBBM_CMDFIFO_ADDR     0x0e70
#define RBBM_CMDFIFO_DATAL    0x0e74
#define RBBM_CMDFIFO_DATAH    0x0e78
#define RBBM_CMDFIFO_STAT     0x0e7c /* [5:0] RPTR, [13:8] WPTR */
#define DSTCACHE_CTLSTAT      0x1714
#define RBBM_STATUS_2         0x1740
#define PP_MISC               0x1c14
#define PP_CNTL               0x1c38
#define RB3D_CNTL             0x1c3c
#define RB3D_COLOROFFSET      0x1c40
#define RE_WIDTH_HEIGHT       0x1c44
#define RB3D_COLORPITCH       0x1c48
#define SE_CNTL               0x1c4c
#define SE_COORD_FMT          0x1c50
#define RB3D_PLANEMASK        0x1d84
#define SE_VTX_FMT            0x2080
#define SE_VF_CNTL            0x2084
#define SE_CNTL_STATUS        0x2140 /* 8 TCL_BYPASS */
#define RE_TOP_LEFT           0x26c0
#define RB3D_ZCACHE_CTLSTAT   0x3254
#define DEFAULT_PITCH_OFFSET  0x16e0

/* PLL registers (CLOCK_CNTL_INDEX) */
#define PLL_M_SPLL_REF_FB_DIV 0x0a
#define PLL_SCLK_CNTL         0x0d
#define PLL_MCLK_CNTL         0x12

/* CP_RB_CNTL (M6 RRG p. 2-126) */
#define RB_BLKSZ(n)    ((u32) (n) << 8)
#define BUF_SWAP(n)    ((u32) (n) << 16)
#define MAX_FETCH(n)   ((u32) (n) << 18)
#define RB_RPTR_WR_ENA 0x80000000u
#define RB_PTR_MASK    0x007fffffu

/* CP_CSQ_CNTL, CP_ME_CNTL, CP_STAT */
#define CSQ_MODE(m)      ((u32) (m) << 28)
#define ME_STEP          0x80000000u
#define ME_BUSY          0x20000000u
#define CP_BUSY_BITS     0xc0000000u /* CP_BUSY, CMDSTRM_BUSY */
#define CSQ_PRIMARY_BUSY 0x00000800u

/* RBBM_STATUS (M6 RRG pp. 2-79 to 2-80) */
#define RQ_BITS         0x00007f00u
#define ENG_EV_BUSY     0x00008000u
#define CP_CMDSTRM_BUSY 0x00010000u
#define BUSY_2D         0x00060000u /* E2_BUSY, RB2D_BUSY */
#define BUSY_3D         0x01f80000u /* RB3D, SE, RE, TAM, TDM, PB */
#define LINUX_BITS      0x0e000000u /* TIM_BUSY, GA_BUSY, CBA2D_BUSY */

/* WAIT_UNTIL (M6 RRG pp. 2-82 to 2-83) */
#define WAIT_CRTC_PFLIP      0x00000001u
#define WAIT_RE_CRTC_VLINE   0x00000002u
#define WAIT_FE_CRTC_VLINE   0x00000004u
#define WAIT_CRTC_VLINE      0x00000008u
#define WAIT_DMA_VID_IDLE    0x00000100u
#define WAIT_DMA_GUI_IDLE    0x00000200u
#define WAIT_CMDFIFO         0x00000400u
#define WAIT_OV0_FLIP        0x00000800u
#define WAIT_OV0_SLICEDONE   0x00001000u
#define WAIT_2D_IDLECLEAN    0x00010000u
#define WAIT_BOTH_CRTC_PFLIP 0x40000000u

/* ISYNC_CNTL (M6 RRG pp. 2-80 to 2-81) */
#define ISYNC_ANY3D_IDLE2D      0x00000002u
#define ISYNC_CPSCRATCH_IDLEGUI 0x00000020u

/* DMA descriptor command (M6 RRG p. 2-135) */
#define DMA_EOL    0x80000000u
#define DMA_INTDIS 0x40000000u

#define MK(n)      (0x43500000u | (n)) /* marker values the cases write */
#define SENTINEL   0x5eadbeefu
#define CORE_DW    4096u
#define REF_KHZ    27000u /* the boards' reference crystal (ROM PLL_INFO) */
#define SCRATCH(n) (SCRATCH_REG0 + 4u * (n))

/* ---- small helpers ---- */

/* BUF_SWAP, RB_RPTR_SWAP, SCRATCH_SWAP and the DMA swaps: 0 none, 1 bytes in each 16-bit half, 2 the whole dword, 3
   the 16-bit halves (M6 RRG p. 2-126). Each is its own inverse. */
static u32
swapd(u32 v, u32 mode)
{
    switch (mode & 3) {
        case 1:
            return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
        case 2:
            return (v << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
        case 3:
            return (v << 16) | (v >> 16);
        default:
            return v;
    }
}

static u32
log2u(u32 v)
{
    u32 n = 0;
    while ((1u << n) < v)
        n++;
    return n;
}

/* Waits until reg reads want, up to ms; 1 if it did. */
static int
poll_eq(rr *r, u32 reg, u32 want, u32 ms)
{
    u32 t0 = plat_ms();
    while (rd(r, reg) != want)
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

/* Waits until the bits in mask of reg read 0, up to ms; 1 if they did. */
static int
poll_clear(rr *r, u32 reg, u32 mask, u32 ms)
{
    u32 t0 = plat_ms();
    while (rd(r, reg) & mask)
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

/* Waits until a dword of memory reads want, up to ms. */
static int
poll_mem(rr *r, volatile u32 *p, u32 want, u32 ms)
{
    u32 t0 = plat_ms();
    (void) r;
    while (*p != want)
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

/* Spins until the guest's clock has moved on by ms. */
static void
spin_ms(u32 ms)
{
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < ms)
        ;
}

/* IEEE single bits of a small whole number, for vertex data. */
static u32
fbits(int n)
{
    union {
        float f;
        u32   u;
    } v;
    v.f = (float) n;
    return v.u;
}

/* ---- the core's ring ---- */

static int
core_on(rr *r)
{
    if (r->cp_on)
        return 1;
    if (rr_cp_start(r, CORE_DW))
        return 1;
    rr_skip(r, "the CP did not start");
    return 0;
}

/* The core's ring again from its start, the microcode reloaded (rr_cp_start). */
static void
core_restart(rr *r)
{
    wr(r, CP_CSQ_CNTL, 0);
    r->cp_on = 0;
    rr_cp_start(r, CORE_DW);
}

/* After a case that may have wedged the CP: the engines and the CP reset (Linux r100_gpu_reset), the ring started
   again. */
static void
core_recover(rr *r)
{
    wr(r, CP_CSQ_CNTL, 0);
    rr_engine_reset(r);
    wr(r, CP_ME_CNTL, ME_MODE);
    core_restart(r);
}

/* ---- a case's own ring ---- */

typedef struct cr {
    volatile u32 *cpu;   /* dword 0 as the CPU sees it */
    u32           mc;    /* dword 0's MC address */
    u32           n;     /* dwords, a power of two */
    u32           w;     /* dwords written, free running */
    u32           swap;  /* BUF_SWAP the dwords are stored under */
    u32           cntl;  /* CP_RB_CNTL */
    u32           rcopy; /* CP_RB_RPTR_ADDR, set before the CP starts when the copy is on */
} cr;

static void
cr_at(cr *q, volatile void *cpu, u32 mc, u32 n)
{
    q->cpu   = (volatile u32 *) cpu;
    q->mc    = mc;
    q->n     = n;
    q->w     = 0;
    q->swap  = 0;
    q->cntl  = 0;
    q->rcopy = 0;
}

static void
cr_vram(rr *r, cr *q, u32 n)
{
    u32 off = rr_alloc(r, n * 4, 4096);
    cr_at(q, r->vram + off, rr_mc(r, off), n);
}

/* As Linux r100_cp_init: the CP off, the ring's registers, RPTR moved to 0 through RB_RPTR_WR_ENA, then CSQ_MODE. The
   ring is filled with type-2 packets first. cntl gives every field but RB_BUFSZ. With the read pointer copy on, its
   address goes in first, so no copy lands where an earlier case left CP_RB_RPTR_ADDR. */
static void
cr_start(rr *r, cr *q, u32 cntl, u32 mode)
{
    wr(r, CP_CSQ_CNTL, 0);
    r->cp_on = 0;
    for (u32 i = 0; i < q->n; i++)
        q->cpu[i] = swapd(RR_PKT2, q->swap);
    q->cntl = (log2u(q->n / 2) & 0x3f) | cntl;
    wr(r, CP_RB_CNTL, q->cntl | RB_RPTR_WR_ENA);
    wr(r, CP_RB_BASE, q->mc);
    wr(r, CP_RB_RPTR_WR, 0);
    wr(r, CP_RB_WPTR, 0);
    wr(r, CP_RB_CNTL, q->cntl);
    if (!(cntl & RB_NO_UPDATE))
        wr(r, CP_RB_RPTR_ADDR, q->rcopy);
    wr(r, CP_ME_CNTL, ME_MODE);
    wr(r, CP_CSQ_CNTL, CSQ_MODE(mode));
    q->w = 0;
}

/* The usual ring: no read pointer copy, Linux's RB_BLKSZ and MAX_FETCH, both streams bus master. */
static void
cr_plain(rr *r, cr *q)
{
    cr_start(r, q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE, 4);
}

static void
cr_put(cr *q, u32 v)
{
    q->cpu[q->w & (q->n - 1)] = swapd(v, q->swap);
    q->w++;
}

static void
cr_pkt0(cr *q, u32 reg, u32 v)
{
    cr_put(q, RR_PKT0(reg, 1));
    cr_put(q, v);
}

static void
cr_pkt3(cr *q, u32 op, u32 n, const u32 *body)
{
    cr_put(q, RR_PKT3(op, n));
    for (u32 i = 0; i < n; i++)
        cr_put(q, body[i]);
}

static void
cr_ib(cr *q, u32 mc, u32 n)
{
    cr_put(q, RR_PKT0(CP_IB_BASE, 2));
    cr_put(q, mc);
    cr_put(q, n);
}

static u32
cr_end(const cr *q)
{
    return q->w & (q->n - 1);
}

static void
cr_kick(rr *r, const cr *q)
{
    wr(r, CP_RB_WPTR, cr_end(q));
    (void) rd(r, CP_RB_WPTR);
}

static u32
rptr(rr *r)
{
    return rd(r, CP_RB_RPTR) & RB_PTR_MASK;
}

/* Kicks and waits until RPTR reaches the write pointer and the engines are idle. */
static int
cr_wait(rr *r, cr *q, u32 ms)
{
    u32 t0 = plat_ms();
    cr_kick(r, q);
    while (rptr(r) != cr_end(q))
        if (plat_ms() - t0 > ms) {
            rr_stuck(r, "own ring not read");
            return 0;
        }
    return rr_idle(r, ms);
}

/* ---- routes to memory: MC_FB_LOCATION narrowed to video memory, the PCI GART, the AGP window ---- */

#define GART_MC 0xe4000000u /* Catalyst 6.2's PCI GART window */
#define AGP_MC  0xd0000000u

/* MC_FB_LOCATION for video memory alone, from where POST put its start (Linux r100_mc_program's layout). */
static u32
fb_window(rr *r)
{
    u32 top = r->fb_mc + r->vram_size - 1;
    return (top & 0xffff0000u) | (r->fb_mc >> 16);
}

typedef struct route {
    u32          fb, agp_loc, agp_base, aic_cntl, aic_pt, aic_lo, aic_hi;
    volatile u8 *mem; /* the window's first byte as the CPU sees it */
    u32          mc;  /* its MC address */
} route;

static void
route_save(rr *r, route *g)
{
    g->fb       = rd(r, MC_FB_LOCATION);
    g->agp_loc  = rd(r, MC_AGP_LOCATION);
    g->agp_base = rd(r, AGP_BASE);
    g->aic_cntl = rd(r, AIC_CNTL);
    g->aic_pt   = rd(r, AIC_PT_BASE);
    g->aic_lo   = rd(r, AIC_LO_ADDR);
    g->aic_hi   = rd(r, AIC_HI_ADDR);
}

/* pages of system memory at GART_MC through the PCI GART, as Linux KMS enables it (r100_pci_gart_enable): a page table
   of bus addresses, DIS_OUT_OF_PCI_GART_ACCESS, LO, HI, PT_BASE, then PCIGART_TRANSLATE_EN. The CP must be off. */
static volatile u8 *
gart_on(rr *r, route *g, u32 pages)
{
    volatile u32 *pt = (volatile u32 *) rr_sys_alloc(r, 4096);
    g->mem           = rr_sys_alloc(r, pages * 4096);
    if (!pt || !g->mem || pages > 1024) {
        rr_skip(r, "no system memory for the PCI GART");
        return 0;
    }
    for (u32 i = 0; i < pages; i++)
        pt[i] = rr_sys_bus(r, g->mem + 4096 * i);
    rr_idle(r, 2000);
    route_save(r, g);
    wr(r, MC_FB_LOCATION, fb_window(r));
    wr(r, AIC_CNTL, g->aic_cntl | 2);
    wr(r, AIC_LO_ADDR, GART_MC);
    wr(r, AIC_HI_ADDR, GART_MC + (pages - 1) * 4096);
    wr(r, AIC_PT_BASE, rr_sys_bus(r, pt));
    wr(r, AIC_CNTL, g->aic_cntl | 3);
    g->mc = GART_MC;
    return g->mem;
}

/* One page of system memory through the 7200's AGP window: AGP_BASE (bits 21:0 hardwired 0, M6 RRG) at the 4 MB the
   page lies in, MC_AGP_LOCATION a 4 MB window at AGP_MC (Linux r100_mc_program). */
static volatile u8 *
agp_on(rr *r, route *g)
{
    g->mem = rr_sys_alloc(r, 4096);
    if (!g->mem) {
        rr_skip(r, "no system memory for the AGP window");
        return 0;
    }
    u32 bus = rr_sys_bus(r, g->mem);
    rr_idle(r, 2000);
    route_save(r, g);
    wr(r, MC_FB_LOCATION, fb_window(r));
    wr(r, AGP_BASE, bus & ~0x3fffffu);
    wr(r, MC_AGP_LOCATION, ((AGP_MC + 0x3fffffu) & 0xffff0000u) | (AGP_MC >> 16));
    g->mc = AGP_MC + (bus & 0x3fffffu);
    return g->mem;
}

/* Everything route_save kept, back (Linux r100_pci_gart_disable for the GART). The CP must be off. */
static void
route_off(rr *r, const route *g)
{
    rr_idle(r, 2000);
    wr(r, AIC_CNTL, (g->aic_cntl | 2) & ~1u);
    wr(r, AIC_PT_BASE, g->aic_pt);
    wr(r, AIC_LO_ADDR, g->aic_lo);
    wr(r, AIC_HI_ADDR, g->aic_hi);
    wr(r, AIC_CNTL, g->aic_cntl);
    wr(r, MC_AGP_LOCATION, g->agp_loc);
    wr(r, AGP_BASE, g->agp_base);
    wr(r, MC_FB_LOCATION, g->fb);
}

/* ---- the flip the stream waits for ---- */

/* The CRTC's offset as it is, for a flip that changes nothing on the screen. */
static u32
crtc_offset(rr *r)
{
    return rd(r, CRTC_OFFSET) & 0x07fffff8u;
}

/* Core ring: CRTC_OFFSET from the stream (a flip pending until vertical sync takes it), WAIT_UNTIL wait, tail
   writes of SCRATCH_REG5 (more than the command FIFO and the CSQ hold, when a case needs the queues full), then
   SCRATCH_REG2 = marker; kicked. 1 once the stream is seen held 2 ms after the kick (the marker not written), else
   0 after four tries (vertical sync came first each time). XP in-box Direct3D's flip (trace, T19.1). */
static int
hold(rr *r, u32 wait, u32 marker, u32 tail)
{
    for (int tries = 0; tries < 4; tries++) {
        wr(r, SCRATCH(2), 0);
        rr_cp_wait(r, 2000);
        rr_pkt0_one(r, CRTC_OFFSET, crtc_offset(r));
        rr_pkt0_one(r, WAIT_UNTIL, wait);
        for (u32 i = 0; i < tail; i++)
            rr_pkt0_one(r, SCRATCH(5), i);
        rr_pkt0_one(r, SCRATCH(2), marker);
        rr_cp_kick(r);
        spin_ms(2);
        if (rd(r, SCRATCH(2)) != marker)
            return 1;
    }
    return 0;
}

/* Waits up to 500 ms for the held stream's marker; 1 if it landed. */
static int
released(rr *r, u32 marker)
{
    return poll_eq(r, SCRATCH(2), marker, 500);
}

/* ---- engine work ---- */

static u32
pitch_offset(rr *r, const rr_surf *s)
{
    return ((s->pitch / 64) << 22) | (rr_mc(r, s->off) >> 10);
}

static u32
datatype(u32 bpp)
{
    return bpp == 1 ? 2 : bpp == 2 ? 4
                                   : 6; /* CI8, RGB565, ARGB8888 */
}

/* PAINT_MULTI (9Ah) over the whole of s reps times in colour: the GMC with DST_PITCH_OFFSET and the scissor, a solid
   brush, PATCOPY, the compare and write mask off (Linux 2.6.32 radeon_state.c's clear, with the scissor dwords). The
   body goes to b; its length. */
static u32
fill_body(rr *r, const rr_surf *s, u32 colour, u32 reps, u32 *b)
{
    u32 n  = 0;
    b[n++] = 0x02u | 0x08u | (13u << 4) | (datatype(s->bpp) << 8) | (3u << 12) | (0xf0u << 16) | 0x10000000u
        | 0x40000000u;
    b[n++] = pitch_offset(r, s);
    b[n++] = 0;
    b[n++] = (s->h << 16) | s->w;
    b[n++] = colour;
    for (u32 i = 0; i < reps; i++) {
        b[n++] = 0;
        b[n++] = (s->w << 16) | s->h;
    }
    return n;
}

static u32 work_buf[16384];

/* Core ring: a fill of s, reps times. */
static void
emit_fill(rr *r, const rr_surf *s, u32 colour, u32 reps)
{
    u32 n = fill_body(r, s, colour, reps, work_buf);
    rr_pkt3(r, 0x9a, n, work_buf);
}

/* Core ring: the 3D engine draws into s (RGB565) with no texture, depth or blend, as the chip reference's first
   triangle (ati-radeon-3d.md, Programming sequences); TCL_BYPASS where there is no TCL (Mesa, DDX). */
static void
emit_3d_target(rr *r, const rr_surf *s)
{
    rr_pkt0_one(r, RB3D_COLOROFFSET, rr_mc(r, s->off));
    rr_pkt0_one(r, RB3D_COLORPITCH, s->pitch / 2);
    rr_pkt0_one(r, RB3D_CNTL, 0x00001000u);
    rr_pkt0_one(r, RE_TOP_LEFT, 0);
    rr_pkt0_one(r, RE_WIDTH_HEIGHT, ((s->h - 1) << 16) | (s->w - 1));
    rr_pkt0_one(r, SE_CNTL, 0x2000aa3eu);
    rr_pkt0_one(r, SE_COORD_FMT, 3);
    rr_pkt0_one(r, PP_CNTL, 0);
    rr_pkt0_one(r, RB3D_PLANEMASK, 0xffffffffu);
    rr_pkt0_one(r, SE_CNTL_STATUS, r->tcl ? 0 : 0x100);
}

/* Core ring: 3D_DRAW_IMMD (29h) RECT_LIST rectangles over the whole of s, reps times, X Y Z RHW colour specular a
   vertex (VTX_FMT 80000049h), corners (0, 0), (0, h), (w, h) as the Linux DRM's depth clear lists them. */
static void
emit_3d_rects(rr *r, const rr_surf *s, u32 colour, u32 reps)
{
    u32 n = 0, xs[3] = { 0, 0, s->w }, ys[3] = { 0, s->h, s->h };
    work_buf[n++] = 0x80000049u;
    work_buf[n++] = 0x8u | 0x30u | 0x80u | 0x100u | ((3 * reps) << 16);
    for (u32 i = 0; i < reps; i++)
        for (u32 k = 0; k < 3; k++) {
            work_buf[n++] = fbits((int) xs[k]);
            work_buf[n++] = fbits((int) ys[k]);
            work_buf[n++] = fbits(0);
            work_buf[n++] = fbits(1);
            work_buf[n++] = colour;
            work_buf[n++] = 0xff000000u;
        }
    rr_pkt3(r, 0x29, n, work_buf);
}

/* ---- clocks (ati-radeon-bus.md, Clocks: Linux radeon_clocks.c) ---- */

/* A PLL's output in kHz: 2 x reference x feedback / reference divider (M_SPLL_REF_FB_DIV). */
static u32
pll_khz(rr *r, u32 fb_shift)
{
    u32 div = rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV), ref = div & 0xff;
    return ref ? 2u * REF_KHZ * ((div >> fb_shift) & 0xff) / ref : 0;
}

static u32
divided_khz(rr *r, u32 cntl, u32 fb_shift)
{
    u32 sel = rr_pll_rd(r, cntl) & 7, khz = pll_khz(r, fb_shift);
    return (sel >= 1 && sel <= 4) ? khz >> (sel - 1) : khz;
}

/* MCLK: the MPLL by MCLKA_SRC_SEL; SCLK: the SPLL by SCLK_SRC_SEL, code 7 the MPLL as MCLK has it (the model's
   reading of the 7200's 1FFF0007h). */
static u32
mclk_khz(rr *r)
{
    return divided_khz(r, PLL_MCLK_CNTL, 8);
}

static u32
sclk_khz(rr *r)
{
    if ((rr_pll_rd(r, PLL_SCLK_CNTL) & 7) == 7)
        return mclk_khz(r);
    return divided_khz(r, PLL_SCLK_CNTL, 16);
}

/* Core ring: the work emitted, then SCRATCH_REG3 = marker; kicked. The milliseconds until the marker lands, which the
   CP writes only once the engines are done with what came before (the CP hold). */
static u32
timed(rr *r, u32 marker)
{
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), marker);
    u32 t0 = plat_ms();
    rr_cp_kick(r);
    while (rd(r, SCRATCH(3)) != marker)
        if (plat_ms() - t0 > 10000)
            break;
    u32 ms = plat_ms() - t0;
    rr_cp_wait(r, 2000);
    return ms;
}

/* Whether got lies within a quarter of want, plus 3 ms for the clock's steps. */
static int
near(u32 got, u32 want)
{
    u32 slack = want / 4 + 3;
    return got + slack >= want && got <= want + slack;
}

/* ======== the ring buffer (M6 RRG pp. 2-126 to 2-128) ======== */

/* Sentinels in SCRATCH_REG0-5, so a case can tell which a stream wrote. */
static void
scratch_clear(rr *r)
{
    for (u32 i = 0; i < 6; i++)
        wr(r, SCRATCH(i), SENTINEL);
}

static void
ring_base(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-base", "M6 RRG p. 2-127: CP_RB_BASE [31:2], the MC address of ring dword 0"))
        return;
    u32 off = rr_alloc(r, 8192, 4096);
    rr_vfill32(r, off, 8192, RR_PKT2);
    /* decoys where a base aligned down to 64 or 16 bytes would start: each writes a scratch register and stops */
    vwr32(r, off, RR_PKT0(SCRATCH(4), 1));
    vwr32(r, off + 0x10, RR_PKT0(SCRATCH(3), 1));
    cr q;
    cr_at(&q, r->vram + off + 0x14, rr_mc(r, off) + 0x14, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    wr(r, CP_CSQ_CNTL, 0);
    wr(r, CP_RB_BASE, q.mc | 3);
    rr_check(r, "CP_RB_BASE reads [31:2]", q.mc, rd(r, CP_RB_BASE));
    wr(r, CP_CSQ_CNTL, CSQ_MODE(4));
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_wait(r, &q, 2000);
    rr_check(r, "packet at the base ran", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "decoy 4 bytes below untouched", SENTINEL, rd(r, SCRATCH(3)));
    rr_check(r, "decoy 20 bytes below untouched", SENTINEL, rd(r, SCRATCH(4)));
    core_restart(r);
}

/* CP_RB_RPTR_WR_ENA: the next WPTR write moves RPTR to CP_RB_RPTR_WR (Linux r100_cp_init). */
static void
move_rptr(rr *r, cr *q, u32 to)
{
    wr(r, CP_RB_CNTL, q->cntl | RB_RPTR_WR_ENA);
    wr(r, CP_RB_RPTR_WR, to);
    wr(r, CP_RB_WPTR, to);
    wr(r, CP_RB_CNTL, q->cntl);
    q->w = to;
}

static void
ring_wrap(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-wrap", "M6 RRG p. 2-126: N = 2^(RB_BUFSZ+1) dwords, dword i at BASE + 4(i mod N)"))
        return;
    u32 off = rr_alloc(r, 4096, 4096);
    rr_vfill32(r, off, 4096, RR_PKT2);
    cr q;
    cr_at(&q, r->vram + off, rr_mc(r, off), 16);
    /* dword 16, past the ring's end: a decoy a pointer that did not wrap would read */
    vwr32(r, off + 64, RR_PKT0(SCRATCH(5), 1));
    vwr32(r, off + 68, MK(0x99));
    scratch_clear(r);
    cr_plain(r, &q);
    rr_check(r, "RB_BUFSZ 3 reads back", 3, rd(r, CP_RB_CNTL) & 0x3f);
    move_rptr(r, &q, 14);
    rr_check(r, "RPTR at 14", 14, rptr(r));
    cr_put(&q, RR_PKT0(SCRATCH(2), 2)); /* dwords 14, 15, 0 */
    cr_put(&q, MK(1));
    cr_put(&q, MK(2));
    cr_pkt0(&q, SCRATCH(4), MK(3)); /* dwords 1, 2 */
    rr_check(r, "write pointer wraps to 3", 3, cr_end(&q));
    cr_wait(r, &q, 2000);
    rr_check(r, "RPTR wrapped to 3", 3, rptr(r));
    rr_check(r, "SCRATCH_REG2 from dword 15", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "SCRATCH_REG3 from dword 0 after the wrap", MK(2), rd(r, SCRATCH(3)));
    rr_check(r, "SCRATCH_REG4 from dwords 1-2", MK(3), rd(r, SCRATCH(4)));
    rr_check(r, "dword 16 not read", SENTINEL, rd(r, SCRATCH(5)));
    core_restart(r);
}

static void
ring_bufsz_max(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-bufsz-max", "M6 RRG p. 2-126: 23-bit pointers, RB_BUFSZ above 22 taken as 22"))
        return;
    u32 off  = rr_alloc(r, 4096, 4096);
    u32 base = rr_mc(r, off) + 8;
    /* the ring is 2^23 dwords (32 MB): dword i at base + 4i, video memory wrapping at its size (MC_FB_LOCATION) */
    u32 at[4], idx[4] = { 0x7ffffe, 0x7fffff, 0, 1 }, val[4] = { RR_PKT0(SCRATCH(2), 1), MK(1), RR_PKT0(SCRATCH(3), 1), MK(2) };
    for (u32 i = 0; i < 4; i++) {
        at[i] = (base - r->fb_mc + 4 * idx[i]) & (r->vram_size - 1);
        vwr32(r, at[i], val[i]);
    }
    scratch_clear(r);
    wr(r, CP_CSQ_CNTL, 0);
    r->cp_on = 0;
    u32 cntl = 0x3f | RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE;
    wr(r, CP_RB_CNTL, cntl | RB_RPTR_WR_ENA);
    wr(r, CP_RB_BASE, base);
    wr(r, CP_RB_RPTR_WR, 0x7ffffe);
    wr(r, CP_RB_WPTR, 0x7ffffe);
    wr(r, CP_RB_CNTL, cntl);
    rr_check(r, "RB_BUFSZ 3Fh kept", 0x3f, rd(r, CP_RB_CNTL) & 0x3f);
    wr(r, CP_ME_CNTL, ME_MODE);
    wr(r, CP_CSQ_CNTL, CSQ_MODE(4));
    rr_check(r, "RPTR at 7FFFFEh", 0x7ffffe, rptr(r));
    wr(r, CP_RB_WPTR, 2);
    poll_eq(r, CP_RB_RPTR, 2, 2000);
    rr_check(r, "RPTR wrapped from 7FFFFFh to 2", 2, rptr(r));
    rr_check(r, "SCRATCH_REG2 from dwords 7FFFFEh-7FFFFFh", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "SCRATCH_REG3 from dwords 0-1", MK(2), rd(r, SCRATCH(3)));
    for (u32 i = 0; i < 4; i++)
        vwr32(r, at[i], 0);
    core_restart(r);
}

static void
rb_cntl_mask(rr *r)
{
    if (!rr_case(r, "rreg-cp-rb-cntl-mask", "M6 RRG p. 2-126: CP_RB_CNTL fields; writable 880F3F3Fh"))
        return;
    rr_cp_stop(r);
    wr(r, CP_RB_CNTL, 0xffffffffu);
    rr_check(r, "all ones read back", 0x880f3f3fu, rd(r, CP_RB_CNTL));
    wr(r, CP_RB_CNTL, 0);
    rr_check(r, "zero reads back", 0, rd(r, CP_RB_CNTL));
    core_restart(r);
}

/* A ring in video memory and a dword for the read pointer copy; RB_BLKSZ given. */
static u32
copy_ring(rr *r, cr *q, u32 blksz, u32 extra)
{
    u32 copy = rr_alloc(r, 64, 64);
    cr_vram(r, q, 256);
    q->rcopy = rr_mc(r, copy);
    cr_start(r, q, RB_BLKSZ(blksz) | MAX_FETCH(1) | extra, 4);
    vwr32(r, copy, SENTINEL);
    return copy;
}

static void
rptr_copy_blksz(rr *r)
{
    if (!rr_case(r, "rreg-cp-rptr-copy-blksz",
                 "M6 RRG p. 2-126: the RPTR copy after every 2^RB_BLKSZ qwords read; R5xx guide (hint): and when the "
                 "ring empties"))
        return;
    cr  q;
    u32 copy = copy_ring(r, &q, 1, 0), seen = 0, got = 0;
    rr_note(r, "RB_BLKSZ 1: a copy every 4 dwords; the stream held at dword 5 by a flip, WPTR 8");
    for (int tries = 0; tries < 4 && !seen; tries++) {
        cr_start(r, &q, RB_BLKSZ(1) | MAX_FETCH(1), 4);
        vwr32(r, copy, SENTINEL);
        wr(r, SCRATCH(2), 0);
        cr_put(&q, RR_PKT2);
        cr_pkt0(&q, CRTC_OFFSET, crtc_offset(r));
        cr_pkt0(&q, WAIT_UNTIL, WAIT_CRTC_PFLIP);
        cr_pkt0(&q, SCRATCH(2), MK(1));
        cr_put(&q, RR_PKT2);
        cr_kick(r, &q);
        spin_ms(2);
        got = vrd32(r, copy);
        if (rd(r, SCRATCH(2)) != MK(1))
            seen = 1;
    }
    if (!seen)
        rr_skip(r, "the stream was never seen held");
    else {
        rr_note(r, "copy while held %x", got);
        rr_check(r, "copy while held is a whole number of blocks", 0, got & 3);
        rr_check(r, "copy while held is within the ring's dwords", 1, got <= 8);
    }
    poll_eq(r, SCRATCH(2), MK(1), 500);
    cr_wait(r, &q, 2000);
    /* a block bigger than the run: the RRG copies at block ends only, the R5xx hint also at the ring's emptying */
    cr_start(r, &q, RB_BLKSZ(20) | MAX_FETCH(1), 4);
    vwr32(r, copy, SENTINEL);
    for (u32 i = 0; i < 4; i++)
        cr_pkt0(&q, SCRATCH(3), MK(2));
    cr_wait(r, &q, 2000);
    spin_ms(1);
    rr_note(r, "RB_BLKSZ 20, 8 dwords run: the RRG leaves the copy (%x), the R5xx hint writes 8", SENTINEL);
    rr_info(r, "copy after a run shorter than a block", vrd32(r, copy));
    core_restart(r);
}

/* The MM_INDEX register (MMIO 0) as a probe of the dwords the CP reads: the type-0 header 00000000h writes it under
   every swap, and its value shows how the CP read the value dword (stored under the ring's swap). No type-2 filler
   follows: 80000000h read under a swap it was not stored for is a type-0 header. */
static void
mm_probe(cr *q, u32 v)
{
    cr_put(q, 0);
    cr_put(q, v);
}

static void
buf_swap(rr *r)
{
    if (!rr_case(r, "rreg-cp-buf-swap", "M6 RRG p. 2-126: BUF_SWAP [17:16] on ring dwords in system memory"))
        return;
    route g;
    cr    q;
    u32   mm = rd(r, MM_INDEX);
    rr_cp_stop(r);
    if (!gart_on(r, &g, 1)) {
        core_restart(r);
        return;
    }
    for (u32 m = 0; m < 4; m++) {
        char what[64];
        cr_at(&q, g.mem, g.mc, 1024);
        q.swap = m;
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE | BUF_SWAP(m), 4);
        mm_probe(&q, 0x00000044u);
        cr_wait(r, &q, 2000);
        rr_sprintf(what, sizeof(what), "swap %u: MM_INDEX from a value stored swapped", m);
        if (rr_check(r, what, 0x00000044u, rd(r, MM_INDEX))) {
            wr(r, SCRATCH(2), SENTINEL);
            cr_pkt0(&q, SCRATCH(2), MK(m));
            cr_wait(r, &q, 2000);
            rr_sprintf(what, sizeof(what), "swap %u: a swapped type-0 packet runs", m);
            rr_check(r, what, MK(m), rd(r, SCRATCH(2)));
        }
    }
    wr(r, CP_CSQ_CNTL, 0);
    wr(r, MM_INDEX, mm);
    route_off(r, &g);
    core_restart(r);
}

static void
buf_swap_vram(rr *r)
{
    if (!rr_case(r, "rreg-cp-buf-swap-vram", "M6 RRG p. 2-126: BUF_SWAP applies to system memory only; open"))
        return;
    cr  q;
    u32 mm = rd(r, MM_INDEX);
    cr_vram(r, &q, 256);
    cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE | BUF_SWAP(2), 4);
    mm_probe(&q, 0x00000044u);
    cr_wait(r, &q, 2000);
    u32 got = rd(r, MM_INDEX);
    rr_note(r, "the chip reference leaves open whether a ring in video memory is swapped: 44h unswapped, 44000000h "
               "swapped");
    rr_info(r, "MM_INDEX from a video memory ring under BUF_SWAP 2", got);
    wr(r, MM_INDEX, mm);
    core_restart(r);
}

static void
max_fetch(rr *r)
{
    if (!rr_case(r, "rreg-cp-max-fetch", "M6 RRG p. 2-126: MAX_FETCH [19:18], 16, 32 or 64 bytes; 3 reserved"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    for (u32 m = 0; m < 3; m++) {
        char what[64];
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(m) | RB_NO_UPDATE, 4);
        rr_sprintf(what, sizeof(what), "MAX_FETCH %u reads back", m);
        rr_check(r, what, m, (rd(r, CP_RB_CNTL) >> 18) & 3);
        wr(r, SCRATCH(2), SENTINEL);
        for (u32 i = 0; i < 20; i++)
            cr_pkt0(&q, SCRATCH(2), MK(0x100 * m + i));
        cr_wait(r, &q, 2000);
        rr_sprintf(what, sizeof(what), "a 40-dword run under MAX_FETCH %u", m);
        rr_check(r, what, MK(0x100 * m + 19), rd(r, SCRATCH(2)));
    }
    wr(r, CP_CSQ_CNTL, 0);
    wr(r, CP_RB_CNTL, q.cntl | MAX_FETCH(3));
    rr_note(r, "MAX_FETCH 3 is reserved: only its read-back is logged");
    rr_info(r, "MAX_FETCH 3 read back", (rd(r, CP_RB_CNTL) >> 18) & 3);
    core_restart(r);
}

static void
no_update(rr *r)
{
    if (!rr_case(r, "rreg-cp-no-update", "M6 RRG p. 2-126: RB_NO_UPDATE (27) leaves the RPTR copy unwritten"))
        return;
    cr  q;
    u32 copy = copy_ring(r, &q, 0, RB_NO_UPDATE);
    for (u32 i = 0; i < 4; i++)
        cr_pkt0(&q, SCRATCH(2), MK(i));
    cr_wait(r, &q, 2000);
    spin_ms(1);
    rr_check(r, "copy untouched under RB_NO_UPDATE", SENTINEL, vrd32(r, copy));
    wr(r, CP_CSQ_CNTL, 0);
    q.cntl &= ~RB_NO_UPDATE;
    wr(r, CP_RB_CNTL, q.cntl);
    wr(r, CP_CSQ_CNTL, CSQ_MODE(4));
    for (u32 i = 0; i < 4; i++)
        cr_pkt0(&q, SCRATCH(2), MK(i));
    cr_wait(r, &q, 2000);
    poll_mem(r, (volatile u32 *) (r->vram + copy), 16, 100);
    rr_check(r, "copy written once RB_NO_UPDATE is clear", 16, vrd32(r, copy));
    core_restart(r);
}

static void
rptr_wr(rr *r)
{
    if (!rr_case(r, "rreg-cp-rptr-wr",
                 "M6 RRG p. 2-127, Linux r100_cp_init: RB_RPTR_WR_ENA, a WPTR write loads RPTR from CP_RB_RPTR_WR"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    wr(r, CP_RB_RPTR_WR, 0xffffffffu);
    rr_check(r, "CP_RB_RPTR_WR keeps [22:0]", RB_PTR_MASK, rd(r, CP_RB_RPTR_WR));
    /* a decoy run from 0 that must be skipped */
    for (u32 i = 0; i < 8; i++)
        cr_pkt0(&q, SCRATCH(3), MK(0x99));
    q.w = 0x30;
    cr_pkt0(&q, SCRATCH(2), MK(1));
    wr(r, CP_RB_CNTL, q.cntl | RB_RPTR_WR_ENA);
    wr(r, CP_RB_RPTR_WR, 0x30);
    cr_wait(r, &q, 2000);
    rr_check(r, "RPTR ran from 30h", 0x32, rptr(r));
    rr_check(r, "packet at 30h ran", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "packets before 30h skipped", SENTINEL, rd(r, SCRATCH(3)));
    wr(r, CP_RB_CNTL, q.cntl);
    wr(r, CP_RB_RPTR_WR, 0x10);
    cr_pkt0(&q, SCRATCH(4), MK(2));
    cr_wait(r, &q, 2000);
    rr_check(r, "with RB_RPTR_WR_ENA clear the WPTR write leaves RPTR", 0x34, rptr(r));
    rr_check(r, "and the next packet runs", MK(2), rd(r, SCRATCH(4)));
    core_restart(r);
}

static void
rptr_copy(rr *r)
{
    if (!rr_case(r, "rreg-cp-rptr-copy", "M6 RRG p. 2-127: CP_RB_RPTR_ADDR [31:2], where the RPTR copy goes"))
        return;
    cr  q;
    u32 copy = copy_ring(r, &q, 0, 0);
    wr(r, CP_RB_RPTR_ADDR, rr_mc(r, copy) + 0x10);
    rr_check(r, "CP_RB_RPTR_ADDR reads back", rr_mc(r, copy) + 0x10, rd(r, CP_RB_RPTR_ADDR));
    vwr32(r, copy, SENTINEL);
    vwr32(r, copy + 0x10, SENTINEL);
    for (u32 i = 0; i < 5; i++)
        cr_pkt0(&q, SCRATCH(2), MK(i));
    cr_wait(r, &q, 2000);
    poll_mem(r, (volatile u32 *) (r->vram + copy + 0x10), 10, 100);
    rr_check(r, "video memory: the copy holds RPTR", 10, vrd32(r, copy + 0x10));
    rr_check(r, "video memory: the old address untouched", SENTINEL, vrd32(r, copy));
    wr(r, CP_CSQ_CNTL, 0);
    route g;
    if (gart_on(r, &g, 1)) {
        volatile u32 *sys = (volatile u32 *) g.mem;
        q.rcopy           = g.mc + 0x40;
        cr_start(r, &q, RB_BLKSZ(0) | MAX_FETCH(1), 4);
        sys[0x10] = SENTINEL;
        for (u32 i = 0; i < 3; i++)
            cr_pkt0(&q, SCRATCH(2), MK(i));
        cr_wait(r, &q, 2000);
        poll_mem(r, &sys[0x10], 6, 100);
        rr_check(r, "system memory through the PCI GART: the copy holds RPTR", 6, sys[0x10]);
        wr(r, CP_CSQ_CNTL, 0);
        route_off(r, &g);
    }
    core_restart(r);
}

static void
rptr_copy_swap(rr *r)
{
    if (!rr_case(r, "rreg-cp-rptr-copy-swap", "M6 RRG p. 2-127: RB_RPTR_SWAP [1:0], the copy's byte swap"))
        return;
    cr  q;
    u32 copy = copy_ring(r, &q, 0, 0);
    for (u32 m = 0; m < 4; m++) {
        char what[64];
        wr(r, CP_RB_RPTR_ADDR, rr_mc(r, copy) | m);
        for (u32 i = 0; i < 9; i++)
            cr_pkt0(&q, SCRATCH(2), MK(i));
        cr_wait(r, &q, 2000);
        u32 want = swapd(18 * (m + 1), m);
        poll_mem(r, (volatile u32 *) (r->vram + copy), want, 100);
        rr_sprintf(what, sizeof(what), "swap %u: copy of RPTR %x", m, 18 * (m + 1));
        rr_check(r, what, want, vrd32(r, copy));
    }
    core_restart(r);
}

static void
rptr_ro(rr *r)
{
    if (!rr_case(r, "rreg-cp-rptr", "M6 RRG p. 2-127: CP_RB_RPTR [22:0], read only, the next dword the CP reads"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    cr_plain(r, &q);
    wr(r, CP_RB_RPTR, 0x55);
    rr_check(r, "a CPU write leaves RPTR", 0, rptr(r));
    for (u32 i = 0; i < 3; i++)
        cr_pkt0(&q, SCRATCH(2), MK(i));
    cr_wait(r, &q, 2000);
    rr_check(r, "RPTR after six dwords", 6, rd(r, CP_RB_RPTR));
    core_restart(r);
}

static void
wptr(rr *r)
{
    if (!rr_case(r, "rreg-cp-wptr", "Linux radeon_ring.c: CP_RB_WPTR one past the last dword; dwords to WPTR-1 run"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_wait(r, &q, 2000);
    cr_pkt0(&q, SCRATCH(3), MK(2));
    spin_ms(1);
    rr_check(r, "CP_RB_WPTR reads 2", 2, rd(r, CP_RB_WPTR) & RB_PTR_MASK);
    rr_check(r, "RPTR stops at WPTR", 2, rptr(r));
    rr_check(r, "dwords 0-1 ran", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "dwords 2-3, at and past WPTR, did not", SENTINEL, rd(r, SCRATCH(3)));
    cr_wait(r, &q, 2000);
    rr_check(r, "they run at WPTR 4", MK(2), rd(r, SCRATCH(3)));
    core_restart(r);
}

static void
partial_packet(rr *r)
{
    if (!rr_case(r, "rreg-cp-partial-packet", "model: only whole packets run; one ending past WPTR waits"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    cr_put(&q, RR_PKT0(SCRATCH(2), 2));
    cr_put(&q, MK(1));
    wr(r, CP_RB_WPTR, 2);
    spin_ms(2);
    rr_check(r, "first register of a cut packet not written", SENTINEL, rd(r, SCRATCH(2)));
    rr_check(r, "second not written", SENTINEL, rd(r, SCRATCH(3)));
    rr_note(r, "RPTR while the packet is cut (the model holds it at the packet's start)");
    rr_info(r, "RPTR", rptr(r));
    cr_put(&q, MK(2));
    cr_wait(r, &q, 2000);
    rr_check(r, "whole at WPTR 3: first", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "whole at WPTR 3: second", MK(2), rd(r, SCRATCH(3)));
    core_restart(r);
}

static void
ring_full(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-full", "Linux radeon_ring.c: empty at RPTR = WPTR, so a writer keeps a dword free"))
        return;
    cr q;
    cr_vram(r, &q, 16);
    scratch_clear(r);
    cr_plain(r, &q);
    for (u32 i = 0; i < 7; i++)
        cr_pkt0(&q, SCRATCH(2), MK(i));
    cr_put(&q, RR_PKT2);
    cr_wait(r, &q, 2000);
    rr_check(r, "15 of 16 dwords: all run", MK(6), rd(r, SCRATCH(2)));
    rr_check(r, "RPTR 15", 15, rptr(r));
    for (u32 i = 0; i < 8; i++)
        cr_pkt0(&q, SCRATCH(3), MK(0x10 + i));
    cr_kick(r, &q);
    spin_ms(2);
    rr_check(r, "16 more dwords bring WPTR back to RPTR", 15, cr_end(&q));
    rr_check(r, "a full ring reads as empty: nothing runs", SENTINEL, rd(r, SCRATCH(3)));
    rr_check(r, "RPTR stays", 15, rptr(r));
    core_restart(r);
}

static void
wptr_delay(rr *r)
{
    if (!rr_case(r, "rreg-cp-wptr-delay",
                 "M6 RRG p. 2-128: CP_RB_WPTR_DELAY PRE_WRITE_TIMER [27:0], PRE_WRITE_LIMIT [31:28]"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    cr_plain(r, &q);
    wr(r, CP_RB_WPTR_DELAY, 0xffffffffu);
    rr_check(r, "both fields read back", 0xffffffffu, rd(r, CP_RB_WPTR_DELAY));
    /* a long timer and a limit of 15 writes: what one WPTR write then does is open */
    wr(r, CP_RB_WPTR_DELAY, 0xf0000000u | 0x00ffffffu);
    wr(r, SCRATCH(2), SENTINEL);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    u32 t0 = plat_ms();
    cr_kick(r, &q);
    poll_eq(r, SCRATCH(2), MK(1), 3000);
    rr_note(r, "the chip reference leaves the delay's effect open; timer FFFFFFh, limit 15");
    rr_info(r, "ms from a WPTR write to its packet", plat_ms() - t0);
    wr(r, CP_RB_WPTR_DELAY, 0);
    core_restart(r);
}

static void
run_triggers(rr *r)
{
    if (!rr_case(r, "rreg-cp-run-triggers", "model: the CP runs at a WPTR or CP_IB_BUFSZ write, or CSQ_MODE or ME_MODE"))
        return;
    cr  q;
    u32 ib = rr_alloc(r, 64, 64);
    vwr32(r, ib, RR_PKT0(SCRATCH(5), 1));
    vwr32(r, ib + 4, MK(5));
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    wr(r, CP_CSQ_CNTL, 0);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_kick(r, &q);
    spin_ms(1);
    rr_check(r, "CSQ_MODE 0: WPTR moved, nothing runs", SENTINEL, rd(r, SCRATCH(2)));
    wr(r, CP_CSQ_CNTL, CSQ_MODE(4));
    poll_eq(r, SCRATCH(2), MK(1), 100);
    rr_check(r, "CSQ_MODE 4 written: it runs", MK(1), rd(r, SCRATCH(2)));
    wr(r, CP_ME_CNTL, 0);
    cr_pkt0(&q, SCRATCH(3), MK(2));
    cr_kick(r, &q);
    spin_ms(1);
    rr_check(r, "ME_MODE 0: nothing runs", SENTINEL, rd(r, SCRATCH(3)));
    wr(r, CP_ME_CNTL, ME_MODE);
    poll_eq(r, SCRATCH(3), MK(2), 100);
    rr_check(r, "ME_MODE 1 written: it runs", MK(2), rd(r, SCRATCH(3)));
    cr_pkt0(&q, SCRATCH(4), MK(3));
    cr_wait(r, &q, 2000);
    rr_check(r, "a WPTR write runs the ring", MK(3), rd(r, SCRATCH(4)));
    wr(r, CP_IB_BASE, rr_mc(r, ib));
    wr(r, CP_IB_BUFSZ, 2);
    poll_eq(r, SCRATCH(5), MK(5), 100);
    rr_check(r, "a CPU write of CP_IB_BUFSZ runs the IB", MK(5), rd(r, SCRATCH(5)));
    core_restart(r);
}

/* ======== indirect buffers (M6 RRG p. 2-128) ======== */

/* An IB of n dwords in video memory; its MC address. */
static u32
ib_vram(rr *r, const u32 *dw, u32 n)
{
    u32 off = rr_alloc(r, n * 4, 64);
    for (u32 i = 0; i < n; i++)
        vwr32(r, off + 4 * i, dw[i]);
    return rr_mc(r, off);
}

static void
ib(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib",
                 "M6 RRG p. 2-128, Linux r100_ring_ib_execute: type-0 000101CEh writes CP_IB_BASE and CP_IB_BUFSZ; the IB "
                 "runs, then the ring"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 body[4] = { RR_PKT0(SCRATCH(2), 1), MK(1), RR_PKT0(SCRATCH(3), 1), MK(2) };
    u32 mc      = ib_vram(r, body, 4);
    rr_emit(r, 0x000101ceu);
    rr_emit(r, mc);
    rr_emit(r, 4);
    rr_pkt0_one(r, SCRATCH(4), MK(3));
    rr_cp_wait(r, 2000);
    rr_check(r, "IB packet 1", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "IB packet 2", MK(2), rd(r, SCRATCH(3)));
    rr_check(r, "the ring's packet after the IB", MK(3), rd(r, SCRATCH(4)));
    rr_check(r, "CP_IB_BASE reads the address", mc, rd(r, CP_IB_BASE));
    rr_check(r, "CP_IB_BUFSZ reads the length", 4, rd(r, CP_IB_BUFSZ));
}

static void
ib_swap(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib-swap", "M6 RRG p. 2-126: an IB is fetched under CP_RB_CNTL's BUF_SWAP"))
        return;
    route g;
    cr    q;
    u32   mm = rd(r, MM_INDEX);
    rr_cp_stop(r);
    if (!gart_on(r, &g, 2)) {
        core_restart(r);
        return;
    }
    volatile u32 *ibp = (volatile u32 *) (g.mem + 4096);
    for (u32 m = 1; m < 4; m++) {
        char what[64];
        cr_at(&q, g.mem, g.mc, 1024);
        q.swap = m;
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE | BUF_SWAP(m), 4);
        /* first the MM_INDEX probe as an IB: a header any swap reads alike */
        ibp[0] = 0;
        ibp[1] = swapd(0x48u + m, m);
        cr_ib(&q, g.mc + 4096, 2);
        cr_wait(r, &q, 2000);
        rr_sprintf(what, sizeof(what), "swap %u: MM_INDEX from the IB's swapped value", m);
        if (!rr_check(r, what, 0x48u + m, rd(r, MM_INDEX)))
            continue;
        scratch_clear(r);
        ibp[0] = swapd(RR_PKT0(SCRATCH(2), 1), m);
        ibp[1] = swapd(MK(m), m);
        ibp[2] = swapd(RR_PKT0(SCRATCH(3), 1), m);
        ibp[3] = swapd(MK(0x10 + m), m);
        cr_ib(&q, g.mc + 4096, 4);
        cr_pkt0(&q, SCRATCH(4), MK(0x20 + m));
        cr_wait(r, &q, 2000);
        rr_sprintf(what, sizeof(what), "swap %u: IB packet 1", m);
        rr_check(r, what, MK(m), rd(r, SCRATCH(2)));
        rr_sprintf(what, sizeof(what), "swap %u: IB packet 2", m);
        rr_check(r, what, MK(0x10 + m), rd(r, SCRATCH(3)));
        rr_sprintf(what, sizeof(what), "swap %u: the ring after the IB", m);
        rr_check(r, what, MK(0x20 + m), rd(r, SCRATCH(4)));
    }
    wr(r, CP_CSQ_CNTL, 0);
    wr(r, MM_INDEX, mm);
    route_off(r, &g);
    core_restart(r);
}

static void
ib_nested(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib-nested",
                 "M6 RRG (no CP_IB2_*), Linux r100d.h: one indirect level; an IB started inside an IB does not run"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 inner[2] = { RR_PKT0(SCRATCH(3), 1), MK(2) };
    u32 in_mc    = ib_vram(r, inner, 2);
    u32 outer[5] = { 0x000101ceu, in_mc, 2, RR_PKT0(SCRATCH(2), 1), MK(1) };
    u32 out_mc   = ib_vram(r, outer, 5);
    rr_emit(r, 0x000101ceu);
    rr_emit(r, out_mc);
    rr_emit(r, 5);
    rr_pkt0_one(r, SCRATCH(4), MK(3));
    rr_cp_wait(r, 2000);
    rr_check(r, "the IB inside the IB did not run", SENTINEL, rd(r, SCRATCH(3)));
    rr_check(r, "the outer IB went on", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "the ring went on", MK(3), rd(r, SCRATCH(4)));
}

static void
ib_bufsz_last(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib-bufsz-last",
                 "R5xx guide (hint): CP_IB_BUFSZ the last write of its packet; the IB's first packet runs next"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 body[2] = { RR_PKT0(SCRATCH(2), 1), MK(1) };
    u32 mc      = ib_vram(r, body, 2);
    rr_emit(r, 0x000101ceu);
    rr_emit(r, mc);
    rr_emit(r, 2);
    rr_pkt0_one(r, SCRATCH(2), MK(2));
    rr_cp_wait(r, 2000);
    rr_check(r, "the IB ran before the next ring packet", MK(2), rd(r, SCRATCH(2)));
    /* the two registers by two packets: BUFSZ is still its packet's last write */
    u32 body2[2] = { RR_PKT0(SCRATCH(3), 1), MK(3) };
    u32 mc2      = ib_vram(r, body2, 2);
    rr_pkt0_one(r, CP_IB_BASE, mc2);
    rr_pkt0_one(r, CP_IB_BUFSZ, 2);
    rr_pkt0_one(r, SCRATCH(3), MK(4));
    rr_cp_wait(r, 2000);
    rr_check(r, "CP_IB_BUFSZ by its own packet: the IB, then the ring", MK(4), rd(r, SCRATCH(3)));
    rr_check(r, "CP_IB_BUFSZ reads 2", 2, rd(r, CP_IB_BUFSZ));
}

/* ======== the command stream queue (M6 RRG pp. 2-129 to 2-134) ======== */

static void
csq_off(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-off", "M6 RRG p. 2-129: CSQ_MODE 0, both streams off"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    u32 body[2] = { RR_PKT0(SCRATCH(4), 1), MK(4) };
    u32 mc      = ib_vram(r, body, 2);
    cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE, 0);
    rr_check(r, "CP_CSQ_CNTL reads 0", 0, rd(r, CP_CSQ_CNTL));
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_kick(r, &q);
    wr(r, CP_IB_BASE, mc);
    wr(r, CP_IB_BUFSZ, 2);
    spin_ms(2);
    rr_check(r, "the ring did not run", SENTINEL, rd(r, SCRATCH(2)));
    rr_check(r, "RPTR stays 0", 0, rptr(r));
    rr_check(r, "an IB written by the CPU did not run", SENTINEL, rd(r, SCRATCH(4)));
    wr(r, CP_CSQ_CNTL, CSQ_MODE(4));
    poll_eq(r, SCRATCH(2), MK(1), 100);
    rr_check(r, "with CSQ_MODE 4 the ring runs", MK(1), rd(r, SCRATCH(2)));
    core_restart(r);
}

static void
csq_ring_modes(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-ring-modes", "M6 RRG p. 2-129, Linux r100.c: CSQ_MODE 2, 4, 6, 8 fetch the ring"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    for (u32 m = 2; m <= 8; m += 2) {
        char what[64];
        scratch_clear(r);
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE, m);
        rr_sprintf(what, sizeof(what), "mode %u reads back", m);
        rr_check_mask(r, what, 0xf0000000u, CSQ_MODE(m), rd(r, CP_CSQ_CNTL));
        cr_pkt0(&q, SCRATCH(2), MK(m));
        cr_wait(r, &q, 2000);
        rr_sprintf(what, sizeof(what), "mode %u runs the ring", m);
        rr_check(r, what, MK(m), rd(r, SCRATCH(2)));
    }
    core_restart(r);
}

static void
csq_ib_modes(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-ib-modes",
                 "M6 RRG p. 2-129: CSQ_MODE 3-8 fetch IBs as bus master, mode 2 the ring alone"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    for (u32 m = 2; m <= 8; m++) {
        char what[64];
        scratch_clear(r);
        u32 body[2] = { RR_PKT0(SCRATCH(3), 1), MK(m) };
        u32 mc      = ib_vram(r, body, 2);
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE, m);
        if (m & 1) {
            /* the primary stream is PIO: the IB by the CPU's writes (RRG: writing CP_IB_BUFSZ starts it) */
            wr(r, CP_IB_BASE, mc);
            wr(r, CP_IB_BUFSZ, 2);
            poll_eq(r, SCRATCH(3), MK(m), 100);
        } else {
            cr_ib(&q, mc, 2);
            cr_pkt0(&q, SCRATCH(2), MK(0x10 + m));
            cr_wait(r, &q, 2000);
            rr_sprintf(what, sizeof(what), "mode %u: the ring went on", m);
            rr_check(r, what, MK(0x10 + m), rd(r, SCRATCH(2)));
        }
        rr_sprintf(what, sizeof(what), "mode %u: the IB %s", m, m == 2 ? "did not run" : "ran");
        rr_check(r, what, m == 2 ? SENTINEL : MK(m), rd(r, SCRATCH(3)));
    }
    core_restart(r);
}

static void
csq_counts(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-counts",
                 "RV100 and M6 dumps: CP_CSQ_CNTL 40007F7Fh after mode 4 with the queues empty; ati-tests: 0 while "
                 "disabled"))
        return;
    rr_cp_stop(r);
    rr_check(r, "CSQ disabled", 0, rd(r, CP_CSQ_CNTL));
    core_restart(r);
    rr_cp_wait(r, 2000);
    rr_check(r, "mode 4, the queues empty", 0x40007f7fu, rd(r, CP_CSQ_CNTL));
}

static void
csq_stat(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-stat",
                 "M6 RRG p. 2-132: CP_CSQ_STAT RPTR and WPTR of each queue, 8 bits each"))
        return;
    if (!core_on(r))
        return;
    rr_cp_wait(r, 2000);
    u32 s = rd(r, CP_CSQ_STAT);
    rr_note(r, "idle %x", s);
    rr_check(r, "idle: primary RPTR = WPTR", s & 0xff, (s >> 8) & 0xff);
    rr_check(r, "idle: indirect RPTR = WPTR", (s >> 16) & 0xff, s >> 24);
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 300)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    s = rd(r, CP_CSQ_STAT);
    rr_note(r, "held, 600 dwords queued behind the wait: %x", s);
    rr_check(r, "held: the primary queue holds dwords (RPTR differs from WPTR)", 1, (s & 0xff) != ((s >> 8) & 0xff));
    released(r, MK(1));
}

static void
csq_mode_744(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-mode-744",
                 "Linux r100_cp_init: CP_CSQ_MODE 744h INDIRECT2_START [6:0], INDIRECT1_START [14:8]; 1050h, 4D4Dh"))
        return;
    rr_cp_stop(r);
    u32 old = rd(r, CP_CSQ_MODE);
    rr_note(r, "as found %x", old);
    wr(r, CP_CSQ_MODE, 0x1050);
    rr_check(r, "1050h reads back", 0x1050, rd(r, CP_CSQ_MODE));
    wr(r, CP_CSQ_MODE, 0x4d4d);
    rr_check(r, "4D4Dh reads back", 0x4d4d, rd(r, CP_CSQ_MODE));
    wr(r, CP_CSQ_MODE, 0xffffffffu);
    rr_note(r, "no source gives the register's other bits: all ones read back is logged");
    rr_info(r, "FFFFFFFFh read back", rd(r, CP_CSQ_MODE));
    wr(r, CP_CSQ_MODE, old);
    core_restart(r);
}

static void
csq_data(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-data",
                 "M6 RRG p. 2-131: CP_CSQ_ADDR [9:2] picks a CSQ entry, CP_CSQ_DATA reads it"))
        return;
    /* the CP reset, so the primary queue fills from entry 0 with ring dwords 0 on */
    rr_cp_stop(r);
    rr_engine_reset(r);
    core_restart(r);
    u32 want[8];
    for (u32 i = 0; i < 4; i++) {
        want[2 * i]     = RR_PKT0(SCRATCH(2 + i), 1);
        want[2 * i + 1] = MK(0x30 + i);
        rr_pkt0_one(r, SCRATCH(2 + i), MK(0x30 + i));
    }
    rr_cp_wait(r, 2000);
    /* No source gives the CSQ RAM's layout: the M6 RRG's CSQ_ADDR [9:2] reaches 256 entries, Linux's debugfs
       (r100_debugfs_cp_csq_fifo_show) reads 0-255 as the ring's, 256-512 and 640 up as the IBs', split by CP_CSQ_MODE
       (744h), which the RRG lacks. Which entry holds ring dword k is a guess: reported, not checked. */
    rr_note(r, "the CSQ RAM's layout is unknown: the entries are logged against the ring dwords");
    for (u32 k = 0; k < 8; k++) {
        char what[64];
        wr(r, CP_CSQ_ADDR, k << 2);
        rr_sprintf(what, sizeof(what), "entry %u (ring dword %u: %x)", k, k, want[k]);
        rr_info(r, what, rd(r, CP_CSQ_DATA));
    }
}

static void
cp_stat(rr *r)
{
    if (!rr_case(r, "rreg-cp-stat", "M6 RRG p. 2-134, Linux r100d.h: CP_STAT busy bits of the CP's units"))
        return;
    if (!core_on(r))
        return;
    rr_cp_wait(r, 2000);
    rr_check(r, "idle", 0, rd(r, CP_STAT));
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 300)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    u32 s = rd(r, CP_STAT);
    rr_note(r, "held with 600 dwords queued: %x", s);
    rr_check_mask(r, "held: CP_BUSY, CMDSTRM_BUSY", CP_BUSY_BITS, CP_BUSY_BITS, s);
    rr_check_mask(r, "held: CSQ_PRIMARY_BUSY, dwords in the queue", CSQ_PRIMARY_BUSY, CSQ_PRIMARY_BUSY, s);
    rr_note(r, "bit 29 is reserved in the RRG (Linux: VIDDMA_BUSY)");
    rr_info(r, "held: bit 29", (s >> 29) & 1);
    released(r, MK(1));
    rr_cp_wait(r, 2000);
    rr_check(r, "idle again", 0, rd(r, CP_STAT));
}

static void
cp_debug(rr *r)
{
    if (!rr_case(r, "rreg-cp-debug", "M6 RRG p. 2-134: CP_DEBUG [31:0] RW"))
        return;
    rr_cp_stop(r);
    u32 old = rd(r, CP_DEBUG);
    rr_note(r, "as found %x", old);
    wr(r, CP_DEBUG, 0x5a5a5a5au);
    rr_check(r, "5A5A5A5Ah reads back", 0x5a5a5a5au, rd(r, CP_DEBUG));
    wr(r, CP_DEBUG, old);
    rr_check(r, "the old value back", old, rd(r, CP_DEBUG));
    core_restart(r);
}

/* ======== the micro engine and its RAM (M6 RRG pp. 2-130 to 2-131) ======== */

static void
me_cntl(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-cntl",
                 "M6 RRG p. 2-130, ATI traces: CP_ME_CNTL ME_STATMUX [20:16], ME_MODE 30 RW; drivers write 401F0000h"))
        return;
    rr_cp_stop(r);
    rr_check_mask(r, "ME_MODE as rr_cp_start left it", 0xffff0000u, 0x40000000u, rd(r, CP_ME_CNTL));
    wr(r, CP_ME_CNTL, 0x401f0000u);
    rr_check_mask(r, "401F0000h reads back", 0xffff0000u, 0x401f0000u, rd(r, CP_ME_CNTL));
    wr(r, CP_ME_CNTL, 0x601f0000u);
    rr_check_mask(r, "ME_BUSY (29) is read only: idle reads 0", 0xffff0000u, 0x401f0000u, rd(r, CP_ME_CNTL));
    wr(r, CP_ME_CNTL, 0x40000000u);
    rr_check_mask(r, "40000000h reads back", 0xffff0000u, 0x40000000u, rd(r, CP_ME_CNTL));
    core_restart(r);
}

static void
me_stat(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-stat", "M6 RRG p. 2-130: ME_STAT [15:0] by ME_STATMUX, ME_BUSY (29)"))
        return;
    if (!core_on(r))
        return;
    rr_cp_wait(r, 2000);
    rr_check_mask(r, "idle: ME_BUSY clear", ME_BUSY, 0, rd(r, CP_ME_CNTL));
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 300)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    u32 c = rd(r, CP_ME_CNTL);
    rr_check_mask(r, "held mid-stream: ME_BUSY set", ME_BUSY, ME_BUSY, c);
    rr_note(r, "the RRG gives no ME_STAT table: the values under ME_STATMUX 0 and 1Fh are logged");
    rr_info(r, "held: ME_STAT, ME_STATMUX 0", c & 0xffff);
    wr(r, CP_ME_CNTL, 0x401f0000u);
    rr_info(r, "held: ME_STAT, ME_STATMUX 1Fh", rd(r, CP_ME_CNTL) & 0xffff);
    released(r, MK(1));
    wr(r, CP_ME_CNTL, ME_MODE);
}

/* The CP microcode images: R100_cp.bin (the -fw file, Catalyst 6.2's build) and ATI 4.13.7189's, taken from its
   Windows 98 boot trace (CP_ME_RAM_DATAH, DATAL after CP_ME_RAM_ADDR 0, the folded runs expanded); the job CD puts
   that one at UCODE_7189 when it has it. 256 big-endian (DATAH, DATAL) pairs each. */
#define UCODE_7189 "/tmp/rreg-ucode-7189.bin"

static u8 fw_r100[2048], fw_7189[2048];

static u32
be32p(const u8 *p)
{
    return ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
}

static int
fw_read(rr *r, const char *path, u8 *buf)
{
    if (path && plat_read_fw(path, buf, 2048) == 2048)
        return 1;
    rr_skip(r, path == r->fw ? "no CP microcode file" : "no 7189 microcode image on the job CD");
    return 0;
}

/* The CP off, then all 256 words from address 0 (Linux r100_cp_load_microcode). */
static void
me_load(rr *r, const u8 *fw)
{
    wr(r, CP_CSQ_CNTL, 0);
    r->cp_on = 0;
    wr(r, CP_ME_RAM_ADDR, 0);
    for (u32 i = 0; i < 256; i++) {
        wr(r, CP_ME_RAM_DATAH, be32p(fw + 8 * i));
        wr(r, CP_ME_RAM_DATAL, be32p(fw + 8 * i + 4));
    }
}

static void
me_write(rr *r, u32 k, u32 hi, u32 lo)
{
    wr(r, CP_ME_RAM_ADDR, k);
    wr(r, CP_ME_RAM_DATAH, hi);
    wr(r, CP_ME_RAM_DATAL, lo);
}

static void
me_ram_load(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-ram-load",
                 "M6 RRG p. 2-130, Linux r100_cp_load_microcode: CP_ME_RAM_ADDR 0, then 256 DATAH, DATAL pairs; the "
                 "address steps after DATAL"))
        return;
    if (!fw_read(r, r->fw, fw_r100))
        return;
    rr_cp_stop(r);
    wr(r, CP_ME_RAM_ADDR, 0);
    rr_check(r, "ADDR 0", 0, rd(r, CP_ME_RAM_ADDR) & 0xff);
    wr(r, CP_ME_RAM_DATAH, be32p(fw_r100));
    rr_check(r, "a DATAH write leaves the address", 0, rd(r, CP_ME_RAM_ADDR) & 0xff);
    wr(r, CP_ME_RAM_DATAL, be32p(fw_r100 + 4));
    rr_check(r, "a DATAL write steps it", 1, rd(r, CP_ME_RAM_ADDR) & 0xff);
    for (u32 i = 1; i < 256; i++) {
        wr(r, CP_ME_RAM_DATAH, be32p(fw_r100 + 8 * i));
        wr(r, CP_ME_RAM_DATAL, be32p(fw_r100 + 8 * i + 4));
    }
    rr_check(r, "after 256 words the 8-bit address is back at 0", 0, rd(r, CP_ME_RAM_ADDR) & 0xff);
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_pkt3(&q, 0x10, 1, (const u32[]) { 0 });
    cr_pkt0(&q, SCRATCH(3), MK(2));
    cr_wait(r, &q, 2000);
    rr_check(r, "the loaded engine runs type 0", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "and type 3", MK(2), rd(r, SCRATCH(3)));
    core_restart(r);
}

static void
me_ram_width(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-ram-width",
                 "M6 RRG p. 2-131: an ME RAM word is a 6-bit DATAH and a 32-bit DATAL (38 bits; R5xx guide: 40)"))
        return;
    if (!fw_read(r, r->fw, fw_r100))
        return;
    rr_cp_stop(r);
    me_write(r, 255, 0xffffffffu, 0xffffffffu);
    wr(r, CP_ME_RAM_RADDR, 255);
    rr_check(r, "DATAH keeps 6 bits", 0x3f, rd(r, CP_ME_RAM_DATAH));
    rr_check(r, "DATAL keeps 32 bits", 0xffffffffu, rd(r, CP_ME_RAM_DATAL));
    me_write(r, 255, be32p(fw_r100 + 8 * 255), be32p(fw_r100 + 8 * 255 + 4));
    core_restart(r);
}

static void
me_ram_read(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-ram-read",
                 "R5xx guide (hint): CP_ME_RAM_RADDR, then DATAH and DATAL; the read address steps after DATAL"))
        return;
    if (!fw_read(r, r->fw, fw_r100))
        return;
    rr_cp_stop(r);
    core_restart(r); /* R100_cp.bin loaded: entries 2 and 3 are (4, B4h) and (4, B8h) */
    rr_cp_stop(r);
    wr(r, CP_ME_RAM_RADDR, 2);
    for (u32 k = 2; k < 5; k++) {
        char what[48];
        rr_sprintf(what, sizeof(what), "entry %u DATAH", k);
        rr_check(r, what, be32p(fw_r100 + 8 * k), rd(r, CP_ME_RAM_DATAH));
        rr_sprintf(what, sizeof(what), "entry %u DATAL", k);
        rr_check(r, what, be32p(fw_r100 + 8 * k + 4), rd(r, CP_ME_RAM_DATAL));
    }
    core_restart(r);
}

/* SMALLTEXT (93h) on the case's ring: the drivers' boot-time 8x7 cross twice, 10 pixels apart, ascent 9 over the
   baseline at y 12, into an 8 bpp 64x16 surface, with one or two headers a glyph (ati-radeon-2d.md, SMALLTEXT
   string: Catalyst 6.2 and 7189 traces). Compared with the crosses drawn by the documented rule. */
static int
smalltext(rr *r, cr *q, u32 headers, const char *what)
{
    static const u8 rows[7] = { 0xc3, 0x66, 0x3c, 0x18, 0x3c, 0x66, 0xc3 };
    rr_surf         s       = rr_surface(r, 64, 16, 1, 64);
    u32             b[20], n = 0;
    rr_clear(r, &s, 0);
    b[n++] = 0x73cc12fau;
    b[n++] = pitch_offset(r, &s);
    b[n++] = 0;
    b[n++] = 0x00100040u;
    b[n++] = 0xffff00fcu;
    b[n++] = 0x000c000au;
    for (u32 g = 0; g < 2; g++) {
        u32 dx = g ? 10 : 1;
        b[n++] = 0x07080900u | dx;
        if (headers == 2)
            b[n++] = 0x07080009u | (dx << 8);
        b[n++] = 0x183c66c3u;
        b[n++] = 0x00c3663cu;
    }
    cr_pkt3(q, 0x93, n, b);
    cr_wait(r, q, 2000);
    rr_flush_idle(r);
    u32 *ref = rr_ref_buffer(64 * 16);
    for (u32 i = 0; i < 64 * 16; i++)
        ref[i] = 0;
    for (u32 g = 0; g < 2; g++)
        for (u32 y = 0; y < 7; y++)
            for (u32 x = 0; x < 8; x++)
                if ((rows[y] << x) & 0x80)
                    ref[(3 + y) * 64 + 11 + 10 * g + x] = 0xfc;
    return rr_compare(r, what, &s, ref, 0);
}

/* The microcode image loaded, a ring of the case's own started on it. */
static void
me_ring(rr *r, cr *q, const u8 *fw)
{
    me_load(r, fw);
    cr_vram(r, q, 256);
    cr_plain(r, q);
}

static void
microcode_images(rr *r)
{
    if (!rr_case(r, "rreg-cp-microcode-images",
                 "Catalyst 6.2 and 7189 traces (ati-radeon-cp.md, Microcode builds): R100_cp.bin, Catalyst 6.2's build, "
                 "reads one SMALLTEXT header a glyph; 7189's image two"))
        return;
    cr q;
    if (fw_read(r, r->fw, fw_r100)) {
        me_ring(r, &q, fw_r100);
        smalltext(r, &q, 1, "R100_cp.bin: one header a glyph");
    }
    if (fw_read(r, UCODE_7189, fw_7189)) {
        me_ring(r, &q, fw_7189);
        smalltext(r, &q, 2, "7189's image: two headers a glyph");
    }
    core_restart(r);
}

static void
ucode_build(rr *r)
{
    if (!rr_case(r, "rreg-cp-ucode-build",
                 "Catalyst 6.2 and 7189 traces (T30.5): the build is told by all 256 entries; an image of neither reads one "
                 "header, as the Rage 128 SDK documents"))
        return;
    cr q;
    if (fw_read(r, r->fw, fw_r100)) {
        me_ring(r, &q, fw_r100);
        wr(r, CP_CSQ_CNTL, 0);
        me_write(r, 255, 0, 1);
        cr_plain(r, &q);
        smalltext(r, &q, 1, "R100_cp.bin, entry 255 changed: one header");
    }
    if (fw_read(r, UCODE_7189, fw_7189)) {
        me_ring(r, &q, fw_7189);
        wr(r, CP_CSQ_CNTL, 0);
        me_write(r, 255, 0, 1);
        cr_plain(r, &q);
        smalltext(r, &q, 1, "7189's image, entry 255 changed: one header");
    }
    core_restart(r);
}

static void
ucode_rewrite(rr *r)
{
    if (!rr_case(r, "rreg-cp-ucode-rewrite", "model (7189 trace): the build follows what the ME RAM holds after each write"))
        return;
    if (!fw_read(r, UCODE_7189, fw_7189))
        return;
    cr q;
    me_ring(r, &q, fw_7189);
    smalltext(r, &q, 2, "7189's image: two headers");
    wr(r, CP_CSQ_CNTL, 0);
    me_write(r, 255, 0, 1);
    cr_plain(r, &q);
    smalltext(r, &q, 1, "entry 255 rewritten: one header");
    wr(r, CP_CSQ_CNTL, 0);
    me_write(r, 255, be32p(fw_7189 + 8 * 255), be32p(fw_7189 + 8 * 255 + 4));
    cr_plain(r, &q);
    smalltext(r, &q, 2, "entry 255 written back: two headers again");
    core_restart(r);
}

static void
soft_reset_keep(rr *r)
{
    if (!rr_case(r, "rreg-cp-soft-reset-keep",
                 "Linux radeon_cp.c (UMS engine reset 7Fh, then CP_START): ring registers, SCRATCH_* and the ME RAM "
                 "survive RBBM_SOFT_RESET"))
        return;
    if (!fw_read(r, r->fw, fw_r100))
        return;
    rr_cp_stop(r);
    u32 copy = rr_alloc(r, 64, 64);
    wr(r, CP_RB_RPTR_ADDR, rr_mc(r, copy));
    wr(r, SCRATCH_ADDR, rr_mc(r, copy + 32));
    wr(r, SCRATCH_UMSK, 0);
    for (u32 i = 0; i < 6; i++)
        wr(r, SCRATCH(i), MK(0x40 + i));
    u32 base = rd(r, CP_RB_BASE), cntl = rd(r, CP_RB_CNTL);
    wr(r, RBBM_SOFT_RESET, 0x7f);
    (void) rd(r, RBBM_SOFT_RESET);
    wr(r, RBBM_SOFT_RESET, 0);
    (void) rd(r, RBBM_SOFT_RESET);
    rr_check(r, "CP_RB_BASE", base, rd(r, CP_RB_BASE));
    rr_check(r, "CP_RB_CNTL", cntl, rd(r, CP_RB_CNTL));
    rr_check(r, "CP_RB_RPTR_ADDR", rr_mc(r, copy), rd(r, CP_RB_RPTR_ADDR));
    rr_check(r, "SCRATCH_ADDR", rr_mc(r, copy + 32), rd(r, SCRATCH_ADDR));
    for (u32 i = 0; i < 6; i++) {
        char what[32];
        rr_sprintf(what, sizeof(what), "SCRATCH_REG%u", i);
        rr_check(r, what, MK(0x40 + i), rd(r, SCRATCH(i)));
    }
    rr_note(r, "RPTR %x, WPTR %x after the reset", rd(r, CP_RB_RPTR), rd(r, CP_RB_WPTR));
    wr(r, CP_ME_RAM_RADDR, 0);
    int same = 1;
    for (u32 k = 0; k < 8; k++) {
        u32 hi = rd(r, CP_ME_RAM_DATAH), lo = rd(r, CP_ME_RAM_DATAL);
        same &= hi == be32p(fw_r100 + 8 * k) && lo == be32p(fw_r100 + 8 * k + 4);
    }
    rr_check(r, "ME RAM entries 0-7 kept", 1, same);
    core_restart(r);
}

/* ======== scratch registers and their copies (M6 RRG pp. 2-129 to 2-133) ======== */

static void
scratch(rr *r)
{
    if (!rr_case(r, "rreg-cp-scratch",
                 "M6 RRG pp. 2-132 to 2-133: SCRATCH_REG0-5 RW; REG6 and REG7 are the R5xx's (hint)"))
        return;
    wr(r, SCRATCH_UMSK, 0);
    for (u32 i = 0; i < 6; i++)
        wr(r, SCRATCH(i), 0xa5000000u | (0x111111u * i));
    wr(r, SCRATCH(6), 0x66666666u);
    wr(r, SCRATCH(7), 0x77777777u);
    for (u32 i = 0; i < 6; i++) {
        char what[48];
        rr_sprintf(what, sizeof(what), "SCRATCH_REG%u, REG6 and REG7 written after", i);
        rr_check(r, what, 0xa5000000u | (0x111111u * i), rd(r, SCRATCH(i)));
    }
    for (u32 i = 0; i < 6; i++)
        wr(r, SCRATCH(i), ~(0xa5000000u | (0x111111u * i)));
    for (u32 i = 0; i < 6; i++) {
        char what[32];
        rr_sprintf(what, sizeof(what), "SCRATCH_REG%u inverted", i);
        rr_check(r, what, ~(0xa5000000u | (0x111111u * i)), rd(r, SCRATCH(i)));
    }
}

/* Six copy slots and two past them, all SENTINEL. */
static void
slots_clear(volatile u32 *p)
{
    for (u32 i = 0; i < 8; i++)
        p[i] = SENTINEL;
}

/* SCRATCH_REG0-5 written from the core ring with MK(0x50 + n), copies to mc under umsk; checked in p. */
static void
scratch_copies(rr *r, volatile u32 *p, u32 mc, u32 umsk, const char *where)
{
    char what[64];
    slots_clear(p);
    wr(r, SCRATCH_ADDR, mc);
    wr(r, SCRATCH_UMSK, umsk);
    for (u32 n = 0; n < 6; n++)
        rr_pkt0_one(r, SCRATCH(n), MK(0x50 + n));
    rr_pkt0_one(r, SCRATCH(6), MK(0x56));
    rr_pkt0_one(r, SCRATCH(7), MK(0x57));
    rr_cp_wait(r, 2000);
    for (u32 n = 0; n < 8; n++) {
        int on = n < 6 && ((umsk >> n) & 1);
        poll_mem(r, &p[n], on ? MK(0x50 + n) : SENTINEL, on ? 100 : 0);
        rr_sprintf(what, sizeof(what), "%s, UMSK %x: slot %u %s", where, umsk, n, on ? "copied" : "untouched");
        rr_check(r, what, on ? MK(0x50 + n) : SENTINEL, p[n]);
    }
}

static void
scratch_copy(rr *r)
{
    if (!rr_case(r, "rreg-cp-scratch-copy",
                 "M6 RRG pp. 2-129 to 2-130: SCRATCH_UMSK [5:0]; SCRATCH_ADDR [31:5]; REGn copied to ADDR + 4n"))
        return;
    if (!core_on(r))
        return;
    wr(r, SCRATCH_UMSK, 0xff);
    rr_check(r, "UMSK FFh reads 3Fh", 0x3f, rd(r, SCRATCH_UMSK));
    u32 off = rr_alloc(r, 64, 64);
    wr(r, SCRATCH_ADDR, rr_mc(r, off) | 0x1f);
    rr_check(r, "SCRATCH_ADDR keeps [31:5]", rr_mc(r, off), rd(r, SCRATCH_ADDR));
    scratch_copies(r, (volatile u32 *) (r->vram + off), rr_mc(r, off), 0x3f, "video memory");
    scratch_copies(r, (volatile u32 *) (r->vram + off), rr_mc(r, off), 0x15, "video memory");
    rr_cp_stop(r);
    route g;
    if (gart_on(r, &g, 1)) {
        core_restart(r);
        scratch_copies(r, (volatile u32 *) g.mem, g.mc, 0x3f, "PCI GART");
        scratch_copies(r, (volatile u32 *) g.mem, g.mc, 0x2a, "PCI GART");
        rr_cp_stop(r);
        route_off(r, &g);
    }
    wr(r, SCRATCH_UMSK, 0);
    core_restart(r);
}

static void
scratch_swap(rr *r)
{
    if (!rr_case(r, "rreg-cp-scratch-swap",
                 "Linux r100d.h, M6 RRG p. 2-129: SCRATCH_SWAP [17:16] swaps the copies as BUF_SWAP"))
        return;
    if (!core_on(r))
        return;
    u32           off = rr_alloc(r, 64, 64);
    volatile u32 *p   = (volatile u32 *) (r->vram + off);
    wr(r, SCRATCH_ADDR, rr_mc(r, off));
    for (u32 m = 0; m < 4; m++) {
        char what[48];
        wr(r, SCRATCH_UMSK, (m << 16) | 1);
        rr_sprintf(what, sizeof(what), "UMSK %x reads back", (m << 16) | 1);
        rr_check(r, what, (m << 16) | 1, rd(r, SCRATCH_UMSK));
        p[0] = SENTINEL;
        rr_pkt0_one(r, SCRATCH(0), 0x11223344u);
        rr_cp_wait(r, 2000);
        poll_mem(r, p, swapd(0x11223344u, m), 100);
        rr_sprintf(what, sizeof(what), "swap %u: the copy", m);
        rr_check(r, what, swapd(0x11223344u, m), p[0]);
        rr_check(r, "the register itself unswapped", 0x11223344u, rd(r, SCRATCH(0)));
    }
    wr(r, SCRATCH_UMSK, 0);
}

static void
scratch_cpu_copy(rr *r)
{
    if (!rr_case(r, "rreg-cp-scratch-cpu-copy",
                 "Linux radeon_cp.c radeon_test_writeback: a CPU write of SCRATCH_REG1 is copied to SCRATCH_ADDR + 4"))
        return;
    u32           off = rr_alloc(r, 64, 64);
    volatile u32 *p   = (volatile u32 *) (r->vram + off);
    slots_clear(p);
    wr(r, SCRATCH_ADDR, rr_mc(r, off));
    wr(r, SCRATCH_UMSK, 0x3f);
    wr(r, SCRATCH(1), 0xdeadbeefu);
    poll_mem(r, &p[1], 0xdeadbeefu, 100);
    rr_check(r, "video memory: the copy", 0xdeadbeefu, p[1]);
    rr_check(r, "video memory: slot 0 untouched", SENTINEL, p[0]);
    int   on = r->cp_on;
    route g;
    rr_cp_stop(r);
    if (gart_on(r, &g, 1)) {
        volatile u32 *s = (volatile u32 *) g.mem;
        slots_clear(s);
        wr(r, SCRATCH_ADDR, g.mc);
        wr(r, SCRATCH(1), 0xdeadbeefu);
        poll_mem(r, &s[1], 0xdeadbeefu, 100);
        rr_check(r, "PCI GART: the copy", 0xdeadbeefu, s[1]);
        route_off(r, &g);
    }
    wr(r, SCRATCH_UMSK, 0);
    if (on)
        core_restart(r);
}

/* ======== the register backbone manager (M6 RRG pp. 2-77 to 2-82) ======== */

static void
rbbm_cntl(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-cntl",
                 "M6 RRG p. 2-77, ati-radeon-bus.md (BIOS ASIC_INIT): RBBM_CNTL at ECh and E44h; the BIOS writes 4443h "
                 "(7000), 4442h (7200)"))
        return;
    rr_cp_stop(r);
    u32 old = rd(r, RBBM_CNTL), want = r->tcl ? 0x4442u : 0x4443u;
    rr_check(r, "as the BIOS left it", want, old);
    rr_check(r, "E44h reads the same", old, rd(r, RBBM_CNTL_2));
    wr(r, RBBM_CNTL_2, 0x4441u);
    rr_check(r, "a write at E44h reads at ECh", 0x4441u, rd(r, RBBM_CNTL));
    wr(r, RBBM_CNTL, 0xffffffffu);
    rr_check(r, "all ones: the RRG's fields only (FFE2777Fh)", 0xffe2777fu, rd(r, RBBM_CNTL));
    wr(r, RBBM_CNTL, old);
    rr_check(r, "the old value back", old, rd(r, RBBM_CNTL));
    core_restart(r);
}

static void
rbbm_idle(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-idle",
                 "M6 RRG pp. 2-79 to 2-80, RV100 and M6 dumps: RBBM_STATUS 140h when idle, at E40h and 1740h"))
        return;
    rr_cp_stop(r);
    rr_idle(r, 2000);
    rr_check(r, "E40h", 0x140, rd(r, RBBM_STATUS));
    rr_check(r, "1740h", 0x140, rd(r, RBBM_STATUS_2));
    core_restart(r);
}

static void
rbbm_rq_bits(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-rq-bits",
                 "M6 RRG p. 2-79, RV100 and M6 dumps: RBBM_STATUS [14:8] request bits; idle only HIRQ_ON_RBB"))
        return;
    rr_cp_stop(r);
    rr_idle(r, 2000);
    rr_check_mask(r, "idle: [14:8] = HIRQ_ON_RBB", RQ_BITS, 0x100, rd(r, RBBM_STATUS));
    core_restart(r);
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 300)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    rr_note(r, "the RRG does not say which request bits a held stream shows");
    rr_info(r, "held: [14:8]", (rd(r, RBBM_STATUS) & RQ_BITS) >> 8);
    released(r, MK(1));
}

static void
rbbm_stream_busy(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-stream-busy",
                 "M6 RRG p. 2-80: GUI_ACTIVE (31) and CP_CMDSTRM_BUSY (16) while the stream has packets or is held"))
        return;
    if (!core_on(r))
        return;
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 0)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    rr_check_mask(r, "held: GUI_ACTIVE, CP_CMDSTRM_BUSY", 0x80010000u, 0x80010000u, rd(r, RBBM_STATUS));
    released(r, MK(1));
    rr_cp_wait(r, 2000);
    rr_cp_stop(r);
    rr_check_mask(r, "released, CP off: both clear", 0x80010000u, 0, rd(r, RBBM_STATUS));
    core_restart(r);
}

static void
rbbm_ev_busy(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-ev-busy", "M6 RRG p. 2-80: ENG_EV_BUSY (15) while a WAIT_UNTIL is pending"))
        return;
    if (!core_on(r))
        return;
    rr_cp_wait(r, 2000);
    rr_check_mask(r, "no wait pending: clear", ENG_EV_BUSY, 0, rd(r, RBBM_STATUS));
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 0)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    rr_check_mask(r, "a WAIT_UNTIL pending: set", ENG_EV_BUSY, ENG_EV_BUSY, rd(r, RBBM_STATUS));
    released(r, MK(1));
}

/* A 2D fill of about 30 ms on the engine timeline: the 2 MB surface reps times over (B / (W x MCLK)). */
static u32
fill_reps(rr *r, const rr_surf *s, u32 ms)
{
    u32 w      = r->tcl ? 32 : 16;
    u32 per_ms = mclk_khz(r) * w; /* bytes a millisecond */
    u32 reps   = per_ms / (s->pitch * s->h / 1000) * ms / 1000;
    return reps < 1 ? 1 : reps > 4000 ? 4000
                                      : reps;
}

static void
rbbm_engine_bits(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-engine-bits",
                 "M6 RRG p. 2-80, model timing: E2 and RB2D (00060000h) busy under a 2D fill, SE to PB and RB3D "
                 "(01F80000h) under a 3D draw"))
        return;
    if (!core_on(r))
        return;
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00102030u, fill_reps(r, &s, 30));
    rr_cp_kick(r);
    u32 st = rd(r, RBBM_STATUS);
    rr_note(r, "under the 2D fill %x", st);
    rr_check_mask(r, "2D: GUI_ACTIVE", GUI_ACTIVE, GUI_ACTIVE, st);
    rr_check_mask(r, "2D: E2_BUSY, RB2D_BUSY", BUSY_2D, BUSY_2D, st);
    rr_cp_wait(r, 2000);
    rr_surf t = rr_surface(r, 1024, 512, 2, 64);
    emit_3d_target(r, &t);
    rr_cp_wait(r, 2000);
    emit_3d_rects(r, &t, 0xff102030u, 20);
    rr_cp_kick(r);
    st = rd(r, RBBM_STATUS);
    rr_note(r, "under the 3D draw %x", st);
    rr_check_mask(r, "3D: GUI_ACTIVE", GUI_ACTIVE, GUI_ACTIVE, st);
    rr_check_mask(r, "3D: RB3D, SE, RE, TAM, TDM, PB busy", BUSY_3D, BUSY_3D, st);
    rr_flush_idle(r);
    rr_check_mask(r, "idle: none", BUSY_2D | BUSY_3D | GUI_ACTIVE, 0, rd(r, RBBM_STATUS));
}

static void
rbbm_linux_bits(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-linux-bits",
                 "Linux r100d.h, RV100 and M6 dumps: TIM_BUSY, GA_BUSY, CBA2D_BUSY [27:25] clear when idle"))
        return;
    if (!core_on(r))
        return;
    rr_flush_idle(r);
    rr_check_mask(r, "idle: [27:25] clear", LINUX_BITS, 0, rd(r, RBBM_STATUS));
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00405060u, fill_reps(r, &s, 30));
    rr_cp_kick(r);
    rr_note(r, "no source says which of [27:25] a 2D fill sets");
    rr_info(r, "under a 2D fill: [27:25]", (rd(r, RBBM_STATUS) & LINUX_BITS) >> 25);
    rr_flush_idle(r);
}

static void
rbbm_cp_idle(rr *r)
{
    if (!rr_case(r, "rreg-cp-rbbm-cp-idle",
                 "RV100 dump under DRI: RBBM_STATUS 80010140h with the CP on and the ring empty"))
        return;
    if (!core_on(r))
        return;
    rr_flush_idle(r);
    rr_cp_wait(r, 2000);
    /* The dumps conflict (ati-radeon-cp.md): an RV100 under DRI read 80010140h with the CP on and the ring empty, an M6
       under KMS 140h. No source says which bits 31 and 16 report then: reported, not checked. */
    rr_note(r, "the dumps conflict: RV100 under DRI 80010140h, M6 under KMS 140h");
    rr_info(r, "CP on, ring empty, engines idle (RV100 DRI 80010140h, M6 KMS 140h)", rd(r, RBBM_STATUS));
}

static void
cmdfifo_debug(rr *r)
{
    if (!rr_case(r, "rreg-cp-cmdfifo-debug",
                 "M6 RRG pp. 2-81 to 2-82: RBBM_CMDFIFO_STAT [5:0] RPTR, [13:8] WPTR; _ADDR picks an entry, _DATAL its "
                 "data, _DATAH [11:0] its address and byte enables"))
        return;
    rr_cp_stop(r);
    rr_idle(r, 2000);
    u32 s0 = rd(r, RBBM_CMDFIFO_STAT);
    for (u32 i = 0; i < 3; i++)
        wr(r, SCRATCH(2 + i), MK(0x60 + i));
    (void) rd(r, SCRATCH(4));
    u32 s1 = rd(r, RBBM_CMDFIFO_STAT);
    rr_note(r, "STAT before %x, after three writes %x", s0, s1);
    /* No source settles the debug view: the M6 RRG gives _DATAL and _DATAH, Linux's debugfs
       (r100_debugfs_rbbm_info_show) reads an entry's address with _ADDR bit 8 set and its data without, both at E74h;
       no driver writes these. Which writes take an entry, and what _DATAL shows, are reported, not checked. */
    rr_info(r, "WPTR moved by (three writes)", ((s1 >> 8) - (s0 >> 8)) & 0x3f);
    rr_check(r, "the FIFO drained: RPTR = WPTR", (s1 >> 8) & 0x3f, s1 & 0x3f);
    wr(r, RBBM_CMDFIFO_ADDR, ((s1 >> 8) - 1) & 0x3f);
    rr_info(r, "the last entry's DATAL (written 43500062h)", rd(r, RBBM_CMDFIFO_DATAL));
    rr_note(r, "the RRG gives no DATAH layout beyond [11:0]: logged");
    rr_info(r, "the last entry's DATAH", rd(r, RBBM_CMDFIFO_DATAH));
    core_restart(r);
}

/* ======== WAIT_UNTIL, ISYNC_CNTL and the flushes (M6 RRG pp. 2-80 to 2-84) ======== */

static void
wait_until(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-until", "M6 RRG p. 2-82: a WAIT_UNTIL from the stream holds every later packet"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 body[2] = { RR_PKT0(SCRATCH(4), 1), MK(4) };
    u32 mc      = ib_vram(r, body, 2);
    for (int tries = 0; tries < 4; tries++) {
        rr_cp_wait(r, 2000);
        scratch_clear(r);
        wr(r, SCRATCH(2), 0);
        rr_pkt0_one(r, CRTC_OFFSET, crtc_offset(r));
        rr_pkt0_one(r, WAIT_UNTIL, WAIT_CRTC_PFLIP);
        u32 at = r->wptr;
        rr_pkt0_one(r, SCRATCH(2), MK(1));
        rr_emit(r, 0x000101ceu);
        rr_emit(r, mc);
        rr_emit(r, 2);
        for (u32 i = 0; i < 100; i++)
            rr_pkt0_one(r, SCRATCH(3), MK(0x100 + i));
        rr_cp_kick(r);
        spin_ms(2);
        if (rd(r, SCRATCH(2)) == MK(1))
            continue;
        rr_check(r, "held: the next packet waits", 0, rd(r, SCRATCH(2)));
        rr_check(r, "held: the IB after it waits", SENTINEL, rd(r, SCRATCH(4)));
        rr_check(r, "held: the 100 packets after it wait", SENTINEL, rd(r, SCRATCH(3)));
        rr_note(r, "RPTR %x while held (the packet after the wait at %x)", rd(r, CP_RB_RPTR), at);
        released(r, MK(1));
        rr_cp_wait(r, 2000);
        rr_check(r, "released: the IB ran", MK(4), rd(r, SCRATCH(4)));
        rr_check(r, "released: the last packet ran", MK(0x100 + 99), rd(r, SCRATCH(3)));
        return;
    }
    rr_skip(r, "the stream was never seen held");
}

static void
wait_pflip(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-pflip",
                 "M6 RRG p. 2-82, XP in-box trace (T19.1): WAIT_CRTC_PFLIP holds until vertical sync takes a written "
                 "CRTC_OFFSET; passes at once with none pending"))
        return;
    if (!core_on(r))
        return;
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 0)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    rr_check_mask(r, "held: CRTC_OFFSET GUI_TRIG_OFFSET pending", 0x40000000u, 0x40000000u, rd(r, CRTC_OFFSET));
    rr_check(r, "released at vertical sync", 1, released(r, MK(1)));
    rr_check_mask(r, "the offset taken", 0x40000000u, 0, rd(r, CRTC_OFFSET));
    rr_cp_wait(r, 2000);
    wr(r, SCRATCH(2), 0);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_CRTC_PFLIP);
    rr_pkt0_one(r, SCRATCH(2), MK(2));
    rr_cp_kick(r);
    poll_eq(r, SCRATCH(2), MK(2), 1);
    rr_check(r, "no flip pending: passes at once", MK(2), rd(r, SCRATCH(2)));
}

static void
wait_both_pflip(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-both-pflip", "M6 RRG p. 2-83: WAIT_BOTH_CRTC_PFLIP (30) waits for CRTC1's flip"))
        return;
    if (!core_on(r))
        return;
    if (!hold(r, WAIT_BOTH_CRTC_PFLIP, MK(1), 0)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    rr_check(r, "held, then released at vertical sync", 1, released(r, MK(1)));
}

/* A GUI DMA table of one descriptor at tab (CPU p, MC mc): bytes from src to dst, the end of the list, no interrupt
   (M6 RRG p. 2-135). */
static void
dma_table(volatile u32 *p, u32 src, u32 dst, u32 bytes)
{
    p[0] = src;
    p[1] = dst;
    p[2] = bytes | DMA_EOL | DMA_INTDIS;
    p[3] = 0;
}

static void
wait_dma(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-dma",
                 "M6 RRG p. 2-82: WAIT_DMA_GUI_IDLE (9), WAIT_DMA_VID_IDLE (8): the stream waits for the channel"))
        return;
    if (!core_on(r))
        return;
    u32 tab = rr_alloc(r, 16, 16), src = rr_alloc(r, 4096, 64), dst = rr_alloc(r, 4096, 64);
    for (u32 i = 0; i < 1024; i++) {
        vwr32(r, src + 4 * i, 0x0d000000u + i);
        vwr32(r, dst + 4 * i, 0);
    }
    dma_table((volatile u32 *) (r->vram + tab), rr_mc(r, src), rr_mc(r, dst), 4096);
    wr(r, SCRATCH(2), 0);
    rr_pkt0_one(r, DMA_GUI_TABLE_ADDR, rr_mc(r, tab));
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_DMA_GUI_IDLE);
    rr_pkt0_one(r, SCRATCH(2), MK(1));
    rr_cp_kick(r);
    poll_eq(r, SCRATCH(2), MK(1), 500);
    u32 last = vrd32(r, dst + 4092);
    rr_check(r, "the fence behind WAIT_DMA_GUI_IDLE", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "when it lands the copy is done", 0x0d000000u + 1023, last);
    rr_check_mask(r, "DMA_GUI_STATUS ACTIVE clear", 0x00200000u, 0, rd(r, DMA_GUI_STATUS));
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_DMA_VID_IDLE);
    rr_pkt0_one(r, SCRATCH(2), MK(2));
    rr_cp_kick(r);
    poll_eq(r, SCRATCH(2), MK(2), 500);
    rr_check(r, "the video channel idle: passes", MK(2), rd(r, SCRATCH(2)));
}

static void
wait_idleclean(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-idleclean",
                 "M6 RRG p. 2-83, Linux and ATI fences: WAIT_2D/3D_IDLECLEAN, HOST_IDLECLEAN; the fence after them sees "
                 "the engines done"))
        return;
    if (!core_on(r))
        return;
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00a0b0c0u, fill_reps(r, &s, 20));
    rr_pkt0_one(r, RB2D_DSTCACHE_CTLSTAT, 0xf);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_2D_IDLECLEAN);
    u32 st = 0, px = 0;
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_kick(r);
    if (poll_eq(r, SCRATCH(3), MK(1), 2000)) {
        st = rd(r, RBBM_STATUS);
        px = vrd32(r, s.off + s.pitch * (s.h - 1) + 4 * (s.w - 1));
    }
    rr_check(r, "2D: the fence lands", MK(1), rd(r, SCRATCH(3)));
    rr_check_mask(r, "2D: then E2 and RB2D idle", BUSY_2D, 0, st);
    rr_check(r, "2D: then the last pixel is filled", 0x00a0b0c0u, px);
    rr_cp_wait(r, 2000);
    rr_surf t = rr_surface(r, 1024, 512, 2, 64);
    emit_3d_target(r, &t);
    emit_3d_rects(r, &t, 0xffff0000u, 10);
    rr_pkt0_one(r, RB3D_DSTCACHE_CTLSTAT, 0xf);
    rr_pkt0_one(r, WAIT_UNTIL, 0x00020000u | 0x00040000u);
    rr_pkt0_one(r, SCRATCH(3), MK(2));
    rr_cp_kick(r);
    st = px = 0;
    if (poll_eq(r, SCRATCH(3), MK(2), 2000)) {
        st = rd(r, RBBM_STATUS);
        px = vrd16(r, t.off + t.pitch * (t.h - 1) + 2 * (t.w - 1));
    }
    rr_check(r, "3D: the fence lands", MK(2), rd(r, SCRATCH(3)));
    rr_check_mask(r, "3D: then the 3D blocks idle", BUSY_3D, 0, st);
    rr_check(r, "3D: then the last pixel is drawn", 0xf800, px);
    rr_cp_wait(r, 2000);
    rr_pkt0_one(r, WAIT_UNTIL, 0x0007c000u);
    rr_pkt0_one(r, SCRATCH(3), MK(3));
    rr_cp_wait(r, 2000);
    rr_check(r, "all five idle bits with the engines idle: passes", MK(3), rd(r, SCRATCH(3)));
}

static void
wait_readback(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-readback",
                 "RV100 and M6 dumps: WAIT_UNTIL reads 000FDBF1h, 000FDFF1h or 000FDBF9h, not what was written"))
        return;
    if (!core_on(r))
        return;
    wr(r, WAIT_UNTIL, 0);
    rr_check_mask(r, "after a CPU write of 0 (bits 10 and 3 vary)", ~0x408u, 0x000fdbf1u, rd(r, WAIT_UNTIL));
    rr_pkt0_one(r, WAIT_UNTIL, 0x00030000u);
    rr_cp_wait(r, 2000);
    rr_check_mask(r, "after the KMS fence's 30000h from the stream", ~0x408u, 0x000fdbf1u, rd(r, WAIT_UNTIL));
}

static void
nqwait(rr *r)
{
    if (!rr_case(r, "rreg-cp-nqwait",
                 "M6 RRG p. 2-84: NQWAIT_UNTIL WAIT_GUI_IDLE (0) from the stream holds until 2D and 3D are idle"))
        return;
    if (!core_on(r))
        return;
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00c0ffeeu, fill_reps(r, &s, 20));
    rr_pkt0_one(r, NQWAIT_UNTIL, 1);
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_kick(r);
    u32 st = 0;
    if (poll_eq(r, SCRATCH(3), MK(1), 2000))
        st = rd(r, RBBM_STATUS);
    rr_check(r, "the fence lands", MK(1), rd(r, SCRATCH(3)));
    rr_check_mask(r, "then the 2D engine is idle", BUSY_2D, 0, st);
    rr_cp_wait(r, 2000);
}

/* ISYNC_CNTL, kept as found. */
static void
isync_2d3d(rr *r)
{
    if (!rr_case(r, "rreg-cp-isync-2d3d",
                 "M6 RRG pp. 2-80 to 2-81: ISYNC_CNTL 3 (Catalyst, 7189): 2D writes wait for 3D, 3D for 2D"))
        return;
    if (!core_on(r))
        return;
    u32 old = rd(r, ISYNC_CNTL);
    rr_pkt0_one(r, ISYNC_CNTL, 3);
    rr_cp_wait(r, 2000);
    rr_check(r, "ISYNC_CNTL 3 reads back", 3, rd(r, ISYNC_CNTL));
    /* a 3D draw, then a 2D fill of its middle from the same stream: the fill lands over it */
    rr_surf t = rr_surface(r, 1024, 512, 2, 64), m = t;
    emit_3d_target(r, &t);
    emit_3d_rects(r, &t, 0xff0000ffu, 10);
    m.off = t.off + t.pitch * 128;
    m.h   = 256;
    emit_fill(r, &m, 0x07e0, 1);
    rr_flush_idle(r);
    rr_cp_wait(r, 2000);
    rr_check(r, "a row the 3D draw alone covers", 0x001f, vrd16(r, t.off + 2 * 500));
    rr_check(r, "a row the 2D fill covers after it", 0x07e0, vrd16(r, m.off + m.pitch * 100 + 2 * 500));
    /* a CPU write of a 2D register while the 3D engine is busy stalls in the command FIFO (ISYNC_ANY2D_IDLE3D) */
    u32 dpo = rd(r, DEFAULT_PITCH_OFFSET);
    emit_3d_rects(r, &t, 0xff0000ffu, 20);
    rr_cp_kick(r);
    for (u32 i = 0; i < 5; i++)
        wr(r, DEFAULT_PITCH_OFFSET, dpo);
    u32 st = rd(r, RBBM_STATUS);
    rr_note(r, "RBBM_STATUS after five 2D writes under the draw %x", st);
    rr_check(r, "the 2D writes queue: CMDFIFO_AVAIL below 40h", 1, (st & CMDFIFO_AVAIL) < 0x40);
    rr_flush_idle(r);
    rr_pkt0_one(r, ISYNC_CNTL, old);
    rr_cp_wait(r, 2000);
}

static void
isync_scratch(rr *r)
{
    if (!rr_case(r, "rreg-cp-isync-scratch",
                 "M6 RRG p. 2-81, Linux r100.c (33h): ISYNC_WAIT_IDLEGUI, ISYNC_CPSCRATCH_IDLEGUI: WAIT_UNTIL and scratch "
                 "writes wait for 2D and 3D idle"))
        return;
    if (!core_on(r))
        return;
    u32 old = rd(r, ISYNC_CNTL);
    rr_pkt0_one(r, ISYNC_CNTL, 0x33);
    rr_cp_wait(r, 2000);
    rr_check(r, "ISYNC_CNTL 33h reads back", 0x33, rd(r, ISYNC_CNTL));
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00112233u, fill_reps(r, &s, 20));
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_kick(r);
    u32 st = 0;
    if (poll_eq(r, SCRATCH(3), MK(1), 2000))
        st = rd(r, RBBM_STATUS);
    rr_check(r, "from the stream: the fence lands", MK(1), rd(r, SCRATCH(3)));
    rr_check_mask(r, "from the stream: after the 2D engine is idle", BUSY_2D, 0, st);
    rr_cp_wait(r, 2000);
    emit_fill(r, &s, 0x00445566u, fill_reps(r, &s, 30));
    rr_cp_kick(r);
    wr(r, SCRATCH(4), MK(2));
    st = rd(r, RBBM_STATUS);
    rr_note(r, "RBBM_STATUS after a CPU scratch write under the fill %x", st);
    rr_check(r, "from the CPU: the write waits in the FIFO", 1, (st & CMDFIFO_AVAIL) < 0x40);
    rr_flush_idle(r);
    rr_check(r, "from the CPU: it lands once idle", MK(2), rd(r, SCRATCH(4)));
    rr_pkt0_one(r, ISYNC_CNTL, old);
    rr_cp_wait(r, 2000);
}

static void
rb3d_flush(rr *r)
{
    if (!rr_case(r, "rreg-cp-rb3d-flush",
                 "Linux radeon_cp.c, DDX: RB3D_DSTCACHE_CTLSTAT Fh flushes the 3D colour cache; DC_BUSY (31) clears"))
        return;
    if (!core_on(r))
        return;
    rr_surf t = rr_surface(r, 256, 64, 2, 64);
    emit_3d_target(r, &t);
    emit_3d_rects(r, &t, 0xff00ff00u, 1);
    rr_pkt0_one(r, RB3D_DSTCACHE_CTLSTAT, 0xf);
    rr_pkt0_one(r, WAIT_UNTIL, 0x00020000u);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_wait(r, 2000);
    rr_check(r, "after the flush and wait: the drawn pixel in memory", 0x07e0, vrd16(r, t.off + t.pitch * 63 + 2 * 255));
    rr_check_mask(r, "DC_BUSY clear", 0x80000000u, 0, rd(r, RB3D_DSTCACHE_CTLSTAT));
    wr(r, RB3D_DSTCACHE_CTLSTAT, 0xf);
    rr_check(r, "a CPU flush: DC_BUSY clears", 1, poll_clear(r, RB3D_DSTCACHE_CTLSTAT, 0x80000000u, 100));
}

static void
zcache_flush(rr *r)
{
    if (!rr_case(r, "rreg-cp-zcache-flush",
                 "Linux r100.c: RB3D_ZCACHE_CTLSTAT 5 from the ring flushes and frees the Z cache; ZC_BUSY (31) clears"))
        return;
    if (!core_on(r))
        return;
    rr_pkt0_one(r, RB3D_ZCACHE_CTLSTAT, 5);
    rr_pkt0_one(r, WAIT_UNTIL, 0x00020000u);
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_wait(r, 2000);
    rr_check(r, "the stream goes on", MK(1), rd(r, SCRATCH(3)));
    rr_check_mask(r, "ZC_BUSY clear", 0x80000000u, 0, rd(r, RB3D_ZCACHE_CTLSTAT));
}

static void
hdp_invalidate(rr *r)
{
    if (!rr_case(r, "rreg-cp-hdp-invalidate",
                 "Linux r100_fence_ring_emit: HOST_PATH_CNTL | HDP_READ_BUFFER_INVALIDATE (27), then the old value, "
                 "from the ring; CPU reads then see the engines' writes"))
        return;
    if (!core_on(r))
        return;
    u32     hp = rd(r, HOST_PATH_CNTL);
    rr_surf s  = rr_surface(r, 256, 16, 4, 64);
    (void) vrd32(r, s.off + 4 * 17); /* a CPU read first, as a stale read buffer would hold it */
    emit_fill(r, &s, 0x00abcdefu, 1);
    rr_pkt0_one(r, RB2D_DSTCACHE_CTLSTAT, 0xf);
    rr_pkt0_one(r, WAIT_UNTIL, WAIT_2D_IDLECLEAN | 0x00040000u);
    rr_pkt0_one(r, HOST_PATH_CNTL, hp | 0x08000000u);
    rr_pkt0_one(r, HOST_PATH_CNTL, hp);
    wr(r, SCRATCH(3), 0);
    rr_pkt0_one(r, SCRATCH(3), MK(1));
    rr_cp_wait(r, 2000);
    rr_check(r, "the fence lands", MK(1), rd(r, SCRATCH(3)));
    rr_check(r, "HOST_PATH_CNTL as before", hp, rd(r, HOST_PATH_CNTL));
    rr_check(r, "the CPU reads the fill", 0x00abcdefu, vrd32(r, s.off + 4 * 17));
}

/* ======== the routes to memory (ati-radeon-cp.md, CP address space) ======== */

/* One 4 KB window at mem (CPU) and mc (MC): a 256-dword ring with its RPTR copy, an IB, the scratch copies and a
   GUI DMA table with its source and destination, all inside it. */
static void
route_run(rr *r, volatile u8 *mem, u32 mc, const char *where)
{
    char          what[80];
    volatile u32 *copy = (volatile u32 *) (mem + 1280), *slots = (volatile u32 *) (mem + 1536);
    volatile u32 *ibp = (volatile u32 *) (mem + 1024), *src = (volatile u32 *) (mem + 2560);
    volatile u32 *dst = (volatile u32 *) (mem + 3072);
    cr            q;
    cr_at(&q, mem, mc, 256);
    q.rcopy = mc + 1280;
    ibp[0]  = RR_PKT0(SCRATCH(1), 1);
    ibp[1]  = MK(0x71);
    copy[0] = SENTINEL;
    slots_clear(slots);
    for (u32 i = 0; i < 64; i++) {
        src[i] = 0x0e000000u + i;
        dst[i] = 0;
    }
    dma_table((volatile u32 *) (mem + 2048), mc + 2560, mc + 3072, 256);
    scratch_clear(r);
    cr_start(r, &q, RB_BLKSZ(0) | MAX_FETCH(1), 4);
    copy[0] = SENTINEL;
    wr(r, SCRATCH_ADDR, mc + 1536);
    wr(r, SCRATCH_UMSK, 1);
    cr_ib(&q, mc + 1024, 2);
    cr_pkt0(&q, DMA_GUI_TABLE_ADDR, mc + 2048);
    cr_pkt0(&q, WAIT_UNTIL, WAIT_DMA_GUI_IDLE);
    cr_pkt0(&q, SCRATCH(0), MK(0x70));
    cr_wait(r, &q, 2000);
    poll_mem(r, copy, cr_end(&q), 100);
    poll_mem(r, slots, MK(0x70), 100);
    rr_sprintf(what, sizeof(what), "%s: the ring ran", where);
    rr_check(r, what, MK(0x70), rd(r, SCRATCH(0)));
    rr_sprintf(what, sizeof(what), "%s: the IB ran", where);
    rr_check(r, what, MK(0x71), rd(r, SCRATCH(1)));
    rr_sprintf(what, sizeof(what), "%s: the RPTR copy", where);
    rr_check(r, what, cr_end(&q), copy[0]);
    rr_sprintf(what, sizeof(what), "%s: the SCRATCH_REG0 copy", where);
    rr_check(r, what, MK(0x70), slots[0]);
    rr_sprintf(what, sizeof(what), "%s: the DMA's first dword", where);
    rr_check(r, what, 0x0e000000u, dst[0]);
    rr_sprintf(what, sizeof(what), "%s: the DMA's last dword", where);
    rr_check(r, what, 0x0e000000u + 63, dst[63]);
    wr(r, SCRATCH_UMSK, 0);
    wr(r, CP_CSQ_CNTL, 0);
}

static void
ring_vram(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-vram",
                 "M6 RRG, ati-radeon-cp.md: ring, IB, copies and DMA at MC addresses in MC_FB_LOCATION's window"))
        return;
    u32 off = rr_alloc(r, 4096, 4096);
    route_run(r, r->vram + off, rr_mc(r, off), "video memory");
    core_restart(r);
}

static void
ring_gart(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-gart",
                 "Catalyst 6.2 trace, Linux r100_pci_gart_enable: ring, IB, copies and DMA in the PCI GART window"))
        return;
    route g;
    rr_cp_stop(r);
    if (gart_on(r, &g, 1)) {
        route_run(r, g.mem, g.mc, "PCI GART");
        route_off(r, &g);
    }
    core_restart(r);
}

static void
ring_agp(rr *r)
{
    if (!rr_case(r, "rreg-cp-ring-agp",
                 "7189 and XP traces, Linux r100_mc_program: ring, IB, copies and DMA in the AGP window (AGP_BASE)"))
        return;
    if (r->device != 0x5144) {
        rr_skip(r, "a PCI board: no AGP window");
        return;
    }
    route g;
    rr_cp_stop(r);
    if (agp_on(r, &g)) {
        route_run(r, g.mem, g.mc, "AGP window");
        route_off(r, &g);
    }
    core_restart(r);
}

/* ======== PM4 packets (Linux r100d.h, DDX radeon_reg.h, Rage 128 SDK) ======== */

static void
type0(rr *r)
{
    if (!rr_case(r, "rreg-cp-type0", "Linux r100d.h PACKET0: COUNT + 1 values to BASE_INDEX x 4 and on"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 v[6];
    for (u32 i = 0; i < 6; i++)
        v[i] = MK(0x80 + i);
    rr_pkt0(r, SCRATCH(0), 5, v);
    rr_pkt0_one(r, SCRATCH(5), MK(0x8f));
    rr_cp_wait(r, 2000);
    for (u32 i = 0; i < 5; i++) {
        char what[32];
        rr_sprintf(what, sizeof(what), "SCRATCH_REG%u", i);
        rr_check(r, what, MK(0x80 + i), rd(r, SCRATCH(i)));
    }
    rr_check(r, "the next packet after COUNT + 1 values", MK(0x8f), rd(r, SCRATCH(5)));
}

static void
type0_index13(rr *r)
{
    if (!rr_case(r, "rreg-cp-type0-index13",
                 "Linux r100d.h (R100_CP_PACKET0_GET_REG, 1FFFh): BASE_INDEX [12:0]; bit 12 is not dropped"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 far = 0x4000u | SCRATCH(0); /* index 1578h: MMIO 55E0h, SCRATCH_REG0 if bit 12 were dropped */
    rr_emit(r, RR_PKT0(far, 1));
    rr_emit(r, MK(0x90));
    rr_pkt0_one(r, SCRATCH(1), MK(0x91));
    rr_cp_wait(r, 2000);
    rr_check(r, "SCRATCH_REG0 not written", SENTINEL, rd(r, SCRATCH(0)));
    rr_check(r, "the stream goes on", MK(0x91), rd(r, SCRATCH(1)));
    rr_note(r, "what MMIO 55E0h holds is open (no register is documented there)");
    rr_info(r, "MMIO 55E0h", rd(r, far));
}

static void
type0_one_reg(rr *r)
{
    if (!rr_case(r, "rreg-cp-type0-one-reg", "DDX radeon_reg.h, Rage 128 SDK: type-0 ONE_REG_WR (15), every value to one register"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    u32 v[4] = { MK(0xa0), MK(0xa1), MK(0xa2), MK(0xa3) };
    rr_pkt0_same(r, SCRATCH(2), 4, v);
    rr_cp_wait(r, 2000);
    rr_check(r, "the register holds the last value", MK(0xa3), rd(r, SCRATCH(2)));
    rr_check(r, "the next register untouched", SENTINEL, rd(r, SCRATCH(3)));
    rr_check(r, "the one after untouched", SENTINEL, rd(r, SCRATCH(4)));
}

static void
type1(rr *r)
{
    if (!rr_case(r, "rreg-cp-type1",
                 "DDX radeon_reg.h, Linux: type 1 REG_INDEX1 [10:0], REG_INDEX2 [21:11], two values"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    rr_pkt1(r, SCRATCH(1), MK(0xb1), SCRATCH(4), MK(0xb4));
    rr_pkt0_one(r, SCRATCH(5), MK(0xb5));
    rr_cp_wait(r, 2000);
    rr_check(r, "REG_INDEX1's register", MK(0xb1), rd(r, SCRATCH(1)));
    rr_check(r, "REG_INDEX2's register", MK(0xb4), rd(r, SCRATCH(4)));
    rr_check(r, "the registers between untouched", SENTINEL, rd(r, SCRATCH(2)));
    rr_check(r, "the next packet after three dwords", MK(0xb5), rd(r, SCRATCH(5)));
}

static void
type2(rr *r)
{
    if (!rr_case(r, "rreg-cp-type2", "Linux r100d.h PACKET2: a one-dword filler, 80000000h"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    for (u32 i = 0; i < 3; i++)
        cr_put(&q, RR_PKT2);
    cr_wait(r, &q, 2000);
    rr_check(r, "three fillers: RPTR 3", 3, rptr(r));
    cr_pkt0(&q, SCRATCH(2), MK(0xc2));
    cr_wait(r, &q, 2000);
    rr_check(r, "then a packet runs", MK(0xc2), rd(r, SCRATCH(2)));
    rr_check(r, "RPTR 5", 5, rptr(r));
    core_restart(r);
}

/* Body dwords that would write SCRATCH_REG5 if the CP read them as packets. */
static void
decoys(u32 *b, u32 n)
{
    for (u32 i = 0; i < n; i++)
        b[i] = (i & 1) ? MK(0xbad) : RR_PKT0(SCRATCH(5), 1);
}

static void
type3_max(rr *r)
{
    if (!rr_case(r, "rreg-cp-type3-max",
                 "Rage 128 SDK, Linux r100d.h: type 3 COUNT [29:16], up to 16384 body dwords (NOP 10h)"))
        return;
    cr q;
    cr_vram(r, &q, 32768);
    scratch_clear(r);
    cr_plain(r, &q);
    cr_put(&q, RR_PKT3(0x10, 16384));
    for (u32 i = 0; i < 16384; i++)
        cr_put(&q, (i & 1) ? MK(0xbad) : RR_PKT0(SCRATCH(5), 1));
    cr_pkt0(&q, SCRATCH(2), MK(0xd0));
    cr_wait(r, &q, 4000);
    rr_check(r, "the packet after 16384 body dwords", MK(0xd0), rd(r, SCRATCH(2)));
    rr_check(r, "no body dword ran as a packet", SENTINEL, rd(r, SCRATCH(5)));
    rr_check(r, "RPTR after 16387 dwords", 16387, rptr(r));
    core_restart(r);
}

static void
op_10h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-10h",
                 "Linux, ATI and KMS traces: NOP 10h ignores COUNT + 1 dwords (7189's C00A1000h, Mesa's reloc NOP, "
                 "Catalyst 6.11's 1567-dword pads in IBs)"))
        return;
    if (!core_on(r))
        return;
    u32 b[1567];
    scratch_clear(r);
    decoys(b, 11);
    rr_emit(r, 0xc00a1000u);
    for (u32 i = 0; i < 11; i++)
        rr_emit(r, b[i]);
    rr_pkt0_one(r, SCRATCH(2), MK(0xe0));
    rr_pkt3(r, 0x10, 1, (const u32[]) { RR_PKT0(SCRATCH(5), 1) });
    rr_pkt0_one(r, SCRATCH(3), MK(0xe1));
    decoys(b, 1567);
    u32 pad[1568];
    pad[0] = RR_PKT3(0x10, 1567);
    for (u32 i = 0; i < 1567; i++)
        pad[1 + i] = b[i];
    rr_ib(r, pad, 1568);
    rr_pkt0_one(r, SCRATCH(4), MK(0xe2));
    rr_cp_wait(r, 2000);
    rr_check(r, "after 7189's 11-dword NOP", MK(0xe0), rd(r, SCRATCH(2)));
    rr_check(r, "after a one-dword NOP", MK(0xe1), rd(r, SCRATCH(3)));
    rr_check(r, "after a 1567-dword NOP in an IB", MK(0xe2), rd(r, SCRATCH(4)));
    rr_check(r, "no NOP dword ran", SENTINEL, rd(r, SCRATCH(5)));
}

/* A type-3 packet the 3D engine takes, at packet level: a small RGB565 target, the packet (no primitive drawn), then a
   fence. The packet must take exactly its COUNT + 1 dwords and the stream go on. */
static int
draw_packet(rr *r, u32 op, const u32 *body, u32 n, const char *what)
{
    char line[80];
    scratch_clear(r);
    rr_pkt3(r, op, n, body);
    rr_pkt0_one(r, SCRATCH(2), MK(op));
    int ok = rr_cp_wait(r, 2000);
    rr_sprintf(line, sizeof(line), "%s: the fence after it", what);
    ok &= rr_check(r, line, MK(op), rd(r, SCRATCH(2)));
    rr_sprintf(line, sizeof(line), "%s: no body dword ran as a packet", what);
    ok &= rr_check(r, line, SENTINEL, rd(r, SCRATCH(5)));
    return ok;
}

/* VF_CNTL: PRIM_TYPE NONE (nothing drawn), walk, RADEON_MODE, n vertices. */
#define VF_NONE(walk, n) ((u32) (walk) << 4 | 0x100u | (u32) (n) << 16)

static int
draw_setup(rr *r, u32 *arr)
{
    if (!core_on(r))
        return 0;
    rr_surf t = rr_surface(r, 64, 16, 2, 64);
    emit_3d_target(r, &t);
    *arr = rr_mc(r, rr_alloc(r, 256, 64));
    rr_vfill32(r, *arr - r->fb_mc, 256, 0);
    rr_cp_wait(r, 2000);
    return 1;
}

static void
note_vf(rr *r)
{
    rr_note(r, "no source says whether a draw packet writes SE_VTX_FMT (2080h) and SE_VF_CNTL (2084h)");
    rr_info(r, "SE_VTX_FMT after", rd(r, SE_VTX_FMT));
    rr_info(r, "SE_VF_CNTL after", rd(r, SE_VF_CNTL));
}

static void
op_23h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-23h",
                 "Mesa r100, Linux radeon_state.c (T17.6): 3D_RNDR_GEN_INDX_PRIM: address, count, VTX_FMT, VF_CNTL, "
                 "16-bit indices two a dword"))
        return;
    u32 arr, b[8];
    if (!draw_setup(r, &arr))
        return;
    b[0] = arr;
    b[1] = 3;
    b[2] = 0;
    b[3] = VF_NONE(1, 7);
    decoys(b + 4, 4);
    draw_packet(r, 0x23, b, 8, "23h with 7 indices in 4 dwords");
    note_vf(r);
}

static void
op_25h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-25h", "Catalyst 6.2 and 7189 traces (T17.1): 25h laid out as 29h: VTX_FMT, VF_CNTL, vertices"))
        return;
    u32 arr, b[8];
    if (!draw_setup(r, &arr))
        return;
    b[0] = 0;
    b[1] = VF_NONE(3, 3);
    decoys(b + 2, 6);
    draw_packet(r, 0x25, b, 8, "25h with three X, Y vertices");
    note_vf(r);
}

static void
op_28h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-28h", "Mesa r100: 3D_DRAW_VBUF: VTX_FMT, VF_CNTL; vertices from the 2Fh arrays"))
        return;
    u32 arr, b[4];
    if (!draw_setup(r, &arr))
        return;
    u32 vb[3] = { 1, 2u | (2u << 8), arr };
    rr_pkt3(r, 0x2f, 3, vb);
    b[0] = 0;
    b[1] = VF_NONE(2, 4);
    draw_packet(r, 0x28, b, 2, "28h, walk 2 (list)");
    b[1] = VF_NONE(1, 4);
    decoys(b + 2, 2);
    draw_packet(r, 0x28, b, 4, "28h, walk 1 with 4 indices");
    note_vf(r);
}

static void
op_29h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-29h",
                 "ATI traces, Linux radeon_state.c (T17.1): 3D_DRAW_IMMD: VTX_FMT, VF_CNTL, vertices; count = 2 + n x "
                 "size"))
        return;
    u32 arr, b[20];
    if (!draw_setup(r, &arr))
        return;
    b[0] = 0;
    b[1] = VF_NONE(3, 3);
    decoys(b + 2, 6);
    draw_packet(r, 0x29, b, 8, "29h, three X, Y vertices");
    b[0] = 0x80000049u;
    b[1] = VF_NONE(3, 3);
    decoys(b + 2, 18);
    draw_packet(r, 0x29, b, 20, "29h, three X Y Z RHW C Spec vertices");
    note_vf(r);
}

static void
op_2ah(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-2ah", "Mesa r100: 3D_DRAW_INDX: VTX_FMT, VF_CNTL, 16-bit indices two a dword"))
        return;
    u32 arr, b[5];
    if (!draw_setup(r, &arr))
        return;
    u32 vb[3] = { 1, 2u | (2u << 8), arr };
    rr_pkt3(r, 0x2f, 3, vb);
    b[0] = 0;
    b[1] = VF_NONE(1, 5);
    decoys(b + 2, 3);
    draw_packet(r, 0x2a, b, 5, "2Ah with 5 indices in 3 dwords");
    note_vf(r);
}

static void
op_2fh(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-2fh",
                 "Mesa r100, 7189 trace: 3D_LOAD_VBPNTR: count, size/stride pairs and addresses, an odd last array"))
        return;
    u32 arr, b[19];
    if (!draw_setup(r, &arr))
        return;
    b[0] = 3;
    b[1] = 2u | (2u << 8) | (2u << 16) | (4u << 24);
    b[2] = arr;
    b[3] = arr + 64;
    b[4] = 2u | (2u << 8);
    b[5] = arr + 128;
    draw_packet(r, 0x2f, b, 6, "three arrays");
    u32 n  = 0;
    b[n++] = 12;
    for (u32 i = 0; i < 6; i++) {
        b[n++] = 1u | (1u << 8) | (1u << 16) | (1u << 24);
        b[n++] = arr + 16 * i;
        b[n++] = arr + 16 * i + 8;
    }
    draw_packet(r, 0x2f, b, n, "twelve arrays");
}

static void
op_32h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-32h",
                 "7189 and Catalyst 6.2 traces (T21.6): 3D_CLEAR_ZMASK: first tile, tile count, clear mask"))
        return;
    u32 arr, b[3] = { 0, 0, 0 };
    if (!draw_setup(r, &arr))
        return;
    draw_packet(r, 0x32, b, 3, "32h, no tiles");
}

/* ======== engine time and the CP hold (ati-radeon-cp.md, Timing) ======== */

/* SCLK and MCLK, logged; 0 if the PLLs give none. */
static int
clocks(rr *r, u32 *sclk, u32 *mclk)
{
    *sclk = sclk_khz(r);
    *mclk = mclk_khz(r);
    rr_note(r, "SCLK %u kHz, MCLK %u kHz (PLL 0Ah %x, SCLK_CNTL %x, MCLK_CNTL %x)", *sclk, *mclk,
            rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV), rr_pll_rd(r, PLL_SCLK_CNTL), rr_pll_rd(r, PLL_MCLK_CNTL));
    if (*sclk && *mclk)
        return 1;
    rr_skip(r, "no SCLK or MCLK from the PLLs");
    return 0;
}

/* Bytes a memory clock (M6 RRG MEM_CNTL; ati-radeon-bus.md): one 64-bit DDR channel on the 7000, two on the 7200. */
static u32
bytes_per_mclk(rr *r)
{
    return r->device == 0x5144 ? 32 : 16;
}

/* A timed 2D fill: the ms it took and the ms the rule gives (B / (W x MCLK)). */
static void
time_2d(rr *r, u32 mclk, u32 ms_target, u32 *got, u32 *want)
{
    rr_surf s    = rr_surface(r, 1024, 512, 4, 64);
    u32     reps = fill_reps(r, &s, ms_target);
    u32     b    = s.pitch * s.h * reps;
    emit_fill(r, &s, 0x00010203u, reps);
    *got  = timed(r, MK(0xf2));
    *want = b / (bytes_per_mclk(r) * mclk);
    rr_note(r, "2D fill: %u bytes, %u ms, the rule %u ms", b, *got, *want);
}

/* A timed 3D draw, RGB565 rectangles: F fragments, B = 2F bytes written. */
static void
time_3d(rr *r, u32 sclk, u32 mclk, u32 *got, u32 *want)
{
    rr_surf t = rr_surface(r, 1024, 512, 2, 64);
    u32     p = r->tcl ? 2 : 1, f = t.w * t.h * 20;
    emit_3d_target(r, &t);
    rr_cp_wait(r, 2000);
    emit_3d_rects(r, &t, 0xff808080u, 20);
    *got        = timed(r, MK(0xf3));
    u32 by_pipe = f / (p * sclk);
    u32 by_mem  = 2 * (f / (bytes_per_mclk(r) * mclk));
    *want       = by_pipe > by_mem ? by_pipe : by_mem;
    rr_note(r, "3D draw: %u fragments, %u ms; F/P %u ms, B/(W MCLK) %u ms", f, *got, by_pipe, by_mem);
}

static void
engine_time(rr *r)
{
    if (!rr_case(r, "rreg-cp-engine-time",
                 "model (ati-radeon-cp.md, Timing): an op takes max(F / P, B x SCLK / (W x MCLK)) SCLK clocks"))
        return;
    u32 sclk, mclk, got, want;
    if (!core_on(r) || !clocks(r, &sclk, &mclk))
        return;
    time_2d(r, mclk, 100, &got, &want);
    rr_check(r, "2D fill time within a quarter of the rule", 1, near(got, want));
    time_3d(r, sclk, mclk, &got, &want);
    rr_check(r, "3D draw time within a quarter of the rule", 1, near(got, want));
}

static void
engine_pipes(rr *r)
{
    if (!rr_case(r, "rreg-cp-engine-pipes", "Wikipedia, AnandTech: pixel pipes P, 1 on the RV100, 2 on the R100"))
        return;
    u32 sclk, mclk, got, want;
    if (!core_on(r) || !clocks(r, &sclk, &mclk))
        return;
    time_3d(r, sclk, mclk, &got, &want);
    rr_note(r, "pipes implied x 100: %u", got ? 100u * (1024u * 512u * 20u / sclk) / got : 0);
    rr_check(r, "3D draw time as F / P", 1, near(got, want));
}

static void
engine_width(rr *r)
{
    if (!rr_case(r, "rreg-cp-engine-width",
                 "model, M6 RRG MEM_CNTL: W bytes a memory clock, 16 on the 7000, 32 on the 7200"))
        return;
    u32 sclk, mclk, got, want;
    if (!core_on(r) || !clocks(r, &sclk, &mclk))
        return;
    time_2d(r, mclk, 100, &got, &want);
    rr_check(r, "2D fill time as B / (W x MCLK)", 1, near(got, want));
}

static void
cp_hold(rr *r)
{
    if (!rr_case(r, "rreg-cp-hold",
                 "model (ati-radeon-cp.md, Timing): the next packet waits for the engine op; RPTR, its copy and fences "
                 "move at the engines' pace"))
        return;
    u32 sclk, mclk;
    if (!clocks(r, &sclk, &mclk))
        return;
    u32     copy = rr_alloc(r, 64, 64);
    rr_surf s    = rr_surface(r, 1024, 512, 4, 64);
    cr      q;
    cr_vram(r, &q, 4096);
    q.rcopy = rr_mc(r, copy);
    scratch_clear(r);
    cr_start(r, &q, RB_BLKSZ(0) | MAX_FETCH(1), 4);
    vwr32(r, copy, SENTINEL);
    u32 n = fill_body(r, &s, 0x00777777u, fill_reps(r, &s, 60), work_buf);
    cr_pkt3(&q, 0x9a, n, work_buf);
    for (u32 i = 0; i < 300; i++)
        cr_pkt0(&q, SCRATCH(4), MK(0x200 + i));
    cr_pkt0(&q, SCRATCH(3), MK(0xf4));
    u32 t0 = plat_ms();
    cr_kick(r, &q);
    u32 rp = rptr(r), st = rd(r, RBBM_STATUS), cp = vrd32(r, copy), sc = rd(r, SCRATCH(3));
    rr_note(r, "after the kick: RPTR %x of %x, copy %x, RBBM_STATUS %x", rp, cr_end(&q), cp, st);
    rr_check(r, "during the fill: RPTR short of WPTR", 1, rp != cr_end(&q));
    rr_check(r, "during the fill: the copy short of WPTR", 1, cp != cr_end(&q));
    rr_check(r, "during the fill: the fence not yet written", 1, sc != MK(0xf4));
    rr_check_mask(r, "during the fill: GUI_ACTIVE", GUI_ACTIVE, GUI_ACTIVE, st);
    poll_eq(r, SCRATCH(3), MK(0xf4), 3000);
    u32 ms = plat_ms() - t0;
    rr_note(r, "the fence after %u ms", ms);
    cr_wait(r, &q, 2000);
    poll_mem(r, (volatile u32 *) (r->vram + copy), cr_end(&q), 100);
    rr_check(r, "then the fence", MK(0xf4), rd(r, SCRATCH(3)));
    rr_check(r, "then RPTR at WPTR", cr_end(&q), rptr(r));
    rr_check(r, "then the copy at WPTR", cr_end(&q), vrd32(r, copy));
    core_restart(r);
}

static void
engine_time_3d(rr *r)
{
    if (!rr_case(r, "rreg-cp-engine-time-3d",
                 "ati-radeon-cp.md (Timing, not modelled): triangle setup takes engine time; the setup engine is busy "
                 "while it runs"))
        return;
    u32 sclk, mclk;
    if (!core_on(r) || !clocks(r, &sclk, &mclk))
        return;
    rr_surf t = rr_surface(r, 64, 16, 2, 64);
    emit_3d_target(r, &t);
    rr_cp_wait(r, 2000);
    /* ten 29h packets of 2730 triangles each, every vertex at (0, 0): no fragment, no byte of memory */
    u32 per = 16383, off = rr_alloc(r, 10 * per * 4, 64);
    for (u32 k = 0; k < 10; k++) {
        u32 at = off + k * per * 4;
        vwr32(r, at, RR_PKT3(0x29, per - 1));
        vwr32(r, at + 4, 0);
        vwr32(r, at + 8, 4u | (3u << 4) | 0x100u | (8190u << 16));
        for (u32 i = 3; i < per; i++)
            vwr32(r, at + 4 * i, 0);
    }
    rr_note(r, "the RRG gives no setup rate; 27300 zero-area triangles");
    wr(r, SCRATCH(3), 0);
    rr_emit(r, 0x000101ceu);
    rr_emit(r, rr_mc(r, off));
    rr_emit(r, 10 * per);
    rr_pkt0_one(r, SCRATCH(3), MK(0xf5));
    rr_cp_kick(r);
    u32 seen = 0, t0 = plat_ms();
    while (rd(r, SCRATCH(3)) != MK(0xf5) && plat_ms() - t0 < 2000)
        seen |= rd(r, RBBM_STATUS);
    rr_cp_wait(r, 2000);
    rr_note(r, "RBBM_STATUS bits seen %x", seen);
    /* No source gives the setup engine's rate (nor the texture cache's or HyperZ's), so whether SE_BUSY shows while
       zero-area triangles run is reported, not checked. */
    rr_info(r, "SE_BUSY seen while the triangles ran", seen & 0x00100000u);
}

/* ======== cases that can wedge the CP: last, each recovering with an engine reset and the core's ring ======== */

static void
soft_reset(rr *r)
{
    if (!rr_case(r, "rreg-cp-soft-reset",
                 "M6 RRG p. 2-78, Linux r100.c: RBBM_SOFT_RESET [12:0] at F0h and E48h; a 1 holds the block in reset "
                 "(Catalyst 25h, KMS 5Ch then 1, X 7Dh)"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    wr(r, RBBM_SOFT_RESET, 0xffffe000u);
    rr_check(r, "bits above 12 read 0", 0, rd(r, RBBM_SOFT_RESET));
    wr(r, RBBM_SOFT_RESET, 0x25);
    rr_check(r, "25h at F0h", 0x25, rd(r, RBBM_SOFT_RESET));
    rr_check(r, "25h at E48h", 0x25, rd(r, RBBM_SOFT_RESET_2));
    wr(r, RBBM_SOFT_RESET_2, 0x5c);
    rr_check(r, "5Ch written at E48h, read at F0h", 0x5c, rd(r, RBBM_SOFT_RESET));
    wr(r, RBBM_SOFT_RESET, 1);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_kick(r, &q);
    spin_ms(2);
    rr_check(r, "the CP held in reset runs nothing", SENTINEL, rd(r, SCRATCH(2)));
    wr(r, RBBM_SOFT_RESET, 0);
    (void) rd(r, RBBM_SOFT_RESET);
    core_recover(r);
}

static void
reset_seq(rr *r)
{
    if (!rr_case(r, "rreg-cp-reset-seq",
                 "R5xx guide (hint), Linux r100_cp_reset: CSQ 0, RBBM_SOFT_RESET CP, RB_RPTR_WR_ENA and RPTR_WR, WPTR = "
                 "RPTR, the mode: the CP starts afresh where it is told"))
        return;
    /* a try counts only while the flip is still pending when the new packet is looked for: otherwise vertical sync,
       not the reset, may have let it run */
    for (int tries = 0; tries < 4; tries++) {
        if (!core_on(r))
            return;
        if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 0))
            continue;
        u32 p = r->wptr, cntl = rd(r, CP_RB_CNTL);
        wr(r, CP_CSQ_CNTL, 0);
        wr(r, RBBM_SOFT_RESET, 1);
        (void) rd(r, RBBM_SOFT_RESET);
        wr(r, RBBM_SOFT_RESET, 0);
        (void) rd(r, RBBM_SOFT_RESET);
        wr(r, CP_RB_CNTL, cntl | RB_RPTR_WR_ENA);
        wr(r, CP_RB_RPTR_WR, p);
        wr(r, CP_RB_WPTR, p);
        wr(r, CP_RB_CNTL, cntl);
        wr(r, CP_CSQ_CNTL, CSQ_PRIBM_INDBM);
        wr(r, SCRATCH(3), 0);
        rr_pkt0_one(r, SCRATCH(3), MK(2));
        rr_cp_kick(r);
        poll_eq(r, SCRATCH(3), MK(2), 1);
        u32 ran = rd(r, SCRATCH(3)), pending = rd(r, CRTC_OFFSET) & 0x40000000u;
        if (ran == MK(2) && !pending) {
            rr_note(r, "try %d: vertical sync took the flip during the check; again", tries);
            core_recover(r);
            continue;
        }
        rr_check(r, "after the reset a new packet runs at once, the flip still pending", MK(2), ran);
        poll_eq(r, SCRATCH(3), MK(2), 100);
        spin_ms(40);
        rr_check(r, "the packet held before the reset was dropped", 1, rd(r, SCRATCH(2)) != MK(1));
        core_recover(r);
        return;
    }
    rr_skip(r, "no try with the stream held and the flip pending");
    core_recover(r);
}

static u32
raster_line(rr *r)
{
    return (rd(r, CRTC_VLINE_CRNT_VLINE) >> 16) & 0xfff;
}

static void
wait_vline(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-vline",
                 "M6 RRG p. 2-82, p. 2-202: WAIT_CRTC_VLINE (3) holds until CRTC_VLINE (START <= line <= END) is on, "
                 "WAIT_RE_CRTC_VLINE (1) until it rises, WAIT_FE_CRTC_VLINE (2) until it falls"))
        return;
    if (!core_on(r))
        return;
    u32 l0 = raster_line(r);
    spin_ms(3);
    if (raster_line(r) == l0) {
        rr_skip(r, "the raster line does not move");
        return;
    }
    u32                      old      = rd(r, CRTC_GUI_TRIG_VLINE);
    static const u32         bits[3]  = { WAIT_CRTC_VLINE, WAIT_RE_CRTC_VLINE, WAIT_FE_CRTC_VLINE };
    static const char *const names[3] = { "VLINE on", "rising edge", "falling edge" };
    for (u32 k = 0; k < 3; k++) {
        char what[80];
        u32  start = (raster_line(r) + 120) % 340, end = start + 40, from = k == 2 ? end : start;
        wr(r, CRTC_GUI_TRIG_VLINE, (end << 16) | start);
        wr(r, SCRATCH(2), 0);
        rr_pkt0_one(r, WAIT_UNTIL, bits[k]);
        rr_pkt0_one(r, SCRATCH(2), MK(0x300 + k));
        rr_cp_kick(r);
        u32 early = rd(r, SCRATCH(2));
        int ok    = poll_eq(r, SCRATCH(2), MK(0x300 + k), 100);
        u32 at    = raster_line(r);
        rr_note(r, "%s: window %u-%u, landed at line %u", names[k], start, end, at);
        rr_sprintf(what, sizeof(what), "%s: held before the window", names[k]);
        rr_check(r, what, 0, early);
        rr_sprintf(what, sizeof(what), "%s: released", names[k]);
        rr_check(r, what, 1, ok);
        rr_sprintf(what, sizeof(what), "%s: at the window's line (%u to %u + 30)", names[k], from, from);
        rr_check(r, what, 1, ((at - from) & 0xfff) <= 30);
        if (!ok)
            core_recover(r);
    }
    wr(r, CRTC_GUI_TRIG_VLINE, old);
    core_recover(r);
}

static void
wait_cmdfifo(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-cmdfifo",
                 "M6 RRG p. 2-83: WAIT_CMDFIFO (10) holds until CMDFIFO_ENTRIES [26:20] entries wait behind it (DDX and "
                 "Linux headers: [16:10])"))
        return;
    if (!core_on(r))
        return;
    wr(r, SCRATCH(2), 0);
    rr_pkt0_one(r, WAIT_UNTIL, (32u << 20) | WAIT_CMDFIFO);
    rr_pkt0_one(r, SCRATCH(2), MK(1));
    rr_cp_kick(r);
    spin_ms(2);
    /* CMDFIFO_ENTRIES is at [26:20] in the M6 and Rage 128 RRGs; the headers' shift 10 would put it over
       WAIT_CMDFIFO itself and the waits they define at bits 11 and 13 to 16. But no source says how the CP's own
       writes fill the command FIFO (the entries a type-3 packet takes, their order against the host's), so whether
       this wait holds the stream is reported, not checked. */
    rr_info(r, "one write behind a wait for 32 entries: SCRATCH_REG2 (0: held)", rd(r, SCRATCH(2)));
    for (u32 i = 0; i < 48; i++)
        rr_pkt0_one(r, SCRATCH(4), i);
    rr_cp_kick(r);
    rr_check(r, "48 more writes: released", 1, poll_eq(r, SCRATCH(2), MK(1), 100));
    core_recover(r);
}

static void
wait_ov0(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-ov0",
                 "M6 RRG pp. 2-82, 2-228: WAIT_OV0_FLIP (11) stalls while OV0_SURFACE_IS_FREE is low, a level only an "
                 "unlock with STALL_GUI_UNTIL_FLIP takes low, so with none it does not stall; WAIT_OV0_SLICEDONE (12): "
                 "the guide gives no level for an idle overlay"))
        return;
    static const u32 bits[2] = { WAIT_OV0_FLIP, WAIT_OV0_SLICEDONE };
    rr_note(r, "OV0_SCALE_CNTL %x (bit 30 OV0_OVERLAY_EN)", rd(r, OV0_SCALE_CNTL));
    for (u32 k = 0; k < 2; k++) {
        if (!core_on(r))
            return;
        wr(r, SCRATCH(2), 0);
        rr_pkt0_one(r, WAIT_UNTIL, bits[k]);
        rr_pkt0_one(r, SCRATCH(2), MK(0x310 + k));
        rr_cp_kick(r);
        u32 landed = (u32) poll_eq(r, SCRATCH(2), MK(0x310 + k), 50);
        if (k)
            rr_info(r, "WAIT_OV0_SLICEDONE: the write behind it landed", landed);
        else
            rr_check(r, "WAIT_OV0_FLIP with no stall asked for: the write behind it lands", 1, landed);
        core_recover(r);
    }
}

/* CPU writes: CRTC_OFFSET (a flip pending), WAIT_UNTIL WAIT_CRTC_PFLIP, then n scratch writes queued behind it.
   RBBM_STATUS just after; tried four times while vertical sync came first (CMDFIFO_AVAIL back at 40h). */
static u32
cpu_stall(rr *r, u32 n)
{
    u32 st = 0;
    for (int tries = 0; tries < 4; tries++) {
        wr(r, CRTC_OFFSET, crtc_offset(r));
        wr(r, WAIT_UNTIL, WAIT_CRTC_PFLIP);
        for (u32 i = 0; i < n; i++)
            wr(r, SCRATCH(2), MK(0x320 + i));
        st = rd(r, RBBM_STATUS);
        if ((st & CMDFIFO_AVAIL) != 0x40)
            break;
        spin_ms(20);
    }
    rr_note(r, "RBBM_STATUS behind the wait %x", st);
    return st;
}

static void
wait_cpu(rr *r)
{
    if (!rr_case(r, "rreg-cp-wait-cpu",
                 "M6 RRG p. 2-82: a WAIT_UNTIL written by the CPU stalls at the bottom of the command FIFO; later writes "
                 "queue behind it"))
        return;
    rr_cp_stop(r);
    wr(r, SCRATCH(2), 0);
    u32 st = cpu_stall(r, 1);
    rr_check_mask(r, "the FIFO not empty: GUI_ACTIVE", GUI_ACTIVE, GUI_ACTIVE, st);
    rr_check(r, "the write behind it waits: CMDFIFO_AVAIL below 40h", 1, (st & CMDFIFO_AVAIL) < 0x40);
    rr_check(r, "it lands after vertical sync", 1, poll_eq(r, SCRATCH(2), MK(0x320), 100));
    wr(r, WAIT_UNTIL, 0);
    core_recover(r);
}

static void
cmdfifo_avail(rr *r)
{
    if (!rr_case(r, "rreg-cp-cmdfifo-avail",
                 "M6 RRG p. 2-79: RBBM_STATUS CMDFIFO_AVAIL [6:0], the free command FIFO entries, 40h when empty"))
        return;
    rr_cp_stop(r);
    rr_idle(r, 2000);
    rr_check_mask(r, "empty: 40h", CMDFIFO_AVAIL, 0x40, rd(r, RBBM_STATUS));
    u32 st = cpu_stall(r, 8);
    rr_check(r, "a stalled wait and 8 writes behind it: at most 38h free", 1, (st & CMDFIFO_AVAIL) <= 0x38);
    poll_eq(r, SCRATCH(2), MK(0x327), 100);
    rr_check_mask(r, "drained: 40h", CMDFIFO_AVAIL, 0x40, rd(r, RBBM_STATUS));
    wr(r, WAIT_UNTIL, 0);
    core_recover(r);
}

static void
ib_cpu_held(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib-cpu-held", "model: an IB started by a CPU write while the stream is held does not run"))
        return;
    if (!core_on(r))
        return;
    wr(r, SCRATCH(4), SENTINEL);
    u32 body[2] = { RR_PKT0(SCRATCH(4), 1), MK(4) };
    u32 mc      = ib_vram(r, body, 2);
    if (!hold(r, WAIT_CRTC_PFLIP, MK(1), 0)) {
        rr_skip(r, "the stream was never seen held");
        return;
    }
    wr(r, CP_IB_BASE, mc);
    wr(r, CP_IB_BUFSZ, 2);
    spin_ms(1);
    rr_check(r, "held: the CPU's IB did not run", SENTINEL, rd(r, SCRATCH(4)));
    released(r, MK(1));
    rr_cp_wait(r, 2000);
    rr_check(r, "released: still not run", SENTINEL, rd(r, SCRATCH(4)));
    core_recover(r);
}

static void
ib_short_body(rr *r)
{
    if (!rr_case(r, "rreg-cp-ib-short-body", "model: a type-3 body cut short by the IB's end runs with the dwords present"))
        return;
    if (!core_on(r))
        return;
    rr_surf s = rr_surface(r, 64, 16, 4, 64);
    rr_clear(r, &s, 0);
    u32 b[10], n = 0;
    b[n++] = RR_PKT3(0x9a, 9);
    n += fill_body(r, &s, 0x00f0f0f0u, 0, b + 1);
    b[n++] = 0;
    b[n++] = (8u << 16) | 8u; /* rectangle 1 */
    /* rectangle 2's two dwords are not in the IB: the ring's next dwords follow, type-2 shaped values */
    scratch_clear(r);
    u32 mc = ib_vram(r, b, n);
    rr_emit(r, 0x000101ceu);
    rr_emit(r, mc);
    rr_emit(r, n);
    for (u32 i = 0; i < 3; i++) {
        rr_emit(r, RR_PKT0(SCRATCH(2 + i), 1));
        rr_emit(r, 0x80000001u + i);
    }
    int ok = rr_cp_wait(r, 2000);
    rr_flush_idle(r);
    rr_note(r, "the chip's behaviour is unknown; the model runs the packet with the dwords present");
    rr_info(r, "rectangle 1's pixel", rr_px(r, &s, 4, 4));
    rr_info(r, "SCRATCH_REG2 (80000001h if the ring went on as packets)", rd(r, SCRATCH(2)));
    rr_info(r, "SCRATCH_REG3", rd(r, SCRATCH(3)));
    rr_info(r, "SCRATCH_REG4", rd(r, SCRATCH(4)));
    rr_info(r, "the ring read to its end", ok);
    core_recover(r);
}

static void
csq_reserved(rr *r)
{
    if (!rr_case(r, "rreg-cp-csq-reserved", "M6 RRG p. 2-129: CSQ_MODE 9-14 reserved"))
        return;
    rr_note(r, "the RRG gives reserved modes no behaviour: the read-back and whether the ring ran are logged");
    cr q;
    cr_vram(r, &q, 256);
    for (u32 m = 9; m <= 14; m++) {
        char what[48];
        scratch_clear(r);
        cr_start(r, &q, RB_BLKSZ(9) | MAX_FETCH(1) | RB_NO_UPDATE, m);
        cr_pkt0(&q, SCRATCH(2), MK(m));
        cr_kick(r, &q);
        spin_ms(2);
        rr_sprintf(what, sizeof(what), "mode %u: CSQ_MODE read back", m);
        rr_info(r, what, rd(r, CP_CSQ_CNTL) >> 28);
        rr_sprintf(what, sizeof(what), "mode %u: the ring ran", m);
        rr_info(r, what, rd(r, SCRATCH(2)) == MK(m));
        wr(r, CP_CSQ_CNTL, 0);
    }
    core_recover(r);
}

static void
me_step(rr *r)
{
    if (!rr_case(r, "rreg-cp-me-step",
                 "M6 RRG p. 2-130: ME_MODE 0 is single step, nothing free runs; each ME_STEP write runs one instruction"))
        return;
    cr q;
    cr_vram(r, &q, 256);
    scratch_clear(r);
    cr_plain(r, &q);
    wr(r, CP_ME_CNTL, 0);
    cr_pkt0(&q, SCRATCH(2), MK(1));
    cr_kick(r, &q);
    spin_ms(2);
    rr_check(r, "ME_MODE 0: the packet does not run", SENTINEL, rd(r, SCRATCH(2)));
    for (u32 i = 0; i < 4096 && rd(r, SCRATCH(2)) != MK(1); i++)
        wr(r, CP_ME_CNTL, ME_STEP);
    rr_note(r, "the RRG gives no instruction count a packet; 4096 steps at most");
    rr_check(r, "single steps run the packet", MK(1), rd(r, SCRATCH(2)));
    wr(r, CP_ME_CNTL, ME_MODE);
    cr_pkt0(&q, SCRATCH(3), MK(2));
    cr_kick(r, &q);
    rr_check(r, "ME_MODE 1: free running again", 1, poll_eq(r, SCRATCH(3), MK(2), 100));
    core_recover(r);
}

/* A type-3 opcode whose behaviour no source gives: header, body, then a fence; what happened is logged. */
static void
open_opcode(rr *r, u32 op, const u32 *body, u32 n)
{
    char what[64];
    if (!core_on(r))
        return;
    scratch_clear(r);
    rr_pkt3(r, op, n, body);
    rr_pkt0_one(r, SCRATCH(2), MK(op));
    rr_cp_kick(r);
    int ok = poll_eq(r, SCRATCH(2), MK(op), 100);
    rr_sprintf(what, sizeof(what), "%02Xh: the fence after it landed", op);
    rr_info(r, what, ok);
    rr_sprintf(what, sizeof(what), "%02Xh: SCRATCH_REG5 (a body dword run as a packet)", op);
    rr_info(r, what, rd(r, SCRATCH(5)));
    core_recover(r);
}

static void
op_unknown(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-unknown", "M6 RRG (silent), model: a type-3 opcode no source names"))
        return;
    rr_note(r, "the RRG does not say what an unknown opcode does");
    u32 b[4];
    decoys(b, 4);
    open_opcode(r, 0x7f, b, 4);
}

static void
op_24h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-24h", "Linux UMS (name only): 24h LOAD_MICROCODE, body unknown"))
        return;
    rr_note(r, "no source gives 24h's body: one dword of 0 is sent and the outcome logged");
    open_opcode(r, 0x24, (const u32[]) { 0 }, 1);
}

static void
op_26h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-26h",
                 "Linux UMS allow-list: 26h WAIT_FOR_IDLE, COUNT + 1 dwords, meaning unknown"))
        return;
    if (!core_on(r))
        return;
    scratch_clear(r);
    rr_pkt3(r, 0x26, 1, (const u32[]) { 0 });
    rr_pkt0_one(r, SCRATCH(2), MK(0x26));
    rr_cp_kick(r);
    rr_check(r, "consumed with its COUNT + 1 dwords; the stream goes on", 1, poll_eq(r, SCRATCH(2), MK(0x26), 100));
    rr_check(r, "nothing in it ran as a packet", SENTINEL, rd(r, SCRATCH(5)));
    core_recover(r);
}

static void
op_30h(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-30h", "Linux UMS (name only): 30h MPEG_IDCT_MACROBLOCK; no driver sends it"))
        return;
    rr_note(r, "no source gives 30h's body: one dword of 0 is sent and the outcome logged");
    open_opcode(r, 0x30, (const u32[]) { 0 }, 1);
}

static void
op_r200(rr *r)
{
    if (!rr_case(r, "rreg-cp-op-r200",
                 "Linux UMS: 33h-37h (INDX_BUFFER, 3D_DRAW_*_2, 3D_CLEAR_HIZ) are R200 microcode's"))
        return;
    rr_note(r, "the R100's behaviour on these is unknown: each with a three-dword body, the outcome logged");
    u32 b[3] = { 0, 0, 0 };
    for (u32 op = 0x33; op <= 0x37; op++)
        open_opcode(r, op, b, 3);
}

static void
pio_primary(rr *r)
{
    if (!rr_case(r, "rreg-cp-pio-primary",
                 "M6 RRG pp. 2-129, 2-133, X.org kdrive ati_dma.c: CSQ_MODE 1, dwords written to CP_CSQ_APER_PRIMARY "
                 "1000h + 4n run as the primary stream"))
        return;
    rr_cp_stop(r);
    scratch_clear(r);
    wr(r, CP_ME_CNTL, ME_MODE);
    wr(r, CP_CSQ_CNTL, CSQ_PRIPIO_INDDIS);
    u32 size = rd(r, CP_CSQ_CNTL) & 0xff;
    rr_note(r, "CP_CSQ_CNTL after mode 1: %x; CP_CSQ_STAT %x", rd(r, CP_CSQ_CNTL), rd(r, CP_CSQ_STAT));
    rr_check(r, "the primary queue has room (CSQ_CNT_PRIMARY not 0)", 1, size != 0);
    u32 dw[4] = { RR_PKT0(SCRATCH(2), 1), MK(1), RR_PKT0(SCRATCH(3), 1), MK(2) };
    for (u32 i = 0; i < 4; i++)
        wr(r, CP_CSQ_APER_PRIMARY + 4 * i, dw[i]);
    poll_eq(r, SCRATCH(3), MK(2), 100);
    rr_check(r, "PIO packet 1 ran", MK(1), rd(r, SCRATCH(2)));
    rr_check(r, "PIO packet 2 ran", MK(2), rd(r, SCRATCH(3)));
    rr_note(r, "an RV100 under ati-tests read CP_STAT 80000004h after PIO packets");
    rr_info(r, "CP_STAT after", rd(r, CP_STAT));
    /* kdrive's stop: ME_CNTL 0, CSQ 0, an engine reset */
    wr(r, CP_ME_CNTL, 0);
    wr(r, CP_CSQ_CNTL, 0);
    core_recover(r);
}

static void
pio_indirect(rr *r)
{
    if (!rr_case(r, "rreg-cp-pio-indirect",
                 "M6 RRG p. 2-133, R5xx guide (hint): CSQ_MODE 15, the indirect stream's dwords at CP_CSQ_APER_INDIRECT "
                 "1300h + 4n, CP_IB_BUFSZ written first"))
        return;
    rr_cp_stop(r);
    scratch_clear(r);
    wr(r, CP_ME_CNTL, ME_MODE);
    wr(r, CP_CSQ_CNTL, CSQ_MODE(15));
    u32 pri[2] = { RR_PKT0(CP_IB_BUFSZ, 1), 2 };
    for (u32 i = 0; i < 2; i++)
        wr(r, CP_CSQ_APER_PRIMARY + 4 * i, pri[i]);
    wr(r, CP_CSQ_APER_INDIRECT, RR_PKT0(SCRATCH(3), 1));
    wr(r, CP_CSQ_APER_INDIRECT + 4, MK(3));
    rr_check(r, "the indirect PIO packet ran", 1, poll_eq(r, SCRATCH(3), MK(3), 100));
    wr(r, CP_ME_CNTL, 0);
    wr(r, CP_CSQ_CNTL, 0);
    core_recover(r);
}

static void
engine_noclk(rr *r)
{
    if (!rr_case(r, "rreg-cp-engine-noclk",
                 "model (ati-radeon-cp.md, Timing): with no SCLK and MCLK from the PLLs (REF_DIV 0) ops take no time"))
        return;
    if (!core_on(r))
        return;
    u32 div = rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV);
    rr_pll_wr(r, PLL_M_SPLL_REF_FB_DIV, div & ~0xffu);
    rr_note(r, "M_SPLL_REF_FB_DIV %x, REF_DIV 0 for the case", div);
    rr_surf s = rr_surface(r, 1024, 512, 4, 64);
    emit_fill(r, &s, 0x00090909u, 120);
    u32 ms = timed(r, MK(0xf6));
    rr_pll_wr(r, PLL_M_SPLL_REF_FB_DIV, div);
    rr_note(r, "a 2D fill of %u bytes: %u ms", s.pitch * s.h * 120, ms);
    rr_check(r, "no engine time (at most 3 ms)", 1, ms <= 3);
    rr_check(r, "the PLL divider back", div, rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV));
    core_recover(r);
}

/* ======== the block ======== */

void
rr_cases_cp(rr *r)
{
    /* the ring */
    rb_cntl_mask(r);
    ring_base(r);
    ring_wrap(r);
    ring_bufsz_max(r);
    rptr_copy_blksz(r);
    buf_swap(r);
    buf_swap_vram(r);
    max_fetch(r);
    no_update(r);
    rptr_wr(r);
    rptr_copy(r);
    rptr_copy_swap(r);
    rptr_ro(r);
    wptr(r);
    partial_packet(r);
    ring_full(r);
    wptr_delay(r);
    run_triggers(r);
    /* indirect buffers */
    ib(r);
    ib_swap(r);
    ib_nested(r);
    ib_bufsz_last(r);
    /* the CSQ, CP status, the micro engine */
    csq_off(r);
    csq_ring_modes(r);
    csq_ib_modes(r);
    csq_counts(r);
    csq_stat(r);
    csq_mode_744(r);
    csq_data(r);
    cp_stat(r);
    cp_debug(r);
    me_cntl(r);
    me_stat(r);
    me_ram_load(r);
    me_ram_width(r);
    me_ram_read(r);
    microcode_images(r);
    ucode_build(r);
    ucode_rewrite(r);
    soft_reset_keep(r);
    /* scratch registers */
    scratch(r);
    scratch_copy(r);
    scratch_swap(r);
    scratch_cpu_copy(r);
    /* the RBBM */
    rbbm_cntl(r);
    rbbm_idle(r);
    rbbm_rq_bits(r);
    rbbm_stream_busy(r);
    rbbm_ev_busy(r);
    rbbm_engine_bits(r);
    rbbm_linux_bits(r);
    rbbm_cp_idle(r);
    cmdfifo_debug(r);
    /* synchronisation */
    wait_until(r);
    wait_pflip(r);
    wait_both_pflip(r);
    wait_dma(r);
    wait_idleclean(r);
    wait_readback(r);
    nqwait(r);
    isync_2d3d(r);
    isync_scratch(r);
    rb3d_flush(r);
    zcache_flush(r);
    hdp_invalidate(r);
    /* routes to memory */
    ring_vram(r);
    ring_gart(r);
    ring_agp(r);
    /* packets */
    type0(r);
    type0_index13(r);
    type0_one_reg(r);
    type1(r);
    type2(r);
    type3_max(r);
    op_10h(r);
    op_23h(r);
    op_25h(r);
    op_28h(r);
    op_29h(r);
    op_2ah(r);
    op_2fh(r);
    op_32h(r);
    /* engine time */
    engine_time(r);
    engine_pipes(r);
    engine_width(r);
    cp_hold(r);
    engine_time_3d(r);
    /* last: cases that can wedge the CP */
    soft_reset(r);
    reset_seq(r);
    wait_vline(r);
    wait_cmdfifo(r);
    wait_ov0(r);
    wait_cpu(r);
    cmdfifo_avail(r);
    ib_cpu_held(r);
    ib_short_body(r);
    csq_reserved(r);
    me_step(r);
    op_unknown(r);
    op_24h(r);
    op_26h(r);
    op_30h(r);
    op_r200(r);
    pio_primary(r);
    pio_indirect(r);
    engine_noclk(r);
}
