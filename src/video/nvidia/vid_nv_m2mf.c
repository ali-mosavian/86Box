/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 memory to memory format (class 39h).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

/* FORMAT's input and output increments (envytools' MthdM2mfFormat): each 1, 2 or 4. */
static int
nv_m2mf_increments_valid(uint32_t format)
{
    const unsigned in = format & 7, out = (format >> 8) & 7;
    return (in == 1 || in == 2 || in == 4) && (out == 1 || out == 2 || out == 4);
}

/* BUFFER_NOTIFY starts a transfer (envytools' MthdM2mfTrigger): any value, bit 0 asking for the interrupt as well.
   Without a notifier, input or output DMA object bound it is a state error and copies nothing, as does a FORMAT the
   methods took only as a data error. FORMAT's increments space the bytes of a line on each side (rnndb's INPUT_INC
   and OUTPUT_INC), as XP's vppConvert packs YV12 planes into YUY2 with 0201h and 0401h. A notifier record the DMA
   object cannot take is not written, as NOTIFY's is not. A copy that faults on a DMA object writes status 4000h to
   the record on the NV10 family; on the TNT and TNT2 it is a PGRAPH error, NSOURCE DMA_R_PROTECTION for the input
   and DMA_W_PROTECTION for the output (rnndb's nv4_pgraph.xml, nouveau's nv04_gr_nsource), with no record. */
static int
nv4_graph_m2mf_transfer(nv_t *d, unsigned subchannel, uint32_t data)
{
    const nv_m2mf_state_t *m2mf   = &d->graph.m2mf;
    const uint32_t        *object = nv_pgraph_object(d, subchannel);
    const unsigned         notify = data & 1;
    if (!(object[1] >> 16) || !(object[2] & 0xffff) || !(object[2] >> 16)) {
        nv_pgraph_state_error(d);
        return 1;
    }
    if (!nv_m2mf_increments_valid(m2mf->format))
        return 1;
    const uint32_t     instances = object[2];
    const nv_2d_copy_t copy      = {
             .input     = instances & 0xffff,
             .output    = instances >> 16,
             .offset    = { m2mf->offset[0],          m2mf->offset[1]          },
             .pitch     = { (int16_t) m2mf->pitch[0], (int16_t) m2mf->pitch[1] },
             .increment = { m2mf->format & 7,         (m2mf->format >> 8) & 7  },
             .width     = m2mf->width,
             .rows      = m2mf->rows & 0x7ff,
    };
    unsigned  fault;
    const int copied = nv_2d_copy(d, &copy, &fault);
    if (!copied && !fault)
        return 0;
    if (!copied && !d->chip->graph_m2mf_fault_notify) {
        nv_pgraph_error(d, fault == NV_2D_COPY_INPUT_FAULT ? NV4_PGRAPH_DMA_R_PROTECTION : NV4_PGRAPH_DMA_W_PROTECTION);
        return 1;
    }
    nv_dma_write_notifier(d, object[1] >> 16, 1, copied ? 0 : NV4_NOTIFY_PROTECTION_FAULT);
    if (notify)
        nv_pgraph_interrupt(d, NV4_PGRAPH_BUFFER_NOTIFY);
    return 1;
}

/* DMA_PITCH, DVD_FORMAT and SIFM_MODE, whose offsets differ by chip, and the 1000h block. */
uint32_t
nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_m2mf_state_t *copy = &d->graph.m2mf;
    if (addr < NV4_PGRAPH_DMA_START_0) {
        switch ((addr - d->chip->graph_dma_pitch) >> 2) {
            case 0:
                return copy->pitch[0] | (copy->pitch[1] << 16);
            case 1:
                return copy->dvd_format;
            default:
                return copy->sifm_mode;
        }
    }
    switch (addr) {
        case NV4_PGRAPH_DMA_START_0:
            return copy->offset[0];
        case NV4_PGRAPH_DMA_START_1:
            return copy->offset[1];
        case NV4_PGRAPH_DMA_LENGTH:
            return copy->width;
        case NV4_PGRAPH_DMA_MISC:
            return copy->rows | ((copy->format & 7) << 16) | ((copy->format & 0x700) << 12);
        default:
            return 0;
    }
}

/* DVD_FORMAT keeps bits 9:8 and 5:0, and a write also sets the TNT's 3D engine's copy of its pixel centre
   (nv4_d3d_load_copy); SIFM_MODE keeps bits 24 and 17:16 (the resource managers' save masks). */
void
nv_m2mf_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_m2mf_state_t *copy = &d->graph.m2mf;
    if (addr < NV4_PGRAPH_DMA_START_0) {
        switch ((addr - d->chip->graph_dma_pitch) >> 2) {
            case 0:
                copy->pitch[0] = value & 0xffff;
                copy->pitch[1] = value >> 16;
                return;
            case 1:
                copy->dvd_format = value & 0x33f;
                nv4_d3d_load_copy(d, NV4_D3D_DVD_FORMAT, copy->dvd_format);
                return;
            default:
                copy->sifm_mode = value & 0x01030000;
                return;
        }
    }
    switch (addr) {
        case NV4_PGRAPH_DMA_START_0:
            copy->offset[0] = value;
            return;
        case NV4_PGRAPH_DMA_START_1:
            copy->offset[1] = value;
            return;
        case NV4_PGRAPH_DMA_LENGTH:
            copy->width = value & 0x3fffff;
            return;
        case NV4_PGRAPH_DMA_MISC:
            copy->rows   = value & 0xffff;
            copy->format = ((value >> 16) & 7) | ((value >> 12) & 0x700);
            return;
        default:
            return;
    }
}

/* The address of nv_m2mf_dma's register `reg`. */
static uint32_t
nv_m2mf_dma_address(const nv_t *d, unsigned reg)
{
    return reg < NV_M2MF_PITCH ? NV4_PGRAPH_DMA_START_0 + 4 * reg : d->chip->graph_dma_pitch + 4 * (reg - NV_M2MF_PITCH);
}

/* The DMA registers other classes load (envytools' pgraph_state.cc): a font's or a palette's offset in DMA_OFFSET_0,
   a font's length in DMA_LENGTH, a character in DMA_MISC, a scaled source's pitch in DMA_PITCH, an index width in
   DVD_FORMAT, a scaled source's origin and filter in SIFM_MODE. */
uint32_t
nv_m2mf_dma(nv_t *d, unsigned reg)
{
    return nv_m2mf_register_read(d, nv_m2mf_dma_address(d, reg), 1);
}

void
nv_m2mf_set_dma(nv_t *d, unsigned reg, uint32_t value)
{
    nv_m2mf_register_write(d, nv_m2mf_dma_address(d, reg), value);
}

/* A value a method does not take is a data error under DEBUG_3 bit 20, stored masked all the same (envytools' hwtest
   pgraph_class_m2mf.cc). Binding the output before the input is a state error (MthdDmaGrobj's DMA_CHECK_PREV). */
static int
nv_m2mf_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_m2mf_state_t *copy = &d->graph.m2mf;
    switch (method) {
        case NV4_M2MF_DMA_BUFFER_IN:
            nv_bind_dma(d, subchannel, NV_BIND_DMA_A_WORD, 2, data);
            return 1;
        case NV4_M2MF_DMA_BUFFER_OUT:
            nv_bind_dma(d, subchannel, NV_BIND_DMA_B, 3, data);
            if (!(nv_pgraph_object(d, subchannel)[2] & 0xffff))
                nv_pgraph_state_error(d);
            return 1;
        case NV4_M2MF_OFFSET_IN:
            copy->offset[0] = data;
            return 1;
        case NV4_M2MF_OFFSET_OUT:
            copy->offset[1] = data;
            return 1;
        // The pitches are signed: NVIDIA's Linux 71.86 reads OpenGL's back buffer bottom-up with PITCH_IN -1280.
        // envytools' MthdM2mfPitch makes a value past 7FFFh a data error; the model raises none for it.
        case NV4_M2MF_PITCH_IN:
            copy->pitch[0] = data & 0xffff;
            return 1;
        case NV4_M2MF_PITCH_OUT:
            copy->pitch[1] = data & 0xffff;
            return 1;
        case NV4_M2MF_LINE_LENGTH_IN:
            if (data >= 0x400000)
                nv_pgraph_data_error(d);
            copy->width = data & 0x3fffff;
            return 1;
        case NV4_M2MF_LINE_COUNT:
            if (data >= 0x800)
                nv_pgraph_data_error(d);
            copy->rows = data & 0x7ff;
            return 1;
        case NV4_M2MF_FORMAT:
            if (!nv_m2mf_increments_valid(data) || (data & d->chip->graph_m2mf_format_reserved))
                nv_pgraph_data_error(d);
            copy->format = data & 0x707;
            return 1;
        case NV4_M2MF_BUF_NOTIFY:
            return nv4_graph_m2mf_transfer(d, subchannel, data);
        default:
            return 0;
    }
}

/* A transfer copies through gfx3d, and its notifier store synchronizes and tells the guard: on a host GPU no method
   gives VRAM back. */
const nv_class_t nv_m2mf_class = {
    .id       = NV3_M2MF_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_m2mf_method
};
