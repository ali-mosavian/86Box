/*
 * 86Box NVIDIA NV4 to NV15 BAR0 register dispatch.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static uint32_t
nv4_mmio_read_value(nv_t *d, uint32_t addr)
{
    uint32_t value;
    if (d->board->chipset >= 0x10 && nv10_cursor_read(d, addr, &value))
        return value;
    if (d->board->chipset >= 0x10 && addr >= 0x8000 && addr < 0x9000)
        return nv10_pvideo_read(&d->pvideo, addr);
    if (addr >= 0x1000 && addr < 0x2000)
        return nv_pbus_read(d, addr);
    if (addr >= 0x400000 && addr < 0x401010)
        return nv_pgraph_read(d, addr - 0x400000);
    if (addr >= 0x2000 && addr < 0x4000)
        return nv_pfifo_read(d, addr);
    if (addr >= 0x800000 && addr < 0x800000 + ((d->fifo.channel_mask + 1) << 16))
        return nv_pfifo_user_read(d, addr);
    if (addr < 0x1000)
        return nv_pmc_read(d, addr);
    if (addr >= 0x9000 && addr < 0xa000)
        return nv_ptimer_read(d, addr);
    if (addr >= 0x100000 && addr < 0x101000)
        return nv_pfb_read(d, addr);
    if (addr == 0x101000)
        return d->strap;
    if (addr >= 0x600000 && addr < 0x601000)
        return nv_pcrtc_read(d, addr);
    if (addr >= 0x680000 && addr < 0x681000)
        return nv_pramdac_read(d, addr);
    return 0;
}

void
nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (d->board->chipset >= 0x10 && nv10_cursor_write(d, addr, value))
        return;
    if (d->board->chipset >= 0x10 && addr >= 0x8000 && addr < 0x9000)
        nv10_pvideo_write(d, addr, value);
    else if (addr >= 0x1000 && addr < 0x2000)
        nv_pbus_write(d, addr, value);
    else if (addr >= NV4_PRAMIN_BASE && addr < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE)
        nv_pfb_vram_writel(d, nv_ramin_address(d, addr - NV4_PRAMIN_BASE), value);
    else if (addr >= 0x400000 && addr < 0x401010)
        nv_pgraph_write(d, addr - 0x400000, value);
    else if (addr >= 0x2000 && addr < 0x4000)
        nv_pfifo_write(d, addr, value);
    else if (addr >= 0x800000 && addr < 0x800000 + ((d->fifo.channel_mask + 1) << 16))
        nv_pfifo_user_write(d, addr, value);
    else if (addr < 0x1000)
        nv_pmc_write(d, addr, value);
    else if (addr >= 0x9000 && addr < 0xa000)
        nv_ptimer_write(d, addr, value);
    else if (addr >= 0x100000 && addr < 0x101000)
        nv_pfb_write(d, addr, value);
    else if (addr == 0x101000)
        d->strap = value;
    else if (addr >= 0x600000 && addr < 0x601000)
        nv_pcrtc_write(d, addr, value);
    else if (addr >= 0x680000 && addr < 0x681000)
        nv_pramdac_write(d, addr, value);
}

uint32_t
nv_mmio_read(nv_t *d, uint32_t addr, unsigned size)
{
    const uint32_t aligned = addr & ~3u;
    const uint32_t value = nv4_mmio_read_value(d, aligned);
    if (d->board->chipset >= 0x10 && aligned == 0x400000 + NV10_PGRAPH_PIPE_DATA &&
        (addr & 3) + size == 4)
        d->graph.pipe_address += 4;
    if (d->trace && !(addr & 3) && d->trace_reads < 256) {
        pclog("NV4 REG READ %08x %08x\n", addr, value);
        d->trace_reads++;
    }
    return value;
}

uint8_t
nv_mmio_read_register(nv_t *d, uint32_t addr)
{
    if (addr >= 0x300000 && addr < 0x300000 + d->board->rom_size)
        return d->rom.rom[addr - 0x300000];
    if (addr >= NV4_PRAMIN_BASE && addr < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE)
        return d->svga.vram[nv_ramin_address(d, addr - NV4_PRAMIN_BASE)];
    const uint16_t port = nv_vga_alias(addr);
    if (port)
        return nv_vga_in(port, d);
    return nv_mmio_read(d, addr, 1) >> ((addr & 3) * 8);
}
