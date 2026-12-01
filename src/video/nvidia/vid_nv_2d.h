/*
 * 86Box NVIDIA NV4 to NV15 2D operations: what the 2D classes decode their
 * methods into, and the executor in vid_nv_2d.c that draws them through
 * gfx3d.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV_2D_H
#define VIDEO_NV_2D_H

#include <stdint.h>

struct nv_t;

/* The pattern a ROP3 combines: 8x8 or 64x1 monochrome, or 64 colors. */
typedef struct {
    uint32_t config;     /* bits 1:0 the shape (8x8, 64x1, 1x64), bit 4 color */
    uint32_t color[2];   /* monochrome colors */
    uint32_t bitmap[2];  /* monochrome bits, 8x8 row by row */
    uint32_t colors[64]; /* X8R8G8B8 color pattern */
} nv_2d_pattern_t;

/* A surface of `bytes`-per-pixel pixels from VRAM `base` + `offset`, valid up
   to offset `limit`. A linear surface has rows `pitch` bytes apart; a
   swizzled one has 2^log_width x 2^log_height pixels in Morton order. */
typedef struct {
    uint32_t base, offset, pitch, limit;
    unsigned bytes;
    int      swizzled;
    unsigned log_width, log_height;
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
    NV_2D_BLEND        /* the source scaled by beta4, over the destination */
};

typedef struct {
    unsigned               mode; /* NV_2D_ROP, NV_2D_PREMULTIPLY or NV_2D_BLEND */
    uint8_t                rop;  /* 0xcc copies the source */
    uint32_t               beta4;
    const nv_2d_pattern_t *pattern;
} nv_2d_combine_t;

/* A solid fill of `color`, already in the surface's format. */
typedef struct {
    nv_2d_surface_t        surface;
    uint32_t               color;
    uint8_t                rop;
    const nv_2d_pattern_t *pattern;
    int                    past_pitch; /* fills run past the surface pitch */
    /* the object cannot fill: a rectangle is refused, and so is a line or a
       triangle with a pixel inside its bounds (current behaviour) */
    int refused;
} nv_2d_fill_t;

/* A copy of `width` x `height` pixels from (source_x, source_y) of `source`
   to (x, y) of `destination`, both of destination.bytes per pixel. */
typedef struct {
    nv_2d_surface_t        source, destination;
    int                    source_x, source_y, x, y, width, height;
    uint8_t                rop;
    const nv_2d_pattern_t *pattern;
    nv_2d_key_t            key; /* keyed source pixels are not copied */
} nv_2d_blit_t;

/* A monochrome bitmap of `width` x `height` bits, rows `stride` bits apart,
   expanded at (x, y) into `colors`: [0] for clear bits, [1] for set ones,
   both already in the surface's format. nv_2d_mono draws its bits `from` to
   before `to`, `words` holding its 32-bit words from the one with bit `from`. */
typedef struct {
    nv_2d_surface_t        surface;
    uint8_t                rop;
    const nv_2d_pattern_t *pattern;
    uint32_t               colors[2];
    int                    opaque;    /* clear bits draw too */
    int                    msb_first; /* bit 7 of each byte comes first */
    unsigned               width, height, stride;
    unsigned               out_width, out_height; /* bits past these are skipped */
    int                    x, y;
    nv_2d_rect_t           clip;
} nv_2d_mono_t;

/* How the pixels of an image arrive: bytes of Y8, or R5G6B5, X8R8G8B8 or
   A8R8G8B8 pixels, as a class receives them or fetches them through DMA. */
enum {
    NV_2D_PIXELS_Y8,
    NV_2D_PIXELS_R5G6B5,
    NV_2D_PIXELS_X8R8G8B8,
    NV_2D_PIXELS_A8R8G8B8
};

static inline unsigned
nv_2d_pixel_bytes(unsigned pixels)
{
    return pixels == NV_2D_PIXELS_Y8 ? 1 : pixels == NV_2D_PIXELS_R5G6B5 ? 2 : 4;
}

/* Where image pixels land: a linear surface, through an optional clip,
   color key and combine. */
typedef struct {
    nv_2d_surface_t surface;
    nv_2d_combine_t combine;
    nv_2d_key_t     key;
    int             clipped;
    nv_2d_rect_t    clip;
    unsigned        pixels; /* NV_2D_PIXELS_*: how its pixels arrive */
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
   `format` (0Ah R5G6B5, 0Dh A8R8G8B8, 0Eh X8R8G8B8, `bytes` each), rows
   `pitch` apart from `offset`. Destination pixel (x, y) of `rect` samples the
   source at (u + (x - left) * du, v + (y - top) * dv), in 12.20 fixed point.
   A swizzled destination takes the source pixels one to one, as they are. */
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
   [0] for the input and [1] for the output. */
typedef struct {
    uint16_t input, output;
    uint32_t offset[2], pitch[2], width, rows;
} nv_2d_copy_t;

/* 2D drawing. The functions returning int return 1 when done and 0 when
   the operation is refused, which may come after part of it was drawn.
   Lines and triangles draw only inside `bounds`; a line leaves out its
   last pixel. A line or a triangle reaching past the surface's limit or the
   end of VRAM draws its pixels, or its rows, up to the first that does and
   is refused there. */
uint32_t nv_2d_rgb565_to_rgb888(uint16_t color);
uint16_t nv_2d_rgb888_to_rgb565(uint32_t color);
int      nv_2d_fill(struct nv_t *d, const nv_2d_fill_t *fill, nv_2d_rect_t rect);
int      nv_2d_line(struct nv_t *d, const nv_2d_fill_t *fill, const int32_t from[2], const int32_t to[2],
                    const nv_2d_rect_t *bounds);
int      nv_2d_triangle(struct nv_t *d, const nv_2d_fill_t *fill, const int16_t x[3], const int16_t y[3],
                        const nv_2d_rect_t *bounds);
int      nv_2d_blit(struct nv_t *d, const nv_2d_blit_t *blit);
void     nv_2d_mono(struct nv_t *d, const nv_2d_mono_t *mono, const uint32_t *words, unsigned from, unsigned to);
void     nv_2d_upload(struct nv_t *d, const nv_2d_image_t *image, nv_2d_cursor_t *cursor, const void *pixels,
                      unsigned count);
void     nv_2d_stretch(struct nv_t *d, const nv_2d_stretch_t *stretch, nv_2d_cursor_t *cursor, const void *pixels,
                       unsigned count);
int      nv_2d_scaled(struct nv_t *d, const nv_2d_scaled_t *scaled);
int      nv_2d_texels(struct nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, const uint64_t *packets,
                      unsigned count);
int      nv_2d_texels_inside(const struct nv_t *d, const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor,
                             uint64_t count);
void     nv_2d_cursor_advance(nv_2d_cursor_t *cursor, uint64_t count);
int      nv_2d_copy(struct nv_t *d, const nv_2d_copy_t *copy);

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
