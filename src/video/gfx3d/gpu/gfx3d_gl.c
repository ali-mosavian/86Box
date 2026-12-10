/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the device on OpenGL 4.1, in a context SDL
 *          makes on a hidden window and with the entry points SDL loads.
 *
 *          Every GL call is made in a finish, the context current on
 *          the thread that finishes and released after: the threads that
 *          call a device take turns. An image takes its texture at its
 *          first use, and gives it back at the finish after its release.
 *          Image row 0 is texture row 0, the bottom of clip space.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include "gfx3d_device.h"
#include "gfx3d_queue.h"
#include "gfx3d_sdl.h"
#include "gfx3d_shaders.h"

/* The GL entry points the device calls: return type, name without gl, parameters. */
/* clang-format off */
#define GFX3D_GL_FUNCTIONS(X) \
    X(void, ActiveTexture, (GLenum texture)) \
    X(void, AttachShader, (GLuint program, GLuint shader)) \
    X(void, BindBuffer, (GLenum target, GLuint buffer)) \
    X(void, BindBufferBase, (GLenum target, GLuint index, GLuint buffer)) \
    X(void, BindFramebuffer, (GLenum target, GLuint framebuffer)) \
    X(void, BindTexture, (GLenum target, GLuint texture)) \
    X(void, BindVertexArray, (GLuint array)) \
    X(void, BlendColor, (GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)) \
    X(void, BlendEquationi, (GLuint buf, GLenum mode)) \
    X(void, BlendEquationSeparatei, (GLuint buf, GLenum mode_rgb, GLenum mode_alpha)) \
    X(void, BlendFuncSeparatei, (GLuint buf, GLenum src_rgb, GLenum dst_rgb, GLenum src_alpha, GLenum dst_alpha)) \
    X(void, BufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage)) \
    X(void, ClearBufferfi, (GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil)) \
    X(void, ClearBufferfv, (GLenum buffer, GLint drawbuffer, const GLfloat *value)) \
    X(void, ColorMaski, (GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a)) \
    X(void, CompileShader, (GLuint shader)) \
    X(void, CopyTexSubImage2D, (GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height)) \
    X(GLuint, CreateProgram, (void)) \
    X(GLuint, CreateShader, (GLenum type)) \
    X(void, DeleteBuffers, (GLsizei n, const GLuint *buffers)) \
    X(void, DeleteFramebuffers, (GLsizei n, const GLuint *framebuffers)) \
    X(void, DeleteProgram, (GLuint program)) \
    X(void, DeleteShader, (GLuint shader)) \
    X(void, DeleteTextures, (GLsizei n, const GLuint *textures)) \
    X(void, DeleteVertexArrays, (GLsizei n, const GLuint *arrays)) \
    X(void, DepthFunc, (GLenum func)) \
    X(void, DepthMask, (GLboolean flag)) \
    X(void, Disable, (GLenum cap)) \
    X(void, Disablei, (GLenum cap, GLuint index)) \
    X(void, DrawArrays, (GLenum mode, GLint first, GLsizei count)) \
    X(void, DrawBuffers, (GLsizei n, const GLenum *bufs)) \
    X(void, Enable, (GLenum cap)) \
    X(void, Enablei, (GLenum cap, GLuint index)) \
    X(void, EnableVertexAttribArray, (GLuint index)) \
    X(void, FramebufferTexture2D, (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
    X(void, GenBuffers, (GLsizei n, GLuint * buffers)) \
    X(void, GenFramebuffers, (GLsizei n, GLuint * framebuffers)) \
    X(void, GenTextures, (GLsizei n, GLuint * textures)) \
    X(void, GenVertexArrays, (GLsizei n, GLuint * arrays)) \
    X(void, GetProgramiv, (GLuint program, GLenum pname, GLint * params)) \
    X(const GLubyte *, GetString, (GLenum name)) \
    X(void, GetShaderiv, (GLuint shader, GLenum pname, GLint * params)) \
    X(GLuint, GetUniformBlockIndex, (GLuint program, const GLchar *name)) \
    X(GLint, GetUniformLocation, (GLuint program, const GLchar *name)) \
    X(void, LinkProgram, (GLuint program)) \
    X(void, PixelStorei, (GLenum pname, GLint param)) \
    X(void, ReadBuffer, (GLenum src)) \
    X(void, ReadPixels, (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels)) \
    X(void, Scissor, (GLint x, GLint y, GLsizei width, GLsizei height)) \
    X(void, ShaderSource, (GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length)) \
    X(void, StencilFunc, (GLenum func, GLint ref, GLuint mask)) \
    X(void, StencilMask, (GLuint mask)) \
    X(void, StencilOp, (GLenum fail, GLenum zfail, GLenum zpass)) \
    X(void, TexImage2D, (GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels)) \
    X(void, TexParameteri, (GLenum target, GLenum pname, GLint param)) \
    X(void, TexSubImage2D, (GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels)) \
    X(void, Uniform1i, (GLint location, GLint v0)) \
    X(void, UniformBlockBinding, (GLuint program, GLuint index, GLuint binding)) \
    X(void, UseProgram, (GLuint program)) \
    X(void, VertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer)) \
    X(void, Viewport, (GLint x, GLint y, GLsizei width, GLsizei height))
/* clang-format on */

#define GFX3D_GL_TYPE(ret, name, params) typedef ret(APIENTRY *gl_##name##_t) params;
GFX3D_GL_FUNCTIONS(GFX3D_GL_TYPE)
#undef GFX3D_GL_TYPE

typedef struct gl_api_t {
#define GFX3D_GL_MEMBER(ret, name, params) gl_##name##_t name;
    GFX3D_GL_FUNCTIONS(GFX3D_GL_MEMBER)
#undef GFX3D_GL_MEMBER
} gl_api_t;

typedef struct image_t {
    GLuint             texture; /* 0 until its first use */
    gfx3d_image_kind_t kind;
    int                width, height;
} image_t;

typedef struct gl_t {
    int           started; /* SDL's video */
    SDL_Window   *window;
    SDL_GLContext context;
    gl_api_t      gl;
    GLuint        program, mc_program, framebuffer, read_framebuffer, vertex_array, vertex_buffer, uniform_buffer;
    image_t       no_texture;
    image_t       no_destination;
    int           stencil_attached[2]; /* the draw and the read framebuffer have a stencil */
    int           stencil_test;        /* is enabled */

    gfx3d_queue_t queue;
    GLuint       *released; /* textures to give back at the next finish */
    size_t        nreleased, released_size;
} gl_t;

/* ---- Images ---- */

static void *
gl_image(void *dev, gfx3d_image_kind_t kind, int width, int height)
{
    image_t *im = (image_t *) calloc(1, sizeof(image_t));

    (void) dev;
    if (!im)
        return NULL;
    im->kind   = kind;
    im->width  = width;
    im->height = height;
    return im;
}

static void gl_finish(void *dev);

static void
gl_release(void *dev, void *image)
{
    gl_t    *g  = (gl_t *) dev;
    image_t *im = (image_t *) image;

    if (!im)
        return;
    if (gfx3d_queue_uses(&g->queue, im))
        gl_finish(dev);
    if (im->texture) {
        if (g->nreleased == g->released_size) {
            const size_t size  = g->released_size ? (2 * g->released_size) : 64;
            GLuint      *grown = (GLuint *) realloc(g->released, size * sizeof(GLuint));

            if (grown) {
                g->released      = grown;
                g->released_size = size;
            }
        }
        if (g->nreleased < g->released_size)
            g->released[g->nreleased++] = im->texture;
    }
    free(im);
}

/* The format an image's pixels come and go in. */
static void
pixel_format(const image_t *im, GLenum *format, GLenum *type)
{
    switch (im->kind) {
        case GFX3D_IMAGE_COLOR:
        case GFX3D_IMAGE_DESTINATION:
            *format = GL_RGBA;
            *type   = GL_UNSIGNED_BYTE;
            break;
        case GFX3D_IMAGE_DEPTH:
            *format = GL_DEPTH_COMPONENT;
            *type   = GL_FLOAT;
            break;
        case GFX3D_IMAGE_DEPTH_STENCIL:
            *format = GL_DEPTH_STENCIL;
            *type   = GL_FLOAT_32_UNSIGNED_INT_24_8_REV;
            break;
        default:
            *format = GL_RGBA_INTEGER;
            *type   = GL_UNSIGNED_SHORT;
            break;
    }
}

/* The image's texture, made at its first use. */
static GLuint
texture_of(gl_t *g, image_t *im)
{
    static const GLint internal[] = { [GFX3D_IMAGE_COLOR] = GL_RGBA8, [GFX3D_IMAGE_DEPTH] = GL_DEPTH_COMPONENT32F, [GFX3D_IMAGE_DEPTH_STENCIL] = GL_DEPTH32F_STENCIL8, [GFX3D_IMAGE_TEXELS] = GL_RGBA16UI, [GFX3D_IMAGE_DESTINATION] = GL_RGBA8 };
    GLenum             format;
    GLenum             type;

    if (im->texture)
        return im->texture;
    pixel_format(im, &format, &type);
    g->gl.GenTextures(1, &im->texture);
    g->gl.BindTexture(GL_TEXTURE_2D, im->texture);
    g->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    g->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    g->gl.TexImage2D(GL_TEXTURE_2D, 0, internal[im->kind], im->width, im->height, 0, format, type, NULL);
    return im->texture;
}

/* ---- Operations ---- */

static size_t
rect_bytes(const image_t *im, const gfx3d_rect_t *r)
{
    return (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * gfx3d_pixel_bytes(im->kind);
}

static void
gl_upload(void *dev, void *image, const gfx3d_rect_t *r, const void *pixels)
{
    gfx3d_queue_upload(&((gl_t *) dev)->queue, image, r, pixels, rect_bytes((const image_t *) image, r));
}

static void
gl_download(void *dev, void *image, const gfx3d_rect_t *r, void *pixels)
{
    gfx3d_queue_download(&((gl_t *) dev)->queue, image, r, pixels, rect_bytes((const image_t *) image, r));
}

static void
gl_clear(void *dev, void *image, const gfx3d_rect_t *r, const float value[4])
{
    gfx3d_queue_clear(&((gl_t *) dev)->queue, image, r, value);
}

static void
gl_copy(void *dev, void *color, void *to, const gfx3d_rect_t *r, int x, int y)
{
    gfx3d_queue_copy(&((gl_t *) dev)->queue, color, to, r, x, y);
}

static void
gl_draw(void *dev, const gfx3d_batch_t *batch)
{
    gfx3d_queue_draw(&((gl_t *) dev)->queue, batch);
}

/* ---- Running the queue ---- */

/* Attaches the images to a framebuffer, the colour ones as draw buffers 0 and 1, a depth image with a stencil as
   the stencil too. */
static void
attach(gl_t *g, GLenum target, image_t *color, image_t *written, image_t *depth)
{
    static const GLenum both[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    static const GLenum none    = GL_NONE;
    const int           stencil = depth && (depth->kind == GFX3D_IMAGE_DEPTH_STENCIL);
    int *const          had     = &g->stencil_attached[target == GL_READ_FRAMEBUFFER];

    g->gl.FramebufferTexture2D(target, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color ? texture_of(g, color) : 0, 0);
    g->gl.FramebufferTexture2D(target, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, written ? texture_of(g, written) : 0, 0);
    if (*had && !stencil)
        g->gl.FramebufferTexture2D(target, GL_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    g->gl.FramebufferTexture2D(target, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
                               depth ? texture_of(g, depth) : 0, 0);
    *had = stencil;
    if (target == GL_READ_FRAMEBUFFER)
        g->gl.ReadBuffer(color ? GL_COLOR_ATTACHMENT0 : GL_NONE);
    else
        g->gl.DrawBuffers(written ? 2 : (color ? 1 : 1), written ? both : (color ? both : &none));
}

static void
scissor(gl_t *g, const gfx3d_rect_t *r)
{
    g->gl.Enable(GL_SCISSOR_TEST);
    g->gl.Scissor(r->left, r->top, r->right - r->left, r->bottom - r->top);
}

static void
run_transfer(gl_t *g, const gfx3d_op_t *op)
{
    image_t *im = (image_t *) op->image;
    GLenum   format;
    GLenum   type;

    pixel_format(im, &format, &type);
    if (op->kind == GFX3D_OP_UPLOAD) {
        g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, im));
        g->gl.TexSubImage2D(GL_TEXTURE_2D, 0, op->r.left, op->r.top, op->r.right - op->r.left, op->r.bottom - op->r.top, format, type,
                            g->queue.pixels + op->at);
        return;
    }
    g->gl.BindFramebuffer(GL_READ_FRAMEBUFFER, g->read_framebuffer);
    if (im->kind != GFX3D_IMAGE_COLOR)
        attach(g, GL_READ_FRAMEBUFFER, NULL, NULL, im);
    else
        attach(g, GL_READ_FRAMEBUFFER, im, NULL, NULL);
    g->gl.ReadPixels(op->r.left, op->r.top, op->r.right - op->r.left, op->r.bottom - op->r.top, format, type, op->pixels);
}

static void
run_clear(gl_t *g, const gfx3d_op_t *op)
{
    image_t *im = (image_t *) op->image;

    g->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, g->framebuffer);
    scissor(g, &op->r);
    if (im->kind == GFX3D_IMAGE_DEPTH) {
        attach(g, GL_DRAW_FRAMEBUFFER, NULL, NULL, im);
        g->gl.DepthMask(GL_TRUE);
        g->gl.ClearBufferfv(GL_DEPTH, 0, op->value);
    } else if (im->kind == GFX3D_IMAGE_DEPTH_STENCIL) {
        attach(g, GL_DRAW_FRAMEBUFFER, NULL, NULL, im);
        g->gl.DepthMask(GL_TRUE);
        g->gl.StencilMask(0xff);
        g->gl.ClearBufferfi(GL_DEPTH_STENCIL, 0, op->value[0], (GLint) op->value[1]);
    } else {
        attach(g, GL_DRAW_FRAMEBUFFER, im, NULL, NULL);
        g->gl.ColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        g->gl.ClearBufferfv(GL_COLOR, 0, op->value);
    }
}

/* A colour image's pixels into another image's, read through the read framebuffer. */
static void
run_copy(gl_t *g, const gfx3d_op_t *op)
{
    const gfx3d_rect_t *r = &op->r;

    g->gl.BindFramebuffer(GL_READ_FRAMEBUFFER, g->read_framebuffer);
    attach(g, GL_READ_FRAMEBUFFER, (image_t *) op->image, NULL, NULL);
    g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, (image_t *) op->to));
    g->gl.CopyTexSubImage2D(GL_TEXTURE_2D, 0, op->x, op->y, r->left, r->top, r->right - r->left, r->bottom - r->top);
}

static GLenum
compare_func(unsigned int func)
{
    static const GLenum funcs[] = {
        [GFX3D_CMP_NEVER] = GL_NEVER, [GFX3D_CMP_LESS] = GL_LESS, [GFX3D_CMP_EQUAL] = GL_EQUAL, [GFX3D_CMP_LESS_EQUAL] = GL_LEQUAL, [GFX3D_CMP_GREATER] = GL_GREATER, [GFX3D_CMP_NOT_EQUAL] = GL_NOTEQUAL, [GFX3D_CMP_GREATER_EQUAL] = GL_GEQUAL, [GFX3D_CMP_ALWAYS] = GL_ALWAYS
    };

    return (func < (sizeof(funcs) / sizeof(funcs[0]))) ? funcs[func] : GL_ALWAYS;
}

static GLenum
stencil_op(unsigned int op)
{
    static const GLenum ops[] = {
        [GFX3D_STENCIL_KEEP] = GL_KEEP, [GFX3D_STENCIL_ZERO] = GL_ZERO, [GFX3D_STENCIL_REPLACE] = GL_REPLACE, [GFX3D_STENCIL_INCR_SAT] = GL_INCR, [GFX3D_STENCIL_DECR_SAT] = GL_DECR, [GFX3D_STENCIL_INVERT] = GL_INVERT, [GFX3D_STENCIL_INCR_WRAP] = GL_INCR_WRAP, [GFX3D_STENCIL_DECR_WRAP] = GL_DECR_WRAP
    };

    return (op < (sizeof(ops) / sizeof(ops[0]))) ? ops[op] : GL_KEEP;
}

/* The stencil test of a draw, enabled and disabled only as it changes. */
static void
stencil(gl_t *g, const gfx3d_pipeline_t *p)
{
    if (p->stencil_test != g->stencil_test) {
        if (p->stencil_test)
            g->gl.Enable(GL_STENCIL_TEST);
        else
            g->gl.Disable(GL_STENCIL_TEST);
        g->stencil_test = p->stencil_test;
    }
    if (!p->stencil_test)
        return;
    g->gl.StencilFunc(compare_func(p->stencil_func), p->stencil_ref, p->stencil_mask);
    g->gl.StencilOp(stencil_op(p->stencil_fail), stencil_op(p->stencil_depth_fail), stencil_op(p->stencil_pass));
    g->gl.StencilMask(p->stencil_write_mask);
}

static GLenum
blend_equation(unsigned int op)
{
    static const GLenum equations[] = {
        [GFX3D_BLEND_OP_ADD]              = GL_FUNC_ADD,
        [GFX3D_BLEND_OP_SUBTRACT]         = GL_FUNC_SUBTRACT,
        [GFX3D_BLEND_OP_REVERSE_SUBTRACT] = GL_FUNC_REVERSE_SUBTRACT,
        [GFX3D_BLEND_OP_MIN]              = GL_MIN,
        [GFX3D_BLEND_OP_MAX]              = GL_MAX
    };

    return equations[op];
}

static GLenum
blend_factor(unsigned int f)
{
    static const GLenum factors[] = {
        [GFX3D_BLEND_ZERO]               = GL_ZERO,
        [GFX3D_BLEND_ONE]                = GL_ONE,
        [GFX3D_BLEND_SRC_COLOR]          = GL_SRC_COLOR,
        [GFX3D_BLEND_INV_SRC_COLOR]      = GL_ONE_MINUS_SRC_COLOR,
        [GFX3D_BLEND_SRC_ALPHA]          = GL_SRC_ALPHA,
        [GFX3D_BLEND_INV_SRC_ALPHA]      = GL_ONE_MINUS_SRC_ALPHA,
        [GFX3D_BLEND_DST_ALPHA]          = GL_DST_ALPHA,
        [GFX3D_BLEND_INV_DST_ALPHA]      = GL_ONE_MINUS_DST_ALPHA,
        [GFX3D_BLEND_DST_COLOR]          = GL_DST_COLOR,
        [GFX3D_BLEND_INV_DST_COLOR]      = GL_ONE_MINUS_DST_COLOR,
        [GFX3D_BLEND_SRC_ALPHA_SATURATE] = GL_SRC_ALPHA_SATURATE,
        [GFX3D_BLEND_PREFOG_COLOR]       = GL_ONE, /* never: blended in the shader */
        [GFX3D_BLEND_CONST_COLOR]        = GL_CONSTANT_COLOR,
        [GFX3D_BLEND_INV_CONST_COLOR]    = GL_ONE_MINUS_CONSTANT_COLOR
    };

    return (f < (sizeof(factors) / sizeof(factors[0]))) ? factors[f] : GL_ONE;
}

static void
color_mask(gl_t *g, GLuint buffer, unsigned int mask)
{
    g->gl.ColorMaski(buffer, (mask & 1) != 0, (mask & 2) != 0, (mask & 4) != 0, (mask & 8) != 0);
}

static void
run_draw(gl_t *g, const gfx3d_op_t *op)
{
    const gfx3d_batch_t    *b     = &op->batch;
    const gfx3d_pipeline_t *p     = &b->pipeline;
    const image_t          *color = (const image_t *) b->color;

    g->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, g->framebuffer);
    attach(g, GL_DRAW_FRAMEBUFFER, (image_t *) b->color, (image_t *) b->written, (image_t *) b->depth);
    g->gl.Viewport(0, 0, color->width, color->height);
    scissor(g, &b->clip);
    if (b->depth) {
        g->gl.Enable(GL_DEPTH_TEST);
        g->gl.DepthFunc(compare_func(p->depth_func));
        g->gl.DepthMask(p->depth_write ? GL_TRUE : GL_FALSE);
    } else
        g->gl.Disable(GL_DEPTH_TEST);
    stencil(g, p);
    if (p->blend) {
        g->gl.Enablei(GL_BLEND, 0);
        g->gl.BlendFuncSeparatei(0, blend_factor(p->src_color), blend_factor(p->dst_color), blend_factor(p->src_alpha), blend_factor(p->dst_alpha));
        g->gl.BlendEquationSeparatei(0, blend_equation(p->color_op), blend_equation(p->alpha_op));
        if (gfx3d_pipeline_constant(p))
            g->gl.BlendColor((GLfloat) ((p->blend_constant >> 16) & 0xff) / 255.0f, (GLfloat) ((p->blend_constant >> 8) & 0xff) / 255.0f,
                             (GLfloat) (p->blend_constant & 0xff) / 255.0f, (GLfloat) (p->blend_constant >> 24) / 255.0f);
    } else
        g->gl.Disablei(GL_BLEND, 0);
    g->gl.Disablei(GL_BLEND, 1);
    color_mask(g, 0, p->color_mask);
    color_mask(g, 1, p->written_mask);
    if (b->program == GFX3D_PROGRAM_MC) {
        /* the sources, then the residuals, as create_program set the samplers */
        g->gl.UseProgram(g->mc_program);
        for (int i = 0; i < GFX3D_MC_SOURCES; i++) {
            g->gl.ActiveTexture(GL_TEXTURE0 + i);
            g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, b->source[i] ? (image_t *) b->source[i] : &g->no_destination));
        }
        g->gl.ActiveTexture(GL_TEXTURE0 + GFX3D_MC_SOURCES);
        g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, b->texture[0] ? (image_t *) b->texture[0] : &g->no_texture));
    } else {
        g->gl.UseProgram(g->program);
        for (int i = 0; i < GFX3D_GPU_TEXTURES; i++) {
            g->gl.ActiveTexture(GL_TEXTURE0 + i);
            g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, b->texture[i] ? (image_t *) b->texture[i] : &g->no_texture));
        }
        g->gl.ActiveTexture(GL_TEXTURE0 + GFX3D_GPU_TEXTURES);
        g->gl.BindTexture(GL_TEXTURE_2D, texture_of(g, b->destination ? (image_t *) b->destination : &g->no_destination));
    }
    g->gl.ActiveTexture(GL_TEXTURE0);
    g->gl.BufferData(GL_UNIFORM_BUFFER, (GLsizeiptr) b->uniform_bytes, b->uniforms, GL_STREAM_DRAW);
    g->gl.DrawArrays(GL_TRIANGLES, (GLint) op->at, (GLsizei) b->vertex_count);
}

static void
gl_finish(void *dev)
{
    gl_t                *g = (gl_t *) dev;
    const gfx3d_queue_t *q = &g->queue;

    if (!q->nops && !g->nreleased)
        return;
    if (SDL_GL_MakeCurrent(g->window, g->context)) {
        if (g->nreleased)
            g->gl.DeleteTextures((GLsizei) g->nreleased, g->released);
        g->gl.UseProgram(g->program);
        g->gl.BindVertexArray(g->vertex_array);
        g->gl.BindBuffer(GL_ARRAY_BUFFER, g->vertex_buffer);
        g->gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr) (q->nvertices * sizeof(float)), q->vertices, GL_STREAM_DRAW);
        g->gl.BindBuffer(GL_UNIFORM_BUFFER, g->uniform_buffer);
        for (size_t i = 0; i < q->nops; i++) {
            const gfx3d_op_t *op = &q->ops[i];

            if ((op->kind == GFX3D_OP_UPLOAD) || (op->kind == GFX3D_OP_DOWNLOAD))
                run_transfer(g, op);
            else if (op->kind == GFX3D_OP_CLEAR)
                run_clear(g, op);
            else if (op->kind == GFX3D_OP_COPY)
                run_copy(g, op);
            else
                run_draw(g, op);
        }
        SDL_GL_MakeCurrent(g->window, NULL);
    }
    g->nreleased = 0;
    gfx3d_queue_reset(&g->queue);
}

/* ---- Creation ---- */

static GLuint
compile(gl_t *g, GLenum type, const char *source)
{
    const GLuint shader = g->gl.CreateShader(type);
    GLint        ok     = 0;

    g->gl.ShaderSource(shader, 1, &source, NULL);
    g->gl.CompileShader(shader);
    g->gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        g->gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

/* A program of a vertex and a fragment shader, its uniform block named block at binding 0; 0 when it does not link. */
static GLuint
link_program(gl_t *g, const char *vertex, const char *fragment, const char *block)
{
    const GLuint vert    = compile(g, GL_VERTEX_SHADER, vertex);
    const GLuint frag    = compile(g, GL_FRAGMENT_SHADER, fragment);
    GLuint       program = 0;
    GLint        ok      = 0;

    if (vert && frag) {
        program = g->gl.CreateProgram();
        g->gl.AttachShader(program, vert);
        g->gl.AttachShader(program, frag);
        g->gl.LinkProgram(program);
        g->gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
    }
    if (vert)
        g->gl.DeleteShader(vert);
    if (frag)
        g->gl.DeleteShader(frag);
    if (!ok) {
        if (program)
            g->gl.DeleteProgram(program);
        return 0;
    }
    g->gl.UniformBlockBinding(program, g->gl.GetUniformBlockIndex(program, block), 0);
    return program;
}

static int
create_program(gl_t *g)
{
    char name[16];

    g->program    = link_program(g, gfx3d_draw_vert_glsl, gfx3d_draw_frag_glsl, "Draw");
    g->mc_program = link_program(g, gfx3d_mc_vert_glsl, gfx3d_mc_frag_glsl, "Mc");
    if (!g->program || !g->mc_program)
        return 0;
    g->gl.UseProgram(g->program);
    g->gl.Uniform1i(g->gl.GetUniformLocation(g->program, "u_stage0"), 0);
    g->gl.Uniform1i(g->gl.GetUniformLocation(g->program, "u_stage1"), 1);
    g->gl.Uniform1i(g->gl.GetUniformLocation(g->program, "u_destination"), GFX3D_GPU_TEXTURES);
    g->gl.UseProgram(g->mc_program);
    for (int i = 0; i < GFX3D_MC_SOURCES; i++) {
        snprintf(name, sizeof(name), "u_source%d", i);
        g->gl.Uniform1i(g->gl.GetUniformLocation(g->mc_program, name), i);
    }
    g->gl.Uniform1i(g->gl.GetUniformLocation(g->mc_program, "u_residual"), GFX3D_MC_SOURCES);
    g->gl.UseProgram(g->program);
    return 1;
}

/* The objects every finish uses: the program, the framebuffers, and the vertex layout of the draw shader. */
static int
create_objects(gl_t *g)
{
    /* position, colour, specular and fog, each stage's coordinates, each stage's texture */
    static const GLint floats[7] = { 4, 4, 4, 3, 3, 4, 4 };
    size_t             offset    = 0;

    if (!create_program(g))
        return 0;
    g->gl.GenFramebuffers(1, &g->framebuffer);
    g->gl.GenFramebuffers(1, &g->read_framebuffer);
    g->gl.GenBuffers(1, &g->vertex_buffer);
    g->gl.GenBuffers(1, &g->uniform_buffer);
    g->gl.GenVertexArrays(1, &g->vertex_array);
    g->gl.BindVertexArray(g->vertex_array);
    g->gl.BindBuffer(GL_ARRAY_BUFFER, g->vertex_buffer);
    for (GLuint i = 0; i < 7; i++) {
        g->gl.EnableVertexAttribArray(i);
        g->gl.VertexAttribPointer(i, floats[i], GL_FLOAT, GL_FALSE, GFX3D_VERTEX_FLOATS * sizeof(float), (const void *) offset);
        offset += (size_t) floats[i] * sizeof(float);
    }
    g->gl.BindBufferBase(GL_UNIFORM_BUFFER, 0, g->uniform_buffer);
    for (int b = 0; b < 2; b++)
        g->gl.BlendEquationi((GLuint) b, GL_FUNC_ADD);
    g->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->no_texture.kind       = GFX3D_IMAGE_TEXELS;
    g->no_texture.width      = 1;
    g->no_texture.height     = 1;
    g->no_destination.kind   = GFX3D_IMAGE_DESTINATION;
    g->no_destination.width  = 1;
    g->no_destination.height = 1;
    texture_of(g, &g->no_texture);
    texture_of(g, &g->no_destination);
    return 1;
}

static int
load_api(gl_api_t *gl)
{
#define GFX3D_GL_LOAD(ret, name, params)                                          \
    gl->name = (gl_##name##_t)(void (*)(void)) SDL_GL_GetProcAddress("gl" #name); \
    if (!gl->name)                                                                \
        return 0;
    GFX3D_GL_FUNCTIONS(GFX3D_GL_LOAD)
#undef GFX3D_GL_LOAD
    return 1;
}

static void
gl_close(void *dev)
{
    gl_t *g = (gl_t *) dev;

    gfx3d_queue_reset(&g->queue); /* what was not finished is dropped */
    if (g->context && SDL_GL_MakeCurrent(g->window, g->context)) {
        if (g->nreleased)
            g->gl.DeleteTextures((GLsizei) g->nreleased, g->released);
        if (g->no_texture.texture)
            g->gl.DeleteTextures(1, &g->no_texture.texture);
        if (g->no_destination.texture)
            g->gl.DeleteTextures(1, &g->no_destination.texture);
        if (g->program)
            g->gl.DeleteProgram(g->program);
        if (g->mc_program)
            g->gl.DeleteProgram(g->mc_program);
        if (g->framebuffer)
            g->gl.DeleteFramebuffers(1, &g->framebuffer);
        if (g->read_framebuffer)
            g->gl.DeleteFramebuffers(1, &g->read_framebuffer);
        if (g->vertex_buffer)
            g->gl.DeleteBuffers(1, &g->vertex_buffer);
        if (g->uniform_buffer)
            g->gl.DeleteBuffers(1, &g->uniform_buffer);
        if (g->vertex_array)
            g->gl.DeleteVertexArrays(1, &g->vertex_array);
        SDL_GL_MakeCurrent(g->window, NULL);
    }
    if (g->context)
        SDL_GL_DestroyContext(g->context);
    if (g->window)
        SDL_DestroyWindow(g->window);
    if (g->started)
        gfx3d_sdl_stop();
    gfx3d_queue_free(&g->queue);
    free(g->released);
    free(g);
}

/* The device on the host's OpenGL; with hardware, not where the renderer rasterizes on the CPU, as GL_RENDERER
   names it. */
static void *
gl_open(const char *driver, int hardware)
{
    gl_t *g = (gl_t *) calloc(1, sizeof(gl_t));
    int   ok;

    (void) driver;
    if (!g)
        return NULL;
    g->started = gfx3d_sdl_start();
    if (!g->started) {
        free(g);
        return NULL;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    g->window  = SDL_CreateWindow("gfx3d", 16, 16, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    g->context = g->window ? SDL_GL_CreateContext(g->window) : NULL;
    ok         = g->context && load_api(&g->gl)
        && !(hardware && gfx3d_sdl_cpu_device((const char *) g->gl.GetString(GL_RENDERER))) && create_objects(g);
    if (g->context)
        SDL_GL_MakeCurrent(g->window, NULL);
    if (!ok) {
        gl_close(g);
        return NULL;
    }
    return g;
}

const gfx3d_device_t gfx3d_gl_device = {
    .y_up     = 0,
    .open     = gl_open,
    .close    = gl_close,
    .image    = gl_image,
    .release  = gl_release,
    .upload   = gl_upload,
    .download = gl_download,
    .clear    = gl_clear,
    .copy     = gl_copy,
    .draw     = gl_draw,
    .finish   = gl_finish
};
