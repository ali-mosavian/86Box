/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the combiner of the x86-64 span compiler.
 *
 *          A unit is computed as unit() in gfx3d_combine.c computes it:
 *          its colour part on all four channels, its alpha part apart,
 *          each in SSE2 dword lanes b g r a. The values a unit reads are
 *          ARGB8888 words in the frame (V_ITER, V_DEPTH, V_FOG, V_FOGC,
 *          and those x64jit_unit_values_t places for the unit it is) or
 *          constants of the combiner; a value values_t holds 0 in that
 *          unit has no place. SELECTED looks at stage 0's output at run
 *          time.
 *
 *          An operand is 0 to 255, so 255 - x is x ^ 255: its complement
 *          and a stage's flip of c at the level it sampled are each an
 *          xor, the flip's with a mask x64jit_unit makes from the level.
 *          LOD_FRACTION and FOG are dwords, put in every lane.
 *
 *          The product is exact. pmaddwd multiplies the low words of a
 *          difference, within +-255, and of a factor, whose high word is
 *          0, so each dword is the product. floor_div by 256 is an
 *          arithmetic shift; floor_div by 255 adds 512 * 255 to the
 *          numerator n, which is then positive and below 2^18, and
 *          multiplies 2n + 1 as a float by 1 / 510: the quotient lies
 *          1/510 or more from an integer and the float error below 2^-12,
 *          so its truncation less 512 is the floor. The rounding product
 *          adds 127 to n first. A c of 255 weighs by one under every
 *          product, and is left out. The clamp to 0-255 is the saturating
 *          packs. Each part weighs by its unit's own product where it has
 *          one. A quantized operand is 16 n + 15 of its top 4 bits n, or
 *          -1 of n 0, which only the shifting product's c + 1 weighs as a
 *          factor; the rules leave a quantized c under another product to
 *          the interpreter.
 *
 *          Based on the ATI Rage 128's x86-64 span JIT
 *          (src/include/86box/vid_ati_rage128_codegen_x86_64.h),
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

/* The frame offset of the source's ARGB8888, V_NONE where it is 0 in the unit; COLOR0, COLOR1 and SELECTED have
   none. */
static int32_t
place_of(const x64jit_unit_values_t *v, gfx3d_source_t s)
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

/* xmm x = SELECTED's ARGB8888: colour 0 where stage 0's output alpha has one of select_bits set (bit 7 without them),
   else the iterated colour. Uses r11. */
static void
emit_selected(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, int x)
{
    size_t iterated;

    x64_movd_load(a, x, frame(V_ITER));
    if (v->texture == V_NONE)
        return;
    x64_load(a, 32, X64_R11, frame(v->texture));
    x64_alu_ri(a, X64_AND, 0, X64_R11, (int32_t) ((uint32_t) (c->select_bits ? c->select_bits : 0x80) << 24));
    iterated = x64_jcc(a, X64_CC_E);
    x64_mov_ri32(a, X64_R11, c->color0);
    x64_movd_to_xmm(a, 0, x, X64_R11);
    x64_patch(a, iterated, a->pos);
}

/* xmm x = the dword at the frame offset in every lane, 0 for V_NONE. */
static void
emit_scalar(x64_t *a, int32_t place, int x)
{
    if (place == V_NONE) {
        x64_pop_rr(a, X64_PXOR, x, x);
        return;
    }
    x64_movd_load(a, x, frame(place));
    x64_pshufd(a, x, x, 0);
}

/* xmm x = the source's ARGB8888 as dword lanes b g r a. Uses r11. */
static void
emit_source(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, gfx3d_source_t s, int x)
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
        x64_mov_ri32(a, X64_R11, (s == GFX3D_SOURCE_COLOR0) ? c->color0 : c->color1);
        x64_movd_to_xmm(a, 0, x, X64_R11);
    } else if (s == GFX3D_SOURCE_SELECTED)
        emit_selected(a, c, v, x);
    else if (place_of(v, s) != V_NONE)
        x64_movd_load(a, x, frame(place_of(v, s)));
    else {
        x64_pop_rr(a, X64_PXOR, x, x);
        return;
    }
    x64_pop_rr(a, X64_PUNPCKLBW, x, X_ZERO);
    x64_pop_rr(a, X64_PUNPCKLWD, x, X_ZERO);
}

/* xmm x = the operand in dword lanes b g r a, complemented once more where FLIP is set when flip, then quantized as
   operand() in gfx3d_combine.c. Uses r11, xmm9 and xmm11. */
static void
emit_operand(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, const gfx3d_operand_t *o, int flip,
             int x)
{
    emit_source(a, c, v, o->source, x);
    if (o->alpha)
        x64_pshufd(a, x, x, 0xff);
    if (flip)
        x64_pop_rm(a, X64_PXOR, x, frame(FLIP));
    if (o->complement)
        x64_pop_rr(a, X64_PXOR, x, X_D255);
    if (o->quantize) { /* x | 15, or -1 where x >> 4 is 0 */
        x64_pop_rr(a, X64_PCMPEQD, 11, 11);
        x64_sse_shift(a, 0x72, 2, 11, 28); /* psrld: 15 */
        x64_movaps(a, 9, x);
        x64_sse_shift(a, 0x72, 2, 9, 4); /* psrld */
        x64_pop_rr(a, X64_PCMPEQD, 9, X_ZERO);
        x64_pop_rr(a, X64_POR, x, 11);
        x64_pop_rr(a, X64_POR, x, 9);
    }
}

/* The operand is 0. */
static int
zero(const gfx3d_operand_t *o)
{
    return (o->source == GFX3D_SOURCE_ZERO) && !o->complement && !o->quantize;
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
flips(const gfx3d_unit_t *u, const x64jit_unit_values_t *v)
{
    return (v->level != V_NONE) && (u->flip != GFX3D_FLIP_NEVER);
}

/* FLIP = 255 in each dword lane where the stage's factors flip at the level it sampled, as flipped() in
   gfx3d_combine.c, else 0. Uses ecx and xmm4. */
static void
emit_flip(x64_t *a, gfx3d_flip_t flip, int32_t level)
{
    x64_load(a, 32, X64_RCX, frame(level));
    x64_alu_ri(a, X64_AND, 0, X64_RCX, 1);
    if (flip == GFX3D_FLIP_EVEN)
        x64_alu_ri(a, X64_XOR, 0, X64_RCX, 1);
    x64_imul_rri(a, 0, X64_RCX, X64_RCX, 0xff);
    x64_movd_to_xmm(a, 0, 4, X64_RCX);
    x64_pshufd(a, 4, 4, 0);
    x64_movups_store(a, frame(FLIP), 4);
}

/* ecx's channels of the part (mask 0xffffff for colour, 0xff000000 for alpha) = combine(), as gfx3d_combine.c
   computes it. Uses xmm4-xmm7 and r11. */
static void
emit_combine(x64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const x64jit_unit_values_t *v,
             const gfx3d_combine_t *k)
{
    const gfx3d_product_t product = k->own_product ? k->product : c->product;

    /* a source as it is, a word in the frame or a constant: taken whole */
    if (!k->a.alpha && !k->a.complement && !k->a.quantize && zero(&k->b) && one(&k->c) && !flips(u, v) && zero(&k->d) && !k->signed_add
        && !k->scale && ((k->a.source == GFX3D_SOURCE_COLOR0) || (k->a.source == GFX3D_SOURCE_COLOR1) || (place_of(v, k->a.source) != V_NONE))) {
        if (k->a.source == GFX3D_SOURCE_COLOR0)
            x64_mov_ri32(a, X64_RCX, c->color0);
        else if (k->a.source == GFX3D_SOURCE_COLOR1)
            x64_mov_ri32(a, X64_RCX, c->color1);
        else
            x64_load(a, 32, X64_RCX, frame(place_of(v, k->a.source)));
        if (k->invert)
            x64_alu_ri(a, X64_XOR, 0, X64_RCX, -1);
        return;
    }

    emit_operand(a, c, v, &k->a, 0, 4);
    if (!zero(&k->b)) {
        emit_operand(a, c, v, &k->b, 0, 5);
        x64_pop_rr(a, X64_PSUBD, 4, 5);
    }
    if (one(&k->c) && !flips(u, v))
        ;
    else if (product == GFX3D_PRODUCT_SHIFT) {
        emit_operand(a, c, v, &k->c, flips(u, v), 6);
        x64_pop_rm(a, X64_PADDD, 6, frame(C_ONE));
        x64_pop_rr(a, X64_PMADDWD, 4, 6);
        x64_sse_shift(a, 0x72, 4, 4, 8); /* psrad: floor_div by 256 */
    } else {
        emit_operand(a, c, v, &k->c, flips(u, v), 6);
        x64_pop_rr(a, X64_PMADDWD, 4, 6);
        x64_sse_shift(a, 0x72, 6, 4, 1); /* pslld: 2n */
        x64_pop_rm(a, X64_PADDD, 4, frame((product == GFX3D_PRODUCT_TRUNCATE) ? C_TRUNC : C_BIAS));
        x64_cvtdq2ps(a, 4, 4);
        x64_sse_rm(a, X64_PS, 0, 0x59, 4, frame(C_RCP)); /* mulps */
        x64_cvttps2dq(a, 4, 4);
        x64_pop_rm(a, X64_PSUBD, 4, frame(C_512));
    }

    if (!zero(&k->d)) {
        emit_operand(a, c, v, &k->d, 0, 7);
        x64_pop_rr(a, X64_PADDD, 4, 7);
    }
    if (k->signed_add) {
        x64_mov_ri32(a, X64_R11, 128);
        x64_movd_to_xmm(a, 0, 7, X64_R11);
        x64_pshufd(a, 7, 7, 0);
        x64_pop_rr(a, X64_PSUBD, 4, 7);
    }
    if (k->scale)
        x64_sse_shift(a, 0x72, 6, 4, (uint8_t) k->scale); /* pslld */
    x64_pop_rr(a, X64_PACKSSDW, 4, 4);
    x64_pop_rr(a, X64_PACKUSWB, 4, 4);
    x64_movd_from_xmm(a, X64_RCX, 4);
    if (k->invert)
        x64_alu_ri(a, X64_XOR, 0, X64_RCX, -1);
}

/* eax = the unit's output, as unit(): its colour part's channels and its alpha part's alpha. Uses ecx, edx, r11 and
   xmm4-xmm7. */
void
x64jit_unit(x64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const x64jit_unit_values_t *v)
{
    if (flips(u, v))
        emit_flip(a, u->flip, v->level);
    emit_combine(a, c, u, v, &u->rgb);
    if (!memcmp(&u->rgb, &u->alpha, sizeof(u->rgb))) {
        x64_mov_rr(a, 0, X64_RAX, X64_RCX);
        return;
    }
    x64_mov_rr(a, 0, X64_RDX, X64_RCX);
    emit_combine(a, c, u, v, &u->alpha);
    x64_alu_ri(a, X64_AND, 0, X64_RDX, 0xffffff);
    x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) 0xff000000u);
    x64_alu_rr(a, X64_OR, 0, X64_RCX, X64_RDX);
    x64_mov_rr(a, 0, X64_RAX, X64_RCX);
}
