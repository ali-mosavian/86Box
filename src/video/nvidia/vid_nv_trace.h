/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA device input recording and replay.
 *
 *          NV_TRACE_RECORD=<prefix> records every input of an NVIDIA
 *          device: host accesses, timer and vblank events, and the data
 *          its DMA reads return. At flips and notifiers it also records
 *          digests of VRAM and of what the device wrote to system memory.
 *
 *          NV_TRACE_REPLAY=<prefix> feeds a recording back into a freshly
 *          initialized device with the same board and machine, without
 *          running the guest, and compares every digest. It reports PASS
 *          or FAIL with the host time it took, then exits the emulator.
 *
 *          With NV_TRACE_FRAMES=<directory> a replay goes on past a
 *          digest that does not match: it writes the frames there, named
 *          by the digest's number, and reports how many differed.
 *          NV_TRACE_FRAMES_AT=<n>,<n>,... writes them at those digests
 *          too.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_TRACE_H
#define VIDEO_NV_TRACE_H

#include <stdint.h>

typedef enum {
    NV_TRACE_BAR0,
    NV_TRACE_BAR1,
    NV_TRACE_PORT,
    NV_TRACE_PCI,
    NV_TRACE_VGA
} nv_trace_space_t;

typedef struct {
    void    *priv;
    uint32_t board;
    uint32_t (*read)(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size);
    void (*write)(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size, uint32_t value);
    /* Runs the device's timer or vblank handler `id`, as the timer queue would. */
    void (*event)(void *priv, unsigned id);
    /* Completes rendering that is still in flight. */
    void (*flush)(void *priv);
    /* Writes the frames a digest shows as images whose paths start with `prefix`. */
    void (*frame)(void *priv, const char *prefix);
    const uint8_t *vram;
    uint32_t       vram_size;
} nv_trace_device_t;

typedef struct nv_trace nv_trace_t;

nv_trace_t *nv_trace_open(const nv_trace_device_t *device);
void        nv_trace_close(nv_trace_t *trace);

int nv_trace_replaying(const nv_trace_t *trace);

/* Out-of-line halves of the hooks below. */
void nv_trace_record_access(nv_trace_t *trace, nv_trace_space_t space, int write, uint32_t addr, unsigned size,
                            uint32_t value);
void nv_trace_record_event(nv_trace_t *trace, unsigned id);
int  nv_trace_replay_dma(nv_trace_t *trace, uint32_t addr, void *data, unsigned length);
void nv_trace_record_dma(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length);
void nv_trace_written(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length);
void nv_trace_digest_point(nv_trace_t *trace);

/* Hooks for the device. Each costs one branch when nothing is recorded. */
static inline void
nv_trace_access(nv_trace_t *trace, nv_trace_space_t space, int write, uint32_t addr, unsigned size, uint32_t value)
{
    if (trace)
        nv_trace_record_access(trace, space, write, addr, size, value);
}

/* A timer or vblank handler `id` is about to run. */
static inline void
nv_trace_event(nv_trace_t *trace, unsigned id)
{
    if (trace)
        nv_trace_record_event(trace, id);
}

/* DMA reads: a replay serves them from the recording (nonzero return);
   otherwise the device reads memory itself and records what it read. */
static inline int
nv_trace_dma_replay(nv_trace_t *trace, uint32_t addr, void *data, unsigned length)
{
    return trace && nv_trace_replay_dma(trace, addr, data, length);
}

static inline void
nv_trace_dma_record(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    if (trace)
        nv_trace_record_dma(trace, addr, data, length);
}

/* DMA writes feed the system-memory digest. */
static inline void
nv_trace_dma_write(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    if (trace)
        nv_trace_written(trace, addr, data, length);
}

/* Flips and notifiers take digests, at most every 10 ms of emulated time. */
static inline void
nv_trace_checkpoint(nv_trace_t *trace)
{
    if (trace)
        nv_trace_digest_point(trace);
}

/* Runs a replay to the end; returns 0 when every digest matched. */
int nv_trace_replay(nv_trace_t *trace);

#endif
