/*
 * 86Box NVIDIA NV4 to NV15 GDI rectangle and text (class 4Ah).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

static void
nv4_graph_object_clip(nv_graph_t *graph, uint32_t data)
{
    for (unsigned axis = 0; axis < 2; axis++) {
        const int16_t point = data >> (axis * 16);
        graph->object_clip_min[axis] = graph->object_clip_max[axis] & 0xffff;
        graph->object_clip_max[axis] = (uint32_t) point & 0x3ffff;
    }
}

static int
nv4_graph_gdi_mono(nv_t *d, unsigned subchannel, uint32_t data, int opaque)
{
    nv_graph_t *graph = &d->graph;
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const uint32_t context_b = nv_pgraph_object(d, subchannel)[1];
    const unsigned bit_order = context_b & 3;
    const unsigned format = (context_b >> 8) & 0x3f;
    const unsigned surface_format = graph->surface_format & 0xf;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const int formats = d->chip->graph_2d_formats;
    const int rgb32 = formats && format == 0xe && (surface_format == 7 || surface_format == 0xc);
    const int y8 = formats && format == 0xe && surface_format == 1;
    const int convert = formats && format == 0xe && surface_format == 5;
    if (!(context_a & nv_surface_2d_bound_mask(d)) ||
        (!y8 && !rgb32 && !convert && !(format == 0xc && surface_format == 5)) ||
        (bit_order != 1 && bit_order != 2) ||
        (graph->context_valid & 0x101) != 0x101 ||
        (operation != 0 && operation != 1 && operation != 3))
        return 0;

    const unsigned width = graph->mono_size & 0xffff;
    const unsigned height = graph->mono_size >> 16;
    const unsigned out_width = opaque ? graph->mono_out_size & 0xffff : width;
    const unsigned out_height = opaque ? graph->mono_out_size >> 16 : height;
    const unsigned stride = opaque ? (width + 7) & ~7u : width;
    const uint64_t bitmap_bits = (uint64_t) stride * height;
    const int left = (int16_t) graph->object_clip_min[0];
    const int top = (int16_t) graph->object_clip_min[1];
    const int right = (int32_t) (graph->object_clip_max[0] << 14) >> 14;
    const int bottom = (int32_t) (graph->object_clip_max[1] << 14) >> 14;
    for (unsigned bit = 0; bit < 32 && graph->mono_bit < bitmap_bits; bit++, graph->mono_bit++) {
        const unsigned lane = bit_order == 1 ? bit ^ 7 : bit;
        const int foreground = (data >> lane) & 1;
        if (!foreground && !opaque)
            continue;
        const unsigned column = graph->mono_bit % stride;
        const unsigned row = graph->mono_bit / stride;
        if (column >= width || column >= out_width || row >= out_height)
            continue;
        const int x = (int16_t) graph->mono_position + (int) column;
        const int y = (int16_t) (graph->mono_position >> 16) + (int) row;
        if (x >= left && x < right && y >= top && y < bottom) {
            const uint32_t color = foreground ? graph->mono_color : graph->mono_background;
            nv_pixel_write_rop(d, x, y, y8 ? 1 : rgb32 ? 4 : 2,
                               convert ? nv_pixel_rgb888_to_rgb565(color) : color, rop);
        }
    }
    return 1;
}

static int
nv_gdi_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x3fc || method == 0x5fc) {
        graph->solid_color = data;
        return 1;
    }
    switch (method) {
        case 0x5f4:
        case 0x5f8:
        case 0x7ec:
        case 0x7f0:
        case 0xbe4:
        case 0xbe8:
        case 0xff4:
        case 0xff8:
            nv4_graph_object_clip(graph, data);
            return 1;
        case 0xbec:
            graph->mono_background = data;
            return 1;
        case 0x7f4:
        case 0xbf0:
        case 0xffc:
            graph->mono_color = data;
            return 1;
        case 0x7f8:
        case 0xbf4:
            graph->mono_size = data;
            graph->mono_bit = 0;
            return 1;
        case 0xbf8:
            graph->mono_out_size = data;
            return 1;
        case 0x7fc:
        case 0xbfc:
            graph->mono_position = data;
            return 1;
        default:
            break;
    }
    if (method >= 0x800 && method < 0xa00)
        return nv4_graph_gdi_mono(d, subchannel, data, 0);
    if (method >= 0xc00 && method < 0xe00)
        return nv4_graph_gdi_mono(d, subchannel, data, 1);
    if (method >= 0x400 && method < 0x500) {
        if (method & 4) {
            const int x = (int16_t) (graph->rectangle_position >> 16);
            const int y = (int16_t) graph->rectangle_position;
            return nv_shape_solid_rectangle(d, cls, subchannel, x, y, x + (int) (data >> 16), y + (int) (data & 0xffff));
        }
        graph->rectangle_position = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x700) {
        if (!(method & 4)) {
            graph->rectangle_position = data;
            return 1;
        }
        const int x0 = (int16_t) graph->rectangle_position;
        const int y0 = (int16_t) (graph->rectangle_position >> 16);
        const int x1 = (int16_t) data;
        const int y1 = (int16_t) (data >> 16);
        const int clip_left = (int16_t) graph->object_clip_min[0];
        const int clip_top = (int16_t) graph->object_clip_min[1];
        const int clip_right = (int32_t) (graph->object_clip_max[0] << 14) >> 14;
        const int clip_bottom = (int32_t) (graph->object_clip_max[1] << 14) >> 14;
        return nv_shape_solid_rectangle(d, cls, subchannel, x0 > clip_left ? x0 : clip_left,
                                        y0 > clip_top ? y0 : clip_top,
                                        x1 < clip_right ? x1 : clip_right,
                                        y1 < clip_bottom ? y1 : clip_bottom);
    }
    return 0;
}

const nv_class_t nv4_gdi_class = {
    .id       = 0x4a,
    .format   = NV_FORMAT_GDI,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A,
    .solid    = NV_SOLID_RGB565,
    .gpu_safe = { 0, 0x7e8 },
    .software = { { 0x188, 0x198 }, { 0x2fc, 0x2fc } },
    .method   = nv_gdi_method
};

const nv_class_t nv10_gdi_class = {
    .id               = 0x4a,
    .format           = NV_FORMAT_GDI,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A,
    .solid            = NV_SOLID_Y8 | NV_SOLID_Y16 | NV_SOLID_Y32 | NV_SOLID_RGB565,
    .gpu_safe         = { 0, 0x7e8 },
    .surface2d_method = 0x198,
    .software         = { { 0x188, 0x198 }, { 0x2fc, 0x2fc } },
    .method           = nv_gdi_method
};
