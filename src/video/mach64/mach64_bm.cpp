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

#include "mach64_bm.h"

#include "mach64_regs.h"

namespace Mach64
{

namespace
{

/* descriptor dword 2 */
const uint32_t kByteCount   = 0x1FFFu;
const uint32_t kHoldOffset  = 1u << 30;
const uint32_t kEndOfList   = 1u << 31;
const uint32_t kFrameOffset = 0xFFFFFFu;

/* BM_SYSTEM_TABLE triggers that start at once; the others wait for video capture */
const uint32_t kSystemToFrameBuffer = 0;
const uint32_t kFrameBufferToSystem = 1;

/* a system list without an end stops here */
const unsigned int kMaxSystemDescriptors = 65536;

} // namespace

void BusMaster::reset()
{
    gui_table_    = 0;
    system_table_ = 0;
    current_      = {};
    target_       = 0;
    burst_        = 0;
    running_      = false;
}

bool BusMaster::handles(unsigned int reg)
{
    return reg == BM_ADDR || reg == BM_GUI_TABLE_CMD || (reg >= BM_FRAME_BUF_OFFSET && reg <= BM_STATUS) ||
           reg == BM_GUI_TABLE || reg == BM_SYSTEM_TABLE;
}

uint32_t BusMaster::read(unsigned int reg) const
{
    switch(reg)
    {
    case BM_FRAME_BUF_OFFSET:
        return current_.frame_offset;
    case BM_SYSTEM_MEM_ADDR:
        return current_.system_addr;
    case BM_COMMAND:
        return current_.command;
    case BM_GUI_TABLE:
    case BM_GUI_TABLE_CMD:
        return gui_table_;
    case BM_SYSTEM_TABLE:
        return system_table_;
    default:
        return 0;
    }
}

void BusMaster::write(unsigned int reg, uint32_t value)
{
    switch(reg)
    {
    case BM_ADDR:
        stream(value);
        break;
    case BM_GUI_TABLE:
    case BM_GUI_TABLE_CMD:
        gui_table_ = value & ~0xCu;
        break;
    case BM_SYSTEM_TABLE:
        runSystemTable(value & ~0x8u);
        break;
    default:
        break;
    }
}

/* Header dwords give the first register (bit 8 selects block 1) and the count less one in 20:16; a burst may
 * continue in the next descriptor. */
void BusMaster::stream(uint32_t value)
{
    if(!burst_)
    {
        target_ = value & 0x1FFu;
        burst_  = ((value >> 16) & 0x1Fu) + 1;
        return;
    }
    port_.streamWrite(target_, value);
    target_ = (target_ + 1) & 0x1FFu;
    burst_--;
}

bool BusMaster::kick(uint32_t src_cntl)
{
    if(running_ || !(src_cntl & BUS_MASTER_EN) || ((src_cntl >> BUS_MASTER_OP_SHIFT) & 3u) != BM_OP_SYSTEM_TO_REG)
        return false;
    if(port_.mastering())
        runGuiTable();
    return true;
}

BusMaster::Descriptor BusMaster::fetch(uint32_t addr)
{
    current_.frame_offset = port_.readSystem(addr) & kFrameOffset;
    current_.system_addr  = port_.readSystem(addr + 4);
    current_.command      = port_.readSystem(addr + 8);
    return current_;
}

void BusMaster::transfer(const Descriptor& d, bool to_frame_buffer)
{
    const uint32_t count = d.command & kByteCount;
    for(uint32_t i = 0; i < count; i += 4)
    {
        const uint32_t frame = (d.command & kHoldOffset) ? d.frame_offset : d.frame_offset + i;
        if(to_frame_buffer)
            port_.writeFrameBuffer(frame, port_.readSystem(d.system_addr + i));
        else
            port_.writeSystem(d.system_addr + i, port_.readFrameBuffer(frame));
    }
}

/* The table is a ring of the size in BM_GUI_TABLE 1:0; the register is left on the descriptor after the last. Each
 * descriptor is read as it is reached, so one appended while the list runs is seen. */
void BusMaster::runGuiTable()
{
    running_            = true;
    const uint32_t ring = 16384u << (gui_table_ & 3u);
    uint32_t       addr = gui_table_ & ~0xFu;
    for(uint32_t n = 0; n < ring / 16; n++)
    {
        const Descriptor d = fetch(addr);
        addr               = (addr & ~(ring - 1)) | ((addr + 16) & (ring - 1));
        transfer(d, true);
        if(d.command & kEndOfList)
            break;
    }
    gui_table_ = addr | (gui_table_ & 3u);
    running_   = false;
}

void BusMaster::runSystemTable(uint32_t table)
{
    system_table_          = table;
    const uint32_t trigger = table & 7u;
    if(running_ || (trigger != kSystemToFrameBuffer && trigger != kFrameBufferToSystem) || !port_.mastering())
        return;
    running_      = true;
    uint32_t addr = table & ~0xFu;
    for(unsigned int n = 0; n < kMaxSystemDescriptors; n++)
    {
        const Descriptor d = fetch(addr);
        addr += 16;
        transfer(d, trigger == kSystemToFrameBuffer);
        if(d.command & kEndOfList)
            break;
    }
    system_table_ = addr | trigger;
    running_      = false;
    port_.endOfList();
}

} // namespace Mach64
