/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the host GPU backend, on one device of a
 *          graphics API (gfx3d_device.h).
 *
 *          Video memory is authoritative at creation and after each
 *          synchronize. Draws go to GPU copies of the clip region of
 *          their colour target and of their depth region, uploaded on
 *          first use. A synchronize writes back what was drawn and keeps
 *          the copies; a later draw compares video memory with a snapshot
 *          and uploads the rows that changed. The fragment shader follows
 *          gfx3d_shade_span in integer arithmetic.
 *
 *          A second colour image records which bytes of each pixel a draw
 *          wrote, so that write-back keeps what the write mask left.
 *          Without blending the shader rounds its colour to the target
 *          format, so the copy holds what video memory will; a copy that
 *          was blended into is dropped at write-back instead, and
 *          uploaded anew from video memory by its next draw.
 *
 *          A paged memory's copies are taken and put back a page at a
 *          time; a target whose pixels a page would split is refused.
 *
 *          Textures are decoded on the CPU by gfx3d_fetch_texel into
 *          pages that draws with different textures share, and filtered
 *          in the shader as gfx3d_sample_texture does. A decoded texture
 *          is checked against video memory once per epoch, against
 *          memory of the chip's own on every draw, unless its memory_id
 *          names its texels.
 *
 *          Every draw runs on the device. A line is the runs of pixels
 *          gfx3d_draw_line draws, each a rectangle with the line's
 *          attributes at its corners. A draw that samples what it writes
 *          goes one triangle at a time, each put into video memory
 *          before the next decodes its texels. A destination alpha the
 *          blend cannot write goes in a second draw of the alpha alone.
 *          A blend fixed function cannot do as software does, one that
 *          wraps or reads a destination with the dither taken back, is
 *          done in the shader against a copy of the target its batch
 *          reaches, copied again before a draw that meets what the
 *          batch drew since.
 *          A draw the device cannot run at all, colour and depth in the
 *          same bytes, a stencil its depth's words do not hold apart or
 *          that a destination alpha drawn apart would run twice, a fog
 *          table, alpha planes a blend or depth test reads, a slope term
 *          in the depth bias, which the depth the shader writes leaves
 *          the device's own no part in, a raster operation, or a
 *          fixed-function blend by a constant's colour and by its alpha
 *          apart, which the device's one constant cannot hold, is
 *          refused, and the renderer draws it in memory, that draw
 *          alone. A depth above other bits of its word, as 24 bits over
 *          a stencil byte, is written back into its bits alone; a
 *          stencil draw's copy holds the stencil byte too, and draws
 *          without the stencil share it. A target whose destination
 *          widens with zero bits has a copy of its own that holds its
 *          pixels so.
 *
 *          Approximate: dithering comes before the blend, which is
 *          fixed function at 8 bits a channel, and 32-bit depth keeps 24
 *          bits.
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
#include "gfx3d_device.h"
#include "gfx3d_texcache.h"
#include "gfx3d_shader.h"

#define GPU_MAX_SURFACES   32
#define GPU_BATCH_FLOATS   (3 * 8192 * GFX3D_VERTEX_FLOATS)
#define GPU_STAGING_BYTES  ((size_t) 4 << 20) /* of texture rows decoded at a time */
#define GPU_TEXEL_BYTES    8
#define GPU_PAGE_LOG2      11
#define GPU_MAX_PAGES      16
#define GPU_TEXTURE_BUDGET ((size_t) 256 << 20) /* page bytes textures keep across synchronizes */

/* The shaders take the codes of gfx3d.h. */
#define GPU_SAME(a, b) _Static_assert((int) (a) == (int) (b), #a " must equal " #b)

GPU_SAME(SH_MASK_CUT, GFX3D_TEXEL_ALPHA_CUT);
GPU_SAME(SH_MASK_EDGE, GFX3D_TEXEL_ALPHA_EDGE);
GPU_SAME(SH_MASK_MSB, GFX3D_TEXEL_ALPHA_MSB);
GPU_SAME(SH_ALPHA_TEXEL, GFX3D_ALPHA_TEXEL);
GPU_SAME(SH_COLOR_INVERT, GFX3D_COLOR_INVERT);
GPU_SAME(SH_COLOR_INVERT_ALPHA, GFX3D_COLOR_INVERT_ALPHA);
GPU_SAME(SH_COLOR_OPAQUE, GFX3D_COLOR_OPAQUE);
GPU_SAME(SH_ALPHA_DIFFUSE, GFX3D_ALPHA_DIFFUSE);
GPU_SAME(SH_FILTER_NEAREST, GFX3D_FILTER_NEAREST);
GPU_SAME(SH_FILTER_DISCARD, GFX3D_FILTER_DISCARD);
GPU_SAME(SH_MIP_NONE, GFX3D_MIP_NONE);
GPU_SAME(SH_MIP_NEAREST, GFX3D_MIP_NEAREST);
GPU_SAME(SH_MIP_FLOOR, GFX3D_MIP_FLOOR);
GPU_SAME(SH_WRAP_MIRROR, GFX3D_WRAP_MIRROR);
GPU_SAME(SH_WRAP_MIRROR_COMPLEMENT, GFX3D_WRAP_MIRROR_COMPLEMENT);
GPU_SAME(SH_WRAP_CLAMP, GFX3D_WRAP_CLAMP);
GPU_SAME(SH_WRAP_BORDER, GFX3D_WRAP_BORDER);
GPU_SAME(SH_WRAP_MIRROR_ONCE, GFX3D_WRAP_MIRROR_ONCE);
GPU_SAME(SH_WRAP_MIRROR_ONCE_BORDER, GFX3D_WRAP_MIRROR_ONCE_BORDER);
GPU_SAME(SH_WRAP_CLAMP_GL, GFX3D_WRAP_CLAMP_GL);
GPU_SAME(SH_WRAP_MIRROR_ONCE_GL, GFX3D_WRAP_MIRROR_ONCE_GL);
GPU_SAME(SH_CMP_NEVER, GFX3D_CMP_NEVER);
GPU_SAME(SH_CMP_LESS, GFX3D_CMP_LESS);
GPU_SAME(SH_CMP_EQUAL, GFX3D_CMP_EQUAL);
GPU_SAME(SH_CMP_LESS_EQUAL, GFX3D_CMP_LESS_EQUAL);
GPU_SAME(SH_CMP_GREATER, GFX3D_CMP_GREATER);
GPU_SAME(SH_CMP_NOT_EQUAL, GFX3D_CMP_NOT_EQUAL);
GPU_SAME(SH_CMP_GREATER_EQUAL, GFX3D_CMP_GREATER_EQUAL);
GPU_SAME(SH_SOURCE_ZERO, GFX3D_SOURCE_ZERO);
GPU_SAME(SH_SOURCE_ITERATED, GFX3D_SOURCE_ITERATED);
GPU_SAME(SH_SOURCE_COLOR0, GFX3D_SOURCE_COLOR0);
GPU_SAME(SH_SOURCE_COLOR1, GFX3D_SOURCE_COLOR1);
GPU_SAME(SH_SOURCE_TEXEL, GFX3D_SOURCE_TEXEL);
GPU_SAME(SH_SOURCE_NEXT_STAGE, GFX3D_SOURCE_NEXT_STAGE);
GPU_SAME(SH_SOURCE_TEXTURE, GFX3D_SOURCE_TEXTURE);
GPU_SAME(SH_SOURCE_DEPTH, GFX3D_SOURCE_DEPTH);
GPU_SAME(SH_SOURCE_SELECTED, GFX3D_SOURCE_SELECTED);
GPU_SAME(SH_SOURCE_COLOR, GFX3D_SOURCE_COLOR);
GPU_SAME(SH_SOURCE_FOG_COLOR, GFX3D_SOURCE_FOG_COLOR);
GPU_SAME(SH_SOURCE_LOD_FRACTION, GFX3D_SOURCE_LOD_FRACTION);
GPU_SAME(SH_SOURCE_FOG, GFX3D_SOURCE_FOG);
GPU_SAME(SH_SOURCE_DETAIL, GFX3D_SOURCE_DETAIL);
GPU_SAME(SH_DEST_ALPHA_RESULT, GFX3D_DEST_ALPHA_RESULT);
GPU_SAME(SH_DEST_ALPHA_ZERO, GFX3D_DEST_ALPHA_ZERO);
GPU_SAME(SH_DEST_ALPHA_ONE, GFX3D_DEST_ALPHA_ONE);
GPU_SAME(SH_DEST_ALPHA_SRC, GFX3D_DEST_ALPHA_SRC);
GPU_SAME(SH_DEST_ALPHA_INV_SRC, GFX3D_DEST_ALPHA_INV_SRC);
GPU_SAME(SH_DEST_ALPHA_DST, GFX3D_DEST_ALPHA_DST);
GPU_SAME(SH_DEST_ALPHA_INV_DST, GFX3D_DEST_ALPHA_INV_DST);
GPU_SAME(SH_DEST_ALPHA_ADD, GFX3D_DEST_ALPHA_ADD);
GPU_SAME(SH_BLEND_ZERO, GFX3D_BLEND_ZERO);
GPU_SAME(SH_BLEND_ONE, GFX3D_BLEND_ONE);
GPU_SAME(SH_BLEND_SRC_COLOR, GFX3D_BLEND_SRC_COLOR);
GPU_SAME(SH_BLEND_INV_SRC_COLOR, GFX3D_BLEND_INV_SRC_COLOR);
GPU_SAME(SH_BLEND_SRC_ALPHA, GFX3D_BLEND_SRC_ALPHA);
GPU_SAME(SH_BLEND_INV_SRC_ALPHA, GFX3D_BLEND_INV_SRC_ALPHA);
GPU_SAME(SH_BLEND_DST_ALPHA, GFX3D_BLEND_DST_ALPHA);
GPU_SAME(SH_BLEND_INV_DST_ALPHA, GFX3D_BLEND_INV_DST_ALPHA);
GPU_SAME(SH_BLEND_DST_COLOR, GFX3D_BLEND_DST_COLOR);
GPU_SAME(SH_BLEND_INV_DST_COLOR, GFX3D_BLEND_INV_DST_COLOR);
GPU_SAME(SH_BLEND_SRC_ALPHA_SATURATE, GFX3D_BLEND_SRC_ALPHA_SATURATE);
GPU_SAME(SH_BLEND_PREFOG_COLOR, GFX3D_BLEND_PREFOG_COLOR);
GPU_SAME(SH_BLEND_CONST_COLOR, GFX3D_BLEND_CONST_COLOR);
GPU_SAME(SH_BLEND_INV_CONST_COLOR, GFX3D_BLEND_INV_CONST_COLOR);
GPU_SAME(SH_BLEND_CONST_ALPHA, GFX3D_BLEND_CONST_ALPHA);
GPU_SAME(SH_BLEND_INV_CONST_ALPHA, GFX3D_BLEND_INV_CONST_ALPHA);
GPU_SAME(SH_BLEND_OP_ADD, GFX3D_BLEND_OP_ADD);
GPU_SAME(SH_BLEND_OP_SUBTRACT, GFX3D_BLEND_OP_SUBTRACT);
GPU_SAME(SH_BLEND_OP_REVERSE_SUBTRACT, GFX3D_BLEND_OP_REVERSE_SUBTRACT);
GPU_SAME(SH_BLEND_OP_MIN, GFX3D_BLEND_OP_MIN);
GPU_SAME(SH_BLEND_OP_MAX, GFX3D_BLEND_OP_MAX);
GPU_SAME(SH_BLEND_OP_ADD_SIGNED, GFX3D_BLEND_OP_ADD_SIGNED);
GPU_SAME(SH_BLEND_OP_REVERSE_SUBTRACT_SIGNED, GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED);
_Static_assert(GFX3D_SOURCE_DETAIL < (1 << SH_OPERAND_ALPHA), "a source fits an operand's bits");
GPU_SAME(SH_PRODUCT_ROUND, GFX3D_PRODUCT_ROUND);
GPU_SAME(SH_PRODUCT_SHIFT, GFX3D_PRODUCT_SHIFT);
GPU_SAME(SH_PRODUCT_TRUNCATE, GFX3D_PRODUCT_TRUNCATE);
GPU_SAME(SH_PARITY_ANY, GFX3D_PARITY_ANY);
GPU_SAME(SH_PARITY_ODD, GFX3D_PARITY_ODD);
GPU_SAME(SH_PARITY_EVEN, GFX3D_PARITY_EVEN);
GPU_SAME(SH_FLIP_NEVER, GFX3D_FLIP_NEVER);
GPU_SAME(SH_FLIP_ODD, GFX3D_FLIP_ODD);
GPU_SAME(SH_FLIP_EVEN, GFX3D_FLIP_EVEN);
GPU_SAME(SH_MAX_TEXTURES, GFX3D_GPU_TEXTURES);
GPU_SAME(SH_RC_ZERO, GFX3D_RC_ZERO);
GPU_SAME(SH_RC_CONSTANT0, GFX3D_RC_CONSTANT0);
GPU_SAME(SH_RC_CONSTANT1, GFX3D_RC_CONSTANT1);
GPU_SAME(SH_RC_FOG, GFX3D_RC_FOG);
GPU_SAME(SH_RC_PRIMARY, GFX3D_RC_PRIMARY);
GPU_SAME(SH_RC_SECONDARY, GFX3D_RC_SECONDARY);
GPU_SAME(SH_RC_TEXTURE0, GFX3D_RC_TEXTURE0);
GPU_SAME(SH_RC_TEXTURE1, GFX3D_RC_TEXTURE1);
GPU_SAME(SH_RC_SPARE0, GFX3D_RC_SPARE0);
GPU_SAME(SH_RC_SPARE1, GFX3D_RC_SPARE1);
GPU_SAME(SH_RC_SPARE0_PLUS_SECONDARY, GFX3D_RC_SPARE0_PLUS_SECONDARY);
GPU_SAME(SH_RC_E_TIMES_F, GFX3D_RC_E_TIMES_F);
GPU_SAME(SH_RC_TEXTURE2, GFX3D_RC_TEXTURE2);
GPU_SAME(SH_RC_CONSTANT2, GFX3D_RC_CONSTANT2);
GPU_SAME(SH_RC_REGISTERS, GFX3D_RC_REGISTERS);
GPU_SAME(SH_RC_UNSIGNED_IDENTITY, GFX3D_RC_UNSIGNED_IDENTITY);
GPU_SAME(SH_RC_UNSIGNED_INVERT, GFX3D_RC_UNSIGNED_INVERT);
GPU_SAME(SH_RC_EXPAND_NORMAL, GFX3D_RC_EXPAND_NORMAL);
GPU_SAME(SH_RC_EXPAND_NEGATE, GFX3D_RC_EXPAND_NEGATE);
GPU_SAME(SH_RC_HALF_BIAS_NORMAL, GFX3D_RC_HALF_BIAS_NORMAL);
GPU_SAME(SH_RC_HALF_BIAS_NEGATE, GFX3D_RC_HALF_BIAS_NEGATE);
GPU_SAME(SH_RC_SIGNED_IDENTITY, GFX3D_RC_SIGNED_IDENTITY);
GPU_SAME(SH_RC_SIGNED_NEGATE, GFX3D_RC_SIGNED_NEGATE);
GPU_SAME(SH_RC_SCALE_ONE, GFX3D_RC_SCALE_ONE);
GPU_SAME(SH_RC_SCALE_TWO, GFX3D_RC_SCALE_TWO);
GPU_SAME(SH_RC_SCALE_FOUR, GFX3D_RC_SCALE_FOUR);
GPU_SAME(SH_RC_SCALE_HALF, GFX3D_RC_SCALE_HALF);
GPU_SAME(SH_RC_UNSIGNED, GFX3D_RC_UNSIGNED);
GPU_SAME(SH_RC_STAGES, GFX3D_RC_STAGES);
_Static_assert(GFX3D_RC_CONSTANTS <= 4, "the register combiner's constants fit rc_constants");
GPU_SAME(SH_MAX_CLIP_RECTS, GFX3D_MAX_CLIP_RECTS);
GPU_SAME(SH_COMBINE_KEYS, GFX3D_COMBINE_KEYS);
GPU_SAME(SH_DEPTH_W_FLOAT16, GFX3D_DEPTH_W_FLOAT16);
GPU_SAME(SH_DEPTH_W_FLOAT, GFX3D_DEPTH_W_FLOAT);
GPU_SAME(SH_DEPTH_W_FIXED, GFX3D_DEPTH_W_FIXED);

typedef gfx3d_rect_t rect_t;

typedef gfx3d_range_t span_t;

/* A GPU copy of part of a colour target or a depth buffer. */
typedef struct surface_t {
    int            in_use;
    int            is_depth;
    gfx3d_buffer_t buffer;
    unsigned int   bytes;         /* per pixel */
    gfx3d_format_t format;        /* colour */
    int            zero_extend;   /* colour: the copy holds the pixels widened with zero bits */
    unsigned int   bits;          /* depth */
    unsigned int   shift;         /* depth: its lowest bit in the word */
    int            stencil;       /* depth: the copy holds the stencil byte too */
    unsigned int   stencil_shift; /* depth: the stencil's lowest bit in the word */
    rect_t         valid;         /* region the copy holds; empty when video memory holds the only copy */
    rect_t         reach;         /* colour: what batches drawn into it reached; kept when the copy is dropped */
    int            width, height;
    int            dirty;      /* drawn since video memory last matched */
    rect_t         drawn;      /* what was drawn into it that no read-back has taken; empty with none, or one in flight */
    int            blended;    /* blended into since the upload: the copy holds what memory will not */
    uint32_t       write_mask; /* every colour write mask drawn with since the upload */
    unsigned int   used;       /* epoch of the last use */
    unsigned int   checked;    /* epoch at which video memory matched the snapshot */
    uint8_t       *snapshot;   /* video memory under valid, row after row, when it last matched */
    size_t         snapshot_size;
    void          *image;
    void          *written; /* colour: r g b a set where byte 0 1 2 3 of the pixel was written */
} surface_t;

/* The Draw block of gfx3d_draw.glsl, std140. */
typedef struct draw_t {
    int32_t  target_bits[4];
    int32_t  dither_bits[4];
    int32_t  fog_color[4];
    int32_t  sampling[GFX3D_GPU_TEXTURES][4];
    int32_t  stage_mode[GFX3D_GPU_TEXTURES][4];
    float    stage_lod[GFX3D_GPU_TEXTURES][4];
    int32_t  stage_levels[GFX3D_GPU_TEXTURES][4];
    int32_t  stage_detail[GFX3D_GPU_TEXTURES][4];
    int32_t  units_rgb[4];
    int32_t  units_alpha[4];
    int32_t  flips[4];
    uint32_t colors[4];
    uint32_t borders[4];
    int32_t  clip_rects[GFX3D_MAX_CLIP_RECTS][4];
    int32_t  clip_mode[4];
    uint32_t rc_stages[GFX3D_RC_STAGES][4];
    uint32_t rc_final[4];
    uint32_t rc_constants[4];
    uint32_t fog_entries[8][4];
    uint32_t combine_keys[GFX3D_COMBINE_KEYS][4];
    uint32_t stipple_rows[8][4];
    float    size[2];
    int32_t  target_mix, gouraud, textures, product, alpha_mask, diffuse_texel;
    int32_t  specular, fog, alpha_test, alpha_func, alpha_ref, alpha_test_input, alpha_out, dither, round_half, quantize;
    uint32_t zero_extend;
    int32_t  register_combine, rc_stage_count, rc_precision;
    float    depth_scale, depth_unit;
    int32_t  depth_max;
    float    y_dir;
    int32_t  color_op;
    int32_t  fog_table;
    int32_t  depth_source, depth_bias, depth_from_constant;
    uint32_t depth_constant;
    int32_t  alpha_in_depth, dest_alpha;
    int32_t  shader_blend, blend_src, blend_dst, blend_op, blend_product, blend_wrap, dither_subtract;
    int32_t  stipple;
    uint32_t blend_color;
} draw_t;
_Static_assert(sizeof(draw_t) <= GFX3D_MAX_UNIFORMS, "a draw's uniforms fit a queued draw");

/* How the GPU writes the destination's alpha: the alpha blend factors and operation, and the shader's alpha. */
typedef struct alpha_write_t {
    gfx3d_blend_t    src, dst;
    gfx3d_blend_op_t op;
    int              shader;
} alpha_write_t;

/* An image that decoded textures share. */
typedef struct page_t {
    void         *image; /* kept while empty, until the next settle */
    gfx3d_atlas_t atlas;
    unsigned int  log2_size;
    int           entries;
} page_t;

/* A texture decoded into a page: level 0 at the top of its block, each level below the one before. */
typedef struct texture_t {
    gfx3d_cached_t cached; /* first: what the cache keeps of it */
    page_t        *page;
    gfx3d_block_t  block;
} texture_t;

typedef struct setup_t {
    surface_t *color;
    surface_t *depth;
    texture_t *texture[GFX3D_GPU_TEXTURES];         /* those of the stages that sample */
    float      texture_attr[GFX3D_GPU_TEXTURES][4]; /* the texture vertex attribute of each stage */
    rect_t     clip;
    span_t     color_span, depth_span; /* video memory the draws write */
    int        split_alpha;            /* the destination alpha goes in a draw of its own */
    int        feedback;               /* the draws sample what they write: one triangle at a time */
    int        shader_blend;           /* the draws blend in the shader against the destination copy */
    rect_t     since_copy;             /* what the batch drew since the copy, which no draw after may meet */
} setup_t;

/* A read-back: the copies it takes, each with the rectangle taken and where its bytes start. */
typedef struct pending_t {
    surface_t *surface[GPU_MAX_SURFACES];
    rect_t     r[GPU_MAX_SURFACES];
    size_t     at[GPU_MAX_SURFACES];
    int        n; /* 0: none */
} pending_t;

typedef struct gpu_t {
    gfx3d_memory_t        mem;
    const gfx3d_device_t *device;
    void                 *dev;

    uint8_t *staging; /* pixels on their way to the device */
    size_t   staging_size;
    uint8_t *readback; /* and back */
    size_t   readback_size;

    surface_t surfaces[GPU_MAX_SURFACES];

    page_t           pages[GPU_MAX_PAGES];
    const texture_t *taken[GFX3D_GPU_TEXTURES]; /* by the draw being begun, which eviction leaves */
    gfx3d_texcache_t cache;
    size_t           texture_bytes; /* of the pages, in the blocks textures take */

    unsigned int  epoch; /* advances whenever video memory may change */
    int           live;  /* the GPU holds copies of video memory */
    int           batch; /* batch_state and setup describe the vertices */
    gfx3d_state_t batch_state;
    setup_t       setup;
    float        *batch_vertices;
    size_t        batch_floats;
    void         *destination; /* the copy of the target a shader blend reads */
    int           destination_width, destination_height;

    gfx3d_transfers_t transfers;
    pending_t         pending; /* a read-back in flight, its bytes in pending_bytes; its copies stay dirty until it lands */
    uint8_t          *pending_bytes;
    size_t            pending_bytes_size;
} gpu_t;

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

static rect_t
rect_intersect(const rect_t *a, const rect_t *b)
{
    rect_t r;

    r.left   = (a->left > b->left) ? a->left : b->left;
    r.top    = (a->top > b->top) ? a->top : b->top;
    r.right  = (a->right < b->right) ? a->right : b->right;
    r.bottom = (a->bottom < b->bottom) ? a->bottom : b->bottom;
    return r;
}

/* The union of two rectangles either of which may be empty. */
static rect_t
rect_cover(const rect_t *a, const rect_t *b)
{
    return rect_empty(a) ? *b : (rect_empty(b) ? *a : rect_union(a, b));
}

static int
span_overlaps(const span_t *a, const span_t *b)
{
    return (a->begin < b->end) && (b->begin < a->end);
}

/* Bytes the rows of a rectangle cover in a buffer: for a tiled one, the bands of tiles they cross; for one in a
   Morton order, all of it; for one in a swizzle, the groups of bytes of its blocks. */
static span_t
span_of(const gfx3d_buffer_t *b, unsigned int bytes, const rect_t *r)
{
    span_t s = { 0, 0 };

    if (!rect_empty(r))
        gfx3d_buffer_span(b, bytes, r->left, r->top, r->right - 1, r->bottom - 1, &s.begin, &s.end);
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
        { GFX3D_FMT_RGBA8888, SH_MIX_CHANNELS,  { 8, 8, 8, 8 } },
        { GFX3D_FMT_AI44,     SH_MIX_INTENSITY, { 4, 4, 4, 4 } },
        { GFX3D_FMT_A8,       SH_MIX_CHANNELS,  { 0, 0, 0, 8 } },
        { GFX3D_FMT_Y8,       SH_MIX_LUMA,      { 8, 8, 8, 0 } },
        { GFX3D_FMT_R8,       SH_MIX_CHANNELS,  { 8, 0, 0, 0 } },
        { GFX3D_FMT_B8,       SH_MIX_CHANNELS,  { 0, 0, 8, 0 } },
        { GFX3D_FMT_G8B8,     SH_MIX_CHANNELS,  { 0, 8, 8, 0 } }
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

/* scale is 2^bits; both ways exact up to 24 bits. Rounded in double: from 2^23 a float holds no half, and an odd z
   plus 0.5 would round up to the even one above. */
static inline uint32_t
from_depth(float d, float scale, uint32_t zmax)
{
    const double z = (double) d * scale + 0.5;

    return (z <= 0.0) ? 0 : ((z >= (double) zmax) ? zmax : (uint32_t) z);
}

static uint32_t
depth_max(unsigned int bits)
{
    return (bits >= 32) ? 0xffffffff : ((1u << bits) - 1);
}

static int
uses_source_alpha(gfx3d_blend_t f)
{
    return (f == GFX3D_BLEND_SRC_ALPHA) || (f == GFX3D_BLEND_INV_SRC_ALPHA) || (f == GFX3D_BLEND_SRC_ALPHA_SATURATE);
}

/* Whether the blend reads the destination's colour, which fixed function reads as it is stored. */
static int
blend_reads_dest_color(const gfx3d_state_t *st)
{
    return st->blend
        && ((st->blend_dst != GFX3D_BLEND_ZERO) || (st->blend_src == GFX3D_BLEND_DST_COLOR) || (st->blend_src == GFX3D_BLEND_INV_DST_COLOR)
            || (st->blend_op == GFX3D_BLEND_OP_MIN) || (st->blend_op == GFX3D_BLEND_OP_MAX) || gfx3d_blend_op_signed(st->blend_op));
}

/* Whether the device blends the state in the shader, against a copy of the target: blends fixed function cannot do
   as the interpreter does them, or not within a step of it, as it does truncated products, and the signed
   operations, which it has not. */
static int
shader_blended(const gfx3d_state_t *st)
{
    return st->blend
        && (st->blend_wrap || (st->blend_product == GFX3D_PRODUCT_SHIFT) || (st->blend_src == GFX3D_BLEND_PREFOG_COLOR)
            || (st->blend_dst == GFX3D_BLEND_PREFOG_COLOR) || (st->dither_subtract && blend_reads_dest_color(st))
            || gfx3d_blend_op_signed(st->blend_op));
}

/* Whether a blend factor weighs by each channel of the blend's constant, or by its alpha in every channel. */
static int
weighs_constant_color(gfx3d_blend_t f)
{
    return (f == GFX3D_BLEND_CONST_COLOR) || (f == GFX3D_BLEND_INV_CONST_COLOR);
}

static int
weighs_constant_alpha(gfx3d_blend_t f)
{
    return (f == GFX3D_BLEND_CONST_ALPHA) || (f == GFX3D_BLEND_INV_CONST_ALPHA);
}

/* The factor fixed function weighs by for a blend factor: a device has one constant colour and no constant alpha
   (SDL_gpu), so a factor of the alpha weighs by the constant colour of that alpha in every channel. */
static uint8_t
device_factor(gfx3d_blend_t f)
{
    if (weighs_constant_alpha(f))
        return (uint8_t) ((f == GFX3D_BLEND_CONST_ALPHA) ? GFX3D_BLEND_CONST_COLOR : GFX3D_BLEND_INV_CONST_COLOR);
    return (uint8_t) f;
}

/* The constant fixed function weighs by under device_factor: the blend's own, or its alpha in every channel where no
   factor weighs by its colour. */
static uint32_t
device_constant(const gfx3d_state_t *st)
{
    if (weighs_constant_color(st->blend_src) || weighs_constant_color(st->blend_dst))
        return st->blend_color;
    return gfx3d_constant_factor(GFX3D_BLEND_CONST_ALPHA, st->blend_color);
}

/* Whether device_constant serves every factor of the blend: none weighs by the constant's alpha in every channel, or
   that is the constant itself. */
static int
constant_drawable(const gfx3d_state_t *st)
{
    return !(weighs_constant_alpha(st->blend_src) || weighs_constant_alpha(st->blend_dst))
        || (device_constant(st) == gfx3d_constant_factor(GFX3D_BLEND_CONST_ALPHA, st->blend_color));
}

/* How the GPU writes the destination's alpha; 0 when the shader would have to change an alpha the colour blend
   still needs. */
static int
alpha_write_of(const gfx3d_state_t *st, alpha_write_t *w)
{
    const int needed = st->blend && (uses_source_alpha(st->blend_src) || uses_source_alpha(st->blend_dst));

    w->src    = GFX3D_BLEND_ONE;
    w->dst    = GFX3D_BLEND_ZERO;
    w->op     = GFX3D_BLEND_OP_ADD;
    w->shader = SH_ALPHA_OUT_KEEP;
    if (shader_blended(st)) /* the shader writes the alpha it leaves */
        return 1;
    switch (st->dest_alpha) {
        case GFX3D_DEST_ALPHA_RESULT:
            if (st->blend) {
                w->src = st->blend_src;
                w->dst = st->blend_dst;
                w->op  = st->blend_op;
            }
            return 1;
        case GFX3D_DEST_ALPHA_ZERO:
            w->src = GFX3D_BLEND_ZERO;
            return 1;
        case GFX3D_DEST_ALPHA_DST:
            w->src = GFX3D_BLEND_ZERO;
            w->dst = GFX3D_BLEND_ONE;
            return 1;
        case GFX3D_DEST_ALPHA_ONE:
            w->shader = SH_ALPHA_OUT_ONE;
            return !needed;
        case GFX3D_DEST_ALPHA_INV_SRC:
            w->shader = SH_ALPHA_OUT_INVERT;
            return !needed;
        case GFX3D_DEST_ALPHA_INV_DST:
            w->shader = SH_ALPHA_OUT_ONE;
            w->src    = GFX3D_BLEND_INV_DST_ALPHA;
            return !needed;
        case GFX3D_DEST_ALPHA_ADD:
            w->dst = GFX3D_BLEND_ONE; /* a unorm target saturates */
            return 1;
        default: /* the alpha going into the blend */
            return 1;
    }
}

/* ---- Commands ---- */

/* Runs what the device was given and waits for it. */
static void
submit(gpu_t *v)
{
    v->device->finish(v->dev);
}

/* A buffer of the backend's own of at least size bytes; NULL when it cannot grow. */
static uint8_t *
reserve(uint8_t **buffer, size_t *buffer_size, size_t size)
{
    uint8_t *grown;

    if (size <= *buffer_size)
        return *buffer;
    grown = (uint8_t *) realloc(*buffer, size);
    if (!grown)
        return NULL;
    *buffer      = grown;
    *buffer_size = size;
    return grown;
}

/* ---- GPU copies of video memory ---- */

/* Calls run(v, s, x, y, bytes, count, priv) for each run of r's pixels that lie together in memory, with the part of
   it inside the memory. */
typedef void (*run_t)(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv);

static void
for_each_run(gpu_t *v, surface_t *s, const rect_t *r, run_t run, void *priv)
{
    for (int y = r->top; y < r->bottom; y++)
        for (int x = r->left, n; x < r->right; x += n) {
            const uint64_t begin = gfx3d_address(&s->buffer, x, y, s->bytes);
            uint64_t       end;

            n   = gfx3d_run(&s->buffer, x, r->right, s->bytes);
            end = begin + (uint64_t) n * s->bytes;
            if (end > v->mem.size)
                end = v->mem.size;
            /* a page at a time, where the memory's pages put them */
            for (uint64_t at = begin, count; at < end; at += count) {
                count = gfx3d_memory_run(&v->mem, (uint32_t) at, (uint32_t) (end - at));
                run(v, s, x + (int) ((at - begin) / s->bytes), y, gfx3d_memory_ptr(&v->mem, (uint32_t) at), (size_t) count, priv);
            }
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
snap_run(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    (void) v;
    (void) priv;
    memcpy(snapshot_at(s, x, y), bytes, count);
}

/* Keeps what video memory holds under the copy, to find what changes behind it. */
static void
snap(gpu_t *v, surface_t *s)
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
changed_run(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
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
changed(gpu_t *v, surface_t *s)
{
    rect_t r = { 0, 0, 0, 0 };

    if (s->snapshot)
        for_each_run(v, s, &s->valid, changed_run, &r);
    else
        r = s->valid;
    return r;
}

/* The image a copy keeps. */
static gfx3d_image_kind_t
copy_kind(const surface_t *s)
{
    return !s->is_depth ? GFX3D_IMAGE_COLOR : (s->stencil ? GFX3D_IMAGE_DEPTH_STENCIL : GFX3D_IMAGE_DEPTH);
}

/* Pixels of a rectangle as the copy holds them, row after row, as its image takes them, and for colour the written
   mask after them. */
typedef struct image_t {
    rect_t   r;
    size_t   size; /* bytes of a pixel */
    uint8_t *pixels;
    uint8_t *written;
} image_t;

static inline size_t
image_index(const image_t *im, int x, int y)
{
    return ((size_t) (y - im->r.top) * (size_t) (im->r.right - im->r.left) + (size_t) (x - im->r.left)) * im->size;
}

/* The bits of an unpacked colour a colour copy holds: those a target widened with zero bits keeps; all. */
static uint32_t
copy_mask(const surface_t *s)
{
    return s->zero_extend ? gfx3d_zero_extend_mask(s->format) : 0xffffffff;
}

static void
stage_run(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im   = (const image_t *) priv;
    uint8_t       *out  = im->pixels + image_index(im, x, y);
    const uint32_t zmax = depth_max(s->bits);
    const float    unit = (float) ldexp(1.0, -(int) s->bits);

    (void) v;
    for (size_t i = 0; (i + s->bytes) <= count; i += s->bytes, out += im->size) {
        const uint32_t p = gfx3d_load_le(bytes + i, s->bytes);
        uint32_t       c;
        float          d;

        if (s->is_depth) {
            d = to_depth((p >> s->shift) & zmax, unit);
            memcpy(out, &d, sizeof(d));
            if (s->stencil) {
                const uint32_t stencil = (p >> s->stencil_shift) & 0xff;

                memcpy(out + 4, &stencil, sizeof(stencil));
            }
            continue;
        }
        c      = gfx3d_unpack_color(s->format, p, NULL) & copy_mask(s);
        out[0] = (uint8_t) (c >> 16);
        out[1] = (uint8_t) (c >> 8);
        out[2] = (uint8_t) c;
        out[3] = (uint8_t) (c >> 24);
    }
}

/* Video memory under r as the copy holds it, 0 beyond the memory. */
static void
stage_pixels(gpu_t *v, surface_t *s, const rect_t *r, uint8_t *out)
{
    image_t im;

    im.r       = *r;
    im.size    = gfx3d_pixel_bytes(copy_kind(s));
    im.pixels  = out;
    im.written = NULL;
    if (surface_span(s, r).end > v->mem.size)
        memset(out, 0, (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * im.size);
    for_each_run(v, s, r, stage_run, &im);
}

/* Copies video memory under r into the copy. */
static void
upload(gpu_t *v, surface_t *s, const rect_t *r)
{
    const size_t size = (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * gfx3d_pixel_bytes(copy_kind(s));

    if (rect_empty(r) || !reserve(&v->staging, &v->staging_size, size))
        return;
    stage_pixels(v, s, r, v->staging);
    v->device->upload(v->dev, s->image, r, v->staging);
    v->transfers.uploaded += (uint64_t) (r->right - r->left) * (uint64_t) (r->bottom - r->top) * s->bytes;
}

static void
clear_written(gpu_t *v, surface_t *s)
{
    static const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const rect_t       all     = { 0, 0, s->width, s->height };

    if (!s->is_depth)
        v->device->clear(v->dev, s->written, &all, zero);
}

static void
free_images(gpu_t *v, surface_t *s)
{
    v->device->release(v->dev, s->image);
    v->device->release(v->dev, s->written);
    s->image   = NULL;
    s->written = NULL;
    s->width   = 0;
    s->height  = 0;
}

/* Makes the images at least width by height and hold r, with what they held lost. */
static int
allocate(gpu_t *v, surface_t *s, const rect_t *r, int width, int height)
{
    if (r->right > width)
        width = r->right;
    if (r->bottom > height)
        height = r->bottom;
    if (s->image && (width <= s->width) && (height <= s->height))
        return 1;
    /* power-of-two sizes keep the mapping from pixels to clip coordinates exact */
    width  = next_pow2((width > s->width) ? width : s->width);
    height = next_pow2((height > s->height) ? height : s->height);
    if ((width > GFX3D_DEVICE_MAX_SIZE) || (height > GFX3D_DEVICE_MAX_SIZE))
        return 0;
    free_images(v, s);
    s->image = v->device->image(v->dev, copy_kind(s), width, height);
    if (!s->is_depth)
        s->written = v->device->image(v->dev, GFX3D_IMAGE_COLOR, width, height);
    if (!s->image || (!s->is_depth && !s->written)) {
        free_images(v, s);
        return 0;
    }
    s->width  = width;
    s->height = height;
    return 1;
}

/* The bytes of each pixel the copy wrote, of those its write masks let through, the bits its format packs as 0
   stored 0, as software stores them. */
static void
store_color_run(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im        = (const image_t *) priv;
    const uint8_t *color     = im->pixels + image_index(im, x, y);
    const uint8_t *written   = im->written + image_index(im, x, y);
    const uint32_t keep_mask = ((s->bytes >= 4) ? 0xffffffff : ((1u << (8 * s->bytes)) - 1)) & s->write_mask;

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

/* The depth bits of each word, and the stencil's of a copy that holds it. */
static void
store_depth_run(gpu_t *v, surface_t *s, int x, int y, uint8_t *bytes, size_t count, void *priv)
{
    const image_t *im    = (const image_t *) priv;
    const uint8_t *depth = im->pixels + image_index(im, x, y);
    const uint32_t zmax  = depth_max(s->bits);
    const uint32_t held  = (zmax << s->shift) | (s->stencil ? (0xffu << s->stencil_shift) : 0);
    const float    scale = (float) ldexp(1.0, (int) s->bits);

    (void) v;
    for (size_t i = 0; (i + s->bytes) <= count; i += s->bytes, depth += im->size) {
        uint32_t word;
        uint32_t stencil;
        float    d;

        memcpy(&d, depth, sizeof(d));
        word = from_depth(d, scale, zmax) << s->shift;
        if (s->stencil) {
            memcpy(&stencil, depth + 4, sizeof(stencil));
            word |= (stencil & 0xff) << s->stencil_shift;
        }
        gfx3d_store_le(bytes + i, s->bytes, (gfx3d_load_le(bytes + i, s->bytes) & ~held) | word);
    }
}

static size_t
rect_pixels(const rect_t *r)
{
    return (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top);
}

/* Puts a read-back of r of the copy, laid out as image_t, into video memory. */
static void
store(gpu_t *v, surface_t *s, const rect_t *r, uint8_t *pixels)
{
    image_t im;

    im.r       = *r;
    im.size    = gfx3d_pixel_bytes(copy_kind(s));
    im.pixels  = pixels;
    im.written = pixels + rect_pixels(r) * im.size;
    for_each_run(v, s, r, s->is_depth ? store_depth_run : store_color_run, &im);
    for (int y = r->top; (y < r->bottom) && v->mem.written; y++)
        gfx3d_row_written(&v->mem, &s->buffer, y, r->left, r->right, s->bytes);
}

/* Bytes a read-back of r of the copy takes: the image, and for colour its written mask. */
static size_t
readback_size(const surface_t *s, const rect_t *r)
{
    return rect_pixels(r) * gfx3d_pixel_bytes(copy_kind(s)) * (s->is_depth ? 1 : 2);
}

static void
drop(surface_t *s)
{
    s->valid.left = s->valid.top = s->valid.right = s->valid.bottom = 0;
    s->dirty                                                        = 0;
    s->drawn                                                        = (rect_t) { 0, 0, 0, 0 };
    s->blended                                                      = 0;
    s->write_mask                                                   = 0;
}

/* Whether a write-back over range, or over everything when it is NULL, takes the copy: one that holds drawing no
   read-back has taken. */
static int
selected(const surface_t *s, const span_t *range)
{
    const span_t ss = surface_span(s, &s->valid);

    return s->in_use && !rect_empty(&s->drawn) && (!range || span_overlaps(&ss, range));
}

/* Marks r of the copy drawn into: video memory lacks it until a read-back. */
static void
mark_drawn(surface_t *s, const rect_t *r)
{
    s->dirty = 1;
    s->drawn = rect_cover(&s->drawn, r);
}

/* Downloads what was drawn into the copies over range, or into all of them when it is NULL, into bytes of a read-back
   of the pending ones; their number, 0 when there are none or no memory for them. */
static int
read_back(gpu_t *v, const span_t *range, uint8_t **bytes, size_t *size, pending_t *p)
{
    size_t total = 0;

    p->n = 0;
    for (int i = 0; i < GPU_MAX_SURFACES; i++)
        if (selected(&v->surfaces[i], range)) {
            p->surface[p->n] = &v->surfaces[i];
            p->r[p->n]       = v->surfaces[i].drawn;
            p->at[p->n++]    = total;
            total += readback_size(&v->surfaces[i], &v->surfaces[i].drawn);
        }
    if (!p->n || !reserve(bytes, size, total))
        p->n = 0;
    for (int k = 0; k < p->n; k++) {
        surface_t *s = p->surface[k];

        v->device->download(v->dev, s->image, &p->r[k], *bytes + p->at[k]);
        if (!s->is_depth)
            v->device->download(v->dev, s->written, &p->r[k], *bytes + p->at[k] + readback_size(s, &p->r[k]) / 2);
        s->drawn = (rect_t) { 0, 0, 0, 0 }; /* what is drawn from here on is another read-back's */
    }
    return p->n;
}

/* Gives a read-back that will not run back to its copies, which the next takes. */
static void
abandon(pending_t *p)
{
    for (int k = 0; k < p->n; k++)
        p->surface[k]->drawn = rect_cover(&p->surface[k]->drawn, &p->r[k]);
    p->n = 0;
}

/* Stores a read-back that landed, as write_back does. A copy drawn into since the read-back began stays dirty,
   with the marks of what it wrote: the next takes what was drawn after. */
static void
landed(gpu_t *v, pending_t *p, uint8_t *bytes, int keep)
{
    for (int k = 0; k < p->n; k++) {
        surface_t *s = p->surface[k];

        store(v, s, &p->r[k], bytes + p->at[k]);
        v->transfers.read_back += (uint64_t) rect_pixels(&p->r[k]) * s->bytes;
        v->epoch++; /* video memory changed */
        if (!rect_empty(&s->drawn))
            continue;
        s->dirty = 0;
        if (!keep || s->blended)
            drop(s);
        else {
            clear_written(v, s);
            s->write_mask = 0;
            snap(v, s);
            s->checked = v->epoch;
        }
    }
    p->n = 0;
}

/* Waits for the read-back in flight and stores it. */
static void
land(gpu_t *v)
{
    if (!v->pending.n)
        return;
    v->device->land(v->dev);
    landed(v, &v->pending, v->pending_bytes, 1);
}

/* Whether the read-back in flight takes bytes of the span. */
static int
pending_overlaps(const gpu_t *v, const span_t *span)
{
    for (int k = 0; k < v->pending.n; k++) {
        const span_t taken = surface_span(v->pending.surface[k], &v->pending.r[k]);

        if (span_overlaps(&taken, span))
            return 1;
    }
    return 0;
}

/* Puts what was drawn into the copies over range, or into all of them when it is NULL, into video memory. keep
   holds on to the copies that match it; the others are dropped. */
static void
write_back(gpu_t *v, const span_t *range, int keep)
{
    pending_t now;

    land(v);
    if (!read_back(v, range, &v->readback, &v->readback_size, &now))
        return;
    submit(v);
    landed(v, &now, v->readback, keep);
}

/* True when the span overlaps a GPU copy other than self. */
static int
conflicts(const gpu_t *v, const span_t *span, const surface_t *self)
{
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        const surface_t *s  = &v->surfaces[i];
        const span_t     ss = surface_span(s, &s->valid);

        if (s->in_use && (s != self) && !rect_empty(&s->valid) && span_overlaps(&ss, span))
            return 1;
    }
    return 0;
}

static int
same_target(const surface_t *a, const surface_t *b)
{
    return (a->is_depth == b->is_depth) && gfx3d_same_buffer(&a->buffer, &b->buffer)
        && (a->is_depth ? ((a->bits == b->bits) && (a->shift == b->shift))
                        : ((a->format == b->format) && (a->zero_extend == b->zero_extend)));
}

static surface_t *
find(gpu_t *v, const surface_t *target)
{
    for (int i = 0; i < GPU_MAX_SURFACES; i++)
        if (v->surfaces[i].in_use && same_target(&v->surfaces[i], target))
            return &v->surfaces[i];
    return NULL;
}

/* A free slot, freeing the copy least recently used when none is. */
static surface_t *
slot(gpu_t *v)
{
    surface_t *oldest = NULL;

    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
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
refresh(gpu_t *v, surface_t *s)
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

/* Finds or makes the GPU copy of a target and makes it cover the clip rectangle, its images at least width by
   height. Conflicts are resolved first. */
static surface_t *
acquire(gpu_t *v, const surface_t *target, const rect_t *clip, int width, int height)
{
    surface_t *s             = find(v, target);
    const int  takes_stencil = s && target->stencil && (!s->stencil || (s->stencil_shift != target->stencil_shift));
    rect_t     want;

    if (s && !takes_stencil && !rect_empty(&s->valid) && rect_contains(&s->valid, clip) && (s->width >= width) && (s->height >= height)) {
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
    if (takes_stencil) {
        /* a depth copy takes the stencil in an image that holds both */
        free_images(v, s);
        s->stencil       = 1;
        s->stencil_shift = target->stencil_shift;
    }
    if (!allocate(v, s, &want, width, height)) {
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

static void flush(gpu_t *v);

/* Rows of the block that every level takes. */
static int
texture_rows(const gfx3d_texture_t *tex)
{
    int rows = 0;

    for (unsigned int level = 0; level < gfx3d_level_count(tex); level++)
        rows += (int) gfx3d_level_size(tex->log2_height, level);
    return rows;
}

static const gfx3d_memory_t *
texel_memory(const gpu_t *v, const gfx3d_texture_t *tex)
{
    return tex->memory ? tex->memory : &v->mem;
}

/* The spans of the memory drawn to that a draw's textures read, for every stage; their number, 0 when they read
   none of it. */
static unsigned int
drawn_texels(const gpu_t *v, const gfx3d_state_t *st, span_t *spans)
{
    unsigned int n = 0;

    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_GPU_TEXTURES); i++)
        if (texel_memory(v, &st->texture[i])->base == v->mem.base)
            n += gfx3d_texture_spans(&st->texture[i], spans + n);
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
stale(const gpu_t *v, const span_t *spans, unsigned int n)
{
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        const surface_t *s = &v->surfaces[i];
        span_t           ss;

        if (!s->in_use || !s->dirty)
            continue;
        ss = surface_span(s, &s->valid);
        if (spans_overlap(spans, n, &ss))
            return 1;
    }
    return 0;
}

static size_t
block_bytes(const gfx3d_block_t *block)
{
    return (size_t) gfx3d_block_width(block) * (size_t) gfx3d_block_height(block) * GPU_TEXEL_BYTES;
}

/* Gives back the texture's block; its page keeps the image until the next settle. */
static void
remove_texture(gpu_t *v, texture_t *t)
{
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++)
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
    gfx3d_texcache_remove(&v->cache, &t->cached);
    free(t);
}

/* Whether a texture is one the batch draws with or the draw being begun took. */
static int
held(const gpu_t *v, const texture_t *t)
{
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++)
        if ((v->setup.texture[i] == t) || (v->taken[i] == t))
            return 1;
    return 0;
}

/* Evicts the texture least recently used but for keep and those held; 0 when there is none. Draws recorded with it
   stay right: a later decode into its block is recorded after them. */
static int
evict_texture(gpu_t *v, const texture_t *keep)
{
    gfx3d_cached_t *e = v->cache.oldest;

    while (e && ((e == &keep->cached) || held(v, (const texture_t *) e)))
        e = e->newer;
    if (!e)
        return 0;
    remove_texture(v, (texture_t *) e);
    return 1;
}

/* The GPU must be done with the page. */
static void
free_page(gpu_t *v, page_t *p)
{
    v->device->release(v->dev, p->image);
    p->image = NULL;
    gfx3d_atlas_close(&p->atlas);
    p->log2_size = 0;
}

/* Makes an empty page an atlas of 2^log2_size texels a side. */
static int
open_page(gpu_t *v, page_t *p, unsigned int log2_size)
{
    gfx3d_atlas_close(&p->atlas);
    if (p->image && (p->log2_size == log2_size))
        return gfx3d_atlas_init(&p->atlas, log2_size);
    free_page(v, p);
    p->image = v->device->image(v->dev, GFX3D_IMAGE_TEXELS, 1 << log2_size, 1 << log2_size);
    if (!p->image || !gfx3d_atlas_init(&p->atlas, log2_size)) {
        free_page(v, p);
        return 0;
    }
    p->log2_size = log2_size;
    return 1;
}

/* Gives the texture a block of a page, evicting others until one has room. */
static int
place(gpu_t *v, texture_t *t, int width, int height)
{
    unsigned int log2_size = GPU_PAGE_LOG2;

    while (((1 << log2_size) < width) || ((1 << log2_size) < height))
        log2_size++;
    if ((1 << log2_size) > GFX3D_DEVICE_MAX_SIZE)
        return 0;
    while (!t->page) {
        page_t *empty = NULL;

        for (int i = 0; (i < GPU_MAX_PAGES) && !t->page; i++) {
            page_t *p = &v->pages[i];

            if (p->entries)
                t->page = gfx3d_atlas_allocate(&p->atlas, width, height, &t->block) ? p : NULL;
            else if (!empty || (p->image && (p->log2_size == log2_size)))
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

/* The bytes of a texel of 32 bits that hold its red, green, blue and alpha, for each format a level's texels can be
   taken from as they lie in memory. */
static const uint8_t *
plain_bytes(gfx3d_format_t format)
{
    static const struct {
        gfx3d_format_t format;
        uint8_t        at[4];
    } plain[] = {
        { GFX3D_FMT_ARGB8888, { 2, 1, 0, 3 } },
        { GFX3D_FMT_RGBA8888, { 3, 2, 1, 0 } }
    };

    for (size_t i = 0; i < (sizeof(plain) / sizeof(plain[0])); i++)
        if (plain[i].format == format)
            return plain[i].at;
    return NULL;
}

/* Whether gfx3d_fetch_texel would take the texels of a level as they lie in memory: bytes of plain_bytes in rows,
   unkeyed, not clamped short of the level. */
static int
plain_texels(const gfx3d_texture_t *tex, unsigned int level)
{
    return plain_bytes(tex->format) && !tex->opaque && !gfx3d_layout_morton(tex->layout) && !tex->order && !gfx3d_level_tiled(tex, level)
        && !gfx3d_texture_keyed(tex)
        && (gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s) == gfx3d_level_size(tex->log2_width, level))
        && (gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t) == gfx3d_level_size(tex->log2_height, level));
}

/* Row v of a level, as wide as level 0: RGBA, 256 in alpha for a keyed texel, 0 right of the level. */
static void
decode_row(const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex, unsigned int level, int v, int width, uint16_t *out)
{
    const int      w   = (int) gfx3d_level_size(tex->log2_width, level);
    const uint64_t row = tex->level_offset[level] + (uint64_t) v * gfx3d_level_pitch(tex, level) * 4;

    if (!tmem->pages && plain_texels(tex, level) && ((row + (uint64_t) w * 4) <= tmem->size)) {
        const uint8_t *in = tmem->base + row;
        const uint8_t *at = plain_bytes(tex->format);

        for (int u = 0; u < w; u++, in += 4, out += 4) {
            out[0] = in[at[0]];
            out[1] = in[at[1]];
            out[2] = in[at[2]];
            out[3] = in[at[3]];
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

/* Decodes every level into the texture's block, as many rows at a time as the staging buffer holds. */
static int
decode(gpu_t *v, texture_t *t, const gfx3d_texture_t *tex)
{
    const gfx3d_memory_t *tmem      = texel_memory(v, tex);
    const int             width     = (int) gfx3d_level_size(tex->log2_width, 0);
    const int             height    = texture_rows(tex);
    const size_t          row_bytes = (size_t) width * GPU_TEXEL_BYTES;
    const int             band      = (int) (GPU_STAGING_BYTES / row_bytes);
    unsigned int          level     = 0;
    int                   level_top = 0; /* block row of the level's first */

    if (!band || (!t->page && !place(v, t, width, height)) || !reserve(&v->staging, &v->staging_size, GPU_STAGING_BYTES))
        return 0;
    for (int top = 0; top < height; top += band) {
        const int    rows = ((height - top) < band) ? (height - top) : band;
        const rect_t r    = { t->block.x, t->block.y + top, t->block.x + width, t->block.y + top + rows };
        uint16_t    *out  = (uint16_t *) v->staging;

        for (int y = top; y < (top + rows); y++, out += 4 * width) {
            if ((y - level_top) >= (int) gfx3d_level_size(tex->log2_height, level)) {
                level_top += (int) gfx3d_level_size(tex->log2_height, level);
                level++;
            }
            decode_row(tmem, tex, level, y - level_top, width, out);
        }
        v->device->upload(v->dev, t->page->image, &r, v->staging);
    }
    v->transfers.texture_uploads++;
    return 1;
}

/* The decoded texture, checked against its texel memory once per epoch and its palette on every draw; NULL when it
   cannot be held. */
static texture_t *
acquire_texture(gpu_t *v, const gfx3d_texture_t *tex)
{
    const gfx3d_memory_t *tmem = texel_memory(v, tex);
    texture_t            *t;

    if ((tex->log2_width > 15) || (tex->log2_height > 15))
        return NULL;
    t = (texture_t *) gfx3d_texcache_find(&v->cache, tmem, tex);
    if (!t) {
        t = (texture_t *) calloc(1, sizeof(texture_t));
        if (!t)
            return NULL;
        gfx3d_texcache_add(&v->cache, &t->cached, tmem, tex);
    }
    gfx3d_texcache_use(&v->cache, &t->cached);
    if (gfx3d_texcache_changed(&t->cached, tmem, tex, v->epoch) || !t->page) {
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
    attr[2] = (float) (tex->log2_width | (tex->log2_height << 4) | (gfx3d_level_count(tex) << 8));
    attr[3] = 0.0f;
}

/* ---- Fixed function ---- */

static gfx3d_pipeline_t
pipeline_key(const gfx3d_state_t *st, int has_depth)
{
    gfx3d_pipeline_t key;
    alpha_write_t    alpha;
    int              bits[4];
    const int        mix   = target_layout(st->color_format, bits);
    const int        fixed = st->blend && !shader_blended(st);

    memset(&key, 0, sizeof(key));
    alpha_write_of(st, &alpha);
    if (has_depth) {
        key.depth_test  = (uint8_t) st->depth_test;
        key.depth_func  = (uint8_t) (st->depth_test ? st->depth_func : GFX3D_CMP_ALWAYS);
        key.depth_write = (uint8_t) st->depth_write;
    }
    if (has_depth && st->stencil_test) {
        key.stencil_test       = 1;
        key.stencil_func       = (uint8_t) st->stencil_func;
        key.stencil_ref        = st->stencil_ref;
        key.stencil_mask       = st->stencil_mask;
        key.stencil_write_mask = st->stencil_write_mask;
        key.stencil_fail       = (uint8_t) st->stencil_fail;
        key.stencil_depth_fail = (uint8_t) st->stencil_depth_fail;
        key.stencil_pass       = (uint8_t) st->stencil_pass;
    }
    key.blend     = (uint8_t) (fixed || (alpha.src != GFX3D_BLEND_ONE) || (alpha.dst != GFX3D_BLEND_ZERO));
    key.src_color = device_factor(fixed ? st->blend_src : GFX3D_BLEND_ONE);
    key.dst_color = device_factor(fixed ? st->blend_dst : GFX3D_BLEND_ZERO);
    key.color_op  = (uint8_t) (fixed ? st->blend_op : GFX3D_BLEND_OP_ADD);
    key.src_alpha = device_factor(alpha.src);
    key.dst_alpha = device_factor(alpha.dst);
    key.alpha_op  = (uint8_t) alpha.op;
    key.blend_constant = device_constant(st);
    for (unsigned int i = 0; i < 4; i++) {
        if (bits[i] && (st->color_write_mask & packed_bits(st->color_format, mix, i)))
            key.color_mask |= (uint8_t) (1u << i);
        if ((st->color_write_mask >> (8 * i)) & 0xff)
            key.written_mask |= (uint8_t) (1u << i);
    }
    return key;
}

/* ---- Drawing ---- */

/* An operand as SH_OPERAND_* lay it out. */
static int32_t
operand_bits(const gfx3d_operand_t *o)
{
    return (int32_t) o->source | ((o->alpha != 0) << SH_OPERAND_ALPHA) | ((o->complement != 0) << SH_OPERAND_COMPLEMENT);
}

/* A combine of a unit as SH_UNIT_* lay it out in one int. */
static int32_t
unit_bits(const gfx3d_combine_t *c)
{
    return operand_bits(&c->a) | (operand_bits(&c->b) << SH_OPERAND_BITS) | (operand_bits(&c->c) << (2 * SH_OPERAND_BITS))
        | (operand_bits(&c->d) << (3 * SH_OPERAND_BITS)) | ((c->invert != 0) << SH_UNIT_INVERT)
        | ((int32_t) c->scale << SH_UNIT_SCALE) | ((c->signed_add != 0) << SH_UNIT_SIGNED_ADD);
}

static void
fill_stage(const gfx3d_texture_t *tex, unsigned int i, draw_t *d)
{
    d->sampling[i][0]     = (int32_t) tex->wrap_s;
    d->sampling[i][1]     = (int32_t) tex->wrap_t;
    d->borders[i]         = tex->border_color;
    d->sampling[i][2]     = (int32_t) tex->mag_filter;
    d->sampling[i][3]     = (int32_t) tex->min_filter;
    d->stage_mode[i][0]   = (int32_t) tex->mip_filter;
    d->stage_mode[i][1]   = !tex->fixed_lod && ((tex->mip_filter != GFX3D_MIP_NONE) || (tex->min_filter != tex->mag_filter));
    d->stage_mode[i][2]   = tex->fixed_lod;
    d->stage_mode[i][3]   = (int32_t) tex->weight_bits;
    d->stage_lod[i][0]    = tex->lod;
    d->stage_lod[i][1]    = tex->lod_bias;
    d->stage_lod[i][2]    = tex->texel_offset;
    d->stage_lod[i][3]    = tex->min_lod;
    d->stage_levels[i][0] = (int32_t) tex->level_parity;
}

static void
fill_clip_rects(const gfx3d_state_t *st, draw_t *d)
{
    for (unsigned int i = 0; (i < st->clip_rects) && (i < GFX3D_MAX_CLIP_RECTS); i++) {
        const gfx3d_clip_rect_t *r = &st->clip_rect[i];

        d->clip_rects[i][0] = r->left;
        d->clip_rects[i][1] = r->top;
        d->clip_rects[i][2] = r->right;
        d->clip_rects[i][3] = r->bottom;
        d->clip_mode[0] |= 1 << i;
        d->clip_mode[1] |= (r->exclude != 0) << i;
    }
}

/* A register as the shader takes it: one past the last ZERO, as gfx3d_register_combine_pixel takes it. */
static uint32_t
rc_register_bits(unsigned int reg)
{
    return (reg < GFX3D_RC_REGISTERS) ? reg : GFX3D_RC_ZERO;
}

/* A register combiner input as SH_RC_INPUT_* lay it out. */
static uint32_t
rc_input_bits(const gfx3d_rc_input_t *in)
{
    return rc_register_bits(in->reg) | ((uint32_t) (in->alpha != 0) << SH_RC_INPUT_ALPHA)
        | (((uint32_t) in->mapping & 7) << SH_RC_INPUT_MAPPING);
}

/* Four inputs, 8 bits each from bit 0. */
static uint32_t
rc_inputs_bits(const gfx3d_rc_input_t *a, const gfx3d_rc_input_t *b, const gfx3d_rc_input_t *c, const gfx3d_rc_input_t *d)
{
    return rc_input_bits(a) | (rc_input_bits(b) << 8) | (rc_input_bits(c) << 16) | (d ? (rc_input_bits(d) << 24) : 0);
}

/* A half's outputs as SH_RC_OUT_* and the bits after them lay them out, with the combiner's mux_lsb. */
static uint32_t
rc_outputs_bits(const gfx3d_rc_half_t *h, int mux_lsb)
{
    return rc_register_bits(h->ab_out) | (rc_register_bits(h->cd_out) << SH_RC_OUT_CD) | (rc_register_bits(h->sum_out) << SH_RC_OUT_SUM)
        | ((uint32_t) (h->ab_dot != 0) << SH_RC_AB_DOT) | ((uint32_t) (h->cd_dot != 0) << SH_RC_CD_DOT)
        | ((uint32_t) (h->mux != 0) << SH_RC_MUX) | (((uint32_t) h->scale & 3) << SH_RC_SCALE) | ((uint32_t) (h->bias != 0) << SH_RC_BIAS)
        | ((uint32_t) (mux_lsb != 0) << SH_RC_MUX_LSB);
}

static void
fill_register_combiner(const gfx3d_register_combiner_t *rc, draw_t *d)
{
    const gfx3d_rc_final_t *f = &rc->final;

    for (int i = 0; i < GFX3D_RC_STAGES; i++) {
        const gfx3d_rc_stage_t *s = &rc->stage[i];

        d->rc_stages[i][0] = rc_inputs_bits(&s->rgb.a, &s->rgb.b, &s->rgb.c, &s->rgb.d);
        d->rc_stages[i][1] = rc_inputs_bits(&s->alpha.a, &s->alpha.b, &s->alpha.c, &s->alpha.d);
        d->rc_stages[i][2] = rc_outputs_bits(&s->rgb, rc->mux_lsb);
        d->rc_stages[i][3] = rc_outputs_bits(&s->alpha, rc->mux_lsb);
    }
    d->rc_final[0]    = rc_inputs_bits(&f->a, &f->b, &f->c, &f->d);
    d->rc_final[1]    = rc_inputs_bits(&f->e, &f->f, &f->g, NULL) | ((uint32_t) (f->clamp_sum != 0) << SH_RC_CLAMP_SUM);
    memcpy(d->rc_constants, rc->constant, sizeof(rc->constant));
    d->rc_stage_count = (int32_t) ((rc->stages < GFX3D_RC_STAGES) ? rc->stages : GFX3D_RC_STAGES);
    d->rc_precision   = (int32_t) rc->precision;
}

/* GFX3D_FOG_TABLE_W's 64 entries, then their deltas, four bytes a word. */
static void
fill_fog_table(const gfx3d_state_t *st, draw_t *d)
{
    for (int i = 0; i < 64; i++) {
        d->fog_entries[i >> 4][(i >> 2) & 3] |= (uint32_t) st->fog_table[i] << ((i & 3) * 8);
        d->fog_entries[4 + (i >> 4)][(i >> 2) & 3] |= (uint32_t) st->fog_table_delta[i] << ((i & 3) * 8);
    }
    d->fog_table = 1;
}

/* The state's dither, SH_DITHER_*. */
static int32_t
dither_mode(const gfx3d_state_t *st)
{
    return SH_DITHER_ON | ((st->dither_matrix == GFX3D_DITHER_2X2) ? SH_DITHER_2X2 : 0)
        | ((st->dither == GFX3D_DITHER_FULL_RANGE) ? SH_DITHER_FULL_RANGE : 0);
}

static void
fill_draw(const gpu_t *v, const gfx3d_state_t *st, const setup_t *setup, draw_t *d)
{
    gfx3d_combiner_t   combiner;
    alpha_write_t      alpha;
    unsigned int       rbits = 8, gbits = 8, bbits = 8;
    const int          reduce = gfx3d_dither_bits(st->color_format, &rbits, &gbits, &bbits);
    const unsigned int bits   = setup->depth ? setup->depth->bits : 16;
    const float        scale  = (float) ldexp(1.0, (int) bits);

    memset(d, 0, sizeof(draw_t));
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
    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_GPU_TEXTURES); i++)
        fill_stage(&st->texture[i], i, d);
    d->textures = (int32_t) st->textures;
    gfx3d_combiner_of(st, &combiner);
    d->product        = (int32_t) combiner.product;
    d->units_rgb[0]   = unit_bits(&combiner.color.rgb);
    for (int k = 0; k < GFX3D_COMBINE_KEYS; k++) {
        d->combine_keys[k][0] = (uint32_t) combiner.key[k].source;
        d->combine_keys[k][1] = (uint32_t) combiner.key[k].test.func;
        d->combine_keys[k][2] = combiner.key[k].test.key;
        d->combine_keys[k][3] = combiner.key[k].test.mask;
    }
    d->units_alpha[0] = unit_bits(&combiner.color.alpha);
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++) {
        d->units_rgb[1 + i]   = unit_bits(&combiner.stage[i].rgb);
        d->units_alpha[1 + i] = unit_bits(&combiner.stage[i].alpha);
        d->flips[i]           = (int32_t) combiner.stage[i].flip;
        d->stage_detail[i][0] = combiner.detail[i].lod;
        d->stage_detail[i][1] = (int32_t) combiner.detail[i].scale;
        d->stage_detail[i][2] = combiner.detail[i].max;
    }
    d->units_rgb[3]     = unit_bits(&combiner.fog.rgb);
    d->units_alpha[3]   = unit_bits(&combiner.fog.alpha);
    d->colors[0]        = combiner.color0;
    d->colors[1]        = combiner.color1;
    fill_clip_rects(st, d);
    d->register_combine = st->register_combine;
    if (st->register_combine)
        fill_register_combiner(&st->register_combiner, d);
    d->specular         = st->specular;
    d->fog                 = st->fog;
    d->depth_source        = (int32_t) st->depth_source;
    d->depth_bias          = st->depth_bias;
    d->depth_from_constant = st->depth_test_constant;
    d->alpha_in_depth      = st->alpha_in_depth;
    d->dest_alpha          = (int32_t) st->dest_alpha;
    d->shader_blend        = setup->shader_blend;
    d->blend_src           = (int32_t) st->blend_src;
    d->blend_dst           = (int32_t) st->blend_dst;
    d->blend_op            = (int32_t) st->blend_op;
    d->blend_product       = (int32_t) st->blend_product;
    d->blend_wrap          = st->blend_wrap;
    d->blend_color         = st->blend_color;
    d->dither_subtract     = st->dither_subtract ? (SH_DITHER_ON | ((st->dither_matrix == GFX3D_DITHER_2X2) ? SH_DITHER_2X2 : 0)) : 0;
    d->stipple             = st->stipple;
    memcpy(d->stipple_rows, st->stipple_pattern, sizeof(d->stipple_rows));
    d->depth_constant      = st->depth_constant;
    if (st->fog_from_table == GFX3D_FOG_TABLE_W)
        fill_fog_table(st, d);
    d->alpha_test       = st->alpha_test;
    d->alpha_func       = (int32_t) st->alpha_func;
    d->alpha_ref        = st->alpha_ref;
    d->alpha_test_input = (int32_t) st->alpha_test_input;
    alpha_write_of(st, &alpha);
    d->alpha_out  = alpha.shader;
    d->dither     = ((st->dither != GFX3D_DITHER_NONE) && reduce) ? dither_mode(st) : 0;
    d->round_half = st->round && reduce;
    /* without blending the GPU copy keeps exactly what video memory would, so later draws read the same */
    d->quantize    = !st->blend || setup->shader_blend;
    d->zero_extend = copy_mask(setup->color);
    d->depth_scale = scale;
    d->depth_unit  = 1.0f / scale;
    d->depth_max   = (int32_t) (setup->depth ? depth_max(setup->depth->bits) : 0xffff);
    d->y_dir       = v->device->y_up ? -1.0f : 1.0f;
    d->color_op    = (int32_t) st->color_op;
}

/* Whether a blend factor reads the destination's alpha. */
static int
reads_dest_alpha(gfx3d_blend_t f)
{
    return (f == GFX3D_BLEND_DST_ALPHA) || (f == GFX3D_BLEND_INV_DST_ALPHA) || (f == GFX3D_BLEND_SRC_ALPHA_SATURATE);
}

/* Whether a depth test passes where the same fragment passed before and wrote its depth: one that takes equality. */
static int
passes_again(gfx3d_compare_t func)
{
    return (func == GFX3D_CMP_ALWAYS) || (func == GFX3D_CMP_EQUAL) || (func == GFX3D_CMP_LESS_EQUAL) || (func == GFX3D_CMP_GREATER_EQUAL);
}

/* Whether the shader holds an axis's coordinate to its map: the level, unless a GL wrap keeps to less of it. */
static int
held_drawable(gfx3d_wrap_t wrap, unsigned int log2_size, uint32_t clamp_size)
{
    return !gfx3d_wrap_held(wrap) || (gfx3d_wrap_size(log2_size, clamp_size, 0, wrap) == gfx3d_level_size(log2_size, 0));
}

/* Whether the shaders sample a texture as gfx3d does: not one keyed on the nearest texel alone or by a key rule of its
   own, nor one whose chain is split between memories, nor one of a filter, level of detail or mipmap rule of its own
   (GFX3D_MIP_OTHER_ALPHA, of spans), nor a cube map, nor one whose GL wrap holds its coordinate short of the level,
   nor a planar one whose chroma is filtered in its planes: the decode converts each texel before the shader filters,
   nor one that samples anisotropically: a host GPU's anisotropy is its own rule, nor one whose bytes swap, nor one of
   signed channels, which the decode does not flip, nor one of L6V5U5, a bump format, sampled where bumps are. */
static int
samplable(const gfx3d_texture_t *tex)
{
    return !((tex->key_nearest || (tex->key_rule != GFX3D_KEY_RULE_ZERO)) && gfx3d_texture_keyed(tex)) && !gfx3d_texture_split(tex)
        && (tex->filter_rule == GFX3D_FILTER_RULE_FLOOR) && (tex->lod_rule == GFX3D_LOD_FOOTPRINT)
        && (tex->mip_filter != GFX3D_MIP_OTHER_ALPHA) && !tex->cube && held_drawable(tex->wrap_s, tex->log2_width, tex->clamp_width)
        && held_drawable(tex->wrap_t, tex->log2_height, tex->clamp_height) && !(tex->chroma_filtered && gfx3d_format_planar(tex->format))
        && !gfx3d_texture_anisotropic(tex) && !tex->byte_xor && !tex->signed_channels && (tex->format != GFX3D_FMT_L6V5U5);
}

static int
textures_samplable(const gfx3d_state_t *st)
{
    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_GPU_TEXTURES); i++)
        if (!samplable(&st->texture[i]))
            return 0;
    return 1;
}

/* Whether the shader has the state's dither, and the matrix it takes one back by. */
static int
dither_drawable(const gfx3d_state_t *st)
{
    return (st->dither != GFX3D_DITHER_FULL_RANGE_GREEN) && ((st->dither == GFX3D_DITHER_NONE) || !st->dither_red_max)
        && ((st->dither_matrix != GFX3D_DITHER_4X8) || ((st->dither == GFX3D_DITHER_NONE) && !st->dither_subtract));
}

/* Whether the shader has the combiner's units: each combine with the combiner's product, no operand quantized, a colour
   selected by bit 7. */
static int
combiner_drawable(const gfx3d_state_t *st)
{
    if (!st->combine)
        return 1;
    if (st->combiner.select_bits)
        return 0;
    for (unsigned int i = 0; (i < st->textures) && (i < GFX3D_GPU_TEXTURES); i++)
        if (!gfx3d_unit_plain(&st->combiner.stage[i]))
            return 0;
    return gfx3d_unit_plain(&st->combiner.color) && (!st->fog || gfx3d_unit_plain(&st->combiner.fog));
}

/* Whether the destination alpha the blend cannot write can go in a draw of its own over the same pixels: before the
   colour, unless the colour blend reads it; after, when the depth test passes again where the colour's drew. */
static int
splits_alpha(const gfx3d_state_t *st)
{
    const int after = st->blend && (reads_dest_alpha(st->blend_src) || reads_dest_alpha(st->blend_dst));

    return !after || !st->depth_write || passes_again(st->depth_func);
}

/* Whether the shader forms the state's depth: not z as a float, nor W in a float layout given (gfx3d_depth_float_t),
   whose widths its encoder does not take as data. */
static int
depth_drawable(const gfx3d_state_t *st)
{
    return (st->depth_source != GFX3D_DEPTH_Z_FLOAT) && ((st->depth_source != GFX3D_DEPTH_W_FLOAT) || !st->depth_float.exponent_bits);
}

/* Whether the device draws the alpha planes: the shader stores the alpha the pixel leaves as its depth, so nothing may
   read the destination alpha the depth words hold, nor test the depth they no longer hold. */
static int
planes_drawable(const gfx3d_state_t *st)
{
    const gfx3d_dest_alpha_t m = st->dest_alpha;

    if (st->depth_test || st->stencil_test || (st->blend && (reads_dest_alpha(st->blend_src) || reads_dest_alpha(st->blend_dst))))
        return 0;
    return (m == GFX3D_DEST_ALPHA_ZERO) || (m == GFX3D_DEST_ALPHA_ONE) || (m == GFX3D_DEST_ALPHA_SRC)
        || (m == GFX3D_DEST_ALPHA_INV_SRC) || ((m == GFX3D_DEST_ALPHA_RESULT) && !st->blend);
}

static void
draw_batch(gpu_t *v, gfx3d_batch_t *b, draw_t *draw, const gfx3d_pipeline_t *pipeline, int alpha_out)
{
    draw->alpha_out = alpha_out;
    b->pipeline     = *pipeline;
    v->device->draw(v->dev, b);
    v->transfers.draws++;
}

static void
flush(gpu_t *v)
{
    const setup_t       *setup = &v->setup;
    const gfx3d_state_t *st    = &v->batch_state;
    gfx3d_pipeline_t     key   = pipeline_key(st, setup->depth != NULL);
    gfx3d_batch_t        b;
    draw_t               draw;

    if (!v->batch_floats)
        return;
    fill_draw(v, st, setup, &draw);
    memset(&b, 0, sizeof(b));
    b.color         = setup->color->image;
    b.written       = setup->color->written;
    b.depth         = setup->depth ? setup->depth->image : NULL;
    b.clip          = setup->clip;
    b.uniforms      = &draw;
    b.uniform_bytes = sizeof(draw);
    b.vertices      = v->batch_vertices;
    b.vertex_count  = (unsigned int) (v->batch_floats / GFX3D_VERTEX_FLOATS);
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++)
        b.texture[i] = setup->texture[i] ? setup->texture[i]->page->image : NULL;
    if (setup->shader_blend) {
        const rect_t *r = &setup->since_copy;

        v->device->copy(v->dev, setup->color->image, v->destination, r, r->left, r->top);
        v->transfers.copies++;
        v->transfers.copied += (uint64_t) (r->right - r->left) * (uint64_t) (r->bottom - r->top);
        b.destination       = v->destination;
        v->setup.since_copy = (rect_t) { 0, 0, 0, 0 };
    }
    if (!setup->split_alpha)
        draw_batch(v, &b, &draw, &key, draw.alpha_out);
    else {
        /* the colour blended with the shader's alpha, and the destination alpha in a draw of its own */
        gfx3d_pipeline_t color = key;
        gfx3d_pipeline_t alpha = key;
        alpha_write_t    w;
        const int        after = st->blend && (reads_dest_alpha(st->blend_src) || reads_dest_alpha(st->blend_dst));

        alpha_write_of(st, &w);
        color.color_mask &= 7;
        color.written_mask &= 7;
        alpha.color_mask &= 8;
        alpha.written_mask &= 8;
        alpha.blend       = 1;
        alpha.src_alpha   = (uint8_t) w.src;
        alpha.dst_alpha   = (uint8_t) w.dst;
        alpha.depth_write = 0;
        if (after && st->depth_write)
            alpha.depth_func = GFX3D_CMP_EQUAL;
        if (!after)
            draw_batch(v, &b, &draw, &alpha, w.shader);
        draw_batch(v, &b, &draw, &color, SH_ALPHA_OUT_KEEP);
        if (after)
            draw_batch(v, &b, &draw, &alpha, w.shader);
    }
    v->batch_floats = 0;
}

/* Nothing waits any more: video memory may change behind the copies from here on. */
static void
settle(gpu_t *v)
{
    v->live  = 0;
    v->batch = 0;
    v->epoch++;
    while ((v->texture_bytes > GPU_TEXTURE_BUDGET) && evict_texture(v, NULL))
        ;
    /* the GPU is done with the images of empty pages */
    for (int i = 0; i < GPU_MAX_PAGES; i++)
        if (!v->pages[i].entries && v->pages[i].image)
            free_page(v, &v->pages[i]);
}

/* keep 0 drops every copy, as when another target overlaps them */
static void
synchronize_all(gpu_t *v, int keep)
{
    flush(v);
    write_back(v, NULL, keep);
    submit(v);
    if (!keep)
        for (int i = 0; i < GPU_MAX_SURFACES; i++)
            if (v->surfaces[i].in_use)
                drop(&v->surfaces[i]);
    settle(v);
}

typedef enum path_t {
    PATH_GPU,
    PATH_NOTHING,
    PATH_REFUSED /* the device cannot draw it */
} path_t;

static surface_t
color_target(const gfx3d_state_t *st)
{
    surface_t t;

    memset(&t, 0, sizeof(t));
    t.buffer      = st->color_buffer;
    t.bytes       = gfx3d_bytes_per_pixel(st->color_format);
    t.format      = st->color_format;
    t.zero_extend = st->dest_zero_extend && (gfx3d_zero_extend_mask(st->color_format) != 0xffffffff);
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
    t.shift    = st->depth_shift;
    t.bytes    = gfx3d_depth_bytes(st);
    if (st->stencil_test) {
        t.stencil       = 1;
        t.stencil_shift = st->stencil_shift;
    }
    return t;
}

/* Whether a depth target's words hold its stencil byte apart from its depth, as a depth and stencil image does. */
static int
stencil_fits(const surface_t *t)
{
    return (t->bytes == 4) && (t->stencil_shift <= 24) && !((depth_max(t->bits) << t->shift) & (0xffu << t->stencil_shift));
}

/* The decoded texture of each stage that samples; 0 when one cannot be held. Those taken stay while the others
   are placed. */
static int
take_textures(gpu_t *v, const gfx3d_state_t *st, texture_t **textures)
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

/* Whether the memory's pages hold a target's pixels whole, as the copies take them a page at a time. */
static int
pages_hold(const gfx3d_memory_t *mem, const surface_t *target)
{
    return !mem->pages
        || (!(target->buffer.offset % target->bytes) && !(target->buffer.pitch % target->bytes)
            && !((1u << mem->page_shift) % target->bytes));
}

/* The pixels a state lets a draw write, inside the images a device takes. */
static rect_t
clip_of(const gfx3d_state_t *st)
{
    rect_t clip;

    clip.left   = (st->clip_left > 0) ? st->clip_left : 0;
    clip.top    = (st->clip_top > 0) ? st->clip_top : 0;
    clip.right  = (st->clip_right < GFX3D_DEVICE_MAX_SIZE) ? st->clip_right : GFX3D_DEVICE_MAX_SIZE;
    clip.bottom = (st->clip_bottom < GFX3D_DEVICE_MAX_SIZE) ? st->clip_bottom : GFX3D_DEVICE_MAX_SIZE;
    return clip;
}

static int
pixel_bound(double x)
{
    return (x < -1.0) ? -1 : ((x > (GFX3D_DEVICE_MAX_SIZE + 1.0)) ? (GFX3D_DEVICE_MAX_SIZE + 1) : (int) x);
}

/* The pixels of columns left to right and rows top to bottom, exclusive, that a draw of the state may write. */
static rect_t
reach_of(const gfx3d_state_t *st, double left, double top, double right, double bottom)
{
    const rect_t box  = { pixel_bound(left), pixel_bound(top), pixel_bound(right), pixel_bound(bottom) };
    const rect_t clip = clip_of(st);

    return rect_intersect(&box, &clip);
}

/* Gets every GPU copy a draw that writes inside reach needs, or says why it cannot run on the GPU. The batch takes the
   clip only as far as reach and what earlier batches into its colour target reached: a clip far wider than the
   drawing, as a chip that clips to its whole canvas gives, would take memory the draws never write into the copies,
   textures after the target among it. */
/* The destination image a shader blend reads, the size of the colour image; 0 when the device has none. */
static int
destination_of(gpu_t *v, int width, int height)
{
    if (v->destination && (v->destination_width == width) && (v->destination_height == height))
        return 1;
    v->device->release(v->dev, v->destination);
    v->destination        = v->device->image(v->dev, GFX3D_IMAGE_DESTINATION, width, height);
    v->destination_width  = v->destination ? width : 0;
    v->destination_height = v->destination ? height : 0;
    return v->destination != NULL;
}

static path_t
begin(gpu_t *v, const gfx3d_state_t *st, const rect_t *reach)
{
    const int          uses_depth = st->depth_test || st->depth_write || st->stencil_test;
    const surface_t    ctarget    = color_target(st);
    const surface_t    dtarget    = depth_target(st);
    const uint32_t     kept       = gfx3d_pack_color(st->color_format, 0xffffffff);
    span_t             texels[GFX3D_GPU_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int ntexels = drawn_texels(v, st, texels);
    alpha_write_t      alpha;
    rect_t             clip;
    span_t             cspan;
    span_t             dspan = { 0, 0 };
    setup_t            setup;

    flush(v);
    v->batch = 0;

    clip = clip_of(st);
    {
        const surface_t *c    = find(v, &ctarget);
        const rect_t     area = c ? rect_cover(&c->reach, reach) : *reach;

        clip = rect_intersect(&clip, &area);
    }
    if (rect_empty(&clip) || !ctarget.bytes)
        return PATH_NOTHING;
    memset(&setup, 0, sizeof(setup));
    setup.split_alpha = !alpha_write_of(st, &alpha);
    if ((setup.split_alpha && (!splits_alpha(st) || st->stencil_test)) || (st->textures > GFX3D_GPU_TEXTURES)
        || (st->stencil_test && !stencil_fits(&dtarget)) || (st->fog_from_table == GFX3D_FOG_TABLE_DEPTH)
        || (st->fog_from_table == GFX3D_FOG_TABLE_W_UNIT) || (st->depth_test_constant && st->depth_write)
        || (st->alpha_in_depth && !planes_drawable(st))
        || ((st->depth_test || st->depth_write) && ((st->depth_slope_bias != 0.0f) || !depth_drawable(st)))
        || (st->smooth & GFX3D_SMOOTH_POLYGONS) || st->count_pixels
        || (st->dest_key.mode != GFX3D_KEY_OFF) || st->color_constant || (st->rop != GFX3D_ROP_SRCCOPY)
        || (st->blend && (st->blend_arithmetic != GFX3D_BLEND_TERMS)) || (st->blend && !shader_blended(st) && !constant_drawable(st))
        || !dither_drawable(st) || !combiner_drawable(st) || gfx3d_bumps(st)
        || !textures_samplable(st) || st->color_buffer.memory || (uses_depth && st->depth_buffer.memory)
        || !pages_hold(&v->mem, &ctarget) || (uses_depth && !pages_hold(&v->mem, &dtarget))
        || gfx3d_format_ten_bits(st->color_format) || st->color_buffer.log2_interleave || (uses_depth && st->depth_buffer.log2_interleave)
        || st->color_buffer.byte_xor || (uses_depth && st->depth_buffer.byte_xor))
        /* no stencil that would run in both of a split alpha's draws or that its words do not hold apart, fog
           table, alpha planes read or tested, a slope term in the depth bias, which the depth the shader writes
           leaves the device's own no part in, a float depth of widths given, polygon smoothing (the renderer draws smoothed lines and points in
           memory), counted pixels, destination key, constant colour, raster operation, blend
           rounding its sum once, fixed function
           weighing by a constant's colour and by its alpha apart, dither or combiner the shader has not, a bump map,
           nearest keys, split chains, buffers outside video memory, pixels across pages,
           a target of 10 bits a channel, whose low bits software clears, buffers of every other row, or buffers
           whose bytes swap */
        return PATH_REFUSED;

    /* colour and depth in the same bytes interleave pixel by pixel, which no device draws */
    cspan = surface_span(&ctarget, &clip);
    if (uses_depth)
        dspan = surface_span(&dtarget, &clip);
    if (span_overlaps(&cspan, &dspan))
        return PATH_REFUSED;
    /* a draw that samples what it writes goes one triangle at a time, each in video memory before the next */
    setup.feedback = spans_overlap(texels, ntexels, &cspan) || spans_overlap(texels, ntexels, &dspan);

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
        else if (setup.feedback || stale(v, texels, ntexels))
            synchronize_all(v, 1);
    }

    /* a device draws into images of one size */
    setup.clip  = clip;
    setup.color = acquire(v, &ctarget, &clip, 0, 0);
    if (setup.color && uses_depth) {
        setup.depth = acquire(v, &dtarget, &clip, setup.color->width, setup.color->height);
        if (setup.depth && ((setup.depth->width > setup.color->width) || (setup.depth->height > setup.color->height)))
            setup.color = acquire(v, &ctarget, &clip, setup.depth->width, setup.depth->height);
    }
    setup.shader_blend = shader_blended(st);
    if (!setup.color || (uses_depth && !setup.depth) || !take_textures(v, st, setup.texture)
        || (setup.shader_blend && !destination_of(v, setup.color->width, setup.color->height)))
        return PATH_REFUSED;
    setup.color->reach = rect_cover(&setup.color->reach, &clip);

    mark_drawn(setup.color, &clip);
    setup.color->write_mask |= st->color_write_mask;
    setup.color->blended = setup.color->blended || st->blend || ((st->color_write_mask & kept) != kept);
    if (setup.depth && (st->depth_write || (st->stencil_test && st->stencil_write_mask)))
        mark_drawn(setup.depth, &clip);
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
    return (a->wrap_s == b->wrap_s) && (a->wrap_t == b->wrap_t) && (a->border_color == b->border_color) && (a->mag_filter == b->mag_filter) && (a->min_filter == b->min_filter)
        && (a->mip_filter == b->mip_filter) && (a->fixed_lod == b->fixed_lod) && (a->lod == b->lod) && (a->lod_bias == b->lod_bias)
        && (a->min_lod == b->min_lod) && (a->weight_bits == b->weight_bits) && (a->level_parity == b->level_parity) && (samplable(a) == samplable(b));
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
    for (int i = 0; i < GFX3D_GPU_TEXTURES; i++)
        if (!same_sampling(&a->texture[i], &b->texture[i]))
            return 0;
    gfx3d_combiner_of(a, &ca);
    gfx3d_combiner_of(b, &cb);
    return !memcmp(&ca, &cb, sizeof(gfx3d_combiner_t));
}

/* Lets a draw that differs from the batch only in its textures join it; 0 when it needs a batch of its own. */
static int
join(gpu_t *v, const gfx3d_state_t *st)
{
    span_t             texels[GFX3D_GPU_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int n = drawn_texels(v, st, texels);
    texture_t         *t[GFX3D_GPU_TEXTURES];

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
continues_batch(gpu_t *v, const gfx3d_state_t *st)
{
    if (!v->batch || !same_but_texture(st, &v->batch_state))
        return 0;
    for (unsigned int i = 0; i < st->textures; i++) {
        const gfx3d_texture_t *tex = &st->texture[i];

        if (gfx3d_texels_unnamed(tex) || memcmp(tex, &v->batch_state.texture[i], sizeof(gfx3d_texture_t))
            || (gfx3d_texture_paletted(tex) && memcmp(v->setup.texture[i]->cached.palette, tex->palette, sizeof(v->setup.texture[i]->cached.palette))))
            return join(v, st);
    }
    return 1;
}

static void
append(gpu_t *v, const gfx3d_state_t *st, const gfx3d_vertex_t *const *vertices, float pixel_center)
{
    /* the GPU samples pixel x at x + 0.5 */
    const float shift = 0.5f - pixel_center;
    float      *out   = v->batch_vertices + v->batch_floats;

    for (int i = 0; i < 3; i++, out += GFX3D_VERTEX_FLOATS) {
        const gfx3d_attr_t *a = &vertices[i]->attr;
        const gfx3d_attr_t *c = st->gouraud ? a : &vertices[0]->attr;

        out[0]  = vertices[i]->x + shift;
        out[1]  = vertices[i]->y + shift;
        out[2]  = a->z;
        out[3]  = a->w;
        out[4]  = c->r;
        out[5]  = c->g;
        out[6]  = c->b;
        out[7]  = c->a;
        out[8]  = c->sr;
        out[9]  = c->sg;
        out[10] = c->sb;
        out[11] = a->fog;
        for (int k = 0; k < GFX3D_GPU_TEXTURES; k++) {
            const gfx3d_coord_t *tc = &a->tex[k];

            out[12 + 3 * k] = st->perspective ? (tc->s * tc->w) : tc->s;
            out[13 + 3 * k] = st->perspective ? (tc->t * tc->w) : tc->t;
            out[14 + 3 * k] = st->perspective ? tc->w : 1.0f;
        }
        memcpy(&out[12 + 3 * GFX3D_GPU_TEXTURES], v->setup.texture_attr, sizeof(v->setup.texture_attr));
    }
    v->batch_floats += 3 * GFX3D_VERTEX_FLOATS;
}

/* Readies the batch for a draw of the state that writes inside reach: PATH_GPU, or PATH_NOTHING or PATH_REFUSED as
   begin says. */
/* A shader blend reads the copy its batch took: a draw that meets what the batch drew since goes after the batch so far
   is drawn, to read a copy taken again. */
static void
meet_copy(gpu_t *v, const rect_t *reach)
{
    const rect_t met = rect_intersect(&v->setup.since_copy, reach);

    if (!rect_empty(&met))
        flush(v);
    v->setup.since_copy = rect_cover(&v->setup.since_copy, reach);
}

static path_t
ready(gpu_t *v, const gfx3d_state_t *st, const rect_t *reach)
{
    path_t path;

    if (rect_empty(reach))
        return PATH_NOTHING;
    if (v->batch && rect_contains(&v->setup.clip, reach) && continues_batch(v, st))
        path = PATH_GPU;
    else
        path = begin(v, st, reach);
    if ((path == PATH_GPU) && v->setup.shader_blend)
        meet_copy(v, reach);
    return path;
}

/* After the triangles of a draw: one that samples what it writes goes into video memory before the next. */
static void
drawn(gpu_t *v)
{
    if (v->setup.feedback)
        synchronize_all(v, 1);
    else if (v->batch_floats >= GPU_BATCH_FLOATS)
        flush(v);
}

static int
gpu_draw(void *priv, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2,
         float pixel_center)
{
    gpu_t                      *v           = (gpu_t *) priv;
    const gfx3d_vertex_t *const vertices[3] = { v0, v1, v2 };
    const double                area        = gfx3d_triangle_area(v0, v1, v2);
    rect_t                      reach;
    path_t                      path;

    if ((area == 0.0) || !isfinite(area))
        return 1;
    /* the pixels whose centres lie in the triangle's box, as gfx3d_walk_triangle takes its rows and spans */
    reach = reach_of(st, ceil(fmin(v0->x, fmin(v1->x, v2->x)) - pixel_center), ceil(fmin(v0->y, fmin(v1->y, v2->y)) - pixel_center),
                     ceil(fmax(v0->x, fmax(v1->x, v2->x)) - pixel_center), ceil(fmax(v0->y, fmax(v1->y, v2->y)) - pixel_center));
    path  = ready(v, st, &reach);
    if (path == PATH_GPU) {
        append(v, st, vertices, pixel_center);
        drawn(v);
    }
    return path != PATH_REFUSED;
}

/* A line drawn as the runs of pixels gfx3d_draw_line draws, rectangles of two triangles whose corners take the line's
   attribute planes, so the device shades just those pixels with the attributes software gives them. A run directly
   below the one before it, as a steep line's are, joins its rectangle. */
typedef struct line_draw_t {
    gpu_t               *v;
    const gfx3d_state_t *st;
    gfx3d_attr_t         planes[3];
    float                pixel_center;
    int                  x0, x1, y0, y1; /* the rectangle not yet drawn: columns x0 to x1, rows y0 to y1, exclusive */
} line_draw_t;

/* A corner (x, y) of a run, in the line's coordinates, with the planes' attributes there. */
static gfx3d_vertex_t
line_corner(const line_draw_t *l, float x, float y)
{
    const gfx3d_attr_t *p = l->planes;
    gfx3d_vertex_t      c;

    c.x = x;
    c.y = y;
#define CORNER(f) c.attr.f = p[0].f + p[1].f * x + p[2].f * y;
    GFX3D_ATTR_FIELDS(CORNER)
#undef CORNER
    for (int k = 0; (k < GFX3D_GPU_TEXTURES) && l->st->perspective; k++)
        if (c.attr.tex[k].w != 0.0f) { /* the planes hold s * w and t * w */
            c.attr.tex[k].s /= c.attr.tex[k].w;
            c.attr.tex[k].t /= c.attr.tex[k].w;
        }
    return c;
}

/* Draws the rectangle not yet drawn, its edges between pixel centres. */
static void
line_rectangle(line_draw_t *l)
{
    const float                 left      = (float) l->x0 - 0.5f + l->pixel_center;
    const float                 right     = (float) l->x1 - 0.5f + l->pixel_center;
    const float                 top       = (float) l->y0 - 0.5f + l->pixel_center;
    const float                 bottom    = (float) l->y1 - 0.5f + l->pixel_center;
    const gfx3d_vertex_t        c[4]      = { line_corner(l, left, top), line_corner(l, right, top), line_corner(l, left, bottom),
                                              line_corner(l, right, bottom) };
    const gfx3d_vertex_t *const first[3]  = { &c[0], &c[1], &c[2] };
    const gfx3d_vertex_t *const second[3] = { &c[1], &c[3], &c[2] };

    if (l->y0 >= l->y1)
        return;
    if ((l->v->batch_floats + 6 * GFX3D_VERTEX_FLOATS) > GPU_BATCH_FLOATS)
        flush(l->v);
    append(l->v, l->st, first, l->pixel_center);
    append(l->v, l->st, second, l->pixel_center);
}

static void
line_run(void *priv, int y, int x0, int x1)
{
    line_draw_t *l = (line_draw_t *) priv;

    if ((x0 == l->x0) && (x1 == l->x1) && (y == l->y1)) {
        l->y1++;
        return;
    }
    line_rectangle(l);
    l->x0 = x0;
    l->x1 = x1;
    l->y0 = y;
    l->y1 = y + 1;
}

static int
gpu_draw_line(void *priv, const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
              float pixel_center, const gfx3d_line_stipple_t *stipple)
{
    gpu_t      *v = (gpu_t *) priv;
    line_draw_t l;
    rect_t      reach;
    path_t      path;
    int         x0;
    int         y0;
    int         x1;
    int         y1;

    if (!gfx3d_line_bounds(v0, v1, last_pixel, pixel_center, &x0, &y0, &x1, &y1))
        return 1;
    reach = reach_of(st, x0, y0, (double) x1 + 1.0, (double) y1 + 1.0);
    path  = ready(v, st, &reach);
    if (path != PATH_GPU)
        return path != PATH_REFUSED;
    memset(&l, 0, sizeof(l));
    l.v            = v;
    l.st           = st;
    l.pixel_center = pixel_center;
    gfx3d_line_runs(st, v0, v1, last_pixel, pixel_center, stipple, l.planes, line_run, &l);
    line_rectangle(&l);
    drawn(v);
    return 1;
}

static void
gpu_synchronize(void *priv)
{
    gpu_t *v = (gpu_t *) priv;

    if (v->live)
        synchronize_all(v, 1);
}

/* Whether drawing still waits outside video memory; with none, nothing waits any more. */
static int
holding(gpu_t *v)
{
    for (int i = 0; i < GPU_MAX_SURFACES; i++)
        if (v->surfaces[i].in_use && v->surfaces[i].dirty)
            return 1;
    settle(v);
    return 0;
}

static int
gpu_synchronize_range(void *priv, uint32_t offset, uint32_t size)
{
    gpu_t       *v     = (gpu_t *) priv;
    const span_t range = { offset, (uint64_t) offset + size };

    if (!v->live)
        return 0;
    /* drawing elsewhere goes on batching */
    if (stale(v, &range, 1)) {
        flush(v);
        v->batch = 0; /* the next draw marks its copies dirty again */
        write_back(v, &range, 1);
        submit(v);
    }
    return holding(v);
}

static void
gpu_synchronize_begin(void *priv, uint32_t offset, uint32_t size)
{
    gpu_t       *v     = (gpu_t *) priv;
    const span_t range = { offset, (uint64_t) offset + size };

    /* one at a time, and none waited for: with one in flight, the next begins once that has landed */
    if (!v->device->start || !v->live || v->pending.n || !stale(v, &range, 1))
        return;
    flush(v);
    v->batch = 0; /* the next draw marks its copies drawn again */
    if (!read_back(v, &range, &v->pending_bytes, &v->pending_bytes_size, &v->pending))
        return;
    if (v->device->start(v->dev))
        v->transfers.started++;
    else
        abandon(&v->pending);
}

/* Lands the read-back in flight once the device has run it, and begins one for what video memory still lacks of the
   range, without waiting for either. A device that starts none waits, as gpu_synchronize_range. */
static int
gpu_synchronize_try(void *priv, uint32_t offset, uint32_t size)
{
    gpu_t       *v      = (gpu_t *) priv;
    const span_t range  = { offset, (uint64_t) offset + size };
    int          result = 0;

    if (!v->live)
        return 0;
    if (v->pending.n) {
        if (!v->device->ran(v->dev))
            return stale(v, &range, 1) ? GFX3D_SYNC_BEHIND : 0;
        result = pending_overlaps(v, &range) ? GFX3D_SYNC_LANDED : 0;
        land(v);
    }
    if (stale(v, &range, 1)) {
        gpu_synchronize_begin(priv, offset, size);
        if (v->pending.n)
            return result | GFX3D_SYNC_BEHIND;
        gpu_synchronize_range(priv, offset, size); /* none began: the waiting way */
        return GFX3D_SYNC_LANDED;
    }
    holding(v);
    return result;
}

/* Clears r of a copy to a pixel as video memory holds it, which the copy holds exactly. */
static int
clear_copy(gpu_t *v, surface_t *s, const rect_t *r, uint32_t value)
{
    static const float every_byte[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float              c4[4];
    uint32_t           c;

    if (s->is_depth) {
        c4[0] = to_depth((value >> s->shift) & depth_max(s->bits), (float) ldexp(1.0, -(int) s->bits));
        c4[1] = s->stencil ? (float) ((value >> s->stencil_shift) & 0xff) : 0.0f;
        c4[2] = c4[3] = 0.0f;
        v->device->clear(v->dev, s->image, r, c4);
        return 1;
    }
    c     = gfx3d_unpack_color(s->format, value, NULL) & copy_mask(s);
    c4[0] = (float) ((c >> 16) & 0xff) / 255.0f;
    c4[1] = (float) ((c >> 8) & 0xff) / 255.0f;
    c4[2] = (float) (c & 0xff) / 255.0f;
    c4[3] = (float) (c >> 24) / 255.0f;
    v->device->clear(v->dev, s->image, r, c4);
    v->device->clear(v->dev, s->written, r, every_byte);
    return 1;
}

/* Whether a copy holds the pixel value as it is: a format it unpacks losslessly, a depth of every bit or of every
   bit but its stencil's. */
static int
holds_exactly(const surface_t *s, uint32_t value)
{
    if (s->is_depth)
        return ((s->bits + (s->stencil ? 8 : 0)) == (8 * s->bytes)) && (s->bits <= 24);
    return gfx3d_pack_color(s->format, gfx3d_unpack_color(s->format, value, NULL)) == value;
}

/* A fill no copy overlaps goes to video memory; one inside the copy of its own buffer goes to that copy, but for one
   whose bytes swap, which no copy holds. */
static int
gpu_fill(void *priv, const gfx3d_fill_t *fill)
{
    gpu_t       *v    = (gpu_t *) priv;
    const rect_t r    = { fill->left, fill->top, fill->right, fill->bottom };
    const span_t span = span_of(&fill->buffer, fill->bytes, &r);
    surface_t   *copy = NULL;

    if (rect_empty(&r))
        return GFX3D_BLIT_LANDED;
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        surface_t   *s  = &v->surfaces[i];
        const span_t ss = surface_span(s, &s->valid);

        if (!s->in_use || rect_empty(&s->valid) || !span_overlaps(&ss, &span))
            continue;
        if (copy || fill->buffer.log2_interleave || fill->buffer.byte_xor || !gfx3d_same_buffer(&s->buffer, &fill->buffer) || (s->bytes != fill->bytes)
            || !holds_exactly(s, fill->value))
            return 0;
        copy = s;
    }
    if (!copy) {
        gfx3d_fill_memory(&v->mem, fill);
        v->epoch++; /* textures may read what it filled */
        return GFX3D_BLIT_LANDED;
    }
    /* the copy takes in what video memory changed, and grows to the rectangle */
    flush(v);
    if (!rect_contains(&copy->valid, &r))
        v->batch = 0;
    copy = acquire(v, copy, &r, 0, 0);
    if (!copy || !clear_copy(v, copy, &r, fill->value))
        return 0;
    mark_drawn(copy, &r);
    copy->write_mask |= 0xffffffff;
    copy->used = v->epoch;
    v->live    = 1;
    return GFX3D_BLIT_HELD;
}

static int
step_of_one(const gfx3d_step_t *s)
{
    return !s->phase && s->denominator && (s->step == s->denominator) && (s->limit == INT32_MAX);
}

/* Whether a blit only copies a rectangle of pixels between buffers of one format of whole bytes in the memory drawn
   to, every bit of which the format packs, neither swapping its bytes: unselected, unbounded, not packed 24 bpp,
   unmasked by its texels' alpha, and through no transparent pattern, whose clear bits leave their pixels as they are
   whatever the raster operation reads. */
static int
plain_copy(const gfx3d_blit_t *op)
{
    const gfx3d_format_t format = op->dst.format;
    const unsigned int   bytes  = gfx3d_bytes_per_pixel(format);
    uint32_t             all;

    /* a selected, bounded or packed 24 bpp blit, one through a transparent pattern, and pixels under a byte (I1, I4),
       which no device draws */
    if ((op->select.kind != GFX3D_SELECT_NONE) || op->boundary.enable || op->triples.enable || !bytes
        || ((op->pattern.kind == GFX3D_PATTERN_MONO) && op->pattern.transparent))
        return 0;
    all = (bytes >= 4) ? 0xffffffffu : ((1u << (8 * bytes)) - 1);
    return (op->rect_count == 1) && !op->clip_rects && (op->source.kind == GFX3D_BLIT_SRC_SURFACE)
        && !op->source.surface.buffer.memory && !op->dst.buffer.memory && !op->source.surface.wrap && !op->dst.wrap
        && !op->source.surface.buffer.byte_xor && !op->dst.buffer.byte_xor
        && (op->source.surface.format == format) && (gfx3d_pack_color(format, 0xffffffff) == all)
        && !gfx3d_format_ten_bits(format) && (op->source.convert == GFX3D_CONVERT_BYTES)
        && (op->source.filter != GFX3D_FILTER_LINEAR) && (op->source.alpha_mask == GFX3D_ALPHA_MASK_OFF)
        && step_of_one(&op->source.x) && step_of_one(&op->source.y)
        && (op->precision == GFX3D_BLIT_STORED) && ((op->write_mask & all) == all)
        && (op->source_key.mode == GFX3D_KEY_OFF) && (op->dest_key.mode == GFX3D_KEY_OFF)
        && (op->result_key.mode == GFX3D_KEY_OFF) && (op->outcome[0].action == GFX3D_BLIT_STORE_ROP)
        && (op->outcome[0].rop == 0xcc) && !op->result_clear && !op->result_set && !op->blend.enable
        && !op->depth.enable;
}

/* A plain copy from a buffer whose copy holds drawing video memory lacks goes from that copy's image into the
   destination's on the device, held as a fill into a copy is, and waits for no read-back. Any other blit is refused,
   and drawn in memory after what it reads and writes over. */
static int
gpu_blit(void *priv, const gfx3d_blit_t *op)
{
    static const float       every_byte[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    gpu_t                   *v             = (gpu_t *) priv;
    const gfx3d_blit_rect_t *r             = op->rects;
    surface_t                source;
    surface_t                target;
    surface_t               *src;
    surface_t               *dst;
    rect_t                   to;
    rect_t                   from;
    rect_t                   held;
    span_t                   to_span;
    span_t                   from_span;

    if (!plain_copy(op))
        return 0;
    to.left   = (r->left > op->clip_left) ? r->left : op->clip_left;
    to.top    = (r->top > op->clip_top) ? r->top : op->clip_top;
    to.right  = (r->right < op->clip_right) ? r->right : op->clip_right;
    to.bottom = (r->bottom < op->clip_bottom) ? r->bottom : op->clip_bottom;
    if (rect_empty(&to))
        return GFX3D_BLIT_LANDED;
    from.left   = r->src_x + (to.left - r->left);
    from.top    = r->src_y + (to.top - r->top);
    from.right  = from.left + (to.right - to.left);
    from.bottom = from.top + (to.bottom - to.top);
    if ((to.left < 0) || (to.top < 0) || (from.left < 0) || (from.top < 0))
        return 0;
    memset(&source, 0, sizeof(source));
    source.buffer = op->source.surface.buffer;
    source.bytes  = gfx3d_bytes_per_pixel(op->dst.format);
    source.format = op->dst.format;
    target        = source;
    target.buffer = op->dst.buffer;
    src           = find(v, &source);
    dst           = find(v, &target);
    if (!src || !src->dirty || !pages_hold(&v->mem, &target))
        return 0;
    /* each copy as far as it will hold, apart from the other and from every other copy, inside the memory */
    held      = rect_cover(&src->valid, &from);
    from_span = surface_span(&source, &held);
    held      = dst ? rect_cover(&dst->valid, &to) : to;
    to_span   = surface_span(&target, &held);
    if (span_overlaps(&from_span, &to_span) || (from_span.end > v->mem.size) || (to_span.end > v->mem.size)
        || conflicts(v, &from_span, src) || conflicts(v, &to_span, dst))
        return 0;
    flush(v);
    v->batch = 0; /* the copies may grow under it */
    src      = acquire(v, &source, &from, src->width, src->height);
    dst      = src ? acquire(v, &target, &to, 0, 0) : NULL;
    if (!dst || (find(v, &source) != src) || !rect_contains(&src->valid, &from))
        return 0; /* no image for either, or the source's went for the destination's */
    v->device->copy(v->dev, src->image, dst->image, &from, to.left, to.top);
    v->device->clear(v->dev, dst->written, &to, every_byte);
    mark_drawn(dst, &to);
    dst->write_mask |= 0xffffffff;
    dst->blended = dst->blended || src->blended;
    dst->used    = v->epoch;
    v->live      = 1;
    return GFX3D_BLIT_HELD;
}

static void
gpu_cpu_written(void *priv, uint32_t offset, uint32_t size)
{
    gpu_t             *v     = (gpu_t *) priv;
    const span_t       range = { offset, (uint64_t) offset + size };
    span_t             texels[GFX3D_GPU_TEXTURES * GFX3D_MAX_LEVELS];
    const unsigned int n = v->batch ? drawn_texels(v, &v->batch_state, texels) : 0;

    v->epoch++; /* copies and textures compare video memory with their snapshots before their next draw */
    /* which the batch's would not */
    if (spans_overlap(texels, n, &range))
        v->batch = 0;
}

static int
gpu_deferred(const void *priv)
{
    return ((const gpu_t *) priv)->live;
}

static void
gpu_transfers(const void *priv, gfx3d_transfers_t *transfers)
{
    *transfers = ((const gpu_t *) priv)->transfers;
}

/* ---- Creation ---- */

static void
gpu_close(void *priv)
{
    gpu_t *v = (gpu_t *) priv;

    /* drawing not yet synchronized is dropped: video memory may already be gone */
    if (v->dev) {
        for (int i = 0; i < GPU_MAX_SURFACES; i++) {
            free_images(v, &v->surfaces[i]);
            free(v->surfaces[i].snapshot);
        }
        for (int i = 0; i < GPU_MAX_PAGES; i++)
            free_page(v, &v->pages[i]);
        v->device->release(v->dev, v->destination);
        v->device->close(v->dev);
    }
    while (v->cache.oldest) {
        texture_t *t = (texture_t *) v->cache.oldest;

        gfx3d_texcache_remove(&v->cache, &t->cached);
        free(t);
    }
    free(v->batch_vertices);
    free(v->staging);
    free(v->readback);
    free(v->pending_bytes);
    free(v);
}

/* The backend on a device of a driver it names; NULL when the host cannot run it, or with hardware when the device
   rasterizes on the CPU. */
static void *
gpu_init(const gfx3d_memory_t *mem, const gfx3d_device_t *device, const char *driver, int hardware)
{
    gpu_t *v = (gpu_t *) calloc(1, sizeof(gpu_t));

    if (!v)
        return NULL;
    v->mem            = *mem;
    v->device         = device;
    v->batch_vertices = (float *) malloc(GPU_BATCH_FLOATS * sizeof(float));
    v->dev            = v->batch_vertices ? device->open(driver, hardware) : NULL;
    if (!v->dev) {
        gpu_close(v);
        return NULL;
    }
    return v;
}

#define GPU_OPS(init_fn)                            \
    {                                               \
        .init              = init_fn,               \
        .close             = gpu_close,             \
        .draw              = gpu_draw,              \
        .draw_line         = gpu_draw_line,         \
        .synchronize       = gpu_synchronize,       \
        .synchronize_range = gpu_synchronize_range, \
        .synchronize_begin = gpu_synchronize_begin, \
        .synchronize_try   = gpu_synchronize_try,   \
        .cpu_written       = gpu_cpu_written,       \
        .fill              = gpu_fill,              \
        .blit              = gpu_blit,              \
        .deferred          = gpu_deferred,          \
        .transfers         = gpu_transfers          \
    }

static void *
vulkan_init(const gfx3d_memory_t *mem, int hardware)
{
    return gpu_init(mem, &gfx3d_sdl_gpu_device, "vulkan", hardware);
}

static void *
metal_init(const gfx3d_memory_t *mem, int hardware)
{
    return gpu_init(mem, &gfx3d_sdl_gpu_device, "metal", hardware);
}

static void *
opengl_init(const gfx3d_memory_t *mem, int hardware)
{
    return gpu_init(mem, &gfx3d_gl_device, NULL, hardware);
}

const gfx3d_backend_ops_t gfx3d_vulkan_ops = GPU_OPS(vulkan_init);
const gfx3d_backend_ops_t gfx3d_metal_ops  = GPU_OPS(metal_init);
const gfx3d_backend_ops_t gfx3d_opengl_ops = GPU_OPS(opengl_init);
