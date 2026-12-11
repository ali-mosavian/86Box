/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the 3D engine's registers and the
 *          vertices its setup engine hands the pixel pipe, shared by the
 *          engine (vid_ati_radeon_3d.c) and its translation onto gfx3d
 *          (vid_ati_radeon_gfx3d.c). Offsets and fields follow Mesa's
 *          radeon_reg.h and the Linux DRM's radeon_drv.h; no public ATI
 *          document covers the 3D blocks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_RADEON_3D_H
#define VIDEO_ATI_RADEON_3D_H

#include <stdint.h>
#include <string.h>
#include "vid_ati_radeon.h"

/* The pixel pipe, render backend and setup engine state. */
#define R3D_PP_MISC               0x1c14
#define R3D_PP_FOG_COLOR          0x1c18
#define R3D_RE_SOLID_COLOR        0x1c1c
#define R3D_RB3D_BLENDCNTL        0x1c20
#define R3D_RB3D_DEPTHOFFSET      0x1c24
#define R3D_RB3D_DEPTHPITCH       0x1c28
#define R3D_RB3D_ZSTENCILCNTL     0x1c2c
#define R3D_RB3D_CLEAR_ALIAS      0x1c30 /* RB3D_DEPTHCLEARVALUE and ZMASKOFFSET again, to 1C34h */
#define R3D_RB3D_CLEAR_ALIAS_LAST 0x1c34
#define R3D_PP_CNTL               0x1c38
#define R3D_RB3D_CNTL             0x1c3c
#define R3D_RB3D_COLOROFFSET      0x1c40
#define R3D_RE_WIDTH_HEIGHT       0x1c44
#define R3D_RB3D_COLORPITCH       0x1c48
#define R3D_SE_CNTL               0x1c4c
#define R3D_SE_COORD_FMT          0x1c50
#define R3D_PP_TXFILTER(u)        (0x1c54 + 0x18 * (u)) /* then TXFORMAT, TXOFFSET, TXCBLEND, TXABLEND, TFACTOR */
#define R3D_PP_TXFORMAT(u)        (0x1c58 + 0x18 * (u))
#define R3D_PP_TXOFFSET(u)        (0x1c5c + 0x18 * (u))
#define R3D_PP_TXCBLEND(u)        (0x1c60 + 0x18 * (u))
#define R3D_PP_TXABLEND(u)        (0x1c64 + 0x18 * (u))
#define R3D_PP_TFACTOR(u)         (0x1c68 + 0x18 * (u))
#define R3D_RE_MISC_ALIAS         0x1cc4 /* RE_MISC again */
#define R3D_RE_STIPPLE_ADDR       0x1cc8
#define R3D_RE_STIPPLE_DATA       0x1ccc
#define R3D_RE_LINE_PATTERN       0x1cd0
#define R3D_RE_LINE_STATE         0x1cd4
#define R3D_SCISSOR_TL(n)         (0x1cd8 + 8 * (n)) /* then SCISSOR_BR_n */
#define R3D_SCISSOR_BR(n)         (0x1cdc + 8 * (n))
#define R3D_PP_LUM_MATRIX         0x1d00
#define R3D_PP_TEX_SIZE(u)        (0x1d04 + 8 * (u))
#define R3D_PP_TEX_PITCH(u)       (0x1d08 + 8 * (u))
#define R3D_PP_CUBIC_FACES(u)     (0x1d24 + 4 * (u))
#define R3D_PP_CUBIC_OFFSET(u, f) (((u) ? (0x1dec + 0x14 * (u)) : 0x1dd0) + 4 * (f)) /* faces 0-4: 1DD0h, 1E00h, 1E14h */
#define R3D_PP_CHROMA_COLOR       0x1d38                                             /* the texture colour key; names ours */
#define R3D_PP_CHROMA_MASK        0x1d3c
#define R3D_PP_BORDER_COLOR(u)    (0x1d40 + 4 * (u))
#define R3D_FOG_TABLE_INDEX       0x1d50 /* names ours: ATI's XP Direct3D driver loads the table there */
#define R3D_FOG_TABLE_DATA        0x1d54
#define R3D_PP_ROT_MATRIX_0       0x1d58
#define R3D_PP_ROT_MATRIX_1       0x1d5c
#define R3D_RB3D_STENCILREFMASK   0x1d7c
#define R3D_RB3D_ROPCNTL          0x1d80
#define R3D_RB3D_PLANEMASK        0x1d84
#define R3D_SE_VPORT_XSCALE       0x1d98 /* then XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET: floats */
#define R3D_SE_VPORT_XOFFSET      0x1d9c
#define R3D_SE_VPORT_YSCALE       0x1da0
#define R3D_SE_VPORT_YOFFSET      0x1da4
#define R3D_SE_VPORT_ZSCALE       0x1da8
#define R3D_SE_VPORT_ZOFFSET      0x1dac
#define R3D_SE_ZBIAS_FACTOR       0x1db0
#define R3D_SE_ZBIAS_CONSTANT     0x1db4
#define R3D_SE_LINE_WIDTH         0x1db8
#define R3D_SE_W0_RANGE           0x1dbc
#define R3D_SE_PORT_DATA0         0x2000 /* a vertex dword of an MMIO draw */
#define R3D_SE_VTX_FMT            0x2080
#define R3D_SE_VF_CNTL            0x2084
#define R3D_SE_CNTL_STATUS        0x2140
#define R3D_SE_TCL_FIRST          0x2200 /* the TCL block's registers, to SE_TCL_STATE_FLUSH */
#define R3D_TCL_VECTOR_INDX       0x2200
#define R3D_TCL_VECTOR_DATA       0x2204
#define R3D_TCL_SCALAR_INDX       0x2208
#define R3D_TCL_SCALAR_DATA       0x220c
#define R3D_TCL_MATERIAL          0x2210 /* emissive, ambient, diffuse, specular: R, G, B, A floats each */
#define R3D_TCL_SHININESS         0x2250 /* a port to the scalar SS_SHININESS */
#define R3D_TCL_OUTPUT_VTX_SEL    0x2258
#define R3D_TCL_MATRIX_SELECT_0   0x225c
#define R3D_TCL_MATRIX_SELECT_1   0x2260
#define R3D_TCL_UCP_VERT_BLEND    0x2264
#define R3D_TCL_TEXTURE_PROC_CTL  0x2268
#define R3D_TCL_LIGHT_MODEL_CTL   0x226c
#define R3D_TCL_PER_LIGHT_CTL     0x2270 /* _0 to _3: lights 2n [7:0] and 2n + 1 [23:16] */
#define R3D_SE_TCL_LAST           0x2284
#define R3D_RE_TOP_LEFT           0x26c0
#define R3D_RE_MISC               0x26c4
#define R3D_AUX_SCISSOR_CNTL      0x26f0
#define R3D_RB3D_DEPTHCLEARVALUE  0x3230
#define R3D_RB3D_ZMASKOFFSET      0x3234
#define R3D_RB3D_ZCACHE_MODE      0x3250
#define R3D_RB3D_ZCACHE_CTLSTAT   0x3254
#define R3D_RB3D_DSTCACHE_MODE    0x3258
#define R3D_RB3D_DSTCACHE_CTLSTAT 0x325c
#define R3D_RB3D_ZPASS_DATA       0x3290
#define R3D_RB3D_ZPASS_ADDR       0x3294

#define R3D_UNITS                 3 /* texture units and blend stages */
#define R3D_SCISSORS              3 /* the auxiliary scissors */
#define R3D_COORD_SETS            4 /* texture coordinate sets a vertex can carry */

/* SE_CNTL */
#define SE_FFACE_CULL_CCW   0x00000001 /* front faces wind counter-clockwise */
#define SE_BFACE_SHIFT      1          /* 0 cull, 1 points, 2 lines, 3 solid */
#define SE_FFACE_SHIFT      3
#define SE_FLAT_VTX_SHIFT   6 /* the provoking vertex: 0 to 2, 3 the last */
#define SE_DIFFUSE_SHIFT    8 /* each 0 solid, 1 flat, 2 Gouraud */
#define SE_ALPHA_SHIFT      10
#define SE_SPECULAR_SHIFT   12
#define SE_FOG_SHIFT        14
#define SE_ZBIAS_POINT      0x00010000
#define SE_ZBIAS_LINE       0x00020000
#define SE_ZBIAS_TRI        0x00040000
#define SE_WIDELINE         0x00100000
#define SE_VPORT_XY         0x01000000
#define SE_VPORT_Z          0x02000000
#define SE_PIX_CENTER_OGL   0x08000000
#define SE_ROUND_MODE_SHIFT 28 /* 0 truncate, 1 round, 2 round to even, 3 round to odd */
#define SE_ROUND_PREC_SHIFT 30 /* 0 16ths, 1 8ths, 2 4ths, 3 halves of a pixel */

/* SE_COORD_FMT */
#define SE_XY_PRE_MULT       0x00000001 /* X and Y come divided by W */
#define SE_Z_PRE_MULT        0x00000002
#define SE_ST_NONPARAM_SHIFT 8          /* set n's coordinates in texels */
#define SE_W0_NORMALIZE      0x00001000 /* W0 times SE_W0_RANGE: the W buffer's W divided by it */
#define SE_W0_IS_W           0x00010000 /* W0_IS_NOT_1_OVER_W0: the setup engine takes the reciprocal */
#define SE_ST_PRE_MULT(n)    (0x00020000u << (2 * (n)))
#define SE_TEX1_W_Q1         0x04000000 /* TEX1_W_ROUTING: set 1 divides by its own Q */

/* The vertex format: the packets' VTX_FMT, SE_VTX_FMT and SE_TCL_OUTPUT_VTX_FMT. */
#define VF_W0         0x00000001
#define VF_FPCOLOR    0x00000002
#define VF_FPALPHA    0x00000004
#define VF_PKCOLOR    0x00000008
#define VF_FPSPEC     0x00000010
#define VF_FPFOG      0x00000020
#define VF_PKSPEC     0x00000040
#define VF_ST0        0x00000080
#define VF_ST1        0x00000100
#define VF_Q1         0x00000200
#define VF_ST2        0x00000400
#define VF_Q2         0x00000800
#define VF_ST3        0x00001000
#define VF_Q3         0x00002000
#define VF_Q0         0x00004000
#define VF_WEIGHT_CNT 0x00038000 /* BLND_WEIGHT_CNT [17:15]: the blend weights a vertex carries */
#define VF_N0         0x00040000
#define VF_XY1        0x08000000
#define VF_Z1         0x10000000
#define VF_W1         0x20000000
#define VF_N1         0x40000000
#define VF_Z          0x80000000

/* The packets' VF_CNTL and SE_VF_CNTL. */
#define VF_PRIM_MASK  0x0000000f
#define VF_WALK_SHIFT 4 /* 1 indices, 2 a vertex list, 3 the packet's own vertices */
#define VF_WALK_IND   1
#define VF_WALK_DATA  3
#define VF_COLOR_RGBA 0x00000040 /* a packed colour's bytes R, G, B, A; else B, G, R, A */
#define VF_TCL        0x00000200 /* the TCL transforms and lights the vertices */
#define VF_NUM_SHIFT  16

/* SE_CNTL_STATUS */
#define SE_VC_SWAP 0x00000003 /* the swap of the vertex dwords read from memory */

/* PP_CNTL */
#define PP_STIPPLE         0x00000001 /* the stipple RAM masks the pixels */
#define PP_SCISSOR         0x00000002 /* RE_TOP_LEFT clips */
#define PP_PATTERN         0x00000004 /* RE_LINE_PATTERN stipples lines */
#define PP_TEX_ENABLE(u)   (0x00000010u << (u))
#define PP_BLEND_ENABLE(u) (0x00001000u << (u))
#define PP_PLANAR_YUV      0x00100000 /* units 1 and 2 give unit 0 its U and V */
#define PP_SPECULAR        0x00200000
#define PP_FOG             0x00400000
#define PP_ALPHA_TEST      0x00800000
#define PP_AA_LINES        0x01000000 /* ANTI_ALIAS [25:24]: lines smoothed by their coverage (GL_LINE_SMOOTH) */
#define PP_AA_POLYGONS     0x02000000 /* and polygons (GL_POLYGON_SMOOTH) */
#define PP_BUMP_MAP        0x04000000 /* unit 2's du/dv texels move BUMPED_MAP's coordinates */
#define PP_BUMPED_SHIFT    27         /* [28:27] BUMPED_MAP: the unit they move */
#define R3D_BUMP_UNIT      2          /* the unit a bump map takes */

/* PP_TXFILTER */
#define TXFILTER_WRAPEN_S    0x00400000 /* Direct3D's texture wrap of S */
#define TXFILTER_WRAPEN_T    0x04000000 /* and of T */
#define TXFILTER_BORDER_MODE 0x80000000 /* D3D's border: GL's clamps clamp to the border */

/* PP_TXFORMAT */
#define TXFORMAT_CUBIC        0x40000000 /* CUBIC_MAP_ENABLE: a cube map */
#define TXFORMAT_CHROMA_KEY   0x20000000 /* the unit's texels are keyed */
#define TXFORMAT_PERSPECTIVE  0x80000000 /* the unit divides S and T by its own W */
#define TXFORMAT_ENDIAN_SHIFT 26         /* [27:26] ENDIAN: the texels' swap, as TXOFFSET's [1:0] */

/* PP_TEX_SIZE */
#define TEX_SIZE_SIGNED_RGB   0x40000000 /* the texels' colour channels are two's complement */
#define TEX_SIZE_SIGNED_ALPHA 0x80000000 /* and their alpha */

/* PP_FOG_COLOR */
#define FOG_TABLE     0x01000000 /* table fog, else vertex fog */
#define FOG_USE_SHIFT 25         /* [26:25] FOG_USE: 0 depth, 2 diffuse alpha, 3 specular alpha */

/* PP_MISC */
#define PP_MISC_CHROMA_ZERO 0x00040000 /* CHROMA_KEY: keyed texels read as 0, else the nearest is tested */

/* RE_MISC: the stipple's offsets, X [4:0] and Y [12:8], and bit order */
#define RE_MISC_BIG_BIT_ORDER 0x00010000 /* a row's bit 31 is its first column, else bit 0 */

/* RE_LINE_PATTERN: the pattern [15:0], its repeat count [23:16] (0: 256) and start pointer [27:24] */
#define RE_LINE_BIG_ORDER  0x10000000 /* pointer p reads bit 15 - p, else bit p */
#define RE_LINE_AUTO_RESET 0x20000000 /* each line starts at the start pointer */

/* RB3D_CNTL */
#define RB3D_ALPHA_BLEND  0x00000001
#define RB3D_PLANE_MASK   0x00000002
#define RB3D_DITHER       0x00000004
#define RB3D_ROUND        0x00000008
#define RB3D_ROP          0x00000040
#define RB3D_STENCIL      0x00000080
#define RB3D_Z            0x00000100
#define RB3D_FORMAT_SHIFT 10

/* RB3D_ZSTENCILCNTL */
#define ZS_FORMAT_MASK         0x0000000f /* 0, 2, 4: Z of 16, 24 (and stencil), 32 bits; 3, 5 float Z; 7, 9, 11 W */
#define ZS_Z_TEST_SHIFT        4
#define ZS_STENCIL_TEST_SHIFT  12
#define ZS_STENCIL_FAIL_SHIFT  16
#define ZS_STENCIL_ZPASS_SHIFT 20
#define ZS_STENCIL_ZFAIL_SHIFT 24
#define ZS_Z_WRITE             0x40000000

#define PITCH_PIXELS           0x00001ff8 /* COLORPITCH and DEPTHPITCH [12:3] */
#define COLOR_MACRO            0x00010000 /* COLORPITCH's, and DEPTHPITCH's on the RV100 */
#define COLOR_MICRO            0x00020000
#define PITCH_ENDIAN_SHIFT     18 /* COLORPITCH's COLOR_ENDIAN and DEPTHPITCH's DEPTH_ENDIAN [19:18] */

/* A vertex as the setup engine leaves it: on the screen, in pixels; its
   depth after the viewport, 0 to 1; its colours 0 to 255; each set's
   coordinates ready for perspective, S and T times the reciprocal W and
   its W, Q times that W. */
typedef struct radeon_vertex_t {
    float x, y;
    float z;
    float color[4]; /* diffuse R, G, B, A */
    float spec[4];  /* specular R, G, B, and the fog in its alpha */
    float fog;      /* FPFOG, 0 to 1; -1 none */
    float st[R3D_COORD_SETS][3];
    float rhw;
    float normal[3];                 /* N0, the TCL's input */
    float weight[RADEON_TCL_BLENDS]; /* the blend weights, the TCL's input */
    float pos1[4];                   /* XY1, Z1, W1: the TCL's secondary position */
    float normal1[3];                /* N1, its secondary normal */
} radeon_vertex_t;

/* A vertex as the TCL hands it on: its position in clip space, its
   position as fetched (user planes in model space test it), the setup
   engine's vertex of its attributes (x, y and z unused), then the
   colours a back face takes; every float of it the clipper carries. */
typedef struct radeon_clip_vertex_t {
    float           pos[4];
    float           obj[4];
    radeon_vertex_t v;
    float           back_color[4];
    float           back_spec[4];
} radeon_clip_vertex_t;

/* The TCL's planes: the four that discard, then those that cut, x, y and
   z, then the user planes enabled. */
#define RADEON_TCL_DISCARD_PLANES 4
#define RADEON_TCL_DISCARD        0x0000000fu /* the outcode bits of the discard planes */
#define RADEON_TCL_PLANES         (RADEON_TCL_DISCARD_PLANES + 6 + RADEON_TCL_UCPS)

#define RADEON_TCL_LIGHTS         8
#define RADEON_TCL_SS_SHININESS   60 /* the scalar of the specular exponent */

/* A light as a TCL draw takes it: its PER_LIGHT_CTL byte, its colours,
   where it is (a direction towards it, or a local one's position), its
   half vector or spot direction, its attenuation, spot and range terms. */
typedef struct radeon_tcl_light_t {
    uint8_t ctl;
    float   ambient[3], diffuse[3], specular[3];
    float   position[3];
    float   spot[3];
    float   attenuation[3]; /* constant, linear, quadratic */
    float   constant;       /* the 1 / constant attenuation CONSTANT_RANGE_ATTEN takes */
    float   spot_exponent, spot_cutoff;
    float   spot_dcd; /* SS_LIGHT_DCD: the dual cone's offset */
    float   range;    /* SS_LIGHT_RANGE_CUTOFF: the squared distance a local light reaches */
} radeon_tcl_light_t;

/* The vertex blend UCP_VERT_BLEND_CTL sets up: the matrices a position
   and a normal blend, 1 when not blended, whether the last takes one
   less the other weights (VERTEX_BLEND_WGT_MINUS_ONE), and the matrices
   that take the secondary position and normal, a bit each
   (VERTEX_BLEND_SRC_n). */
typedef struct radeon_tcl_blend_t {
    unsigned positions, normals;
    int      minus_one;
    unsigned secondary;
} radeon_tcl_blend_t;

/* Eye space as a TCL draw takes its vertices there, for lighting, fog
   and texture generation (vid_ati_radeon_tcl.c). */
typedef struct radeon_tcl_eye_t {
    uint32_t           model; /* LIGHT_MODEL_CTL */
    radeon_tcl_blend_t blend;
    float              modelview[RADEON_TCL_BLENDS][4][4]; /* MODELVIEW_n's rows */
    float              normal[RADEON_TCL_BLENDS][4][4];    /* IT_MODELVIEW_n's rows */
    float              eye[4];                             /* VS_EYE_VECTOR: the view direction, the normals' rescale */
} radeon_tcl_eye_t;

/* A TCL draw's colour work (vid_ati_radeon_tcl_color.c): what computes
   the colours a vertex leaves with, lit, and the fog factor. */
typedef struct radeon_tcl_color_t {
    uint32_t           select; /* OUTPUT_VTX_SEL */
    unsigned           fog;    /* UCP_VERT_BLEND_CTL's TCL_FOG; 0 none */
    int                range;  /* its RNG_BASED_FOG */
    float              fog_c, fog_d;
    float              global[4];      /* VS_GLOBAL_AMBIENT */
    float              material[4][4]; /* emissive, ambient, diffuse, specular */
    float              shininess;
    unsigned           lights;
    radeon_tcl_light_t light[RADEON_TCL_LIGHTS];
} radeon_tcl_color_t;

/* A TCL draw's texture coordinate work (vid_ati_radeon_tcl_tex.c): each
   output set's source, OUTPUT_VTX_SEL's TEX_n_OUTPUT (0-3 an input set,
   8-11 a computed one), TEXTURE_PROC_CTL, and each computed set's
   TEXMAT slot. */
typedef struct radeon_tcl_tex_t {
    uint8_t  source[R3D_COORD_SETS];
    uint32_t proc;
    float    matrix[R3D_COORD_SETS][4][4];
} radeon_tcl_tex_t;

/* A TCL draw's work, read from the TCL's registers and memories at its
   packet. */
typedef struct radeon_tcl_t {
    float              matrix[RADEON_TCL_BLENDS][4][4]; /* MODELPROJECT_n's rows */
    gfx3d_clip_plane_t plane[RADEON_TCL_PLANES];
    unsigned           planes;
    unsigned           clip_planes; /* the first, tested in clip space; the rest on the position as fetched */
    uint32_t           cull;        /* UCP_VERT_BLEND_CTL's CULL_FRONT_IS_CCW, CULL_FRONT and CULL_BACK */
    int                twoside;     /* its LIGHT_TWOSIDE */
    radeon_tcl_eye_t   eye;
    radeon_tcl_color_t color;
    radeon_tcl_tex_t   tex;
} radeon_tcl_t;

/* vid_ati_radeon_tcl.c: begin reads a TCL draw's work; vertex transforms the vertex the input format gave (its x,
   y and z, and w) into clip space, with its colours, and returns its
   outcode on the planes; clip cuts a primitive of n vertices across a
   plane that cuts into out (room for n + RADEON_TCL_PLANES), returning
   the vertices left, 0 for none; front is 1 when the triangle a, b, c
   faces front by its winding in clip space, culled when the TCL culls a
   triangle so facing, and face gives v the colours c leaves with on a
   triangle so facing. */
void     radeon_tcl_begin(const radeon_t *dev, radeon_tcl_t *t);
uint32_t radeon_tcl_vertex(const radeon_tcl_t *t, const radeon_vertex_t *in, float w, radeon_clip_vertex_t *out);
unsigned radeon_tcl_clip(const radeon_tcl_t *t, const radeon_clip_vertex_t *in, unsigned n, radeon_clip_vertex_t *out);
int      radeon_tcl_front(const radeon_tcl_t *t, const radeon_clip_vertex_t *a, const radeon_clip_vertex_t *b,
                          const radeon_clip_vertex_t *c);
int      radeon_tcl_culled(const radeon_tcl_t *t, int front);
void     radeon_tcl_face(int front, const radeon_clip_vertex_t *c, radeon_vertex_t *v);

/* vid_ati_radeon_tcl.c, eye space: eye_begin reads a draw's; position
   gives the vertex in's position there at w, all four rows of the
   MODELVIEW_n it blends; normal its normal as lighting and texture
   generation take it, through the IT_MODELVIEW_n it blends unless
   model_space, times VS_EYE_VECTOR's w under RESCALE_NORMALS, normalised
   under NORMALIZE_NORMALS; view the unit vector from the eye along which
   it sees the point pos, towards pos under LOCAL_VIEWER, else along
   VS_EYE_VECTOR; select copies into m the four rows of the slot that the
   MATRIX_SELECT register at off names in its field n, 4 bits each. */
void  radeon_tcl_eye_begin(const radeon_t *dev, radeon_tcl_eye_t *e);
void  radeon_tcl_select(const radeon_t *dev, uint32_t off, unsigned n, float m[4][4]);
void  radeon_tcl_eye_position(const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w, float pos[4]);
void  radeon_tcl_eye_normal(const radeon_tcl_eye_t *e, const radeon_vertex_t *in, int model_space, float n[3]);
void  radeon_tcl_view(const radeon_tcl_eye_t *e, const float *pos, float u[3]);
float radeon_tcl_dot3(const float *a, const float *b);
void  radeon_tcl_normalise(float *v);

/* vid_ati_radeon_tcl_color.c: color_begin reads a draw's colour work;
   color gives out the colours and fog of the vertex in, at w, lit on its
   front for side 1, on its back for -1. */
void radeon_tcl_color_begin(const radeon_t *dev, radeon_tcl_color_t *c);
void radeon_tcl_color(const radeon_tcl_color_t *c, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w,
                      float side, radeon_vertex_t *out);

/* vid_ati_radeon_tcl_tex.c: tex_begin reads a draw's texture coordinate
   work; tex gives out every output set of the vertex in, at w. */
void radeon_tcl_tex_begin(const radeon_t *dev, radeon_tcl_tex_t *x);
void radeon_tcl_tex(const radeon_tcl_tex_t *x, const radeon_tcl_eye_t *e, const radeon_vertex_t *in, float w,
                    radeon_vertex_t *out);

/* How a mip level lies in video memory. */
typedef struct radeon_level_t {
    uint32_t        offset; /* from the texture's base */
    uint32_t        pitch;  /* bytes a row; a row of blocks for a compressed format */
    radeon_tiling_t tiling;
} radeon_level_t;

/* vid_ati_radeon_3d.c: level of a texture of format (TXFORMAT [4:0]),
   2^log2_width x 2^log2_height texels, tiled as TXOFFSET [4:2] says. */
radeon_level_t radeon_3d_level(unsigned format, unsigned log2_width, unsigned log2_height, uint32_t tiling,
                               unsigned level);
/* The bytes a texel takes, or for a compressed format the bytes of a
   4x4 block; 0 for a format the chip does not have. */
unsigned radeon_3d_texel_bytes(unsigned format, int *block);

/* A register that holds an IEEE single, as written. */
static inline float
radeon_reg_float(const radeon_t *dev, uint32_t off)
{
    const uint32_t v = ati_regs_stored(&dev->regs, off);
    float          f;

    memcpy(&f, &v, sizeof(f));
    return f;
}

/* vid_ati_radeon_gfx3d.c: the pixel pipe on gfx3d. Begin translates the
   registers for the primitives that follow, 0 when they draw nothing;
   then the setup engine's primitives, and the Z-mask's tile clears, each
   giving the work it did as gfx3d counts it. */
int              radeon_gfx3d_begin(radeon_t *dev);
gfx3d_coverage_t radeon_gfx3d_triangle(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1,
                                       const radeon_vertex_t *v2);
gfx3d_coverage_t radeon_gfx3d_line(radeon_t *dev, const radeon_vertex_t *v0, const radeon_vertex_t *v1);
gfx3d_coverage_t radeon_gfx3d_point(radeon_t *dev, const radeon_vertex_t *v);
/* Depth rectangle left, top, right, bottom (exclusive) cleared to
   RB3D_DEPTHCLEARVALUE. */
gfx3d_coverage_t radeon_gfx3d_clear_depth(radeon_t *dev, int left, int top, int right, int bottom);
/* Frees what the translation keeps, once nothing draws. */
void radeon_gfx3d_close(radeon_t *dev);
/* RB3D_ZPASS_DATA's count of the pixels passed, read and written in its
   lanes, and RB3D_ZPASS_ADDR's store of it to an engine address. */
uint32_t radeon_gfx3d_zpass(radeon_t *dev);
void     radeon_gfx3d_set_zpass(radeon_t *dev, uint32_t val, uint32_t mask);
void     radeon_gfx3d_store_zpass(radeon_t *dev, uint32_t addr);

/* The slot of a texture unit gfx3d has no texture of whose Tn reads one,
   not zero: the bump map's (vid_ati_radeon_gfx3d.c). */
#define R3D_SLOT_ONE (-2)

/* vid_ati_radeon_combine.c: the blend stages PP_CNTL enables as the
   state's colour model, and its specular; slot[u] texture unit u's gfx3d
   texture (-1: none, R3D_SLOT_ONE: none, read as one), which it may
   reorder with the state's textures. */
void radeon_gfx3d_combine(const radeon_t *dev, gfx3d_state_t *st, int8_t *slot);

#endif /*VIDEO_ATI_RADEON_3D_H*/
