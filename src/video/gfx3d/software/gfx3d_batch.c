/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: draws batched for worker threads.
 *
 *          A draw goes into the batch with a copy of its state. When the
 *          batch is flushed, every worker walks the whole batch in the
 *          order it came and draws only its own rows, row y belonging to
 *          worker y % workers; of a colour buffer that interleaves, to
 *          worker (y >> log2_interleave) % workers, so that the workers
 *          share a card's rows. A row's pixels do not depend on the other
 *          rows, so no two workers write the same bytes, no pixel needs a
 *          lock, and every pixel sees the writes it would see drawn one
 *          triangle at a time: the output is the same.
 *
 *          That holds only while no draw reads bytes another worker
 *          writes. A draw whose textures overlap bytes the batch wrote,
 *          or that writes bytes the batch's textures cover, or whose
 *          colour rows lie in the batch's depth rows or depth rows in its
 *          colour rows, waits for the batch to be drawn first; so does a
 *          draw to other buffers, whose rows could lie in the bytes of
 *          the batch's rows. Bytes are tracked as ranges of the colour
 *          buffer, of the depth buffer and of the textures, each a whole
 *          number of the rows a draw can reach. Only the clip bounds a draw, not
 *          its rows, so a draw whose columns pass the end of a row writes
 *          the bytes of a later row, which another worker draws: it is
 *          drawn at once, after the batch, as is a draw whose own
 *          buffers share bytes. A memory told of what drawing writes
 *          hears of the rows each draw of the batch writes, colour,
 *          depth and stencil, ranges that touch joined, once the batch
 *          is drawn, on the caller's thread: the workers draw in a copy
 *          of it that tells no one.
 *
 *          Work drawn at once while the batch holds draws, as a blit,
 *          waits for the batch when it reads bytes the batch writes or
 *          writes bytes the batch reads or writes. Otherwise it lands
 *          before them to the same bytes: the draws read memory only as
 *          they are drawn, and it changed none they read or write. The
 *          batch draws only to video memory but may sample textures in
 *          other memory, which it keeps no account of: work writing other
 *          memory waits for a batch that samples any.
 *
 *          Each worker counts the fragments its rows of the counted
 *          draws pass (gfx3d_state_t's count_passed) apart, and the flush
 *          adds the counts up once every worker is done, so no count is
 *          shared while the workers draw.
 *
 *          Based on the ATI Rage 128's parallel rasterizer
 *          (src/video/vid_ati_rage128_raster.c),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <86box/thread.h>
#include "gfx3d_internal.h"

#define BATCH_MAX_WORKERS 16
#define BATCH_MAX_DRAWS   8192 /* drawn when full, to bound the time a synchronize waits */
#define BATCH_TOLD        16   /* ranges of written bytes kept apart for a memory told of them */

typedef struct range_t {
    uint64_t lo; /* empty when lo >= hi */
    uint64_t hi;
} range_t;

/* A state as it was drawn with, the palettes of the stages it reads copied: the caller may change them before the
   batch is drawn. */
typedef struct stored_state_t {
    gfx3d_state_t    state;
    gfx3d_compiled_t compiled; /* looked up by the thread that fills the batch; the workers only call it */
    uint32_t         palette[GFX3D_MAX_TEXTURES][256];
} stored_state_t;

/* A draw as its caller hands it over, its vertices the caller's. */
typedef struct draw_call_t {
    float                 pixel_center;
    int                   line;       /* a line from v[0] to v[1] */
    int                   last_pixel; /* the line's */
    const gfx3d_vertex_t *v[3];
    const gfx3d_line_stipple_t *stipple; /* the line's; NULL: none */
} draw_call_t;

/* A draw the batch keeps: a draw_call_t with its vertices copied. A stippled line's stipple goes in the batch's
   stipples, so a triangle's record keeps its size. */
typedef struct batch_draw_t {
    uint32_t       state; /* index into the batch's states */
    float          pixel_center;
    int            line; /* 0 a triangle, 1 a line, 2 + k a line stippled by stipples[k] */
    int            last_pixel;
    gfx3d_vertex_t v[3];
} batch_draw_t;

typedef struct worker_t {
    gfx3d_batch_t *batch;
    unsigned int   row;
    uint64_t       passed; /* the worker's own, read by the flush once it is done */
    thread_t      *thread;
    event_t       *wake; /* a batch is ready, or the batch is closing */
    event_t       *done; /* this worker drew the batch */
} worker_t;

struct gfx3d_batch_t {
    gfx3d_memory_t mem;
    gfx3d_memory_t quiet; /* the same, telling no one: the workers' */
    unsigned int   workers;
    int            running; /* cleared to stop the workers */

    batch_draw_t *draws;
    uint32_t      draw_count;

    gfx3d_line_stipple_t *stipples; /* the stippled lines' */
    uint32_t              stipple_count;

    stored_state_t *states;
    uint32_t        state_count;
    uint32_t        state_cap;

    /* the buffers the batch draws to, and the bytes of video memory it reads and writes */
    gfx3d_buffer_t color_buffer;
    gfx3d_format_t color_format;
    int            depth_valid;
    gfx3d_buffer_t depth_buffer;
    unsigned int   depth_bits;
    range_t        color_written; /* read too, by blending and masks */
    range_t        depth_used;    /* read or written */
    range_t        depth_written; /* by depth writes or the stencil test */
    range_t        sampled;
    int            sampled_other; /* a texture in other memory */
    /* for a memory told of writes, the bytes each draw wrote, ranges that touch joined */
    range_t      told[BATCH_TOLD];
    unsigned int told_count;
    uint64_t     passed; /* counted draws' fragments in memory, the workers' added at a flush */

    worker_t worker[BATCH_MAX_WORKERS];
};

static int
overlap(const range_t *a, const range_t *b)
{
    return (a->lo < a->hi) && (b->lo < b->hi) && (a->lo < b->hi) && (b->lo < a->hi);
}

static void
widen(range_t *r, const range_t *by)
{
    if (by->lo >= by->hi)
        return;
    if (r->lo >= r->hi) {
        *r = *by;
        return;
    }
    if (by->lo < r->lo)
        r->lo = by->lo;
    if (by->hi > r->hi)
        r->hi = by->hi;
}

/* The bytes of rows y0 to y1 of a buffer of pixels of bytes: whole rows, whole rows of tiles or of a swizzle's blocks,
   or all of a buffer in a Morton order. */
static range_t
rows_range(const gfx3d_buffer_t *b, unsigned int bytes, int y0, int y1)
{
    range_t r = { 0, 0 };

    if (y0 > y1)
        return r;
    if (gfx3d_layout_morton(b->layout)) { /* rows interleave: all of it */
        r.lo = b->offset;
        r.hi = b->offset + gfx3d_morton_bytes(b, bytes);
        return r;
    }
    if (b->layout == GFX3D_LAYOUT_SWIZZLE) {
        gfx3d_buffer_span(b, bytes, 0, y0, (int) (b->pitch / bytes) - 1, y1, &r.lo, &r.hi);
        return r;
    }
    y0   = (int) ((uint32_t) y0 >> (b->log2_interleave + b->log2_tile_height));
    y1   = (int) ((uint32_t) y1 >> (b->log2_interleave + b->log2_tile_height));
    r.lo = b->offset + (uint64_t) (uint32_t) y0 * b->pitch;
    r.hi = b->offset + ((uint64_t) (uint32_t) y1 + 1) * b->pitch;
    return r;
}

/* Whether columns x0 to x1 of rows y0 to y1 of a buffer, pixels of bytes each, reach past the bytes of their row:
   before its start, or past its end into the next row, or the next row of tiles or of a swizzle's blocks; or of a
   buffer in a Morton order, past its size, where they wrap to other rows. */
static int
passes_row(const gfx3d_buffer_t *b, int x0, int x1, int y0, int y1, unsigned int bytes)
{
    const uint32_t row = (b->layout == GFX3D_LAYOUT_TILES) ? (b->pitch >> b->log2_tile_height) : b->pitch;

    if (gfx3d_layout_morton(b->layout))
        return (x0 < 0) || (y0 < 0) || ((uint32_t) x1 >> b->log2_width) || ((uint32_t) y1 >> b->log2_height);
    if (b->layout == GFX3D_LAYOUT_SWIZZLE)
        return (x0 < 0) || (y0 < 0) || (((uint32_t) x1 >> b->swizzle->log2_block_width) >= (b->pitch / (bytes << b->swizzle->log2_block_width)));
    return (x0 < 0) || (((uint64_t) (uint32_t) x1 + 1) * bytes > row);
}

/* The column of the first pixel centre at or right of x, as the walk takes it, in int's range; NaN stays NaN. A
   span the walk draws lies between its triangle's vertices: no rounding takes an edge past the vertex it ends at. */
static double
walk_column(float x, double pixel_center)
{
    return ceil(((x < -1e9f) ? -1e9 : ((x > 1e9f) ? 1e9 : x)) - pixel_center);
}

/* The range of an extent of memory. */
static range_t
extent_range(const gfx3d_extent_t *e)
{
    const range_t r = { e->offset, (uint64_t) e->offset + e->size };

    return r;
}

/* Whether two memories share bytes. */
static int
shares_bytes(const gfx3d_memory_t *a, const gfx3d_memory_t *b)
{
    const uintptr_t pa = (uintptr_t) a->base;
    const uintptr_t pb = (uintptr_t) b->base;

    return (pa < (pb + b->size)) && (pb < (pa + a->size));
}

/* The bytes a texture's levels span, but for those in other memory, which set other, and all of the memory for those
   it reads through other pages. */
static range_t
texture_range(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, int *other)
{
    const unsigned int    levels = gfx3d_last_level(tex) + 1;
    const gfx3d_memory_t *tmem   = tex->memory ? tex->memory : mem;
    range_t               r      = { 0, 0 };

    for (unsigned int l = 0; (l < levels) && (l < GFX3D_MAX_LEVELS); l++) {
        const gfx3d_memory_t *lmem = gfx3d_level_memory(tmem, tex, l);
        range_t               level;

        if (lmem->base != mem->base) {
            *other = 1;
            continue;
        }
        if ((lmem->pages != mem->pages) || (lmem->page_shift != mem->page_shift)) {
            /* the same bytes through other pages: any of them */
            level.lo = 0;
            level.hi = mem->size;
        } else
            gfx3d_level_bytes(tex, l, &level.lo, &level.hi);
        widen(&r, &level);
    }
    return r;
}

/* Draws the rows of row of rows of a draw, counting to passed, as gfx3d_draw_triangle_rows. */
static void
draw_rows(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const draw_call_t *c, unsigned int row, unsigned int rows,
          const gfx3d_compiled_t *compiled, uint64_t *passed)
{
    if (c->line)
        gfx3d_draw_line_rows(mem, st, c->v[0], c->v[1], c->last_pixel, c->pixel_center, row, rows, compiled,
                             c->stipple, passed);
    else
        gfx3d_draw_triangle_rows(mem, st, c->v[0], c->v[1], c->v[2], c->pixel_center, row, rows, compiled, passed);
}

static void
batch_run(gfx3d_batch_t *b, worker_t *w)
{
    for (uint32_t i = 0; i < b->draw_count; i++) {
        const batch_draw_t   *d = &b->draws[i];
        const stored_state_t *s = &b->states[d->state];
        const draw_call_t     c = {
            d->pixel_center, d->line, d->last_pixel, { &d->v[0], &d->v[1], &d->v[2] },
               (d->line > 1) ? &b->stipples[d->line - 2] : NULL
        };

        draw_rows(&b->quiet, &s->state, &c, w->row, b->workers, &s->compiled, &w->passed);
    }
}

static void
worker_thread(void *priv)
{
    worker_t      *w = (worker_t *) priv;
    gfx3d_batch_t *b = w->batch;

    for (;;) {
        thread_wait_event(w->wake, -1);
        thread_reset_event(w->wake);
        if (!b->running)
            break;
        batch_run(b, w);
        thread_set_event(w->done);
    }
}

/* Keeps a range of bytes a draw writes, for the memory's written: joined to one it touches, else apart, or when
   there is no room joined to the nearest. */
static void
keep_told(gfx3d_batch_t *b, const range_t *r)
{
    unsigned int nearest = 0;
    uint64_t     gap     = UINT64_MAX;

    if (r->lo >= r->hi)
        return;
    for (unsigned int i = 0; i < b->told_count; i++) {
        const range_t *t = &b->told[i];
        const uint64_t g = (r->hi < t->lo) ? (t->lo - r->hi) : ((t->hi < r->lo) ? (r->lo - t->hi) : 0);

        if (g < gap) {
            gap     = g;
            nearest = i;
        }
    }
    if ((gap == 0) || (b->told_count == BATCH_TOLD)) {
        widen(&b->told[nearest], r);
        return;
    }
    b->told[b->told_count++] = *r;
}

/* Tells the memory of the ranges kept, on the caller's thread. */
static void
tell_kept(gfx3d_batch_t *b)
{
    for (unsigned int i = 0; i < b->told_count; i++) {
        const range_t *r = &b->told[i];

        if (r->lo < b->mem.size)
            gfx3d_memory_written(&b->mem, (uint32_t) r->lo, (uint32_t) (((r->hi < b->mem.size) ? r->hi : b->mem.size) - r->lo));
    }
    b->told_count = 0;
}

void
gfx3d_batch_flush(gfx3d_batch_t *b)
{
    if (b->draw_count) {
        for (unsigned int i = 0; i < b->workers; i++)
            thread_set_event(b->worker[i].wake);
        for (unsigned int i = 0; i < b->workers; i++) {
            thread_wait_event(b->worker[i].done, -1);
            thread_reset_event(b->worker[i].done);
            b->passed += b->worker[i].passed;
            b->worker[i].passed = 0;
        }
        tell_kept(b);
    }
    b->draw_count    = 0;
    b->stipple_count = 0;
    b->state_count   = 0;
    b->depth_valid   = 0;
    b->sampled_other = 0;
    memset(&b->color_written, 0, sizeof(b->color_written));
    memset(&b->depth_used, 0, sizeof(b->depth_used));
    memset(&b->depth_written, 0, sizeof(b->depth_written));
    memset(&b->sampled, 0, sizeof(b->sampled));
}

uint64_t
gfx3d_batch_take_passed(gfx3d_batch_t *b)
{
    const uint64_t passed = b->passed;

    b->passed = 0;
    return passed;
}

unsigned int
gfx3d_batch_pending(const gfx3d_batch_t *b)
{
    return b->draw_count;
}

unsigned int
gfx3d_batch_states(const gfx3d_batch_t *b)
{
    return b->state_count;
}

void
gfx3d_batch_sampled(const gfx3d_batch_t *b, gfx3d_extent_t *sampled)
{
    const int some = b->draw_count && (b->sampled.hi > b->sampled.lo);

    sampled->offset = some ? (uint32_t) b->sampled.lo : 0;
    sampled->size   = some ? (uint32_t) (b->sampled.hi - b->sampled.lo) : 0;
}

/* The state as stored: st with its palettes in the stored copy's. Equal in the bytes that decide its draws
   (gfx3d_states_alike) means the same draw state. The texture stages st reads are compared one by one, and the bytes
   around the stages in place. */
static int
same_state(const stored_state_t *s, const gfx3d_state_t *st)
{
    const size_t   before = offsetof(gfx3d_state_t, texture);
    const uint8_t *a      = (const uint8_t *) &s->state;
    const uint8_t *b      = (const uint8_t *) st;

    if (memcmp(a, b, before) || memcmp(a + GFX3D_STATE_TAIL, b + GFX3D_STATE_TAIL, sizeof(*st) - GFX3D_STATE_TAIL))
        return 0;
    for (unsigned int i = 0; i < gfx3d_stages_read(st); i++) {
        const gfx3d_texture_t *tex = &st->texture[i];
        gfx3d_texture_t        probe;

        if (tex->palette) {
            if (memcmp(s->palette[i], tex->palette, sizeof(s->palette[i])))
                return 0;
            probe         = *tex;
            probe.palette = s->palette[i];
            tex           = &probe;
        }
        if (memcmp(&s->state.texture[i], tex, sizeof(*tex)))
            return 0;
    }
    return 1;
}

/* Points the paletted textures a stored state reads at its own copies of the palettes; a stage past the count, never
   read, keeps what it held. */
static void
bind_palettes(stored_state_t *s)
{
    for (unsigned int i = 0; i < gfx3d_stages_read(&s->state); i++)
        if (s->state.texture[i].palette)
            s->state.texture[i].palette = s->palette[i];
}

/* The index of the state in the batch: the last one when it is the same, else a new copy. */
static int
intern_state(gfx3d_batch_t *b, const gfx3d_state_t *st, gfx3d_span_fn fn, uint32_t *index)
{
    stored_state_t *s;

    if (b->state_count && same_state(&b->states[b->state_count - 1], st)) {
        *index = b->state_count - 1;
        return 1;
    }
    if (b->state_count == b->state_cap) {
        const uint32_t  cap = b->state_cap ? (b->state_cap * 2) : 16;
        stored_state_t *n   = (stored_state_t *) realloc(b->states, cap * sizeof(*n));

        if (!n)
            return 0;
        b->states    = n;
        b->state_cap = cap;
        for (uint32_t i = 0; i < b->state_count; i++) /* the block may have moved */
            bind_palettes(&n[i]);
    }
    s                  = &b->states[b->state_count];
    s->state           = *st;
    s->compiled.fn     = fn;
    s->compiled.verify = 0;
    for (unsigned int i = 0; i < gfx3d_stages_read(st); i++)
        if (st->texture[i].palette)
            memcpy(s->palette[i], st->texture[i].palette, sizeof(s->palette[i]));
    bind_palettes(s);
    *index = b->state_count++;
    return 1;
}

/* Whether work that reads bytes read and writes bytes written of video memory needs the batch drawn first: it reads
   bytes the batch writes, or writes bytes the batch reads or writes. color and depth are bytes it reads and writes as
   rows of the batch's own colour and depth buffers, which the workers draw after the batch's rows of the same
   buffer, but not of the other. */
static int
conflicts(const gfx3d_batch_t *b, const range_t *read, const range_t *written, const range_t *color,
          const range_t *depth)
{
    return overlap(read, &b->color_written) || overlap(read, &b->depth_written) || overlap(written, &b->color_written)
        || overlap(written, &b->depth_used) || overlap(written, &b->sampled) || overlap(color, &b->depth_used)
        || overlap(color, &b->sampled) || overlap(depth, &b->color_written) || overlap(depth, &b->sampled);
}

int
gfx3d_batch_conflicts(const gfx3d_batch_t *b, const gfx3d_extent_t *written, const gfx3d_memory_t *written_memory,
                      const gfx3d_extent_t *read, const gfx3d_memory_t *read_memory)
{
    const range_t none = { 0, 0 };
    const range_t w    = extent_range(written);
    const range_t r    = extent_range(read);

    if (!b->draw_count)
        return 0;
    /* other memory the batch only samples, and keeps no account of; one over video memory's bytes holds bytes the
       extents leave out */
    if ((written_memory && (b->sampled_other || shares_bytes(written_memory, &b->mem)))
        || (read_memory && shares_bytes(read_memory, &b->mem)))
        return 1;
    return conflicts(b, &r, &w, &none, &none);
}

/* Adds a draw whose pixels lie in columns x0 to x1 and rows y0 to y1 of the clip, or draws it on the caller's thread
   when the batch cannot hold it. */
static void
batch_add(gfx3d_batch_t *b, const gfx3d_state_t *st, gfx3d_span_fn fn, const draw_call_t *call, int x0, int x1, int y0,
          int y1)
{
    const int          uses_depth = st->depth_test || st->depth_write || st->stencil_test;
    const unsigned int cbytes     = gfx3d_bytes_per_pixel(st->color_format);
    const unsigned int zbytes     = gfx3d_depth_bytes(st);
    const range_t      color      = rows_range(&st->color_buffer, cbytes, y0, y1);
    const range_t      depth      = uses_depth ? rows_range(&st->depth_buffer, zbytes, y0, y1) : (range_t) { 0, 0 };
    const int          past       = (x0 <= x1)
        && (passes_row(&st->color_buffer, x0, x1, y0, y1, cbytes) || (uses_depth && passes_row(&st->depth_buffer, x0, x1, y0, y1, zbytes)));
    const range_t          none          = { 0, 0 };
    range_t                sampled       = { 0, 0 };
    int                    sampled_other = 0;
    uint32_t               index;
    batch_draw_t          *d;
    const gfx3d_texture_t *textures[GFX3D_SAMPLED_TEXTURES];
    const unsigned int     ntextures = gfx3d_sampled_textures(st, textures);

    for (unsigned int i = 0; i < ntextures; i++) {
        const range_t t = texture_range(&b->mem, textures[i], &sampled_other);

        widen(&sampled, &t);
    }

    if (b->draw_count
        && (!gfx3d_same_buffer(&b->color_buffer, &st->color_buffer) || (b->color_format != st->color_format)
            || (uses_depth && b->depth_valid
                && (!gfx3d_same_buffer(&b->depth_buffer, &st->depth_buffer) || (b->depth_bits != st->depth_bits)))
            || conflicts(b, &sampled, &none, &color, &depth) || (b->draw_count == BATCH_MAX_DRAWS)))
        gfx3d_batch_flush(b);

    /* a draw past its rows, or whose own buffers share bytes, would have two workers write the same bytes, and the
       batch keeps no account of other memory: drawn on the caller's thread */
    if (past || overlap(&color, &depth) || overlap(&sampled, &color) || overlap(&sampled, &depth)
        || st->color_buffer.memory || (uses_depth && st->depth_buffer.memory) || !intern_state(b, st, fn, &index)) {
        const gfx3d_compiled_t compiled = { fn, 0 };

        gfx3d_batch_flush(b);
        draw_rows(&b->mem, st, call, 0, 1, &compiled, &b->passed);
        return;
    }

    if (!b->draw_count) {
        b->color_buffer = st->color_buffer;
        b->color_format = st->color_format;
    }
    if (uses_depth && !b->depth_valid) {
        b->depth_valid  = 1;
        b->depth_buffer = st->depth_buffer;
        b->depth_bits   = st->depth_bits;
    }
    widen(&b->color_written, &color);
    widen(&b->depth_used, &depth);
    if (st->depth_write || st->stencil_test)
        widen(&b->depth_written, &depth);
    widen(&b->sampled, &sampled);
    b->sampled_other |= sampled_other;
    if (b->mem.written) {
        keep_told(b, &color);
        if (st->depth_write || (st->stencil_test && st->stencil_write_mask))
            keep_told(b, &depth);
    }

    /* filled in place from the caller's vertices: a record built on the stack and copied in reloads its vertices'
       stores across their bounds, which a vertex not a multiple of 16 bytes stalls */
    d               = &b->draws[b->draw_count++];
    d->state        = index;
    d->pixel_center = call->pixel_center;
    d->line         = call->line;
    d->last_pixel   = call->last_pixel;
    for (unsigned int k = 0; k < 3; k++)
        d->v[k] = *call->v[k];
    if (call->stipple) {
        b->stipples[b->stipple_count] = *call->stipple;
        d->line                       = 2 + (int) b->stipple_count++;
    }
}

void
gfx3d_batch_draw(gfx3d_batch_t *b, const gfx3d_state_t *st, gfx3d_span_fn fn, const gfx3d_vertex_t *v0,
                 const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    const float       xmin = fminf(v0->x, fminf(v1->x, v2->x));
    const float       xmax = fmaxf(v0->x, fmaxf(v1->x, v2->x));
    const float       ymin = fminf(v0->y, fminf(v1->y, v2->y));
    const float       ymax = fmaxf(v0->y, fmaxf(v1->y, v2->y));
    const draw_call_t call = {
        pixel_center, 0, 0, { v0, v1, v2 }
    };
    double xlo;
    double xhi;

    if (!(ymin <= ymax) || !isfinite(ymin) || !isfinite(ymax))
        return; /* draws nothing, as gfx3d_draw_triangle */
    /* every row the walk can reach, one more each way; every column, exactly, so a draw that reaches the end of its
       rows stays in the batch; NaN reaches the whole clip */
    xlo = walk_column(xmin, pixel_center);
    xhi = walk_column(xmax, pixel_center) - 1.0;
    batch_add(b, st, fn, &call, (xlo > (double) st->clip_left) ? (int) xlo : st->clip_left,
              (xhi < (double) (st->clip_right - 1)) ? (int) xhi : (st->clip_right - 1),
              (ymin - 1.0f > (float) st->clip_top) ? (int) floorf(ymin) - 1 : st->clip_top,
              (ymax + 1.0f < (float) (st->clip_bottom - 1)) ? (int) ceilf(ymax) + 1 : (st->clip_bottom - 1));
}

void
gfx3d_batch_draw_line(gfx3d_batch_t *b, const gfx3d_state_t *st, gfx3d_span_fn fn, const gfx3d_vertex_t *v0,
                      const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    const draw_call_t call = {
        pixel_center, 1, last_pixel, { v0, v1, v1 },
           stipple
    };
    int x0;
    int y0;
    int x1;
    int y1;

    if (!gfx3d_line_bounds(v0, v1, last_pixel, pixel_center, &x0, &y0, &x1, &y1))
        return; /* draws nothing, as gfx3d_draw_line */
    /* exactly the pixels it draws, inside the clip */
    batch_add(b, st, fn, &call, (x0 > st->clip_left) ? x0 : st->clip_left, (x1 < (st->clip_right - 1)) ? x1 : (st->clip_right - 1),
              (y0 > st->clip_top) ? y0 : st->clip_top, (y1 < (st->clip_bottom - 1)) ? y1 : (st->clip_bottom - 1));
}

gfx3d_batch_t *
gfx3d_batch_create(const gfx3d_memory_t *mem, int threads)
{
    gfx3d_batch_t *b;

    if (threads < 2)
        return NULL;
    b = (gfx3d_batch_t *) calloc(1, sizeof(gfx3d_batch_t));
    if (!b)
        return NULL;
    b->mem           = *mem;
    b->quiet         = *mem;
    b->quiet.written = NULL;
    b->workers       = (threads > BATCH_MAX_WORKERS) ? BATCH_MAX_WORKERS : (unsigned int) threads;
    b->draws   = (batch_draw_t *) malloc(BATCH_MAX_DRAWS * sizeof(batch_draw_t));
    b->stipples      = (gfx3d_line_stipple_t *) malloc(BATCH_MAX_DRAWS * sizeof(gfx3d_line_stipple_t));
    if (!b->draws || !b->stipples) {
        free(b->draws);
        free(b->stipples);
        free(b);
        return NULL;
    }
    b->running = 1;
    for (unsigned int i = 0; i < b->workers; i++) {
        worker_t *w = &b->worker[i];

        w->batch  = b;
        w->row    = i;
        w->wake   = thread_create_event();
        w->done   = thread_create_event();
        w->thread = thread_create_named(worker_thread, w, "gfx3d_raster");
    }
    return b;
}

void
gfx3d_batch_close(gfx3d_batch_t *b)
{
    if (!b)
        return;
    gfx3d_batch_flush(b);
    b->running = 0;
    for (unsigned int i = 0; i < b->workers; i++) {
        thread_set_event(b->worker[i].wake);
        thread_wait(b->worker[i].thread);
        thread_destroy_event(b->worker[i].wake);
        thread_destroy_event(b->worker[i].done);
    }
    free(b->states);
    free(b->draws);
    free(b->stipples);
    free(b);
}
