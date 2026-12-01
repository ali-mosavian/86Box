/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VIDEO_NV4_SDL3_H
#define VIDEO_NV4_SDL3_H

#include "gfx3d_cpp/gfx3d.h"

extern "C" {
#include <86box/gfx3d.h>
}

// Draws through `renderer`, a host GPU renderer over `memory` that the caller owns, telling `guard` what it draws.
std::unique_ptr<Gfx3D::Renderer> nv15_create_host_renderer(const Gfx3D::Memory& memory, gfx3d_renderer_t *renderer,
                                                           gfx3d_guard_t *guard);

#endif
