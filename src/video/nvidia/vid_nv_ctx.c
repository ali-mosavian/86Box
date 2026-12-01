/*
 * 86Box NVIDIA NV4 to NV15 2D context objects and formats.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/video.h>
#include "vid_nv.h"

const uint8_t nv10_context_slots_ifc[6] = {
    NV10_2D_CHROMA, NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv10_context_slots_image[5] = {
    NV10_2D_CHROMA, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};
const uint8_t nv10_context_slots_solid[5] = {
    NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
};

static void
nv4_graph_set_clip(nv_graph_t *graph, unsigned method, uint32_t data)
{
    const int extent = method == 0x304;
    for (unsigned axis = 0; axis < 2; axis++) {
        const uint16_t component = data >> (16 * axis);
        const int64_t coordinate = extent ? (int64_t) graph->clip_vertex[axis] + component :
                                           (int16_t) component;
        graph->clip_vertex[axis] = coordinate > INT32_MAX ? INT32_MAX : (int32_t) coordinate;
        graph->clip_min[axis] = graph->clip_max[axis] & 0xffff;
        graph->clip_max[axis] = graph->clip_vertex[axis] & 0x3ffff;
    }
    if (extent) {
        const uint32_t max_without_origin = (graph->vertex_valid & 0x10000000u) ? 0 : 0x40000000u;
        graph->vertex_valid = (graph->vertex_valid & ~0x50000000u) | max_without_origin;
    } else {
        graph->vertex_valid = (graph->vertex_valid & ~0x40080000u) | 0x10000000u;
    }
}

static void
nv4_graph_set_object_format(nv_t *d, unsigned subchannel, uint32_t mask, uint32_t value)
{
    nv_bind_update(d, subchannel, 1, mask, value);
}

static const uint8_t nv4_context_color_formats[] = { 0, 0xb, 8, 0xd };

/* Method 300h of most 2D classes, as the class's NV_FORMAT_* says. */
int
nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data)
{
    static const uint8_t solid_formats[] = { 0, 0xc, 9, 0xe };
    static const uint8_t upload_formats[] = { 0, 0xa, 6, 7, 0xd, 0xe };
    static const uint8_t scaled_formats[] = { 0, 6, 7, 0xd, 0xe, 0x12, 0x13, 0xa };
    if (cls->format == NV_FORMAT_CHROMA) {
        nv_graph_t *graph = &d->graph;
        if (method == 0x304) {
            graph->chroma = data;
            return 1;
        }
        if (method == 0x300 && data && data < sizeof(nv4_context_color_formats)) {
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            graph->context_format = (graph->context_format & ~0x3f000000u) | (format << 24);
            graph->context_valid |= 0x20000;
            return 1;
        }
        return 0;
    }
    if ((cls->format == NV_FORMAT_GDI || cls->format == NV_FORMAT_SOLID) &&
        method == 0x300 && data && data < sizeof(solid_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) solid_formats[data] << 8);
        return 1;
    }
    if (cls->format == NV_FORMAT_GDI && method == 0x304 && (data == 1 || data == 2)) {
        nv4_graph_set_object_format(d, subchannel, 3, data);
        return 1;
    }
    if (((cls->format == NV_FORMAT_INDEXED && method == 0x3e8) ||
         (cls->format == NV_FORMAT_UPLOAD && method == 0x300)) &&
        data && data < sizeof(upload_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) upload_formats[data] << 8);
        return 1;
    }
    if (cls->format == NV_FORMAT_SCALED && method == 0x300 && data && data < sizeof(scaled_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) scaled_formats[data] << 8);
        return 1;
    }
    return 0;
}

static int
nv_ctx_pattern_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method >= 0x400 && method < 0x440) {
        const unsigned index = method - 0x400;
        for (unsigned i = 0; i < 4; i++)
            graph->color_pattern[index + i] = ((data >> (i * 8)) & 0xff) * 0x010101;
        return 1;
    }
    if (method >= 0x500 && method < 0x580) {
        const unsigned index = (method - 0x500) >> 1;
        graph->color_pattern[index] = nv_pixel_rgb565_to_rgb888(data);
        graph->color_pattern[index + 1] = nv_pixel_rgb565_to_rgb888(data >> 16);
        return 1;
    }
    if (method >= 0x600 && method < 0x680) {
        const unsigned index = (method - 0x600) >> 1;
        graph->color_pattern[index] = video_15to32[data & 0x7fff] & 0xffffff;
        graph->color_pattern[index + 1] = video_15to32[(data >> 16) & 0x7fff] & 0xffffff;
        return 1;
    }
    if (method >= 0x700 && method < 0x800) {
        graph->color_pattern[(method - 0x700) >> 2] = data & 0xffffff;
        return 1;
    }
    switch (method) {
        case 0x300: {
            if (!data || data >= sizeof(nv4_context_color_formats))
                return 0;
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            graph->context_format = (graph->context_format & ~0x003f3f00u) | (format * 0x10100u);
            graph->context_valid |= 0x100000;
            return 1;
        }
        case 0x304:
            if (data != 1 && data != 2)
                return 0;
            nv4_graph_set_object_format(d, subchannel, 3, data);
            graph->context_valid |= 0x200000;
            return 1;
        case 0x308:
            if (data > 2)
                return 0;
            graph->pattern_config = (graph->pattern_config & ~3u) | data;
            return 1;
        case 0x30c:
            if (data != 1 && data != 2)
                return 0;
            graph->pattern_config = (graph->pattern_config & ~0x10u) | ((data - 1) << 4);
            graph->context_valid |= 0x400000;
            return 1;
        case 0x310:
        case 0x314:
            graph->pattern_color[(method - 0x310) >> 2] = data;
            return 1;
        case 0x318:
        case 0x31c: {
            const uint32_t bit_order = nv_pgraph_object(d, subchannel)[1] & 3;
            if (bit_order != 1 && bit_order != 2)
                return 0;
            if (bit_order == 1) {
                data = ((data & 0x55555555u) << 1) | ((data >> 1) & 0x55555555u);
                data = ((data & 0x33333333u) << 2) | ((data >> 2) & 0x33333333u);
                data = ((data & 0x0f0f0f0fu) << 4) | ((data >> 4) & 0x0f0f0f0fu);
            }
            graph->pattern_bitmap[(method - 0x318) >> 2] = data;
            return 1;
        }
        default:
            return 0;
    }
}

static int
nv_ctx_clip_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300 && method != 0x304)
        return 0;
    nv4_graph_set_clip(&d->graph, method, data);
    return 1;
}

static int
nv_ctx_rop_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300)
        return 0;
    d->graph.rop = data;
    return 1;
}

static int
nv_ctx_beta4_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    if (method != 0x300)
        return 0;
    d->graph.beta4 = data;
    return 1;
}

const nv_class_t nv_ctx_clip_class = {
    .id       = 0x19,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0x300, 0x304 },
    .method   = nv_ctx_clip_method
};

const nv_class_t nv_ctx_rop_class = {
    .id     = 0x43,
    .method = nv_ctx_rop_method
};

const nv_class_t nv_ctx_pattern_class = {
    .id     = 0x44,
    .method = nv_ctx_pattern_method
};

const nv_class_t nv_ctx_chroma_class = {
    .id     = 0x57,
    .format = NV_FORMAT_CHROMA,
    .rules  = NV_CLASS_NOTIFY_DMA
};

const nv_class_t nv_ctx_beta4_class = {
    .id     = 0x72,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_ctx_beta4_method
};
