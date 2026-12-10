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
 *          Covered: rows flat or Gouraud, with up to GFX3D_JIT_TEXTURES
 *          texture stages, every combiner, specular, a colour operation,
 *          fog, alpha test,
 *          depth test and write (16, 24 or 32 bits), blending with every
 *          factor, every destination alpha, dither and rounding, into
 *          RGB565, ARGB1555, XRGB1555, ARGB4444, XRGB8888 or ARGB8888
 *          under any write mask, buffers row by row or tiled. A stage's
 *          texel, level and fraction come from gfx3d_sample_stage, the
 *          interpreter's own, called from the span; the units that
 *          combine them are compiled.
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
 *          drops each pixel outside instead. A row of a buffer stored in
 *          rows is moved by the delta its span memory
 *          (gfx3d_span_memory_t) gives, so a paged memory's runs land in
 *          their pages.
 *
 *          Registers in the loop: rbx video memory, r12 x, r13 the end,
 *          r14 the colour address, r15 the depth address, each stepped
 *          by a pixel, or made from x for a tiled buffer, rbp this row's
 *          dither adds, esi the depth to write; xmm0-xmm3 the attribute
 *          vectors in use, xmm4-xmm7, xmm9 and xmm11 scratch, xmm8 zero,
 *          xmm10 255.0 in each lane, xmm12 the dword 255 in each lane,
 *          xmm13-xmm15 the words 255, 127 and 0x8081. The stage calls
 *          clobber esi and the xmm registers; they are put back after.
 *          Both the System V and the Win64 conventions are generated;
 *          on Win64 xmm6-xmm15, rsi and rdi are callee-saved and kept.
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
#include <string.h>
#include "software/jit/gfx3d_jit.h"
#include "software/jit/gfx3d_jit_x86_64.h"

/* the attributes' first 16 floats as four vectors of four floats: the coordinates of the stages a span samples are
   among them, which alone the stage calls read; the w after them only depths and fogs the span refuses read */
_Static_assert(offsetof(gfx3d_attr_t, tex[GFX3D_JIT_TEXTURES]) <= 16 * sizeof(float), "the stages' coordinates are in the vectors");
_Static_assert(offsetof(gfx3d_attr_t, a) == 16, "a starts the second vector");
_Static_assert(offsetof(gfx3d_attr_t, fog) == 32, "fog starts the third vector");
_Static_assert(16 * sizeof(float) <= INPUTS - ATTR, "the vectors fit ATTR");
_Static_assert(sizeof(gfx3d_inputs_t) <= FLIP - INPUTS, "the inputs fit INPUTS");
_Static_assert(V_STAGE + 4 * GFX3D_JIT_TEXTURES <= ATTR, "the values fit before ATTR");

static const int pushed[] = { X64_RBX, X64_RBP, X64_R12, X64_R13, X64_R14, X64_R15, X64_RSI, X64_RDI };

#if WIN64_ABI
static const int arg_regs[] = { X64_RCX, X64_RDX, X64_R8, X64_R9 };
#else
static const int arg_regs[] = { X64_RDI, X64_RSI, X64_RDX, X64_RCX, X64_R8, X64_R9 };
#endif
#define ARG_REGS ((int) (sizeof(arg_regs) / sizeof(arg_regs[0])))

/* Where argument i arrives: a register, or the stack above the return address. */
static void
load_incoming(x64_t *a, int dst, int i)
{
    if (i < ARG_REGS)
        x64_mov_rr(a, 1, dst, arg_regs[i]);
    else
        x64_load(a, 64, dst, frame(FRAME + 8 * PUSHED + 8 + (WIN64_ABI ? 32 : 0) + 8 * (i - ARG_REGS)));
}

/* rax as argument i of a call the span makes. */
static void
emit_outgoing(x64_t *a, int i)
{
    if (i < ARG_REGS)
        x64_mov_rr(a, 1, arg_regs[i], X64_RAX);
    else
        x64_store(a, 64, frame((WIN64_ABI ? 32 : 0) + 8 * (i - ARG_REGS)), X64_RAX);
}

/* The arguments back where gfx3d_shade_span takes them, from the frame. */
static void
load_outgoing(x64_t *a)
{
    for (int i = 0; i < ARG_COUNT; i++) {
        x64_load(a, 64, X64_RAX, frame(SLOT(i)));
        emit_outgoing(a, i);
    }
}

/* dst += the offset within a tiled buffer's row of tiles of the byte at x in rdx (64 bits), as gfx3d_address. Uses
   rdx and r11. */
static void
emit_in_tiles(x64_t *a, const gfx3d_buffer_t *b, int dst)
{
    x64_mov_rr(a, 1, X64_R11, X64_RDX);
    x64_shr(a, 1, X64_R11, (uint8_t) b->log2_tile_width);
    x64_shl(a, 1, X64_R11, (uint8_t) (b->log2_tile_width + b->log2_tile_height));
    x64_alu_rr(a, X64_ADD, 1, dst, X64_R11);
    x64_alu_ri(a, X64_AND, 1, X64_RDX, (int32_t) ((1u << b->log2_tile_width) - 1));
    x64_alu_rr(a, X64_ADD, 1, dst, X64_RDX);
}

/* Checks the row's last byte of a buffer against the memory size in r10 (falls to 'fallback'), and leaves the
   address of pixel xs in dst, moved by the span memory's delta at delta, or for a tiled buffer the address of its
   row of tiles at row in the frame. The addresses grow with x, the last pixel's the largest. eax holds y, r12 xs,
   r13 xe. Uses rcx, rdx and r11. */
static void
emit_row_range(x64_t *a, const gfx3d_buffer_t *b, unsigned int bytes, int dst, int32_t row, int32_t delta,
               size_t *fallback)
{
    x64_mov_rr(a, 0, X64_RCX, X64_RAX); /* y, zero-extended */
    if (b->log2_interleave)
        x64_shr(a, 0, X64_RCX, (uint8_t) b->log2_interleave); /* the buffer's own row */
    if (b->layout == GFX3D_LAYOUT_TILES) {
        x64_mov_rr(a, 0, X64_RDX, X64_RCX);
        x64_shr(a, 0, X64_RCX, (uint8_t) b->log2_tile_height);
        x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) ((1u << b->log2_tile_height) - 1));
        x64_shl(a, 1, X64_RDX, (uint8_t) b->log2_tile_width);
    }
    x64_imul_rri(a, 1, X64_RCX, X64_RCX, (int32_t) b->pitch);
    if (b->layout == GFX3D_LAYOUT_TILES)
        x64_alu_rr(a, X64_ADD, 1, X64_RCX, X64_RDX);
    x64_mov_ri32(a, X64_RDX, b->offset);
    x64_alu_rr(a, X64_ADD, 1, X64_RCX, X64_RDX); /* the row's address, 64 bits */
    if (b->layout == GFX3D_LAYOUT_TILES) {
        x64_store(a, 64, frame(row), X64_RCX);
        x64_lea(a, X64_RDX, x64_at(X64_R13, -1));
        x64_imul_rri(a, 1, X64_RDX, X64_RDX, (int32_t) bytes);
        emit_in_tiles(a, b, X64_RCX);
        x64_alu_ri(a, X64_ADD, 1, X64_RCX, (int32_t) bytes);
        x64_alu_rr(a, X64_CMP, 1, X64_RCX, X64_R10); /* one past the last byte <= size */
        *fallback = x64_jcc(a, X64_CC_A);
        return;
    }
    x64_mov_rr(a, 0, X64_RDX, X64_R13);
    x64_imul_rri(a, 1, X64_RDX, X64_RDX, (int32_t) bytes);
    x64_alu_rr(a, X64_ADD, 1, X64_RDX, X64_RCX);
    x64_alu_rr(a, X64_CMP, 1, X64_RDX, X64_R10); /* one past the last byte <= size */
    *fallback = x64_jcc(a, X64_CC_A);
    x64_mov_rr(a, 0, dst, X64_R12);
    x64_imul_rri(a, 1, dst, dst, (int32_t) bytes);
    x64_alu_rr(a, X64_ADD, 1, dst, X64_RCX);
    x64_load(a, 64, X64_R11, frame(SLOT(ARG_MEM)));
    x64_alu_rm(a, X64_ADD, 1, dst, x64_at(X64_R11, delta));
}

/* dst = the address of pixel x (r12) of a tiled buffer whose row of tiles is at row in the frame. Uses rdx and
   r11. */
static void
emit_tiled_address(x64_t *a, const gfx3d_buffer_t *b, unsigned int bytes, int dst, int32_t row)
{
    x64_load(a, 64, dst, frame(row));
    x64_mov_rr(a, 0, X64_RDX, X64_R12);
    x64_imul_rri(a, 1, X64_RDX, X64_RDX, (int32_t) bytes);
    emit_in_tiles(a, b, dst);
}

/* A jump taken when compare(func, eax, ecx) fails, as gfx3d_compare; returns 0 when it never fails. */
int
x64jit_compare_fail(x64_t *a, gfx3d_compare_t func, size_t *fail)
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

/* V_DEPTH = the depth as a combiner source: min(depth16(p.z) >> 8, 255) in each channel. Uses r11 and xmm5-xmm7. */
static void
emit_depth_source(x64_t *a)
{
    size_t zero;
    size_t far;
    size_t done[2];
    size_t small;

    x64_ucomiss(a, X_P0, X_ZERO);
    zero = x64_jcc(a, X64_CC_BE);         /* p.z <= 0, or NaN */
    x64_mov_ri32(a, X64_R11, 0x43800000); /* 256.0f */
    x64_movd_to_xmm(a, 0, 6, X64_R11);
    x64_ucomiss(a, X_P0, 6);
    far = x64_jcc(a, X64_CC_AE);
    x64_cvtss2sd(a, 5, X_P0);
    x64_load_double(a, 7, 65535.0, X64_R11);
    x64_mulsd(a, 5, 7);
    x64_cvttsd2si64(a, X64_R11, 5);
    done[0] = x64_jmp(a);
    x64_patch(a, far, a->pos);
    x64_mov_ri32(a, X64_R11, 0xffffff);
    done[1] = x64_jmp(a);
    x64_patch(a, zero, a->pos);
    x64_mov_ri32(a, X64_R11, 0);
    x64_patch(a, done[0], a->pos);
    x64_patch(a, done[1], a->pos);
    x64_shr(a, 0, X64_R11, 8);
    x64_alu_ri(a, X64_CMP, 0, X64_R11, 0xff);
    small = x64_jcc(a, X64_CC_BE);
    x64_mov_ri32(a, X64_R11, 0xff);
    x64_patch(a, small, a->pos);
    x64_imul_rri(a, 0, X64_R11, X64_R11, 0x01010101);
    x64_store(a, 32, frame(V_DEPTH), X64_R11);
}

/* eax = eax after a colour operation. */
static void
emit_color_op(x64_t *a, gfx3d_color_op_t op)
{
    switch (op) {
        case GFX3D_COLOR_INVERT:
            x64_alu_ri(a, X64_XOR, 0, X64_RAX, -1);
            break;
        case GFX3D_COLOR_INVERT_ALPHA:
            x64_alu_ri(a, X64_XOR, 0, X64_RAX, (int32_t) 0xff000000u);
            break;
        case GFX3D_COLOR_OPAQUE:
            x64_alu_ri(a, X64_OR, 0, X64_RAX, (int32_t) 0xff000000u);
            break;
        default:
            break;
    }
}

/* V_FOG = clamp255(p.fog * 255.0f). Uses ecx and xmm4, xmm6, xmm7. */
static void
emit_fog_value(x64_t *a)
{
    x64_movaps(a, 4, X_P2);
    x64_mulps(a, 4, X_F255);
    x64jit_clamp255(a, 4, 6, 7);
    x64_movd_from_xmm(a, X64_RCX, 4);
    x64_store(a, 32, frame(V_FOG), X64_RCX);
}

/* The constants the loop keeps in xmm8 and xmm10-xmm15. Uses r11. */
static void
emit_constants(x64_t *a)
{
    x64_pop_rr(a, X64_PXOR, X_ZERO, X_ZERO);
    x64_broadcast32(a, X_F255, 0x437f0000, X64_R11); /* 255.0f */
    x64_broadcast32(a, X_D255, 0xff, X64_R11);
    x64_broadcast32(a, X_W255, 0x00ff00ff, X64_R11);
    x64_broadcast32(a, X_W127, 0x007f007f, X64_R11);
    x64_broadcast32(a, X_W8081, 0x80818081, X64_R11);
}

/* gfx3d_sample_stage(mem, st, i, ATTR, dx, dy, INPUTS); eax its result. */
static void
emit_stage_call(x64_t *a, unsigned int i)
{
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_MEM)));
    emit_outgoing(a, 0);
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_STATE)));
    emit_outgoing(a, 1);
    x64_mov_ri32(a, X64_RAX, i);
    emit_outgoing(a, 2);
    x64_lea(a, X64_RAX, frame(ATTR));
    emit_outgoing(a, 3);
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_DX)));
    emit_outgoing(a, 4);
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_DY)));
    emit_outgoing(a, 5);
    x64_lea(a, X64_RAX, frame(INPUTS));
    emit_outgoing(a, 6);
    x64_mov_ri64(a, X64_RAX, (uint64_t) (uintptr_t) gfx3d_sample_stage);
    x64_call_reg(a, X64_RAX);
}

/* The texel, level and fraction of each of the n stages into INPUTS, sampled by gfx3d_sample_stage at the
   attributes in xmm0 on, vectors of them, then what the calls clobber put back; jumps to 'skip' when a texel draws
   no pixel. esi holds the depth to write where depth is set. */
static void
emit_sample_stages(x64_t *a, const unsigned int *stages, unsigned int n, int vectors, int depth, size_t *skip)
{
    size_t failed[GFX3D_JIT_TEXTURES];

    x64_load(a, 32, X64_RAX, frame(V_ITER));
    x64_store(a, 32, frame(IN_ITERATED), X64_RAX);
    if (depth)
        x64_store(a, 32, frame(V_Z), X64_RSI);
    for (int v = 0; v < vectors; v++)
        x64_movups_store(a, frame(ATTR + 16 * v), X_P0 + v);
    for (unsigned int k = 0; k < n; k++) {
        emit_stage_call(a, stages[k]);
        if ((k + 1) < n) {
            x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
            failed[k] = x64_jcc(a, X64_CC_E);
        }
    }
    for (unsigned int k = 0; (k + 1) < n; k++)
        x64_patch(a, failed[k], a->pos);

    emit_constants(a);
    for (int v = 0; v < vectors; v++)
        x64_movaps_load(a, X_P0 + v, frame(ATTR + 16 * v));
    if (depth)
        x64_load(a, 32, X64_RSI, frame(V_Z));
    x64_alu_rr(a, X64_OR, 0, X64_RAX, X64_RAX);
    *skip = x64_jcc(a, X64_CC_E);
}

/* The stages' units, from the last up, each output at V_STAGE, or at its texel where the unit passes that; the
   frame offset of stage 0's output, V_NONE untextured. Uses what x64jit_unit does. */
static int32_t
emit_stage_units(x64_t *a, const gfx3d_combiner_t *c, unsigned int stages)
{
    int32_t next = V_NONE;

    for (int i = (int) stages - 1; i >= 0; i--) {
        const gfx3d_unit_t        *u      = &c->stage[i];
        const x64jit_unit_values_t values = {
            .texel    = IN_TEXEL(i),
            .fraction = IN_FRACTION(i),
            .level    = IN_LEVEL(i),
            .next     = next,
            .texture  = V_NONE,
            .color    = V_NONE
        };

        if (gfx3d_jit_unit_passes(u, GFX3D_SOURCE_TEXEL) && (u->flip == GFX3D_FLIP_NEVER)) {
            next = IN_TEXEL(i);
            continue;
        }
        x64jit_unit(a, c, u, &values);
        next = V_STAGE + 4 * i;
        x64_store(a, 32, frame(next), X64_RAX);
    }
    return next;
}

/* What the fog unit reads beyond the pixel's values: the lit colour unit's output. */
static const x64jit_unit_values_t fog_values = {
    .texel    = V_NONE,
    .fraction = V_NONE,
    .level    = V_NONE,
    .next     = V_NONE,
    .texture  = V_NONE,
    .color    = V_COLOR
};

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
    const int             depth  = st->depth_test || st->depth_write;
    const int             reads  = st->blend || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT);
    const unsigned int    zbytes = gfx3d_depth_bytes(st);
    const uint32_t        zmax   = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    gfx3d_jit_layout_t    layout;
    gfx3d_combiner_t      comb;
    x64jit_stage_tables_t tables[GFX3D_JIT_TEXTURES];
    unsigned int          called[GFX3D_JIT_TEXTURES];
    unsigned int          ncalled = 0;
    int                   sampled = 0;
    size_t                entry;
    const gfx3d_unit_t   *units[GFX3D_JIT_UNITS];
    unsigned int          nunits;
    int                   color_unit;
    int                   reads_depth = 0;
    int                   reads_fog   = 0;
    int                   vectors;
    const int             soa = gfx3d_jit_soa(st);
    size_t                to_scalar[2];
    size_t                nscalar = 0;
    x64_t                 asm_    = { code, cap, 0, 0 };
    x64_t                *a       = &asm_;
    size_t                exits[3];
    size_t                fallback[4];
    size_t                skips[GFX3D_JIT_TEXTURES * X64JIT_SAMPLE_SKIPS + 4];
    uint64_t              dither_table = 0;
    size_t                nexit = 0;
    size_t                nfall = 0;
    size_t                nskip = 0;
    size_t                no_step;
    size_t                loop;
    size_t                done;
    size_t                epilogue;
    double                zmax_double = (double) zmax;
    uint64_t              zmax_bits;

    *used = 0;
    if (!gfx3d_jit_covered(st, &layout))
        return NULL;
    gfx3d_combiner_of(st, &comb);
    color_unit = !gfx3d_jit_unit_passes(&comb.color, GFX3D_SOURCE_ITERATED);
    nunits     = gfx3d_jit_pixel_units(st, &comb, units);
    for (unsigned int i = 0; i < nunits; i++) {
        reads_depth |= gfx3d_jit_unit_reads(units[i], GFX3D_SOURCE_DEPTH);
        reads_fog |= gfx3d_jit_unit_reads(units[i], GFX3D_SOURCE_FOG);
    }
    /* the attribute vectors a pixel reads: z r g b and a sr sg sb, fog s0 t0 w0 for fog or a stage, s1 t1 w1 */
    vectors = (st->textures > 1) ? 4 : ((st->textures || reads_fog) ? 3 : 2);
    /* the stages sampled in the span, and those gfx3d_sample_stage samples */
    for (unsigned int i = 0; i < st->textures; i++) {
        if (gfx3d_jit_stage_inline(st, i))
            sampled = 1;
        else
            called[ncalled++] = i;
    }

    /* the decode tables and the dither table, then the code. The dither table holds gfx3d_jit_dither_entry's 4 rows of
       4 dwords, each row four times, so four from any x follow one another from either of GFX3D_DITHER_4X8's two
       columns. */
    x64jit_stage_tables(a, st, tables);
    if (st->dither) {
        while (a->pos & 15)
            x64_byte(a, 0);
        dither_table = (uint64_t) (uintptr_t) (a->code + a->pos);
        for (int i = 0; i < 64; i++)
            x64_u32(a, gfx3d_jit_dither_entry(st, (unsigned int) i >> 4, (unsigned int) i & 3));
    }
    entry = a->pos;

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
    emit_row_range(a, &st->color_buffer, layout.bytes, X64_R14, ROWS, offsetof(gfx3d_span_memory_t, color_delta),
                   &fallback[nfall++]);
    if (depth)
        emit_row_range(a, &st->depth_buffer, zbytes, X64_R15, ROWS + 8, offsetof(gfx3d_span_memory_t, depth_delta),
                       &fallback[nfall++]);

    /* rbp = this row's of the dither table */
    if (st->dither) {
        x64_mov_rr(a, 0, X64_RCX, X64_RAX);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, 3);
        x64_shl(a, 0, X64_RCX, 6);
        if (st->dither_matrix == GFX3D_DITHER_4X8) { /* rows 4-7: two columns on */
            x64_mov_rr(a, 0, X64_RDX, X64_RAX);
            x64_alu_ri(a, X64_AND, 0, X64_RDX, 4);
            x64_shl(a, 0, X64_RDX, 1);
            x64_alu_rr(a, X64_ADD, 0, X64_RCX, X64_RDX);
        }
        x64_mov_ri64(a, X64_RBP, dither_table);
        x64_alu_rr(a, X64_ADD, 1, X64_RBP, X64_RCX);
    }

    /* constants */
    emit_constants(a);
    if (color_unit || st->fog || (st->blend && (st->blend_arithmetic == GFX3D_BLEND_SUM_ONCE))) {
        static const struct {
            int32_t  at;
            uint32_t value;
        } consts[] = {
            { C_ONE,  1                         },
            { C_BIAS, 2 * (127 + 512 * 255) + 1 },
            { C_512,  512                       },
            { C_RCP,  0x3b008081                }, /* 1 / 510.0f */
            { C_TRUNC, 2 * 512 * 255 + 1        }
        };

        for (size_t i = 0; i < (sizeof(consts) / sizeof(consts[0])); i++) {
            x64_broadcast32(a, 4, consts[i].value, X64_RAX);
            x64_movups_store(a, frame(consts[i].at), 4);
        }
        x64_mov_ri32(a, X64_RAX, st->fog_color);
        x64_store(a, 32, frame(V_FOGC), X64_RAX);
    }
    x64_mov_ri32(a, X64_RAX, 0x3f800000); /* 1.0f */
    x64_store(a, 32, frame(ONE), X64_RAX);
    if (sampled)
        x64jit_stage_setup(a, st);
    memcpy(&zmax_bits, &zmax_double, 8);
    x64_mov_ri64(a, X64_RAX, zmax_bits);
    x64_store(a, 64, frame(ZMAX), X64_RAX);
    x64_store(a, 64, frame(ZMAX + 8), X64_RAX);
    if (soa)
        x64jit_soa_setup(a, st, &layout, zmax);

    /* start and dx as vectors in the frame; the attributes at x0 */
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_START)));
    emit_copy_attributes(a, X64_RAX, START);
    x64_load(a, 64, X64_RAX, frame(SLOT(ARG_DX)));
    emit_copy_attributes(a, X64_RAX, STEP);
    if (sampled) {
        x64_load(a, 64, X64_RAX, frame(SLOT(ARG_DY)));
        emit_copy_attributes(a, X64_RAX, DYV);
    }
    for (int v = 0; v < vectors; v++)
        x64_movaps_load(a, X_P0 + v, frame(START + 16 * v));

    /* flat: the colour of start and its specular adds, once */
    if (!st->gouraud) {
        x64jit_color(a, X_P0, X_P1);
        x64_store(a, 32, frame(V_FLAT), X64_RAX);
        if (st->specular) {
            x64jit_specular_adds(a, X_P1);
            x64_store(a, 32, frame(V_SPEC), X64_RCX);
        }
    }

    /* the attributes stepped to xs, as attr_step(&p, dx, (float) (xs - x0)) does: d * n, then added */
    x64_mov_rr(a, 0, X64_RAX, X64_R12);
    x64_alu_rm(a, X64_SUB, 0, X64_RAX, frame(SLOT(ARG_X0)));
    no_step = x64_jcc(a, X64_CC_E);
    x64_cvtsi2ss(a, 4, X64_RAX);
    x64_pshufd(a, 4, 4, 0);
    for (int v = 0; v < vectors; v++) {
        x64_movaps_load(a, 5, frame(STEP + 16 * v));
        x64_mulps(a, 5, 4);
        x64_sse_rr(a, X64_PS, 0, 0x58, v, 5); /* addps */
    }
    x64_patch(a, no_step, a->pos);

    /* four pixels at a time while four are left, then one at a time */
    if (soa)
        nscalar = x64jit_soa(a, st, &layout, zbytes, zmax, to_scalar);
    loop = a->pos;
    for (size_t i = 0; i < nscalar; i++)
        x64_patch(a, to_scalar[i], loop);
    x64_alu_rr(a, X64_CMP, 0, X64_R12, X64_R13);
    done = x64_jcc(a, X64_CC_GE);
    if (st->color_buffer.layout == GFX3D_LAYOUT_TILES)
        emit_tiled_address(a, &st->color_buffer, layout.bytes, X64_R14, ROWS);
    if (depth && (st->depth_buffer.layout == GFX3D_LAYOUT_TILES))
        emit_tiled_address(a, &st->depth_buffer, zbytes, X64_R15, ROWS + 8);

    if (depth) {
        /* z = (uint32_t) ((double) zc * zmax), zc = (p.z > 0) ? ((p.z < 1) ? p.z : 1) : 0, so NaN is 0 */
        x64_movss_load(a, 5, frame(ONE));
        x64_movaps(a, 4, X_P0);
        x64_cmpps(a, X64_CMP_LT, 4, 5); /* p.z < 1 */
        x64_movaps(a, 6, X_P0);
        x64_pop_rr(a, X64_PAND, 6, 4);
        x64_pop_rr(a, X64_PANDN, 4, 5); /* 1 where not below it */
        x64_pop_rr(a, X64_POR, 6, 4);
        x64_movaps(a, 4, X_ZERO);
        x64_cmpps(a, X64_CMP_LT, 4, X_P0); /* 0 < p.z */
        x64_pop_rr(a, X64_PAND, 6, 4);
        x64_movaps(a, 5, 6);
        x64_cvtss2sd(a, 5, 5);
        x64_sse_rm(a, X64_SD, 0, 0x59, 5, frame(ZMAX)); /* mulsd */
        x64_cvttsd2si64(a, X64_RAX, 5);
        x64_mov_rr(a, 0, X64_RSI, X64_RAX); /* the depth to write */
        if (st->depth_test) {
            x64_load(a, zbytes * 8, X64_RCX, x64_at_index(X64_RBX, X64_R15, 0, 0));
            if (st->depth_shift)
                x64_shr(a, 0, X64_RCX, (uint8_t) st->depth_shift);
            if (zmax != 0xffffffff)
                x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) zmax);
            nskip += (size_t) x64jit_compare_fail(a, st->depth_func, &skips[nskip]);
        }
    }

    /* the iterated colour, the stages' texels, the values the units read, the units, specular, the fog unit */
    if (st->gouraud)
        x64jit_color(a, X_P0, X_P1);
    else
        x64_load(a, 32, X64_RAX, frame(V_FLAT));
    x64_store(a, 32, frame(V_ITER), X64_RAX);
    for (unsigned int i = 0; i < st->textures; i++)
        if (gfx3d_jit_stage_inline(st, i))
            nskip += x64jit_sample(a, st, i, &tables[i], &skips[nskip]);
    if (ncalled)
        emit_sample_stages(a, called, ncalled, vectors, depth, &skips[nskip++]);
    if (reads_depth)
        emit_depth_source(a);
    if (reads_fog)
        emit_fog_value(a);
    if (color_unit) {
        /* only the colour unit reads the stages' outputs */
        const int32_t              stage0       = emit_stage_units(a, &comb, st->textures);
        const x64jit_unit_values_t color_values = {
            .texel    = V_NONE,
            .fraction = V_NONE,
            .level    = V_NONE,
            .next     = stage0,
            .texture  = stage0,
            .color    = V_NONE
        };

        x64jit_unit(a, &comb, &comb.color, &color_values);
    } else if (st->textures)
        x64_load(a, 32, X64_RAX, frame(V_ITER)); /* the calls took eax */
    if (st->specular) {
        if (st->gouraud)
            x64jit_specular_adds(a, X_P1);
        else
            x64_load(a, 32, X64_RCX, frame(V_SPEC));
        x64jit_add_specular(a);
    }
    if (st->color_op != GFX3D_COLOR_AS_IS) {
        /* the alpha test sees the colour as fog leaves it without the operation */
        if (st->alpha_test && (st->alpha_test_input == GFX3D_ALPHA_FRAGMENT)) {
            if (st->fog) {
                x64_store(a, 32, frame(V_COLOR), X64_RAX);
                x64jit_unit(a, &comb, &comb.fog, &fog_values);
                x64_store(a, 32, frame(V_TESTED), X64_RAX);
                x64_load(a, 32, X64_RAX, frame(V_COLOR));
            } else
                x64_store(a, 32, frame(V_TESTED), X64_RAX);
        }
        emit_color_op(a, st->color_op);
    }
    if (st->fog) {
        x64_store(a, 32, frame(V_COLOR), X64_RAX);
        x64jit_unit(a, &comb, &comb.fog, &fog_values);
    }

    if (st->alpha_test) {
        /* the texel's alpha is stage 0's, 255 untextured; the diffuse alpha is the iterated colour's */
        if ((st->alpha_test_input == GFX3D_ALPHA_TEXEL) && !st->textures) {
            if (!gfx3d_compare(st->alpha_func, 0xff, st->alpha_ref))
                skips[nskip++] = x64_jmp(a);
        } else {
            x64_mov_rr(a, 0, X64_RDI, X64_RAX);
            if (st->alpha_test_input == GFX3D_ALPHA_DIFFUSE)
                x64_load(a, 32, X64_RAX, frame(V_ITER));
            else if (st->alpha_test_input == GFX3D_ALPHA_TEXEL)
                x64_load(a, 32, X64_RAX, frame(IN_TEXEL(0)));
            else if (st->color_op != GFX3D_COLOR_AS_IS)
                x64_load(a, 32, X64_RAX, frame(V_TESTED));
            x64_shr(a, 0, X64_RAX, 24);
            x64_mov_ri32(a, X64_RCX, st->alpha_ref);
            nskip += (size_t) x64jit_compare_fail(a, st->alpha_func, &skips[nskip]);
            x64_mov_rr(a, 0, X64_RAX, X64_RDI);
        }
    }

    /* the destination key: no pixel where the colour stored matches */
    if (st->dest_key.mode != GFX3D_KEY_OFF) {
        x64_load(a, layout.bytes * 8, X64_RCX, x64_at_index(X64_RBX, X64_R14, 0, 0));
        x64_alu_ri(a, X64_XOR, 0, X64_RCX, (int32_t) st->dest_key.key);
        x64_alu_ri(a, X64_AND, 0, X64_RCX, (int32_t) st->dest_key.mask);
        skips[nskip++] = x64_jcc(a, (st->dest_key.mode == GFX3D_KEY_EQUAL) ? X64_CC_E : X64_CC_NE);
    }

    if (st->depth_write) {
        if (st->depth_shift)
            x64_shl(a, 0, X64_RSI, (uint8_t) st->depth_shift);
        x64jit_masked_store(a, zbytes, X64_R15, X64_RSI, zmax << st->depth_shift);
    }

    /* write_color */
    if (reads) {
        x64_mov_rr(a, 0, X64_RDI, X64_RAX);
        x64_shr(a, 0, X64_RDI, 24); /* the alpha before blending */
        x64_load(a, layout.bytes * 8, X64_RDX, x64_at_index(X64_RBX, X64_R14, 0, 0));
        x64jit_unpack(a, &layout, X64_RDX);
        if (st->dest_zero_extend && (gfx3d_zero_extend_mask(st->color_format) != 0xffffffff))
            x64_alu_ri(a, X64_AND, 0, X64_RDX, (int32_t) gfx3d_zero_extend_mask(st->color_format));
    }
    if (st->blend)
        x64jit_blend(a, st);
    if (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT)
        x64jit_dest_alpha(a, st->dest_alpha);
    if (st->dither) {
        unsigned int bits[3];

        if (gfx3d_dither_bits(st->color_format, &bits[0], &bits[1], &bits[2])) {
            x64_mov_rr(a, 0, X64_RCX, X64_R12);
            x64_alu_ri(a, X64_AND, 0, X64_RCX, 3);
            if (gfx3d_jit_full_range(st)) {
                x64_load(a, 32, X64_RCX, x64_at_index(X64_RBP, X64_RCX, 2, 0));
                x64jit_full_range(a, st->color_format, st->dither == GFX3D_DITHER_FULL_RANGE_GREEN);
            } else {
                x64_movd_load(a, 6, x64_at_index(X64_RBP, X64_RCX, 2, 0));
                x64jit_add_steps(a);
            }
            if (st->dither_red_max)
                x64jit_limit_red(a, st->color_format, st->dither_red_max);
        }
    } else if (st->round && gfx3d_jit_step_adds(st->color_format, 8)) {
        x64_mov_ri32(a, X64_R11, gfx3d_jit_step_adds(st->color_format, 8)); /* half a step: truncation rounds */
        x64_movd_to_xmm(a, 0, 6, X64_R11);
        x64jit_add_steps(a);
    }
    x64jit_pack(a, &layout);
    x64jit_masked_store(a, layout.bytes, X64_R14, X64_RAX, st->color_write_mask);

    /* the next pixel, as attr_step(&p, dx, 1.0f) does */
    for (size_t i = 0; i < nskip; i++)
        x64_patch(a, skips[i], a->pos);
    if (st->color_buffer.layout != GFX3D_LAYOUT_TILES)
        x64_alu_ri(a, X64_ADD, 1, X64_R14, (int32_t) layout.bytes);
    if (depth && (st->depth_buffer.layout != GFX3D_LAYOUT_TILES))
        x64_alu_ri(a, X64_ADD, 1, X64_R15, (int32_t) zbytes);
    x64_addps_mem(a, X_P0, frame(STEP));
    if (st->gouraud)
        x64_addps_mem(a, X_P1, frame(STEP + 16));
    for (int v = 2; v < vectors; v++)
        x64_addps_mem(a, X_P0 + v, frame(STEP + 16 * v));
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
    return (gfx3d_span_fn) (void *) (code + entry);
}

const gfx3d_jit_compile_t gfx3d_jit_host_compile = compile_x86_64;
