/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: what the host GPU backend asks of a
 *          graphics API. A device keeps images, and takes uploads,
 *          downloads, clears and draws in the order they come; the GPU
 *          runs them by the next finish, which a download waits for, or
 *          from a start, which does not wait.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_DEVICE_H
#define VIDEO_GFX3D_DEVICE_H

#include <stddef.h>
#include <stdint.h>
#include <86box/gfx3d.h>

#define GFX3D_DEVICE_MAX_SIZE 8192 /* image width and height every device takes */
#define GFX3D_VERTEX_FLOATS   26   /* x y z w, r g b a, specular r g b, fog, each stage's s t w, each stage's texture */

typedef enum gfx3d_image_kind_t {
    GFX3D_IMAGE_COLOR,         /* RGBA, 8 bits a channel; drawn into */
    GFX3D_IMAGE_DEPTH,         /* 32-bit float; drawn into */
    GFX3D_IMAGE_DEPTH_STENCIL, /* 32-bit float depth and an 8-bit stencil; drawn into */
    GFX3D_IMAGE_TEXELS,        /* RGBA, 16-bit unsigned a channel; sampled */
    GFX3D_IMAGE_DESTINATION    /* RGBA, 8 bits a channel; a colour image copied, which a shader blend samples */
} gfx3d_image_kind_t;

typedef struct gfx3d_rect_t {
    int left, top, right, bottom; /* right and bottom exclusive */
} gfx3d_rect_t;

/* Fixed-function state of a draw: gfx3d_compare_t functions, gfx3d_blend_t factors, gfx3d_blend_op_t operations,
   write masks of bit 0 to 3 for red, green, blue and alpha, and the stencil test of gfx3d_state_t with its
   gfx3d_stencil_op_t operations, which only a depth and stencil image takes. Of the constant factors only
   GFX3D_BLEND_CONST_COLOR and GFX3D_BLEND_INV_CONST_COLOR come: they weigh by blend_constant, which a backend sets
   with each draw, as it does stencil_ref. */
typedef struct gfx3d_pipeline_t {
    uint8_t  depth_test, depth_func, depth_write;
    uint8_t  blend, src_color, dst_color, src_alpha, dst_alpha, color_op, alpha_op;
    uint8_t  color_mask, written_mask;
    uint8_t  stencil_test, stencil_func, stencil_ref, stencil_mask, stencil_write_mask;
    uint8_t  stencil_fail, stencil_depth_fail, stencil_pass;
    uint32_t blend_constant; /* ARGB8888; after the 20 bytes before it, so the key has no padding */
} gfx3d_pipeline_t;

/* Whether a draw's blend weighs by its constant. */
static inline int
gfx3d_pipeline_constant(const gfx3d_pipeline_t *p)
{
    const uint8_t f[4] = { p->src_color, p->dst_color, p->src_alpha, p->dst_alpha };

    for (int i = 0; i < 4; i++)
        if ((f[i] == GFX3D_BLEND_CONST_COLOR) || (f[i] == GFX3D_BLEND_INV_CONST_COLOR))
            return p->blend;
    return 0;
}

#define GFX3D_MAX_UNIFORMS 1024 /* bytes of a draw's uniforms */

/* The texture stages a draw samples, at most, as gfx3d_draw.glsl's SH_MAX_TEXTURES; a draw of more is the
   interpreter's. */
#define GFX3D_GPU_TEXTURES 2

/* The destination images a motion-compensation draw reads, at most, as gfx3d_mc.frag's samplers. */
#define GFX3D_MC_SOURCES 8

/* The shaders a draw runs. */
typedef enum gfx3d_program_t {
    GFX3D_PROGRAM_TRIANGLES, /* gfx3d_draw.vert and gfx3d_draw.frag */
    /* gfx3d_mc.vert and gfx3d_mc.frag: blocks of motion compensation, each a rectangle of two triangles whose
       vertices carry the block (gfx3d_mc.vert), into a colour image and its written image, with no depth; their
       uniforms the Mc block of gfx3d_mc.glsl, texture[0] the residuals, 16-bit values four a texel, and source the
       images the blocks read */
    GFX3D_PROGRAM_MC
} gfx3d_program_t;

/* Triangles into a colour image, the image recording what they wrote, and a depth image, with or without a stencil,
   or NULL, all one size. */
typedef struct gfx3d_batch_t {
    gfx3d_program_t  program;
    void            *color, *written, *depth;
    gfx3d_rect_t     clip;
    gfx3d_pipeline_t pipeline;
    const void      *uniforms; /* the Draw block of gfx3d_draw.glsl */
    size_t           uniform_bytes;               /* at most GFX3D_MAX_UNIFORMS */
    void            *texture[GFX3D_GPU_TEXTURES]; /* the texel image each stage samples, or NULL */
    void            *destination;                 /* the destination image a shader blend reads, or NULL */
    void            *source[GFX3D_MC_SOURCES];    /* GFX3D_PROGRAM_MC: the destination images it reads, or NULL */
    const float     *vertices;
    unsigned int     vertex_count;
} gfx3d_batch_t;

typedef struct gfx3d_device_t {
    int y_up; /* clip space y runs from the last row of an image up to its first */
    /* The device on a driver it names, or NULL when the host cannot run it, or with hardware when it rasterizes on
       the host CPU. */
    void *(*open)(const char *driver, int hardware);
    void (*close)(void *dev);
    void *(*image)(void *dev, gfx3d_image_kind_t kind, int width, int height);
    void (*release)(void *dev, void *image);
    /* Pixels row after row, 4 bytes each, 8 for texels, float for depth, and for depth and stencil a float and a
       32-bit word with the stencil in its low byte. Upload takes them at once. */
    void (*upload)(void *dev, void *image, const gfx3d_rect_t *r, const void *pixels);
    void (*download)(void *dev, void *image, const gfx3d_rect_t *r, void *pixels);
    /* Red, green, blue and alpha from 0 to 1, or depth, or depth and stencil. */
    void (*clear)(void *dev, void *image, const gfx3d_rect_t *r, const float value[4]);
    /* A colour image's pixels in r into a destination image's or another colour image's, the corner of r at (x, y). */
    void (*copy)(void *dev, void *color, void *to, const gfx3d_rect_t *r, int x, int y);
    void (*draw)(void *dev, const gfx3d_batch_t *batch);
    /* Runs what the device was given without waiting for it, until the next start or finish; its downloads' pixels are
       written then. 0 when it could not. NULL: no device runs without waiting. */
    int (*start)(void *dev);
    void (*finish)(void *dev);
    /* Whether what start sent has run, so that landing it does not wait. NULL: with start NULL. */
    int (*ran)(void *dev);
    /* Waits for what start sent and writes its downloads' pixels. What the device was given since stays with it.
       NULL: with start NULL. */
    void (*land)(void *dev);
} gfx3d_device_t;

/* Bytes of a pixel of an image as upload and download take it. */
static inline size_t
gfx3d_pixel_bytes(gfx3d_image_kind_t kind)
{
    return ((kind == GFX3D_IMAGE_TEXELS) || (kind == GFX3D_IMAGE_DEPTH_STENCIL)) ? 8 : 4;
}

extern const gfx3d_device_t gfx3d_sdl_gpu_device; /* Vulkan and Metal, by the driver SDL_gpu opens */
extern const gfx3d_device_t gfx3d_gl_device;      /* OpenGL, in a context SDL makes */

#endif /*VIDEO_GFX3D_DEVICE_H*/
