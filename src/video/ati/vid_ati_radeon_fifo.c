/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the register backbone manager's
 *          command FIFO. The host's writes to the queued registers,
 *          1400h-1EFFh and 2000h up [2], go through its 64 entries to
 *          the registers. A write stalls at the FIFO's bottom until what
 *          it waits for is met, and the host's later writes fill the
 *          FIFO behind it [1]:
 *          - a WAIT_UNTIL until all its conditions hold
 *            (vid_ati_radeon_cp.c); the X driver writes one so after
 *            its fills [3];
 *          - with ISYNC_CNTL's bits 0 to 3, a write to the 2D engine's
 *            registers, or its triggers, while the 3D engine is busy,
 *            and one to the 3D engine's, or its triggers, while the 2D
 *            engine is; Catalyst sets bits 0 and 1 (ati-radeon-cp.md).
 *            With no destination caches in the model, an engine idle
 *            is clean;
 *          - with its bits 4 and 5, a WAIT_UNTIL or a scratch register
 *            write while either engine is busy; Linux sets them with 0
 *            and 1 (33h) [6], so a scratch fence means the engines are
 *            done.
 *          A write to any other register goes at once, past the writes
 *          held.
 *
 *          The engines draw each op at once; their time line
 *          (vid_ati_radeon_engine.c) says how long the chip is busy with
 *          it, and the display when a flip is taken or the VLINE signal
 *          changes. A write held on any of them goes on when that block
 *          signals the change (radeon_cp_wait_check), and the writes
 *          behind it follow in order, the FIFO before the CP's stream.
 *          The FIFO holds writes only while a condition is unmet: it
 *          takes no time of its own. RBBM_STATUS's CMDFIFO_AVAIL reads
 *          its free entries, which the drivers poll before a group of
 *          writes [3][4], GUI_ACTIVE while it holds writes, and
 *          ENG_EV_BUSY while a WAIT_UNTIL at its bottom waits [1].
 *
 *          A write the FIFO holds is made, and traced, when it leaves.
 *          The CP's stream writes registers past it, as it did; the
 *          RBBM's arbitration between the two is not documented.
 *
 *          The host would wait on its bus for a free entry; the model
 *          cannot hold the processor in a write. A write to a full FIFO
 *          first lets the bottom one go, as though it had been met:
 *          the order of the writes is kept and none is lost, but that
 *          write's wait ends early (modeled).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: RBBM_STATUS
 *              (p. 2-79), ISYNC_CNTL (pp. 2-80 to 2-81), the
 *              DrawingEngine2D registers (pp. 2-89 to 2-123), WAIT_UNTIL
 *              (pp. 2-82 to 2-83).
 *
 *          [2] AMD, "Radeon R5xx Acceleration", revision 1.5, 10.1.14:
 *              before the R5xx, host requests at 1400h-1EFFh and 2000h
 *              up were queued.
 *
 *          [3] xf86-video-ati 6.9.0, radeon_exa_funcs.c RADEONDoneSolid:
 *              WAIT_UNTIL by MMIO (radeon_exa.c's ACCEL_MMIO);
 *              radeon_accel.c RADEONWaitForFifoFunction.
 *
 *          [4] Linux radeon driver, drivers/gpu/drm/radeon/r100.c
 *              r100_rbbm_fifo_wait_for_entry.
 *
 *          [5] Linux radeon driver, drivers/gpu/drm/radeon/radeon_reg.h:
 *              the 3D engine's registers, and RB2D_DSTCACHE_CTLSTAT.
 *
 *          [6] Linux radeon driver, drivers/gpu/drm/radeon/r100.c
 *              r100_ring_start (6.12): ISYNC_CNTL 33h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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
#include "vid_ati_radeon.h"

/* Whether a host write to off goes through the FIFO [2]. */
static int
queued(uint32_t off)
{
    return ((off >= 0x1400) && (off < 0x1f00)) || (off >= 0x2000);
}

/* A run of register offsets. */
typedef struct reg_range_t {
    uint32_t first, last;
} reg_range_t;

/* The 2D engine's registers: 1400h-17FFh but the RBBM's and the CP's
   there [1], and its render backend's at 3400h [5]. The 3D engine's: the
   pixel pipe, setup and raster engines' and the 3D render backend's at
   1800h-1EFFh and 2000h-33FFh [5]. */
static const reg_range_t regs_2d[] = {
    { 0x1400, 0x15dc },
    { 0x15f8, 0x171c },
    { 0x1744, 0x17fc },
    { 0x3400, 0x34fc },
};
static const reg_range_t regs_3d[] = {
    { 0x1800, 0x1efc },
    { 0x2000, 0x33fc },
};

/* The trigger registers [1] whose offsets the sources give [5]: those of
   RB2D_WRITEBACK_*, RE_E2_3, PP_MC_CONTEXT and RB3D_WRITEBACK_* are not
   known, and they hold nothing. */
static const reg_range_t trig_2d[] = {
    { 0x143c, 0x143c }, /* DST_HEIGHT_WIDTH */
    { 0x146c, 0x146c }, /* DP_GUI_MASTER_CNTL */
    { 0x1588, 0x158c }, /* DST_WIDTH_X, DST_HEIGHT_WIDTH_8 */
    { 0x1598, 0x159c }, /* DST_WIDTH_HEIGHT, DST_WIDTH_X_INCY */
    { 0x15c0, 0x15c0 }, /* CLR_CMP_CNTL */
    { 0x16c4, 0x16cc }, /* DP_DATATYPE, DP_MIX, DP_WRITE_MSK */
    { 0x342c, 0x342c }, /* RB2D_DSTCACHE_CTLSTAT */
};
static const reg_range_t trig_3d[] = {
    { 0x1c20, 0x1c20 }, /* RB3D_BLENDCNTL */
    { 0x1c38, 0x1c3c }, /* PP_CNTL, RB3D_CNTL */
    { 0x1d80, 0x1d84 }, /* RB3D_ROPCNTL, RB3D_PLANEMASK */
    { 0x2084, 0x2084 }, /* SE_VF_CNTL */
    { 0x325c, 0x325c }, /* RB3D_DSTCACHE_CTLSTAT */
};

/* WAIT_UNTIL, and the CP's scratch registers SCRATCH_REG0 to 5. */
static const reg_range_t wait_until[] = {
    { RADEON_WAIT_UNTIL, RADEON_WAIT_UNTIL },
};
static const reg_range_t scratch[] = {
    { RADEON_SCRATCH_REG0, RADEON_SCRATCH_REG0 + 20 },
};

#define RANGES(r) (r), (sizeof(r) / sizeof((r)[0]))

/* ISYNC_CNTL's waits [1]: a write to the registers a bit names stalls
   while the blocks it waits out are busy. */
static const struct {
    uint32_t           isync; /* the bit */
    uint32_t           busy;  /* RBBM_STATUS's busy bits it waits out */
    const reg_range_t *regs;
    size_t             nregs;
} isync_waits[] = {
    { 0x01, RADEON_ENGINE_3D,                    RANGES(regs_2d)    }, /* ISYNC_ANY2D_IDLE3D */
    { 0x02, RADEON_ENGINE_2D,                    RANGES(regs_3d)    }, /* ISYNC_ANY3D_IDLE2D */
    { 0x04, RADEON_ENGINE_3D,                    RANGES(trig_2d)    }, /* ISYNC_TRIG2D_IDLE3D */
    { 0x08, RADEON_ENGINE_2D,                    RANGES(trig_3d)    }, /* ISYNC_TRIG3D_IDLE2D */
    { 0x10, RADEON_ENGINE_2D | RADEON_ENGINE_3D, RANGES(wait_until) }, /* ISYNC_WAIT_IDLEGUI */
    { 0x20, RADEON_ENGINE_2D | RADEON_ENGINE_3D, RANGES(scratch)    }, /* ISYNC_CPSCRATCH_IDLEGUI */
};

static int
in_ranges(uint32_t off, const reg_range_t *r, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if ((off >= r[i].first) && (off <= r[i].last))
            return 1;
    }
    return 0;
}

/* Whether ISYNC_CNTL holds a write to off while the engines work; they
   look again when their work is done. */
static int
isync_holds(radeon_t *dev, uint32_t off)
{
    const uint32_t isync = ati_regs_stored(&dev->regs, RADEON_ISYNC_CNTL);

    for (size_t i = 0; i < (sizeof(isync_waits) / sizeof(isync_waits[0])); i++) {
        if ((isync & isync_waits[i].isync) && in_ranges(off, isync_waits[i].regs, isync_waits[i].nregs)
            && (radeon_engine_status(dev) & isync_waits[i].busy)) {
            radeon_engine_wake(dev);
            return 1;
        }
    }
    return 0;
}

/* The bottom write's register as the write would leave it. */
static uint32_t
written(const radeon_t *dev, const radeon_cmdfifo_entry_t *e)
{
    return (ati_regs_stored(&dev->regs, e->off) & ~e->mask) | e->val;
}

/* A write reached the bottom, or went past ISYNC_CNTL there: a
   WAIT_UNTIL's edges count from now. */
static void
arrive(radeon_t *dev)
{
    dev->fifo.vline = radeon_display_vline(dev);
}

/* Whether the write at the bottom stalls [1]: while ISYNC_CNTL holds it,
   the write not yet made, and then a WAIT_UNTIL until its conditions are
   met. */
static int
stalls(radeon_t *dev, const radeon_cmdfifo_entry_t *e)
{
    const int held = isync_holds(dev, e->off);

    if (dev->fifo.isync && !held)
        arrive(dev);
    dev->fifo.isync = held;
    dev->fifo.wait  = 0;
    if (!held && (e->off == RADEON_WAIT_UNTIL)) {
        const uint32_t wait = written(dev, e);

        if (radeon_cp_wait_unmet(dev, wait, &dev->fifo.vline))
            dev->fifo.wait = wait;
    }
    return held || (dev->fifo.wait != 0);
}

/* The bottom write leaves the FIFO for its register. */
static void
let_go(radeon_t *dev)
{
    const radeon_cmdfifo_entry_t e = dev->fifo.q[dev->fifo.head];

    dev->fifo.head = (dev->fifo.head + 1) % RADEON_CMDFIFO_ENTRIES;
    dev->fifo.n--;
    dev->fifo.wait  = 0;
    dev->fifo.isync = 0;
    if (dev->fifo.n)
        arrive(dev);
    ati_regs_write(&dev->regs, e.path, e.off, e.val, e.mask);
}

void
radeon_fifo_drain(radeon_t *dev)
{
    if (dev->fifo.busy)
        return;
    dev->fifo.busy = 1;
    while (dev->fifo.n && !stalls(dev, &dev->fifo.q[dev->fifo.head]))
        let_go(dev);
    dev->fifo.busy = 0;
}

int
radeon_fifo_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t                    *dev = (radeon_t *) regs->priv;
    const radeon_cmdfifo_entry_t e   = { .off = off, .val = val, .mask = mask, .path = path };

    if (!queued(off))
        return 0;
    if (dev->fifo.n == RADEON_CMDFIFO_ENTRIES) {
        let_go(dev);
        radeon_fifo_drain(dev);
    }
    if (!dev->fifo.n) {
        arrive(dev);
        if (!stalls(dev, &e))
            return 0;
    }
    dev->fifo.q[(dev->fifo.head + dev->fifo.n++) % RADEON_CMDFIFO_ENTRIES] = e;
    return 1;
}

unsigned
radeon_fifo_entries(const radeon_t *dev)
{
    return dev->fifo.n;
}

uint32_t
radeon_fifo_wait(const radeon_t *dev)
{
    return dev->fifo.wait;
}

void
radeon_fifo_reset(radeon_t *dev)
{
    dev->fifo.head  = 0;
    dev->fifo.n     = 0;
    dev->fifo.wait  = 0;
    dev->fifo.vline = 0;
    dev->fifo.isync = 0;
    dev->fifo.busy  = 0;
}
