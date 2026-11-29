/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the draw shaders share, the draw's
 *          parameters as gfx3d_vk_draw_t in gfx3d_vulkan.c lays them out.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gfx3d_shader.h"

layout(std140, set = 0, binding = 0) uniform Draw {
    ivec4 target_bits; /* r g b a kept by the target format, 0 for a channel that reads as 255 */
    ivec4 dither_bits; /* r g b */
    ivec4 fog_color;   /* r g b */
    ivec4 sampling;    /* wrap s, wrap t, magnification, minification */
    vec2  size;        /* of the GPU copy, in pixels */
    int   target_mix;
    int   gouraud;
    int   textured;
    int   function;
    int   alpha_mask;
    int   diffuse_texel;
    int   mip;
    int   derive_lod;
    int   fixed_lod;
    float lod;
    float lod_bias;
    int   weight_bits; /* bilinear: 0 lerps twice at 8 bits, else one sum of four with this many fraction bits */
    int   specular;
    int   fog;
    int   alpha_test;
    int   alpha_func;
    int   alpha_ref;
    int   alpha_test_input;
    int   alpha_out;
    int   dither;
    int   round_half;
    int   quantize;
    float depth_scale; /* 2^depth_bits */
    float depth_unit;  /* 2^-depth_bits */
    int   depth_max;
}
u;
