/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: triangles drawn through the triangle
 *          pipeline, and so on a host GPU.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_GFX3D_H
#define VIDEO_VOODOO_GFX3D_H

typedef struct voodoo_gfx3d_t voodoo_gfx3d_t;

/* The host GPU renderer the config asks for, on the first of Metal or Vulkan, then OpenGL, that starts; NULL when it
   asks for none or none starts. */
extern voodoo_gfx3d_t *voodoo_gfx3d_open_host(voodoo_t *voodoo);

/* backend by its gfx3d name; one that fails to open falls back to software. NULL when out of memory. */
extern voodoo_gfx3d_t *voodoo_gfx3d_open(voodoo_t *voodoo, const char *backend);
extern void            voodoo_gfx3d_close(voodoo_gfx3d_t *g);
extern const char     *voodoo_gfx3d_backend(const voodoo_gfx3d_t *g);

/* The renderer it draws through, for what gfx3d.h tells of it. */
struct gfx3d_renderer_t;
extern struct gfx3d_renderer_t *voodoo_gfx3d_renderer(voodoo_gfx3d_t *g);

/* Draws the triangle that voodoo_triangle() would. */
extern void voodoo_gfx3d_triangle(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params);

/* Fills as voodoo_fastfill() does. */
extern void voodoo_gfx3d_fastfill(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_params_t *params);

/* A pixel a linear frame buffer write puts through the pixel pipeline: its column and its row from the top of the
   buffer lfbMode writes, the colour and alpha written, as ARGB8888, and the depth, each zaColor's where the format
   written carries none. */
typedef struct voodoo_gfx3d_lfb_t {
    int      x, y;
    uint32_t color;
    uint16_t depth;
} voodoo_gfx3d_lfb_t;

/* Puts it through gfx3d's pixel pipeline into video memory, which holds every pixel drawn before it
   (voodoo_wait_for_video_memory). The stipple is the caller's. */
extern void voodoo_gfx3d_lfb_pixel(voodoo_gfx3d_t *g, const voodoo_t *voodoo, const voodoo_gfx3d_lfb_t *lfb);

/* Scan-out shows the colour buffer at offset from the next retrace: starts putting what was drawn into it into video
   memory, which that retrace finishes. At VOODOO_GFX3D_NOTHING it shows no buffer a swap names, as a Banshee does
   with its overlay off. */
#define VOODOO_GFX3D_NOTHING 0xffffffffu
extern void voodoo_gfx3d_show(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset);

/* Scan-out shows [offset, offset + bytes) too, as a Banshee shows its desktop, whatever is drawn or copied into it
   and whichever buffer a flip makes it; none at 0 bytes. */
extern void voodoo_gfx3d_scan_out(voodoo_gfx3d_t *g, uint32_t offset, uint32_t bytes);

/* At a retrace: puts what was drawn into the shown buffer since into video memory, waiting for it, since the guest
   takes the swap that shows it as done from here on; and what the desktop's bytes lack as far as the host has it,
   without waiting. VOODOO_GFX3D_LANDED when video memory took any of it, with VOODOO_GFX3D_DESKTOP when the desktop's
   bytes did; VOODOO_GFX3D_BEHIND while the desktop lacks some still, which a later retrace brings. */
#define VOODOO_GFX3D_LANDED  1
#define VOODOO_GFX3D_BEHIND  2
#define VOODOO_GFX3D_DESKTOP 4
extern int voodoo_gfx3d_retrace(voodoo_gfx3d_t *g, const voodoo_t *voodoo);

/* A rectangle of 16-bit pixels copied from one buffer of video memory into another, as the 2D engine's
   screen-to-screen blit copies it with SRCCOPY, left to right and top to bottom, without keys. */
typedef struct voodoo_gfx3d_copy_t {
    uint32_t src_offset, dst_offset;
    int      src_pitch, dst_pitch; /* bytes */
    int      src_tiled, dst_tiled;
    int      src_x, src_y, dst_x, dst_y, width, height;    /* pixels */
    int      clip_left, clip_top, clip_right, clip_bottom; /* of the destination; right and bottom exclusive */
} voodoo_gfx3d_copy_t;

/* Copies it after what was drawn before. A host GPU that holds the source's drawing copies there and waits for
   nothing: a retrace brings the pixels that scan-out shows. 1 when video memory holds the copy on return, 0 while the
   renderer does. */
extern int voodoo_gfx3d_copy(voodoo_gfx3d_t *g, const voodoo_gfx3d_copy_t *copy);

/* Draws a blit of a 2D engine into the board's video memory: through the renderer, after what it drew before, or at
   once on a board without one. 1 when video memory holds the pixels on return, 0 while the renderer does: a retrace
   brings those that scan-out shows. */
struct gfx3d_blit_t;
extern int voodoo_gfx3d_blit(voodoo_t *voodoo, const struct gfx3d_blit_t *op);

/* Draws a line of a blit as voodoo_gfx3d_blit() draws a blit, by gfx3d_blit_line(), which reads none of the blit's
   rectangles: they bound the line here, for the rows a retrace brings. The pattern stays as it was. */
struct gfx3d_line_walk_t;
struct gfx3d_line_pattern_t;
extern int voodoo_gfx3d_blit_line(voodoo_t *voodoo, const struct gfx3d_blit_t *op, const struct gfx3d_line_walk_t *walk,
                                  const struct gfx3d_line_pattern_t *pattern);

/* A blit's rectangle of count pixels along a row from x and of rows along a column from y, each way by its
   direction, 1 or -1. */
struct gfx3d_blit_rect_t;
extern void voodoo_gfx3d_rect(struct gfx3d_blit_rect_t *r, int x, int x_dir, int count, int y, int y_dir, int rows);

/* Before the CPU reads or writes [offset, offset + size): puts what was drawn over it into video memory, so that a
   read sees it and a write lands on it. The words of a command FIFO that is on are no pixels: an access to them
   waits for nothing. */
extern void voodoo_gfx3d_cpu_access(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size);

/* After the CPU wrote [offset, offset + size). */
extern void voodoo_gfx3d_cpu_written(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size);

/* Puts every pixel drawn into video memory, for the CPU to read and change anywhere. */
extern void voodoo_gfx3d_synchronize(voodoo_gfx3d_t *g);

#endif /*VIDEO_VOODOO_GFX3D_H*/
