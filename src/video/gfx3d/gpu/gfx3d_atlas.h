/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: places rectangles in a square texture, so
 *          that draws with different textures can share one.
 *
 *          A buddy allocator over a square of 2^log2_size texels. Blocks
 *          are squares 2^k wide and high, or 2^(k-1) wide and 2^k high: a
 *          square splits into two of the second kind side by side, and
 *          those into two squares one above the other. A square texture
 *          with its levels stacked below it is under twice as high as
 *          wide, so it fills most of its block.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_ATLAS_H
#define VIDEO_GFX3D_ATLAS_H

#include <stdint.h>

typedef struct gfx3d_block_t {
    int          x, y;
    unsigned int shape; /* 2k: square of 2^k; 2k - 1: 2^(k-1) wide, 2^k high */
} gfx3d_block_t;

/* The free blocks of one shape. */
typedef struct gfx3d_free_t {
    gfx3d_block_t *blocks;
    int            count, capacity;
} gfx3d_free_t;

typedef struct gfx3d_atlas_t {
    unsigned int  shapes; /* 2 * log2_size + 1 */
    gfx3d_free_t *free;   /* by shape */
} gfx3d_atlas_t;

extern int gfx3d_block_width(const gfx3d_block_t *block);
extern int gfx3d_block_height(const gfx3d_block_t *block);

/* 0 when out of memory. */
extern int  gfx3d_atlas_init(gfx3d_atlas_t *atlas, unsigned int log2_size);
extern void gfx3d_atlas_close(gfx3d_atlas_t *atlas);

/* A free block of at least width x height texels; 0 when none is left. */
extern int  gfx3d_atlas_allocate(gfx3d_atlas_t *atlas, int width, int height, gfx3d_block_t *block);
extern void gfx3d_atlas_release(gfx3d_atlas_t *atlas, const gfx3d_block_t *block);

#endif /*VIDEO_GFX3D_ATLAS_H*/
