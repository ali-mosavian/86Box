/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what a span compiler decides about a
 *          state, the same on every host.
 *
 *          Based on the ATI Rage 128's span JIT rules
 *          (src/include/86box/vid_ati_rage128_codegen_rules.h),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "software/jit/gfx3d_jit_rules.h"

int
gfx3d_jit_layout_of(gfx3d_format_t format, gfx3d_jit_layout_t *l)
{
    static const gfx3d_jit_layout_t table[] = {
        [GFX3D_FMT_RGB565]   = { 2, { { 0, 0 }, { 5, 11 }, { 6, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB1555] = { 2, { { 1, 15 }, { 5, 10 }, { 5, 5 }, { 5, 0 } } },
        [GFX3D_FMT_XRGB1555] = { 2, { { 0, 0 }, { 5, 10 }, { 5, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB4444] = { 2, { { 4, 12 }, { 4, 8 }, { 4, 4 }, { 4, 0 } }  },
        [GFX3D_FMT_XRGB8888] = { 4, { { 0, 0 }, { 8, 16 }, { 8, 8 }, { 8, 0 } }  },
        [GFX3D_FMT_ARGB8888] = { 4, { { 8, 24 }, { 8, 16 }, { 8, 8 }, { 8, 0 } } },
        [GFX3D_FMT_RGBA8888] = { 4, { { 8, 0 }, { 8, 24 }, { 8, 16 }, { 8, 8 } } },
    };

    if (((size_t) format >= (sizeof(table) / sizeof(table[0]))) || !table[format].bytes)
        return 0;
    *l = table[format];
    return 1;
}

int
gfx3d_jit_layout_is(const gfx3d_jit_layout_t *l, gfx3d_format_t format)
{
    gfx3d_jit_layout_t own;

    return gfx3d_jit_layout_of(format, &own) && !memcmp(l, &own, sizeof(own));
}

uint32_t
gfx3d_jit_step_adds(gfx3d_format_t format, uint32_t d)
{
    return gfx3d_dither_adds(format, GFX3D_DITHER_TRUNCATED, d);
}

int
gfx3d_jit_full_range(const gfx3d_state_t *st)
{
    return (st->dither == GFX3D_DITHER_FULL_RANGE) || (st->dither == GFX3D_DITHER_FULL_RANGE_GREEN);
}

uint32_t
gfx3d_jit_dither_entry(const gfx3d_state_t *st, unsigned int row, unsigned int column)
{
    const uint32_t t = gfx3d_dither_threshold(st, (int) column, (int) row);

    return gfx3d_jit_full_range(st) ? (t * 0x010101u) : gfx3d_dither_adds(st->color_format, st->dither, t);
}

/* The dithers a compiler emits: every one on x86-64; on arm64, so far, the 4x4 table's step adds alone. */
static int
dither_compiled(const gfx3d_state_t *st)
{
#if defined(GFX3D_JIT_ARM64)
    return (st->dither == GFX3D_DITHER_NONE)
        || ((st->dither == GFX3D_DITHER_TRUNCATED) && (st->dither_matrix == GFX3D_DITHER_4X4) && !st->dither_red_max);
#else
    (void) st;
    return 1;
#endif
}

/* The blends and destination keys a compiler emits: on x86-64 every product and arithmetic, the constant factors,
   and the keys EQUAL and NOT_EQUAL; on arm64, so far, the rounded terms of the other factors and no key. Neither has a
   destination with the dither taken back, the colour before the fog as a factor, a signed operation or a key of
   ranges. */
static int
blend_compiled(const gfx3d_state_t *st)
{
#if defined(GFX3D_JIT_ARM64)
    const int arm64 = 1;
#else
    const int arm64 = 0;
#endif

    if (st->dest_key.mode != GFX3D_KEY_OFF)
        if (arm64 || ((st->dest_key.mode != GFX3D_KEY_EQUAL) && (st->dest_key.mode != GFX3D_KEY_NOT_EQUAL)))
            return 0;
    if (!st->blend)
        return 1;
    if (st->dither_subtract || (st->blend_src == GFX3D_BLEND_PREFOG_COLOR) || (st->blend_dst == GFX3D_BLEND_PREFOG_COLOR)
        || gfx3d_blend_op_signed(st->blend_op))
        return 0;
    return !arm64
        || ((st->blend_arithmetic == GFX3D_BLEND_TERMS) && (st->blend_product == GFX3D_PRODUCT_ROUND)
            && !gfx3d_blend_constant(st->blend_src) && !gfx3d_blend_constant(st->blend_dst));
}

/* The keys of a texture are those a compiler compares: none, or the first alone, on every texel the filter reads,
   of a texture whose texels keep the alpha they store and whose keyed texels count as 0. */
static int
keys_compiled(const gfx3d_texture_t *tex)
{
    return !gfx3d_texture_keyed(tex) || (!tex->key_nearest && (tex->key_rule == GFX3D_KEY_RULE_ZERO) && !tex->opaque && (tex->key[1].func == GFX3D_CMP_NEVER));
}

/* A unit the state draws with reads the source. */
static int
combiner_reads(const gfx3d_state_t *st, gfx3d_source_t s)
{
    const gfx3d_unit_t *units[GFX3D_JIT_UNITS];
    const unsigned int  n = gfx3d_jit_pixel_units(st, &st->combiner, units);

    for (unsigned int i = 0; i < n; i++)
        if (gfx3d_jit_unit_reads(units[i], s))
            return 1;
    return 0;
}

#if defined(GFX3D_JIT_ARM64)
/* Every unit the state draws with takes the combiner's product, and no operand quantized. */
static int
units_plain(const gfx3d_state_t *st)
{
    const gfx3d_unit_t *units[GFX3D_JIT_UNITS];
    const unsigned int  n = gfx3d_jit_pixel_units(st, &st->combiner, units);

    for (unsigned int i = 0; i < n; i++)
        if (!gfx3d_unit_plain(units[i]))
            return 0;
    return 1;
}
#else
/* A part weighs by a quantized c under a product other than GFX3D_PRODUCT_SHIFT, whose -1 a compiler does not weigh. */
static int
quantized_factor(const gfx3d_combine_t *k, gfx3d_product_t product)
{
    return k->c.quantize && ((k->own_product ? k->product : product) != GFX3D_PRODUCT_SHIFT);
}
#endif

/* The combiners a compiler emits: on x86-64 every product, a unit's own, SELECTED's bits and quantized operands, but a
   quantized c under a product other than GFX3D_PRODUCT_SHIFT; on arm64, so far, the combiner's rounding or shifting
   product in every unit, nothing quantized and SELECTED by bit 7. */
static int
combine_compiled(const gfx3d_state_t *st)
{
#if defined(GFX3D_JIT_ARM64)
    return (st->combiner.product != GFX3D_PRODUCT_TRUNCATE) && !st->combiner.select_bits && units_plain(st);
#else
    const gfx3d_unit_t *units[GFX3D_JIT_UNITS];
    const unsigned int  n = gfx3d_jit_pixel_units(st, &st->combiner, units);

    for (unsigned int i = 0; i < n; i++)
        if (quantized_factor(&units[i]->rgb, st->combiner.product) || quantized_factor(&units[i]->alpha, st->combiner.product))
            return 0;
    return 1;
#endif
}

int
gfx3d_jit_covered(const gfx3d_state_t *st, gfx3d_jit_layout_t *layout)
{
    const int depth = st->depth_test || st->depth_write;

    if ((st->textures > GFX3D_JIT_TEXTURES) || gfx3d_bumps(st) || st->stencil_test || st->stipple || st->fog_from_table
        || st->register_combine || (st->combine && (gfx3d_combiner_keyed(&st->combiner) || combiner_reads(st, GFX3D_SOURCE_DETAIL)))
        || (st->depth_source != GFX3D_DEPTH_Z) || (st->depth_slope_bias != 0.0f)
        || st->depth_bias || st->depth_test_constant || st->alpha_in_depth || (st->dest_alpha == GFX3D_DEST_ALPHA_ADD)
        || st->color_constant || (st->rop != GFX3D_ROP_SRCCOPY) || !blend_compiled(st) || st->count_pixels
        || (st->combine && !combine_compiled(st))
        || !dither_compiled(st)) /* on the interpreter */
        return 0;
    for (unsigned int i = 0; i < st->textures; i++)
        if (!keys_compiled(&st->texture[i]) || gfx3d_texture_split(&st->texture[i]) || st->texture[i].cube
            || !gfx3d_wrap_plain(st->texture[i].wrap_s) || !gfx3d_wrap_plain(st->texture[i].wrap_t) || st->texture[i].byte_xor
            || st->texture[i].signed_channels || (st->texture[i].format == GFX3D_FMT_L6V5U5))
            return 0;
    if (!gfx3d_jit_layout_of(st->color_format, layout) || (st->color_buffer.pitch > 0x7fffffff) || st->color_buffer.memory
        || !gfx3d_layout_rows(st->color_buffer.layout) || st->color_buffer.byte_xor)
        return 0;
    if (depth
        && ((st->depth_buffer.pitch > 0x7fffffff) || st->depth_buffer.memory || !gfx3d_layout_rows(st->depth_buffer.layout)
            || st->depth_buffer.byte_xor || ((st->depth_bits != 16) && (st->depth_bits != 24) && (st->depth_bits != 32))))
        return 0;
    return 1;
}

unsigned int
gfx3d_jit_pixel_units(const gfx3d_state_t *st, const gfx3d_combiner_t *c, const gfx3d_unit_t *units[GFX3D_JIT_UNITS])
{
    unsigned int n = 0;

    for (unsigned int i = 0; i < st->textures; i++)
        units[n++] = &c->stage[i];
    units[n++] = &c->color;
    if (st->fog)
        units[n++] = &c->fog;
    return n;
}

static int
combine_reads(const gfx3d_combine_t *c, gfx3d_source_t s)
{
    return (c->a.source == s) || (c->b.source == s) || (c->c.source == s) || (c->d.source == s);
}

/* The unit reads the source. */
int
gfx3d_jit_unit_reads(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return combine_reads(&u->rgb, s) || combine_reads(&u->alpha, s);
}

/* The operand is the source as it is, or with complement 255 less it; not quantized. */
static int
operand_is(const gfx3d_operand_t *o, gfx3d_source_t s, int complement)
{
    return (o->source == s) && !o->alpha && ((o->complement != 0) == (complement != 0)) && !o->quantize;
}

/* a * 255: a times one, whichever the product */
static int
combine_passes(const gfx3d_combine_t *c, gfx3d_source_t s)
{
    return operand_is(&c->a, s, 0) && operand_is(&c->b, GFX3D_SOURCE_ZERO, 0) && operand_is(&c->c, GFX3D_SOURCE_ZERO, 1)
        && operand_is(&c->d, GFX3D_SOURCE_ZERO, 0) && !c->signed_add && !c->scale && !c->invert;
}

/* The unit gives the source as it is, colour and alpha. */
int
gfx3d_jit_unit_passes(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return combine_passes(&u->rgb, s) && combine_passes(&u->alpha, s);
}

int
gfx3d_jit_soa(const gfx3d_state_t *st)
{
    gfx3d_combiner_t c;

    if (st->textures || st->fog || (st->color_buffer.layout == GFX3D_LAYOUT_TILES) || gfx3d_jit_full_range(st) || st->dither_red_max
        || (st->dest_key.mode != GFX3D_KEY_OFF) || (st->blend && ((st->blend_arithmetic != GFX3D_BLEND_TERMS) || (st->blend_product != GFX3D_PRODUCT_ROUND))))
        return 0;
    if ((st->depth_test || st->depth_write) && ((st->depth_buffer.layout == GFX3D_LAYOUT_TILES) || (st->depth_bits > 24) || st->depth_shift))
        return 0;
    gfx3d_combiner_of(st, &c);
    return gfx3d_jit_unit_passes(&c.color, GFX3D_SOURCE_ITERATED);
}

int
gfx3d_jit_indexed(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_CI4) || (format == GFX3D_FMT_CI8);
}

gfx3d_jit_decode_t
gfx3d_jit_decode_of(const gfx3d_texture_t *tex, gfx3d_jit_layout_t *layout)
{
    if (gfx3d_jit_indexed(tex->format))
        return tex->palette ? GFX3D_JIT_DECODE_PALETTE : GFX3D_JIT_DECODE_TABLE;
    if (gfx3d_format_planar(tex->format)) /* a texel of three planes */
        return GFX3D_JIT_DECODE_NONE;
    if (gfx3d_bytes_per_pixel(tex->format) == 1)
        return GFX3D_JIT_DECODE_TABLE;
    if (tex->format == GFX3D_FMT_RGB888)
        return GFX3D_JIT_DECODE_RGB888;
    return gfx3d_jit_layout_of(tex->format, layout) ? GFX3D_JIT_DECODE_LAYOUT : GFX3D_JIT_DECODE_NONE;
}

/* The filter weighs bilinear taps in signed words. */
static int
weighs_in_words(const gfx3d_texture_t *tex, gfx3d_filter_t filter)
{
    return (filter != GFX3D_FILTER_LINEAR) || (tex->weight_bits < 8);
}

/* The filter and level of detail rules and the orders a compiler samples in the span: on x86-64 every filter rule,
   GFX3D_LOD_FOOTPRINT, GFX3D_LOD_TRIANGLE_W of a level of detail not fixed, and an order of levels in rows; on arm64,
   so far, GFX3D_FILTER_RULE_FLOOR and GFX3D_LOD_FOOTPRINT without an order. Neither samples GFX3D_MIP_OTHER_ALPHA, a
   rule of spans a triangle takes as GFX3D_MIP_LINEAR. */
static int
rules_inline(const gfx3d_texture_t *tex)
{
    if (tex->mip_filter == GFX3D_MIP_OTHER_ALPHA)
        return 0;
#if defined(GFX3D_JIT_ARM64)
    return !tex->order && (tex->filter_rule == GFX3D_FILTER_RULE_FLOOR) && (tex->lod_rule == GFX3D_LOD_FOOTPRINT);
#else
    return (!tex->order || !tex->tiled_levels)
        && ((tex->lod_rule == GFX3D_LOD_FOOTPRINT) || ((tex->lod_rule == GFX3D_LOD_TRIANGLE_W) && !tex->fixed_lod));
#endif
}

int
gfx3d_jit_stage_inline(const gfx3d_state_t *st, unsigned int i)
{
    const gfx3d_texture_t *tex = &st->texture[i];
    gfx3d_jit_layout_t     layout;

    return !gfx3d_layout_morton(tex->layout) && rules_inline(tex) && !gfx3d_texture_anisotropic(tex)
        && !(tex->tiled_levels && (tex->format == GFX3D_FMT_CI4)) && !(tex->memory && tex->memory->pages)
        && (gfx3d_jit_decode_of(tex, &layout) != GFX3D_JIT_DECODE_NONE) && weighs_in_words(tex, tex->min_filter)
        && weighs_in_words(tex, tex->mag_filter);
}

void
gfx3d_jit_level_tiles(const gfx3d_texture_t *tex, unsigned int level, uint32_t *rows, uint32_t *step)
{
    const unsigned int log2_rows = gfx3d_level_tiled(tex, level) ? tex->log2_tile_height : 0;

    *rows = (1u << log2_rows) - 1;
    *step = 1u << (tex->log2_tile_width + log2_rows);
}
