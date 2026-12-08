/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the texture stages the x86-64 span
 *          compiler samples in the span.
 *
 *          A stage is sampled in the span as gfx3d_sample_stage samples
 *          it. A stage whose level of detail stays the same across a
 *          draw, a fixed one or one without mipmaps whose filters agree,
 *          has its plan, the filter, levels and fraction
 *          gfx3d_texture_plan takes, made at compile time. Any other
 *          derives its level of detail per pixel as texture_lod and
 *          gfx3d_footprint_lod do, the latter with integers and the
 *          table of thresholds, and plans per pixel as
 *          gfx3d_texture_plan plans. Then its coordinates are divided by
 *          w, floored as texel_floor floors them, wrapped, and its texels
 *          read as gfx3d_read_mem reads them, decoded, keyed, filtered
 *          and masked by the texel alpha mask. Under
 *          GFX3D_FILTER_RULE_CELLS a coordinate takes its cell in doubles,
 *          as linear_cell and nearest_cell do, and the lerps round; under
 *          GFX3D_LOD_TRIANGLE_W the level of detail is the triangle's, from
 *          the call's state, and w's, and plans as triangle_w_plan plans;
 *          a level in an order of its own addresses its texels through the
 *          order of the call's state.
 *
 *          A level is sampled through its entry in a table of every
 *          level of the stage the compiler places before the span's
 *          code: the size, wrap extents, pitch, offset and tiles of the
 *          level that holds the texels of each level of detail's level,
 *          so a level known at compile time and one planned per pixel
 *          take the same code, in tiles or in rows
 *          (gfx3d_jit_level_tiles). A coordinate floors with SSE2 alone: truncated,
 *          and one less where the truncation lies above it. A one-byte
 *          texel without a palette decodes through 256 words the
 *          compiler fills with gfx3d_decode_texel, also placed before the
 *          code; one with a palette through the palette of the call's
 *          state, which a batch may have copied; the others as
 *          gfx3d_unpack_color, masked as gfx3d_texel_mask says. A lerp of
 *          8-bit weights and a weighing of up to 7 fraction bits are
 *          exact in pmaddwd's signed words.
 *
 *          Based on the ATI Rage 128's x86-64 inline texture stage
 *          (src/include/86box/vid_ati_rage128_codegen_x86_64_tex.h),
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
#include "software/jit/gfx3d_jit_x86_64.h"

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
    ENTRY_LEVEL     = 32, /* the level it is, for its order */
    ENTRY_SIZE      = 36
};

static void
emit_float(x64_t *a, float f)
{
    uint32_t bits;

    memcpy(&bits, &f, 4);
    x64_u32(a, bits);
}

/* The tables of the stages sampled in the span, emitted where the assembler is: each one's level table, and the
   decode table of one that needs it. */
void
x64jit_stage_tables(x64_t *a, const gfx3d_state_t *st, x64jit_stage_tables_t tables[GFX3D_JIT_TEXTURES])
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
                x64_u32(a, gfx3d_decode_texel(tex, raw));
        }
        tables[i].levels = (uint64_t) (uintptr_t) (a->code + a->pos);
        for (unsigned int level = 0; level <= gfx3d_last_level(tex); level++) {
            const unsigned int held = gfx3d_held_level(tex, level);
            uint32_t           rows;
            uint32_t           step;

            gfx3d_jit_level_tiles(tex, held, &rows, &step);
            emit_float(a, (float) gfx3d_level_size(tex->log2_width, held));
            emit_float(a, (float) gfx3d_level_size(tex->log2_height, held));
            x64_u32(a, gfx3d_wrap_size(tex->log2_width, tex->clamp_width, held, tex->wrap_s));
            x64_u32(a, gfx3d_wrap_size(tex->log2_height, tex->clamp_height, held, tex->wrap_t));
            x64_u32(a, gfx3d_level_pitch(tex, held));
            x64_u32(a, tex->level_offset[held]);
            x64_u32(a, rows);
            x64_u32(a, step);
            x64_u32(a, held);
        }
    }
}

/* For each stage sampled in the span: TEXMEM its texel memory's base and size, PALETTE its palette and ORDER its order,
   from the call's state, and for a fixed level of detail IN_LEVEL and IN_FRACTION those of it; C_TEXEL and C_LERP.
   Uses rax, rcx, rdx and xmm4. */
void
x64jit_stage_setup(x64_t *a, const gfx3d_state_t *st)
{
    const float  limit[3] = { (float) GFX3D_TEXEL_LIMIT, -(float) GFX3D_TEXEL_LIMIT, 0.5f };
    unsigned int level;
    unsigned int fraction;
    uint32_t     bits;
    size_t       own;

    for (int k = 0; k < 3; k++) {
        memcpy(&bits, &limit[k], 4);
        x64_mov_ri32(a, X64_RCX, bits);
        x64_store(a, 32, frame(C_TEXEL + 4 * k), X64_RCX);
    }
    x64_mov_ri32(a, X64_RCX, 128);
    x64_movd_to_xmm(a, 0, 4, X64_RCX);
    x64_pshufd(a, 4, 4, 0);
    x64_movups_store(a, frame(C_LERP), 4);
    for (unsigned int i = 0; i < st->textures; i++) {
        const int32_t texture = (int32_t) (offsetof(gfx3d_state_t, texture) + i * sizeof(gfx3d_texture_t));

        if (!gfx3d_jit_stage_inline(st, i))
            continue;
        x64_load(a, 64, X64_RAX, frame(SLOT(ARG_STATE)));
        x64_load(a, 64, X64_RCX, x64_at(X64_RAX, texture + (int32_t) offsetof(gfx3d_texture_t, memory)));
        x64_alu_rr(a, X64_OR, 1, X64_RCX, X64_RCX);
        own = x64_jcc(a, X64_CC_NE);
        x64_load(a, 64, X64_RCX, frame(SLOT(ARG_MEM))); /* NULL: the memory drawn to */
        x64_patch(a, own, a->pos);
        x64_load(a, 64, X64_RDX, x64_at(X64_RCX, offsetof(gfx3d_memory_t, base)));
        x64_store(a, 64, frame(TEXMEM + 16 * i), X64_RDX);
        x64_load(a, 32, X64_RDX, x64_at(X64_RCX, offsetof(gfx3d_memory_t, size)));
        x64_store(a, 32, frame(TEXMEM + 16 * i + 8), X64_RDX);
        x64_load(a, 64, X64_RDX, x64_at(X64_RAX, texture + (int32_t) offsetof(gfx3d_texture_t, palette)));
        x64_store(a, 64, frame(PALETTE + 8 * i), X64_RDX);
        x64_load(a, 64, X64_RDX, x64_at(X64_RAX, texture + (int32_t) offsetof(gfx3d_texture_t, order)));
        x64_store(a, 64, frame(ORDER + 8 * i), X64_RDX);

        if (gfx3d_stage_needs_lod(&st->texture[i]))
            continue;
        gfx3d_texture_detail(&st->texture[i], 0.0f, &level, &fraction);
        x64_mov_ri32(a, X64_RCX, level);
        x64_store(a, 32, frame(IN_LEVEL(i)), X64_RCX);
        x64_mov_ri32(a, X64_RCX, fraction);
        x64_store(a, 32, frame(IN_FRACTION(i)), X64_RCX);
    }
}

/* xmm x = the lane of stage i's coordinates from its attribute vector: 0 for s, 1 for t, 2 for w. */
static void
emit_coordinate(x64_t *a, unsigned int i, int lane, int x)
{
    const int l = ((i == 0) ? 1 : 0) + lane;

    x64_pshufd(a, x, (i == 0) ? X_P2 : X_P3, LANES(l, l, l, l));
}

/* xmm9 = stage i's s and xmm11 its t, divided by w with perspective where w is not 0. Uses xmm4. */
static void
emit_coordinates(x64_t *a, const gfx3d_state_t *st, unsigned int i)
{
    size_t divide;
    size_t keep;

    emit_coordinate(a, i, 0, X_T2);
    emit_coordinate(a, i, 1, X_T3);
    if (!st->perspective)
        return;
    emit_coordinate(a, i, 2, 4);
    x64_ucomiss(a, 4, X_ZERO);
    divide = x64_jcc(a, X64_CC_P); /* NaN is not 0 */
    keep   = x64_jcc(a, X64_CC_E);
    x64_patch(a, divide, a->pos);
    x64_divss(a, X_T2, 4);
    x64_divss(a, X_T3, 4);
    x64_patch(a, keep, a->pos);
}

/* xmm4 = gfx3d_footprint_lod(xmm4). Uses rax, rcx, rdx, r10, r11 and xmm5. */
static void
emit_footprint_lod(x64_t *a)
{
    size_t none;
    size_t normal;
    size_t done;

    x64_ucomiss(a, 4, X_ZERO);
    none = x64_jcc(a, X64_CC_BE); /* 0, below it, or NaN */
    x64_movd_from_xmm(a, X64_RAX, 4);
    x64_mov_rr(a, 0, X64_RCX, X64_RAX);
    x64_shr(a, 0, X64_RCX, 23);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, 0x7fffff);
    x64_alu_ri(a, X64_CMP, 0, X64_RCX, 0);
    normal = x64_jcc(a, X64_CC_NE);
    x64_mov_ri32(a, X64_RCX, 1); /* below the smallest normal float: as that */
    x64_mov_ri32(a, X64_RAX, 0);
    x64_patch(a, normal, a->pos);

    /* edx = the thresholds the mantissa reaches, from its bucket (GFX3D_LOD_BUCKETS) */
    x64_mov_rr(a, 0, X64_RDX, X64_RAX);
    x64_shr(a, 0, X64_RDX, 13);
    x64_mov_ri64(a, X64_R11, (uint64_t) (uintptr_t) gfx3d_lod_buckets);
    x64_load(a, 32, X64_R10, x64_at_index(X64_R11, X64_RDX, 2, 0));
    x64_mov_rr(a, 0, X64_RDX, X64_R10);
    x64_alu_ri(a, X64_AND, 0, X64_RDX, 0xff);
    x64_alu_ri(a, X64_AND, 0, X64_R10, (int32_t) 0xffffff00u);
    x64_shl(a, 0, X64_RAX, 8);
    x64_lea(a, X64_R11, x64_at(X64_RDX, 1));
    x64_alu_rr(a, X64_CMP, 0, X64_RAX, X64_R10);
    x64_cmov(a, X64_CC_AE, 0, X64_RDX, X64_R11);
    x64_shl(a, 0, X64_RCX, 7);
    x64_alu_ri(a, X64_SUB, 0, X64_RCX, 128 * 127);
    x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RDX);
    x64_cvtsi2ss(a, 4, X64_RCX);
    x64_load_float(a, 5, 1.0f / 256.0f, X64_R11);
    x64_mulss(a, 4, 5); /* exact: a power of two */
    done = x64_jmp(a);
    x64_patch(a, none, a->pos);
    x64_load_float(a, 4, -16.0f, X64_R11);
    x64_patch(a, done, a->pos);
}

/* xmm4 = stage i's level of detail before its bias, as texture_lod takes it: from the derivatives of its
   coordinates in STEP (dx) and DYV (dy), with perspective by the pixel's w where it is not 0, scaled to the base
   level, through gfx3d_footprint_lod of the larger footprint. s and t are in xmm9 and xmm11. Uses rax, rcx, rdx,
   r10, r11, xmm4-xmm7 and TAPS. */
static void
emit_lod(x64_t *a, const gfx3d_state_t *st, unsigned int i)
{
    const gfx3d_texture_t *tex = &st->texture[i];
    const int32_t          c   = (int32_t) (offsetof(gfx3d_attr_t, tex[0]) + i * sizeof(gfx3d_coord_t));
    size_t                 divide;
    size_t                 plain;
    size_t                 done = 0;
    size_t                 keep;

    /* TAPS = dsdx, dtdx, dsdy, dtdy */
    if (st->perspective) {
        emit_coordinate(a, i, 2, 6);
        x64_ucomiss(a, 6, X_ZERO);
        divide = x64_jcc(a, X64_CC_P);
        plain  = x64_jcc(a, X64_CC_E);
        x64_patch(a, divide, a->pos);
        x64_movss_load(a, 7, frame(ONE));
        x64_divss(a, 7, 6); /* 1 / w */
        for (int k = 0; k < 4; k++) {
            const int32_t d = ((k < 2) ? STEP : DYV) + c;

            x64_movaps(a, 4, (k & 1) ? X_T3 : X_T2);
            x64_sse_rm(a, X64_SS, 0, 0x59, 4, frame(d + 8)); /* mulss: s * dx.w */
            x64_movss_load(a, 5, frame(d + 4 * (k & 1)));
            x64_subss(a, 5, 4);
            x64_mulss(a, 5, 7);
            x64_movd_from_xmm(a, X64_RAX, 5);
            x64_store(a, 32, frame(TAPS + 4 * k), X64_RAX);
        }
        done = x64_jmp(a);
        x64_patch(a, plain, a->pos);
    }
    for (int k = 0; k < 4; k++) {
        x64_load(a, 32, X64_RAX, frame(((k < 2) ? STEP : DYV) + c + 4 * (k & 1)));
        x64_store(a, 32, frame(TAPS + 4 * k), X64_RAX);
    }
    if (st->perspective)
        x64_patch(a, done, a->pos);

    /* rho_x and rho_y of the derivatives scaled to the base level, the larger in xmm4 */
    x64_load_float(a, 6, (float) (1u << tex->log2_width), X64_R11);
    x64_load_float(a, 7, (float) (1u << tex->log2_height), X64_R11);
    x64_movss_load(a, 4, frame(TAPS));
    x64_mulss(a, 4, 6);
    x64_mulss(a, 4, 4);
    x64_movss_load(a, 5, frame(TAPS + 4));
    x64_mulss(a, 5, 7);
    x64_mulss(a, 5, 5);
    x64_addss(a, 4, 5);
    x64_movss_load(a, 5, frame(TAPS + 8));
    x64_mulss(a, 5, 6);
    x64_mulss(a, 5, 5);
    x64_movss_load(a, 6, frame(TAPS + 12));
    x64_mulss(a, 6, 7);
    x64_mulss(a, 6, 6);
    x64_addss(a, 5, 6);
    x64_ucomiss(a, 5, 4);
    keep = x64_jcc(a, X64_CC_BE); /* rho_y not above rho_x, or NaN */
    x64_movaps(a, 4, 5);
    x64_patch(a, keep, a->pos);
    emit_footprint_lod(a);
}

/* dst = texel_floor of xmm x's float, as gfx3d_texture.c floors a coordinate. Uses xmm6. */
static void
emit_floor(x64_t *a, int x, int dst)
{
    size_t big;
    size_t low;
    size_t whole;
    size_t done[3];

    x64_ucomiss_mem(a, x, frame(C_TEXEL));
    big = x64_jcc(a, X64_CC_AE); /* at the limit or beyond */
    x64_ucomiss_mem(a, x, frame(C_TEXEL + 4));
    low = x64_jcc(a, X64_CC_BE); /* at the negative limit or below, or NaN */
    x64_cvttss2si(a, dst, x);
    x64_cvtsi2ss(a, 6, dst);
    x64_ucomiss(a, 6, x);
    whole = x64_jcc(a, X64_CC_BE);
    x64_alu_ri(a, X64_SUB, 0, dst, 1); /* truncated up, towards 0 */
    x64_patch(a, whole, a->pos);
    done[0] = x64_jmp(a);
    x64_patch(a, big, a->pos);
    x64_mov_ri32(a, dst, GFX3D_TEXEL_LIMIT);
    done[1] = x64_jmp(a);
    x64_patch(a, low, a->pos);
    x64_mov_ri32(a, dst, 0);
    x64_ucomiss(a, X_ZERO, x);
    done[2] = x64_jcc(a, X64_CC_BE); /* NaN stays 0 */
    x64_mov_ri32(a, dst, (uint32_t) -GFX3D_TEXEL_LIMIT);
    for (int k = 0; k < 3; k++)
        x64_patch(a, done[k], a->pos);
}

/* dst = texel_fraction(xmm x, u, one): the fraction of a texel x lies beyond texel u, in units of 1 / one. Uses
   xmm6, xmm7 and r11. */
static void
emit_fraction(x64_t *a, int x, int u, float one, int dst)
{
    size_t none[2];

    x64_cvtsi2ss(a, 6, u);
    x64_movaps(a, 7, x);
    x64_subss(a, 7, 6);
    x64_mov_ri32(a, dst, 0);
    x64_ucomiss(a, 7, X_ZERO);
    none[0] = x64_jcc(a, X64_CC_BE); /* at or below 0, or NaN */
    x64_ucomiss_mem(a, 7, frame(ONE));
    none[1] = x64_jcc(a, X64_CC_AE);
    x64_load_float(a, 6, one, X64_R11);
    x64_mulss(a, 7, 6);
    x64_cvttss2si(a, dst, 7);
    x64_patch(a, none[0], a->pos);
    x64_patch(a, none[1], a->pos);
}

/* r11 = the double d, xmm x = it. */
static void
emit_double(x64_t *a, int x, double d)
{
    uint64_t bits;

    memcpy(&bits, &d, 8);
    x64_mov_ri64(a, X64_R11, bits);
    x64_movd_to_xmm(a, 1, x, X64_R11);
}

/* dst = the cell of GFX3D_FILTER_RULE_CELLS of xmm x's float c: linear_cell(c) with weight_bits bits, its weight
   stored at the frame offset weight, when linear; else nearest_cell(c). Within the limits m = floor(c * 2^k + 0.5) is
   exact in doubles. Uses r11, xmm6 and xmm7. */
static void
emit_cell(x64_t *a, int x, unsigned int bits, int linear, int dst, int32_t weight)
{
    size_t big;
    size_t small;
    size_t whole;
    size_t done[3];

    if (linear) {
        x64_mov_ri32(a, X64_R11, 0);
        x64_store(a, 32, frame(weight), X64_R11);
    }
    x64_ucomiss_mem(a, x, frame(C_TEXEL));
    big = x64_jcc(a, X64_CC_A); /* above the limit */
    x64_ucomiss_mem(a, x, frame(C_TEXEL + 4));
    small = x64_jcc(a, X64_CC_B); /* below the negative limit, or NaN */
    x64_cvtss2sd(a, 6, x);
    emit_double(a, 7, linear ? (double) (4096 << bits) : 65536.0);
    x64_sse_rr(a, X64_SD, 0, 0x59, 6, 7); /* mulsd */
    emit_double(a, 7, 0.5);
    x64_sse_rr(a, X64_SD, 0, 0x58, 6, 7); /* addsd */
    x64_cvttsd2si64(a, dst, 6);
    x64_sse_rr(a, X64_SD, 1, 0x2a, 7, dst); /* cvtsi2sd */
    x64_sse_rr(a, X64_PD, 0, 0x2e, 7, 6);   /* ucomisd */
    whole = x64_jcc(a, X64_CC_BE);
    x64_alu_ri(a, X64_SUB, 1, dst, 1); /* truncated up, towards 0 */
    x64_patch(a, whole, a->pos);
    if (linear) { /* m = ((that + 4095) >> 12) - 1, the cell below an edge */
        x64_alu_ri(a, X64_ADD, 1, dst, 4095);
        x64_shift_ri(a, 7, 1, dst, 12); /* sar */
        x64_alu_ri(a, X64_SUB, 1, dst, 1);
        x64_mov_rr(a, 0, X64_R11, dst);
        x64_alu_ri(a, X64_AND, 0, X64_R11, (int32_t) ((1u << bits) - 1));
        x64_shl(a, 0, X64_R11, (uint8_t) (8 - bits));
        x64_store(a, 32, frame(weight), X64_R11);
        x64_shift_ri(a, 7, 1, dst, (uint8_t) bits);
    } else { /* (fixed - ((fixed + 2^20 - 1) >> 20)) >> 16 */
        x64_mov_rr(a, 1, X64_R11, dst);
        x64_alu_ri(a, X64_ADD, 1, X64_R11, (1 << 20) - 1);
        x64_shift_ri(a, 7, 1, X64_R11, 20);
        x64_alu_rr(a, X64_SUB, 1, dst, X64_R11);
        x64_shift_ri(a, 7, 1, dst, 16);
    }
    done[0] = x64_jmp(a);
    x64_patch(a, big, a->pos);
    x64_mov_ri32(a, dst, GFX3D_TEXEL_LIMIT);
    done[1] = x64_jmp(a);
    x64_patch(a, small, a->pos);
    x64_mov_ri32(a, dst, 0);
    x64_ucomiss(a, x, X_ZERO);
    done[2] = x64_jcc(a, X64_CC_P); /* NaN is 0 */
    x64_mov_ri32(a, dst, (uint32_t) -GFX3D_TEXEL_LIMIT);
    for (int k = 0; k < 3; k++)
        x64_patch(a, done[k], a->pos);
}

/* reg = wrap_coord(reg, n, mode), n at field of the level's entry in rdi; under the border wrap reg stays, for
   emit_border to test. Uses r11. */
static void
emit_wrap(x64_t *a, int reg, int32_t field, gfx3d_wrap_t mode)
{
    const x64_mem_t n = x64_at(X64_RDI, field);

    if (mode == GFX3D_WRAP_BORDER)
        return;
    x64_load(a, 32, X64_R11, n);
    switch (mode) {
        case GFX3D_WRAP_CLAMP:
            x64_alu_ri(a, X64_SUB, 0, X64_R11, 1);
            x64_alu_rr(a, X64_CMP, 0, reg, X64_R11);
            x64_cmov(a, X64_CC_G, 0, reg, X64_R11);
            x64_mov_ri32(a, X64_R11, 0);
            x64_alu_ri(a, X64_CMP, 0, reg, 0);
            x64_cmov(a, X64_CC_L, 0, reg, X64_R11);
            break;
        case GFX3D_WRAP_MIRROR:
            x64_lea(a, X64_R11, x64_at_index(X64_R11, X64_R11, 0, -1)); /* 2n - 1 */
            x64_alu_rr(a, X64_AND, 0, reg, X64_R11);
            x64_alu_rr(a, X64_SUB, 0, X64_R11, reg);
            x64_alu_rm(a, X64_CMP, 0, reg, n);
            x64_cmov(a, X64_CC_AE, 0, reg, X64_R11);
            break;
        default:
            x64_alu_ri(a, X64_SUB, 0, X64_R11, 1);
            x64_alu_rr(a, X64_AND, 0, reg, X64_R11);
            break;
    }
}

/* edx = the bytes at [r10 + rdx], little-endian. Uses r11. */
static void
emit_load(x64_t *a, unsigned int bytes)
{
    const x64_mem_t at = x64_at_index(X64_R10, X64_RDX, 0, 0);

    if (bytes == 3) {
        x64_load(a, 16, X64_R11, at);
        x64_load(a, 8, X64_RDX, x64_at_index(X64_R10, X64_RDX, 0, 2));
        x64_shl(a, 0, X64_RDX, 16);
        x64_alu_rr(a, X64_OR, 0, X64_RDX, X64_R11);
    } else
        x64_load(a, bytes * 8, X64_RDX, at);
}

/* A texel the first key discards: eax = 0; one it keeps: r9 = 0, as not every texel was keyed. The key compares the
   index in edx of an indexed format keyed on it (gfx3d_texture_keys_index), else eax's colour, which is the one
   stored: gfx3d_jit_covered leaves opaque keyed textures to the interpreter. Uses ecx and r10. */
static void
emit_key(x64_t *a, const gfx3d_texture_t *tex)
{
    size_t kept;
    size_t done;
    int    fails;

    x64_mov_rr(a, 0, X64_R10, X64_RAX);
    if (gfx3d_texture_keys_index(tex))
        x64_mov_rr(a, 0, X64_RAX, X64_RDX);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) tex->key[0].mask);
    x64_mov_ri32(a, X64_RCX, tex->key[0].key & tex->key[0].mask);
    fails = x64jit_compare_fail(a, tex->key[0].func, &kept);
    x64_mov_ri32(a, X64_R10, 0);
    if (fails) {
        done = x64_jmp(a);
        x64_patch(a, kept, a->pos);
        x64_mov_ri32(a, X64_R9, 0);
        x64_patch(a, done, a->pos);
    }
    x64_mov_rr(a, 0, X64_RAX, X64_R10);
}

/* A jump, added to jumps, taken when reg lies outside 0 to n - 1, n at field of the level's entry in rdi, under
   the border wrap. */
static void
emit_border(x64_t *a, int reg, int32_t field, gfx3d_wrap_t mode, size_t jumps[2], int *count)
{
    if (mode != GFX3D_WRAP_BORDER)
        return;
    x64_alu_rm(a, X64_CMP, 0, reg, x64_at(X64_RDI, field));
    jumps[(*count)++] = x64_jcc(a, X64_CC_AE); /* unsigned: below 0 too */
}

/* eax = the texel (eax, ecx) of stage i's level whose entry is in rdi, wrapped, read, decoded and keyed as
   fetch_wrapped does, 0 when keyed, the border colour outside the map under the border wrap. Uses rcx, rdx, r8,
   r10 and r11. */
/* edx = the address of texel (eax, ecx) of bpp bytes in a level of a texture with levels stored in tiles, as
   gfx3d_address finds it in a buffer of the level's bands of tiles; a level in rows reads as bands of one row
   (gfx3d_jit_level_tiles). Uses eax and ecx. */
static void
emit_tiled_address(x64_t *a, const gfx3d_texture_t *tex, unsigned int bpp)
{
    x64_mov_rr(a, 0, X64_RDX, X64_RCX);
    x64_alu_rm(a, X64_AND, 0, X64_RDX, x64_at(X64_RDI, ENTRY_TILE_ROWS)); /* the row in its band */
    x64_alu_rr(a, X64_XOR, 0, X64_RCX, X64_RDX);                          /* the band's first row */
    x64_imul_rm(a, 0, X64_RCX, x64_at(X64_RDI, ENTRY_PITCH));
    if (bpp > 1) {
        x64_imul_rri(a, 0, X64_RCX, X64_RCX, (int32_t) bpp);
        x64_imul_rri(a, 0, X64_RAX, X64_RAX, (int32_t) bpp); /* the byte across the level */
    }
    x64_shl(a, 0, X64_RDX, (uint8_t) tex->log2_tile_width);
    x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RDX);
    x64_mov_rr(a, 0, X64_RDX, X64_RAX);
    x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) ((1u << tex->log2_tile_width) - 1)); /* the byte across its tile */
    x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RDX);
    x64_shr(a, 0, X64_RAX, (uint8_t) tex->log2_tile_width); /* the tile across the band */
    x64_imul_rm(a, 0, X64_RAX, x64_at(X64_RDI, ENTRY_TILE_STEP));
    x64_mov_rr(a, 0, X64_RDX, X64_RAX);
    x64_alu_rr(a, X64_ADD, 0, X64_RDX, X64_RCX);
    x64_alu_rm(a, X64_ADD, 0, X64_RDX, x64_at(X64_RDI, ENTRY_OFFSET));
}

static void
emit_tap(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, uint64_t decode_table)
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

    emit_wrap(a, X64_RAX, ENTRY_WRAP_S, tex->wrap_s);
    emit_wrap(a, X64_RCX, ENTRY_WRAP_T, tex->wrap_t);
    emit_border(a, X64_RAX, ENTRY_WRAP_S, tex->wrap_s, border, &borders);
    emit_border(a, X64_RCX, ENTRY_WRAP_T, tex->wrap_t, border, &borders);

    /* edx = the texel's address; in rows or an order, ecx its index in the level */
    if (tex->tiled_levels)
        emit_tiled_address(a, tex, bpp);
    else {
        if (tex->order) { /* order[level].u[u] ^ order[level].v[v] */
            x64_load(a, 64, X64_R11, frame(ORDER + 8 * i));
            x64_load(a, 32, X64_R8, x64_at(X64_RDI, ENTRY_LEVEL));
            x64_imul_rri(a, 1, X64_R8, X64_R8, (int32_t) sizeof(gfx3d_texel_order_t));
            x64_alu_rr(a, X64_ADD, 1, X64_R11, X64_R8);
            x64_load(a, 64, X64_R8, x64_at(X64_R11, offsetof(gfx3d_texel_order_t, u)));
            x64_load(a, 32, X64_RDX, x64_at_index(X64_R8, X64_RAX, 2, 0));
            x64_load(a, 64, X64_R8, x64_at(X64_R11, offsetof(gfx3d_texel_order_t, v)));
            x64_load(a, 32, X64_RCX, x64_at_index(X64_R8, X64_RCX, 2, 0));
            x64_alu_rr(a, X64_XOR, 0, X64_RCX, X64_RDX);
        } else {
            x64_imul_rm(a, 0, X64_RCX, x64_at(X64_RDI, ENTRY_PITCH));
            x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RAX);
        }
        x64_mov_rr(a, 0, X64_RDX, X64_RCX);
        if (ci4)
            x64_shr(a, 0, X64_RDX, 1);
        else if (bpp > 1)
            x64_imul_rri(a, 0, X64_RDX, X64_RDX, (int32_t) bpp);
        x64_alu_rm(a, X64_ADD, 0, X64_RDX, x64_at(X64_RDI, ENTRY_OFFSET));
    }

    /* edx = the raw texel, 0 outside the memory */
    x64_load(a, 32, X64_R11, frame(TEXMEM + 16 * i + 8));
    x64_alu_rr(a, X64_CMP, 0, X64_RDX, X64_R11);
    outside[0] = x64_jcc(a, X64_CC_AE);
    x64_alu_rr(a, X64_SUB, 0, X64_R11, X64_RDX);
    x64_alu_ri(a, X64_CMP, 0, X64_R11, (int32_t) bytes);
    outside[1] = x64_jcc(a, X64_CC_B);
    x64_load(a, 64, X64_R10, frame(TEXMEM + 16 * i));
    emit_load(a, bytes);
    read = x64_jmp(a);
    x64_patch(a, outside[0], a->pos);
    x64_patch(a, outside[1], a->pos);
    x64_mov_ri32(a, X64_RDX, 0);
    x64_patch(a, read, a->pos);
    if (ci4) {
        x64_mov_rr(a, 0, X64_R11, X64_RCX);
        x64_alu_ri(a, X64_AND, 0, X64_R11, 1);
        even = x64_jcc(a, X64_CC_E);
        x64_shr(a, 0, X64_RDX, 4);
        x64_patch(a, even, a->pos);
        x64_alu_ri(a, X64_AND, 0, X64_RDX, 0xf);
    } else if (tex->format == GFX3D_FMT_CI8) {
        x64_shr(a, 0, X64_RDX, tex->index_shift);
        x64_alu_ri(a, X64_AND, 0, X64_RDX, tex->index_mask);
        x64_alu_ri(a, X64_OR, 0, X64_RDX, tex->index_base);
    }

    /* eax = the texel as ARGB8888 */
    switch (decode) {
        case GFX3D_JIT_DECODE_PALETTE:
            x64_load(a, 64, X64_R11, frame(PALETTE + 8 * i));
            x64_load(a, 32, X64_RAX, x64_at_index(X64_R11, X64_RDX, 2, 0));
            break;
        case GFX3D_JIT_DECODE_TABLE:
            x64_mov_ri64(a, X64_R11, decode_table);
            x64_load(a, 32, X64_RAX, x64_at_index(X64_R11, X64_RDX, 2, 0));
            break;
        case GFX3D_JIT_DECODE_RGB888:
            x64_mov_rr(a, 0, X64_RAX, X64_RDX);
            x64_alu_ri(a, X64_OR, 0, X64_RAX, (int32_t) 0xff000000u);
            break;
        default:
            x64_mov_rr(a, 0, X64_RAX, X64_RDX);
            x64jit_unpack(a, &layout, X64_RAX);
            break;
    }
    if ((decode != GFX3D_JIT_DECODE_TABLE) && (mask != 0xffffffff))
        x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) mask);
    if ((decode != GFX3D_JIT_DECODE_TABLE) && tex->opaque)
        x64_alu_ri(a, X64_OR, 0, X64_RAX, (int32_t) 0xff000000u);
    if (gfx3d_texture_keyed(tex))
        emit_key(a, tex);
    if (!borders)
        return;
    done = x64_jmp(a);
    for (int k = 0; k < borders; k++)
        x64_patch(a, border[k], a->pos);
    x64_mov_ri32(a, X64_RAX, tex->border_color);
    if (gfx3d_texture_keyed(tex))
        x64_mov_ri32(a, X64_R9, 0); /* a texel the key keeps */
    x64_patch(a, done, a->pos);
}

/* xmm w = the words (256 - f, f) in each dword, f the fraction at the frame offset at. Uses ecx and edx. */
static void
emit_weights(x64_t *a, int32_t at, int w)
{
    x64_load(a, 32, X64_RCX, frame(at));
    x64_mov_ri32(a, X64_RDX, 256);
    x64_alu_rr(a, X64_SUB, 0, X64_RDX, X64_RCX);
    x64_shl(a, 0, X64_RCX, 16);
    x64_alu_rr(a, X64_OR, 0, X64_RCX, X64_RDX);
    x64_movd_to_xmm(a, 0, w, X64_RCX);
    x64_pshufd(a, w, w, 0);
}

/* The low dword of xmm x = lerp_argb of the ARGB8888 in x and y by the weights in xmm w, or lerp_rounded where
   rounded. */
static void
emit_lerp(x64_t *a, int x, int y, int w, int rounded)
{
    x64_pop_rr(a, X64_PUNPCKLBW, x, y);
    x64_pop_rr(a, X64_PUNPCKLBW, x, X_ZERO);
    x64_pop_rr(a, X64_PMADDWD, x, w);
    if (rounded)
        x64_pop_rm(a, X64_PADDD, x, frame(C_LERP));
    x64_sse_shift(a, 0x72, 2, x, 8);
    x64_pop_rr(a, X64_PACKSSDW, x, x);
    x64_pop_rr(a, X64_PACKUSWB, x, x);
}

/* eax = the four texels at TAPS lerped across by SPOT's fraction of u, then down by that of v, each lerp rounded
   where rounded. Uses ecx, edx and xmm4-xmm7. */
static void
emit_bilerp(x64_t *a, int rounded)
{
    emit_weights(a, SPOT + 8, 6);
    x64_movd_load(a, 4, frame(TAPS));
    x64_movd_load(a, 5, frame(TAPS + 4));
    emit_lerp(a, 4, 5, 6, rounded);
    x64_movd_load(a, 5, frame(TAPS + 8));
    x64_movd_load(a, 7, frame(TAPS + 12));
    emit_lerp(a, 5, 7, 6, rounded);
    emit_weights(a, SPOT + 12, 6);
    emit_lerp(a, 4, 5, 6, rounded);
    x64_movd_from_xmm(a, X64_RAX, 4);
}

/* eax = weigh_argb of the four texels at TAPS by SPOT's fractions of bits bits. Uses ecx, edx, r8, r10, r11 and
   xmm4-xmm7. */
static void
emit_weigh(x64_t *a, unsigned int bits)
{
    const uint32_t one = 1u << bits;

    x64_load(a, 32, X64_RCX, frame(SPOT + 8));
    x64_load(a, 32, X64_RDX, frame(SPOT + 12));
    x64_mov_ri32(a, X64_R8, one);
    x64_alu_rr(a, X64_SUB, 0, X64_R8, X64_RCX); /* one - fx */
    x64_mov_ri32(a, X64_R10, one);
    x64_alu_rr(a, X64_SUB, 0, X64_R10, X64_RDX); /* one - fy */
    x64_mov_rr(a, 0, X64_RAX, X64_R8);
    x64_imul_rr(a, 0, X64_RAX, X64_R10);
    x64_mov_rr(a, 0, X64_R11, X64_RCX);
    x64_imul_rr(a, 0, X64_R11, X64_R10);
    x64_shl(a, 0, X64_R11, 16);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_R11);
    x64_movd_to_xmm(a, 0, 6, X64_RAX);
    x64_pshufd(a, 6, 6, 0);
    x64_mov_rr(a, 0, X64_RAX, X64_R8);
    x64_imul_rr(a, 0, X64_RAX, X64_RDX);
    x64_imul_rr(a, 0, X64_RCX, X64_RDX);
    x64_shl(a, 0, X64_RCX, 16);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pshufd(a, 7, 7, 0);

    x64_movd_load(a, 4, frame(TAPS));
    x64_movd_load(a, 5, frame(TAPS + 4));
    x64_pop_rr(a, X64_PUNPCKLBW, 4, 5);
    x64_pop_rr(a, X64_PUNPCKLBW, 4, X_ZERO);
    x64_pop_rr(a, X64_PMADDWD, 4, 6);
    x64_movd_load(a, 5, frame(TAPS + 8));
    x64_movd_load(a, 6, frame(TAPS + 12));
    x64_pop_rr(a, X64_PUNPCKLBW, 5, 6);
    x64_pop_rr(a, X64_PUNPCKLBW, 5, X_ZERO);
    x64_pop_rr(a, X64_PMADDWD, 5, 7);
    x64_pop_rr(a, X64_PADDD, 4, 5);
    x64_sse_shift(a, 0x72, 2, 4, (uint8_t) (2 * bits));
    x64_pop_rr(a, X64_PACKSSDW, 4, 4);
    x64_pop_rr(a, X64_PACKUSWB, 4, 4);
    x64_movd_from_xmm(a, X64_RAX, 4);
}

/* eax = stage i's level whose entry is in rdi sampled at (xmm9, xmm11) with the filter, as sample_level samples
   it. Uses rcx, rdx, r8, r10, r11 and xmm4-xmm7. */
static void
emit_level(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, gfx3d_filter_t filter, uint64_t decode_table)
{
    const int          cells = tex->filter_rule == GFX3D_FILTER_RULE_CELLS;
    const unsigned int bits  = tex->weight_bits;
    const float        one   = (!cells && bits) ? (float) (1u << bits) : 256.0f;

    x64_movaps(a, 4, X_T2);
    x64_sse_rm(a, X64_SS, 0, 0x59, 4, x64_at(X64_RDI, ENTRY_SCALE_S)); /* mulss */
    x64_movaps(a, 5, X_T3);
    x64_sse_rm(a, X64_SS, 0, 0x59, 5, x64_at(X64_RDI, ENTRY_SCALE_T));
    if (tex->texel_offset != 0.0f) { /* level_texels' offset, an add after the multiply */
        x64_load_float(a, 6, tex->texel_offset, X64_R11);
        x64_sse_rr(a, X64_SS, 0, 0x58, 4, 6); /* addss */
        x64_sse_rr(a, X64_SS, 0, 0x58, 5, 6);
    }
    if (filter == GFX3D_FILTER_NEAREST) {
        if (cells) {
            emit_cell(a, 4, 0, 0, X64_RAX, 0);
            emit_cell(a, 5, 0, 0, X64_RCX, 0);
        } else {
            emit_floor(a, 4, X64_RAX);
            emit_floor(a, 5, X64_RCX);
        }
        emit_tap(a, tex, i, decode_table);
        return;
    }

    /* bilinear: the texel at u - 0.5, v - 0.5, the three after it, and the fractions towards them */
    x64_sse_rm(a, X64_SS, 0, 0x5c, 4, frame(C_TEXEL + 8)); /* subss 0.5 */
    x64_sse_rm(a, X64_SS, 0, 0x5c, 5, frame(C_TEXEL + 8));
    if (cells && bits && (bits < 8)) { /* the cells of linear_cell, their weights quantized */
        emit_cell(a, 4, bits, 1, X64_RAX, SPOT + 8);
        x64_store(a, 32, frame(SPOT), X64_RAX);
        emit_cell(a, 5, bits, 1, X64_RAX, SPOT + 12);
        x64_store(a, 32, frame(SPOT + 4), X64_RAX);
    } else {
        emit_floor(a, 4, X64_RAX);
        x64_store(a, 32, frame(SPOT), X64_RAX);
        emit_fraction(a, 4, X64_RAX, one, X64_RCX);
        x64_store(a, 32, frame(SPOT + 8), X64_RCX);
        emit_floor(a, 5, X64_RAX);
        x64_store(a, 32, frame(SPOT + 4), X64_RAX);
        emit_fraction(a, 5, X64_RAX, one, X64_RCX);
        x64_store(a, 32, frame(SPOT + 12), X64_RCX);
    }
    for (int k = 0; k < 4; k++) {
        x64_load(a, 32, X64_RAX, frame(SPOT));
        if (k & 1)
            x64_alu_ri(a, X64_ADD, 0, X64_RAX, 1);
        x64_load(a, 32, X64_RCX, frame(SPOT + 4));
        if (k & 2)
            x64_alu_ri(a, X64_ADD, 0, X64_RCX, 1);
        emit_tap(a, tex, i, decode_table);
        x64_store(a, 32, frame(TAPS + 4 * k), X64_RAX);
    }
    if (cells)
        emit_bilerp(a, 1);
    else if (bits)
        emit_weigh(a, bits);
    else
        emit_bilerp(a, 0);
}

/* eax = lerp_argb of the ARGB8888 in eax and at the frame offset first, first's at the weight 256 - f, by the
   weights in xmm6; rounded, as gfx3d_sample_texture blends two levels, under GFX3D_FILTER_RULE_CELLS. Uses xmm4 and
   xmm5. */
static void
emit_blend_levels(x64_t *a, const gfx3d_texture_t *tex, int32_t first)
{
    x64_movd_load(a, 4, frame(first));
    x64_movd_to_xmm(a, 0, 5, X64_RAX);
    emit_lerp(a, 4, 5, 6, tex->filter_rule == GFX3D_FILTER_RULE_CELLS);
    x64_movd_from_xmm(a, X64_RAX, 4);
}

/* rdi = the entry of the level the frame offset at holds in the level table at levels. Uses r11. */
static void
emit_entry(x64_t *a, uint64_t levels, int32_t at)
{
    x64_load(a, 32, X64_RDI, frame(at));
    x64_imul_rri(a, 1, X64_RDI, X64_RDI, ENTRY_SIZE);
    x64_mov_ri64(a, X64_R11, levels);
    x64_alu_rr(a, X64_ADD, 1, X64_RDI, X64_R11);
}

/* eax = stage i sampled as its fixed level of detail plans it. */
static void
emit_fixed(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, const gfx3d_texture_plan_t *plan,
           const x64jit_stage_tables_t *tables)
{
    x64_mov_ri64(a, X64_RDI, tables->levels + ENTRY_SIZE * plan->level[0]);
    emit_level(a, tex, i, plan->filter, tables->decode);
    if (plan->levels == 1)
        return;
    x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
    x64_mov_ri64(a, X64_RDI, tables->levels + ENTRY_SIZE * plan->level[1]);
    emit_level(a, tex, i, plan->filter, tables->decode);
    x64_mov_ri32(a, X64_RCX, (plan->fraction << 16) | (256 - plan->fraction));
    x64_movd_to_xmm(a, 0, 6, X64_RCX);
    x64_pshufd(a, 6, 6, 0);
    emit_blend_levels(a, tex, IN_TEXEL(i));
}

/* IN_LEVEL and IN_FRACTION of stage i = gfx3d_texture_detail's of the positive biased level of detail in xmm4: within
   the levels, its whole and 256ths. Uses rax, rcx, r11, xmm5 and xmm6. */
static void
emit_detail(x64_t *a, const gfx3d_texture_t *tex, unsigned int i)
{
    if (tex->mip_filter == GFX3D_MIP_NONE)
        x64_pop_rr(a, X64_PXOR, 6, 6);
    else {
        x64_movaps(a, 6, 4);
        x64_load_float(a, 5, (float) gfx3d_last_level(tex), X64_R11);
        x64_minss(a, 6, 5);
    }
    x64_cvttss2si(a, X64_RAX, 6);
    x64_store(a, 32, frame(IN_LEVEL(i)), X64_RAX);
    x64_cvtsi2ss(a, 5, X64_RAX);
    x64_subss(a, 6, 5);
    x64_load_float(a, 5, 256.0f, X64_R11);
    x64_mulss(a, 6, 5);
    x64_cvttss2si(a, X64_RCX, 6);
    x64_store(a, 32, frame(IN_FRACTION(i)), X64_RCX);
}

/* eax = stage i sampled with the minification filter at the positive level of detail in xmm4, biased, planned as
   gfx3d_texture_plan plans it; IN_LEVEL and IN_FRACTION those gfx3d_texture_detail gives. Uses rcx, rdx, rdi,
   r8, r10, r11, xmm4-xmm7 and PLAN. */
static void
emit_minified(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, const x64jit_stage_tables_t *tables)
{
    const unsigned int last = gfx3d_last_level(tex);
    const int          two  = (tex->mip_filter == GFX3D_MIP_LINEAR) && last;
    size_t             one;

    /* IN_LEVEL and IN_FRACTION, eax the first's; xmm4 the level of detail within the levels */
    emit_detail(a, tex, i);
    if (tex->mip_filter != GFX3D_MIP_NONE) {
        x64_load_float(a, 5, (float) last, X64_R11);
        x64_minss(a, 4, 5);
    }

    /* PLAN = the first level's: the nearest, the one below, or the one below and its next */
    if ((tex->mip_filter == GFX3D_MIP_NEAREST) || (tex->mip_filter == GFX3D_MIP_FLOOR)) {
        if (tex->mip_filter == GFX3D_MIP_NEAREST)
            x64_sse_rm(a, X64_SS, 0, 0x58, 4, frame(C_TEXEL + 8)); /* addss 0.5 */
        x64_cvttss2si(a, X64_RAX, 4);
    } else if (tex->mip_filter == GFX3D_MIP_NONE)
        x64_mov_ri32(a, X64_RAX, 0);
    x64_store(a, 32, frame(PLAN), X64_RAX);
    if (two) {
        /* PLAN + 4 = the next level, PLAN + 8 whether there is one */
        x64_lea(a, X64_RCX, x64_at(X64_RAX, 1));
        x64_store(a, 32, frame(PLAN + 4), X64_RCX);
        x64_mov_ri32(a, X64_RCX, 0);
        x64_mov_ri32(a, X64_RDX, 1);
        x64_alu_ri(a, X64_CMP, 0, X64_RAX, (int32_t) last);
        x64_cmov(a, X64_CC_B, 0, X64_RCX, X64_RDX);
        x64_store(a, 32, frame(PLAN + 8), X64_RCX);
    }

    if (tex->min_filter == GFX3D_FILTER_DISCARD)
        return;
    emit_entry(a, tables->levels, PLAN);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    if (!two)
        return;
    x64_load(a, 32, X64_RCX, frame(PLAN + 8));
    x64_alu_rr(a, X64_OR, 0, X64_RCX, X64_RCX);
    one = x64_jcc(a, X64_CC_E);
    x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
    emit_entry(a, tables->levels, PLAN + 4);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    emit_weights(a, IN_FRACTION(i), 6);
    emit_blend_levels(a, tex, IN_TEXEL(i));
    x64_patch(a, one, a->pos);
}

/* xmm4 = stage i's level of detail before its bias under GFX3D_LOD_TRIANGLE_W, as texture_lod takes it: the
   triangle's, its texture's lod in the call's state, plus w_lod of the pixel's w. w_lod is taken from w as a double,
   normal for every w a float has: its exponent and the top 3 bits of its mantissa. Uses rax, rcx, rdx, r11, xmm5-xmm7
   and TAPS. */
static void
emit_w_lod(x64_t *a, unsigned int i)
{
    const int32_t texture = (int32_t) (offsetof(gfx3d_state_t, texture) + i * sizeof(gfx3d_texture_t));
    size_t        none[2];

    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_STATE)));
    x64_movss_load(a, 4, x64_at(X64_RAX, texture + (int32_t) offsetof(gfx3d_texture_t, lod)));
    emit_coordinate(a, i, 2, 6);
    x64_pop_rr(a, X64_PXOR, 5, 5);
    x64_ucomiss(a, 6, X_ZERO);
    none[0] = x64_jcc(a, X64_CC_BE); /* not positive, or NaN */
    x64_cvtss2sd(a, 7, 6);
    x64_sse_rr(a, X64_PD, 1, 0x7e, 7, X64_RAX); /* movq rax, xmm7 */
    x64_mov_rr(a, 1, X64_RCX, X64_RAX);
    x64_shr(a, 1, X64_RCX, 52); /* the exponent, the sign clear */
    x64_alu_ri(a, X64_CMP, 0, X64_RCX, 0x7ff);
    none[1] = x64_jcc(a, X64_CC_E); /* infinite */
    x64_shr(a, 1, X64_RAX, 49);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, 7);
    x64_mov_ri64(a, X64_R11, (uint64_t) (uintptr_t) gfx3d_w_sixteenths);
    x64_load(a, 8, X64_RDX, x64_at_index(X64_R11, X64_RAX, 0, 0));
    x64_mov_ri32(a, X64_RAX, 1023); /* (1 - e) 16ths less the mantissa's, e = exponent - 1022 */
    x64_alu_rr(a, X64_SUB, 0, X64_RAX, X64_RCX);
    x64_shl(a, 0, X64_RAX, 4);
    x64_alu_rr(a, X64_SUB, 0, X64_RAX, X64_RDX);
    x64_cvtsi2ss(a, 5, X64_RAX);
    x64_load_float(a, 6, 1.0f / 16.0f, X64_R11);
    x64_mulss(a, 5, 6); /* exact: a power of two */
    x64_patch(a, none[0], a->pos);
    x64_patch(a, none[1], a->pos);
    x64_addss(a, 4, 5);
}

/* eax = stage i sampled with the minification filter at the positive biased level of detail in xmm4, planned as
   triangle_w_plan plans it: the level its whole lies in (GFX3D_MIP_LINEAR) or the one above, no further than two
   short of the last under a bilinear minification, blended with the next by 16ths of a level. Uses rcx, rdx, rdi, r8,
   r10, r11, xmm4-xmm7 and PLAN. */
static void
emit_minified_w(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, const x64jit_stage_tables_t *tables)
{
    const unsigned int top    = gfx3d_last_level(tex);
    const unsigned int last   = ((tex->min_filter == GFX3D_FILTER_LINEAR) && (top >= 2)) ? (top - 2) : top;
    const int          linear = tex->mip_filter == GFX3D_MIP_LINEAR;
    size_t             one;
    size_t             whole;

    emit_detail(a, tex, i);
    x64_mov_ri32(a, X64_RAX, 0);
    if (tex->mip_filter != GFX3D_MIP_NONE) {
        x64_load_float(a, 5, (float) top, X64_R11);
        x64_minss(a, 4, 5);
        x64_cvttss2si(a, X64_RAX, 4); /* positive: the floor */
        if (!linear) {                /* the ceiling */
            x64_cvtsi2ss(a, 5, X64_RAX);
            x64_ucomiss(a, 5, 4);
            whole = x64_jcc(a, X64_CC_AE);
            x64_alu_ri(a, X64_ADD, 0, X64_RAX, 1);
            x64_patch(a, whole, a->pos);
        }
        x64_mov_ri32(a, X64_RCX, last);
        x64_alu_rr(a, X64_CMP, 0, X64_RAX, X64_RCX);
        x64_cmov(a, X64_CC_A, 0, X64_RAX, X64_RCX);
    }
    x64_store(a, 32, frame(PLAN), X64_RAX);
    if (linear) { /* PLAN + 4 the next level, PLAN + 8 whether there is one, PLAN + 16 its 16ths in 256ths */
        x64_lea(a, X64_RCX, x64_at(X64_RAX, 1));
        x64_store(a, 32, frame(PLAN + 4), X64_RCX);
        x64_mov_ri32(a, X64_RCX, 0);
        x64_mov_ri32(a, X64_RDX, 1);
        x64_alu_ri(a, X64_CMP, 0, X64_RAX, (int32_t) last);
        x64_cmov(a, X64_CC_B, 0, X64_RCX, X64_RDX);
        x64_store(a, 32, frame(PLAN + 8), X64_RCX);
        x64_cvtsi2ss(a, 5, X64_RAX);
        x64_movaps(a, 6, 4);
        x64_subss(a, 6, 5);
        x64_load_float(a, 5, 16.0f, X64_R11);
        x64_mulss(a, 6, 5);
        x64_cvttss2si(a, X64_RCX, 6);
        x64_shl(a, 0, X64_RCX, 4);
        x64_store(a, 32, frame(PLAN + 16), X64_RCX);
    }
    if (tex->min_filter == GFX3D_FILTER_DISCARD)
        return;
    emit_entry(a, tables->levels, PLAN);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    if (!linear)
        return;
    x64_load(a, 32, X64_RCX, frame(PLAN + 8));
    x64_alu_rr(a, X64_OR, 0, X64_RCX, X64_RCX);
    one = x64_jcc(a, X64_CC_E);
    x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
    emit_entry(a, tables->levels, PLAN + 4);
    emit_level(a, tex, i, tex->min_filter, tables->decode);
    emit_weights(a, PLAN + 16, 6);
    emit_blend_levels(a, tex, IN_TEXEL(i));
    x64_patch(a, one, a->pos);
}

/* rdi = the entry of the level gfx3d_nearest_texel samples for stage i: that of its fixed level of detail, or of the
   biased one at PLAN + 12. Uses rax, r11, xmm4 and xmm5. */
static void
emit_nearest_entry(x64_t *a, const gfx3d_texture_t *tex, uint64_t levels)
{
    size_t base;

    if (!gfx3d_stage_needs_lod(tex)) {
        x64_mov_ri64(a, X64_RDI, levels + ENTRY_SIZE * gfx3d_nearest_level(tex, 0.0f));
        return;
    }
    x64_mov_ri32(a, X64_RAX, 0);
    if (tex->mip_filter != GFX3D_MIP_NONE) {
        x64_movss_load(a, 4, frame(PLAN + 12));
        x64_ucomiss(a, 4, X_ZERO);
        base = x64_jcc(a, X64_CC_BE);
        x64_load_float(a, 5, (float) gfx3d_last_level(tex), X64_R11);
        x64_minss(a, 4, 5);
        if (tex->mip_filter != GFX3D_MIP_FLOOR)
            x64_sse_rm(a, X64_SS, 0, 0x58, 4, frame(C_TEXEL + 8)); /* addss 0.5 */
        x64_cvttss2si(a, X64_RAX, 4);
        x64_patch(a, base, a->pos);
    }
    x64_store(a, 32, frame(PLAN), X64_RAX);
    emit_entry(a, levels, PLAN);
}

/* The texel alpha mask on stage 0's texel at IN_TEXEL(0), as mask_texel_alpha: from the alpha of the texel
   gfx3d_nearest_texel samples; *skip a jump taken when the mask draws no pixel, and 1, or 0. Uses rax, rcx, rdx,
   rdi, r8, r10, r11 and xmm4-xmm7. */
static int
emit_mask(x64_t *a, const gfx3d_state_t *st, const x64jit_stage_tables_t *tables, size_t *skip)
{
    const gfx3d_texture_t         *tex  = &st->texture[0];
    const gfx3d_texel_alpha_mask_t mask = st->texel_alpha_mask;

    emit_nearest_entry(a, tex, tables->levels);
    emit_level(a, tex, 0, GFX3D_FILTER_NEAREST, tables->decode);

    /* eax = whether the nearest texel's bit is set, ecx the alpha the texel takes */
    x64_shr(a, 0, X64_RAX, 24);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, (mask == GFX3D_TEXEL_ALPHA_MSB) ? 0x80 : 1);
    x64_load(a, 32, X64_RCX, frame(V_ITER));
    x64_shr(a, 0, X64_RCX, 24);
    x64_mov_ri32(a, X64_RDX, (mask == GFX3D_TEXEL_ALPHA_EDGE) ? 0xff : 0);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
    if (mask == GFX3D_TEXEL_ALPHA_EDGE)
        x64_cmov(a, X64_CC_NE, 0, X64_RCX, X64_RDX);
    else if (mask == GFX3D_TEXEL_ALPHA_MSB)
        x64_cmov(a, X64_CC_E, 0, X64_RCX, X64_RDX);
    else
        *skip = x64_jcc(a, X64_CC_E);
    x64_load(a, 32, X64_RAX, frame(IN_TEXEL(0)));
    x64_alu_ri(a, X64_AND, 0, X64_RAX, 0xffffff);
    x64_shl(a, 0, X64_RCX, 24);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
    x64_store(a, 32, frame(IN_TEXEL(0)), X64_RAX);
    return mask == GFX3D_TEXEL_ALPHA_CUT;
}

/* IN_TEXEL(i) = stage i's texel, sampled in the span as gfx3d_sample_stage samples it, and IN_LEVEL and
   IN_FRACTION those of a level of detail it derives; skips the jumps taken when the texel draws no pixel, their
   count returned. Uses rax, rcx, rdx, rdi, r8-r11, xmm4-xmm7, xmm9, xmm11, TAPS, SPOT and PLAN. */
size_t
x64jit_sample(x64_t *a, const gfx3d_state_t *st, unsigned int i, const x64jit_stage_tables_t *tables, size_t *skips)
{
    const gfx3d_texture_t *tex  = &st->texture[i];
    const int              keys = gfx3d_texture_keyed(tex);
    gfx3d_texture_plan_t   plan;
    size_t                 n = 0;
    size_t                 magnified;
    size_t                 done;

    gfx3d_texture_plan(tex, 0.0f, &plan);
    if (!gfx3d_stage_needs_lod(tex) && (plan.filter == GFX3D_FILTER_DISCARD)) {
        skips[n++] = x64_jmp(a);
        return n;
    }
    emit_coordinates(a, st, i);
    if (keys)
        x64_mov_ri32(a, X64_R9, 1); /* every texel keyed so far */
    if (!gfx3d_stage_needs_lod(tex))
        emit_fixed(a, tex, i, &plan, tables);
    else {
        /* minified above a level of detail of 0, else magnified at the base level */
        if (tex->lod_rule == GFX3D_LOD_TRIANGLE_W)
            emit_w_lod(a, i);
        else
            emit_lod(a, st, i);
        if (tex->lod_bias != 0.0f) {
            x64_load_float(a, 5, tex->lod_bias, X64_R11);
            x64_addss(a, 4, 5);
        }
        if (tex->min_lod != 0.0f) { /* held to at least min_lod, a NaN to it; at 0 no level of detail samples apart */
            x64_load_float(a, 5, tex->min_lod, X64_R11);
            x64_maxss(a, 4, 5);
        }
        x64_movd_from_xmm(a, X64_RAX, 4);
        x64_store(a, 32, frame(PLAN + 12), X64_RAX);
        x64_ucomiss(a, 4, X_ZERO);
        magnified = x64_jcc(a, X64_CC_BE);
        if (tex->lod_rule == GFX3D_LOD_TRIANGLE_W)
            emit_minified_w(a, tex, i, tables);
        else
            emit_minified(a, tex, i, tables);
        if (tex->min_filter == GFX3D_FILTER_DISCARD)
            skips[n++] = x64_jmp(a);
        done = x64_jmp(a);
        x64_patch(a, magnified, a->pos);
        x64_mov_ri32(a, X64_RCX, 0);
        x64_store(a, 32, frame(IN_LEVEL(i)), X64_RCX);
        x64_store(a, 32, frame(IN_FRACTION(i)), X64_RCX);
        if (tex->mag_filter == GFX3D_FILTER_DISCARD)
            skips[n++] = x64_jmp(a);
        else {
            x64_mov_ri64(a, X64_RDI, tables->levels);
            emit_level(a, tex, i, tex->mag_filter, tables->decode);
        }
        x64_patch(a, done, a->pos);
    }
    if (keys) {
        x64_alu_rr(a, X64_OR, 0, X64_R9, X64_R9);
        skips[n++] = x64_jcc(a, X64_CC_NE);
    }
    x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
    if ((i == 0) && (st->texel_alpha_mask != GFX3D_TEXEL_ALPHA_OFF))
        n += (size_t) emit_mask(a, st, tables, &skips[n]);
    if ((i == 0) && st->diffuse_texel) {
        x64_load(a, 32, X64_RAX, frame(IN_TEXEL(0)));
        x64_load(a, 32, X64_RCX, frame(V_ITER));
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xffffff);
        x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) 0xff000000u);
        x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
        x64_store(a, 32, frame(IN_TEXEL(0)), X64_RAX);
    }
    return n;
}
