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
 *          and falling back to one this computer has; the swap interval,
 *          for VSync, where the API and system can go without it; and the
 *          GPU Vulkan draws with, given to each window as it is made. The shader pipelines (qt_quick_screenpipeline)
 *          register for the API chosen here.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_GRAPHICS_HPP
#define QT_MACHINE_GRAPHICS_HPP

#include <QList>
#include <QSGRendererInterface>

#include <functional>

namespace MachineGraphics {

using Api = QSGRendererInterface::GraphicsApi;

/* The systems Qt Quick draws differently on */
enum class System { Windows,
                    MacOS,
                    Other };
constexpr System thisSystem =
#if defined Q_OS_WINDOWS
    System::Windows;
#elif defined Q_OS_MACOS
    System::MacOS;
#else
    System::Other;
#endif

/* The APIs to try for a renderer's name, the best first: the one it names,
   then this platform's own (Direct3D 11, Metal or OpenGL), then software,
   which always works. An empty, unknown or VNC name is the automatic one. */
QList<Api> candidates(const char *renderer);
/* The first of them that available says this computer has */
Api choose(const char *renderer, const std::function<bool(Api)> &available);
/* Whether this computer draws with the API: it makes a context or a
   Vulkan instance with a GPU */
bool available(Api api);
/* Whether a window drawn with the API can go without VSync. On macOS, Qt
   Quick redraws a Metal layer, drawn with Metal or Vulkan, on the display's
   refresh alone: without VSync, a redraw it puts off while macOS draws the
   window is never sent, and the window stops drawing. */
bool canSkipVSync(Api api, System system = thisSystem);
/* The swap interval for VSync with the API: 1 waits for the display */
int swapInterval(Api api, bool vsync, System system = thisSystem);
/* Asks Qt Quick for the API, with the swap interval for VSync and, for
   Vulkan, the GPU by its index (negative for Qt's own choice). Before the
   first window: Qt Quick keeps the API it starts with. */
void apply(Api api, bool vsync, int vulkanDevice);

}

#endif
