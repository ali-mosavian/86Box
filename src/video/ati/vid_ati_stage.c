/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI chips: textures outside video memory, in the AGP aperture
 *          or behind a GART, staged for gfx3d. The chip copies a texture's
 *          bytes in at each draw that samples it; a copy is a gfx3d memory
 *          of its own, named by an identity that stays while its bytes do,
 *          so a backend that keeps copies keeps this one. A lane that
 *          holds draws back may still sample a copy the next draw
 *          replaces: the old copy waits until the lane holds nothing, or
 *          is synchronized once 64 MB wait.
 *
 *          Based on the NVIDIA renderer bridge's DMA texture staging
 *          (vid_nv_gfx3d.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>
#include "vid_ati.h"

/* Bytes of replaced copies held draws may still sample before the lane is synchronized and they are freed. */
#define ATI_STAGE_RETIRED_BYTES (64u << 20)

struct ati_staged_t {
    gfx3d_memory_t memory;
    uint64_t       id;
    uint32_t       capacity;
    uint8_t        bytes[];
};

static void
free_retired(ati_stage_t *stage)
{
    for (unsigned i = 0; i < stage->retired_count; i++)
        free(stage->retired[i]);
    stage->retired_count = 0;
    stage->retired_bytes = 0;
}

uint8_t *
ati_stage_fetch(ati_stage_t *stage, const ati_lane_t *lane, uint32_t size)
{
    if (stage->retired_count && !gfx3d_deferred(lane->renderer))
        free_retired(stage);
    if (!stage->fetch || (stage->fetch->capacity < size)) {
        ati_staged_t *fetch = (ati_staged_t *) realloc(stage->fetch, sizeof(ati_staged_t) + size);

        if (!fetch)
            return NULL;
        fetch->capacity = size;
        stage->fetch    = fetch;
    }
    return stage->fetch->bytes;
}

/* A copy no slot names any more: the next fetch's buffer when nothing is
   held, else kept until no held draw may sample it. */
static void
retire(ati_stage_t *stage, const ati_lane_t *lane, ati_staged_t *old)
{
    if (!old)
        return;
    if (!gfx3d_deferred(lane->renderer)) {
        if (stage->fetch)
            free(old);
        else
            stage->fetch = old;
        return;
    }
    if (stage->retired_count == stage->retired_capacity) {
        const unsigned capacity = stage->retired_capacity ? (2 * stage->retired_capacity) : 16;
        ati_staged_t **retired  = (ati_staged_t **) realloc(stage->retired, capacity * sizeof(ati_staged_t *));

        if (!retired) {
            gfx3d_guard_synchronize(lane->guard);
            free_retired(stage);
            free(old);
            return;
        }
        stage->retired          = retired;
        stage->retired_capacity = capacity;
    }
    stage->retired[stage->retired_count++] = old;
    stage->retired_bytes += old->capacity;
    if (stage->retired_bytes > ATI_STAGE_RETIRED_BYTES) {
        gfx3d_guard_synchronize(lane->guard);
        free_retired(stage);
    }
}

const gfx3d_memory_t *
ati_stage_keep(ati_stage_t *stage, const ati_lane_t *lane, unsigned slot, uint32_t size, uint64_t *id)
{
    ati_staged_t *old   = stage->slot[slot];
    ati_staged_t *fetch = stage->fetch;

    if (!old || (old->memory.size != size) || memcmp(old->bytes, fetch->bytes, size)) {
        memset(&fetch->memory, 0, sizeof(gfx3d_memory_t));
        fetch->memory.base = fetch->bytes;
        fetch->memory.size = size;
        fetch->id          = ++stage->last_id;
        stage->slot[slot]  = fetch;
        stage->fetch       = NULL;
        retire(stage, lane, old);
    }
    *id = stage->slot[slot]->id;
    return &stage->slot[slot]->memory;
}

void
ati_stage_close(ati_stage_t *stage)
{
    free_retired(stage);
    free(stage->retired);
    for (unsigned i = 0; i < GFX3D_MAX_TEXTURES; i++)
        free(stage->slot[i]);
    free(stage->fetch);
    memset(stage, 0, sizeof(ati_stage_t));
}
