/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../src/video/vid_nv4_render.h"

#include <array>
#include <cstdio>
#include <cstring>

extern "C" void pclog(const char *, ...) {}

static uint32_t float_word(float value)
{
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

static uint16_t pixel(const std::array<uint8_t, 8192>& vram, unsigned x, unsigned y)
{
    return uint16_t(vram[y * 64 + x * 2] | (vram[y * 64 + x * 2 + 1] << 8));
}

/* Draws a 2x2 RGB565 texture with two mipmap levels at a minification of two
   texels per pixel. NVIDIA's drivers give the level count in TEX_FORMAT bits
   15:12, so a two-level chain has bit 15 clear and must still sample level 1. */
static int sample_at_half_scale(unsigned max_lod)
{
    std::array<uint8_t, 8192> vram{};
    const uint32_t texture = 2048;
    const uint16_t texels[] = { 0xf800, 0xf800, 0xf800, 0xf800, 0x07e0 };
    std::memcpy(&vram[texture], texels, sizeof(texels));

    nv4_triangle_target_t target{};
    target.color_format = 5;
    target.depth_bits = 16;
    target.color_pitch = target.depth_pitch = 64;
    target.depth_offset = 4096;
    target.right = target.bottom = 32;
    target.texture_offset[0] = texture;
    target.texture_bytes[0] = sizeof(texels);

    nv10_celsius_raster_t raster{};
    raster.tl_mode = 1;
    raster.color_mask = 0x00010101;
    raster.texture[0].format = (5u << 7) | (2u << 12) | (1u << 16) | (1u << 20) | (1u << 24) | (1u << 28);
    raster.texture[0].control_a = (1u << 30) | (max_lod << 14);
    raster.texture[0].filter = (3u << 24) | (1u << 28);
    raster.combiner.enabled = 1;
    raster.combiner.final[0] = 8; // D = texture 0.

    // S and T advance by one texture width per pixel: two level-0 texels.
    const float corners[3][4] = { { 0, 0, 0, 0 }, { 16, 0, 16, 0 }, { 0, 16, 0, 16 } };
    nv10_celsius_vertex_t vertices[3]{};
    for (unsigned v = 0; v < 3; ++v) {
        vertices[v].position[0] = float_word(corners[v][0]);
        vertices[v].position[1] = float_word(corners[v][1]);
        vertices[v].position[2] = float_word(0.5f);
        vertices[v].position[3] = float_word(1.0f);
        vertices[v].texture[0][0] = float_word(corners[v][2]);
        vertices[v].texture[0][1] = float_word(corners[v][3]);
        vertices[v].texture[0][3] = float_word(1.0f);
    }
    if (nv10_render_primitive(vram.data(), vram.size(), nullptr, &raster, &target, vertices, 3, nullptr, nullptr,
                              nullptr) <= 0)
        return -1;
    return pixel(vram, 2, 2);
}

int main()
{
    // The Direct3D driver writes MAX_LOD = levels - 1, the OpenGL ICD writes 15.
    for (unsigned max_lod : { 1u, 15u }) {
        const int sample = sample_at_half_scale(max_lod);
        if (sample != 0x07e0) {
            std::fprintf(stderr, "A two-level texture with MAX_LOD %u sampled %04x instead of level 1\n", max_lod,
                         sample);
            return 1;
        }
    }
    std::puts("Celsius textures take their mipmap level count from TEX_FORMAT bits 15:12");
    return 0;
}
