/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the motion-compensation shaders
 *          share, the block of uniforms as mc_uniforms_t in gfx3d_gpu.c
 *          lays it out.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gfx3d_shader.h"
#include "gfx3d_layout.glsl"

GFX3D_UNIFORMS uniform Mc {
    vec2  size;  /* of the destination image, in pixels */
    float y_dir; /* -1 where clip space y runs up from the last row */
    float unused;
}
m;
