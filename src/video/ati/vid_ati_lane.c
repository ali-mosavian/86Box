/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64 and Rage 128: the lane each chip's engines draw
 *          through gfx3d with, a renderer over video memory and the guard
 *          of the accesses to what it holds.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>
#include "vid_ati.h"

gfx3d_jit_mode_t
ati_lane_jit_mode(const char *env, int recompiler)
{
    const char *val = getenv(env);

    if (val && val[0]) {
        if (!strcmp(val, "verify"))
            return GFX3D_JIT_VERIFY;
        return atoi(val) ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
    }
    return recompiler ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
}

gfx3d_backend_t
ati_lane_backend(const char *env)
{
    return gfx3d_backend_named(getenv(env)); /* auto for none or one it does not know */
}

/* Both chips draw on two threads, the engine's and the CPU's when a guest
   writes the engine's registers: the guard's lock takes them through the
   renderer one at a time, on every backend. A software batch flushed from
   both at once waited forever for its workers. */
int
ati_lane_open(ati_lane_t *lane, uint8_t *vram, uint32_t size, gfx3d_backend_t backend, int threads,
              gfx3d_jit_mode_t jit, gfx3d_drawn_t drawn, void *priv)
{
    lane->vram.base = vram;
    lane->vram.size = size;
    lane->renderer  = gfx3d_renderer_create(&lane->vram, backend);
    if (!lane->renderer)
        return 0;
    gfx3d_renderer_set_threads(lane->renderer, threads);
    gfx3d_renderer_set_jit(lane->renderer, jit);
    lane->guard = gfx3d_guard_create(lane->renderer, GFX3D_GUARD_OTHER_THREAD, drawn, NULL, priv);
    return lane->guard != NULL;
}

void
ati_lane_close(ati_lane_t *lane)
{
    gfx3d_guard_close(lane->guard);
    gfx3d_renderer_close(lane->renderer);
    lane->guard    = NULL;
    lane->renderer = NULL;
}

/* Tells the guard of an access to size bytes at addr; one that wraps at
   the end of video memory reaches all of it. */
static void
guard(ati_lane_t *lane, uint32_t addr, uint32_t size, void (*tell)(gfx3d_guard_t *, uint32_t, uint32_t))
{
    if (((uint64_t) addr + size) > lane->vram.size)
        tell(lane->guard, 0, lane->vram.size);
    else
        tell(lane->guard, addr, size);
}

void
ati_lane_access(ati_lane_t *lane, uint32_t addr, uint32_t size)
{
    guard(lane, addr, size, gfx3d_guard_cpu_access);
}

void
ati_lane_read(ati_lane_t *lane, uint32_t addr, uint32_t size)
{
    guard(lane, addr, size, gfx3d_guard_cpu_read);
}

void
ati_lane_written(ati_lane_t *lane, uint32_t addr, uint32_t size)
{
    guard(lane, addr, size, gfx3d_guard_cpu_written);
}
