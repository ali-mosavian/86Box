/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the files of the arm64 span compiler
 *          share: the frame of a compiled span, the registers its loop
 *          keeps, and the stages each file emits.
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
#ifndef VIDEO_GFX3D_JIT_ARM64_H
#define VIDEO_GFX3D_JIT_ARM64_H
#include <stddef.h>
#include <stdint.h>
#include "gfx3d_internal.h"
#include "software/jit/gfx3d_arm64.h"
#include "software/jit/gfx3d_jit_rules.h"

/* the call's arguments, kept in the frame for the calls the span makes */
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

/* The frame, from sp up; every block 16-byte aligned. */
#define SAVES   0                 /* x19-x30 */
#define SLOT(i) (96 + 8 * (i))    /* the arguments */
#define START   (SLOT(ARG_COUNT)) /* start's attributes, 4 vectors */
#define STEP    (START + 64)      /* dx's attributes, 4 vectors */
#define DYV     (STEP + 64)       /* dy's attributes, 4 vectors, for a level of detail */
#define DITHER  (DYV + 64)        /* the dither adds, 4 rows of 4 dwords, each row twice */
#define ONE     (DITHER + 128)    /* 1.0f */
#define ZMAX    (ONE + 16)        /* the largest depth, a double, twice */
#define C_ONE   (ZMAX + 16)       /* the combiner's constants: the dword 1 in each lane */
#define C_BIAS  (C_ONE + 16)      /* 2 * (127 + 512 * 255) + 1, see a64jit_unit */
#define C_512   (C_BIAS + 16)     /* 512 */
#define C_RCP   (C_512 + 16)      /* 1 / 510.0f */
#define V_ITER  (C_RCP + 16)      /* the values a pixel's units read, each ARGB8888: the iterated colour */
#define V_COLOR (V_ITER + 4)      /* the colour unit's output, lit, for the fog unit */
#define V_DEPTH (V_COLOR + 4)     /* the depth as a source: min(depth16 >> 8, 255) in each channel */
#define V_FOG   (V_DEPTH + 4)     /* the fog, 0 to 255 */
#define V_SPEC  (V_FOG + 4)       /* a flat colour's specular adds */
#define V_FOGC  (V_SPEC + 4)      /* the fog colour */
#define V_FLAT  (V_FOGC + 4)      /* a flat colour */
#define V_STAGE (V_FLAT + 4)      /* each texture stage's output, a dword each */
#define V_TESTED (V_STAGE + 8)     /* under a colour operation, the colour the alpha test sees */
#define ATTR    (V_ITER + 48)     /* the pixel's attributes as gfx3d_attr_t, for the stage calls */
#define INPUTS  (ATTR + 64)       /* the pixel's gfx3d_inputs_t, for the stage calls */
#define FLIP    (INPUTS + 64)     /* where a stage's factors flip, see a64jit_unit */
#define TEXMEM  (FLIP + 16)       /* each stage sampled in the span: its texel memory's base, then its size */
#define PALETTE (TEXMEM + 32)     /* each stage sampled in the span: its palette */
#define TAPS    (PALETTE + 16)    /* a bilinear sample's four texels */
#define SPOT    (TAPS + 16)       /* a bilinear sample's first texel u and v, and fractions towards the next */
#define ROWS    (SPOT + 16)       /* a tiled colour buffer's row of tiles, then a tiled depth buffer's */
#define PLAN    (ROWS + 16)       /* a sample's levels, whether the second is sampled, its level of detail */
#define GROUP   (PLAN + 16)       /* four pixels' attributes, colours, destinations and alphas */
#define SOAC    (GROUP + 176)     /* the vector loop's constants: the depth mask, the rounding adds, the write mask */
#define FRAME   (SOAC + 48)

/* what the stage calls write into INPUTS, of stage i */
#define IN_ITERATED    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, iterated))
#define IN_TEXEL(i)    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, texel) + 4 * (i))
#define IN_LEVEL(i)    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, level) + 4 * (i))
#define IN_FRACTION(i) (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, fraction) + 4 * (i))

/* a value of a unit that is 0 */
#define V_NONE (-1)

/* general registers named for what they hold; w0-w15 are scratch, x18 is never touched */
#define R_MEM    19 /* video memory */
#define R_X      20
#define R_END    21
#define R_COLOR  22 /* the colour address */
#define R_DEPTH  23 /* the depth address */
#define R_DITHER 24 /* this row's dither adds */
#define R_Z      25 /* the depth to write */
#define R_KEYED  26 /* every texel of a sample keyed so far */
#define R_ENTRY  27 /* a level's entry in its stage's level table */

/* vector registers named for what they hold; v4-v7 and v22-v31 are scratch, v8-v15 are never touched */
#define V_P0    0 /* the attribute vectors z r g b, a sr sg sb, fog s0 t0 w0, s1 t1 w1 */
#define V_P1    1
#define V_P2    2
#define V_P3    3
#define V_ZERO  16
#define V_F255  17 /* 255.0f in each lane */
#define V_D255  18 /* the dword 255 in each lane */
#define V_H255  19 /* the halfword 255 in each lane */
#define V_H127  20
#define V_H8081 21
#define V_STEP0 24 /* the attribute vectors' steps, v24-v27 */
#define V_S     28 /* a stage's s and t, in the span's sampling */
#define V_T     29
#define V_TLO   30 /* -GFX3D_TEXEL_LIMIT and GFX3D_TEXEL_LIMIT as floats in each lane */
#define V_THI   31

/* the frame's block at offset off as a load or store's base and offset */
#define FRAME_AT(off) A64_SP, (uint32_t) (off)

/* gfx3d_jit_arm64_color.c: the colour stages, each as its interpreter counterpart in gfx3d_raster.c */
extern void a64jit_constants(a64_t *a);
extern void a64jit_clamp255(a64_t *a, int v);
extern void a64jit_color(a64_t *a, int p0, int p1);
extern void a64jit_specular_adds(a64_t *a, int p1);
extern void a64jit_add_specular(a64_t *a);
extern void a64jit_unpack(a64_t *a, const gfx3d_jit_layout_t *l, int dst);
extern void a64jit_pack(a64_t *a, const gfx3d_jit_layout_t *l);
extern void a64jit_blend(a64_t *a, const gfx3d_state_t *st);
extern void a64jit_dest_alpha(a64_t *a, gfx3d_dest_alpha_t mode);
extern void a64jit_add_steps(a64_t *a, int adds);
extern void a64jit_masked_store(a64_t *a, unsigned int bytes, int addr, int value, uint32_t mask);
extern int  a64jit_compare_fail(a64_t *a, gfx3d_compare_t func, size_t *fail);

/* gfx3d_jit_arm64_combine.c: the units of the combiner, as gfx3d_combine.c */
/* Where the values a unit reads beyond the pixel's lie, by the unit it is: frame offsets, V_NONE for a value that
   is 0 in it */
typedef struct a64jit_unit_values_t {
    int32_t texel;    /* a stage's texel */
    int32_t fraction; /* a stage's fraction of a level, a dword */
    int32_t level;    /* a stage's level, a dword, where its factors may flip; V_NONE in the colour and fog units */
    int32_t next;     /* the output of the stage after it */
    int32_t texture;  /* stage 0's output */
    int32_t color;    /* the lit colour unit's output */
} a64jit_unit_values_t;

extern void a64jit_unit(a64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const a64jit_unit_values_t *v);

/* gfx3d_jit_arm64_texture.c: the stages sampled in the span, as gfx3d_sample_stage samples them */
/* Where the compiler placed a stage's tables before the span: its level table, and its decode table or 0 */
typedef struct a64jit_stage_tables_t {
    uint64_t levels;
    uint64_t decode;
} a64jit_stage_tables_t;

/* The jumps a stage sampled in the span may take for a texel that draws no pixel */
#define A64JIT_SAMPLE_SKIPS 4

/* gfx3d_jit_arm64_soa.c: the vector loop, four pixels at a time, for the states gfx3d_jit_soa admits */
extern void   a64jit_soa_setup(a64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, uint32_t zmax);
extern size_t a64jit_soa(a64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, unsigned int zbytes,
                         size_t *to_scalar);

extern void   a64jit_stage_tables(a64_t *a, const gfx3d_state_t *st, a64jit_stage_tables_t tables[GFX3D_JIT_TEXTURES]);
extern void   a64jit_stage_setup(a64_t *a, const gfx3d_state_t *st);
extern size_t a64jit_sample(a64_t *a, const gfx3d_state_t *st, unsigned int i, const a64jit_stage_tables_t *tables,
                            size_t *skips);

#endif /*VIDEO_GFX3D_JIT_ARM64_H*/
