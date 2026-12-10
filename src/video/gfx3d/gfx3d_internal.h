/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the backends share.
 *
 *          A backend is a table of operations over its own state. The
 *          renderer calls them through gfx3d_backend_ops_t; an operation
 *          left NULL takes the default the comment beside it names.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_INTERNAL_H
#define VIDEO_GFX3D_INTERNAL_H

#include <math.h>
#include <stddef.h>
#include <string.h>
#include <86box/gfx3d.h>

/* Bytes of memory from offset on. */
typedef struct gfx3d_extent_t {
    uint32_t offset;
    uint32_t size;
} gfx3d_extent_t;

typedef struct gfx3d_backend_ops_t {
    /* The backend's state over the memory; NULL when the host cannot run it, or with hardware when its device
       rasterizes on the host CPU, as Mesa's lavapipe and llvmpipe do: the software backend is faster. */
    void *(*init)(const gfx3d_memory_t *mem, int hardware);
    void (*close)(void *priv);
    /* 0 when the backend cannot draw the triangle */
    int (*draw)(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                const gfx3d_vertex_t *v2, float pixel_center);
    /* NULL, or 0: the backend cannot draw the line; stipple NULL: none, else read at the call */
    int (*draw_line)(void *priv, const gfx3d_state_t *state, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                     int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple);
    void (*synchronize)(void *priv);
    int (*synchronize_range)(void *priv, uint32_t offset, uint32_t size);  /* NULL: synchronize everything */
    void (*synchronize_begin)(void *priv, uint32_t offset, uint32_t size); /* NULL: nothing to start */
    int (*synchronize_try)(void *priv, uint32_t offset, uint32_t size);    /* NULL: synchronize_range, which waits */
    void (*cpu_written)(void *priv, uint32_t offset, uint32_t size);       /* NULL: no copies to update */
    /* GFX3D_BLIT_HELD or GFX3D_BLIT_LANDED; NULL, or 0: the backend cannot fill, which the renderer does in
       memory, that fill alone */
    int (*fill)(void *priv, const gfx3d_fill_t *fill);
    /* GFX3D_BLIT_HELD or GFX3D_BLIT_LANDED; NULL, or 0: the backend cannot draw the blit, which the renderer draws
       in memory, that blit alone */
    int (*blit)(void *priv, const gfx3d_blit_t *op);
    /* as blit, for a line; the pattern as the line starts, NULL for the blit's */
    int (*blit_line)(void *priv, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                     const gfx3d_line_pattern_t *pattern);
    /* as blit, for a triangle */
    int (*blit_triangle)(void *priv, const gfx3d_blit_t *op, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                         const gfx3d_vertex_t *v2, float pixel_center);
    int (*deferred)(const void *priv);                                     /* NULL: draws immediately */
    /* the bytes of the memory drawn to that held draws read as they are drawn, as a software batch samples its
       textures, empty for none; NULL: held drawing read what it needs as it was held */
    void (*held_reads)(const void *priv, gfx3d_extent_t *reads);
    void (*transfers)(const void *priv, gfx3d_transfers_t *transfers);     /* NULL: costs nothing */
    void (*set_threads)(void *priv, int threads);                          /* NULL: one thread */
    void (*set_jit)(void *priv, gfx3d_jit_mode_t mode);                    /* NULL: never compiles */
    /* adds to counters what its counted draws in memory counted (gfx3d_state_t's count_pixels) since it last gave
       them, which it then counts from 0; NULL: it draws none, refusing them */
    void (*take_counters)(void *priv, gfx3d_counters_t *counters);
} gfx3d_backend_ops_t;

/* Adds each of the counters from to to's, and clears from. */
static inline void
gfx3d_counters_take(gfx3d_counters_t *to, gfx3d_counters_t *from)
{
    uint64_t       *t = (uint64_t *) to;
    const uint64_t *f = (const uint64_t *) from;

    for (size_t i = 0; i < sizeof(*to) / sizeof(uint64_t); i++)
        t[i] += f[i];
    memset(from, 0, sizeof(*from));
}

extern const gfx3d_backend_ops_t gfx3d_software_ops;
/* A host GPU backend's operations, or NULL when the build lacks them. */
#ifdef USE_GFX3D_GPU
extern const gfx3d_backend_ops_t gfx3d_opengl_ops;
extern const gfx3d_backend_ops_t gfx3d_vulkan_ops;
extern const gfx3d_backend_ops_t gfx3d_metal_ops;
#    define GFX3D_OPENGL_OPS (&gfx3d_opengl_ops)
#    define GFX3D_VULKAN_OPS (&gfx3d_vulkan_ops)
#    define GFX3D_METAL_OPS  (&gfx3d_metal_ops)
#else
#    define GFX3D_OPENGL_OPS NULL
#    define GFX3D_VULKAN_OPS NULL
#    define GFX3D_METAL_OPS  NULL
#endif

typedef struct gfx3d_span_memory_t gfx3d_span_memory_t;

/* A row shaded as gfx3d_shade_span shades it, in the memory of a span memory. */
typedef void (*gfx3d_span_fn)(const gfx3d_span_memory_t *mem, const gfx3d_state_t *st, int y, int x0, int x1,
                              const gfx3d_attr_t *start, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy);

/* What a compiled span draws in: the memory, and how far the row's colour and depth bytes lie from where an unpaged
   memory has them, page minus address, each run inside a page of each buffer; 0 unpaged. */
struct gfx3d_span_memory_t {
    gfx3d_memory_t mem; /* first: a compiled span hands it to the interpreter as it is */
    int64_t        color_delta;
    int64_t        depth_delta;
    gfx3d_span_fn  paged; /* in a paged memory, the compiled span run a page at a time */
};

/* The span compiled for a state (software/jit/gfx3d_jit.h), and whether to check it against the interpreter. */
typedef struct gfx3d_compiled_t {
    gfx3d_span_fn fn; /* NULL: the interpreter */
    int           verify;
} gfx3d_compiled_t;

/* Runs fn on the row and keeps its bytes away, then the interpreter, whose bytes stay; returns 0 when they differ. */
extern int gfx3d_jit_verify_row(gfx3d_span_fn fn, const gfx3d_span_memory_t *mem, const gfx3d_state_t *st, int y, int x0,
                                int x1, const gfx3d_attr_t *start, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy);

/* As gfx3d_draw_triangle, drawing only the rows y whose own row of the colour buffer, y >> its log2_interleave, %
   rows == row, each with the compiled span (NULL: the interpreter). A row's pixels do not depend on the rows drawn
   before it, so the rows' owners together draw what one caller does. A row tells its memory what it wrote; rows drawn on other threads draw in a copy whose written
   is NULL, the caller telling on the thread that draws. A state that counts its pixels (count_pixels) adds
   those of its rows to *counters, the drawing thread's own; NULL counts none. */
extern unsigned int gfx3d_draw_triangle_rows(const gfx3d_memory_t *mem, const gfx3d_state_t *st,
                                             const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                                             const gfx3d_vertex_t *v2, float pixel_center, unsigned int row,
                                             unsigned int rows, const gfx3d_compiled_t *compiled, gfx3d_counters_t *counters);

/* The pixels gfx3d_draw_triangle and gfx3d_draw_stippled_line return, without drawing them. */
extern unsigned int gfx3d_count_triangle(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                                         const gfx3d_vertex_t *v2, float pixel_center);
extern unsigned int gfx3d_count_line(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                                     int last_pixel, float pixel_center, const gfx3d_line_stipple_t *stipple);

/* As gfx3d_draw_stippled_line, drawing only the rows of row of rows and counting them to counters, as
   gfx3d_draw_triangle_rows. */
extern unsigned int gfx3d_draw_line_rows(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v0,
                                         const gfx3d_vertex_t *v1, int last_pixel, float pixel_center, unsigned int row,
                                         unsigned int rows, const gfx3d_compiled_t *compiled,
                                         const gfx3d_line_stipple_t *stipple, gfx3d_counters_t *counters);

/* gfx3d_draw_stippled_wide_line and gfx3d_draw_fixed_spans, counting to counters as gfx3d_draw_triangle_rows. */
extern unsigned int gfx3d_draw_wide_line_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st,
                                                 const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float width,
                                                 float pixel_center, const gfx3d_line_stipple_t *stipple,
                                                 gfx3d_counters_t *counters);
extern unsigned int gfx3d_draw_fixed_spans_counted(const gfx3d_memory_t *mem, const gfx3d_state_t *st,
                                                   const gfx3d_fixed_span_t *spans, unsigned int count,
                                                   gfx3d_dither_carry_t *carry, gfx3d_counters_t *counters);

/* A line as gfx3d_draw_stippled_line draws it: its attribute planes, the value at (x, y) planes[0] + planes[1] * x +
   planes[2] * y of the attributes perspective takes as s * w and t * w, and span(priv, y, x0, x1) for each run of
   pixels it draws inside the clip rows; 0 when it draws none. */
extern int gfx3d_line_runs(const gfx3d_state_t *st, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                           float pixel_center, const gfx3d_line_stipple_t *stipple, gfx3d_attr_t planes[3],
                           gfx3d_span_t span, void *priv);

/* The major pixels a line walks (gfx3d_stippled_line) and a wide line has (gfx3d_stippled_wide_line), clipped or
   not. */
extern uint32_t gfx3d_line_walked(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel,
                                  float pixel_center);
extern uint32_t gfx3d_wide_line_walked(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, float pixel_center);

/* The columns x0 to x1 and rows y0 to y1 of the pixels a line draws, unclipped; 0 when it draws none. */
extern int gfx3d_line_bounds(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel, float pixel_center,
                             int *x0, int *y0, int *x1, int *y1);

/* A run of pixels x0 <= x < x1 of a row. */
typedef struct gfx3d_clip_run_t {
    int x0;
    int x1;
} gfx3d_clip_run_t;

/* The runs of x0 <= x < x1 of row y that the first count clip rectangles let through, in order; returns their
   number. */
extern unsigned int gfx3d_clip_runs(const gfx3d_clip_rect_t *rects, unsigned int count, int y, int x0, int x1,
                                    gfx3d_clip_run_t runs[2 * GFX3D_MAX_CLIP_RECTS]);

/* The memory a renderer draws in. */
extern const gfx3d_memory_t *gfx3d_renderer_memory(const gfx3d_renderer_t *renderer);
/* The bytes of the memory drawn to that the renderer's held draws read as they are drawn, empty for none. */
extern void gfx3d_held_reads(const gfx3d_renderer_t *renderer, gfx3d_extent_t *reads);

/* The bytes of the memory drawn to, of size bytes, that a blit writes (dst) and reads of its source (src), within
   the clip bounds: its rectangles', or its line's when walk is not NULL; for a buffer that wraps, modulo the size,
   or all of it when they cross its end; none for one in memory of its own. */
extern void gfx3d_blit_footprint(const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk, uint32_t size,
                                 gfx3d_extent_t *dst, gfx3d_extent_t *src);

/* As gfx3d_blit_footprint, of a triangle of the blit. */
extern void gfx3d_blit_triangle_footprint(const gfx3d_blit_t *op, const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1,
                                          const gfx3d_vertex_t *v2, float pixel_center, uint32_t size,
                                          gfx3d_extent_t *dst, gfx3d_extent_t *src);

/* The texel a blit source's axis reads at distance i from its rectangle's edge, from texel origin; the texel a linear
   filter weighs in after it, and that texel's weight of 256. */
extern int      gfx3d_step_texel(const gfx3d_step_t *s, int origin, uint32_t i);
extern int      gfx3d_step_next(const gfx3d_step_t *s, int origin, uint32_t i);
extern uint32_t gfx3d_step_weight(const gfx3d_step_t *s, uint32_t i);
/* The quotient an axis places at distance i, before its origin and hold: acc / denominator rounded down, of a held
   axis's signed accumulator or of the accumulator modulo 2^32. */
extern int64_t gfx3d_step_place(const gfx3d_step_t *s, uint32_t i);

/* Texel t of a held axis, held to 0 to the axis's limit. */
static inline int
gfx3d_step_hold(const gfx3d_step_t *s, int64_t t)
{
    return (t < 0) ? 0 : ((t > s->limit) ? s->limit : (int) t);
}

/* Moves a line pattern on past pixels walked pixels. */
extern void gfx3d_line_pattern_advance(gfx3d_line_pattern_t *pattern, uint32_t pixels);

/* Moves the place of a line pattern or stipple, its position and the pixels that has had, on past pixels walked
   pixels, as gfx3d_line_pattern_t counts them. */
extern void gfx3d_line_place_advance(unsigned int *position, unsigned int *repeated, unsigned int length,
                                     unsigned int repeat, uint32_t pixels);

/* Bytes [begin, end) that pixels x0 to x1 of rows y0 to y1 of a buffer, inclusive, span: from the first to the last,
   whole bands of tiles of a tiled buffer, all of one in a Morton order, and in a block swizzle the whole groups of
   2^low_bits bytes from the first pixel's block to the last's; whole 32-bit words where its bytes swap (byte_xor). */
extern void gfx3d_buffer_span(const gfx3d_buffer_t *b, unsigned int bytes, int x0, int y0, int x1, int y1, uint64_t *begin,
                              uint64_t *end);

/* The bytes of a memory of size bytes that a fill writes; none when its rectangle is empty or not of whole rows. */
extern gfx3d_extent_t gfx3d_fill_footprint(const gfx3d_fill_t *fill, uint32_t size);

/* Whether a state bumps: its bump on, onto a stage that samples, from a slot there is, no cube map among the map, the
   stage and the stage whose slot the map reads. */
static inline int
gfx3d_bumps(const gfx3d_state_t *st)
{
    return st->bump.enable && (st->bump.target < st->textures) && (st->bump.target < GFX3D_MAX_TEXTURES)
        && (st->bump.coord < GFX3D_MAX_TEXTURES) && !st->bump.map.cube && !st->texture[st->bump.target].cube
        && !((st->bump.coord < st->textures) && st->texture[st->bump.coord].cube);
}

/* Whether a draw reads slot i's coordinates: a stage's that samples, or its bump map's. */
static inline int
gfx3d_reads_coords(const gfx3d_state_t *st, unsigned int i)
{
    return (i < st->textures) || (gfx3d_bumps(st) && (st->bump.coord == i));
}

/* gfx3d_attr_t's attributes as floats, in the fields' order: those every draw reads, the stages' coordinates, w; its
   pad after them aside. */
#define GFX3D_ATTR_FLOATS  ((offsetof(gfx3d_attr_t, w) / sizeof(float)) + 1)
#define GFX3D_COORD_FLOATS (sizeof(gfx3d_coord_t) / sizeof(float))
_Static_assert((sizeof(gfx3d_attr_t) % (4 * sizeof(float))) == 0, "gfx3d_attr_t is whole vectors of four floats");
_Static_assert(sizeof(gfx3d_attr_t) < ((GFX3D_ATTR_FLOATS + 4) * sizeof(float)), "only the pad follows w");
_Static_assert(offsetof(gfx3d_attr_t, tex) == (9 * sizeof(float)), "the coordinates follow the nine shared floats");

/* Whether a draw reads the attributes' w: for its depth or its fog. */
static inline int
gfx3d_reads_w(const gfx3d_state_t *st)
{
    return ((st->depth_source != GFX3D_DEPTH_Z) && (st->depth_source != GFX3D_DEPTH_Z_FLOAT))
        || (st->fog_from_table == GFX3D_FOG_TABLE_W) || (st->fog_from_table == GFX3D_FOG_TABLE_W_UNIT);
}

/* The coordinate slots a draw reads, bit i for slot i (gfx3d_reads_coords). */
static inline unsigned int
gfx3d_slots_read(const gfx3d_state_t *st)
{
    unsigned int slots = 0;

    for (unsigned int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if (gfx3d_reads_coords(st, i))
            slots |= 1u << i;
    return slots;
}

/* The floats of gfx3d_attr_t from the first that a draw reads, a multiple of four or all of them: its triangles set up
   and step those alone, so a draw of fewer stages, or none, pays for none of the others. */
static inline unsigned int
gfx3d_attr_floats(const gfx3d_state_t *st)
{
    const unsigned int slots = gfx3d_slots_read(st);
    unsigned int       n     = offsetof(gfx3d_attr_t, tex) / sizeof(float);

    if (gfx3d_reads_w(st))
        return GFX3D_ATTR_FLOATS;
    for (unsigned int i = 0; i < GFX3D_MAX_TEXTURES; i++)
        if ((slots >> i) & 1)
            n = (offsetof(gfx3d_attr_t, tex) / sizeof(float)) + ((i + 1) * GFX3D_COORD_FLOATS);
    n = (n + 3) & ~3u;
    return (n < GFX3D_ATTR_FLOATS) ? n : GFX3D_ATTR_FLOATS;
}

/* The texture stages a draw reads, from stage 0: those that sample. No draw reads state->texture past them. */
static inline unsigned int
gfx3d_stages_read(const gfx3d_state_t *st)
{
    return (st->textures < GFX3D_MAX_TEXTURES) ? st->textures : GFX3D_MAX_TEXTURES;
}

/* Whether slot i's coordinates are a cube map's direction (gfx3d_texture_t's cube): never divided by w, nor taken times
   it. */
static inline int
gfx3d_slot_cube(const gfx3d_state_t *st, unsigned int i)
{
    return (i < gfx3d_stages_read(st)) && st->texture[i].cube;
}

/* The bytes of a state that decide its draws run from its start through the texture stages it reads
   (gfx3d_state_head of them), and from GFX3D_STATE_TAIL, past state->texture, to its end: those between are the
   unread stages'. */
#define GFX3D_STATE_TAIL (offsetof(gfx3d_state_t, texture) + sizeof(((gfx3d_state_t *) 0)->texture))

static inline size_t
gfx3d_state_head(const gfx3d_state_t *st)
{
    return offsetof(gfx3d_state_t, texture) + (gfx3d_stages_read(st) * sizeof(gfx3d_texture_t));
}

/* Whether two states draw alike, equal in the bytes that decide their draws: a state compiled or kept for a, as the
   span compiler's cache and the batch keep one, draws b. */
static inline int
gfx3d_states_alike(const gfx3d_state_t *a, const gfx3d_state_t *b)
{
    const uint8_t *x = (const uint8_t *) a;
    const uint8_t *y = (const uint8_t *) b;

    return !memcmp(x, y, gfx3d_state_head(b)) && !memcmp(x + GFX3D_STATE_TAIL, y + GFX3D_STATE_TAIL, sizeof(*b) - GFX3D_STATE_TAIL);
}

#define GFX3D_SAMPLED_TEXTURES (GFX3D_MAX_TEXTURES + 1)

/* The textures a draw samples into out: its stages', then its bump map. Returns how many. */
static inline unsigned int
gfx3d_sampled_textures(const gfx3d_state_t *st, const gfx3d_texture_t *out[GFX3D_SAMPLED_TEXTURES])
{
    unsigned int n = 0;

    for (unsigned int i = 0; i < gfx3d_stages_read(st); i++)
        out[n++] = &st->texture[i];
    if (gfx3d_bumps(st))
        out[n++] = &st->bump.map;
    return n;
}

#define GFX3D_DRAW_READS (GFX3D_SAMPLED_TEXTURES * GFX3D_MAX_LEVELS)

/* The bytes of the memory drawn to, of size bytes, that a draw of the state over columns x0 to x1 and rows y0 to y1,
   inclusive and inside its clip, writes, its colour and depth buffers, and reads besides, the levels of the textures
   it samples (gfx3d_sampled_textures); none of those in memory of their own. Returns the writes, up to 2, and puts
   the reads, up to GFX3D_DRAW_READS, in *nreads. */
extern unsigned int gfx3d_draw_footprint(const gfx3d_state_t *st, uint32_t size, int x0, int y0, int x1, int y1,
                                         gfx3d_extent_t writes[2], gfx3d_extent_t reads[GFX3D_DRAW_READS],
                                         unsigned int *nreads);

/* How gfx3d_blit_memory and gfx3d_blit_line_memory draw. */
typedef enum gfx3d_blit_mode_t {
    GFX3D_BLIT_GENERIC, /* every pixel by the generic path, as gfx3d.h says */
    GFX3D_BLIT_FAST,    /* by a fast path where the blit's descriptor shows it stores the same bytes */
    GFX3D_BLIT_VERIFY   /* both, compared, the generic path's bytes kept */
} gfx3d_blit_mode_t;

/* The mode: what the GFX3D_BLIT environment variable (0, 1 or verify) says, read at the first call, or FAST
   without it, or else what was set last. */
extern gfx3d_blit_mode_t gfx3d_blit_mode(void);
extern void              gfx3d_blit_set_mode(gfx3d_blit_mode_t mode);

/* The fast path a blit, or its line when walk is not NULL, takes into mem: "fill", "copy", "key copy", "mono",
   "stretch", "line", "blend", "rop" or "stepped"; NULL for the generic path. */
extern const char *gfx3d_blit_path(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                                   const gfx3d_line_pattern_t *pattern);

/* A way to draw a blit, or its line when walk is not NULL, into mem. */
typedef void (*gfx3d_blit_draw_t)(const gfx3d_memory_t *mem, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk,
                                  const gfx3d_line_pattern_t *pattern);

/* Draws a blit, or its line, with fast, then again from the same memory by the generic path, whose bytes stay;
   returns 0, and logs a line, when they differ. */
extern int gfx3d_blit_verify(gfx3d_blit_draw_t fast, const gfx3d_memory_t *mem, const gfx3d_blit_t *op,
                             const gfx3d_line_walk_t *walk, const gfx3d_line_pattern_t *pattern);

/* gfx3d_blit_stretch.c: a row of a same-format stretch along x in 16.16. Column i reads texel sx0 + (acc >> 16)
   of s0, acc = xph + (xskip + i) * xinc not wrapping along the row; a linear column weighs in the next texel by
   (acc & FFFFh) >> 8 below sxlim, the texel itself from there, on s0 and on s1, then s1 by wy, each weighing as
   gfx3d_lerp_argb; a nearest one is its texel. */
typedef struct gfx3d_stretch_row_t {
    uint8_t       *d; /* the row's first pixel */
    const uint8_t *s0;
    const uint8_t *s1;
    size_t         span; /* bytes of s0 and of s1 the row reads */
    int            four; /* pixels of four bytes, filtered byte by byte; else RGB 565, filtered by channel */
    int            linear;
    int            w;
    uint32_t       xskip;
    int            sx0;
    uint32_t       xph;
    uint32_t       xinc;
    uint32_t       wy;
    int            sxlim;
} gfx3d_stretch_row_t;

/* Draws a row, its leading columns on the host's vector loops unless vector is 0. */
extern void gfx3d_blit_stretch_row(const gfx3d_stretch_row_t *row, int vector);
/* The vector loops built: 0 none, 1 Advanced SIMD, 2 SSE2. */
extern int gfx3d_blit_stretch_vector(void);

/* A row of a nearest stretch by a step that is not 16.16: n pixels of bytes each, 1 to 4, from texels at s on, the
   first pixel's s itself, of which gone of denominator parts have gone by. After a pixel the texel moves on by whole
   texels and part more parts, a part past the denominator a texel. */
extern void gfx3d_blit_stepped_row(uint8_t *d, const uint8_t *s, unsigned int bytes, int n, uint64_t gone, size_t whole,
                                   uint32_t part, uint32_t denominator);

/* gfx3d_blit_rop.c: runs of a blit whose every outcome works bit by bit on a pixel's P, S and D. */

/* What an outcome leaves of a pixel, or nothing: bit j of it is bit j of table[p << 2 | s << 1 | d], for the pixel's
   bits j of P, S and D; result the same of its result before the result bits and the write mask, which is what the
   result key compares. */
typedef struct gfx3d_rop_store_t {
    int      stores;
    uint32_t table[8];
    uint32_t result[8];
} gfx3d_rop_store_t;

/* A key as the runs compare it: whether (v ^ key) & mask is 0, or with differs is not, which a key that is off
   never is under a mask of no bits; with fields a range, by the bits that hold each channel and the channel's
   bounds in them; with whole a range of a format whose channels do not compare in place, by
   gfx3d_color_key_matches. */
typedef struct gfx3d_rop_key_t {
    int                      on;
    uint32_t                 mask;
    uint32_t                 key;
    int                      differs;
    unsigned int             fields;
    uint32_t                 field[4];
    uint32_t                 low[4];
    uint32_t                 high[4];
    const gfx3d_color_key_t *whole;
} gfx3d_rop_key_t;

typedef struct gfx3d_rop_t {
    unsigned int      bytes;      /* of a pixel, 1 to 4 */
    gfx3d_rop_store_t outcome[4]; /* [source key matched * 2 + destination key matched] */
    gfx3d_rop_key_t   source_key; /* compares S */
    gfx3d_rop_key_t   dest_key;
    gfx3d_rop_key_t   result_key;
    int               keyed; /* a key is on: each pixel takes its outcome */
} gfx3d_rop_t;

/* n pixels that follow one another in memory, drawn in walk order, back from the last with reverse. */
typedef struct gfx3d_rop_run_t {
    uint8_t       *d; /* the first */
    const uint8_t *s; /* their texels; NULL: every S is s_value */
    uint32_t       s_value;
    /* P: p_value, or with p not NULL the pattern's row, p_period bytes of it and then its first 8 again, the run's
       first pixel at byte p_at of it */
    const uint8_t *p;
    uint32_t       p_value;
    size_t         p_at;
    size_t         p_period;
    int            n;
    int            reverse;
} gfx3d_rop_run_t;

/* An outcome's store, of a pixel of ones' bits: its raster operation or its key's xor, of a K that is S, then the
   blit's result bits and write mask. 0 for an outcome that does not work bit by bit. */
extern int gfx3d_blit_rop_store(const gfx3d_blit_t *op, const gfx3d_blit_outcome_t *outcome, uint32_t ones,
                                gfx3d_rop_store_t *store);
/* A key for the runs. */
extern void gfx3d_blit_rop_key(const gfx3d_color_key_t *key, gfx3d_rop_key_t *out);
/* Draws a run: what drawing its pixels one at a time in walk order leaves. */
extern void gfx3d_blit_rop_run(const gfx3d_rop_t *rop, const gfx3d_rop_run_t *run);

/* gfx3d_batch.c: draws deferred into a batch that worker threads draw in the order they came, each its own rows.
   A draw that needs the pixels of earlier draws (it samples bytes they wrote, writes bytes they sampled, or targets
   other buffers) waits for the batch first, as does work drawn at once that gfx3d_batch_conflicts names. */
typedef struct gfx3d_batch_t gfx3d_batch_t;

/* NULL when threads < 2 or the host cannot start them. */
extern gfx3d_batch_t *gfx3d_batch_create(const gfx3d_memory_t *mem, int threads);
extern void           gfx3d_batch_close(gfx3d_batch_t *batch);
/* fn: the span compiled for st, or NULL for the interpreter */
extern void           gfx3d_batch_draw(gfx3d_batch_t *batch, const gfx3d_state_t *st, gfx3d_span_fn fn,
                                       const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2,
                                       float pixel_center);
extern void           gfx3d_batch_draw_line(gfx3d_batch_t *batch, const gfx3d_state_t *st, gfx3d_span_fn fn,
                                            const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, int last_pixel, float pixel_center,
                                            const gfx3d_line_stipple_t *stipple);
/* Draws the batch into video memory and empties it. */
extern void         gfx3d_batch_flush(gfx3d_batch_t *batch);
/* Adds to counters what the batch's counted draws (gfx3d_state_t's count_pixels) counted since it last gave them, of
   those in video memory: each worker counts its rows and the flush adds them up; then 0. */
extern void         gfx3d_batch_take_counters(gfx3d_batch_t *batch, gfx3d_counters_t *counters);
extern unsigned int gfx3d_batch_pending(const gfx3d_batch_t *batch); /* draws waiting */
extern unsigned int gfx3d_batch_states(const gfx3d_batch_t *batch);  /* states kept for them */
/* The bytes of video memory the batch's draws sample, empty for none. */
extern void gfx3d_batch_sampled(const gfx3d_batch_t *batch, gfx3d_extent_t *sampled);
/* Whether work drawn at once that writes bytes written and reads bytes read of video memory needs the batch drawn
   first: it reads bytes the batch's draws write, or writes bytes they read or write. written_memory and read_memory:
   the memories of their own of the buffers it writes and reads, NULL for none. */
extern int gfx3d_batch_conflicts(const gfx3d_batch_t *batch, const gfx3d_extent_t *written,
                                 const gfx3d_memory_t *written_memory, const gfx3d_extent_t *read,
                                 const gfx3d_memory_t *read_memory);

/* Ordered dither thresholds, 0-15, indexed [y & 3][x & 3]; those of GFX3D_DITHER_2X2, [y & 1][x & 1]. Those of
   GFX3D_DITHER_4X8 are the 4x4's rows from the last to the first, from the third column on every other 4 rows. */
extern const uint8_t gfx3d_bayer4[4][4];
extern const uint8_t gfx3d_bayer2[2][2];

/* W as the 3dfx Voodoo's 16-bit float of its 32.32 fixed point: the leading zeros of the 16 bits below the point in
   the top 4 bits, then the 12 bits after the leading one complemented, plus one, held at 0xffff; 0 for a W of 1 or
   more, below 0 or not a number, 0xf001 under 2^-16. */
static inline uint32_t
gfx3d_w_float16(float w)
{
    uint32_t     f;
    unsigned int zeros = 0;
    uint32_t     v;

    if (!(w >= 0.0f) || (w >= 1.0f))
        return 0;
    f = (uint32_t) ((double) w * 4294967296.0);
    if (!(f >> 16))
        return 0xf001;
    while (!(f & (0x80000000u >> zeros)))
        zeros++;
    v = (zeros << 12) + ((~f >> (19 - zeros)) & 0xfff) + 1;
    return (v > 0xffff) ? 0xffff : v;
}

/* A value of 0 or more as a float depth of the layout stores it (gfx3d_depth_float_t, after IEEE 754's binary
   formats): its exponent plus the bias above its mantissa's bits after the leading one, truncated, and below
   2^(1 - bias) an exponent field of 0 over the value times 2^(mantissa_bits + bias - 1), truncated; held to the
   field's largest, which infinity stores. 0 for not a number. */
static inline uint32_t
gfx3d_float_depth(double v, const gfx3d_depth_float_t *f)
{
    const uint32_t largest = (uint32_t) ((UINT64_C(1) << (f->exponent_bits + f->mantissa_bits)) - 1);
    int            x;
    double         m;
    int64_t        e;

    if (!(v > 0.0))
        return 0;
    if (isinf(v))
        return largest;
    m = frexp(v, &x); /* v = m 2^x, m from 0.5 up */
    e = (int64_t) x - 1 + f->bias;
    if (e >= (int64_t) (UINT64_C(1) << f->exponent_bits))
        return largest;
    if (e >= 1)
        return ((uint32_t) e << f->mantissa_bits) | (uint32_t) ldexp(m * 2.0 - 1.0, (int) f->mantissa_bits);
    return (uint32_t) ldexp(v, (int) f->mantissa_bits + f->bias - 1);
}

/* The float layout a depth is stored in (gfx3d_depth_float_t): the state's depth_float where its exponent_bits is
   given, else by depth_bits the IEEE single's {8, 23, 127} with its sign, its top 24 bits {8, 15, 127} with its sign,
   or {4, 12, 7}. */
static inline const gfx3d_depth_float_t *
gfx3d_depth_float_of(const gfx3d_state_t *st)
{
    static const gfx3d_depth_float_t single = { 8, 23, 127, 1 };
    static const gfx3d_depth_float_t top    = { 8, 15, 127, 1 };
    static const gfx3d_depth_float_t small  = { 4, 12, 7, 0 };

    if (st->depth_float.exponent_bits)
        return &st->depth_float;
    return (st->depth_bits > 24) ? &single : ((st->depth_bits > 16) ? &top : &small);
}

/* W = 1 / w in a float depth's layout, a w of 0 or less, or not a number, a W at infinity. */
static inline uint32_t
gfx3d_w_float_in(float w, const gfx3d_depth_float_t *f)
{
    return gfx3d_float_depth((w > 0.0f) ? (double) (1.0f / w) : INFINITY, f);
}

/* W = 1 / w as a float W buffer stores it in bits 16, 24 or 32: the IEEE single's bits in 32 and its top 24 in 24;
   in 16 its exponent biased by 7 over the top 12 bits of its mantissa, from 2^-6 up to 2^9, 0xffff from 2^9 and W
   times 2^18 below 2^-6 (an exponent field of 0). A w of 0 or less, or not a number, is a W at infinity. The layouts
   of a depth_float of 0, but for infinity in 32 and 24 bits, the IEEE single's. */
static inline uint32_t
gfx3d_w_float(float w, unsigned int bits)
{
    static const gfx3d_depth_float_t small = { 4, 12, 7, 0 };
    union {
        float    f;
        uint32_t u;
    } W;

    if (w > 0.0f)
        W.f = 1.0f / w;
    else
        W.u = 0x7f800000; /* infinity */
    if (bits > 24)
        return W.u;
    if (bits > 16)
        return W.u >> 8;
    return gfx3d_float_depth(W.f, &small);
}

/* W = 1 / w held to 0 to 1, the W GFX3D_DEPTH_W_FIXED stores, apart from how it stores it (gfx3d_w_fixed). It takes no
   scale: the w a driver sends already puts the far plane's W at 1. A w of 0 or less, or not a number, is a W at
   infinity, as gfx3d_w_float has it, held to 1. */
static inline float
gfx3d_w_unit(float w)
{
    const float W = 1.0f / w;

    return ((w > 0.0f) && (W < 1.0f)) ? W : 1.0f;
}

/* A W of 0 to 1 as GFX3D_DEPTH_W_FIXED stores it: over the depth's range, rounded down, as z is. */
static inline uint32_t
gfx3d_w_fixed(float W, uint32_t zmax)
{
    return (uint32_t) ((double) W * zmax);
}

/* The threshold of a dither matrix at pixel (x, y). */
static inline uint32_t
gfx3d_matrix_threshold(gfx3d_dither_matrix_t matrix, int x, int y)
{
    switch (matrix) {
        case GFX3D_DITHER_2X2:
            return gfx3d_bayer2[y & 1][x & 1];
        case GFX3D_DITHER_4X8:
            return gfx3d_bayer4[~y & 3][(x + ((y & 4) >> 1)) & 3];
        default:
            return gfx3d_bayer4[y & 3][x & 3];
    }
}

/* The threshold of the state's dither matrix at pixel (x, y). */
static inline uint32_t
gfx3d_dither_threshold(const gfx3d_state_t *st, int x, int y)
{
    return gfx3d_matrix_threshold(st->dither_matrix, x, y);
}

/* Little-endian load and store of 1-4 bytes. */
static inline uint32_t
gfx3d_load_le(const uint8_t *p, unsigned int bytes)
{
    switch (bytes) {
        case 1:
            return p[0];
        case 2:
            return (uint32_t) p[0] | ((uint32_t) p[1] << 8);
        case 3:
            return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16);
        default:
            return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }
}

static inline void
gfx3d_store_le(uint8_t *p, unsigned int bytes, uint32_t v)
{
    for (unsigned int i = 0; i < bytes; i++)
        p[i] = (uint8_t) (v >> (8 * i));
}

/* Where byte addr of a memory lies from its base. */
static inline uint32_t
gfx3d_memory_at(const gfx3d_memory_t *mem, uint32_t addr)
{
    if (!mem->pages)
        return addr;
    /* the entry's low bits, 0 but in a page that swaps its blocks, flip those of the offset in the page */
    return mem->pages[addr >> mem->page_shift] ^ (addr & ((1u << mem->page_shift) - 1));
}

/* The bytes about byte addr of a paged memory that lie together, as a mask of the offsets in them: the blocks of its
   page as large as the lowest bit its entry swaps, or the page; the page outside the memory. */
static inline uint32_t
gfx3d_memory_block(const gfx3d_memory_t *mem, uint32_t addr)
{
    const uint32_t mask = (1u << mem->page_shift) - 1;
    const uint32_t swap = (addr < mem->size) ? (mem->pages[addr >> mem->page_shift] & mask) : 0;

    return swap ? ((swap & (~swap + 1)) - 1) : mask;
}

/* Whether a key matches the value v as stored. */
static inline int
gfx3d_color_key_matches(const gfx3d_color_key_t *key, uint32_t v)
{
    uint32_t c;
    uint32_t low;
    uint32_t high;

    switch (key->mode) {
        case GFX3D_KEY_EQUAL:
            return !((v ^ key->key) & key->mask);
        case GFX3D_KEY_NOT_EQUAL:
            return !!((v ^ key->key) & key->mask);
        case GFX3D_KEY_RANGE:
            /* unpacking keeps each channel's order, so these compare as the stored channels do */
            c    = gfx3d_unpack_color(key->format, v, NULL);
            low  = gfx3d_unpack_color(key->format, key->low, NULL);
            high = gfx3d_unpack_color(key->format, key->high, NULL);
            for (unsigned int shift = 0; shift < 32; shift += 8)
                if ((((c >> shift) & 0xff) < ((low >> shift) & 0xff)) || (((c >> shift) & 0xff) > ((high >> shift) & 0xff)))
                    return 0;
            return 1;
        default:
            return 0;
    }
}

static inline uint8_t *
gfx3d_memory_ptr(const gfx3d_memory_t *mem, uint32_t addr)
{
    return mem->base + gfx3d_memory_at(mem, addr);
}

/* Bytes from addr on, at most size, that lie together: to the end of its block (gfx3d_memory_block). */
static inline uint32_t
gfx3d_memory_run(const gfx3d_memory_t *mem, uint32_t addr, uint32_t size)
{
    uint32_t block;
    uint32_t left;

    if (!mem->pages)
        return size;
    block = gfx3d_memory_block(mem, addr);
    left  = block - (addr & block) + 1;
    return (left < size) ? left : size;
}

/* gfx3d_read_mem and gfx3d_write_mem of a paged memory, inside it. */
extern uint32_t gfx3d_read_paged(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes);
extern void     gfx3d_write_paged(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t value,
                                  uint32_t mask);

/* gfx3d_read_mem and gfx3d_write_mem of a memory that is not paged, for a caller that knew it once for many. */
static inline uint32_t
gfx3d_read_flat(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes)
{
    if ((addr >= mem->size) || ((mem->size - addr) < bytes))
        return 0;
    return gfx3d_load_le(mem->base + addr, bytes);
}

static inline void
gfx3d_write_flat(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask)
{
    uint8_t *p;

    if ((addr >= mem->size) || ((mem->size - addr) < bytes))
        return;
    p = mem->base + addr;
    gfx3d_store_le(p, bytes, (gfx3d_load_le(p, bytes) & ~mask) | (value & mask));
}

/* Little-endian read of 1-4 bytes at addr; 0 outside the memory. */
static inline uint32_t
gfx3d_read_mem(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes)
{
    if (!mem->pages)
        return gfx3d_read_flat(mem, addr, bytes);
    if ((addr >= mem->size) || ((mem->size - addr) < bytes))
        return 0;
    return gfx3d_read_paged(mem, addr, bytes);
}

/* Little-endian write of the mask bits of value; dropped outside the memory. */
static inline void
gfx3d_write_mem(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask)
{
    if (!mem->pages)
        gfx3d_write_flat(mem, addr, bytes, value, mask);
    else if ((addr < mem->size) && ((mem->size - addr) >= bytes))
        gfx3d_write_paged(mem, addr, bytes, value, mask);
}

/* gfx3d_read_mem and gfx3d_write_mem of bytes that lie at their addresses xor byte_xor (gfx3d_buffer_t's), each
   byte then where the memory's pages put it. */
static inline uint32_t
gfx3d_read_swapped(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t byte_xor)
{
    uint32_t v = 0;

    if (!byte_xor)
        return gfx3d_read_mem(mem, addr, bytes);
    for (unsigned int i = 0; i < bytes; i++)
        v |= gfx3d_read_mem(mem, (addr + i) ^ byte_xor, 1) << (8 * i);
    return v;
}

static inline void
gfx3d_write_swapped(const gfx3d_memory_t *mem, uint32_t addr, unsigned int bytes, uint32_t value, uint32_t mask,
                    uint32_t byte_xor)
{
    if (!byte_xor) {
        gfx3d_write_mem(mem, addr, bytes, value, mask);
        return;
    }
    for (unsigned int i = 0; i < bytes; i++)
        if ((mask >> (8 * i)) & 0xff)
            gfx3d_write_mem(mem, (addr + i) ^ byte_xor, 1, value >> (8 * i), mask >> (8 * i));
}

/* Tells the memory's written of bytes [addr, addr + size) inside it, page by page. */
extern void gfx3d_memory_written(const gfx3d_memory_t *mem, uint32_t addr, uint32_t size);

/* Tells a buffer's memory of pixels x0 <= x < x1 of row y written, bytes wide; nothing when it tells no one. */
extern void gfx3d_row_written(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, int y, int x0, int x1,
                              unsigned int bytes);

/* Bytes a buffer in a Morton order spans, from its offset. */
static inline uint64_t
gfx3d_morton_bytes(const gfx3d_buffer_t *b, unsigned int bytes)
{
    return ((uint64_t) gfx3d_morton_index(b->layout, ~0u, ~0u, b->log2_width, b->log2_height) + 1) * bytes;
}

/* The bytes of a state's depth word. */
static inline unsigned int
gfx3d_depth_bytes(const gfx3d_state_t *st)
{
    return (st->depth_bits == 16) ? 2 : 4;
}

/* Every interpolated attribute, and the colours among them, for operations that treat them alike: those every draw
   reads, a stage's coordinates, and w, in gfx3d_attr_t's order. */
#define GFX3D_SHARED_FIELDS(X)   X(z) X(r) X(g) X(b) X(a) X(sr) X(sg) X(sb) X(fog)
#define GFX3D_COORD_FIELDS(X, i) X(tex[i].s) X(tex[i].t) X(tex[i].w)
_Static_assert(GFX3D_MAX_TEXTURES == 3, "GFX3D_ATTR_FIELDS lists three stages' coordinates");
#define GFX3D_ATTR_FIELDS(X) \
    GFX3D_SHARED_FIELDS(X)   \
    GFX3D_COORD_FIELDS(X, 0) \
    GFX3D_COORD_FIELDS(X, 1) \
    GFX3D_COORD_FIELDS(X, 2) \
    X(w)
#define GFX3D_COLOR_FIELDS(X) X(r) X(g) X(b) X(a) X(sr) X(sg) X(sb)

/* Twice a triangle's signed area; one of 0, or not finite, draws nothing. */
static inline double
gfx3d_triangle_area(const gfx3d_vertex_t *v0, const gfx3d_vertex_t *v1, const gfx3d_vertex_t *v2)
{
    return ((double) v1->x - v0->x) * ((double) v2->y - v0->y) - ((double) v2->x - v0->x) * ((double) v1->y - v0->y);
}

/* Whether two buffers keep the same pixels in the same bytes, whatever fields their layouts leave unused. */
static inline int
gfx3d_same_buffer(const gfx3d_buffer_t *a, const gfx3d_buffer_t *b)
{
    return (a->offset == b->offset) && (a->pitch == b->pitch) && (a->layout == b->layout) && (a->memory == b->memory)
        && (a->log2_interleave == b->log2_interleave) && (a->phase == b->phase) && (a->byte_xor == b->byte_xor)
        && ((a->layout != GFX3D_LAYOUT_TILES) || ((a->log2_tile_width == b->log2_tile_width) && (a->log2_tile_height == b->log2_tile_height)))
        && (!gfx3d_layout_morton(a->layout) || ((a->log2_width == b->log2_width) && (a->log2_height == b->log2_height)))
        && ((a->layout != GFX3D_LAYOUT_SWIZZLE) || (a->swizzle == b->swizzle)
            || (a->swizzle && b->swizzle && !memcmp(a->swizzle, b->swizzle, sizeof(*a->swizzle))));
}

/* The memory a buffer lies in: its own, or the memory drawn to. */
static inline const gfx3d_memory_t *
gfx3d_buffer_memory(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b)
{
    return b->memory ? b->memory : mem;
}

/* The memory a texture's level lies in: its own, or mem, the texture's. */
static inline const gfx3d_memory_t *
gfx3d_level_memory(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level)
{
    return ((level < GFX3D_MAX_LEVELS) && tex->level_memory[level]) ? tex->level_memory[level] : mem;
}

/* Whether a texture has a level in a memory of its own. */
static inline int
gfx3d_texture_split(const gfx3d_texture_t *tex)
{
    for (unsigned int l = 0; l < GFX3D_MAX_LEVELS; l++)
        if (tex->level_memory[l])
            return 1;
    return 0;
}

/* Whether any key of a texture compares its texels. */
static inline int
gfx3d_texture_keyed(const gfx3d_texture_t *tex)
{
    for (int k = 0; k < GFX3D_TEXEL_KEYS; k++)
        if (tex->key[k].func != GFX3D_CMP_NEVER)
            return 1;
    return 0;
}

/* Whether a texture samples anisotropically (max_aniso): above 1 under GFX3D_LOD_FOOTPRINT or _FOOTPRINT_LINEAR, its
   level of detail not fixed, unkeyed, not a cube map. */
static inline int
gfx3d_texture_anisotropic(const gfx3d_texture_t *tex)
{
    return (tex->max_aniso > 1) && ((tex->lod_rule == GFX3D_LOD_FOOTPRINT) || (tex->lod_rule == GFX3D_LOD_FOOTPRINT_LINEAR))
        && !tex->fixed_lod && !gfx3d_texture_keyed(tex) && !tex->cube;
}

/* Whether a texture's keys compare its texels' palette index: CI4 and CI8 texels', but under key_color. */
static inline int
gfx3d_texture_keys_index(const gfx3d_texture_t *tex)
{
    return ((tex->format == GFX3D_FMT_CI4) || (tex->format == GFX3D_FMT_CI8)) && !tex->key_color;
}

/* Texel coordinates are held within +-2^30, beyond every level's size. */
#define GFX3D_TEXEL_LIMIT (1 << 30)

/* log2 of a texture's size on an axis at a level: the base size halved per level, down to one texel. */
static inline unsigned int
gfx3d_level_log2(unsigned int log2_size, unsigned int level)
{
    return (log2_size > level) ? (log2_size - level) : 0;
}

/* Texels across a texture's level on an axis. */
static inline unsigned int
gfx3d_level_size(unsigned int log2_size, unsigned int level)
{
    return 1u << gfx3d_level_log2(log2_size, level);
}

/* The last level a texture samples: the first alone of a cube map whose faces have sizes of their own (face_sizes). */
static inline unsigned int
gfx3d_last_level(const gfx3d_texture_t *tex)
{
    return (tex->levels && !(tex->cube && tex->face_sizes)) ? (tex->levels - 1) : 0;
}

/* The level that holds texels for a level of detail that selects level: it, or the next one when its parity holds
   none. */
static inline unsigned int
gfx3d_held_level(const gfx3d_texture_t *tex, unsigned int level)
{
    if (((tex->level_parity == GFX3D_PARITY_ODD) && !(level & 1)) || ((tex->level_parity == GFX3D_PARITY_EVEN) && (level & 1)))
        level++;
    return (level > gfx3d_last_level(tex)) ? gfx3d_last_level(tex) : level;
}

/* The bits of an ARGB8888 a format's channels widen to that hold the channels' own bits: masking a widened colour
   with it widens each channel with zero low bits instead of its high bits. */
extern uint32_t gfx3d_zero_extend_mask(gfx3d_format_t format);

/* The bits of a texel as a format stores it that hold the top bits of its channels a texture's signed_channels names
   (GFX3D_SIGNED_RGB, _ALPHA): what a texel of them is flipped by as it is read; 0 for a format whose texels do not
   store channels of their own, a YUV or a bump format. */
extern uint32_t gfx3d_signed_bits(gfx3d_format_t format, unsigned int channels);

/* The bytes of one 4x4 block of a compressed format; 0 for a format of whole texels. */
extern unsigned int gfx3d_block_bytes(gfx3d_format_t format);

/* Whether a level is stored in tiles; a compressed one never is. */
static inline int
gfx3d_level_tiled(const gfx3d_texture_t *tex, unsigned int level)
{
    return ((tex->tiled_levels >> level) & 1) && !gfx3d_block_bytes(tex->format);
}

/* Texels a level's rows lie apart. */
static inline uint32_t
gfx3d_level_pitch(const gfx3d_texture_t *tex, unsigned int level)
{
    return tex->level_pitch[level] ? tex->level_pitch[level] : gfx3d_level_size(tex->log2_width, level);
}

/* The bytes a level spans in its memory, from its first texel's to past its last's; a level stored in tiles spans
   whole bands of rows, a cube map's level its six faces' from the first's to past the last's, each of its own size
   under face_sizes, a texture whose bytes swap (byte_xor) whole 32-bit words. */
extern void gfx3d_level_bytes(const gfx3d_texture_t *tex, unsigned int level, uint64_t *begin, uint64_t *end);

/* Face f of a cube map as the map of its own it is sampled as: its levels at their offsets moved by face_offset[f],
   and under face_sizes of the face's size, its rows that width apart or its texels in face_order[f]'s places, of one
   level, held to no clamp size. */
extern void gfx3d_cube_face(const gfx3d_texture_t *tex, unsigned int f, gfx3d_texture_t *face);

/* Whether a wrap keeps to clamp_width and clamp_height: GFX3D_WRAP_CLAMP and the four after
   GFX3D_WRAP_MIRROR_COMPLEMENT. */
static inline int
gfx3d_wrap_clamps(gfx3d_wrap_t mode)
{
    switch (mode) {
        case GFX3D_WRAP_CLAMP:
        case GFX3D_WRAP_MIRROR_ONCE:
        case GFX3D_WRAP_MIRROR_ONCE_BORDER:
        case GFX3D_WRAP_CLAMP_GL:
        case GFX3D_WRAP_MIRROR_ONCE_GL:
            return 1;
        default:
            return 0;
    }
}

/* Whether a wrap holds the coordinate to the map before the filter: GFX3D_WRAP_CLAMP_GL and _MIRROR_ONCE_GL. */
static inline int
gfx3d_wrap_held(gfx3d_wrap_t mode)
{
    return (mode == GFX3D_WRAP_CLAMP_GL) || (mode == GFX3D_WRAP_MIRROR_ONCE_GL);
}

/* Whether a wrap is one the span compilers and spans sample: GFX3D_WRAP_REPEAT, _MIRROR, _CLAMP or _BORDER. */
static inline int
gfx3d_wrap_plain(gfx3d_wrap_t mode)
{
    return (mode == GFX3D_WRAP_REPEAT) || (mode == GFX3D_WRAP_MIRROR) || (mode == GFX3D_WRAP_CLAMP) || (mode == GFX3D_WRAP_BORDER);
}

/* Of a planar YUV texture, the log2 of the texels a byte of its U and V covers across (axis 0) or down (1): its
   format's, or YUV_PLANAR's chroma_log2 held to 2. */
static inline unsigned int
gfx3d_texture_chroma_log2(const gfx3d_texture_t *tex, unsigned int axis)
{
    if (tex->format != GFX3D_FMT_YUV_PLANAR)
        return gfx3d_chroma_log2(tex->format);
    return (tex->chroma_log2[axis] > 2) ? 2 : tex->chroma_log2[axis];
}

/* Texels across a level that wrapping keeps to on an axis: the level's size, or for the wraps that clamp
   (gfx3d_wrap_clamps) the extent it holds. */
static inline unsigned int
gfx3d_wrap_size(unsigned int log2_size, uint32_t clamp_size, unsigned int level, gfx3d_wrap_t mode)
{
    const unsigned int size = gfx3d_level_size(log2_size, level);
    uint32_t           extent;

    if (!gfx3d_wrap_clamps(mode) || !clamp_size)
        return size;
    extent = clamp_size >> level;
    return (extent == 0) ? 1 : ((extent < size) ? extent : size);
}

/* The stage derives its level of detail from its coordinates; else it samples at a fixed one. */
static inline int
gfx3d_stage_needs_lod(const gfx3d_texture_t *tex)
{
    return !tex->fixed_lod && ((tex->mip_filter != GFX3D_MIP_NONE) || (tex->min_filter != tex->mag_filter) || gfx3d_texture_anisotropic(tex));
}

/* The unit reads the source, on its colour or its alpha. */
static inline int
gfx3d_unit_reads(const gfx3d_unit_t *u, gfx3d_source_t s)
{
    return (u->rgb.a.source == s) || (u->rgb.b.source == s) || (u->rgb.c.source == s) || (u->rgb.d.source == s)
        || (u->alpha.a.source == s) || (u->alpha.b.source == s) || (u->alpha.c.source == s) || (u->alpha.d.source == s);
}

/* Stage i's unit reads its detail factor, which counts from the stage's level of detail. */
static inline int
gfx3d_stage_reads_detail(const gfx3d_state_t *st, unsigned int i)
{
    return st->combine && !st->register_combine && gfx3d_unit_reads(&st->combiner.stage[i], GFX3D_SOURCE_DETAIL);
}

/* Stage i derives its level of detail from its coordinates: to sample (gfx3d_stage_needs_lod), or for its detail
   factor. */
static inline int
gfx3d_stage_derives_lod(const gfx3d_state_t *st, unsigned int i)
{
    return gfx3d_stage_needs_lod(&st->texture[i]) || (!st->texture[i].fixed_lod && gfx3d_stage_reads_detail(st, i));
}

/* The level of detail a texture takes for one derived from its coordinates, before its bias and bounds: its own
   fixed one, or that. */
static inline float
gfx3d_calculated_lod(const gfx3d_texture_t *tex, float lod)
{
    return tex->fixed_lod ? tex->lod : lod;
}

/* The level of detail of a pixel whose footprint covers rho texels squared: half rho's log2, rounded down to 1/256,
   from its exponent and the thresholds its mantissa reaches, so it is the same on every host; a footprint below the
   smallest normal float counts as that, infinity as 2^128, 0, below it or NaN as a level of detail of -16. */
extern float gfx3d_footprint_lod(float rho);

/* A pixel's footprint as a texture that samples anisotropically takes it (gfx3d_texture_anisotropic): n samples
   along (ds, dt), the longer of the derivatives of its normalized coordinates across and down, at the level of detail
   lod; n 1 samples once. */
typedef struct gfx3d_aniso_t {
    unsigned int n;
    float        ds;
    float        dt;
    float        lod;
} gfx3d_aniso_t;

/* The footprint of such a texture's pixel, its derivatives across, d[0], and down, d[1], each (ds, dt) of its
   normalized coordinates, rho[0] and rho[1] texels of the base level long, squared. */
extern void gfx3d_aniso_of(const gfx3d_texture_t *tex, const float d[2][2], const float rho[2], gfx3d_aniso_t *a);

/* gfx3d_sample_texture's texel at a level of detail lod of a pixel whose footprint is a: of a->n above 1 and lod
   minifying, the mean of a->n samples at a->lod by the min and mip filters along (a->ds, a->dt), each channel's sum
   over a->n rounded down; else the one at lod. *sampled: the level of detail it sampled at. */
extern uint32_t gfx3d_sample_aniso(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod,
                                   const gfx3d_aniso_t *a, float *sampled, int *keyed);

/* The thresholds gfx3d_footprint_lod's mantissa passes, one per 1/128 of a doubling, and the same by the top 10 bits
   of a mantissa (GFX3D_LOD_BUCKETS), which it looks them up in. */
extern const uint32_t gfx3d_lod_thresholds[128];
extern const uint32_t gfx3d_lod_buckets[1024];

/* The level gfx3d_nearest_texel samples at a level of detail derived from the texture's coordinates. */
extern unsigned int gfx3d_nearest_level(const gfx3d_texture_t *tex, float lod);

/* The bits of a decoded texel the texture keeps: all, or those its zero extension leaves. */
extern uint32_t gfx3d_texel_mask(const gfx3d_texture_t *tex);

/* The samplers read a level whose texels read each by itself, unkeyed, through a reader that takes the level's place
   once for its taps; 0 reads every tap the general way. The tests compare the two. */
extern int gfx3d_texel_fast;

/* GFX3D_LOD_TRIANGLE_W's 16ths of a level by the top 3 bits of w's mantissa. */
extern const uint8_t gfx3d_w_sixteenths[8];

/* Whether a combine, or a unit's two, is one the compilers and the shaders have: no operand quantized, the product the
   combiner's. */
static inline int
gfx3d_combine_plain(const gfx3d_combine_t *c)
{
    return !c->own_product && !c->a.quantize && !c->b.quantize && !c->c.quantize && !c->d.quantize;
}

static inline int
gfx3d_unit_plain(const gfx3d_unit_t *u)
{
    return gfx3d_combine_plain(&u->rgb) && gfx3d_combine_plain(&u->alpha);
}

/* A raw texel, a palette index for CI4 and CI8, as ARGB8888; not of a 4:2:2 format, which needs its pair. */
extern uint32_t gfx3d_decode_texel(const gfx3d_texture_t *tex, uint32_t raw);

/* What a pixel's combine units read. */
typedef struct gfx3d_inputs_t {
    uint32_t     iterated;                     /* ARGB8888 */
    uint32_t     texel[GFX3D_MAX_TEXTURES];    /* of each stage that samples */
    unsigned int level[GFX3D_MAX_TEXTURES];    /* the level each sampled */
    unsigned int fraction[GFX3D_MAX_TEXTURES]; /* of a level its level of detail lies beyond that, 0 to 255 */
    float        lod[GFX3D_MAX_TEXTURES];      /* each one's level of detail before its bias and bounds */
    uint32_t     depth;                        /* the iterated depth in 16 bits, beyond them when it is */
    uint32_t     fog;                          /* 0 to 255 */
    uint32_t     fog_color;                    /* RGB888 */
} gfx3d_inputs_t;

/* Stage i's texel at the attributes p, and the level and fraction of detail it sampled at, into in; 0 when the
   texel draws no pixel. Stage 0's texel takes the state's alpha mask and diffuse texel, from in's iterated colour. */
extern int gfx3d_sample_stage(const gfx3d_memory_t *mem, const gfx3d_state_t *st, unsigned int i, const gfx3d_attr_t *p,
                              const gfx3d_attr_t *dx, const gfx3d_attr_t *dy, gfx3d_inputs_t *in);

/* The combiner a state draws with: its own, or the one its texture function stands for. */
extern void gfx3d_combiner_of(const gfx3d_state_t *st, gfx3d_combiner_t *c);

/* A pixel's colour from its inputs, through the first stages texture stages and the colour unit. */
extern uint32_t gfx3d_combine_pixel(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in);

/* Which key of the combiner drops a pixel of these inputs, through the first stages texture stages: 1 + its index, the
   first that matches; 0 when none does. */
extern int gfx3d_combine_drops(const gfx3d_combiner_t *c, unsigned int stages, const gfx3d_inputs_t *in);

/* Whether a value matches a key. */
static inline int
gfx3d_key_matches(const gfx3d_texel_key_t *key, uint32_t value)
{
    return gfx3d_compare(key->func, value & key->mask, key->key & key->mask);
}

/* Whether the combiner has a key. */
static inline int
gfx3d_combiner_keyed(const gfx3d_combiner_t *c)
{
    for (int k = 0; k < GFX3D_COMBINE_KEYS; k++)
        if (c->key[k].test.func != GFX3D_CMP_NEVER)
            return 1;
    return 0;
}

/* A pixel's colour from its inputs and its specular colour (RGB888) through the register combiner. */
extern uint32_t gfx3d_register_combine_pixel(const gfx3d_register_combiner_t *rc, const gfx3d_inputs_t *in,
                                             uint32_t secondary);

/* A pixel's colour through the fog unit. */
extern uint32_t gfx3d_fog_pixel(const gfx3d_combiner_t *c, const gfx3d_inputs_t *in, uint32_t color);

/* The colour of an rgb and an alpha combine whose texel is texel, iterated colour iterated and GFX3D_SOURCE_COLOR0
   color0, all ARGB8888; every other source reads 0. rgb NULL: the texel's colour. */
extern uint32_t gfx3d_combine_color(const gfx3d_combine_t *rgb, const gfx3d_combine_t *alpha, gfx3d_product_t product,
                                    uint32_t texel, uint32_t iterated, uint32_t color0);

/* a / b rounded down. */
static inline int32_t
gfx3d_floor_div(int32_t a, int32_t b)
{
    return (a >= 0) ? (a / b) : -((b - 1 - a) / b);
}

/* x weighed by f, 0 to 255, as the product says. */
static inline int32_t
gfx3d_weigh(gfx3d_product_t product, int32_t x, int32_t f)
{
    switch (product) {
        case GFX3D_PRODUCT_SHIFT:
            return gfx3d_floor_div(x * (f + 1), 256);
        case GFX3D_PRODUCT_TRUNCATE:
            return gfx3d_floor_div(x * f, 255);
        default:
            return gfx3d_floor_div(x * f + 127, 255);
    }
}

/* A fixed-point sum read by a rule (gfx3d_fixed_rule_t): bits of it from shift up, 0 where bit zero_bit of those is
   set. */
static inline uint32_t
gfx3d_fixed_value(const gfx3d_fixed_rule_t *rule, int64_t sum)
{
    const uint32_t v = (uint32_t) (((uint64_t) sum >> rule->shift) & ((UINT64_C(1) << rule->bits) - 1));

    return ((rule->zero_bit < rule->bits) && ((v >> rule->zero_bit) & 1)) ? 0 : v;
}

/* Whether a blend factor weighs by the blend's constant. */
static inline int
gfx3d_blend_constant(gfx3d_blend_t f)
{
    return (f >= GFX3D_BLEND_CONST_COLOR) && (f <= GFX3D_BLEND_INV_CONST_ALPHA);
}

/* A point gfx3d_point draws smoothed (gfx3d_state_t's smooth): the disc of its size about v, every pixel v's
   attributes; returns the pixels drawn inside the clip rectangle, before depth and alpha tests, and counts to counters
   as gfx3d_draw_triangle_rows. */
extern unsigned int gfx3d_draw_smooth_point(const gfx3d_memory_t *mem, const gfx3d_state_t *st, const gfx3d_vertex_t *v,
                                            float size, float pixel_center, gfx3d_counters_t *counters);

/* Whether a blend operation reads the source as a two's complement byte, its factors unread. */
static inline int
gfx3d_blend_op_signed(gfx3d_blend_op_t op)
{
    return (op == GFX3D_BLEND_OP_ADD_SIGNED) || (op == GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED);
}

/* A factor of the blend's constant, ARGB8888, as each channel weighs by it: the constant, its alpha in every channel,
   or 255 less those, as EXT_blend_color has them. */
static inline uint32_t
gfx3d_constant_factor(gfx3d_blend_t f, uint32_t constant)
{
    switch (f) {
        case GFX3D_BLEND_CONST_COLOR:
            return constant;
        case GFX3D_BLEND_INV_CONST_COLOR:
            return ~constant;
        case GFX3D_BLEND_CONST_ALPHA:
            return (constant >> 24) * 0x01010101u;
        default:
            return ((constant >> 24) ^ 0xff) * 0x01010101u;
    }
}

/* The blend of GFX3D_BLEND_SUM_ONCE on each channel: (s * fs + d * fd + 127) / 255, wrapped or held to 255. */
extern uint32_t gfx3d_blend_sum_once(gfx3d_blend_t src_factor, gfx3d_blend_t dst_factor, int wrap, uint32_t src, uint32_t prefog,
                                     uint32_t dst, uint32_t constant);

/* A source colour blended with a destination colour, both ARGB8888, by the factors, product and operation of the 3D
   blend unit, each channel wrapping or clamped; prefog is the source as it was before the fog, constant the one the
   constant factors weigh by. */
extern uint32_t gfx3d_blend_color(gfx3d_blend_t src_factor, gfx3d_blend_t dst_factor, gfx3d_blend_op_t op,
                                  gfx3d_product_t product, int wrap, uint32_t src, uint32_t prefog, uint32_t dst,
                                  uint32_t constant);

/* Each byte of a and b weighed, b by f of 256 and a by the rest, rounded down. */
static inline uint32_t
gfx3d_lerp_argb(uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= ((((a >> sh) & 0xff) * (256 - f) + ((b >> sh) & 0xff) * f) >> 8) << sh;
    return out;
}

/* ITU-R BT.601 as a YUV matrix: Y 16-235, U and V 16-240 about 128. */
extern const gfx3d_yuv_matrix_t gfx3d_bt601;

/* Y, U and V through a matrix to ARGB8888 of alpha a. */
extern uint32_t gfx3d_yuv_argb(const gfx3d_yuv_matrix_t *m, uint32_t a, int32_t y, int32_t u, int32_t v);

/* The matrix a YUV conversion takes: m, or BT.601 when m is all zero. */
extern const gfx3d_yuv_matrix_t *gfx3d_yuv_matrix_of(const gfx3d_yuv_matrix_t *m);

/* Of a 4:2:2 pair of YUYV or UYVY pixels, the even one in 15:0: the luma of pixel odd (0 or 1), and the chroma, U in
   7:0 and V in 15:8. */
extern uint32_t gfx3d_pair_luma(gfx3d_format_t format, uint32_t pair, unsigned int odd);
extern uint32_t gfx3d_pair_chroma(gfx3d_format_t format, uint32_t pair);

/* ITU-R BT.601 as an RGB to YUV matrix, Y 16-235: the inverse of gfx3d_bt601. */
extern const gfx3d_rgb_yuv_matrix_t gfx3d_rgb_bt601;

/* The matrix an RGB to YUV conversion takes: m, or BT.601 when m is all zero. */
extern const gfx3d_rgb_yuv_matrix_t *gfx3d_rgb_yuv_matrix_of(const gfx3d_rgb_yuv_matrix_t *m);

/* ARGB8888 through a matrix to Y in red, U in green and V in blue, its alpha kept. */
extern uint32_t gfx3d_rgb_yuv(const gfx3d_rgb_yuv_matrix_t *m, uint32_t argb);

/* A YUYV or UYVY pixel, its pair's first (odd 0) or second, of a colour of Y in red, U in green and V in blue: its Y
   and its U or V, in the format's byte order. And such a pixel as that colour, the chroma it lacks 128, alpha FFh. */
extern uint32_t gfx3d_pair_pixel(gfx3d_format_t format, uint32_t yuv, unsigned int odd);
extern uint32_t gfx3d_pair_color(gfx3d_format_t format, uint32_t pixel, unsigned int odd);

/* Texture formats whose alpha GFX3D_TEX_MODULATE takes. */
extern int gfx3d_format_has_alpha(gfx3d_format_t format);

/* Whether a format keeps red, green and blue of 10 bits or more, which a blit at GFX3D_BLIT_RGB10 takes whole. */
extern int gfx3d_format_ten_bits(gfx3d_format_t format);

/* Red, green and blue widths a dithered target rounds to; 0 when the format is not dithered. */
extern int gfx3d_dither_bits(gfx3d_format_t format, unsigned int *r, unsigned int *g, unsigned int *b);

/* What an ordered dither adds to each colour channel of a destination at threshold t, as ARGB8888 bytes: t sixteenths
   of the channel's step, or under GFX3D_DITHER_FIFTEENTHS (t * (step - 1) + 7) / 15; 0 where gfx3d_dither_bits has
   none. */
extern uint32_t gfx3d_dither_adds(gfx3d_format_t format, gfx3d_dither_kind_t kind, uint32_t t);

/* A colour reduced to a destination format of fewer bits a channel, as a span state reduces it, its pieces shared by
   the spans and the blitter. */

/* Each colour channel raised by its byte of adds, saturating. */
static inline uint32_t
gfx3d_add_bytes(uint32_t argb, uint32_t adds)
{
    for (unsigned int sh = 0; sh < 24; sh += 8) {
        const uint32_t v = ((argb >> sh) & 0xff) + ((adds >> sh) & 0xff);

        argb = (argb & ~(0xffu << sh)) | (((v < 255) ? v : 255) << sh);
    }
    return argb;
}

/* d/16 of a 15/16-bit destination's step added to each colour channel, saturating. */
static inline uint32_t
gfx3d_add_step_fraction(gfx3d_format_t format, uint32_t argb, uint32_t d)
{
    return gfx3d_add_bytes(argb, gfx3d_dither_adds(format, GFX3D_DITHER_TRUNCATED, d));
}

/* Each colour channel spread over the bits a 15/16-bit destination keeps of it, 255 at their largest value, then t
   sixteenths of a step added, as GFX3D_DITHER_FULL_RANGE says, or GFX3D_DITHER_FULL_RANGE_GREEN with green_less: the
   channel holds the result in those bits. */
static inline uint32_t
gfx3d_spread_full_range(gfx3d_format_t format, uint32_t argb, uint32_t t, int green_less)
{
    unsigned int bits[3];

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return argb;
    for (unsigned int i = 0; i < 3; i++) {
        const unsigned int sh = 16 - 8 * i;
        const unsigned int b  = bits[i];
        const uint32_t     c  = (argb >> sh) & 0xff;
        const uint32_t     up = (b >= 4) ? (c << (b - 4)) : (c >> (4 - b));
        const uint32_t     lo = (green_less && (i == 1) && (b == 5)) ? ((c >> 3) & ~(c >> 6) & 1) : 0;
        const uint32_t     v  = (up - (c >> 4) + (c >> (12 - b)) - lo + t) >> 4;

        argb = (argb & ~(0xffu << sh)) | ((v << (8 - b)) << sh);
    }
    return argb;
}

/* A colour whose red, in the bits the destination keeps of it, is no more than max. */
static inline uint32_t
gfx3d_limit_red(gfx3d_format_t format, uint32_t argb, uint32_t max)
{
    unsigned int bits[3];

    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]) || ((((argb >> 16) & 0xff) >> (8 - bits[0])) <= max))
        return argb;
    return (argb & ~0xff0000u) | (max << (24 - bits[0]));
}

/* The colour at pixel (x, y) dithered to a format's precision by an ordered dither of a kind at the thresholds of a
   matrix, its red no more than red_max (0: any). */
static inline uint32_t
gfx3d_dithered_color(gfx3d_format_t format, gfx3d_dither_kind_t kind, gfx3d_dither_matrix_t matrix, uint32_t red_max, uint32_t color,
                     int x, int y)
{
    const uint32_t t = gfx3d_matrix_threshold(matrix, x, y);

    switch (kind) {
        case GFX3D_DITHER_FULL_RANGE:
        case GFX3D_DITHER_FULL_RANGE_GREEN:
            color = gfx3d_spread_full_range(format, color, t, kind == GFX3D_DITHER_FULL_RANGE_GREEN);
            break;
        default:
            color = gfx3d_add_bytes(color, gfx3d_dither_adds(format, kind, t));
            break;
    }
    return red_max ? gfx3d_limit_red(format, color, red_max) : color;
}

/* The colour at a pixel of row y reduced to a format by X error diffusion, by the errors in carry from the pixel
   before, which it leaves there for the next; a new row from no error with row_reset; its red no more than red_max
   (0: any). */
static inline uint32_t
gfx3d_diffused_color(gfx3d_format_t format, int row_reset, uint32_t red_max, gfx3d_dither_carry_t *carry, uint32_t color, int y)
{
    unsigned int bits[3];

    if (!carry->valid || ((y != carry->y) && row_reset))
        carry->err[0] = carry->err[1] = carry->err[2] = 0;
    carry->valid = 1;
    carry->y     = y;
    if (!gfx3d_dither_bits(format, &bits[0], &bits[1], &bits[2]))
        return color;
    for (unsigned int i = 0; i < 3; i++) {
        const unsigned int sh  = 16 - 8 * i;
        const int          max = (1 << bits[i]) - 1;
        const int          e   = (int) ((color >> sh) & 0xff) + carry->err[i];
        const int          a   = (e < 0) ? 0 : ((e > 255) ? 255 : e);
        const int          q   = a >> (8 - bits[i]);

        carry->err[i] = a - (q * 255 + max / 2) / max;
        color         = (color & ~(0xffu << sh)) | ((uint32_t) q << (8 - bits[i]) << sh);
    }
    return red_max ? gfx3d_limit_red(format, color, red_max) : color;
}

#endif /*VIDEO_GFX3D_INTERNAL_H*/
