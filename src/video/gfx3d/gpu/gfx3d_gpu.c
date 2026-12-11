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
 *          Blits of MPEG motion compensation, Y8 blocks of a prediction,
 *          an average of two and a residual, are held as blocks and drawn
 *          a draw per copy they write by gfx3d_mc.frag, from destination
 *          images copied from the copies they read, their residuals
 *          uploaded in one texel image. A copy of Y8 rows grows to the
 *          blocks beside it on the device; field blocks lie every other
 *          row of a frame's copy. Blocks draw before one that reads what
 *          they write, and before anything else is drawn or synchronized.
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
GPU_SAME(SH_TEXEL_LIMIT, GFX3D_TEXEL_LIMIT);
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
    void          *mc_copy; /* colour: the destination image blocks of motion compensation read it from */
    int            mc_copy_width, mc_copy_height;
    rect_t         mc_written[3]; /* colour: what blocks not yet drawn write: every row, the even rows, the odd */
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

#define GPU_MC_DEAD 16 /* images of moved copies that wait for a submit */

/* A block of motion compensation not yet drawn: the pixels it writes in its copy, every rows'th row of r, and as
   gfx3d_mc.vert takes them what it holds (SH_MC_*), its constant, its rounding, each source's index, first texel,
   rows apart and weights, and its residual's first value. */
typedef struct mc_block_t {
    surface_t *dst;
    rect_t     r;
    int        rows, mode, constant, round;
    int        source[2], x[2], y[2], step[2], wx[2], wy[2];
    int        residual;
} mc_block_t;

/* The blocks of motion compensation not yet drawn, and what they read. */
typedef struct mc_t {
    mc_block_t  *blocks;
    int          n;
    surface_t   *source[GFX3D_MC_SOURCES]; /* the copies they read */
    rect_t       read[GFX3D_MC_SOURCES];   /* and the pixels of each */
    int          sources;
    uint16_t    *values; /* their residuals, block after block */
    size_t       nvalues;
    void        *residual;          /* the texel image the values go to */
    unsigned int epoch;             /* at the first block */
    void        *dead[GPU_MC_DEAD]; /* images of moved copies, released at the next submit */
    int          ndead;
} mc_t;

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

    mc_t mc;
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

/* Runs what the device was given and waits for it; images put by while it might use them go then. */
static void
submit(gpu_t *v)
{
    v->device->finish(v->dev);
    while (v->mc.ndead)
        v->device->release(v->dev, v->mc.dead[--v->mc.ndead]);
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
    v->device->release(v->dev, s->mc_copy);
    s->image          = NULL;
    s->written        = NULL;
    s->mc_copy        = NULL;
    s->width          = 0;
    s->height         = 0;
    s->mc_copy_width  = 0;
    s->mc_copy_height = 0;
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
fill_stage(const gfx3d_state_t *st, unsigned int i, draw_t *d)
{
    const gfx3d_texture_t *tex = &st->texture[i];

    d->sampling[i][0]     = (int32_t) tex->wrap_s;
    d->sampling[i][1]     = (int32_t) tex->wrap_t;
    d->borders[i]         = tex->border_color;
    d->sampling[i][2]     = (int32_t) tex->mag_filter;
    d->sampling[i][3]     = (int32_t) tex->min_filter;
    d->stage_mode[i][0]   = (int32_t) tex->mip_filter;
    d->stage_mode[i][1]   = !tex->fixed_lod
        && ((tex->mip_filter != GFX3D_MIP_NONE) || (tex->min_filter != tex->mag_filter) || gfx3d_stage_reads_detail(st, i));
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
        fill_stage(st, i, d);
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
flush_batch(gpu_t *v)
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

static void mc_flush(gpu_t *v);

/* Draws what waits: the blocks of motion compensation, and the batch. */
static void
flush(gpu_t *v)
{
    mc_flush(v);
    flush_batch(v);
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

/* ---- Motion compensation ---- */

#define GPU_MC_BLOCKS 4096                           /* blocks a draw holds */
#define GPU_MC_WIDTH  1024                           /* texels a row of the residual image, four values each */
#define GPU_MC_VALUES ((size_t) GPU_MC_BLOCKS * 256) /* residual values the image holds */
#define GPU_MC_REACH  64                             /* rows past what a copy holds that it grows by to take a region */

_Static_assert((GPU_MC_BLOCKS * 6 * GFX3D_VERTEX_FLOATS) <= GPU_BATCH_FLOATS, "a draw of blocks fits the batch's vertices");
_Static_assert(GFX3D_VERTEX_FLOATS == 26, "gfx3d_mc.vert takes 26 floats a vertex");

/* The Mc block of gfx3d_mc.glsl, std140. */
typedef struct mc_uniforms_t {
    float size[2];
    float y_dir;
    float unused;
} mc_uniforms_t;

/* Bytes of a buffer: n from first, on each of rows rows pitch bytes apart. */
typedef struct mc_region_t {
    int64_t first, n, rows, pitch;
} mc_region_t;

/* Where a region lies in a copy: its pixels r, every rows'th row of them. */
typedef struct mc_spot_t {
    surface_t *s;
    rect_t     r;
    int        rows;
} mc_spot_t;

/* A blit of motion compensation: the bytes it writes, w by h pixels; S averaged with D, or stored; S a byte of the
   caller's, or texels of video memory with the next along x and y weighed in by wx and wy of 256; and its residual's
   values, pitch bytes a row, or none. */
typedef struct mc_blit_t {
    mc_region_t    dst;
    int            w, h;
    int            average, round;
    int            still, value;
    mc_region_t    src;
    int            wx, wy;
    const uint8_t *residual;
    int64_t        residual_pitch;
} mc_blit_t;

static int64_t
mc_end(const mc_region_t *g)
{
    return g->first + (g->rows - 1) * g->pitch + g->n;
}

/* The first texel an axis reads from origin, and the weight a linear filter gives the next; 0 when its steps are not
   a texel a pixel, unheld, or its accumulator wraps across n pixels. */
static int
mc_axis(const gfx3d_step_t *s, int origin, int n, int linear, int64_t *first, int *weight)
{
    const uint64_t den = s->denominator ? s->denominator : 1;

    if (s->clamp || (s->step != den) || (linear && (s->limit != INT32_MAX))
        || (((uint64_t) s->phase + (uint64_t) (n - 1) * s->step) > UINT32_MAX))
        return 0;
    *first  = (int64_t) origin + (int64_t) (s->phase / den);
    *weight = linear ? (int) (((uint64_t) (s->phase % den) << 8) / den) : 0;
    return *first >= 0;
}

/* Whether a buffer lies in rows a pixel a byte, of memory of the caller's when callers says so, else of video memory. */
static int
mc_buffer(const gfx3d_buffer_t *b, int callers)
{
    return (b->layout == GFX3D_LAYOUT_ROWS) && !b->log2_interleave && !b->byte_xor
        && (callers ? (b->memory && !b->memory->pages) : !b->memory);
}

/* Whether a blit is one of motion compensation, which blocks draw, and what it reads and writes: Y8 pixels of a
   rectangle the clip leaves whole, in rows of video memory, stored or averaged with what they hold, (S + D + round)
   / 2, S of Y8 texels of video memory at unit steps, the nearest or the linear filter's four weighed in one sum and
   rounded once, or a byte of the caller's at every pixel; and a residual of the caller's added and held to 0 to
   255, but not to an average. No key, mask, pattern, blend, reduction, selector or boundary. The blit must ask for
   what motion compensation alone does, a residual, an average or a filter rounded once, so that no other blit
   changes path. */
static int
mc_shaped(const gfx3d_blit_t *op, mc_blit_t *m)
{
    const gfx3d_blit_source_t   *src    = &op->source;
    const gfx3d_blit_residual_t *res    = &src->residual;
    const gfx3d_buffer_t        *sb     = &src->surface.buffer;
    const gfx3d_blit_rect_t     *r      = op->rects;
    const int                    linear = src->filter == GFX3D_FILTER_LINEAR;
    int64_t                      u;
    int64_t                      t;

    memset(m, 0, sizeof(mc_blit_t));
    m->average = op->outcome[0].action == GFX3D_BLIT_STORE_AVERAGE;
    if (!res->enable && !m->average && !(linear && src->round && src->round_once))
        return 0;
    if ((op->rect_count != 1) || op->clip_rects || (r->left < 0) || (r->top < 0) || (r->right <= r->left) || (r->bottom <= r->top)
        || (r->left < op->clip_left) || (r->top < op->clip_top) || (r->right > op->clip_right) || (r->bottom > op->clip_bottom)
        || (op->dst.format != GFX3D_FMT_Y8) || !mc_buffer(&op->dst.buffer, 0) || !op->dst.buffer.pitch
        || (src->kind != GFX3D_BLIT_SRC_SURFACE) || (src->surface.format != GFX3D_FMT_Y8) || (src->convert != GFX3D_CONVERT_CHANNELS)
        || src->bounded || src->zero_extend || src->key_after_blend || (src->key_taps != GFX3D_KEY_TAPS_NONE)
        || (src->alpha_mask != GFX3D_ALPHA_MASK_OFF)
        || (linear && (!src->round || !src->round_once || src->rows_first || (src->weight_bits && (src->weight_bits < 8))))
        || (op->precision != GFX3D_BLIT_STORED) || ((op->write_mask & 0xff) != 0xff)
        || ((op->pattern.kind == GFX3D_PATTERN_MONO) && op->pattern.transparent) || (op->source_key.mode != GFX3D_KEY_OFF)
        || (op->dest_key.mode != GFX3D_KEY_OFF) || (op->result_key.mode != GFX3D_KEY_OFF) || op->result_clear || op->result_set
        || op->blend.enable || op->depth.enable || (op->select.kind != GFX3D_SELECT_NONE) || op->boundary.enable
        || op->triples.enable || (gfx3d_rgb_yuv_matrix_of(&op->to_yuv) == &op->to_yuv) || (op->reduce.dither != GFX3D_DITHER_NONE)
        || op->reduce.diffuse || op->reduce.round
        || (m->average ? ((op->average_breaks & 0x7f) || res->enable)
                       : ((op->outcome[0].action != GFX3D_BLIT_STORE_ROP) || (op->outcome[0].rop != 0xcc))))
        return 0;
    m->w         = r->right - r->left;
    m->h         = r->bottom - r->top;
    m->round     = op->average_round != 0;
    m->dst.first = (int64_t) op->dst.buffer.offset + (int64_t) r->top * op->dst.buffer.pitch + r->left;
    m->dst.n     = m->w;
    m->dst.rows  = m->h;
    m->dst.pitch = op->dst.buffer.pitch;
    if (!src->x.step && !src->y.step) {
        /* the same byte at every pixel */
        const uint32_t dx = src->x.denominator;
        const uint32_t dy = src->y.denominator;

        u = (int64_t) r->src_x + ((dx > 1) ? (src->x.phase / dx) : src->x.phase);
        t = (int64_t) r->src_y + ((dy > 1) ? (src->y.phase / dy) : src->y.phase);
        if (!mc_buffer(sb, 1) || linear || src->x.clamp || src->y.clamp || (u < 0) || (t < 0)
            || (((int64_t) sb->offset + t * sb->pitch + u) >= (int64_t) sb->memory->size))
            return 0;
        m->still = 1;
        m->value = sb->memory->base[sb->offset + t * sb->pitch + u];
    } else {
        if (!mc_buffer(sb, 0) || !sb->pitch || !mc_axis(&src->x, r->src_x, m->w, linear, &u, &m->wx)
            || !mc_axis(&src->y, r->src_y, m->h, linear, &t, &m->wy))
            return 0;
        m->src.first = (int64_t) sb->offset + t * sb->pitch + u;
        m->src.n     = m->w + (m->wx != 0);
        m->src.rows  = m->h + (m->wy != 0);
        m->src.pitch = sb->pitch;
        /* walked, a source over the destination but not on it reads what the pixels before wrote */
        if ((op->order == GFX3D_BLIT_WALKED) && (m->src.first < mc_end(&m->dst)) && (m->dst.first < mc_end(&m->src))
            && ((m->src.first != m->dst.first) || (m->src.pitch != m->dst.pitch) || m->wx || m->wy))
            return 0;
    }
    if (res->enable) {
        const gfx3d_buffer_t *rb = &res->surface.buffer;
        int                   w;

        if (!mc_buffer(rb, 1) || !mc_axis(&res->x, 0, m->w, 0, &u, &w) || !mc_axis(&res->y, 0, m->h, 0, &t, &w) || u || t
            || (((int64_t) rb->offset + (int64_t) (m->h - 1) * rb->pitch + 2 * (int64_t) m->w) > (int64_t) rb->memory->size)
            || (((size_t) m->w * (size_t) m->h) > GPU_MC_VALUES))
            return 0;
        m->residual       = rb->memory->base + rb->offset;
        m->residual_pitch = rb->pitch;
    }
    return 1;
}

/* Whether a copy holds Y8 pixels in rows of video memory, as blocks draw them. */
static int
mc_kind(const surface_t *s)
{
    return s->in_use && !s->is_depth && (s->format == GFX3D_FMT_Y8) && !s->zero_extend && mc_buffer(&s->buffer, 0) && s->buffer.pitch;
}

/* Where a region lies in a copy, its rows 1 or 2 of the copy's apart; 0 when they lie otherwise, or it crosses the
   end of a row. */
static int
mc_lies(surface_t *s, const mc_region_t *g, mc_spot_t *at)
{
    const int64_t p    = s->buffer.pitch;
    const int64_t d    = g->first - (int64_t) s->buffer.offset;
    const int64_t y    = (d >= 0) ? (d / p) : -((p - 1 - d) / p);
    const int64_t x    = d - y * p;
    const int64_t rows = (g->rows == 1) ? 1 : (g->pitch / p);

    if (((g->rows > 1) && (g->pitch != p) && (g->pitch != (2 * p))) || ((x + g->n) > p) || (y < -GFX3D_DEVICE_MAX_SIZE)
        || ((y + rows * (g->rows - 1)) >= GFX3D_DEVICE_MAX_SIZE))
        return 0;
    at->s    = s;
    at->rows = (int) rows;
    at->r    = (rect_t) { (int) x, (int) y, (int) (x + g->n), (int) (y + rows * (g->rows - 1) + 1) };
    return 1;
}

/* Rows an image of a copy takes to grow to a bottom row without growing again soon. */
static int
mc_room(int bottom)
{
    if (bottom < 128)
        return 256;
    return ((2 * bottom) <= GFX3D_DEVICE_MAX_SIZE) ? (2 * bottom) : bottom;
}

/* The region of one pitch that holds regions a and b, both of it: their rows from the column where the shortest run
   of columns that holds both begins; 0 when no run within a row does. */
static int
mc_unite(const mc_region_t *a, const mc_region_t *b, mc_region_t *out)
{
    const int64_t p      = a->pitch;
    const int64_t ab     = ((b->first % p) - (a->first % p) + p) % p; /* b's first column from a's */
    const int64_t ba     = (p - ab) % p;
    const int64_t from_a = (a->n > (ab + b->n)) ? a->n : (ab + b->n);
    const int64_t from_b = (b->n > (ba + a->n)) ? b->n : (ba + a->n);
    const int     at_a   = from_a <= from_b;
    const int64_t ra     = a->first - (at_a ? 0 : ba);
    const int64_t rb     = b->first - (at_a ? ab : 0);
    const int64_t first  = (ra < rb) ? ra : rb;
    const int64_t last   = ((ra + (a->rows - 1) * p) > (rb + (b->rows - 1) * p)) ? (ra + (a->rows - 1) * p) : (rb + (b->rows - 1) * p);

    if (((at_a ? from_a : from_b) > p) || (first < 0))
        return 0;
    out->first = first;
    out->n     = at_a ? from_a : from_b;
    out->rows  = (last - first) / p + 1;
    out->pitch = p;
    return 1;
}

/* A region as one of pitch p, its own or half of it, its rows then every other row of p; 0 when a row is wider. */
static int
mc_as(const mc_region_t *g, int64_t p, mc_region_t *out)
{
    *out       = *g;
    out->pitch = p;
    if ((g->n > p) || ((g->rows > 1) && (g->pitch != p) && (g->pitch != (2 * p))))
        return 0;
    if ((g->rows > 1) && (g->pitch != p))
        out->rows = 2 * g->rows - 1;
    return 1;
}

/* What a copy holds, as a region. */
static mc_region_t
mc_held(const surface_t *s)
{
    mc_region_t h;

    h.first = (int64_t) s->buffer.offset + (int64_t) s->valid.top * s->buffer.pitch + s->valid.left;
    h.n     = s->valid.right - s->valid.left;
    h.rows  = s->valid.bottom - s->valid.top;
    h.pitch = s->buffer.pitch;
    return h;
}

/* Whether a copy holds bytes of span. */
static int
mc_over(const surface_t *s, const span_t *span)
{
    const span_t ss = surface_span(s, &s->valid);

    return s->in_use && !rect_empty(&s->valid) && span_overlaps(&ss, span);
}

/* Rows of pitch p between two spans; 0 when they meet. */
static int64_t
mc_gap(const span_t *a, const span_t *b, int64_t p)
{
    if (a->end <= b->begin)
        return (int64_t) (b->begin - a->end) / p;
    if (b->end <= a->begin)
        return (int64_t) (a->begin - b->end) / p;
    return 0;
}

static rect_t
mc_moved(const rect_t *r, int dx, int dy)
{
    return rect_empty(r) ? *r : (rect_t) { r->left + dx, r->top + dy, r->right + dx, r->bottom + dy };
}

static int
mc_reads(const mc_t *mc, const surface_t *s)
{
    for (int k = 0; k < mc->sources; k++)
        if (mc->source[k] == s)
            return 1;
    return 0;
}

/* Whether blocks not yet drawn read or write a copy. */
static int
mc_refers(const mc_t *mc, const surface_t *s)
{
    for (int i = 0; i < mc->n; i++)
        if (mc->blocks[i].dst == s)
            return 1;
    return mc_reads(mc, s);
}

/* Blocks not yet drawn take what they read and write of copy from at (dx, dy) of copy to. */
static void
mc_retarget(mc_t *mc, surface_t *from, surface_t *to, int dx, int dy)
{
    rect_t written[3];

    for (int i = 0; i < mc->n; i++) {
        mc_block_t *b = &mc->blocks[i];

        for (int j = 0; j < 2; j++)
            if ((b->mode & (j ? SH_MC_AVERAGED : SH_MC_SAMPLED)) && (mc->source[b->source[j]] == from)) {
                b->x[j] += dx;
                b->y[j] += dy;
            }
        if (b->dst == from) {
            b->dst = to;
            b->r   = mc_moved(&b->r, dx, dy);
        }
    }
    for (int k = 0; k < mc->sources; k++)
        if (mc->source[k] == from) {
            mc->source[k] = to;
            mc->read[k]   = mc_moved(&mc->read[k], dx, dy);
        }
    /* an odd move swaps the even rows and the odd */
    for (int c = 0; c < 3; c++)
        written[(c && (dy & 1)) ? (3 - c) : c] = mc_moved(&from->mc_written[c], dx, dy);
    for (int c = 0; c < 3; c++) {
        from->mc_written[c] = (rect_t) { 0, 0, 0, 0 };
        to->mc_written[c]   = rect_cover(&to->mc_written[c], &written[c]);
    }
}

/* Releases an image once the device is done with it: at the next submit, or now when too many wait. */
static void
mc_bury(gpu_t *v, void *image)
{
    if (!image)
        return;
    if (v->mc.ndead == GPU_MC_DEAD)
        submit(v);
    v->mc.dead[v->mc.ndead++] = image;
}

/* Lets a copy's slot go, its images released once the device is done with them. */
static void
mc_free(gpu_t *v, surface_t *s)
{
    mc_bury(v, s->image);
    mc_bury(v, s->written);
    mc_bury(v, s->mc_copy);
    free(s->snapshot);
    memset(s, 0, sizeof(surface_t));
}

/* Takes the copies of members, the first the base, into one copy of pitch p at offset o that holds want: video
   memory's bytes uploaded where the base held none, the pixels of members that hold drawing copied on the device,
   and blocks not yet drawn moved with them. The base keeps its images where want fits them unmoved; with no members,
   a copy is made. */
static surface_t *
mc_take_in(gpu_t *v, surface_t **members, int count, int p, uint32_t o, const rect_t *want)
{
    static const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    mc_t              *mc      = &v->mc;
    surface_t         *base    = count ? members[0] : NULL;
    rect_t             at[GPU_MAX_SURFACES];
    int                reads = 0;
    int                fresh;
    int                width;
    int                height;
    void              *image   = NULL;
    void              *written = NULL;
    void              *copy    = NULL;

    land(v); /* a read-back in flight may take the members */
    for (int i = 0; i < count; i++) {
        const int64_t d = mc_held(members[i]).first - (int64_t) o;
        const int     x = (int) (d % p);
        const int     y = (int) (d / p);

        at[i] = (rect_t) { x, y, x + members[i]->valid.right - members[i]->valid.left, y + members[i]->valid.bottom - members[i]->valid.top };
        reads |= mc_reads(mc, members[i]);
    }
    if (!base) {
        surface_t *oldest = NULL;

        /* the copy slot() lets go of, when none is free, as it picks it: blocks may read it */
        for (int i = 0; i < GPU_MAX_SURFACES; i++) {
            surface_t *s = &v->surfaces[i];

            if (!s->in_use) {
                oldest = NULL;
                break;
            }
            if (!s->dirty && (!oldest || (s->used < oldest->used)))
                oldest = s;
        }
        if (oldest && mc_refers(mc, oldest))
            mc_flush(v);
        base = slot(v);
        if (!base)
            return NULL;
        drop(base);
    } else if (!base->dirty)
        refresh(v, base);
    fresh  = !count || memcmp(&at[0], &base->valid, sizeof(rect_t)) || (want->right > base->width) || (want->bottom > base->height);
    width  = fresh ? next_pow2(want->right) : base->width;
    height = fresh ? next_pow2(mc_room(want->bottom)) : base->height;
    if ((width > GFX3D_DEVICE_MAX_SIZE) || (height > GFX3D_DEVICE_MAX_SIZE))
        return NULL;
    if (fresh) {
        image   = v->device->image(v->dev, GFX3D_IMAGE_COLOR, width, height);
        written = v->device->image(v->dev, GFX3D_IMAGE_COLOR, width, height);
    }
    if (reads && (fresh || !base->mc_copy))
        copy = v->device->image(v->dev, GFX3D_IMAGE_DESTINATION, width, height);
    if ((fresh && (!image || !written)) || (reads && (fresh || !base->mc_copy) && !copy)) {
        v->device->release(v->dev, image);
        v->device->release(v->dev, written);
        v->device->release(v->dev, copy);
        return NULL;
    }
    if (fresh) {
        const rect_t all = { 0, 0, width, height };

        v->device->clear(v->dev, written, &all, zero);
        if (count) {
            v->device->copy(v->dev, base->image, image, &base->valid, at[0].left, at[0].top);
            v->device->copy(v->dev, base->written, written, &base->valid, at[0].left, at[0].top);
        }
        mc_bury(v, base->image);
        mc_bury(v, base->written);
        mc_bury(v, base->mc_copy);
        base->image          = image;
        base->written        = written;
        base->mc_copy        = NULL;
        base->mc_copy_width  = 0;
        base->mc_copy_height = 0;
        base->width          = width;
        base->height         = height;
    }
    if (copy) {
        base->mc_copy        = copy;
        base->mc_copy_width  = width;
        base->mc_copy_height = height;
    }
    memset(&base->buffer, 0, sizeof(base->buffer));
    base->buffer.offset = o;
    base->buffer.pitch  = (uint32_t) p;
    base->buffer.layout = GFX3D_LAYOUT_ROWS;
    base->in_use        = 1;
    base->is_depth      = 0;
    base->bytes         = 1;
    base->format        = GFX3D_FMT_Y8;
    base->zero_extend   = 0;
    base->reach         = (rect_t) { 0, 0, 0, 0 };
    if (count) {
        const rect_t *r0      = &at[0];
        const rect_t  band[4] = {
            { want->left, want->top,  want->right, r0->top      },
            { want->left, r0->bottom, want->right, want->bottom },
            { want->left, r0->top,    r0->left,    r0->bottom   },
            { r0->right,  r0->top,    want->right, r0->bottom   }
        };

        for (int i = 0; i < 4; i++)
            if (!rect_empty(&band[i])) {
                upload(v, base, &band[i]);
                v->device->clear(v->dev, base->written, &band[i], zero);
            }
        base->drawn = mc_moved(&base->drawn, r0->left - base->valid.left, r0->top - base->valid.top);
        mc_retarget(mc, base, base, r0->left - base->valid.left, r0->top - base->valid.top);
    } else
        upload(v, base, want);
    for (int i = 1; i < count; i++) {
        surface_t   *m     = members[i];
        const rect_t drawn = mc_moved(&m->drawn, at[i].left - m->valid.left, at[i].top - m->valid.top);

        if (m->dirty) {
            v->device->copy(v->dev, m->image, base->image, &m->valid, at[i].left, at[i].top);
            v->device->copy(v->dev, m->written, base->written, &m->valid, at[i].left, at[i].top);
        }
        base->dirty |= m->dirty;
        base->drawn = rect_cover(&base->drawn, &drawn);
        base->blended |= m->blended;
        base->write_mask |= m->write_mask;
        mc_retarget(mc, m, base, at[i].left - m->valid.left, at[i].top - m->valid.top);
        mc_free(v, m);
    }
    base->valid = *want;
    if (!base->dirty) {
        snap(v, base);
        base->checked = v->epoch;
    }
    base->used = v->epoch;
    return base;
}

/* The copy that holds a region, and where the region lies there; 0 when none can. A region of rows a field's goes
   into the copy of its frame, a row into a copy of any pitch. The copy takes in those of its pitch near the region
   where one run of columns within a row holds them all, moved when the run begins left of or above them, and every
   other copy over its bytes goes into video memory first. */
static int
mc_hold(gpu_t *v, const mc_region_t *g, mc_spot_t *at)
{
    const span_t gs = { (uint64_t) g->first, (uint64_t) mc_end(g) };
    surface_t   *members[GPU_MAX_SURFACES];
    surface_t   *base;
    int          count = 0;
    int64_t      p     = g->pitch;
    mc_region_t  u;
    span_t       span;
    rect_t       want;
    uint32_t     o;

    if (gs.end > v->mem.size)
        return 0;
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        surface_t *s = &v->surfaces[i];

        if (mc_kind(s) && !rect_empty(&s->valid) && mc_lies(s, g, at) && (at->r.top >= 0) && rect_contains(&s->valid, &at->r)) {
            refresh(v, s);
            s->used = v->epoch;
            return 1;
        }
    }
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        const surface_t *s  = &v->surfaces[i];
        const span_t     ss = surface_span(s, &s->valid);

        if (mc_kind(s) && !rect_empty(&s->valid) && (g->n <= (int64_t) s->buffer.pitch)
            && ((g->rows == 1) || (g->pitch == (2 * (int64_t) s->buffer.pitch))) && span_overlaps(&ss, &gs)) {
            p = s->buffer.pitch;
            break;
        }
    }
    if (!mc_as(g, p, &u))
        return 0;
    for (int more = 1; more;) {
        more = 0;
        for (int i = 0; i < GPU_MAX_SURFACES; i++) {
            surface_t        *s    = &v->surfaces[i];
            const span_t      us   = { (uint64_t) u.first, (uint64_t) mc_end(&u) };
            const mc_region_t held = mc_held(s);
            span_t            ss;
            mc_region_t       both;
            int               j = 0;

            while ((j < count) && (members[j] != s))
                j++;
            if ((j < count) || !mc_kind(s) || rect_empty(&s->valid) || (s->buffer.pitch != p))
                continue;
            ss = surface_span(s, &s->valid);
            if ((mc_gap(&ss, &us, p) <= GPU_MC_REACH) && mc_unite(&u, &held, &both)) {
                u                = both;
                members[count++] = s;
                more             = 1;
            }
        }
    }
    /* the base holds most */
    for (int j = 1; j < count; j++)
        if (rect_pixels(&members[j]->valid) > rect_pixels(&members[0]->valid)) {
            base       = members[0];
            members[0] = members[j];
            members[j] = base;
        }
    span = (span_t) { (uint64_t) u.first, (uint64_t) mc_end(&u) };
    if ((span.end > v->mem.size) || ((u.rows + GPU_MC_REACH) > GFX3D_DEVICE_MAX_SIZE))
        return 0;
    for (int i = 0; i < GPU_MAX_SURFACES; i++) {
        surface_t *s = &v->surfaces[i];
        int        j = 0;

        while ((j < count) && (members[j] != s))
            j++;
        if ((j == count) && mc_over(s, &span)) {
            const span_t ss = surface_span(s, &s->valid);

            if (mc_refers(&v->mc, s))
                mc_flush(v);
            write_back(v, &ss, 0);
            drop(s);
            if (mc_kind(s))
                mc_free(v, s); /* no target comes back for it */
        }
    }
    want = (rect_t) { 0, 0, 0, 0 };
    o    = 0;
    if (count) {
        /* where the base lies, when the run fits there */
        const int64_t d = u.first - (int64_t) members[0]->buffer.offset;
        const int64_t y = (d >= 0) ? (d / p) : -((p - 1 - d) / p);
        const int64_t x = d - y * p;
        mc_spot_t     spot;

        if ((y >= 0) && ((x + u.n) <= p)) {
            want = (rect_t) { (int) x, (int) y, (int) (x + u.n), (int) (y + u.rows) };
            o    = members[0]->buffer.offset;
        } else if ((count == 1) && mc_lies(members[0], g, &spot) && (spot.r.top >= 0)) {
            const rect_t c = rect_cover(&members[0]->valid, &spot.r);

            if ((c.right - c.left) <= u.n) {
                want = c;
                o    = members[0]->buffer.offset;
            }
        }
    }
    if (rect_empty(&want)) {
        /* rows above it to grow into */
        const int64_t above = ((u.first / p) < GPU_MC_REACH) ? (u.first / p) : GPU_MC_REACH;

        o    = (uint32_t) (u.first - above * p);
        want = (rect_t) { 0, (int) above, (int) u.n, (int) (above + u.rows) };
    }
    base = mc_take_in(v, members, count, (int) p, o, &want);
    return base && mc_lies(base, g, at) && (at->r.top >= 0) && rect_contains(&base->valid, &at->r);
}

/* Whether blocks not yet drawn write pixels that a read of every rows'th row of r of copy s takes. */
static int
mc_meets(const surface_t *s, const rect_t *r, int rows)
{
    for (int c = 0; c < 3; c++) {
        const rect_t met = rect_intersect(&s->mc_written[c], r);

        if (!rect_empty(&met) && ((rows == 1) || !c || ((c - 1) == (r->top & 1))))
            return 1;
    }
    return 0;
}

/* Whether a block, or what merges into the last, goes with the blocks not yet drawn: none of them writes what it
   reads, its sources fit beside theirs, and it fits their blocks and values. */
static int
mc_fits(const gpu_t *v, const mc_blit_t *m, const mc_spot_t *d, const mc_spot_t *s, int merge)
{
    const mc_t *mc    = &v->mc;
    const int   self  = m->average && !merge;                /* reads the destination */
    const int   reads = !m->still && (m->average || !merge); /* reads the source */
    const int   more  = (reads && !mc_reads(mc, s->s)) + (self && !mc_reads(mc, d->s) && (!reads || (d->s != s->s)));

    if ((reads && mc_meets(s->s, &s->r, s->rows)) || (self && mc_meets(d->s, &d->r, d->rows)))
        return 0;
    return (merge || (mc->n < GPU_MC_BLOCKS)) && (!m->residual || ((mc->nvalues + (size_t) m->w * (size_t) m->h) <= GPU_MC_VALUES))
        && ((mc->sources + more) <= GFX3D_MC_SOURCES);
}

/* The index the blocks read copy s by, its destination image made; -1 when none is free or can be made. */
static int
mc_source(gpu_t *v, surface_t *s)
{
    mc_t *mc = &v->mc;

    for (int k = 0; k < mc->sources; k++)
        if (mc->source[k] == s)
            return k;
    if (mc->sources == GFX3D_MC_SOURCES)
        return -1;
    if (!s->mc_copy || (s->mc_copy_width != s->width) || (s->mc_copy_height != s->height)) {
        v->device->release(v->dev, s->mc_copy);
        s->mc_copy        = v->device->image(v->dev, GFX3D_IMAGE_DESTINATION, s->width, s->height);
        s->mc_copy_width  = s->mc_copy ? s->width : 0;
        s->mc_copy_height = s->mc_copy ? s->height : 0;
        if (!s->mc_copy)
            return -1;
    }
    mc->source[mc->sources] = s;
    mc->read[mc->sources]   = (rect_t) { 0, 0, 0, 0 };
    return mc->sources++;
}

/* Source i of a block: the index k, the spot it reads at and the weights. */
static void
mc_take(mc_t *mc, mc_block_t *b, int i, int k, const mc_spot_t *at, int wx, int wy)
{
    b->source[i] = k;
    b->x[i]      = at->r.left;
    b->y[i]      = at->r.top;
    b->step[i]   = at->rows;
    b->wx[i]     = wx;
    b->wy[i]     = wy;
    mc->read[k]  = rect_cover(&mc->read[k], &at->r);
}

/* The blocks' memory and residual image, made at the first. */
static int
mc_ready(gpu_t *v)
{
    mc_t *mc = &v->mc;

    if (!mc->blocks)
        mc->blocks = (mc_block_t *) malloc(GPU_MC_BLOCKS * sizeof(mc_block_t));
    if (!mc->values)
        mc->values = (uint16_t *) calloc(GPU_MC_VALUES, sizeof(uint16_t));
    if (!mc->residual && mc->blocks && mc->values)
        mc->residual = v->device->image(v->dev, GFX3D_IMAGE_TEXELS, GPU_MC_WIDTH, (int) (GPU_MC_VALUES / (4 * GPU_MC_WIDTH)));
    return mc->residual != NULL;
}

/* A block's two triangles, every vertex carrying the block, as gfx3d_mc.vert takes them; past them. */
static float *
mc_vertices(const mc_block_t *b, float *out)
{
    static const int corner[6][2] = {
        { 0, 0 },
        { 1, 0 },
        { 0, 1 },
        { 1, 0 },
        { 1, 1 },
        { 0, 1 }
    };
    const float block[GFX3D_VERTEX_FLOATS] = {
        0.0f, 0.0f, (float) b->r.left, (float) b->r.top,
        (float) b->rows, (float) b->mode, (float) b->constant, (float) b->round,
        (float) b->source[0], (float) b->x[0], (float) b->y[0], (float) b->step[0],
        (float) b->wx[0], (float) b->wy[0], 0.0f,
        (float) b->wx[1], (float) b->wy[1], 0.0f,
        (float) b->source[1], (float) b->x[1], (float) b->y[1], (float) b->step[1],
        (float) b->residual, (float) (b->r.right - b->r.left), 0.0f, 0.0f
    };

    for (int i = 0; i < 6; i++, out += GFX3D_VERTEX_FLOATS) {
        memcpy(out, block, sizeof(block));
        out[0] = (float) (corner[i][0] ? b->r.right : b->r.left);
        out[1] = (float) (corner[i][1] ? b->r.bottom : b->r.top);
    }
    return out;
}

/* Draws the blocks not yet drawn: the pixels they read copied into the destination images of their copies, their
   residuals uploaded, then a draw into each copy they write. */
static void
mc_flush(gpu_t *v)
{
    mc_t         *mc = &v->mc;
    mc_uniforms_t u;
    gfx3d_batch_t b;

    if (!mc->n)
        return;
    for (int k = 0; k < mc->sources; k++) {
        const rect_t *r = &mc->read[k];

        if (rect_empty(r))
            continue;
        v->device->copy(v->dev, mc->source[k]->image, mc->source[k]->mc_copy, r, r->left, r->top);
        v->transfers.copies++;
        v->transfers.copied += (uint64_t) rect_pixels(r);
    }
    if (mc->nvalues) {
        const rect_t rows = { 0, 0, GPU_MC_WIDTH, (int) ((mc->nvalues + 4 * GPU_MC_WIDTH - 1) / (4 * GPU_MC_WIDTH)) };

        v->device->upload(v->dev, mc->residual, &rows, mc->values);
    }
    for (int i = 0; i < mc->n; i++) {
        surface_t *dst = mc->blocks[i].dst;
        float     *out = v->batch_vertices;

        if (!dst)
            continue;
        for (int j = i; j < mc->n; j++)
            if (mc->blocks[j].dst == dst) {
                out               = mc_vertices(&mc->blocks[j], out);
                mc->blocks[j].dst = NULL;
            }
        u.size[0] = (float) dst->width;
        u.size[1] = (float) dst->height;
        u.y_dir   = v->device->y_up ? -1.0f : 1.0f;
        u.unused  = 0.0f;
        memset(&b, 0, sizeof(b));
        b.program               = GFX3D_PROGRAM_MC;
        b.color                 = dst->image;
        b.written               = dst->written;
        b.clip                  = (rect_t) { 0, 0, dst->width, dst->height };
        b.pipeline.color_mask   = 15;
        b.pipeline.written_mask = 15;
        b.uniforms              = &u;
        b.uniform_bytes         = sizeof(u);
        b.texture[0]            = mc->residual;
        b.vertices              = v->batch_vertices;
        b.vertex_count          = (unsigned int) ((out - v->batch_vertices) / GFX3D_VERTEX_FLOATS);
        for (int k = 0; k < mc->sources; k++)
            b.source[k] = mc->source[k]->mc_copy;
        v->device->draw(v->dev, &b);
        v->transfers.draws++;
    }
    mc->n       = 0;
    mc->sources = 0;
    mc->nvalues = 0;
    for (int i = 0; i < GPU_MAX_SURFACES; i++)
        for (int c = 0; c < 3; c++)
            v->surfaces[i].mc_written[c] = (rect_t) { 0, 0, 0, 0 };
}

/* A blit of motion compensation as a block, held with those before it until something needs what they draw. The
   copies it writes and reads are found, grown or made; what it reads must not be what blocks not yet drawn write,
   which draw first. An average or a residual in place over the block before it, at its pixels, joins that block,
   as a decoder's three blits of a block of two references become one. */
static int
mc_blit(gpu_t *v, const gfx3d_blit_t *op)
{
    mc_t       *mc = &v->mc;
    mc_blit_t   m;
    mc_spot_t   d;
    mc_spot_t   s;
    mc_spot_t   again;
    mc_block_t *b;
    int         merge  = 0;
    int         first  = -1;
    int         second = -1;

    if (!mc_shaped(op, &m) || !mc_ready(v))
        return 0;
    flush_batch(v);
    v->batch = 0;
    if (mc->n && (mc->epoch != v->epoch))
        mc_flush(v);
    memset(&s, 0, sizeof(s));
    /* holding the source may move the destination's copy: once more then */
    for (int round = 0;; round++) {
        if (!mc_hold(v, &m.dst, &d) || (!m.still && !mc_hold(v, &m.src, &s)))
            return 0;
        if (mc_kind(d.s) && mc_lies(d.s, &m.dst, &again) && !memcmp(&again.r, &d.r, sizeof(rect_t)) && rect_contains(&d.s->valid, &d.r))
            break;
        if (round)
            return 0;
    }
    for (int tries = 0;; tries++) {
        const mc_block_t *last     = mc->n ? &mc->blocks[mc->n - 1] : NULL;
        const int         same     = last && (last->dst == d.s) && !memcmp(&last->r, &d.r, sizeof(rect_t)) && (last->rows == d.rows);
        const int         in_place = !m.still && (s.s == d.s) && !memcmp(&s.r, &d.r, sizeof(rect_t)) && (s.rows == d.rows);

        merge = same && (m.average ? !(last->mode & (SH_MC_AVERAGED | SH_MC_RESIDUAL)) : (in_place && m.residual && !(last->mode & SH_MC_RESIDUAL)));
        if (mc_fits(v, &m, &d, &s, merge))
            break;
        if (tries)
            return 0;
        mc_flush(v);
    }
    if (!merge && !m.still)
        first = mc_source(v, m.average ? d.s : s.s);
    if (m.average)
        second = mc_source(v, s.s);
    if ((!merge && !m.still && (first < 0)) || (m.average && (second < 0)))
        return 0;
    if (merge)
        b = &mc->blocks[mc->n - 1];
    else {
        if (!mc->n)
            mc->epoch = v->epoch;
        b = &mc->blocks[mc->n++];
        memset(b, 0, sizeof(mc_block_t));
        b->dst  = d.s;
        b->r    = d.r;
        b->rows = d.rows;
        if (m.still)
            b->constant = m.value;
        else {
            b->mode = SH_MC_SAMPLED;
            mc_take(mc, b, 0, first, m.average ? &d : &s, m.average ? 0 : m.wx, m.average ? 0 : m.wy);
        }
    }
    if (m.average) {
        b->mode |= SH_MC_AVERAGED;
        b->round = m.round;
        mc_take(mc, b, 1, second, &s, m.wx, m.wy);
    }
    if (m.residual) {
        b->mode |= SH_MC_RESIDUAL;
        b->residual = (int) mc->nvalues;
        for (int j = 0; j < m.h; j++)
            for (int i = 0; i < m.w; i++) {
                const uint8_t *p = m.residual + j * m.residual_pitch + 2 * i;

                mc->values[mc->nvalues++] = (uint16_t) (p[0] | (p[1] << 8));
            }
    }
    {
        const int c = (d.rows == 1) ? 0 : (1 + (d.r.top & 1));

        d.s->mc_written[c] = rect_cover(&d.s->mc_written[c], &d.r);
    }
    mark_drawn(d.s, &d.r);
    d.s->write_mask |= 0xffffffff;
    d.s->used = v->epoch;
    v->live   = 1;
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
   destination's on the device, held as a fill into a copy is, and waits for no read-back. A blit of motion
   compensation is a block (mc_blit). Any other blit is refused, and drawn in memory after what it reads and writes
   over. */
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
        return mc_blit(v, op);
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
        v->device->release(v->dev, v->mc.residual);
        while (v->mc.ndead)
            v->device->release(v->dev, v->mc.dead[--v->mc.ndead]);
        v->device->close(v->dev);
    }
    free(v->mc.blocks);
    free(v->mc.values);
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
