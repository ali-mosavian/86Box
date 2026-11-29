/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the software backend, which draws each
 *          triangle into video memory as it comes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include "gfx3d_internal.h"

static void *
software_init(const gfx3d_memory_t *mem)
{
    gfx3d_memory_t *priv = (gfx3d_memory_t *) malloc(sizeof(gfx3d_memory_t));

    if (priv)
        *priv = *mem;
    return priv;
}

static void
software_close(void *priv)
{
    free(priv);
}

static int
software_draw(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
              const gfx3d_vertex_t *v2, float pixel_center)
{
    gfx3d_draw_triangle((const gfx3d_memory_t *) priv, state, v0, v1, v2, pixel_center);
    return 1;
}

static void
software_synchronize(void *priv)
{
    (void) priv;
}

const gfx3d_backend_ops_t gfx3d_software_ops = {
    .init        = software_init,
    .close       = software_close,
    .draw        = software_draw,
    .synchronize = software_synchronize
};
