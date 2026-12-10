/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 DMA objects, system-bus access and
 *          notifiers.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/mem.h>
#include <86box/agpgart.h>
#include <86box/pci.h>
#include "vid_nv.h"

int
nv_dma_load(nv_t *d, unsigned instance, nv_dma_t *dma)
{
    dma->object = instance << 4;
    dma->flags  = nv_ramin_readl(d, dma->object);
    dma->limit  = nv_ramin_readl(d, dma->object + 4);
    dma->target = (dma->flags >> 16) & 3;
    return instance && (dma->flags & 0x1000) && dma->target != 1 && (!dma->target || (d->pci[4] & PCI_COMMAND_L_BM));
}

unsigned
nv_dma_span(nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address)
{
    const uint64_t adjusted = offset + (dma->flags >> 20);
    if (offset > dma->limit || adjusted > UINT32_MAX)
        return 0;

    const int      linear      = dma->flags & 0x2000;
    const uint32_t pte_address = dma->object + 8 + (linear ? 0 : (adjusted >> 12) * 4);
    const uint32_t pte         = pte_address < NV4_PRAMIN_SIZE ? nv_ramin_readl(d, pte_address) : 0;
    const uint64_t physical    = (pte & ~0xfffu) + (linear ? adjusted : adjusted & 0xfff);
    // A linear object's one PTE needs no present bit, as for the pusher: nouveau's notifiers leave it clear.
    if ((!linear && !(pte & 1)) || (write && !(pte & 2)) || physical > (dma->target ? UINT32_MAX : d->svga.vram_mask))
        return 0;

    *address                        = physical;
    const unsigned page_remaining   = 4096 - (*address & 0xfff);
    const uint64_t object_remaining = (uint64_t) dma->limit - offset + 1;
    return object_remaining < page_remaining ? object_remaining : page_remaining;
}

static uint8_t
nv4_bus_fetchb(const nv_t *d, uint32_t address)
{
    const uint8_t value = mem_readb_phys(address);
    if (d->trace_bus)
        always_log("NV DMA R addr=%08x size=1 value=%02x\n", address, value);
    return value;
}

uint8_t
nv_dma_bus_readb(const nv_t *d, uint32_t address)
{
    uint8_t value;
    if (nv_trace_dma_replay(d->inputs, address, &value, 1))
        return value;
    value = nv4_bus_fetchb(d, address);
    nv_trace_dma_record(d->inputs, address, &value, 1);
    return value;
}

uint32_t
nv_dma_bus_readl(const nv_t *d, uint32_t address)
{
    uint32_t value;
    if (nv_trace_dma_replay(d->inputs, address, &value, sizeof(value)))
        return value;
    value = mem_readl_phys(address);
    nv_trace_dma_record(d->inputs, address, &value, sizeof(value));
    if (d->trace_bus)
        always_log("NV DMA R addr=%08x size=4 value=%08x\n", address, value);
    return value;
}

static void
nv4_bus_writeb(const nv_t *d, uint32_t address, uint8_t value)
{
    if (d->trace_bus)
        always_log("NV DMA W addr=%08x size=1 value=%02x\n", address, value);
    nv_trace_dma_write(d->inputs, address, &value, 1);
    mem_writeb_phys(address, value);
}

const uint8_t *
nv_dma_system_ptr(const nv_t *d, uint32_t address, unsigned length)
{
    if (d->trace_bus || d->inputs)
        return NULL;
    const uint8_t  *memory = agpgart_bus_ptr(address, length);
    const uintptr_t offset = (uintptr_t) memory - (uintptr_t) d->svga.vram;
    if (!memory || offset <= d->svga.vram_mask || offset + length - 1 <= d->svga.vram_mask)
        return NULL;
    return memory;
}

void
nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length)
{
    if (nv_trace_dma_replay(d->inputs, address, dest, length))
        return;
    const uint8_t *memory = nv_dma_system_ptr(d, address, length);
    if (memory) {
        memcpy(dest, memory, length);
        return;
    }
    const unsigned copied = d->trace_bus ? 0 : mem_read_phys_block(dest, address, length);
    for (unsigned i = copied; i < length; i++)
        dest[i] = nv4_bus_fetchb(d, address + i);
    nv_trace_dma_record(d->inputs, address, dest, length);
}

void
nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length)
{
    nv_trace_dma_write(d->inputs, address, src, length);
    const unsigned written = d->trace_bus ? 0 : mem_write_phys_block(src, address, length);
    for (unsigned i = written; i < length; i++) {
        if (d->trace_bus)
            always_log("NV DMA W addr=%08x size=1 value=%02x\n", address + i, src[i]);
        mem_writeb_phys(address + i, src[i]);
    }
}

/* The bytes [offset, offset + size) of DMA object `dma` into `dest`; 0 when the object does not cover them. */
static int
nv_dma_copy(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
{
    for (unsigned copied = 0; copied < size;) {
        uint32_t address;
        unsigned length = nv_dma_span(d, dma, offset + copied, 0, &address);
        if (!length)
            return 0;
        length = MIN(length, size - copied);
        if (dma->target) {
            nv_dma_bus_read(d, address, dest + copied, length);
        } else {
            nv_pgraph_settle_over(d, address, length);
            nv_gfx3d_sync(d, address, length);
            length = nv_pfb_graph_span(d, &address, length);
            memcpy(dest + copied, d->svga.vram + address, length);
        }
        copied += length;
    }
    return 1;
}

/* As nv_dma_copy, the bytes in system memory taking the bus as one transfer. */
int
nv_dma_read(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
{
    if (!nv_dma_copy(d, dma, offset, dest, size))
        return 0;
    nv_bus_master(d, dma->target, size);
    return 1;
}

/* Whether the `bytes` bytes at `offset` in system memory object `dma` still read as `kept`, compared where the CPU
   sees the RAM; 0 at the first span it does not (fetched again then, and kept if it reads the same). */
static int
nv_dma_unchanged(nv_t *d, const nv_dma_t *dma, uint32_t offset, const uint8_t *kept, uint32_t bytes)
{
    for (uint32_t done = 0; done < bytes;) {
        uint32_t address;
        unsigned length = nv_dma_span(d, dma, (uint64_t) offset + done, 0, &address);
        if (!length)
            return 0;
        length                = MIN(length, bytes - done);
        const uint8_t *memory = nv_dma_system_ptr(d, address, length);
        if (!memory || memcmp(memory, kept + done, length))
            return 0;
        done += length;
    }
    return 1;
}

/* The texels of a DMA texture for texture unit `unit`: `bytes` bytes at `offset` in DMA object `instance`, fetched
   through the DMA engine into memory of their own, and the identity of their bytes in `id`. One in system memory is
   kept across draws, its identity too, while the RAM it came from reads the same: XP's 72.14 draws 3DMark2000's
   textures from AGP memory 42.9M times, and 0.67% of them had changed. While a trace records or replays the board's
   inputs, or BOX_VIDEO_TRACE logs its bus reads, every draw fetches. The fetch takes no bus time: the card reads only
   the texels a draw samples, which the draw charges (nv_gfx3d_texture_from). NULL when the object does not cover the
   bytes or there is no memory. */
const gfx3d_memory_t *
nv_dma_texture(nv_t *d, unsigned unit, uint32_t instance, uint32_t offset, uint32_t bytes, uint64_t *id)
{
    nv_dma_t              object;
    nv_gfx3d_cached_t    *cached = NULL;
    const gfx3d_memory_t *memory;

    if (!nv_dma_load(d, instance, &object))
        return NULL;
    if (!d->inputs && !d->trace_bus && object.target)
        cached = nv_gfx3d_texture_cache(d, instance, offset, bytes);
    if (cached && cached->staged && nv_dma_unchanged(d, &object, offset, cached->staged->bytes, bytes)) {
        *id    = cached->staged->id;
        memory = &cached->staged->memory;
    } else {
        uint8_t *fetch = nv_gfx3d_texture_fetch(d, bytes);
        if (!fetch || !nv_dma_copy(d, &object, offset, fetch, bytes))
            return NULL;
        memory = cached ? nv_gfx3d_texture_cached(d, cached, bytes, id) : nv_gfx3d_texture_staged(d, unit, bytes, id);
    }
    nv_gfx3d_texture_from(d, unit, memory, object.target);
    return memory;
}

int
nv_dma_notifier_address(nv_t *d, unsigned instance, unsigned slot, nv_notifier_t *notifier)
{
    nv_dma_t dma;
    notifier->stored = 0;
    if (!nv_dma_load(d, instance, &dma))
        return 0;

    for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
        if (!nv_dma_span(d, &dma, slot * 16 + i, 1, &notifier->address[i]))
            return 0;
    notifier->target = dma.target;
    notifier->stored = 1;
    return 1;
}

/* Writes a notification record. In VRAM, drawing held over its bytes lands first, and the renderer learns the CPU
   wrote them; in system memory, it takes the bus as one transfer. */
void
nv_dma_store_notifier(nv_t *d, const nv_notifier_t *notifier, uint16_t completion)
{
    const unsigned bytes     = sizeof(notifier->address) / sizeof(notifier->address[0]);
    const uint64_t timestamp = nv_ptimer_time(d);
    for (unsigned i = 0; i < bytes; i++) {
        const uint8_t value = i < 8 ? timestamp >> (i * 8) : i >= 14 ? completion >> ((i - 14) * 8)
                                                                     : 0;
        if (notifier->target)
            nv4_bus_writeb(d, notifier->address[i], value);
        else {
            nv_gfx3d_sync(d, notifier->address[i], 1);
            nv_pfb_graph_writeb(d, notifier->address[i], value);
            nv_gfx3d_written(d, notifier->address[i], 1);
        }
    }
    nv_bus_master(d, notifier->target, bytes);
    nv_trace_checkpoint(d->inputs);
}

int
nv_dma_write_notifier(nv_t *d, unsigned instance, unsigned slot, uint16_t completion)
{
    nv_notifier_t notifier;
    if (!nv_dma_notifier_address(d, instance, slot, &notifier))
        return 0;
    nv_dma_store_notifier(d, &notifier, completion);
    return 1;
}
