/*
 * 86Box NVIDIA NV4 to NV15 renderer bridge: the only way into the 3D renderers.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Opens the chip's GPU lane, unless inputs are recorded or replayed: those
   draw in software, which is deterministic. */
void
nv_gfx3d_init(nv_t *d)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;
    if (d->chip->gpu_lane == NV_GPU_LANE_NONE || d->inputs)
        return;
    const int sdl3 = d->chip->gpu_lane == NV_GPU_LANE_SDL3;
    const char *backend = getenv("NV15_GFX3D");
    if (sdl3 ? !backend || strcmp(backend, "software") : getenv("NV10_OPENGL") != NULL) {
        gfx3d->gpu = nv10_raster_gpu_create(sdl3);
        gfx3d->defer = gfx3d->gpu && (sdl3 || getenv("NV10_OPENGL_DEFER"));
    }
}

void
nv_gfx3d_close(nv_t *d)
{
    nv10_raster_batch_destroy(d->gfx3d.batch);
    nv10_raster_gpu_destroy(d->gfx3d.gpu);
}

/* Whether Celsius drawing is batched or a GPU lane is open. */
int
nv_gfx3d_active(const nv_t *d)
{
    return d->gfx3d.batch || d->gfx3d.gpu;
}

/* Whether a Celsius batch exists. */
int
nv_gfx3d_batching(const nv_t *d)
{
    return d->gfx3d.batch != NULL;
}

/* Whether the GPU lane keeps what it draws until a reader synchronizes. */
int
nv_gfx3d_deferred(const nv_t *d)
{
    return d->gfx3d.defer;
}

static void
nv_gfx3d_charge(nv_t *d, nv10_raster_work_t work)
{
    // NV10 has four pixel pipelines. Color, depth and texture traffic share SDRAM.
    nv10_pgraph_charge(d, (work.fragments + 3) / 4, work.bytes);
}

/* Completes the batched Celsius drawing and charges its time. */
void
nv_gfx3d_flush(nv_t *d)
{
    if (d->gfx3d.batch) {
        nv10_raster_batch_flush(d->gfx3d.batch);
        nv_gfx3d_charge(d, nv10_raster_batch_take_work(d->gfx3d.batch));
    }
}

/* Waits for the GPU lane's drawing. */
void
nv_gfx3d_finish(const nv_t *d)
{
    nv10_raster_gpu_flush(d->gfx3d.gpu);
}

/* Gives all of VRAM back to the CPU: the GPU lane finishes and reloads what it reads next. */
void
nv_gfx3d_release(const nv_t *d)
{
    nv10_raster_gpu_flush(d->gfx3d.gpu);
    nv10_raster_gpu_memory_changed(d->gfx3d.gpu, d->svga.vram_mask + 1);
}

/* The CPU is about to read or overwrite `size` bytes at `address` that a
   deferred GPU lane may still be drawing. */
void
nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size)
{
    if (d->gfx3d.defer)
        nv10_raster_gpu_synchronize(d->gfx3d.gpu, address, size);
}

/* The CPU wrote `size` bytes at `address` behind a deferred GPU lane. */
void
nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size)
{
    if (d->gfx3d.defer)
        nv10_raster_gpu_written(d->gfx3d.gpu, address, size);
}

/* Scanout is about to read `size` bytes of VRAM from `start`. */
void
nv_gfx3d_scanout(const nv_t *d, uint32_t start, uint32_t size)
{
    nv10_raster_gpu_synchronize(d->gfx3d.gpu, start, size);
}

/* The host reads or writes VRAM through BAR1 at `address`, after tiling. */
void
nv_gfx3d_read_aperture(const nv_t *d, uint32_t address, uint32_t size)
{
    nv10_raster_gpu_flush_read(d->gfx3d.gpu, address, size);
}

/* An engine reads an instance memory word at VRAM `address`. */
void
nv_gfx3d_read_instance(const nv_t *d, uint32_t address)
{
    if (d->gfx3d.batch)
        nv10_raster_batch_flush_for_read(d->gfx3d.batch, address, 4);
    nv10_raster_gpu_flush_read(d->gfx3d.gpu, address, 4);
}

/* PFIFO reads `size` bytes of a VRAM pushbuffer at `address`: the drawing
   there completes, and its time is charged. */
void
nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size)
{
    if (d->gfx3d.batch) {
        nv10_raster_batch_flush_for_read(d->gfx3d.batch, address, size);
        nv_gfx3d_charge(d, nv10_raster_batch_take_work(d->gfx3d.batch));
    }
    nv10_raster_gpu_flush_read(d->gfx3d.gpu, address, size);
}

/* The PGRAPH tile regions changed. */
void
nv_gfx3d_tiling_changed(const nv_t *d)
{
    nv10_raster_gpu_reset(d->gfx3d.gpu);
}

/* A solid fill on the GPU lane: `bytes` per pixel, rows of `pitch` bytes from
   `offset`. Returns 0 when the lane cannot take it. */
int
nv_gfx3d_fill(const nv_t *d, uint32_t offset, unsigned pitch, unsigned bytes,
              int left, int top, int right, int bottom, uint32_t value)
{
    return nv10_raster_gpu_fill(d->gfx3d.gpu, offset, pitch, bytes, left, top, right, bottom, value);
}

/* A 16-bit copy on the GPU lane. Returns 0 when the lane cannot take it. */
int
nv_gfx3d_copy(const nv_t *d, uint32_t source, uint32_t destination,
              unsigned source_pitch, unsigned destination_pitch, int width, int height)
{
    return nv10_raster_gpu_copy(d->gfx3d.gpu, source, destination, source_pitch, destination_pitch,
                                width, height);
}

/* Calls `span` for each row of a solid triangle inside `clip`. */
int
nv_gfx3d_triangle_spans(const int16_t x[3], const int16_t y[3], const int clip[4],
                        nv4_solid_span_fn span, void *data)
{
    return nv4_walk_solid_triangle(x, y, clip, span, data);
}

/* Draws NV4 Direct3D triangles. Returns the pixels written, or -1. */
int
nv_gfx3d_triangles(nv_t *d, const nv4_triangle_state_t *state, const nv4_triangle_target_t *target,
                   uint32_t indices)
{
    return nv4_render_triangles(d->svga.vram, d->svga.vram_mask + 1, nv_pfb_graph_blocks(d), state, target,
                                indices);
}

/* Draws one Celsius primitive. Without readers of VRAM in between, it is
   batched or sent to the GPU lane. Returns the pixels written, or -1. */
int
nv_gfx3d_celsius(nv_t *d, const nv10_celsius_raster_t *raster, const nv4_triangle_target_t *target,
                 const nv10_celsius_vertex_t *vertices, unsigned count)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;
    const uint32_t memory_size = d->svga.vram_mask + 1;
    const uint32_t *blocks = nv_pfb_graph_blocks(d);
    nv10_raster_batch_t *batch = NULL;
    nv10_raster_gpu_t *gpu = NULL;
    const int dma_texture = target->texture_dma[0] || target->texture_dma[1];
    const int host_dma = d->chip->gpu_lane == NV_GPU_LANE_SDL3 && gfx3d->gpu;
    if ((!dma_texture || host_dma) && !d->trace && nv_pfifo_dma_active(d) && (!blocks || !nv10_pfb_graph_aliased(d))) {
        if (dma_texture) {
            /* System-memory snapshots are local to nv10_render_primitive. */
            nv_gfx3d_flush(d);
        } else {
            if (!gfx3d->batch)
                gfx3d->batch = nv10_raster_batch_create();
            batch = gfx3d->batch;
        }
        gpu = gfx3d->gpu;
    } else {
        nv_gfx3d_flush(d);
        nv10_raster_gpu_flush(gfx3d->gpu);
        if (dma_texture && gfx3d->defer)
            nv10_raster_gpu_memory_changed(gfx3d->gpu, memory_size);
    }
    nv10_raster_work_t work = { 0, 0 };
    const int pixels = nv10_render_primitive(d->svga.vram, memory_size, blocks, raster, target, vertices,
                                             count, batch, gpu, &work);
    nv_gfx3d_charge(d, work);
    return pixels;
}
