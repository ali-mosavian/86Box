/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the triangle pipeline: two block swizzles of depth
 *          words as data, a 32-bit and a 16-bit one, and the formulas
 *          they are made from, written out bit by bit, so that a test
 *          finds a pixel's bytes without gfx3d_address. The formulas are
 *          the ones Mesa's radeon_fbo.c (get_depth_z32, get_depth_z16)
 *          addresses a tiled depth buffer with.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef GFX3D_SWIZZLE_BLOCKS_H
#define GFX3D_SWIZZLE_BLOCKS_H

#include <stdint.h>
#include <86box/gfx3d.h>

/* 32-bit words in blocks of 16 x 16, 64 bytes a block's row: bits [4:2] x[2:0], [6:5] y[1:0], 7 x4 ^ y2, [9:8] the
   block's [1:0], 10 y3, 11 x3 ^ y4, and from 12 on the block >> 2. */
static const gfx3d_swizzle_t depth32_blocks = {
    .log2_block_width  = 4,
    .log2_block_height = 4,
    .low_bits          = 12,
    .block_bits        = 2,
    .bit[2]            = { .x = 0x01 },
    .bit[3]            = { .x = 0x02 },
    .bit[4]            = { .x = 0x04 },
    .bit[5]            = { .y = 0x01 },
    .bit[6]            = { .y = 0x02 },
    .bit[7]            = { .x = 0x10, .y = 0x04 },
    .bit[8]            = { .block = 1 },
    .bit[9]            = { .block = 2 },
    .bit[10]           = { .y = 0x08 },
    .bit[11]           = { .x = 0x08, .y = 0x10 },
};

/* 16-bit words in blocks of 32 x 16, 64 bytes a block's row: bits [3:1] x[2:0], [6:4] y[2:0], 7 x3, [9:8] the
   block's [1:0], 10 y3, 11 x4 ^ y4, and from 12 on the block >> 2. */
static const gfx3d_swizzle_t depth16_blocks = {
    .log2_block_width  = 5,
    .log2_block_height = 4,
    .low_bits          = 12,
    .block_bits        = 2,
    .bit[1]            = { .x = 0x01 },
    .bit[2]            = { .x = 0x02 },
    .bit[3]            = { .x = 0x04 },
    .bit[4]            = { .y = 0x01 },
    .bit[5]            = { .y = 0x02 },
    .bit[6]            = { .y = 0x04 },
    .bit[7]            = { .x = 0x08 },
    .bit[8]            = { .block = 1 },
    .bit[9]            = { .block = 2 },
    .bit[10]           = { .y = 0x08 },
    .bit[11]           = { .x = 0x10, .y = 0x10 },
};

static inline uint32_t
swizzle_bit(uint32_t v, unsigned int i)
{
    return (v >> i) & 1;
}

/* Where depth32_blocks puts pixel (x, y) of a buffer pitch bytes a row, from its start. */
static inline uint32_t
depth32_reference(uint32_t pitch, uint32_t x, uint32_t y)
{
    const uint32_t ba = (y >> 4) * (pitch >> 6) + (x >> 4);

    return ((x & 7) << 2) | ((y & 3) << 5) | ((swizzle_bit(x, 4) ^ swizzle_bit(y, 2)) << 7) | ((ba & 3) << 8)
        | (swizzle_bit(y, 3) << 10) | ((swizzle_bit(x, 3) ^ swizzle_bit(y, 4)) << 11) | ((ba >> 2) << 12);
}

/* Where depth16_blocks puts pixel (x, y) of a buffer pitch bytes a row, from its start. */
static inline uint32_t
depth16_reference(uint32_t pitch, uint32_t x, uint32_t y)
{
    const uint32_t ba = (y >> 4) * (pitch >> 6) + (x >> 5);

    return ((x & 7) << 1) | ((y & 7) << 4) | (swizzle_bit(x, 3) << 7) | ((ba & 3) << 8) | (swizzle_bit(y, 3) << 10)
        | ((swizzle_bit(x, 4) ^ swizzle_bit(y, 4)) << 11) | ((ba >> 2) << 12);
}

/* Where one of the two swizzles puts pixel (x, y), from the buffer's start. */
static inline uint32_t
swizzle_reference(const gfx3d_swizzle_t *s, uint32_t pitch, uint32_t x, uint32_t y)
{
    return (s == &depth32_blocks) ? depth32_reference(pitch, x, y) : depth16_reference(pitch, x, y);
}

/* Where pixel (x, y), bytes wide, of a buffer lies: by its formula in one of the two swizzles, else at
   gfx3d_address. */
static inline uint32_t
swizzle_place(const gfx3d_buffer_t *b, int x, int y, unsigned int bytes)
{
    if (b->layout == GFX3D_LAYOUT_SWIZZLE)
        return b->offset + swizzle_reference(b->swizzle, b->pitch, (uint32_t) x, (uint32_t) y);
    return gfx3d_address(b, x, y, bytes);
}

#endif
