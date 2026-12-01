/*
 * 86Box NVIDIA NV4 to NV15 Direct3D triangles (classes 54h and 55h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static int
nv_d3d_texture_context(nv_t *d, unsigned subchannel, unsigned method, uint32_t instance)
{
    const unsigned object = instance << 4;
    const uint32_t flags = nv_ramin_readl(d, object);
    const unsigned class_id = flags & 0xfff;
    if (method != 0x18c) {
        if (class_id != 0x30 &&
            ((flags & 0x0ff00000) || (nv_ramin_readl(d, object + 4) & 0xff) != 0xff))
            return 0;
        return nv_bind_dma(d, subchannel, method == 0x184 ? NV_BIND_DMA_A : NV_BIND_DMA_B, 2, instance);
    }
    if (class_id != 0x53 && class_id != 0x30)
        return 0;
    nv_bind_update(d, subchannel, 0, 0x02000000u, class_id == 0x53 ? 0x02000000u : 0);
    return 1;
}

static int
nv4_graph_draw_triangles(nv_t *d, unsigned channel, unsigned subchannel, int multitexture, uint32_t indices)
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
    const int ready = nv_target_surfaces(d, pixel_bytes, depth_bytes, clip, &target, &bounds);
    if (ready <= 0)
        return ready == 0;

    target.multitexture = multitexture;
    for (unsigned unit = 0; unit < (target.multitexture ? 2u : 1u); unit++) {
        const nv4_texture_state_t *texture = &state->texture[unit];
        if (!(texture->format & 3))
            continue;
        if (!nv_target_texture(d, subchannel, unit, texture->format & 3, texture->offset, &target))
            return 0;
    }
    const int pixels = nv_gfx3d_triangles(d, state, &target, indices);
    if (pixels < 0)
        return 0;
    if (pixels)
        nv_target_dirty(d, &target, &bounds, state->control & 0x01000000);
    return 1;
}

/* Class 54h: one texture, eight-word vertices. */
static int
nv_d3d5_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_triangle_state_t *state = &d->graph.triangles[channel];
    if (method == 0x184 || method == 0x188 || method == 0x18c)
        return nv_d3d_texture_context(d, subchannel, method, data) ? 1 : -1;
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
        return nv4_graph_draw_triangles(d, channel, subchannel, 0, data);
    return 0;
}

/* Class 55h: two textures and their combiners, ten-word vertices. */
static int
nv_d3d6_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_triangle_state_t *state = &d->graph.triangles[channel];
    if (method == 0x184 || method == 0x188 || method == 0x18c)
        return nv_d3d_texture_context(d, subchannel, method, data) ? 1 : -1;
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
    return method >= 0x540 && method < 0x600 && nv4_graph_draw_triangles(d, channel, subchannel, 1, data);
}

const nv_class_t nv_d3d5_class = {
    .id     = 0x54,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_d3d5_method
};

const nv_class_t nv_d3d6_class = {
    .id     = 0x55,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_d3d6_method
};
