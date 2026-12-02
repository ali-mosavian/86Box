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

#include "nv3_card.h"

namespace Nv3 {

namespace {

    const uint32_t PFB_CONFIG_0_RESET = 0x00001114u; /* 640 wide, 8 bpp, tiling off */
    const uint32_t PMC_ENABLE_RESET   = 0x11111111u; /* as the video BIOS leaves it */
    const uint64_t TIMER_MASK         = (1ull << 61) - 1u;

    /* VGA ports reachable through PRMVIO, PRMCIO and PRMDIO */
    bool IsVgaPort(uint32_t port)
    {
        return port >= 0x3B0 && port <= 0x3DF;
    }

    /* registers where writing 1 clears a bit; a partial write must not write back what it read */
    bool IsWriteOneToClear(uint32_t offset)
    {
        switch (offset) {
            case PBUS_BASE + PBUS_INTR:
            case PFIFO_BASE + PFIFO_INTR_0:
            case PTIMER_BASE + PTIMER_INTR:
            case PME_BASE + 0x100:
            case PGRAPH_BASE + PGRAPH_INTR:
            case PGRAPH_BASE + PGRAPH_INVALID:
            case PGRAPH_BASE + PGRAPH_DMA_INTR:
            case PRAMDAC_BASE + PRAMDAC_VIDEO_INTR:
                return true;
            default:
                return false;
        }
    }

} // namespace

Card::Card(Host &host, Gfx3D::RendererFactory make_renderer, bool timed_engine)
    : host_(host)
    , pgraph_(vram_, ramin_, host, std::move(make_renderer))
    , pfifo_(ramin_, pgraph_, host)
    , ramdac_(ramin_)
{
    ramin_.vram = &vram_;
    pgraph_.setClock(
        [this]() {
            return timerValue();
        });
    if (timed_engine)
        pgraph_.setMemoryClock([this]() { return ramdac_.memoryClock(); });
}

void
Card::configure(bool zx, uint8_t *vram, uint32_t vram_size)
{
    zx_        = zx;
    vram_.base = vram;
    vram_.size = vram_size;
    pfifo_.setZX(zx);
    pgraph_.setZX(zx);
    pgraph_.memoryChanged();
}

uint32_t
Card::straps() const
{
    /* ROM present, 128-bit memory, 14.318 MHz crystal, PCI; on NV3T bit 3 selects device ID 0x0019 */
    return 0x52u | (zx_ ? 0x08u : 0u);
}

void
Card::reset()
{
    pmc_intr_en_ = 0;
    pmc_enable_  = PMC_ENABLE_RESET;
    pmc_soft_    = 0;
    pbus_intr_ = pbus_intr_en_ = 0;
    for (uint32_t &r : pfb_)
        r = 0;
    for (uint32_t &r : pme_)
        r = 0;
    for (uint32_t &r : prm_)
        r = 0;
    for (uint32_t &r : extdev_)
        r = 0;
    pfb_[PFB_CONFIG_0 >> 2] = PFB_CONFIG_0_RESET;

    ptimer_intr_ = ptimer_intr_en_ = ptimer_alarm_ = 0;
    ptimer_div_                                    = 8;
    ptimer_mul_                                    = 3;
    base_value_ = checked_value_ = 0;
    base_ns_                     = host_.nanoseconds();
    host_.scheduleTimer(0);

    rma_addr_ = rma_data_ = 0;

    ramdac_.reset();
    ramdac_.setCrystal((straps() & 0x40u) ? 14318180u : 13500000u);
    pfifo_.reset();
    pgraph_.reset();
    irq_ = false;
    host_.setInterrupt(false);
}

uint32_t
Card::pfbBoot() const
{
    /* the RAM_AMOUNT encoding drivers read: 2 is 4 MB, 1 is 2 MB, 0 is 8 MB; bit 2 a 128-bit bus */
    switch (vram_.size) {
        case 8u << 20:
            return 0x4u;
        case 4u << 20:
            return 0x6u;
        default:
            return 0x5u;
    }
}

/* PTIMER */

uint64_t
Card::timerValue()
{
    const uint64_t now = host_.nanoseconds();
    if (!ptimer_mul_ || !ptimer_div_ || now <= base_ns_)
        return base_value_;
    const double ticks = (double) (now - base_ns_) * 1e-9 * (double) ramdac_.memoryClock() * (double) ptimer_mul_ / (double) ptimer_div_;
    return (base_value_ + (uint64_t) ticks * 32u) & TIMER_MASK;
}

void
Card::rebaseTimer()
{
    base_value_ = timerValue();
    base_ns_    = host_.nanoseconds();
}

void
Card::checkAlarm()
{
    const uint64_t now     = timerValue();
    const uint64_t elapsed = (now - checked_value_) & TIMER_MASK;
    uint64_t       dist    = (uint32_t) (ptimer_alarm_ - (uint32_t) checked_value_) & 0xFFFFFFE0u;
    if (!dist)
        dist = 1ull << 32; /* the match at the checked value itself was already seen */
    if (elapsed >= dist)
        ptimer_intr_ |= 1u;
    checked_value_ = now;
}

void
Card::scheduleAlarm()
{
    const double rate = (double) ramdac_.memoryClock() * (double) ptimer_mul_ / (ptimer_div_ ? (double) ptimer_div_ : 1.0);
    uint64_t delay = 0;
    if ((ptimer_intr_en_ & 1u) && !(ptimer_intr_ & 1u) && ptimer_div_ && rate > 0.0) {
        uint64_t dist = (uint32_t) (ptimer_alarm_ - (uint32_t) timerValue()) & 0xFFFFFFE0u;
        if (!dist)
            dist = 1ull << 32;
        delay = (uint64_t) ((double) (dist / 32u) / rate * 1e9) + 1u;
    }
    if (const uint64_t deadline = pgraph_.deadline()) {
        const uint64_t now = host_.nanoseconds();
        const uint64_t engine_delay = deadline > now ? deadline - now : 1;
        delay = delay ? std::min(delay, engine_delay) : engine_delay;
    }
    host_.scheduleTimer(delay);
}

bool
Card::serviceEngine()
{
    if (!pgraph_.deadline() || !pgraph_.retire(host_.nanoseconds()))
        return false;
    pfifo_.pull();
    return true;
}

void
Card::timerEvent()
{
    checkAlarm();
    serviceEngine();
    scheduleAlarm();
    updateInterrupt();
}

void
Card::synchronizeScanout(uint32_t offset, uint32_t size)
{
    if (!size) {
        pgraph_.flush3D();
        return;
    }

    if (pgraph_.flush3D(offset, size) && ramdac_.cursorEnabled()) {
        // The cursor is aligned to 2 KiB in RAMIN, where 16-byte blocks run backward.
        const uint32_t cursor = ramin_.address(ramdac_.cursorAddress() + 2048u - 16u);
        pgraph_.flush3D(cursor, 2048);
    }
}

void
Card::vblank(uint32_t scanout_offset, uint32_t scanout_size)
{
    synchronizeScanout(scanout_offset, scanout_size);
    pgraph_.vblank();
    updateInterrupt();
}

/* PMC */

uint32_t
Card::pmcInterrupts() const
{
    uint32_t intr = pmc_soft_;
    if (pfifo_.interruptPending())
        intr |= PMC_INTR_PFIFO;
    if (pgraph_.interruptPending())
        intr |= PMC_INTR_PGRAPH;
    if (pgraph_.dmaInterruptPending())
        intr |= PMC_INTR_PDMA;
    if (pgraph_.vblankPending())
        intr |= PMC_INTR_VBLANK;
    if (ptimer_intr_ & ptimer_intr_en_ & 1u)
        intr |= PMC_INTR_PTIMER;
    if (pbus_intr_ & pbus_intr_en_ & 1u)
        intr |= PMC_INTR_PBUS;
    if (pme_[0x100 >> 2] & pme_[0x140 >> 2])
        intr |= PMC_INTR_PMEDIA;
    if (ramdac_.read(PRAMDAC_VIDEO_INTR) & ramdac_.read(PRAMDAC_VIDEO_INTR_EN))
        intr |= PMC_INTR_PVIDEO;
    return intr;
}

void
Card::updateInterrupt()
{
    const uint32_t intr = pmcInterrupts();
    const bool     irq  = ((pmc_intr_en_ & 1u) && (intr & 0x7FFFFFFFu)) || ((pmc_intr_en_ & 2u) && (intr >> 31));
    if (irq != irq_) {
        irq_ = irq;
        host_.setInterrupt(irq);
    }
}

/* BAR0 */

uint32_t
Card::read(uint32_t offset, unsigned int size)
{
    if (serviceEngine()) {
        checkAlarm();
        scheduleAlarm();
    }
    offset &= 0xFFFFFFu;
    uint32_t value = 0;
    if (offset >= USER_BASE) {
        value = pfifo_.userRead(offset - USER_BASE);
        value >>= 8u * (offset & 3u);
    } else if (offset >= PRMFB_BASE && offset < PRMFB_END) {
        pgraph_.flush3D();
        for (unsigned int i = 0; i < size; i++)
            value |= (uint32_t) host_.systemRead(offset + i) << (8 * i);
    } else if (offset >= PROM_BASE && offset < PROM_END) {
        for (unsigned int i = 0; i < size; i++)
            value |= (uint32_t) host_.romRead(offset - PROM_BASE + i) << (8 * i);
    } else if ((offset & ~0xFFFu) == PRMVIO_BASE || (offset & ~0xFFFu) == PRMCIO_BASE || (offset & ~0xFFFu) == PRMDIO_BASE) {
        for (unsigned int i = 0; i < size; i++) {
            const uint32_t port = (offset + i) & 0xFFFu;
            value |= (uint32_t) (IsVgaPort(port) ? host_.portRead((uint16_t) port) : 0u) << (8 * i);
        }
    } else if (offset >= PRMA_BASE + 0x100 && offset < PRMA_BASE + 0x118) {
        for (unsigned int i = 0; i < size; i++)
            value |= (uint32_t) rmaRead(offset - PRMA_BASE - 0x100 + i) << (8 * i);
    } else
        value = read32(offset & ~3u) >> (8u * (offset & 3u));
    updateInterrupt();
    return size == 4 ? value : value & ((1u << (8 * size)) - 1u);
}

void
Card::write(uint32_t offset, uint32_t value, unsigned int size)
{
    const uint64_t deadline = pgraph_.deadline();
    serviceEngine();
    offset &= 0xFFFFFFu;
    if (size < 4)
        value &= (1u << (8 * size)) - 1u;
    const unsigned int shift = 8u * (offset & 3u);
    if (offset >= USER_BASE) {
        pfifo_.userWrite(offset - USER_BASE, value << shift, ((1u << size) - 1u) << (offset & 3u));
    } else if (offset >= PRMFB_BASE && offset < PRMFB_END) {
        pgraph_.flush3D();
        for (unsigned int i = 0; i < size; i++)
            host_.systemWrite(offset + i, (uint8_t) (value >> (8 * i)));
    } else if (offset >= PROM_BASE && offset < PROM_END) {
    } else if ((offset & ~0xFFFu) == PRMVIO_BASE || (offset & ~0xFFFu) == PRMCIO_BASE || (offset & ~0xFFFu) == PRMDIO_BASE) {
        for (unsigned int i = 0; i < size; i++) {
            const uint32_t port = (offset + i) & 0xFFFu;
            if (IsVgaPort(port))
                host_.portWrite((uint16_t) port, (uint8_t) (value >> (8 * i)));
        }
    } else if (offset >= PRMA_BASE + 0x100 && offset < PRMA_BASE + 0x118) {
        for (unsigned int i = 0; i < size; i++)
            rmaWrite(offset - PRMA_BASE - 0x100 + i, (uint8_t) (value >> (8 * i)));
    } else if (size == 4)
        write32(offset, value);
    else {
        const uint32_t aligned = offset & ~3u;
        const uint32_t mask    = ((1u << (8 * size)) - 1u) << shift;
        const uint32_t merged  = IsWriteOneToClear(aligned) ? value << shift : (read32(aligned) & ~mask) | (value << shift);
        write32(aligned, merged);
    }
    if (pgraph_.deadline() != deadline) {
        checkAlarm();
        scheduleAlarm();
    }
    updateInterrupt();
}

uint32_t
Card::read32(uint32_t offset)
{
    if (offset < PBUS_BASE) {
        switch (offset) {
            case PMC_BOOT_0:
                return zx_ ? 0x00030120u : 0x00030110u;
            case PMC_INTR_0:
                return pmcInterrupts();
            case PMC_INTR_EN_0:
                return pmc_intr_en_;
            case PMC_INTR_LINE:
                return irq_ ? 0u : 1u;
            case PMC_ENABLE:
                return pmc_enable_;
            default:
                return 0;
        }
    }
    if (offset < PFIFO_BASE) {
        const uint32_t r = offset - PBUS_BASE;
        if (r >= PBUS_PCI && r < PBUS_PCI + 0x100)
            return host_.configRead((uint8_t) (r - PBUS_PCI), 4);
        if (r == PBUS_INTR)
            return pbus_intr_;
        if (r == PBUS_INTR_EN)
            return pbus_intr_en_;
        return 0;
    }
    if (offset < PFIFO_END)
        return pfifo_.read(offset - PFIFO_BASE);
    if (offset >= PRM_BASE && offset < PRM_BASE + 0x1000)
        return prm_[(offset - PRM_BASE) >> 2];
    if (offset >= PTIMER_BASE && offset < PTIMER_BASE + 0x1000) {
        switch (offset - PTIMER_BASE) {
            case PTIMER_INTR:
                checkAlarm();
                return ptimer_intr_;
            case PTIMER_INTR_EN:
                return ptimer_intr_en_;
            case PTIMER_CLOCK_DIV:
                return ptimer_div_;
            case PTIMER_CLOCK_MUL:
                return ptimer_mul_;
            case PTIMER_TIME_LOW:
                return (uint32_t) timerValue();
            case PTIMER_TIME_HIGH:
                return (uint32_t) (timerValue() >> 32);
            case PTIMER_ALARM:
                return ptimer_alarm_;
            default:
                return 0;
        }
    }
    if (offset >= PFB_BASE && offset < PFB_BASE + 0x1000)
        return offset == PFB_BASE + PFB_BOOT_0 ? pfbBoot() : pfb_[(offset - PFB_BASE) >> 2];
    if (offset >= PEXTDEV_BASE && offset < PEXTDEV_BASE + 0x1000)
        return offset == PEXTDEV_BASE ? straps() : extdev_[(offset - PEXTDEV_BASE) >> 2];
    if (offset >= PME_BASE && offset < PME_BASE + 0x1000)
        return pme_[(offset - PME_BASE) >> 2];
    if (offset >= PGRAPH_BASE && offset < PGRAPH_END)
        return pgraph_.read(offset - PGRAPH_BASE);
    if (offset >= PRAMDAC_BASE && offset < PRAMDAC_BASE + 0x1000)
        return ramdac_.read(offset - PRAMDAC_BASE);
    return 0;
}

void
Card::write32(uint32_t offset, uint32_t value)
{
    if (offset < PBUS_BASE) {
        switch (offset) {
            case PMC_INTR_0:
                pmc_soft_ = value & PMC_INTR_SOFT;
                break;
            case PMC_INTR_EN_0:
                pmc_intr_en_ = value & 3u;
                break;
            case PMC_ENABLE:
                {
                    /* a unit whose bit is cleared is held in reset */
                    const uint32_t cleared = pmc_enable_ & ~value;
                    pmc_enable_            = value;
                    if (cleared & PMC_ENABLE_PFIFO)
                        pfifo_.reset();
                    if (cleared & PMC_ENABLE_PGRAPH)
                        pgraph_.reset();
                    pfifo_.pull();
                    break;
                }
            default:
                break;
        }
        return;
    }
    if (offset < PFIFO_BASE) {
        const uint32_t r = offset - PBUS_BASE;
        if (r >= PBUS_PCI && r < PBUS_PCI + 0x100)
            host_.configWrite((uint8_t) (r - PBUS_PCI), 4, value);
        else if (r == PBUS_INTR)
            pbus_intr_ &= ~value;
        else if (r == PBUS_INTR_EN)
            pbus_intr_en_ = value & 1u;
        return;
    }
    if (offset < PFIFO_END) {
        pfifo_.write(offset - PFIFO_BASE, value);
        pfifo_.pull();
        return;
    }
    if (offset >= PRM_BASE && offset < PRM_BASE + 0x1000) {
        prm_[(offset - PRM_BASE) >> 2] = value;
        return;
    }
    if (offset >= PTIMER_BASE && offset < PTIMER_BASE + 0x1000) {
        checkAlarm();
        switch (offset - PTIMER_BASE) {
            case PTIMER_INTR:
                ptimer_intr_ &= ~value;
                break;
            case PTIMER_INTR_EN:
                ptimer_intr_en_ = value & 1u;
                break;
            case PTIMER_CLOCK_DIV:
                rebaseTimer();
                ptimer_div_ = value & 0xFFFFu;
                break;
            case PTIMER_CLOCK_MUL:
                rebaseTimer();
                ptimer_mul_ = value & 0xFFFFu;
                break;
            case PTIMER_TIME_LOW:
                rebaseTimer();
                base_value_    = (base_value_ & ~0xFFFFFFFFull) | (value & 0xFFFFFFE0u);
                checked_value_ = base_value_;
                break;
            case PTIMER_TIME_HIGH:
                rebaseTimer();
                base_value_    = (base_value_ & 0xFFFFFFFFull) | (uint64_t) (value & 0x1FFFFFFFu) << 32;
                checked_value_ = base_value_;
                break;
            case PTIMER_ALARM:
                ptimer_alarm_ = value & 0xFFFFFFE0u;
                break;
            default:
                break;
        }
        scheduleAlarm();
        return;
    }
    if (offset >= PFB_BASE && offset < PFB_BASE + 0x1000) {
        if (offset != PFB_BASE + PFB_BOOT_0)
            pfb_[(offset - PFB_BASE) >> 2] = value;
        return;
    }
    if (offset >= PEXTDEV_BASE && offset < PEXTDEV_BASE + 0x1000) {
        if (offset != PEXTDEV_BASE)
            extdev_[(offset - PEXTDEV_BASE) >> 2] = value;
        return;
    }
    if (offset >= PME_BASE && offset < PME_BASE + 0x1000) {
        if (offset == PME_BASE + 0x100)
            pme_[0x100 >> 2] &= ~value;
        else
            pme_[(offset - PME_BASE) >> 2] = value;
        return;
    }
    if (offset >= PGRAPH_BASE && offset < PGRAPH_END) {
        pgraph_.write(offset - PGRAPH_BASE, value);
        pfifo_.pull();
        return;
    }
    if (offset >= PRAMDAC_BASE && offset < PRAMDAC_BASE + 0x1000) {
        if (offset - PRAMDAC_BASE == PRAMDAC_MPLL)
            rebaseTimer();
        if (ramdac_.write(offset - PRAMDAC_BASE, value) & (Ramdac::DISPLAY | Ramdac::CURSOR))
            host_.displayChanged();
        if (offset - PRAMDAC_BASE == PRAMDAC_MPLL)
            scheduleAlarm();
    }
}

/* BAR1 */

uint32_t
Card::bar1Read(uint32_t offset, unsigned int size)
{
    offset &= 0xFFFFFFu;
    if (offset < RAMIN_IN_BAR1)
        pgraph_.flush3D();
    uint32_t value = 0;
    for (unsigned int i = 0; i < size; i++) {
        const uint32_t o = offset + i;
        value |= (uint32_t) (o >= RAMIN_IN_BAR1 ? ramin_.read8(o - RAMIN_IN_BAR1) : vram_.read8(o)) << (8 * i);
    }
    return value;
}

void
Card::bar1Write(uint32_t offset, uint32_t value, unsigned int size)
{
    offset &= 0xFFFFFFu;
    if (offset < RAMIN_IN_BAR1)
        pgraph_.flush3D();
    for (unsigned int i = 0; i < size; i++) {
        const uint32_t o = offset + i;
        if (o >= RAMIN_IN_BAR1)
            ramin_.write8(o - RAMIN_IN_BAR1, (uint8_t) (value >> (8 * i)));
        else
            vram_.write8(o, (uint8_t) (value >> (8 * i)));
    }
}

/* real mode access: a window onto BAR0 (addresses below 16 MB) and BAR1 (above) */

uint32_t
Card::rmaTarget(uint32_t addr, unsigned int size)
{
    return addr < 0x1000000u ? read(addr, size) : bar1Read(addr - 0x1000000u, size);
}

void
Card::rmaTarget(uint32_t addr, uint32_t value, unsigned int size)
{
    if (addr < 0x1000000u)
        write(addr, value, size);
    else
        bar1Write(addr - 0x1000000u, value, size);
}

uint8_t
Card::rmaRead(unsigned int offset)
{
    const unsigned int b = offset & 3u;
    switch (offset >> 2) {
        case RMA_SIG >> 2:
            return (uint8_t) (PRMA_SIG >> (8 * b));
        case RMA_ADDR >> 2:
            return (uint8_t) (rma_addr_ >> (8 * b));
        case RMA_DATA >> 2:
        case RMA_DATA_INC >> 2:
            {
                if (b == 0)
                    rma_data_ = rmaTarget(rma_addr_, 4);
                const uint8_t v = (uint8_t) (rma_data_ >> (8 * b));
                if (b == 3 && (offset >> 2) == (RMA_DATA_INC >> 2))
                    rma_addr_ += 4;
                return v;
            }
        case RMA_DATA_PART >> 2:
        case RMA_PART_INC >> 2:
            return (uint8_t) rmaTarget(rma_addr_ + b, 1);
        default:
            return 0;
    }
}

void
Card::rmaWrite(unsigned int offset, uint8_t value)
{
    const unsigned int b     = offset & 3u;
    const unsigned int shift = 8u * b;
    switch (offset >> 2) {
        case RMA_ADDR >> 2:
            rma_addr_ = (rma_addr_ & ~(0xFFu << shift)) | (uint32_t) value << shift;
            break;
        case RMA_DATA >> 2:
        case RMA_DATA_INC >> 2:
            rma_data_ = (rma_data_ & ~(0xFFu << shift)) | (uint32_t) value << shift;
            if (b == 3) {
                rmaTarget(rma_addr_, rma_data_, 4);
                if ((offset >> 2) == (RMA_DATA_INC >> 2))
                    rma_addr_ += 4;
            }
            break;
        case RMA_DATA_PART >> 2:
        case RMA_PART_INC >> 2:
            rmaTarget(rma_addr_ + b, value, 1);
            break;
        default:
            break;
    }
}

uint8_t
Card::rmaPortRead(unsigned int port)
{
    const uint8_t v = rmaRead((ramdac_.crtc(CR_RMA) & 0x0Eu) * 2u + (port & 3u));
    updateInterrupt();
    return v;
}

void
Card::rmaPortWrite(unsigned int port, uint8_t value)
{
    rmaWrite((ramdac_.crtc(CR_RMA) & 0x0Eu) * 2u + (port & 3u), value);
    updateInterrupt();
}

} // namespace Nv3
