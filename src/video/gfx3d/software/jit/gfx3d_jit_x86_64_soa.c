/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the vector loop of the x86-64 span
 *          compiler, four pixels at a time.
 *
 *          For a state gfx3d_jit_soa admits, a row's pixels go four at a
 *          time through this loop while four are left, and the scalar
 *          loop takes the rest. A group steps its attributes one pixel
 *          after another, as the scalar loop does, so every pixel's
 *          depth, colour and specular adds are what the interpreter
 *          computes; the rest of the pipeline then takes the four
 *          pixels in the lanes of one register: their depths convert,
 *          and the depth and alpha tests become lane masks; the
 *          destination is read, unpacked, blended, its alpha set,
 *          dithered, packed and written under the masks, four pixels in
 *          one store. The scalar loop starts where a group would leave
 *          off, with the same registers.
 *
 *          A row whose colour and depth bytes overlap keeps the scalar
 *          loop, which writes a pixel's depth before the next pixel
 *          reads it. Depths of 16 and 24 bits convert in signed dwords.
 *
 *          Based on the ATI Rage 128's x86-64 vector row loop
 *          (src/include/86box/vid_ati_rage128_codegen_x86_64_soa.h),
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
#include "software/jit/gfx3d_jit_x86_64.h"

/* GROUP's slots: each pixel's attribute vectors, then 16 bytes each with the four pixels in their lanes */
#define G_ATTR  (GROUP + 0)   /* pixel k's z r g b at 32 k, its a sr sg sb after */
#define G_DEPTH (GROUP + 128) /* the depths to write */
#define G_MASK  (GROUP + 144) /* the lanes the depth test passes */
#define G_COLOR (GROUP + 160) /* the colour, ARGB8888 */
#define G_DEST  (GROUP + 176) /* the destination, unpacked */
#define G_ALPHA (GROUP + 192) /* the alpha before blending */

/* SOAC's constants */
#define C_ZMASK (SOAC + 0)  /* the depth's bits */
#define C_ROUND (SOAC + 16) /* the rounding adds */
#define C_WMASK (SOAC + 32) /* the colour write mask */

static const unsigned int at8888[4] = { 24, 16, 8, 0 };

/* SOAC: the constants of the vector loop. Uses eax and xmm4. */
void
x64jit_soa_setup(x64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, uint32_t zmax)
{
    const uint32_t all  = (l->bytes == 2) ? 0xffff : 0xffffffff;
    const uint32_t c[3] = { zmax, gfx3d_jit_step_adds(st->color_format, 8), st->color_write_mask & all };

    for (int i = 0; i < 3; i++) {
        x64_broadcast32(a, 4, c[i], X64_RAX);
        x64_movups_store(a, frame(SOAC + 16 * i), 4);
    }
}

/* xmm m = all ones in each lane where compare(func, the lane of v, that of r) holds, as gfx3d_compare, for lanes
   below 2^31; t is scratch. */
static void
emit_compare(x64_t *a, gfx3d_compare_t func, int v, int r, int m, int t)
{
    int invert = 0;

    switch (func) {
        case GFX3D_CMP_NEVER:
            x64_pop_rr(a, X64_PXOR, m, m);
            return;
        case GFX3D_CMP_LESS:
        case GFX3D_CMP_GREATER_EQUAL:
            x64_movaps(a, m, r);
            x64_pop_rr(a, X64_PCMPGTD, m, v); /* r > v */
            invert = func == GFX3D_CMP_GREATER_EQUAL;
            break;
        case GFX3D_CMP_GREATER:
        case GFX3D_CMP_LESS_EQUAL:
            x64_movaps(a, m, v);
            x64_pop_rr(a, X64_PCMPGTD, m, r); /* v > r */
            invert = func == GFX3D_CMP_LESS_EQUAL;
            break;
        case GFX3D_CMP_EQUAL:
        case GFX3D_CMP_NOT_EQUAL:
            x64_movaps(a, m, v);
            x64_pop_rr(a, X64_PCMPEQD, m, r);
            invert = func == GFX3D_CMP_NOT_EQUAL;
            break;
        default:
            x64_pop_rr(a, X64_PCMPEQD, m, m);
            return;
    }
    if (invert) {
        x64_pop_rr(a, X64_PCMPEQD, t, t);
        x64_pop_rr(a, X64_PXOR, m, t);
    }
}

/* The group's attributes stepped one pixel after another, as the scalar loop steps them, each pixel's vectors at
   G_ATTR, and xmm0 and xmm1 the next group's. */
static void
emit_attributes(x64_t *a, const gfx3d_state_t *st)
{
    for (int k = 0; k < 5; k++) {
        if (k) {
            x64_addps_mem(a, X_P0, frame(STEP));
            if (st->gouraud)
                x64_addps_mem(a, X_P1, frame(STEP + 16));
        }
        if (k == 4)
            break;
        x64_movups_store(a, frame(G_ATTR + 32 * k), X_P0);
        if (st->gouraud)
            x64_movups_store(a, frame(G_ATTR + 32 * k + 16), X_P1);
    }
}

/* xmm9 = the four pixels' colours, lit, each as the scalar loop computes it from its attributes at G_ATTR. Uses
   eax, ecx, xmm2-xmm7 and xmm11. */
static void
emit_colors(x64_t *a, const gfx3d_state_t *st)
{
    for (int k = 0; k < 4; k++) {
        x64_movups_load(a, 2, frame(G_ATTR + 32 * k));
        x64_movups_load(a, 3, frame(G_ATTR + 32 * k + 16));
        x64jit_color(a, 2, 3);
        if (st->specular) {
            x64jit_specular_adds(a, 3);
            x64jit_add_specular(a);
        }
        /* the lanes in order: 0 and 1 in xmm9, 2 and 3 in xmm11, then together */
        switch (k) {
            case 0:
                x64_movd_to_xmm(a, 0, X_T2, X64_RAX);
                break;
            case 1:
            case 2:
                x64_movd_to_xmm(a, 0, X_T3, X64_RAX);
                if (k == 1)
                    x64_pop_rr(a, X64_PUNPCKLDQ, X_T2, X_T3);
                break;
            default:
                x64_movd_to_xmm(a, 0, 4, X64_RAX);
                x64_pop_rr(a, X64_PUNPCKLDQ, X_T3, 4);
                x64_pop_rr(a, X64_PUNPCKLQDQ, X_T2, X_T3);
                break;
        }
    }
}

/* xmm2 = the four depths to write, as the scalar loop converts each, and xmm3 the lanes the depth test passes.
   Uses xmm4-xmm7. */
static void
emit_depth(x64_t *a, const gfx3d_state_t *st, unsigned int zbytes)
{
    x64_movss_load(a, 4, frame(G_ATTR));
    x64_movss_load(a, 5, frame(G_ATTR + 32));
    x64_unpcklps(a, 4, 5);
    x64_movss_load(a, 5, frame(G_ATTR + 64));
    x64_movss_load(a, 6, frame(G_ATTR + 96));
    x64_unpcklps(a, 5, 6);
    x64_movlhps(a, 4, 5); /* the four p.z */
    x64_movss_load(a, 5, frame(ONE));
    x64_shufps(a, 5, 5, 0);
    x64_movaps(a, 6, 4);
    x64_cmpps(a, X64_CMP_LT, 6, 5); /* p.z < 1 */
    x64_movaps(a, 7, 4);
    x64_pop_rr(a, X64_PAND, 7, 6);
    x64_pop_rr(a, X64_PANDN, 6, 5); /* 1 where not below it */
    x64_pop_rr(a, X64_POR, 7, 6);
    x64_movaps(a, 6, X_ZERO);
    x64_cmpps(a, X64_CMP_LT, 6, 4); /* 0 < p.z */
    x64_pop_rr(a, X64_PAND, 7, 6);
    x64_cvtps2pd(a, 2, 7);
    x64_sse_rm(a, X64_PD, 0, 0x59, 2, frame(ZMAX)); /* mulpd */
    x64_pop_rr(a, X64_CVTTPD2DQ, 2, 2);
    x64_movhlps(a, 7, 7);
    x64_cvtps2pd(a, 7, 7);
    x64_sse_rm(a, X64_PD, 0, 0x59, 7, frame(ZMAX));
    x64_pop_rr(a, X64_CVTTPD2DQ, 7, 7);
    x64_pop_rr(a, X64_PUNPCKLQDQ, 2, 7);

    if (!st->depth_test) {
        x64_pop_rr(a, X64_PCMPEQD, 3, 3);
        return;
    }
    if (zbytes == 2) {
        x64_movq_load(a, 4, x64_at_index(X64_RBX, X64_R15, 0, 0));
        x64_pop_rr(a, X64_PUNPCKLWD, 4, X_ZERO);
    } else {
        x64_movdqu_load(a, 4, x64_at_index(X64_RBX, X64_R15, 0, 0));
        x64_pop_rm(a, X64_PAND, 4, frame(C_ZMASK));
    }
    emit_compare(a, st->depth_func, 2, 4, 3, 5);
}

/* xmm x = the halfword lanes of the dwords of x, each sign-extended from its low half, two to a dword: the low
   four halfwords. */
static void
emit_halfwords(x64_t *a, int x)
{
    x64_sse_shift(a, 0x72, 6, x, 16);
    x64_sse_shift(a, 0x72, 4, x, 16);
    x64_pop_rr(a, X64_PACKSSDW, x, x);
}

/* Writes the dwords of xmm v at [rbx + addr] under the dword lanes of xmm m, as gfx3d_write_mem: (old & ~m) | (v &
   m), each lane bytes wide. Uses xmm m, xmm o for the old. */
static void
emit_masked_store(x64_t *a, unsigned int bytes, int addr, int v, int m, int o)
{
    const x64_mem_t at = x64_at_index(X64_RBX, addr, 0, 0);

    if (bytes == 2) {
        emit_halfwords(a, v);
        emit_halfwords(a, m);
        x64_movq_load(a, o, at);
    } else
        x64_movdqu_load(a, o, at);
    x64_pop_rr(a, X64_PAND, v, m);
    x64_pop_rr(a, X64_PANDN, m, o);
    x64_pop_rr(a, X64_POR, v, m);
    if (bytes == 2)
        x64_movq_store(a, at, v);
    else
        x64_movdqu_store(a, at, v);
}

/* xmm x = the dword d in each lane. Uses r11. */
static void
emit_dwords(x64_t *a, int x, uint32_t d)
{
    x64_broadcast32(a, x, d, X64_R11);
}

/* xmm7 = the four raw pixels of the destination in xmm7 unpacked to ARGB8888, each as gfx3d_unpack_color. Uses
   r11, xmm5, xmm6, xmm9 and xmm11. */
static void
emit_unpack(x64_t *a, const gfx3d_jit_layout_t *l)
{
    x64_pop_rr(a, X64_PXOR, 5, 5);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits) {
            emit_dwords(a, 6, 0xffu << at8888[c]);
            x64_pop_rr(a, X64_POR, 5, 6);
            continue;
        }
        x64_movaps(a, 6, 7);
        if (l->ch[c].at)
            x64_sse_shift(a, 0x72, 2, 6, (uint8_t) l->ch[c].at);
        emit_dwords(a, 9, (1u << bits) - 1);
        x64_pop_rr(a, X64_PAND, 6, 9);
        if (bits == 1) {
            x64_movaps(a, 11, 6);
            x64_sse_shift(a, 0x72, 6, 11, 8);
            x64_pop_rr(a, X64_PSUBD, 11, 6); /* * 255 */
            x64_movaps(a, 6, 11);
        } else if (bits < 8) {
            /* the top bits again below: expand5, expand6, or * 17 for 4 bits */
            x64_movaps(a, 11, 6);
            x64_sse_shift(a, 0x72, 6, 11, (uint8_t) (8 - bits));
            x64_sse_shift(a, 0x72, 2, 6, (uint8_t) (2 * bits - 8));
            x64_pop_rr(a, X64_POR, 6, 11);
        }
        if (at8888[c])
            x64_sse_shift(a, 0x72, 6, 6, (uint8_t) at8888[c]);
        x64_pop_rr(a, X64_POR, 5, 6);
    }
    x64_movaps(a, 7, 5);
}

/* xmm4 = the four pixels of ARGB8888 xmm4 packed into the layout, each as gfx3d_pack_color. Uses r11, xmm5, xmm6
   and xmm9. */
static void
emit_pack(x64_t *a, const gfx3d_jit_layout_t *l)
{
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_ARGB8888))
        return;
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_XRGB8888)) {
        emit_dwords(a, 5, 0xffffff);
        x64_pop_rr(a, X64_PAND, 4, 5);
        return;
    }
    x64_pop_rr(a, X64_PXOR, 5, 5);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits)
            continue;
        x64_movaps(a, 6, 4);
        x64_sse_shift(a, 0x72, 2, 6, (uint8_t) (at8888[c] + 8 - bits));
        emit_dwords(a, 9, (1u << bits) - 1);
        x64_pop_rr(a, X64_PAND, 6, 9);
        if (l->ch[c].at)
            x64_sse_shift(a, 0x72, 6, 6, (uint8_t) l->ch[c].at);
        x64_pop_rr(a, X64_POR, 5, 6);
    }
    x64_movaps(a, 4, 5);
}

/* xmm x = the blend factor f in the halfwords b g r a of two pixels, from the source's in xmm s, the destination's
   in xmm d and the blend's constant, as blend_factor; xmm t is scratch. Uses r11. */
static void
emit_factor(x64_t *a, gfx3d_blend_t f, uint32_t constant, int x, int s, int d, int t)
{
    switch (f) {
        case GFX3D_BLEND_ZERO:
            x64_pop_rr(a, X64_PXOR, x, x);
            break;
        case GFX3D_BLEND_SRC_COLOR:
        case GFX3D_BLEND_DST_COLOR:
            x64_movaps(a, x, (f == GFX3D_BLEND_SRC_COLOR) ? s : d);
            break;
        case GFX3D_BLEND_INV_SRC_COLOR:
        case GFX3D_BLEND_INV_DST_COLOR:
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, (f == GFX3D_BLEND_INV_SRC_COLOR) ? s : d);
            break;
        case GFX3D_BLEND_SRC_ALPHA:
        case GFX3D_BLEND_DST_ALPHA:
            x64_pshuflw(a, x, (f == GFX3D_BLEND_SRC_ALPHA) ? s : d, 0xff);
            x64_pshufhw(a, x, x, 0xff);
            break;
        case GFX3D_BLEND_INV_SRC_ALPHA:
        case GFX3D_BLEND_INV_DST_ALPHA:
            x64_pshuflw(a, t, (f == GFX3D_BLEND_INV_SRC_ALPHA) ? s : d, 0xff);
            x64_pshufhw(a, t, t, 0xff);
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, t);
            break;
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            /* min(sa, 255 - da) for colour, 255 for alpha */
            x64_pshuflw(a, t, d, 0xff);
            x64_pshufhw(a, t, t, 0xff);
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, t);
            x64_pshuflw(a, t, s, 0xff);
            x64_pshufhw(a, t, t, 0xff);
            x64_pop_rr(a, X64_PMINSW, x, t);
            x64_mov_ri32(a, X64_R11, 0xff);
            x64_pinsrw(a, x, X64_R11, 3);
            x64_pinsrw(a, x, X64_R11, 7);
            break;
        case GFX3D_BLEND_CONST_COLOR:
        case GFX3D_BLEND_INV_CONST_COLOR:
        case GFX3D_BLEND_CONST_ALPHA:
        case GFX3D_BLEND_INV_CONST_ALPHA:
            /* the factor's bytes, known as the span compiles */
            emit_dwords(a, x, gfx3d_constant_factor(f, constant));
            x64_pop_rr(a, X64_PUNPCKLBW, x, X_ZERO);
            break;
        default:
            x64_movaps(a, x, X_W255);
            break;
    }
}

/* xmm x = mul8 of the halfwords of x and c: (x * c + 127) / 255. */
static void
emit_mul8(x64_t *a, int x, int c)
{
    x64_pop_rr(a, X64_PMULLW, x, c);
    x64_pop_rr(a, X64_PADDW, x, X_W127);
    x64_pop_rr(a, X64_PMULHUW, x, X_W8081);
    x64_sse_shift(a, 0x71, 2, x, 7);
}

/* xmm4 = the four pixels at G_COLOR blended with those at G_DEST, each as blend blends it. Uses r11, xmm2, xmm5-xmm7,
   xmm9 and xmm11. */
static void
emit_blend(x64_t *a, const gfx3d_state_t *st)
{
    const int extreme = (st->blend_op == GFX3D_BLEND_OP_MIN) || (st->blend_op == GFX3D_BLEND_OP_MAX);

    for (int half = 0; half < 2; half++) {
        const uint8_t unpack = half ? X64_PUNPCKHBW : X64_PUNPCKLBW;

        x64_movups_load(a, 5, frame(G_COLOR));
        x64_pop_rr(a, unpack, 5, X_ZERO);
        x64_movups_load(a, 6, frame(G_DEST));
        x64_pop_rr(a, unpack, 6, X_ZERO);
        if (extreme)
            x64_pop_rr(a, (st->blend_op == GFX3D_BLEND_OP_MIN) ? X64_PMINSW : X64_PMAXSW, 5, 6);
        else {
            emit_factor(a, st->blend_src, st->blend_color, 7, 5, 6, 11);
            emit_factor(a, st->blend_dst, st->blend_color, 9, 5, 6, 11);
            emit_mul8(a, 5, 7);
            emit_mul8(a, 6, 9);
            if (st->blend_op == GFX3D_BLEND_OP_SUBTRACT)
                x64_pop_rr(a, X64_PSUBW, 5, 6);
            else if (st->blend_op == GFX3D_BLEND_OP_REVERSE_SUBTRACT) {
                x64_pop_rr(a, X64_PSUBW, 6, 5);
                x64_movaps(a, 5, 6);
            } else
                x64_pop_rr(a, X64_PADDW, 5, 6);
            if (st->blend_wrap)
                x64_pop_rr(a, X64_PAND, 5, X_W255); /* modulo 256 */
        }
        if (!half)
            x64_movaps(a, 2, 5);
    }
    x64_pop_rr(a, X64_PACKUSWB, 2, 5);
    x64_movaps(a, 4, 2);
}

/* xmm4's alphas = dest_alpha(mode, the alphas before blending at G_ALPHA, the destination's at G_DEST). Uses r11,
   xmm5 and xmm6. */
static void
emit_dest_alpha(x64_t *a, gfx3d_dest_alpha_t mode)
{
    switch (mode) {
        case GFX3D_DEST_ALPHA_ZERO:
            x64_pop_rr(a, X64_PXOR, 5, 5);
            break;
        case GFX3D_DEST_ALPHA_ONE:
            x64_movaps(a, 5, X_D255);
            break;
        case GFX3D_DEST_ALPHA_INV_SRC:
            x64_movups_load(a, 5, frame(G_ALPHA));
            x64_pop_rr(a, X64_PXOR, 5, X_D255);
            break;
        case GFX3D_DEST_ALPHA_DST:
        case GFX3D_DEST_ALPHA_INV_DST:
            x64_movups_load(a, 5, frame(G_DEST));
            x64_sse_shift(a, 0x72, 2, 5, 24);
            if (mode == GFX3D_DEST_ALPHA_INV_DST)
                x64_pop_rr(a, X64_PXOR, 5, X_D255);
            break;
        default:
            x64_movups_load(a, 5, frame(G_ALPHA));
            break;
    }
    x64_sse_shift(a, 0x72, 6, 5, 24);
    emit_dwords(a, 6, 0xffffff);
    x64_pop_rr(a, X64_PAND, 4, 6);
    x64_pop_rr(a, X64_POR, 4, 5);
}

/* The vector loop, before the scalar loop's head, which the jumps in to_scalar reach when patched; their count.
   r12 holds x, r13 the end, r14 and r15 the colour and depth addresses of x, rbp this row's dither adds. */
size_t
x64jit_soa(x64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, unsigned int zbytes, uint32_t zmax,
           size_t *to_scalar)
{
    const int depth = st->depth_test || st->depth_write;
    const int reads = st->blend || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT);
    size_t    n     = 0;
    size_t    group;
    size_t    none = 0;

    if (depth) {
        /* the row's colour bytes [r14, r14 + n * cbytes) and depth bytes [r15, r15 + n * zbytes) overlap: scalar */
        size_t apart;

        x64_mov_rr(a, 0, X64_RAX, X64_R13);
        x64_alu_rr(a, X64_SUB, 0, X64_RAX, X64_R12);
        x64_imul_rri(a, 1, X64_RCX, X64_RAX, (int32_t) zbytes);
        x64_alu_rr(a, X64_ADD, 1, X64_RCX, X64_R15);
        x64_alu_rr(a, X64_CMP, 1, X64_R14, X64_RCX);
        apart = x64_jcc(a, X64_CC_AE);
        x64_imul_rri(a, 1, X64_RCX, X64_RAX, (int32_t) l->bytes);
        x64_alu_rr(a, X64_ADD, 1, X64_RCX, X64_R14);
        x64_alu_rr(a, X64_CMP, 1, X64_R15, X64_RCX);
        to_scalar[n++] = x64_jcc(a, X64_CC_B);
        x64_patch(a, apart, a->pos);
    }

    group = a->pos;
    x64_mov_rr(a, 0, X64_RAX, X64_R13);
    x64_alu_rr(a, X64_SUB, 0, X64_RAX, X64_R12);
    x64_alu_ri(a, X64_CMP, 0, X64_RAX, 4);
    to_scalar[n++] = x64_jcc(a, X64_CC_L);

    emit_attributes(a, st);
    if (depth) {
        /* a group whose every pixel fails the depth test draws nothing */
        emit_depth(a, st, zbytes);
        x64_movmskps(a, X64_RAX, 3);
        x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
        none = x64_jcc(a, X64_CC_E);
    } else
        x64_pop_rr(a, X64_PCMPEQD, 3, 3);

    /* xmm4 = the colours, lit */
    if (st->gouraud) {
        x64_movups_store(a, frame(G_DEPTH), 2);
        x64_movups_store(a, frame(G_MASK), 3);
        emit_colors(a, st);
        x64_movaps(a, 4, X_T2);
        x64_movups_load(a, 2, frame(G_DEPTH));
        x64_movups_load(a, 3, frame(G_MASK));
    } else {
        x64_movd_load(a, 4, frame(V_FLAT));
        x64_pshufd(a, 4, 4, 0);
        if (st->specular) {
            x64_movd_load(a, 5, frame(V_SPEC));
            x64_pshufd(a, 5, 5, 0);
            x64_pop_rr(a, X64_PADDUSB, 4, 5);
        }
    }

    /* xmm3 &= the lanes the alpha test passes: the texel's alpha is 255 untextured, the fragment's and the diffuse
       one the colour's */
    if (st->alpha_test) {
        if (st->alpha_test_input == GFX3D_ALPHA_TEXEL) {
            if (!gfx3d_compare(st->alpha_func, 0xff, st->alpha_ref))
                x64_pop_rr(a, X64_PXOR, 3, 3);
        } else {
            x64_movaps(a, 5, 4);
            x64_sse_shift(a, 0x72, 2, 5, 24);
            emit_dwords(a, 6, st->alpha_ref);
            emit_compare(a, st->alpha_func, 5, 6, 7, 9);
            x64_pop_rr(a, X64_PAND, 3, 7);
        }
    }

    if (st->depth_write) {
        x64_movaps(a, 7, 3);
        if (zbytes == 4)
            x64_pop_rm(a, X64_PAND, 7, frame(C_ZMASK));
        emit_masked_store(a, zbytes, X64_R15, 2, 7, 6);
    }

    /* write_color */
    x64_movups_store(a, frame(G_COLOR), 4);
    if (reads) {
        x64_movaps(a, 5, 4);
        x64_sse_shift(a, 0x72, 2, 5, 24);
        x64_movups_store(a, frame(G_ALPHA), 5); /* the alphas before blending */
        if (l->bytes == 2) {
            x64_movq_load(a, 7, x64_at_index(X64_RBX, X64_R14, 0, 0));
            x64_pop_rr(a, X64_PUNPCKLWD, 7, X_ZERO);
        } else
            x64_movdqu_load(a, 7, x64_at_index(X64_RBX, X64_R14, 0, 0));
        emit_unpack(a, l);
        if (st->dest_zero_extend && (gfx3d_zero_extend_mask(st->color_format) != 0xffffffff)) {
            x64_broadcast32(a, 5, gfx3d_zero_extend_mask(st->color_format), X64_R11);
            x64_pop_rr(a, X64_PAND, 7, 5);
        }
        x64_movups_store(a, frame(G_DEST), 7);
    }
    if (st->blend)
        emit_blend(a, st);
    if (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT)
        emit_dest_alpha(a, st->dest_alpha);
    if (st->dither) {
        if (gfx3d_jit_step_adds(st->color_format, 15)) {
            x64_mov_rr(a, 0, X64_RCX, X64_R12);
            x64_alu_ri(a, X64_AND, 0, X64_RCX, 3);
            x64_movdqu_load(a, 5, x64_at_index(X64_RBP, X64_RCX, 2, 0));
            x64_pop_rr(a, X64_PADDUSB, 4, 5);
        }
    } else if (st->round && gfx3d_jit_step_adds(st->color_format, 8))
        x64_pop_rm(a, X64_PADDUSB, 4, frame(C_ROUND));
    emit_pack(a, l);
    x64_movaps(a, 7, 3);
    x64_pop_rm(a, X64_PAND, 7, frame(C_WMASK));
    emit_masked_store(a, l->bytes, X64_R14, 4, 7, 6);

    /* the next group */
    if (depth)
        x64_patch(a, none, a->pos);
    x64_alu_ri(a, X64_ADD, 0, X64_R12, 4);
    x64_alu_ri(a, X64_ADD, 1, X64_R14, (int32_t) (4 * l->bytes));
    if (depth)
        x64_alu_ri(a, X64_ADD, 1, X64_R15, (int32_t) (4 * zbytes));
    x64_patch(a, x64_jmp(a), group);
    return n;
}
