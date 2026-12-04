/*
 * 86Box NVIDIA NV3 to NV15 host bus: the time PCI or AGP takes for the CPU's accesses to the card.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include <86box/video.h>
#include "cpu.h"
#include "vid_nv.h"

/* Host access timings in bus clocks: PCI boards count PCI clocks, AGP boards (an AGP capability) AGP clocks, as 86Box's
   other AGP cards. */
static const video_timings_t nv_timings_pci = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2,
                                                .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
static const video_timings_t nv_timings_agp = { .type = VIDEO_AGP, .write_b = 2, .write_w = 2,
                                                .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

/* Gives 86Box the board's host access timings, which it works out in CPU clocks for the bus the board sits on. */
void
nv_bus_init(const nv_t *d)
{
    video_inform(VIDEO_FLAG_TYPE_SPECIAL, d->chip->pci_agp_version ? &nv_timings_agp : &nv_timings_pci);
}

/* A host access holds the CPU for one bus access of its size, at the timings 86Box works out from the board's (as svga
   charges 86Box's other cards). Only the mappings' handlers wait: replays call the handlers below them. */
void
nv_bus_wait(const nv_t *d, int write, unsigned size)
{
    const monitor_t *m = d->svga.monitor;

    if (write)
        cycles -= (size == 4) ? m->mon_video_timing_write_l
                              : (size == 2) ? m->mon_video_timing_write_w : m->mon_video_timing_write_b;
    else
        cycles -= (size == 4) ? m->mon_video_timing_read_l
                              : (size == 2) ? m->mon_video_timing_read_w : m->mon_video_timing_read_b;
}
