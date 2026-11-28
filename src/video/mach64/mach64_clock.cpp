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

#include "mach64_clock.h"

#include <algorithm>

#include <math.h>
#include <string.h>

namespace Mach64
{

namespace
{

enum PllIndex : unsigned int
{
    PLL_REF_DIV    = 0x02,
    PLL_GEN_CNTL   = 0x03,
    MCLK_FB_DIV    = 0x04,
    PLL_VCLK_CNTL  = 0x05,
    VCLK_POST_DIV  = 0x06,
    VCLK0_FB_DIV   = 0x07,
    PLL_EXT_CNTL   = 0x0B,
    PLL_TEST_COUNT = 0x0F,
};

const uint32_t CLOCK_SEL_MASK = 0x3u;
const uint32_t PLL_WR_EN      = 1u << 9;
const uint32_t PLL_DATA_MASK  = 0xFFu << 16;
const uint32_t ICS_DATA       = 1u << 2;
const uint32_t ICS_CLOCK      = 1u << 3;
const uint32_t ICS_STROBE     = 1u << 6;

const unsigned int kPostDividers[8] = { 1, 2, 4, 8, 3, 5, 6, 12 };

/* ICS2595 power-on table (BIOS kit PCLK_TABLE 1); entries 8 and C are the ones the BIOS programs. */
const double       kIcs2595Clocks[16] = { 50.35e6, 56.64e6, 63.00e6, 72.00e6, 40.00e6, 44.90e6, 49.50e6, 50.00e6,
                                          0.0,     110.0e6, 126.0e6, 135.0e6, 0.0,     80.00e6, 75.00e6, 65.00e6 };
const unsigned int kIcs2595ProgClock  = 8;
const unsigned int kIcs2595RefDiv     = 46;

unsigned int PllAddress(uint32_t clock_cntl)
{
    return (clock_cntl >> 10) & 0x3Fu;
}

} // namespace

void ClockSynth::reset(Generation generation)
{
    generation_ = generation;
    memset(pll_, 0, sizeof(pll_));
    pll_[PLL_REF_DIV]      = RefDivider;
    pll_[PLL_GEN_CNTL]     = 0x14; /* OSC_EN, MCLK = PLLMCLK/2 */
    pll_[MCLK_FB_DIV]      = 0xC6; /* 63 MHz */
    pll_[PLL_VCLK_CNTL]    = 0x03; /* VCLK from the PLL */
    pll_[VCLK_POST_DIV]    = 0x6A; /* /4 /4 /4 /2 */
    pll_[VCLK0_FB_DIV + 0] = 0x9E; /* 25.18 MHz */
    pll_[VCLK0_FB_DIV + 1] = 0xB2; /* 28.32 MHz */
    pll_[VCLK0_FB_DIV + 2] = 0xC6; /* 31.50 MHz */
    pll_[VCLK0_FB_DIV + 3] = 0x9E; /* 50.28 MHz */
    if(generation >= Generation::GTB)
        pll_[PLL_EXT_CNTL] = 0x01; /* XCLK = PLLMCLK/2; drivers reject sources above 4 */

    memcpy(ics_clock_, kIcs2595Clocks, sizeof(ics_clock_));
    ics_bits_ = -1;
    ics_word_ = 0;
}

uint32_t ClockSynth::readClockCntl(uint32_t stored) const
{
    if(generation_ == Generation::GX)
        return stored;
    return (stored & ~PLL_DATA_MASK) | ((uint32_t)pllRegister(PllAddress(stored)) << 16);
}

uint32_t ClockSynth::writeClockCntl(uint32_t stored, uint32_t value, uint32_t byte_mask)
{
    const uint32_t merged = (stored & ~byte_mask) | (value & byte_mask);
    if(generation_ == Generation::GX)
        shiftIcs2595(stored, merged);
    else if((byte_mask & PLL_DATA_MASK) && (merged & PLL_WR_EN))
        writePll(PllAddress(merged), (uint8_t)(merged >> 16));
    return merged;
}

void ClockSynth::writePll(unsigned int index, uint8_t value)
{
    index &= generation_ < Generation::GTB ? 0x0Fu : 0x3Fu; /* the CT and VT decode four address bits */
    pll_[index] = index == PLL_TEST_COUNT ? 0 : value;      /* read only; a write resets it */
}

/* The GX shifts a 20-bit word into the ICS2595 on rising edges of the clock line while the strobe is set:
 * a start bit 1, then two zero bits, the 5-bit location and 13 program bits, all LSB first. */
void ClockSynth::shiftIcs2595(uint32_t old_cntl, uint32_t new_cntl)
{
    if(!(new_cntl & ICS_STROBE) || (old_cntl & ICS_CLOCK) || !(new_cntl & ICS_CLOCK))
        return;
    const uint32_t bit = (new_cntl & ICS_DATA) ? 1u : 0u;
    if(ics_bits_ < 0)
    {
        if(bit)
        {
            ics_bits_ = 0;
            ics_word_ = 0;
        }
        return;
    }
    ics_word_ |= bit << ics_bits_;
    if(++ics_bits_ < 20)
        return;

    const unsigned int location = (ics_word_ >> 2) & 0x1Fu;
    const unsigned int n        = ((ics_word_ >> 7) & 0xFFu) + 257u;
    const unsigned int divider  = 8u >> ((ics_word_ >> 16) & 3u);
    if(location < 16)
        ics_clock_[location] = (double)RefFrequency * n / (kIcs2595RefDiv * divider);
    ics_bits_ = -1;
}

unsigned int ClockSynth::ecpShift() const
{
    return std::min((pll_[PLL_VCLK_CNTL] >> 4) & 3u, 2u); /* 3 is reserved */
}

double ClockSynth::pixelClock(uint32_t clock_cntl) const
{
    if(generation_ == Generation::GX)
    {
        static const unsigned int dividers[4] = { 1, 2, 4, 1 };
        return ics_clock_[clock_cntl & 0xFu] / dividers[(clock_cntl >> 4) & 3u];
    }
    if((pll_[PLL_VCLK_CNTL] & 3u) != 3u)
        return RefFrequency; /* XTALIN or an external source */

    const unsigned int select = clock_cntl & CLOCK_SEL_MASK;
    unsigned int       code   = (pll_[VCLK_POST_DIV] >> (select * 2)) & 3u;
    if(generation_ >= Generation::GTB && ((pll_[PLL_EXT_CNTL] >> (4 + select)) & 1u))
        code |= 4u;
    const unsigned int fb      = pll_[VCLK0_FB_DIV + select];
    const unsigned int ref_div = pll_[PLL_REF_DIV];
    if(!fb || !ref_div)
        return 0.0;
    return 2.0 * RefFrequency * fb / ((double)ref_div * kPostDividers[code]);
}

uint32_t ClockSynth::programModeClock(double hz)
{
    if(generation_ == Generation::GX)
    {
        ics_clock_[kIcs2595ProgClock] = hz;
        return kIcs2595ProgClock;
    }

    /* Feedback dividers from 80h up keep the VCO in its lock range; post code 5 is avoided, some drivers
     * divide by zero on it. */
    const unsigned int codes      = generation_ >= Generation::GTB ? 8 : 4;
    double             best_error = 1e30;
    unsigned int       best_code = 0, best_fb = 0x80;
    for(unsigned int code = 0; code < codes; code++)
    {
        if(code == 5)
            continue;
        const double fb = hz * pll_[PLL_REF_DIV] * kPostDividers[code] / (2.0 * RefFrequency);
        const long   n  = lround(fb);
        if(n < 0x80 || n > 0xFF)
            continue;
        const double error = fabs(2.0 * RefFrequency * n / ((double)pll_[PLL_REF_DIV] * kPostDividers[code]) - hz);
        if(error < best_error)
        {
            best_error = error;
            best_code  = code;
            best_fb    = (unsigned int)n;
        }
    }

    pll_[VCLK0_FB_DIV + ModeClock] = (uint8_t)best_fb;
    pll_[VCLK_POST_DIV] =
        (uint8_t)((pll_[VCLK_POST_DIV] & ~(3u << (ModeClock * 2))) | ((best_code & 3u) << (ModeClock * 2)));
    if(generation_ >= Generation::GTB)
    {
        const uint8_t alt  = (uint8_t)(1u << (4 + ModeClock));
        pll_[PLL_EXT_CNTL] = (uint8_t)((best_code & 4u) ? (pll_[PLL_EXT_CNTL] | alt) : (pll_[PLL_EXT_CNTL] & ~alt));
    }
    return ModeClock;
}

} // namespace Mach64
