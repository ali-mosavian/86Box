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
#define SH_WRAP_BORDER       3

#define SH_CMP_NEVER         0
#define SH_CMP_LESS          1
#define SH_CMP_EQUAL         2
#define SH_CMP_LESS_EQUAL    3
#define SH_CMP_GREATER       4
#define SH_CMP_NOT_EQUAL     5
#define SH_CMP_GREATER_EQUAL 6

#define SH_SOURCE_ZERO          0
#define SH_SOURCE_ITERATED      1
#define SH_SOURCE_COLOR0        2
#define SH_SOURCE_COLOR1        3
#define SH_SOURCE_TEXEL         4
#define SH_SOURCE_NEXT_STAGE    5
#define SH_SOURCE_TEXTURE       6
#define SH_SOURCE_DEPTH         7
#define SH_SOURCE_SELECTED      8
#define SH_SOURCE_COLOR         9
#define SH_SOURCE_FOG_COLOR     10

#define SH_FACTOR_ZERO          0
#define SH_FACTOR_LOCAL         1
#define SH_FACTOR_OTHER_ALPHA   2
#define SH_FACTOR_LOCAL_ALPHA   3
#define SH_FACTOR_TEXTURE_ALPHA 4
#define SH_FACTOR_TEXTURE       5
#define SH_FACTOR_LOD_FRACTION  6
#define SH_FACTOR_FOG           7

#define SH_ADD_NONE             0
#define SH_ADD_LOCAL            1
#define SH_ADD_LOCAL_ALPHA      2

#define SH_PRODUCT_ROUND        0
#define SH_PRODUCT_SHIFT        1

#define SH_PARITY_ANY           0
#define SH_PARITY_ODD           1
#define SH_PARITY_EVEN          2

#define SH_FLIP_NEVER           0
#define SH_FLIP_ODD             1
#define SH_FLIP_EVEN            2

/* A combine of a unit in one int: other, local and factor 4 bits each from bit 0, add 2 bits, then a flag each. */
#define SH_UNIT_LOCAL      4
#define SH_UNIT_FACTOR     8
#define SH_UNIT_ADD        12
#define SH_UNIT_ZERO_OTHER 14
#define SH_UNIT_SUB_LOCAL  15
#define SH_UNIT_ONE_MINUS  16
#define SH_UNIT_INVERT     17

#define SH_MAX_TEXTURES    2
#define SH_MAX_CLIP_RECTS  4
#define SH_MAX_PAGES       16 /* the pages of the texture atlas */

/* What the shader makes of its alpha before the blend. */
#define SH_ALPHA_OUT_KEEP   0
#define SH_ALPHA_OUT_ONE    1
#define SH_ALPHA_OUT_INVERT 2

/* How a target format keeps red, green and blue. */
#define SH_MIX_CHANNELS  0
#define SH_MIX_LUMA      1 /* one value of their weighted sum */
#define SH_MIX_INTENSITY 2 /* one value taken from red */

#endif /*VIDEO_GFX3D_SHADER_H*/
