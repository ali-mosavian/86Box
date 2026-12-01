/*
 * 86Box NVIDIA NV4 to NV15 GDI rectangle and text (class 4Ah).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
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

/* The clip rectangle the GDI object sets itself. */
static nv_2d_rect_t
nv4_graph_object_clip_rect(const nv_graph_t *graph)
{
    return (nv_2d_rect_t) {
        .left   = (int16_t) graph->object_clip_min[0],
        .top    = (int16_t) graph->object_clip_min[1],
        .right  = (int32_t) (graph->object_clip_max[0] << 14) >> 14,
        .bottom = (int32_t) (graph->object_clip_max[1] << 14) >> 14,
    };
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
    nv_2d_combine_t combine;
    nv_2d_mono_t mono = {
        .colors     = { graph->mono_background, graph->mono_color },
        .opaque     = opaque,
        .msb_first  = bit_order == 1,
        .width      = width,
        .height     = height,
        .stride     = opaque ? (width + 7) & ~7u : width,
        .out_width  = opaque ? graph->mono_out_size & 0xffff : width,
        .out_height = opaque ? graph->mono_out_size >> 16 : height,
        .x          = (int16_t) graph->mono_position,
        .y          = (int16_t) (graph->mono_position >> 16),
        .clip       = nv4_graph_object_clip_rect(graph),
    };
    nv_ctx_combine(d, context_a, &combine);
    nv_surface_2d(d, 0, y8 ? 1 : rgb32 ? 4 : 2, &mono.surface);
    mono.rop = combine.rop;
    mono.pattern = combine.pattern;
    for (unsigned i = 0; i < 2 && convert; i++)
        mono.colors[i] = nv_2d_rgb888_to_rgb565(mono.colors[i]);
    nv_2d_mono(d, &mono, data, &graph->mono_bit);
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
            nv_2d_fill_t fill;
            nv_shape_fill(d, cls, subchannel, &fill);
            return nv_2d_fill(d, &fill, (nv_2d_rect_t) { x, y, x + (int) (data >> 16), y + (int) (data & 0xffff) });
        }
        graph->rectangle_position = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x700) {
        if (!(method & 4)) {
            graph->rectangle_position = data;
            return 1;
        }
        const nv_2d_rect_t clip = nv4_graph_object_clip_rect(graph);
        const nv_2d_rect_t rect = {
            MAX((int16_t) graph->rectangle_position, clip.left),
            MAX((int16_t) (graph->rectangle_position >> 16), clip.top),
            MIN((int16_t) data, clip.right),
            MIN((int16_t) (data >> 16), clip.bottom),
        };
        nv_2d_fill_t fill;
        nv_shape_fill(d, cls, subchannel, &fill);
        return nv_2d_fill(d, &fill, rect);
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
