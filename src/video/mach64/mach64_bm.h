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

/* Mach64 bus master: descriptor tables that move dwords between system memory and frame buffer offsets, and the
 * BM_ADDR stream that GUI mastering feeds to the registers. Lists run to completion when started. */

#ifndef DOSBOX_MACH64_BM_H
#define DOSBOX_MACH64_BM_H

#include <stdint.h>

namespace Mach64
{

/** What the bus master reaches. */
class BusMasterPort
{
public:
    virtual ~BusMasterPort() = default;

    /** PCI bus mastering is allowed and BUS_CNTL does not disable it. */
    virtual bool mastering() = 0;

    /** Dwords at guest physical addresses. */
    virtual uint32_t readSystem(uint32_t addr)                  = 0;
    virtual void     writeSystem(uint32_t addr, uint32_t value) = 0;

    /** A dword at a frame buffer offset: video memory, or the register window at the top of the first 8 MB. */
    virtual uint32_t readFrameBuffer(uint32_t offset)                  = 0;
    virtual void     writeFrameBuffer(uint32_t offset, uint32_t value) = 0;

    /** A data dword of a BM_ADDR burst, to the register it addresses by dword index. */
    virtual void streamWrite(unsigned int index, uint32_t value) = 0;

    /** A system list ended. */
    virtual void endOfList() = 0;
};

class BusMaster
{
public:
    explicit BusMaster(BusMasterPort& port) : port_(port)
    {
    }

    void reset();

    /** Whether the register index belongs to the bus master. */
    static bool handles(unsigned int reg);

    uint32_t read(unsigned int reg) const;
    void     write(unsigned int reg, uint32_t value);

    /** The CPU wrote another register, which ends a BM_ADDR burst. */
    void endBurst()
    {
        burst_ = 0;
    }

    /**
     * \brief A drawing engine initiator was written with SRC_CNTL as given.
     *
     * \return true when the write started the GUI table instead of an operation
     */
    bool kick(uint32_t src_cntl);

private:
    struct Descriptor
    {
        uint32_t frame_offset, system_addr, command;
    };

    Descriptor fetch(uint32_t addr);
    void       transfer(const Descriptor& d, bool to_frame_buffer);
    void       stream(uint32_t value);
    void       runGuiTable();
    void       runSystemTable(uint32_t table);

    BusMasterPort& port_;
    uint32_t       gui_table_    = 0; /* the next descriptor, with the ring size code in 1:0 */
    uint32_t       system_table_ = 0;
    Descriptor     current_      = {};
    unsigned int   target_       = 0; /* BM_ADDR burst: next register and registers left */
    unsigned int   burst_        = 0;
    bool           running_      = false;
};

} // namespace Mach64

#endif
