/*
 * 86Box NVIDIA NV4 to NV15 3D state: NV4 Direct3D triangles, Celsius, and the surfaces they draw to.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV_3D_H
#define VIDEO_NV_3D_H

#include <stdint.h>
#include "vid_nv_combiner.h"

/* A Direct3D texture: the OFFSET, FORMAT and FILTER methods. */
typedef struct {
    uint32_t offset, format, filter;
} nv4_texture_state_t;

/* The Direct3D state of one channel, as classes 54h and 55h hold it, and the vertices it draws. */
typedef struct {
    nv4_texture_state_t texture[2];
    uint32_t key, blend, control, fog;
    uint32_t combine_alpha[2], combine_color[2], combine_constant;
    uint32_t stencil_func, stencil_operation;
    uint32_t vertex[16][10];
} nv4_triangle_state_t;

/* Where a 3D draw goes: the color and depth surfaces, clipped, and where each texture's texels are. */
typedef struct {
    uint32_t color_offset, color_pitch, depth_offset, depth_pitch;
    uint32_t color_format, depth_bits;
    uint32_t texture_offset[2], texture_bytes[2];
    uint16_t texture_dma[2];
    int dma_textures; /* DMA objects outside VRAM's linear map may hold its textures */
    int multitexture;
    int left, top, right, bottom;
} nv4_triangle_target_t;

/* A Celsius vertex as the class receives it: IEEE floats, and colors as A8B8G8R8. */
typedef struct {
    uint32_t position[4], normal[3];
    uint32_t color, secondary, texture[2][4], weight, fog;
} nv10_celsius_vertex_t;

typedef struct {
    uint32_t ambient[3], diffuse[3], specular[3], half_vector[3], direction[3];
    uint32_t position[3];
    uint32_t local_range;
    uint32_t spot[3], spot_direction[4]; /* stored, not yet used: the cone needs a driver trace */
} nv10_celsius_light_t;

typedef struct {
    uint32_t offset, palette, format, control_a, control_b, control_c, size, filter;
} nv10_celsius_texture_t;

enum { NV10_CELSIUS_STENCIL_ENABLE = 1 << 5 };
enum { NV10_CELSIUS_BLEND_ADD = 2, NV10_CELSIUS_BLEND_ENABLE = 1 << 3, NV15_CELSIUS_LOGIC_OP_SHIFT = 12,
       NV15_CELSIUS_LOGIC_OP_COPY = 3, NV15_CELSIUS_LOGIC_OP_ENABLE = 1 << 16 };

/* The Celsius state that transforms, lights and draws a primitive. */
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

/* How Celsius vertices reach the window of a draw. */
typedef struct {
    int32_t clip[4];            /* the target's left, top, right and bottom, right and bottom past it */
    float   depth_max;          /* the largest depth: 65535, or 16777215 */
    float   texture_size[2][2]; /* each unit's s and t divided by it: a rectangular texture's power of two, else 1 */
} nv10_celsius_window_t;

/* A triangle clipped by the four target planes is a fan of up to seven vertices. */
#define NV10_CELSIUS_TRIANGLES 5

enum {
    NV10_CELSIUS_NOTHING,
    NV10_CELSIUS_POINT,
    NV10_CELSIUS_LINE,
    NV10_CELSIUS_TRIANGLE
};

/* A primitive in window coordinates: what it reached the window as, and the points, lines or triangles of it left
   to draw. A point's vertex is vertex[0][0], a line's vertex[0][0] and vertex[0][1]. */
typedef struct {
    unsigned       kind;  /* NV10_CELSIUS_* */
    unsigned       count; /* points, lines or triangles to draw */
    float          size;  /* a point's size or a line's width, in pixels */
    gfx3d_vertex_t vertex[NV10_CELSIUS_TRIANGLES][3];
} nv10_celsius_primitive_t;

/* vid_nv_celsius_xf.c */
int nv10_celsius_transform(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                           const nv10_celsius_vertex_t *vertices, unsigned count, nv10_celsius_primitive_t *out);

#endif
