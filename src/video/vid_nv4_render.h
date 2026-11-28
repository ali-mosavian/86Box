/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VID_NV4_RENDER_H
#define VID_NV4_RENDER_H

#include <stdint.h>

typedef struct {
    uint32_t offset, format, filter;
} nv4_texture_state_t;

typedef struct {
    nv4_texture_state_t texture[2];
    uint32_t key, blend, control, fog;
    uint32_t combine_alpha[2], combine_color[2], combine_constant;
    uint32_t stencil_func, stencil_operation;
    uint32_t vertex[16][10];
} nv4_triangle_state_t;

typedef struct {
    uint32_t color_offset, color_pitch, depth_offset, depth_pitch;
    uint32_t color_format;
    uint32_t texture_offset[2], texture_bytes[2];
    int multitexture;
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
