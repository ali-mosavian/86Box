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

/* Mach64 register file: register semantics, the units behind them and the interrupt state. */

#ifndef DOSBOX_MACH64_CARD_H
#define DOSBOX_MACH64_CARD_H

#include <stdint.h>

#include "../gfx3d/gfx3d.h"
#include "mach64_3d.h"
#include "mach64_bm.h"
#include "mach64_chip.h"
#include "mach64_clock.h"
#include "mach64_gui.h"
#include "mach64_overlay.h"
#include "mach64_regs.h"

namespace Mach64
{

/** What the card reaches outside itself: the display and palette shared with the VGA core, and the bus. */
class CardHost
{
public:
    virtual ~CardHost() = default;

    /** CRTC scan line, 0 at the first displayed line. */
    virtual unsigned int scanline()         = 0;
    virtual bool         verticalBlanking() = 0;

    /** Palette DAC register by RS: 0 write index, 1 data, 2 pixel mask, 3 read index. */
    virtual uint8_t readDac(unsigned int rs)                 = 0;
    virtual void    writeDac(unsigned int rs, uint8_t value) = 0;
    /** 8-bit palette components, which VBE calls may also switch. */
    virtual bool dac8Bit()               = 0;
    virtual void setDac8Bit(bool enable) = 0;

    /** CRTC_OFF_PITCH as the display runs, which VBE calls may have moved since it was written. */
    virtual uint32_t displayOffPitch(uint32_t written) = 0;

    /** A register outside the drawing engine changed. */
    virtual void registerWritten(unsigned int index) = 0;

    virtual void setInterrupt(bool asserted) = 0;

    /** The palette DAC as ARGB8888, which CI8 textures index. */
    virtual const uint32_t* palette() = 0;

    /** 3D drawing waits in the renderer until Engine3D::synchronize. */
    virtual void drawingDeferred() = 0;

    /** The last visible line is out: the screen takes the frame from video memory now, before the guest, told of
     *  vertical blank, draws into what it showed. */
    virtual void finishFrame() = 0;

    /** The PCI command register allows bus mastering. */
    virtual bool busMasterEnabled() = 0;
    /** Dwords at guest physical addresses. */
    virtual uint32_t readSystem(uint32_t addr)                  = 0;
    virtual void     writeSystem(uint32_t addr, uint32_t value) = 0;
};

class Card : private BusMasterPort
{
public:
    Card(Model model, CardHost& host,
         Gfx3D::RendererFactory make_renderer = Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software));
    Card(const Card&)            = delete;
    Card& operator=(const Card&) = delete;

    const ChipInfo& chip() const
    {
        return chip_;
    }
    GuiEngine& gui()
    {
        return gui_;
    }
    Engine3D& engine3D()
    {
        return engine3d_;
    }
    ClockSynth& clock()
    {
        return clock_;
    }
    const ClockSynth& clock() const
    {
        return clock_;
    }

    /** Puts the registers in the state the BIOS leaves after POST, for size bytes of video memory at vram (a power
     *  of two). */
    void reset(uint8_t* vram, uint32_t size);

    uint8_t* vram() const
    {
        return vram_;
    }
    /** Video memory size in bytes, a power of two. */
    uint32_t memorySize() const
    {
        return vram_size_;
    }

    /**
     * \brief Register access by dword index, 0x000-0x0FF block 0 and 0x100-0x1FF block 1.
     *
     * byte_mask selects the bytes (0x000000FF is byte 0); unselected bytes read as zero.
     */
    uint32_t readRegister(unsigned int index, uint32_t byte_mask = 0xFFFFFFFFu);
    void     writeRegister(unsigned int index, uint32_t value, uint32_t byte_mask = 0xFFFFFFFFu);

    /** Stored value, without the side effects of a read. */
    uint32_t reg(unsigned int index) const
    {
        return reg_[index & 0x1FFu];
    }

    /** Pixel clock in Hz selected by CLOCK_CNTL. */
    double pixelClock() const
    {
        return clock_.pixelClock(reg_[CLOCK_CNTL]);
    }

    /** Pixel clock in Hz of VCLK select, as VGA modes pick it. */
    double vgaClock(unsigned int select) const
    {
        return clock_.pixelClock(select & 3u);
    }

    /** The overlay as it shows now. */
    OverlayFrame overlayFrame() const
    {
        return overlay_.frame(clock_.ecpShift());
    }

    /** CRTC events, which latch their interrupt bits whether or not those are enabled. */
    void verticalBlankStarted();
    void scanlineStarted(unsigned int line);

    /** The bus moved the linear aperture; CONFIG_CNTL reports it. */
    void apertureMoved(uint32_t base)
    {
        aperture_base_ = base;
    }

    /** Bytes of video memory encoded in MEM_CNTL. */
    static uint32_t MemCntlSize(uint32_t mem_cntl, Generation generation);

private:
    void     raise(uint32_t interrupt);
    void     updateInterrupt();
    void     reportDeferredDrawing();
    void     apply(unsigned int index, uint32_t value, uint32_t byte_mask);
    uint32_t memCntlValue(uint32_t size) const;
    void     updateFifoSize();
    uint32_t readConfigCntl() const;

    /* BusMasterPort */
    bool     mastering() override;
    uint32_t readSystem(uint32_t addr) override;
    void     writeSystem(uint32_t addr, uint32_t value) override;
    uint32_t readFrameBuffer(uint32_t offset) override;
    void     writeFrameBuffer(uint32_t offset, uint32_t value) override;
    void     streamWrite(unsigned int index, uint32_t value) override;
    void     endOfList() override;

    const ChipInfo&              chip_;
    CardHost&                    host_;
    const Gfx3D::RendererFactory make_renderer_;
    GuiEngine                    gui_;
    Engine3D                     engine3d_;
    BusMaster                    bm_;
    ClockSynth                   clock_;
    Overlay                      overlay_;
    uint32_t                     reg_[0x200]    = {};
    uint8_t*                     vram_          = nullptr;
    uint32_t                     vram_size_     = 0;
    uint32_t                     aperture_base_ = 0;
    bool                         irq_           = false;
};

} // namespace Mach64

#endif
