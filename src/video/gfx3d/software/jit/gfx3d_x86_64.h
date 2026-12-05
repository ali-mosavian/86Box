/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: an x86-64 assembler for the span compiler.
 *
 *          Instructions are written into a code buffer; past its end the
 *          assembler only sets overflow, and the compiler then refuses
 *          the state. Branches take a 32-bit displacement in their last
 *          four bytes: an emitter keeps the offset past the instruction,
 *          where the CPU measures from, and patches it once the target is
 *          known. Only SSE2 instructions are used.
 *
 *          Based on the instruction encoders of the ATI Rage 128's x86-64
 *          span JIT (src/include/86box/vid_ati_rage128_codegen_x86_64.h),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_X86_64_H
#define VIDEO_GFX3D_X86_64_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef enum x64_reg_t {
    X64_RAX,
    X64_RCX,
    X64_RDX,
    X64_RBX,
    X64_RSP,
    X64_RBP,
    X64_RSI,
    X64_RDI,
    X64_R8,
    X64_R9,
    X64_R10,
    X64_R11,
    X64_R12,
    X64_R13,
    X64_R14,
    X64_R15
} x64_reg_t;

/* Condition codes, the low nibble of Jcc's 0F 8x opcode. */
typedef enum x64_cc_t {
    X64_CC_B  = 0x2, /* below, unsigned; CF = 1 */
    X64_CC_AE = 0x3, /* above or equal, unsigned; CF = 0 */
    X64_CC_E  = 0x4,
    X64_CC_NE = 0x5,
    X64_CC_BE = 0x6,
    X64_CC_A  = 0x7,
    X64_CC_S  = 0x8,
    X64_CC_NS = 0x9,
    X64_CC_P  = 0xa, /* parity: an unordered compare */
    X64_CC_NP = 0xb,
    X64_CC_L  = 0xc, /* less, signed */
    X64_CC_GE = 0xd,
    X64_CC_LE = 0xe,
    X64_CC_G  = 0xf
} x64_cc_t;

/* Group-1 ALU operations: their /n in 81 /n, and (n << 3) | 1 their register form. */
typedef enum x64_alu_t {
    X64_ADD = 0,
    X64_OR  = 1,
    X64_AND = 4,
    X64_SUB = 5,
    X64_XOR = 6,
    X64_CMP = 7
} x64_alu_t;

/* CMPPS predicates: each is false for an unordered pair, except NEQ, NLT and NLE. */
typedef enum x64_cmp_t {
    X64_CMP_EQ  = 0,
    X64_CMP_LT  = 1,
    X64_CMP_LE  = 2,
    X64_CMP_NEQ = 4
} x64_cmp_t;

typedef struct x64_t {
    uint8_t *code;
    size_t   cap;
    size_t   pos;
    int      overflow;
} x64_t;

/* A memory operand: [base + index << scale + disp], index -1 for none. */
typedef struct x64_mem_t {
    int     base;
    int     index;
    int     scale;
    int32_t disp;
} x64_mem_t;

static inline x64_mem_t
x64_at(int base, int32_t disp)
{
    const x64_mem_t m = { base, -1, 0, disp };

    return m;
}

static inline x64_mem_t
x64_at_index(int base, int index, int scale, int32_t disp)
{
    const x64_mem_t m = { base, index, scale, disp };

    return m;
}

static inline void
x64_byte(x64_t *a, uint8_t b)
{
    if (a->pos >= a->cap) {
        a->overflow = 1;
        return;
    }
    a->code[a->pos++] = b;
}

static inline void
x64_bytes(x64_t *a, const void *p, size_t n)
{
    if ((a->cap - a->pos) < n) {
        a->overflow = 1;
        return;
    }
    memcpy(a->code + a->pos, p, n);
    a->pos += n;
}

static inline void
x64_u32(x64_t *a, uint32_t v)
{
    x64_bytes(a, &v, 4);
}

static inline void
x64_u64(x64_t *a, uint64_t v)
{
    x64_bytes(a, &v, 8);
}

/* REX when it carries something: W for 64-bit operands, the high bits of reg, index and rm/base; force for the
   byte registers spl-dil. */
static inline void
x64_rex(x64_t *a, int w, int reg, int index, int rm, int force)
{
    const uint8_t rex = (uint8_t) (0x40 | (w << 3) | (((reg >> 3) & 1) << 2) | (((index >> 3) & 1) << 1) | ((rm >> 3) & 1));

    if ((rex != 0x40) || force)
        x64_byte(a, rex);
}

static inline void
x64_modrm_reg(x64_t *a, int reg, int rm)
{
    x64_byte(a, (uint8_t) (0xc0 | ((reg & 7) << 3) | (rm & 7)));
}

/* A base of rsp or r12 needs a SIB byte; rbp or r13 always take a displacement, since mod 00 with them means
   something else. */
static inline void
x64_modrm_mem(x64_t *a, int reg, x64_mem_t m)
{
    const int mode = ((m.disp == 0) && ((m.base & 7) != X64_RBP)) ? 0 : (((m.disp >= -128) && (m.disp <= 127)) ? 1 : 2);

    if ((m.index < 0) && ((m.base & 7) != X64_RSP))
        x64_byte(a, (uint8_t) ((mode << 6) | ((reg & 7) << 3) | (m.base & 7)));
    else {
        x64_byte(a, (uint8_t) ((mode << 6) | ((reg & 7) << 3) | 4));
        x64_byte(a, (uint8_t) ((m.scale << 6) | ((((m.index < 0) ? X64_RSP : m.index) & 7) << 3) | (m.base & 7)));
    }
    if (mode == 1)
        x64_byte(a, (uint8_t) m.disp);
    else if (mode == 2)
        x64_u32(a, (uint32_t) m.disp);
}

/* An instruction: its mandatory prefix, REX, the opcode bytes and a register or memory operand. */
static inline void
x64_op_mem(x64_t *a, int prefix, int w, const uint8_t *op, int oplen, int reg, x64_mem_t m)
{
    if (prefix)
        x64_byte(a, (uint8_t) prefix);
    x64_rex(a, w, reg, (m.index < 0) ? 0 : m.index, m.base, 0);
    x64_bytes(a, op, (size_t) oplen);
    x64_modrm_mem(a, reg, m);
}

static inline void
x64_op_reg(x64_t *a, int prefix, int w, const uint8_t *op, int oplen, int reg, int rm)
{
    if (prefix)
        x64_byte(a, (uint8_t) prefix);
    x64_rex(a, w, reg, 0, rm, 0);
    x64_bytes(a, op, (size_t) oplen);
    x64_modrm_reg(a, reg, rm);
}

/* ---- integer ---- */

static inline void
x64_mov_rr(x64_t *a, int w, int dst, int src)
{
    static const uint8_t op[] = { 0x89 };

    x64_op_reg(a, 0, w, op, 1, src, dst);
}

static inline void
x64_mov_ri32(x64_t *a, int dst, uint32_t imm) /* zero-extends to 64 bits */
{
    x64_rex(a, 0, 0, 0, dst, 0);
    x64_byte(a, (uint8_t) (0xb8 | (dst & 7)));
    x64_u32(a, imm);
}

static inline void
x64_mov_ri64(x64_t *a, int dst, uint64_t imm)
{
    x64_rex(a, 1, 0, 0, dst, 0);
    x64_byte(a, (uint8_t) (0xb8 | (dst & 7)));
    x64_u64(a, imm);
}

/* Loads of 8, 16, 32 or 64 bits, zero-extended. */
static inline void
x64_load(x64_t *a, unsigned int bits, int dst, x64_mem_t m)
{
    static const uint8_t movzx8[]  = { 0x0f, 0xb6 };
    static const uint8_t movzx16[] = { 0x0f, 0xb7 };
    static const uint8_t mov[]     = { 0x8b };

    if (bits == 8)
        x64_op_mem(a, 0, 0, movzx8, 2, dst, m);
    else if (bits == 16)
        x64_op_mem(a, 0, 0, movzx16, 2, dst, m);
    else
        x64_op_mem(a, 0, bits == 64, mov, 1, dst, m);
}

/* Stores of 8, 16, 32 or 64 bits. */
static inline void
x64_store(x64_t *a, unsigned int bits, x64_mem_t m, int src)
{
    static const uint8_t mov8[] = { 0x88 };
    static const uint8_t mov[]  = { 0x89 };

    if (bits == 8) {
        x64_rex(a, 0, src, (m.index < 0) ? 0 : m.index, m.base, (src >= 4) && (src < 8));
        x64_bytes(a, mov8, 1);
        x64_modrm_mem(a, src, m);
    } else
        x64_op_mem(a, (bits == 16) ? 0x66 : 0, bits == 64, mov, 1, src, m);
}

static inline void
x64_alu_rr(x64_t *a, x64_alu_t op, int w, int dst, int src)
{
    const uint8_t opcode = (uint8_t) ((op << 3) | 1);

    x64_op_reg(a, 0, w, &opcode, 1, src, dst);
}

static inline void
x64_alu_ri(x64_t *a, x64_alu_t op, int w, int dst, int32_t imm)
{
    x64_rex(a, w, 0, 0, dst, 0);
    x64_byte(a, 0x81);
    x64_modrm_reg(a, op, dst);
    x64_u32(a, (uint32_t) imm);
}

static inline void
x64_alu_rm(x64_t *a, x64_alu_t op, int w, int dst, x64_mem_t m) /* dst op= [m] */
{
    const uint8_t opcode = (uint8_t) ((op << 3) | 3);

    x64_op_mem(a, 0, w, &opcode, 1, dst, m);
}

static inline void
x64_cmov(x64_t *a, x64_cc_t cc, int w, int dst, int src) /* dst = src when cc holds */
{
    const uint8_t op[] = { 0x0f, (uint8_t) (0x40 | cc) };

    x64_op_reg(a, 0, w, op, 2, dst, src);
}

static inline void
x64_imul_rr(x64_t *a, int w, int dst, int src) /* dst *= src */
{
    static const uint8_t op[] = { 0x0f, 0xaf };

    x64_op_reg(a, 0, w, op, 2, dst, src);
}

static inline void
x64_imul_rm(x64_t *a, int w, int dst, x64_mem_t m) /* dst *= [m] */
{
    static const uint8_t op[] = { 0x0f, 0xaf };

    x64_op_mem(a, 0, w, op, 2, dst, m);
}

static inline void
x64_imul_rri(x64_t *a, int w, int dst, int src, int32_t imm)
{
    static const uint8_t op[] = { 0x69 };

    x64_op_reg(a, 0, w, op, 1, dst, src);
    x64_u32(a, (uint32_t) imm);
}

/* Shifts by an immediate: 4 = shl, 5 = shr, 7 = sar. */
static inline void
x64_shift_ri(x64_t *a, int kind, int w, int reg, uint8_t count)
{
    x64_rex(a, w, 0, 0, reg, 0);
    x64_byte(a, 0xc1);
    x64_modrm_reg(a, kind, reg);
    x64_byte(a, count);
}

static inline void
x64_shl(x64_t *a, int w, int reg, uint8_t count)
{
    x64_shift_ri(a, 4, w, reg, count);
}

static inline void
x64_shr(x64_t *a, int w, int reg, uint8_t count)
{
    x64_shift_ri(a, 5, w, reg, count);
}

static inline void
x64_lea(x64_t *a, int dst, x64_mem_t m)
{
    static const uint8_t op[] = { 0x8d };

    x64_op_mem(a, 0, 1, op, 1, dst, m);
}

static inline void
x64_push(x64_t *a, int reg)
{
    x64_rex(a, 0, 0, 0, reg, 0);
    x64_byte(a, (uint8_t) (0x50 | (reg & 7)));
}

static inline void
x64_pop(x64_t *a, int reg)
{
    x64_rex(a, 0, 0, 0, reg, 0);
    x64_byte(a, (uint8_t) (0x58 | (reg & 7)));
}

static inline void
x64_ret(x64_t *a)
{
    x64_byte(a, 0xc3);
}

static inline void
x64_call_reg(x64_t *a, int reg)
{
    x64_rex(a, 0, 0, 0, reg, 0);
    x64_byte(a, 0xff);
    x64_modrm_reg(a, 2, reg);
}

/* ---- branches: each returns the offset to patch with x64_patch ---- */

static inline size_t
x64_jcc(x64_t *a, x64_cc_t cc)
{
    x64_byte(a, 0x0f);
    x64_byte(a, (uint8_t) (0x80 | cc));
    x64_u32(a, 0);
    return a->pos;
}

static inline size_t
x64_jmp(x64_t *a)
{
    x64_byte(a, 0xe9);
    x64_u32(a, 0);
    return a->pos;
}

/* Points the branch ending at 'at' to 'target'. */
static inline void
x64_patch(x64_t *a, size_t at, size_t target)
{
    const int32_t rel = (int32_t) ((int64_t) target - (int64_t) at);

    if (!a->overflow && (at >= 4) && (at <= a->pos))
        memcpy(a->code + at - 4, &rel, 4);
}

/* ---- SSE and SSE2: prefix, 0F, the opcode, and an xmm or general register or memory operand ---- */

#define X64_PS 0x00
#define X64_PD 0x66 /* also the integer forms */
#define X64_SS 0xf3
#define X64_SD 0xf2

static inline void
x64_sse_rr(x64_t *a, int prefix, int w, uint8_t opcode, int dst, int src)
{
    const uint8_t op[] = { 0x0f, opcode };

    x64_op_reg(a, prefix, w, op, 2, dst, src);
}

static inline void
x64_sse_rm(x64_t *a, int prefix, int w, uint8_t opcode, int reg, x64_mem_t m)
{
    const uint8_t op[] = { 0x0f, opcode };

    x64_op_mem(a, prefix, w, op, 2, reg, m);
}

/* The xmm register forms that take an immediate after the operand. */
static inline void
x64_sse_rri(x64_t *a, int prefix, uint8_t opcode, int dst, int src, uint8_t imm)
{
    x64_sse_rr(a, prefix, 0, opcode, dst, src);
    x64_byte(a, imm);
}

/* Shifts of each lane by an immediate: opcode 71 (words), 72 (dwords); kind 2 = right logical, 6 = left. */
static inline void
x64_sse_shift(x64_t *a, uint8_t opcode, int kind, int xmm, uint8_t count)
{
    x64_sse_rr(a, X64_PD, 0, opcode, kind, xmm);
    x64_byte(a, count);
}

static inline void
x64_movss_load(x64_t *a, int xmm, x64_mem_t m)
{
    x64_sse_rm(a, X64_SS, 0, 0x10, xmm, m);
}

static inline void
x64_movaps(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_PS, 0, 0x28, dst, src);
}

static inline void
x64_movaps_load(x64_t *a, int xmm, x64_mem_t m) /* 16-byte aligned */
{
    x64_sse_rm(a, X64_PS, 0, 0x28, xmm, m);
}

/* 128-bit unaligned load and store, also for registers a callee must keep */
static inline void
x64_movups_load(x64_t *a, int xmm, x64_mem_t m)
{
    x64_sse_rm(a, X64_PS, 0, 0x10, xmm, m);
}

static inline void
x64_movups_store(x64_t *a, x64_mem_t m, int xmm)
{
    x64_sse_rm(a, X64_PS, 0, 0x11, xmm, m);
}

static inline void
x64_addss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x58, dst, src);
}

static inline void
x64_subss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x5c, dst, src);
}

static inline void
x64_mulss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x59, dst, src);
}

static inline void
x64_divss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x5e, dst, src);
}

static inline void
x64_addps_mem(x64_t *a, int xmm, x64_mem_t m) /* 16-byte aligned */
{
    x64_sse_rm(a, X64_PS, 0, 0x58, xmm, m);
}

static inline void
x64_mulps(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_PS, 0, 0x59, dst, src);
}

static inline void
x64_maxss(x64_t *a, int dst, int src) /* dst = (dst > src) ? dst : src; src when either is NaN */
{
    x64_sse_rr(a, X64_SS, 0, 0x5f, dst, src);
}

static inline void
x64_minss(x64_t *a, int dst, int src) /* dst = (dst < src) ? dst : src; src when either is NaN */
{
    x64_sse_rr(a, X64_SS, 0, 0x5d, dst, src);
}

static inline void
x64_ucomiss(x64_t *a, int x, int y) /* flags of x - y; unordered sets ZF, PF and CF */
{
    x64_sse_rr(a, X64_PS, 0, 0x2e, x, y);
}

static inline void
x64_ucomiss_mem(x64_t *a, int x, x64_mem_t m) /* as x64_ucomiss, with the float at m */
{
    x64_sse_rm(a, X64_PS, 0, 0x2e, x, m);
}

static inline void
x64_cmpps(x64_t *a, x64_cmp_t predicate, int dst, int src) /* each lane all ones where dst <predicate> src */
{
    x64_sse_rri(a, X64_PS, 0xc2, dst, src, (uint8_t) predicate);
}

static inline void
x64_shufps(x64_t *a, int dst, int src, uint8_t lanes) /* lanes 0-1 from dst, 2-3 from src, 2 bits each */
{
    x64_sse_rri(a, X64_PS, 0xc6, dst, src, lanes);
}

static inline void
x64_pshufd(x64_t *a, int dst, int src, uint8_t lanes)
{
    x64_sse_rri(a, X64_PD, 0x70, dst, src, lanes);
}

static inline void
x64_pshuflw(x64_t *a, int dst, int src, uint8_t lanes) /* the low four words; the high four copied */
{
    x64_sse_rri(a, X64_SD, 0x70, dst, src, lanes);
}

static inline void
x64_cvtsi2ss(x64_t *a, int xmm, int gpr) /* from a signed 32-bit integer */
{
    x64_sse_rr(a, X64_SS, 0, 0x2a, xmm, gpr);
}

static inline void
x64_cvttps2dq(x64_t *a, int dst, int src) /* truncating; NaN and out of range give INT_MIN */
{
    x64_sse_rr(a, X64_SS, 0, 0x5b, dst, src);
}

static inline void
x64_cvtps2pd(x64_t *a, int dst, int src) /* the low two floats to two doubles */
{
    x64_sse_rr(a, X64_PS, 0, 0x5a, dst, src);
}

static inline void
x64_movmskps(x64_t *a, int gpr, int xmm) /* the sign bits of the four floats */
{
    x64_sse_rr(a, X64_PS, 0, 0x50, gpr, xmm);
}

static inline void
x64_unpcklps(x64_t *a, int dst, int src) /* dst = dst0 src0 dst1 src1 */
{
    x64_sse_rr(a, X64_PS, 0, 0x14, dst, src);
}

static inline void
x64_movlhps(x64_t *a, int dst, int src) /* the high half of dst = the low half of src */
{
    x64_sse_rr(a, X64_PS, 0, 0x16, dst, src);
}

static inline void
x64_movhlps(x64_t *a, int dst, int src) /* the low half of dst = the high half of src */
{
    x64_sse_rr(a, X64_PS, 0, 0x12, dst, src);
}

static inline void
x64_pshufhw(x64_t *a, int dst, int src, uint8_t lanes) /* the high four words; the low four copied */
{
    x64_sse_rri(a, X64_SS, 0x70, dst, src, lanes);
}

static inline void
x64_movq_load(x64_t *a, int xmm, x64_mem_t m) /* the low half, the high half 0 */
{
    x64_sse_rm(a, X64_SS, 0, 0x7e, xmm, m);
}

static inline void
x64_movq_store(x64_t *a, x64_mem_t m, int xmm)
{
    x64_sse_rm(a, X64_PD, 0, 0xd6, xmm, m);
}

static inline void
x64_movdqu_load(x64_t *a, int xmm, x64_mem_t m)
{
    x64_sse_rm(a, X64_SS, 0, 0x6f, xmm, m);
}

static inline void
x64_movdqu_store(x64_t *a, x64_mem_t m, int xmm)
{
    x64_sse_rm(a, X64_SS, 0, 0x7f, xmm, m);
}

static inline void
x64_cvtss2sd(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x5a, dst, src);
}

static inline void
x64_mulsd(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SD, 0, 0x59, dst, src);
}

static inline void
x64_cvttss2si(x64_t *a, int gpr, int xmm) /* truncating, to a signed 32-bit integer */
{
    x64_sse_rr(a, X64_SS, 0, 0x2c, gpr, xmm);
}

static inline void
x64_cvttsd2si64(x64_t *a, int gpr, int xmm) /* truncating, to a signed 64-bit integer */
{
    x64_sse_rr(a, X64_SD, 1, 0x2c, gpr, xmm);
}

/* movd/movq between an xmm register's low lane and a general register */
static inline void
x64_movd_to_xmm(x64_t *a, int w, int xmm, int gpr)
{
    x64_sse_rr(a, X64_PD, w, 0x6e, xmm, gpr);
}

static inline void
x64_movd_from_xmm(x64_t *a, int gpr, int xmm)
{
    x64_sse_rr(a, X64_PD, 0, 0x7e, xmm, gpr);
}

static inline void
x64_movd_load(x64_t *a, int xmm, x64_mem_t m)
{
    x64_sse_rm(a, X64_PD, 0, 0x6e, xmm, m);
}

/* integer lanes: dst op= src */
#define X64_PUNPCKLBW  0x60
#define X64_PUNPCKLWD  0x61
#define X64_PACKSSDW   0x6b
#define X64_PACKUSWB   0x67
#define X64_PCMPEQD    0x76
#define X64_PMULLW     0xd5
#define X64_PAND       0xdb
#define X64_PADDUSB    0xdc
#define X64_PANDN      0xdf /* dst = ~dst & src */
#define X64_PMULHUW    0xe4
#define X64_PMINSW     0xea
#define X64_POR        0xeb
#define X64_PMAXSW     0xee
#define X64_PXOR       0xef
#define X64_PSUBW      0xf9
#define X64_PADDW      0xfd
#define X64_PMADDWD    0xf5 /* each dword: the sum of its two signed word products */
#define X64_PSUBD      0xfa
#define X64_PADDD      0xfe
#define X64_PUNPCKHBW  0x68
#define X64_PUNPCKLDQ  0x62
#define X64_PCMPGTD    0x66 /* each dword all ones where dst > src, signed */
#define X64_PUNPCKLQDQ 0x6c
#define X64_CVTTPD2DQ  0xe6 /* two doubles to two dwords, truncating, in the low half */

static inline void
x64_pop_rr(x64_t *a, uint8_t opcode, int dst, int src)
{
    x64_sse_rr(a, X64_PD, 0, opcode, dst, src);
}

static inline void
x64_cvtdq2ps(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_PS, 0, 0x5b, dst, src);
}

static inline void
x64_divps(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_PS, 0, 0x5e, dst, src);
}

/* integer lanes: dst op= the 16-byte aligned memory */
static inline void
x64_pop_rm(x64_t *a, uint8_t opcode, int dst, x64_mem_t m)
{
    x64_sse_rm(a, X64_PD, 0, opcode, dst, m);
}

static inline void
x64_pinsrw(x64_t *a, int xmm, int gpr, uint8_t lane) /* word lane of xmm = the low word of gpr */
{
    x64_sse_rri(a, X64_PD, 0xc4, xmm, gpr, lane);
}

/* An xmm register holding a float constant, through a scratch general register. */
static inline void
x64_load_float(x64_t *a, int xmm, float value, int scratch)
{
    uint32_t bits;

    memcpy(&bits, &value, 4);
    x64_mov_ri32(a, scratch, bits);
    x64_movd_to_xmm(a, 0, xmm, scratch);
}

static inline void
x64_load_double(x64_t *a, int xmm, double value, int scratch)
{
    uint64_t bits;

    memcpy(&bits, &value, 8);
    x64_mov_ri64(a, scratch, bits);
    x64_movd_to_xmm(a, 1, xmm, scratch);
}

/* Every lane of an xmm register holding a 32-bit pattern. */
static inline void
x64_broadcast32(x64_t *a, int xmm, uint32_t bits, int scratch)
{
    x64_mov_ri32(a, scratch, bits);
    x64_movd_to_xmm(a, 0, xmm, scratch);
    x64_pshufd(a, xmm, xmm, 0);
}

#endif /*VIDEO_GFX3D_X86_64_H*/
