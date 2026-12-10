/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 3D state: NV4 Direct3D triangles, Celsius,
 *          and the surfaces they draw to.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_3D_H
#define VIDEO_NV_3D_H

#include <math.h>
#include <stdint.h>
#include "vid_nv_combiner.h"
#include "vid_nv_celsius.h"
#include "vid_nv_regs.h"

/* Methods of the 3D surfaces, 53h and 93h. */
#define NV4_SURFACE_3D_DMA_COLOR       0x184u
#define NV4_SURFACE_3D_DMA_ZETA        0x188u
#define NV4_SURFACE_3D_CLIP_HORIZONTAL 0x2f8u
#define NV4_SURFACE_3D_CLIP_VERTICAL   0x2fcu
#define NV4_SURFACE_3D_FORMAT          0x300u
#define NV4_SURFACE_3D_CLIP_SIZE       0x304u
#define NV4_SURFACE_3D_PITCH           0x308u
#define NV4_SURFACE_3D_OFFSET_COLOR    0x30cu
#define NV4_SURFACE_3D_OFFSET_ZETA     0x310u

/* NV4_SURFACE_3D_FORMAT's colors, bits 7:0, and those NV10_3D_RT_FORMAT adds */
#define NV4_SURFACE_3D_FORMAT_COLOR_X1R5G5B5_Z1R5G5B5     1u
#define NV4_SURFACE_3D_FORMAT_COLOR_X1R5G5B5_X1R5G5B5     2u
#define NV4_SURFACE_3D_FORMAT_COLOR_R5G6B5                3u
#define NV4_SURFACE_3D_FORMAT_COLOR_X8R8G8B8_Z8R8G8B8     4u
#define NV4_SURFACE_3D_FORMAT_COLOR_X8R8G8B8_X8R8G8B8     5u
#define NV4_SURFACE_3D_FORMAT_COLOR_X1A7R8G8B8_Z1A7R8G8B8 6u
#define NV4_SURFACE_3D_FORMAT_COLOR_X1A7R8G8B8_X1A7R8G8B8 7u
#define NV4_SURFACE_3D_FORMAT_COLOR_A8R8G8B8              8u
#define NV10_3D_RT_FORMAT_COLOR_B8                        9u
#define NV10_3D_RT_FORMAT_COLOR_Y16                       0xau

/* Methods of the Direct3D classes 54h (TEXTURED_TRIANGLE) and 55h (MULTITEX_TRIANGLE). Both bind their textures'
   DMA objects with NV4_GRAPH_DMA_A and NV4_GRAPH_DMA_B, and their 3D surfaces with NV4_TTRI_SURFACES. */
#define NV4_TTRI_SURFACES          0x18cu
#define NV4_D3D_STATE              0x300u /* the first state method of either: those up to the vertices */
#define NV4_TTRI_COLORKEY          0x300u
#define NV4_TTRI_OFFSET            0x304u
#define NV4_TTRI_FORMAT            0x308u
#define NV4_TTRI_FILTER            0x30cu
#define NV4_TTRI_BLEND             0x310u
#define NV4_TTRI_CONTROL           0x314u
#define NV4_TTRI_FOGCOLOR          0x318u
#define NV4_TTRI_TLVERTEX          0x400u /* 16, 20h bytes each */
#define NV4_TTRI_DRAWPRIMITIVE     0x600u /* 64 */
#define NV4_TTRI_DRAWPRIMITIVE_END 0x700u
#define NV4_MTRI_OFFSET0           0x308u
#define NV4_MTRI_OFFSET1           0x30cu
#define NV4_MTRI_FORMAT0           0x310u
#define NV4_MTRI_FORMAT1           0x314u
#define NV4_MTRI_FILTER0           0x318u
#define NV4_MTRI_FILTER1           0x31cu
#define NV4_MTRI_COMBINE_ALPHA0    0x320u
#define NV4_MTRI_COMBINE_COLOR0    0x324u
#define NV4_MTRI_COMBINE_ALPHA1    0x32cu
#define NV4_MTRI_COMBINE_COLOR1    0x330u
#define NV4_MTRI_COMBINE_FACTOR    0x334u
#define NV4_MTRI_BLEND             0x338u
#define NV4_MTRI_CONTROL0          0x33cu
#define NV4_MTRI_CONTROL1          0x340u /* the stencil test */
#define NV4_MTRI_CONTROL2          0x344u /* the stencil operations */
#define NV4_MTRI_FOGCOLOR          0x348u
#define NV4_MTRI_TLMTVERTEX        0x400u /* 8, 28h bytes each */
#define NV4_MTRI_DRAWPRIMITIVE     0x540u /* 48 */
#define NV4_MTRI_DRAWPRIMITIVE_END 0x600u

/* Methods of NV3's Direct3D class (envytools' NV3_D3D; RAMHT class 17h) */
#define NV3_D3D_TEXTURE_OFFSET 0x304u
#define NV3_D3D_TEXTURE_FORMAT 0x308u
#define NV3_D3D_FILTER         0x30cu
#define NV3_D3D_FOG_COLOR      0x310u
#define NV3_D3D_CONFIG         0x314u
#define NV3_D3D_ALPHA          0x318u
#define NV3_D3D_TLVERTEX       0x1000u /* 128, 20h bytes each, of these words: */

enum {
    NV3_D3D_TLVERTEX_SPECULAR = 0x00, /* the fog and the triangles' vertex indices */
    NV3_D3D_TLVERTEX_COLOR    = 0x04,
    NV3_D3D_TLVERTEX_SX       = 0x08,
    NV3_D3D_TLVERTEX_SY       = 0x0c,
    NV3_D3D_TLVERTEX_SZ       = 0x10,
    NV3_D3D_TLVERTEX_RHW      = 0x14,
    NV3_D3D_TLVERTEX_TU       = 0x18,
    NV3_D3D_TLVERTEX_TV       = 0x1c
};

/* A Direct3D texture: the OFFSET, FORMAT and FILTER methods. */
typedef struct {
    uint32_t offset, format, filter;
} nv4_texture_state_t;

/* The Direct3D state classes 54h and 55h draw with, in their methods' words: what nv_d3d_translate takes. On the TNT
   and TNT2 nv4_d3d_view gathers it from PGRAPH's registers, and a draw of 48h sets `d3d0`: its texture blend is the
   class's, not BLEND's. On the GeForce 256 family the legacy classes' colour comes from the register combiners their
   methods set (`combiner`, enabled), fog and specular included, in place of the texture function and the combine
   words. */
typedef struct {
    nv4_texture_state_t texture[2];
    uint32_t            key, blend, control, fog;
    uint32_t            combine_alpha[2], combine_color[2], combine_constant;
    uint32_t            stencil_func, stencil_operation;
    nv10_combiner_t     combiner;
    uint32_t            d3d0;
} nv4_triangle_state_t;

/* The TNT and TNT2's Direct3D registers, which classes 54h, 55h and 48h write and the resource managers save and
   load with a channel (envytools' hwtest pgraph_state.cc, pgraph_d3d56_regs; 6.50's nvHalGrLoadChannelContext_NV04):
   the combiners (400590h-40059Ch), the textures' FORMAT and FILTER (4005A8h-4005B4h), the vertex the TLV methods
   fill (4005C0h-4005E0h), CONFIG, STENCIL_FUNC, STENCIL_OP and BLEND (400818h-400824h), and the vertex RAM's U, V and
   RHW (400D00h-400DBCh). The texture offsets, colour key and combine factor are MISC32_0-3, the fog colour MISC24_0,
   CONFIG's pixel centre DVD_FORMAT bit 0, and a vertex's X, Y, colours and Z the XY vertex RAM.

   Of the shared registers the 3D engine keeps a copy (`copy`, by nv4_d3d_copy_t): the 2D and DVD methods and a
   volatile reset change the register and leave the copy, a 3D method or an MMIO write (a resource manager's load)
   sets both. NVIDIA's Direct3D drivers send these words only when they change, with 53h and 2D methods on other
   subchannels between draws (nvSetDx6MultiTextureState, XP 29.57), so the draw cannot take the register. */
typedef enum {
    NV4_D3D_MISC32_0,
    NV4_D3D_MISC32_1,
    NV4_D3D_MISC32_2,
    NV4_D3D_MISC32_3,
    NV4_D3D_MISC24_0,
    NV4_D3D_DVD_FORMAT,
    NV4_D3D_COPIES
} nv4_d3d_copy_t;

typedef struct {
    uint32_t rc_alpha[2], rc_color[2];
    uint32_t tex_format[2], tex_filter[2];
    uint32_t tlv_xy, tlv_uv[2][2], tlv_z, tlv_color, tlv_fog_tri_col1, tlv_rhw;
    uint32_t config, stencil_func, stencil_op, blend;
    uint32_t vtx_u[16], vtx_v[16], vtx_m[16];
    uint32_t copy[NV4_D3D_COPIES];
} nv4_d3d_registers_t;

/* Where a 3D draw goes: the color and depth surfaces, clipped, and where each texture's texels are. */
typedef struct {
    uint32_t color_offset, color_pitch, depth_offset, depth_pitch;
    uint32_t color_format, depth_bits;
    int      swizzled; /* both surfaces 2^log2_width x 2^log2_height pixels in Morton order, not in rows */
    unsigned log2_width, log2_height;
    uint32_t texture_offset[2], texture_bytes[2];
    uint16_t texture_dma[2];
    int      dma_textures; /* DMA objects outside VRAM's linear map may hold its textures */
    int      multitexture;
    int      left, top, right, bottom;
} nv4_triangle_target_t;

/* Points a gfx3d state's color and depth buffers at a target's surfaces, and its clip at the target's. */
static inline void
nv_target_buffers(const nv4_triangle_target_t *target, gfx3d_state_t *st)
{
    gfx3d_buffer_t *buffers[2] = { &st->color_buffer, &st->depth_buffer };
    for (unsigned i = 0; i < 2; i++) {
        buffers[i]->offset      = i ? target->depth_offset : target->color_offset;
        buffers[i]->pitch       = i ? target->depth_pitch : target->color_pitch;
        buffers[i]->layout      = target->swizzled ? GFX3D_LAYOUT_COMPACT_MORTON : GFX3D_LAYOUT_ROWS;
        buffers[i]->log2_width  = target->log2_width;
        buffers[i]->log2_height = target->log2_height;
    }
    st->clip_left   = target->left;
    st->clip_top    = target->top;
    st->clip_right  = target->right;
    st->clip_bottom = target->bottom;
}

/* The gfx3d format a 3D color surface of PGRAPH SURF_FORMAT `format` draws as, and in `kept` the bits of a pixel no
   gfx3d format stores, which a draw keeps: the top byte of X1A7R8G8B8, an X bit above a 7-bit alpha. Both zeta
   layouts of a format draw alike. Y8 and Y16, Celsius RT_FORMAT's B8 and its code 0Ah, draw as a byte of blue and as
   green and blue bytes. Returns 0 for a format no 3D class draws to. */
static inline int
nv_target_color_format(unsigned format, gfx3d_format_t *color, uint32_t *kept)
{
    *kept = 0;
    switch (format) {
        case NV4_PGRAPH_SURF_FORMAT_Y8:
            *color = GFX3D_FMT_B8;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_Y16:
            *color = GFX3D_FMT_G8B8;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_Z1R5G5B5:
        case NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_X1R5G5B5:
            *color = GFX3D_FMT_XRGB1555;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_R5G6B5:
            *color = GFX3D_FMT_RGB565;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_Z8R8G8B8:
        case NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_X8R8G8B8:
            *color = GFX3D_FMT_XRGB8888;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_A8R8G8B8:
            *color = GFX3D_FMT_ARGB8888;
            return 1;
        case NV4_PGRAPH_SURF_FORMAT_X1A7R8G8B8_Z1A7R8G8B8:
        case NV4_PGRAPH_SURF_FORMAT_X1A7R8G8B8_X1A7R8G8B8:
            *color = GFX3D_FMT_XRGB8888;
            *kept  = 0xff000000;
            return 1;
        default:
            return 0;
    }
}

/* The bytes of a pixel of a 3D color surface of SURF_FORMAT `format`: 1 to 4, 4 for a format no 3D class draws to. */
static inline unsigned
nv_target_pixel_bytes(unsigned format)
{
    gfx3d_format_t color;
    uint32_t       kept;
    return nv_target_color_format(format, &color, &kept) ? gfx3d_bytes_per_pixel(color) : 4;
}

/* The bytes of a zeta pixel beside a 3D color surface of SURF_FORMAT `format`: Z16 beside the 16-bit formats, else
   Z24S8, which NV10 and NV15 take as they take the depth precision, from the color format. */
static inline unsigned
nv_target_zeta_bytes(unsigned format)
{
    return nv_target_pixel_bytes(format) == 2 ? 2 : 4;
}

/* Keys a texture on `raw`, a texel as its format stores it (54h COLOR_KEY_VALUE, Celsius TEX_COLOR_KEY), or under
   key_color a paletted texel's A8R8G8B8 palette colour, which nothing past the texel's bytes matches: a keyed texel
   reads as 0, and a pixel whose texels all are is not drawn. */
static inline void
nv_texture_key(gfx3d_texture_t *texture, uint32_t raw)
{
    gfx3d_texel_key_t   *key    = &texture->key[0];
    const gfx3d_format_t format = texture->key_color ? GFX3D_FMT_ARGB8888 : texture->format;
    const unsigned       bytes  = gfx3d_bytes_per_pixel(format);
    key->func                   = bytes < 4 && (raw >> (8 * bytes)) ? GFX3D_CMP_NEVER : GFX3D_CMP_EQUAL;
    key->key                    = gfx3d_unpack_color(format, raw, NULL);
}

/* Cylindrical wrap (D3DRS_WRAPn) of a primitive's texture coordinates on unit `unit`, `axes` bit 0 for s and bit 1
   for t: a wrapped coordinate takes the short way round between vertices, each vertex after the first moving by whole
   maps to within half a map of the first's. The legacy classes' FORMAT bits 27 and 31 and Celsius TEX_FORMAT's. */
static inline void
nv_texture_cylindrical(gfx3d_attr_t *const attr[], unsigned count, unsigned unit, unsigned axes)
{
    for (unsigned axis = 0; axis < 2; axis++) {
        if (!(axes & (1u << axis)))
            continue;
        const float first = axis ? attr[0]->tex[unit].t : attr[0]->tex[unit].s;
        for (unsigned v = 1; v < count; v++) {
            float *coord = axis ? &attr[v]->tex[unit].t : &attr[v]->tex[unit].s;
            *coord -= roundf(*coord - first);
        }
    }
}

/* A Celsius vertex as the class receives it: IEEE floats, and colors as A8B8G8R8. */
typedef struct {
    uint32_t position[4], normal[3];
    uint32_t color, secondary, texture[2][4], weight, fog;
    uint32_t edge; /* EDGEFLAG bit 0: LINE and POINT polygon modes draw the edge from this vertex to the next */
} nv10_celsius_vertex_t;

typedef struct {
    uint32_t ambient[3], diffuse[3], specular[3], half_vector[3], direction[3];
    uint32_t position[3];
    uint32_t local_range;
    uint32_t spot[3], spot_direction[4]; /* a spot light's power curve words and direction */
} nv10_celsius_light_t;

typedef struct {
    uint32_t offset, palette, format, control_a, control_b, control_c, size, filter;
    uint32_t color_key; /* TEX_COLOR_KEY, 2ACh-2B0h */
} nv10_celsius_texture_t;

enum { NV10_CELSIUS_VERTEX_SPECULAR   = 1 << 0,
       NV10_CELSIUS_SEPARATE_SPECULAR = 1 << 1,
       NV10_CELSIUS_LOCAL_VIEWER      = 1 << 16 }; /* LIGHT_MODEL */
enum { NV10_CELSIUS_POINT_PARAMETERS_ENABLE = 1 << 0,
       NV10_CELSIUS_LINE_SMOOTH_ENABLE      = 1 << 2,
       NV10_CELSIUS_POLYGON_SMOOTH_ENABLE   = 1 << 3,
       NV10_CELSIUS_VERTEX_WEIGHT_ENABLE    = 1 << 4,
       NV10_CELSIUS_STENCIL_ENABLE          = 1 << 5,
       NV10_CELSIUS_OFFSET_POINT_ENABLE     = 1 << 6,
       NV10_CELSIUS_OFFSET_LINE_ENABLE      = 1 << 7,
       NV10_CELSIUS_OFFSET_FILL_ENABLE      = 1 << 8,
       NV10_CELSIUS_TEXTURE_KEY_KILL        = 3 };
enum { NV10_CELSIUS_BLEND_ADD       = 2,
       NV10_CELSIUS_BLEND_ENABLE    = 1 << 3,
       NV15_CELSIUS_LOGIC_OP_SHIFT  = 12,
       NV15_CELSIUS_LOGIC_OP_ENABLE = 1 << 16 };
enum { NV10_CELSIUS_CONFIG_W_BUFFER = 1 << 16 }; /* CONFIG, 290h: CONFIG_A bit 23, 54h CONTROL's Z_PERSPECTIVE_ENABLE */

/* The Celsius state that transforms, lights and draws a primitive. */
typedef struct {
    uint32_t               projection[16], viewport_translate[4], tl_mode;
    uint32_t               inverse_modelview[2][16], modelview[2][16];
    uint32_t               lighting, light_model, color_material, normalize, lights;
    uint32_t               scene_ambient[3], material_factor[4], shininess[6];
    uint32_t               light_range_scale;
    uint32_t               distant_eye[3];
    uint32_t               eye_position[4];
    uint32_t               xf_constant[3][4]; /* transform rows 35h-37h: reflection and sphere map constants, 36h Z the fog's */
    uint32_t               weight_base[4];    /* transform row 3Ah: k of vertex weighting */
    uint32_t               secondary_base[3]; /* light row 2Ch: the unlit secondary colour, X the point size offset */
    uint32_t               point_parameter[8];
    nv10_celsius_light_t   light[8];
    uint32_t               color_mask, shade_model, provoking_vertex;
    uint32_t               alpha_enable, alpha_func, alpha_ref;
    uint32_t               depth_enable, depth_func, depth_write;
    uint32_t               config; /* CONFIG, 290h */
    uint32_t               cull_enable, cull_face, front_face;
    uint32_t               blend, blend_color, dither;
    uint32_t               fog_mode, fog_source, fog_enable, fog_color, fog_coeff[3], fog_plane[4];
    uint32_t               depth_range[2], raster_enables;
    uint32_t               bypass_offset_e; /* XF mode A bit 29 (400F40h): bypass offsets by transform row 0Eh, not 0Dh */
    uint32_t               stencil[7], polygon_offset[2], polygon_mode[2], line_width, point_size, specular;
    uint32_t               texgen_mode[2][4], texgen_coeff[2][16];
    uint32_t               texture_matrix_enable[2], texture_matrix[2][16];
    nv10_celsius_texture_t texture[2];
    nv10_combiner_t        combiner;
} nv10_celsius_raster_t;

/* How Celsius vertices reach the window of a draw. */
typedef struct {
    int32_t clip[4];            /* the target's left, top, right and bottom, right and bottom past it */
    float   depth_max;          /* the largest depth: 65535, or 16777215 */
    float   texture_size[2][2]; /* each unit's s and t divided by it: a rectangular texture's power of two, else 1 */
    int     cube[2];            /* each unit's coordinates are a cube map's direction (s, t, r) */
} nv10_celsius_window_t;

/* A triangle clipped by the four target planes and the two of the depth range is a fan of up to nine vertices. */
#define NV10_CELSIUS_TRIANGLES 7

enum {
    NV10_CELSIUS_NOTHING,
    NV10_CELSIUS_POINT,
    NV10_CELSIUS_LINE,
    NV10_CELSIUS_TRIANGLE
};

/* A primitive in window coordinates: what it reached the window as, and the points, lines or triangles of it left
   to draw, a triangle in a LINE or POINT polygon mode as up to three lines or points. Point i's vertex is
   vertex[i][0], line i's vertex[i][0] and vertex[i][1]. */
typedef struct {
    unsigned       kind;       /* NV10_CELSIUS_* */
    unsigned       count;      /* points, lines or triangles to draw */
    int32_t        depth_bias; /* its polygon offset, as gfx3d_state_t has it */
    float          depth_slope_bias;
    float          depth_slope;                  /* an outline's: its polygon's depth step (gfx3d_depth_slope_of) */
    float          size[NV10_CELSIUS_TRIANGLES]; /* point i's size or line i's width, in pixels */
    gfx3d_vertex_t vertex[NV10_CELSIUS_TRIANGLES][3];
} nv10_celsius_primitive_t;

/* vid_nv_celsius_xf.c */
int nv10_celsius_transform(const nv10_celsius_raster_t *state, const nv10_celsius_window_t *window,
                           const nv10_celsius_vertex_t *vertices, unsigned count, nv10_celsius_primitive_t *out);

#endif
