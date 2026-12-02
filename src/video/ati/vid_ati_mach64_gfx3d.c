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
#include <86box/dma.h>
#include <86box/agpgart.h>

#define AGP_PAGE_SHIFT 12
#define AGP_PAGE       (1u << AGP_PAGE_SHIFT)
#define AGP_WINDOW     (1u << 28) /* bytes after AGP_BASE a texture is looked for in */

struct mach64_gfx3d_t {
    mach64_t         *mach64;
    gfx3d_memory_t    vram;
    gfx3d_renderer_t *renderer;
    uint64_t          triangles; /* drawn */

    /* The window at AGP_BASE as the GART maps it: a page is where its bytes are, from the start of the guest's memory.
       A page is set before the draws that read it. */
    gfx3d_memory_t agp;
    uint32_t      *agp_pages;

    /* Texels of AGP memory copied here, when a page of them is not plain memory. */
    gfx3d_memory_t copy;
    uint32_t       copy_used;
    uint32_t       copy_room;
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
    free(g->agp_pages);
    free(g->copy.base);
    free(g);
}

/* The page table of the AGP window, made when a texture first needs it; 0 without memory. */
static int
agp_table(mach64_gfx3d_t *g)
{
    if (g->agp_pages)
        return 1;
    g->agp_pages = (uint32_t *) calloc(AGP_WINDOW >> AGP_PAGE_SHIFT, sizeof(uint32_t));
    if (!g->agp_pages)
        return 0;
    g->agp.base       = ram;
    g->agp.size       = AGP_WINDOW;
    g->agp.pages      = g->agp_pages;
    g->agp.page_shift = AGP_PAGE_SHIFT;
    return 1;
}

/* Sets the pages of size bytes at addr of the window based at base, all plain memory; 0 when one is not. */
static int
agp_map(mach64_gfx3d_t *g, uint32_t base, uint32_t addr, uint32_t size)
{
    const uint32_t first = addr >> AGP_PAGE_SHIFT;
    const uint32_t last  = (addr + size - 1) >> AGP_PAGE_SHIFT;

    if ((addr >= AGP_WINDOW) || (size > (AGP_WINDOW - addr)) || !agp_table(g))
        return 0;
    for (uint32_t page = first; page <= last; page++) {
        const uint8_t *at = agpgart_bus_ptr((base & ~(AGP_PAGE - 1)) + (page << AGP_PAGE_SHIFT), AGP_PAGE);
        uint64_t       offset;

        if (!at || (at < ram))
            return 0;
        offset = (uint64_t) (at - ram);
        if (offset > (0xffffffffu - AGP_PAGE))
            return 0;
        if (g->agp_pages[page] != (uint32_t) offset) {
            gfx3d_synchronize(g->renderer); /* what was drawn reads the page as it was */
            g->agp_pages[page] = (uint32_t) offset;
        }
    }
    return 1;
}

/* Copies size bytes at a bus address into the copies, for a texture; where they are, or 0xffffffff without memory. */
static uint32_t
agp_copy(mach64_gfx3d_t *g, uint32_t addr, uint32_t size)
{
    const uint32_t at = g->copy_used;

    if ((size > 0x10000000) || (at > (0x10000000 - size)))
        return 0xffffffff;
    if ((at + size) > g->copy_room) {
        const uint32_t room = (at + size) * 2;
        uint8_t       *base = (uint8_t *) realloc(g->copy.base, room);

        if (!base)
            return 0xffffffff;
        g->copy.base = base;
        g->copy_room = room;
    }
    dma_bm_read(addr, g->copy.base + at, size & ~3u, 4);
    if (size & 3)
        dma_bm_read(addr + (size & ~3u), g->copy.base + at + (size & ~3u), size & 3, 1);
    g->copy_used = (at + size + 3) & ~3u;
    g->copy.size = g->copy_used;
    return at;
}

void
mach64_gfx3d_begin(mach64_gfx3d_t *g)
{
    g->copy_used = 0;
}

int
mach64_gfx3d_agp(mach64_gfx3d_t *g, uint32_t base, const uint32_t *size, gfx3d_texture_t *t)
{
    const uint32_t in_page = base & (AGP_PAGE - 1);
    uint32_t       at[GFX3D_MAX_LEVELS];
    int            plain = 1;

    for (unsigned int level = 0; level < t->levels; level++)
        if (!size[level] || !agp_map(g, base, t->level_offset[level] + in_page, size[level])) {
            plain = 0;
            break;
        }
    if (plain) {
        for (unsigned int level = 0; level < t->levels; level++)
            t->level_offset[level] += in_page;
        t->memory = &g->agp;
        return 1;
    }
    gfx3d_synchronize(g->renderer); /* the copies of drawn triangles may move */
    for (unsigned int level = 0; level < t->levels; level++) {
        at[level] = agp_copy(g, base + t->level_offset[level], size[level]);
        if (at[level] == 0xffffffff)
            return 0;
    }
    for (unsigned int level = 0; level < t->levels; level++)
        t->level_offset[level] = at[level];
    t->memory = &g->copy;
    return 1;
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

uint64_t
mach64_gfx3d_triangles(const mach64_gfx3d_t *g)
{
    return g->triangles;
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
    g->triangles++;
    *rows  = (top < bottom) ? (uint32_t) (bottom - top) : 0;
    if (covered.fragments && *rows)
        mark_rows(g->mach64, &st->color_buffer, gfx3d_bytes_per_pixel(st->color_format), st->clip_left, st->clip_right, top, bottom);
    return covered.fragments;
}
