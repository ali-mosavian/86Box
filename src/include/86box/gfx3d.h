/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline shared by the 3D engines of the emulated
 *          video chips.
 *
 *          A chip translates its register state into a gfx3d_state_t and
 *          draws triangles through a gfx3d_renderer_t, which runs on the
 *          host CPU or on a host GPU backend. The software pipeline
 *          (gfx3d_draw_triangle, gfx3d_shade_span) draws synchronously
 *          into emulated video memory, bounds checked, and is the
 *          reference the GPU backends follow.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_H
#define VIDEO_GFX3D_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum gfx3d_format_t {
    GFX3D_FMT_RGB332,
    GFX3D_FMT_ARGB1555,
    GFX3D_FMT_XRGB1555,
    GFX3D_FMT_RGB565,
    GFX3D_FMT_ARGB4444,
    GFX3D_FMT_RGB888, /* packed, 3 bytes */
    GFX3D_FMT_ARGB8888,
    GFX3D_FMT_XRGB8888,
    GFX3D_FMT_CI4, /* palette index, low nibble first */
    GFX3D_FMT_CI8,
    GFX3D_FMT_AI44, /* alpha in the high nibble, intensity in the low */
    GFX3D_FMT_A8,
    GFX3D_FMT_Y8,       /* intensity */
    GFX3D_FMT_YUYV,     /* 4:2:2, bytes Y0 U Y1 V; converts to RGB by ITU-R BT.601 */
    GFX3D_FMT_UYVY,     /* 4:2:2, bytes U Y0 V Y1 */
    GFX3D_FMT_AYUV8888, /* A Y U V from the top byte */
    GFX3D_FMT_I8,       /* intensity in all four channels */
    GFX3D_FMT_AI88,     /* alpha in the high byte, intensity in the low */
    /* S3TC, 4x4 texels a block, blocks row by row: two RGB565 colours widened by 255/31 and 255/63, and 2-bit
       selectors of them and two colours between, (2 c0 + c1) / 3 and (c0 + 2 c1) / 3; never stored in tiles, but
       placed by an order */
    GFX3D_FMT_DXT1, /* 8 bytes; with c0 not above c1, (c0 + c1) / 2 and transparent black for the last two */
    GFX3D_FMT_DXT3, /* 16 bytes: a 4-bit alpha a texel, then the colours */
    GFX3D_FMT_DXT5, /* 16 bytes: alphas a0 and a1 and a 3-bit selector a texel of them and those between, then the
                       colours */
    /* red, green and blue of 10 bits: their top 8 bits as XRGB8888 holds them, their low 2 in bits 29-28, 27-26 and
       25-24; as XRGB8888 but in a blit at GFX3D_BLIT_RGB10 */
    GFX3D_FMT_XRGB8888_LOW2,
    /* planar 4:2:0, a blit source's and a texture's: Y a byte a texel, U and V a byte each of 2 x 2 texels in planes of
       their own; converts to RGB as a 4:2:2 pixel does */
    GFX3D_FMT_YUV420,
    /* alpha of 2 bits in 31-30, red, green and blue of 10 in 29-20, 19-10 and 9-0: as ARGB8888 the alpha times 55h and
       each channel's top 8 bits, packed with zero low bits; all 10 in a blit at GFX3D_BLIT_RGB10 */
    GFX3D_FMT_ARGB2101010,
    /* intensity of 16 bits: as ARGB8888 its top 8 bits on red, green and blue, alpha FFh, packed as Y8's in its top
       byte and again below; its top 10 bits on each channel in a blit at GFX3D_BLIT_RGB10 */
    GFX3D_FMT_Y16,
    /* a texture's: a byte for each 2 x 2 texels, the number of one of the codebook's blocks of 4; a level's bytes lie in
       rows of half its pitch of texels, or in its order of them, never in tiles */
    GFX3D_FMT_VQ8,
    /* values of 1 and 4 bits, a blit's alone (gfx3d_surface_t) */
    GFX3D_FMT_I1,
    GFX3D_FMT_I4,
    /* planar 4:1:0, an overlay's source and a texture's: Y a byte a texel, U and V a byte each of 4 x 4 texels in
       planes of their own */
    GFX3D_FMT_YUV410,
    /* a bump map's (gfx3d_bump_t): du in byte 0 and dv in byte 1, two's complement; as ARGB8888 du + 128 on red and
       dv + 128 on green, so that a filter weighs them linearly, blue and alpha FFh */
    GFX3D_FMT_DUDV88,
    /* channels of a colour alone, the channels they lack FFh as ARGB8888, as A8's colour: a byte of its red; a byte of
       its blue; green above blue in 16 bits, the colour's low bytes (doc/gfx3d/rules.md) */
    GFX3D_FMT_R8,
    GFX3D_FMT_B8,
    GFX3D_FMT_G8B8,
    /* a texture's: planar as YUV420, U and V a byte each of 2^chroma_log2[0] x 2^chroma_log2[1] texels
       (gfx3d_texture_t), YUV420's 2 x 2, YUV410's 4 x 4 and the planes between (doc/gfx3d/rules.md) */
    GFX3D_FMT_YUV_PLANAR,
    /* ARGB8888 rotated right by 8: red in 31-24, green in 23-16, blue in 15-8, alpha in 7-0 */
    GFX3D_FMT_RGBA8888,
    /* a bump map's (gfx3d_bump_t), Direct3D's L6V5U5: L in 15-10 unsigned, V in 9-5 and U in 4-0 two's complement; as
       ARGB8888 U x 8 + 128 on red and V x 8 + 128 on green, which a bump reads as DUDV88's, U / 16 and V / 16, and a
       filter weighs linearly, L widened by repeat on blue, alpha FFh; sampled by the interpreter alone, as a bump map
       and as a stage's texture */
    GFX3D_FMT_L6V5U5
} gfx3d_format_t;

typedef enum gfx3d_compare_t {
    GFX3D_CMP_NEVER,
    GFX3D_CMP_LESS,
    GFX3D_CMP_EQUAL,
    GFX3D_CMP_LESS_EQUAL,
    GFX3D_CMP_GREATER,
    GFX3D_CMP_NOT_EQUAL,
    GFX3D_CMP_GREATER_EQUAL,
    GFX3D_CMP_ALWAYS
} gfx3d_compare_t;

typedef enum gfx3d_blend_t {
    GFX3D_BLEND_ZERO,
    GFX3D_BLEND_ONE,
    GFX3D_BLEND_SRC_COLOR,
    GFX3D_BLEND_INV_SRC_COLOR,
    GFX3D_BLEND_SRC_ALPHA,
    GFX3D_BLEND_INV_SRC_ALPHA,
    GFX3D_BLEND_DST_ALPHA,
    GFX3D_BLEND_INV_DST_ALPHA,
    GFX3D_BLEND_DST_COLOR,
    GFX3D_BLEND_INV_DST_COLOR,
    GFX3D_BLEND_SRC_ALPHA_SATURATE,
    GFX3D_BLEND_PREFOG_COLOR, /* the source colour as it was before the fog */
    /* the state's blend_color as EXT_blend_color has its constant: each channel its own, or its alpha in every
       channel, or 255 less those */
    GFX3D_BLEND_CONST_COLOR,
    GFX3D_BLEND_INV_CONST_COLOR,
    GFX3D_BLEND_CONST_ALPHA,
    GFX3D_BLEND_INV_CONST_ALPHA
} gfx3d_blend_t;

/* How a blend puts the source weighed by blend_src and the destination weighed by blend_dst together, each channel
   clamped to 0-255; min and max take the source and the destination unweighed. */
typedef enum gfx3d_blend_op_t {
    GFX3D_BLEND_OP_ADD,
    GFX3D_BLEND_OP_SUBTRACT,         /* source - destination */
    GFX3D_BLEND_OP_REVERSE_SUBTRACT, /* destination - source */
    GFX3D_BLEND_OP_MIN,
    GFX3D_BLEND_OP_MAX,
    /* a draw's, not a blit's: the destination plus, or less, the source read as a two's complement byte, both
       unweighed (doc/gfx3d/rules.md) */
    GFX3D_BLEND_OP_ADD_SIGNED,
    GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED
} gfx3d_blend_op_t;

/* What a pixel does to its stencil value. */
typedef enum gfx3d_stencil_op_t {
    GFX3D_STENCIL_KEEP,
    GFX3D_STENCIL_ZERO,
    GFX3D_STENCIL_REPLACE,  /* the reference */
    GFX3D_STENCIL_INCR_SAT, /* up by one, held at 255 */
    GFX3D_STENCIL_DECR_SAT, /* down by one, held at 0 */
    GFX3D_STENCIL_INVERT,
    GFX3D_STENCIL_INCR_WRAP, /* up by one, modulo 256 */
    GFX3D_STENCIL_DECR_WRAP
} gfx3d_stencil_op_t;

/* What a pixel writes to the destination's alpha. */
typedef enum gfx3d_dest_alpha_t {
    GFX3D_DEST_ALPHA_RESULT, /* the pixel's own alpha, blended when blending */
    GFX3D_DEST_ALPHA_ZERO,
    GFX3D_DEST_ALPHA_ONE,
    GFX3D_DEST_ALPHA_SRC, /* the alpha going into the blend */
    GFX3D_DEST_ALPHA_INV_SRC,
    GFX3D_DEST_ALPHA_DST, /* the destination keeps its alpha */
    GFX3D_DEST_ALPHA_INV_DST,
    GFX3D_DEST_ALPHA_ADD /* the alpha going into the blend plus the destination's, held to 255 */
} gfx3d_dest_alpha_t;

/* The primitives a state smooths (gfx3d_state_t's smooth), a bit each. */
typedef enum gfx3d_smooth_t {
    GFX3D_SMOOTH_POINTS   = 1,
    GFX3D_SMOOTH_LINES    = 2,
    GFX3D_SMOOTH_POLYGONS = 4
} gfx3d_smooth_t;

/* How a draw dithers each colour channel c to the b bits the destination keeps of it, by the threshold t, 0 to 15, of
   its dither matrix at the pixel. */
typedef enum gfx3d_dither_kind_t {
    GFX3D_DITHER_NONE,      /* the low bits dropped, or rounded as round says */
    GFX3D_DITHER_TRUNCATED, /* t sixteenths of a step added, then the low bits dropped */
    /* c spread over the destination's whole range, 255 at its largest value, before t, as the 3dfx Voodoo dithers:
       ((c << (b - 4)) - (c >> 4) + (c >> (12 - b)) + t) >> 4, c << (b - 4) being c >> (4 - b) under 4 bits */
    GFX3D_DITHER_FULL_RANGE,
    /* as GFX3D_DITHER_FULL_RANGE, a green of 5 bits less 1 before t where c has bit 3 set and bit 6 clear, as the
       ATI Rage Pro dithers */
    GFX3D_DITHER_FULL_RANGE_GREEN,
    /* (t * (2^(8 - b) - 1) + 7) / 15 added, t fifteenths of the step less one rounded, then the low bits dropped, as the
       ATI 3D Rage dithers by its table */
    GFX3D_DITHER_FIFTEENTHS
} gfx3d_dither_kind_t;

/* Which table gives a pixel's fog in place of the interpolated fog. */
typedef enum gfx3d_fog_table_t {
    GFX3D_FOG_TABLE_NONE,
    /* fog_table's entries at the pixel's depth times 255, between the two entries about it in 256ths rounding down */
    GFX3D_FOG_TABLE_DEPTH,
    /* as the 3dfx Voodoo's: gfx3d_w_float16 takes the attribute w to d, and the fog is entry d >> 10 of fog_table
       plus (fog_table_delta[d >> 10] * ((d >> 2) & 0xff)) >> 10, held at 255 */
    GFX3D_FOG_TABLE_W,
    /* GFX3D_FOG_TABLE_DEPTH's rule at W = gfx3d_w_unit(w) in place of the depth: 1 / w held to 0 to 1, from the w
       interpolated at the pixel, so the perspective-correct W; w comes scaled so that W 1 is the far end of the fog's
       range */
    GFX3D_FOG_TABLE_W_UNIT
} gfx3d_fog_table_t;

/* Where a pixel's depth comes from, before its bias. */
typedef enum gfx3d_depth_source_t {
    GFX3D_DEPTH_Z,         /* z, 0 to 1, over the depth's range */
    GFX3D_DEPTH_W_FLOAT16, /* gfx3d_w_float16 of w, as the 3dfx Voodoo's W buffer stores it, in 16 bits */
    GFX3D_DEPTH_W_FLOAT,   /* gfx3d_w_float of w in depth_bits: W = 1 / w as a float; in depth_float's layout, given */
    GFX3D_DEPTH_W_FIXED,   /* gfx3d_w_fixed of gfx3d_w_unit of w: W held to 0 to 1, over the depth's range as z */
    GFX3D_DEPTH_Z_FLOAT    /* z, 0 to 1, as a float of depth_float's layout */
} gfx3d_depth_source_t;

/* A float depth's layout, after IEEE 754's binary formats: a value v of 0 or more stored as (E << mantissa_bits) | M,
   v = 2^(E - bias) (1 + M / 2^mantissa_bits) for an E of 1 up and 2^(1 - bias) M / 2^mantissa_bits for an E of 0, the
   mantissa truncated and v held to the field's largest, (1 << (exponent_bits + mantissa_bits)) - 1, which infinity
   stores; a sign bit above the exponent where sign_bits is 1, always clear, for neither z nor W is below 0. So stored
   values order as v does, and the depth test, depth_bias and clears take them as they take z. An exponent_bits of 0,
   as all fields 0, keeps the layouts of before, by depth_bits: for GFX3D_DEPTH_Z_FLOAT the IEEE single's {8, 23, 127}
   with its sign in 32 bits, its top 24 bits {8, 15, 127} with its sign in 24 and {4, 12, 7} without one in 16; for
   GFX3D_DEPTH_W_FLOAT gfx3d_w_float's, which are those but for a W at infinity, the IEEE single's infinity in 32 and
   24 bits. Given, a layout serves either source in the depth_bits it fits, 24 under the stencil byte too: xemu's two
   float depths among them, {4, 12, 7, 0} in 16 bits and {8, 16, 127, 0}, the IEEE single's bits 30-7, in 24. */
typedef struct gfx3d_depth_float_t {
    unsigned int exponent_bits;
    unsigned int mantissa_bits;
    int          bias;
    unsigned int sign_bits; /* 0 or 1 */
} gfx3d_depth_float_t;

/* The thresholds an ordered dither adds at a pixel's position, in sixteenths of the destination's step. */
typedef enum gfx3d_dither_matrix_t {
    GFX3D_DITHER_4X4, /* the 4x4 Bayer matrix, 0 to 15 */
    GFX3D_DITHER_2X2, /* {2, 10} over {14, 6} */
    GFX3D_DITHER_4X8  /* the rows of the 4x4 from its last to its first, then the same from the third column on */
} gfx3d_dither_matrix_t;

/* What a pixel's colour becomes after the alpha test, which sees it as it was, and before fog. */
typedef enum gfx3d_color_op_t {
    GFX3D_COLOR_AS_IS,
    GFX3D_COLOR_INVERT,       /* every bit, alpha too */
    GFX3D_COLOR_INVERT_ALPHA, /* the alpha's */
    GFX3D_COLOR_OPAQUE        /* alpha FFh */
} gfx3d_color_op_t;

/* How the texel combines with the interpolated (diffuse) colour. */
typedef enum gfx3d_tex_func_t {
    GFX3D_TEX_REPLACE,        /* texel colour and alpha */
    GFX3D_TEX_MODULATE,       /* texel * diffuse; alpha from the texel when it has alpha, else diffuse */
    GFX3D_TEX_MODULATE_ALPHA, /* texel * diffuse, alpha texel alpha * diffuse alpha */
    GFX3D_TEX_DECAL,          /* texel colour, diffuse alpha */
    GFX3D_TEX_DECAL_ALPHA,    /* diffuse blended towards the texel by texel alpha, diffuse alpha */
    GFX3D_TEX_ADD             /* texel + diffuse, alpha texel alpha * diffuse alpha */
} gfx3d_tex_func_t;

/* What the low alpha bit of the texel nearest the sample makes of the texel's alpha. */
typedef enum gfx3d_texel_alpha_mask_t {
    GFX3D_TEXEL_ALPHA_OFF,  /* the alpha as it is */
    GFX3D_TEXEL_ALPHA_CUT,  /* 0 draws no pixel, 1 takes the diffuse alpha */
    GFX3D_TEXEL_ALPHA_EDGE, /* 0 takes the diffuse alpha, 1 is opaque */
    GFX3D_TEXEL_ALPHA_MSB   /* by its top bit: 0 gives alpha 0, 1 the diffuse alpha */
} gfx3d_texel_alpha_mask_t;

/* The alpha the alpha test compares. */
typedef enum gfx3d_alpha_input_t {
    GFX3D_ALPHA_FRAGMENT, /* the shaded fragment's */
    GFX3D_ALPHA_TEXEL,    /* the texel's, after its mask; FFh untextured */
    GFX3D_ALPHA_DIFFUSE   /* the interpolated alpha */
} gfx3d_alpha_input_t;

typedef enum gfx3d_filter_t {
    GFX3D_FILTER_NEAREST,
    GFX3D_FILTER_LINEAR,
    GFX3D_FILTER_DISCARD /* no texel: the pixel is not drawn */
} gfx3d_filter_t;

/* Which texels a coordinate reads, and how a bilinear filter weighs them. */
typedef enum gfx3d_filter_rule_t {
    GFX3D_FILTER_RULE_FLOOR, /* the texel the coordinate lies in, and the fraction beyond it as weight_bits says */
    /* as the ATI Rage Pro: a nearest coordinate rounds to 65536ths of a texel and scales down by 2^-20, so that an edge
       above 0 belongs to the texel below it; a bilinear one rounds, less half a texel, to 4096ths of a cell of
       1/2^weight_bits of a texel, weight_bits being 1 to 7, and an edge between two cells belongs to the lower, the
       cell's number being the weight; with weight_bits 0 or 8 the fraction weighs by 256ths. Both lerps round, and the one between two levels. */
    GFX3D_FILTER_RULE_CELLS
} gfx3d_filter_rule_t;

/* Where a texture's level of detail comes from, and how it picks the levels. */
typedef enum gfx3d_lod_rule_t {
    GFX3D_LOD_FOOTPRINT,        /* log2 of the texels a pixel's footprint covers; its fraction weighs two levels */
    GFX3D_LOD_FOOTPRINT_LINEAR, /* the same, but the second of two levels weighs 2^f - 1, f the fraction */
    /* as the ATI Rage Pro's: lod of the triangle's first vertex, plus -log2 of the pixel's w, its exponent and a 16th
       for its mantissa's top 3 bits; one level is the lowest at or above it, two weigh by its 16ths, and a bilinear
       minifying filter goes no further than the last level but two */
    GFX3D_LOD_TRIANGLE_W,
    /* of gfx3d_draw_spans, as the ATI 3D Rage's: rho the largest of |dS/dx|, |dT/dx|, |dS/dy| and |dT/dy| in texels of
       the base level, 2^span_coord_shift; minified past one texel. The whole level l is the last within the levels whose
       2^l texels rho reaches, the fraction ((rho - 2^l) * 255 + 2^(l - 1)) / 2^l short of the last level, the nearest
       level the next one from a fraction of 106 on; two levels blend in 255ths, rounded, and the keys of key_nearest
       and GFX3D_KEY_RULE_NEARER_LEVEL compare a texel of the nearest. fixed_lod and lod_bias are not read; a triangle
       takes it as GFX3D_LOD_FOOTPRINT. */
    GFX3D_LOD_MAX_DERIVATIVE
} gfx3d_lod_rule_t;

typedef enum gfx3d_mip_filter_t {
    GFX3D_MIP_NONE,
    GFX3D_MIP_NEAREST,
    GFX3D_MIP_LINEAR,
    GFX3D_MIP_FLOOR, /* the level below the level of detail */
    /* of GFX3D_LOD_MAX_DERIVATIVE: the filter in the level on the other side of the level of detail from the nearest,
       the texel's alpha the level of detail's distance from the nearest in 255ths, the weight of that level in a blend
       of the two (one pass of the 3D Rage's two-pass trilinear filter); a triangle takes it as GFX3D_MIP_LINEAR */
    GFX3D_MIP_OTHER_ALPHA
} gfx3d_mip_filter_t;

/* The texture stages a draw samples, as the Radeon R100's three units. The span compiler and the GPU draw two and
   leave a draw of more to the interpreter. */
#define GFX3D_MAX_TEXTURES 3

/* An input of a combine unit. */
typedef enum gfx3d_source_t {
    GFX3D_SOURCE_ZERO,
    GFX3D_SOURCE_ITERATED, /* the interpolated colour */
    GFX3D_SOURCE_COLOR0,
    GFX3D_SOURCE_COLOR1,
    GFX3D_SOURCE_TEXEL,        /* a texture stage's texel */
    GFX3D_SOURCE_NEXT_STAGE,   /* a texture stage: the next stage's output, 0 after the last */
    GFX3D_SOURCE_TEXTURE,      /* stage 0's output */
    GFX3D_SOURCE_DEPTH,        /* bits 15-8 of the iterated depth, saturating */
    GFX3D_SOURCE_SELECTED,     /* colour 0 where stage 0's output alpha has bit 7, or the combiner's select_bits, set,
                                  else the iterated colour */
    GFX3D_SOURCE_COLOR,        /* the fog unit: the colour unit's output */
    GFX3D_SOURCE_FOG_COLOR,    /* the state's fog_color */
    GFX3D_SOURCE_LOD_FRACTION, /* a texture stage: the fraction of its level of detail, on every channel */
    GFX3D_SOURCE_FOG,          /* the pixel's fog, 0 to 255, on every channel */
    GFX3D_SOURCE_DETAIL        /* a texture stage: its detail factor, on every channel */
} gfx3d_source_t;

/* An operand of a combine: a source, or its alpha on every channel, or 255 less either. In an alpha combine every
   operand is its alpha. */
typedef struct gfx3d_operand_t {
    gfx3d_source_t source;
    uint8_t        alpha;
    uint8_t        complement;
    /* the value's top 4 bits n as 16 n + 15, or -1 of n 0, which under GFX3D_PRODUCT_SHIFT weighs by n + 1 16ths, none
       of n 0, as the ATI Rage Pro modulates by its composite texture */
    uint8_t quantize;
} gfx3d_operand_t;

/* How a combine unit scales a value x by a factor f of 0 to 255. */
typedef enum gfx3d_product_t {
    GFX3D_PRODUCT_ROUND,   /* x * f / 255, rounded down from half */
    GFX3D_PRODUCT_SHIFT,   /* x * (f + 1) >> 8 */
    GFX3D_PRODUCT_TRUNCATE /* x * f / 255, rounded down, as the 3dfx Voodoo's blend */
} gfx3d_product_t;

/* At which levels of detail a texture stage's c operands take their complements, as for trilinear filtering across two
   stages. */
typedef enum gfx3d_flip_t {
    GFX3D_FLIP_NEVER,
    GFX3D_FLIP_ODD,
    GFX3D_FLIP_EVEN
} gfx3d_flip_t;

/* The colour or alpha of a combine unit, on each channel:
   invert(clamp(((a - b) * c + d - (signed_add ? 128 : 0)) << scale)), the product as the combiner's product says. */
typedef struct gfx3d_combine_t {
    gfx3d_operand_t a;
    gfx3d_operand_t b;
    gfx3d_operand_t c;
    gfx3d_operand_t d;
    int             signed_add;
    unsigned int    scale; /* 0 to 2 */
    int             invert;
    int             own_product; /* scales by product in place of the combiner's */
    gfx3d_product_t product;
} gfx3d_combine_t;

typedef struct gfx3d_unit_t {
    gfx3d_combine_t rgb;
    gfx3d_combine_t alpha;
    gfx3d_flip_t    flip;
} gfx3d_unit_t;

/* A key: a value matches when func(value & mask, key & mask) holds; a texture's on its texels, a combine key's on a
   source of the combiner. */
typedef struct gfx3d_texel_key_t {
    gfx3d_compare_t func;
    uint32_t        key;
    uint32_t        mask;
} gfx3d_texel_key_t;

#define GFX3D_COMBINE_KEYS 2

/* A key on a source of the combiner, read after the texture stages and before the colour unit: the pixel is dropped,
   its colour and depth, where the source's ARGB8888 matches test, as the 3dfx Voodoo drops one by its chroma key on
   the colour path's other input and by its alpha mask on the alpha path's. test.func GFX3D_CMP_NEVER: no key. */
typedef struct gfx3d_combine_key_t {
    gfx3d_source_t    source;
    gfx3d_texel_key_t test;
} gfx3d_combine_key_t;

/* A texture stage's detail factor, GFX3D_SOURCE_DETAIL, as a 3dfx TMU fades in a detail texture: at the stage's level
   of detail l, in 256ths of a level rounded down, before its bias and bounds, ((lod - l) << scale) >> 8 held to max
   below lod, and 0 from lod on. The stage derives l from its coordinates even where its sampling needs none. */
typedef struct gfx3d_detail_t {
    int32_t      lod;   /* in 256ths of a level */
    unsigned int scale; /* 0 to 7 */
    uint8_t      max;
} gfx3d_detail_t;

/* How the colour of a pixel is made: each texture stage from its texel and the next stage's output, from the last
   up, then the colour unit, then with the state's fog the fog unit. */
typedef struct gfx3d_combiner_t {
    gfx3d_product_t     product;
    gfx3d_unit_t        stage[GFX3D_MAX_TEXTURES];
    gfx3d_unit_t        color;
    gfx3d_unit_t        fog;
    uint32_t            color0; /* ARGB8888 */
    uint32_t            color1;
    uint8_t             select_bits; /* the bits, any of which set selects in GFX3D_SOURCE_SELECTED; 0: bit 7 */
    gfx3d_combine_key_t key[GFX3D_COMBINE_KEYS];
    gfx3d_detail_t      detail[GFX3D_MAX_TEXTURES]; /* a stage's */
} gfx3d_combiner_t;

/* Register combiners: general stages that compute products of registers into registers, then a final stage that
   makes the colour. Values are integers in 255ths of 1, so 8-bit channels are their own
   values. */

#define GFX3D_RC_STAGES    3
#define GFX3D_RC_CONSTANTS 3

/* A register of the combiners. A stage writes no constant, fog or zero register; the final stage's two read only in
   it, their alphas 0. */
typedef enum gfx3d_rc_register_t {
    GFX3D_RC_ZERO,
    GFX3D_RC_CONSTANT0, /* the combiner's constant[0] */
    GFX3D_RC_CONSTANT1,
    GFX3D_RC_FOG,       /* the state's fog_color, the pixel's fog in alpha */
    GFX3D_RC_PRIMARY,   /* the interpolated colour */
    GFX3D_RC_SECONDARY, /* the interpolated specular colour, alpha 0 */
    GFX3D_RC_TEXTURE0,  /* stage 0's texel, 0 untextured */
    GFX3D_RC_TEXTURE1,
    GFX3D_RC_SPARE0,                /* 0 at first, but for its alpha, which is texture 0's */
    GFX3D_RC_SPARE1,                /* 0 at first */
    GFX3D_RC_SPARE0_PLUS_SECONDARY, /* the final stage's: clamped to 1 with clamp_sum */
    GFX3D_RC_E_TIMES_F,             /* the final stage's */
    GFX3D_RC_TEXTURE2,              /* stage 2's texel, 0 untextured */
    GFX3D_RC_CONSTANT2,             /* the combiner's constant[2] */
    GFX3D_RC_REGISTERS
} gfx3d_rc_register_t;

/* What an input makes of the value x it reads. */
typedef enum gfx3d_rc_mapping_t {
    GFX3D_RC_UNSIGNED_IDENTITY, /* max(x, 0) */
    GFX3D_RC_UNSIGNED_INVERT,   /* 1 - max(x, 0) */
    GFX3D_RC_EXPAND_NORMAL,     /* 2 max(x, 0) - 1 */
    GFX3D_RC_EXPAND_NEGATE,     /* 1 - 2 max(x, 0) */
    GFX3D_RC_HALF_BIAS_NORMAL,  /* max(x, 0) - 128/255 */
    GFX3D_RC_HALF_BIAS_NEGATE,  /* 128/255 - max(x, 0) */
    GFX3D_RC_SIGNED_IDENTITY,   /* x */
    GFX3D_RC_SIGNED_NEGATE      /* -x */
} gfx3d_rc_mapping_t;

/* An input: a register's colour or its alpha on every channel; in an alpha, the alpha or the blue, which alpha
   names here too. */
typedef struct gfx3d_rc_input_t {
    uint8_t reg;     /* gfx3d_rc_register_t; past the last, ZERO */
    uint8_t alpha;   /* the alpha in a colour; the alpha, not the blue, in an alpha */
    uint8_t mapping; /* gfx3d_rc_mapping_t */
} gfx3d_rc_input_t;

typedef enum gfx3d_rc_scale_t {
    GFX3D_RC_SCALE_ONE,
    GFX3D_RC_SCALE_TWO,
    GFX3D_RC_SCALE_FOUR,
    GFX3D_RC_SCALE_HALF /* rounded down */
} gfx3d_rc_scale_t;

/* The colour or alpha half of a general stage: products a * b and c * d, or with ab_dot and cd_dot (colour only)
   their dot products on every channel, and their sum, or with mux c * d where spare 0's alpha is 128/255 or more, or
   under the combiner's mux_lsb odd, and a * b where not. Each is rounded to 255ths, less 128/255 with bias, scaled,
   held to the precision's range, and written to its register; ZERO writes none. The stage reads every register before it writes any. */
typedef struct gfx3d_rc_half_t {
    gfx3d_rc_input_t a, b, c, d;
    uint8_t          ab_out, cd_out, sum_out; /* gfx3d_rc_register_t */
    uint8_t          ab_dot, cd_dot, mux;
    uint8_t          scale; /* gfx3d_rc_scale_t */
    uint8_t          bias;
} gfx3d_rc_half_t;

typedef struct gfx3d_rc_stage_t {
    gfx3d_rc_half_t rgb;
    gfx3d_rc_half_t alpha;
} gfx3d_rc_stage_t;

/* The final stage: SPARE0_PLUS_SECONDARY and E_TIMES_F from the stages' registers, then a colour of
   a * b + (1 - a) * c + d, rounded to 255ths before d, and an alpha of g's, both held to 0 to 1. */
typedef struct gfx3d_rc_final_t {
    gfx3d_rc_input_t a, b, c, d, e, f, g;
    uint8_t          clamp_sum;
} gfx3d_rc_final_t;

/* The range a general stage holds its outputs to: -1 to 1, or 0 to 1, as an 8-bit combiner whose stage is
   a * b + c * d into one register holds them. */
typedef enum gfx3d_rc_precision_t {
    GFX3D_RC_SIGNED,
    GFX3D_RC_UNSIGNED
} gfx3d_rc_precision_t;

/* Bytes, so the states that carry one stay small to compare. */
typedef struct gfx3d_register_combiner_t {
    uint8_t          precision; /* gfx3d_rc_precision_t */
    uint8_t          stages;    /* the general stages that run, from stage 0 */
    /* a mux selects by the lowest bit of spare 0's alpha, not its top (doc/gfx3d/rules.md) */
    uint8_t          mux_lsb;
    gfx3d_rc_stage_t stage[GFX3D_RC_STAGES];
    gfx3d_rc_final_t final;
    uint32_t         constant[GFX3D_RC_CONSTANTS]; /* ARGB8888 */
} gfx3d_register_combiner_t;

/* The levels of a texture that hold texels. A level of detail on one that does not takes the next one, as a Voodoo
   TMU with the odd or the even maps of a texture split across two does. */
typedef enum gfx3d_parity_t {
    GFX3D_PARITY_ANY,
    GFX3D_PARITY_ODD,
    GFX3D_PARITY_EVEN
} gfx3d_parity_t;

/* How a texture's coordinates read past its map. The last four's map is GFX3D_WRAP_CLAMP's: clamp_width by
   clamp_height texels of the level where they are set, else the level. */
typedef enum gfx3d_wrap_t {
    GFX3D_WRAP_REPEAT,
    GFX3D_WRAP_MIRROR,
    GFX3D_WRAP_CLAMP,
    GFX3D_WRAP_BORDER, /* a texel outside the map is the texture's border_color */
    /* the odd repeats complemented in whole 4096ths of the map, s becoming -(floor(4096 s) + 1) / 4096, then
       repeated: a filter's taps wrap rather than mirror, as the 3dfx TMU mirrors its S and T */
    GFX3D_WRAP_MIRROR_COMPLEMENT,
    /* mirrored once about 0: a texel c below 0 is texel -1 - c (s read as |s|), and one past the map the edge texel */
    GFX3D_WRAP_MIRROR_ONCE,
    /* mirrored once about 0 as _MIRROR_ONCE, and a texel past the map border_color */
    GFX3D_WRAP_MIRROR_ONCE_BORDER,
    /* OpenGL 1.0's clamp: the coordinate held to the map before the filter, 0 to its texels (s 0 to 1 when the map is
       the level); the nearest texel is then GFX3D_WRAP_CLAMP's, and a bilinear tap outside the map reads border_color,
       so at the map's edge the edge texel and the border weigh half each */
    GFX3D_WRAP_CLAMP_GL,
    GFX3D_WRAP_MIRROR_ONCE_GL /* s read as |s|, then _CLAMP_GL's */
} gfx3d_wrap_t;

/* Telling of bytes written into a memory, at base + offset, after they were written. */
typedef void (*gfx3d_written_t)(void *priv, uint32_t offset, uint32_t size);

/* Emulated memory: byte a at base + a, or in a paged memory at base + (e - e % 2^page_shift) + ((a % 2^page_shift)
   xor (e % 2^page_shift)), e = pages[a >> page_shift], as tile regions remap video memory in blocks or a page table
   maps system memory: an entry's low bits swap the blocks of its page they name, as memory interleaved across banks
   lies, 0 where the page lies in order. Reads at a beyond size return 0, writes there are dropped. Every page, and
   every block its entry's lowest set bit spans, holds whole pixels of each buffer drawn into it. A memory is paged or
   not for good; its pages change only while nothing draws, after a synchronize. */
typedef struct gfx3d_memory_t {
    uint8_t        *base;
    uint32_t        size;
    const uint32_t *pages; /* byte offsets of the pages from base, the bits below page_shift the swap; NULL: not paged */
    unsigned int    page_shift;
    /* told of the bytes drawing writes, on the thread that draws, by the time they are in memory, as for memory the
       CPU runs code from; NULL: nothing told */
    gfx3d_written_t written;
    void           *written_priv;
} gfx3d_memory_t;

/* How the pixels of a buffer or a texture level follow one another in memory: in rows; in tiles side by side along
   bands of rows (a buffer's; a texture's levels take theirs from tiled_levels); in a Morton order, the bits of x
   and y interleaved from x's lowest, or compact, only the bits both axes have, the longer axis's others above them,
   so a level that is not square lies without gaps; or in a block swizzle (a buffer's alone, gfx3d_swizzle_t). */
typedef enum gfx3d_layout_t {
    GFX3D_LAYOUT_ROWS,
    GFX3D_LAYOUT_TILES,
    GFX3D_LAYOUT_MORTON,
    GFX3D_LAYOUT_COMPACT_MORTON,
    GFX3D_LAYOUT_SWIZZLE
} gfx3d_layout_t;

/* Whether a layout keeps pixels along rows, in rows or in tiles, where gfx3d_address_rows finds them. */
static inline int
gfx3d_layout_rows(gfx3d_layout_t layout)
{
    return (layout == GFX3D_LAYOUT_ROWS) || (layout == GFX3D_LAYOUT_TILES);
}

/* Whether a layout is a Morton order. */
static inline int
gfx3d_layout_morton(gfx3d_layout_t layout)
{
    return (layout == GFX3D_LAYOUT_MORTON) || (layout == GFX3D_LAYOUT_COMPACT_MORTON);
}

/* The 16 low bits of v at the even bits. */
static inline uint32_t
gfx3d_morton_spread(uint32_t v)
{
    v &= 0xffff;
    v = (v | (v << 8)) & 0x00ff00ff;
    v = (v | (v << 4)) & 0x0f0f0f0f;
    v = (v | (v << 2)) & 0x33333333;
    return (v | (v << 1)) & 0x55555555;
}

/* The index of pixel (x, y) of 2^log2_width x 2^log2_height in a Morton order, each axis up to 16 bits; x and y
   wrap at the size. */
static inline uint32_t
gfx3d_morton_index(gfx3d_layout_t layout, uint32_t x, uint32_t y, unsigned int log2_width, unsigned int log2_height)
{
    const unsigned int shared = (log2_width < log2_height) ? log2_width : log2_height;
    uint32_t           above  = 0;

    x &= (1u << log2_width) - 1;
    y &= (1u << log2_height) - 1;
    if (layout == GFX3D_LAYOUT_COMPACT_MORTON) {
        above = ((log2_width > shared) ? (x >> shared) : (y >> shared)) << (2 * shared);
        x &= (1u << shared) - 1;
        y &= (1u << shared) - 1;
    }
    return above | gfx3d_morton_spread(x) | (gfx3d_morton_spread(y) << 1);
}

#define GFX3D_MAX_LEVELS 12
#define GFX3D_CUBE_FACES 6 /* +X, -X, +Y, -Y, +Z, -Z */

#define GFX3D_SWIZZLE_BITS 12

/* An address bit of a block swizzle: the parity (XOR) of the bits it picks of x, of y and of the block number. */
typedef struct gfx3d_swizzle_bit_t {
    uint32_t x;
    uint32_t y;
    uint32_t block;
} gfx3d_swizzle_bit_t;

/* A block swizzle: pixels in blocks of 2^log2_block_width x 2^log2_block_height, numbered along rows of
   pitch / (2^log2_block_width * a pixel's bytes) blocks, pixel (x, y)'s block being
   (y >> log2_block_height) * that + (x >> log2_block_width). Bit i of a pixel's byte address from the buffer's
   offset, below low_bits, is the parity of the bits bit[i] picks; the bits from low_bits up are the block number
   >> block_bits, the block number's low bits the masks place below them. The bits under a pixel's size pick
   nothing. */
typedef struct gfx3d_swizzle_t {
    unsigned int        log2_block_width; /* pixels */
    unsigned int        log2_block_height;
    unsigned int        low_bits; /* at most GFX3D_SWIZZLE_BITS */
    unsigned int        block_bits;
    gfx3d_swizzle_bit_t bit[GFX3D_SWIZZLE_BITS];
} gfx3d_swizzle_t;

/* Where a buffer keeps its pixels, as its layout says: rows pitch bytes apart; tiles of 2^log2_tile_width bytes by
   2^log2_tile_height rows side by side along bands of rows, the bands pitch bytes apart, a tile row holding whole
   pixels; a Morton order of 2^log2_width x 2^log2_height pixels; or the block swizzle swizzle, pitch bytes a row of
   pixels. In rows or tiles a buffer may hold every 2^log2_interleave-th row alone, as each of two cards drawing
   alternate rows keeps them: rows y with (y & (2^log2_interleave - 1)) == phase, row y as its own row
   y >> log2_interleave. Draws and fills leave out the rows their buffers do not hold; a blit's buffers and a compose
   layer's source hold every row. */
typedef struct gfx3d_buffer_t {
    uint32_t       offset; /* bytes of pixel (0, 0) */
    uint32_t       pitch;  /* bytes */
    gfx3d_layout_t layout;
    unsigned int   log2_tile_width; /* tiles */
    unsigned int   log2_tile_height;
    unsigned int   log2_width; /* Morton */
    unsigned int   log2_height;
    /* the memory the buffer lies in; NULL: the memory drawn to. A draw to a buffer in other memory is drawn at once,
       on the caller's thread, by the interpreter. */
    const gfx3d_memory_t *memory;
    unsigned int          log2_interleave; /* 0: every row */
    unsigned int          phase;
    /* GFX3D_LAYOUT_SWIZZLE's; it stays as it is while the buffer is drawn to or read */
    const gfx3d_swizzle_t *swizzle;
    /* byte a of the buffer, where its layout puts it, lies at a xor byte_xor, 0 to 3, before the memory's pages place
       it: 1 swaps the bytes of each 16-bit word, 3 reverses those of each 32-bit word, 2 swaps its 16-bit halves, as
       a big-endian buffer is read by a little-endian host. Draws, fills and blits read and write through it, a pixel
       at a time; a compose layer reads its buffer as stored. The interpreter draws it; the span compilers and the GPU
       backends refuse it. */
    uint32_t byte_xor;
} gfx3d_buffer_t;

/* Whether a buffer holds row y. */
static inline int
gfx3d_buffer_holds_row(const gfx3d_buffer_t *b, int y)
{
    return ((uint32_t) y & ((1u << b->log2_interleave) - 1)) == b->phase;
}

/* Of a buffer in a block swizzle: the byte offset of pixel (x, y), bytes wide, from its offset; and the pixels from x
   towards x_end that follow it in memory without a gap, as far as the address bits above the pixel's bytes are x's
   lowest bits alone: never across a bit that another bit turns too, nor into the next block. */
extern uint32_t gfx3d_swizzle_offset(const gfx3d_buffer_t *b, uint32_t x, uint32_t y, unsigned int bytes);
extern int      gfx3d_swizzle_run(const gfx3d_buffer_t *b, int x, int x_end, unsigned int bytes);

/* Byte address of pixel (x, y), bytes wide, of a buffer stored in rows or tiles, not in a Morton order nor a swizzle;
   of a row the buffer holds when it interleaves. */
static inline uint32_t
gfx3d_address_rows(const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    const uint32_t in_row = (uint32_t) x * bytes;
    const uint32_t held   = (uint32_t) y >> b->log2_interleave;
    const uint32_t row    = held & ((1u << b->log2_tile_height) - 1);

    if (b->layout != GFX3D_LAYOUT_TILES)
        return b->offset + held * b->pitch + in_row;
    return b->offset + (held >> b->log2_tile_height) * b->pitch + (row << b->log2_tile_width)
        + ((in_row >> b->log2_tile_width) << (b->log2_tile_width + b->log2_tile_height)) + (in_row & ((1u << b->log2_tile_width) - 1));
}

/* Byte address of pixel (x, y), bytes wide, of a buffer. */
static inline uint32_t
gfx3d_address(const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    if (gfx3d_layout_rows(b->layout))
        return gfx3d_address_rows(b, x, y, bytes);
    if (b->layout == GFX3D_LAYOUT_SWIZZLE)
        return b->offset + gfx3d_swizzle_offset(b, (uint32_t) x, (uint32_t) y, bytes);
    return b->offset + gfx3d_morton_index(b->layout, (uint32_t) x, (uint32_t) y, b->log2_width, b->log2_height) * bytes;
}

/* Pixels from x towards x_end that follow pixel (x, y) in memory without a gap: one of a buffer whose bytes swap
   (byte_xor). */
static inline int
gfx3d_run(const gfx3d_buffer_t *b, int x, int x_end, unsigned int bytes)
{
    const uint32_t in_row = (uint32_t) x * bytes;
    int            n;

    if (b->byte_xor)
        return 1;
    if (!gfx3d_layout_rows(b->layout)) {
        if (b->layout == GFX3D_LAYOUT_SWIZZLE)
            return gfx3d_swizzle_run(b, x, x_end, bytes);
        return ((x & 1) || ((x_end - x) < 2)) ? 1 : 2; /* Morton: an even pixel and the next */
    }
    if (b->layout != GFX3D_LAYOUT_TILES)
        return x_end - x;
    n = (int) ((((in_row >> b->log2_tile_width) + 1) << b->log2_tile_width) - in_row) / (int) bytes;
    return (n < (x_end - x)) ? n : (x_end - x);
}

#define GFX3D_MAX_CLIP_RECTS 8

/* A rectangle of pixels, right and bottom exclusive, that clips a draw: with any including rectangle a pixel is
   drawn only inside one of them, and never inside an excluding one. */
typedef struct gfx3d_clip_rect_t {
    int left, top;
    int right, bottom;
    int exclude;
} gfx3d_clip_rect_t;

/* What a pixel keyed on its texels does with them, where the texture does not say key_nearest. */
typedef enum gfx3d_key_rule_t {
    GFX3D_KEY_RULE_ZERO,        /* a keyed texel the filter reads counts as 0, and the pixel is discarded when every one is */
    GFX3D_KEY_RULE_ANY,         /* the texels count as they are, and the pixel is discarded when any one read, in any
                                   level, is keyed */
    GFX3D_KEY_RULE_NEARER_LEVEL /* the texels count as they are, and the pixel is discarded when the texel nearest the
                                   sample in the level nearer it is keyed */
} gfx3d_key_rule_t;

/* An order of a level's texels, or of its blocks in an S3TC or VQ8 level: texel or block (u, v) is the u[u] ^ v[v] th,
   each in a place of its own below places; with places 0, every one of the level's places holds one. */
typedef struct gfx3d_texel_order_t {
    const uint32_t *u; /* one a column */
    const uint32_t *v; /* one a row */
    uint32_t        places;
} gfx3d_texel_order_t;

/* YUV to RGB: channel c (R, G, B) = clamp((coef[c][0] * Y + coef[c][1] * U + coef[c][2] * V + offset[c]) >> shift,
   0, 255), alpha FFh or AYUV8888's own. A 4:2:2 pixel takes its pair's chroma, the pair texels u & ~1 and u | 1; a
   4:2:0 texel (u, v) the chroma at (u >> 1, v >> 1) of its planes, a planar one's in general at u and v over the
   texels a byte of its planes covers. All zero: ITU-R BT.601. */
typedef struct gfx3d_yuv_matrix_t {
    int32_t      coef[3][3];
    int32_t      offset[3];
    unsigned int shift;
} gfx3d_yuv_matrix_t;

/* RGB to YUV, as a YUYV or UYVY destination stores a colour: Y = clamp((coef[0][0] * R + coef[0][1] * G
   + coef[0][2] * B + offset[0]) >> shift, 0, 255), then U (row 1) and V (row 2) the same with coef[c][3] times that Y
   added; a negative sum is 0, and coef[0][3] is not read. All zero: ITU-R BT.601 at Y 16-235, as gfx3d_bt601 takes it
   back. */
typedef struct gfx3d_rgb_yuv_matrix_t {
    int32_t      coef[3][4];
    int32_t      offset[3];
    unsigned int shift;
} gfx3d_rgb_yuv_matrix_t;

#define GFX3D_ZERO_EXTEND_COLOR 2 /* a texture's zero_extend: the colours alone */

#define GFX3D_SIGNED_RGB        1 /* a texture's signed_channels: red, green and blue, or the intensity or luminance */
#define GFX3D_SIGNED_ALPHA      2 /* and its alpha */

#define GFX3D_TEXEL_KEYS 2

typedef struct gfx3d_texture_t {
    gfx3d_format_t       format;
    unsigned int         log2_width;
    unsigned int         log2_height;
    uint32_t             clamp_width; /* texels GFX3D_WRAP_CLAMP keeps to on the base level, as the wraps after
                                         GFX3D_WRAP_MIRROR_COMPLEMENT do; 0: the map size */
    uint32_t             clamp_height;
    unsigned int         levels;
    uint32_t             level_offset[GFX3D_MAX_LEVELS];
    uint32_t             level_pitch[GFX3D_MAX_LEVELS]; /* row pitch in texels; 0: the level width */
    gfx3d_layout_t       layout;                        /* rows: level_pitch apart */
    /* A cube map: six faces of the map's size, or of their own (face_sizes), face f's level l at level_offset[l] +
       face_offset[f], modulo 2^32. Its stage reads its coordinates (s, t, w) as the direction (x, y, z) it looks along,
       at any positive scale, and interpolates them linearly across the screen, never divided by w nor, under
       perspective, taken times it: a caller gives them times the reciprocal W for perspective. The face is that of the
       direction's largest component, x before y before z on a tie (Mesa's swrast); its coordinates are OpenGL's and
       Direct3D's (OpenGL 1.3, "Cube Map Texture Selection"), and it is sampled as a map of its own, with the texture's
       wraps and filters, no filter reading across faces, at the footprint its face coordinates' derivatives give (or
       fixed_lod), under any lod_rule but GFX3D_LOD_TRIANGLE_W, which it does not take. A direction of no length,
       infinite or not a number samples the centre of face 0. Drawn by the interpreter alone, never bumped nor a bump
       map, never in spans. */
    int      cube;
    uint32_t face_offset[GFX3D_CUBE_FACES];
    /* faces of sizes of their own: face f a map of 2^face_log2_width[f] x 2^face_log2_height[f] texels, its rows its
       own width apart or in its face_order, sampled at that size and at the footprint its own texels give; such a cube
       map samples one level, the first, and clamp_width and clamp_height do not apply to it. 0: every face the map's
       size. */
    int          face_sizes;
    unsigned int face_log2_width[GFX3D_CUBE_FACES];
    unsigned int face_log2_height[GFX3D_CUBE_FACES];
    /* under face_sizes alone: face f's texels at the places face_order[f] gives them (gfx3d_texel_order_t, one order of
       the face's size) from its offset, in place of its rows and of the texture's layout, tiles and order; the bytes it
       spans are those places'. Each stays as it is while the texture is drawn with. NULL: rows its own width apart.
       Without face_sizes not read. */
    const gfx3d_texel_order_t *face_order[GFX3D_CUBE_FACES];
    /* YUV420, YUV410 and YUV_PLANAR, of one level: U (0) and V (1), a byte each of 2 x 2 texels, 4 x 4 for YUV410,
       2^chroma_log2[0] x 2^chroma_log2[1] for YUV_PLANAR, in planes of their own in its memory, in rows chroma_pitch
       bytes apart; 0: the map's width over the texels a byte covers across, at least 1 */
    uint32_t chroma_offset[2];
    uint32_t chroma_pitch[2];
    /* YUV_PLANAR: the log2 of the texels a byte of U or V covers across (0) and down (1), 0 to 2, above 2 as 2 */
    unsigned int chroma_log2[2];
    /* a planar YUV texture's Y, U and V each filtered in its own plane at the stage's coordinates, then converted
       through yuv, alpha FFh: U and V at Y's coordinate in texels over the texels a byte of theirs covers on the axis,
       in a plane of ceil(n / those texels) where Y's wrap keeps to n texels, with the texture's filters, wraps and
       weight_bits. A tap past a plane under a wrap to the border reads that plane's byte of border_color as AYUV8888
       stores it; no tap is keyed. 0: each texel takes the U and V nearest it, converted before the filter. Sampled by
       the interpreter alone (doc/gfx3d/rules.md). */
    int chroma_filtered;
    /* one a level, in place of layout and level_pitch; they stay as they are while the texture is drawn with. NULL:
       layout */
    const gfx3d_texel_order_t *order;
    /* the levels stored in tiles, bit l for level l: tiles of 2^log2_tile_width bytes by 2^log2_tile_height rows
       side by side along bands of rows, as gfx3d_buffer_t tiles a buffer; a level's rows hold whole tiles */
    uint32_t             tiled_levels;
    unsigned int         log2_tile_width;
    unsigned int         log2_tile_height;
    const uint32_t      *palette;                       /* 256 ARGB8888 entries for CI4 and CI8 */
    /* VQ8's 256 blocks of 4 ARGB8888 texels, upper left, upper right, lower left, lower right; codebook_id names
       what they hold: another id is another codebook, and the blocks stay as they are while drawing is pending that
       names one. NULL: every texel is 0. */
    const uint32_t *codebook;
    uint64_t        codebook_id;
    /* a CI8 texel's palette index: index_base | ((byte >> index_shift) & index_mask) */
    uint8_t            index_shift;
    uint8_t            index_mask;
    uint8_t            index_base;
    gfx3d_wrap_t       wrap_s;
    gfx3d_wrap_t       wrap_t;
    uint32_t           border_color; /* ARGB8888, keyed only under key_nearest */
    gfx3d_filter_t     mag_filter;
    gfx3d_filter_t     min_filter;
    gfx3d_mip_filter_t mip_filter;
    gfx3d_lod_rule_t   lod_rule;
    gfx3d_parity_t     level_parity;
    float              texel_offset; /* added to a coordinate in texels of the level sampled, as NV3 samples */
    int                fixed_lod; /* use lod instead of deriving it from the texture coordinates */
    float              lod;
    float              lod_bias;
    /* the biased level of detail held to at least it, a NaN to it, before the magnify or minify choice, as OpenGL's
       minimum level of detail holds it (OpenGL 1.2, "Mipmapping"): above 0 the texture minifies at that level or past
       it; 0 or below changes nothing. Read where lod_bias is, not by fixed spans. */
    float              min_lod;
    /* anisotropic filtering under GFX3D_LOD_FOOTPRINT and _FOOTPRINT_LINEAR, by EXT_texture_filter_anisotropic's
       footprint rule: 0 or 1 off, else the most samples a pixel takes, 16 at most. With Pmax and Pmin the longer and
       shorter of a pixel's derivatives across, (du/dx, dv/dx), and down, in texels of the base level, the one down
       the longer when they are as long, a pixel that minifies samples N = min(ceil(Pmax / Pmin), max_aniso) times
       by the min and mip filters at the level of detail log2(Pmax / N), biased and bounded as any, at its
       coordinates plus ((i + 0.5) / N - 0.5) times the longer derivative for i 0 to N - 1, and takes each channel's
       mean, rounded down. A pixel that magnifies samples once, as do a keyed texture, a cube map, a bumped stage, a
       fixed level of detail and gfx3d_draw_spans. No source gives a chip's taps: an approximation
       (doc/gfx3d/rules.md). Sampled by the interpreter alone. */
    unsigned int max_aniso;
    /* bilinear weights: 0 lerps twice with 8-bit weights; n weighs the four texels in one sum, with n fraction bits
       an axis */
    unsigned int       weight_bits;
    gfx3d_filter_rule_t filter_rule;
    gfx3d_yuv_matrix_t  yuv;           /* of a YUYV, UYVY, AYUV8888 or planar texel */
    int                signed_chroma; /* YUV: U and V are two's complement */
    /* channels stored as two's complement, of GFX3D_SIGNED_RGB, _ALPHA or both: each one's top bit flipped as the
       format stores it, before widening and the filter, so it reads biased by half its range as DUDV88's do (a byte
       of 10h, +16, reads 90h), the filter weighs it linearly, and GFX3D_RC_HALF_BIAS_NORMAL reads it back signed.
       The keys compare the texel flipped; the border keeps its own. A format whose texels do not store their channels
       (CI4, CI8, the block and codebook formats), a YUV one, whose U and V signed_chroma takes, and a bump format
       ignore it; I8's one byte, colour and alpha, flips under either. 0: unsigned. Sampled by the interpreter alone. */
    unsigned int        signed_channels;
    int                pair_chroma;   /* 4:2:2: an odd texel takes its own pair's chroma, not the mean with the next */
    int                 zero_extend;   /* channels under 8 bits widen with zero low bits, not their high bits; of
                                          GFX3D_ZERO_EXTEND_COLOR the colours alone, the alpha with its high bits */
    int                opaque;        /* a texel read from memory has an alpha of FFh; the border keeps its own */
    uint32_t            byte_xor;      /* of the bytes of every level, its chroma planes too, as gfx3d_buffer_t's */
    /* a texel matches the keys when any of them holds for its value: the palette index of CI4 and CI8 texels, or
       under key_color their colour from the palette, else their ARGB8888 as stored, before opaque. A texel the filter
       reads that matches reads as 0, and the pixel is discarded when every one does, or as key_rule says. Under
       key_nearest the keys compare only the texel the nearest filter reads in the first level sampled, the border
       colour included: a match discards the pixel, and the filter reads every texel as it is. */
    gfx3d_texel_key_t     key[GFX3D_TEXEL_KEYS];
    int                   key_nearest;
    gfx3d_key_rule_t      key_rule;  /* unless key_nearest */
    int                   key_color; /* the keys compare CI4 and CI8 texels' palette colour, not their index */
    const gfx3d_memory_t *memory;    /* texel memory; NULL: the memory drawn to */
    /* identity of the texels in memory of their own, for a backend that keeps copies, as long as they stay as they
       are: an owner that counts the writes to the memory names them cheaply by that count; 0: none, compared with
       the copy on every draw, a pass over every texel */
    uint64_t memory_id;
    /* a level's texel memory in place of memory, for a chain split between memories; NULL: memory. A texture with
       one is sampled by the interpreter. */
    const gfx3d_memory_t *level_memory[GFX3D_MAX_LEVELS];
    /* gfx3d_draw_spans: the fraction bits of a span's S and T in a texel of the base level, 8 to 32; a texel of level l
       is 2^(span_coord_shift + l) */
    unsigned int span_coord_shift;
} gfx3d_texture_t;

/* Environment bump mapping, Direct3D's BUMPENVMAP: before stage target samples, a texel of map, sampled at the
   coordinates of slot coord (the vertex's tex[coord], a stage's or one no stage draws with), moves that stage's
   coordinates: s += matrix[0][0] du + matrix[0][1] dv and t += matrix[1][0] du + matrix[1][1] dv, du and dv the texel's
   red and green less 128, over 128, as a GFX3D_FMT_DUDV88 or _L6V5U5 texel reads. The stage's level of detail stays its
   unmoved coordinates'; the map's keys and alpha mask do not apply. gfx3d_draw draws it in the interpreter, the span
   compiler and the host backends leaving such draws to it; fixed spans do not bump. */
typedef struct gfx3d_bump_t {
    int             enable;
    unsigned int    target; /* a stage that samples */
    unsigned int    coord;  /* below GFX3D_MAX_TEXTURES */
    float           matrix[2][2];
    gfx3d_texture_t map;
    /* Direct3D's BUMPENVMAPLUMINANCE: stage target's filtered texel, each channel alpha included, taken times
       L' = L x lum_scale + lum_offset, L the map texel's blue over 255 (an L6V5U5 texel's L; DUDV88's FFh, 1), each
       product rounded down and held to 0 to 255. L' itself is not held, only the product. 0: BUMPENVMAP's, L' 1. */
    int   luminance;
    float lum_scale;
    float lum_offset;
} gfx3d_bump_t;

/* Compares a value as stored, a texel's or a destination pixel's, with a key. */
typedef enum gfx3d_key_mode_t {
    GFX3D_KEY_OFF,      /* never matches */
    GFX3D_KEY_EQUAL,    /* (v & mask) == (key & mask) */
    GFX3D_KEY_RANGE,    /* every channel of v within those of low and high, as format unpacks them */
    GFX3D_KEY_NOT_EQUAL /* (v & mask) != (key & mask) */
} gfx3d_key_mode_t;

typedef struct gfx3d_color_key_t {
    gfx3d_key_mode_t mode;
    gfx3d_format_t   format; /* RANGE */
    uint32_t         mask;   /* EQUAL */
    uint32_t         key;
    uint32_t         low; /* RANGE */
    uint32_t         high;
} gfx3d_color_key_t;

/* How a blend's weighed source and destination make the result. */
typedef enum gfx3d_blend_arithmetic_t {
    GFX3D_BLEND_TERMS,   /* each weighed by blend_product, the results added */
    GFX3D_BLEND_SUM_ONCE /* with GFX3D_BLEND_OP_ADD: (s * fs + d * fd + 127) / 255, the factors of 255 */
} gfx3d_blend_arithmetic_t;

/* How a fixed-point sum of a span (gfx3d_fixed_span_t) reads: bits of it from shift up, 0 where bit zero_bit of those
   is set, a sum that left its field at a thin draw's edge and comes back at the next pixel; zero_bit at or past bits,
   no such bit. As the ATI 3D Rage reads a colour channel, { 16, 9, 8 }, held to 255, and its depth, { 12, 17, 16 }.
   All zero, as gfx3d_state_reset leaves them: not a span state. */
typedef struct gfx3d_fixed_rule_t {
    uint8_t shift;
    uint8_t bits;
    uint8_t zero_bit;
} gfx3d_fixed_rule_t;

typedef struct gfx3d_state_t {
    /* destination */
    gfx3d_buffer_t color_buffer;
    gfx3d_format_t color_format;
    uint32_t       color_write_mask;        /* in the destination format */
    /* a raster operation on each bit of the colour in the destination format, after the blend and dither (S), and
       the destination as stored (D), as gfx3d_rop3 takes it with P 0, before color_write_mask; GFX3D_ROP_SRCCOPY by
       gfx3d_state_reset. Not of constant_color */
    uint8_t rop;
    /* a drawn pixel stores constant_color, in the destination format and through color_write_mask, in place of its
       colour: the colour's blend, destination alpha and dither do not apply, and the tests, the keys and the depth and
       stencil writes do as without it */
    int               color_constant;
    uint32_t          constant_color;
    int               clip_left, clip_top;     /* inclusive */
    int               clip_right, clip_bottom; /* exclusive */
    unsigned int      clip_rects;              /* those of clip_rect that clip */
    gfx3d_clip_rect_t clip_rect[GFX3D_MAX_CLIP_RECTS];

    /* depth buffer: unsigned fixed point of depth_bits bits */
    int             depth_test;
    int             depth_write;
    gfx3d_compare_t depth_func;
    gfx3d_buffer_t  depth_buffer;
    unsigned int    depth_bits;  /* 16, 24 (in 32-bit words) or 32 */
    unsigned int    depth_shift; /* the depth's lowest bit in its word: 0, or 8 for 24 bits in [31:8] */
    gfx3d_depth_source_t depth_source;
    gfx3d_depth_float_t  depth_float; /* GFX3D_DEPTH_Z_FLOAT's and GFX3D_DEPTH_W_FLOAT's layout; all 0 as before */
    int32_t              depth_bias; /* added to the depth as stored, held to its range */
    /* times a triangle's greater depth step, along a row or down a column, in the depth's stored units, added before
       depth_bias, the sum held to the range, as glPolygonOffset's factor and Direct3D 9's slope-scaled depth bias
       weigh the slope: lines and points take none but depth_slope, nor a depth from w */
    float depth_slope_bias;
    /* nonzero: the depth step depth_slope_bias weighs in place of the draw's own, a line's or point's none: that of
       the polygon a draw outlines, as glPolygonOffset offsets a polygon drawn as lines or points by its own slope
       (gfx3d_depth_slope_of) */
    float depth_slope;
    /* the depth test compares depth_constant, as stored, in place of the pixel's depth, which a write still stores */
    int      depth_test_constant;
    uint32_t depth_constant;

    /* the stencil byte in the depth buffer's 32-bit words, at stencil_shift: with the test on, the depth test waits;
       a pixel the alpha test or a texel key discards leaves the stencil as it is, and every other pixel takes the
       operation for its results, its stencil written through stencil_write_mask, and is then drawn only if both
       passed. The test is stencil_func(stencil_ref & stencil_mask, stored & stencil_mask). */
    int                stencil_test;
    unsigned int       stencil_shift;
    gfx3d_compare_t    stencil_func;
    uint8_t            stencil_ref;
    uint8_t            stencil_mask;
    uint8_t            stencil_write_mask;
    gfx3d_stencil_op_t stencil_fail;       /* the stencil test failed */
    gfx3d_stencil_op_t stencil_depth_fail; /* it passed and the depth test failed */
    gfx3d_stencil_op_t stencil_pass;       /* both passed, or the depth test is off */

    /* the draw adds the pixels it walks to its renderer's counters (gfx3d_counters_t, gfx3d_renderer_counters). Drawn
       by the interpreter alone. */
    int count_pixels;

    /* colour */
    int                      gouraud; /* 0: the colour of the first vertex for every pixel */
    int                      specular;
    unsigned int             textures;    /* stages that sample, from stage 0; 0: untextured */
    int                      perspective; /* texture coordinates are divided by w per pixel */
    gfx3d_tex_func_t         texture_function;
    gfx3d_texture_t          texture[GFX3D_MAX_TEXTURES];
    gfx3d_bump_t             bump;
    int                      combine; /* the combiner makes the colour, not texture_function */
    gfx3d_combiner_t         combiner;
    /* the register combiner makes the colour, not the combiner or texture_function; specular and fog follow it */
    int                       register_combine;
    gfx3d_register_combiner_t register_combiner;
    gfx3d_texel_alpha_mask_t texel_alpha_mask;
    int                      diffuse_texel; /* the diffuse colour stands in for the texel's; its alpha stays */

    /* the fog unit applies; that of the texture functions gives the colour at a fog of 1, fog_color at 0 */
    int      fog;
    uint32_t fog_color; /* RGB888 */
    gfx3d_fog_table_t fog_from_table;
    uint8_t           fog_table[256];
    uint8_t           fog_table_delta[64]; /* GFX3D_FOG_TABLE_W's */

    /* a pixel whose bit is clear is dropped before the depth test: row y & 31, bit 31 - (x & 31) */
    int      stipple;
    uint32_t stipple_pattern[32];

    int                 alpha_test;
    gfx3d_compare_t     alpha_func;
    uint8_t             alpha_ref;
    gfx3d_alpha_input_t alpha_test_input;
    gfx3d_color_op_t    color_op;

    int                blend;
    gfx3d_blend_t      blend_src;
    gfx3d_blend_t      blend_dst;
    gfx3d_blend_op_t   blend_op;
    uint32_t           blend_color; /* ARGB8888, the constant GFX3D_BLEND_CONST_COLOR and the others weigh by */
    /* a pixel whose stored destination matches is dropped before its depth and colour are written (OFF: none) */
    gfx3d_color_key_t  dest_key;
    gfx3d_product_t    blend_product; /* how a blend weighs the source and the destination by their factors */
    gfx3d_blend_arithmetic_t blend_arithmetic; /* how a blend adds the two */
    int                blend_wrap;    /* a blended channel wraps modulo 256 instead of clamping to 0-255 */
    gfx3d_dest_alpha_t dest_alpha;
    int                dest_zero_extend; /* the destination's channels under 8 bits widen as a texture's zero_extend */
    /* gfx3d_smooth_t bits: a primitive of a kind set draws each pixel where it holds any of 16 points, a 4 x 4 grid at
       the centres of the pixel's sixteenths, its alpha after the texture, colour sum and fog weighed by the n it holds,
       (alpha * n + 8) / 16, before the alpha test and the blend, as OpenGL applies a smoothed point's, line's or
       polygon's coverage (OpenGL 1.5, "Antialiasing Application"): a point of gfx3d_point the disc of its size, a line
       the rectangle of its width, at least 1, along it, unstippled, and a triangle itself, its attributes as its planes
       have them at each pixel's centre; gfx3d_point's square of an unsmoothed point is no polygon. Of two triangles
       sharing an edge, one holds a sample right on it. No multisample, no coverage mask; the interpreter draws the
       smoothed primitives, and a state's others as it has none. */
    uint8_t smooth;
    /* the depth buffer holds the destination alpha in its words' low byte, as the 3dfx Voodoo's alpha planes: a blend
       and dest_alpha read the destination alpha there, and a depth write stores the alpha the pixel leaves, its other
       bits 0, in place of its depth, after the colour */
    int alpha_in_depth;

    gfx3d_dither_kind_t   dither;
    gfx3d_dither_matrix_t dither_matrix;
    uint8_t               dither_red_max; /* the largest red a dither gives, in the destination's bits; 0: any */
    /* a blend reads each destination colour channel of b bits under 8, 0 aside, raised by 2^(8-b) * (8 - t) / 16
       rounded down, plus one, held to 255, t the threshold of dither_matrix at the pixel: the dither the 3dfx Voodoo
       added taken back, with or without a dither of this draw's */
    int                   dither_subtract;
    int                   round; /* without dither: round to the destination's precision, not truncate */

    /* how gfx3d_draw_spans reads the sums of its spans' colour channels and depth; a state that sets span_color is a
       span state, which gfx3d_draw, gfx3d_line and the other primitives draw nothing of */
    gfx3d_fixed_rule_t span_color;
    gfx3d_fixed_rule_t span_depth;
    int                span_mask_filtered; /* a span state's texel alpha mask reads the filtered texel, not the nearest */
    /* a span state dithers by X error diffusion in place of dither: each colour channel of b bits under 8, the error
       carried from the pixel before added, held to 0 to 255 and taken to b bits; the error it leaves is the difference
       from that level widened back, (q * 255 + max / 2) / max; a new row starts from no error with
       span_diffuse_row_reset. Without it, a span state that packs a pixel undithered ends the carry. */
    int span_diffuse;
    int span_diffuse_row_reset;
    /* a span state's colour channel that after the blend equals the destination's as read keeps the destination's bits,
       dithered or not, as the 3D Rage keeps a blended channel of 15 and 16 bits */
    int span_keep_equal;
} gfx3d_state_t;

/* A texture stage's coordinates. With perspective, s and t hold s*w and t*w across a span and w is the reciprocal
   homogeneous w; otherwise s and t are used as they are. s and t are normalized: 1.0 is the texture width or
   height. */
typedef struct gfx3d_coord_t {
    float s, t, w;
} gfx3d_coord_t;

/* Attributes interpolated across a span. Colours are 0-255, z is 0-1, fog is 0-1; w is a W apart from z and the
   stages' w, which a depth or fog may take, as the 3dfx Voodoo's from its own iterator. The span compiler holds the
   first 16 floats, the first two stages' coordinates among them. pad, unread, rounds the size up to whole vectors of
   four floats, so a copy moves whole vectors: one that ended in part of a vector would leave the span compiler's next
   load of it waiting on two stores. */
typedef struct gfx3d_attr_t {
    float         z;
    float         r, g, b, a;
    float         sr, sg, sb;
    float         fog;
    gfx3d_coord_t tex[GFX3D_MAX_TEXTURES];
    float         w;
    float         pad;
} gfx3d_attr_t;

typedef struct gfx3d_vertex_t {
    float        x, y; /* screen position in pixels */
    gfx3d_attr_t attr;
    float        lod[GFX3D_MAX_TEXTURES]; /* a triangle's, under GFX3D_LOD_TRIANGLE_W, its first vertex's; else unread */
} gfx3d_vertex_t;

/* The errors X error diffusion carries from a span's pixel to the next, across spans and draws: the caller's, from no
   error while valid is 0; y the row of the last pixel. */
typedef struct gfx3d_dither_carry_t {
    int valid;
    int y;
    int err[3]; /* red, green, blue */
} gfx3d_dither_carry_t;

/* How a colour reduces to a destination format of fewer bits a channel, as a span state with the same dither,
   dither_matrix, dither_red_max, span_diffuse, span_diffuse_row_reset and round reduces its pixels. All zero:
   truncated. */
typedef struct gfx3d_reduce_t {
    gfx3d_dither_kind_t   dither;
    gfx3d_dither_matrix_t matrix;
    uint8_t               red_max; /* the largest red a dither or the diffusion gives, in the destination's bits; 0: any */
    int                   diffuse; /* X error diffusion in place of dither */
    int                   diffuse_row_reset;
    int                   round;
} gfx3d_reduce_t;

/* A fixed-point sum along a span: at its first pixel, its change from a pixel to the next, and that change's own change
   from a pixel to the next, 0 for a sum that changes evenly. */
typedef struct gfx3d_fixed_t {
    int64_t at;
    int64_t step;
    int64_t step2;
} gfx3d_fixed_t;

/* Pixels x to x + n - 1 of row y, drawn from x up, with their sums at x: each colour channel's and the depth's, read
   as the state's span rules say, and the first texture's S and T by its span_coord_shift, their change along the
   row at a pixel being dS/dx and dT/dx there; sy and ty are dS/dy and dT/dy along the row, for the level of detail. */
typedef struct gfx3d_fixed_span_t {
    int           y;
    int           x;
    int           n;
    gfx3d_fixed_t r, g, b, a, z;
    gfx3d_fixed_t s, t, sy, ty;
} gfx3d_fixed_span_t;

/* A rectangle of pixels in video memory that all become one value. */
typedef struct gfx3d_fill_t {
    gfx3d_buffer_t buffer;
    unsigned int bytes;                    /* per pixel */
    int          left, top, right, bottom; /* pixels; right and bottom exclusive */
    uint32_t     value;                    /* the pixel as video memory holds it */
} gfx3d_fill_t;

/* An ordered dither of 8-bit channels into fewer bits: a channel c that a format stores in n bits takes c >> (8 - n),
   or one more, short of 2^n, where bit x & 15 of pattern[channel][f][y & 15] is set, f the fraction of a step c lies
   above that in eighths: the top three bits c drops, 0 below them. */
typedef struct gfx3d_dither_t {
    uint16_t pattern[4][8][16]; /* alpha, red, green, blue */
} gfx3d_dither_t;

/* 2D blits. P (the pattern), S (the source) and D (the destination) are pixels as the destination format stores
   them, of its bytes per pixel, or at the blit's precision, and the raster operation and the keys work on their bits,
   the write mask on the destination's. */

/* The pixels a blit's raster operation and keys work on. */
typedef enum gfx3d_blit_precision_t {
    GFX3D_BLIT_STORED, /* as the destination format stores them */
    /* red, green and blue of 10 bits, in bits 29-20, 19-10 and 9-0: P, S, the keys and xor_value as given, but S of a
       gradient and of a surface, and D, each channel widened to 10 bits with zero low bits, a surface's texel
       converted by bytes as a destination pixel; the result stored in the destination format, alpha 0, each channel
       from its top 8 bits, through the blit's dither where the format holds fewer */
    GFX3D_BLIT_RGB10
} gfx3d_blit_precision_t;

/* Pixels of a format in a buffer. A format without whole bytes a pixel (CI4, compressed) blits nothing, but I1 and
   I4: pixel x of a row of those, of n bits, is bits x * n to x * n + n - 1 along it, a byte's first pixel in its top
   bits, or with lsb_first in its low ones. They blit in rows (GFX3D_LAYOUT_ROWS) at GFX3D_BLIT_STORED with no blend
   of S, a source of them nearest by GFX3D_CONVERT_BYTES; any other blit of them draws nothing. */
typedef struct gfx3d_surface_t {
    gfx3d_buffer_t buffer; /* memory NULL: the memory drawn to */
    gfx3d_format_t format;
    int            wrap; /* addresses wrap modulo the memory's size, a power of two, instead of missing it */
    int            lsb_first; /* I1, I4 */
} gfx3d_surface_t;

typedef enum gfx3d_pattern_kind_t {
    GFX3D_PATTERN_SOLID, /* the foreground */
    GFX3D_PATTERN_MONO,
    GFX3D_PATTERN_COLOR
} gfx3d_pattern_kind_t;

/* P at (x, y) is the pattern's pixel ((x + origin_x) mod width, (y + origin_y) mod height), width and height
   2^log2_width and 2^log2_height. A mono row's pixel c is bit c when lsb_first, else bit c ^ 7 (bytes MSB first),
   of rows[r], or of a mono pattern of 64 in a row or a column pixel k of one string, k % 32 of rows[k / 32]; a set
   bit is the foreground, a clear one the background, or no store when transparent. A colour pattern's pixel in row
   r and column c is pixels[r * width + c], 64 pixels at most: 8 by 8, or 64 in a row or a column. */
typedef struct gfx3d_pattern_t {
    gfx3d_pattern_kind_t kind;
    unsigned int         log2_width;  /* mono up to 5, or 6 of height 1; colour up to 6 */
    unsigned int         log2_height; /* mono up to 5, or 6 of width 1; colour up to 6 less log2_width */
    int                  lsb_first;
    int                  transparent;
    int                  origin_x;
    int                  origin_y;
    uint32_t             foreground; /* destination format */
    uint32_t             background;
    uint32_t             rows[32];   /* mono */
    uint32_t             pixels[64]; /* colour, destination format */
} gfx3d_pattern_t;

/* A source's texel along an axis: origin + acc / denominator, acc = phase + i * step modulo 2^32, i the pixel's
   distance from its rectangle's unclipped left (top) edge, a denominator of 0 taken as 1. A linear filter weighs in
   the next texel by (acc % denominator) * 256 / denominator, rounded down, and from limit on the texel itself. With
   clamp, phase and step are signed, acc does not wrap and texel = origin + floor(acc / denominator), a phase below 0
   starting before the texel at origin and a step back taking the texels from the right as a mirror does; the texel
   and the next one are then held to 0 to limit. A copy is 0, 1, 1, INT32_MAX. */
typedef struct gfx3d_step_t {
    uint32_t phase;
    uint32_t step;
    uint32_t denominator;
    int32_t  limit; /* INT32_MAX: none */
    int      clamp; /* held, step signed */
} gfx3d_step_t;

typedef enum gfx3d_blit_source_kind_t {
    GFX3D_BLIT_SRC_NONE, /* S = 0, and the source key never matches */
    GFX3D_BLIT_SRC_SOLID,
    GFX3D_BLIT_SRC_SURFACE,
    GFX3D_BLIT_SRC_MONO,
    GFX3D_BLIT_SRC_GRADIENT
} gfx3d_blit_source_kind_t;

/* What a surface source makes of its texels. A linear filter weighs two texels along x on the nearest texel's row
   and on the next, then those two along y, or with the source's rows_first along y on the nearest texel's column and
   on the next, then those two along x. Each weighing is (t0 * (2^n - w) + t1 * w) >> n, or with the source's round
   (t0 * (2^n - w) + t1 * w + 2^(n-1)) >> n, n the source's weight_bits and w the top n bits of the weight. */
typedef enum gfx3d_convert_t {
    /* the texel's bytes, as many as the destination's (its bits, I1 and I4), those past the texel's 0; linear: each
       byte filtered */
    GFX3D_CONVERT_BYTES,
    /* the texel as ARGB8888 (through palette or yuv), linear: each channel filtered, packed to the destination
       format as gfx3d_pack_color packs it */
    GFX3D_CONVERT_CHANNELS,
    /* a YUYV or UYVY texel's Y, U and V filtered apart, then converted by yuv as CHANNELS converts: Y of the texels at
       the source's steps, U and V of the pairs at chroma_x's steps from pair floor(src_x / 2), the rows at the source's
       y steps; U and V about 0, stored less 128 or with signed_chroma as signed bytes, weighed as signed values,
       halves away from 0 under round, else toward 0; alpha FFh. Into a YUYV or UYVY destination Y, U and V go through
       unconverted: U and V as stored, weighed unsigned, a pixel's at the chroma steps of its pair's first pixel, and
       an AYUV8888 texel's bytes as they are. An AYUV8888 texel otherwise converts as CHANNELS converts it, its U and
       V read as signed_chroma says; any other format as CHANNELS. (The ATI Mach64's scaler.) */
    GFX3D_CONVERT_YUV_FILTERED
} gfx3d_convert_t;

/* Which of the texels a surface's filter reads the source key compares, as K (gfx3d_blit_source_t.key_taps). A tap's
   value is a CI8 texel's index, else its colour as ARGB8888, as CHANNELS converts it, a YUYV, UYVY or AYUV8888 one's U
   and V read as YUV_FILTERED's signed_chroma says. The nearest tap is the texel at the steps, the others the next
   along x, along y and both, as the linear filter reads them. */
typedef enum gfx3d_key_taps_t {
    GFX3D_KEY_TAPS_NONE,    /* K as the source makes it */
    GFX3D_KEY_TAPS_ANY,     /* the first tap the key matches, nearest, along x, along y, both, else the nearest one */
    GFX3D_KEY_TAPS_HEAVIEST /* the tap the filter weighs most: on each axis the next texel from a weight of half on */
} gfx3d_key_taps_t;

/* What the alpha of a surface's nearest texel does, its colour as ARGB8888 as CHANNELS converts it, a CI8 texel's
   its palette entry, a filtered source's too (gfx3d_blit_source_t.alpha_mask); a pixel that stores nothing does so
   before the depth test, the keys and the raster operation. */
typedef enum gfx3d_alpha_mask_t {
    GFX3D_ALPHA_MASK_OFF,
    GFX3D_ALPHA_MASK_DROP,      /* its lowest bit clear: the pixel stores nothing */
    GFX3D_ALPHA_MASK_OPAQUE,    /* its lowest bit set: the blend's source alpha is FFh */
    GFX3D_ALPHA_MASK_DROP_ZERO  /* 0: the pixel stores nothing (doc/gfx3d/rules.md) */
} gfx3d_alpha_mask_t;

/* A residual added to a surface's colour, as the ATI Rage XL's IDCT adds its decoded blocks to the scaled prediction:
   at pixel i, j of a rectangle, the signed 16-bit value, little endian, at texel (u, v) of surface, u at the x step from 0 at i and v at the y
   step from 0 at j, added to each of S's colour channels (Y, U and V into 4:2:2) and held to 0 to 255, before the
   blend. Only a surface that converts takes it. */
typedef struct gfx3d_blit_residual_t {
    int             enable;
    gfx3d_surface_t surface; /* two bytes a texel, its format unread */
    gfx3d_step_t    x;       /* a copy is 0, 1, 1, INT32_MAX */
    gfx3d_step_t    y;
} gfx3d_blit_residual_t;

/* S, and K, the value the source key compares, at pixel i, j of a rectangle from its unclipped top left. A surface's
   K is the nearest texel at the steps as the source format stores it, or with key_converted its S, and its S that
   texel, filtered, as convert makes it. */
typedef struct gfx3d_blit_source_t {
    gfx3d_blit_source_kind_t kind;
    uint32_t                 value;   /* SOLID, destination format */
    gfx3d_surface_t          surface; /* SURFACE and MONO; host data in memory of the caller's */
    gfx3d_step_t             x;       /* SURFACE and MONO: the texel column from the rectangle's src_x */
    gfx3d_step_t             y;       /* and row from its src_y */
    gfx3d_filter_t           filter;  /* SURFACE: LINEAR, or else nearest */
    int                      round;   /* SURFACE, LINEAR: each weighing rounds to the nearest */
    /* SURFACE, LINEAR with round: the four taps weighed in one sum and rounded once, a (W - wx)(W - wy) + b wx (W - wy)
       + c (W - wx) wy + d wx wy over W^2, W = 2^weight_bits, as MPEG-2's half-pel prediction rounds (a + b + c + d +
       2) / 4 */
    int                      round_once;
    gfx3d_convert_t          convert; /* SURFACE */
    const uint32_t          *palette; /* CHANNELS: a CI8 texel's 256 ARGB8888 entries; NULL: grey */
    gfx3d_yuv_matrix_t       yuv;     /* CHANNELS: of a YUYV, UYVY, AYUV8888 or YUV420 texel */
    gfx3d_buffer_t           chroma[2]; /* YUV420: its U and V planes of a byte a texel, in the surface's memory */
    int                      bounded; /* SURFACE: a nearest texel not wholly inside its memory stores nothing */
    int                      key_converted; /* SURFACE: K is S, as the destination format holds it */
    /* MONO: texel (u, v) is bit k = v * bit_pitch + u from buffer.offset (bit_pitch 0: pitch * 8), or in a tiled
       buffer bit k = u of row v's bytes through its tiles; byte k / 8 holds it as its bit k % 8 when lsb_first, else
       7 - k % 8. A set bit is the foreground, a clear one the background, or no store when transparent. */
    uint32_t bit_pitch;
    int      lsb_first;
    int      transparent;
    uint32_t foreground; /* destination format */
    uint32_t background;
    /* GRADIENT: channel c (A R G B) = clamp((start[c] + slope_x[c] * i + slope_y[c] * j) >> 16, 0, 255), the sum in
       64 bits wrapping, packed to the destination format */
    int64_t start[4];
    int32_t slope_x[4];
    int32_t slope_y[4];
    unsigned int weight_bits; /* SURFACE, LINEAR: 1 to 8, as the ATI Mach64's scaler weighs by 4; 0, or past 8: 8 */
    int          rows_first;  /* SURFACE, LINEAR: along y first, as that scaler does */
    gfx3d_step_t chroma_x;    /* YUV_FILTERED: the pairs U and V are read at */
    int          signed_chroma;
    gfx3d_key_taps_t      key_taps;   /* SURFACE */
    gfx3d_alpha_mask_t    alpha_mask; /* SURFACE */
    gfx3d_blit_residual_t residual;   /* SURFACE that converts */
    /* SURFACE that converts, at GFX3D_BLIT_STORED: K is the pixel as the blit stores it, S blended with D, reduced and
       packed, as the ATI Mach64's CLR_CMP_SRC 1 compares it, and the blit blends first; key_taps take precedence */
    int key_after_blend;
    /* SURFACE that converts: red, green and blue of under 8 bits widen with zero low bits, as at GFX3D_BLIT_RGB10 and as
       a texture's GFX3D_ZERO_EXTEND_COLOR, not with their high bits again; the alpha as ever */
    int zero_extend;
} gfx3d_blit_source_t;

typedef enum gfx3d_blit_action_t {
    GFX3D_BLIT_STORE_ROP, /* rop3(rop, P, S, D) */
    GFX3D_BLIT_STORE_NOTHING,
    GFX3D_BLIT_STORE_KEY_XOR, /* K ^ xor_value, in place of the raster operation */
    /* (S + D) / 2 in pieces: each run of bits up to a set bit of average_breaks, or to the pixel's top bit, sums S's and
       D's alone, with average_round 1 more, and keeps the sum's top bits, its carry not reaching the next, as the ATI
       Mach64's mix 17h does with DP_CHAIN_MASK and MPEG-2 averages two predictions */
    GFX3D_BLIT_STORE_AVERAGE
} gfx3d_blit_action_t;

typedef struct gfx3d_blit_outcome_t {
    gfx3d_blit_action_t action;
    uint8_t             rop;
} gfx3d_blit_outcome_t;

/* A surface source's S blended with D under a GFX3D_BLIT_STORE_ROP outcome, before the raster operation, as the 3D
   blend unit blends a pixel: the sample as ARGB8888 (before packing under CHANNELS, S unpacked in the destination
   format under BYTES) through the rgb and alpha combines, and D unpacked, each weighed by its factor of 255 and
   rounded (GFX3D_PRODUCT_ROUND), or with arithmetic GFX3D_BLEND_SUM_ONCE and GFX3D_BLEND_OP_ADD the two products'
   sum rounded once, as a span state's; the result packed to the destination format (0 for one gfx3d_pack_color does
   not pack), or at RGB10 its channels widened with zero low bits. Other sources blend only at factor_bits.

   At GFX3D_BLIT_RGB10 with factor_bits n, any source blends, each factor weighing by its top n bits f, of 2^n for
   f = 2^n - 1 and 2^n - f inverse: S and D by their channels' top 8 bits, the source alpha the alpha combine's
   through alpha_table, the sample of a source but a surface or a gradient S's top 8 bits, alpha FFh. A channel
   weighed by 2^n alone is that channel, S's top 8 bits with their top two again below them or D as it is; another
   ((S * fs) op (D * fd)) * 4 >> n, of S and D unweighed by min and max, held to 0-3FFh; the rgb combine and wrap
   unused. With at_destination it weighs at the bits the destination format stores each channel in instead (8 for
   8 or more): S narrowed into them first through the blit's dither, the source alpha into the red channel's through
   alpha_dither (NULL: their top bits), D as stored, each factor the top n bits of those; a channel weighed by 2^n
   alone is that channel, another ((S * fs) op (D * fd)) >> n held to the channel's bits, the result as the
   destination stores it, at RGB10 widened. */
typedef struct gfx3d_blit_blend_t {
    int              enable;
    gfx3d_blend_t    src; /* not GFX3D_BLEND_CONST_COLOR nor the others of a constant: a blit has none */
    gfx3d_blend_t    dst;
    gfx3d_blend_op_t op; /* not the signed ones, a draw's alone */
    int              wrap; /* a channel wraps modulo 256 instead of clamping to 0-255 */
    gfx3d_blend_arithmetic_t arithmetic; /* but at factor_bits */
    /* the source colour on each channel and its alpha, products GFX3D_PRODUCT_ROUND: GFX3D_SOURCE_TEXEL is the
       sample, its alpha FFh without texel_alpha, GFX3D_SOURCE_ITERATED clamp((alpha_start + alpha_slope_x * i +
       alpha_slope_y * j) >> 16, 0, 255) in 64 bits wrapping (i, j 0 along a line), or that sum read by alpha_rule as a
       span's, held to 255, on every channel, GFX3D_SOURCE_COLOR0 color0, and every other source 0 */
    gfx3d_combine_t rgb;
    gfx3d_combine_t alpha;
    uint32_t        color0; /* ARGB8888 */
    int             texel_alpha;
    int64_t         alpha_start;
    int32_t         alpha_slope_x;
    int32_t         alpha_slope_y;
    gfx3d_fixed_rule_t alpha_rule; /* all zero: none */

    /* at GFX3D_BLIT_RGB10, the factors' bits, 1 to 8; 0: the factors as the 3D blend unit weighs them */
    unsigned int          factor_bits;
    const uint8_t        *alpha_table;    /* 256 entries, the alpha each source alpha weighs as; NULL: itself */
    int                   at_destination; /* weighing at the bits the destination format stores */
    const gfx3d_dither_t *alpha_dither;   /* at_destination: of the source alpha; NULL: its top bits */
} gfx3d_blit_blend_t;

/* A depth test of a blit's pixels, before their keys: the 16-bit word of the pixel's place in buffer, in the
   destination's memory, passes where func(value, word) holds. By [passed * 2 + lit], lit whether the source alpha
   the blend weighs by, at its factor bits where it has them, is not 0 (with no blend 1), the word takes value where
   writes says, and the pixel goes on to its keys where stores says, else stores nothing. */
typedef struct gfx3d_blit_depth_t {
    int             enable;
    gfx3d_buffer_t  buffer; /* its memory unused */
    gfx3d_compare_t func;
    uint16_t        value;
    uint8_t         writes[4]; /* [passed * 2 + lit] */
    uint8_t         stores[4];
} gfx3d_blit_depth_t;

typedef enum gfx3d_blit_order_t {
    GFX3D_BLIT_AS_COPIED, /* each rectangle reads its source as memory held it before the rectangle */
    GFX3D_BLIT_WALKED     /* pixel by pixel in walk order, each reading what the pixels before it wrote */
} gfx3d_blit_order_t;

typedef struct gfx3d_blit_rect_t {
    int left, top, right, bottom; /* destination pixels, unclipped; right and bottom exclusive */
    int src_x, src_y;             /* the source's texel at the top left */
    int sel_x, sel_y;             /* GFX3D_SELECT_MONO: the selector's bit at the top left */
} gfx3d_blit_rect_t;

/* Where a branch of a selected blit takes its S and K (gfx3d_blit_select_t). */
typedef enum gfx3d_branch_source_t {
    GFX3D_BRANCH_VALUE,  /* value, destination format */
    GFX3D_BRANCH_SOURCE, /* the blit's source, as it is without a selector */
    GFX3D_BRANCH_PATTERN /* P */
} gfx3d_branch_source_t;

typedef struct gfx3d_blit_branch_t {
    gfx3d_branch_source_t source;
    uint32_t              value;
    gfx3d_blit_outcome_t  outcome; /* what the pixel does in place of a GFX3D_BLIT_STORE_ROP outcome */
} gfx3d_blit_branch_t;

typedef enum gfx3d_select_kind_t {
    GFX3D_SELECT_NONE,
    GFX3D_SELECT_PATTERN, /* the mono pattern's bit at the pixel */
    /* bit (u, v) of the selector's surface, u at its x step from the rectangle's sel_x, v at its y step from its
       sel_y, read as a MONO source reads its bits */
    GFX3D_SELECT_MONO
} gfx3d_select_kind_t;

/* A mono bit picking each pixel's branch, branch[bit], as the ATI Mach64's DP_SRC and DP_MIX give set and clear bits a
   source and a mix each, and S3's FRGD_MIX and BKGD_MIX: the branch's S and K stand for the source's, and the keys
   decide the outcome as ever, but for a GFX3D_BLIT_STORE_ROP one, in whose place the branch's outcome stores. Under
   GFX3D_SELECT_PATTERN the pattern is read for its bit alone, never transparent, P its foreground or background. A
   selected blit does not blend; gfx3d_blit_line and gfx3d_blit_triangle read no selector. */
typedef struct gfx3d_blit_select_t {
    gfx3d_select_kind_t kind;
    gfx3d_surface_t     surface; /* MONO */
    gfx3d_step_t        x;       /* MONO, as a source's: a copy is 0, 1, 1, INT32_MAX */
    gfx3d_step_t        y;
    uint32_t            bit_pitch; /* MONO: as a MONO source's */
    int                 lsb_first;
    gfx3d_blit_branch_t branch[2]; /* [bit] */
} gfx3d_blit_select_t;

/* Polygon fill, as the ATI Mach64's DST_POLYGON_EN fills: a pixel of a rectangle draws by the bits of a boundary.
   Each row of the rectangle inside the clip bounds is read in walk order from its unclipped first pixel, clipped
   pixels too: at pixel i, j from the rectangle's top left, bit (u, v) of the surface, read as a MONO source reads its
   bits, u at its x step from the rectangle's src_x and v at its y step from its src_y. A running bit, 0 at a row's
   first pixel, flips at each set bit; a pixel draws where the running bit is set before it or after it, so that both
   edges draw, but with last_edge_off not where a set bit clears it (the CT's DST_POLYGON_RTEDGE_DIS). A pixel that
   does not draw stores nothing. Under GFX3D_BLIT_AS_COPIED the bits are read as memory held them before the
   rectangle, walked as each pixel finds them. gfx3d_blit_line and gfx3d_blit_triangle read no boundary. */
typedef struct gfx3d_blit_boundary_t {
    int             enable;
    gfx3d_surface_t surface;
    gfx3d_step_t    x; /* a copy is 0, 1, 1, INT32_MAX */
    gfx3d_step_t    y;
    uint32_t        bit_pitch; /* as a MONO source's */
    int             lsb_first;
    int             last_edge_off;
} gfx3d_blit_boundary_t;

/* Packed 24 bpp drawn a byte a pixel, as the ATI Mach64 draws it under DST_24_ROT_EN: at pixel x of a rectangle, byte
   (phase + x) mod 3 of the SOLID source's value, of a selector branch's VALUE and of the write mask stands for each,
   and a mono pattern, P's or the selector's, takes its column at floor(x / 3). Only a destination of a byte a pixel
   at GFX3D_BLIT_STORED with no blend of S draws with it, any other blit nothing; gfx3d_blit_line and
   gfx3d_blit_triangle read no more of it. */
typedef struct gfx3d_blit_triples_t {
    int          enable;
    unsigned int phase;
} gfx3d_blit_triples_t;

/* A YUYV or UYVY destination stores 4:2:2 pairs: pixel x is its pair's first when x is even, else its second, and
   holds its Y and the pair's U (first) or V (second). It draws at GFX3D_BLIT_STORED whatever precision says.
   - S as a colour, of a gradient or of a surface source that converts (CHANNELS, YUV_FILTERED), is Y, U and V: the
     colour through to_yuv, or YUV_FILTERED's through unconverted. The pixel stores its Y and its U or V, and K is
     that pixel where it is S (a gradient's; a surface's under key_converted).
   - Any other S, P, xor_value, the keys and the masks are the pixel's two bytes, as D is.
   - A blend takes S from a surface that converts alone, and sees D as Y in red, its U in green or V in blue, the
     other 128, alpha FFh. The result is stored as S is. */

/* A colour S, of a gradient or of a surface that converts, packs to the destination at each pixel as it is drawn, in
   walk order, where the destination is YUYV or UYVY, or Y8 under a to_yuv not all zero at GFX3D_BLIT_STORED, which
   stores the Y of the colour, the blit's reduce is not all zero or the source keys after the blend (key_after_blend). Such a blit blends
   first:
   at every pixel S stores, the blend reads D and the result reduces and packs before the depth test and the keys,
   and a raster operation takes it as S. A key-converted K is still S before the blend and the reduce, packed as
   gfx3d_pack_color packs it, or into 4:2:2 by its place. reduce works at GFX3D_BLIT_STORED as a
   span state's would, the diffusion's errors carried from each pixel it reduces to the next in *carry, the caller's
   (NULL: one of the blit's own, from no error); a pixel it packs undithered ends the carry. Every backend draws a blit
   that reduces in memory by the time gfx3d_blit returns: the software one draws every blit so, and the GPU leaves
   such a blit to memory. */

/* A blit draws its rectangles in order, and each pixel (x, y) of one in walk order: rows top to bottom, each left to
   right, or the other way with y_reverse and x_reverse. A pixel inside the clip bounds that the clip rectangles let
   through takes P and S, either of which may store nothing, then its depth test, then the outcome of whether the
   source key matches K and the destination key D, a raster operation's S blended first under blend, whose result,
   unless the result key matches it, it stores with the bits of result_clear cleared and those of result_set set,
   through the write mask, D keeping the bits outside it. */
typedef struct gfx3d_blit_t {
    gfx3d_surface_t          dst;
    uint32_t                 write_mask; /* destination format */
    gfx3d_blit_precision_t   precision;
    const gfx3d_dither_t    *dither;     /* RGB10: of the result into the destination format; NULL: truncated */
    int                      clip_left;  /* inclusive */
    int                      clip_top;
    int                      clip_right; /* exclusive */
    int                      clip_bottom;
    unsigned int             clip_rects; /* those of clip_rect that clip */
    gfx3d_clip_rect_t        clip_rect[GFX3D_MAX_CLIP_RECTS];
    gfx3d_pattern_t          pattern;
    gfx3d_blit_source_t      source;
    gfx3d_color_key_t        source_key; /* compares K */
    gfx3d_color_key_t        dest_key;   /* compares D */
    gfx3d_color_key_t        result_key; /* compares the outcome's result: a match stores nothing */
    gfx3d_blit_outcome_t     outcome[4]; /* [source key matched * 2 + destination key matched] */
    uint32_t                 xor_value;
    uint32_t                 result_clear; /* destination format, whatever D holds */
    uint32_t                 result_set;
    gfx3d_blit_blend_t       blend;
    gfx3d_blit_depth_t       depth;
    gfx3d_blit_order_t       order;
    int                      x_reverse; /* the walk order, which reads see under WALKED */
    int                      y_reverse;
    const gfx3d_blit_rect_t *rects;
    unsigned int             rect_count;
    gfx3d_blit_select_t      select;
    uint32_t                 average_breaks; /* GFX3D_BLIT_STORE_AVERAGE's */
    int                      average_round;  /* GFX3D_BLIT_STORE_AVERAGE adds 1 to each run's sum: (S + D + 1) / 2 */
    gfx3d_blit_boundary_t    boundary;
    gfx3d_blit_triples_t     triples;
    /* a YUYV or UYVY destination's, of S's colour; not all zero, a Y8 one's too, which stores its Y */
    gfx3d_rgb_yuv_matrix_t   to_yuv;
    gfx3d_reduce_t           reduce; /* of S's colour and the blend's result into the destination */
    gfx3d_dither_carry_t    *carry;  /* reduce's diffusion; NULL: the blit's own */
} gfx3d_blit_t;

/* A line's walk: pixels pixels from (x, y). After each, when error is positive (or zero, with step_on_zero) the
   minor axis (x when y_major, else y) steps and error takes decrement; then error takes increment, in 32 bits
   wrapping, and the major axis steps. */
typedef struct gfx3d_line_walk_t {
    int          x;
    int          y;
    unsigned int pixels;
    int          y_major;
    int          x_step; /* +1 or -1 */
    int          y_step;
    int32_t      error;
    int32_t      increment;
    int32_t      decrement;
    int          step_on_zero;
} gfx3d_line_walk_t;

/* Which operand a line pattern gives: P, or S and K in place of the blit's solid source's value, P then being the
   blit's pattern at each pixel, as a 2D engine whose line stipple picks the source colour. */
typedef enum gfx3d_line_operand_t {
    GFX3D_LINE_PATTERN,
    GFX3D_LINE_SOURCE
} gfx3d_line_operand_t;

/* P along a line, or under GFX3D_LINE_SOURCE S and K, at position: SOLID the foreground; MONO bit c of bits,
   c = position mod 32 when lsb_first, else c ^ 7 (bytes MSB first), a set bit the foreground, a clear one the
   background or no store when transparent; COLOR colors[position mod 8]. Every walked pixel, clipped or not, counts
   in repeated; once that reaches repeat or more, repeated goes back to 0 and position on by one, back to 0 once it
   reaches length or more. A repeat or length of 0 counts as 1. */
typedef struct gfx3d_line_pattern_t {
    gfx3d_pattern_kind_t kind;
    uint32_t             bits;   /* MONO */
    unsigned int         length; /* positions, the last length - 1 */
    unsigned int         repeat; /* pixels at each position */
    int                  lsb_first;
    int                  transparent;
    uint32_t             foreground; /* destination format */
    uint32_t             background;
    uint32_t             colors[8]; /* COLOR */
    unsigned int         position;
    unsigned int         repeated; /* pixels position has had */
    gfx3d_line_operand_t operand;  /* GFX3D_LINE_PATTERN (0): P */
} gfx3d_line_pattern_t;

/* A line's stipple: walked pixel i of a line, from v0's end and clipped or not, is drawn only where bit c of bits is
   set, c the position mod 32 its place reaches i pixels on, counted as along a line pattern (gfx3d_line_pattern_t):
   repeat pixels at each position, then the next, back to 0 at length. */
typedef struct gfx3d_line_stipple_t {
    uint32_t     bits;
    unsigned int length; /* positions, the last length - 1 */
    unsigned int repeat; /* pixels at each position */
    unsigned int position;
    unsigned int repeated; /* pixels position has had */
} gfx3d_line_stipple_t;

#define GFX3D_BLIT_HELD   1 /* the pixels reach video memory at a synchronize */
#define GFX3D_BLIT_LANDED 2 /* the pixels are in memory on return */

/* The operands of a raster operation, as gfx3d_rop_operands names them. */
#define GFX3D_ROP_P 4
#define GFX3D_ROP_S 2
#define GFX3D_ROP_D 1

#define GFX3D_ROP_SRCCOPY 0xcc /* S alone */

/* The operands a raster operation's result depends on: GFX3D_ROP_P, GFX3D_ROP_S and GFX3D_ROP_D. Inline, as the
   rasterizer asks it for every pixel. */
static inline unsigned int
gfx3d_rop_operands(uint8_t rop)
{
    /* an operand counts when flipping it flips a result */
    return ((((rop >> 4) ^ rop) & 0x0f) ? GFX3D_ROP_P : 0) | ((((rop >> 2) ^ rop) & 0x33) ? GFX3D_ROP_S : 0)
        | ((((rop >> 1) ^ rop) & 0x55) ? GFX3D_ROP_D : 0);
}

/* Work a host GPU costs: bytes copied between it and video memory, draw targets it switched to, state set in
   its driver, draws, and textures it took from emulated memory. */
typedef struct gfx3d_transfers_t {
    uint64_t uploaded;
    uint64_t read_back;
    uint64_t targets; /* each one starts a new render pass */
    uint64_t state;
    uint64_t draws;
    uint64_t texture_uploads;
    uint64_t copies; /* of a target for a shader blend to read */
    uint64_t copied; /* their pixels */
    uint64_t started; /* read-backs begun without waiting */
} gfx3d_transfers_t;

typedef enum gfx3d_backend_t {
    GFX3D_BACKEND_SOFTWARE,
    GFX3D_BACKEND_OPENGL,
    GFX3D_BACKEND_VULKAN,
    GFX3D_BACKEND_METAL,
    GFX3D_BACKEND_COUNT,
    GFX3D_BACKEND_AUTO = GFX3D_BACKEND_COUNT /* Metal on Apple hosts, Vulkan on others, then OpenGL, each on a GPU,
                                                then software */
} gfx3d_backend_t;

/* Draws into emulated video memory through one backend. */
typedef struct gfx3d_renderer_t gfx3d_renderer_t;

/* A renderer over the memory on the backend, or on the first after it in the order of GFX3D_BACKEND_AUTO that the
   build has and the host runs on a GPU, not on a device that rasterizes on the CPU, as Mesa's lavapipe and llvmpipe:
   those are slower than the software backend. A backend asked for by name takes any device it has. A draw the backend cannot run is drawn in memory, that draw alone, between what the
   backend draws before and after it. The memory must outlive the renderer. */
extern gfx3d_renderer_t *gfx3d_renderer_create(const gfx3d_memory_t *mem, gfx3d_backend_t backend);
extern void              gfx3d_renderer_close(gfx3d_renderer_t *renderer);
extern gfx3d_backend_t   gfx3d_renderer_backend(const gfx3d_renderer_t *renderer);

/* Threads the software backend draws with: 1 draws each triangle as it comes, more batch triangles and draw them
   on that many threads, each its own rows. The output is the same either way. Host GPU backends ignore it. */
extern void gfx3d_renderer_set_threads(gfx3d_renderer_t *renderer, int threads);

typedef enum gfx3d_jit_mode_t {
    GFX3D_JIT_OFF,   /* every row on the interpreter */
    GFX3D_JIT_ON,    /* rows compiled for their state where the host can */
    GFX3D_JIT_VERIFY /* both, the bytes compared and the interpreter's kept; one thread */
} gfx3d_jit_mode_t;

/* Whether the software backend compiles its rows; the GFX3D_JIT environment variable (0, 1 or verify) overrides it.
   Host GPU backends ignore it. */
extern void gfx3d_renderer_set_jit(gfx3d_renderer_t *renderer, gfx3d_jit_mode_t mode);

/* The work of a draw or a fill, the same on every backend: the pixels it covers inside its clip, before any test,
   and the bytes of memory they read and write as the state has them: the colour written, and read to blend; the
   depth and stencil word read to test and written; a texel of each stage read. */
typedef struct gfx3d_coverage_t {
    uint64_t fragments;
    uint64_t bytes;
} gfx3d_coverage_t;

/* Whether gfx3d_draw and gfx3d_line give what they cover, which costs a walk of their rows; else they give 0. */
extern void gfx3d_renderer_set_coverage(gfx3d_renderer_t *renderer, int count);

/* What the counted draws (gfx3d_state_t's count_pixels) did with the pixels they walked inside the clip, 64 bits each,
   wrapping. A pixel counts in walked, and in the first test that drops it, in the order of the fields below, or in
   passed. A test that is off drops none; a stencil test that fails counts in depth, as the depth test, before every
   test after it. */
typedef struct gfx3d_counters_t {
    uint64_t walked;                            /* inside the clip, before any test */
    uint64_t stippled;                          /* the stipple */
    uint64_t depth;                             /* the depth or the stencil test */
    uint64_t texel_keyed;                       /* a stage's texel key */
    uint64_t texel_masked;                      /* the texel alpha mask */
    uint64_t combine_keyed[GFX3D_COMBINE_KEYS]; /* each key of the combiner, the first that matches */
    uint64_t alpha;                             /* the alpha test */
    uint64_t dest_keyed;                        /* the destination key */
    /* every test let it through, its colour, depth or stencil then written or not: OpenGL's count of the samples passed
       (ARB_occlusion_query), one sample a pixel */
    uint64_t passed;
} gfx3d_counters_t;

/* The renderer's counters, and values to count on from. Each draw adds to them by the time it is in video memory:
   read or set them after gfx3d_synchronize, else a draw held before it counts after it. 0 when the renderer is
   created. */
extern void gfx3d_renderer_counters(gfx3d_renderer_t *renderer, gfx3d_counters_t *counters);
extern void gfx3d_renderer_set_counters(gfx3d_renderer_t *renderer, const gfx3d_counters_t *counters);

/* The counters' passed alone, read and set as gfx3d_renderer_counters. */
extern uint64_t gfx3d_renderer_passed(gfx3d_renderer_t *renderer);
extern void     gfx3d_renderer_set_passed(gfx3d_renderer_t *renderer, uint64_t passed);

/* As gfx3d_draw_triangle; the pixels may reach video memory only at a synchronize. Draws batch while their
   states match byte for byte, so states start from gfx3d_state_reset. */
extern gfx3d_coverage_t gfx3d_draw(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                   const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center);

/* As gfx3d_draw_wide_line, in memory on every backend, that line alone, after what was drawn over its bytes: such
   lines are rare, and a GPU rasterizer does not cover their pixels bit for bit. */
extern gfx3d_coverage_t gfx3d_wide_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                        const gfx3d_vertex_t *v1, float width, float pixel_center);

/* As gfx3d_wide_line, under a stipple (gfx3d_draw_stippled_wide_line), whose place on return is past the line's major
   pixels, clipped or not. */
extern gfx3d_coverage_t gfx3d_stippled_wide_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state,
                                                 const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float width,
                                                 float pixel_center, gfx3d_line_stipple_t *stipple);

/* Draws spans of a span state, the rows of a trapezoid engine such as the ATI 3D Rage's, each with its sums: in memory
   on every backend, on the caller's thread, after what was drawn over their bytes, as gfx3d_wide_line draws. The pixels
   are in memory on return. A state gfx3d_spans_drawn refuses draws nothing. carry is the X error diffusion's, which
   span_diffuse reads and changes and an undithered draw ends; NULL: the draw's own, from no error. */
extern gfx3d_coverage_t gfx3d_draw_spans(gfx3d_renderer_t *renderer, const gfx3d_state_t *state,
                                         const gfx3d_fixed_span_t *spans, unsigned int count, gfx3d_dither_carry_t *carry);

/* As gfx3d_draw_line, as gfx3d_draw draws a triangle. */
extern gfx3d_coverage_t gfx3d_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                   const gfx3d_vertex_t *v1, int last_pixel, float pixel_center);

/* As gfx3d_line, under a stipple (gfx3d_draw_stippled_line), whose place on return is past the line's walk, its
   major pixels clipped or not. */
extern gfx3d_coverage_t gfx3d_stippled_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state,
                                            const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                                            float pixel_center, gfx3d_line_stipple_t *stipple);

/* Draws a point of a size as Celsius and Direct3D draw one: the square of side size about v, as gfx3d_draw draws the
   triangle of its top left, top right and bottom left corners and that of its top right, bottom right and bottom
   left, every corner v's attributes. */
extern gfx3d_coverage_t gfx3d_point(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v,
                                    float size, float pixel_center);

/* The coverage of a draw of the state that covers fragments pixels; of a fill. */
extern gfx3d_coverage_t gfx3d_coverage_of(const gfx3d_state_t *state, uint64_t fragments);
extern gfx3d_coverage_t gfx3d_fill_coverage(const gfx3d_fill_t *fill);

/* Puts everything drawn so far into video memory. Call before anything but the renderer accesses it. */
extern void gfx3d_synchronize(gfx3d_renderer_t *renderer);

/* Puts what was drawn over [offset, offset + size) into video memory, for a reader of only those bytes such as
   scan-out; returns non-zero while other drawing still waits outside video memory. */
extern int gfx3d_synchronize_range(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size);

/* Starts gfx3d_synchronize_range without waiting for a host GPU, which works on it until it lands: at the next
   synchronize, or a read of its bytes as texels. What is drawn over its bytes meanwhile does not wait for it and
   lands with a later one. With one in flight it starts nothing. */
extern void gfx3d_synchronize_begin(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size);

/* What gfx3d_synchronize_try and gfx3d_guard_cpu_access_try return, either, both or neither. */
#define GFX3D_SYNC_LANDED 1 /* video memory took pixels drawn over the range in this call */
#define GFX3D_SYNC_BEHIND 2 /* drawing over the range is not in video memory yet: ask again */

/* gfx3d_synchronize_range for a reader that can ask again, such as scan-out once a frame: takes what a host GPU has
   run of a read-back in flight and begins one for what video memory still lacks of the range, without waiting for
   either. A backend that cannot begin one waits, as gfx3d_synchronize_range. */
extern int gfx3d_synchronize_try(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size);

/* The CPU wrote [offset, offset + size) after synchronizing it. */
extern void gfx3d_cpu_written(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size);

/* Fills a rectangle of a buffer, its rows inside the buffer's memory, after the draws and blits before it and before
   those after, as gfx3d_blit draws a blit; returns GFX3D_BLIT_HELD or GFX3D_BLIT_LANDED. A fill the backend cannot
   take is drawn in memory, that fill alone; a buffer in memory of its own is filled at once. */
extern int gfx3d_fill(gfx3d_renderer_t *renderer, const gfx3d_fill_t *fill);

/* Draws a blit after the draws and blits before it and before those after, as memory sees them at a synchronize;
   returns GFX3D_BLIT_HELD or GFX3D_BLIT_LANDED. A buffer in memory of its own, the blit and what it points to are
   read at the call. A blit the backend cannot draw is drawn in memory, that blit alone. */
extern int gfx3d_blit(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op);

/* Draws a line as gfx3d_blit draws a blit: each pixel of the walk, in its order, that the clip bounds and clip
   rectangles let through is drawn as a rectangle's pixel is, P from the line pattern at its position, or with a
   NULL pattern or one that gives S from the blit's at the pixel, as a rectangle's. S and K are those of the top left
   pixel of a rectangle with src_x and src_y 0, the same all along the line, read as memory held them before the
   line, or at each pixel under GFX3D_BLIT_WALKED; under GFX3D_LINE_SOURCE, those of the blit's solid source with the
   pattern's value at the pixel's position for its value, a pixel the pattern stores nothing at drawing nothing. The
   rectangles and x_reverse and y_reverse go unused. On return the pattern's position and repeated are those past
   the walk, held or not. */
extern int gfx3d_blit_line(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                           gfx3d_line_pattern_t *pattern);

/* Draws the pixels a triangle covers as gfx3d_blit draws a rectangle's: the runs gfx3d_walk_triangle walks of it at
   pixel_center, rows top to bottom and each left to right, each pixel that the clip bounds and clip rectangles let
   through, P the blit's pattern at it. S and K are as along a line (gfx3d_blit_line). The rectangles and x_reverse
   and y_reverse go unused. */
extern int gfx3d_blit_triangle(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                               const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center);

/* Non-zero while drawing waits outside video memory. */
extern int gfx3d_deferred(const gfx3d_renderer_t *renderer);

extern gfx3d_transfers_t gfx3d_transfers(const gfx3d_renderer_t *renderer);

/* Scanout composite: a frame, a video overlay and a hardware cursor over a line of a display as scanout shows it.
   The line's pixels are XRGB8888, line[x] the one at screen column x for left <= x < right, left at or below 0 where
   the line has a border. A frame stores its pixels whole, the top byte FFh as 86Box's makecol32 has it, or the
   pixel's alpha with keep_alpha; a cursor or an overlay stores the low three bytes, keeping the top one. The sources
   are read from memory as it holds them, which their owner synchronizes once a frame (gfx3d_synchronize_begin, or a
   guard's CPU access). A layer's colour pixel of RGB565, ARGB1555 or ARGB4444 widens each channel to 8 bits as its
   widen says; then, with a palette, each channel goes through it as a gamma ramp: red is byte 2 of palette[red],
   green byte 1 of palette[green], blue byte 0 of palette[blue]. A CI8 pixel is palette[index], or a grey of its index
   without one. */

/* How a layer widens an n-bit channel v (4, 5 or 6 bits) to 8. */
typedef enum gfx3d_widen_t {
    GFX3D_WIDEN_REPEAT, /* its top bits again below it, as gfx3d_unpack_color does: v x 11h for 4 bits */
    GFX3D_WIDEN_ZERO,   /* zero low bits: v << 4 for 4 bits */
    GFX3D_WIDEN_SCALE   /* v * 255 / (2^n - 1), rounding down, as 86Box's video_15to32 and video_16to32 tables */
} gfx3d_widen_t;

typedef enum gfx3d_cursor_kind_t {
    GFX3D_CURSOR_PREMULTIPLIED, /* ARGB8888: each channel c + d * (255 - a) / 255, rounding down, held to 255 */
    GFX3D_CURSOR_MASKED,        /* A1R5G5B5: a set alpha bit stores the colour, each channel v * 255 / 31 rounded down */
    GFX3D_CURSOR_AND_XOR,       /* AND and XOR bits: AND 0 stores colors[XOR], AND 1 keeps d (XOR 0) or inverts it */
    GFX3D_CURSOR_PAIRS,         /* 2 bits a pixel, AND the high and XOR the low, as AND_XOR takes them */
    GFX3D_CURSOR_MASK_SELECT,   /* AND_XOR's rows of mask and select bits: mask 1 stores colors[select], 0 keeps d */
    GFX3D_CURSOR_AND_COLOR,     /* ARGB8888, bit 31 an AND bit: 0 stores the colour (23:0), 1 XORs it onto d */
    GFX3D_CURSOR_STRAIGHT       /* ARGB8888, alpha not premultiplied: (c * a + d * (255 - a)) / 255, rounding down */
} gfx3d_cursor_kind_t;

/* A cursor of width x height pixels at screen pixel (x, y), its rows in buffer: pixels of its kind; AND_XOR and
   MASK_SELECT rows of width AND (mask) bits then width XOR (select) bits, each byte's bit 7 first; PAIRS rows of 2 bits a pixel, four to a byte from its
   bit 0 up, or with nibbles two to a byte in its low nibble (the ATI Mach64's packed 4 bpp). Pixel (i, j) covers
   screen pixel (x + i, y + j): line columns ((x + i) << x_shift) to ((x + i + 1) << x_shift) - 1, each composed from
   its own d, as a display that shows each pixel 2^x_shift times; x, width, left and right are in pixels. */
typedef struct gfx3d_cursor_t {
    gfx3d_cursor_kind_t kind;
    int                 x, y;
    unsigned int        width, height;
    gfx3d_buffer_t      buffer;       /* rows; memory NULL: the memory composed from */
    uint32_t            colors[2];    /* AND_XOR and MASK_SELECT, XRGB8888 */
    int                 inverts;      /* MASKED: a clear alpha bit with a colour not 0 XORs the colour onto d */
    int                 widen_repeat; /* MASKED: each channel (v << 3) | (v >> 2), its top bits repeated below it */
    int                 nibbles;      /* PAIRS */
    unsigned int        x_shift;      /* each pixel covers 2^x_shift columns of the line */
} gfx3d_cursor_t;

/* Video controls of a 4:2:2 overlay ahead of its matrix, in 4096ths: Y' = (Y - 16) * contrast / 4096 +
   brightness, U' = ((U - 128) * cosine - (V - 128) * sine) / 4096, V' = ((V - 128) * cosine + (U - 128) * sine) /
   4096, each quotient rounding towards 0; the matrix takes Y', U' and V' about 0 as they are, all zero giving 0. */
typedef struct gfx3d_video_controls_t {
    int     enable;
    int32_t contrast;
    int32_t brightness;
    int32_t cosine; /* the saturation times the hue's cosine */
    int32_t sine;
} gfx3d_video_controls_t;

/* An overlay's gains in place of its controls when enabled, as the ATI Rage 128's OV0_COLOUR_CNTL: Y' = clamp(Y +
   brightness, 0, 255), U' = 128 + floor((U - 128) * u_gain / 2^shift) and V' alike with v_gain, not held. */
typedef struct gfx3d_video_gains_t {
    int          enable;
    int32_t      brightness;
    int32_t      u_gain;
    int32_t      v_gain;
    unsigned int shift;
} gfx3d_video_gains_t;

/* A DVD subpicture blended into a YUV overlay's Y, U and V after its gains and before its matrix, as the ATI Rage
   128's. Overlay pixel (i, j) takes subpicture pixel su = (x_phase + (i >> hold_log2) * x_step) >> 16, sv = (y_phase +
   j * y_step) >> 16, in 32 bits, hold_log2 the overlay's, and none outside the display area left <= su <= right,
   top <= sv <= bottom. Its 2 bits are bits 2 (su & 3) up of byte su >> 2 of row sv - top of pixels (wrapping modulo
   the memory's size with wrap): class n.
   The class picks palette entry (color_contrast >> (16 + 4n)) & 15 and contrast k = (color_contrast >> 4n) & 15, from
   highlight instead inside hl_left <= su <= hl_right, hl_top <= sv <= hl_bottom when hl_right > hl_left and
   hl_bottom > hl_top. Y, U and V each become (c (15 - k) + p k + 7) / 15 of the entry's Y (23:16), U (15:8) and V
   (7:0); k 0 leaves them. */
typedef struct gfx3d_subpicture_t {
    int            enable;
    gfx3d_buffer_t pixels; /* memory NULL: the memory composed from */
    int            wrap;
    uint32_t       x_phase, x_step;
    uint32_t       y_phase, y_step;
    int            left, top, right, bottom;
    uint32_t       color_contrast;
    uint32_t       highlight;
    int            hl_left, hl_top, hl_right, hl_bottom;
    uint32_t       palette[16];
} gfx3d_subpicture_t;

/* An overlay's keys in place of its key, as the ATI Mach64's OVERLAY_KEY_CNTL compares and mixes them. graphics
   compares the pixel of frame at the screen pixel, as stored (OFF: never matches, nor where the pixel lies outside
   its memory), video the overlay's pixel as RGB888, its top byte 0; the overlay shows where bit (graphics matched * 2
   + video matched) of mix is set. With video_ahead video compares, top byte 0, the bytes the matrix takes: V (or under
   rgb_matrix red) in 23:16, Y (green) in 15:8 and U (blue) in 7:0, after the filters, signed_chroma, gains and
   subpicture, each held to 0 to 255, and with the controls ahead of them; an RGB source without rgb_matrix compares
   its pixel still. */
typedef struct gfx3d_overlay_keys_t {
    int               enable;
    gfx3d_surface_t   frame; /* the displayed pixels, of 1 to 4 bytes; pixel (x + frame_dx, y + frame_dy) at screen pixel (x, y) */
    gfx3d_color_key_t graphics;
    gfx3d_color_key_t video;
    uint8_t           mix;
    int               frame_dx; /* the frame's column of the screen's first pixel */
    int               frame_dy; /* the frame's row of the screen line, less the line */
    int               video_ahead; /* video compares the bytes ahead of the matrix */
} gfx3d_overlay_keys_t;

/* An overlay's four-tap filters, in place of its two-tap ones. taps[a][p][f][t] weighs tap t of axis a (0 x, 1 y) for
   plane p (0: Y, or each channel of an RGB source; 1: U and V) at phase f, in 32nds, signed. A plane's x taps lie
   2^x_spacing_log2[p] texels apart, its x step counting in those units; y taps are rows one apart. */
typedef struct gfx3d_overlay_kernels_t {
    int8_t       taps[2][2][8][4];
    unsigned int x_spacing_log2[2];
} gfx3d_overlay_kernels_t;

/* How an overlay merges with the graphics under its window: g the line's pixel, o the overlay's. Each channel takes a
   cursor's arithmetic, rounding down: "c over d at a" GFX3D_CURSOR_STRAIGHT's (c a + d (255 - a)) / 255, "c over d
   premultiplied" GFX3D_CURSOR_PREMULTIPLIED's c + d (255 - a) / 255 held to 255, "c x a" c over black at a. The line
   keeps its top byte, and keeps g where the overlay does not show (by its key or keys, or a texel past its memory)
   but under KEY_ALPHA. g is the graphics unscaled: a display that scales them by graphics_alpha outside the window
   composes the frame there with gfx3d_frame_t.scaled, under the window without it. */
typedef enum gfx3d_merge_mode_t {
    GFX3D_MERGE_KEY,       /* o where the overlay shows */
    GFX3D_MERGE_KEY_ALPHA, /* o x overlay_alpha where it shows, g x graphics_alpha elsewhere in the window */
    GFX3D_MERGE_PER_PIXEL, /* g over o at a, g's alpha in the line's top byte (gfx3d_frame_t.keep_alpha), or at 255 - a
                              with alpha_inv; premultiplied with premultiplied */
    GFX3D_MERGE_GLOBAL     /* o over g at overlay_alpha */
} gfx3d_merge_mode_t;

typedef struct gfx3d_overlay_merge_t {
    gfx3d_merge_mode_t mode;
    uint8_t            graphics_alpha;
    uint8_t            overlay_alpha;
    int                alpha_inv;
    int                premultiplied;
} gfx3d_overlay_merge_t;

/* An overlay window of width x height pixels at screen pixel (x, y). Its pixel (i, j) shows the source's texel
   (src_x + x step at i, src_y + y step at j), steps as a blit source's, or with hold_log2 the x step's at distance
   i >> hold_log2, each sample shown for 2^hold_log2 pixels, through the controls and matrix (Y, U and V of a 4:2:2 source as a blit converts
   them, the pair texels u & ~1 and u | 1), where the key matches the line's pixel (OFF: everywhere) and the texels it
   reads lie wholly inside the source's memory.
   - An ARGB1555, RGB565 or ARGB8888 source shows its colour, widened and through its palette, without the controls
     and matrix; it filters as a YUV source does, each channel after the palette. With rgb_matrix it filters its
     channels as widened, ahead of the palette, then takes them through yuv (BT.601 when all zero) as a YUV pixel of Y
     its green, U its blue and V its red, and then the palette; the controls, gains and subpicture stay with YUV
     sources.
   - A YUV420 or YUV410 source reads Y a byte a texel, and U and V of its first pixel of a pair in planes chroma[0] and
     chroma[1], in the source's memory, at (u >> 1, v >> 1) or (u >> 2, v >> 2).
   - A source filters along y with filter_y, between rows v and v + 1, and then along x with filter_x: Y, or each
     channel of an RGB source, between texels u and u + 1, U and V between pairs p and p + 1, p the pair at chroma_x's steps from src_x / 2 (all zero:
     u's pair), the next held to the axis's limit. Each weighs t0 (2^n - w) + t1 w + 2^(n-1) >> n, w the top n bits
     of the axis's weight of 256, n weight_bits (0, or past 8: 8); with halves, w is a half where the texel of the
     next pixel along the axis is two or more on.
   - With planar_steps a YUV420 or YUV410 source reads plane k's U or V nearest, at (chroma_src_x[k] + planar_x[k]'s
     step at i, chroma_src_y + planar_y's at j), in place of (u >> 1, v >> 1) or (u >> 2, v >> 2).
   - With kernels, filter_x, filter_y, weight_bits and halves are ignored and each axis filters with four taps. At
     distance k (i >> hold_log2 along x, the source row along y) an axis places n = acc / denominator, as its step
     places a texel before origin and hold, at phase f = (acc mod denominator) * 8 / denominator, so an exact place
     is phase 0. Tap t, 0 to 3, reads texel origin + ((n - 1 + t) << spacing) held to 0 to limit (spacing 0 along
     y); a tap of weight 0 reads nothing. A weighted sum s gives floor((s + 16) / 32), a negative s rounding down,
     clamped to 0 to 255: along y for each x tap's column, then along x over those. Y, or each channel of an RGB
     source, takes plane 0 on step_x and step_y. U and V take plane 1: of a YUV420 or YUV410 source with
     planar_steps on planar_x[0] or [1] and planar_y from chroma_src_x and chroma_src_y; else on Y's rows along y,
     and along x on chroma_x from src_x / 2 when its denominator is not 0, or at each Y tap's pair, texel >> 1, and
     Y's phase.
   - A source with wrap reads its texels and planes modulo its memory's size, a power of two.
   - With active_rows[k] set, plane k's source row r, the row of its memory a texel would come from (0: Y, or an RGB
     source's texels; 1: U and V, of their pairs or their planes), reads blank[k] where r < blank_top[k] or r >=
     blank_top[k] + active_rows[k], else memory row r - blank_top[k]; a filter weighs a blank texel as any other.
     Channel c of blank[k] (Y, U and V, or red, green and blue) is its byte 2 - c, as the filters take them: after
     a YUV source's signed_chroma, an RGB source's widening and, without rgb_matrix, its palette. 0: every row from
     memory.
   - With signed_chroma a YUV source's U and V, packed or planar, are two's complement, as Apple's 'yuv2' stores
     them: each byte read from memory with its top bit flipped, ahead of the filters, subpicture, keys and matrix,
     which then weigh signed values. RGB sources ignore it. 0: unsigned, about 128.
   - The overlay's pixel merges with the line's as merge says; all zero, it stores its own where it shows.
   - Pixel i covers line columns ((x + i) << x_shift) to ((x + i + 1) << x_shift) - 1, each from its own d; x, width,
     left, right and the keys' positions are in pixels. The source row j is (y - overlay y) >> y_shift, as an
     interlaced field steps its rows; the subpicture's is y - overlay y. */
typedef struct gfx3d_overlay_t {
    int                    x, y;
    unsigned int           width, height;
    gfx3d_surface_t        source; /* YUYV, UYVY, YUV420, YUV410, ARGB1555, RGB565 or ARGB8888 */
    int                    src_x, src_y;
    gfx3d_step_t           step_x, step_y;
    gfx3d_video_controls_t controls;
    gfx3d_yuv_matrix_t     yuv;
    gfx3d_color_key_t      key; /* compares the line's XRGB8888 pixel */
    gfx3d_buffer_t         chroma[2]; /* YUV420 and YUV410: U and V */
    int                    filter_x;
    int                    filter_y;
    unsigned int           weight_bits;
    int                    halves;
    gfx3d_step_t           chroma_x;
    unsigned int           hold_log2;
    gfx3d_overlay_keys_t   keys;
    unsigned int           x_shift;
    unsigned int           y_shift;
    int                    planar_steps;
    int                    chroma_src_x[2];
    int                    chroma_src_y;
    gfx3d_step_t           planar_x[2];
    gfx3d_step_t           planar_y;
    gfx3d_video_gains_t    gains;
    gfx3d_subpicture_t     subpicture;
    gfx3d_widen_t          widen;      /* RGB sources */
    /* 256 XRGB8888 entries, a gamma ramp each channel of a pixel goes through: an RGB source's texels after their
       widening, or with rgb_matrix its pixel after the matrix; a YUV source's pixel after its matrix; NULL: none */
    const uint32_t                *palette;
    const gfx3d_overlay_kernels_t *kernels; /* NULL: filter_x and filter_y */
    int                            blank_top[2]; /* rows of blank above plane k's active rows; signed */
    unsigned int                   active_rows[2];
    uint32_t                       blank[2];
    gfx3d_overlay_merge_t          merge;
    int                            signed_chroma; /* YUV sources: U and V are two's complement */
    int                            rgb_matrix;    /* RGB sources: through yuv as Y green, U blue and V red */
} gfx3d_overlay_t;

/* A frame window of width x height pixels at screen pixel (x, y): its pixel (i, j) shows the source's pixel (src_x
   + i, src_y + (j >> y_shift)), widened and through its palette, and covers line columns ((x + i) << x_shift) to ((x
   + i + 1) << x_shift) - 1; x, width, left and right are in pixels. A pixel outside the source's memory shows
   nothing, but with the source's wrap its address wraps modulo the memory's size, a power of two. An I4 source's
   pixels lie as gfx3d_surface_t says, in rows or tiles (in a Morton order or a swizzle it shows nothing); each is an index into the
   palette, or without one its grey, the value times 11h. An AI88 source's low byte is an index as a CI8 pixel is,
   its high byte the pixel's alpha. */
typedef struct gfx3d_frame_t {
    int             x, y;
    unsigned int    width, height;
    gfx3d_surface_t source; /* CI8, I4, RGB565, ARGB1555, ARGB4444, RGB888, XRGB8888, ARGB8888 or AI88; in any layout */
    int             src_x, src_y;
    gfx3d_widen_t   widen;
    const uint32_t *palette; /* 256 XRGB8888 entries; NULL: none */
    unsigned int    x_shift;
    unsigned int    y_shift;
    /* the line's top byte holds the pixel's alpha, for an overlay to merge by (GFX3D_MERGE_PER_PIXEL): ARGB1555's 1
       bit and ARGB4444's 4 widened by repeat (00h or FFh, v x 11h), ARGB8888's and AI88's as they are, FFh for a
       format without one; 0: FFh */
    int             keep_alpha;
    /* each pixel's colour c x scale_alpha, c over black at scale_alpha as gfx3d_overlay_merge_t has it, its top byte
       as it is: graphics a display dims outside an overlay's window; 0: as it is */
    int             scaled;
    uint8_t         scale_alpha;
} gfx3d_frame_t;

/* Composes a frame, a cursor or an overlay onto screen row y of a display, from mem. */
extern void gfx3d_compose_frame(const gfx3d_memory_t *mem, const gfx3d_frame_t *frame, int y, uint32_t *line, int left,
                                int right);
extern void gfx3d_compose_cursor(const gfx3d_memory_t *mem, const gfx3d_cursor_t *cursor, int y, uint32_t *line,
                                 int left, int right);
extern void gfx3d_compose_overlay(const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay, int y, uint32_t *line,
                                  int left, int right);

/* A display's overlay and cursor lines composed on worker threads, as gfx3d_compose_overlay and gfx3d_compose_cursor
   compose them: a line queued with copies of its description, palette, kernels and memory struct, each on the worker
   of its row y, so a cursor queued after an overlay line of its row composes over it. Its pixels are
   the caller's again once gfx3d_scanout_finish returns, which the caller calls before anything else draws over
   them, before the frame is shown, and before memory other than mem that a description points at changes. A
   queued line reads memory as it holds when its worker reaches it. threads: the workers, 0 composing each line at
   once; GFX3D_SCANOUT_SETTING as GFX3D_SCANOUT says (a count, or "defer"), 2 without it; GFX3D_SCANOUT_DEFERRED no
   worker, the lines queued composing at the finish on the caller's thread, so that a finish missing shows every
   time. */
#define GFX3D_SCANOUT_SETTING  (-1)
#define GFX3D_SCANOUT_DEFERRED (-2)

typedef struct gfx3d_scanout_t gfx3d_scanout_t;

extern gfx3d_scanout_t *gfx3d_scanout_create(int threads);
extern void             gfx3d_scanout_close(gfx3d_scanout_t *s);
extern void             gfx3d_scanout_overlay(gfx3d_scanout_t *s, const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay,
                                              int y, uint32_t *line, int left, int right);
extern void             gfx3d_scanout_cursor(gfx3d_scanout_t *s, const gfx3d_memory_t *mem, const gfx3d_cursor_t *cursor,
                                             int y, uint32_t *line, int left, int right);
extern void             gfx3d_scanout_finish(gfx3d_scanout_t *s);

/* A guard of the CPU's access to memory a renderer may hold drawing of outside it, for a chip's draws and its
   CPU-side memory handlers to share. */
typedef struct gfx3d_guard_t gfx3d_guard_t;

typedef enum gfx3d_guard_mode_t {
    GFX3D_GUARD_UNTRACKED,   /* the CPU never waits for held drawing: the chip synchronizes before it looks */
    GFX3D_GUARD_SAME_THREAD, /* the CPU's accesses come on the thread that draws */
    GFX3D_GUARD_OTHER_THREAD /* on another: a lock orders them with the draws */
} gfx3d_guard_mode_t;

/* Told of colour bytes drawn, once they are in memory, as the display refreshes them; told when the renderer starts
   (1) or stops (0) holding drawing the CPU's accesses wait for, as a chip swaps in memory handlers that call
   gfx3d_guard_cpu_read, gfx3d_guard_cpu_access and gfx3d_guard_cpu_written, so that while nothing is held they cost
   nothing. Each comes on the thread that draws, or on the CPU's thread from those calls, under the guard. */
typedef void (*gfx3d_drawn_t)(void *priv, uint32_t offset, uint32_t size);
typedef void (*gfx3d_holding_t)(void *priv, int holding);

/* A guard over a renderer; NULL when out of memory. */
extern gfx3d_guard_t *gfx3d_guard_create(gfx3d_renderer_t *renderer, gfx3d_guard_mode_t mode, gfx3d_drawn_t drawn,
                                         gfx3d_holding_t holding, void *priv);
extern void           gfx3d_guard_close(gfx3d_guard_t *guard);

/* The thread that draws holds the guard around each draw, what it changes that the draw reads, and
   gfx3d_guard_drew. */
extern void gfx3d_guard_take(gfx3d_guard_t *guard);
extern void gfx3d_guard_give(gfx3d_guard_t *guard);

/* After an operation that wrote [offset, offset + size) of the memory drawn to, which the renderer may hold back;
   color: bytes the display shows, told drawn once in memory. A draw, a fill and a blit tell it so: */
extern void gfx3d_guard_wrote(gfx3d_guard_t *guard, uint32_t offset, uint32_t size, int color);

/* after a draw of the state over rows y0 to y1, the colour rows it changed and its buffers' clip rows, which the
   renderer's copies of them cover; */
extern void gfx3d_guard_drew(gfx3d_guard_t *guard, const gfx3d_state_t *state, int y0, int y1);

/* after a draw of a triangle of the state, as gfx3d_guard_drew over the rows its vertices span and a row past each
   for the pixels on its edges; a vertex past the clip, or not a number, takes the clip's edge; */
extern void gfx3d_guard_drew_triangle(gfx3d_guard_t *guard, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                      const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2);

/* after a draw of spans of the state, as gfx3d_guard_drew over the rows they are on; */
extern void gfx3d_guard_drew_spans(gfx3d_guard_t *guard, const gfx3d_state_t *state, const gfx3d_fixed_span_t *spans,
                                   unsigned int count);

/* after a gfx3d_fill the renderer took, its rectangle; after a gfx3d_blit, or a gfx3d_blit_line of the walk when walk
   is not NULL, or a gfx3d_blit_triangle, what it wrote of the memory drawn to. */
extern void gfx3d_guard_filled(gfx3d_guard_t *guard, const gfx3d_fill_t *fill);
extern void gfx3d_guard_blitted(gfx3d_guard_t *guard, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk);
extern void gfx3d_guard_blitted_triangle(gfx3d_guard_t *guard, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                                         const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center);

/* Whether the renderer holds drawing outside memory. */
extern int gfx3d_guard_holds(const gfx3d_guard_t *guard);

/* Puts every draw into memory and tells every colour byte drawn. */
extern void gfx3d_guard_synchronize(gfx3d_guard_t *guard);

/* Before the CPU reads or writes [offset, offset + size): what is held over those bytes, drawing to them or reading
   them, goes into memory first, so a read sees it and a store lands after it; a few compares where nothing is. */
extern void gfx3d_guard_cpu_access(gfx3d_guard_t *guard, uint32_t offset, uint32_t size);

/* gfx3d_guard_cpu_access before a read alone: only drawing to the bytes goes into memory first. A held draw that only
   reads them, such as one sampling a texture, stays held. */
extern void gfx3d_guard_cpu_read(gfx3d_guard_t *guard, uint32_t offset, uint32_t size);

/* gfx3d_guard_cpu_read for a reader that can ask again, such as scan-out once a frame, as gfx3d_synchronize_try:
   it waits for no host GPU. Returns GFX3D_SYNC_LANDED when memory took pixels of the bytes, which it tells drawn as
   gfx3d_guard_cpu_access does, and GFX3D_SYNC_BEHIND while drawing over them is not in memory yet. */
extern int gfx3d_guard_cpu_access_try(gfx3d_guard_t *guard, uint32_t offset, uint32_t size);

/* After the CPU wrote [offset, offset + size), told to the renderer while it holds drawing: a later draw may sample
   those bytes, which a renderer holding nothing compares by itself before its next draw. */
extern void gfx3d_guard_cpu_written(gfx3d_guard_t *guard, uint32_t offset, uint32_t size);

/* The backend a renderer setting names: "auto", "metal", "vulkan", "opengl" or "software"; auto for anything else. */
extern gfx3d_backend_t gfx3d_backend_named(const char *setting);
extern const char     *gfx3d_backend_name(gfx3d_backend_t backend);

/* Defaults, with the padding zeroed so equal states match byte for byte. */
extern void gfx3d_state_reset(gfx3d_state_t *state);
extern void gfx3d_texture_reset(gfx3d_texture_t *texture);
/* A copy: write mask all ones, clip unbounded, every outcome GFX3D_BLIT_STORE_ROP 0xCC, steps 0, 1, 1, INT32_MAX,
   nearest, bytes, keys off with masks all ones, an 8x8 pattern, RGB565, no result bits; blend off, set to ONE, ZERO,
   ADD with the texel's own colour and alpha. */
extern void gfx3d_blit_reset(gfx3d_blit_t *op);

/* The software pipeline. */

/* Shades and writes pixels x0 <= x < x1 of row y. start holds the attributes at the centre of pixel x0, dx their
   per-pixel increments and dy their per-row increments (used only for the texture level of detail). */
extern void gfx3d_shade_span(const gfx3d_memory_t *mem, const gfx3d_state_t *state, int y, int x0, int x1,
                             const gfx3d_attr_t *start, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy);

/* Rasterizes a triangle with the top-left fill rule. pixel_center is the offset of a pixel's sample point from
   its integer coordinate: 0.5 for OpenGL style coordinates, 0 when integer coordinates are pixel centres.
   Returns the pixels covered inside the clip rectangle, before depth and alpha tests. */
extern unsigned int gfx3d_draw_triangle(const gfx3d_memory_t *mem, const gfx3d_state_t *state,
                                        const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2,
                                        float pixel_center);

/* The greater depth step, along a row or down a column, of a triangle's z of 0 to 1, as gfx3d_draw_triangle takes it
   from the plane through its vertices: the depth_slope of the lines or points that outline it. 0 for a triangle of no
   area. */
extern float gfx3d_depth_slope_of(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2);

/* Rasterizes a line from v0 to v1, a pixel a step along its major axis, x unless it runs further in y: the major
   pixels from the one that holds v0 to the one that holds v1, or one short of it without last_pixel, and on each
   the minor pixel that holds the line at the major pixel's centre, the lesser on a tie. Its attributes go along
   the major axis, from v0's at the first pixel to v1's at the pixel that holds v1. pixel_center as for
   gfx3d_draw_triangle. Returns the pixels drawn inside the clip rectangle, before depth and alpha tests. */
extern unsigned int gfx3d_draw_line(const gfx3d_memory_t *mem, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                    const gfx3d_vertex_t *v1, int last_pixel, float pixel_center);

/* As gfx3d_draw_line, drawing only the major pixels the stipple draws, walked from v0's end; it stays as it was.
   NULL: none. */
extern unsigned int gfx3d_draw_stippled_line(const gfx3d_memory_t *mem, const gfx3d_state_t *state,
                                             const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                                             float pixel_center, const gfx3d_line_stipple_t *stipple);

/* Rasterizes a wide line as Celsius draws one: along its major axis, x unless it runs further in y, the pixels p from
   the end it starts at, taken, to the other, not, inside the clip (ceil(c - pixel_center) of each end c running
   up, floor(c - pixel_center) + 1 running down); on each, at t = (p + pixel_center - the start's coordinate) / its
   run, the minor pixels q with m - width / 2 < q <= m + width / 2 inside the clip, m the line's minor coordinate at
   t less pixel_center, all of the attributes v0's + (v1's - v0's) * t. Returns the pixels inside the clip
   rectangle, before depth and alpha tests. */
extern unsigned int gfx3d_draw_wide_line(const gfx3d_memory_t *mem, const gfx3d_state_t *state, const gfx3d_vertex_t *v0,
                                         const gfx3d_vertex_t *v1, float width, float pixel_center);

/* As gfx3d_draw_wide_line, drawing a major pixel's minor pixels only where the stipple draws that major pixel, walked
   from v0's end; it stays as it was. NULL: none. */
extern unsigned int gfx3d_draw_stippled_wide_line(const gfx3d_memory_t *mem, const gfx3d_state_t *state,
                                                  const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float width,
                                                  float pixel_center, const gfx3d_line_stipple_t *stipple);

/* Rasterizes spans of a span state, each pixel's colour and depth its sums read as the state's span rules say, inside
   the clip; a state gfx3d_draw_spans draws nothing of draws nothing here either. Returns the pixels inside the clip,
   before depth and alpha tests. */
extern unsigned int gfx3d_draw_fixed_spans(const gfx3d_memory_t *mem, const gfx3d_state_t *state,
                                           const gfx3d_fixed_span_t *spans, unsigned int count, gfx3d_dither_carry_t *carry);

/* Whether gfx3d_draw_spans draws spans of the state: a span state without specular, a register combiner, a stencil, a
   stipple or table fog, of one texture at most, of GFX3D_LOD_MAX_DERIVATIVE and a span_coord_shift of 8 to 32, without
   weight_bits or GFX3D_WRAP_MIRROR_COMPLEMENT, not a cube map. Spans read no perspective: S and T are as they give
   them. */
extern int gfx3d_spans_drawn(const gfx3d_state_t *state);

/* Calls span(priv, y, x0, x1) for every row a triangle covers, with the fill rule of gfx3d_draw_triangle. Only
   rows clip_top <= y < clip_bottom are visited; x0 <= x < x1 is not clipped. */
typedef void (*gfx3d_span_t)(void *priv, int y, int x0, int x1);

extern void gfx3d_walk_triangle(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2,
                                int clip_top, int clip_bottom, float pixel_center, gfx3d_span_t span, void *priv);

/* A plane of clip space: a vertex (x, y, z, w) is inside where k[0] x + k[1] y + k[2] z + k[3] w >= 0, on the plane
   too. A struct, so a chip's own planes pass as const. */
typedef struct gfx3d_clip_plane_t {
    float k[4];
} gfx3d_clip_plane_t;

#define GFX3D_CLIP_MAX_PLANES 16
#define GFX3D_CLIP_MAX_IN     8  /* vertices of a polygon to clip */
#define GFX3D_CLIP_MAX_FLOATS 64 /* floats of a vertex */

/* The planes the vertex v (x, y, z, w) lies outside, bit k for planes[k]; a distance that is not a number is outside.
   A primitive whose vertices' codes are all 0 needs no clip; one whose codes share a bit is outside that plane whole.
   Past GFX3D_CLIP_MAX_PLANES planes every bit is set: the vertex is outside, as the clippers keep nothing. */
extern uint32_t gfx3d_clip_outcode(const gfx3d_clip_plane_t *planes, unsigned int planes_n, const float *v);

/* Clips the convex polygon in[0..n) to the planes, as a transform unit clips before the divide by w. A vertex is
   floats floats, x, y, z and w first, then attributes, all carried linearly in clip space, so perspective-correct.
   An edge is cut from its inside end, so two polygons sharing an edge get the same vertex on it. out, apart from in,
   has room for n + planes_n vertices. Returns the vertices left: 0 when fewer than 3 are, or past the limits above. */
extern unsigned int gfx3d_clip_polygon(const gfx3d_clip_plane_t *planes, unsigned int planes_n, const float *in,
                                       unsigned int n, unsigned int floats, float *out);

/* Clips the segment v0 v1 to the planes in place, each end moved along it; 0 when nothing of it is left. */
extern int gfx3d_clip_segment(const gfx3d_clip_plane_t *planes, unsigned int planes_n, float *v0, float *v1,
                              unsigned int floats);

/* Writes a fill into memory; its rows must lie inside it. */
extern void gfx3d_fill_memory(const gfx3d_memory_t *mem, const gfx3d_fill_t *fill);

/* Draws a blit into memory at once. */
extern void gfx3d_blit_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op);

/* Draws a line into memory at once, as gfx3d_blit_line; the pattern stays as it was. */
extern void gfx3d_blit_line_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                                   const gfx3d_line_pattern_t *pattern);

/* Draws a triangle into memory at once, as gfx3d_blit_triangle. */
extern void gfx3d_blit_triangle_memory(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0,
                                       const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2, float pixel_center);

/* A raster operation of three operands (a Windows ROP3) on each bit: bit (p << 2 | s << 1 | d) of rop. */
extern uint32_t gfx3d_rop3(uint8_t rop, uint32_t p, uint32_t s, uint32_t d);

/* Bytes per pixel: 0 for CI4, 2 for a 4:2:2 pixel. */
extern unsigned int gfx3d_bytes_per_pixel(gfx3d_format_t format);

/* Of a planar YUV format, the log2 of the texels a side its U and V each cover: 1 for YUV420, 2 for YUV410; else 0,
   YUV_PLANAR's being its texture's chroma_log2. Inline: a texture's texel reads take it. */
static inline unsigned int
gfx3d_chroma_log2(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_YUV420) ? 1 : ((format == GFX3D_FMT_YUV410) ? 2 : 0);
}

/* Whether a format is planar YUV: YUV420, YUV410 or YUV_PLANAR. */
static inline int
gfx3d_format_planar(gfx3d_format_t format)
{
    return gfx3d_chroma_log2(format) || (format == GFX3D_FMT_YUV_PLANAR);
}

/* ARGB8888 to the format, without dithering; bits beyond the format are zero. */
extern uint32_t gfx3d_pack_color(gfx3d_format_t format, uint32_t argb);

/* A pixel of the format as ARGB8888. Formats without alpha read as opaque; YUV reads as 0, its texels need
   gfx3d_fetch_texel. */
extern uint32_t gfx3d_unpack_color(gfx3d_format_t format, uint32_t pixel, const uint32_t *palette);

extern int gfx3d_compare(gfx3d_compare_t func, uint32_t value, uint32_t reference);

/* Texel of the level as ARGB8888, with wrapping applied; keyed, when not NULL, is set when the texel matched
   the keys, which makes the result 0; never under key_nearest. */
extern uint32_t gfx3d_fetch_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *texture, unsigned int level,
                                  int u, int v, int *keyed);

/* How a texture samples at a level of detail: with a filter, at one level, or at two blended by a fraction of the
   second, 0 to 255. */
typedef struct gfx3d_texture_plan_t {
    gfx3d_filter_t filter;
    unsigned int   levels; /* 1 or 2 */
    unsigned int   level[2];
    uint32_t       fraction;
} gfx3d_texture_plan_t;

/* The plan of a sample at a level of detail derived from the texture's coordinates, as gfx3d_sample_texture takes
   it. */
extern void gfx3d_texture_plan(const gfx3d_texture_t *texture, float lod, gfx3d_texture_plan_t *plan);

/* Filtered sample as ARGB8888 at normalized s and t; lod is log2 of texels per pixel at the base level. */
extern uint32_t gfx3d_sample_texture(const gfx3d_memory_t *mem, const gfx3d_texture_t *texture, float s, float t,
                                     float lod, int *keyed);

/* The level a texture samples at from a level of detail derived from its coordinates, and the fraction of a
   level, 0 to 255, its level of detail lies beyond it; within its levels. */
extern void gfx3d_texture_detail(const gfx3d_texture_t *texture, float lod, unsigned int *level, unsigned int *fraction);

/* The texel nearest (s, t) in the map nearest lod, unfiltered, as ARGB8888. */
extern uint32_t gfx3d_nearest_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *texture, float s, float t,
                                    float lod);

/* A pixel's fixed-point coordinates in a span, by the texture's span_coord_shift, and their derivatives. */
typedef struct gfx3d_fixed_coord_t {
    int64_t s, t;
    int64_t dsdx, dtdx, dsdy, dtdy;
} gfx3d_fixed_coord_t;

/* The texel at a span's fixed-point coordinates under GFX3D_LOD_MAX_DERIVATIVE, as ARGB8888, as gfx3d_sample_texture
   samples float ones: keyed set when the keys hide the pixel; level and fraction the level of detail's whole level and
   fraction, 0 to 255; nearest, when not NULL, the texel the nearest filter reads in the nearest level. */
extern uint32_t gfx3d_sample_fixed(const gfx3d_memory_t *mem, const gfx3d_texture_t *texture, const gfx3d_fixed_coord_t *c,
                                   int *keyed, uint32_t *nearest, unsigned int *level, unsigned int *fraction);

#ifdef __cplusplus
}
#endif

#endif /*VIDEO_GFX3D_H*/
