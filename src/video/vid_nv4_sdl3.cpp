/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vid_nv4_sdl3.h"
#include "nvidia/vid_nv_combiner.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

extern "C" {
#include <86box/86box.h>
}

namespace
{
bool
translate_texture(const Gfx3D::Texture& source, gfx3d_texture_t& target, gfx3d_memory_t& memory)
{
    const bool morton = source.morton_order || source.compact_morton;
    if (source.levels > GFX3D_MAX_LEVELS || source.color_key || source.texel_offset ||
        (morton && !source.compact_morton && source.log2_width != source.log2_height) ||
        (morton && !Gfx3D::BytesPerPixel(source.format)))
        return false;

    static_assert(Gfx3D::Texture::MaxLevels == GFX3D_MAX_LEVELS);
    target.format = static_cast<gfx3d_format_t>(source.format);
    target.log2_width = source.log2_width;
    target.log2_height = source.log2_height;
    target.clamp_width = source.clamp_width;
    target.clamp_height = source.clamp_height;
    target.levels = source.levels;
    std::copy_n(source.level_offset, source.levels, target.level_offset);
    std::copy_n(source.level_pitch, source.levels, target.level_pitch);
    target.layout = morton ? GFX3D_LAYOUT_COMPACT_MORTON : GFX3D_LAYOUT_ROWS;
    target.palette = source.palette;
    target.wrap_s = static_cast<gfx3d_wrap_t>(source.wrap_s);
    target.wrap_t = static_cast<gfx3d_wrap_t>(source.wrap_t);
    target.mag_filter = static_cast<gfx3d_filter_t>(source.mag_filter);
    target.min_filter = static_cast<gfx3d_filter_t>(source.min_filter);
    target.mip_filter = static_cast<gfx3d_mip_filter_t>(source.mip_filter);
    target.fixed_lod = source.fixed_lod;
    target.lod = source.lod;
    target.lod_bias = source.lod_bias;
    target.signed_chroma = source.signed_chroma;
    if (source.memory) {
        const auto& texels = *source.memory;
        memory = { texels.base, texels.size, texels.address_blocks, texels.address_shift };
        target.memory = &memory;
        target.memory_id = source.memory_id;
    }
    return true;
}

bool
translate_state(const Gfx3D::State& source, gfx3d_state_t& target, gfx3d_memory_t (&texture_memory)[2])
{
    if (source.stencil.enabled || source.texture_combiner ||
        (source.second_textured && !source.register_combiner.enabled) ||
        source.source_color != Gfx3D::SourceColor::Normal)
        return false;

    gfx3d_state_reset(&target);
    target.color_buffer.offset = source.color_offset;
    target.color_buffer.pitch = source.color_pitch;
    target.color_format = static_cast<gfx3d_format_t>(source.color_format);
    target.color_write_mask = source.color_write_mask;
    target.clip_left = source.clip_left;
    target.clip_top = source.clip_top;
    target.clip_right = source.clip_right;
    target.clip_bottom = source.clip_bottom;
    target.depth_test = source.depth_test;
    target.depth_write = source.depth_write;
    target.depth_func = static_cast<gfx3d_compare_t>(source.depth_func);
    target.depth_buffer.offset = source.depth_offset;
    target.depth_buffer.pitch = source.depth_pitch;
    target.depth_bits = source.depth_bits;
    target.depth_shift = source.depth_shift;
    target.gouraud = source.gouraud;
    target.specular = source.specular;
    target.textures = source.second_textured ? 2 : source.textured;
    target.perspective = source.perspective;
    target.texture_function = static_cast<gfx3d_tex_func_t>(source.texture_function);
    target.register_combine = source.register_combiner.enabled != 0;
    if (target.register_combine)
        nv10_combiner_decode(&source.register_combiner, &target.register_combiner);
    target.fog = source.fog;
    target.fog_color = source.fog_color;
    target.alpha_test = source.alpha_test;
    target.alpha_func = static_cast<gfx3d_compare_t>(source.alpha_func);
    target.alpha_ref = source.alpha_ref;
    target.blend = source.blend;
    target.blend_src = static_cast<gfx3d_blend_t>(source.blend_src);
    target.blend_dst = static_cast<gfx3d_blend_t>(source.blend_dst);
    target.dither = source.dither;
    if (source.textured && !translate_texture(source.texture, target.texture[0], texture_memory[0]))
        return false;
    if (source.second_textured) {
        if (!source.textured) {
            // The combiner sees zero for a disabled unit. Keep texture 1 in its original slot.
            static uint8_t zero_texel[4];
            static const gfx3d_memory_t zero_texture { zero_texel, sizeof(zero_texel), nullptr, 0 };
            target.texture[0].format = GFX3D_FMT_ARGB8888;
            target.texture[0].memory = &zero_texture;
        }
        return translate_texture(source.second_texture, target.texture[1], texture_memory[1]);
    }
    return true;
}

gfx3d_vertex_t
translate_vertex(const Gfx3D::Vertex& vertex)
{
    const auto& attr = vertex.attr;
    return { vertex.x, vertex.y, { attr.z, attr.r, attr.g, attr.b, attr.a, attr.sr, attr.sg, attr.sb,
                                  attr.fog, { { attr.s, attr.t, attr.w }, { attr.s1, attr.t1, attr.w } } } };
}

class HostRenderer final : public Gfx3D::Renderer
{
public:
    HostRenderer(const Gfx3D::Memory& memory, gfx3d_renderer_t *renderer, gfx3d_guard_t *guard)
        : memory_(memory), renderer_(renderer), guard_(guard)
    {}

    bool available() const { return renderer_ && gfx3d_renderer_backend(renderer_) != GFX3D_BACKEND_SOFTWARE; }

    void drawTriangle(const Gfx3D::State& state, const Gfx3D::Vertex& a, const Gfx3D::Vertex& b,
                      const Gfx3D::Vertex& c, float pixel_center) override
    {
        gfx3d_state_t translated;
        gfx3d_memory_t texture_memory[2];
        if (translate_state(state, translated, texture_memory)) {
            const auto v0 = translate_vertex(a);
            const auto v1 = translate_vertex(b);
            const auto v2 = translate_vertex(c);
            gfx3d_draw(renderer_, &translated, &v0, &v1, &v2, pixel_center);
            const float top = std::min({ a.y, b.y, c.y });
            const float bottom = std::max({ a.y, b.y, c.y });
            gfx3d_guard_drew(guard_, &translated, top > -1e9f ? int(std::floor(top)) - 1 : translated.clip_top,
                             bottom < 1e9f ? int(std::ceil(bottom)) + 1 : translated.clip_bottom);
            return;
        }
        synchronize();
        Gfx3D::DrawTriangle(memory_, state, a, b, c, pixel_center);
        gfx3d_cpu_written(renderer_, 0, memory_.size);
    }

    void synchronize() override
    {
        gfx3d_guard_synchronize(guard_);
        log_draw();
    }

    bool synchronize(uint32_t offset, uint32_t size) override
    {
        gfx3d_guard_cpu_access(guard_, offset, size);
        log_draw();
        return gfx3d_deferred(renderer_);
    }

    void cpuMemoryWritten(uint32_t offset, uint32_t size) override { gfx3d_cpu_written(renderer_, offset, size); }

    bool fill(const Gfx3D::Fill& fill) override
    {
        const gfx3d_fill_t command { { fill.offset, fill.pitch, GFX3D_LAYOUT_ROWS }, fill.bytes,
                                     fill.left, fill.top, fill.right, fill.bottom, fill.value };
        gfx3d_fill(renderer_, &command);
        gfx3d_guard_filled(guard_, &command);
        return true;
    }

    bool deferred() const override { return gfx3d_deferred(renderer_); }

private:
    void log_draw()
    {
        if (!logged_ && gfx3d_transfers(renderer_).draws) {
            pclog("NV15 SDL3 draw: %s\n", gfx3d_backend_name(gfx3d_renderer_backend(renderer_)));
            logged_ = true;
        }
    }

    Gfx3D::Memory memory_;
    gfx3d_renderer_t* renderer_;
    gfx3d_guard_t* guard_;
    bool logged_ = false;
};
} // namespace

std::unique_ptr<Gfx3D::Renderer>
nv15_create_host_renderer(const Gfx3D::Memory& memory, gfx3d_renderer_t *renderer, gfx3d_guard_t *guard)
{
    auto host = std::make_unique<HostRenderer>(memory, renderer, guard);
    if (!host->available())
        return {};
    return host;
}
