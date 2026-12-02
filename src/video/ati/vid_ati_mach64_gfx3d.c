/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Mach64: the triangle pipeline (gfx3d) the 3D engine draws
 *          its triangles with. The engine translates its registers into a
 *          state and three vertices; this draws them into video memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "vid_ati_mach64.h"

struct mach64_gfx3d_t {
    mach64_t         *mach64;
    gfx3d_memory_t    vram;
    gfx3d_renderer_t *renderer;
};

/* Whether the triangle pipeline draws: MACH64_GFX3D, a developer's switch, off unless it is set and not 0. */
static int
switched_on(void)
{
    const char *env = getenv("MACH64_GFX3D");

    return env && env[0] && strcmp(env, "0");
}

mach64_gfx3d_t *
mach64_gfx3d_init(mach64_t *mach64)
{
    mach64_gfx3d_t *g;

    if (!switched_on())
        return NULL;
    g = (mach64_gfx3d_t *) calloc(1, sizeof(mach64_gfx3d_t));
    if (!g)
        fatal("Mach64: out of memory for the 3D engine\n");
    g->mach64    = mach64;
    g->vram.base = mach64->svga.vram;
    g->vram.size = mach64->vram_mask + 1;
    g->renderer  = gfx3d_renderer_create(&g->vram, GFX3D_BACKEND_SOFTWARE);
    if (!g->renderer)
        fatal("Mach64: out of memory for the 3D engine\n");
    gfx3d_renderer_set_threads(g->renderer, 1);
    gfx3d_renderer_set_coverage(g->renderer, 1);
    return g;
}

void
mach64_gfx3d_close(mach64_gfx3d_t *g)
{
    if (!g)
        return;
    gfx3d_synchronize(g->renderer);
    gfx3d_renderer_close(g->renderer);
    free(g);
}

/* Marks the pages of a buffer's rows for the display. */
static void
mark_rows(mach64_t *mach64, const gfx3d_buffer_t *b, unsigned int bytes, int left, int right, int top, int bottom)
{
    for (int y = top; y < bottom; y++) {
        const uint32_t from = b->offset + (uint32_t) y * b->pitch + (uint32_t) left * bytes;
        const uint32_t to   = b->offset + (uint32_t) y * b->pitch + (uint32_t) right * bytes - 1;

        for (uint32_t page = from >> 12; page <= (to >> 12); page++)
            mach64->svga.changedvram[(page << 12 & mach64->vram_mask) >> 12] = mach64->svga.monitor->mon_changeframecount;
    }
}

uint32_t
mach64_gfx3d_triangle(mach64_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3], uint32_t *rows)
{
    const gfx3d_coverage_t covered = gfx3d_draw(g->renderer, st, &v[0], &v[1], &v[2], 0.5f);
    float                  y0      = v[0].y;
    float                  y1      = v[0].y;
    int                    top;
    int                    bottom;

    for (int i = 1; i < 3; i++) {
        y0 = (v[i].y < y0) ? v[i].y : y0;
        y1 = (v[i].y > y1) ? v[i].y : y1;
    }
    top    = (y0 < (float) st->clip_top) ? st->clip_top : (int) y0;
    bottom = (y1 > (float) st->clip_bottom) ? st->clip_bottom : ((int) y1 + 1);
    *rows  = (top < bottom) ? (uint32_t) (bottom - top) : 0;
    if (covered.fragments && *rows)
        mark_rows(g->mach64, &st->color_buffer, gfx3d_bytes_per_pixel(st->color_format), st->clip_left, st->clip_right, top, bottom);
    return covered.fragments;
}
