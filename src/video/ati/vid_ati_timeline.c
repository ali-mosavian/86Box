/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: a drawing engine's time line, so a
 *          guest waits for its work in emulated time. Nothing here
 *          delays a pixel: an op is drawn when it is given, and the
 *          time line only says when the chip would have finished it,
 *          which the chip's status registers and its command processor
 *          go by. Without it an engine is never busy, and a program
 *          that draws in a loop starts hundreds of thousands of ops in
 *          an emulated second, every one of which the host draws.
 *
 *          - done is when the engine finishes the work given so far. An
 *            op starts when the engine is free and adds its length, its
 *            clocks at the engine's clock rate.
 *          - A register write that arrives while the engine is busy
 *            waits in the command FIFO until the engine gets to it and
 *            holds one of its entries until then. One that arrives with
 *            every entry taken is applied like any other and the count
 *            stays at none free; what the chips do with such a write is
 *            not documented.
 *
 *          Emulated time is the processor's cycle count times 256,
 *          which a guest can set to any value. When it is found behind
 *          the last value seen here, the times on the line mean nothing
 *          any more, so the queued work is taken as done. The count
 *          times 256 does not fit 64 bits for ever, so two times are
 *          compared by the sign of their difference, which stays right
 *          across the wrap.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <86box/86box.h>
#include <86box/timer.h>
#include "vid_ati.h"

/* Emulated time units, tsc << 8, in an engine clock at hz and in a
   microsecond. */
static double
units_per_clock(double hz)
{
    return (double) TIMER_USEC * (1000000.0 * 256.0 / 4294967296.0) / hz;
}

static double
units_per_us(void)
{
    return (double) TIMER_USEC * (256.0 / 4294967296.0);
}

static int
after(uint64_t a, uint64_t b)
{
    return (int64_t) (a - b) > 0;
}

void
ati_timeline_reset(ati_timeline_t *t, uint32_t entries)
{
    t->done    = tsc << 8;
    t->seen    = t->done;
    t->head    = 0;
    t->n       = 0;
    t->entries = (entries > ATI_TIMELINE_FIFO_MAX) ? ATI_TIMELINE_FIFO_MAX : entries;
}

uint64_t
ati_timeline_now(ati_timeline_t *t)
{
    const uint64_t now = tsc << 8;

    if (after(t->seen, now)) {
        t->done = now;
        t->n    = 0;
    }
    t->seen = now;
    return now;
}

int
ati_timeline_busy(ati_timeline_t *t)
{
    return after(t->done, ati_timeline_now(t));
}

/* The FIFO entries the engine took up to now. */
static void
retire(ati_timeline_t *t, uint64_t now)
{
    while (t->n && !after(t->pop[t->head], now)) {
        t->head = (t->head + 1) % ATI_TIMELINE_FIFO_MAX;
        t->n--;
    }
}

uint32_t
ati_timeline_fifo_free(ati_timeline_t *t)
{
    retire(t, ati_timeline_now(t));
    return t->entries - t->n;
}

void
ati_timeline_fifo_write(ati_timeline_t *t)
{
    const uint64_t now = ati_timeline_now(t);

    retire(t, now);
    if (!after(t->done, now))
        return; /* a free engine takes the write at once */
    if (t->n == t->entries) {
        t->head = (t->head + 1) % ATI_TIMELINE_FIFO_MAX;
        t->n--;
    }
    t->pop[(t->head + t->n) % ATI_TIMELINE_FIFO_MAX] = t->done;
    t->n++;
}

void
ati_timeline_add(ati_timeline_t *t, double clocks, double hz)
{
    const uint64_t now = ati_timeline_now(t);

    if (!after(t->done, now))
        t->done = now;
    if ((hz > 0.0) && (clocks > 0.0))
        t->done += (uint64_t) (clocks * units_per_clock(hz));
}

double
ati_timeline_due_us(ati_timeline_t *t)
{
    const uint64_t now = ati_timeline_now(t);

    return after(t->done, now) ? (double) (t->done - now) / units_per_us() : 0.0;
}
