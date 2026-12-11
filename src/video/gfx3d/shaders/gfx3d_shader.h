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
#define SH_WRAP_MIRROR_COMPLEMENT 4
#define SH_WRAP_MIRROR_ONCE  5
#define SH_WRAP_MIRROR_ONCE_BORDER 6
#define SH_WRAP_CLAMP_GL     7
#define SH_WRAP_MIRROR_ONCE_GL 8

#define SH_TEXEL_LIMIT       (1 << 30) /* a texel coordinate held past it */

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
#define SH_SOURCE_LOD_FRACTION  11
#define SH_SOURCE_FOG           12
#define SH_SOURCE_DETAIL        13

#define SH_PRODUCT_ROUND        0
#define SH_PRODUCT_SHIFT        1
#define SH_PRODUCT_TRUNCATE     2

#define SH_PARITY_ANY           0
#define SH_PARITY_ODD           1
#define SH_PARITY_EVEN          2

#define SH_FLIP_NEVER           0
#define SH_FLIP_ODD             1
#define SH_FLIP_EVEN            2

#define SH_DEPTH_Z              0
#define SH_DEPTH_W_FLOAT16      1
#define SH_DEPTH_W_FLOAT        2
#define SH_DEPTH_W_FIXED        3

/* A draw's dither in one int: on, by the 2x2 matrix, spread over the destination's whole range. */
#define SH_DITHER_ON         1
#define SH_DITHER_2X2        2
#define SH_DITHER_FULL_RANGE 4

/* A combine of a unit in one int: its operands a, b, c and d from bit 0, SH_OPERAND_BITS each, then invert, the
   2-bit scale and signed_add. An operand is its source in 4 bits, then alpha and complement. */
#define SH_OPERAND_BITS       6
#define SH_OPERAND_ALPHA      4
#define SH_OPERAND_COMPLEMENT 5
#define SH_UNIT_INVERT        24
#define SH_UNIT_SCALE         25
#define SH_UNIT_SIGNED_ADD    27

/* The register combiner (gfx3d_rc_* of gfx3d.h). An input in 8 bits: its register in 4, its alpha bit, then its
   mapping in 3; a half's four from bit 0, 8 bits each. A half's outputs in one int: its ab, cd and sum registers, 4
   bits each, then ab_dot, cd_dot, mux, the 2-bit scale, bias and the combiner's mux_lsb. */
#define SH_RC_ZERO                  0
#define SH_RC_CONSTANT0             1
#define SH_RC_CONSTANT1             2
#define SH_RC_FOG                   3
#define SH_RC_PRIMARY               4
#define SH_RC_SECONDARY             5
#define SH_RC_TEXTURE0              6
#define SH_RC_TEXTURE1              7
#define SH_RC_SPARE0                8
#define SH_RC_SPARE1                9
#define SH_RC_SPARE0_PLUS_SECONDARY 10
#define SH_RC_E_TIMES_F             11
#define SH_RC_TEXTURE2              12
#define SH_RC_CONSTANT2             13
#define SH_RC_REGISTERS             14

#define SH_RC_UNSIGNED_IDENTITY     0
#define SH_RC_UNSIGNED_INVERT       1
#define SH_RC_EXPAND_NORMAL         2
#define SH_RC_EXPAND_NEGATE         3
#define SH_RC_HALF_BIAS_NORMAL      4
#define SH_RC_HALF_BIAS_NEGATE      5
#define SH_RC_SIGNED_IDENTITY       6
#define SH_RC_SIGNED_NEGATE         7

#define SH_RC_SCALE_ONE             0
#define SH_RC_SCALE_TWO             1
#define SH_RC_SCALE_FOUR            2
#define SH_RC_SCALE_HALF            3

#define SH_RC_UNSIGNED              1 /* the precision that holds a stage's outputs to 0 to 1 */

#define SH_RC_INPUT_ALPHA           4
#define SH_RC_INPUT_MAPPING         5
#define SH_RC_OUT_CD                4
#define SH_RC_OUT_SUM               8
#define SH_RC_AB_DOT                12
#define SH_RC_CD_DOT                13
#define SH_RC_MUX                   14
#define SH_RC_SCALE                 15
#define SH_RC_BIAS                  17
#define SH_RC_MUX_LSB               18
#define SH_RC_CLAMP_SUM             24 /* in the final stage's e, f and g */

#define SH_RC_STAGES                3

#define SH_MAX_TEXTURES    2
#define SH_MAX_CLIP_RECTS  8
#define SH_COMBINE_KEYS             2
#define SH_MAX_PAGES       16 /* the pages of the texture atlas */

/* What the shader makes of its alpha before the blend. */
/* gfx3d_color_op_t */
#define SH_COLOR_AS_IS        0
#define SH_COLOR_INVERT       1
#define SH_COLOR_INVERT_ALPHA 2
#define SH_COLOR_OPAQUE       3

#define SH_ALPHA_OUT_KEEP   0
#define SH_ALPHA_OUT_ONE    1
#define SH_ALPHA_OUT_INVERT 2

/* gfx3d_dest_alpha_t */
#define SH_DEST_ALPHA_RESULT  0
#define SH_DEST_ALPHA_ZERO    1
#define SH_DEST_ALPHA_ONE     2
#define SH_DEST_ALPHA_SRC     3
#define SH_DEST_ALPHA_INV_SRC 4
#define SH_DEST_ALPHA_DST     5
#define SH_DEST_ALPHA_INV_DST 6
#define SH_DEST_ALPHA_ADD     7

/* gfx3d_blend_t and gfx3d_blend_op_t, for a blend in the shader */
#define SH_BLEND_ZERO                0
#define SH_BLEND_ONE                 1
#define SH_BLEND_SRC_COLOR           2
#define SH_BLEND_INV_SRC_COLOR       3
#define SH_BLEND_SRC_ALPHA           4
#define SH_BLEND_INV_SRC_ALPHA       5
#define SH_BLEND_DST_ALPHA           6
#define SH_BLEND_INV_DST_ALPHA       7
#define SH_BLEND_DST_COLOR           8
#define SH_BLEND_INV_DST_COLOR       9
#define SH_BLEND_SRC_ALPHA_SATURATE  10
#define SH_BLEND_PREFOG_COLOR        11
#define SH_BLEND_CONST_COLOR         12
#define SH_BLEND_INV_CONST_COLOR     13
#define SH_BLEND_CONST_ALPHA         14
#define SH_BLEND_INV_CONST_ALPHA     15
#define SH_BLEND_OP_ADD              0
#define SH_BLEND_OP_SUBTRACT         1
#define SH_BLEND_OP_REVERSE_SUBTRACT 2
#define SH_BLEND_OP_MIN              3
#define SH_BLEND_OP_MAX              4
#define SH_BLEND_OP_ADD_SIGNED       5 /* the shader's blend alone */
#define SH_BLEND_OP_REVERSE_SUBTRACT_SIGNED 6

/* How a target format keeps red, green and blue. */
#define SH_MIX_CHANNELS  0
#define SH_MIX_LUMA      1 /* one value of their weighted sum */
#define SH_MIX_INTENSITY 2 /* one value taken from red */

/* What a block of motion compensation holds (gfx3d_mc.frag). */
#define SH_MC_SAMPLED  1 /* its first prediction from a source; else a constant */
#define SH_MC_AVERAGED 2 /* a second prediction averaged in */
#define SH_MC_RESIDUAL 4 /* a residual added, held to 0 to 255 */

#endif /*VIDEO_GFX3D_SHADER_H*/
