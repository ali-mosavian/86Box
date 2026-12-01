/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VID_NV4_RENDER_H
#define VID_NV4_RENDER_H

#include <stdint.h>
#include "nvidia/vid_nv_combiner.h"

#define NV10_TILE_BLOCK_SHIFT 8u

typedef struct {
    uint32_t offset, format, filter;
} nv4_texture_state_t;

typedef int (*nv10_texture_dma_read_fn)(void *device, unsigned instance, uint32_t offset,
                                       uint8_t *dest, uint32_t size);

typedef struct {
    nv4_texture_state_t texture[2];
    uint32_t key, blend, control, fog;
    uint32_t combine_alpha[2], combine_color[2], combine_constant;
    uint32_t stencil_func, stencil_operation;
    uint32_t vertex[16][10];
} nv4_triangle_state_t;

typedef struct {
    uint32_t color_offset, color_pitch, depth_offset, depth_pitch;
    uint32_t color_format, depth_bits;
    uint32_t texture_offset[2], texture_bytes[2];
    uint16_t texture_dma[2];
    nv10_texture_dma_read_fn texture_dma_read;
    void *texture_device;
    int multitexture;
    int left, top, right, bottom;
} nv4_triangle_target_t;

typedef struct {
    uint32_t position[4], normal[3];
    uint32_t color, secondary, texture[2][4], weight, fog;
} nv10_celsius_vertex_t;

typedef struct {
    uint32_t ambient[3], diffuse[3], specular[3], half_vector[3], direction[3];
    uint32_t position[3];
    uint32_t local_range;
} nv10_celsius_light_t;

typedef struct {
    uint32_t offset, palette, format, control_a, control_b, control_c, size, filter;
} nv10_celsius_texture_t;

enum { NV10_CELSIUS_STENCIL_ENABLE = 1 << 5 };
enum { NV10_CELSIUS_BLEND_ADD = 2, NV10_CELSIUS_BLEND_ENABLE = 1 << 3 };

typedef struct {
    uint32_t projection[16], viewport_translate[4], tl_mode;
    uint32_t inverse_modelview[2][16], modelview[2][16];
    uint32_t lighting, light_model, color_material, normalize, lights;
    uint32_t scene_ambient[3], material_factor[4], shininess[6];
    uint32_t light_range_scale;
    uint32_t distant_eye[3];
    nv10_celsius_light_t light[8];
    uint32_t color_mask, shade_model, provoking_vertex;
    uint32_t alpha_enable, alpha_func, alpha_ref;
    uint32_t depth_enable, depth_func, depth_write;
    uint32_t cull_enable, cull_face, front_face;
    uint32_t blend, blend_color, dither;
    uint32_t fog_mode, fog_source, fog_enable, fog_color, fog_coeff[3], fog_plane[4];
    uint32_t depth_range[2], raster_enables;
    uint32_t stencil[7], polygon_offset[2], polygon_mode[2], line_width, point_size, specular;
    uint32_t texgen_mode[2][4], texgen_coeff[2][16];
    uint32_t texture_matrix_enable[2], texture_matrix[2][16];
    nv10_celsius_texture_t texture[2];
    nv10_combiner_t combiner;
} nv10_celsius_raster_t;

#ifdef __cplusplus
extern "C" {
#endif
typedef int (*nv4_solid_span_fn)(void *data, int y, int left, int right);
typedef struct nv10_raster_batch nv10_raster_batch_t;
typedef struct nv10_raster_gpu nv10_raster_gpu_t;
typedef struct {
    uint64_t fragments, bytes;
} nv10_raster_work_t;
int nv4_walk_solid_triangle(const int16_t x[3], const int16_t y[3], const int clip[4],
                            nv4_solid_span_fn span, void *data);
int nv4_render_triangles(uint8_t *vram, uint32_t size, const uint32_t *tiled_blocks, const nv4_triangle_state_t *state,
                         const nv4_triangle_target_t *target, uint32_t indices);
int nv10_render_primitive(uint8_t *vram, uint32_t size, const uint32_t *tiled_blocks, const nv10_celsius_raster_t *state,
                          const nv4_triangle_target_t *target, const nv10_celsius_vertex_t *vertices, unsigned count,
                          nv10_raster_batch_t *batch, nv10_raster_gpu_t *gpu, nv10_raster_work_t *work);
/* A GPU lane drawing through `host`, a host GPU renderer that `guard` guards, or with NULL through a C++ OpenGL
   renderer of its own. */
nv10_raster_gpu_t *nv10_raster_gpu_create(gfx3d_renderer_t *host, gfx3d_guard_t *guard);
void nv10_raster_gpu_memory_changed(nv10_raster_gpu_t *gpu, uint32_t size);
void nv10_raster_gpu_flush(nv10_raster_gpu_t *gpu);
int nv10_raster_gpu_fill(nv10_raster_gpu_t *gpu, uint32_t offset, unsigned pitch, unsigned bytes,
                         int left, int top, int right, int bottom, uint32_t value);
void nv10_raster_gpu_synchronize(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size);
int nv10_raster_gpu_copy(nv10_raster_gpu_t *gpu, uint32_t source, uint32_t destination,
                        unsigned source_pitch, unsigned destination_pitch, int width, int height);
void nv10_raster_gpu_written(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size);
void nv10_raster_gpu_flush_read(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size);
void nv10_raster_gpu_reset(nv10_raster_gpu_t *gpu);
void nv10_raster_gpu_destroy(nv10_raster_gpu_t *gpu);
nv10_raster_batch_t *nv10_raster_batch_create(void);
void nv10_raster_batch_flush(nv10_raster_batch_t *batch);
nv10_raster_work_t nv10_raster_batch_take_work(nv10_raster_batch_t *batch);
void nv10_raster_batch_flush_for_read(nv10_raster_batch_t *batch, uint32_t address, unsigned bytes);
void nv10_raster_batch_destroy(nv10_raster_batch_t *batch);
#ifdef __cplusplus
}
#endif

#endif
