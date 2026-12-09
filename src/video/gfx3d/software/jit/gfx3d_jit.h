/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: spans compiled for a draw state.
 *
 *          A compiled span shades one row exactly as gfx3d_shade_span
 *          does for the state it was compiled for, so it replaces the
 *          interpreter for that row. A compiler writes the code; each
 *          host that has one supplies gfx3d_jit_host_compile.
 *
 *          Based on the ATI Rage 128's span JIT
 *          (src/video/vid_ati_rage128_jit.c),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_JIT_H
#define VIDEO_GFX3D_JIT_H
#include <stddef.h>
#include <stdint.h>
#include "gfx3d_internal.h"

/* The span for the state, written into the code space when it is generated code, or NULL when the state is not
   compiled; *used is the bytes of the code space it took. */
typedef gfx3d_span_fn (*gfx3d_jit_compile_t)(uint8_t *code, size_t cap, size_t *used, const gfx3d_state_t *st);

/* The host's compiler, or NULL where there is none. */
extern const gfx3d_jit_compile_t gfx3d_jit_host_compile;

typedef struct gfx3d_jit_t gfx3d_jit_t;

/* The spans a cache keeps compiled at once. */
#define GFX3D_JIT_BLOCKS 512

/* A cache of compiled spans; NULL without a compiler or executable memory. */
extern gfx3d_jit_t *gfx3d_jit_create(gfx3d_jit_compile_t compile);
extern void         gfx3d_jit_close(gfx3d_jit_t *jit);

/* Runs every span its caller still holds, as a batch the workers have not drawn yet holds them. */
typedef void (*gfx3d_jit_run_held_t)(void *priv);

/* A caller that runs spans after later lookups gives the cache run_held: the cache calls it before it compiles over a
   block whose span it handed out since it last called it, so that no span runs code compiled for another state. */
extern void gfx3d_jit_set_holder(gfx3d_jit_t *jit, gfx3d_jit_run_held_t run_held, void *priv);

/* The span compiled for the state, or NULL to use the interpreter. Call it from one thread only: the one that
   draws, or the one that fills a batch. */
extern gfx3d_span_fn gfx3d_jit_span(gfx3d_jit_t *jit, const gfx3d_state_t *st);

/* The mode asked for, or the one the GFX3D_JIT environment variable names: 0, 1 or verify. */
extern gfx3d_jit_mode_t gfx3d_jit_mode(gfx3d_jit_mode_t asked);

#endif /*VIDEO_GFX3D_JIT_H*/
