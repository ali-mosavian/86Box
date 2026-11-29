/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GFX3D_MORTON_H
#define GFX3D_MORTON_H

#include <stdint.h>

/* Interleave one axis. A compact level appends the longer axis above the shared bits. */
static inline uint32_t
gfx3d_morton_axis(uint32_t coordinate, unsigned shared_bits, unsigned axis, int compact)
{
    uint32_t tail = 0;
    if (compact) {
        tail = (coordinate >> shared_bits) << (2 * shared_bits);
        coordinate &= (1u << shared_bits) - 1;
    }
    coordinate = (coordinate | (coordinate << 8)) & 0x00ff00ffu;
    coordinate = (coordinate | (coordinate << 4)) & 0x0f0f0f0fu;
    coordinate = (coordinate | (coordinate << 2)) & 0x33333333u;
    coordinate = (coordinate | (coordinate << 1)) & 0x55555555u;
    return (coordinate << axis) | tail;
}

static inline uint32_t
gfx3d_morton_index(uint32_t x, uint32_t y, unsigned log_width, unsigned log_height)
{
    const unsigned shared_bits = log_width < log_height ? log_width : log_height;
    return gfx3d_morton_axis(x, shared_bits, 0, log_width > log_height) |
           gfx3d_morton_axis(y, shared_bits, 1, log_height > log_width);
}

#endif
