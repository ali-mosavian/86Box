/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 renderer bridge: the chip's gfx3d renderer
 *          over VRAM, the guard of the CPU's access to it, and every draw
 *          the chip makes through it, 2D and 3D, with the PGRAPH time
 *          Celsius drawing takes.
 *
 *          System memory and AGP bytes move through the chip's DMA
 *          engine, the traced bus functions of vid_nv_dma.c, which fetch
 *          and store them as they are: no pixel conversion or ROP happens
 *          on their way. gfx3d moves them between that staging memory,
 *          host data in caller memory, and VRAM, and does all the
 *          conversion. No gfx3d memory is laid over guest RAM.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <unistd.h>
#endif

#include <86box/86box.h>
#include "vid_nv.h"

/* Bytes of DMA textures that held draws may still sample before their staging is freed once they are drawn. */
#define NV_GFX3D_RETIRED_BYTES (64u << 20)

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
    nv_t           *d     = priv;
    const uint32_t *pages = d->gfx3d.vram.pages;

    if (!pages) {
        nv_gfx3d_changed(d, offset, size);
        return;
    }
    for (uint64_t at = offset; at < (uint64_t) offset + size && at <= d->svga.vram_mask; at = (at | 0xff) + 1)
        nv_gfx3d_changed(d, pages[at >> NV10_TILE_BLOCK_SHIFT] & ~(NV10_TILE_BLOCK - 1), NV10_TILE_BLOCK);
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

/* The backend of a chip's renderer, `setting` the NV15_GFX3D setting: the one it names, "software" included, or the
   host GPU gfx3d picks when it names none; recorded or replayed inputs draw in software for determinism. */
gfx3d_backend_t
nv_gfx3d_backend(int inputs, const char *setting)
{
    if (inputs)
        return GFX3D_BACKEND_SOFTWARE;
    return gfx3d_backend_named(setting);
}

/* The threads software drawing takes: the host's processors, up to six. */
static int
nv_gfx3d_threads(void)
{
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const long processors = (long) info.dwNumberOfProcessors;
#else
    const long processors = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    return processors < 1 ? 1 : processors > 6 ? 6
                                               : (int) processors;
}

/* Creates the chip's renderer over VRAM as PGRAPH addresses it, on the backend nv_gfx3d_backend picks, software
   where NV15_GFX3D names none and the board's gpu option is off: software compiles its rows and draws on several
   threads, and draws give what they cover where PGRAPH charges for it. */
void
nv_gfx3d_init(nv_t *d)
{
    nv_gfx3d_t           *gfx3d   = &d->gfx3d;
    const char           *setting = getenv("NV15_GFX3D");
    const gfx3d_backend_t backend = nv_gfx3d_backend(d->inputs != NULL, setting || !d->software_3d ? setting : "software");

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
    gfx3d->host = gfx3d_renderer_backend(gfx3d->renderer) != GFX3D_BACKEND_SOFTWARE;
    if (!gfx3d->host) {
        const int threads = nv_gfx3d_threads();
        gfx3d_renderer_set_threads(gfx3d->renderer, threads);
        gfx3d->holds = threads > 1;
    }
    gfx3d->holds |= gfx3d->host;
    gfx3d_renderer_set_jit(gfx3d->renderer, GFX3D_JIT_ON);
    gfx3d_renderer_set_coverage(gfx3d->renderer, d->chip->graph_busy);
    gfx3d->guard = gfx3d_guard_create(gfx3d->renderer, GFX3D_GUARD_SAME_THREAD, nv_gfx3d_drawn, NULL, d);
    if (!gfx3d->guard)
        fatal("NVIDIA: no gfx3d guard\n");
    if (gfx3d->vram.pages) {
        gfx3d->logical = malloc((gfx3d->vram.size >> NV10_TILE_BLOCK_SHIFT) * sizeof(*gfx3d->logical));
        if (!gfx3d->logical)
            fatal("NVIDIA: no memory for the tile map\n");
        nv_gfx3d_map_logical(gfx3d);
    }
}

/* Frees the staging of DMA textures that no held draw samples any more. */
static void
nv_gfx3d_free_retired(nv_gfx3d_t *gfx3d)
{
    for (unsigned i = 0; i < gfx3d->retired_count; i++)
        free(gfx3d->retired[i]);
    gfx3d->retired_count = 0;
    gfx3d->retired_bytes = 0;
}

/* Frees the chip's renderer and all it holds, and leaves the bridge as before nv_gfx3d_init. */
void
nv_gfx3d_close(nv_t *d)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;

    gfx3d_guard_synchronize(gfx3d->guard);
    gfx3d_guard_close(gfx3d->guard);
    gfx3d_renderer_close(gfx3d->renderer);
    nv_gfx3d_free_retired(gfx3d);
    free(gfx3d->retired);
    for (unsigned unit = 0; unit < 2; unit++)
        free(gfx3d->staged[unit]);
    for (unsigned i = 0; i < NV_GFX3D_CACHED; i++)
        free(gfx3d->cached[i].staged);
    free(gfx3d->fetch);
    free(gfx3d->logical);
    *gfx3d = (nv_gfx3d_t) { 0 };
}

/* Whether Celsius drawing ran in batches, or a host GPU draws: methods of other classes synchronize with it. */
int
nv_gfx3d_active(const nv_t *d)
{
    return d->gfx3d.run.exists || d->gfx3d.host;
}

/* Whether Celsius drawing ran in batches. */
int
nv_gfx3d_batching(const nv_t *d)
{
    return d->gfx3d.run.exists;
}

/* Whether a host GPU keeps what it draws until a reader synchronizes. */
int
nv_gfx3d_deferred(const nv_t *d)
{
    return d->gfx3d.host;
}

/* Charges the PGRAPH time of drawing that covers `covered`, its fragments weighed by nv_gfx3d_weigh: the chip's pixel
   pipelines take one each a core clock (NV3 has none: its classes charge their own). Color, depth and texture traffic
   share SDRAM. */
static void
nv_gfx3d_charge(nv_t *d, gfx3d_coverage_t covered)
{
    const unsigned pipes = d->chip->graph_pipes;
    if (pipes)
        nv10_pgraph_charge(d, (covered.fragments + pipes - 1) / pipes, covered.bytes);
}

/* What a draw of `state` covering `covered` costs: each fragment takes a pass through its pipeline for each
   graph_tmus_per_pipe textures it samples. The TNT's two pipelines join for two textures (TwiN-Texel), one pixel a
   clock; the GeForce2 GTS has two texture units in each of its four. */
static gfx3d_coverage_t
nv_gfx3d_weigh(const nv_t *d, const gfx3d_state_t *state, gfx3d_coverage_t covered)
{
    const unsigned tmus = d->chip->graph_tmus_per_pipe;
    if (state->textures > tmus)
        covered.fragments *= (state->textures + tmus - 1) / tmus;
    return covered;
}

/* Charges the PGRAPH time of one draw of `state` at once. */
void
nv_gfx3d_charge_draw(nv_t *d, const gfx3d_state_t *state, gfx3d_coverage_t covered)
{
    nv_gfx3d_charge(d, nv_gfx3d_weigh(d, state, covered));
}

/* Completes the batch of Celsius draws: their time is charged at the next synchronization. */
static void
nv_gfx3d_complete(nv_gfx3d_t *gfx3d)
{
    nv_gfx3d_run_t *run = &gfx3d->run;
    if (!run->draws)
        return;
    run->done.fragments += run->queued.fragments;
    run->done.bytes += run->queued.bytes;
    run->queued = (gfx3d_coverage_t) { 0, 0 };
    run->draws  = 0;
}

/* Charges the time of the Celsius batches completed. */
static void
nv_gfx3d_charge_done(nv_t *d)
{
    nv_gfx3d_charge(d, d->gfx3d.run.done);
    d->gfx3d.run.done = (gfx3d_coverage_t) { 0, 0 };
}

/* Completes the batched Celsius drawing and charges its time. */
void
nv_gfx3d_flush(nv_t *d)
{
    nv_gfx3d_complete(&d->gfx3d);
    nv_gfx3d_charge_done(d);
}

/* Puts everything the renderer drew into VRAM. */
void
nv_gfx3d_finish(const nv_t *d)
{
    gfx3d_guard_synchronize(d->gfx3d.guard);
}

/* Gives all of VRAM back to the CPU. */
void
nv_gfx3d_release(const nv_t *d)
{
    nv_gfx3d_finish(d);
}

/* The CPU is about to read or overwrite `size` bytes at PGRAPH address `address` that the renderer may still be
   drawing. */
void
nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_access(d->gfx3d.guard, address, size);
}

/* The CPU wrote `size` bytes at PGRAPH address `address` behind the renderer. */
void
nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size)
{
    gfx3d_guard_cpu_written(d->gfx3d.guard, address, size);
}

/* Scanout is about to read `size` bytes of VRAM from `start`. */
void
nv_gfx3d_scanout(const nv_t *d, uint32_t start, uint32_t size)
{
    gfx3d_guard_cpu_access(d->gfx3d.guard, start, size);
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
        const uint32_t offset  = at & (NV10_TILE_BLOCK - 1);
        const uint32_t count   = MIN(end - at, NV10_TILE_BLOCK - offset);
        const uint32_t logical = gfx3d->logical[at >> NV10_TILE_BLOCK_SHIFT];

        // A block whose parts swap (NV15's 128-bit DDR) is taken whole: its bytes are not in PGRAPH's order.
        if (gfx3d->vram.pages[logical >> NV10_TILE_BLOCK_SHIFT] & (NV10_TILE_BLOCK - 1))
            pgraph(priv, logical, NV10_TILE_BLOCK);
        else
            pgraph(priv, logical | offset, count);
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

/* nv_gfx3d_cpu_access and nv_gfx3d_cpu_written while the renderer may hold drawing over VRAM. */
void
nv_gfx3d_cpu_access_held(const nv_t *d, uint32_t address, uint32_t size)
{
    nv_gfx3d_pgraph_addresses(d, address, size, d->gfx3d.guard, nv_gfx3d_guard_access);
}

void
nv_gfx3d_cpu_written_held(const nv_t *d, uint32_t address, uint32_t size)
{
    nv_gfx3d_pgraph_addresses(d, address, size, d->gfx3d.guard, nv_gfx3d_guard_written);
}

/* A read of VRAM bytes [address, address + size), after tiling, completes the batch of Celsius draws that write
   them. */
static void
nv_gfx3d_complete_over(nv_gfx3d_t *gfx3d, uint32_t address, uint32_t size)
{
    const nv_gfx3d_run_t *run = &gfx3d->run;
    const uint64_t        end = (uint64_t) address + size;
    if (run->draws && ((address < run->color[1] && run->color[0] < end) || (address < run->depth[1] && run->depth[0] < end)))
        nv_gfx3d_complete(gfx3d);
}

/* An engine reads an instance memory word at VRAM `address`. */
void
nv_gfx3d_read_instance(nv_t *d, uint32_t address)
{
    nv_gfx3d_settle_read(d, address, 4);
    nv_gfx3d_complete_over(&d->gfx3d, address, 4);
    nv_gfx3d_cpu_access(d, address, 4);
}

/* PFIFO reads `size` bytes of a VRAM pushbuffer at `address`: the drawing
   there completes, and the time of completed drawing is charged. */
void
nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size)
{
    nv_gfx3d_settle_read(d, address, size);
    if (d->gfx3d.run.exists) {
        nv_gfx3d_complete_over(&d->gfx3d, address, size);
        nv_gfx3d_charge_done(d);
    }
    nv_gfx3d_cpu_access(d, address, size);
}

/* The PGRAPH tile map is about to change: what was drawn through the old one lands first. */
void
nv_gfx3d_tiling_changing(const nv_t *d)
{
    gfx3d_guard_synchronize(d->gfx3d.guard);
}

/* The PGRAPH tile map changed: a host GPU's copies of VRAM follow it. */
void
nv_gfx3d_tiling_changed(nv_t *d)
{
    d->gfx3d.run_vram[0].valid = d->gfx3d.run_vram[1].valid = 0;
    nv_gfx3d_map_logical(&d->gfx3d);
    if (d->gfx3d.host)
        gfx3d_cpu_written(d->gfx3d.renderer, 0, d->gfx3d.vram.size);
}

/* After an operation drawn through the renderer, the guard learns what it may hold. */
void
nv_gfx3d_fill(const nv_t *d, const gfx3d_fill_t *fill)
{
    gfx3d_fill(d->gfx3d.renderer, fill);
    if (d->gfx3d.holds)
        gfx3d_guard_filled(d->gfx3d.guard, fill);
}

void
nv_gfx3d_blit(const nv_t *d, const gfx3d_blit_t *op)
{
    gfx3d_blit(d->gfx3d.renderer, op);
    if (d->gfx3d.holds)
        gfx3d_guard_blitted(d->gfx3d.guard, op, NULL);
}

void
nv_gfx3d_blit_line(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    gfx3d_blit_line(d->gfx3d.renderer, op, walk, NULL);
    if (d->gfx3d.holds)
        gfx3d_guard_blitted(d->gfx3d.guard, op, walk);
}

void
nv_gfx3d_blit_triangle(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_vertex_t vertices[3])
{
    gfx3d_blit_triangle(d->gfx3d.renderer, op, &vertices[0], &vertices[1], &vertices[2], 0.0f);
    if (d->gfx3d.holds)
        gfx3d_guard_blitted_triangle(d->gfx3d.guard, op, &vertices[0], &vertices[1], &vertices[2], 0.0f);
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

/* The pixels of a triangle with `vertices` inside `state`'s clip: its area, at most its bounds there. */
uint64_t
nv_gfx3d_triangle_pixels(const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3])
{
    const gfx3d_vertex_t *v     = vertices;
    const double          x0    = MAX((double) state->clip_left, (double) MIN(v[0].x, MIN(v[1].x, v[2].x)));
    const double          x1    = MIN((double) state->clip_right, (double) MAX(v[0].x, MAX(v[1].x, v[2].x)));
    const double          y0    = MAX((double) state->clip_top, (double) MIN(v[0].y, MIN(v[1].y, v[2].y)));
    const double          y1    = MIN((double) state->clip_bottom, (double) MAX(v[0].y, MAX(v[1].y, v[2].y)));
    const float           cross = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
    const double          area  = fabsf(cross) * 0.5;
    const double          box   = MAX(0.0, x1 - x0) * MAX(0.0, y1 - y0);
    return (uint64_t) ceil(MIN(area, box));
}

/* Charges the bus time of the texels a draw of `state` over `pixels` pixels samples from the DMA textures its units
   fetched from system memory: a texel a pixel from each, as many bytes as the texture has at most. The card reads the
   texels it samples, not the texture. */
static void
nv_gfx3d_charge_texels(nv_t *d, const gfx3d_state_t *state, uint64_t pixels)
{
    const unsigned units = MIN(state->textures, sizeof(d->gfx3d.fetched) / sizeof(d->gfx3d.fetched[0]));
    for (unsigned unit = 0; unit < units; unit++) {
        const nv_gfx3d_fetched_t *fetched = &d->gfx3d.fetched[unit];
        if (!fetched->memory || state->texture[unit].memory != fetched->memory)
            continue;
        const uint64_t sampled = pixels * gfx3d_bytes_per_pixel(state->texture[unit].format);
        nv_bus_master(d, fetched->target, (uint32_t) MIN(sampled, (uint64_t) fetched->memory->size));
    }
}

/* Draws a triangle of `state` through the renderer, in order with 2D, charges the bus time of the texels it samples
   from system memory, and returns what it covers. */
gfx3d_coverage_t
nv_gfx3d_draw(nv_t *d, const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3], float pixel_center)
{
    const gfx3d_coverage_t covered = gfx3d_draw(d->gfx3d.renderer, state, &vertices[0], &vertices[1], &vertices[2],
                                                pixel_center);
    if (d->gfx3d.holds)
        gfx3d_guard_drew_triangle(d->gfx3d.guard, state, &vertices[0], &vertices[1], &vertices[2]);
    nv_gfx3d_charge_texels(d, state, nv_gfx3d_triangle_pixels(state, vertices));
    return covered;
}

/* A buffer for the `size` bytes of a DMA texture a draw fetches through the chip's DMA engine; NULL when out of
   memory. */
uint8_t *
nv_gfx3d_texture_fetch(nv_t *d, uint32_t size)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;

    if (gfx3d->retired_count && !gfx3d_deferred(gfx3d->renderer))
        nv_gfx3d_free_retired(gfx3d);
    if (!gfx3d->fetch || gfx3d->fetch->capacity < size) {
        nv_gfx3d_staged_t *fetch = realloc(gfx3d->fetch, sizeof(*fetch) + size);
        if (!fetch)
            return NULL;
        fetch->capacity = size;
        gfx3d->fetch    = fetch;
    }
    return gfx3d->fetch->bytes;
}

/* Staging no draw takes any more: kept while a held draw may still sample it, else the next fetch's buffer. */
static void
nv_gfx3d_retire(nv_gfx3d_t *gfx3d, nv_gfx3d_staged_t *old)
{
    if (!old)
        return;
    if (!gfx3d_deferred(gfx3d->renderer)) {
        if (gfx3d->fetch)
            free(old);
        else
            gfx3d->fetch = old;
        return;
    }
    if (gfx3d->retired_count == gfx3d->retired_capacity) {
        const unsigned      capacity = gfx3d->retired_capacity ? 2 * gfx3d->retired_capacity : 16;
        nv_gfx3d_staged_t **retired  = realloc(gfx3d->retired, capacity * sizeof(*retired));
        if (!retired)
            fatal("NVIDIA: no memory for DMA textures\n");
        gfx3d->retired          = retired;
        gfx3d->retired_capacity = capacity;
    }
    gfx3d->retired[gfx3d->retired_count++] = old;
    gfx3d->retired_bytes += old->capacity;
    if (gfx3d->retired_bytes > NV_GFX3D_RETIRED_BYTES) {
        gfx3d_guard_synchronize(gfx3d->guard);
        nv_gfx3d_free_retired(gfx3d);
    }
}

/* The `size` bytes fetched last, staged in *slot as memory of their own, and the identity of their bytes in `id`: the
   same as the slot's last when they are the same bytes. A held draw samples the memory it was given, so the slot's
   last stays until no held draw samples it. */
static const gfx3d_memory_t *
nv_gfx3d_stage(nv_gfx3d_t *gfx3d, nv_gfx3d_staged_t **slot, uint32_t size, uint64_t *id)
{
    nv_gfx3d_staged_t *old   = *slot;
    nv_gfx3d_staged_t *fetch = gfx3d->fetch;

    if (!old || old->memory.size != size || memcmp(old->bytes, fetch->bytes, size)) {
        fetch->memory = (gfx3d_memory_t) { fetch->bytes, size };
        fetch->id     = ++gfx3d->staged_id;
        *slot         = fetch;
        gfx3d->fetch  = NULL;
        nv_gfx3d_retire(gfx3d, old);
    }
    *id = (*slot)->id;
    return &(*slot)->memory;
}

/* The `size` bytes fetched last, as the texels of texture unit `unit`. */
const gfx3d_memory_t *
nv_gfx3d_texture_staged(nv_t *d, unsigned unit, uint32_t size, uint64_t *id)
{
    return nv_gfx3d_stage(&d->gfx3d, &d->gfx3d.staged[unit], size, id);
}

/* Texture unit `unit`'s DMA texture is `memory`, fetched from DMA target `target`: draws that sample it read it from
   there. */
void
nv_gfx3d_texture_from(nv_t *d, unsigned unit, const gfx3d_memory_t *memory, unsigned target)
{
    d->gfx3d.fetched[unit] = (nv_gfx3d_fetched_t) { memory, target };
}

static void
nv_gfx3d_uncache(nv_gfx3d_t *gfx3d, nv_gfx3d_cached_t *cached)
{
    if (cached->staged)
        gfx3d->cached_bytes -= cached->staged->capacity;
    nv_gfx3d_retire(gfx3d, cached->staged);
    cached->staged = NULL;
    cached->used   = 0;
}

/* The DMA texture fetched under this key, or the free or least recently used entry made over to it, with nothing
   staged. */
nv_gfx3d_cached_t *
nv_gfx3d_texture_cache(nv_t *d, uint32_t instance, uint32_t offset, uint32_t bytes)
{
    nv_gfx3d_t        *gfx3d  = &d->gfx3d;
    nv_gfx3d_cached_t *victim = &gfx3d->cached[0];

    for (unsigned i = 0; i < NV_GFX3D_CACHED; i++) {
        nv_gfx3d_cached_t *cached = &gfx3d->cached[i];
        if (cached->used && cached->instance == instance && cached->offset == offset && cached->bytes == bytes) {
            cached->used = ++gfx3d->cached_clock;
            return cached;
        }
        if (cached->used < victim->used)
            victim = cached;
    }
    nv_gfx3d_uncache(gfx3d, victim);
    victim->instance = instance;
    victim->offset   = offset;
    victim->bytes    = bytes;
    victim->used     = ++gfx3d->cached_clock;
    return victim;
}

/* The `size` bytes fetched last, as the texels of DMA texture `cached`. The least recently used others go while the
   kept textures hold more than NV_GFX3D_CACHED_BYTES. */
const gfx3d_memory_t *
nv_gfx3d_texture_cached(nv_t *d, nv_gfx3d_cached_t *cached, uint32_t size, uint64_t *id)
{
    nv_gfx3d_t *gfx3d = &d->gfx3d;

    if (cached->staged)
        gfx3d->cached_bytes -= cached->staged->capacity;
    const gfx3d_memory_t *memory = nv_gfx3d_stage(gfx3d, &cached->staged, size, id);
    gfx3d->cached_bytes += cached->staged->capacity;
    while (gfx3d->cached_bytes > NV_GFX3D_CACHED_BYTES) {
        nv_gfx3d_cached_t *oldest = NULL;
        for (unsigned i = 0; i < NV_GFX3D_CACHED; i++)
            if (gfx3d->cached[i].used && &gfx3d->cached[i] != cached && (!oldest || gfx3d->cached[i].used < oldest->used))
                oldest = &gfx3d->cached[i];
        if (!oldest)
            break;
        nv_gfx3d_uncache(gfx3d, oldest);
    }
    return memory;
}

/* Forgets every kept DMA texture. */
void
nv_gfx3d_texture_cache_clear(nv_t *d)
{
    for (unsigned i = 0; i < NV_GFX3D_CACHED; i++)
        nv_gfx3d_uncache(&d->gfx3d, &d->gfx3d.cached[i]);
}

/* Bytes [begin, end) of PGRAPH addresses as VRAM holds them through the tile map `pages`: from the first block they
   reach to the end of the last. The walk over the blocks is kept for the colour (`kind` 0) or depth (1) rows asked
   last, until the map changes (nv_gfx3d_tiling_changed): a batch starts at every state change, mostly on the same
   buffers. */
static void
nv_gfx3d_run_vram(nv_gfx3d_t *gfx3d, const uint32_t *pages, unsigned kind, uint64_t begin, uint64_t end,
                  uint64_t out[2])
{
    if (!pages) {
        out[0] = begin;
        out[1] = end;
        return;
    }
    nv_gfx3d_run_vram_t *last = &gfx3d->run_vram[kind];
    if (!last->valid || last->begin != begin || last->end != end) {
        const uint64_t blocks = gfx3d->vram.size >> NV10_TILE_BLOCK_SHIFT;
        last->vram[0]         = gfx3d->vram.size;
        last->vram[1]         = 0;
        for (uint64_t block = begin >> NV10_TILE_BLOCK_SHIFT;
             block <= ((end - 1) >> NV10_TILE_BLOCK_SHIFT) && block < blocks; block++) {
            const uint64_t at = pages[block] & ~(NV10_TILE_BLOCK - 1);
            last->vram[0]     = MIN(last->vram[0], at);
            last->vram[1]     = MAX(last->vram[1], at + NV10_TILE_BLOCK);
        }
        last->begin = begin;
        last->end   = end;
        last->valid = 1;
    }
    out[0] = last->vram[0];
    out[1] = last->vram[1];
}

/* The PGRAPH addresses a draw of `state` writes in its color buffer, or in its depth buffer, across its clip; all of
   a buffer in Morton order. */
static void
nv_gfx3d_run_rows(const gfx3d_state_t *state, int depth, uint64_t out[2])
{
    const gfx3d_buffer_t *buffer = depth ? &state->depth_buffer : &state->color_buffer;
    const unsigned        bytes  = depth ? (state->depth_bits == 16 ? 2 : 4) : gfx3d_bytes_per_pixel(state->color_format);
    if (gfx3d_layout_morton(buffer->layout)) {
        out[0] = buffer->offset;
        out[1] = buffer->offset + ((uint64_t) bytes << (buffer->log2_width + buffer->log2_height));
        return;
    }
    out[0] = buffer->offset + (uint64_t) state->clip_top * buffer->pitch + (uint64_t) state->clip_left * bytes;
    out[1] = buffer->offset + (uint64_t) (state->clip_bottom - 1) * buffer->pitch + (uint64_t) state->clip_right * bytes;
}

static int
nv_gfx3d_run_overlap(const uint64_t a[2], const uint64_t b[2])
{
    return a[0] < b[1] && b[0] < a[1];
}

/* Whether a draw of `state` reading `texels` may join a batch: it reads none of the bytes it writes. */
static int
nv_gfx3d_run_apart(const gfx3d_state_t *state, const nv_gfx3d_texels_t *texels)
{
    const int depth_used = state->depth_test || state->depth_write || state->stencil_test;
    uint64_t  color[2], depth[2];
    nv_gfx3d_run_rows(state, 0, color);
    nv_gfx3d_run_rows(state, 1, depth);
    if (!texels->apart || (depth_used && nv_gfx3d_run_overlap(color, depth)))
        return 0;
    for (unsigned i = 0; i < texels->count; i++)
        if (nv_gfx3d_run_overlap(texels->range[i], color) || (depth_used && nv_gfx3d_run_overlap(texels->range[i], depth)))
            return 0;
    return 1;
}

/* Whether two buffers lie alike: at one offset, in rows of one pitch or in one Morton order. */
static int
nv_gfx3d_same_buffer(const gfx3d_buffer_t *a, const gfx3d_buffer_t *b)
{
    return a->offset == b->offset && a->pitch == b->pitch && a->layout == b->layout && a->log2_width == b->log2_width && a->log2_height == b->log2_height;
}

/* Adds a draw of `state` that covers `covered` to the batch; one to other buffers, or past the batch's 512 draws,
   starts the next. */
static void
nv_gfx3d_run_add(nv_t *d, const gfx3d_state_t *state, gfx3d_coverage_t covered, unsigned draws)
{
    nv_gfx3d_t          *gfx3d = &d->gfx3d;
    nv_gfx3d_run_t      *run   = &gfx3d->run;
    const uint32_t      *pages = nv_pfb_graph_blocks(d);
    const nv_gfx3d_run_t key   = {
          .pages              = pages,
          .color_buffer       = state->color_buffer,
          .depth_buffer       = state->depth_buffer,
          .color_format       = state->color_format,
          .depth_bits         = state->depth_bits,
          .depth_shift        = state->depth_shift,
          .depth_test         = state->depth_test,
          .depth_write        = state->depth_write,
          .stencil            = state->stencil_test,
          .stencil_write_mask = state->stencil_write_mask,
          .clip               = { state->clip_left, state->clip_top, state->clip_right, state->clip_bottom },
    };
    if (run->draws && (run->pages != key.pages || !nv_gfx3d_same_buffer(&run->color_buffer, &key.color_buffer) || run->color_format != key.color_format || !nv_gfx3d_same_buffer(&run->depth_buffer, &key.depth_buffer) || run->depth_bits != key.depth_bits || run->depth_shift != key.depth_shift || run->stencil != key.stencil || run->stencil_write_mask != key.stencil_write_mask || run->depth_test != key.depth_test || run->depth_write != key.depth_write || memcmp(run->clip, key.clip, sizeof(key.clip))))
        nv_gfx3d_complete(gfx3d);
    if (!run->draws) {
        uint64_t rows[2];
        run->pages              = key.pages;
        run->color_buffer       = key.color_buffer;
        run->depth_buffer       = key.depth_buffer;
        run->color_format       = key.color_format;
        run->depth_bits         = key.depth_bits;
        run->depth_shift        = key.depth_shift;
        run->depth_test         = key.depth_test;
        run->depth_write        = key.depth_write;
        run->stencil            = key.stencil;
        run->stencil_write_mask = key.stencil_write_mask;
        memcpy(run->clip, key.clip, sizeof(key.clip));
        nv_gfx3d_run_rows(state, 0, rows);
        nv_gfx3d_run_vram(gfx3d, pages, 0, rows[0], rows[1], run->color);
        run->depth[0] = run->depth[1] = 0;
        if (state->depth_write || (state->stencil_test && state->stencil_write_mask)) {
            nv_gfx3d_run_rows(state, 1, rows);
            nv_gfx3d_run_vram(gfx3d, pages, 1, rows[0], rows[1], run->depth);
        }
    }
    run->queued.fragments += covered.fragments;
    run->queued.bytes += covered.bytes;
    run->draws += draws;
    if (run->draws >= 512)
        nv_gfx3d_complete(gfx3d);
}

/* A Celsius primitive starts, with DMA textures or not: whether its draws may join a batch, which the time of draws
   that read none of the bytes they write is charged by. That holds on a DMA pushbuffer, without DMA textures or
   aliased tiles: a batch of up to 512 draws to the same buffers completes with a draw elsewhere, a line, or a read of
   the VRAM it writes, and its time is charged when PGRAPH synchronizes or PFIFO reads a VRAM pushbuffer. Without
   batches, what was batched is charged first. */
int
nv_gfx3d_celsius_begin(nv_t *d, int dma)
{
    const uint32_t *blocks  = nv_pfb_graph_blocks(d);
    const int       batches = !dma && !d->trace && nv_pfifo_dma_active(d) && (!blocks || !nv10_pfb_graph_aliased(d));
    if (batches)
        d->gfx3d.run.exists = 1;
    else
        nv_gfx3d_flush(d);
    return batches;
}

/* Draws a Celsius primitive with `state`, its textures reading `texels`, and charges its PGRAPH time: with the batch
   when `batches` lets it join one, else at once. Returns the fragments it covers. */
uint64_t
nv_gfx3d_celsius(nv_t *d, int batches, const gfx3d_state_t *state, const nv_gfx3d_texels_t *texels,
                 const nv10_celsius_primitive_t *primitive)
{
    nv_gfx3d_t      *gfx3d     = &d->gfx3d;
    gfx3d_coverage_t now       = { 0, 0 }, covered;
    uint64_t         fragments = 0;
    switch (primitive->kind) {
        case NV10_CELSIUS_POINT:
            for (unsigned i = 0; i < primitive->count; i++) {
                const gfx3d_vertex_t *v    = &primitive->vertex[i][0];
                const float           size = primitive->size[i];
                covered                    = gfx3d_point(gfx3d->renderer, state, v, size, 0.5f);
                if (gfx3d->holds) {
                    const float half = size * 0.5f;
                    gfx3d_guard_drew(gfx3d->guard, state, (int) floorf(v->y - half) - 1, (int) ceilf(v->y + half) + 1);
                }
                nv_gfx3d_charge_texels(d, state, (uint64_t) ceilf(size * size));
                fragments += covered.fragments;
                covered = nv_gfx3d_weigh(d, state, covered);
                if (batches && nv_gfx3d_run_apart(state, texels)) {
                    nv_gfx3d_run_add(d, state, covered, 2);
                } else {
                    nv_gfx3d_complete(gfx3d);
                    now.fragments += covered.fragments;
                    now.bytes += covered.bytes;
                }
            }
            break;
        case NV10_CELSIUS_LINE:
            nv_gfx3d_complete(gfx3d);
            for (unsigned i = 0; i < primitive->count; i++) {
                const gfx3d_vertex_t *v     = primitive->vertex[i];
                const float           width = primitive->size[i];
                covered                     = gfx3d_wide_line(gfx3d->renderer, state, &v[0], &v[1], width, 0.5f);
                nv_gfx3d_charge_texels(d, state, (uint64_t) ceilf(hypotf(v[1].x - v[0].x, v[1].y - v[0].y) * width));
                fragments += covered.fragments;
                covered = nv_gfx3d_weigh(d, state, covered);
                now.fragments += covered.fragments;
                now.bytes += covered.bytes;
            }
            break;
        case NV10_CELSIUS_TRIANGLE:
            for (unsigned i = 0; i < primitive->count; i++) {
                covered = nv_gfx3d_draw(d, state, primitive->vertex[i], 0.5f);
                fragments += covered.fragments;
                covered = nv_gfx3d_weigh(d, state, covered);
                if (batches && nv_gfx3d_run_apart(state, texels)) {
                    nv_gfx3d_run_add(d, state, covered, 1);
                } else {
                    nv_gfx3d_complete(gfx3d);
                    now.fragments += covered.fragments;
                    now.bytes += covered.bytes;
                }
            }
            break;
        default:
            break;
    }
    nv_gfx3d_charge(d, now);
    return fragments;
}

/* The gfx3d format of SURFACE_FORMAT color format `format`, or -1. */
static int
nv_gfx3d_surface_format(unsigned format)
{
    switch (format) {
        case NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_Z1R5G5B5:
        case NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_X1R5G5B5:
            return GFX3D_FMT_XRGB1555;
        case NV4_PGRAPH_SURF_FORMAT_R5G6B5:
            return GFX3D_FMT_RGB565;
        case NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_Z8R8G8B8:
        case NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_X8R8G8B8:
            return GFX3D_FMT_XRGB8888;
        case NV4_PGRAPH_SURF_FORMAT_A8R8G8B8:
            return GFX3D_FMT_ARGB8888;
        default:
            return -1;
    }
}

/* Writes `width` x `height` pixels of `format`, `pitch` bytes a row from `offset`, as a PPM image at `path`: through
   the PGRAPH tile map, or with `scanout` through the aperture's. 8-bit pixels go through the display palette. */
static void
nv_gfx3d_write_image(const nv_t *d, const char *path, int scanout, uint32_t offset, uint32_t pitch, int width,
                     int height, int format)
{
    const unsigned bytes = format < 0 ? 1 : gfx3d_bytes_per_pixel(format);
    FILE          *file;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || !bytes || !(file = fopen(path, "wb")))
        return;
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            uint32_t pixel = 0;
            for (unsigned i = 0; i < bytes; i++) {
                const uint32_t address = (offset + (uint32_t) y * pitch + (uint32_t) x * bytes + i) & d->svga.vram_mask;
                const uint32_t mapped  = scanout ? nv_pfb_aperture_address(d, address) : nv10_pfb_map_address(&d->graph_map, address);
                pixel |= (uint32_t) d->svga.vram[mapped] << (8 * i);
            }
            const uint32_t argb   = format < 0 ? d->svga.map8[pixel & 0xff] : gfx3d_unpack_color(format, pixel, NULL);
            const uint8_t  rgb[3] = { argb >> 16, argb >> 8, argb };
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
    char          path[1100];
    nv_gfx3d_finish(d);
    if (s->crtc[0x28] & 3) {
        const int format = s->bpp == 15 ? GFX3D_FMT_XRGB1555 : s->bpp == 16 ? GFX3D_FMT_RGB565
            : s->bpp == 24                                                  ? GFX3D_FMT_RGB888
            : s->bpp == 32                                                  ? GFX3D_FMT_XRGB8888
                                                                            : -1;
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
