/*
 * 86Box NVIDIA NV4 to NV15 3D render targets: color, depth and texture surfaces.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Fills the color and depth targets of the 3D surfaces, clipped to `clip`.
   Returns 1 when ready, 0 when nothing is visible and -1 when a surface is unusable. */
int
nv_target_surfaces(const nv_t *d, unsigned color_bytes, unsigned depth_bytes,
                   const int32_t clip[4], nv4_triangle_target_t *target, nv_triangle_bounds_t *bounds)
{
    const nv_graph_t *graph = &d->graph;
    if ((graph->surface_type & 3) != 1 || !(graph->context_valid & 4) || !graph->surface_pitch[2])
        return -1;

    *target = (nv4_triangle_target_t) {
        .color_offset = graph->surface_base[2] + graph->surface_offset[2],
        .color_pitch = graph->surface_pitch[2],
        .depth_offset = graph->surface_base[3] + graph->surface_offset[3],
        .depth_pitch = graph->surface_pitch[3],
        .color_format = (graph->surface_format >> 8) & 15,
        .left = clip[0],
        .top = clip[1],
        .right = clip[2],
        .bottom = clip[3],
    };
    if (target->left < 0)
        target->left = 0;
    if (target->top < 0)
        target->top = 0;
    if (target->right > (int) (target->color_pitch / color_bytes))
        target->right = target->color_pitch / color_bytes;
    if (target->right <= target->left || target->bottom <= target->top)
        return 0;

    const uint32_t memory_size = d->svga.vram_mask + 1;
    const uint64_t color_end = graph->surface_offset[2] + (uint64_t) (target->bottom - 1) * target->color_pitch +
                               target->right * color_bytes;
    if (color_end > (uint64_t) graph->surface_limit[2] + 1 ||
        graph->surface_base[2] + color_end > memory_size)
        return -1;
    bounds->color_end = graph->surface_base[2] + color_end;

    if (depth_bytes) {
        const uint64_t depth_end = graph->surface_offset[3] + (uint64_t) (target->bottom - 1) * target->depth_pitch +
                                   target->right * depth_bytes;
        if (!(graph->context_valid & 8) || target->depth_pitch < target->right * depth_bytes ||
            depth_end > (uint64_t) graph->surface_limit[3] + 1 ||
            graph->surface_base[3] + depth_end > memory_size)
            return -1;
        bounds->depth_end = graph->surface_base[3] + depth_end;
    }
    return 1;
}

/* Marks the pages a draw wrote for scanout. */
void
nv_target_dirty(nv_t *d, const nv4_triangle_target_t *target, const nv_triangle_bounds_t *bounds,
                int depth_write)
{
    const unsigned frame = d->svga.monitor->mon_changeframecount;
    if (nv_pfb_graph_blocks(d)) {
        d->svga.fullchange = frame;
        return;
    }
    for (unsigned page = target->color_offset >> 12; page <= ((bounds->color_end - 1) >> 12); page++)
        d->svga.changedvram[page] = frame;
    if (depth_write) {
        for (unsigned page = target->depth_offset >> 12; page <= ((bounds->depth_end - 1) >> 12); page++)
            d->svga.changedvram[page] = frame;
    }
}

/* Points texture `unit` at `offset` in the DMA object `binding` selects. */
int
nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                  uint32_t offset, nv4_triangle_target_t *target)
{
    const unsigned slot = (binding & 1) ? 0 : 1;
    const unsigned instance = (nv_pgraph_object(d, subchannel)[2] >> (slot * 16)) & 0xffff;
    nv_dma_t dma;
    if (!binding || !nv_dma_load(d, instance, &dma) ||
        !nv_dma_span(d, &dma, offset, 0, &target->texture_offset[unit]))
        return 0;

    const uint64_t available = (uint64_t) dma.limit + 1 - offset;
    if (dma.target || !(dma.flags & 0x2000)) {
        if (!target->texture_dma_read)
            return 0;
        target->texture_offset[unit] = offset;
        target->texture_bytes[unit] = MIN(available, UINT32_MAX);
        target->texture_dma[unit] = instance;
        return 1;
    }
    target->texture_bytes[unit] = d->svga.vram_mask + 1 - target->texture_offset[unit];
    if (target->texture_bytes[unit] > available)
        target->texture_bytes[unit] = available;
    return 1;
}
