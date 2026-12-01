/*
 * 86Box NVIDIA NV4 to NV15 renderer bridge: the chip's gfx3d renderer over
 * VRAM, the guard of the CPU's access to it, and the only way into the 3D
 * renderers.
 *
 * System memory and AGP bytes move through the chip's DMA engine, the
 * traced bus functions of vid_nv_dma.c, which fetch and store them as they
 * are: no pixel conversion or ROP happens on their way. gfx3d moves them
 * between that staging memory, host data in caller memory, and VRAM, and
 * does all the conversion. No gfx3d memory is laid over guest RAM.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Marks the pages of `size` VRAM bytes from `address` changed for the display. */
static void
nv_gfx3d_changed(nv_t *d, uint32_t address, uint32_t size)
{
    const uint32_t last = MIN((uint64_t) address + size, (uint64_t) d->svga.vram_mask + 1) - 1;

    if (size && address <= last)
        memset(d->svga.changedvram + (address >> 12), d->svga.monitor->mon_changeframecount,
               (last >> 12) - (address >> 12) + 1);
}

/* gfx3d wrote `size` bytes of VRAM at `offset`, after tiling. */
static void
nv_gfx3d_vram_written(void *priv, uint32_t offset, uint32_t size)
{
    nv_gfx3d_changed(priv, offset, size);
}

/* The host GPU put `size` color bytes at PGRAPH address `offset` into VRAM. */
static void
nv_gfx3d_drawn(void *priv, uint32_t offset, uint32_t size)
{
    nv_t          *d     = priv;
    const uint32_t *pages = d->gfx3d.vram.pages;

    if (!pages) {
        nv_gfx3d_changed(d, offset, size);
        return;
    }
    for (uint64_t at = offset; at < (uint64_t) offset + size && at <= d->svga.vram_mask; at = (at | 0xff) + 1)
        nv_gfx3d_changed(d, pages[at >> NV10_TILE_BLOCK_SHIFT], NV10_TILE_BLOCK);
}

/* Maps each VRAM block back to its PGRAPH address, for reads of VRAM after tiling. */
static void
nv_gfx3d_map_logical(nv_gfx3d_t *gfx3d)
{
    const gfx3d_memory_t *vram = &gfx3d->vram;

    if (!gfx3d->logical)
        return;
    for (uint32_t block = 0; block < vram->size >> NV10_TILE_BLOCK_SHIFT; block++)
        gfx3d->logical[vram->pages[block] >> NV10_TILE_BLOCK_SHIFT] = block << NV10_TILE_BLOCK_SHIFT;
}

/* The backend of a chip's renderer, `setting` the NV15_GFX3D setting. An SDL3 lane chip draws on the one it names,
   on the host GPU gfx3d picks when it names none, or in software for "software"; recorded or replayed inputs draw
   in software for determinism, as do chips without the lane. */
gfx3d_backend_t
nv_gfx3d_backend(const nv_chip_t *chip, int inputs, const char *setting)
{
    if (chip->gpu_lane != NV_GPU_LANE_SDL3 || inputs)
        return GFX3D_BACKEND_SOFTWARE;
    return gfx3d_backend_named(setting);
}

/* Creates the chip's renderer over VRAM as PGRAPH addresses it, on the backend nv_gfx3d_backend picks. A host GPU
   also draws Celsius through the GPU lane; NV10_OPENGL opens the C++ OpenGL lane instead. */
void
nv_gfx3d_init(nv_t *d)
{
    nv_gfx3d_t           *gfx3d   = &d->gfx3d;
    const gfx3d_backend_t backend = nv_gfx3d_backend(d->chip, d->inputs != NULL, getenv("NV15_GFX3D"));

    gfx3d->vram = (gfx3d_memory_t) {
        .base         = d->svga.vram,
        .size         = d->svga.vram_mask + 1,
        .pages        = d->graph_map.blocks,
        .page_shift   = NV10_TILE_BLOCK_SHIFT,
        .written      = nv_gfx3d_vram_written,
        .written_priv = d,
    };
    gfx3d->renderer = gfx3d_renderer_create(&gfx3d->vram, backend);
    if (!gfx3d->renderer)
        fatal("NVIDIA: no gfx3d renderer\n");
    gfx3d->host  = gfx3d_renderer_backend(gfx3d->renderer) != GFX3D_BACKEND_SOFTWARE;
    gfx3d->guard = gfx3d_guard_create(gfx3d->renderer, GFX3D_GUARD_SAME_THREAD, nv_gfx3d_drawn, NULL, d);
    if (!gfx3d->guard)
        fatal("NVIDIA: no gfx3d guard\n");
    if (gfx3d->vram.pages) {
        gfx3d->logical = malloc((gfx3d->vram.size >> NV10_TILE_BLOCK_SHIFT) * sizeof(*gfx3d->logical));
        if (!gfx3d->logical)
            fatal("NVIDIA: no memory for the tile map\n");
        nv_gfx3d_map_logical(gfx3d);
    }
    if (gfx3d->host) {
        gfx3d->gpu   = nv10_raster_gpu_create(gfx3d->renderer, gfx3d->guard);
        gfx3d->defer = gfx3d->gpu != NULL;
    } else if (d->chip->gpu_lane == NV_GPU_LANE_OPENGL && !d->inputs && getenv("NV10_OPENGL")) {
        gfx3d->gpu   = nv10_raster_gpu_create(NULL, NULL);
        gfx3d->defer = gfx3d->gpu && getenv("NV10_OPENGL_DEFER");
    }
}

void
nv_gfx3d_close(nv_t *d)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;

    nv10_raster_batch_destroy(gfx3d->batch);
    nv10_raster_gpu_destroy(gfx3d->gpu);
    gfx3d_guard_synchronize(gfx3d->guard);
    gfx3d_guard_close(gfx3d->guard);
    gfx3d_renderer_close(gfx3d->renderer);
    free(gfx3d->logical);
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

/* The C++ OpenGL lane, which draws apart from the renderer; NULL for the lane on the host GPU renderer. */
static nv10_raster_gpu_t *
nv_gfx3d_opengl(const nv_t *d)
{
    return d->gfx3d.host ? NULL : d->gfx3d.gpu;
}

/* Puts everything the GPU lane and the renderer drew into VRAM. */
void
nv_gfx3d_finish(const nv_t *d)
{
    gfx3d_guard_synchronize(d->gfx3d.guard);
    nv10_raster_gpu_flush(nv_gfx3d_opengl(d));
}

/* Gives all of VRAM back to the CPU: the GPU lane finishes and reloads what it reads next. */
void
nv_gfx3d_release(const nv_t *d)
{
    nv_gfx3d_finish(d);
    nv10_raster_gpu_memory_changed(d->gfx3d.gpu, d->svga.vram_mask + 1);
}

/* The CPU is about to read or overwrite `size` bytes at PGRAPH address `address` that the renderer or a deferred
   GPU lane may still be drawing. */
void
nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_access(d->gfx3d.guard, address, size);
    if (d->gfx3d.defer)
        nv10_raster_gpu_synchronize(nv_gfx3d_opengl(d), address, size);
}

/* The CPU wrote `size` bytes at PGRAPH address `address` behind the renderer or a deferred GPU lane. */
void
nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_written(d->gfx3d.guard, address, size);
    if (d->gfx3d.defer)
        nv10_raster_gpu_written(nv_gfx3d_opengl(d), address, size);
}

/* Scanout is about to read `size` bytes of VRAM from `start`. */
void
nv_gfx3d_scanout(const nv_t *d, uint32_t start, uint32_t size)
{
    gfx3d_guard_cpu_access(d->gfx3d.guard, start, size);
    nv10_raster_gpu_synchronize(nv_gfx3d_opengl(d), start, size);
}

/* VRAM as scanout reads it, through the aperture's tile map, up to byte `limit`. */
static gfx3d_memory_t
nv_gfx3d_aperture(const nv_t *d, uint32_t limit)
{
    return (gfx3d_memory_t) {
        .base       = d->svga.vram,
        .size       = limit + 1,
        .pages      = d->fb_map.active ? d->fb_map.blocks : NULL,
        .page_shift = NV10_TILE_BLOCK_SHIFT,
    };
}

/* Composes row `row` of a cursor, or screen row `y` of an overlay reading up to byte `limit`, onto a display line,
   pixel x at line[x] for left <= x < right. Their sources are synchronized once a frame. */
void
nv_gfx3d_compose_cursor(const nv_t *d, const gfx3d_cursor_t *cursor, int row, uint32_t *line, int left, int right)
{
    const gfx3d_memory_t aperture = nv_gfx3d_aperture(d, d->svga.vram_mask);
    gfx3d_compose_cursor(&aperture, cursor, row, line, left, right);
}

void
nv_gfx3d_compose_overlay(const nv_t *d, const gfx3d_overlay_t *overlay, uint32_t limit, int y, uint32_t *line,
                         int left, int right)
{
    const gfx3d_memory_t aperture = nv_gfx3d_aperture(d, limit);
    gfx3d_compose_overlay(&aperture, overlay, y, line, left, right);
}

/* Runs `pgraph` on the PGRAPH addresses of `size` VRAM bytes at `address`, after tiling, a tile block at a time. */
static void
nv_gfx3d_pgraph_addresses(const nv_t *d, uint32_t address, uint32_t size, void *priv,
                          void (*pgraph)(void *priv, uint32_t address, uint32_t size))
{
    const nv_gfx3d_t *gfx3d = &d->gfx3d;

    if (!gfx3d->logical || !d->graph_map.active) {
        pgraph(priv, address, size);
        return;
    }
    for (uint64_t at = address, end = MIN((uint64_t) address + size, gfx3d->vram.size); at < end;) {
        const uint32_t offset = at & (NV10_TILE_BLOCK - 1);
        const uint32_t count  = MIN(end - at, NV10_TILE_BLOCK - offset);

        pgraph(priv, gfx3d->logical[at >> NV10_TILE_BLOCK_SHIFT] | offset, count);
        at += count;
    }
}

static void
nv_gfx3d_guard_access(void *priv, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_access(priv, address, size);
}

static void
nv_gfx3d_guard_written(void *priv, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_written(priv, address, size);
}

static void
nv_gfx3d_settle_pgraph(void *priv, uint32_t address, uint32_t size)
{
    nv_pgraph_settle_over(priv, address, size);
}

/* An engine reads `size` VRAM bytes at `address`, after tiling: the streamed data PGRAPH holds over them is drawn
   first. Tile blocks that alias have every read settle it. */
static void
nv_gfx3d_settle_read(nv_t *d, uint32_t address, uint32_t size)
{
    if (!nv_pgraph_holding(d))
        return;
    if (d->graph_map.active && nv10_pfb_graph_aliased(d))
        nv_pgraph_settle_over(d, 0, UINT32_MAX);
    else
        nv_gfx3d_pgraph_addresses(d, address, size, d, nv_gfx3d_settle_pgraph);
}

/* nv_gfx3d_cpu_access and nv_gfx3d_cpu_written while a renderer or lane may hold drawing over VRAM. */
void
nv_gfx3d_cpu_access_held(const nv_t *d, uint32_t address, uint32_t size)
{
    if (d->gfx3d.host)
        nv_gfx3d_pgraph_addresses(d, address, size, d->gfx3d.guard, nv_gfx3d_guard_access);
    nv10_raster_gpu_flush_read(nv_gfx3d_opengl(d), address, size);
}

void
nv_gfx3d_cpu_written_held(const nv_t *d, uint32_t address, uint32_t size)
{
    if (d->gfx3d.host)
        nv_gfx3d_pgraph_addresses(d, address, size, d->gfx3d.guard, nv_gfx3d_guard_written);
    if (d->gfx3d.defer)
        nv10_raster_gpu_written(nv_gfx3d_opengl(d), 0, d->svga.vram_mask + 1);
}

/* An engine reads an instance memory word at VRAM `address`. */
void
nv_gfx3d_read_instance(nv_t *d, uint32_t address)
{
    nv_gfx3d_settle_read(d, address, 4);
    if (d->gfx3d.batch)
        nv10_raster_batch_flush_for_read(d->gfx3d.batch, address, 4);
    nv_gfx3d_cpu_access(d, address, 4);
}

/* PFIFO reads `size` bytes of a VRAM pushbuffer at `address`: the drawing
   there completes, and its time is charged. */
void
nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size)
{
    nv_gfx3d_settle_read(d, address, size);
    if (d->gfx3d.batch) {
        nv10_raster_batch_flush_for_read(d->gfx3d.batch, address, size);
        nv_gfx3d_charge(d, nv10_raster_batch_take_work(d->gfx3d.batch));
    }
    nv_gfx3d_cpu_access(d, address, size);
}

/* The PGRAPH tile map is about to change: what was drawn through the old one lands first. */
void
nv_gfx3d_tiling_changing(const nv_t *d)
{
    gfx3d_guard_synchronize(d->gfx3d.guard);
    nv10_raster_gpu_reset(d->gfx3d.gpu);
}

/* The PGRAPH tile map changed: a host GPU's copies of VRAM follow it. */
void
nv_gfx3d_tiling_changed(nv_t *d)
{
    nv_gfx3d_map_logical(&d->gfx3d);
    if (d->gfx3d.host)
        gfx3d_cpu_written(d->gfx3d.renderer, 0, d->gfx3d.vram.size);
}

/* Before a 2D operation on the renderer, the C++ OpenGL lane's drawing lands; after it, the lane reloads what it
   reads next. */
static void
nv_gfx3d_begin_2d(const nv_t *d)
{
    nv10_raster_gpu_t *opengl = nv_gfx3d_opengl(d);

    if (opengl)
        nv10_raster_gpu_flush(opengl);
}

static void
nv_gfx3d_end_2d(const nv_t *d)
{
    nv10_raster_gpu_t *opengl = nv_gfx3d_opengl(d);

    if (opengl)
        nv10_raster_gpu_memory_changed(opengl, d->svga.vram_mask + 1);
}

/* 2D operations, drawn by the renderer in order with each other and with Celsius on a host GPU. */
void
nv_gfx3d_fill(const nv_t *d, const gfx3d_fill_t *fill)
{
    nv_gfx3d_begin_2d(d);
    gfx3d_fill(d->gfx3d.renderer, fill);
    if (d->gfx3d.host)
        gfx3d_guard_filled(d->gfx3d.guard, fill);
    nv_gfx3d_end_2d(d);
}

void
nv_gfx3d_blit(const nv_t *d, const gfx3d_blit_t *op)
{
    nv_gfx3d_begin_2d(d);
    gfx3d_blit(d->gfx3d.renderer, op);
    if (d->gfx3d.host)
        gfx3d_guard_blitted(d->gfx3d.guard, op, NULL);
    nv_gfx3d_end_2d(d);
}

void
nv_gfx3d_blit_line(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    nv_gfx3d_begin_2d(d);
    gfx3d_blit_line(d->gfx3d.renderer, op, walk, NULL);
    if (d->gfx3d.host)
        gfx3d_guard_blitted(d->gfx3d.guard, op, walk);
    nv_gfx3d_end_2d(d);
}

void
nv_gfx3d_blit_triangle(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_vertex_t vertices[3])
{
    nv_gfx3d_begin_2d(d);
    gfx3d_blit_triangle(d->gfx3d.renderer, op, &vertices[0], &vertices[1], &vertices[2], 0.0f);
    if (d->gfx3d.host)
        gfx3d_guard_blitted_triangle(d->gfx3d.guard, op, &vertices[0], &vertices[1], &vertices[2], 0.0f);
    nv_gfx3d_end_2d(d);
}

/* 3D draws go to `target`. */
void
nv_gfx3d_note_target(nv_t *d, const nv4_triangle_target_t *target)
{
    d->gfx3d.target = (nv_gfx3d_frame_t) {
        .offset = target->color_offset,
        .pitch  = target->color_pitch,
        .width  = target->right,
        .height = target->bottom,
        .format = target->color_format,
    };
}

/* Draws a triangle of `state` through the renderer, in order with 2D, and returns what it covers. */
gfx3d_coverage_t
nv_gfx3d_draw(const nv_t *d, const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3], float pixel_center)
{
    nv_gfx3d_begin_2d(d);
    const gfx3d_coverage_t covered = gfx3d_draw(d->gfx3d.renderer, state, &vertices[0], &vertices[1], &vertices[2],
                                                pixel_center);
    if (d->gfx3d.host) {
        const float top = MIN(vertices[0].y, MIN(vertices[1].y, vertices[2].y));
        const float bottom = MAX(vertices[0].y, MAX(vertices[1].y, vertices[2].y));
        gfx3d_guard_drew(d->gfx3d.guard, state, top > -1e9f ? (int) floorf(top) - 1 : state->clip_top,
                         bottom < 1e9f ? (int) ceilf(bottom) + 1 : state->clip_bottom);
    }
    nv_gfx3d_end_2d(d);
    return covered;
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
    nv_gfx3d_note_target(d, target);
    nv10_raster_batch_t *batch = NULL;
    nv10_raster_gpu_t *gpu = NULL;
    const int dma_texture = target->texture_dma[0] || target->texture_dma[1];
    const int host_dma = gfx3d->host && gfx3d->gpu;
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

/* The gfx3d format of SURFACE_FORMAT color format `format`, or -1. */
static int
nv_gfx3d_surface_format(unsigned format)
{
    switch (format) {
        case 2:
        case 3: return GFX3D_FMT_XRGB1555;
        case 5: return GFX3D_FMT_RGB565;
        case 7:
        case 0xb: return GFX3D_FMT_XRGB8888;
        case 0xc: return GFX3D_FMT_ARGB8888;
        default: return -1;
    }
}

/* Writes `width` x `height` pixels of `format`, `pitch` bytes a row from `offset`, as a PPM image at `path`: through
   the PGRAPH tile map, or with `scanout` through the aperture's. 8-bit pixels go through the display palette. */
static void
nv_gfx3d_write_image(const nv_t *d, const char *path, int scanout, uint32_t offset, uint32_t pitch, int width,
                     int height, int format)
{
    const unsigned bytes = format < 0 ? 1 : gfx3d_bytes_per_pixel(format);
    FILE *file;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || !bytes || !(file = fopen(path, "wb")))
        return;
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            uint32_t pixel = 0;
            for (unsigned i = 0; i < bytes; i++) {
                const uint32_t address = (offset + (uint32_t) y * pitch + (uint32_t) x * bytes + i) & d->svga.vram_mask;
                const uint32_t mapped = scanout ? nv_pfb_aperture_address(d, address) :
                                                  nv10_pfb_map_address(&d->graph_map, address);
                pixel |= (uint32_t) d->svga.vram[mapped] << (8 * i);
            }
            const uint32_t argb = format < 0 ? d->svga.map8[pixel & 0xff] : gfx3d_unpack_color(format, pixel, NULL);
            const uint8_t rgb[3] = { argb >> 16, argb >> 8, argb };
            fwrite(rgb, 1, sizeof(rgb), file);
        }
    fclose(file);
}

/* Writes the frame scanout shows as `prefix`-scanout.ppm, and the color target 3D drew to last as
   `prefix`-target.ppm, once every draw is in VRAM. */
void
nv_gfx3d_write_frames(nv_t *d, const char *prefix)
{
    const svga_t *s = &d->svga;
    char path[1100];
    nv_gfx3d_finish(d);
    if (s->crtc[0x28] & 3) {
        const int format = s->bpp == 15 ? GFX3D_FMT_XRGB1555 : s->bpp == 16 ? GFX3D_FMT_RGB565 :
                           s->bpp == 24 ? GFX3D_FMT_RGB888 : s->bpp == 32 ? GFX3D_FMT_XRGB8888 : -1;
        snprintf(path, sizeof(path), "%s-scanout.ppm", prefix);
        nv_gfx3d_write_image(d, path, 1, s->memaddr_latch << 2, s->rowoffset << 3, s->hdisp, s->dispend, format);
    }
    const nv_gfx3d_frame_t *target = &d->gfx3d.target;
    if (target->format && nv_gfx3d_surface_format(target->format) >= 0) {
        snprintf(path, sizeof(path), "%s-target.ppm", prefix);
        nv_gfx3d_write_image(d, path, 0, target->offset, target->pitch, target->width, target->height,
                             nv_gfx3d_surface_format(target->format));
    }
}
