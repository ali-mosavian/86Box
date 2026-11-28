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

#include "mach64_3d_state.h"

#include <algorithm>

namespace Mach64
{

namespace
{

using Gfx3D::BlendFactor;
using Gfx3D::Compare;
using Gfx3D::PixelFormat;

/* Z_TEST and ALPHA_TEST: never, <, <=, ==, >=, >, !=, always */
const Compare kCompare[8] = { Compare::Never,        Compare::Less,    Compare::LessEqual, Compare::Equal,
                              Compare::GreaterEqual, Compare::Greater, Compare::NotEqual,  Compare::Always };

/* ALPHA_BLND_SRC and ALPHA_BLND_DST; 6 and 7 (destination alpha) are Rage Pro additions */
const BlendFactor kBlendSrc[8] = { BlendFactor::Zero,        BlendFactor::One,        BlendFactor::DstColor,
                                   BlendFactor::InvDstColor, BlendFactor::SrcAlpha,   BlendFactor::InvSrcAlpha,
                                   BlendFactor::DstAlpha,    BlendFactor::InvDstAlpha };
const BlendFactor kBlendDst[8] = { BlendFactor::Zero,        BlendFactor::One,        BlendFactor::SrcColor,
                                   BlendFactor::InvSrcColor, BlendFactor::SrcAlpha,   BlendFactor::InvSrcAlpha,
                                   BlendFactor::DstAlpha,    BlendFactor::InvDstAlpha };

/* TEX_LIGHT_FCN: texel, texel x interpolator (alpha too: Mesa maps GL_MODULATE here), alpha decal */
const Gfx3D::TextureFunction kLighting[4] = { Gfx3D::TextureFunction::Replace, Gfx3D::TextureFunction::ModulateAlpha,
                                              Gfx3D::TextureFunction::DecalAlpha, Gfx3D::TextureFunction::Replace };

/* DP_PIX_WIDTH destination. 8 bpp gets RGB332: the 3D path has no palette lookup. */
bool DestinationFormat(uint32_t code, PixelFormat& format)
{
    switch(code)
    {
    case PIX_WIDTH_8BPP:
    case PIX_WIDTH_8BPP_RGB332:
        format = PixelFormat::RGB332;
        return true;
    case PIX_WIDTH_15BPP:
        format = PixelFormat::ARGB1555;
        return true;
    case PIX_WIDTH_16BPP:
        format = PixelFormat::RGB565;
        return true;
    case PIX_WIDTH_32BPP:
        format = PixelFormat::ARGB8888;
        return true;
    default:
        return false; /* 1, 4 and packed 24 bpp have no 3D path */
    }
}

/* DP_PIX_WIDTH SCALE field. Without TEX_MAP_AEN texels are opaque. */
bool TextureFormat(uint32_t code, bool texel_alpha, PixelFormat& format)
{
    switch(code)
    {
    case 2:
        format = PixelFormat::CI8;
        return true;
    case 3:
        format = texel_alpha ? PixelFormat::ARGB1555 : PixelFormat::XRGB1555;
        return true;
    case 4:
        format = PixelFormat::RGB565;
        return true;
    case 6:
        format = texel_alpha ? PixelFormat::ARGB8888 : PixelFormat::XRGB8888;
        return true;
    case 7:
        format = PixelFormat::RGB332;
        return true;
    case 8: /* Y8 */
    case 9: /* RGB8, intensity */
        format = PixelFormat::Y8;
        return true;
    case 11: /* VYUY422 */
        format = PixelFormat::YUYV;
        return true;
    case 12: /* YVYU422 */
        format = PixelFormat::UYVY;
        return true;
    case 14:
        format = PixelFormat::AYUV8888;
        return true;
    case 15:
        format = PixelFormat::ARGB4444;
        return true;
    default:
        return false;
    }
}

/* TEX_BLEND_FCN: nearest map, blend of two maps, 2x2 in the nearest map, 2x2 in two maps */
void TextureFilters(uint32_t scale_3d, Gfx3D::Texture& tex)
{
    const uint32_t blend = (scale_3d >> TEX_BLEND_FCN_SHIFT) & 3u;
    tex.mag_filter       = (scale_3d & BILINEAR_TEX_EN) ? Gfx3D::Filter::Linear : Gfx3D::Filter::Nearest;
    tex.min_filter       = blend >= 2 ? Gfx3D::Filter::Linear : Gfx3D::Filter::Nearest;
    if(tex.levels == 1)
        tex.mip_filter = Gfx3D::MipFilter::None;
    else
        tex.mip_filter = (blend & 1u) ? Gfx3D::MipFilter::Linear : Gfx3D::MipFilter::Nearest;
}

/* What texture maps and the scaler share: the format, the palette DAC for CI8 and the texel colour key. */
bool DecodeSource(const PipelineInputs& in, uint32_t scale_3d, Gfx3D::Texture& tex)
{
    if(!TextureFormat(in.reg(DP_PIX_WIDTH) >> 28, (scale_3d & TEX_MAP_AEN) != 0, tex.format))
        return false;
    tex.signed_chroma = (scale_3d & APPLE_YUV_MODE) != 0;
    tex.palette       = tex.format == PixelFormat::CI8 && in.palette ? in.palette() : nullptr;

    /* texel colour key: a texel equal to CLR_CMP_CLR is not drawn */
    const uint32_t cmp = in.reg(CLR_CMP_CNTL);
    tex.color_key      = ((cmp >> CLR_CMP_SRC_SHIFT) & 3u) == CLR_CMP_SRC_TEXEL && (cmp & 7u) == CLR_CMP_FCN_EQUAL;
    tex.key            = in.reg(CLR_CMP_CLR);
    return true;
}

/* The largest map, 2^TEX_SIZE square, sits in TEX_<TEX_SIZE>_OFF; smaller maps follow down to TEX_0_OFF. The 3D
 * Rage scales S and T by TEX_SIZE, the Rage Pro S by TEX_PITCH and T by TEX_HEIGHT. The Rage Pro samples only the
 * largest map: atir3.drv leaves MIP_MAP_DISABLE clear and the smaller offsets 0. */
bool DecodeTexture(const PipelineInputs& in, uint32_t scale_3d, Gfx3D::Texture& tex)
{
    if(!DecodeSource(in, scale_3d, tex))
        return false;

    const uint32_t     tsp    = in.reg(TEX_SIZE_PITCH);
    const unsigned int pitch  = tsp & 0xFu;
    const unsigned int size   = std::min((tsp >> 4) & 0xFu, 10u);
    const unsigned int height = (tsp >> 8) & 0xFu;
    tex.log2_width            = in.rage_pro ? pitch : size;
    tex.log2_height           = in.rage_pro ? height : size;
    tex.levels                = (scale_3d & MIP_MAP_DISABLE) || in.rage_pro ? 1u : size + 1u;
    for(unsigned int level = 0; level < tex.levels; level++)
    {
        tex.level_offset[level] = in.reg(TEX_0_OFF + size - level) & 0xFFFFFFu;
        tex.level_pitch[level]  = 1u << (pitch > level ? pitch - level : 0u);
    }
    TextureFilters(scale_3d, tex);

    const uint32_t tex_cntl = in.rage_pro ? in.reg(TEX_CNTL) : 0;
    tex.wrap_s              = (tex_cntl & TEXTURE_CLAMP_S) ? Gfx3D::Wrap::Clamp : Gfx3D::Wrap::Repeat;
    tex.wrap_t              = (tex_cntl & TEXTURE_CLAMP_T) ? Gfx3D::Wrap::Clamp : Gfx3D::Wrap::Repeat;
    return true;
}

unsigned int CeilLog2(uint32_t v)
{
    unsigned int n = 0;
    while((1u << n) < v)
        n++;
    return n;
}

/* SCALE_WIDTH x SCALE_HEIGHT pixels at SCALE_OFF, SCALE_PITCH apart. The scaler blends two lines and two pixels,
 * or with SCALE_PIX_REP takes the one under its accumulators; past the last pixel and line it repeats them. */
bool DecodeScalerSource(const PipelineInputs& in, uint32_t scale_3d, Gfx3D::Texture& tex)
{
    if(!DecodeSource(in, scale_3d, tex))
        return false;
    tex.clamp_width     = in.reg(SCALE_WIDTH) & 0xFFFu;
    tex.clamp_height    = in.reg(SCALE_HEIGHT) & 0xFFFu;
    tex.log2_width      = CeilLog2(tex.clamp_width);
    tex.log2_height     = CeilLog2(tex.clamp_height);
    tex.levels          = 1;
    tex.level_offset[0] = in.reg(SCALE_OFF) & 0x7FFFFFu;
    tex.level_pitch[0]  = in.reg(SCALE_PITCH) & 0x1FFFu;
    tex.wrap_s = tex.wrap_t = Gfx3D::Wrap::Clamp;
    tex.mag_filter = tex.min_filter = (scale_3d & SCALE_PIX_REP) ? Gfx3D::Filter::Nearest : Gfx3D::Filter::Linear;
    tex.mip_filter                  = Gfx3D::MipFilter::None;
    return true;
}

} // namespace

uint32_t OffPitchBytes(uint32_t off_pitch)
{
    return (off_pitch & 0xFFFFFu) << 3;
}

uint32_t OffPitchPixels(uint32_t off_pitch)
{
    return (off_pitch >> 22) << 3;
}

bool DecodeState(const PipelineInputs& in, Gfx3D::State& st)
{
    st = Gfx3D::State();
    if(!DestinationFormat(in.reg(DP_PIX_WIDTH) & 0xFu, st.color_format))
        return false;

    const uint32_t dst  = in.reg(DST_OFF_PITCH);
    st.color_offset     = OffPitchBytes(dst);
    st.color_pitch      = OffPitchPixels(dst) * Gfx3D::BytesPerPixel(st.color_format);
    st.color_write_mask = in.reg(DP_WRITE_MASK);
    st.clip_left        = in.scissors.left;
    st.clip_right       = in.scissors.right + 1;
    st.clip_top         = in.scissors.top;
    st.clip_bottom      = in.scissors.bottom + 1;

    const uint32_t z_cntl = in.reg(Z_CNTL);
    if(z_cntl & Z_EN)
    {
        const uint32_t z = in.reg(Z_OFF_PITCH);
        st.depth_test    = true;
        st.depth_func    = kCompare[(z_cntl >> Z_TEST_SHIFT) & 7u];
        st.depth_write   = (z_cntl & Z_MASK_EN) != 0;
        st.depth_offset  = OffPitchBytes(z);
        st.depth_pitch   = OffPitchPixels(z) * 2u;
        st.depth_bits    = 16;
    }

    const uint32_t scale_3d = in.reg(SCALE_3D_CNTL);
    const uint32_t function = (scale_3d >> SCALE_3D_FCN_SHIFT) & 3u;
    st.textured             = function == SCALE_3D_FCN_TEXTURE || function == SCALE_3D_FCN_SCALE;
    if(function == SCALE_3D_FCN_TEXTURE && !DecodeTexture(in, scale_3d, st.texture))
        return false;
    if(function == SCALE_3D_FCN_SCALE && !DecodeScalerSource(in, scale_3d, st.texture))
        return false;
    /* the scaler's accumulators are the colour interpolators, so nothing lights its pixels */
    st.texture_function = function == SCALE_3D_FCN_SCALE ? Gfx3D::TextureFunction::Replace
                                                         : kLighting[(scale_3d >> TEX_LIGHT_FCN_SHIFT) & 3u];
    st.dither           = (scale_3d & SCALE_DITHER_EN) != 0;

    switch((scale_3d >> ALPHA_FOG_EN_SHIFT) & 3u)
    {
    case ALPHA_FOG_EN_BLEND:
    {
        const uint32_t src = (scale_3d >> ALPHA_BLND_SRC_SHIFT) & 7u;
        st.blend           = true;
        st.blend_src       = (in.rage_pro && (scale_3d & ALPHA_BLEND_SAT) && kBlendSrc[src] == BlendFactor::SrcAlpha)
                                 ? BlendFactor::SrcAlphaSaturate
                                 : kBlendSrc[src];
        st.blend_dst       = kBlendDst[(scale_3d >> ALPHA_BLND_DST_SHIFT) & 7u];
        break;
    }
    case ALPHA_FOG_EN_FOG: /* DP_FOG_CLR, an alias of DP_FRGD_CLR, takes the destination's place */
        st.fog       = true;
        st.fog_color = Gfx3D::UnpackColor(st.color_format, in.reg(DP_FRGD_CLR)) & 0xFFFFFFu;
        break;
    default:
        break;
    }

    if(in.rage_pro)
    {
        const uint32_t alpha = in.reg(ALPHA_TST_CNTL);
        st.alpha_test        = (alpha & ALPHA_TEST_EN) != 0;
        st.alpha_func        = kCompare[(alpha >> ALPHA_TEST_SHIFT) & 7u];
        st.alpha_ref         = (uint8_t)(alpha >> REF_ALPHA_SHIFT);
        st.specular          = (alpha & SPECULAR_LIGHT_EN) != 0;
    }
    return true;
}

} // namespace Mach64
