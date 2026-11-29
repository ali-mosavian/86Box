/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gfx3d_register_combiner.h"

#include <algorithm>
#include <array>

namespace Gfx3D
{
namespace
{
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__SSE2__) || defined(__aarch64__))
#define GFX3D_REGISTER_COMBINER_VECTOR 1
using CombinerColor = float __attribute__((vector_size(16)));
#else
struct CombinerColor {
    float components[4];
    float& operator[](unsigned i) { return components[i]; }
    float operator[](unsigned i) const { return components[i]; }
};

CombinerColor operator+(CombinerColor a, CombinerColor b)
{
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]};
}

CombinerColor operator-(CombinerColor a, CombinerColor b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]};
}

CombinerColor operator*(CombinerColor a, CombinerColor b)
{
    return {a[0] * b[0], a[1] * b[1], a[2] * b[2], a[3] * b[3]};
}
#endif
using CombinerRegisters = std::array<CombinerColor, 16>;

CombinerColor
rgba(uint32_t packed)
{
    return CombinerColor{float((packed >> 16) & 255) / 255, float((packed >> 8) & 255) / 255,
            float(packed & 255) / 255, float(packed >> 24) / 255};
}

CombinerColor
splat(float x)
{
    return CombinerColor{x, x, x, x};
}

CombinerColor
maximum(CombinerColor v, float x)
{
#if defined(GFX3D_REGISTER_COMBINER_VECTOR) && defined(__clang__) && __clang_major__ >= 15
    return __builtin_elementwise_max(v, splat(x));
#else
    return CombinerColor{std::max(v[0], x), std::max(v[1], x), std::max(v[2], x), std::max(v[3], x)};
#endif
}

CombinerColor
minimum(CombinerColor v, float x)
{
#if defined(GFX3D_REGISTER_COMBINER_VECTOR) && defined(__clang__) && __clang_major__ >= 15
    return __builtin_elementwise_min(v, splat(x));
#else
    return CombinerColor{std::min(v[0], x), std::min(v[1], x), std::min(v[2], x), std::min(v[3], x)};
#endif
}

template<bool alpha = false>
CombinerColor
combiner_input(const CombinerRegisters& reg, unsigned field)
{
    const CombinerColor source = reg[field & 15];
    const CombinerColor value = field & 16 ? splat(source[3]) : alpha ? splat(source[2]) : source;
    const auto positive = maximum(value, 0.0f);
    switch (field >> 5) {
        case 0: return positive;
        case 1: return splat(1.0f) - positive;
        case 2: return splat(2.0f) * positive - splat(1.0f);
        case 3: return splat(1.0f) - splat(2.0f) * positive;
        case 4: return positive - splat(0.5f);
        case 5: return splat(0.5f) - positive;
        case 6: return value;
        default: return splat(0.0f) - value;
    }
}

template<bool alpha>
std::array<CombinerColor, 3>
combiner_outputs(const CombinerRegisters& reg, uint32_t input, uint32_t output)
{
    if (!(output & 0xfff))
        return {};
    CombinerColor ab = combiner_input<alpha>(reg, (input >> 24) & 255) *
                       combiner_input<alpha>(reg, (input >> 16) & 255);
    CombinerColor cd = combiner_input<alpha>(reg, (input >> 8) & 255) *
                       combiner_input<alpha>(reg, input & 255);
    if (!alpha && (output & 0x2000))
        ab = splat(ab[0] + ab[1] + ab[2]);
    if (!alpha && (output & 0x1000))
        cd = splat(cd[0] + cd[1] + cd[2]);
    const CombinerColor sum = output & 0x4000 ? (reg[12][3] >= 0.5f ? cd : ab) : ab + cd;
    static constexpr float scales[] = {1, 2, 4, 0.5f};
    const CombinerColor scale = splat(scales[(output >> 16) & 3]);
    const CombinerColor bias = splat(output & 0x8000 ? -0.5f : 0.0f);
    return {minimum(maximum((ab + bias) * scale, -1.0f), 1.0f),
            minimum(maximum((cd + bias) * scale, -1.0f), 1.0f),
            minimum(maximum((sum + bias) * scale, -1.0f), 1.0f)};
}

void
write_combiner_rgb(CombinerColor& destination, CombinerColor color)
{
    color[3] = destination[3];
    destination = color;
}

} // namespace

uint32_t
EvaluateRegisterCombiner(const gfx3d_register_combiner_t& state, uint32_t primary, uint32_t secondary,
                         uint32_t fog, uint32_t texture0, uint32_t texture1)
{
    CombinerRegisters reg = {};
    reg[1] = rgba(state.constant[0]);
    reg[2] = rgba(state.constant[1]);
    reg[3] = rgba(fog);
    reg[4] = rgba(primary);
    reg[5] = rgba(secondary);
    reg[8] = rgba(texture0);
    reg[9] = rgba(texture1);
    reg[12][3] = reg[8][3];

    const unsigned stages = std::min((state.output_color[1] >> 28) & 3, 2u);
    for (unsigned stage = 0; stage < stages; stage++) {
        const uint32_t rgb_out = state.output_color[stage];
        const uint32_t alpha_out = state.output_alpha[stage];
        const auto color = combiner_outputs<false>(reg, state.input_color[stage], rgb_out);
        const auto alpha = combiner_outputs<true>(reg, state.input_alpha[stage], alpha_out);
        for (unsigned pair = 0; pair < 3; pair++) {
            static constexpr unsigned destination_shift[] = {4, 0, 8};
            const unsigned color_dest = (rgb_out >> destination_shift[pair]) & 15;
            const unsigned alpha_dest = (alpha_out >> destination_shift[pair]) & 15;
            if (color_dest)
                write_combiner_rgb(reg[color_dest], color[pair]);
            if (alpha_dest)
                reg[alpha_dest][3] = alpha[pair][0];
        }
    }

    const uint32_t final = state.final[1];
    const CombinerColor sum = reg[12] + reg[5];
    write_combiner_rgb(reg[14], final & 0x80 ? minimum(sum, 1.0f) : sum);
    write_combiner_rgb(reg[15], combiner_input(reg, (final >> 24) & 255) *
                                combiner_input(reg, (final >> 16) & 255));
    const uint32_t inputs = state.final[0];
    const auto a = combiner_input(reg, (inputs >> 24) & 255);
    const auto b = combiner_input(reg, (inputs >> 16) & 255);
    const auto c = combiner_input(reg, (inputs >> 8) & 255);
    const auto d = combiner_input(reg, inputs & 255);
    auto rgb = a * b + (splat(1.0f) - a) * c + d;
    rgb[3] = combiner_input<true>(reg, (final >> 8) & 255)[0];
    const auto bytes = minimum(maximum(rgb, 0.0f), 1.0f) * splat(255.0f) + splat(0.5f);
    return (unsigned(bytes[3]) << 24) | (unsigned(bytes[0]) << 16) |
           (unsigned(bytes[1]) << 8) | unsigned(bytes[2]);
}

} // namespace Gfx3D

extern "C" uint32_t
gfx3d_evaluate_register_combiner(const gfx3d_register_combiner_t *state, uint32_t primary, uint32_t secondary,
                                 uint32_t fog, uint32_t texture0, uint32_t texture1)
{
    return Gfx3D::EvaluateRegisterCombiner(*state, primary, secondary, fog, texture0, texture1);
}
