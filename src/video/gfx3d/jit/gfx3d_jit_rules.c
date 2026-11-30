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
#include "jit/gfx3d_jit_rules.h"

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
    };

    if (((size_t) format >= (sizeof(table) / sizeof(table[0]))) || !table[format].bytes)
        return 0;
    *l = table[format];
    return 1;
}

uint32_t
gfx3d_jit_step_adds(gfx3d_format_t format, uint32_t d)
{
    unsigned int bits[3];
    uint32_t     adds = 0;

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return 0;
    for (unsigned int i = 0; i < 3; i++)
        adds |= ((d * (256u >> bits[i])) >> 4) << (16 - 8 * i);
    return adds;
}

int
gfx3d_jit_covered(const gfx3d_state_t *st, gfx3d_jit_layout_t *layout)
{
    const int depth = st->depth_test || st->depth_write;

    if (st->textures > GFX3D_MAX_TEXTURES)
        return 0;
    if (!gfx3d_jit_layout_of(st->color_format, layout) || (st->color_buffer.pitch > 0x7fffffff))
        return 0;
    if (depth
        && ((st->depth_buffer.pitch > 0x7fffffff) || ((st->depth_bits != 16) && (st->depth_bits != 24) && (st->depth_bits != 32))))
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

/* the sources a combine part reads: its own, and the alpha part's its factor or add may take */
static int
combine_reads(const gfx3d_unit_t *u, const gfx3d_combine_t *c, gfx3d_source_t s)
{
    if ((c->local == s) || (!c->zero_other && (c->other == s)))
        return 1;
    if ((c->factor == GFX3D_FACTOR_OTHER_ALPHA) && (u->alpha.other == s))
        return 1;
    if (((c->factor == GFX3D_FACTOR_LOCAL_ALPHA) || (c->add == GFX3D_ADD_LOCAL_ALPHA)) && (u->alpha.local == s))
        return 1;
    return 0;
}

/* The unit reads the source. */
int
gfx3d_jit_unit_reads(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return combine_reads(u, &u->rgb, s) || combine_reads(u, &u->alpha, s);
}

/* The unit weighs by the factor. */
int
gfx3d_jit_unit_weighs(const gfx3d_unit_t *u, gfx3d_factor_t f)
{
    return (u->rgb.factor == f) || (u->alpha.factor == f);
}

static int
combine_passes(const gfx3d_combine_t *c, gfx3d_source_t s)
{
    return (c->other == s) && !c->zero_other && !c->sub_local && (c->factor == GFX3D_FACTOR_ZERO) && c->one_minus
        && (c->add == GFX3D_ADD_NONE) && !c->invert;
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

    if (st->textures || st->fog || st->color_buffer.tiled)
        return 0;
    if ((st->depth_test || st->depth_write) && (st->depth_buffer.tiled || (st->depth_bits > 24)))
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

int
gfx3d_jit_stage_inline(const gfx3d_state_t *st, unsigned int i)
{
    const gfx3d_texture_t *tex = &st->texture[i];
    gfx3d_jit_layout_t     layout;

    return !tex->layout && !(tex->tiled_levels && (tex->format == GFX3D_FMT_CI4))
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
