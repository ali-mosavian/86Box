/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the fragment shader that reads the depth
 *          of a depth and stencil image back as its bits, which no copy
 *          from one reaches on SDL_gpu.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_clear.glsl"

GFX3D_SAMPLER(0) uniform sampler2D u_depth;

layout(location = 0) out uint o_bits;

void
main()
{
    /* the pixel of the image at the rectangle's first pixel, x and y of the value, past this one's */
    o_bits = floatBitsToUint(texelFetch(u_depth, ivec2(gl_FragCoord.xy + c.value.xy), 0).r);
}
