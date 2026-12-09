/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the command processor. It fetches PM4
 *          packets (vid_ati_pm4.c) from the ring buffer and from
 *          indirect buffers in the chip's address space
 *          (vid_ati_radeon_mc.c): a type-0 or type-1 packet writes
 *          registers, a type-3 packet is an engine's operation [1][2].
 *
 *          The ring holds 2^(RB_BUFSZ + 1) dwords from CP_RB_BASE. The
 *          host writes packets up to CP_RB_WPTR, the CP reads from
 *          CP_RB_RPTR and copies the read pointer to CP_RB_RPTR_ADDR
 *          after each block of 2^RB_BLKSZ qwords, unless RB_NO_UPDATE
 *          is set [1], and as the ring empties [4]. A type-0 write of
 *          CP_IB_BASE and CP_IB_BUFSZ runs an indirect buffer [3].
 *          CSQ_MODE turns each stream on, as a bus master or fed
 *          through the CSQ apertures, where each dword written goes on
 *          the stream's queue [5].
 *          The dwords behind a wait fill the stream's command stream
 *          queue, 7Fh dwords, and CP_CSQ_CNTL counts each queue's free
 *          dwords.
 *
 *          The CP runs at the write that gives it work: CP_RB_WPTR,
 *          CP_IB_BUFSZ, or CSQ_MODE, ME_MODE or SOFT_RESET_CP turning
 *          it on. CP_RB_WPTR_DELAY holds a CP_RB_WPTR write for its
 *          timer's SCLKs [1][2]; the drivers leave it 0. It runs whole
 *          packets; one whose last dword is not yet behind the write
 *          pointer waits for the next write, and
 *          one with a dword on the bus while the chip may not master it
 *          for the write that lets it (vid_ati_radeon_mc.c).
 *          Packets run as C code, not as the micro engine's code, which
 *          its RAM only keeps, as the Rage 128's CCE does. The micro
 *          engine single stepping (ME_MODE 0) runs a packet each ME_STEP
 *          (modeled), and the CP nothing while SOFT_RESET_CP holds it
 *          in reset; the reset drops the stream's wait and indirect
 *          buffer.
 *
 *          The microcode gives the packets their layout, and the builds
 *          the drivers load differ: under Catalyst 6.2's a SMALLTEXT
 *          glyph has one header, as on the Rage 128, and under ATI
 *          4.13.7189's two, the second with dX and dY swapped (Windows 98
 *          traces of both; each uploads all 256 entries). The build is
 *          told by the hash of the entries it uploads (vid_ati_pm4.c),
 *          looked up when a packet needs it after the RAM was written. A
 *          build not traced reads packets as Catalyst 6.2's does.
 *
 *          An engine draws a packet's op at once, and the CP waits
 *          before its next packet until the engines' time line says the
 *          op is done (vid_ati_radeon_engine.c): the read pointer, its
 *          copy and the scratch writes after it move at the engines'
 *          pace. RBBM_STATUS, CP_STAT and CP_ME_CNTL read the stream
 *          busy while it has packets left or is held, and the engines'
 *          blocks while their work lasts [1]. The host's writes go
 *          through the command FIFO (vid_ati_radeon_fifo.c), held only
 *          behind a write that stalls: CMDFIFO_AVAIL reads its free
 *          entries, 64 less the writes held.
 *          HIRQ_ON_RBB, the host's request on the register backbone,
 *          reads 1: real boards read 140h when idle
 *          (hardware-evidence.md), the read itself being such a request.
 *
 *          A WAIT_UNTIL the stream writes holds it, after that packet,
 *          until all its conditions are met [1], RBBM_STATUS reading
 *          ENG_EV_BUSY meanwhile; the ring and an indirect buffer go on
 *          where they stopped. The engines' idle conditions wait out
 *          their time; from the stream they are met by then, since the
 *          CP waits for the engines before every packet.
 *          WAIT_CRTC_PFLIP waits while a written CRTC_OFFSET
 *          is not yet taken (the display's radeon_cp_wait_check
 *          releases it); with ENG_DISPLAY_SELECT it is the second
 *          CRTC's, which is not modelled and counts as met. The VLINE
 *          conditions wait on CRTC_GUI_TRIG_VLINE's signal, which the
 *          display shows the stream at each line (radeon_cp_line).
 *          WAIT_OV0_FLIP waits while the overlay's OV0_SURFACE_IS_FREE
 *          is low, from an unlock with OV0_STALL_GUI_UNTIL_FLIP to the
 *          vertical blank that takes the fields [1] (the overlay's
 *          flip_high releases it). The DMA, overlay slice and external
 *          conditions are not modelled and count as met. A WAIT_UNTIL
 *          the host writes holds the command FIFO instead of the
 *          stream. A read gives 000FDBF1h, as boards read, not what was
 *          written.
 *          Windows XP's Direct3D driver starts each frame's indirect
 *          buffer with WAIT_CRTC_PFLIP after flipping from the ring:
 *          without the wait it clears and draws the buffer on show.
 *
 *          A write of SCRATCH_REG0 to SCRATCH_REG5 is copied to
 *          SCRATCH_ADDR + 4n when SCRATCH_UMSK's bit n is set [1]; the
 *          drivers poll the copies for their fences. CP_DEBUG, reserved
 *          for debug, keeps what is written and acts on nothing [1].
 *
 *          Catalyst 6.2's Windows 98 VXD sets the CP up in its PCI GART
 *          window at E4000000h: a 1 MB ring at E4100000h (CP_RB_CNTL
 *          80F11h), the read pointer copy at E4000020h, the scratch
 *          copies at E4000000h with SCRATCH_UMSK FFh, both streams bus
 *          master (CSQ_MODE 8) and ME_CNTL 401F0000h. It loads the micro
 *          engine's RAM, writes 1Ch to CP_RB_WPTR, and polls the copies.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: RBBM_CNTL (p.
 *              2-77), RBBM_SOFT_RESET and RBBM_STATUS (pp. 2-78 to
 *              2-79), ISYNC_CNTL (p. 2-80), WAIT_UNTIL (p. 2-82),
 *              CP_RB_CNTL to CP_STAT (pp. 2-126 to 2-134), SCRATCH_REG0
 *              (p. 2-132), OV0_REG_LOAD_CNTL (p. 2-228).
 *
 *          [2] Linux radeon driver, drivers/gpu/drm/radeon/r100.c
 *              r100_cp_init, r100_cp_load_microcode and (2.6.32)
 *              r100_cp_reset, and r100d.h.
 *
 *          [3] Linux radeon driver, drivers/gpu/drm/radeon/r100.c
 *              r100_ring_ib_execute.
 *
 *          [4] AMD, "Radeon R5xx Acceleration", revision 1.5: the
 *              command processor's read pointer copy (a hint for the
 *              R100).
 *
 *          [5] X.org kdrive, hw/kdrive/ati/ati_dma.c (xorg-server 1.4),
 *              ATIGetAvailPrimary: the CSQ in PIO mode on an R100.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/plat_unused.h>
#include "vid_ati_radeon.h"

#define RB_BUFSZ           0x0000003f /* CP_RB_CNTL */
#define RB_BLKSZ_SHIFT     8
#define RB_BUF_SWAP_SHIFT  16
#define RB_NO_UPDATE       0x08000000
#define RB_RPTR_WR_ENA     0x80000000
#define RB_CNTL_RW         0x880f3f3f /* RB_BUFSZ, RB_BLKSZ, BUF_SWAP, MAX_FETCH, RB_NO_UPDATE, RB_RPTR_WR_ENA */
#define RB_PTR             0x007fffff /* RPTR, WPTR, RPTR_WR and IB_BUFSZ: [22:0] */
#define RB_PTR_SWAP        0x00000003 /* CP_RB_RPTR_ADDR */
#define PRE_WRITE_TIMER    0x0fffffff /* CP_RB_WPTR_DELAY */
#define PRE_WRITE_LIMIT    28         /* [31:28] */
#define WAKE_MAX           0x7fffffff /* the processor cycles a timer is set for at most */
#define ADDR_DWORD         0xfffffffc
#define CSQ_MODE_SHIFT     28         /* CP_CSQ_CNTL */
#define CSQ_CNT_INDIRECT   8          /* CP_CSQ_CNTL: the indirect queue's count */
#define CSQ_ROOM           0x7f       /* the dwords a queue holds: CP_CSQ_CNTL's count when empty */
#define CSQ_PTR            0x7f       /* CP_CSQ_STAT's pointers wrap at a queue's 128 dwords */
#define ME_MODE            0x40000000 /* CP_ME_CNTL */
#define ME_CNTL_RW         0x401f0000 /* ME_STATMUX, ME_MODE */
#define ME_BUSY            0x20000000
#define ME_STEP            0x80000000
#define ME_RAM_HIGH        0x0000003f /* CP_ME_RAM_DATAH */
#define SCRATCH_REGS       6
#define SCRATCH_UMSK_RW    0x0003003f
#define SCRATCH_SWAP_SHIFT 16
#define SCRATCH_ADDR_RW    0xffffffe0
#define HIRQ_ON_RBB        0x00000100
#define RBBM_CNTL_RESET    0x0000000f /* RB_SETTLE */
#define RBBM_CNTL_RW       0xffe2777f /* RB_SETTLE, the ABORTCLKS_*, CPQ_DATA_SWAP, the NO_ABORT_* */
#define SOFT_RESET_RW      0x00001fff /* SOFT_RESET_CP to SOFT_RESET_CG */
#define SOFT_RESET_CP      0x00000001
#define CP_BUSY            0xc0000000 /* CP_STAT: CP_BUSY, CMDSTRM_BUSY */
#define CSQ_PRIMARY_BUSY   0x00000800 /* CP_STAT */
#define CSQ_INDIRECT_BUSY  0x00001000
#define RBBM_BUSY          0x80010000 /* RBBM_STATUS: GUI_ACTIVE, CP_CMDSTRM_BUSY */
#define GUI_ACTIVE         0x80000000
#define ENG_EV_BUSY        0x00008000
#define WAIT_UNTIL_RW      0xc7ffdfff
#define WAIT_UNTIL_READ    0x000fdbf1 /* what RV100 and M6 boards read */
#define WAIT_CRTC_PFLIP    0x00000001
#define WAIT_RE_CRTC_VLINE 0x00000002
#define WAIT_FE_CRTC_VLINE 0x00000004
#define WAIT_CRTC_VLINE    0x00000008
#define WAIT_OV0_FLIP      0x00000800
#define WAIT_VLINES        0x0000000e
#define WAIT_2D_IDLE       0x00004000
#define WAIT_3D_IDLE       0x00008000
#define WAIT_2D_IDLECLEAN  0x00010000
#define WAIT_3D_IDLECLEAN  0x00020000
#define WAIT_BOTH_PFLIP    0x40000000 /* WAIT_BOTH_CRTC_PFLIP */
#define ENG_DISPLAY_SELECT 0x80000000 /* the second CRTC's PFLIP and VLINE */
#define ISYNC_CNTL_RW      0x0000003f

/* CSQ_MODE's streams: 2, 4, 6 and 8 fetch the ring as a bus master, 3
   to 8 the indirect buffers [1]. */
static int
ring_on(unsigned mode)
{
    return (mode == 2) || (mode == 4) || (mode == 6) || (mode == 8);
}

/* The streams fed by PIO through the CSQ apertures: the primary in modes
   1, 3, 5, 7 and 15, the indirect in 15 [1]. */
static int
primary_pio_on(unsigned mode)
{
    return (mode == 1) || (mode == 3) || (mode == 5) || (mode == 7) || (mode == 15);
}

static int
indirect_pio_on(unsigned mode)
{
    return mode == 15;
}

/* The queues CSQ_MODE turns on, by bus master or PIO: the primary in
   every mode but 0, the indirect in 3 to 8 and 15 [1]. */
static int
primary_queue_on(unsigned mode)
{
    return (mode != 0) && ((mode <= 8) || (mode == 15));
}

static int
indirect_queue_on(unsigned mode)
{
    return ((mode >= 3) && (mode <= 8)) || (mode == 15);
}

static unsigned
csq_mode(const radeon_t *dev)
{
    return ati_regs_stored(&dev->regs, RADEON_CP_CSQ_CNTL) >> CSQ_MODE_SHIFT;
}

/* Whether CSQ_MODE has the stream on selects, and SOFT_RESET_CP does not
   hold the CP in reset [1]. */
static int
stream_on(const radeon_t *dev, int (*on)(unsigned mode))
{
    return on(csq_mode(dev)) && !(ati_regs_stored(&dev->regs, RADEON_RBBM_SOFT_RESET) & SOFT_RESET_CP);
}

/* Whether the micro engine runs the stream free: ME_MODE 1 [1]. */
static int
cp_on(const radeon_t *dev, int (*on)(unsigned mode))
{
    return (ati_regs_stored(&dev->regs, RADEON_CP_ME_CNTL) & ME_MODE) && stream_on(dev, on);
}

static void
put_dword(radeon_t *dev, uint32_t addr, uint32_t v, unsigned swap)
{
    v = radeon_mc_swap(v, swap);
    radeon_mc_write(dev, addr, (const uint8_t *) &v, 4);
}

#define STREAM_AHEAD 256 /* the most dwords a memory stream fetches at once */

/* A run of dwords the CP fetches: the ring, wrapping at its size, or an
   indirect buffer; or a queue's PIO dwords. */
typedef struct stream_t {
    radeon_t       *dev;
    uint32_t        base;       /* dword 0's address */
    uint32_t        mask;       /* where the dword index wraps */
    uint32_t        pos;        /* the next dword */
    uint32_t        end;        /* the write pointer, or the buffer's length */
    unsigned        swap;       /* BUF_SWAP, for dwords in system memory */
    const uint32_t *pio;        /* a queue's PIO dwords, by pos modulo 128; NULL: memory */
    uint32_t        packet_end; /* where the packet fetched ends; at its start until its header is read */
    uint32_t        ahead_pos;  /* the first dword fetched */
    uint32_t        ahead_n;    /* how many */
    uint32_t        ahead[STREAM_AHEAD];
} stream_t;

/* A memory stream's dwords from pos in one read, each packet's as it
   starts (packet_dwords): the header alone, then the rest of the packet,
   to the ring's wrap or STREAM_AHEAD at most. BUF_SWAP swaps only a
   buffer in system memory [1]: a dword from video memory comes as it
   is. */
static void
stream_fetch(stream_t *s, uint32_t pos)
{
    const uint32_t i    = pos & s->mask;
    const uint32_t addr = s->base + (i << 2);
    const uint32_t n    = MIN(MIN(STREAM_AHEAD - 1, s->mask - i) + 1, MAX((s->packet_end - pos) & s->mask, 1));
    uint32_t       vram;

    radeon_mc_read(s->dev, addr, (uint8_t *) s->ahead, n << 2);
    for (uint32_t k = 0; s->swap && (k < n); k++)
        if (!radeon_mc_vram(s->dev, addr + (k << 2), &vram))
            s->ahead[k] = radeon_mc_swap(s->ahead[k], s->swap);
    s->ahead_pos = pos;
    s->ahead_n   = n;
}

static uint32_t
stream_dword(stream_t *s, uint32_t pos)
{
    if (s->pio)
        return s->pio[pos & CSQ_PTR];
    if (((pos - s->ahead_pos) & s->mask) >= s->ahead_n)
        stream_fetch(s, pos);
    return s->ahead[(pos - s->ahead_pos) & s->mask];
}

/* Whether n dwords of a memory stream from pos wait on the bus while the
   chip may not master it (vid_ati_radeon_mc.c). */
static int
stream_held(const stream_t *s, uint32_t pos, uint32_t n)
{
    if (s->pio)
        return 0;
    while (n) {
        const uint32_t i   = pos & s->mask;
        const uint32_t run = MIN(n - 1, s->mask - i) + 1;

        if (radeon_mc_held(s->dev, s->base + (i << 2), run << 2))
            return 1;
        pos += run;
        n -= run;
    }
    return 0;
}

/* The dwords of the packet at the stream's position; 0 while they wait
   on the bus: the CP fetches no packet it cannot fetch whole, and goes
   on when bus mastering opens (radeon_cp_wait_check). */
static uint32_t
packet_dwords(stream_t *s)
{
    uint32_t size;

    s->packet_end = s->pos;
    if (stream_held(s, s->pos, 1))
        return 0;
    size          = ati_pm4_size(stream_dword(s, s->pos));
    s->packet_end = (s->pos + size) & s->mask;
    return stream_held(s, s->pos, size) ? 0 : size;
}

static ati_pm4_got_t
stream_get(void *priv, uint32_t *val)
{
    stream_t *s = (stream_t *) priv;

    if (s->pos == s->end)
        return ATI_PM4_END;
    *val = stream_dword(s, s->pos);
    if (!s->pio)
        ati_trace_access(&s->dev->trace, ATI_TRACE_CP, 0, s->base + ((s->pos & s->mask) << 2), 4, *val, 0);
    s->pos = (s->pos + 1) & s->mask;
    return ATI_PM4_GOT;
}

/* The engines' WAIT_UNTIL conditions: an engine idle and, as the model
   keeps no destination caches, clean [1]. */
static const struct {
    uint32_t wait;   /* the conditions */
    uint32_t blocks; /* RBBM_STATUS's busy bits they wait out */
} engine_waits[] = {
    { WAIT_2D_IDLE | WAIT_2D_IDLECLEAN, RADEON_ENGINE_2D },
    { WAIT_3D_IDLE | WAIT_3D_IDLECLEAN, RADEON_ENGINE_3D },
};

/* The conditions of wait not met yet, all looked at together [1]: the
   first CRTC's pending flip, its VLINE signal on, or rising or falling
   since the waiter last looked; the overlay's OV0_SURFACE_IS_FREE low, a
   level, not an edge; and the engines' work. An engine condition not
   met has the engines look again when the work is done.
   ENG_DISPLAY_SELECT's second CRTC is not modelled: its conditions are
   met. */
uint32_t
radeon_cp_wait_unmet(radeon_t *dev, uint32_t wait, int *vline)
{
    const uint32_t flips = wait & (WAIT_CRTC_PFLIP | WAIT_BOTH_PFLIP);
    const int      crtc1 = !(wait & ENG_DISPLAY_SELECT);
    const int      was   = *vline;
    const int      now   = radeon_display_vline(dev);
    const uint32_t busy  = radeon_engine_status(dev);
    uint32_t       unmet = 0;

    if (((wait & WAIT_BOTH_PFLIP) || ((wait & WAIT_CRTC_PFLIP) && crtc1)) && radeon_display_flip_pending(dev))
        unmet |= flips;
    if (crtc1) {
        unmet |= ((wait & WAIT_CRTC_VLINE) && !now) ? WAIT_CRTC_VLINE : 0;
        unmet |= ((wait & WAIT_RE_CRTC_VLINE) && !(now && !was)) ? WAIT_RE_CRTC_VLINE : 0;
        unmet |= ((wait & WAIT_FE_CRTC_VLINE) && !(was && !now)) ? WAIT_FE_CRTC_VLINE : 0;
    }
    *vline = now;
    if ((wait & WAIT_OV0_FLIP) && !ati_ov0_surface_free(&dev->ov0))
        unmet |= WAIT_OV0_FLIP;
    for (size_t i = 0; i < (sizeof(engine_waits) / sizeof(engine_waits[0])); i++) {
        if ((wait & engine_waits[i].wait) && (busy & engine_waits[i].blocks)) {
            unmet |= wait & engine_waits[i].wait;
            radeon_engine_wake(dev);
        }
    }
    return unmet;
}

static void
cp_reg_write(void *priv, uint32_t reg, uint32_t val)
{
    radeon_t *dev = (radeon_t *) priv;

    ati_regs_write(&dev->regs, ATI_TRACE_ENGINE, reg, val, 0xffffffff);
    if (reg == RADEON_WAIT_UNTIL) {
        dev->cp.vline = radeon_display_vline(dev);
        dev->cp.wait  = radeon_cp_wait_unmet(dev, ati_regs_stored(&dev->regs, RADEON_WAIT_UNTIL), &dev->cp.vline);
    }
}

/* Whether the stream stops before its next packet: at a wait, or for
   engines still busy with what it gave them, which wake it when they are
   done. */
static int
stalled(radeon_t *dev)
{
    if (dev->cp.wait)
        return 1;
    if (!radeon_engine_busy(dev))
        return 0;
    radeon_engine_wake(dev);
    return 1;
}

/* A type-3 packet runs on the engine it is for: the 3D engine
   (vid_ati_radeon_3d.c), the MPEG-2 engine (vid_ati_radeon_mpeg.c), else
   the 2D engine (vid_ati_radeon_2d.c). */
static void
cp_packet3(void *priv, uint32_t hdr, const uint32_t *pl, uint32_t n)
{
    radeon_t *dev = (radeon_t *) priv;

    if (!radeon_3d_packet3(dev, hdr, pl, n) && !radeon_mpeg_packet3(dev, hdr, pl, n))
        radeon_2d_packet3(dev, hdr, pl, n);
}

/* BASE_INDEX is [12:0] on the R100 (r100d.h: PACKET0 and
   R100_CP_PACKET0_GET_REG). */
static const ati_pm4_ops_t cp_ops = {
    .reg_write   = cp_reg_write,
    .type3_count = NULL,
    .packet3     = cp_packet3,
    .t0_reg      = 0x1fff
};

/* Dwords the bus master fetched and the micro engine took pass through
   their stream's queue, which has one read and one write pointer however
   it is fed [1]: both move, so that a PIO mode after them finds the queue
   empty. */
static void
csq_fetched(radeon_t *dev, unsigned n, uint32_t dwords)
{
    dev->cp.pio[n].put += dwords;
    dev->cp.csq_taken[n] += dwords;
}

/* The indirect buffer's packets from where it is, to its end or to a
   wait. Fed by PIO, its dwords are the indirect queue's from ib.base on,
   and a packet whose last dword has not come yet waits for it. */
static void
ib_go(radeon_t *dev)
{
    const int           pio = indirect_pio_on(csq_mode(dev));
    const uint32_t      at  = pio ? dev->cp.ib.base : 0;
    stream_t            s   = { .dev  = dev,
                                .base = pio ? 0 : dev->cp.ib.base,
                                .mask = 0xffffffff,
                                .pos  = at + dev->cp.ib.pos,
                                .end  = at + dev->cp.ib.end,
                                .swap = dev->cp.ib.swap,
                                .pio  = pio ? dev->cp.pio[1].q : NULL };
    const ati_pm4_src_t src = { stream_get, &s };
    const uint32_t      end = s.end;
    uint32_t            hdr = 0;

    if (pio)
        s.end = MIN(end, dev->cp.pio[1].put);
    dev->cp.ib_busy = 1;
    while (!stalled(dev) && (s.pos != s.end)) {
        const uint32_t size = packet_dwords(&s);

        if (!size || ((s.end != end) && (size > (s.end - s.pos))))
            break;
        (void) stream_get(&s, &hdr);
        ati_pm4_packet(&cp_ops, dev, &src, hdr, dev->cp.pl, RADEON_CP_PAYLOAD);
    }
    if (pio)
        dev->cp.csq_taken[1] += s.pos - at - dev->cp.ib.pos;
    else
        csq_fetched(dev, 1, s.pos - dev->cp.ib.pos);
    dev->cp.ib.pos  = s.pos - at;
    dev->cp.ib.held = dev->cp.ib.pos != dev->cp.ib.end;
    dev->cp.ib_busy = 0;
}

/* The indirect buffer CP_IB_BASE and CP_IB_BUFSZ give. One started from
   inside another is not run (modeled: the R100 has one indirect level),
   nor one the CPU starts while the stream is held. While the micro engine
   single steps, only the ring packet a step runs starts one. */
static void
ib_run(radeon_t *dev)
{
    if (dev->cp.ib_busy || dev->cp.wait || dev->cp.ib.held || !stream_on(dev, indirect_queue_on))
        return;
    if (!cp_on(dev, indirect_queue_on) && !dev->cp.ring_busy)
        return;
    if (indirect_pio_on(csq_mode(dev))) {
        dev->cp.ib.base = dev->cp.csq_taken[1];
        dev->cp.ib.swap = 0;
    } else {
        dev->cp.ib.base = ati_regs_stored(&dev->regs, RADEON_CP_IB_BASE) & ADDR_DWORD;
        dev->cp.ib.swap = (ati_regs_stored(&dev->regs, RADEON_CP_RB_CNTL) >> RB_BUF_SWAP_SHIFT) & 3;
    }
    dev->cp.ib.pos = 0;
    dev->cp.ib.end = ati_regs_stored(&dev->regs, RADEON_CP_IB_BUFSZ) & RB_PTR;
    ib_go(dev);
}

/* Whether the stream is held at a wait, or an indirect buffer is. */
static int
held(const radeon_t *dev)
{
    return dev->cp.wait || dev->cp.ib.held;
}

/* Whether the stream has packets it has not run: held, or the ring's or
   the primary queue's PIO dwords. */
static int
stream_busy(const radeon_t *dev)
{
    return held(dev) || (cp_on(dev, ring_on) && (dev->cp.rptr != dev->cp.wptr))
        || (cp_on(dev, primary_pio_on) && (dev->cp.pio[0].put != dev->cp.csq_taken[0]));
}

/* Where the ring's dword index wraps: RB_PTR at most. */
static uint32_t
ring_mask(const radeon_t *dev)
{
    return (2u << MIN(ati_regs_stored(&dev->regs, RADEON_CP_RB_CNTL) & RB_BUFSZ, 22u)) - 1;
}

/* The dwords the queues hold: those fetched and not yet run, up to a
   queue's room. The model fetches as it runs, so dwords wait in a queue
   only while the stream waits, at a WAIT_UNTIL or for the engines; the
   rest of a packet whose last dword has not come is the micro engine's,
   which takes each as it comes. PIO dwords wait in the queue until the
   micro engine takes them. */
static uint32_t
csq_primary_dwords(radeon_t *dev)
{
    if (stream_on(dev, primary_pio_on))
        return dev->cp.pio[0].put - dev->cp.csq_taken[0];
    if (!cp_on(dev, ring_on) || !(held(dev) || radeon_engine_busy(dev)))
        return 0;
    return MIN((dev->cp.wptr - dev->cp.rptr) & ring_mask(dev), CSQ_ROOM);
}

static uint32_t
csq_indirect_dwords(const radeon_t *dev)
{
    if (stream_on(dev, indirect_pio_on))
        return dev->cp.pio[1].put - dev->cp.csq_taken[1];
    return dev->cp.ib.held ? MIN(dev->cp.ib.end - dev->cp.ib.pos, CSQ_ROOM) : 0;
}

/* The read pointer's copy, written as each block of 2^RB_BLKSZ qwords
   is read [1] and when the ring empties [4]; between, it keeps what was
   written. from is where the run began. */
static void
rptr_copy(radeon_t *dev, uint32_t cntl, uint32_t from)
{
    const uint32_t at    = ati_regs_stored(&dev->regs, RADEON_CP_RB_RPTR_ADDR);
    const uint32_t block = (2u << MIN((cntl >> RB_BLKSZ_SHIFT) & RB_BUFSZ, 22u)) - 1;

    if (cntl & RB_NO_UPDATE)
        return;
    if (!((dev->cp.wptr - dev->cp.rptr) & ring_mask(dev)))
        put_dword(dev, at & ADDR_DWORD, dev->cp.rptr, at & RB_PTR_SWAP);
    else if ((from & ~block) != (dev->cp.rptr & ~block))
        put_dword(dev, at & ADDR_DWORD, dev->cp.rptr & ~block, at & RB_PTR_SWAP);
}

/* Up to packets of the ring's whole packets before the write pointer,
   then the read pointer's copy. A WPTR write from a packet the ring runs
   is taken up by the same run. */
static void
ring_go(radeon_t *dev, unsigned packets)
{
    stream_t            s    = { .dev = dev };
    const ati_pm4_src_t src  = { stream_get, &s };
    const uint32_t      from = dev->cp.rptr;
    uint32_t            cntl = ati_regs_stored(&dev->regs, RADEON_CP_RB_CNTL);

    if (dev->cp.ring_busy || held(dev))
        return;
    dev->cp.ring_busy = 1;
    for (unsigned n = 0; n < packets; n++) {
        uint32_t hdr;
        uint32_t size;

        cntl = ati_regs_stored(&dev->regs, RADEON_CP_RB_CNTL);
        if (dev->cp.ib.held || stalled(dev))
            break;
        s.base = ati_regs_stored(&dev->regs, RADEON_CP_RB_BASE) & ADDR_DWORD;
        s.mask = ring_mask(dev);
        s.swap = (cntl >> RB_BUF_SWAP_SHIFT) & 3;
        s.pos  = dev->cp.rptr & s.mask;
        s.end  = dev->cp.wptr & s.mask;
        if (s.pos == s.end)
            break;
        size = packet_dwords(&s);
        if (!size || (size > ((s.end - s.pos) & s.mask)))
            break;
        (void) stream_get(&s, &hdr);
        ati_pm4_packet(&cp_ops, dev, &src, hdr, dev->cp.pl, RADEON_CP_PAYLOAD);
        dev->cp.rptr = (dev->cp.rptr + size) & s.mask;
        csq_fetched(dev, 0, size);
    }
    dev->cp.ring_busy = 0;
    rptr_copy(dev, cntl, from);
}

/* Up to packets of the primary queue's whole PIO packets. */
static void
pio_go(radeon_t *dev, unsigned packets)
{
    stream_t            s   = { .dev = dev, .mask = 0xffffffff, .pio = dev->cp.pio[0].q };
    const ati_pm4_src_t src = { stream_get, &s };

    if (dev->cp.ring_busy || held(dev))
        return;
    dev->cp.ring_busy = 1;
    for (unsigned n = 0; (n < packets) && !dev->cp.ib.held && !stalled(dev); n++) {
        uint32_t hdr = 0;
        uint32_t size;

        s.pos = dev->cp.csq_taken[0];
        s.end = dev->cp.pio[0].put;
        if ((s.pos == s.end) || ((size = ati_pm4_size(stream_dword(&s, s.pos))) > (s.end - s.pos)))
            break;
        (void) stream_get(&s, &hdr);
        ati_pm4_packet(&cp_ops, dev, &src, hdr, dev->cp.pl, RADEON_CP_PAYLOAD);
        dev->cp.csq_taken[0] += size;
    }
    dev->cp.ring_busy = 0;
}

/* Up to packets of the primary stream: the ring, or the primary queue's
   PIO dwords. */
static void
primary_go(radeon_t *dev, unsigned packets)
{
    if (stream_on(dev, ring_on))
        ring_go(dev, packets);
    else if (stream_on(dev, primary_pio_on))
        pio_go(dev, packets);
}

/* The primary stream while the micro engine runs free. */
static void
ring_run(radeon_t *dev)
{
    if (ati_regs_stored(&dev->regs, RADEON_CP_ME_CNTL) & ME_MODE)
        primary_go(dev, UINT_MAX);
}

/* An ME_STEP write with ME_MODE 0 steps the micro engine one
   instruction [1]. The model's runs packets, not instructions: a step
   runs the primary stream's next packet. */
static void
me_step(radeon_t *dev)
{
    primary_go(dev, 1);
}

static int
cp_ring_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;

    *val = (off == RADEON_CP_RB_RPTR) ? dev->cp.rptr : dev->cp.wptr;
    return 1;
}

/* The last WPTR write takes effect, first moving the read pointer to
   CP_RB_RPTR_WR while RB_RPTR_WR_ENA is set [1]. */
static void
wptr_take(radeon_t *dev)
{
    dev->cp.wptr_held = 0;
    dev->cp.wptr      = dev->cp.wptr_written;
    if (ati_regs_stored(&dev->regs, RADEON_CP_RB_CNTL) & RB_RPTR_WR_ENA)
        dev->cp.rptr = ati_regs_stored(&dev->regs, RADEON_CP_RB_RPTR_WR);
    ring_run(dev);
}

/* At PRE_WRITE_TIMER's end, a whole processor cycle late at most. */
static void
wptr_wake(radeon_t *dev)
{
    const uint64_t due = ati_timeline_due(&dev->cp.wptr_line);

    timer_set_delay_u64(&dev->cp.wptr_timer, MIN((due + 255) >> 8, WAKE_MAX) << 32);
}

static void
wptr_timer_done(void *priv)
{
    radeon_t *dev = (radeon_t *) priv;

    if (!dev->cp.wptr_held)
        return;
    if (ati_timeline_busy(&dev->cp.wptr_line))
        wptr_wake(dev);
    else
        wptr_take(dev);
}

/* Whether CP_RB_WPTR_DELAY holds the WPTR write just made: for
   PRE_WRITE_TIMER clocks of SCLK, the CP's clock, each write starting the
   timer again, until a write passes PRE_WRITE_LIMIT writes while one is
   held, which takes effect at once [1]. Linux's r100_cp_init reads limit
   0 so: "force CP_RB_WPTR write if written more than one time before the
   delay expire" [2]. Timer 0, or SCLK stopped, holds nothing. */
static int
wptr_delayed(radeon_t *dev)
{
    const uint32_t delay = ati_regs_stored(&dev->regs, RADEON_CP_RB_WPTR_DELAY);
    const double   sclk  = radeon_engine_clock_hz(dev);

    if (!(delay & PRE_WRITE_TIMER) || (sclk <= 0.0) || (dev->cp.wptr_held > (delay >> PRE_WRITE_LIMIT)))
        return 0;
    dev->cp.wptr_held++;
    ati_timeline_reset(&dev->cp.wptr_line, 0);
    ati_timeline_add(&dev->cp.wptr_line, (double) (delay & PRE_WRITE_TIMER), sclk);
    wptr_wake(dev);
    return 1;
}

/* CP_RB_RPTR is read only; CP_RB_WPTR reads the write pointer in effect. */
static int
cp_ring_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    if (off == RADEON_CP_RB_WPTR) {
        dev->cp.wptr_written = ((dev->cp.wptr_written & ~mask) | (val & mask)) & RB_PTR;
        if (!wptr_delayed(dev))
            wptr_take(dev);
    }
    return 1;
}

static int
cp_stored_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    *val = ati_regs_stored(regs, off);
    return 1;
}

/* CP_CSQ_CNTL's counts: each queue's free dwords while CSQ_MODE has it
   on, 7Fh empty (40007F7Fh after mode 4 in RV100 and M6 dumps), 0 while
   off (ati-tests on an RV100). */
static int
cp_csq_cntl_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t      *dev  = (radeon_t *) regs->priv;
    const unsigned mode = csq_mode(dev);

    *val = ati_regs_stored(regs, off);
    if (primary_queue_on(mode))
        *val |= CSQ_ROOM - csq_primary_dwords(dev);
    if (indirect_queue_on(mode))
        *val |= (CSQ_ROOM - csq_indirect_dwords(dev)) << CSQ_CNT_INDIRECT;
    return 1;
}

/* A dword written to a CSQ aperture goes on its queue while CSQ_MODE
   feeds that stream by PIO [1], wherever in the window it lands: kdrive
   writes 1000h + 4n, wrapping at 11FCh [5]. A dword for a full queue is
   lost. The stream then goes on, as after a wait. */
static int
cp_pio_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev = (radeon_t *) regs->priv;
    const unsigned n   = off >= RADEON_CP_CSQ_APER_INDIRECT;

    ati_regs_store(regs, off, val, mask);
    if (!stream_on(dev, n ? indirect_pio_on : primary_pio_on)
        || ((dev->cp.pio[n].put - dev->cp.csq_taken[n]) >= CSQ_ROOM))
        return 1;
    dev->cp.pio[n].q[dev->cp.pio[n].put++ & CSQ_PTR] = ati_regs_stored(regs, off);
    radeon_cp_wait_check(dev);
    return 1;
}

/* CP_CSQ_STAT: each queue's read pointer, the dwords the micro engine
   took from it, and its write pointer, ahead by the dwords waiting [1].
   They wrap at the queue's 128 dwords: X.org kdrive's ATIGetAvailPrimary
   counts the free dwords as RPTR - WPTR once WPTR has wrapped [5]. */
static uint32_t
csq_pointers(unsigned taken, uint32_t waiting)
{
    return (taken & CSQ_PTR) | (((taken + waiting) & CSQ_PTR) << 8);
}

static int
cp_csq_stat_read(ati_regs_t *regs, UNUSED(uint32_t off), UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    *val = csq_pointers(dev->cp.csq_taken[0], csq_primary_dwords(dev))
        | (csq_pointers(dev->cp.csq_taken[1], csq_indirect_dwords(dev)) << 16);
    return 1;
}

/* CP_IB_BUFSZ starts the buffer's fetch, CSQ_MODE and ME_MODE the
   ring's; ME_STEP steps the micro engine. */
static int
cp_start_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    if (off == RADEON_CP_IB_BUFSZ)
        ib_run(dev);
    else if ((off == RADEON_CP_ME_CNTL) && (val & mask & ME_STEP) && !(ati_regs_stored(regs, off) & ME_MODE))
        me_step(dev);
    else
        ring_run(dev);
    return 1;
}

static int
cp_status_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t *dev  = (radeon_t *) regs->priv;
    const int busy = stream_busy(dev);

    if (off == RADEON_CP_STAT)
        *val = (busy ? CP_BUSY : 0) | (csq_primary_dwords(dev) ? CSQ_PRIMARY_BUSY : 0)
            | (csq_indirect_dwords(dev) ? CSQ_INDIRECT_BUSY : 0);
    else
        *val = (RADEON_CMDFIFO_ENTRIES - radeon_fifo_entries(dev)) | HIRQ_ON_RBB | (busy ? RBBM_BUSY : 0)
            | (radeon_fifo_entries(dev) ? GUI_ACTIVE : 0)
            | ((dev->cp.wait || radeon_fifo_wait(dev)) ? ENG_EV_BUSY : 0) | radeon_engine_status(dev);
    return 1;
}

/* CP_ME_CNTL's ME_BUSY while the micro engine has packets left or is held
   [1]. ME_STAT reads 0: the RRG gives no table of its values. */
static int
cp_me_cntl_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    *val = ati_regs_stored(regs, off) | (stream_busy((radeon_t *) regs->priv) ? ME_BUSY : 0);
    return 1;
}

/* WAIT_UNTIL reads 000FDBF1h, not what was written: RV100 and M6 dumps
   read it after drivers wrote other values, the RV100's with bits 3 or 10
   set at times (hardware-evidence.md). What the bits report is not known,
   so the model reads that value; a wait goes by what was written. */
static int
cp_wait_until_read(UNUSED(ati_regs_t *regs), UNUSED(uint32_t off), UNUSED(uint32_t mask), uint32_t *val)
{
    *val = WAIT_UNTIL_READ;
    return 1;
}

static int
cp_read_only(UNUSED(ati_regs_t *regs), UNUSED(uint32_t off), UNUSED(uint32_t val), UNUSED(uint32_t mask))
{
    return 1;
}

static int
cp_ucode_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    *val = ati_pm4_ucode_read(&dev->cp.ucode, (ati_pm4_ucode_reg_t) ((off - RADEON_CP_ME_RAM_ADDR) >> 2));
    return 1;
}

static int
cp_ucode_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_pm4_ucode_write(&dev->cp.ucode, (ati_pm4_ucode_reg_t) ((off - RADEON_CP_ME_RAM_ADDR) >> 2), val, mask,
                        ME_RAM_HIGH);
    dev->cp.build = NULL;
    return 1;
}

/* The micro engine builds traced, and the layout of one not known. */
static const radeon_ucode_build_t ucode_builds[] = {
    { .name = "Catalyst 6.2, Windows 98",  .words = 256, .hash = 0xbc295a5a, .glyph_headers = 1 },
    { .name = "ATI 4.13.7189, Windows 98", .words = 256, .hash = 0x0a478540, .glyph_headers = 2 },
};
static const radeon_ucode_build_t ucode_unknown = { .name = "not known", .glyph_headers = 1 };

const radeon_ucode_build_t *
radeon_cp_ucode_build(radeon_t *dev)
{
    if (dev->cp.build)
        return dev->cp.build;
    dev->cp.build = &ucode_unknown;
    for (size_t i = 0; i < (sizeof(ucode_builds) / sizeof(ucode_builds[0])); i++)
        if (ati_pm4_ucode_hash(&dev->cp.ucode, ucode_builds[i].words) == ucode_builds[i].hash) {
            dev->cp.build = &ucode_builds[i];
            break;
        }
    return dev->cp.build;
}

/* A scratch register's write, and its copy when SCRATCH_UMSK asks. */
static int
cp_scratch_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t      *dev  = (radeon_t *) regs->priv;
    const unsigned n    = (off - RADEON_SCRATCH_REG0) >> 2;
    const uint32_t umsk = ati_regs_stored(regs, RADEON_SCRATCH_UMSK);

    ati_regs_store(regs, off, val, mask);
    if (umsk & (1u << n))
        put_dword(dev, ati_regs_stored(regs, RADEON_SCRATCH_ADDR) + (n << 2), ati_regs_stored(regs, off),
                  umsk >> SCRATCH_SWAP_SHIFT);
    return 1;
}

/* SOFT_RESET_CP drops the stream's wait and its indirect buffer: Linux's
   r100_cp_reset waits after the reset for CP_CMDSTRM_BUSY to clear, then
   sets the pointers afresh [2]. The CP runs nothing while the bit is set
   and goes on when it clears. The other blocks' bits are kept only. */
static int
cp_rbbm_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    if (off != RADEON_RBBM_SOFT_RESET)
        return 1;
    if (ati_regs_stored(regs, off) & SOFT_RESET_CP) {
        dev->cp.wait    = 0;
        dev->cp.ib.held = 0;
    } else
        ring_run(dev);
    return 1;
}

/* RBBM_CNTL and RBBM_SOFT_RESET's second offsets, E44h and E48h, each
   the register at ECh and F0h [1]. */
#define RBBM_MIRROR (RADEON_RBBM_CNTL_MIRROR - RADEON_RBBM_CNTL)

static int
cp_rbbm_mirror_read(ati_regs_t *regs, uint32_t off, UNUSED(uint32_t mask), uint32_t *val)
{
    *val = ati_regs_stored(regs, off - RBBM_MIRROR);
    return 1;
}

static int
cp_rbbm_mirror_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    return cp_rbbm_write(regs, off - RBBM_MIRROR, val, mask);
}

static const ati_regs_block_t cp_blocks[] = {
    { RADEON_CP_RB_RPTR,           RADEON_CP_RB_WPTR,                            cp_ring_read,        cp_ring_write        },
    { RADEON_CP_IB_BUFSZ,          RADEON_CP_IB_BUFSZ,                           cp_stored_read,      cp_start_write       },
    { RADEON_CP_CSQ_CNTL,          RADEON_CP_CSQ_CNTL,                           cp_csq_cntl_read,    cp_start_write       },
    { RADEON_CP_ME_CNTL,           RADEON_CP_ME_CNTL,                            cp_me_cntl_read,     cp_start_write       },
    { RADEON_CP_ME_RAM_ADDR,       RADEON_CP_ME_RAM_DATAL,                       cp_ucode_read,       cp_ucode_write       },
    { RADEON_CP_STAT,              RADEON_CP_STAT,                               cp_status_read,      cp_read_only         },
    { RADEON_CP_CSQ_STAT,          RADEON_CP_CSQ_STAT,                           cp_csq_stat_read,    cp_read_only         },
    { RADEON_RBBM_STATUS,          RADEON_RBBM_STATUS,                           cp_status_read,      cp_read_only         },
    { RADEON_RBBM_STATUS_MIRROR,   RADEON_RBBM_STATUS_MIRROR,                    cp_status_read,      cp_read_only         },
    { RADEON_RBBM_CNTL,            RADEON_RBBM_SOFT_RESET,                       cp_stored_read,      cp_rbbm_write        },
    { RADEON_RBBM_CNTL_MIRROR,     RADEON_RBBM_SOFT_RESET_MIRROR,                cp_rbbm_mirror_read, cp_rbbm_mirror_write },
    { RADEON_SCRATCH_REG0,         RADEON_SCRATCH_REG0 + 4 * (SCRATCH_REGS - 1), cp_stored_read,      cp_scratch_write     },
    { RADEON_WAIT_UNTIL,           RADEON_WAIT_UNTIL,                            cp_wait_until_read,  NULL                 },
    { RADEON_CP_CSQ_APER_PRIMARY,  RADEON_CP_CSQ_APER_PRIMARY + 0x1fc,           cp_stored_read,      cp_pio_write         },
    { RADEON_CP_CSQ_APER_INDIRECT, RADEON_CP_CSQ_APER_INDIRECT + 0xfc,           cp_stored_read,      cp_pio_write         },
};

static const ati_regs_def_t cp_defs[] = {
    { RADEON_RBBM_CNTL,         RBBM_CNTL_RESET, RBBM_CNTL_RW    },
    { RADEON_RBBM_SOFT_RESET,   0,               SOFT_RESET_RW   },
    { RADEON_CP_RB_BASE,        0,               ADDR_DWORD      },
    { RADEON_CP_RB_CNTL,        0,               RB_CNTL_RW      },
    { RADEON_CP_RB_RPTR_ADDR,   0,               0xffffffff      },
    { RADEON_CP_RB_WPTR_DELAY,  0,               0xffffffff      },
    { RADEON_CP_RB_RPTR_WR,     0,               RB_PTR          },
    { RADEON_CP_IB_BASE,        0,               ADDR_DWORD      },
    { RADEON_CP_IB_BUFSZ,       0,               RB_PTR          },
    { RADEON_CP_CSQ_CNTL,       0,               0xf0000000      },
    { RADEON_SCRATCH_UMSK,      0,               SCRATCH_UMSK_RW },
    { RADEON_SCRATCH_ADDR,      0,               SCRATCH_ADDR_RW },
    { RADEON_CP_ME_CNTL,        ME_MODE,         ME_CNTL_RW      },
    { RADEON_CP_CSQ_STAT,       0,               0               },
    { RADEON_CP_DEBUG,          0,               0xffffffff      },
    { RADEON_SCRATCH_REG0,      0,               0xffffffff      },
    { RADEON_SCRATCH_REG0 + 4,  0,               0xffffffff      },
    { RADEON_SCRATCH_REG0 + 8,  0,               0xffffffff      },
    { RADEON_SCRATCH_REG0 + 12, 0,               0xffffffff      },
    { RADEON_SCRATCH_REG0 + 16, 0,               0xffffffff      },
    { RADEON_SCRATCH_REG0 + 20, 0,               0xffffffff      },
    { RADEON_WAIT_UNTIL,        0,               WAIT_UNTIL_RW   },
    { RADEON_ISYNC_CNTL,        0,               ISYNC_CNTL_RW   },
};

const ati_regs_table_t radeon_cp_regs = {
    cp_blocks, sizeof(cp_blocks) / sizeof(cp_blocks[0]), cp_defs, sizeof(cp_defs) / sizeof(cp_defs[0])
};

void
radeon_cp_init(radeon_t *dev)
{
    timer_add(&dev->cp.wptr_timer, wptr_timer_done, dev, 0);
}

/* The pointers clear, a held WPTR write goes; the micro engine's RAM
   keeps its contents. */
void
radeon_cp_reset(radeon_t *dev)
{
    dev->cp.rptr         = 0;
    dev->cp.wptr         = 0;
    dev->cp.wptr_written = 0;
    dev->cp.wptr_held    = 0;
    ati_timeline_reset(&dev->cp.wptr_line, 0);
    timer_disable(&dev->cp.wptr_timer);
    dev->cp.ring_busy    = 0;
    dev->cp.ib_busy      = 0;
    dev->cp.wait         = 0;
    dev->cp.vline        = 0;
    dev->cp.csq_taken[0] = 0;
    dev->cp.csq_taken[1] = 0;
    dev->cp.pio[0].put   = 0;
    dev->cp.pio[1].put   = 0;
    dev->cp.ib.held      = 0;
    dev->cp.ucode.addr   = 0;
    dev->cp.ucode.raddr  = 0;
}

void
radeon_cp_wait_check(radeon_t *dev)
{
    radeon_fifo_drain(dev);
    if (dev->cp.wait)
        dev->cp.wait = radeon_cp_wait_unmet(dev, ati_regs_stored(&dev->regs, RADEON_WAIT_UNTIL), &dev->cp.vline);
    if (dev->cp.ring_busy || dev->cp.ib_busy || stalled(dev))
        return;
    if (dev->cp.ib.held)
        ib_go(dev);
    ring_run(dev);
}

/* A stream, or the command FIFO's bottom, held by a wait with a VLINE
   condition looks at every line, so that it sees each edge. */
void
radeon_cp_line(radeon_t *dev)
{
    const uint32_t stream = dev->cp.wait ? ati_regs_stored(&dev->regs, RADEON_WAIT_UNTIL) : 0;

    if ((stream | radeon_fifo_wait(dev)) & WAIT_VLINES)
        radeon_cp_wait_check(dev);
}
