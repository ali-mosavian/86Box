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

#include "mach64_card.h"

#include <string.h>

namespace Mach64
{

Card::Card(Model model, CardHost& host, Gfx3D::RendererFactory make_renderer)
    : chip_(GetChipInfo(model)),
      host_(host),
      make_renderer_(std::move(make_renderer)),
      engine3d_(gui_,
                [this]
                {
                    return host_.palette();
                }),
      bm_(*this)
{
    gui_.setFeatures(chip_.guiFeatures());
    engine3d_.setGeneration(chip_.generation);
    if(chip_.has3D())
    {
        gui_.setScaler(&engine3d_);
        gui_.setBeforeMemoryAccess(
            [this]
            {
                engine3d_.synchronize();
            });
        gui_.setFill(
            [this](const Gfx3D::Fill& fill)
            {
                return engine3d_.fill(fill);
            });
    }
}

uint32_t Card::MemCntlSize(uint32_t mem_cntl, Generation generation)
{
    static const uint32_t sizes[8] = { 512, 1024, 2048, 4096, 6144, 8192, 12288, 16384 };
    if(generation < Generation::GTB)
        return sizes[mem_cntl & 7u] * 1024u;
    const uint32_t v = mem_cntl & 15u;
    if(v < 8)
        return (v + 1) * 512u * 1024u;
    if(v < 12)
        return (v - 3) * 1024u * 1024u;
    return (v - 7) * 2048u * 1024u;
}

uint32_t Card::memCntlValue(uint32_t size) const
{
    const unsigned int codes = chip_.generation < Generation::GTB ? 8 : 16;
    for(unsigned int v = 0; v < codes; v++)
        if(MemCntlSize(v, chip_.generation) == size)
            return v;
    return 0;
}

void Card::reset(uint8_t* vram, uint32_t size)
{
    memset(reg_, 0, sizeof(reg_));
    vram_      = vram;
    vram_size_ = size;
    gui_.setMemory(vram, size);
    gui_.reset();
    engine3d_.setMemory(vram, size, make_renderer_);
    engine3d_.reset();
    bm_.reset();
    clock_.reset(chip_.generation);
    overlay_.reset();

    const Generation g   = chip_.generation;
    reg_[CONFIG_CHIP_ID] = chip_.config_chip_id;
    reg_[MEM_CNTL]       = memCntlValue(size);
    reg_[GEN_TEST_CNTL]  = GUI_ENGINE_ENABLE;
    reg_[CRTC_GEN_CNTL]  = CRTC_EN; /* drivers refuse a CRTC the BIOS has not enabled */
    reg_[CONFIG_CNTL]    = MEM_AP_SIZE_8MB;
    if(g == Generation::GX)
    {
        reg_[DAC_CNTL]     = 5u << 16;                                 /* ATI68860 */
        reg_[CONFIG_STAT0] = 0x00800000u | (5u << 9) | (3u << 3) | 7u; /* VGA, ATI68860, DRAM 256Kx16, PCI */
    }
    else
    {
        reg_[DAC_CNTL]     = 1u << 16; /* internal DAC with 8-bit palette */
        reg_[CONFIG_STAT0] = (g >= Generation::GTPro ? 5u : 2u) | (g >= Generation::VT ? 0x10u : 0u); /* SGRAM/EDO */
    }
    if(chip_.hasBlock1())
        reg_[BUS_CNTL] = BUS_EXT_REG_EN;
    if(g >= Generation::GTB)
    {
        reg_[BUS_CNTL] |= 0x80000041u; /* BUS_DBL_RESYNC, BUS_MASTER_DIS, BUS_RDY_READ_DLY */
        /* drivers divide by the XCLKS_PER_QW field */
        const bool fifo32    = g >= Generation::GTPro;
        reg_[VGA_DSP_CONFIG] = fifo32 ? 0x00580504u : 0x00480A07u;
        reg_[VGA_DSP_ON_OFF] = fifo32 ? 0x005404D3u : 0x00BC0730u;
        reg_[DSP_CONFIG]     = reg_[VGA_DSP_CONFIG];
        reg_[DSP_ON_OFF]     = reg_[VGA_DSP_ON_OFF];
    }
    if(g >= Generation::GTPro)
        reg_[GUI_CNTL] = CMDFIFO_SIZE_128;
    updateFifoSize();
    if(irq_)
        host_.setInterrupt(false);
    irq_ = false;
}

/* CT to Rage II: the 3D Rage's 32 entries; Rage Pro and later: the size GUI_CNTL sets. The GX has no count. */
void Card::updateFifoSize()
{
    static const unsigned int pro_sizes[4] = { 192, 128, 64, 128 };
    const Generation          g            = chip_.generation;
    if(g == Generation::GX)
        gui_.setFifoSize(0);
    else if(g < Generation::GTPro)
        gui_.setFifoSize(32);
    else
        gui_.setFifoSize(pro_sizes[reg_[GUI_CNTL] & CMDFIFO_SIZE_MASK]);
}

uint32_t Card::readConfigCntl() const
{
    uint32_t v =
        (reg_[CONFIG_CNTL] & ~MEM_AP_LOC_MASK) | (((aperture_base_ >> 22) << MEM_AP_LOC_SHIFT) & MEM_AP_LOC_MASK);
    if(chip_.generation != Generation::GX)
        v = (v & ~MEM_AP_SIZE_MASK) | MEM_AP_SIZE_8MB;
    return v;
}

uint32_t Card::readRegister(unsigned int index, uint32_t byte_mask)
{
    index &= 0x1FFu;
    if(index < 0x100 && GuiEngine::handles(index))
        return gui_.read(index);
    if(chip_.has3D() && Engine3D::handles(index))
        return engine3d_.read(index);
    if(chip_.hasBusMaster() && BusMaster::handles(index))
        return bm_.read(index);
    if(chip_.hasOverlay() && Overlay::handles(index))
        return overlay_.read(index, host_.scanline(), clock_.ecpShift());

    switch(index)
    {
    case CRTC_VLINE_CRNT_VLINE:
        return (reg_[index] & 0x7FFu) | ((host_.scanline() & 0x7FFu) << 16);
    case CRTC_INT_CNTL:
    {
        uint32_t v = reg_[index] & (CRTC_INT_ENS | CRTC_INT_ACKS);
        if(host_.verticalBlanking())
            v |= CRTC_VBLANK;
        if(host_.scanline() == (reg_[CRTC_VLINE_CRNT_VLINE] & 0x7FFu))
            v |= CRTC_VLINE_SYNC;
        return v;
    }
    case CRTC_OFF_PITCH:
        return host_.displayOffPitch(reg_[index]);
    case CLOCK_CNTL:
        return clock_.readClockCntl(reg_[index]);
    case DAC_REGS:
    {
        uint32_t v = 0;
        for(unsigned int rs = 0; rs < 4; rs++)
            if(byte_mask & (0xFFu << (8 * rs)))
                v |= (uint32_t)host_.readDac(rs) << (8 * rs);
        return v;
    }
    case DAC_CNTL: /* DAC_CMP_OUTPUT 0: a monitor is attached */
        return (reg_[index] & ~(DAC_CMP_OUTPUT | DAC_8BIT_EN)) | (host_.dac8Bit() ? DAC_8BIT_EN : 0u);
    case CONFIG_CNTL:
        return readConfigCntl();
    default:
        return reg_[index];
    }
}

void Card::writeRegister(unsigned int index, uint32_t value, uint32_t byte_mask)
{
    index &= 0x1FFu;
    if(index != BM_ADDR)
        bm_.endBurst();
    apply(index, value, byte_mask);
}

void Card::apply(unsigned int index, uint32_t value, uint32_t byte_mask)
{
    if(index < 0x100 && GuiEngine::handles(index))
    {
        if(chip_.hasBusMaster() && GuiEngine::initiates(index) && bm_.kick(gui_.read(SRC_CNTL)))
            return;
        gui_.write(index, value, byte_mask);
        reportDeferredDrawing();
        return;
    }
    if(chip_.hasBusMaster() && index == BM_HOSTDATA)
    {
        gui_.write(HOST_DATA0, value, byte_mask);
        reportDeferredDrawing();
        return;
    }
    if(chip_.hasBusMaster() && BusMaster::handles(index))
    {
        bm_.write(index, (bm_.read(index) & ~byte_mask) | (value & byte_mask));
        reportDeferredDrawing();
        return;
    }
    if(chip_.has3D() && Engine3D::handles(index))
    {
        engine3d_.write(index, value, byte_mask);
        reportDeferredDrawing();
        return;
    }
    if(chip_.hasOverlay() && Overlay::handles(index))
    {
        overlay_.write(index, value, byte_mask);
        return;
    }

    const uint32_t old    = reg_[index];
    const uint32_t merged = (old & ~byte_mask) | (value & byte_mask);
    switch(index)
    {
    case CRTC_VLINE_CRNT_VLINE:
        reg_[index] = merged & 0x7FFu;
        break;
    case CRTC_INT_CNTL:
    {
        const uint32_t written = value & byte_mask;
        reg_[index] = ((old & ~(CRTC_INT_ENS & byte_mask)) | (written & CRTC_INT_ENS)) & ~(written & CRTC_INT_ACKS);
        updateInterrupt();
        break;
    }
    case CLOCK_CNTL:
        reg_[index] = clock_.writeClockCntl(old, value, byte_mask);
        break;
    case DAC_REGS:
        for(unsigned int rs = 0; rs < 4; rs++)
            if(byte_mask & (0xFFu << (8 * rs)))
                host_.writeDac(rs, (uint8_t)(value >> (8 * rs)));
        return;
    case DAC_CNTL:
        /* the type is a strap on the GX, fixed on the integrated DAC */
        reg_[index] = chip_.generation == Generation::GX ? merged : (merged & ~DAC_TYPE_MASK) | (old & DAC_TYPE_MASK);
        if((byte_mask & DAC_8BIT_EN) && ((merged & DAC_8BIT_EN) != 0) != host_.dac8Bit())
            host_.setDac8Bit((merged & DAC_8BIT_EN) != 0);
        break;
    case MEM_CNTL:
        reg_[index] = merged;
        if(chip_.guiFeatures().mem_boundary)
        {
            const uint32_t n = (merged >> MEM_BNDRY_SHIFT) & 3u;
            gui_.setMemoryBoundary((merged & MEM_BNDRY_EN) && n ? 0x20000u << n : 0);
        }
        break;
    case GEN_TEST_CNTL:
        reg_[index] = merged;
        if((old & GUI_ENGINE_ENABLE) && !(merged & GUI_ENGINE_ENABLE))
        {
            gui_.abort();
            bm_.endBurst();
        }
        break;
    case GUI_CNTL:
        reg_[index] = merged;
        updateFifoSize();
        break;
    case CONFIG_CHIP_ID:
    case CONFIG_STAT1: /* CRC_SIG on the CT and later */
        return;
    case CONFIG_STAT0:
        if(chip_.generation == Generation::GX)
            return;
        reg_[index] = merged;
        break;
    default:
        reg_[index] = merged;
        break;
    }
    host_.registerWritten(index);
}

void Card::reportDeferredDrawing()
{
    if(engine3d_.deferred())
        host_.drawingDeferred();
}

bool Card::mastering()
{
    return host_.busMasterEnabled() && !(reg_[BUS_CNTL] & BUS_MASTER_DIS);
}

uint32_t Card::readSystem(uint32_t addr)
{
    return host_.readSystem(addr);
}

void Card::writeSystem(uint32_t addr, uint32_t value)
{
    host_.writeSystem(addr, value);
}

namespace
{

/* the bus master reaches both register blocks at the top of the first 8 MB of frame buffer offsets, whatever
 * BUS_APER_REG_DIS says */
const uint32_t kRegisterWindow = 0x7FF800u;

int WindowRegister(uint32_t offset)
{
    if(offset < kRegisterWindow || offset >= kRegisterWindow + 0x800u)
        return -1;
    return (offset < kRegisterWindow + 0x400u ? 0x100 : 0) + (int)((offset & 0x3FFu) >> 2);
}

} // namespace

uint32_t Card::readFrameBuffer(uint32_t offset)
{
    const int index = WindowRegister(offset);
    if(index >= 0)
        return readRegister((unsigned int)index);
    engine3d_.synchronize();
    uint32_t v = 0;
    for(unsigned int i = 0; i < 4; i++)
        v |= (uint32_t)vram_[(offset + i) & (vram_size_ - 1u)] << (8 * i);
    return v;
}

void Card::writeFrameBuffer(uint32_t offset, uint32_t value)
{
    const int index = WindowRegister(offset);
    if(index >= 0)
    {
        apply((unsigned int)index, value, 0xFFFFFFFFu);
        return;
    }
    engine3d_.synchronize();
    for(unsigned int i = 0; i < 4; i++)
        vram_[(offset + i) & (vram_size_ - 1u)] = (uint8_t)(value >> (8 * i));
}

void Card::streamWrite(unsigned int index, uint32_t value)
{
    apply(index, value, 0xFFFFFFFFu);
}

void Card::endOfList()
{
    raise(BUSMASTER_EOL_INT);
}

void Card::raise(uint32_t interrupt)
{
    reg_[CRTC_INT_CNTL] |= interrupt;
    updateInterrupt();
}

void Card::verticalBlankStarted()
{
    host_.finishFrame();
    overlay_.verticalSync();
    raise(CRTC_VBLANK_INT);
}

/* The overlay's frame ends as the line below its window starts. */
void Card::scanlineStarted(unsigned int line)
{
    const OverlayFrame overlay = overlayFrame();
    if(overlay.enabled && line == overlay.y1 + 1u)
    {
        overlay_.frameEnded();
        raise(OVERLAY_EOF_INT);
    }
    if(line != (reg_[CRTC_VLINE_CRNT_VLINE] & 0x7FFu))
        return;
    raise(CRTC_VLINE_INT);
}

void Card::updateInterrupt()
{
    const uint32_t v       = reg_[CRTC_INT_CNTL];
    const bool     pending = (v & CRTC_INT_ACKS & ((v & CRTC_INT_ENS) << 1)) != 0;
    if(pending != irq_)
    {
        irq_ = pending;
        host_.setInterrupt(pending);
    }
}

} // namespace Mach64
