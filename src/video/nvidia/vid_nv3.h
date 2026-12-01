/*
 * 86Box NVIDIA RIVA 128 (NV3) state and prototypes: the engines only NV3 has.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV3_H
#define VIDEO_NV3_H

#include <stdint.h>

struct nv_t;

#define NV3_BAR1_RAMIN 0xc00000u /* instance memory in BAR1 */

/* vid_nv3_prm.c and vid_nv3_pme.c: register files the driver and BIOS keep values in. */
typedef struct {
    uint32_t prm[0x400]; /* PRM, 4000h-4FFFh */
    uint32_t pme[0x400]; /* PME, 200000h-200FFFh; 200100h is its interrupt, 200140h the enable */
} nv3_state_t;

#endif
