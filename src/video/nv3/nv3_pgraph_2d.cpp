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

/* 2D classes: solid primitives, GDI rectangles and text, blits, image transfers from the CPU and from memory,
 * memory to memory copies. Draw-time checks follow envytools nvhw/pgraph.c pgraph_prep_draw; the pixel
 * stepping of the image classes is not documented anywhere and is modelled on what drivers send. */

#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "nv3_pgraph.h"
#include "../gfx3d/gfx3d.h"

namespace Nv3 {

namespace {

    const uint32_t VALID_COLOR = 1u << 16;
    const uint32_t VALID_FIRST = 1u << 21;
    const uint32_t VALID_OCLIP = 1u << 20;

    int32_t S16(uint32_t v)
    {
        return (int32_t) (int16_t) (v & 0xFFFFu);
    }

    int32_t SatAdd(int32_t a, int32_t b)
    {
        const int64_t r = (int64_t) a + b;
        return (int32_t) std::min<int64_t>(std::max<int64_t>(r, INT32_MIN), INT32_MAX);
    }

    bool FitsS16(int32_t v)
    {
        return v >= -0x8000 && v < 0x8000;
    }

} // namespace

Pgraph::Point
Pgraph::vertex(unsigned int slot) const
{
    return { (int32_t) reg(PGRAPH_VTX_X + 4 * slot), (int32_t) reg(PGRAPH_VTX_Y + 4 * slot) };
}

void
Pgraph::setVertex(unsigned int slot, int32_t x, int32_t y)
{
    reg(PGRAPH_VTX_X + 4 * slot) = (uint32_t) x;
    reg(PGRAPH_VTX_Y + 4 * slot) = (uint32_t) y;
    if (slot < 4) {
        setBits(PGRAPH_X_MISC, 0x10u << slot, !FitsS16(x));
        setBits(PGRAPH_Y_MISC, 0x10u << slot, !FitsS16(y));
    }
}

unsigned int
Pgraph::cppOf(unsigned int format)
{
    switch (format & 3u) {
        case 1:
            return 1;
        case 3:
            return 4;
        default:
            return 2;
    }
}

unsigned int
Pgraph::dstFormat() const
{
    for (unsigned int j = 0; j < 4; j++)
        if ((ctx() >> (20 + j)) & 1u)
            return surfaceFormatOf(j);
    return surfaceFormatOf(3);
}

uint32_t
Pgraph::pixelAddress(unsigned int surface, int x, int y, unsigned int cpp) const
{
    return reg(PGRAPH_SURF_OFFSET + 4 * surface) + (uint32_t) y * reg(PGRAPH_SURF_PITCH + 4 * surface) + (uint32_t) x * cpp;
}

uint32_t
Pgraph::readPixel(unsigned int surface, int x, int y) const
{
    const unsigned int cpp  = cppOf(surfaceFormatOf(surface));
    const uint32_t     addr = pixelAddress(surface, x, y, cpp);
    return cpp == 1 ? vram_.read8(addr) : cpp == 2 ? vram_.read16(addr)
                                                   : vram_.read32(addr);
}

void
Pgraph::writePixel(unsigned int surface, int x, int y, uint32_t value)
{
    const unsigned int cpp  = cppOf(surfaceFormatOf(surface));
    const uint32_t     addr = pixelAddress(surface, x, y, cpp);
    if (cpp == 1)
        vram_.write8(addr, (uint8_t) value);
    else if (cpp == 2)
        vram_.write16(addr, (uint16_t) value);
    else
        vram_.write32(addr, value);
}

Pgraph::Bounds
Pgraph::clipBounds(bool canvas_only) const
{
    const uint32_t c   = cls();
    const bool     oce = c == CLASS_GDI || c == CLASS_SIFM || c == CLASS_SIFC;
    const bool     uce = (ctx() >> 15) & 1u;
    int            mn[2], mx[2];
    for (unsigned int i = 0; i < 2; i++) {
        const uint32_t m    = i ? (zx_ ? 0x7FFFu : 0x3FFFu) : 0x7FFu;
        uint32_t       lo   = (reg(PGRAPH_DST_CANVAS_MIN) >> (16 * i)) & 0xFFFFu;
        uint32_t       hi   = (reg(PGRAPH_DST_CANVAS_MAX) >> (16 * i)) & 0xFFFFu;
        const uint32_t sel  = (reg(PGRAPH_XY_MISC_1) >> (12 + 4 * i)) & 3u;
        const uint32_t sel2 = (reg(PGRAPH_XY_MISC_1 + 4) >> (12 + 4 * i)) & 3u;
        if (!oce && uce && (sel & 1u))
            lo = reg(PGRAPH_UCLIP_XMIN + 4 * i);
        if (!oce && uce && (sel & 2u))
            hi = reg(PGRAPH_UCLIP_XMAX + 4 * i);
        if (oce && !canvas_only && (sel2 & 1u))
            lo = reg(PGRAPH_OCLIP_XMIN + 4 * i);
        if (oce && !canvas_only && (sel2 & 2u))
            hi = reg(PGRAPH_OCLIP_XMAX + 4 * i);
        mn[i] = (int) (lo & m);
        mx[i] = (int) (hi & m);
    }
    return { mn[0], mn[1], mx[0], mx[1] };
}

bool
Pgraph::cliprectPass(int x, int y) const
{
    const uint32_t ctrl = reg(PGRAPH_CLIPRECT_CTRL);
    unsigned int   n    = ctrl & 3u;
    if (!n)
        return true;
    if (n == 3)
        n = 2;
    bool covered = false;
    for (unsigned int i = 0; i < n; i++) {
        const uint32_t lo = reg(PGRAPH_CLIPRECT_MIN0 + 8 * i), hi = reg(PGRAPH_CLIPRECT_MAX0 + 8 * i);
        if (x >= (int) (lo & 0xFFFFu) && y >= (int) (lo >> 16) && x < (int) (hi & 0xFFFFu) && y < (int) (hi >> 16))
            covered = true;
    }
    return covered != ((ctrl >> 4) & 1u);
}

bool
Pgraph::prepDraw(uint32_t required, bool noclip, uint32_t clear_after)
{
    const uint32_t c     = cls();
    const uint32_t valid = reg(PGRAPH_VALID);
    uint32_t       intr  = 0;

    if (bit(PGRAPH_CLIPRECT_CTRL, 8))
        intr |= PGRAPH_INTR_CLIP_SW;
    if (c != CLASS_D3D0 && ((reg(PGRAPH_X_MISC) | reg(PGRAPH_Y_MISC)) & 0xF0u))
        intr |= PGRAPH_INTR_XY_RANGE;
    if (c == CLASS_GDI || c == CLASS_SIFM || c == CLASS_SIFC) {
        if (!noclip && (valid & 0xA0000000u))
            intr |= PGRAPH_INTR_MISSING;
    } else if (c != CLASS_M2MF && (valid & 0x50000000u) && ((ctx() >> 15) & 1u))
        intr |= PGRAPH_INTR_MISSING;

    if (bit(PGRAPH_DEBUG_3, 22) && c != CLASS_M2MF) {
        bool               bad  = false;
        const unsigned int cfmt = ctx() & 7u;
        const unsigned int msk  = (ctx() >> 20) & 0xFu;
        if (c == CLASS_ITM) {
            const unsigned int sfmt = surfaceFormatOf((ctx() >> 16) & 3u) & 7u;
            const unsigned int dfmt = cfmt == 0 ? 2u : cfmt == 3 ? 1u
                                                                 : 3u;
            bad                     = cfmt == 4 || (sfmt & 3u) != dfmt;
            for (unsigned int j = 0; j < 4; j++)
                if ((msk >> j) & 1u && !(surfaceFormatOf(j) & 4u))
                    bad = true;
        } else {
            const bool passthru = ((ctx() >> 24) & 0x1Fu) == 0x17 && ((ctx() >> 13) & 3u) == 0;
            int        fmt = -1, cnt = 0;
            for (unsigned int j = 0; j < 4; j++) {
                if (((msk >> j) & 1u) || (msk == 0 && j == 3)) {
                    cnt++;
                    if (fmt == -1)
                        fmt = (int) (surfaceFormatOf(j) & 7u);
                    else if (fmt != (int) (surfaceFormatOf(j) & 7u))
                        bad = true;
                }
            }
            if (fmt == 0 && msk)
                bad = true;
            if (c == CLASS_D3D0 || c == CLASS_ZPOINT) {
                if (fmt != 6 && fmt != 2)
                    bad = true;
                if (fmt == 2 && msk)
                    bad = true;
            }
            if (c == CLASS_SIFM) {
                if (fmt < 4 && msk)
                    bad = true;
            } else if (c == CLASS_BLIT) {
                const int sfmt = (int) (surfaceFormatOf((ctx() >> 16) & 3u) & 7u);
                if (cnt == 1 ? (sfmt & 3) != (fmt & 3) : (sfmt != (fmt & 3) && sfmt != fmt))
                    bad = true;
                if (fmt < 4 && msk)
                    bad = true;
            } else if (fmt == 0 || fmt == 4) {
                if (c == CLASS_GDI || !passthru || cfmt != 4)
                    bad = true;
            }
            if ((fmt == 5 || fmt == 1) && (cfmt != 3 || c == CLASS_SIFM))
                bad = true;
        }
        if (bad)
            intr |= PGRAPH_INTR_FORMAT;
    }

    if ((valid & required) != required)
        intr |= PGRAPH_INTR_MISSING;
    if (intr)
        raise(intr);
    /* these suppress drawing and keep the VALID bits */
    if (intr & (PGRAPH_INTR_CLIP_SW | PGRAPH_INTR_FORMAT | PGRAPH_INTR_MISSING | PGRAPH_INTR_XY_RANGE))
        return false;
    reg(PGRAPH_VALID) &= ~clear_after;
    return true;
}

void
Pgraph::plot(int x, int y, const Color &s, const Bounds &b)
{
    if (x < b.xmin || x >= b.xmax || y < b.ymin || y >= b.ymax || !cliprectPass(x, y))
        return;
    const unsigned int mask = (ctx() >> 20) & 0xFu;
    const unsigned int fmt  = dstFormat();
    for (unsigned int j = 0; j < 4; j++) {
        if (!((mask >> j) & 1u))
            continue;
        const uint32_t old = readPixel(j, x, y);
        const uint32_t out = rop(x, y, old, s, fmt);
        if (out != old)
            writePixel(j, x, y, out);
    }
}

void
Pgraph::fillRect(int x0, int y0, int x1, int y1, const Bounds &b)
{
    const Color s = expandColor(reg(PGRAPH_MISC32_0));
    x0            = std::max(x0, b.xmin);
    y0            = std::max(y0, b.ymin);
    x1            = std::min(x1, b.xmax);
    y1            = std::min(y1, b.ymax);
    if (x0 >= x1 || y0 >= y1 || !s.a)
        return;
    charge2D(uint64_t(x1 - x0) * (y1 - y0));
    if (fillUniformRect(x0, y0, x1, y1, s))
        return;
    flush3D();
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            plot(x, y, s, b);
}

bool
Pgraph::fillUniformRect(int x0, int y0, int x1, int y1, const Color &s)
{
    const uint32_t mask = (ctx() >> 20) & 0xfu;
    const unsigned int operation = (ctx() >> 24) & 0x1fu;
    if (!mask || (mask & (mask - 1u)) || operation > 0x17
        || ((ctx() & (1u << 13)) && bit(PGRAPH_CHROMA, 30))
        || (reg(PGRAPH_CLIPRECT_CTRL) & 3u) || x0 < 0 || y0 < 0)
        return false;
    const uint8_t logic = xlatRop(operation, (uint8_t) reg(PGRAPH_ROP));
    if (logic != 0xcc && logic != 0x00 && logic != 0xff)
        return false;
    if (operation >= 9 && operation < 0x16) {
        const uint32_t pattern0 = reg(PGRAPH_PATT_MONO_BMP0), pattern1 = reg(PGRAPH_PATT_MONO_BMP0 + 4);
        if ((!(reg(PGRAPH_PATT_MONO_A0) & 0xffu) && (pattern0 != 0xffffffffu || pattern1 != 0xffffffffu))
            || (!(reg(PGRAPH_PATT_MONO_A1) & 0xffu) && (pattern0 || pattern1)))
            return false;
    }

    unsigned int surface = 0;
    while (!(mask & (1u << surface)))
        ++surface;
    const unsigned int format = surfaceFormatOf(surface);
    const auto dither_constant = [](uint32_t channel) {
        return !(channel & 0x1cu) || channel >= (31u << 5);
    };
    if (logic == 0xcc && !(format & 1u) && s.mode != Mode::RGB5 && !((format & 3u) == 0u && s.mode == Mode::Y16)
        && !(dither_constant(s.r) && dither_constant(s.g) && dither_constant(s.b)))
        return false;

    Gfx3D::Fill fill;
    fill.offset = reg(PGRAPH_SURF_OFFSET + 4 * surface);
    fill.pitch  = reg(PGRAPH_SURF_PITCH + 4 * surface);
    fill.bytes  = cppOf(format);
    fill.left   = x0;
    fill.top    = y0;
    fill.right  = x1;
    fill.bottom = y1;
    if (uint64_t(x1) * fill.bytes > fill.pitch
        || fill.offset + uint64_t(y1 - 1) * fill.pitch + uint64_t(x1) * fill.bytes > vram_.size)
        return false;

    fill.value = rop(x0, y0, 0, s, format);
    if (!renderer_ || !renderer_->fill(fill)) {
        flush3D();
        Gfx3D::FillMemory({vram_.base, vram_.size}, fill);
    }
    return true;
}

void
Pgraph::drawLine(Point a, Point p, bool lin, const Bounds &b)
{
    const Color s      = expandColor(reg(PGRAPH_MISC32_0));
    const bool  xmajor = std::abs(p.x - a.x) > std::abs(p.y - a.y);
    const auto  major  = [xmajor](const Point &v) {
        return xmajor ? v.x : v.y;
    };
    const auto minor = [xmajor](const Point &v) {
        return xmajor ? v.y : v.x;
    };
    Point start = a, end = p;
    bool  end_is_p1 = true;
    if (minor(end) < minor(start)) {
        std::swap(start, end);
        end_is_p1 = false;
    }
    const int dmin = minor(end) - minor(start);
    const int dmaj = std::abs(major(end) - major(start));
    const int step = major(end) >= major(start) ? 1 : -1;
    charge2D(uint64_t(dmaj) + !lin);
    int       err = 0, mn = minor(start), mj = major(start);
    for (int n = 0; n <= dmaj; n++, mj += step) {
        if (dmaj && err >= dmaj) {
            mn++;
            err -= 2 * dmaj;
        }
        const bool at_p1 = end_is_p1 ? n == dmaj : n == 0;
        if (!(lin && at_p1))
            plot(xmajor ? mj : mn, xmajor ? mn : mj, s, b);
        err += 2 * dmin;
    }
}

void
Pgraph::drawTriangle(Point a, Point p, Point q, const Bounds &b)
{
    const int64_t cross = (int64_t) (p.x - a.x) * (q.y - a.y) - (int64_t) (q.x - a.x) * (p.y - a.y);
    if (cross == 0)
        return;
    charge2D((uint64_t(std::abs(cross)) + 1) / 2);
    const Color   s = expandColor(reg(PGRAPH_MISC32_0));
    Gfx3D::Vertex v[3];
    const Point   pts[3] = { a, p, q };
    for (int i = 0; i < 3; i++) {
        v[i].x = (float) pts[i].x;
        v[i].y = (float) pts[i].y;
    }
    Gfx3D::WalkTriangle(v[0], v[1], v[2], b.ymin, b.ymax, 0.0f,
                        [&](int y, int x0, int x1) {
                            for (int x = std::max(x0, b.xmin); x < std::min(x1, b.xmax); x++)
                                plot(x, y, s, b);
                        });
}

/* Copies packed RGB555 rows when the whole rectangle is an unconditional source copy. */
bool
Pgraph::blitRgb555(Point src, Point dst, int w, int h, const Bounds &clip)
{
    const uint32_t context = ctx();
    const uint32_t mask = (context >> 20) & 15u;
    const unsigned int op = (context >> 24) & 31u;
    if (!mask || (mask & (mask - 1u)) || (op < 0x16 || op > 0x17) ||
        xlatRop(op, (uint8_t) reg(PGRAPH_ROP)) != 0xcc ||
        ((context & (1u << 13)) && bit(PGRAPH_CHROMA, 30)) || (reg(PGRAPH_CLIPRECT_CTRL) & 3u))
        return false;

    const unsigned int source = (context >> 16) & 3u;
    const unsigned int target = (unsigned int) __builtin_ctz(mask);
    if ((surfaceFormatOf(source) & 3u) != 2u || (surfaceFormatOf(target) & 3u) != 2u)
        return false;

    const uint32_t smin = reg(PGRAPH_SRC_CANVAS_MIN);
    const uint32_t smax = reg(PGRAPH_SRC_CANVAS_MAX);
    if (src.x < (int) (smin & 0x7ffu) || src.y < (int) ((smin >> 16) & 0x7fffu) ||
        src.x + w > (int) (smax & 0x7ffu) || src.y + h > (int) ((smax >> 16) & 0x7fffu) ||
        dst.x < std::max(clip.xmin, 0) || dst.y < std::max(clip.ymin, 0) ||
        dst.x + w > clip.xmax || dst.y + h > clip.ymax)
        return false;

    const uint32_t sp = reg(PGRAPH_SURF_PITCH + 4 * source);
    const uint32_t dp = reg(PGRAPH_SURF_PITCH + 4 * target);
    if ((uint32_t) (src.x + w) * 2 > sp || (uint32_t) (dst.x + w) * 2 > dp)
        return false;

    const uint64_t sf = reg(PGRAPH_SURF_OFFSET + 4 * source) + uint64_t(src.y) * sp + 2u * src.x;
    const uint64_t df = reg(PGRAPH_SURF_OFFSET + 4 * target) + uint64_t(dst.y) * dp + 2u * dst.x;
    const uint64_t se = sf + uint64_t(h - 1) * sp + 2u * w;
    const uint64_t de = df + uint64_t(h - 1) * dp + 2u * w;
    if (!vram_.base || se > vram_.size || de > vram_.size ||
        (sp != dp && sf < de && df < se))
        return false;

    flush3D((uint32_t) sf, (uint32_t) (se - sf));
    if (sf != df || se != de)
        flush3D((uint32_t) df, (uint32_t) (de - df));

    const uint8_t high_bit = (context & (1u << 9)) ? 0x80u : 0;
    for (int row = 0; row < h; row++) {
        const int y = df > sf ? h - 1 - row : row;
        uint8_t *dest = vram_.base + df + (uint64_t) y * dp;
        const uint8_t *pixels = vram_.base + sf + (uint64_t) y * sp;
        memmove(dest, pixels, (size_t) w * 2);
        for (int x = 0; x < w; x++)
            dest[2 * x + 1] = (dest[2 * x + 1] & 0x7fu) | high_bit;
    }
    if (renderer_)
        renderer_->cpuMemoryWritten((uint32_t) df, (uint32_t) (de - df));
    return true;
}

void
Pgraph::blit()
{
    const Point        src = vertex(0), dst = vertex(1);
    const uint32_t     size = reg(PGRAPH_VTX_X + 4 * 2);
    const int          w = (int) (size & 0xFFFFu), h = (int) (size >> 16);
    const unsigned int ssurf = (ctx() >> 16) & 3u;
    const unsigned int fmt   = dstFormat();
    const Bounds       b     = clipBounds(false);
    const uint32_t     smin = reg(PGRAPH_SRC_CANVAS_MIN), smax = reg(PGRAPH_SRC_CANVAS_MAX);
    if (w <= 0 || h <= 0)
        return;

    const int64_t width = std::max<int64_t>(0, std::min<int64_t>(int64_t(dst.x) + w, b.xmax)
                                                - std::max(dst.x, b.xmin));
    const int64_t height = std::max<int64_t>(0, std::min<int64_t>(int64_t(dst.y) + h, b.ymax)
                                                 - std::max(dst.y, b.ymin));
    charge2D(uint64_t(width) * height, cppOf(surfaceFormatOf(ssurf)));
    if (blitRgb555(src, dst, w, h, b))
        return;

    flush3D();
    /* read the whole source first, so overlapping copies behave like memmove */
    std::vector<uint32_t> pixels((size_t) w * (size_t) h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const int sx = src.x + x, sy = src.y + y;
            uint32_t  v = 0;
            if (sx >= (int) (smin & 0x7FFu) && sx < (int) (smax & 0x7FFu) && sy >= (int) ((smin >> 16) & 0x7FFFu) && sy < (int) ((smax >> 16) & 0x7FFFu))
                v = readPixel(ssurf, sx, sy);
            pixels[(size_t) y * w + x] = v;
        }
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            plot(dst.x + x, dst.y + y, expandSurface(fmt, pixels[(size_t) y * w + x]), b);
}

Pgraph::Color
Pgraph::monoColor(bool one) const
{
    if (one)
        return expandColor(reg(PGRAPH_MISC32_1));
    return expandColor(color0_raw_);
}

void
Pgraph::startImage(ImageKind kind, uint32_t size_in, uint32_t size_out, bool noclip)
{
    image_.kind   = kind;
    image_.w_in   = (int) (size_in & 0xFFFFu);
    image_.h_in   = (int) (size_in >> 16);
    image_.w_out  = (int) (size_out & 0xFFFFu);
    image_.h_out  = (int) (size_out >> 16);
    image_.cx     = 0;
    image_.cy     = 0;
    image_.noclip = noclip;
    image_.pixels.clear();
    reg(PGRAPH_MISC24_0) = size_in & 0xFFFFu;
    setBits(PGRAPH_XY_MISC_0, 1u << 20, image_.w_in == 0 || image_.h_in == 0);
    if (image_.w_in == 0 || image_.h_in == 0)
        image_.kind = ImageKind::None;
}

void
Pgraph::imagePixel(const Color &s)
{
    if (image_.kind == ImageKind::None)
        return;
    if (image_.cx < image_.w_out && image_.cy < std::max(image_.h_out, image_.h_in)) {
        charge2D(1);
        plot(image_.x + image_.cx, image_.y + image_.cy, s, clipBounds(image_.noclip));
    }
    if (++image_.cx >= image_.w_in) {
        image_.cx = 0;
        if (++image_.cy >= image_.h_in)
            image_.kind = ImageKind::None;
    }
}

void
Pgraph::imageData(uint32_t data)
{
    switch (image_.kind) {
        case ImageKind::Color:
            {
                const unsigned int cpp = cppIn();
                for (unsigned int i = 0; i < 4 / cpp && image_.kind != ImageKind::None; i++) {
                    const uint32_t v = cpp == 4 ? data : cpp == 2 ? (data >> (16 * i)) & 0xFFFFu
                                                                  : (data >> (8 * i)) & 0xFFu;
                    imagePixel(expandColor(v));
                }
                break;
            }
        case ImageKind::MonoTransparent:
        case ImageKind::MonoOpaque:
            {
                uint32_t bits = data;
                if (orig_ctx_ & (1u << 8)) {
                    bits = 0;
                    for (unsigned int i = 0; i < 32; i++)
                        bits |= ((data >> i) & 1u) << (i ^ 7u);
                }
                reg(PGRAPH_MISC32_0) = bits;
                const Color one      = monoColor(true);
                const Color zero     = monoColor(false);
                Color       none;
                none.a = 0;
                for (unsigned int i = 0; i < 32 && image_.kind != ImageKind::None; i++) {
                    const bool set = (bits >> i) & 1u;
                    imagePixel(set ? one : (image_.kind == ImageKind::MonoOpaque ? zero : none));
                }
                break;
            }
        case ImageKind::Stretched:
            {
                const unsigned int cpp = cppIn();
                for (unsigned int i = 0; i < 4 / cpp; i++) {
                    if ((int) image_.pixels.size() >= image_.w_in * image_.h_in)
                        break;
                    image_.pixels.push_back(cpp == 4       ? data
                                                : cpp == 2 ? (data >> (16 * i)) & 0xFFFFu
                                                           : (data >> (8 * i)) & 0xFFu);
                }
                if ((int) image_.pixels.size() >= image_.w_in * image_.h_in) {
                    drawStretched();
                    image_.kind = ImageKind::None;
                }
                break;
            }
        default:
            break;
    }
}

void
Pgraph::drawStretched()
{
    const Bounds b  = clipBounds(false);
    const double sx = (double) image_.dxdu / (1 << 20), sy = (double) image_.dydv / (1 << 20);
    const double x0 = image_.fx / 16.0, y0 = image_.fy / 16.0;
    if (sx <= 0.0 || sy <= 0.0)
        return;
    const int xs = std::max(b.xmin, (int) std::floor(x0)), xe = std::min(b.xmax, (int) std::ceil(x0 + image_.w_in * sx));
    const int ys = std::max(b.ymin, (int) std::floor(y0)), ye = std::min(b.ymax, (int) std::ceil(y0 + image_.h_in * sy));
    if (xs < xe && ys < ye)
        charge2D(uint64_t(xe - xs) * (ye - ys));
    for (int y = ys; y < ye; y++) {
        const int v = (int) std::floor((y + 0.5 - y0) / sy);
        if (v < 0 || v >= image_.h_in)
            continue;
        for (int x = xs; x < xe; x++) {
            const int u = (int) std::floor((x + 0.5 - x0) / sx);
            if (u >= 0 && u < image_.w_in)
                plot(x, y, expandColor(image_.pixels[(size_t) v * image_.w_in + u]), b);
        }
    }
}

void
Pgraph::scaledFromMemory()
{
    const Dma          dma = dmaObject(reg(PGRAPH_CTX_SWITCH_B));
    const Bounds       b   = clipBounds(false);
    const int          ox = S16(xfer_.out_point), oy = S16(xfer_.out_point >> 16);
    const int          ow = (int) (xfer_.out_size & 0xFFFFu), oh = (int) (xfer_.out_size >> 16);
    const int          sw = (int) (xfer_.src_size & 0xFFFFu), sh = (int) (xfer_.src_size >> 16);
    const unsigned int cpp = cppIn();
    const bool         yuv = (ctx() & 7u) == 7u;
    const int64_t      du = (int32_t) xfer_.du_dx, dv = (int32_t) xfer_.dv_dy;
    const int64_t      u0 = (int64_t) S16(xfer_.src_point) << 16; /* 12.4 to 12.20 */
    const int64_t      v0 = (int64_t) S16(xfer_.src_point >> 16) << 16;
    if (sw <= 0 || sh <= 0)
        return;
    const int width = std::max(0, std::min(ox + ow, b.xmax) - std::max(ox, b.xmin));
    const int height = std::max(0, std::min(oy + oh, b.ymax) - std::max(oy, b.ymin));
    charge2D(uint64_t(width) * height, yuv ? 3 : cpp);
    for (int y = std::max(oy, b.ymin); y < std::min(oy + oh, b.ymax); y++) {
        const int sv = std::min(std::max((int) ((v0 + dv * (y - oy)) >> 20), 0), sh - 1);
        for (int x = std::max(ox, b.xmin); x < std::min(ox + ow, b.xmax); x++) {
            const int su = std::min(std::max((int) ((u0 + du * (x - ox)) >> 20), 0), sw - 1);
            uint32_t  c;
            if (yuv) {
                /* planar 4:2:0, ITU-R BT.601 */
                const int      Y      = dmaRead8(dma, xfer_.src_offset[0] + (uint32_t) sv * xfer_.src_pitch + (uint32_t) su);
                const uint32_t chroma = (uint32_t) (sv / 2) * (xfer_.src_pitch / 2) + (uint32_t) (su / 2);
                const int      U      = dmaRead8(dma, xfer_.src_offset[1] + chroma) - 128;
                const int      V      = dmaRead8(dma, xfer_.src_offset[2] + chroma) - 128;
                const int      yy     = 298 * (Y - 16);
                const auto     clamp  = [](int v) {
                    return (uint32_t) std::min(std::max(v >> 8, 0), 255);
                };
                const uint32_t r = clamp(yy + 409 * V + 128), g = clamp(yy - 100 * U - 208 * V + 128);
                const uint32_t bl = clamp(yy + 516 * U + 128);
                Color          s;
                s.r = r << 2;
                s.g = g << 2;
                s.b = bl << 2;
                s.a = 0xFF;
                plot(x, y, s, b);
                continue;
            }
            const uint32_t addr = xfer_.src_offset[0] + (uint32_t) sv * xfer_.src_pitch + (uint32_t) su * cpp;
            c                   = 0;
            for (unsigned int i = 0; i < cpp; i++)
                c |= (uint32_t) dmaRead8(dma, addr + i) << (8 * i);
            plot(x, y, expandColor(c), b);
        }
    }
}

void
Pgraph::imageToMemory()
{
    const Dma          dma   = dmaObject(reg(PGRAPH_CTX_SWITCH_B));
    const unsigned int ssurf = (ctx() >> 16) & 3u;
    const unsigned int cpp   = cppOf(surfaceFormatOf(ssurf));
    const int          px = S16(xfer_.itm_point), py = S16(xfer_.itm_point >> 16);
    const int          w = (int) (xfer_.itm_size & 0xFFFFu), h = (int) (xfer_.itm_size >> 16);
    const uint32_t     offset = reg(PGRAPH_DMA_OFFSET);
    chargeWork(0, uint64_t(w) * h * cpp * (((dma.flags >> 24) & 3u) < 2 ? 2 : 1), PGRAPH_STATUS_DMA);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint32_t v   = readPixel(ssurf, px + x, py + y);
            const uint32_t out = offset + (uint32_t) y * xfer_.itm_pitch + (uint32_t) x * cpp;
            for (unsigned int i = 0; i < cpp; i++)
                dmaWrite8(dma, out + i, (uint8_t) (v >> (8 * i)));
        }
    }
}

void
Pgraph::memoryToMemory()
{
    /* Windows 3.37 uses GROBJ_M2MF bit 16 for framebuffer-to-DMA
       readback. The other endpoint is the main DMA object; the low
       instance in GROBJ_M2MF is also the buffer notifier context. */
    const bool     from_vram = (reg(PGRAPH_CTX_SWITCH_C) & 0x10000u) != 0;
    const Dma      dma       = dmaObject(reg(PGRAPH_CTX_SWITCH_B));
    const uint32_t len       = reg(PGRAPH_MISC24_0);
    const uint32_t lines     = reg(PGRAPH_M2MF_LINE_COUNT);
    const uint32_t pitch     = reg(PGRAPH_DMA_PITCH);
    const uint32_t oin = reg(PGRAPH_DMA_OFFSET), oout = reg(PGRAPH_DMA_OFFSET + 0x10);
    const uint32_t format  = reg(PGRAPH_M2MF_FORMAT);
    const uint32_t inc_in  = (format & 7u) ? format & 7u : 1u;
    const uint32_t inc_out = ((format >> 8) & 7u) ? (format >> 8) & 7u : 1u;
    flush3D();
    if (lines && len) {
        const uint64_t first = from_vram ? oout : oin;
        const uint64_t last  = first + uint64_t(lines - 1u) * (from_vram ? pitch >> 16 : pitch & 0xffffu)
            + uint64_t(len - 1u) * (from_vram ? inc_out : inc_in);
        if (!dma.ok || last > dma.limit) {
            reg(PGRAPH_DMA_INTR) |= !dma.ok ? 1u : 1u << 12;
            return;
        }
    }
    for (uint32_t l = 0; l < lines; l++) {
        scratch_.resize(len);
        for (uint32_t i = 0; i < len; i++) {
            const uint32_t offset = oin + l * (pitch & 0xffffu) + i * inc_in;
            if (from_vram)
                scratch_[i] = vram_.read8(offset);
            else {
                uint32_t addr;
                bool     in_vram;
                if (!dmaTranslate(dma, offset, false, addr, in_vram))
                    return;
                scratch_[i] = in_vram ? vram_.read8(addr) : host_.systemRead(addr);
            }
        }
        for (uint32_t i = 0; i < len; i++) {
            const uint32_t offset = oout + l * (pitch >> 16) + i * inc_out;
            if (!from_vram)
                vram_.write8(offset, scratch_[i]);
            else {
                uint32_t addr;
                bool     in_vram;
                if (!dmaTranslate(dma, offset, true, addr, in_vram))
                    return;
                if (in_vram)
                    vram_.write8(addr, scratch_[i]);
                else
                    host_.systemWrite(addr, scratch_[i]);
            }
        }
    }
    const uint32_t buffer_notify = reg(PGRAPH_CTX_SWITCH_C) & 0xffffu;
    chargeWork(0, uint64_t(len) * lines * (((dma.flags >> 24) & 3u) < 2 ? 2 : 1),
               PGRAPH_STATUS_M2MF | PGRAPH_STATUS_DMA);
    notifyCompletion(buffer_notify ? buffer_notify : reg(PGRAPH_NOTIFY) & 0xffffu, 0,
                     reg(PGRAPH_DMA_OFFSET + 0x20) & 1u);
}

bool
Pgraph::method2D(uint32_t c, uint32_t mthd, uint32_t data)
{
    switch (c) {
        case CLASS_RECT:
        case CLASS_POINT:
        case CLASS_LINE:
        case CLASS_LIN:
        case CLASS_TRI:
            return methodSolid(c, mthd, data);
        case CLASS_BLIT:
        case CLASS_IFC:
        case CLASS_BITMAP:
        case CLASS_SIFC:
            return methodImage(c, mthd, data);
        default:
            return methodMemory(c, mthd, data);
    }
}

bool
Pgraph::methodSolid(uint32_t c, uint32_t mthd, uint32_t data)
{
    const auto color = [this](uint32_t v) {
        reg(PGRAPH_MISC32_0) = v;
        setValid(VALID_COLOR);
    };
    const auto first = [this]() {
        reg(PGRAPH_VALID) &= ~0xFFFFu;
        reg(PGRAPH_VALID) |= VALID_FIRST;
        reg(PGRAPH_XY_MISC_0) &= 0x0FFFFFFFu;
        poly_count_ = 0;
    };
    const bool poly_line = mthd >= 0x500 && mthd < 0x680;

    if (mthd == 0x304) {
        color(data);
        return true;
    }

    if (c == CLASS_RECT) {
        if (mthd < 0x400 || mthd >= 0x480)
            return false;
        if (!(mthd & 4u)) {
            setVertex(0, S16(data), S16(data >> 16));
            setValid(0x101);
            return true;
        }
        const Point   p  = vertex(0);
        const int32_t x1 = SatAdd(p.x, (int32_t) (data & 0xFFFFu)), y1 = SatAdd(p.y, (int32_t) (data >> 16));
        setVertex(1, x1, y1);
        setValid(0x202);
        if (prepDraw(0x10203, false, 0x20FFFF))
            fillRect(p.x, p.y, x1, y1, clipBounds(false));
        return true;
    }

    if (c == CLASS_POINT) {
        bool draw = false;
        if (mthd >= 0x400 && mthd < 0x480) {
            setVertex(0, S16(data), S16(data >> 16));
            setValid(0x101);
            draw = true;
        } else if (mthd >= 0x480 && mthd < 0x500) {
            Point p = vertex(0);
            if (mthd & 4u)
                p.y = (int32_t) data;
            else
                p.x = (int32_t) data;
            setVertex(0, p.x, p.y);
            setValid((mthd & 4u) ? 0x100 : 0x1);
            draw = (mthd & 4u) != 0;
        } else if (mthd >= 0x500 && mthd < 0x580) {
            if (!(mthd & 4u))
                color(data);
            else {
                setVertex(0, S16(data), S16(data >> 16));
                setValid(0x101);
                draw = true;
            }
        } else
            return false;
        if (draw && prepDraw(0x010101, false, 0x20FFFF)) {
            const Point p = vertex(0);
            charge2D(1);
            plot(p.x, p.y, expandColor(reg(PGRAPH_MISC32_0)), clipBounds(false));
        }
        return true;
    }

    if (c == CLASS_LINE || c == CLASS_LIN) {
        const bool lin = c == CLASS_LIN;
        if (mthd >= 0x400 && mthd < 0x480) {
            if (!(mthd & 4u)) {
                first();
                setVertex(0, S16(data), S16(data >> 16));
                setValid(0x101);
                return true;
            }
            setVertex(1, S16(data), S16(data >> 16));
            setValid(0x202);
            if (prepDraw(0x210303, false, 0x0F0F))
                drawLine(vertex(0), vertex(1), lin, clipBounds(false));
            return true;
        }
        if (mthd >= 0x480 && mthd < 0x500) {
            const unsigned int which = (mthd >> 2) & 3u;
            if (which == 0)
                first();
            const unsigned int slot = which >> 1;
            Point              p    = vertex(slot);
            if (which & 1u)
                p.y = (int32_t) data;
            else
                p.x = (int32_t) data;
            setVertex(slot, p.x, p.y);
            setValid((which & 1u) ? (0x100u << slot) : (1u << slot));
            if (which == 3 && prepDraw(0x210303, false, 0x0F0F))
                drawLine(vertex(0), vertex(1), lin, clipBounds(false));
            return true;
        }
        if (!poly_line)
            return false;
        Point p;
        if (mthd < 0x580)
            p = { S16(data), S16(data >> 16) };
        else if (mthd < 0x600) {
            p = vertex(poly_count_ ? 1 : 0);
            if (mthd & 4u)
                p.y = (int32_t) data;
            else {
                p.x = (int32_t) data;
                setVertex(poly_count_ ? 1 : 0, p.x, p.y);
                return true;
            }
        } else {
            if (!(mthd & 4u)) {
                color(data);
                return true;
            }
            p = { S16(data), S16(data >> 16) };
        }
        if (poly_count_ == 0) {
            setVertex(0, p.x, p.y);
            setValid(0x1010 | VALID_FIRST);
            poly_count_ = 1;
            return true;
        }
        setVertex(1, p.x, p.y);
        setValid(0x2020);
        if (prepDraw(0x213030, false, 0x2020))
            drawLine(vertex(0), vertex(1), lin, clipBounds(false));
        setVertex(0, p.x, p.y);
        poly_count_++;
        return true;
    }

    /* CLASS_TRI */
    const auto draw_tri = [this](uint32_t required, uint32_t clear) {
        if (prepDraw(required, false, clear))
            drawTriangle(vertex(0), vertex(1), vertex(2), clipBounds(false));
    };
    if (mthd >= 0x310 && mthd < 0x31C) {
        const unsigned int slot = (mthd - 0x310) / 4;
        if (slot == 0)
            first();
        setVertex(slot, S16(data), S16(data >> 16));
        setValid(0x101u << slot);
        if (slot == 2)
            draw_tri(0x210707, 0x0F0F);
        return true;
    }
    if (mthd >= 0x320 && mthd < 0x338) {
        const unsigned int slot = (mthd - 0x320) / 8;
        const bool         is_y = (mthd & 4u) != 0;
        if (slot == 0 && !is_y)
            first();
        Point p = vertex(slot);
        if (is_y)
            p.y = (int32_t) data;
        else
            p.x = (int32_t) data;
        setVertex(slot, p.x, p.y);
        setValid(is_y ? (0x100u << slot) : (1u << slot));
        if (slot == 2 && is_y)
            draw_tri(0x210707, 0x0F0F);
        return true;
    }
    if (mthd >= 0x500 && mthd < 0x580) {
        const unsigned int k = (mthd >> 2) & 3u;
        if (k == 0) {
            color(data);
            return true;
        }
        if (k == 1)
            first();
        setVertex(k - 1, S16(data), S16(data >> 16));
        setValid(0x101u << (k - 1));
        if (k == 3)
            draw_tri(0x210707, 0x0F0F);
        return true;
    }
    Point p;
    if (mthd >= 0x400 && mthd < 0x480)
        p = { S16(data), S16(data >> 16) };
    else if (mthd >= 0x480 && mthd < 0x500) {
        p = vertex(poly_count_ % 3);
        if (!(mthd & 4u)) {
            setVertex(poly_count_ % 3, (int32_t) data, p.y);
            return true;
        }
        p.y = (int32_t) data;
    } else if (mthd >= 0x580 && mthd < 0x600) {
        if (!(mthd & 4u)) {
            color(data);
            return true;
        }
        p = { S16(data), S16(data >> 16) };
    } else
        return false;
    /* mesh: every vertex after the second replaces the oldest and draws */
    const unsigned int slot = poly_count_ % 3;
    if (poly_count_ == 0)
        setValid(VALID_FIRST);
    setVertex(slot, p.x, p.y);
    setValid(0x1010u << slot);
    if (++poly_count_ >= 3)
        draw_tri(0x217070, 0);
    return true;
}

bool
Pgraph::methodGdi(uint32_t mthd, uint32_t data)
{
    if (mthd == 0x3FC || mthd == 0x7FC) {
        reg(PGRAPH_MISC32_0) = data;
        setValid(VALID_COLOR);
        return true;
    }
    if (mthd >= 0x400 && mthd < 0x600) {
        /* type A: unclipped rectangles, X and W in the high half */
        if (!(mthd & 4u)) {
            setVertex(0, S16(data >> 16), S16(data));
            setValid(0x101);
            return true;
        }
        const Point   p  = vertex(0);
        const int32_t x1 = SatAdd(p.x, (int32_t) (data >> 16)), y1 = SatAdd(p.y, (int32_t) (data & 0xFFFFu));
        setVertex(1, x1, y1);
        setValid(0x202);
        if (prepDraw(0x10203, true, 0x303 | VALID_FIRST))
            fillRect(p.x, p.y, x1, y1, clipBounds(true));
        return true;
    }
    if (mthd == 0x7F4 || mthd == 0x7F8 || mthd == 0xBEC || mthd == 0xBF0 || mthd == 0xFE8 || mthd == 0xFEC || mthd == 0x13E4 || mthd == 0x13E8) {
        const bool top_left = mthd == 0x7F4 || mthd == 0xBEC || mthd == 0xFE8 || mthd == 0x13E4;
        setClip(1, top_left ? 0 : 1, data);
        return true;
    }
    if (mthd >= 0x800 && mthd < 0xA00) {
        /* type B: rectangles from two corners, clipped */
        if (!(mthd & 4u)) {
            setVertex(0, S16(data), S16(data >> 16));
            setValid(0x101);
            return true;
        }
        setVertex(1, S16(data), S16(data >> 16));
        setValid(0x202);
        if (prepDraw(0x10203 | VALID_OCLIP, false, 0x303 | VALID_FIRST)) {
            const Point p = vertex(0), q = vertex(1);
            fillRect(p.x, p.y, q.x, q.y, clipBounds(false));
        }
        return true;
    }
    switch (mthd) {
        case 0xBF4:
        case 0xFF0:
        case 0x13F0:
            reg(PGRAPH_MISC32_1) = data;
            return true;
        case 0x13EC:
            {
                const Color k              = expandColor(data);
                color0_raw_                = data;
                reg(PGRAPH_BITMAP_COLOR_0) = ((k.a != 0) ? 1u << 30 : 0u) | (k.r << 20) | (k.g << 10) | k.b;
                setValid(1u << 17);
                return true;
            }
        case 0xBF8:
            image_.w_in = image_.w_out = (int) (data & 0xFFFFu);
            image_.h_in = image_.h_out = (int) (data >> 16);
            return true;
        case 0xFF4:
        case 0x13F4:
            image_.w_in = (int) (data & 0xFFFFu);
            image_.h_in = (int) (data >> 16);
            return true;
        case 0xFF8:
        case 0x13F8:
            image_.w_out = (int) (data & 0xFFFFu);
            image_.h_out = (int) (data >> 16);
            return true;
        case 0xBFC:
        case 0xFFC:
        case 0x13FC:
            {
                image_.x = S16(data);
                image_.y = S16(data >> 16);
                setVertex(4, image_.x, image_.y);
                const uint32_t in  = ((uint32_t) image_.h_in << 16) | ((uint32_t) image_.w_in & 0xFFFFu);
                const uint32_t out = ((uint32_t) image_.h_out << 16) | ((uint32_t) image_.w_out & 0xFFFFu);
                if (prepDraw(0, false, 0))
                    startImage(mthd == 0x13FC ? ImageKind::MonoOpaque : ImageKind::MonoTransparent, in, out, false);
                else
                    image_.kind = ImageKind::None;
                return true;
            }
        default:
            break;
    }
    if ((mthd >= 0xC00 && mthd < 0xE00) || (mthd >= 0x1000 && mthd < 0x1200) || (mthd >= 0x1400 && mthd < 0x1600)) {
        if (image_.kind != ImageKind::None)
            flush3D();
        imageData(data);
        return true;
    }
    return false;
}

bool
Pgraph::methodImage(uint32_t c, uint32_t mthd, uint32_t data)
{
    if (c == CLASS_BLIT) {
        switch (mthd) {
            case 0x300:
                setVertex(0, S16(data), S16(data >> 16));
                setValid(0x1);
                return true;
            case 0x304:
                setVertex(1, S16(data), S16(data >> 16));
                setValid(0x2);
                return true;
            case 0x308:
                reg(PGRAPH_VTX_X + 4 * 2) = data;
                if (prepDraw(0x3, false, 0x20FFFF))
                    blit();
                return true;
            default:
                return false;
        }
    }

    if (c == CLASS_IFC || c == CLASS_BITMAP) {
        const uint32_t point = c == CLASS_IFC ? 0x304 : 0x310;
        if (mthd == point) {
            image_.x = S16(data);
            image_.y = S16(data >> 16);
            setVertex(4, image_.x, image_.y);
            return true;
        }
        if (mthd == point + 4) {
            image_.w_out = (int) (data & 0xFFFFu);
            image_.h_out = (int) (data >> 16);
            return true;
        }
        if (mthd == point + 8) {
            const uint32_t out = ((uint32_t) image_.h_out << 16) | ((uint32_t) image_.w_out & 0xFFFFu);
            if (prepDraw(0, false, 0))
                startImage(c == CLASS_IFC ? ImageKind::Color : ImageKind::MonoOpaque, data, out, false);
            return true;
        }
        if (c == CLASS_BITMAP && mthd == 0x308) {
            const Color k              = expandColor(data);
            color0_raw_                = data;
            reg(PGRAPH_BITMAP_COLOR_0) = ((k.a != 0) ? 1u << 30 : 0u) | (k.r << 20) | (k.g << 10) | k.b;
            setValid(1u << 17);
            return true;
        }
        if (c == CLASS_BITMAP && mthd == 0x30C) {
            reg(PGRAPH_MISC32_1) = data;
            return true;
        }
        if (mthd >= 0x400 && mthd < (c == CLASS_IFC ? 0x2000u : 0x480u)) {
            imageData(data);
            return true;
        }
        return false;
    }

    /* CLASS_SIFC */
    switch (mthd) {
        case 0x304:
            image_.w_in = image_.w_out = (int) (data & 0xFFFFu);
            image_.h_in = image_.h_out = (int) (data >> 16);
            return true;
        case 0x308:
            image_.dxdu = (int32_t) data;
            return true;
        case 0x30C:
            image_.dydv = (int32_t) data;
            return true;
        case 0x310:
            setClip(1, 0, data);
            return true;
        case 0x314:
            setClip(1, 2, data);
            return true;
        case 0x318:
            {
                image_.fx           = S16(data);
                image_.fy           = S16(data >> 16);
                const uint32_t in   = ((uint32_t) image_.h_in << 16) | ((uint32_t) image_.w_in & 0xFFFFu);
                const int32_t  dxdu = image_.dxdu, dydv = image_.dydv, fx = image_.fx, fy = image_.fy;
                if (prepDraw(0, false, 0)) {
                    startImage(ImageKind::Stretched, in, in, false);
                    image_.dxdu = dxdu;
                    image_.dydv = dydv;
                    image_.fx   = fx;
                    image_.fy   = fy;
                }
                return true;
            }
        default:
            if (mthd >= 0x400 && mthd < 0x2000) {
                imageData(data);
                return true;
            }
            return false;
    }
}

bool
Pgraph::methodMemory(uint32_t c, uint32_t mthd, uint32_t data)
{
    if (c == CLASS_M2MF) {
        switch (mthd) {
            case 0x30C:
                reg(PGRAPH_DMA_OFFSET) = data;
                break;
            case 0x310:
                reg(PGRAPH_DMA_OFFSET + 0x10) = data;
                break;
            case 0x314:
                reg(PGRAPH_DMA_PITCH) = (reg(PGRAPH_DMA_PITCH) & 0xFFFF0000u) | (data & 0xFFFFu);
                break;
            case 0x318:
                reg(PGRAPH_DMA_PITCH) = (reg(PGRAPH_DMA_PITCH) & 0xFFFFu) | (data << 16);
                break;
            case 0x31C:
                reg(PGRAPH_MISC24_0) = data & 0xFFFFFFu;
                break;
            case 0x320:
                reg(PGRAPH_M2MF_LINE_COUNT) = data & 0x7FFu;
                break;
            case 0x324:
                reg(PGRAPH_M2MF_FORMAT) = data & 0x707u;
                break;
            case 0x328:
                reg(PGRAPH_DMA_OFFSET + 0x20) = data;
                setValid(1u << 7);
                if (prepDraw(0xFF, false, 0))
                    memoryToMemory();
                return true;
            default:
                return false;
        }
        setValid(1u << ((mthd - 0x30C) / 4));
        return true;
    }

    if (c == CLASS_ITM) {
        switch (mthd) {
            case 0x308:
                xfer_.itm_point = data;
                return true;
            case 0x30C:
                xfer_.itm_size = data;
                return true;
            case 0x310:
                xfer_.itm_pitch = data & 0x1FFFu;
                return true;
            case 0x314:
                reg(PGRAPH_DMA_OFFSET) = data;
                if (prepDraw(0, false, 0))
                    imageToMemory();
                return true;
            default:
                return false;
        }
    }

    if (c != CLASS_SIFM)
        return false;
    const bool yuv = (ctx() & 7u) == 7u;
    switch (mthd) {
        case 0x308:
            setClip(1, 0, data);
            return true;
        case 0x30C:
            setClip(1, 2, data);
            return true;
        case 0x310:
            xfer_.out_point = data;
            return true;
        case 0x314:
            xfer_.out_size = data;
            return true;
        case 0x318:
            xfer_.du_dx = data;
            return true;
        case 0x31C:
            xfer_.dv_dy = data;
            return true;
        case 0x400:
            xfer_.src_size = data;
            return true;
        case 0x404:
            xfer_.src_pitch = data & 0x1FFFu;
            return true;
        case 0x408:
            xfer_.src_offset[0] = data;
            return true;
        case 0x40C:
            if (yuv) {
                xfer_.src_offset[1] = data;
                return true;
            }
            xfer_.src_point = data;
            if (prepDraw(VALID_OCLIP, false, 0))
                scaledFromMemory();
            return true;
        case 0x410:
            if (!yuv)
                return false;
            xfer_.src_offset[2] = data;
            return true;
        case 0x414:
            if (!yuv)
                return false;
            xfer_.src_point = data;
            if (prepDraw(VALID_OCLIP, false, 0))
                scaledFromMemory();
            return true;
        default:
            return false;
    }
}

} // namespace Nv3
