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
 *          span JIT (src/video/rage128/vid_ati_rage128_codegen_x86_64.h),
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
    X64_CC_L  = 0xc, /* less, signed */
    X64_CC_GE = 0xd,
    X64_CC_LE = 0xe,
    X64_CC_G  = 0xf
} x64_cc_t;

/* Group-1 ALU operations: their /n in 81 /n and their 32-bit register form opcode. */
typedef enum x64_alu_t {
    X64_ADD = 0,
    X64_OR  = 1,
    X64_AND = 4,
    X64_SUB = 5,
    X64_XOR = 6,
    X64_CMP = 7
} x64_alu_t;

typedef struct x64_t {
    uint8_t *code;
    size_t   cap;
    size_t   pos;
    int      overflow;
} x64_t;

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

/* REX when it carries something: W for 64-bit operands, the high bits of reg, index and rm/base. */
static inline void
x64_rex(x64_t *a, int w, int reg, int index, int rm)
{
    const uint8_t rex = (uint8_t) (0x40 | (w << 3) | (((reg >> 3) & 1) << 2) | (((index >> 3) & 1) << 1) | ((rm >> 3) & 1));

    if (rex != 0x40)
        x64_byte(a, rex);
}

static inline void
x64_modrm_reg(x64_t *a, int reg, int rm)
{
    x64_byte(a, (uint8_t) (0xc0 | ((reg & 7) << 3) | (rm & 7)));
}

/* [base + index + disp], index -1 for none. A base of rsp or r12 needs a SIB byte; rbp or r13 always take a
   displacement, since mod 00 with them means something else. */
static inline void
x64_modrm_mem(x64_t *a, int reg, int base, int index, int32_t disp)
{
    const int mode = ((disp == 0) && ((base & 7) != X64_RBP)) ? 0 : (((disp >= -128) && (disp <= 127)) ? 1 : 2);

    if ((index < 0) && ((base & 7) != X64_RSP))
        x64_byte(a, (uint8_t) ((mode << 6) | ((reg & 7) << 3) | (base & 7)));
    else {
        x64_byte(a, (uint8_t) ((mode << 6) | ((reg & 7) << 3) | 4));
        x64_byte(a, (uint8_t) ((((index < 0) ? X64_RSP : index) & 7) << 3 | (base & 7)));
    }
    if (mode == 1)
        x64_byte(a, (uint8_t) disp);
    else if (mode == 2)
        x64_u32(a, (uint32_t) disp);
}

/* An instruction prefix, REX, the opcode bytes and a memory operand. */
static inline void
x64_op_mem(x64_t *a, int prefix, int w, const uint8_t *op, int oplen, int reg, int base, int index, int32_t disp)
{
    if (prefix)
        x64_byte(a, (uint8_t) prefix);
    x64_rex(a, w, reg, (index < 0) ? 0 : index, base);
    x64_bytes(a, op, (size_t) oplen);
    x64_modrm_mem(a, reg, base, index, disp);
}

static inline void
x64_op_reg(x64_t *a, int prefix, int w, const uint8_t *op, int oplen, int reg, int rm)
{
    if (prefix)
        x64_byte(a, (uint8_t) prefix);
    x64_rex(a, w, reg, 0, rm);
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
    x64_rex(a, 0, 0, 0, dst);
    x64_byte(a, (uint8_t) (0xb8 | (dst & 7)));
    x64_u32(a, imm);
}

static inline void
x64_mov_ri64(x64_t *a, int dst, uint64_t imm)
{
    x64_rex(a, 1, 0, 0, dst);
    x64_byte(a, (uint8_t) (0xb8 | (dst & 7)));
    x64_u64(a, imm);
}

/* Loads of 8, 16, 32 or 64 bits, zero-extended. */
static inline void
x64_load(x64_t *a, unsigned int bits, int dst, int base, int index, int32_t disp)
{
    static const uint8_t movzx8[]  = { 0x0f, 0xb6 };
    static const uint8_t movzx16[] = { 0x0f, 0xb7 };
    static const uint8_t mov[]     = { 0x8b };

    if (bits == 8)
        x64_op_mem(a, 0, 0, movzx8, 2, dst, base, index, disp);
    else if (bits == 16)
        x64_op_mem(a, 0, 0, movzx16, 2, dst, base, index, disp);
    else
        x64_op_mem(a, 0, bits == 64, mov, 1, dst, base, index, disp);
}

/* Stores of 8, 16, 32 or 64 bits. */
static inline void
x64_store(x64_t *a, unsigned int bits, int base, int index, int32_t disp, int src)
{
    static const uint8_t mov8[] = { 0x88 };
    static const uint8_t mov[]  = { 0x89 };

    if (bits == 8) {
        /* without REX, encodings 4-7 name ah-bh; a REX makes them spl-dil */
        if ((src & 7) >= 4 && src < 8)
            x64_byte(a, 0x40 | (((index < 0) ? 0 : (index >> 3)) << 1) | (base >> 3));
        else
            x64_rex(a, 0, src, (index < 0) ? 0 : index, base);
        x64_byte(a, mov8[0]);
        x64_modrm_mem(a, src, base, index, disp);
    } else
        x64_op_mem(a, (bits == 16) ? 0x66 : 0, bits == 64, mov, 1, src, base, index, disp);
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
    x64_rex(a, w, 0, 0, dst);
    x64_byte(a, 0x81);
    x64_modrm_reg(a, op, dst);
    x64_u32(a, (uint32_t) imm);
}

static inline void
x64_alu_rm(x64_t *a, x64_alu_t op, int w, int dst, int base, int32_t disp) /* dst op= [base + disp] */
{
    const uint8_t opcode = (uint8_t) ((op << 3) | 3);

    x64_op_mem(a, 0, w, &opcode, 1, dst, base, -1, disp);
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
    x64_rex(a, w, 0, 0, reg);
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
x64_movsxd(x64_t *a, int dst, int src) /* sign-extends 32 bits to 64 */
{
    static const uint8_t op[] = { 0x63 };

    x64_op_reg(a, 0, 1, op, 1, dst, src);
}

static inline void
x64_push(x64_t *a, int reg)
{
    x64_rex(a, 0, 0, 0, reg);
    x64_byte(a, (uint8_t) (0x50 | (reg & 7)));
}

static inline void
x64_pop(x64_t *a, int reg)
{
    x64_rex(a, 0, 0, 0, reg);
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
    x64_rex(a, 0, 0, 0, reg);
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

/* ---- SSE ---- */

static inline void
x64_sse_rr(x64_t *a, int prefix, int w, uint8_t opcode, int dst, int src)
{
    const uint8_t op[] = { 0x0f, opcode };

    x64_op_reg(a, prefix, w, op, 2, dst, src);
}

static inline void
x64_sse_rm(x64_t *a, int prefix, int w, uint8_t opcode, int dst, int base, int32_t disp)
{
    const uint8_t op[] = { 0x0f, opcode };

    x64_op_mem(a, prefix, w, op, 2, dst, base, -1, disp);
}

#define X64_SS 0xf3
#define X64_SD 0xf2

static inline void
x64_movss_load(x64_t *a, int xmm, int base, int32_t disp)
{
    x64_sse_rm(a, X64_SS, 0, 0x10, xmm, base, disp);
}

/* 128-bit unaligned load and store, for registers a callee must keep */
static inline void
x64_movups_load(x64_t *a, int xmm, int base, int32_t disp)
{
    x64_sse_rm(a, 0, 0, 0x10, xmm, base, disp);
}

static inline void
x64_movups_store(x64_t *a, int base, int32_t disp, int xmm)
{
    x64_sse_rm(a, 0, 0, 0x11, xmm, base, disp);
}

static inline void
x64_movaps(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, 0, 0, 0x28, dst, src);
}

static inline void
x64_addss_mem(x64_t *a, int xmm, int base, int32_t disp)
{
    x64_sse_rm(a, X64_SS, 0, 0x58, xmm, base, disp);
}

static inline void
x64_mulss_mem(x64_t *a, int xmm, int base, int32_t disp)
{
    x64_sse_rm(a, X64_SS, 0, 0x59, xmm, base, disp);
}

static inline void
x64_addss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x58, dst, src);
}

static inline void
x64_mulss(x64_t *a, int dst, int src)
{
    x64_sse_rr(a, X64_SS, 0, 0x59, dst, src);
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
    x64_sse_rr(a, 0, 0, 0x2e, x, y);
}

static inline void
x64_cvtsi2ss(x64_t *a, int xmm, int gpr) /* from a signed 32-bit integer */
{
    x64_sse_rr(a, X64_SS, 0, 0x2a, xmm, gpr);
}

static inline void
x64_cvttss2si(x64_t *a, int gpr, int xmm) /* truncating, to a signed 32-bit integer; out of range gives INT_MIN */
{
    x64_sse_rr(a, X64_SS, 0, 0x2c, gpr, xmm);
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
x64_cvttsd2si64(x64_t *a, int gpr, int xmm) /* truncating, to a signed 64-bit integer */
{
    x64_sse_rr(a, X64_SD, 1, 0x2c, gpr, xmm);
}

/* movd/movq xmm <- gpr */
static inline void
x64_movd_to_xmm(x64_t *a, int w, int xmm, int gpr)
{
    x64_sse_rr(a, 0x66, w, 0x6e, xmm, gpr);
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

#endif /*VIDEO_GFX3D_X86_64_H*/
