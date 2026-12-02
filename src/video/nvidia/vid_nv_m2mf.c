/*
 * 86Box NVIDIA NV4 to NV15 memory to memory format (class 39h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

static int
nv4_graph_m2mf_transfer(nv_t *d, unsigned subchannel, unsigned notify)
{
    const nv_m2mf_state_t *m2mf = &d->graph.m2mf;
    if (notify > 1 || m2mf->format != 0x0101)
        return 0;
    const uint32_t instances = nv_pgraph_object(d, subchannel)[2];
    const nv_2d_copy_t copy = {
        .input  = instances & 0xffff,
        .output = instances >> 16,
        .offset = { m2mf->offset[0], m2mf->offset[1] },
        .pitch  = { (int16_t) m2mf->pitch[0], (int16_t) m2mf->pitch[1] },
        .width  = m2mf->width,
        .rows   = m2mf->rows & 0x7ff,
    };
    const int copied = nv_2d_copy(d, &copy);
    if (!copied && !d->chip->graph_m2mf_fault_notify)
        return 0;
    if (!nv_dma_write_notifier(d, nv_pgraph_object(d, subchannel)[1] >> 16, 1,
                               copied ? 0 : NV4_NOTIFY_PROTECTION_FAULT))
        return 0;
    if (notify)
        nv_pgraph_interrupt(d, NV4_PGRAPH_BUFFER_NOTIFY);
    return 1;
}

/* DMA_PITCH, whose offset differs by chip, and the 1000h block. */
uint32_t
nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_m2mf_state_t *copy = &d->graph.m2mf;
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
    nv_m2mf_state_t *copy = &d->graph.m2mf;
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
    nv_m2mf_state_t *copy = &d->graph.m2mf;
    switch (method) {
        case 0x184: return nv_bind_dma(d, subchannel, NV_BIND_DMA_A_WORD, 2, data) ? 1 : -1;
        case 0x188: return nv_bind_dma(d, subchannel, NV_BIND_DMA_B, 3, data) ? 1 : -1;
        case 0x30c: copy->offset[0] = data; return 1;
        case 0x310: copy->offset[1] = data; return 1;
        // The pitches are signed: NVIDIA's Linux 71.86 reads OpenGL's back buffer bottom-up with PITCH_IN -1280.
        case 0x314: copy->pitch[0] = data & 0xffff; return 1;
        case 0x318: copy->pitch[1] = data & 0xffff; return 1;
        case 0x31c: copy->width = data & 0x3fffff; return 1;
        case 0x320: copy->rows = data & 0x7ff; return 1;
        case 0x324: copy->format = data & 0x707; return 1;
        case 0x328: return nv4_graph_m2mf_transfer(d, subchannel, data);
        default: return 0;
    }
}

/* A transfer copies through gfx3d, and its notifier store synchronizes and tells the guard: on a host GPU no method
   gives VRAM back. */
const nv_class_t nv_m2mf_class = {
    .id       = 0x39,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_m2mf_method
};
