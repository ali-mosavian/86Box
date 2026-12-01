/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the fragment shader that puts uploaded
 *          depth and stencil into a depth and stencil image, which no
 *          copy into one reaches on SDL_gpu: the depth, its stencil
 *          zeroed, then each stencil bit where it is set.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_clear.glsl"

/* the pixels as upload takes them from the rectangle's first: the depth's bits, the stencil in the low byte */
GFX3D_SAMPLER(0) uniform usampler2D u_pixels;

void
main()
{
    uvec2 p = texelFetch(u_pixels, ivec2(gl_FragCoord.xy - c.value.xy), 0).rg;

    /* z, the stencil bit a pass sets, or below 0 for the depth */
    if ((c.value.z >= 0.0) && (((p.y >> uint(c.value.z)) & 1u) == 0u))
        discard;
    gl_FragDepth = uintBitsToFloat(p.x);
}
