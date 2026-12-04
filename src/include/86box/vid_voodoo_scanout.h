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

#endif /*VIDEO_VOODOO_SCANOUT_H*/
