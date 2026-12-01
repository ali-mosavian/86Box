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

/* NV3 PGRAPH: register file, object binding, method dispatch, notifiers, DMA objects and the 2D and D3D
 * classes. Rendering is dispatched on submission, with guest-time engine completion. */

#ifndef DOSBOX_NV3_PGRAPH_H
#define DOSBOX_NV3_PGRAPH_H

#include <stdint.h>

#include <functional>
#include <memory>
#include <vector>

#include <array>

#include "nv3_memory.h"
#include "nv3_pfifo.h"
#include "nv3_regs.h"
#include "../gfx3d_cpp/gfx3d.h"

namespace Nv3 {

/** PGRAPH object classes (RAMHT type & 0x1F). */
enum Class : uint32_t {
    CLASS_BETA    = 0x01,
    CLASS_ROP     = 0x02,
    CLASS_CHROMA  = 0x03,
    CLASS_PLANE   = 0x04,
    CLASS_CLIP    = 0x05,
    CLASS_PATTERN = 0x06,
    CLASS_RECT    = 0x07,
    CLASS_POINT   = 0x08,
    CLASS_LINE    = 0x09,
    CLASS_LIN     = 0x0A,
    CLASS_TRI     = 0x0B,
    CLASS_GDI     = 0x0C,
    CLASS_M2MF    = 0x0D,
    CLASS_SIFM    = 0x0E,
    CLASS_BLIT    = 0x10,
    CLASS_IFC     = 0x11,
    CLASS_BITMAP  = 0x12,
    CLASS_ITM     = 0x14,
    CLASS_SIFC    = 0x15,
    CLASS_D3D0    = 0x17,
    CLASS_ZPOINT  = 0x18,
    CLASS_SURF    = 0x1C
};

class Pgraph : public MethodSink {
public:
    Pgraph(const Vram &vram, const Ramin &ramin, Host &host, Gfx3D::RendererFactory make_renderer)
        : vram_(vram)
        , ramin_(ramin)
        , host_(host)
        , make_renderer_(std::move(make_renderer))
    {
    }

    /** NV3T has wider canvas and surface offset fields. */
    void setZX(bool zx)
    {
        zx_ = zx;
    }
    /** Source of notifier timestamps (the PTIMER counter). */
    void setClock(const std::function<uint64_t()> &clock)
    {
        clock_ = clock;
    }
    void setMemoryClock(std::function<uint32_t()> memory_clock)
    {
        memory_clock_ = std::move(memory_clock);
    }
    uint64_t deadline() const { return deadline_; }
    void setScanoutBandwidth(uint32_t bytes_per_second) { scanout_bandwidth_ = bytes_per_second; }
    bool retire(uint64_t now);
    void reset();

    /** Register access; reg is relative to the start of PGRAPH (BAR0 0x400000). */
    uint32_t read(uint32_t reg) const;
    void     write(uint32_t reg, uint32_t value);

    bool accept(uint32_t chid, uint32_t subc, uint32_t method, uint32_t data, uint32_t context) override;
    void submit(uint32_t chid, uint32_t subc, uint32_t mthd, uint32_t data, uint32_t ctx) override;

    /** Start of vertical blank. */
    void vblank();

    /** PMC bit 12: INTR & INTR_EN, vertical blank excluded. */
    bool interruptPending() const
    {
        return (reg(PGRAPH_INTR) & reg(PGRAPH_INTR_EN) & ~PGRAPH_INTR_VBLANK) != 0;
    }
    /** PMC bit 13: invalid-method causes and the DMA engine. */
    bool dmaInterruptPending() const
    {
        return (reg(PGRAPH_INVALID) & reg(PGRAPH_INVALID_EN)) != 0 || (reg(PGRAPH_DMA_INTR) & reg(PGRAPH_DMA_INTR_EN)) != 0;
    }
    /** PMC bit 24. */
    bool vblankPending() const
    {
        return (reg(PGRAPH_INTR) & reg(PGRAPH_INTR_EN) & PGRAPH_INTR_VBLANK) != 0;
    }

    /* pixel pipeline pieces, public for unit tests */

    enum class Mode : uint8_t {
        RGB5,
        RGB8,
        RGB10,
        Y8,
        Y16
    };
    /** A colour expanded to the pipeline's 10 bits per channel. */
    struct Color {
        uint32_t r = 0, g = 0, b = 0, a = 0;
        uint32_t i = 0, i16 = 0;
        Mode     mode = Mode::RGB10;
    };

    /** Expands a colour in the object's COLOR_FORMAT (CTX_SWITCH bits 0-3). */
    Color expandColor(uint32_t color) const;
    /** Expands a pixel of a surface format. */
    static Color    expandSurface(unsigned int format, uint32_t pixel);
    static uint8_t  xlatRop(unsigned int op, uint8_t rop);
    static uint32_t doRop(uint8_t rop, uint32_t dst, uint32_t src, uint32_t pat);
    static int      dither10to5(int value, int x, int y, bool green);
    /** The 2D pipeline: combines source s with destination pixel at (x, y) for the current object. */
    uint32_t rop(int x, int y, uint32_t pixel, const Color &s, unsigned int surface_format) const;

    /** A DMA object (instance memory at inst << 4). */
    struct Dma {
        uint32_t inst  = 0;
        uint32_t flags = 0, limit = 0;
        bool     ok = false;
    };
    Dma dmaObject(uint32_t inst) const;
    /** Translates a DMA offset; false on a fault, which is also raised in DMA_INTR. */
    bool    dmaTranslate(const Dma &dma, uint32_t offset, bool write, uint32_t &addr, bool &vram);
    uint8_t dmaRead8(const Dma &dma, uint32_t offset);
    void    dmaWrite8(const Dma &dma, uint32_t offset, uint8_t value);

    /** Video memory moved or changed size: makes a new 3D renderer for it. */
    void memoryChanged();
    /** Puts deferred 3D drawing into video memory; call before anything outside the 3D path touches it. */
    void flush3D()
    {
        if (renderer_)
            renderer_->synchronize();
    }
    bool flush3D(uint32_t offset, uint32_t size)
    {
        return renderer_ && renderer_->synchronize(offset, size);
    }

private:
    struct Bounds {
        int xmin, ymin, xmax, ymax; /* max exclusive */
    };
    struct Point {
        int32_t x, y;
    };
    enum class ImageKind : uint8_t {
        None,
        Color,
        MonoTransparent,
        MonoOpaque,
        Stretched
    };
    /* parameters of the memory transfer classes, which have no register of their own */
    struct Transfer {
        uint32_t out_point = 0, out_size = 0, du_dx = 0, dv_dy = 0;
        uint32_t src_size = 0, src_pitch = 0, src_offset[3] = {}, src_point = 0;
        uint32_t itm_point = 0, itm_size = 0, itm_pitch = 0;
    };
    struct Image {
        ImageKind kind = ImageKind::None;
        int       x = 0, y = 0;
        int       w_in = 0, h_in = 0, w_out = 0, h_out = 0;
        int       cx = 0, cy = 0;
        bool      noclip = false;
        /* stretched (SIFC) */
        std::vector<uint32_t> pixels;
        int32_t               dxdu = 0, dydv = 0;
        int32_t               fx = 0, fy = 0; /* 12.4 destination point */
    };

    uint32_t reg(uint32_t r) const
    {
        return regs_[(r & 0x1FFFu) >> 2];
    }
    uint32_t &reg(uint32_t r)
    {
        return regs_[(r & 0x1FFFu) >> 2];
    }
    bool bit(uint32_t r, unsigned int b) const
    {
        return ((reg(r) >> b) & 1u) != 0;
    }
    void setBits(uint32_t r, uint32_t mask, bool on)
    {
        if (on)
            reg(r) |= mask;
        else
            reg(r) &= ~mask;
    }

    uint32_t ctx() const
    {
        return reg(PGRAPH_CTX_SWITCH);
    }
    uint32_t cls() const
    {
        return (reg(PGRAPH_CTX_USER) >> 16) & 0x1Fu;
    }
    uint32_t surfaceOffsetMask() const
    {
        return zx_ ? 0x7FFFF0u : 0x3FFFF0u;
    }

    void     resetState();
    void     volatileReset();
    void     trap(uint32_t mthd, uint32_t data);
    void     raise(uint32_t intr_bits);
    bool     method(uint32_t c, uint32_t mthd, uint32_t data);
    bool     validData(uint32_t c, uint32_t mthd, uint32_t data) const;
    void     notifyMethod(uint32_t data);
    void     completeNotify();
    void     notifyCompletion(uint32_t instance, unsigned int slot, bool interrupt);
    void     chargeWork(uint64_t engine_cycles, uint64_t vram_bytes, uint32_t unit = 0);
    void     charge2D(uint64_t pixels, unsigned int source_bytes = 0);
    void     writeNotifierTo(uint32_t instance, unsigned int slot);
    uint32_t cppIn() const;

    /* state classes */
    bool methodState(uint32_t c, uint32_t mthd, uint32_t data);
    void setClip(unsigned int which, unsigned int idx, uint32_t value);
    void surfaceFormat(uint32_t data);

    /* nv3_pgraph_2d.cpp */
    bool  method2D(uint32_t c, uint32_t mthd, uint32_t data);
    bool  methodSolid(uint32_t c, uint32_t mthd, uint32_t data);
    bool  methodGdi(uint32_t mthd, uint32_t data);
    bool  methodImage(uint32_t c, uint32_t mthd, uint32_t data);
    bool  methodMemory(uint32_t c, uint32_t mthd, uint32_t data);
    Point vertex(unsigned int slot) const;
    void  setVertex(unsigned int slot, int32_t x, int32_t y);
    void  setValid(uint32_t bits)
    {
        reg(PGRAPH_VALID) |= bits;
    }
    bool         prepDraw(uint32_t required, bool noclip, uint32_t clear_after);
    Bounds       clipBounds(bool canvas_only) const;
    bool         cliprectPass(int x, int y) const;
    unsigned int surfaceFormatOf(unsigned int surface) const
    {
        return (reg(PGRAPH_SURF_FORMAT) >> (4u * surface)) & 0xFu;
    }
    unsigned int        dstFormat() const;
    static unsigned int cppOf(unsigned int format);
    uint32_t            pixelAddress(unsigned int surface, int x, int y, unsigned int cpp) const;
    uint32_t            readPixel(unsigned int surface, int x, int y) const;
    void                writePixel(unsigned int surface, int x, int y, uint32_t value);
    void                plot(int x, int y, const Color &s, const Bounds &b);
    void                fillRect(int x0, int y0, int x1, int y1, const Bounds &b);
    bool                fillUniformRect(int x0, int y0, int x1, int y1, const Color &s);
    void                drawLine(Point a, Point p, bool lin, const Bounds &b);
    void                drawTriangle(Point a, Point p, Point q, const Bounds &b);
    void                blit();
    bool                blitRgb555(Point src, Point dst, int w, int h, const Bounds &clip);
    void                startImage(ImageKind kind, uint32_t size_in, uint32_t size_out, bool noclip);
    void                imageData(uint32_t data);
    void                imagePixel(const Color &s);
    void                drawStretched();
    void                scaledFromMemory();
    void                imageToMemory();
    void                memoryToMemory();
    Color               monoColor(bool one) const;

    /* nv3_pgraph_d3d.cpp */
    bool methodD3D(uint32_t mthd, uint32_t data);
    bool methodZpoint(uint32_t mthd, uint32_t data);
    void d3dTriangles();
    void gatherTexture(const Dma &dma, uint32_t base, uint32_t size);
    void draw3D(const Gfx3D::State &state, const Gfx3D::Vertex (&v)[3]);
    void zpoint();

    const Vram                      &vram_;
    const Ramin                     &ramin_;
    Host                            &host_;
    const Gfx3D::RendererFactory     make_renderer_;
    std::function<uint64_t()>        clock_;
    std::function<uint32_t()>        memory_clock_;
    uint64_t                         deadline_ = 0;
    uint32_t                         busy_units_ = 0;
    uint32_t                         scanout_bandwidth_ = 0;
    struct Completion {
        uint32_t instance;
        unsigned int slot;
        bool interrupt;
    };
    /* A method can issue the M2MF buffer completion and the ordinary object completion. */
    std::array<Completion, 2>        completions_{};
    unsigned int                     completion_count_ = 0;
    bool                             zx_          = false;
    uint32_t                         regs_[0x800] = {};
    uint32_t                         orig_ctx_    = 0; /* CTX_SWITCH before the current method's switch */
    uint32_t                         poly_count_  = 0; /* vertices since the start of a polyline or mesh */
    uint32_t                         color0_raw_  = 0; /* BITMAP/GDI-E colour 0 as written */
    Image                            image_;
    Transfer                         xfer_;
    std::vector<uint8_t>             scratch_;
    std::unique_ptr<Gfx3D::Renderer> renderer_;
};

} // namespace Nv3

#endif
