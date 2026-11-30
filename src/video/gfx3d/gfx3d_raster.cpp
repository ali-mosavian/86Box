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

/* Span shading (the per-pixel pipeline) and vertex triangle setup. */

#include <math.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "gfx3d_cpp_internal.h"

namespace Gfx3D
{

const uint8_t kBayer4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

void FillMemory(const Memory& mem, const Fill& fill)
{
    if(fill.right <= fill.left || fill.bottom <= fill.top)
        return;
    const size_t         row_bytes = (size_t)(fill.right - fill.left) * fill.bytes;
    std::vector<uint8_t> row(row_bytes);
    for(size_t i = 0; i < row_bytes; i++)
        row[i] = (uint8_t)(fill.value >> (8 * (i % fill.bytes)));
    for(int y = fill.top; y < fill.bottom; y++)
    {
        const uint64_t begin = fill.offset + (uint64_t)y * fill.pitch + (uint64_t)fill.left * fill.bytes;
        const uint64_t end   = std::min<uint64_t>(begin + row_bytes, mem.size);
        if(begin < end)
            ForEachMemorySpan(mem, begin, end, [&](uint8_t* backing, uint32_t offset, uint32_t count)
            {
                memcpy(backing, row.data() + offset, count);
                return true;
            });
    }
}

bool TextureHasAlpha(PixelFormat format)
{
    switch(format)
    {
    case PixelFormat::ARGB1555:
    case PixelFormat::ARGB4444:
    case PixelFormat::ARGB8888:
    case PixelFormat::AYUV8888:
    case PixelFormat::AI44:
    case PixelFormat::A8:
    case PixelFormat::CI4:
    case PixelFormat::CI8:
        return true;
    default:
        return false;
    }
}

bool DitherBits(PixelFormat format, unsigned int& r, unsigned int& g, unsigned int& b)
{
    switch(format)
    {
    case PixelFormat::RGB565:
        r = 5;
        g = 6;
        b = 5;
        return true;
    case PixelFormat::ARGB1555:
    case PixelFormat::XRGB1555:
        r = g = b = 5;
        return true;
    case PixelFormat::ARGB4444:
        r = g = b = 4;
        return true;
    case PixelFormat::RGB332:
        r = 3;
        g = 3;
        b = 2;
        return true;
    default:
        return false;
    }
}

namespace
{

inline int Clamp255(float v)
{
    return (v <= 0.0f) ? 0 : ((v >= 255.0f) ? 255 : (int)v);
}

inline uint32_t Channel(uint32_t argb, unsigned int shift)
{
    return (argb >> shift) & 0xFFu;
}

inline uint32_t Mul8(uint32_t a, uint32_t b)
{
    return (a * b + 127u) / 255u;
}

/* Blend factor for one channel; src and dst are ARGB8888. */
uint32_t Factor(BlendFactor f, uint32_t src, uint32_t dst, unsigned int shift)
{
    const uint32_t sa = src >> 24u, da = dst >> 24u;
    switch(f)
    {
    case BlendFactor::Zero:
        return 0;
    case BlendFactor::One:
        return 255;
    case BlendFactor::SrcColor:
        return Channel(src, shift);
    case BlendFactor::InvSrcColor:
        return 255u - Channel(src, shift);
    case BlendFactor::SrcAlpha:
        return sa;
    case BlendFactor::InvSrcAlpha:
        return 255u - sa;
    case BlendFactor::DstAlpha:
        return da;
    case BlendFactor::InvDstAlpha:
        return 255u - da;
    case BlendFactor::DstColor:
        return Channel(dst, shift);
    case BlendFactor::InvDstColor:
        return 255u - Channel(dst, shift);
    case BlendFactor::SrcAlphaSaturate:
        return (shift == 24u) ? 255u : std::min(sa, 255u - da);
    default:
        return 255;
    }
}

uint32_t Blend(const State& st, uint32_t src, uint32_t dst)
{
    uint32_t out = 0;
    for(unsigned int sh = 0; sh < 32; sh += 8)
    {
        const uint32_t v = Mul8(Channel(src, sh), Factor(st.blend_src, src, dst, sh)) +
                           Mul8(Channel(dst, sh), Factor(st.blend_dst, src, dst, sh));
        out |= std::min(v, 255u) << sh;
    }
    return out;
}

/* Ordered dither towards the precision of a 15/16-bit destination. */
uint32_t Dither(PixelFormat format, uint32_t argb, int x, int y)
{
    unsigned int rbits, gbits, bbits;
    if(!DitherBits(format, rbits, gbits, bbits))
        return argb;
    const uint32_t d   = kBayer4[y & 3][x & 3];
    const auto     add = [d](uint32_t c, unsigned int bits)
    {
        return std::min(c + ((d * (256u >> bits)) >> 4u), 255u);
    };
    return (argb & 0xFF000000u) | (add(Channel(argb, 16), rbits) << 16u) | (add(Channel(argb, 8), gbits) << 8u) |
           add(Channel(argb, 0), bbits);
}

uint32_t CombineTexture(TextureFunction fn, uint32_t tex, uint32_t diffuse, bool tex_has_alpha)
{
    const uint32_t ta = tex >> 24u, da = diffuse >> 24u;
    uint32_t       a, rgb[3];
    for(unsigned int i = 0; i < 3; i++)
    {
        const unsigned int sh = 16u - 8u * i;
        const uint32_t     tc = Channel(tex, sh), dc = Channel(diffuse, sh);
        switch(fn)
        {
        case TextureFunction::Replace:
        case TextureFunction::Decal:
            rgb[i] = tc;
            break;
        case TextureFunction::DecalAlpha:
            rgb[i] = (dc * (255u - ta) + tc * ta + 127u) / 255u;
            break;
        case TextureFunction::Add:
            rgb[i] = std::min(tc + dc, 255u);
            break;
        default:
            rgb[i] = Mul8(tc, dc);
            break;
        }
    }
    switch(fn)
    {
    case TextureFunction::Replace:
        a = ta;
        break;
    case TextureFunction::Decal:
    case TextureFunction::DecalAlpha:
        a = da;
        break;
    case TextureFunction::Modulate:
        a = tex_has_alpha ? ta : da;
        break;
    default:
        a = Mul8(ta, da);
        break;
    }
    return (a << 24u) | (rgb[0] << 16u) | (rgb[1] << 8u) | rgb[2];
}

inline void Step(Attributes& a, const Attributes& d, float n)
{
    a.z += d.z * n;
    a.w += d.w * n;
    a.r += d.r * n;
    a.g += d.g * n;
    a.b += d.b * n;
    a.a += d.a * n;
    a.sr += d.sr * n;
    a.sg += d.sg * n;
    a.sb += d.sb * n;
    a.fog += d.fog * n;
    a.s += d.s * n;
    a.t += d.t * n;
    a.s1 += d.s1 * n;
    a.t1 += d.t1 * n;
}

/* log2 of the texel footprint of one pixel, from the screen-space derivatives of the coordinates. */
float TextureLod(const Texture& texture, bool perspective, const Attributes& p,
                 const Attributes& dx, const Attributes& dy, float s, float t, bool second)
{
    float dsdx = second ? dx.s1 : dx.s, dtdx = second ? dx.t1 : dx.t;
    float dsdy = second ? dy.s1 : dy.s, dtdy = second ? dy.t1 : dy.t;
    if(perspective && p.w != 0.0f)
    {
        const float iw = 1.0f / p.w;
        dsdx = (dsdx - s * dx.w) * iw;
        dtdx = (dtdx - t * dx.w) * iw;
        dsdy = (dsdy - s * dy.w) * iw;
        dtdy = (dtdy - t * dy.w) * iw;
    }
    const float tw = (float)(1u << texture.log2_width), th = (float)(1u << texture.log2_height);
    dsdx *= tw;
    dsdy *= tw;
    dtdx *= th;
    dtdy *= th;
    const float rho2 = std::max(dsdx * dsdx + dtdx * dtdx, dsdy * dsdy + dtdy * dtdy);
    return (rho2 > 0.0f) ? 0.5f * log2f(rho2) : -16.0f;
}

uint32_t SampleSpanTexture(const Memory& mem, const State& st, const Attributes& p,
                           const Attributes& dx, const Attributes& dy, bool second, bool& keyed)
{
    const Texture& texture = second ? st.second_texture : st.texture;
    float s = second ? p.s1 : p.s, t = second ? p.t1 : p.t;
    if(st.perspective && p.w != 0.0f)
    {
        s /= p.w;
        t /= p.w;
    }
    const bool needs_lod = !texture.fixed_lod && (texture.mip_filter != MipFilter::None ||
                                                 texture.min_filter != texture.mag_filter);
    const float lod = needs_lod ? TextureLod(texture, st.perspective, p, dx, dy, s, t, second) : 0.0f;
    return SampleTexture(texture.memory ? *texture.memory : mem, texture, s, t, lod, keyed);
}

struct CombinerOperand
{
    unsigned source;
    bool alpha;
    uint32_t invert;
};

struct CombinerEquation
{
    CombinerOperand operands[4];
    int bias, scale;
};

CombinerEquation DecodeEquation(uint32_t control)
{
    CombinerEquation equation;
    for(unsigned i = 0; i < 4; i++)
    {
        const unsigned operand = (control >> (i * 8)) & (i == 3 ? 31 : 255);
        const unsigned source = operand >> 2;
        equation.operands[i] = {source < 7 ? source : 0, (operand & 2) != 0,
                                (operand & 1) ? 0xffffffffu : 0u};
    }
    const unsigned operation = control >> 29;
    equation.bias = (operation == 4 || operation == 7) ? -128 : 0;
    equation.scale = operation == 3 ? 4 : (operation == 2 || operation == 7 ? 2 : 1);
    return equation;
}

uint32_t SelectColor(const CombinerOperand& operand, const uint32_t (&sources)[7])
{
    const uint32_t value = sources[operand.source] ^ operand.invert;
    return operand.alpha ? (value >> 24) * 0x01010101u : value;
}

unsigned CombineComponent(const CombinerEquation& equation, unsigned a, unsigned b, unsigned c, unsigned d)
{
    const int sum = (a * b + c * d + 127u) / 255u;
    return std::max(0, std::min(255, (sum + equation.bias) * equation.scale));
}

struct TextureCombiner
{
    CombinerEquation color[2], alpha[2];

    explicit TextureCombiner(const State& st)
    {
        if(st.texture_combiner)
        {
            for(unsigned stage = 0; stage < 2; stage++)
            {
                color[stage] = DecodeEquation(st.combine_color[stage]);
                alpha[stage] = DecodeEquation(st.combine_alpha[stage]);
            }
        }
    }

    uint32_t Evaluate(uint32_t constant, uint32_t primary, uint32_t tex0, uint32_t tex1) const
    {
        uint32_t sources[7] = {0, 0, constant, primary, primary, tex0, tex1};
        for(unsigned stage = 0; stage < 2; stage++)
        {
            const CombinerEquation& ac = alpha[stage];
            const CombinerEquation& cc = color[stage];
            unsigned a[4];
            uint32_t rgb[4];
            for(unsigned i = 0; i < 4; i++)
            {
                a[i] = (sources[ac.operands[i].source] ^ ac.operands[i].invert) >> 24;
                rgb[i] = SelectColor(cc.operands[i], sources);
            }
            sources[4] = (CombineComponent(ac, a[0], a[1], a[2], a[3]) << 24) |
                         (CombineComponent(cc, Channel(rgb[0], 16), Channel(rgb[1], 16),
                                           Channel(rgb[2], 16), Channel(rgb[3], 16)) << 16) |
                         (CombineComponent(cc, Channel(rgb[0], 8), Channel(rgb[1], 8),
                                           Channel(rgb[2], 8), Channel(rgb[3], 8)) << 8) |
                          CombineComponent(cc, Channel(rgb[0], 0), Channel(rgb[1], 0),
                                           Channel(rgb[2], 0), Channel(rgb[3], 0));
        }
        return sources[4];
    }
};

static uint8_t ApplyStencil(StencilOp op, uint8_t previous, uint8_t ref)
{
    switch(op)
    {
    case StencilOp::Zero:          return 0;
    case StencilOp::Replace:       return ref;
    case StencilOp::Increment:     return std::min(previous + 1, 255);
    case StencilOp::Decrement:     return std::max(previous - 1, 0);
    case StencilOp::Invert:        return ~previous;
    case StencilOp::IncrementWrap: return previous + 1;
    case StencilOp::DecrementWrap: return previous - 1;
    default:                       return previous;
    }
}

void ShadeSpanPrepared(const Memory& mem, const State& st, const TextureCombiner& combiner, int y, int x0, int x1,
                       const Attributes& start, const Attributes& dx, const Attributes& dy)
{
    if(y < st.clip_top || y >= st.clip_bottom)
        return;
    const int xs = std::max(x0, st.clip_left), xe = std::min(x1, st.clip_right);
    if(xs >= xe)
        return;

    const unsigned int cbpp      = BytesPerPixel(st.color_format);
    const unsigned int zbytes    = (st.depth_bits == 16) ? 2u : 4u;
    const uint32_t     zmax      = (st.depth_bits >= 32) ? 0xFFFFFFFFu : ((1u << st.depth_bits) - 1u);
    const bool         tex_alpha = TextureHasAlpha(st.texture.format);

    Attributes p = start;
    if(xs != x0)
        Step(p, dx, (float)(xs - x0));

    for(int x = xs; x < xe; x++, Step(p, dx, 1.0f))
    {
        const uint32_t zaddr = st.depth_offset + (uint32_t)y * st.depth_pitch + (uint32_t)x * zbytes;
        const float    zc    = std::min(std::max(p.z, 0.0f), 1.0f);
        const uint32_t z     = (uint32_t)((double)zc * zmax);
        const bool read_depth = st.depth_test || st.stencil.enabled;
        const uint32_t packed_depth = read_depth ? ReadMem(mem, zaddr, zbytes) : 0;
        const bool depth_pass = !st.depth_test || CompareValues(st.depth_func, z, (packed_depth >> st.depth_shift) & zmax);
        if(!depth_pass && !st.stencil.enabled)
            continue;

        const Attributes& c     = st.gouraud ? p : start;
        uint32_t          color = ((uint32_t)Clamp255(c.a) << 24u) | ((uint32_t)Clamp255(c.r) << 16u) |
                         ((uint32_t)Clamp255(c.g) << 8u) | (uint32_t)Clamp255(c.b);

        if(st.register_combiner.enabled)
        {
            bool keyed = false;
            const uint32_t tex0 = st.textured ? SampleSpanTexture(mem, st, p, dx, dy, false, keyed) : 0;
            const uint32_t tex1 = st.second_textured ? SampleSpanTexture(mem, st, p, dx, dy, true, keyed) : 0;
            const uint32_t secondary = (uint32_t(Clamp255(c.sr)) << 16) |
                                       (uint32_t(Clamp255(c.sg)) << 8) | uint32_t(Clamp255(c.sb));
            const uint32_t fog = (uint32_t(Clamp255(p.fog * 255)) << 24) | (st.fog_color & 0xffffff);
            color = EvaluateRegisterCombiner(st.register_combiner, color, secondary, fog, tex0, tex1);
        }
        else if(st.texture_combiner)
        {
            bool keyed = false;
            const uint32_t tex0 = st.textured ? SampleSpanTexture(mem, st, p, dx, dy, false, keyed) : 0;
            const uint32_t tex1 = st.second_textured ? SampleSpanTexture(mem, st, p, dx, dy, true, keyed) : 0;
            color = combiner.Evaluate(st.combine_constant, color, tex0, tex1);
        }
        else if(st.textured)
        {
            bool keyed = false;
            const uint32_t texel = SampleSpanTexture(mem, st, p, dx, dy, false, keyed);
            if(keyed)
                continue;
            color = CombineTexture(st.texture_function, texel, color, tex_alpha);
        }

        if(st.specular)
        {
            const uint32_t r = std::min(Channel(color, 16) + (uint32_t)Clamp255(c.sr), 255u);
            const uint32_t g = std::min(Channel(color, 8) + (uint32_t)Clamp255(c.sg), 255u);
            const uint32_t b = std::min(Channel(color, 0) + (uint32_t)Clamp255(c.sb), 255u);
            color            = (color & 0xFF000000u) | (r << 16u) | (g << 8u) | b;
        }

        if(st.alpha_test && !CompareValues(st.alpha_func, color >> 24u, st.alpha_ref))
            continue;

        if(st.stencil.enabled)
        {
            const Stencil& stencil = st.stencil;
            const uint8_t previous = packed_depth;
            const bool stencil_pass = CompareValues(stencil.func, stencil.ref & stencil.read_mask,
                                                    previous & stencil.read_mask);
            const StencilOp op = !stencil_pass ? stencil.fail : (depth_pass ? stencil.pass : stencil.depth_fail);
            if(stencil.write_mask && op != StencilOp::Keep)
                WriteMem(mem, zaddr, zbytes, ApplyStencil(op, previous, stencil.ref), stencil.write_mask);
            if(!stencil_pass || !depth_pass)
                continue;
        }

        switch(st.source_color)
        {
        case SourceColor::Invert:
            color = ~color;
            break;
        case SourceColor::InvertAlpha:
            color ^= 0xff000000u;
            break;
        case SourceColor::Opaque:
            color |= 0xff000000u;
            break;
        case SourceColor::Normal:
            break;
        }

        if(st.fog)
        {
            const uint32_t f   = (uint32_t)Clamp255(p.fog * 255.0f);
            uint32_t       out = color & 0xFF000000u;
            for(unsigned int sh = 0; sh < 24; sh += 8)
                out |= ((Channel(color, sh) * f + Channel(st.fog_color, sh) * (255u - f) + 127u) / 255u) << sh;
            color = out;
        }

        if(st.depth_write)
            WriteMem(mem, zaddr, zbytes, z << st.depth_shift, zmax << st.depth_shift);

        if(cbpp == 0)
            continue;
        const uint32_t caddr = st.color_offset + (uint32_t)y * st.color_pitch + (uint32_t)x * cbpp;
        if(st.blend)
            color = Blend(st, color, UnpackColor(st.color_format, ReadMem(mem, caddr, cbpp)));
        if(st.dither)
            color = Dither(st.color_format, color, x, y);
        WriteMem(mem, caddr, cbpp, PackColor(st.color_format, color), st.color_write_mask);
    }
}

/* Attribute plane: value(x, y) = base + dx * x + dy * y, in screen space. */
struct Planes
{
    Attributes base, dx, dy;
};

void SetupPlane(float a0, float a1, float a2, double x0, double y0, double ex1, double ey1, double ex2, double ey2,
                double inv_area, float& base, float& dx, float& dy)
{
    const double d1 = (double)a1 - a0, d2 = (double)a2 - a0;
    const double ddx = (d1 * ey2 - d2 * ey1) * inv_area;
    const double ddy = (d2 * ex1 - d1 * ex2) * inv_area;
    dx               = (float)ddx;
    dy               = (float)ddy;
    base             = (float)((double)a0 - ddx * x0 - ddy * y0);
}

Attributes Prepare(const State& st, const Attributes& a)
{
    Attributes out = a;
    if(st.perspective)
    {
        out.s *= a.w;
        out.t *= a.w;
        out.s1 *= a.w;
        out.t1 *= a.w;
    }
    return out;
}

Attributes Evaluate(const Planes& pl, float x, float y)
{
    Attributes a = pl.base;
    Step(a, pl.dx, x);
    Step(a, pl.dy, y);
    return a;
}

} // namespace

void ShadeSpan(const Memory& mem, const State& st, int y, int x0, int x1, const Attributes& start, const Attributes& dx,
               const Attributes& dy)
{
    ShadeSpanPrepared(mem, st, TextureCombiner(st), y, x0, x1, start, dx, dy);
}

void WalkTriangle(const Vertex& v0, const Vertex& v1, const Vertex& v2, int clip_top, int clip_bottom,
                  float pixel_center, const std::function<void(int y, int x0, int x1)>& span)
{
    /* sort by y for edge walking */
    const Vertex* v[3] = { &v0, &v1, &v2 };
    std::sort(v, v + 3,
              [](const Vertex* a, const Vertex* b)
              {
                  return a->y < b->y;
              });
    const double c    = pixel_center;
    const double ytop = v[0]->y, ymid = v[1]->y, ybot = v[2]->y;
    if(!(ybot > ytop) || !std::isfinite(ytop) || !std::isfinite(ybot))
        return;

    int y_first = (int)ceil(ytop - c), y_last = (int)ceil(ybot - c) - 1;
    y_first = std::max(y_first, clip_top);
    y_last  = std::min(y_last, clip_bottom - 1);

    for(int y = y_first; y <= y_last; y++)
    {
        const double sy = y + c;
        if(sy < ytop || sy >= ybot)
            continue;
        /* long edge v0-v2, short edge v0-v1 above ymid, v1-v2 below */
        const double xl = v[0]->x + (v[2]->x - v[0]->x) * (sy - ytop) / (ybot - ytop);
        double       xs;
        if(sy < ymid)
            xs = v[0]->x + (v[1]->x - v[0]->x) * (sy - ytop) / (ymid - ytop);
        else
            xs = v[1]->x + (v[2]->x - v[1]->x) * (sy - ymid) / (ybot - ymid);
        const double left = std::min(xl, xs), right = std::max(xl, xs);
        const int    x0 = (int)ceil(left - c), x1 = (int)ceil(right - c);
        if(x0 < x1)
            span(y, x0, x1);
    }
}

unsigned int DrawTriangle(const Memory& mem, const State& st, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                          float pixel_center)
{
    const double ex1 = (double)v1.x - v0.x, ey1 = (double)v1.y - v0.y;
    const double ex2 = (double)v2.x - v0.x, ey2 = (double)v2.y - v0.y;
    const double area = ex1 * ey2 - ex2 * ey1;
    if(area == 0.0 || !std::isfinite(area))
        return 0;
    const double inv_area = 1.0 / area;

    const Attributes a0 = Prepare(st, v0.attr), a1 = Prepare(st, v1.attr), a2 = Prepare(st, v2.attr);
    Planes           pl;
#define GFX3D_PLANE(field)                                                                                             \
    SetupPlane(a0.field, a1.field, a2.field, v0.x, v0.y, ex1, ey1, ex2, ey2, inv_area, pl.base.field, pl.dx.field,     \
               pl.dy.field)
    GFX3D_PLANE(z);
    GFX3D_PLANE(w);
    GFX3D_PLANE(r);
    GFX3D_PLANE(g);
    GFX3D_PLANE(b);
    GFX3D_PLANE(a);
    GFX3D_PLANE(sr);
    GFX3D_PLANE(sg);
    GFX3D_PLANE(sb);
    GFX3D_PLANE(fog);
    GFX3D_PLANE(s);
    GFX3D_PLANE(t);
    if(st.second_textured)
    {
        GFX3D_PLANE(s1);
        GFX3D_PLANE(t1);
    }
#undef GFX3D_PLANE

    if(!st.gouraud)
    {
        /* flat shading takes the colour of the first vertex */
        pl.base.r  = a0.r;
        pl.base.g  = a0.g;
        pl.base.b  = a0.b;
        pl.base.a  = a0.a;
        pl.base.sr = a0.sr;
        pl.base.sg = a0.sg;
        pl.base.sb = a0.sb;
        pl.dx.r = pl.dx.g = pl.dx.b = pl.dx.a = pl.dx.sr = pl.dx.sg = pl.dx.sb = 0.0f;
        pl.dy.r = pl.dy.g = pl.dy.b = pl.dy.a = pl.dy.sr = pl.dy.sg = pl.dy.sb = 0.0f;
    }

    const TextureCombiner combiner(st);
    unsigned int covered = 0;
    WalkTriangle(v0, v1, v2, st.clip_top, st.clip_bottom, pixel_center,
                 [&](int y, int x0, int x1)
                 {
                     const int cx0 = std::max(x0, st.clip_left), cx1 = std::min(x1, st.clip_right);
                     if(cx0 >= cx1)
                         return;
                     covered += (unsigned int)(cx1 - cx0);
                     const Attributes start = Evaluate(pl, (float)(x0 + pixel_center), (float)(y + pixel_center));
                     ShadeSpanPrepared(mem, st, combiner, y, x0, x1, start, pl.dx, pl.dy);
                 });
    return covered;
}

unsigned int DrawLine(const Memory& mem, const State& st, const Vertex& v0, const Vertex& v1, float width,
                      float pixel_center)
{
    const double dx = (double)v1.x - v0.x, dy = (double)v1.y - v0.y;
    const bool horizontal = std::abs(dx) >= std::abs(dy);
    const double major_length = horizontal ? dx : dy;
    if(!std::isfinite(major_length) || major_length == 0.0)
        return 0;

    const double major_start = horizontal ? v0.x : v0.y;
    const double major_end = horizontal ? v1.x : v1.y;
    const double minor_start = horizontal ? v0.y : v0.x;
    const double minor_length = horizontal ? dy : dx;
    const int major_min = horizontal ? st.clip_left : st.clip_top;
    const int major_max = horizontal ? st.clip_right : st.clip_bottom;
    const int minor_min = horizontal ? st.clip_top : st.clip_left;
    const int minor_max = horizontal ? st.clip_bottom : st.clip_right;
    if(major_min >= major_max || minor_min >= minor_max)
        return 0;

    // Keep the first endpoint and exclude the last so a strip shades its joins once.
    const auto pixel_bound = [&](double coordinate)
    {
        const double shifted = coordinate - pixel_center;
        const double rounded = major_length > 0 ? std::ceil(shifted) : std::floor(shifted) + 1;
        return static_cast<int>(std::clamp(rounded, (double)major_min, (double)major_max));
    };
    const int first = pixel_bound(std::min(major_start, major_end));
    const int last = pixel_bound(std::max(major_start, major_end));

    const TextureCombiner combiner(st);
    const Attributes start = Prepare(st, v0.attr);
    Attributes delta = Prepare(st, v1.attr);
    Step(delta, start, -1.0f);
    Attributes along, across;
    along.w = along.fog = across.w = across.fog = 0;
    Step(along, delta, (float)(1.0 / major_length));
    unsigned covered = 0;
    for(int major = first; major < last; major++)
    {
        const double t = ((double)major + pixel_center - major_start) / major_length;
        const double minor = minor_start + t * minor_length - pixel_center;
        const int near = (int)std::clamp(std::floor(minor - width * 0.5) + 1, (double)minor_min, (double)minor_max);
        const int far = (int)std::clamp(std::floor(minor + width * 0.5) + 1, (double)minor_min, (double)minor_max);
        Attributes at_pixel = start;
        Step(at_pixel, delta, (float)t);
        for(int lane = near; lane < far; lane++)
        {
            const int x = horizontal ? major : lane, y = horizontal ? lane : major;
            ShadeSpanPrepared(mem, st, combiner, y, x, x + 1, at_pixel,
                              horizontal ? along : across, horizontal ? across : along);
            covered++;
        }
    }
    return covered;
}

} // namespace Gfx3D
