/*
 * 86Box NVIDIA NV4 to NV15 BAR0 register dispatch.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static uint32_t
nv4_pextdev_read(nv_t *d, uint32_t addr, int completes)
{
    return addr == 0x101000 ? d->strap : 0;
}

static void
nv4_pextdev_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (addr == 0x101000)
        d->strap = value;
}

/* PEXTDEV: only the boot straps. */
const nv_register_block_t nv_pextdev_registers = { 0x101000, 0x101fff, nv4_pextdev_read, nv4_pextdev_write };

/* Maps each 4 KB page of BAR0 to the engine the chip has there. */
void
nv_mmio_init(nv_t *d)
{
    for (const nv_register_block_t *const *block = d->chip->bar0; *block; block++) {
        for (uint32_t page = (*block)->first >> 12; page <= (*block)->last >> 12; page++)
            d->bar0[page] = *block;
    }
}

static const nv_register_block_t *
nv4_mmio_block(const nv_t *d, uint32_t addr)
{
    const nv_register_block_t *block = d->bar0[(addr >> 12) & ((NV4_APERTURE_SIZE >> 12) - 1)];
    return block && addr >= block->first && addr <= block->last ? block : NULL;
}

/* `completes` is set when the access reads the register's last byte. */
static uint32_t
nv4_mmio_read_value(nv_t *d, uint32_t addr, int completes)
{
    uint32_t value;
    if (d->chip->cursor && nv10_cursor_read(d, addr, &value))
        return value;
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    return block && block->read ? block->read(d, addr, completes) : 0;
}

void
nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (d->chip->cursor && nv10_cursor_write(d, addr, value))
        return;
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    if (block && block->write)
        block->write(d, addr, value);
}

uint32_t
nv_mmio_read(nv_t *d, uint32_t addr, unsigned size)
{
    const uint32_t aligned = addr & ~3u;
    const uint32_t value = nv4_mmio_read_value(d, aligned, (addr & 3) + size == 4);
    if (d->trace && !(addr & 3) && d->trace_reads < 256) {
        pclog("NV4 REG READ %08x %08x\n", addr, value);
        d->trace_reads++;
    }
    return value;
}

uint8_t
nv_mmio_read_register(nv_t *d, uint32_t addr)
{
    if (addr >= 0x300000 && addr < 0x300000 + d->chip->rom_size)
        return d->rom.rom[addr - 0x300000];
    if (addr >= NV4_PRAMIN_BASE && addr < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE)
        return d->svga.vram[nv_ramin_address(d, addr - NV4_PRAMIN_BASE)];
    const uint16_t port = nv_vga_alias(addr);
    if (port)
        return nv_vga_in(port, d);
    return nv_mmio_read(d, addr, 1) >> ((addr & 3) * 8);
}
