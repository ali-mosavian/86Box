/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

/* Pipeline details the software and OpenGL renderers share. */

#ifndef DOSBOX_GFX3D_INTERNAL_H
#define DOSBOX_GFX3D_INTERNAL_H

#include <algorithm>

#include "gfx3d.h"

namespace Gfx3D
{

/** Ordered dither thresholds, 0-15, indexed [y & 3][x & 3]. */
extern const uint8_t kBayer4[4][4];

/* Little-endian load and store of whole sizes, which compilers turn into one memory access */
inline uint32_t LoadLE(const uint8_t* p, unsigned int bytes)
{
    switch(bytes)
    {
    case 1:
        return p[0];
    case 2:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
    case 3:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
    default:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
}

inline void StoreLE(uint8_t* p, unsigned int bytes, uint32_t v)
{
    switch(bytes)
    {
    case 1:
        p[0] = (uint8_t)v;
        break;
    case 2:
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
        break;
    case 3:
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
        p[2] = (uint8_t)(v >> 16);
        break;
    default:
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
        p[2] = (uint8_t)(v >> 16);
        p[3] = (uint8_t)(v >> 24);
        break;
    }
}

inline uint32_t MappedAddress(const Memory& mem, uint32_t addr, uint32_t mask)
{
    return mem.address_blocks[addr >> mem.address_shift] | (addr & mask);
}

/* Visits contiguous backing ranges in logical address order. */
template <class F>
bool ForEachMemorySpan(const Memory& mem, uint32_t begin, uint32_t end, F visit)
{
    if(begin >= end)
        return true;
    if(!mem.address_blocks)
        return visit(mem.base + begin, 0, end - begin);

    const uint32_t block_size = 1u << mem.address_shift;
    const uint32_t mask = block_size - 1;
    for(uint32_t address = begin; address < end;)
    {
        const uint32_t count = std::min(end - address, block_size - (address & mask));
        if(!visit(mem.base + MappedAddress(mem, address, mask), address - begin, count))
            return false;
        address += count;
    }
    return true;
}

/** Little-endian read of bytes (1-4) at addr; 0 outside the memory. */
inline uint32_t ReadMem(const Memory& mem, uint32_t addr, unsigned int bytes)
{
    if(addr >= mem.size || mem.size - addr < bytes)
        return 0;
    if(!mem.address_blocks)
        return LoadLE(mem.base + addr, bytes);
    const uint32_t mask = (1u << mem.address_shift) - 1;
    if(((addr & mask) + bytes - 1) <= mask)
        return LoadLE(mem.base + MappedAddress(mem, addr, mask), bytes);
    uint32_t value = 0;
    for(unsigned i = 0; i < bytes; i++)
        value |= uint32_t(mem.base[MappedAddress(mem, addr + i, mask)]) << (i * 8);
    return value;
}

/** Little-endian write of the mask bits of value; dropped outside the memory. */
inline void WriteMem(const Memory& mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask)
{
    if(addr >= mem.size || mem.size - addr < bytes)
        return;
    if(mem.address_blocks)
    {
        const uint32_t block_mask = (1u << mem.address_shift) - 1;
        if(((addr & block_mask) + bytes - 1) > block_mask)
        {
            for(unsigned i = 0; i < bytes; i++)
            {
                const unsigned shift = i * 8;
                uint8_t& byte = mem.base[MappedAddress(mem, addr + i, block_mask)];
                byte = uint8_t((byte & ~(mask >> shift)) | ((value & mask) >> shift));
            }
            return;
        }
        addr = MappedAddress(mem, addr, block_mask);
    }
    uint8_t* const p = mem.base + addr;
    StoreLE(p, bytes, (LoadLE(p, bytes) & ~mask) | (value & mask));
}

/** The bits of a value that bytes (1-4) hold. */
inline uint32_t BytesMask(unsigned int bytes)
{
    return bytes >= 4 ? 0xFFFFFFFFu : (1u << (8 * bytes)) - 1u;
}

/** Texture formats whose alpha TextureFunction::Modulate takes. */
bool TextureHasAlpha(PixelFormat format);

/** Red, green and blue widths a dithered target rounds to; false when the format is not dithered. */
bool DitherBits(PixelFormat format, unsigned int& r, unsigned int& g, unsigned int& b);

/** The renderer on the host GPU; null when no OpenGL context can be made. */
std::unique_ptr<Renderer> CreateOpenGLRenderer(const Memory& mem);

} // namespace Gfx3D

#endif
