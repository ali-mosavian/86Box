/*
 * 86Box NVIDIA NV4 to NV15 Direct3D triangles (classes 54h and 55h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

int
nv_d3d_texture_context(nv_t *d, unsigned subchannel, unsigned method, uint32_t instance)
{
    const unsigned object = instance << 4;
    const uint32_t flags = nv_ramin_readl(d, object);
    const unsigned class_id = flags & 0xfff;
    if (method != 0x18c) {
        if (class_id != 0x30 &&
            ((flags & 0x0ff00000) || (nv_ramin_readl(d, object + 4) & 0xff) != 0xff))
            return 0;
        return nv_dma_bind(d, subchannel, method == 0x184 ? 1 : 2, 2, instance);
    }
    if (class_id != 0x53 && class_id != 0x30)
        return 0;
    uint32_t *context = &nv_pgraph_object(d, subchannel)[0];
    *context &= ~0x02000000u;
    if (class_id == 0x53)
        *context |= 0x02000000u;
    nv_pgraph_write_object(d, subchannel, 0);
    return 1;
}

int
nv_d3d_triangle_target(const nv_t *d, unsigned color_bytes, unsigned depth_bytes,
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

void
nv_d3d_dirty_triangle(nv_t *d, const nv4_triangle_target_t *target, const nv_triangle_bounds_t *bounds,
                      int depth_write)
{
    const unsigned frame = d->svga.monitor->mon_changeframecount;
    if (d->graph_map.active) {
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

int
nv_d3d_texture_target(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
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

static int
nv4_graph_draw_triangles(nv_t *d, unsigned channel, unsigned subchannel, unsigned class_id, uint32_t indices)
{
    const nv_graph_t *graph = &d->graph;
    const nv4_triangle_state_t *state = &graph->triangles[channel];
    if (!(nv_pgraph_object(d, subchannel)[0] & 0x02000000))
        return 0;

    const unsigned format = (graph->surface_format >> 8) & 15;
    const unsigned pixel_bytes = format == 2 || format == 3 || format == 5 ? 2 : 4;
    const unsigned depth_bytes = state->control & 0x01004000 ? pixel_bytes : 0;
    nv4_triangle_target_t target;
    nv_triangle_bounds_t bounds;
    const int32_t clip[4] = {
        (int16_t) graph->clip_min[0], (int16_t) graph->clip_min[1], graph->clip_max[0], graph->clip_max[1],
    };
    const int ready = nv_d3d_triangle_target(d, pixel_bytes, depth_bytes, clip, &target, &bounds);
    if (ready <= 0)
        return ready == 0;

    const uint32_t memory_size = d->svga.vram_mask + 1;
    target.multitexture = class_id == 0x55;
    for (unsigned unit = 0; unit < (target.multitexture ? 2u : 1u); unit++) {
        const nv4_texture_state_t *texture = &state->texture[unit];
        if (!(texture->format & 3))
            continue;
        if (!nv_d3d_texture_target(d, subchannel, unit, texture->format & 3, texture->offset, &target))
            return 0;
    }
    const uint32_t *blocks = d->graph_map.active ? d->graph_map.blocks : NULL;
    const int pixels = nv4_render_triangles(d->svga.vram, memory_size, blocks, state, &target, indices);
    if (pixels < 0)
        return 0;
    if (pixels)
        nv_d3d_dirty_triangle(d, &target, &bounds, state->control & 0x01000000);
    return 1;
}

int
nv_d3d_method(nv_t *d, unsigned channel, unsigned subchannel, unsigned class_id,
              unsigned method, uint32_t data)
{
    nv4_triangle_state_t *state = &d->graph.triangles[channel];
    if (class_id == 0x55) {
        switch (method) {
            case 0x308:
            case 0x30c:
                if (data & 0xff)
                    return 0;
                state->texture[(method - 0x308) >> 2].offset = data;
                return 1;
            case 0x310:
            case 0x314: state->texture[(method - 0x310) >> 2].format = data; return 1;
            case 0x318:
            case 0x31c: state->texture[(method - 0x318) >> 2].filter = data; return 1;
            case 0x320: state->combine_alpha[0] = data; return 1;
            case 0x324: state->combine_color[0] = data; return 1;
            case 0x32c: state->combine_alpha[1] = data; return 1;
            case 0x330: state->combine_color[1] = data; return 1;
            case 0x334: state->combine_constant = data; return 1;
            case 0x338: state->blend = data; return 1;
            case 0x33c: state->control = data; return 1;
            case 0x340: state->stencil_func = data; return 1;
            case 0x344: state->stencil_operation = data; return 1;
            case 0x348: state->fog = data; return 1;
            default: break;
        }
        if (method >= 0x400 && method < 0x540) {
            const unsigned word = (method - 0x400) >> 2;
            state->vertex[word / 10][word % 10] = data;
            return 1;
        }
        return method >= 0x540 && method < 0x600 &&
               nv4_graph_draw_triangles(d, channel, subchannel, class_id, data);
    }
    switch (method) {
        case 0x300: state->key = data; return 1;
        case 0x304:
            if (data & 0xff)
                return 0;
            state->texture[0].offset = data;
            return 1;
        case 0x308: state->texture[0].format = data; return 1;
        case 0x30c: state->texture[0].filter = data; return 1;
        case 0x310: state->blend = data; return 1;
        case 0x314: state->control = data; return 1;
        case 0x318: state->fog = data; return 1;
        default: break;
    }
    if (method >= 0x400 && method < 0x600) {
        state->vertex[(method - 0x400) >> 5][(method >> 2) & 7] = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x700)
        return nv4_graph_draw_triangles(d, channel, subchannel, class_id, data);
    return 0;
}
