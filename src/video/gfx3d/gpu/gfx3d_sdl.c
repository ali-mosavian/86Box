/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the SDL the devices draw through.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <SDL3/SDL.h>
#include "gfx3d_sdl.h"

int
gfx3d_sdl_start(void)
{
    const char *driver;
    char       *before = NULL;
    int         ok;

    if (SDL_InitSubSystem(SDL_INIT_VIDEO))
        return 1;
    /* a host without a display: offscreen, the hint as it was after */
    driver = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
    if (driver)
        before = SDL_strdup(driver);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    ok = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (before)
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, before);
    else
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    SDL_free(before);
    return ok;
}

void
gfx3d_sdl_stop(void)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

int
gfx3d_sdl_cpu_device(const char *name)
{
    /* as the drivers name themselves: Mesa's GL_RENDERER and VkPhysicalDeviceProperties strings, SDL_gpu's own list
       of device names (SDL_GetGPUDeviceProperties), WARP as Direct3D's Basic Render Driver */
    static const char *const cpu[] = {
        "llvmpipe", "softpipe", "Software Rasterizer", "SwiftShader", "Basic Render Driver", "GDI Generic",
        "Software Renderer"
    };

    for (size_t i = 0; name && (i < (sizeof(cpu) / sizeof(cpu[0]))); i++)
        if (SDL_strstr(name, cpu[i]))
            return 1;
    return 0;
}
