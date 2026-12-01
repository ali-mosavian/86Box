/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the clear shaders share, the clear as
 *          clear_t in gfx3d_sdl_gpu.c lays it out.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gfx3d_layout.glsl"

GFX3D_UNIFORMS uniform Clear {
    vec4 rect;  /* left, top, right, bottom in clip space */
    vec4 value; /* red, green, blue, alpha, or depth and stencil; for depth and stencil moving through a texture,
                   the rectangle's first pixel and the stencil bit */
}
c;
