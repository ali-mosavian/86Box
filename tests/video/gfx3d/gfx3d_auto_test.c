/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what GFX3D_BACKEND_AUTO takes on a host
 *          whose only Vulkan and OpenGL devices rasterize on the CPU, as
 *          Mesa's lavapipe and llvmpipe do. The test's environment makes
 *          that host: Vulkan's loader sees lavapipe alone, OpenGL is
 *          Mesa's software. Auto must take the software backend, which
 *          is faster than either, while a backend asked for by name still
 *          opens on them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <86box/gfx3d.h>

#define SKIPPED 77 /* the exit code ctest counts as skipped */
#define VRAM    (1 << 16)

static int            failures;
static uint8_t        vram[VRAM];
static gfx3d_memory_t mem = { vram, VRAM };

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

/* The backend a renderer asked for backend opens on, or -1 when none opens. */
static int
opened(gfx3d_backend_t backend)
{
    gfx3d_renderer_t *r = gfx3d_renderer_create(&mem, backend);
    const int         b = r ? (int) gfx3d_renderer_backend(r) : -1;

    gfx3d_renderer_close(r);
    return b;
}

static void
expect(const char *what, int got, int want)
{
    if (got == want)
        return;
    printf("FAIL %s: %s, not %s\n", what, (got < 0) ? "none" : gfx3d_backend_name((gfx3d_backend_t) got),
           gfx3d_backend_name((gfx3d_backend_t) want));
    failures++;
}

int
main(void)
{
    const int vulkan = opened(GFX3D_BACKEND_VULKAN);
    const int opengl = opened(GFX3D_BACKEND_OPENGL);

    if ((vulkan != GFX3D_BACKEND_VULKAN) && (opengl != GFX3D_BACKEND_OPENGL)) {
        printf("no CPU Vulkan or OpenGL device here: skipped\n");
        return SKIPPED;
    }
    expect("auto", opened(GFX3D_BACKEND_AUTO), GFX3D_BACKEND_SOFTWARE);
    /* a backend that cannot start hands on as auto does */
    if (vulkan != GFX3D_BACKEND_VULKAN)
        expect("vulkan, not there", vulkan, GFX3D_BACKEND_SOFTWARE);
    if (opengl != GFX3D_BACKEND_OPENGL)
        expect("opengl, not there", opengl, GFX3D_BACKEND_SOFTWARE);
    printf("vulkan by name: %s, opengl by name: %s\n", (vulkan < 0) ? "none" : gfx3d_backend_name((gfx3d_backend_t) vulkan),
           (opengl < 0) ? "none" : gfx3d_backend_name((gfx3d_backend_t) opengl));
    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
