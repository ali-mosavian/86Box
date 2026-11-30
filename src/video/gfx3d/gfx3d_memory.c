/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the bytes of a paged memory, and telling
 *          a memory's owner of the bytes drawing wrote, where its pages
 *          put them.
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

void
gfx3d_row_written(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, int y, int x0, int x1, unsigned int bytes)
{
    if (!mem->written || !bytes)
        return;
    for (int x = x0, n; x < x1; x += n) {
        n = gfx3d_run(b, x, x1, bytes);
        gfx3d_memory_written(mem, gfx3d_address(b, x, y, bytes), (uint32_t) n * bytes);
    }
}
