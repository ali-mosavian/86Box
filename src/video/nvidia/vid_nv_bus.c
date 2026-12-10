/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 host bus: the time PCI or AGP takes for the
 *          CPU's accesses to the card, and for the card's own transfers
 *          to and from system memory as a bus master.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include <86box/pci.h>
#include <86box/video.h>
#include "cpu.h"
#include "vid_nv.h"

/* Host access timings in bus clocks: PCI boards count PCI clocks, AGP boards (an AGP capability) AGP clocks, as 86Box's
   other AGP cards. */
static const video_timings_t nv_timings_pci = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
static const video_timings_t nv_timings_agp = { .type = VIDEO_AGP, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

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
            : (size == 2)     ? m->mon_video_timing_write_w
                              : m->mon_video_timing_write_b;
    else
        cycles -= (size == 4) ? m->mon_video_timing_read_l
            : (size == 2)     ? m->mon_video_timing_read_w
                              : m->mon_video_timing_read_b;
}

/* A bus transaction takes 3 bus clocks before its data, 4 for one data phase as 86Box counts an access that does not
   burst (pci_nonburst_time), and a clock for each data phase. */
#define NV_BUS_SETUP_CLOCKS 3

/* The bytes a PCI transaction moves: NVIDIA's drivers set the pusher's fetch size (DMA_FETCH) to 32 bytes on Windows
   98, one P6 cache line; PGRAPH's request size is not documented. */
#define NV_BUS_PCI_REQUEST 32

/* The AGP rate the driver enabled in AGP_COMMAND: 1, 2 or 4 times 4 bytes an AGP clock; 0 when the board is PCI or AGP
   is off, and its transfers are PCI transactions. */
static unsigned
nv_bus_agp_rate(const nv_t *d)
{
    if (!d->chip->pci_agp_version || !(d->pci[NV10_PCI_AGP_COMMAND + 1] & 1))
        return 0;
    const uint8_t rate = d->pci[NV10_PCI_AGP_COMMAND] & 7;
    return (rate & 4) ? 4 : (rate & 2) ? 2
                                       : 1;
}

/* The bus clocks of a transfer of `bytes` through DMA target `target`: `latency` from its request to its first data,
   and `busy` while it holds the bus. AGP pipelines requests: the data wait for theirs, then follow at the rate, while
   the bus carries other data. A PCI target, or an AGP one with AGP off, holds the bus for a PCI transaction of each
   NV_BUS_PCI_REQUEST bytes. */
static void
nv_bus_master_clocks(const nv_t *d, unsigned target, uint32_t bytes, uint64_t *latency, uint64_t *busy)
{
    const unsigned rate = target == NV_DMA_TARGET_AGP ? nv_bus_agp_rate(d) : 0;
    if (rate) {
        *latency = NV_BUS_SETUP_CLOCKS;
        *busy    = ((uint64_t) bytes + 4 * rate - 1) / (4 * rate);
        return;
    }
    const uint64_t requests = ((uint64_t) bytes + NV_BUS_PCI_REQUEST - 1) / NV_BUS_PCI_REQUEST;
    *latency                = 0;
    *busy                   = requests * NV_BUS_SETUP_CLOCKS + ((uint64_t) bytes + 3) / 4;
}

/* The card moves `bytes` between itself and system memory through DMA target `target`, as a bus master, requested
   now: at the bus the board sits on (PCI clock, or AGP clock with AGP_COMMAND's rate), its data after the transfers
   before it. Returns the delay, in timer units, until its last byte has moved; 0 for video memory, which takes no
   bus. */
uint64_t
nv_bus_master(nv_t *d, unsigned target, uint32_t bytes)
{
    if (target < NV_DMA_TARGET_PCI || !bytes)
        return 0;
    uint64_t latency, busy;
    nv_bus_master_clocks(d, target, bytes, &latency, &busy);
    const double   clock = d->chip->pci_agp_version ? agp_timing : pci_timing;
    const uint64_t first = tsc + (uint64_t) ceil((double) latency * clock);
    const uint64_t start = (int64_t) (d->bus_free - first) > 0 ? d->bus_free : first;
    d->bus_free          = start + (uint64_t) ceil((double) busy * clock);
    // A relative timer delay is a signed 32:32 count of CPU clocks.
    const uint64_t ahead = d->bus_free - tsc;
    return ahead < (1ull << 30) ? ahead << 32 : 1ull << 62;
}
