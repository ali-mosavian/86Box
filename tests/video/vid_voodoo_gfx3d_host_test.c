/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo front-end of the triangle pipeline on a
 *          backend standing in for a host GPU: what it puts into video
 *          memory and when, and across threads, the render thread drawing
 *          while the FIFO and CPU threads hand pixels over.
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

#define FB_SIZE   (1 << 20)
#define ROW_BYTES 1024
#define HEIGHT    96
#define BUFFER    (ROW_BYTES * HEIGHT)
#define LINGER    100 /* ms a hand-over takes, for a draw from another thread to land in */

static int failures;

/* What the backend was asked. */
static struct {
    int      ranges; /* synchronize_range calls */
    uint32_t offset, size;
    int      written; /* cpu_written calls */
    int      waiting; /* what synchronize_range answers */
} seen;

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
    if (!handing_over_begun)
        return;
    handing_over = 1;
    thread_set_event(handing_over_begun);
    thread_wait_event(never, LINGER);
    handing_over = 0;
}

static int
backend_synchronize_range(UNUSED(void *priv), uint32_t offset, uint32_t size)
{
    seen.ranges++;
    seen.offset = offset;
    seen.size   = size;
    return seen.waiting;
}

static void
backend_cpu_written(UNUSED(void *priv), UNUSED(uint32_t offset), UNUSED(uint32_t size))
{
    seen.written++;
}

const gfx3d_backend_ops_t gfx3d_vulkan_ops = {
    .init              = backend_init,
    .close             = backend_close,
    .draw              = backend_draw,
    .synchronize       = backend_synchronize,
    .synchronize_range = backend_synchronize_range,
    .cpu_written       = backend_cpu_written
};

/* the host has no OpenGL or Metal */
const gfx3d_backend_ops_t gfx3d_opengl_ops = { .init = absent_init };
const gfx3d_backend_ops_t gfx3d_metal_ops  = { .init = absent_init };

static void
fail(const char *what)
{
    fprintf(stderr, "%s\n", what);
    failures++;
}

/* The config asking for no host GPU renderer opens none; one that asks opens the host's, and none where only
   software starts. */
static void
check_open_host(voodoo_t *voodoo)
{
    voodoo_gfx3d_t *g;

    voodoo->gpu_renderer = 0;
    if ((g = voodoo_gfx3d_open_host(voodoo))) {
        fail("open host: opened a renderer the config does not ask for");
        voodoo_gfx3d_close(g);
    }
    voodoo->gpu_renderer = 1;
    g                    = voodoo_gfx3d_open_host(voodoo);
    if (!g || strcmp(voodoo_gfx3d_backend(g), "vulkan"))
        fail("open host: did not open the host's GPU");
    voodoo_gfx3d_close(g);
    host_starts = 0;
    if ((g = voodoo_gfx3d_open_host(voodoo))) {
        fail("open host: opened a renderer where no host GPU starts");
        voodoo_gfx3d_close(g);
    }
    host_starts          = 1;
    voodoo->gpu_renderer = 0;
}

/* A triangle into the colour buffer at offset, all HEIGHT rows of it. */
static void
draw(voodoo_t *voodoo, voodoo_gfx3d_t *g, uint32_t offset)
{
    voodoo_params_t params;

    memset(&params, 0, sizeof(params));
    params.draw_offset = offset;
    params.row_width   = ROW_BYTES;
    params.vertexBx    = 16 << 4;
    params.vertexCy    = 16 << 4;
    voodoo_gfx3d_triangle(g, voodoo, &params);
}

/* The CPU reading or writing beside what was drawn leaves the renderer alone; over it, the renderer puts the bytes
   into video memory first and takes the write in after. Once nothing waits, nothing needs it. */
static void
check_cpu_access(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    memset(&seen, 0, sizeof(seen));
    voodoo_gfx3d_cpu_reads(g, 0, 4);
    if (seen.ranges)
        fail("cpu access: synchronized with nothing drawn");

    seen.waiting = 1; /* drawing elsewhere goes on waiting */
    draw(voodoo, g, BUFFER);
    voodoo_gfx3d_cpu_reads(g, 2 * BUFFER + 64, 4);
    voodoo_gfx3d_cpu_written(g, BUFFER - 4, 4);
    if (seen.ranges || seen.written)
        fail("cpu access: synchronized beside what was drawn");
    voodoo_gfx3d_cpu_reads(g, BUFFER + 64, 4);
    voodoo_gfx3d_cpu_written(g, BUFFER + 64, 4);
    if ((seen.ranges != 1) || (seen.offset != (BUFFER + 64)) || (seen.size != 4) || (seen.written != 1))
        fail("cpu access: not synchronized over what was drawn");

    seen.waiting = 0;
    voodoo_gfx3d_cpu_reads(g, BUFFER + 64, 4);
    voodoo_gfx3d_cpu_reads(g, BUFFER + 64, 4);
    voodoo_gfx3d_cpu_written(g, BUFFER + 64, 4);
    if ((seen.ranges != 2) || (seen.written != 1))
        fail("cpu access: synchronized after nothing waited");
}

/* A swap puts the buffer it shows into video memory; a retrace does again only when something was drawn into it. */
static void
check_show(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    memset(&seen, 0, sizeof(seen));
    seen.waiting = 1;
    draw(voodoo, g, 0);
    voodoo_gfx3d_show(g, voodoo, 0);
    if ((seen.ranges != 1) || (seen.offset != 0) || (seen.size != BUFFER))
        fail("show: shown buffer not synchronized");

    draw(voodoo, g, BUFFER);
    if (voodoo_gfx3d_retrace(g, voodoo) || (seen.ranges != 1))
        fail("show: retrace synchronized with nothing drawn into the shown buffer");

    draw(voodoo, g, 0);
    if (!voodoo_gfx3d_retrace(g, voodoo) || (seen.ranges != 2) || (seen.offset != 0) || (seen.size != BUFFER))
        fail("show: retrace left drawing into the shown buffer out");
    if (voodoo_gfx3d_retrace(g, voodoo) || (seen.ranges != 2))
        fail("show: retrace synchronized the shown buffer twice");
}

static void
hand_over(void *priv)
{
    voodoo_gfx3d_hand_over((voodoo_gfx3d_t *) priv);
}

/* A triangle the render thread draws while the CPU thread hands pixels over waits for the hand-over to end. */
static void
check_draw_waits_for_hand_over(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    thread_t *cpu;

    handing_over_begun = thread_create_event();
    never              = thread_create_event();
    overlapped         = 0;
    cpu                = thread_create_named(hand_over, g, "cpu");
    thread_wait_event(handing_over_begun, -1);
    draw(voodoo, g, 0);
    thread_wait(cpu);
    if (overlapped)
        fail("draw during hand-over: drawn while video memory was handed over");
}

int
main(void)
{
    voodoo_t       *voodoo = calloc(1, sizeof(voodoo_t));
    voodoo_gfx3d_t *g;

    voodoo->type      = VOODOO_3;
    voodoo->fb_mem    = calloc(1, FB_SIZE);
    voodoo->fb_mask   = FB_SIZE - 1;
    voodoo->row_width = ROW_BYTES;
    voodoo->v_disp    = HEIGHT;
    g                 = voodoo_gfx3d_open(voodoo, "vulkan");

    check_open_host(voodoo);
    check_cpu_access(voodoo, g);
    voodoo_gfx3d_synchronize(g);
    check_show(voodoo, g);
    voodoo_gfx3d_synchronize(g);
    check_draw_waits_for_hand_over(voodoo, g);

    voodoo_gfx3d_close(g);
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
