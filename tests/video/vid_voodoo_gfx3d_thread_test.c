/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo front-end of the triangle pipeline across
 *          threads: the render thread draws while the FIFO and CPU threads
 *          hand pixels over, through a backend standing in for Vulkan.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_gfx3d.h>
#include "gfx3d_internal.h"

#define FB_SIZE (1 << 20)
#define LINGER  100 /* ms a hand-over takes, for a draw from another thread to land in */

static event_t     *handing_over_begun;
static event_t     *never;
static volatile int handing_over;
static volatile int overlapped;

void
pclog(UNUSED(const char *fmt), ...)
{
}

static int host_starts = 1; /* the backend standing in for Vulkan starts */

static void *
backend_init(const gfx3d_memory_t *mem)
{
    return host_starts ? (void *) mem : NULL;
}

static void *
absent_init(UNUSED(const gfx3d_memory_t *mem))
{
    return NULL;
}

static void
backend_close(UNUSED(void *priv))
{
}

static int
backend_draw(UNUSED(void *priv), UNUSED(const gfx3d_state_t *state), UNUSED(const gfx3d_vertex_t *v0),
             UNUSED(const gfx3d_vertex_t *v1), UNUSED(const gfx3d_vertex_t *v2), UNUSED(float pixel_center))
{
    if (handing_over)
        overlapped = 1;
    return 1;
}

static void
backend_synchronize(UNUSED(void *priv))
{
    handing_over = 1;
    thread_set_event(handing_over_begun);
    thread_wait_event(never, LINGER);
    handing_over = 0;
}

const gfx3d_backend_ops_t gfx3d_vulkan_ops = {
    .init        = backend_init,
    .close       = backend_close,
    .draw        = backend_draw,
    .synchronize = backend_synchronize
};

/* the host has no OpenGL or Metal */
const gfx3d_backend_ops_t gfx3d_opengl_ops = { .init = absent_init };
const gfx3d_backend_ops_t gfx3d_metal_ops  = { .init = absent_init };

/* The config asking for no host GPU renderer opens none; one that asks opens the host's, and none where only
   software starts. */
static int
check_open_host(voodoo_t *voodoo)
{
    int             failures = 0;
    voodoo_gfx3d_t *g;

    voodoo->gpu_renderer = 0;
    if ((g = voodoo_gfx3d_open_host(voodoo))) {
        fprintf(stderr, "open host: opened a renderer the config does not ask for\n");
        voodoo_gfx3d_close(g);
        failures++;
    }
    voodoo->gpu_renderer = 1;
    g                    = voodoo_gfx3d_open_host(voodoo);
    if (!g || strcmp(voodoo_gfx3d_backend(g), "vulkan")) {
        fprintf(stderr, "open host: opened %s, not the host's GPU\n", g ? voodoo_gfx3d_backend(g) : "none");
        failures++;
    }
    voodoo_gfx3d_close(g);
    host_starts = 0;
    if ((g = voodoo_gfx3d_open_host(voodoo))) {
        fprintf(stderr, "open host: opened %s where no host GPU starts\n", voodoo_gfx3d_backend(g));
        voodoo_gfx3d_close(g);
        failures++;
    }
    host_starts          = 1;
    voodoo->gpu_renderer = 0;
    return failures;
}

static void
hand_over(void *priv)
{
    voodoo_gfx3d_hand_over((voodoo_gfx3d_t *) priv);
}

/* A triangle the render thread draws while the CPU thread hands pixels over waits for the hand-over to end. */
static int
check_draw_waits_for_hand_over(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    voodoo_params_t params;
    thread_t       *cpu;

    memset(&params, 0, sizeof(params));
    overlapped = 0;
    cpu        = thread_create_named(hand_over, g, "cpu");
    thread_wait_event(handing_over_begun, -1);
    voodoo_gfx3d_triangle(g, voodoo, &params);
    thread_wait(cpu);
    if (overlapped) {
        fprintf(stderr, "draw during hand-over: drawn while video memory was handed over\n");
        return 1;
    }
    return 0;
}

int
main(void)
{
    voodoo_t       *voodoo = calloc(1, sizeof(voodoo_t));
    voodoo_gfx3d_t *g;
    int             failures = 0;

    voodoo->type       = VOODOO_3;
    voodoo->fb_mem     = calloc(1, FB_SIZE);
    voodoo->fb_mask    = FB_SIZE - 1;
    handing_over_begun = thread_create_event();
    never              = thread_create_event();
    g                  = voodoo_gfx3d_open(voodoo, "vulkan");

    failures += check_open_host(voodoo);
    failures += check_draw_waits_for_hand_over(voodoo, g);

    voodoo_gfx3d_close(g);
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
