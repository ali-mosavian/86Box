/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 front-end scaler (SCALE_3D_FCN 1): a scaled rectangle
 *          as a gfx3d blit, the Rage Pro's texture cache fills it makes, and
 *          the Rage XL's IDCT reconstruction through it.
 *
 * Authors: Avastrap2, <https://github.com/Avastrap2>
 *          Ali Mosavian
 *
 *          Copyright 2026 Avastrap2.
 *          Copyright 2026 Ali Mosavian.
 */
#include "vid_ati_mach64.h"
#include "vid_ati_mach64_3d.h"

/*
 * The front-end scaler (SCALE_3D_FCN 1), as a gfx3d blit. A scaled rectangle is started like a 2D one by the
 * destination size: its source is SCALE_Y_OFF, SCALE_WIDTH by SCALE_HEIGHT in SCALE_Y_PITCH, read at the X and Y
 * accumulators from SCALE_HACC and SCALE_VACC, which keep a 16-bit fraction as stored, the low four bits reserved; a
 * pixel past the source's edge repeats the edge. ATI's later Rage Pro and derivatives guide describes the Rage II/II+
 * scaler's filter as 2 taps with 4-bit coefficients, where the 1996 register guide says 5 bits; the later book is
 * taken here, the top four fraction bits, rounded, between the lines first.
 */

/* An accumulator's pixel: its integer part, rounded down. */
static int
mach64_scaler_accum_pixel(int32_t accumulator)
{
    int pixel = accumulator / 0x10000;

    if ((accumulator < 0) && (accumulator % 0x10000))
        pixel--;
    return pixel;
}

/* The scaler's two YUV 422 types: 11, VYUY 422, pairs of Y0 U Y1 V from the low byte up; 12, YVYU 422, pairs of U Y0
   V Y1 (PRG-215R3 8-7). */
static int
mach64_scaler_yuv422(int format)
{
    return (format == 11) || (format == 12);
}

/* The YUV sources: those and 14, AYUV 8888. */
static int
mach64_scaler_yuv(int format)
{
    return mach64_scaler_yuv422(format) || (format == 14);
}

/* A source type as gfx3d reads it, RGB8 (9) as Y8 (XL RRG 5-45); 0 for one the scaler does not read. */
static int
mach64_scaler_source_type(int format, gfx3d_format_t *type)
{
    switch (format) {
        case 2:
            *type = GFX3D_FMT_CI8;
            return 1;
        case 9:
            *type = GFX3D_FMT_Y8;
            return 1;
        case 11:
            *type = GFX3D_FMT_YUYV;
            return 1;
        case 12:
            *type = GFX3D_FMT_UYVY;
            return 1;
        case 14:
            *type = GFX3D_FMT_AYUV8888;
            return 1;
        case 3:
        case 4:
        case 6:
        case 7:
        case 8:
        case 15:
            *type = mach64_3d_gfx3d_format(format);
            return 1;
        default:
            return 0;
    }
}

/* A destination type: the 3D engine's, packed 24 bpp (5), RGB8 (9) and YUV 422; 0 for one the scaler does not
   write. */
static int
mach64_scaler_destination_type(int format, gfx3d_format_t *type)
{
    switch (format) {
        case 5:
            *type = GFX3D_FMT_RGB888;
            return 1;
        case 9:
            *type = GFX3D_FMT_Y8;
            return 1;
        case 11:
            *type = GFX3D_FMT_YUYV;
            return 1;
        case 12:
            *type = GFX3D_FMT_UYVY;
            return 1;
        case 2:
        case 3:
        case 4:
        case 6:
        case 7:
        case 8:
        case 15:
            *type = mach64_3d_gfx3d_format(format);
            return 1;
        default:
            return 0;
    }
}

/* A scaled rectangle's registers. The destination walks DST_X_DIR and DST_Y_DIR's way from DST_Y_X, pixel dx, dy of
   the walk the accumulators' start plus dx and dy of their increments. */
typedef struct mach64_scaler_t {
    int            src_format;
    int            dst_format;
    gfx3d_format_t src_type;
    gfx3d_format_t dst_type;
    uint32_t       src_base;
    uint32_t       src_pitch;
    int            src_width;
    int            src_height;
    int32_t        h_start;
    int32_t        uv_start;
    int32_t        v_start;
    uint32_t       x_inc; /* unsigned, 8.12 (RAGE PRO and Derivatives Programmer's Guide 8-14) */
    uint32_t       xuv_inc;
    uint32_t       y_inc;
    uint32_t       dst_base;
    uint32_t       dst_pitch;
    int            dst_x;
    int            dst_y;
    int            width;
    int            height;
    int            x_dir;
    int            y_dir;
    int            idct;  /* the Rage XL's IDCT adds its residual */
    int            intra; /* around 128 grey */
} mach64_scaler_t;

static void
mach64_scaler_decode(mach64_3d_t *ctx, mach64_scaler_t *sc)
{
    const mach64_t *mach64 = ctx->mach64;
    const uint32_t *regs   = ctx->regs;
    const uint32_t  cntl   = regs[SCALE_3D_CNTL >> 2];
    const int       blends = ((cntl >> ALPHA_FOG_SHIFT) & 3) == ALPHA_FOG_BLEND;

    sc->src_format = mach64_3d_src_format(mach64);
    sc->dst_format = mach64_3d_dst_format(mach64);
    sc->src_base   = regs[SCALE_Y_OFF >> 2] & ((mach64->chip->engine3d == MACH64_3D_PRO) ? ~3u : ~7u);
    sc->src_pitch  = regs[SCALE_Y_PITCH >> 2] & 0x1fff;
    sc->src_width  = (int) (regs[SCALE_WIDTH >> 2] & 0x1fff);
    sc->src_height = (int) (regs[SCALE_HEIGHT >> 2] & 0x1fff);
    sc->h_start    = mach64_3d_sign_extend(regs[SCALE_HACC >> 2], 21);
    sc->uv_start   = mach64_3d_sign_extend(regs[SCALE_UV_HACC >> 2], 21);
    sc->v_start    = mach64_3d_sign_extend(regs[SCALE_VACC >> 2], 21);
    sc->x_inc      = regs[SCALE_X_INC >> 2] & 0x00fffff0;
    sc->xuv_inc    = regs[SCALE_XUV_INC >> 2] & 0x00fffff0;
    sc->y_inc      = regs[SCALE_Y_INC >> 2] & 0x00fffff0;
    sc->dst_pitch  = ((mach64->dst_off_pitch >> 22) & 0x3ff) << 3;
    sc->dst_base   = (mach64->dst_off_pitch & 0xfffff) << 3;
    sc->dst_x      = mach64_3d_sign_extend(mach64->dst_y_x >> 16, 13);
    sc->dst_y      = mach64_3d_sign_extend(mach64->dst_y_x, 15);
    sc->width      = (int) ((mach64->dst_height_width >> 16) & 0x1fff);
    sc->height     = (int) (mach64->dst_height_width & 0x1fff);
    sc->x_dir      = (mach64->dst_cntl & DST_X_DIR) ? 1 : -1;
    sc->y_dir      = (mach64->dst_cntl & DST_Y_DIR) ? 1 : -1;
    /* inter draws add residuals to the scaled prediction; native intra draws reconstruct around 128 even with alpha
       blending disabled */
    sc->idct  = mach64->idct && (regs[RP_ALPHA_TST_CNTL >> 2] & RP_IDCT_EN) && (blends || ctx->idct_render_intra);
    sc->intra = sc->idct && ctx->idct_render_intra;
}

/* Whether a rectangle draws: a source and a destination of a type the scaler has, of a size. */
static int
mach64_scaler_draws(mach64_scaler_t *sc)
{
    return sc->src_width && sc->src_height && sc->src_pitch && sc->width && sc->height
        && mach64_scaler_source_type(sc->src_format, &sc->src_type) && mach64_scaler_destination_type(sc->dst_format, &sc->dst_type);
}

/* An RGB source into a YUV 422 destination, which RRG-G03300 table 5-9 does not list, and no guide gives equations
   for: BT.601, full range, U and V of B - Y and R - Y. */
static const gfx3d_rgb_yuv_matrix_t mach64_scaler_r2y = {
    .coef   = { { 77, 150, 29, 0 }, { 0, 0, 144, -144 }, { 183, 0, 0, -183 } },
    .offset = { 128,                128 << 8,            128 << 8            },
    .shift  = 8
};

/* Y8 (8) stores the luma of 77, 150 and 29 in 256ths, and RGB8 (9) the green (XL RRG 5-45). */
static const gfx3d_rgb_yuv_matrix_t mach64_scaler_intensity[2] = {
    { .coef = { { 77, 150, 29, 0 } }, .shift = 8 },
    { .coef = { { 0, 256, 0, 0 } },   .shift = 8 }
};

/* An accumulator as a held step of the blit: from start, inc a pixel along the walk, dir its way across n pixels from
   the edge of the rectangle the blit counts from, its pixel held to 0 to limit. */
static gfx3d_step_t
mach64_scaler_step(int32_t start, uint32_t inc, int dir, int n, int limit)
{
    gfx3d_step_t s;

    s.phase       = (dir > 0) ? (uint32_t) start : ((uint32_t) start + (uint32_t) (n - 1) * inc);
    s.step        = (dir > 0) ? inc : (0u - inc);
    s.denominator = 0x10000;
    s.limit       = limit;
    s.clamp       = 1;
    return s;
}

/* The source: its pixels from SCALE_Y_OFF, at the accumulators, the nearest with SCALE_PIX_REP or else filtered, and
   as colours: SCALE_PIX_EXPAND's channels, DP_CONVERSION_TEMP's YUV with APPLE_YUV_MODE's chroma, a YUV 422 one's at
   SCALE_UV_HACC and SCALE_XUV_INC, a pseudo-colour one's through the texture palette by DP_PIX_WIDTH's CI4 nibble. */
static void
mach64_scaler_source(mach64_3d_t *ctx, const mach64_scaler_t *sc, gfx3d_blit_source_t *src)
{
    const mach64_t *mach64 = ctx->mach64;
    const uint32_t  cntl   = ctx->regs[SCALE_3D_CNTL >> 2];

    src->kind                  = GFX3D_BLIT_SRC_SURFACE;
    src->surface.format        = sc->src_type;
    src->surface.buffer.offset = sc->src_base;
    src->surface.buffer.pitch  = sc->src_pitch * gfx3d_bytes_per_pixel(sc->src_type);
    src->surface.wrap          = 1;
    src->x                     = mach64_scaler_step(sc->h_start, sc->x_inc, sc->x_dir, sc->width, sc->src_width - 1);
    src->y                     = mach64_scaler_step(sc->v_start, sc->y_inc, sc->y_dir, sc->height, sc->src_height - 1);
    src->chroma_x              = mach64_scaler_step(sc->uv_start, sc->xuv_inc, sc->x_dir, sc->width, ((sc->src_width + 1) >> 1) - 1);
    src->filter                = (cntl & SCALE_PIX_REP) ? GFX3D_FILTER_NEAREST : GFX3D_FILTER_LINEAR;
    src->round                 = 1;
    src->weight_bits           = 4;
    src->rows_first            = 1;
    src->convert               = mach64_scaler_yuv(sc->src_format) ? GFX3D_CONVERT_YUV_FILTERED : GFX3D_CONVERT_CHANNELS;
    src->yuv                   = *mach64_y2r(mach64->dp_pix_width & DP_CONVERSION_TEMP);
    src->signed_chroma         = (cntl & APPLE_YUV_MODE) != 0;
    src->zero_extend           = !(cntl & SCALE_PIX_EXPAND);
    if (sc->src_type == GFX3D_FMT_CI8) {
        for (int i = 0; i < 256; i++)
            ctx->scaler_palette[i] = 0xff000000 | (ctx->texture_palette[mach64_3d_texture_palette_texel_index(mach64->dp_pix_width, (uint8_t) i)] & 0x00ffffff);
        src->palette = ctx->scaler_palette;
    }
}

/* An intra draw's source: 128 grey, which its residual is added to. */
static void
mach64_scaler_grey(mach64_3d_t *ctx, gfx3d_blit_source_t *src)
{
    static const gfx3d_step_t still = { 0, 0, 1, 0, 0 };

    memset(&src->surface, 0, sizeof(gfx3d_surface_t));
    src->surface.buffer.memory = &ctx->grey_mem;
    src->surface.format        = GFX3D_FMT_ARGB8888;
    src->x                     = still;
    src->y                     = still;
    src->filter                = GFX3D_FILTER_NEAREST;
    src->convert               = GFX3D_CONVERT_CHANNELS;
    src->zero_extend           = 0;
    src->palette               = NULL;
}

/* The Rage XL's IDCT_EN: the IDCT's residual takes the place of the destination in the blend, which becomes Src + Dst,
   clamped to 0-255 (XL/XC RRG: ALPHA_TST_CNTL, p. 5-19 / PDF 163), in every component the pixel has. Its residuals are
   staged by dx and dy of the walk: the rows its blocks reach, then a row of 0 for the rows past them. */
static void
mach64_scaler_residual(mach64_3d_t *ctx, const mach64_scaler_t *sc, gfx3d_blit_residual_t *res)
{
    mach64_t    *mach64 = ctx->mach64;
    const int    reach  = mach64_idct_draw_rows(mach64);
    const int    rows   = (reach < sc->height) ? reach : sc->height;
    const size_t n      = (size_t) sc->width * (size_t) (rows + 1);

    if (n > ctx->residual_room) {
        int16_t *plane = (int16_t *) realloc(ctx->residual, n * sizeof(int16_t));

        if (!plane)
            fatal("Mach64: out of memory for the IDCT's residuals\n");
        ctx->residual      = plane;
        ctx->residual_room = n;
    }
    for (int dy = 0; dy <= rows; dy++)
        for (int dx = 0; dx < sc->width; dx++)
            ctx->residual[(size_t) dy * (size_t) sc->width + (size_t) dx] = (dy < rows) ? (int16_t) mach64_idct_residual(mach64, dx, dy) : 0;
    ctx->residual_mem.base     = (uint8_t *) ctx->residual;
    ctx->residual_mem.size     = (uint32_t) (n * sizeof(int16_t));
    res->enable                = 1;
    res->surface.buffer.memory = &ctx->residual_mem;
    res->surface.buffer.pitch  = (uint32_t) sc->width * sizeof(int16_t);
    res->x                     = mach64_scaler_step(0, 0x10000, sc->x_dir, sc->width, sc->width - 1);
    res->y                     = mach64_scaler_step(0, 0x10000, sc->y_dir, sc->height, rows);
}

/* The scaled pixel's alpha and ALPHA_FOG_EN's blend. The alpha follows the texel rules: without TEX_MAP_AEN it is the
   interpolated one (ALPHA_START and its increments), and TEX_AMASK_AEN makes the nearest source pixel's low alpha
   bit a mask, which with TEX_AMASK_MODE clear drops the pixel where it is clear and else makes it opaque where it is
   set, the interpolated alpha elsewhere; but for TEX_BLEND_FCN 3 under a blend the texel's. Midway TouchMaster II fades
   1555 images through ALPHA_START with the mask on, and masks its 1555 glyphs. A YUV 422 or intra pixel is opaque.
   The blend is (s f + d g + 127) / 255 of the Rage Pro's first six factors, 1 for the others; where the destination
   keeps an alpha that is not the texel's, one of 1 and 0 carries it. */
static void
mach64_scaler_blend(mach64_3d_t *ctx, const mach64_scaler_t *sc, gfx3d_blit_t *op)
{
    const uint32_t      cntl   = ctx->regs[SCALE_3D_CNTL >> 2];
    const int           blends = !sc->idct && (((cntl >> ALPHA_FOG_SHIFT) & 3) == ALPHA_FOG_BLEND);
    const int           kept   = (sc->dst_format == 3) || (sc->dst_format == 6) || (sc->dst_format == 15);
    const int32_t       a_x    = mach64_3d_s8_12_decode(ctx->regs[ALPHA_X_INC >> 2]);
    const int32_t       a_y    = mach64_3d_s8_12_decode(ctx->regs[ALPHA_Y_INC >> 2]);
    gfx3d_blit_blend_t *bl     = &op->blend;
    gfx3d_source_t      alpha  = GFX3D_SOURCE_TEXEL;
    const int           src    = (cntl >> ALPHA_BLEND_SRC) & 7;
    const int           dst    = (cntl >> ALPHA_BLEND_DST) & 7;

    if (!mach64_scaler_yuv422(sc->src_format) && !sc->intra && !mach64_3d_uses_lod_alpha((cntl >> ALPHA_FOG_SHIFT) & 3, (cntl >> TEX_BLEND_FCN) & 3)) {
        if (!(cntl & TEX_MAP_AEN))
            alpha = GFX3D_SOURCE_ITERATED;
        else if (cntl & TEX_AMASK_AEN) {
            alpha                 = GFX3D_SOURCE_ITERATED;
            op->source.alpha_mask = (cntl & TEX_AMASK_MODE) ? GFX3D_ALPHA_MASK_OPAQUE : GFX3D_ALPHA_MASK_DROP;
        }
    }
    if (!blends && !(kept && (alpha != GFX3D_SOURCE_TEXEL)))
        return;
    bl->enable        = 1;
    bl->src           = blends ? ((src < 6) ? (gfx3d_blend_t) mach64_3d_gfx3d_factor(src, 1, 0) : GFX3D_BLEND_ONE) : GFX3D_BLEND_ONE;
    bl->dst           = blends ? ((dst < 6) ? (gfx3d_blend_t) mach64_3d_gfx3d_factor(dst, 0, 0) : GFX3D_BLEND_ONE) : GFX3D_BLEND_ZERO;
    bl->op            = GFX3D_BLEND_OP_ADD;
    bl->arithmetic    = GFX3D_BLEND_SUM_ONCE;
    bl->rgb           = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
    bl->alpha         = mach64_3d_gfx3d_pass(alpha);
    bl->texel_alpha   = 1;
    bl->alpha_start   = mach64_3d_s8_12_decode(ctx->regs[ALPHA_START >> 2]);
    bl->alpha_slope_x = sc->x_dir * a_x;
    bl->alpha_slope_y = sc->y_dir * a_y;
    bl->alpha_rule    = (gfx3d_fixed_rule_t) { 16, 9, 8 }; /* through the register's own field, as a span's colour */
    if (sc->x_dir < 0)
        bl->alpha_start += (int64_t) (sc->width - 1) * a_x;
    if (sc->y_dir < 0)
        bl->alpha_start += (int64_t) (sc->height - 1) * a_y;
}

/* CLR_CMP_CNTL's compare of a value, as a key that matches where the pixel is not drawn: CLR_CMP_FCN 1 always, 4
   where the value differs from CLR_CMP_CLR in CLR_CMP_MASK's bits, 5 where it does not, the others never; never_equal
   where the value cannot equal it. */
static void
mach64_scaler_compare(uint32_t cntl, uint32_t clr, uint32_t mask, int never_equal, gfx3d_color_key_t *key)
{
    const unsigned fcn = cntl & 7;

    key->mode = GFX3D_KEY_OFF;
    key->key  = clr;
    key->mask = mask;
    if ((fcn == 1) || ((fcn == 4) && never_equal)) { /* of no bits */
        key->mode = GFX3D_KEY_EQUAL;
        key->mask = 0;
    } else if ((fcn == 4) || (fcn == 5))
        key->mode = never_equal ? GFX3D_KEY_OFF : ((fcn == 4) ? GFX3D_KEY_NOT_EQUAL : GFX3D_KEY_EQUAL);
}

/* CLR_CMP_SRC 2 on the source's pixels: their colour as RGB888, or a pseudo-colour one's index as DP_PIX_WIDTH's CI4
   nibble and bank make it of its byte, a bit of the key above those a 0; any of the pixels the filter reads, or with
   NEAREST_TEX_VIS the one it weighs most, can hide a destination pixel. */
static void
mach64_scaler_source_key(mach64_3d_t *ctx, const mach64_scaler_t *sc, gfx3d_blit_t *op)
{
    const mach64_t *mach64 = ctx->mach64;
    const int       index  = sc->src_type == GFX3D_FMT_CI8;
    const uint32_t  width  = index ? 0xff : 0xffffff;
    const uint32_t  ci4    = mach64->dp_pix_width & (CI4_RGB_LOW_NIBBLE | CI4_RGB_HIGH_NIBBLE);
    uint32_t        clr    = mach64->clr_cmp_clr;
    uint32_t        mask   = mach64->clr_cmp_mask;
    int             never  = (clr & mask & ~width) != 0;

    if (index && ((ci4 == CI4_RGB_LOW_NIBBLE) || (ci4 == CI4_RGB_HIGH_NIBBLE))) {
        const uint32_t bank  = ((mach64->dp_pix_width >> CI4_RGB_INDEX_SHIFT) & 0x0f) << 4;
        const unsigned shift = (ci4 == CI4_RGB_HIGH_NIBBLE) ? 4 : 0;

        never |= ((bank ^ clr) & mask & 0xf0) != 0;
        clr  = (clr & 0x0f) << shift;
        mask = (mask & 0x0f) << shift;
    }
    mach64_scaler_compare(mach64->clr_cmp_cntl, clr, mask & width, never, &op->source_key);
    op->source.key_taps = (ctx->regs[SCALE_3D_CNTL >> 2] & NEAREST_TEX_VIS) ? GFX3D_KEY_TAPS_HEAVIEST : GFX3D_KEY_TAPS_ANY;
}

/* CLR_CMP_CNTL: CLR_CMP_SRC 0 compares the destination, 1 the blended, packed pixel, 2 the source's pixels; 3 is
   reserved. A match draws nothing. */
static void
mach64_scaler_keys(mach64_3d_t *ctx, const mach64_scaler_t *sc, gfx3d_blit_t *op)
{
    const mach64_t *mach64 = ctx->mach64;

    switch ((mach64->clr_cmp_cntl >> 24) & 3) {
        case 0:
            mach64_scaler_compare(mach64->clr_cmp_cntl, mach64->clr_cmp_clr, mach64->clr_cmp_mask, 0, &op->dest_key);
            break;
        case 1:
            mach64_scaler_compare(mach64->clr_cmp_cntl, mach64->clr_cmp_clr, mach64->clr_cmp_mask, 0, &op->source_key);
            op->source.key_after_blend = 1;
            break;
        case 2:
            if (!sc->intra)
                mach64_scaler_source_key(ctx, sc, op);
            break;
        default:
            break;
    }
    for (int k = 0; k < 4; k++)
        if (((k & 2) && (op->source_key.mode != GFX3D_KEY_OFF)) || ((k & 1) && (op->dest_key.mode != GFX3D_KEY_OFF)))
            op->outcome[k].action = GFX3D_BLIT_STORE_NOTHING;
}

/* DP_MIX's foreground function as the pixel's store: 0-Fh a raster operation of S and D (RRG 3-35), 17h their
   average, of each byte of a YUV 422 pixel apart, as MPEG's bidirectional prediction wants, and the others S. ATI's
   DirectDraw driver (macxdd32 4.11) does its MPEG motion compensation on packed YUV surfaces so: copies, ONE/ONE adds
   of the error blocks and averages. An average takes the blended pixel. */
static void
mach64_scaler_mix(const mach64_t *mach64, const mach64_scaler_t *sc, gfx3d_blit_t *op)
{
    const int            mix     = (mach64->dp_mix >> 16) & 0x1f;
    gfx3d_blit_outcome_t outcome = { GFX3D_BLIT_STORE_ROP, 0xcc };

    if (mix < 16)
        outcome.rop = mach64_mix_rop(mix);
    else if (mix == 0x17) {
        outcome.action             = GFX3D_BLIT_STORE_AVERAGE;
        op->average_breaks         = mach64_scaler_yuv422(sc->dst_format) ? 0x8080 : 0;
        op->source.key_after_blend = op->blend.enable;
    }
    for (int k = 0; k < 4; k++)
        if (op->outcome[k].action != GFX3D_BLIT_STORE_NOTHING)
            op->outcome[k] = outcome;
}

/* The 32-byte line of video memory at addr into the Rage Pro's texture cache, but for the line last brought in. */
static void
mach64_scaler_cache_line(mach64_3d_t *ctx, uint32_t addr, uint32_t *last)
{
    const uint32_t line = addr & ~31u;

    if (line == *last)
        return;
    *last = line;
    for (unsigned i = 0; i < 32; i++)
        mach64_3d_texture_palette_cache_byte(ctx, line + i, mach64_3d_vram_read8(ctx->mach64, line + i));
}

/* A pixel of an accumulator's walk: at dx of its increments from start, held to 0 to limit. */
static int
mach64_scaler_held(int32_t start, uint32_t inc, int d, int limit)
{
    const int p = mach64_scaler_accum_pixel(start + (int32_t) ((uint32_t) d * inc));

    return (p < 0) ? 0 : ((p > limit) ? limit : p);
}

/*
 * The Rage Pro's texture cache: with TEX_CACHE_SIZE_SELECT a Y8 source's reads bring in the whole 32-byte line of each,
 * and the texture palette's image with it (32 source bytes a pixel in ATI's palette upload). The scaler reads, at each
 * pixel inside the scissors, the source pixels CLR_CMP_SRC 2 compares, the nearest and those to the right, below and
 * both, and then those the filter weighs: the nearest, and unless SCALE_PIX_REP those below, to the right and both.
 */
static void
mach64_scaler_cache_fills(mach64_3d_t *ctx, const mach64_scaler_t *sc, int left, int top, int right, int bottom)
{
    static const int keyed_order[4]  = { 0, 1, 2, 3 };
    static const int filter_order[4] = { 0, 2, 1, 3 };
    mach64_t        *mach64          = ctx->mach64;
    const int        taps            = (ctx->regs[SCALE_3D_CNTL >> 2] & SCALE_PIX_REP) ? 1 : 4;
    const int        keyed           = ((mach64->clr_cmp_cntl >> 24) & 3) == 2;
    uint32_t         last            = 1; /* no line */

    mach64_vram_access_all(mach64);
    for (int dy = 0; dy < sc->height; dy++) {
        const int y = sc->dst_y + dy * sc->y_dir;
        int       v[2];

        if ((y < top) || (y >= bottom))
            continue;
        v[0] = mach64_scaler_held(sc->v_start, sc->y_inc, dy, sc->src_height - 1);
        v[1] = (v[0] + 1 < sc->src_height) ? (v[0] + 1) : v[0];
        for (int dx = 0; dx < sc->width; dx++) {
            const int x = sc->dst_x + dx * sc->x_dir;
            int       u[2];

            if ((x < left) || (x >= right))
                continue;
            u[0] = mach64_scaler_held(sc->h_start, sc->x_inc, dx, sc->src_width - 1);
            u[1] = (u[0] + 1 < sc->src_width) ? (u[0] + 1) : u[0];
            for (int t = 0; keyed && (t < taps); t++)
                mach64_scaler_cache_line(ctx, sc->src_base + (uint32_t) v[keyed_order[t] >> 1] * sc->src_pitch + (uint32_t) u[keyed_order[t] & 1], &last);
            for (int t = 0; t < taps; t++)
                mach64_scaler_cache_line(ctx, sc->src_base + (uint32_t) v[filter_order[t] >> 1] * sc->src_pitch + (uint32_t) u[filter_order[t] & 1], &last);
        }
    }
}

/* Draws a scaled rectangle, and moves SCALE_VACC on by the lines it drew. */
void
mach64_scaler_draw(mach64_3d_t *ctx)
{
    mach64_t         *mach64 = ctx->mach64;
    const uint32_t    cntl   = ctx->regs[SCALE_3D_CNTL >> 2];
    gfx3d_blit_t     *op     = &ctx->scaler_op;
    gfx3d_blit_rect_t rect;
    mach64_scaler_t   sc;
    uint32_t          vacc;

    mach64_scaler_decode(ctx, &sc);
    if ((sc.dst_format == 5) && (((cntl >> ALPHA_FOG_SHIFT) & 3) == ALPHA_FOG_BLEND))
        return;
    if (mach64_scaler_draws(&sc)) {
        gfx3d_blit_reset(op);
        op->dst.buffer.offset = sc.dst_base;
        op->dst.buffer.pitch  = sc.dst_pitch * gfx3d_bytes_per_pixel(sc.dst_type);
        op->dst.format        = sc.dst_type;
        op->write_mask        = mach64->write_mask;
        op->clip_left         = mach64_3d_sign_extend(mach64->sc_left_right, SC_X_BITS);
        op->clip_right        = mach64_3d_sign_extend(mach64->sc_left_right >> 16, SC_X_BITS) + 1;
        op->clip_top          = mach64_3d_sign_extend(mach64->sc_top_bottom, 15);
        op->clip_bottom       = mach64_3d_sign_extend(mach64->sc_top_bottom >> 16, 15) + 1;
        op->clip_left         = (op->clip_left > 0) ? op->clip_left : 0;
        op->clip_top          = (op->clip_top > 0) ? op->clip_top : 0;
        op->order             = GFX3D_BLIT_WALKED; /* each pixel reads what those before it wrote */
        op->x_reverse         = sc.x_dir < 0;
        op->y_reverse         = sc.y_dir < 0;
        rect.left             = (sc.x_dir > 0) ? sc.dst_x : (sc.dst_x - sc.width + 1);
        rect.top              = (sc.y_dir > 0) ? sc.dst_y : (sc.dst_y - sc.height + 1);
        rect.right            = rect.left + sc.width;
        rect.bottom           = rect.top + sc.height;
        rect.src_x = rect.src_y = rect.sel_x = rect.sel_y = 0;
        op->rects                                         = &rect;
        op->rect_count                                    = 1;
        if ((mach64->chip->engine3d == MACH64_3D_PRO) && (sc.src_format == 8) && (ctx->regs[RP_TEX_CNTL >> 2] & RP_TEX_CACHE_SIZE_SELECT))
            mach64_scaler_cache_fills(ctx, &sc, op->clip_left, op->clip_top, op->clip_right, op->clip_bottom);
        mach64_scaler_source(ctx, &sc, &op->source);
        if (sc.intra)
            mach64_scaler_grey(ctx, &op->source);
        if (mach64_scaler_yuv422(sc.dst_format))
            op->to_yuv = mach64_scaler_r2y; /* RGB into YUV 422 */
        else if ((sc.dst_format == 8) || (sc.dst_format == 9))
            op->to_yuv = mach64_scaler_intensity[sc.dst_format == 9];
        if ((sc.dst_format != 2) && !mach64_scaler_yuv422(sc.dst_format))
            mach64_3d_reduce(mach64->chip->engine3d == MACH64_3D_PRO, mach64_3d_diffuses(mach64), cntl, sc.dst_format, &op->reduce);
        if (mach64_3d_diffuses(mach64)) { /* on the X error diffusion of the draws before, which a pixel packed
                                               undithered ends */
            op->carry = &ctx->dither;
            if (!(cntl & DITHER_EN) && (sc.dst_format != 2) && !mach64_scaler_yuv422(sc.dst_format))
                ctx->dither.valid = 0;
        }
        mach64_scaler_blend(ctx, &sc, op);
        mach64_scaler_keys(ctx, &sc, op);
        mach64_scaler_mix(mach64, &sc, op);
        if (sc.idct) {
            mach64_idct_draw_begin(mach64, sc.width, sc.height);
            mach64_scaler_residual(ctx, &sc, &op->source.residual);
        }
        mach64_gfx3d_blit(mach64->gfx3d, op);
        if (sc.idct)
            mach64_idct_draw_end(mach64);
    }
    vacc                       = (uint32_t) ((int64_t) sc.v_start + (int64_t) sc.height * sc.y_inc);
    ctx->regs[SCALE_VACC >> 2] = (ctx->regs[SCALE_VACC >> 2] & ~0x001ffff0) | (vacc & 0x001ffff0);
}

/* XL queues reconstruction rectangles ahead of their coefficient blocks.
   Keep the submitted state until the IDCT producer has supplied each block. */
// clang-format off
#define XL_SCALER_FIELDS(X)                                                  \
    X(dp_pix_width) X(dp_src) X(dp_mix) X(write_mask) X(dst_off_pitch)       \
    X(dst_y_x) X(dst_height_width) X(dst_cntl) X(sc_left_right)              \
    X(sc_top_bottom) X(clr_cmp_cntl) X(clr_cmp_clr) X(clr_cmp_mask)
// clang-format on
typedef struct xl_scaler_state_t {
    uint32_t regs[256];
    int      intra;
#define XL_DECLARE(f) uint32_t f;
    XL_SCALER_FIELDS(XL_DECLARE)
#undef XL_DECLARE
} xl_scaler_state_t;

static void
xl_scaler_capture(mach64_3d_t *ctx, xl_scaler_state_t *s)
{
    memcpy(s->regs, ctx->regs, sizeof(s->regs));
    s->intra = ctx->idct_render_intra;
#define XL_CAPTURE(f) s->f = ctx->mach64->f;
    XL_SCALER_FIELDS(XL_CAPTURE)
#undef XL_CAPTURE
}

static void
xl_scaler_restore(mach64_3d_t *ctx, const xl_scaler_state_t *s)
{
    memcpy(ctx->regs, s->regs, sizeof(s->regs));
    ctx->idct_render_intra = s->intra;
#define XL_RESTORE(f) ctx->mach64->f = s->f;
    XL_SCALER_FIELDS(XL_RESTORE)
#undef XL_RESTORE
}
#undef XL_SCALER_FIELDS

static void
xl_scaler_render(mach64_t *m, const void *state)
{
    mach64_3d_t      *ctx = m->gt3d;
    xl_scaler_state_t saved;
    xl_scaler_capture(ctx, &saved);
    xl_scaler_restore(ctx, state);
    mach64_scaler_draw(ctx);
    xl_scaler_restore(ctx, &saved);
}

void
mach64_scaler_submit(mach64_3d_t *ctx)
{
    mach64_t *m      = ctx->mach64;
    unsigned  width  = (m->dst_height_width >> 16) & 0x1fff;
    unsigned  height = m->dst_height_width & 0x1fff;
    int       intra  = mach64_idct_intra(m);
    if (m->idct && (ctx->regs[RP_ALPHA_TST_CNTL >> 2] & RP_IDCT_EN) && (intra || (((ctx->regs[SCALE_3D_CNTL >> 2] >> ALPHA_FOG_SHIFT) & 3) == ALPHA_FOG_BLEND))) {
        xl_scaler_state_t *s = malloc(sizeof(*s));
        if (!s)
            return;
        xl_scaler_capture(ctx, s);
        s->intra = intra;
        mach64_idct_defer(m, s, ((width + 7) / 8) * ((height + 7) / 8), xl_scaler_render);
        return;
    }
    mach64_scaler_draw(ctx);
}

/*
 * A scaled rectangle starts on DST_WIDTH, DST_HEIGHT_WIDTH or DST_X_WIDTH as
 * a 2D one does, with the width's top bit clear. The scaler then takes the
 * destination from the write here, ahead of the 2D FIFO, where its source
 * would be no pixel the 2D engine has.
 */
int
mach64_scaler_start(uint32_t addr, uint32_t val, uint32_t type)
{
    uint32_t reg = addr & ~3;
    unsigned top = (type == FIFO_WRITE_DWORD) ? 24 : ((type == FIFO_WRITE_WORD) ? 8 : 0);

    if ((reg != 0x110) && (reg != 0x118) && (reg != 0x11c))
        return 0;
    return mach64_3d_write_complete(addr, type) && !((val >> top) & 0x80);
}

/* DST_X, DST_Y, DST_Y_X, DST_HEIGHT, DST_WIDTH, DST_HEIGHT_WIDTH and
   DST_X_WIDTH as they set DST_Y_X and DST_HEIGHT_WIDTH. */
void
mach64_scaler_write_dst(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    int n = (type == FIFO_WRITE_DWORD) ? 4 : ((type == FIFO_WRITE_WORD) ? 2 : 1);

    for (int i = 0; i < n; i++) {
        uint32_t byte_addr = (addr + i) & 0x3ff;
        uint32_t byte      = (val >> (i * 8)) & 0xff;

        if (((byte_addr >= 0x104) && (byte_addr <= 0x105)) || ((byte_addr >= 0x11c) && (byte_addr <= 0x11d)))
            mach64->dst_y_x = mach64_3d_merge_write(mach64->dst_y_x, byte_addr + 2, byte, FIFO_WRITE_BYTE);
        else if (((byte_addr >= 0x108) && (byte_addr <= 0x109)) || ((byte_addr >= 0x10c) && (byte_addr <= 0x10f)))
            mach64->dst_y_x = mach64_3d_merge_write(mach64->dst_y_x, byte_addr, byte, FIFO_WRITE_BYTE);
        else if ((byte_addr >= 0x110) && (byte_addr <= 0x111))
            mach64->dst_height_width = mach64_3d_merge_write(mach64->dst_height_width, byte_addr + 2, byte, FIFO_WRITE_BYTE);
        else if (((byte_addr >= 0x114) && (byte_addr <= 0x115)) || ((byte_addr >= 0x118) && (byte_addr <= 0x11b)) || ((byte_addr >= 0x11e) && (byte_addr <= 0x11f)))
            mach64->dst_height_width = mach64_3d_merge_write(mach64->dst_height_width, byte_addr, byte, FIFO_WRITE_BYTE);
    }
}

void
mach64_scaler_init(mach64_3d_t *ctx)
{
    ctx->grey          = 0xff808080;
    ctx->grey_mem.base = (uint8_t *) &ctx->grey;
    ctx->grey_mem.size = sizeof(ctx->grey);
}

void
mach64_scaler_close(mach64_3d_t *ctx)
{
    free(ctx->residual);
    ctx->residual = NULL;
}
