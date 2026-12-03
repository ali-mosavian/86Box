/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 2D engine: its operations as gfx3d blits. The
 *          engine's registers make one blit of an operation: its
 *          destination and clip, the mono bit's sources and mixes, the
 *          pattern, the colour compare, the write mask, the polygon
 *          boundary and packed 24 bpp. The engine's walk gives the
 *          rectangles, a piece of a row, a block of rows or a pixel of a
 *          line each, and the host data and mono bits those read, staged.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include "vid_ati_mach64.h"

/* DP_MIX's mixes 0-Fh as raster operations of S and D (RRG 3-35). */
static const uint8_t mix_rops[16] = { 0x55, 0x00, 0xff, 0xaa, 0x33, 0x66, 0x99, 0xcc,
                                      0x77, 0xbb, 0xdd, 0xee, 0x88, 0x44, 0x22, 0x11 };

/* What a pixel of a mix stores: 0-Fh its raster operation, 17h (D + S) / 2 in DP_CHAIN_MASK's pieces, the rest D as
   it is (RRG 3-35, 3-37). */
static gfx3d_blit_outcome_t
mix_outcome(int mix)
{
    gfx3d_blit_outcome_t outcome = { GFX3D_BLIT_STORE_ROP, 0xaa };

    if (mix < 16)
        outcome.rop = mix_rops[mix];
    else if (mix == 0x17)
        outcome.action = GFX3D_BLIT_STORE_AVERAGE;
    return outcome;
}

/* The format a pixel of a width (mach64_width) is drawn in: of its bits, raw. */
static gfx3d_format_t
width_format(int size)
{
    switch (size) {
        case WIDTH_1BIT:
            return GFX3D_FMT_I1;
        case WIDTH_4BIT:
            return GFX3D_FMT_I4;
        case 0:
            return GFX3D_FMT_RGB332;
        case 1:
            return GFX3D_FMT_RGB565;
        default:
            return GFX3D_FMT_ARGB8888;
    }
}

/* The engine's pixels of a width from pixel address offset on, rows pitch pixels apart, in video memory, whose
   addresses wrap as the engine masks them. */
static void
engine_surface(const mach64_t *mach64, uint32_t offset, uint32_t pitch, int size, gfx3d_surface_t *sf)
{
    const uint32_t bits = (uint32_t) mach64_pix_bits(size);

    memset(sf, 0, sizeof(gfx3d_surface_t));
    sf->buffer.offset = (uint32_t) (((uint64_t) offset * bits) >> 3);
    sf->buffer.pitch  = (pitch * bits) >> 3;
    sf->format        = width_format(size);
    sf->wrap          = 1;
    sf->lsb_first     = !!(mach64->dp_pix_width & DP_BYTE_PIX_ORDER);
}

/* Mono bits of video memory from bit address offset on, as the engine reads 1 bpp; the bits of offset past its byte
   are the caller's to add to each column. */
static void
engine_bits(uint32_t offset, gfx3d_surface_t *sf)
{
    memset(sf, 0, sizeof(gfx3d_surface_t));
    sf->buffer.offset = offset >> 3;
    sf->format        = GFX3D_FMT_I1;
    sf->wrap          = 1;
}

/* Whether a colour pattern is on: 4x2 or 8x1 (PAT_CNTL), or the VT-B's 8x8x8 brush for a blit source of 8 bpp. */
static int
colour_pattern(const mach64_t *mach64)
{
    return (mach64->pat_cntl & 6) != 0;
}

static int
brush(const mach64_t *mach64)
{
    return (mach64->accel.src_size == 0) && mach64->chip->gui_vtb && (mach64->src_cntl & SRC_8x8x8_BRUSH);
}

/* The colour pattern as P: 4x2 [y & 1][x & 3], 8x1 [x & 7] or the brush's 8x8 [y & 7][x & 7], each pixel a byte. */
static void
pattern_colour(const mach64_t *mach64, int use_brush, gfx3d_pattern_t *pat)
{
    pat->kind = GFX3D_PATTERN_COLOR;
    if (use_brush) {
        pat->log2_width  = 3;
        pat->log2_height = 3;
        for (int i = 0; i < 64; i++)
            pat->pixels[i] = mach64->accel.pattern_clr8x8[i >> 3][i & 7];
    } else if (mach64->pat_cntl & 2) {
        pat->log2_width  = 2;
        pat->log2_height = 1;
        for (int i = 0; i < 8; i++)
            pat->pixels[i] = mach64->accel.pattern_clr4x2[i >> 2][i & 3];
    } else {
        pat->log2_width  = 3;
        pat->log2_height = 0;
        for (int i = 0; i < 8; i++)
            pat->pixels[i] = mach64->accel.pattern_clr8x1[i];
    }
}

/* The 8x8 mono pattern as P's bits, as the engine latched it: PAT_REG0 and PAT_REG1 in DP_BYTE_PIX_ORDER when
   PAT_CNTL's mono pattern was on, the last one latched else (PRG 2-36). */
static void
pattern_mono(const mach64_t *mach64, gfx3d_pattern_t *pat)
{
    pat->kind        = GFX3D_PATTERN_MONO;
    pat->log2_width  = 3;
    pat->log2_height = 3;
    pat->lsb_first   = 1;
    pat->foreground  = 1;
    for (int y = 0; y < 8; y++) {
        pat->rows[y] = 0;
        for (int x = 0; x < 8; x++)
            pat->rows[y] |= (uint32_t) (mach64->accel.pattern[y][x] & 1) << x;
    }
}

/* The source a mono bit's branch takes its S from (DP_SRC), as a gfx3d branch; *blit set when it reads the blit's
   source. */
static void
branch_of(const mach64_t *mach64, int source, int mix, int use_brush, gfx3d_blit_branch_t *branch, int *blit)
{
    branch->outcome = mix_outcome(mix);
    branch->source  = GFX3D_BRANCH_VALUE;
    branch->value   = 0; /* the GT's scaler or 3D source, and a pattern that is off */
    switch (source) {
        case SRC_BG:
            branch->value = mach64->accel.dp_bkgd_clr;
            break;
        case SRC_FG:
            branch->value = mach64->accel.dp_frgd_clr;
            break;
        case SRC_HOST:
            branch->source = GFX3D_BRANCH_SOURCE;
            *blit          = 1;
            break;
        case SRC_BLITSRC:
            if (use_brush)
                branch->source = GFX3D_BRANCH_PATTERN;
            else {
                branch->source = GFX3D_BRANCH_SOURCE;
                *blit          = 1;
            }
            break;
        case SRC_PAT:
            if (colour_pattern(mach64))
                branch->source = GFX3D_BRANCH_PATTERN;
            break;
        default:
            break;
    }
}

/* MEM_BNDRY_EN: no pixel whose first byte lies below the boundary is drawn (PRG 2-65), as clip rectangles that
   leave out the rows wholly below it and the part of its row, of a destination whose rows lie in [0, pitch). */
static void
boundary_clip(const mach64_t *mach64, gfx3d_blit_t *op)
{
    const uint32_t bits  = (uint32_t) mach64_pix_bits(mach64->accel.dst_size);
    const int64_t  below = (((int64_t) mach64_mem_bndry(mach64) * 8) + bits - 1) / bits - mach64->accel.dst_offset;
    const int64_t  pitch = mach64->accel.dst_pitch;
    int64_t        rows;

    if (!mach64_mem_bndry_en(mach64) || (below <= 0) || !pitch)
        return;
    rows             = below / pitch;
    op->clip_rect[0] = (gfx3d_clip_rect_t) { INT_MIN, INT_MIN, INT_MAX, (int) rows, 1 };
    op->clip_rect[1] = (gfx3d_clip_rect_t) { INT_MIN, (int) rows, (int) (below - rows * pitch), (int) rows + 1, 1 };
    op->clip_rects   = 2;
}

/* The steps a source walks its texels at: one a pixel, or under SRC_LINEAR_EN right to left one back a pixel, the
   linear source counting up as the destination walks down. */
static gfx3d_step_t
walk_step(const mach64_t *mach64, int line)
{
    static const gfx3d_step_t copy   = { 0, 1, 1, INT32_MAX, 0 };
    static const gfx3d_step_t mirror = { 0, 0xffffffffu, 1, INT32_MAX, 1 };

    return (!line && (mach64->src_cntl & SRC_LINEAR_EN) && (mach64->accel.xinc < 0)) ? mirror : copy;
}

void
mach64_2d_begin(mach64_t *mach64, int line)
{
    mach64_2d_batch_t *batch   = mach64->batch2d;
    gfx3d_blit_t      *op      = &batch->op;
    const int          mono    = mach64->accel.source_mix;
    const int          bg      = mach64->accel.source_bg;
    const int          fg      = mach64->accel.source_fg;
    const int          brushed = brush(mach64) && ((bg == SRC_BLITSRC) || (fg == SRC_BLITSRC));
    const int          colour  = brushed || (colour_pattern(mach64) && ((bg == SRC_PAT) || (fg == SRC_PAT)));
    const uint32_t     chain   = (mach64->chain_mask & 0x7fff) | 0x8000;
    const int          linear  = !line && (mach64->src_cntl & SRC_LINEAR_EN);
    int                blit    = 0;

    gfx3d_blit_reset(op);
    batch->count  = 0;
    batch->line   = line;
    batch->staged = 0;
    engine_surface(mach64, mach64->accel.dst_offset, mach64->accel.dst_pitch, mach64->accel.dst_size, &op->dst);
    op->order       = GFX3D_BLIT_WALKED; /* each pixel reads what those before it wrote */
    op->x_reverse   = mach64->accel.xinc < 0;
    op->y_reverse   = mach64->accel.yinc < 0;
    op->clip_left   = mach64->accel.sc_left;
    op->clip_right  = mach64->accel.sc_right + 1;
    op->clip_top    = mach64->accel.sc_top;
    op->clip_bottom = mach64->accel.sc_bottom + 1;
    boundary_clip(mach64, op);
    op->write_mask     = mach64->accel.write_mask;
    op->average_breaks = chain | (chain << 16);

    /* P: the colour pattern a branch reads, else the mono pattern the mono bit is */
    if (colour)
        pattern_colour(mach64, brushed, &op->pattern);
    else if (mono == MONO_SRC_PAT)
        pattern_mono(mach64, &op->pattern);
    else
        op->pattern.kind = GFX3D_PATTERN_SOLID;

    /* the mono bit: always set (a pattern but a mono one gives 1), the mono pattern's, or bits staged or in memory */
    batch->stage_bits = (mono == MONO_SRC_HOST) || ((mono == MONO_SRC_PAT) && (colour || line));
    op->select.kind   = GFX3D_SELECT_PATTERN;
    if (batch->stage_bits) {
        op->select.kind                  = GFX3D_SELECT_MONO;
        op->select.surface.buffer.memory = &batch->bits_mem;
        op->select.bit_pitch             = MACH64_2D_STAGED;
        op->select.lsb_first             = 1;
    } else if (mono == MONO_SRC_BLITSRC) { /* a linear source has no rows */
        op->select.kind = GFX3D_SELECT_MONO;
        engine_bits(mach64->accel.src_offset, &op->select.surface);
        op->select.bit_pitch = linear ? 0 : mach64->accel.src_pitch;
        op->select.lsb_first = !!(mach64->dp_pix_width & DP_BYTE_PIX_ORDER);
        op->select.x         = walk_step(mach64, line);
    }
    branch_of(mach64, bg, mach64->accel.mix_bg, brushed, &op->select.branch[0], &blit);
    branch_of(mach64, fg, mach64->accel.mix_fg, brushed, &op->select.branch[1], &blit);

    /* S: host data staged, or the blit source in memory; a solid one else, so that a branch's K meets the key */
    batch->stage_values = (fg == SRC_HOST) || ((fg != SRC_BLITSRC) && (bg == SRC_HOST));
    if (batch->stage_values) {
        op->source.kind                  = GFX3D_BLIT_SRC_SURFACE;
        op->source.surface.buffer.memory = &batch->values_mem;
        op->source.surface.format        = GFX3D_FMT_ARGB8888;
    } else if (blit) {
        op->source.kind = GFX3D_BLIT_SRC_SURFACE;
        engine_surface(mach64, mach64->accel.src_offset, linear ? 0 : mach64->accel.src_pitch, mach64->accel.src_size,
                       &op->source.surface);
        op->source.x = walk_step(mach64, line);
    } else
        op->source.kind = GFX3D_BLIT_SRC_SOLID;

    /* CLR_CMP: a match of the source's or the destination's colour stores nothing (RRG 3-41); TRUE nothing at all */
    if ((mach64->accel.clr_cmp_fn == 1) || (((mach64->accel.clr_cmp_fn == 4) || (mach64->accel.clr_cmp_fn == 5)) && (mach64->accel.clr_cmp_src < 2))) {
        gfx3d_color_key_t *key = mach64->accel.clr_cmp_src ? &op->source_key : &op->dest_key;

        for (int k = 0; k < 4; k++)
            if ((mach64->accel.clr_cmp_fn == 1) || (mach64->accel.clr_cmp_src ? (k & 2) : (k & 1)))
                op->outcome[k].action = GFX3D_BLIT_STORE_NOTHING;
        if (mach64->accel.clr_cmp_fn != 1) {
            key->mode = (mach64->accel.clr_cmp_fn == 5) ? GFX3D_KEY_EQUAL : GFX3D_KEY_NOT_EQUAL;
            key->mask = mach64->accel.clr_cmp_mask;
            key->key  = mach64->accel.clr_cmp_clr;
        }
    }

    if (line) /* "the line draw engine does not function in 24bpp packed mode" (PRG 4-7) */
        return;
    if ((mach64->dst_cntl & DST_24_ROT_EN) && (mach64->accel.dst_size == 0)) {
        op->triples.enable = 1;
        op->triples.phase  = (unsigned int) (((mach64->accel.rot0 - mach64->accel.dst_x_start) % 3 + 3) % 3);
    }
    if (mach64->dst_cntl & DST_POLYGON_EN) { /* the boundary at the source's place (PRG 2-43) */
        op->boundary.enable = 1;
        engine_bits(mach64->accel.poly_offset, &op->boundary.surface);
        op->boundary.bit_pitch     = mach64->accel.src_pitch;
        op->boundary.lsb_first     = !!(mach64->dp_pix_width & DP_BYTE_PIX_ORDER);
        op->boundary.x             = walk_step(mach64, line);
        op->boundary.last_edge_off = mach64->chip->gui_ct && (mach64->dst_cntl & DST_POLYGON_RTEDGE_DIS);
    }
}

void
mach64_2d_flush(mach64_t *mach64)
{
    mach64_2d_batch_t *batch = mach64->batch2d;

    if (!batch->count)
        return;
    batch->op.rects      = batch->rects;
    batch->op.rect_count = batch->count;
    mach64_gfx3d_blit(mach64->gfx3d, &batch->op);
    batch->count  = 0;
    batch->staged = 0;
}

int
mach64_2d_room(const mach64_t *mach64, unsigned int staged)
{
    const mach64_2d_batch_t *batch = mach64->batch2d;

    return (batch->count < MACH64_2D_RECTS) && ((batch->staged + staged) <= MACH64_2D_STAGED);
}

void
mach64_2d_stage(mach64_t *mach64, unsigned int at, uint32_t value, int bit)
{
    mach64_2d_batch_t *batch = mach64->batch2d;

    batch->values[at] = value;
    if (bit)
        batch->bits[at >> 3] |= (uint8_t) (1u << (at & 7));
    else
        batch->bits[at >> 3] &= (uint8_t) ~(1u << (at & 7));
    if (at >= batch->staged)
        batch->staged = at + 1;
}

void
mach64_2d_rect(mach64_t *mach64, int left, int top, int right, int bottom, int u, int v, int staged_at)
{
    mach64_2d_batch_t *batch = mach64->batch2d;
    gfx3d_blit_t      *op    = &batch->op;
    gfx3d_blit_rect_t *r;
    /* a host colour under a boundary keeps the rectangle's place in video memory, as the boundary's, its values read
       from where the column's are staged */
    const int      biased = batch->stage_values && op->boundary.enable;
    const uint32_t bias   = (uint32_t) staged_at - (uint32_t) u;

    if (biased && batch->count && (batch->bias != bias))
        mach64_2d_flush(mach64);
    if (biased) {
        batch->bias                      = bias;
        op->source.surface.buffer.offset = bias * 4;
    }
    r         = &batch->rects[batch->count++];
    r->left   = left;
    r->top    = top;
    r->right  = right;
    r->bottom = bottom;
    r->src_x  = (batch->stage_values && !biased) ? staged_at : u;
    r->src_y  = (batch->stage_values && !biased) ? 0 : v;
    r->sel_x  = batch->stage_bits ? staged_at : (int) ((uint32_t) u + (mach64->accel.src_offset & 7));
    r->sel_y  = batch->stage_bits ? 0 : v;
    if (batch->count == MACH64_2D_RECTS)
        mach64_2d_flush(mach64);
}

void
mach64_2d_init(mach64_t *mach64)
{
    mach64_2d_batch_t *batch = calloc(1, sizeof(mach64_2d_batch_t));

    if (!batch)
        fatal("Mach64: out of memory for the 2D engine\n");
    batch->values_mem.base = (uint8_t *) batch->values;
    batch->values_mem.size = sizeof(batch->values);
    batch->bits_mem.base   = batch->bits;
    batch->bits_mem.size   = sizeof(batch->bits);
    mach64->batch2d        = batch;
}

void
mach64_2d_close(mach64_t *mach64)
{
    free(mach64->batch2d);
    mach64->batch2d = NULL;
}
