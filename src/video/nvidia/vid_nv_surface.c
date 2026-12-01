/*
 * 86Box NVIDIA NV4 to NV15 surface objects.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

uint32_t
nv_surface_2d_bound_mask(const nv_t *d)
{
    return d->chip->graph_surface2d_bound;
}

/* Linear 2D surface `index`, 0 the destination and 1 the source, at `bytes` per pixel. */
void
nv_surface_2d(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_graph_t *graph = &d->graph;
    *surface = (nv_2d_surface_t) {
        .base   = graph->surface_base[index],
        .offset = graph->surface_offset[index],
        .pitch  = graph->surface_pitch[index],
        .limit  = graph->surface_limit[index],
        .bytes  = bytes
    };
}

/* The swizzled surface at `bytes` per pixel. */
void
nv_surface_swizzled(const nv_t *d, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_graph_t *graph = &d->graph;
    *surface = (nv_2d_surface_t) {
        .base       = graph->surface_base[5],
        .offset     = graph->surface_offset[5],
        .limit      = graph->surface_limit[5],
        .bytes      = bytes,
        .swizzled   = 1,
        .log_width  = (graph->surface_swizzle[1] >> 16) & 0xf,
        .log_height = (graph->surface_swizzle[1] >> 24) & 0xf
    };
}

int
nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                unsigned alignment_mask, uint32_t instance)
{
    nv_graph_t *graph = &d->graph;
    const uint32_t offset_mask = d->chip->surface_offset_mask;
    const unsigned object = instance << 4;
    const uint32_t flags = nv_ramin_readl(d, object);
    const unsigned dma_class = flags & 0xfff;
    const uint32_t base = (nv_ramin_readl(d, object + 8) & ~0xfffu) | (flags >> 20);
    if (dma_class != 0x30 && dma_class != 0x3d && (!expected || dma_class != expected))
        return 0;
    if ((base & alignment_mask) || ((flags >> 16) & 3))
        return 0;

    const uint32_t limit = nv_ramin_readl(d, object + 4);
    graph->surface_base[surface] = base & offset_mask;
    graph->surface_limit[surface] = (limit & offset_mask) | 0xf;
    graph->context_valid &= ~(1u << surface);
    if (dma_class == 0x30)
        graph->surface_limit[surface] |= 0x80000000u;
    else
        graph->context_valid |= 1u << surface;
    return 1;
}

static int
nv_surface_2d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const int align64 = cls->rules & NV_CLASS_ALIGN64;
    const unsigned alignment_mask = align64 ? 63 : 31;
    const uint32_t pitch_mask = d->chip->graph_surface_pitch_mask;
    switch (method) {
        case 0x184:
            return nv_surface_bind(d, 1, 2, alignment_mask, data);
        case 0x188:
            return nv_surface_bind(d, 0, 0, alignment_mask, data);
        case 0x300: {
            static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd };
            if (!data || data >= sizeof(formats))
                return 0;
            const uint32_t format = formats[data];
            graph->surface_format = (graph->surface_format & ~0xffu) | (format * 0x11);
            return 1;
        }
        case 0x304:
            if (!(data & 0xffff) || !(data >> 16) ||
                (data & (align64 ? 0x003f003f : 0xe01fe01f)))
                return 0;
            graph->surface_pitch[0] = (data >> 16) & pitch_mask;
            graph->surface_pitch[1] = data & pitch_mask;
            graph->context_valid |= 0x300;
            return 1;
        case 0x308:
        case 0x30c:
            if (data & alignment_mask)
                return 0;
            graph->surface_offset[method == 0x308 ? 1 : 0] = data & d->chip->surface_offset_mask;
            return 1;
        default:
            return 0;
    }
}

/* SURFACE_3D's FORMAT: color format, surface type and swizzle size, which Celsius sets too. */
int
nv_surface_3d_format(nv_t *d, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    static const uint8_t formats[] = { 0, 2, 3, 5, 7, 0xb, 9, 0xa, 0xc };
    const unsigned color = data & 0xff;
    const unsigned type = (data >> 8) & 0xff;
    const unsigned width_shift = (data >> 16) & 0xff;
    const unsigned height_shift = data >> 24;
    if (!color || color >= sizeof(formats) || (type != 1 && type != 2) ||
        width_shift > 11 || height_shift > 11)
        return 0;
    graph->surface_format = (graph->surface_format & ~0xf00u) | ((uint32_t) formats[color] << 8);
    graph->surface_type = (graph->surface_type & ~3u) | type;
    graph->surface_swizzle[0] = data & 0x0f0f0000;
    return 1;
}

static int
nv_surface_3d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const int native = cls->rules & NV_CLASS_ALIGN64;
    switch (method) {
        case 0x184:
        case 0x188:
            return nv_surface_bind(d, method == 0x184 ? 2 : 3, 0, native ? 63 : 31, data) ? 1 : -1;
        case 0x300:
            return nv_surface_3d_format(d, data);
        case 0x304:
            graph->clip_min[0] = graph->clip_min[1] = 0;
            graph->clip_vertex[0] = graph->clip_max[0] = data & 0xffff;
            graph->clip_vertex[1] = graph->clip_max[1] = data >> 16;
            graph->vertex_valid &= ~0x50000000u;
            return 1;
        case 0x308:
            if (!(data & 0xffff) || !(data >> 16) || (data & (native ? 0x003f003f : 0xe01fe01f)))
                return 0;
            graph->surface_pitch[2] = data & 0xffff;
            graph->surface_pitch[3] = data >> 16;
            graph->vertex_valid |= 4;
            graph->context_valid |= 0xc00;
            return 1;
        case 0x30c:
        case 0x310:
            if (data & (native ? 63 : 31))
                return 0;
            graph->surface_offset[method == 0x30c ? 2 : 3] = data & d->chip->surface_offset_mask;
            graph->vertex_valid |= 8;
            return 1;
        default:
            return 0;
    }
}

static int
nv_surface_swizzled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    if (method == 0x184)
        return nv_surface_bind(d, 5, 0, 31, data) ? 1 : -1;
    if (method == 0x300) {
        static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd, 0, 0 };
        const unsigned color = data & 0xffff;
        const unsigned width_shift = (data >> 16) & 0xff;
        const unsigned height_shift = data >> 24;
        if (!color || color >= sizeof(formats) || !width_shift || width_shift > 11 ||
            !height_shift || height_shift > 11)
            return 0;
        graph->surface_format = (graph->surface_format & ~0xf00000u) | ((uint32_t) formats[color] << 20);
        graph->surface_swizzle[1] = data & 0x0f0f0000;
        return 1;
    }
    if (method == 0x304 && !(data & 31)) {
        graph->surface_offset[5] = data & d->chip->surface_offset_mask;
        graph->vertex_valid |= 8;
        return 1;
    }
    return 0;
}

const nv_class_t nv_surface_2d_class = {
    .id       = 0x42,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

/* NV4 and NV5 take the NV10 class too (current behaviour). */
const nv_class_t nv10_surface_2d_class = {
    .id       = 0x62,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

const nv_class_t nv_surface_swizzled_class = {
    .id     = 0x52,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_surface_swizzled_method
};

const nv_class_t nv_surface_3d_class = {
    .id       = 0x53,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .software = { { 0x2f8, 0x2fc } },
    .method   = nv_surface_3d_method
};

const nv_class_t nv10_surface_3d_class = {
    .id       = 0x93,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .software = { { 0x2f8, 0x2fc } },
    .method   = nv_surface_3d_method
};
