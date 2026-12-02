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
 *          An operand is 0 to 255, so 255 - x is x ^ 255: its complement
 *          and a stage's flip of c at the level it sampled are each an
 *          eor, the flip's with a mask a64jit_unit makes from the level.
 *          LOD_FRACTION and FOG are words, put in every lane.
 *
 *          The product is exact: a difference within +-255 by a factor
 *          up to 256 in 32-bit lanes. floor_div by 256 is an arithmetic
 *          shift; floor_div by 255 adds 512 * 255 to the numerator n,
 *          which is then positive and below 2^18, and multiplies 2n + 1
 *          as a float by 1 / 510: the quotient lies 1/510 or more from an
 *          integer and the float error below 2^-12, so its truncation
 *          less 512 is the floor. A c of 255 weighs by one under either
 *          product, and is left out. The clamp to 0-255 is the saturating
 *          narrowings.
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
#include "software/jit/gfx3d_jit_arm64.h"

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

/* v x = the word at the frame offset in every lane, 0 for V_NONE. */
static void
emit_scalar(a64_t *a, int32_t place, int x)
{
    if (place == V_NONE) {
        a64_vop(a, A64_V_EOR, x, x, x);
        return;
    }
    a64_ldr_v(a, 32, x, FRAME_AT(place));
    a64_dup_lane(a, x, x, 0);
}

/* v x = the source's ARGB8888 as .4s lanes b g r a. Uses w5. */
static void
emit_source(a64_t *a, const gfx3d_combiner_t *c, const a64jit_unit_values_t *v, gfx3d_source_t s, int x)
{
    if (s == GFX3D_SOURCE_LOD_FRACTION) {
        emit_scalar(a, v->fraction, x);
        return;
    }
    if (s == GFX3D_SOURCE_FOG) {
        emit_scalar(a, V_FOG, x);
        return;
    }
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

/* v x = the operand in .4s lanes b g r a, complemented once more where FLIP is set when flip. Uses w5 and v7. */
static void
emit_operand(a64_t *a, const gfx3d_combiner_t *c, const a64jit_unit_values_t *v, const gfx3d_operand_t *o, int flip,
             int x)
{
    emit_source(a, c, v, o->source, x);
    if (o->alpha)
        a64_dup_lane(a, x, x, 3);
    if (flip) {
        a64_ldr_v(a, 128, 7, FRAME_AT(FLIP));
        a64_vop(a, A64_V_EOR, x, x, 7);
    }
    if (o->complement)
        a64_vop(a, A64_V_EOR, x, x, V_D255);
}

/* The operand is 0. */
static int
zero(const gfx3d_operand_t *o)
{
    return (o->source == GFX3D_SOURCE_ZERO) && !o->complement;
}

/* The operand is 255, which weighs by one: floor_div((a - b) * 255 + 127, 255) and floor_div((a - b) * 256, 256) are
   both a - b. */
static int
one(const gfx3d_operand_t *o)
{
    return (o->source == GFX3D_SOURCE_ZERO) && o->complement;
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
    /* a source as it is, a word in the frame or a constant: taken whole */
    if (!k->a.alpha && !k->a.complement && zero(&k->b) && one(&k->c) && !flips(u, v) && zero(&k->d) && !k->signed_add
        && !k->scale && ((k->a.source == GFX3D_SOURCE_COLOR0) || (k->a.source == GFX3D_SOURCE_COLOR1) || (place_of(v, k->a.source) != V_NONE))) {
        if (k->a.source == GFX3D_SOURCE_COLOR0)
            a64_mov_imm(a, 1, c->color0);
        else if (k->a.source == GFX3D_SOURCE_COLOR1)
            a64_mov_imm(a, 1, c->color1);
        else
            a64_ldr(a, 32, 1, FRAME_AT(place_of(v, k->a.source)));
        if (k->invert)
            a64_mvn(a, 0, 1, 1);
        return;
    }

    emit_operand(a, c, v, &k->a, 0, 4);
    if (!zero(&k->b)) {
        emit_operand(a, c, v, &k->b, 0, 5);
        a64_vop(a, A64_V_SUB4S, 4, 4, 5);
    }
    if (one(&k->c) && !flips(u, v))
        ;
    else if (c->product == GFX3D_PRODUCT_SHIFT) {
        emit_operand(a, c, v, &k->c, flips(u, v), 6);
        a64_ldr_v(a, 128, 7, FRAME_AT(C_ONE));
        a64_vop(a, A64_V_ADD4S, 6, 6, 7);
        a64_vop(a, A64_V_MUL4S, 4, 4, 6);
        a64_vshr(a, 1, 0, 4, 4, 8); /* floor_div by 256 */
    } else {
        emit_operand(a, c, v, &k->c, flips(u, v), 6);
        a64_vop(a, A64_V_MUL4S, 4, 4, 6);
        a64_vshl(a, 0, 4, 4, 1); /* 2n */
        a64_ldr_v(a, 128, 7, FRAME_AT(C_BIAS));
        a64_vop(a, A64_V_ADD4S, 4, 4, 7);
        a64_vop2(a, A64_V_SCVTF, 4, 4);
        a64_ldr_v(a, 128, 7, FRAME_AT(C_RCP));
        a64_vop(a, A64_V_FMUL, 4, 4, 7);
        a64_vop2(a, A64_V_FCVTZS, 4, 4);
        a64_ldr_v(a, 128, 7, FRAME_AT(C_512));
        a64_vop(a, A64_V_SUB4S, 4, 4, 7);
    }

    if (!zero(&k->d)) {
        emit_operand(a, c, v, &k->d, 0, 5);
        a64_vop(a, A64_V_ADD4S, 4, 4, 5);
    }
    if (k->signed_add) {
        a64_mov_imm(a, 5, 128);
        a64_dup_w(a, 7, 5);
        a64_vop(a, A64_V_SUB4S, 4, 4, 7);
    }
    if (k->scale)
        a64_vshl(a, 0, 4, 4, k->scale);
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
