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
 *          ARGB8888 words in the frame (V_ITER, V_COLOR, V_DEPTH, V_FOG,
 *          V_FOGC) or constants of the combiner. COLOR is the colour
 *          unit's output in the fog unit and 0 in the colour unit, as
 *          values_t starts zeroed there. Untextured, the texel, the next
 *          stage and stage 0's output are 0.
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

/* xmm x = the source's ARGB8888 as dword lanes b g r a; a source that is 0 here clears it. Uses r11. */
static void
emit_source(x64_t *a, const gfx3d_combiner_t *c, const x64jit_unit_values_t *v, gfx3d_source_t s, int x)
{
    switch (s) {
        case GFX3D_SOURCE_ITERATED:
        case GFX3D_SOURCE_SELECTED: /* untextured, stage 0's output is 0: the iterated colour */
            x64_movd_load(a, x, frame(V_ITER));
            break;
        case GFX3D_SOURCE_COLOR:
            if (!v->color) {
                x64_pop_rr(a, X64_PXOR, x, x);
                return;
            }
            x64_movd_load(a, x, frame(V_COLOR));
            break;
        case GFX3D_SOURCE_DEPTH:
            x64_movd_load(a, x, frame(V_DEPTH));
            break;
        case GFX3D_SOURCE_COLOR0:
        case GFX3D_SOURCE_COLOR1:
            x64_mov_ri32(a, X64_R11, (s == GFX3D_SOURCE_COLOR0) ? c->color0 : c->color1);
            x64_movd_to_xmm(a, 0, x, X64_R11);
            break;
        case GFX3D_SOURCE_FOG_COLOR:
            x64_movd_load(a, x, frame(V_FOGC));
            break;
        default:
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
        case GFX3D_FACTOR_LOCAL_ALPHA:
            emit_source(a, c, v, (f == GFX3D_FACTOR_OTHER_ALPHA) ? u->alpha.other : u->alpha.local, x);
            x64_pshufd(a, x, x, 0xff);
            break;
        case GFX3D_FACTOR_FOG:
            x64_movd_load(a, x, frame(V_FOG));
            x64_pshufd(a, x, x, 0);
            break;
        default: /* untextured, stage 0's output and the LOD fraction are 0 */
            x64_pop_rr(a, X64_PXOR, x, x);
            break;
    }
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
    if (k->one_minus) {
        x64_movaps(a, 7, X_D255);
        x64_pop_rr(a, X64_PSUBD, 7, 6);
        x64_movaps(a, 6, 7);
    }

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

/* eax = the unit's output, as unit() with flip 0: its colour part's channels and its alpha part's alpha. Uses ecx,
   edx, r11 and xmm4-xmm7. */
void
x64jit_unit(x64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const x64jit_unit_values_t *v)
{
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
