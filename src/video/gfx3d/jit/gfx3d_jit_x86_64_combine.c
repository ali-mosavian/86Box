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
 *          A factor f is 0 to 255, so 255 - f is f ^ 255: one_minus and
 *          a stage's flip at the level it sampled are each an xor, the
 *          flip's with a mask x64jit_unit makes from the level.
 *
 *          The product is exact. pmaddwd multiplies the low words of a
 *          difference, within +-255, and of a factor, whose high word is
 *          0, so each dword is the product. floor_div by 256 is an
 *          arithmetic shift; floor_div by 255 adds 512 * 255 to the
 *          numerator, which is then positive and below 2^18, divides it
 *          as a float, whose quotient lies 1/255 or more from the next
 *          integer unless it is one, truncates and takes 512 back. The
 *          clamp to 0-255 is the saturating packs.
 *
 *          Based on the ATI Rage 128's x86-64 span JIT
 *          (src/video/rage128/vid_ati_rage128_codegen_x86_64.h),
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
x64jit_unit_reads(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return combine_reads(u, &u->rgb, s) || combine_reads(u, &u->alpha, s);
}

/* The unit weighs by the factor. */
int
x64jit_unit_weighs(const gfx3d_unit_t *u, gfx3d_factor_t f)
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
x64jit_unit_passes(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return combine_passes(&u->rgb, s) && combine_passes(&u->alpha, s);
}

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

/* xmm x = SELECTED's ARGB8888: colour 0 where stage 0's output alpha has bit 7 set, else the iterated colour. Uses
   r11. */
static void
emit_selected(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, int x)
{
    size_t iterated;

    x64_movd_load(a, x, frame(V_ITER));
    if (v->texture == V_NONE)
        return;
    x64_load(a, 32, X64_R11, frame(v->texture));
    x64_alu_rr(a, X64_OR, 0, X64_R11, X64_R11);
    iterated = x64_jcc(a, X64_CC_NS);
    x64_mov_ri32(a, X64_R11, c->color0);
    x64_movd_to_xmm(a, 0, x, X64_R11);
    x64_patch(a, iterated, a->pos);
}

/* xmm x = the source's ARGB8888 as dword lanes b g r a. Uses r11. */
static void
emit_source(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, gfx3d_source_t s, int x)
{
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

/* xmm x = the factor f in dword lanes, from the local's lanes in xmm5. Uses r11. */
static void
emit_factor(x64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const x64jit_unit_values_t *v,
            gfx3d_factor_t f, int x)
{
    switch (f) {
        case GFX3D_FACTOR_LOCAL:
            x64_movaps(a, x, 5);
            break;
        case GFX3D_FACTOR_OTHER_ALPHA:
            emit_source(a, c, v, u->alpha.other, x);
            x64_pshufd(a, x, x, 0xff);
            break;
        case GFX3D_FACTOR_LOCAL_ALPHA:
            emit_source(a, c, v, u->alpha.local, x);
            x64_pshufd(a, x, x, 0xff);
            break;
        case GFX3D_FACTOR_TEXTURE_ALPHA:
            emit_source(a, c, v, GFX3D_SOURCE_TEXTURE, x);
            x64_pshufd(a, x, x, 0xff);
            break;
        case GFX3D_FACTOR_TEXTURE:
            emit_source(a, c, v, GFX3D_SOURCE_TEXTURE, x);
            break;
        case GFX3D_FACTOR_LOD_FRACTION:
            if (v->fraction == V_NONE) {
                x64_pop_rr(a, X64_PXOR, x, x);
                break;
            }
            x64_movd_load(a, x, frame(v->fraction));
            x64_pshufd(a, x, x, 0);
            break;
        case GFX3D_FACTOR_FOG:
            x64_movd_load(a, x, frame(V_FOG));
            x64_pshufd(a, x, x, 0);
            break;
        default:
            x64_pop_rr(a, X64_PXOR, x, x);
            break;
    }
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
    emit_source(a, c, v, k->local, 5);
    if (k->zero_other)
        x64_pop_rr(a, X64_PXOR, 4, 4);
    else
        emit_source(a, c, v, k->other, 4);
    if (k->sub_local)
        x64_pop_rr(a, X64_PSUBD, 4, 5);

    emit_factor(a, c, u, v, k->factor, 6);
    if (flips(u, v))
        x64_pop_rm(a, X64_PXOR, 6, frame(FLIP));
    if (k->one_minus)
        x64_pop_rr(a, X64_PXOR, 6, X_D255);

    if (c->product == GFX3D_PRODUCT_SHIFT) {
        x64_pop_rm(a, X64_PADDD, 6, frame(C_ONE));
        x64_pop_rr(a, X64_PMADDWD, 4, 6);
        x64_sse_shift(a, 0x72, 4, 4, 8); /* psrad: floor_div by 256 */
    } else {
        x64_pop_rr(a, X64_PMADDWD, 4, 6);
        x64_pop_rm(a, X64_PADDD, 4, frame(C_BIAS));
        x64_cvtdq2ps(a, 4, 4);
        x64_divps(a, 4, X_F255);
        x64_cvttps2dq(a, 4, 4);
        x64_pop_rm(a, X64_PSUBD, 4, frame(C_512));
    }

    if (k->add == GFX3D_ADD_LOCAL)
        x64_pop_rr(a, X64_PADDD, 4, 5);
    else if (k->add == GFX3D_ADD_LOCAL_ALPHA) {
        emit_source(a, c, v, u->alpha.local, 7);
        x64_pshufd(a, 7, 7, 0xff);
        x64_pop_rr(a, X64_PADDD, 4, 7);
    }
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
