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
            graph->image.point = data;
            return 1;
        case 0x308:
            graph->image.in_size = data;
            graph->image.column = graph->image.row = 0;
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
    nv_2d_texels_t texels = {
        .source_bytes = source_bytes,
        .clip         = {
            .left   = graph->tfc_clip[0] & 0xffff,
            .top    = graph->tfc_clip[1] & 0xffff,
            .right  = (graph->tfc_clip[0] & 0xffff) + (graph->tfc_clip[0] >> 16),
            .bottom = (graph->tfc_clip[1] & 0xffff) + (graph->tfc_clip[1] >> 16),
        },
    };
    if (swizzled)
        nv_surface_swizzled(d, dest_bytes, &texels.surface);
    else
        nv_surface_2d(d, 0, dest_bytes, &texels.surface);
    const nv_2d_surface_t *surface = &texels.surface;
    const uint64_t texels_bytes = ((uint64_t) 1 << surface->log_width << surface->log_height) * dest_bytes;
    const uint64_t end = (uint64_t) surface->limit + 1;
    if (surface->base > d->svga.vram_mask || surface->offset >= end ||
        (swizzled && (surface->offset + texels_bytes > end ||
                      surface->base + surface->offset + texels_bytes > (uint64_t) d->svga.vram_mask + 1)))
        return 0;
    if (!(graph->image.in_size & 0xffff))
        return 1;
    return nv_2d_texels(d, &texels, &graph->image, graph->tfc_low | ((uint64_t) data << 32));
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
