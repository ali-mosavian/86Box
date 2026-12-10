/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the colour stages of the x86-64 span
 *          compiler: the iterated colour, specular, blending, the
 *          destination alpha, dither, and packing into the target.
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
#include "software/jit/gfx3d_jit_x86_64.h"

/* Each float lane of v clamped as clamp255 does: (int) v for 0 < v < 255, 255 from 255 up, 0 for the rest and NaN.
   Uses t1 and t2. */
void
x64jit_clamp255(x64_t *a, int v, int t1, int t2)
{
    x64_movaps(a, t1, v);
    x64_cmpps(a, X64_CMP_LT, t1, X_F255); /* v < 255, ordered */
    x64_movaps(a, t2, X_ZERO);
    x64_cmpps(a, X64_CMP_LT, t2, v); /* 0 < v, ordered */
    x64_cvttps2dq(a, v, v);
    x64_pop_rr(a, X64_PAND, v, t1);
    x64_pop_rr(a, X64_PANDN, t1, X_D255); /* 255 where not below it */
    x64_pop_rr(a, X64_POR, v, t1);
    x64_pop_rr(a, X64_PAND, v, t2);
}

/* eax = the ARGB8888 of clamped lanes b g r a. Uses t. */
static void
emit_pack_argb(x64_t *a, int v, int t)
{
    x64_movaps(a, t, v);
    x64_pop_rr(a, X64_PACKSSDW, t, t);
    x64_pop_rr(a, X64_PACKUSWB, t, t);
    x64_movd_from_xmm(a, X64_RAX, t);
}

/* eax = the iterated colour of the attribute vectors p0 (z r g b) and p1 (a sr sg sb). Uses xmm4-xmm7, ecx. */
void
x64jit_color(x64_t *a, int p0, int p1)
{
    x64_movaps(a, 5, p0);
    x64_shufps(a, 5, p1, LANES(1, 1, 0, 0)); /* r r a a */
    x64_movaps(a, 4, p0);
    x64_shufps(a, 4, 5, LANES(3, 2, 0, 2)); /* b g r a */
    x64jit_clamp255(a, 4, 6, 7);
    emit_pack_argb(a, 4, 5);
}

/* ecx = the specular adds of p1 (a sr sg sb), each channel clamp255'd, alpha's 0. Uses xmm4, xmm6 and xmm7. */
void
x64jit_specular_adds(x64_t *a, int p1)
{
    x64_movaps(a, 4, p1);
    x64_shufps(a, 4, 4, LANES(3, 2, 1, 0)); /* sb sg sr a */
    x64jit_clamp255(a, 4, 6, 7);
    x64_pop_rr(a, X64_PACKSSDW, 4, 4);
    x64_pop_rr(a, X64_PACKUSWB, 4, 4);
    x64_movd_from_xmm(a, X64_RCX, 4);
    x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xffffff); /* alpha unchanged */
}

/* eax += the adds in ecx per channel, saturating, as apply_specular. Uses xmm6 and xmm7. */
void
x64jit_add_specular(x64_t *a)
{
    x64_movd_to_xmm(a, 0, 6, X64_RCX);
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pop_rr(a, X64_PADDUSB, 7, 6);
    x64_movd_from_xmm(a, X64_RAX, 7);
}

/* dst (a general register) = the ARGB8888 of the raw pixel in it, as gfx3d_unpack_color. Uses ecx, r11 and r8. */
void
x64jit_unpack(x64_t *a, const gfx3d_jit_layout_t *l, int dst)
{
    static const unsigned int at8888[4] = { 24, 16, 8, 0 };

    x64_mov_rr(a, 0, X64_R11, dst);
    x64_mov_ri32(a, dst, 0);
    for (int c = 0; c < 4; c++) {
        const unsigned int bits = l->ch[c].bits;

        if (!bits) {
            x64_alu_ri(a, X64_OR, 0, dst, (int32_t) (0xffu << at8888[c]));
            continue;
        }
        x64_mov_rr(a, 0, X64_RCX, X64_R11);
        if (l->ch[c].at)
            x64_shr(a, 0, X64_RCX, (uint8_t) l->ch[c].at);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) ((1u << bits) - 1));
        if (bits == 1)
            x64_imul_rri(a, 0, X64_RCX, X64_RCX, 0xff);
        else if (bits < 8) {
            /* the top bits again below: expand5, expand6, or * 17 for 4 bits */
            x64_mov_rr(a, 0, X64_R8, X64_RCX);
            x64_shl(a, 0, X64_RCX, (uint8_t) (8 - bits));
            x64_shr(a, 0, X64_R8, (uint8_t) (2 * bits - 8));
            x64_alu_rr(a, X64_OR, 0, X64_RCX, X64_R8);
        }
        if (at8888[c])
            x64_shl(a, 0, X64_RCX, (uint8_t) at8888[c]);
        x64_alu_rr(a, X64_OR, 0, dst, X64_RCX);
    }
}

/* eax = the pixel of ARGB8888 eax packed into the layout, as gfx3d_pack_color. Uses ecx and edx. */
void
x64jit_pack(x64_t *a, const gfx3d_jit_layout_t *l)
{
    static const unsigned int at8888[4] = { 24, 16, 8, 0 };

    if (gfx3d_jit_layout_is(l, GFX3D_FMT_ARGB8888))
        return;
    if (gfx3d_jit_layout_is(l, GFX3D_FMT_XRGB8888)) {
        x64_alu_ri(a, X64_AND, 0, X64_RAX, 0xffffff);
        return;
    }
    x64_mov_ri32(a, X64_RDX, 0);
    for (int c = 0; c < 4; c++) {
        if (!l->ch[c].bits)
            continue;
        x64_mov_rr(a, 0, X64_RCX, X64_RAX);
        if (at8888[c])
            x64_shr(a, 0, X64_RCX, (uint8_t) at8888[c]);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xff);
        x64_shr(a, 0, X64_RCX, (uint8_t) (8 - l->ch[c].bits));
        if (l->ch[c].at)
            x64_shl(a, 0, X64_RCX, (uint8_t) l->ch[c].at);
        x64_alu_rr(a, X64_OR, 0, X64_RDX, X64_RCX);
    }
    x64_mov_rr(a, 0, X64_RAX, X64_RDX);
}

/* xmm x = the blend factor f in words b g r a, from the source words in xmm4, the destination words in xmm5 and the
   blend's constant, as blend_factor; t is scratch. Uses ecx. */
static void
emit_factor(x64_t *a, gfx3d_blend_t f, uint32_t constant, int x, int t)
{
    switch (f) {
        case GFX3D_BLEND_ZERO:
            x64_pop_rr(a, X64_PXOR, x, x);
            break;
        case GFX3D_BLEND_SRC_COLOR:
        case GFX3D_BLEND_DST_COLOR:
            x64_movaps(a, x, (f == GFX3D_BLEND_SRC_COLOR) ? 4 : 5);
            break;
        case GFX3D_BLEND_INV_SRC_COLOR:
        case GFX3D_BLEND_INV_DST_COLOR:
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, (f == GFX3D_BLEND_INV_SRC_COLOR) ? 4 : 5);
            break;
        case GFX3D_BLEND_SRC_ALPHA:
        case GFX3D_BLEND_DST_ALPHA:
            x64_pshuflw(a, x, (f == GFX3D_BLEND_SRC_ALPHA) ? 4 : 5, 0xff);
            break;
        case GFX3D_BLEND_INV_SRC_ALPHA:
        case GFX3D_BLEND_INV_DST_ALPHA:
            x64_pshuflw(a, t, (f == GFX3D_BLEND_INV_SRC_ALPHA) ? 4 : 5, 0xff);
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, t);
            break;
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            /* min(sa, 255 - da) for colour, 255 for alpha */
            x64_pshuflw(a, t, 5, 0xff);
            x64_movaps(a, x, X_W255);
            x64_pop_rr(a, X64_PSUBW, x, t);
            x64_pshuflw(a, t, 4, 0xff);
            x64_pop_rr(a, X64_PMINSW, x, t);
            x64_mov_ri32(a, X64_RCX, 0xff);
            x64_pinsrw(a, x, X64_RCX, 3);
            break;
        case GFX3D_BLEND_CONST_COLOR:
        case GFX3D_BLEND_INV_CONST_COLOR:
        case GFX3D_BLEND_CONST_ALPHA:
        case GFX3D_BLEND_INV_CONST_ALPHA:
            /* the factor's bytes, known as the span compiles */
            x64_mov_ri32(a, X64_RCX, gfx3d_constant_factor(f, constant));
            x64_movd_to_xmm(a, 0, x, X64_RCX);
            x64_pop_rr(a, X64_PUNPCKLBW, x, X_ZERO);
            break;
        default:
            x64_movaps(a, x, X_W255);
            break;
    }
}

/* xmm x = mul8 of the words of x and c: (x * c + 127) / 255. */
static void
emit_mul8(x64_t *a, int x, int c)
{
    x64_pop_rr(a, X64_PMULLW, x, c);
    x64_pop_rr(a, X64_PADDW, x, X_W127);
    x64_pop_rr(a, X64_PMULHUW, x, X_W8081);
    x64_sse_shift(a, 0x71, 2, x, 7);
}

/* xmm x = the words of x weighed by those of c as gfx3d_weigh weighs them under the product: rounded or truncated
   by 255, or by 256 with c + 1; every product of a channel and a factor fits a word. Uses xmm9. */
static void
emit_weigh(x64_t *a, gfx3d_product_t product, int x, int c)
{
    if (product == GFX3D_PRODUCT_SHIFT) {
        x64_pop_rr(a, X64_PCMPEQD, X_T2, X_T2);
        x64_sse_shift(a, 0x71, 2, X_T2, 15); /* psrlw: 1 */
        x64_pop_rr(a, X64_PADDW, x, X_T2);
        x64_pop_rr(a, X64_PMULLW, x, c);
        x64_sse_shift(a, 0x71, 2, x, 8); /* psrlw */
        return;
    }
    if (product == GFX3D_PRODUCT_ROUND) {
        emit_mul8(a, x, c);
        return;
    }
    x64_pop_rr(a, X64_PMULLW, x, c);
    x64_pop_rr(a, X64_PMULHUW, x, X_W8081);
    x64_sse_shift(a, 0x71, 2, x, 7);
}

/* eax = the sum of xmm6's source factor times xmm4's source and xmm7's destination factor times xmm5's
   destination, word lanes each, rounded once by 255 as blend_sum_once: (n + 127) / 255 is (2n + 255) / 510, which
   lies 1/510 or more from an integer, as a float times C_RCP and truncated. */
static void
emit_sum_once(x64_t *a, int wrap)
{
    x64_pop_rr(a, X64_PUNPCKLWD, 4, 5);
    x64_pop_rr(a, X64_PUNPCKLWD, 6, 7);
    x64_pop_rr(a, X64_PMADDWD, 4, 6);
    x64_sse_shift(a, 0x72, 6, 4, 1); /* pslld */
    x64_pop_rr(a, X64_PADDD, 4, X_D255);
    x64_cvtdq2ps(a, 4, 4);
    x64_sse_rm(a, X64_PS, 0, 0x59, 4, frame(C_RCP)); /* mulps */
    x64_cvttps2dq(a, 4, 4);
    if (wrap)
        x64_pop_rr(a, X64_PAND, 4, X_D255); /* modulo 256 */
    x64_pop_rr(a, X64_PACKSSDW, 4, 4);
    x64_pop_rr(a, X64_PACKUSWB, 4, 4);
    x64_movd_from_xmm(a, X64_RAX, 4);
}

/* eax = blend of the source eax and the destination edx, as blend: each channel src and dst weighed by their factors
   under the product and put together by the operation, or their sum rounded once (GFX3D_BLEND_SUM_ONCE), or the
   lesser or greater of src and dst, wrapped by a mask or clamped to 0-255 by the signed packing. Uses xmm4-xmm7, xmm9,
   xmm11 and ecx. */
void
x64jit_blend(x64_t *a, const gfx3d_state_t *st)
{
    x64_movd_to_xmm(a, 0, 4, X64_RAX);
    x64_pop_rr(a, X64_PUNPCKLBW, 4, X_ZERO);
    x64_movd_to_xmm(a, 0, 5, X64_RDX);
    x64_pop_rr(a, X64_PUNPCKLBW, 5, X_ZERO);
    if ((st->blend_op == GFX3D_BLEND_OP_MIN) || (st->blend_op == GFX3D_BLEND_OP_MAX)) {
        x64_pop_rr(a, (st->blend_op == GFX3D_BLEND_OP_MIN) ? X64_PMINSW : X64_PMAXSW, 4, 5);
        x64_pop_rr(a, X64_PACKUSWB, 4, 4);
        x64_movd_from_xmm(a, X64_RAX, 4);
        return;
    }
    emit_factor(a, st->blend_src, st->blend_color, 6, X_T2);
    if ((st->blend_arithmetic == GFX3D_BLEND_SUM_ONCE) && (st->blend_op == GFX3D_BLEND_OP_ADD)) {
        emit_factor(a, st->blend_dst, st->blend_color, 7, X_T3);
        emit_sum_once(a, st->blend_wrap);
        return;
    }
    emit_weigh(a, st->blend_product, 6, 4);
    emit_factor(a, st->blend_dst, st->blend_color, 7, X_T3);
    emit_weigh(a, st->blend_product, 7, 5);
    if (st->blend_op == GFX3D_BLEND_OP_SUBTRACT)
        x64_pop_rr(a, X64_PSUBW, 6, 7);
    else if (st->blend_op == GFX3D_BLEND_OP_REVERSE_SUBTRACT) {
        x64_pop_rr(a, X64_PSUBW, 7, 6);
        x64_movaps(a, 6, 7);
    } else
        x64_pop_rr(a, X64_PADDW, 6, 7);
    if (st->blend_wrap)
        x64_pop_rr(a, X64_PAND, 6, X_W255); /* modulo 256 */
    x64_pop_rr(a, X64_PACKUSWB, 6, 6);
    x64_movd_from_xmm(a, X64_RAX, 6);
}

/* eax's alpha = dest_alpha(mode, the alpha before blending in edi, the destination's alpha in edx's top byte). Uses
   ecx. */
void
x64jit_dest_alpha(x64_t *a, gfx3d_dest_alpha_t mode)
{
    switch (mode) {
        case GFX3D_DEST_ALPHA_ZERO:
            x64_mov_ri32(a, X64_RCX, 0);
            break;
        case GFX3D_DEST_ALPHA_ONE:
            x64_mov_ri32(a, X64_RCX, 0xff);
            break;
        case GFX3D_DEST_ALPHA_INV_SRC:
            x64_mov_ri32(a, X64_RCX, 0xff);
            x64_alu_rr(a, X64_SUB, 0, X64_RCX, X64_RDI);
            break;
        case GFX3D_DEST_ALPHA_DST:
            x64_mov_rr(a, 0, X64_RCX, X64_RDX);
            x64_shr(a, 0, X64_RCX, 24);
            break;
        case GFX3D_DEST_ALPHA_INV_DST:
            x64_mov_rr(a, 0, X64_RCX, X64_RDX);
            x64_shr(a, 0, X64_RCX, 24);
            x64_alu_ri(a, X64_XOR, 0, X64_RCX, 0xff);
            break;
        default:
            x64_mov_rr(a, 0, X64_RCX, X64_RDI);
            break;
    }
    x64_shl(a, 0, X64_RCX, 24);
    x64_alu_ri(a, X64_AND, 0, X64_RAX, 0xffffff);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
}

/* eax += the bytes of xmm6 per channel, saturating: add_step_fraction's adds. Uses xmm7. */
void
x64jit_add_steps(x64_t *a)
{
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pop_rr(a, X64_PADDUSB, 7, 6);
    x64_movd_from_xmm(a, X64_RAX, 7);
}

/* eax's colour channels spread over the bits the target keeps of each, then the threshold in cl added, as
   spread_full_range: v = (up - (c >> 4) + (c >> (12 - b)) - lo + t) >> 4 in the channel's top b bits, up being
   c << (b - 4) or c >> (4 - b), lo a 5-bit green's 1 where c has bit 3 set and bit 6 clear under green_less. Uses ecx,
   edx, edi and r8d. */
void
x64jit_full_range(x64_t *a, gfx3d_format_t format, int green_less)
{
    unsigned int bits[3];

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return;
    x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xff);
    for (unsigned int i = 0; i < 3; i++) {
        const unsigned int sh = 16 - 8 * i;
        const unsigned int b  = bits[i];

        x64_mov_rr(a, 0, X64_RDX, X64_RAX); /* edx = c */
        if (sh)
            x64_shr(a, 0, X64_RDX, (uint8_t) sh);
        x64_alu_ri(a, X64_AND, 0, X64_RDX, 0xff);
        x64_mov_rr(a, 0, X64_RDI, X64_RDX); /* edi = up */
        if (b > 4)
            x64_shl(a, 0, X64_RDI, (uint8_t) (b - 4));
        else if (b < 4)
            x64_shr(a, 0, X64_RDI, (uint8_t) (4 - b));
        x64_mov_rr(a, 0, X64_R8, X64_RDX);
        x64_shr(a, 0, X64_R8, 4);
        x64_alu_rr(a, X64_SUB, 0, X64_RDI, X64_R8);
        x64_mov_rr(a, 0, X64_R8, X64_RDX);
        x64_shr(a, 0, X64_R8, (uint8_t) (12 - b));
        x64_alu_rr(a, X64_ADD, 0, X64_RDI, X64_R8);
        if (green_less && (i == 1) && (b == 5)) {
            x64_mov_rr(a, 0, X64_R8, X64_RDX);
            x64_shr(a, 0, X64_R8, 6);
            x64_alu_ri(a, X64_XOR, 0, X64_R8, -1);
            x64_shr(a, 0, X64_RDX, 3);
            x64_alu_rr(a, X64_AND, 0, X64_R8, X64_RDX);
            x64_alu_ri(a, X64_AND, 0, X64_R8, 1);
            x64_alu_rr(a, X64_SUB, 0, X64_RDI, X64_R8);
        }
        x64_alu_rr(a, X64_ADD, 0, X64_RDI, X64_RCX);
        x64_shr(a, 0, X64_RDI, 4);
        x64_shl(a, 0, X64_RDI, (uint8_t) (8 - b + sh));
        x64_alu_ri(a, X64_AND, 0, X64_RAX, (int32_t) ~(0xffu << sh));
        x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RDI);
    }
}

/* eax's red held to max in the bits the target keeps of it, as limit_red. Uses edx and edi. */
void
x64jit_limit_red(x64_t *a, gfx3d_format_t format, uint32_t max)
{
    unsigned int bits[3];

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return;
    x64_mov_rr(a, 0, X64_RDX, X64_RAX);
    x64_shr(a, 0, X64_RDX, (uint8_t) (24 - bits[0]));
    x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) ((1u << bits[0]) - 1)); /* the red the target keeps */
    x64_mov_rr(a, 0, X64_RDI, X64_RAX);
    x64_alu_ri(a, X64_AND, 0, X64_RDI, (int32_t) ~0xff0000u);
    x64_alu_ri(a, X64_OR, 0, X64_RDI, (int32_t) (max << (24 - bits[0])));
    x64_alu_ri(a, X64_CMP, 0, X64_RDX, (int32_t) max);
    x64_cmov(a, X64_CC_A, 0, X64_RAX, X64_RDI);
}

/* Writes value (a register) at [rbx + addr] under mask, as gfx3d_write_mem: (old & ~mask) | (value & mask). Uses
   edx. */
void
x64jit_masked_store(x64_t *a, unsigned int bytes, int addr, int value, uint32_t mask)
{
    const uint32_t  all = (bytes == 2) ? 0xffff : 0xffffffff;
    const x64_mem_t at  = x64_at_index(X64_RBX, addr, 0, 0);

    if ((mask & all) == all) {
        x64_store(a, bytes * 8, at, value);
        return;
    }
    x64_load(a, bytes * 8, X64_RDX, at);
    x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) ~mask);
    x64_alu_ri(a, X64_AND, 0, value, (int32_t) mask);
    x64_alu_rr(a, X64_OR, 0, X64_RDX, value);
    x64_store(a, bytes * 8, at, X64_RDX);
}
