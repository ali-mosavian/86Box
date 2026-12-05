/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what a device was given since its last
 *          finish, in order, with copies of the pixels, vertices and
 *          uniforms the caller may reuse at once.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_QUEUE_H
#define VIDEO_GFX3D_QUEUE_H

#include <stddef.h>
#include <stdint.h>
#include "gfx3d_device.h"

typedef enum gfx3d_op_kind_t {
    GFX3D_OP_UPLOAD,
    GFX3D_OP_DOWNLOAD,
    GFX3D_OP_CLEAR,
    GFX3D_OP_COPY,
    GFX3D_OP_DRAW
} gfx3d_op_kind_t;

typedef struct gfx3d_op_t {
    gfx3d_op_kind_t kind;
    void           *image; /* the upload's, download's or clear's; the colour image a copy reads */
    void           *to;    /* the image a copy writes */
    gfx3d_rect_t    r;
    int             x, y;   /* copy: where the corner of r goes in the image written */
    size_t          at;     /* upload: bytes into the queue's pixels; download: into the read-back; draw: first vertex */
    size_t          bytes;  /* upload, download */
    void           *pixels; /* download: where they go */
    float           value[4];
    gfx3d_batch_t   batch; /* draw: the uniforms below, the vertices from at */
    uint8_t         uniforms[GFX3D_MAX_UNIFORMS];
} gfx3d_op_t;

typedef struct gfx3d_queue_t {
    gfx3d_op_t *ops;
    size_t      nops, ops_size;
    float      *vertices;
    size_t      nvertices, vertices_size; /* floats */
    uint8_t    *pixels;
    size_t      npixels, pixels_size; /* bytes of the uploads */
    size_t      downloads;            /* bytes the downloads take */
} gfx3d_queue_t;

/* Each returns 0 when out of memory, the operation left out. */
extern int gfx3d_queue_upload(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, const void *pixels, size_t bytes);
extern int gfx3d_queue_download(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, void *pixels, size_t bytes);
extern int gfx3d_queue_clear(gfx3d_queue_t *q, void *image, const gfx3d_rect_t *r, const float value[4]);
extern int gfx3d_queue_copy(gfx3d_queue_t *q, void *color, void *to, const gfx3d_rect_t *r, int x, int y);
extern int gfx3d_queue_draw(gfx3d_queue_t *q, const gfx3d_batch_t *batch);

/* Whether a queued operation names the image. */
extern int gfx3d_queue_uses(const gfx3d_queue_t *q, const void *image);

/* Empties the queue for the next finish. */
extern void gfx3d_queue_reset(gfx3d_queue_t *q);
extern void gfx3d_queue_free(gfx3d_queue_t *q);

#endif /*VIDEO_GFX3D_QUEUE_H*/
