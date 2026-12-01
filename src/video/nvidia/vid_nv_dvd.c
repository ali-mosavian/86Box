/*
 * 86Box NVIDIA NV4 to NV15 DVD subpicture (classes 38h and 88h): binding only.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

static int
nv_dvd_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case 0x184:
        case 0x188:
            return nv_bind_dma(d, subchannel, method == 0x184 ? NV_BIND_DMA_B : NV_BIND_DMA_A, 2, data) ? 1 : -1;
        case 0x18c:
            return nv_surface_bind(d, 4, 3, (cls->rules & NV_CLASS_ALIGN64) ? 63 : 31, data) ? 1 : -1;
        default:
            return 0;
    }
}

const nv_class_t nv_dvd_class = {
    .id     = 0x38,
    .rules  = NV_CLASS_NOTIFY_DMA,
    .method = nv_dvd_method
};

const nv_class_t nv10_dvd_class = {
    .id     = 0x88,
    .rules  = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .method = nv_dvd_method
};
