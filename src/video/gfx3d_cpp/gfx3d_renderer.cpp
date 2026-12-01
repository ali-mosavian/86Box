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

#include "gfx3d_cpp_internal.h"

#include <string.h>

namespace Gfx3D
{

namespace
{

class SoftwareRenderer : public Renderer
{
public:
    explicit SoftwareRenderer(const Memory& mem) : mem_(mem)
    {
    }

    void drawTriangle(const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                      float pixel_center) override
    {
        DrawTriangle(mem_, state, v0, v1, v2, pixel_center);
    }
    void synchronize() override
    {
    }
    bool deferred() const override
    {
        return false;
    }

private:
    Memory mem_;
};

} // namespace

bool Renderer::synchronize(uint32_t /*offset*/, uint32_t /*size*/)
{
    synchronize();
    return deferred();
}

bool Renderer::fill(const Fill& /*fill*/)
{
    return false;
}

Backend Renderer::backend() const
{
    return Backend::Software;
}

Transfers Renderer::transfers() const
{
    return Transfers();
}

std::unique_ptr<Renderer> CreateRenderer(const Memory& mem, Backend backend)
{
    if(backend == Backend::OpenGL)
    {
        std::unique_ptr<Renderer> gpu = CreateOpenGLRenderer(mem);
        if(gpu)
            return gpu;
    }
    return std::unique_ptr<Renderer>(new SoftwareRenderer(mem));
}

Backend BackendNamed(const char* setting)
{
    return strcmp(setting, "software") == 0 ? Backend::Software : Backend::OpenGL;
}

RendererFactory RendererFactoryFor(Backend backend)
{
    return [backend](const Memory& mem)
    {
        return CreateRenderer(mem, backend);
    };
}

} // namespace Gfx3D
