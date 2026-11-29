/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the vertex shader of a clear of part of an
 *          image, which draws the rectangle in two triangles.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#define GFX3D_VERTEX
#include "gfx3d_clear.glsl"

void
main()
{
    const vec2 corners[6] = vec2[6](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    const vec2 corner     = corners[gl_VertexIndex];

    gl_Position = vec4(mix(c.rect.x, c.rect.z, corner.x), mix(c.rect.y, c.rect.w, corner.y), 0.0, 1.0);
}
