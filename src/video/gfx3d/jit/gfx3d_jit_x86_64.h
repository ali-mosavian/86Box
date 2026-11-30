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
 *          (src/video/rage128/vid_ati_rage128_codegen_x86_64.h),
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
#include <stdint.h>
#include "gfx3d_internal.h"
#include "jit/gfx3d_x86_64.h"

#ifdef _WIN32
#    define WIN64_ABI 1
#else
#    define WIN64_ABI 0
#endif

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

static inline x64_mem_t
frame(int32_t disp)
{
    return x64_at(X64_RSP, disp);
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

/* gfx3d_jit_x86_64_color.c: the colour stages, each as its interpreter counterpart in gfx3d_raster.c */
extern int      x64jit_layout_of(gfx3d_format_t format, layout_t *l);
extern void     x64jit_clamp255(x64_t *a, int v, int t1, int t2);
extern void     x64jit_color(x64_t *a, int p0, int p1);
extern void     x64jit_specular(x64_t *a, int p1);
extern void     x64jit_unpack(x64_t *a, const layout_t *l, int dst);
extern void     x64jit_pack(x64_t *a, const layout_t *l);
extern void     x64jit_blend(x64_t *a, gfx3d_blend_t fsrc, gfx3d_blend_t fdst);
extern void     x64jit_dest_alpha(x64_t *a, gfx3d_dest_alpha_t mode);
extern uint32_t x64jit_step_adds(gfx3d_format_t format, uint32_t d);
extern void     x64jit_add_steps(x64_t *a);
extern void     x64jit_masked_store(x64_t *a, unsigned int bytes, int addr, int value, uint32_t mask);

#endif /*VIDEO_GFX3D_JIT_X86_64_H*/
