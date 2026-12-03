/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the files of the x86-64 span compiler
 *          share: the calling convention, the frame of a compiled span,
 *          the registers its loop keeps, and the stages each file emits.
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
#ifndef VIDEO_GFX3D_JIT_X86_64_H
#define VIDEO_GFX3D_JIT_X86_64_H
#include <stddef.h>
#include <stdint.h>
#include "gfx3d_internal.h"
#include "software/jit/gfx3d_jit_rules.h"
#include "software/jit/gfx3d_x86_64.h"

#ifdef _WIN32
#    define WIN64_ABI 1
#else
#    define WIN64_ABI 0
#endif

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

/* The frame, from rsp up; every block 16-byte aligned. */
#define PUSHED    (WIN64_ABI ? 8 : 6)
#define OUTGOING  (WIN64_ABI ? 64 : 16) /* the stack arguments of a call, the fallback's the most, and Win64's shadow space */
#define SLOT(i)   (OUTGOING + 8 * (i))
#define START     (SLOT(ARG_COUNT)) /* start's attributes, 4 vectors */
#define STEP      (START + 64)      /* dx's attributes, 4 vectors */
#define DITHER    (STEP + 64)       /* the dither table, 4 rows of 4 dwords (gfx3d_jit_dither_entry), each row four times */
#define ONE       (DITHER + 256)    /* 1.0f */
#define ZMAX      (ONE + 16)        /* the largest depth, a double, twice */
#define C_ONE     (ZMAX + 16)       /* the combiner's constants: the dword 1 in each lane */
#define C_BIAS    (C_ONE + 16)      /* 2 * (127 + 512 * 255) + 1, see x64jit_unit */
#define C_512     (C_BIAS + 16)     /* 512 */
#define C_RCP     (C_512 + 16)      /* 1 / 510.0f */
#define C_TRUNC   (C_RCP + 16)      /* 2 * 512 * 255 + 1, see x64jit_unit */
#define V_ITER    (C_TRUNC + 16)    /* the values a pixel's units read, each ARGB8888: the iterated colour */
#define V_COLOR   (V_ITER + 4)      /* the colour unit's output, lit, for the fog unit */
#define V_DEPTH   (V_COLOR + 4)     /* the depth as a source: min(depth16 >> 8, 255) in each channel */
#define V_FOG     (V_DEPTH + 4)     /* the fog, 0 to 255 */
#define V_SPEC    (V_FOG + 4)       /* a flat colour's specular adds */
#define V_FOGC    (V_SPEC + 4)      /* the fog colour */
#define V_FLAT    (V_FOGC + 4)      /* a flat colour */
#define V_Z       (V_FLAT + 4)      /* the depth to write, across the stage calls */
#define V_STAGE   (V_Z + 4)         /* each texture stage's output, a dword each */
#define V_TESTED  (V_STAGE + 8)     /* under a colour operation, the colour the alpha test sees */
#define ATTR      (V_ITER + 48)     /* the pixel's attributes as gfx3d_attr_t, for the stage calls */
#define INPUTS    (ATTR + 64)       /* the pixel's gfx3d_inputs_t, for the stage calls */
#define FLIP      (INPUTS + 48)     /* where a stage's factors flip, see x64jit_unit */
#define TEXMEM    (FLIP + 16)       /* each stage sampled in the span: its texel memory's base, then its size */
#define PALETTE   (TEXMEM + 32)     /* each stage sampled in the span: its palette */
#define ORDER     (PALETTE + 16)    /* each stage sampled in the span: its texel order, the call's */
#define TAPS      (ORDER + 16)      /* a bilinear sample's four texels */
#define SPOT      (TAPS + 16)       /* a bilinear sample's first texel u and v, and fractions towards the next */
#define C_TEXEL   (SPOT + 16)       /* floats: the bound of a texel coordinate, its negation, 0.5 */
#define C_LERP    (C_TEXEL + 16)    /* the dword 128 in each lane, a rounded lerp's */
#define ROWS      (C_LERP + 16)     /* a tiled colour buffer's row of tiles, then a tiled depth buffer's */
#define DYV       (ROWS + 16)       /* dy's attributes, 4 vectors, for a level of detail */
#define PLAN      (DYV + 64)        /* a sample's levels, whether the second is sampled, its level of detail, then the
                                       second's weight */
#define GROUP     (PLAN + 32)       /* four pixels' attributes, depths, test masks, colours, destinations and alphas */
#define SOAC      (GROUP + 208)     /* the vector loop's constants: the depth mask, the rounding adds, the write mask */
#define XMM_SAVE  (SOAC + 48)       /* Win64: xmm6-xmm15 */
#define FRAME_RAW (XMM_SAVE + (WIN64_ABI ? 160 : 0))
/* 16-byte aligned at a call: the return address and the pushes are 8 * (PUSHED + 1) bytes */
#define FRAME (FRAME_RAW + ((16 - ((FRAME_RAW + 8 * (PUSHED + 1)) % 16)) % 16))

/* what the stage calls write into INPUTS, of stage i */
#define IN_ITERATED    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, iterated))
#define IN_TEXEL(i)    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, texel) + 4 * (i))
#define IN_LEVEL(i)    (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, level) + 4 * (i))
#define IN_FRACTION(i) (INPUTS + (int32_t) offsetof(gfx3d_inputs_t, fraction) + 4 * (i))

/* a value of a unit that is 0 */
#define V_NONE (-1)

/* registers named for what they hold */
#define X_P0    0
#define X_P1    1
#define X_P2    2
#define X_P3    3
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

static inline x64_mem_t
frame(int32_t disp)
{
    return x64_at(X64_RSP, disp);
}
/* gfx3d_jit_x86_64_color.c: the colour stages, each as its interpreter counterpart in gfx3d_raster.c */
extern void x64jit_clamp255(x64_t *a, int v, int t1, int t2);
extern void x64jit_color(x64_t *a, int p0, int p1);
extern void x64jit_specular_adds(x64_t *a, int p1);
extern void x64jit_add_specular(x64_t *a);
extern void x64jit_unpack(x64_t *a, const gfx3d_jit_layout_t *l, int dst);
extern void x64jit_pack(x64_t *a, const gfx3d_jit_layout_t *l);
extern void x64jit_blend(x64_t *a, const gfx3d_state_t *st);
extern void x64jit_dest_alpha(x64_t *a, gfx3d_dest_alpha_t mode);
extern void x64jit_add_steps(x64_t *a);
extern void x64jit_full_range(x64_t *a, gfx3d_format_t format, int green_less);
extern void x64jit_limit_red(x64_t *a, gfx3d_format_t format, uint32_t max);
extern void x64jit_masked_store(x64_t *a, unsigned int bytes, int addr, int value, uint32_t mask);

/* gfx3d_jit_x86_64_combine.c: the units of the combiner, as gfx3d_combine.c */
/* Where the values a unit reads beyond the pixel's lie, by the unit it is: frame offsets, V_NONE for a value that
   is 0 in it */
typedef struct x64jit_unit_values_t {
    int32_t texel;    /* a stage's texel */
    int32_t fraction; /* a stage's fraction of a level, a dword */
    int32_t level;    /* a stage's level, a dword, where its factors may flip; V_NONE in the colour and fog units */
    int32_t next;     /* the output of the stage after it */
    int32_t texture;  /* stage 0's output */
    int32_t color;    /* the lit colour unit's output */
} x64jit_unit_values_t;

extern void x64jit_unit(x64_t *a, const gfx3d_combiner_t *c, const gfx3d_unit_t *u, const x64jit_unit_values_t *v);

/* gfx3d_jit_x86_64.c: the span driver */
extern int x64jit_compare_fail(x64_t *a, gfx3d_compare_t func, size_t *fail);

/* gfx3d_jit_x86_64_texture.c: the stages sampled in the span, as gfx3d_sample_stage samples them */
/* Where the compiler placed a stage's tables before the span: its level table, and its decode table or 0 */
typedef struct x64jit_stage_tables_t {
    uint64_t levels;
    uint64_t decode;
} x64jit_stage_tables_t;

/* The jumps a stage sampled in the span may take for a texel that draws no pixel */
#define X64JIT_SAMPLE_SKIPS 4

extern void x64jit_stage_tables(x64_t *a, const gfx3d_state_t *st, x64jit_stage_tables_t tables[GFX3D_MAX_TEXTURES]);
extern void x64jit_stage_setup(x64_t *a, const gfx3d_state_t *st);
/* gfx3d_jit_x86_64_soa.c: the vector loop, four pixels at a time, for the states gfx3d_jit_soa admits */
extern void   x64jit_soa_setup(x64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, uint32_t zmax);
extern size_t x64jit_soa(x64_t *a, const gfx3d_state_t *st, const gfx3d_jit_layout_t *l, unsigned int zbytes,
                         uint32_t zmax, size_t *to_scalar);

extern size_t x64jit_sample(x64_t *a, const gfx3d_state_t *st, unsigned int i, const x64jit_stage_tables_t *tables,
                            size_t *skips);

#endif /*VIDEO_GFX3D_JIT_X86_64_H*/
