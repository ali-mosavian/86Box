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

/* Mach64 GUI (2D drawing) engine: rectangle fills, blits, Bresenham lines, polygon fills, host data and
 * context loads. Operations run to completion when started, or as host data arrives. */

#ifndef DOSBOX_MACH64_GUI_H
#define DOSBOX_MACH64_GUI_H

#include <stdint.h>

#include <functional>

#include "../gfx3d/gfx3d.h"
#include "mach64_regs.h"

namespace Mach64
{

/** Register set differences between chip generations. */
struct GuiFeatures
{
    bool ct           = false; /* CT and later: HOST_BIG_ENDIAN_EN, POLYGON_RTEDGE_DIS */
    bool rage3d       = false; /* 3D Rage and later: trapezoids, the scaler/3D pixel source */
    bool vt_b         = false; /* VT-B/GT-B and later: DST_X_Y, DST_WIDTH_HEIGHT, packed colour/mix registers,
                                   DP_SET_GUI_ENGINE, 14-bit horizontal scissors */
    bool rage_pro     = false; /* USR_DST_PITCH, extended DP_PIX_WIDTH formats */
    bool mem_boundary = false; /* GX/CT MEM_CNTL boundary */
};

/** Scissor rectangle, inclusive. */
struct Scissors
{
    int left, right, top, bottom;
};

/** The scissors in SC_LEFT_RIGHT and SC_TOP_BOTTOM; wide: the VT-B's 14-bit horizontal fields. */
Scissors DecodeScissors(uint32_t left_right, uint32_t top_bottom, bool wide);

/** The scaler/3D unit as the pixel source that DP_SRC value SRC_SCALER_3D selects. */
class ScalerSource
{
public:
    virtual ~ScalerSource() = default;

    /** An operation starts; (x, y) is its first leading-edge pixel. */
    virtual void begin(int x, int y) = 0;
    /** Draws pixels x0 <= x < x1 of row y. */
    virtual void span(int y, int x0, int x1) = 0;
};

class GuiEngine
{
public:
    /** Pixel widths the engine addresses memory in. */
    enum class Width : uint8_t
    {
        Bits1,
        Bits4,
        Bits8,
        Bits16,
        Bits32
    };

    void setMemory(uint8_t* vram, uint32_t size);
    void setFeatures(const GuiFeatures& features)
    {
        features_ = features;
    }
    /** The scaler/3D unit, on the 3D Rage and later. */
    void setScaler(ScalerSource* scaler)
    {
        scaler_ = scaler;
    }
    /** Runs before an operation touches video memory, so deferred 3D drawing reaches it first. */
    void setBeforeMemoryAccess(std::function<void()> hook)
    {
        before_memory_access_ = std::move(hook);
    }
    /** Offered each solid fill first; true when it filled the bytes, as a renderer holding them does. */
    void setFill(std::function<bool(const Gfx3D::Fill&)> fill)
    {
        fill_ = std::move(fill);
    }
    /** Draw engine writes below this byte offset are dropped (MEM_CNTL boundary); 0 disables it. */
    void setMemoryBoundary(uint32_t bytes)
    {
        boundary_ = bytes;
    }
    /** Free entries GUI_STAT reports: commands run as they are written, so the whole FIFO is always free. */
    void setFifoSize(unsigned int entries)
    {
        fifo_size_ = entries;
    }
    void reset();

    /** Whether the block 0 register index belongs to the engine. */
    static bool handles(unsigned int reg);
    /** Whether writing the register starts an operation. */
    static bool initiates(unsigned int reg);

    /** Writes the bytes of value selected by byte_mask (0x000000FF is byte 0). */
    void     write(unsigned int reg, uint32_t value, uint32_t byte_mask = 0xFFFFFFFFu);
    uint32_t read(unsigned int reg) const;

    /** Drops the operation under way, as clearing GUI_ENGINE_ENABLE does. */
    void abort()
    {
        op_ = Op::None;
    }

    /** An operation is waiting for host data. */
    bool busy() const
    {
        return op_ != Op::None;
    }

    /** Feeds bits (8, 16 or 32) of host data to the operation under way. */
    void hostData(uint32_t value, unsigned int bits);

private:
    enum class Op : uint8_t
    {
        None,
        Rect,
        Line
    };

    struct Run
    {
        Width        dst_width, src_width, host_width;
        uint32_t     dst_offset, src_offset, poly_offset; /* pixels */
        uint32_t     dst_pitch, src_pitch;                /* pixels */
        unsigned int mix_fg, mix_bg;
        unsigned int source_bg, source_fg, source_mix;
        bool         source_host;
        Scissors     scissors;
        int          xinc, yinc;
        uint8_t      pattern[8][8];
        uint32_t     pattern_4x2[2][4];
        uint32_t     pattern_8x1[8];
        uint8_t      brush[8][8];

        /* rectangle */
        int          dst_x, dst_y, dst_x_start, dst_y_start;
        int          width, height, x_count;
        int          src_x, src_y, src_x_start, src_y_start;
        int          src_x_count, src_y_count;
        int          src_width1, src_height1, src_width2, src_height2;
        unsigned int rot, rot0;
        bool         poly_draw;
        bool         row_ended;

        /* line */
        int err, inc, dec;
    };

    uint32_t pixelWidthCode(unsigned int field) const;
    void     storeRegister(unsigned int reg, uint32_t value);
    void     setEngineDefaults();
    void     loadContext();
    void     prepare();
    void     startRect();
    void     startLine();
    void     startTrajectory(uint32_t lnth);
    void     startTrapezoid(bool load_trail_x);
    bool     scalerSourced() const;
    void     shadeRect();
    void     shadeLine();
    bool     solidFill(Gfx3D::Fill& fill) const;
    void     finishRect();
    void     touchMemory();
    void     runToEnd();
    bool     rectPixel(uint32_t host);
    bool     linePixel(uint32_t host);
    bool     lineErrorPositive() const;
    /** Where the line's current pixel goes; false when this step draws none. */
    bool     linePosition(int& x) const;
    /** Moves the line on a pixel; true when it has ended. */
    bool     lineStep();
    bool     pixel(uint32_t host)
    {
        return op_ == Op::Line ? linePixel(host) : rectPixel(host);
    }

    uint32_t     readPixel(uint32_t addr, Width width) const;
    void         writePixel(uint32_t addr, Width width, uint32_t value);
    uint32_t     mix(unsigned int mode, uint32_t src, uint32_t dst) const;
    uint32_t     average(uint32_t src, uint32_t dst) const;
    bool         colorCompare(uint32_t src, uint32_t dst) const;
    uint32_t     sourcePixel(unsigned int source, int x, int y, uint32_t host, int src_x, int src_y, bool rotate);
    void         drawPixel(int x, int y, uint32_t host, int mono, int src_x, int src_y, bool rotate);
    unsigned int hostPixels(uint32_t value, unsigned int bits, uint32_t* out, uint8_t* byte_of) const;

    uint8_t*    vram_      = nullptr;
    uint32_t    vram_mask_ = 0;
    uint32_t    boundary_  = 0;
    uint32_t    fifo_size_ = 0;
    GuiFeatures features_;
    uint32_t    reg_[0x100] = {};
    Op          op_         = Op::None;
    Run         run_        = {};
    int         trail_x_    = 0; /* the trapezoid trailing edge, kept between trapezoids */

    ScalerSource*         scaler_ = nullptr;
    std::function<void()> before_memory_access_;
    std::function<bool(const Gfx3D::Fill&)> fill_;
};

} // namespace Mach64

#endif
