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
 *          power-up time, so both channels read powered up. MC_IDLE says
 *          no frame buffer request is pending or in process [1]: it
 *          reads 0 while the engines' work, which reads and writes the
 *          frame buffer, takes its time (vid_ati_radeon_engine.c). Idle,
 *          the register reads 7, as boards do.
 *
 *          Video memory sits on 64-bit channels, each with an equal
 *          share of it: the R100 has two, A and B, the RV100 one, whose
 *          bus MEM_CNTL's RV100_HALF_MODE [3] halves [4]. On the R100
 *          MEM_NUM_CHANNELS [0] reaches both, the bus 128 bits wide;
 *          clear, only one is reached, B with MEM_USE_B_CH_ONLY [1], else
 *          A [4][5]. An address past the memory the reached channels hold
 *          wraps onto it: the memory decodes no more address bits than it
 *          has. The video BIOSes size memory on that: they program a
 *          channel's MEM_ADDR_MAPPING (MEM_CNTL [15:8] for A, [31:24]
 *          for B: ranks, banks, rows and columns [1]) from a table, write
 *          a pattern every 2 MB of what it maps through MM_INDEX, and take
 *          the first mapping whose patterns all read back. The R100's
 *          does it for A alone, then B alone, and writes the sum to
 *          CONFIG_MEMSIZE (RE: Radeon 7200 113-70702-100 @c000:a216 and
 *          the table at c000:0349; T21 POST trace). Not modelled: a
 *          mapping smaller than the memory, which no BIOS tests past, and
 *          which bytes of both channels' layout one channel alone holds.
 *          MEM_CNTL is 0 at reset [1]: the 7200's BIOS ORs its value in
 *          and sizes channel A alone before anything sets
 *          MEM_NUM_CHANNELS. MEM_SDRAM_MODE_REG's MEM_CFG_TYPE [30] says
 *          DDR memory, which moves two words a clock [4]. The Radeon 7000
 *          PCI's BIOS leaves MEM_CNTL at 2D00h and the mode register's
 *          top byte at 50h: a 64-bit DDR bus (T1 trace).
 *
 *          The engines (the DMA channels, the command processor) address
 *          a 32-bit space. MC_FB_LOCATION places video memory in it and
 *          MC_AGP_LOCATION the AGP aperture, each a window of whole 64 KB
 *          units [1]. Every other address goes out on the bus, through
 *          the PCI GART (vid_ati_radeon_gart.c). Video memory repeats
 *          through a window larger than the memory reached. On an AGP
 *          board the AGP window reaches the bus at AGP_BASE plus the
 *          offset into the window, an address in the chipset's aperture,
 *          which its GART maps [3]. A PCI board has no AGP bus, so there
 *          the window reaches nothing: reads return 0 and writes are lost
 *          (modeled).
 *
 *          The chip masters the bus only while COMMAND's BUS_MASTER_EN is
 *          set [6] and BUS_CNTL's BUS_MASTER_DIS clear [7]; with
 *          BUS_MASTER_EN clear a device makes no access as a master [8].
 *          BUS_MASTER_DIS resets set. Closed, the chip makes no bus
 *          cycle, its PCI GART's page table reads included; video memory
 *          is not on the bus and stays reached. The command processor
 *          holds before a packet it would fetch from the bus and goes on
 *          when both open (vid_ati_radeon_cp.c). What cannot wait in the
 *          model, the engines and DMA channels, which run their work at
 *          once, and the CP's pointer and scratch copies, reads 0 from
 *          the bus and loses its writes there (modeled). The machine
 *          BIOS sets BUS_MASTER_EN at POST and the video BIOS clears
 *          BUS_MASTER_DIS; ATI's Windows 98 and XP drivers and XP's own
 *          keep both so, and Linux closes the gate only around a GPU
 *          reset [9] (traces).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: MEM_CNTL
 *              (p. 2-66), MC_FB_LOCATION, MC_AGP_LOCATION and AGP_BASE
 *              (p. 2-69), MC_STATUS (p. 2-76), CP_RB_CNTL's BUF_SWAP
 *              (p. 2-126).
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
 *          [5] xf86-video-ati radeon_reg.h (MIT): MEM_CNTL's
 *              RADEON_MEM_NUM_CHANNELS_MASK and RADEON_MEM_USE_B_CH_ONLY.
 *
 *          [6] M6 RRG: COMMAND, p. 2-2.
 *
 *          [7] M6 RRG: BUS_CNTL, p. 2-10.
 *
 *          [8] PCI Local Bus Specification 2.2, 6.2.2: the Command
 *              register's Bus Master bit.
 *
 *          [9] Linux drivers/gpu/drm/radeon/r100.c (GPL-2.0):
 *              r100_bm_disable and r100_enable_bm.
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
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define MEM_PWRUP_COMPL_A 0x00000001
#define MEM_PWRUP_COMPL_B 0x00000002
#define MC_IDLE           0x00000004
#define MEM_NUM_CHANNELS  0x00000001 /* MEM_CNTL */
#define RV100_HALF_MODE   0x00000008
#define MEM_CFG_TYPE_DDR  0x40000000 /* MEM_SDRAM_MODE_REG */

/* A window's start and top, each the 16 high bits of an address; bits
   5:0 of the start read 0 and of the top 1, a 4 MB alignment [1]. */
#define WINDOW_RW    0xffc0ffc0
#define WINDOW_RESET 0x003f0000

/* The channels MEM_CNTL reaches: all of the chip's with
   MEM_NUM_CHANNELS, else one. */
static unsigned
channels_reached(const radeon_t *dev)
{
    return (ati_regs_stored(&dev->regs, RADEON_MEM_CNTL) & MEM_NUM_CHANNELS) ? dev->chip->channels : 1;
}

/* Every client of video memory (the host's apertures, VGA, the engines,
   the display) reaches what the reached channels hold, repeated. 1 when
   that changed. */
static int
decode(radeon_t *dev)
{
    const uint32_t mask = (dev->vram_size / dev->chip->channels) * channels_reached(dev) - 1;

    if (mask == dev->vram_mask)
        return 0;
    dev->vram_mask      = mask;
    dev->svga.vram_mask = mask;
    return 1;
}

static int
mem_cntl_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    ati_regs_store(regs, off, val, mask);
    if (decode(dev))
        svga_recalctimings(&dev->svga);
    return 1;
}

void
radeon_mc_reset(radeon_t *dev)
{
    decode(dev);
}

static int
mc_status_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = ati_regs_stored(regs, off);
    if (radeon_engine_busy(dev))
        *val &= ~MC_IDLE;
    return 1;
}

static const ati_regs_block_t mc_blocks[] = {
    { RADEON_MEM_CNTL,  RADEON_MEM_CNTL,  NULL,           mem_cntl_write },
    { RADEON_MC_STATUS, RADEON_MC_STATUS, mc_status_read, NULL           },
};

/* MC_STATUS is read only; AGP_BASE's [21:0] are hardwired 0 [1]. */
static const ati_regs_def_t mc_defs[] = {
    { RADEON_MEM_CNTL,        0,                                               0xffffffff },
    { RADEON_MC_FB_LOCATION,  WINDOW_RESET,                                    WINDOW_RW  },
    { RADEON_MC_AGP_LOCATION, WINDOW_RESET,                                    WINDOW_RW  },
    { RADEON_AGP_BASE,        0,                                               0xffc00000 },
    { RADEON_MC_STATUS,       MEM_PWRUP_COMPL_A | MEM_PWRUP_COMPL_B | MC_IDLE, 0          },
};

const ati_regs_table_t radeon_mc_regs = {
    mc_blocks, sizeof(mc_blocks) / sizeof(mc_blocks[0]), mc_defs, sizeof(mc_defs) / sizeof(mc_defs[0])
};

/* Where an address goes, and how many of the bytes from it go there. */
typedef enum mc_target_t {
    MC_VRAM,   /* video memory, at *to */
    MC_SYSTEM, /* the PCI bus, at *to */
    MC_AGP,    /* the AGP bus, at *to */
    MC_NONE,   /* nothing */
    MC_HELD    /* the bus, which the chip may not master now */
} mc_target_t;

/* Whether the chip may master the bus: BUS_MASTER_EN set [6] and
   BUS_MASTER_DIS clear [7]. */
static int
bus_master_on(const radeon_t *dev)
{
    return (dev->pci.regs[PCI_REG_COMMAND_L] & PCI_COMMAND_L_BM)
        && !(ati_regs_stored(&dev->regs, RADEON_BUS_CNTL) & RADEON_BUS_MASTER_DIS);
}

/* The bytes of the window at loc from addr on, at most 4 GB - 1 (a
   window over all of the space, as the video BIOS leaves MC_FB_LOCATION
   at FFFF0000h, has 4 GB from address 0); 0: addr is outside it. */
static uint32_t
window_left(uint32_t loc, uint32_t addr)
{
    const uint32_t start = loc << 16;
    const uint32_t top   = loc | 0xffff;

    if ((start > top) || (addr < start) || (addr > top))
        return 0;
    return MAX(top - addr + 1, top - addr);
}

double
radeon_mc_bytes_per_clock(const radeon_t *dev)
{
    double bytes = 8.0 * channels_reached(dev);

    if (dev->chip->half_mode && (ati_regs_stored(&dev->regs, RADEON_MEM_CNTL) & RV100_HALF_MODE))
        bytes /= 2.0;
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

/* Video memory, the AGP window, else the PCI GART a page at a time, as
   it maps each page on its own. Every request for the bus waits while
   the chip may not master it, before the GART reads its page table. */
static mc_target_t
mc_route(radeon_t *dev, uint32_t addr, uint32_t len, uint32_t *to, uint32_t *run)
{
    const uint32_t agp  = ati_regs_stored(&dev->regs, RADEON_MC_AGP_LOCATION);
    uint32_t       left = window_left(ati_regs_stored(&dev->regs, RADEON_MC_FB_LOCATION), addr);
    int            in_agp;

    if (left) {
        radeon_mc_vram(dev, addr, to);
        *run = MIN(len, MIN(left, dev->vram_mask + 1 - *to));
        return MC_VRAM;
    }
    left   = window_left(agp, addr);
    in_agp = left != 0;
    *run   = MIN(len, in_agp ? left : (0x1000 - (addr & 0xfff)));
    if (in_agp && !dev->agp)
        return MC_NONE;
    if (!bus_master_on(dev))
        return MC_HELD;
    if (in_agp) {
        *to = ati_regs_stored(&dev->regs, RADEON_AGP_BASE) + (addr - (agp << 16));
        return MC_AGP;
    }
    switch (radeon_gart_translate(dev, addr, to)) {
        case RADEON_GART_TRANSLATE:
            return MC_SYSTEM;
        case RADEON_GART_PASS:
            *to = addr;
            return MC_SYSTEM;
        default:
            return MC_NONE;
    }
}

int
radeon_mc_held(radeon_t *dev, uint32_t addr, uint32_t len)
{
    uint32_t to;
    uint32_t run;

    if (bus_master_on(dev))
        return 0;
    for (; len; addr += run, len -= run)
        if (mc_route(dev, addr, len, &to, &run) == MC_HELD)
            return 1;
    return 0;
}

/* A bus-master cycle on the PCI bus that nothing answers ends in a
   master abort (M6 RRG: STATUS, p. 2-3); the AGP window's requests are
   the chipset's to answer. */
static void
mc_bus_cycle(radeon_t *dev, uint32_t to, uint32_t run)
{
    if (mem_bus_unbacked(to, run))
        ati_pci_master_abort(&dev->pci);
}

void
radeon_mc_read(radeon_t *dev, uint32_t addr, uint8_t *buf, uint32_t len)
{
    while (len) {
        uint32_t to;
        uint32_t run;

        switch (mc_route(dev, addr, len, &to, &run)) {
            case MC_VRAM:
                radeon_2d_read_access(dev, to, run);
                memcpy(buf, &dev->svga.vram[to], run);
                break;
            case MC_SYSTEM:
                mc_bus_cycle(dev, to, run);
                dma_bm_read(to, buf, run, 4);
                break;
            case MC_AGP:
                dma_bm_read(to, buf, run, 4);
                break;
            default: /* nothing there, or the bus held */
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
                mc_bus_cycle(dev, to, run);
                dma_bm_write(to, buf, run, 4);
                break;
            case MC_AGP:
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

/* The same four swaps as moves of a dword's bytes: byte a of the
   swapped dword is byte a xor this of the dword, 0 none, 1 within each
   half, 3 end for end, 2 the halves (gfx3d's byte_xor). */
uint32_t
radeon_mc_swap_xor(unsigned mode)
{
    static const uint8_t xors[4] = { 0, 1, 3, 2 };

    return xors[mode & 3];
}
