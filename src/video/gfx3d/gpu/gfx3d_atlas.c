/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the texture atlas allocator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include "gfx3d_atlas.h"

static inline int
square(unsigned int shape)
{
    return (shape & 1) == 0;
}

int
gfx3d_block_width(const gfx3d_block_t *block)
{
    return 1 << ((block->shape + 1) / 2 - (square(block->shape) ? 0 : 1));
}

int
gfx3d_block_height(const gfx3d_block_t *block)
{
    return 1 << ((block->shape + 1) / 2);
}

/* Where a block's buddy sits: below or above a square one, beside a half-width one. */
static gfx3d_block_t
buddy(const gfx3d_block_t *block)
{
    gfx3d_block_t b = *block;

    if (square(block->shape))
        b.y ^= gfx3d_block_height(block);
    else
        b.x ^= gfx3d_block_width(block);
    return b;
}

static int
push(gfx3d_free_t *list, const gfx3d_block_t *block)
{
    gfx3d_block_t *grown;

    if (list->count == list->capacity) {
        grown = (gfx3d_block_t *) realloc(list->blocks, (size_t) (list->capacity ? (2 * list->capacity) : 8) * sizeof(gfx3d_block_t));
        if (!grown)
            return 0;
        list->blocks   = grown;
        list->capacity = list->capacity ? (2 * list->capacity) : 8;
    }
    list->blocks[list->count++] = *block;
    return 1;
}

/* Takes the block at x, y out of the list; 0 when it is not there. */
static int
take(gfx3d_free_t *list, int x, int y)
{
    for (int i = 0; i < list->count; i++)
        if ((list->blocks[i].x == x) && (list->blocks[i].y == y)) {
            list->blocks[i] = list->blocks[--list->count];
            return 1;
        }
    return 0;
}

int
gfx3d_atlas_init(gfx3d_atlas_t *atlas, unsigned int log2_size)
{
    const gfx3d_block_t whole = { 0, 0, 2 * log2_size };

    atlas->shapes = 2 * log2_size + 1;
    atlas->free   = (gfx3d_free_t *) calloc(atlas->shapes, sizeof(gfx3d_free_t));
    return atlas->free && push(&atlas->free[2 * log2_size], &whole);
}

void
gfx3d_atlas_close(gfx3d_atlas_t *atlas)
{
    if (atlas->free)
        for (unsigned int i = 0; i < atlas->shapes; i++)
            free(atlas->free[i].blocks);
    free(atlas->free);
    atlas->free   = NULL;
    atlas->shapes = 0;
}

int
gfx3d_atlas_allocate(gfx3d_atlas_t *atlas, int width, int height, gfx3d_block_t *block)
{
    gfx3d_block_t want = { 0, 0, 0 };
    unsigned int  from;

    while ((want.shape < atlas->shapes) && ((gfx3d_block_width(&want) < width) || (gfx3d_block_height(&want) < height)))
        want.shape++;
    for (from = want.shape; (from < atlas->shapes) && !atlas->free[from].count; from++)
        ;
    if (from >= atlas->shapes)
        return 0;

    *block = atlas->free[from].blocks[--atlas->free[from].count];
    /* split, keeping the first half and freeing the second */
    while (block->shape > want.shape) {
        gfx3d_block_t second;

        block->shape--;
        second = buddy(block);
        if (!push(&atlas->free[block->shape], &second))
            return 0;
    }
    return 1;
}

void
gfx3d_atlas_release(gfx3d_atlas_t *atlas, const gfx3d_block_t *block)
{
    gfx3d_block_t b = *block;

    for (; (b.shape + 1) < atlas->shapes; b.shape++) {
        const gfx3d_block_t other = buddy(&b);

        if (!take(&atlas->free[b.shape], other.x, other.y))
            break;
        if (other.x < b.x)
            b.x = other.x;
        if (other.y < b.y)
            b.y = other.y;
    }
    push(&atlas->free[b.shape], &b);
}
