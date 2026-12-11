/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the draw fragment shader, gfx3d_shade_span
 *          per fragment in integer arithmetic: the texture stages, the
 *          combine units of gfx3d_combine.c or the register combiner of
 *          gfx3d_register_combiner.c, then the rest of the pixel.
 *          The depth test, depth write and blend that follow are fixed
 *          function.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_draw.glsl"
#include "gfx3d_lod.h"

layout(location = 0) noperspective in vec4 v_color;
layout(location = 1) noperspective in vec4 v_specular;
layout(location = 2) noperspective in vec3 v_coord0;
layout(location = 3) noperspective in vec3 v_coord1;
layout(location = 4) noperspective in float v_depth;
layout(location = 5) flat in vec4 v_flat_color;
layout(location = 6) flat in vec4 v_flat_specular;
/* a stage's texture: level 0 at x, y of its page; log2 width, log2 height and levels in z, a nibble each */
layout(location = 7) flat in ivec4 v_texture0;
layout(location = 8) flat in ivec4 v_texture1;
layout(location = 9) noperspective in float v_w;

/* every level stacked, r g b a with 256 in alpha for a keyed texel */
GFX3D_SAMPLER(0) uniform usampler2D u_stage0; /* the page each stage samples */
GFX3D_SAMPLER(1) uniform usampler2D u_stage1;
GFX3D_SAMPLER(2) uniform sampler2D u_destination; /* the copy of the target a shader blend reads */

layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_written;

const uint kBayer[16] = uint[16](0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u);
const uint kBayer2[4]  = uint[4](2u, 10u, 14u, 6u);

/* v, bits wide, replicated over 8 bits as gfx3d_unpack_color expands it */
uint
expand(uint v, int bits)
{
    uint r = 0u;
    for (int s = 8 - bits; s > -bits; s -= bits)
        r |= (s >= 0) ? (v << uint(s)) : (v >> uint(-s));
    return r & 255u;
}

/* An ARGB8888 colour as r g b a. */
uvec4
argb(uint c)
{
    return uvec4((c >> 16u) & 255u, (c >> 8u) & 255u, c & 255u, c >> 24u);
}

/* gfx3d_unpack_color(gfx3d_pack_color(c)) for the target format, widened with zero bits where it does */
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
    return q & argb(u.zero_extend);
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

/* ---- Texture stages ---- */

ivec4
texture_of(int stage)
{
    return (stage == 0) ? v_texture0 : v_texture1;
}

vec3
coord_of(int stage)
{
    return (stage == 0) ? v_coord0 : v_coord1;
}

/* whether a wrap holds s to the map before the filter */
bool
held(int mode)
{
    return (mode == SH_WRAP_CLAMP_GL) || (mode == SH_WRAP_MIRROR_ONCE_GL);
}

/* the texel c wraps to, or -1 for the border: mirrored once, c below 0 is -1 - c; a held wrap's tap outside the map
   is a bilinear filter's */
int
wrap_coord(int c, int n, int mode)
{
    int m = ((mode == SH_WRAP_MIRROR_ONCE) || (mode == SH_WRAP_MIRROR_ONCE_BORDER)) && (c < 0) ? (-1 - c) : c;

    if ((mode == SH_WRAP_CLAMP) || (mode == SH_WRAP_MIRROR_ONCE))
        return clamp(m, 0, n - 1);
    if ((mode == SH_WRAP_BORDER) || (mode == SH_WRAP_MIRROR_ONCE_BORDER) || held(mode))
        return ((m >= 0) && (m < n)) ? m : -1;
    if (mode == SH_WRAP_MIRROR) {
        m = c & (2 * n - 1);
        return (m >= n) ? (2 * n - 1 - m) : m;
    }
    return c & (n - 1);
}

/* floor(c) as a texel coordinate, as software takes it: NaN is texel 0, and a far one is held at SH_TEXEL_LIMIT */
int
texel_floor(float c)
{
    if (c >= float(SH_TEXEL_LIMIT))
        return SH_TEXEL_LIMIT;
    if (c > -float(SH_TEXEL_LIMIT))
        return int(floor(c));
    return (c < 0.0) ? -SH_TEXEL_LIMIT : 0;
}

/* the fraction of a texel c lies beyond texel i, in units of 1 / one; 0 where texel_floor held it */
uint
texel_fraction(float c, int i, float one)
{
    float d = c - float(i);

    return ((d > 0.0) && (d < 1.0)) ? uint(d * one) : 0u;
}

/* the texel of a nearest filter at c: under a held wrap SH_WRAP_CLAMP's */
int
nearest_tap(int c, int n, int mode)
{
    return held(mode) ? clamp(c, 0, n - 1) : c;
}

/* s as the axis's wrap reads it: in SH_WRAP_MIRROR_COMPLEMENT's odd repeats, -(floor(4096 s) + 1) / 4096; under a
   held wrap 0 to 1, NaN 0, SH_WRAP_MIRROR_ONCE_GL's |s| first */
float
axis_coord(int mode, float s)
{
    float r = floor(s);

    if (held(mode)) {
        s = (mode == SH_WRAP_MIRROR_ONCE_GL) ? abs(s) : s;
        return (s > 1.0) ? 1.0 : ((s > 0.0) ? s : 0.0);
    }
    return ((mode == SH_WRAP_MIRROR_COMPLEMENT) && (abs(r) < 1073741824.0) && ((int(r) & 1) != 0)) ? (-(floor(s * 4096.0) + 1.0) / 4096.0)
                                                                                                       : s;
}

ivec2
log2_size(int stage)
{
    return ivec2(texture_of(stage).z & 15, (texture_of(stage).z >> 4) & 15);
}

int
levels(int stage)
{
    return (texture_of(stage).z >> 8) & 15;
}

ivec2
level_size(int stage, int level)
{
    return ivec2(1) << max(log2_size(stage) - ivec2(level), ivec2(0));
}

/* the levels are stacked below level 0 */
int
level_row(int stage, int level)
{
    int row = 0;
    for (int k = 0; k < level; k++)
        row += 1 << max(log2_size(stage).y - k, 0);
    return row;
}

uvec4
fetch(int stage, int level, ivec2 size, int s, int t, out bool keyed)
{
    ivec2 c = ivec2(wrap_coord(s, size.x, u.sampling[stage].x), wrap_coord(t, size.y, u.sampling[stage].y));
    ivec2 at;
    uvec4 texel;

    if ((c.x < 0) || (c.y < 0)) {
        keyed = false;
        return argb((stage == 0) ? u.borders.x : u.borders.y);
    }
    at    = texture_of(stage).xy + ivec2(c.x, level_row(stage, level) + c.y);
    texel = (stage == 0) ? texelFetch(u_stage0, at, 0) : texelFetch(u_stage1, at, 0);
    keyed = texel.a > 255u;
    return keyed ? uvec4(0u) : texel;
}

uvec4
sample_level(int stage, int level, vec2 st, int mode, out bool keyed)
{
    int   bits = u.stage_mode[stage].w;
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
    size = level_size(stage, level);
    st   = vec2(axis_coord(u.sampling[stage].x, st.x), axis_coord(u.sampling[stage].y, st.y));
    f    = st * vec2(size) + vec2(u.stage_lod[stage].z); /* the texel offset */
    if (mode == SH_FILTER_NEAREST)
        return fetch(stage, level, size, nearest_tap(texel_floor(f.x), size.x, u.sampling[stage].x),
                     nearest_tap(texel_floor(f.y), size.y, u.sampling[stage].y), keyed);

    g     = f - 0.5;
    i     = ivec2(texel_floor(g.x), texel_floor(g.y));
    t00   = fetch(stage, level, size, i.x, i.y, k00);
    t10   = fetch(stage, level, size, i.x + 1, i.y, k10);
    t01   = fetch(stage, level, size, i.x, i.y + 1, k01);
    t11   = fetch(stage, level, size, i.x + 1, i.y + 1, k11);
    keyed = k00 && k10 && k01 && k11;
    if (bits != 0) {
        uint one = 1u << uint(bits);

        w = uvec2(texel_fraction(g.x, i.x, float(one)), texel_fraction(g.y, i.y, float(one)));
        return (t00 * ((one - w.x) * (one - w.y)) + t10 * (w.x * (one - w.y)) + t01 * ((one - w.x) * w.y) + t11 * (w.x * w.y))
            >> uvec4(2u * uint(bits));
    }
    w = uvec2(texel_fraction(g.x, i.x, 256.0), texel_fraction(g.y, i.y, 256.0));
    return lerp8(lerp8(t00, t10, w.x), lerp8(t01, t11, w.x), w.y);
}

/* the level that holds texels for a level of detail that selects level */
int
held_level(int stage, int level)
{
    int parity = u.stage_levels[stage].x;

    if (((parity == SH_PARITY_ODD) && ((level & 1) == 0)) || ((parity == SH_PARITY_EVEN) && ((level & 1) != 0)))
        level++;
    return min(level, max(levels(stage) - 1, 0));
}

/* the level of detail before its bias and bounds: the stage's fixed one or the derived one, as gfx3d_calculated_lod */
float
calculated_lod(int stage, float derived)
{
    return (u.stage_mode[stage].z != 0) ? u.stage_lod[stage].x : derived;
}

/* the biased level of detail held to at least min_lod, a NaN to it */
float
full_lod(int stage, float derived)
{
    float lod = calculated_lod(stage, derived) + u.stage_lod[stage].y;

    return (lod >= u.stage_lod[stage].w) ? lod : u.stage_lod[stage].w;
}

/* the level nearest lod, or below it for SH_MIP_FLOOR */
int
nearest_level(int stage, float lod)
{
    int mip = u.stage_mode[stage].x;

    if ((mip == SH_MIP_NONE) || (lod <= 0.0))
        return held_level(stage, 0);
    return held_level(stage, min(int(floor(min(lod, 64.0) + ((mip == SH_MIP_FLOOR) ? 0.0 : 0.5))), max(levels(stage) - 1, 0)));
}

uvec4
sample_texture(int stage, vec2 st, float derived, out bool keyed)
{
    float lod  = full_lod(stage, derived);
    int   mode = (lod > 0.0) ? u.sampling[stage].w : u.sampling[stage].z;
    int   mip  = u.stage_mode[stage].x;
    int   last = max(levels(stage) - 1, 0);
    int   level;
    bool  k0, k1;
    uvec4 c0, c1;

    if ((mip == SH_MIP_NONE) || (last == 0) || (lod <= 0.0))
        return sample_level(stage, held_level(stage, 0), st, mode, keyed);
    if ((mip == SH_MIP_NEAREST) || (mip == SH_MIP_FLOOR))
        return sample_level(stage, nearest_level(stage, lod), st, mode, keyed);

    level = int(floor(min(lod, 64.0)));
    if (level >= last)
        return sample_level(stage, held_level(stage, last), st, mode, keyed);
    c0    = sample_level(stage, held_level(stage, level), st, mode, k0);
    c1    = sample_level(stage, held_level(stage, level + 1), st, mode, k1);
    keyed = k0 && k1;
    return lerp8(c0, c1, uint((lod - float(level)) * 256.0));
}

uvec4
nearest_texel(int stage, vec2 st, float derived)
{
    bool keyed;

    return sample_level(stage, nearest_level(stage, full_lod(stage, derived)), st, SH_FILTER_NEAREST, keyed);
}

/* the level a stage samples and the fraction of a level its level of detail lies beyond it, as
   gfx3d_texture_detail has them */
void
detail(int stage, float derived, out int level, out uint fraction)
{
    float lod  = full_lod(stage, derived);
    float last = float(max(levels(stage) - 1, 0));

    if ((u.stage_mode[stage].x == SH_MIP_NONE) || !(lod > 0.0))
        lod = 0.0;
    else if (lod > last)
        lod = last;
    level    = int(floor(lod));
    fraction = uint((lod - floor(lod)) * 256.0);
}

/* a stage's detail factor at its level of detail before its bias and bounds, as gfx3d_combine.c forms it */
uint
detail_factor(int stage, float lod)
{
    ivec4 d        = u.stage_detail[stage];
    float distance = float(d.x) - floor(lod * 256.0);

    if (!(distance > 0.0))
        return 0u;
    return uint(min((int(min(distance, 65536.0)) << d.y) >> 8, d.z));
}

const uint lod_thresholds[128] = uint[128](GFX3D_LOD_THRESHOLDS);

/* The level of detail of a footprint of rho texels squared, as gfx3d_footprint_lod takes it: half rho's log2,
   rounded down to 1/256, from its exponent and the thresholds its mantissa reaches; a footprint below the smallest
   normal float counts as that, and 0, below it or NaN gives -16. */
float
footprint_lod(float rho)
{
    uint bits;
    int  exponent;
    uint mantissa;
    uint k = 0u;

    if (!(rho > 0.0))
        return -16.0;
    bits     = floatBitsToUint(rho);
    exponent = int(bits >> 23);
    mantissa = bits & 0x7fffffu;
    if (exponent == 0) {
        exponent = 1;
        mantissa = 0u;
    }
    for (uint step = 64u; step != 0u; step >>= 1u)
        if (mantissa >= lod_thresholds[k + step])
            k += step;
    return float(128 * (exponent - 127) + int(k)) / 256.0;
}

/* dx and dy are the screen-space derivatives of the stage's coordinates. */
float
texture_lod(int stage, vec2 st, vec3 dx, vec3 dy)
{
    vec2  ddx = dx.xy;
    vec2  ddy = dy.xy;
    float w   = coord_of(stage).z;
    vec2  size;
    float rho2;

    if (w != 0.0) {
        float iw = 1.0 / w;

        ddx = (dx.xy - st * dx.z) * iw;
        ddy = (dy.xy - st * dy.z) * iw;
    }
    size = vec2(ivec2(1) << log2_size(stage));
    ddx *= size;
    ddy *= size;
    rho2 = max(dot(ddx, ddx), dot(ddy, ddy));
    return footprint_lod(rho2);
}

/* ---- Combine units ---- */

struct values_t {
    uvec4 iterated;
    uvec4 texel;    /* the stage's */
    uvec4 next;     /* the output of the stage after it */
    uvec4 texture;  /* stage 0's output */
    uvec4 color;    /* the colour unit's output */
    uint  fraction; /* the stage's */
    uint  detail;   /* the stage's detail factor */
    uint  fog;      /* the pixel's */
    uint  depth;    /* the iterated depth in 16 bits, beyond them when it is */
};

uvec4
source(int s, values_t v)
{
    switch (s) {
        case SH_SOURCE_ITERATED:
            return v.iterated;
        case SH_SOURCE_COLOR0:
            return argb(u.colors.x);
        case SH_SOURCE_COLOR1:
            return argb(u.colors.y);
        case SH_SOURCE_TEXEL:
            return v.texel;
        case SH_SOURCE_NEXT_STAGE:
            return v.next;
        case SH_SOURCE_TEXTURE:
            return v.texture;
        case SH_SOURCE_DEPTH:
            return uvec4(min(v.depth >> 8u, 255u));
        case SH_SOURCE_SELECTED:
            return ((v.texture.a & 0x80u) != 0u) ? argb(u.colors.x) : v.iterated;
        case SH_SOURCE_COLOR:
            return v.color;
        case SH_SOURCE_FOG_COLOR:
            return uvec4(uvec3(u.fog_color.xyz), 0u);
        case SH_SOURCE_LOD_FRACTION:
            return uvec4(v.fraction);
        case SH_SOURCE_FOG:
            return uvec4(v.fog);
        case SH_SOURCE_DETAIL:
            return uvec4(v.detail);
        default:
            return uvec4(0u);
    }
}

/* an r g b a colour as ARGB8888 */
uint
argb_word(uvec4 c)
{
    return (c.a << 24u) | (c.r << 16u) | (c.g << 8u) | c.b;
}

/* whether a combine key drops the pixel, its source read after the texture stages */
bool
combine_keyed(values_t v)
{
    for (int k = 0; k < SH_COMBINE_KEYS; k++) {
        uvec4 key = u.combine_keys[k];

        if ((int(key.y) != SH_CMP_NEVER) && compare(int(key.y), argb_word(source(int(key.x), v)) & key.w, key.z & key.w))
            return true;
    }
    return false;
}

/* a / b rounded down for b above 0: integer division rounds toward 0, a step too high where it leaves a remainder
   below 0 */
ivec4
floor_div(ivec4 a, int b)
{
    ivec4 q = a / b;

    return q - ivec4(lessThan(a - q * b, ivec4(0)));
}

/* An operand from its bits at bit 0, complemented once more with complement. */
ivec4
operand(int bits, bool complement, values_t v)
{
    uvec4 x = source(bits & 15, v);

    if (((bits >> SH_OPERAND_ALPHA) & 1) != 0)
        x = uvec4(x.a);
    if ((((bits >> SH_OPERAND_COMPLEMENT) & 1) != 0) != complement)
        x = uvec4(255u) - x;
    return ivec4(x);
}

/* x weighed by f, 0 to 255, as the product SH_PRODUCT_* says */
ivec4
weigh(int product, ivec4 x, ivec4 f)
{
    switch (product) {
        case SH_PRODUCT_SHIFT:
            return floor_div(x * (f + 1), 256);
        case SH_PRODUCT_TRUNCATE:
            return floor_div(x * f, 255);
        default:
            return floor_div(x * f + 127, 255);
    }
}

/* A combine on every channel; flip complements its c once more. */
ivec4
combine(int bits, bool flip, values_t v)
{
    ivec4 x = operand(bits, false, v) - operand(bits >> SH_OPERAND_BITS, false, v);
    ivec4 f = operand(bits >> (2 * SH_OPERAND_BITS), flip, v);

    x = weigh(u.product, x, f);
    x += operand(bits >> (3 * SH_OPERAND_BITS), false, v);
    if (((bits >> SH_UNIT_SIGNED_ADD) & 1) != 0)
        x -= 128;
    x *= 1 << ((bits >> SH_UNIT_SCALE) & 3);
    x = clamp(x, ivec4(0), ivec4(255));
    return (((bits >> SH_UNIT_INVERT) & 1) != 0) ? (x ^ ivec4(255)) : x;
}

uvec4
unit(int rgb_bits, int alpha_bits, bool flip, values_t v)
{
    return uvec4(ivec4(combine(rgb_bits, flip, v).rgb, combine(alpha_bits, flip, v).a));
}

bool
flipped(int flip, int level)
{
    return ((flip == SH_FLIP_ODD) && ((level & 1) != 0)) || ((flip == SH_FLIP_EVEN) && ((level & 1) == 0));
}

/* ---- The register combiner (gfx3d_register_combiner.c) ---- */

/* a / 255 rounded to nearest, half up */
ivec4
round255(ivec4 a)
{
    return floor_div(a + 127, 255);
}

ivec4
rc_map(uint mapping, ivec4 x)
{
    ivec4 p = max(x, ivec4(0));

    switch (mapping) {
        case SH_RC_UNSIGNED_INVERT:
            return 255 - p;
        case SH_RC_EXPAND_NORMAL:
            return 2 * p - 255;
        case SH_RC_EXPAND_NEGATE:
            return 255 - 2 * p;
        case SH_RC_HALF_BIAS_NORMAL:
            return p - 128;
        case SH_RC_HALF_BIAS_NEGATE:
            return 128 - p;
        case SH_RC_SIGNED_IDENTITY:
            return x;
        case SH_RC_SIGNED_NEGATE:
            return -x;
        default:
            return p;
    }
}

/* An input from its 8 bits: a colour, or an alpha (its alpha or blue) on every channel. */
ivec4
rc_input(ivec4 reg[SH_RC_REGISTERS], uint bits, bool alpha_half)
{
    ivec4 r     = ((bits & 15u) < uint(SH_RC_REGISTERS)) ? reg[bits & 15u] : ivec4(0);
    bool  alpha = ((bits >> SH_RC_INPUT_ALPHA) & 1u) != 0u;
    ivec4 x     = alpha ? ivec4(r.a) : (alpha_half ? ivec4(r.b) : r);

    return rc_map((bits >> SH_RC_INPUT_MAPPING) & 7u, x);
}

ivec4
rc_scaled(uint scale, ivec4 x)
{
    if (scale == SH_RC_SCALE_TWO)
        return 2 * x;
    if (scale == SH_RC_SCALE_FOUR)
        return 4 * x;
    if (scale == SH_RC_SCALE_HALF)
        return floor_div(x, 2);
    return x;
}

/* A half of a general stage: its ab, cd and sum outputs. */
void
rc_half(ivec4 reg[SH_RC_REGISTERS], uint inputs, uint outputs, bool alpha_half, out ivec4 result[3])
{
    int   low = (u.rc_precision == SH_RC_UNSIGNED) ? 0 : -255;
    ivec4 ab  = rc_input(reg, inputs, alpha_half) * rc_input(reg, inputs >> 8u, alpha_half);
    ivec4 cd  = rc_input(reg, inputs >> 16u, alpha_half) * rc_input(reg, inputs >> 24u, alpha_half);
    ivec4 sums[3];

    if (!alpha_half && (((outputs >> SH_RC_AB_DOT) & 1u) != 0u))
        ab = ivec4(ab.r + ab.g + ab.b);
    if (!alpha_half && (((outputs >> SH_RC_CD_DOT) & 1u) != 0u))
        cd = ivec4(cd.r + cd.g + cd.b);
    sums[0] = round255(ab);
    sums[1] = round255(cd);
    if (((outputs >> SH_RC_MUX) & 1u) != 0u)
        sums[2] = ((((outputs >> SH_RC_MUX_LSB) & 1u) != 0u) ? ((reg[SH_RC_SPARE0].a & 1) != 0) : (reg[SH_RC_SPARE0].a >= 128))
            ? sums[1] : sums[0];
    else
        sums[2] = round255(ab + cd);
    for (int k = 0; k < 3; k++) {
        ivec4 x = sums[k] - ((((outputs >> SH_RC_BIAS) & 1u) != 0u) ? 128 : 0);

        result[k] = clamp(rc_scaled((outputs >> SH_RC_SCALE) & 3u, x), ivec4(low), ivec4(255));
    }
}

void
rc_write(inout ivec4 reg[SH_RC_REGISTERS], uint outputs, bool alpha_half, ivec4 result[3])
{
    for (int k = 0; k < 3; k++) {
        uint to = (outputs >> uint(4 * k)) & 15u;

        if ((to == uint(SH_RC_ZERO)) || (to >= uint(SH_RC_REGISTERS)))
            continue;
        if (alpha_half)
            reg[to].a = result[k].x;
        else
            reg[to].rgb = result[k].rgb;
    }
}

/* TEXTURE2 reads 0: a draw of more textures than SH_MAX_TEXTURES is not drawn here. */
uvec4
register_combine(uvec4 primary, uvec3 secondary, uint fog, uvec4 texel0, uvec4 texel1)
{
    ivec4 reg[SH_RC_REGISTERS];
    ivec4 rgb[3];
    ivec4 alpha[3];
    ivec4 a;
    ivec4 b;
    ivec4 c;
    ivec4 d;
    ivec4 g;

    for (int i = 0; i < SH_RC_REGISTERS; i++)
        reg[i] = ivec4(0);
    reg[SH_RC_CONSTANT0] = ivec4(argb(u.rc_constants.x));
    reg[SH_RC_CONSTANT1] = ivec4(argb(u.rc_constants.y));
    reg[SH_RC_CONSTANT2] = ivec4(argb(u.rc_constants.z));
    reg[SH_RC_FOG]       = ivec4(u.fog_color.rgb, int(fog));
    reg[SH_RC_PRIMARY]   = ivec4(primary);
    reg[SH_RC_SECONDARY] = ivec4(ivec3(secondary), 0);
    reg[SH_RC_TEXTURE0]  = ivec4(texel0);
    reg[SH_RC_TEXTURE1]  = ivec4(texel1);
    reg[SH_RC_SPARE0].a  = int(texel0.a);

    for (int s = 0; (s < u.rc_stage_count) && (s < SH_RC_STAGES); s++) {
        rc_half(reg, u.rc_stages[s].x, u.rc_stages[s].z, false, rgb);
        rc_half(reg, u.rc_stages[s].y, u.rc_stages[s].w, true, alpha);
        rc_write(reg, u.rc_stages[s].z, false, rgb);
        rc_write(reg, u.rc_stages[s].w, true, alpha);
    }

    /* the final stage's registers, then its colour and alpha */
    reg[SH_RC_SPARE0_PLUS_SECONDARY].rgb = reg[SH_RC_SPARE0].rgb + reg[SH_RC_SECONDARY].rgb;
    if (((u.rc_final.y >> SH_RC_CLAMP_SUM) & 1u) != 0u)
        reg[SH_RC_SPARE0_PLUS_SECONDARY].rgb = clamp(reg[SH_RC_SPARE0_PLUS_SECONDARY].rgb, ivec3(0), ivec3(255));
    reg[SH_RC_E_TIMES_F].rgb = round255(rc_input(reg, u.rc_final.y, false) * rc_input(reg, u.rc_final.y >> 8u, false)).rgb;
    a = rc_input(reg, u.rc_final.x, false);
    b = rc_input(reg, u.rc_final.x >> 8u, false);
    c = rc_input(reg, u.rc_final.x >> 16u, false);
    d = rc_input(reg, u.rc_final.x >> 24u, false);
    g = rc_input(reg, u.rc_final.y >> 16u, true);
    return uvec4(clamp(ivec4((round255(a * b + (255 - a) * c) + d).rgb, g.x), ivec4(0), ivec4(255)));
}

/* ---- The rest of the pixel ---- */

/* W as gfx3d_w_float16 takes it to the 3dfx Voodoo's 16-bit float */
uint
w_float16(float w)
{
    if (!(w >= 0.0) || (w >= 1.0))
        return 0u;
    uint f = uint(w * 4294967296.0);
    if ((f >> 16u) == 0u)
        return 0xf001u;
    uint zeros = 31u - uint(findMSB(f));
    return min((zeros << 12u) + ((~f >> (19u - zeros)) & 0xfffu) + 1u, 0xffffu);
}

/* 1 / w by one Newton step from the device's quotient, which may be off by a few units in the last place, to the
   rounded quotient the CPU takes */
float
reciprocal(float w)
{
    precise float r = 1.0 / w;

    r = fma(r, fma(-w, r, 1.0), r);
    return r;
}

/* W = 1 / w as gfx3d_w_float stores it, in a depth whose largest value is max */
uint
w_float(float w, uint max)
{
    uint f = 0x7f800000u;

    if (w > 0.0)
        f = floatBitsToUint(reciprocal(w));
    if (max > 0xffffffu)
        return f;
    if (max > 0xffffu)
        return f >> 8u;
    int e = int(f >> 23u) - 127;
    if (e >= 9)
        return 0xffffu;
    if (e >= -6)
        return (uint(e + 7) << 12u) | ((f >> 11u) & 0xfffu);
    return uint(uintBitsToFloat(f) * 262144.0);
}

/* W = 1 / w held to 0 to 1, as gfx3d_w_unit has it: the step gives NaN only for a w of infinity, a W of 0 */
float
w_unit(float w)
{
    float W = (w > 0.0) ? reciprocal(w) : 1.0;

    return (W < 1.0) ? W : ((w > 1.0) ? 0.0 : 1.0);
}

/* byte i of fog_entries from word base on */
uint
fog_entry(int base, uint i)
{
    return (u.fog_entries[base + int(i >> 4u)][(i >> 2u) & 3u] >> ((i & 3u) * 8u)) & 0xffu;
}

/* the fog of the table at W, as GFX3D_FOG_TABLE_W says */
uint
w_table_fog(float w)
{
    uint d = w_float16(w);
    uint i = d >> 10u;

    return min(fog_entry(0, i) + ((fog_entry(4, i) * ((d >> 2u) & 0xffu)) >> 10u), 255u);
}

uvec4
add_step_fraction(uvec4 c, uint d)
{
    c.rgb = min(c.rgb + ((d * (uvec3(256u) >> uvec3(u.dither_bits.xyz))) >> 4u), uvec3(255u));
    return c;
}

/* each channel spread over the bits the destination keeps of it, 255 at their largest, then t sixteenths of a step, as
   GFX3D_DITHER_FULL_RANGE says: the channel holds the result in those bits */
uvec4
spread_full_range(uvec4 c, uint t)
{
    uvec3 b  = uvec3(u.dither_bits.xyz);
    uvec3 up = (c.rgb << (max(b, uvec3(4u)) - uvec3(4u))) >> (uvec3(4u) - min(b, uvec3(4u)));
    uvec3 v  = (up - (c.rgb >> 4u) + (c.rgb >> (uvec3(12u) - b)) + uvec3(t)) >> 4u;

    c.rgb = v << (uvec3(8u) - b);
    return c;
}

/* the threshold at the pixel of the dither matrix flags name, SH_DITHER_* */
uint
dither_threshold(int flags)
{
    ivec2 p = ivec2(gl_FragCoord.xy);

    return ((flags & SH_DITHER_2X2) != 0) ? kBayer2[(p.y & 1) * 2 + (p.x & 1)] : kBayer[(p.y & 3) * 4 + (p.x & 3)];
}

uvec4
dither(uvec4 c)
{
    uint t = dither_threshold(u.dither);

    return ((u.dither & SH_DITHER_FULL_RANGE) != 0) ? spread_full_range(c, t) : add_step_fraction(c, t);
}

/* ---- Blending in the shader, as the interpreter's write_color blends ---- */

/* the destination with the dither taken back, as dither_subtract says: each colour channel of b bits under 8, 0
   aside, raised by 2^(8-b) * (8 - t) / 16 rounded down, plus one, held to 255 */
uvec4
subtract_dither(uvec4 d)
{
    int t = int(dither_threshold(u.dither_subtract));

    for (int i = 0; i < 3; i++) {
        int b = u.dither_bits[i];

        if ((d[i] != 0u) && (b < 8))
            d[i] = uint(min(int(d[i]) + 1 + (((1 << (8 - b)) * (8 - t) + 128) >> 4) - 8, 255));
    }
    return d;
}

/* a blend factor for channel i, 3 the alpha; p is the source before the fog */
uint
blend_factor(int f, uvec4 s, uvec4 p, uvec4 d, int i)
{
    switch (f) {
        case SH_BLEND_ZERO:
            return 0u;
        case SH_BLEND_SRC_COLOR:
            return s[i];
        case SH_BLEND_INV_SRC_COLOR:
            return 255u - s[i];
        case SH_BLEND_SRC_ALPHA:
            return s.a;
        case SH_BLEND_INV_SRC_ALPHA:
            return 255u - s.a;
        case SH_BLEND_DST_ALPHA:
            return d.a;
        case SH_BLEND_INV_DST_ALPHA:
            return 255u - d.a;
        case SH_BLEND_DST_COLOR:
            return d[i];
        case SH_BLEND_INV_DST_COLOR:
            return 255u - d[i];
        case SH_BLEND_SRC_ALPHA_SATURATE:
            return (i == 3) ? 255u : min(s.a, 255u - d.a);
        case SH_BLEND_PREFOG_COLOR:
            return p[i];
        case SH_BLEND_CONST_COLOR:
            return argb(u.blend_color)[i];
        case SH_BLEND_INV_CONST_COLOR:
            return 255u - argb(u.blend_color)[i];
        case SH_BLEND_CONST_ALPHA:
            return u.blend_color >> 24u;
        case SH_BLEND_INV_CONST_ALPHA:
            return 255u - (u.blend_color >> 24u);
        default:
            return 255u;
    }
}

/* the alpha the destination takes, as dest_alpha says, of the alpha going into the blend and the destination's */
uint
dest_alpha_of(int mode, uint src, uint dst)
{
    switch (mode) {
        case SH_DEST_ALPHA_ZERO:
            return 0u;
        case SH_DEST_ALPHA_ONE:
            return 255u;
        case SH_DEST_ALPHA_INV_SRC:
            return 255u - src;
        case SH_DEST_ALPHA_DST:
            return dst;
        case SH_DEST_ALPHA_INV_DST:
            return 255u - dst;
        case SH_DEST_ALPHA_ADD:
            return min(src + dst, 255u);
        default:
            return src;
    }
}

/* s blended against the copy of the target: the destination as the target keeps it, the dither taken back, each
   channel weighed and put together, wrapped or held to 0-255, then the destination alpha */
uvec4
blended(uvec4 s, uvec4 prefog)
{
    uvec4 d = quantize(uvec4(texelFetch(u_destination, ivec2(gl_FragCoord.xy), 0) * 255.0 + 0.5));
    uvec4 o;

    if (u.dither_subtract != 0)
        d = subtract_dither(d);
    ivec4 sf;
    ivec4 df;

    for (int i = 0; i < 4; i++) {
        sf[i] = int(blend_factor(u.blend_src, s, prefog, d, i));
        df[i] = int(blend_factor(u.blend_dst, s, prefog, d, i));
    }
    sf = weigh(u.blend_product, ivec4(s), sf);
    df = weigh(u.blend_product, ivec4(d), df);
    for (int i = 0; i < 4; i++) {
        int c;

        switch (u.blend_op) {
            case SH_BLEND_OP_SUBTRACT:
                c = sf[i] - df[i];
                break;
            case SH_BLEND_OP_REVERSE_SUBTRACT:
                c = df[i] - sf[i];
                break;
            case SH_BLEND_OP_MIN:
                c = int(min(s[i], d[i]));
                break;
            case SH_BLEND_OP_MAX:
                c = int(max(s[i], d[i]));
                break;
            case SH_BLEND_OP_ADD_SIGNED: /* the source a two's complement byte */
                c = int(d[i]) + (int(s[i] ^ 128u) - 128);
                break;
            case SH_BLEND_OP_REVERSE_SUBTRACT_SIGNED:
                c = int(d[i]) - (int(s[i] ^ 128u) - 128);
                break;
            default:
                c = sf[i] + df[i];
                break;
        }
        o[i] = uint((u.blend_wrap != 0) ? (c & 255) : clamp(c, 0, 255));
    }
    if (u.dest_alpha != SH_DEST_ALPHA_RESULT)
        o.a = dest_alpha_of(u.dest_alpha, s.a, d.a);
    return o;
}

/* (z clamped) * (2^bits - 1) rounded down as gfx3d_shade_span does */
uint
depth_of_z(float z)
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
    return q;
}

/* the pixel's depth as gfx3d_shade_span's pixel_depth has it, from z or w with the bias, held to the range; or the
   constant the depth test compares; in units of 2^-bits so the value is exact */
float
depth(float z, float w)
{
    uint max = uint(u.depth_max);
    uint q   = (u.depth_source == SH_DEPTH_W_FLOAT16) ? w_float16(w)
             : ((u.depth_source == SH_DEPTH_W_FLOAT) ? w_float(w, max)
             : depth_of_z((u.depth_source == SH_DEPTH_W_FIXED) ? w_unit(w) : z));

    if (u.depth_from_constant != 0)
        q = u.depth_constant;
    else if (u.depth_bias < 0)
        q = (q > uint(-u.depth_bias)) ? (q - uint(-u.depth_bias)) : 0u;
    else
        q = ((max - q) > uint(u.depth_bias)) ? (q + uint(u.depth_bias)) : max;
    return float(q) * u.depth_unit;
}

/* the alpha dest_alpha leaves of the alpha a going into the blend, of the modes that read no destination, which the
   alpha planes store as the depth, in units of 2^-bits */
float
planes_depth(uint a)
{
    return float(dest_alpha_of(u.dest_alpha, a, 0u)) * u.depth_unit;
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

/* whether the stipple keeps pixel p out: its row's bit for its column, bit 31 the first, is clear */
bool
stippled_out(ivec2 p)
{
    int row = p.y & 31;

    return (u.stipple != 0) && (((u.stipple_rows[row >> 2][row & 3] >> uint(31 - (p.x & 31))) & 1u) == 0u);
}

/* whether the clip rectangles keep pixel p out */
bool
clipped_out(ivec2 p)
{
    bool including = false;
    bool inside    = false;

    for (int i = 0; i < SH_MAX_CLIP_RECTS; i++) {
        bool within = all(greaterThanEqual(p, u.clip_rects[i].xy)) && all(lessThan(p, u.clip_rects[i].zw));

        if ((u.clip_mode.x & (1 << i)) == 0)
            continue;
        if ((u.clip_mode.y & (1 << i)) != 0) {
            if (within)
                return true;
        } else {
            including = true;
            inside    = inside || within;
        }
    }
    return including && !inside;
}

void
main()
{
    /* derivatives before any fragment leaves */
    vec3     dx[SH_MAX_TEXTURES] = vec3[SH_MAX_TEXTURES](dFdx(v_coord0), dFdx(v_coord1));
    vec3     dy[SH_MAX_TEXTURES] = vec3[SH_MAX_TEXTURES](dFdy(v_coord0), dFdy(v_coord1));
    uvec4    color               = clamp255((u.gouraud != 0) ? v_color : v_flat_color);
    uvec4    tested; /* what the alpha test sees */
    uvec4    prefog; /* the colour before the fog */
    vec3     specular            = (u.gouraud != 0) ? v_specular.rgb : v_flat_specular.rgb;
    uint     diffuse_alpha       = color.a;
    uint     texel_alpha         = 255u;
    uint     blend_alpha; /* the alpha going into the blend */
    uvec4    texel[SH_MAX_TEXTURES];
    int      level[SH_MAX_TEXTURES];
    uint     fraction[SH_MAX_TEXTURES];
    float    calculated[SH_MAX_TEXTURES]; /* each stage's level of detail before its bias and bounds */
    values_t v;

    if (clipped_out(ivec2(gl_FragCoord.xy)) || stippled_out(ivec2(gl_FragCoord.xy)))
        discard;
    for (int stage = 0; stage < u.textures; stage++) {
        vec3  c  = coord_of(stage);
        vec2  st = (c.z != 0.0) ? (c.xy / c.z) : c.xy;
        float lod;
        bool  keyed;
        bool  set;

        lod          = (u.stage_mode[stage].y != 0) ? texture_lod(stage, st, dx[stage], dy[stage]) : 0.0;
        texel[stage] = sample_texture(stage, st, lod, keyed);
        if (keyed)
            discard;
        if ((stage == 0) && (u.alpha_mask != SH_MASK_OFF)) {
            set = (nearest_texel(stage, st, lod).a & ((u.alpha_mask == SH_MASK_MSB) ? 0x80u : 1u)) != 0u;
            if ((u.alpha_mask == SH_MASK_CUT) && !set)
                discard;
            texel[0].a = ((u.alpha_mask == SH_MASK_EDGE) && set) ? 255u : (((u.alpha_mask == SH_MASK_MSB) && !set) ? 0u : color.a);
        }
        if ((stage == 0) && (u.diffuse_texel != 0))
            texel[0].rgb = color.rgb;
        detail(stage, lod, level[stage], fraction[stage]);
        calculated[stage] = calculated_lod(stage, lod);
    }

    v.iterated = color;
    v.next     = uvec4(0u);
    v.texture  = uvec4(0u);
    v.color    = uvec4(0u);
    v.fog      = (u.fog_table != 0) ? w_table_fog(v_w) : clamp255(v_specular.a * 255.0);
    v.depth    = (v_depth <= 0.0) ? 0u : ((v_depth >= 256.0) ? 0xffffffu : uint(v_depth * 65535.0));
    if (u.register_combine != 0)
        color = register_combine(color, clamp255(vec4(specular, 0.0)).rgb, v.fog, (u.textures > 0) ? texel[0] : uvec4(0u),
                                 (u.textures > 1) ? texel[1] : uvec4(0u));
    else {
        for (int stage = u.textures - 1; stage >= 0; stage--) {
            v.texel    = texel[stage];
            v.fraction = fraction[stage];
            v.detail   = detail_factor(stage, calculated[stage]);
            v.next     = unit(u.units_rgb[stage + 1], u.units_alpha[stage + 1], flipped(u.flips[stage], level[stage]), v);
        }
        v.texture  = v.next;
        v.texel    = uvec4(0u);
        v.fraction = 0u;
        v.detail   = 0u;
        if (combine_keyed(v))
            discard;
        color = unit(u.units_rgb.x, u.units_alpha.x, false, v);
    }
    if (u.textures > 0)
        texel_alpha = texel[0].a;

    if (u.specular != 0)
        color.rgb = min(color.rgb + clamp255(vec4(specular, 0.0)).rgb, uvec3(255u));
    /* a colour operation before fog, the alpha test seeing the colour as fog leaves it without the operation */
    tested = color;
    if (u.color_op != SH_COLOR_AS_IS) {
        if (u.fog != 0) {
            v.color = color;
            tested  = unit(u.units_rgb.w, u.units_alpha.w, false, v);
        }
        if (u.color_op == SH_COLOR_INVERT)
            color = uvec4(255u) - color;
        else if (u.color_op == SH_COLOR_INVERT_ALPHA)
            color.a = 255u - color.a;
        else
            color.a = 255u;
    }
    prefog = color;
    if (u.fog != 0) {
        v.color = color;
        color   = unit(u.units_rgb.w, u.units_alpha.w, false, v);
        if (u.color_op == SH_COLOR_AS_IS)
            tested = color;
    }
    if ((u.alpha_test != 0) && !compare(u.alpha_func, tested_alpha(tested, texel_alpha, diffuse_alpha), uint(u.alpha_ref)))
        discard;
    blend_alpha = color.a;
    if (u.shader_blend != 0)
        color = blended(color, prefog);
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
    gl_FragDepth = (u.alpha_in_depth != 0) ? planes_depth(blend_alpha) : depth(v_depth, v_w);
}
