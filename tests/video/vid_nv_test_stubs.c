/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stubs shared by the NVIDIA NV4 to NV15 tests, for what the
 *          renderer bridge (vid_nv_gfx3d.c) reaches besides gfx3d: the
 *          C++ Celsius batch, GPU lane and 3D renderers, which the
 *          tests never open, PFIFO's DMA state and PGRAPH's channel.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

void
fatal(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(EXIT_FAILURE);
}

int
nv_pfifo_dma_active(const nv_t *d)
{
    (void) d;
    return 0;
}

unsigned
nv_pgraph_channel(const nv_t *d)
{
    (void) d;
    return 0;
}

nv10_raster_gpu_t *
nv10_raster_gpu_create(gfx3d_renderer_t *host, gfx3d_guard_t *guard)
{
    (void) host;
    (void) guard;
    return NULL;
}

void
nv10_raster_gpu_destroy(nv10_raster_gpu_t *gpu)
{
    (void) gpu;
}

void
nv10_raster_gpu_flush(nv10_raster_gpu_t *gpu)
{
    (void) gpu;
}

void
nv10_raster_gpu_memory_changed(nv10_raster_gpu_t *gpu, uint32_t size)
{
    (void) gpu;
    (void) size;
}

void
nv10_raster_gpu_synchronize(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    (void) gpu;
    (void) address;
    (void) size;
}

void
nv10_raster_gpu_written(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    (void) gpu;
    (void) address;
    (void) size;
}

void
nv10_raster_gpu_flush_read(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    (void) gpu;
    (void) address;
    (void) size;
}

void
nv10_raster_gpu_reset(nv10_raster_gpu_t *gpu)
{
    (void) gpu;
}

nv10_raster_batch_t *
nv10_raster_batch_create(void)
{
    return NULL;
}

void
nv10_raster_batch_destroy(nv10_raster_batch_t *batch)
{
    (void) batch;
}

void
nv10_raster_batch_flush(nv10_raster_batch_t *batch)
{
    (void) batch;
}

nv10_raster_work_t
nv10_raster_batch_take_work(nv10_raster_batch_t *batch)
{
    (void) batch;
    return (nv10_raster_work_t) { 0, 0 };
}

void
nv10_raster_batch_flush_for_read(nv10_raster_batch_t *batch, uint32_t address, unsigned bytes)
{
    (void) batch;
    (void) address;
    (void) bytes;
}

int
nv4_render_triangles(uint8_t *memory, uint32_t size, const uint32_t *tiled_blocks, const nv4_triangle_state_t *state,
                     const nv4_triangle_target_t *target, uint32_t indices)
{
    (void) memory;
    (void) size;
    (void) tiled_blocks;
    (void) state;
    (void) target;
    (void) indices;
    return -1;
}

int
nv10_render_primitive(uint8_t *memory, uint32_t size, const uint32_t *tiled_blocks, const nv10_celsius_raster_t *state,
                      const nv4_triangle_target_t *target, const nv10_celsius_vertex_t *vertices, unsigned count,
                      nv10_raster_batch_t *batch, nv10_raster_gpu_t *gpu, nv10_raster_work_t *work)
{
    (void) memory;
    (void) size;
    (void) tiled_blocks;
    (void) state;
    (void) target;
    (void) vertices;
    (void) count;
    (void) batch;
    (void) gpu;
    (void) work;
    return -1;
}
