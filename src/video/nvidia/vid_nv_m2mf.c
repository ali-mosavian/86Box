/*
 * 86Box NVIDIA NV4 to NV15 memory to memory format (class 39h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vid_nv.h"

static int
nv4_graph_m2mf_copy(nv_t *d, const nv_m2mf_t *copy, uint32_t instances)
{
    const unsigned rows = copy->rows & 0x7ff;
    nv_dma_t input, output;
    if (!nv_dma_load(d, instances & 0xffff, &input) || !nv_dma_load(d, instances >> 16, &output))
        return 0;
    if (copy->width && rows) {
        const uint64_t last_input = (uint64_t) copy->offset[0] + (uint64_t) (rows - 1) * copy->pitch[0] + copy->width - 1;
        const uint64_t last_output = (uint64_t) copy->offset[1] + (uint64_t) (rows - 1) * copy->pitch[1] + copy->width - 1;
        if (last_input > input.limit || last_output > output.limit)
            return 0;
    }

    uint8_t buffer[4096];
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t src_row = (uint64_t) copy->offset[0] + (uint64_t) row * copy->pitch[0];
        const uint64_t dst_row = (uint64_t) copy->offset[1] + (uint64_t) row * copy->pitch[1];
        for (unsigned copied = 0; copied < copy->width;) {
            uint32_t src, dst;
            const unsigned src_span = nv_dma_span(d, &input, src_row + copied, 0, &src);
            const unsigned dst_span = nv_dma_span(d, &output, dst_row + copied, 1, &dst);
            unsigned length = src_span < dst_span ? src_span : dst_span;
            if (!length)
                return 0;
            if (length > copy->width - copied)
                length = copy->width - copied;
            if (!input.target)
                length = nv_pfb_graph_span(d, &src, length);
            if (!output.target)
                length = nv_pfb_graph_span(d, &dst, length);

            if (input.target) {
                nv_dma_bus_read(d, src, buffer, length);
            } else {
                memcpy(buffer, &d->svga.vram[src], length);
            }
            if (output.target) {
                nv_dma_bus_write(d, dst, buffer, length);
            } else {
                memcpy(&d->svga.vram[dst], buffer, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
            }
            copied += length;
        }
    }
    return 1;
}

static int
nv4_graph_m2mf_transfer(nv_t *d, unsigned subchannel, unsigned notify)
{
    nv_graph_t *graph = &d->graph;
    if (notify > 1 || graph->m2mf.format != 0x0101)
        return 0;
    const int copied = nv4_graph_m2mf_copy(d, &graph->m2mf, nv_pgraph_object(d, subchannel)[2]);
    if (!copied && !d->chip->graph_m2mf_fault_notify)
        return 0;
    if (!nv_dma_write_notifier(d, nv_pgraph_object(d, subchannel)[1] >> 16, 1,
                               copied ? 0 : NV4_NOTIFY_PROTECTION_FAULT))
        return 0;
    if (notify)
        graph->intr |= NV4_PGRAPH_BUFFER_NOTIFY;
    return 1;
}

/* DMA_PITCH, whose offset differs by chip, and the 1000h block. */
uint32_t
nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_m2mf_t *copy = &d->graph.m2mf;
    if (addr < 0x1000)
        return copy->pitch[0] | (copy->pitch[1] << 16);
    switch (addr) {
        case 0x1000: return copy->offset[0];
        case 0x1004: return copy->offset[1];
        case 0x1008: return copy->width;
        case 0x100c: return copy->rows | ((copy->format & 7) << 16) | ((copy->format & 0x700) << 12);
        default: return 0;
    }
}

void
nv_m2mf_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_m2mf_t *copy = &d->graph.m2mf;
    if (addr < 0x1000) {
        copy->pitch[0] = value & 0xffff;
        copy->pitch[1] = value >> 16;
        return;
    }
    switch (addr) {
        case 0x1000: copy->offset[0] = value; return;
        case 0x1004: copy->offset[1] = value; return;
        case 0x1008: copy->width = value & 0x3fffff; return;
        case 0x100c:
            copy->rows = value & 0xffff;
            copy->format = ((value >> 16) & 7) | ((value >> 12) & 0x700);
            return;
        default: return;
    }
}

static int
nv_m2mf_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_m2mf_t *copy = &d->graph.m2mf;
    switch (method) {
        case 0x184: return nv_bind_dma(d, subchannel, NV_BIND_DMA_A_WORD, 2, data) ? 1 : -1;
        case 0x188: return nv_bind_dma(d, subchannel, NV_BIND_DMA_B, 3, data) ? 1 : -1;
        case 0x30c: copy->offset[0] = data; return 1;
        case 0x310: copy->offset[1] = data; return 1;
        case 0x314: copy->pitch[0] = data & 0x7fff; return 1;
        case 0x318: copy->pitch[1] = data & 0x7fff; return 1;
        case 0x31c: copy->width = data & 0x3fffff; return 1;
        case 0x320: copy->rows = data & 0x7ff; return 1;
        case 0x324: copy->format = data & 0x707; return 1;
        case 0x328: return nv4_graph_m2mf_transfer(d, subchannel, data);
        default: return 0;
    }
}

const nv_class_t nv_m2mf_class = {
    .id     = 0x39,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_m2mf_method
};
