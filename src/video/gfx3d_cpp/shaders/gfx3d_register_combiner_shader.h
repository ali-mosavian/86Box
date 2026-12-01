/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The NV10 register combiners in the OpenGL renderer's fragment shader. */
static const char gfx3d_register_combiner_glsl[] = R"glsl(
vec4 CombinerInput(vec4 registers[16], uint field, bool alpha)
{
    vec4 source = registers[int(field & 15u)];
    vec4 value = (field & 16u) != 0u ? source.aaaa : (alpha ? source.bbbb : source);
    vec4 positive = max(value, 0.0);
    switch(field >> 5u)
    {
    case 0u: return positive;
    case 1u: return 1.0 - positive;
    case 2u: return 2.0 * positive - 1.0;
    case 3u: return 1.0 - 2.0 * positive;
    case 4u: return positive - 0.5;
    case 5u: return 0.5 - positive;
    case 6u: return value;
    default: return -value;
    }
}

void CombinerOutputs(vec4 registers[16], uint input_word, uint output_word, bool alpha, out vec4 result[3])
{
    if((output_word & 4095u) == 0u)
        return;
    vec4 ab = CombinerInput(registers, input_word >> 24u, alpha) *
              CombinerInput(registers, (input_word >> 16u) & 255u, alpha);
    vec4 cd = CombinerInput(registers, (input_word >> 8u) & 255u, alpha) *
              CombinerInput(registers, input_word & 255u, alpha);
    if(!alpha && (output_word & 8192u) != 0u)
        ab = vec4((ab.r + ab.g) + ab.b);
    if(!alpha && (output_word & 4096u) != 0u)
        cd = vec4((cd.r + cd.g) + cd.b);
    vec4 sum = (output_word & 16384u) != 0u ? (registers[12].a >= 0.5 ? cd : ab) : ab + cd;
    const float scales[4] = float[4](1.0, 2.0, 4.0, 0.5);
    float scale = scales[int((output_word >> 16u) & 3u)];
    float bias = (output_word & 32768u) != 0u ? -0.5 : 0.0;
    result[0] = clamp((ab + bias) * scale, -1.0, 1.0);
    result[1] = clamp((cd + bias) * scale, -1.0, 1.0);
    result[2] = clamp((sum + bias) * scale, -1.0, 1.0);
}

vec4 UnpackARGB(uint packed_color)
{
    return vec4(uvec4(packed_color >> 16u, packed_color >> 8u, packed_color, packed_color >> 24u) & 255u) / 255.0;
}

uvec4 RegisterCombine(uvec4 primary, uvec3 secondary, uvec4 fog, uvec4 tex0, uvec4 tex1,
                      uvec4 inputs, uvec4 outputs, uvec4 constants)
{
    vec4 registers[16];
    for(int i = 0; i < 16; ++i)
        registers[i] = vec4(0.0);
    registers[1] = UnpackARGB(constants.x);
    registers[2] = UnpackARGB(constants.y);
    registers[3] = vec4(fog) / 255.0;
    registers[4] = vec4(primary) / 255.0;
    registers[5] = vec4(uvec4(secondary, 0u)) / 255.0;
    registers[8] = vec4(tex0) / 255.0;
    registers[9] = vec4(tex1) / 255.0;
    registers[12].a = registers[8].a;

    int stages = min(int((outputs.y >> 28u) & 3u), 2);
    for(int stage = 0; stage < stages; ++stage)
    {
        uint rgb_out = outputs[stage], alpha_out = outputs[stage + 2];
        vec4 colors[3], alphas[3];
        CombinerOutputs(registers, inputs[stage], rgb_out, false, colors);
        CombinerOutputs(registers, inputs[stage + 2], alpha_out, true, alphas);
        const uint shifts[3] = uint[3](4u, 0u, 8u);
        for(int pair = 0; pair < 3; ++pair)
        {
            int rgb_dest = int((rgb_out >> shifts[pair]) & 15u);
            int alpha_dest = int((alpha_out >> shifts[pair]) & 15u);
            if(rgb_dest != 0)
                registers[rgb_dest].rgb = colors[pair].rgb;
            if(alpha_dest != 0)
                registers[alpha_dest].a = alphas[pair].r;
        }
    }

    uint final1 = constants.w, final0 = constants.z;
    vec3 sum = registers[12].rgb + registers[5].rgb;
    registers[14].rgb = (final1 & 128u) != 0u ? min(sum, 1.0) : sum;
    registers[15].rgb = (CombinerInput(registers, final1 >> 24u, false) *
                         CombinerInput(registers, (final1 >> 16u) & 255u, false)).rgb;
    vec3 a = CombinerInput(registers, final0 >> 24u, false).rgb;
    vec3 b = CombinerInput(registers, (final0 >> 16u) & 255u, false).rgb;
    vec3 c = CombinerInput(registers, (final0 >> 8u) & 255u, false).rgb;
    vec3 d = CombinerInput(registers, final0 & 255u, false).rgb;
    float alpha = CombinerInput(registers, (final1 >> 8u) & 255u, true).r;
    return uvec4(clamp(vec4(a * b + (1.0 - a) * c + d, alpha), 0.0, 1.0) * 255.0 + 0.5);
}
)glsl";
