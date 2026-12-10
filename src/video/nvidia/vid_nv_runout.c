/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA 128 to GeForce2 (NV3 to NV15) PFIFO runout: the
 *          RAMRO ring of refused PIO accesses, its pointers,
 *          RUNOUT_STATUS and the entries it writes to instance memory.
 *          The entry format is envytools' NV1_RAMRO
 *          (rnndb/fifo/nv1_pfifo.xml, checked by hwtest/pfifo.cc on NV1
 *          and NV3); NVIDIA's Linux 71.86 runout handler (nv-kernel)
 *          decodes the same words on NV4 to NV15, and nv4ref.h gives
 *          NV4's pointer widths.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

#define NV_RUNOUT_RANOUT 0x001u /* RUNOUT_STATUS: the ring holds entries */
#define NV_RUNOUT_EMPTY  0x010u
#define NV_RUNOUT_FULL   0x100u

static uint32_t
nv_runout_mask(const nv_runout_t *r)
{
    return (r->large ? 0x2000u : 0x200u) - 8;
}

static uint32_t
nv_runout_next(const nv_runout_t *r)
{
    return (r->put + 8) & nv_runout_mask(r);
}

int
nv_runout_empty(const nv_runout_t *r)
{
    return r->get == r->put;
}

uint32_t
nv_runout_status(const nv_runout_t *r)
{
    const uint32_t status = nv_runout_empty(r) ? NV_RUNOUT_EMPTY : NV_RUNOUT_RANOUT;
    return r->get == nv_runout_next(r) ? status | NV_RUNOUT_FULL : status;
}

void
nv_runout_set_put(nv_runout_t *r, uint32_t value)
{
    r->put = value & nv_runout_mask(r);
}

void
nv_runout_set_get(nv_runout_t *r, uint32_t value)
{
    r->get = value & nv_runout_mask(r);
    // The channel runs again once software has drained the ring.
    if (nv_runout_empty(r))
        r->ran_out = 0;
}

/* Logs a refused access to USER offset `address` (channel, subchannel and method) carrying `data` in the bytes
   `lanes`; returns the PFIFO interrupts it raises. A full ring drops the access. One that does not interrupt (NV3's
   password area) takes a slot without writing it. */
uint32_t
nv_runout_log(nv_t *d, nv_runout_t *r, uint32_t address, uint32_t data, unsigned reason, int read, unsigned lanes,
              int interrupt)
{
    if (r->get == nv_runout_next(r))
        return interrupt ? NV_PFIFO_INTR_RUNOUT | NV_PFIFO_INTR_RUNOUT_OVERFLOW : 0;
    if (interrupt) {
        const uint32_t entry = r->base + r->put;
        nv_pfb_vram_writel(d, nv_ramin_address(d, entry),
                           (address & 0x7ffffcu) | (read ? 1u << 23 : 0) | ((~lanes & 0xfu) << 24) | (reason << 28));
        nv_pfb_vram_writel(d, nv_ramin_address(d, entry + 4), data);
    }
    r->put = nv_runout_next(r);
    return interrupt ? NV_PFIFO_INTR_RUNOUT : 0;
}
