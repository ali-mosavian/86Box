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
 *          After each draw, fill or blit the guard learns the bytes it
 *          changed and, while the renderer holds drawing back, two hulls
 *          since the renderer last held nothing: the bytes it may write,
 *          the clip rows of a draw's colour and depth buffers and a
 *          fill's or blit's own, and the bytes held draws still read, as
 *          a software batch samples its textures as it draws. A CPU read
 *          waits for the first, a store for both: an access outside them
 *          costs a few compares; one inside synchronizes just its bytes,
 *          so a read sees the drawing over them, a store lands after the
 *          drawing over them or reading them, and a GPU copy's
 *          write-back does not put the old bytes back. Kept apart, the
 *          vertices a chip reads between its buffers and its textures do
 *          not wait for the draws before. The
 *          colour drawn is told to the owner once it is in memory: all
 *          of it when nothing is held any more, and the bytes an access
 *          synchronized while the rest wait.
 *
 *          Based on the ATI Rage 128's gfx3d lane
 *          (vid_ati_rage128_gfx3d.c); moved into gfx3d
 *          by Ali Mosavian.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <86box/thread.h>
#include "gfx3d_internal.h"

/* Bytes [begin, end) of the memory, none when end <= begin. */
typedef struct hull_t {
    atomic_uint begin;
    atomic_uint end;
} hull_t;

struct gfx3d_guard_t {
    gfx3d_renderer_t  *renderer;
    gfx3d_guard_mode_t mode;
    gfx3d_drawn_t      drawn;
    gfx3d_holding_t    holding;
    void              *priv;
    mutex_t           *lock; /* GFX3D_GUARD_OTHER_THREAD */
    /* the renderer holds drawing, which the CPU's accesses wait for: reads over the bytes it writes, stores over those
       and the bytes it reads */
    atomic_int live;
    hull_t     writes;
    hull_t     reads;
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

/* Widens a hull by [begin, end) of the memory; the renderer holds drawing. */
static void
guard_bytes(hull_t *h, uint64_t begin, uint64_t end)
{
    uint32_t lo = atomic_load(&h->begin);
    uint32_t hi = atomic_load(&h->end);

    widen(&lo, &hi, begin, end);
    atomic_store(&h->begin, lo);
    atomic_store(&h->end, hi);
}

static void
empty(hull_t *h)
{
    atomic_store(&h->begin, 0xffffffffu);
    atomic_store(&h->end, 0);
}

/* Whether [offset, offset + size) meets a hull. */
static int
meets(const hull_t *h, uint32_t offset, uint32_t size)
{
    return (offset < atomic_load(&h->end)) && (((uint64_t) offset + size) > atomic_load(&h->begin));
}

/* Whole rows y0 to y1 of a buffer of pixels of bytes in the memory drawn to; 0 for one in memory of its own. */
static int
rows_of(const gfx3d_buffer_t *b, unsigned int bytes, int y0, int y1, uint64_t *begin, uint64_t *end)
{
    if (b->memory || !bytes || (y0 > y1) || (y0 < 0))
        return 0;
    gfx3d_buffer_span(b, bytes, 0, y0, (b->pitch / bytes) - 1, y1, begin, end);
    return 1;
}

/* After an operation that changed [begin, end), shown when color, and may hold [hold_begin, hold_end) back: the
   bytes told drawn once in memory, and while the renderer holds drawing those the CPU's accesses wait for, apart
   from the bytes its held draws still read, such as the textures a software batch samples as it draws. */
static void
wrote(gfx3d_guard_t *g, uint64_t begin, uint64_t end, int color, uint64_t hold_begin, uint64_t hold_end)
{
    gfx3d_extent_t reads;

    if (color && (begin < end))
        widen(&g->dirty_lo, &g->dirty_hi, begin, end);
    if (!gfx3d_deferred(g->renderer)) {
        tell_all(g);
        set_live(g, 0);
        return;
    }
    if (g->mode == GFX3D_GUARD_UNTRACKED)
        return;
    if (!atomic_load(&g->live)) {
        empty(&g->writes);
        empty(&g->reads);
    }
    if (hold_begin < hold_end)
        guard_bytes(&g->writes, hold_begin, hold_end);
    gfx3d_held_reads(g->renderer, &reads);
    if (reads.size)
        guard_bytes(&g->reads, reads.offset, (uint64_t) reads.offset + reads.size);
    set_live(g, 1);
}

void
gfx3d_guard_wrote(gfx3d_guard_t *g, uint32_t offset, uint32_t size, int color)
{
    wrote(g, offset, (uint64_t) offset + size, color, offset, (uint64_t) offset + size);
}

void
gfx3d_guard_drew(gfx3d_guard_t *g, const gfx3d_state_t *st, int y0, int y1)
{
    const unsigned int cbytes = gfx3d_bytes_per_pixel(st->color_format);
    uint64_t           begin  = 0;
    uint64_t           end    = 0;
    uint64_t           hold_begin;
    uint64_t           hold_end;

    y0 = (y0 > st->clip_top) ? y0 : st->clip_top;
    y1 = (y1 < (st->clip_bottom - 1)) ? y1 : (st->clip_bottom - 1);
    rows_of(&st->color_buffer, cbytes, y0, y1, &begin, &end);
    /* held: the clip rows of its buffers, which a renderer's copies of them cover */
    if (rows_of(&st->color_buffer, cbytes, st->clip_top, st->clip_bottom - 1, &hold_begin, &hold_end))
        wrote(g, begin, end, 1, hold_begin, hold_end);
    else
        wrote(g, begin, end, 1, 0, 0);
    if ((st->depth_test || st->depth_write || st->stencil_test)
        && rows_of(&st->depth_buffer, gfx3d_depth_bytes(st), st->clip_top, st->clip_bottom - 1, &hold_begin, &hold_end))
        wrote(g, 0, 0, 0, hold_begin, hold_end);
}

/* y as a row from lo to hi; fallback when it is not a number. */
static int
row_within(float y, int lo, int hi, int fallback)
{
    if (isnan(y))
        return fallback;
    return (y <= (float) lo) ? lo : ((y >= (float) hi) ? hi : (int) y);
}

void
gfx3d_guard_drew_triangle(gfx3d_guard_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                          const gfx3d_vertex_t *v2)
{
    const float top    = fminf(v0->y, fminf(v1->y, v2->y));
    const float bottom = fmaxf(v0->y, fmaxf(v1->y, v2->y));

    gfx3d_guard_drew(g, st, row_within(floorf(top) - 1.0f, st->clip_top, st->clip_bottom, st->clip_top),
                     row_within(ceilf(bottom) + 1.0f, st->clip_top, st->clip_bottom, st->clip_bottom));
}

void
gfx3d_guard_drew_spans(gfx3d_guard_t *g, const gfx3d_state_t *st, const gfx3d_fixed_span_t *spans, unsigned int count)
{
    int y0 = INT_MAX;
    int y1 = INT_MIN;

    for (unsigned int i = 0; i < count; i++) {
        if (spans[i].n <= 0)
            continue;
        y0 = (spans[i].y < y0) ? spans[i].y : y0;
        y1 = (spans[i].y > y1) ? spans[i].y : y1;
    }
    if (y0 <= y1)
        gfx3d_guard_drew(g, st, y0, y1);
}

void
gfx3d_guard_filled(gfx3d_guard_t *g, const gfx3d_fill_t *fill)
{
    uint64_t begin;
    uint64_t end;

    if (fill->buffer.memory || (fill->left >= fill->right) || (fill->top >= fill->bottom) || (fill->left < 0) || (fill->top < 0))
        return;
    gfx3d_buffer_span(&fill->buffer, fill->bytes, fill->left, fill->top, fill->right - 1, fill->bottom - 1, &begin, &end);
    wrote(g, begin, end, 1, begin, end);
}

void
gfx3d_guard_blitted(gfx3d_guard_t *g, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    gfx3d_blit_footprint(op, walk, gfx3d_renderer_memory(g->renderer)->size, &dst, &src);
    if (dst.size)
        gfx3d_guard_wrote(g, dst.offset, dst.size, 1);
}

void
gfx3d_guard_blitted_triangle(gfx3d_guard_t *g, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                             const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    gfx3d_blit_triangle_footprint(op, v0, v1, v2, pixel_center, gfx3d_renderer_memory(g->renderer)->size, &dst, &src);
    if (dst.size)
        gfx3d_guard_wrote(g, dst.offset, dst.size, 1);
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

/* Whether a CPU read of [offset, offset + size), or a store when store, waits for the renderer. */
static int
guarded(const gfx3d_guard_t *g, uint32_t offset, uint32_t size, int store)
{
    return atomic_load(&g->live) && (meets(&g->writes, offset, size) || (store && meets(&g->reads, offset, size)));
}

/* After the renderer put drawing over [offset, offset + size) into memory when landed, holding more when live: tells
   of those bytes, or of every byte drawn once it holds none. */
static void
took(gfx3d_guard_t *g, uint32_t offset, uint32_t size, int landed, int live)
{
    if (!live)
        tell_all(g);
    else if (landed)
        tell(g, offset, (uint32_t) ((((uint64_t) offset + size) < 0xffffffffull) ? (offset + size) : 0xffffffffu));
    set_live(g, live);
}

static void
cpu_access(gfx3d_guard_t *g, uint32_t offset, uint32_t size, int store)
{
    if (!guarded(g, offset, size, store))
        return;
    gfx3d_guard_take(g);
    if (atomic_load(&g->live))
        took(g, offset, size, 1, gfx3d_synchronize_range(g->renderer, offset, size));
    gfx3d_guard_give(g);
}

void
gfx3d_guard_cpu_access(gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    cpu_access(g, offset, size, 1);
}

void
gfx3d_guard_cpu_read(gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    cpu_access(g, offset, size, 0);
}

int
gfx3d_guard_cpu_access_try(gfx3d_guard_t *g, uint32_t offset, uint32_t size)
{
    int state = 0;

    if (!guarded(g, offset, size, 0))
        return 0;
    gfx3d_guard_take(g);
    if (atomic_load(&g->live)) {
        state = gfx3d_synchronize_try(g->renderer, offset, size);
        took(g, offset, size, state & GFX3D_SYNC_LANDED, gfx3d_deferred(g->renderer));
    }
    gfx3d_guard_give(g);
    return state;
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
