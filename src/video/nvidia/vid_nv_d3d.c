/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 Direct3D triangles (classes 54h and 55h,
 *          and NV3's 48h, which PGRAPH takes into 54h's state up to the
 *          GeForce 256): the methods' state, in PGRAPH's Direct3D
 *          registers on the TNT family (envytools' pgraph_class_d3d56.cc)
 *          and in the Celsius registers and PIPE on the GeForce 256
 *          family (pgraph_class_emu_d3d56.cc, vid_nv_celsius.c), the
 *          gfx3d state it translates to, and the vertices of the
 *          triangles a draw method names.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"
#include "vid_nv_celsius.h"

/* Texture unit 0 of class 55h when only unit 1 is bound: the combiner reads its texel as 0. */
static uint8_t              nv_d3d_zero_texel[4];
static const gfx3d_memory_t nv_d3d_zero_texture = { nv_d3d_zero_texel, sizeof(nv_d3d_zero_texel) };

/* The context methods of both classes: the texture DMA objects A (184h) and B (188h), and the 3D surfaces (18Ch).
   Returns 0 for another method. */
static int
nv_d3d_bind(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t instance)
{
    if (method == NV4_GRAPH_DMA_A || method == NV4_GRAPH_DMA_B)
        nv_bind_dma_aligned(d, subchannel, method == NV4_GRAPH_DMA_A ? NV_BIND_DMA_A : NV_BIND_DMA_B, 2, instance);
    else if (method == NV4_TTRI_SURFACES)
        nv_bind_surface_3d(d, subchannel, cls->id >= 0x80, instance);
    else
        return 0;
    return 1;
}

/* Whether the `bits` bits of `value` from bit `shift` up lie in low-high. */
static int
nv_d3d_in(uint32_t value, unsigned shift, unsigned bits, unsigned low, unsigned high)
{
    const unsigned field = (value >> shift) & ((1u << bits) - 1);
    return field >= low && field <= high;
}

/* The values the state methods take without a data error (envytools' hwtest pgraph_class_d3d56.cc; for the NV10
   family, whose 94h and 95h are 54h and 55h, pgraph_class_emu_d3d56.cc, which agrees but where noted). PGRAPH stores
   any other value all the same; `d3d5` is class 54h or 94h. */

/* TEXTURE_FORMAT: DMA object A (1) or B (2), the color key bits 0 or, on 54h, 1, both origins 1 or 2, a color format,
   bit 11 clear, a level count, sizes up to 2048 and address modes 1-4. */
static int
nv_d3d_format_valid(uint32_t value, int d3d5)
{
    return nv_d3d_in(value, 0, 2, 1, 2) && nv_d3d_in(value, 2, 2, 0, d3d5 ? 1 : 0) && nv_d3d_in(value, 4, 2, 1, 2) && nv_d3d_in(value, 6, 2, 1, 2) && nv_d3d_in(value, 8, 3, 1, 7) && !(value & 0x800) && nv_d3d_in(value, 12, 4, 1, 15) && nv_d3d_in(value, 16, 4, 0, 11) && nv_d3d_in(value, 20, 4, 0, 11) && nv_d3d_in(value, 24, 3, 1, 4) && nv_d3d_in(value, 28, 3, 1, 4);
}

/* TEXTURE_FILTER: bits 7:5 and 14:13 clear, minify and magnify filters 1-6. */
static int
nv_d3d_filter_valid(uint32_t value)
{
    return !(value & 0x60e0) && nv_d3d_in(value, 24, 3, 1, 6) && nv_d3d_in(value, 28, 3, 1, 6);
}

/* BLEND: a texture map blend 1-8 on 54h and 0 on 55h, the mask bit 1 or 2, a shade mode, bits 11:9, 15:13, 19:17 and
   23:21 clear, and blend factors 1-11. */
static int
nv_d3d_blend_valid(uint32_t value, int d3d5)
{
    return nv_d3d_in(value, 0, 4, d3d5 ? 1 : 0, d3d5 ? 8 : 0) && nv_d3d_in(value, 4, 2, 1, 2) && nv_d3d_in(value, 6, 2, 1, 3) && !(value & 0x00eeee00) && nv_d3d_in(value, 24, 4, 1, 11) && nv_d3d_in(value, 28, 4, 1, 11);
}

/* CONTROL: alpha and depth compares 1-8, bit 15 clear, a cull mode, on 54h no channel write enables (bits 29:25),
   and a depth format 1 or 2. */
static int
nv_d3d_control_valid(uint32_t value, int d3d5)
{
    return nv_d3d_in(value, 8, 4, 1, 8) && !(value & 0x8000) && nv_d3d_in(value, 16, 4, 1, 8) && nv_d3d_in(value, 20, 2, 1, 3) && !(d3d5 && (value & 0x3e000000)) && nv_d3d_in(value, 30, 2, 1, 2);
}

/* COMBINE_ALPHA and COMBINE_COLOR of `combiner`: four inputs of a source 1-7, bits 7:5 of the first three clear, and
   an operation. Source 7 only in 55h's combiner 0; NV10's 95h has it in neither (pgraph_class_emu_d3d56.cc). */
static int
nv_d3d_combine_valid(uint32_t value, unsigned combiner, unsigned id)
{
    const unsigned last = combiner || id != 0x55 ? 6 : 7;
    if ((value & 0x00e0e0e0) || !(value >> 29))
        return 0;
    for (unsigned shift = 2; shift < 32; shift += 8)
        if (!nv_d3d_in(value, shift, 3, 1, last))
            return 0;
    return 1;
}

/* STENCIL_FUNC: bits 3:1 clear and a compare 1-8. */
static int
nv_d3d_stencil_func_valid(uint32_t value)
{
    return !(value & 0xe) && nv_d3d_in(value, 4, 4, 1, 8);
}

/* STENCIL_OP: three operations 1-8, bits 31:12 clear. */
static int
nv_d3d_stencil_op_valid(uint32_t value)
{
    return nv_d3d_in(value, 0, 4, 1, 8) && nv_d3d_in(value, 4, 4, 1, 8) && nv_d3d_in(value, 8, 4, 1, 8) && !(value >> 12);
}

/* A data error for a value that is not `valid`. */
static void
nv_d3d_check(nv_t *d, int valid)
{
    if (!valid)
        nv_pgraph_data_error(d);
}

/* The compare of a 1-based compare field; others always pass. */
static gfx3d_compare_t
nv_d3d_compare(unsigned value)
{
    return value >= 1 && value <= 8 ? (gfx3d_compare_t) (value - 1) : GFX3D_CMP_ALWAYS;
}

/* The stencil operation of a 1-based CONTROL2 field, in Direct3D's order (KEEP, ZERO, REPLACE, INCRSAT, DECRSAT,
   INVERT, INCR, DECR); others keep. */
static gfx3d_stencil_op_t
nv_d3d_stencil_op(unsigned value)
{
    return value >= 1 && value <= 8 ? (gfx3d_stencil_op_t) (value - 1) : GFX3D_STENCIL_KEEP;
}

/* Whether a draw of class 55h's state tests the stencil: CONTROL1 bit 0. */
static int
nv_d3d_stencil_enabled(const nv4_triangle_state_t *state, int multitexture)
{
    return multitexture && (state->stencil_func & 1);
}

/* Class 55h's stencil test (CONTROL1) and operations (CONTROL2) on a 32-bit target's Z24S8 zeta, the stencil in bits
   7:0 below the depth; CONTROL0 bit 25 enables its writes. A 16-bit target's Z16 holds no stencil. */
static void
nv_d3d_stencil(const nv4_triangle_state_t *state, gfx3d_state_t *st)
{
    if (st->depth_bits != 24)
        return;
    st->stencil_test       = 1;
    st->stencil_shift      = 0;
    st->stencil_func       = nv_d3d_compare((state->stencil_func >> 4) & 15);
    st->stencil_ref        = state->stencil_func >> 8;
    st->stencil_mask       = state->stencil_func >> 16;
    st->stencil_write_mask = (state->control & 0x2000000) ? state->stencil_func >> 24 : 0;
    st->stencil_fail       = nv_d3d_stencil_op(state->stencil_operation & 15);
    st->stencil_depth_fail = nv_d3d_stencil_op((state->stencil_operation >> 4) & 15);
    st->stencil_pass       = nv_d3d_stencil_op((state->stencil_operation >> 8) & 15);
}

/* The blend factor of a 1-based factor field; others are one. */
static gfx3d_blend_t
nv_d3d_blend_factor(unsigned value)
{
    return value >= 1 && value <= 11 ? (gfx3d_blend_t) (value - 1) : GFX3D_BLEND_ONE;
}

static gfx3d_wrap_t
nv_d3d_wrap(unsigned mode)
{
    switch (mode) {
        case 2:
            return GFX3D_WRAP_MIRROR;
        case 3:
        case 4:
            return GFX3D_WRAP_CLAMP;
        default:
            return GFX3D_WRAP_REPEAT;
    }
}

/* FORMAT's texel origins as the grid of a texture whose filters are set. PGRAPH keeps one bit an origin, bit 5
   ORIGIN_ZOH (nearest) and bit 7 ORIGIN_FOH (bilinear), CORNER 1 and CENTER 0 (NVIDIA's NV4 reference, FORMAT0/1;
   the TNT's FORMAT method stores the word less bits 0, 3, 4 and 6, envytools' pgraph_class_d3d56.cc): 54h's and
   55h's CORNER (2) sets it, CENTER (1) leaves it clear. CORNER is Direct3D's and OpenGL's grid, texel i centred at
   u x size = i + 0.5: NVIDIA's Direct3D sends it unless TEXELALIGNMENT says otherwise (5.32's default 3, 29.57's
   nvSetDX6TextureState), and its OpenGL ICDs send it in Celsius TEX_FORMAT, where NV10's translation puts these
   bits. CENTER centres texel i at i, half a texel on, as rnndb's names read and as 3.68's one centred draw
   (sub_B00D3500, a nearest copy on whole pixels) needs. 48h's CONFIG sets the ZOH bit for ZOH_MS alone and its
   TEXTURE_FORMAT clears the FOH bit, so 48h's ZOH and FOH are centred, as NV3 draws them. gfx3d takes one offset a
   texture, so where the two filters differ the magnify filter's origin decides. */
static void
nv_d3d_origin(gfx3d_texture_t *texture, uint32_t format)
{
    const unsigned corner = (format >> (texture->mag_filter == GFX3D_FILTER_LINEAR ? 7 : 5)) & 1;
    texture->texel_offset = corner ? 0.0f : 0.5f;
}

/* A texture's FORMAT and FILTER into `texture`, and in `offsets` each level's offset from its first texel: levels
   in Morton order, one after another. Colour format 0 is Y8 too: the TNT keeps 54h's Y8 (1) as 0 (envytools'
   MthdD3D56TexFormat). Returns its bytes, or 0 for a format or size it cannot have. */
static uint32_t
nv_d3d_texture(const nv4_texture_state_t *state, gfx3d_texture_t *texture, uint32_t offsets[GFX3D_MAX_LEVELS])
{
    static const gfx3d_format_t formats[] = { GFX3D_FMT_Y8, GFX3D_FMT_Y8, GFX3D_FMT_ARGB1555,
                                              GFX3D_FMT_XRGB1555, GFX3D_FMT_ARGB4444, GFX3D_FMT_RGB565,
                                              GFX3D_FMT_ARGB8888, GFX3D_FMT_XRGB8888 };
    const unsigned              format    = (state->format >> 8) & 15;
    if (format > 7)
        return 0;
    gfx3d_texture_reset(texture);
    texture->format      = formats[format];
    texture->log2_width  = (state->format >> 16) & 15;
    texture->log2_height = (state->format >> 20) & 15;
    if (texture->log2_width > 11 || texture->log2_height > 11)
        return 0;
    texture->levels       = MIN(MAX(1u, (state->format >> 12) & 15), 1 + MAX(texture->log2_width, texture->log2_height));
    texture->layout       = GFX3D_LAYOUT_COMPACT_MORTON;
    texture->wrap_s       = nv_d3d_wrap((state->format >> 24) & 7);
    texture->wrap_t       = nv_d3d_wrap((state->format >> 28) & 7);
    const unsigned minify = (state->filter >> 24) & 7;
    texture->min_filter   = minify == 2 || minify == 4 || minify == 6 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    texture->mag_filter   = ((state->filter >> 28) & 7) == 2 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    texture->mip_filter   = minify >= 5 ? GFX3D_MIP_LINEAR : minify >= 3 ? GFX3D_MIP_NEAREST
                                                                         : GFX3D_MIP_NONE;
    nv_d3d_origin(texture, state->format);
    /* eighths of a level, as nvTranslateLODBias sends them */
    texture->lod_bias = (int8_t) (state->filter >> 16) / 8.0f;
    uint32_t bytes    = 0;
    for (unsigned level = 0; level < texture->levels; level++) {
        const unsigned width  = texture->log2_width - MIN(texture->log2_width, level);
        const unsigned height = texture->log2_height - MIN(texture->log2_height, level);
        offsets[level]        = bytes;
        bytes += (1u << (width + height)) * gfx3d_bytes_per_pixel(texture->format);
    }
    return bytes;
}

/* The color channels CONTROL bits 29-26 let class 55h write, as a mask of `format`. */
static uint32_t
nv_d3d_write_mask(gfx3d_format_t format, uint32_t control)
{
    const unsigned channels = (control >> 26) & 15;
    const uint32_t argb     = ((channels & 1) ? 0xff000000 : 0) | ((channels & 2) ? 0x00ff0000 : 0) | ((channels & 4) ? 0x0000ff00 : 0) | ((channels & 8) ? 0x000000ff : 0);
    return gfx3d_bytes_per_pixel(format) < 4 ? gfx3d_pack_color(format, argb) : argb;
}

/* Translates a channel's Direct3D state into the gfx3d state of draws to a surface of SURFACE_FORMAT color format
   `color_format`, with the textures bound that `units` has a bit for; class 55h with `multitexture`. Returns 1, 0 for
   a state that draws nothing (a color format 53h does not set, or a texture or blend value the methods take only as
   a data error). BLEND's texture map is Direct3D's legacy texture blend: DECAL (1) and COPY (7)
   take the texel's colour and alpha, as the TNT's GL drivers' GL_REPLACE does. DECALMASK and MODULATEMASK keep the
   vertex alpha and draw the texel's colour, and its product with the vertex colour, where the texel alpha's MSB is
   set, else the vertex colour. */
int
nv_d3d_translate(const nv4_triangle_state_t *state, uint32_t color_format, unsigned units, int multitexture,
                 nv_d3d_draw_t *draw)
{
    static const gfx3d_tex_func_t functions[] = { GFX3D_TEX_REPLACE, GFX3D_TEX_MODULATE, GFX3D_TEX_DECAL_ALPHA,
                                                  GFX3D_TEX_MODULATE_ALPHA, GFX3D_TEX_DECAL, GFX3D_TEX_MODULATE,
                                                  GFX3D_TEX_REPLACE, GFX3D_TEX_ADD };
    gfx3d_state_t                *st          = &draw->state;
    uint32_t                      kept;
    gfx3d_state_reset(st);
    if (!nv_target_color_format(color_format, &st->color_format, &kept))
        return 0;
    st->alpha_ref   = state->control & 255;
    st->alpha_func  = nv_d3d_compare((state->control >> 8) & 15);
    st->alpha_test  = (state->control & 0x1000) != 0;
    st->depth_test  = (state->control & 0x4000) != 0;
    st->depth_func  = nv_d3d_compare((state->control >> 16) & 15);
    st->depth_write = (state->control & 0x1000000) != 0;
    st->depth_bits  = nv_target_zeta_bytes(color_format) == 2 ? 16 : 24;
    /* Z24S8: the depth in bits 31:8 above the stencil, as nvClear2 fills it (depth << 8 | stencil) */
    st->depth_shift = st->depth_bits == 24 ? 8 : 0;
    /* Bit 23, the W buffer: the depth is 1/RHW, which the drivers' RHW scale puts at 1 on the far plane. FLOAT Z
       (bits 31:30 = 2) goes in fixed point too: how the chip encodes it is not known. */
    st->depth_source = (state->control & 0x800000) ? GFX3D_DEPTH_W_FIXED : GFX3D_DEPTH_Z;
    st->dither       = (state->control & 0x400000) != 0;
    st->gouraud      = ((state->blend >> 6) & 3) != 1;
    st->perspective  = (state->blend & 0x100) != 0;
    st->specular     = (state->blend & 0x1000) != 0;
    st->fog          = (state->blend & 0x10000) != 0;
    st->fog_color    = state->fog & 0xffffff;
    st->blend        = (state->blend & 0x100000) != 0;
    st->blend_src    = nv_d3d_blend_factor((state->blend >> 24) & 15);
    st->blend_dst    = nv_d3d_blend_factor(state->blend >> 28);
    st->textures     = (units & 2) ? 2 : (units & 1);
    for (unsigned unit = 0; unit < 2; unit++) {
        draw->texture_bytes[unit] = 0;
        if (!(units & (1u << unit)))
            continue;
        draw->texture_bytes[unit] = nv_d3d_texture(&state->texture[unit], &st->texture[unit],
                                                   draw->texture_offset[unit]);
        if (!draw->texture_bytes[unit])
            return 0;
    }
    if ((units & 2) && !(units & 1)) {
        st->texture[0].format = GFX3D_FMT_ARGB8888;
        st->texture[0].memory = &nv_d3d_zero_texture;
    }
    if (nv_d3d_stencil_enabled(state, multitexture))
        nv_d3d_stencil(state, st);
    if (state->combiner.enabled) {
        /* the GeForce 256 family: its combiners, which fog and add the specular colour in the final stage, and
           CONFIG_A's colour writes; each bound texture's colour key */
        st->register_combine = 1;
        nv10_combiner_decode(&state->combiner, &st->register_combiner);
        st->fog = st->specular = 0;
        st->color_write_mask   = nv_d3d_write_mask(st->color_format, state->control);
        for (unsigned unit = 0; unit < 2; unit++)
            if ((units & (1u << unit)) && (state->texture[unit].format & 4))
                nv_texture_key(&st->texture[unit], state->key);
        st->color_write_mask &= ~kept;
        return 1;
    }
    if (multitexture) {
        st->register_combine = 1;
        nv4_combiner_decode(state->combine_alpha, state->combine_color, state->combine_constant,
                            &st->register_combiner);
        st->color_write_mask = nv_d3d_write_mask(st->color_format, state->control);
    } else if (units & 1) {
        /* 48h's: MODULATEALPHA, the texel times the vertex, as NV3 draws it; its CONFIG leaves BLEND's map
           (EmuD3D0Config) */
        const unsigned function = state->d3d0 ? 4 : state->blend & 15;
        if (!function || function > 8)
            return 0;
        /* DECALMASK, MODULATEMASK and ADD keep the vertex alpha with colours no gfx3d texture function pairs it
           with: the class 55h combiner computes their colours, the mask modes as NV10 translates them, a MAP 5 mux
           on the texel alpha's mask bit between the diffuse colour and the texel (or the texel times the diffuse
           colour); ADD the texel plus the diffuse colour */
        static const uint32_t combined[9] = { [5] = 0xa514050c, [6] = 0xac14050c, [8] = 0x250c0514 };
        if (combined[function]) {
            static const uint32_t alpha[2] = { 0x2404050c, 0x24040510 };
            const uint32_t        color[2] = { combined[function], 0x24040510 };
            st->register_combine           = 1;
            nv4_combiner_decode(alpha, color, 0, &st->register_combiner);
        } else
            st->texture_function = functions[function - 1];
        if (state->texture[0].format & 4)
            nv_texture_key(&st->texture[0], state->key);
    }
    /* 48h's source mode, CONFIG bits 11:10, which the TNT keeps in MISC32_3 alone (EmuD3D0Config): NV3's source
       colour stage, as nv3_d3d_translate draws it; NV10's combiners invert the same (MthdEmuEmuD3D0Config) */
    if (state->d3d0)
        st->color_op = (gfx3d_color_op_t) ((state->combine_constant >> 10) & 3);
    /* BLEND MASK_BIT (5:4; rnndb nv4_3d.xml) 1, LSB: the mux tests the lowest alpha bit; NV10 copies bit 5 into its
       mux select (envytools pgraph_class_emu_d3d56) */
    st->register_combiner.mux_lsb = !(state->blend & 0x20);
    st->color_write_mask &= ~kept;
    return 1;
}

/* A screen coordinate as signed 12.4 fixed point, held to 16 bits: truncated toward zero, below 1/16 zero, held to
   -2048..2047.9375. NV3's TLV (envytools nvhw/pgraph_d3d_nv3.c) and the TNT's TLVERTEX SX and SY
   (doc/hardware/nvidia-nv15-celsius.md, "Legacy arithmetic on NV15"). */
static uint32_t
nv_d3d_xy_fixed(uint32_t value)
{
    const int exponent = (int) ((value >> 23) & 0xff);
    const int sign     = value >> 31;
    uint32_t  fixed    = (value & 0x7fffff) | (1u << 23);

    if (exponent > 0x7f + 10)
        fixed = 0x7fff + (sign ? 1 : 0);
    else if (exponent < 0x7f - 4)
        fixed = 0;
    else {
        fixed >>= 0x7f + 10 - exponent + 24 - 15;
        if (sign)
            fixed = (uint32_t) - (int32_t) fixed;
    }
    return fixed & 0xffff;
}

static float
nv_d3d_float(uint32_t word)
{
    float value;
    memcpy(&value, &word, sizeof(value));
    return value;
}

/* A vertex at `x`, `y` from its other words in 55h's order (words 0 and 1, X and Y, are not read): z and 1/w as
   floats, the diffuse color as A8R8G8B8, the specular color with the fog in its alpha, and the coordinates of
   texture 0, then in class 55h (`multitexture`) of texture 1. */
static gfx3d_vertex_t
nv_d3d_vertex(const uint32_t words[10], int multitexture, float x, float y)
{
    gfx3d_vertex_t vertex;
    float          values[10];
    memset(&vertex, 0, sizeof(vertex));
    memcpy(values, words, sizeof(values));
    vertex.x           = x;
    vertex.y           = y;
    vertex.attr.z      = values[2];
    vertex.attr.r      = (words[4] >> 16) & 255;
    vertex.attr.g      = (words[4] >> 8) & 255;
    vertex.attr.b      = words[4] & 255;
    vertex.attr.a      = words[4] >> 24;
    vertex.attr.sr     = (words[5] >> 16) & 255;
    vertex.attr.sg     = (words[5] >> 8) & 255;
    vertex.attr.sb     = words[5] & 255;
    vertex.attr.fog    = (words[5] >> 24) / 255.0f;
    vertex.attr.tex[0] = (gfx3d_coord_t) { values[6], values[7], values[3] };
    vertex.attr.tex[1] = (gfx3d_coord_t) { multitexture ? values[8] : 0.0f, multitexture ? values[9] : 0.0f, values[3] };
    vertex.attr.w      = values[3]; /* the W buffer's depth */
    return vertex;
}

/* Vertex `index` of a TNT draw, as a vertex's last word stored it (nv4_d3d_store): X and Y as 12.4 fixed point and
   the diffuse colour in XY vertex `index`, the specular colour and Z in XY vertex 16 + `index` (55h's 8 + `index`),
   RHW, U and V in the vertex RAM's `index`, and 55h's second U and V at 8 + `index`. RHW and the coordinates lack
   their low 6 bits (doc/hardware/nvidia-nv15-celsius.md, "Legacy fields"); NV10's translation keeps the floats. */
static gfx3d_vertex_t
nv4_d3d_vertex(nv_t *d, unsigned index, int multitexture)
{
    const nv4_d3d_registers_t *regs      = &d->graph.d3d.regs;
    const unsigned             second    = 8 + (index & 7);
    const uint32_t            *xy        = (const uint32_t *) nv_xy_vertex(d, index);
    const uint32_t            *zs        = (const uint32_t *) nv_xy_vertex(d, multitexture ? second : 16 + index);
    const uint32_t             words[10] = { 0, 0, zs[1], regs->vtx_m[index], (xy[0] & 0xffff0000u) | xy[1] >> 16,
                                             zs[0], regs->vtx_u[index], regs->vtx_v[index], regs->vtx_u[second],
                                             regs->vtx_v[second] };
    return nv_d3d_vertex(words, multitexture, (int16_t) xy[0] / 16.0f, (int16_t) xy[1] / 16.0f);
}

/* The GeForce 256 family has no Direct3D registers of its own: PGRAPH runs the legacy classes on Celsius. Their
   state methods write the Celsius registers as bundle commands, their vertex words the current vertex (PIPE 4400h),
   and a vertex's last word stores it in a slot of the ring of transformed vertices (PIPE 0800h), as envytools'
   pgraph_class_emu_d3d56.cc has it. NVIDIA's resource managers save and load the registers and PIPE with a channel
   (6.50 moves PIPE 0800h and 4400h for a channel with 94h or 95h objects). A draw reads the state back from the
   Celsius registers in the legacy classes' terms (nv10_d3d_view), its colour from the register combiners
   (nv10_d3d_combiner), and its vertices from the ring. */

/* Bundle command `command`'s register, 400E00h + 4 x command (envytools' pgraph_celsius_icmd). */
enum {
    NV10_D3D_TEX_OFFSET    = 0x00,
    NV10_D3D_TEX_FORMAT    = 0x04,
    NV10_D3D_TEX_CONTROL_A = 0x06,
    NV10_D3D_TEX_FILTER    = 0x0e,
    NV10_D3D_RC_IN_ALPHA   = 0x10,
    NV10_D3D_RC_IN_COLOR   = 0x12,
    NV10_D3D_RC_FACTOR     = 0x14,
    NV10_D3D_RC_OUT_ALPHA  = 0x16,
    NV10_D3D_RC_OUT_COLOR  = 0x18,
    NV10_D3D_RC_FINAL      = 0x1a,
    NV10_D3D_CONFIG_A      = 0x1c,
    NV10_D3D_STENCIL_A     = 0x1d,
    NV10_D3D_STENCIL_B     = 0x1e,
    NV10_D3D_CONFIG_B      = 0x1f,
    NV10_D3D_BLEND         = 0x20,
    NV10_D3D_RASTER        = 0x22,
    NV10_D3D_FOG_COLOR     = 0x23,
    NV10_D3D_COLOR_KEY     = 0x28
};

/* XF mode A, XF mode B and CONFIG_C, the words the legacy methods change bits of. */
#define NV10_D3D_XF_A     NV10_PGRAPH_XF_MODE_A
#define NV10_D3D_XF_B     (NV10_PGRAPH_XF_MODE_A + 4)
#define NV10_D3D_CONFIG_C (NV10_PGRAPH_XF_MODE_A + 8)

static uint32_t
nv10_d3d_get(nv_t *d, unsigned command)
{
    return nv10_celsius_register_read(d, NV10_PGRAPH_TEX_OFFSET + 4 * command, 0);
}

/* Bundle command `command`: `value` into its register, and the command times 4 and the word PGRAPH passes on,
   `passed`, into PIPE's staging words 4470h and 4474h, which hold the last command sent (envytools'
   pgraph_celsius_raw_icmd, celsius_pipe_junk). */
static void
nv10_d3d_send(nv_t *d, unsigned command, uint32_t value, uint32_t passed)
{
    uint32_t *staging = d->graph.celsius.current.xf_staging;
    nv10_celsius_register_write(d, NV10_PGRAPH_TEX_OFFSET + 4 * command, value);
    staging[0] = command << 2;
    staging[1] = passed;
}

static void
nv10_d3d_set(nv_t *d, unsigned command, uint32_t value)
{
    nv10_d3d_send(d, command, value, value);
}

/* The XF mode words A and B into staging words 4478h and 447Ch, as TEXTURE_FORMAT, BLEND, CONTROL and 48h's CONFIG
   end (envytools' pgraph_class_emu_d3d56.cc). */
static void
nv10_d3d_stage_xf(nv_t *d)
{
    uint32_t *staging = d->graph.celsius.current.xf_staging;
    staging[2]        = nv10_celsius_register_read(d, NV10_D3D_XF_A, 0);
    staging[3]        = nv10_celsius_register_read(d, NV10_D3D_XF_B, 0);
}

/* The bits `mask` of the register at `addr` set to those of `bits`. */
static void
nv10_d3d_insert(nv_t *d, uint32_t addr, uint32_t mask, uint32_t bits)
{
    const uint32_t value = nv10_celsius_register_read(d, addr, 0);
    nv10_celsius_register_write(d, addr, (value & ~mask) | (bits & mask));
}

/* A colour's red and blue bytes swapped: the legacy classes' B, G, R, A from bit 0 and Celsius' R, G, B, A. */
static uint32_t
nv10_d3d_swap(uint32_t color)
{
    return (color & 0xff00ff00u) | (color & 0xff) << 16 | ((color >> 16) & 0xff);
}

/* The 54h texture functions' stage 0 RC_IN_ALPHA and RC_IN_RGB (envytools' MthdEmuD3D56Blend); COPY (7) writes
   DECAL's. */
static const uint32_t nv10_d3d5_functions[9][2] = {
    [1] = { 0x18200000, 0x08200000 },
    [2] = { 0x18200000, 0x08040000 },
    [3] = { 0x14200000, 0x08180438 },
    [4] = { 0x18140000, 0x08040000 },
    [5] = { 0x14201420, 0x04200820 },
    [6] = { 0x14201420, 0x04200408 },
    [7] = { 0x18200000, 0x08200000 },
    [8] = { 0x14200000, 0x08200420 }
};

/* Bundle command `command`'s word `value` as PGRAPH passes it on for 55h and 95h, by CONFIG_C (envytools'
   pgraph_celsius_icmd): stage 1's inputs from spare 0 inverted where stage 0 complements (bits 20 + c) and stage 1
   does not pass it on (bits 18 + c); RC_FINAL1 bit 13 for the alpha and bit 5 for the colour where the last stage
   that runs complements. The registers keep the words as sent. TEX_CONTROL_A(1), which the chip passes on disabled
   where no stage reads texture 1 (CONFIG_C bits 19:16 all set), is left as sent: no combiner input then reads it,
   and it is never a method's last command. */
static uint32_t
nv10_d3d6_passed(uint32_t config_c, unsigned command, uint32_t value)
{
    if (command == NV10_D3D_RC_IN_ALPHA + 1 || command == NV10_D3D_RC_IN_COLOR + 1) {
        const unsigned color = command == NV10_D3D_RC_IN_COLOR + 1;
        if (((config_c >> (20 + color)) & 1) && !((config_c >> (18 + color)) & 1))
            for (unsigned arg = 0; arg < 4; arg++)
                if (((value >> (8 * arg)) & 15) == 0xc)
                    value ^= 1u << (8 * arg + 5);
    } else if (command == NV10_D3D_RC_FINAL + 1) {
        if (((config_c >> 23) & 1) || ((config_c >> 19) & (config_c >> 21) & 1))
            value |= 0x20;
        if (((config_c >> 22) & 1) || ((config_c >> 18) & (config_c >> 20) & 1))
            value |= 0x2000;
    }
    return value;
}

/* The combiners as PGRAPH passed the legacy classes' words on: 55h's and 95h's as nv10_d3d6_passed changes them.
   Combiners no method or load set, all 0, leave the colour to the texture function, as Celsius' own draws do
   (nv10_celsius_translate). */
static void
nv10_d3d_combiner(nv_t *d, int multitexture, nv10_combiner_t *combiner)
{
    const uint32_t config_c = nv10_celsius_register_read(d, NV10_D3D_CONFIG_C, 0);
    *combiner               = d->graph.celsius.current.raster.combiner;
    if (!multitexture || !combiner->enabled)
        return;
    combiner->input_alpha[1] = nv10_d3d6_passed(config_c, NV10_D3D_RC_IN_ALPHA + 1, combiner->input_alpha[1]);
    combiner->input_color[1] = nv10_d3d6_passed(config_c, NV10_D3D_RC_IN_COLOR + 1, combiner->input_color[1]);
    combiner->final[1]       = nv10_d3d6_passed(config_c, NV10_D3D_RC_FINAL + 1, combiner->final[1]);
}

/* The legacy classes' state as the Celsius registers hold it, in their terms (nv4_triangle_state_t), for
   nv_d3d_translate, with the combiners that make its colour (nv10_d3d_combiner); 55h's or 95h's with `multitexture`.
   A texture whose TEX_CONTROL_A bit 30 is clear has no FORMAT, so no DMA object. BLEND's mask bit comes from
   RC_OUT_RGB(1) bit 27, its shading and perspective from CONFIG_B; CONTROL's cull and FLOAT Z from RASTER and its
   origin from XF mode A bit 29. */
static void
nv10_d3d_view(nv_t *d, int multitexture, nv4_triangle_state_t *state)
{
    const uint32_t config_a = nv10_d3d_get(d, NV10_D3D_CONFIG_A), config_b = nv10_d3d_get(d, NV10_D3D_CONFIG_B);
    const uint32_t raster = nv10_d3d_get(d, NV10_D3D_RASTER), blend = nv10_d3d_get(d, NV10_D3D_BLEND);
    const uint32_t stencil = nv10_d3d_get(d, NV10_D3D_STENCIL_A);
    const unsigned cull    = !(raster & (1u << 28)) ? 1 : ((raster >> 21) & 3) == 1 ? 2
                                                                                    : 3;
    memset(state, 0, sizeof(*state));
    for (unsigned unit = 0; unit < 2; unit++) {
        nv4_texture_state_t *texture = &state->texture[unit];
        const uint32_t       format  = nv10_d3d_get(d, NV10_D3D_TEX_FORMAT + unit);
        const uint32_t       filter  = nv10_d3d_get(d, NV10_D3D_TEX_FILTER + unit);
        const uint32_t       control = nv10_d3d_get(d, NV10_D3D_TEX_CONTROL_A + unit);
        const unsigned       code    = (format >> 7) & 31;
        texture->offset              = nv10_d3d_get(d, NV10_D3D_TEX_OFFSET + unit);
        if (control & 0x40000000)
            texture->format = ((format & 2) ? 2 : 1) | (control & 1) << 2 | (format & 0x50) << 1 | (code > 15 ? 15 : code) << 8 | (format & 0xfffff000u);
        texture->filter = (filter & 0x77000000u) | ((filter >> 5) & 0xff) << 16;
    }
    nv10_d3d_combiner(d, multitexture, &state->combiner);
    state->key               = nv10_d3d_get(d, NV10_D3D_COLOR_KEY);
    state->fog               = nv10_d3d_get(d, NV10_D3D_FOG_COLOR);
    state->blend             = ((nv10_d3d_get(d, NV10_D3D_RC_OUT_COLOR + 1) & (1u << 27)) ? 0x20 : 0x10) | ((config_b & 0x80) ? 0x80 : 0x40) | (config_b & 0x40) << 2 | (blend & 8) << 17 | (((blend >> 4) + 1) & 15) << 24 | (((blend >> 8) + 1) & 15) << 28;
    state->control           = (config_a & 0x3fc050ffu) | (((config_a >> 8) + 1) & 15) << 8 | (nv10_celsius_register_read(d, NV10_D3D_XF_A, 0) & (1u << 29) ? 0 : 1u << 13) | (((config_a >> 16) + 1) & 15) << 16 | cull << 20 | ((raster & (1u << 29)) ? 2u : 1u) << 30;
    state->stencil_func      = (stencil & 0xffffff01u) | (((stencil >> 4) + 1) & 15) << 4;
    state->stencil_operation = nv10_d3d_get(d, NV10_D3D_STENCIL_B) & 0xfff;
}

/* Vertex `index` of a GeForce 256 draw, from its ring slot (nv10_d3d_store) in nv_d3d_vertex's words. */
static gfx3d_vertex_t
nv10_d3d_vertex(const uint32_t slot[16], int multitexture)
{
    const unsigned fog       = (unsigned) lrintf(nv_d3d_float(slot[9]) * 255.0f) & 255;
    const uint32_t words[10] = { 0, 0, slot[14], slot[15], nv10_d3d_swap(slot[10]),
                                 nv10_d3d_swap(slot[11] >> 8) | fog << 24, slot[4], slot[5], slot[0], slot[1] };
    return nv_d3d_vertex(words, multitexture, nv_d3d_float(slot[12]), nv_d3d_float(slot[13]));
}

/* What a draw takes: the state, and where its vertices are, the TNT family's vertex RAM or, with `ring`, the GeForce
   256 family's ring of vertices. */
typedef struct {
    nv4_triangle_state_t state;
    const uint32_t (*ring)[16];
} nv_d3d_source_t;

/* Vertex `index` of a draw. */
static gfx3d_vertex_t
nv_d3d_fetch(nv_t *d, const nv_d3d_source_t *source, unsigned index, int multitexture)
{
    if (!source->ring)
        return nv4_d3d_vertex(d, index, multitexture);
    return nv10_d3d_vertex(source->ring[index], multitexture);
}

/* The TNT family's state as its methods gave it, from PGRAPH's registers and the 3D engine's copies: MISC32_0 and _1
   the textures' offsets, MISC32_2 54h's colour key, MISC32_3 55h's combine factor, MISC24_0 the fog colour, and CONFIG
   with DVD_FORMAT bit 0 back in bit 13 (envytools' pgraph_class_d3d56.cc). */
static void
nv4_d3d_view(nv_t *d, nv4_triangle_state_t *state)
{
    const nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    memset(state, 0, sizeof(*state));
    for (unsigned unit = 0; unit < 2; unit++) {
        state->texture[unit].offset = regs->copy[NV4_D3D_MISC32_0 + unit];
        state->texture[unit].format = regs->tex_format[unit];
        state->texture[unit].filter = regs->tex_filter[unit];
        state->combine_alpha[unit]  = regs->rc_alpha[unit];
        state->combine_color[unit]  = regs->rc_color[unit];
    }
    state->key               = regs->copy[NV4_D3D_MISC32_2];
    state->combine_constant  = regs->copy[NV4_D3D_MISC32_3];
    state->fog               = regs->copy[NV4_D3D_MISC24_0];
    state->blend             = regs->blend;
    state->control           = regs->config | (regs->copy[NV4_D3D_DVD_FORMAT] & 1) << 13;
    state->stencil_func      = regs->stencil_func;
    state->stencil_operation = regs->stencil_op;
}

/* What a draw of 55h (`multitexture`) or another legacy class, the object at `subchannel`'s, takes, from PGRAPH's
   registers. */
static void
nv_d3d_source(nv_t *d, unsigned subchannel, int multitexture, nv_d3d_source_t *source)
{
    if (d->chip->celsius) {
        nv10_d3d_view(d, multitexture, &source->state);
        source->ring = (const uint32_t(*)[16]) d->graph.celsius.current.ring;
        return;
    }
    source->ring = NULL;
    nv4_d3d_view(d, &source->state);
    source->state.d3d0 = (nv_pgraph_object(d, subchannel)[0] & 0xff) == 0x48;
}

/* The gfx3d state of a draw of `state` to `target`: translated again when the state or what it was translated for
   changed, whatever changed it (a method, or a resource manager loading a channel's registers), and pointed at the
   target's surfaces and texels. Returns 1, or 0 when it draws nothing there (nv_d3d_translate's, or a texture past
   its DMA object or the memory). */
static int
nv_d3d_state(nv_t *d, const nv4_triangle_state_t *state, const nv4_triangle_target_t *target,
             const gfx3d_state_t **out)
{
    nv_d3d_draw_t *draw  = &d->graph.d3d.draw;
    const unsigned units = (target->texture_bytes[0] ? 1 : 0) | (target->texture_bytes[1] ? 2 : 0);
    if (!draw->translated || memcmp(&draw->source, state, sizeof(*state)) || draw->color_format != target->color_format || draw->units != units || draw->multitexture != target->multitexture) {
        draw->drawable     = nv_d3d_translate(state, target->color_format, units, target->multitexture, draw);
        draw->source       = *state;
        draw->color_format = target->color_format;
        draw->units        = units;
        draw->multitexture = target->multitexture;
        draw->translated   = 1;
    }
    if (!draw->drawable)
        return 0;
    gfx3d_state_t *st = &draw->state;
    nv_target_buffers(target, st);
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        if (draw->texture_bytes[unit] > target->texture_bytes[unit])
            return 0;
        gfx3d_texture_t *texture = &st->texture[unit];
        const int        dma     = target->texture_dma[unit] != 0;
        for (unsigned level = 0; level < texture->levels; level++)
            texture->level_offset[level] = (dma ? 0 : target->texture_offset[unit]) + draw->texture_offset[unit][level];
        texture->memory    = NULL;
        texture->memory_id = 0;
        if (dma) {
            /* a texture outside VRAM's linear map, through its DMA object */
            texture->memory = nv_dma_texture(d, unit, target->texture_dma[unit], target->texture_offset[unit],
                                             draw->texture_bytes[unit], &texture->memory_id);
            if (!texture->memory)
                return 0;
        }
    }
    *out = st;
    return 1;
}

/* Cylindrical wrap of a triangle's texture coordinates (nv_texture_cylindrical): FORMAT bit 27 for U and 31 for V,
   which NV10 keeps only with that axis's address mode wrap (1). */
static void
nv_d3d_cylindrical(const nv4_triangle_state_t *state, const nv4_triangle_target_t *target, gfx3d_vertex_t vertices[3])
{
    gfx3d_attr_t *const attr[3] = { &vertices[0].attr, &vertices[1].attr, &vertices[2].attr };
    for (unsigned unit = 0; unit < 2; unit++) {
        const uint32_t format = state->texture[unit].format;
        unsigned       axes   = 0;
        if (!target->texture_bytes[unit])
            continue;
        for (unsigned axis = 0; axis < 2; axis++) {
            const unsigned shift = axis ? 28 : 24;
            if ((format & (8u << shift)) && ((format >> shift) & 7) == 1)
                axes |= 1u << axis;
        }
        nv_texture_cylindrical(attr, 3, unit, axes);
    }
}

/* Draws the two triangles of a draw method's word, each three 4-bit vertex indices from bit 0 and from bit 12, those
   the cull mode lets through; a triangle that repeats an index is none, and so is one of 55h that names a vertex past
   its eight (envytools leaves the draw methods untested). */
static void
nv_d3d_triangles(nv_t *d, const nv_d3d_source_t *source, const nv4_triangle_target_t *target, uint32_t indices)
{
    const nv4_triangle_state_t *state = &source->state;
    const gfx3d_state_t        *st    = NULL;
    if (!nv_d3d_state(d, state, target, &st))
        return;
    const float    pixel_center = (state->control & 0x2000) ? 0.5f : 0.0f;
    const unsigned cull         = (state->control >> 20) & 3;
    const int      multi        = target->multitexture;
    if (!cull)
        return;
    for (unsigned shift = 0; shift < 24; shift += 12) {
        const unsigned i0 = (indices >> shift) & 15;
        const unsigned i1 = (indices >> (shift + 4)) & 15;
        const unsigned i2 = (indices >> (shift + 8)) & 15;
        if (i0 == i1 || i1 == i2 || i2 == i0)
            continue;
        if (multi && (i0 >= 8 || i1 >= 8 || i2 >= 8))
            continue;
        gfx3d_vertex_t vertices[3] = { nv_d3d_fetch(d, source, i0, multi), nv_d3d_fetch(d, source, i1, multi),
                                       nv_d3d_fetch(d, source, i2, multi) };
        nv_d3d_cylindrical(state, target, vertices);
        const float area = (vertices[1].x - vertices[0].x) * (vertices[2].y - vertices[0].y) - (vertices[1].y - vertices[0].y) * (vertices[2].x - vertices[0].x);
        if (!isfinite(area) || (cull == 2 && area > 0.0f) || (cull == 3 && area < 0.0f))
            continue;
        nv_gfx3d_charge_draw(d, st, nv_gfx3d_draw(d, st, vertices, pixel_center));
    }
}

/* The DMA object a texture's FORMAT names, 1 for A and 2 for B, or 0 for none. The TNT family keeps only bit 1, B
   when set (envytools' MthdD3D56TexFormat: bit 0 is not stored), and a FORMAT no method set, 0, names none; the
   GeForce 256 family's view names none for a texture TEX_CONTROL_A does not enable. */
static unsigned
nv_d3d_binding(uint32_t format)
{
    return !format ? 0 : (format & 2) ? 2
                                      : 1;
}

/* Draws the triangles of a draw method's word into the 3D surfaces of `type` (nv_target_surfaces). A draw whose
   surfaces or texture DMA objects are not set up draws nothing, as the 2D classes' draws without their state do. */
static void
nv_d3d_draw(nv_t *d, unsigned subchannel, int multitexture, unsigned type, uint32_t indices)
{
    nv_d3d_source_t source;
    nv_d3d_source(d, subchannel, multitexture, &source);
    const nv4_triangle_state_t *state       = &source.state;
    const unsigned              format      = (nv_surface_formats(d) >> 8) & 15;
    const unsigned              pixel_bytes = nv_target_pixel_bytes(format);
    /* the zeta for a Z test or write, or a stencil test */
    const unsigned        depth_bytes = (state->control & 0x01004000) || nv_d3d_stencil_enabled(state, multitexture) ? nv_target_zeta_bytes(format) : 0;
    nv4_triangle_target_t target;
    int32_t               clip[4];
    nv_ctx_clip_3d(d, clip);
    if (!nv_target_surfaces(d, type, pixel_bytes, depth_bytes, clip, &target))
        return;

    target.multitexture = multitexture;
    target.dma_textures = 1;
    for (unsigned unit = 0; unit < (target.multitexture ? 2u : 1u); unit++) {
        const nv4_texture_state_t *texture = &state->texture[unit];
        const unsigned             binding = nv_d3d_binding(texture->format);
        if (!binding)
            continue;
        if (!nv_target_texture(d, subchannel, unit, binding, texture->offset, &target))
            return;
    }
    nv_gfx3d_note_target(d, &target);
    nv_d3d_triangles(d, &source, &target, indices);
}

/* A draw method of 54h or 55h: its triangles into the surfaces of 53h's SURFACE_TYPE. One without a 3D surface bound
   (word A bit 25) is taken and draws nothing. */
static int
nv4_graph_draw_triangles(nv_t *d, unsigned subchannel, int multitexture, uint32_t indices)
{
    if (nv_pgraph_object(d, subchannel)[0] & 0x02000000)
        nv_d3d_draw(d, subchannel, multitexture, nv_surface_type(d) & 3, indices);
    return 1;
}

/* Word `word` of vertex `vertex`, of 55h's ten-word vertices with `multi` (envytools' MthdD3D56Tlv*, MthdD3D56TlvUv):
   each sets its VALID2 bit (X 5, Y 4, Z 3, RHW 2, COLOR 1, SPECULAR 0, U 6, V 7, 55h's U1 8), and each but the last
   clears the vertex's VALID bit. The last word (54h's V, 55h's V1) completes the vertex when VALID2 holds bits 6:0
   (8:0 on 55h): VALID gets the vertex's bit and its index in bits 19:16, and VALID2 loses those bits. An incomplete
   vertex whose predecessor (VALID bits 19:16) is not valid either raises METHOD_CNT; one without a 3D colour format
   (SURFACE_FORMAT bits 11:8) FORMAT_EXCEPTION under DEBUG_3 bit 22. The vertex is taken either way. */
static void
nv_d3d_vertex_word(nv_t *d, unsigned vertex, unsigned word, int multi)
{
    static const int8_t bits[10] = { 5, 4, 3, 2, 1, 0, 6, 7, 8, -1 };
    const uint32_t      mask     = multi ? 0x1ff : 0x7f;
    if (bits[word] >= 0)
        nv_pgraph_set_valid2(d, 0, 1u << bits[word]);
    if (word != (multi ? 9u : 7u)) {
        nv_pgraph_set_vertex_valid(d, 1u << vertex, 0);
        return;
    }
    const uint32_t valid = nv_pgraph_vertex_valid(d);
    if ((nv_pgraph_valid2(d) & mask) == mask) {
        nv_pgraph_set_vertex_valid(d, 0xf0000u, 1u << vertex | vertex << 16);
        nv_pgraph_set_valid2(d, mask, 0);
    } else if (!((valid >> ((valid >> 16) & 0xf)) & 1))
        nv_pgraph_error(d, NV4_PGRAPH_METHOD_CNT);
    if ((d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_FORMAT_CHECK) && !(nv_surface_formats(d) & 0xf00))
        nv_pgraph_error(d, NV4_PGRAPH_FORMAT_EXCEPTION);
}

/* The TNT family's state methods into PGRAPH's registers, each setting its VALID2 bit (envytools'
   pgraph_class_d3d56.cc). */

/* An MMIO write of a register the 3D engine keeps a copy of, as a resource manager's load: the copy takes it too. */
void
nv4_d3d_load_copy(nv_t *d, nv4_d3d_copy_t word, uint32_t value)
{
    if (!d->chip->celsius)
        d->graph.d3d.regs.copy[word] = value;
}

/* A 3D method's word into MISC32 `index` or, with `misc24`, MISC24_0, and the 3D engine's copy. */
static void
nv4_d3d_set_misc(nv_t *d, int misc24, unsigned index, uint32_t data)
{
    if (misc24) {
        nv_xy_set_misc24(d, 0, data);
        d->graph.d3d.regs.copy[NV4_D3D_MISC24_0] = nv_xy_misc24(d, 0);
    } else {
        nv_xy_set_misc32(d, index, data);
        d->graph.d3d.regs.copy[NV4_D3D_MISC32_0 + index] = data;
    }
}

/* TEXTURE_OFFSET into the offsets of the textures `units` has a bit for: MISC32_0 (VALID2 bit 14) and MISC32_1
   (bit 22). */
static void
nv4_d3d_offset(nv_t *d, unsigned units, uint32_t data)
{
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        nv4_d3d_set_misc(d, 0, unit, data);
        nv_pgraph_set_valid2(d, 0, unit ? 1u << 22 : 1u << 14);
    }
}

/* TEXTURE_FORMAT into the FORMAT of the textures `units` has a bit for (VALID2 bits 15 and 21), less bits 0, 3, 4, 6
   and 11; 54h's Y8 (colour format 1) as 0. */
static void
nv4_d3d_format(nv_t *d, unsigned units, uint32_t data, int d3d5)
{
    uint32_t value = data & 0xfffff7a6u;
    if (d3d5 && ((data >> 8) & 7) == 1)
        value &= ~0x700u;
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        d->graph.d3d.regs.tex_format[unit] = value;
        nv_pgraph_set_valid2(d, 0, unit ? 1u << 21 : 1u << 15);
    }
}

/* TEXTURE_FILTER into the FILTER of the textures `units` has a bit for (VALID2 bits 16 and 23), less bits 0, 8:5, 13
   and 14. 54h sets both, the second with a mipmapped minify filter's (5, 6) LOD bias 8 more, but for 78h-7Fh and
   unless bit 15 is set. */
static void
nv4_d3d_filter(nv_t *d, unsigned units, uint32_t data, int d3d5)
{
    const unsigned minify = (data >> 24) & 7;
    uint32_t       value  = data & 0xffff9e1eu;
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        if (unit && d3d5 && (minify == 5 || minify == 6) && !(data & 0x8000)) {
            const unsigned bias = (value >> 16) & 0xff;
            value               = (value & ~0xff0000u) | ((bias < 0x78 || bias >= 0x80 ? bias + 8 : bias) & 0xff) << 16;
        }
        d->graph.d3d.regs.tex_filter[unit] = value;
        nv_pgraph_set_valid2(d, 0, unit ? 1u << 23 : 1u << 16);
    }
}

/* BLEND (VALID2 bit 20), less bits 11:9, 15:13, 19:17 and 23:21; 55h's texture map blend, bits 3:0, as 0. */
static void
nv4_d3d_blend(nv_t *d, uint32_t data, int d3d5)
{
    d->graph.d3d.regs.blend = data & (d3d5 ? 0xff1111ffu : 0xff1111f0u);
    nv_pgraph_set_valid2(d, 0, 1u << 20);
}

/* CONTROL into CONFIG (VALID2 bit 17), less bits 15 and 13: bit 13, the pixel centre, goes to DVD_FORMAT bits 7:0.
   54h sets bits 29:25 to 1Eh (all colour channels, no stencil writes), and STENCIL_FUNC and STENCIL_OP to 80h and 222h
   (VALID2 bits 18 and 19). */
static void
nv4_d3d_config(nv_t *d, uint32_t data, int d3d5)
{
    nv4_d3d_registers_t *regs      = &d->graph.d3d.regs;
    regs->config                   = data & 0xffff5fffu;
    d->graph.m2mf.dvd_format       = (d->graph.m2mf.dvd_format & 0x300) | ((data >> 13) & 1);
    regs->copy[NV4_D3D_DVD_FORMAT] = d->graph.m2mf.dvd_format;
    nv_pgraph_set_valid2(d, 0, 1u << 17);
    if (!d3d5)
        return;
    regs->config       = (regs->config & ~0x3e000000u) | 0x1eu << 25;
    regs->stencil_func = 0x80;
    regs->stencil_op   = 0x222;
    nv_pgraph_set_valid2(d, 0, 3u << 18);
}

/* COMBINE_ALPHA or COMBINE_COLOR (`color`) of `combiner` (VALID2 bit 28, 27, 26 or 25): an alpha word keeps no
   input's bits 7:5 or bit 1, its alpha select (FD1D1D1Dh), a colour word no bits 7:5 (FF1F1F1Fh). */
static void
nv4_d3d_combine(nv_t *d, unsigned combiner, int color, uint32_t data)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    if (color)
        regs->rc_color[combiner] = data & 0xff1f1f1fu;
    else
        regs->rc_alpha[combiner] = data & 0xfd1d1d1du;
    nv_pgraph_set_valid2(d, 0, 1u << (28 - combiner * 2 - color));
}

/* A word into MISC32 `index` (54h's colour key 2, VALID2 bit 12; 55h's combine factor 3, bit 24) or MISC24_0 (the fog
   colour, bit 13). */
static void
nv4_d3d_misc(nv_t *d, int misc24, unsigned index, uint32_t data, unsigned valid)
{
    nv4_d3d_set_misc(d, misc24, index, data);
    nv_pgraph_set_valid2(d, 0, 1u << valid);
}

/* Word `word`, in 55h's order, of the vertex the TLV methods fill (envytools' MthdD3D56Tlv*): X and Y as 12.4 fixed
   point into the halves of TLV_XY, RHW and the texture coordinates less their low 6 bits. */
static void
nv4_d3d_tlv(nv_t *d, unsigned word, uint32_t data)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    switch (word) {
        case 0:
            regs->tlv_xy = (regs->tlv_xy & 0xffff0000u) | nv_d3d_xy_fixed(data);
            return;
        case 1:
            regs->tlv_xy = (regs->tlv_xy & 0xffffu) | nv_d3d_xy_fixed(data) << 16;
            return;
        case 2:
            regs->tlv_z = data;
            return;
        case 3:
            regs->tlv_rhw = data & ~0x3fu;
            return;
        case 4:
            regs->tlv_color = data;
            return;
        case 5:
            regs->tlv_fog_tri_col1 = data;
            return;
        default:
            regs->tlv_uv[(word - 6) >> 1][word & 1] = data & ~0x3fu;
            return;
    }
}

/* A vertex's last word stores the vertex the TLV methods filled in vertex `index` of the vertex RAM (envytools'
   MthdD3D56TlvUv): X and Y with the diffuse colour's upper and lower halves above them in XY vertex `index`, whose
   clip codes they set, U, V and RHW in the vertex RAM's `index`, and the specular colour and Z in XY vertex
   16 + `index`, or for 55h (`multi`) in 8 + `index` with the second U and V. Under DEBUG_3 bit 5, which NVIDIA's
   drivers set, 54h's and 55h's second half goes to the vertex VALID bits 19:16 name, this one when it is whole. */
static void
nv4_d3d_store(nv_t *d, const nv_class_t *cls, unsigned index, int multi, int d3d0)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    int32_t             *xy   = nv_xy_vertex(d, index);
    xy[0]                     = (int32_t) ((regs->tlv_xy & 0xffffu) | (regs->tlv_color & 0xffff0000u));
    xy[1]                     = (int32_t) (regs->tlv_xy >> 16 | regs->tlv_color << 16);
    for (unsigned axis = 0; axis < 2; axis++)
        nv_xy_set_status(d, cls, axis, index, 0, 0, 0, nv_xy_clip_status(d, cls, axis, xy[axis]));
    regs->vtx_u[index] = regs->tlv_uv[0][0];
    regs->vtx_v[index] = regs->tlv_uv[0][1];
    regs->vtx_m[index] = regs->tlv_rhw;
    if (!d3d0 && (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_VERTEX_SLOT))
        index = (nv_pgraph_vertex_valid(d) >> 16) & 15;
    if (multi) {
        index              = 8 + (index & 7);
        regs->vtx_u[index] = regs->tlv_uv[1][0];
        regs->vtx_v[index] = regs->tlv_uv[1][1];
    } else
        index += 16;
    xy    = nv_xy_vertex(d, index);
    xy[0] = (int32_t) regs->tlv_fog_tri_col1;
    xy[1] = (int32_t) regs->tlv_z;
}

/* A TLV method of 54h or 55h (`multi`), word `word` of vertex `vertex` in 55h's order. */
static void
nv4_d3d_tlv_method(nv_t *d, const nv_class_t *cls, unsigned vertex, unsigned word, int multi, uint32_t data)
{
    nv4_d3d_tlv(d, word, data);
    nv_d3d_vertex_word(d, vertex, word, multi);
    if (word == (multi ? 9u : 7u))
        nv4_d3d_store(d, cls, vertex, multi, 0);
}

/* The GeForce 256 family's legacy state methods (envytools' MthdEmuD3D56* and MthdEmuEmuD3D0*): each sets its VALID2
   bit, and a value PGRAPH takes without a data error goes into the Celsius registers. */

/* TEXTURE_OFFSET into the textures `units` has a bit for (VALID2 bits 14 and 22). */
static void
nv10_d3d_offset(nv_t *d, unsigned units, int valid, uint32_t data)
{
    for (unsigned unit = 0; unit < 2; unit++) {
        if (!(units & (1u << unit)))
            continue;
        if (valid)
            nv10_d3d_set(d, NV10_D3D_TEX_OFFSET + unit, data);
        nv_pgraph_set_valid2(d, 0, unit ? 1u << 22 : 1u << 14);
    }
}

/* XF mode B bit 2 (texture 0) or 16 (texture 1): CONFIG_B's perspective bit with the texture's FORMAT wrapping
   neither coordinate cylindrically. */
static void
nv10_d3d_perspective(nv_t *d, unsigned unit, int on)
{
    const uint32_t format = nv10_d3d_get(d, NV10_D3D_TEX_FORMAT + unit);
    const int      set    = on && (nv10_d3d_get(d, NV10_D3D_CONFIG_B) & 0x40) && !(format & 0x88000000u);
    nv10_d3d_insert(d, NV10_D3D_XF_B, unit ? 1u << 16 : 1u << 2, set ? ~0u : 0);
}

/* TEXTURE_FORMAT of 54h (`d3d5`, both textures) or of 55h's textures `units` has a bit for (VALID2 bits 15 and 21):
   bit 1, the DMA object, kept; the colour format into bits 11:7, 54h's Y8 (1) as 0; the origins' corner bits into
   bits 4 and 6; the levels held to the larger side's; the address modes as NV10 or NV15 numbers them, cylindrical
   wrapping only with address mode 1. 54h's sets both TEX_CONTROL_A words, texture 0's enabled and both with the colour
   key bits; both set XF mode A bit 28 and B bit 2, and 54h's clears B bit 16. */
static void
nv10_d3d_format(nv_t *d, unsigned units, int d3d5, uint32_t data)
{
    const int valid = nv_pgraph_data_valid(d, nv_d3d_format_valid(data, d3d5));
    for (unsigned unit = 0; unit < 2; unit++)
        if (units & (1u << unit))
            nv_pgraph_set_valid2(d, 0, unit ? 1u << 21 : 1u << 15);
    if (!valid)
        return;
    const int      nv15   = d->chip->celsius_legacy_nv15;
    const unsigned wrap_u = (data >> 24) & 7, wrap_v = (data >> 28) & 7, code = (data >> 8) & 15;
    const unsigned sides  = MAX((data >> 16) & 15, (data >> 20) & 15);
    const unsigned levels = MIN((data >> 12) & 15, sides + 1);
    uint32_t       value  = data & 0xfffff002u;
    if (wrap_u == 2)
        value = (value & ~0x0f000000u) | 2u << 24;
    if (wrap_u != 1)
        value &= ~0x08000000u;
    if (wrap_u == 0 || wrap_u >= 4)
        value = (value & ~0x07000000u) | (uint32_t) (wrap_u == 0 ? (nv15 ? 2 : 3) : wrap_u == 4 ? 3
                                                         : wrap_u == 5                          ? (nv15 ? 1 : 0)
                                                                                                : 0)
                << 24;
    if (wrap_v != 1)
        value &= ~0x80000000u;
    if (wrap_v == 0 || wrap_v >= 4)
        value = (value & ~0x70000000u) | (uint32_t) (wrap_v == 0 ? (nv15 ? 0 : 2) : wrap_v == 4 ? 3
                                                         : wrap_v == 5                          ? 1
                                                         : wrap_v == 6                          ? (nv15 ? 2 : 0)
                                                                                                : 0)
                << 28;
    value |= (data >> 1) & 0x10;
    value |= (data >> 1) & 0x40;
    value |= (uint32_t) (d3d5 && code == 1 ? 0 : code) << 7;
    value = (value & ~0xf000u) | levels << 12;
    for (unsigned unit = 0; unit < 2; unit++)
        if (units & (1u << unit))
            nv10_d3d_set(d, NV10_D3D_TEX_FORMAT + unit, value | (nv10_d3d_get(d, NV10_D3D_TEX_FORMAT + unit) & 8));
    if (d3d5) {
        nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A, 0x4003ffc0u | ((data >> 2) & 3));
        nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A + 1, 0x0003ffc0u | ((data >> 2) & 3));
        nv10_d3d_perspective(d, 1, 0);
    } else if (units == 2)
        nv10_d3d_perspective(d, 1, 1);
    if (units & 1)
        nv10_d3d_perspective(d, 0, 1);
    nv10_d3d_insert(d, NV10_D3D_XF_A, 1u << 28, ~0u);
    nv10_d3d_stage_xf(d);
}

/* TEXTURE_FILTER of texture `unit` (VALID2 bit 16 or 23): the minify filter and bits 27 and 31 kept, the magnify
   filter linear (2) for an even value, else nearest (1), and the LOD bias into bits 12:5. 54h's is texture 0's. */
static void
nv10_d3d_filter(nv_t *d, unsigned unit, uint32_t data)
{
    if (nv_pgraph_data_valid(d, nv_d3d_filter_valid(data)))
        nv10_d3d_set(d, NV10_D3D_TEX_FILTER + unit, (data & 0x77000000u & ~0x70000000u) | ((data >> 28) & 1 ? 1u : 2u) << 28 | ((data >> 16) & 0xff) << 5);
    nv_pgraph_set_valid2(d, 0, unit ? 1u << 23 : 1u << 16);
}

/* COMBINE_ALPHA or COMBINE_COLOR (`color`) of `stage` (VALID2 bit 28 - 2 stage - color) into the stage's Celsius
   words: each input's source as a register (ZERO 0, CONSTANT 2, PRIMARY_COLOR 4, PREVIOUS texture 0 in stage 0 and
   spare 0 in stage 1, TEXTURE0 8, TEXTURE1 9, TEXTURELOD 0), its INVERSE into the mapping and an alpha word's or
   ALPHA's alpha select; the sum to spare 0, MAP 1-4 and 7 as the shift and bias, 5 the mux, and 6 as 1 with CONFIG_C's
   complement bit (20 + color + 2 stage). CONFIG_C bit 16 + color is set when stage 0 reads no TEXTURE1, bit 18 + color
   when stage 1 passes PREVIOUS on (04040510h), and with both stage 1 words passing it on RC_OUT_RGB(1) bits 29:28 say
   one stage, else two. Each enables texture 1 (TEX_CONTROL_A), stage 1's colour word texture 0 too. */
static void
nv10_d3d_combine(nv_t *d, const nv_class_t *cls, unsigned stage, int color, uint32_t data)
{
    static const uint8_t registers[8] = { 0, 0, 2, 4, 8, 8, 9, 0 };
    static const uint8_t outputs[8]   = { 3, 0, 2, 4, 1, 0, 0, 3 };
    const int            valid        = nv_pgraph_data_valid(d, nv_d3d_combine_valid(data, stage, cls->id));
    const unsigned       map          = data >> 29;
    uint32_t             input = 0, output = 0xc00;
    int                  texture1 = 0;
    nv_pgraph_set_valid2(d, 0, 1u << (28 - 2 * stage - color));
    if (!valid)
        return;
    for (unsigned arg = 0; arg < 4; arg++) {
        const unsigned source = (data >> (8 * arg + 2)) & 7;
        const unsigned reg    = source == 4 && stage ? 0xc : registers[source];
        texture1 |= source == 6;
        input |= ((data >> (8 * arg)) & 1 ? 0x20u : 0) | (((data >> (8 * arg + 1)) & 1) || !color ? 0x10u : 0) | reg;
        if (arg < 3)
            input <<= 8;
    }
    output |= (map == 5 ? 1u : 0) << 14 | (uint32_t) outputs[map] << 15;
    const unsigned shift = stage ? 18 + color : 16 + color;
    const int      hint  = stage ? (data & 0x1f1f1f1fu) == 0x04040510u : !texture1;
    nv10_d3d_insert(d, NV10_D3D_CONFIG_C, 1u << shift | 1u << (20 + color + 2 * stage),
                    (hint ? 1u << shift : 0) | (map == 6 ? 1u << (20 + color + 2 * stage) : 0));
    if (stage && color)
        nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A, 0x4003ffc0u);
    nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A + 1, 0x4003ffc0u);
    nv10_d3d_set(d, (color ? NV10_D3D_RC_IN_COLOR : NV10_D3D_RC_IN_ALPHA) + stage, input);
    const unsigned out     = (color ? NV10_D3D_RC_OUT_COLOR : NV10_D3D_RC_OUT_ALPHA) + stage;
    uint32_t       written = (nv10_d3d_get(d, out) & ~0x3ffffu) | output;
    if (stage) {
        const int one = ((nv10_celsius_register_read(d, NV10_D3D_CONFIG_C, 0) >> 18) & 3) == 3;
        if (color)
            written = (written & ~0x30000000u) | (one ? 1u : 2u) << 28;
        else
            nv10_d3d_set(d, NV10_D3D_RC_OUT_COLOR + 1,
                         (nv10_d3d_get(d, NV10_D3D_RC_OUT_COLOR + 1) & ~0x30000000u) | (one ? 1u : 2u) << 28);
    }
    nv10_d3d_set(d, out, written);
    /* RC_FINAL1 last, unchanged, as CONFIG_C now passes it on */
    const uint32_t final = nv10_d3d_get(d, NV10_D3D_RC_FINAL + 1);
    nv10_d3d_send(d, NV10_D3D_RC_FINAL + 1, final,
                  nv10_d3d6_passed(nv10_celsius_register_read(d, NV10_D3D_CONFIG_C, 0), NV10_D3D_RC_FINAL + 1, final));
}

/* A word into a register a method sets whole: 54h's COLOR_KEY (VALID2 bit 12), the fog colour (13) and 55h's
   COMBINE_FACTOR, into both constants (24). */
static void
nv10_d3d_word(nv_t *d, unsigned command, uint32_t data, unsigned valid)
{
    nv10_d3d_set(d, command, data);
    if (command == NV10_D3D_RC_FACTOR)
        nv10_d3d_set(d, command + 1, data);
    nv_pgraph_set_valid2(d, 0, 1u << valid);
}

/* BLEND of 54h (`d3d5`) or 55h (VALID2 bit 19) into the final combiner, BLEND and CONFIG_B: the final colour spare 0,
   with SPECULAR (bit 12) spare 0 + secondary, with fog (bit 16) blended with the fog colour by the fog alpha, the
   alpha spare 0's; BLEND the equation ADD, bit 20 its enable and the factors less 1; CONFIG_B bits 8:5 the fog,
   shading, perspective and specular bits, 4:0 clear. RC_OUT_RGB(1) bit 27 takes the mask bit's MSB (bit 5) and bits
   29:28 one stage for 54h, as CONFIG_C says for 55h. 54h's texture function (bits 3:0) writes stage 0's four words.
   XF mode A bit 28 and B bits 2 and 16 (55h's texture 1) as TEXTURE_FORMAT sets them. */
static void
nv10_d3d_blend(nv_t *d, int d3d5, uint32_t data)
{
    static const uint32_t outputs[9] = { 0, 0xc00, 0xc00, 0xc00, 0xc00, 0x4c00, 0x4c00, 0xc00, 0xc00 };
    const int             valid      = nv_pgraph_data_valid(d, nv_d3d_blend_valid(data, d3d5));
    nv_pgraph_set_valid2(d, 0, 1u << 19);
    if (!valid)
        return;
    const uint32_t color    = (data & 0x1000) ? 0xe : 0xc;
    const unsigned function = d3d5 ? data & 15 : 0;
    const uint32_t config_c = nv10_celsius_register_read(d, NV10_D3D_CONFIG_C, 0);
    const unsigned stages   = !d3d5 && ((config_c >> 18) & 3) != 3 ? 2 : 1;
    if (function <= 8 && nv10_d3d5_functions[function][0]) {
        nv10_d3d_set(d, NV10_D3D_RC_IN_ALPHA, nv10_d3d5_functions[function][0]);
        nv10_d3d_set(d, NV10_D3D_RC_IN_COLOR, nv10_d3d5_functions[function][1]);
        nv10_d3d_set(d, NV10_D3D_RC_OUT_ALPHA, outputs[function]);
        nv10_d3d_set(d, NV10_D3D_RC_OUT_COLOR, outputs[function]);
    }
    nv10_d3d_set(d, NV10_D3D_RC_OUT_COLOR + 1, (nv10_d3d_get(d, NV10_D3D_RC_OUT_COLOR + 1) & ~0x38000000u) | (data & 0x20) << 22 | stages << 28);
    nv10_d3d_set(d, NV10_D3D_RC_FINAL, (data & 0x10000) ? 0x13000300u | color << 16 : color);
    nv10_d3d_set(d, NV10_D3D_RC_FINAL + 1, 0x1c80);
    nv10_d3d_set(d, NV10_D3D_CONFIG_B, (nv10_d3d_get(d, NV10_D3D_CONFIG_B) & ~0x1ffu) | ((data >> 7) & 0x20) | ((data >> 2) & 0x40) | (data & 0x80) | ((data >> 8) & 0x100));
    nv10_d3d_set(d, NV10_D3D_BLEND, (nv10_d3d_get(d, NV10_D3D_BLEND) & ~0x1ffffu) | 2 | ((data >> 17) & 8) | ((((data >> 24) & 15) - 1) & 15) << 4 | ((((data >> 28) & 15) - 1) & 15) << 8);
    nv10_d3d_insert(d, NV10_D3D_XF_A, 1u << 28, ~0u);
    nv10_d3d_perspective(d, 0, 1);
    nv10_d3d_perspective(d, 1, !d3d5);
    nv10_d3d_stage_xf(d);
}

/* CONTROL of 54h (`d3d5`) or 55h (VALID2 bit 17; 54h's 18 too) into CONFIG_A bits 29:0: bits 13, 15, 21 and 20 clear,
   the compares less 1, and 54h's bits 29:25 1Eh, its STENCIL_A 70h. RASTER: bits 20:0 clear, the cull face back for
   CW (2) and front otherwise (bits 22:21), bits 27:23 8, culling for a cull mode but 1 (28) and FLOAT Z (bit 31) in
   bit 29. XF mode A bit 28 set, bit 29 for an origin at the centre (CONTROL bit 13 clear). envytools also clears XF
   mode B bits 0 and 14, which the model shares with TEX_CONTROL_A bit 30 (nvidia-nv15-celsius.md): kept here. */
static void
nv10_d3d_config(nv_t *d, int d3d5, uint32_t data)
{
    const int valid = nv_pgraph_data_valid(d, nv_d3d_control_valid(data, d3d5));
    nv_pgraph_set_valid2(d, 0, d3d5 ? 3u << 17 : 1u << 17);
    if (!valid)
        return;
    const unsigned cull  = (data >> 20) & 3;
    uint32_t       value = (data & 0x3fc050ffu) | ((((data >> 8) & 15) - 1) & 15) << 8 | ((((data >> 16) & 15) - 1) & 15) << 16;
    if (d3d5)
        value = (value & ~0x3e000000u) | 0x1eu << 25;
    nv10_d3d_set(d, NV10_D3D_CONFIG_A, (nv10_d3d_get(d, NV10_D3D_CONFIG_A) & 0xc0000000u) | value);
    if (d3d5)
        nv10_d3d_set(d, NV10_D3D_STENCIL_A, 0x70);
    nv10_d3d_set(d, NV10_D3D_RASTER, (nv10_d3d_get(d, NV10_D3D_RASTER) & 0xc0000000u) | (cull == 2 ? 1u : 2u) << 21 | 8u << 23 | (cull != 1 ? 1u << 28 : 0) | ((data >> 31) << 29));
    nv10_d3d_insert(d, NV10_D3D_XF_A, 3u << 28, 1u << 28 | ((data & 0x2000) ? 0 : 1u << 29));
    nv10_d3d_stage_xf(d);
}

/* 55h's CONTROL1 (VALID2 bit 18) into STENCIL_A, the compare less 1, and CONTROL2 (bit 20) into STENCIL_B. */
static void
nv10_d3d_stencil(nv_t *d, int operations, uint32_t data)
{
    const int valid = nv_pgraph_data_valid(d, operations ? nv_d3d_stencil_op_valid(data) : nv_d3d_stencil_func_valid(data));
    nv_pgraph_set_valid2(d, 0, operations ? 1u << 20 : 1u << 18);
    if (!valid)
        return;
    if (operations)
        nv10_d3d_set(d, NV10_D3D_STENCIL_B, data & 0xfff);
    else
        nv10_d3d_set(d, NV10_D3D_STENCIL_A, (data & 0xffffff01u) | ((((data >> 4) & 15) - 1) & 15) << 4);
}

/* The current vertex (PIPE 4400h) as word `word` of a vertex in 55h's order sets it (envytools' MthdEmuD3D56Tlv*):
   X also Z 0 and W 1 (NV15 Y 0 too), Y also Z 0 and W 1; the colours byte by byte, the specular alpha the fog as
   PGRAPH converts a byte (pgraph_idx_ubyte_to_float); U or V also R 0 and Q 1 (on NV15 U V 0 too). */
static void
nv10_d3d_tlv(nv_t *d, unsigned word, uint32_t data)
{
    static const uint32_t  one    = 0x3f800000u;
    nv10_celsius_vertex_t *vertex = &d->graph.celsius.current.vertex;
    const int              nv15   = d->chip->celsius_legacy_nv15;
    switch (word) {
        case 0:
        case 1:
            vertex->position[word] = data;
            if (!word && nv15)
                vertex->position[1] = 0;
            vertex->position[2] = 0;
            vertex->position[3] = one;
            return;
        case 2:
        case 3:
            vertex->position[word] = data;
            return;
        case 4:
            vertex->color = nv10_d3d_swap(data);
            return;
        case 5:
            {
                uint32_t fog = (data >> 24) * 0x010101u, exponent = 0x7e;
                vertex->secondary = nv10_d3d_swap(data);
                if (!(data >> 24) || (data >> 24) == 0xff) {
                    vertex->fog = (data >> 24) ? one : 0;
                    return;
                }
                while (!(fog & 0x800000u)) {
                    fog <<= 1;
                    exponent--;
                }
                vertex->fog = (fog & 0x7fffffu) | exponent << 23;
                return;
            }
        default:
            {
                uint32_t *texture = vertex->texture[(word - 6) >> 1];
                if (nv15)
                    texture[1] = 0;
                texture[2]        = 0;
                texture[3]        = one;
                texture[word & 1] = data;
                return;
            }
    }
}

/* The current vertex into ring slot `slot` (PIPE 0800h + 40h slot), as a transformed vertex is held there: words 0,
   1 and 3 texture 1's S, T and Q, 4, 5 and 7 texture 0's, 9 the fog, 10 the primary colour, 11 the secondary's R, G
   and B from bit 8, 12-15 X, Y, Z and RHW. The bypass rows' arithmetic is not applied: the slot keeps what the
   methods sent (how the chip fills it is untested in envytools). */
static void
nv10_d3d_store(nv_t *d, unsigned slot)
{
    nv10_celsius_t              *celsius = &d->graph.celsius.current;
    const nv10_celsius_vertex_t *vertex  = &celsius->vertex;
    uint32_t                    *words   = celsius->ring[slot & 15];
    memset(words, 0, sizeof(celsius->ring[0]));
    words[0]  = vertex->texture[1][0];
    words[1]  = vertex->texture[1][1];
    words[3]  = vertex->texture[1][3];
    words[4]  = vertex->texture[0][0];
    words[5]  = vertex->texture[0][1];
    words[7]  = vertex->texture[0][3];
    words[9]  = vertex->fog;
    words[10] = vertex->color;
    words[11] = (vertex->secondary & 0xffffff) << 8;
    memcpy(&words[12], vertex->position, sizeof(vertex->position));
}

/* A TLV method of 54h or 55h (`multi`) on the GeForce 256 family, word `word` of vertex `vertex` in 55h's order; the
   last stores the vertex in its slot. */
static void
nv10_d3d_tlv_method(nv_t *d, unsigned vertex, unsigned word, int multi, uint32_t data)
{
    nv10_d3d_tlv(d, word, data);
    nv_d3d_vertex_word(d, vertex, word, multi);
    if (word == (multi ? 9u : 7u))
        nv10_d3d_store(d, vertex);
}

/* The GeForce 256 family's 54h and 94h. */
static int
nv10_d3d5_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_TTRI_COLORKEY:
            nv10_d3d_word(d, NV10_D3D_COLOR_KEY, data, 12);
            return 1;
        case NV4_TTRI_OFFSET:
            nv10_d3d_offset(d, 1, nv_pgraph_data_valid(d, !(data & 0xff)), data);
            return 1;
        case NV4_TTRI_FORMAT:
            nv10_d3d_format(d, 3, 1, data);
            return 1;
        case NV4_TTRI_FILTER:
            nv10_d3d_filter(d, 0, data);
            return 1;
        case NV4_TTRI_BLEND:
            nv10_d3d_blend(d, 1, data);
            return 1;
        case NV4_TTRI_CONTROL:
            nv10_d3d_config(d, 1, data);
            return 1;
        case NV4_TTRI_FOGCOLOR:
            nv10_d3d_word(d, NV10_D3D_FOG_COLOR, data, 13);
            return 1;
        default:
            break;
    }
    if (method >= NV4_TTRI_TLVERTEX && method < NV4_TTRI_DRAWPRIMITIVE) {
        nv10_d3d_tlv_method(d, (method - NV4_TTRI_TLVERTEX) >> 5, (method >> 2) & 7, 0, data);
        return 1;
    }
    if (method >= NV4_TTRI_DRAWPRIMITIVE && method < NV4_TTRI_DRAWPRIMITIVE_END)
        return nv4_graph_draw_triangles(d, subchannel, 0, data);
    return 0;
}

/* Class 54h: one texture, eight-word vertices. On the TNT family its state methods write PGRAPH's registers: the
   offset and format into both textures' (envytools' MthdD3D56TexOffset and MthdD3D56TexFormat, `which` 3). */
static int
nv_d3d5_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) channel;
    if (nv_d3d_bind(d, cls, subchannel, method, data))
        return 1;
    if (d->chip->celsius)
        return nv10_d3d5_method(d, subchannel, method, data);
    switch (method) {
        case NV4_TTRI_COLORKEY:
            nv4_d3d_misc(d, 0, 2, data, 12);
            return 1;
        case NV4_TTRI_OFFSET:
            nv_d3d_check(d, !(data & 0xff));
            nv4_d3d_offset(d, 3, data);
            return 1;
        case NV4_TTRI_FORMAT:
            nv_d3d_check(d, nv_d3d_format_valid(data, 1));
            nv4_d3d_format(d, 3, data, 1);
            return 1;
        case NV4_TTRI_FILTER:
            nv_d3d_check(d, nv_d3d_filter_valid(data));
            nv4_d3d_filter(d, 3, data, 1);
            return 1;
        case NV4_TTRI_BLEND:
            nv_d3d_check(d, nv_d3d_blend_valid(data, 1));
            nv4_d3d_blend(d, data, 1);
            return 1;
        case NV4_TTRI_CONTROL:
            nv_d3d_check(d, nv_d3d_control_valid(data, 1));
            nv4_d3d_config(d, data, 1);
            return 1;
        case NV4_TTRI_FOGCOLOR:
            nv4_d3d_misc(d, 1, 0, data, 13);
            return 1;
        default:
            break;
    }
    if (method >= NV4_TTRI_TLVERTEX && method < NV4_TTRI_DRAWPRIMITIVE) {
        nv4_d3d_tlv_method(d, cls, (method - NV4_TTRI_TLVERTEX) >> 5, (method >> 2) & 7, 0, data);
        return 1;
    }
    if (method >= NV4_TTRI_DRAWPRIMITIVE && method < NV4_TTRI_DRAWPRIMITIVE_END)
        return nv4_graph_draw_triangles(d, subchannel, 0, data);
    return 0;
}

/* The GeForce 256 family's 55h and 95h. */
static int
nv10_d3d6_method(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_MTRI_OFFSET0:
        case NV4_MTRI_OFFSET1:
            nv10_d3d_offset(d, 1u << ((method - NV4_MTRI_OFFSET0) >> 2), nv_pgraph_data_valid(d, !(data & 0xff)), data);
            return 1;
        case NV4_MTRI_FORMAT0:
        case NV4_MTRI_FORMAT1:
            nv10_d3d_format(d, 1u << ((method - NV4_MTRI_FORMAT0) >> 2), 0, data);
            return 1;
        case NV4_MTRI_FILTER0:
        case NV4_MTRI_FILTER1:
            nv10_d3d_filter(d, (method - NV4_MTRI_FILTER0) >> 2, data);
            return 1;
        case NV4_MTRI_COMBINE_ALPHA0:
        case NV4_MTRI_COMBINE_ALPHA1:
        case NV4_MTRI_COMBINE_COLOR0:
        case NV4_MTRI_COMBINE_COLOR1:
            nv10_d3d_combine(d, cls, method >= NV4_MTRI_COMBINE_ALPHA1,
                             method == NV4_MTRI_COMBINE_COLOR0 || method == NV4_MTRI_COMBINE_COLOR1, data);
            return 1;
        case NV4_MTRI_COMBINE_FACTOR:
            nv10_d3d_word(d, NV10_D3D_RC_FACTOR, data, 24);
            return 1;
        case NV4_MTRI_BLEND:
            nv10_d3d_blend(d, 0, data);
            return 1;
        case NV4_MTRI_CONTROL0:
            nv10_d3d_config(d, 0, data);
            return 1;
        case NV4_MTRI_CONTROL1:
            nv10_d3d_stencil(d, 0, data);
            return 1;
        case NV4_MTRI_CONTROL2:
            nv10_d3d_stencil(d, 1, data);
            return 1;
        case NV4_MTRI_FOGCOLOR:
            nv10_d3d_word(d, NV10_D3D_FOG_COLOR, data, 13);
            return 1;
        default:
            break;
    }
    if (method >= NV4_MTRI_TLMTVERTEX && method < NV4_MTRI_DRAWPRIMITIVE) {
        const unsigned word = (method - NV4_MTRI_TLMTVERTEX) >> 2;
        nv10_d3d_tlv_method(d, word / 10, word % 10, 1, data);
        return 1;
    }
    return method >= NV4_MTRI_DRAWPRIMITIVE && method < NV4_MTRI_DRAWPRIMITIVE_END && nv4_graph_draw_triangles(d, subchannel, 1, data);
}

/* Class 55h: two textures and their combiners, ten-word vertices. */
static int
nv_d3d6_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) channel;
    if (nv_d3d_bind(d, cls, subchannel, method, data))
        return 1;
    if (d->chip->celsius)
        return nv10_d3d6_method(d, cls, subchannel, method, data);
    switch (method) {
        case NV4_MTRI_OFFSET0:
        case NV4_MTRI_OFFSET1:
            nv_d3d_check(d, !(data & 0xff));
            nv4_d3d_offset(d, 1u << ((method - NV4_MTRI_OFFSET0) >> 2), data);
            return 1;
        case NV4_MTRI_FORMAT0:
        case NV4_MTRI_FORMAT1:
            nv_d3d_check(d, nv_d3d_format_valid(data, 0));
            nv4_d3d_format(d, 1u << ((method - NV4_MTRI_FORMAT0) >> 2), data, 0);
            return 1;
        case NV4_MTRI_FILTER0:
        case NV4_MTRI_FILTER1:
            nv_d3d_check(d, nv_d3d_filter_valid(data));
            nv4_d3d_filter(d, 1u << ((method - NV4_MTRI_FILTER0) >> 2), data, 0);
            return 1;
        case NV4_MTRI_COMBINE_ALPHA0:
        case NV4_MTRI_COMBINE_ALPHA1:
        case NV4_MTRI_COMBINE_COLOR0:
        case NV4_MTRI_COMBINE_COLOR1:
            {
                const unsigned combiner = method >= NV4_MTRI_COMBINE_ALPHA1;
                nv_d3d_check(d, nv_d3d_combine_valid(data, combiner, cls->id));
                nv4_d3d_combine(d, combiner, method == NV4_MTRI_COMBINE_COLOR0 || method == NV4_MTRI_COMBINE_COLOR1, data);
                return 1;
            }
        case NV4_MTRI_COMBINE_FACTOR:
            nv4_d3d_misc(d, 0, 3, data, 24);
            return 1;
        case NV4_MTRI_BLEND:
            nv_d3d_check(d, nv_d3d_blend_valid(data, 0));
            nv4_d3d_blend(d, data, 0);
            return 1;
        case NV4_MTRI_CONTROL0:
            nv_d3d_check(d, nv_d3d_control_valid(data, 0));
            nv4_d3d_config(d, data, 0);
            return 1;
        case NV4_MTRI_CONTROL1:
            nv_d3d_check(d, nv_d3d_stencil_func_valid(data));
            d->graph.d3d.regs.stencil_func = data & 0xfffffff1u;
            nv_pgraph_set_valid2(d, 0, 1u << 18);
            return 1;
        case NV4_MTRI_CONTROL2:
            nv_d3d_check(d, nv_d3d_stencil_op_valid(data));
            d->graph.d3d.regs.stencil_op = data & 0xfffu;
            nv_pgraph_set_valid2(d, 0, 1u << 19);
            return 1;
        case NV4_MTRI_FOGCOLOR:
            nv4_d3d_misc(d, 1, 0, data, 13);
            return 1;
        default:
            break;
    }
    if (method >= NV4_MTRI_TLMTVERTEX && method < NV4_MTRI_DRAWPRIMITIVE) {
        const unsigned word = (method - NV4_MTRI_TLMTVERTEX) >> 2;
        nv4_d3d_tlv_method(d, cls, word / 10, word % 10, 1, data);
        return 1;
    }
    return method >= NV4_MTRI_DRAWPRIMITIVE && method < NV4_MTRI_DRAWPRIMITIVE_END && nv4_graph_draw_triangles(d, subchannel, 1, data);
}

/* Class 48h, NV3's Direct3D 5 triangles, which the TNT family and the GeForce 256 have and the GeForce2 GTS has not
   (envytools' hwtest pgraph.cc). PGRAPH takes its methods into 54h's state, for both textures (envytools' EmuD3D0 in
   pgraph_class_d3d56.cc, and EmuEmuD3D0 in pgraph_class_emu_d3d56.cc, which agrees); a value they find invalid is a
   data error, taken all the same. TEXTURE_FORMAT clears FORMAT bit 1, so the texture comes through DMA object A.
   Where 54h's state has a field 48h leaves alone, a model choice: the texture map blend is MODULATEALPHA (BLEND bits
   3:0, which CONFIG keeps), the texel times the vertex colour, as NV3 draws the class and NV10's emulation combines
   it (register combiner inputs 08040000h). */

/* TEXTURE_FORMAT: bits 23:22, 19:17 and 30 clear (bits 31:28 at most 11), and levels from bits 27:24, at least 2, up
   to bits 31:28 (EmuD3D0TexFormat). */
static int
nv4_d3d0_format_valid(uint32_t data)
{
    const unsigned max = data >> 28, min = (data >> 24) & 15;
    return !(data & ~0xff31ffffu) && min >= 2 && min <= max && max <= 11;
}

/* TEXTURE_FORMAT into a texture's FORMAT: NV3's color format in bits 23:20 (A1R5G5B5, X1R5G5B5, A4R4G4B4, R5G6B5
   and the rest R5G6B5) as 54h's 2-5, the color key enable (bit 16) into bit 2, the levels from bits 31:28 down to
   27:24 into bits 15:12 and the square's size 2^(bits 31:28) into both sizes; bit 7 cleared. */
static uint32_t
nv4_d3d0_format(uint32_t format, uint32_t data)
{
    const unsigned max = data >> 28, min = (data >> 24) & 15, color = (data >> 20) & 15;
    return (format & ~0x00fff787u) | 1u | ((data >> 14) & 4) | (color < 4 ? color + 2 : 5) << 8 | ((max - min + 1) & 15) << 12 | max << 16 | max << 20;
}

/* FILTER into a texture's FILTER (EmuD3D0TexFilter): bits 4:1 and 12:9 kept, the LOD bias in bits 23:17 sign-extended
   into bits 23:16, bit 15 cleared and bits 27 and 31 set. */
static uint32_t
nv4_d3d0_filter(uint32_t filter, uint32_t data)
{
    uint32_t bias = (data >> 17) & 0x7f;
    bias |= (bias & 0x40) << 1;
    return (filter & ~0x88ff9e1eu) | (data & 0x1e1e) | bias << 16 | 0x88000000u;
}

/* CONFIG: bits 9 and 14 clear, a cull mode, a Z compare 1-8, zeta and colour write modes up to 4, and a texel
   interpolation up to 2 (EmuD3D0Config). */
static int
nv4_d3d0_config_valid(uint32_t data)
{
    return !(data & 0x4200) && (data & 0x3000) && nv_d3d_in(data, 16, 4, 1, 8) && nv_d3d_in(data, 20, 4, 0, 4) && nv_d3d_in(data, 24, 4, 0, 4) && nv_d3d_in(data, 0, 4, 0, 2);
}

/* CONFIG into both textures, BLEND and CONTROL (EmuD3D0Config). Texel interpolation 0 sets FORMAT's origin to 2,
   interpolation 2 both filters to linear (2), others nearest (1); address modes 0 become 9. BLEND keeps its texture
   map (bits 3:0), which a 48h draw does not read, and takes a shading of its own (mask bit 1, Gouraud, perspective,
   fog and blending on, no specular) and the factors, source
   alpha and its complement, or destination colour and its complement (bit 29), one and one (28), with a zero
   destination (30) or source (31). CONTROL: Z test and Z write while the zeta write mode (bits 22:20) is not 0, the Z
   compare, cull 1, 1, 3 or 2 for bits 13:12, dithering, bit 15 into bit 23, colour writes while the colour write
   mode is not 0, and the Z format; CONTROL1 and CONTROL2 become 80h and 222h. */
static void
nv4_d3d0_config(nv4_triangle_state_t *state, uint32_t data)
{
    static const uint8_t culls[4]      = { 1, 1, 3, 2 };
    const unsigned       interpolation = data & 15;
    const unsigned       origin = interpolation ? 0 : 2, filter = interpolation == 2 ? 2 : 1;
    const unsigned       wrap_u = (data >> 4) & 3 ? (data >> 4) & 3 : 9, wrap_v = (data >> 6) & 3 ? (data >> 6) & 3 : 9;
    const uint32_t       depth  = ((data >> 20) & 7) != 0;
    unsigned             source = 5, destination = 6;
    if (data & 0x20000000) {
        source      = 9;
        destination = 0xa;
    }
    if (data & 0x10000000)
        source = destination = 2;
    if (data & 0x40000000)
        destination = 1;
    if (data & 0x80000000)
        source = 1;
    for (unsigned unit = 0; unit < 2; unit++) {
        nv4_texture_state_t *texture = &state->texture[unit];
        texture->format              = (texture->format & 0x00ffffcfu) | origin << 4 | wrap_u << 24 | wrap_v << 28;
        texture->filter              = (texture->filter & 0x88ffffffu) | filter << 24 | filter << 28;
    }
    state->blend             = (state->blend & 0x00eeee0fu) | 1u << 4 | 2u << 6 | 1u << 8 | 1u << 16 | 1u << 20 | source << 24 | (uint32_t) destination << 28;
    state->control           = (state->control & 0x0000bfffu) | depth << 14 | (data & 0xf0000) | (uint32_t) culls[(data >> 12) & 3] << 20 | 1u << 22 | ((data >> 15) & 1) << 23 | depth << 24 | (((data >> 24) & 7) ? 7u << 27 : 0) | 1u << 30;
    state->stencil_func      = 0x80;
    state->stencil_operation = 0x222;
}

/* A draw: on the TNT family with PATCH_VALID, which the TNT's RM sets once colour and zeta surfaces are bound
   (29.57's class048Validate), or under IGNORE_PATCHVALID; on the GeForce 256 with the colour surface bound (word A
   bit 25). Into 5Ah's and 5Bh's surfaces in rows, or swizzled where the colour surface bound is a 52h (word A bit
   14, envytools' MthdCtxSurf), whatever 53h's SURFACE_TYPE holds: a model choice, as envytools leaves the draw
   untested. */
static int
nv4_d3d0_draw(nv_t *d, unsigned subchannel, uint32_t indices)
{
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    if (nv_ctx_can_draw(d, context_a, 0x02000000, 0, (nv_surface_formats(d) >> 8) & 15))
        nv_d3d_draw(d, subchannel, 0, (context_a & 0x4000) ? 2 : 1, indices);
    return 1;
}

/* 48h's vertex words, 1000h-1FFCh, in 55h's order: FOG_TRI, 54h's specular word with the fog byte inverted
   (EmuD3D0TlvFogTri), then COLOR, X, Y, Z, RHW, U and V. */
static const uint8_t nv4_d3d0_words[8] = { 5, 4, 0, 1, 2, 3, 6, 7 };

/* 48h's TEXTURE_FORMAT on the GeForce 256 (VALID2 bits 15 and 21; envytools' MthdEmuEmuD3D0TexFormat): into both
   textures' FORMAT, bits 1, 2 and 6 clear, NV3's colour format (bits 23:20: A1R5G5B5, X1R5G5B5, A4R4G4B4, R5G6B5, the
   rest R5G6B5) as Celsius' 2-5, the levels from bits 31:28 down to 27:24 and the square's size 2^(bits 31:28); both
   TEX_CONTROL_A words with the colour key bits (17:16), texture 0's enabled. */
static void
nv10_d3d0_format(nv_t *d, uint32_t data)
{
    const unsigned max = data >> 28, min = (data >> 24) & 15, color = (data >> 20) & 15;
    const int      valid = nv_pgraph_data_valid(d, nv4_d3d0_format_valid(data));
    nv_pgraph_set_valid2(d, 0, 1u << 15 | 1u << 21);
    if (!valid)
        return;
    for (unsigned unit = 0; unit < 2; unit++)
        nv10_d3d_set(d, NV10_D3D_TEX_FORMAT + unit, (nv10_d3d_get(d, NV10_D3D_TEX_FORMAT + unit) & ~0x00ffffc6u) | (uint32_t) (color < 4 ? color + 2 : 5) << 7 | ((max - min + 1) & 15) << 12 | max << 16 | max << 20);
    nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A, 0x4003ffc0u | ((data >> 16) & 3));
    nv10_d3d_set(d, NV10_D3D_TEX_CONTROL_A + 1, 0x0003ffc0u | ((data >> 16) & 3));
}

/* 48h's FILTER (VALID2 bits 16 and 23): the LOD bias, bits 23:16 signed, times 16 into both filters' bits 12:0. */
static void
nv10_d3d0_filter(nv_t *d, uint32_t data)
{
    const uint32_t bias = ((uint32_t) (int32_t) (int8_t) (data >> 16) << 4) & 0x1fff;
    for (unsigned unit = 0; unit < 2; unit++)
        nv10_d3d_set(d, NV10_D3D_TEX_FILTER + unit, (nv10_d3d_get(d, NV10_D3D_TEX_FILTER + unit) & ~0x1fffu) | bias);
    nv_pgraph_set_valid2(d, 0, 1u << 16 | 1u << 23);
}

/* 48h's CONFIG (VALID2 bits 17 and 24; MthdEmuEmuD3D0Config). Both textures: texel interpolation 0 sets FORMAT's
   corner bit 4, 2 both filters linear (2), others nearest (1); address modes 0 become 9 (wrap, cylindrical). Stage 0
   the texel times the colour, the alpha the texel's times the vertex alpha with bit 8, else the texel's, and one with
   source mode 3 (bits 11:10); its sum to spare 0 and one stage; the constants CONFIG itself. The final combiner
   spare 0, its alpha inverted for source modes 1 and 2. CONFIG_A: Z test and write while the zeta write mode (bits
   22:20) is not 0, the Z compare less 1, dithering, bit 15 into bit 23 and colour writes but alpha while the colour
   write mode (26:24) is not 0. STENCIL_A and _B 70h and 222h, CONFIG_B Gouraud, perspective and fog, BLEND on with
   source alpha and its complement, destination colour and its complement (bit 29), one and one (28), a zero
   destination (30) or source (31). RASTER culls the back for cull mode 3, the front otherwise, but for mode 1. */
static void
nv10_d3d0_config(nv_t *d, uint32_t data)
{
    const unsigned interpolation = data & 15, source = (data >> 10) & 3, cull = (data >> 12) & 3;
    const unsigned filter = interpolation == 2 ? 2 : 1, depth = ((data >> 20) & 7) != 0;
    const uint32_t wrap_u = (data >> 4) & 3 ? (data >> 4) & 3 : 9, wrap_v = (data >> 6) & 3 ? (data >> 6) & 3 : 9;
    const uint32_t alpha  = source == 3 ? 0x20200000u : (data & 0x100) ? 0x18140000u
                                                                       : 0x18200000u;
    unsigned       sblend = 4, dblend = 5;
    const int      valid = nv_pgraph_data_valid(d, nv4_d3d0_config_valid(data));
    nv_pgraph_set_valid2(d, 0, 1u << 17 | 1u << 24);
    if (!valid)
        return;
    if (data & 0x20000000) {
        sblend = 8;
        dblend = 9;
    }
    if (data & 0x10000000)
        sblend = dblend = 1;
    if (data & 0x40000000)
        dblend = 0;
    if (data & 0x80000000)
        sblend = 0;
    for (unsigned unit = 0; unit < 2; unit++) {
        const uint32_t format  = nv10_d3d_get(d, NV10_D3D_TEX_FORMAT + unit);
        const uint32_t filters = nv10_d3d_get(d, NV10_D3D_TEX_FILTER + unit);
        nv10_d3d_set(d, NV10_D3D_TEX_FORMAT + unit, (format & 0x00ffffefu) | (interpolation ? 0 : 0x10) | wrap_u << 24 | wrap_v << 28);
        nv10_d3d_set(d, NV10_D3D_TEX_FILTER + unit, (filters & 0x88ffffffu) | filter << 24 | filter << 28);
    }
    nv10_d3d_set(d, NV10_D3D_RC_IN_ALPHA, alpha);
    nv10_d3d_set(d, NV10_D3D_RC_IN_COLOR, 0x08040000);
    nv10_d3d_set(d, NV10_D3D_RC_FACTOR, data);
    nv10_d3d_set(d, NV10_D3D_RC_FACTOR + 1, data);
    nv10_d3d_set(d, NV10_D3D_RC_OUT_ALPHA, 0xc00);
    nv10_d3d_set(d, NV10_D3D_RC_OUT_COLOR, 0xc00);
    nv10_d3d_set(d, NV10_D3D_RC_OUT_COLOR + 1, (nv10_d3d_get(d, NV10_D3D_RC_OUT_COLOR + 1) & ~0x38000000u) | 1u << 28);
    nv10_d3d_set(d, NV10_D3D_RC_FINAL, 0xc);
    nv10_d3d_set(d, NV10_D3D_RC_FINAL + 1, 0x1c80 | (source == 1 ? 0x2020 : source == 2 ? 0x2000
                                                                                        : 0));
    nv10_d3d_set(d, NV10_D3D_CONFIG_A, (nv10_d3d_get(d, NV10_D3D_CONFIG_A) & ~0x3fcf4000u) | depth << 14 | ((((data >> 16) & 15) - 1) & 15) << 16 | 1u << 22 | ((data >> 15) & 1) << 23 | depth << 24 | (((data >> 24) & 7) ? 7u << 27 : 0));
    nv10_d3d_set(d, NV10_D3D_STENCIL_A, 0x70);
    nv10_d3d_set(d, NV10_D3D_STENCIL_B, 0x222);
    nv10_d3d_set(d, NV10_D3D_CONFIG_B, (nv10_d3d_get(d, NV10_D3D_CONFIG_B) & ~0x1ffu) | 0x1c0);
    nv10_d3d_set(d, NV10_D3D_BLEND, 0xa | sblend << 4 | dblend << 8);
    nv10_d3d_set(d, NV10_D3D_RASTER, (nv10_d3d_get(d, NV10_D3D_RASTER) & 0xe0000000u) | (cull == 3 ? 1u : 2u) << 21 | 8u << 23 | (cull != 1 ? 1u << 28 : 0));
    nv10_d3d_stage_xf(d);
}

/* 48h's ALPHA (VALID2 bit 18): the reference and compare less 1 into CONFIG_A bits 11:0, alpha test on. */
static void
nv10_d3d0_alpha(nv_t *d, uint32_t data)
{
    const int valid = nv_pgraph_data_valid(d, nv_d3d_in(data, 8, 4, 1, 8) && !(data >> 12));
    nv_pgraph_set_valid2(d, 0, 1u << 18);
    if (valid)
        nv10_d3d_set(d, NV10_D3D_CONFIG_A, (nv10_d3d_get(d, NV10_D3D_CONFIG_A) & ~0x1fffu) | (data & 0xff) | ((((data >> 8) & 15) - 1) & 15) << 8 | 0x1000);
}

/* Word `word` of a 48h vertex on the GeForce 256 (envytools' MthdEmuEmuD3D0Tlv*), into the current vertex in 55h's
   order: FOG_TRI is the specular word, unchanged, and its low 24 bits go to MISC24_2. The last, V, copies MISC24_2
   to MISC24_1, stores the vertex in slot FOG_TRI bits 3:0 and draws the triangles of FOG_TRI bits 23:0. */
static int
nv10_d3d0_vertex(nv_t *d, unsigned subchannel, unsigned word, uint32_t data)
{
    nv10_d3d_tlv(d, nv4_d3d0_words[word], data);
    if (!word)
        nv_xy_set_misc24(d, 2, data);
    if (word != 7)
        return 1;
    const uint32_t fog_tri = nv_xy_misc24(d, 2);
    nv_xy_set_misc24(d, 1, fog_tri);
    nv10_d3d_store(d, fog_tri & 15);
    return nv4_d3d0_draw(d, subchannel, fog_tri);
}

/* Class 48h on the GeForce 256: its state methods into the Celsius registers. */
static int
nv10_d3d0_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_GRAPH_DMA_A:
            nv_bind_dma_aligned(d, subchannel, NV_BIND_DMA_A, 2, data);
            return 1;
        case NV3_D3D_TEXTURE_OFFSET:
            nv10_d3d_offset(d, 3, 1, data);
            return 1;
        case NV3_D3D_TEXTURE_FORMAT:
            nv10_d3d0_format(d, data);
            return 1;
        case NV3_D3D_FILTER:
            nv10_d3d0_filter(d, data);
            return 1;
        case NV3_D3D_FOG_COLOR:
            nv10_d3d_word(d, NV10_D3D_FOG_COLOR, data, 13);
            return 1;
        case NV3_D3D_CONFIG:
            nv10_d3d0_config(d, data);
            return 1;
        case NV3_D3D_ALPHA:
            nv10_d3d0_alpha(d, data);
            return 1;
        default:
            break;
    }
    return method >= NV3_D3D_TLVERTEX && nv10_d3d0_vertex(d, subchannel, (method >> 2) & 7, data);
}

/* Word `word` of a vertex (1000h-1FFCh), into PGRAPH's TLV registers. The last, V, stores them in vertex slot FOG_TRI
   bits 3:0, and FOG_TRI's low 24 bits in MISC24_1 (envytools' MthdD3D56TlvUv), and draws the triangles of FOG_TRI
   bits 23:0, two of three indices as 54h's draw method's word, as NV3's class 17h draws at each vertex. */
static int
nv4_d3d0_vertex(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned word, uint32_t data)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    if (word)
        nv4_d3d_tlv(d, nv4_d3d0_words[word], data);
    else
        regs->tlv_fog_tri_col1 = data ^ 0xff000000u;
    if (word != 7)
        return 1;
    nv4_d3d_store(d, cls, regs->tlv_fog_tri_col1 & 15, 0, 1);
    nv_xy_set_misc24(d, 1, regs->tlv_fog_tri_col1);
    return nv4_d3d0_draw(d, subchannel, regs->tlv_fog_tri_col1 & 0xffffff);
}

/* The TNT family's 48h state: what a method changes of the state, from PGRAPH's registers and back. MISC32_2 and
   MISC32_3 keep TEXTURE_FORMAT and CONFIG as sent (EmuD3D0TexFormat, EmuD3D0Config); each method sets the VALID2 bits
   `valid` names. */
static void
nv4_d3d0_registers(nv_t *d, const nv4_triangle_state_t *state, uint32_t valid)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    for (unsigned unit = 0; unit < 2; unit++) {
        regs->tex_format[unit] = state->texture[unit].format & 0xfffff7a6u;
        regs->tex_filter[unit] = state->texture[unit].filter & 0xffff9e1eu;
    }
    regs->blend        = state->blend & 0xff1111ffu;
    regs->config       = state->control & 0xffff5fffu;
    regs->stencil_func = state->stencil_func;
    regs->stencil_op   = state->stencil_operation;
    nv_pgraph_set_valid2(d, 0, valid);
}

static int
nv4_d3d0_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    (void) channel;
    nv4_triangle_state_t state;
    if (d->chip->celsius)
        return nv10_d3d0_method(d, subchannel, method, data);
    nv4_d3d_view(d, &state);
    switch (method) {
        case NV4_GRAPH_DMA_A:
            nv_bind_dma_aligned(d, subchannel, NV_BIND_DMA_A, 2, data);
            return 1;
        case NV3_D3D_TEXTURE_OFFSET:
            // any offset, into both textures (envytools' MthdD3D56TexOffset)
            nv4_d3d_offset(d, 3, data);
            return 1;
        case NV3_D3D_TEXTURE_FORMAT:
            nv_d3d_check(d, nv4_d3d0_format_valid(data));
            for (unsigned unit = 0; unit < 2; unit++)
                state.texture[unit].format = nv4_d3d0_format(state.texture[unit].format, data);
            nv4_d3d0_registers(d, &state, 1u << 15 | 1u << 21);
            nv4_d3d_set_misc(d, 0, 2, data);
            return 1;
        case NV3_D3D_FILTER:
            for (unsigned unit = 0; unit < 2; unit++)
                state.texture[unit].filter = nv4_d3d0_filter(state.texture[unit].filter, data);
            nv4_d3d0_registers(d, &state, 1u << 16 | 1u << 23);
            return 1;
        case NV3_D3D_FOG_COLOR:
            nv4_d3d_misc(d, 1, 0, data, 13);
            return 1;
        case NV3_D3D_CONFIG:
            nv_d3d_check(d, nv4_d3d0_config_valid(data));
            nv4_d3d0_config(&state, data);
            nv4_d3d0_registers(d, &state, 1u << 17 | 1u << 24);
            nv4_d3d_set_misc(d, 0, 3, data);
            return 1;
        case NV3_D3D_ALPHA:
            // the alpha reference and compare into CONTROL bits 11:0, alpha test on (EmuD3D0Alpha)
            nv_d3d_check(d, nv_d3d_in(data, 8, 4, 1, 8) && !(data >> 12));
            state.control = (state.control & ~0x1fffu) | (data & 0xfff) | 0x1000;
            nv4_d3d0_registers(d, &state, 1u << 18);
            return 1;
        default:
            break;
    }
    return method >= NV3_D3D_TLVERTEX && nv4_d3d0_vertex(d, cls, subchannel, (method >> 2) & 7, data);
}

/* The TNT family's Direct3D registers (nv4_d3d_registers_t) and the bits each keeps (envytools' pgraph_state.cc,
   pgraph_d3d56_regs): a write of a combiner word, CONFIG, STENCIL_FUNC, STENCIL_OP or BLEND sets the VALID2 bit its
   method sets. NVIDIA's resource managers save and load them with a channel. */
static const struct {
    uint16_t addr, offset;
    uint32_t mask;
    int8_t   valid;
} nv4_d3d_words[] = {
    { 0x590, offsetof(nv4_d3d_registers_t, rc_alpha[0]),      0xfd1d1d1du, 28 },
    { 0x594, offsetof(nv4_d3d_registers_t, rc_color[0]),      0xff1f1f1fu, 27 },
    { 0x598, offsetof(nv4_d3d_registers_t, rc_alpha[1]),      0xfd1d1d1du, 26 },
    { 0x59c, offsetof(nv4_d3d_registers_t, rc_color[1]),      0xff1f1f1fu, 25 },
    { 0x5a8, offsetof(nv4_d3d_registers_t, tex_format[0]),    0xfffff7a6u, -1 },
    { 0x5ac, offsetof(nv4_d3d_registers_t, tex_format[1]),    0xfffff7a6u, -1 },
    { 0x5b0, offsetof(nv4_d3d_registers_t, tex_filter[0]),    0xffff9e1eu, -1 },
    { 0x5b4, offsetof(nv4_d3d_registers_t, tex_filter[1]),    0xffff9e1eu, -1 },
    { 0x5c0, offsetof(nv4_d3d_registers_t, tlv_xy),           UINT32_MAX,  -1 },
    { 0x5c4, offsetof(nv4_d3d_registers_t, tlv_uv[0][0]),     0xffffffc0u, -1 },
    { 0x5c8, offsetof(nv4_d3d_registers_t, tlv_uv[0][1]),     0xffffffc0u, -1 },
    { 0x5cc, offsetof(nv4_d3d_registers_t, tlv_uv[1][0]),     0xffffffc0u, -1 },
    { 0x5d0, offsetof(nv4_d3d_registers_t, tlv_uv[1][1]),     0xffffffc0u, -1 },
    { 0x5d4, offsetof(nv4_d3d_registers_t, tlv_z),            UINT32_MAX,  -1 },
    { 0x5d8, offsetof(nv4_d3d_registers_t, tlv_color),        UINT32_MAX,  -1 },
    { 0x5dc, offsetof(nv4_d3d_registers_t, tlv_fog_tri_col1), UINT32_MAX,  -1 },
    { 0x5e0, offsetof(nv4_d3d_registers_t, tlv_rhw),          0xffffffc0u, -1 },
    { 0x818, offsetof(nv4_d3d_registers_t, config),           0xffff5fffu, 17 },
    { 0x81c, offsetof(nv4_d3d_registers_t, stencil_func),     0xfffffff1u, 18 },
    { 0x820, offsetof(nv4_d3d_registers_t, stencil_op),       0x00000fffu, 19 },
    { 0x824, offsetof(nv4_d3d_registers_t, blend),            0xff1111ffu, 20 },
};

/* The register at `addr`, its kept bits in `mask` and in `valid` its VALID2 bit or -1; NULL for none. The vertex
   RAM's U, V and RHW (400D00h, 400D40h, 400D80h, 16 each) keep bits 31:6. */
static uint32_t *
nv4_d3d_register(nv_t *d, uint32_t addr, uint32_t *mask, int *valid)
{
    nv4_d3d_registers_t *regs = &d->graph.d3d.regs;
    *mask                     = 0xffffffc0u;
    *valid                    = -1;
    if (addr >= NV4_PGRAPH_D3D_VTX_U && addr < NV4_PGRAPH_D3D_VTX_END && !(addr & 3)) {
        const unsigned word = (addr - NV4_PGRAPH_D3D_VTX_U) >> 2;
        return word < 16 ? &regs->vtx_u[word] : word < 32 ? &regs->vtx_v[word - 16]
                                                          : &regs->vtx_m[word - 32];
    }
    for (unsigned i = 0; i < sizeof(nv4_d3d_words) / sizeof(nv4_d3d_words[0]); i++) {
        if (nv4_d3d_words[i].addr != addr)
            continue;
        *mask  = nv4_d3d_words[i].mask;
        *valid = nv4_d3d_words[i].valid;
        return (uint32_t *) ((uint8_t *) regs + nv4_d3d_words[i].offset);
    }
    return NULL;
}

uint32_t
nv4_d3d_register_read(nv_t *d, uint32_t addr, int completes)
{
    uint32_t        mask;
    int             valid;
    const uint32_t *reg = nv4_d3d_register(d, addr, &mask, &valid);
    (void) completes;
    return reg ? *reg : 0;
}

void
nv4_d3d_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    uint32_t  mask;
    int       valid;
    uint32_t *reg = nv4_d3d_register(d, addr, &mask, &valid);
    if (!reg)
        return;
    *reg = value & mask;
    if (valid >= 0)
        nv_pgraph_set_valid2(d, 0, 1u << valid);
}

/* With NV4_TRACE=errors, after a refused method: the texture, control and blend state, and the DMA objects the
   object's textures come through. */
static void
nv_d3d_report(nv_t *d, unsigned channel, unsigned subchannel, unsigned method)
{
    nv_d3d_source_t source;
    (void) channel;
    nv_d3d_source(d, subchannel, 0, &source);
    const nv4_triangle_state_t *state = &source.state;
    const uint32_t              dmas  = nv_pgraph_object(d, subchannel)[2];
    pclog("NV4 D3D method=%04x texture0 format=%08x filter=%08x offset=%08x texture1 format=%08x offset=%08x "
          "control=%08x blend=%08x\n",
          method, state->texture[0].format, state->texture[0].filter,
          state->texture[0].offset, state->texture[1].format, state->texture[1].offset, state->control, state->blend);
    for (unsigned slot = 0; slot < 2; slot++) {
        const uint32_t instance = (dmas >> (slot * 16)) & 0xffff;
        pclog("NV4 D3D DMA %c instance=%04x flags=%08x limit=%08x pte=%08x\n", 'A' + slot, instance,
              nv_ramin_readl(d, instance << 4), nv_ramin_readl(d, (instance << 4) + 4),
              nv_ramin_readl(d, (instance << 4) + 8));
    }
}

/* No method of either class needs VRAM back from a host GPU: binds read instance memory through its barrier, a DMA
   texture in VRAM synchronizes its bytes as it is fetched, and CPU and scanout reads synchronize their own. */
const nv_class_t nv_d3d5_class = {
    .id       = NV4_TEXTURED_TRIANGLE_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_d3d5_method,
    .report   = nv_d3d_report
};

const nv_class_t nv_d3d6_class = {
    .id       = NV4_MULTITEX_TRIANGLE_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_d3d6_method,
    .report   = nv_d3d_report
};

/* NV10 has both classes under its own numbers too (envytools' hardware test): 94h is 54h, 95h is 55h. */
const nv_class_t nv10_d3d5_class = {
    .id       = NV10_TEXTURED_TRIANGLE_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_d3d5_method,
    .report   = nv_d3d_report
};

const nv_class_t nv10_d3d6_class = {
    .id       = NV10_MULTITEX_TRIANGLE_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_d3d6_method,
    .report   = nv_d3d_report
};

/* 48h binds its clip (188h) and its colour and zeta surfaces (18Ch, 190h) where PGRAPH runs context methods; the
   TNT's RM runs them itself (29.57's class048SetContextClip, class048SetContextSurfaceColor and
   class048SetContextSurfaceZeta). */
const nv_class_t nv4_d3d0_class = {
    .id            = NV3_TEXTURED_TRIANGLE_CLASS,
    .rules         = NV_CLASS_NOTIFY_DMA,
    .gpu_safe      = { 0,     0x1ffc },
    .context       = { 0x188, 0x190  },
    .context_slots = nv3_context_slots_d3d0,
    .method        = nv4_d3d0_method,
    .report        = nv_d3d_report
};

/* NV3 (RIVA 128) class 17h, Direct3D 5 TLVERTEX triangles. The methods and their float conversions follow envytools
   hwtest/pgraph_class_d3d0.cc and nvhw/pgraph_d3d_nv3.c: a vertex goes through PGRAPH's TLV registers into vertex
   slot FOG_TRI bits 3-0, and its last word draws the triangles FOG_TRI names. */

#define NV3_D3D_VALID_TLV   (0x7fu << 16)
#define NV3_D3D_VALID_STATE (0x1fu << 23)

/* A depth of 0 to 1 as 24 bits, inverted. */
static uint32_t
nv3_d3d_z(uint32_t value)
{
    const int exponent = (int) ((value >> 23) & 0xff);
    uint32_t  fixed    = (value & 0x7fffff) | (1u << 23);

    if (value >> 31)
        fixed = 0;
    else if (exponent > 0x7f - 1)
        fixed = 0xffffff;
    else if (exponent < 0x7f - 24)
        fixed = 0;
    else
        fixed >>= 0x7f - 1 - exponent;
    return ~fixed & 0xffffff;
}

/* A texture coordinate as 12.4 texels of a texture of 2^size texels, held to 16 bits. */
static uint32_t
nv3_d3d_uv(uint32_t value, int size)
{
    const int sign     = value >> 31;
    const int exponent = (int) ((value >> 23) & 0xff) - (11 - size);
    uint32_t  fixed    = (value & 0x7fffff) | (1u << 23);

    if (exponent > 0x7f - 1)
        fixed = 0x7fff + (sign ? 1 : 0);
    else if (exponent < 0x7f - 15)
        fixed = 0;
    else {
        fixed >>= 0x7f - 1 - exponent + 24 - 15;
        if (sign)
            fixed = (uint32_t) - (int32_t) fixed;
    }
    return fixed & 0xffff;
}

/* A D3D0 comparison: 1 never, 2 less, 3 equal, 5 greater, 6 not equal, 7 greater or equal, 8 always, the others
   less or equal. */
static gfx3d_compare_t
nv3_d3d_compare(unsigned func)
{
    switch (func) {
        case 1:
            return GFX3D_CMP_NEVER;
        case 2:
            return GFX3D_CMP_LESS;
        case 3:
            return GFX3D_CMP_EQUAL;
        case 5:
            return GFX3D_CMP_GREATER;
        case 6:
            return GFX3D_CMP_NOT_EQUAL;
        case 7:
            return GFX3D_CMP_GREATER_EQUAL;
        case 8:
            return GFX3D_CMP_ALWAYS;
        default:
            return GFX3D_CMP_LESS_EQUAL;
    }
}

static gfx3d_wrap_t
nv3_d3d_wrap(unsigned mode)
{
    return mode == 2 ? GFX3D_WRAP_MIRROR : mode == 3 ? GFX3D_WRAP_CLAMP
                                                     : GFX3D_WRAP_REPEAT;
}

/* The gfx3d state of D3D0_CONFIG, D3D0_ALPHA, the texture format, the fog colour, DEBUG_3 and CTX_SWITCH: the zeta
   and colour write conditions approximated by a depth and an alpha test; the colour of the texture times the
   vertex's, its source colour stage, fog and the blend; the texture square, its levels from SIZE_MAX down to
   SIZE_MIN one after the other in Morton order. */
static void
nv3_d3d_translate(nv3_d3d_t *d3d)
{
    static const gfx3d_format_t formats[4] = { GFX3D_FMT_ARGB1555, GFX3D_FMT_XRGB1555, GFX3D_FMT_ARGB4444,
                                               GFX3D_FMT_RGB565 };
    const uint32_t              config = d3d->source[0], alpha = d3d->source[1], format = d3d->source[2];
    const unsigned              color_write = (config >> 24) & 7, zeta_write = (config >> 20) & 7;
    const int                   zeta     = (d3d->source[5] >> 12) & 1;
    const unsigned              size_max = format >> 28, size_min = (format >> 24) & 15;
    gfx3d_state_t              *st      = &d3d->state;
    gfx3d_texture_t            *texture = &st->texture[0];

    gfx3d_state_reset(st);
    st->depth_test  = zeta && (color_write == 2 || color_write == 3 || zeta_write == 2 || zeta_write == 3);
    st->depth_write = zeta && zeta_write;
    st->depth_func  = nv3_d3d_compare((config >> 16) & 15);
    st->depth_bits  = 16;
    st->alpha_func  = nv3_d3d_compare((alpha >> 8) & 15);
    st->alpha_ref   = alpha & 0xff;
    st->alpha_test  = st->alpha_func != GFX3D_CMP_ALWAYS;
    if (!st->alpha_test && (color_write == 1 || color_write == 2)) {
        st->alpha_test = 1;
        st->alpha_func = GFX3D_CMP_GREATER;
        st->alpha_ref  = 0;
    }
    st->gouraud          = 1;
    st->perspective      = 1;
    st->textures         = 1;
    st->texture_function = GFX3D_TEX_MODULATE_ALPHA;
    st->color_op         = (gfx3d_color_op_t) ((config >> 10) & 3);
    st->fog              = 1;
    st->fog_color        = d3d->source[3] & 0xffffff;
    st->dither           = (d3d->source[4] >> 15) & 1;
    st->blend            = 1;
    if ((config >> 28) & 1) {
        st->blend_src = GFX3D_BLEND_ONE;
        st->blend_dst = GFX3D_BLEND_ONE;
    } else {
        const int destination = (config >> 29) & 1;
        st->blend_src         = ((config >> 31) & 1) ? GFX3D_BLEND_ZERO
                    : destination                    ? GFX3D_BLEND_DST_COLOR
                                                     : GFX3D_BLEND_SRC_ALPHA;
        st->blend_dst         = ((config >> 30) & 1) ? GFX3D_BLEND_ZERO
                    : destination                    ? GFX3D_BLEND_INV_DST_COLOR
                                                     : GFX3D_BLEND_INV_SRC_ALPHA;
    }

    gfx3d_texture_reset(texture);
    texture->format     = formats[(format >> 20) & 3];
    texture->layout     = GFX3D_LAYOUT_COMPACT_MORTON;
    texture->log2_width = texture->log2_height = MIN(size_max, 11);
    texture->levels                            = size_min <= size_max ? MIN(size_max - size_min + 1, GFX3D_MAX_LEVELS) : 1;
    texture->wrap_s                            = nv3_d3d_wrap((config >> 4) & 3);
    texture->wrap_t                            = nv3_d3d_wrap((config >> 6) & 3);
    texture->mag_filter = texture->min_filter = (config & 3) == 2 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    // ZOH_MS (0) samples Direct3D's grid, the one the TNT's 48h gives ORIGIN CORNER; ZOH (1) and FOH (2) centre
    // texel i at i, half a texel on.
    texture->texel_offset = (config & 3) == 0 ? 0.0f : 0.5f;
    texture->mip_filter   = texture->levels > 1 ? GFX3D_MIP_NEAREST : GFX3D_MIP_NONE;
    if ((format >> 16) & 1) {
        texture->key[0].func = GFX3D_CMP_EQUAL;
        texture->key[0].key  = gfx3d_unpack_color(texture->format, format & 0xffff, NULL);
    }
    d3d->texture_bytes = 0;
    for (unsigned level = 0; level < texture->levels; level++) {
        const unsigned size      = texture->log2_width > level ? texture->log2_width - level : 0;
        d3d->level_offset[level] = d3d->texture_bytes;
        d3d->texture_bytes += (1u << (2 * size)) * 2;
    }
}

/* The texels of the texture through the texture DMA object: video memory in place where the object maps them there
   in one run, else fetched through it, as NV4's DMA textures (nv_dma_texture). 0 when there is no memory for them. */
static int
nv3_d3d_texels(nv_t *d, gfx3d_texture_t *texture)
{
    const nv3_d3d_t *d3d    = &d->nv3.d3d;
    const nv3_dma_t  dma    = nv3_dma_object(d, nv3_pgraph_get(d, NV3_CTX_SWITCH_B));
    const uint32_t   base   = nv3_pgraph_get(d, NV3_DMA_OFFSET);
    const uint32_t   total  = d3d->texture_bytes;
    uint32_t         first  = 0;
    int              vram   = 0;
    int              linear = base <= dma.limit && total - 1 <= dma.limit - base && nv3_dma_translate(d, &dma, base, 0, &first, &vram) && vram;

    for (uint32_t off = 0x1000 - ((base + (dma.flags & 0xfff)) & 0xfff); linear && off < total; off += 0x1000) {
        uint32_t address;
        linear = nv3_dma_translate(d, &dma, base + off, 0, &address, &vram) && vram && address == ((first + off) & d->svga.vram_mask);
    }
    if (linear && (uint64_t) first + total <= (uint64_t) d->svga.vram_mask + 1) {
        texture->memory    = NULL;
        texture->memory_id = 0;
        for (unsigned level = 0; level < texture->levels; level++)
            texture->level_offset[level] = first + d3d->level_offset[level];
        return 1;
    }
    uint8_t *bytes = nv_gfx3d_texture_fetch(d, total);
    if (!bytes)
        return 0;
    nv3_dma_read(d, &dma, base, bytes, total);
    texture->memory = nv_gfx3d_texture_staged(d, 0, total, &texture->memory_id);
    nv_gfx3d_texture_from(d, 0, texture->memory, nv3_dma_target(&dma));
    for (unsigned level = 0; level < texture->levels; level++)
        texture->level_offset[level] = d3d->level_offset[level];
    return 1;
}

/* The state of a triangle: translated again when its registers changed, then pointed at the first surface drawn,
   surface 3's zeta, the bounds and the texels. NULL when there is no memory for the texels. */
static gfx3d_state_t *
nv3_d3d_state(nv_t *d, nv_2d_rect_t bounds)
{
    nv3_d3d_t     *d3d       = &d->nv3.d3d;
    const uint32_t ctx       = nv3_pgraph_get(d, NV3_CTX_SWITCH);
    const uint32_t source[6] = { nv3_pgraph_get(d, NV3_D3D0_CONFIG), nv3_pgraph_get(d, NV3_D3D0_ALPHA),
                                 nv3_pgraph_get(d, NV3_MISC32_0), nv3_pgraph_get(d, NV3_MISC24_0),
                                 nv3_pgraph_get(d, NV3_DEBUG_3), ctx };
    gfx3d_state_t *st        = &d3d->state;
    unsigned       surface   = 0;

    if (!d3d->current || memcmp(source, d3d->source, sizeof(source))) {
        memcpy(d3d->source, source, sizeof(source));
        nv3_d3d_translate(d3d);
        d3d->current = 1;
    }
    while (surface < 4 && !((ctx >> (20 + surface)) & 1))
        surface++;
    const unsigned format   = surface < 4 ? (nv3_pgraph_get(d, NV3_SURF_FORMAT) >> (4 * surface)) & 3 : 0;
    st->color_buffer.offset = surface < 4 ? nv3_pgraph_get(d, NV3_SURF_OFFSET + 4 * surface) : 0;
    st->color_buffer.pitch  = surface < 4 ? nv3_pgraph_get(d, NV3_SURF_PITCH + 4 * surface) : 0;
    st->color_format        = format == 3 ? GFX3D_FMT_XRGB8888 : GFX3D_FMT_XRGB1555;
    st->color_write_mask    = surface < 4 && ((source[0] >> 24) & 7) ? 0xffffffff : 0;
    st->depth_buffer.offset = nv3_pgraph_get(d, NV3_SURF_OFFSET + 12);
    st->depth_buffer.pitch  = nv3_pgraph_get(d, NV3_SURF_PITCH + 12);
    st->clip_left           = bounds.left;
    st->clip_top            = bounds.top;
    st->clip_right          = bounds.right;
    st->clip_bottom         = bounds.bottom;
    return nv3_d3d_texels(d, &st->texture[0]) ? st : NULL;
}

/* A triangle within `st`'s clip: its pixels at a cycle each and the bytes they move, the colour twice for the blend,
   the zeta it tests and writes, and its texel, overlapping. */
static void
nv3_d3d_draw(nv_t *d, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    const uint64_t pixels = nv_gfx3d_triangle_pixels(st, v);
    unsigned       bytes  = st->color_write_mask ? gfx3d_bytes_per_pixel(st->color_format) * 2 : 0;

    bytes += 2 * ((st->depth_test ? 1 : 0) + (st->depth_write ? 1 : 0)) + gfx3d_bytes_per_pixel(st->texture[0].format);
    nv3_pgraph_charge(d, pixels, pixels * bytes, 0);
    nv_gfx3d_draw(d, st, v, 0.0f);
}

/* The triangles of FOG_TRI bits 23-0, three 4-bit vertex slots each, a triangle repeating one none: the vertices'
   12.4 screen position, inverted 24-bit depth, 1/w, colour and the alpha of CONFIG bit 8, fog coverage, and texture
   coordinates of the texture's size. Clip rectangles that include draw the triangle once each. */
static void
nv3_d3d_triangles(nv_t *d)
{
    const uint32_t triangles = nv3_pgraph_get(d, NV3_MISC24_1);

    for (unsigned t = 0; t < 2; t++) {
        unsigned slot[3];
        for (unsigned j = 0; j < 3; j++)
            slot[j] = (triangles >> (t * 12 + j * 4)) & 15;
        if (slot[0] == slot[1] || slot[1] == slot[2] || slot[0] == slot[2])
            continue;
        const uint32_t required = (1u << slot[0]) | (1u << slot[1]) | (1u << slot[2]) | NV3_D3D_VALID_STATE;
        if (!nv3_prep_draw(d, required, 0, 0))
            continue;

        const uint32_t config   = nv3_pgraph_get(d, NV3_D3D0_CONFIG);
        const unsigned size_max = nv3_pgraph_get(d, NV3_MISC32_0) >> 28;
        gfx3d_vertex_t v[3];
        memset(v, 0, sizeof(v));
        for (unsigned j = 0; j < 3; j++) {
            const unsigned i  = slot[j];
            const uint32_t vx = nv3_pgraph_get(d, NV3_VTX_X + 4 * i), vy = nv3_pgraph_get(d, NV3_VTX_Y + 4 * i);
            const uint32_t rhw   = nv3_pgraph_get(d, NV3_VTX_X + 4 * (16 + i));
            const uint32_t color = nv3_pgraph_get(d, NV3_VTX_Y + 4 * (16 + i));
            const uint32_t vz    = nv3_pgraph_get(d, NV3_VTX_Z + 4 * i);
            const uint32_t z24   = (vz & 0xffff) | (((rhw >> 25) & 0x7f) << 16) | ((color >> 31) << 23);
            const uint32_t a7    = (color >> 24) & 0x7f;
            const uint32_t w     = (rhw & 0x1ffffff) << 6;
            float          rw;
            memcpy(&rw, &w, sizeof(rw));
            v[j].x      = (float) (int16_t) (vx & 0xffff) / 16.0f;
            v[j].y      = (float) (int16_t) (vy & 0xffff) / 16.0f;
            v[j].attr.z = (float) (0xffffff ^ z24) / 16777215.0f;
            v[j].attr.b = (float) (color & 0xff);
            v[j].attr.g = (float) ((color >> 8) & 0xff);
            v[j].attr.r = (float) ((color >> 16) & 0xff);
            v[j].attr.a = (config & 0x100) ? (float) ((a7 << 1) | (a7 >> 6)) : 255.0f;
            // The byte is how much of the vertex's colour the fog leaves.
            v[j].attr.fog    = (float) (255u - ((vz >> 16) & 0xff)) / 255.0f;
            v[j].attr.tex[0] = (gfx3d_coord_t) { (float) (int16_t) (vx >> 16) / 16.0f / (float) (1u << size_max),
                                                 (float) (int16_t) (vy >> 16) / 16.0f / (float) (1u << size_max),
                                                 rw > 0.0f ? rw : 1.0f };
        }

        // Culling: 1 none, 2 counter-clockwise, 3 clockwise, in screen space with y down.
        const float    cross = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
        const unsigned cull  = (config >> 12) & 3;
        if ((cull == 2 && cross < 0.0f) || (cull == 3 && cross > 0.0f))
            continue;

        const nv_2d_rect_t bounds = nv3_clip_bounds(d, 0);
        gfx3d_state_t     *st     = nv3_d3d_state(d, bounds);
        if (!st)
            continue;
        nv_gfx3d_note_target(d, &(nv4_triangle_target_t) { .color_offset = st->color_buffer.offset, .color_pitch = st->color_buffer.pitch, .right = bounds.right, .bottom = bounds.bottom, .color_format = st->color_format == GFX3D_FMT_XRGB8888 ? 7 : 3 });
        const uint32_t control = nv3_pgraph_get(d, NV3_CLIPRECT_CTRL);
        const unsigned rects   = (control & 3) == 3 ? 2 : control & 3;
        if (!rects || (control & 0x10)) {
            nv3_d3d_draw(d, st, v);
            continue;
        }
        for (unsigned i = 0; i < rects; i++) {
            const uint32_t lo = nv3_pgraph_get(d, NV3_CLIPRECT_MIN0 + 8 * i);
            const uint32_t hi = nv3_pgraph_get(d, NV3_CLIPRECT_MAX0 + 8 * i);
            st->clip_left     = MAX(bounds.left, (int) (lo & 0xffff));
            st->clip_top      = MAX(bounds.top, (int) (lo >> 16));
            st->clip_right    = MIN(bounds.right, (int) (hi & 0xffff));
            st->clip_bottom   = MIN(bounds.bottom, (int) (hi >> 16));
            nv3_d3d_draw(d, st, v);
        }
    }
}

static int
nv3_d3d0_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    uint32_t *valid = nv3_pgraph_reg(d, NV3_VALID);

    (void) cls;
    (void) channel;
    (void) subchannel;
    switch (method) {
        case NV3_D3D_TEXTURE_OFFSET:
            *nv3_pgraph_reg(d, NV3_DMA_OFFSET) = data;
            *valid |= 1u << 23;
            return 1;
        case NV3_D3D_TEXTURE_FORMAT:
            *nv3_pgraph_reg(d, NV3_MISC32_0) = data;
            *valid |= 1u << 24;
            return 1;
        case NV3_D3D_FILTER:
            *nv3_pgraph_reg(d, NV3_MISC32_1) = data;
            *valid |= 1u << 25;
            return 1;
        case NV3_D3D_FOG_COLOR:
            *nv3_pgraph_reg(d, NV3_MISC24_0) = data & 0xffffff;
            *valid |= 1u << 27;
            return 1;
        case NV3_D3D_CONFIG:
            *nv3_pgraph_reg(d, NV3_D3D0_CONFIG) = data & 0xf77fbdf3u;
            *valid |= 1u << 26;
            return 1;
        case NV3_D3D_ALPHA:
            *nv3_pgraph_reg(d, NV3_D3D0_ALPHA) = data & 0xfff;
            return 1;
        default:
            break;
    }
    if (method < NV3_D3D_TLVERTEX)
        return 0;

    // A vertex's words, the last of which stores it into its slot and draws.
    const unsigned word = method & 0x1c;
    const unsigned slot = nv3_pgraph_get(d, NV3_TLV_FOG_TRI) & 15;
    const int      size = (int) (nv3_pgraph_get(d, NV3_MISC32_0) >> 28);
    if (word != NV3_D3D_TLVERTEX_SPECULAR && word != NV3_D3D_TLVERTEX_TV)
        *valid &= ~(1u << slot);
    switch (word) {
        case NV3_D3D_TLVERTEX_SPECULAR:
            *nv3_pgraph_reg(d, NV3_TLV_FOG_TRI) = data;
            *valid                              = (*valid & ~NV3_D3D_VALID_TLV) | (1u << 16);
            break;
        case NV3_D3D_TLVERTEX_COLOR:
            *nv3_pgraph_reg(d, NV3_TLV_COLOR) = (nv3_pgraph_get(d, NV3_TLV_COLOR) & 0x80000000u) | (data & 0xffffff) | ((data >> 1) & 0x7f000000u);
            *valid |= 1u << 17;
            break;
        case NV3_D3D_TLVERTEX_SX:
            *nv3_pgraph_reg(d, NV3_TLV_XY) = (nv3_pgraph_get(d, NV3_TLV_XY) & 0xffff0000u) | nv_d3d_xy_fixed(data);
            *valid |= 1u << 21;
            break;
        case NV3_D3D_TLVERTEX_SY:
            *nv3_pgraph_reg(d, NV3_TLV_XY) = (nv3_pgraph_get(d, NV3_TLV_XY) & 0xffff) | (nv_d3d_xy_fixed(data) << 16);
            *valid |= 1u << 20;
            break;
        case NV3_D3D_TLVERTEX_SZ:
            {
                const uint32_t z                  = nv3_d3d_z(data);
                *nv3_pgraph_reg(d, NV3_TLV_Z)     = z & 0xffff;
                *nv3_pgraph_reg(d, NV3_TLV_RHW)   = (nv3_pgraph_get(d, NV3_TLV_RHW) & 0x1ffffff) | (((z >> 16) & 0x7f) << 25);
                *nv3_pgraph_reg(d, NV3_TLV_COLOR) = (nv3_pgraph_get(d, NV3_TLV_COLOR) & 0x7fffffff) | (((z >> 23) & 1) << 31);
                *valid |= 1u << 19;
                break;
            }
        case NV3_D3D_TLVERTEX_RHW:
            *nv3_pgraph_reg(d, NV3_TLV_RHW) = (nv3_pgraph_get(d, NV3_TLV_RHW) & 0xfe000000u) | ((data >> 6) & 0x1ffffff);
            *valid |= 1u << 18;
            break;
        case NV3_D3D_TLVERTEX_TU:
            *nv3_pgraph_reg(d, NV3_TLV_UV) = (nv3_pgraph_get(d, NV3_TLV_UV) & 0xffff0000u) | nv3_d3d_uv(data, size);
            *valid |= 1u << 22;
            break;
        default:
            {
                *nv3_pgraph_reg(d, NV3_TLV_UV) = (nv3_pgraph_get(d, NV3_TLV_UV) & 0xffff) | (nv3_d3d_uv(data, size) << 16);
                const uint32_t fog_tri         = nv3_pgraph_get(d, NV3_TLV_FOG_TRI);
                const uint32_t xy = nv3_pgraph_get(d, NV3_TLV_XY), uv = nv3_pgraph_get(d, NV3_TLV_UV);
                *nv3_pgraph_reg(d, NV3_MISC24_1)                = fog_tri & 0xffffff;
                *nv3_pgraph_reg(d, NV3_VTX_Z + 4 * slot)        = ((fog_tri >> 24) << 16) | nv3_pgraph_get(d, NV3_TLV_Z);
                *nv3_pgraph_reg(d, NV3_VTX_X + 4 * slot)        = (xy & 0xffff) | (uv << 16);
                *nv3_pgraph_reg(d, NV3_VTX_Y + 4 * slot)        = (xy >> 16) | (uv & 0xffff0000u);
                *nv3_pgraph_reg(d, NV3_VTX_X + 4 * (16 + slot)) = nv3_pgraph_get(d, NV3_TLV_RHW);
                *nv3_pgraph_reg(d, NV3_VTX_Y + 4 * (16 + slot)) = nv3_pgraph_get(d, NV3_TLV_COLOR);
                if ((*valid & NV3_D3D_VALID_TLV) == NV3_D3D_VALID_TLV) {
                    *valid &= ~NV3_D3D_VALID_TLV;
                    *valid |= 1u << slot;
                }
                nv3_d3d_triangles(d);
                break;
            }
    }
    return 1;
}

const nv_class_t nv3_d3d0_class = {
    .id     = NV3_CLASS_D3D0,
    .method = nv3_d3d0_method
};
