/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lane and the page marks the Mach64 and the Rage 128 share
 *          (vid_ati_lane.c, vid_ati_vram.c): the span compiler's switch,
 *          the backend's, a lane opened and closed, and the display pages
 *          a write marks, a write that wraps past the end of video memory
 *          among them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/gfx3d.h>
#include "../../../src/video/ati/vid_ati.h"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

static void
jit_tests(void)
{
    static const struct {
        const char      *env;
        int              recompiler;
        gfx3d_jit_mode_t want;
    } cases[] = {
        { NULL,     0, GFX3D_JIT_OFF    },
        { NULL,     1, GFX3D_JIT_ON     },
        { "",       1, GFX3D_JIT_ON     },
        { "0",      1, GFX3D_JIT_OFF    },
        { "1",      0, GFX3D_JIT_ON     },
        { "2",      0, GFX3D_JIT_ON     },
        { "x",      1, GFX3D_JIT_OFF    },
        { "verify", 0, GFX3D_JIT_VERIFY },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (cases[i].env)
            setenv("ATI_LANE_TEST_JIT", cases[i].env, 1);
        else
            unsetenv("ATI_LANE_TEST_JIT");
        CHECK(ati_lane_jit_mode("ATI_LANE_TEST_JIT", cases[i].recompiler) == cases[i].want);
    }
    unsetenv("ATI_LANE_TEST_JIT");
}

/* A lane draws on auto, gfx3d's order, unless the switch names a backend. */
static void
backend_tests(void)
{
    static const struct {
        const char     *env;
        gfx3d_backend_t want;
    } cases[] = {
        { NULL,       GFX3D_BACKEND_AUTO     },
        { "",         GFX3D_BACKEND_AUTO     },
        { "software", GFX3D_BACKEND_SOFTWARE },
        { "vulkan",   GFX3D_BACKEND_VULKAN   },
        { "opengl",   GFX3D_BACKEND_OPENGL   },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (cases[i].env)
            setenv("ATI_LANE_TEST_GFX3D", cases[i].env, 1);
        else
            unsetenv("ATI_LANE_TEST_GFX3D");
        CHECK(ati_lane_backend("ATI_LANE_TEST_GFX3D") == cases[i].want);
    }
    unsetenv("ATI_LANE_TEST_GFX3D");
}

static void
drawn(void *priv, uint32_t offset, uint32_t size)
{
    (void) priv;
    (void) offset;
    (void) size;
}

static void
open_tests(void)
{
    static uint8_t vram[1 << 16];
    ati_lane_t     lane;

    memset(&lane, 0, sizeof(lane));
    CHECK(ati_lane_open(&lane, vram, sizeof(vram), GFX3D_BACKEND_SOFTWARE, 2, GFX3D_JIT_OFF, drawn, NULL));
    CHECK(lane.vram.base == vram && lane.vram.size == sizeof(vram));
    CHECK(lane.renderer && (gfx3d_renderer_backend(lane.renderer) == GFX3D_BACKEND_SOFTWARE) && lane.guard);
    CHECK(!gfx3d_guard_holds(lane.guard));
    ati_lane_access(&lane, sizeof(vram) - 2, 8);
    ati_lane_written(&lane, sizeof(vram) - 2, 8);
    ati_lane_close(&lane);
    CHECK(!lane.renderer && !lane.guard);
}

/* Sixteen pages of video memory, page n marked n | 80h before each case. */
static monitor_t monitor;
static svga_t    svga;
static uint8_t   page_marks[16];

static unsigned
marked(uint32_t addr, uint32_t len)
{
    unsigned mask = 0;

    for (int n = 0; n < 16; n++)
        page_marks[n] = (uint8_t) (n | 0x80);
    ati_mark_changed(&svga, 0xffff, addr, len);
    for (int n = 0; n < 16; n++) {
        if (page_marks[n] == 7)
            mask |= 1u << n;
        else
            CHECK(page_marks[n] == (uint8_t) (n | 0x80));
    }
    return mask;
}

static void
mark_tests(void)
{
    svga.changedvram             = page_marks;
    svga.monitor                 = &monitor;
    monitor.mon_changeframecount = 7;

    CHECK(marked(0x1000, 0x2000) == 0x0006);
    CHECK(marked(0x0fff, 2) == 0x0003);
    CHECK(marked(0x2345, 1) == 0x0004);
    CHECK(marked(0x0000, 0x10000) == 0xffff);
    CHECK(marked(0xf800, 0x1000) == 0x8001);  /* wraps to the start */
    CHECK(marked(0x13000, 0x1800) == 0x0018); /* past the memory: masked */
    CHECK(marked(0x4000, 0) == 0);
}

int
main(void)
{
    jit_tests();
    backend_tests();
    open_tests();
    mark_tests();
    printf("ATI lane: %u failures\n", failures);
    return failures != 0;
}
