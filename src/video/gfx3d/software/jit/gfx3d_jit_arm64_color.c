/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the colour stages of the arm64 span
 *          compiler: the iterated colour, specular, blending, the
 *          destination alpha, dither, and packing into the target.
 *
 *          A colour is ARGB8888 in w0. A float lane clamps as clamp255
 *          does with fmaxnm, which takes 0 for NaN and -0, then fminnm
 *          and a truncation. mul8's division by 255 is a multiply by
 *          0x8081 and a shift by 23, exact for every product it is given.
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
#include "software/jit/gfx3d_jit_arm64.h"

/* v16-v21: 0, 255.0f, the dword 255, and the halfwords 255, 127 and 0x8081; v30 and v31 the bounds of a texel
   coordinate. Uses w5. */
void
a64jit_constants(a64_t *a)
{
    a64_vop(a, A64_V_EOR, V_ZERO, V_ZERO, V_ZERO);
    a64_mov_imm(a, 5, 0x437f0000); /* 255.0f */
    a64_dup_w(a, V_F255, 5);
    a64_mov_imm(a, 5, 0xff);
    a64_dup_w(a, V_D255, 5);
    a64_dup_w_h(a, V_H255, 5);
    a64_mov_imm(a, 5, 0x7f);
    a64_dup_w_h(a, V_H127, 5);
    a64_mov_imm(a, 5, 0x8081);
    a64_dup_w_h(a, V_H8081, 5);
    a64_mov_imm(a, 5, 0xce800000); /* -2^30 */
    a64_dup_w(a, V_TLO, 5);
    a64_mov_imm(a, 5, 0x4e800000); /* 2^30 */
    a64_dup_w(a, V_THI, 5);
}

/* Each float lane of v clamped as clamp255 does: (int) v for 0 < v < 255, 255 from 255 up, 0 for the rest and
   NaN. */
void
a64jit_clamp255(a64_t *a, int v)
{
    a64_vop(a, A64_V_FMAXNM, v, v, V_ZERO);
    a64_vop(a, A64_V_FMINNM, v, v, V_F255);
    a64_vop2(a, A64_V_FCVTZS, v, v);
}

/* wd = the bytes of the clamped lanes b g r a of v. */
static void
emit_pack_lanes(a64_t *a, int v, int wd)
{
    a64_vop2(a, A64_V_XTN32, v, v);
    a64_vop2(a, A64_V_XTN16, v, v);
    a64_umov(a, wd, v, 0);
}

/* w0 = the iterated colour of the attribute vectors p0 (z r g b) and p1 (a sr sg sb). Uses v4. */
void
a64jit_color(a64_t *a, int p0, int p1)
{
    a64_ins_lane(a, 4, 0, p0, 3);
    a64_ins_lane(a, 4, 1, p0, 2);
    a64_ins_lane(a, 4, 2, p0, 1);
    a64_ins_lane(a, 4, 3, p1, 0);
    a64jit_clamp255(a, 4);
    emit_pack_lanes(a, 4, 0);
}

/* w1 = the specular adds of p1 (a sr sg sb), each channel clamp255'd, alpha's 0. Uses v4. */
void
a64jit_specular_adds(a64_t *a, int p1)
{
    a64_ins_lane(a, 4, 0, p1, 3);
    a64_ins_lane(a, 4, 1, p1, 2);
    a64_ins_lane(a, 4, 2, p1, 1);
    a64_ins_lane(a, 4, 3, V_ZERO, 0);
    a64jit_clamp255(a, 4);
    emit_pack_lanes(a, 4, 1);
}

/* w0 += the bytes of the register adds per channel, saturating. Uses v6 and v7. */
void
a64jit_add_steps(a64_t *a, int adds)
{
    a64_fmov_from_w(a, 6, adds);
    a64_fmov_from_w(a, 7, 0);
    a64_vop(a, A64_V_UQADD8, 7, 7, 6);
    a64_fmov_to_w(a, 0, 7);
}

/* w0 += the adds in w1 per channel, saturating, as apply_specular. Uses v6 and v7. */
void
a64jit_add_specular(a64_t *a)
{
    a64jit_add_steps(a, 1);
}

/* dst = the ARGB8888 of the raw pixel in it, as gfx3d_unpack_color. Uses w4-w6. */
void
a64jit_unpack(a64_t *a, const gfx3d_jit_layout_t *l, int dst)
{
    static const unsigned int at8888[4] = { 24, 16, 8, 0 };

    a64_mov(a, 0, 5, dst);
    a64_mov_imm(a, dst, 0);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits) {
            a64_mov_imm(a, 4, 0xffu << at8888[c]);
            a64_orr(a, 0, dst, dst, 4);
            continue;
        }
        a64_ubfx(a, 0, 4, 5, l->ch[c].at, bits);
        if (bits == 1) {
            a64_lsl(a, 0, 6, 4, 8);
            a64_sub(a, 0, 4, 6, 4); /* * 255 */
        } else if (bits < 8) {
            /* the top bits again below: expand5, expand6, or * 17 for 4 bits */
            a64_lsl(a, 0, 6, 4, 8 - bits);
            a64_op_reg(a, A64_ORR_R, 0, 4, 6, 4, 1, 2 * bits - 8);
        }
        a64_op_reg(a, A64_ORR_R, 0, dst, dst, 4, 0, at8888[c]);
    }
}

/* w0 = the pixel of ARGB8888 w0 packed into the layout, as gfx3d_pack_color. Uses w4 and w5. */
void
a64jit_pack(a64_t *a, const gfx3d_jit_layout_t *l)
{
    static const unsigned int at8888[4] = { 24, 16, 8, 0 };

    if (gfx3d_jit_layout_is(l, GFX3D_FMT_ARGB8888))
        return;
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_XRGB8888)) {
        a64_mov_imm(a, 4, 0xffffff);
        a64_and(a, 0, 0, 0, 4);
        return;
    }
    a64_mov_imm(a, 5, 0);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits)
            continue;
        a64_ubfx(a, 0, 4, 0, at8888[c] + 8 - bits, bits);
        a64_op_reg(a, A64_ORR_R, 0, 5, 5, 4, 0, l->ch[c].at);
    }
    a64_mov(a, 0, 0, 5);
}

/* v x = the blend factor f in the halfwords b g r a, from the source halfwords in v4 and the destination's in v5,
   as blend_factor; v t is scratch. Uses w5. */
static void
emit_factor(a64_t *a, gfx3d_blend_t f, int x, int t)
{
    switch (f) {
        case GFX3D_BLEND_ZERO:
            a64_vop(a, A64_V_EOR, x, x, x);
            break;
        case GFX3D_BLEND_SRC_COLOR:
        case GFX3D_BLEND_DST_COLOR:
            a64_vmov(a, x, (f == GFX3D_BLEND_SRC_COLOR) ? 4 : 5);
            break;
        case GFX3D_BLEND_INV_SRC_COLOR:
        case GFX3D_BLEND_INV_DST_COLOR:
            a64_vop(a, A64_V_SUB8H, x, V_H255, (f == GFX3D_BLEND_INV_SRC_COLOR) ? 4 : 5);
            break;
        case GFX3D_BLEND_SRC_ALPHA:
        case GFX3D_BLEND_DST_ALPHA:
            a64_dup_h_lane(a, x, (f == GFX3D_BLEND_SRC_ALPHA) ? 4 : 5, 3);
            break;
        case GFX3D_BLEND_INV_SRC_ALPHA:
        case GFX3D_BLEND_INV_DST_ALPHA:
            a64_dup_h_lane(a, t, (f == GFX3D_BLEND_INV_SRC_ALPHA) ? 4 : 5, 3);
            a64_vop(a, A64_V_SUB8H, x, V_H255, t);
            break;
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            /* min(sa, 255 - da) for colour, 255 for alpha */
            a64_dup_h_lane(a, t, 5, 3);
            a64_vop(a, A64_V_SUB8H, t, V_H255, t);
            a64_dup_h_lane(a, x, 4, 3);
            a64_vop(a, A64_V_UMIN8H, x, x, t);
            a64_mov_imm(a, 5, 0xff);
            a64_ins_h_w(a, x, 3, 5);
            break;
        default:
            a64_vmov(a, x, V_H255);
            break;
    }
}

/* v x = mul8 of the halfwords of x and c, (x * c + 127) / 255, in .4s lanes. */
static void
emit_mul8(a64_t *a, int x, int c)
{
    a64_vop(a, A64_V_MUL8H, x, x, c);
    a64_vop(a, A64_V_ADD8H, x, x, V_H127);
    a64_vop(a, A64_V_UMULL, x, x, V_H8081);
    a64_vshr(a, 0, 0, x, x, 23);
}

/* w0 = blend of the source w0 and the destination w2, as blend: each channel mul8(src, f_src) and mul8(dst, f_dst)
   put together by the operation, or the lesser or greater of src and dst, wrapped by a mask or clamped to 0-255
   by the signed narrowings. Uses w5 and v4-v7, v22 and v23. */
void
a64jit_blend(a64_t *a, const gfx3d_state_t *st)
{
    a64_fmov_from_w(a, 4, 0);
    a64_vop2(a, A64_V_UXTL8, 4, 4);
    a64_fmov_from_w(a, 5, 2);
    a64_vop2(a, A64_V_UXTL8, 5, 5);
    if ((st->blend_op == GFX3D_BLEND_OP_MIN) || (st->blend_op == GFX3D_BLEND_OP_MAX)) {
        a64_vop(a, (st->blend_op == GFX3D_BLEND_OP_MIN) ? A64_V_UMIN8H : A64_V_UMAX8H, 4, 4, 5);
        a64_vop2(a, A64_V_UQXTN, 4, 4);
        a64_umov(a, 0, 4, 0);
        return;
    }
    emit_factor(a, st->blend_src, 6, 22);
    emit_mul8(a, 6, 4);
    emit_factor(a, st->blend_dst, 7, 23);
    emit_mul8(a, 7, 5);
    if (st->blend_op == GFX3D_BLEND_OP_SUBTRACT)
        a64_vop(a, A64_V_SUB4S, 6, 6, 7);
    else if (st->blend_op == GFX3D_BLEND_OP_REVERSE_SUBTRACT)
        a64_vop(a, A64_V_SUB4S, 6, 7, 6);
    else
        a64_vop(a, A64_V_ADD4S, 6, 6, 7);
    if (st->blend_wrap) { /* modulo 256 */
        a64_mov_imm(a, 5, 0xff);
        a64_dup_w(a, 7, 5);
        a64_vop(a, A64_V_AND, 6, 6, 7);
    }
    a64_vop2(a, A64_V_SQXTN, 6, 6);
    a64_vop2(a, A64_V_SQXTUN, 6, 6);
    a64_umov(a, 0, 6, 0);
}

/* w0's alpha = dest_alpha(mode, the alpha before blending in w3, the destination's alpha in w2's top byte). Uses
   w1 and w4. */
void
a64jit_dest_alpha(a64_t *a, gfx3d_dest_alpha_t mode)
{
    switch (mode) {
        case GFX3D_DEST_ALPHA_ZERO:
            a64_mov_imm(a, 1, 0);
            break;
        case GFX3D_DEST_ALPHA_ONE:
            a64_mov_imm(a, 1, 0xff);
            break;
        case GFX3D_DEST_ALPHA_INV_SRC:
            a64_mov_imm(a, 1, 0xff);
            a64_sub(a, 0, 1, 1, 3);
            break;
        case GFX3D_DEST_ALPHA_DST:
            a64_lsr(a, 0, 1, 2, 24);
            break;
        case GFX3D_DEST_ALPHA_INV_DST:
            a64_lsr(a, 0, 1, 2, 24);
            a64_mov_imm(a, 4, 0xff);
            a64_eor(a, 0, 1, 1, 4);
            break;
        default:
            a64_mov(a, 0, 1, 3);
            break;
    }
    a64_mov_imm(a, 4, 0xffffff);
    a64_and(a, 0, 0, 0, 4);
    a64_op_reg(a, A64_ORR_R, 0, 0, 0, 1, 0, 24);
}

/* Writes the register value at [x19 + xaddr] under mask, as gfx3d_write_mem: (old & ~mask) | (value & mask). Uses
   w4 and w5. */
void
a64jit_masked_store(a64_t *a, unsigned int bytes, int addr, int value, uint32_t mask)
{
    const uint32_t all = (bytes == 2) ? 0xffff : 0xffffffff;

    if ((mask & all) == all) {
        a64_ldst_reg(a, 0, bytes * 8, value, R_MEM, addr, 0);
        return;
    }
    a64_ldst_reg(a, 1, bytes * 8, 4, R_MEM, addr, 0);
    a64_mov_imm(a, 5, ~mask);
    a64_and(a, 0, 4, 4, 5);
    a64_mov_imm(a, 5, mask);
    a64_and(a, 0, value, value, 5);
    a64_orr(a, 0, 4, 4, value);
    a64_ldst_reg(a, 0, bytes * 8, 4, R_MEM, addr, 0);
}

/* A branch taken when compare(func, w0, w1) fails, as gfx3d_compare; returns 0 when it never fails. */
int
a64jit_compare_fail(a64_t *a, gfx3d_compare_t func, size_t *fail)
{
    static const a64_cc_t fails[] = {
        [GFX3D_CMP_LESS]          = A64_HS,
        [GFX3D_CMP_EQUAL]         = A64_NE,
        [GFX3D_CMP_LESS_EQUAL]    = A64_HI,
        [GFX3D_CMP_GREATER]       = A64_LS,
        [GFX3D_CMP_NOT_EQUAL]     = A64_EQ,
        [GFX3D_CMP_GREATER_EQUAL] = A64_LO,
    };

    if (func == GFX3D_CMP_NEVER) {
        *fail = a64_b(a);
        return 1;
    }
    if ((func < GFX3D_CMP_LESS) || (func > GFX3D_CMP_GREATER_EQUAL))
        return 0; /* ALWAYS, and anything else compares true */
    a64_cmp(a, 0, 0, 1);
    *fail = a64_bcc(a, fails[func]);
    return 1;
}
