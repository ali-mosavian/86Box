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
 *          With more than one thread, or on a host GPU, triangles wait
 *          outside video memory, and a guard puts those over the bytes
 *          anything else is about to read or write there first
 *          (mach64_vram_access). The draws run on the FIFO thread or on
 *          the CPU's, the accesses on the CPU's.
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
    gfx3d_memory_t    vram;
    gfx3d_renderer_t *renderer;
    gfx3d_guard_t    *guard;     /* the accesses to video memory triangles may be held over */
    int               batches;   /* triangles wait to be drawn by threads, and read their textures then */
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

/* The backend the triangle pipeline draws on: software, or the one MACH64_GFX3D names, a developer's switch. */
static const char *
backend_named(void)
{
    const char *env = getenv("MACH64_GFX3D");

    return (!env || !env[0] || !strcmp(env, "1")) ? "software" : env;
}

gfx3d_jit_mode_t
mach64_gfx3d_jit_mode(const mach64_t *mach64)
{
    const char *env = getenv("MACH64_JIT");

    if (env && env[0]) {
        if (!strcmp(env, "verify"))
            return GFX3D_JIT_VERIFY;
        return atoi(env) ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
    }
    return mach64->recompiler ? GFX3D_JIT_ON : GFX3D_JIT_OFF;
}

/* The guard tells colour bytes drawn, now in video memory: their pages changed for the display. */
static void
mark_drawn(void *priv, uint32_t offset, uint32_t size)
{
    const mach64_t *mach64 = (const mach64_t *) priv;
    const uint64_t  end    = (uint64_t) offset + size;
    const uint32_t  last   = ((end > mach64->vram_mask) ? mach64->vram_mask : (uint32_t) (end - 1)) >> 12;

    for (uint32_t page = offset >> 12; page <= last; page++)
        mach64->svga.changedvram[page] = mach64->svga.monitor->mon_changeframecount;
}

mach64_gfx3d_t *
mach64_gfx3d_init(mach64_t *mach64)
{
    const gfx3d_jit_mode_t jit = mach64_gfx3d_jit_mode(mach64);
    mach64_gfx3d_t        *g;
    g = (mach64_gfx3d_t *) calloc(1, sizeof(mach64_gfx3d_t));
    if (!g)
        fatal("Mach64: out of memory for the 3D engine\n");
    g->vram.base = mach64->svga.vram;
    g->vram.size = mach64->vram_mask + 1;
    g->renderer  = gfx3d_renderer_create(&g->vram, gfx3d_backend_named(backend_named()));
    if (g->renderer)
        g->guard = gfx3d_guard_create(g->renderer, GFX3D_GUARD_OTHER_THREAD, mark_drawn, NULL, mach64);
    if (!g->guard)
        fatal("Mach64: out of memory for the 3D engine\n");
    /* GFX3D_JIT_VERIFY draws on one thread, as it is drawn */
    g->batches = (gfx3d_renderer_backend(g->renderer) == GFX3D_BACKEND_SOFTWARE) && (mach64->render_threads > 1) && (jit != GFX3D_JIT_VERIFY);
    gfx3d_renderer_set_threads(g->renderer, mach64->render_threads);
    gfx3d_renderer_set_jit(g->renderer, jit);
    gfx3d_renderer_set_coverage(g->renderer, 1);
    return g;
}

void
mach64_gfx3d_close(mach64_gfx3d_t *g)
{
    if (!g)
        return;
    mach64_gfx3d_synchronize(g);
    gfx3d_guard_close(g->guard);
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
            mach64_gfx3d_synchronize(g); /* what was drawn reads the page as it was */
            g->agp_pages[page] = (uint32_t) offset;
        }
    }
    return 1;
}

/* Copies size bytes at a bus address into the copies, for a texture; where they are. */
static uint32_t
agp_copy(mach64_gfx3d_t *g, uint32_t addr, uint32_t size)
{
    const uint32_t at = g->copy_used;

    if ((at + size) > g->copy_room) {
        const uint32_t room = (at + size) * 2;
        uint8_t       *base = (uint8_t *) realloc(g->copy.base, room);

        if (!base)
            fatal("Mach64: out of memory for the 3D engine\n");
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

void
mach64_gfx3d_agp(mach64_gfx3d_t *g, uint32_t base, const uint32_t *size, gfx3d_texture_t *t)
{
    const uint32_t in_page = base & (AGP_PAGE - 1);
    int            plain   = 1;

    for (unsigned int level = 0; level < t->levels; level++)
        if (!size[level] || !agp_map(g, base, t->level_offset[level] + in_page, size[level])) {
            plain = 0;
            break;
        }
    if (plain) {
        for (unsigned int level = 0; level < t->levels; level++)
            t->level_offset[level] += in_page;
        t->memory = &g->agp;
        return;
    }
    mach64_gfx3d_synchronize(g); /* the copies of drawn triangles may move */
    for (unsigned int level = 0; level < t->levels; level++)
        t->level_offset[level] = agp_copy(g, base + t->level_offset[level], size[level]);
    t->memory = &g->copy;
}

void
mach64_gfx3d_synchronize(mach64_gfx3d_t *g)
{
    gfx3d_guard_synchronize(g->guard);
}

void
mach64_gfx3d_idle(mach64_gfx3d_t *g)
{
    if (g->batches)
        mach64_gfx3d_synchronize(g);
}

/* Wraps at the end of video memory: all of it. */
static int
wraps(const mach64_gfx3d_t *g, uint32_t addr, uint32_t size)
{
    return ((uint64_t) addr + size) > g->vram.size;
}

void
mach64_gfx3d_access(mach64_gfx3d_t *g, uint32_t addr, uint32_t size)
{
    if (wraps(g, addr, size))
        gfx3d_guard_cpu_access(g->guard, 0, g->vram.size);
    else
        gfx3d_guard_cpu_access(g->guard, addr, size);
}

void
mach64_gfx3d_written(mach64_gfx3d_t *g, uint32_t addr, uint32_t size)
{
    if (wraps(g, addr, size))
        gfx3d_guard_cpu_written(g->guard, 0, g->vram.size);
    else
        gfx3d_guard_cpu_written(g->guard, addr, size);
}

int
mach64_gfx3d_holds(const mach64_gfx3d_t *g)
{
    return gfx3d_guard_holds(g->guard);
}

uint64_t
mach64_gfx3d_triangles(const mach64_gfx3d_t *g)
{
    return g->triangles;
}

void
mach64_gfx3d_blit(mach64_gfx3d_t *g, const gfx3d_blit_t *op)
{
    gfx3d_guard_take(g->guard);
    gfx3d_blit(g->renderer, op);
    gfx3d_guard_blitted(g->guard, op, NULL);
    gfx3d_guard_give(g->guard);
}

void
mach64_gfx3d_blit_line(mach64_gfx3d_t *g, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk)
{
    gfx3d_guard_take(g->guard);
    gfx3d_blit_line(g->renderer, op, walk, NULL);
    gfx3d_guard_blitted(g->guard, op, walk);
    gfx3d_guard_give(g->guard);
}

void
mach64_gfx3d_compose_cursor(mach64_gfx3d_t *g, const gfx3d_cursor_t *cursor, int y, uint32_t *line, int left, int right)
{
    gfx3d_compose_cursor(&g->vram, cursor, y, line, left, right);
}

void
mach64_gfx3d_compose_overlay(mach64_gfx3d_t *g, const gfx3d_overlay_t *overlay, int y, uint32_t *line, int left, int right)
{
    gfx3d_compose_overlay(&g->vram, overlay, y, line, left, right);
}

void
mach64_gfx3d_spans(mach64_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_fixed_span_t *spans, unsigned int count,
                   gfx3d_dither_carry_t *carry)
{
    gfx3d_guard_take(g->guard);
    gfx3d_draw_spans(g->renderer, st, spans, count, carry);
    gfx3d_guard_drew_spans(g->guard, st, spans, count);
    gfx3d_guard_give(g->guard);
}

uint32_t
mach64_gfx3d_triangle(mach64_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3], uint32_t *rows)
{
    gfx3d_coverage_t covered;
    float            y0 = v[0].y;
    float            y1 = v[0].y;
    int              top;
    int              bottom;

    gfx3d_guard_take(g->guard);
    covered = gfx3d_draw(g->renderer, st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_guard_drew_triangle(g->guard, st, &v[0], &v[1], &v[2]);
    gfx3d_guard_give(g->guard);
    for (int i = 1; i < 3; i++) {
        y0 = (v[i].y < y0) ? v[i].y : y0;
        y1 = (v[i].y > y1) ? v[i].y : y1;
    }
    top    = (y0 < (float) st->clip_top) ? st->clip_top : (int) y0;
    bottom = (y1 > (float) st->clip_bottom) ? st->clip_bottom : ((int) y1 + 1);
    g->triangles++;
    *rows  = (top < bottom) ? (uint32_t) (bottom - top) : 0;
    return covered.fragments;
}
