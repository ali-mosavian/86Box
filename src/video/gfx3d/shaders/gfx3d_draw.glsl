/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the draw shaders share, the draw's
 *          parameters as draw_t in gfx3d_gpu.c lays them out.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gfx3d_shader.h"
#include "gfx3d_layout.glsl"

GFX3D_UNIFORMS uniform Draw {
    ivec4 target_bits;                    /* r g b a kept by the target format, 0 for a channel that reads as 255 */
    ivec4 dither_bits;                    /* r g b */
    ivec4 fog_color;                      /* r g b */
    ivec4 sampling[SH_MAX_TEXTURES];      /* a stage's wrap s, wrap t, magnification, minification */
    ivec4 stage_mode[SH_MAX_TEXTURES];    /* its mip filter, derive_lod, fixed_lod, weight_bits */
    vec4  stage_lod[SH_MAX_TEXTURES];     /* its lod, lod_bias, texel_offset and min_lod */
    ivec4 stage_levels[SH_MAX_TEXTURES];  /* the parity of its levels that hold texels */
    ivec4 stage_detail[SH_MAX_TEXTURES];  /* its detail factor's level of detail in 256ths of a level, scale and max */
    ivec4 units_rgb;                      /* the colour unit's, stage 0's, stage 1's and the fog unit's colour combine */
    ivec4 units_alpha;                    /* their alpha combines */
    ivec4 flips;                          /* stage 0's and stage 1's */
    uvec4 colors;                         /* colour 0 and colour 1, ARGB8888 */
    uvec4 borders;                        /* stage 0's and stage 1's border colour, ARGB8888 */
    ivec4 clip_rects[SH_MAX_CLIP_RECTS];  /* left, top, right, bottom */
    ivec4 clip_mode;                      /* the clip rectangles that clip, and those of them that exclude, a bit each */
    uvec4 rc_stages[SH_RC_STAGES];        /* a general stage's colour inputs, alpha inputs, colour and alpha outputs */
    uvec4 rc_final;                       /* the final stage's a b c d, its e f g and clamp_sum */
    uvec4 rc_constants;                   /* constant 0, 1 and 2, ARGB8888 */
    uvec4 fog_entries[8];                 /* GFX3D_FOG_TABLE_W's 64 entries, then their deltas, four bytes a word */
    uvec4 combine_keys[SH_COMBINE_KEYS];  /* a combine key's source, func, key and mask */
    uvec4 stipple_rows[8];                /* the stipple's 32 rows, four a word, bit 31 the first column */
    vec2  size;                           /* of the GPU copy, in pixels */
    int   target_mix;
    int   gouraud;
    int   textures;
    int   product;
    int   alpha_mask;
    int   diffuse_texel;
    int   specular;
    int   fog;
    int   alpha_test;
    int   alpha_func;
    int   alpha_ref;
    int   alpha_test_input;
    int   alpha_out;
    int   dither; /* SH_DITHER_* */
    int   round_half;
    int   quantize;
    uint  zero_extend; /* ARGB8888 bits a target that widens with zero bits keeps of its unpacked colour; else all */
    int   register_combine;
    int   rc_stage_count;
    int   rc_precision;
    float depth_scale; /* 2^depth_bits */
    float depth_unit;  /* 2^-depth_bits */
    int   depth_max;
    float y_dir; /* -1 where clip space y runs up from the last row */
    int   color_op;
    int   fog_table; /* the fog is fog_entries' at W */
    int   depth_source; /* SH_DEPTH_* */
    int   depth_bias;
    int   depth_from_constant; /* the depth written is depth_constant, as stored, for the depth test alone */
    uint  depth_constant;
    int   alpha_in_depth; /* the depth written is the alpha dest_alpha leaves, as stored */
    int   dest_alpha;     /* SH_DEST_ALPHA_*: of one that reads no destination for the alpha planes */
    int   shader_blend;   /* blend in the shader against u_destination, as the interpreter does */
    int   blend_src;      /* SH_BLEND_* */
    int   blend_dst;
    int   blend_op;      /* SH_BLEND_OP_* */
    int   blend_product; /* SH_PRODUCT_* */
    int   blend_wrap;
    int   dither_subtract; /* 0, or SH_DITHER_ON with SH_DITHER_2X2 for the matrix the dither comes back by */
    int   stipple;         /* a pixel draws where its stipple_rows bit is set */
    uint  blend_color;     /* ARGB8888, the constant SH_BLEND_CONST_COLOR and the others weigh by */
}
u;
