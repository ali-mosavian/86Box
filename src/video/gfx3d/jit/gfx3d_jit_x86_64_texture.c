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
 *          A stage whose level of detail stays the same across a draw, a
 *          fixed one or one without mipmaps whose filters agree, is
 *          sampled in the span as gfx3d_sample_stage samples it. Its
 *          plan, the filter, levels and fraction gfx3d_texture_plan takes,
 *          is made at compile time; per pixel its coordinates are divided
 *          by w, floored as texel_floor floors them, wrapped, and its
 *          texels read as gfx3d_read_mem reads them, decoded, keyed and
 *          filtered. Other stages call gfx3d_sample_stage.
 *
 *          A coordinate floors with SSE2 alone: truncated, and one less
 *          where the truncation lies above it. A one-byte texel without a
 *          palette decodes through 256 words the compiler fills with
 *          gfx3d_decode_texel, placed before the span's code; one with a
 *          palette through the palette of the call's state, which a batch
 *          may have copied; the others as gfx3d_unpack_color, masked as
 *          gfx3d_texel_mask says. A lerp of 8-bit weights and a weighing
 *          of up to 7 fraction bits are exact in pmaddwd's signed words.
 *
 *          Based on the ATI Rage 128's x86-64 inline texture stage
 *          (src/video/rage128/vid_ati_rage128_codegen_x86_64_tex.h),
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
#include "jit/gfx3d_jit_x86_64.h"

_Static_assert(GFX3D_MAX_TEXTURES == 2, "TEXMEM and PALETTE hold two stages");
_Static_assert(offsetof(gfx3d_attr_t, tex[0]) == 36, "stage 0's coordinates are lanes 1-3 of the third vector");
_Static_assert(offsetof(gfx3d_attr_t, tex[1]) == 48, "stage 1's coordinates are lanes 0-2 of the fourth vector");

/* How a stage's texels decode in the span. */
typedef enum decode_t {
    DECODE_NONE,    /* not in the span */
    DECODE_PALETTE, /* a palette index, through the state's palette */
    DECODE_TABLE,   /* one byte, through the compiler's table */
    DECODE_RGB888,  /* three bytes, opaque */
    DECODE_LAYOUT   /* as x64jit_unpack */
} decode_t;

static int
indexed(gfx3d_format_t format)
{
    return (format == GFX3D_FMT_CI4) || (format == GFX3D_FMT_CI8);
}

/* How the texture's texels decode in the span; layout for DECODE_LAYOUT. */
static decode_t
decode_of(const gfx3d_texture_t *tex, layout_t *layout)
{
    if (indexed(tex->format))
        return tex->palette ? DECODE_PALETTE : DECODE_TABLE;
    if (gfx3d_bytes_per_pixel(tex->format) == 1)
        return DECODE_TABLE;
    if (tex->format == GFX3D_FMT_RGB888)
        return DECODE_RGB888;
    return x64jit_layout_of(tex->format, layout) ? DECODE_LAYOUT : DECODE_NONE;
}

/* Stage i is sampled in the span: its level of detail is fixed, its texels lie in rows, its format decodes, a
   bilinear weighing fits signed words, and no texel alpha mask needs the nearest texel too. */
int
x64jit_stage_inline(const gfx3d_state_t *st, unsigned int i)
{
    const gfx3d_texture_t *tex = &st->texture[i];
    gfx3d_texture_plan_t   plan;
    layout_t               layout;

    if (gfx3d_stage_needs_lod(tex) || tex->layout || (decode_of(tex, &layout) == DECODE_NONE))
        return 0;
    if ((i == 0) && (st->texel_alpha_mask != GFX3D_TEXEL_ALPHA_OFF))
        return 0;
    gfx3d_texture_plan(tex, 0.0f, &plan);
    return (plan.filter != GFX3D_FILTER_LINEAR) || (tex->weight_bits < 8);
}

/* The decode tables of the stages sampled in the span that need one, emitted where the assembler is; tables[i]
   their addresses, 0 for none. */
void
x64jit_stage_tables(x64_t *a, const gfx3d_state_t *st, uint64_t tables[GFX3D_MAX_TEXTURES])
{
    layout_t layout;

    for (unsigned int i = 0; i < GFX3D_MAX_TEXTURES; i++) {
        tables[i] = 0;
        if ((i >= st->textures) || !x64jit_stage_inline(st, i) || (decode_of(&st->texture[i], &layout) != DECODE_TABLE))
            continue;
        tables[i] = (uint64_t) (uintptr_t) (a->code + a->pos);
        for (uint32_t raw = 0; raw < 256; raw++)
            x64_u32(a, gfx3d_decode_texel(&st->texture[i], raw));
    }
}

/* For each stage sampled in the span: TEXMEM its texel memory's base and size and PALETTE its palette, from the
   call's state, and IN_LEVEL and IN_FRACTION those of its fixed level of detail; C_TEXEL. Uses rax, rcx and rdx. */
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
    for (unsigned int i = 0; i < st->textures; i++) {
        const int32_t texture = (int32_t) (offsetof(gfx3d_state_t, texture) + i * sizeof(gfx3d_texture_t));

        if (!x64jit_stage_inline(st, i))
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

        gfx3d_texture_detail(&st->texture[i], 0.0f, &level, &fraction);
        x64_mov_ri32(a, X64_RCX, level);
        x64_store(a, 32, frame(IN_LEVEL(i)), X64_RCX);
        x64_mov_ri32(a, X64_RCX, fraction);
        x64_store(a, 32, frame(IN_FRACTION(i)), X64_RCX);
    }
}

/* xmm9 = stage i's s and xmm11 its t, divided by w with perspective where w is not 0. Uses xmm4. */
static void
emit_coordinates(x64_t *a, const gfx3d_state_t *st, unsigned int i)
{
    const int v    = (i == 0) ? X_P2 : X_P3;
    const int lane = (i == 0) ? 1 : 0;
    size_t    divide;
    size_t    keep;

    x64_pshufd(a, X_T2, v, LANES(lane, lane, lane, lane));
    x64_pshufd(a, X_T3, v, LANES(lane + 1, lane + 1, lane + 1, lane + 1));
    if (!st->perspective)
        return;
    x64_pshufd(a, 4, v, LANES(lane + 2, lane + 2, lane + 2, lane + 2));
    x64_ucomiss(a, 4, X_ZERO);
    divide = x64_jcc(a, X64_CC_P); /* NaN is not 0 */
    keep   = x64_jcc(a, X64_CC_E);
    x64_patch(a, divide, a->pos);
    x64_divss(a, X_T2, 4);
    x64_divss(a, X_T3, 4);
    x64_patch(a, keep, a->pos);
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

/* reg = wrap_coord(reg, n, mode). Uses r11. */
static void
emit_wrap(x64_t *a, int reg, unsigned int n, gfx3d_wrap_t mode)
{
    switch (mode) {
        case GFX3D_WRAP_CLAMP:
            x64_mov_ri32(a, X64_R11, n - 1);
            x64_alu_ri(a, X64_CMP, 0, reg, (int32_t) n - 1);
            x64_cmov(a, X64_CC_G, 0, reg, X64_R11);
            x64_mov_ri32(a, X64_R11, 0);
            x64_alu_ri(a, X64_CMP, 0, reg, 0);
            x64_cmov(a, X64_CC_L, 0, reg, X64_R11);
            break;
        case GFX3D_WRAP_MIRROR:
            x64_alu_ri(a, X64_AND, 0, reg, (int32_t) (2 * n - 1));
            x64_mov_ri32(a, X64_R11, 2 * n - 1);
            x64_alu_rr(a, X64_SUB, 0, X64_R11, reg);
            x64_alu_ri(a, X64_CMP, 0, reg, (int32_t) n);
            x64_cmov(a, X64_CC_AE, 0, reg, X64_R11);
            break;
        default:
            x64_alu_ri(a, X64_AND, 0, reg, (int32_t) (n - 1));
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

/* A texel the key discards: eax = 0; one it keeps: r9 = 0, as not every texel was keyed. The key compares the
   index in edx of an indexed format, else eax's colour. Uses ecx and r10. */
static void
emit_key(x64_t *a, const gfx3d_texture_t *tex)
{
    size_t kept;
    size_t done;
    int    fails;

    x64_mov_rr(a, 0, X64_R10, X64_RAX);
    if (indexed(tex->format))
        x64_mov_rr(a, 0, X64_RAX, X64_RDX);
    else
        x64_alu_ri(a, X64_AND, 0, X64_RAX, 0xffffff);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) tex->key_mask);
    x64_mov_ri32(a, X64_RCX, tex->key & tex->key_mask);
    fails = x64jit_compare_fail(a, tex->key_func, &kept);
    x64_mov_ri32(a, X64_R10, 0);
    if (fails) {
        done = x64_jmp(a);
        x64_patch(a, kept, a->pos);
        x64_mov_ri32(a, X64_R9, 0);
        x64_patch(a, done, a->pos);
    }
    x64_mov_rr(a, 0, X64_RAX, X64_R10);
}

/* eax = the texel (eax, ecx) of a level of stage i, wrapped, read, decoded and keyed as fetch_wrapped does, 0 when
   keyed. Uses rcx, rdx, r8, r10 and r11. */
static void
emit_tap(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, unsigned int level, uint64_t table)
{
    const unsigned int w     = gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s);
    const unsigned int h     = gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t);
    const int          ci4   = tex->format == GFX3D_FMT_CI4;
    const unsigned int bpp   = gfx3d_bytes_per_pixel(tex->format);
    const unsigned int bytes = ci4 ? 1 : bpp;
    const uint32_t     mask  = gfx3d_texel_mask(tex);
    layout_t           layout;
    const decode_t     decode = decode_of(tex, &layout);
    size_t             outside[2];
    size_t             read;
    size_t             even;

    emit_wrap(a, X64_RAX, w, tex->wrap_s);
    emit_wrap(a, X64_RCX, h, tex->wrap_t);

    /* ecx = the texel's index in the level, edx its address */
    x64_imul_rri(a, 0, X64_RCX, X64_RCX, (int32_t) gfx3d_level_pitch(tex, level));
    x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RAX);
    x64_mov_rr(a, 0, X64_RDX, X64_RCX);
    if (ci4)
        x64_shr(a, 0, X64_RDX, 1);
    else if (bpp > 1)
        x64_imul_rri(a, 0, X64_RDX, X64_RDX, (int32_t) bpp);
    x64_alu_ri(a, X64_ADD, 0, X64_RDX, (int32_t) tex->level_offset[level]);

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
        case DECODE_PALETTE:
            x64_load(a, 64, X64_R11, frame(PALETTE + 8 * i));
            x64_load(a, 32, X64_RAX, x64_at_index(X64_R11, X64_RDX, 2, 0));
            break;
        case DECODE_TABLE:
            x64_mov_ri64(a, X64_R11, table);
            x64_load(a, 32, X64_RAX, x64_at_index(X64_R11, X64_RDX, 2, 0));
            break;
        case DECODE_RGB888:
            x64_mov_rr(a, 0, X64_RAX, X64_RDX);
            x64_alu_ri(a, X64_OR, 0, X64_RAX, (int32_t) 0xff000000u);
            break;
        default:
            x64_mov_rr(a, 0, X64_RAX, X64_RDX);
            x64jit_unpack(a, &layout, X64_RAX);
            break;
    }
    if ((decode != DECODE_TABLE) && (mask != 0xffffffff))
        x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) mask);
    if (tex->key_func != GFX3D_CMP_NEVER)
        emit_key(a, tex);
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

/* The low dword of xmm x = lerp_argb of the ARGB8888 in x and y by the weights in xmm w. */
static void
emit_lerp(x64_t *a, int x, int y, int w)
{
    x64_pop_rr(a, X64_PUNPCKLBW, x, y);
    x64_pop_rr(a, X64_PUNPCKLBW, x, X_ZERO);
    x64_pop_rr(a, X64_PMADDWD, x, w);
    x64_sse_shift(a, 0x72, 2, x, 8);
    x64_pop_rr(a, X64_PACKSSDW, x, x);
    x64_pop_rr(a, X64_PACKUSWB, x, x);
}

/* eax = the four texels at TAPS lerped across by SPOT's fraction of u, then down by that of v. Uses ecx, edx and
   xmm4-xmm7. */
static void
emit_bilerp(x64_t *a)
{
    emit_weights(a, SPOT + 8, 6);
    x64_movd_load(a, 4, frame(TAPS));
    x64_movd_load(a, 5, frame(TAPS + 4));
    emit_lerp(a, 4, 5, 6);
    x64_movd_load(a, 5, frame(TAPS + 8));
    x64_movd_load(a, 7, frame(TAPS + 12));
    emit_lerp(a, 5, 7, 6);
    emit_weights(a, SPOT + 12, 6);
    emit_lerp(a, 4, 5, 6);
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

/* eax = a level of stage i sampled at (xmm9, xmm11) with the filter, as sample_level samples it. Uses rcx, rdx,
   r8, r10, r11 and xmm4-xmm7. */
static void
emit_level(x64_t *a, const gfx3d_texture_t *tex, unsigned int i, unsigned int level, gfx3d_filter_t filter,
           uint64_t table)
{
    const float one = tex->weight_bits ? (float) (1u << tex->weight_bits) : 256.0f;

    x64_movaps(a, 4, X_T2);
    x64_load_float(a, 6, (float) (1u << gfx3d_level_log2(tex->log2_width, level)), X64_R11);
    x64_mulss(a, 4, 6);
    x64_movaps(a, 5, X_T3);
    x64_load_float(a, 6, (float) (1u << gfx3d_level_log2(tex->log2_height, level)), X64_R11);
    x64_mulss(a, 5, 6);
    if (filter == GFX3D_FILTER_NEAREST) {
        emit_floor(a, 4, X64_RAX);
        emit_floor(a, 5, X64_RCX);
        emit_tap(a, tex, i, level, table);
        return;
    }

    /* bilinear: the texel at u - 0.5, v - 0.5, the three after it, and the fractions towards them */
    x64_sse_rm(a, X64_SS, 0, 0x5c, 4, frame(C_TEXEL + 8)); /* subss 0.5 */
    x64_sse_rm(a, X64_SS, 0, 0x5c, 5, frame(C_TEXEL + 8));
    emit_floor(a, 4, X64_RAX);
    x64_store(a, 32, frame(SPOT), X64_RAX);
    emit_fraction(a, 4, X64_RAX, one, X64_RCX);
    x64_store(a, 32, frame(SPOT + 8), X64_RCX);
    emit_floor(a, 5, X64_RAX);
    x64_store(a, 32, frame(SPOT + 4), X64_RAX);
    emit_fraction(a, 5, X64_RAX, one, X64_RCX);
    x64_store(a, 32, frame(SPOT + 12), X64_RCX);
    for (int k = 0; k < 4; k++) {
        x64_load(a, 32, X64_RAX, frame(SPOT));
        if (k & 1)
            x64_alu_ri(a, X64_ADD, 0, X64_RAX, 1);
        x64_load(a, 32, X64_RCX, frame(SPOT + 4));
        if (k & 2)
            x64_alu_ri(a, X64_ADD, 0, X64_RCX, 1);
        emit_tap(a, tex, i, level, table);
        x64_store(a, 32, frame(TAPS + 4 * k), X64_RAX);
    }
    if (tex->weight_bits)
        emit_weigh(a, tex->weight_bits);
    else
        emit_bilerp(a);
}

/* IN_TEXEL(i) = stage i's texel, sampled in the span as gfx3d_sample_stage samples it; *skip a jump taken when
   the texel draws no pixel, and 1, or 0 when it always draws one. Uses rax, rcx, rdx, r8-r11, xmm4-xmm7, xmm9 and
   xmm11. */
int
x64jit_sample(x64_t *a, const gfx3d_state_t *st, unsigned int i, uint64_t table, size_t *skip)
{
    const gfx3d_texture_t *tex  = &st->texture[i];
    const int              keys = tex->key_func != GFX3D_CMP_NEVER;
    gfx3d_texture_plan_t   plan;

    gfx3d_texture_plan(tex, 0.0f, &plan);
    if (plan.filter == GFX3D_FILTER_DISCARD) {
        *skip = x64_jmp(a);
        return 1;
    }
    emit_coordinates(a, st, i);
    if (keys)
        x64_mov_ri32(a, X64_R9, 1); /* every texel keyed so far */
    emit_level(a, tex, i, plan.level[0], plan.filter, table);
    if (plan.levels == 2) {
        x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
        emit_level(a, tex, i, plan.level[1], plan.filter, table);
        x64_mov_ri32(a, X64_RCX, (plan.fraction << 16) | (256 - plan.fraction));
        x64_movd_to_xmm(a, 0, 6, X64_RCX);
        x64_pshufd(a, 6, 6, 0);
        x64_movd_load(a, 4, frame(IN_TEXEL(i)));
        x64_movd_to_xmm(a, 0, 5, X64_RAX);
        emit_lerp(a, 4, 5, 6);
        x64_movd_from_xmm(a, X64_RAX, 4);
    }
    if ((i == 0) && st->diffuse_texel) {
        x64_load(a, 32, X64_RCX, frame(V_ITER));
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xffffff);
        x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) 0xff000000u);
        x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
    }
    x64_store(a, 32, frame(IN_TEXEL(i)), X64_RAX);
    if (!keys)
        return 0;
    x64_alu_rr(a, X64_OR, 0, X64_R9, X64_R9);
    *skip = x64_jcc(a, X64_CC_NE);
    return 1;
}
