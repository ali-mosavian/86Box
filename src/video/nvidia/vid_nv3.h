/*
 * 86Box NVIDIA RIVA 128 (NV3) state and prototypes: the engines only NV3 has.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV3_H
#define VIDEO_NV3_H

#include <stdint.h>

struct nv_t;

#define NV3_BAR1_RAMIN 0xc00000u /* instance memory in BAR1 */

/* PGRAPH classes, as RAMHT contexts name them */
#define NV3_CLASS_PATTERN  0x06u
#define NV3_CLASS_M2MF     0x0du
#define NV3_CLASS_SIFM     0x0eu
#define NV3_CLASS_ITM      0x14u
#define NV3_CLASS_D3D0     0x17u
#define NV3_CLASS_ZPOINT   0x18u
#define NV3_CLASS_SURFACE  0x1cu

#define NV3_CACHE1_ENTRIES 64 /* at most */

/* vid_nv3_pfifo.c: the caches, the error log in RAMRO and the channel contexts in RAMFC, the DMA pusher feeding
   CACHE1. CACHE1's pointers are Gray codes. */
typedef struct {
    uint32_t wait_retry, intr, intr_enable, config_0;
    uint32_t ramht, ramfc, ramro, runout_put, runout_get;
    uint32_t caches, cache_error;
    uint32_t cache0_push0, cache0_channel, cache0_put, cache0_get, cache0_pull0;
    uint32_t cache0_context, cache0_address, cache0_data;
    uint32_t cache1_push0, cache1_push1, cache1_put, cache1_get, cache1_pull0, cache1_pull1;
    uint32_t cache1_context[8];
    uint32_t cache1_address[NV3_CACHE1_ENTRIES], cache1_data[NV3_CACHE1_ENTRIES];
    uint32_t cache1_dma[9]; /* 3218h-3238h: DMA state, control, count, get, target, TLB tag and PTE, page table */
    int      cache1_runout; /* the current channel ran out into RAMRO */
} nv3_fifo_t;

/* A DMA object: its instance, flags and limit; ok unless the instance is 0. */
typedef struct {
    uint32_t instance, flags, limit;
    int      ok;
} nv3_dma_t;

/* A notifier PGRAPH writes once its work completes. */
typedef struct {
    uint32_t instance;
    unsigned slot;
    int      interrupt;
} nv3_completion_t;

/* vid_nv3_pgraph.c: the register file, and work that takes guest time: PGRAPH is busy until `deadline` and holds
   the notifiers of its work until then. */
typedef struct {
    uint32_t         regs[0x800];
    uint32_t         previous_context; /* CTX_SWITCH before the current method's object switch */
    unsigned         vertices;         /* since the start of a polyline or mesh */
    uint64_t         deadline;         /* ns; 0: idle */
    uint32_t         busy;             /* STATUS bits */
    nv3_completion_t completions[2];   /* a method may complete an M2MF buffer and its object */
    unsigned         completion_count;
    double           now; /* ns of guest time */
    uint64_t         now_tsc;
    int              untimed; /* the work takes no time, as tests run it */
} nv3_graph_t;

/* NV3's own engines; PRM and PME are register files the driver and BIOS keep values in. */
typedef struct {
    uint32_t    prm[0x400]; /* PRM, 4000h-4FFFh */
    uint32_t    pme[0x400]; /* PME, 200000h-200FFFh; 200100h is its interrupt, 200140h the enable */
    nv3_fifo_t  fifo;
    nv3_graph_t graph;
} nv3_state_t;

#endif
