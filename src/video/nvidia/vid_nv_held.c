/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 PGRAPH held streams: the streamed image
 *          data a class module holds until its rows complete, and drawing
 *          it before anything else uses PGRAPH or reads the VRAM it
 *          writes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* A class module on `subchannel` of the current channel holds streamed data that its methods `first` to `last` add
   to; any other method, and anything that looks at PGRAPH or reads the bytes it writes, has `settle` draw it first.
   It writes nothing until nv_pgraph_hold_bytes says where. */
void
nv_pgraph_hold(nv_t *d, unsigned subchannel, unsigned first, unsigned last, void (*settle)(nv_t *d))
{
    nv_held_stream_t *held = &d->graph.held;
    if (held->settle && held->settle != settle)
        nv_pgraph_settle(d);
    if (held->settle != settle)
        held->begin = held->end = 0;
    held->settle     = settle;
    held->channel    = nv_pgraph_channel(d);
    held->subchannel = subchannel;
    held->first      = first;
    held->last       = last;
}

/* The held data writes PGRAPH addresses [begin, end). */
void
nv_pgraph_hold_bytes(nv_t *d, uint32_t begin, uint32_t end)
{
    d->graph.held.begin = begin;
    d->graph.held.end   = end;
}

/* Whether method `entry` on `channel` adds to the held data, if any. */
int
nv_pgraph_held_continues(const nv_t *d, unsigned channel, uint32_t entry)
{
    const nv_held_stream_t *held   = &d->graph.held;
    const unsigned          method = entry & 0x1ffc;
    return !held->settle || (channel == held->channel && ((entry >> 13) & 7) == held->subchannel && method >= held->first && method <= held->last);
}

/* Draws the streamed data a class module holds; nv_pgraph_settle calls it when one does. */
void
nv_pgraph_draw_held(nv_t *d)
{
    void (*settle)(nv_t *d) = d->graph.held.settle;
    d->graph.held.settle    = NULL;
    settle(d);
}

/* Before a read of PGRAPH addresses [address, address + size): draws the held data that writes any of them. */
void
nv_pgraph_settle_over(nv_t *d, uint32_t address, uint32_t size)
{
    const nv_held_stream_t *held = &d->graph.held;
    if (held->settle && address < held->end && (uint64_t) address + size > held->begin)
        nv_pgraph_draw_held(d);
}
