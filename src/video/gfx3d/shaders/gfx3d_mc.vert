/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the vertex shader of motion compensation.
 *          Each block is a rectangle of two triangles, every vertex of
 *          them carrying the block, in the triangle shaders' vertex
 *          layout (GFX3D_VERTEX_FLOATS floats, whole numbers each), which
 *          it hands the fragment shader as it is.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#define GFX3D_VERTEX
#include "gfx3d_mc.glsl"

layout(location = 0) in vec4 a_place;  /* x, y in pixels; the block's first pixel x and y */
layout(location = 1) in vec4 a_block;  /* the rows of its rows apart, what it holds (SH_MC_*), its constant, the
                                          second prediction's rounding */
layout(location = 2) in vec4 a_first;  /* the first prediction's source, x and y of its first texel, its rows apart */
layout(location = 3) in vec3 a_weight; /* its weights of 256 along x and y */
layout(location = 4) in vec3 a_weight2;
layout(location = 5) in vec4 a_second;
layout(location = 6) in vec4 a_residual; /* the block's first residual value and the values a row */

layout(location = 0) flat out ivec4 v_block; /* the first pixel x and y, the rows apart, what it holds */
layout(location = 1) flat out ivec4 v_first;
layout(location = 2) flat out ivec4 v_second;
layout(location = 3) flat out ivec4 v_weights; /* the first's along x and y, the second's */
layout(location = 4) flat out ivec4 v_values;  /* the constant, the rounding, the residual's first and a row */

void
main()
{
    v_block     = ivec4(a_place.zw, a_block.xy);
    v_first     = ivec4(a_first);
    v_second    = ivec4(a_second);
    v_weights   = ivec4(a_weight.xy, a_weight2.xy);
    v_values    = ivec4(a_block.zw, a_residual.xy);
    gl_Position = vec4(a_place.xy * (2.0 / m.size) - 1.0, 0.0, 1.0) * vec4(1.0, m.y_dir, 1.0, 1.0);
}
