/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ATI extended VGA registers at 1CEh/1CFh, ATI00-ATI3F at
 *          indices 80h-BFh. The CT and later keep them only as storage
 *          (VT/RAGE RRG 9-14): their VGA-mode effects belong to the GX.
 */
#ifndef VIDEO_MACH64_VGA_H
#define VIDEO_MACH64_VGA_H

#include <stdint.h>

namespace Mach64 {

class VgaExtensions {
public:
    uint8_t index() const
    {
        return index_;
    }
    void setIndex(uint8_t index)
    {
        index_ = index;
    }
    /* scanline feeds ATI28 and ATI29, the read-only line counter. */
    uint8_t read(unsigned int scanline) const;
    void    write(uint8_t value);

private:
    bool selected() const;

    uint8_t index_    = 0;
    uint8_t regs_[64] = {};
};

} // namespace Mach64

#endif
