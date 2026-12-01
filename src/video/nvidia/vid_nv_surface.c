/*
 * 86Box NVIDIA NV4 to NV15 surface objects.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

int
nv10_surface_bind_2d(nv_t *d, unsigned subchannel, unsigned class_id, uint32_t instance)
{
    const unsigned surface_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const int swizzled = (class_id == 0x64 || class_id == 0x7b || class_id == 0x89) && surface_class == 0x52;
    if (surface_class != 0x30 && surface_class != 0x42 && surface_class != 0x62 && !swizzled)
        return 0;

    uint32_t *context = &nv_pgraph_object(d, subchannel)[0];
    *context &= ~0x02004000u;
    if (surface_class != 0x30)
        *context |= 0x02000000u;
    if (swizzled)
        *context |= 0x4000;
    nv_pgraph_write_object(d, subchannel, 0);
    return 1;
}

uint32_t
nv_surface_2d_bound_mask(const nv_t *d)
{
    return d->board->chipset >= 0x10 ? 0x02000000 : 0x01000000;
}

int
nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                unsigned alignment_mask, uint32_t instance)
{
    nv_graph_t *graph = &d->graph;
    const uint32_t offset_mask = d->board->surface_offset_mask;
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

int
nv_surface_method(nv_t *d, unsigned class_id, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const unsigned alignment_mask = class_id == 0x62 ? 63 : 31;
    const uint32_t pitch_mask = d->board->chipset >= 0x10 ? 0xfff0 : 0x1ff0;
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
                (data & (class_id == 0x62 ? 0x003f003f : 0xe01fe01f)))
                return 0;
            graph->surface_pitch[0] = (data >> 16) & pitch_mask;
            graph->surface_pitch[1] = data & pitch_mask;
            graph->context_valid |= 0x300;
            return 1;
        case 0x308:
        case 0x30c:
            if (data & alignment_mask)
                return 0;
            graph->surface_offset[method == 0x308 ? 1 : 0] = data & d->board->surface_offset_mask;
            return 1;
        default:
            return 0;
    }
}

int
nv_surface_3d_method(nv_t *d, unsigned method, uint32_t data, int native)
{
    nv_graph_t *graph = &d->graph;
    switch (method) {
        case 0x300: {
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
            graph->surface_offset[method == 0x30c ? 2 : 3] = data & d->board->surface_offset_mask;
            graph->vertex_valid |= 8;
            return 1;
        default:
            return 0;
    }
}

int
nv_surface_swizzled_method(nv_t *d, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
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
        graph->surface_offset[5] = data & d->board->surface_offset_mask;
        graph->vertex_valid |= 8;
        return 1;
    }
    return 0;
}
