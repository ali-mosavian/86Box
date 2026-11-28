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

#include "mach64_gui.h"

#include <string.h>

#include <algorithm>

namespace Mach64
{

namespace
{

int SignExtend(uint32_t v, unsigned int bits)
{
    const uint32_t m = 1u << (bits - 1);
    v &= (m << 1) - 1;
    return (int)((v ^ m) - m);
}

unsigned int PixelBits(GuiEngine::Width w)
{
    switch(w)
    {
    case GuiEngine::Width::Bits1:
        return 1;
    case GuiEngine::Width::Bits4:
        return 4;
    case GuiEngine::Width::Bits8:
        return 8;
    case GuiEngine::Width::Bits16:
        return 16;
    default:
        return 32;
    }
}

/* DP_PIX_WIDTH codes 0-7: 1, 4, 8, 15, 16, 24 (drawn as 32), 32 bpp and RGB332 */
const GuiEngine::Width kWidths[8] = { GuiEngine::Width::Bits1,  GuiEngine::Width::Bits4,  GuiEngine::Width::Bits8,
                                      GuiEngine::Width::Bits16, GuiEngine::Width::Bits16, GuiEngine::Width::Bits32,
                                      GuiEngine::Width::Bits32, GuiEngine::Width::Bits8 };

uint32_t OffsetPixels(uint32_t off_pitch, GuiEngine::Width w)
{
    const uint32_t bytes = (off_pitch & 0xFFFFFu) << 3;
    switch(w)
    {
    case GuiEngine::Width::Bits1:
        return bytes << 3;
    case GuiEngine::Width::Bits4:
        return bytes << 1;
    case GuiEngine::Width::Bits8:
        return bytes;
    case GuiEngine::Width::Bits16:
        return bytes >> 1;
    default:
        return bytes >> 2;
    }
}

/* register slots of a context save area, after CONTEXT_MASK and a reserved dword */
const uint16_t kContextRegs[28] = { 0,
                                    0,
                                    DST_OFF_PITCH,
                                    DST_Y_X,
                                    DST_HEIGHT_WIDTH,
                                    DST_BRES_ERR,
                                    DST_BRES_INC,
                                    DST_BRES_DEC,
                                    SRC_OFF_PITCH,
                                    SRC_Y_X,
                                    SRC_HEIGHT1_WIDTH1,
                                    SRC_Y_X_START,
                                    SRC_HEIGHT2_WIDTH2,
                                    PAT_REG0,
                                    PAT_REG1,
                                    SC_LEFT_RIGHT,
                                    SC_TOP_BOTTOM,
                                    DP_BKGD_CLR,
                                    DP_FRGD_CLR,
                                    DP_WRITE_MASK,
                                    DP_CHAIN_MASK,
                                    DP_PIX_WIDTH,
                                    DP_MIX,
                                    DP_SRC,
                                    CLR_CMP_CLR,
                                    CLR_CMP_MSK,
                                    CLR_CMP_CNTL,
                                    GUI_TRAJ_CNTL };

const uint32_t kXMask = 0x1FFFu;
const uint32_t kYMask = 0x7FFFu;

uint32_t SetX(uint32_t yx, uint32_t x)
{
    return (yx & 0xFFFFu) | ((x & kXMask) << 16);
}
uint32_t SetY(uint32_t yx, uint32_t y)
{
    return (yx & 0xFFFF0000u) | (y & kYMask);
}

const int kMaxEdgeSteps = 0x2000; /* one pass over the coordinate range, in case DEC does not bring ERR down */

/** A trapezoid edge stepped by the Bresenham terms of DST_BRES_* or TRAIL_BRES_*. */
struct Edge
{
    int  x, err, inc, dec, dir;
    bool zero_steps; /* an error of zero takes a step */

    /** Moves to the next row; returns the X steps taken. */
    int advance()
    {
        err += inc;
        int steps = 0;
        while((err > 0 || (err == 0 && zero_steps)) && steps < kMaxEdgeSteps)
        {
            x += dir;
            err += dec;
            steps++;
        }
        return steps;
    }
};

/* BRES_SIGN_AUTO: zero steps on X-major edges going up and Y-major edges going left */
Edge MakeEdge(int x, uint32_t err, uint32_t inc, uint32_t dec, bool x_dir, uint32_t dst_cntl, uint32_t sign_bit)
{
    Edge e;
    e.x   = x;
    e.err = SignExtend(err, 18);
    e.inc = SignExtend(inc, 18);
    e.dec = SignExtend(dec, 18);
    e.dir = x_dir ? 1 : -1;
    if(dst_cntl & BRES_SIGN_AUTO)
        e.zero_steps = e.inc > -e.dec ? !(dst_cntl & DST_Y_DIR) : !x_dir;
    else
        e.zero_steps = !(dst_cntl & sign_bit);
    return e;
}

} // namespace

Scissors DecodeScissors(uint32_t left_right, uint32_t top_bottom, bool wide)
{
    const unsigned int bits = wide ? 14 : 13;
    Scissors           s;
    s.left   = SignExtend(left_right, bits);
    s.right  = SignExtend(left_right >> 16, bits);
    s.top    = SignExtend(top_bottom, 15);
    s.bottom = SignExtend(top_bottom >> 16, 15);
    return s;
}

void GuiEngine::setMemory(uint8_t* vram, uint32_t size)
{
    vram_      = vram;
    vram_mask_ = size ? size - 1 : 0;
}

void GuiEngine::reset()
{
    memset(reg_, 0, sizeof(reg_));
    reg_[SC_LEFT_RIGHT] = 0x0FFF0000u; /* widest signed scissors */
    reg_[SC_TOP_BOTTOM] = 0x3FFF0000u;
    reg_[DP_WRITE_MASK] = 0xFFFFFFFFu;
    op_                 = Op::None;
    trail_x_            = 0;
}

bool GuiEngine::handles(unsigned int reg)
{
    return (reg >= DST_OFF_PITCH && reg <= LEAD_BRES_LNTH) || (reg >= SRC_OFF_PITCH && reg <= SRC_CNTL) ||
           (reg >= HOST_DATA0 && reg <= HOST_CNTL) || (reg >= PAT_REG0 && reg <= PAT_CNTL) ||
           (reg >= SC_LEFT && reg <= DP_SET_GUI_ENGINE) || (reg >= CLR_CMP_CLR && reg <= CLR_CMP_CNTL) ||
           reg == FIFO_STAT || reg == CONTEXT_MASK || reg == CONTEXT_LOAD_CNTL || reg == GUI_TRAJ_CNTL ||
           reg == GUI_STAT;
}

bool GuiEngine::initiates(unsigned int reg)
{
    switch(reg)
    {
    case DST_WIDTH:
    case DST_HEIGHT_WIDTH:
    case DST_X_WIDTH:
    case DST_WIDTH_HEIGHT:
    case DST_BRES_LNTH:
    case LEAD_BRES_LNTH:
        return true;
    default:
        return false;
    }
}

uint32_t GuiEngine::read(unsigned int reg) const
{
    const uint32_t yx = reg_[DST_Y_X], hw = reg_[DST_HEIGHT_WIDTH];
    switch(reg)
    {
    case DST_X:
        return (yx >> 16) & kXMask;
    case DST_Y:
        return yx & kYMask;
    case DST_WIDTH:
        return (hw >> 16) & kXMask;
    case DST_HEIGHT:
        return hw & kYMask;
    case DST_X_WIDTH:
        return ((yx >> 16) & kXMask) | (hw & 0x1FFF0000u);
    case DST_X_Y:
        return features_.vt_b ? (yx >> 16) | (yx << 16) : 0;
    case DST_WIDTH_HEIGHT:
        return features_.vt_b ? (hw >> 16) | (hw << 16) : 0;
    case SRC_X:
        return (reg_[SRC_Y_X] >> 16) & kXMask;
    case SRC_Y:
        return reg_[SRC_Y_X] & kYMask;
    case SRC_WIDTH1:
        return (reg_[SRC_HEIGHT1_WIDTH1] >> 16) & kXMask;
    case SRC_HEIGHT1:
        return reg_[SRC_HEIGHT1_WIDTH1] & kYMask;
    case SRC_X_START:
        return (reg_[SRC_Y_X_START] >> 16) & kXMask;
    case SRC_Y_START:
        return reg_[SRC_Y_X_START] & kYMask;
    case SRC_WIDTH2:
        return (reg_[SRC_HEIGHT2_WIDTH2] >> 16) & kXMask;
    case SRC_HEIGHT2:
        return reg_[SRC_HEIGHT2_WIDTH2] & kYMask;
    case SC_LEFT:
        return reg_[SC_LEFT_RIGHT] & 0x3FFFu;
    case SC_RIGHT:
        return (reg_[SC_LEFT_RIGHT] >> 16) & 0x3FFFu;
    case SC_TOP:
        return reg_[SC_TOP_BOTTOM] & kYMask;
    case SC_BOTTOM:
        return (reg_[SC_TOP_BOTTOM] >> 16) & kYMask;
    case DP_FRGD_CLR_MIX:
        return features_.vt_b ? (reg_[DP_FRGD_CLR] & 0xFFFFu) | (((reg_[DP_MIX] >> 16) & 0x1Fu) << 16) |
                                    ((reg_[DP_MIX] & 0x1Fu) << 24)
                              : 0;
    case DP_FRGD_BKGD_CLR:
        return features_.vt_b ? (reg_[DP_FRGD_CLR] & 0xFFFFu) | (reg_[DP_BKGD_CLR] << 16) : 0;
    case DST_Y_X_ALIAS:
        return yx;
    case LEAD_BRES_LNTH:
        return reg_[DST_BRES_LNTH];
    case GUI_TRAJ_CNTL:
        return (reg_[DST_CNTL] & 0xFFFFu) | ((reg_[SRC_CNTL] & 0xFFu) << 16) | ((reg_[PAT_CNTL] & 7u) << 24) |
               ((reg_[HOST_CNTL] & HOST_BYTE_ALIGN) << 28) | ((reg_[HOST_CNTL] & HOST_BIG_ENDIAN_EN) << 28);
    case FIFO_STAT:
        return 0;
    case GUI_STAT:
    {
        const int      x = SignExtend(yx >> 16, 13), y = SignExtend(yx, 15);
        const Scissors sc = DecodeScissors(reg_[SC_LEFT_RIGHT], reg_[SC_TOP_BOTTOM], features_.vt_b);
        uint32_t       v  = busy() ? GUI_ACTIVE : 0;
        v |= (x < sc.left ? 0x100u : 0) | (x > sc.right ? 0x200u : 0) | (y < sc.top ? 0x400u : 0) |
             (y > sc.bottom ? 0x800u : 0);
        return v | (fifo_size_ << GUI_FIFO_SHIFT);
    }
    default:
        if(reg >= HOST_DATA0 && reg <= HOST_DATAF)
            return 0;
        return reg < 0x100 ? reg_[reg] : 0;
    }
}

void GuiEngine::storeRegister(unsigned int reg, uint32_t v)
{
    uint32_t& yx   = reg_[DST_Y_X];
    uint32_t& hw   = reg_[DST_HEIGHT_WIDTH];
    uint32_t& lnth = reg_[DST_BRES_LNTH];
    /* DST_WIDTH and the low bits of DST_BRES_LNTH are one register */
    auto set_width = [&](uint32_t w)
    {
        hw   = (hw & 0xFFFFu) | ((w & kXMask) << 16);
        lnth = (lnth & ~kYMask) | (w & kXMask);
    };

    switch(reg)
    {
    case DST_X:
        yx = SetX(yx, v);
        break;
    case DST_Y:
        yx = SetY(yx, v);
        break;
    case DST_Y_X:
    case DST_Y_X_ALIAS:
        yx = v & 0x1FFF7FFFu;
        break;
    case LEAD_BRES_LNTH:
        lnth = v;
        break;
    case DST_WIDTH:
        set_width(v);
        break;
    case DST_HEIGHT:
        hw = SetY(hw, v);
        break;
    case DST_HEIGHT_WIDTH:
        hw = SetY(hw, v);
        set_width(v >> 16);
        break;
    case DST_X_WIDTH:
        yx = SetX(yx, v);
        set_width(v >> 16);
        break;
    case DST_BRES_LNTH:
        lnth = v & kYMask;
        hw   = (hw & 0xFFFFu) | ((v & kXMask) << 16);
        break;
    case DST_X_Y:
        if(features_.vt_b)
            yx = ((v & kXMask) << 16) | ((v >> 16) & kYMask);
        break;
    case DST_WIDTH_HEIGHT:
        if(features_.vt_b)
        {
            hw = SetY(hw, v >> 16);
            set_width(v);
        }
        break;
    case SRC_X:
        reg_[SRC_Y_X] = SetX(reg_[SRC_Y_X], v);
        break;
    case SRC_Y:
        reg_[SRC_Y_X] = SetY(reg_[SRC_Y_X], v);
        break;
    case SRC_Y_X:
        reg_[SRC_Y_X] = v & 0x1FFF7FFFu;
        break;
    case SRC_WIDTH1:
        reg_[SRC_HEIGHT1_WIDTH1] = SetX(reg_[SRC_HEIGHT1_WIDTH1], v);
        break;
    case SRC_HEIGHT1:
        reg_[SRC_HEIGHT1_WIDTH1] = SetY(reg_[SRC_HEIGHT1_WIDTH1], v);
        break;
    case SRC_HEIGHT1_WIDTH1:
        reg_[SRC_HEIGHT1_WIDTH1] = v & 0x1FFF7FFFu;
        break;
    case SRC_X_START:
        reg_[SRC_Y_X_START] = SetX(reg_[SRC_Y_X_START], v);
        break;
    case SRC_Y_START:
        reg_[SRC_Y_X_START] = SetY(reg_[SRC_Y_X_START], v);
        break;
    case SRC_Y_X_START:
        reg_[SRC_Y_X_START] = v & 0x1FFF7FFFu;
        break;
    case SRC_WIDTH2:
        reg_[SRC_HEIGHT2_WIDTH2] = SetX(reg_[SRC_HEIGHT2_WIDTH2], v);
        break;
    case SRC_HEIGHT2:
        reg_[SRC_HEIGHT2_WIDTH2] = SetY(reg_[SRC_HEIGHT2_WIDTH2], v);
        break;
    case SRC_HEIGHT2_WIDTH2:
        reg_[SRC_HEIGHT2_WIDTH2] = v & 0x1FFF7FFFu;
        break;
    case SC_LEFT:
        reg_[SC_LEFT_RIGHT] = (reg_[SC_LEFT_RIGHT] & 0xFFFF0000u) | (v & 0x3FFFu);
        break;
    case SC_RIGHT:
        reg_[SC_LEFT_RIGHT] = (reg_[SC_LEFT_RIGHT] & 0xFFFFu) | ((v & 0x3FFFu) << 16);
        break;
    case SC_LEFT_RIGHT:
        reg_[SC_LEFT_RIGHT] = v & 0x3FFF3FFFu;
        break;
    case SC_TOP:
        reg_[SC_TOP_BOTTOM] = (reg_[SC_TOP_BOTTOM] & 0xFFFF0000u) | (v & kYMask);
        break;
    case SC_BOTTOM:
        reg_[SC_TOP_BOTTOM] = (reg_[SC_TOP_BOTTOM] & 0xFFFFu) | ((v & kYMask) << 16);
        break;
    case SC_TOP_BOTTOM:
        reg_[SC_TOP_BOTTOM] = v & 0x7FFF7FFFu;
        break;
    case DP_FRGD_CLR_MIX:
        if(features_.vt_b)
        {
            reg_[DP_FRGD_CLR] = (reg_[DP_FRGD_CLR] & 0xFFFF0000u) | (v & 0xFFFFu);
            reg_[DP_MIX]      = (((v >> 16) & 0x1Fu) << 16) | ((v >> 24) & 0x1Fu);
        }
        break;
    case DP_FRGD_BKGD_CLR:
        if(features_.vt_b)
        {
            reg_[DP_FRGD_CLR] = (reg_[DP_FRGD_CLR] & 0xFFFF0000u) | (v & 0xFFFFu);
            reg_[DP_BKGD_CLR] = (reg_[DP_BKGD_CLR] & 0xFFFF0000u) | (v >> 16);
        }
        break;
    case USR_DST_PITCH:
        if(features_.rage_pro)
            reg_[reg] = v;
        break;
    case DP_SET_GUI_ENGINE:
    case DP_SET_GUI_ENGINE2:
        if(features_.vt_b)
            reg_[reg] = v;
        break;
    case GUI_TRAJ_CNTL:
        reg_[DST_CNTL]  = (reg_[DST_CNTL] & 0xFFFF0000u) | (v & 0xFFFFu);
        reg_[SRC_CNTL]  = (reg_[SRC_CNTL] & ~0xFFu) | ((v >> 16) & 0xFFu);
        reg_[PAT_CNTL]  = (v >> 24) & 7u;
        reg_[HOST_CNTL] = (reg_[HOST_CNTL] & ~HOST_BYTE_ALIGN) | ((v >> 28) & HOST_BYTE_ALIGN);
        if(features_.ct)
            reg_[HOST_CNTL] = (reg_[HOST_CNTL] & ~HOST_BIG_ENDIAN_EN) | ((v >> 28) & HOST_BIG_ENDIAN_EN);
        break;
    case FIFO_STAT:
    case GUI_STAT:
        break;
    default:
        if(reg < 0x100)
            reg_[reg] = v;
        break;
    }
}

void GuiEngine::write(unsigned int reg, uint32_t value, uint32_t byte_mask)
{
    if(reg >= HOST_DATA0 && reg <= HOST_DATAF)
    {
        unsigned int shift = 0, bits = 0;
        while(shift < 32 && !((byte_mask >> shift) & 0xFFu))
            shift += 8;
        for(unsigned int s = shift; s < 32 && ((byte_mask >> s) & 0xFFu); s += 8)
            bits += 8;
        if(bits)
            hostData(value >> shift, bits);
        return;
    }
    /* RRG-G02700 5-33: another engine register ends an operation still owed host data, with garbage pixels */
    if(op_ != Op::None && run_.source_host)
        runToEnd();

    const uint32_t merged = (read(reg) & ~byte_mask) | (value & byte_mask);
    const bool     top    = (byte_mask & 0xFF000000u) != 0;
    storeRegister(reg, merged);

    switch(reg)
    {
    case DST_WIDTH:
    case DST_HEIGHT_WIDTH:
    case DST_X_WIDTH:
        if(top && !(merged & 0x80000000u))
            startRect();
        break;
    case DST_WIDTH_HEIGHT:
        if(top && features_.vt_b)
            startRect();
        break;
    case DST_BRES_LNTH:
    case LEAD_BRES_LNTH:
        if(top)
            startTrajectory(merged);
        break;
    case DP_SET_GUI_ENGINE:
        if(features_.vt_b)
            setEngineDefaults();
        break;
    case CONTEXT_LOAD_CNTL:
        if(byte_mask & 0x00FF0000u)
            loadContext();
        break;
    default:
        break;
    }
}

uint32_t GuiEngine::pixelWidthCode(unsigned int field) const
{
    field &= features_.rage_pro ? 15u : 7u;
    if(features_.rage_pro)
    {
        switch(field)
        {
        case 7:
        case 8:
        case 9:
            return 2; /* RGB332, Y8, RGB8: bytes */
        case 11:
        case 12:
        case 14:
            return 6; /* YUV and ARGB formats: dwords */
        case 15:
            return 4; /* ARGB4444 */
        default:
            break;
        }
    }
    return field & 7u;
}

void GuiEngine::setEngineDefaults()
{
    static const unsigned int pitches[16] = { 320,  320,  352,  384, 640, 800,  896, 512,
                                              1024, 1152, 1280, 400, 832, 1600, 448, 2048 };
    /* DP_SRC, DP_MIX and GUI_TRAJ_CNTL for each DRAWING_COMBO */
    static const uint32_t combos[16][3] = { { 0, 0, 0 },
                                            { 0x00100, 0x70003, 0x00000023 },
                                            { 0x00200, 0x70007, 0x00000003 },
                                            { 0x20100, 0x70007, 0x00000003 },
                                            { 0x00100, 0x70007, 0x00000003 },
                                            { 0x10100, 0x70007, 0x01000003 },
                                            { 0x00100, 0x70007, 0x00000003 },
                                            { 0x00300, 0x70007, 0x00030003 },
                                            { 0x00300, 0x70007, 0x00000000 },
                                            { 0x00300, 0x70007, 0x00000001 },
                                            { 0x00300, 0x70007, 0x00000002 },
                                            { 0x00300, 0x70007, 0x00000003 },
                                            { 0x20100, 0x70003, 0x1004001B },
                                            { 0x20100, 0x70003, 0x0004001B },
                                            { 0, 0, 0 },
                                            { 0x00300, 0x70007, 0x0004001B } };
    const uint32_t        v             = reg_[DP_SET_GUI_ENGINE];

    reg_[DST_Y_X]          = 0;
    reg_[DST_HEIGHT_WIDTH] = 0;
    reg_[SRC_Y_X]          = 0;
    reg_[SC_TOP_BOTTOM]    = 0x3FFF0000u;
    reg_[SC_LEFT_RIGHT]    = 0x1FFF0000u;
    reg_[DP_WRITE_MASK]    = 0xFFFFFFFFu;
    reg_[CLR_CMP_CLR]      = 0;
    reg_[CLR_CMP_CNTL]     = 0;
    reg_[SRC_Y_X_START]    = 0;
    reg_[SRC_CNTL] &= ~((3u << 13) | SRC_8X8X8_BRUSH | SRC_8X8X8_BRUSH_LOADED);
    reg_[DST_CNTL] &= ~(7u << 13);

    /* SET_BUS_MASTER_OP 25:24, SET_BUS_MASTER_EN 26 and SET_BUS_MASTER_SYNC 27 */
    reg_[SRC_CNTL] = (reg_[SRC_CNTL] & ~(0xFu << 8)) | (((v >> 24) & 3u) << BUS_MASTER_OP_SHIFT) |
                     (((v >> 26) & 1u) ? BUS_MASTER_EN : 0u) | (((v >> 27) & 1u) ? BUS_MASTER_SYNC : 0u);

    const uint32_t width = (v >> 3) & 7u;
    reg_[DP_PIX_WIDTH]   = (reg_[DP_PIX_WIDTH] & (1u << 13)) | width | ((v & (1u << 6)) ? width << 8 : 0);

    uint32_t           dst         = (0x40000u * ((v >> 7) & 3u)) & 0xFFFFFu;
    const unsigned int pitch_index = (v >> 10) & 15u, scale = (v & (1u << 14)) ? 2 : 1;
    if(features_.rage_pro && !pitch_index)
        dst |= ((reg_[USR_DST_PITCH] * scale) & 0x3FFu) << 22;
    else
        dst |= ((pitches[pitch_index] * scale) / 8) << 22;
    reg_[DST_OFF_PITCH] = dst;
    reg_[SRC_OFF_PITCH] = (v & (1u << 15)) ? dst : 0;

    switch((v >> 16) & 3u)
    {
    case 0:
        reg_[SRC_HEIGHT1_WIDTH1] = reg_[SRC_HEIGHT2_WIDTH2] = 0x00080008u;
        break;
    case 1:
        reg_[SRC_HEIGHT1_WIDTH1] = reg_[SRC_HEIGHT2_WIDTH2] = 0x00200001u;
        break;
    case 2:
        reg_[SRC_HEIGHT1_WIDTH1] = reg_[SRC_HEIGHT2_WIDTH2] = 0x00180008u;
        break;
    default:
        break;
    }

    const uint32_t* combo = combos[(v >> 20) & 15u];
    if(combo[1])
    {
        reg_[DP_SRC] = combo[0];
        reg_[DP_MIX] = combo[1];
        storeRegister(GUI_TRAJ_CNTL, combo[2]);
    }
}

void GuiEngine::loadContext()
{
    uint32_t cntl = reg_[CONTEXT_LOAD_CNTL];
    if(cntl & 0x80000000u)
        return;

    touchMemory();
    const uint32_t chunks = (vram_mask_ + 1) >> 8;
    for(uint32_t guard = 0; ((cntl >> 16) & 3u) && chunks && guard < chunks; guard++)
    {
        const uint32_t addr = ((chunks - 1 - ((cntl & 0x7FFFu) % chunks)) << 8) & vram_mask_;
        const uint32_t mask = readPixel(addr >> 2, Width::Bits32);
        reg_[CONTEXT_MASK]  = mask;
        for(unsigned int e = 2; e < 28; e++)
            if(mask & (1u << e))
                storeRegister(kContextRegs[e], readPixel((addr >> 2) + e, Width::Bits32));

        const unsigned int cmd = (cntl >> 16) & 3u;
        if(cmd == 2)
            startRect();
        else if(cmd == 3)
            startTrajectory(reg_[DST_BRES_LNTH] & ~LINE_DIS);
        cntl = readPixel((addr + 0x70) >> 2, Width::Bits32);
    }
    reg_[CONTEXT_LOAD_CNTL] = cntl;
}

void GuiEngine::prepare()
{
    Run&           r   = run_;
    const uint32_t pix = reg_[DP_PIX_WIDTH];
    r.dst_width        = kWidths[pixelWidthCode(pix)];
    r.src_width        = kWidths[pixelWidthCode(pix >> 8)];
    r.host_width       = kWidths[pixelWidthCode(pix >> 16)];

    r.src_pitch  = (reg_[SRC_OFF_PITCH] >> 22) << 3;
    r.src_offset = OffsetPixels(reg_[SRC_OFF_PITCH], r.src_width);
    r.dst_pitch  = (reg_[DST_OFF_PITCH] >> 22) << 3;
    r.dst_offset = OffsetPixels(reg_[DST_OFF_PITCH], r.dst_width);
    /* the polygon boundary is an implicit 1 bpp source */
    r.poly_offset = OffsetPixels(reg_[SRC_OFF_PITCH], Width::Bits1);

    r.mix_fg      = (reg_[DP_MIX] >> 16) & 0x1Fu;
    r.mix_bg      = reg_[DP_MIX] & 0x1Fu;
    r.source_bg   = reg_[DP_SRC] & 7u;
    r.source_fg   = (reg_[DP_SRC] >> 8) & 7u;
    r.source_mix  = (reg_[DP_SRC] >> 16) & 7u;
    r.source_host = r.source_bg == SRC_HOST_DATA || r.source_fg == SRC_HOST_DATA || r.source_mix == MONO_SRC_HOST;

    const bool     lsb_first = (pix & DP_BYTE_PIX_ORDER) != 0;
    const uint32_t p0 = reg_[PAT_REG0], p1 = reg_[PAT_REG1];
    for(unsigned int y = 0; y < 8; y++)
        for(unsigned int x = 0; x < 8; x++)
        {
            const uint32_t row = (y & 4) ? p1 : p0;
            r.pattern[y][x]    = (row >> ((lsb_first ? x : 7 - x) + ((y & 3) << 3))) & 1u;
        }
    for(unsigned int i = 0; i < 4; i++)
    {
        r.pattern_4x2[0][i]  = (p0 >> (i * 8)) & 0xFFu;
        r.pattern_4x2[1][i]  = (p1 >> (i * 8)) & 0xFFu;
        r.pattern_8x1[i]     = (p0 >> (i * 8)) & 0xFFu;
        r.pattern_8x1[i + 4] = (p1 >> (i * 8)) & 0xFFu;
    }

    r.scissors = DecodeScissors(reg_[SC_LEFT_RIGHT], reg_[SC_TOP_BOTTOM], features_.vt_b);

    r.xinc      = (reg_[DST_CNTL] & DST_X_DIR) ? 1 : -1;
    r.yinc      = (reg_[DST_CNTL] & DST_Y_DIR) ? 1 : -1;
    r.row_ended = false;
    r.poly_draw = false;
}

void GuiEngine::startRect()
{
    prepare();
    Run& r  = run_;
    r.dst_x = r.dst_y = 0;
    r.dst_x_start     = SignExtend(reg_[DST_Y_X] >> 16, 13);
    r.dst_y_start     = SignExtend(reg_[DST_Y_X], 15);
    r.width           = (reg_[DST_HEIGHT_WIDTH] >> 16) & kXMask;
    r.height          = reg_[DST_HEIGHT_WIDTH] & kYMask;
    r.x_count         = r.width;

    const uint32_t src_cntl = reg_[SRC_CNTL];
    r.src_x = r.src_y = 0;
    r.src_x_start     = SignExtend(reg_[SRC_Y_X] >> 16, 13);
    r.src_y_start     = SignExtend(reg_[SRC_Y_X], 15);
    r.src_width1      = (reg_[SRC_HEIGHT1_WIDTH1] >> 16) & kXMask;
    r.src_height1     = reg_[SRC_HEIGHT1_WIDTH1] & kYMask;
    r.src_width2      = (reg_[SRC_HEIGHT2_WIDTH2] >> 16) & kXMask;
    r.src_height2     = reg_[SRC_HEIGHT2_WIDTH2] & kYMask;
    r.src_x_count     = (src_cntl & SRC_LINEAR_EN) ? 0x7FFFFFF : r.src_width1;
    r.src_y_count     = (src_cntl & SRC_PATT_EN) ? r.src_height1 : 0x7FFFFFF;

    if(!r.width || !r.height)
    {
        op_ = Op::None;
        return;
    }
    if(scalerSourced())
    {
        shadeRect();
        return;
    }
    Gfx3D::Fill fill;
    if(solidFill(fill))
    {
        if(!(fill_ && fill_(fill)))
        {
            touchMemory();
            Gfx3D::FillMemory(Gfx3D::Memory{ vram_, vram_mask_ + 1 }, fill);
        }
        finishRect();
        return;
    }
    touchMemory();

    if((src_cntl & SRC_8X8X8_BRUSH) && !(src_cntl & SRC_8X8X8_BRUSH_LOADED))
        for(unsigned int y = 0; y < 8; y++)
            for(unsigned int x = 0; x < 8; x++)
                r.brush[y][x] = (uint8_t)readPixel((r.src_offset & ~7u) + y * 8 + x, Width::Bits8);

    /* packed 24 bpp: the colour component under the first byte */
    r.rot0 = ((((reg_[DST_CNTL] >> DST_24_ROT_SHIFT) & 7u) * 4) + ((unsigned int)r.dst_x_start & 3u)) % 3;
    r.rot  = r.rot0;

    op_ = Op::Rect;
    if(!r.source_host)
        runToEnd();
}

void GuiEngine::startLine()
{
    prepare();
    Run& r    = run_;
    r.dst_x   = SignExtend(reg_[DST_Y_X] >> 16, 13);
    r.dst_y   = SignExtend(reg_[DST_Y_X], 15);
    r.src_x   = SignExtend(reg_[SRC_Y_X] >> 16, 13);
    r.src_y   = SignExtend(reg_[SRC_Y_X], 15);
    r.x_count = reg_[DST_BRES_LNTH] & kYMask;
    r.err     = SignExtend(reg_[DST_BRES_ERR], 18);
    r.inc     = SignExtend(reg_[DST_BRES_INC], 18);
    r.dec     = SignExtend(reg_[DST_BRES_DEC], 18);

    if(!r.x_count)
    {
        op_ = Op::None;
        return;
    }
    op_ = Op::Line;
    if(scalerSourced())
    {
        shadeLine();
        return;
    }
    touchMemory();
    if(!r.source_host)
        runToEnd();
}

void GuiEngine::startTrajectory(uint32_t lnth)
{
    if(features_.rage3d && (lnth & DRAW_TRAP))
        startTrapezoid((lnth & LINE_DIS) != 0);
    else if(!(lnth & LINE_DIS))
        startLine();
}

/* Rows of pixels from the leading edge up to, not including, the trailing edge; the 3D Rage draws triangles
 * as two of them. The edges stop on the row after the trapezoid, where a following one continues them. */
void GuiEngine::startTrapezoid(bool load_trail_x)
{
    prepare();
    const Run&     r    = run_;
    const uint32_t cntl = reg_[DST_CNTL], lnth = reg_[DST_BRES_LNTH];
    if(load_trail_x)
        trail_x_ = SignExtend(lnth >> 16, 13);

    Edge       lead          = MakeEdge(SignExtend(reg_[DST_Y_X] >> 16, 13), reg_[DST_BRES_ERR], reg_[DST_BRES_INC],
                                        reg_[DST_BRES_DEC], (cntl & DST_X_DIR) != 0, cntl, DST_BRES_SIGN);
    Edge       trail         = MakeEdge(trail_x_, reg_[TRAIL_BRES_ERR], reg_[TRAIL_BRES_INC], reg_[TRAIL_BRES_DEC],
                                        (cntl & TRAIL_X_DIR) != 0, cntl, TRAIL_BRES_SIGN);
    const bool left_to_right = (cntl & TRAP_FILL_DIR) != 0;
    const bool shaded        = scalerSourced();
    int        y             = SignExtend(reg_[DST_Y_X], 15);
    if(shaded)
        scaler_->begin(lead.x, y);
    else
        touchMemory();

    for(uint32_t row = lnth & kYMask; row > 0; row--)
    {
        const int x0 = left_to_right ? lead.x : trail.x + 1;
        const int x1 = left_to_right ? trail.x : lead.x + 1;
        if(shaded)
            scaler_->span(y, x0, x1);
        else
            for(int x = x0; x < x1; x++)
                drawPixel(x, y, 0, r.source_mix == MONO_SRC_PATTERN ? r.pattern[y & 7][x & 7] : 1, 0, 0, false);
        lead.advance();
        trail.advance();
        y += r.yinc;
    }

    reg_[DST_Y_X]        = (((uint32_t)lead.x & kXMask) << 16) | ((uint32_t)y & kYMask);
    reg_[DST_BRES_ERR]   = (uint32_t)lead.err & 0x3FFFFu;
    reg_[TRAIL_BRES_ERR] = (uint32_t)trail.err & 0x3FFFFu;
    trail_x_             = trail.x;
    op_                  = Op::None;
}

bool GuiEngine::scalerSourced() const
{
    return scaler_ && features_.rage3d && run_.source_mix == MONO_SRC_ONE && run_.source_fg == SRC_SCALER_3D;
}

/* A rectangle whose pixels all take one value without reading memory, wholly inside it and its boundary. */
bool GuiEngine::solidFill(Gfx3D::Fill& fill) const
{
    const Run& r = run_;
    if(!vram_ || r.source_host || r.source_mix != MONO_SRC_ONE || (reg_[DST_CNTL] & (DST_POLYGON_EN | DST_24_ROT_EN)))
        return false;
    unsigned int bytes;
    switch(r.dst_width)
    {
    case Width::Bits8:
        bytes = 1;
        break;
    case Width::Bits16:
        bytes = 2;
        break;
    case Width::Bits32:
        bytes = 4;
        break;
    default:
        return false;
    }
    uint32_t src;
    switch(r.source_fg)
    {
    case SRC_FRGD_COLOR:
        src = reg_[DP_FRGD_CLR];
        break;
    case SRC_BKGD_COLOR:
        src = reg_[DP_BKGD_CLR];
        break;
    default:
        return false;
    }
    switch(r.mix_fg) /* the mixes that ignore the destination */
    {
    case 0x1:
    case 0x2:
    case 0x4:
    case 0x7:
        break;
    default:
        return false;
    }
    const uint32_t mask = bytes == 4 ? 0xFFFFFFFFu : (1u << (8 * bytes)) - 1u;
    switch(reg_[CLR_CMP_CNTL] & 7u)
    {
    case 1:
    case 4:
    case 5:
        return false;
    default:
        break;
    }
    if((reg_[DP_WRITE_MASK] & mask) != mask)
        return false;

    const int x0 = r.xinc > 0 ? r.dst_x_start : r.dst_x_start - r.width + 1;
    const int y0 = r.yinc > 0 ? r.dst_y_start : r.dst_y_start - r.height + 1;
    fill.left    = std::max(x0, r.scissors.left);
    fill.right   = std::min(x0 + r.width, r.scissors.right + 1);
    fill.top     = std::max(y0, r.scissors.top);
    fill.bottom  = std::min(y0 + r.height, r.scissors.bottom + 1);
    fill.offset  = r.dst_offset * bytes;
    fill.pitch   = r.dst_pitch * bytes;
    fill.bytes   = bytes;
    fill.value   = mix(r.mix_fg, src, 0) & mask;
    if(fill.right <= fill.left || fill.bottom <= fill.top)
        return true;
    const int64_t first = (int64_t)fill.offset + (int64_t)fill.top * fill.pitch + (int64_t)fill.left * bytes;
    const int64_t end   = (int64_t)fill.offset + (int64_t)(fill.bottom - 1) * fill.pitch + (int64_t)fill.right * bytes;
    return first >= (int64_t)(features_.mem_boundary ? boundary_ : 0) && end <= (int64_t)vram_mask_ + 1;
}

/* Each pixel comes from the scaler/3D unit, which draws it. */
void GuiEngine::shadeLine()
{
    const Run& r = run_;
    scaler_->begin(r.dst_x, r.dst_y);
    do
    {
        int x;
        if(linePosition(x))
            scaler_->span(r.dst_y, x, x + 1);
    } while(!lineStep());
}

void GuiEngine::shadeRect()
{
    const Run& r  = run_;
    const int  x0 = r.xinc > 0 ? r.dst_x_start : r.dst_x_start - r.width + 1;
    scaler_->begin(r.dst_x_start, r.dst_y_start);
    for(int row = 0; row < r.height; row++)
        scaler_->span(r.dst_y_start + row * r.yinc, x0, x0 + r.width);
    finishRect();
}

void GuiEngine::finishRect()
{
    const Run&     r  = run_;
    const uint32_t hw = reg_[DST_HEIGHT_WIDTH];
    op_               = Op::None;
    if(reg_[DST_CNTL] & DST_X_TILE)
        reg_[DST_Y_X] = SetX(reg_[DST_Y_X], (uint32_t)(r.dst_x_start + r.xinc * (int)((hw >> 16) & kXMask)));
    if(reg_[DST_CNTL] & DST_Y_TILE)
        reg_[DST_Y_X] = SetY(reg_[DST_Y_X], (uint32_t)(r.dst_y_start + r.yinc * (int)(hw & kYMask)));
}

void GuiEngine::touchMemory()
{
    if(before_memory_access_)
        before_memory_access_();
}

void GuiEngine::runToEnd()
{
    while(op_ != Op::None && !pixel(0))
    {
    }
}

uint32_t GuiEngine::readPixel(uint32_t addr, Width width) const
{
    if(!vram_)
        return 0;
    const bool     lsb_first = (reg_[DP_PIX_WIDTH] & DP_BYTE_PIX_ORDER) != 0;
    const uint8_t* m         = vram_;
    switch(width)
    {
    case Width::Bits1:
    {
        const unsigned int bit = lsb_first ? (addr & 7u) : 7 - (addr & 7u);
        return (m[(addr >> 3) & vram_mask_] >> bit) & 1u;
    }
    case Width::Bits4:
    {
        const uint8_t b = m[(addr >> 1) & vram_mask_];
        return ((addr & 1u) != lsb_first) ? (b & 0xFu) : (b >> 4);
    }
    case Width::Bits8:
        return m[addr & vram_mask_];
    case Width::Bits16:
    {
        const uint32_t a = (addr << 1) & vram_mask_;
        return m[a] | ((uint32_t)m[(a + 1) & vram_mask_] << 8);
    }
    default:
    {
        const uint32_t a = (addr << 2) & vram_mask_;
        return m[a] | ((uint32_t)m[(a + 1) & vram_mask_] << 8) | ((uint32_t)m[(a + 2) & vram_mask_] << 16) |
               ((uint32_t)m[(a + 3) & vram_mask_] << 24);
    }
    }
}

void GuiEngine::writePixel(uint32_t addr, Width width, uint32_t value)
{
    if(!vram_)
        return;
    uint32_t byte;
    switch(width)
    {
    case Width::Bits1:
        byte = addr >> 3;
        break;
    case Width::Bits4:
        byte = addr >> 1;
        break;
    case Width::Bits8:
        byte = addr;
        break;
    case Width::Bits16:
        byte = addr << 1;
        break;
    default:
        byte = addr << 2;
        break;
    }
    byte &= vram_mask_;
    if(features_.mem_boundary && byte < boundary_)
        return;

    const bool lsb_first = (reg_[DP_PIX_WIDTH] & DP_BYTE_PIX_ORDER) != 0;
    uint8_t*   m         = vram_;
    switch(width)
    {
    case Width::Bits1:
    {
        const uint8_t bit = (uint8_t)(1u << (lsb_first ? (addr & 7u) : 7 - (addr & 7u)));
        m[byte]           = (value & 1u) ? (m[byte] | bit) : (m[byte] & ~bit);
        break;
    }
    case Width::Bits4:
        if((addr & 1u) == lsb_first)
            m[byte] = (uint8_t)((m[byte] & 0x0Fu) | ((value & 0xFu) << 4));
        else
            m[byte] = (uint8_t)((m[byte] & 0xF0u) | (value & 0xFu));
        break;
    case Width::Bits8:
        m[byte] = (uint8_t)value;
        break;
    case Width::Bits16:
        m[byte]                    = (uint8_t)value;
        m[(byte + 1) & vram_mask_] = (uint8_t)(value >> 8);
        break;
    default:
        for(unsigned int i = 0; i < 4; i++)
            m[(byte + i) & vram_mask_] = (uint8_t)(value >> (8 * i));
        break;
    }
}

uint32_t GuiEngine::average(uint32_t s, uint32_t d) const
{
    /* (DST+SRC)/2 with the carry broken after every set bit of DP_CHAIN_MASK and at each 16-bit boundary */
    const unsigned int bits  = PixelBits(run_.dst_width);
    const unsigned int total = bits < 16 ? bits : 32;
    uint32_t           chain = (reg_[DP_CHAIN_MASK] & 0x7FFFu) | 0x8000u;
    if(bits < 16)
        chain |= 1u << (bits - 1);
    uint32_t     out   = 0;
    unsigned int start = 0;
    for(unsigned int i = 0; i < total; i++)
    {
        if(((chain >> (i & 15u)) & 1u) || i == total - 1)
        {
            const unsigned int w   = i - start + 1;
            const uint32_t     m   = w >= 32 ? 0xFFFFFFFFu : ((1u << w) - 1);
            const uint64_t     sum = (uint64_t)((s >> start) & m) + ((d >> start) & m);
            out |= (uint32_t)((sum >> 1) & m) << start;
            start = i + 1;
        }
    }
    return out;
}

uint32_t GuiEngine::mix(unsigned int mode, uint32_t s, uint32_t d) const
{
    switch(mode)
    {
    case 0x0:
        return ~d;
    case 0x1:
        return 0;
    case 0x2:
        return 0xFFFFFFFFu;
    case 0x3:
        return d;
    case 0x4:
        return ~s;
    case 0x5:
        return s ^ d;
    case 0x6:
        return ~(s ^ d);
    case 0x7:
        return s;
    case 0x8:
        return ~(s & d);
    case 0x9:
        return ~s | d;
    case 0xA:
        return s | ~d;
    case 0xB:
        return s | d;
    case 0xC:
        return s & d;
    case 0xD:
        return s & ~d;
    case 0xE:
        return ~s & d;
    case 0xF:
        return ~(s | d);
    case 0x17:
        return average(s, d);
    default:
        return d;
    }
}

bool GuiEngine::colorCompare(uint32_t src, uint32_t dst) const
{
    const uint32_t mask = reg_[CLR_CMP_MSK];
    const uint32_t sel  = ((reg_[CLR_CMP_CNTL] & CLR_CMP_SRC_2D) ? src : dst) & mask;
    switch(reg_[CLR_CMP_CNTL] & 7u)
    {
    case 1:
        return true;
    case 4:
        return sel != (reg_[CLR_CMP_CLR] & mask);
    case 5:
        return sel == (reg_[CLR_CMP_CLR] & mask);
    default:
        return false;
    }
}

uint32_t GuiEngine::sourcePixel(unsigned int source, int x, int y, uint32_t host, int src_x, int src_y, bool rotate)
{
    const Run& r        = run_;
    auto       rot_byte = [&](uint32_t v)
    {
        return rotate ? (v >> (8 * r.rot)) & 0xFFu : v;
    };
    switch(source)
    {
    case SRC_HOST_DATA:
        return host;
    case SRC_BLIT:
        if(features_.vt_b && r.src_width == Width::Bits8 && (reg_[SRC_CNTL] & SRC_8X8X8_BRUSH))
            return r.brush[y & 7][x & 7];
        if(reg_[SRC_CNTL] & SRC_LINEAR_EN && op_ == Op::Rect)
            return readPixel(r.src_offset + (uint32_t)src_x, r.src_width);
        return readPixel(r.src_offset + (uint32_t)(src_y * (int)r.src_pitch + src_x), r.src_width);
    case SRC_FRGD_COLOR:
        return rot_byte(reg_[DP_FRGD_CLR]);
    case SRC_BKGD_COLOR:
        return rot_byte(reg_[DP_BKGD_CLR]);
    case SRC_PATTERN:
        if(reg_[PAT_CNTL] & PAT_CLR_4x2_EN)
            return r.pattern_4x2[y & 1][x & 3];
        if(reg_[PAT_CNTL] & PAT_CLR_8x1_EN)
            return r.pattern_8x1[x & 7];
        return 0;
    default:
        return 0;
    }
}

void GuiEngine::drawPixel(int x, int y, uint32_t host, int mono, int src_x, int src_y, bool rotate)
{
    const Run& r = run_;
    if(x < r.scissors.left || x > r.scissors.right || y < r.scissors.top || y > r.scissors.bottom)
        return;

    const uint32_t src  = sourcePixel(mono ? r.source_fg : r.source_bg, x, y, host, src_x, src_y, rotate);
    const uint32_t addr = r.dst_offset + (uint32_t)(y * (int)r.dst_pitch + x);
    const uint32_t dst  = readPixel(addr, r.dst_width);
    uint32_t       out  = dst;
    if(!colorCompare(src, dst))
    {
        uint32_t wm = reg_[DP_WRITE_MASK];
        if(rotate)
            wm = (wm >> (8 * r.rot)) & 0xFFu;
        out = (mix(mono ? r.mix_fg : r.mix_bg, src, dst) & wm) | (dst & ~wm);
    }
    writePixel(addr, r.dst_width, out);
}

bool GuiEngine::rectPixel(uint32_t host)
{
    Run&           r        = run_;
    const uint32_t src_cntl = reg_[SRC_CNTL];
    const bool     rotate   = (reg_[DST_CNTL] & DST_24_ROT_EN) != 0;
    const int      dst_x    = r.dst_x + r.dst_x_start;
    const int      dst_y    = r.dst_y + r.dst_y_start;
    const int      src_x    = (src_cntl & SRC_LINEAR_EN) ? r.src_x : r.src_x + r.src_x_start;
    const int      src_y    = r.src_y + r.src_y_start;

    int mono = 0;
    switch(r.source_mix)
    {
    case MONO_SRC_HOST:
        mono = host & 1u;
        break;
    case MONO_SRC_PATTERN:
        mono = rotate ? r.pattern[dst_y & 7][((dst_x - (dst_x < 0 ? 2 : 0)) / 3) & 7] : r.pattern[dst_y & 7][dst_x & 7];
        break;
    case MONO_SRC_ONE:
        mono = 1;
        break;
    case MONO_SRC_BLIT:
        mono = (int)readPixel(r.src_offset +
                                  (uint32_t)((src_cntl & SRC_LINEAR_EN) ? src_x : src_y * (int)r.src_pitch + src_x),
                              Width::Bits1);
        break;
    default:
        break;
    }

    bool draw = true;
    if(reg_[DST_CNTL] & DST_POLYGON_EN)
    {
        /* the boundary source toggles the fill; both edges are drawn unless the CT drops the right one */
        const bool was   = r.poly_draw;
        const bool bound = readPixel(r.poly_offset + (uint32_t)(src_y * (int)r.src_pitch + src_x), Width::Bits1) != 0;
        if(bound)
            r.poly_draw = !r.poly_draw;
        draw = was || r.poly_draw;
        if(bound && was && !r.poly_draw && features_.ct && (reg_[DST_CNTL] & DST_POLYGON_RTEDGE_DIS))
            draw = false;
    }
    if(draw)
        drawPixel(dst_x, dst_y, host, mono, src_x, src_y, rotate);

    if(src_cntl & SRC_LINEAR_EN)
        r.src_x++;
    else
    {
        r.src_x += r.xinc;
        if(--r.src_x_count <= 0)
        {
            r.src_x = 0;
            if((src_cntl & (SRC_PATT_ROT_EN | SRC_PATT_EN)) == (SRC_PATT_ROT_EN | SRC_PATT_EN))
            {
                r.src_x_start = SignExtend(reg_[SRC_Y_X_START] >> 16, 13);
                r.src_x_count = r.src_width2;
            }
            else
                r.src_x_count = r.src_width1;
        }
    }
    r.dst_x += r.xinc;
    r.rot = r.xinc > 0 ? (r.rot + 1) % 3 : (r.rot + 2) % 3;
    if(--r.x_count > 0)
        return false;

    /* end of a row */
    r.x_count = r.width;
    r.rot     = r.rot0;
    r.dst_x   = 0;
    r.dst_y += r.yinc;
    r.src_x_start = SignExtend(reg_[SRC_Y_X] >> 16, 13);
    r.src_x_count = (src_cntl & SRC_LINEAR_EN) ? 0x7FFFFFF : r.src_width1;
    if(src_cntl & SRC_LINEAR_EN)
    {
        /* a 1 or 4 bpp linear source restarts each row at a byte boundary */
        if(src_cntl & SRC_BYTE_ALIGN)
        {
            const Width w = (r.source_mix == MONO_SRC_BLIT || r.src_width == Width::Bits1) ? Width::Bits1 : r.src_width;
            if(w == Width::Bits1 || w == Width::Bits4)
            {
                const uint32_t per = w == Width::Bits1 ? 8 : 2;
                const uint32_t a   = (r.src_offset + (uint32_t)r.src_x + per - 1) & ~(per - 1);
                r.src_x            = (int)(a - r.src_offset);
            }
        }
    }
    else
    {
        r.src_x = 0;
        r.src_y += r.yinc;
        if(--r.src_y_count <= 0)
        {
            r.src_y = 0;
            if((src_cntl & (SRC_PATT_ROT_EN | SRC_PATT_EN)) == (SRC_PATT_ROT_EN | SRC_PATT_EN))
            {
                r.src_y_start = SignExtend(reg_[SRC_Y_X_START], 15);
                r.src_y_count = r.src_height2;
            }
            else
                r.src_y_count = r.src_height1;
        }
    }
    r.poly_draw = false;
    r.row_ended = true;
    if(--r.height > 0)
        return false;

    finishRect();
    return true;
}

bool GuiEngine::linePixel(uint32_t host)
{
    const Run& r = run_;

    int mono = 0;
    switch(r.source_mix)
    {
    case MONO_SRC_HOST:
        mono = host & 1u;
        break;
    case MONO_SRC_PATTERN:
        mono = r.pattern[r.dst_y & 7][r.dst_x & 7];
        break;
    case MONO_SRC_ONE:
        mono = 1;
        break;
    case MONO_SRC_BLIT:
        mono = (int)readPixel(r.src_offset + (uint32_t)(r.src_y * (int)r.src_pitch + r.src_x), Width::Bits1);
        break;
    default:
        break;
    }

    int x;
    if(linePosition(x))
        drawPixel(x, r.dst_y, host, mono, r.src_x, r.src_y, false);
    return lineStep();
}

bool GuiEngine::lineErrorPositive() const
{
    return run_.err > 0 || (run_.err == 0 && !(reg_[DST_CNTL] & DST_BRES_SIGN));
}

bool GuiEngine::linePosition(int& x) const
{
    const Run&     r        = run_;
    const uint32_t dst_cntl = reg_[DST_CNTL];
    bool           draw     = true;
    x                       = r.dst_x;
    if(dst_cntl & DST_POLYGON_EN)
    {
        /* polygon outline: one pixel per scan line, saturated to the left scissor */
        draw = (dst_cntl & DST_Y_MAJOR) || lineErrorPositive();
        if(x < r.scissors.left)
            x = r.scissors.left;
    }
    if(r.x_count == 1 && !(dst_cntl & DST_LAST_PEL))
        draw = false;
    return draw;
}

bool GuiEngine::lineStep()
{
    Run&           r        = run_;
    const uint32_t dst_cntl = reg_[DST_CNTL];
    const bool     err_pos  = lineErrorPositive();
    if(--r.x_count <= 0)
    {
        /* DST_X and DST_Y rest on the last pixel */
        op_           = Op::None;
        reg_[DST_Y_X] = (((uint32_t)r.dst_x & kXMask) << 16) | ((uint32_t)r.dst_y & kYMask);
        return true;
    }

    r.src_x += (reg_[SRC_CNTL] & SRC_LINE_X_DIR) ? 1 : -1;
    if(dst_cntl & DST_Y_MAJOR)
    {
        r.dst_y += r.yinc;
        if(err_pos)
            r.dst_x += r.xinc;
    }
    else
    {
        r.dst_x += r.xinc;
        if(err_pos)
            r.dst_y += r.yinc;
    }
    r.err += err_pos ? r.dec : r.inc;
    return false;
}

unsigned int GuiEngine::hostPixels(uint32_t value, unsigned int bits, uint32_t* out, uint8_t* byte_of) const
{
    /* Bytes are consumed lowest first left to right and highest first right to left. Within a byte, 1 and
     * 4 bpp pixels start at the top unless DP_BYTE_PIX_ORDER is set; right to left reverses that. */
    const Run&         r         = run_;
    unsigned int       w         = r.source_mix == MONO_SRC_HOST ? 1 : PixelBits(r.host_width);
    const bool         ltr       = op_ == Op::Line || r.xinc > 0;
    const bool         lsb_first = (reg_[DP_PIX_WIDTH] & DP_BYTE_PIX_ORDER) != 0;
    const unsigned int nbytes    = bits >> 3;
    unsigned int       n         = 0;

    if(features_.ct && (reg_[HOST_CNTL] & HOST_BIG_ENDIAN_EN) && w >= 16)
    {
        if(w == 16)
            value = ((value & 0x00FF00FFu) << 8) | ((value & 0xFF00FF00u) >> 8);
        else
            value = (value >> 24) | ((value >> 8) & 0xFF00u) | ((value << 8) & 0xFF0000u) | (value << 24);
    }

    if(w >= 8)
    {
        unsigned int count = nbytes / (w >> 3);
        if(!count)
        {
            count = 1;
            w     = bits;
        }
        for(unsigned int i = 0; i < count; i++)
        {
            const unsigned int idx = ltr ? i : count - 1 - i;
            out[n]                 = w >= 32 ? value : (value >> (idx * w)) & ((1u << w) - 1);
            byte_of[n]             = (uint8_t)(idx * (w >> 3));
            n++;
        }
        return n;
    }

    const unsigned int per      = 8 / w;
    const bool         from_top = lsb_first != ltr;
    const uint32_t     m        = (1u << w) - 1;
    for(unsigned int b = 0; b < nbytes; b++)
    {
        const uint8_t byte = (uint8_t)(value >> ((ltr ? b : nbytes - 1 - b) * 8));
        for(unsigned int k = 0; k < per; k++)
        {
            const unsigned int pos = from_top ? per - 1 - k : k;
            out[n]                 = (byte >> (pos * w)) & m;
            byte_of[n]             = (uint8_t)b;
            n++;
        }
    }
    return n;
}

void GuiEngine::hostData(uint32_t value, unsigned int bits)
{
    if(op_ == Op::None || !run_.source_host)
        return;

    uint32_t           pix[32];
    uint8_t            byte_of[32];
    const unsigned int n         = hostPixels(value, bits, pix, byte_of);
    const bool         mono_host = run_.source_mix == MONO_SRC_HOST;
    for(unsigned int i = 0; i < n && op_ != Op::None; i++)
    {
        /* HOST_BYTE_ALIGN: after a row, 1 and 4 bpp host data resumes at the next byte */
        if(run_.row_ended)
        {
            run_.row_ended       = false;
            const unsigned int w = mono_host ? 1 : PixelBits(run_.host_width);
            if((reg_[HOST_CNTL] & HOST_BYTE_ALIGN) && op_ == Op::Rect && i > 0 && w < 8)
            {
                while(i < n && byte_of[i] == byte_of[i - 1])
                    i++;
                if(i >= n)
                    break;
            }
        }
        /* in packed 24 bpp a mono host bit covers the three bytes of a pixel */
        if(mono_host && (reg_[DST_CNTL] & DST_24_ROT_EN) && op_ == Op::Rect)
        {
            for(unsigned int k = 0; k < 3 && op_ != Op::None; k++)
                pixel(pix[i]);
        }
        else
            pixel(pix[i]);
    }
}

} // namespace Mach64
