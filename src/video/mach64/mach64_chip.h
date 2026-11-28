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

/* The emulated members of the Mach64 family and what sets them apart. */

#ifndef DOSBOX_MACH64_CHIP_H
#define DOSBOX_MACH64_CHIP_H

#include <stdint.h>

#include "mach64_gui.h"

namespace Mach64
{

/** Chip generations, oldest first; comparisons rely on the order. */
enum class Generation : uint8_t
{
    GX,    /* 88800GX */
    CT,    /* 264CT: integrated DAC and PLL */
    VT,    /* 264VT: video overlay */
    GT,    /* 3D Rage: trapezoid 3D engine */
    GTB,   /* 3D Rage II/II+: VT-B register set, bus master */
    GTPro, /* 3D Rage Pro: triangle setup engine */
    LTPro, /* 3D Rage LT Pro */
    XL     /* Rage XL */
};

struct ChipInfo
{
    const char* name;
    Generation  generation;
    uint16_t    pci_device;
    uint32_t    config_chip_id;  /* CONFIG_CHIP_ID: revision 31:24, class 23:16, type 15:0 */
    uint32_t    default_memsize; /* bytes */
    uint32_t    max_memsize;

    bool has3D() const
    {
        return generation >= Generation::GT;
    }
    bool hasSetupEngine() const
    {
        return generation >= Generation::GTPro;
    }
    bool hasBlock1() const
    {
        return generation >= Generation::VT;
    }
    /** The overlay and the front-end scaler that feeds it. */
    bool hasOverlay() const
    {
        return generation >= Generation::VT;
    }
    bool hasBusMaster() const
    {
        return generation >= Generation::GTB;
    }
    /** The 4 KB register aperture of PCI BAR 2. */
    bool hasAuxAperture() const
    {
        return generation >= Generation::GTPro;
    }
    /** Integrated RAMDAC and clock synthesizer; the GX uses external parts. */
    bool hasIntegratedDac() const
    {
        return generation >= Generation::CT;
    }
    /** Block-relocatable I/O through PCI BAR 1, in place of the fixed sparse ports. */
    bool hasBlockIO() const
    {
        return generation >= Generation::CT;
    }
    /** The fixed ports (index << 10) | 2ECh; the LT Pro drops them. */
    bool hasSparseIO() const
    {
        return generation != Generation::LTPro;
    }

    GuiFeatures guiFeatures() const;
};

enum class Model : uint8_t
{
    Mach64GX,
    Mach64CT,
    Mach64VT,
    Rage,
    Rage2,
    RagePro,
    RageLTPro,
    RageXL
};

const ChipInfo& GetChipInfo(Model model);

} // namespace Mach64

#endif
