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

#include "gfx3d.h"

namespace Gfx3D
{

/** Ordered dither thresholds, 0-15, indexed [y & 3][x & 3]. */
extern const uint8_t kBayer4[4][4];

/** Little-endian read of bytes (1-4) at addr; 0 outside the memory. */
inline uint32_t ReadMem(const Memory& mem, uint32_t addr, unsigned int bytes)
{
    if(addr >= mem.size || mem.size - addr < bytes)
        return 0;
    uint32_t v = 0;
    for(unsigned int i = 0; i < bytes; i++)
        v |= (uint32_t)mem.base[addr + i] << (8u * i);
    return v;
}

/** Little-endian write of the mask bits of value; dropped outside the memory. */
inline void WriteMem(const Memory& mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask)
{
    if(addr >= mem.size || mem.size - addr < bytes)
        return;
    for(unsigned int i = 0; i < bytes; i++)
    {
        const uint8_t m = (uint8_t)(mask >> (8u * i));
        uint8_t&      d = mem.base[addr + i];
        d               = (uint8_t)((d & ~m) | ((uint8_t)(value >> (8u * i)) & m));
    }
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
