/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the codes the shaders take, which C and
 *          GLSL both include. gfx3d_vulkan.c checks them against the
 *          enums of gfx3d.h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_SHADER_H
#define VIDEO_GFX3D_SHADER_H

#define SH_FN_REPLACE        0
#define SH_FN_MODULATE       1
#define SH_FN_DECAL          3
#define SH_FN_DECAL_ALPHA    4
#define SH_FN_ADD            5

#define SH_MASK_OFF          0
#define SH_MASK_CUT          1
#define SH_MASK_EDGE         2
#define SH_MASK_MSB          3

#define SH_ALPHA_TEXEL       1
#define SH_ALPHA_DIFFUSE     2

#define SH_FILTER_NEAREST    0
#define SH_FILTER_DISCARD    2

#define SH_MIP_NONE          0
#define SH_MIP_NEAREST       1
#define SH_MIP_FLOOR         3

#define SH_WRAP_MIRROR       1
#define SH_WRAP_CLAMP        2

#define SH_CMP_NEVER         0
#define SH_CMP_LESS          1
#define SH_CMP_EQUAL         2
#define SH_CMP_LESS_EQUAL    3
#define SH_CMP_GREATER       4
#define SH_CMP_NOT_EQUAL     5
#define SH_CMP_GREATER_EQUAL 6

/* What the shader makes of its alpha before the blend. */
#define SH_ALPHA_OUT_KEEP   0
#define SH_ALPHA_OUT_ONE    1
#define SH_ALPHA_OUT_INVERT 2

/* How a target format keeps red, green and blue. */
#define SH_MIX_CHANNELS  0
#define SH_MIX_LUMA      1 /* one value of their weighted sum */
#define SH_MIX_INTENSITY 2 /* one value taken from red */

#endif /*VIDEO_GFX3D_SHADER_H*/
