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
 *          FIFO behind it [1]: a WAIT_UNTIL waits until all its
 *          conditions hold (vid_ati_radeon_cp.c). The X driver writes
 *          WAIT_UNTIL so after its fills [3]. A write to any other
 *          register goes at once, past the writes held.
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
 *              (p. 2-79), WAIT_UNTIL (pp. 2-82 to 2-83).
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

/* The bottom write's register as the write would leave it. */
static uint32_t
written(const radeon_t *dev, const radeon_cmdfifo_entry_t *e)
{
    return (ati_regs_stored(&dev->regs, e->off) & ~e->mask) | e->val;
}

/* A write reached the bottom: a WAIT_UNTIL's edges count from now. */
static void
arrive(radeon_t *dev)
{
    dev->fifo.vline = radeon_display_vline(dev);
}

/* Whether the write at the bottom stalls [1]: a WAIT_UNTIL until its
   conditions are met. */
static int
stalls(radeon_t *dev, const radeon_cmdfifo_entry_t *e)
{
    dev->fifo.wait = 0;
    if (e->off == RADEON_WAIT_UNTIL) {
        const uint32_t wait = written(dev, e);

        if (radeon_cp_wait_unmet(dev, wait, &dev->fifo.vline))
            dev->fifo.wait = wait;
    }
    return dev->fifo.wait != 0;
}

/* The bottom write leaves the FIFO for its register. */
static void
let_go(radeon_t *dev)
{
    const radeon_cmdfifo_entry_t e = dev->fifo.q[dev->fifo.head];

    dev->fifo.head = (dev->fifo.head + 1) % RADEON_CMDFIFO_ENTRIES;
    dev->fifo.n--;
    dev->fifo.wait = 0;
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
    dev->fifo.busy  = 0;
}
