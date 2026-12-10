/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: what scan-out shows, through the
 *          triangle pipeline's scanout composite.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_SCANOUT_H
#define VIDEO_VOODOO_SCANOUT_H

/* Takes the CLUT the board's clutData registers hold: each channel of each of its 33 entries interpolated over the 8
   values from it to the next, into clutData256 and the ramp scan-out shows the front buffer through. */
void voodoo_scanout_clut(voodoo_t *voodoo);

/* Row line of the board's front buffer as the display shows it: width pixels of RGB565, each channel widened by
   zero low bits and through the board's CLUT, into p. An address wraps at the end of video memory. Of an SLI pair the
   board that shows the row is the display's, which gives the width. */
void voodoo_scanout_line(const voodoo_t *voodoo, int line, int width, uint32_t *p);

/* The row as voodoo_scanout_line reads it, but not through the CLUT: width pixels of XRGB8888 into out, for the
   emulator's own screen filter to work on. */
void voodoo_scanout_texels(const voodoo_t *voodoo, int line, int width, uint32_t *out);

/* Pixels such a filter made, width of them as interleaved 24-bit blue, green and red, through the board's CLUT into p. */
void voodoo_scanout_filtered(const voodoo_t *voodoo, const uint8_t *rgb, int width, uint32_t *p);

/* A row of a Banshee's or a Voodoo 3's hardware cursor: 64 pixels, the row's 16 bytes in video memory 64 bits of
   plane 0 then 64 of plane 1, each byte's bit 7 first. In Windows mode plane 0 is an AND and plane 1 an XOR bit: AND 0
   shows colors[XOR], AND 1 keeps the pixel or inverts it. In X11 mode plane 0 is a mask: set, the pixel shows
   colors[plane 1]; clear, it stays. */
typedef struct voodoo_cursor_row_t {
    uint32_t addr;
    int      x; /* the screen column of its first pixel */
    int      x11;
    uint32_t colors[2];
} voodoo_cursor_row_t;

/* Composes a cursor row over line, whose columns left to right - 1 are the screen's, line[0] its column 0. */
void voodoo_scanout_cursor(const voodoo_t *voodoo, const voodoo_cursor_row_t *row, uint32_t *line, int left, int right);

/* A Banshee's or a Voodoo 3's desktop, as vidProcCfg and the desktop's registers set it, at its row row. */
typedef struct voodoo_desktop_t {
    int             format; /* vidProcCfg's desktop pixel format: 0 8 bpp, 1 RGB565, 2 RGB888, 3 32 bpp */
    uint32_t        addr;
    uint32_t        pitch; /* bytes from a row to the next, or tiled from a band of 32 rows to the next */
    int             tiled; /* in tiles of 128 bytes by 32 rows */
    int             row;
    const uint32_t *clut; /* 8 bpp an index into it, the others each channel through it as a gamma ramp, RGB565's
                             widened by zero low bits; NULL: bypassed, 8 bpp a grey and RGB565 widened as 86Box's
                             video_16to32 */
} voodoo_desktop_t;

/* Composes the desktop's row, width pixels from screen column 0, over line, whose columns left to right - 1 are the
   screen's, line[0] its column 0. An address wraps at the end of video memory. */
void voodoo_scanout_desktop(const voodoo_t *voodoo, const voodoo_desktop_t *desktop, int width, uint32_t *line, int left, int right);

/* YUV to RGB as the Banshee's and the Voodoo 3's blits and overlay convert it: ITU-R BT.601 over the whole of 0 to
   255, in 8 fraction bits (359, 88, 183 and 453 of 256). */
struct gfx3d_yuv_matrix_t;
extern const struct gfx3d_yuv_matrix_t voodoo_yuv;

/* A row of a Banshee's or a Voodoo 3's video overlay, as vidProcCfg and the overlay's registers set it. Its pixels
   start at screen column x, width of them, from source row src_y and columns 0 on, both in 12.20, the column a
   pixel's dudx on. */
typedef struct voodoo_overlay_t {
    uint32_t        addr;
    uint32_t        pitch;  /* bytes from a row to the next, or tiled from a band of 32 rows to the next */
    int             tiled;  /* in tiles of 128 bytes by 32 rows */
    int             format; /* vidProcCfg's overlay pixel format: 1 or 7 RGB565, 5 YUYV, 6 UYVY */
    const uint32_t *clut;   /* each channel through it as a gamma ramp: RGB565's widened by zero low bits, YUV's
                               after its matrix; NULL: bypassed */
    int             x;
    int             width;
    uint32_t        src_y;
    uint32_t        dudx;
    int             filter_x; /* bilinear along x, and along y */
    int             filter_y;
    /* the chroma key: the overlay shows where the desktop's pixel, as its format holds it, lies in key_min to
       key_max, each channel apart, or with key_invert where it does not; the desktop at its row at this screen line */
    int              key;
    int              key_invert;
    uint32_t         key_min;
    uint32_t         key_max;
    voodoo_desktop_t desktop;
} voodoo_overlay_t;

/* Whether the overlay's format is one it shows. */
int voodoo_scanout_overlay_shows(const voodoo_overlay_t *overlay);

/* Composes an overlay row over line, whose columns left to right - 1 are the screen's, line[0] its column 0. */
void voodoo_scanout_overlay(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, uint32_t *line, int left, int right);

/* The overlay's source row (src_y >> 20) + rows_on, count texels from column 0 one a pixel, unfiltered, into out as
   XRGB8888: for a filter of the emulator's own to work on. */
void voodoo_scanout_overlay_texels(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, int rows_on, uint32_t *out, int count);

/* Composes pixels, the overlay's row as such a filter made it, XRGB8888 one a screen pixel, over line through the
   overlay's chroma key. */
void voodoo_scanout_overlay_pixels(const voodoo_t *voodoo, const voodoo_overlay_t *overlay, const uint32_t *pixels, uint32_t *line, int left,
                                   int right);

#endif /*VIDEO_VOODOO_SCANOUT_H*/
