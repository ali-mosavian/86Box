/*
 * 86Box NVIDIA NV4 to NV15 DMA objects, system-bus access and notifiers.
 * SPDX-License-Identifier: GPL-2.0-or-later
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
nv_dma_bind(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    const unsigned dma_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    if (dma_class != expected && dma_class != 0x3d && dma_class != 0x30)
        return 0;
    if (dma_class == 0x30)
        instance = 0;

    const unsigned field = slot == 0 ? 1 : 2;
    uint32_t *context = nv_pgraph_object(d, subchannel);
    if (slot == 1) {
        const int m2mf_input = (context[0] & 0xff) == 0x39;
        context[field] = (m2mf_input ? 0 : context[field] & 0xffff0000) | instance;
    } else {
        context[field] = (context[field] & 0xffff) | (instance << 16);
    }

    nv_pgraph_write_object(d, subchannel, field);
    return 1;
}

int
nv_dma_load(const nv_t *d, unsigned instance, nv_dma_t *dma)
{
    dma->object = instance << 4;
    dma->flags = nv_ramin_readl(d, dma->object);
    dma->limit = nv_ramin_readl(d, dma->object + 4);
    dma->target = (dma->flags >> 16) & 3;
    return instance && (dma->flags & 0x1000) && dma->target != 1 &&
           (!dma->target || (d->pci[4] & PCI_COMMAND_L_BM));
}

unsigned
nv_dma_span(const nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address)
{
    const uint64_t adjusted = offset + (dma->flags >> 20);
    if (offset > dma->limit || adjusted > UINT32_MAX)
        return 0;

    const int linear = dma->flags & 0x2000;
    const uint32_t pte_address = dma->object + 8 + (linear ? 0 : (adjusted >> 12) * 4);
    const uint32_t pte = pte_address < NV4_PRAMIN_SIZE ? nv_ramin_readl(d, pte_address) : 0;
    const uint64_t physical = (pte & ~0xfffu) + (linear ? adjusted : adjusted & 0xfff);
    if (!(pte & 1) || (write && !(pte & 2)) ||
        physical > (dma->target ? UINT32_MAX : d->svga.vram_mask))
        return 0;

    *address = physical;
    const unsigned page_remaining = 4096 - (*address & 0xfff);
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
    const uint8_t *memory = agpgart_bus_ptr(address, length);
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

int
nv_dma_read(const nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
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
            length = nv_pfb_graph_span(d, &address, length);
            memcpy(dest + copied, d->svga.vram + address, length);
        }
        copied += length;
    }
    return 1;
}

int
nv_dma_notifier_address(nv_t *d, unsigned instance, unsigned slot, nv_notifier_t *notifier)
{
    nv_dma_t dma;
    if (!nv_dma_load(d, instance, &dma))
        return 0;

    for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
        if (!nv_dma_span(d, &dma, slot * 16 + i, 1, &notifier->address[i]))
            return 0;
    notifier->target = dma.target;
    return 1;
}

void
nv_dma_store_notifier(nv_t *d, const nv_notifier_t *notifier, uint16_t completion)
{
    nv_ptimer_update(d);
    const uint64_t timestamp = d->ptimer_ticks << 5;
    for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++) {
        const uint8_t value = i < 8 ? timestamp >> (i * 8) : i >= 14 ? completion >> ((i - 14) * 8) : 0;
        if (notifier->target)
            nv4_bus_writeb(d, notifier->address[i], value);
        else
            nv_pfb_graph_writeb(d, notifier->address[i], value);
    }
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
