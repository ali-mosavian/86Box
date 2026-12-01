/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the guard of the CPU's access to memory a
 *          renderer may hold drawing of outside it.
 *
 *          After each draw the guard learns the rows the draw changed
 *          and, while the renderer holds drawing back, the bytes it may
 *          hold: those of the clip rows of the draws' colour and depth
 *          buffers since the renderer last held nothing. A CPU access
 *          outside them costs two compares; one inside synchronizes
 *          just its bytes. The colour rows drawn are told to the owner
 *          once they are in memory: all of them when nothing is held any
 *          more, and those a read synchronized while the rest wait.
 *
 *          Based on the ATI Rage 128's gfx3d lane
 *          (src/video/rage128/vid_ati_rage128_gfx3d.c); moved into gfx3d
 *          by Ali Mosavian.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <86box/thread.h>
#include "gfx3d_internal.h"

struct gfx3d_guard_t {
    gfx3d_renderer_t  *renderer;
    gfx3d_guard_mode_t mode;
    gfx3d_drawn_t      drawn;
    gfx3d_holding_t    holding;
    void              *priv;
    mutex_t           *lock; /* GFX3D_GUARD_OTHER_THREAD */
    /* the renderer holds drawing over [begin, end), which the CPU's accesses wait for */
    atomic_int  live;
    atomic_uint begin;
    atomic_uint end;
    /* colour bytes drawn and not yet told */
    uint32_t dirty_lo;
    uint32_t dirty_hi;
};

gfx3d_guard_t *
gfx3d_guard_create(gfx3d_renderer_t *renderer, gfx3d_guard_mode_t mode, gfx3d_drawn_t drawn, gfx3d_holding_t holding,
                   void *priv)
{
    gfx3d_guard_t *g = (gfx3d_guard_t *) calloc(1, sizeof(gfx3d_guard_t));

    if (!g)
        return NULL;
    g->renderer = renderer;
    g->mode     = mode;
    g->drawn    = drawn;
    g->holding  = holding;
    g->priv     = priv;
    if (mode == GFX3D_GUARD_OTHER_THREAD) {
        g->lock = thread_create_mutex();
        if (!g->lock) {
            free(g);
            return NULL;
        }
    }
    return g;
}

void
gfx3d_guard_close(gfx3d_guard_t *g)
{
    if (!g)
        return;
    if (g->lock)
        thread_close_mutex(g->lock);
    free(g);
}

void
gfx3d_guard_take(gfx3d_guard_t *g)
{
    if (g->lock)
        thread_wait_mutex(g->lock);
}

void
gfx3d_guard_give(gfx3d_guard_t *g)
{
    if (g->lock)
        thread_release_mutex(g->lock);
}

/* Holds the CPU's accesses or lets them pass, telling the owner of a change. */
static void
set_live(gfx3d_guard_t *g, int live)
{
    if (atomic_load(&g->live) == live)
        return;
    atomic_store(&g->live, live);
    if (g->holding)
        g->holding(g->priv, live);
}

/* Tells the owner of the colour bytes of [lo, hi) drawn. */
static void
tell(const gfx3d_guard_t *g, uint32_t lo, uint32_t hi)
{
    lo = (lo > g->dirty_lo) ? lo : g->dirty_lo;
    hi = (hi < g->dirty_hi) ? hi : g->dirty_hi;
    if (g->drawn && (hi > lo))
        g->drawn(g->priv, lo, hi - lo);
}

/* Tells the owner of every colour byte drawn, now all in memory. */
static void
tell_all(gfx3d_guard_t *g)
{
    tell(g, 0, 0xffffffff);
    g->dirty_lo = g->dirty_hi = 0;
}

static void
widen(uint32_t *lo, uint32_t *hi, uint64_t begin, uint64_t end)
{
    const uint32_t b = (uint32_t) begin;
    const uint32_t e = (end < 0xffffffffull) ? (uint32_t) end : 0xffffffffu;

    if (*hi <= *lo) {
        *lo = b;
        *hi = e;
        return;
    }
    *lo = (b < *lo) ? b : *lo;
    *hi = (e > *hi) ? e : *hi;
}

/* Widens the guarded bytes by rows y0 to y1 of a buffer of pixels of bytes, whole rows. */
static void
guard_rows(gfx3d_guard_t *g, const gfx3d_buffer_t *b, unsigned int bytes, int y0, int y1)
{
    uint32_t lo = atomic_load(&g->begin);
    uint32_t hi = atomic_load(&g->end);
    uint64_t begin;
    uint64_t end;

    if (b->memory || !bytes)
        return;
    gfx3d_buffer_span(b, bytes, 0, y0, (b->pitch / bytes) - 1, y1, &begin, &end);
    widen(&lo, &hi, begin, end);
    atomic_store(&g->begin, lo);
    atomic_store(&g->end, hi);
}

void
gfx3d_guard_drew(gfx3d_guard_t *g, const gfx3d_state_t *st, int y0, int y1)
{
    const gfx3d_buffer_t *b      = &st->color_buffer;
    const unsigned int    cbytes = gfx3d_bytes_per_pixel(st->color_format);
    uint64_t              begin;
    uint64_t              end;

    y0 = (y0 > st->clip_top) ? y0 : st->clip_top;
    y1 = (y1 < (st->clip_bottom - 1)) ? y1 : (st->clip_bottom - 1);
    if ((y0 <= y1) && (y0 >= 0) && !b->memory && cbytes) {
        gfx3d_buffer_span(b, cbytes, 0, y0, (b->pitch / cbytes) - 1, y1, &begin, &end);
        widen(&g->dirty_lo, &g->dirty_hi, begin, end);
    }
    if (!gfx3d_deferred(g->renderer)) {
        tell_all(g);
        set_live(g, 0);
        return;
    }
    if (g->mode == GFX3D_GUARD_UNTRACKED)
        return;
    if (!atomic_load(&g->live)) {
        atomic_store(&g->begin, 0xffffffffu);
        atomic_store(&g->end, 0);
    }
    if ((st->clip_top < st->clip_bottom) && (st->clip_top >= 0)) {
        guard_rows(g, b, cbytes, st->clip_top, st->clip_bottom - 1);
        if (st->depth_test || st->depth_write || st->stencil_test)
            guard_rows(g, &st->depth_buffer, (st->depth_bits == 16) ? 2 : 4, st->clip_top, st->clip_bottom - 1);
    }
    set_live(g, 1);
}

int
gfx3d_guard_holds(const gfx3d_guard_t *g)
{
    return gfx3d_deferred(g->renderer);
}

void
gfx3d_guard_synchronize(gfx3d_guard_t *g)
{
    gfx3d_guard_take(g);
    gfx3d_synchronize(g->renderer);
    tell_all(g);
    set_live(g, 0);
    gfx3d_guard_give(g);
}

/* Whether a CPU access to [offset, offset + size) waits for the renderer. */
static int
guarded(const gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    return atomic_load(&g->live) && (offset < atomic_load(&g->end)) && (((uint64_t) offset + size) > atomic_load(&g->begin));
}

void
gfx3d_guard_cpu_reads(gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    int live;

    if (!guarded(g, offset, size))
        return;
    gfx3d_guard_take(g);
    if (atomic_load(&g->live)) {
        live = gfx3d_synchronize_range(g->renderer, offset, size);
        if (live)
            tell(g, offset, (uint32_t) ((((uint64_t) offset + size) < 0xffffffffull) ? (offset + size) : 0xffffffffu));
        else
            tell_all(g);
        set_live(g, live);
    }
    gfx3d_guard_give(g);
}

void
gfx3d_guard_cpu_written(gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    if (!atomic_load(&g->live))
        return;
    gfx3d_guard_take(g);
    gfx3d_cpu_written(g->renderer, offset, size);
    gfx3d_guard_give(g);
}
