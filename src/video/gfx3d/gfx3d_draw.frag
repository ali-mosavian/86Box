/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the draw fragment shader, gfx3d_shade_span
 *          per fragment in integer arithmetic. The depth test, depth
 *          write and blend that follow are fixed function.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_draw.glsl"

layout(location = 0) noperspective in vec4 v_color;
layout(location = 1) noperspective in vec4 v_specular;
layout(location = 2) noperspective in vec4 v_texcoord;
layout(location = 3) flat in vec4 v_flat_color;
layout(location = 4) flat in vec4 v_flat_specular;
/* the draw's texture: level 0 at x, y of u_texture; log2 width, log2 height and levels in z, a nibble each; w set
   when its texels carry alpha */
layout(location = 5) flat in ivec4 v_texture;

/* every level stacked, r g b a with 256 in alpha for a keyed texel */
layout(set = 0, binding = 1) uniform usampler2D u_texture;

layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_written;

const uint kBayer[16] = uint[16](0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u);

/* v, bits wide, replicated over 8 bits as gfx3d_unpack_color expands it */
uint
expand(uint v, int bits)
{
    uint r = 0u;
    for (int s = 8 - bits; s > -bits; s -= bits)
        r |= (s >= 0) ? (v << uint(s)) : (v >> uint(-s));
    return r & 255u;
}

/* gfx3d_unpack_color(gfx3d_pack_color(c)) for the target format */
uvec4
quantize(uvec4 c)
{
    uvec4 q;

    if (u.target_mix == SH_MIX_LUMA)
        c.rgb = uvec3((c.r * 77u + c.g * 151u + c.b * 28u) >> 8u);
    else if (u.target_mix == SH_MIX_INTENSITY)
        c.gb = c.rr;
    for (int i = 0; i < 4; i++)
        q[i] = (u.target_bits[i] == 0) ? 255u : expand(c[i] >> uint(8 - u.target_bits[i]), u.target_bits[i]);
    return q;
}

uint
clamp255(float v)
{
    return (v <= 0.0) ? 0u : ((v >= 255.0) ? 255u : uint(v));
}

uvec4
clamp255(vec4 v)
{
    return uvec4(clamp255(v.r), clamp255(v.g), clamp255(v.b), clamp255(v.a));
}

uint
mul8(uint a, uint b)
{
    return (a * b + 127u) / 255u;
}

uvec3
mul8(uvec3 a, uvec3 b)
{
    return (a * b + 127u) / 255u;
}

uvec4
lerp8(uvec4 a, uvec4 b, uint f)
{
    return (a * (256u - f) + b * f) >> 8u;
}

bool
compare(int func, uint value, uint reference)
{
    switch (func) {
        case SH_CMP_NEVER:
            return false;
        case SH_CMP_LESS:
            return value < reference;
        case SH_CMP_EQUAL:
            return value == reference;
        case SH_CMP_LESS_EQUAL:
            return value <= reference;
        case SH_CMP_GREATER:
            return value > reference;
        case SH_CMP_NOT_EQUAL:
            return value != reference;
        case SH_CMP_GREATER_EQUAL:
            return value >= reference;
        default:
            return true;
    }
}

int
wrap_coord(int c, int n, int mode)
{
    int m;

    if (mode == SH_WRAP_CLAMP)
        return clamp(c, 0, n - 1);
    if (mode == SH_WRAP_MIRROR) {
        m = c & (2 * n - 1);
        return (m >= n) ? (2 * n - 1 - m) : m;
    }
    return c & (n - 1);
}

ivec2
log2_size()
{
    return ivec2(v_texture.z & 15, (v_texture.z >> 4) & 15);
}

int
levels()
{
    return (v_texture.z >> 8) & 15;
}

ivec2
level_size(int level)
{
    return ivec2(1) << max(log2_size() - ivec2(level), ivec2(0));
}

/* the levels are stacked below level 0 */
int
level_row(int level)
{
    int row = 0;
    for (int k = 0; k < level; k++)
        row += 1 << max(log2_size().y - k, 0);
    return row;
}

uvec4
fetch(int level, ivec2 size, int s, int t, out bool keyed)
{
    ivec2 at    = v_texture.xy + ivec2(wrap_coord(s, size.x, u.sampling.x), level_row(level) + wrap_coord(t, size.y, u.sampling.y));
    uvec4 texel = texelFetch(u_texture, at, 0);

    keyed = texel.a > 255u;
    return keyed ? uvec4(0u) : texel;
}

uvec4
sample_level(int level, vec2 st, int mode, out bool keyed)
{
    ivec2 size;
    vec2  f;
    vec2  g;
    ivec2 i;
    uvec2 w;
    bool  k00, k10, k01, k11;
    uvec4 t00, t10, t01, t11;

    if (mode == SH_FILTER_DISCARD) {
        keyed = true;
        return uvec4(0u);
    }
    size = level_size(level);
    f    = st * vec2(size);
    if (mode == SH_FILTER_NEAREST)
        return fetch(level, size, int(floor(f.x)), int(floor(f.y)), keyed);

    g     = f - 0.5;
    i     = ivec2(floor(g));
    t00   = fetch(level, size, i.x, i.y, k00);
    t10   = fetch(level, size, i.x + 1, i.y, k10);
    t01   = fetch(level, size, i.x, i.y + 1, k01);
    t11   = fetch(level, size, i.x + 1, i.y + 1, k11);
    keyed = k00 && k10 && k01 && k11;
    if (u.weight_bits != 0) {
        uint one = 1u << uint(u.weight_bits);

        w = uvec2((g - vec2(i)) * float(one));
        return (t00 * ((one - w.x) * (one - w.y)) + t10 * (w.x * (one - w.y)) + t01 * ((one - w.x) * w.y) + t11 * (w.x * w.y))
            >> uvec4(2u * uint(u.weight_bits));
    }
    w = uvec2((g - vec2(i)) * 256.0);
    return lerp8(lerp8(t00, t10, w.x), lerp8(t01, t11, w.x), w.y);
}

uvec4
sample_texture(vec2 st, float derived_lod, out bool keyed)
{
    float lod  = ((u.fixed_lod != 0) ? u.lod : derived_lod) + u.lod_bias;
    int   mode = (lod > 0.0) ? u.sampling.w : u.sampling.z;
    int   last = max(levels() - 1, 0);
    int   level;
    bool  k0, k1;
    uvec4 c0, c1;

    if ((u.mip == SH_MIP_NONE) || (last == 0) || (lod <= 0.0))
        return sample_level(0, st, mode, keyed);
    if ((u.mip == SH_MIP_NEAREST) || (u.mip == SH_MIP_FLOOR))
        return sample_level(min(int(floor(min(lod, 64.0) + ((u.mip == SH_MIP_FLOOR) ? 0.0 : 0.5))), last), st, mode, keyed);

    level = int(floor(min(lod, 64.0)));
    if (level >= last)
        return sample_level(last, st, mode, keyed);
    c0    = sample_level(level, st, mode, k0);
    c1    = sample_level(level + 1, st, mode, k1);
    keyed = k0 && k1;
    return lerp8(c0, c1, uint((lod - float(level)) * 256.0));
}

uvec4
nearest_texel(vec2 st, float derived_lod)
{
    float lod   = ((u.fixed_lod != 0) ? u.lod : derived_lod) + u.lod_bias;
    int   level = ((u.mip == SH_MIP_NONE) || (lod <= 0.0)) ? 0 : min(int(floor(min(lod, 64.0) + ((u.mip == SH_MIP_FLOOR) ? 0.0 : 0.5))), max(levels() - 1, 0));
    bool  keyed;

    return sample_level(level, st, SH_FILTER_NEAREST, keyed);
}

/* dx and dy are the screen-space derivatives of v_texcoord. */
float
texture_lod(vec2 st, vec4 dx, vec4 dy)
{
    vec2  ddx = dx.xy;
    vec2  ddy = dy.xy;
    float w   = v_texcoord.z;
    vec2  size;
    float rho2;

    if (w != 0.0) {
        float iw = 1.0 / w;

        ddx = (dx.xy - st * dx.z) * iw;
        ddy = (dy.xy - st * dy.z) * iw;
    }
    size = vec2(ivec2(1) << log2_size());
    ddx *= size;
    ddy *= size;
    rho2 = max(dot(ddx, ddx), dot(ddy, ddy));
    return (rho2 > 0.0) ? (0.5 * log2(rho2)) : -16.0;
}

uvec4
combine(uvec4 tex, uvec4 diffuse)
{
    uvec3 rgb;
    uint  a;

    if ((u.function == SH_FN_REPLACE) || (u.function == SH_FN_DECAL))
        rgb = tex.rgb;
    else if (u.function == SH_FN_DECAL_ALPHA)
        rgb = (diffuse.rgb * (255u - tex.a) + tex.rgb * tex.a + 127u) / 255u;
    else if (u.function == SH_FN_ADD)
        rgb = min(tex.rgb + diffuse.rgb, uvec3(255u));
    else
        rgb = mul8(tex.rgb, diffuse.rgb);

    if (u.function == SH_FN_REPLACE)
        a = tex.a;
    else if ((u.function == SH_FN_DECAL) || (u.function == SH_FN_DECAL_ALPHA))
        a = diffuse.a;
    else if (u.function == SH_FN_MODULATE)
        a = (v_texture.w != 0) ? tex.a : diffuse.a;
    else
        a = mul8(tex.a, diffuse.a);
    return uvec4(rgb, a);
}

uvec4
add_step_fraction(uvec4 c, uint d)
{
    c.rgb = min(c.rgb + ((d * (uvec3(256u) >> uvec3(u.dither_bits.xyz))) >> 4u), uvec3(255u));
    return c;
}

uvec4
dither(uvec4 c)
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    return add_step_fraction(c, kBayer[(p.y & 3) * 4 + (p.x & 3)]);
}

/* (z clamped) * (2^bits - 1) rounded down as gfx3d_shade_span does, in units of 2^-bits so the value is exact */
float
depth(float z)
{
    float zc = clamp(z, 0.0, 1.0);
    float x;
    float i;
    uint  q;

    if (zc >= 1.0)
        q = uint(u.depth_max);
    else {
        x = zc * u.depth_scale;
        i = floor(x);
        q = uint(i) - (((x - i) < zc) ? 1u : 0u);
    }
    return float(q) * u.depth_unit;
}

uint
tested_alpha(uvec4 color, uint texel_alpha, uint diffuse_alpha)
{
    if (u.alpha_test_input == SH_ALPHA_TEXEL)
        return texel_alpha;
    if (u.alpha_test_input == SH_ALPHA_DIFFUSE)
        return diffuse_alpha;
    return color.a;
}

void
main()
{
    vec4  dx            = dFdx(v_texcoord);
    vec4  dy            = dFdy(v_texcoord);
    uvec4 color         = clamp255((u.gouraud != 0) ? v_color : v_flat_color);
    vec3  specular      = (u.gouraud != 0) ? v_specular.rgb : v_flat_specular.rgb;
    uint  diffuse_alpha = color.a;
    uint  texel_alpha   = 255u;
    uint  f;

    if (u.textured != 0) {
        vec2  st = v_texcoord.xy;
        bool  keyed;
        bool  set;
        float lod;
        uvec4 texel;

        if (v_texcoord.z != 0.0)
            st /= v_texcoord.z;
        lod   = (u.derive_lod != 0) ? texture_lod(st, dx, dy) : 0.0;
        texel = sample_texture(st, lod, keyed);
        if (keyed)
            discard;
        if (u.alpha_mask != SH_MASK_OFF) {
            set = (nearest_texel(st, lod).a & ((u.alpha_mask == SH_MASK_MSB) ? 0x80u : 1u)) != 0u;
            if ((u.alpha_mask == SH_MASK_CUT) && !set)
                discard;
            texel.a = ((u.alpha_mask == SH_MASK_EDGE) && set) ? 255u : (((u.alpha_mask == SH_MASK_MSB) && !set) ? 0u : color.a);
        }
        if (u.diffuse_texel != 0)
            texel.rgb = color.rgb;
        texel_alpha = texel.a;
        color       = combine(texel, color);
    }
    if (u.specular != 0)
        color.rgb = min(color.rgb + clamp255(vec4(specular, 0.0)).rgb, uvec3(255u));
    if (u.fog != 0) {
        f         = clamp255(v_specular.a * 255.0);
        color.rgb = (color.rgb * f + uvec3(u.fog_color.xyz) * (255u - f) + 127u) / 255u;
    }
    if ((u.alpha_test != 0) && !compare(u.alpha_func, tested_alpha(color, texel_alpha, diffuse_alpha), uint(u.alpha_ref)))
        discard;
    if (u.alpha_out == SH_ALPHA_OUT_ONE)
        color.a = 255u;
    else if (u.alpha_out == SH_ALPHA_OUT_INVERT)
        color.a = 255u - color.a;
    if (u.dither != 0)
        color = dither(color);
    else if (u.round_half != 0)
        color = add_step_fraction(color, 8u);
    if (u.quantize != 0)
        color = quantize(color);

    o_color      = vec4(color) / 255.0;
    o_written    = vec4(1.0);
    gl_FragDepth = depth(v_texcoord.w);
}
