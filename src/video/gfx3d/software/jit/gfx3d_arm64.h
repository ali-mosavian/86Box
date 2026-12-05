/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: an AArch64 instruction assembler for the
 *          span compiler: the integer, load and store, branch, scalar
 *          floating-point and Advanced SIMD instructions it emits, each
 *          one 32-bit word. A branch is emitted with no offset and
 *          patched once its target is known. Writing past the code space
 *          sets overflow and writes nothing more.
 *
 *          Registers are numbers 0-31: 31 is the zero register in an
 *          integer operand and the stack pointer as a base or in the
 *          functions named for it; vector registers are 0-31 too. w = 1
 *          takes the 64-bit form of an integer instruction.
 *
 *          Based on the instruction encoders of the ATI Rage 128's arm64
 *          span JIT (src/include/86box/vid_ati_rage128_codegen_arm64.h),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_ARM64_H
#define VIDEO_GFX3D_ARM64_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct a64_t {
    uint8_t *code;
    size_t   cap;
    size_t   pos;
    int      overflow;
} a64_t;

#define A64_ZR 31 /* the zero register as an operand */
#define A64_SP 31 /* the stack pointer as a base */

/* Condition codes. */
typedef enum a64_cc_t {
    A64_EQ = 0x0,
    A64_NE = 0x1,
    A64_HS = 0x2, /* unsigned at or above; C = 1 */
    A64_LO = 0x3, /* unsigned below */
    A64_MI = 0x4,
    A64_PL = 0x5,
    A64_VS = 0x6, /* a float compare unordered */
    A64_VC = 0x7,
    A64_HI = 0x8,
    A64_LS = 0x9,
    A64_GE = 0xa,
    A64_LT = 0xb,
    A64_GT = 0xc,
    A64_LE = 0xd
} a64_cc_t;

static inline void
a64_word(a64_t *a, uint32_t insn)
{
    if (a->overflow || ((a->pos + 4) > a->cap)) {
        a->overflow = 1;
        return;
    }
    memcpy(a->code + a->pos, &insn, 4);
    a->pos += 4;
}

static inline uint32_t
a64_sf(int w)
{
    return w ? 0x80000000u : 0;
}

/* ---- integer ---- */

/* rd = a 32-bit immediate, zero-extended to 64 bits: movz, then movk for the high half when it is not 0. */
static inline void
a64_mov_imm(a64_t *a, int rd, uint32_t imm)
{
    a64_word(a, 0x52800000u | ((imm & 0xffff) << 5) | (uint32_t) rd);
    if (imm >> 16)
        a64_word(a, 0x72a00000u | ((imm >> 16) << 5) | (uint32_t) rd);
}

/* xd = a 64-bit immediate: movz, and a movk for each other 16 bits that are not 0. */
static inline void
a64_mov_imm64(a64_t *a, int rd, uint64_t imm)
{
    a64_word(a, 0xd2800000u | ((uint32_t) (imm & 0xffff) << 5) | (uint32_t) rd);
    for (unsigned int hw = 1; hw < 4; hw++)
        if ((imm >> (16 * hw)) & 0xffff)
            a64_word(a, 0xf2800000u | (hw << 21) | ((uint32_t) ((imm >> (16 * hw)) & 0xffff) << 5) | (uint32_t) rd);
}

static inline void
a64_mov(a64_t *a, int w, int rd, int rm) /* orr rd, zr, rm */
{
    a64_word(a, a64_sf(w) | 0x2a0003e0u | ((uint32_t) rm << 16) | (uint32_t) rd);
}

static inline void
a64_mov_sp(a64_t *a, int rd, int rn) /* add rd, rn, #0, for the stack pointer */
{
    a64_word(a, 0x91000000u | ((uint32_t) rn << 5) | (uint32_t) rd);
}

/* add, sub, adds and subs of a 12-bit immediate, shifted by 12 with lsl12; rn may be the stack pointer. */
static inline void
a64_addsub_imm(a64_t *a, uint32_t op, int w, int rd, int rn, uint32_t imm, int lsl12)
{
    a64_word(a, a64_sf(w) | op | ((uint32_t) lsl12 << 22) | ((imm & 0xfff) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

#define A64_ADD  0x11000000u
#define A64_ADDS 0x31000000u
#define A64_SUB  0x51000000u
#define A64_SUBS 0x71000000u

static inline void
a64_add_imm(a64_t *a, int w, int rd, int rn, uint32_t imm)
{
    a64_addsub_imm(a, A64_ADD, w, rd, rn, imm, 0);
}

static inline void
a64_sub_imm(a64_t *a, int w, int rd, int rn, uint32_t imm)
{
    a64_addsub_imm(a, A64_SUB, w, rd, rn, imm, 0);
}

static inline void
a64_cmp_imm(a64_t *a, int w, int rn, uint32_t imm)
{
    a64_addsub_imm(a, A64_SUBS, w, A64_ZR, rn, imm, 0);
}

/* Register forms with a shift of rm: kind 0 lsl, 1 lsr, 2 asr. */
#define A64_ADD_R  0x0b000000u
#define A64_SUB_R  0x4b000000u
#define A64_SUBS_R 0x6b000000u
#define A64_AND_R  0x0a000000u
#define A64_ORR_R  0x2a000000u
#define A64_EOR_R  0x4a000000u
#define A64_BIC_R  0x0a200000u
#define A64_ANDS_R 0x6a000000u

static inline void
a64_op_reg(a64_t *a, uint32_t op, int w, int rd, int rn, int rm, int kind, unsigned int shift)
{
    a64_word(a, a64_sf(w) | op | ((uint32_t) kind << 22) | ((uint32_t) rm << 16) | ((shift & 63) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_add(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_op_reg(a, A64_ADD_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_sub(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_op_reg(a, A64_SUB_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_cmp(a64_t *a, int w, int rn, int rm)
{
    a64_op_reg(a, A64_SUBS_R, w, A64_ZR, rn, rm, 0, 0);
}

static inline void
a64_and(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_op_reg(a, A64_AND_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_orr(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_op_reg(a, A64_ORR_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_eor(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_op_reg(a, A64_EOR_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_bic(a64_t *a, int w, int rd, int rn, int rm) /* rd = rn & ~rm */
{
    a64_op_reg(a, A64_BIC_R, w, rd, rn, rm, 0, 0);
}

static inline void
a64_mvn(a64_t *a, int w, int rd, int rm) /* orn rd, zr, rm */
{
    a64_word(a, a64_sf(w) | 0x2a2003e0u | ((uint32_t) rm << 16) | (uint32_t) rd);
}

static inline void
a64_tst(a64_t *a, int w, int rn, int rm)
{
    a64_op_reg(a, A64_ANDS_R, w, A64_ZR, rn, rm, 0, 0);
}

/* xd = xn + wm zero-extended */
static inline void
a64_add_uxtw(a64_t *a, int rd, int rn, int rm)
{
    a64_word(a, 0x8b204000u | ((uint32_t) rm << 16) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

/* Shifts by an immediate, as ubfm and sbfm. */
static inline void
a64_lsl(a64_t *a, int w, int rd, int rn, unsigned int s)
{
    const unsigned int bits = w ? 64 : 32;

    a64_word(a, a64_sf(w) | (w ? 0x53400000u : 0x53000000u) | (((bits - s) % bits) << 16) | ((bits - 1 - s) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_lsr(a64_t *a, int w, int rd, int rn, unsigned int s)
{
    a64_word(a, a64_sf(w) | (w ? 0x53400000u : 0x53000000u) | (s << 16) | ((w ? 63u : 31u) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_asr(a64_t *a, int w, int rd, int rn, unsigned int s)
{
    a64_word(a, a64_sf(w) | (w ? 0x13400000u : 0x13000000u) | (s << 16) | ((w ? 63u : 31u) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

/* rd = the width bits of rn from lsb, zero-extended */
static inline void
a64_ubfx(a64_t *a, int w, int rd, int rn, unsigned int lsb, unsigned int width)
{
    a64_word(a, a64_sf(w) | (w ? 0x53400000u : 0x53000000u) | (lsb << 16) | ((lsb + width - 1) << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_lsrv(a64_t *a, int w, int rd, int rn, int rm)
{
    a64_word(a, a64_sf(w) | 0x1ac02400u | ((uint32_t) rm << 16) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_mul(a64_t *a, int w, int rd, int rn, int rm) /* madd rd, rn, rm, zr */
{
    a64_word(a, a64_sf(w) | 0x1b007c00u | ((uint32_t) rm << 16) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_madd(a64_t *a, int w, int rd, int rn, int rm, int ra) /* rd = ra + rn * rm */
{
    a64_word(a, a64_sf(w) | 0x1b000000u | ((uint32_t) rm << 16) | ((uint32_t) ra << 10) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_csel(a64_t *a, int w, int rd, int rn, int rm, a64_cc_t cc) /* rd = cc ? rn : rm */
{
    a64_word(a, a64_sf(w) | 0x1a800000u | ((uint32_t) rm << 16) | ((uint32_t) cc << 12) | ((uint32_t) rn << 5) | (uint32_t) rd);
}

static inline void
a64_cset(a64_t *a, int w, int rd, a64_cc_t cc) /* csinc rd, zr, zr, !cc */
{
    a64_word(a, a64_sf(w) | 0x1a9f07e0u | ((uint32_t) (cc ^ 1) << 12) | (uint32_t) rd);
}

/* ---- loads and stores ---- */

/* Of 8, 16, 32 or 64 bits at [rn + off], off a multiple of the size below 4096 of them; loads zero-extend. */
static inline void
a64_ldst(a64_t *a, int load, unsigned int bits, int rt, int rn, uint32_t off)
{
    static const uint32_t ops[4] = { 0x39000000u, 0x79000000u, 0xb9000000u, 0xf9000000u };
    const unsigned int    size   = (bits == 8) ? 0 : ((bits == 16) ? 1 : ((bits == 32) ? 2 : 3));

    a64_word(a, ops[size] | (load ? 0x00400000u : 0) | ((off >> size) << 10) | ((uint32_t) rn << 5) | (uint32_t) rt);
}

static inline void
a64_ldr(a64_t *a, unsigned int bits, int rt, int rn, uint32_t off)
{
    a64_ldst(a, 1, bits, rt, rn, off);
}

static inline void
a64_str(a64_t *a, unsigned int bits, int rt, int rn, uint32_t off)
{
    a64_ldst(a, 0, bits, rt, rn, off);
}

/* Of 8, 16, 32 or 64 bits at [rn + xm], or [rn + xm * size] with scaled. */
static inline void
a64_ldst_reg(a64_t *a, int load, unsigned int bits, int rt, int rn, int rm, int scaled)
{
    static const uint32_t ops[4] = { 0x38206800u, 0x78206800u, 0xb8206800u, 0xf8206800u };
    const unsigned int    size   = (bits == 8) ? 0 : ((bits == 16) ? 1 : ((bits == 32) ? 2 : 3));

    a64_word(a, ops[size] | (load ? 0x00400000u : 0) | ((uint32_t) (scaled != 0) << 12) | ((uint32_t) rm << 16) | ((uint32_t) rn << 5) | (uint32_t) rt);
}

/* Pairs of x registers at [sp + off], off a multiple of 8 within -512..504: plain, and with sp moved first
   (pre-indexed) or after (post-indexed). */
static inline void
a64_stp(a64_t *a, int rt1, int rt2, int32_t off)
{
    a64_word(a, 0xa9000000u | (((uint32_t) (off / 8) & 0x7f) << 15) | ((uint32_t) rt2 << 10) | (31u << 5) | (uint32_t) rt1);
}

static inline void
a64_ldp(a64_t *a, int rt1, int rt2, int32_t off)
{
    a64_word(a, 0xa9400000u | (((uint32_t) (off / 8) & 0x7f) << 15) | ((uint32_t) rt2 << 10) | (31u << 5) | (uint32_t) rt1);
}

static inline void
a64_stp_pre(a64_t *a, int rt1, int rt2, int32_t off)
{
    a64_word(a, 0xa9800000u | (((uint32_t) (off / 8) & 0x7f) << 15) | ((uint32_t) rt2 << 10) | (31u << 5) | (uint32_t) rt1);
}

static inline void
a64_ldp_post(a64_t *a, int rt1, int rt2, int32_t off)
{
    a64_word(a, 0xa8c00000u | (((uint32_t) (off / 8) & 0x7f) << 15) | ((uint32_t) rt2 << 10) | (31u << 5) | (uint32_t) rt1);
}

/* Of a 32-, 64- or 128-bit vector register's low bits at [rn + off], off a multiple of the size. */
static inline void
a64_ldst_v(a64_t *a, int load, unsigned int bits, int vt, int rn, uint32_t off)
{
    const unsigned int size = (bits == 32) ? 2 : ((bits == 64) ? 3 : 4);
    const uint32_t     op   = (bits == 32) ? 0xbd000000u : ((bits == 64) ? 0xfd000000u : 0x3d800000u);

    a64_word(a, op | (load ? 0x00400000u : 0) | ((off >> size) << 10) | ((uint32_t) rn << 5) | (uint32_t) vt);
}

static inline void
a64_ldr_v(a64_t *a, unsigned int bits, int vt, int rn, uint32_t off)
{
    a64_ldst_v(a, 1, bits, vt, rn, off);
}

static inline void
a64_str_v(a64_t *a, unsigned int bits, int vt, int rn, uint32_t off)
{
    a64_ldst_v(a, 0, bits, vt, rn, off);
}

/* ---- branches ---- */

static inline size_t
a64_b(a64_t *a)
{
    const size_t at = a->pos;

    a64_word(a, 0x14000000u);
    return at;
}

static inline size_t
a64_bcc(a64_t *a, a64_cc_t cc)
{
    const size_t at = a->pos;

    a64_word(a, 0x54000000u | (uint32_t) cc);
    return at;
}

static inline size_t
a64_cbz(a64_t *a, int w, int rt)
{
    const size_t at = a->pos;

    a64_word(a, a64_sf(w) | 0x34000000u | (uint32_t) rt);
    return at;
}

static inline size_t
a64_cbnz(a64_t *a, int w, int rt)
{
    const size_t at = a->pos;

    a64_word(a, a64_sf(w) | 0x35000000u | (uint32_t) rt);
    return at;
}

/* The branch at 'at' to 'target'. */
static inline void
a64_patch(a64_t *a, size_t at, size_t target)
{
    const int32_t off = (int32_t) ((int64_t) target - (int64_t) at) / 4;
    uint32_t      insn;

    if (a->overflow)
        return;
    memcpy(&insn, a->code + at, 4);
    if ((insn & 0x7c000000u) == 0x14000000u) /* b */
        insn |= (uint32_t) off & 0x3ffffff;
    else /* b.cond, cbz, cbnz */
        insn |= ((uint32_t) off & 0x7ffff) << 5;
    memcpy(a->code + at, &insn, 4);
}

static inline void
a64_blr(a64_t *a, int rn)
{
    a64_word(a, 0xd63f0000u | ((uint32_t) rn << 5));
}

static inline void
a64_ret(a64_t *a)
{
    a64_word(a, 0xd65f03c0u);
}

/* ---- scalar floating point, single precision unless named ---- */

#define A64_FMUL   0x1e200800u
#define A64_FDIV   0x1e201800u
#define A64_FADD   0x1e202800u
#define A64_FSUB   0x1e203800u
#define A64_FMAX   0x1e204800u /* NaN when either is */
#define A64_FMIN   0x1e205800u
#define A64_FMAXNM 0x1e206800u /* the number when one is NaN */
#define A64_FMINNM 0x1e207800u
#define A64_FMUL_D 0x1e600800u

static inline void
a64_fop(a64_t *a, uint32_t op, int vd, int vn, int vm)
{
    a64_word(a, op | ((uint32_t) vm << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_fmov(a64_t *a, int vd, int vn)
{
    a64_word(a, 0x1e204000u | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_fmov_imm(a64_t *a, int vd, uint32_t imm8) /* sd = the float of the 8-bit immediate: 0x60 is 0.5, 0x70 1.0 */
{
    a64_word(a, 0x1e201000u | (imm8 << 13) | (uint32_t) vd);
}

static inline void
a64_fmov_from_w(a64_t *a, int vd, int wn) /* sd = the bits of wn */
{
    a64_word(a, 0x1e270000u | ((uint32_t) wn << 5) | (uint32_t) vd);
}

static inline void
a64_fmov_from_x(a64_t *a, int vd, int xn) /* dd = the bits of xn */
{
    a64_word(a, 0x9e670000u | ((uint32_t) xn << 5) | (uint32_t) vd);
}

static inline void
a64_fmov_to_w(a64_t *a, int wd, int vn)
{
    a64_word(a, 0x1e260000u | ((uint32_t) vn << 5) | (uint32_t) wd);
}

static inline void
a64_fcmp(a64_t *a, int vn, int vm) /* flags of sn - sm; unordered sets C and V */
{
    a64_word(a, 0x1e202000u | ((uint32_t) vm << 16) | ((uint32_t) vn << 5));
}

static inline void
a64_fcmp_zero(a64_t *a, int vn)
{
    a64_word(a, 0x1e202008u | ((uint32_t) vn << 5));
}

static inline void
a64_fcvt_ds(a64_t *a, int vd, int vn) /* dd = sn */
{
    a64_word(a, 0x1e22c000u | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_fcvtzs(a64_t *a, int wd, int vn) /* truncating; NaN gives 0, out of range saturates */
{
    a64_word(a, 0x1e380000u | ((uint32_t) vn << 5) | (uint32_t) wd);
}

static inline void
a64_fcvtms(a64_t *a, int wd, int vn) /* rounding down; NaN gives 0, out of range saturates */
{
    a64_word(a, 0x1e300000u | ((uint32_t) vn << 5) | (uint32_t) wd);
}

static inline void
a64_fcvtzu_d(a64_t *a, int w, int rd, int vn) /* from a double, truncating, to an unsigned 32- or 64-bit integer */
{
    a64_word(a, a64_sf(w) | 0x1e790000u | ((uint32_t) vn << 5) | (uint32_t) rd);
}

static inline void
a64_scvtf(a64_t *a, int vd, int wn) /* sd = (float) wn */
{
    a64_word(a, 0x1e220000u | ((uint32_t) wn << 5) | (uint32_t) vd);
}

/* ---- Advanced SIMD ---- */

/* Three-register forms on whole vectors: .4s floats, .4s, .8h and .16b integers, and their 64-bit halves. */
#define A64_V_FADD    0x4e20d400u /* 4s */
#define A64_V_FSUB    0x4ea0d400u
#define A64_V_FMUL    0x6e20dc00u
#define A64_V_FDIV    0x6e20fc00u
#define A64_V_FMAXNM  0x4e20c400u
#define A64_V_FMINNM  0x4ea0c400u
#define A64_V_ADD4S   0x4ea08400u
#define A64_V_SUB4S   0x6ea08400u
#define A64_V_MUL4S   0x4ea09c00u
#define A64_V_ADD8H   0x4e608400u
#define A64_V_SUB8H   0x6e608400u
#define A64_V_MUL8H   0x4e609c00u
#define A64_V_MLA8H   0x4e609400u
#define A64_V_UMIN8H  0x6e606c00u
#define A64_V_UMAX8H  0x6e606400u
#define A64_V_AND     0x4e201c00u
#define A64_V_ORR     0x4ea01c00u
#define A64_V_EOR     0x6e201c00u
#define A64_V_UQADD8  0x2e200c00u /* 8b */
#define A64_V_ZIP1_8  0x0e003800u /* 8b */
#define A64_V_UMULL   0x2e60c000u /* 4h to 4s */
#define A64_V_UMLAL   0x2e608000u /* 4h to 4s */
#define A64_V_UMULL2  0x6e60c000u /* the high 4h to 4s */
#define A64_V_UQADD16 0x6e200c00u /* 16b */
#define A64_V_CMHI    0x6ea03400u /* 4s, unsigned higher */
#define A64_V_CMHS    0x6ea03c00u /* 4s, unsigned higher or same */
#define A64_V_CMEQ    0x6ea08c00u /* 4s */
#define A64_V_BIT     0x6ea01c00u /* vd = (vd & ~vm) | (vn & vm) */
#define A64_V_FMUL2D  0x6e60dc00u

static inline void
a64_vop(a64_t *a, uint32_t op, int vd, int vn, int vm)
{
    a64_word(a, op | ((uint32_t) vm << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_vmov(a64_t *a, int vd, int vn) /* orr vd.16b, vn.16b, vn.16b */
{
    a64_vop(a, A64_V_ORR, vd, vn, vn);
}

/* Two-register forms. */
#define A64_V_FCVTZS   0x4ea1b800u /* 4s */
#define A64_V_SCVTF    0x4e21d800u
#define A64_V_UXTL8    0x2f08a400u /* 8b to 8h */
#define A64_V_UXTL16   0x2f10a400u /* 4h to 4s */
#define A64_V_XTN32    0x0e612800u /* 4s to 4h */
#define A64_V_XTN16    0x0e212800u /* 8h to 8b */
#define A64_V_SQXTN    0x0e614800u /* 4s to 4h, signed saturating */
#define A64_V_SQXTUN   0x2e212800u /* 8h to 8b, signed to unsigned saturating */
#define A64_V_SQXTUN2  0x6e212800u /* 8h to the high 8b, signed to unsigned saturating */
#define A64_V_UQXTN    0x2e214800u /* 8h to 8b, unsigned saturating */
#define A64_V_UQXTN2   0x6e214800u /* 8h to the high 8b */
#define A64_V_UXTL8H   0x6f08a400u /* the high 8b to 8h */
#define A64_V_XTN32H   0x4e612800u /* 4s to the high 4h */
#define A64_V_NOT      0x6e205800u /* 16b */
#define A64_V_UMAXV    0x6eb0a800u /* the largest of 4s, in the low lane */
#define A64_V_FCVTL    0x0e617800u /* the low 2s to 2d */
#define A64_V_FCVTL2   0x4e617800u /* the high 2s to 2d */
#define A64_V_FCVTZU2D 0x6ee1b800u
#define A64_V_XTN64    0x0ea12800u /* 2d to the low 2s */
#define A64_V_XTN64H   0x4ea12800u /* 2d to the high 2s */

static inline void
a64_vop2(a64_t *a, uint32_t op, int vd, int vn)
{
    a64_word(a, op | ((uint32_t) vn << 5) | (uint32_t) vd);
}

/* Shifts of each lane by an immediate: of .4s lanes, or .8h with h16. A right shift by 0, which has no encoding, is
   a move. */
static inline void
a64_vshr(a64_t *a, int arith, int h16, int vd, int vn, unsigned int s)
{
    const uint32_t immhb = (h16 ? 32u : 64u) - s;

    if (!s) {
        if (vd != vn)
            a64_vop(a, A64_V_ORR, vd, vn, vn);
        return;
    }

    a64_word(a, (arith ? 0x4f000400u : 0x6f000400u) | (immhb << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_vshl(a64_t *a, int h16, int vd, int vn, unsigned int s)
{
    const uint32_t immhb = (h16 ? 16u : 32u) + s;

    a64_word(a, 0x4f005400u | (immhb << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

/* Lanes of 32 bits. */
static inline void
a64_dup_lane(a64_t *a, int vd, int vn, unsigned int lane) /* every lane of vd = vn.s[lane] */
{
    a64_word(a, 0x4e040400u | (((lane << 3) | 4u) << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_dup_w(a64_t *a, int vd, int wn) /* every lane of vd = wn */
{
    a64_word(a, 0x4e040c00u | ((uint32_t) wn << 5) | (uint32_t) vd);
}

static inline void
a64_ins_lane(a64_t *a, int vd, unsigned int lane, int vn, unsigned int from) /* vd.s[lane] = vn.s[from] */
{
    a64_word(a, 0x6e000400u | (((lane << 3) | 4u) << 16) | ((from << 2) << 11) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_ins_w(a64_t *a, int vd, unsigned int lane, int wn) /* vd.s[lane] = wn */
{
    a64_word(a, 0x4e001c00u | (((lane << 3) | 4u) << 16) | ((uint32_t) wn << 5) | (uint32_t) vd);
}

/* Of a 64- or 128-bit vector register at [rn + xm]. */
static inline void
a64_ldst_v_reg(a64_t *a, int load, unsigned int bits, int vt, int rn, int rm)
{
    const uint32_t op = (bits == 64) ? 0xfc206800u : 0x3ca06800u;

    a64_word(a, op | (load ? 0x00400000u : 0) | ((uint32_t) rm << 16) | ((uint32_t) rn << 5) | (uint32_t) vt);
}

static inline void
a64_ins_d1(a64_t *a, int vd, int vn) /* vd.d[1] = vn.d[1] */
{
    a64_word(a, 0x6e184400u | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_dup_h_lane8(a64_t *a, int vd, int vn, unsigned int lane) /* every .8h lane of vd = vn.h[lane] */
{
    a64_word(a, 0x4e020400u | ((lane << 2) << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

/* Lanes of 16 bits. */
static inline void
a64_dup_w_h(a64_t *a, int vd, int wn) /* every .8h lane of vd = the low half of wn */
{
    a64_word(a, 0x4e020c00u | ((uint32_t) wn << 5) | (uint32_t) vd);
}

static inline void
a64_dup_h_lane(a64_t *a, int vd, int vn, unsigned int lane) /* every .4h lane of vd = vn.h[lane]; the high half 0 */
{
    a64_word(a, 0x0e020400u | ((lane << 2) << 16) | ((uint32_t) vn << 5) | (uint32_t) vd);
}

static inline void
a64_ins_h_w(a64_t *a, int vd, unsigned int lane, int wn) /* vd.h[lane] = the low half of wn */
{
    a64_word(a, 0x4e021c00u | ((lane << 2) << 16) | ((uint32_t) wn << 5) | (uint32_t) vd);
}

static inline void
a64_umov(a64_t *a, int wd, int vn, unsigned int lane) /* wd = vn.s[lane] */
{
    a64_word(a, 0x0e003c00u | (((lane << 3) | 4u) << 16) | ((uint32_t) vn << 5) | (uint32_t) wd);
}

#endif /*VIDEO_GFX3D_ARM64_H*/
