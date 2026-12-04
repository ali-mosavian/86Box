/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI 3D Rage II+ (Mach64 GT-B) 3D engine.
 *
 *          The draw engine of the Rage II+ adds a 3D pipeline to the Mach64
 *          one: Gouraud shaded, texture mapped, Z buffered and alpha blended
 *          trapezoids and lines, and a front-end scaler that stretches and
 *          color converts video into the frame buffer
 *          (vid_ati_mach64_scaler.c). Its registers sit in the GUI register
 *          block next to the 2D ones; the 2D engine keeps those it shares
 *          with them (vid_ati_mach64_2d.c).
 *
 *          Register layout and fixed-point formats are those of the
 *          "mach64 Register Reference Guide - ATI-264VT and 3D RAGE",
 *          RRG-G02700 (the VT/RAGE RRG below), chapter 6.
 *
 * Authors: Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2026 Avastrap2.
 */

#include <float.h>
#include <math.h>
#include "vid_ati_mach64.h"
#include "vid_ati_mach64_3d.h"
#include <86box/dma.h>
#include <86box/agpgart.h>


/* S.10.16: S/T X_INC2, Y_INC2 and XY_INC2. */
static int32_t
mach64_3d_s10_16_decode(uint32_t raw)
{
    return mach64_3d_signed_field_decode(raw, 0, 27);
}

static uint32_t
mach64_3d_s10_16_encode(int64_t value)
{
    return (uint32_t) value & 0x07ffffff;
}

/* S.11.16: S/T XINC_START and Y_INC. */
static int32_t
mach64_3d_s11_16_decode(uint32_t raw)
{
    return mach64_3d_signed_field_decode(raw, 0, 28);
}

static uint32_t
mach64_3d_s11_16_encode(int64_t value)
{
    return (uint32_t) value & 0x0fffffff;
}

/* S/T START: unsigned 10.11 in bits 25:5, in the 16-bit fraction scale. */
static int32_t
mach64_3d_u10_11_decode(uint32_t raw)
{
    return (int32_t) (raw & 0x03ffffe0);
}

static uint32_t
mach64_3d_u10_11_encode(int64_t value)
{
    return (uint32_t) value & 0x03ffffe0;
}

static uint32_t
mach64_3d_s8_12_encode(int64_t value)
{
    return (uint32_t) value & 0x01fffff0;
}

/* Z: S.16.12 in bits 28:0. */
static int32_t
mach64_3d_s16_12_decode(uint32_t raw)
{
    return mach64_3d_signed_field_decode(raw, 0, 29);
}

static uint32_t
mach64_3d_s16_12_encode(int64_t value)
{
    return (uint32_t) value & 0x1fffffff;
}

static int
mach64_3d_bytes_per_pixel(int format)
{
    switch (format) {
        case 2: /* 8 bpp, CI8 as a source */
        case 7: /* RGB 332 */
        case 8: /* Y8 */
            return 1;
        case 3:  /* ARGB 1555 */
        case 4:  /* RGB 565 */
        case 15: /* ARGB 4444 */
            return 2;
        case 6:  /* ARGB 8888 */
        case 11: /* YUV 422, read in pairs */
        case 14: /* AYUV 8888 */
            return 4;
        default:
            return 0;
    }
}

/*
 * SCALE_PIX_EXPAND selects how a component narrower than 8 bits enters the
 * 24-bit pipeline: clear, zero extended; set, "dynamic range" corrected,
 * which repeats the component's bits into the low ones.
 */
static uint8_t
mach64_3d_expand_component(unsigned value, unsigned bits, int dynamic_range)
{
    unsigned result;
    unsigned remaining;

    if (!bits || (bits >= 8))
        return value;

    value &= (1u << bits) - 1;
    result = value << (8 - bits);
    if (!dynamic_range)
        return result;

    remaining = 8 - bits;
    while (remaining) {
        unsigned copy = (bits < remaining) ? bits : remaining;

        result |= (value >> (bits - copy)) << (remaining - copy);
        remaining -= copy;
    }
    return result;
}

/* mach64_3d_expand_component of every component narrower than 8 bits, by
   [dynamic range][bits][value], made by mach64_3d_init. */
static uint8_t mach64_3d_expand_table[2][8][128];

static void
mach64_3d_expand_table_init(void)
{
    for (int dynamic_range = 0; dynamic_range < 2; dynamic_range++) {
        for (unsigned bits = 1; bits < 8; bits++) {
            for (unsigned value = 0; value < (1u << bits); value++)
                mach64_3d_expand_table[dynamic_range][bits][value] = mach64_3d_expand_component(value, bits, dynamic_range);
        }
    }
}

/* The 16-bit pixel types as 0xAARRGGBB; dynamic_range is 0 or 1. */
static inline uint32_t
mach64_3d_argb1555(uint32_t raw, int dynamic_range)
{
    const uint8_t *x5 = mach64_3d_expand_table[dynamic_range][5];

    return ((raw & 0x8000) ? 0xff000000 : 0) | ((uint32_t) x5[(raw >> 10) & 31] << 16) | ((uint32_t) x5[(raw >> 5) & 31] << 8) | x5[raw & 31];
}

static inline uint32_t
mach64_3d_argb565(uint32_t raw, int dynamic_range)
{
    const uint8_t *x5 = mach64_3d_expand_table[dynamic_range][5];
    const uint8_t *x6 = mach64_3d_expand_table[dynamic_range][6];

    return 0xff000000 | ((uint32_t) x5[(raw >> 11) & 31] << 16) | ((uint32_t) x6[(raw >> 5) & 63] << 8) | x5[raw & 31];
}

static inline uint32_t
mach64_3d_argb4444(uint32_t raw, int dynamic_range)
{
    const uint8_t *x4 = mach64_3d_expand_table[dynamic_range][4];

    return ((((raw >> 12) & 15) * 17) << 24) | ((uint32_t) x4[(raw >> 8) & 15] << 16) | ((uint32_t) x4[(raw >> 4) & 15] << 8) | x4[raw & 15];
}

/* On pre-Pro chips TEX_PALETTE takes one entry at a time, with the index in bits 31:24. */
static void
mach64_3d_texture_palette_store(uint32_t *palette, uint32_t value)
{
    palette[value >> 24] = value & 0x00ffffff;
}

static uint16_t
mach64_3d_texture_palette_word(const mach64_3d_t *ctx, unsigned offset)
{
    return ctx->texture_palette_ram[offset] | ((uint16_t) ctx->texture_palette_ram[offset + 1] << 8);
}

void
mach64_3d_texture_palette_cache_byte(mach64_3d_t *ctx, uint32_t addr, uint8_t value)
{
    unsigned offset = addr & 0x7ff;
    unsigned slot   = (offset & 0x3ff) >> 2;
    unsigned index  = slot >> 1;
    uint16_t packed;

    /* ATID3DR3 packs {low, low, high, high} RGB565 words in each
       8-byte group; the second 0x400-byte half reverses low and high. */
    ctx->texture_palette_ram[offset] = value;
    ctx->codebook_of                 = 0;
    index += ((((slot & 1) != 0) ^ (offset >= 0x400)) ? 128 : 0);
    offset &= ~1u;
    packed = mach64_3d_texture_palette_word(ctx, offset);
    ctx->texture_palette[index] = mach64_3d_argb565(packed, 1) & 0x00ffffff;
}

static int
mach64_3d_destination_compare_enabled(uint32_t cntl)
{
    unsigned fcn = cntl & 7;

    return (((cntl >> 24) & 3) == 0) && ((fcn == 1) || (fcn == 4) || (fcn == 5));
}

/*
 * With DP_MONO_SRC 0, always one, DP_FRGD_SRC picks the color entering the
 * data path. ATI's alpha-mask pass switches it from DP_BKGD_CLR to the 3D
 * data, so both are taken here; the others are left to the 3D color.
 */
static uint32_t
mach64_3d_dp_select_source(uint32_t dp_src, uint32_t bkgd_clr, uint32_t frgd_clr, uint32_t color_3d)
{
    if (((dp_src >> 16) & 3) != 0)
        return color_3d;

    switch ((dp_src >> 8) & 7) {
        case SRC_BG:
            return bkgd_clr;
        case SRC_FG:
            return frgd_clr;
        default:
            return color_3d;
    }
}

/* Z_TEST: never, <, <=, ==, >=, >, != and always. */
static inline int
mach64_3d_z_test(uint16_t src, uint16_t dst, int test)
{
    switch (test & 7) {
        case 0:
            return 0;
        case 1:
            return src < dst;
        case 2:
            return src <= dst;
        case 3:
            return src == dst;
        case 4:
            return src >= dst;
        case 5:
            return src > dst;
        case 6:
            return src != dst;
        default:
            return 1;
    }
}

/* COLOR_OVERRIDE is the 3D Rage's: with TEX_MAP_AEN the colour
   interpolators replace the texel's colour, and the texel gives only its
   alpha (RRG-G02700 6-5). On the Pro bit 13 is ALPHA_BLEND_SAT. */
static int
mach64_3d_color_override(const mach64_chip_t *chip, uint32_t cntl)
{
    return (chip->engine3d == MACH64_3D_RAGE) && (cntl & TEX_MAP_AEN) && (cntl & COLOR_OVERRIDE);
}

/*
 * Mip maps. ATI's drivers repeat the smallest map's offset in the TEX_n_OFF
 * of every smaller level, so the chain of distinct offsets down from the
 * largest map ends at the smallest one there is; a level past it would read
 * that map with a smaller pitch.
 */
static int
mach64_3d_mip_lowest_populated_level(const uint32_t offsets[11], int largest_level)
{
    int level;

    if (largest_level < 0)
        largest_level = 0;
    if (largest_level > 10)
        largest_level = 10;

    level = largest_level;
    while ((level > 0) && (offsets[level - 1] != offsets[level]))
        level--;
    return level;
}

/*
 * A texture map: the largest, or the one a level selects. SCALE_PIX_EXPAND
 * and the texel color key hold through a draw, so they are taken with the
 * map: CLR_CMP_FCN when CLR_CMP_SRC is the texel, else 0, and the masked key.
 */
typedef struct mach64_3d_texture_t {
    int      format;
    int      dynamic_range;
    int      bpp;
    int      pitch_log2;
    int      size_log2;
    int      height_log2;
    int      max_lod;
    int      width;
    int      width_mask;
    int      height_mask;
    int      coord_shift;
    uint32_t base;
    unsigned key_fcn;
    uint32_t key;
    uint32_t key_mask;
} mach64_3d_texture_t;

/*
 * S and T are normalized: the whole map spans 1024 coordinate units, whatever
 * its size. START's 10.11 field sits in bits 25:5, a 16-bit fraction as
 * stored, so a texel of a map of 2^size_log2 is 1 << (26 - size_log2). The
 * Windows 95 HAL's cube program START 0 and 04000000h at the edges of a
 * 256x256 map (TEX_SIZE_PITCH 888h).
 */
static void
mach64_3d_texture_select(mach64_3d_t *ctx, mach64_3d_texture_t *map, int pitch_log2, int size_log2, int height_log2)
{
    map->pitch_log2  = pitch_log2;
    map->size_log2   = size_log2;
    map->height_log2 = height_log2;
    map->width       = 1 << pitch_log2;
    map->width_mask  = map->width - 1;
    map->height_mask = (1 << height_log2) - 1;
    map->coord_shift = 26 - size_log2;
    map->base        = ctx->regs[(TEX_0_OFF + (size_log2 << 2)) >> 2];
}

/* TEX_SIZE_PITCH holds through a draw: the largest map is set up once. */
static void
mach64_3d_texture_init(mach64_3d_t *ctx, int format, mach64_3d_texture_t *map)
{
    mach64_t *mach64         = ctx->mach64;
    uint32_t  tex_size_pitch = ctx->regs[TEX_SIZE_PITCH >> 2];
    int       pitch_log2     = tex_size_pitch & 15;
    int       size_log2      = (tex_size_pitch >> 4) & 15;
    int       height_log2    = (tex_size_pitch >> 8) & 15;
    uint32_t  offsets[11];

    if (pitch_log2 > 10)
        pitch_log2 = 10;
    if (size_log2 > 10)
        size_log2 = 10;
    if (height_log2 > 10)
        height_log2 = 10;
    if (!height_log2)
        height_log2 = size_log2;
    for (int level = 0; level <= 10; level++)
        offsets[level] = ctx->regs[(TEX_0_OFF + (level << 2)) >> 2];

    map->format        = format;
    map->dynamic_range = !!(ctx->regs[SCALE_3D_CNTL >> 2] & SCALE_PIX_EXPAND);
    map->bpp           = mach64_3d_bytes_per_pixel(format);
    map->max_lod       = size_log2 - mach64_3d_mip_lowest_populated_level(offsets, size_log2);
    map->key_fcn       = (((mach64->clr_cmp_cntl >> 24) & 3) == 2) ? (mach64->clr_cmp_cntl & 7) : 0;
    map->key           = mach64->clr_cmp_clr & mach64->clr_cmp_mask;
    map->key_mask      = mach64->clr_cmp_mask;
    mach64_3d_texture_select(ctx, map, pitch_log2, size_log2, height_log2);
}

/*
 * S/T START has 11 fraction bits and the S/T increments 16, so a trapezoid
 * leaves the trajectory five bits finer than the registers show. ATI's HAL
 * draws the second trapezoid of a triangle on that live state without
 * writing S/T again; a register the guest writes is back to its field.
 */
static uint8_t
mach64_3d_tex_hidden_bit(uint32_t reg)
{
    switch (reg) {
        case S_XINC_START:
            return TEX_HIDDEN_S_XINC;
        case S_Y_INC:
            return TEX_HIDDEN_S_YINC;
        case S_START:
            return TEX_HIDDEN_S_START;
        case T_XINC_START:
            return TEX_HIDDEN_T_XINC;
        case T_Y_INC:
            return TEX_HIDDEN_T_YINC;
        case T_START:
            return TEX_HIDDEN_T_START;
        default:
            return 0;
    }
}

/* The value the guest reads back: the register's field, never the hidden
   precision or the reserved bits. */
static uint32_t
mach64_3d_visible_reg(uint32_t reg, uint32_t raw)
{
    switch (reg) {
        case S_X_INC2:
        case S_Y_INC2:
        case S_XY_INC2:
        case T_X_INC2:
        case T_Y_INC2:
        case T_XY_INC2:
            return mach64_3d_s10_16_encode((int32_t) raw);
        case S_XINC_START:
        case S_Y_INC:
        case T_XINC_START:
        case T_Y_INC:
            return mach64_3d_s11_16_encode((int32_t) raw);
        case S_START:
        case T_START:
            return mach64_3d_u10_11_encode(raw);
        case RED_X_INC:
        case RED_Y_INC:
        case RED_START:
        case GREEN_X_INC:
        case GREEN_Y_INC:
        case GREEN_START:
        case BLUE_X_INC:
        case BLUE_Y_INC:
        case BLUE_START:
        case ALPHA_X_INC:
        case ALPHA_Y_INC:
        case ALPHA_START:
            return mach64_3d_s8_12_encode((int32_t) raw);
        case Z_X_INC:
        case Z_Y_INC:
        case Z_START:
            return mach64_3d_s16_12_encode((int32_t) raw);
        default:
            return raw;
    }
}

static int64_t
mach64_3d_tex_decode(mach64_3d_t *ctx, uint32_t reg)
{
    uint32_t raw = ctx->regs[reg >> 2];

    if (ctx->tex_hidden & mach64_3d_tex_hidden_bit(reg))
        return (int32_t) raw;

    switch (reg) {
        case S_XINC_START:
        case S_Y_INC:
        case T_XINC_START:
        case T_Y_INC:
            return mach64_3d_s11_16_decode(raw);
        case S_START:
        case T_START:
            return mach64_3d_u10_11_decode(raw);
        default:
            return (int32_t) raw;
    }
}

/*
 * The interpolators of a draw: color, alpha and Z by their X and Y
 * increments, S and T also by their second-order ones. An X increment is for
 * a step in DST_X_DIR and a Y increment for one in DST_Y_DIR, so a step adds
 * them whatever the direction.
 */
typedef struct mach64_3d_interp_t {
    int64_t r, g, b, a, z, s, t;
    int64_t rx, gx, bx, ax, zx;
    int64_t ry, gy, by, ay, zy;
    int64_t sxi, syi, sx2, sy2, sxy2;
    int64_t txi, tyi, tx2, ty2, txy2;
} mach64_3d_interp_t;

static void
mach64_3d_interp_load(mach64_3d_t *ctx, mach64_3d_interp_t *p)
{
    const uint32_t *regs = ctx->regs;

    p->r    = mach64_3d_s8_12_decode(regs[RED_START >> 2]);
    p->rx   = mach64_3d_s8_12_decode(regs[RED_X_INC >> 2]);
    p->ry   = mach64_3d_s8_12_decode(regs[RED_Y_INC >> 2]);
    p->g    = mach64_3d_s8_12_decode(regs[GREEN_START >> 2]);
    p->gx   = mach64_3d_s8_12_decode(regs[GREEN_X_INC >> 2]);
    p->gy   = mach64_3d_s8_12_decode(regs[GREEN_Y_INC >> 2]);
    p->b    = mach64_3d_s8_12_decode(regs[BLUE_START >> 2]);
    p->bx   = mach64_3d_s8_12_decode(regs[BLUE_X_INC >> 2]);
    p->by   = mach64_3d_s8_12_decode(regs[BLUE_Y_INC >> 2]);
    p->a    = mach64_3d_s8_12_decode(regs[ALPHA_START >> 2]);
    p->ax   = mach64_3d_s8_12_decode(regs[ALPHA_X_INC >> 2]);
    p->ay   = mach64_3d_s8_12_decode(regs[ALPHA_Y_INC >> 2]);
    p->z    = mach64_3d_s16_12_decode(regs[Z_START >> 2]);
    p->zx   = mach64_3d_s16_12_decode(regs[Z_X_INC >> 2]);
    p->zy   = mach64_3d_s16_12_decode(regs[Z_Y_INC >> 2]);
    p->s    = mach64_3d_tex_decode(ctx, S_START);
    p->sxi  = mach64_3d_tex_decode(ctx, S_XINC_START);
    p->syi  = mach64_3d_tex_decode(ctx, S_Y_INC);
    p->sx2  = mach64_3d_s10_16_decode(regs[S_X_INC2 >> 2]);
    p->sy2  = mach64_3d_s10_16_decode(regs[S_Y_INC2 >> 2]);
    p->sxy2 = mach64_3d_s10_16_decode(regs[S_XY_INC2 >> 2]);
    p->t    = mach64_3d_tex_decode(ctx, T_START);
    p->txi  = mach64_3d_tex_decode(ctx, T_XINC_START);
    p->tyi  = mach64_3d_tex_decode(ctx, T_Y_INC);
    p->tx2  = mach64_3d_s10_16_decode(regs[T_X_INC2 >> 2]);
    p->ty2  = mach64_3d_s10_16_decode(regs[T_Y_INC2 >> 2]);
    p->txy2 = mach64_3d_s10_16_decode(regs[T_XY_INC2 >> 2]);
}

static void
mach64_3d_interp_step_x(mach64_3d_interp_t *p)
{
    p->r += p->rx;
    p->g += p->gx;
    p->b += p->bx;
    p->a += p->ax;
    p->z += p->zx;
    p->s += p->sxi;
    p->sxi += p->sx2;
    p->syi += p->sxy2;
    p->t += p->txi;
    p->txi += p->tx2;
    p->tyi += p->txy2;
}

static void
mach64_3d_interp_step_y(mach64_3d_interp_t *p)
{
    p->r += p->ry;
    p->g += p->gy;
    p->b += p->by;
    p->a += p->ay;
    p->z += p->zy;
    p->s += p->syi;
    p->syi += p->sy2;
    p->sxi += p->sxy2;
    p->t += p->tyi;
    p->tyi += p->ty2;
    p->txi += p->txy2;
}

/* The value of a second-order interpolator after n steps, and the step
   that leaves it in the given direction. */
static int64_t
mach64_3d_quad_at(int64_t start, int64_t inc, int64_t inc2, int n)
{
    return start + (int64_t) n * inc + ((int64_t) n * (n - 1) / 2) * inc2;
}

static int64_t
mach64_3d_quad_step(int64_t inc, int64_t inc2, int n, int dir)
{
    return (dir > 0) ? (inc + (int64_t) n * inc2) : (-inc - (int64_t) (n - 1) * inc2);
}

/*
 * One scan line of an edge's Bresenham walker: the axial Y step adds INC,
 * then each X step adds DEC until the error turns. A shallow edge moves X
 * by more than a pixel between scan lines. zero_negative breaks the tie of
 * a zero error. The DEC of a valid edge is negative; a bad one cannot hang
 * the walker.
 */
static int
mach64_3d_edge_step(int *x, int *err, int inc, int dec, int dir, int zero_negative)
{
    int old   = *x;
    int steps = 0;

    *err += inc;
    while (((*err > 0) || ((*err == 0) && !zero_negative)) && (steps < 8192)) {
        *x += dir;
        *err += dec;
        steps++;
        if ((dec >= 0) && ((*err > 0) || ((*err == 0) && !zero_negative)))
            break;
    }
    return *x - old;
}

/*
 * The pixels of a scan line between the edges. They follow the edges' roles,
 * not left and right: the leading edge owns its boundary pixel and the
 * trailing one does not, so a left to right fill (TRAP_FILL_DIR) is
 * [lead, trail) and a right to left one (trail, lead]. Edges that cross draw
 * nothing, and a span with lead == trail is empty: ATI's HAL gives a shared
 * edge that only one side may draw the same lead and trail, and drawing it
 * shows the edges bright in additive scenes.
 */
static int
mach64_3d_trapezoid_clip_span(int lead, int trail, int fill_left_to_right, int sc_left, int sc_right, int *first, int *end)
{
    int lo;
    int hi;

    if ((sc_left > sc_right) || (lead == trail))
        return 0;

    if (fill_left_to_right) {
        if (lead > trail)
            return 0;
        lo = lead;
        hi = trail;
    } else {
        if (trail > lead)
            return 0;
        lo = trail + 1;
        hi = lead + 1;
    }

    if (lo < sc_left)
        lo = sc_left;
    if (hi > (sc_right + 1))
        hi = sc_right + 1;
    if (lo >= hi)
        return 0;

    *first = lo;
    *end   = hi;
    return 1;
}

/* The destination of a draw, with the scissors cut to it. */
typedef struct mach64_3d_dst_t {
    uint32_t base;
    int      pitch;
    int      format;
    int      bpp;
    int      left;
    int      right;
    int      top;
    int      bottom;
} mach64_3d_dst_t;

/*
 * The scissors are signed and inclusive, and an inverted rectangle draws
 * nothing. X is further cut to the pitch: past it a draw would only run
 * into the next rows, and a default scissor of 8191 pixels would turn a bad
 * draw into millions of host operations. Rows past the end of video memory
 * wrap to its start.
 */
static int
mach64_3d_dst_init(mach64_t *mach64, mach64_3d_dst_t *dst)
{
    dst->format = mach64_3d_dst_format(mach64);
    dst->bpp    = mach64_3d_bytes_per_pixel(dst->format);
    dst->base   = (mach64->dst_off_pitch & 0xfffff) << 3;
    dst->pitch  = ((mach64->dst_off_pitch >> 22) & 0x3ff) << 3;
    dst->left   = mach64_3d_sign_extend(mach64->sc_left_right, SC_X_BITS);
    dst->right  = mach64_3d_sign_extend(mach64->sc_left_right >> 16, SC_X_BITS);
    dst->top    = mach64_3d_sign_extend(mach64->sc_top_bottom, 15);
    dst->bottom = mach64_3d_sign_extend(mach64->sc_top_bottom >> 16, 15);
    if (!dst->pitch)
        return 0;

    if (dst->left < 0)
        dst->left = 0;
    if (dst->top < 0)
        dst->top = 0;
    if (dst->right >= dst->pitch)
        dst->right = dst->pitch - 1;
    return 1;
}

/* Tells the engine timing model the pixels and scan lines a draw walked and
   what each pixel takes from memory. */
static void
mach64_3d_report_work(mach64_3d_t *ctx, uint32_t pixels, uint32_t rows)
{
    mach64_t        *mach64 = ctx->mach64;
    uint32_t         cntl   = ctx->regs[SCALE_3D_CNTL >> 2];
    uint32_t         z_cntl = ctx->regs[Z_CNTL >> 2];
    int              fcn    = (cntl >> SCALE_3D_FCN_SHIFT) & 3;
    int              z_test = (z_cntl >> Z_TEST_SHIFT) & 7;
    int              blend  = (cntl >> TEX_BLEND_FCN) & 3;
    int              z_on   = (z_cntl & Z_EN) && (((ctx->regs[Z_OFF_PITCH >> 2] >> 22) & 0x3ff) != 0);
    mach64_3d_work_t work   = { 0 };

    work.pixels   = pixels;
    work.rows     = rows;
    work.dst_bits = mach64_3d_bytes_per_pixel(mach64_3d_dst_format(mach64)) * 8;
    if (fcn == FCN_TEXTURE) {
        work.tex_bits = mach64_3d_bytes_per_pixel(mach64_3d_src_format(mach64)) * 8;
        if (cntl & MIP_MAP_DISABLE)
            work.texels = ((cntl & BILINEAR_TEX_EN) || (blend >= 2)) ? 4 : 1;
        else
            work.texels = (blend >= 2) ? 4 : ((blend == 1) ? 2 : ((cntl & BILINEAR_TEX_EN) ? 4 : 1));
    }
    work.z_read   = z_on && (z_test != 0) && (z_test != 7);
    work.z_write  = z_on && !!(z_cntl & Z_MASK);
    work.dst_read = (((cntl >> ALPHA_FOG_SHIFT) & 3) == ALPHA_FOG_BLEND) || mach64_3d_destination_compare_enabled(mach64->clr_cmp_cntl);
    mach64_timing_3d(mach64, &work);
}

/* ---- What gfx3d draws of both engines: the 3D Rage's spans and the Rage Pro's triangles ---- */

/* The comparisons of Z_TEST and the Rage Pro's ALPHA_TEST, by their code. */
static const gfx3d_compare_t mach64_3d_gfx3d_compare[8] = { GFX3D_CMP_NEVER, GFX3D_CMP_LESS, GFX3D_CMP_LESS_EQUAL, GFX3D_CMP_EQUAL,
                                                            GFX3D_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER, GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_ALWAYS };

/* A pixel type that holds a colour. The engine packs no other: a pixel of one, 32 bits wide, is stored as 0. */
gfx3d_format_t
mach64_3d_gfx3d_format(int format)
{
    switch (format) {
        case 2: /* RGB332, as a destination */
        case 7:
            return GFX3D_FMT_RGB332;
        case 3:
            return GFX3D_FMT_ARGB1555;
        case 4:
            return GFX3D_FMT_RGB565;
        case 8:
            return GFX3D_FMT_Y8;
        case 15:
            return GFX3D_FMT_ARGB4444;
        default:
            return GFX3D_FMT_ARGB8888;
    }
}

static gfx3d_format_t
mach64_3d_gfx3d_texel(int format)
{
    switch (format) {
        case 2:
            return GFX3D_FMT_CI8;
        case 11:
            return GFX3D_FMT_YUYV;
        case 14:
            return GFX3D_FMT_AYUV8888;
        default:
            return mach64_3d_gfx3d_format(format);
    }
}

/* A stored value's bits, or a mask of them, as those of the ARGB8888 its channels widen to. */
static uint32_t
mach64_3d_gfx3d_widen(int format, uint32_t v)
{
    switch (format) {
        case 3:
            return ((v & 0x8000) << 16) | ((v & 0x7c00) << 9) | ((v & 0x03e0) << 6) | ((v & 0x1f) << 3);
        case 4:
            return ((v & 0xf800) << 8) | ((v & 0x07e0) << 5) | ((v & 0x1f) << 3);
        case 7:
            return ((v & 0xe0) << 16) | ((v & 0x1c) << 11) | ((v & 0x03) << 6);
        case 15:
            return ((v & 0xf000) << 16) | ((v & 0x0f00) << 12) | ((v & 0x00f0) << 8) | ((v & 0x000f) << 4);
        default:
            return v & 0xffffff;
    }
}

/* A map's texel key: the colour of every type but a pseudo-colour one, which compares its index, as keys gfx3d
   compares the texel by. */
static void
mach64_3d_gfx3d_key(const mach64_3d_texture_t *map, gfx3d_texture_t *t)
{
    static const gfx3d_compare_t funcs[8] = { GFX3D_CMP_NEVER, GFX3D_CMP_ALWAYS, GFX3D_CMP_NEVER, GFX3D_CMP_NEVER,
                                              GFX3D_CMP_NOT_EQUAL, GFX3D_CMP_EQUAL, GFX3D_CMP_NEVER, GFX3D_CMP_NEVER };
    const int                    index    = map->format == 2;

    t->key[0].func = funcs[map->key_fcn & 7];
    t->key[0].mask = index ? (map->key_mask & 0xff) : mach64_3d_gfx3d_widen(map->format, map->key_mask);
    t->key[0].key  = index ? (map->key & 0xff) : mach64_3d_gfx3d_widen(map->format, map->key);
    if ((map->format == 8) || (map->format == 14)) /* an unpacked type keeps its 24-bit colour */
        t->key[0].mask &= 0xffffff;
}

/* A map's texels, as both engines read them: their type, their range, YUV's matrix and chroma, a pseudo-colour type's
   palette and CI4 nibble, and the key. */
static void
mach64_3d_gfx3d_texels(mach64_3d_t *ctx, const mach64_3d_texture_t *map, gfx3d_texture_t *t)
{
    t->format        = mach64_3d_gfx3d_texel(map->format);
    t->zero_extend   = map->dynamic_range ? 0 : GFX3D_ZERO_EXTEND_COLOR;
    t->yuv           = *mach64_y2r(ctx->mach64->dp_pix_width & DP_CONVERSION_TEMP);
    t->pair_chroma   = 1;
    t->signed_chroma = (ctx->regs[SCALE_3D_CNTL >> 2] & APPLE_YUV_MODE) != 0;
    if (t->format == GFX3D_FMT_CI8) {
        const uint32_t ci4 = ctx->mach64->dp_pix_width & (CI4_RGB_LOW_NIBBLE | CI4_RGB_HIGH_NIBBLE);

        for (int i = 0; i < 256; i++)
            ctx->palette_argb[i] = 0xff000000 | (ctx->texture_palette[i] & 0x00ffffff);
        t->palette    = ctx->palette_argb;
        t->index_mask = 0xff;
        if ((ci4 == CI4_RGB_LOW_NIBBLE) || (ci4 == CI4_RGB_HIGH_NIBBLE)) {
            t->index_shift = (ci4 == CI4_RGB_HIGH_NIBBLE) ? 4 : 0;
            t->index_mask  = 0x0f;
            t->index_base  = (uint8_t) (((ctx->mach64->dp_pix_width >> CI4_RGB_INDEX_SHIFT) & 0x0f) << 4);
        }
    }
    if (map->key_fcn)
        mach64_3d_gfx3d_key(map, t);
}

/* Whether DP_SRC puts a constant colour in place of the engine's: DP_MONO_SRC always one, DP_FRGD_SRC the background
   or foreground colour. */
static int
mach64_3d_dp_constant(const mach64_t *mach64)
{
    const uint32_t frgd = (mach64->dp_src >> 8) & 7;

    return (((mach64->dp_src >> 16) & 3) == MONO_SRC_1) && ((frgd == SRC_BG) || (frgd == SRC_FG));
}

/* The destination of a draw of either engine: its type, place, scissors and write mask; the constant colour DP_SRC puts
   in place of the engine's, and 0 in a type the engine does not pack; the destination colour key. */
static void
mach64_3d_gfx3d_destination(const mach64_t *mach64, const mach64_3d_dst_t *dst, gfx3d_state_t *st)
{
    const uint32_t pixel_mask  = (dst->bpp == 4) ? 0xffffffff : ((1u << (dst->bpp * 8)) - 1);
    const int      dp_constant = mach64_3d_dp_constant(mach64);

    st->color_format        = mach64_3d_gfx3d_format(dst->format);
    st->color_buffer.offset = dst->base;
    st->color_buffer.pitch  = (uint32_t) dst->pitch * dst->bpp;
    st->color_write_mask    = mach64->write_mask & pixel_mask;
    st->color_constant      = dp_constant || (dst->format == 11) || (dst->format == 14);
    if (dp_constant)
        st->constant_color = mach64_3d_dp_select_source(mach64->dp_src, mach64->dp_bkgd_clr, mach64->dp_frgd_clr, 0);
    st->clip_left   = dst->left;
    st->clip_top    = dst->top;
    st->clip_right  = dst->right + 1;
    st->clip_bottom = dst->bottom + 1;
    if (mach64_3d_destination_compare_enabled(mach64->clr_cmp_cntl)) {
        st->dest_key.mode = ((mach64->clr_cmp_cntl & 7) == 4) ? GFX3D_KEY_NOT_EQUAL : GFX3D_KEY_EQUAL;
        if ((mach64->clr_cmp_cntl & 7) != 1) { /* 1 is always, as of no bits compared */
            st->dest_key.mask = mach64->clr_cmp_mask & pixel_mask;
            st->dest_key.key  = mach64->clr_cmp_clr & pixel_mask;
        }
    }
}

/* An operand, the value of a source as it is, of another's alpha, complemented. */
static gfx3d_operand_t
mach64_3d_gfx3d_operand(gfx3d_source_t source, int alpha, int complement)
{
    gfx3d_operand_t o;

    memset(&o, 0, sizeof(o));
    o.source     = source;
    o.alpha      = (uint8_t) alpha;
    o.complement = (uint8_t) complement;
    return o;
}

/* a * 1: a as it is. */
gfx3d_combine_t
mach64_3d_gfx3d_pass(gfx3d_source_t source)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.a = mach64_3d_gfx3d_operand(source, 0, 0);
    c.c = mach64_3d_gfx3d_operand(GFX3D_SOURCE_ZERO, 0, 1);
    return c;
}

/* a * b, the product as given. */
static gfx3d_combine_t
mach64_3d_gfx3d_product(gfx3d_source_t a, gfx3d_source_t b, gfx3d_product_t product)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.a           = mach64_3d_gfx3d_operand(a, 0, 0);
    c.c           = mach64_3d_gfx3d_operand(b, 0, 0);
    c.own_product = 1;
    c.product     = product;
    return c;
}

/* from a to b by the alpha of f, the one rounding a lerp has. */
static gfx3d_combine_t
mach64_3d_gfx3d_lerp(gfx3d_source_t a, gfx3d_source_t b, gfx3d_source_t f, int alpha)
{
    gfx3d_combine_t c;

    memset(&c, 0, sizeof(c));
    c.a           = mach64_3d_gfx3d_operand(b, 0, 0);
    c.b           = mach64_3d_gfx3d_operand(a, 0, 0);
    c.c           = mach64_3d_gfx3d_operand(f, alpha, 0);
    c.d           = mach64_3d_gfx3d_operand(a, 0, 0);
    c.own_product = 1;
    c.product     = GFX3D_PRODUCT_ROUND;
    return c;
}

/* The texture's alpha as the light takes it: the texture's own, the interpolated one without TEX_MAP_AEN, or what
   TEX_AMASK_AEN makes of its low bit. */
static gfx3d_source_t
mach64_3d_gfx3d_texture_alpha(uint32_t cntl, gfx3d_combiner_t *c)
{
    if (!(cntl & TEX_MAP_AEN))
        return GFX3D_SOURCE_ITERATED;
    if (!(cntl & TEX_AMASK_AEN))
        return GFX3D_SOURCE_TEXTURE;
    if (cntl & TEX_AMASK_MODE) { /* opaque where it is set, else the interpolated one */
        c->color0      = 0xff000000;
        c->select_bits = 1;
        return GFX3D_SOURCE_SELECTED;
    }
    c->key[0].source    = GFX3D_SOURCE_TEXTURE; /* no pixel where it is clear, else the interpolated one */
    c->key[0].test.func = GFX3D_CMP_EQUAL;
    c->key[0].test.mask = 0x01000000;
    return GFX3D_SOURCE_ITERATED;
}

/* A blend factor of the Rage Pro, of the source or of the destination. */
int
mach64_3d_gfx3d_factor(int code, int source, int saturate)
{
    static const gfx3d_blend_t of_source[8] = { GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR,
                                                GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA,
                                                GFX3D_BLEND_INV_DST_ALPHA };
    static const gfx3d_blend_t of_dest[8]   = { GFX3D_BLEND_ZERO, GFX3D_BLEND_ONE, GFX3D_BLEND_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR,
                                                GFX3D_BLEND_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_DST_ALPHA,
                                                GFX3D_BLEND_INV_DST_ALPHA };

    if (source && saturate && (code == 4))
        return GFX3D_BLEND_SRC_ALPHA_SATURATE;
    return source ? of_source[code & 7] : of_dest[code & 7];
}

/*
 * The 3D Rage's draws, through gfx3d_draw_spans: the state of SCALE_3D_CNTL, Z_CNTL, the texture and the destination,
 * once a draw, and a span of each scan line, its interpolators at its first pixel.
 */

/* The texture as the 3D Rage samples it: the largest map and the levels below it, a texel of level l 2^(26 - its
   size + l) units of S and T, wrapping at its pitch; the filters of TEX_BLEND_FCN and BILINEAR_TEX_EN, the key of
   NEAREST_TEX_VIS. */
static void
mach64_3d_span_texture(mach64_3d_t *ctx, uint32_t cntl, gfx3d_texture_t *t)
{
    const unsigned int  fcn = (cntl >> TEX_BLEND_FCN) & 3;
    mach64_3d_texture_t map;

    mach64_3d_texture_init(ctx, mach64_3d_src_format(ctx->mach64), &map);
    gfx3d_texture_reset(t);
    mach64_3d_gfx3d_texels(ctx, &map, t);
    t->log2_width  = (unsigned int) map.pitch_log2;
    t->log2_height = (unsigned int) map.height_log2;
    t->levels      = (cntl & MIP_MAP_DISABLE) ? 1 : (unsigned int) (map.max_lod + 1);
    for (unsigned int level = 0; level < t->levels; level++)
        t->level_offset[level] = ctx->regs[(TEX_0_OFF + ((map.size_log2 - (int) level) << 2)) >> 2];
    t->span_coord_shift = (unsigned int) map.coord_shift;
    t->lod_rule         = GFX3D_LOD_MAX_DERIVATIVE;
    t->filter_rule      = GFX3D_FILTER_RULE_CELLS;
    t->mag_filter       = (cntl & BILINEAR_TEX_EN) ? GFX3D_FILTER_LINEAR : ((fcn >= 2) ? GFX3D_FILTER_DISCARD : GFX3D_FILTER_NEAREST);
    t->min_filter       = (fcn >= 2) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    if (!(cntl & MIP_MAP_DISABLE))
        t->mip_filter = (fcn == 1) ? GFX3D_MIP_LINEAR : ((fcn == 3) ? GFX3D_MIP_OTHER_ALPHA : GFX3D_MIP_NEAREST);
    t->key_nearest = (cntl & NEAREST_TEX_VIS) != 0;
    t->key_rule    = GFX3D_KEY_RULE_ANY;
}

/* The source of a pixel: the shading, or the texel lit by TEX_LIGHT_FCN (COLOR_OVERRIDE's shading with the texel's
   alpha); then ALPHA_FOG_EN's fog, towards DP_FRGD_CLR by the shading's alpha. The texel's alpha is the shading's
   without TEX_MAP_AEN, or TEX_AMASK_AEN's of its low bit, but for TEX_BLEND_FCN 3 under a blend, whose is the distance
   to the other level. */
static void
mach64_3d_span_combiner(const mach64_t *mach64, uint32_t cntl, int textured, gfx3d_state_t *st)
{
    gfx3d_combiner_t *c         = &st->combiner;
    const unsigned    alpha_fog = (cntl >> ALPHA_FOG_SHIFT) & 3;
    gfx3d_source_t    alpha;

    st->combine = 1;
    if (textured) {
        c->stage[0].rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
        c->stage[0].alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
        alpha             = mach64_3d_uses_lod_alpha(alpha_fog, (cntl >> TEX_BLEND_FCN) & 3) ? GFX3D_SOURCE_TEXTURE : mach64_3d_gfx3d_texture_alpha(cntl, c);
        c->color.alpha    = mach64_3d_gfx3d_pass(alpha);
        if (mach64_3d_color_override(mach64->chip, cntl))
            c->color.rgb = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        else if (((cntl >> TEX_LIGHT_FCN) & 3) == 1)
            c->color.rgb = mach64_3d_gfx3d_product(GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_ITERATED, GFX3D_PRODUCT_TRUNCATE);
        else if (((cntl >> TEX_LIGHT_FCN) & 3) == 2) {
            c->color.rgb   = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_TEXTURE, alpha, 1);
            c->color.alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        } else
            c->color.rgb = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXTURE);
    } else {
        c->color.rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        c->color.alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
    }
    if (alpha_fog == ALPHA_FOG_FOG) {
        st->fog       = 1;
        st->fog_color = 0xff000000 | (mach64->dp_frgd_clr & 0x00ffffff);
        c->fog.rgb    = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_FOG_COLOR, GFX3D_SOURCE_COLOR, GFX3D_SOURCE_ITERATED, 1);
        c->fog.alpha  = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_FOG_COLOR, GFX3D_SOURCE_COLOR, GFX3D_SOURCE_ITERATED, 1);
    }
}

/* ALPHA_FOG_EN's blend: the Rage Pro's first six factors, 1 for the others, (s * fs + d * fd + 127) / 255. */
static void
mach64_3d_span_blend(uint32_t cntl, gfx3d_state_t *st)
{
    const int src = (cntl >> ALPHA_BLEND_SRC) & 7;
    const int dst = (cntl >> ALPHA_BLEND_DST) & 7;

    if (((cntl >> ALPHA_FOG_SHIFT) & 3) != ALPHA_FOG_BLEND)
        return;
    st->blend            = 1;
    st->blend_src        = (src < 6) ? (gfx3d_blend_t) mach64_3d_gfx3d_factor(src, 1, 0) : GFX3D_BLEND_ONE;
    st->blend_dst        = (dst < 6) ? (gfx3d_blend_t) mach64_3d_gfx3d_factor(dst, 0, 0) : GFX3D_BLEND_ONE;
    st->blend_op         = GFX3D_BLEND_OP_ADD;
    st->blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
}

#ifdef MACH64_RAGEPRO_ERROR_DIFFUSION
#    define MACH64_3D_PRO_DIFFUSES 1 /* a developer's switch: the Rage Pro diffuses as the 3D Rage does */
#else
#    define MACH64_3D_PRO_DIFFUSES 0
#endif

/* Whether the engine has X error diffusion: the Rage Pro's is not modelled. */
int
mach64_3d_diffuses(const mach64_t *mach64)
{
    return (mach64->chip->engine3d != MACH64_3D_PRO) || MACH64_3D_PRO_DIFFUSES;
}

/* Reducing the colour to the destination, as the engine packs a pixel (SCALE_3D_CNTL 4:1): DITHER_EN's table
   (SCALE_DITHER) or X error diffusion, cleared at each scan line by DITHER_INIT, RED_DITHER_MAX keeping a dithered
   RGB332 red below 7 (palette entries 224-255 left alone); ROUND_EN without it; nothing of a pseudo-colour
   destination. The table is a 4x4 Bayer stand-in for what was not measured. A Rage Pro (pro) writing 15 or 16 bits
   has its own, 4 by 8 and by the absolute screen position, measured on a real card (ATI driver 5.30, 3DCIF
   4.11.1.2692): GFX3D_DITHER_FULL_RANGE_GREEN. Without diffusion (diffuses) DITHER_EN without the table is off. */
void
mach64_3d_reduce(int pro, int diffuses, uint32_t cntl, int format, gfx3d_reduce_t *rd)
{
    memset(rd, 0, sizeof(gfx3d_reduce_t));
    if (format == 2)
        return;
    if (!(cntl & DITHER_EN) || (!(cntl & SCALE_DITHER) && !diffuses)) {
        rd->round = (cntl & ROUND_EN) != 0;
        return;
    }
    if (!(cntl & SCALE_DITHER)) {
        rd->diffuse           = 1;
        rd->diffuse_row_reset = (cntl & DITHER_INIT) != 0;
    } else if (pro && ((format == 3) || (format == 4))) {
        rd->dither = GFX3D_DITHER_FULL_RANGE_GREEN;
        rd->matrix = GFX3D_DITHER_4X8;
    } else
        rd->dither = GFX3D_DITHER_FIFTEENTHS;
    if ((format == 7) && (cntl & RED_DITHER_MAX))
        rd->red_max = 6;
}

/* A draw's reduction, as the chip packs a pixel; and on the 3D Rage a blended channel of 15 and 16 bits the table leaves
   as it was. A Rage Pro dithers the blended value like any other, as its triangles do. */
static void
mach64_3d_span_reduce(const mach64_t *mach64, uint32_t cntl, int format, gfx3d_state_t *st)
{
    const int      pro = mach64->chip->engine3d == MACH64_3D_PRO;
    gfx3d_reduce_t rd;

    mach64_3d_reduce(pro, mach64_3d_diffuses(mach64), cntl, format, &rd);
    st->dither                 = rd.dither;
    st->dither_matrix          = rd.matrix;
    st->dither_red_max         = rd.red_max;
    st->span_diffuse           = rd.diffuse;
    st->span_diffuse_row_reset = rd.diffuse_row_reset;
    st->round                  = rd.round;
    st->span_keep_equal        = !pro && st->blend && (rd.dither != GFX3D_DITHER_NONE) && ((format == 3) || (format == 4));
}

/* The state of a draw of the 3D Rage's into dst: its depth (Z_EN with a Z pitch), its spans' colour and depth fields,
   S8.12 and S16.12, its texture, light, fog, blend and reduction. */
static void
mach64_3d_span_state(mach64_3d_t *ctx, const mach64_3d_dst_t *dst, gfx3d_state_t *st)
{
    mach64_t      *mach64      = ctx->mach64;
    const uint32_t cntl        = ctx->regs[SCALE_3D_CNTL >> 2];
    const uint32_t z_cntl      = ctx->regs[Z_CNTL >> 2];
    const uint32_t z_off_pitch = ctx->regs[Z_OFF_PITCH >> 2];
    const uint32_t z_pitch     = ((z_off_pitch >> 22) & 0x3ff) << 3;
    const int      textured    = ((cntl >> SCALE_3D_FCN_SHIFT) & 3) == FCN_TEXTURE;

    gfx3d_state_reset(st);
    mach64_3d_gfx3d_destination(mach64, dst, st);
    if ((z_cntl & Z_EN) && z_pitch) {
        st->depth_test          = 1;
        st->depth_write         = (z_cntl & Z_MASK) != 0;
        st->depth_func          = mach64_3d_gfx3d_compare[(z_cntl >> Z_TEST_SHIFT) & 7];
        st->depth_bits          = 16;
        st->depth_buffer.offset = (z_off_pitch & 0xfffff) << 3;
        st->depth_buffer.pitch  = z_pitch * 2;
    }
    st->span_color = (gfx3d_fixed_rule_t) { 16, 9, 8 };
    st->span_depth = (gfx3d_fixed_rule_t) { 12, 17, 16 };
    if (textured) {
        st->textures = 1;
        mach64_3d_span_texture(ctx, cntl, &st->texture[0]);
    }
    mach64_3d_span_combiner(mach64, cntl, textured, st);
    mach64_3d_span_blend(cntl, st);
    mach64_3d_span_reduce(mach64, cntl, dst->format, st);
}

/* A sum along a scan line from its value at the leading edge: n steps on at the first pixel, then a step along
   DST_X_DIR, dir, a pixel. */
static gfx3d_fixed_t
mach64_3d_span_sum(int64_t at, int64_t inc, int n, int dir)
{
    const gfx3d_fixed_t f = { at + inc * n, inc * dir, 0 };

    return f;
}

/* The span of the pixels first to end of scan line y, from p's interpolators at its leading edge lead: S and T second
   order, their Y increments for the level of detail changing by the XY ones. */
static void
mach64_3d_span_at(const mach64_3d_interp_t *p, int dir, int y, int lead, int first, int end, gfx3d_fixed_span_t *sp)
{
    const int n = (first - lead) * dir;

    sp->y       = y;
    sp->x       = first;
    sp->n       = end - first;
    sp->r       = mach64_3d_span_sum(p->r, p->rx, n, dir);
    sp->g       = mach64_3d_span_sum(p->g, p->gx, n, dir);
    sp->b       = mach64_3d_span_sum(p->b, p->bx, n, dir);
    sp->a       = mach64_3d_span_sum(p->a, p->ax, n, dir);
    sp->z       = mach64_3d_span_sum(p->z, p->zx, n, dir);
    sp->s.at    = mach64_3d_quad_at(p->s, p->sxi, p->sx2, n);
    sp->s.step  = mach64_3d_quad_step(p->sxi, p->sx2, n, dir);
    sp->s.step2 = p->sx2;
    sp->t.at    = mach64_3d_quad_at(p->t, p->txi, p->tx2, n);
    sp->t.step  = mach64_3d_quad_step(p->txi, p->tx2, n, dir);
    sp->t.step2 = p->tx2;
    sp->sy      = mach64_3d_span_sum(p->syi, p->sxy2, n, dir);
    sp->ty      = mach64_3d_span_sum(p->tyi, p->txy2, n, dir);
}

/* Draws the spans made so far of a draw into a destination of type format: on the X error diffusion of the scaler's
   and the draws before, but for a pseudo-colour one and on a chip without it, which leave it as it was. */
static void
mach64_3d_span_flush(mach64_3d_t *ctx, const gfx3d_state_t *st, int format, unsigned int *count)
{
    if (*count)
        mach64_gfx3d_spans(ctx->mach64->gfx3d, st, ctx->spans, *count,
                           ((format == 2) || !mach64_3d_diffuses(ctx->mach64)) ? NULL : &ctx->dither);
    *count = 0;
}

/*
 * A trapezoid (DST_BRES_LNTH with DRAW_TRAP): the leading edge is DST_Y_X's
 * walker with the 2D engine's error terms, the trailing edge its own one
 * from TRAIL_BRES_*. A triangle is two trapezoids sharing the leading edge.
 * The edges are walked first, a batch of scan lines at a time, and their
 * spans then drawn.
 */
static void
mach64_3d_draw_trapezoid(mach64_3d_t *ctx, uint32_t cmd)
{
    mach64_t            *mach64 = ctx->mach64;
    uint32_t             cntl   = ctx->regs[SCALE_3D_CNTL >> 2];
    int                  fcn    = (cntl >> SCALE_3D_FCN_SHIFT) & 3;
    int                  len    = cmd & 0x7fff;
    int                  lead;
    int                  trail;
    int                  y;
    int                  lead_err;
    int                  trail_err;
    int                  lead_inc   = mach64_3d_sign_extend(mach64->dst_bres_inc, 18);
    int                  lead_dec   = mach64_3d_sign_extend(mach64->dst_bres_dec, 18);
    int                  trail_inc  = mach64_3d_sign_extend(ctx->regs[TRAIL_BRES_INC >> 2], 18);
    int                  trail_dec  = mach64_3d_sign_extend(ctx->regs[TRAIL_BRES_DEC >> 2], 18);
    int                  y_dir      = (mach64->dst_cntl & DST_Y_DIR) ? 1 : -1;
    int                  lead_dir   = (mach64->dst_cntl & DST_X_DIR) ? 1 : -1;
    int                  trail_dir  = (mach64->dst_cntl & TRAIL_X_DIR) ? 1 : -1;
    int                  fill_l2r   = !!(mach64->dst_cntl & TRAP_FILL_DIR);
    int                  lead_zneg  = !!(mach64->dst_cntl & DST_BRES_SIGN);
    int                  trail_zneg = !!(mach64->dst_cntl & TRAIL_BRES_SIGN);
    int                  initial_steps;
    uint32_t             walked = 0;
    unsigned int         count  = 0;
    mach64_3d_dst_t      dst;
    gfx3d_state_t        st;
    mach64_3d_interp_t   interp;
    mach64_3d_interp_t  *p = &interp;

    if (!len || !fcn || !mach64_3d_bytes_per_pixel(mach64_3d_dst_format(mach64)))
        return;
    if ((fcn == FCN_TEXTURE) && !mach64_3d_bytes_per_pixel(mach64_3d_src_format(mach64)))
        return;

    lead = mach64_3d_sign_extend(mach64->dst_y_x >> 16, 13);
    y    = mach64_3d_sign_extend(mach64->dst_y_x, 15);

    /* TRAIL_X loads with bit 31 of the command, else it is where the last
       trapezoid left it (VT/RAGE RRG 4-46). */
    if ((cmd & LINE_DIS) || !ctx->trail_valid) {
        ctx->trail_x     = mach64_3d_sign_extend(cmd >> 16, 13);
        ctx->trail_valid = 1;
    }
    trail     = ctx->trail_x;
    /* The leading and trailing Bresenham fields are signed 18-bit values,
       just as for lines. Reserved high bits must not change an edge's
       slope or turn a zero-extended negative error into an initial X walk. */
    lead_err  = mach64_3d_sign_extend(mach64->dst_bres_err, 18);
    trail_err = mach64_3d_sign_extend(ctx->regs[TRAIL_BRES_ERR >> 2], 18);

    if (!mach64_3d_dst_init(mach64, &dst))
        return;
    mach64_3d_span_state(ctx, &dst, &st);
    mach64_3d_interp_load(ctx, p);

    /*
     * ATI's HAL leaves a positive starting error for the walkers to take up
     * (ATI3DCIF 4.03.2510 takes these X steps in software for older chips):
     * take them before the first span, without INC or a Y step. START may
     * be a point outside the triangle; the field wraps on the way to the
     * edge rather than clamping.
     */
    initial_steps = (lead_dec < 0) ? mach64_3d_edge_step(&lead, &lead_err, 0, lead_dec, lead_dir, lead_zneg) : 0;
    if (initial_steps < 0)
        initial_steps = -initial_steps;
    if (trail_dec < 0)
        mach64_3d_edge_step(&trail, &trail_err, 0, trail_dec, trail_dir, trail_zneg);
    if (initial_steps) {
        p->r = mach64_3d_s8_12_decode((uint32_t) (p->r + p->rx * initial_steps));
        p->g = mach64_3d_s8_12_decode((uint32_t) (p->g + p->gx * initial_steps));
        p->b = mach64_3d_s8_12_decode((uint32_t) (p->b + p->bx * initial_steps));
        p->a = mach64_3d_s8_12_decode((uint32_t) (p->a + p->ax * initial_steps));
        p->z = mach64_3d_s16_12_decode((uint32_t) (p->z + p->zx * initial_steps));
        p->s = mach64_3d_quad_at(p->s, p->sxi, p->sx2, initial_steps);
        p->sxi += p->sx2 * initial_steps;
        p->syi += p->sxy2 * initial_steps;
        p->t = mach64_3d_quad_at(p->t, p->txi, p->tx2, initial_steps);
        p->txi += p->tx2 * initial_steps;
        p->tyi += p->txy2 * initial_steps;
    }

    for (int i = 0; i < len; i++) {
        int first;
        int end;
        int lead_steps;

        if ((y >= dst.top) && (y <= dst.bottom) && mach64_3d_trapezoid_clip_span(lead, trail, fill_l2r, dst.left, dst.right, &first, &end)) {
            mach64_3d_span_at(p, lead_dir, y, lead, first, end, &ctx->spans[count++]);
            walked += end - first;
            if (count == MACH64_3D_ROWS)
                mach64_3d_span_flush(ctx, &st, dst.format, &count);
        }

        /* Down a scan line: one Y step of the interpolators, then an X
           step for each X step of the leading edge. */
        lead_steps = mach64_3d_edge_step(&lead, &lead_err, lead_inc, lead_dec, lead_dir, lead_zneg);
        if (lead_steps < 0)
            lead_steps = -lead_steps;
        mach64_3d_edge_step(&trail, &trail_err, trail_inc, trail_dec, trail_dir, trail_zneg);
        mach64_3d_interp_step_y(p);
        for (int step = 0; step < lead_steps; step++)
            mach64_3d_interp_step_x(p);
        y += y_dir;
    }
    mach64_3d_span_flush(ctx, &st, dst.format, &count);

    /*
     * The edges and interpolators are live registers, like a line's DST_Y_X:
     * the HAL draws a triangle's second trapezoid with a new TRAIL_X and
     * DST_Y_X left where the first one ended.
     */
    mach64->dst_y_x                = ((lead & 0x1fff) << 16) | (y & 0x7fff);
    mach64->dst_bres_err           = lead_err;
    ctx->trail_x                   = trail;
    ctx->regs[TRAIL_BRES_ERR >> 2] = trail_err;
    ctx->regs[RED_START >> 2]      = mach64_3d_s8_12_encode(p->r);
    ctx->regs[GREEN_START >> 2]    = mach64_3d_s8_12_encode(p->g);
    ctx->regs[BLUE_START >> 2]     = mach64_3d_s8_12_encode(p->b);
    ctx->regs[ALPHA_START >> 2]    = mach64_3d_s8_12_encode(p->a);
    ctx->regs[Z_START >> 2]        = mach64_3d_s16_12_encode(p->z);
    ctx->regs[S_START >> 2]        = p->s;
    ctx->regs[S_Y_INC >> 2]        = p->syi;
    ctx->regs[S_XINC_START >> 2]   = p->sxi;
    ctx->regs[T_START >> 2]        = p->t;
    ctx->regs[T_Y_INC >> 2]        = p->tyi;
    ctx->regs[T_XINC_START >> 2]   = p->txi;
    ctx->tex_hidden                = TEX_HIDDEN_ALL;

    if (mach64->timing)
        mach64_3d_report_work(ctx, walked, len);
}

/*
 * 3D lines. DP_SRC's foreground source 5 is the scaler or 3D data: an
 * ordinary Bresenham line, colored by the interpolators (SCALE_3D_FCN 3) or
 * the texture (2). The Windows 95 HAL draws wireframe edges and points so.
 * Lines that are not shading or texturing, polygon outlines and the scaler
 * stay with the 2D engine.
 */
static int
mach64_3d_is_line(mach64_3d_t *ctx, uint32_t cmd)
{
    mach64_t *mach64 = ctx->mach64;
    unsigned  fcn    = (ctx->regs[SCALE_3D_CNTL >> 2] >> SCALE_3D_FCN_SHIFT) & 3;

    if ((cmd & DRAW_TRAP) || (mach64->dst_cntl & DST_POLYGON_EN))
        return 0;
    return ((fcn == FCN_TEXTURE) || (fcn == FCN_SHADE)) && (((mach64->dp_src >> 16) & 3) == MONO_SRC_1) && (((mach64->dp_src >> 8) & 7) == SRC_3D);
}

/*
 * The tie of a zero error: DST_BRES_SIGN, or with BRES_SIGN_AUTO positive
 * for an X-major line going up the screen (DST_Y_DIR 0) or a Y-major one
 * going left (DST_X_DIR 0), negative the other way. Connected line strips
 * join on it.
 */
static int
mach64_3d_line_zero_negative(const mach64_t *mach64, int y_major)
{
    if (!(mach64->dst_cntl & BRES_SIGN_AUTO))
        return !!(mach64->dst_cntl & DST_BRES_SIGN);
    if (y_major)
        return !!(mach64->dst_cntl & DST_X_DIR);
    return !!(mach64->dst_cntl & DST_Y_DIR);
}

static void
mach64_3d_draw_line(mach64_3d_t *ctx, uint32_t cmd)
{
    mach64_t          *mach64  = ctx->mach64;
    int                len     = cmd & 0x7fff;
    int                x       = mach64_3d_sign_extend(mach64->dst_y_x >> 16, 13);
    int                y       = mach64_3d_sign_extend(mach64->dst_y_x, 15);
    int                x_dir   = (mach64->dst_cntl & DST_X_DIR) ? 1 : -1;
    int                y_dir   = (mach64->dst_cntl & DST_Y_DIR) ? 1 : -1;
    int                y_major = !!(mach64->dst_cntl & DST_Y_MAJOR);
    int                zneg    = mach64_3d_line_zero_negative(mach64, y_major);
    int                err     = mach64_3d_sign_extend(mach64->dst_bres_err, 18);
    int                inc     = mach64_3d_sign_extend(mach64->dst_bres_inc, 18);
    int                dec     = mach64_3d_sign_extend(mach64->dst_bres_dec, 18);
    unsigned int       count   = 0;
    mach64_3d_dst_t    dst;
    gfx3d_state_t      st;
    mach64_3d_interp_t p;

    /* LINE_DIS loads the line without drawing it. */
    if (cmd & LINE_DIS)
        return;

    /* Without a pixel type the line draws nothing, as for a trapezoid. */
    if (!len || !mach64_3d_bytes_per_pixel(mach64_3d_dst_format(mach64)))
        return;
    if ((((ctx->regs[SCALE_3D_CNTL >> 2] >> SCALE_3D_FCN_SHIFT) & 3) == FCN_TEXTURE) && !mach64_3d_bytes_per_pixel(mach64_3d_src_format(mach64)))
        return;
    if (!mach64_3d_dst_init(mach64, &dst))
        return;
    mach64_3d_span_state(ctx, &dst, &st);
    if (st.depth_test) /* a line's pixel past the Z pitch draws nothing */
        st.clip_right = (st.clip_right < (int) (st.depth_buffer.pitch / 2)) ? st.clip_right : (int) (st.depth_buffer.pitch / 2);
    mach64_3d_interp_load(ctx, &p);

    for (int i = 0; i < len; i++) {
        /* DST_LAST_PEL draws the last pixel; a pixel is a span of one, which gfx3d clips. */
        if ((i < (len - 1)) || (mach64->dst_cntl & DST_LAST_PEL)) {
            mach64_3d_span_at(&p, 1, y, x, x, x + 1, &ctx->spans[count++]);
            if (count == MACH64_3D_ROWS)
                mach64_3d_span_flush(ctx, &st, dst.format, &count);
        }
        if (i == (len - 1))
            break;

        /* The HAL programs the Bresenham terms in accumulator form: INC on
           every major step, DEC as well when the minor axis moves. */
        if (y_major) {
            y += y_dir;
            mach64_3d_interp_step_y(&p);
        } else {
            x += x_dir;
            mach64_3d_interp_step_x(&p);
        }
        err += inc;
        if ((err > 0) || ((err == 0) && !zneg)) {
            err += dec;
            if (y_major) {
                x += x_dir;
                mach64_3d_interp_step_x(&p);
            } else {
                y += y_dir;
                mach64_3d_interp_step_y(&p);
            }
        }
    }

    mach64_3d_span_flush(ctx, &st, dst.format, &count);

    /* DST_X/Y end on the last pixel of the line, drawn or not: Windows
       chains connected lines from there. */
    mach64->dst_y_x = ((x & 0x1fff) << 16) | (y & 0x7fff);

    if (mach64->timing)
        mach64_3d_report_work(ctx, len, 0);
}

/* The registers only the 3D engine and the scaler have. */
static int
mach64_3d_register(uint32_t reg)
{
    return ((reg >= TRAIL_BRES_ERR) && (reg <= Z_CNTL)) || ((reg >= TEX_0_OFF) && (reg <= TEX_10_OFF)) ||
           ((reg >= SCALE_Y_PITCH) && (reg <= SCALE_VACC)) || (reg == SCALE_3D_CNTL) ||
           ((reg >= S_X_INC2) && (reg <= TEX_SIZE_PITCH)) || (reg == TEX_PALETTE) || ((reg >= RED_X_INC) && (reg <= ALPHA_START));
}

/* SCALE_Y_PITCH, SCALE_X_INC and SCALE_Y_INC are also at S_Y_INC, RED_X_INC
   and GREEN_X_INC: one register at two addresses. */
static uint32_t
mach64_3d_alias(uint32_t reg)
{
    switch (reg) {
        case SCALE_Y_PITCH:
            return S_Y_INC;
        case S_Y_INC:
            return SCALE_Y_PITCH;
        case SCALE_X_INC:
            return RED_X_INC;
        case RED_X_INC:
            return SCALE_X_INC;
        case SCALE_Y_INC:
            return GREEN_X_INC;
        case GREEN_X_INC:
            return SCALE_Y_INC;
        default:
            return 0;
    }
}

/*
 * The 3D registers, the setup engine's among them, are written through the
 * FIFO in turn with the 2D ones, and a draw runs on the engine thread with
 * the write that starts it. A read of one from the CPU waits for the FIFO
 * to run out.
 */
static void
mach64_3d_sync(mach64_3d_t *ctx)
{
    mach64_wait_fifo_idle(ctx->mach64);
}

/*
 * GUI_STAT. Its free entry count is of the 48-entry FIFO, and the Windows 95
 * HAL waits for room for more than 32 before its first draw. The scissor
 * bits compare DST_X/DST_Y with the scissors at all times; the HAL reads them
 * while it sets the 3D engine up.
 */
static uint32_t
mach64_3d_gui_stat(mach64_t *mach64)
{
    uint32_t used = mach64->fifo_write_idx - mach64->fifo_read_idx;
    uint32_t ret;
    int      busy;
    int      dst_x;
    int      dst_y;

    if (used && !mach64->blitter_busy)
        mach64_wake_fifo_thread(mach64);
    if (!mach64_timing_status(mach64, &used, &busy))
        busy = used || mach64->blitter_busy;

    if (!busy)
        mach64_vram_idle(mach64);

    ret = ((used >= mach64_fifo_depth(mach64)) ? 0 : (mach64_fifo_depth(mach64) - used)) << 16;
    if (busy || mach64->accel.busy)
        ret |= 0x01; /* GUI_ACTIVE */

    dst_x = mach64_3d_sign_extend(mach64->dst_y_x >> 16, 13);
    dst_y = mach64_3d_sign_extend(mach64->dst_y_x, 15);
    if (dst_x < mach64_3d_sign_extend(mach64->sc_left_right, SC_X_BITS))
        ret |= 0x10; /* DSTX_LT_SCISSOR_LEFT */
    if (dst_x > mach64_3d_sign_extend(mach64->sc_left_right >> 16, SC_X_BITS))
        ret |= 0x20; /* DSTX_GT_SCISSOR_RIGHT */
    if (dst_y < mach64_3d_sign_extend(mach64->sc_top_bottom, 15))
        ret |= 0x40; /* DSTY_LT_SCISSOR_TOP */
    if (dst_y > mach64_3d_sign_extend(mach64->sc_top_bottom >> 16, 15))
        ret |= 0x80; /* DSTY_GT_SCISSOR_BOTTOM */
    return ret;
}

static int mach64_3d_ragepro_register(uint32_t reg);

/*
 * Reads the GUI register at addr for the GT-B. Returns 0 to leave it to the
 * 2D engine; otherwise *val is the whole dword holding it.
 */
int
mach64_3d_read(mach64_t *mach64, uint32_t addr, uint32_t *val)
{
    mach64_3d_t *ctx  = mach64->gt3d;
    uint32_t     reg  = addr & 0x3fc;
    uint32_t     used = 0;
    int          busy = 0;

    switch (reg) {
        case GUI_STAT:
            *val = mach64_3d_gui_stat(mach64);
            return 1;
        case FIFO_STAT:
            /* On the 3D RAGE FIFO_STAT has a bit for each full
               entry past the first 16, "if there are 23 full entries, then
               bits 6:0 will be set" (RRG-G02700 4-101); the free entries are
               GUI_STAT's FIFO_CNT. Of the timed FIFO, as the 2D one empties
               at once. */
            if (!mach64_timing_status(mach64, &used, &busy))
                return 0;
            if (mach64->chip->fifo != MACH64_FIFO_48) {
                /* The IIC/Pro's 16 bits stand for their whole FIFO, a
                   sixteenth of it each, filling from bit 0 (the DRI
                   driver waits for "slots <= 0x8000 >> entries"). */
                uint32_t step = mach64_fifo_depth(mach64) / 16;

                used = (used + step - 1) / step;
                *val = (used >= 16) ? 0xffff : ((1u << used) - 1);
                return 1;
            }
            used = (used > 16) ? (used - 16) : 0;
            *val = (used >= 16) ? 0xffff : ((1u << used) - 1);
            return 1;
        case DST_BRES_LNTH:
            /* The 2D line length, unless the last command was a 3D one. */
            mach64_3d_sync(ctx);
            if (!(ctx->regs[DST_BRES_LNTH >> 2] & DRAW_TRAP))
                return 0;
            *val = ctx->regs[DST_BRES_LNTH >> 2];
            return 1;
        case LEAD_BRES_LNTH:
            mach64_3d_sync(ctx);
            *val = ctx->regs[DST_BRES_LNTH >> 2];
            return 1;
        default:
            if ((mach64->chip->engine3d == MACH64_3D_PRO) && (reg == RP_TEX_PALETTE_INDEX || reg == TEX_PALETTE)) {
                mach64_3d_sync(ctx);
                if (reg == RP_TEX_PALETTE_INDEX)
                    *val = ctx->texture_palette_index;
                else {
                    *val = mach64_3d_texture_palette_word(ctx, ctx->texture_palette_index * 2);
                    ctx->texture_palette_index = (ctx->texture_palette_index + 1) & RP_TEX_PALETTE_INDEX_MASK;
                }
                return 1;
            }
            if ((mach64->chip->engine3d == MACH64_3D_PRO) && mach64_3d_ragepro_register(reg)) {
                mach64_3d_sync(ctx);
                *val = ctx->regs[reg >> 2];
                return 1;
            }
            if (!mach64_3d_register(reg))
                return 0;
            mach64_3d_sync(ctx);
            *val = mach64_3d_visible_reg(reg, ctx->regs[reg >> 2]);
            return 1;
    }
}

/*
 * A write to DST_BRES_LNTH or its 3D address LEAD_BRES_LNTH. Byte and word
 * writes land in the 3D copy as they come, as a driver may write the low
 * length bits before DRAW_TRAP. Returns 0 for a 2D line, which goes on to
 * the 2D engine.
 */
static int
mach64_3d_write_length(mach64_3d_t *ctx, uint32_t addr, uint32_t val, uint32_t type)
{
    mach64_t *mach64   = ctx->mach64;
    uint32_t  cmd      = mach64_3d_merge_write(ctx->regs[DST_BRES_LNTH >> 2], addr, val, type);
    int       complete = mach64_3d_write_complete(addr, type);

    if (complete) {
        /* A line command loads TRAIL_X, LINE_DIS ones included; a trapezoid
           keeps it unless bit 31 is set (VT/RAGE RRG 4-46). */
        if (!(cmd & DRAW_TRAP) || (cmd & LINE_DIS)) {
            ctx->trail_x     = mach64_3d_sign_extend(cmd >> 16, 13);
            ctx->trail_valid = 1;
        }

        if (mach64_3d_is_line(ctx, cmd)) {
            ctx->regs[DST_BRES_LNTH >> 2] = cmd;
            mach64->dst_bres_lnth         = mach64_3d_merge_write(mach64->dst_bres_lnth, addr, val, type);
            mach64_3d_draw_line(ctx, cmd);
            return 1;
        }
    }

    ctx->regs[DST_BRES_LNTH >> 2] = cmd;
    if (!(cmd & DRAW_TRAP) && ((addr & ~3) != LEAD_BRES_LNTH))
        return 0;
    if ((cmd & DRAW_TRAP) && complete)
        mach64_3d_draw_trapezoid(ctx, cmd);
    return 1;
}

/*
 * Writes the GUI register at addr for the GT-B, as the FIFO takes it.
 * Returns 0 for a register of the 2D engine, which takes it then.
 */
int
mach64_3d_write(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    mach64_3d_t *ctx = mach64->gt3d;
    uint32_t     reg;
    uint32_t     alias;

    addr &= 0x3ff;
    reg = addr & ~3;

    /* The Rage Pro's own block 0 registers; its bus master's
       (vid_ati_mach64_ragepro.c) have been seen before the FIFO. */
    if (mach64->chip->engine3d == MACH64_3D_PRO) {
        if (reg == RP_TEX_PALETTE_INDEX) {
            ctx->texture_palette_index = mach64_3d_merge_write(ctx->texture_palette_index, addr, val, type) &
                                         RP_TEX_PALETTE_INDEX_MASK;
            return 1;
        }
        if (reg == TEX_PALETTE)
            return 1; /* Read-only on Rage Pro. */

        /* Native XL MCAM batches use the combined scaler aliases:
           E0 pitches, E2 source/reset, E3 destination, E4 draw dimensions.
           The E4 launch is present in ATIMCRAE's native command stream;
           it is not a Rage Pro specular/triangle command. */
        if (mach64->idct && reg == XL_SCALE_DST_HEIGHT_WIDTH) {
            ctx->regs[reg >> 2] = mach64_3d_merge_write(ctx->regs[reg >> 2], addr, val, type);
            if (mach64_3d_write_complete(addr, type)) {
                mach64->dst_height_width = ctx->regs[reg >> 2];
                if (((ctx->regs[SCALE_3D_CNTL >> 2] >> SCALE_3D_FCN_SHIFT) & 3) == FCN_SCALE)
                    mach64_scaler_submit(ctx);
            }
            return 1;
        }
        if (mach64_3d_ragepro_register(reg)) {
            ctx->regs[reg >> 2] = mach64_3d_merge_write(ctx->regs[reg >> 2], addr, val, type);
            /* J5.30's CI8 GDI bitmap expansion uses the Rage Pro alias
               to load a new source and restart both scaler accumulators.
               Leaving these at the preceding palette-cache upload makes
               ATI's display-property bitmaps sample the staging buffer. */
            if ((reg == RP_SCALE_OFF_ACC) && mach64_3d_write_complete(addr, type)) {
                ctx->regs[SCALE_Y_OFF >> 2] = ctx->regs[reg >> 2];
                ctx->regs[SCALE_HACC >> 2] = 0;
                ctx->regs[SCALE_VACC >> 2] = 0;
            }
            if (mach64->idct && mach64_3d_write_complete(addr, type)) {
                if (reg == RP_SCALE_PITCH_BOTH) {
                    ctx->regs[SCALE_Y_PITCH >> 2] = ctx->regs[reg >> 2] & 0x1fff;
                    ctx->regs[0x368 >> 2] = (ctx->regs[reg >> 2] >> 16) & 0x1fff;
                } else if (reg == RP_SCALE_DST_Y_X)
                    mach64->dst_y_x = ctx->regs[reg >> 2];
            }
            return 1;
        }
    }

    /* A scaled rectangle, started from the destination's size. */
    if (mach64_scaler_start(addr, val, type) && (((ctx->regs[SCALE_3D_CNTL >> 2] >> SCALE_3D_FCN_SHIFT) & 3) == FCN_SCALE)) {
        if (!(ctx->regs[SCALE_3D_CNTL >> 2] & SRC_3D_SEL) && (((mach64->dp_src >> 8) & 7) == SRC_3D)) {
            mach64_scaler_write_dst(mach64, addr, val, type);
            mach64_scaler_draw(ctx);
            return 1;
        }
    }

    switch (reg) {
        case DST_Y_X_ALIAS:
            /* A write-only DST_Y_X; the HAL sets trapezoids up through it. */
            mach64->dst_y_x = mach64_3d_merge_write(mach64->dst_y_x, addr, val, type);
            return 1;
        case DST_BRES_LNTH:
        case LEAD_BRES_LNTH:
            return mach64_3d_write_length(ctx, addr, val, type);
        case TEX_PALETTE:
            ctx->regs[reg >> 2] = mach64_3d_merge_write(ctx->regs[reg >> 2], addr, val, type);
            if (mach64_3d_write_complete(addr, type))
                mach64_3d_texture_palette_store(ctx->texture_palette, ctx->regs[reg >> 2]);
            return 1;
        default:
            break;
    }

    if (!mach64_3d_register(reg))
        return 0;

    /* The register keeps only its own field, after every partial write. */
    ctx->regs[reg >> 2] = mach64_3d_visible_reg(reg, mach64_3d_merge_write(ctx->regs[reg >> 2], addr, val, type));
    ctx->tex_hidden &= ~mach64_3d_tex_hidden_bit(reg);
    alias = mach64_3d_alias(reg);
    if (alias) {
        ctx->regs[alias >> 2] = ctx->regs[reg >> 2];
        ctx->tex_hidden &= ~mach64_3d_tex_hidden_bit(alias);
    }
    return 1;
}

/*
 * The 3D Rage Pro's setup engine.
 *
 * The Rage Pro takes a triangle as its three vertices and the reciprocal of
 * its doubled area, and works the edges and gradients out itself, where the
 * GT-B wants trapezoids set up by the driver. Its registers are in block 1
 * (MM index 190h-1CFh); ATI documents them in no manual we have, so the
 * formats are those the open drivers write (XFree86/X.Org's mach64 driver,
 * atimach64render.c and atiregs.h, and the DRI driver, mach64_tris.c):
 *
 *   VERTEX_n_X_Y      X in 31:16 and Y in 15:0, signed, quarter pixels
 *   VERTEX_n_Z        Z in 31:16 with 16 fraction bits below (the DRI
 *                     driver sends its 16.1 depth shifted left by 15)
 *   VERTEX_n_ARGB     8:8:8:8 shading, VERTEX_n_SPEC_ARGB the specular
 *                     color, its alpha the fog factor
 *   VERTEX_n_S/T/W    IEEE single floats: S and T normalized to the map,
 *                     W = 1/w; with TEX_ST_DIRECT (TEX_CNTL 19) S and T come
 *                     multiplied by W, else the engine multiplies them
 *   ONE_OVER_AREA     IEEE single, 1 / ((x1-x3)(y2-y3) - (y1-y3)(x2-x3)) in
 *                     pixels: the sign gives the winding
 *
 * A write of ONE_OVER_AREA (at any of its three addresses, unless SETUP_CNTL
 * has DONT_START_TRI or DONT_START_ANY) or of ONE_OVER_AREA_UC (always) draws
 * the triangle of the vertices as they are: the drivers draw a quad's second
 * half by rewriting vertex 1 only. MM 1ABh-1BFh hold the same registers again
 * grouped by kind (all S, all T ... all X_Y), for packed DMA writes.
 *
 * The pixels are sampled at their centres with the top-left rule, and every
 * value is interpolated in the plane its three vertices give it, the red,
 * green and blue channels truncated to 8 bits and alpha rounded; S/W, T/W and W in screen space, then divided, which is the chip's
 * perspective correction. (ATI's Windows 2000 driver, atidrab, adds half a
 * pixel to Direct3D's coordinates: alphabox, sampling at the centres of
 * those, matched Direct3D's software rasteriser pixel for pixel.) A pixel
 * then goes through the texture
 * (primary and, with TEX_CNTL TEXTURE_COMPOSITE, the composite one), the
 * texture lighting, specular addition, fog, the alpha test, Z, blending and
 * the dither of the GT-B's pipeline above.
 */

/* The attributes of a vertex as written. */
enum {
    RP_S,
    RP_T,
    RP_W,
    RP_SPEC,
    RP_Z,
    RP_ARGB,
    RP_XY
};

static float
mach64_rp_float(uint32_t raw)
{
    float f;

    memcpy(&f, &raw, sizeof(f));
    return f;
}

/* Is reg (a block 0 offset) one of the Rage Pro's own 3D registers? */
static int
mach64_3d_ragepro_register(uint32_t reg)
{
    switch (reg) {
        case RP_ALPHA_TST_CNTL:
        case RP_SECONDARY_STW_EXP ... RP_SECONDARY_T_START:
        case RP_STW_EXP:
        case RP_LOG_MAX_INC:
        case RP_W_X_INC:
        case RP_W_Y_INC:
        case RP_W_START:
        case 0x368: /* SECONDARY_SCALE_PITCH */
        case RP_TEX_CNTL:
        case RP_SECONDARY_TEX_OFF:
        case RP_SCALE_PITCH_BOTH ... (RP_SCALE_PITCH_BOTH + 0x0c): /* and SCALE_OFF_ACC, SCALE_DST_Y_X */
        case RP_COMPOSITE_SHADOW_ID:
        case RP_SPECULAR_FIRST ... RP_SPECULAR_LAST:
            return 1;
        default:
            return 0;
    }
}

/* A map of the Rage Pro's texture: its size from TEX_SIZE_PITCH (the
   primary's in 11:0, the composite's in 27:16), clamps per axis. */
typedef struct mach64_rp_map_t {
    mach64_3d_texture_t tex; /* its type, place, width and key, as both engines read texels */
    int                 w;   /* texels across: the pitch, 2^(3:0) */
    int                 h;
    int                 clamp_s;
    int                 clamp_t;
    int                 agp; /* TEX_SRC_AGP: in system memory, AGP_BASE + the offset */
    int                 vq;  /* TEX_VQ: the map is a map of codebook indices, one per 2x2 texels */
    const uint32_t     *tile_u; /* TEXTURE_TILING: where texel u, v of the map is, */
    const uint32_t     *tile_v; /* as tile_u[u] ^ tile_v[v]; NULL when it is linear */
} mach64_rp_map_t;

/*
 * Tiled textures (TEX_CNTL TEXTURE_TILING, and COMPOSITE_TEX_TILING for the
 * composite one). No document we have describes the layout; this is what
 * ATI's Windows 9x driver (macxw4 5.30) leaves in AGP memory, worked out
 * from 3DMark 99's textures: 4x4 texel tiles, their texels in rows, and
 * the tiles in Morton order, X first. As texel address bits, from the
 * lowest: x0 x1 y0 y1, then x2 y2 x3 y3 and on, a map's missing bits left
 * out, so a narrow map's remaining y bits (or a short one's x bits) come
 * last; and x5's bit holds x5 XOR y5, which turns every other 32-row band
 * of 32-texel blocks about (a bank swizzle). Checked on the font, the HUD
 * and the wall textures of 3DMark 99 against their source images.
 *
 * 32 bpp textures (3DMark 99 on a 32 bpp desktop) are tiled otherwise: the
 * texels wholly in Morton order, X first (x0 y0 x1 y1 and on), with y4
 * holding y4 XOR x5. That is the same byte address bit as the 16 bpp x5,
 * the swizzle being of memory, not of texels. Found by de-tiling 3DMark
 * 99's 64x64 to 256x256 maps every way and keeping the smoothest, then
 * telling it from its transpose by the HUD's lettering.
 *
 * 8 bpp uses x0 x1 y0 x2 y1 y2, then x3 y3 x4 y4 and so on,
 * with y5 XOR x6. This matches all 65536 bytes of Forsaken's 256x256
 * menu texture against its original bitmap. Each format's bank XOR
 * therefore lands on byte address bit 11.
 *
 * mach64_rp_tile[depth][l2w][l2h] holds, for 8/16/32 bpp and a 2^l2w x 2^l2h map, each u's
 * and each v's share of the texel index, to be XORed: 1024 entries for u,
 * then 1024 for v.
 */
static uint32_t *mach64_rp_tile[3][11][11];

/* The same for the triangle pipeline: the orders of the levels of a 2^l2w x 2^l2h map. */
static gfx3d_texel_order_t mach64_rp_order[3][11][11][GFX3D_MAX_LEVELS];

static void
mach64_rp_tile_init(void)
{
    if (mach64_rp_tile[0][0][0])
        return;
    for (int depth = 0; depth < 3; depth++)
        for (int l2w = 0; l2w <= 10; l2w++)
            for (int l2h = 0; l2h <= 10; l2h++) {
                uint32_t *t     = calloc(2048, sizeof(uint32_t));
                int       first = (depth == 2) ? 0 : ((depth == 0) ? 3 : 2);
                int       xbit[10];
                int       ybit[10];
                int       pos = 0;

                if (depth == 0) {
                    /* 0..9 name X bits, 10..19 name Y bits. */
                    static const int prefix[] = { 0, 1, 10, 2, 11, 12 };
                    for (unsigned i = 0; i < sizeof(prefix) / sizeof(prefix[0]); i++) {
                        int bit = prefix[i] % 10;
                        if (prefix[i] < 10) {
                            if (bit < l2w)
                                xbit[bit] = pos++;
                        } else if (bit < l2h)
                            ybit[bit] = pos++;
                    }
                } else {
                    for (int i = 0; i < first; i++)
                        if (i < l2w)
                            xbit[i] = pos++;
                    for (int i = 0; i < first; i++)
                        if (i < l2h)
                            ybit[i] = pos++;
                }
                for (int i = first; i < 10; i++) {
                    if (i < l2w)
                        xbit[i] = pos++;
                    if (i < l2h)
                        ybit[i] = pos++;
                }
                for (int c = 0; c < 1024; c++)
                    for (int i = 0; i < 10; i++) {
                        if ((i < l2w) && ((c >> i) & 1))
                            t[c] |= 1u << xbit[i];
                        if ((i < l2h) && ((c >> i) & 1))
                            t[1024 + c] |= 1u << ybit[i];
                    }
                /* The bank swizzle of byte address bit 11. */
                if ((depth == 0) && (l2w > 6) && (l2h > 5))
                    for (int c = 0; c < 1024; c++)
                        if ((c >> 6) & 1)
                            t[c] ^= 1u << ybit[5];
                if ((depth == 1) && (l2w > 5) && (l2h > 5))
                    for (int c = 0; c < 1024; c++)
                        if ((c >> 5) & 1)
                            t[1024 + c] ^= 1u << xbit[5];
                if ((depth == 2) && (l2w > 5) && (l2h > 4))
                    for (int c = 0; c < 1024; c++)
                        if ((c >> 5) & 1)
                            t[c] ^= 1u << ybit[4];
                mach64_rp_tile[depth][l2w][l2h] = t;
            }
    for (int depth = 0; depth < 3; depth++)
        for (int l2w = 0; l2w <= 10; l2w++)
            for (int l2h = 0; l2h <= 10; l2h++)
                for (int level = 0; level < GFX3D_MAX_LEVELS; level++) {
                    const uint32_t *t = mach64_rp_tile[depth][(l2w > level) ? (l2w - level) : 0][(l2h > level) ? (l2h - level) : 0];

                    mach64_rp_order[depth][l2w][l2h][level].u = t;
                    mach64_rp_order[depth][l2w][l2h][level].v = t + 1024;
                }
}

static void
mach64_rp_map_tiled(mach64_rp_map_t *map)
{
    int depth = (map->tex.bpp == 4) ? 2 : ((map->tex.bpp == 2) ? 1 : 0);
    const uint32_t *t;

    /* A VQ map's bytes are its index map, w/2 by h/2 of them. */
    if (map->vq)
        t = mach64_rp_tile[0][(map->w > 1) ? (log2i(map->w) - 1) : 0][(map->h > 1) ? (log2i(map->h) - 1) : 0];
    else
        t = mach64_rp_tile[depth][log2i(map->w)][log2i(map->h)];

    map->tile_u = t;
    map->tile_v = t + 1024;
}

typedef struct mach64_rp_texture_t {
    int             levels; /* maps[0] the largest */
    mach64_rp_map_t maps[11];
    int             bilinear_mag;
    int             blend_fcn; /* TEX_BLEND_FCN, or the composite's 2 or 0 */
    double          lod_bias;  /* log2 of the threshold stride (the composite) */
    int             bias16;    /* the LOD bias field, sixteenths of a level (the primary) */
    int             lod_used;  /* there are levels, or the filters differ */
} mach64_rp_texture_t;

static void
mach64_rp_map_level(mach64_3d_t *ctx, mach64_rp_map_t *map, int format, uint32_t base, int l2w, int l2h, int clamp_s, int clamp_t)
{
    mach64_t *mach64 = ctx->mach64;

    memset(map, 0, sizeof(*map));
    if (l2w < 0)
        l2w = 0;
    if (l2h < 0)
        l2h = 0;
    map->w                 = 1 << l2w;
    map->h                 = 1 << l2h;
    map->clamp_s           = clamp_s;
    map->clamp_t           = clamp_t;
    map->tex.format        = format;
    map->tex.dynamic_range = !!(ctx->regs[SCALE_3D_CNTL >> 2] & SCALE_PIX_EXPAND);
    map->tex.bpp           = mach64_3d_bytes_per_pixel(format);
    map->tex.width         = map->w;
    map->tex.width_mask    = map->w - 1;
    map->tex.height_mask   = map->h - 1;
    map->tex.base          = base;
    map->tex.key_fcn       = (((mach64->clr_cmp_cntl >> 24) & 3) == 2) ? (mach64->clr_cmp_cntl & 7) : 0;
    map->tex.key           = mach64->clr_cmp_clr & mach64->clr_cmp_mask;
    map->tex.key_mask      = mach64->clr_cmp_mask;
}

/*
 * VQ textures (TEX_CNTL TEX_VQ, Rage Pro only). The texture is a map of one
 * byte indices, one for each 2x2 block of texels, and a codebook of 256
 * blocks, each four 16-bit texels in the order upper left, upper right,
 * lower left, lower right (the SDK's C3D_CODEBOOKENTRY). The index map is (w/2) x (h/2) bytes at
 * TEX_n_OFF; a mip level takes an index map of its own, and the smallest
 * levels all point at the same last index map.
 *
 * Measured on a real Rage Pro with ATI3DCIF 4.11.2692 (doc/hardware/
 * ati-ragepro-vq.md):
 *
 * - The codebook goes into the 0x800 bytes of the texture cache palette
 *   image the way a CI8 palette does (a Y8 scaler pass). The driver stages it
 *   swizzled: for k below 128, offset 8k holds the upper words of block k
 *   and the lower words of block k + 128, and offset 0x400 + 8k holds the
 *   upper words of block k + 128 and the lower words of block k. The texel
 *   fetch undoes that: see mach64_rp_vq_word_offset.
 * - The codebook words are RGB565 when DP_PIX_WIDTH 31:28 is 2, which is what
 *   the driver writes.
 * - TEX_SIZE_PITCH gives the texture's size in texels, the index map is half
 *   that on each axis.
 *
 * Not measured: whether TEXTURE_TILING tiles the index map (RP_VQ_TILED_INDEX_MAP
 * assumes it does, as an 8 bpp map of w/2 by h/2), and the texel type for a
 * DP_PIX_WIDTH 31:28 of 3, 4 or 15, which no driver we have writes for VQ.
 */
#define RP_VQ_TILED_INDEX_MAP 1

/* The codebook texel type: DP_PIX_WIDTH 31:28 when it names a 16-bit type, else RGB565 (the driver writes 2). */
static int
mach64_rp_vq_texel_format(const mach64_t *mach64)
{
    int format = mach64_3d_src_format(mach64);

    return ((format == 3) || (format == 4) || (format == 15)) ? format : 4;
}

/*
 * Where in the palette image the word of codebook block i, row r (0 upper, 1
 * lower) and column c is. The two halves of the image hold blocks i and
 * i ^ 128 with their lower rows exchanged, so a lower row comes from the
 * other half.
 */
static inline unsigned
mach64_rp_vq_word_offset(unsigned i, unsigned r, unsigned c)
{
    return ((((i >> 7) & 1) ^ r) << 10) + ((i & 127) << 3) + (r << 2) + (c << 1);
}

/* The primary texture and its mip maps: level n is TEX_<size-n>_OFF. */
static int
mach64_rp_texture_init(mach64_3d_t *ctx, mach64_rp_texture_t *tx)
{
    mach64_t *mach64   = ctx->mach64;
    uint32_t  cntl     = ctx->regs[SCALE_3D_CNTL >> 2];
    uint32_t  tex_cntl = ctx->regs[RP_TEX_CNTL >> 2];
    uint32_t  tsp      = ctx->regs[TEX_SIZE_PITCH >> 2];
    int       format   = mach64_3d_src_format(mach64);
    int       l2w      = tsp & 15;
    int       size     = (tsp >> 4) & 15;
    int       l2h      = (tsp >> 8) & 15;
    int       lowest;
    int       bias     = (tex_cntl >> RP_LOD_BIAS_SHIFT) & 15;
    int       vq       = !!(tex_cntl & RP_TEX_VQ);

    if (vq)
        format = mach64_rp_vq_texel_format(mach64);
    if (!mach64_3d_bytes_per_pixel(format))
        return 0;
    if (l2w > 10)
        l2w = 10;
    if (l2h > 10)
        l2h = 10;
    if (size > 10)
        size = 10;
    if (size < l2w)
        size = l2w;
    if (size < l2h)
        size = l2h;
    /* The levels follow the size field, not the offsets: level k of a size-s
       map is read from TEX_(s-k)_OFF whatever those hold. Measured with
       pointers into poison memory, the last map's pointer repeated, and NULL
       (892 of the 904 triangles recorded per mode were analysed): the card's
       frames match this on every triangle. So a driver that repeats the last
       map's pointer gets that map again. That a level at 0 is fetched from
       address 0 is inferred from the black the card shows for NULL levels;
       no capture put distinguishable contents at address 0.
       TEX_SIZE_PITCH 15:12 can still raise the smallest map. */
    if (cntl & MIP_MAP_DISABLE)
        lowest = size;
    else {
        lowest = (tsp >> 12) & 15;
        if (lowest > size)
            lowest = size;
    }
    tx->levels = size - lowest + 1;
    for (int n = 0; n < tx->levels; n++) {
        uint32_t offset = ctx->regs[(TEX_0_OFF >> 2) + size - n];

        mach64_rp_map_level(ctx, &tx->maps[n], format, offset, l2w - n, l2h - n, !!(tex_cntl & RP_TEXTURE_CLAMP_S),
                            !!(tex_cntl & RP_TEXTURE_CLAMP_T));
        tx->maps[n].agp = !!(tex_cntl & RP_TEX_SRC_AGP);
        tx->maps[n].vq  = vq;
        if ((tex_cntl & RP_TEXTURE_TILING) && (!vq || RP_VQ_TILED_INDEX_MAP))
            mach64_rp_map_tiled(&tx->maps[n]);
    }
    tx->bilinear_mag = !!(cntl & BILINEAR_TEX_EN);
    tx->blend_fcn    = (cntl >> TEX_BLEND_FCN) & 3;
    tx->lod_bias     = 0.0;
    tx->bias16       = bias;
    tx->lod_used     = (tx->levels > 1) || (tx->bilinear_mag != (tx->blend_fcn >= 2));
    return 1;
}

/* The composite texture: one map at SECONDARY_TEX_OFFSET, its format in
   DP_PIX_WIDTH 7:4 (DP_COMPOSITE_PIX_WIDTH). */
static int
mach64_rp_composite_init(mach64_3d_t *ctx, mach64_rp_texture_t *tx)
{
    mach64_t *mach64   = ctx->mach64;
    uint32_t  tex_cntl = ctx->regs[RP_TEX_CNTL >> 2];
    uint32_t  tsp      = ctx->regs[TEX_SIZE_PITCH >> 2];
    int       format   = (mach64->dp_pix_width >> 4) & 15;
    int       l2w      = (tsp >> 16) & 15;
    int       size     = (tsp >> 20) & 15;
    int       l2h      = (tsp >> 24) & 15;
    int       lowest   = (tsp >> 12) & 15;
    uint32_t  base     = ctx->regs[RP_SECONDARY_TEX_OFF >> 2];

    if (!mach64_3d_bytes_per_pixel(format))
        return 0;
    if (l2w > 10 || l2h > 10)
        return 0;
    if (size > 10)
        size = 10;
    if (size < l2w)
        size = l2w;
    if (size < l2h)
        size = l2h;

    /* Its mip maps have no TEX_n_OFF of their own: they follow the largest
       one in memory, each straight after the one above, which is how ATI's
       Windows 9x driver lays out every mip-mapped texture (3DMark 99's
       texture filtering tunnel draws its checkerboard as the composite).
       The smallest is the one TEX_SIZE_PITCH 15:12 names, as for the
       primary texture; the driver fills nothing below it. */
    if (ctx->regs[SCALE_3D_CNTL >> 2] & MIP_MAP_DISABLE)
        lowest = size;
    else if (lowest > size)
        lowest = size;
    tx->levels = size - lowest + 1;
    for (int n = 0; n < tx->levels; n++) {
        mach64_rp_map_level(ctx, &tx->maps[n], format, base, l2w - n, l2h - n, !!(tex_cntl & RP_SEC_TEX_CLAMP_S),
                            !!(tex_cntl & RP_SEC_TEX_CLAMP_T));
        tx->maps[n].agp = !!(tex_cntl & RP_TEX_SRC_AGP); /* both textures are local or both AGP */
        if (tex_cntl & RP_COMPOSITE_TEX_TILING)
            mach64_rp_map_tiled(&tx->maps[n]);
        base += tx->maps[n].w * tx->maps[n].h * tx->maps[n].tex.bpp;
    }
    tx->bilinear_mag = !!(tex_cntl & RP_COMP_FILTER_BILIN);
    tx->blend_fcn    = (tex_cntl & RP_COMP_BLEND_BILINEAR) ? 2 : 0;
    tx->lod_bias     = 0.0;
    tx->bias16       = 0;
    tx->lod_used     = (tx->levels > 1) || (tx->bilinear_mag != (tx->blend_fcn >= 2));
    return 1;
}

/* The fraction bits of a map's 2x2 filter: measured on a Rage Pro for the
   formats it lists, 3 for a VQ map and 4 for the others; any other format
   (Y8, YUV 4:2:2, AYUV 8888) keeps the 8 bit fraction the filter had before. */
static inline int
mach64_rp_filter_bits(const mach64_rp_map_t *map)
{
    if (map->vq)
        return 3;
    switch (map->tex.format) {
        case 2:  /* CI8, CI4 */
        case 3:  /* ARGB 1555 */
        case 4:  /* RGB 565 */
        case 6:  /* ARGB 8888 */
        case 7:  /* RGB 332 */
        case 15: /* ARGB 4444 */
            return 4;
        default:
            return 8;
    }
}

/*
 * LOG_MAX_INC from the largest texel step across the triangle, texels of the
 * largest map per pixel: the exponent in 23:16 and in 15:12 a nibble of the
 * mantissa's top three bits j, 2 j + 1, or 0 for j = 0 (measured: the
 * register reads exactly that for steps of 1 + k/64 times a power of two).
 */
static int32_t
mach64_rp_log_max_inc(double step)
{
    int    e;
    double m;
    int    j;

    if (!(step > 0.0) || !isfinite(step))
        return -(128 << 16);
    m = frexp(step, &e);
    e--;
    j = (int) floor(8.0 * (2.0 * m - 1.0));
    if (j > 7)
        j = 7;
    if (e < -128)
        return -(128 << 16);
    if (e > 127)
        e = 127;
    return (int32_t) (e * 65536 + (j ? (2 * j + 1) : 0) * 4096);
}

/* A plane: value at the origin and its X and Y gradients. */
typedef struct mach64_rp_plane_t {
    double c, dx, dy;
} mach64_rp_plane_t;

/* RP_* plane indices */
enum {
    RPP_R,
    RPP_G,
    RPP_B,
    RPP_A,
    RPP_SR,
    RPP_SG,
    RPP_SB,
    RPP_FOG,
    RPP_Z,
    RPP_W,
    RPP_S,
    RPP_T,
    RPP_W2,
    RPP_S2,
    RPP_T2,
    RPP_COUNT
};

/* What a triangle draw shares. */
struct mach64_rp_tri_t {
    mach64_3d_dst_t     dst;
    uint32_t            cntl;
    uint32_t            tex_cntl;
    uint32_t            alpha_tst;
    uint32_t            z_base;
    int                 z_pitch;
    int                 z_on;
    int                 z_test;
    int                 z_write;
    int                 textured;
    int                 composite;
    int                 secondary_stw;
    int                 texture_light;
    int                 alpha_fog;
    rgba_t              fog;
    int                 shade_flat;
    mach64_rp_texture_t tex;
    mach64_rp_texture_t tex2;
    int32_t             texture_lmi; /* LOG_MAX_INC less texture LOD bias, in 16.16 */
};

/* The plane through the three values a0, a1, a2 at the vertices, from the
   triangle's 1/area as the driver gave it, X and Y in pixels. */
static void
mach64_rp_plane(mach64_rp_plane_t *p, const double *vx, const double *vy, double a0, double a1, double a2, double ooa)
{
    p->dx = ((a0 - a2) * (vy[1] - vy[2]) - (a1 - a2) * (vy[0] - vy[2])) * ooa;
    p->dy = ((a1 - a2) * (vx[0] - vx[2]) - (a0 - a2) * (vx[1] - vx[2])) * ooa;
    p->c  = a2 - p->dx * vx[2] - p->dy * vy[2];
}

/*
 * The triangle pipeline's state and vertices of a Rage Pro triangle. They
 * hold what the engine's registers say; gfx3d draws.
 */

/* The codebook of a VQ map: 256 blocks of 4 texels of its type, range corrected or not, as a triangle pipeline's
   codebook, decoded when the palette image has changed or is read as another type. */
static void
mach64_rp_gfx3d_codebook(mach64_3d_t *ctx, const mach64_3d_texture_t *map, gfx3d_texture_t *t)
{
    const uint32_t of = 0x100 | ((uint32_t) map->format << 1) | (map->dynamic_range != 0);

    if (ctx->codebook_of != of) {
        mach64_gfx3d_synchronize(ctx->mach64->gfx3d); /* triangles drawn have yet to read the one there is */
        for (unsigned i = 0; i < 256; i++)
            for (unsigned k = 0; k < 4; k++) {
                const uint16_t raw = mach64_3d_texture_palette_word(ctx, mach64_rp_vq_word_offset(i, k >> 1, k & 1));
                uint32_t       argb;

                switch (map->format) {
                    case 3:
                        argb = mach64_3d_argb1555(raw, map->dynamic_range);
                        break;
                    case 15:
                        argb = mach64_3d_argb4444(raw, map->dynamic_range);
                        break;
                    default:
                        argb = mach64_3d_argb565(raw, map->dynamic_range);
                        break;
                }
                ctx->codebook[i * 4 + k] = argb;
            }
        ctx->codebook_of = of;
        ctx->codebook_id++;
    }
    t->codebook    = ctx->codebook;
    t->codebook_id = ctx->codebook_id;
}

/* The bytes of a map: those of its indices when it is a VQ one, two a texel of 4:2:2. */
static uint32_t
mach64_rp_gfx3d_bytes(const mach64_rp_map_t *map)
{
    if (map->vq)
        return (uint32_t) (((map->w + 1) >> 1) * ((map->h + 1) >> 1));
    return (uint32_t) (map->w * map->h * ((map->tex.format == 11) ? 2 : map->tex.bpp));
}

/* A texture's maps as gfx3d's, from the largest. */
static void
mach64_rp_gfx3d_texture(mach64_3d_t *ctx, const mach64_rp_texture_t *tx, gfx3d_texture_t *t, int composite)
{
    const mach64_rp_map_t *largest = &tx->maps[0];
    uint32_t               size[GFX3D_MAX_LEVELS];
    int                    tiled = 0;

    gfx3d_texture_reset(t);
    mach64_3d_gfx3d_texels(ctx, &largest->tex, t);
    if (largest->vq)
        t->format = GFX3D_FMT_VQ8;
    t->log2_width  = log2i(largest->w);
    t->log2_height = log2i(largest->h);
    t->levels      = tx->levels;
    for (int level = 0; level < tx->levels; level++) {
        t->level_offset[level] = tx->maps[level].tex.base;
        size[level]            = mach64_rp_gfx3d_bytes(&tx->maps[level]);
        tiled |= tx->maps[level].tile_u != NULL;
    }
    if (tiled) { /* a VQ map's indices, half as many on an axis, are tiled as 8 bits a texel */
        const int depth = largest->vq ? 0 : ((largest->tex.bpp == 4) ? 2 : (largest->tex.bpp - 1));
        const int l2w   = (int) t->log2_width - largest->vq;
        const int l2h   = (int) t->log2_height - largest->vq;

        t->order = mach64_rp_order[depth][(l2w > 0) ? l2w : 0][(l2h > 0) ? l2h : 0];
    }
    if (largest->agp)
        mach64_gfx3d_agp(ctx->mach64->gfx3d, ctx->mach64->rp.agp_base, size, t);
    if (largest->vq)
        mach64_rp_gfx3d_codebook(ctx, &largest->tex, t);
    t->wrap_s      = largest->clamp_s ? GFX3D_WRAP_CLAMP : GFX3D_WRAP_REPEAT;
    t->wrap_t      = largest->clamp_t ? GFX3D_WRAP_CLAMP : GFX3D_WRAP_REPEAT;
    t->filter_rule = GFX3D_FILTER_RULE_CELLS;
    t->weight_bits = mach64_rp_filter_bits(largest);
    t->mag_filter  = tx->bilinear_mag ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    t->min_filter  = (tx->blend_fcn >= 2) ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST;
    if (tx->levels > 1)
        t->mip_filter = (tx->blend_fcn & 1) ? GFX3D_MIP_LINEAR : (composite ? GFX3D_MIP_FLOOR : GFX3D_MIP_NEAREST);
    t->lod_rule = composite ? GFX3D_LOD_FOOTPRINT_LINEAR : GFX3D_LOD_TRIANGLE_W;
    t->lod_bias = composite ? (float) -tx->lod_bias : ((float) -tx->bias16 / 16.0f);
    t->key_rule = GFX3D_KEY_RULE_NEARER_LEVEL;
}

/* The composite texture combined with the primary, as stage 0 with stage 1 its next output; *lit when it modulates. */
static void
mach64_rp_gfx3d_composite(const mach64_rp_tri_t *tri, gfx3d_combiner_t *c, int *lit)
{
    const uint32_t cntl = tri->tex_cntl;

    c->stage[1].rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
    c->stage[1].alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
    switch ((cntl >> RP_COMP_COMBINE_SHIFT) & 3) {
        case 0: /* blend by the factor, or by the composite's alpha */
            if (cntl & RP_COMP_ALPHA) {
                c->stage[0].rgb   = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_NEXT_STAGE, 1);
                c->stage[0].alpha = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_NEXT_STAGE, 1);
            } else {
                c->color1         = ((uint32_t) (((cntl >> RP_COMP_FACTOR_SHIFT) & 15) * 255 / 16)) << 24;
                c->stage[0].rgb   = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_COLOR1, 1);
                c->stage[0].alpha = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_SOURCE_COLOR1, 1);
            }
            break;
        case 1: /* modulate, as fitted to a real card's ramps (vid_ati_mach64_modulate_vectors.h) */
            c->stage[0].rgb            = mach64_3d_gfx3d_product(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_PRODUCT_SHIFT);
            c->stage[0].rgb.c.quantize = 1;
            c->stage[0].alpha          = mach64_3d_gfx3d_product(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_NEXT_STAGE, GFX3D_PRODUCT_TRUNCATE);
            *lit                       = 1;
            break;
        default: /* specular addition: the primary lit, plus the composite */
            c->stage[0].rgb   = mach64_3d_gfx3d_product(GFX3D_SOURCE_TEXEL, GFX3D_SOURCE_ITERATED, GFX3D_PRODUCT_TRUNCATE);
            c->stage[0].rgb.d = mach64_3d_gfx3d_operand(GFX3D_SOURCE_NEXT_STAGE, 0, 0);
            c->stage[0].alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
            break;
    }
}

/* The combiner of a triangle: the texel lit, or the shading; what of the composite it has; the fog's. */
static void
mach64_rp_gfx3d_combiner(const mach64_rp_tri_t *tri, gfx3d_state_t *st)
{
    gfx3d_combiner_t *c         = &st->combiner;
    const int         composite = tri->textured && tri->composite;
    const int         combine   = composite ? (int) ((tri->tex_cntl >> RP_COMP_COMBINE_SHIFT) & 3) : 0;
    const int         light     = tri->texture_light;
    const int         alpha_on  = (tri->cntl & TEX_MAP_AEN) != 0;
    int               lit       = 0;
    gfx3d_source_t    alpha;

    st->combine = 1;
    if (tri->textured) {
        c->stage[0].rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
        c->stage[0].alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXEL);
        if (composite)
            mach64_rp_gfx3d_composite(tri, c, &lit);
        alpha = mach64_3d_gfx3d_texture_alpha(tri->cntl, c);
        if ((combine < 2) && (light == 1)) {
            c->color.rgb   = mach64_3d_gfx3d_product(GFX3D_SOURCE_TEXTURE, GFX3D_SOURCE_ITERATED, lit ? GFX3D_PRODUCT_SHIFT : GFX3D_PRODUCT_TRUNCATE);
            c->color.alpha = alpha_on ? mach64_3d_gfx3d_product(alpha, GFX3D_SOURCE_ITERATED, GFX3D_PRODUCT_TRUNCATE)
                                      : mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        } else if ((combine < 2) && (light == 2)) {
            c->color.rgb   = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_ITERATED, GFX3D_SOURCE_TEXTURE, alpha, 1);
            c->color.alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        } else {
            c->color.rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_TEXTURE);
            c->color.alpha = mach64_3d_gfx3d_pass(alpha);
        }
        if (alpha_on && (tri->alpha_tst & RP_ALPHA_MOD_MSB) && !(tri->cntl & TEX_AMASK_AEN)) {
            /* the interpolated alpha less itself where the texture's top bit is clear, colour 0's of 0 where it is set */
            c->color.alpha   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
            c->color.alpha.b = mach64_3d_gfx3d_operand(GFX3D_SOURCE_SELECTED, 0, 0);
        }
    } else {
        c->color.rgb   = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
        c->color.alpha = mach64_3d_gfx3d_pass(GFX3D_SOURCE_ITERATED);
    }
    if (tri->alpha_fog == ALPHA_FOG_FOG) {
        st->fog       = 1;
        st->fog_color = ((uint32_t) tri->fog.r << 16) | ((uint32_t) tri->fog.g << 8) | (uint32_t) tri->fog.b;
        c->fog.rgb    = mach64_3d_gfx3d_lerp(GFX3D_SOURCE_FOG_COLOR, GFX3D_SOURCE_COLOR, GFX3D_SOURCE_FOG, 0);
        c->fog.alpha  = mach64_3d_gfx3d_pass(GFX3D_SOURCE_COLOR);
    }
}

/* The alpha test: of the source's alpha, or of the texture's, unmasked, which is FFh without TEX_MAP_AEN. */
static void
mach64_rp_gfx3d_alpha_test(const mach64_rp_tri_t *tri, gfx3d_state_t *st)
{
    static const uint8_t opposite[8] = { 7, 4, 5, 6, 1, 2, 3, 0 }; /* of a comparison, its code */
    const uint32_t       cmp         = (tri->alpha_tst >> RP_ALPHA_TEST_SHIFT) & 7;
    const uint32_t       ref         = (tri->alpha_tst >> RP_REF_ALPHA_SHIFT) & 0xff;
    const int            source      = (tri->alpha_tst & RP_ALPHA_TST_SRC_ALPHA) != 0;

    if (!source && tri->textured && tri->composite && (tri->cntl & TEX_MAP_AEN)) { /* of the two textures combined */
        st->combiner.key[1].source    = GFX3D_SOURCE_TEXTURE;
        st->combiner.key[1].test.func = mach64_3d_gfx3d_compare[opposite[cmp]];
        st->combiner.key[1].test.key  = ref << 24;
        st->combiner.key[1].test.mask = 0xff000000;
        return;
    }
    st->alpha_test = 1;
    st->alpha_func = mach64_3d_gfx3d_compare[cmp];
    st->alpha_ref  = (uint8_t) ref;
    if (source)
        st->alpha_test_input = GFX3D_ALPHA_FRAGMENT;
    else if (tri->textured && (tri->cntl & TEX_MAP_AEN))
        st->alpha_test_input = GFX3D_ALPHA_TEXEL;
    else
        st->alpha_func = mach64_3d_z_test(0xff, (uint16_t) ref, (int) cmp) ? GFX3D_CMP_ALWAYS : GFX3D_CMP_NEVER;
}

/* The blend, the alpha written and the alpha test. */
static void
mach64_rp_gfx3d_pixels(const mach64_rp_tri_t *tri, gfx3d_state_t *st)
{
    const int      src = (tri->cntl >> ALPHA_BLEND_SRC) & 7;
    const int      dst = (tri->cntl >> ALPHA_BLEND_DST) & 7;
    const int      sat = (tri->cntl & RP_ALPHA_BLEND_SAT) != 0;

    if (tri->alpha_fog == ALPHA_FOG_BLEND) {
        st->blend     = 1;
        st->blend_src = (gfx3d_blend_t) mach64_3d_gfx3d_factor(src, 1, sat);
        st->blend_dst = (gfx3d_blend_t) mach64_3d_gfx3d_factor(dst, 0, sat);
        st->blend_op  = GFX3D_BLEND_OP_ADD;
        if (!sat && (src == 4) && ((dst == 5) || (dst == 1)))
            st->blend_product = GFX3D_PRODUCT_SHIFT;
        else
            st->blend_arithmetic = GFX3D_BLEND_SUM_ONCE;
        st->dest_alpha = GFX3D_DEST_ALPHA_SRC; /* the blend leaves the alpha going into it */
    }
    switch ((tri->alpha_tst >> RP_ALPHA_DST_SHIFT) & 7) {
        case 0:
            st->dest_alpha = GFX3D_DEST_ALPHA_ZERO;
            break;
        case 1:
            st->dest_alpha = GFX3D_DEST_ALPHA_ONE;
            break;
        case 5:
            st->dest_alpha = GFX3D_DEST_ALPHA_INV_SRC;
            break;
        case 6:
            st->dest_alpha = GFX3D_DEST_ALPHA_DST;
            break;
        case 7:
            st->dest_alpha = GFX3D_DEST_ALPHA_INV_DST;
            break;
        default:
            st->dest_alpha = GFX3D_DEST_ALPHA_SRC;
            break;
    }
    if (tri->alpha_tst & RP_ALPHA_TEST_EN)
        mach64_rp_gfx3d_alpha_test(tri, st);
}

/* Reducing the colour to the destination: the Rage Pro's dither of 15 and 16 bits, a stand-in for the types that were
   not measured, rounding, or nothing, as of a pseudo-colour destination. X error diffusion is not modelled. */
static void
mach64_rp_gfx3d_reduce(const mach64_rp_tri_t *tri, gfx3d_state_t *st)
{
    if (tri->dst.format == 2)
        return;
    if ((tri->cntl & (DITHER_EN | SCALE_DITHER)) != (DITHER_EN | SCALE_DITHER)) {
        st->round = (tri->cntl & ROUND_EN) != 0;
        return;
    }
    if ((tri->dst.format == 3) || (tri->dst.format == 4)) {
        st->dither        = GFX3D_DITHER_FULL_RANGE_GREEN;
        st->dither_matrix = GFX3D_DITHER_4X8;
        return;
    }
    st->dither = GFX3D_DITHER_TRUNCATED;
    if ((tri->dst.format == 7) && (tri->cntl & RED_DITHER_MAX))
        st->dither_red_max = 6;
}

/* The state of a triangle. */
static void
mach64_rp_gfx3d_state(mach64_3d_t *ctx, const mach64_rp_tri_t *tri, gfx3d_state_t *st)
{
    mach64_t *mach64 = ctx->mach64;

    mach64_gfx3d_begin(mach64->gfx3d);
    gfx3d_state_reset(st);
    mach64_3d_gfx3d_destination(mach64, &tri->dst, st);
    if (tri->z_on && ((tri->z_test != 7) || tri->z_write)) {
        st->depth_test          = 1;
        st->depth_write         = tri->z_write;
        st->depth_func          = mach64_3d_gfx3d_compare[tri->z_test];
        st->depth_bits          = 16;
        st->depth_buffer.offset = tri->z_base;
        st->depth_buffer.pitch  = (uint32_t) tri->z_pitch * 2;
    }
    st->gouraud = !tri->shade_flat;
    if (tri->textured) {
        st->textures    = tri->composite ? 2 : 1;
        st->perspective = 1;
        mach64_rp_gfx3d_texture(ctx, &tri->tex, &st->texture[0], 0);
        if (tri->composite)
            mach64_rp_gfx3d_texture(ctx, &tri->tex2, &st->texture[1], 1);
    }
    mach64_rp_gfx3d_combiner(tri, st);
    st->specular = (tri->alpha_tst & RP_SPECULAR_LIGHT_EN) != 0;
    mach64_rp_gfx3d_pixels(tri, st);
    mach64_rp_gfx3d_reduce(tri, st);
}

/* The triangle's vertices, as gfx3d takes them: alpha, specular and fog half a step up, as the chip rounds them where
   it truncates the colours; the triangle's level of detail in each. */
static void
mach64_rp_gfx3d_vertices(const mach64_rp_tri_t *tri, const double *vx, const double *vy, double a[RPP_COUNT][3], int32_t lmi,
                         gfx3d_vertex_t v[3])
{
    for (int i = 0; i < 3; i++) {
        memset(&v[i], 0, sizeof(v[i]));
        v[i].x        = (float) vx[i];
        v[i].y        = (float) vy[i];
        v[i].attr.r   = (float) a[RPP_R][i];
        v[i].attr.g   = (float) a[RPP_G][i];
        v[i].attr.b   = (float) a[RPP_B][i];
        v[i].attr.a   = (float) a[RPP_A][i] + 0.5f;
        v[i].attr.sr  = (float) a[RPP_SR][i] + 0.5f;
        v[i].attr.sg  = (float) a[RPP_SG][i] + 0.5f;
        v[i].attr.sb  = (float) a[RPP_SB][i] + 0.5f;
        v[i].attr.fog = ((float) a[RPP_FOG][i] + 0.5f) / 255.0f;
        v[i].attr.z   = (float) (a[RPP_Z][i] / 65535.0);
        if (!tri->textured)
            continue;
        v[i].lod[0]        = (float) (lmi / 65536.0);
        v[i].attr.tex[0].w = (float) a[RPP_W][i];
        v[i].attr.tex[0].s = (float) ((a[RPP_W][i] != 0.0) ? (a[RPP_S][i] / a[RPP_W][i]) : 0.0);
        v[i].attr.tex[0].t = (float) ((a[RPP_W][i] != 0.0) ? (a[RPP_T][i] / a[RPP_W][i]) : 0.0);
        v[i].attr.tex[1]   = v[i].attr.tex[0];
        if (tri->secondary_stw) {
            v[i].attr.tex[1].w = (float) a[RPP_W2][i];
            v[i].attr.tex[1].s = (float) ((a[RPP_W2][i] != 0.0) ? (a[RPP_S2][i] / a[RPP_W2][i]) : 0.0);
            v[i].attr.tex[1].t = (float) ((a[RPP_W2][i] != 0.0) ? (a[RPP_T2][i] / a[RPP_W2][i]) : 0.0);
        }
    }
}

/* The triangle of the three vertices, ONE_OVER_AREA = ooa. */
static void
mach64_3d_ragepro_triangle(mach64_3d_t *ctx, uint32_t ooa_raw)
{
    mach64_t       *mach64 = ctx->mach64;
    double          ooa    = mach64_rp_float(ooa_raw);
    mach64_rp_tri_t tri;
    int64_t         qx[3];
    int64_t         qy[3];
    double          vx[3];
    double          vy[3];
    int64_t         cross;
    int             fcn;
    int             flat;
    uint32_t        pixels = 0;
    uint32_t        rows   = 0;
    uint32_t        z_cntl;
    double          a[RPP_COUNT][3];

    fcn = (ctx->regs[SCALE_3D_CNTL >> 2] >> SCALE_3D_FCN_SHIFT) & 3;
    if (!fcn || !isfinite(ooa) || (ooa == 0.0))
        return;
    if (!mach64_3d_bytes_per_pixel(mach64_3d_dst_format(mach64)) || !mach64_3d_dst_init(mach64, &tri.dst))
        return;

    for (int i = 0; i < 3; i++) {
        uint32_t xy = ctx->vtx[i][RP_XY];

        qx[i] = (int16_t) (xy >> 16);
        qy[i] = (int16_t) (xy & 0xffff);
        vx[i] = qx[i] / 4.0;
        vy[i] = qy[i] / 4.0;
    }
    cross = (qx[0] - qx[2]) * (qy[1] - qy[2]) - (qy[0] - qy[2]) * (qx[1] - qx[2]);
    if (!cross)
        return;
    /* ooa is 1/area in pixels; with the winding it has the sign of cross. */
    if ((cross > 0) != (ooa > 0.0))
        mach64_log("Rage Pro setup: ONE_OVER_AREA %g against a doubled area of %g\n", ooa, cross / 16.0);

    tri.cntl      = ctx->regs[SCALE_3D_CNTL >> 2];
    tri.tex_cntl  = ctx->regs[RP_TEX_CNTL >> 2];
    tri.alpha_tst = ctx->regs[RP_ALPHA_TST_CNTL >> 2];
    z_cntl        = ctx->regs[Z_CNTL >> 2];
    tri.z_base    = (ctx->regs[Z_OFF_PITCH >> 2] & 0xfffff) << 3;
    tri.z_pitch   = ((ctx->regs[Z_OFF_PITCH >> 2] >> 22) & 0x3ff) << 3;
    tri.z_on      = (z_cntl & Z_EN) && tri.z_pitch;
    tri.z_test    = (z_cntl >> Z_TEST_SHIFT) & 7;
    tri.z_write   = tri.z_on && (z_cntl & Z_MASK);
    tri.textured  = (fcn == FCN_TEXTURE);
    tri.alpha_fog = (tri.cntl >> ALPHA_FOG_SHIFT) & 3;
    tri.fog.r     = (mach64->dp_frgd_clr >> 16) & 0xff;
    tri.fog.g     = (mach64->dp_frgd_clr >> 8) & 0xff;
    tri.fog.b     = mach64->dp_frgd_clr & 0xff;
    tri.fog.a         = 255;
    tri.texture_light = (tri.cntl >> TEX_LIGHT_FCN) & 3;
    tri.composite = 0;
    if (tri.textured) {
        if (!mach64_rp_texture_init(ctx, &tri.tex))
            return;
        tri.composite = (tri.tex_cntl & RP_TEXTURE_COMPOSITE) && mach64_rp_composite_init(ctx, &tri.tex2);
    }

    /* The vertices' values; FLAT_SHADE_VERTEX_n gives every vertex the
       colors of vertex n. */
    flat = (ctx->setup_cntl >> RP_FLAT_SHADE_SHIFT) & 3;
    tri.shade_flat = flat || ((ctx->vtx[0][RP_ARGB] == ctx->vtx[1][RP_ARGB]) &&
                             (ctx->vtx[0][RP_ARGB] == ctx->vtx[2][RP_ARGB]));
    tri.secondary_stw = tri.composite && (tri.tex_cntl & RP_SECONDARY_STW);
    for (int i = 0; i < 3; i++) {
        int      ci   = flat ? (flat - 1) : i;
        uint32_t argb = ctx->vtx[ci][RP_ARGB];
        uint32_t spec = ctx->vtx[ci][RP_SPEC];
        double   w, s, t;
        a[RPP_A][i]   = (argb >> 24) & 0xff;
        a[RPP_R][i]   = (argb >> 16) & 0xff;
        a[RPP_G][i]   = (argb >> 8) & 0xff;
        a[RPP_B][i]   = argb & 0xff;
        a[RPP_FOG][i] = (spec >> 24) & 0xff;
        a[RPP_SR][i]  = (spec >> 16) & 0xff;
        a[RPP_SG][i]  = (spec >> 8) & 0xff;
        a[RPP_SB][i]  = spec & 0xff;
        a[RPP_Z][i]   = ctx->vtx[i][RP_Z] / 65536.0;
        if (!tri.textured)
            continue;
        w = mach64_rp_float(ctx->vtx[i][RP_W]);
        s = mach64_rp_float(ctx->vtx[i][RP_S]);
        t = mach64_rp_float(ctx->vtx[i][RP_T]);
        if (!isfinite(w))
            w = 1.0;
        if (!isfinite(s))
            s = 0.0;
        if (!isfinite(t))
            t = 0.0;
        a[RPP_W][i]   = w;
        a[RPP_S][i]   = (tri.tex_cntl & RP_TEX_ST_DIRECT) ? s : (s * w);
        a[RPP_T][i]   = (tri.tex_cntl & RP_TEX_ST_DIRECT) ? t : (t * w);
        /* The composite texture's own S, T and W with SECONDARY_STW, else
           the primary's. */
        if (tri.secondary_stw) {
            double w2 = mach64_rp_float(ctx->vtx_sec[i][2]);
            double s2 = mach64_rp_float(ctx->vtx_sec[i][0]);
            double t2 = mach64_rp_float(ctx->vtx_sec[i][1]);
            if (!isfinite(w2))
                w2 = 1.0;
            if (!isfinite(s2))
                s2 = 0.0;
            if (!isfinite(t2))
                t2 = 0.0;
            a[RPP_W2][i] = w2;
            a[RPP_S2][i] = (tri.tex_cntl & RP_TEX_ST_DIRECT) ? s2 : (s2 * w2);
            a[RPP_T2][i] = (tri.tex_cntl & RP_TEX_ST_DIRECT) ? t2 : (t2 * w2);
        }
    }
    /* LOG_MAX_INC: the steepest of the four gradients of the texture
       coordinates U = S / W and V = T / W across the screen, in texels of the
       largest map, times the largest W of the vertices. */
    if (tri.textured) {
        mach64_rp_plane_t pu;
        mach64_rp_plane_t pv;
        double            wmax = 0.0;
        double            step;
        double            rcp = ooa;

        for (int i = 0; i < 3; i++) {
            double w = a[RPP_W][i];

            wmax = (w > wmax) ? w : wmax;
        }
        if (wmax <= 0.0)
            wmax = 1.0;
        {
            double u[3];
            double v[3];

            for (int i = 0; i < 3; i++) {
                u[i] = (a[RPP_W][i] != 0.0) ? (a[RPP_S][i] / a[RPP_W][i]) : 0.0;
                v[i] = (a[RPP_W][i] != 0.0) ? (a[RPP_T][i] / a[RPP_W][i]) : 0.0;
            }
            /* Inferred approximation: the card's gradients seem to come from a
               reciprocal a little below the true one. A triangle whose step is
               exactly a power of two reads just under it, which moves
               LOG_MAX_INC down a nibble (0x2f000 for a step of 8), and the
               driver's own 1/area is rounded either way, so the one above is
               taken a step down. The mechanism and the precision of the card's
               reciprocal are not identified (any precision from 5 to 24
               mantissa bits fits the readings), and two power-of-two vectors
               are still not reproduced (known divergences in the tests). */
            if (fabs(rcp * (cross / 16.0)) > 1.0)
                rcp = (double) nextafterf((float) rcp, 0.0f);
            mach64_rp_plane(&pu, vx, vy, u[0], u[1], u[2], rcp);
            mach64_rp_plane(&pv, vx, vy, v[0], v[1], v[2], rcp);
        }
        step = fmax(fmax(fabs(pu.dx), fabs(pu.dy)) * tri.tex.maps[0].w, fmax(fabs(pv.dx), fabs(pv.dy)) * tri.tex.maps[0].h) * wmax;
        int32_t lmi = mach64_rp_log_max_inc(step);

        tri.texture_lmi = lmi - 4096 * tri.tex.bias16;
        ctx->regs[RP_LOG_MAX_INC >> 2] = ((uint32_t) (lmi >> 16) & 0xff) << 16 | (((uint32_t) lmi >> 12) & 15) << 12;
    }

    {
        gfx3d_state_t  st;
        gfx3d_vertex_t v[3];
        const int32_t  lmi = tri.textured ? tri.texture_lmi + 4096 * tri.tex.bias16 : 0;

        mach64_rp_gfx3d_state(ctx, &tri, &st);
        mach64_rp_gfx3d_vertices(&tri, vx, vy, a, lmi, v);
        pixels = mach64_gfx3d_triangle(mach64->gfx3d, &st, v, &rows);
    }
    if (mach64->rp.trace > 0) {
        mach64->rp.trace--;
        pclog("Rage Pro tri: %08X %08X %08X ooa %g cross %g: %u pixels\n", ctx->vtx[0][RP_XY], ctx->vtx[1][RP_XY], ctx->vtx[2][RP_XY], ooa,
              cross / 16.0, pixels);
    }
    mach64->rp.triangles++;
    mach64->rp.pixels += pixels;
    mach64->rp.last_dst   = tri.dst.base;
    mach64->rp.last_pitch = tri.dst.pitch * tri.dst.bpp;
    if (pixels)
        mach64_3d_report_work(ctx, pixels, rows);
}

/*
 * A write to the setup engine's block 1 registers, reg the dword index in
 * the block: 90h-A7h the vertices by vertex, A8h-AAh vertex 3's secondary
 * S/T/W, ABh-BFh the same by kind, C0h ONE_OVER_AREA_UC, C1h SETUP_CNTL,
 * CAh-CFh vertices 1 and 2's secondary S/T/W.
 */
int
mach64_3d_setup_write(mach64_t *mach64, int reg, uint32_t val)
{
    mach64_3d_t *ctx = mach64->gt3d;
    int          v;
    int          k;

    if (!ctx)
        return 0;

    if ((reg >= 0x90) && (reg <= 0xa7)) {
        v = (reg - 0x90) >> 3;
        k = (reg - 0x90) & 7;
        if (k == 7) {
            ctx->one_over_area = val;
            if (!(ctx->setup_cntl & (RP_DONT_START_TRI | RP_DONT_START_ANY))) {
                mach64_3d_ragepro_triangle(ctx, val);
            }
        } else
            ctx->vtx[v][k] = val;
        return 1;
    }
    if ((reg >= 0xa8) && (reg <= 0xaa)) {
        ctx->vtx_sec[2][reg - 0xa8] = val;
        return 1;
    }
    if ((reg >= 0xab) && (reg <= 0xbf)) {
        k = reg - 0xab;
        if (k < 9)
            ctx->vtx[k / 3][RP_S + (k % 3)] = val;
        else
            ctx->vtx[(k - 9) % 3][RP_SPEC + (k - 9) / 3] = val;
        return 1;
    }
    if (reg == 0xc0) {
        /* ONE_OVER_AREA_UC starts the triangle whatever SETUP_CNTL says:
           ATI3DCIF sets DONT_START_ANY (44h) and draws every triangle
           with it. */
        ctx->one_over_area = val;
        mach64_3d_ragepro_triangle(ctx, val);
        return 1;
    }
    if (reg == 0xc1) {
        ctx->setup_cntl = val;
        return 1;
    }
    if ((reg >= 0xca) && (reg <= 0xcf)) {
        ctx->vtx_sec[(reg - 0xca) / 3][(reg - 0xca) % 3] = val;
        return 1;
    }
    return 0;
}

int
mach64_3d_setup_read(mach64_t *mach64, int reg, uint32_t *val)
{
    mach64_3d_t *ctx = mach64->gt3d;
    int          k;

    if (!ctx)
        return 0;

    if ((reg >= 0x90) && (reg <= 0xa7)) {
        k    = (reg - 0x90) & 7;
        *val = (k == 7) ? ctx->one_over_area : ctx->vtx[(reg - 0x90) >> 3][k];
        return 1;
    }
    if ((reg >= 0xa8) && (reg <= 0xaa)) {
        *val = ctx->vtx_sec[2][reg - 0xa8];
        return 1;
    }
    if ((reg >= 0xab) && (reg <= 0xbf)) {
        k    = reg - 0xab;
        *val = (k < 9) ? ctx->vtx[k / 3][RP_S + (k % 3)] : ctx->vtx[(k - 9) % 3][RP_SPEC + (k - 9) / 3];
        return 1;
    }
    if (reg == 0xc0) {
        *val = ctx->one_over_area;
        return 1;
    }
    if (reg == 0xc1) {
        *val = ctx->setup_cntl;
        return 1;
    }
    if ((reg >= 0xca) && (reg <= 0xcf)) {
        *val = ctx->vtx_sec[(reg - 0xca) / 3][(reg - 0xca) % 3];
        return 1;
    }
    return 0;
}

void
mach64_3d_ragepro_dump(mach64_t *mach64)
{
    mach64_3d_t *ctx = mach64->gt3d;

    if (!ctx)
        return;
    pclog("Rage Pro 3D: SCALE_3D_CNTL %08X TEX_CNTL %08X ALPHA_TST_CNTL %08X Z_CNTL %08X SETUP_CNTL %08X\n",
          ctx->regs[SCALE_3D_CNTL >> 2], ctx->regs[RP_TEX_CNTL >> 2], ctx->regs[RP_ALPHA_TST_CNTL >> 2], ctx->regs[Z_CNTL >> 2],
          ctx->setup_cntl);
    pclog("Rage Pro 3D: TEX_SIZE_PITCH %08X TEX_0_OFF.. %08X %08X %08X SECONDARY_TEX_OFF %08X Z_OFF_PITCH %08X DP_PIX_WIDTH %08X\n",
          ctx->regs[TEX_SIZE_PITCH >> 2], ctx->regs[TEX_0_OFF >> 2], ctx->regs[(TEX_0_OFF + 4) >> 2], ctx->regs[(TEX_0_OFF + 8) >> 2],
          ctx->regs[RP_SECONDARY_TEX_OFF >> 2], ctx->regs[Z_OFF_PITCH >> 2], mach64->dp_pix_width);
    for (int i = 0; i < 3; i++)
        pclog("Rage Pro 3D: vertex %d: S %08X T %08X W %08X SPEC %08X Z %08X ARGB %08X X_Y %08X\n", i + 1, ctx->vtx[i][RP_S],
              ctx->vtx[i][RP_T], ctx->vtx[i][RP_W], ctx->vtx[i][RP_SPEC], ctx->vtx[i][RP_Z], ctx->vtx[i][RP_ARGB], ctx->vtx[i][RP_XY]);
    pclog("Rage Pro 3D: ONE_OVER_AREA %08X, %llu triangles, %llu pixels; last to %06X pitch %d; CRTC_OFF_PITCH %08X DST_OFF_PITCH %08X "
          "SC %08X %08X DST_CNTL %08X\n",
          ctx->one_over_area, (unsigned long long) mach64->rp.triangles, (unsigned long long) mach64->rp.pixels, mach64->rp.last_dst,
          mach64->rp.last_pitch, mach64->crtc_off_pitch, mach64->dst_off_pitch, mach64->sc_left_right, mach64->sc_top_bottom,
          mach64->dst_cntl);
}

mach64_3d_t *
mach64_3d_init(mach64_t *mach64)
{
    mach64_3d_t *ctx = calloc(1, sizeof(mach64_3d_t));

    mach64_3d_expand_table_init();
    mach64_rp_tile_init();
    ctx->mach64 = mach64;
    mach64_scaler_init(ctx);
    return ctx;
}

void
mach64_3d_close(mach64_3d_t *ctx)
{
    if (ctx)
        mach64_scaler_close(ctx);
    free(ctx);
}
