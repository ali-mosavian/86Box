/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 3D render targets: color, depth and texture
 *          surfaces.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The bytes from `surface`'s base to the end of its limit or of video memory, whichever comes first. */
static uint64_t
nv_target_end(const nv_t *d, const nv_2d_surface_t *surface)
{
    return MIN((uint64_t) (surface->limit & 0x7fffffff) + 1, (uint64_t) d->svga.vram_mask + 1 - surface->base);
}

/* Keeps the target's bottom to the rows that lie inside `surface`'s limit and video memory; a clip may be open
   (16384x16384), and the pixels past them are not drawn. A swizzled surface lies in Morton order, its rows
   interleaved: all of it must lie inside. Returns 0 when its first row, or the swizzled surface, does not. */
static int
nv_target_rows(const nv_t *d, const nv_2d_surface_t *surface, unsigned bytes, nv4_triangle_target_t *target)
{
    const uint64_t end = nv_target_end(d, surface);

    if (surface->swizzled)
        return surface->offset + ((uint64_t) bytes << (surface->log_width + surface->log_height)) <= end;
    const uint64_t row = surface->offset + (uint64_t) target->right * bytes;
    if (row > end || !surface->pitch)
        return 0;
    target->bottom = (int) MIN((uint64_t) target->bottom, (end - row) / surface->pitch + 1);
    return target->bottom > target->top;
}

/* Fills the color and depth targets of the 3D surfaces of `type`, 1 in rows and 2 swizzled, clipped to `clip` and to
   a swizzled target's size. Returns 1 when ready, 0 when the draw draws nothing: another type, nothing is visible, or
   the surfaces it needs are not bound and set up or start past their limit or video memory. The zeta of a swizzled
   target is swizzled as its color surface is. */
int
nv_target_surfaces(const nv_t *d, unsigned type, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                   nv4_triangle_target_t *target)
{
    nv_2d_surface_t color, depth;
    nv_surface_3d(d, 2, color_bytes, type == 2, &color);
    nv_surface_3d(d, 3, depth_bytes, type == 2, &depth);
    if (!type || type > 2 || !(nv_pgraph_valid(d) & 4) || (!color.swizzled && !color.pitch))
        return 0;

    *target = (nv4_triangle_target_t) {
        .color_offset = color.base + color.offset,
        .color_pitch  = color.pitch,
        .depth_offset = depth.base + depth.offset,
        .depth_pitch  = depth.pitch,
        .color_format = (nv_surface_formats(d) >> 8) & 15,
        .swizzled     = color.swizzled,
        .log2_width   = color.log_width,
        .log2_height  = color.log_height,
        .left         = clip[0],
        .top          = clip[1],
        .right        = clip[2],
        .bottom       = clip[3],
    };
    const int width = color.swizzled ? 1 << color.log_width : (int) (target->color_pitch / color_bytes);
    if (target->left < 0)
        target->left = 0;
    if (target->top < 0)
        target->top = 0;
    if (target->right > width)
        target->right = width;
    if (color.swizzled && target->bottom > 1 << color.log_height)
        target->bottom = 1 << color.log_height;
    if (target->right <= target->left || target->bottom <= target->top)
        return 0;

    if (!nv_target_rows(d, &color, color_bytes, target))
        return 0;
    if (depth_bytes && (!(nv_pgraph_valid(d) & 8) || (!depth.swizzled && target->depth_pitch < target->right * depth_bytes) || !nv_target_rows(d, &depth, depth_bytes, target)))
        return 0;
    return 1;
}

/* The instance of the DMA object a texture `binding` selects: 1 the object's first, 2 its second. */
static unsigned
nv_target_instance(nv_t *d, unsigned subchannel, unsigned binding)
{
    const unsigned slot = (binding & 1) ? 0 : 1;
    return (nv_pgraph_object(d, subchannel)[2] >> (slot * 16)) & 0xffff;
}

/* Points texture `unit` at `offset` in the DMA object `binding` selects. */
int
nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                  uint32_t offset, nv4_triangle_target_t *target)
{
    const unsigned instance = nv_target_instance(d, subchannel, binding);
    nv_dma_t       dma;
    if (!binding || !nv_dma_load(d, instance, &dma) || !nv_dma_span(d, &dma, offset, 0, &target->texture_offset[unit]))
        return 0;

    const uint64_t available = (uint64_t) dma.limit + 1 - offset;
    if (dma.target || !(dma.flags & 0x2000)) {
        if (!target->dma_textures)
            return 0;
        target->texture_offset[unit] = offset;
        target->texture_bytes[unit]  = MIN(available, UINT32_MAX);
        target->texture_dma[unit]    = instance;
        return 1;
    }
    target->texture_bytes[unit] = d->svga.vram_mask + 1 - target->texture_offset[unit];
    if (target->texture_bytes[unit] > available)
        target->texture_bytes[unit] = available;
    return 1;
}

/* Reads `bytes` bytes at `offset` in the DMA object `binding` selects, as a texture's palette is read; 0 when the
   object does not cover them. */
int
nv_target_read(nv_t *d, unsigned subchannel, unsigned binding, uint32_t offset, uint8_t *dest, unsigned bytes)
{
    nv_dma_t dma;
    return binding && nv_dma_load(d, nv_target_instance(d, subchannel, binding), &dma) && nv_dma_read(d, &dma, offset, dest, bytes);
}
