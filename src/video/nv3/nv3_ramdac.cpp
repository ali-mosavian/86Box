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

#include "nv3_ramdac.h"

namespace Nv3 {

namespace {

    /* 100.2 MHz and 25.06 MHz from the 14.318 MHz crystal */
    const uint32_t MPLL_RESET = 0x00017E09u;
    const uint32_t VPLL_RESET = 0x00023F09u;

    uint32_t WriteMask(uint32_t reg)
    {
        switch (reg) {
            case PRAMDAC_CURSOR_POS:
                return 0x0FFF0FFFu;
            case PRAMDAC_MPLL:
            case PRAMDAC_VPLL:
            case PRAMDAC_VPLLB:
                return 0x0007FFFFu;
            case PRAMDAC_PLL_SELECT:
                return 0x13111110u;
            case PRAMDAC_GENERAL_CONTROL:
                return 0x11131113u;
            default:
                return 0xFFFFFFFFu;
        }
    }

    int SignExtend12(uint32_t v)
    {
        return (int) ((v & 0xFFFu) ^ 0x800u) - 0x800;
    }

    uint32_t Expand5(uint32_t v)
    {
        return (v << 3) | (v >> 2);
    }

} // namespace

void
Ramdac::reset()
{
    for (uint32_t &r : regs_)
        r = 0;
    for (uint8_t &r : cr_)
        r = 0;
    regs_[PRAMDAC_MPLL >> 2] = MPLL_RESET;
    regs_[PRAMDAC_VPLL >> 2] = VPLL_RESET;
    cr_[CR_I2C_WRITE]        = 0x30;
    unlocked_                = false;
}

uint32_t
Ramdac::read(uint32_t reg) const
{
    return regs_[(reg & 0xFFFu) >> 2];
}

unsigned int
Ramdac::write(uint32_t reg, uint32_t value)
{
    reg &= 0xFFCu;
    if (reg == PRAMDAC_VIDEO_INTR) {
        regs_[reg >> 2] &= ~value;
        return NONE;
    }
    const uint32_t mask = WriteMask(reg);
    const uint32_t old  = regs_[reg >> 2];
    regs_[reg >> 2]     = (old & ~mask) | (value & mask);
    if (regs_[reg >> 2] == old)
        return NONE;
    switch (reg) {
        case PRAMDAC_VPLL:
        case PRAMDAC_PLL_SELECT:
        case PRAMDAC_GENERAL_CONTROL:
            return DISPLAY;
        case PRAMDAC_CURSOR_POS:
            return CURSOR;
        default:
            return NONE;
    }
}

unsigned int
Ramdac::writeCrtc(uint8_t index, uint8_t value)
{
    if (!unlocked_)
        return NONE;
    const uint8_t old = cr_[index];
    cr_[index]        = value;
    if (old == value)
        return NONE;
    switch (index) {
        case CR_REPAINT0:
        case CR_EXTRA:
        case CR_PIXEL:
        case CR_HEXTRA:
            return DISPLAY;
        case CR_BANK_1D:
        case CR_BANK_1E:
            return BANKS;
        case CR_CURSOR0:
        case CR_CURSOR1:
            return CURSOR;
        default:
            return NONE;
    }
}

uint8_t
Ramdac::readCrtc(uint8_t index, unsigned int scanline) const
{
    if (!unlocked_)
        return 0;
    switch (index) {
        case 0x34:
            return (uint8_t) scanline;
        case 0x35:
            return (uint8_t) ((scanline >> 8) & 7u);
        case CR_I2C_READ:
            /* no display data channel device: the lines read back what is driven */
            return (uint8_t) (((cr_[CR_I2C_WRITE] >> 4) & 1u) << 3 | ((cr_[CR_I2C_WRITE] >> 5) & 1u) << 2);
        default:
            return cr_[index];
    }
}

void
Ramdac::extendTiming(Timing &t) const
{
    const uint32_t h = cr_[CR_HEXTRA], v = cr_[CR_EXTRA];
    t.htotal += (h & 1u) << 8;
    t.hdend += ((h >> 1) & 1u) << 8;
    t.hbstart += ((h >> 2) & 1u) << 8;
    t.hbend += ((h >> 2) & 1u) << 8;
    t.hrstart += ((h >> 3) & 1u) << 8;
    t.hrend += ((h >> 3) & 1u) << 8;
    t.vtotal += (v & 1u) << 10;
    t.vdend += ((v >> 1) & 1u) << 10;
    t.vrstart += ((v >> 2) & 1u) << 10;
    t.vrend += ((v >> 2) & 1u) << 10;
    t.vbstart += ((v >> 3) & 1u) << 10;
    t.vbend += ((v >> 3) & 1u) << 10;
}

uint32_t
Ramdac::pllFrequency(uint32_t coeff) const
{
    const uint32_t m = coeff & 0xFFu, n = (coeff >> 8) & 0xFFu, p = (coeff >> 16) & 7u;
    if (!m)
        return 0;
    return (uint32_t) (((uint64_t) crystal_ * n / m) >> p);
}

uint32_t
Ramdac::pllCoefficients(uint32_t hz) const
{
    const unsigned int m_min = crystal_ > 14000000u ? 8u : 7u;
    uint32_t           best = 0, best_err = 0xFFFFFFFFu;
    for (unsigned int pass = 0; pass < 2 && !best; pass++) {
        for (unsigned int p = 0; p <= 3; p++) {
            const uint64_t vco = (uint64_t) hz << p;
            if (pass == 0 && (vco < 128000000u || vco > 256000000u))
                continue;
            for (unsigned int m = m_min; m <= m_min + 5u; m++) {
                const uint64_t n = (vco * m + crystal_ / 2u) / crystal_;
                if (n < 1 || n > 255)
                    continue;
                const uint32_t coeff = p << 16 | (uint32_t) n << 8 | m;
                const uint32_t f     = pllFrequency(coeff);
                const uint32_t err   = f > hz ? f - hz : hz - f;
                if (err < best_err) {
                    best_err = err;
                    best     = coeff;
                }
            }
        }
    }
    return best;
}

uint32_t
Ramdac::pixelClock(uint32_t vga_clock) const
{
    if (!(regs_[PRAMDAC_PLL_SELECT >> 2] & PLL_SELECT_VPLL_PROG))
        return vga_clock;
    const uint32_t f = pllFrequency(regs_[PRAMDAC_VPLL >> 2]);
    return f ? f : vga_clock;
}

void
Ramdac::drawCursorLine(uint8_t *line, int y, unsigned int width, unsigned int bytes_per_pixel) const
{
    const uint32_t pos = regs_[PRAMDAC_CURSOR_POS >> 2];
    const int      cx = SignExtend12(pos), cy = SignExtend12(pos >> 16);
    const int      row = y - cy;
    if (!cursorEnabled() || row < 0 || row >= 32)
        return;
    const uint32_t base = cursorAddress() + (uint32_t) row * 64u;
    for (int col = 0; col < 32; col++) {
        const int x = cx + col;
        if (x < 0 || x >= (int) width)
            continue;
        const uint32_t texel = ramin_.read8(base + 2u * col) | (uint32_t) ramin_.read8(base + 2u * col + 1u) << 8;
        if (!texel)
            continue;
        /* bit 15 set: opaque colour; clear: the colour is XORed onto the screen */
        const bool     opaque = (texel & 0x8000u) != 0;
        const uint32_t r = (texel >> 10) & 0x1Fu, g = (texel >> 5) & 0x1Fu, b = texel & 0x1Fu;
        if (bytes_per_pixel == 4) {
            uint8_t       *p   = line + 4 * x;
            const uint32_t rgb = Expand5(r) << 16 | Expand5(g) << 8 | Expand5(b);
            const uint32_t cur = p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16;
            const uint32_t out = opaque ? rgb : cur ^ rgb;
            p[0]               = (uint8_t) out;
            p[1]               = (uint8_t) (out >> 8);
            p[2]               = (uint8_t) (out >> 16);
        } else {
            uint8_t       *p   = line + 2 * x;
            const uint32_t pix = rgb565() ? (r << 11 | (g << 1 | g >> 4) << 5 | b) : (r << 10 | g << 5 | b);
            const uint32_t cur = p[0] | (uint32_t) p[1] << 8;
            const uint32_t out = opaque ? pix : cur ^ pix;
            p[0]               = (uint8_t) out;
            p[1]               = (uint8_t) (out >> 8);
        }
    }
}

} // namespace Nv3
