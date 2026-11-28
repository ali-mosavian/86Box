/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vid_nv4_render.h"
#include "gfx3d/gfx3d.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
using namespace Gfx3D;

float
float_bits(uint32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

Vertex
decode_vertex(const uint32_t *words)
{
    Vertex vertex;
    vertex.x = float_bits(words[0]);
    vertex.y = float_bits(words[1]);
    vertex.attr.z = float_bits(words[2]);
    vertex.attr.w = float_bits(words[3]);
    vertex.attr.r = (words[4] >> 16) & 255;
    vertex.attr.g = (words[4] >> 8) & 255;
    vertex.attr.b = words[4] & 255;
    vertex.attr.a = words[4] >> 24;
    vertex.attr.sr = (words[5] >> 16) & 255;
    vertex.attr.sg = (words[5] >> 8) & 255;
    vertex.attr.sb = words[5] & 255;
    vertex.attr.fog = (words[5] >> 24) / 255.0f;
    vertex.attr.s = float_bits(words[6]);
    vertex.attr.t = float_bits(words[7]);
    return vertex;
}

Wrap
texture_wrap(unsigned mode)
{
    switch (mode) {
        case 2: return Wrap::Mirror;
        case 3:
        case 4: return Wrap::Clamp;
        default: return Wrap::Repeat;
    }
}

bool
setup_texture(State& draw, const nv4_triangle_state_t& state, const nv4_triangle_target_t& target)
{
    static constexpr PixelFormat formats[] = {
        PixelFormat::Y8, PixelFormat::ARGB1555, PixelFormat::XRGB1555, PixelFormat::ARGB4444,
        PixelFormat::RGB565, PixelFormat::ARGB8888, PixelFormat::XRGB8888
    };
    static constexpr TextureFunction functions[] = {
        TextureFunction::Decal, TextureFunction::Modulate, TextureFunction::DecalAlpha,
        TextureFunction::ModulateAlpha, TextureFunction::Decal, TextureFunction::Modulate,
        TextureFunction::Replace, TextureFunction::Add
    };
    const unsigned format = (state.format >> 8) & 15;
    const unsigned function = state.blend & 15;
    if (!format || format > 7 || !function || function > 8)
        return false;
    draw.textured = true;
    draw.texture_function = functions[function - 1];
    Texture& texture = draw.texture;
    texture.format = formats[format - 1];
    texture.log2_width = (state.format >> 16) & 15;
    texture.log2_height = (state.format >> 20) & 15;
    if (texture.log2_width > 11 || texture.log2_height > 11)
        return false;
    texture.levels = std::min(std::max(1u, (state.format >> 12) & 15),
                             1 + std::max(texture.log2_width, texture.log2_height));
    texture.wrap_s = texture_wrap((state.format >> 24) & 7);
    texture.wrap_t = texture_wrap((state.format >> 28) & 7);
    texture.color_key = (state.format & 4) != 0;
    texture.key = state.key;
    texture.morton_order = true;
    texture.compact_morton = true;
    const unsigned minify = (state.filter >> 24) & 7;
    texture.min_filter = minify == 2 || minify == 4 || minify == 6 ? Filter::Linear : Filter::Nearest;
    texture.mag_filter = ((state.filter >> 28) & 7) == 2 ? Filter::Linear : Filter::Nearest;
    texture.mip_filter = minify >= 5 ? MipFilter::Linear : minify >= 3 ? MipFilter::Nearest : MipFilter::None;
    texture.lod_bias = static_cast<int8_t>(state.filter >> 16) / 16.0f;
    uint32_t bytes = 0;
    for (unsigned level = 0; level < texture.levels; level++) {
        const unsigned width = texture.log2_width - std::min(texture.log2_width, level);
        const unsigned height = texture.log2_height - std::min(texture.log2_height, level);
        texture.level_offset[level] = target.texture_offset + bytes;
        bytes += (1u << (width + height)) * BytesPerPixel(texture.format);
    }
    return bytes <= target.texture_bytes;
}

Compare
compare(unsigned value)
{
    return value >= 1 && value <= 8 ? static_cast<Compare>(value - 1) : Compare::Always;
}

BlendFactor
blend_factor(unsigned value)
{
    return value >= 1 && value <= 11 ? static_cast<BlendFactor>(value - 1) : BlendFactor::One;
}
}

extern "C" int
nv4_render_triangles(uint8_t *vram, uint32_t size, const nv4_triangle_state_t *state,
                     const nv4_triangle_target_t *target, uint32_t indices)
{
    Gfx3D::State draw;
    switch (target->color_format) {
        case 2:
        case 3: draw.color_format = PixelFormat::XRGB1555; break;
        case 5: draw.color_format = PixelFormat::RGB565; break;
        case 7:
        case 0xb: draw.color_format = PixelFormat::XRGB8888; break;
        case 0xc: draw.color_format = PixelFormat::ARGB8888; break;
        default: return -1;
    }
    draw.color_offset = target->color_offset;
    draw.color_pitch = target->color_pitch;
    draw.depth_offset = target->depth_offset;
    draw.depth_pitch = target->depth_pitch;
    draw.clip_left = target->left;
    draw.clip_top = target->top;
    draw.clip_right = target->right;
    draw.clip_bottom = target->bottom;
    draw.alpha_ref = state->control & 255;
    draw.alpha_func = compare((state->control >> 8) & 15);
    draw.alpha_test = (state->control & 0x1000) != 0;
    draw.depth_test = (state->control & 0x4000) != 0;
    draw.depth_func = compare((state->control >> 16) & 15);
    draw.depth_write = (state->control & 0x1000000) != 0;
    draw.depth_bits = BytesPerPixel(draw.color_format) == 2 ? 16 : 24;
    draw.dither = (state->control & 0x400000) != 0;
    draw.gouraud = ((state->blend >> 6) & 3) != 1;
    draw.perspective = (state->blend & 0x100) != 0;
    draw.specular = (state->blend & 0x1000) != 0;
    draw.fog = (state->blend & 0x10000) != 0;
    draw.fog_color = state->fog;
    draw.blend = (state->blend & 0x100000) != 0;
    draw.blend_src = blend_factor((state->blend >> 24) & 15);
    draw.blend_dst = blend_factor(state->blend >> 28);
    if (target->texture_bytes && !setup_texture(draw, *state, *target))
        return -1;
    const float pixel_center = (state->control & 0x2000) ? 0.5f : 0.0f;
    const unsigned cull = (state->control >> 20) & 3;
    if (!cull)
        return 0;
    int covered = 0;
    for (unsigned shift = 0; shift < 24; shift += 12) {
        const unsigned i0 = (indices >> shift) & 15;
        const unsigned i1 = (indices >> (shift + 4)) & 15;
        const unsigned i2 = (indices >> (shift + 8)) & 15;
        if (i0 == i1 || i1 == i2 || i2 == i0)
            continue;
        const Vertex v0 = decode_vertex(state->vertex[i0]);
        const Vertex v1 = decode_vertex(state->vertex[i1]);
        const Vertex v2 = decode_vertex(state->vertex[i2]);
        const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (!std::isfinite(area) || (cull == 2 && area > 0.0f) || (cull == 3 && area < 0.0f))
            continue;
        covered += DrawTriangle({vram, size}, draw, v0, v1, v2, pixel_center);
    }
    return covered;
}
