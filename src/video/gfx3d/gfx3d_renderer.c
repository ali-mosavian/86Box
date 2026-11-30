/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the renderer, which runs one backend out
 *          of the table of those built in: the one asked for, or the
 *          first after it in the order of GFX3D_BACKEND_AUTO that the
 *          host runs. Every draw goes to that one backend; one that
 *          refuses a draw hands over to software for good. A blit it
 *          refuses is drawn in memory, that blit alone.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "gfx3d_internal.h"

struct gfx3d_renderer_t {
    const gfx3d_backend_ops_t *ops;
    gfx3d_backend_t            backend;
    void                      *priv;
    gfx3d_memory_t             mem;
    int                        threads; /* asked for with gfx3d_renderer_set_threads */
    gfx3d_jit_mode_t           jit;     /* asked for with gfx3d_renderer_set_jit */
};

static const struct {
    const char                *name;
    const gfx3d_backend_ops_t *ops; /* NULL: not built */
} backends[GFX3D_BACKEND_COUNT] = {
    [GFX3D_BACKEND_SOFTWARE] = { "software", &gfx3d_software_ops },
    [GFX3D_BACKEND_OPENGL]   = { "opengl",   GFX3D_OPENGL_OPS    },
    [GFX3D_BACKEND_VULKAN]   = { "vulkan",   GFX3D_VULKAN_OPS    },
    [GFX3D_BACKEND_METAL]    = { "metal",    GFX3D_METAL_OPS     }
};

/* The order backends are tried in, each when the one before cannot start. */
static const gfx3d_backend_t order[] = {
#ifdef __APPLE__
    GFX3D_BACKEND_METAL,
#else
    GFX3D_BACKEND_VULKAN,
#endif
    GFX3D_BACKEND_OPENGL,
    GFX3D_BACKEND_SOFTWARE
};

/* Opens a backend on the renderer; 0 when it is not built or the host cannot run it. */
static int
open_backend(gfx3d_renderer_t *renderer, const gfx3d_memory_t *mem, gfx3d_backend_t backend)
{
    if (!backends[backend].ops)
        return 0;
    renderer->priv = backends[backend].ops->init(mem);
    if (!renderer->priv)
        return 0;
    renderer->backend = backend;
    renderer->ops     = backends[backend].ops;
    pclog("gfx3d: drawing with %s\n", backends[backend].name);
    return 1;
}

gfx3d_renderer_t *
gfx3d_renderer_create(const gfx3d_memory_t *mem, gfx3d_backend_t backend)
{
    gfx3d_renderer_t *renderer = (gfx3d_renderer_t *) calloc(1, sizeof(gfx3d_renderer_t));
    size_t            first    = 0;

    if (!renderer)
        return NULL;
    renderer->mem = *mem;
    if ((backend < GFX3D_BACKEND_COUNT) && open_backend(renderer, mem, backend))
        return renderer;
    /* the asked for one's successors in the order, or all of it */
    for (size_t i = 0; i < (sizeof(order) / sizeof(order[0])); i++)
        if (order[i] == backend)
            first = i + 1;
    for (size_t i = first; i < (sizeof(order) / sizeof(order[0])); i++)
        if (open_backend(renderer, mem, order[i]))
            return renderer;
    free(renderer);
    return NULL;
}

void
gfx3d_renderer_close(gfx3d_renderer_t *renderer)
{
    if (!renderer)
        return;
    renderer->ops->close(renderer->priv);
    free(renderer);
}

gfx3d_backend_t
gfx3d_renderer_backend(const gfx3d_renderer_t *renderer)
{
    return renderer->backend;
}

void
gfx3d_renderer_set_threads(gfx3d_renderer_t *renderer, int threads)
{
    renderer->threads = threads;
    if (renderer->ops->set_threads)
        renderer->ops->set_threads(renderer->priv, threads);
}

void
gfx3d_renderer_set_jit(gfx3d_renderer_t *renderer, gfx3d_jit_mode_t mode)
{
    renderer->jit = mode;
    if (renderer->ops->set_jit)
        renderer->ops->set_jit(renderer->priv, mode);
}

/* Hands the renderer over to software for good, for a primitive its backend cannot draw; 0 when software cannot
   start. What the backend drew goes to video memory, where software goes on. */
static int
to_software(gfx3d_renderer_t *renderer, const char *primitive)
{
    void *software = gfx3d_software_ops.init(&renderer->mem);

    if (!software)
        return 0;
    pclog("gfx3d: %s cannot draw a %s, software from here on\n", backends[renderer->backend].name, primitive);
    renderer->ops->synchronize(renderer->priv);
    renderer->ops->close(renderer->priv);
    renderer->priv    = software;
    renderer->ops     = &gfx3d_software_ops;
    renderer->backend = GFX3D_BACKEND_SOFTWARE;
    renderer->ops->set_threads(renderer->priv, renderer->threads);
    renderer->ops->set_jit(renderer->priv, renderer->jit);
    return 1;
}

void
gfx3d_draw(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
           const gfx3d_vertex_t *v2, float pixel_center)
{
    if (!renderer->ops->draw(renderer->priv, state, v0, v1, v2, pixel_center) && to_software(renderer, "triangle"))
        renderer->ops->draw(renderer->priv, state, v0, v1, v2, pixel_center);
}

void
gfx3d_line(gfx3d_renderer_t *renderer, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
           int last_pixel, float pixel_center)
{
    if ((!renderer->ops->draw_line || !renderer->ops->draw_line(renderer->priv, state, v0, v1, last_pixel, pixel_center))
        && to_software(renderer, "line"))
        renderer->ops->draw_line(renderer->priv, state, v0, v1, last_pixel, pixel_center);
}

void
gfx3d_synchronize(gfx3d_renderer_t *renderer)
{
    renderer->ops->synchronize(renderer->priv);
}

int
gfx3d_synchronize_range(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->synchronize_range)
        return renderer->ops->synchronize_range(renderer->priv, offset, size);
    gfx3d_synchronize(renderer);
    return gfx3d_deferred(renderer);
}

void
gfx3d_synchronize_begin(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->synchronize_begin)
        renderer->ops->synchronize_begin(renderer->priv, offset, size);
}

void
gfx3d_cpu_written(gfx3d_renderer_t *renderer, uint32_t offset, uint32_t size)
{
    if (renderer->ops->cpu_written)
        renderer->ops->cpu_written(renderer->priv, offset, size);
}

int
gfx3d_fill(gfx3d_renderer_t *renderer, const gfx3d_fill_t *fill)
{
    if (fill->buffer.memory)
        return 0; /* not video memory */
    return renderer->ops->fill ? renderer->ops->fill(renderer->priv, fill) : 0;
}

int
gfx3d_blit(gfx3d_renderer_t *renderer, const gfx3d_blit_t *op)
{
    gfx3d_extent_t dst;
    gfx3d_extent_t src;
    int            taken;

    if (!op->rect_count)
        return GFX3D_BLIT_LANDED;
    taken = renderer->ops->blit ? renderer->ops->blit(renderer->priv, op) : 0;
    if (taken)
        return taken;
    /* in memory, after what was drawn over the bytes it reads and writes, and before the backend's copies of those
       are used again */
    gfx3d_blit_footprint(op, renderer->mem.size, &dst, &src);
    if (src.size)
        gfx3d_synchronize_range(renderer, src.offset, src.size);
    if (dst.size)
        gfx3d_synchronize_range(renderer, dst.offset, dst.size);
    gfx3d_blit_memory(&renderer->mem, op);
    if (dst.size)
        gfx3d_cpu_written(renderer, dst.offset, dst.size);
    return GFX3D_BLIT_LANDED;
}

int
gfx3d_deferred(const gfx3d_renderer_t *renderer)
{
    return renderer->ops->deferred ? renderer->ops->deferred(renderer->priv) : 0;
}

gfx3d_transfers_t
gfx3d_transfers(const gfx3d_renderer_t *renderer)
{
    gfx3d_transfers_t transfers;

    memset(&transfers, 0, sizeof(transfers));
    if (renderer->ops->transfers)
        renderer->ops->transfers(renderer->priv, &transfers);
    return transfers;
}

gfx3d_backend_t
gfx3d_backend_named(const char *setting)
{
    for (int i = 0; i < GFX3D_BACKEND_COUNT; i++)
        if (setting && !strcmp(setting, backends[i].name))
            return (gfx3d_backend_t) i;
    return GFX3D_BACKEND_AUTO;
}

const char *
gfx3d_backend_name(gfx3d_backend_t backend)
{
    return (backend < GFX3D_BACKEND_COUNT) ? backends[backend].name : "auto";
}
