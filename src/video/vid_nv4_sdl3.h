/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VIDEO_NV4_SDL3_H
#define VIDEO_NV4_SDL3_H

#include "gfx3d_cpp/gfx3d.h"

std::unique_ptr<Gfx3D::Renderer> nv15_create_host_renderer(const Gfx3D::Memory& memory);

#endif
