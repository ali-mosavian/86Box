/*
 * 86Box NVIDIA NV10 and NV15 texture upload (class 7Bh).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

static int
nv10_tfc_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    switch (method) {
        case 0x304:
            graph->image_position = data;
            return 1;
        case 0x308:
            graph->image_in_size = data;
            graph->image_column = graph->image_row = 0;
            return 1;
        case 0x30c:
        case 0x310:
            graph->tfc_clip[(method - 0x30c) >> 2] = data;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }

    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const int swizzled = (context_a & 0x4000) != 0;
    const unsigned surface = swizzled ? 5 : 0;
    const unsigned surface_format = (graph->surface_format >> (swizzled ? 20 : 0)) & 0xf;
    const unsigned source_bytes = format == 0xa ? 2 : format == 0xe ? 4 : 0;
    const unsigned dest_bytes = surface_format == 1 ? 1 : surface_format == 5 ? 2 : surface_format == 7 ? 4 : 0;
    const unsigned validity = swizzled ? 0x20 : 0x101;
    if (!(context_a & 0x02000000) || (graph->context_valid & validity) != validity ||
        !source_bytes || !dest_bytes || (dest_bytes != 1 && dest_bytes != source_bytes))
        return 0;

    if (!(method & 4)) {
        graph->tfc_low = data;
        return 1;
    }
    const unsigned log_width = (graph->surface_swizzle[1] >> 16) & 0xf;
    const unsigned log_height = (graph->surface_swizzle[1] >> 24) & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned width = swizzled ? 1u << log_width : pitch / dest_bytes;
    const unsigned image_width = graph->image_in_size & 0xffff;
    const unsigned image_height = graph->image_in_size >> 16;
    const unsigned pixels = 8 / source_bytes;
    const uint64_t packet = graph->tfc_low | ((uint64_t) data << 32);
    const uint32_t base = graph->surface_base[surface];
    const uint32_t offset = graph->surface_offset[surface];
    const uint64_t end = (uint64_t) graph->surface_limit[surface] + 1;
    if (base > d->svga.vram_mask || offset >= end ||
        (swizzled && (offset + ((uint64_t) width << log_height) * dest_bytes > end ||
                      base + offset + ((uint64_t) width << log_height) * dest_bytes > (uint64_t) d->svga.vram_mask + 1)))
        return 0;
    if (!image_width)
        return 1;

    const int left = graph->tfc_clip[0] & 0xffff;
    const int top = graph->tfc_clip[1] & 0xffff;
    const int right = left + (graph->tfc_clip[0] >> 16);
    const int bottom = top + (graph->tfc_clip[1] >> 16);
    for (unsigned i = 0; i < pixels && graph->image_row < image_height; i++) {
        const int x = (int16_t) graph->image_position + (int) graph->image_column;
        const int y = (int16_t) (graph->image_position >> 16) + (int) graph->image_row;
        if (++graph->image_column == image_width) {
            graph->image_column = 0;
            graph->image_row++;
        }
        if (x < left || x >= right || y < top || y >= bottom || x >= (int) width ||
            (swizzled && y >= (int) (1u << log_height)))
            continue;

        const uint64_t texel = offset + (swizzled ?
                               (uint64_t) gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, x, y, log_width,
                                                             log_height) * dest_bytes :
                               (uint64_t) y * pitch + x * dest_bytes);
        if (texel + dest_bytes > end || base + texel + dest_bytes > (uint64_t) d->svga.vram_mask + 1)
            return 0;
        const uint32_t address = base + texel;
        const uint32_t color = packet >> (i * source_bytes * 8);
        for (unsigned lane = 0; lane < dest_bytes; lane++)
            nv_pfb_graph_writeb(d, address + lane, color >> (lane * 8));
    }
    return 1;
}

/* NV4 and NV5 bind the notifier of the NV10 class and take its format method (current behaviour). */
const nv_class_t nv4_tfc_class = {
    .id     = 0x7b,
    .format = NV_FORMAT_UPLOAD,
    .rules  = NV_CLASS_NOTIFY_DMA
};

const nv_class_t nv10_tfc_class = {
    .id                = 0x7b,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_WAIT_IDLE | NV_CLASS_SWIZZLED,
    .surface2d_method  = 0x184,
    .conversion_method = 0x2fc,
    .method            = nv10_tfc_method
};
