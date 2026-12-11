/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          How a machine's Qt Quick windows draw, by its renderer
 *          settings: the graphics API, asked for before the first window
 *          and falling back to one this computer has; VSync, by the swap
 *          interval or on macOS the Metal layer (qt_machine_metallayer),
 *          where the API and system can go without it, with window
 *          updates then sent at once; and the GPU Vulkan draws with, given
 *          to each window as it is made. The shader
 *          pipelines (qt_quick_screenpipeline) register for the API chosen
 *          here.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_GRAPHICS_HPP
#define QT_MACHINE_GRAPHICS_HPP

#include "qt_host_system.hpp"

#include <QList>
#include <QSGRendererInterface>
#include <QSurfaceFormat>

#include <functional>

namespace MachineGraphics {

using Api = QSGRendererInterface::GraphicsApi;

/* The systems Qt Quick draws differently on */
using System = Host::System;
using Host::thisSystem;

/* The APIs to try for a renderer's name, the best first: the one it names,
   then this platform's own (Direct3D 11, Metal or OpenGL), then software,
   which always works. An empty, unknown or VNC name is the automatic one. */
QList<Api> candidates(const char *renderer);
/* The first of them that available says this computer has */
Api choose(const char *renderer, const std::function<bool(Api)> &available);
/* Whether this computer draws with the API: it makes a context Qt Quick
   can draw with, or a Vulkan instance with a GPU */
bool available(Api api);
/* Whether Qt Quick draws with an OpenGL context of this format: its
   renderer needs OpenGL or OpenGL ES 2.0. A window on a display without a
   GPU driver, such as a virtual machine's or one over Remote Desktop, gets
   Windows' own OpenGL 1.1. */
bool drawsWithOpenGL(const QSurfaceFormat &context);
/* What turns VSync off for a window drawn with the API: Qt's swap interval,
   or on macOS, where Qt Quick redraws a Metal layer on the display's refresh
   alone, the layer. There a swap interval of 0 sends no redraw put off while
   macOS draws the window, and the window stops drawing, so it stays 1: a
   Metal window's layer shows each frame as soon as it is drawn instead, and
   Vulkan's, which MoltenVK sets up, always waits. */
enum class VSyncOff { BySwapInterval,
                      ByMetalLayer,
                      Never };
VSyncOff vsyncOff(Api api, System system = thisSystem);
/* Whether a window drawn with the API can go without VSync */
bool canSkipVSync(Api api, System system = thisSystem);
/* The swap interval for VSync with the API: 1 redraws on the display's
   refresh */
int swapInterval(Api api, bool vsync, System system = thisSystem);
/* Whether a machine's screen sends its window's update for each new frame
   itself (GuestScreen's drawsAtOnce): where Qt sends updates on the
   display's refresh with VSync off, as for a Metal layer on macOS. Elsewhere
   apply() has Qt send them at once; with VSync, the display waits for its
   refresh anyway. */
bool drawsAtOnce(Api api, bool vsync, System system = thisSystem);
/* Asks Qt Quick for the API, with VSync and, for Vulkan, the GPU by its
   index (negative for Qt's own choice); with VSync off, Qt sends each
   window's updates at once, not 5 ms later or, with Direct3D, at the
   display's vertical blank. Before the first window: Qt Quick keeps the API
   it starts with, and Qt reads when to send updates once. */
void apply(Api api, bool vsync, int vulkanDevice);
/* The API Qt Quick draws with, as apply asked: Qt itself reports OpenGL
   while it draws in software */
Api current();

}

#endif
