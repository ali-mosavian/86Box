/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the renderer, which runs one backend out
 *          of the table of those built in: the one asked for, or the
 *          first after it in the order of GFX3D_BACKEND_AUTO that the
 *          host runs on a GPU. Every draw goes to that one backend. A draw, a
 *          blit or a line of one it refuses is drawn in memory, that one
 *          alone, once what the backend drew over the bytes it reads and
 *          writes is there, and the backend is told of the bytes it
 *          wrote.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "gfx3d_internal.h"

struct gfx3d_renderer_t {
    const gfx3d_backend_ops_t *ops;
    gfx3d_backend_t            backend;
    void                      *priv;
    gfx3d_memory_t             mem;
    int                        coverage; /* draws count what they cover */
    gfx3d_counters_t           counts;   /* the counted draws' drawn in memory, and the backend's taken */
};

static const struct {
    const char                *name;
    const gfx3d_backend_ops_t *ops; /* NULL: not built */
} backends[GFX3D_BACKEND_COUNT] = {
    [GFX3D_BACKEND_SOFTWARE] = { "software", &gfx3d_software_ops },
    [GFX3D_BACKEND_OPENGL]   = { "opengl",   GFX3D_OPENGL_OPS    },
    [GFX3D_BACKEND_VULKAN]   = { "vulkan",   GFX3D_VULKAN_OPS    },
    [GFX3D_BACKEND_METAL]    = { "metal",    GFX3D_METAL_OPS     }
};

/* The order backends are tried in, each when the one before cannot start on a GPU. */
static const gfx3d_backend_t order[] = {
#ifdef __APPLE__
    GFX3D_BACKEND_METAL,
#else
    GFX3D_BACKEND_VULKAN,
#endif
    GFX3D_BACKEND_OPENGL,
    GFX3D_BACKEND_SOFTWARE
};

/* Opens a backend on the renderer; 0 when it is not built, the host cannot run it, or with hardware its device
   rasterizes on the CPU. */
static int
open_backend(gfx3d_renderer_t *renderer, const gfx3d_memory_t *mem, gfx3d_backend_t backend, int hardware)
{
    if (!backends[backend].ops)
        return 0;
    renderer->priv = backends[backend].ops->init(mem, hardware);
    if (!renderer->priv)
        return 0;
    renderer->backend = backend;
    renderer->ops     = backends[backend].ops;
    pclog("gfx3d: drawing with %s\n", backends[backend].name);
    return 1;
}

gfx3d_renderer_t *
gfx3d_renderer_create(const gfx3d_memory_t *mem, gfx3d_backend_t backend)
{
    gfx3d_renderer_t *renderer = (gfx3d_renderer_t *) calloc(1, sizeof(gfx3d_renderer_t));
    size_t            first    = 0;

    if (!renderer)
        return NULL;
    renderer->mem = *mem;
    /* the one asked for by name on any device it has */
    if ((backend < GFX3D_BACKEND_COUNT) && open_backend(renderer, mem, backend, 0))
        return renderer;
    /* the asked for one's successors in the order, or all of it, on a GPU */
    for (size_t i = 0; i < (sizeof(order) / sizeof(order[0])); i++)
        if (order[i] == backend)
            first = i + 1;
    for (size_t i = first; i < (sizeof(order) / sizeof(order[0])); i++)
        if (open_backend(renderer, mem, order[i], 1))
            return renderer;
    free(renderer);
    return NULL;
}

void
gfx3d_renderer_close(gfx3d_renderer_t *renderer)
{
    if (!renderer)
        return;
    renderer->ops->close(renderer->priv);
    free(renderer);
}

gfx3d_backend_t
gfx3d_renderer_backend(const gfx3d_renderer_t *renderer)
{
    return renderer->backend;
}

const gfx3d_memory_t *
gfx3d_renderer_memory(const gfx3d_renderer_t *renderer)
{
    return &renderer->mem;
}

void
gfx3d_held_reads(const gfx3d_renderer_t *renderer, gfx3d_extent_t *reads)
{
    reads->offset = 0;
    reads->size   = 0;
    if (renderer->ops->held_reads)
        renderer->ops->held_reads(renderer->priv, reads);
}

void
gfx3d_renderer_set_threads(gfx3d_renderer_t *renderer, int threads)
{
    if (renderer->ops->set_threads)
        renderer->ops->set_threads(renderer->priv, threads);
}

void
gfx3d_renderer_set_coverage(gfx3d_renderer_t *renderer, int count)
{
    renderer->coverage = count;
}

void
gfx3d_renderer_counters(gfx3d_renderer_t *renderer, gfx3d_counters_t *counters)
{
    if (renderer->ops->take_counters)
        renderer->ops->take_counters(renderer->priv, &renderer->counts);
    *counters = renderer->counts;
}

void
gfx3d_renderer_set_counters(gfx3d_renderer_t *renderer, const gfx3d_counters_t *counters)
{
    gfx3d_counters_t dropped = { 0 };

    if (renderer->ops->take_counters)
        renderer->ops->take_counters(renderer->priv, &dropped);
    renderer->counts = *counters;
}

uint64_t
gfx3d_renderer_passed(gfx3d_renderer_t *renderer)
{
    gfx3d_counters_t c;

    gfx3d_renderer_counters(renderer, &c);
    return c.passed;
}

void
gfx3d_renderer_set_passed(gfx3d_renderer_t *renderer, uint64_t passed)
{
    gfx3d_counters_t c;

    gfx3d_renderer_counters(renderer, &c);
    c.passed = passed;
    gfx3d_renderer_set_counters(renderer, &c);
}

gfx3d_coverage_t
gfx3d_coverage_of(const gfx3d_state_t *state, uint64_t fragments)
{
    const unsigned int     written = (state->color_write_mask & gfx3d_pack_color(state->color_format, 0xffffffff)) != 0;
    const unsigned int     color   = written ? gfx3d_bytes_per_pixel(state->color_format) : 0;
    const unsigned int     depth   = gfx3d_depth_bytes(state);
    const unsigned int     reads   = state->depth_test || state->stencil_test;
    const unsigned int     writes  = state->depth_write || (state->stencil_test && state->stencil_write_mask);
    const gfx3d_texture_t *sampled[GFX3D_SAMPLED_TEXTURES];
    const unsigned int     textures = gfx3d_sampled_textures(state, sampled);
    gfx3d_coverage_t       c;
    const unsigned int     dest  = state->blend || (gfx3d_rop_operands(state->rop) & GFX3D_ROP_D);
    uint64_t               bytes = (uint64_t) color * (1 + dest) + (uint64_t) depth * (reads + writes);

    for (unsigned int i = 0; i < textures; i++) {
        const unsigned int texel = gfx3d_bytes_per_pixel(sampled[i]->format);

        bytes += texel ? texel : 1;
    }
    c.fragments = fragments;
    c.bytes     = fragments * bytes;
    return c;
}

gfx3d_coverage_t
gfx3d_fill_coverage(const gfx3d_fill_t *fill)
{
    gfx3d_coverage_t c = { 0, 0 };

    if ((fill->right > fill->left) && (fill->bottom > fill->top)) {
        c.fragments = (uint64_t) (fill->right - fill->left) * (uint64_t) (fill->bottom - fill->top);
        c.bytes     = c.fragments * fill->bytes;
    }
    return c;
}

void
gfx3d_renderer_set_jit(gfx3d_renderer_t *renderer, gfx3d_jit_mode_t mode)
{
    if (renderer->ops->set_jit)
        renderer->ops->set_jit(renderer->priv, mode);
}

/* Readies the memory for an operation drawn in it, that one alone: what the backend drew over the bytes it reads and
   writes goes there first. */
static void
before_memory(gfx3d_renderer_t *renderer, const gfx3d_extent_t *reads, unsigned int nreads, const gfx3d_extent_t *writes,
              unsigned int nwrites)
{
    for (unsigned int i = 0; i < nreads; i++)
        gfx3d_synchronize_range(renderer, reads[i].offset, reads[i].size);
    for (unsigned int i = 0; i < nwrites; i++)
        gfx3d_synchronize_range(renderer, writes[i].offset, writes[i].size);
}

/* Tells the backend of the bytes an operation drawn in memory wrote, before its copies of them are used again. */
static void
after_memory(gfx3d_renderer_t *renderer, const gfx3d_extent_t *writes, unsigned int nwrites)
{
    for (unsigned int i = 0; i < nwrites; i++)
        gfx3d_cpu_written(renderer, writes[i].offset, writes[i].size);
}

/* The bytes a draw over columns x0 to x1 and rows y0 to y1 reads and writes, inside its clip, readied for drawing it
   in memory; returns the writes. */
static unsigned int
draw_in_memory(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, int x0, int y0, int x1, int y1,
               gfx3d_extent_t writes[2])
{
    gfx3d_extent_t reads[GFX3D_DRAW_READS];
    unsigned int   nreads;
    unsigned int   nwrites;

    x0      = (x0 > state->clip_left) ? x0 : state->clip_left;
    y0      = (y0 > state->clip_top) ? y0 : state->clip_top;
    x1      = (x1 < (state->clip_right - 1)) ? x1 : (state->clip_right - 1);
    y1      = (y1 < (state->clip_bottom - 1)) ? y1 : (state->clip_bottom - 1);
    nwrites = gfx3d_draw_footprint(state, renderer->mem.size, x0, y0, x1, y1, writes, reads, &nreads);
    before_memory(renderer, reads, nreads, writes, nwrites);
    return nwrites;
}

/* A float bound of a draw as a pixel a step past it, held to int's range; NaN takes the whole clip. */
static int
bound(float v, int past, int whole)
{
    if (!(v == v))
        return whole;
    if (v < -1e9f)
        return -1000000000;
    if (v > 1e9f)
        return 1000000000;
    return (past < 0) ? ((int) floorf(v) - 1) : ((int) ceilf(v) + 1);
}

/* Whether the state is a span state, which only gfx3d_draw_spans draws. */
static inline int
span_state(const gfx3d_state_t *state)
{
    return state->span_color.bits != 0;
}

/* A triangle the backend refused, drawn in memory: out of line, so a draw the backend takes pays nothing for it. */
__attribute__((noinline)) static void
draw_refused(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
             const gfx3d_vertex_t *v2, float pixel_center)
{
    gfx3d_extent_t     writes[2];
    const unsigned int nwrites = draw_in_memory(renderer, state, bound(fminf(v0->x, fminf(v1->x, v2->x)), -1, state->clip_left),
                                                bound(fminf(v0->y, fminf(v1->y, v2->y)), -1, state->clip_top),
                                                bound(fmaxf(v0->x, fmaxf(v1->x, v2->x)), 1, state->clip_right),
                                                bound(fmaxf(v0->y, fmaxf(v1->y, v2->y)), 1, state->clip_bottom), writes);

    gfx3d_draw_triangle_rows(&renderer->mem, state, v0, v1, v2, pixel_center, 0, 1, NULL, &renderer->counts);
    after_memory(renderer, writes, nwrites);
}

gfx3d_coverage_t
gfx3d_draw(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
           const gfx3d_vertex_t *v2, float pixel_center)
{
    gfx3d_coverage_t covered = { 0, 0 };

    if (span_state(state))
        return covered;
    if (renderer->coverage)
        covered = gfx3d_coverage_of(state, gfx3d_count_triangle(state, v0, v1, v2, pixel_center));
    if (!renderer->ops->draw(renderer->priv, state, v0, v1, v2, pixel_center))
        draw_refused(renderer, state, v0, v1, v2, pixel_center);
    return covered;
}

/* A point smoothed (gfx3d_state_t's smooth), drawn in memory: the box about it, half its size out. */
__attribute__((noinline)) static gfx3d_coverage_t
smooth_point(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v, float size,
             float pixel_center)
{
    const float      half = (size > 0.0f) ? (size * 0.5f) : 0.0f;
    gfx3d_extent_t   writes[2];
    unsigned int     nwrites;
    gfx3d_coverage_t covered = { 0, 0 };
    unsigned int     pixels;

    if (span_state(state))
        return covered;
    nwrites = draw_in_memory(renderer, state, bound(v->x - half, -1, state->clip_left), bound(v->y - half, -1, state->clip_top),
                             bound(v->x + half, 1, state->clip_right), bound(v->y + half, 1, state->clip_bottom), writes);
    pixels  = gfx3d_draw_smooth_point(&renderer->mem, state, v, size, pixel_center, &renderer->counts);
    after_memory(renderer, writes, nwrites);
    if (renderer->coverage)
        covered = gfx3d_coverage_of(state, pixels);
    return covered;
}

/* A point under polygon smoothing alone: its square, no polygon, unsmoothed. */
__attribute__((noinline)) static gfx3d_coverage_t
square_point(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v, float size,
             float pixel_center)
{
    gfx3d_state_t square = *state;

    square.smooth = 0;
    return gfx3d_point(renderer, &square, v, size, pixel_center);
}

gfx3d_coverage_t
gfx3d_point(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v, float size,
            float pixel_center)
{
    const float      half = size * 0.5f;
    gfx3d_vertex_t   c[4];
    gfx3d_coverage_t first;
    gfx3d_coverage_t second;

    if (state->smooth & GFX3D_SMOOTH_POINTS)
        return smooth_point(renderer, state, v, size, pixel_center);
    if (state->smooth & GFX3D_SMOOTH_POLYGONS)
        return square_point(renderer, state, v, size, pixel_center);
    for (int i = 0; i < 4; i++) {
        c[i]   = *v;
        c[i].x = (i & 1) ? (v->x + half) : (v->x - half);
        c[i].y = (i & 2) ? (v->y + half) : (v->y - half);
    }
    first  = gfx3d_draw(renderer, state, &c[0], &c[1], &c[2], pixel_center);
    second = gfx3d_draw(renderer, state, &c[1], &c[3], &c[2], pixel_center);
    first.fragments += second.fragments;
    first.bytes += second.bytes;
    return first;
}

/* A line the backend refused, drawn in memory, as draw_refused draws a triangle. */
__attribute__((noinline)) static void
line_refused(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
             int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    gfx3d_extent_t writes[2];
    unsigned int   nwrites;
    int            x0;
    int            y0;
    int            x1;
    int            y1;

    if (!gfx3d_line_bounds(v0, v1, last_pixel, pixel_center, &x0, &y0, &x1, &y1))
        return;
    nwrites = draw_in_memory(renderer, state, x0, y0, x1, y1, writes);
    gfx3d_draw_line_rows(&renderer->mem, state, v0, v1, last_pixel, pixel_center, 0, 1, NULL, stipple, &renderer->counts);
    after_memory(renderer, writes, nwrites);
}

/* Moves a stipple, if any, on past pixels major pixels. */
static void
stipple_advance(gfx3d_line_stipple_t *stipple, uint32_t pixels)
{
    if (stipple)
        gfx3d_line_place_advance(&stipple->position, &stipple->repeated, stipple->length, stipple->repeat, pixels);
}

/* gfx3d_stippled_wide_line but for moving the stipple on. */
static gfx3d_coverage_t
wide_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
          float width, float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    const float      half = (width > 0.0f) ? (width * 0.5f) : 0.0f;
    gfx3d_extent_t   writes[2];
    unsigned int     nwrites;
    gfx3d_coverage_t covered = { 0, 0 };
    unsigned int     pixels;

    if (span_state(state))
        return covered;
    /* in memory, as a draw the backend refused: the box about its ends, half its width out */
    nwrites = draw_in_memory(renderer, state, bound(fminf(v0->x, v1->x) - half, -1, state->clip_left),
                             bound(fminf(v0->y, v1->y) - half, -1, state->clip_top),
                             bound(fmaxf(v0->x, v1->x) + half, 1, state->clip_right),
                             bound(fmaxf(v0->y, v1->y) + half, 1, state->clip_bottom), writes);
    pixels  = gfx3d_draw_wide_line_counted(&renderer->mem, state, v0, v1, width, pixel_center, stipple, &renderer->counts);
    after_memory(renderer, writes, nwrites);
    if (renderer->coverage)
        covered = gfx3d_coverage_of(state, pixels);
    return covered;
}

/* gfx3d_stippled_line but for moving the stipple on. */
static gfx3d_coverage_t
line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
     int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    gfx3d_coverage_t covered = { 0, 0 };

    if (span_state(state))
        return covered;
    if (state->smooth & GFX3D_SMOOTH_LINES) /* drawn in memory, half a pixel about it */
        return wide_line(renderer, state, v0, v1, 1.0f, pixel_center, stipple);
    if (renderer->coverage)
        covered = gfx3d_coverage_of(state, gfx3d_count_line(state, v0, v1, last_pixel, pixel_center, stipple));
    if (!renderer->ops->draw_line
        || !renderer->ops->draw_line(renderer->priv, state, v0, v1, last_pixel, pixel_center, stipple))
        line_refused(renderer, state, v0, v1, last_pixel, pixel_center, stipple);
    return covered;
}

gfx3d_coverage_t
gfx3d_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
           int last_pixel, float pixel_center)
{
    return line(renderer, state, v0, v1, last_pixel, pixel_center, NULL);
}

gfx3d_coverage_t
gfx3d_stippled_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                    const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, gfx3d_line_stipple_t *stipple)
{
    const gfx3d_coverage_t covered = line(renderer, state, v0, v1, last_pixel, pixel_center, stipple);

    stipple_advance(stipple, gfx3d_line_walked(v0, v1, last_pixel, pixel_center));
    return covered;
}

gfx3d_coverage_t
gfx3d_wide_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                const gfx3d_vertex_t *v1, float width, float pixel_center)
{
    return wide_line(renderer, state, v0, v1, width, pixel_center, NULL);
}

gfx3d_coverage_t
gfx3d_stippled_wide_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                         const gfx3d_vertex_t *v1, float width, float pixel_center, gfx3d_line_stipple_t *stipple)
{
    const gfx3d_coverage_t covered = wide_line(renderer, state, v0, v1, width, pixel_center, stipple);

    stipple_advance(stipple, gfx3d_wide_line_walked(v0, v1, pixel_center));
    return covered;
}

gfx3d_coverage_t
gfx3d_draw_spans(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_fixed_span_t *spans,
                 unsigned int count, gfx3d_dither_carry_t *carry)
{
    gfx3d_extent_t   writes[2];
    unsigned int     nwrites;
    gfx3d_coverage_t covered = { 0, 0 };
    unsigned int     pixels;
    int              x0 = INT_MAX;
    int              y0 = INT_MAX;
    int              x1 = INT_MIN;
    int              y1 = INT_MIN;

    if (!gfx3d_spans_drawn(state))
        return covered;
    for (unsigned int i = 0; i < count; i++) {
        const gfx3d_fixed_span_t *sp   = &spans[i];
        const int64_t             last = (int64_t) sp->x + sp->n - 1;

        if (sp->n <= 0)
            continue;
        x0 = (sp->x < x0) ? sp->x : x0;
        x1 = (last > x1) ? (int) ((last < INT_MAX) ? last : INT_MAX) : x1;
        y0 = (sp->y < y0) ? sp->y : y0;
        y1 = (sp->y > y1) ? sp->y : y1;
    }
    if (x0 > x1)
        return covered;
    /* in memory, as a draw the backend refused: the spans' box */
    nwrites = draw_in_memory(renderer, state, x0, y0, x1, y1, writes);
    pixels  = gfx3d_draw_fixed_spans_counted(&renderer->mem, state, spans, count, carry, &renderer->counts);
    after_memory(renderer, writes, nwrites);
    if (renderer->coverage)
        covered = gfx3d_coverage_of(state, pixels);
    return covered;
}

void
gfx3d_synchronize(gfx3d_renderer_t *renderer)
{
    renderer->ops->synchronize(renderer->priv);
}

int
gfx3d_synchronize_range(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->synchronize_range)
        return renderer->ops->synchronize_range(renderer->priv, offset, size);
    gfx3d_synchronize(renderer);
    return gfx3d_deferred(renderer);
}

void
gfx3d_synchronize_begin(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->synchronize_begin)
        renderer->ops->synchronize_begin(renderer->priv, offset, size);
}

int
gfx3d_synchronize_try(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->synchronize_try)
        return renderer->ops->synchronize_try(renderer->priv, offset, size);
    if (!gfx3d_deferred(renderer))
        return 0;
    gfx3d_synchronize_range(renderer, offset, size);
    return GFX3D_SYNC_LANDED;
}

void
gfx3d_cpu_written(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->cpu_written)
        renderer->ops->cpu_written(renderer->priv, offset, size);
}

int
gfx3d_fill(gfx3d_renderer_t *renderer, const gfx3d_fill_t *fill)
{
    gfx3d_extent_t span;
    int            taken;

    if (fill->buffer.memory) {
        gfx3d_fill_memory(fill->buffer.memory, fill);
        return GFX3D_BLIT_LANDED;
    }
    taken = renderer->ops->fill ? renderer->ops->fill(renderer->priv, fill) : 0;
    if (taken)
        return taken;
    /* refused: in memory, as a refused blit */
    span = gfx3d_fill_footprint(fill, renderer->mem.size);
    before_memory(renderer, NULL, 0, &span, span.size != 0);
    gfx3d_fill_memory(&renderer->mem, fill);
    after_memory(renderer, &span, span.size != 0);
    return GFX3D_BLIT_LANDED;
}

/* Draws a blit the backend refused, or its line when walk is not NULL, in memory, after what was drawn over the
   bytes it reads and writes, and before the backend's copies of those are used again. */
static int
blit_in_memory(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
               const gfx3d_line_pattern_t *pattern)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    gfx3d_blit_footprint(op, walk, renderer->mem.size, &dst, &src);
    before_memory(renderer, &src, src.size != 0, &dst, dst.size != 0);
    if (walk)
        gfx3d_blit_line_memory(&renderer->mem, op, walk, pattern);
    else
        gfx3d_blit_memory(&renderer->mem, op);
    after_memory(renderer, &dst, dst.size != 0);
    return GFX3D_BLIT_LANDED;
}

int
gfx3d_blit(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op)
{
    int taken;

    if (!op->rect_count)
        return GFX3D_BLIT_LANDED;
    taken = renderer->ops->blit ? renderer->ops->blit(renderer->priv, op) : 0;
    return taken ? taken : blit_in_memory(renderer, op, NULL, NULL);
}

int
gfx3d_blit_line(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                gfx3d_line_pattern_t *pattern)
{
    int taken = GFX3D_BLIT_LANDED;

    if (walk->pixels) {
        taken = renderer->ops->blit_line ? renderer->ops->blit_line(renderer->priv, op, walk, pattern) : 0;
        taken = taken ? taken : blit_in_memory(renderer, op, walk, pattern);
    }
    /* from the walk's length alone, so it is known while the backend holds the pixels */
    if (pattern)
        gfx3d_line_pattern_advance(pattern, walk->pixels);
    return taken;
}

int
gfx3d_blit_triangle(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                    const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;

    if (renderer->ops->blit_triangle) {
        const int taken = renderer->ops->blit_triangle(renderer->priv, op, v0, v1, v2, pixel_center);

        if (taken)
            return taken;
    }
    /* refused, in memory as a blit is */
    gfx3d_blit_triangle_footprint(op, v0, v1, v2, pixel_center, renderer->mem.size, &dst, &src);
    before_memory(renderer, &src, src.size != 0, &dst, dst.size != 0);
    gfx3d_blit_triangle_memory(&renderer->mem, op, v0, v1, v2, pixel_center);
    after_memory(renderer, &dst, dst.size != 0);
    return GFX3D_BLIT_LANDED;
}

int
gfx3d_deferred(const gfx3d_renderer_t *renderer)
{
    return renderer->ops->deferred ? renderer->ops->deferred(renderer->priv) : 0;
}

gfx3d_transfers_t
gfx3d_transfers(const gfx3d_renderer_t *renderer)
{
    gfx3d_transfers_t transfers;

    memset(&transfers, 0, sizeof(transfers));
    if (renderer->ops->transfers)
        renderer->ops->transfers(renderer->priv, &transfers);
    return transfers;
}

gfx3d_backend_t
gfx3d_backend_named(const char *setting)
{
    for (int i = 0; i < GFX3D_BACKEND_COUNT; i++)
        if (setting && !strcmp(setting, backends[i].name))
            return (gfx3d_backend_t) i;
    return GFX3D_BACKEND_AUTO;
}

const char *
gfx3d_backend_name(gfx3d_backend_t backend)
{
    return (backend < GFX3D_BACKEND_COUNT) ? backends[backend].name : "auto";
}
