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

#include "mach64_chip.h"

namespace Mach64
{

namespace
{

const uint32_t MB = 1024u * 1024u;

/* The GX reports the old five-bit-letter chip code (0xD7 is "GX"); later chips report their PCI device ID. The 3D
 * Rage and 264VT (VT-A3) have CFG_CHIP_VERSION 0, which tells them from the Rage II and VT-B with the same ID. */
const ChipInfo kChips[] = {
    { "ATI Mach64 GX", Generation::GX, 0x4758, 0x010000D7u, 2 * MB, 4 * MB },
    { "ATI Mach64 CT", Generation::CT, 0x4354, 0x00004354u, 2 * MB, 4 * MB },
    { "ATI Mach64 VT", Generation::VT, 0x5654, 0x08005654u, 2 * MB, 4 * MB },
    { "ATI 3D Rage", Generation::GT, 0x4754, 0x00004754u, 2 * MB, 4 * MB },
    { "ATI 3D Rage II+ DVD", Generation::GTB, 0x4755, 0x9A004755u, 4 * MB, 8 * MB },
    { "ATI 3D Rage Pro", Generation::GTPro, 0x4750, 0x5C004750u, 8 * MB, 16 * MB },
    { "ATI 3D Rage LT Pro", Generation::LTPro, 0x4C50, 0xDC004C50u, 8 * MB, 16 * MB },
    { "ATI Rage XL", Generation::XL, 0x4752, 0x27004752u, 8 * MB, 16 * MB },
};

} // namespace

GuiFeatures ChipInfo::guiFeatures() const
{
    GuiFeatures f;
    f.ct           = generation >= Generation::CT;
    f.rage3d       = generation >= Generation::GT;
    f.vt_b         = generation >= Generation::GTB;
    f.rage_pro     = generation >= Generation::GTPro;
    f.mem_boundary = generation <= Generation::CT;
    return f;
}

const ChipInfo& GetChipInfo(Model model)
{
    return kChips[(unsigned int)model];
}

} // namespace Mach64
