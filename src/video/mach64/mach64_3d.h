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

/* Mach64 3D engine. The 3D Rage shades the rows of drawing engine rectangles and trapezoids from interpolator
 * start values and increments; the Rage Pro adds a triangle setup engine fed with vertices. Both reach video
 * memory as triangles through a Gfx3D::Renderer. */

#ifndef DOSBOX_MACH64_3D_H
#define DOSBOX_MACH64_3D_H

#include <stdint.h>

#include <functional>
#include <memory>

#include "../gfx3d/gfx3d.h"
#include "mach64_3d_state.h"
#include "mach64_chip.h"
#include "mach64_gui.h"

namespace Mach64
{

class Engine3D : public ScalerSource
{
public:
    using PaletteSource = std::function<const uint32_t*()>; /* palette DAC as ARGB8888 */

    Engine3D(const GuiEngine& gui, PaletteSource palette);
    ~Engine3D() override;

    void setGeneration(Generation generation)
    {
        generation_ = generation;
    }
    void setMemory(uint8_t* vram, uint32_t size, const Gfx3D::RendererFactory& make_renderer);
    void reset();

    /** Puts deferred drawing into video memory; see Gfx3D::Renderer::synchronize. */
    void synchronize();
    /** Puts deferred drawing over [offset, offset + size) into video memory; true while other drawing waits. */
    bool synchronize(uint32_t offset, uint32_t size);
    bool deferred() const;
    /** Fills where drawing waits; see Gfx3D::Renderer::fill. */
    bool fill(const Gfx3D::Fill& fill);

    /** Whether the register index (block 1 at 100h) belongs to the 3D engine. */
    static bool handles(unsigned int reg);

    uint32_t read(unsigned int reg) const;
    void     write(unsigned int reg, uint32_t value, uint32_t byte_mask = 0xFFFFFFFFu);

    void begin(int x, int y) override;
    void span(int y, int x0, int x1) override;

private:
    /** Attribute value at pixel (x, y) of the operation under way. */
    struct Interpolators;

    bool                rage_pro() const;
    PipelineInputs      inputs() const;
    Gfx3D::Vertex       spanVertex(float x, float y) const;
    Gfx3D::Vertex       setupVertex(unsigned int n) const;
    void                drawSetupTriangle();
    static unsigned int canonical(unsigned int reg);

    const GuiEngine&                 gui_;
    PaletteSource                    palette_;
    Generation                       generation_ = Generation::GT;
    std::unique_ptr<Gfx3D::Renderer> renderer_;
    uint32_t                         reg_[REG_COUNT] = {};
    Gfx3D::State                     span_state_;
    bool                             span_drawable_ = false;
    std::unique_ptr<Interpolators>   interp_;
};

} // namespace Mach64

#endif
