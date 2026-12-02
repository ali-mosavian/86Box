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

/* NV3 video memory, instance memory and the services the chip needs from the emulator. */

#ifndef DOSBOX_NV3_MEMORY_H
#define DOSBOX_NV3_MEMORY_H

#include <stdint.h>

namespace Nv3 {

/** Emulator services. The defaults do nothing, so tests override only what they use. */
class Host {
public:
    virtual ~Host() = default;

    /** Drives INTA#. */
    virtual void setInterrupt(bool /*asserted*/)
    {
    }
    /** Emulated time in nanoseconds. */
    virtual uint64_t nanoseconds()
    {
        return 0;
    }
    /** Byte access to a VGA port, for the PRMVIO, PRMCIO and PRMDIO aliases. */
    virtual uint8_t portRead(uint16_t /*port*/)
    {
        return 0xFF;
    }
    virtual void portWrite(uint16_t /*port*/, uint8_t /*value*/)
    {
    }
    /** PCI configuration space, for the PBUS mirror. */
    virtual uint32_t configRead(uint8_t /*reg*/, unsigned int /*size*/)
    {
        return 0;
    }
    virtual void configWrite(uint8_t /*reg*/, unsigned int /*size*/, uint32_t /*value*/)
    {
    }
    /** System memory, for DMA objects that target PCI or AGP. */
    virtual uint8_t systemRead(uint32_t /*addr*/)
    {
        return 0xFF;
    }
    virtual void systemReadBlock(uint32_t addr, uint8_t *dest, uint32_t bytes)
    {
        for (uint32_t i = 0; i < bytes; i++)
            dest[i] = systemRead(addr + i);
    }
    virtual void systemWrite(uint32_t /*addr*/, uint8_t /*value*/)
    {
    }
    /** Video BIOS image, for PROM. */
    virtual uint8_t romRead(uint32_t /*offset*/)
    {
        return 0xFF;
    }
    /** Scan-out state (depth, timing, start, pitch, palette width) changed. */
    virtual void displayChanged()
    {
    }
    /** The A0000 bank registers changed. */
    virtual void banksChanged()
    {
    }
    /** 3D drawing waits in the renderer until Pgraph::flush3D. */
    virtual void drawingDeferred()
    {
    }
    /** Asks for Card::timerEvent() in the given number of nanoseconds; 0 cancels. */
    virtual void scheduleTimer(uint64_t /*ns*/)
    {
    }
};

/** View of video memory. */
struct Vram {
    uint8_t *base = nullptr;
    uint32_t size = 0; /* a power of two */

    uint8_t read8(uint32_t addr) const
    {
        return base ? base[addr & (size - 1u)] : 0xFF;
    }
    void write8(uint32_t addr, uint8_t value) const
    {
        if (base)
            base[addr & (size - 1u)] = value;
    }
    uint16_t read16(uint32_t addr) const
    {
        return (uint16_t) (read8(addr) | (read8(addr + 1) << 8));
    }
    void write16(uint32_t addr, uint16_t value) const
    {
        write8(addr, (uint8_t) value);
        write8(addr + 1, (uint8_t) (value >> 8));
    }
    uint32_t read32(uint32_t addr) const
    {
        return (uint32_t) read16(addr) | ((uint32_t) read16(addr + 2) << 16);
    }
    void write32(uint32_t addr, uint32_t value) const
    {
        write16(addr, (uint16_t) value);
        write16(addr + 2, (uint16_t) (value >> 16));
    }
};

/**
 * \brief Instance memory (RAMIN): the top of video memory with its 16-byte blocks in reverse order.
 *
 * RAMIN offset o is video memory byte o ^ (size - 16).
 */
struct Ramin {
    const Vram *vram = nullptr;

    uint32_t address(uint32_t offset) const
    {
        return (offset ^ (vram->size - 16u)) & (vram->size - 1u);
    }
    uint8_t read8(uint32_t offset) const
    {
        return vram->read8(address(offset));
    }
    void write8(uint32_t offset, uint8_t value) const
    {
        vram->write8(address(offset), value);
    }
    uint32_t read32(uint32_t offset) const
    {
        return vram->read32(address(offset & ~3u));
    }
    void write32(uint32_t offset, uint32_t value) const
    {
        vram->write32(address(offset & ~3u), value);
    }
};

} // namespace Nv3

#endif
