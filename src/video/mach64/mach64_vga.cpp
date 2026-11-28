/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ATI extended VGA registers.
 */
#include "mach64_vga.h"

namespace Mach64 {

namespace {

const unsigned int ATI28 = 0x28;
const unsigned int ATI29 = 0x29;

} // namespace

/* Indices 80h-BFh: the offset every BIOS programs (VGA Register Guide 5-1). */
bool
VgaExtensions::selected() const
{
    return (index_ >> 6) == 2;
}

uint8_t
VgaExtensions::read(unsigned int scanline) const
{
    if (!selected())
        return 0xFF;
    switch (index_ & 0x3F) {
        case ATI28:
            return (scanline >> 8) & 3;
        case ATI29:
            return scanline & 0xFF;
        default:
            return regs_[index_ & 0x3F];
    }
}

void
VgaExtensions::write(uint8_t value)
{
    const unsigned int reg = index_ & 0x3F;

    if (selected() && reg != ATI28 && reg != ATI29)
        regs_[reg] = value;
}

} // namespace Mach64
