/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what a device was given since its last
 *          finish.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gfx3d_queue.h"

/* Makes room for count more items of size bytes in an array; 0 when it cannot grow. */
static int
grow(void **items, size_t *capacity, size_t used, size_t count, size_t size)
{
    size_t want = *capacity ? *capacity : 64;
    void  *grown;

    if ((used + count) <= *capacity)
        return 1;
    while (want < (used + count))
        want *= 2;
    grown = realloc(*items, want * size);
    if (!grown)
        return 0;
    *items    = grown;
    *capacity = want;
    return 1;
}

/* A draw's batch names the uniforms its operation holds: once the operations move, each names its own again. */
static void
renew_uniforms(gfx3d_queue_t *q)
{
    for (size_t i = 0; i < q->nops; i++)
        if (q->ops[i].kind == GFX3D_OP_DRAW)
            q->ops[i].batch.uniforms = q->ops[i].uniforms;
}

static gfx3d_op_t *
add(gfx3d_queue_t *q, gfx3d_op_kind_t kind, void *image, const gfx3d_rect_t *r)
{
    const gfx3d_op_t *before = q->ops;
    gfx3d_op_t       *op;

    if (!grow((void **) &q->ops, &q->ops_size, q->nops, 1, sizeof(gfx3d_op_t)))
        return NULL;
    if (q->ops != before)
        renew_uniforms(q);
    op = &q->ops[q->nops++];
    memset(op, 0, offsetof(gfx3d_op_t, uniforms));
    op->kind  = kind;
    op->image = image;
    if (r)
        op->r = *r;
    return op;
}

/* Where an upload's pixels start: a multiple of the largest pixel an image holds, 8 bytes of texel, as a copy from a
   buffer into an image must. */
#define UPLOAD_ALIGN 8

int
gfx3d_queue_upload(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, const void *pixels, size_t bytes)
{
    const size_t at = (q->npixels + UPLOAD_ALIGN - 1) & ~(size_t) (UPLOAD_ALIGN - 1);
    gfx3d_op_t  *op;

    if (!grow((void **) &q->pixels, &q->pixels_size, at, bytes, 1))
        return 0;
    op = add(q, GFX3D_OP_UPLOAD, image, r);
    if (!op)
        return 0;
    memset(q->pixels + q->npixels, 0, at - q->npixels);
    memcpy(q->pixels + at, pixels, bytes);
    op->at     = at;
    op->bytes  = bytes;
    q->npixels = at + bytes;
    return 1;
}

int
gfx3d_queue_download(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, void *pixels, size_t bytes)
{
    gfx3d_op_t *op = add(q, GFX3D_OP_DOWNLOAD, image, r);

    if (!op)
        return 0;
    op->at     = q->downloads;
    op->bytes  = bytes;
    op->pixels = pixels;
    q->downloads += bytes;
    return 1;
}

int
gfx3d_queue_clear(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, const float value[4])
{
    gfx3d_op_t *op = add(q, GFX3D_OP_CLEAR, image, r);

    if (!op)
        return 0;
    memcpy(op->value, value, sizeof(op->value));
    return 1;
}

int
gfx3d_queue_copy(gfx3d_queue_t *q, void *color, void *to, const gfx3d_rect_t *r, int x, int y)
{
    gfx3d_op_t *op = add(q, GFX3D_OP_COPY, color, r);

    if (!op)
        return 0;
    op->to = to;
    op->x  = x;
    op->y  = y;
    return 1;
}

int
gfx3d_queue_draw(gfx3d_queue_t *q, const gfx3d_batch_t *batch)
{
    const size_t floats = (size_t) batch->vertex_count * GFX3D_VERTEX_FLOATS;
    gfx3d_op_t  *op;

    if ((batch->uniform_bytes > GFX3D_MAX_UNIFORMS) || !grow((void **) &q->vertices, &q->vertices_size, q->nvertices, floats, sizeof(float)))
        return 0;
    op = add(q, GFX3D_OP_DRAW, NULL, NULL);
    if (!op)
        return 0;
    memcpy(q->vertices + q->nvertices, batch->vertices, floats * sizeof(float));
    memcpy(op->uniforms, batch->uniforms, batch->uniform_bytes);
    op->batch          = *batch;
    op->batch.uniforms = op->uniforms;
    op->batch.vertices = NULL;
    op->at             = q->nvertices / GFX3D_VERTEX_FLOATS;
    q->nvertices += floats;
    return 1;
}

int
gfx3d_queue_uses(const gfx3d_queue_t *q, const void *image)
{
    for (size_t i = 0; i < q->nops; i++) {
        const gfx3d_op_t    *op = &q->ops[i];
        const gfx3d_batch_t *b  = &op->batch;

        if ((op->image == image) || (op->to == image)
            || ((op->kind == GFX3D_OP_DRAW) && ((b->color == image) || (b->written == image) || (b->depth == image) || (b->destination == image))))
            return 1;
        for (int k = 0; (op->kind == GFX3D_OP_DRAW) && (k < GFX3D_GPU_TEXTURES); k++)
            if (b->texture[k] == image)
                return 1;
        for (int k = 0; (op->kind == GFX3D_OP_DRAW) && (k < GFX3D_MC_SOURCES); k++)
            if (b->source[k] == image)
                return 1;
    }
    return 0;
}

void
gfx3d_queue_reset(gfx3d_queue_t *q)
{
    q->nops      = 0;
    q->nvertices = 0;
    q->npixels   = 0;
    q->downloads = 0;
}

void
gfx3d_queue_free(gfx3d_queue_t *q)
{
    free(q->ops);
    free(q->vertices);
    free(q->pixels);
    memset(q, 0, sizeof(gfx3d_queue_t));
}
