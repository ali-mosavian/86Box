/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the arm64 span compiler.
 *
 *          A compiled span does for one row what gfx3d_shade_span does
 *          for the state it was compiled for, with every choice the state
 *          makes taken at compile time: the same float steps in the same
 *          order, the same clamps and conversions, the same integer
 *          arithmetic. The interpreter is the reference and verify mode
 *          compares the two. It covers what gfx3d_jit_covered covers and
 *          samples the stages gfx3d_jit_stage_inline names in the span;
 *          others are sampled by gfx3d_sample_stage, called from the span.
 *
 *          The interpolated attributes are four vectors of the 15 floats
 *          of gfx3d_attr_t: z r g b, a sr sg sb, fog s0 t0 w0, s1 t1 w1.
 *          One fadd a vector steps every field with the same float add
 *          the interpreter does field by field.
 *
 *          The row's pixels are written only after a check that every
 *          one lies in video memory; a row that fails it, rare, is shaded
 *          by the interpreter, which drops each pixel outside instead. A
 *          row of a buffer stored in rows is moved by the delta its span
 *          memory (gfx3d_span_memory_t) gives, so a paged memory's runs
 *          land in their pages.
 *
 *          Registers in the loop: x19 video memory, w20 x, w21 the end,
 *          x22 the colour address, x23 the depth address, each stepped by
 *          a pixel, or made from x for a tiled buffer, x24 this row's
 *          dither adds, w25 the depth to write; v0-v3 the attribute
 *          vectors in use, v24-v27 their steps, v16-v21 the constants of
 *          a64jit_constants. AAPCS64 keeps x19-x28 across the stage calls;
 *          the vectors are put back after. x18 and v8-v15 are never
 *          touched.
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
#include <string.h>
#include "software/jit/gfx3d_jit.h"
#include "software/jit/gfx3d_jit_arm64.h"

/* the attributes' first 16 floats as four vectors of four floats: the coordinates of the stages a span samples are
   among them, which alone the stage calls read; the w after them only depths and fogs the span refuses read */
_Static_assert(offsetof(gfx3d_attr_t, tex[GFX3D_JIT_TEXTURES]) <= 16 * sizeof(float), "the stages' coordinates are in the vectors");
_Static_assert(offsetof(gfx3d_attr_t, a) == 16, "a starts the second vector");
_Static_assert(offsetof(gfx3d_attr_t, fog) == 32, "fog starts the third vector");
_Static_assert(16 * sizeof(float) <= INPUTS - ATTR, "the vectors fit ATTR");
_Static_assert(sizeof(gfx3d_inputs_t) <= FLIP - INPUTS, "the inputs fit INPUTS");
_Static_assert(V_STAGE + 4 * GFX3D_JIT_TEXTURES <= ATTR, "the values fit before ATTR");
_Static_assert(FRAME < 4096, "the frame is one sub");

/* x19-x30, in pairs */

/* w0 = w0 after a colour operation. Uses w5. */
static void
emit_color_op(a64_t *a, gfx3d_color_op_t op)
{
    switch (op) {
        case GFX3D_COLOR_INVERT:
            a64_mvn(a, 0, 0, 0);
            break;
        case GFX3D_COLOR_INVERT_ALPHA:
            a64_mov_imm(a, 5, 0xff000000u);
            a64_eor(a, 0, 0, 0, 5);
            break;
        case GFX3D_COLOR_OPAQUE:
            a64_mov_imm(a, 5, 0xff000000u);
            a64_orr(a, 0, 0, 0, 5);
            break;
        default:
            break;
    }
}

static void
emit_saves(a64_t *a, int load)
{
    for (int r = 19; r < 31; r += 2) {
        if (load)
            a64_ldp(a, r, r + 1, SAVES + 8 * (r - 19));
        else
            a64_stp(a, r, r + 1, SAVES + 8 * (r - 19));
    }
}

/* The attribute block at xn copied into the frame at dst as four vectors, the 16th float 0. Uses x6. */
static void
emit_copy_attributes(a64_t *a, int xn, int32_t dst)
{
    for (int i = 0; i < 7; i++) {
        a64_ldr(a, 64, 6, xn, 8 * i);
        a64_str(a, 64, 6, FRAME_AT(dst + 8 * i));
    }
    a64_ldr(a, 32, 6, xn, 56);
    a64_str(a, 64, 6, FRAME_AT(dst + 56)); /* the last float and a zero */
}

/* The attribute vectors and their steps, from the frame at at. */
static void
emit_load_vectors(a64_t *a, int vectors, int32_t at)
{
    for (int v = 0; v < vectors; v++) {
        a64_ldr_v(a, 128, V_P0 + v, FRAME_AT(at + 16 * v));
        a64_ldr_v(a, 128, V_STEP0 + v, FRAME_AT(STEP + 16 * v));
    }
}

/* dst += the offset within a tiled buffer's row of tiles of the byte at x in x6 (64 bits), as gfx3d_address. Uses
   x6 and x7. */
static void
emit_in_tiles(a64_t *a, const gfx3d_buffer_t *b, int dst)
{
    a64_lsr(a, 1, 7, 6, b->log2_tile_width);
    a64_lsl(a, 1, 7, 7, b->log2_tile_width + b->log2_tile_height);
    a64_add(a, 1, dst, dst, 7);
    if (b->log2_tile_width) { /* a ubfx takes a bit or more */
        a64_ubfx(a, 1, 6, 6, 0, b->log2_tile_width);
        a64_add(a, 1, dst, dst, 6);
    }
}

/* Checks the row's last byte of a buffer against the memory size in x10 (falls to 'fallback'), and leaves the
   address of pixel xs in dst, moved by the delta at delta of the span memory in x0, or for a tiled buffer the
   address of its row of tiles at row in the frame. w2 holds y. Uses x6-x9. */
static void
emit_row_range(a64_t *a, const gfx3d_buffer_t *b, unsigned int bytes, int dst, int32_t row, uint32_t delta,
               size_t *fallback)
{
    a64_mov(a, 0, 8, 2); /* y, zero-extended */
    if (b->log2_interleave)
        a64_lsr(a, 0, 8, 8, b->log2_interleave); /* the buffer's own row */
    if (b->layout == GFX3D_LAYOUT_TILES) {
        a64_mov_imm(a, 9, 0);
        if (b->log2_tile_height) { /* a ubfx takes a bit or more */
            a64_ubfx(a, 0, 9, 8, 0, b->log2_tile_height);
            a64_lsl(a, 1, 9, 9, b->log2_tile_width);
        }
        a64_lsr(a, 0, 8, 8, b->log2_tile_height);
    }
    a64_mov_imm(a, 7, b->pitch);
    a64_mul(a, 1, 8, 8, 7);
    if (b->layout == GFX3D_LAYOUT_TILES)
        a64_add(a, 1, 8, 8, 9);
    a64_mov_imm(a, 7, b->offset);
    a64_add(a, 1, 8, 8, 7); /* the row's address, 64 bits */
    a64_mov_imm(a, 7, bytes);
    if (b->layout == GFX3D_LAYOUT_TILES) {
        a64_str(a, 64, 8, FRAME_AT(row));
        a64_sub_imm(a, 0, 6, R_END, 1);
        a64_mul(a, 1, 6, 6, 7);
        emit_in_tiles(a, b, 8);
        a64_add_imm(a, 1, 8, 8, bytes);
        a64_cmp(a, 1, 8, 10); /* one past the last byte <= size */
        *fallback = a64_bcc(a, A64_HI);
        return;
    }
    a64_mov(a, 0, 6, R_END);
    a64_madd(a, 1, 6, 6, 7, 8);
    a64_cmp(a, 1, 6, 10);
    *fallback = a64_bcc(a, A64_HI);
    a64_mov(a, 0, 6, R_X);
    a64_madd(a, 1, dst, 6, 7, 8);
    a64_ldr(a, 64, 7, 0, delta);
    a64_add(a, 1, dst, dst, 7);
}

/* dst = the address of pixel x of a tiled buffer whose row of tiles is at row in the frame. Uses x6 and x7. */
static void
emit_tiled_address(a64_t *a, const gfx3d_buffer_t *b, unsigned int bytes, int dst, int32_t row)
{
    a64_ldr(a, 64, dst, FRAME_AT(row));
    a64_mov_imm(a, 7, bytes);
    a64_mov(a, 0, 6, R_X);
    a64_mul(a, 1, 6, 6, 7);
    emit_in_tiles(a, b, dst);
}

/* V_DEPTH = the depth as a combiner source: min(depth16(p.z) >> 8, 255) in each channel. Uses w5, x6 and v5-v6. */
static void
emit_depth_source(a64_t *a)
{
    size_t positive;
    size_t near;
    size_t done[2];

    a64_mov_imm(a, 5, 0);
    a64_fcmp_zero(a, V_P0);
    positive = a64_bcc(a, A64_GT);
    done[0]  = a64_b(a); /* p.z <= 0, or NaN */
    a64_patch(a, positive, a->pos);
    a64_mov_imm(a, 5, 0xffffff);
    a64_mov_imm(a, 6, 0x43800000); /* 256.0f */
    a64_fmov_from_w(a, 5, 6);
    a64_fcmp(a, V_P0, 5);
    near    = a64_bcc(a, A64_MI);
    done[1] = a64_b(a);
    a64_patch(a, near, a->pos);
    {
        const double d = 65535.0;
        uint64_t     bits;

        memcpy(&bits, &d, 8);
        a64_mov_imm64(a, 6, bits);
    }
    a64_fcvt_ds(a, 5, V_P0);
    a64_fmov_from_x(a, 6, 6);
    a64_fop(a, A64_FMUL_D, 5, 5, 6);
    a64_fcvtzu_d(a, 0, 5, 5);
    a64_patch(a, done[0], a->pos);
    a64_patch(a, done[1], a->pos);
    a64_lsr(a, 0, 5, 5, 8);
    a64_mov_imm(a, 6, 0xff);
    a64_cmp(a, 0, 5, 6);
    a64_csel(a, 0, 5, 5, 6, A64_LS);
    a64_mov_imm(a, 6, 0x01010101);
    a64_mul(a, 0, 5, 5, 6);
    a64_str(a, 32, 5, FRAME_AT(V_DEPTH));
}

/* V_FOG = clamp255(p.fog * 255.0f). Uses w1 and v4. */
static void
emit_fog_value(a64_t *a)
{
    a64_fop(a, A64_FMUL, 4, V_P2, V_F255);
    a64_fop(a, A64_FMAXNM, 4, 4, V_ZERO);
    a64_fop(a, A64_FMINNM, 4, 4, V_F255);
    a64_fcvtzs(a, 1, 4);
    a64_str(a, 32, 1, FRAME_AT(V_FOG));
}

/* gfx3d_sample_stage(mem, st, i, ATTR, dx, dy, INPUTS); w0 its result. */
static void
emit_stage_call(a64_t *a, unsigned int i)
{
    a64_ldr(a, 64, 0, FRAME_AT(SLOT(ARG_MEM)));
    a64_ldr(a, 64, 1, FRAME_AT(SLOT(ARG_STATE)));
    a64_mov_imm(a, 2, i);
    a64_add_imm(a, 1, 3, A64_SP, ATTR);
    a64_ldr(a, 64, 4, FRAME_AT(SLOT(ARG_DX)));
    a64_ldr(a, 64, 5, FRAME_AT(SLOT(ARG_DY)));
    a64_add_imm(a, 1, 6, A64_SP, INPUTS);
    a64_mov_imm64(a, 16, (uint64_t) (uintptr_t) gfx3d_sample_stage);
    a64_blr(a, 16);
}

/* The texel, level and fraction of each of the n stages into INPUTS, sampled by gfx3d_sample_stage at the
   attributes in v0 on, vectors of them, then the vectors and constants the calls clobber put back; branches to
   'skip' when a texel draws no pixel. */
static void
emit_sample_stages(a64_t *a, const unsigned int *stages, unsigned int n, int vectors, size_t *skip)
{
    size_t failed[GFX3D_JIT_TEXTURES];

    a64_ldr(a, 32, 0, FRAME_AT(V_ITER));
    a64_str(a, 32, 0, FRAME_AT(IN_ITERATED));
    for (int v = 0; v < vectors; v++)
        a64_str_v(a, 128, V_P0 + v, FRAME_AT(ATTR + 16 * v));
    for (unsigned int k = 0; k < n; k++) {
        emit_stage_call(a, stages[k]);
        if ((k + 1) < n)
            failed[k] = a64_cbz(a, 0, 0);
    }
    for (unsigned int k = 0; (k + 1) < n; k++)
        a64_patch(a, failed[k], a->pos);
    a64jit_constants(a);
    emit_load_vectors(a, vectors, ATTR);
    *skip = a64_cbz(a, 0, 0);
}

/* The stages' units, from the last up, each output at V_STAGE, or at its texel where the unit passes that; the
   frame offset of stage 0's output, V_NONE untextured. Uses what a64jit_unit does. */
static int32_t
emit_stage_units(a64_t *a, const gfx3d_combiner_t *c, unsigned int stages)
{
    int32_t next = V_NONE;

    for (int i = (int) stages - 1; i >= 0; i--) {
        const gfx3d_unit_t        *u      = &c->stage[i];
        const a64jit_unit_values_t values = {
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
        a64jit_unit(a, c, u, &values);
        next = V_STAGE + 4 * i;
        a64_str(a, 32, 0, FRAME_AT(next));
    }
    return next;
}

/* What the fog unit reads beyond the pixel's values: the lit colour unit's output. */
static const a64jit_unit_values_t fog_values = {
    .texel    = V_NONE,
    .fraction = V_NONE,
    .level    = V_NONE,
    .next     = V_NONE,
    .texture  = V_NONE,
    .color    = V_COLOR
};

/* the dword at the frame offset at, broadcast into four of them */
static void
emit_broadcast(a64_t *a, int32_t at, uint32_t value)
{
    a64_mov_imm(a, 5, value);
    a64_dup_w(a, 4, 5);
    a64_str_v(a, 128, 4, FRAME_AT(at));
}

static gfx3d_span_fn
compile_arm64(uint8_t *code, size_t cap, size_t *used, const gfx3d_state_t *st)
{
    const int             depth  = st->depth_test || st->depth_write;
    const int             reads  = st->blend || (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT);
    const unsigned int    zbytes = gfx3d_depth_bytes(st);
    const uint32_t        zmax   = (st->depth_bits >= 32) ? 0xffffffff : ((1u << st->depth_bits) - 1);
    gfx3d_jit_layout_t    layout;
    gfx3d_combiner_t      comb;
    a64jit_stage_tables_t tables[GFX3D_JIT_TEXTURES];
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
    a64_t                 asm_    = { code, cap, 0, 0 };
    a64_t                *a       = &asm_;
    size_t                exits[3];
    size_t                fallback[4];
    size_t                skips[GFX3D_JIT_TEXTURES * A64JIT_SAMPLE_SKIPS + 3];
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

    /* the stages' tables, then the code */
    a64jit_stage_tables(a, st, tables);
    entry = a->pos;

    /* prologue: the frame, callee-saved registers, the arguments kept */
    a64_sub_imm(a, 1, A64_SP, A64_SP, FRAME);
    emit_saves(a, 0);
    for (int i = 0; i < ARG_COUNT; i++)
        a64_str(a, 64, i, FRAME_AT(SLOT(i)));

    /* xs = max(x0, clip_left), xe = min(x1, clip_right); nothing to do outside the clip */
    a64_mov_imm(a, 5, (uint32_t) st->clip_left);
    a64_cmp(a, 0, 3, 5);
    a64_csel(a, 0, R_X, 3, 5, A64_GT);
    a64_mov_imm(a, 5, (uint32_t) st->clip_right);
    a64_cmp(a, 0, 4, 5);
    a64_csel(a, 0, R_END, 4, 5, A64_LT);
    a64_cmp(a, 0, R_X, R_END);
    exits[nexit++] = a64_bcc(a, A64_GE);
    a64_mov_imm(a, 5, (uint32_t) st->clip_top);
    a64_cmp(a, 0, 2, 5);
    exits[nexit++] = a64_bcc(a, A64_LT);
    a64_mov_imm(a, 5, (uint32_t) st->clip_bottom);
    a64_cmp(a, 0, 2, 5);
    exits[nexit++] = a64_bcc(a, A64_GE);

    /* the whole row in video memory, or the interpreter draws it */
    a64_cmp_imm(a, 0, 2, 0);
    fallback[nfall++] = a64_bcc(a, A64_LT); /* y < 0 */
    a64_cmp_imm(a, 0, R_X, 0);
    fallback[nfall++] = a64_bcc(a, A64_LT); /* xs < 0 */
    a64_ldr(a, 64, R_MEM, 0, offsetof(gfx3d_memory_t, base));
    a64_ldr(a, 32, 10, 0, offsetof(gfx3d_memory_t, size));
    emit_row_range(a, &st->color_buffer, layout.bytes, R_COLOR, ROWS, offsetof(gfx3d_span_memory_t, color_delta),
                   &fallback[nfall++]);
    if (depth)
        emit_row_range(a, &st->depth_buffer, zbytes, R_DEPTH, ROWS + 8, offsetof(gfx3d_span_memory_t, depth_delta),
                       &fallback[nfall++]);

    /* this row's dither adds, the four of (y & 3, x & 3), twice, so four from any x follow one another */
    if (st->dither) {
        for (int i = 0; i < 32; i++) {
            a64_mov_imm(a, 5, gfx3d_jit_step_adds(st->color_format, gfx3d_bayer4[i >> 3][i & 3]));
            a64_str(a, 32, 5, FRAME_AT(DITHER + 4 * i));
        }
        a64_ubfx(a, 0, 6, 2, 0, 2);
        a64_lsl(a, 1, 6, 6, 5);
        a64_add_imm(a, 1, R_DITHER, A64_SP, DITHER);
        a64_add(a, 1, R_DITHER, R_DITHER, 6);
    }

    /* constants */
    a64jit_constants(a);
    if (color_unit || st->fog) {
        emit_broadcast(a, C_ONE, 1);
        emit_broadcast(a, C_BIAS, 2 * (127 + 512 * 255) + 1);
        emit_broadcast(a, C_512, 512);
        emit_broadcast(a, C_RCP, 0x3b008081); /* 1 / 510.0f */
        a64_mov_imm(a, 5, st->fog_color);
        a64_str(a, 32, 5, FRAME_AT(V_FOGC));
    }
    a64_mov_imm(a, 5, 0x3f800000); /* 1.0f */
    a64_str(a, 32, 5, FRAME_AT(ONE));
    memcpy(&zmax_bits, &zmax_double, 8);
    a64_mov_imm64(a, 5, zmax_bits);
    a64_str(a, 64, 5, FRAME_AT(ZMAX));
    a64_str(a, 64, 5, FRAME_AT(ZMAX + 8));
    if (soa)
        a64jit_soa_setup(a, st, &layout, zmax);
    if (sampled)
        a64jit_stage_setup(a, st);

    /* start, dx and dy as vectors in the frame; the attributes at x0 and their steps */
    a64_ldr(a, 64, 5, FRAME_AT(SLOT(ARG_START)));
    emit_copy_attributes(a, 5, START);
    a64_ldr(a, 64, 5, FRAME_AT(SLOT(ARG_DX)));
    emit_copy_attributes(a, 5, STEP);
    if (sampled) {
        a64_ldr(a, 64, 5, FRAME_AT(SLOT(ARG_DY)));
        emit_copy_attributes(a, 5, DYV);
    }
    emit_load_vectors(a, vectors, START);

    /* flat: the colour of start and its specular adds, once */
    if (!st->gouraud) {
        a64jit_color(a, V_P0, V_P1);
        a64_str(a, 32, 0, FRAME_AT(V_FLAT));
        if (st->specular) {
            a64jit_specular_adds(a, V_P1);
            a64_str(a, 32, 1, FRAME_AT(V_SPEC));
        }
    }

    /* the attributes stepped to xs, as attr_step(&p, dx, (float) (xs - x0)) does: d * n, then added */
    a64_ldr(a, 32, 6, FRAME_AT(SLOT(ARG_X0)));
    a64_sub(a, 0, 6, R_X, 6);
    no_step = a64_cbz(a, 0, 6);
    a64_scvtf(a, 4, 6);
    a64_dup_lane(a, 4, 4, 0);
    for (int v = 0; v < vectors; v++) {
        a64_vop(a, A64_V_FMUL, 5, V_STEP0 + v, 4);
        a64_vop(a, A64_V_FADD, V_P0 + v, V_P0 + v, 5);
    }
    a64_patch(a, no_step, a->pos);

    /* four pixels at a time while four are left, then one at a time */
    if (soa)
        nscalar = a64jit_soa(a, st, &layout, zbytes, to_scalar);
    loop = a->pos;
    for (size_t i = 0; i < nscalar; i++)
        a64_patch(a, to_scalar[i], loop);
    a64_cmp(a, 0, R_X, R_END);
    done = a64_bcc(a, A64_GE);
    if (st->color_buffer.layout == GFX3D_LAYOUT_TILES)
        emit_tiled_address(a, &st->color_buffer, layout.bytes, R_COLOR, ROWS);
    if (depth && (st->depth_buffer.layout == GFX3D_LAYOUT_TILES))
        emit_tiled_address(a, &st->depth_buffer, zbytes, R_DEPTH, ROWS + 8);

    if (depth) {
        /* z = (uint32_t) ((double) zc * zmax), zc = (p.z > 0) ? ((p.z < 1) ? p.z : 1) : 0, so NaN is 0 */
        a64_fop(a, A64_FMAXNM, 4, V_P0, V_ZERO);
        a64_ldr_v(a, 32, 5, FRAME_AT(ONE));
        a64_fop(a, A64_FMINNM, 4, 4, 5);
        a64_fcvt_ds(a, 4, 4);
        a64_ldr_v(a, 64, 5, FRAME_AT(ZMAX));
        a64_fop(a, A64_FMUL_D, 4, 4, 5);
        a64_fcvtzu_d(a, 0, R_Z, 4);
        if (st->depth_test) {
            a64_ldst_reg(a, 1, zbytes * 8, 1, R_MEM, R_DEPTH, 0);
            if (st->depth_shift)
                a64_lsr(a, 0, 1, 1, st->depth_shift);
            if (zmax != 0xffffffff) {
                a64_mov_imm(a, 5, zmax);
                a64_and(a, 0, 1, 1, 5);
            }
            a64_mov(a, 0, 0, R_Z);
            nskip += (size_t) a64jit_compare_fail(a, st->depth_func, &skips[nskip]);
        }
    }

    /* the iterated colour, the stages' texels, the values the units read, the units, specular, the fog unit */
    if (st->gouraud)
        a64jit_color(a, V_P0, V_P1);
    else
        a64_ldr(a, 32, 0, FRAME_AT(V_FLAT));
    a64_str(a, 32, 0, FRAME_AT(V_ITER));
    for (unsigned int i = 0; i < st->textures; i++)
        if (gfx3d_jit_stage_inline(st, i))
            nskip += a64jit_sample(a, st, i, &tables[i], &skips[nskip]);
    if (ncalled)
        emit_sample_stages(a, called, ncalled, vectors, &skips[nskip++]);
    if (reads_depth)
        emit_depth_source(a);
    if (reads_fog)
        emit_fog_value(a);
    if (color_unit) {
        /* only the colour unit reads the stages' outputs */
        const int32_t              stage0       = emit_stage_units(a, &comb, st->textures);
        const a64jit_unit_values_t color_values = {
            .texel    = V_NONE,
            .fraction = V_NONE,
            .level    = V_NONE,
            .next     = stage0,
            .texture  = stage0,
            .color    = V_NONE
        };

        a64jit_unit(a, &comb, &comb.color, &color_values);
    } else if (st->textures)
        a64_ldr(a, 32, 0, FRAME_AT(V_ITER)); /* the stages took w0 */
    if (st->specular) {
        if (st->gouraud)
            a64jit_specular_adds(a, V_P1);
        else
            a64_ldr(a, 32, 1, FRAME_AT(V_SPEC));
        a64jit_add_specular(a);
    }
    if (st->color_op != GFX3D_COLOR_AS_IS) {
        /* the alpha test sees the colour as fog leaves it without the operation */
        if (st->alpha_test && (st->alpha_test_input == GFX3D_ALPHA_FRAGMENT)) {
            if (st->fog) {
                a64_str(a, 32, 0, FRAME_AT(V_COLOR));
                a64jit_unit(a, &comb, &comb.fog, &fog_values);
                a64_str(a, 32, 0, FRAME_AT(V_TESTED));
                a64_ldr(a, 32, 0, FRAME_AT(V_COLOR));
            } else
                a64_str(a, 32, 0, FRAME_AT(V_TESTED));
        }
        emit_color_op(a, st->color_op);
    }
    if (st->fog) {
        a64_str(a, 32, 0, FRAME_AT(V_COLOR));
        a64jit_unit(a, &comb, &comb.fog, &fog_values);
    }

    if (st->alpha_test) {
        /* the texel's alpha is stage 0's, 255 untextured; the diffuse alpha is the iterated colour's */
        if ((st->alpha_test_input == GFX3D_ALPHA_TEXEL) && !st->textures) {
            if (!gfx3d_compare(st->alpha_func, 0xff, st->alpha_ref))
                skips[nskip++] = a64_b(a);
        } else {
            a64_mov(a, 0, 7, 0);
            if (st->alpha_test_input == GFX3D_ALPHA_DIFFUSE)
                a64_ldr(a, 32, 0, FRAME_AT(V_ITER));
            else if (st->alpha_test_input == GFX3D_ALPHA_TEXEL)
                a64_ldr(a, 32, 0, FRAME_AT(IN_TEXEL(0)));
            else if (st->color_op != GFX3D_COLOR_AS_IS)
                a64_ldr(a, 32, 0, FRAME_AT(V_TESTED));
            a64_lsr(a, 0, 0, 0, 24);
            a64_mov_imm(a, 1, st->alpha_ref);
            nskip += (size_t) a64jit_compare_fail(a, st->alpha_func, &skips[nskip]);
            a64_mov(a, 0, 0, 7);
        }
    }

    if (st->depth_write) {
        if (st->depth_shift)
            a64_lsl(a, 0, R_Z, R_Z, st->depth_shift);
        a64jit_masked_store(a, zbytes, R_DEPTH, R_Z, zmax << st->depth_shift);
    }

    /* write_color */
    if (reads) {
        a64_lsr(a, 0, 3, 0, 24); /* the alpha before blending */
        a64_ldst_reg(a, 1, layout.bytes * 8, 2, R_MEM, R_COLOR, 0);
        a64jit_unpack(a, &layout, 2);
        if (st->dest_zero_extend && (gfx3d_zero_extend_mask(st->color_format) != 0xffffffff)) {
            a64_mov_imm(a, 5, gfx3d_zero_extend_mask(st->color_format));
            a64_and(a, 0, 2, 2, 5);
        }
    }
    if (st->blend)
        a64jit_blend(a, st);
    if (st->dest_alpha != GFX3D_DEST_ALPHA_RESULT)
        a64jit_dest_alpha(a, st->dest_alpha);
    if (st->dither) {
        if (gfx3d_jit_step_adds(st->color_format, 15)) {
            a64_ubfx(a, 0, 6, R_X, 0, 2);
            a64_ldst_reg(a, 1, 32, 6, R_DITHER, 6, 1);
            a64jit_add_steps(a, 6);
        }
    } else if (st->round && gfx3d_jit_step_adds(st->color_format, 8)) {
        a64_mov_imm(a, 6, gfx3d_jit_step_adds(st->color_format, 8)); /* half a step: truncation rounds */
        a64jit_add_steps(a, 6);
    }
    a64jit_pack(a, &layout);
    a64jit_masked_store(a, layout.bytes, R_COLOR, 0, st->color_write_mask);

    /* the next pixel, as attr_step(&p, dx, 1.0f) does */
    for (size_t i = 0; i < nskip; i++)
        a64_patch(a, skips[i], a->pos);
    if (st->color_buffer.layout != GFX3D_LAYOUT_TILES)
        a64_add_imm(a, 1, R_COLOR, R_COLOR, layout.bytes);
    if (depth && (st->depth_buffer.layout != GFX3D_LAYOUT_TILES))
        a64_add_imm(a, 1, R_DEPTH, R_DEPTH, zbytes);
    a64_vop(a, A64_V_FADD, V_P0, V_P0, V_STEP0);
    if (st->gouraud)
        a64_vop(a, A64_V_FADD, V_P1, V_P1, V_STEP0 + 1);
    for (int v = 2; v < vectors; v++)
        a64_vop(a, A64_V_FADD, V_P0 + v, V_P0 + v, V_STEP0 + v);
    a64_add_imm(a, 0, R_X, R_X, 1);
    a64_patch(a, a64_b(a), loop);

    /* the interpreter draws a row that is not wholly in video memory */
    for (size_t i = 0; i < nfall; i++)
        a64_patch(a, fallback[i], a->pos);
    for (int i = 0; i < ARG_COUNT; i++)
        a64_ldr(a, 64, i, FRAME_AT(SLOT(i)));
    a64_mov_imm64(a, 16, (uint64_t) (uintptr_t) gfx3d_shade_span);
    a64_blr(a, 16);

    epilogue = a->pos;
    a64_patch(a, done, epilogue);
    for (size_t i = 0; i < nexit; i++)
        a64_patch(a, exits[i], epilogue);
    emit_saves(a, 1);
    a64_add_imm(a, 1, A64_SP, A64_SP, FRAME);
    a64_ret(a);

    if (a->overflow)
        return NULL;
    *used = a->pos;
    return (gfx3d_span_fn) (void *) (code + entry);
}

const gfx3d_jit_compile_t gfx3d_jit_host_compile = compile_arm64;
