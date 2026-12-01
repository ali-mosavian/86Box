/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VID_NV4_RENDER_H
#define VID_NV4_RENDER_H

#include <stdint.h>
#include "nvidia/vid_nv_3d.h"
#include "nvidia/vid_nv_regs.h"

#ifdef __cplusplus
extern "C" {
#endif
typedef struct nv10_raster_batch nv10_raster_batch_t;
typedef struct nv10_raster_gpu nv10_raster_gpu_t;
typedef struct {
    uint64_t fragments, bytes;
} nv10_raster_work_t;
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
void nv10_raster_gpu_synchronize(nv10_raster_gpu_t *gpu, uint32_t address, uint32_t size);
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
