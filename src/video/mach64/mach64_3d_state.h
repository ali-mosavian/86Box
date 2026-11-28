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

/* Mach64 3D pixel pipeline registers, decoded into the shared pipeline's state. */

#ifndef DOSBOX_MACH64_3D_STATE_H
#define DOSBOX_MACH64_3D_STATE_H

#include <stdint.h>

#include <functional>

#include "../gfx3d/gfx3d.h"
#include "mach64_gui.h"

namespace Mach64
{

/** What the 3D pixel pipeline reads. */
struct PipelineInputs
{
    std::function<uint32_t(unsigned int)> reg; /* by block 0 index, or 100h + index for block 1 */
    Scissors                              scissors;
    bool                                  rage_pro = false; /* else the 3D Rage meanings */
    std::function<const uint32_t*()>      palette;          /* palette DAC as ARGB8888, for CI8 textures */
};

/**
 * \brief The pipeline state for 3D pixels: destination, scissors, Z, texture, blending and fog.
 *
 * Texture coordinates are normalized to the map width and height that DecodeState puts in the texture.
 *
 * \return false when the destination or texture format has no 3D path
 */
bool DecodeState(const PipelineInputs& in, Gfx3D::State& state);

/** Byte offset and pitch in pixels of a DST_OFF_PITCH style register. */
uint32_t OffPitchBytes(uint32_t off_pitch);
uint32_t OffPitchPixels(uint32_t off_pitch);

} // namespace Mach64

#endif
