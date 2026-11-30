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

/* Triangle pipeline shared by the 3D engines of the emulated video chips.
 *
 * Chips translate their register state into a Gfx3D::State and draw triangles through a Renderer, which runs
 * on the host CPU or the host GPU. The software pipeline (DrawTriangle, ShadeSpan) renders synchronously into
 * emulated video memory; every access is bounds checked. */

#ifndef DOSBOX_GFX3D_H
#define DOSBOX_GFX3D_H

#include <stdint.h>

#include <functional>
#include <memory>

#include "gfx3d_register_combiner.h"

namespace Gfx3D
{

enum class PixelFormat : uint8_t
{
    RGB332,
    ARGB1555,
    XRGB1555,
    RGB565,
    ARGB4444,
    RGB888, /* packed, 3 bytes */
    ARGB8888,
    XRGB8888,
    CI4, /* palette index, low nibble first */
    CI8,
    AI44, /* alpha in the high nibble, intensity in the low */
    A8,
    Y8,      /* intensity */
    YUYV,    /* 4:2:2, bytes Y0 U Y1 V; YUV converts to RGB by ITU-R BT.601 */
    UYVY,    /* 4:2:2, bytes U Y0 V Y1 */
    AYUV8888 /* A Y U V from the top byte */
};

/** Bytes per pixel, 0 for CI4; 2 for a 4:2:2 pixel. */
unsigned int BytesPerPixel(PixelFormat format);

enum class Compare : uint8_t
{
    Never,
    Less,
    Equal,
    LessEqual,
    Greater,
    NotEqual,
    GreaterEqual,
    Always
};

enum class StencilOp : uint8_t
{
    Keep, Zero, Replace, Increment, Decrement, Invert, IncrementWrap, DecrementWrap
};

struct Stencil
{
    bool      enabled = false;
    Compare   func = Compare::Always;
    uint8_t   ref = 0;
    uint8_t   read_mask = 0xff;
    uint8_t   write_mask = 0xff;
    StencilOp fail = StencilOp::Keep, depth_fail = StencilOp::Keep, pass = StencilOp::Keep;
};

enum class BlendFactor : uint8_t
{
    Zero,
    One,
    SrcColor,
    InvSrcColor,
    SrcAlpha,
    InvSrcAlpha,
    DstAlpha,
    InvDstAlpha,
    DstColor,
    InvDstColor,
    SrcAlphaSaturate
};

/** How the texel combines with the interpolated (diffuse) colour. */
enum class TextureFunction : uint8_t
{
    Replace,       /* texel colour and alpha */
    Modulate,      /* texel * diffuse; alpha from the texel when it has alpha, else diffuse */
    ModulateAlpha, /* texel * diffuse, alpha texel alpha * diffuse alpha */
    Decal,         /* texel colour, diffuse alpha */
    DecalAlpha,    /* diffuse blended towards the texel by texel alpha, diffuse alpha */
    Add            /* texel + diffuse, alpha texel alpha * diffuse alpha */
};

enum class Filter : uint8_t
{
    Nearest,
    Linear
};

/** Source color transformation applied after the alpha comparison. */
enum class SourceColor : uint8_t
{
    Normal,
    Invert,
    InvertAlpha,
    Opaque
};

enum class MipFilter : uint8_t
{
    None,
    Nearest,
    Linear
};

enum class Wrap : uint8_t
{
    Repeat,
    Mirror,
    Clamp
};

/** Emulated video memory. Reads outside it return 0, writes outside it are dropped. */
struct Memory
{
    uint8_t* base = nullptr;
    uint32_t size = 0;
    const uint32_t* address_blocks = nullptr;
    unsigned int address_shift = 0; /* log2 bytes per remapped block */
};

struct Texture
{
    static const unsigned int MaxLevels = 12;

    PixelFormat  format                  = PixelFormat::RGB565;
    unsigned int log2_width              = 0;
    unsigned int log2_height             = 0;
    /* texels Wrap::Clamp keeps to on the base level, fewer than the map holds; 0 means the map size */
    uint32_t     clamp_width             = 0;
    uint32_t     clamp_height            = 0;
    unsigned int levels                  = 1;
    uint32_t     level_offset[MaxLevels] = {};
    /* row pitch of each level in texels; 0 means the level width */
    uint32_t        level_pitch[MaxLevels] = {};
    bool            morton_order          = false; /* square levels with U bits at even positions */
    bool            compact_morton        = false; /* pack the longer axis above the interleaved bits */
    const uint32_t* palette                = nullptr; /* 256 ARGB8888 entries for CI4/CI8 */
    Wrap            wrap_s                 = Wrap::Repeat;
    Wrap            wrap_t                 = Wrap::Repeat;
    Filter          mag_filter             = Filter::Nearest;
    Filter          min_filter             = Filter::Nearest;
    MipFilter       mip_filter             = MipFilter::None;
    bool            fixed_lod              = false; /* use lod instead of deriving it from the texture coordinates */
    float           lod                    = 0.0f;
    float           lod_bias               = 0.0f;
    float           texel_offset           = 0.0f; /* added to U and V in texels at each level */
    bool            signed_chroma = false; /* YUV: U and V are two's complement */
    bool            color_key = false; /* texels equal to key (in the texture's own format) are discarded */
    uint32_t        key       = 0;
    /* External texels may change between draws. Null means video memory. */
    const Memory*   memory    = nullptr;
    uint64_t        memory_id = 0; /* stable identity for an external texture staged in shared scratch memory */
};

struct State
{
    /* destination */
    uint32_t    color_offset     = 0;
    uint32_t    color_pitch      = 0; /* bytes */
    PixelFormat color_format     = PixelFormat::RGB565;
    uint32_t    color_write_mask = 0xFFFFFFFFu;  /* in the destination format */
    int         clip_left = 0, clip_top = 0;     /* inclusive */
    int         clip_right = 0, clip_bottom = 0; /* exclusive */

    /* depth buffer: unsigned fixed point of depth_bits bits */
    bool         depth_test   = false;
    bool         depth_write  = false;
    Compare      depth_func   = Compare::LessEqual;
    uint32_t     depth_offset = 0;
    uint32_t     depth_pitch  = 0;  /* bytes */
    unsigned int depth_bits   = 16; /* 16, 24 (in 32-bit words) or 32 */
    unsigned int depth_shift  = 0;  /* low bits occupied by other data */
    Stencil      stencil;     /* stencil in the low byte of a packed depth word */

    /* colour */
    bool            gouraud          = true; /* false: the span start colour is used for every pixel */
    bool            specular         = false;
    bool            textured         = false;
    bool            perspective      = true; /* texture coordinates are divided by w per pixel */
    TextureFunction texture_function = TextureFunction::Modulate;
    Texture         texture;
    /* NV4's two cascaded color/alpha combiners, used by the software backend. */
    bool            texture_combiner = false;
    bool            second_textured = false;
    Texture         second_texture;
    uint32_t        combine_alpha[2] = {};
    uint32_t        combine_color[2] = {};
    uint32_t        combine_constant = 0;
    gfx3d_register_combiner_t register_combiner = {};

    /* fog factor 1 keeps the colour, 0 gives fog_color */
    bool     fog       = false;
    uint32_t fog_color = 0; /* RGB888 */

    bool    alpha_test = false;
    Compare alpha_func = Compare::Always;
    uint8_t alpha_ref  = 0;
    SourceColor source_color = SourceColor::Normal;

    bool        blend     = false;
    BlendFactor blend_src = BlendFactor::One;
    BlendFactor blend_dst = BlendFactor::Zero;

    bool dither = false;
};

/**
 * \brief Attributes interpolated across a span.
 *
 * Colours are 0-255, z is 0-1, and fog is 0-1. Texture coordinates are normalized so 1.0 spans the texture.
 * With State::perspective, w is the reciprocal homogeneous W. A Vertex holds unweighted s and t.
 * ShadeSpan receives s and t already multiplied by w.
 */
struct Attributes
{
    float z = 0, w = 1;
    float r = 0, g = 0, b = 0, a = 0;
    float sr = 0, sg = 0, sb = 0;
    float fog = 1;
    float s = 0, t = 0;
    float s1 = 0, t1 = 0;
};

struct Vertex
{
    float      x = 0, y = 0; /* screen position in pixels */
    Attributes attr;
};

/**
 * \brief Shades and writes pixels x0 <= x < x1 of row y.
 *
 * start holds the attributes at the centre of pixel x0, dx their per-pixel increments and dy their per-row
 * increments (used only for the texture level of detail).
 */
void ShadeSpan(const Memory& mem, const State& state, int y, int x0, int x1, const Attributes& start,
               const Attributes& dx, const Attributes& dy);

/**
 * \brief Rasterizes a triangle with the top-left fill rule.
 *
 * \param pixel_center  offset of a pixel's sample point from its integer coordinate: 0.5 for OpenGL style
 *                      coordinates, 0 when integer coordinates are pixel centres
 * \return number of pixels covered inside the clip rectangle, before depth and alpha tests
 */
unsigned int DrawTriangle(const Memory& mem, const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                          float pixel_center = 0.5f);

/** Rasterizes a line segment using the same fragment state as DrawTriangle. */
unsigned int DrawLine(const Memory& mem, const State& state, const Vertex& v0, const Vertex& v1, float width,
                      float pixel_center = 0.5f);

/**
 * \brief Calls span(y, x0, x1) for every row a triangle covers, with the fill rule of DrawTriangle.
 *
 * Rows and spans are limited to the half-open clip rectangle.
 */
void WalkTriangle(const Vertex& v0, const Vertex& v1, const Vertex& v2,
                  int clip_left, int clip_top, int clip_right, int clip_bottom, float pixel_center,
                  const std::function<void(int y, int x0, int x1)>& span);

enum class Backend : uint8_t
{
    Software,
    OpenGL
};

/** The backend a "svga 3d renderer" setting names: software, or OpenGL for "opengl". */
Backend BackendNamed(const char* setting);

/** Work a host GPU costs: bytes copied between it and video memory, and draw targets it switched to. */
struct Transfers
{
    uint64_t uploaded  = 0;
    uint64_t read_back = 0;
    uint64_t targets   = 0; /* each one starts a new GPU render pass */
    uint64_t texture_uploads = 0;
};

/** A rectangle of pixels in video memory that all become one value. */
struct Fill
{
    uint32_t     offset = 0; /* bytes of pixel (0, 0) */
    uint32_t     pitch  = 0; /* bytes per row */
    unsigned int bytes  = 0; /* per pixel */
    int          left = 0, top = 0, right = 0, bottom = 0; /* pixels; right and bottom exclusive */
    uint32_t     value = 0; /* the pixel as video memory holds it */
};

struct SurfaceCopy
{
    uint32_t source, destination;
    uint32_t source_pitch, destination_pitch;
    unsigned int bytes;
    int width, height;
};

/** Writes a fill into memory; its rows must lie inside it. */
void FillMemory(const Memory& mem, const Fill& fill);

/** Draws into emulated video memory, on the host CPU or the host GPU. */
class Renderer
{
public:
    virtual ~Renderer() = default;

    /** As DrawTriangle; the pixels may reach video memory only at synchronize(). */
    virtual void drawTriangle(const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                              float pixel_center) = 0;

    /**
     * \brief Puts everything drawn so far into video memory.
     *
     * Call before anything but this renderer reads or writes video memory.
     */
    virtual void synchronize() = 0;

    /**
     * \brief Puts what was drawn over the bytes [offset, offset + size) into video memory, for a reader of only
     * those bytes such as scan-out.
     *
     * \return true while other drawing still waits outside video memory
     */
    virtual bool synchronize(uint32_t offset, uint32_t size);

    /** Marks a CPU write performed after synchronizing this range. */
    virtual void cpuMemoryWritten(uint32_t /*offset*/, uint32_t /*size*/) {}

    /**
     * \brief Fills video memory without putting unrelated drawing into it: a GPU copy that holds the
     * rectangle is filled in place, memory no copy holds is written directly.
     *
     * \return false when the caller must synchronize and write the bytes itself
     */
    virtual bool fill(const Fill& fill);

    /** Queues a copy between matching GPU surfaces, or lets the caller fall back. */
    virtual bool copySurface(const SurfaceCopy&) { return false; }

    /** Drawing waits outside video memory until synchronize(). */
    virtual bool deferred() const = 0;

    /** The backend that draws; Software unless a renderer says otherwise. */
    virtual Backend backend() const;

    /** What a host GPU has cost so far. */
    virtual Transfers transfers() const;
};

/** A renderer for the memory; the software one when the backend is unavailable. */
std::unique_ptr<Renderer> CreateRenderer(const Memory& mem, Backend backend);

/** Makes a chip's renderer over its video memory. */
using RendererFactory = std::function<std::unique_ptr<Renderer>(const Memory&)>;

RendererFactory RendererFactoryFor(Backend backend);

/** Texel of the given level as ARGB8888, with wrapping applied. */
uint32_t FetchTexel(const Memory& mem, const Texture& tex, unsigned int level, int u, int v);

/** As FetchTexel; keyed is set when the texel equals the colour key, which makes the result 0. */
uint32_t FetchTexel(const Memory& mem, const Texture& tex, unsigned int level, int u, int v, bool& keyed);

/**
 * \brief Filtered texture sample as ARGB8888.
 *
 * \param s, t   normalized coordinates
 * \param lod    log2 of texels per pixel at the base level
 * \param keyed  set when the sample hit a colour-keyed texel
 */
uint32_t SampleTexture(const Memory& mem, const Texture& tex, float s, float t, float lod, bool& keyed);

/** Converts ARGB8888 to the given format (no dithering). Bits beyond the format are zero. */
uint32_t PackColor(PixelFormat format, uint32_t argb);

/** Converts a pixel of the given format to ARGB8888. Formats without alpha read as opaque; YUV reads as 0, its
 * texels need FetchTexel. */
uint32_t UnpackColor(PixelFormat format, uint32_t pixel, const uint32_t* palette = nullptr);

bool CompareValues(Compare func, uint32_t value, uint32_t reference);

} // namespace Gfx3D

#endif
