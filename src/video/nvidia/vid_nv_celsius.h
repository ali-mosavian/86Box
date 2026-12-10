/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV10 and NV15 Celsius (class 56h/96h) method offsets
 *          and values. Also the PGRAPH registers and PIPE words that hold
 *          Celsius state.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_CELSIUS_H
#define VIDEO_NV_CELSIUS_H

/* Methods, from the subchannel's base, named as Mesa's nv10_3d.xml.h (NV11_3D_ there is NV15_3D_ here: class 96h
   alone). DMA_TEXTURE0 and 1 are NV4_GRAPH_DMA_A and B; the vertex array draw methods and VTXBUF_DATA are in
   vid_nv_regs.h. */
#define NV10_3D_WARNING                     0x108u
#define NV10_3D_SYNC                        0x110u
#define NV15_3D_UNK0114                     0x114u
#define NV10_3D_DMA_VTXBUF                  0x18cu
#define NV10_3D_DMA_STATE                   0x190u
#define NV10_3D_DMA_COLOR                   0x194u
#define NV10_3D_DMA_ZETA                    0x198u
#define NV10_3D_RT_HORIZ                    0x200u
#define NV10_3D_RT_VERT                     0x204u
#define NV10_3D_RT_FORMAT                   0x208u
#define NV10_3D_RT_PITCH                    0x20cu
#define NV10_3D_COLOR_OFFSET                0x210u
#define NV10_3D_ZETA_OFFSET                 0x214u
#define NV10_3D_TEX_OFFSET                  0x218u /* the first texture method: OFFSET to PALETTE_OFFSET, the two units interleaved */
#define NV10_3D_TEX_END                     0x258u
#define NV10_3D_RC_IN_ALPHA                 0x260u /* the first combiner method, to RC_FINAL1 */
#define NV10_3D_RC_END                      0x290u
#define NV10_3D_CONFIG                      0x290u /* rnndb UNK0290 */
#define NV10_3D_LIGHT_MODEL                 0x294u
#define NV10_3D_COLOR_MATERIAL              0x298u
#define NV10_3D_FOG_MODE                    0x29cu
#define NV10_3D_FOG_COORD                   0x2a0u
#define NV10_3D_FOG_ENABLE                  0x2a4u
#define NV10_3D_FOG_COLOR                   0x2a8u
#define NV10_3D_TEX_COLOR_KEY(i)            (0x2acu + 4u * (i))
#define NV10_3D_VIEWPORT_CLIP_MODE          0x2b4u
#define NV10_3D_VIEWPORT_CLIP_HORIZ         0x2c0u /* eight HORIZ, then eight VERT */
#define NV10_3D_VIEWPORT_CLIP_END           0x300u
#define NV10_3D_ALPHA_FUNC_ENABLE           0x300u
#define NV10_3D_BLEND_FUNC_ENABLE           0x304u
#define NV10_3D_CULL_FACE_ENABLE            0x308u
#define NV10_3D_DEPTH_TEST_ENABLE           0x30cu
#define NV10_3D_DITHER_ENABLE               0x310u
#define NV10_3D_LIGHTING_ENABLE             0x314u
#define NV10_3D_POINT_PARAMETERS_ENABLE     0x318u
#define NV10_3D_POINT_SMOOTH_ENABLE         0x31cu
#define NV10_3D_LINE_SMOOTH_ENABLE          0x320u
#define NV10_3D_POLYGON_SMOOTH_ENABLE       0x324u
#define NV10_3D_VERTEX_WEIGHT_ENABLE        0x328u
#define NV10_3D_STENCIL_ENABLE              0x32cu
#define NV10_3D_POLYGON_OFFSET_POINT_ENABLE 0x330u
#define NV10_3D_POLYGON_OFFSET_LINE_ENABLE  0x334u
#define NV10_3D_POLYGON_OFFSET_FILL_ENABLE  0x338u
#define NV10_3D_ALPHA_FUNC_FUNC             0x33cu
#define NV10_3D_ALPHA_FUNC_REF              0x340u
#define NV10_3D_BLEND_FUNC_SRC              0x344u
#define NV10_3D_BLEND_FUNC_DST              0x348u
#define NV10_3D_BLEND_COLOR                 0x34cu
#define NV10_3D_BLEND_EQUATION              0x350u
#define NV10_3D_DEPTH_FUNC                  0x354u
#define NV10_3D_COLOR_MASK                  0x358u
#define NV10_3D_DEPTH_WRITE_ENABLE          0x35cu
#define NV10_3D_STENCIL_MASK                0x360u /* the first stencil method, to STENCIL_OP_ZPASS */
#define NV10_3D_STENCIL_FUNC_FUNC           0x364u
#define NV10_3D_STENCIL_FUNC_REF            0x368u
#define NV10_3D_STENCIL_OP_FAIL             0x370u
#define NV10_3D_STENCIL_OP_ZPASS            0x378u
#define NV10_3D_SHADE_MODEL                 0x37cu
#define NV10_3D_LINE_WIDTH                  0x380u
#define NV10_3D_POLYGON_OFFSET_FACTOR       0x384u
#define NV10_3D_POLYGON_OFFSET_UNITS        0x388u
#define NV10_3D_POLYGON_MODE_FRONT          0x38cu
#define NV10_3D_POLYGON_MODE_BACK           0x390u
#define NV10_3D_POLYGON_MODE_POINT          0x1b00u
#define NV10_3D_POLYGON_MODE_LINE           0x1b01u
#define NV10_3D_POLYGON_MODE_FILL           0x1b02u
#define NV10_3D_DEPTH_RANGE_NEAR            0x394u
#define NV10_3D_DEPTH_RANGE_FAR             0x398u
#define NV10_3D_CULL_FACE                   0x39cu
#define NV10_3D_FRONT_FACE                  0x3a0u
#define NV10_3D_NORMALIZE_ENABLE            0x3a4u
#define NV10_3D_MATERIAL_FACTOR_R           0x3a8u
#define NV10_3D_MATERIAL_FACTOR_A           0x3b4u
#define NV10_3D_SEPARATE_SPECULAR_ENABLE    0x3b8u
#define NV10_3D_ENABLED_LIGHTS              0x3bcu
#define NV10_3D_TEX_GEN_MODE                0x3c0u /* S, T, R, Q of unit 0, then unit 1 */
#define NV10_3D_TEX_GEN_MODE_END            0x3e0u
#define NV10_3D_TEX_MATRIX_ENABLE(i)        (0x3e0u + 4u * (i))
#define NV10_3D_VIEW_MATRIX_ENABLE          0x3e8u
#define NV10_3D_POINT_SIZE                  0x3ecu
#define NV10_3D_UNK03F0                     0x3f0u
#define NV10_3D_PROVOKING_VERTEX            0x3f4u
#define NV10_3D_UNK03F8                     0x3f8u
#define NV10_3D_MODELVIEW_MATRIX            0x400u /* modelview 0 and 1, then their inverses from 480h */
#define NV10_3D_PROJECTION_MATRIX           0x500u
#define NV10_3D_PROJECTION_MATRIX_END       0x540u
#define NV10_3D_TEX_MATRIX                  0x540u /* unit 0, then unit 1 */
#define NV10_3D_TEX_MATRIX_END              0x5c0u
#define NV10_3D_TEX_GEN_COEFF               0x600u /* the S, T, R and Q planes of unit 0, then unit 1 */
#define NV10_3D_TEX_GEN_COEFF_END           0x680u
#define NV10_3D_FOG_COEFF(i)                (0x680u + 4u * (i))
#define NV10_3D_FOG_PLANE                   0x68cu
#define NV10_3D_FOG_PLANE_END               0x69cu
#define NV10_3D_MATERIAL_SHININESS          0x6a0u
#define NV10_3D_MATERIAL_SHININESS_END      0x6b8u
#define NV10_3D_LIGHT_MODEL_AMBIENT_R       0x6c4u
#define NV10_3D_LIGHT_MODEL_AMBIENT_B       0x6ccu
#define NV10_3D_VIEWPORT_TRANSLATE          0x6e8u
#define NV10_3D_VIEWPORT_TRANSLATE_END      0x6f8u
#define NV10_3D_POINT_PARAMETER(i)          (0x6f8u + 4u * (i))
#define NV10_3D_LIGHT_EYE_POSITION          0x718u
#define NV10_3D_LIGHT_EYE_POSITION_END      0x728u
#define NV10_3D_LIGHT                       0x800u /* eight lights, 80h apart */
#define NV10_3D_LIGHT_END                   0xc00u

/* Offsets of a light's methods from its 80h, as rnndb's LIGHT stripe; AMBIENT is at 0. */
#define NV10_3D_LIGHT_DIFFUSE         0x0cu
#define NV10_3D_LIGHT_SPECULAR        0x18u
#define NV10_3D_LIGHT_LOCAL_RANGE     0x24u
#define NV10_3D_LIGHT_HALF_VECTOR     0x28u
#define NV10_3D_LIGHT_DIRECTION       0x34u
#define NV10_3D_LIGHT_SPOT_CUTOFF     0x40u
#define NV10_3D_LIGHT_SPOT_DIRECTION  0x4cu /* SPOT_CUTOFF words 3 to 6 */
#define NV10_3D_LIGHT_POSITION        0x5cu
#define NV10_3D_LIGHT_ATTENUATION     0x68u
#define NV10_3D_LIGHT_ATTENUATION_END 0x74u

#define NV10_3D_VERTEX_POS_3F_X       0xc00u
#define NV10_3D_VERTEX_POS_3F_Z       0xc08u
#define NV10_3D_VERTEX_POS_3I_XY      0xc10u
#define NV10_3D_VERTEX_POS_3I_Z       0xc14u
#define NV10_3D_VERTEX_POS_4F_X       0xc18u
#define NV10_3D_VERTEX_POS_4F_W       0xc24u
#define NV10_3D_VERTEX_POS_4I_XY      0xc28u
#define NV10_3D_VERTEX_POS_4I_ZW      0xc2cu
#define NV10_3D_VERTEX_NOR_3F_X       0xc30u
#define NV10_3D_VERTEX_NOR_3F_Z       0xc38u
#define NV10_3D_VERTEX_NOR_3I_XY      0xc40u /* rnndb's offset; Mesa's 0C30h is wrong */
#define NV10_3D_VERTEX_NOR_3I_Z       0xc44u
#define NV10_3D_VERTEX_COL_4F_R       0xc50u
#define NV10_3D_VERTEX_COL_3F_B       0xc68u
#define NV10_3D_VERTEX_COL_4I         0xc6cu
#define NV10_3D_VERTEX_COL2_4F_R      0xc70u /* absent from rnndb */
#define NV10_3D_VERTEX_COL2_3F_B      0xc88u
#define NV10_3D_VERTEX_COL2_3I        0xc8cu
#define NV10_3D_VERTEX_TX0_2F_S       0xc90u
#define NV10_3D_VERTEX_TX0_2F_T       0xc94u
#define NV10_3D_VERTEX_TX0_2I         0xc98u
#define NV10_3D_VERTEX_TX0_4F_S       0xca0u
#define NV10_3D_VERTEX_TX0_4F_Q       0xcacu
#define NV10_3D_VERTEX_TX0_4I_ST      0xcb0u
#define NV10_3D_VERTEX_TX0_4I_RQ      0xcb4u
#define NV10_3D_VERTEX_TX1_2F_S       0xcb8u
#define NV10_3D_VERTEX_TX1_2F_T       0xcbcu
#define NV10_3D_VERTEX_TX1_2I         0xcc0u
#define NV10_3D_VERTEX_TX1_4F_S       0xcc8u
#define NV10_3D_VERTEX_TX1_4F_Q       0xcd4u
#define NV10_3D_VERTEX_TX1_4I_ST      0xcd8u
#define NV10_3D_VERTEX_TX1_4I_RQ      0xcdcu
#define NV10_3D_VERTEX_FOG_1F         0xce0u
#define NV10_3D_VERTEX_WGH_1F         0xce4u
#define NV10_3D_EDGEFLAG_ENABLE       0xcecu
#define NV10_3D_VTXBUF_VALIDATE       0xcf0u
#define NV10_3D_UNK0CF4               0xcf4u
#define NV10_3D_XF_NOP                0xcf8u /* envytools' name */
#define NV10_3D_XF_SYNC               0xcfcu /* envytools' name */
#define NV10_3D_VTXBUF_OFFSET         0xd00u /* OFFSET and FMT of arrays 0 to 7 */
#define NV10_3D_VTXBUF_END            0xd40u
#define NV15_3D_COLOR_LOGIC_OP_ENABLE 0xd40u
#define NV15_3D_COLOR_LOGIC_OP_OP     0xd44u

/* BEGIN_END, the same command before each range of draw methods (envytools' draw_idx16, draw_idx32, draw_arrays
   and draw_inline). */
#define NV10_3D_VERTEX_BEGIN_END             0xdfcu
#define NV10_3D_VTXBUF_ELEMENT_U32_BEGIN_END 0x10fcu
#define NV10_3D_VTXBUF_BEGIN_END             0x13fcu
#define NV10_3D_VTXBUF_DATA_BEGIN_END        0x17fcu

/* TEX_FORMAT's FORMAT field, bits 11:7, unshifted (Mesa shifts its values into place). */
#define NV10_3D_TEX_FORMAT_CUBE_MAP             0x4u
#define NV10_3D_TEX_FORMAT_FORMAT_INDEX8        0xbu
#define NV10_3D_TEX_FORMAT_FORMAT_DXT1          0xcu
#define NV10_3D_TEX_FORMAT_FORMAT_DXT3          0xeu
#define NV10_3D_TEX_FORMAT_FORMAT_DXT5          0xfu
#define NV10_3D_TEX_FORMAT_FORMAT_A1R5G5B5_RECT 0x10u /* the first rectangle format */
#define NV10_3D_TEX_FORMAT_FORMAT_R5G6B5_RECT   0x11u
#define NV10_3D_TEX_FORMAT_FORMAT_A8R8G8B8_RECT 0x12u
#define NV10_3D_TEX_FORMAT_FORMAT_I8_RECT       0x13u

/* The GL values the methods take. STENCIL_OP_ZFAIL and STENCIL_OP_ZPASS take STENCIL_OP_FAIL's, BLEND_FUNC_DST
   BLEND_FUNC_SRC's. */
#define NV10_3D_BLEND_FUNC_SRC_SRC_COLOR                0x300u
#define NV10_3D_BLEND_FUNC_SRC_SRC_ALPHA_SATURATE       0x308u
#define NV10_3D_BLEND_FUNC_SRC_CONSTANT_COLOR           0x8001u
#define NV10_3D_BLEND_FUNC_SRC_ONE_MINUS_CONSTANT_ALPHA 0x8004u
#define NV10_3D_BLEND_EQUATION_FUNC_ADD                 0x8006u
#define NV10_3D_FUNC_NEVER                              0x200u /* the first of the eight compare functions */
#define NV10_3D_STENCIL_OP_FAIL_KEEP                    0x1e00u
#define NV10_3D_STENCIL_OP_FAIL_INVERT                  0x150au
#define NV10_3D_STENCIL_OP_FAIL_REPLACE                 0x1e01u
#define NV10_3D_STENCIL_OP_FAIL_INCR                    0x1e02u
#define NV10_3D_STENCIL_OP_FAIL_DECR                    0x1e03u
#define NV10_3D_STENCIL_OP_FAIL_INCR_WRAP               0x8507u
#define NV10_3D_STENCIL_OP_FAIL_DECR_WRAP               0x8508u
#define NV10_3D_SHADE_MODEL_FLAT                        0x1d00u
#define NV10_3D_CULL_FACE_FRONT                         0x404u
#define NV10_3D_CULL_FACE_BACK                          0x405u
#define NV10_3D_CULL_FACE_FRONT_AND_BACK                0x408u
#define NV10_3D_FRONT_FACE_CW                           0x900u
#define NV10_3D_FRONT_FACE_CCW                          0x901u
#define NV10_3D_FOG_MODE_EXP                            0x800u
#define NV10_3D_GL_EXP2                                 0x801u
#define NV10_3D_FOG_MODE_EXP_ABS                        0x802u
#define NV10_3D_FOG_MODE_EXP2                           0x803u /* rnndb's name; it is GL's EXP2 with the absolute value, as EXP_ABS is EXP's */
#define NV10_3D_FOG_MODE_LINEAR                         0x2601u
#define NV10_3D_TEX_GEN_MODE_EYE_LINEAR                 0x2400u
#define NV10_3D_TEX_GEN_MODE_OBJECT_LINEAR              0x2401u
#define NV10_3D_TEX_GEN_MODE_SPHERE_MAP                 0x2402u
#define NV10_3D_TEX_GEN_MODE_NORMAL_MAP                 0x8511u
#define NV10_3D_TEX_GEN_MODE_REFLECTION_MAP             0x8512u
#define NV10_3D_TEX_GEN_MODE_EMBOSS_MAP                 0x855fu /* NV_texgen_emboss; taken, not modelled */
#define NV15_3D_COLOR_LOGIC_OP_OP_CLEAR                 0x1500u /* the first of GL's sixteen logic ops */

/* PGRAPH registers that hold Celsius state, from 400000h. */
#define NV10_PGRAPH_TARGET_CLIP        0x550u /* XMIN, YMIN, XMAX, YMAX: RT_HORIZ and RT_VERT */
#define NV10_PGRAPH_TARGET_CLIP_END    0x560u
#define NV10_PGRAPH_TEX_OFFSET         0xe00u /* the texture words, the two units interleaved */
#define NV10_PGRAPH_TEX_END            0xe40u
#define NV10_PGRAPH_COMBINER0_IN_ALPHA 0xe40u /* the first combiner word */
#define NV10_PGRAPH_COMBINER_END       0xe70u
#define NV10_PGRAPH_CONFIG_A           0xe70u /* CONFIG_A, STENCIL_A, STENCIL_B, CONFIG_B */
#define NV10_PGRAPH_BLEND              0xe80u
#define NV10_PGRAPH_BLEND_COLOR        0xe84u
#define NV10_PGRAPH_RASTER             0xe88u /* RASTER, FOG_COLOR, polygon offset, depth range, colour keys, POINT_SIZE */
#define NV10_PGRAPH_BUNDLE_END         0xeacu
#define NV10_PGRAPH_WINDOW_CLIP        0xf00u /* eight horizontal, then eight vertical: VIEWPORT_CLIP_HORIZ and VERT */
#define NV10_PGRAPH_WINDOW_CLIP_END    0xf40u
#define NV10_PGRAPH_XF_MODE_A          0xf40u /* XF mode A, XF mode B, CONFIG_C */
#define NV10_CELSIUS_WINDOW_CLIP_MASK  0x0fff0fffu

/* PIPE words, through PGRAPH's PIPE_ADDRESS and PIPE_DATA. Transform rows are 10h apart from 6400h, light rows from
   6800h; the light scalars SA, SB, SC and SD are 10h apart from 6C00h, 7000h, 7400h and 7800h. */
#define NV10_PIPE_VTXBUF_END        0x40u /* the OFFSET and FMT of the vertex arrays, from 0 */
#define NV10_PIPE_PRIMITIVE         0x40u
#define NV10_PIPE_EDGE_FLAG         0x44u
#define NV10_PIPE_VERTEX_CONTROL    0x48u
#define NV10_PIPE_VERTEX_STATE      0x4cu
#define NV10_PIPE_VERTEX_COMPONENTS 0x653cu /* transform row 13h word 3: the arrays' component counts */
#define NV10_PIPE_PRIMARY           0x4410u /* the current primary colour, then the secondary from 4420h */
#define NV10_PIPE_SECONDARY         0x4420u
#define NV10_PIPE_FOG_PLANE         0x6780u /* row 38h */

#endif
