/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 BAR0 register dispatch.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

static uint32_t
nv4_pextdev_read(nv_t *d, uint32_t addr, int completes)
{
    return addr == NV3_PEXTDEV_BOOT_0 ? d->strap : 0;
}

/* envytools pstraps.rst: a write with bit 31 set overrides the straps with the written bits 30:0; one with bit 31
   clear returns to the straps sampled at reset. The straps' crystal clocks the PLLs, and so PTIMER and the display. */
static void
nv4_pextdev_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (addr != NV3_PEXTDEV_BOOT_0 || !d->chip->strap_override)
        return;
    nv_ptimer_update(d);
    d->strap = (value & NV4_PEXTDEV_STRAP_OVERRIDE) ? value : d->chip->strap;
    nv_ptimer_schedule(d);
    nv_vga_recalctimings(d);
}

/* PEXTDEV: only the boot straps. */
const nv_register_block_t nv_pextdev_registers = { 0x101000, 0x101fff, nv4_pextdev_read, nv4_pextdev_write };

static const nv_register_block_t *nv4_mmio_block(const nv_t *d, uint32_t addr);

/* Registers NVIDIA's drivers write and read back whose effect the model leaves out, under the fields the sources
   give: the chip references' register tables (RW), envytools rnndb pbus.xml (ROM_TIMINGS) and nouveau nvreg.h
   (TESTPOINT_DATA). TEST_CONTROL, FP_TG_CONTROL and FP_DEBUG_0 have handlers of their own; PFB's words are its
   own register file (vid_nv_pfb.c). */
const nv_kept_t nv4_kept[] = {
    { 0x001200, 0x001200, 0x0000003f }, // PBUS ROM_TIMINGS, bits 3:0 and 5:4
    { 0x680610, 0x680610, 0xbfffffff }, // PRAMDAC TESTPOINT_DATA: 31 not blank, 29:0 test levels
    { 0x680700, 0x68073c, UINT32_MAX }, // PRAMDAC TV_SETUP to TV_HSYNC_DELAY2 (29.57 initDac sets 680714h 31:30)
    { 0 }
};

const nv_kept_t nv10_kept[] = {
    { 0x001200, 0x001200, 0x000000ff }, // PBUS ROM_TIMINGS, bits 5:0 and 7:6
    { 0x008088, 0x00808c, UINT32_MAX }, // PVIDEO overlay FIFO words (29.57 nvHalDacUpdateArbSettings_NV10)
    { 0x600830, 0x600834, UINT32_MAX }, // PCRTC vertical display - 3 and - 1
    { 0x680510, 0x680510, UINT32_MAX }, // PRAMDAC PLL_SETUP_CONTROL
    { 0x680610, 0x680610, 0xbfffffff }, // PRAMDAC TESTPOINT_DATA
    { 0x680700, 0x68073c, UINT32_MAX }, // PRAMDAC TV block
    { 0x68083c, 0x680844, UINT32_MAX }, // FP_DITHER, FP_CHKSUM, FP_TST_CTRL (Haiku nv_macros.h)
    { 0x68084c, 0x68084c, UINT32_MAX }, // FP_MARGIN_COLOR
    { 0x680884, 0x68088c, UINT32_MAX }, // FP_DEBUG_1 to FP_DEBUG_3
    { 0 }
};

/* The kept word at `addr` and its mask; NULL when the chip keeps none there. */
static const uint32_t *
nv_kept_word(const nv_t *d, uint32_t addr, uint32_t *mask)
{
    unsigned index = 0;
    for (const nv_kept_t *run = d->chip->kept; run && run->last; run++) {
        if (addr >= run->first && addr <= run->last && !(addr & 3)) {
            index += (addr - run->first) >> 2;
            *mask = run->mask;
            return index < NV_KEPT_WORDS ? &d->kept[index] : NULL;
        }
        index += ((run->last - run->first) >> 2) + 1;
    }
    return NULL;
}

uint32_t
nv_kept_read(const nv_t *d, uint32_t addr)
{
    uint32_t        mask;
    const uint32_t *word = nv_kept_word(d, addr, &mask);
    return word ? *word : 0;
}

void
nv_kept_write(nv_t *d, uint32_t addr, uint32_t value)
{
    uint32_t        mask;
    const uint32_t *word = nv_kept_word(d, addr, &mask);
    if (word)
        d->kept[word - d->kept] = value & mask;
}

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
    if (addr >= NV4_APERTURE_SIZE)
        return NULL;
    const nv_register_block_t *block = d->bar0[(addr >> 12) & ((NV4_APERTURE_SIZE >> 12) - 1)];
    return block && addr >= block->first && addr <= block->last ? block : NULL;
}

/* `completes` is set when the access reads the register's last byte. */
static uint32_t
nv4_mmio_read_value(nv_t *d, uint32_t addr, int completes)
{
    uint32_t value;
    if (nv_has_cursor(d) && nv10_cursor_read(d, addr, &value))
        return value;
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    return block && block->read ? block->read(d, addr, completes) : 0;
}

void
nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (nv_has_cursor(d) && nv10_cursor_write(d, addr, value))
        return;
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    if (!block || !block->write)
        return;
    if (block->bytes) {
        for (unsigned i = 0; i < 4; i++)
            block->write(d, addr + i, (uint8_t) (value >> (8 * i)));
        return;
    }
    block->write(d, addr, value);
}

uint32_t
nv_mmio_read(nv_t *d, uint32_t addr, unsigned size)
{
    const uint32_t aligned = addr & ~3u;
    const uint32_t value   = nv4_mmio_read_value(d, aligned, (addr & 3) + size == 4);
    if (d->trace && !(addr & 3) && d->trace_reads < 256) {
        pclog("NV4 REG READ %08x %08x\n", addr, value);
        d->trace_reads++;
    }
    return value;
}

/* Whether a BAR0 byte reads as a byte of its own: the video BIOS, instance memory, a VGA port or a byte-wide
   block. */
int
nv_mmio_bytewise(const nv_t *d, uint32_t addr)
{
    const nv_register_block_t *block = nv4_mmio_block(d, addr);

    return addr - d->chip->prom_base < d->chip->prom_window || block == &nv_ramin_registers || (block && block->bytes) || nv_vga_alias(d, addr);
}

uint8_t
nv_mmio_read_register(nv_t *d, uint32_t addr)
{
    if (addr - d->chip->prom_base < d->chip->prom_window)
        return d->rom.rom[(addr - d->chip->prom_base) & (d->chip->rom_size - 1)];
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    if (block == &nv_ramin_registers)
        return d->svga.vram[nv_ramin_address(d, addr - NV4_PRAMIN_BASE)];
    if (block && block->bytes)
        return block->read ? block->read(d, addr, 1) : 0;
    const uint16_t port = nv_vga_alias(d, addr);
    if (port)
        return nv_vga_in(port, d);
    return nv_mmio_read(d, addr, 1) >> ((addr & 3) * 8);
}

/* A byte write to a register that takes bytes of its own; whether it does. */
int
nv_mmio_write_byte(nv_t *d, uint32_t addr, uint8_t value)
{
    const nv_register_block_t *block = nv4_mmio_block(d, addr);
    if (block && block->bytes) {
        if (block->write)
            block->write(d, addr, value);
        return 1;
    }
    const uint16_t port = nv_vga_alias(d, addr);
    if (port) {
        nv_vga_out(port, value, d);
        return 1;
    }
    return 0;
}

static int
nv_mmio_clears_on_write(const nv_t *d, uint32_t addr)
{
    for (const uint32_t *reg = d->chip->bar0_clear_on_write; reg && *reg; reg++)
        if (*reg == addr)
            return 1;
    return 0;
}

/* A BAR0 read of size 1, 2 or 4 bytes on a chip whose every register takes byte and word accesses. */
uint32_t
nv_mmio_read_lanes(nv_t *d, uint32_t addr, unsigned size)
{
    uint32_t value = 0;

    if (nv_mmio_bytewise(d, addr)) {
        for (unsigned i = 0; i < size; i++)
            value |= (uint32_t) nv_mmio_read_register(d, addr + i) << (8 * i);
        return value;
    }
    value = nv_mmio_read(d, addr, size) >> ((addr & 3) * 8);
    return size == 4 ? value : value & ((1u << (8 * size)) - 1);
}

/* A BAR0 write of size 1, 2 or 4 bytes on such a chip: a write of some bytes of a register merges them into it,
   but for a register a write of 1 clears, and a block may take them as they are. */
void
nv_mmio_write_lanes(nv_t *d, uint32_t addr, uint32_t value, unsigned size)
{
    if (nv_mmio_bytewise(d, addr)) {
        for (unsigned i = 0; i < size; i++)
            nv_mmio_write_byte(d, addr + i, (uint8_t) (value >> (8 * i)));
        return;
    }
    if (size == 4) {
        nv_mmio_write(d, addr, value);
        return;
    }
    const uint32_t             aligned = addr & ~3u;
    const unsigned             shift   = (addr & 3) * 8;
    const uint32_t             mask    = ((1u << (8 * size)) - 1) << shift;
    const nv_register_block_t *block   = nv4_mmio_block(d, aligned);
    value                              = (value << shift) & mask;
    if (block && block->partial) {
        block->partial(d, aligned, value, ((1u << size) - 1) << (addr & 3));
        return;
    }
    if (!block || !block->write)
        return;
    if (nv_mmio_clears_on_write(d, aligned))
        block->write(d, aligned, value);
    else
        block->write(d, aligned, ((block->read ? block->read(d, aligned, 1) : 0) & ~mask) | value);
}
