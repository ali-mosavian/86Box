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

/* NV3 PRAMDAC (PLLs, DAC control, hardware cursor) and the extended CRTC registers that drive scan-out. The
 * standard VGA registers stay in the VGA core. */

#ifndef DOSBOX_NV3_RAMDAC_H
#define DOSBOX_NV3_RAMDAC_H

#include <stdint.h>

#include "nv3_memory.h"
#include "nv3_regs.h"

namespace Nv3 {

/** Display timing in VGA character clocks (8 pixels) and scan lines, as derived from the VGA registers. */
struct Timing {
    unsigned long htotal, hdend, hbstart, hbend, hrstart, hrend;
    unsigned long vtotal, vdend, vbstart, vbend, vrstart, vrend;
};

class Ramdac {
public:
    /** What an extended CRTC write changed. */
    enum Effect : unsigned int {
        NONE    = 0,
        DISPLAY = 1,
        BANKS   = 2,
        CURSOR  = 4
    };

    explicit Ramdac(const Ramin &ramin)
        : ramin_(ramin)
    {
    }

    void setCrystal(uint32_t hz)
    {
        crystal_ = hz;
    }
    void reset();

    /** PRAMDAC access; reg is relative to BAR0 0x680000. Writes return the Effect. */
    uint32_t     read(uint32_t reg) const;
    unsigned int write(uint32_t reg, uint32_t value);

    /** SR06: 0x57 unlocks the extended CRTC registers, anything else locks them. */
    void writeLock(uint8_t value)
    {
        unlocked_ = value == SR_UNLOCK_VALUE;
    }
    uint8_t readLock() const
    {
        return unlocked_ ? 1 : 0;
    }

    /** Extended CRTC registers (index 0x19 and up). Locked registers read 0 and ignore writes. */
    unsigned int writeCrtc(uint8_t index, uint8_t value);
    uint8_t      readCrtc(uint8_t index, unsigned int scanline) const;
    uint8_t      crtc(uint8_t index) const
    {
        return cr_[index];
    }
    /** Sets an extended CRTC register regardless of the lock, as the video BIOS does. */
    void poke(uint8_t index, uint8_t value)
    {
        cr_[index] = value;
    }

    /** CR28 pixel format: 0 VGA, 1 8 bpp, 2 16 bpp, 3 32 bpp. */
    unsigned int depth() const
    {
        return cr_[CR_PIXEL] & 3u;
    }
    bool rgb565() const
    {
        return (regs_[PRAMDAC_GENERAL_CONTROL >> 2] & GENERAL_CONTROL_565) != 0;
    }
    bool dac8bit() const
    {
        return (regs_[PRAMDAC_GENERAL_CONTROL >> 2] & GENERAL_CONTROL_8BIT) != 0;
    }
    /** Start address bits 16-22, in dwords like the VGA start address. */
    uint32_t startHigh() const
    {
        return (uint32_t) (cr_[CR_REPAINT0] & 0x1Fu) << 16 | (uint32_t) ((cr_[CR_HEXTRA] >> 5) & 3u) << 21;
    }
    /** Row offset bits 8-11, in qwords like the VGA offset. */
    uint32_t offsetHigh() const
    {
        return (uint32_t) (cr_[CR_REPAINT0] >> 5) << 8 | (uint32_t) ((cr_[CR_EXTRA] >> 5) & 1u) << 11;
    }
    /** A0000 window offsets in bytes (32 KB banks: CR1D writes, CR1E reads). */
    uint32_t writeBank() const
    {
        return (uint32_t) cr_[CR_BANK_1D] << 15;
    }
    uint32_t readBank() const
    {
        return (uint32_t) cr_[CR_BANK_1E] << 15;
    }

    /** Adds the extended timing bits of CR25 and CR2D. */
    void extendTiming(Timing &t) const;

    uint32_t pllFrequency(uint32_t coeff) const;
    /** VPLL coefficients for the frequency closest to hz, with the VCO kept within 128-256 MHz when possible. */
    uint32_t pllCoefficients(uint32_t hz) const;
    uint32_t memoryClock() const
    {
        return pllFrequency(regs_[PRAMDAC_MPLL >> 2]);
    }
    /** The pixel clock: VPLL when selected, else the VGA clock picked by the miscellaneous output register. */
    uint32_t pixelClock(uint32_t vga_clock) const;

    bool cursorEnabled() const
    {
        return (cr_[CR_CURSOR1] & 1u) != 0;
    }
    /** Cursor image, 32x32 A1R5G5B5, as an instance memory offset. */
    uint32_t cursorAddress() const
    {
        return (uint32_t) (cr_[CR_CURSOR0] & 0x7Fu) << 16 | (uint32_t) (cr_[CR_CURSOR1] & 0xF8u) << 8;
    }
    /**
     * \brief Composites the cursor onto display line y.
     *
     * \param bytes_per_pixel  4 for xRGB8888, 2 for 15/16 bpp (565 when rgb565 is set)
     */
    void drawCursorLine(uint8_t *line, int y, unsigned int width, unsigned int bytes_per_pixel) const;

private:
    const Ramin &ramin_;
    uint32_t     crystal_     = 14318180;
    bool         unlocked_    = false;
    uint8_t      cr_[0x100]   = {};
    uint32_t     regs_[0x400] = {};
};

} // namespace Nv3

#endif
