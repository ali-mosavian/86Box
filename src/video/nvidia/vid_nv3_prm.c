/*
 * 86Box NVIDIA RIVA 128 (NV3) real mode blocks: PRM, the real mode access
 * window (PRMA and ports 3D0h-3D3h) and the VGA memory window (PRMFB).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

#define NV3_PRM_BASE      0x4000u
#define NV3_PRMA_BASE     0x7100u
#define NV3_PRMA_LAST     0x7117u
#define NV3_RMA_SIGNATURE 0x2b16d065u

/* The registers of the window, each four bytes: */
enum {
    NV3_RMA_SIG,       /* the signature */
    NV3_RMA_ADDRESS,   /* below 16 MB BAR0, above BAR1 */
    NV3_RMA_DATA,      /* a dword there, fetched at its first byte and stored at its last */
    NV3_RMA_PART,      /* a byte there */
    NV3_RMA_DATA_NEXT, /* as DATA, the address moving on by 4 after the last byte */
    NV3_RMA_PART_NEXT  /* as PART */
};

static uint32_t
nv3_prm_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    return d->nv3.prm[(addr - NV3_PRM_BASE) >> 2];
}

static void
nv3_prm_write(nv_t *d, uint32_t addr, uint32_t value)
{
    d->nv3.prm[(addr - NV3_PRM_BASE) >> 2] = value;
}

const nv_register_block_t nv3_prm_registers = { NV3_PRM_BASE, NV3_PRM_BASE + 0xfff, nv3_prm_read, nv3_prm_write };

static uint32_t
nv3_rma_target_read(nv_t *d, uint32_t address, unsigned size)
{
    uint32_t value = 0;

    if (address < NV4_APERTURE_SIZE)
        return nv_bar0_read(d, address, size);
    for (unsigned i = 0; i < size; i++)
        value |= (uint32_t) nv_bar1_read(d, address - NV4_APERTURE_SIZE + i) << (8 * i);
    return value;
}

static void
nv3_rma_target_write(nv_t *d, uint32_t address, uint32_t value, unsigned size)
{
    if (address < NV4_APERTURE_SIZE) {
        nv_bar0_write(d, address, value, size);
        return;
    }
    for (unsigned i = 0; i < size; i++)
        nv_bar1_write(d, address - NV4_APERTURE_SIZE + i, (uint8_t) (value >> (8 * i)));
}

/* Byte `offset` of the window. */
static uint8_t
nv3_rma_read(nv_t *d, unsigned offset)
{
    const unsigned lane = offset & 3, shift = 8 * lane;

    switch (offset >> 2) {
        case NV3_RMA_SIG:
            return (uint8_t) (NV3_RMA_SIGNATURE >> shift);
        case NV3_RMA_ADDRESS:
            return (uint8_t) (d->rma_address >> shift);
        case NV3_RMA_DATA:
        case NV3_RMA_DATA_NEXT:
            {
                if (!lane)
                    d->rma_data = nv3_rma_target_read(d, d->rma_address, 4);
                const uint8_t value = (uint8_t) (d->rma_data >> shift);
                if (lane == 3 && (offset >> 2) == NV3_RMA_DATA_NEXT)
                    d->rma_address += 4;
                return value;
            }
        case NV3_RMA_PART:
        case NV3_RMA_PART_NEXT:
            return (uint8_t) nv3_rma_target_read(d, d->rma_address + lane, 1);
        default:
            return 0;
    }
}

static void
nv3_rma_write(nv_t *d, unsigned offset, uint8_t value)
{
    const unsigned lane = offset & 3, shift = 8 * lane;

    switch (offset >> 2) {
        case NV3_RMA_ADDRESS:
            d->rma_address = (d->rma_address & ~(0xffu << shift)) | ((uint32_t) value << shift);
            break;
        case NV3_RMA_DATA:
        case NV3_RMA_DATA_NEXT:
            d->rma_data = (d->rma_data & ~(0xffu << shift)) | ((uint32_t) value << shift);
            if (lane == 3) {
                nv3_rma_target_write(d, d->rma_address, d->rma_data, 4);
                if ((offset >> 2) == NV3_RMA_DATA_NEXT)
                    d->rma_address += 4;
            }
            break;
        case NV3_RMA_PART:
        case NV3_RMA_PART_NEXT:
            nv3_rma_target_write(d, d->rma_address + lane, value, 1);
            break;
        default:
            break;
    }
}

static uint32_t
nv3_prma_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    return nv3_rma_read(d, addr - NV3_PRMA_BASE);
}

static void
nv3_prma_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv3_rma_write(d, addr - NV3_PRMA_BASE, (uint8_t) value);
}

const nv_register_block_t nv3_prma_registers = { NV3_PRMA_BASE, NV3_PRMA_LAST, nv3_prma_read, nv3_prma_write, NULL, 1 };

/* Ports 3D0h-3D3h show four bytes of the window at CR38 bits 3-1; writes reach it with CR38 bit 0 set. */
uint8_t
nv3_rma_in(nv_t *d, uint16_t port)
{
    const uint8_t value = nv3_rma_read(d, (d->svga.crtc[0x38] & 0x0e) * 2 + (port & 3));

    nv_pmc_update_irq(d);
    return value;
}

void
nv3_rma_out(nv_t *d, uint16_t port, uint8_t value)
{
    if (!(d->svga.crtc[0x38] & 1))
        return;
    nv3_rma_write(d, (d->svga.crtc[0x38] & 0x0e) * 2 + (port & 3), value);
    nv_pmc_update_irq(d);
}

/* The VGA memory window, A0000h-BFFFFh of the VGA's address space. */
static uint32_t
nv3_prmfb_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    nv_gfx3d_finish(d);
    return svga_read(addr, &d->svga);
}

static void
nv3_prmfb_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_gfx3d_finish(d);
    svga_write(addr, (uint8_t) value, &d->svga);
}

const nv_register_block_t nv3_prmfb_registers = { 0xa0000, 0xbffff, nv3_prmfb_read, nv3_prmfb_write, NULL, 1 };
