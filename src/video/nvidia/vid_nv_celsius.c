/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV10 and NV15 Celsius 3D (classes 56h and 96h): the
 *          methods' state, the gfx3d state it translates to, and the
 *          assembly of the primitives it draws through the vertex
 *          pipeline (vid_nv_celsius_xf.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* Texture unit 0 when the combiners read unit 1 alone: its texel is 0. */
static uint8_t              nv10_celsius_zero_texel[4];
static const gfx3d_memory_t nv10_celsius_zero_texture = { nv10_celsius_zero_texel, sizeof(nv10_celsius_zero_texel) };

enum {
    NV10_PRIMITIVE_POINTS         = 1,
    NV10_PRIMITIVE_LINES          = 2,
    NV10_PRIMITIVE_LINE_LOOP      = 3,
    NV10_PRIMITIVE_LINE_STRIP     = 4,
    NV10_PRIMITIVE_TRIANGLES      = 5,
    NV10_PRIMITIVE_TRIANGLE_STRIP = 6,
    NV10_PRIMITIVE_TRIANGLE_FAN   = 7,
    NV10_PRIMITIVE_QUADS          = 8,
    NV10_PRIMITIVE_QUAD_STRIP     = 9,
    NV10_PRIMITIVE_POLYGON        = 10
};

/* TEX_FORMAT wrap modes as Mesa's nv10_state_tex.c sends them: 1 GL_REPEAT, 2 GL_MIRRORED_REPEAT, 3 GL_CLAMP_TO_EDGE,
   4 GL_CLAMP_TO_BORDER and 5 GL_CLAMP, both drawn as clamp to edge: the border colour is not known. */
static gfx3d_wrap_t
nv10_celsius_wrap(unsigned mode)
{
    switch (mode) {
        case 2:
            return GFX3D_WRAP_MIRROR;
        case 3:
        case 4:
        case 5:
            return GFX3D_WRAP_CLAMP;
        default:
            return GFX3D_WRAP_REPEAT;
    }
}

static gfx3d_stencil_op_t
nv10_celsius_stencil_op(uint32_t value)
{
    switch (value) {
        case 0:
            return GFX3D_STENCIL_ZERO;
        case NV10_3D_STENCIL_OP_FAIL_INVERT:
            return GFX3D_STENCIL_INVERT;
        case NV10_3D_STENCIL_OP_FAIL_REPLACE:
            return GFX3D_STENCIL_REPLACE;
        case NV10_3D_STENCIL_OP_FAIL_INCR:
            return GFX3D_STENCIL_INCR_SAT;
        case NV10_3D_STENCIL_OP_FAIL_DECR:
            return GFX3D_STENCIL_DECR_SAT;
        case NV10_3D_STENCIL_OP_FAIL_INCR_WRAP:
            return GFX3D_STENCIL_INCR_WRAP;
        case NV10_3D_STENCIL_OP_FAIL_DECR_WRAP:
            return GFX3D_STENCIL_DECR_WRAP;
        default:
            return GFX3D_STENCIL_KEEP;
    }
}

/* A blend factor as BLEND holds it: zero, one, then the source and destination colors and alphas, as GL lists them,
   and from 0Ch the constant ones, which weigh by BLEND_COLOR; 0Bh, which no GL factor stores, draws as one. */
static gfx3d_blend_t
nv10_celsius_blend(unsigned value)
{
    static const gfx3d_blend_t constant[] = { GFX3D_BLEND_CONST_COLOR, GFX3D_BLEND_INV_CONST_COLOR,
                                              GFX3D_BLEND_CONST_ALPHA, GFX3D_BLEND_INV_CONST_ALPHA };
    if (value >= 12 && value < 16)
        return constant[value - 12];
    return value <= 10 ? (gfx3d_blend_t) value : GFX3D_BLEND_ONE;
}

/* BLEND bits 2:0, the equation, as the BLEND_EQUATION method stores GL's (envytools): 0 subtract, 1 reverse subtract,
   2 add, 3 min, 4 max; 5 and 6, which only a register write stores, as Kelvin's BLEND_EQUATION stores
   FUNC_REVERSE_SUBTRACT_SIGNED and FUNC_ADD_SIGNED (envytools' pgraph_class_kelvin). Returns 0 for code 7. */
static int
nv10_celsius_blend_op(unsigned code, gfx3d_blend_op_t *op)
{
    static const gfx3d_blend_op_t ops[] = { GFX3D_BLEND_OP_SUBTRACT,
                                            GFX3D_BLEND_OP_REVERSE_SUBTRACT,
                                            GFX3D_BLEND_OP_ADD,
                                            GFX3D_BLEND_OP_MIN,
                                            GFX3D_BLEND_OP_MAX,
                                            GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED,
                                            GFX3D_BLEND_OP_ADD_SIGNED };
    if (code >= sizeof(ops) / sizeof(ops[0]))
        return 0;
    *op = ops[code];
    return 1;
}

/* Method values as the bundle and transform mode words hold them: code i for value[i] (envytools'
   pgraph_class_celsius.cc). The state keeps a code no method value has as NV10_CELSIUS_BUNDLE_CODE | code, which
   draws as an unknown value does. */
#define NV10_CELSIUS_NO_VALUE    0xffffu
#define NV10_CELSIUS_BUNDLE_CODE 0x80000000u

typedef struct {
    uint8_t  count;
    uint16_t value[9];
} nv10_celsius_codes_t;

static const nv10_celsius_codes_t nv10_compare_codes = {
    8, { NV10_3D_FUNC_NEVER, NV10_3D_FUNC_NEVER + 1, NV10_3D_FUNC_NEVER + 2, NV10_3D_FUNC_NEVER + 3, NV10_3D_FUNC_NEVER + 4, NV10_3D_FUNC_NEVER + 5, NV10_3D_FUNC_NEVER + 6, NV10_3D_FUNC_NEVER + 7 }
};
static const nv10_celsius_codes_t nv10_stencil_op_codes = {
    9, { NV10_CELSIUS_NO_VALUE, NV10_3D_STENCIL_OP_FAIL_KEEP, 0, NV10_3D_STENCIL_OP_FAIL_REPLACE, NV10_3D_STENCIL_OP_FAIL_INCR, NV10_3D_STENCIL_OP_FAIL_DECR, NV10_3D_STENCIL_OP_FAIL_INVERT, NV10_3D_STENCIL_OP_FAIL_INCR_WRAP, NV10_3D_STENCIL_OP_FAIL_DECR_WRAP }
};
static const nv10_celsius_codes_t nv10_fog_mode_codes = {
    8, { NV10_3D_FOG_MODE_LINEAR, NV10_3D_FOG_MODE_EXP, NV10_CELSIUS_NO_VALUE, NV10_3D_GL_EXP2, NV10_CELSIUS_NO_VALUE, NV10_3D_FOG_MODE_EXP_ABS, NV10_CELSIUS_NO_VALUE, NV10_3D_FOG_MODE_EXP2 }
};
static const nv10_celsius_codes_t nv10_texgen_codes = {
    7, { 0, NV10_3D_TEX_GEN_MODE_EYE_LINEAR, NV10_3D_TEX_GEN_MODE_OBJECT_LINEAR, NV10_3D_TEX_GEN_MODE_SPHERE_MAP, NV10_3D_TEX_GEN_MODE_NORMAL_MAP, NV10_3D_TEX_GEN_MODE_REFLECTION_MAP, NV10_3D_TEX_GEN_MODE_EMBOSS_MAP }
};
static const nv10_celsius_codes_t nv10_shade_codes = {
    2, { NV10_3D_SHADE_MODEL_FLAT, NV10_3D_SHADE_MODEL_FLAT + 1 }
};
static const nv10_celsius_codes_t nv10_polygon_mode_codes = {
    3, { NV10_3D_POLYGON_MODE_FILL, NV10_3D_POLYGON_MODE_POINT, NV10_3D_POLYGON_MODE_LINE }
};
static const nv10_celsius_codes_t nv10_cull_face_codes = {
    4, { NV10_CELSIUS_NO_VALUE, NV10_3D_CULL_FACE_FRONT, NV10_3D_CULL_FACE_BACK, NV10_3D_CULL_FACE_FRONT_AND_BACK }
};
static const nv10_celsius_codes_t nv10_front_face_codes = {
    2, { NV10_3D_FRONT_FACE_CW, NV10_3D_FRONT_FACE_CCW }
};

/* The code of method value `value`, or -1 for a value the list does not have. */
static int
nv10_celsius_code(const nv10_celsius_codes_t *codes, uint32_t value)
{
    for (unsigned i = 0; i < codes->count; i++) {
        if (codes->value[i] != NV10_CELSIUS_NO_VALUE && codes->value[i] == value)
            return (int) i;
    }
    return -1;
}

/* A state value as its code, and back. A value no method stores, the state of a channel no method set, is code 0. */
static uint32_t
nv10_celsius_encode(const nv10_celsius_codes_t *codes, uint32_t value)
{
    const int code = nv10_celsius_code(codes, value);
    return code >= 0 ? (uint32_t) code : (value & NV10_CELSIUS_BUNDLE_CODE) ? value & ~NV10_CELSIUS_BUNDLE_CODE
                                                                            : 0;
}

static uint32_t
nv10_celsius_decode(const nv10_celsius_codes_t *codes, unsigned code)
{
    return code < codes->count && codes->value[code] != NV10_CELSIUS_NO_VALUE ? codes->value[code]
                                                                              : NV10_CELSIUS_BUNDLE_CODE | code;
}

/* A texture unit's registers into `out`, and in `offsets` each level's offset from its first texel, in `bytes` the
   bytes it reads, and in `size` what the pipeline divides its coordinates by: a rectangular texture's rows by their
   power-of-two size, a Morton-ordered one's levels one after another by 1. Returns 0 for a format or size gfx3d
   cannot draw. */
static int
nv10_celsius_texture(const nv10_celsius_texture_t *texture, gfx3d_texture_t *out, uint32_t offsets[GFX3D_MAX_LEVELS],
                     uint64_t *bytes, float size[2])
{
    const unsigned format = (texture->format >> 7) & 31;
    unsigned       block  = 0; /* bytes a 4x4 block of a DXT format */
    gfx3d_texture_reset(out);
    switch (format) {
        case 0:
            out->format = GFX3D_FMT_Y8;
            break;
        case 1: /* the byte as the alpha too: GL_ALPHA and GL_INTENSITY textures */
        case NV10_3D_TEX_FORMAT_FORMAT_I8_RECT:
            out->format = GFX3D_FMT_I8;
            break;
        case 2:
        case NV10_3D_TEX_FORMAT_FORMAT_A1R5G5B5_RECT:
            out->format = GFX3D_FMT_ARGB1555;
            break;
        case 3:
            out->format = GFX3D_FMT_XRGB1555;
            break;
        case 4:
            out->format = GFX3D_FMT_ARGB4444;
            break;
        case 5:
        case NV10_3D_TEX_FORMAT_FORMAT_R5G6B5_RECT:
            out->format = GFX3D_FMT_RGB565;
            break;
        case 6:
        case NV10_3D_TEX_FORMAT_FORMAT_A8R8G8B8_RECT:
            out->format = GFX3D_FMT_ARGB8888;
            break;
        case 7:
            out->format = GFX3D_FMT_XRGB8888;
            break;
        case NV10_3D_TEX_FORMAT_FORMAT_INDEX8:
            /* keyed on the palette colour: nvCalculateColorKey sends TEX_COLOR_KEY as the palette entry's colour */
            out->format    = GFX3D_FMT_CI8;
            out->key_color = 1;
            break;
        case NV10_3D_TEX_FORMAT_FORMAT_DXT1:
            out->format = GFX3D_FMT_DXT1;
            block       = 8;
            break;
        case NV10_3D_TEX_FORMAT_FORMAT_DXT3:
            out->format = GFX3D_FMT_DXT3;
            block       = 16;
            break;
        case NV10_3D_TEX_FORMAT_FORMAT_DXT5:
            out->format = GFX3D_FMT_DXT5;
            block       = 16;
            break;
        default:
            return 0;
    }
    out->log2_width  = (texture->format >> 16) & 15;
    out->log2_height = (texture->format >> 20) & 15;
    if (out->log2_width > 11 || out->log2_height > 11)
        return 0;
    out->wrap_s           = nv10_celsius_wrap((texture->format >> 24) & 7);
    out->wrap_t           = nv10_celsius_wrap((texture->format >> 28) & 7);
    const unsigned minify = (texture->filter >> 24) & 15;
    out->min_filter       = minify == 2 || minify == 4 || minify == 6 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    out->mag_filter       = ((texture->filter >> 28) & 15) == 2 ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    out->mip_filter       = minify >= 5 ? GFX3D_MIP_LINEAR : minify >= 3 ? GFX3D_MIP_NEAREST
                                                                         : GFX3D_MIP_NONE;
    /* TEX_FILTER bits 12:0, signed, in 256ths of a level: nvTranslateLODBias sends round(bias x 256) */
    out->lod_bias = (float) ((int32_t) (texture->filter << 19) >> 19) / 256.0f;
    /* TEX_ENABLE bits 3:0 (rnndb's CULL) 3: the texels TEX_COLOR_KEY matches are not drawn, which
       nvSetCelsiusTextureState writes for D3DRS_COLORKEYENABLE */
    if ((texture->control_a & 15) == NV10_CELSIUS_TEXTURE_KEY_KILL)
        nv_texture_key(out, texture->color_key);
    const unsigned texel = gfx3d_bytes_per_pixel(out->format);
    size[0] = size[1] = 1.0f;
    if (format >= NV10_3D_TEX_FORMAT_FORMAT_A1R5G5B5_RECT) {
        const unsigned pitch = texture->control_b >> 16;
        out->clamp_width     = texture->size >> 16;
        out->clamp_height    = texture->size & 0xffff;
        out->log2_width = out->log2_height = 0;
        while ((1u << out->log2_width) < out->clamp_width)
            out->log2_width++;
        while ((1u << out->log2_height) < out->clamp_height)
            out->log2_height++;
        out->level_pitch[0] = pitch / texel;
        offsets[0]          = 0;
        if (!out->clamp_width || !out->clamp_height || pitch % texel || out->level_pitch[0] < out->clamp_width)
            return 0;
        *bytes  = (uint64_t) (out->clamp_height - 1) * pitch + out->clamp_width * texel;
        size[0] = (float) (1u << out->log2_width);
        size[1] = (float) (1u << out->log2_height);
        return 1;
    }
    // DXT levels are rows of 4x4 blocks; the others are Morton-ordered.
    out->layout = block ? GFX3D_LAYOUT_ROWS : GFX3D_LAYOUT_COMPACT_MORTON;
    // TEX_FORMAT bits 15:12 hold the level count stored; MAX_LOD in TEX_ENABLE bounds the levels sampled.
    const unsigned stored = MIN(MAX(1u, (texture->format >> 12) & 15), 1 + MAX(out->log2_width, out->log2_height));
    out->levels           = MIN(stored, 1 + ((texture->control_a >> 14) & 15));
    uint32_t chain = 0, used = 0;
    for (unsigned level = 0; level < stored; level++) {
        const unsigned width  = out->log2_width - MIN(out->log2_width, level);
        const unsigned height = out->log2_height - MIN(out->log2_height, level);
        if (level < out->levels)
            offsets[level] = chain;
        if (block)
            chain += (((1u << width) + 3) >> 2) * (((1u << height) + 3) >> 2) * block;
        else
            chain += (1u << (width + height)) * texel;
        if (level < out->levels)
            used = chain;
    }
    *bytes = used;
    /* TEX_ENABLE MIN_LOD (29:26; D3DSAMP_MAXMIPLEVEL, GL_TEXTURE_MIN_LOD), at most the last level: the level of detail
       held to at least it before the magnify filter is chosen, as GL_TEXTURE_MIN_LOD holds it, so no finer level is
       sampled and the minify filter samples that one */
    out->min_lod = (float) MIN((texture->control_a >> 26) & 15, out->levels - 1);
    if (texture->format & NV10_3D_TEX_FORMAT_CUBE_MAP) {
        /* six faces in OpenGL's and Direct3D's order, +X, -X, +Y, -Y, +Z, -Z, each with its stored chain at 128-byte
           alignment (Bochs) */
        const uint32_t face = (chain + 127) & ~127u;
        out->cube           = 1;
        for (unsigned f = 0; f < GFX3D_CUBE_FACES; f++)
            out->face_offset[f] = f * face;
        *bytes = (uint64_t) (GFX3D_CUBE_FACES - 1) * face + used;
    }
    return 1;
}

/* Reads an INDEX8 texture's palette: 256 A8R8G8B8 entries at TEX_PALETTE bits 31:6 in DMA A, or in DMA B with bit 0
   set, where nvSetCelsiusTexturePalette points it. Returns 0 when the DMA object does not cover them. */
static int
nv10_celsius_palette(nv_t *d, unsigned subchannel, const nv10_celsius_texture_t *texture, uint32_t palette[256])
{
    uint8_t bytes[1024];
    if (!nv_target_read(d, subchannel, (texture->palette & 1) ? 2 : 1, texture->palette & ~0x3fu, bytes, sizeof(bytes)))
        return 0;
    for (unsigned i = 0; i < 256; i++)
        palette[i] = bytes[4 * i] | bytes[4 * i + 1] << 8 | bytes[4 * i + 2] << 16 | (uint32_t) bytes[4 * i + 3] << 24;
    return 1;
}

/* A window clip edge, the 12-bit signed field in bits 11:0: pixel 2048 + edge in the chip doc's window space
   (envytools compares the fields signed). */
static int
nv10_celsius_window_edge(uint32_t field)
{
    return ((int) (field & 0xfff) ^ 0x800) - 0x800;
}

/* The eight window clip rectangles as gfx3d's: each covers its edges, and all include their pixels (VIEWPORT_CLIP_MODE
   0) or exclude them (1). gfx3d clips with all eight (GFX3D_MAX_CLIP_RECTS); equal rectangles clip as one. */
static void
nv10_celsius_window_clip(const nv10_celsius_t *celsius, gfx3d_state_t *st)
{
    st->clip_rects = 0;
    for (unsigned i = 0; i < 8; i++) {
        const uint32_t          horiz = celsius->viewport_clip[0][i], vert = celsius->viewport_clip[1][i];
        const gfx3d_clip_rect_t rect = {
            2048 + nv10_celsius_window_edge(horiz), 2048 + nv10_celsius_window_edge(vert),
            2049 + nv10_celsius_window_edge(horiz >> 16), 2049 + nv10_celsius_window_edge(vert >> 16),
            (int) celsius->viewport_clip_mode
        };
        unsigned same = 0;
        while (same < st->clip_rects && memcmp(&st->clip_rect[same], &rect, sizeof(rect)))
            same++;
        if (same == st->clip_rects && st->clip_rects < GFX3D_MAX_CLIP_RECTS)
            st->clip_rect[st->clip_rects++] = rect;
    }
}

/* BLEND[15:12], the low nibble of OpenGL's logic op (CLEAR 1500h to SET 150Fh), as gfx3d's raster operation of S and
   D: bit 3 - (2s + d) of the nibble is the result for source bit s and destination bit d (AND 1, COPY 3, NOOP 5), and
   gfx3d_rop3's bit is (p << 2 | s << 1 | d), the same for either p. */
static uint8_t
nv15_celsius_logic_rop(unsigned op)
{
    uint8_t rop = 0;
    for (unsigned sd = 0; sd < 4; sd++)
        if (op & (8u >> sd))
            rop |= (uint8_t) (0x11u << sd);
    return rop;
}

/* Translates the Celsius state into the gfx3d state of draws to a surface of SURFACE_FORMAT color format
   `color_format` with a depth of `depth_bits`, the textures bound that `units` has a bit for. Returns 0 for a state
   that draws nothing gfx3d can; a texture it cannot draw leaves texture_ok clear. */
int
nv10_celsius_translate(const nv10_celsius_raster_t *raster, uint32_t color_format, unsigned depth_bits, unsigned units,
                       nv10_celsius_draw_t *draw)
{
    gfx3d_state_t *st = &draw->state;
    uint32_t       kept;
    gfx3d_state_reset(st);
    if (!nv_target_color_format(color_format, &st->color_format, &kept))
        return 0;
    st->depth_test  = raster->depth_enable != 0;
    st->depth_write = st->depth_test && raster->depth_write;
    st->depth_func  = (gfx3d_compare_t) (raster->depth_func & 7);
    st->depth_bits  = depth_bits;
    st->depth_shift = depth_bits == 24 ? 8 : 0;
    /* CONFIG bit 16, the W buffer, which 30.82's Direct3D sends for D3DZB_USEW: the depth is 1/RHW as 54h's CONTROL
       bit 23 makes it, the same CONFIG_A bit. FLOAT Z (bit 12) goes in fixed point too, as there. */
    st->depth_source = (raster->config & NV10_CELSIUS_CONFIG_W_BUFFER) ? GFX3D_DEPTH_W_FIXED : GFX3D_DEPTH_Z;
    if (depth_bits == 24 && (raster->raster_enables & NV10_CELSIUS_STENCIL_ENABLE)) {
        st->stencil_test       = 1;
        st->stencil_write_mask = raster->stencil[0];
        st->stencil_func       = (gfx3d_compare_t) (raster->stencil[1] & 7);
        st->stencil_ref        = raster->stencil[2];
        st->stencil_mask       = raster->stencil[3];
        st->stencil_fail       = nv10_celsius_stencil_op(raster->stencil[4]);
        st->stencil_depth_fail = nv10_celsius_stencil_op(raster->stencil[5]);
        st->stencil_pass       = nv10_celsius_stencil_op(raster->stencil[6]);
    }
    st->alpha_test = raster->alpha_enable != 0;
    st->alpha_func = (gfx3d_compare_t) (raster->alpha_func & 7);
    st->alpha_ref  = raster->alpha_ref;
    /* NV15's logic op replaces the blend, as OpenGL orders them; the dither stays before it */
    if (raster->blend & NV15_CELSIUS_LOGIC_OP_ENABLE)
        st->rop = nv15_celsius_logic_rop((raster->blend >> NV15_CELSIUS_LOGIC_OP_SHIFT) & 15);
    else if (raster->blend & NV10_CELSIUS_BLEND_ENABLE) {
        st->blend = 1;
        if (!nv10_celsius_blend_op(raster->blend & 7, &st->blend_op))
            return 0;
    }
    st->blend_src   = nv10_celsius_blend((raster->blend >> 4) & 15);
    st->blend_dst   = nv10_celsius_blend((raster->blend >> 8) & 15);
    st->blend_color = raster->blend_color;
    st->dither      = raster->dither != 0;
    /* LINE_SMOOTH and POLYGON_SMOOTH as OpenGL's, by gfx3d's coverage; POINT_SMOOTH not, as Direct3D sends
       POINTSPRITEENABLE to it */
    st->smooth   = ((raster->raster_enables & NV10_CELSIUS_LINE_SMOOTH_ENABLE) ? GFX3D_SMOOTH_LINES : 0) | ((raster->raster_enables & NV10_CELSIUS_POLYGON_SMOOTH_ENABLE) ? GFX3D_SMOOTH_POLYGONS : 0);
    st->specular = raster->specular != 0;
    for (unsigned unit = 0; unit < 2; unit++) {
        draw->texture_size[unit][0] = draw->texture_size[unit][1] = 1.0f;
        draw->texture_ok[unit]                                    = (units & (1u << unit)) && nv10_celsius_texture(&raster->texture[unit], &st->texture[unit], draw->texture_offset[unit], &draw->texture_bytes[unit], draw->texture_size[unit]);
    }
    st->fog_color = ((raster->fog_color & 255) << 16) | (raster->fog_color & 0xff00) | ((raster->fog_color >> 16) & 255);
    st->fog       = raster->fog_enable && !raster->combiner.enabled;
    if (raster->combiner.enabled) {
        st->register_combine = 1;
        nv10_combiner_decode(&raster->combiner, &st->register_combiner);
        st->specular = 0;
        st->textures = (units & 2) ? 2 : (units & 1);
        if ((units & 2) && !(units & 1)) {
            /* the combiner sees zero for the disabled unit, and texture 1 keeps its own slot */
            st->texture[0].format = GFX3D_FMT_ARGB8888;
            st->texture[0].memory = &nv10_celsius_zero_texture;
        }
    } else {
        st->textures = units & 1;
    }
    /* COLOR_MASK's A, R, G and B bytes, each enabling its channel's bits in the pixel */
    const uint32_t channels = ((raster->color_mask & 0x1000000) ? 0xff000000 : 0) | ((raster->color_mask & 0x10000) ? 0x00ff0000 : 0) | ((raster->color_mask & 0x100) ? 0x0000ff00 : 0) | ((raster->color_mask & 1) ? 0x000000ff : 0);
    st->color_write_mask    = gfx3d_bytes_per_pixel(st->color_format) < 4 ? gfx3d_pack_color(st->color_format, channels) : channels & ~kept;
    return 1;
}

/* The channel's gfx3d state for a draw to `target`: translated again when a method or what it was translated for
   changed, and pointed at the target's surfaces and texels, those of DMA textures fetched for it; the window its
   vertices reach and what its textures read with it. NULL when it cannot draw there. */
static const gfx3d_state_t *
nv10_celsius_state(nv_t *d, nv10_celsius_t *celsius, const nv4_triangle_target_t *target,
                   nv10_celsius_window_t *window, nv_gfx3d_texels_t *texels)
{
    nv10_celsius_draw_t *draw  = &celsius->draw;
    const unsigned       units = (target->texture_bytes[0] ? 1 : 0) | (target->texture_bytes[1] ? 2 : 0);
    if (!draw->current || draw->color_format != target->color_format || draw->depth_bits != target->depth_bits || draw->units != units) {
        draw->drawable     = nv10_celsius_translate(&celsius->raster, target->color_format, target->depth_bits, units, draw);
        draw->color_format = target->color_format;
        draw->depth_bits   = target->depth_bits;
        draw->units        = units;
        draw->current      = 1;
    }
    if (!draw->drawable)
        return NULL;
    gfx3d_state_t *st = &draw->state;
    nv_target_buffers(target, st);
    nv10_celsius_window_clip(celsius, st);
    memset(texels, 0, sizeof(*texels));
    texels->apart = 1;
    for (unsigned unit = 0; unit < 2; unit++) {
        gfx3d_texture_t *texture      = &st->texture[unit];
        window->texture_size[unit][0] = draw->texture_size[unit][0];
        window->texture_size[unit][1] = draw->texture_size[unit][1];
        window->cube[unit]            = (units & (1u << unit)) && texture->cube;
        if (!(units & (1u << unit)))
            continue;
        if (!draw->texture_ok[unit] || draw->texture_bytes[unit] > target->texture_bytes[unit])
            return NULL;
        const int      dma  = target->texture_dma[unit] != 0;
        const uint32_t base = dma ? 0 : target->texture_offset[unit];
        for (unsigned level = 0; level < texture->levels; level++)
            texture->level_offset[level] = base + draw->texture_offset[unit][level];
        texture->memory    = NULL;
        texture->memory_id = 0;
        texture->palette   = texture->format == GFX3D_FMT_CI8 ? draw->palette[unit] : NULL;
        if (dma) {
            texture->memory = nv_dma_texture(d, unit, target->texture_dma[unit], target->texture_offset[unit],
                                             draw->texture_bytes[unit], &texture->memory_id);
            if (!texture->memory)
                return NULL;
            texels->apart = 0;
        } else if (texture->layout != GFX3D_LAYOUT_COMPACT_MORTON) {
            texels->apart = 0;
        } else {
            texels->range[texels->count][0] = texture->level_offset[0];
            texels->range[texels->count][1] = (uint64_t) texture->level_offset[0] + draw->texture_bytes[unit];
            texels->count++;
        }
    }
    window->clip[0]   = target->left;
    window->clip[1]   = target->top;
    window->clip[2]   = target->right;
    window->clip[3]   = target->bottom;
    window->depth_max = target->depth_bits == 16 ? 65535.0f : 16777215.0f;
    return st;
}

static int
nv10_graph_draw_primitive(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                          const nv10_celsius_vertex_t *vertices, unsigned count)
{
    const nv10_celsius_raster_t *raster      = &celsius->raster;
    const unsigned               format      = (nv_surface_formats(d) >> 8) & 15;
    const unsigned               color_bytes = nv_target_pixel_bytes(format);
    // NV10 and NV15 derive depth precision from the color surface format.
    const unsigned        zeta_bytes  = nv_target_zeta_bytes(format);
    const unsigned        depth_bits  = zeta_bytes == 2 ? 16 : 24;
    const int             stencil     = depth_bits == 24 && (raster->raster_enables & NV10_CELSIUS_STENCIL_ENABLE);
    const unsigned        depth_bytes = (raster->depth_enable || stencil) ? zeta_bytes : 0;
    nv4_triangle_target_t target;
    if (!nv_target_surfaces(d, nv_surface_type(d) & 3, color_bytes, depth_bytes, celsius->target_clip, &target))
        return 1;

    target.depth_bits   = depth_bits;
    target.dma_textures = 1;
    for (unsigned unit = 0; unit < 2; unit++) {
        const nv10_celsius_texture_t *texture = &raster->texture[unit];
        if (!(texture->control_a & 0x40000000))
            continue;
        /* The bundle keeps bit 1 of the method's one-hot DMA selector. */
        const unsigned binding = (texture->format & 2) ? 2 : 1;
        if (!nv_target_texture(d, subchannel, unit, binding, texture->offset, &target) || (((texture->format >> 7) & 31) == NV10_3D_TEX_FORMAT_FORMAT_INDEX8 && !nv10_celsius_palette(d, subchannel, texture, celsius->draw.palette[unit]))) {
            if (d->trace_errors && !d->trace_method_blocked)
                pclog("NV10 CELSIUS TEXTURE unit=%u format=%08x offset=%08x context_c=%08x\n",
                      unit, texture->format, texture->offset, nv_pgraph_object(d, subchannel)[2]);
            return 0;
        }
    }

    nv_gfx3d_note_target(d, &target);
    nv10_celsius_window_t    window;
    nv_gfx3d_texels_t        texels;
    nv10_celsius_primitive_t primitive;
    const int                batches = nv_gfx3d_celsius_begin(d, target.texture_dma[0] || target.texture_dma[1]);
    const gfx3d_state_t     *state   = nv10_celsius_state(d, celsius, &target, &window, &texels);
    if (!state) {
        if (d->trace_errors && !d->trace_method_blocked)
            pclog("NV10 CELSIUS RASTER format=%x texture_formats=%08x,%08x blend=%08x\n",
                  format, raster->texture[0].format, raster->texture[1].format, raster->blend);
        return 0;
    }
    nv10_celsius_transform(raster, &window, vertices, count, &primitive);
    celsius->draw.state.depth_bias       = primitive.depth_bias;
    celsius->draw.state.depth_slope_bias = primitive.depth_slope_bias;
    celsius->draw.state.depth_slope      = primitive.depth_slope;
    const uint64_t pixels                = nv_gfx3d_celsius(d, batches, state, &texels, &primitive);
    if (d->trace && d->trace_celsius_draws++ < 8) {
        pclog("NV10 CELSIUS DRAW pixels=%llu color=%08x scanout=%08x clip=%d,%d,%d,%d\n", (unsigned long long) pixels,
              target.color_offset, d->pcrtc_start, target.left, target.top, target.right, target.bottom);
    }
    return 1;
}

static int
nv10_graph_submit_quad(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                       const nv10_celsius_vertex_t *vertex)
{
    nv10_celsius_vertex_t *quad      = celsius->open.assembly;
    quad[celsius->open.vertex_count] = *vertex;
    if (celsius->open.vertex_count < 3) {
        celsius->open.vertex_count++;
        return 1;
    }

    /* Two triangles that share the quad's diagonal, which LINE and POINT polygon modes do not draw. */
    const int             strip     = celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP;
    nv10_celsius_vertex_t first[3]  = { quad[0], quad[1], quad[strip ? 3 : 2] };
    nv10_celsius_vertex_t second[3] = { quad[0], first[2], quad[strip ? 2 : 3] };
    first[2].edge = second[0].edge = 0;
    if (!nv10_graph_draw_primitive(d, subchannel, celsius, first, 3) || !nv10_graph_draw_primitive(d, subchannel, celsius, second, 3))
        return 0;

    if (strip) {
        quad[0] = quad[2];
        quad[1] = quad[3];
    }
    celsius->open.vertex_count = strip ? 2 : 0;
    return 1;
}

/* Draws the fan triangle of a POLYGON held in assembly[0..2]. LINE and POINT polygon modes draw only the polygon's
   own edges: the one from the first vertex on the first triangle, the closing one on the `last`. */
static int
nv10_graph_polygon_triangle(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, int last)
{
    nv10_celsius_vertex_t fan[3] = { celsius->open.assembly[0], celsius->open.assembly[1], celsius->open.assembly[2] };
    if (celsius->open.odd_triangle)
        fan[0].edge = 0;
    if (!last)
        fan[2].edge = 0;
    celsius->open.odd_triangle = 1;
    return nv10_graph_draw_primitive(d, subchannel, celsius, fan, 3);
}

/* A POLYGON vertex: the polygon is a fan from its first vertex, each triangle drawn once the next vertex or END shows
   whether it is the last. */
static int
nv10_graph_polygon_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, const nv10_celsius_vertex_t *vertex)
{
    if (celsius->open.vertex_count == 3) {
        if (!nv10_graph_polygon_triangle(d, subchannel, celsius, 0))
            return 0;
        celsius->open.assembly[1]  = celsius->open.assembly[2];
        celsius->open.vertex_count = 2;
    }
    celsius->open.assembly[celsius->open.vertex_count++] = *vertex;
    return 1;
}

static int
nv10_graph_submit_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                         const nv10_celsius_vertex_t *vertex)
{
    if (!celsius->primitive)
        return 1;
    if (celsius->primitive == NV10_PRIMITIVE_POLYGON)
        return nv10_graph_polygon_vertex(d, subchannel, celsius, vertex);
    if (celsius->primitive == NV10_PRIMITIVE_POINTS) {
        celsius->open.assembly[0] = *vertex;
        return nv10_graph_draw_primitive(d, subchannel, celsius, celsius->open.assembly, 1);
    }
    if (celsius->primitive == NV10_PRIMITIVE_LINE_LOOP) {
        if (!celsius->open.vertex_count) {
            /* Keep the first vertex for the edge emitted by END. */
            celsius->open.assembly[2]  = *vertex;
            celsius->open.vertex_count = 1;
        } else {
            celsius->open.assembly[1] = *vertex;
            if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->open.assembly, 2))
                return 0;
            celsius->open.vertex_count = 2;
        }
        celsius->open.assembly[0] = *vertex;
        return 1;
    }
    if (celsius->primitive == NV10_PRIMITIVE_QUADS || celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP)
        return nv10_graph_submit_quad(d, subchannel, celsius, vertex);
    const int      line_strip                          = celsius->primitive == NV10_PRIMITIVE_LINE_STRIP;
    const unsigned count                               = (line_strip || celsius->primitive == NV10_PRIMITIVE_LINES) ? 2 : 3;
    celsius->open.assembly[celsius->open.vertex_count] = *vertex;
    if (celsius->open.vertex_count < count - 1) {
        celsius->open.vertex_count++;
        return 1;
    }
    if (count == 2) {
        if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->open.assembly, count))
            return 0;
        if (line_strip)
            celsius->open.assembly[0] = *vertex;
        else
            celsius->open.vertex_count = 0;
        return 1;
    }

    const int swap = celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP && celsius->open.odd_triangle;
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->open.assembly[0];
        celsius->open.assembly[0]         = celsius->open.assembly[1];
        celsius->open.assembly[1]         = first;
    }
    const int drawn = nv10_graph_draw_primitive(d, subchannel, celsius, celsius->open.assembly, count);
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->open.assembly[0];
        celsius->open.assembly[0]         = celsius->open.assembly[1];
        celsius->open.assembly[1]         = first;
    }
    if (!drawn)
        return 0;

    if (celsius->primitive == NV10_PRIMITIVE_TRIANGLES) {
        celsius->open.vertex_count = 0;
    } else {
        if (celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP) {
            celsius->open.assembly[0] = celsius->open.assembly[1];
            celsius->open.odd_triangle ^= 1;
        }
        celsius->open.assembly[1] = *vertex;
    }
    return 1;
}

static int
nv10_graph_celsius_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, unsigned component,
                          unsigned last_component, uint32_t data)
{
    celsius->vertex.position[component] = data;
    if (component != last_component)
        return 1;
    if (last_component == 2)
        celsius->vertex.position[3] = 0x3f800000;
    return nv10_graph_submit_vertex(d, subchannel, celsius, &celsius->vertex);
}

/* `fields` fields of `field_bytes` bytes at `offset` in vertex DMA object `dma`, into `result`; from system memory they
   take the bus as one transfer. 0 when the object does not cover them. */
static int
nv10_graph_vertex_read(nv_t *d, const nv_dma_t *dma, uint64_t offset,
                       unsigned fields, unsigned field_bytes, uint32_t *result)
{
    if (dma->target && !(dma->flags & 0x2000)) {
        // Vertex offsets in paged PCI objects already include the initial page offset.
        const unsigned adjust = dma->flags >> 20;
        if (offset < adjust)
            return 0;
        offset -= adjust;
    }
    const unsigned bytes       = fields * field_bytes;
    const unsigned field_shift = field_bytes == 4 ? 2 : 1;
    memset(result, 0, fields * sizeof(*result));
    for (unsigned i = 0; i < bytes;) {
        uint32_t address;
        unsigned length = nv_dma_span(d, dma, offset + i, 0, &address);
        if (!length)
            return 0;
        if (length > bytes - i)
            length = bytes - i;
        const uint8_t *memory = dma->target ? nv_dma_system_ptr(d, address, length) : NULL;
        if (!dma->target)
            nv_gfx3d_sync(d, address, length);
        else if (!memory && nv_gfx3d_deferred(d))
            nv_gfx3d_finish(d);
        for (unsigned lane = 0; lane < length; lane++) {
            const uint32_t value = memory ? memory[lane] : dma->target ? nv_dma_bus_readb(d, address + lane)
                                                                       : nv_pfb_graph_readb(d, address + lane);
            const unsigned byte  = i + lane;
            result[byte >> field_shift] |= value << ((byte & (field_bytes - 1)) * 8);
        }
        i += length;
    }
    nv_bus_master(d, dma->target, bytes);
    return 1;
}

/* A colour byte as PIPE holds it, a float of byte / 255 (envytools' pgraph_idx_ubyte_to_float). */
static uint32_t
nv10_celsius_byte_float(unsigned byte)
{
    const float value = byte / 255.0f;
    uint32_t    bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/* The secondary colour's fourth component is the vertex fog: PIPE keeps the two in one word, 442Ch, which
   VERTEX_FOG_1F and the fourth component of VERTEX_COL2_4F and _4UB write alike (envytools' MthdCelsiusVtxAttrFloat
   and MthdCelsiusVtxAttrUByte, celsius_pipe_vtx[11]). Direct3D's fog rides in the specular alpha so. The colour keeps
   its three bytes. */
static void
nv10_celsius_secondary(nv10_celsius_vertex_t *vertex, uint32_t bytes)
{
    vertex->secondary = bytes & 0xffffffu;
    vertex->fog       = nv10_celsius_byte_float(bytes >> 24);
}

static unsigned
nv10_vertex_color_byte(uint32_t data)
{
    float scalar;
    memcpy(&scalar, &data, sizeof(scalar));
    return scalar >= 1 ? 255 : scalar > 0 ? (unsigned) (scalar * 255 + 0.5f)
                                          : 0;
}

static void
nv10_graph_vertex_attribute(nv10_celsius_vertex_t *vertex, unsigned attr, unsigned type, unsigned fields,
                            uint32_t value[4])
{
    if (type == 0 || type == 4) {
        uint32_t color = value[0];
        if (type == 0)
            color = (color & 0xff00ff00u) | ((color & 255) << 16) | ((color >> 16) & 255);
        if (attr == 1)
            vertex->color = color;
        else
            nv10_celsius_secondary(vertex, color);
        return;
    }
    if (type == 1) {
        for (unsigned component = 0; component < fields; component++) {
            const int16_t integer    = value[component];
            const float   normalized = integer == INT16_MIN ? -1.0f : integer / 32767.0f;
            memcpy(&value[component], &normalized, sizeof(normalized));
        }
    }
    switch (attr) {
        case 0:
            memcpy(vertex->position, value, sizeof(vertex->position));
            break;
        case 1:
        case 2:
            {
                uint32_t color = 0;
                for (unsigned component = 0; component < 4; component++)
                    color |= nv10_vertex_color_byte(value[component]) << (component * 8);
                if (attr == 1)
                    vertex->color = color;
                else {
                    vertex->secondary = color & 0xffffffu;
                    if (fields == 4)
                        vertex->fog = value[3];
                }
                break;
            }
        case 3:
        case 4:
            memcpy(vertex->texture[attr - 3], value, sizeof(vertex->texture[0]));
            break;
        case 5:
            memcpy(vertex->normal, value, sizeof(vertex->normal));
            break;
        case 6:
            vertex->weight = value[0];
            break;
        case 7:
            vertex->fog = value[0];
            break;
    }
}

static int
nv10_graph_fetch_vertex(nv_t *d, const nv10_celsius_t *celsius, uint32_t index, nv10_celsius_vertex_t *vertex)
{
    nv_dma_t dma;
    if (!nv_dma_load(d, celsius->vertex_dma, &dma))
        return 0;

    *vertex = celsius->vertex;
    for (unsigned attr = 0; attr < 8; attr++) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type   = format & 7;
        if (!fields)
            continue;

        const uint64_t offset   = celsius->vertex_offset[attr] + (uint64_t) index * ((format >> 8) & 0xfc);
        uint32_t       value[4] = { 0, 0, 0, 0x3f800000 };
        if (fields > 4)
            return 0;
        if (type == 0 || type == 4) {
            if ((attr != 1 && attr != 2) || !nv10_graph_vertex_read(d, &dma, offset, 1, 4, value))
                return 0;
        } else {
            if (type != 1 && type != 2)
                return 0;
            if (!nv10_graph_vertex_read(d, &dma, offset, fields, type == 1 ? 2 : 4, value))
                return 0;
        }
        nv10_graph_vertex_attribute(vertex, attr, type, fields, value);
    }
    return 1;
}

/* Array vertex `index` into the primitive: 0 only where the model cannot draw the primitive. A vertex the arrays
   cannot give (no vertex DMA object, a format the class lacks, a fetch outside the object), or one outside a primitive,
   is taken and draws nothing: envytools leaves such draws untested, and NVIDIA's drivers set the arrays up first. */
static int
nv10_celsius_array_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, uint32_t index)
{
    nv10_celsius_vertex_t vertex;
    if (!celsius->primitive || !nv10_graph_fetch_vertex(d, celsius, index, &vertex))
        return 1;
    return nv10_graph_submit_vertex(d, subchannel, celsius, &vertex);
}

/* An inline vertex word. Outside a primitive, or without a vertex layout the inline stream can carry, it is taken and
   draws nothing, as an array vertex the arrays cannot give. */
static int
nv10_graph_celsius_inline(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, uint32_t data)
{
    const unsigned count = celsius->inline_vertex_words;
    if (!celsius->primitive || !count || celsius->open.inline_words >= count)
        return 1;
    celsius->open.inline_data[celsius->open.inline_words] = data;
    if (celsius->open.inline_words + 1 < count) {
        celsius->open.inline_words++;
        return 1;
    }

    // The inline stream serializes enabled attributes from fog down to position.
    nv10_celsius_vertex_t vertex = celsius->vertex;
    unsigned              word   = 0;
    for (int attr = 7; attr >= 0; attr--) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type   = format & 7;
        if (!fields)
            continue;
        uint32_t value[4] = { 0, 0, 0, 0x3f800000 };
        if (type == 0 || type == 4) {
            value[0] = celsius->open.inline_data[word++];
        } else if (type == 1) {
            for (unsigned field = 0; field < fields; field++)
                value[field] = (celsius->open.inline_data[word + field / 2] >> ((field & 1) * 16)) & 0xffff;
            word += (fields + 1) / 2;
        } else {
            for (unsigned field = 0; field < fields; field++)
                value[field] = celsius->open.inline_data[word++];
        }
        nv10_graph_vertex_attribute(&vertex, attr, type, fields, value);
    }
    if (!nv10_graph_submit_vertex(d, subchannel, celsius, &vertex))
        return 0;
    celsius->open.inline_words = 0;
    return 1;
}

static void
nv10_celsius_vertex_layout(nv10_celsius_t *celsius)
{
    unsigned last         = 0;
    unsigned words        = 0;
    int      inline_valid = 1;
    uint32_t components   = 0;
    for (unsigned attr = 0; attr < 8; ++attr) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned count  = (format >> 4) & 7;
        if (!count)
            continue;
        last = attr;
        components |= count << (attr * 4);
        switch (format & 7) {
            case 0:
            case 4:
                inline_valid &= attr == 1 || attr == 2;
                words++;
                break;
            case 1:
                words += (count + 1) / 2;
                break;
            case 2:
                words += count;
                break;
            default:
                inline_valid = 0;
                break;
        }
        inline_valid &= count <= 4;
    }
    celsius->inline_vertex_words    = inline_valid ? words : 0;
    celsius->pipe_vertex_state      = (celsius->pipe_vertex_state & ~0x1f1fu) | last;
    celsius->pipe_vertex_components = components;
}

/* A GL value no Celsius code stands for: the method warns 1 (envytools' pgraph_class_celsius.cc). */
#define NV10_CELSIUS_UNKNOWN 0xffu

/* BLEND_FUNC's GL factor as BLEND's 4-bit code. */
static unsigned
nv10_celsius_blend_factor(uint32_t value)
{
    if (value <= 1)
        return value;
    if (value >= NV10_3D_BLEND_FUNC_SRC_SRC_COLOR && value <= NV10_3D_BLEND_FUNC_SRC_SRC_ALPHA_SATURATE)
        return value - NV10_3D_BLEND_FUNC_SRC_SRC_COLOR + 2;
    if (value >= NV10_3D_BLEND_FUNC_SRC_CONSTANT_COLOR && value <= NV10_3D_BLEND_FUNC_SRC_ONE_MINUS_CONSTANT_ALPHA)
        return value - NV10_3D_BLEND_FUNC_SRC_CONSTANT_COLOR + 12;
    return NV10_CELSIUS_UNKNOWN;
}

/* BLEND_EQUATION's GL equation as BLEND's code in bits 2:0: FUNC_ADD 2, MIN 3, MAX 4, SUBTRACT 0, REVERSE_SUBTRACT 1. */
static unsigned
nv10_celsius_blend_equation(uint32_t value)
{
    static const uint8_t equations[] = { NV10_CELSIUS_BLEND_ADD, 3, 4, NV10_CELSIUS_UNKNOWN, 0, 1 };
    const uint32_t       index       = value - NV10_3D_BLEND_EQUATION_FUNC_ADD;
    return index < sizeof(equations) ? equations[index] : NV10_CELSIUS_UNKNOWN;
}

static uint32_t *
nv10_celsius_texture_word(nv10_celsius_texture_t *texture, unsigned word, uint32_t *mask)
{
    static const struct {
        size_t   offset;
        uint32_t mask;
    } registers[] = {
        { offsetof(nv10_celsius_texture_t, offset),    0xffffffffu },
        { offsetof(nv10_celsius_texture_t, palette),   0xffffffc1u },
        { offsetof(nv10_celsius_texture_t, format),    0xffffffd6u },
        { offsetof(nv10_celsius_texture_t, control_a), 0x7fffffffu },
        { offsetof(nv10_celsius_texture_t, control_b), 0xffff0000u },
        { offsetof(nv10_celsius_texture_t, control_c), 0xffffffffu },
        { offsetof(nv10_celsius_texture_t, size),      0x07ff07ffu },
        { offsetof(nv10_celsius_texture_t, filter),    0x77001fffu },
    };

    *mask = registers[word].mask;
    return (uint32_t *) ((char *) texture + registers[word].offset);
}

/* Whether a texture method, bundle word `word` in nv10_celsius_texture_word's order, takes `data`; another value is a
   data error (envytools' hwtest, the is_valid_val of MthdCelsiusTexOffset to TexPalette). TEX_FORMAT takes DMA A or
   B, origin fields (4:3, 6:5) 1 or 2, a code below 19h but 0Dh (19h-1Ch are class 99h's), 1-12 levels, sides to 2048
   and wraps 1-5: a cube map square, to 1024 and to 512 in codes 6, 7, 0Bh, 0Eh and 0Fh; a rectangle code no cube map,
   clamp to edge and one level. TEX_NPOT_PITCH takes a pitch and no low half, TEX_NPOT_SIZE an even width and sides
   1-2047, TEX_FILTER no bits 23:13, minify 1-6 and magnify 1-2. */
static int
nv10_celsius_texture_valid(unsigned word, uint32_t data)
{
    const unsigned code = (data >> 7) & 31, levels = (data >> 12) & 15, log2_u = (data >> 16) & 15;
    const unsigned log2_v = (data >> 20) & 15, wrap_s = (data >> 24) & 7, wrap_t = (data >> 28) & 7;
    const unsigned dma = data & 3, zoh = (data >> 3) & 3, foh = (data >> 5) & 3;
    switch (word) {
        case 0:
            return !(data & 0x7f);
        case 1:
            return !(data & 0x3e);
        case 3:
            return !(data & 0x80000020u);
        case 4:
            return !(data & 0xffff) && (data & 0x3ff80000u);
        case 5:
            return 1;
        case 6:
            return !(data & 0x10000) && (data & 0xffff) - 1u < 0x7ff && (data >> 17) - 1u < 0x7ff;
        case 7:
            return !(data & 0x00ffe000u) && ((data >> 24) & 15) - 1u < 6 && (data >> 28) - 1u < 2;
        default:
            break;
    }
    if (!dma || dma == 3 || !zoh || zoh == 3 || !foh || foh == 3 || code == 0xd || code >= 0x19 || !levels || levels > 12 || log2_u > 11 || log2_v > 11 || wrap_s - 1u >= 5 || wrap_t - 1u >= 5)
        return 0;
    if ((data & NV10_3D_TEX_FORMAT_CUBE_MAP) && (log2_u != log2_v || log2_u > 10 || (log2_u == 10 && ((0xc8c0u >> code) & 1))))
        return 0;
    return code < NV10_3D_TEX_FORMAT_FORMAT_A1R5G5B5_RECT || (!(data & NV10_3D_TEX_FORMAT_CUBE_MAP) && wrap_s == 3 && wrap_t == 3 && levels == 1);
}

/* TEX_FORMAT as the method stores it: a level count past the larger side's as that side's (envytools'
   MthdCelsiusTexFormat). */
static uint32_t
nv10_celsius_format_levels(uint32_t data)
{
    const unsigned levels = (data >> 12) & 15, side = MAX((data >> 16) & 15, (data >> 20) & 15);
    return levels > side ? (data & ~0xf000u) | (side + 1) << 12 : data;
}

static uint32_t *
nv10_celsius_combiner_word(nv10_combiner_t *combiner, unsigned word, uint32_t *mask)
{
    const unsigned stage = word & 1;

    *mask = 0xffffffffu;
    switch (word >> 1) {
        case 0:
            return &combiner->input_alpha[stage];
        case 1:
            return &combiner->input_color[stage];
        case 2:
            return &combiner->constant[stage];
        case 3:
            *mask = 0x0003cfff;
            return &combiner->output_alpha[stage];
        case 4:
            *mask = stage ? 0x3803ffff : 0x0003ffff;
            return &combiner->output_color[stage];
        default:
            *mask = stage ? 0x3f3f3fe0 : 0x3f3f3f3f;
            return &combiner->final[stage];
    }
}

/* A vertex short as a float (envytools' pgraph_idx_short_to_float): exact, but -32768 is -0.0 on NV10. */
static uint32_t
nv10_celsius_short_float(const nv_t *d, uint32_t data)
{
    const int16_t value  = (int16_t) data;
    const float   scalar = value == INT16_MIN && d->chip->celsius_short_min_zero ? -0.0f : (float) value;
    uint32_t      bits;
    memcpy(&bits, &scalar, sizeof(bits));
    return bits;
}

/* A normalized vertex short as a float (envytools' pgraph_idx_nshort_to_float): (2v + 1) / 65535 with the mantissa
   truncated, and -32768 and 32767 exactly -1 and 1. */
static uint32_t
nv10_celsius_nshort_float(uint32_t data)
{
    const int16_t value = (int16_t) data;
    if (value == INT16_MIN || value == INT16_MAX)
        return value == INT16_MIN ? 0xbf800000u : 0x3f800000u;
    const int32_t odd      = 2 * value + 1;
    uint32_t      mantissa = (uint32_t) (odd < 0 ? -odd : odd) * 0x10001u; /* |odd| / 65535 as a fraction of 2^32 */
    uint32_t      exponent = 0x7f - 9;
    while (mantissa >> 24) {
        mantissa >>= 1;
        exponent++;
    }
    while (!(mantissa >> 23)) {
        mantissa <<= 1;
        exponent--;
    }
    return (odd < 0 ? 0x80000000u : 0) | (exponent << 23) | (mantissa & 0x7fffffu);
}

/* VERTEX_DMA (18Ch) and STATE_DMA (190h) (envytools' MthdDmaVtx, MthdDmaState) keep the object's instance, 0 for
   NULL (30h). A class other than 3Dh or the expected 02h or 03h is a data error under DEBUG_3 bit 23. A vertex DMA
   object neither paged nor linear (word A bits 13:12 clear) raises PGRAPH_INTR bit 10 with FIFO access off, and an
   unaligned one is a protection error. The instance is kept all the same. */
static void
nv10_celsius_bind_dma(nv_t *d, nv10_celsius_t *celsius, int vertex, uint32_t instance)
{
    const uint32_t flags     = nv_ramin_readl(d, instance << 4);
    const unsigned dma_class = flags & 0xfff;
    if (dma_class != NV1_NULL_CLASS && dma_class != NV3_DMA_IN_MEMORY_CLASS
        && dma_class != (vertex ? NV1_DMA_FROM_MEMORY_CLASS : NV1_DMA_TO_MEMORY_CLASS)
        && (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_DMA_CHECK))
        nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
    if (vertex && dma_class != NV1_NULL_CLASS) {
        if (!(flags & 0x3000)) {
            d->graph.intr |= NV10_PGRAPH_TLB_PRESENT_VTX;
            d->graph.access = 0;
        }
        if (nv_dma_unaligned(d, instance))
            nv_pgraph_error(d, NV4_PGRAPH_PROTECTION_ERROR);
    }
    *(vertex ? &celsius->vertex_dma : &celsius->state_dma) = dma_class == NV1_NULL_CLASS ? 0 : instance & 0xffff;
}

/* Whether `value` is one of the `count` GL values in `list`. */
static int
nv10_celsius_listed(uint32_t value, const uint16_t *list, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        if (value == list[i])
            return 1;
    }
    return 0;
}

/* The warning a state method gives for a value it does not take: 1 one it does not know, 2 one out of range; 0 for a
   value it takes and for a method that checks none (envytools' pgraph_class_celsius.cc). */
static unsigned
nv10_celsius_value_warning(unsigned method, uint32_t data)
{
    /* Coordinates S and T take every mode, R all but SPHERE_MAP (code 3), Q the linear ones: a bit for each code. */
    static const uint8_t  texgen_codes[] = { 0x7f, 0x7f, 0x77, 0x07 };
    static const uint16_t cull_faces[]   = { NV10_3D_CULL_FACE_FRONT, NV10_3D_CULL_FACE_BACK,
                                             NV10_3D_CULL_FACE_FRONT_AND_BACK };

    if (method >= NV10_3D_TEX_GEN_MODE && method < NV10_3D_TEX_GEN_MODE_END) {
        const int code = nv10_celsius_code(&nv10_texgen_codes, data);
        return code < 0 || !((texgen_codes[(method >> 2) & 3] >> code) & 1);
    }
    if ((method >= NV10_3D_ALPHA_FUNC_ENABLE && method <= NV10_3D_POLYGON_OFFSET_FILL_ENABLE) || method == NV10_3D_TEX_MATRIX_ENABLE(0) || method == NV10_3D_TEX_MATRIX_ENABLE(1))
        return data > 1;
    if (method >= NV10_3D_STENCIL_OP_FAIL && method <= NV10_3D_STENCIL_OP_ZPASS)
        return nv10_celsius_code(&nv10_stencil_op_codes, data) < 0;
    switch (method) {
        case NV10_3D_COLOR_MATERIAL:
            return data > 15;
        case NV10_3D_FOG_MODE:
            return nv10_celsius_code(&nv10_fog_mode_codes, data) < 0;
        case NV10_3D_FOG_COORD:
        case NV10_3D_UNK03F8:
            return data > 3;
        case NV10_3D_FOG_ENABLE:
        case NV10_3D_DEPTH_WRITE_ENABLE:
        case NV10_3D_NORMALIZE_ENABLE:
        case NV10_3D_SEPARATE_SPECULAR_ENABLE:
        case NV15_3D_COLOR_LOGIC_OP_ENABLE:
            return data > 1;
        case NV10_3D_ALPHA_FUNC_FUNC:
        case NV10_3D_DEPTH_FUNC:
        case NV10_3D_STENCIL_FUNC_FUNC:
            return data - NV10_3D_FUNC_NEVER > 7;
        case NV10_3D_ALPHA_FUNC_REF:
        case NV10_3D_STENCIL_FUNC_REF:
            return data > 0xff ? 2 : 0;
        case NV10_3D_LINE_WIDTH:
        case NV10_3D_POINT_SIZE:
            return data >= 0x200 ? 2 : 0;
        case NV10_3D_BLEND_FUNC_SRC:
        case NV10_3D_BLEND_FUNC_DST:
            return nv10_celsius_blend_factor(data) == NV10_CELSIUS_UNKNOWN;
        case NV10_3D_BLEND_EQUATION:
            return nv10_celsius_blend_equation(data) == NV10_CELSIUS_UNKNOWN;
        case NV10_3D_COLOR_MASK:
            return (data & ~0x01010101u) != 0;
        case NV10_3D_SHADE_MODEL:
            return data - NV10_3D_SHADE_MODEL_FLAT > 1;
        case NV10_3D_POLYGON_MODE_FRONT:
        case NV10_3D_POLYGON_MODE_BACK:
            return data - NV10_3D_POLYGON_MODE_POINT > 2;
        case NV10_3D_CULL_FACE:
            return !nv10_celsius_listed(data, cull_faces, sizeof(cull_faces) / sizeof(cull_faces[0]));
        case NV10_3D_FRONT_FACE:
            return data - NV10_3D_FRONT_FACE_CW > 1;
        case NV10_3D_VIEW_MATRIX_ENABLE:
            return data > 7;
        case NV15_3D_COLOR_LOGIC_OP_OP:
            return (data & ~15u) != NV15_3D_COLOR_LOGIC_OP_OP_CLEAR;
        default:
            return 0;
    }
}

/* Whether a method is state the hardware refuses inside a primitive (envytools' can_warn methods): the fog words and
   colour keys, the raster, light and texgen switches and the transform state from 0300h, the matrices, texgen planes,
   fog coefficients, viewport, point parameters and eye position, each light's rows past its colours, 0CF0h/0CF4h, the
   logic op, and on class 56h the material factor row and the array formats. Material colours, shininess, the scene
   ambient, the fog plane and the light colours load inside a primitive. */
static int
nv10_celsius_primitive_state(const nv_class_t *cls, unsigned method)
{
    static const struct {
        uint16_t first, end;
    } ranges[] = {
        { NV10_3D_FOG_MODE,                 NV10_3D_VIEWPORT_CLIP_MODE     },
        { NV10_3D_ALPHA_FUNC_ENABLE,        NV10_3D_MATERIAL_FACTOR_R      },
        { NV10_3D_SEPARATE_SPECULAR_ENABLE, NV10_3D_TEX_MATRIX_END         },
        { NV10_3D_TEX_GEN_COEFF,            NV10_3D_FOG_PLANE              },
        { NV10_3D_VIEWPORT_TRANSLATE,       NV10_3D_LIGHT_EYE_POSITION_END },
        { NV10_3D_VTXBUF_VALIDATE,          NV10_3D_XF_NOP                 },
        { NV15_3D_COLOR_LOGIC_OP_ENABLE,    NV15_3D_COLOR_LOGIC_OP_OP + 4  },
    };
    const int class56 = cls->id == NV10_3D_CLASS;

    if (method >= NV10_3D_LIGHT && method < NV10_3D_LIGHT_END)
        return (method & 0x7f) >= NV10_3D_LIGHT_LOCAL_RANGE;
    if (method >= NV10_3D_MATERIAL_FACTOR_R && method < NV10_3D_MATERIAL_FACTOR_A)
        return class56;
    if (method >= NV10_3D_VTXBUF_OFFSET && method < NV10_3D_VTXBUF_END)
        return class56 && (method & 4);
    for (unsigned i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++) {
        if (method >= ranges[i].first && method < ranges[i].end)
            return 1;
    }
    return 0;
}

/* A state method takes no effect and warns (MthdTest::warn: NOTIFY bits 30:28) for a value it does not take, and for
   an open primitive (BEGIN_END's flag, 400F48h bit 8) if it is primitive state. Returns whether it warned. */
static int
nv10_celsius_warns(nv_t *d, const nv_class_t *cls, const nv10_celsius_t *celsius, unsigned method, uint32_t data)
{
    const unsigned code = nv10_celsius_value_warning(method, data) | (celsius->primitive_open && nv10_celsius_primitive_state(cls, method) ? 4 : 0);
    if (code)
        nv_pgraph_warning(d, code);
    return code != 0;
}

/* 03F0h and 03F4h: a value past 3 (03F0h) or 1 (03F4h) is a data error, raised before the method warns; without the
   warning the value is stored masked unless the error raised (envytools' MthdCelsiusUnk3f0 and FlatshadeFirst). */
static int
nv10_celsius_raster_control(nv_t *d, const nv_class_t *cls, nv10_celsius_t *celsius, unsigned method, uint32_t data)
{
    const uint32_t mask  = method == NV10_3D_UNK03F0 ? 3 : 1;
    const int      valid = nv_pgraph_data_valid(d, data <= mask);
    if (!nv10_celsius_warns(d, cls, celsius, method, data) && valid)
        *(method == NV10_3D_UNK03F0 ? &celsius->raster_control : &celsius->raster.provoking_vertex) = data & mask;
    return 1;
}

/* The open primitive of `channel` into the Celsius state, the one there parked (nv10_celsius_open_t). */
static void
nv10_celsius_own(nv10_celsius_state_t *state, unsigned channel)
{
    if (state->open_channel == channel)
        return;
    state->parked[state->open_channel] = state->current.open;
    state->current.open                = state->parked[channel];
    state->open_channel                = channel;
}

static int
nv10_celsius_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv10_celsius_t        *celsius = &d->graph.celsius.current;
    nv10_celsius_raster_t *raster  = &celsius->raster;

    nv10_celsius_own(&d->graph.celsius, channel);

    if (method >= NV10_3D_VTXBUF_DATA)
        return nv10_graph_celsius_inline(d, subchannel, celsius, data);
    if (method == NV10_3D_UNK03F0 || method == NV10_3D_PROVOKING_VERTEX)
        return nv10_celsius_raster_control(d, cls, celsius, method, data);
    if (nv10_celsius_warns(d, cls, celsius, method, data))
        return 1;
    if (method >= NV10_3D_RT_HORIZ && method < NV10_3D_MODELVIEW_MATRIX)
        celsius->draw.current = 0;

    if (method >= NV10_3D_TEX_OFFSET && method < NV10_3D_TEX_END) {
        static const uint8_t    bundle_word[] = { 0, 2, 3, 4, 5, 6, 7, 1 };
        nv10_celsius_texture_t *texture       = &raster->texture[(method >> 2) & 1];
        const unsigned          word          = bundle_word[(method - NV10_3D_TEX_OFFSET) >> 3];
        uint32_t                mask;
        uint32_t               *reg = nv10_celsius_texture_word(texture, word, &mask);
        if (!nv_pgraph_data_valid(d, nv10_celsius_texture_valid(word, data)))
            return 1;
        if (word == 0)
            mask &= ~0x7fu;
        *reg = (word == 2 ? nv10_celsius_format_levels(data) : data) & mask;
        return 1;
    }
    if (method >= NV10_3D_RC_IN_ALPHA && method < NV10_3D_RC_END) {
        nv10_combiner_t *combiner = &raster->combiner;
        uint32_t         mask;
        uint32_t        *reg = nv10_celsius_combiner_word(combiner, (method - NV10_3D_RC_IN_ALPHA) >> 2, &mask);
        *reg                 = data & mask;
        combiner->enabled    = 1;
        return 1;
    }
    if (method >= NV10_3D_VTXBUF_OFFSET && method < NV10_3D_VTXBUF_END) {
        const unsigned attr = (method - NV10_3D_VTXBUF_OFFSET) >> 3;
        if (method & 4) {
            celsius->vertex_format[attr] = data & 0x0100fc77;
            nv10_celsius_vertex_layout(celsius);
        } else {
            celsius->vertex_offset[attr] = data & 0x0ffffffc;
            celsius->pipe_vertex_state &= ~0x1f00u;
        }
        return 1;
    }
    if (method >= NV10_3D_VTXBUF_ELEMENT_U16 && method < NV10_3D_VTXBUF_ELEMENT_U16_END)
        return nv10_celsius_array_vertex(d, subchannel, celsius, data & 0xffff) && nv10_celsius_array_vertex(d, subchannel, celsius, data >> 16);
    if (method >= NV10_3D_VTXBUF_ELEMENT_U32 && method < NV10_3D_VTXBUF_ELEMENT_U32_END)
        return nv10_celsius_array_vertex(d, subchannel, celsius, data);
    if (method >= NV10_3D_VTXBUF_BATCH && method < NV10_3D_VTXBUF_BATCH_END) {
        const unsigned first = data & 0xffff;
        const unsigned count = (data >> 24) + 1;
        for (unsigned i = 0; i < count; i++) {
            if (!nv10_celsius_array_vertex(d, subchannel, celsius, first + i))
                return 0;
        }
        return 1;
    }
    if (method >= NV10_3D_MODELVIEW_MATRIX && method < NV10_3D_PROJECTION_MATRIX) {
        const unsigned word   = (method & 0x3f) >> 2;
        const unsigned matrix = (method >> 6) & 1;
        if (method & 0x80)
            raster->inverse_modelview[matrix][word] = data;
        else
            raster->modelview[matrix][word] = data;
        return 1;
    }
    if (method >= NV10_3D_TEX_GEN_MODE && method < NV10_3D_TEX_GEN_MODE_END) {
        const unsigned index                       = (method - NV10_3D_TEX_GEN_MODE) >> 2;
        raster->texgen_mode[index >> 2][index & 3] = data;
        return 1;
    }
    if (method >= NV10_3D_TEX_GEN_COEFF && method < NV10_3D_TEX_GEN_COEFF_END) {
        const unsigned index                         = (method - NV10_3D_TEX_GEN_COEFF) >> 2;
        raster->texgen_coeff[index >> 4][index & 15] = data;
        return 1;
    }
    if (method >= NV10_3D_FOG_COEFF(0) && method <= NV10_3D_FOG_COEFF(2)) {
        raster->fog_coeff[(method - NV10_3D_FOG_COEFF(0)) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_MATERIAL_SHININESS && method < NV10_3D_MATERIAL_SHININESS_END) {
        raster->shininess[(method - NV10_3D_MATERIAL_SHININESS) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_LIGHT_MODEL_AMBIENT_R && method <= NV10_3D_LIGHT_MODEL_AMBIENT_B) {
        raster->scene_ambient[(method - NV10_3D_LIGHT_MODEL_AMBIENT_R) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_LIGHT && method < NV10_3D_LIGHT_END) {
        nv10_celsius_light_t *light  = &raster->light[(method - NV10_3D_LIGHT) >> 7];
        const unsigned        offset = method & 0x7f;
        if (offset < NV10_3D_LIGHT_DIFFUSE) {
            light->ambient[offset >> 2] = data;
            return 1;
        }
        if (offset < NV10_3D_LIGHT_SPECULAR) {
            light->diffuse[(offset - NV10_3D_LIGHT_DIFFUSE) >> 2] = data;
            return 1;
        }
        if (offset < NV10_3D_LIGHT_LOCAL_RANGE) {
            light->specular[(offset - NV10_3D_LIGHT_SPECULAR) >> 2] = data;
            return 1;
        }
        if (offset == NV10_3D_LIGHT_LOCAL_RANGE) {
            light->local_range = data;
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_HALF_VECTOR && offset < NV10_3D_LIGHT_DIRECTION) {
            light->half_vector[(offset - NV10_3D_LIGHT_HALF_VECTOR) >> 2] = data;
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_DIRECTION && offset < NV10_3D_LIGHT_SPOT_CUTOFF) {
            light->direction[(offset - NV10_3D_LIGHT_DIRECTION) >> 2] = data;
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_SPOT_CUTOFF && offset < NV10_3D_LIGHT_SPOT_DIRECTION) {
            light->spot[(offset - NV10_3D_LIGHT_SPOT_CUTOFF) >> 2] = data;
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_SPOT_DIRECTION && offset < NV10_3D_LIGHT_POSITION) {
            // The spot direction and the position go to their transform rows as a whole, on their last word, from
            // the one staging row both fill (PIPE 4470h; envytools' MthdCelsiusXfrm and MthdCelsiusXfrm3).
            const unsigned component       = (offset - NV10_3D_LIGHT_SPOT_DIRECTION) >> 2;
            celsius->xf_staging[component] = data;
            if (component == 3)
                memcpy(light->spot_direction, celsius->xf_staging, sizeof(light->spot_direction));
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_POSITION && offset < NV10_3D_LIGHT_ATTENUATION) {
            const unsigned component       = (offset - NV10_3D_LIGHT_POSITION) >> 2;
            celsius->xf_staging[component] = data;
            if (component == 2)
                memcpy(light->position, celsius->xf_staging, sizeof(light->position));
            return 1;
        }
        if (offset >= NV10_3D_LIGHT_ATTENUATION && offset < NV10_3D_LIGHT_ATTENUATION_END) {
            // Positional lights use the same vector slot as the distant half vector.
            light->half_vector[(offset - NV10_3D_LIGHT_ATTENUATION) >> 2] = data;
            return 1;
        }
        return 0;
    }
    if (method >= NV10_3D_MATERIAL_FACTOR_R && method <= NV10_3D_MATERIAL_FACTOR_A) {
        raster->material_factor[(method - NV10_3D_MATERIAL_FACTOR_R) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_TEX_MATRIX && method < NV10_3D_TEX_MATRIX_END) {
        const unsigned word                          = (method - NV10_3D_TEX_MATRIX) >> 2;
        raster->texture_matrix[word >> 4][word & 15] = data;
        return 1;
    }
    if (method >= NV10_3D_STENCIL_MASK && method <= NV10_3D_STENCIL_OP_ZPASS) {
        raster->stencil[(method - NV10_3D_STENCIL_MASK) >> 2] = data;
        return 1;
    }
    if ((method >= NV10_3D_VERTEX_COL_4F_R && method <= NV10_3D_VERTEX_COL_3F_B)
        || (method >= NV10_3D_VERTEX_COL2_4F_R && method <= NV10_3D_VERTEX_COL2_3F_B)) {
        const unsigned component = (method & 0xf) >> 2;
        const unsigned shift     = component * 8;
        uint32_t      *color     = method < NV10_3D_VERTEX_COL2_4F_R ? &celsius->vertex.color : &celsius->vertex.secondary;
        if (color == &celsius->vertex.secondary && component == 3) {
            celsius->vertex.fog = data;
            return 1;
        }
        *color = (*color & ~(0xffu << shift)) | (nv10_vertex_color_byte(data) << shift);
        if (method == NV10_3D_VERTEX_COL_3F_B)
            *color |= 0xff000000u;
        return 1;
    }
    if ((method >= NV10_3D_VERTEX_TX0_4F_S && method <= NV10_3D_VERTEX_TX0_4F_Q)
        || (method >= NV10_3D_VERTEX_TX1_4F_S && method <= NV10_3D_VERTEX_TX1_4F_Q)) {
        const unsigned unit                      = method >= NV10_3D_VERTEX_TX1_4F_S;
        const unsigned component                 = (method - (unit ? NV10_3D_VERTEX_TX1_4F_S : NV10_3D_VERTEX_TX0_4F_S)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        return 1;
    }
    if ((method >= NV10_3D_VERTEX_TX0_2F_S && method <= NV10_3D_VERTEX_TX0_2F_T)
        || (method >= NV10_3D_VERTEX_TX1_2F_S && method <= NV10_3D_VERTEX_TX1_2F_T)) {
        const unsigned unit                      = method >= NV10_3D_VERTEX_TX1_2F_S;
        const unsigned component                 = (method - (unit ? NV10_3D_VERTEX_TX1_2F_S : NV10_3D_VERTEX_TX0_2F_S)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        celsius->vertex.texture[unit][2]         = 0;
        celsius->vertex.texture[unit][3]         = 0x3f800000;
        return 1;
    }
    if (method >= NV10_3D_VERTEX_NOR_3F_X && method <= NV10_3D_VERTEX_NOR_3F_Z) {
        celsius->vertex.normal[(method - NV10_3D_VERTEX_NOR_3F_X) >> 2] = data;
        return 1;
    }
    if (method == NV10_3D_VERTEX_NOR_3I_XY || method == NV10_3D_VERTEX_NOR_3I_Z) {
        // VERTEX_NOR_3I (envytools' MthdCelsiusVtxAttrNShort): normalized shorts, x and y, then z in the low half.
        uint32_t *normal = celsius->vertex.normal;
        if (method == NV10_3D_VERTEX_NOR_3I_Z) {
            normal[2] = nv10_celsius_nshort_float(data);
            return 1;
        }
        normal[0] = nv10_celsius_nshort_float(data);
        normal[1] = nv10_celsius_nshort_float(data >> 16);
        return 1;
    }
    if (method == NV10_3D_VERTEX_TX0_2I || method == NV10_3D_VERTEX_TX0_4I_ST || method == NV10_3D_VERTEX_TX0_4I_RQ
        || method == NV10_3D_VERTEX_TX1_2I || method == NV10_3D_VERTEX_TX1_4I_ST
        || method == NV10_3D_VERTEX_TX1_4I_RQ) {
        // VERTEX_TXn_2I and _4I (envytools' MthdCelsiusVtxAttrShort): shorts, s and t, then r and q; the first word
        // sets r to 0 and q to 1.
        uint32_t      *texture = celsius->vertex.texture[method >= NV10_3D_VERTEX_TX1_2I];
        const unsigned first   = method == NV10_3D_VERTEX_TX0_4I_RQ || method == NV10_3D_VERTEX_TX1_4I_RQ ? 2 : 0;
        texture[first]         = nv10_celsius_short_float(d, data);
        texture[first + 1]     = nv10_celsius_short_float(d, data >> 16);
        if (!first) {
            texture[2] = 0;
            texture[3] = 0x3f800000;
        }
        return 1;
    }
    if ((method >= NV10_3D_VERTEX_POS_3I_XY && method <= NV10_3D_VERTEX_POS_3I_Z)
        || (method >= NV10_3D_VERTEX_POS_4I_XY && method <= NV10_3D_VERTEX_POS_4I_ZW)) {
        // VERTEX_POS_3I and _4I (rnndb; envytools leaves them untested): shorts, x and y, then z (and w); the last
        // word sends the vertex, as the float forms do.
        const unsigned last  = method >= NV10_3D_VERTEX_POS_4I_XY ? 3 : 2;
        const unsigned first = method & 4 ? 2 : 0;
        for (unsigned half = 0; half < 2 && first + half <= last; half++) {
            const uint32_t value = nv10_celsius_short_float(d, data >> (16 * half));
            if (!nv10_graph_celsius_vertex(d, subchannel, celsius, first + half, last, value))
                return 0;
        }
        return 1;
    }
    if (method >= NV10_3D_PROJECTION_MATRIX && method < NV10_3D_PROJECTION_MATRIX_END) {
        raster->projection[(method - NV10_3D_PROJECTION_MATRIX) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_FOG_PLANE && method < NV10_3D_FOG_PLANE_END) {
        raster->fog_plane[(method - NV10_3D_FOG_PLANE) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_LIGHT_EYE_POSITION && method < NV10_3D_LIGHT_EYE_POSITION_END) {
        raster->eye_position[(method - NV10_3D_LIGHT_EYE_POSITION) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_VIEWPORT_TRANSLATE && method < NV10_3D_VIEWPORT_TRANSLATE_END) {
        raster->viewport_translate[(method - NV10_3D_VIEWPORT_TRANSLATE) >> 2] = data;
        return 1;
    }
    if (method >= NV10_3D_VERTEX_POS_3F_X && method <= NV10_3D_VERTEX_POS_3F_Z)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - NV10_3D_VERTEX_POS_3F_X) >> 2, 2, data);
    if (method >= NV10_3D_VERTEX_POS_4F_X && method <= NV10_3D_VERTEX_POS_4F_W)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - NV10_3D_VERTEX_POS_4F_X) >> 2, 3, data);
    if (method >= NV10_3D_VIEWPORT_CLIP_HORIZ && method < NV10_3D_VIEWPORT_CLIP_END) {
        /* two 12-bit signed edges, the first no further than the second; a write sets rectangles i to 7 */
        const unsigned index = (method - NV10_3D_VIEWPORT_CLIP_HORIZ) >> 2;
        if (nv_pgraph_data_valid(d, !(data & ~NV10_CELSIUS_WINDOW_CLIP_MASK) && nv10_celsius_window_edge(data) <= nv10_celsius_window_edge(data >> 16)))
            for (unsigned i = index & 7; i < 8; i++)
                celsius->viewport_clip[index >> 3][i] = data;
        return 1;
    }

    if (method >= NV10_3D_POINT_PARAMETER(0) && method <= NV10_3D_POINT_PARAMETER(7)) {
        raster->point_parameter[(method - NV10_3D_POINT_PARAMETER(0)) >> 2] = data;
        return 1;
    }

    switch (method) {
        case NV10_3D_WARNING:
            nv_pgraph_warning_method(d, subchannel, data);
            return 1;
        case NV10_3D_SYNC:    /* SYNC takes any value (envytools' MthdSync) */
        case NV15_3D_UNK0114: /* 96h: no known effect; envytools leaves it untested, and the drivers never send it */
            return 1;
        case NV4_GRAPH_DMA_A:
        case NV4_GRAPH_DMA_B:
            nv_bind_dma(d, subchannel, method == NV4_GRAPH_DMA_A ? NV_BIND_DMA_A : NV_BIND_DMA_B, 2, data);
            return 1;
        case NV10_3D_DMA_VTXBUF:
        case NV10_3D_DMA_STATE:
            nv10_celsius_bind_dma(d, celsius, method == NV10_3D_DMA_VTXBUF, data);
            return 1;
        case NV10_3D_DMA_COLOR:
        case NV10_3D_DMA_ZETA:
            nv_surface_bind(d, method == NV10_3D_DMA_COLOR ? 2 : 3, 0, 63, data);
            return 1;
        case NV10_3D_RT_HORIZ:
        case NV10_3D_RT_VERT:
            {
                const unsigned axis            = (method - NV10_3D_RT_HORIZ) >> 2;
                const int      origin          = (int16_t) data;
                celsius->target_clip[axis]     = origin;
                celsius->target_clip[axis + 2] = origin + (data >> 16);
                return 1;
            }
        case NV10_3D_RT_FORMAT:
            nv_surface_3d_format(d, 1, data);
            return 1;
        case NV10_3D_RT_PITCH:
            nv_surface_pitch_pair(d, 2, 3, 1, data);
            return 1;
        case NV10_3D_COLOR_OFFSET:
        case NV10_3D_ZETA_OFFSET:
            nv_surface_offset(d, method == NV10_3D_COLOR_OFFSET ? 2 : 3, 63, data);
            return 1;
        case NV10_3D_CONFIG:
            raster->config = data & 0x01111101;
            return 1;
        case NV10_3D_LIGHT_MODEL:
            raster->light_model = data & 0x10007;
            return 1;
        case NV10_3D_COLOR_MATERIAL:
            raster->color_material = data & 0xf;
            return 1;
        case NV10_3D_FOG_MODE:
            raster->fog_mode = data;
            return 1;
        case NV10_3D_FOG_COORD:
            raster->fog_source = data;
            return 1;
        case NV10_3D_FOG_ENABLE:
            raster->fog_enable = data & 1;
            return 1;
        case NV10_3D_FOG_COLOR:
            raster->fog_color = data;
            return 1;
        case NV10_3D_TEX_COLOR_KEY(0):
        case NV10_3D_TEX_COLOR_KEY(1):
            raster->texture[(method - NV10_3D_TEX_COLOR_KEY(0)) >> 2].color_key = data;
            return 1;
        case NV10_3D_VIEWPORT_CLIP_MODE:
            if (nv_pgraph_data_valid(d, data < 2))
                celsius->viewport_clip_mode = data & 1;
            return 1;
        case NV10_3D_ALPHA_FUNC_ENABLE:
            raster->alpha_enable = data & 1;
            return 1;
        case NV10_3D_BLEND_FUNC_ENABLE:
            raster->blend = (raster->blend & ~NV10_CELSIUS_BLEND_ENABLE) | ((data & 1) ? NV10_CELSIUS_BLEND_ENABLE : 0);
            return 1;
        case NV10_3D_CULL_FACE_ENABLE:
            raster->cull_enable = data & 1;
            return 1;
        case NV10_3D_DEPTH_TEST_ENABLE:
            raster->depth_enable = data & 1;
            return 1;
        case NV10_3D_DITHER_ENABLE:
            raster->dither = data & 1;
            return 1;
        case NV10_3D_LIGHTING_ENABLE:
            raster->lighting = data & 1;
            return 1;
        case NV10_3D_POINT_PARAMETERS_ENABLE:
        case NV10_3D_POINT_SMOOTH_ENABLE:
        case NV10_3D_LINE_SMOOTH_ENABLE:
        case NV10_3D_POLYGON_SMOOTH_ENABLE:
        case NV10_3D_VERTEX_WEIGHT_ENABLE:
        case NV10_3D_STENCIL_ENABLE:
        case NV10_3D_POLYGON_OFFSET_POINT_ENABLE:
        case NV10_3D_POLYGON_OFFSET_LINE_ENABLE:
        case NV10_3D_POLYGON_OFFSET_FILL_ENABLE:
            {
                const unsigned bit     = (method - NV10_3D_POINT_PARAMETERS_ENABLE) >> 2;
                raster->raster_enables = (raster->raster_enables & ~(1u << bit)) | ((data & 1) << bit);
                return 1;
            }
        case NV10_3D_ALPHA_FUNC_FUNC:
            raster->alpha_func = data;
            return 1;
        case NV10_3D_ALPHA_FUNC_REF:
            raster->alpha_ref = data & 0xff;
            return 1;
        case NV10_3D_BLEND_FUNC_SRC:
        case NV10_3D_BLEND_FUNC_DST:
            {
                const unsigned shift = method - NV10_3D_BLEND_FUNC_SRC + 4; /* BLEND bits 7:4, then 11:8 */
                raster->blend        = (raster->blend & ~(15u << shift)) | (nv10_celsius_blend_factor(data) << shift);
                return 1;
            }
        case NV10_3D_BLEND_COLOR:
            raster->blend_color = data;
            return 1;
        case NV15_3D_COLOR_LOGIC_OP_ENABLE: /* COLOR_LOGIC_OP_ENABLE: class 96h only, 56h lists it as illegal */
            raster->blend = (raster->blend & ~NV15_CELSIUS_LOGIC_OP_ENABLE) | (data ? NV15_CELSIUS_LOGIC_OP_ENABLE : 0);
            return 1;
        case NV15_3D_COLOR_LOGIC_OP_OP: /* COLOR_LOGIC_OP_OP: GL's CLEAR (1500h) to SET (150Fh) */
            raster->blend = (raster->blend & ~(15u << NV15_CELSIUS_LOGIC_OP_SHIFT)) | ((data & 15) << NV15_CELSIUS_LOGIC_OP_SHIFT);
            return 1;
        case NV10_3D_BLEND_EQUATION:
            raster->blend = (raster->blend & ~7u) | nv10_celsius_blend_equation(data);
            return 1;
        case NV10_3D_DEPTH_FUNC:
            raster->depth_func = data;
            return 1;
        case NV10_3D_COLOR_MASK:
            raster->color_mask = data & 0x01010101;
            return 1;
        case NV10_3D_DEPTH_WRITE_ENABLE:
            raster->depth_write = data & 1;
            return 1;
        case NV10_3D_SHADE_MODEL:
            raster->shade_model = data;
            return 1;
        case NV10_3D_LINE_WIDTH:
            raster->line_width = data & d->chip->celsius_line_width_mask;
            return 1;
        case NV10_3D_POLYGON_OFFSET_FACTOR:
        case NV10_3D_POLYGON_OFFSET_UNITS:
            raster->polygon_offset[(method - NV10_3D_POLYGON_OFFSET_FACTOR) >> 2] = data;
            return 1;
        case NV10_3D_POLYGON_MODE_FRONT:
        case NV10_3D_POLYGON_MODE_BACK:
            raster->polygon_mode[(method - NV10_3D_POLYGON_MODE_FRONT) >> 2] = data;
            return 1;
        case NV10_3D_DEPTH_RANGE_NEAR:
        case NV10_3D_DEPTH_RANGE_FAR:
            raster->depth_range[(method - NV10_3D_DEPTH_RANGE_NEAR) >> 2] = data;
            return 1;
        case NV10_3D_CULL_FACE:
            raster->cull_face = data;
            return 1;
        case NV10_3D_FRONT_FACE:
            raster->front_face = data;
            return 1;
        case NV10_3D_NORMALIZE_ENABLE:
            raster->normalize = data & 1;
            return 1;
        case NV10_3D_SEPARATE_SPECULAR_ENABLE:
            raster->specular = data & 1;
            return 1;
        case NV10_3D_ENABLED_LIGHTS:
            raster->lights = data & 0xffff;
            return 1;
        case NV10_3D_TEX_MATRIX_ENABLE(0):
        case NV10_3D_TEX_MATRIX_ENABLE(1):
            raster->texture_matrix_enable[(method - NV10_3D_TEX_MATRIX_ENABLE(0)) >> 2] = data & 1;
            return 1;
        case NV10_3D_VIEW_MATRIX_ENABLE:
            raster->tl_mode = data & 7;
            return 1;
        case NV10_3D_POINT_SIZE:
            raster->point_size = data;
            return 1;
        case NV10_3D_UNK03F8:
            celsius->raster_3f8 = data;
            return 1;
        case NV10_3D_VERTEX_COL_4I:
            celsius->vertex.color = data;
            return 1;
        case NV10_3D_VERTEX_COL2_3I:
            nv10_celsius_secondary(&celsius->vertex, data);
            return 1;
        case NV10_3D_VERTEX_FOG_1F:
            celsius->vertex.fog = data;
            return 1;
        case NV10_3D_VERTEX_WGH_1F:
            celsius->vertex.weight = data;
            return 1;
        case NV10_3D_EDGEFLAG_ENABLE:
            celsius->vertex.edge = data & 1;
            return 1;
        case NV10_3D_VTXBUF_VALIDATE:
        case NV10_3D_UNK0CF4: /* envytools' unkcf0 and unkcf4: no effect known but the warning */
            return 1;
        case NV10_3D_XF_NOP:
        case NV10_3D_XF_SYNC:
            celsius->transform_latch = data;
            return 1;
        case NV10_3D_VERTEX_BEGIN_END:
        case NV10_3D_VTXBUF_ELEMENT_U32_BEGIN_END:
        case NV10_3D_VTXBUF_BEGIN_END:
        case NV10_3D_VTXBUF_DATA_BEGIN_END:
            {
                // A type past 10 warns 1, a BEGIN inside a primitive 4 (envytools' MthdCelsiusBeginEnd).
                const unsigned code = (data > NV10_PRIMITIVE_POLYGON ? 1 : 0) | (celsius->primitive_open && (data & 0xf) ? 4 : 0);
                if (code) {
                    nv_pgraph_warning(d, code);
                    return 1;
                }
                if (!data && celsius->primitive == NV10_PRIMITIVE_LINE_LOOP && celsius->open.vertex_count == 2) {
                    celsius->open.assembly[1] = celsius->open.assembly[2];
                    if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->open.assembly, 2))
                        return 0;
                }
                if (!data && celsius->primitive == NV10_PRIMITIVE_POLYGON && celsius->open.vertex_count == 3 && !nv10_graph_polygon_triangle(d, subchannel, celsius, 1))
                    return 0;
                celsius->primitive      = data;
                celsius->primitive_open = data != 0;
                celsius->pipe_vertex_state &= ~0x70000000u;
                celsius->open.vertex_count = celsius->open.odd_triangle = celsius->open.inline_words = 0;
                return 1;
            }
        default:
            return 0;
    }
}

static uint32_t *
nv10_celsius_texture_register(nv10_celsius_t *celsius, uint32_t addr, uint32_t *mask)
{
    nv10_celsius_texture_t *texture = &celsius->raster.texture[(addr >> 2) & 1];
    return nv10_celsius_texture_word(texture, (addr - NV10_PGRAPH_TEX_OFFSET) >> 3, mask);
}

/* PIPE words kept as state, in rows 10h apart (`step` for the five rows of a light): `count` rows from `first`, the
   first `words` words of each, at `offset` in the Celsius state and `stride` bytes from row to row. The PIPE map of
   envytools' pgraph state and nouveau's nv10_gr context. */
typedef struct {
    uint16_t first, count, step, words;
    uint32_t offset, stride;
} nv10_pipe_rows_t;

#define NV10_PIPE_STATE(field)  offsetof(nv10_celsius_t, field)
#define NV10_PIPE_RASTER(field) NV10_PIPE_STATE(raster.field)
#define NV10_PIPE_LIGHT(first, field, words)                                                  \
    {                                                                                         \
        first, 8, 0x50, words, NV10_PIPE_RASTER(light[0].field), sizeof(nv10_celsius_light_t) \
    }
#define NV10_PIPE_LIGHT_SCALAR(first, field)                                              \
    {                                                                                     \
        first, 8, 0x10, 1, NV10_PIPE_RASTER(light[0].field), sizeof(nv10_celsius_light_t) \
    }
#define NV10_PIPE_MATRIX(first, field)                 \
    {                                                  \
        first, 4, 0x10, 4, NV10_PIPE_RASTER(field), 16 \
    }
#define NV10_PIPE_ROW(first, field, words)                \
    {                                                     \
        first, 1, 0x10, words, NV10_PIPE_RASTER(field), 0 \
    }

static const nv10_pipe_rows_t nv10_pipe_rows[] = {
    { 0x0800, 16, 0x40, 16, NV10_PIPE_STATE(ring),                     64                           }, /* the ring of transformed vertices */
    { 0x4400, 1,  0x10, 4,  NV10_PIPE_STATE(vertex.position),          0                            }, /* current attributes 0, 3 to 6 */
    { 0x4430, 2,  0x10, 4,  NV10_PIPE_STATE(vertex.texture),           16                           },
    { 0x4450, 1,  0x10, 3,  NV10_PIPE_STATE(vertex.normal),            0                            },
    { 0x4460, 1,  0x10, 1,  NV10_PIPE_STATE(vertex.weight),            0                            },
    { 0x442c, 1,  0x10, 1,  NV10_PIPE_STATE(vertex.fog),               0                            }, /* the secondary colour's fourth word */
    { 0x4470, 1,  0x10, 4,  NV10_PIPE_STATE(xf_staging),               0                            }, /* the transform staging row */
    NV10_PIPE_MATRIX(0x6400, modelview[0]), /* transform rows 00h-23h */
    NV10_PIPE_MATRIX(0x6440, inverse_modelview[0]),
    NV10_PIPE_MATRIX(0x6480, projection),
    NV10_PIPE_MATRIX(0x64c0, modelview[1]), /* 0Ch and 0Dh also the bypass rows */
    NV10_PIPE_MATRIX(0x6500, inverse_modelview[1]),
    NV10_PIPE_MATRIX(0x6540, texgen_coeff[0]),
    NV10_PIPE_MATRIX(0x6580, texture_matrix[0]),
    NV10_PIPE_MATRIX(0x65c0, texgen_coeff[1]),
    NV10_PIPE_MATRIX(0x6600, texture_matrix[1]),
    { 0x6640, 8,  0x10, 3,  NV10_PIPE_RASTER(light[0].position),       sizeof(nv10_celsius_light_t) },
    { 0x66c0, 8,  0x10, 4,  NV10_PIPE_RASTER(light[0].spot_direction), sizeof(nv10_celsius_light_t) },
    NV10_PIPE_ROW(0x6740, eye_position, 4),
    { 0x6750, 3,  0x10, 4,  NV10_PIPE_RASTER(xf_constant),             16                           },
    NV10_PIPE_ROW(0x6780, fog_plane, 4),
    NV10_PIPE_ROW(0x6790, viewport_translate, 4),
    NV10_PIPE_ROW(0x67a0, weight_base, 4),
    NV10_PIPE_LIGHT(0x6800, ambient, 3), /* light rows 5i to 5i + 4 */
    NV10_PIPE_LIGHT(0x6810, diffuse, 3),
    NV10_PIPE_LIGHT(0x6820, specular, 3),
    NV10_PIPE_LIGHT(0x6830, half_vector, 3),
    NV10_PIPE_LIGHT(0x6840, direction, 3),
    NV10_PIPE_ROW(0x6a80, distant_eye, 3), /* light rows 28h-2Eh */
    NV10_PIPE_ROW(0x6a90, scene_ambient, 3),
    NV10_PIPE_ROW(0x6aa0, material_factor, 3),
    NV10_PIPE_ROW(0x6ab0, fog_coeff, 3),
    NV10_PIPE_ROW(0x6ac0, secondary_base, 3),
    { 0x6ad0, 2,  0x10, 3,  NV10_PIPE_RASTER(point_parameter),         12                           },
    NV10_PIPE_ROW(0x6c10, light_range_scale, 1), /* the scalars SA, SB, SC and SD */
    NV10_PIPE_ROW(0x6c20, shininess[3], 1),
    NV10_PIPE_ROW(0x7010, shininess[0], 1),
    NV10_PIPE_ROW(0x7020, point_parameter[6], 1),
    NV10_PIPE_LIGHT_SCALAR(0x7030, local_range),
    NV10_PIPE_LIGHT_SCALAR(0x70b0, spot[0]),
    NV10_PIPE_ROW(0x7410, shininess[1], 1),
    NV10_PIPE_ROW(0x7420, shininess[4], 1),
    NV10_PIPE_ROW(0x7430, shininess[5], 1),
    NV10_PIPE_LIGHT_SCALAR(0x7440, spot[1]),
    NV10_PIPE_ROW(0x7810, point_parameter[7], 1),
    NV10_PIPE_ROW(0x7820, shininess[2], 1),
    NV10_PIPE_LIGHT_SCALAR(0x7830, spot[2]),
    NV10_PIPE_ROW(0x78b0, material_factor[3], 1),
};

/* The PIPE word at `address` of the Celsius state, or NULL for a word the model does not keep or keeps as a byte. */
static uint32_t *
nv10_celsius_pipe_word(nv10_celsius_t *celsius, unsigned address)
{
    if (address < NV10_PIPE_VTXBUF_END) {
        const unsigned attribute = address >> 3;
        return address & 4 ? &celsius->vertex_format[attribute] : &celsius->vertex_offset[attribute];
    }
    if (address == NV10_PIPE_PRIMITIVE)
        return &celsius->primitive;
    if (address == NV10_PIPE_EDGE_FLAG)
        return &celsius->vertex.edge;
    if (address == NV10_PIPE_VERTEX_CONTROL)
        return &celsius->pipe_vertex_control;
    if (address == NV10_PIPE_VERTEX_STATE)
        return &celsius->pipe_vertex_state;
    if (address == NV10_PIPE_VERTEX_COMPONENTS)
        return &celsius->pipe_vertex_components;
    for (unsigned i = 0; i < sizeof(nv10_pipe_rows) / sizeof(nv10_pipe_rows[0]); i++) {
        const nv10_pipe_rows_t *rows = &nv10_pipe_rows[i];
        const unsigned          row = (address - rows->first) / rows->step, word = ((address - rows->first) % rows->step) >> 2;
        if (address >= rows->first && row < rows->count && word < rows->words)
            return (uint32_t *) ((uint8_t *) celsius + rows->offset + row * rows->stride) + word;
    }
    return NULL;
}

/* The current colours, PIPE 4410h-441Ch and 4420h-4428h, which the model keeps as A8B8G8R8 bytes: the byte's shift,
   or -1. */
static int
nv10_celsius_pipe_color(nv10_celsius_t *celsius, unsigned address, uint32_t **color)
{
    if (address < NV10_PIPE_PRIMARY || address >= NV10_PIPE_PRIMARY + 0x1c)
        return -1;
    *color = address < NV10_PIPE_SECONDARY ? &celsius->vertex.color : &celsius->vertex.secondary;
    return (address & 0xc) * 2;
}

/* Back from a colour byte as PIPE holds it (nv10_celsius_byte_float) as LT converts its colours: negative 0, 1 or
   more 255, else rounded. */
static unsigned
nv10_celsius_float_byte(uint32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof(value));
    return !(value > 0.0f) ? 0 : value >= 1.0f ? 255
                                               : (unsigned) (value * 255.0f + 0.5f);
}

/* Reads and writes PIPE word `address` of the Celsius state; 0 for a word it does not keep. */
static uint32_t
nv10_celsius_pipe_read(nv10_celsius_t *celsius, unsigned address)
{
    const uint32_t *word = nv10_celsius_pipe_word(celsius, address);
    uint32_t       *color;
    const int       shift = nv10_celsius_pipe_color(celsius, address, &color);
    return word ? *word : shift >= 0 ? nv10_celsius_byte_float((*color >> shift) & 0xff)
                                     : 0;
}

static void
nv10_celsius_pipe_write(nv10_celsius_t *celsius, unsigned address, uint32_t value)
{
    uint32_t *word = nv10_celsius_pipe_word(celsius, address);
    uint32_t *color;
    const int shift = nv10_celsius_pipe_color(celsius, address, &color);
    if (word)
        *word = value;
    else if (shift >= 0)
        *color = (*color & ~(0xffu << shift)) | nv10_celsius_float_byte(value) << shift;
    if (address < NV10_PIPE_VTXBUF_END && (address & 4))
        nv10_celsius_vertex_layout(celsius);
}

static uint32_t *
nv10_celsius_clip_word(nv10_celsius_t *celsius, uint32_t addr, uint32_t *mask)
{
    // Celsius 0200h/0204h keep the target clip here: X and Y minimum, then maximum.
    const unsigned field = (addr - NV10_PGRAPH_TARGET_CLIP) >> 2;
    *mask                = field < 2 ? 0xffff : 0x3ffff;
    return (uint32_t *) &celsius->target_clip[field];
}

/* The window clip rectangles, 400F00h + 4i and 400F20h + 4i: one rectangle a word, without the methods' fill. */
static uint32_t *
nv10_celsius_window_word(nv10_celsius_t *celsius, uint32_t addr)
{
    const unsigned index = (addr - NV10_PGRAPH_WINDOW_CLIP) >> 2;
    return &celsius->viewport_clip[index >> 3][index & 7];
}

/* The bundle words CONFIG_A to CONFIG_B (400E70h-400E7Ch) and RASTER to POINT_SIZE (400E88h-400EA8h), and the
   transform mode words and CONFIG_C (400F40h-400F48h) as the state the methods set, packed as envytools'
   pgraph_class_celsius.cc packs it: `width` bits from `shift` of
   the word at `addr` are the bits from `from` of the state word at `offset`, or with `codes` the code of its value.
   A field two words hold (fog, point parameters; a unit's enable, also TEX_CONTROL_A bit 30) is one state word, which
   the later write sets. */
typedef struct {
    uint16_t                    addr;
    uint8_t                     shift, width, from;
    uint32_t                    offset;
    const nv10_celsius_codes_t *codes;
} nv10_bundle_field_t;

#define NV10_BUNDLE_BITS(addr, shift, width, field, from)               \
    {                                                                   \
        addr, shift, width, from, offsetof(nv10_celsius_t, field), NULL \
    }
#define NV10_BUNDLE_CODE(addr, shift, width, field, codes)             \
    {                                                                  \
        addr, shift, width, 0, offsetof(nv10_celsius_t, field), &codes \
    }
/* XF mode B's 14 bits of a texture unit: enable, matrix, RHW, then the texgen modes of S, T, R and Q */
#define NV10_BUNDLE_UNIT(u)                                                                    \
    NV10_BUNDLE_BITS(0xf44, 14 * (u), 1, raster.texture[u].control_a, 30),                     \
        NV10_BUNDLE_BITS(0xf44, 14 * (u) + 1, 1, raster.texture_matrix_enable[u], 0),          \
        NV10_BUNDLE_BITS(0xf44, 14 * (u) + 2, 1, raster.tl_mode, 1 + (u)),                     \
        NV10_BUNDLE_CODE(0xf44, 14 * (u) + 3, 3, raster.texgen_mode[u][0], nv10_texgen_codes), \
        NV10_BUNDLE_CODE(0xf44, 14 * (u) + 6, 3, raster.texgen_mode[u][1], nv10_texgen_codes), \
        NV10_BUNDLE_CODE(0xf44, 14 * (u) + 9, 3, raster.texgen_mode[u][2], nv10_texgen_codes), \
        NV10_BUNDLE_CODE(0xf44, 14 * (u) + 12, 2, raster.texgen_mode[u][3], nv10_texgen_codes)

static const nv10_bundle_field_t nv10_bundle_fields[] = {
    NV10_BUNDLE_BITS(0xe70, 0, 8, raster.alpha_ref, 0), /* CONFIG_A */
    NV10_BUNDLE_CODE(0xe70, 8, 4, raster.alpha_func, nv10_compare_codes),
    NV10_BUNDLE_BITS(0xe70, 12, 1, raster.alpha_enable, 0),
    NV10_BUNDLE_BITS(0xe70, 14, 1, raster.depth_enable, 0),
    NV10_BUNDLE_CODE(0xe70, 16, 4, raster.depth_func, nv10_compare_codes),
    NV10_BUNDLE_BITS(0xe70, 22, 1, raster.dither, 0),
    NV10_BUNDLE_BITS(0xe70, 23, 1, raster.config, 16),
    NV10_BUNDLE_BITS(0xe70, 24, 1, raster.depth_write, 0),
    NV10_BUNDLE_BITS(0xe70, 25, 1, raster.config, 0),
    NV10_BUNDLE_BITS(0xe70, 26, 1, raster.color_mask, 24), /* A, R, G, B */
    NV10_BUNDLE_BITS(0xe70, 27, 1, raster.color_mask, 16),
    NV10_BUNDLE_BITS(0xe70, 28, 1, raster.color_mask, 8),
    NV10_BUNDLE_BITS(0xe70, 29, 1, raster.color_mask, 0),
    NV10_BUNDLE_BITS(0xe74, 0, 1, raster.raster_enables, 5), /* STENCIL_A */
    NV10_BUNDLE_CODE(0xe74, 4, 4, raster.stencil[1], nv10_compare_codes),
    NV10_BUNDLE_BITS(0xe74, 8, 8, raster.stencil[2], 0),
    NV10_BUNDLE_BITS(0xe74, 16, 8, raster.stencil[3], 0),
    NV10_BUNDLE_BITS(0xe74, 24, 8, raster.stencil[0], 0),
    NV10_BUNDLE_CODE(0xe78, 0, 4, raster.stencil[4], nv10_stencil_op_codes), /* STENCIL_B */
    NV10_BUNDLE_CODE(0xe78, 4, 4, raster.stencil[5], nv10_stencil_op_codes),
    NV10_BUNDLE_CODE(0xe78, 8, 4, raster.stencil[6], nv10_stencil_op_codes),
    NV10_BUNDLE_BITS(0xe7c, 0, 1, raster.provoking_vertex, 0), /* CONFIG_B */
    NV10_BUNDLE_BITS(0xe7c, 2, 1, raster.config, 24),
    NV10_BUNDLE_BITS(0xe7c, 4, 1, bundle_kept[0], 4),
    NV10_BUNDLE_BITS(0xe7c, 5, 1, raster.specular, 0),
    NV10_BUNDLE_BITS(0xe7c, 6, 1, raster.config, 20),
    NV10_BUNDLE_CODE(0xe7c, 7, 1, raster.shade_model, nv10_shade_codes),
    NV10_BUNDLE_BITS(0xe7c, 8, 1, raster.fog_enable, 0),
    NV10_BUNDLE_BITS(0xe7c, 9, 1, raster.raster_enables, 0),
    NV10_BUNDLE_BITS(0xe7c, 10, 4, raster.config, 8),
    NV10_BUNDLE_CODE(0xe88, 0, 2, raster.polygon_mode[0], nv10_polygon_mode_codes), /* RASTER */
    NV10_BUNDLE_CODE(0xe88, 2, 2, raster.polygon_mode[1], nv10_polygon_mode_codes),
    NV10_BUNDLE_BITS(0xe88, 6, 3, raster.raster_enables, 6), /* polygon offset: point, line, fill */
    NV10_BUNDLE_BITS(0xe88, 9, 3, raster.raster_enables, 1), /* smoothing: point, line, polygon */
    NV10_BUNDLE_BITS(0xe88, 12, 9, raster.line_width, 0),
    NV10_BUNDLE_CODE(0xe88, 21, 2, raster.cull_face, nv10_cull_face_codes),
    NV10_BUNDLE_CODE(0xe88, 23, 1, raster.front_face, nv10_front_face_codes),
    NV10_BUNDLE_BITS(0xe88, 26, 2, raster_control, 0),
    NV10_BUNDLE_BITS(0xe88, 28, 1, raster.cull_enable, 0),
    NV10_BUNDLE_BITS(0xe88, 29, 1, raster.config, 12),
    NV10_BUNDLE_BITS(0xe88, 30, 2, raster_3f8, 0),
    NV10_BUNDLE_BITS(0xe8c, 0, 8, raster.fog_color, 16), /* FOG_COLOR, the method's bytes 0 and 2 swapped */
    NV10_BUNDLE_BITS(0xe8c, 8, 8, raster.fog_color, 8),
    NV10_BUNDLE_BITS(0xe8c, 16, 8, raster.fog_color, 0),
    NV10_BUNDLE_BITS(0xe8c, 24, 8, raster.fog_color, 24),
    NV10_BUNDLE_BITS(0xe90, 0, 32, raster.polygon_offset[0], 0), /* factor, units */
    NV10_BUNDLE_BITS(0xe94, 0, 32, raster.polygon_offset[1], 0),
    NV10_BUNDLE_BITS(0xe98, 0, 32, raster.depth_range[0], 0), /* near, far */
    NV10_BUNDLE_BITS(0xe9c, 0, 32, raster.depth_range[1], 0),
    NV10_BUNDLE_BITS(0xea0, 0, 32, raster.texture[0].color_key, 0),
    NV10_BUNDLE_BITS(0xea4, 0, 32, raster.texture[1].color_key, 0),
    NV10_BUNDLE_BITS(0xea8, 0, 9, raster.point_size, 0),
    NV10_BUNDLE_BITS(0xf40, 0, 16, raster.lights, 0), /* XF mode A */
    NV10_BUNDLE_BITS(0xf40, 16, 2, raster.fog_source, 0),
    NV10_BUNDLE_BITS(0xf40, 18, 1, raster.light_model, 2),
    NV10_BUNDLE_BITS(0xf40, 19, 1, raster.light_model, 0),
    NV10_BUNDLE_BITS(0xf40, 20, 1, raster.light_model, 1),
    NV10_BUNDLE_BITS(0xf40, 21, 4, raster.color_material, 0),
    NV10_BUNDLE_BITS(0xf40, 25, 1, raster.raster_enables, 0),
    NV10_BUNDLE_BITS(0xf40, 27, 1, raster.raster_enables, 4),
    NV10_BUNDLE_BITS(0xf40, 28, 1, raster.tl_mode, 0),
    NV10_BUNDLE_BITS(0xf40, 29, 1, raster.bypass_offset_e, 0),
    NV10_BUNDLE_UNIT(0), /* XF mode B */
    NV10_BUNDLE_UNIT(1),
    NV10_BUNDLE_BITS(0xf44, 28, 1, raster.light_model, 16),
    NV10_BUNDLE_BITS(0xf44, 29, 1, raster.lighting, 0),
    NV10_BUNDLE_BITS(0xf44, 30, 1, raster.normalize, 0),
    NV10_BUNDLE_BITS(0xf44, 31, 1, raster.fog_enable, 0),
    NV10_BUNDLE_CODE(0xf48, 0, 3, raster.fog_mode, nv10_fog_mode_codes), /* CONFIG_C */
    NV10_BUNDLE_BITS(0xf48, 4, 1, viewport_clip_mode, 0),
    NV10_BUNDLE_BITS(0xf48, 8, 1, primitive_open, 0),
    NV10_BUNDLE_BITS(0xf48, 16, 11, bundle_kept[1], 16),
    NV10_BUNDLE_BITS(0xf48, 28, 1, bundle_kept[1], 28),
};

static int
nv10_celsius_bundle_word(uint32_t addr)
{
    return (addr >= NV10_PGRAPH_CONFIG_A && addr < NV10_PGRAPH_BLEND) || (addr >= NV10_PGRAPH_RASTER && addr < NV10_PGRAPH_BUNDLE_END) || (addr >= NV10_PGRAPH_XF_MODE_A && addr < NV10_PGRAPH_CELSIUS_DMA);
}

static uint32_t
nv10_bundle_mask(const nv10_bundle_field_t *field)
{
    return field->width < 32 ? (1u << field->width) - 1 : 0xffffffffu;
}

static uint32_t
nv10_celsius_bundle_read(nv10_celsius_t *celsius, uint32_t addr)
{
    uint32_t word = 0;
    for (unsigned i = 0; i < sizeof(nv10_bundle_fields) / sizeof(nv10_bundle_fields[0]); i++) {
        const nv10_bundle_field_t *field = &nv10_bundle_fields[i];
        if (field->addr != addr)
            continue;
        const uint32_t value = *(const uint32_t *) ((const uint8_t *) celsius + field->offset);
        const uint32_t bits  = field->codes ? nv10_celsius_encode(field->codes, value) : value >> field->from;
        word |= (bits & nv10_bundle_mask(field)) << field->shift;
    }
    return word;
}

static void
nv10_celsius_bundle_write(nv10_celsius_t *celsius, uint32_t addr, uint32_t word)
{
    for (unsigned i = 0; i < sizeof(nv10_bundle_fields) / sizeof(nv10_bundle_fields[0]); i++) {
        const nv10_bundle_field_t *field = &nv10_bundle_fields[i];
        if (field->addr != addr)
            continue;
        uint32_t      *value = (uint32_t *) ((uint8_t *) celsius + field->offset);
        const uint32_t mask = nv10_bundle_mask(field), bits = (word >> field->shift) & mask;
        *value = field->codes ? nv10_celsius_decode(field->codes, bits)
                              : (*value & ~(mask << field->from)) | bits << field->from;
    }
}

/* PGRAPH registers that hold Celsius state: the target clip, the texture,
   combiner, bundle and blend words, the window clip, the transform mode words,
   the DMA objects and the pipe window. PGRAPH has one set of them and one PIPE,
   whatever channel CTX_USER names: the RMs switch them by saving one channel's
   and loading the next one's (nvidia-nv15-pgraph.md, "What to save and restore").
   `completes` is set when the access reads the register's last byte. */
uint32_t
nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes)
{
    nv10_celsius_state_t *state   = &d->graph.celsius;
    nv10_celsius_t       *celsius = &state->current;
    uint32_t              mask;
    if (addr >= NV10_PGRAPH_TARGET_CLIP && addr < NV10_PGRAPH_TARGET_CLIP_END)
        return *nv10_celsius_clip_word(celsius, addr, &mask);
    if (addr >= NV10_PGRAPH_WINDOW_CLIP && addr < NV10_PGRAPH_WINDOW_CLIP_END)
        return *nv10_celsius_window_word(celsius, addr);
    if (addr >= NV10_PGRAPH_TEX_OFFSET && addr < NV10_PGRAPH_TEX_END)
        return *nv10_celsius_texture_register(celsius, addr, &mask);
    if (addr >= NV10_PGRAPH_COMBINER0_IN_ALPHA && addr < NV10_PGRAPH_COMBINER_END)
        return *nv10_celsius_combiner_word(&celsius->raster.combiner, (addr - NV10_PGRAPH_COMBINER0_IN_ALPHA) >> 2,
                                           &mask);
    if (nv10_celsius_bundle_word(addr))
        return nv10_celsius_bundle_read(celsius, addr);
    switch (addr) {
        case NV10_PGRAPH_BLEND:
            return celsius->raster.blend;
        case NV10_PGRAPH_BLEND_COLOR:
            return celsius->raster.blend_color;
        case NV10_PGRAPH_CELSIUS_DMA:
            return celsius->vertex_dma | ((uint32_t) celsius->state_dma << 16);
        case NV10_PGRAPH_PIPE_ADDRESS:
            return state->pipe_address;
        case NV10_PGRAPH_PIPE_DATA:
            {
                const uint32_t value = nv10_celsius_pipe_read(celsius, state->pipe_address);
                if (completes)
                    state->pipe_address += 4;
                return value;
            }
        default:
            return 0;
    }
}

void
nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv10_celsius_state_t *state   = &d->graph.celsius;
    nv10_celsius_t       *celsius = &state->current;
    uint32_t              mask;
    if (addr == NV10_PGRAPH_PIPE_ADDRESS) {
        state->pipe_address = value & ~3u;
        return;
    }
    celsius->draw.current = 0;
    if (addr == NV10_PGRAPH_PIPE_DATA) {
        nv10_celsius_pipe_write(celsius, state->pipe_address, value);
        state->pipe_address += 4;
        return;
    }
    if (addr >= NV10_PGRAPH_TARGET_CLIP && addr < NV10_PGRAPH_TARGET_CLIP_END) {
        uint32_t *word = nv10_celsius_clip_word(celsius, addr, &mask);
        *word          = value & mask;
        return;
    }
    if (addr >= NV10_PGRAPH_WINDOW_CLIP && addr < NV10_PGRAPH_WINDOW_CLIP_END) {
        *nv10_celsius_window_word(celsius, addr) = value & NV10_CELSIUS_WINDOW_CLIP_MASK;
        return;
    }
    if (addr >= NV10_PGRAPH_TEX_OFFSET && addr < NV10_PGRAPH_TEX_END) {
        uint32_t *reg = nv10_celsius_texture_register(celsius, addr, &mask);
        *reg          = value & mask;
        return;
    }
    if (nv10_celsius_bundle_word(addr)) {
        nv10_celsius_bundle_write(celsius, addr, value);
        return;
    }
    if (addr >= NV10_PGRAPH_COMBINER0_IN_ALPHA && addr < NV10_PGRAPH_COMBINER_END) {
        nv10_combiner_t *combiner = &celsius->raster.combiner;
        uint32_t        *reg      = nv10_celsius_combiner_word(combiner, (addr - NV10_PGRAPH_COMBINER0_IN_ALPHA) >> 2, &mask);
        *reg                      = value & mask;
        if (*reg)
            combiner->enabled = 1;
        return;
    }
    switch (addr) {
        case NV10_PGRAPH_BLEND:
            celsius->raster.blend = value & d->chip->celsius_blend_mask;
            return;
        case NV10_PGRAPH_BLEND_COLOR:
            celsius->raster.blend_color = value;
            return;
        case NV10_PGRAPH_CELSIUS_DMA:
            celsius->vertex_dma = value & 0xffff;
            celsius->state_dma  = value >> 16;
            return;
        default:
            return;
    }
}

/* What a blocked inline vertex word shows under NV4_TRACE. */
static void
nv10_celsius_report(nv_t *d, unsigned channel, unsigned subchannel, unsigned method)
{
    const nv10_celsius_t *state = &d->graph.celsius.current;
    const uint32_t       *fmt   = state->vertex_format;
    (void) channel;
    if (method >= NV10_3D_VTXBUF_DATA)
        pclog("NV10 CELSIUS INLINE primitive=%u word=%u/%u format=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
              state->primitive, state->open.inline_words, state->inline_vertex_words,
              fmt[0], fmt[1], fmt[2], fmt[3], fmt[4], fmt[5], fmt[6], fmt[7]);
}

const nv_class_t nv10_celsius_class = {
    .id       = NV10_3D_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_CELSIUS,
    .gpu_safe = { NV10_3D_DMA_VTXBUF, NV10_3D_DMA_STATE },
    .method   = nv10_celsius_method,
    .report   = nv10_celsius_report
};

const nv_class_t nv15_celsius_class = {
    .id        = NV15_3D_CLASS,
    .flip_base = 20,
    .rules     = NV_CLASS_NOTIFY_DMA | NV_CLASS_CELSIUS,
    .gpu_safe  = { NV10_3D_DMA_VTXBUF, NV10_3D_DMA_STATE },
    .method    = nv10_celsius_method,
    .report    = nv10_celsius_report
};
