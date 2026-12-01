/*
 * 86Box NVIDIA NV4 to NV15 Direct3D triangles (classes 54h and 55h): the methods' state, the gfx3d state it
 * translates to, and the vertices of the triangles a draw method names.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Texture unit 0 of class 55h when only unit 1 is bound: the combiner reads its texel as 0. */
static uint8_t              nv_d3d_zero_texel[4];
static const gfx3d_memory_t nv_d3d_zero_texture = { nv_d3d_zero_texel, sizeof(nv_d3d_zero_texel) };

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

/* The compare of a 1-based compare field; others always pass. */
static gfx3d_compare_t
nv_d3d_compare(unsigned value)
{
    return value >= 1 && value <= 8 ? (gfx3d_compare_t) (value - 1) : GFX3D_CMP_ALWAYS;
}

/* The blend factor of a 1-based factor field; others are one. */
static gfx3d_blend_t
nv_d3d_blend_factor(unsigned value)
{
    return value >= 1 && value <= 11 ? (gfx3d_blend_t) (value - 1) : GFX3D_BLEND_ONE;
}

static gfx3d_wrap_t
nv_d3d_wrap(unsigned mode)
{
    switch (mode) {
        case 2: return GFX3D_WRAP_MIRROR;
        case 3:
        case 4: return GFX3D_WRAP_CLAMP;
        default: return GFX3D_WRAP_REPEAT;
    }
}

/* A texture's FORMAT and FILTER into `texture`, and in `offsets` each level's offset from its first texel: levels
   in Morton order, one after another. Returns its bytes, or 0 for a format or size it cannot have. */
static uint32_t
nv_d3d_texture(const nv4_texture_state_t *state, gfx3d_texture_t *texture, uint32_t offsets[GFX3D_MAX_LEVELS])
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_Y8,       GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555,
                                              GFX3D_FMT_ARGB4444, GFX3D_FMT_RGB565,   GFX3D_FMT_ARGB8888,
                                              GFX3D_FMT_XRGB8888 };
    const unsigned format = (state->format >> 8) & 15;
    if (!format || format > 7)
        return 0;
    gfx3d_texture_reset(texture);
    texture->format = formats[format - 1];
    texture->log2_width = (state->format >> 16) & 15;
    texture->log2_height = (state->format >> 20) & 15;
    if (texture->log2_width > 11 || texture->log2_height > 11)
        return 0;
    texture->levels = MIN(MAX(1u, (state->format >> 12) & 15), 1 + MAX(texture->log2_width, texture->log2_height));
    texture->layout = GFX3D_LAYOUT_COMPACT_MORTON;
    texture->wrap_s = nv_d3d_wrap((state->format >> 24) & 7);
    texture->wrap_t = nv_d3d_wrap((state->format >> 28) & 7);
    const unsigned minify = (state->filter >> 24) & 7;
    texture->min_filter = minify == 2 || minify == 4 || minify == 6 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    texture->mag_filter = ((state->filter >> 28) & 7) == 2 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    texture->mip_filter = minify >= 5 ? GFX3D_MIP_LINEAR : minify >= 3 ? GFX3D_MIP_NEAREST : GFX3D_MIP_NONE;
    texture->lod_bias = (int8_t) (state->filter >> 16) / 16.0f;
    uint32_t bytes = 0;
    for (unsigned level = 0; level < texture->levels; level++) {
        const unsigned width = texture->log2_width - MIN(texture->log2_width, level);
        const unsigned height = texture->log2_height - MIN(texture->log2_height, level);
        offsets[level] = bytes;
        bytes += (1u << (width + height)) * gfx3d_bytes_per_pixel(texture->format);
    }
    return bytes;
}

/* The color channels CONTROL bits 29-26 let class 55h write, as a mask of `format`. */
static uint32_t
nv_d3d_write_mask(gfx3d_format_t format, uint32_t control)
{
    const unsigned channels = (control >> 26) & 15;
    if (format == GFX3D_FMT_RGB565)
        return ((channels & 2) ? 0xf800 : 0) | ((channels & 4) ? 0x07e0 : 0) | ((channels & 8) ? 0x001f : 0);
    if (gfx3d_bytes_per_pixel(format) == 2)
        return ((channels & 2) ? 0x7c00 : 0) | ((channels & 4) ? 0x03e0 : 0) | ((channels & 8) ? 0x001f : 0);
    return ((channels & 1) ? 0xff000000 : 0) | ((channels & 2) ? 0x00ff0000 : 0) | ((channels & 4) ? 0x0000ff00 : 0) |
           ((channels & 8) ? 0x000000ff : 0);
}

/* Translates a channel's Direct3D state into the gfx3d state of draws to a surface of SURFACE_FORMAT color format
   `color_format`, with the textures bound that `units` has a bit for; class 55h with `multitexture`. Returns 0 for a
   state that draws nothing gfx3d can. */
int
nv_d3d_translate(const nv4_triangle_state_t *state, uint32_t color_format, unsigned units, int multitexture,
                 nv_d3d_draw_t *draw)
{
    static const gfx3d_tex_func_t functions[] = { GFX3D_TEX_DECAL,          GFX3D_TEX_MODULATE, GFX3D_TEX_DECAL_ALPHA,
                                                  GFX3D_TEX_MODULATE_ALPHA, GFX3D_TEX_DECAL,    GFX3D_TEX_MODULATE,
                                                  GFX3D_TEX_REPLACE,        GFX3D_TEX_ADD };
    gfx3d_state_t *st = &draw->state;
    gfx3d_state_reset(st);
    switch (color_format) {
        case 2:
        case 3: st->color_format = GFX3D_FMT_XRGB1555; break;
        case 5: st->color_format = GFX3D_FMT_RGB565; break;
        case 7:
        case 0xb: st->color_format = GFX3D_FMT_XRGB8888; break;
        case 0xc: st->color_format = GFX3D_FMT_ARGB8888; break;
        default: return 0;
    }
    st->alpha_ref = state->control & 255;
    st->alpha_func = nv_d3d_compare((state->control >> 8) & 15);
    st->alpha_test = (state->control & 0x1000) != 0;
    st->depth_test = (state->control & 0x4000) != 0;
    st->depth_func = nv_d3d_compare((state->control >> 16) & 15);
    st->depth_write = (state->control & 0x1000000) != 0;
    st->depth_bits = gfx3d_bytes_per_pixel(st->color_format) == 2 ? 16 : 24;
    st->dither = (state->control & 0x400000) != 0;
    st->gouraud = ((state->blend >> 6) & 3) != 1;
    st->perspective = (state->blend & 0x100) != 0;
    st->specular = (state->blend & 0x1000) != 0;
    st->fog = (state->blend & 0x10000) != 0;
    st->fog_color = state->fog & 0xffffff;
    st->blend = (state->blend & 0x100000) != 0;
    st->blend_src = nv_d3d_blend_factor((state->blend >> 24) & 15);
    st->blend_dst = nv_d3d_blend_factor(state->blend >> 28);
    st->textures = (units & 2) ? 2 : (units & 1);
    for (unsigned unit = 0; unit < 2; unit++) {
        draw->texture_bytes[unit] = 0;
        if (!(units & (1u << unit)))
            continue;
        draw->texture_bytes[unit] = nv_d3d_texture(&state->texture[unit], &st->texture[unit],
                                                   draw->texture_offset[unit]);
        if (!draw->texture_bytes[unit])
            return 0;
    }
    if ((units & 2) && !(units & 1)) {
        st->texture[0].format = GFX3D_FMT_ARGB8888;
        st->texture[0].memory = &nv_d3d_zero_texture;
    }
    if (multitexture) {
        if (state->stencil_func & 1)
            return 0;
        st->register_combine = 1;
        nv4_combiner_decode(state->combine_alpha, state->combine_color, state->combine_constant,
                            &st->register_combiner);
        st->color_write_mask = nv_d3d_write_mask(st->color_format, state->control);
    } else if (units & 1) {
        const unsigned function = state->blend & 15;
        if (!function || function > 8)
            return 0;
        st->texture_function = functions[function - 1];
        if (state->texture[0].format & 4) {
            /* COLOR_KEY_VALUE is a texel as the texture's format stores it, which nothing past its bytes matches */
            gfx3d_texel_key_t *key = &st->texture[0].key[0];
            const unsigned bytes = gfx3d_bytes_per_pixel(st->texture[0].format);
            key->func = bytes < 4 && (state->key >> (8 * bytes)) ? GFX3D_CMP_NEVER : GFX3D_CMP_EQUAL;
            key->key = gfx3d_unpack_color(st->texture[0].format, state->key, NULL);
        }
    }
    return 1;
}

/* A vertex as the class's vertex words hold it: x, y, z and 1/w as floats, the diffuse color as A8R8G8B8, the
   specular color with the fog in its alpha, and the coordinates of texture 0, then in class 55h of texture 1. */
static gfx3d_vertex_t
nv_d3d_vertex(const uint32_t *words, int multitexture)
{
    gfx3d_vertex_t vertex;
    float values[10];
    memset(&vertex, 0, sizeof(vertex));
    memcpy(values, words, sizeof(values));
    vertex.x = values[0];
    vertex.y = values[1];
    vertex.attr.z = values[2];
    vertex.attr.r = (words[4] >> 16) & 255;
    vertex.attr.g = (words[4] >> 8) & 255;
    vertex.attr.b = words[4] & 255;
    vertex.attr.a = words[4] >> 24;
    vertex.attr.sr = (words[5] >> 16) & 255;
    vertex.attr.sg = (words[5] >> 8) & 255;
    vertex.attr.sb = words[5] & 255;
    vertex.attr.fog = (words[5] >> 24) / 255.0f;
    vertex.attr.tex[0] = (gfx3d_coord_t) { values[6], values[7], values[3] };
    vertex.attr.tex[1] = (gfx3d_coord_t) { multitexture ? values[8] : 0.0f, multitexture ? values[9] : 0.0f, values[3] };
    return vertex;
}

/* The channel's gfx3d state for a draw to `target`: translated again when a method or what it was translated for
   changed, and pointed at the target's surfaces and texels. NULL when it cannot draw there. */
static const gfx3d_state_t *
nv_d3d_state(nv_t *d, unsigned channel, const nv4_triangle_target_t *target)
{
    nv_d3d_draw_t *draw = &d->graph.d3d.draw[channel];
    const unsigned units = (target->texture_bytes[0] ? 1 : 0) | (target->texture_bytes[1] ? 2 : 0);
    if (!draw->current || draw->color_format != target->color_format || draw->units != units ||
        draw->multitexture != target->multitexture) {
        draw->drawable = nv_d3d_translate(&d->graph.d3d.channel[channel], target->color_format, units,
                                          target->multitexture, draw);
        draw->color_format = target->color_format;
        draw->units = units;
        draw->multitexture = target->multitexture;
        draw->current = 1;
    }
    if (!draw->drawable)
        return NULL;
    gfx3d_state_t *st = &draw->state;
    st->color_buffer.offset = target->color_offset;
    st->color_buffer.pitch = target->color_pitch;
    st->depth_buffer.offset = target->depth_offset;
    st->depth_buffer.pitch = target->depth_pitch;
    st->clip_left = target->left;
    st->clip_top = target->top;
    st->clip_right = target->right;
    st->clip_bottom = target->bottom;
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        if (draw->texture_bytes[unit] > target->texture_bytes[unit])
            return NULL;
        for (unsigned level = 0; level < st->texture[unit].levels; level++)
            st->texture[unit].level_offset[level] = target->texture_offset[unit] + draw->texture_offset[unit][level];
    }
    return st;
}

/* Draws the two triangles of a draw method's word, each three 4-bit vertex indices from bit 0 and from bit 12, those
   the cull mode lets through; a triangle that repeats an index is none. Returns 0 when it refused the draw. */
static int
nv_d3d_triangles(nv_t *d, unsigned channel, const nv4_triangle_target_t *target, uint32_t indices)
{
    const nv4_triangle_state_t *state = &d->graph.d3d.channel[channel];
    const gfx3d_state_t *st = nv_d3d_state(d, channel, target);
    if (!st)
        return 0;
    const float pixel_center = (state->control & 0x2000) ? 0.5f : 0.0f;
    const unsigned cull = (state->control >> 20) & 3;
    if (!cull)
        return 1;
    for (unsigned shift = 0; shift < 24; shift += 12) {
        const unsigned i0 = (indices >> shift) & 15;
        const unsigned i1 = (indices >> (shift + 4)) & 15;
        const unsigned i2 = (indices >> (shift + 8)) & 15;
        if (i0 == i1 || i1 == i2 || i2 == i0)
            continue;
        if (target->multitexture && (i0 >= 8 || i1 >= 8 || i2 >= 8))
            return 0;
        const gfx3d_vertex_t vertices[3] = { nv_d3d_vertex(state->vertex[i0], target->multitexture),
                                             nv_d3d_vertex(state->vertex[i1], target->multitexture),
                                             nv_d3d_vertex(state->vertex[i2], target->multitexture) };
        const float area = (vertices[1].x - vertices[0].x) * (vertices[2].y - vertices[0].y) -
                           (vertices[1].y - vertices[0].y) * (vertices[2].x - vertices[0].x);
        if (!isfinite(area) || (cull == 2 && area > 0.0f) || (cull == 3 && area < 0.0f))
            continue;
        nv_gfx3d_draw(d, st, vertices, pixel_center);
    }
    return 1;
}

static int
nv4_graph_draw_triangles(nv_t *d, unsigned channel, unsigned subchannel, int multitexture, uint32_t indices)
{
    const nv4_triangle_state_t *state = &d->graph.d3d.channel[channel];
    if (!(nv_pgraph_object(d, subchannel)[0] & 0x02000000))
        return 0;

    const unsigned format = (nv_surface_formats(d) >> 8) & 15;
    const unsigned pixel_bytes = format == 2 || format == 3 || format == 5 ? 2 : 4;
    const unsigned depth_bytes = state->control & 0x01004000 ? pixel_bytes : 0;
    nv4_triangle_target_t target;
    nv_triangle_bounds_t bounds;
    int32_t clip[4];
    nv_ctx_clip_3d(d, clip);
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
    nv_gfx3d_note_target(d, &target);
    return nv_d3d_triangles(d, channel, &target, indices);
}

/* Class 54h: one texture, eight-word vertices. */
static int
nv_d3d5_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_triangle_state_t *state = &d->graph.d3d.channel[channel];
    if (method == 0x184 || method == 0x188 || method == 0x18c)
        return nv_d3d_texture_context(d, subchannel, method, data) ? 1 : -1;
    if (method >= 0x300 && method < 0x400)
        d->graph.d3d.draw[channel].current = 0;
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
    nv4_triangle_state_t *state = &d->graph.d3d.channel[channel];
    if (method == 0x184 || method == 0x188 || method == 0x18c)
        return nv_d3d_texture_context(d, subchannel, method, data) ? 1 : -1;
    if (method >= 0x300 && method < 0x400)
        d->graph.d3d.draw[channel].current = 0;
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
