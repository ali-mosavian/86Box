/*
 * 86Box NVIDIA NV3 to NV15 2D operations: what the 2D classes decode their
 * methods into, and the executor in vid_nv_2d.c that draws them through
 * gfx3d.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV_2D_H
#define VIDEO_NV_2D_H

#include <stdint.h>
#include <86box/gfx3d.h>

struct nv_t;

/* The pattern a ROP3 combines: 8x8 or 64x1 monochrome, or 64 colors. */
typedef struct {
    uint32_t config;      /* bits 1:0 the shape (8x8, 64x1, 1x64), bit 4 color */
    uint32_t color[2];    /* monochrome colors */
    uint32_t bitmap[2];   /* monochrome bits, 8x8 row by row */
    uint32_t colors[64];  /* X8R8G8B8 color pattern */
    unsigned transparent; /* monochrome: 1, the clear bits store nothing; 2, the set ones */
} nv_2d_pattern_t;

/* How NV3 makes and stores a pixel beyond a ROP3 of the destination's bytes: in the destination format, at a
   precision with a dither, not storing a result the key matches, with result bits cleared and set, through clip
   rectangles, a blend at factor bits and a depth test. An image's pixels convert as `convert` says, and a source
   alpha of 0, which source_key matches, stores nothing. */
typedef struct {
    gfx3d_format_t         format;
    gfx3d_blit_precision_t precision;
    const gfx3d_dither_t  *dither;
    gfx3d_color_key_t      result_key;
    uint32_t               result_clear, result_set;
    unsigned               clip_rects;
    gfx3d_clip_rect_t      clip_rect[2];
    gfx3d_blit_blend_t     blend;
    gfx3d_blit_depth_t     depth;
    gfx3d_convert_t        convert;
    gfx3d_color_key_t      source_key;
} nv_2d_pixel_t;

/* A surface of `bytes`-per-pixel pixels from VRAM `base` + `offset`, valid up
   to offset `limit`. A linear surface has rows `pitch` bytes apart; a
   swizzled one has 2^log_width x 2^log_height pixels in Morton order. */
typedef struct {
    uint32_t base, offset, pitch, limit;
    unsigned bytes;
    int      swizzled;
    unsigned log_width, log_height;
    int      wrap;   /* its addresses wrap round VRAM, which no limit refuses */
    int      rgb555; /* its 2-byte pixels are X1R5G5B5, not R5G6B5 */
    int      luma;   /* Y8, Y16 or Y32: a pixel drawn into it keeps its low bits */
    int      alpha;  /* A8R8G8B8: its 4-byte pixels' top byte is alpha, which a blend of them weighs by */
} nv_2d_surface_t;

/* Pixels whose `mask` bits equal `color` are not drawn. */
typedef struct {
    int      enabled;
    uint32_t color, mask;
} nv_2d_key_t;

/* Pixels with left <= x < right and top <= y < bottom. */
typedef struct {
    int left, top, right, bottom;
} nv_2d_rect_t;

/* How drawn pixels combine with the surface. */
enum {
    NV_2D_ROP,         /* the ROP3 `rop` of source, pattern and destination */
    NV_2D_PREMULTIPLY, /* the source scaled by beta4 */
    NV_2D_BLEND,       /* the source scaled by beta4, over the destination */
    NV_2D_BETA         /* the source weighed by its alpha times beta, over the destination */
};

typedef struct {
    unsigned               mode; /* NV_2D_ROP, NV_2D_PREMULTIPLY, NV_2D_BLEND or NV_2D_BETA */
    uint8_t                rop;  /* 0xcc copies the source */
    uint8_t                beta; /* 0 to FFh */
    uint32_t               beta4;
    const nv_2d_pattern_t *pattern;
} nv_2d_combine_t;

/* A solid fill of `color`, already in the surface's format; a blend weighs `argb`, the color as A8R8G8B8. */
typedef struct {
    nv_2d_surface_t        surface;
    uint32_t               color, argb;
    nv_2d_combine_t        combine;
    int                    past_pitch; /* fills run past the surface pitch */
    /* the object cannot fill: a rectangle is refused, and so is a line or a
       triangle with a pixel inside its bounds (current behaviour) */
    int                  refused;
    int                  idle; /* the object lacks a draw's state: the draw is taken and draws nothing */
    const nv_2d_pixel_t *pixel; /* NULL: a ROP3 of the destination's bytes */
} nv_2d_fill_t;

/* A copy of `width` x `height` pixels from (source_x, source_y) of `source`
   to (x, y) of `destination`, each surface in its own format. */
typedef struct {
    nv_2d_surface_t        source, destination;
    int                    source_x, source_y, x, y, width, height;
    nv_2d_combine_t        combine;
    nv_2d_key_t            key; /* keyed source pixels are not copied */
    const nv_2d_pixel_t   *pixel;
    int                    as_copied; /* it reads all its source before it writes; else overlapping rows walk */
    const gfx3d_memory_t  *source_memory; /* the source's pixels in caller memory from its offset; NULL: VRAM */
} nv_2d_blit_t;

/* A monochrome bitmap of `width` x `height` bits, rows `stride` bits apart,
   expanded at (x, y) into `colors`: [0] for clear bits, [1] for set ones,
   both already in the surface's format, and as A8R8G8B8 in `argb`, which a
   blend weighs. nv_2d_mono draws its bits `from` to before `to`, `words`
   holding its 32-bit words from the one with bit `from`. */
typedef struct {
    nv_2d_surface_t        surface;
    nv_2d_combine_t        combine;
    uint32_t               colors[2], argb[2];
    int                    opaque;    /* clear bits draw too */
    int                    msb_first; /* bit 7 of each byte comes first */
    unsigned               width, height, stride;
    unsigned               out_width, out_height; /* bits past these are skipped */
    int                    x, y;
    nv_2d_rect_t           clip;
    const nv_2d_pixel_t   *pixel;
} nv_2d_mono_t;

/* How the pixels of an image arrive: bytes of Y8, or R5G6B5, X8R8G8B8,
   A8R8G8B8, A1R5G5B5, X1R5G5B5, A2R10G10B10 or Y16 pixels, as a class
   receives them or fetches them through DMA. */
enum {
    NV_2D_PIXELS_Y8,
    NV_2D_PIXELS_R5G6B5,
    NV_2D_PIXELS_X8R8G8B8,
    NV_2D_PIXELS_A8R8G8B8,
    NV_2D_PIXELS_A1R5G5B5,
    NV_2D_PIXELS_X1R5G5B5,
    NV_2D_PIXELS_A2R10G10B10,
    NV_2D_PIXELS_Y16
};

static inline unsigned
nv_2d_pixel_bytes(unsigned pixels)
{
    switch (pixels) {
        case NV_2D_PIXELS_Y8:
            return 1;
        case NV_2D_PIXELS_R5G6B5:
        case NV_2D_PIXELS_A1R5G5B5:
        case NV_2D_PIXELS_X1R5G5B5:
        case NV_2D_PIXELS_Y16:
            return 2;
        default:
            return 4;
    }
}

/* Where image pixels land: a linear surface, through an optional clip,
   color key and combine. */
typedef struct {
    nv_2d_surface_t surface;
    nv_2d_combine_t combine;
    nv_2d_key_t     key;
    int                  clipped;
    nv_2d_rect_t         clip;
    unsigned             pixels; /* NV_2D_PIXELS_*: how its pixels arrive */
    const nv_2d_pixel_t *pixel;
} nv_2d_image_t;

/* The pixel stream of an image: pixel (column, row) of an `in_size` image
   lands at `point`, and only those inside `out_size` are drawn.
   nv_2d_upload and nv_2d_stretch take `count` pixels as the image's
   `pixels` says they arrive. */
typedef struct {
    uint32_t point, out_size, in_size;
    unsigned column, row;
} nv_2d_cursor_t;

/* A stretched image: pixel (column, row) of the cursor's `in_size` covers
   the pixels from point + (column * dx_du, row * dy_dv) inside `clip`, with
   `point` in 12.4 and the steps in 12.20 fixed point. */
typedef struct {
    nv_2d_image_t image;
    nv_2d_rect_t  clip;
    int32_t       dx_du, dy_dv;
} nv_2d_stretch_t;

/* A scaled image read from DMA object `dma`: `width` x `height` pixels in
   `format` (1 Y8, 6 A1R5G5B5, 7 X1R5G5B5, 0Ah R5G6B5, 0Dh A8R8G8B8,
   0Eh X8R8G8B8, 12h Y0 U Y1 V and 13h U Y0 V Y1 pairs, 15h AY8, `bytes`
   each), rows `pitch` apart from `offset`. Destination pixel (x, y) of `rect`
   samples the source at (u + (x - left) * du, v + (y - top) * dv), in 12.20
   fixed point. */
typedef struct {
    uint16_t      dma;
    uint32_t      offset, pitch;
    unsigned      format, bytes, width, height;
    unsigned      filter; /* 1 bilinear, 0 nearest */
    int64_t       u, v;
    int32_t       du, dv;
    nv_2d_rect_t  rect;
    nv_2d_image_t image;
} nv_2d_scaled_t;

/* An image of texels in caller memory, `pitch` bytes a row in `format` (and for planar 4:2:0 its chroma planes),
   drawn at `rect` (unclipped: the steps count from its left and top) sampling texel (src_x and src_y, then each
   step's), filtered and converted as gfx3d does. */
typedef struct {
    nv_2d_image_t         image;
    const gfx3d_memory_t *texels;
    uint32_t              pitch;
    gfx3d_format_t        format;
    gfx3d_convert_t       convert;
    gfx3d_buffer_t        chroma[2];
    gfx3d_filter_t        filter;
    int                   round;
    nv_2d_rect_t          rect;
    int                   src_x, src_y;
    gfx3d_step_t          x, y;
} nv_2d_resample_t;

/* Texels packed into 64-bit words of `source_bytes` texels, written as they
   are at the cursor into a linear or swizzled surface, inside `clip`. A
   texel past the surface's limit or the end of VRAM refuses its packet: the
   texels before it are drawn, and the cursor moves past it.
   nv_2d_texels_inside says whether `count` texels at the cursor lie inside. */
typedef struct {
    nv_2d_surface_t surface;
    unsigned        source_bytes;
    nv_2d_rect_t    clip;
} nv_2d_texels_t;

/* A copy of `rows` rows of `width` bytes from DMA object `input` to DMA
   object `output`, with the rows of each `pitch` apart from its `offset`,
   [0] for the input and [1] for the output. A negative pitch walks its rows
   down through memory. */
typedef struct {
    uint16_t input, output;
    uint32_t offset[2];
    int32_t  pitch[2];
    uint32_t width, rows;
} nv_2d_copy_t;

/* 2D drawing. The functions returning int return 1 when done and 0 when
   the operation is refused, which may come after part of it was drawn.
   Lines and triangles draw only inside `bounds`; a line leaves out its
   last pixel. A line or a triangle reaching past the surface's limit or the
   end of VRAM draws its pixels, or its rows, up to the first that does and
   is refused there. */
uint32_t nv_2d_rgb565_to_rgb888(uint16_t color);
uint32_t nv_2d_rgb555_to_rgb888(uint16_t color);
uint16_t nv_2d_rgb888_to_rgb565(uint32_t color);
uint32_t nv_2d_solid_color(unsigned format, const nv_2d_surface_t *surface, uint32_t color);
/* A solid color of `format` (NV_COLOR_*) as A8R8G8B8, alpha FFh: what a blend weighs. */
uint32_t nv_2d_solid_argb(unsigned format, uint32_t color);
int      nv_2d_fill(struct nv_t *d, const nv_2d_fill_t *fill, nv_2d_rect_t rect);
int      nv_2d_line(struct nv_t *d, const nv_2d_fill_t *fill, const int32_t from[2], const int32_t to[2],
                    const nv_2d_rect_t *bounds);
void     nv_2d_walk(struct nv_t *d, const nv_2d_fill_t *fill, const gfx3d_line_walk_t *walk, nv_2d_rect_t bounds);
int      nv_2d_triangle(struct nv_t *d, const nv_2d_fill_t *fill, const int32_t x[3], const int32_t y[3],
                        const nv_2d_rect_t *bounds);
int      nv_2d_blit(struct nv_t *d, const nv_2d_blit_t *blit);
/* The columns of a surface a 2D draw reaches: a swizzled surface's width, or a linear one's pitch in pixels. */
int      nv_2d_surface_width(const nv_2d_surface_t *surface);
void     nv_2d_mono(struct nv_t *d, const nv_2d_mono_t *mono, const uint32_t *words, unsigned from, unsigned to);
void     nv_2d_upload(struct nv_t *d, const nv_2d_image_t *image, nv_2d_cursor_t *cursor, const void *pixels,
                      unsigned count);
void     nv_2d_stretch(struct nv_t *d, const nv_2d_stretch_t *stretch, nv_2d_cursor_t *cursor, const void *pixels,
                       unsigned count);
int      nv_2d_scaled(struct nv_t *d, const nv_2d_scaled_t *scaled);
void     nv_2d_resample(struct nv_t *d, const nv_2d_resample_t *resample);
int      nv_2d_texels(struct nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, const uint64_t *packets,
                      unsigned count);
int      nv_2d_texels_inside(const struct nv_t *d, const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor,
                             uint64_t count);
void     nv_2d_cursor_advance(nv_2d_cursor_t *cursor, uint64_t count);
int      nv_2d_copy(struct nv_t *d, const nv_2d_copy_t *copy);

/* Byte copies in pieces, each from system memory or VRAM (a PGRAPH address) to either, VRAM bytes moved as gfx3d
   copies in the order the pieces came, system memory bytes through the bus. Each side is a DMA target (VRAM, PCI or
   AGP), which the bus time of its system memory bytes depends on. */
typedef struct nv_2d_copier_t nv_2d_copier_t;

nv_2d_copier_t *nv_2d_copier_open(unsigned from_target, unsigned to_target);
void            nv_2d_copier_add(struct nv_t *d, nv_2d_copier_t *copier, uint32_t source, uint32_t destination,
                                 uint32_t length);
void            nv_2d_copier_close(struct nv_t *d, nv_2d_copier_t *copier);

/* The PGRAPH addresses [*begin, *end) that drawing bits `from` to before `to`
   of a monochrome bitmap, or `count` pixels or texels of a stream at the
   cursor, may write: the whole rows they reach. */
void nv_2d_mono_bytes(const nv_2d_mono_t *mono, unsigned from, unsigned to, uint32_t *begin, uint32_t *end);
void nv_2d_upload_bytes(const nv_2d_image_t *image, const nv_2d_cursor_t *cursor, unsigned count, uint32_t *begin,
                        uint32_t *end);
void nv_2d_stretch_bytes(const nv_2d_stretch_t *stretch, const nv_2d_cursor_t *cursor, uint32_t *begin,
                         uint32_t *end);
void nv_2d_texels_bytes(const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor, uint64_t count,
                        uint32_t *begin, uint32_t *end);

#endif
