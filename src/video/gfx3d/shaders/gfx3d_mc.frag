/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the fragment shader of motion
 *          compensation, Y8 pixels as gfx3d_blit draws a blit of a
 *          residual or an average: the first prediction a constant or a
 *          source's texels, the linear filter's four weighed in one sum
 *          and rounded once, a second averaged in, (a + b + round) / 2,
 *          and the residual added, held to 0 to 255. Integer arithmetic
 *          throughout; each value a byte of red.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_mc.glsl"

GFX3D_SAMPLER(0) uniform sampler2D u_source0;
GFX3D_SAMPLER(1) uniform sampler2D u_source1;
GFX3D_SAMPLER(2) uniform sampler2D u_source2;
GFX3D_SAMPLER(3) uniform sampler2D u_source3;
GFX3D_SAMPLER(4) uniform sampler2D u_source4;
GFX3D_SAMPLER(5) uniform sampler2D u_source5;
GFX3D_SAMPLER(6) uniform sampler2D u_source6;
GFX3D_SAMPLER(7) uniform sampler2D u_source7;
GFX3D_SAMPLER(8) uniform usampler2D u_residual; /* 16-bit values, four a texel, row after row */

layout(location = 0) flat in ivec4 v_block;
layout(location = 1) flat in ivec4 v_first;
layout(location = 2) flat in ivec4 v_second;
layout(location = 3) flat in ivec4 v_weights;
layout(location = 4) flat in ivec4 v_values;

layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_written;

/* The byte of red of a source's pixel p. */
int
texel(int source, ivec2 p)
{
    vec4 t;

    switch (source) {
        case 0:
            t = texelFetch(u_source0, p, 0);
            break;
        case 1:
            t = texelFetch(u_source1, p, 0);
            break;
        case 2:
            t = texelFetch(u_source2, p, 0);
            break;
        case 3:
            t = texelFetch(u_source3, p, 0);
            break;
        case 4:
            t = texelFetch(u_source4, p, 0);
            break;
        case 5:
            t = texelFetch(u_source5, p, 0);
            break;
        case 6:
            t = texelFetch(u_source6, p, 0);
            break;
        default:
            t = texelFetch(u_source7, p, 0);
            break;
    }
    return int(t.r * 255.0 + 0.5);
}

/* A prediction (source, x, y, rows apart) at the block's pixel i, j: its texel, and the next along x, along y and
   both weighed in by wx and wy of 256, in one sum rounded once. */
int
predicted(ivec4 from, int wx, int wy, int i, int j)
{
    ivec2 p   = ivec2(from.y + i, from.z + from.w * j);
    int   t00 = texel(from.x, p);
    int   t10 = (wx != 0) ? texel(from.x, p + ivec2(1, 0)) : 0;
    int   t01 = (wy != 0) ? texel(from.x, p + ivec2(0, from.w)) : 0;
    int   t11 = ((wx != 0) && (wy != 0)) ? texel(from.x, p + ivec2(1, from.w)) : 0;

    return (t00 * (256 - wx) * (256 - wy) + t10 * wx * (256 - wy) + t01 * (256 - wx) * wy + t11 * wx * wy + 32768) >> 16;
}

/* Residual value n, signed. */
int
residual(int n)
{
    int   width = textureSize(u_residual, 0).x;
    int   t     = n >> 2;
    uvec4 four  = texelFetch(u_residual, ivec2(t % width, t / width), 0);
    int   value = int(four[n & 3]);

    return (value >= 32768) ? (value - 65536) : value;
}

void
main()
{
    ivec2 p    = ivec2(gl_FragCoord.xy);
    int   rows = p.y - v_block.y;
    int   i    = p.x - v_block.x;
    int   j    = rows / v_block.z;
    int   mode = v_block.w;
    int   value;

    if ((rows % v_block.z) != 0)
        discard; /* a row between the block's */
    value = ((mode & SH_MC_SAMPLED) != 0) ? predicted(v_first, v_weights.x, v_weights.y, i, j) : v_values.x;
    if ((mode & SH_MC_AVERAGED) != 0)
        value = (value + predicted(v_second, v_weights.z, v_weights.w, i, j) + v_values.y) >> 1;
    if ((mode & SH_MC_RESIDUAL) != 0)
        value = clamp(value + residual(v_values.z + j * v_values.w + i), 0, 255);
    o_color   = vec4(vec3(float(value) / 255.0), 1.0);
    o_written = vec4(1.0);
}
