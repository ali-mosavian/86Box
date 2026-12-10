/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3, NV4 and NV5 video overlay (PVIDEO in the PRAMDAC's
 *          page).
 *
 *          One window from two buffers. Each buffer has an in-use bit in
 *          OE_STATE (the overlay engine's) and one in SU_STATE (the
 *          driver's): the driver hands a buffer over by making them
 *          equal, the engine hands it back by making them differ, with a
 *          toggle of its notify bit and the interrupt, once it has shown
 *          the buffer for a frame. OE_STATE bit 24 is the buffer shown
 *          last, the engine's and the driver's to write: the other one is
 *          next. The buffer on screen stays there until the next is
 *          handed over.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/video.h>
#include "vid_nv.h"

#define NV4_PVIDEO_CURRENT   (1u << 24)             /* OE_STATE: the buffer shown last */
#define NV4_PVIDEO_IN_USE(i) (1u << (16 + 4 * (i))) /* OE_STATE and SU_STATE */
#define NV4_PVIDEO_NOTIFY(i) (1u << (4 * (i)))      /* OE_STATE */
#define NV4_PVIDEO_BLUR      1u                     /* CONTROL_Y: mix a row with the next */
#define NV4_PVIDEO_SMOOTHING 0x100u                 /* CONTROL_X: mix a texel with the next */

static uint32_t *
nv4_pvideo_register(nv_t *d, uint32_t addr)
{
    return &d->overlay.registers[(addr - NV4_PVIDEO_STEP_SIZE) >> 2];
}

static int
nv4_pvideo_handed_over(nv_t *d, unsigned buffer)
{
    return !((*nv4_pvideo_register(d, NV4_PVIDEO_OE_STATE) ^ *nv4_pvideo_register(d, NV4_PVIDEO_SU_STATE)) & NV4_PVIDEO_IN_USE(buffer));
}

int
nv4_pvideo_owns(uint32_t addr)
{
    return addr >= NV4_PVIDEO_STEP_SIZE && addr <= NV4_PVIDEO_CSC_ADJUST;
}

uint32_t
nv4_pvideo_read(nv_t *d, uint32_t addr)
{
    return *nv4_pvideo_register(d, addr);
}

void
nv4_pvideo_write(nv_t *d, uint32_t addr, uint32_t value)
{
    *nv4_pvideo_register(d, addr) = value;
}

static void
nv4_pvideo_reset(nv_t *d)
{
    memset(&d->overlay, 0, sizeof(d->overlay));
    d->overlay.registers[(NV4_PVIDEO_RED_CSC_OFFSET - NV4_PVIDEO_STEP_SIZE) >> 2]   = 0x69;
    d->overlay.registers[(NV4_PVIDEO_GREEN_CSC_OFFSET - NV4_PVIDEO_STEP_SIZE) >> 2] = 0x3e;
    d->overlay.registers[(NV4_PVIDEO_BLUE_CSC_OFFSET - NV4_PVIDEO_STEP_SIZE) >> 2]  = 0x89;
    memset(&d->pvideo, 0, sizeof(d->pvideo));
}

/* The composite of `buffer`: YUYV or UYVY texels at the steps (11 fraction bits) from its start, its rows from OFFSET
   bits 5:4 quarter lines down, mixed along y by CONTROL_Y's blur and along x by CONTROL_X's smoothing (each by the
   step's fraction), by BT.601 moved by what the color offsets differ from their defaults, two levels a unit. */
static void
nv4_pvideo_describe(nv_t *d, unsigned buffer, const hwcursor_t *window)
{
    const uint32_t control = *nv4_pvideo_register(d, NV4_PVIDEO_OVERLAY);
    const uint32_t step    = *nv4_pvideo_register(d, NV4_PVIDEO_STEP_SIZE);
    const uint32_t start   = *nv4_pvideo_register(d, NV4_PVIDEO_BUFF0_START_ADDRESS + 4 * buffer);
    const uint32_t pitch   = *nv4_pvideo_register(d, NV4_PVIDEO_BUFF0_PITCH_LENGTH + 4 * buffer) & 0x7ff0;
    const uint32_t offset  = *nv4_pvideo_register(d, NV4_PVIDEO_BUFF0_OFFSET + 4 * buffer);
    const uint32_t step_x  = (step & 0xffff) << 9;
    const uint32_t step_y  = (step >> 16) << 9;
    const uint32_t phase_y = ((offset >> 4) & 3) << 18;
    const int      red     = 0x69 - (int) *nv4_pvideo_register(d, NV4_PVIDEO_RED_CSC_OFFSET);
    const int      green   = (int) *nv4_pvideo_register(d, NV4_PVIDEO_GREEN_CSC_OFFSET) - 0x3e;
    const int      blue    = 0x89 - (int) *nv4_pvideo_register(d, NV4_PVIDEO_BLUE_CSC_OFFSET);
    const int      rows    = window->cur_ysize > 0
                ? (int) ((phase_y + (uint64_t) (window->cur_ysize - 1) * step_y) >> 20)
                : 0;

    d->pvideo.composite = (gfx3d_overlay_t) {
        .x      = window->x,
        .y      = window->y,
        .width  = window->cur_xsize,
        .height = UINT16_MAX, /* the window's rows end where scanout stops composing them */
        .source = {
                   .buffer = { .offset = start & d->svga.vram_mask, .pitch = pitch },
                   .format = (control & NV4_PVIDEO_OVERLAY_YUYV) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY,
                   },
        .step_x   = { 0, step_x, 1u << 20, (int32_t) (pitch / 2) - 1, 1 },
        .step_y   = { phase_y, step_y, 1u << 20, rows, 1 },
        .filter_x = (*nv4_pvideo_register(d, NV4_PVIDEO_CONTROL_X) & NV4_PVIDEO_SMOOTHING) != 0,
        .filter_y = (*nv4_pvideo_register(d, NV4_PVIDEO_CONTROL_Y) & NV4_PVIDEO_BLUR) != 0,
        .controls = { .enable = 1, .contrast = 0x1000, .cosine = 0x1000 },
        .yuv      = { { { 298, 0, 409 }, { 298, -100, -208 }, { 298, 516, 0 } }, { 128 + 512 * red, 128 + 512 * green, 128 + 512 * blue }, 8 },
    };
    if (control & NV4_PVIDEO_OVERLAY_KEY)
        d->pvideo.composite.key = (gfx3d_color_key_t) {
            .mode = GFX3D_KEY_EQUAL, .mask = 0xffffff, .key = nv_pvideo_key(d, *nv4_pvideo_register(d, NV4_PVIDEO_KEY))
        };
    d->pvideo.limit    = d->svga.vram_mask;
    d->pvideo.drawable = pitch >= 4;
}

/* The buffer scanned out in the frame that ends is done with. */
static void
nv4_pvideo_vblank(nv_t *d)
{
    for (unsigned i = 0; i < 2; i++) {
        if ((d->overlay.scanning & (1u << i)) && nv4_pvideo_handed_over(d, i)) {
            *nv4_pvideo_register(d, NV4_PVIDEO_OE_STATE) ^= NV4_PVIDEO_IN_USE(i) | NV4_PVIDEO_NOTIFY(i);
            d->pramdac_video_intr |= 1;
            nv_pmc_update_irq(d);
        }
    }
    d->overlay.scanning = 0;
}

/* The frame that starts shows the other buffer if it was handed over, else the one on screen again. */
static void
nv4_pvideo_frame(nv_t *d)
{
    uint32_t *const oe     = nv4_pvideo_register(d, NV4_PVIDEO_OE_STATE);
    const uint32_t  size   = *nv4_pvideo_register(d, NV4_PVIDEO_WINDOW_SIZE);
    const uint32_t  at     = *nv4_pvideo_register(d, NV4_PVIDEO_WINDOW_START);
    hwcursor_t     *window = &d->svga.overlay;
    const int       shown  = window->ena;

    if (!(*nv4_pvideo_register(d, NV4_PVIDEO_OVERLAY) & NV4_PVIDEO_OVERLAY_ON)) {
        d->overlay.display = 0;
    } else {
        const unsigned next = !(*oe & NV4_PVIDEO_CURRENT);
        if (nv4_pvideo_handed_over(d, next)) {
            *oe ^= NV4_PVIDEO_CURRENT;
            d->overlay.shown    = next;
            d->overlay.scanning = 1u << next;
            d->overlay.display  = 1;
        }
    }
    window->x         = at & 0x7ff;
    window->y         = (at >> 16) & 0x7ff;
    window->cur_xsize = size & 0x7ff;
    window->cur_ysize = (size >> 16) & 0x7ff;
    window->ena       = d->overlay.display && window->cur_xsize && window->cur_ysize;
    if (shown || window->ena)
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
    nv4_pvideo_describe(d, d->overlay.shown, window);
}

const nv_overlay_t nv4_pvideo = { nv4_pvideo_reset, nv4_pvideo_vblank, nv4_pvideo_frame };
