/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the x86-64 span compiler.
 *
 *          A compiled span does for one row what gfx3d_shade_span does
 *          for the state it was compiled for, with every choice the state
 *          makes taken at compile time: the same float steps in the same
 *          order, the same clamps and conversions, the same integer
 *          arithmetic. The interpreter is the reference and verify mode
 *          compares the two. States the compiler does not cover are
 *          refused and stay on the interpreter.
 *
 *          Covered: untextured rows without fog, flat or Gouraud, with
 *          specular, alpha test, depth test and write (16, 24 or 32
 *          bits), blending with every factor, every destination alpha,
 *          dither and rounding, into RGB565, ARGB1555, XRGB1555,
 *          ARGB4444, XRGB8888 or ARGB8888 under any write mask, buffers
 *          stored row by row.
 *
 *          The interpolated attributes are four vectors of the 15 floats
 *          of gfx3d_attr_t: z r g b, a sr sg sb, fog s0 t0 w0, s1 t1 w1.
 *          One addps a vector steps every field with the same float add
 *          the interpreter does field by field. Colours are clamped four
 *          channels at once, and blended, lit and dithered in SSE2
 *          integer lanes; mul8's division by 255 is a multiply by 0x8081
 *          and a shift by 23, exact for every product it is given.
 *
 *          The row's pixels are written only after a check that every
 *          one lies in video memory without the 32-bit address wrapping;
 *          a row that fails it, rare, is shaded by the interpreter, which
 *          drops each pixel outside instead.
 *
 *          Registers in the loop: rbx video memory, r12 x, r13 the end,
 *          r14 the colour address, r15 the depth address, rbp this row's
 *          dither adds, esi the depth to write, r9 the rounding adds,
 *          r10 a flat colour; xmm0-xmm1 the attribute vectors in use,
 *          xmm4-xmm7, xmm9 and xmm11 scratch, xmm8 zero, xmm10 255.0 in
 *          each lane, xmm12 the dword 255 in each lane, xmm13-xmm15 the
 *          words 255, 127 and 0x8081. Both the System V and the Win64
 *          conventions are generated; on Win64 xmm6-xmm15, rsi and rdi
 *          are callee-saved and kept.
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
#include "jit/gfx3d_jit.h"
#include "jit/gfx3d_x86_64.h"

#ifdef _WIN32
#    define WIN64_ABI 1
#else
#    define WIN64_ABI 0
#endif

/* the attributes as four vectors of four floats */
_Static_assert(sizeof(gfx3d_attr_t) == 15 * sizeof(float), "gfx3d_attr_t is 15 floats");
_Static_assert(offsetof(gfx3d_attr_t, a) == 16, "a starts the second vector");
_Static_assert(offsetof(gfx3d_attr_t, fog) == 32, "fog starts the third vector");

/* the call's arguments, kept in the frame for the interpreter fallback */
enum {
    ARG_MEM,
    ARG_STATE,
    ARG_Y,
    ARG_X0,
    ARG_X1,
    ARG_START,
    ARG_DX,
    ARG_DY,
    ARG_COUNT
};

/* The frame, from rsp up; every block 16-byte aligned. */
#define PUSHED    (WIN64_ABI ? 8 : 6)
#define OUTGOING  (WIN64_ABI ? 64 : 16) /* the fallback call's stack arguments, and Win64's shadow space */
#define SLOT(i)   (OUTGOING + 8 * (i))
#define START     (SLOT(ARG_COUNT)) /* start's attributes, 4 vectors */
#define STEP      (START + 64)      /* dx's attributes, 4 vectors */
#define DITHER    (STEP + 64)       /* the dither adds, 4 rows of 4 dwords */
#define ONE       (DITHER + 64)     /* 1.0f */
#define ZMAX      (ONE + 16)        /* the largest depth, a double */
#define XMM_SAVE  (ZMAX + 16)       /* Win64: xmm6-xmm15 */
#define FRAME_RAW (XMM_SAVE + (WIN64_ABI ? 160 : 0))
/* 16-byte aligned at the fallback call: the return address and the pushes are 8 * (PUSHED + 1) bytes */
#define FRAME (FRAME_RAW + ((16 - ((FRAME_RAW + 8 * (PUSHED + 1)) % 16)) % 16))

/* registers named for what they hold */
#define X_P0    0
#define X_P1    1
#define X_ZERO  8
#define X_T2    9
#define X_F255  10
#define X_T3    11
#define X_D255  12
#define X_W255  13
#define X_W127  14
#define X_W8081 15

/* shufps lane selectors */
#define LANES(l0, l1, l2, l3) ((uint8_t) ((l0) | ((l1) << 2) | ((l2) << 4) | ((l3) << 6)))

static const int pushed[] = { X64_RBX, X64_RBP, X64_R12, X64_R13, X64_R14, X64_R15, X64_RSI, X64_RDI };

static x64_mem_t
frame(int32_t disp)
{
    return x64_at(X64_RSP, disp);
}

/* Where argument i arrives: a register, or the stack above the return address. */
static void
load_incoming(x64_t *a, int dst, int i)
{
#if WIN64_ABI
    static const int regs[] = { X64_RCX, X64_RDX, X64_R8, X64_R9 };
#else
    static const int regs[] = { X64_RDI, X64_RSI, X64_RDX, X64_RCX, X64_R8, X64_R9 };
#endif
    const int nregs = (int) (sizeof(regs) / sizeof(regs[0]));

    if (i < nregs)
        x64_mov_rr(a, 1, dst, regs[i]);
    else
        x64_load(a, 64, dst, frame(FRAME + 8 * PUSHED + 8 + (WIN64_ABI ? 32 : 0) + 8 * (i - nregs)));
}

/* The arguments back where gfx3d_shade_span takes them, from the frame. */
static void
load_outgoing(x64_t *a)
{
#if WIN64_ABI
    static const int regs[] = { X64_RCX, X64_RDX, X64_R8, X64_R9 };
#else
    static const int regs[] = { X64_RDI, X64_RSI, X64_RDX, X64_RCX, X64_R8, X64_R9 };
#endif
    const int nregs = (int) (sizeof(regs) / sizeof(regs[0]));

    for (int i = 0; i < ARG_COUNT; i++)
        if (i < nregs)
            x64_load(a, 64, regs[i], frame(SLOT(i)));
        else {
            x64_load(a, 64, X64_RAX, frame(SLOT(i)));
            x64_store(a, 64, frame((WIN64_ABI ? 32 : 0) + 8 * (i - nregs)), X64_RAX);
        }
}

/* How a target format holds ARGB8888: each channel's top bits at a position; a channel of 0 bits is dropped on
   packing and reads back as 255. */
typedef struct layout_t {
    unsigned int bytes;
    struct {
        unsigned int bits;
        unsigned int at;
    } ch[4]; /* a, r, g, b */
} layout_t;

static int
layout_of(gfx3d_format_t format, layout_t *l)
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

/* What this compiler covers; see the top of the file. */
static int
covered(const gfx3d_state_t *st, layout_t *layout)
{
    const int depth = st->depth_test || st->depth_write;

    if (st->textures || st->combine || st->fog)
        return 0;
    if (!layout_of(st->color_format, layout) || st->color_buffer.tiled || (st->color_buffer.pitch > 0x7fffffff))
        return 0;
    if (depth
        && (st->depth_buffer.tiled || (st->depth_buffer.pitch > 0x7fffffff)
            || ((st->depth_bits != 16) && (st->depth_bits != 24) && (st->depth_bits != 32))))
        return 0;
    return 1;
}

/* Each float lane of v clamped as clamp255 does: 0 when v <= 0, 255 when v >= 255, else (int) v, NaN and the
   unrepresentable taking the conversion's INT_MIN as in C. Uses t1 and t2. */
static void
emit_clamp255(x64_t *a, int v, int t1, int t2)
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
static void
emit_color(x64_t *a, int p0, int p1)
{
    x64_movaps(a, 5, p0);
    x64_shufps(a, 5, p1, LANES(1, 1, 0, 0)); /* r r a a */
    x64_movaps(a, 4, p0);
    x64_shufps(a, 4, 5, LANES(3, 2, 0, 2)); /* b g r a */
    emit_clamp255(a, 4, 6, 7);
    emit_pack_argb(a, 4, 5);
}

/* eax += the specular colour of p1 (a sr sg sb) per channel, saturating, as apply_specular: a NaN or unrepresentable
   specular channel, whose clamp gives INT_MIN, saturates. Uses xmm4-xmm7, ecx. */
static void
emit_specular(x64_t *a, int p1)
{
    x64_movaps(a, 4, p1);
    x64_shufps(a, 4, 4, LANES(3, 2, 1, 0)); /* sb sg sr a */
    emit_clamp255(a, 4, 6, 7);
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
static void
emit_unpack(x64_t *a, const layout_t *l, int dst)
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
static void
emit_pack(x64_t *a, const layout_t *l)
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
static void
emit_blend(x64_t *a, gfx3d_blend_t fsrc, gfx3d_blend_t fdst)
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
static void
emit_dest_alpha(x64_t *a, gfx3d_dest_alpha_t mode)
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
static uint32_t
step_adds(gfx3d_format_t format, uint32_t d)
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
static void
emit_add_steps(x64_t *a)
{
    x64_movd_to_xmm(a, 0, 7, X64_RAX);
    x64_pop_rr(a, X64_PADDUSB, 7, 6);
    x64_movd_from_xmm(a, X64_RAX, 7);
}

/* Writes value (a register) at [rbx + addr] under mask, as gfx3d_write_mem: (old & ~mask) | (value & mask). Uses
   edx. */
static void
emit_masked_store(x64_t *a, unsigned int bytes, int addr, int value, uint32_t mask)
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

/* Checks the row's last byte of a buffer against the memory size in r10 (falls to 'fallback'), and leaves the
   address of pixel xs in dst. eax holds y, r12 xs, r13 xe. */
static void
emit_row_range(x64_t *a, const gfx3d_buffer_t *b, unsigned int bytes, int dst, size_t *fallback)
{
    x64_mov_rr(a, 0, X64_RCX, X64_RAX); /* y, zero-extended */
    x64_imul_rri(a, 1, X64_RCX, X64_RCX, (int32_t) b->pitch);
    x64_mov_ri32(a, X64_RDX, b->offset);
    x64_alu_rr(a, X64_ADD, 1, X64_RCX, X64_RDX); /* the row's address, 64 bits */
    x64_mov_rr(a, 0, X64_RDX, X64_R13);
    x64_imul_rri(a, 1, X64_RDX, X64_RDX, (int32_t) bytes);
    x64_alu_rr(a, X64_ADD, 1, X64_RDX, X64_RCX);
    x64_alu_rr(a, X64_CMP, 1, X64_RDX, X64_R10); /* one past the last byte <= size */
    *fallback = x64_jcc(a, X64_CC_A);
    x64_mov_rr(a, 0, dst, X64_R12);
    x64_imul_rri(a, 1, dst, dst, (int32_t) bytes);
    x64_alu_rr(a, X64_ADD, 1, dst, X64_RCX);
}

/* A jump taken when compare(func, eax, ecx) fails, as gfx3d_compare; returns 0 when it never fails. */
static int
emit_compare_fail(x64_t *a, gfx3d_compare_t func, size_t *fail)
{
    static const x64_cc_t fails[] = {
        [GFX3D_CMP_LESS]          = X64_CC_AE,
        [GFX3D_CMP_EQUAL]         = X64_CC_NE,
        [GFX3D_CMP_LESS_EQUAL]    = X64_CC_A,
        [GFX3D_CMP_GREATER]       = X64_CC_BE,
        [GFX3D_CMP_NOT_EQUAL]     = X64_CC_E,
        [GFX3D_CMP_GREATER_EQUAL] = X64_CC_B,
    };

    if (func == GFX3D_CMP_NEVER) {
        *fail = x64_jmp(a);
        return 1;
    }
    if ((func < GFX3D_CMP_LESS) || (func > GFX3D_CMP_GREATER_EQUAL))
        return 0; /* ALWAYS, and anything else compares true */
    x64_alu_rr(a, X64_CMP, 0, X64_RAX, X64_RCX);
    *fail = x64_jcc(a, fails[func]);
    return 1;
}

/* The attribute block at src (a pointer register) copied into the frame at dst as four vectors, the 16th float 0. */
static void
emit_copy_attributes(x64_t *a, int src, int32_t dst)
{
    for (int i = 0; i < 7; i++) {
        x64_load(a, 64, X64_RCX, x64_at(src, 8 * i));
        x64_store(a, 64, frame(dst + 8 * i), X64_RCX);
    }
    x64_load(a, 32, X64_RCX, x64_at(src, 56));
    x64_store(a, 64, frame(dst + 56), X64_RCX); /* the last float and a zero */
}

static gfx3d_span_fn
compile_x86_64(uint8_t *code, size_t cap, size_t *used, const gfx3d_state_t *st)
{
    const int          depth  = st->depth_test || st->depth_write;
    const int          reads  = st->blend || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT);
    const unsigned int zbytes = (st->depth_bits == 16) ? 2 : 4;
    const uint32_t     zmax   = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    layout_t           layout;
    x64_t              asm_ = { code, cap, 0, 0 };
    x64_t             *a    = &asm_;
    size_t             exits[3];
    size_t             fallback[4];
    size_t             skips[2];
    size_t             nexit = 0;
    size_t             nfall = 0;
    size_t             nskip = 0;
    size_t             no_step;
    size_t             loop;
    size_t             done;
    size_t             epilogue;
    double             zmax_double = (double) zmax;
    uint64_t           zmax_bits;

    *used = 0;
    if (!covered(st, &layout))
        return NULL;

    /* prologue: callee-saved registers, the frame, the arguments kept */
    for (int i = 0; i < PUSHED; i++)
        x64_push(a, pushed[i]);
    x64_alu_ri(a, X64_SUB, 1, X64_RSP, FRAME);
#if WIN64_ABI
    for (int i = 0; i < 10; i++)
        x64_movups_store(a, frame(XMM_SAVE + 16 * i), 6 + i);
#endif
    for (int i = 0; i < ARG_COUNT; i++) {
        load_incoming(a, X64_RAX, i);
        x64_store(a, 64, frame(SLOT(i)), X64_RAX);
    }

    /* xs = max(x0, clip_left), xe = min(x1, clip_right); nothing to do outside the clip */
    x64_load(a, 32, X64_R12, frame(SLOT(ARG_X0)));
    x64_alu_ri(a, X64_CMP, 0, X64_R12, st->clip_left);
    {
        const size_t ok = x64_jcc(a, X64_CC_GE);

        x64_mov_ri32(a, X64_R12, (uint32_t) st->clip_left);
        x64_patch(a, ok, a->pos);
    }
    x64_load(a, 32, X64_R13, frame(SLOT(ARG_X1)));
    x64_alu_ri(a, X64_CMP, 0, X64_R13, st->clip_right);
    {
        const size_t ok = x64_jcc(a, X64_CC_LE);

        x64_mov_ri32(a, X64_R13, (uint32_t) st->clip_right);
        x64_patch(a, ok, a->pos);
    }
    x64_alu_rr(a, X64_CMP, 0, X64_R12, X64_R13);
    exits[nexit++] = x64_jcc(a, X64_CC_GE);
    x64_load(a, 32, X64_RAX, frame(SLOT(ARG_Y)));
    x64_alu_ri(a, X64_CMP, 0, X64_RAX, st->clip_top);
    exits[nexit++] = x64_jcc(a, X64_CC_L);
    x64_alu_ri(a, X64_CMP, 0, X64_RAX, st->clip_bottom);
    exits[nexit++] = x64_jcc(a, X64_CC_GE);

    /* the whole row in video memory, or the interpreter draws it */
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
    fallback[nfall++] = x64_jcc(a, X64_CC_S); /* y < 0 */
    x64_alu_rr(a, X64_OR, 0, X64_R12, X64_R12);
    fallback[nfall++] = x64_jcc(a, X64_CC_S); /* xs < 0 */
    x64_load(a, 64, X64_R11, frame(SLOT(ARG_MEM)));
    x64_load(a, 64, X64_RBX, x64_at(X64_R11, offsetof(gfx3d_memory_t, base)));
    x64_load(a, 32, X64_R10, x64_at(X64_R11, offsetof(gfx3d_memory_t, size)));
    emit_row_range(a, &st->color_buffer, layout.bytes, X64_R14, &fallback[nfall++]);
    if (depth)
        emit_row_range(a, &st->depth_buffer, zbytes, X64_R15, &fallback[nfall++]);

    /* this row's dither adds, the four of (y & 3, x & 3) */
    if (st->dither) {
        for (int i = 0; i < 16; i++) {
            x64_mov_ri32(a, X64_RCX, step_adds(st->color_format, gfx3d_bayer4[i >> 2][i & 3]));
            x64_store(a, 32, frame(DITHER + 4 * i), X64_RCX);
        }
        x64_mov_rr(a, 0, X64_RCX, X64_RAX);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 3);
        x64_shl(a, 0, X64_RCX, 4);
        x64_lea(a, X64_RBP, x64_at_index(X64_RSP, X64_RCX, 0, DITHER));
    }

    /* constants */
    x64_pop_rr(a, X64_PXOR, X_ZERO, X_ZERO);
    x64_broadcast32(a, X_F255, 0x437f0000, X64_RAX); /* 255.0f */
    x64_broadcast32(a, X_D255, 0xff, X64_RAX);
    x64_broadcast32(a, X_W255, 0x00ff00ff, X64_RAX);
    x64_broadcast32(a, X_W127, 0x007f007f, X64_RAX);
    x64_broadcast32(a, X_W8081, 0x80818081, X64_RAX);
    x64_mov_ri32(a, X64_RAX, 0x3f800000); /* 1.0f */
    x64_store(a, 32, frame(ONE), X64_RAX);
    memcpy(&zmax_bits, &zmax_double, 8);
    x64_mov_ri64(a, X64_RAX, zmax_bits);
    x64_store(a, 64, frame(ZMAX), X64_RAX);

    /* start and dx as vectors in the frame; the attributes at x0 */
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_START)));
    emit_copy_attributes(a, X64_RAX, START);
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_DX)));
    emit_copy_attributes(a, X64_RAX, STEP);
    x64_movaps_load(a, X_P0, frame(START));
    x64_movaps_load(a, X_P1, frame(START + 16));

    /* flat: the colour of start, lit, once */
    if (!st->gouraud) {
        emit_color(a, X_P0, X_P1);
        if (st->specular)
            emit_specular(a, X_P1);
        x64_mov_rr(a, 0, X64_R10, X64_RAX);
    }
    if (st->round && !st->dither)
        x64_mov_ri32(a, X64_R9, step_adds(st->color_format, 8)); /* half a step: truncation rounds */

    /* the attributes stepped to xs, as attr_step(&p, dx, (float) (xs - x0)) does: d * n, then added */
    x64_mov_rr(a, 0, X64_RAX, X64_R12);
    x64_alu_rm(a, X64_SUB, 0, X64_RAX, frame(SLOT(ARG_X0)));
    no_step = x64_jcc(a, X64_CC_E);
    x64_cvtsi2ss(a, 4, X64_RAX);
    x64_pshufd(a, 4, 4, 0);
    for (int v = 0; v < 2; v++) {
        x64_movaps_load(a, 5, frame(STEP + 16 * v));
        x64_mulps(a, 5, 4);
        x64_sse_rr(a, X64_PS, 0, 0x58, v, 5); /* addps */
    }
    x64_patch(a, no_step, a->pos);

    loop = a->pos;
    x64_alu_rr(a, X64_CMP, 0, X64_R12, X64_R13);
    done = x64_jcc(a, X64_CC_GE);

    if (depth) {
        /* z = (uint32_t) ((double) clamp(p.z, 0, 1) * zmax), the clamp keeping a NaN as C's does */
        x64_movaps(a, 4, X_ZERO);
        x64_maxss(a, 4, X_P0);
        x64_movss_load(a, 5, frame(ONE));
        x64_minss(a, 5, 4);
        x64_cvtss2sd(a, 5, 5);
        x64_sse_rm(a, X64_SD, 0, 0x59, 5, frame(ZMAX)); /* mulsd */
        x64_cvttsd2si64(a, X64_RAX, 5);
        x64_mov_rr(a, 0, X64_RSI, X64_RAX); /* the depth to write */
        if (st->depth_test) {
            x64_load(a, zbytes * 8, X64_RCX, x64_at_index(X64_RBX, X64_R15, 0, 0));
            if (zmax != 0xffffffff)
                x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) zmax);
            nskip += (size_t) emit_compare_fail(a, st->depth_func, &skips[nskip]);
        }
    }

    if (st->gouraud) {
        emit_color(a, X_P0, X_P1);
        if (st->specular)
            emit_specular(a, X_P1);
    } else
        x64_mov_rr(a, 0, X64_RAX, X64_R10);

    if (st->alpha_test) {
        /* untextured: the texel's alpha is 255, the diffuse alpha the colour's */
        if (st->alpha_test_input == GFX3D_ALPHA_TEXEL) {
            if (!gfx3d_compare(st->alpha_func, 0xff, st->alpha_ref))
                skips[nskip++] = x64_jmp(a);
        } else {
            x64_mov_rr(a, 0, X64_RDI, X64_RAX);
            x64_shr(a, 0, X64_RAX, 24);
            x64_mov_ri32(a, X64_RCX, st->alpha_ref);
            nskip += (size_t) emit_compare_fail(a, st->alpha_func, &skips[nskip]);
            x64_mov_rr(a, 0, X64_RAX, X64_RDI);
        }
    }

    if (st->depth_write)
        emit_masked_store(a, zbytes, X64_R15, X64_RSI, zmax);

    /* write_color */
    if (reads) {
        x64_mov_rr(a, 0, X64_RDI, X64_RAX);
        x64_shr(a, 0, X64_RDI, 24); /* the alpha before blending */
        x64_load(a, layout.bytes * 8, X64_RDX, x64_at_index(X64_RBX, X64_R14, 0, 0));
        emit_unpack(a, &layout, X64_RDX);
    }
    if (st->blend)
        emit_blend(a, st->blend_src, st->blend_dst);
    if (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT)
        emit_dest_alpha(a, st->dest_alpha);
    if (st->dither) {
        if (step_adds(st->color_format, 15)) {
            x64_mov_rr(a, 0, X64_RCX, X64_R12);
            x64_alu_ri(a, X64_AND, 0, X64_RCX, 3);
            x64_movd_load(a, 6, x64_at_index(X64_RBP, X64_RCX, 2, 0));
            emit_add_steps(a);
        }
    } else if (st->round && step_adds(st->color_format, 8)) {
        x64_movd_to_xmm(a, 0, 6, X64_R9);
        emit_add_steps(a);
    }
    emit_pack(a, &layout);
    emit_masked_store(a, layout.bytes, X64_R14, X64_RAX, st->color_write_mask);

    /* the next pixel, as attr_step(&p, dx, 1.0f) does */
    for (size_t i = 0; i < nskip; i++)
        x64_patch(a, skips[i], a->pos);
    x64_alu_ri(a, X64_ADD, 1, X64_R14, (int32_t) layout.bytes);
    if (depth)
        x64_alu_ri(a, X64_ADD, 1, X64_R15, (int32_t) zbytes);
    x64_addps_mem(a, X_P0, frame(STEP));
    if (st->gouraud)
        x64_addps_mem(a, X_P1, frame(STEP + 16));
    x64_alu_ri(a, X64_ADD, 0, X64_R12, 1);
    x64_patch(a, x64_jmp(a), loop);

    /* the interpreter draws a row that is not wholly in video memory */
    for (size_t i = 0; i < nfall; i++)
        x64_patch(a, fallback[i], a->pos);
    load_outgoing(a);
    x64_mov_ri64(a, X64_RAX, (uint64_t) (uintptr_t) gfx3d_shade_span);
    x64_call_reg(a, X64_RAX);

    epilogue = a->pos;
    x64_patch(a, done, epilogue);
    for (size_t i = 0; i < nexit; i++)
        x64_patch(a, exits[i], epilogue);
#if WIN64_ABI
    for (int i = 0; i < 10; i++)
        x64_movups_load(a, 6 + i, frame(XMM_SAVE + 16 * i));
#endif
    x64_alu_ri(a, X64_ADD, 1, X64_RSP, FRAME);
    for (int i = PUSHED - 1; i >= 0; i--)
        x64_pop(a, pushed[i]);
    x64_ret(a);

    if (a->overflow)
        return NULL;
    *used = a->pos;
    return (gfx3d_span_fn) (void *) code;
}

const gfx3d_jit_compile_t gfx3d_jit_host_compile = compile_x86_64;
