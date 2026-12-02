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

#define GFX3D_VERTEX
#include "gfx3d_draw.glsl"

layout(location = 0) in vec4 a_position; /* x, y in pixels, z, w */
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec4 a_specular; /* specular r g b, fog */
layout(location = 3) in vec3 a_coord0;   /* s*w, t*w, w of stage 0 */
layout(location = 4) in vec3 a_coord1;
layout(location = 5) in vec4 a_texture0; /* where stage 0's texture lies in its page */
layout(location = 6) in vec4 a_texture1;

layout(location = 0) noperspective out vec4 v_color;
layout(location = 1) noperspective out vec4 v_specular;
layout(location = 2) noperspective out vec3 v_coord0;
layout(location = 3) noperspective out vec3 v_coord1;
layout(location = 4) noperspective out float v_depth;
layout(location = 5) flat out vec4 v_flat_color;
layout(location = 6) flat out vec4 v_flat_specular;
layout(location = 7) flat out ivec4 v_texture0;
layout(location = 8) flat out ivec4 v_texture1;
layout(location = 9) noperspective out float v_w;

void
main()
{
    v_texture0      = ivec4(a_texture0);
    v_texture1      = ivec4(a_texture1);
    v_color         = a_color;
    v_flat_color    = a_color;
    v_specular      = a_specular;
    v_flat_specular = a_specular;
    v_coord0        = a_coord0;
    v_coord1        = a_coord1;
    v_depth         = a_position.z;
    v_w             = a_position.w;
    gl_Position     = vec4(a_position.xy * (2.0 / u.size) - 1.0, 0.0, 1.0) * vec4(1.0, u.y_dir, 1.0, 1.0);
}
