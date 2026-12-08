/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the texture stages the arm64 span compiler
 *          samples in the span.
 *
 *          A stage is sampled in the span as gfx3d_sample_stage samples
 *          it, as the x86-64 compiler samples it: a fixed level of detail
 *          planned at compile time, any other derived per pixel as
 *          texture_lod and gfx3d_footprint_lod do and planned as
 *          gfx3d_texture_plan plans; then the coordinates divided by w,
 *          floored, wrapped, and the texels read, decoded, keyed,
 *          filtered and masked by the texel alpha mask. A level is
 *          sampled through its entry in a table of the stage's levels
 *          placed before the span's code, in tiles or in rows
 *          (gfx3d_jit_level_tiles).
 *
 *          A coordinate floors as texel_floor does with fmax and fmin to
 *          the bounds of a texel coordinate, which keep NaN, and fcvtms,
 *          which gives NaN 0. A lerp and a weighing of up to 7 fraction
 *          bits are exact in halfword and word lanes.
 *
 *          Based on the ATI Rage 128's arm64 inline texture stage
 *          (src/include/86box/vid_ati_rage128_codegen_arm64_tex.h),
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
#include "software/jit/gfx3d_jit_arm64.h"

_Static_assert(GFX3D_JIT_TEXTURES == 2, "TEXMEM and PALETTE hold two stages");
_Static_assert(offsetof(gfx3d_attr_t, tex[0]) == 36, "stage 0's coordinates are lanes 1-3 of the third vector");
_Static_assert(offsetof(gfx3d_attr_t, tex[1]) == 48, "stage 1's coordinates are lanes 0-2 of the fourth vector");

/* An entry of a stage's level table: the level that holds the texels of a level of detail's level. */
enum {
    ENTRY_SCALE_S   = 0,  /* float: texels across it */
    ENTRY_SCALE_T   = 4,  /* float: texels down it */
    ENTRY_WRAP_S    = 8,  /* texels wrapping keeps to across */
    ENTRY_WRAP_T    = 12, /* and down */
    ENTRY_PITCH     = 16, /* texels its rows lie apart */
    ENTRY_OFFSET    = 20, /* bytes of its first texel */
    ENTRY_TILE_ROWS = 24, /* rows of a band of its tiles, less one */
    ENTRY_TILE_STEP = 28, /* bytes a tile lies from the one before it across the band */
    ENTRY_SIZE      = 32
};

#define FMOV_HALF 0x60 /* 0.5 as fmov's immediate */
#define FMOV_ONE  0x70 /* 1.0 */

static void
emit_float(a64_t *a, float f)
{
    uint32_t bits;

    memcpy(&bits, &f, 4);
    a64_word(a, bits);
}

/* s vd = the float f. Uses w5. */
static void
emit_load_float(a64_t *a, int vd, float f)
{
    uint32_t bits;

    memcpy(&bits, &f, 4);
    a64_mov_imm(a, 5, bits);
    a64_fmov_from_w(a, vd, 5);
}

/* The tables of the stages sampled in the span, emitted where the assembler is: each one's level table, and the
   decode table of one that needs it. */
void
a64jit_stage_tables(a64_t *a, const gfx3d_state_t *st, a64jit_stage_tables_t tables[GFX3D_JIT_TEXTURES])
{
    gfx3d_jit_layout_t layout;

    for (unsigned int i = 0; i < GFX3D_JIT_TEXTURES; i++) {
        const gfx3d_texture_t *tex = &st->texture[i];

        tables[i].decode = 0;
        tables[i].levels = 0;
        if ((i >= st->textures) || !gfx3d_jit_stage_inline(st, i))
            continue;
        if (gfx3d_jit_decode_of(tex, &layout) == GFX3D_JIT_DECODE_TABLE) {
            tables[i].decode = (uint64_t) (uintptr_t) (a->code + a->pos);
            for (uint32_t raw = 0; raw < 256; raw++)
                a64_word(a, gfx3d_decode_texel(tex, raw));
        }
        tables[i].levels = (uint64_t) (uintptr_t) (a->code + a->pos);
        for (unsigned int level = 0; level <= gfx3d_last_level(tex); level++) {
            const unsigned int held = gfx3d_held_level(tex, level);
            uint32_t           rows;
            uint32_t           step;

            gfx3d_jit_level_tiles(tex, held, &rows, &step);
            emit_float(a, (float) gfx3d_level_size(tex->log2_width, held));
            emit_float(a, (float) gfx3d_level_size(tex->log2_height, held));
            a64_word(a, gfx3d_wrap_size(tex->log2_width, tex->clamp_width, held, tex->wrap_s));
            a64_word(a, gfx3d_wrap_size(tex->log2_height, tex->clamp_height, held, tex->wrap_t));
            a64_word(a, gfx3d_level_pitch(tex, held));
            a64_word(a, tex->level_offset[held]);
            a64_word(a, rows);
            a64_word(a, step);
        }
    }
}

/* For each stage sampled in the span: TEXMEM its texel memory's base and size and PALETTE its palette, from the
   call's state, and for a fixed level of detail IN_LEVEL and IN_FRACTION those of it. Uses w0-w2. */
void
a64jit_stage_setup(a64_t *a, const gfx3d_state_t *st)
{
    unsigned int level;
    unsigned int fraction;
    size_t       own;

    for (unsigned int i = 0; i < st->textures; i++) {
        const uint32_t texture = (uint32_t) (offsetof(gfx3d_state_t, texture) + i * sizeof(gfx3d_texture_t));

        if (!gfx3d_jit_stage_inline(st, i))
            continue;
        a64_ldr(a, 64, 0, FRAME_AT(SLOT(ARG_STATE)));
        a64_ldr(a, 64, 1, 0, texture + (uint32_t) offsetof(gfx3d_texture_t, memory));
        own = a64_cbnz(a, 1, 1);
        a64_ldr(a, 64, 1, FRAME_AT(SLOT(ARG_MEM))); /* NULL: the memory drawn to */
        a64_patch(a, own, a->pos);
        a64_ldr(a, 64, 2, 1, offsetof(gfx3d_memory_t, base));
        a64_str(a, 64, 2, FRAME_AT(TEXMEM + 16 * i));
        a64_ldr(a, 32, 2, 1, offsetof(gfx3d_memory_t, size));
        a64_str(a, 32, 2, FRAME_AT(TEXMEM + 16 * i + 8));
        a64_ldr(a, 64, 2, 0, texture + (uint32_t) offsetof(gfx3d_texture_t, palette));
        a64_str(a, 64, 2, FRAME_AT(PALETTE + 8 * i));

        if (gfx3d_stage_needs_lod(&st->texture[i]))
            continue;
        gfx3d_texture_detail(&st->texture[i], 0.0f, &level, &fraction);
        a64_mov_imm(a, 1, level);
        a64_str(a, 32, 1, FRAME_AT(IN_LEVEL(i)));
        a64_mov_imm(a, 1, fraction);
        a64_str(a, 32, 1, FRAME_AT(IN_FRACTION(i)));
    }
}

/* s vd = the lane of stage i's coordinates from its attribute vector: 0 for s, 1 for t, 2 for w. */
static void
emit_coordinate(a64_t *a, unsigned int i, unsigned int lane, int vd)
{
    a64_dup_lane(a, vd, (i == 0) ? V_P2 : V_P3, ((i == 0) ? 1 : 0) + lane);
}

/* s28 = stage i's s and s29 its t, divided by w with perspective where w is not 0. Uses v4. */
static void
emit_coordinates(a64_t *a, const gfx3d_state_t *st, unsigned int i)
{
    size_t keep;

    emit_coordinate(a, i, 0, V_S);
    emit_coordinate(a, i, 1, V_T);
    if (!st->perspective)
        return;
    emit_coordinate(a, i, 2, 4);
    a64_fcmp_zero(a, 4);
    keep = a64_bcc(a, A64_EQ); /* NaN is not 0 */
    a64_fop(a, A64_FDIV, V_S, V_S, 4);
    a64_fop(a, A64_FDIV, V_T, V_T, 4);
    a64_patch(a, keep, a->pos);
}

/* s4 = gfx3d_footprint_lod(s4). Uses w0-w2, x4-x6 and v5. */
static void
emit_footprint_lod(a64_t *a)
{
    size_t positive;
    size_t normal;
    size_t done;

    a64_fcmp_zero(a, 4);
    positive = a64_bcc(a, A64_GT);
    emit_load_float(a, 4, -16.0f); /* 0, below it, or NaN */
    done = a64_b(a);
    a64_patch(a, positive, a->pos);
    a64_fmov_to_w(a, 0, 4);
    a64_lsr(a, 0, 1, 0, 23);
    a64_ubfx(a, 0, 0, 0, 0, 23);
    normal = a64_cbnz(a, 0, 1);
    a64_mov_imm(a, 1, 1); /* below the smallest normal float: as that */
    a64_mov_imm(a, 0, 0);
    a64_patch(a, normal, a->pos);

    /* w2 = the thresholds the mantissa reaches, from its bucket (GFX3D_LOD_BUCKETS) */
    a64_mov_imm64(a, 5, (uint64_t) (uintptr_t) gfx3d_lod_buckets);
    a64_lsr(a, 0, 4, 0, 13);
    a64_ldst_reg(a, 1, 32, 6, 5, 4, 1);
    a64_ubfx(a, 0, 2, 6, 0, 8);
    a64_mov_imm(a, 4, 0xffffff00u);
    a64_and(a, 0, 6, 6, 4);
    a64_lsl(a, 0, 0, 0, 8);
    a64_add_imm(a, 0, 4, 2, 1);
    a64_cmp(a, 0, 0, 6);
    a64_csel(a, 0, 2, 4, 2, A64_HS);
    a64_lsl(a, 0, 1, 1, 7);
    a64_mov_imm(a, 6, 128 * 127);
    a64_sub(a, 0, 1, 1, 6);
    a64_add(a, 0, 1, 1, 2);
    a64_scvtf(a, 4, 1);
    emit_load_float(a, 5, 1.0f / 256.0f);
    a64_fop(a, A64_FMUL, 4, 4, 5); /* exact: a power of two */
    a64_patch(a, done, a->pos);
}

/* s4 = stage i's level of detail before its bias, as texture_lod takes it: from the derivatives of its
   coordinates in STEP (dx) and DYV (dy), with perspective by the pixel's w where it is not 0, scaled to the base
   level, through gfx3d_footprint_lod of the larger footprint. s and t are in s28 and s29. Uses w0-w2, x4-x6,
   v4-v7 and TAPS. */
static void
emit_lod(a64_t *a, const gfx3d_state_t *st, unsigned int i)
{
    const gfx3d_texture_t *tex = &st->texture[i];
    const int32_t          c   = (int32_t) (offsetof(gfx3d_attr_t, tex[0]) + i * sizeof(gfx3d_coord_t));
    size_t                 plain;
    size_t                 done = 0;
    size_t                 keep;

    /* TAPS = dsdx, dtdx, dsdy, dtdy */
    if (st->perspective) {
        emit_coordinate(a, i, 2, 6);
        a64_fcmp_zero(a, 6);
        plain = a64_bcc(a, A64_EQ);
        a64_fmov_imm(a, 7, FMOV_ONE);
        a64_fop(a, A64_FDIV, 7, 7, 6); /* 1 / w */
        for (int k = 0; k < 4; k++) {
            const int32_t d = ((k < 2) ? STEP : DYV) + c;

            a64_ldr_v(a, 32, 5, FRAME_AT(d + 8));
            a64_fop(a, A64_FMUL, 4, (k & 1) ? V_T : V_S, 5); /* s * dx.w */
            a64_ldr_v(a, 32, 5, FRAME_AT(d + 4 * (k & 1)));
            a64_fop(a, A64_FSUB, 5, 5, 4);
            a64_fop(a, A64_FMUL, 5, 5, 7);
            a64_str_v(a, 32, 5, FRAME_AT(TAPS + 4 * k));
        }
        done = a64_b(a);
        a64_patch(a, plain, a->pos);
    }
    for (int k = 0; k < 4; k++) {
        a64_ldr(a, 32, 0, FRAME_AT(((k < 2) ? STEP : DYV) + c + 4 * (k & 1)));
        a64_str(a, 32, 0, FRAME_AT(TAPS + 4 * k));
    }
    if (st->perspective)
        a64_patch(a, done, a->pos);

    /* rho_x and rho_y of the derivatives scaled to the base level, the larger in s4 */
    emit_load_float(a, 6, (float) (1u << tex->log2_width));
    emit_load_float(a, 7, (float) (1u << tex->log2_height));
    a64_ldr_v(a, 32, 4, FRAME_AT(TAPS));
    a64_fop(a, A64_FMUL, 4, 4, 6);
    a64_fop(a, A64_FMUL, 4, 4, 4);
    a64_ldr_v(a, 32, 5, FRAME_AT(TAPS + 4));
    a64_fop(a, A64_FMUL, 5, 5, 7);
    a64_fop(a, A64_FMUL, 5, 5, 5);
    a64_fop(a, A64_FADD, 4, 4, 5);
    a64_ldr_v(a, 32, 5, FRAME_AT(TAPS + 8));
    a64_fop(a, A64_FMUL, 5, 5, 6);
    a64_fop(a, A64_FMUL, 5, 5, 5);
    a64_ldr_v(a, 32, 6, FRAME_AT(TAPS + 12));
    a64_fop(a, A64_FMUL, 6, 6, 7);
    a64_fop(a, A64_FMUL, 6, 6, 6);
    a64_fop(a, A64_FADD, 5, 5, 6);
    a64_fcmp(a, 5, 4);
    keep = a64_bcc(a, A64_LE); /* rho_y not above rho_x, or unordered */
    a64_fmov(a, 4, 5);
    a64_patch(a, keep, a->pos);
    emit_footprint_lod(a);
}

/* wd = texel_floor of the float in s x, as gfx3d_texture.c floors a coordinate. Uses v6. */
static void
emit_floor(a64_t *a, int x, int wd)
{
    a64_fop(a, A64_FMAX, 6, x, V_TLO);
    a64_fop(a, A64_FMIN, 6, 6, V_THI);
    a64_fcvtms(a, wd, 6);
}

/* wd = texel_fraction(s x, wu, one): the fraction of a texel x lies beyond texel u, in units of 1 / one. Uses w5,
   v6 and v7. */
static void
emit_fraction(a64_t *a, int x, int wu, float one, int wd)
{
    a64_scvtf(a, 6, wu);
    a64_fop(a, A64_FSUB, 7, x, 6);
    emit_load_float(a, 6, one);
    a64_fop(a, A64_FMUL, 6, 7, 6);
    a64_fcvtzs(a, wd, 6);
    a64_fcmp_zero(a, 7);
    a64_csel(a, 0, wd, wd, A64_ZR, A64_GT);
    a64_fmov_imm(a, 6, FMOV_ONE);
    a64_fcmp(a, 7, 6);
    a64_csel(a, 0, wd, wd, A64_ZR, A64_MI);
}

/* wreg = wrap_coord(wreg, n, mode), n at field of the level's entry in x27; under the border wrap wreg stays, for
   emit_border to test. Uses w5 and w6. */
static void
emit_wrap(a64_t *a, int reg, uint32_t field, gfx3d_wrap_t mode)
{
    if (mode == GFX3D_WRAP_BORDER)
        return;
    a64_ldr(a, 32, 5, R_ENTRY, field);
    switch (mode) {
        case GFX3D_WRAP_CLAMP:
            a64_sub_imm(a, 0, 5, 5, 1);
            a64_cmp(a, 0, reg, 5);
            a64_csel(a, 0, reg, 5, reg, A64_GT);
            a64_cmp_imm(a, 0, reg, 0);
            a64_csel(a, 0, reg, A64_ZR, reg, A64_LT);
            break;
        case GFX3D_WRAP_MIRROR:
            a64_lsl(a, 0, 6, 5, 1);
            a64_sub_imm(a, 0, 6, 6, 1); /* 2n - 1 */
            a64_and(a, 0, reg, reg, 6);
            a64_sub(a, 0, 6, 6, reg);
            a64_cmp(a, 0, reg, 5);
            a64_csel(a, 0, reg, 6, reg, A64_HS);
            break;
        default:
            a64_sub_imm(a, 0, 5, 5, 1);
            a64_and(a, 0, reg, reg, 5);
            break;
    }
}

/* w2 = the bytes at [x4 + x2], little-endian. Uses w5 and x6. */
static void
emit_load(a64_t *a, unsigned int bytes)
{
    if (bytes == 3) {
        a64_add(a, 1, 6, 4, 2);
        a64_ldr(a, 16, 5, 6, 0);
        a64_ldr(a, 8, 2, 6, 2);
        a64_op_reg(a, A64_ORR_R, 0, 2, 5, 2, 0, 16);
    } else
        a64_ldst_reg(a, 1, bytes * 8, 2, 4, 2, 0);
}

/* A texel the first key discards: w0 = 0; one it keeps: w26 = 0, as not every texel was keyed. The key compares the
   index in w2 of an indexed format keyed on it (gfx3d_texture_keys_index), else w0's colour, which is the one
   stored: gfx3d_jit_covered leaves opaque keyed textures to the interpreter. Uses w1, w4 and w5. */
static void
emit_key(a64_t *a, const gfx3d_texture_t *tex)
{
    size_t kept;
    size_t done;
    int    fails;

    a64_mov(a, 0, 4, 0);
    if (gfx3d_texture_keys_index(tex))
        a64_mov(a, 0, 0, 2);
    a64_mov_imm(a, 5, tex->key[0].mask);
    a64_and(a, 0, 0, 0, 5);
    a64_mov_imm(a, 1, tex->key[0].key & tex->key[0].mask);
    fails = a64jit_compare_fail(a, tex->key[0].func, &kept);
    a64_mov_imm(a, 4, 0);
    if (fails) {
        done = a64_b(a);
        a64_patch(a, kept, a->pos);
        a64_mov_imm(a, R_KEYED, 0);
        a64_patch(a, done, a->pos);
    }
    a64_mov(a, 0, 0, 4);
}

/* A branch, added to branches, taken when wreg lies outside 0 to n - 1, n at field of the level's entry in x27,
   under the border wrap. Uses w5. */
static void
emit_border(a64_t *a, int reg, uint32_t field, gfx3d_wrap_t mode, size_t branches[2], int *count)
{
    if (mode != GFX3D_WRAP_BORDER)
        return;
    a64_ldr(a, 32, 5, R_ENTRY, field);
    a64_cmp(a, 0, reg, 5);
    branches[(*count)++] = a64_bcc(a, A64_HS); /* unsigned: below 0 too */
}

/* w0 = the texel (w0, w1) of stage i's level whose entry is in x27, wrapped, read, decoded and keyed as
   fetch_wrapped does, 0 when keyed, the border colour outside the map under the border wrap. Uses w1, w2, x4-x6. */
/* w2 = the address of texel (w0, w1) of bpp bytes in a level of a texture with levels stored in tiles, as
   gfx3d_address finds it in a buffer of the level's bands of tiles; a level in rows reads as bands of one row
   (gfx3d_jit_level_tiles). Uses w0, w1 and w5. */
static void
emit_tiled_address(a64_t *a, const gfx3d_texture_t *tex, unsigned int bpp)
{
    a64_ldr(a, 32, 5, R_ENTRY, ENTRY_TILE_ROWS);
    a64_and(a, 0, 2, 1, 5); /* the row in its band */
    a64_bic(a, 0, 1, 1, 5); /* the band's first row */
    a64_ldr(a, 32, 5, R_ENTRY, ENTRY_PITCH);
    a64_mul(a, 0, 1, 1, 5);
    if (bpp > 1) {
        a64_mov_imm(a, 5, bpp);
        a64_mul(a, 0, 1, 1, 5);
        a64_mul(a, 0, 0, 0, 5); /* the byte across the level */
    }
    a64_lsl(a, 0, 2, 2, tex->log2_tile_width);
    a64_add(a, 0, 1, 1, 2);
    a64_mov_imm(a, 5, (1u << tex->log2_tile_width) - 1);
    a64_and(a, 0, 2, 0, 5); /* the byte across its tile */
    a64_add(a, 0, 1, 1, 2);
    a64_lsr(a, 0, 0, 0, tex->log2_tile_width); /* the tile across the band */
    a64_ldr(a, 32, 5, R_ENTRY, ENTRY_TILE_STEP);
    a64_madd(a, 0, 2, 0, 5, 1);
    a64_ldr(a, 32, 5, R_ENTRY, ENTRY_OFFSET);
    a64_add(a, 0, 2, 2, 5);
}

static void
emit_tap(a64_t *a, const gfx3d_texture_t *tex, unsigned int i, uint64_t decode_table)
{
    const int                ci4   = tex->format == GFX3D_FMT_CI4;
    const unsigned int       bpp   = gfx3d_bytes_per_pixel(tex->format);
    const unsigned int       bytes = ci4 ? 1 : bpp;
    const uint32_t           mask  = gfx3d_texel_mask(tex);
    gfx3d_jit_layout_t       layout;
    const gfx3d_jit_decode_t decode = gfx3d_jit_decode_of(tex, &layout);
    size_t                   outside[2];
    size_t                   border[2];
    int                      borders = 0;
    size_t                   read;
    size_t                   even;
    size_t                   done;

    emit_wrap(a, 0, ENTRY_WRAP_S, tex->wrap_s);
    emit_wrap(a, 1, ENTRY_WRAP_T, tex->wrap_t);
    emit_border(a, 0, ENTRY_WRAP_S, tex->wrap_s, border, &borders);
    emit_border(a, 1, ENTRY_WRAP_T, tex->wrap_t, border, &borders);

    /* w2 = the texel's address; in rows, w1 its index in the level */
    if (tex->tiled_levels)
        emit_tiled_address(a, tex, bpp);
    else {
        a64_ldr(a, 32, 5, R_ENTRY, ENTRY_PITCH);
        a64_madd(a, 0, 1, 1, 5, 0);
        if (ci4)
            a64_lsr(a, 0, 2, 1, 1);
        else if (bpp > 1) {
            a64_mov_imm(a, 5, bpp);
            a64_mul(a, 0, 2, 1, 5);
        } else
            a64_mov(a, 0, 2, 1);
        a64_ldr(a, 32, 5, R_ENTRY, ENTRY_OFFSET);
        a64_add(a, 0, 2, 2, 5);
    }

    /* w2 = the raw texel, 0 outside the memory */
    a64_ldr(a, 32, 5, FRAME_AT(TEXMEM + 16 * i + 8));
    a64_cmp(a, 0, 2, 5);
    outside[0] = a64_bcc(a, A64_HS);
    a64_sub(a, 0, 5, 5, 2);
    a64_cmp_imm(a, 0, 5, bytes);
    outside[1] = a64_bcc(a, A64_LO);
    a64_ldr(a, 64, 4, FRAME_AT(TEXMEM + 16 * i));
    emit_load(a, bytes);
    read = a64_b(a);
    a64_patch(a, outside[0], a->pos);
    a64_patch(a, outside[1], a->pos);
    a64_mov_imm(a, 2, 0);
    a64_patch(a, read, a->pos);
    if (ci4) {
        a64_ubfx(a, 0, 5, 1, 0, 1);
        even = a64_cbz(a, 0, 5);
        a64_lsr(a, 0, 2, 2, 4);
        a64_patch(a, even, a->pos);
        a64_ubfx(a, 0, 2, 2, 0, 4);
    } else if (tex->format == GFX3D_FMT_CI8) {
        a64_lsr(a, 0, 2, 2, tex->index_shift);
        a64_mov_imm(a, 5, tex->index_mask);
        a64_and(a, 0, 2, 2, 5);
        a64_mov_imm(a, 5, tex->index_base);
        a64_orr(a, 0, 2, 2, 5);
    }

    /* w0 = the texel as ARGB8888 */
    switch (decode) {
        case GFX3D_JIT_DECODE_PALETTE:
            a64_ldr(a, 64, 5, FRAME_AT(PALETTE + 8 * i));
            a64_ldst_reg(a, 1, 32, 0, 5, 2, 1);
            break;
        case GFX3D_JIT_DECODE_TABLE:
            a64_mov_imm64(a, 5, decode_table);
            a64_ldst_reg(a, 1, 32, 0, 5, 2, 1);
            break;
        case GFX3D_JIT_DECODE_RGB888:
            a64_mov_imm(a, 5, 0xff000000);
            a64_orr(a, 0, 0, 2, 5);
            break;
        default:
            a64_mov(a, 0, 0, 2);
            a64jit_unpack(a, &layout, 0);
            break;
    }
    if ((decode != GFX3D_JIT_DECODE_TABLE) && (mask != 0xffffffff)) {
        a64_mov_imm(a, 5, mask);
        a64_and(a, 0, 0, 0, 5);
    }
    if ((decode != GFX3D_JIT_DECODE_TABLE) && tex->opaque) {
        a64_mov_imm(a, 5, 0xff000000u);
        a64_orr(a, 0, 0, 0, 5);
    }
    if (gfx3d_texture_keyed(tex))
        emit_key(a, tex);
    if (!borders)
        return;
    done = a64_b(a);
    for (int k = 0; k < borders; k++)
        a64_patch(a, border[k], a->pos);
    a64_mov_imm(a, 0, tex->border_color);
    if (gfx3d_texture_keyed(tex))
        a64_mov_imm(a, R_KEYED, 0); /* a texel the key keeps */
    a64_patch(a, done, a->pos);
}

/* v6 and v7 = the halfwords 256 - f and f, f the fraction in w1. Uses w2. */
static void
emit_weights_of(a64_t *a)
{
    a64_mov_imm(a, 2, 256);
    a64_sub(a, 0, 2, 2, 1);
    a64_dup_w_h(a, 6, 2);
    a64_dup_w_h(a, 7, 1);
}

/* v6 and v7 = the weights of the fraction at the frame offset at. Uses w1 and w2. */
static void
emit_weights(a64_t *a, int32_t at)
{
    a64_ldr(a, 32, 1, FRAME_AT(at));
    emit_weights_of(a);
}

/* The low bytes of v x = lerp_argb of the ARGB8888 in x and y by the weights in v6 and v7. */
static void
emit_lerp(a64_t *a, int x, int y)
{
    a64_vop2(a, A64_V_UXTL8, x, x);
    a64_vop2(a, A64_V_UXTL8, y, y);
    a64_vop(a, A64_V_MUL8H, x, x, 6);
    a64_vop(a, A64_V_MLA8H, x, y, 7);
    a64_vshr(a, 0, 1, x, x, 8);
    a64_vop2(a, A64_V_XTN16, x, x);
}

/* w0 = the four texels at TAPS lerped across by SPOT's fraction of u, then down by that of v. Uses w1, w2, v4-v7
   and v22. */
static void
emit_bilerp(a64_t *a)
{
    emit_weights(a, SPOT + 8);
    a64_ldr_v(a, 32, 4, FRAME_AT(TAPS));
    a64_ldr_v(a, 32, 5, FRAME_AT(TAPS + 4));
    emit_lerp(a, 4, 5);
    a64_ldr_v(a, 32, 5, FRAME_AT(TAPS + 8));
    a64_ldr_v(a, 32, 22, FRAME_AT(TAPS + 12));
    emit_lerp(a, 5, 22);
    emit_weights(a, SPOT + 12);
    emit_lerp(a, 4, 5);
    a64_umov(a, 0, 4, 0);
}

/* w0 = weigh_argb of the four texels at TAPS by SPOT's fractions of bits bits. Uses w1-w2, w4-w8 and v4-v6. */
static void
emit_weigh(a64_t *a, unsigned int bits)
{
    const uint32_t one = 1u << bits;

    a64_ldr(a, 32, 1, FRAME_AT(SPOT + 8));
    a64_ldr(a, 32, 2, FRAME_AT(SPOT + 12));
    a64_mov_imm(a, 4, one);
    a64_sub(a, 0, 7, 4, 1); /* one - fx */
    a64_sub(a, 0, 8, 4, 2); /* one - fy */
    a64_mul(a, 0, 4, 7, 8);
    a64_mul(a, 0, 5, 1, 8);
    a64_mul(a, 0, 6, 7, 2);
    a64_mul(a, 0, 7, 1, 2);
    for (int k = 0; k < 4; k++) {
        a64_ldr_v(a, 32, 4, FRAME_AT(TAPS + 4 * k));
        a64_vop2(a, A64_V_UXTL8, 4, 4);
        a64_dup_w_h(a, 6, 4 + k);
        a64_vop(a, k ? A64_V_UMLAL : A64_V_UMULL, 5, 4, 6);
    }
    a64_vshr(a, 0, 0, 5, 5, 2 * bits);
    a64_vop2(a, A64_V_XTN32, 5, 5);
    a64_vop2(a, A64_V_XTN16, 5, 5);
    a64_umov(a, 0, 5, 0);
}

/* w0 = stage i's level whose entry is in x27 sampled at (s28, s29) with the filter, as sample_level samples it.
   Uses w1, w2, x4-x8, v4-v7 and v22. */
static void
emit_level(a64_t *a, const gfx3d_texture_t *tex, unsigned int i, gfx3d_filter_t filter, uint64_t decode_table)
{
    const float one = tex->weight_bits ? (float) (1u << tex->weight_bits) : 256.0f;

    a64_ldr_v(a, 32, 5, R_ENTRY, ENTRY_SCALE_S);
    a64_fop(a, A64_FMUL, 4, V_S, 5);
    a64_ldr_v(a, 32, 6, R_ENTRY, ENTRY_SCALE_T);
    a64_fop(a, A64_FMUL, 5, V_T, 6);
    if (tex->texel_offset != 0.0f) { /* level_texels' offset, an add after the multiply */
        uint32_t bits;

        memcpy(&bits, &tex->texel_offset, sizeof(bits));
        a64_mov_imm(a, 2, bits);
        a64_fmov_from_w(a, 6, 2);
        a64_fop(a, A64_FADD, 4, 4, 6);
        a64_fop(a, A64_FADD, 5, 5, 6);
    }
    if (filter == GFX3D_FILTER_NEAREST) {
        emit_floor(a, 4, 0);
        emit_floor(a, 5, 1);
        emit_tap(a, tex, i, decode_table);
        return;
    }

    /* bilinear: the texel at u - 0.5, v - 0.5, the three after it, and the fractions towards them */
    a64_fmov_imm(a, 6, FMOV_HALF);
    a64_fop(a, A64_FSUB, 4, 4, 6);
    a64_fop(a, A64_FSUB, 5, 5, 6);
    emit_floor(a, 4, 0);
    a64_str(a, 32, 0, FRAME_AT(SPOT));
    emit_fraction(a, 4, 0, one, 1);
    a64_str(a, 32, 1, FRAME_AT(SPOT + 8));
    emit_floor(a, 5, 0);
    a64_str(a, 32, 0, FRAME_AT(SPOT + 4));
    emit_fraction(a, 5, 0, one, 1);
    a64_str(a, 32, 1, FRAME_AT(SPOT + 12));
    for (int k = 0; k < 4; k++) {
        a64_ldr(a, 32, 0, FRAME_AT(SPOT));
        if (k & 1)
            a64_add_imm(a, 0, 0, 0, 1);
        a64_ldr(a, 32, 1, FRAME_AT(SPOT + 4));
        if (k & 2)
            a64_add_imm(a, 0, 1, 1, 1);
        emit_tap(a, tex, i, decode_table);
        a64_str(a, 32, 0, FRAME_AT(TAPS + 4 * k));
    }
    if (tex->weight_bits)
        emit_weigh(a, tex->weight_bits);
    else
        emit_bilerp(a);
}

/* w0 = lerp_argb of the ARGB8888 at the frame offset first and in w0, first's at the weight 256 - f, by the
   weights in v6 and v7. Uses v4 and v5. */
static void
emit_blend_levels(a64_t *a, int32_t first)
{
    a64_ldr_v(a, 32, 4, FRAME_AT(first));
    a64_fmov_from_w(a, 5, 0);
    emit_lerp(a, 4, 5);
    a64_umov(a, 0, 4, 0);
}

/* x27 = the entry of the level the frame offset at holds in the level table at levels. Uses x5. */
static void
emit_entry(a64_t *a, uint64_t levels, int32_t at)
{
    a64_ldr(a, 32, R_ENTRY, FRAME_AT(at));
    a64_mov_imm(a, 5, ENTRY_SIZE);
    a64_mul(a, 1, R_ENTRY, R_ENTRY, 5);
    a64_mov_imm64(a, 5, levels);
    a64_add(a, 1, R_ENTRY, R_ENTRY, 5);
}

/* w0 = stage i sampled as its fixed level of detail plans it. */
static void
emit_fixed(a64_t *a, const gfx3d_texture_t *tex, unsigned int i, const gfx3d_texture_plan_t *plan,
           const a64jit_stage_tables_t *tables)
{
    a64_mov_imm64(a, R_ENTRY, tables->levels + ENTRY_SIZE * plan->level[0]);
    emit_level(a, tex, i, plan->filter, tables->decode);
    if (plan->levels == 1)
        return;
    a64_str(a, 32, 0, FRAME_AT(IN_TEXEL(i)));
    a64_mov_imm64(a, R_ENTRY, tables->levels + ENTRY_SIZE * plan->level[1]);
    emit_level(a, tex, i, plan->filter, tables->decode);
    a64_mov_imm(a, 1, plan->fraction);
    emit_weights_of(a);
    emit_blend_levels(a, IN_TEXEL(i));
}

/* w0 = stage i sampled with the minification filter at the positive level of detail in s4, biased, planned as
   gfx3d_texture_plan plans it; IN_LEVEL and IN_FRACTION those gfx3d_texture_detail gives. Uses w1, w2, x4-x8,
   x27, v4-v7, v22 and PLAN. */
static void
emit_minified(a64_t *a, const gfx3d_texture_t *tex, unsigned int i, const a64jit_stage_tables_t *tables)
{
    const unsigned int last = gfx3d_last_level(tex);
    const int          two  = (tex->mip_filter == GFX3D_MIP_LINEAR) && last;
    size_t             one;

    /* s4 = the level of detail within the levels; IN_LEVEL and IN_FRACTION its whole and fraction */
    if (tex->mip_filter == GFX3D_MIP_NONE)
        a64_fmov_from_w(a, 4, A64_ZR);
    else {
        emit_load_float(a, 5, (float) last);
        a64_fop(a, A64_FMIN, 4, 4, 5);
    }
    a64_fcvtzs(a, 0, 4);
    a64_str(a, 32, 0, FRAME_AT(IN_LEVEL(i)));
    a64_scvtf(a, 5, 0);
    a64_fop(a, A64_FSUB, 6, 4, 5);
    emit_load_float(a, 5, 256.0f);
    a64_fop(a, A64_FMUL, 6, 6, 5);
    a64_fcvtzs(a, 1, 6);
    a64_str(a, 32, 1, FRAME_AT(IN_FRACTION(i)));

    /* PLAN = the first level's: the nearest, the one below, or the one below and its next */
    if (tex->mip_filter == GFX3D_MIP_NEAREST) {
        a64_fmov_imm(a, 5, FMOV_HALF);
        a64_fop(a, A64_FADD, 4, 4, 5);
        a64_fcvtzs(a, 0, 4);
    } else if (tex->mip_filter == GFX3D_MIP_NONE)
        a64_mov_imm(a, 0, 0);
    a64_str(a, 32, 0, FRAME_AT(PLAN));
    if (two) {
        /* PLAN + 4 = the next level, PLAN + 8 whether there is one */
        a64_add_imm(a, 0, 1, 0, 1);
        a64_str(a, 32, 1, FRAME_AT(PLAN + 4));
        a64_cmp_imm(a, 0, 0, last);
        a64_cset(a, 0, 1, A64_LO);
        a64_str(a, 32, 1, FRAME_AT(PLAN + 8));
    }

    if (tex->min_filter == GFX3D_FILTER_DISCARD)
        return;
    emit_entry(a, tables->levels, PLAN);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    if (!two)
        return;
    a64_ldr(a, 32, 1, FRAME_AT(PLAN + 8));
    one = a64_cbz(a, 0, 1);
    a64_str(a, 32, 0, FRAME_AT(IN_TEXEL(i)));
    emit_entry(a, tables->levels, PLAN + 4);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    emit_weights(a, IN_FRACTION(i));
    emit_blend_levels(a, IN_TEXEL(i));
    a64_patch(a, one, a->pos);
}

/* x27 = the entry of the level gfx3d_nearest_texel samples for stage i: that of its fixed level of detail, or of
   the biased one at PLAN + 12. Uses w0, x5, v4 and v5. */
static void
emit_nearest_entry(a64_t *a, const gfx3d_texture_t *tex, uint64_t levels)
{
    size_t base;

    if (!gfx3d_stage_needs_lod(tex)) {
        a64_mov_imm64(a, R_ENTRY, levels + ENTRY_SIZE * gfx3d_nearest_level(tex, 0.0f));
        return;
    }
    a64_mov_imm(a, 0, 0);
    if (tex->mip_filter != GFX3D_MIP_NONE) {
        a64_ldr_v(a, 32, 4, FRAME_AT(PLAN + 12));
        a64_fcmp_zero(a, 4);
        base = a64_bcc(a, A64_LE);
        emit_load_float(a, 5, (float) gfx3d_last_level(tex));
        a64_fop(a, A64_FMIN, 4, 4, 5);
        if (tex->mip_filter != GFX3D_MIP_FLOOR) {
            a64_fmov_imm(a, 5, FMOV_HALF);
            a64_fop(a, A64_FADD, 4, 4, 5);
        }
        a64_fcvtzs(a, 0, 4);
        a64_patch(a, base, a->pos);
    }
    a64_str(a, 32, 0, FRAME_AT(PLAN));
    emit_entry(a, levels, PLAN);
}

/* The texel alpha mask on stage 0's texel at IN_TEXEL(0), as mask_texel_alpha: from the alpha of the texel
   gfx3d_nearest_texel samples; *skip a branch taken when the mask draws no pixel, and 1, or 0. Uses w0-w2, x4-x8,
   x27 and v4-v7. */
static int
emit_mask(a64_t *a, const gfx3d_state_t *st, const a64jit_stage_tables_t *tables, size_t *skip)
{
    const gfx3d_texture_t         *tex  = &st->texture[0];
    const gfx3d_texel_alpha_mask_t mask = st->texel_alpha_mask;

    emit_nearest_entry(a, tex, tables->levels);
    emit_level(a, tex, 0, GFX3D_FILTER_NEAREST, tables->decode);

    /* w0 = whether the nearest texel's bit is set, w1 the alpha the texel takes */
    a64_ubfx(a, 0, 0, 0, (mask == GFX3D_TEXEL_ALPHA_MSB) ? 31 : 24, 1);
    a64_ldr(a, 32, 1, FRAME_AT(V_ITER));
    a64_lsr(a, 0, 1, 1, 24);
    a64_mov_imm(a, 2, (mask == GFX3D_TEXEL_ALPHA_EDGE) ? 0xff : 0);
    a64_cmp_imm(a, 0, 0, 0);
    if (mask == GFX3D_TEXEL_ALPHA_EDGE)
        a64_csel(a, 0, 1, 2, 1, A64_NE);
    else if (mask == GFX3D_TEXEL_ALPHA_MSB)
        a64_csel(a, 0, 1, 2, 1, A64_EQ);
    else
        *skip = a64_bcc(a, A64_EQ);
    a64_ldr(a, 32, 0, FRAME_AT(IN_TEXEL(0)));
    a64_ubfx(a, 0, 0, 0, 0, 24);
    a64_op_reg(a, A64_ORR_R, 0, 0, 0, 1, 0, 24);
    a64_str(a, 32, 0, FRAME_AT(IN_TEXEL(0)));
    return mask == GFX3D_TEXEL_ALPHA_CUT;
}

/* IN_TEXEL(i) = stage i's texel, sampled in the span as gfx3d_sample_stage samples it, and IN_LEVEL and
   IN_FRACTION those of a level of detail it derives; skips the branches taken when the texel draws no pixel, their
   count returned. Uses w0-w2, x4-x8, x26, x27, v4-v7, v22, v28, v29, TAPS, SPOT and PLAN. */
size_t
a64jit_sample(a64_t *a, const gfx3d_state_t *st, unsigned int i, const a64jit_stage_tables_t *tables, size_t *skips)
{
    const gfx3d_texture_t *tex  = &st->texture[i];
    const int              keys = gfx3d_texture_keyed(tex);
    gfx3d_texture_plan_t   plan;
    size_t                 n = 0;
    size_t                 magnified;
    size_t                 done;

    gfx3d_texture_plan(tex, 0.0f, &plan);
    if (!gfx3d_stage_needs_lod(tex) && (plan.filter == GFX3D_FILTER_DISCARD)) {
        skips[n++] = a64_b(a);
        return n;
    }
    emit_coordinates(a, st, i);
    if (keys)
        a64_mov_imm(a, R_KEYED, 1); /* every texel keyed so far */
    if (!gfx3d_stage_needs_lod(tex))
        emit_fixed(a, tex, i, &plan, tables);
    else {
        /* minified above a level of detail of 0, else magnified at the base level */
        emit_lod(a, st, i);
        if (tex->lod_bias != 0.0f) {
            emit_load_float(a, 5, tex->lod_bias);
            a64_fop(a, A64_FADD, 4, 4, 5);
        }
        if (tex->min_lod != 0.0f) { /* held to at least min_lod, a NaN to it; at 0 no level of detail samples apart */
            emit_load_float(a, 5, tex->min_lod);
            a64_fop(a, A64_FMAXNM, 4, 4, 5);
        }
        a64_str_v(a, 32, 4, FRAME_AT(PLAN + 12));
        a64_fcmp_zero(a, 4);
        magnified = a64_bcc(a, A64_LE);
        emit_minified(a, tex, i, tables);
        if (tex->min_filter == GFX3D_FILTER_DISCARD)
            skips[n++] = a64_b(a);
        done = a64_b(a);
        a64_patch(a, magnified, a->pos);
        a64_str(a, 32, A64_ZR, FRAME_AT(IN_LEVEL(i)));
        a64_str(a, 32, A64_ZR, FRAME_AT(IN_FRACTION(i)));
        if (tex->mag_filter == GFX3D_FILTER_DISCARD)
            skips[n++] = a64_b(a);
        else {
            a64_mov_imm64(a, R_ENTRY, tables->levels);
            emit_level(a, tex, i, tex->mag_filter, tables->decode);
        }
        a64_patch(a, done, a->pos);
    }
    if (keys)
        skips[n++] = a64_cbnz(a, 0, R_KEYED);
    a64_str(a, 32, 0, FRAME_AT(IN_TEXEL(i)));
    if ((i == 0) && (st->texel_alpha_mask != GFX3D_TEXEL_ALPHA_OFF))
        n += (size_t) emit_mask(a, st, tables, &skips[n]);
    if ((i == 0) && st->diffuse_texel) {
        a64_ldr(a, 32, 0, FRAME_AT(IN_TEXEL(0)));
        a64_ldr(a, 32, 1, FRAME_AT(V_ITER));
        a64_lsr(a, 0, 0, 0, 24);
        a64_ubfx(a, 0, 1, 1, 0, 24);
        a64_op_reg(a, A64_ORR_R, 0, 0, 1, 0, 0, 24);
        a64_str(a, 32, 0, FRAME_AT(IN_TEXEL(0)));
    }
    return n;
}
