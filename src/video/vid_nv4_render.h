/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VID_NV4_RENDER_H
#define VID_NV4_RENDER_H

#include <stdint.h>

typedef struct {
    uint32_t key, offset, format, filter, blend, control, fog;
    uint32_t vertex[16][8];
} nv4_triangle_state_t;

typedef struct {
    uint32_t color_offset, color_pitch, depth_offset, depth_pitch;
    uint32_t color_format;
    uint32_t texture_offset, texture_bytes;
    int left, top, right, bottom;
} nv4_triangle_target_t;

#ifdef __cplusplus
extern "C" {
#endif
int nv4_render_triangles(uint8_t *vram, uint32_t size, const nv4_triangle_state_t *state,
                         const nv4_triangle_target_t *target, uint32_t indices);
#ifdef __cplusplus
}
#endif

#endif
