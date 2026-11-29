/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the Vulkan backend.
 *
 *          Video memory is authoritative at creation and after each
 *          synchronize. Draws go to GPU copies of the clip region of
 *          their colour target and of their depth region, uploaded on
 *          first use. A synchronize writes back what was drawn and keeps
 *          the copies; a later draw compares video memory with a snapshot
 *          and uploads the rows that changed. The fragment shader follows
 *          gfx3d_shade_span in integer arithmetic.
 *
 *          A second colour attachment records which bytes of each pixel
 *          a draw wrote, so that write-back keeps what the write mask
 *          left. Without blending the shader rounds its colour to the
 *          target format, so the copy holds what video memory will; a
 *          copy that was blended into is dropped at write-back instead,
 *          and uploaded anew from video memory by its next draw.
 *
 *          Textures are decoded on the CPU by gfx3d_fetch_texel into
 *          pages that draws with different textures share, and filtered
 *          in the shader as gfx3d_sample_texture does. A decoded texture
 *          is checked against its texel memory once per epoch, unless
 *          its memory_id names its texels.
 *
 *          Approximate: blending is fixed function at 8 bits a channel,
 *          dithering comes before the blend, and 32-bit depth keeps 24
 *          bits. Draws that read what they write go to the software
 *          rasterizer.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "gfx3d_internal.h"
#include "gfx3d_atlas.h"
#include "gfx3d_shader.h"
#include "gfx3d_vk.h"
#include "gfx3d_vk_spv.h"

#define VK_MAX_SURFACES     32
#define VK_MAX_PIPELINES    64
#define VK_MAX_FRAMEBUFFERS 64
#define VK_VERTEX_FLOATS    25 /* x y z, r g b a, specular r g b, fog, each stage's s t w, each stage's texture */
#define VK_BATCH_FLOATS     (3 * 8192 * VK_VERTEX_FLOATS)
#define VK_VERTEX_RING      ((VkDeviceSize) 8 << 20)
#define VK_UNIFORM_RING     ((VkDeviceSize) 1 << 20)
#define VK_STAGING_RING     ((VkDeviceSize) 32 << 20)
#define VK_COLOR_FORMAT     VK_FORMAT_R8G8B8A8_UNORM
#define VK_DEPTH_FORMAT     VK_FORMAT_D32_SFLOAT
#define VK_TEXTURE_FORMAT   VK_FORMAT_R16G16B16A16_UINT
#define VK_TEXEL_BYTES      8
#define VK_PAGE_LOG2        11
#define VK_MAX_PAGES        16
#define VK_TEXTURE_BUDGET   ((size_t) 256 << 20) /* page bytes textures keep across synchronizes */
#define VK_KEY_WORDS        (10 + 2 * GFX3D_MAX_LEVELS)

/* The shaders take the codes of gfx3d.h. */
#define VK_SAME(a, b) _Static_assert((int) (a) == (int) (b), #a " must equal " #b)
VK_SAME(SH_MASK_CUT, GFX3D_TEXEL_ALPHA_CUT);
VK_SAME(SH_MASK_EDGE, GFX3D_TEXEL_ALPHA_EDGE);
VK_SAME(SH_MASK_MSB, GFX3D_TEXEL_ALPHA_MSB);
VK_SAME(SH_ALPHA_TEXEL, GFX3D_ALPHA_TEXEL);
VK_SAME(SH_ALPHA_DIFFUSE, GFX3D_ALPHA_DIFFUSE);
VK_SAME(SH_FILTER_NEAREST, GFX3D_FILTER_NEAREST);
VK_SAME(SH_FILTER_DISCARD, GFX3D_FILTER_DISCARD);
VK_SAME(SH_MIP_NONE, GFX3D_MIP_NONE);
VK_SAME(SH_MIP_NEAREST, GFX3D_MIP_NEAREST);
VK_SAME(SH_MIP_FLOOR, GFX3D_MIP_FLOOR);
VK_SAME(SH_WRAP_MIRROR, GFX3D_WRAP_MIRROR);
VK_SAME(SH_WRAP_CLAMP, GFX3D_WRAP_CLAMP);
VK_SAME(SH_CMP_NEVER, GFX3D_CMP_NEVER);
VK_SAME(SH_CMP_LESS, GFX3D_CMP_LESS);
VK_SAME(SH_CMP_EQUAL, GFX3D_CMP_EQUAL);
VK_SAME(SH_CMP_LESS_EQUAL, GFX3D_CMP_LESS_EQUAL);
VK_SAME(SH_CMP_GREATER, GFX3D_CMP_GREATER);
VK_SAME(SH_CMP_NOT_EQUAL, GFX3D_CMP_NOT_EQUAL);
VK_SAME(SH_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER_EQUAL);
VK_SAME(SH_SOURCE_ZERO, GFX3D_SOURCE_ZERO);
VK_SAME(SH_SOURCE_ITERATED, GFX3D_SOURCE_ITERATED);
VK_SAME(SH_SOURCE_COLOR0, GFX3D_SOURCE_COLOR0);
VK_SAME(SH_SOURCE_COLOR1, GFX3D_SOURCE_COLOR1);
VK_SAME(SH_SOURCE_TEXEL, GFX3D_SOURCE_TEXEL);
VK_SAME(SH_SOURCE_NEXT_STAGE, GFX3D_SOURCE_NEXT_STAGE);
VK_SAME(SH_SOURCE_TEXTURE, GFX3D_SOURCE_TEXTURE);
VK_SAME(SH_SOURCE_DEPTH, GFX3D_SOURCE_DEPTH);
VK_SAME(SH_SOURCE_SELECTED, GFX3D_SOURCE_SELECTED);
VK_SAME(SH_FACTOR_ZERO, GFX3D_FACTOR_ZERO);
VK_SAME(SH_FACTOR_LOCAL, GFX3D_FACTOR_LOCAL);
VK_SAME(SH_FACTOR_OTHER_ALPHA, GFX3D_FACTOR_OTHER_ALPHA);
VK_SAME(SH_FACTOR_LOCAL_ALPHA, GFX3D_FACTOR_LOCAL_ALPHA);
VK_SAME(SH_FACTOR_TEXTURE_ALPHA, GFX3D_FACTOR_TEXTURE_ALPHA);
VK_SAME(SH_FACTOR_TEXTURE, GFX3D_FACTOR_TEXTURE);
VK_SAME(SH_FACTOR_LOD_FRACTION, GFX3D_FACTOR_LOD_FRACTION);
VK_SAME(SH_ADD_NONE, GFX3D_ADD_NONE);
VK_SAME(SH_ADD_LOCAL, GFX3D_ADD_LOCAL);
VK_SAME(SH_ADD_LOCAL_ALPHA, GFX3D_ADD_LOCAL_ALPHA);
VK_SAME(SH_PRODUCT_ROUND, GFX3D_PRODUCT_ROUND);
VK_SAME(SH_PRODUCT_SHIFT, GFX3D_PRODUCT_SHIFT);
VK_SAME(SH_FLIP_NEVER, GFX3D_FLIP_NEVER);
VK_SAME(SH_FLIP_ODD, GFX3D_FLIP_ODD);
VK_SAME(SH_FLIP_EVEN, GFX3D_FLIP_EVEN);
VK_SAME(SH_MAX_TEXTURES, GFX3D_MAX_TEXTURES);
VK_SAME(SH_MAX_PAGES, VK_MAX_PAGES);

typedef struct rect_t {
    int left, top, right, bottom; /* right and bottom exclusive */
} rect_t;

/* Bytes [begin, end) of memory; addresses may lie beyond it. */
typedef struct span_t {
    uint64_t begin, end;
} span_t;

/* A GPU copy of part of a colour target or a depth buffer. */
typedef struct surface_t {
    int              in_use;
    int              is_depth;
    gfx3d_buffer_t   buffer;
    unsigned int     bytes;  /* per pixel */
    gfx3d_format_t   format; /* colour */
    unsigned int     bits;   /* depth */
    rect_t           valid;  /* region the copy holds; empty when video memory holds the only copy */
    int              width, height;
    int              dirty;      /* drawn since video memory last matched */
    int              blended;    /* blended into since the upload: the copy holds what memory will not */
    uint32_t         write_mask; /* every colour write mask drawn with since the upload */
    unsigned int     used;       /* epoch of the last use */
    unsigned int     checked;    /* epoch at which video memory matched the snapshot */
    uint8_t         *snapshot;   /* video memory under valid, row after row, when it last matched */
    size_t           snapshot_size;
    gfx3d_vk_image_t image;
    gfx3d_vk_image_t written; /* colour: r g b a set where byte 0 1 2 3 of the pixel was written */
} surface_t;

typedef struct framebuffer_t {
    const surface_t *color;
    const surface_t *depth; /* NULL: none */
    VkFramebuffer    framebuffer;
} framebuffer_t;

/* Fixed-function state a pipeline bakes in. */
typedef struct pipeline_key_t {
    uint8_t has_depth, depth_test, depth_func, depth_write;
    uint8_t blend, src_color, dst_color, src_alpha, dst_alpha;
    uint8_t color_mask, written_mask;
} pipeline_key_t;

typedef struct pipeline_t {
    pipeline_key_t key;
    VkPipeline     pipeline;
} pipeline_t;

/* The Draw block of gfx3d_draw.glsl, std140. */
typedef struct vk_draw_t {
    int32_t  target_bits[4];
    int32_t  dither_bits[4];
    int32_t  fog_color[4];
    int32_t  sampling[GFX3D_MAX_TEXTURES][4];
    int32_t  stage_mode[GFX3D_MAX_TEXTURES][4];
    float    stage_lod[GFX3D_MAX_TEXTURES][4];
    int32_t  units_rgb[4];
    int32_t  units_alpha[4];
    int32_t  flips[4];
    uint32_t colors[4];
    int32_t  pages[4];
    float    size[2];
    int32_t  target_mix, gouraud, textures, product, alpha_mask, diffuse_texel;
    int32_t  specular, fog, alpha_test, alpha_func, alpha_ref, alpha_test_input, alpha_out, dither, round_half, quantize;
    float    depth_scale, depth_unit;
    int32_t  depth_max;
} vk_draw_t;

/* How the GPU writes the destination's alpha: the alpha blend factors and the shader's alpha. */
typedef struct alpha_write_t {
    VkBlendFactor src, dst;
    int           shader;
} alpha_write_t;

/* An image that decoded textures share. */
typedef struct page_t {
    gfx3d_vk_image_t image; /* kept while empty, until the next settle */
    gfx3d_atlas_t    atlas;
    unsigned int     log2_size;
    int              entries;
} page_t;

/* A texture decoded into a page: level 0 at the top of its block, each level below the one before. */
typedef struct texture_t {
    uint64_t      key[VK_KEY_WORDS];
    uint64_t      hash;
    page_t       *page;
    gfx3d_block_t block;
    uint8_t      *bytes; /* the texel memory inside the memory when last decoded */
    size_t        size;
    uint32_t      palette[256];
    unsigned int  validated; /* epoch */
    unsigned int  used;
} texture_t;

typedef struct setup_t {
    surface_t *color;
    surface_t *depth;
    texture_t *texture[GFX3D_MAX_TEXTURES];         /* those of the stages that sample */
    float      texture_attr[GFX3D_MAX_TEXTURES][4]; /* the texture vertex attribute of each stage */
    rect_t     clip;
    span_t     color_span, depth_span; /* video memory the draws write */
} setup_t;

typedef struct vulkan_t {
    gfx3d_memory_t mem;
    gfx3d_vk_t     vk;
    int            max_size;

    VkRenderPass          pass[3]; /* colour, colour and depth, depth */
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout      layout;
    VkDescriptorPool      descriptors;
    VkDescriptorSet       set;
    VkShaderModule        vert, frag;
    VkSampler             sampler;
    gfx3d_vk_image_t      no_texture;
    pipeline_t            pipelines[VK_MAX_PIPELINES];
    int                   npipelines;
    framebuffer_t         framebuffers[VK_MAX_FRAMEBUFFERS];
    int                   nframebuffers;

    VkCommandBuffer      cmd;
    VkFence              fence;
    int                  recording;
    const framebuffer_t *in_pass; /* the render pass begun on it, or NULL */

    gfx3d_vk_buffer_t vertices, uniforms, staging, readback;
    VkDeviceSize      vertices_used, uniforms_used, staging_used;
    VkDeviceSize      uniform_align;

    surface_t surfaces[VK_MAX_SURFACES];

    page_t           pages[VK_MAX_PAGES];
    const texture_t *taken[GFX3D_MAX_TEXTURES]; /* by the draw being begun, which eviction leaves */
    texture_t      **textures;
    int         ntextures, textures_capacity;
    size_t      texture_bytes; /* of the pages, in the blocks textures take */

    unsigned int  epoch; /* advances whenever video memory may change */
    int           live;  /* the GPU holds copies of video memory */
    int           batch; /* batch_state and setup describe the vertices */
    gfx3d_state_t batch_state;
    setup_t       setup;
    float        *batch_vertices;
    size_t        batch_floats;

    gfx3d_transfers_t transfers;
} vulkan_t;

/* ---- Rectangles and spans ---- */

static int
rect_empty(const rect_t *r)
{
    return (r->right <= r->left) || (r->bottom <= r->top);
}

static int
rect_contains(const rect_t *a, const rect_t *b)
{
    return (b->left >= a->left) && (b->top >= a->top) && (b->right <= a->right) && (b->bottom <= a->bottom);
}

static rect_t
rect_union(const rect_t *a, const rect_t *b)
{
    rect_t u;

    u.left   = (a->left < b->left) ? a->left : b->left;
    u.top    = (a->top < b->top) ? a->top : b->top;
    u.right  = (a->right > b->right) ? a->right : b->right;
    u.bottom = (a->bottom > b->bottom) ? a->bottom : b->bottom;
    return u;
}

static int
span_overlaps(const span_t *a, const span_t *b)
{
    return (a->begin < b->end) && (b->begin < a->end);
}

/* Bytes the rows of a rectangle cover in a buffer: for a tiled one, the bands of tiles they cross. */
static span_t
span_of(const gfx3d_buffer_t *b, unsigned int bytes, const rect_t *r)
{
    span_t s = { 0, 0 };

    if (rect_empty(r))
        return s;
    if (b->tiled) {
        s.begin = b->offset + ((uint64_t) r->top >> b->log2_tile_height) * b->pitch;
        s.end   = b->offset + (((uint64_t) (r->bottom - 1) >> b->log2_tile_height) + 1) * b->pitch;
        return s;
    }
    s.begin = b->offset + (uint64_t) r->top * b->pitch + (uint64_t) r->left * bytes;
    s.end   = b->offset + (uint64_t) (r->bottom - 1) * b->pitch + (uint64_t) r->right * bytes;
    return s;
}

static span_t
surface_span(const surface_t *s, const rect_t *r)
{
    return span_of(&s->buffer, s->bytes, r);
}

static int
next_pow2(int v)
{
    int p = 1;

    while (p < v)
        p <<= 1;
    return p;
}

/* ---- Formats ---- */

/* How a colour target format keeps colour, as gfx3d_unpack_color(gfx3d_pack_color(c)) sees it: red, green, blue
   and alpha widths, 0 for a channel that reads as 255. */
static int
target_layout(gfx3d_format_t format, int bits[4])
{
    static const struct {
        gfx3d_format_t format;
        int            mix;
        int            bits[4];
    } layouts[] = {
        { GFX3D_FMT_RGB332,   SH_MIX_CHANNELS,  { 3, 3, 2, 0 } },
        { GFX3D_FMT_ARGB1555, SH_MIX_CHANNELS,  { 5, 5, 5, 1 } },
        { GFX3D_FMT_XRGB1555, SH_MIX_CHANNELS,  { 5, 5, 5, 0 } },
        { GFX3D_FMT_RGB565,   SH_MIX_CHANNELS,  { 5, 6, 5, 0 } },
        { GFX3D_FMT_ARGB4444, SH_MIX_CHANNELS,  { 4, 4, 4, 4 } },
        { GFX3D_FMT_RGB888,   SH_MIX_CHANNELS,  { 8, 8, 8, 0 } },
        { GFX3D_FMT_XRGB8888, SH_MIX_CHANNELS,  { 8, 8, 8, 0 } },
        { GFX3D_FMT_ARGB8888, SH_MIX_CHANNELS,  { 8, 8, 8, 8 } },
        { GFX3D_FMT_AI44,     SH_MIX_INTENSITY, { 4, 4, 4, 4 } },
        { GFX3D_FMT_A8,       SH_MIX_CHANNELS,  { 0, 0, 0, 8 } },
        { GFX3D_FMT_Y8,       SH_MIX_LUMA,      { 8, 8, 8, 0 } }
    };

    for (size_t i = 0; i < (sizeof(layouts) / sizeof(layouts[0])); i++)
        if (layouts[i].format == format) {
            memcpy(bits, layouts[i].bits, sizeof(layouts[i].bits));
            return layouts[i].mix;
        }
    memset(bits, 0, 4 * sizeof(int)); /* CI8 packs every colour to 0 */
    return SH_MIX_CHANNELS;
}

/* Packed bits that channel i (red, green, blue, alpha) of a target ends up in. */
static uint32_t
packed_bits(gfx3d_format_t format, int mix, unsigned int i)
{
    static const uint32_t channel[4] = { 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000 };
    uint32_t              source     = channel[i];

    if ((i < 3) && (mix == SH_MIX_LUMA))
        source = 0x00ffffff;
    else if ((i < 3) && (mix == SH_MIX_INTENSITY))
        source = channel[0];
    return gfx3d_pack_color(format, source);
}

/* Depth as the GPU holds it: z * 2^-bits, exact up to 24 bits. */
static inline float
to_depth(uint32_t z, float unit)
{
    return (float) z * unit;
}

/* scale is 2^bits; both ways exact up to 24 bits */
static inline uint32_t
from_depth(float d, float scale, uint32_t zmax)
{
    const float z = d * scale + 0.5f;

    return (z <= 0.0f) ? 0 : ((z >= (float) zmax) ? zmax : (uint32_t) z);
}

static uint32_t
depth_max(unsigned int bits)
{
    return (bits >= 32) ? 0xffffffff : ((1u << bits) - 1);
}

static VkCompareOp
vk_compare(gfx3d_compare_t func)
{
    switch (func) {
        case GFX3D_CMP_NEVER:
            return VK_COMPARE_OP_NEVER;
        case GFX3D_CMP_LESS:
            return VK_COMPARE_OP_LESS;
        case GFX3D_CMP_EQUAL:
            return VK_COMPARE_OP_EQUAL;
        case GFX3D_CMP_LESS_EQUAL:
            return VK_COMPARE_OP_LESS_OR_EQUAL;
        case GFX3D_CMP_GREATER:
            return VK_COMPARE_OP_GREATER;
        case GFX3D_CMP_NOT_EQUAL:
            return VK_COMPARE_OP_NOT_EQUAL;
        case GFX3D_CMP_GREATER_EQUAL:
            return VK_COMPARE_OP_GREATER_OR_EQUAL;
        default:
            return VK_COMPARE_OP_ALWAYS;
    }
}

static VkBlendFactor
vk_blend_factor(gfx3d_blend_t f)
{
    switch (f) {
        case GFX3D_BLEND_ZERO:
            return VK_BLEND_FACTOR_ZERO;
        case GFX3D_BLEND_SRC_COLOR:
            return VK_BLEND_FACTOR_SRC_COLOR;
        case GFX3D_BLEND_INV_SRC_COLOR:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case GFX3D_BLEND_SRC_ALPHA:
            return VK_BLEND_FACTOR_SRC_ALPHA;
        case GFX3D_BLEND_INV_SRC_ALPHA:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case GFX3D_BLEND_DST_ALPHA:
            return VK_BLEND_FACTOR_DST_ALPHA;
        case GFX3D_BLEND_INV_DST_ALPHA:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case GFX3D_BLEND_DST_COLOR:
            return VK_BLEND_FACTOR_DST_COLOR;
        case GFX3D_BLEND_INV_DST_COLOR:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case GFX3D_BLEND_SRC_ALPHA_SATURATE:
            return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        default:
            return VK_BLEND_FACTOR_ONE;
    }
}

static int
uses_source_alpha(gfx3d_blend_t f)
{
    return (f == GFX3D_BLEND_SRC_ALPHA) || (f == GFX3D_BLEND_INV_SRC_ALPHA) || (f == GFX3D_BLEND_SRC_ALPHA_SATURATE);
}

/* How the GPU writes the destination's alpha; 0 when the shader would have to change an alpha the colour blend
   still needs. */
static int
alpha_write_of(const gfx3d_state_t *st, alpha_write_t *w)
{
    const int needed = st->blend && (uses_source_alpha(st->blend_src) || uses_source_alpha(st->blend_dst));

    w->src    = VK_BLEND_FACTOR_ONE;
    w->dst    = VK_BLEND_FACTOR_ZERO;
    w->shader = SH_ALPHA_OUT_KEEP;
    switch (st->dest_alpha) {
        case GFX3D_DEST_ALPHA_RESULT:
            if (st->blend) {
                w->src = vk_blend_factor(st->blend_src);
                w->dst = vk_blend_factor(st->blend_dst);
            }
            return 1;
        case GFX3D_DEST_ALPHA_ZERO:
            w->src = VK_BLEND_FACTOR_ZERO;
            return 1;
        case GFX3D_DEST_ALPHA_DST:
            w->src = VK_BLEND_FACTOR_ZERO;
            w->dst = VK_BLEND_FACTOR_ONE;
            return 1;
        case GFX3D_DEST_ALPHA_ONE:
            w->shader = SH_ALPHA_OUT_ONE;
            return !needed;
        case GFX3D_DEST_ALPHA_INV_SRC:
            w->shader = SH_ALPHA_OUT_INVERT;
            return !needed;
        case GFX3D_DEST_ALPHA_INV_DST:
            w->shader = SH_ALPHA_OUT_ONE;
            w->src    = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            return !needed;
        default: /* the alpha going into the blend */
            return 1;
    }
}

/* ---- Commands ---- */

static int
record(vulkan_t *v)
{
    VkCommandBufferBeginInfo info;

    if (v->recording)
        return 1;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (v->vk.BeginCommandBuffer(v->cmd, &info) != VK_SUCCESS)
        return 0;
    v->recording = 1;
    return 1;
}

static void
end_pass(vulkan_t *v)
{
    if (v->in_pass) {
        v->vk.CmdEndRenderPass(v->cmd);
        v->in_pass = NULL;
    }
}

/* Runs what was recorded and waits for it; the rings are free afterwards. */
static void
submit(vulkan_t *v)
{
    VkSubmitInfo info;

    if (!v->recording)
        return;
    end_pass(v);
    v->vk.EndCommandBuffer(v->cmd);
    memset(&info, 0, sizeof(info));
    info.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1;
    info.pCommandBuffers    = &v->cmd;
    if (v->vk.QueueSubmit(v->vk.queue, 1, &info, v->fence) == VK_SUCCESS) {
        v->vk.WaitForFences(v->vk.device, 1, &v->fence, VK_TRUE, UINT64_MAX);
        v->vk.ResetFences(v->vk.device, 1, &v->fence);
    }
    v->vk.ResetCommandBuffer(v->cmd, 0);
    v->recording     = 0;
    v->vertices_used = 0;
    v->uniforms_used = 0;
    v->staging_used  = 0;
}

static inline VkDeviceSize
ring_align(VkDeviceSize used, VkDeviceSize align)
{
    return (used + align - 1) & ~(align - 1);
}

static inline int
ring_fits(const gfx3d_vk_buffer_t *ring, VkDeviceSize used, VkDeviceSize size, VkDeviceSize align)
{
    return (ring_align(used, align) + size) <= ring->size;
}

/* Bytes in a host-visible ring the caller made room in. */
static inline VkDeviceSize
ring_take(VkDeviceSize *used, VkDeviceSize size, VkDeviceSize align)
{
    const VkDeviceSize at = ring_align(*used, align);

    *used = at + size;
    return at;
}

static void
barrier(vulkan_t *v, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b;

    memset(&b, 0, sizeof(b));
    b.sType                       = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask               = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask               = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout                   = from;
    b.newLayout                   = to;
    b.srcQueueFamilyIndex         = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex         = VK_QUEUE_FAMILY_IGNORED;
    b.image                       = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    v->vk.CmdPipelineBarrier(v->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                             1, &b);
}

static VkImageLayout
attachment_layout(const surface_t *s)
{
    return s->is_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

static VkImageAspectFlags
surface_aspect(const surface_t *s)
{
    return s->is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

/* ---- GPU copies of video memory ---- */

/* Calls run(v, s, x, y, bytes, count, priv) for each run of r's pixels that lie together in memory, with the part of
   it inside the memory. */
typedef void (*run_t)(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv);

static void
for_each_run(vulkan_t *v, surface_t *s, const rect_t *r, run_t run, void *priv)
{
    for (int y = r->top; y < r->bottom; y++)
        for (int x = r->left, n; x < r->right; x += n) {
            const uint64_t begin = gfx3d_address(&s->buffer, x, y, s->bytes);
            uint64_t       end;

            n   = gfx3d_run(&s->buffer, x, r->right, s->bytes);
            end = begin + (uint64_t) n * s->bytes;
            if (end > v->mem.size)
                end = v->mem.size;
            if (begin < end)
                run(v, s, x, y, v->mem.base + begin, (size_t) (end - begin), priv);
        }
}

/* Where pixel (x, y) of the copy is in its snapshot. */
static uint8_t *
snapshot_at(const surface_t *s, int x, int y)
{
    const size_t row_bytes = (size_t) (s->valid.right - s->valid.left) * s->bytes;

    return s->snapshot + (size_t) (y - s->valid.top) * row_bytes + (size_t) (x - s->valid.left) * s->bytes;
}

static void
snap_run(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    (void) v;
    (void) priv;
    memcpy(snapshot_at(s, x, y), bytes, count);
}

/* Keeps what video memory holds under the copy, to find what changes behind it. */
static void
snap(vulkan_t *v, surface_t *s)
{
    const size_t size = (size_t) (s->valid.right - s->valid.left) * s->bytes * (size_t) (s->valid.bottom - s->valid.top);

    if (size > s->snapshot_size) {
        free(s->snapshot);
        s->snapshot      = (uint8_t *) malloc(size);
        s->snapshot_size = s->snapshot ? size : 0;
    }
    if (s->snapshot)
        for_each_run(v, s, &s->valid, snap_run, NULL);
}

static void
changed_run(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    rect_t *r = (rect_t *) priv;

    (void) v;
    if (!memcmp(snapshot_at(s, x, y), bytes, count))
        return;
    if (rect_empty(r)) {
        r->top  = y;
        r->left = s->valid.left;
    }
    r->right  = s->valid.right;
    r->bottom = y + 1;
}

/* Rows of the copy whose video memory differs from the snapshot; empty when none does. */
static rect_t
changed(vulkan_t *v, surface_t *s)
{
    rect_t r = { 0, 0, 0, 0 };

    if (s->snapshot)
        for_each_run(v, s, &s->valid, changed_run, &r);
    else
        r = s->valid;
    return r;
}

/* Pixels of a rectangle as the copy holds them, row after row: RGBA8 colour or float depth, and for colour the
   written mask after them. */
typedef struct image_t {
    rect_t   r;
    uint8_t *pixels;
    uint8_t *written;
} image_t;

static inline size_t
image_index(const image_t *im, int x, int y)
{
    return ((size_t) (y - im->r.top) * (size_t) (im->r.right - im->r.left) + (size_t) (x - im->r.left)) * 4;
}

static void
stage_run(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im   = (const image_t *) priv;
    uint8_t       *out  = im->pixels + image_index(im, x, y);
    const uint32_t zmax = depth_max(s->bits);
    const float    unit = (float) ldexp(1.0, -(int) s->bits);

    (void) v;
    for (size_t i = 0; (i + s->bytes) <= count; i += s->bytes, out += 4) {
        const uint32_t p = gfx3d_load_le(bytes + i, s->bytes);
        uint32_t       c;
        float          d;

        if (s->is_depth) {
            d = to_depth(p & zmax, unit);
            memcpy(out, &d, sizeof(d));
            continue;
        }
        c      = gfx3d_unpack_color(s->format, p, NULL);
        out[0] = (uint8_t) (c >> 16);
        out[1] = (uint8_t) (c >> 8);
        out[2] = (uint8_t) c;
        out[3] = (uint8_t) (c >> 24);
    }
}

/* Video memory under r as the copy holds it, 0 beyond the memory. */
static void
stage_pixels(vulkan_t *v, surface_t *s, const rect_t *r, uint8_t *out)
{
    image_t im;

    im.r       = *r;
    im.pixels  = out;
    im.written = NULL;
    if (surface_span(s, r).end > v->mem.size)
        memset(out, 0, (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * 4);
    for_each_run(v, s, r, stage_run, &im);
}

static VkBufferImageCopy
copy_region(const rect_t *r, VkDeviceSize offset, VkImageAspectFlags aspect)
{
    VkBufferImageCopy region;

    memset(&region, 0, sizeof(region));
    region.bufferOffset                = offset;
    region.imageSubresource.aspectMask = aspect;
    region.imageSubresource.layerCount = 1;
    region.imageOffset.x               = r->left;
    region.imageOffset.y               = r->top;
    region.imageExtent.width           = (uint32_t) (r->right - r->left);
    region.imageExtent.height          = (uint32_t) (r->bottom - r->top);
    region.imageExtent.depth           = 1;
    return region;
}

/* Copies video memory under r into the copy. */
static void
upload(vulkan_t *v, surface_t *s, const rect_t *r)
{
    const VkDeviceSize size = (VkDeviceSize) (r->right - r->left) * (VkDeviceSize) (r->bottom - r->top) * 4;
    VkDeviceSize       at;
    VkBufferImageCopy  region;

    if (rect_empty(r) || (size > v->staging.size))
        return;
    if (!ring_fits(&v->staging, v->staging_used, size, 16))
        submit(v);
    if (!record(v))
        return;
    end_pass(v);
    at = ring_take(&v->staging_used, size, 16);
    stage_pixels(v, s, r, (uint8_t *) v->staging.mapped + at);
    region = copy_region(r, at, surface_aspect(s));
    barrier(v, s->image.image, surface_aspect(s), attachment_layout(s), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    v->vk.CmdCopyBufferToImage(v->cmd, v->staging.buffer, s->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier(v, s->image.image, surface_aspect(s), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, attachment_layout(s));
    v->transfers.uploaded += (uint64_t) (r->right - r->left) * (uint64_t) (r->bottom - r->top) * s->bytes;
}

static void
clear_written(vulkan_t *v, surface_t *s)
{
    static const VkClearColorValue zero = {
        { 0.0f, 0.0f, 0.0f, 0.0f }
    };
    VkImageSubresourceRange range;

    if (s->is_depth || !record(v))
        return;
    end_pass(v);
    memset(&range, 0, sizeof(range));
    range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    range.levelCount = 1;
    range.layerCount = 1;
    barrier(v, s->written.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    v->vk.CmdClearColorImage(v->cmd, s->written.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    barrier(v, s->written.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

static void
forget_framebuffers(vulkan_t *v, const surface_t *s)
{
    for (int i = 0; i < v->nframebuffers;) {
        if ((v->framebuffers[i].color == s) || (v->framebuffers[i].depth == s)) {
            v->vk.DestroyFramebuffer(v->vk.device, v->framebuffers[i].framebuffer, NULL);
            v->framebuffers[i] = v->framebuffers[--v->nframebuffers];
        } else
            i++;
    }
}

static void
free_images(vulkan_t *v, surface_t *s)
{
    forget_framebuffers(v, s);
    gfx3d_vk_image_free(&v->vk, &s->image);
    gfx3d_vk_image_free(&v->vk, &s->written);
    s->width  = 0;
    s->height = 0;
}

/* Makes the images hold at least r, with what they held lost. */
static int
allocate(vulkan_t *v, surface_t *s, const rect_t *r)
{
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
        | (s->is_depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    int width;
    int height;

    if (s->image.image && (r->right <= s->width) && (r->bottom <= s->height))
        return 1;
    /* power-of-two sizes keep the mapping from pixels to clip coordinates exact */
    width  = next_pow2((r->right > s->width) ? r->right : s->width);
    height = next_pow2((r->bottom > s->height) ? r->bottom : s->height);
    if ((width > v->max_size) || (height > v->max_size))
        return 0;
    if (s->image.image) {
        submit(v); /* the old images may still be read */
        free_images(v, s);
    }
    if (!gfx3d_vk_image(&v->vk, &s->image, s->is_depth ? VK_DEPTH_FORMAT : VK_COLOR_FORMAT, (uint32_t) width, (uint32_t) height, usage,
                        s->is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT)
        || (!s->is_depth && !gfx3d_vk_image(&v->vk, &s->written, VK_COLOR_FORMAT, (uint32_t) width, (uint32_t) height, usage, VK_IMAGE_ASPECT_COLOR_BIT))) {
        free_images(v, s);
        return 0;
    }
    s->width  = width;
    s->height = height;
    record(v);
    end_pass(v);
    barrier(v, s->image.image, surface_aspect(s), VK_IMAGE_LAYOUT_UNDEFINED, attachment_layout(s));
    if (!s->is_depth)
        barrier(v, s->written.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    return 1;
}

/* The bytes of each pixel the copy wrote, of those its write masks let through. */
static void
store_color_run(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im        = (const image_t *) priv;
    const uint8_t *color     = im->pixels + image_index(im, x, y);
    const uint8_t *written   = im->written + image_index(im, x, y);
    const uint32_t keep_mask = gfx3d_pack_color(s->format, 0xffffffff) & s->write_mask;

    (void) v;
    for (size_t i = 0; (i + s->bytes) <= count; i += s->bytes, color += 4, written += 4) {
        const uint32_t argb = ((uint32_t) color[3] << 24) | ((uint32_t) color[0] << 16) | ((uint32_t) color[1] << 8) | color[2];
        uint32_t       mask = 0;

        for (unsigned int b = 0; b < 4; b++)
            if (written[b] > 127)
                mask |= 0xffu << (8 * b);
        mask &= keep_mask;
        if (mask)
            gfx3d_store_le(bytes + i, s->bytes, (gfx3d_load_le(bytes + i, s->bytes) & ~mask) | (gfx3d_pack_color(s->format, argb) & mask));
    }
}

static void
store_depth_run(vulkan_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im    = (const image_t *) priv;
    const uint8_t *depth = im->pixels + image_index(im, x, y);
    const uint32_t zmax  = depth_max(s->bits);
    const float    scale = (float) ldexp(1.0, (int) s->bits);

    (void) v;
    for (size_t i = 0; (i + s->bytes) <= count; i += s->bytes, depth += 4) {
        float d;

        memcpy(&d, depth, sizeof(d));
        gfx3d_store_le(bytes + i, s->bytes, (gfx3d_load_le(bytes + i, s->bytes) & ~zmax) | from_depth(d, scale, zmax));
    }
}

/* Puts a read-back of the copy, valid and laid out as image_t, into video memory. */
static void
store(vulkan_t *v, surface_t *s, uint8_t *pixels)
{
    image_t im;

    im.r       = s->valid;
    im.pixels  = pixels;
    im.written = pixels + (size_t) (s->valid.right - s->valid.left) * (size_t) (s->valid.bottom - s->valid.top) * 4;
    for_each_run(v, s, &s->valid, s->is_depth ? store_depth_run : store_color_run, &im);
}

/* Bytes a read-back of the copy takes in the read-back buffer: the image, and for colour its written mask. */
static VkDeviceSize
readback_size(const surface_t *s)
{
    const VkDeviceSize pixels = (VkDeviceSize) (s->valid.right - s->valid.left) * (VkDeviceSize) (s->valid.bottom - s->valid.top);

    return pixels * 4 * (s->is_depth ? 1 : 2);
}

static int
reserve_readback(vulkan_t *v, VkDeviceSize size)
{
    if (v->readback.size >= size)
        return 1;
    gfx3d_vk_buffer_free(&v->vk, &v->readback);
    return gfx3d_vk_buffer(&v->vk, &v->readback, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, GFX3D_VK_READBACK);
}

static void
copy_out(vulkan_t *v, surface_t *s, VkImage image, VkImageAspectFlags aspect, VkDeviceSize at)
{
    const VkBufferImageCopy region = copy_region(&s->valid, at, aspect);
    const VkImageLayout     layout = attachment_layout(s);

    barrier(v, image, aspect, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    v->vk.CmdCopyImageToBuffer(v->cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v->readback.buffer, 1, &region);
    barrier(v, image, aspect, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
}

static void
drop(surface_t *s)
{
    s->valid.left = s->valid.top = s->valid.right = s->valid.bottom = 0;
    s->dirty                                                        = 0;
    s->blended                                                      = 0;
    s->write_mask                                                   = 0;
}

/* Whether a write-back over range, or over everything when it is NULL, takes the copy. */
static int
selected(const surface_t *s, const span_t *range)
{
    const span_t ss = surface_span(s, &s->valid);

    return s->in_use && s->dirty && !rect_empty(&s->valid) && (!range || span_overlaps(&ss, range));
}

/* Puts what was drawn into the copies over range, or into all of them when it is NULL, into video memory. keep
   holds on to the copies that match it; the others are dropped. */
static void
write_back(vulkan_t *v, const span_t *range, int keep)
{
    VkDeviceSize at[VK_MAX_SURFACES];
    surface_t   *picked[VK_MAX_SURFACES];
    VkDeviceSize total = 0;
    int          n     = 0;

    for (int i = 0; i < VK_MAX_SURFACES; i++)
        if (selected(&v->surfaces[i], range)) {
            picked[n] = &v->surfaces[i];
            at[n++]   = total;
            total += readback_size(&v->surfaces[i]);
        }
    if (!n || !reserve_readback(v, total) || !record(v))
        return;
    end_pass(v);
    for (int k = 0; k < n; k++) {
        copy_out(v, picked[k], picked[k]->image.image, surface_aspect(picked[k]), at[k]);
        if (!picked[k]->is_depth)
            copy_out(v, picked[k], picked[k]->written.image, VK_IMAGE_ASPECT_COLOR_BIT, at[k] + readback_size(picked[k]) / 2);
    }
    submit(v);
    gfx3d_vk_buffer_invalidate(&v->vk, &v->readback);
    for (int k = 0; k < n; k++) {
        surface_t *s = picked[k];

        store(v, s, (uint8_t *) v->readback.mapped + at[k]);
        v->transfers.read_back += (uint64_t) (s->valid.right - s->valid.left) * (uint64_t) (s->valid.bottom - s->valid.top) * s->bytes;
        s->dirty = 0;
        v->epoch++; /* video memory changed */
        if (!keep || s->blended)
            drop(s);
        else {
            clear_written(v, s);
            s->write_mask = 0;
            snap(v, s);
            s->checked = v->epoch;
        }
    }
}

/* True when the span overlaps a GPU copy other than self. */
static int
conflicts(const vulkan_t *v, const span_t *span, const surface_t *self)
{
    for (int i = 0; i < VK_MAX_SURFACES; i++) {
        const surface_t *s  = &v->surfaces[i];
        const span_t     ss = surface_span(s, &s->valid);

        if (s->in_use && (s != self) && !rect_empty(&s->valid) && span_overlaps(&ss, span))
            return 1;
    }
    return 0;
}

static int
same_buffer(const gfx3d_buffer_t *a, const gfx3d_buffer_t *b)
{
    return (a->offset == b->offset) && (a->pitch == b->pitch) && (a->tiled == b->tiled)
        && (!a->tiled || ((a->log2_tile_width == b->log2_tile_width) && (a->log2_tile_height == b->log2_tile_height)));
}

static int
same_target(const surface_t *a, const surface_t *b)
{
    return (a->is_depth == b->is_depth) && same_buffer(&a->buffer, &b->buffer)
        && (a->is_depth ? (a->bits == b->bits) : (a->format == b->format));
}

static surface_t *
find(vulkan_t *v, const surface_t *target)
{
    for (int i = 0; i < VK_MAX_SURFACES; i++)
        if (v->surfaces[i].in_use && same_target(&v->surfaces[i], target))
            return &v->surfaces[i];
    return NULL;
}

/* A free slot, freeing the copy least recently used when none is. */
static surface_t *
slot(vulkan_t *v)
{
    surface_t *oldest = NULL;

    for (int i = 0; i < VK_MAX_SURFACES; i++) {
        surface_t *s = &v->surfaces[i];

        if (!s->in_use)
            return s;
        if (!s->dirty && (!oldest || (s->used < oldest->used)))
            oldest = s;
    }
    if (!oldest)
        return NULL;
    submit(v);
    free_images(v, oldest);
    free(oldest->snapshot);
    memset(oldest, 0, sizeof(surface_t));
    return oldest;
}

/* Uploads the rows video memory changed since a copy with nothing drawn last matched it. */
static void
refresh(vulkan_t *v, surface_t *s)
{
    rect_t r;

    if (s->dirty || (s->checked == v->epoch))
        return;
    r = changed(v, s);
    if (!rect_empty(&r)) {
        upload(v, s, &r);
        snap(v, s);
    }
    s->checked = v->epoch;
}

/* Finds or makes the GPU copy of a target and makes it cover the clip rectangle. Conflicts are resolved first. */
static surface_t *
acquire(vulkan_t *v, const surface_t *target, const rect_t *clip)
{
    surface_t *s = find(v, target);
    rect_t     want;

    if (s && !rect_empty(&s->valid) && rect_contains(&s->valid, clip)) {
        refresh(v, s);
        s->used = v->epoch;
        return s;
    }
    want = (s && !rect_empty(&s->valid)) ? rect_union(&s->valid, clip) : *clip;
    if (s && s->dirty) {
        const span_t ss = surface_span(s, &s->valid);

        write_back(v, &ss, 0);
    }
    if (!s) {
        s = slot(v);
        if (!s)
            return NULL;
        *s        = *target;
        s->in_use = 1;
    }
    if (!allocate(v, s, &want)) {
        drop(s);
        return NULL;
    }
    s->valid = want;
    upload(v, s, &want);
    clear_written(v, s);
    snap(v, s);
    s->checked = v->epoch;
    s->used    = v->epoch;
    return s;
}

/* ---- Textures ---- */

static void flush(vulkan_t *v);

static unsigned int
level_count(const gfx3d_texture_t *tex)
{
    if (tex->levels < 1)
        return 1;
    return (tex->levels > GFX3D_MAX_LEVELS) ? GFX3D_MAX_LEVELS : tex->levels;
}

static int
level_size(unsigned int log2_size, unsigned int level)
{
    return 1 << ((log2_size > level) ? (log2_size - level) : 0);
}

/* Rows of the block that every level takes. */
static int
texture_rows(const gfx3d_texture_t *tex)
{
    int rows = 0;

    for (unsigned int level = 0; level < level_count(tex); level++)
        rows += level_size(tex->log2_height, level);
    return rows;
}

static int
paletted(const gfx3d_texture_t *tex)
{
    return ((tex->format == GFX3D_FMT_CI4) || (tex->format == GFX3D_FMT_CI8)) && tex->palette;
}

static const gfx3d_memory_t *
texel_memory(const vulkan_t *v, const gfx3d_texture_t *tex)
{
    return tex->memory ? tex->memory : &v->mem;
}

/* Bytes of texel memory each level reads, addressed as gfx3d_fetch_texel does; the number of levels. */
static unsigned int
texture_spans(const gfx3d_texture_t *tex, span_t *spans)
{
    const int          by_rows = !tex->layout || (tex->format == GFX3D_FMT_CI4);
    const unsigned int n       = level_count(tex);

    for (unsigned int level = 0; level < n; level++) {
        const uint64_t w     = (uint64_t) level_size(tex->log2_width, level);
        const uint64_t h     = (uint64_t) level_size(tex->log2_height, level);
        const uint64_t pitch = (by_rows && tex->level_pitch[level]) ? tex->level_pitch[level] : w;
        const uint64_t last  = (h - 1) * pitch + (w - 1); /* highest texel index */

        spans[level].begin = tex->level_offset[level];
        spans[level].end   = spans[level].begin
            + ((tex->format == GFX3D_FMT_CI4) ? ((last >> 1) + 1) : ((last + 1) * gfx3d_bytes_per_pixel(tex->format)));
    }
    return n;
}

/* The spans of the memory drawn to that a draw's textures read, for every stage; their number, 0 when they read
   none of it. */
static unsigned int
drawn_texels(const vulkan_t *v, const gfx3d_state_t *st, span_t *spans)
{
    unsigned int n = 0;

    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_MAX_TEXTURES); i++)
        if (texel_memory(v, &st->texture[i])->base == v->mem.base)
            n += texture_spans(&st->texture[i], spans + n);
    return n;
}

static int
spans_overlap(const span_t *spans, unsigned int n, const span_t *span)
{
    for (unsigned int i = 0; i < n; i++)
        if (span_overlaps(&spans[i], span))
            return 1;
    return 0;
}

/* True when a GPU copy holds drawing over the spans that video memory lacks. */
static int
stale(const vulkan_t *v, const span_t *spans, unsigned int n)
{
    for (int i = 0; i < VK_MAX_SURFACES; i++) {
        const surface_t *s  = &v->surfaces[i];
        const span_t     ss = surface_span(s, &s->valid);

        if (s->in_use && s->dirty && spans_overlap(spans, n, &ss))
            return 1;
    }
    return 0;
}

/* What the decoded texels depend on, but for the texel memory and the palette. */
static void
key_of(const vulkan_t *v, const gfx3d_texture_t *tex, uint64_t *key)
{
    const gfx3d_memory_t *tmem = texel_memory(v, tex);

    memset(key, 0, VK_KEY_WORDS * sizeof(uint64_t));
    key[0] = (uint64_t) (uintptr_t) tmem->base;
    key[1] = tmem->size;
    key[2] = (uint64_t) tex->format | ((uint64_t) (tex->signed_chroma != 0) << 8) | ((uint64_t) tex->index_shift << 16)
        | ((uint64_t) tex->index_mask << 24) | ((uint64_t) tex->index_base << 32) | ((uint64_t) (tex->zero_extend != 0) << 40);
    /* texels past the clamp extent decode clamped, and an odd 4:2:2 texel at the edge takes chroma from the one its
       wrap leads to */
    key[3] = tex->log2_width | ((uint64_t) tex->clamp_width << 8) | ((uint64_t) tex->wrap_s << 48);
    key[4] = tex->log2_height | ((uint64_t) tex->clamp_height << 8) | ((uint64_t) tex->wrap_t << 48);
    key[5] = level_count(tex);
    key[6] = ((uint64_t) tex->key_func << 32) | (tex->key & tex->key_mask);
    key[7] = ((uint64_t) tex->key_mask << 32) | (uint64_t) paletted(tex);
    key[8] = (uint64_t) (uintptr_t) tex->layout;
    key[9] = tex->memory ? tex->memory_id : 0;
    for (unsigned int level = 0; level < level_count(tex); level++) {
        key[10 + 2 * level] = tex->level_offset[level];
        key[11 + 2 * level] = tex->level_pitch[level];
    }
}

static uint64_t
hash_of(const uint64_t *key)
{
    uint64_t h = 0xcbf29ce484222325ull;

    for (int i = 0; i < VK_KEY_WORDS; i++)
        h = (h ^ key[i]) * 0x100000001b3ull;
    return h;
}

static texture_t *
find_texture(const vulkan_t *v, const uint64_t *key, uint64_t hash)
{
    for (int i = 0; i < v->ntextures; i++)
        if ((v->textures[i]->hash == hash) && !memcmp(v->textures[i]->key, key, sizeof(v->textures[i]->key)))
            return v->textures[i];
    return NULL;
}

static texture_t *
add_texture(vulkan_t *v, const uint64_t *key, uint64_t hash)
{
    texture_t *t;

    if (v->ntextures == v->textures_capacity) {
        const int   capacity = v->textures_capacity ? (2 * v->textures_capacity) : 64;
        texture_t **grown    = (texture_t **) realloc(v->textures, (size_t) capacity * sizeof(texture_t *));

        if (!grown)
            return NULL;
        v->textures          = grown;
        v->textures_capacity = capacity;
    }
    t = (texture_t *) calloc(1, sizeof(texture_t));
    if (!t)
        return NULL;
    memcpy(t->key, key, sizeof(t->key));
    t->hash                     = hash;
    t->validated                = v->epoch - 1;
    v->textures[v->ntextures++] = t;
    return t;
}

static size_t
block_bytes(const gfx3d_block_t *block)
{
    return (size_t) gfx3d_block_width(block) * (size_t) gfx3d_block_height(block) * VK_TEXEL_BYTES;
}

/* Gives back the texture's block; its page keeps the image until the next settle. */
static void
remove_texture(vulkan_t *v, texture_t *t)
{
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if (v->setup.texture[i] == t) {
            flush(v);
            v->batch = 0;
            memset(v->setup.texture, 0, sizeof(v->setup.texture));
        }
    if (t->page) {
        gfx3d_atlas_release(&t->page->atlas, &t->block);
        t->page->entries--;
        v->texture_bytes -= block_bytes(&t->block);
    }
    for (int i = 0; i < v->ntextures; i++)
        if (v->textures[i] == t) {
            v->textures[i] = v->textures[--v->ntextures];
            break;
        }
    free(t->bytes);
    free(t);
}

/* Whether a texture is one the batch draws with or the draw being begun took. */
static int
held(const vulkan_t *v, const texture_t *t)
{
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if ((v->setup.texture[i] == t) || (v->taken[i] == t))
            return 1;
    return 0;
}

/* Evicts the texture least recently used but for keep and those held; 0 when there is none. Draws recorded with it
   stay right: a later decode into its block is recorded after them. */
static int
evict_texture(vulkan_t *v, const texture_t *keep)
{
    int oldest = -1;

    for (int i = 0; i < v->ntextures; i++) {
        const texture_t *t = v->textures[i];

        if ((t != keep) && !held(v, t) && ((oldest < 0) || (t->used < v->textures[oldest]->used)))
            oldest = i;
    }
    if (oldest < 0)
        return 0;
    remove_texture(v, v->textures[oldest]);
    return 1;
}

/* Points the page's element of the sampler array at view, or at the texel of 0 for none. The set must not be in
   commands being recorded, so those are submitted first. */
static void
bind_page(vulkan_t *v, const page_t *p, VkImageView view)
{
    VkDescriptorImageInfo info;
    VkWriteDescriptorSet  write;

    submit(v);
    info.sampler     = v->sampler;
    info.imageView   = view ? view : v->no_texture.view;
    info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&write, 0, sizeof(write));
    write.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet          = v->set;
    write.dstBinding      = 1;
    write.dstArrayElement = (uint32_t) (p - v->pages);
    write.descriptorCount = 1;
    write.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo      = &info;
    v->vk.UpdateDescriptorSets(v->vk.device, 1, &write, 0, NULL);
}

/* The GPU must be done with the page. */
static void
free_page(vulkan_t *v, page_t *p)
{
    if (p->image.image)
        bind_page(v, p, VK_NULL_HANDLE);
    gfx3d_vk_image_free(&v->vk, &p->image);
    gfx3d_atlas_close(&p->atlas);
    p->log2_size = 0;
}

/* Makes an empty page an atlas of 2^log2_size texels a side. */
static int
open_page(vulkan_t *v, page_t *p, unsigned int log2_size)
{
    gfx3d_atlas_close(&p->atlas);
    if (p->image.image && (p->log2_size == log2_size))
        return gfx3d_atlas_init(&p->atlas, log2_size);
    if (p->image.image) {
        submit(v); /* recorded draws may still read the image */
        free_page(v, p);
    }
    if (!gfx3d_vk_image(&v->vk, &p->image, VK_TEXTURE_FORMAT, 1u << log2_size, 1u << log2_size,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)
        || !gfx3d_atlas_init(&p->atlas, log2_size)) {
        free_page(v, p);
        return 0;
    }
    p->log2_size = log2_size;
    bind_page(v, p, p->image.view);
    if (!record(v)) {
        free_page(v, p);
        return 0;
    }
    barrier(v, p->image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return 1;
}

/* Gives the texture a block of a page, evicting others until one has room. */
static int
place(vulkan_t *v, texture_t *t, int width, int height)
{
    unsigned int log2_size = VK_PAGE_LOG2;

    while (((1 << log2_size) < width) || ((1 << log2_size) < height))
        log2_size++;
    if ((1 << log2_size) > v->max_size)
        return 0;
    while (!t->page) {
        page_t *empty = NULL;

        for (int i = 0; (i < VK_MAX_PAGES) && !t->page; i++) {
            page_t *p = &v->pages[i];

            if (p->entries)
                t->page = gfx3d_atlas_allocate(&p->atlas, width, height, &t->block) ? p : NULL;
            else if (!empty || (p->image.image && (p->log2_size == log2_size)))
                empty = p;
        }
        if (!t->page && empty && open_page(v, empty, log2_size) && gfx3d_atlas_allocate(&empty->atlas, width, height, &t->block))
            t->page = empty;
        if (!t->page && !evict_texture(v, t))
            return 0;
    }
    t->page->entries++;
    v->texture_bytes += block_bytes(&t->block);
    return 1;
}

/* Whether gfx3d_fetch_texel would take the texels of a level as they lie in memory: ARGB8888 in rows, unkeyed, not
   clamped short of the level. */
static int
plain_texels(const gfx3d_texture_t *tex, unsigned int level)
{
    const uint32_t w = (uint32_t) level_size(tex->log2_width, level);
    const uint32_t h = (uint32_t) level_size(tex->log2_height, level);

    return (tex->format == GFX3D_FMT_ARGB8888) && !tex->layout && (tex->key_func == GFX3D_CMP_NEVER)
        && ((tex->wrap_s != GFX3D_WRAP_CLAMP) || !tex->clamp_width || ((tex->clamp_width >> level) >= w))
        && ((tex->wrap_t != GFX3D_WRAP_CLAMP) || !tex->clamp_height || ((tex->clamp_height >> level) >= h));
}

/* Row v of a level, as wide as level 0: RGBA, 256 in alpha for a keyed texel, 0 right of the level. */
static void
decode_row(const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex, unsigned int level, int v, int width, uint16_t *out)
{
    const int      w     = level_size(tex->log2_width, level);
    const uint32_t pitch = tex->level_pitch[level] ? tex->level_pitch[level] : (uint32_t) w;
    const uint64_t row   = tex->level_offset[level] + (uint64_t) v * pitch * 4;

    if (plain_texels(tex, level) && ((row + (uint64_t) w * 4) <= tmem->size)) {
        const uint8_t *in = tmem->base + row;

        for (int u = 0; u < w; u++, in += 4, out += 4) {
            out[0] = in[2];
            out[1] = in[1];
            out[2] = in[0];
            out[3] = in[3];
        }
        memset(out, 0, (size_t) (width - w) * 4 * sizeof(uint16_t));
        return;
    }
    for (int u = 0; u < width; u++, out += 4) {
        int      keyed = 0;
        uint32_t argb;

        if (u >= w) {
            out[0] = out[1] = out[2] = out[3] = 0;
            continue;
        }
        argb   = gfx3d_fetch_texel(tmem, tex, level, u, v, &keyed);
        out[0] = (uint16_t) ((argb >> 16) & 0xff);
        out[1] = (uint16_t) ((argb >> 8) & 0xff);
        out[2] = (uint16_t) (argb & 0xff);
        out[3] = keyed ? 256 : (uint16_t) (argb >> 24);
    }
}

/* Decodes every level into the texture's block, as many rows at a time as the staging ring holds. */
static int
decode(vulkan_t *v, texture_t *t, const gfx3d_texture_t *tex)
{
    const gfx3d_memory_t *tmem      = texel_memory(v, tex);
    const int             width     = level_size(tex->log2_width, 0);
    const int             height    = texture_rows(tex);
    const VkDeviceSize    row_bytes = (VkDeviceSize) width * VK_TEXEL_BYTES;
    const int             band      = (int) (v->staging.size / row_bytes);
    unsigned int          level     = 0;
    int                   level_top = 0; /* block row of the level's first */

    if (!band || (!t->page && !place(v, t, width, height)))
        return 0;
    for (int top = 0; top < height; top += band) {
        const int         rows = ((height - top) < band) ? (height - top) : band;
        const rect_t      r    = { t->block.x, t->block.y + top, t->block.x + width, t->block.y + top + rows };
        VkBufferImageCopy region;
        VkDeviceSize      at;
        uint16_t         *out;

        if (!ring_fits(&v->staging, v->staging_used, (VkDeviceSize) rows * row_bytes, 16))
            submit(v);
        if (!record(v))
            return 0;
        end_pass(v);
        at  = ring_take(&v->staging_used, (VkDeviceSize) rows * row_bytes, 16);
        out = (uint16_t *) ((uint8_t *) v->staging.mapped + at);
        for (int y = top; y < (top + rows); y++, out += 4 * width) {
            if ((y - level_top) >= level_size(tex->log2_height, level)) {
                level_top += level_size(tex->log2_height, level);
                level++;
            }
            decode_row(tmem, tex, level, y - level_top, width, out);
        }
        region = copy_region(&r, at, VK_IMAGE_ASPECT_COLOR_BIT);
        barrier(v, t->page->image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        v->vk.CmdCopyBufferToImage(v->cmd, v->staging.buffer, t->page->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        barrier(v, t->page->image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    v->transfers.texture_uploads++;
    return 1;
}

/* Keeps the texel memory inside the memory the texture reads, the rest reading 0; 1 when it changed. */
static int
snap_texture(vulkan_t *v, texture_t *t, const gfx3d_texture_t *tex)
{
    const gfx3d_memory_t *tmem = texel_memory(v, tex);
    span_t                spans[GFX3D_MAX_LEVELS];
    const unsigned int    n       = texture_spans(tex, spans);
    size_t                size    = 0;
    size_t                at      = 0;
    int                   differs = 0;
    int                   fresh;

    for (unsigned int i = 0; i < n; i++) {
        if (spans[i].end > tmem->size)
            spans[i].end = tmem->size;
        if (spans[i].begin > spans[i].end)
            spans[i].begin = spans[i].end;
        size += (size_t) (spans[i].end - spans[i].begin);
    }
    fresh = size != t->size;
    if (fresh) {
        free(t->bytes);
        t->bytes = (uint8_t *) malloc(size);
        t->size  = t->bytes ? size : 0;
        differs  = 1;
    }
    for (unsigned int i = 0; (i < n) && t->bytes; i++) {
        const size_t count = (size_t) (spans[i].end - spans[i].begin);

        if (!count)
            continue;
        if (fresh || memcmp(t->bytes + at, tmem->base + spans[i].begin, count)) {
            memcpy(t->bytes + at, tmem->base + spans[i].begin, count);
            differs = 1;
        }
        at += count;
    }
    return differs;
}

/* The decoded texture, checked against its texel memory once per epoch and its palette on every draw; NULL when it
   cannot be held. */
static texture_t *
acquire_texture(vulkan_t *v, const gfx3d_texture_t *tex)
{
    uint64_t   key[VK_KEY_WORDS];
    uint64_t   hash;
    texture_t *t;
    int        changed = 0;

    if ((tex->log2_width > 15) || (tex->log2_height > 15))
        return NULL;
    key_of(v, tex, key);
    hash = hash_of(key);
    t    = find_texture(v, key, hash);
    if (!t) {
        t = add_texture(v, key, hash);
        if (!t)
            return NULL;
        changed = 1;
    }
    t->used = v->epoch;
    /* the key holds a memory_id, which names the texels */
    if ((t->validated != v->epoch) && !(tex->memory && tex->memory_id)) {
        changed      = snap_texture(v, t, tex) || changed;
        t->validated = v->epoch;
    }
    if (paletted(tex) && memcmp(t->palette, tex->palette, sizeof(t->palette))) {
        memcpy(t->palette, tex->palette, sizeof(t->palette));
        changed = 1;
    }
    if (changed) {
        if (t->page)
            flush(v); /* the batch may still draw the texels this replaces */
        if (!decode(v, t, tex)) {
            remove_texture(v, t);
            return NULL;
        }
    }
    return t;
}

static void
set_texture(setup_t *setup, unsigned int stage, texture_t *t, const gfx3d_texture_t *tex)
{
    float *attr = setup->texture_attr[stage];

    setup->texture[stage] = t;
    if (!t) {
        memset(attr, 0, 4 * sizeof(float));
        return;
    }
    attr[0] = (float) t->block.x;
    attr[1] = (float) t->block.y;
    attr[2] = (float) (tex->log2_width | (tex->log2_height << 4) | (level_count(tex) << 8));
    attr[3] = 0.0f;
}

/* ---- Pipelines ---- */

/* The pass for a framebuffer of a colour copy, a depth copy or both. */
static int
pass_index(int has_color, int has_depth)
{
    return has_color ? (has_depth != 0) : 2;
}

/* Attachments: the colour and its written mask when with_color, then the depth when with_depth. */
static VkRenderPass
create_pass(vulkan_t *v, int with_color, int with_depth)
{
    const int               ncolors = with_color ? 2 : 0;
    VkAttachmentDescription attachments[3];
    VkAttachmentReference   colors[2];
    VkAttachmentReference   depth;
    VkSubpassDescription    subpass;
    VkRenderPassCreateInfo  info;
    VkRenderPass            pass = VK_NULL_HANDLE;

    memset(attachments, 0, sizeof(attachments));
    for (int i = 0; i < 3; i++) {
        const int is_depth = i == ncolors;

        attachments[i].format         = is_depth ? VK_DEPTH_FORMAT : VK_COLOR_FORMAT;
        attachments[i].samples        = VK_SAMPLE_COUNT_1_BIT;
        attachments[i].loadOp         = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[i].storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[i].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[i].initialLayout  = is_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[i].finalLayout    = attachments[i].initialLayout;
    }
    colors[0].attachment = 0;
    colors[0].layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colors[1].attachment = 1;
    colors[1].layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    depth.attachment     = (uint32_t) ncolors;
    depth.layout         = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    memset(&subpass, 0, sizeof(subpass));
    subpass.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount    = (uint32_t) ncolors;
    subpass.pColorAttachments       = with_color ? colors : NULL;
    subpass.pDepthStencilAttachment = with_depth ? &depth : NULL;

    memset(&info, 0, sizeof(info));
    info.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = (uint32_t) (ncolors + (with_depth ? 1 : 0));
    info.pAttachments    = attachments;
    info.subpassCount    = 1;
    info.pSubpasses      = &subpass;
    v->vk.CreateRenderPass(v->vk.device, &info, NULL, &pass);
    return pass;
}

static pipeline_key_t
pipeline_key(const gfx3d_state_t *st, int has_depth)
{
    pipeline_key_t key;
    alpha_write_t  alpha;
    int            bits[4];
    const int      mix = target_layout(st->color_format, bits);

    memset(&key, 0, sizeof(key));
    alpha_write_of(st, &alpha);
    key.has_depth = (uint8_t) has_depth;
    if (has_depth) {
        key.depth_test  = (uint8_t) st->depth_test;
        key.depth_func  = (uint8_t) (st->depth_test ? st->depth_func : GFX3D_CMP_ALWAYS);
        key.depth_write = (uint8_t) st->depth_write;
    }
    key.blend     = (uint8_t) (st->blend || (alpha.src != VK_BLEND_FACTOR_ONE) || (alpha.dst != VK_BLEND_FACTOR_ZERO));
    key.src_color = (uint8_t) (st->blend ? vk_blend_factor(st->blend_src) : VK_BLEND_FACTOR_ONE);
    key.dst_color = (uint8_t) (st->blend ? vk_blend_factor(st->blend_dst) : VK_BLEND_FACTOR_ZERO);
    key.src_alpha = (uint8_t) alpha.src;
    key.dst_alpha = (uint8_t) alpha.dst;
    for (unsigned int i = 0; i < 4; i++) {
        if (bits[i] && (st->color_write_mask & packed_bits(st->color_format, mix, i)))
            key.color_mask |= (uint8_t) (1u << i);
        if ((st->color_write_mask >> (8 * i)) & 0xff)
            key.written_mask |= (uint8_t) (1u << i);
    }
    return key;
}

static VkPipeline
create_pipeline(vulkan_t *v, const pipeline_key_t *key)
{
    static const VkDynamicState            dynamic[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineShaderStageCreateInfo        stages[2];
    VkVertexInputBindingDescription        binding;
    VkVertexInputAttributeDescription      attributes[7];
    VkPipelineVertexInputStateCreateInfo   input;
    VkPipelineInputAssemblyStateCreateInfo assembly;
    VkPipelineViewportStateCreateInfo      viewport;
    VkPipelineRasterizationStateCreateInfo raster;
    VkPipelineMultisampleStateCreateInfo   multisample;
    VkPipelineDepthStencilStateCreateInfo  depth;
    VkPipelineColorBlendAttachmentState    blend[2];
    VkPipelineColorBlendStateCreateInfo    blending;
    VkPipelineDynamicStateCreateInfo       dyn;
    VkGraphicsPipelineCreateInfo           info;
    VkPipeline                             pipeline   = VK_NULL_HANDLE;
    /* position, colour, specular and fog, each stage's coordinates, each stage's texture */
    static const uint32_t floats[7]  = { 3, 4, 4, 3, 3, 4, 4 };
    static const VkFormat formats[5] = { 0, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT };
    uint32_t              offset     = 0;

    memset(stages, 0, sizeof(stages));
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = v->vert;
    stages[0].pName  = "main";
    stages[1]        = stages[0];
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = v->frag;

    binding.binding   = 0;
    binding.stride    = VK_VERTEX_FLOATS * sizeof(float);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    for (uint32_t i = 0; i < 7; i++) {
        attributes[i].location = i;
        attributes[i].binding  = 0;
        attributes[i].format   = formats[floats[i]];
        attributes[i].offset   = offset;
        offset += floats[i] * (uint32_t) sizeof(float);
    }
    memset(&input, 0, sizeof(input));
    input.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    input.vertexBindingDescriptionCount   = 1;
    input.pVertexBindingDescriptions      = &binding;
    input.vertexAttributeDescriptionCount = 7;
    input.pVertexAttributeDescriptions    = attributes;

    memset(&assembly, 0, sizeof(assembly));
    assembly.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    memset(&viewport, 0, sizeof(viewport));
    viewport.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount  = 1;

    memset(&raster, 0, sizeof(raster));
    raster.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode    = VK_CULL_MODE_NONE;
    raster.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth   = 1.0f;

    memset(&multisample, 0, sizeof(multisample));
    multisample.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    memset(&depth, 0, sizeof(depth));
    depth.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable  = key->has_depth;
    depth.depthWriteEnable = key->depth_write;
    depth.depthCompareOp   = key->has_depth ? vk_compare((gfx3d_compare_t) key->depth_func) : VK_COMPARE_OP_ALWAYS;

    memset(blend, 0, sizeof(blend));
    blend[0].blendEnable         = key->blend;
    blend[0].srcColorBlendFactor = (VkBlendFactor) key->src_color;
    blend[0].dstColorBlendFactor = (VkBlendFactor) key->dst_color;
    blend[0].colorBlendOp        = VK_BLEND_OP_ADD;
    blend[0].srcAlphaBlendFactor = (VkBlendFactor) key->src_alpha;
    blend[0].dstAlphaBlendFactor = (VkBlendFactor) key->dst_alpha;
    blend[0].alphaBlendOp        = VK_BLEND_OP_ADD;
    blend[0].colorWriteMask      = key->color_mask;
    blend[1].colorWriteMask      = key->written_mask;

    memset(&blending, 0, sizeof(blending));
    blending.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = 2;
    blending.pAttachments    = blend;

    memset(&dyn, 0, sizeof(dyn));
    dyn.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates    = dynamic;

    memset(&info, 0, sizeof(info));
    info.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount          = 2;
    info.pStages             = stages;
    info.pVertexInputState   = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState      = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState   = &multisample;
    info.pDepthStencilState  = &depth;
    info.pColorBlendState    = &blending;
    info.pDynamicState       = &dyn;
    info.layout              = v->layout;
    info.renderPass          = v->pass[pass_index(1, key->has_depth)];
    v->vk.CreateGraphicsPipelines(v->vk.device, VK_NULL_HANDLE, 1, &info, NULL, &pipeline);
    return pipeline;
}

static VkPipeline
pipeline_for(vulkan_t *v, const pipeline_key_t *key)
{
    for (int i = 0; i < v->npipelines; i++)
        if (!memcmp(&v->pipelines[i].key, key, sizeof(pipeline_key_t)))
            return v->pipelines[i].pipeline;
    if (v->npipelines == VK_MAX_PIPELINES) {
        submit(v);
        for (int i = 0; i < v->npipelines; i++)
            v->vk.DestroyPipeline(v->vk.device, v->pipelines[i].pipeline, NULL);
        v->npipelines = 0;
    }
    v->pipelines[v->npipelines].key      = *key;
    v->pipelines[v->npipelines].pipeline = create_pipeline(v, key);
    return v->pipelines[v->npipelines++].pipeline;
}

/* What both copies of a framebuffer hold; either may be NULL. */
static int
framebuffer_width(const surface_t *color, const surface_t *depth)
{
    if (!color || (depth && (depth->width < color->width)))
        return depth->width;
    return color->width;
}

static int
framebuffer_height(const surface_t *color, const surface_t *depth)
{
    if (!color || (depth && (depth->height < color->height)))
        return depth->height;
    return color->height;
}

static const framebuffer_t *
framebuffer_for(vulkan_t *v, const surface_t *color, const surface_t *depth)
{
    VkFramebufferCreateInfo info;
    VkImageView             views[3];
    framebuffer_t          *fb;

    for (int i = 0; i < v->nframebuffers; i++)
        if ((v->framebuffers[i].color == color) && (v->framebuffers[i].depth == depth))
            return &v->framebuffers[i];
    if (v->nframebuffers == VK_MAX_FRAMEBUFFERS) {
        submit(v);
        for (int i = 0; i < v->nframebuffers; i++)
            v->vk.DestroyFramebuffer(v->vk.device, v->framebuffers[i].framebuffer, NULL);
        v->nframebuffers = 0;
    }
    /* depth and colour copies of one draw have their own sizes; the framebuffer spans what both hold */
    memset(&info, 0, sizeof(info));
    if (color) {
        views[info.attachmentCount++] = color->image.view;
        views[info.attachmentCount++] = color->written.view;
    }
    if (depth)
        views[info.attachmentCount++] = depth->image.view;
    info.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass      = v->pass[pass_index(color != NULL, depth != NULL)];
    info.pAttachments    = views;
    info.width           = (uint32_t) framebuffer_width(color, depth);
    info.height          = (uint32_t) framebuffer_height(color, depth);
    info.layers          = 1;
    fb                   = &v->framebuffers[v->nframebuffers];
    fb->color            = color;
    fb->depth            = depth;
    if (v->vk.CreateFramebuffer(v->vk.device, &info, NULL, &fb->framebuffer) != VK_SUCCESS)
        return NULL;
    v->nframebuffers++;
    return fb;
}

/* ---- Drawing ---- */

/* A combine of a unit as SH_UNIT_* lay it out in one int. */
static int32_t
unit_bits(const gfx3d_combine_t *c)
{
    return (int32_t) c->other | ((int32_t) c->local << SH_UNIT_LOCAL) | ((int32_t) c->factor << SH_UNIT_FACTOR)
        | ((int32_t) c->add << SH_UNIT_ADD) | ((c->zero_other != 0) << SH_UNIT_ZERO_OTHER) | ((c->sub_local != 0) << SH_UNIT_SUB_LOCAL)
        | ((c->one_minus != 0) << SH_UNIT_ONE_MINUS) | ((c->invert != 0) << SH_UNIT_INVERT);
}

static void
fill_stage(const gfx3d_texture_t *tex, unsigned int i, int32_t page, vk_draw_t *d)
{
    d->sampling[i][0]   = (int32_t) tex->wrap_s;
    d->sampling[i][1]   = (int32_t) tex->wrap_t;
    d->sampling[i][2]   = (int32_t) tex->mag_filter;
    d->sampling[i][3]   = (int32_t) tex->min_filter;
    d->stage_mode[i][0] = (int32_t) tex->mip_filter;
    d->stage_mode[i][1] = !tex->fixed_lod && ((tex->mip_filter != GFX3D_MIP_NONE) || (tex->min_filter != tex->mag_filter));
    d->stage_mode[i][2] = tex->fixed_lod;
    d->stage_mode[i][3] = (int32_t) tex->weight_bits;
    d->stage_lod[i][0]  = tex->lod;
    d->stage_lod[i][1]  = tex->lod_bias;
    d->pages[i]         = page;
}

static void
fill_draw(const vulkan_t *v, const gfx3d_state_t *st, const setup_t *setup, vk_draw_t *d)
{
    gfx3d_combiner_t       combiner;
    alpha_write_t          alpha;
    unsigned int           rbits = 8, gbits = 8, bbits = 8;
    const int              reduce = gfx3d_dither_bits(st->color_format, &rbits, &gbits, &bbits);
    const unsigned int     bits   = setup->depth ? setup->depth->bits : 16;
    const float            scale  = (float) ldexp(1.0, (int) bits);

    memset(d, 0, sizeof(vk_draw_t));
    d->target_mix     = target_layout(st->color_format, d->target_bits);
    d->dither_bits[0] = (int32_t) rbits;
    d->dither_bits[1] = (int32_t) gbits;
    d->dither_bits[2] = (int32_t) bbits;
    d->fog_color[0]   = (int32_t) ((st->fog_color >> 16) & 0xff);
    d->fog_color[1]   = (int32_t) ((st->fog_color >> 8) & 0xff);
    d->fog_color[2]   = (int32_t) (st->fog_color & 0xff);
    d->size[0]        = (float) setup->color->width;
    d->size[1]        = (float) setup->color->height;
    d->gouraud        = st->gouraud;
    d->alpha_mask     = (int32_t) st->texel_alpha_mask;
    d->diffuse_texel  = st->diffuse_texel;
    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_MAX_TEXTURES); i++)
        fill_stage(&st->texture[i], i, (int32_t) (setup->texture[i]->page - v->pages), d);
    d->textures = (int32_t) st->textures;
    gfx3d_combiner_of(st, &combiner);
    d->product        = (int32_t) combiner.product;
    d->units_rgb[0]   = unit_bits(&combiner.color.rgb);
    d->units_alpha[0] = unit_bits(&combiner.color.alpha);
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++) {
        d->units_rgb[1 + i]   = unit_bits(&combiner.stage[i].rgb);
        d->units_alpha[1 + i] = unit_bits(&combiner.stage[i].alpha);
        d->flips[i]           = (int32_t) combiner.stage[i].flip;
    }
    d->colors[0]        = combiner.color0;
    d->colors[1]        = combiner.color1;
    d->specular         = st->specular;
    d->fog              = st->fog;
    d->alpha_test       = st->alpha_test;
    d->alpha_func       = (int32_t) st->alpha_func;
    d->alpha_ref        = st->alpha_ref;
    d->alpha_test_input = (int32_t) st->alpha_test_input;
    alpha_write_of(st, &alpha);
    d->alpha_out  = alpha.shader;
    d->dither     = st->dither && reduce;
    d->round_half = st->round && reduce;
    /* without blending the GPU copy keeps exactly what video memory would, so later draws read the same */
    d->quantize    = !st->blend;
    d->depth_scale = scale;
    d->depth_unit  = 1.0f / scale;
    d->depth_max   = (int32_t) (setup->depth ? depth_max(setup->depth->bits) : 0xffff);
}

static void
begin_pass(vulkan_t *v, const framebuffer_t *fb)
{
    VkRenderPassBeginInfo info;

    if (v->in_pass == fb)
        return;
    end_pass(v);
    memset(&info, 0, sizeof(info));
    info.sType                    = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    info.renderPass               = v->pass[pass_index(fb->color != NULL, fb->depth != NULL)];
    info.framebuffer              = fb->framebuffer;
    info.renderArea.extent.width  = (uint32_t) framebuffer_width(fb->color, fb->depth);
    info.renderArea.extent.height = (uint32_t) framebuffer_height(fb->color, fb->depth);
    v->vk.CmdBeginRenderPass(v->cmd, &info, VK_SUBPASS_CONTENTS_INLINE);
    v->in_pass = fb;
    v->transfers.targets++;
}

static void
flush(vulkan_t *v)
{
    const setup_t        *setup = &v->setup;
    const pipeline_key_t  key   = pipeline_key(&v->batch_state, setup->depth != NULL);
    const VkDeviceSize    bytes = v->batch_floats * sizeof(float);
    const framebuffer_t  *fb;
    vk_draw_t             draw;
    VkDeviceSize          vat;
    VkDeviceSize          uat;
    uint32_t              dynamic;
    VkViewport            viewport;
    VkRect2D              scissor;

    if (!v->batch_floats)
        return;
    /* both or neither: a submit between them would let the next batch overwrite these vertices */
    if (!ring_fits(&v->vertices, v->vertices_used, bytes, 16) || !ring_fits(&v->uniforms, v->uniforms_used, sizeof(vk_draw_t), v->uniform_align))
        submit(v);
    vat = ring_take(&v->vertices_used, bytes, 16);
    uat = ring_take(&v->uniforms_used, sizeof(vk_draw_t), v->uniform_align);
    fb  = framebuffer_for(v, setup->color, setup->depth);
    if (!fb || !record(v)) {
        v->batch_floats = 0;
        return;
    }
    memcpy((uint8_t *) v->vertices.mapped + vat, v->batch_vertices, (size_t) bytes);
    fill_draw(v, &v->batch_state, setup, &draw);
    memcpy((uint8_t *) v->uniforms.mapped + uat, &draw, sizeof(draw));
    dynamic = (uint32_t) uat;

    begin_pass(v, fb);
    v->vk.CmdBindPipeline(v->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_for(v, &key));
    v->vk.CmdBindDescriptorSets(v->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &v->set, 1, &dynamic);
    v->vk.CmdBindVertexBuffers(v->cmd, 0, 1, &v->vertices.buffer, &vat);
    memset(&viewport, 0, sizeof(viewport));
    viewport.width    = (float) setup->color->width;
    viewport.height   = (float) setup->color->height;
    viewport.maxDepth = 1.0f;
    v->vk.CmdSetViewport(v->cmd, 0, 1, &viewport);
    scissor.offset.x      = setup->clip.left;
    scissor.offset.y      = setup->clip.top;
    scissor.extent.width  = (uint32_t) (setup->clip.right - setup->clip.left);
    scissor.extent.height = (uint32_t) (setup->clip.bottom - setup->clip.top);
    v->vk.CmdSetScissor(v->cmd, 0, 1, &scissor);
    v->vk.CmdDraw(v->cmd, (uint32_t) (v->batch_floats / VK_VERTEX_FLOATS), 1, 0, 0);
    v->transfers.draws++;
    v->batch_floats = 0;
}

/* Nothing waits any more: video memory may change behind the copies from here on. */
static void
settle(vulkan_t *v)
{
    v->live  = 0;
    v->batch = 0;
    v->epoch++;
    while ((v->texture_bytes > VK_TEXTURE_BUDGET) && evict_texture(v, NULL))
        ;
    /* the GPU is done with the images of empty pages */
    for (int i = 0; i < VK_MAX_PAGES; i++)
        if (!v->pages[i].entries && v->pages[i].image.image)
            free_page(v, &v->pages[i]);
}

/* keep 0 drops every copy, as when another target overlaps them */
static void
synchronize_all(vulkan_t *v, int keep)
{
    flush(v);
    write_back(v, NULL, keep);
    submit(v);
    if (!keep)
        for (int i = 0; i < VK_MAX_SURFACES; i++)
            if (v->surfaces[i].in_use)
                drop(&v->surfaces[i]);
    settle(v);
}

typedef enum path_t {
    PATH_GPU,
    PATH_CPU,
    PATH_NOTHING
} path_t;

static surface_t
color_target(const gfx3d_state_t *st)
{
    surface_t t;

    memset(&t, 0, sizeof(t));
    t.buffer = st->color_buffer;
    t.bytes  = gfx3d_bytes_per_pixel(st->color_format);
    t.format = st->color_format;
    return t;
}

static surface_t
depth_target(const gfx3d_state_t *st)
{
    surface_t t;

    memset(&t, 0, sizeof(t));
    t.is_depth = 1;
    t.buffer   = st->depth_buffer;
    t.bits     = (st->depth_bits < 1) ? 1 : ((st->depth_bits > 32) ? 32 : st->depth_bits);
    t.bytes    = (st->depth_bits == 16) ? 2 : 4;
    return t;
}

/* The decoded texture of each stage that samples; 0 when one cannot be held. Those taken stay while the others
   are placed. */
static int
take_textures(vulkan_t *v, const gfx3d_state_t *st, texture_t **textures)
{
    unsigned int i;

    memset(v->taken, 0, sizeof(v->taken));
    for (i = 0; i < st->textures; i++) {
        textures[i] = acquire_texture(v, &st->texture[i]);
        if (!textures[i])
            break;
        v->taken[i] = textures[i];
    }
    memset(v->taken, 0, sizeof(v->taken));
    return i == st->textures;
}

/* Gets every GPU copy a draw needs, or says why it cannot run on the GPU. */
static path_t
begin(vulkan_t *v, const gfx3d_state_t *st)
{
    const int          uses_depth = st->depth_test || st->depth_write;
    const surface_t    ctarget    = color_target(st);
    const surface_t    dtarget    = depth_target(st);
    const uint32_t     kept       = gfx3d_pack_color(st->color_format, 0xffffffff);
    span_t             texels[GFX3D_MAX_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int ntexels = drawn_texels(v, st, texels);
    alpha_write_t      alpha;
    rect_t             clip;
    span_t             cspan;
    span_t             dspan = { 0, 0 };
    setup_t            setup;

    flush(v);
    v->batch = 0;

    clip.left   = (st->clip_left > 0) ? st->clip_left : 0;
    clip.top    = (st->clip_top > 0) ? st->clip_top : 0;
    clip.right  = st->clip_right;
    clip.bottom = st->clip_bottom;
    if (rect_empty(&clip))
        return PATH_NOTHING;
    if ((clip.right > v->max_size) || (clip.bottom > v->max_size) || !ctarget.bytes || !alpha_write_of(st, &alpha) || (st->textures > GFX3D_MAX_TEXTURES))
        return PATH_CPU;

    /* a draw that reads what it writes, or writes colour and depth to the same bytes, only works pixel by pixel */
    cspan = surface_span(&ctarget, &clip);
    if (uses_depth)
        dspan = surface_span(&dtarget, &clip);
    if (span_overlaps(&cspan, &dspan) || spans_overlap(texels, ntexels, &cspan) || spans_overlap(texels, ntexels, &dspan))
        return PATH_CPU;

    /* GPU copies never overlap one another, and textures read no drawing that video memory lacks */
    {
        const surface_t *c     = find(v, &ctarget);
        const surface_t *d     = uses_depth ? find(v, &dtarget) : NULL;
        const rect_t     cwant = (c && !rect_empty(&c->valid)) ? rect_union(&c->valid, &clip) : clip;
        const rect_t     dwant = (d && !rect_empty(&d->valid)) ? rect_union(&d->valid, &clip) : clip;
        const span_t     cw    = surface_span(&ctarget, &cwant);
        const span_t     dw    = uses_depth ? surface_span(&dtarget, &dwant) : (span_t) { 0, 0 };

        if (conflicts(v, &cw, c) || (uses_depth && conflicts(v, &dw, d)) || span_overlaps(&cw, &dw))
            synchronize_all(v, 0);
        else if (stale(v, texels, ntexels))
            synchronize_all(v, 1);
    }

    memset(&setup, 0, sizeof(setup));
    setup.clip  = clip;
    setup.color = acquire(v, &ctarget, &clip);
    if (uses_depth)
        setup.depth = acquire(v, &dtarget, &clip);
    if (!setup.color || (uses_depth && !setup.depth)) {
        synchronize_all(v, 1);
        return PATH_CPU;
    }
    if (!take_textures(v, st, setup.texture))
        return PATH_CPU;

    setup.color->dirty = 1;
    setup.color->write_mask |= st->color_write_mask;
    setup.color->blended = setup.color->blended || st->blend || ((st->color_write_mask & kept) != kept);
    if (setup.depth && st->depth_write)
        setup.depth->dirty = 1;
    setup.color_span = cspan;
    setup.depth_span = dspan;
    for (unsigned int i = 0; i < st->textures; i++)
        set_texture(&setup, i, setup.texture[i], &st->texture[i]);
    v->live  = 1;
    v->batch = 1;
    v->setup = setup;
    memcpy(&v->batch_state, st, sizeof(gfx3d_state_t));
    return PATH_GPU;
}

static int
same_sampling(const gfx3d_texture_t *a, const gfx3d_texture_t *b)
{
    return (a->wrap_s == b->wrap_s) && (a->wrap_t == b->wrap_t) && (a->mag_filter == b->mag_filter) && (a->min_filter == b->min_filter)
        && (a->mip_filter == b->mip_filter) && (a->fixed_lod == b->fixed_lod) && (a->lod == b->lod) && (a->lod_bias == b->lod_bias)
        && (a->weight_bits == b->weight_bits);
}

/* Whether two states draw alike but for their textures, which they sample alike and combine alike: a texture
   function's combiner takes the texture's format. A byte compare: a false mismatch only costs a new batch. */
static int
same_but_texture(const gfx3d_state_t *a, const gfx3d_state_t *b)
{
    const size_t     before = offsetof(gfx3d_state_t, texture);
    const size_t     after  = before + sizeof(a->texture);
    gfx3d_combiner_t ca;
    gfx3d_combiner_t cb;

    if (memcmp(a, b, before) || memcmp((const uint8_t *) a + after, (const uint8_t *) b + after, sizeof(gfx3d_state_t) - after))
        return 0;
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if (!same_sampling(&a->texture[i], &b->texture[i]))
            return 0;
    gfx3d_combiner_of(a, &ca);
    gfx3d_combiner_of(b, &cb);
    return !memcmp(&ca, &cb, sizeof(gfx3d_combiner_t));
}

/* Lets a draw that differs from the batch only in its textures join it; 0 when it needs a batch of its own. */
static int
join(vulkan_t *v, const gfx3d_state_t *st)
{
    span_t             texels[GFX3D_MAX_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int n = drawn_texels(v, st, texels);
    texture_t         *t[GFX3D_MAX_TEXTURES];

    if (spans_overlap(texels, n, &v->setup.color_span) || spans_overlap(texels, n, &v->setup.depth_span) || stale(v, texels, n)
        || !take_textures(v, st, t) || !v->batch)
        return 0;
    for (unsigned int i = 0; i < st->textures; i++)
        if (!v->setup.texture[i] || (t[i]->page != v->setup.texture[i]->page))
            return 0;
    for (unsigned int i = 0; i < st->textures; i++)
        set_texture(&v->setup, i, t[i], &st->texture[i]);
    memcpy(&v->batch_state, st, sizeof(gfx3d_state_t));
    return 1;
}

/* Whether a draw goes on with the batch, perhaps with another texture. */
static int
continues_batch(vulkan_t *v, const gfx3d_state_t *st)
{
    if (!v->batch || !same_but_texture(st, &v->batch_state))
        return 0;
    for (unsigned int i = 0; i < st->textures; i++) {
        const gfx3d_texture_t *tex = &st->texture[i];

        if (memcmp(tex, &v->batch_state.texture[i], sizeof(gfx3d_texture_t))
            || (paletted(tex) && memcmp(v->setup.texture[i]->palette, tex->palette, sizeof(v->setup.texture[i]->palette))))
            return join(v, st);
    }
    return 1;
}

static void
append(vulkan_t *v, const gfx3d_state_t *st, const gfx3d_vertex_t *const *vertices, float pixel_center)
{
    /* the GPU samples pixel x at x + 0.5 */
    const float shift = 0.5f - pixel_center;
    float      *out   = v->batch_vertices + v->batch_floats;

    for (int i = 0; i < 3; i++, out += VK_VERTEX_FLOATS) {
        const gfx3d_attr_t *a = &vertices[i]->attr;
        const gfx3d_attr_t *c = st->gouraud ? a : &vertices[0]->attr;

        out[0]  = vertices[i]->x + shift;
        out[1]  = vertices[i]->y + shift;
        out[2]  = a->z;
        out[3]  = c->r;
        out[4]  = c->g;
        out[5]  = c->b;
        out[6]  = c->a;
        out[7]  = c->sr;
        out[8]  = c->sg;
        out[9]  = c->sb;
        out[10] = a->fog;
        for (int k = 0; k < GFX3D_MAX_TEXTURES; k++) {
            const gfx3d_coord_t *tc = &a->tex[k];

            out[11 + 3 * k] = st->perspective ? (tc->s * tc->w) : tc->s;
            out[12 + 3 * k] = st->perspective ? (tc->t * tc->w) : tc->t;
            out[13 + 3 * k] = st->perspective ? tc->w : 1.0f;
        }
        memcpy(&out[11 + 3 * GFX3D_MAX_TEXTURES], v->setup.texture_attr, sizeof(v->setup.texture_attr));
    }
    v->batch_floats += 3 * VK_VERTEX_FLOATS;
}

static void
vulkan_draw(void *priv, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
            const gfx3d_vertex_t *v2, float pixel_center)
{
    vulkan_t                   *v           = (vulkan_t *) priv;
    const gfx3d_vertex_t *const vertices[3] = { v0, v1, v2 };
    const double                area        = ((double) v1->x - v0->x) * ((double) v2->y - v0->y) - ((double) v2->x - v0->x) * ((double) v1->y - v0->y);

    if ((area == 0.0) || !isfinite(area))
        return;
    if (!continues_batch(v, st)) {
        switch (begin(v, st)) {
            case PATH_NOTHING:
                return;
            case PATH_CPU:
                synchronize_all(v, 1);
                gfx3d_draw_triangle(&v->mem, st, v0, v1, v2, pixel_center);
                v->epoch++;
                return;
            default:
                break;
        }
    }
    append(v, st, vertices, pixel_center);
    if (v->batch_floats >= VK_BATCH_FLOATS)
        flush(v);
}

static void
vulkan_synchronize(void *priv)
{
    vulkan_t *v = (vulkan_t *) priv;

    if (v->live)
        synchronize_all(v, 1);
}

static int
vulkan_synchronize_range(void *priv, uint32_t offset, uint32_t size)
{
    vulkan_t    *v       = (vulkan_t *) priv;
    const span_t range   = { offset, (uint64_t) offset + size };
    int          waiting = 0;

    if (!v->live)
        return 0;
    flush(v);
    v->batch = 0; /* the next draw marks its copies dirty again */
    write_back(v, &range, 1);
    submit(v);
    for (int i = 0; i < VK_MAX_SURFACES; i++)
        waiting = waiting || (v->surfaces[i].in_use && v->surfaces[i].dirty);
    if (!waiting)
        settle(v);
    return waiting;
}

/* Clears r of a copy to a pixel as video memory holds it, which the copy holds exactly. */
static int
clear_copy(vulkan_t *v, surface_t *s, const rect_t *r, uint32_t value)
{
    const framebuffer_t *fb = s->is_depth ? framebuffer_for(v, NULL, s) : framebuffer_for(v, s, NULL);
    VkClearAttachment    clears[2];
    VkClearRect          rect;

    if (!fb || !record(v))
        return 0;
    begin_pass(v, fb);
    memset(clears, 0, sizeof(clears));
    memset(&rect, 0, sizeof(rect));
    rect.rect.offset.x      = r->left;
    rect.rect.offset.y      = r->top;
    rect.rect.extent.width  = (uint32_t) (r->right - r->left);
    rect.rect.extent.height = (uint32_t) (r->bottom - r->top);
    rect.layerCount         = 1;
    if (s->is_depth) {
        clears[0].aspectMask                    = VK_IMAGE_ASPECT_DEPTH_BIT;
        clears[0].clearValue.depthStencil.depth = to_depth(value, (float) ldexp(1.0, -(int) s->bits));
        v->vk.CmdClearAttachments(v->cmd, 1, clears, 1, &rect);
        return 1;
    }
    {
        const uint32_t c = gfx3d_unpack_color(s->format, value, NULL);

        clears[0].aspectMask                  = VK_IMAGE_ASPECT_COLOR_BIT;
        clears[0].colorAttachment             = 0;
        clears[0].clearValue.color.float32[0] = (float) ((c >> 16) & 0xff) / 255.0f;
        clears[0].clearValue.color.float32[1] = (float) ((c >> 8) & 0xff) / 255.0f;
        clears[0].clearValue.color.float32[2] = (float) (c & 0xff) / 255.0f;
        clears[0].clearValue.color.float32[3] = (float) (c >> 24) / 255.0f;
        clears[1].aspectMask                  = VK_IMAGE_ASPECT_COLOR_BIT;
        clears[1].colorAttachment             = 1;
        clears[1].clearValue.color.float32[0] = 1.0f; /* every byte of the pixel */
        clears[1].clearValue.color.float32[1] = 1.0f;
        clears[1].clearValue.color.float32[2] = 1.0f;
        clears[1].clearValue.color.float32[3] = 1.0f;
        v->vk.CmdClearAttachments(v->cmd, 2, clears, 1, &rect);
    }
    return 1;
}

/* Whether a copy holds the pixel value as it is: a format it unpacks losslessly, a depth of every bit. */
static int
holds_exactly(const surface_t *s, uint32_t value)
{
    if (s->is_depth)
        return (s->bits == (8 * s->bytes)) && (s->bits <= 24);
    return gfx3d_pack_color(s->format, gfx3d_unpack_color(s->format, value, NULL)) == value;
}

/* A fill no copy overlaps goes to video memory; one inside the copy of its own buffer goes to that copy. */
static int
vulkan_fill(void *priv, const gfx3d_fill_t *fill)
{
    vulkan_t    *v    = (vulkan_t *) priv;
    const rect_t r    = { fill->left, fill->top, fill->right, fill->bottom };
    const span_t span = span_of(&fill->buffer, fill->bytes, &r);
    surface_t   *copy = NULL;

    if (rect_empty(&r))
        return 1;
    for (int i = 0; i < VK_MAX_SURFACES; i++) {
        surface_t   *s  = &v->surfaces[i];
        const span_t ss = surface_span(s, &s->valid);

        if (!s->in_use || rect_empty(&s->valid) || !span_overlaps(&ss, &span))
            continue;
        if (copy || !same_buffer(&s->buffer, &fill->buffer) || (s->bytes != fill->bytes) || !holds_exactly(s, fill->value))
            return 0;
        copy = s;
    }
    if (!copy) {
        gfx3d_fill_memory(&v->mem, fill);
        v->epoch++; /* textures may read what it filled */
        return 1;
    }
    /* the copy takes in what video memory changed, and grows to the rectangle */
    flush(v);
    if (!rect_contains(&copy->valid, &r))
        v->batch = 0;
    copy = acquire(v, copy, &r);
    if (!copy || !clear_copy(v, copy, &r, fill->value))
        return 0;
    copy->dirty = 1;
    copy->write_mask |= 0xffffffff;
    copy->used = v->epoch;
    v->live    = 1;
    return 1;
}

static void
vulkan_cpu_written(void *priv, uint32_t offset, uint32_t size)
{
    vulkan_t          *v     = (vulkan_t *) priv;
    const span_t       range = { offset, (uint64_t) offset + size };
    span_t             texels[GFX3D_MAX_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int n = v->batch ? drawn_texels(v, &v->batch_state, texels) : 0;

    v->epoch++; /* copies and textures compare video memory with their snapshots before their next draw */
    /* which the batch's would not */
    if (spans_overlap(texels, n, &range))
        v->batch = 0;
}

static int
vulkan_deferred(const void *priv)
{
    return ((const vulkan_t *) priv)->live;
}

static void
vulkan_transfers(const void *priv, gfx3d_transfers_t *transfers)
{
    *transfers = ((const vulkan_t *) priv)->transfers;
}

/* ---- Creation ---- */

static int
create_descriptors(vulkan_t *v)
{
    VkDescriptorSetLayoutBinding    bindings[2];
    VkDescriptorSetLayoutCreateInfo layout;
    VkPipelineLayoutCreateInfo      pipeline;
    VkDescriptorPoolSize            sizes[2];
    VkDescriptorPoolCreateInfo      pool;
    VkDescriptorSetAllocateInfo     alloc;
    VkSamplerCreateInfo             sampler;
    VkDescriptorBufferInfo          buffer;
    VkDescriptorImageInfo           images[VK_MAX_PAGES];
    VkWriteDescriptorSet            writes[2];

    memset(bindings, 0, sizeof(bindings));
    bindings[0].binding         = 0;
    bindings[0].descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags      = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding         = 1;
    bindings[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = VK_MAX_PAGES;
    bindings[1].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
    memset(&layout, 0, sizeof(layout));
    layout.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = 2;
    layout.pBindings    = bindings;
    if (v->vk.CreateDescriptorSetLayout(v->vk.device, &layout, NULL, &v->set_layout) != VK_SUCCESS)
        return 0;

    memset(&pipeline, 0, sizeof(pipeline));
    pipeline.sType          = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline.setLayoutCount = 1;
    pipeline.pSetLayouts    = &v->set_layout;
    if (v->vk.CreatePipelineLayout(v->vk.device, &pipeline, NULL, &v->layout) != VK_SUCCESS)
        return 0;

    /* the draw's parameters and every page */
    sizes[0].type            = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    sizes[0].descriptorCount = 1;
    sizes[1].type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = VK_MAX_PAGES;
    memset(&pool, 0, sizeof(pool));
    pool.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets       = 1;
    pool.poolSizeCount = 2;
    pool.pPoolSizes    = sizes;
    if (v->vk.CreateDescriptorPool(v->vk.device, &pool, NULL, &v->descriptors) != VK_SUCCESS)
        return 0;

    memset(&alloc, 0, sizeof(alloc));
    alloc.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool     = v->descriptors;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts        = &v->set_layout;
    if (v->vk.AllocateDescriptorSets(v->vk.device, &alloc, &v->set) != VK_SUCCESS)
        return 0;

    memset(&sampler, 0, sizeof(sampler));
    sampler.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter    = VK_FILTER_NEAREST;
    sampler.minFilter    = VK_FILTER_NEAREST;
    sampler.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (v->vk.CreateSampler(v->vk.device, &sampler, NULL, &v->sampler) != VK_SUCCESS)
        return 0;

    /* pages not open read a texel of 0 */
    if (!gfx3d_vk_image(&v->vk, &v->no_texture, VK_TEXTURE_FORMAT, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)
        || !record(v))
        return 0;
    {
        static const VkClearColorValue zero = {
            { 0.0f, 0.0f, 0.0f, 0.0f }
        };
        VkImageSubresourceRange range;

        memset(&range, 0, sizeof(range));
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;
        barrier(v, v->no_texture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        v->vk.CmdClearColorImage(v->cmd, v->no_texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
        barrier(v, v->no_texture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        submit(v);
    }

    buffer.buffer = v->uniforms.buffer;
    buffer.offset = 0;
    buffer.range  = sizeof(vk_draw_t);
    for (int i = 0; i < VK_MAX_PAGES; i++) {
        images[i].sampler     = v->sampler;
        images[i].imageView   = v->no_texture.view;
        images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    memset(writes, 0, sizeof(writes));
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet          = v->set;
    writes[0].dstBinding      = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[0].pBufferInfo     = &buffer;
    writes[1]                 = writes[0];
    writes[1].dstBinding      = 1;
    writes[1].descriptorCount = VK_MAX_PAGES;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pBufferInfo     = NULL;
    writes[1].pImageInfo      = images;
    v->vk.UpdateDescriptorSets(v->vk.device, 2, writes, 0, NULL);
    return 1;
}

static int
create_objects(vulkan_t *v)
{
    VkCommandBufferAllocateInfo cmd;
    VkFenceCreateInfo           fence;

    memset(&cmd, 0, sizeof(cmd));
    cmd.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmd.commandPool        = v->vk.pool;
    cmd.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmd.commandBufferCount = 1;
    memset(&fence, 0, sizeof(fence));
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if ((v->vk.AllocateCommandBuffers(v->vk.device, &cmd, &v->cmd) != VK_SUCCESS) || (v->vk.CreateFence(v->vk.device, &fence, NULL, &v->fence) != VK_SUCCESS))
        return 0;

    v->uniform_align = v->vk.limits.minUniformBufferOffsetAlignment ? v->vk.limits.minUniformBufferOffsetAlignment : 256;
    v->max_size      = (int) v->vk.limits.maxImageDimension2D;
    if ((int) v->vk.limits.maxFramebufferWidth < v->max_size)
        v->max_size = (int) v->vk.limits.maxFramebufferWidth;
    if ((int) v->vk.limits.maxFramebufferHeight < v->max_size)
        v->max_size = (int) v->vk.limits.maxFramebufferHeight;

    v->batch_vertices = (float *) malloc((VK_BATCH_FLOATS + 3 * VK_VERTEX_FLOATS) * sizeof(float));
    v->vert           = gfx3d_vk_shader(&v->vk, gfx3d_draw_vert_spv, sizeof(gfx3d_draw_vert_spv));
    v->frag           = gfx3d_vk_shader(&v->vk, gfx3d_draw_frag_spv, sizeof(gfx3d_draw_frag_spv));
    v->pass[0]        = create_pass(v, 1, 0);
    v->pass[1]        = create_pass(v, 1, 1);
    v->pass[2]        = create_pass(v, 0, 1);
    return v->batch_vertices && v->vert && v->frag && v->pass[0] && v->pass[1] && v->pass[2]
        && gfx3d_vk_buffer(&v->vk, &v->vertices, VK_VERTEX_RING, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, GFX3D_VK_UPLOAD)
        && gfx3d_vk_buffer(&v->vk, &v->uniforms, VK_UNIFORM_RING, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, GFX3D_VK_UPLOAD)
        && gfx3d_vk_buffer(&v->vk, &v->staging, VK_STAGING_RING, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, GFX3D_VK_UPLOAD) && create_descriptors(v);
}

static void
vulkan_close(void *priv)
{
    vulkan_t *v = (vulkan_t *) priv;

    /* drawing not yet synchronized is dropped: video memory may already be gone */
    if (v->vk.device) {
        v->vk.DeviceWaitIdle(v->vk.device);
        for (int i = 0; i < VK_MAX_SURFACES; i++) {
            free_images(v, &v->surfaces[i]);
            free(v->surfaces[i].snapshot);
        }
        for (int i = 0; i < VK_MAX_PAGES; i++)
            free_page(v, &v->pages[i]);
        for (int i = 0; i < v->npipelines; i++)
            v->vk.DestroyPipeline(v->vk.device, v->pipelines[i].pipeline, NULL);
        gfx3d_vk_buffer_free(&v->vk, &v->vertices);
        gfx3d_vk_buffer_free(&v->vk, &v->uniforms);
        gfx3d_vk_buffer_free(&v->vk, &v->staging);
        gfx3d_vk_buffer_free(&v->vk, &v->readback);
        gfx3d_vk_image_free(&v->vk, &v->no_texture);
        if (v->sampler)
            v->vk.DestroySampler(v->vk.device, v->sampler, NULL);
        if (v->descriptors)
            v->vk.DestroyDescriptorPool(v->vk.device, v->descriptors, NULL);
        if (v->layout)
            v->vk.DestroyPipelineLayout(v->vk.device, v->layout, NULL);
        if (v->set_layout)
            v->vk.DestroyDescriptorSetLayout(v->vk.device, v->set_layout, NULL);
        for (int i = 0; i < 3; i++)
            if (v->pass[i])
                v->vk.DestroyRenderPass(v->vk.device, v->pass[i], NULL);
        if (v->vert)
            v->vk.DestroyShaderModule(v->vk.device, v->vert, NULL);
        if (v->frag)
            v->vk.DestroyShaderModule(v->vk.device, v->frag, NULL);
        if (v->fence)
            v->vk.DestroyFence(v->vk.device, v->fence, NULL);
    }
    gfx3d_vk_close(&v->vk);
    for (int i = 0; i < v->ntextures; i++) {
        free(v->textures[i]->bytes);
        free(v->textures[i]);
    }
    free(v->textures);
    free(v->batch_vertices);
    free(v);
}

static void *
vulkan_init(const gfx3d_memory_t *mem)
{
    vulkan_t                *v = (vulkan_t *) calloc(1, sizeof(vulkan_t));
    VkPhysicalDeviceFeatures features;

    if (!v)
        return NULL;
    v->mem = *mem;
    memset(&features, 0, sizeof(features));
    features.independentBlend                       = VK_TRUE; /* the written mask takes no blend */
    features.shaderSampledImageArrayDynamicIndexing = VK_TRUE; /* a draw picks its pages */
    if (!gfx3d_vk_open(&v->vk, &features)) {
        free(v);
        return NULL;
    }
    if (!create_objects(v)) {
        vulkan_close(v);
        return NULL;
    }
    return v;
}

const gfx3d_backend_ops_t gfx3d_vulkan_ops = {
    .init              = vulkan_init,
    .close             = vulkan_close,
    .draw              = vulkan_draw,
    .synchronize       = vulkan_synchronize,
    .synchronize_range = vulkan_synchronize_range,
    .cpu_written       = vulkan_cpu_written,
    .fill              = vulkan_fill,
    .deferred          = vulkan_deferred,
    .transfers         = vulkan_transfers
};
