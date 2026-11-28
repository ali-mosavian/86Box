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

/* Pixel formats, texel fetch and texture filtering. */

#include <math.h>

#include "gfx3d.h"

namespace Gfx3D
{

namespace
{

inline uint32_t Expand5(uint32_t v)
{
    return (v << 3u) | (v >> 2u);
}

inline uint32_t Expand6(uint32_t v)
{
    return (v << 2u) | (v >> 4u);
}

inline uint32_t Expand3(uint32_t v)
{
    return (v << 5u) | (v << 2u) | (v >> 1u);
}

inline uint32_t Argb(uint32_t a, uint32_t r, uint32_t g, uint32_t b)
{
    return (a << 24u) | (r << 16u) | (g << 8u) | b;
}

uint32_t ReadPixel(const Memory& mem, uint32_t addr, unsigned int bytes)
{
    if(addr >= mem.size || mem.size - addr < bytes)
        return 0;
    const uint8_t* p = mem.base + addr;
    switch(bytes)
    {
    case 1:
        return p[0];
    case 2:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8u);
    case 3:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8u) | ((uint32_t)p[2] << 16u);
    default:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8u) | ((uint32_t)p[2] << 16u) | ((uint32_t)p[3] << 24u);
    }
}

/* Texels across a level that wrapping keeps to: the level's size, or for Clamp the extent it holds. */
unsigned int WrapSize(unsigned int log2_size, uint32_t clamp_size, unsigned int level, Wrap mode)
{
    const unsigned int size = 1u << ((log2_size > level) ? log2_size - level : 0u);
    if(mode != Wrap::Clamp || !clamp_size)
        return size;
    const uint32_t extent = clamp_size >> level;
    return extent == 0 ? 1u : (extent < size ? extent : size);
}

int WrapCoord(int c, unsigned int size, Wrap mode)
{
    const int n = (int)size;
    switch(mode)
    {
    case Wrap::Clamp:
        return (c < 0) ? 0 : ((c >= n) ? n - 1 : c);
    case Wrap::Mirror:
    {
        const int m = c & (2 * n - 1);
        return (m >= n) ? (2 * n - 1 - m) : m;
    }
    default:
        return c & (n - 1);
    }
}

uint32_t SpreadCoordinate(uint32_t coordinate)
{
    coordinate = (coordinate | (coordinate << 8)) & 0x00ff00ffu;
    coordinate = (coordinate | (coordinate << 4)) & 0x0f0f0f0fu;
    coordinate = (coordinate | (coordinate << 2)) & 0x33333333u;
    return (coordinate | (coordinate << 1)) & 0x55555555u;
}

uint32_t TexelIndex(const Texture& tex, unsigned int level, int u, int v)
{
    if(tex.compact_morton)
    {
        const unsigned width = tex.log2_width - std::min(tex.log2_width, level);
        const unsigned height = tex.log2_height - std::min(tex.log2_height, level);
        const unsigned common = std::min(width, height);
        const unsigned mask = (1u << common) - 1;
        const unsigned tail = (width > height ? (unsigned)u : (unsigned)v) >> common;
        return SpreadCoordinate((unsigned)u & mask) | (SpreadCoordinate((unsigned)v & mask) << 1) |
               (tail << (2 * common));
    }
    if(tex.morton_order)
        return SpreadCoordinate((uint32_t)u) | (SpreadCoordinate((uint32_t)v) << 1);
    const unsigned int w     = 1u << ((tex.log2_width > level) ? tex.log2_width - level : 0u);
    const uint32_t     pitch = tex.level_pitch[level] ? tex.level_pitch[level] : w;
    return (uint32_t)v * pitch + (uint32_t)u;
}

/* Raw texel in the texture's own format; coordinates already wrapped. */
uint32_t FetchRaw(const Memory& mem, const Texture& tex, unsigned int level, int u, int v)
{
    const uint32_t index = TexelIndex(tex, level, u, v);

    if(tex.format == PixelFormat::CI4)
    {
        const uint32_t byte = ReadPixel(mem, tex.level_offset[level] + (index >> 1u), 1);
        return (index & 1u) ? (byte >> 4u) : (byte & 0xFu);
    }
    const unsigned int bpp = BytesPerPixel(tex.format);
    return ReadPixel(mem, tex.level_offset[level] + index * bpp, bpp);
}

inline int Clamp8(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

/* ITU-R BT.601: Y 16-235, U and V 16-240 about 128. */
uint32_t YuvToArgb(uint32_t a, int y, int u, int v)
{
    const int c = 298 * (y - 16) + 128, d = u - 128, e = v - 128;
    return Argb(a, (uint32_t)Clamp8((c + 409 * e) >> 8), (uint32_t)Clamp8((c - 100 * d - 208 * e) >> 8),
                (uint32_t)Clamp8((c + 516 * d) >> 8));
}

/* The 4:2:2 pair of texels holding texel u, as video memory holds it. */
uint32_t Pair422(const Memory& mem, const Texture& tex, unsigned int level, int u, int v)
{
    return ReadPixel(mem, tex.level_offset[level] + TexelIndex(tex, level, u & ~1, v) * 2u, 4);
}

/* U in 7:0 and V in 15:8, unsigned. */
uint32_t Chroma422(const Texture& tex, uint32_t pair)
{
    const unsigned int at = tex.format == PixelFormat::YUYV ? 8u : 0u;
    return (((pair >> at) & 0xFFu) | (((pair >> (at + 16u)) & 0xFFu) << 8u)) ^ (tex.signed_chroma ? 0x8080u : 0u);
}

/* A 4:2:2 texel: an odd one takes the mean of its pair's chroma and that of the pair holding u_next. */
uint32_t Texel422(const Memory& mem, const Texture& tex, unsigned int level, int u, int u_next, int v)
{
    const uint32_t pair = Pair422(mem, tex, level, u, v);
    const int      luma = (int)((pair >> ((tex.format == PixelFormat::YUYV ? 0u : 8u) + 16u * (u & 1u))) & 0xFFu);
    uint32_t       uv   = Chroma422(tex, pair);
    if(u & 1)
    {
        const uint32_t next = Chroma422(tex, Pair422(mem, tex, level, u_next, v));
        uv                  = (((uv & 0xFFu) + (next & 0xFFu)) >> 1u) | ((((uv >> 8u) + (next >> 8u)) >> 1u) << 8u);
    }
    return YuvToArgb(0xFFu, luma, (int)(uv & 0xFFu), (int)(uv >> 8u));
}

uint32_t TexelArgb(const Memory& mem, const Texture& tex, unsigned int level, int u, int u_next, int v, uint32_t raw)
{
    switch(tex.format)
    {
    case PixelFormat::YUYV:
    case PixelFormat::UYVY:
        return Texel422(mem, tex, level, u, u_next, v);
    case PixelFormat::AYUV8888:
    {
        const uint32_t uv = (raw & 0xFFFFu) ^ (tex.signed_chroma ? 0x8080u : 0u);
        return YuvToArgb(raw >> 24u, (int)((raw >> 16u) & 0xFFu), (int)(uv >> 8u), (int)(uv & 0xFFu));
    }
    default:
        return UnpackColor(tex.format, raw, tex.palette);
    }
}

inline uint32_t Lerp8(uint32_t a, uint32_t b, uint32_t f /* 0-256 */)
{
    return (a * (256u - f) + b * f) >> 8u;
}

uint32_t LerpArgb(uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;
    for(unsigned int sh = 0; sh < 32; sh += 8)
        out |= Lerp8((a >> sh) & 0xFFu, (b >> sh) & 0xFFu, f) << sh;
    return out;
}

struct Tap
{
    uint32_t argb;
    bool     keyed;
};

Tap FetchWrapped(const Memory& mem, const Texture& tex, unsigned int level, int u, int v)
{
    const unsigned int w   = WrapSize(tex.log2_width, tex.clamp_width, level, tex.wrap_s);
    const unsigned int h   = WrapSize(tex.log2_height, tex.clamp_height, level, tex.wrap_t);
    const int          x   = WrapCoord(u, w, tex.wrap_s), y = WrapCoord(v, h, tex.wrap_t);
    const uint32_t     raw = FetchRaw(mem, tex, level, x, y);
    Tap                tap;
    tap.keyed = tex.color_key && raw == tex.key;
    tap.argb  = tap.keyed ? 0u : TexelArgb(mem, tex, level, x, WrapCoord(x + 1, w, tex.wrap_s), y, raw);
    return tap;
}

uint32_t SampleLevel(const Memory& mem, const Texture& tex, unsigned int level, float s, float t, Filter filter,
                     bool& keyed)
{
    const unsigned int lw = (tex.log2_width > level) ? tex.log2_width - level : 0u;
    const unsigned int lh = (tex.log2_height > level) ? tex.log2_height - level : 0u;
    const float        fu = s * (float)(1u << lw) + tex.texel_offset;
    const float        fv = t * (float)(1u << lh) + tex.texel_offset;

    if(filter == Filter::Nearest)
    {
        const Tap tap = FetchWrapped(mem, tex, level, (int)floorf(fu), (int)floorf(fv));
        keyed         = tap.keyed;
        return tap.argb;
    }

    const float    uu = fu - 0.5f, vv = fv - 0.5f;
    const int      u0 = (int)floorf(uu), v0 = (int)floorf(vv);
    const uint32_t fx  = (uint32_t)((uu - (float)u0) * 256.0f);
    const uint32_t fy  = (uint32_t)((vv - (float)v0) * 256.0f);
    const Tap      t00 = FetchWrapped(mem, tex, level, u0, v0);
    const Tap      t10 = FetchWrapped(mem, tex, level, u0 + 1, v0);
    const Tap      t01 = FetchWrapped(mem, tex, level, u0, v0 + 1);
    const Tap      t11 = FetchWrapped(mem, tex, level, u0 + 1, v0 + 1);
    keyed              = t00.keyed && t10.keyed && t01.keyed && t11.keyed;
    return LerpArgb(LerpArgb(t00.argb, t10.argb, fx), LerpArgb(t01.argb, t11.argb, fx), fy);
}

} // namespace

unsigned int BytesPerPixel(PixelFormat format)
{
    switch(format)
    {
    case PixelFormat::RGB332:
    case PixelFormat::CI8:
    case PixelFormat::AI44:
    case PixelFormat::A8:
    case PixelFormat::Y8:
        return 1;
    case PixelFormat::ARGB1555:
    case PixelFormat::XRGB1555:
    case PixelFormat::RGB565:
    case PixelFormat::ARGB4444:
    case PixelFormat::YUYV:
    case PixelFormat::UYVY:
        return 2;
    case PixelFormat::RGB888:
        return 3;
    case PixelFormat::ARGB8888:
    case PixelFormat::XRGB8888:
    case PixelFormat::AYUV8888:
        return 4;
    default:
        return 0;
    }
}

uint32_t PackColor(PixelFormat format, uint32_t argb)
{
    const uint32_t a = argb >> 24u, r = (argb >> 16u) & 0xFFu, g = (argb >> 8u) & 0xFFu, b = argb & 0xFFu;
    switch(format)
    {
    case PixelFormat::RGB332:
        return (r & 0xE0u) | ((g >> 3u) & 0x1Cu) | (b >> 6u);
    case PixelFormat::ARGB1555:
        return ((a >> 7u) << 15u) | ((r >> 3u) << 10u) | ((g >> 3u) << 5u) | (b >> 3u);
    case PixelFormat::XRGB1555:
        return ((r >> 3u) << 10u) | ((g >> 3u) << 5u) | (b >> 3u);
    case PixelFormat::RGB565:
        return ((r >> 3u) << 11u) | ((g >> 2u) << 5u) | (b >> 3u);
    case PixelFormat::ARGB4444:
        return ((a >> 4u) << 12u) | ((r >> 4u) << 8u) | ((g >> 4u) << 4u) | (b >> 4u);
    case PixelFormat::RGB888:
    case PixelFormat::XRGB8888:
        return argb & 0xFFFFFFu;
    case PixelFormat::ARGB8888:
        return argb;
    case PixelFormat::AI44:
        return ((a >> 4u) << 4u) | (r >> 4u);
    case PixelFormat::A8:
        return a;
    case PixelFormat::Y8:
        return (r * 77u + g * 151u + b * 28u) >> 8u;
    default:
        return 0;
    }
}

uint32_t UnpackColor(PixelFormat format, uint32_t p, const uint32_t* palette)
{
    switch(format)
    {
    case PixelFormat::RGB332:
        return Argb(0xFF, Expand3((p >> 5u) & 7u), Expand3((p >> 2u) & 7u), (p & 3u) * 0x55u);
    case PixelFormat::ARGB1555:
        return Argb((p & 0x8000u) ? 0xFFu : 0u, Expand5((p >> 10u) & 31u), Expand5((p >> 5u) & 31u), Expand5(p & 31u));
    case PixelFormat::XRGB1555:
        return Argb(0xFF, Expand5((p >> 10u) & 31u), Expand5((p >> 5u) & 31u), Expand5(p & 31u));
    case PixelFormat::RGB565:
        return Argb(0xFF, Expand5((p >> 11u) & 31u), Expand6((p >> 5u) & 63u), Expand5(p & 31u));
    case PixelFormat::ARGB4444:
        return Argb(((p >> 12u) & 15u) * 17u, ((p >> 8u) & 15u) * 17u, ((p >> 4u) & 15u) * 17u, (p & 15u) * 17u);
    case PixelFormat::RGB888:
    case PixelFormat::XRGB8888:
        return 0xFF000000u | (p & 0xFFFFFFu);
    case PixelFormat::ARGB8888:
        return p;
    case PixelFormat::CI4:
    case PixelFormat::CI8:
        return palette ? palette[p & 0xFFu] : Argb(0xFF, p & 0xFFu, p & 0xFFu, p & 0xFFu);
    case PixelFormat::AI44:
    {
        const uint32_t i = (p & 15u) * 17u;
        return Argb(((p >> 4u) & 15u) * 17u, i, i, i);
    }
    case PixelFormat::A8:
        return Argb(p & 0xFFu, 0xFF, 0xFF, 0xFF);
    case PixelFormat::Y8:
        return Argb(0xFF, p & 0xFFu, p & 0xFFu, p & 0xFFu);
    default:
        return 0;
    }
}

uint32_t FetchTexel(const Memory& mem, const Texture& tex, unsigned int level, int u, int v)
{
    bool keyed = false;
    return FetchTexel(mem, tex, level, u, v, keyed);
}

uint32_t FetchTexel(const Memory& mem, const Texture& tex, unsigned int level, int u, int v, bool& keyed)
{
    if(level >= tex.levels)
        level = tex.levels ? tex.levels - 1 : 0;
    const Tap tap = FetchWrapped(mem, tex, level, u, v);
    keyed         = tap.keyed;
    return tap.argb;
}

uint32_t SampleTexture(const Memory& mem, const Texture& tex, float s, float t, float lod, bool& keyed)
{
    lod                       = (tex.fixed_lod ? tex.lod : lod) + tex.lod_bias;
    const Filter       filter = (lod > 0.0f) ? tex.min_filter : tex.mag_filter;
    const unsigned int last   = tex.levels ? tex.levels - 1u : 0u;

    if(tex.mip_filter == MipFilter::None || last == 0 || lod <= 0.0f)
        return SampleLevel(mem, tex, 0, s, t, filter, keyed);

    if(tex.mip_filter == MipFilter::Nearest)
    {
        unsigned int level = (unsigned int)floorf(lod + 0.5f);
        if(level > last)
            level = last;
        return SampleLevel(mem, tex, level, s, t, filter, keyed);
    }

    unsigned int level = (unsigned int)floorf(lod);
    if(level >= last)
        return SampleLevel(mem, tex, last, s, t, filter, keyed);
    const uint32_t f  = (uint32_t)((lod - (float)level) * 256.0f);
    bool           k0 = false, k1 = false;
    const uint32_t c0 = SampleLevel(mem, tex, level, s, t, filter, k0);
    const uint32_t c1 = SampleLevel(mem, tex, level + 1u, s, t, filter, k1);
    keyed             = k0 && k1;
    return LerpArgb(c0, c1, f);
}

bool CompareValues(Compare func, uint32_t value, uint32_t reference)
{
    switch(func)
    {
    case Compare::Never:
        return false;
    case Compare::Less:
        return value < reference;
    case Compare::Equal:
        return value == reference;
    case Compare::LessEqual:
        return value <= reference;
    case Compare::Greater:
        return value > reference;
    case Compare::NotEqual:
        return value != reference;
    case Compare::GreaterEqual:
        return value >= reference;
    default:
        return true;
    }
}

} // namespace Gfx3D
