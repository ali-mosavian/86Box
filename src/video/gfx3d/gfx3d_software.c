/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the software backend, which draws each
 *          triangle into video memory as it comes, or with more than one
 *          thread batches triangles and draws them on that many threads
 *          (gfx3d_batch.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include "gfx3d_internal.h"

typedef struct software_t {
    gfx3d_memory_t mem;
    gfx3d_batch_t *batch; /* NULL: one thread */
} software_t;

static void *
software_init(const gfx3d_memory_t *mem)
{
    software_t *sw = (software_t *) calloc(1, sizeof(software_t));

    if (sw)
        sw->mem = *mem;
    return sw;
}

static void
software_close(void *priv)
{
    software_t *sw = (software_t *) priv;

    gfx3d_batch_close(sw->batch);
    free(sw);
}

static int
software_draw(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
              const gfx3d_vertex_t *v2, float pixel_center)
{
    software_t *sw = (software_t *) priv;

    if (sw->batch)
        gfx3d_batch_draw(sw->batch, state, v0, v1, v2, pixel_center);
    else
        gfx3d_draw_triangle(&sw->mem, state, v0, v1, v2, pixel_center);
    return 1;
}

static void
software_synchronize(void *priv)
{
    software_t *sw = (software_t *) priv;

    if (sw->batch)
        gfx3d_batch_flush(sw->batch);
}

static int
software_synchronize_range(void *priv, uint32_t offset, uint32_t size)
{
    (void) offset;
    (void) size;
    software_synchronize(priv);
    return 0;
}

static int
software_deferred(const void *priv)
{
    const software_t *sw = (const software_t *) priv;

    return sw->batch && gfx3d_batch_pending(sw->batch);
}

static void
software_set_threads(void *priv, int threads)
{
    software_t *sw = (software_t *) priv;

    gfx3d_batch_close(sw->batch);
    sw->batch = gfx3d_batch_create(&sw->mem, threads);
}

const gfx3d_backend_ops_t gfx3d_software_ops = {
    .init              = software_init,
    .close             = software_close,
    .draw              = software_draw,
    .synchronize       = software_synchronize,
    .synchronize_range = software_synchronize_range,
    .deferred          = software_deferred,
    .set_threads       = software_set_threads
};
