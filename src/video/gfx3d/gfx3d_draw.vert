/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the draw vertex shader. Positions are in
 *          pixels of the target, which the GPU copy holds from its top
 *          left corner, as Vulkan's clip space does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#version 450

#include "gfx3d_draw.glsl"

layout(location = 0) in vec4 a_position; /* x, y in pixels, z, w */
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec4 a_specular; /* specular r g b, fog */
layout(location = 3) in vec2 a_texcoord;
layout(location = 4) in vec4 a_texture;

layout(location = 0) noperspective out vec4 v_color;
layout(location = 1) noperspective out vec4 v_specular;
layout(location = 2) noperspective out vec4 v_texcoord; /* s, t, w, z */
layout(location = 3) flat out vec4 v_flat_color;
layout(location = 4) flat out vec4 v_flat_specular;
layout(location = 5) flat out ivec4 v_texture;

void
main()
{
    v_texture       = ivec4(a_texture);
    v_color         = a_color;
    v_flat_color    = a_color;
    v_specular      = a_specular;
    v_flat_specular = a_specular;
    v_texcoord      = vec4(a_texcoord, a_position.w, a_position.z);
    gl_Position     = vec4(a_position.xy * (2.0 / u.size) - 1.0, 0.0, 1.0);
}
