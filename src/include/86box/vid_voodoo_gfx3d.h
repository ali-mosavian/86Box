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

/* Scan-out shows the colour buffer at offset: starts putting what was drawn into it into video memory, which the next
   retrace finishes. */
extern void voodoo_gfx3d_show(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset);

/* At a retrace: puts what was drawn into the shown buffer since into video memory as far as the host has it, and
   waits for no host GPU. VOODOO_GFX3D_LANDED when video memory took any of it, VOODOO_GFX3D_BEHIND while it lacks
   some still, which a later retrace brings. */
#define VOODOO_GFX3D_LANDED 1
#define VOODOO_GFX3D_BEHIND 2
extern int voodoo_gfx3d_retrace(voodoo_gfx3d_t *g, const voodoo_t *voodoo);

/* Before the CPU reads or writes [offset, offset + size): puts what was drawn over it into video memory, so that a
   read sees it and a write lands on it. The words of a command FIFO that is on are no pixels: an access to them
   waits for nothing. */
extern void voodoo_gfx3d_cpu_access(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size);

/* After the CPU wrote [offset, offset + size). */
extern void voodoo_gfx3d_cpu_written(voodoo_gfx3d_t *g, const voodoo_t *voodoo, uint32_t offset, uint32_t size);

/* Puts every pixel drawn into video memory, for the CPU to read and change anywhere. */
extern void voodoo_gfx3d_synchronize(voodoo_gfx3d_t *g);

#endif /*VIDEO_VOODOO_GFX3D_H*/
