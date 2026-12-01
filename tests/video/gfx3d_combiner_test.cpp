/* SPDX-License-Identifier: GPL-2.0-or-later */
#undef NDEBUG
#include <assert.h>

#include "../../src/video/gfx3d_cpp/gfx3d.h"

using namespace Gfx3D;

int
main()
{
    // One destination pixel and two one-texel ARGB8888 textures.
    uint8_t pixels[12] = { 0, 0, 0, 0, 0x20, 0x60, 0xe0, 0x40, 0x30, 0x20, 0x10, 0x90 };
    const Memory mem   = { pixels, sizeof(pixels) };
    State st;
    st.color_format = PixelFormat::ARGB8888;
    st.color_pitch = 4;
    st.clip_right = st.clip_bottom = 1;
    st.texture_combiner = st.textured = st.second_textured = true;
    st.texture.format = st.second_texture.format = PixelFormat::ARGB8888;
    st.texture.level_offset[0] = 4;
    st.second_texture.level_offset[0] = 8;
    st.combine_color[0] = 0x5916140c; // Double primary * texture 0 + texture 0 alpha * inverted texture 1.
    st.combine_alpha[0] = 0x00000514; // Copy texture 0 alpha.
    st.combine_color[1] = 0x80000510; // Subtract 128 from the first stage's saturated RGB.
    st.combine_alpha[1] = 0xe0000511; // Invert the first stage's alpha, subtract 128, then double.
    Attributes start;
    start.r = 128;
    start.g = 192;
    start.b = 240;

    ShadeSpan(mem, st, 0, 0, 1, start, {}, {});
    assert(pixels[0] == 0x24 && pixels[1] == 0x7f && pixels[2] == 0x7f && pixels[3] == 0x7e);
}
