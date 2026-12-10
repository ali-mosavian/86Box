/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 2D operations: what the 2D classes decode
 *          their methods into, and the executor in vid_nv_2d.c that draws
 *          them through gfx3d.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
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
    unsigned format[2];   /* the monochrome colors' formats as CTX_FORMAT records them, 0 for NV3's */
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
    unsigned               mode;          /* NV_2D_ROP, NV_2D_PREMULTIPLY, NV_2D_BLEND or NV_2D_BETA */
    uint8_t                rop;           /* 0xcc copies the source */
    int                    alpha_discard; /* SRCCOPY_AND: an image's or a blit's source pixel of alpha 0 stores nothing */
    uint8_t                beta;          /* 0 to FFh */
    uint32_t               beta4;
    const nv_2d_pattern_t *pattern;
} nv_2d_combine_t;

/* A solid fill of `color`, already in the surface's format; a blend weighs `argb`, the color as A8R8G8B8. */
typedef struct {
    nv_2d_surface_t surface;
    uint32_t        color, argb;
    nv_2d_combine_t combine;
    int             past_pitch; /* fills run past the surface pitch */
    /* the object cannot fill: a rectangle is refused, and so is a line or a
       triangle with a pixel inside its bounds (current behaviour) */
    int                  refused;
    int                  idle;  /* the object lacks a draw's state: the draw is taken and draws nothing */
    const nv_2d_pixel_t *pixel; /* NULL: a ROP3 of the destination's bytes */
} nv_2d_fill_t;

/* A copy of `width` x `height` pixels from (source_x, source_y) of `source`
   to (x, y) of `destination`, each surface in its own format. */
typedef struct {
    nv_2d_surface_t       source, destination;
    int                   source_x, source_y, x, y, width, height;
    nv_2d_combine_t       combine;
    nv_2d_key_t           key; /* keyed source pixels are not copied */
    const nv_2d_pixel_t  *pixel;
    int                   as_copied;     /* it reads all its source before it writes; else overlapping rows walk */
    const gfx3d_memory_t *source_memory; /* the source's pixels in caller memory from its offset; NULL: VRAM */
} nv_2d_blit_t;

/* A monochrome bitmap of `width` x `height` bits, rows `stride` bits apart,
   expanded at (x, y) into `colors`: [0] for clear bits, [1] for set ones,
   both already in the surface's format, and as A8R8G8B8 in `argb`, which a
   blend weighs. nv_2d_mono draws its bits `from` to before `to`, `words`
   holding its 32-bit words from the one with bit `from`. */
typedef struct {
    nv_2d_surface_t      surface;
    nv_2d_combine_t      combine;
    uint32_t             colors[2], argb[2];
    int                  opaque;    /* clear bits draw too */
    int                  msb_first; /* bit 7 of each byte comes first */
    unsigned             width, height, stride;
    unsigned             out_width, out_height; /* bits past these are skipped */
    int                  x, y;
    nv_2d_rect_t         clip;
    const nv_2d_pixel_t *pixel;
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
    nv_2d_surface_t      surface;
    nv_2d_combine_t      combine;
    nv_2d_key_t          key;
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
   the pixels from point + (column * dx_du, row * dy_dv) to the next pixel's
   position inside `clip`, with `point` in 12.4 and the steps in 12.20 fixed
   point; a negative step covers them leftwards or upwards, a mirror. */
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
   fixed point; 4:2:2 pixels filtered apart (YUV_FILTERED) take their pair's U and V at half the step of its first
   pixel, from pair floor(u / 2). */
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
    gfx3d_step_t          chroma_x; /* 4:2:2 under YUV_FILTERED: the pairs U and V are read at; 0: gfx3d's copy */
} nv_2d_resample_t;

/* Texels of colour format `color` (NV_COLOR_*) packed into 64-bit words of
   `source_bytes` texels, written at the cursor into a linear or swizzled
   surface, inside `clip`: as they are into a surface of their size or a Y
   surface, else converted by channels as image pixels are. A texel past the
   surface's limit or the end of VRAM refuses its packet: the texels before
   it are drawn, and the cursor moves past it. nv_2d_texels_inside says
   whether `count` texels at the cursor lie inside. */
typedef struct {
    nv_2d_surface_t surface;
    unsigned        source_bytes;
    unsigned        color;
    nv_2d_rect_t    clip;
} nv_2d_texels_t;

/* A copy of `rows` rows of `width` bytes from DMA object `input` to DMA
   object `output`, with the rows of each `pitch` apart from its `offset`,
   [0] for the input and [1] for the output. A negative pitch walks its rows
   down through memory. Byte i of a row moves from the input row's start +
   i x increment[0] to the output row's + i x increment[1] (1, 2 or 4); the
   bytes between stay. A copy refused for a side's DMA object, its limit or
   a page it cannot reach says which side in nv_2d_copy's `fault`. */
enum { NV_2D_COPY_INPUT_FAULT  = 1,
       NV_2D_COPY_OUTPUT_FAULT = 2 };

typedef struct {
    uint16_t input, output;
    uint32_t offset[2];
    int32_t  pitch[2];
    unsigned increment[2];
    uint32_t width, rows;
} nv_2d_copy_t;

/* 2D drawing. The functions returning int return 1 when done and 0 when
   the operation is refused, which may come after part of it was drawn.
   Lines and triangles draw only inside `bounds`; a line leaves out its
   last pixel. A line or a triangle reaching past the surface's limit or the
   end of VRAM draws its pixels, or its rows, up to the first that does; a
   fill or a blit draws none. From the TNT on that raises LIMIT_COLOR and
   the operation is done; on the RIVA 128 it is refused. */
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
int  nv_2d_surface_width(const nv_2d_surface_t *surface);
void nv_2d_mono(struct nv_t *d, const nv_2d_mono_t *mono, const uint32_t *words, unsigned from, unsigned to);
void nv_2d_upload(struct nv_t *d, const nv_2d_image_t *image, nv_2d_cursor_t *cursor, const void *pixels,
                  unsigned count);
void nv_2d_stretch(struct nv_t *d, const nv_2d_stretch_t *stretch, nv_2d_cursor_t *cursor, const void *pixels,
                   unsigned count);
int  nv_2d_scaled(struct nv_t *d, const nv_2d_scaled_t *scaled);
void nv_2d_resample(struct nv_t *d, const nv_2d_resample_t *resample);
int  nv_2d_texels(struct nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, const uint64_t *packets,
                  unsigned count);
int  nv_2d_texels_inside(const struct nv_t *d, const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor,
                         uint64_t count);
void nv_2d_cursor_advance(nv_2d_cursor_t *cursor, uint64_t count);
int  nv_2d_copy(struct nv_t *d, const nv_2d_copy_t *copy, unsigned *fault);

/* Byte copies in pieces, each from system memory or VRAM (a PGRAPH address) to either, moved as gfx3d copies in the
   order the pieces came, system memory bytes through the bus. Each side is a DMA target (VRAM, PCI or AGP), which the
   bus time of its system memory bytes depends on. A piece of `length` bytes moves them one apart on each side, or as
   nv_2d_copier_open_strided's increments say. */
typedef struct nv_2d_copier_t nv_2d_copier_t;

nv_2d_copier_t *nv_2d_copier_open(unsigned from_target, unsigned to_target);
nv_2d_copier_t *nv_2d_copier_open_strided(unsigned from_target, unsigned to_target, unsigned input_increment,
                                          unsigned output_increment);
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

/* Class 4Ah, GDI rectangle and text: groups A to G. An _END is the first method past its array. */
#define NV4_GDI_COLOR1_A                  0x3fcu
#define NV4_GDI_UNCLIPPED_RECTANGLE_POINT 0x400u /* 32 point and size pairs */
#define NV4_GDI_UNCLIPPED_RECTANGLE_END   0x500u
#define NV4_GDI_CLIP_B_POINT0             0x5f4u
#define NV4_GDI_CLIP_B_POINT1             0x5f8u
#define NV4_GDI_COLOR1_B                  0x5fcu
#define NV4_GDI_CLIPPED_RECTANGLE_POINT_0 0x600u /* 32 pairs of corners */
#define NV4_GDI_CLIPPED_RECTANGLE_END     0x700u
#define NV4_GDI_CLIP_C_POINT0             0x7ecu
#define NV4_GDI_CLIP_C_POINT1             0x7f0u
#define NV4_GDI_COLOR1_C                  0x7f4u
#define NV4_GDI_SIZE_C                    0x7f8u
#define NV4_GDI_POINT_C                   0x7fcu
#define NV4_GDI_MONOCHROME_COLOR1_C       0x800u
#define NV4_GDI_MONOCHROME_COLOR1_C_END   0xa00u
#define NV4_GDI_CLIP_E_POINT0             0xbe4u
#define NV4_GDI_CLIP_E_POINT1             0xbe8u
#define NV4_GDI_COLOR0_E                  0xbecu
#define NV4_GDI_COLOR1_E                  0xbf0u
#define NV4_GDI_SIZE_IN_E                 0xbf4u
#define NV4_GDI_SIZE_OUT_E                0xbf8u
#define NV4_GDI_POINT_E                   0xbfcu
#define NV4_GDI_MONOCHROME_COLOR01_E      0xc00u
#define NV4_GDI_MONOCHROME_COLOR01_E_END  0xe00u
#define NV4_GDI_FONT_F                    0xff0u
#define NV4_GDI_CLIP_F_POINT0             0xff4u
#define NV4_GDI_CLIP_F_POINT1             0xff8u
#define NV4_GDI_COLOR1_F                  0xffcu
#define NV4_GDI_CHARACTER_COLOR1_F        0x1000u
#define NV4_GDI_CHARACTER_COLOR1_F_END    0x1400u
#define NV4_GDI_FONT_G                    0x17f0u
#define NV4_GDI_CLIP_G_POINT0             0x17f4u
#define NV4_GDI_CLIP_G_POINT1             0x17f8u
#define NV4_GDI_COLOR1_G                  0x17fcu
#define NV4_GDI_CHARACTER_COLOR1_G_POINT  0x1800u /* 256 point and index pairs */
#define NV4_GDI_CHARACTER_COLOR1_G_END    0x2000u

/* Class 4Bh, NV3's GDI rectangle and text: groups A to E, D a transparent bitmap with a size drawn. */
#define NV3_GDI_COLOR1_A                  0x3fcu
#define NV3_GDI_UNCLIPPED_RECTANGLE_POINT 0x400u /* 64 point and size pairs */
#define NV3_GDI_UNCLIPPED_RECTANGLE_END   0x600u
#define NV3_GDI_CLIP_POINT0_B             0x7f4u
#define NV3_GDI_CLIP_POINT1_B             0x7f8u
#define NV3_GDI_COLOR1_B                  0x7fcu
#define NV3_GDI_CLIPPED_RECTANGLE_POINT_0 0x800u /* 64 pairs of corners */
#define NV3_GDI_CLIPPED_RECTANGLE_END     0xa00u
#define NV3_GDI_CLIP_C_POINT0             0xbecu
#define NV3_GDI_CLIP_C_POINT1             0xbf0u
#define NV3_GDI_COLOR1_C                  0xbf4u
#define NV3_GDI_SIZE_C                    0xbf8u
#define NV3_GDI_POINT_C                   0xbfcu
#define NV3_GDI_MONOCHROME_COLOR1_C       0xc00u
#define NV3_GDI_MONOCHROME_COLOR1_C_END   0xe00u
#define NV3_GDI_CLIP_D_POINT0             0xfe8u
#define NV3_GDI_CLIP_D_POINT1             0xfecu
#define NV3_GDI_COLOR1_D                  0xff0u
#define NV3_GDI_SIZE_IN_D                 0xff4u
#define NV3_GDI_SIZE_OUT_D                0xff8u
#define NV3_GDI_POINT_D                   0xffcu
#define NV3_GDI_MONOCHROME_COLOR1_D       0x1000u
#define NV3_GDI_MONOCHROME_COLOR1_D_END   0x1200u
#define NV3_GDI_CLIP_E_POINT0             0x13e4u
#define NV3_GDI_CLIP_E_POINT1             0x13e8u
#define NV3_GDI_COLOR0_E                  0x13ecu
#define NV3_GDI_COLOR1_E                  0x13f0u
#define NV3_GDI_SIZE_IN_E                 0x13f4u
#define NV3_GDI_SIZE_OUT_E                0x13f8u
#define NV3_GDI_POINT_E                   0x13fcu
#define NV3_GDI_MONOCHROME_COLOR01_E      0x1400u
#define NV3_GDI_MONOCHROME_COLOR01_E_END  0x1600u

/* Class 39h, memory to memory format. */
#define NV4_M2MF_DMA_BUFFER_IN  0x184u
#define NV4_M2MF_DMA_BUFFER_OUT 0x188u
#define NV4_M2MF_OFFSET_IN      0x30cu
#define NV4_M2MF_OFFSET_OUT     0x310u
#define NV4_M2MF_PITCH_IN       0x314u
#define NV4_M2MF_PITCH_OUT      0x318u
#define NV4_M2MF_LINE_LENGTH_IN 0x31cu
#define NV4_M2MF_LINE_COUNT     0x320u
#define NV4_M2MF_FORMAT         0x324u
#define NV4_M2MF_BUF_NOTIFY     0x328u

/* Class 9Fh, the GeForce2's blit; its other methods are NV3_BLIT_*'s. */
#define NV15_BLIT_UNK010C 0x10cu /* envytools: untested, no effect seen */

/* Classes 38h and 88h, DVD subpicture. */
#define NV4_DVD_DMA_OVERLAY         0x184u
#define NV4_DVD_DMA_IMAGEIN         0x188u
#define NV4_DVD_DMA_IMAGEOUT        0x18cu
#define NV4_DVD_IMAGEOUT_POINT      0x300u
#define NV4_DVD_IMAGEOUT_SIZE       0x304u
#define NV4_DVD_IMAGEOUT_FORMAT     0x308u
#define NV4_DVD_IMAGEOUT_OFFSET     0x30cu
#define NV4_DVD_IMAGEIN_DELTA_DU_DX 0x310u
#define NV4_DVD_IMAGEIN_DELTA_DV_DY 0x314u
#define NV4_DVD_IMAGEIN_SIZE        0x318u
#define NV4_DVD_IMAGEIN_FORMAT      0x31cu
#define NV4_DVD_IMAGEIN_OFFSET      0x320u
#define NV4_DVD_IMAGEIN_POINT       0x324u
#define NV4_DVD_OVERLAY_DELTA_DU_DX 0x328u
#define NV4_DVD_OVERLAY_DELTA_DV_DY 0x32cu
#define NV4_DVD_OVERLAY_SIZE        0x330u
#define NV4_DVD_OVERLAY_FORMAT      0x334u
#define NV4_DVD_OVERLAY_OFFSET      0x338u
#define NV4_DVD_OVERLAY_POINT       0x33cu

/* Scaled image from memory: classes 37h, 77h, 63h and 89h. */
#define NV4_SIFM_CLIP_POINT 0x308u
#define NV4_SIFM_CLIP_SIZE  0x30cu
#define NV4_SIFM_OUT_POINT  0x310u
#define NV4_SIFM_OUT_SIZE   0x314u
#define NV4_SIFM_DU_DX      0x318u
#define NV4_SIFM_DV_DY      0x31cu
#define NV4_SIFM_SIZE       0x400u
#define NV4_SIFM_FORMAT     0x404u
#define NV4_SIFM_OFFSET     0x408u
#define NV4_SIFM_POINT      0x40cu

/* Stretched image from the CPU: classes 36h, 76h and 66h. */
#define NV4_SIFC_SIZE_IN    0x304u
#define NV4_SIFC_DX_DU      0x308u
#define NV4_SIFC_DY_DV      0x30cu
#define NV4_SIFC_CLIP_POINT 0x310u
#define NV4_SIFC_CLIP_SIZE  0x314u
#define NV4_SIFC_POINT12D4  0x318u
#define NV4_SIFC_COLOR      0x400u /* the pixel words from here */

/* Image from the CPU: classes 21h, 61h, 65h and 8Ah, and the indexed 60h and 64h (IIFC), one method switch. */
#define NV4_IFC_POINT         0x304u
#define NV4_IFC_COLOR         0x400u /* the pixel or index words from here, on either */
#define NV4_IIFC_INDEX_FORMAT 0x3ecu
#define NV4_IIFC_LUT_OFFSET   0x3f0u
#define NV4_IIFC_POINT        0x3f4u

/* Class 7Bh, texture from the CPU. */
#define NV10_TFC_POINT           0x304u
#define NV10_TFC_SIZE            0x308u
#define NV10_TFC_CLIP_HORIZONTAL 0x30cu
#define NV10_TFC_CLIP_VERTICAL   0x310u
#define NV10_TFC_COLOR           0x400u /* the texel words from here, in pairs */

#endif
