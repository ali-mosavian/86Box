/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the memory controller, as far as
 *          traces have shown it, and the chip's memory address space as
 *          its engines reach it.
 *
 *          MC_STATUS: the video BIOS's memory init script waits for
 *          MEM_PWRUP_COMPL_A and _B after each SDRAM reset (RE: Radeon
 *          7000 PCI 113-85534-101, script opcode 0Fh @c000:6a26), and
 *          xf86-video-ati waits for MC_IDLE. Emulated memory needs no
 *          power-up time and nothing yet queues frame buffer requests, so
 *          the controller is always powered up and idle: 7, the value
 *          boards read when idle.
 *
 *          The memory bus is 64 bits wide on the RV100 unless MEM_CNTL's
 *          RV100_HALF_MODE [3] halves it, and on the R100 64 bits unless
 *          MEM_NUM_CHANNELS [0] doubles it; MEM_SDRAM_MODE_REG's
 *          MEM_CFG_TYPE [30] says DDR memory, which moves two words a
 *          clock [4]. The Radeon 7000 PCI's BIOS leaves MEM_CNTL at
 *          2D00h and the mode register's top byte at 50h: a 64-bit DDR
 *          bus (T1 trace).
 *
 *          The engines (the DMA channels, the command processor) address
 *          a 32-bit space. MC_FB_LOCATION places video memory in it and
 *          MC_AGP_LOCATION the AGP aperture, each a window of whole 64 KB
 *          units [1]. Every other address goes out on the bus, through
 *          the PCI GART (vid_ati_radeon_gart.c). Video memory repeats
 *          through a window larger than the memory fitted. On an AGP
 *          board the AGP window reaches the bus at AGP_BASE plus the
 *          offset into the window, an address in the chipset's aperture,
 *          which its GART maps [3]. A PCI board has no AGP bus, so there
 *          the window reaches nothing: reads return 0 and writes are lost
 *          (modeled).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: MC_FB_LOCATION
 *              and MC_AGP_LOCATION (p. 2-74), MC_STATUS (p. 2-76),
 *              CP_RB_CNTL's BUF_SWAP (p. 2-126).
 *
 *          [2] Register dumps of Radeon 7000 boards (linux-hardware.org
 *              probes): MC_STATUS 7 when idle.
 *
 *          [3] Linux drivers/gpu/drm/radeon (GPL-2.0): r100.c
 *              r100_mc_init and r100_mc_program, which write the GTT's
 *              place to MC_AGP_LOCATION and the aperture's bus address to
 *              AGP_BASE.
 *
 *          [4] Linux drivers/gpu/drm/radeon/r100.c (GPL-2.0),
 *              r100_vram_get_type: the bus width and DDR bits.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/dma.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define MEM_PWRUP_COMPL_A 0x00000001
#define MEM_PWRUP_COMPL_B 0x00000002
#define MC_IDLE           0x00000004
#define RV100_HALF_MODE   0x00000008 /* MEM_CNTL */
#define MEM_NUM_CHANNELS  0x00000001
#define MEM_CFG_TYPE_DDR  0x40000000 /* MEM_SDRAM_MODE_REG */

/* A window's start and top, each the 16 high bits of an address; bits
   5:0 of the start read 0 and of the top 1, a 4 MB alignment [1]. */
#define WINDOW_RW    0xffc0ffc0
#define WINDOW_RESET 0x003f0000

/* MC_STATUS is read only [1]. */
static const ati_regs_def_t mc_defs[] = {
    { RADEON_MC_FB_LOCATION,  WINDOW_RESET,                                    WINDOW_RW  },
    { RADEON_MC_AGP_LOCATION, WINDOW_RESET,                                    WINDOW_RW  },
    { RADEON_AGP_BASE,        0,                                               0xffffffff },
    { RADEON_MC_STATUS,       MEM_PWRUP_COMPL_A | MEM_PWRUP_COMPL_B | MC_IDLE, 0          },
};

const ati_regs_table_t radeon_mc_regs = { NULL, 0, mc_defs, sizeof(mc_defs) / sizeof(mc_defs[0]) };

/* Where an address goes, and how many of the bytes from it go there. */
typedef enum mc_target_t {
    MC_VRAM,   /* video memory, at *to */
    MC_SYSTEM, /* the bus, at *to */
    MC_NONE    /* nothing */
} mc_target_t;

/* The bytes of the window at loc from addr on; 0: addr is outside it. */
static uint32_t
window_left(uint32_t loc, uint32_t addr)
{
    const uint32_t start = loc << 16;
    const uint32_t top   = loc | 0xffff;

    if ((start > top) || (addr < start) || (addr > top))
        return 0;
    return top - addr + 1;
}

double
radeon_mc_bytes_per_clock(const radeon_t *dev)
{
    const uint32_t cntl = ati_regs_stored(&dev->regs, RADEON_MEM_CNTL);
    double         bytes;

    if (dev->chip->half_mode)
        bytes = (cntl & RV100_HALF_MODE) ? 4.0 : 8.0;
    else
        bytes = (cntl & MEM_NUM_CHANNELS) ? 16.0 : 8.0;
    return (ati_regs_stored(&dev->regs, RADEON_MEM_SDRAM_MODE_REG) & MEM_CFG_TYPE_DDR) ? 2.0 * bytes : bytes;
}

int
radeon_mc_vram(const radeon_t *dev, uint32_t addr, uint32_t *off)
{
    const uint32_t loc = ati_regs_stored(&dev->regs, RADEON_MC_FB_LOCATION);

    if (!window_left(loc, addr))
        return 0;
    *off = (addr - (loc << 16)) & dev->vram_mask;
    return 1;
}

static mc_target_t
mc_route(radeon_t *dev, uint32_t addr, uint32_t len, uint32_t *to, uint32_t *run)
{
    const uint32_t agp  = ati_regs_stored(&dev->regs, RADEON_MC_AGP_LOCATION);
    uint32_t       left = window_left(ati_regs_stored(&dev->regs, RADEON_MC_FB_LOCATION), addr);

    if (left) {
        radeon_mc_vram(dev, addr, to);
        left = MIN(left, dev->vram_mask + 1 - *to);
    } else if ((left = window_left(agp, addr)) != 0) {
        *run = MIN(len, left);
        if (!dev->agp)
            return MC_NONE;
        *to = ati_regs_stored(&dev->regs, RADEON_AGP_BASE) + (addr - (agp << 16));
        return MC_SYSTEM;
    } else {
        /* A page at a time: the GART maps each on its own. */
        left = 0x1000 - (addr & 0xfff);
        switch (radeon_gart_translate(dev, addr, to)) {
            case RADEON_GART_TRANSLATE:
                break;
            case RADEON_GART_PASS:
                *to = addr;
                break;
            default:
                *run = MIN(len, left);
                return MC_NONE;
        }
        *run = MIN(len, left);
        return MC_SYSTEM;
    }
    *run = MIN(len, left);
    return MC_VRAM;
}

void
radeon_mc_read(radeon_t *dev, uint32_t addr, uint8_t *buf, uint32_t len)
{
    while (len) {
        uint32_t to;
        uint32_t run;

        switch (mc_route(dev, addr, len, &to, &run)) {
            case MC_VRAM:
                radeon_2d_access(dev, to, run);
                memcpy(buf, &dev->svga.vram[to], run);
                break;
            case MC_SYSTEM:
                dma_bm_read(to, buf, run, 4);
                break;
            default:
                memset(buf, 0, run);
                break;
        }
        addr += run;
        buf += run;
        len -= run;
    }
}

void
radeon_mc_write(radeon_t *dev, uint32_t addr, const uint8_t *buf, uint32_t len)
{
    while (len) {
        uint32_t to;
        uint32_t run;

        switch (mc_route(dev, addr, len, &to, &run)) {
            case MC_VRAM:
                radeon_2d_access(dev, to, run);
                memcpy(&dev->svga.vram[to], buf, run);
                ati_mark_changed(&dev->svga, dev->vram_mask, to, run);
                radeon_2d_written(dev, to, run);
                break;
            case MC_SYSTEM:
                dma_bm_write(to, buf, run, 4);
                break;
            default:
                break;
        }
        addr += run;
        buf += run;
        len -= run;
    }
}

/* The swap fields of the engines' fetches and write-backs (CP_RB_CNTL's
   BUF_SWAP, the DMA commands' and SCRATCH_UMSK's) all encode the same
   four swaps [1]. */
uint32_t
radeon_mc_swap(uint32_t v, unsigned mode)
{
    switch (mode & 3) {
        case 1:
            return ((v & 0x00ff00ff) << 8) | ((v >> 8) & 0x00ff00ff);
        case 2:
            return (v << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24);
        case 3:
            return (v << 16) | (v >> 16);
        default:
            return v;
    }
}
