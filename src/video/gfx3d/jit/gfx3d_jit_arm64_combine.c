/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the combiner of the arm64 span compiler.
 *
 *          A unit is computed as unit() in gfx3d_combine.c computes it:
 *          its colour part on all four channels, its alpha part apart,
 *          each in .4s lanes b g r a. The values a unit reads are
 *          ARGB8888 words in the frame (V_ITER, V_DEPTH, V_FOG, V_FOGC,
 *          and those a64jit_unit_values_t places for the unit it is) or
 *          constants of the combiner; a value values_t holds 0 in that
 *          unit has no place. SELECTED looks at stage 0's output at run
 *          time.
 *
 *          A factor f is 0 to 255, so 255 - f is f ^ 255: one_minus and
 *          a stage's flip at the level it sampled are each an eor, the
 *          flip's with a mask a64jit_unit makes from the level.
 *
 *          The product is exact: a difference within +-255 by a factor
 *          up to 256 in 32-bit lanes. floor_div by 256 is an arithmetic
 *          shift; floor_div by 255 adds 512 * 255 to the numerator, which
 *          is then positive and below 2^18, divides it as a float, whose
 *          quotient lies 1/255 or more from the next integer unless it
 *          is one, truncates and takes 512 back. The clamp to 0-255 is
 *          the saturating narrowings.
 *
 *          Based on the ATI Rage 128's arm64 span JIT
 *          (src/include/86box/vid_ati_rage128_codegen_arm64.h),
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
#include "jit/gfx3d_jit_arm64.h"

/* The frame offset of the source's ARGB8888, V_NONE where it is 0 in the unit; COLOR0, COLOR1 and SELECTED have
   none. */
static int32_t
place_of(const a64jit_unit_values_t *v, gfx3d_source_t s)
{
    switch (s) {
        case GFX3D_SOURCE_ITERATED:
            return V_ITER;
        case GFX3D_SOURCE_TEXEL:
            return v->texel;
        case GFX3D_SOURCE_NEXT_STAGE:
            return v->next;
        case GFX3D_SOURCE_TEXTURE:
            return v->texture;
        case GFX3D_SOURCE_DEPTH:
            return V_DEPTH;
        case GFX3D_SOURCE_COLOR:
            return v->color;
        case GFX3D_SOURCE_FOG_COLOR:
            return V_FOGC;
        default:
            return V_NONE;
    }
}

/* s x = SELECTED's ARGB8888: colour 0 where stage 0's output alpha has bit 7 set, else the iterated colour. Uses
   w5. */
static void
emit_selected(a64_t *a, const gfx3d_combiner_t *c, const a64jit_unit_values_t *v, int x)
{
    size_t iterated;

    a64_ldr_v(a, 32, x, FRAME_AT(V_ITER));
    if (v->texture == V_NONE)
        return;
    a64_ldr(a, 32, 5, FRAME_AT(v->texture));
    a64_cmp_imm(a, 0, 5, 0);
    iterated = a64_bcc(a, A64_PL);
    a64_mov_imm(a, 5, c->color0);
    a64_fmov_from_w(a, x, 5);
    a64_patch(a, iterated, a->pos);
}

/* v x = the source's ARGB8888 as .4s lanes b g r a. Uses w5. */
static void
emit_source(a64_t *a, const gfx3d_combiner_t *c, const a64jit_unit_values_t *v, gfx3d_source_t s, int x)
{
    if ((s == GFX3D_SOURCE_COLOR0) || (s == GFX3D_SOURCE_COLOR1)) {
        a64_mov_imm(a, 5, (s == GFX3D_SOURCE_COLOR0) ? c->color0 : c->color1);
        a64_fmov_from_w(a, x, 5);
    } else if (s == GFX3D_SOURCE_SELECTED)
        emit_selected(a, c, v, x);
    else if (place_of(v, s) != V_NONE)
        a64_ldr_v(a, 32, x, FRAME_AT(place_of(v, s)));
    else {
        a64_vop(a, A64_V_EOR, x, x, x);
        return;
    }
    a64_vop2(a, A64_V_UXTL8, x, x);
    a64_vop2(a, A64_V_UXTL16, x, x);
}

/* v x = the factor f in .4s lanes, from the local's lanes in v5. Uses w5. */
static void
emit_factor(a64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const a64jit_unit_values_t *v,
            gfx3d_factor_t f, int x)
{
    switch (f) {
        case GFX3D_FACTOR_LOCAL:
            a64_vmov(a, x, 5);
            break;
        case GFX3D_FACTOR_OTHER_ALPHA:
            emit_source(a, c, v, u->alpha.other, x);
            a64_dup_lane(a, x, x, 3);
            break;
        case GFX3D_FACTOR_LOCAL_ALPHA:
            emit_source(a, c, v, u->alpha.local, x);
            a64_dup_lane(a, x, x, 3);
            break;
        case GFX3D_FACTOR_TEXTURE_ALPHA:
            emit_source(a, c, v, GFX3D_SOURCE_TEXTURE, x);
            a64_dup_lane(a, x, x, 3);
            break;
        case GFX3D_FACTOR_TEXTURE:
            emit_source(a, c, v, GFX3D_SOURCE_TEXTURE, x);
            break;
        case GFX3D_FACTOR_LOD_FRACTION:
            if (v->fraction == V_NONE) {
                a64_vop(a, A64_V_EOR, x, x, x);
                break;
            }
            a64_ldr_v(a, 32, x, FRAME_AT(v->fraction));
            a64_dup_lane(a, x, x, 0);
            break;
        case GFX3D_FACTOR_FOG:
            a64_ldr_v(a, 32, x, FRAME_AT(V_FOG));
            a64_dup_lane(a, x, x, 0);
            break;
        default:
            a64_vop(a, A64_V_EOR, x, x, x);
            break;
    }
}

/* The unit is a stage whose factors flip at some levels. */
static int
flips(const gfx3d_unit_t *u, const a64jit_unit_values_t *v)
{
    return (v->level != V_NONE) && (u->flip != GFX3D_FLIP_NEVER);
}

/* FLIP = 255 in each lane where the stage's factors flip at the level it sampled, as flipped() in gfx3d_combine.c,
   else 0. Uses w1, w5 and v4. */
static void
emit_flip(a64_t *a, gfx3d_flip_t flip, int32_t level)
{
    a64_ldr(a, 32, 1, FRAME_AT(level));
    a64_ubfx(a, 0, 1, 1, 0, 1);
    if (flip == GFX3D_FLIP_EVEN) {
        a64_mov_imm(a, 5, 1);
        a64_eor(a, 0, 1, 1, 5);
    }
    a64_lsl(a, 0, 5, 1, 8);
    a64_sub(a, 0, 1, 5, 1); /* * 255 */
    a64_dup_w(a, 4, 1);
    a64_str_v(a, 128, 4, FRAME_AT(FLIP));
}

/* w1's channels of the part (mask 0xffffff for colour, 0xff000000 for alpha) = combine(), as gfx3d_combine.c
   computes it. Uses w5 and v4-v7. */
static void
emit_combine(a64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const a64jit_unit_values_t *v,
             const gfx3d_combine_t *k)
{
    emit_source(a, c, v, k->local, 5);
    if (k->zero_other)
        a64_vop(a, A64_V_EOR, 4, 4, 4);
    else
        emit_source(a, c, v, k->other, 4);
    if (k->sub_local)
        a64_vop(a, A64_V_SUB4S, 4, 4, 5);

    emit_factor(a, c, u, v, k->factor, 6);
    if (flips(u, v)) {
        a64_ldr_v(a, 128, 7, FRAME_AT(FLIP));
        a64_vop(a, A64_V_EOR, 6, 6, 7);
    }
    if (k->one_minus)
        a64_vop(a, A64_V_EOR, 6, 6, V_D255);

    if (c->product == GFX3D_PRODUCT_SHIFT) {
        a64_ldr_v(a, 128, 7, FRAME_AT(C_ONE));
        a64_vop(a, A64_V_ADD4S, 6, 6, 7);
        a64_vop(a, A64_V_MUL4S, 4, 4, 6);
        a64_vshr(a, 1, 0, 4, 4, 8); /* floor_div by 256 */
    } else {
        a64_vop(a, A64_V_MUL4S, 4, 4, 6);
        a64_ldr_v(a, 128, 7, FRAME_AT(C_BIAS));
        a64_vop(a, A64_V_ADD4S, 4, 4, 7);
        a64_vop2(a, A64_V_SCVTF, 4, 4);
        a64_vop(a, A64_V_FDIV, 4, 4, V_F255);
        a64_vop2(a, A64_V_FCVTZS, 4, 4);
        a64_ldr_v(a, 128, 7, FRAME_AT(C_512));
        a64_vop(a, A64_V_SUB4S, 4, 4, 7);
    }

    if (k->add == GFX3D_ADD_LOCAL)
        a64_vop(a, A64_V_ADD4S, 4, 4, 5);
    else if (k->add == GFX3D_ADD_LOCAL_ALPHA) {
        emit_source(a, c, v, u->alpha.local, 7);
        a64_dup_lane(a, 7, 7, 3);
        a64_vop(a, A64_V_ADD4S, 4, 4, 7);
    }
    a64_vop2(a, A64_V_SQXTN, 4, 4);
    a64_vop2(a, A64_V_SQXTUN, 4, 4);
    a64_umov(a, 1, 4, 0);
    if (k->invert)
        a64_mvn(a, 0, 1, 1);
}

/* w0 = the unit's output, as unit(): its colour part's channels and its alpha part's alpha. Uses w1, w2, w5 and
   v4-v7. */
void
a64jit_unit(a64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const a64jit_unit_values_t *v)
{
    if (flips(u, v))
        emit_flip(a, u->flip, v->level);
    emit_combine(a, c, u, v, &u->rgb);
    if (!memcmp(&u->rgb, &u->alpha, sizeof(u->rgb))) {
        a64_mov(a, 0, 0, 1);
        return;
    }
    a64_mov(a, 0, 2, 1);
    emit_combine(a, c, u, v, &u->alpha);
    a64_mov_imm(a, 5, 0xffffff);
    a64_and(a, 0, 2, 2, 5);
    a64_mov_imm(a, 5, 0xff000000);
    a64_and(a, 0, 1, 1, 5);
    a64_orr(a, 0, 0, 1, 2);
}
