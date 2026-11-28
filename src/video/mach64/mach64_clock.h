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

/* Mach64 pixel clock: the ICS2595 clock chip of the GX, the integrated PLL of the CT and later. */

#ifndef DOSBOX_MACH64_CLOCK_H
#define DOSBOX_MACH64_CLOCK_H

#include <stdint.h>

#include "mach64_chip.h"

namespace Mach64
{

class ClockSynth
{
public:
    static const unsigned int PllRegCount = 0x40;
    /** Clock the BIOS and drivers program for extended modes. */
    static const unsigned int ModeClock    = 3;
    static const unsigned int RefDivider   = 45;
    static const unsigned int RefFrequency = 14318180;

    /** Power-on values as the BIOS leaves them: VCLK0/1 at the VGA clocks. */
    void reset(Generation generation);

    /** CLOCK_CNTL as read back from its stored value. */
    uint32_t readClockCntl(uint32_t stored) const;
    /** Applies a CLOCK_CNTL write; returns the value to store. */
    uint32_t writeClockCntl(uint32_t stored, uint32_t value, uint32_t byte_mask);

    /** Frequency in Hz that CLOCK_CNTL selects for the accelerator CRTC. */
    double pixelClock(uint32_t clock_cntl) const;

    /** Programs the mode clock close to hz; returns the CLOCK_CNTL value that selects it. */
    uint32_t programModeClock(double hz);

    /** log2 of the display clocks per scaler clock: ECP_DIV of PLL_VCLK_CNTL. */
    unsigned int ecpShift() const;

    uint8_t pllRegister(unsigned int index) const
    {
        return pll_[index % PllRegCount];
    }

private:
    void writePll(unsigned int index, uint8_t value);
    void shiftIcs2595(uint32_t old_cntl, uint32_t new_cntl);

    Generation generation_       = Generation::CT;
    uint8_t    pll_[PllRegCount] = {};
    /* GX: ICS2595 frequencies in Hz, and the serial word being shifted in */
    double   ics_clock_[16] = {};
    uint32_t ics_word_      = 0;
    int      ics_bits_      = -1;
};

} // namespace Mach64

#endif
