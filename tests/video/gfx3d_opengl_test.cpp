/* Regressions for the Gfx3D OpenGL renderer. A 2D fill could not reach the GPU copies, so every fill read back and
   uploaded whole surfaces; and every batch attached its draw target anew, which started a GPU render pass per
   batch. Together they ran NFS3's menu at half speed. A fill of one of two copies then cleared the other's
   coordinates, so NFS3's sky blended over old frames into a white band. A texture clamped short of its map (the
   Mach64 scaler) reused texels decoded for another clamp. Skipped without an OpenGL context. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <memory>
#include <vector>

#include "../../src/video/gfx3d_cpp/gfx3d_cpp_internal.h"

using namespace Gfx3D;

namespace {

const int      kWidth = 64, kHeight = 64;
const uint32_t kPitch = kWidth * 4;

struct Canvas {
    std::vector<uint8_t> vram = std::vector<uint8_t>(1 << 20, 0);
    Memory               mem  = { vram.data(), (uint32_t) vram.size() };
};

/* An ARGB8888 target, drawn flat. */
State
Target(uint32_t offset = 0)
{
    State st;
    st.color_offset = offset;
    st.color_format = PixelFormat::ARGB8888;
    st.color_pitch  = kPitch;
    st.clip_right   = kWidth;
    st.clip_bottom  = kHeight;
    st.gouraud      = false;
    return st;
}

Vertex
At(float x, float y, uint8_t red)
{
    Vertex v;
    v.x      = x;
    v.y      = y;
    v.attr.r = red;
    v.attr.a = 255;
    return v;
}

/* Covers the whole target on the GPU and in the software copy. */
void
DrawBoth(Renderer &gpu, Canvas &cpu, const State &st, uint8_t red, float z = 0.0f)
{
    Vertex a = At(0, 0, red), b = At(kWidth, 0, red), c = At(0, kHeight, red), d = At(kWidth, kHeight, red);
    a.attr.z = b.attr.z = c.attr.z = d.attr.z = z;
    gpu.drawTriangle(st, a, b, c, 0.5f);
    gpu.drawTriangle(st, b, d, c, 0.5f);
    DrawTriangle(cpu.mem, st, a, b, c);
    DrawTriangle(cpu.mem, st, b, d, c);
}

Fill
Square(uint32_t offset, uint32_t value)
{
    Fill f;
    f.offset = offset;
    f.pitch  = kPitch;
    f.bytes  = 4;
    f.left   = 8;
    f.top    = 8;
    f.right  = 24;
    f.bottom = 24;
    f.value  = value;
    return f;
}

std::unique_ptr<Renderer>
OpenGL(Canvas &c)
{
    std::unique_ptr<Renderer> r = CreateRenderer(c.mem, Backend::OpenGL);
    return r->backend() == Backend::OpenGL ? std::move(r) : nullptr;
}

void
test_fill_over_drawing_reads_nothing_back(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    DrawBoth(gpu, cpu, Target(), 200);
    const Fill      f      = Square(0, 0xFF00FF00u);
    const Transfers before = gpu.transfers();
    assert(gpu.fill(f));
    FillMemory(cpu.mem, f);
    assert(gpu.transfers().read_back == before.read_back);
    assert(gpu.transfers().uploaded == before.uploaded);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_fill_of_memory_no_copy_holds(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    DrawBoth(gpu, cpu, Target(), 90);
    const Fill      f      = Square(kHeight * kPitch, 0x12345678u); /* below the drawn target */
    const Transfers before = gpu.transfers();
    assert(gpu.fill(f));
    FillMemory(cpu.mem, f);
    assert(gpu.transfers().read_back == before.read_back);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_range_sync_retains_unrelated_depth(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State st = Target();
    st.depth_write = true;
    st.depth_bits = 16;
    st.depth_offset = 0x20000;
    st.depth_pitch = kWidth * 2;
    DrawBoth(gpu, cpu, st, 90, 0.5f);

    const Transfers before = gpu.transfers();
    assert(gpu.synchronize(0x30000, 4096));
    assert(gpu.transfers().read_back == before.read_back);
    assert(gpu.synchronize(0, kHeight * kPitch));
    assert(gpu.transfers().read_back - before.read_back == kHeight * kPitch);
    assert(memcmp(gl.vram.data(), cpu.vram.data(), kHeight * kPitch) == 0);
    assert(gl.vram[st.depth_offset + 1] == 0);

    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_full_depth_stencil_fill_avoids_readback(Renderer &gpu, Canvas &gl)
{
    constexpr uint32_t value = 0xabffffff;
    Canvas cpu;
    State st = Target();
    st.clip_right = st.clip_bottom = 1;
    st.depth_write = true;
    st.depth_bits = 24;
    st.depth_offset = 0x20000;
    st.depth_pitch = kPitch;
    DrawBoth(gpu, cpu, st, 90, 0.5f);

    const Fill fill{ st.depth_offset, st.depth_pitch, 4, 0, 0, 1, 1, value };
    const Transfers before = gpu.transfers();
    assert(gpu.fill(fill));
    FillMemory(cpu.mem, fill);
    assert(gpu.synchronize(st.depth_offset, 4));
    assert(gpu.transfers().read_back == before.read_back);
    assert(ReadMem(gl.mem, st.depth_offset, 4) == value);

    st.depth_test = true;
    st.depth_func = Compare::Less;
    DrawBoth(gpu, cpu, st, 150, 0.75f);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_sync_ignores_pitch_padding(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State st = Target();
    st.clip_right = 1;
    st.clip_bottom = 2;
    DrawBoth(gpu, cpu, st, 90);

    const Transfers before = gpu.transfers();
    assert(gpu.synchronize(4, kPitch - 4));
    assert(gpu.transfers().read_back == before.read_back);
    gpu.synchronize(kPitch, 4);
    assert(gpu.transfers().read_back - before.read_back == 8);
    assert(gl.vram == cpu.vram);
}

void
test_copy_rounds_blended_rgb565_before_the_next_draw(Renderer &gpu, Canvas &gl)
{
    constexpr uint32_t destination = 0x10000;
    Canvas cpu;
    State st = Target();
    st.color_format = PixelFormat::RGB565;
    st.color_pitch = kWidth * 2;
    st.clip_right = st.clip_bottom = 1;
    st.blend = true;
    DrawBoth(gpu, cpu, st, 164);
    WriteMem(gl.mem, destination + 2, 2, 0x07e0, 0xffff);

    const Transfers before = gpu.transfers();
    assert(gpu.copySurface({ 0, destination, st.color_pitch, st.color_pitch, 2, 1, 1 }));
    assert(gpu.transfers().read_back == before.read_back);
    assert(gpu.synchronize(destination, 2));
    assert(ReadMem(gl.mem, destination, 2) == 0xa000);
    assert(gpu.copySurface({ 0, destination, st.color_pitch, st.color_pitch, 2, 1, 1 }));
    WriteMem(cpu.mem, destination, 2, ReadMem(cpu.mem, 0, 2), 0xffff);
    st.color_offset = destination;
    st.blend_dst = BlendFactor::One;
    DrawBoth(gpu, cpu, st, 3);

    assert(gpu.synchronize(destination, 2));
    assert(ReadMem(gl.mem, destination, 2) == ReadMem(cpu.mem, destination, 2));
    assert(ReadMem(gl.mem, destination, 2) == 0xa800);
    assert(ReadMem(gl.mem, destination + 2, 2) == 0x07e0);
    assert(ReadMem(gl.mem, 0, 2) == 0);

    gpu.synchronize();
    st.color_offset = 0;
    st.color_write_mask = 0x00ff;
    DrawBoth(gpu, cpu, st, 3);
    assert(!gpu.copySurface({ 0, destination, st.color_pitch, st.color_pitch, 2, 1, 1 }));
}

void
test_cpu_write_invalidates_overlapping_vram_texture(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State st = Target();
    st.textured = true;
    st.texture_function = TextureFunction::Replace;
    st.texture.format = PixelFormat::ARGB8888;
    const uint32_t texture = 0x8000;
    st.texture.level_offset[0] = texture;

    for (Canvas *canvas : { &gl, &cpu }) {
        canvas->vram[texture + 2] = 255;
        canvas->vram[texture + 3] = 255;
    }
    DrawBoth(gpu, cpu, st, 255);
    assert(gpu.synchronize(texture, 4));
    for (Canvas *canvas : { &gl, &cpu }) {
        canvas->vram[texture + 1] = 255;
        canvas->vram[texture + 2] = 0;
    }
    gpu.cpuMemoryWritten(texture, 4);
    DrawBoth(gpu, cpu, st, 255);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_batches_keep_their_draw_target(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State  st = Target();
    for (int i = 0; i < 20; i++) {
        st.dither = (i & 1) != 0; /* a new batch each time */
        DrawBoth(gpu, cpu, st, (uint8_t) (20 + i));
    }
    gpu.synchronize();
    assert(gpu.transfers().targets == 1);
    assert(gl.vram == cpu.vram);
}

void
test_fill_of_one_of_two_copies_reaches_it(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    DrawBoth(gpu, cpu, Target(), 40);
    DrawBoth(gpu, cpu, Target(kHeight * kPitch), 70);
    const Fill f = Square(0, 0xFF000000u);
    assert(gpu.fill(f));
    FillMemory(cpu.mem, f);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

/* A fill cleared a copy kept across synchronize() without the memory written since, and drawing blended over
   the stale pixels. */
void
test_fill_of_a_kept_copy_sees_memory_written_since(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State  st = Target();
    DrawBoth(gpu, cpu, st, 40);
    gpu.synchronize(); /* the copy stays, matching memory */
    const uint32_t outside = 40 * kPitch + 40 * 4;
    for (Canvas *c : { &gl, &cpu })
        memset(&c->vram[outside], 0x30, 4);

    DrawBoth(gpu, cpu, Target(kHeight * kPitch), 70); /* drawing waits again */
    const Fill f = Square(0, 0xFF000000u);
    assert(gpu.fill(f));
    FillMemory(cpu.mem, f);

    st.blend     = true;
    st.blend_src = BlendFactor::One;
    st.blend_dst = BlendFactor::One;
    DrawBoth(gpu, cpu, st, 5);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

/* A 4:2:2 row three texels wide in a four texel map, stretched twice as wide over row y. */
void
DrawScaledYuv(Renderer &gpu, Canvas &cpu, unsigned clamp_width, int y)
{
    State st                = Target();
    st.textured             = true;
    st.perspective          = false;
    st.texture_function     = TextureFunction::Replace;
    Texture &tex            = st.texture;
    tex.format              = PixelFormat::YUYV;
    tex.log2_width          = 2;
    tex.clamp_width         = clamp_width;
    tex.clamp_height        = 1;
    tex.level_offset[0]     = 0x80000;
    tex.wrap_s = tex.wrap_t = Wrap::Clamp;
    tex.mag_filter = tex.min_filter = Filter::Linear;

    /* pixel i samples texel i / 2, half a DDA step in */
    const float eps = 1.0f / 8192.0f;
    Vertex      v[4];
    for (int i = 0; i < 4; i++) {
        v[i].x      = (i & 1) ? 8.0f : 0.0f;
        v[i].y      = (float) (y + (i >> 1));
        v[i].attr.s = (0.5f * (v[i].x - 0.5f) + 0.5f + eps) / 4.0f;
        v[i].attr.t = 0.5f + eps;
        v[i].attr.a = 255;
    }
    gpu.drawTriangle(st, v[0], v[1], v[2], 0.5f);
    gpu.drawTriangle(st, v[1], v[3], v[2], 0.5f);
    DrawTriangle(cpu.mem, st, v[0], v[1], v[2]);
    DrawTriangle(cpu.mem, st, v[1], v[3], v[2]);
}

void
test_scaled_yuv_source_clamps_like_software(Renderer &gpu, Canvas &gl)
{
    Canvas        cpu;
    const uint8_t yuyv[8] = { 128, 128, 235, 128, 64, 96, 255, 192 }; /* texel 3 lies past a 3 wide clamp */
    memcpy(&gl.vram[0x80000], yuyv, sizeof(yuyv));
    memcpy(&cpu.vram[0x80000], yuyv, sizeof(yuyv));

    DrawScaledYuv(gpu, cpu, 3, 0);
    DrawScaledYuv(gpu, cpu, 4, 1); /* the same texels with the fourth in reach */
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
    assert(memcmp(&cpu.vram[5 * 4], &cpu.vram[4 * 4], 4) == 0);
    assert(memcmp(&cpu.vram[kPitch + 5 * 4], &cpu.vram[kPitch + 4 * 4], 4) != 0);
}

void
test_external_texture_can_change_between_draws(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    uint8_t texels[] = { 0, 0, 255, 255 };
    const Memory source = { texels, sizeof(texels) };
    State st = Target();
    st.textured = true;
    st.texture_function = TextureFunction::Replace;
    st.texture.format = PixelFormat::ARGB8888;
    st.texture.memory = &source;
    DrawBoth(gpu, cpu, st, 255);
    texels[1] = 255;
    texels[2] = 0;
    DrawBoth(gpu, cpu, st, 255);
    assert(gpu.transfers().read_back == 0);
    gpu.synchronize();
    assert(gl.vram[1] == 255 && gl.vram[2] == 0);
    assert(gl.vram == cpu.vram);
}

void
test_external_textures_keep_distinct_cache_entries(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    uint8_t texels[] = { 0, 0, 255, 255 };
    const Memory source = { texels, sizeof(texels) };
    State st = Target();
    st.textured = true;
    st.texture_function = TextureFunction::Replace;
    st.texture.format = PixelFormat::ARGB8888;
    st.texture.memory = &source;

    st.texture.memory_id = 1;
    DrawBoth(gpu, cpu, st, 255);
    st.texture.memory_id = 2;
    texels[1] = 255;
    texels[2] = 0;
    DrawBoth(gpu, cpu, st, 255);
    st.texture.memory_id = 1;
    texels[1] = 0;
    texels[2] = 255;
    DrawBoth(gpu, cpu, st, 255);
    assert(gpu.transfers().texture_uploads == 2);
    gpu.synchronize();
    assert(gl.vram == cpu.vram);
}

void
test_source_color_follows_alpha_comparison(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State st = Target();
    st.source_color = SourceColor::InvertAlpha;
    st.alpha_test = true;
    st.alpha_func = Compare::Equal;
    st.alpha_ref = 255;
    DrawBoth(gpu, cpu, st, 70);
    gpu.synchronize();
    assert(gl.vram[2] == 70 && gl.vram[3] == 0);
    assert(gl.vram == cpu.vram);
}

void
test_register_combiner_uses_two_textures(Renderer &gpu, Canvas &gl)
{
    Canvas cpu;
    State st = Target();
    st.clip_right = st.clip_bottom = 1;
    st.textured = st.second_textured = true;
    st.texture.format = st.second_texture.format = PixelFormat::ARGB8888;
    st.texture.level_offset[0] = 0x8000;
    st.second_texture.level_offset[0] = 0x9000;
    st.register_combiner.enabled = true;
    st.register_combiner.input_color[0] = 0x08090000; /* texture 0 × texture 1 */
    st.register_combiner.output_color[0] = 0xc0;      /* AB -> spare 0 */
    st.register_combiner.output_color[1] = 1u << 28;
    st.register_combiner.final[0] = 0x0c;            /* D = spare 0 */
    st.register_combiner.final[1] = 0x1900;          /* alpha = texture 1 alpha */
    for (Canvas *canvas : { &gl, &cpu }) {
        WriteMem(canvas->mem, 0x8000, 4, 0xff408020, ~0u);
        WriteMem(canvas->mem, 0x9000, 4, 0x8060ff80, ~0u);
    }
    DrawBoth(gpu, cpu, st, 0);
    assert(gpu.deferred());
    assert(gpu.transfers().texture_uploads == 2);
    gpu.synchronize();
    assert(ReadMem(gl.mem, 0, 4) == 0x80188010);
    assert(gl.vram == cpu.vram);
}

void
test_fill_across_remapped_blocks()
{
    uint8_t bytes[16] = {};
    const uint32_t blocks[] = { 8, 0 };
    const Memory memory{ bytes, sizeof(bytes), blocks, 3 };
    FillMemory(memory, Fill{ 6, 4, 2, 0, 0, 2, 1, 0x1234 });
    assert(bytes[14] == 0x34 && bytes[15] == 0x12);
    assert(bytes[0] == 0x34 && bytes[1] == 0x12);
    assert(bytes[2] == 0 && bytes[13] == 0);
}

void
test_mapped_vram_texture_refresh()
{
    Canvas gl, cpu;
    constexpr unsigned shift = 12;
    std::vector<uint32_t> blocks(gl.mem.size >> shift);
    for (unsigned block = 0; block < blocks.size(); ++block)
        blocks[block] = block << shift;
    std::swap(blocks[0], blocks[1]);
    std::swap(blocks[8], blocks[9]);
    for (Canvas *canvas : { &gl, &cpu }) {
        canvas->mem.address_blocks = blocks.data();
        canvas->mem.address_shift = shift;
        WriteMem(canvas->mem, 0x8000, 4, 0xff123456, ~0u);
    }

    auto gpu = OpenGL(gl);
    if (!gpu)
        return;
    State st = Target();
    st.clip_right = st.clip_bottom = 1;
    st.textured = true;
    st.texture_function = TextureFunction::Replace;
    st.texture.format = PixelFormat::ARGB8888;
    st.texture.level_offset[0] = 0x8000;
    DrawBoth(*gpu, cpu, st, 0);
    gpu->synchronize();
    assert(gl.vram == cpu.vram);
    for (Canvas *canvas : { &gl, &cpu })
        WriteMem(canvas->mem, 0x8000, 4, 0xffaabbcc, ~0u);
    DrawBoth(*gpu, cpu, st, 0);
    gpu->synchronize();
    assert(ReadMem(gl.mem, 0, 4) == 0xffaabbcc);
    assert(gl.vram == cpu.vram);
}

void
test_mapped_surface_readback()
{
    constexpr unsigned shift = 12;
    constexpr uint32_t boundary = 0x2000;
    constexpr uint32_t stencil = 0xab000000;
    for (uint32_t offset : { boundary - 4, boundary - 2 }) {
        const uint32_t color = offset + boundary;
        Canvas gl, cpu;
        std::vector<uint32_t> blocks(gl.mem.size >> shift);
        for (unsigned block = 0; block < blocks.size(); ++block)
            blocks[block] = block << shift;
        std::swap(blocks[1], blocks[2]);
        std::swap(blocks[3], blocks[4]);
        for (Canvas *canvas : { &gl, &cpu }) {
            canvas->mem.address_blocks = blocks.data();
            canvas->mem.address_shift = shift;
            WriteMem(canvas->mem, offset, 4, stencil, ~0u);
            WriteMem(canvas->mem, offset + 4, 4, stencil, ~0u);
            WriteMem(canvas->mem, color, 4, 0xff001122, ~0u);
            WriteMem(canvas->mem, color + 4, 4, 0xff001122, ~0u);
        }

        auto gpu = OpenGL(gl);
        if (!gpu)
            return;
        State st = Target(color);
        st.clip_right = 2;
        st.clip_bottom = 1;
        st.color_write_mask = 0x00ff0000;
        st.depth_write = true;
        st.depth_bits = 24;
        st.depth_offset = offset;
        st.depth_pitch = kPitch;
        DrawBoth(*gpu, cpu, st, 90, 0.5f);
        gpu->synchronize();
        assert(ReadMem(gl.mem, offset, 4) == (stencil | 0x7fffff));
        assert(ReadMem(gl.mem, offset + 4, 4) == (stencil | 0x7fffff));
        assert(ReadMem(gl.mem, color, 4) == 0xff5a1122);
        assert(ReadMem(gl.mem, color + 4, 4) == 0xff5a1122);
        assert(gl.vram == cpu.vram);
    }
}

} // namespace

int
main(void)
{
    test_fill_across_remapped_blocks();
    const struct {
        const char *name;
        void (*run)(Renderer &gpu, Canvas &gl);
    } tests[] = {
        { "fill_over_drawing_reads_nothing_back", test_fill_over_drawing_reads_nothing_back },
        { "fill_of_memory_no_copy_holds", test_fill_of_memory_no_copy_holds },
        { "range_sync_retains_unrelated_depth", test_range_sync_retains_unrelated_depth },
        { "full_depth_stencil_fill_avoids_readback", test_full_depth_stencil_fill_avoids_readback },
        { "sync_ignores_pitch_padding", test_sync_ignores_pitch_padding },
        { "copy_rounds_blended_rgb565_before_the_next_draw", test_copy_rounds_blended_rgb565_before_the_next_draw },
        { "cpu_write_invalidates_overlapping_vram_texture", test_cpu_write_invalidates_overlapping_vram_texture },
        { "batches_keep_their_draw_target", test_batches_keep_their_draw_target },
        { "fill_of_one_of_two_copies_reaches_it", test_fill_of_one_of_two_copies_reaches_it },
        { "fill_of_a_kept_copy_sees_memory_written_since", test_fill_of_a_kept_copy_sees_memory_written_since },
        { "scaled_yuv_source_clamps_like_software", test_scaled_yuv_source_clamps_like_software },
        { "external_texture_can_change_between_draws", test_external_texture_can_change_between_draws },
        { "external_textures_keep_distinct_cache_entries", test_external_textures_keep_distinct_cache_entries },
        { "source_color_follows_alpha_comparison", test_source_color_follows_alpha_comparison },
        { "register_combiner_uses_two_textures", test_register_combiner_uses_two_textures },
    };
    for (const auto &t : tests) {
        Canvas                    gl;
        std::unique_ptr<Renderer> gpu = OpenGL(gl);
        if (!gpu) {
            printf("skipped: no OpenGL context\n");
            return 0;
        }
        t.run(*gpu, gl);
        printf("%s: ok\n", t.name);
    }
    test_mapped_vram_texture_refresh();
    printf("mapped_vram_texture_refresh: ok\n");
    test_mapped_surface_readback();
    printf("mapped_surface_readback: ok\n");
    printf("all checks passed\n");
    return 0;
}
