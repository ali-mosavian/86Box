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
 *          order, the same clamps and conversions, the same packing. The
 *          interpreter is the reference and verify mode compares the two.
 *          States the compiler does not cover are refused and stay on the
 *          interpreter.
 *
 *          Covered now: untextured rows, flat or Gouraud, with or without
 *          depth test and write (16, 24 or 32 bits), RGB565, ARGB1555,
 *          XRGB1555, ARGB4444, XRGB8888 and ARGB8888 targets under any
 *          write mask, buffers stored row by row; no blending, alpha
 *          test, fog, specular, dither or rounding.
 *
 *          The row's pixels are written only after a check that every
 *          one lies in video memory without the 32-bit address wrapping;
 *          a row that fails it, rare, is shaded by the interpreter, which
 *          drops each pixel outside instead.
 *
 *          Registers in the loop: rbx video memory, r12 x, r13 the end,
 *          r14 the colour address, r15 the depth address, rbp the step
 *          attributes; xmm1 z, xmm2-xmm5 r, g, b, a, xmm8 0.0, xmm9 1.0,
 *          xmm10 255.0, xmm11 the largest depth as a double. Both the
 *          System V and the Win64 conventions are generated; on Win64
 *          xmm6-xmm11, rsi and rdi are callee-saved and kept.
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

/* the call's arguments, kept in the frame for the interpreter fallback */
enum { ARG_MEM,
       ARG_STATE,
       ARG_Y,
       ARG_X0,
       ARG_X1,
       ARG_START,
       ARG_DX,
       ARG_DY,
       ARG_COUNT };

#define PUSHED    (WIN64_ABI ? 8 : 6)
#define OUTGOING  (WIN64_ABI ? 64 : 16) /* the fallback call's stack arguments, and Win64's shadow space */
#define SLOT(i)   (OUTGOING + 8 * (i))
#define XMM_SAVE  (SLOT(ARG_COUNT)) /* Win64: xmm6-xmm11, 16 bytes each */
#define FRAME_RAW (XMM_SAVE + (WIN64_ABI ? 96 : 0))
/* 16-byte aligned at the fallback call: the return address and the pushes are 8 * (PUSHED + 1) bytes */
#define FRAME (FRAME_RAW + ((16 - ((FRAME_RAW + 8 * (PUSHED + 1)) % 16)) % 16))

static const int pushed[] = { X64_RBX, X64_RBP, X64_R12, X64_R13, X64_R14, X64_R15, X64_RSI, X64_RDI };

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
        x64_load(a, 64, dst, X64_RSP, -1, FRAME + 8 * PUSHED + 8 + (WIN64_ABI ? 32 : 0) + 8 * (i - nregs));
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
            x64_load(a, 64, regs[i], X64_RSP, -1, SLOT(i));
        else {
            x64_load(a, 64, X64_RAX, X64_RSP, -1, SLOT(i));
            x64_store(a, 64, X64_RSP, -1, (WIN64_ABI ? 32 : 0) + 8 * (i - nregs), X64_RAX);
        }
}

/* How a target format packs ARGB8888: each channel's top bits at a position. */
typedef struct packing_t {
    unsigned int bytes;
    struct {
        unsigned int bits; /* 0: channel dropped */
        unsigned int at;
    } ch[4]; /* a, r, g, b */
} packing_t;

static int
packing(gfx3d_format_t format, packing_t *p)
{
    static const packing_t table[] = {
        [GFX3D_FMT_RGB565]   = { 2, { { 0, 0 }, { 5, 11 }, { 6, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB1555] = { 2, { { 1, 15 }, { 5, 10 }, { 5, 5 }, { 5, 0 } } },
        [GFX3D_FMT_XRGB1555] = { 2, { { 0, 0 }, { 5, 10 }, { 5, 5 }, { 5, 0 } }  },
        [GFX3D_FMT_ARGB4444] = { 2, { { 4, 12 }, { 4, 8 }, { 4, 4 }, { 4, 0 } }  },
        [GFX3D_FMT_XRGB8888] = { 4, { { 0, 0 }, { 8, 16 }, { 8, 8 }, { 8, 0 } }  },
        [GFX3D_FMT_ARGB8888] = { 4, { { 8, 24 }, { 8, 16 }, { 8, 8 }, { 8, 0 } } },
    };

    if (((size_t) format >= (sizeof(table) / sizeof(table[0]))) || !table[format].bytes)
        return 0;
    *p = table[format];
    return 1;
}

/* What this compiler covers; see the top of the file. */
static int
covered(const gfx3d_state_t *st, packing_t *pack)
{
    const int depth = st->depth_test || st->depth_write;

    if (st->textures || st->combine || st->specular || st->fog || st->alpha_test || st->blend
        || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT) || st->dither || st->round)
        return 0;
    if (!packing(st->color_format, pack) || st->color_buffer.tiled || (st->color_buffer.pitch > 0x7fffffff))
        return 0;
    if (depth
        && (st->depth_buffer.tiled || (st->depth_buffer.pitch > 0x7fffffff)
            || ((st->depth_bits != 16) && (st->depth_bits != 24) && (st->depth_bits != 32))))
        return 0;
    return 1;
}

/* dst = clamp255 of an xmm register: 0 when v <= 0, 255 when v >= 255, else (int) v. NaN takes the conversion, as
   in C. */
static void
emit_clamp255(x64_t *a, int dst, int v)
{
    size_t to_zero;
    size_t to_max;
    size_t done[2];

    x64_ucomiss(a, 8, v); /* 0.0 >= v, ordered */
    to_zero = x64_jcc(a, X64_CC_AE);
    x64_ucomiss(a, v, 10); /* v >= 255.0, ordered */
    to_max = x64_jcc(a, X64_CC_AE);
    x64_cvttss2si(a, dst, v);
    done[0] = x64_jmp(a);
    x64_patch(a, to_zero, a->pos);
    x64_mov_ri32(a, dst, 0);
    done[1] = x64_jmp(a);
    x64_patch(a, to_max, a->pos);
    x64_mov_ri32(a, dst, 255);
    x64_patch(a, done[0], a->pos);
    x64_patch(a, done[1], a->pos);
}

/* eax = the packed pixel of the colour in xmm2-xmm5 (r, g, b, a). Uses ecx and edx. */
static void
emit_pixel(x64_t *a, const packing_t *pack)
{
    static const int xmm[4]    = { 5, 2, 3, 4 }; /* a, r, g, b */
    static const int at8888[4] = { 24, 16, 8, 0 };

    /* the ARGB8888 colour, as attr_color builds it: 32-bit shifts, so a conversion that gave INT_MIN loses or
       keeps its top bit exactly as in C */
    emit_clamp255(a, X64_RAX, xmm[0]);
    x64_shl(a, 0, X64_RAX, 24);
    for (int c = 1; c < 4; c++) {
        emit_clamp255(a, X64_RCX, xmm[c]);
        if (at8888[c])
            x64_shl(a, 0, X64_RCX, (uint8_t) at8888[c]);
        x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RCX);
    }
    if ((pack->bytes == 4) && (pack->ch[0].bits == 8))
        return; /* ARGB8888 as it is */
    if (pack->bytes == 4) {
        x64_alu_ri(a, X64_AND, 0, X64_RAX, 0xffffff);
        return;
    }
    /* gfx3d_pack_color: each channel's byte, its top bits, at its place */
    x64_mov_ri32(a, X64_RDX, 0);
    for (int c = 0; c < 4; c++) {
        if (!pack->ch[c].bits)
            continue;
        x64_mov_rr(a, 0, X64_RCX, X64_RAX);
        if (at8888[c])
            x64_shr(a, 0, X64_RCX, (uint8_t) at8888[c]);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 0xff);
        x64_shr(a, 0, X64_RCX, (uint8_t) (8 - pack->ch[c].bits));
        if (pack->ch[c].at)
            x64_shl(a, 0, X64_RCX, (uint8_t) pack->ch[c].at);
        x64_alu_rr(a, X64_OR, 0, X64_RDX, X64_RCX);
    }
    x64_mov_rr(a, 0, X64_RAX, X64_RDX);
}

/* Writes value (a register) at [rbx + addr] under mask, as gfx3d_write_mem: (old & ~mask) | (value & mask). */
static void
emit_masked_store(x64_t *a, unsigned int bytes, int addr, int value, uint32_t mask)
{
    const uint32_t all = (bytes == 2) ? 0xffff : 0xffffffff;

    if ((mask & all) == all) {
        x64_store(a, bytes * 8, X64_RBX, addr, 0, value);
        return;
    }
    x64_load(a, bytes * 8, X64_RDX, X64_RBX, addr, 0);
    x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) ~mask);
    x64_alu_ri(a, X64_AND, 0, value, (int32_t) mask);
    x64_alu_rr(a, X64_OR, 0, X64_RDX, value);
    x64_store(a, bytes * 8, X64_RBX, addr, 0, X64_RDX);
}

/* Checks the row's first and last byte of a buffer against the memory size in r10 (falls to 'fallback'), and
   leaves the address of pixel xs in dst. eax holds y, r12 xs, r13 xe. */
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

/* Jumps to the returned patch when the depth test fails: eax holds the new depth, ecx the stored one. */
static int
emit_depth_fail(x64_t *a, gfx3d_compare_t func, size_t *fail)
{
    static const x64_cc_t fails[] = {
        [GFX3D_CMP_LESS]          = X64_CC_AE,
        [GFX3D_CMP_EQUAL]         = X64_CC_NE,
        [GFX3D_CMP_LESS_EQUAL]    = X64_CC_A,
        [GFX3D_CMP_GREATER]       = X64_CC_BE,
        [GFX3D_CMP_NOT_EQUAL]     = X64_CC_E,
        [GFX3D_CMP_GREATER_EQUAL] = X64_CC_B,
    };

    if (func == GFX3D_CMP_ALWAYS)
        return 0;
    if (func == GFX3D_CMP_NEVER) {
        *fail = x64_jmp(a);
        return 1;
    }
    x64_alu_rr(a, X64_CMP, 0, X64_RAX, X64_RCX);
    *fail = x64_jcc(a, fails[func]);
    return 1;
}

static gfx3d_span_fn
compile_x86_64(uint8_t *code, size_t cap, size_t *used, const gfx3d_state_t *st)
{
    const int          depth   = st->depth_test || st->depth_write;
    const unsigned int zbytes  = (st->depth_bits == 16) ? 2 : 4;
    const uint32_t     zmax    = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    static const int   color[] = { offsetof(gfx3d_attr_t, r), offsetof(gfx3d_attr_t, g), offsetof(gfx3d_attr_t, b),
                                   offsetof(gfx3d_attr_t, a) };
    packing_t          pack;
    x64_t              asm_ = { code, cap, 0, 0 };
    x64_t             *a    = &asm_;
    size_t             exits[4];
    size_t             fallback[4];
    size_t             nexit = 0;
    size_t             nfall = 0;
    size_t             no_step;
    size_t             loop;
    size_t             done;
    size_t             skip     = 0;
    int                has_skip = 0;
    size_t             epilogue;

    *used = 0;
    if (!covered(st, &pack))
        return NULL;

    /* prologue: callee-saved registers, the frame, the arguments kept */
    for (int i = 0; i < PUSHED; i++)
        x64_push(a, pushed[i]);
    x64_alu_ri(a, X64_SUB, 1, X64_RSP, FRAME);
#if WIN64_ABI
    for (int i = 0; i < 6; i++)
        x64_movups_store(a, X64_RSP, XMM_SAVE + 16 * i, 6 + i);
#endif
    for (int i = 0; i < ARG_COUNT; i++) {
        load_incoming(a, X64_RAX, i);
        x64_store(a, 64, X64_RSP, -1, SLOT(i), X64_RAX);
    }

    /* xs = max(x0, clip_left), xe = min(x1, clip_right); nothing to do outside the clip */
    x64_load(a, 32, X64_R12, X64_RSP, -1, SLOT(ARG_X0));
    x64_alu_ri(a, X64_CMP, 0, X64_R12, st->clip_left);
    {
        const size_t ok = x64_jcc(a, X64_CC_GE);

        x64_mov_ri32(a, X64_R12, (uint32_t) st->clip_left);
        x64_patch(a, ok, a->pos);
    }
    x64_load(a, 32, X64_R13, X64_RSP, -1, SLOT(ARG_X1));
    x64_alu_ri(a, X64_CMP, 0, X64_R13, st->clip_right);
    {
        const size_t ok = x64_jcc(a, X64_CC_LE);

        x64_mov_ri32(a, X64_R13, (uint32_t) st->clip_right);
        x64_patch(a, ok, a->pos);
    }
    x64_alu_rr(a, X64_CMP, 0, X64_R12, X64_R13);
    exits[nexit++] = x64_jcc(a, X64_CC_GE);
    x64_load(a, 32, X64_RAX, X64_RSP, -1, SLOT(ARG_Y));
    x64_alu_ri(a, X64_CMP, 0, X64_RAX, st->clip_top);
    exits[nexit++] = x64_jcc(a, X64_CC_L);
    x64_alu_ri(a, X64_CMP, 0, X64_RAX, st->clip_bottom);
    exits[nexit++] = x64_jcc(a, X64_CC_GE);

    /* the whole row in video memory, or the interpreter draws it */
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
    fallback[nfall++] = x64_jcc(a, X64_CC_S); /* y < 0 */
    x64_alu_rr(a, X64_OR, 0, X64_R12, X64_R12);
    fallback[nfall++] = x64_jcc(a, X64_CC_S); /* xs < 0 */
    x64_load(a, 64, X64_R11, X64_RSP, -1, SLOT(ARG_MEM));
    x64_load(a, 64, X64_RBX, X64_R11, -1, offsetof(gfx3d_memory_t, base));
    x64_load(a, 32, X64_R10, X64_R11, -1, offsetof(gfx3d_memory_t, size));
    emit_row_range(a, &st->color_buffer, pack.bytes, X64_R14, &fallback[nfall++]);
    if (depth)
        emit_row_range(a, &st->depth_buffer, zbytes, X64_R15, &fallback[nfall++]);

    /* constants and the attributes at x0 */
    x64_load_float(a, 8, 0.0f, X64_RAX);
    x64_load_float(a, 9, 1.0f, X64_RAX);
    x64_load_float(a, 10, 255.0f, X64_RAX);
    if (depth)
        x64_load_double(a, 11, (double) zmax, X64_RAX);
    x64_load(a, 64, X64_RAX, X64_RSP, -1, SLOT(ARG_START));
    x64_load(a, 64, X64_RBP, X64_RSP, -1, SLOT(ARG_DX));
    x64_movss_load(a, 1, X64_RAX, offsetof(gfx3d_attr_t, z));
    for (int c = 0; c < 4; c++)
        x64_movss_load(a, 2 + c, X64_RAX, color[c]);

    /* flat: the colour of start, packed once */
    if (!st->gouraud) {
        emit_pixel(a, &pack);
        x64_mov_rr(a, 0, X64_R10, X64_RAX);
    }

    /* the attributes stepped to xs, as attr_step(&p, dx, (float) (xs - x0)) does: d * n, then added */
    x64_mov_rr(a, 0, X64_RAX, X64_R12);
    x64_alu_rm(a, X64_SUB, 0, X64_RAX, X64_RSP, SLOT(ARG_X0));
    no_step = x64_jcc(a, X64_CC_E);
    x64_cvtsi2ss(a, 0, X64_RAX);
    if (depth) {
        x64_movss_load(a, 6, X64_RBP, offsetof(gfx3d_attr_t, z));
        x64_mulss(a, 6, 0);
        x64_addss(a, 1, 6);
    }
    if (st->gouraud)
        for (int c = 0; c < 4; c++) {
            x64_movss_load(a, 6, X64_RBP, color[c]);
            x64_mulss(a, 6, 0);
            x64_addss(a, 2 + c, 6);
        }
    x64_patch(a, no_step, a->pos);

    loop = a->pos;
    x64_alu_rr(a, X64_CMP, 0, X64_R12, X64_R13);
    done = x64_jcc(a, X64_CC_GE);

    if (depth) {
        /* z = (uint32_t) ((double) clamp(p.z, 0, 1) * zmax), the clamp keeping a NaN as C's does */
        x64_movaps(a, 0, 8);
        x64_maxss(a, 0, 1);
        x64_movaps(a, 6, 9);
        x64_minss(a, 6, 0);
        x64_cvtss2sd(a, 6, 6);
        x64_mulsd(a, 6, 11);
        x64_cvttsd2si64(a, X64_RAX, 6);
        if (st->depth_test) {
            x64_load(a, zbytes * 8, X64_RCX, X64_RBX, X64_R15, 0);
            if (zmax != 0xffffffff)
                x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) zmax);
            has_skip = emit_depth_fail(a, st->depth_func, &skip);
        }
        x64_mov_rr(a, 0, X64_R9, X64_RAX); /* the depth to write */
    }

    /* depth first: where the buffers share bytes, the colour lands over it, as in the interpreter */
    if (st->depth_write)
        emit_masked_store(a, zbytes, X64_R15, X64_R9, zmax);
    if (st->gouraud)
        emit_pixel(a, &pack);
    else
        x64_mov_rr(a, 0, X64_RAX, X64_R10);
    emit_masked_store(a, pack.bytes, X64_R14, X64_RAX, st->color_write_mask);

    /* the next pixel, as attr_step(&p, dx, 1.0f) does */
    if (has_skip)
        x64_patch(a, skip, a->pos);
    x64_alu_ri(a, X64_ADD, 1, X64_R14, (int32_t) pack.bytes);
    if (depth) {
        x64_alu_ri(a, X64_ADD, 1, X64_R15, (int32_t) zbytes);
        x64_addss_mem(a, 1, X64_RBP, offsetof(gfx3d_attr_t, z));
    }
    if (st->gouraud)
        for (int c = 0; c < 4; c++)
            x64_addss_mem(a, 2 + c, X64_RBP, color[c]);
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
    for (int i = 0; i < 6; i++)
        x64_movups_load(a, 6 + i, X64_RSP, XMM_SAVE + 16 * i);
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
