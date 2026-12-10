/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA 128 to GeForce2 (NV3 to NV15) PFIFO runout: the
 *          ring in instance memory (RAMRO) where the PIO pusher logs each
 *          access it refuses. NV3's PFIFO (vid_nv3_pfifo.c) and NV4's
 *          (vid_nv_pfifo.c) keep one each and decide the reason;
 *          vid_nv_runout.c keeps the ring.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_RUNOUT_H
#define VIDEO_NV_RUNOUT_H

#include <stdint.h>

struct nv_t;

/* PFIFO_INTR bits on NV3 to NV15 */
#define NV_PFIFO_INTR_RUNOUT          (1u << 4)
#define NV_PFIFO_INTR_RUNOUT_OVERFLOW (1u << 8)

/* Why the pusher refused an access: an entry's bits 31:28 (envytools' NV1_RAMRO REASON). */
enum {
    NV_RUNOUT_ILLEGAL_ACCESS     = 0,
    NV_RUNOUT_NO_CACHE           = 1,
    NV_RUNOUT_CACHE_RAN_OUT      = 2,
    NV_RUNOUT_FREE_COUNT_OVERRUN = 3,
    NV_RUNOUT_RESERVED_ACCESS    = 5
};

typedef struct {
    uint32_t base;     /* the ring's byte offset in instance memory */
    int      large;    /* RAMRO bit 16: 8 KiB, not 512 bytes */
    uint32_t put, get; /* RUNOUT_PUT and RUNOUT_GET: byte offsets of 8-byte entries */
    int      ran_out;  /* the channel owning CACHE1 ran out: refused until the ring drains or CACHE1 PUT is written */
} nv_runout_t;

int      nv_runout_empty(const nv_runout_t *r);
uint32_t nv_runout_status(const nv_runout_t *r);
void     nv_runout_set_put(nv_runout_t *r, uint32_t value);
void     nv_runout_set_get(nv_runout_t *r, uint32_t value);
uint32_t nv_runout_log(struct nv_t *d, nv_runout_t *r, uint32_t address, uint32_t data, unsigned reason, int read,
                       unsigned lanes, int interrupt);

#endif
