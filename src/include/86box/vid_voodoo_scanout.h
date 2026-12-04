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

#endif /*VIDEO_VOODOO_SCANOUT_H*/
