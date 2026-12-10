/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the vector loop of the arm64 span
 *          compiler, four pixels at a time.
 *
 *          As the x86-64 vector loop: for a state gfx3d_jit_soa admits,
 *          a row's pixels go four at a time through this loop while four
 *          are left, and the scalar loop takes the rest with the same
 *          registers. A group steps its attributes one pixel after
 *          another, as the scalar loop does, so each pixel's depth and
 *          colour are the interpreter's; the four depths then convert in
 *          two packed doubles, the depth and alpha tests become lane
 *          masks, and the destination is read, unpacked, blended, its
 *          alpha set, dithered, packed and written under the masks with
 *          bit inserts, four pixels in one store. A group whose every
 *          pixel fails the depth test draws nothing more, and a row whose
 *          colour and depth bytes overlap keeps the scalar loop.
 *
 *          Based on the ATI Rage 128's arm64 vector row loop
 *          (src/include/86box/vid_ati_rage128_codegen_arm64_soa.h),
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
#include "software/jit/gfx3d_jit_arm64.h"

/* GROUP's slots: each pixel's attribute vectors, then 16 bytes each with the four pixels in their lanes */
#define G_ATTR  (GROUP + 0)   /* pixel k's z r g b at 32 k, its a sr sg sb after */
#define G_COLOR (GROUP + 128) /* the colour, ARGB8888 */
#define G_DEST  (GROUP + 144) /* the destination, unpacked */
#define G_ALPHA (GROUP + 160) /* the alpha before blending */

/* SOAC's constants */
#define C_ZMASK (SOAC + 0)  /* the depth's bits */
#define C_ROUND (SOAC + 16) /* the rounding adds */
#define C_WMASK (SOAC + 32) /* the colour write mask */

/* the lane mask, the depths to write */
#define V_M 3
#define V_Z 2

static const unsigned int at8888[4] = { 24, 16, 8, 0 };

/* SOAC: the constants of the vector loop. Uses w5 and v4. */
void
a64jit_soa_setup(a64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, uint32_t zmax)
{
    const uint32_t all  = (l->bytes == 2) ? 0xffff : 0xffffffff;
    const uint32_t c[3] = { zmax, gfx3d_jit_step_adds(st->color_format, 8), st->color_write_mask & all };

    for (int i = 0; i < 3; i++) {
        a64_mov_imm(a, 5, c[i]);
        a64_dup_w(a, 4, 5);
        a64_str_v(a, 128, 4, FRAME_AT(SOAC + 16 * i));
    }
}

/* v x = the dword d in each lane. Uses w5. */
static void
emit_dwords(a64_t *a, int x, uint32_t d)
{
    a64_mov_imm(a, 5, d);
    a64_dup_w(a, x, 5);
}

/* v m = all ones in each lane where compare(func, the lane of v, that of r) holds, as gfx3d_compare. */
static void
emit_compare(a64_t *a, gfx3d_compare_t func, int v, int r, int m)
{
    switch (func) {
        case GFX3D_CMP_NEVER:
            a64_vop(a, A64_V_EOR, m, m, m);
            break;
        case GFX3D_CMP_LESS:
            a64_vop(a, A64_V_CMHI, m, r, v);
            break;
        case GFX3D_CMP_LESS_EQUAL:
            a64_vop(a, A64_V_CMHS, m, r, v);
            break;
        case GFX3D_CMP_GREATER:
            a64_vop(a, A64_V_CMHI, m, v, r);
            break;
        case GFX3D_CMP_GREATER_EQUAL:
            a64_vop(a, A64_V_CMHS, m, v, r);
            break;
        case GFX3D_CMP_EQUAL:
        case GFX3D_CMP_NOT_EQUAL:
            a64_vop(a, A64_V_CMEQ, m, v, r);
            if (func == GFX3D_CMP_NOT_EQUAL)
                a64_vop2(a, A64_V_NOT, m, m);
            break;
        default:
            a64_vop(a, A64_V_CMEQ, m, m, m);
            break;
    }
}

/* The group's attributes stepped one pixel after another, as the scalar loop steps them, each pixel's vectors at
   G_ATTR, and v0 and v1 the next group's. */
static void
emit_attributes(a64_t *a, const gfx3d_state_t *st)
{
    for (int k = 0; k < 4; k++) {
        a64_str_v(a, 128, V_P0, FRAME_AT(G_ATTR + 32 * k));
        if (st->gouraud)
            a64_str_v(a, 128, V_P1, FRAME_AT(G_ATTR + 32 * k + 16));
        a64_vop(a, A64_V_FADD, V_P0, V_P0, V_STEP0);
        if (st->gouraud)
            a64_vop(a, A64_V_FADD, V_P1, V_P1, V_STEP0 + 1);
    }
}

/* v2 = the four depths to write, as the scalar loop converts each, and v3 the lanes the depth test passes. Uses
   v4-v7. */
static void
emit_depth(a64_t *a, const gfx3d_state_t *st, unsigned int zbytes)
{
    a64_ldr_v(a, 32, 4, FRAME_AT(G_ATTR));
    for (int k = 1; k < 4; k++) {
        a64_ldr_v(a, 32, 5, FRAME_AT(G_ATTR + 32 * k));
        a64_ins_lane(a, 4, (unsigned int) k, 5, 0);
    }
    a64_vop(a, A64_V_FMAXNM, 4, 4, V_ZERO); /* NaN and -0 are 0 */
    a64_ldr_v(a, 32, 5, FRAME_AT(ONE));
    a64_dup_lane(a, 5, 5, 0);
    a64_vop(a, A64_V_FMINNM, 4, 4, 5);
    a64_vop2(a, A64_V_FCVTL, 5, 4);
    a64_vop2(a, A64_V_FCVTL2, 6, 4);
    a64_ldr_v(a, 128, 7, FRAME_AT(ZMAX));
    a64_vop(a, A64_V_FMUL2D, 5, 5, 7);
    a64_vop(a, A64_V_FMUL2D, 6, 6, 7);
    a64_vop2(a, A64_V_FCVTZU2D, 5, 5);
    a64_vop2(a, A64_V_FCVTZU2D, 6, 6);
    a64_vop2(a, A64_V_XTN64, V_Z, 5);
    a64_vop2(a, A64_V_XTN64H, V_Z, 6);

    if (!st->depth_test) {
        a64_vop(a, A64_V_CMEQ, V_M, V_M, V_M);
        return;
    }
    if (zbytes == 2) {
        a64_ldst_v_reg(a, 1, 64, 4, R_MEM, R_DEPTH);
        a64_vop2(a, A64_V_UXTL16, 4, 4);
    } else {
        a64_ldst_v_reg(a, 1, 128, 4, R_MEM, R_DEPTH);
        a64_ldr_v(a, 128, 5, FRAME_AT(C_ZMASK));
        a64_vop(a, A64_V_AND, 4, 4, 5);
    }
    emit_compare(a, st->depth_func, V_Z, 4, V_M);
}

/* v4 = the four pixels' colours, lit, each as the scalar loop computes it from its attributes at G_ATTR. Uses w0,
   w1, v4, v6, v7, v22, v23 and v28. */
static void
emit_colors(a64_t *a, const gfx3d_state_t *st)
{
    for (unsigned int k = 0; k < 4; k++) {
        a64_ldr_v(a, 128, 22, FRAME_AT(G_ATTR + 32 * k));
        a64_ldr_v(a, 128, 23, FRAME_AT(G_ATTR + 32 * k + 16));
        a64jit_color(a, 22, 23);
        if (st->specular) {
            a64jit_specular_adds(a, 23);
            a64jit_add_specular(a);
        }
        a64_ins_w(a, 28, k, 0);
    }
    a64_vmov(a, 4, 28);
}

/* Writes the dwords of v v at [x19 + xaddr] under the dword lanes of v m, as gfx3d_write_mem, each lane bytes wide.
   Uses v m and v o for the old. */
static void
emit_masked_store(a64_t *a, unsigned int bytes, int addr, int v, int m, int o)
{
    const unsigned int bits = (bytes == 2) ? 64 : 128;

    if (bytes == 2) {
        a64_vop2(a, A64_V_XTN32, v, v);
        a64_vop2(a, A64_V_XTN32, m, m);
    }
    a64_ldst_v_reg(a, 1, bits, o, R_MEM, addr);
    a64_vop(a, A64_V_BIT, o, v, m);
    a64_ldst_v_reg(a, 0, bits, o, R_MEM, addr);
}

/* v7 = the four raw pixels of the destination in v7 unpacked to ARGB8888, each as gfx3d_unpack_color. Uses w5,
   v5, v6, v22 and v23. */
static void
emit_unpack(a64_t *a, const gfx3d_jit_layout_t *l)
{
    a64_vop(a, A64_V_EOR, 5, 5, 5);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits) {
            emit_dwords(a, 6, 0xffu << at8888[c]);
            a64_vop(a, A64_V_ORR, 5, 5, 6);
            continue;
        }
        a64_vshr(a, 0, 0, 6, 7, l->ch[c].at);
        emit_dwords(a, 22, (1u << bits) - 1);
        a64_vop(a, A64_V_AND, 6, 6, 22);
        if (bits == 1) {
            a64_vshl(a, 0, 23, 6, 8);
            a64_vop(a, A64_V_SUB4S, 6, 23, 6); /* * 255 */
        } else if (bits < 8) {
            /* the top bits again below: expand5, expand6, or * 17 for 4 bits */
            a64_vshl(a, 0, 23, 6, 8 - bits);
            a64_vshr(a, 0, 0, 6, 6, 2 * bits - 8);
            a64_vop(a, A64_V_ORR, 6, 6, 23);
        }
        a64_vshl(a, 0, 6, 6, at8888[c]);
        a64_vop(a, A64_V_ORR, 5, 5, 6);
    }
    a64_vmov(a, 7, 5);
}

/* v4 = the four pixels of ARGB8888 v4 packed into the layout, each as gfx3d_pack_color. Uses w5, v5, v6 and v22. */
static void
emit_pack(a64_t *a, const gfx3d_jit_layout_t *l)
{
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_ARGB8888))
        return;
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_XRGB8888)) {
        emit_dwords(a, 5, 0xffffff);
        a64_vop(a, A64_V_AND, 4, 4, 5);
        return;
    }
    a64_vop(a, A64_V_EOR, 5, 5, 5);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits)
            continue;
        a64_vshr(a, 0, 0, 6, 4, at8888[c] + 8 - bits);
        emit_dwords(a, 22, (1u << bits) - 1);
        a64_vop(a, A64_V_AND, 6, 6, 22);
        a64_vshl(a, 0, 6, 6, l->ch[c].at);
        a64_vop(a, A64_V_ORR, 5, 5, 6);
    }
    a64_vmov(a, 4, 5);
}

/* v x = each of two pixels' alpha halfword in all four of its lanes, from v s. */
static void
emit_alphas(a64_t *a, int x, int s, int t)
{
    a64_dup_h_lane8(a, x, s, 3);
    a64_dup_h_lane8(a, t, s, 7);
    a64_ins_d1(a, x, t);
}

/* v x = the blend factor f in the halfwords b g r a of two pixels, from the source's in v s and the destination's
   in v d, as blend_factor; v t is scratch. Uses w5. */
static void
emit_factor(a64_t *a, gfx3d_blend_t f, int x, int s, int d, int t)
{
    switch (f) {
        case GFX3D_BLEND_ZERO:
            a64_vop(a, A64_V_EOR, x, x, x);
            break;
        case GFX3D_BLEND_SRC_COLOR:
        case GFX3D_BLEND_DST_COLOR:
            a64_vmov(a, x, (f == GFX3D_BLEND_SRC_COLOR) ? s : d);
            break;
        case GFX3D_BLEND_INV_SRC_COLOR:
        case GFX3D_BLEND_INV_DST_COLOR:
            a64_vop(a, A64_V_SUB8H, x, V_H255, (f == GFX3D_BLEND_INV_SRC_COLOR) ? s : d);
            break;
        case GFX3D_BLEND_SRC_ALPHA:
        case GFX3D_BLEND_DST_ALPHA:
            emit_alphas(a, x, (f == GFX3D_BLEND_SRC_ALPHA) ? s : d, t);
            break;
        case GFX3D_BLEND_INV_SRC_ALPHA:
        case GFX3D_BLEND_INV_DST_ALPHA:
            emit_alphas(a, x, (f == GFX3D_BLEND_INV_SRC_ALPHA) ? s : d, t);
            a64_vop(a, A64_V_SUB8H, x, V_H255, x);
            break;
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            /* min(sa, 255 - da) for colour, 255 for alpha */
            emit_alphas(a, x, d, t);
            a64_vop(a, A64_V_SUB8H, x, V_H255, x);
            emit_alphas(a, 29, s, t);
            a64_vop(a, A64_V_UMIN8H, x, x, 29);
            a64_mov_imm(a, 5, 0xff);
            a64_ins_h_w(a, x, 3, 5);
            a64_ins_h_w(a, x, 7, 5);
            break;
        default:
            a64_vmov(a, x, V_H255);
            break;
    }
}

/* v x = mul8 of the eight halfwords of x and c: (x * c + 127) / 255. Uses v t. */
static void
emit_mul8(a64_t *a, int x, int c, int t)
{
    a64_vop(a, A64_V_MUL8H, x, x, c);
    a64_vop(a, A64_V_ADD8H, x, x, V_H127);
    a64_vop(a, A64_V_UMULL2, t, x, V_H8081);
    a64_vop(a, A64_V_UMULL, x, x, V_H8081);
    a64_vshr(a, 0, 0, x, x, 23);
    a64_vshr(a, 0, 0, t, t, 23);
    a64_vop2(a, A64_V_XTN32, x, x);
    a64_vop2(a, A64_V_XTN32H, x, t);
}

/* v4 = the four pixels at G_COLOR blended with those at G_DEST, each as blend blends it. Uses w5, v4-v7, v22,
   v23, v28 and v29. */
static void
emit_blend(a64_t *a, const gfx3d_state_t *st)
{
    for (int half = 0; half < 2; half++) {
        const uint32_t widen = half ? A64_V_UXTL8H : A64_V_UXTL8;

        a64_ldr_v(a, 128, 5, FRAME_AT(G_COLOR));
        a64_vop2(a, widen, 5, 5);
        a64_ldr_v(a, 128, 6, FRAME_AT(G_DEST));
        a64_vop2(a, widen, 6, 6);
        if ((st->blend_op == GFX3D_BLEND_OP_MIN) || (st->blend_op == GFX3D_BLEND_OP_MAX))
            a64_vop(a, (st->blend_op == GFX3D_BLEND_OP_MIN) ? A64_V_UMIN8H : A64_V_UMAX8H, 5, 5, 6);
        else {
            emit_factor(a, st->blend_src, 7, 5, 6, 23);
            emit_factor(a, st->blend_dst, 22, 5, 6, 23);
            emit_mul8(a, 5, 7, 23);
            emit_mul8(a, 6, 22, 23);
            if (st->blend_op == GFX3D_BLEND_OP_SUBTRACT)
                a64_vop(a, A64_V_SUB8H, 5, 5, 6);
            else if (st->blend_op == GFX3D_BLEND_OP_REVERSE_SUBTRACT)
                a64_vop(a, A64_V_SUB8H, 5, 6, 5);
            else
                a64_vop(a, A64_V_ADD8H, 5, 5, 6);
            if (st->blend_wrap) { /* modulo 256 */
                a64_mov_imm(a, 5, 0xff);
                a64_dup_w_h(a, 7, 5);
                a64_vop(a, A64_V_AND, 5, 5, 7);
            }
        }
        a64_vop2(a, half ? A64_V_SQXTUN2 : A64_V_SQXTUN, 28, 5); /* signed: a difference below 0 clamps to 0 */
    }
    a64_vmov(a, 4, 28);
}

/* v4's alphas = dest_alpha(mode, the alphas before blending at G_ALPHA, the destination's at G_DEST). Uses w5, v5
   and v6. */
static void
emit_dest_alpha(a64_t *a, gfx3d_dest_alpha_t mode)
{
    switch (mode) {
        case GFX3D_DEST_ALPHA_ZERO:
            a64_vop(a, A64_V_EOR, 5, 5, 5);
            break;
        case GFX3D_DEST_ALPHA_ONE:
            a64_vmov(a, 5, V_D255);
            break;
        case GFX3D_DEST_ALPHA_INV_SRC:
            a64_ldr_v(a, 128, 5, FRAME_AT(G_ALPHA));
            a64_vop(a, A64_V_EOR, 5, 5, V_D255);
            break;
        case GFX3D_DEST_ALPHA_DST:
        case GFX3D_DEST_ALPHA_INV_DST:
            a64_ldr_v(a, 128, 5, FRAME_AT(G_DEST));
            a64_vshr(a, 0, 0, 5, 5, 24);
            if (mode == GFX3D_DEST_ALPHA_INV_DST)
                a64_vop(a, A64_V_EOR, 5, 5, V_D255);
            break;
        default:
            a64_ldr_v(a, 128, 5, FRAME_AT(G_ALPHA));
            break;
    }
    a64_vshl(a, 0, 5, 5, 24);
    emit_dwords(a, 6, 0xffffff);
    a64_vop(a, A64_V_AND, 4, 4, 6);
    a64_vop(a, A64_V_ORR, 4, 4, 5);
}

/* The vector loop, before the scalar loop's head, which the branches in to_scalar reach when patched; their count.
   w20 holds x, w21 the end, x22 and x23 the colour and depth addresses of x, x24 this row's dither adds. */
size_t
a64jit_soa(a64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, unsigned int zbytes, size_t *to_scalar)
{
    const int depth = st->depth_test || st->depth_write;
    const int reads = st->blend || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT);
    size_t    n     = 0;
    size_t    group;
    size_t    none = 0;

    if (depth) {
        /* the row's colour bytes [x22, x22 + n * cbytes) and depth bytes [x23, x23 + n * zbytes) overlap: scalar */
        size_t apart;

        a64_sub(a, 0, 6, R_END, R_X);
        a64_mov_imm(a, 7, zbytes);
        a64_madd(a, 1, 7, 6, 7, R_DEPTH);
        a64_cmp(a, 1, R_COLOR, 7);
        apart = a64_bcc(a, A64_HS);
        a64_mov_imm(a, 7, l->bytes);
        a64_madd(a, 1, 7, 6, 7, R_COLOR);
        a64_cmp(a, 1, R_DEPTH, 7);
        to_scalar[n++] = a64_bcc(a, A64_LO);
        a64_patch(a, apart, a->pos);
    }

    group = a->pos;
    a64_sub(a, 0, 6, R_END, R_X);
    a64_cmp_imm(a, 0, 6, 4);
    to_scalar[n++] = a64_bcc(a, A64_LT);

    emit_attributes(a, st);
    if (depth) {
        /* a group whose every pixel fails the depth test draws nothing */
        emit_depth(a, st, zbytes);
        a64_vop2(a, A64_V_UMAXV, 5, V_M);
        a64_fmov_to_w(a, 0, 5);
        none = a64_cbz(a, 0, 0);
    } else
        a64_vop(a, A64_V_CMEQ, V_M, V_M, V_M);

    /* v4 = the colours, lit */
    if (st->gouraud)
        emit_colors(a, st);
    else {
        a64_ldr_v(a, 32, 4, FRAME_AT(V_FLAT));
        a64_dup_lane(a, 4, 4, 0);
        if (st->specular) {
            a64_ldr_v(a, 32, 5, FRAME_AT(V_SPEC));
            a64_dup_lane(a, 5, 5, 0);
            a64_vop(a, A64_V_UQADD16, 4, 4, 5);
        }
    }

    /* v3 &= the lanes the alpha test passes: the texel's alpha is 255 untextured, the fragment's and the diffuse one
       the colour's */
    if (st->alpha_test) {
        if (st->alpha_test_input == GFX3D_ALPHA_TEXEL) {
            if (!gfx3d_compare(st->alpha_func, 0xff, st->alpha_ref))
                a64_vop(a, A64_V_EOR, V_M, V_M, V_M);
        } else {
            a64_vshr(a, 0, 0, 5, 4, 24);
            emit_dwords(a, 6, st->alpha_ref);
            emit_compare(a, st->alpha_func, 5, 6, 7);
            a64_vop(a, A64_V_AND, V_M, V_M, 7);
        }
    }

    if (st->depth_write) {
        a64_vmov(a, 7, V_M);
        if (zbytes == 4) {
            a64_ldr_v(a, 128, 6, FRAME_AT(C_ZMASK));
            a64_vop(a, A64_V_AND, 7, 7, 6);
        }
        emit_masked_store(a, zbytes, R_DEPTH, V_Z, 7, 6);
    }

    /* write_color */
    a64_str_v(a, 128, 4, FRAME_AT(G_COLOR));
    if (reads) {
        a64_vshr(a, 0, 0, 5, 4, 24);
        a64_str_v(a, 128, 5, FRAME_AT(G_ALPHA)); /* the alphas before blending */
        if (l->bytes == 2) {
            a64_ldst_v_reg(a, 1, 64, 7, R_MEM, R_COLOR);
            a64_vop2(a, A64_V_UXTL16, 7, 7);
        } else
            a64_ldst_v_reg(a, 1, 128, 7, R_MEM, R_COLOR);
        emit_unpack(a, l);
        if (st->dest_zero_extend && (gfx3d_zero_extend_mask(st->color_format) != 0xffffffff)) {
            a64_mov_imm(a, 5, gfx3d_zero_extend_mask(st->color_format));
            a64_dup_w(a, 6, 5);
            a64_vop(a, A64_V_AND, 7, 7, 6);
        }
        a64_str_v(a, 128, 7, FRAME_AT(G_DEST));
    }
    if (st->blend)
        emit_blend(a, st);
    if (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT)
        emit_dest_alpha(a, st->dest_alpha);
    if (st->dither) {
        if (gfx3d_jit_step_adds(st->color_format, 15)) {
            a64_ubfx(a, 0, 6, R_X, 0, 2);
            a64_lsl(a, 1, 6, 6, 2);
            a64_ldst_v_reg(a, 1, 128, 5, R_DITHER, 6);
            a64_vop(a, A64_V_UQADD16, 4, 4, 5);
        }
    } else if (st->round && gfx3d_jit_step_adds(st->color_format, 8)) {
        a64_ldr_v(a, 128, 5, FRAME_AT(C_ROUND));
        a64_vop(a, A64_V_UQADD16, 4, 4, 5);
    }
    emit_pack(a, l);
    a64_ldr_v(a, 128, 7, FRAME_AT(C_WMASK));
    a64_vop(a, A64_V_AND, 7, 7, V_M);
    emit_masked_store(a, l->bytes, R_COLOR, 4, 7, 6);

    /* the next group */
    if (depth)
        a64_patch(a, none, a->pos);
    a64_add_imm(a, 0, R_X, R_X, 4);
    a64_add_imm(a, 1, R_COLOR, R_COLOR, 4 * l->bytes);
    if (depth)
        a64_add_imm(a, 1, R_DEPTH, R_DEPTH, 4 * zbytes);
    a64_patch(a, a64_b(a), group);
    return n;
}
