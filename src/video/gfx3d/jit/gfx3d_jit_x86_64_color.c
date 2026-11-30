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
#include "jit/gfx3d_jit_x86_64.h"
int
x64jit_layout_of(gfx3d_format_t format, layout_t *l)
{
    static const layout_t table[] = {
        [GFX3D_FMT_RGB565]   = { 2, { { 0, 0 }, { 5, 11 }, { 6, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB1555] = { 2, { { 1, 15 }, { 5, 10 }, { 5, 5 }, { 5, 0 } } },
        [GFX3D_FMT_XRGB1555] = { 2, { { 0, 0 }, { 5, 10 }, { 5, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB4444] = { 2, { { 4, 12 }, { 4, 8 }, { 4, 4 }, { 4, 0 } }  },
        [GFX3D_FMT_XRGB8888] = { 4, { { 0, 0 }, { 8, 16 }, { 8, 8 }, { 8, 0 } }  },
        [GFX3D_FMT_ARGB8888] = { 4, { { 8, 24 }, { 8, 16 }, { 8, 8 }, { 8, 0 } } },
    };

    if (((size_t) format >= (sizeof(table) / sizeof(table[0]))) || !table[format].bytes)
        return 0;
    *l = table[format];
    return 1;
}

/* Each float lane of v clamped as clamp255 does: 0 when v <= 0, 255 when v >= 255, else (int) v, NaN and the
   unrepresentable taking the conversion's INT_MIN as in C. Uses t1 and t2. */
void
x64jit_clamp255(x64_t *a, int v, int t1, int t2)
{
    x64_movaps(a, t1, v);
    x64_cmpps(a, X64_CMP_LE, t1, X_ZERO); /* v <= 0, ordered */
    x64_movaps(a, t2, X_F255);
    x64_cmpps(a, X64_CMP_LE, t2, v); /* 255 <= v, ordered */
    x64_cvttps2dq(a, v, v);
    x64_pop_rr(a, X64_PANDN, t1, v); /* ~(v <= 0) & int */
    x64_movaps(a, v, t2);
    x64_pop_rr(a, X64_PANDN, v, t1); /* ~(v >= 255) & that */
    x64_pop_rr(a, X64_PAND, t2, X_D255);
    x64_pop_rr(a, X64_POR, v, t2);
}

/* eax = the ARGB8888 of clamped lanes b g r a, as attr_color builds it with 32-bit shifts: a lane holding INT_MIN
   adds nothing, except b's, whose top bit lands in bit 31. Uses t and ecx. */
static void
emit_pack_argb(x64_t *a, int v, int t)
{
    x64_movaps(a, t, v);
    x64_pop_rr(a, X64_PACKSSDW, t, t);
    x64_pop_rr(a, X64_PACKUSWB, t, t);
    x64_movd_from_xmm(a, X64_RAX, t);
    x64_movd_from_xmm(a, X64_RCX, v);
    x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) 0x80000000u);
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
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

/* eax += the specular colour of p1 (a sr sg sb) per channel, saturating, as apply_specular: a NaN or unrepresentable
   specular channel, whose clamp gives INT_MIN, saturates. Uses xmm4-xmm7, ecx. */
void
x64jit_specular(x64_t *a, int p1)
{
    x64_movaps(a, 4, p1);
    x64_shufps(a, 4, 4, LANES(3, 2, 1, 0)); /* sb sg sr a */
    x64jit_clamp255(a, 4, 6, 7);
    x64_pop_rr(a, X64_PCMPEQD, 6, 6);
    x64_sse_shift(a, 0x72, 6, 6, 31); /* INT_MIN in each lane */
    x64_pop_rr(a, X64_PCMPEQD, 6, 4);
    x64_movaps(a, 7, 6);
    x64_pop_rr(a, X64_PANDN, 6, 4); /* the lanes that are not INT_MIN */
    x64_pop_rr(a, X64_PAND, 7, X_D255);
    x64_pop_rr(a, X64_POR, 6, 7);
    x64_pop_rr(a, X64_PACKSSDW, 6, 6);
    x64_pop_rr(a, X64_PACKUSWB, 6, 6);
    x64_movd_from_xmm(a, X64_RCX, 6);
    x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xffffff); /* alpha unchanged */
    x64_movd_to_xmm(a, 0, 6, X64_RCX);
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pop_rr(a, X64_PADDUSB, 7, 6);
    x64_movd_from_xmm(a, X64_RAX, 7);
}

/* dst (a general register) = the ARGB8888 of the raw pixel in it, as gfx3d_unpack_color. Uses ecx, r11 and r8. */
void
x64jit_unpack(x64_t *a, const layout_t *l, int dst)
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
x64jit_pack(x64_t *a, const layout_t *l)
{
    static const unsigned int at8888[4] = { 24, 16, 8, 0 };

    if ((l->bytes == 4) && (l->ch[0].bits == 8))
        return;
    if (l->bytes == 4) {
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

/* xmm x = the blend factor f in words b g r a, from the source words in xmm4 and the destination words in xmm5, as
   blend_factor; t is scratch. */
static void
emit_factor(x64_t *a, gfx3d_blend_t f, int x, int t)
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

/* eax = blend of the source eax and the destination edx, as blend: each channel min(mul8(src, f_src) +
   mul8(dst, f_dst), 255). Uses xmm4-xmm7, xmm9, xmm11 and ecx. */
void
x64jit_blend(x64_t *a, gfx3d_blend_t fsrc, gfx3d_blend_t fdst)
{
    x64_movd_to_xmm(a, 0, 4, X64_RAX);
    x64_pop_rr(a, X64_PUNPCKLBW, 4, X_ZERO);
    x64_movd_to_xmm(a, 0, 5, X64_RDX);
    x64_pop_rr(a, X64_PUNPCKLBW, 5, X_ZERO);
    emit_factor(a, fsrc, 6, X_T2);
    emit_mul8(a, 6, 4);
    emit_factor(a, fdst, 7, X_T3);
    emit_mul8(a, 7, 5);
    x64_pop_rr(a, X64_PADDW, 6, 7);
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

/* The adds of add_step_fraction for a step fraction d, as one dword of bytes b g r 0; 0 for a target it leaves. */
uint32_t
x64jit_step_adds(gfx3d_format_t format, uint32_t d)
{
    unsigned int bits[3];
    uint32_t     adds = 0;

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return 0;
    for (unsigned int i = 0; i < 3; i++)
        adds |= ((d * (256u >> bits[i])) >> 4) << (16 - 8 * i);
    return adds;
}

/* eax += the bytes of xmm6 per channel, saturating: add_step_fraction's adds. Uses xmm7. */
void
x64jit_add_steps(x64_t *a)
{
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pop_rr(a, X64_PADDUSB, 7, 6);
    x64_movd_from_xmm(a, X64_RAX, 7);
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
