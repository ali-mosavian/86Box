/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the SDL the devices draw through.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_SDL_H
#define VIDEO_GFX3D_SDL_H

/* Starts SDL's video, which SDL_gpu devices and OpenGL contexts need: on the host's display, or offscreen where it
   has none. 0 when neither starts; each start takes a stop. */
extern int  gfx3d_sdl_start(void);
extern void gfx3d_sdl_stop(void);

#endif /*VIDEO_GFX3D_SDL_H*/
