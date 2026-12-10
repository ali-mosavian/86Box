/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the bytes of a paged memory, where a block
 *          swizzle puts a buffer's pixels, the bytes a draw spans, and
 *          telling a memory's owner of the bytes drawing wrote, where its
 *          pages put them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include "gfx3d_internal.h"

uint32_t
gfx3d_read_paged(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes)
{
    uint32_t v = 0;

    if (gfx3d_memory_run(mem, addr, bytes) == bytes)
        return gfx3d_load_le(gfx3d_memory_ptr(mem, addr), bytes);
    for (unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t) *gfx3d_memory_ptr(mem, addr + i) << (8 * i);
    return v;
}

void
gfx3d_write_paged(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask)
{
    value = (gfx3d_read_paged(mem, addr, bytes) & ~mask) | (value & mask);
    if (gfx3d_memory_run(mem, addr, bytes) == bytes) {
        gfx3d_store_le(gfx3d_memory_ptr(mem, addr), bytes, value);
        return;
    }
    for (unsigned int i = 0; i < bytes; i++)
        *gfx3d_memory_ptr(mem, addr + i) = (uint8_t) (value >> (8 * i));
}

/* The parity of v's bits. */
static uint32_t
parity(uint32_t v)
{
#if defined(__GNUC__)
    return (uint32_t) __builtin_parity(v);
#else
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1;
#endif
}

/* The block number of pixel (x, y), bytes wide, of a buffer in a block swizzle. */
static uint32_t
swizzle_block(const gfx3d_buffer_t *b, uint32_t x, uint32_t y, unsigned int bytes)
{
    const gfx3d_swizzle_t *s = b->swizzle;

    return (y >> s->log2_block_height) * (b->pitch / ((bytes ? bytes : 1) << s->log2_block_width)) + (x >> s->log2_block_width);
}

uint32_t
gfx3d_swizzle_offset(const gfx3d_buffer_t *b, uint32_t x, uint32_t y, unsigned int bytes)
{
    const gfx3d_swizzle_t *s     = b->swizzle;
    const uint32_t         block = swizzle_block(b, x, y, bytes);
    uint32_t               low   = 0;

    for (unsigned int i = 0; i < s->low_bits; i++) {
        const gfx3d_swizzle_bit_t *m = &s->bit[i];

        low |= parity((x & m->x) ^ (y & m->y) ^ (block & m->block)) << i;
    }
    return ((block >> s->block_bits) << s->low_bits) | low;
}

int
gfx3d_swizzle_run(const gfx3d_buffer_t *b, int x, int x_end, unsigned int bytes)
{
    const gfx3d_swizzle_t *s     = b->swizzle;
    unsigned int           first = 0;
    unsigned int           n     = 0;
    int                    run;

    /* past the bits under the pixel, which pick nothing, the bits that are x's lowest alone, inside the block */
    while ((first < s->low_bits) && !s->bit[first].x && !s->bit[first].y && !s->bit[first].block)
        first++;
    if ((1u << first) != bytes)
        return 1;
    while (((first + n) < s->low_bits) && (n < s->log2_block_width) && (s->bit[first + n].x == (1u << n))
           && !s->bit[first + n].y && !s->bit[first + n].block)
        n++;
    run = (int) ((1u << n) - ((uint32_t) x & ((1u << n) - 1)));
    return (run < (x_end - x)) ? run : (x_end - x);
}

void
gfx3d_memory_written(const gfx3d_memory_t *mem, uint32_t addr, uint32_t size)
{
    if (!mem->written || (addr >= mem->size))
        return;
    if (size > (mem->size - addr))
        size = mem->size - addr;
    while (size) {
        const uint32_t n = gfx3d_memory_run(mem, addr, size);

        mem->written(mem->written_priv, gfx3d_memory_at(mem, addr), n);
        addr += n;
        size -= n;
    }
}

/* Bytes [*begin, *end) of a buffer widened to the 32-bit words that hold them, where its bytes swap within them
   (byte_xor). */
static void
swapped_words(const gfx3d_buffer_t *b, uint64_t *begin, uint64_t *end)
{
    if (!b->byte_xor)
        return;
    *begin &= ~(uint64_t) 3;
    *end = (*end + 3) & ~(uint64_t) 3;
}

void
gfx3d_row_written(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, int y, int x0, int x1, unsigned int bytes)
{
    if (!mem->written || !bytes)
        return;
    for (int x = x0, n; x < x1; x += n) {
        uint64_t begin = gfx3d_address(b, x, y, bytes);
        uint64_t end;

        n   = gfx3d_run(b, x, x1, bytes);
        end = begin + (uint64_t) n * bytes;
        swapped_words(b, &begin, &end);
        gfx3d_memory_written(mem, (uint32_t) begin, (uint32_t) (end - begin));
    }
}

/* gfx3d_buffer_span, the buffer's bytes where its layout puts them. */
static void
layout_span(const gfx3d_buffer_t *b, unsigned int bytes, int x0, int y0, int x1, int y1, uint64_t *begin, uint64_t *end)
{
    if (gfx3d_layout_morton(b->layout)) {
        *begin = b->offset;
        *end   = b->offset + gfx3d_morton_bytes(b, bytes);
        return;
    }
    if (b->layout == GFX3D_LAYOUT_SWIZZLE) { /* the low bits' groups of bytes of the blocks from (x0, y0)'s to (x1, y1)'s */
        *begin = b->offset + ((uint64_t) (swizzle_block(b, (uint32_t) x0, (uint32_t) y0, bytes) >> b->swizzle->block_bits) << b->swizzle->low_bits);
        *end   = b->offset
            + (((uint64_t) (swizzle_block(b, (uint32_t) x1, (uint32_t) y1, bytes) >> b->swizzle->block_bits) + 1) << b->swizzle->low_bits);
        return;
    }
    y0 = (int) ((uint32_t) y0 >> b->log2_interleave);
    y1 = (int) ((uint32_t) y1 >> b->log2_interleave);
    if (b->layout == GFX3D_LAYOUT_TILES) {
        *begin = b->offset + ((uint64_t) (uint32_t) y0 >> b->log2_tile_height) * b->pitch;
        *end   = b->offset + (((uint64_t) (uint32_t) y1 >> b->log2_tile_height) + 1) * b->pitch;
        return;
    }
    *begin = b->offset + (uint64_t) (uint32_t) y0 * b->pitch + (uint64_t) (uint32_t) x0 * bytes;
    *end   = b->offset + (uint64_t) (uint32_t) y1 * b->pitch + ((uint64_t) (uint32_t) x1 + 1) * bytes;
}

void
gfx3d_buffer_span(const gfx3d_buffer_t *b, unsigned int bytes, int x0, int y0, int x1, int y1, uint64_t *begin,
                  uint64_t *end)
{
    layout_span(b, bytes, x0, y0, x1, y1, begin, end);
    swapped_words(b, begin, end);
}

/* Bytes [begin, end) as an extent of a memory of size bytes, cut to it; 0 when it lies beyond. */
static int
extent_of(uint64_t begin, uint64_t end, uint32_t size, gfx3d_extent_t *e)
{
    if (end > size)
        end = size;
    if (begin >= end)
        return 0;
    e->offset = (uint32_t) begin;
    e->size   = (uint32_t) (end - begin);
    return 1;
}

gfx3d_extent_t
gfx3d_fill_footprint(const gfx3d_fill_t *fill, uint32_t size)
{
    gfx3d_extent_t e = { 0, 0 };
    uint64_t       begin;
    uint64_t       end;

    if ((fill->left >= fill->right) || (fill->top >= fill->bottom) || (fill->left < 0) || (fill->top < 0))
        return e;
    gfx3d_buffer_span(&fill->buffer, fill->bytes, fill->left, fill->top, fill->right - 1, fill->bottom - 1, &begin, &end);
    extent_of(begin, end, size, &e);
    return e;
}

unsigned int
gfx3d_draw_footprint(const gfx3d_state_t *st, uint32_t size, int x0, int y0, int x1, int y1, gfx3d_extent_t writes[2],
                     gfx3d_extent_t reads[GFX3D_DRAW_READS], unsigned int *nreads)
{
    const int              depth = st->depth_test || st->depth_write || st->stencil_test;
    const gfx3d_texture_t *sampled[GFX3D_SAMPLED_TEXTURES];
    const unsigned int     textures = gfx3d_sampled_textures(st, sampled);
    unsigned int           nwrites  = 0;
    uint64_t               begin;
    uint64_t               end;

    *nreads = 0;
    if ((x0 > x1) || (y0 > y1) || (x0 < 0) || (y0 < 0))
        return 0;
    gfx3d_buffer_span(&st->color_buffer, gfx3d_bytes_per_pixel(st->color_format), x0, y0, x1, y1, &begin, &end);
    if (!st->color_buffer.memory)
        nwrites += (unsigned int) extent_of(begin, end, size, &writes[nwrites]);
    gfx3d_buffer_span(&st->depth_buffer, gfx3d_depth_bytes(st), x0, y0, x1, y1, &begin, &end);
    if (depth && !st->depth_buffer.memory)
        nwrites += (unsigned int) extent_of(begin, end, size, &writes[nwrites]);
    for (unsigned int i = 0; i < textures; i++) {
        const gfx3d_texture_t *tex = sampled[i];

        if (tex->memory)
            continue;
        for (unsigned int level = 0; (level <= gfx3d_last_level(tex)) && (level < GFX3D_MAX_LEVELS); level++) {
            if (tex->level_memory[level])
                continue;
            gfx3d_level_bytes(tex, level, &begin, &end);
            *nreads += (unsigned int) extent_of(begin, end, size, &reads[*nreads]);
        }
    }
    return nwrites;
}
