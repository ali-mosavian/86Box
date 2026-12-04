/*
 * 86Box NVIDIA NV4 to NV15 3D render targets: color, depth and texture surfaces.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Keeps the target's bottom to the rows that lie inside `surface`'s limit and video memory; a clip may be open
   (16384x16384), and the pixels past them are not drawn. Returns 0 when its first row does not. */
static int
nv_target_rows(const nv_t *d, const nv_2d_surface_t *surface, unsigned bytes, nv4_triangle_target_t *target)
{
    const uint64_t end = MIN((uint64_t) (surface->limit & 0x7fffffff) + 1, (uint64_t) d->svga.vram_mask + 1 - surface->base);
    const uint64_t row = surface->offset + (uint64_t) target->right * bytes;

    if (row > end || !surface->pitch)
        return 0;
    target->bottom = (int) MIN((uint64_t) target->bottom, (end - row) / surface->pitch + 1);
    return target->bottom > target->top;
}

/* Fills the color and depth targets of the 3D surfaces, clipped to `clip`. Returns 1 when ready, 0 when the draw
   draws nothing: nothing is visible, or the surfaces it needs are not bound and set up or start past their limit or
   video memory. -1 for a swizzled target, which the model does not draw. */
int
nv_target_surfaces(const nv_t *d, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                   nv4_triangle_target_t *target)
{
    nv_2d_surface_t color, depth;
    nv_surface_linear(d, 2, color_bytes, &color);
    nv_surface_linear(d, 3, depth_bytes, &depth);
    if ((nv_surface_type(d) & 3) == 2)
        return -1;
    if ((nv_surface_type(d) & 3) != 1 || !(nv_pgraph_valid(d) & 4) || !color.pitch)
        return 0;

    *target = (nv4_triangle_target_t) {
        .color_offset = color.base + color.offset,
        .color_pitch = color.pitch,
        .depth_offset = depth.base + depth.offset,
        .depth_pitch = depth.pitch,
        .color_format = (nv_surface_formats(d) >> 8) & 15,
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

    if (!nv_target_rows(d, &color, color_bytes, target))
        return 0;
    if (depth_bytes && (!(nv_pgraph_valid(d) & 8) || target->depth_pitch < target->right * depth_bytes ||
                        !nv_target_rows(d, &depth, depth_bytes, target)))
        return 0;
    return 1;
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
        if (!target->dma_textures)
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
