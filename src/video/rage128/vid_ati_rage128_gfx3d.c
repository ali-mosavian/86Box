/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- 3D draws through the triangle pipeline.
 *
 *          The triangle pipeline (gfx3d) draws every triangle, line
 *          and point the 3D engine submits (vid_ati_rage128_raster.c).
 *          A captured state is translated into a gfx3d_state_t once,
 *          and each vertex is placed where the Rage 128 places it
 *          (rage128_3d_position), in pixels, with pixel centres at half
 *          pixels and the top-left fill rule. Pixels follow the
 *          pipeline's rounding and interpolation; the chip's are not
 *          documented.
 *
 *          Textures are sampled where the Rage 128 keeps them: levels in
 *          local memory in place, tiled or not, and levels in AGP memory
 *          from the texture staging arena the capture copied them to.
 *          The texture stages' combines become units of the pipeline's
 *          combiner, primary stage first; the pipeline chains its stages
 *          from the last, so with both stages on the primary is its
 *          stage 1. The texture lighting pass becomes its color unit.
 *
 *          Points are drawn as two triangles, and lines as gfx3d's: a
 *          pixel a step along the major axis, the minor pixel that holds
 *          the line at the step's centre, the lesser on a tie, and the
 *          attributes along the major axis from end to end; a stage
 *          without perspective correction takes w = 1; the cylindrical
 *          wraps move vertex coordinates; a destination the 3D engine
 *          does not draw draws nothing; and the chroma keys compare the
 *          primary stage's nearest texel.
 *
 *          Color and Z targets in AGP memory are drawn where the capture
 *          staged them, in dev->c_stage and dev->z_stage, which the flush
 *          writes back after the lane's draws.
 *
 *          The pipeline draws on its software backend with the
 *          emulator's render threads, or on a host GPU in GPU mode. With
 *          more than one thread, or on a GPU, it batches, and the batch
 *          reaches video memory at rage128_gfx3d_synchronize, which
 *          every barrier runs (rage128_raster_flush), so the guest sees
 *          its draws in order.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h>
#include "vid_ati_rage128.h"

typedef struct rage128_gfx3d_t {
    gfx3d_renderer_t *renderer;
    gfx3d_memory_t    vram;
    gfx3d_memory_t    arena;       /* the texture staging arena, where it is at the draw */
    gfx3d_memory_t    color_arena; /* the staged color target, where it is at the draw */
    gfx3d_memory_t    depth_arena; /* the staged Z target, where it is at the draw */
    /* the captured state translated last, and what it became */
    rage128_raster_state_t key;
    int                    key_valid;
    int                    drawless; /* covered, and draws nothing: a destination the 3D engine does not draw */
    gfx3d_state_t          state;
    /* color bytes drawn and not yet marked changed for the display */
    uint32_t dirty_lo;
    uint32_t dirty_hi;
    uint64_t draws; /* primitives taken, for the log at close: triangles, lines and points */
    /* a draw into a staged target, whose bytes reach the guest only at the
       flush's write-back */
    int staged;
    /* Whether the renderer can hold draws back: on a host GPU, or on more
       than one thread, which the software backend does not use in verify
       mode. */
    int batches;
    /* On a host GPU: the lock the CCE thread draws under and the CPU
       thread synchronizes under, and the bytes the renderer may hold
       outside video memory, [guard_begin, guard_end) while live. NULL
       on the software backend, which the CPU thread never calls. */
    mutex_t    *lock;
    atomic_int  live;
    atomic_uint guard_begin;
    atomic_uint guard_end;
    /* the one texel of datatype 10, which the Rage 128 reads as opaque white whatever memory holds */
    uint8_t        white[4];
    gfx3d_memory_t white_memory;
} rage128_gfx3d_t;

/* The compare codes of the Z and alpha tests (SDK: Table 6-23, p. 6-55 /
   PDF 167; SDK: Table 6-20, p. 6-51 / PDF 163). */
static const gfx3d_compare_t compare_of[8] = {
    GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_EQUAL,
    GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_ALWAYS
};

/* ALPHA_BLND_SRC and ALPHA_BLND_DST codes 0-10 (SDK: Table 6-17, p. 6-49 /
   PDF 161); 11 and 12 are blend_of's, and 13-15 are reserved, taken as
   one. */
static const gfx3d_blend_t blend_factor_of[16] = {
    GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
    GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA,
    GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR, GFX3D_BLEND_SRC_ALPHA_SATURATE, GFX3D_BLEND_ONE,
    GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE, GFX3D_BLEND_ONE
};

#define BLEND_BOTH_SRC_ALPHA     0xb /* source alpha, destination its inverse */
#define BLEND_BOTH_INV_SRC_ALPHA 0xc /* the other way round */

static void
blend_of(const rage128_draw_state_t *ds, gfx3d_state_t *st)
{
    st->blend      = 1;
    st->blend_op   = (ds->bfcn & 2) ? GFX3D_BLEND_OP_SUBTRACT : GFX3D_BLEND_OP_ADD; /* ALPHA_COMB_FCN */
    st->blend_wrap = ds->bfcn & 1;
    if ((ds->bsrc == BLEND_BOTH_SRC_ALPHA) || (ds->bsrc == BLEND_BOTH_INV_SRC_ALPHA)) {
        const int inv = ds->bsrc == BLEND_BOTH_INV_SRC_ALPHA;

        st->blend_src = inv ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_SRC_ALPHA;
        st->blend_dst = inv ? GFX3D_BLEND_SRC_ALPHA : GFX3D_BLEND_INV_SRC_ALPHA;
    } else {
        st->blend_src = blend_factor_of[ds->bsrc & 0xf];
        st->blend_dst = blend_factor_of[ds->bdst & 0xf];
    }
}

/* The destination datatypes the 3D engine draws to (RRG: DP_DATATYPE,
   p. 3-168 / PDF 186); draw_ok admits no other. */
static gfx3d_format_t
color_format_of(uint32_t dst_dt)
{
    switch (dst_dt) {
        case 3:
            return GFX3D_FMT_ARGB1555;
        case 4:
            return GFX3D_FMT_RGB565;
        case 15:
            return GFX3D_FMT_ARGB4444;
        default: /* 6 */
            return GFX3D_FMT_ARGB8888;
    }
}

/* A surface rows pitch bytes apart, or tiled in 64-byte by 16-row tiles
   (r128_tile_off). */
static gfx3d_buffer_t
buffer_of(uint32_t offset, uint32_t pitch, int tiled)
{
    gfx3d_buffer_t b;

    memset(&b, 0, sizeof(b));
    b.offset = offset;
    b.pitch  = tiled ? pitch * 16u : pitch;
    if (tiled) {
        b.layout           = GFX3D_LAYOUT_TILES;
        b.log2_tile_width  = 6;
        b.log2_tile_height = 4;
    }
    return b;
}

/* The texel format of a texture datatype (CCE 3D supplement,
   PRIM_TEX_CNTL_C), with TEX_MAP_AEN clear taking an alpha channel as
   opaque (r3d_stage_hdr_init); 0 for one with no decoder. */
static int
texel_format_of(const r3d_stage_hdr_t *h, gfx3d_texture_t *tex)
{
    static const gfx3d_format_t s3tc[4] = { GFX3D_FMT_DXT1, GFX3D_FMT_DXT1, GFX3D_FMT_DXT3, GFX3D_FMT_DXT5 };

    tex->opaque = h->aone; /* TEX_MAP_AEN clear: the texels' own alpha reads FFh */
    switch (h->dt) {
        case 0: /* S3TC by class (R3D_S3TC_CLASS); class 0 is the documented 2 bpp
                   VQ, whose codebook no driver seen here uses and no document
                   gives, read as DXT1 */
            tex->format = s3tc[h->s3tc & 3];
            return 1;
        case 1: /* CI4: one index a byte, in its low nibble */
            tex->format     = GFX3D_FMT_CI8;
            tex->index_mask = 0x0f;
            return 1;
        case 2:
            tex->format = GFX3D_FMT_CI8;
            return 1;
        case 3:
            tex->format = GFX3D_FMT_ARGB1555;
            return 1;
        case 4:
            tex->format = GFX3D_FMT_RGB565;
            return 1;
        case 5: /* bytes B G R */
            tex->format = GFX3D_FMT_RGB888;
            return 1;
        case 6:
            tex->format = GFX3D_FMT_ARGB8888;
            return 1;
        case 7:
            tex->format = GFX3D_FMT_RGB332;
            return 1;
        case 8:
            tex->format = GFX3D_FMT_Y8;
            return 1;
        case 9: /* the intensity in all four channels */
            tex->format = GFX3D_FMT_I8;
            return 1;
        case 11: /* VYUY: bytes Y0 U Y1 V, each texel its own pair's chroma */
            tex->format      = GFX3D_FMT_YUYV;
            tex->pair_chroma = 1;
            return 1;
        case 12: /* YVYU: bytes U Y0 V Y1 */
            tex->format      = GFX3D_FMT_UYVY;
            tex->pair_chroma = 1;
            return 1;
        case 13: /* alpha in the high byte, intensity in the low */
            tex->format = GFX3D_FMT_AI88;
            return 1;
        case 14:
            tex->format = GFX3D_FMT_AYUV8888;
            return 1;
        case 15:
            tex->format = GFX3D_FMT_ARGB4444;
            return 1;
        default: /* 10, "16 bpp a:pseudocolor (8:8)", whose bytes no document
                    explains: opaque white (texture_of) */
            return 0;
    }
}

/* Texture stage st (0 primary, 1 secondary) as the pipeline samples it.
   The levels go from the largest, in offset slot top, down to slot 0,
   which TEX_0_OFFSET names (R3D_TOPSLOT). A level the capture staged,
   one with a byte in AGP memory (r3d_stage_level_plan), is read from the
   arena, linear as staged; any other is read in place in local memory,
   in 64-byte by 16-line tiles when its offset register selects a tile
   mode for a row the transform covers (r128_tile_off, r128_tiled_ok). A
   chain wholly in the arena takes it as the texture's memory, which the
   span compilers read; a chain split between the two names it level by
   level. rs is the lane's own copy of the capture, so the palette stays
   where it points. */
static void
texture_of(rage128_gfx3d_t *g, const rage128_t *dev, const rage128_raster_state_t *rs, int st, gfx3d_texture_t *tex)
{
    static const gfx3d_wrap_t wrap_of[4] = { GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR, GFX3D_WRAP_CLAMP, GFX3D_WRAP_BORDER };
    const r3d_stage_hdr_t    *h          = &rs->d.sh[st];
    const uint32_t           *offset     = st ? rs->t3d.sec_tex_offset : rs->t3d.prim_tex_offset;
    const uint32_t           *staged     = st ? rs->sec_stage_off : rs->prim_stage_off;
    const int                 mipmapped  = !h->mipdis && (h->minb >= 2);
    unsigned int              in_arena   = 0;

    gfx3d_texture_reset(tex);
    if (!texel_format_of(h, tex)) {
        /* datatype 10: one opaque white texel the wraps repeat */
        tex->format = GFX3D_FMT_ARGB8888;
        tex->memory = &g->white_memory;
        return;
    }
    tex->log2_width       = h->tsp & 0xf; /* TEX_PITCH, the largest map's width (r3d_level_dims) */
    tex->log2_height      = (h->tsp >> 8) & 0xf;
    tex->levels           = mipmapped ? (unsigned int) h->top + 1 : 1;
    tex->log2_tile_width  = 6;
    tex->log2_tile_height = 4;
    for (unsigned int i = 0; i < tex->levels; i++) {
        const int      slot = h->top - (int) i;
        const uint32_t row  = r3d_level_pitch_b(h->dt, 1u << ((tex->log2_width > i) ? (tex->log2_width - i) : 0));

        if (staged[slot] != R128_TEX_STAGE_NONE) {
            tex->level_offset[i] = staged[slot];
            tex->level_memory[i] = &g->arena;
            in_arena++;
            continue;
        }
        tex->level_offset[i] = offset[slot] & dev->vram_mask;
        if ((offset[slot] >> 30) && r128_tiled_ok(1u, row))
            tex->tiled_levels |= 1u << i;
    }
    if (in_arena == tex->levels) {
        tex->memory = &g->arena;
        memset(tex->level_memory, 0, sizeof(tex->level_memory));
    }
    tex->palette      = rs->t3d.tex_palette;
    tex->zero_extend  = 1; /* channels widen by a plain shift (r3d_argb1555_to_argb) */
    tex->wrap_s       = wrap_of[h->clamp_s & 3];
    tex->wrap_t       = wrap_of[h->clamp_t & 3];
    tex->border_color = h->border;
    /* PRIM_MIN_BLEND_FCN: 0 and 1 the largest map, 2 and 3 the nearest
       map, 4 and 5 the two nearest blended, 3 and 5 bilinear in the maps
       and 6 and 7 as 2 (SDK: Table 6-4, p. 6-40 / PDF 152); the largest
       map's filter the low bit's, and without a level of detail bilinear
       unless both filters are nearest */
    if (!(st ? rs->d.need_lod2 : rs->d.need_lod)) {
        tex->min_filter = ((h->minb == 0) && !h->mag) ? GFX3D_FILTER_NEAREST : GFX3D_FILTER_LINEAR;
        tex->mag_filter = tex->min_filter;
    } else if (!mipmapped)
        tex->min_filter = (h->minb & 1) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    else
        tex->min_filter = ((h->minb == 3) || (h->minb == 5)) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    if (st ? rs->d.need_lod2 : rs->d.need_lod)
        tex->mag_filter = h->mag ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    tex->mip_filter = !mipmapped ? GFX3D_MIP_NONE : (((h->minb == 4) || (h->minb == 5)) ? GFX3D_MIP_LINEAR : GFX3D_MIP_NEAREST);
    tex->lod_bias   = rs->d.lod_bias;
}

/* An operand: a source as it is or its alpha on every channel, either complemented. */
static gfx3d_operand_t
operand(gfx3d_source_t s, int alpha, int complement)
{
    gfx3d_operand_t o;

    memset(&o, 0, sizeof(o));
    o.source     = s;
    o.alpha      = (uint8_t) alpha;
    o.complement = (uint8_t) complement;
    return o;
}

/* (a - b) * c + d, shifted left by scale, less 128 with signed_add (gfx3d_combine_t). */
static gfx3d_combine_t
combine(gfx3d_operand_t a, gfx3d_operand_t b, gfx3d_operand_t c, gfx3d_operand_t d, unsigned int scale, int signed_add)
{
    gfx3d_combine_t k;

    memset(&k, 0, sizeof(k));
    k.a          = a;
    k.b          = b;
    k.c          = c;
    k.d          = d;
    k.scale      = scale;
    k.signed_add = signed_add;
    return k;
}

/* The operands of one combine of the Rage 128 (r3d_comb_crack): the factor (Ct or Af) and the input (Cf or Ai);
   the texel it reads as the texture color, and the color it takes in. */
typedef struct operands_t {
    gfx3d_operand_t factor;
    gfx3d_operand_t input;
    gfx3d_source_t  texel;
    gfx3d_source_t  previous;
} operands_t;

/* A color combine function, COMB_FCN with bit 8 as fmsb (SDK: Table 6-7). */
static gfx3d_combine_t
color_function(uint32_t code, int fmsb, const operands_t *o)
{
    const gfx3d_operand_t zero = operand(GFX3D_SOURCE_ZERO, 0, 0);
    const gfx3d_operand_t one  = operand(GFX3D_SOURCE_ZERO, 0, 1);
    const gfx3d_operand_t ct   = o->factor;
    const gfx3d_operand_t cf   = o->input;

    switch (code) {
        case 0: /* disable: the texture color; with bit 8, Ct - Cf */
            return fmsb ? combine(ct, cf, one, zero, 0, 0) : combine(operand(o->texel, 0, 0), zero, one, zero, 0, 0);
        case 1: /* copy */
            return combine(ct, zero, one, zero, 0, 0);
        case 2: /* copy input */
            return combine(cf, zero, one, zero, 0, 0);
        case 4: /* modulate * 2; with bit 8, Cf * (1 - Ctex) + Ct * Ctex */
            return fmsb ? combine(ct, cf, operand(o->texel, 0, 0), cf, 0, 0) : combine(ct, zero, cf, zero, 1, 0);
        case 5: /* modulate * 4; with bit 8, Ct + Cf * (1 - Ctex) */
            return fmsb ? combine(cf, zero, operand(o->texel, 0, 1), ct, 0, 0) : combine(ct, zero, cf, zero, 2, 0);
        case 6: /* add; with bit 8, Ct + Cf * Ctex */
            return fmsb ? combine(cf, zero, operand(o->texel, 0, 0), ct, 0, 0) : combine(ct, zero, one, cf, 0, 0);
        case 7: /* add signed */
            return combine(ct, zero, one, cf, 0, 1);
        case 8: /* blend by the interpolated alpha */
            return combine(ct, cf, operand(GFX3D_SOURCE_ITERATED, 1, 0), cf, 0, 0);
        case 9: /* blend by the texel alpha */
            return combine(ct, cf, operand(o->texel, 1, 0), cf, 0, 0);
        case 10: /* blend by the constant alpha */
            return combine(ct, cf, operand(GFX3D_SOURCE_COLOR0, 1, 0), cf, 0, 0);
        case 11: /* blend premultiplied: Ct + Cf * (1 - At) */
            return combine(cf, zero, operand(o->texel, 1, 1), ct, 0, 0);
        case 12: /* blend by the previous alpha */
            return combine(ct, cf, operand(o->previous, 1, 0), cf, 0, 0);
        case 13: /* blend premultiplied inverse: Ct + Cf * At */
            return combine(cf, zero, operand(o->texel, 1, 0), ct, 0, 0);
        case 14: /* add signed * 2 */
            return combine(ct, zero, one, cf, 1, 1);
        case 15: /* blend by the constant color */
            return combine(ct, cf, operand(GFX3D_SOURCE_COLOR0, 0, 0), cf, 0, 0);
        default: /* 3, modulate */
            return combine(ct, zero, cf, zero, 0, 0);
    }
}

/* An alpha combine function, COMB_FCN_ALPHA (SDK: Table 6-10); the reserved codes modulate, and disable gives the
   texel alpha on the first stage and the incoming alpha after it. */
static gfx3d_combine_t
alpha_function(uint32_t code, int first, const operands_t *o)
{
    const gfx3d_operand_t zero = operand(GFX3D_SOURCE_ZERO, 0, 0);
    const gfx3d_operand_t one  = operand(GFX3D_SOURCE_ZERO, 0, 1);
    const gfx3d_operand_t af   = o->factor;
    const gfx3d_operand_t ai   = o->input;

    switch (code) {
        case 0:
            return combine(operand(first ? o->texel : o->previous, 0, 0), zero, one, zero, 0, 0);
        case 1:
            return combine(af, zero, one, zero, 0, 0);
        case 2:
            return combine(ai, zero, one, zero, 0, 0);
        case 4:
            return combine(ai, zero, af, zero, 1, 0);
        case 5:
            return combine(ai, zero, af, zero, 2, 0);
        case 6:
            return combine(af, zero, one, ai, 0, 0);
        case 7:
            return combine(af, zero, one, ai, 0, 1);
        case 14:
            return combine(af, zero, one, ai, 1, 1);
        default:
            return combine(ai, zero, af, zero, 0, 0);
    }
}

/* A combine of the Rage 128 as a unit of the pipeline's combiner: texel is what the combine reads as the texture
   color, previous the color it takes in (the iterated color, or the result before it), and first marks the
   primary stage. COLOR_FACTOR, INPUT_FACTOR and INPUT_FACTOR_ALPHA read undefined codes as the
   texel, the iterated color and the previous alpha. */
static gfx3d_unit_t
unit_of(const r3d_comb_desc_t *cd, gfx3d_source_t texel, gfx3d_source_t previous, int first)
{
    gfx3d_unit_t u;
    operands_t   o;

    memset(&u, 0, sizeof(u));
    o.texel    = texel;
    o.previous = previous;
    switch (cd->cfac) {
        case 0:
            o.factor = operand(GFX3D_SOURCE_COLOR0, 0, 0);
            break;
        case 1:
            o.factor = operand(GFX3D_SOURCE_COLOR0, 0, 1);
            break;
        case 5:
            o.factor = operand(texel, 0, 1);
            break;
        case 6:
            o.factor = operand(texel, 1, 0);
            break;
        case 7:
            o.factor = operand(texel, 1, 1);
            break;
        case 8:
            o.factor = operand(previous, 0, 0);
            break;
        default:
            o.factor = operand(texel, 0, 0);
            break;
    }
    switch (cd->ifac) {
        case 2:
            o.input = operand(GFX3D_SOURCE_COLOR0, 0, 0);
            break;
        case 3:
            o.input = operand(GFX3D_SOURCE_COLOR0, 1, 0);
            break;
        case 5:
            o.input = operand(GFX3D_SOURCE_ITERATED, 1, 0);
            break;
        case 8:
            o.input = operand(previous, 0, 0);
            break;
        case 9:
            o.input = operand(previous, 1, 0);
            break;
        default:
            o.input = operand(GFX3D_SOURCE_ITERATED, 0, 0);
            break;
    }
    u.rgb = color_function(cd->comb, cd->fmsb, &o);

    o.factor = operand(texel, 0, cd->afac == 7);
    o.input  = operand((cd->ifaca == 1) ? GFX3D_SOURCE_COLOR0 : ((cd->ifaca == 2) ? GFX3D_SOURCE_ITERATED : previous), 0, 0);
    u.alpha  = alpha_function(cd->comba, first, &o);
    return u;
}

/* The combiner of the texture stages on: the primary's unit, then the
   secondary's on the primary's result, as pipeline stages p and s
   (texture_order); then the color unit takes the result, as the texture
   lighting pass when it is on, its texel the stages' result and its
   input the iterated color (r3d_draw_state_derive); and the fog unit
   blends that to the fog color by the fog factor. */
static void
combiner_of(const rage128_raster_state_t *rs, int p, int s, gfx3d_combiner_t *c)
{
    const rage128_draw_state_t *ds   = &rs->d;
    const gfx3d_operand_t       zero = operand(GFX3D_SOURCE_ZERO, 0, 0);
    const gfx3d_operand_t       one  = operand(GFX3D_SOURCE_ZERO, 0, 1);

    memset(c, 0, sizeof(*c));
    c->product = GFX3D_PRODUCT_ROUND;
    c->color0  = rs->t3d.constant_color; /* CONSTANT_COLOR_C */
    if (ds->tex_en)
        c->stage[p] = unit_of(&ds->comb[0], GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ITERATED, 1);
    if (ds->sec_en)
        c->stage[s] = unit_of(&ds->comb[1], GFX3D_SOURCE_TEXEL, ds->tex_en ? GFX3D_SOURCE_NEXT_STAGE : GFX3D_SOURCE_ITERATED, 0);
    if (ds->light_on)
        c->color = unit_of(&ds->lcomb, GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_TEXTURE, 0);
    else {
        c->color.rgb   = combine(operand(GFX3D_SOURCE_TEXTURE, 0, 0), zero, one, zero, 0, 0);
        c->color.alpha = c->color.rgb;
    }
    /* fog color + (color - fog color) * fog */
    c->fog.rgb   = combine(operand(GFX3D_SOURCE_COLOR, 0, 0), operand(GFX3D_SOURCE_FOG_COLOR, 0, 0), operand(GFX3D_SOURCE_FOG, 0, 0),
                           operand(GFX3D_SOURCE_FOG_COLOR, 0, 0), 0, 0);
    c->fog.alpha = combine(operand(GFX3D_SOURCE_COLOR, 0, 0), zero, one, zero, 0, 0);
}

/* The chroma keys, on the primary stage's nearest texel before
   filtering, the border included (CCE 3D supplement,
   MISC_3D_STATE_CNTL_REG and TEX_CNTL_C): CLR_CMP_FCN_3D 2
   discards a texel that differs from CLR_CMP_CLR_3D under its mask, 3
   one that matches, and 1 every texel, as 3 with a key and mask of 0;
   TEX_CHROMA_KEY_EN discards one that matches. The keys and masks are
   in the ARGB8888 the compare sees (r3d_ck_to_argb), which holds a CI
   texel's index and an alpha texel's stored alpha under TEX_MAP_AEN, as
   gfx3d's keys compare them. A discarded pixel was Z and stencil tested
   but updates neither; the documents do not say. */
static void
keys_of(const rage128_draw_state_t *ds, gfx3d_texture_t *tex)
{
    tex->key_nearest = 1;
    if (ds->ck3d_on) {
        tex->key[0].func = (ds->ckfn == 3) ? GFX3D_CMP_EQUAL : GFX3D_CMP_NOT_EQUAL;
        tex->key[0].key  = ds->ck3d_clr;
        tex->key[0].mask = ds->ck3d_msk;
    }
    if (ds->ckc_on) {
        tex->key[1].func = GFX3D_CMP_EQUAL;
        tex->key[1].key  = ds->ckc_clr;
        tex->key[1].mask = ds->ckc_msk;
    }
}

/* The pipeline stages of the primary and the secondary texture stage:
   with both on, the primary feeds the secondary, and the pipeline chains
   its stages from the last, so the primary is stage 1. */
static void
texture_order(const rage128_draw_state_t *ds, int *p, int *s)
{
    *p = ds->sec_en ? 1 : 0;
    *s = 0;
}

/* The auxiliary scissors, enabled rectangles only, as clip rectangles:
   inclusive bounds, a mode bit for the subtractive ones (AUX_SC_CNTL;
   rage128_aux_sc_pass). */
static void
clip_rects_of(const rage128_draw_state_t *ds, gfx3d_state_t *st)
{
    for (int i = 0; i < 3; i++) {
        gfx3d_clip_rect_t *r;

        if (!(ds->aux_cntl & (1u << (i * 2))))
            continue;
        r          = &st->clip_rect[st->clip_rects++];
        r->left    = ds->aux_x0[i];
        r->right   = ds->aux_x1[i] + 1;
        r->top     = ds->aux_y0[i];
        r->bottom  = ds->aux_y1[i] + 1;
        r->exclude = (ds->aux_cntl >> (i * 2 + 1)) & 1;
    }
}

/* Texture stage st divides by its W: the primary under PRIM_TEX_CNTL_C's
   perspective enable, the secondary under its own (sec_persp_diff). */
static int
stage_perspective(const rage128_draw_state_t *ds, int st)
{
    return st ? (ds->do_persp ^ ds->sec_persp_diff) : ds->do_persp;
}

/* The pipeline's state for a captured one. */
static void
translate(rage128_gfx3d_t *g, const rage128_t *dev, const rage128_raster_state_t *rs, gfx3d_state_t *st)
{
    const rage128_draw_state_t *ds = &rs->d;
    int                         p;
    int                         s;

    g->drawless = !ds->draw_ok;
    if (g->drawless)
        return; /* the Rage 128 draws nothing of it */
    gfx3d_state_reset(st);
    st->color_format     = color_format_of(ds->dst_dt);
    /* a target in AGP memory is drawn in its staging arena, which holds it
       from its first byte on, untiled (r3d_stage_surface) */
    st->color_buffer = buffer_of(rs->c_staged ? 0 : (rs->dst_offset & dev->vram_mask), rs->dst_pitch * (uint32_t) ds->bpp,
                                 ds->c_tiled);
    if (rs->c_staged)
        st->color_buffer.memory = &g->color_arena;
    st->color_write_mask = (ds->bpp == 2) ? (ds->wmask & 0xffff) : ds->wmask; /* PLANE_3D_MASK_C, in pixel format */
    st->dest_zero_extend = 1;                                                 /* a plain shift, as the texels (r3d_argb1555_to_argb) */
    st->clip_left        = ds->sx0;
    st->clip_top         = ds->sy0;
    st->clip_right       = ds->sx1 + 1;
    st->clip_bottom      = ds->sy1 + 1;
    if (ds->aux_on)
        clip_rects_of(ds, st);

    /* Z_STEN_CNTL_C's cell: 16 bits of depth, or 24 below the stencil
       byte, or 24 in [31:8] above it; the stencil reads it with Z off */
    if (ds->z_en || ds->sten_on) {
        st->depth_buffer = buffer_of(rs->z_staged ? 0 : (rs->t3d.z_offset & dev->vram_mask), ds->zrowpx * (uint32_t) ds->zbpp,
                                     ds->z_tiled);
        if (rs->z_staged)
            st->depth_buffer.memory = &g->depth_arena;
        st->depth_bits   = (ds->zbpp == 2) ? 16 : 24;
        st->depth_shift  = (unsigned int) ds->zshift;
    }
    if (ds->z_en) {
        st->depth_test  = 1;
        st->depth_write = ds->z_wr;
        st->depth_func  = compare_of[ds->zfn & 7];
    }
    /* STEN_REF_MSK_C and Z_STEN_CNTL_C. The operation codes are gfx3d's:
       0-5 the SDK's (SDK: Table 6-26, p. 6-57 / PDF 169), increment and
       decrement held at 255 and 0, and 6 and 7 wrapping, which Mesa r128's
       register header marks as guesses (R128_STENCIL_S_FAIL_INC_WRAP). */
    if (ds->sten_on) {
        st->stencil_test       = 1;
        st->stencil_shift      = (unsigned int) ds->sshift;
        st->stencil_func       = compare_of[ds->sfn & 7];
        st->stencil_ref        = (uint8_t) ds->sref;
        st->stencil_mask       = (uint8_t) ds->svmask;
        st->stencil_write_mask = (uint8_t) ds->swmask;
        st->stencil_fail       = (gfx3d_stencil_op_t) (ds->sfail_op & 7);
        st->stencil_depth_fail = (gfx3d_stencil_op_t) (ds->zfail_op & 7);
        st->stencil_pass       = (gfx3d_stencil_op_t) (ds->zpass_op & 7);
    }

    st->textures = (ds->tex_en != 0) + (ds->sec_en != 0);
    if (st->textures) {
        texture_order(ds, &p, &s);
        if (ds->tex_en)
            texture_of(g, dev, rs, 0, &st->texture[p]);
        if (ds->sec_en)
            texture_of(g, dev, rs, 1, &st->texture[s]);
        if (ds->tex_en) /* a secondary stage alone is never keyed */
            keys_of(ds, &st->texture[p]);
        combiner_of(rs, p, s, &st->combiner);
        st->combine     = 1;
        st->perspective = stage_perspective(ds, 0) || (ds->sec_en && stage_perspective(ds, 1));
    }

    st->specular = ds->spec_en;
    if (ds->fog_en) {
        st->fog       = 1;
        st->fog_color = rs->t3d.fog_color & 0xffffff; /* FOG_COLOR_C */
        if (ds->fog_table_en) {                       /* FOG_TABLE_DATA's entries at the depth */
            st->fog_from_table = 1;
            memcpy(st->fog_table, rs->t3d.fog_table, sizeof(st->fog_table));
        }
    }
    if (ds->stip_en) { /* BRUSH_DATA0-31 under brush type 9, captured */
        st->stipple = 1;
        memcpy(st->stipple_pattern, rs->stipple, sizeof(st->stipple_pattern));
    }
    if (ds->atest_en) {
        st->alpha_test = 1;
        st->alpha_func = compare_of[ds->atest_fn & 7];
        st->alpha_ref  = (uint8_t) ds->atest_ref;
    }
    if (ds->alpha_en)
        blend_of(ds, st);
    /* gfx3d's ordered dither stands in for both SCALE_3D_CNTL SCALE_DITHER
       settings, error diffusion and table (SDK: Setting 3D Render States,
       p. 6-53 / PDF 165): the chip's table is not documented, and another
       matrix moves only the noise pattern, not the average color. */
    st->dither = ds->dither;
}

/* The pipeline's state for a captured one. A packet's triangles share one
   capture, so the translation runs once a packet at most. */
static const gfx3d_state_t *
state_of(const rage128_t *dev, rage128_gfx3d_t *g, const rage128_raster_state_t *rs)
{
    if (!g->key_valid || memcmp(&g->key, rs, sizeof(*rs))) {
        g->key       = *rs;
        g->key_valid = 1;
        translate(g, dev, &g->key, &g->state);
    }
    return &g->state;
}

/* Texture stage st's coordinates of a vertex: the second set when
   SEC_SRC_SEL_ST picks it, and the stage's W, rhw2 under SEC_SRC_SEL_W
   (r3d_draw_state_derive). The pipeline multiplies by w what it divides
   by w, so coordinates the Rage 128 takes as already multiplied by W
   (SETUP_CNTL TEXTURE_ST_FORMAT set) are divided here. A stage without
   perspective correction takes w = 1 at every vertex, so it interpolates
   its coordinates as they are while the other stage divides. */
static void
coord_of(const rage128_draw_state_t *ds, const r3d_vtx_t *v, int st, gfx3d_coord_t *c)
{
    const int second = st && ds->sec_sel && !ds->sec_first;
    const int persp  = stage_perspective(ds, st);

    c->w = !persp ? 1.0f : ((st && ds->sel_w) ? v->rhw2 : v->rhw);
    c->s = second ? v->s2 : v->s;
    c->t = second ? v->t2 : v->t;
    if (persp && !ds->premult && (c->w != 0.0f)) {
        c->s /= c->w;
        c->t /= c->w;
    }
}

/* A vertex with the color the shading gives it: CONSTANT_COLOR_C under
   solid shading, the provoking vertex's under flat, its own otherwise
   (r3d_draw_state_derive). Colors are 0-255; the fog factor, the top byte
   of the specular dword, is 1 unfogged. */
static void
vertex_of(const rage128_raster_state_t *rs, const r3d_vtx_t *v, uint32_t diffuse, gfx3d_vertex_t *out)
{
    const rage128_draw_state_t *ds = &rs->d;
    int32_t                     x;
    int32_t                     y;

    rage128_3d_position(ds, v, &x, &y);
    memset(out, 0, sizeof(*out));
    out->x        = (float) x / ds->subf;
    out->y        = (float) y / ds->subf;
    out->attr.z   = v->z;
    out->attr.a   = (float) (diffuse >> 24);
    out->attr.r   = (float) ((diffuse >> 16) & 0xff);
    out->attr.g   = (float) ((diffuse >> 8) & 0xff);
    out->attr.b   = (float) (diffuse & 0xff);
    out->attr.sr  = (float) ((v->spec >> 16) & 0xff);
    out->attr.sg  = (float) ((v->spec >> 8) & 0xff);
    out->attr.sb  = (float) (v->spec & 0xff);
    out->attr.fog = (float) (v->spec >> 24) / 255.0f;
    if (ds->tex_en || ds->sec_en) {
        int p;
        int s;

        texture_order(ds, &p, &s);
        if (ds->tex_en)
            coord_of(ds, v, 0, &out->attr.tex[p]);
        if (ds->sec_en)
            coord_of(ds, v, 1, &out->attr.tex[s]);
    }
}

/* The cylindrical wraps of a triangle's coordinates, set 1's enables on
   the primary stage and set 2's on the secondary (r3d_draw_state_derive),
   where the vertices hold raw coordinates: one period is 1.0 on each. */
static void
cylinder_wrap(const rage128_draw_state_t *ds, gfx3d_vertex_t v[3])
{
    const int enables[2][2] = {
        { ds->wrap_s0, ds->wrap_t0 },
        { ds->wrap_s1, ds->wrap_t1 }
    };
    int p;
    int s;

    texture_order(ds, &p, &s);
    for (int st = 0; st < 2; st++) {
        const int i = st ? s : p;

        if (!(st ? ds->sec_en : ds->tex_en))
            continue;
        if (enables[st][0])
            r3d_cyl_wrap(v[0].attr.tex[i].s, v[1].attr.tex[i].s, v[2].attr.tex[i].s, 1.0f, 1.0f, 1.0f, &v[0].attr.tex[i].s,
                         &v[1].attr.tex[i].s, &v[2].attr.tex[i].s);
        if (enables[st][1])
            r3d_cyl_wrap(v[0].attr.tex[i].t, v[1].attr.tex[i].t, v[2].attr.tex[i].t, 1.0f, 1.0f, 1.0f, &v[0].attr.tex[i].t,
                         &v[1].attr.tex[i].t, &v[2].attr.tex[i].t);
    }
}

/* Mark the color bytes drawn so far changed for the display. */
static void
mark_drawn(rage128_t *dev, rage128_gfx3d_t *g)
{
    if (g->dirty_hi > g->dirty_lo)
        rage128_3d_mark_dirty(dev, g->dirty_lo, g->dirty_hi - g->dirty_lo);
    g->dirty_lo = g->dirty_hi = 0;
}

/* Mark the color bytes drawn in [lo, hi) changed for the display, once
   they are in video memory while others are not yet; all of them stay
   owed, so their own marks come with the rest. */
static void
mark_landed(rage128_t *dev, const rage128_gfx3d_t *g, uint32_t lo, uint32_t hi)
{
    lo = (lo > g->dirty_lo) ? lo : g->dirty_lo;
    hi = (hi < g->dirty_hi) ? hi : g->dirty_hi;
    if (hi > lo)
        rage128_3d_mark_dirty(dev, lo, hi - lo);
}

/* The renderer's lock, on a host GPU. */
static void
take(rage128_gfx3d_t *g)
{
    if (g->lock)
        thread_wait_mutex(g->lock);
}

static void
give(rage128_gfx3d_t *g)
{
    if (g->lock)
        thread_release_mutex(g->lock);
}

/* Widens the guard over the rows clip_top to clip_bottom of a buffer in
   video memory. */
static void
guard_buffer(rage128_gfx3d_t *g, const gfx3d_buffer_t *b, const gfx3d_state_t *st)
{
    const uint32_t rows  = (st->clip_bottom > 0) ? (uint32_t) st->clip_bottom : 0;
    const uint32_t bands = (b->layout == GFX3D_LAYOUT_TILES) ? ((rows + (1u << b->log2_tile_height) - 1u) >> b->log2_tile_height) : rows;
    const uint64_t end   = (uint64_t) b->offset + (uint64_t) bands * b->pitch;

    if (b->memory)
        return;
    if (b->offset < atomic_load(&g->guard_begin))
        atomic_store(&g->guard_begin, b->offset);
    if (end > atomic_load(&g->guard_end))
        atomic_store(&g->guard_end, (end < 0xffffffffull) ? (uint32_t) end : 0xffffffffu);
}

/* Whether the CPU touching [offset, offset + size) needs the renderer. */
static int
guarded(const rage128_gfx3d_t *g, uint32_t offset, uint32_t size)
{
    return atomic_load(&g->live) && (offset < atomic_load(&g->guard_end))
        && (((uint64_t) offset + size) > atomic_load(&g->guard_begin));
}

/* Whether the lane holds draws not yet where the guest reads them: in the
   pipeline's batch, or in a staged target the flush writes back. */
static int
holds(const rage128_gfx3d_t *g)
{
    return gfx3d_deferred(g->renderer) || g->staged;
}

/* Add the color rows a triangle can touch, within the scissor, to the
   bytes drawn. */
static void
add_drawn(rage128_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    const gfx3d_buffer_t *b    = &st->color_buffer;
    float                 ymin = v[0].y;
    float                 ymax = v[0].y;
    int                   y0;
    int                   y1;
    uint64_t              lo;
    uint64_t              hi;

    for (int i = 1; i < 3; i++) {
        ymin = (v[i].y < ymin) ? v[i].y : ymin;
        ymax = (v[i].y > ymax) ? v[i].y : ymax;
    }
    y0 = (int) floorf(ymin);
    y1 = (int) ceilf(ymax);
    y0 = (y0 > st->clip_top) ? y0 : st->clip_top;
    y1 = (y1 < st->clip_bottom - 1) ? y1 : st->clip_bottom - 1;
    if ((y0 > y1) || b->memory) /* a staged target is not video memory */
        return;
    r128_rows_bytes64(b->offset, b->pitch >> b->log2_tile_height, (b->layout == GFX3D_LAYOUT_TILES), (uint32_t) y0, (uint32_t) y1, &lo, &hi);
    hi = (hi < 0xffffffffull) ? hi : 0xffffffffull;
    if (g->dirty_hi <= g->dirty_lo) {
        g->dirty_lo = (uint32_t) lo;
        g->dirty_hi = (uint32_t) hi;
        return;
    }
    g->dirty_lo = ((uint32_t) lo < g->dirty_lo) ? (uint32_t) lo : g->dirty_lo;
    g->dirty_hi = ((uint32_t) hi > g->dirty_hi) ? (uint32_t) hi : g->dirty_hi;
}

/* The span compiler's mode: the per-VM "recompiler" option, which the
   R128_JIT environment variable (0, 1 or "verify") overrides. */
static gfx3d_jit_mode_t
jit_mode(const rage128_t *dev)
{
    const char *env = getenv("R128_JIT");

    if (env && env[0]) {
        if (!strcmp(env, "verify"))
            return GFX3D_JIT_VERIFY;
        return atoi(env) ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
    }
    return dev->jit_enabled ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
}

int
rage128_gpu_mode(void)
{
    const char *env = getenv("R128_GPU");

    if (env && env[0])
        return strcmp(env, "0") != 0;
    return device_get_config_int("gpu_raster") != 0;
}

void
rage128_gfx3d_init(rage128_t *dev)
{
    rage128_gfx3d_t       *g   = (rage128_gfx3d_t *) calloc(1, sizeof(rage128_gfx3d_t));
    const gfx3d_jit_mode_t jit = jit_mode(dev);

    dev->gfx3d = NULL;
    if (!g)
        fatal("RAGE128: out of memory for the 3D engine\n");
    g->vram.base = dev->svga.vram;
    g->vram.size = (uint32_t) dev->vram_size;
    memset(g->white, 0xff, sizeof(g->white));
    g->white_memory.base = g->white;
    g->white_memory.size = sizeof(g->white);
    g->renderer          = gfx3d_renderer_create(&g->vram, rage128_gpu_mode() ? GFX3D_BACKEND_AUTO : GFX3D_BACKEND_SOFTWARE);
    if (!g->renderer)
        fatal("RAGE128: out of memory for the 3D engine\n");
    gfx3d_renderer_set_threads(g->renderer, dev->render_threads);
    gfx3d_renderer_set_jit(g->renderer, jit);
    if (gfx3d_renderer_backend(g->renderer) != GFX3D_BACKEND_SOFTWARE) {
        g->lock        = thread_create_mutex();
        dev->gfx3d_gpu = 1;
    }
    g->batches = (g->lock != NULL) || ((dev->render_threads > 1) && (jit != GFX3D_JIT_VERIFY));
    dev->gfx3d = g;
}

void
rage128_gfx3d_close(rage128_t *dev)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;

    if (!g)
        return;
    rage128_gfx3d_synchronize(dev);
    rage128_log("RAGE128 gfx3d: close: draws=%llu\n", (unsigned long long) g->draws);
    gfx3d_renderer_close(g->renderer);
    if (g->lock)
        thread_close_mutex(g->lock);
    free(g);
    dev->gfx3d     = NULL;
    dev->gfx3d_gpu = 0;
}

/* The pipeline's vertices of a primitive's: their shading, and the
   cylindrical wraps. */
static void
vertices_of(const rage128_raster_state_t *rs, const r3d_vtx_t *const vv[3], gfx3d_vertex_t v[3])
{
    const rage128_draw_state_t *ds = &rs->d;

    for (int i = 0; i < 3; i++) {
        uint32_t diffuse = vv[i]->diffuse;

        if (ds->solid_on)
            diffuse = rs->t3d.constant_color;
        else if (ds->flat_on)
            diffuse = vv[ds->flat_src]->diffuse;
        vertex_of(rs, vv[i], diffuse, &v[i]);
    }
    if (ds->premult && (ds->tex_en || ds->sec_en))
        cylinder_wrap(ds, v);
}

/* The arenas where they are at the draw: they move only after a flush,
   which synchronizes the lane. */
static void
arenas_at_draw(const rage128_t *dev, rage128_gfx3d_t *g)
{
    g->arena.base       = dev->tex_stage.arena;
    g->arena.size       = dev->tex_stage.cap;
    g->color_arena.base = dev->c_stage.arena;
    g->color_arena.size = dev->c_stage.len;
    g->depth_arena.base = dev->z_stage.arena;
    g->depth_arena.size = dev->z_stage.len;
}

/* After a draw: the rows it changed, a staged target it drew into, and
   the engine's busy flag. The raster batch is empty (the submit drew it
   first), so the engine reads busy just while the lane holds draws. */
static void
drawn(rage128_t *dev, rage128_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3])
{
    add_drawn(g, st, v);
    g->staged |= (st->color_buffer.memory != NULL) || (st->depth_buffer.memory != NULL);
    atomic_store(&dev->cce_batch_pending, holds(g));
    if (!gfx3d_deferred(g->renderer)) {
        mark_drawn(dev, g);
        atomic_store(&g->live, 0);
        return;
    }
    if (!g->lock)
        return;
    if (!atomic_load(&g->live)) {
        atomic_store(&g->guard_begin, 0xffffffffu);
        atomic_store(&g->guard_end, 0);
    }
    guard_buffer(g, &st->color_buffer, st);
    if (st->depth_test || st->depth_write || st->stencil_test)
        guard_buffer(g, &st->depth_buffer, st);
    atomic_store(&g->live, 1);
}

static void
draw_tri(rage128_t *dev, rage128_gfx3d_t *g, const rage128_raster_state_t *rs, const gfx3d_state_t *st,
         const r3d_vtx_t *a, const r3d_vtx_t *b, const r3d_vtx_t *c)
{
    const r3d_vtx_t *const vv[3] = { a, b, c };
    gfx3d_vertex_t         v[3];

    vertices_of(rs, vv, v);
    take(g);
    arenas_at_draw(dev, g);
    gfx3d_draw(g->renderer, st, &v[0], &v[1], &v[2], 0.5f);
    drawn(dev, g, st, v);
    give(g);
}

void
rage128_gfx3d_tri(rage128_t *dev, const rage128_raster_state_t *rs,
                  const r3d_vtx_t *a, const r3d_vtx_t *b, const r3d_vtx_t *c)
{
    rage128_gfx3d_t     *g  = (rage128_gfx3d_t *) dev->gfx3d;
    const gfx3d_state_t *st = state_of(dev, g, rs);

    g->draws++;
    if (!g->drawless)
        draw_tri(dev, g, rs, st, a, b, c);
}

/* A point is drawn as a one-pixel square made of two triangles, with its
   attributes copied to all four corners, so every gradient is zero. Mesa
   r128 also draws its points and lines as triangles (the note above
   r128RasterPrimitive in r128_tris.c). The chip's point footprint and
   size are not documented. */
static void
point_tris(const r3d_vtx_t *p, r3d_vtx_t v[6])
{
    r3d_vtx_t p0 = *p, p1 = *p, p2 = *p, p3 = *p;

    p0.x -= 0.5f;
    p0.y -= 0.5f;
    p1.x += 0.5f;
    p1.y -= 0.5f;
    p2.x += 0.5f;
    p2.y += 0.5f;
    p3.x -= 0.5f;
    p3.y += 0.5f;
    v[0] = p0;
    v[1] = p1;
    v[2] = p2;
    v[3] = p0;
    v[4] = p2;
    v[5] = p3;
}

void
rage128_gfx3d_point(rage128_t *dev, const rage128_raster_state_t *rs, const r3d_vtx_t *p)
{
    rage128_gfx3d_t     *g  = (rage128_gfx3d_t *) dev->gfx3d;
    const gfx3d_state_t *st = state_of(dev, g, rs);
    r3d_vtx_t            q[6];

    g->draws++;
    if (g->drawless)
        return;
    point_tris(p, q);
    draw_tri(dev, g, rs, st, &q[0], &q[1], &q[2]);
    draw_tri(dev, g, rs, st, &q[3], &q[4], &q[5]);
}

/* A line takes its end as the third vertex, so a flat-shading choice of
   the last vertex lands on its end. SETUP_CNTL SU_POLY_LINE (bit 18)
   marks a line that is not the last of a polyline (CCE 3D supplement,
   SETUP_CNTL), and the setup engine writes the matching DP_CNTL
   POLY_LINE bit (RRG: DP_CNTL, p. 3-166 / PDF 184). The model leaves out
   the last pixel of such a line so the shared vertex is drawn once, by
   the next segment; the guide does not spell this out. A line whose ends
   are one point draws nothing; what the chip draws for it is not
   documented. */
void
rage128_gfx3d_line(rage128_t *dev, const rage128_raster_state_t *rs, const r3d_vtx_t *a, const r3d_vtx_t *b)
{
    rage128_gfx3d_t       *g     = (rage128_gfx3d_t *) dev->gfx3d;
    const gfx3d_state_t   *st    = state_of(dev, g, rs);
    const r3d_vtx_t *const vv[3] = { a, b, b };
    gfx3d_vertex_t         v[3];

    g->draws++;
    if (g->drawless || ((a->x == b->x) && (a->y == b->y)))
        return;
    vertices_of(rs, vv, v);
    take(g);
    arenas_at_draw(dev, g);
    gfx3d_line(g->renderer, st, &v[0], &v[1], !(rs->t3d.setup_cntl & (1u << 18)), 0.5f);
    drawn(dev, g, st, v);
    give(g);
}

int
rage128_gfx3d_deferred(const rage128_t *dev)
{
    const rage128_gfx3d_t *g = (const rage128_gfx3d_t *) dev->gfx3d;

    return g && holds(g);
}

int
rage128_gfx3d_defers(const rage128_t *dev)
{
    const rage128_gfx3d_t *g = (const rage128_gfx3d_t *) dev->gfx3d;

    return g && g->batches;
}

void
rage128_gfx3d_synchronize(rage128_t *dev)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;

    if (!g || !holds(g))
        return;
    take(g);
    gfx3d_synchronize(g->renderer);
    mark_drawn(dev, g);
    g->staged = 0; /* the flush that runs this writes the staged targets back next */
    atomic_store(&g->live, 0);
    give(g);
}

void
rage128_gfx3d_cpu_reads(rage128_t *dev, uint32_t offset, uint32_t size)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;
    int              live;

    if (!g || !guarded(g, offset, size))
        return;
    take(g);
    if (atomic_load(&g->live)) {
        live = gfx3d_synchronize_range(g->renderer, offset, size);
        if (live)
            mark_landed(dev, g, offset, (uint32_t) (((uint64_t) offset + size < 0xffffffffull) ? (offset + size) : 0xffffffffu));
        else
            mark_drawn(dev, g);
        atomic_store(&g->live, live);
    }
    give(g);
}

/* While the lane holds draws every store is told: not only one into
   their targets, but one into bytes a later draw samples as a texture,
   which the renderer compares with its copy only after a store. A
   renderer that holds nothing back compares video memory with its
   copies before it next draws. */
void
rage128_gfx3d_cpu_written(rage128_t *dev, uint32_t offset, uint32_t size)
{
    rage128_gfx3d_t *g = (rage128_gfx3d_t *) dev->gfx3d;

    if (!g || !atomic_load(&g->live))
        return;
    take(g);
    gfx3d_cpu_written(g->renderer, offset, size);
    give(g);
}

#ifdef REG_HARNESS
/* Primitives the lane has taken, for the register harness. */
uint64_t
rage128_harness_gfx3d_draws(rage128_t *dev)
{
    const rage128_gfx3d_t *g = (const rage128_gfx3d_t *) dev->gfx3d;

    return g ? g->draws : 0;
}
#endif
