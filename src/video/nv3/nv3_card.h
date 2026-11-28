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

/* NV3 chip: BAR0 register dispatch, PMC, PBUS, PTIMER, PFB, straps, real mode access and the BAR1 aperture, around
 * the PFIFO, PGRAPH and PRAMDAC engines. */

#ifndef DOSBOX_NV3_CARD_H
#define DOSBOX_NV3_CARD_H

#include <stdint.h>

#include "nv3_memory.h"
#include "nv3_pfifo.h"
#include "nv3_pgraph.h"
#include "nv3_ramdac.h"
#include "nv3_regs.h"

namespace Nv3 {

class Card {
public:
    explicit Card(Host                  &host,
                  Gfx3D::RendererFactory make_renderer = Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software),
                  bool timed_engine = true);
    Card(const Card &)            = delete;
    Card &operator=(const Card &) = delete;

    /** RIVA 128 or RIVA 128ZX with vram_size bytes (a power of two) at vram. */
    void configure(bool zx, uint8_t *vram, uint32_t vram_size);
    void reset();

    uint16_t deviceId() const
    {
        return zx_ ? 0x0019 : 0x0018;
    }
    uint8_t revision() const
    {
        return zx_ ? 0x20 : 0x10;
    }
    uint32_t straps() const;

    /** BAR0 access of size 1, 2 or 4 bytes, aligned to the size. */
    uint32_t read(uint32_t offset, unsigned int size);
    void     write(uint32_t offset, uint32_t value, unsigned int size);

    /** BAR1 access: video memory and its mirrors, with instance memory at 0xC00000. */
    uint32_t bar1Read(uint32_t offset, unsigned int size);
    void     bar1Write(uint32_t offset, uint32_t value, unsigned int size);

    /** Ports 0x3D0-0x3D3, which reach the real mode access window when CR38 bit 0 is set. */
    bool rmaEnabled() const
    {
        return (ramdac_.crtc(CR_RMA) & 1u) != 0;
    }
    uint8_t rmaPortRead(unsigned int port);
    void    rmaPortWrite(unsigned int port, uint8_t value);

    /** Start of vertical blank. */
    void synchronizeScanout(uint32_t offset, uint32_t size);
    void vblank(uint32_t scanout_offset = 0, uint32_t scanout_size = 0);
    /** The timer Host::scheduleTimer() asked for expired. */
    void timerEvent();

    /** PTIMER counter: 32 per tick of MCLK * CLOCK_MUL / CLOCK_DIV. */
    uint64_t timerValue();

    bool interruptAsserted() const
    {
        return irq_;
    }

    Pfifo &pfifo()
    {
        return pfifo_;
    }
    Pgraph &pgraph()
    {
        return pgraph_;
    }
    Ramdac &ramdac()
    {
        return ramdac_;
    }
    const Ramdac &ramdac() const
    {
        return ramdac_;
    }
    const Vram &vram() const
    {
        return vram_;
    }
    const Ramin &ramin() const
    {
        return ramin_;
    }

private:
    uint32_t read32(uint32_t offset);
    void     write32(uint32_t offset, uint32_t value);
    uint32_t pmcInterrupts() const;
    void     updateInterrupt();
    uint32_t pfbBoot() const;
    void     rebaseTimer();
    void     checkAlarm();
    void     scheduleAlarm();
    bool     serviceEngine();
    uint8_t  rmaRead(unsigned int offset);
    void     rmaWrite(unsigned int offset, uint8_t value);
    uint32_t rmaTarget(uint32_t addr, unsigned int size);
    void     rmaTarget(uint32_t addr, uint32_t value, unsigned int size);

    Host  &host_;
    Vram   vram_;
    Ramin  ramin_;
    Pgraph pgraph_;
    Pfifo  pfifo_;
    Ramdac ramdac_;
    bool   zx_  = false;
    bool   irq_ = false;

    uint32_t pmc_intr_en_ = 0, pmc_enable_ = 0, pmc_soft_ = 0;
    uint32_t pbus_intr_ = 0, pbus_intr_en_ = 0;
    uint32_t pfb_[0x400]    = {};
    uint32_t pme_[0x400]    = {};
    uint32_t prm_[0x400]    = {};
    uint32_t extdev_[0x400] = {};

    /* PTIMER: the counter is base_value_ at base_ns_ and runs from there */
    uint32_t ptimer_intr_ = 0, ptimer_intr_en_ = 0, ptimer_div_ = 0, ptimer_mul_ = 0, ptimer_alarm_ = 0;
    uint64_t base_value_ = 0, base_ns_ = 0, checked_value_ = 0;

    /* real mode access */
    uint32_t rma_addr_ = 0, rma_data_ = 0;
};

} // namespace Nv3

#endif
