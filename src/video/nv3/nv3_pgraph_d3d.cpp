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

/* D3D0 (Direct3D 5 TLVERTEX triangles) and ZPOINT. The method layer and the float conversions follow envytools
 * hwtest/pgraph_class_d3d0.cc and nvhw/pgraph_d3d_nv3.c; ZPOINT pixels are the hardware-verified envytools model.
 * Nothing documents the triangle pipeline itself: triangles go through gfx3d with the D3D0 state mapped onto it. */

#include <string.h>

#include <algorithm>
#include <cmath>

#include "nv3_pgraph.h"
#include "../gfx3d_cpp/gfx3d.h"

namespace Nv3 {

namespace {

    const uint32_t VALID_TLV_ALL   = 0x7Fu << 16;
    const uint32_t VALID_D3D_STATE = 0x1Fu << 23;

    uint32_t ConvertXY(uint32_t val)
    {
        const int  e  = (int) ((val >> 23) & 0xFFu);
        const bool s  = (val >> 31) != 0;
        uint32_t   tv = (val & 0x7FFFFFu) | (1u << 23);
        if (e > 0x7F + 10)
            tv = 0x7FFFu + (s ? 1u : 0u);
        else if (e < 0x7F - 4)
            tv = 0;
        else {
            tv >>= 0x7F + 10 - e + 24 - 15;
            if (s)
                tv = (uint32_t) -(int32_t) tv;
        }
        return tv & 0xFFFFu;
    }

    uint32_t ConvertZ(uint32_t val)
    {
        const int  e  = (int) ((val >> 23) & 0xFFu);
        const bool s  = (val >> 31) != 0;
        uint32_t   tv = (val & 0x7FFFFFu) | (1u << 23);
        if (s)
            tv = 0;
        else if (e > 0x7F - 1)
            tv = 0xFFFFFFu;
        else if (e < 0x7F - 24)
            tv = 0;
        else
            tv >>= 0x7F - 1 - e;
        return ~tv & 0xFFFFFFu;
    }

    uint32_t ConvertUV(uint32_t val, int sz)
    {
        int        e  = (int) ((val >> 23) & 0xFFu);
        const bool s  = (val >> 31) != 0;
        uint32_t   tv = (val & 0x7FFFFFu) | (1u << 23);
        e -= 11 - sz;
        if (e > 0x7F - 1)
            tv = 0x7FFFu + (s ? 1u : 0u);
        else if (e < 0x7F - 15)
            tv = 0;
        else {
            tv >>= 0x7F - 1 - e + 24 - 15;
            if (s)
                tv = (uint32_t) -(int32_t) tv;
        }
        return tv & 0xFFFFu;
    }

    bool D3dCompare(unsigned int func, uint32_t a, uint32_t b)
    {
        switch (func) {
            case 1:
                return false;
            case 2:
                return a < b;
            case 3:
                return a == b;
            case 0:
            case 4:
                return a <= b;
            case 5:
                return a > b;
            case 6:
                return a != b;
            case 7:
                return a >= b;
            default:
                return true;
        }
    }

    Gfx3D::Compare GfxCompare(unsigned int func)
    {
        switch (func) {
            case 1:
                return Gfx3D::Compare::Never;
            case 2:
                return Gfx3D::Compare::Less;
            case 3:
                return Gfx3D::Compare::Equal;
            case 5:
                return Gfx3D::Compare::Greater;
            case 6:
                return Gfx3D::Compare::NotEqual;
            case 7:
                return Gfx3D::Compare::GreaterEqual;
            case 8:
                return Gfx3D::Compare::Always;
            default:
                return Gfx3D::Compare::LessEqual;
        }
    }

    bool WriteEnable(unsigned int func, bool zeta, bool alpha)
    {
        switch (func) {
            case 1:
                return alpha;
            case 2:
                return alpha && zeta;
            case 3:
                return zeta;
            case 4:
                return true;
            default:
                return false;
        }
    }

    uint32_t ZpointBlend(uint32_t factor, uint32_t dst, uint32_t src)
    {
        if (factor >= 0xF)
            return src;
        if (!factor)
            return dst;
        return (dst * (0x10u - factor) + src * factor) >> 4;
    }

    Gfx3D::Wrap WrapMode(unsigned int mode)
    {
        switch (mode) {
            case 2:
                return Gfx3D::Wrap::Mirror;
            case 3:
                return Gfx3D::Wrap::Clamp;
            default:
                return Gfx3D::Wrap::Repeat;
        }
    }

    float FloatBits(uint32_t bits)
    {
        float f;
        memcpy(&f, &bits, sizeof(f));
        return f;
    }

} // namespace

bool
Pgraph::methodD3D(uint32_t mthd, uint32_t data)
{
    uint32_t &valid = reg(PGRAPH_VALID);
    switch (mthd) {
        case 0x304:
            reg(PGRAPH_DMA_OFFSET) = data;
            valid |= 1u << 23;
            return true;
        case 0x308:
            reg(PGRAPH_MISC32_0) = data;
            valid |= 1u << 24;
            return true;
        case 0x30C:
            reg(PGRAPH_MISC32_1) = data;
            valid |= 1u << 25;
            return true;
        case 0x310:
            reg(PGRAPH_MISC24_0) = data & 0xFFFFFFu;
            valid |= 1u << 27;
            return true;
        case 0x314:
            reg(PGRAPH_D3D0_CONFIG) = data & 0xF77FBDF3u;
            valid |= 1u << 26;
            return true;
        case 0x318:
            reg(PGRAPH_D3D0_ALPHA) = data & 0xFFFu;
            return true;
        default:
            break;
    }
    if (mthd < 0x1000)
        return false;

    const unsigned int sub = mthd & 0x1Cu;
    const unsigned int v   = reg(PGRAPH_TLV_FOG_TRI) & 0xFu;
    if (sub != 0x00 && sub != 0x1C)
        valid &= ~(1u << v);
    switch (sub) {
        case 0x00:
            reg(PGRAPH_TLV_FOG_TRI) = data;
            valid                   = (valid & ~VALID_TLV_ALL) | (1u << 16);
            break;
        case 0x04:
            reg(PGRAPH_TLV_COLOR) = (reg(PGRAPH_TLV_COLOR) & 0x80000000u) | (data & 0xFFFFFFu) | ((data >> 1) & 0x7F000000u);
            valid |= 1u << 17;
            break;
        case 0x08:
            reg(PGRAPH_TLV_XY) = (reg(PGRAPH_TLV_XY) & 0xFFFF0000u) | ConvertXY(data);
            valid |= 1u << 21;
            break;
        case 0x0C:
            reg(PGRAPH_TLV_XY) = (reg(PGRAPH_TLV_XY) & 0xFFFFu) | (ConvertXY(data) << 16);
            valid |= 1u << 20;
            break;
        case 0x10:
            {
                const uint32_t z      = ConvertZ(data);
                reg(PGRAPH_TLV_Z)     = z & 0xFFFFu;
                reg(PGRAPH_TLV_RHW)   = (reg(PGRAPH_TLV_RHW) & 0x1FFFFFFu) | (((z >> 16) & 0x7Fu) << 25);
                reg(PGRAPH_TLV_COLOR) = (reg(PGRAPH_TLV_COLOR) & 0x7FFFFFFFu) | (((z >> 23) & 1u) << 31);
                valid |= 1u << 19;
                break;
            }
        case 0x14:
            reg(PGRAPH_TLV_RHW) = (reg(PGRAPH_TLV_RHW) & 0xFE000000u) | ((data >> 6) & 0x1FFFFFFu);
            valid |= 1u << 18;
            break;
        case 0x18:
            reg(PGRAPH_TLV_UV) = (reg(PGRAPH_TLV_UV) & 0xFFFF0000u) | ConvertUV(data, (int) (reg(PGRAPH_MISC32_0) >> 28));
            valid |= 1u << 22;
            break;
        default:
            {
                reg(PGRAPH_TLV_UV)               = (reg(PGRAPH_TLV_UV) & 0xFFFFu) | (ConvertUV(data, (int) (reg(PGRAPH_MISC32_0) >> 28)) << 16);
                const uint32_t ft                = reg(PGRAPH_TLV_FOG_TRI);
                reg(PGRAPH_MISC24_1)             = ft & 0xFFFFFFu;
                reg(PGRAPH_VTX_Z + 4 * v)        = ((ft >> 24) << 16) | reg(PGRAPH_TLV_Z);
                reg(PGRAPH_VTX_X + 4 * v)        = (reg(PGRAPH_TLV_XY) & 0xFFFFu) | (reg(PGRAPH_TLV_UV) << 16);
                reg(PGRAPH_VTX_Y + 4 * v)        = (reg(PGRAPH_TLV_XY) >> 16) | (reg(PGRAPH_TLV_UV) & 0xFFFF0000u);
                reg(PGRAPH_VTX_X + 4 * (16 + v)) = reg(PGRAPH_TLV_RHW);
                reg(PGRAPH_VTX_Y + 4 * (16 + v)) = reg(PGRAPH_TLV_COLOR);
                if ((valid & VALID_TLV_ALL) == VALID_TLV_ALL) {
                    valid &= ~VALID_TLV_ALL;
                    valid |= 1u << v;
                }
                d3dTriangles();
                break;
            }
    }
    return true;
}

void
Pgraph::gatherTexture(const Dma &dma, uint32_t base, uint32_t size)
{
    scratch_.resize(size);
    const uint32_t adjustment = dma.flags & 0xfffu;
    for (uint32_t done = 0; done < size;) {
        const uint32_t offset = base + done;
        const uint32_t page_remaining = 0x1000u - ((offset + adjustment) & 0xfffu);
        uint32_t count = std::min(size - done, page_remaining);
        count = std::min<uint64_t>(count, (uint64_t(1) << 32) - offset);
        uint32_t address;
        bool in_vram;
        uint8_t *dest = scratch_.data() + done;

        if (!dmaTranslate(dma, offset, false, address, in_vram)) {
            memset(dest, 0, count);
        } else {
            count = std::min<uint64_t>(count, uint64_t(dma.limit) - offset + 1);
            if (in_vram && vram_.base && count <= vram_.size - address) {
                // Synchronize a translated page run before copying it, without touching unrelated render targets.
                flush3D(address, count);
                memcpy(dest, vram_.base + address, count);
            } else if (in_vram) {
                for (uint32_t i = 0; i < count; i++)
                    dest[i] = dmaRead8(dma, offset + i);
            } else
                host_.systemReadBlock(address, dest, count);
        }
        done += count;
    }
}

void
Pgraph::d3dTriangles()
{
    const uint32_t tri = reg(PGRAPH_MISC24_1);
    for (unsigned int t = 0; t < 2; t++) {
        unsigned int idx[3];
        for (unsigned int j = 0; j < 3; j++)
            idx[j] = (tri >> (t * 12 + j * 4)) & 0xFu;
        if (idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2])
            continue;
        const uint32_t required = (1u << idx[0]) | (1u << idx[1]) | (1u << idx[2]) | VALID_D3D_STATE;
        if (!prepDraw(required, false, 0))
            continue;

        /* triangle setup */
        const uint32_t     config   = reg(PGRAPH_D3D0_CONFIG);
        const uint32_t     tex_fmt  = reg(PGRAPH_MISC32_0);
        const unsigned int size_max = tex_fmt >> 28, size_min = (tex_fmt >> 24) & 0xFu;
        Gfx3D::Vertex      vtx[3];
        for (unsigned int j = 0; j < 3; j++) {
            const unsigned int i  = idx[j];
            const uint32_t     vx = reg(PGRAPH_VTX_X + 4 * i), vy = reg(PGRAPH_VTX_Y + 4 * i);
            const uint32_t     rhw   = reg(PGRAPH_VTX_X + 4 * (16 + i));
            const uint32_t     color = reg(PGRAPH_VTX_Y + 4 * (16 + i));
            const uint32_t     vz    = reg(PGRAPH_VTX_Z + 4 * i);
            const uint32_t     z24   = (vz & 0xFFFFu) | (((rhw >> 25) & 0x7Fu) << 16) | ((color >> 31) << 23);
            const uint32_t     a7    = (color >> 24) & 0x7Fu;
            Gfx3D::Vertex     &o     = vtx[j];
            o.x                      = (float) (int16_t) (vx & 0xFFFFu) / 16.0f;
            o.y                      = (float) (int16_t) (vy & 0xFFFFu) / 16.0f;
            // TLV registers store inverted depth. The surface comparison uses screen Z.
            o.attr.z                 = (float) (0xffffffu ^ z24) / 16777215.0f;
            o.attr.w                 = FloatBits((rhw & 0x1FFFFFFu) << 6);
            o.attr.b                 = (float) (color & 0xFFu);
            o.attr.g                 = (float) ((color >> 8) & 0xFFu);
            o.attr.r                 = (float) ((color >> 16) & 0xFFu);
            o.attr.a                 = (config & (1u << 8)) ? (float) ((a7 << 1) | (a7 >> 6)) : 255.0f;
            // The NV3 byte is fog colour coverage. Gfx3D expects vertex colour coverage.
            o.attr.fog = (float) (255u - ((vz >> 16) & 0xFFu)) / 255.0f;
            if (!(o.attr.w > 0.0f))
                o.attr.w = 1.0f;
            o.attr.s = (float) (int16_t) (vx >> 16) / 16.0f / (float) (1u << size_max);
            o.attr.t = (float) (int16_t) (vy >> 16) / 16.0f / (float) (1u << size_max);
        }

        /* culling: 1 none, 2 counter-clockwise, 3 clockwise, in screen space with y down */
        const float        cross = (vtx[1].x - vtx[0].x) * (vtx[2].y - vtx[0].y) - (vtx[2].x - vtx[0].x) * (vtx[1].y - vtx[0].y);
        const unsigned int cull  = (config >> 12) & 3u;
        if ((cull == 2 && cross < 0.0f) || (cull == 3 && cross > 0.0f))
            continue;

        Gfx3D::State       st;
        const unsigned int mask = (ctx() >> 20) & 0xFu;
        unsigned int       surf = 0;
        while (surf < 4 && !((mask >> surf) & 1u))
            surf++;
        const unsigned int zcolor = (config >> 24) & 7u, zzeta = (config >> 20) & 7u;
        const bool         zeta_enable = (ctx() >> 12) & 1u;
        st.color_offset                = surf < 4 ? reg(PGRAPH_SURF_OFFSET + 4 * surf) : 0;
        st.color_pitch                 = surf < 4 ? reg(PGRAPH_SURF_PITCH + 4 * surf) : 0;
        st.color_format                = (surf < 4 && (surfaceFormatOf(surf) & 3u) == 3u) ? Gfx3D::PixelFormat::XRGB8888
                                                                                          : Gfx3D::PixelFormat::XRGB1555;
        st.color_write_mask            = (surf < 4 && zcolor != 0) ? 0xFFFFFFFFu : 0;
        const Bounds b                 = clipBounds(false);
        st.clip_left                   = b.xmin;
        st.clip_top                    = b.ymin;
        st.clip_right                  = b.xmax;
        st.clip_bottom                 = b.ymax;

        /* the write conditions of zeta and colour are approximated by a shared depth and alpha test */
        st.depth_test   = zeta_enable && (zcolor == 2 || zcolor == 3 || zzeta == 2 || zzeta == 3);
        st.depth_write  = zeta_enable && zzeta != 0;
        st.depth_func   = GfxCompare((config >> 16) & 0xFu);
        st.depth_offset = reg(PGRAPH_SURF_OFFSET + 12);
        st.depth_pitch  = reg(PGRAPH_SURF_PITCH + 12);
        st.depth_bits   = 16;

        const uint32_t alpha = reg(PGRAPH_D3D0_ALPHA);
        st.alpha_func        = GfxCompare((alpha >> 8) & 0xFu);
        st.alpha_ref         = (uint8_t) alpha;
        st.alpha_test        = st.alpha_func != Gfx3D::Compare::Always;
        if (!st.alpha_test && (zcolor == 1 || zcolor == 2)) {
            st.alpha_test = true;
            st.alpha_func = Gfx3D::Compare::Greater;
            st.alpha_ref  = 0;
        }

        st.gouraud          = true;
        st.perspective      = true;
        st.textured         = true;
        st.texture_function = Gfx3D::TextureFunction::ModulateAlpha;
        st.source_color     = static_cast<Gfx3D::SourceColor>((config >> 10) & 3u);
        st.fog              = true;
        st.fog_color        = reg(PGRAPH_MISC24_0);
        st.dither           = bit(PGRAPH_DEBUG_3, 15);
        st.blend            = true;
        if ((config >> 28) & 1u) {
            st.blend_src = Gfx3D::BlendFactor::One;
            st.blend_dst = Gfx3D::BlendFactor::One;
        } else {
            const bool dst_color = (config >> 29) & 1u;
            st.blend_src         = ((config >> 31) & 1u) ? Gfx3D::BlendFactor::Zero
                        : dst_color                      ? Gfx3D::BlendFactor::DstColor
                                                         : Gfx3D::BlendFactor::SrcAlpha;
            st.blend_dst         = ((config >> 30) & 1u) ? Gfx3D::BlendFactor::Zero
                        : dst_color                      ? Gfx3D::BlendFactor::InvDstColor
                                                         : Gfx3D::BlendFactor::InvSrcAlpha;
        }

        /* texture: square, mip levels from SIZE_MAX down to SIZE_MIN, one after the other */
        Gfx3D::Texture                 &tex        = st.texture;
        static const Gfx3D::PixelFormat formats[4] = { Gfx3D::PixelFormat::ARGB1555, Gfx3D::PixelFormat::XRGB1555,
                                                       Gfx3D::PixelFormat::ARGB4444, Gfx3D::PixelFormat::RGB565 };
        tex.format                                 = formats[(tex_fmt >> 20) & 3u];
        tex.morton_order                           = true;
        tex.log2_width = tex.log2_height = std::min(size_max, 11u);
        tex.levels                       = (size_min <= size_max) ? std::min(size_max - size_min + 1u, unsigned(Gfx3D::Texture::MaxLevels)) : 1u;
        tex.wrap_s                       = WrapMode((config >> 4) & 3u);
        tex.wrap_t                       = WrapMode((config >> 6) & 3u);
        tex.mag_filter = tex.min_filter = ((config & 3u) == 2u) ? Gfx3D::Filter::Linear : Gfx3D::Filter::Nearest;
        tex.texel_offset               = ((config & 3u) == 1u) ? 0.0f : 0.5f;
        tex.mip_filter                  = tex.levels > 1 ? Gfx3D::MipFilter::Nearest : Gfx3D::MipFilter::None;
        tex.color_key                   = (tex_fmt >> 16) & 1u;
        tex.key                         = tex_fmt & 0xFFFFu;
        uint32_t total                  = 0;
        for (unsigned int l = 0; l < tex.levels; l++) {
            tex.level_offset[l] = total;
            const uint32_t dim  = 1u << (tex.log2_width > l ? tex.log2_width - l : 0);
            total += dim * dim * 2u;
        }

        /* texels through the texture DMA object: use video memory in place when it maps there linearly */
        const Dma      dma     = dmaObject(reg(PGRAPH_CTX_SWITCH_B));
        const uint32_t base    = reg(PGRAPH_DMA_OFFSET);
        uint32_t       first   = 0;
        bool           in_vram = false;
        bool           linear = base <= dma.limit && total - 1 <= dma.limit - base &&
                                dmaTranslate(dma, base, false, first, in_vram) && in_vram;
        const uint32_t adjusted_base = base + (dma.flags & 0xfffu);
        for (uint32_t off = 0x1000u - (adjusted_base & 0xfffu); linear && off < total; off += 0x1000u) {
            uint32_t a;
            bool     vr;
            linear = dmaTranslate(dma, base + off, false, a, vr) && vr && a == ((first + off) & (vram_.size - 1u));
        }
        Gfx3D::Memory gathered;
        if (linear && first + total <= vram_.size) {
            for (unsigned int l = 0; l < tex.levels; l++)
                tex.level_offset[l] += first;
        } else {
            gatherTexture(dma, base, total);
            gathered.base = scratch_.data();
            gathered.size = total;
            tex.memory    = &gathered;
            tex.memory_id = (uint64_t(dma.inst) << 32) | base;
        }

        /* inside-mode cliprects: draw once per rectangle */
        const uint32_t ctrl = reg(PGRAPH_CLIPRECT_CTRL);
        unsigned int   n    = ctrl & 3u;
        if (n == 3)
            n = 2;
        if (n == 0 || (ctrl & 0x10u))
            draw3D(st, vtx);
        else {
            for (unsigned int i = 0; i < n; i++) {
                const uint32_t lo = reg(PGRAPH_CLIPRECT_MIN0 + 8 * i), hi = reg(PGRAPH_CLIPRECT_MAX0 + 8 * i);
                Gfx3D::State   cs = st;
                cs.clip_left      = std::max(b.xmin, (int) (lo & 0xFFFFu));
                cs.clip_top       = std::max(b.ymin, (int) (lo >> 16));
                cs.clip_right     = std::min(b.xmax, (int) (hi & 0xFFFFu));
                cs.clip_bottom    = std::min(b.ymax, (int) (hi >> 16));
                draw3D(cs, vtx);
            }
        }
    }
}

void
Pgraph::memoryChanged()
{
    flush3D();
    Gfx3D::Memory mem;
    mem.base  = vram_.base;
    mem.size  = vram_.size;
    renderer_ = make_renderer_(mem);
}

void
Pgraph::draw3D(const Gfx3D::State &state, const Gfx3D::Vertex (&v)[3])
{
    if (!renderer_)
        return;
    if (memory_clock_) {
        const double x0 = std::max<double>(state.clip_left, std::min({ v[0].x, v[1].x, v[2].x }));
        const double x1 = std::min<double>(state.clip_right, std::max({ v[0].x, v[1].x, v[2].x }));
        const double y0 = std::max<double>(state.clip_top, std::min({ v[0].y, v[1].y, v[2].y }));
        const double y1 = std::min<double>(state.clip_bottom, std::max({ v[0].y, v[1].y, v[2].y }));
        const double area = std::abs((v[1].x - v[0].x) * (v[2].y - v[0].y)
                                    - (v[2].x - v[0].x) * (v[1].y - v[0].y)) * 0.5;
        const uint64_t pixels = (uint64_t) std::ceil(std::min(area, std::max(0.0, x1 - x0) * std::max(0.0, y1 - y0)));
        unsigned int bytes = state.color_write_mask ? Gfx3D::BytesPerPixel(state.color_format) * (state.blend ? 2 : 1) : 0;
        bytes += 2 * (unsigned(state.depth_test) + unsigned(state.depth_write));
        if (state.textured)
            bytes += Gfx3D::BytesPerPixel(state.texture.format);
        chargeWork(pixels, pixels * bytes);
    }
    renderer_->drawTriangle(state, v[0], v[1], v[2], 0.0f);
    if (renderer_->deferred())
        host_.drawingDeferred();
}

bool
Pgraph::methodZpoint(uint32_t mthd, uint32_t data)
{
    if (mthd == 0x304) {
        reg(PGRAPH_D3D0_CONFIG) = data & 0xF77FBDF3u;
        setValid(1u << 26);
        return true;
    }
    if (mthd == 0x308) {
        reg(PGRAPH_D3D0_ALPHA) = data & 0xFFFu;
        return true;
    }
    if (mthd == 0x7FC) {
        setVertex(0, (int16_t) (data & 0xFFFFu), (int16_t) (data >> 16));
        setValid(1u << 21);
        return true;
    }
    if (mthd < 0x800 || mthd >= 0x1000)
        return false;
    if (!(mthd & 4u)) {
        reg(PGRAPH_MISC32_0) = data;
        setValid(1u << 16);
        return true;
    }
    reg(PGRAPH_MISC32_1) = (reg(PGRAPH_MISC32_1) & 0xFFFFu) | (data & 0xFFFF0000u);
    if (prepDraw(0x4210000, false, 0))
        zpoint();
    const Point p = vertex(0);
    setVertex(0, p.x + 1, p.y);
    return true;
}

void
Pgraph::zpoint()
{
    const Point  p = vertex(0);
    const Bounds b = clipBounds(false);
    if (p.x < b.xmin || p.x >= b.xmax || p.y < b.ymin || p.y >= b.ymax || !cliprectPass(p.x, p.y))
        return;
    const Color    s          = expandColor(reg(PGRAPH_MISC32_0));
    const uint32_t config     = reg(PGRAPH_D3D0_CONFIG);
    const uint32_t alpha      = reg(PGRAPH_D3D0_ALPHA);
    const uint32_t zeta       = reg(PGRAPH_MISC32_1) >> 16;
    const uint32_t zcur       = readPixel(3, p.x, p.y) & 0xFFFFu;
    const bool     zeta_on    = (ctx() >> 12) & 1u;
    charge2D(1, zeta_on ? 4 : 0);
    const bool     zeta_test  = zeta_on ? D3dCompare((config >> 16) & 0xFu, zeta, zcur) : true;
    const bool     alpha_test = D3dCompare((alpha >> 8) & 0xFu, reg(PGRAPH_MISC32_0) >> 24, alpha & 0xFFu);
    const bool     alpha_nz   = (dither10to5((int) (s.a << 2), p.x, p.y, false) >> 1) != 0;
    bool           zeta_wr    = WriteEnable((config >> 20) & 7u, zeta_test, alpha_nz);
    bool           color_wr   = WriteEnable((config >> 24) & 7u, zeta_test, alpha_nz);
    if (!alpha_test)
        zeta_wr = color_wr = false;
    const unsigned int mask = (ctx() >> 20) & 0xFu;
    if (zeta_on && mask && zeta_wr)
        writePixel(3, p.x, p.y, zeta);
    if (!color_wr)
        return;

    const bool     dither = bit(PGRAPH_DEBUG_3, 15);
    uint32_t       sc[3];
    const uint32_t chan[3] = { s.r, s.g, s.b };
    for (unsigned int i = 0; i < 3; i++)
        sc[i] = dither ? (uint32_t) dither10to5((int) chan[i], p.x, p.y, i == 1) : chan[i] >> 5;
    for (unsigned int j = 0; j < 4; j++) {
        if (!((mask >> j) & 1u))
            continue;
        const uint32_t pixel = readPixel(j, p.x, p.y);
        uint32_t       d[3]  = { (pixel >> 10) & 0x1Fu, (pixel >> 5) & 0x1Fu, pixel & 0x1Fu };
        uint32_t       out[3];
        if (!((config >> 28) & 1u)) {
            uint32_t bf[3];
            for (unsigned int i = 0; i < 3; i++)
                bf[i] = ((config >> 29) & 1u) ? d[i] : (uint32_t) dither10to5((int) (s.a << 2), p.x, p.y, false);
            uint32_t src[3] = { sc[0], sc[1], sc[2] };
            for (unsigned int i = 0; i < 3; i++) {
                if ((config >> 31) & 1u)
                    src[i] = 0;
                if ((config >> 30) & 1u)
                    d[i] = 0;
                out[i] = ZpointBlend(bf[i] >> 1, d[i], src[i]);
            }
        } else {
            for (unsigned int i = 0; i < 3; i++)
                out[i] = std::min(d[i] + sc[i], 0x1Fu);
        }
        writePixel(j, p.x, p.y, (out[0] << 10) | (out[1] << 5) | out[2]);
    }
}

} // namespace Nv3
