/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 instance memory (RAMIN) and hash table
 *          (RAMHT).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

uint32_t
nv_ramin_address(const nv_t *d, uint32_t offset)
{
    // Instance blocks run down from the end of VRAM. Bytes within a block stay in order.
    return offset ^ (d->svga.vram_mask & ~15u);
}

uint32_t
nv_ramin_readl(nv_t *d, uint32_t offset)
{
    const uint32_t address = nv_ramin_address(d, offset & (NV4_PRAMIN_SIZE - 4));
    nv_gfx3d_read_instance(d, address);
    return nv_pfb_vram_readl(d, address);
}

uint32_t
nv_ramht_lookup(nv_t *d, uint32_t ramht, unsigned channel, uint32_t handle)
{
    const unsigned bits   = 9 + ((ramht >> 16) & 3);
    const unsigned mask   = (1u << bits) - 1;
    const unsigned base   = (ramht & 0x1f0) << 8;
    const unsigned search = 16u << ((ramht >> 24) & 3);
    unsigned       index  = channel << (bits - 4);
    for (uint32_t chunk = handle; chunk; chunk >>= bits)
        index ^= chunk & mask;
    for (unsigned n = 0; n < search; n++) {
        const unsigned entry   = base + ((index + n) & mask) * 8;
        const uint32_t context = nv_ramin_readl(d, entry + 4);
        if ((context & 0x80000000u) && ((context >> 24) & d->channel_mask) == channel && nv_ramin_readl(d, entry) == handle)
            return context;
    }
    return 0;
}

/* BAR0 writes to PRAMIN; reads go byte by byte through nv_mmio_read_register. */
static void
nv4_ramin_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_pfb_vram_writel(d, nv_ramin_address(d, addr - NV4_PRAMIN_BASE), value);
}

const nv_register_block_t nv_ramin_registers = { NV4_PRAMIN_BASE, NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE - 1, NULL,
                                                 nv4_ramin_write };
