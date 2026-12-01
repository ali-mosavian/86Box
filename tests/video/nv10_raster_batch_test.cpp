/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../src/video/vid_nv4_render.h"
#include "../../src/video/gfx3d_cpp/gfx3d.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <memory>

extern "C" void pclog(const char *, ...) {}

static uint32_t float_word(float value)
{
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

int main()
{
    const Gfx3D::Vertex a{ -1.0e10f, -1.0e10f }, b{ 1.0e10f, -1.0e10f }, c{ 0.0f, 1.0e10f };
    unsigned rows = 0;
    bool in_clip = true;
    Gfx3D::WalkTriangle(a, b, c, 2, 3, 6, 7, 0.5f, [&](int y, int x0, int x1) {
        in_clip &= y >= 3 && y < 7 && x0 == 2 && x1 == 6;
        rows++;
    });
    if (!in_clip || rows != 4) {
        std::fputs("Celsius coverage exceeded the clip rectangle\n", stderr);
        return 1;
    }

    std::array<uint8_t, 8192> serial, batched;
    serial.fill(0xff);
    batched = serial;
    std::array<uint32_t, 32> blocks{};
    for (unsigned i = 0; i < blocks.size(); ++i)
        blocks[i] = (blocks.size() - i - 1) << NV10_TILE_BLOCK_SHIFT;

    nv4_triangle_target_t target{};
    target.color_format = 5;
    target.depth_bits = 16;
    target.color_pitch = target.depth_pitch = 64;
    target.depth_offset = 4096;
    target.right = target.bottom = 32;
    nv10_celsius_raster_t raster{};
    raster.tl_mode = 1;
    raster.color_mask = 0x00010101;
    raster.depth_enable = raster.depth_write = 1;
    raster.depth_func = 0x203;
    raster.combiner.enabled = 1;
    raster.combiner.final[0] = 1; // Select the changing constant as final RGB.
    raster.combiner.final[1] = 0x1100;

    std::unique_ptr<nv10_raster_batch_t, decltype(&nv10_raster_batch_destroy)> batch(
        nv10_raster_batch_create(), nv10_raster_batch_destroy);
    if (!batch)
        return 1;
    for (unsigned i = 0; i < 8; ++i) {
        raster.combiner.constant[0] = 0xff000000u | (0x1000u << (i & 1));
        const float depth = float(9 - i) / 10;
        const float corners[3][2] = {{2.0f + i, 2}, {31, 5.0f + i}, {4.0f + i, 31}};
        nv10_celsius_vertex_t vertices[3]{};
        nv10_raster_work_t serial_work = {};
        for (unsigned v = 0; v < 3; ++v) {
            vertices[v].position[0] = float_word(corners[v][0]);
            vertices[v].position[1] = float_word(corners[v][1]);
            vertices[v].position[2] = float_word(depth);
            vertices[v].position[3] = float_word(1.0f);
        }
        if (nv10_render_primitive(serial.data(), serial.size(), blocks.data(), &raster, &target, vertices, 3, nullptr, nullptr, &serial_work) <= 0 ||
            nv10_render_primitive(batched.data(), batched.size(), blocks.data(), &raster, &target, vertices, 3, batch.get(), nullptr, nullptr) <= 0)
            return 1;
    }
    nv10_raster_batch_flush_for_read(batch.get(), 0, 4);
    if (batched == serial) {
        std::fputs("Expected a flush before batched triangle writes\n", stderr);
        return 1;
    }
    nv10_raster_batch_flush_for_read(batch.get(), 6144, 4);
    if (batched != serial) {
        std::fputs("Batched raster changed color or depth results\n", stderr);
        return 1;
    }
    std::puts("Batched raster preserved tiled color, depth, and primitive order");
    return 0;
}
