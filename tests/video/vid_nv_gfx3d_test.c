/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 to NV15 renderer bridge: the backend a
 *          chip's renderer draws on.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
}

int
nv10_pfb_graph_aliased(const nv_t *d)
{
    (void) d;
    return 0;
}

/* The SDL3 lane chip draws where NV15_GFX3D says, on the host GPU gfx3d picks when it is unset; recorded or
   replayed inputs, and chips without the lane, draw in software. */
static void
test_backend(void)
{
    static const nv_chip_t sdl3   = { .gpu_lane = NV_GPU_LANE_SDL3 };
    static const nv_chip_t opengl = { .gpu_lane = NV_GPU_LANE_OPENGL };
    static const nv_chip_t none   = { .gpu_lane = NV_GPU_LANE_NONE };
    static const struct {
        const nv_chip_t *chip;
        int              inputs;
        const char      *setting;
        gfx3d_backend_t  backend;
    } cases[] = {
        { &sdl3,   0, NULL,       GFX3D_BACKEND_AUTO     },
        { &sdl3,   0, "auto",     GFX3D_BACKEND_AUTO     },
        { &sdl3,   0, "vulkan",   GFX3D_BACKEND_VULKAN   },
        { &sdl3,   0, "opengl",   GFX3D_BACKEND_OPENGL   },
        { &sdl3,   0, "software", GFX3D_BACKEND_SOFTWARE },
        { &sdl3,   1, NULL,       GFX3D_BACKEND_SOFTWARE },
        { &sdl3,   1, "vulkan",   GFX3D_BACKEND_SOFTWARE },
        { &opengl, 0, NULL,       GFX3D_BACKEND_SOFTWARE },
        { &opengl, 0, "vulkan",   GFX3D_BACKEND_SOFTWARE },
        { &none,   0, NULL,       GFX3D_BACKEND_SOFTWARE },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const gfx3d_backend_t backend = nv_gfx3d_backend(cases[i].chip, cases[i].inputs, cases[i].setting);

        CHECK(backend == cases[i].backend, "case %u: %s, expected %s", i, gfx3d_backend_name(backend),
              gfx3d_backend_name(cases[i].backend));
    }
}

int
main(void)
{
    test_backend();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
