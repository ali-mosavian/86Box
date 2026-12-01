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

/* A renderer that holds its drawing until synchronized, as one on the host GPU does. */

#ifndef DOSBOX_GFX3D_DEFERRING_RENDERER_H
#define DOSBOX_GFX3D_DEFERRING_RENDERER_H

#include <memory>
#include <vector>

#include "../../src/video/gfx3d_cpp/gfx3d.h"

namespace Gfx3D
{

class DeferringRenderer : public Renderer
{
public:
    explicit DeferringRenderer(const Memory& mem) : software_(CreateRenderer(mem, Backend::Software))
    {
    }
    void drawTriangle(const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                      float pixel_center) override
    {
        queue_.push_back({ state, { v0, v1, v2 }, pixel_center });
    }
    void synchronize() override
    {
        for(const Triangle& t : queue_)
            software_->drawTriangle(t.state, t.v[0], t.v[1], t.v[2], t.pixel_center);
        queue_.clear();
    }
    bool deferred() const override
    {
        return !queue_.empty();
    }

private:
    struct Triangle
    {
        State  state;
        Vertex v[3];
        float  pixel_center;
    };
    std::unique_ptr<Renderer> software_;
    std::vector<Triangle>     queue_;
};

inline RendererFactory DeferringRenderers()
{
    return [](const Memory& mem)
    {
        return std::unique_ptr<Renderer>(new DeferringRenderer(mem));
    };
}

} // namespace Gfx3D

#endif
