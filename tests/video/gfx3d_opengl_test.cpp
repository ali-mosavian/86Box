/* Regressions for the Gfx3D OpenGL renderer. A 2D fill could not reach the GPU copies, so every fill read back and
   uploaded whole surfaces; and every batch attached its draw target anew, which started a GPU render pass per
   batch. Together they ran NFS3's menu at half speed. A fill of one of two copies then cleared the other's
   coordinates, so NFS3's sky blended over old frames into a white band. Skipped without an OpenGL context. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <memory>
#include <vector>

#include "../../src/video/gfx3d/gfx3d.h"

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
DrawBoth(Renderer &gpu, Canvas &cpu, const State &st, uint8_t red)
{
    const Vertex a = At(0, 0, red), b = At(kWidth, 0, red), c = At(0, kHeight, red), d = At(kWidth, kHeight, red);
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

} // namespace

int
main(void)
{
    const struct {
        const char *name;
        void (*run)(Renderer &gpu, Canvas &gl);
    } tests[] = {
        { "fill_over_drawing_reads_nothing_back", test_fill_over_drawing_reads_nothing_back },
        { "fill_of_memory_no_copy_holds", test_fill_of_memory_no_copy_holds },
        { "batches_keep_their_draw_target", test_batches_keep_their_draw_target },
        { "fill_of_one_of_two_copies_reaches_it", test_fill_of_one_of_two_copies_reaches_it },
        { "fill_of_a_kept_copy_sees_memory_written_since", test_fill_of_a_kept_copy_sees_memory_written_since },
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
    printf("all checks passed\n");
    return 0;
}
