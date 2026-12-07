/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the engines' time. The 2D engine and
 *          the 3D pipeline draw an op when it is given, and their time
 *          line (vid_ati_timeline.c) says when the chip would have
 *          finished it. The command processor waits for that before its
 *          next packet (vid_ati_radeon_cp.c), so the ring's read pointer,
 *          the scratch registers' fences and RBBM_STATUS show the work at
 *          the chip's pace. Without it the engines take no time: a
 *          driver that waits for them never waits, gives work as fast as
 *          the processor runs, and the host draws all of it.
 *
 *          An op lasts the longer of its two limits at SCLK: its
 *          fragments over the pixel pipelines, a fragment a pipeline a
 *          clock, and the bytes of memory it moves at
 *          radeon_mc_bytes_per_clock bytes an MCLK. gfx3d counts both for
 *          a 3D draw or fill (its coverage), the 2D engine its op's bytes
 *          (ati_2d_op_bytes). ATI's guides give no figures for either
 *          engine; these are the parts' published rates, a pixel a clock
 *          a pipeline [2][3] and the memory's peak. Not modelled: the
 *          setup engine's time a triangle, the texture cache (each texel
 *          read counts), HyperZ, and a 2D pixel rate below the memory's.
 *          Until the BIOS sets the PLLs up both clocks are 0 and an op
 *          takes no time.
 *
 *          RBBM_STATUS reads the blocks the work on the line uses busy
 *          until it is done, and GUI_ACTIVE with them [1]: E2 and RB2D
 *          for a 2D op; SE, RE, TAM, TDM, PB and RB3D for a 3D one.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: RBBM_STATUS
 *              (pp. 2-78 to 2-79).
 *
 *          [2] Wikipedia, "Radeon R100 series": the R100's two pixel
 *              pipelines, the RV100's one.
 *
 *          [3] AnandTech, "ATI Radeon VE 32MB" (2001), p. 2: the Radeon
 *              VE's single rendering pipeline.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define GUI_ACTIVE 0x80000000 /* RBBM_STATUS */

/* The engines went idle: a stream held for them goes on. */
static void
engine_done(void *priv)
{
    radeon_cp_wait_check((radeon_t *) priv);
}

void
radeon_engine_init(radeon_t *dev)
{
    gfx3d_renderer_set_coverage(dev->lane.renderer, 1);
    timer_add(&dev->eng.timer, engine_done, dev, 0);
}

void
radeon_engine_reset(radeon_t *dev)
{
    ati_timeline_reset(&dev->eng.line, 0);
    dev->eng.blocks = 0;
    timer_disable(&dev->eng.timer);
}

void
radeon_engine_draw(radeon_t *dev, uint32_t blocks, gfx3d_coverage_t work)
{
    const double sclk  = radeon_engine_clock_hz(dev);
    const double mclk  = radeon_memory_clock_hz(dev);
    const double bytes = radeon_mc_bytes_per_clock(dev) * mclk;
    double       clocks;

    if (!work.fragments && !work.bytes)
        return;
    if (!radeon_engine_busy(dev))
        dev->eng.blocks = 0;
    dev->eng.blocks |= blocks;
    if ((sclk <= 0.0) || (bytes <= 0.0))
        return;
    clocks = MAX((double) work.fragments / (double) dev->chip->pipes, (double) work.bytes * sclk / bytes);
    ati_timeline_add(&dev->eng.line, clocks, sclk);
}

int
radeon_engine_busy(radeon_t *dev)
{
    return ati_timeline_busy(&dev->eng.line);
}

uint32_t
radeon_engine_status(radeon_t *dev)
{
    return radeon_engine_busy(dev) ? (dev->eng.blocks | GUI_ACTIVE) : 0;
}

/* A whole cycle late at most, so the timer finds the line done. */
void
radeon_engine_wake(radeon_t *dev)
{
    const uint64_t due = ati_timeline_due(&dev->eng.line);

    if (due)
        timer_set_delay_u64(&dev->eng.timer, ((due + 255) >> 8) << 32);
}
