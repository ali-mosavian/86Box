/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vid_nv4_render.h"
#include "vid_nv4_sdl3.h"
#include "gfx3d_cpp/gfx3d.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

static void
account_raster_work(const Gfx3D::State& state, unsigned pixels, nv10_raster_work_t& work)
{
    const unsigned color = state.color_write_mask ? Gfx3D::BytesPerPixel(state.color_format) : 0;
    const unsigned depth = state.depth_bits == 16 ? 2 : 4;
    const bool depth_read = state.depth_test || state.stencil.enabled;
    const bool depth_write = state.depth_write || (state.stencil.enabled && state.stencil.write_mask);
    unsigned bytes = color * (1 + state.blend) + depth * (depth_read + depth_write);
    if (state.textured)
        bytes += Gfx3D::BytesPerPixel(state.texture.format);
    if (state.second_textured)
        bytes += Gfx3D::BytesPerPixel(state.second_texture.format);
    work.fragments += pixels;
    work.bytes += uint64_t(pixels) * bytes;
}

struct nv10_raster_batch {
    using Memory = Gfx3D::Memory;
    using State = Gfx3D::State;
    using Vertex = Gfx3D::Vertex;

    ~nv10_raster_batch()
    {
        {
            const std::lock_guard lock(mutex);
            stopping = true;
        }
        ready.notify_all();
        for (auto& worker : workers)
            worker.join();
    }

    bool queue(const Memory& memory, const State& state, const Vertex& first, const Vertex& second, const Vertex& third)
    {
        if (!draws.empty() && !compatible(memory, state))
            flush();
        if (!parallel_safe(state)) {
            flush();
            return false;
        }
        if (draws.empty()) {
            vram = memory;
            color_writes = mapped_range(surface_range(state, false));
            const bool writes_depth = state.depth_write || (state.stencil.enabled && state.stencil.write_mask);
            depth_writes = writes_depth ? mapped_range(surface_range(state, true)) : Range{};
        }
        const float top = std::min({first.y, second.y, third.y});
        const float bottom = std::max({first.y, second.y, third.y});
        draws.push_back({state, {first, second, third}, top, bottom});
        if (draws.size() == 512)
            flush();
        return true;
    }

    void flush()
    {
        if (draws.empty())
            return;
        const State& state = draws.front().state;
        unsigned worker_count = 1;
        if (draws.size() >= 8 && state.clip_bottom - state.clip_top >= 16 && start_workers()) {
            worker_count = workers.size() + 1;
            const int height = state.clip_bottom - state.clip_top;
            const int chunks = worker_count * 2;
            rows_per_chunk = std::max(8, (height + chunks - 1) / chunks);
            next_row.store(state.clip_top, std::memory_order_relaxed);
            {
                const std::lock_guard lock(mutex);
                pending = workers.size();
                ++generation;
            }
            ready.notify_all();
            draw_chunks(0);
            std::unique_lock lock(mutex);
            done.wait(lock, [this] { return pending == 0; });
        } else {
            worker_work[0] = draw_rows(state.clip_top, state.clip_bottom);
        }
        for (unsigned worker = 0; worker < worker_count; ++worker) {
            work.fragments += worker_work[worker].fragments;
            work.bytes += worker_work[worker].bytes;
        }
        draws.clear();
    }

    nv10_raster_work_t take_work()
    {
        const nv10_raster_work_t result = work;
        work = {};
        return result;
    }

    void flush_for_read(uint32_t address, unsigned bytes)
    {
        const Range read{address, uint64_t(address) + bytes};
        if (!draws.empty() && (color_writes.overlaps(read) || depth_writes.overlaps(read)))
            flush();
    }

private:
    struct Draw {
        State state;
        Vertex vertices[3];
        float top, bottom;
    };
    struct Range {
        uint64_t first = 0, end = 0;
        bool overlaps(const Range& other) const
        {
            return first < other.end && other.first < end;
        }
    };

    static Range surface_range(const State& state, bool depth)
    {
        const uint32_t base = depth ? state.depth_offset : state.color_offset;
        const uint32_t pitch = depth ? state.depth_pitch : state.color_pitch;
        const unsigned bytes = depth ? (state.depth_bits == 16 ? 2 : 4) : Gfx3D::BytesPerPixel(state.color_format);
        return {base + uint64_t(state.clip_top) * pitch + state.clip_left * bytes,
                base + uint64_t(state.clip_bottom - 1) * pitch + state.clip_right * bytes};
    }

    Range mapped_range(const Range& logical) const
    {
        if (!vram.address_blocks)
            return logical;
        const uint32_t first = logical.first >> vram.address_shift;
        const uint32_t last = (logical.end - 1) >> vram.address_shift;
        const uint32_t block_bytes = 1u << vram.address_shift;
        Range physical{vram.size, 0};
        for (uint32_t block = first; block <= last; ++block) {
            const uint64_t start = vram.address_blocks[block];
            physical.first = std::min(physical.first, start);
            physical.end = std::max(physical.end, start + block_bytes);
        }
        return physical;
    }

    static bool parallel_safe(const State& state)
    {
        const Range color = surface_range(state, false);
        const bool depth_active = state.depth_test || state.depth_write || state.stencil.enabled;
        const Range depth = surface_range(state, true);
        if (depth_active && color.overlaps(depth))
            return false;
        const auto aliases_target = [&](const Gfx3D::Texture& texture) {
            if (!texture.compact_morton || texture.memory || texture.palette)
                return true;
            const unsigned last = texture.levels - 1;
            const unsigned width = texture.log2_width - std::min(texture.log2_width, last);
            const unsigned height = texture.log2_height - std::min(texture.log2_height, last);
            const Range texels{texture.level_offset[0], uint64_t(texture.level_offset[last]) +
                               (1u << (width + height)) * Gfx3D::BytesPerPixel(texture.format)};
            return color.overlaps(texels) || (depth_active && depth.overlaps(texels));
        };
        return (!state.textured || !aliases_target(state.texture)) &&
               (!state.second_textured || !aliases_target(state.second_texture));
    }

    bool compatible(const Memory& memory, const State& state) const
    {
        const State& first = draws.front().state;
        return vram.base == memory.base && vram.size == memory.size && vram.address_blocks == memory.address_blocks &&
               first.color_offset == state.color_offset && first.color_pitch == state.color_pitch &&
               first.color_format == state.color_format && first.depth_offset == state.depth_offset &&
               first.depth_pitch == state.depth_pitch && first.depth_bits == state.depth_bits &&
               first.depth_shift == state.depth_shift && first.stencil.enabled == state.stencil.enabled &&
               first.stencil.write_mask == state.stencil.write_mask &&
               first.depth_test == state.depth_test && first.depth_write == state.depth_write &&
               first.clip_left == state.clip_left && first.clip_right == state.clip_right &&
               first.clip_top == state.clip_top && first.clip_bottom == state.clip_bottom;
    }

    bool start_workers()
    {
        if (!started) {
            started = true;
            const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, 6u);
            try {
                for (unsigned worker = 1; worker < count; ++worker)
                    workers.emplace_back([this, worker] { run(worker); });
            } catch (const std::system_error&) {
                // Use the workers that could be created, or draw synchronously.
            }
        }
        return !workers.empty();
    }

    void run(unsigned worker)
    {
        unsigned seen = 0;
        std::unique_lock lock(mutex);
        for (;;) {
            ready.wait(lock, [&] { return stopping || generation != seen; });
            if (stopping)
                return;
            seen = generation;
            lock.unlock();
            draw_chunks(worker);
            lock.lock();
            if (--pending == 0)
                done.notify_one();
        }
    }

    void draw_chunks(unsigned worker)
    {
        const int bottom = draws.front().state.clip_bottom;
        nv10_raster_work_t total = {};
        for (int top = next_row.fetch_add(rows_per_chunk, std::memory_order_relaxed); top < bottom;
             top = next_row.fetch_add(rows_per_chunk, std::memory_order_relaxed)) {
            const auto chunk = draw_rows(top, std::min(top + rows_per_chunk, bottom));
            total.fragments += chunk.fragments;
            total.bytes += chunk.bytes;
        }
        worker_work[worker] = total;
    }

    nv10_raster_work_t draw_rows(int top, int bottom)
    {
        nv10_raster_work_t covered = {};
        for (const Draw& job : draws) {
            if (job.top >= bottom || job.bottom <= top)
                continue;
            State state = job.state;
            state.clip_top = top;
            state.clip_bottom = bottom;
            const unsigned pixels = Gfx3D::DrawTriangle(vram, state, job.vertices[0], job.vertices[1], job.vertices[2], 0.5f);
            account_raster_work(state, pixels, covered);
        }
        return covered;
    }

    Memory vram;
    nv10_raster_work_t work = {};
    std::array<nv10_raster_work_t, 6> worker_work;
    Range color_writes, depth_writes;
    std::vector<Draw> draws;
    std::vector<std::thread> workers;
    std::mutex mutex;
    std::condition_variable ready, done;
    std::atomic<int> next_row{0};
    int rows_per_chunk = 0;
    unsigned generation = 0, pending = 0;
    bool started = false, stopping = false;
};

extern "C" nv10_raster_batch_t *
nv10_raster_batch_create(void)
{
    return new (std::nothrow) nv10_raster_batch;
}

extern "C" void
nv10_raster_batch_flush(nv10_raster_batch_t *batch)
{
    if (batch)
        batch->flush();
}

extern "C" nv10_raster_work_t
nv10_raster_batch_take_work(nv10_raster_batch_t *batch)
{
    return batch ? batch->take_work() : nv10_raster_work_t{};
}

extern "C" void
nv10_raster_batch_flush_for_read(nv10_raster_batch_t *batch, uint32_t address, unsigned bytes)
{
    if (batch)
        batch->flush_for_read(address, bytes);
}

extern "C" void
nv10_raster_batch_destroy(nv10_raster_batch_t *batch)
{
    delete batch;
}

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
decode_vertex(const uint32_t *words, bool multitexture)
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
    if (multitexture) {
        vertex.attr.s1 = float_bits(words[8]);
        vertex.attr.t1 = float_bits(words[9]);
    }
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
setup_texture(Texture& texture, const nv4_texture_state_t& state, uint32_t offset, uint32_t limit)
{
    static constexpr PixelFormat formats[] = {
        PixelFormat::Y8, PixelFormat::ARGB1555, PixelFormat::XRGB1555, PixelFormat::ARGB4444,
        PixelFormat::RGB565, PixelFormat::ARGB8888, PixelFormat::XRGB8888
    };
    const unsigned format = (state.format >> 8) & 15;
    if (!format || format > 7)
        return false;
    texture.format = formats[format - 1];
    texture.log2_width = (state.format >> 16) & 15;
    texture.log2_height = (state.format >> 20) & 15;
    if (texture.log2_width > 11 || texture.log2_height > 11)
        return false;
    texture.levels = std::min(std::max(1u, (state.format >> 12) & 15),
                             1 + std::max(texture.log2_width, texture.log2_height));
    texture.wrap_s = texture_wrap((state.format >> 24) & 7);
    texture.wrap_t = texture_wrap((state.format >> 28) & 7);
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
        texture.level_offset[level] = offset + bytes;
        bytes += (1u << (width + height)) * BytesPerPixel(texture.format);
    }
    return bytes <= limit;
}

Compare
compare(unsigned value)
{
    return value >= 1 && value <= 8 ? static_cast<Compare>(value - 1) : Compare::Always;
}

Gfx3D::StencilOp
stencil_op(uint32_t value)
{
    using Gfx3D::StencilOp;
    switch (value) {
        case 0:      return StencilOp::Zero;
        case 0x150a: return StencilOp::Invert;
        case 0x1e01: return StencilOp::Replace;
        case 0x1e02: return StencilOp::Increment;
        case 0x1e03: return StencilOp::Decrement;
        case 0x8507: return StencilOp::IncrementWrap;
        case 0x8508: return StencilOp::DecrementWrap;
        default:     return StencilOp::Keep;
    }
}

BlendFactor
blend_factor(unsigned value)
{
    return value >= 1 && value <= 11 ? static_cast<BlendFactor>(value - 1) : BlendFactor::One;
}
}

extern "C" int
nv4_walk_solid_triangle(const int16_t x[3], const int16_t y[3], const int clip[4],
                        nv4_solid_span_fn span, void *data)
{
    Gfx3D::Vertex vertices[3] = {};
    for (unsigned i = 0; i < 3; i++) {
        vertices[i].x = x[i];
        vertices[i].y = y[i];
    }
    int completed = 1;
    Gfx3D::WalkTriangle(vertices[0], vertices[1], vertices[2], clip[0], clip[1], clip[2], clip[3], 0.0f,
                        [&](int row, int left, int right) {
        if (completed)
            completed = span(data, row, left, right);
    });
    return completed;
}

extern "C" int
nv4_render_triangles(uint8_t *vram, uint32_t size, const uint32_t *tiled_blocks, const nv4_triangle_state_t *state,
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
    draw.textured = target->texture_bytes[0] != 0;
    draw.second_textured = target->texture_bytes[1] != 0;
    if (draw.textured &&
        !setup_texture(draw.texture, state->texture[0], target->texture_offset[0], target->texture_bytes[0]))
        return -1;
    if (draw.second_textured &&
        !setup_texture(draw.second_texture, state->texture[1], target->texture_offset[1], target->texture_bytes[1]))
        return -1;
    if (target->multitexture) {
        if (state->stencil_func & 1)
            return -1;
        draw.texture_combiner = true;
        std::copy_n(state->combine_alpha, 2, draw.combine_alpha);
        std::copy_n(state->combine_color, 2, draw.combine_color);
        draw.combine_constant = state->combine_constant;
        const unsigned channels = (state->control >> 26) & 15;
        if (draw.color_format == PixelFormat::RGB565) {
            draw.color_write_mask = ((channels & 2) ? 0xf800 : 0) |
                                    ((channels & 4) ? 0x07e0 : 0) | ((channels & 8) ? 0x001f : 0);
        } else if (BytesPerPixel(draw.color_format) == 2) {
            draw.color_write_mask = ((channels & 2) ? 0x7c00 : 0) |
                                    ((channels & 4) ? 0x03e0 : 0) | ((channels & 8) ? 0x001f : 0);
        } else {
            draw.color_write_mask = ((channels & 1) ? 0xff000000 : 0) | ((channels & 2) ? 0x00ff0000 : 0) |
                                    ((channels & 4) ? 0x0000ff00 : 0) | ((channels & 8) ? 0x000000ff : 0);
        }
    } else if (draw.textured) {
        static constexpr TextureFunction functions[] = {
            TextureFunction::Decal, TextureFunction::Modulate, TextureFunction::DecalAlpha,
            TextureFunction::ModulateAlpha, TextureFunction::Decal, TextureFunction::Modulate,
            TextureFunction::Replace, TextureFunction::Add
        };
        const unsigned function = state->blend & 15;
        if (!function || function > 8)
            return -1;
        draw.texture_function = functions[function - 1];
        draw.texture.color_key = (state->texture[0].format & 4) != 0;
        draw.texture.key = state->key;
    }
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
        if (target->multitexture && (i0 >= 8 || i1 >= 8 || i2 >= 8))
            return -1;
        const Vertex v0 = decode_vertex(state->vertex[i0], target->multitexture);
        const Vertex v1 = decode_vertex(state->vertex[i1], target->multitexture);
        const Vertex v2 = decode_vertex(state->vertex[i2], target->multitexture);
        const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (!std::isfinite(area) || (cull == 2 && area > 0.0f) || (cull == 3 && area < 0.0f))
            continue;
        covered += DrawTriangle({vram, size, tiled_blocks, NV10_TILE_BLOCK_SHIFT}, draw, v0, v1, v2, pixel_center);
    }
    return covered;
}

namespace
{
bool
setup_celsius_texture(Texture& out, const nv10_celsius_texture_t& texture, uint32_t offset, uint32_t limit,
                      uint32_t& extent)
{
    const unsigned format = (texture.format >> 7) & 31;
    const bool rectangular = format >= 0x10;
    switch (format) {
        case 0:
        case 1:
        case 0x13: out.format = PixelFormat::Y8; break;
        case 2:
        case 0x10: out.format = PixelFormat::ARGB1555; break;
        case 3: out.format = PixelFormat::XRGB1555; break;
        case 4: out.format = PixelFormat::ARGB4444; break;
        case 5:
        case 0x11: out.format = PixelFormat::RGB565; break;
        case 6:
        case 0x12: out.format = PixelFormat::ARGB8888; break;
        case 7: out.format = PixelFormat::XRGB8888; break;
        default: return false;
    }
    out.log2_width = (texture.format >> 16) & 15;
    out.log2_height = (texture.format >> 20) & 15;
    if (out.log2_width > 11 || out.log2_height > 11)
        return false;
    out.wrap_s = texture_wrap((texture.format >> 24) & 7);
    out.wrap_t = texture_wrap((texture.format >> 28) & 7);
    const unsigned minify = (texture.filter >> 24) & 15;
    out.min_filter = minify == 2 || minify == 4 || minify == 6 ? Filter::Linear : Filter::Nearest;
    out.mag_filter = ((texture.filter >> 28) & 15) == 2 ? Filter::Linear : Filter::Nearest;
    out.mip_filter = minify >= 5 ? MipFilter::Linear : minify >= 3 ? MipFilter::Nearest : MipFilter::None;
    out.lod_bias = static_cast<int8_t>(texture.filter >> 8) / 16.0f;
    const unsigned bytes = BytesPerPixel(out.format);
    if (rectangular) {
        const unsigned pitch = texture.control_b >> 16;
        out.clamp_width = texture.size >> 16;
        out.clamp_height = texture.size & 0xffff;
        out.log2_width = out.log2_height = 0;
        while ((1u << out.log2_width) < out.clamp_width)
            out.log2_width++;
        while ((1u << out.log2_height) < out.clamp_height)
            out.log2_height++;
        out.level_pitch[0] = pitch / bytes;
        out.level_offset[0] = offset;
        if (!out.clamp_width || !out.clamp_height || pitch % bytes || out.level_pitch[0] < out.clamp_width)
            return false;
        const uint64_t length = uint64_t(out.clamp_height - 1) * pitch + out.clamp_width * bytes;
        if (length > limit)
            return false;
        extent = length;
        return true;
    }
    out.morton_order = out.compact_morton = true;
    // TEX_FORMAT bits 15:12 hold the level count; MAX_LOD in TEX_ENABLE bounds it.
    out.levels = std::min({std::max(1u, (texture.format >> 12) & 15), 1 + std::max(out.log2_width, out.log2_height),
                           1 + ((texture.control_a >> 14) & 15)});
    uint32_t used = 0;
    for (unsigned level = 0; level < out.levels; level++) {
        const unsigned width = out.log2_width - std::min(out.log2_width, level);
        const unsigned height = out.log2_height - std::min(out.log2_height, level);
        out.level_offset[level] = offset + used;
        used += (1u << (width + height)) * bytes;
    }
    extent = used;
    return extent <= limit;
}

BlendFactor
celsius_blend_factor(unsigned value)
{
    if (value <= 1)
        return value ? BlendFactor::One : BlendFactor::Zero;
    static constexpr BlendFactor factors[] = {
        BlendFactor::SrcColor, BlendFactor::InvSrcColor, BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha,
        BlendFactor::DstAlpha, BlendFactor::InvDstAlpha, BlendFactor::DstColor, BlendFactor::InvDstColor,
        BlendFactor::SrcAlphaSaturate,
    };
    return value >= 2 && value <= 10 ? factors[value - 2] : BlendFactor::One;
}

std::array<float, 4>
celsius_transform_position(const uint32_t* matrix, const std::array<float, 4>& position)
{
    std::array<float, 4> result = {};
    for (unsigned row = 0; row < result.size(); row++)
        for (unsigned col = 0; col < position.size(); col++)
            result[row] += position[col] * float_bits(matrix[row * 4 + col]);
    return result;
}

float
celsius_fog_factor(const nv10_celsius_raster_t& state, const nv10_celsius_vertex_t& vertex,
                   const std::array<float, 4>& position)
{
    if (!state.fog_enable)
        return 1.0f;
    float distance = float_bits(vertex.fog);
    if (state.fog_source && !(state.tl_mode & 1)) {
        const auto eye = celsius_transform_position(state.modelview[0], position);
        if (state.fog_source == 1) {
            distance = std::sqrt(eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2]);
        } else {
            float projection = 0.0f;
            for (unsigned component = 0; component < eye.size(); component++)
                projection += eye[component] * float_bits(state.fog_plane[component]);
            distance = projection / eye[3];
            if (state.fog_source == 3)
                distance = std::abs(distance);
        }
    }
    // Exponential W fog on pretransformed vertices uses the LT distance
    // coefficient and the reciprocal of the incoming RHW.
    const bool exponential_w_fog = (state.tl_mode & 1) && state.fog_source == 2 &&
                                   (state.fog_mode & ~3u) == 0x0800;
    const float bias = exponential_w_fog ? 1.5f : float_bits(state.fog_coeff[0]);
    const float scaled = exponential_w_fog ? float_bits(state.fog_coeff[0]) / position[3] :
                                           distance * float_bits(state.fog_coeff[1]);
    float factor;
    switch (state.fog_mode) {
        case 0x2601:
            factor = (bias - 1.0f) + scaled;
            break;
        case 0x0800:
        case 0x0802:
            factor = (bias - 1.5f) + std::exp2(16.0f * scaled);
            break;
        case 0x0801:
        case 0x0803:
            factor = (bias - 1.5f) + std::exp2(-32.0f * scaled * scaled);
            break;
        default:
            return 1.0f;
    }
    if (state.fog_mode == 0x0802 || state.fog_mode == 0x0803)
        factor = std::abs(factor);
    if (std::isfinite(factor))
        return factor;
    return factor < 0.0f ? 0.0f : 1.0f;
}

bool
celsius_vertex_color(const nv10_celsius_raster_t& state, const nv10_celsius_vertex_t& vertex, Attributes& attributes)
{
    float input[4];
    for (unsigned component = 0; component < 4; component++)
        input[component] = ((vertex.color >> (component * 8)) & 255) / 255.0f;
    if (!state.lighting || (state.tl_mode & 1)) {
        attributes.r = input[0] * 255.0f;
        attributes.g = input[1] * 255.0f;
        attributes.b = input[2] * 255.0f;
        attributes.a = input[3] * 255.0f;
        return true;
    }

    float normal[3] = {};
    for (unsigned row = 0; row < 3; row++) {
        for (unsigned col = 0; col < 3; col++)
            normal[row] += float_bits(state.inverse_modelview[0][row * 4 + col]) * float_bits(vertex.normal[col]);
    }
    if (state.normalize) {
        const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (length > 0 && std::isfinite(length)) {
            for (float& component : normal)
                component /= length;
        }
    }
    float rgb[3];
    for (unsigned component = 0; component < 3; component++) {
        rgb[component] = float_bits(state.scene_ambient[component]);
        if (state.color_material & 2)
            rgb[component] = rgb[component] * input[component] + float_bits(state.material_factor[component]);
        else if (state.color_material & 1)
            rgb[component] += input[component];
    }

    float eye[3] = {};
    if (state.lights & 0xaaaau) {
        std::array<float, 4> input_position;
        for (unsigned c = 0; c < input_position.size(); c++)
            input_position[c] = float_bits(vertex.position[c]);
        const auto position = celsius_transform_position(state.modelview[0], input_position);
        if (position[3] != 0)
            for (unsigned c = 0; c < 3; c++)
                eye[c] = position[c] / position[3];
    }
    for (unsigned index = 0; index < 8; index++) {
        const unsigned mode = (state.lights >> (index * 2)) & 3;
        if (!mode)
            continue;
        if (mode == 3)
            return false;
        const nv10_celsius_light_t& light = state.light[index];
        float direction[3];
        float attenuation = 1.0f;
        for (unsigned c = 0; c < 3; c++)
            direction[c] = float_bits(light.direction[c]);
        if (mode == 2) {
            float distance_squared = 0;
            for (unsigned c = 0; c < 3; c++) {
                direction[c] = float_bits(light.position[c]) - eye[c];
                distance_squared += direction[c] * direction[c];
            }
            const float distance = std::sqrt(distance_squared);
            if (!std::isfinite(distance) ||
                distance * float_bits(state.light_range_scale) + float_bits(light.local_range) < 0.0f)
                continue;
            if (distance > 0)
                for (float& component : direction)
                    component /= distance;
            attenuation = float_bits(light.half_vector[0]) + float_bits(light.half_vector[1]) * distance +
                          float_bits(light.half_vector[2]) * distance_squared;
            if (!(state.light_model & 4))
                attenuation = attenuation != 0.0f ? 1.0f / attenuation : 0.0f;
        }
        float diffuse = 0;
        for (unsigned c = 0; c < 3; c++)
            diffuse += normal[c] * direction[c];
        diffuse = std::max(0.0f, diffuse);
        for (unsigned c = 0; c < 3; c++) {
            const float ambient = float_bits(light.ambient[c]);
            const float reflection = diffuse * float_bits(light.diffuse[c]);
            rgb[c] += attenuation * ((state.color_material & 2 ? ambient * input[c] : ambient) +
                                     (state.color_material & 4 ? reflection * input[c] : reflection));
        }
    }

    for (float& component : rgb)
        component = std::isfinite(component) ? std::clamp(component, 0.0f, 1.0f) : 0;
    attributes.r = rgb[0] * 255.0f;
    attributes.g = rgb[1] * 255.0f;
    attributes.b = rgb[2] * 255.0f;
    const float alpha = state.color_material & 4 ? input[3] : float_bits(state.material_factor[3]);
    attributes.a = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) * 255.0f : 0;
    return true;
}

struct CelsiusVertex {
    std::array<float, 4> position;
    Attributes attr;
};

CelsiusVertex
interpolate_celsius_vertex(const CelsiusVertex& first, const CelsiusVertex& second, float amount)
{
    CelsiusVertex result;
    const auto interpolate = [amount](float a, float b) { return a + (b - a) * amount; };
    for (unsigned i = 0; i < result.position.size(); i++)
        result.position[i] = interpolate(first.position[i], second.position[i]);
    static constexpr float Attributes::* varyings[] = {
        &Attributes::r, &Attributes::g, &Attributes::b, &Attributes::a,
        &Attributes::sr, &Attributes::sg, &Attributes::sb, &Attributes::fog,
        &Attributes::s, &Attributes::t, &Attributes::s1, &Attributes::t1,
    };
    for (auto varying : varyings)
        result.attr.*varying = interpolate(first.attr.*varying, second.attr.*varying);
    return result;
}

struct CelsiusClip {
    float limits[4];

    float distance(const CelsiusVertex& vertex, unsigned plane) const
    {
        const float extent = vertex.position[plane / 2] + limits[plane] * vertex.position[3];
        return plane & 1 ? -extent : extent;
    }
};

unsigned
celsius_clip_triangle(const CelsiusClip& clip, const CelsiusVertex input[3], CelsiusVertex output[7])
{
    // Clip in homogeneous coordinates before dividing by W. The four target
    // planes bound the visible part even when an input vertex is behind the eye.
    CelsiusVertex scratch[7];
    std::copy_n(input, 3, scratch);
    CelsiusVertex* source = scratch;
    CelsiusVertex* dest = output;
    unsigned count = 3;
    for (unsigned plane = 0; plane < 4 && count; plane++) {
        unsigned next_count = 0;
        const CelsiusVertex* previous = &source[count - 1];
        float previous_distance = clip.distance(*previous, plane);
        for (unsigned i = 0; i < count; i++) {
            const CelsiusVertex& current = source[i];
            const float current_distance = clip.distance(current, plane);
            if ((previous_distance < 0 && current_distance > 0) ||
                (previous_distance > 0 && current_distance < 0)) {
                dest[next_count++] = interpolate_celsius_vertex(*previous, current,
                                                               previous_distance / (previous_distance - current_distance));
            }
            if (current_distance >= 0)
                dest[next_count++] = current;
            previous = &current;
            previous_distance = current_distance;
        }
        count = next_count;
        std::swap(source, dest);
    }
    unsigned visible = 0;
    for (unsigned i = 0; i < count; i++) {
        if (source[i].position[3] > 0)
            output[visible++] = source[i];
    }
    return visible;
}

bool
celsius_clip_line(const CelsiusClip& clip, CelsiusVertex input[2])
{
    float start = 0.0f, end = 1.0f;
    for (unsigned plane = 0; plane < 4; plane++) {
        const float first = clip.distance(input[0], plane);
        const float second = clip.distance(input[1], plane);
        if (first < 0 && second < 0)
            return false;
        if (first < 0)
            start = std::max(start, first / (first - second));
        else if (second < 0)
            end = std::min(end, first / (first - second));
    }
    if (start >= end)
        return false;
    const CelsiusVertex original_start = input[0];
    if (start > 0)
        input[0] = interpolate_celsius_vertex(original_start, input[1], start);
    if (end < 1)
        input[1] = interpolate_celsius_vertex(original_start, input[1], end);
    return input[0].position[3] > 0 && input[1].position[3] > 0;
}

bool
celsius_vertex_is_finite(const Vertex& vertex)
{
    return std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.attr.z) &&
           std::isfinite(vertex.attr.w);
}

} // namespace

struct nv10_raster_gpu {
    std::unique_ptr<Gfx3D::Renderer> renderer;
    Gfx3D::Memory memory;
    std::vector<uint32_t> inverse_blocks;
    gfx3d_renderer_t *host = nullptr; // the host GPU renderer drawn through, or the C++ OpenGL renderer
    gfx3d_guard_t *guard = nullptr;
    bool unavailable = false;

    Gfx3D::Renderer* get(const Gfx3D::Memory& next)
    {
        if (unavailable)
            return nullptr;
        if (renderer && memory.address_blocks != next.address_blocks)
            nv10_raster_gpu_reset(this);
        if (!renderer) {
            memory = next;
            renderer = host ? nv15_create_host_renderer(memory, host, guard)
                            : Gfx3D::CreateRenderer(memory, Gfx3D::Backend::OpenGL);
            if (!renderer || (!host && renderer->backend() != Gfx3D::Backend::OpenGL)) {
                renderer.reset();
                unavailable = true;
            } else if (memory.address_blocks) {
                const unsigned blocks = memory.size >> memory.address_shift;
                inverse_blocks.resize(blocks);
                for (unsigned block = 0; block < blocks; ++block)
                    inverse_blocks[memory.address_blocks[block] >> memory.address_shift] = block << memory.address_shift;
            }
        }
        return renderer.get();
    }
};

extern "C" nv10_raster_gpu_t *
nv10_raster_gpu_create(gfx3d_renderer_t *host, gfx3d_guard_t *guard)
{
    auto* gpu = new (std::nothrow) nv10_raster_gpu;
    if (gpu) {
        gpu->host = host;
        gpu->guard = guard;
    }
    return gpu;
}

extern "C" void
nv10_raster_gpu_memory_changed(nv10_raster_gpu_t *gpu, uint32_t size)
{
    nv10_raster_gpu_written(gpu, 0, size);
}

extern "C" void
nv10_raster_gpu_flush(nv10_raster_gpu_t *gpu)
{
    if (gpu && gpu->renderer)
        gpu->renderer->synchronize();
}

extern "C" int
nv10_raster_gpu_fill(nv10_raster_gpu_t *gpu, uint32_t offset, unsigned pitch, unsigned bytes,
                     int left, int top, int right, int bottom, uint32_t value)
{
    if (!gpu || !gpu->renderer)
        return 0;
    Gfx3D::Fill fill;
    fill.offset = offset;
    fill.pitch = pitch;
    fill.bytes = bytes;
    fill.left = left;
    fill.top = top;
    fill.right = right;
    fill.bottom = bottom;
    fill.value = value;
    return gpu->renderer->fill(fill);
}

extern "C" void
nv10_raster_gpu_synchronize(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    if (gpu && gpu->renderer)
        gpu->renderer->synchronize(address, size);
}

extern "C" int
nv10_raster_gpu_copy(nv10_raster_gpu_t *gpu, uint32_t source, uint32_t destination,
                    unsigned source_pitch, unsigned destination_pitch, int width, int height)
{
    return gpu && gpu->renderer &&
           gpu->renderer->copySurface({ source, destination, source_pitch, destination_pitch, 2, width, height });
}

extern "C" void
nv10_raster_gpu_written(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    if (gpu && gpu->renderer)
        gpu->renderer->cpuMemoryWritten(address, size);
}

extern "C" void
nv10_raster_gpu_flush_read(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size)
{
    if (!gpu || !gpu->renderer || !gpu->renderer->deferred())
        return;
    if (!gpu->memory.address_blocks) {
        gpu->renderer->synchronize(address, size);
        return;
    }
    const uint32_t block_size = 1u << gpu->memory.address_shift;
    const uint32_t block_mask = block_size - 1;
    const uint32_t end = std::min<uint64_t>(uint64_t(address) + size, gpu->memory.size);
    while (address < end) {
        const uint32_t offset = address & block_mask;
        const uint32_t count = std::min(end - address, block_size - offset);
        const uint32_t logical = gpu->inverse_blocks[address >> gpu->memory.address_shift] | offset;
        if (!gpu->renderer->synchronize(logical, count))
            break;
        address += count;
    }
}

extern "C" void
nv10_raster_gpu_reset(nv10_raster_gpu_t *gpu)
{
    nv10_raster_gpu_flush(gpu);
    if (gpu)
        gpu->renderer.reset();
}

extern "C" void
nv10_raster_gpu_destroy(nv10_raster_gpu_t *gpu)
{
    nv10_raster_gpu_flush(gpu);
    delete gpu;
}

namespace
{
unsigned
draw_celsius_triangle(const Memory& memory, const State& draw, const nv10_celsius_raster_t* state,
                      const Vertex& first, const Vertex& second, const Vertex& third, nv10_raster_batch_t *batch,
                      nv10_raster_gpu_t *gpu, nv10_raster_work_t *work)
{
    if (!celsius_vertex_is_finite(first) || !celsius_vertex_is_finite(second) || !celsius_vertex_is_finite(third))
        return 0;
    if (state && state->cull_enable) {
        const float area = (second.x - first.x) * (third.y - first.y) -
                           (second.y - first.y) * (third.x - first.x);
        const bool front = (area < 0) == (state->front_face == 0x0901);
        if (state->cull_face == 0x0408 || (front ? state->cull_face == 0x0404 : state->cull_face == 0x0405))
            return 0;
    }
    if (gpu) {
        if (Gfx3D::Renderer *renderer = gpu->get(memory)) {
            renderer->drawTriangle(draw, first, second, third, 0.5f);
            if (work) {
                unsigned covered = 0;
                Gfx3D::WalkTriangle(first, second, third, draw.clip_left, draw.clip_top,
                                    draw.clip_right, draw.clip_bottom, 0.5f,
                                    [&](int, int left, int right) {
                                        covered += right - left;
                                    });
                account_raster_work(draw, covered, *work);
            }
            return 1;
        }
    }
    if (batch && batch->queue(memory, draw, first, second, third))
        return 1;
    const unsigned pixels = DrawTriangle(memory, draw, first, second, third, 0.5f);
    if (work)
        account_raster_work(draw, pixels, *work);
    return pixels;
}
} // namespace

extern "C" int
nv10_render_primitive(uint8_t *vram, uint32_t size, const uint32_t *tiled_blocks, const nv10_celsius_raster_t *state,
                      const nv4_triangle_target_t *target, const nv10_celsius_vertex_t *vertices, unsigned count,
                      nv10_raster_batch_t *batch, nv10_raster_gpu_t *gpu, nv10_raster_work_t *work)
{
    Gfx3D::State draw;
    switch (target->color_format) {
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
    draw.depth_test = state->depth_enable;
    draw.depth_write = draw.depth_test && state->depth_write;
    draw.depth_func = compare((state->depth_func & 7) + 1);
    draw.depth_bits = target->depth_bits;
    draw.depth_shift = draw.depth_bits == 24 ? 8 : 0;
    if (draw.depth_bits == 24 && (state->raster_enables & NV10_CELSIUS_STENCIL_ENABLE)) {
        draw.stencil.enabled = true;
        draw.stencil.write_mask = state->stencil[0];
        draw.stencil.func = compare((state->stencil[1] & 7) + 1);
        draw.stencil.ref = state->stencil[2];
        draw.stencil.read_mask = state->stencil[3];
        draw.stencil.fail = stencil_op(state->stencil[4]);
        draw.stencil.depth_fail = stencil_op(state->stencil[5]);
        draw.stencil.pass = stencil_op(state->stencil[6]);
    }
    draw.alpha_test = state->alpha_enable;
    draw.alpha_func = compare((state->alpha_func & 7) + 1);
    draw.alpha_ref = state->alpha_ref;
    draw.blend = (state->blend & NV10_CELSIUS_BLEND_ENABLE) != 0;
    if (draw.blend && (state->blend & 7) != NV10_CELSIUS_BLEND_ADD)
        return -1;
    draw.blend_src = celsius_blend_factor((state->blend >> 4) & 15);
    draw.blend_dst = celsius_blend_factor((state->blend >> 8) & 15);
    draw.dither = state->dither;
    draw.specular = state->specular;
    draw.textured = target->texture_bytes[0] != 0;
    draw.second_textured = target->texture_bytes[1] != 0;
    Texture* textures[] = {&draw.texture, &draw.second_texture};
    std::unique_ptr<uint8_t[]> storage[2];
    Memory dma_memory[2];
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!target->texture_bytes[unit])
            continue;
        const bool dma = target->texture_dma[unit] != 0;
        uint32_t extent = 0;
        if (!setup_celsius_texture(*textures[unit], state->texture[unit], dma ? 0 : target->texture_offset[unit],
                                   target->texture_bytes[unit], extent))
            return -1;
        if (dma) {
            storage[unit].reset(new (std::nothrow) uint8_t[extent]);
            if (!storage[unit] || !target->texture_dma_read(target->texture_device, target->texture_dma[unit],
                                                           target->texture_offset[unit], storage[unit].get(), extent))
                return -1;
            dma_memory[unit] = {storage[unit].get(), extent};
            textures[unit]->memory = &dma_memory[unit];
        }
    }
    draw.fog_color = ((state->fog_color & 255) << 16) | (state->fog_color & 0xff00) | ((state->fog_color >> 16) & 255);
    draw.fog = state->fog_enable && !state->combiner.enabled;
    if (state->combiner.enabled) {
        draw.register_combiner = state->combiner;
        draw.specular = false;
    }
    if (draw.color_format == PixelFormat::RGB565) {
        draw.color_write_mask = ((state->color_mask & 0x10000) ? 0xf800 : 0) |
                                ((state->color_mask & 0x100) ? 0x07e0 : 0) |
                                ((state->color_mask & 1) ? 0x001f : 0);
    } else {
        draw.color_write_mask = ((state->color_mask & 0x1000000) ? 0xff000000 : 0) |
                                ((state->color_mask & 0x10000) ? 0x00ff0000 : 0) |
                                ((state->color_mask & 0x100) ? 0x0000ff00 : 0) |
                                ((state->color_mask & 1) ? 0x000000ff : 0);
    }

    const bool transform = !(state->tl_mode & 1);
    const float viewport[] = {
        float_bits(state->viewport_translate[0]), float_bits(state->viewport_translate[1]),
        float_bits(state->viewport_translate[2]),
    };
    CelsiusVertex input[3];
    unsigned visible = 0;
    for (unsigned i = 0; i < count; i++) {
        const nv10_celsius_vertex_t& vertex = vertices[i];
        CelsiusVertex& result = input[i];
        std::array<float, 4> position;
        for (unsigned component = 0; component < 4; component++)
            position[component] = float_bits(vertex.position[component]);
        result.attr.fog = celsius_fog_factor(*state, vertex, position);
        if (transform)
            position = celsius_transform_position(state->projection, position);
        if (!std::all_of(position.begin(), position.end(), [](float component) { return std::isfinite(component); }))
            return 0;
        visible += !transform || position[3] > 0;
        result.position = position;

        for (unsigned unit = 0; unit < 2; unit++) {
            float coord[4];
            for (unsigned c = 0; c < 4; c++)
                coord[c] = float_bits(vertex.texture[unit][c]);
            if (state->texture_matrix_enable[unit]) {
                float mapped[4] = {};
                for (unsigned row = 0; row < 4; row++) {
                    for (unsigned col = 0; col < 4; col++)
                        mapped[row] += coord[col] * float_bits(state->texture_matrix[unit][row * 4 + col]);
                }
                std::copy_n(mapped, 4, coord);
            }
            if (coord[3] != 0 && coord[3] != 1.0f) {
                coord[0] /= coord[3];
                coord[1] /= coord[3];
            }
            const Texture& texture = unit ? draw.second_texture : draw.texture;
            if (!texture.morton_order && texture.clamp_width && texture.clamp_height) {
                coord[0] /= 1u << texture.log2_width;
                coord[1] /= 1u << texture.log2_height;
            }
            float& s = unit ? result.attr.s1 : result.attr.s;
            float& t = unit ? result.attr.t1 : result.attr.t;
            s = std::isfinite(coord[0]) ? coord[0] : 0;
            t = std::isfinite(coord[1]) ? coord[1] : 0;
        }
        const nv10_celsius_vertex_t& lit = state->shade_model == 0x1d00 ?
                                           vertices[state->provoking_vertex ? 0 : count - 1] : vertex;
        if (!celsius_vertex_color(*state, lit, result.attr))
            return -1;
        result.attr.sr = lit.secondary & 255;
        result.attr.sg = (lit.secondary >> 8) & 255;
        result.attr.sb = (lit.secondary >> 16) & 255;
    }

    if (!visible)
        return 0;
    const float depth_max = draw.depth_bits == 16 ? 65535.0f : 16777215.0f;
    const auto window_vertex = [transform, &viewport, state, depth_max](const CelsiusVertex& vertex) {
        const auto& position = vertex.position;
        Vertex out {position[0], position[1], vertex.attr};
        float z = position[2];
        out.attr.w = position[3];
        if (transform) {
            out.attr.w = 1.0f / position[3];
            // Celsius uses a screen origin biased by 2048 on both axes.
            out.x = position[0] * out.attr.w + viewport[0] + 2048.0f;
            out.y = position[1] * out.attr.w + viewport[1] + 2048.0f;
            z = position[2] * out.attr.w + viewport[2];
        }
        // Direct3D passthrough vertices already carry normalized depth.
        out.attr.z = transform ? z / depth_max : z;
        return out;
    };
    const Memory memory {vram, size, tiled_blocks, NV10_TILE_BLOCK_SHIFT};
    if (count == 1) {
        const Vertex point = window_vertex(input[0]);
        const float half = std::max(1.0f, state->point_size / 8.0f) * 0.5f;
        const Vertex top_left {point.x - half, point.y - half, point.attr};
        const Vertex top_right {point.x + half, point.y - half, point.attr};
        const Vertex bottom_left {point.x - half, point.y + half, point.attr};
        const Vertex bottom_right {point.x + half, point.y + half, point.attr};
        const unsigned pixels = draw_celsius_triangle(memory, draw, nullptr, top_left, top_right, bottom_left,
                                                      batch, gpu, work);
        return pixels + draw_celsius_triangle(memory, draw, nullptr, top_right, bottom_right, bottom_left,
                                             batch, gpu, work);
    }
    const CelsiusClip clip {{
        viewport[0] + 2048.0f - draw.clip_left, viewport[0] + 2048.0f - draw.clip_right,
        viewport[1] + 2048.0f - draw.clip_top, viewport[1] + 2048.0f - draw.clip_bottom,
    }};
    if (count == 2) {
        nv10_raster_batch_flush(batch);
        nv10_raster_gpu_flush(gpu);
        if (visible != count && !celsius_clip_line(clip, input))
            return 0;
        const Vertex first = window_vertex(input[0]);
        const Vertex second = window_vertex(input[1]);
        if (!celsius_vertex_is_finite(first) || !celsius_vertex_is_finite(second))
            return 0;
        const unsigned pixels = DrawLine(memory, draw, first, second, std::max(1.0f, state->line_width / 8.0f));
        nv10_raster_gpu_memory_changed(gpu, size);
        if (work)
            account_raster_work(draw, pixels, *work);
        return pixels;
    }
    if (visible == 3) {
        return draw_celsius_triangle(memory, draw, state, window_vertex(input[0]),
                                     window_vertex(input[1]), window_vertex(input[2]), batch, gpu, work);
    }
    CelsiusVertex clipped[7];
    const unsigned clipped_count = celsius_clip_triangle(clip, input, clipped);
    if (clipped_count < 3)
        return 0;
    const Vertex root = window_vertex(clipped[0]);
    Vertex previous = window_vertex(clipped[1]);
    unsigned pixels = 0;
    for (unsigned i = 2; i < clipped_count; i++) {
        const Vertex current = window_vertex(clipped[i]);
        pixels += draw_celsius_triangle(memory, draw, state, root, previous, current, batch, gpu, work);
        previous = current;
    }
    return pixels;
}
