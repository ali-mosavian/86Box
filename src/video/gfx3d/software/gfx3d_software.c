/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the software backend, which draws each
 *          triangle into video memory as it comes, or with more than one
 *          thread batches triangles and draws them on that many threads
 *          (gfx3d_batch.c). A blit, or a line or a triangle of one, goes
 *          into memory at once, after the batch when it reads bytes the
 *          batch writes or writes bytes the batch reads or writes, else
 *          while the batch holds its triangles. A counted draw's pixels
 *          (gfx3d_state_t's count_pixels) count on the thread that draws
 *          them, the batch's as its flush adds them up.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include "gfx3d_internal.h"
#include "software/jit/gfx3d_jit.h"

typedef struct software_t {
    gfx3d_memory_t   mem;
    int              threads;
    gfx3d_batch_t   *batch; /* NULL: one thread */
    gfx3d_jit_mode_t jit_mode;
    gfx3d_jit_t     *jit;    /* NULL: the interpreter */
    gfx3d_counters_t counts; /* the counted draws' drawn on the caller's thread, and a closed batch's */
} software_t;

/* Batches with more than one thread; verify checks each row on the caller's thread, so it draws with one. */
static void
apply_threads(software_t *sw)
{
    if (sw->batch) {
        gfx3d_batch_flush(sw->batch);
        gfx3d_batch_take_counters(sw->batch, &sw->counts);
    }
    gfx3d_batch_close(sw->batch);
    sw->batch = gfx3d_batch_create(&sw->mem, (sw->jit_mode == GFX3D_JIT_VERIFY) ? 1 : sw->threads);
}

/* hardware is for the host GPU backends: this one is the CPU's */
static void *
software_init(const gfx3d_memory_t *mem, int hardware)
{
    software_t *sw = (software_t *) calloc(1, sizeof(software_t));

    (void) hardware;
    if (sw)
        sw->mem = *mem;
    return sw;
}

static void
software_close(void *priv)
{
    software_t *sw = (software_t *) priv;

    gfx3d_batch_close(sw->batch);
    gfx3d_jit_close(sw->jit);
    free(sw);
}

static int
software_draw(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
              const gfx3d_vertex_t *v2, float pixel_center)
{
    software_t            *sw       = (software_t *) priv;
    const gfx3d_compiled_t compiled = { sw->jit ? gfx3d_jit_span(sw->jit, state) : NULL,
                                        sw->jit_mode == GFX3D_JIT_VERIFY };

    if (sw->batch)
        gfx3d_batch_draw(sw->batch, state, compiled.fn, v0, v1, v2, pixel_center);
    else
        gfx3d_draw_triangle_rows(&sw->mem, state, v0, v1, v2, pixel_center, 0, 1, &compiled, &sw->counts);
    return 1;
}

static int
software_draw_line(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                   int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    software_t            *sw       = (software_t *) priv;
    const gfx3d_compiled_t compiled = { sw->jit ? gfx3d_jit_span(sw->jit, state) : NULL,
                                        sw->jit_mode == GFX3D_JIT_VERIFY };

    if (sw->batch)
        gfx3d_batch_draw_line(sw->batch, state, compiled.fn, v0, v1, last_pixel, pixel_center, stipple);
    else
        gfx3d_draw_line_rows(&sw->mem, state, v0, v1, last_pixel, pixel_center, 0, 1, &compiled, stipple, &sw->counts);
    return 1;
}

static void
software_synchronize(void *priv)
{
    software_t *sw = (software_t *) priv;

    if (sw->batch)
        gfx3d_batch_flush(sw->batch);
}

static int
software_synchronize_range(void *priv, uint32_t offset, uint32_t size)
{
    (void) offset;
    (void) size;
    software_synchronize(priv);
    return 0;
}

/* Draws the triangles the batch holds before a blit that writes dst and reads src, which needs them first. */
static void
order_footprint(software_t *sw, const gfx3d_blit_t *op, const gfx3d_extent_t *dst, const gfx3d_extent_t *src)
{
    const gfx3d_blit_source_kind_t kind  = op->source.kind;
    const int                      reads = (kind == GFX3D_BLIT_SRC_SURFACE) || (kind == GFX3D_BLIT_SRC_MONO);

    if (gfx3d_batch_conflicts(sw->batch, dst, op->dst.buffer.memory, src, reads ? op->source.surface.buffer.memory : NULL))
        gfx3d_batch_flush(sw->batch);
}

/* Draws the triangles the batch holds before a blit, or its line when walk is not NULL, that needs them first. */
static void
order_blit(software_t *sw, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    if (!sw->batch || !gfx3d_batch_pending(sw->batch))
        return;
    gfx3d_blit_footprint(op, walk, sw->mem.size, &dst, &src);
    order_footprint(sw, op, &dst, &src);
}

static int
software_blit(void *priv, const gfx3d_blit_t *op)
{
    software_t *sw = (software_t *) priv;

    order_blit(sw, op, NULL);
    gfx3d_blit_memory(&sw->mem, op);
    return GFX3D_BLIT_LANDED;
}

static int
software_blit_line(void *priv, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                   const gfx3d_line_pattern_t *pattern)
{
    software_t *sw = (software_t *) priv;

    order_blit(sw, op, walk);
    gfx3d_blit_line_memory(&sw->mem, op, walk, pattern);
    return GFX3D_BLIT_LANDED;
}

static int
software_fill(void *priv, const gfx3d_fill_t *fill)
{
    software_t          *sw   = (software_t *) priv;
    const gfx3d_extent_t none = { 0, 0 };
    gfx3d_extent_t       dst;

    if (sw->batch && gfx3d_batch_pending(sw->batch)) {
        dst = gfx3d_fill_footprint(fill, sw->mem.size);
        if (gfx3d_batch_conflicts(sw->batch, &dst, NULL, &none, NULL))
            gfx3d_batch_flush(sw->batch);
    }
    gfx3d_fill_memory(&sw->mem, fill);
    return GFX3D_BLIT_LANDED;
}

static int
software_blit_triangle(void *priv, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                       const gfx3d_vertex_t *v2, float pixel_center)
{
    software_t    *sw = (software_t *) priv;
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    if (sw->batch && gfx3d_batch_pending(sw->batch)) {
        gfx3d_blit_triangle_footprint(op, v0, v1, v2, pixel_center, sw->mem.size, &dst, &src);
        order_footprint(sw, op, &dst, &src);
    }
    gfx3d_blit_triangle_memory(&sw->mem, op, v0, v1, v2, pixel_center);
    return GFX3D_BLIT_LANDED;
}

static int
software_deferred(const void *priv)
{
    const software_t *sw = (const software_t *) priv;

    return sw->batch && gfx3d_batch_pending(sw->batch);
}

static void
software_held_reads(const void *priv, gfx3d_extent_t *reads)
{
    const software_t *sw = (const software_t *) priv;

    if (sw->batch)
        gfx3d_batch_sampled(sw->batch, reads);
}

static void
software_take_counters(void *priv, gfx3d_counters_t *counters)
{
    software_t *sw = (software_t *) priv;

    gfx3d_counters_take(counters, &sw->counts);
    if (sw->batch)
        gfx3d_batch_take_counters(sw->batch, counters);
}

static void
software_set_threads(void *priv, int threads)
{
    software_t *sw = (software_t *) priv;

    sw->threads = threads;
    apply_threads(sw);
}

static void
software_set_jit(void *priv, gfx3d_jit_mode_t mode)
{
    software_t *sw = (software_t *) priv;

    sw->jit_mode = gfx3d_jit_mode(mode);
    apply_threads(sw);
    gfx3d_jit_close(sw->jit);
    sw->jit = (sw->jit_mode == GFX3D_JIT_OFF) ? NULL : gfx3d_jit_create(gfx3d_jit_host_compile);
    if (sw->jit)
        gfx3d_jit_set_holder(sw->jit, software_synchronize, sw); /* the batch holds its draws' spans */
}

const gfx3d_backend_ops_t gfx3d_software_ops = {
    .init              = software_init,
    .close             = software_close,
    .draw              = software_draw,
    .draw_line         = software_draw_line,
    .synchronize       = software_synchronize,
    .synchronize_range = software_synchronize_range,
    .fill              = software_fill,
    .blit              = software_blit,
    .blit_line         = software_blit_line,
    .blit_triangle     = software_blit_triangle,
    .deferred          = software_deferred,
    .held_reads        = software_held_reads,
    .set_threads       = software_set_threads,
    .set_jit           = software_set_jit,
    .take_counters     = software_take_counters
};
