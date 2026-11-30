/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the device on SDL_gpu, which draws through
 *          Vulkan or Metal.
 *
 *          A finish records the queue into one command buffer: the
 *          vertices of every draw in one copy, then the operations in
 *          order, draws into the same images sharing a render pass. A
 *          clear of part of an image draws a rectangle, SDL_gpu clearing
 *          whole images only.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "gfx3d_device.h"
#include "gfx3d_queue.h"
#include "gfx3d_sdl.h"
#include "gfx3d_shaders.h"

#define SDL_MAX_PIPELINES 64

typedef struct image_t {
    SDL_GPUTexture    *texture;
    gfx3d_image_kind_t kind;
    int                width, height;
} image_t;

typedef struct pipeline_t {
    gfx3d_pipeline_t         key;
    int                      has_depth;
    SDL_GPUGraphicsPipeline *pipeline;
} pipeline_t;

/* A transfer buffer and what it holds. */
typedef struct transfer_t {
    SDL_GPUTransferBuffer *buffer;
    Uint32                 size;
} transfer_t;

typedef struct sdl_gpu_t {
    SDL_GPUDevice           *device;
    SDL_GPUShader           *draw_vert, *draw_frag, *clear_vert, *clear_color_frag, *clear_depth_frag;
    SDL_GPUGraphicsPipeline *clear_color, *clear_depth;
    SDL_GPUSampler          *sampler;
    image_t                 *no_texture;
    pipeline_t               pipelines[SDL_MAX_PIPELINES];
    int                      npipelines;

    int            started; /* SDL's video */
    gfx3d_queue_t  queue;
    SDL_GPUBuffer *vertex_buffer;
    Uint32         vertex_bytes;
    transfer_t     vertex_transfer, upload, download;
} sdl_gpu_t;

/* ---- Shaders and pipelines ---- */

/* A shader of gfx3d_shaders.h by name: its SPIR-V and its MSL. */
#define SHADER_CODE(name) gfx3d_##name##_spv, sizeof(gfx3d_##name##_spv), gfx3d_##name##_msl

static SDL_GPUShader *
shader(sdl_gpu_t *s, const unsigned char *spirv, size_t spirv_size, const char *msl, SDL_GPUShaderStage stage,
       Uint32 samplers)
{
    const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(s->device);
    SDL_GPUShaderCreateInfo   info;

    memset(&info, 0, sizeof(info));
    if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.code       = spirv;
        info.code_size  = spirv_size;
        info.entrypoint = "main";
        info.format     = SDL_GPU_SHADERFORMAT_SPIRV;
    } else if (formats & SDL_GPU_SHADERFORMAT_MSL) {
        info.code       = (const Uint8 *) msl;
        info.code_size  = strlen(msl);
        info.entrypoint = "main0";
        info.format     = SDL_GPU_SHADERFORMAT_MSL;
    } else
        return NULL;
    info.stage               = stage;
    info.num_samplers        = samplers;
    info.num_uniform_buffers = 1;
    return SDL_CreateGPUShader(s->device, &info);
}

static SDL_GPUCompareOp
compare_op(unsigned int func)
{
    static const SDL_GPUCompareOp ops[] = {
        [GFX3D_CMP_NEVER]         = SDL_GPU_COMPAREOP_NEVER,
        [GFX3D_CMP_LESS]          = SDL_GPU_COMPAREOP_LESS,
        [GFX3D_CMP_EQUAL]         = SDL_GPU_COMPAREOP_EQUAL,
        [GFX3D_CMP_LESS_EQUAL]    = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
        [GFX3D_CMP_GREATER]       = SDL_GPU_COMPAREOP_GREATER,
        [GFX3D_CMP_NOT_EQUAL]     = SDL_GPU_COMPAREOP_NOT_EQUAL,
        [GFX3D_CMP_GREATER_EQUAL] = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL,
        [GFX3D_CMP_ALWAYS]        = SDL_GPU_COMPAREOP_ALWAYS
    };

    return (func < (sizeof(ops) / sizeof(ops[0]))) ? ops[func] : SDL_GPU_COMPAREOP_ALWAYS;
}

static SDL_GPUBlendOp
blend_op(unsigned int op)
{
    static const SDL_GPUBlendOp ops[] = {
        [GFX3D_BLEND_OP_ADD]              = SDL_GPU_BLENDOP_ADD,
        [GFX3D_BLEND_OP_SUBTRACT]         = SDL_GPU_BLENDOP_SUBTRACT,
        [GFX3D_BLEND_OP_REVERSE_SUBTRACT] = SDL_GPU_BLENDOP_REVERSE_SUBTRACT,
        [GFX3D_BLEND_OP_MIN]              = SDL_GPU_BLENDOP_MIN,
        [GFX3D_BLEND_OP_MAX]              = SDL_GPU_BLENDOP_MAX
    };

    return ops[op];
}

static SDL_GPUBlendFactor
blend_factor(unsigned int f)
{
    static const SDL_GPUBlendFactor factors[] = {
        [GFX3D_BLEND_ZERO]               = SDL_GPU_BLENDFACTOR_ZERO,
        [GFX3D_BLEND_ONE]                = SDL_GPU_BLENDFACTOR_ONE,
        [GFX3D_BLEND_SRC_COLOR]          = SDL_GPU_BLENDFACTOR_SRC_COLOR,
        [GFX3D_BLEND_INV_SRC_COLOR]      = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
        [GFX3D_BLEND_SRC_ALPHA]          = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
        [GFX3D_BLEND_INV_SRC_ALPHA]      = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        [GFX3D_BLEND_DST_ALPHA]          = SDL_GPU_BLENDFACTOR_DST_ALPHA,
        [GFX3D_BLEND_INV_DST_ALPHA]      = SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
        [GFX3D_BLEND_DST_COLOR]          = SDL_GPU_BLENDFACTOR_DST_COLOR,
        [GFX3D_BLEND_INV_DST_COLOR]      = SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR,
        [GFX3D_BLEND_SRC_ALPHA_SATURATE] = SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE
    };

    return (f < (sizeof(factors) / sizeof(factors[0]))) ? factors[f] : SDL_GPU_BLENDFACTOR_ONE;
}

static SDL_GPUColorComponentFlags
components(unsigned int mask)
{
    return ((mask & 1) ? SDL_GPU_COLORCOMPONENT_R : 0) | ((mask & 2) ? SDL_GPU_COLORCOMPONENT_G : 0)
        | ((mask & 4) ? SDL_GPU_COLORCOMPONENT_B : 0) | ((mask & 8) ? SDL_GPU_COLORCOMPONENT_A : 0);
}

/* A pipeline into ncolors colour images and, where depth tests, a depth image; with the draw shader's vertex input,
   or none. */
static SDL_GPUGraphicsPipeline *
pipeline(sdl_gpu_t *s, SDL_GPUShader *vert, SDL_GPUShader *frag, const SDL_GPUColorTargetDescription *colors,
         Uint32 ncolors, const SDL_GPUDepthStencilState *depth, int vertex_input)
{
    /* position, colour, specular and fog, each stage's coordinates, each stage's texture */
    static const Uint32               floats[7] = { 3, 4, 4, 3, 3, 4, 4 };
    SDL_GPUVertexBufferDescription    buffer;
    SDL_GPUVertexAttribute            attributes[7];
    SDL_GPUGraphicsPipelineCreateInfo info;
    Uint32                            offset = 0;

    memset(&info, 0, sizeof(info));
    if (vertex_input) {
        memset(&buffer, 0, sizeof(buffer));
        buffer.pitch      = GFX3D_VERTEX_FLOATS * sizeof(float);
        buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        for (Uint32 i = 0; i < 7; i++) {
            attributes[i].location    = i;
            attributes[i].buffer_slot = 0;
            attributes[i].format      = (floats[i] == 3) ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3 : SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
            attributes[i].offset      = offset;
            offset += floats[i] * (Uint32) sizeof(float);
        }
        info.vertex_input_state.vertex_buffer_descriptions = &buffer;
        info.vertex_input_state.num_vertex_buffers         = 1;
        info.vertex_input_state.vertex_attributes          = attributes;
        info.vertex_input_state.num_vertex_attributes      = 7;
    }
    info.vertex_shader                         = vert;
    info.fragment_shader                       = frag;
    info.primitive_type                        = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode            = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode            = SDL_GPU_CULLMODE_NONE;
    info.depth_stencil_state                   = *depth;
    info.target_info.color_target_descriptions = colors;
    info.target_info.num_color_targets         = ncolors;
    info.target_info.has_depth_stencil_target  = depth->enable_depth_test;
    info.target_info.depth_stencil_format      = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    return SDL_CreateGPUGraphicsPipeline(s->device, &info);
}

static SDL_GPUGraphicsPipeline *
draw_pipeline(sdl_gpu_t *s, const gfx3d_pipeline_t *key, int has_depth)
{
    SDL_GPUColorTargetDescription colors[2];
    SDL_GPUDepthStencilState      depth;
    pipeline_t                   *p;

    for (int i = 0; i < s->npipelines; i++)
        if ((s->pipelines[i].has_depth == has_depth) && !memcmp(&s->pipelines[i].key, key, sizeof(gfx3d_pipeline_t)))
            return s->pipelines[i].pipeline;
    if (s->npipelines == SDL_MAX_PIPELINES) {
        for (int i = 0; i < s->npipelines; i++)
            SDL_ReleaseGPUGraphicsPipeline(s->device, s->pipelines[i].pipeline);
        s->npipelines = 0;
    }
    memset(colors, 0, sizeof(colors));
    colors[0].format                              = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    colors[0].blend_state.enable_blend            = key->blend;
    colors[0].blend_state.src_color_blendfactor   = blend_factor(key->src_color);
    colors[0].blend_state.dst_color_blendfactor   = blend_factor(key->dst_color);
    colors[0].blend_state.color_blend_op          = blend_op(key->color_op);
    colors[0].blend_state.src_alpha_blendfactor   = blend_factor(key->src_alpha);
    colors[0].blend_state.dst_alpha_blendfactor   = blend_factor(key->dst_alpha);
    colors[0].blend_state.alpha_blend_op          = blend_op(key->alpha_op);
    colors[0].blend_state.color_write_mask        = components(key->color_mask);
    colors[0].blend_state.enable_color_write_mask = true;
    colors[1].format                              = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    colors[1].blend_state.color_write_mask        = components(key->written_mask);
    colors[1].blend_state.enable_color_write_mask = true;
    memset(&depth, 0, sizeof(depth));
    depth.enable_depth_test  = has_depth;
    depth.enable_depth_write = has_depth && key->depth_write;
    depth.compare_op         = has_depth ? compare_op(key->depth_func) : SDL_GPU_COMPAREOP_ALWAYS;
    p                        = &s->pipelines[s->npipelines];
    p->key                   = *key;
    p->has_depth             = has_depth;
    p->pipeline              = pipeline(s, s->draw_vert, s->draw_frag, colors, 2, &depth, 1);
    if (!p->pipeline)
        return NULL;
    s->npipelines++;
    return p->pipeline;
}

/* ---- Images ---- */

static void *
sdl_image(void *dev, gfx3d_image_kind_t kind, int width, int height)
{
    sdl_gpu_t               *s  = (sdl_gpu_t *) dev;
    image_t                 *im = (image_t *) calloc(1, sizeof(image_t));
    SDL_GPUTextureCreateInfo info;

    if (!im)
        return NULL;
    memset(&info, 0, sizeof(info));
    info.type                 = SDL_GPU_TEXTURETYPE_2D;
    info.width                = (Uint32) width;
    info.height               = (Uint32) height;
    info.layer_count_or_depth = 1;
    info.num_levels           = 1;
    switch (kind) {
        case GFX3D_IMAGE_COLOR:
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage  = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            break;
        case GFX3D_IMAGE_DEPTH:
            info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
            info.usage  = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
            break;
        default:
            info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT;
            info.usage  = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            break;
    }
    im->texture = SDL_CreateGPUTexture(s->device, &info);
    im->kind    = kind;
    im->width   = width;
    im->height  = height;
    if (!im->texture) {
        free(im);
        return NULL;
    }
    return im;
}

static void sdl_finish(void *dev);

static void
sdl_release(void *dev, void *image)
{
    sdl_gpu_t *s  = (sdl_gpu_t *) dev;
    image_t   *im = (image_t *) image;

    if (!im)
        return;
    if (gfx3d_queue_uses(&s->queue, im))
        sdl_finish(dev);
    SDL_ReleaseGPUTexture(s->device, im->texture);
    free(im);
}

/* ---- Operations ---- */

static size_t
rect_bytes(const image_t *im, const gfx3d_rect_t *r)
{
    return (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * ((im->kind == GFX3D_IMAGE_TEXELS) ? 8 : 4);
}

static void
sdl_upload(void *dev, void *image, const gfx3d_rect_t *r, const void *pixels)
{
    sdl_gpu_t *s = (sdl_gpu_t *) dev;

    gfx3d_queue_upload(&s->queue, image, r, pixels, rect_bytes((const image_t *) image, r));
}

static void
sdl_download(void *dev, void *image, const gfx3d_rect_t *r, void *pixels)
{
    sdl_gpu_t *s = (sdl_gpu_t *) dev;

    gfx3d_queue_download(&s->queue, image, r, pixels, rect_bytes((const image_t *) image, r));
}

static void
sdl_clear(void *dev, void *image, const gfx3d_rect_t *r, const float value[4])
{
    gfx3d_queue_clear(&((sdl_gpu_t *) dev)->queue, image, r, value);
}

static void
sdl_draw(void *dev, const gfx3d_batch_t *batch)
{
    gfx3d_queue_draw(&((sdl_gpu_t *) dev)->queue, batch);
}

/* ---- Recording ---- */

typedef struct pass_t {
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass      *copy;
    SDL_GPURenderPass    *render;
    const gfx3d_batch_t  *targets; /* of the draw the render pass was begun for */
} pass_t;

static void
end_passes(pass_t *p)
{
    if (p->copy)
        SDL_EndGPUCopyPass(p->copy);
    if (p->render)
        SDL_EndGPURenderPass(p->render);
    p->copy    = NULL;
    p->render  = NULL;
    p->targets = NULL;
}

static SDL_GPUCopyPass *
copy_pass(pass_t *p)
{
    if (!p->copy) {
        end_passes(p);
        p->copy = SDL_BeginGPUCopyPass(p->cmd);
    }
    return p->copy;
}

static SDL_GPURenderPass *
render_pass(pass_t *p, image_t *color, image_t *written, image_t *depth)
{
    SDL_GPUColorTargetInfo        colors[2];
    SDL_GPUDepthStencilTargetInfo depth_target;
    image_t *const                targets[2] = { color, written };
    Uint32                        ncolors    = 0;

    end_passes(p);
    memset(colors, 0, sizeof(colors));
    for (int i = 0; i < 2; i++)
        if (targets[i]) {
            colors[ncolors].texture    = targets[i]->texture;
            colors[ncolors].load_op    = SDL_GPU_LOADOP_LOAD;
            colors[ncolors++].store_op = SDL_GPU_STOREOP_STORE;
        }
    memset(&depth_target, 0, sizeof(depth_target));
    if (depth) {
        depth_target.texture          = depth->texture;
        depth_target.load_op          = SDL_GPU_LOADOP_LOAD;
        depth_target.store_op         = SDL_GPU_STOREOP_STORE;
        depth_target.stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE;
        depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    }
    p->render = SDL_BeginGPURenderPass(p->cmd, colors, ncolors, depth ? &depth_target : NULL);
    return p->render;
}

static void
viewport_of(SDL_GPURenderPass *pass, const image_t *im, const gfx3d_rect_t *clip)
{
    SDL_GPUViewport viewport;
    SDL_Rect        scissor;

    memset(&viewport, 0, sizeof(viewport));
    viewport.w         = (float) im->width;
    viewport.h         = (float) im->height;
    viewport.max_depth = 1.0f;
    SDL_SetGPUViewport(pass, &viewport);
    scissor.x = clip->left;
    scissor.y = clip->top;
    scissor.w = clip->right - clip->left;
    scissor.h = clip->bottom - clip->top;
    SDL_SetGPUScissor(pass, &scissor);
}

static void
record_transfer(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    const image_t             *im = (const image_t *) op->image;
    SDL_GPUTextureTransferInfo transfer;
    SDL_GPUTextureRegion       region;

    memset(&transfer, 0, sizeof(transfer));
    transfer.transfer_buffer = (op->kind == GFX3D_OP_UPLOAD) ? s->upload.buffer : s->download.buffer;
    transfer.offset          = (Uint32) op->at;
    transfer.pixels_per_row  = (Uint32) (op->r.right - op->r.left);
    transfer.rows_per_layer  = (Uint32) (op->r.bottom - op->r.top);
    memset(&region, 0, sizeof(region));
    region.texture = im->texture;
    region.x       = (Uint32) op->r.left;
    region.y       = (Uint32) op->r.top;
    region.w       = transfer.pixels_per_row;
    region.h       = transfer.rows_per_layer;
    region.d       = 1;
    if (op->kind == GFX3D_OP_UPLOAD)
        SDL_UploadToGPUTexture(copy_pass(p), &transfer, &region, false);
    else
        SDL_DownloadFromGPUTexture(copy_pass(p), &region, &transfer);
}

/* The clear shaders take the rectangle in clip space and the value, std140. */
typedef struct clear_t {
    float rect[4];
    float value[4];
} clear_t;

static void
record_clear(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    image_t           *im    = (image_t *) op->image;
    const int          depth = im->kind == GFX3D_IMAGE_DEPTH;
    SDL_GPURenderPass *pass  = depth ? render_pass(p, NULL, NULL, im) : render_pass(p, im, NULL, NULL);
    clear_t            c;

    if (!pass)
        return;
    /* y_up: the first row at the top of clip space */
    c.rect[0] = 2.0f * (float) op->r.left / (float) im->width - 1.0f;
    c.rect[1] = 1.0f - 2.0f * (float) op->r.top / (float) im->height;
    c.rect[2] = 2.0f * (float) op->r.right / (float) im->width - 1.0f;
    c.rect[3] = 1.0f - 2.0f * (float) op->r.bottom / (float) im->height;
    memcpy(c.value, op->value, sizeof(c.value));
    SDL_BindGPUGraphicsPipeline(pass, depth ? s->clear_depth : s->clear_color);
    viewport_of(pass, im, &op->r);
    SDL_PushGPUVertexUniformData(p->cmd, 0, &c, sizeof(c));
    SDL_PushGPUFragmentUniformData(p->cmd, 0, &c, sizeof(c));
    SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
    end_passes(p); /* the next clear may be of another image */
}

static void
record_draw(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    const gfx3d_batch_t         *b    = &op->batch;
    SDL_GPUGraphicsPipeline     *pipe = draw_pipeline(s, &b->pipeline, b->depth != NULL);
    SDL_GPUTextureSamplerBinding textures[GFX3D_MAX_TEXTURES];
    SDL_GPUBufferBinding         vertices;

    if (!pipe)
        return;
    if (!p->render || !p->targets || (p->targets->color != b->color) || (p->targets->written != b->written) || (p->targets->depth != b->depth)) {
        if (!render_pass(p, (image_t *) b->color, (image_t *) b->written, (image_t *) b->depth))
            return;
        p->targets = b;
    }
    SDL_BindGPUGraphicsPipeline(p->render, pipe);
    viewport_of(p->render, (const image_t *) b->color, &b->clip);
    for (int i = 0; i < GFX3D_MAX_TEXTURES; i++) {
        textures[i].texture = b->texture[i] ? ((const image_t *) b->texture[i])->texture : s->no_texture->texture;
        textures[i].sampler = s->sampler;
    }
    SDL_BindGPUFragmentSamplers(p->render, 0, textures, GFX3D_MAX_TEXTURES);
    vertices.buffer = s->vertex_buffer;
    vertices.offset = 0;
    SDL_BindGPUVertexBuffers(p->render, 0, &vertices, 1);
    SDL_PushGPUVertexUniformData(p->cmd, 0, b->uniforms, (Uint32) b->uniform_bytes);
    SDL_PushGPUFragmentUniformData(p->cmd, 0, b->uniforms, (Uint32) b->uniform_bytes);
    SDL_DrawGPUPrimitives(p->render, b->vertex_count, 1, (Uint32) op->at, 0);
}

/* A transfer buffer of at least size bytes; 0 when there is none. */
static int
transfer_of(sdl_gpu_t *s, transfer_t *t, size_t size, SDL_GPUTransferBufferUsage usage)
{
    SDL_GPUTransferBufferCreateInfo info;

    if (size <= t->size)
        return 1;
    SDL_ReleaseGPUTransferBuffer(s->device, t->buffer);
    memset(&info, 0, sizeof(info));
    info.usage = usage;
    info.size  = (Uint32) (2 * size);
    t->buffer  = SDL_CreateGPUTransferBuffer(s->device, &info);
    t->size    = t->buffer ? info.size : 0;
    return t->buffer != NULL;
}

/* Copies bytes into a transfer buffer at its start. */
static int
fill_transfer(sdl_gpu_t *s, transfer_t *t, const void *bytes, size_t size)
{
    void *to;

    if (!transfer_of(s, t, size, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD))
        return 0;
    to = SDL_MapGPUTransferBuffer(s->device, t->buffer, true);
    if (!to)
        return 0;
    memcpy(to, bytes, size);
    SDL_UnmapGPUTransferBuffer(s->device, t->buffer);
    return 1;
}

/* Puts the vertices of every draw into the vertex buffer and the pixels of every upload into the upload buffer. */
static int
stage(sdl_gpu_t *s, pass_t *p)
{
    const gfx3d_queue_t          *q     = &s->queue;
    const size_t                  bytes = q->nvertices * sizeof(float);
    SDL_GPUBufferCreateInfo       info;
    SDL_GPUTransferBufferLocation from;
    SDL_GPUBufferRegion           to;

    if ((q->npixels && !fill_transfer(s, &s->upload, q->pixels, q->npixels))
        || (q->downloads && !transfer_of(s, &s->download, q->downloads, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD)))
        return 0;
    if (!bytes)
        return 1;
    if (bytes > s->vertex_bytes) {
        SDL_ReleaseGPUBuffer(s->device, s->vertex_buffer);
        memset(&info, 0, sizeof(info));
        info.usage       = SDL_GPU_BUFFERUSAGE_VERTEX;
        info.size        = (Uint32) (2 * bytes);
        s->vertex_buffer = SDL_CreateGPUBuffer(s->device, &info);
        s->vertex_bytes  = s->vertex_buffer ? info.size : 0;
        if (!s->vertex_buffer)
            return 0;
    }
    if (!fill_transfer(s, &s->vertex_transfer, q->vertices, bytes))
        return 0;
    from.transfer_buffer = s->vertex_transfer.buffer;
    from.offset          = 0;
    to.buffer            = s->vertex_buffer;
    to.offset            = 0;
    to.size              = (Uint32) bytes;
    SDL_UploadToGPUBuffer(copy_pass(p), &from, &to, false);
    return 1;
}

static void
land_downloads(sdl_gpu_t *s)
{
    const gfx3d_queue_t *q = &s->queue;
    const uint8_t       *from;

    if (!q->downloads)
        return;
    from = (const uint8_t *) SDL_MapGPUTransferBuffer(s->device, s->download.buffer, false);
    if (!from)
        return;
    for (size_t i = 0; i < q->nops; i++)
        if (q->ops[i].kind == GFX3D_OP_DOWNLOAD)
            memcpy(q->ops[i].pixels, from + q->ops[i].at, q->ops[i].bytes);
    SDL_UnmapGPUTransferBuffer(s->device, s->download.buffer);
}

static void
sdl_finish(void *dev)
{
    sdl_gpu_t    *s = (sdl_gpu_t *) dev;
    pass_t        p;
    SDL_GPUFence *fence;

    if (!s->queue.nops)
        return;
    memset(&p, 0, sizeof(p));
    p.cmd = SDL_AcquireGPUCommandBuffer(s->device);
    if (p.cmd && stage(s, &p)) {
        for (size_t i = 0; i < s->queue.nops; i++) {
            const gfx3d_op_t *op = &s->queue.ops[i];

            if ((op->kind == GFX3D_OP_UPLOAD) || (op->kind == GFX3D_OP_DOWNLOAD))
                record_transfer(s, &p, op);
            else if (op->kind == GFX3D_OP_CLEAR)
                record_clear(s, &p, op);
            else
                record_draw(s, &p, op);
        }
        end_passes(&p);
        fence = SDL_SubmitGPUCommandBufferAndAcquireFence(p.cmd);
        if (fence) {
            SDL_WaitForGPUFences(s->device, true, &fence, 1);
            SDL_ReleaseGPUFence(s->device, fence);
            land_downloads(s);
        }
    } else if (p.cmd) {
        end_passes(&p);
        SDL_CancelGPUCommandBuffer(p.cmd);
    }
    gfx3d_queue_reset(&s->queue);
}

/* ---- Creation ---- */

static void
sdl_close(void *dev)
{
    sdl_gpu_t *s = (sdl_gpu_t *) dev;

    if (s->device) {
        gfx3d_queue_reset(&s->queue); /* what was not finished is dropped */
        SDL_WaitForGPUIdle(s->device);
        for (int i = 0; i < s->npipelines; i++)
            SDL_ReleaseGPUGraphicsPipeline(s->device, s->pipelines[i].pipeline);
        sdl_release(s, s->no_texture);
        SDL_ReleaseGPUGraphicsPipeline(s->device, s->clear_color);
        SDL_ReleaseGPUGraphicsPipeline(s->device, s->clear_depth);
        SDL_ReleaseGPUShader(s->device, s->draw_vert);
        SDL_ReleaseGPUShader(s->device, s->draw_frag);
        SDL_ReleaseGPUShader(s->device, s->clear_vert);
        SDL_ReleaseGPUShader(s->device, s->clear_color_frag);
        SDL_ReleaseGPUShader(s->device, s->clear_depth_frag);
        SDL_ReleaseGPUSampler(s->device, s->sampler);
        SDL_ReleaseGPUBuffer(s->device, s->vertex_buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->vertex_transfer.buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->upload.buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->download.buffer);
        SDL_DestroyGPUDevice(s->device);
    }
    if (s->started)
        gfx3d_sdl_stop();
    gfx3d_queue_free(&s->queue);
    free(s);
}

static int
create_objects(sdl_gpu_t *s)
{
    static const uint16_t         zero[4] = { 0, 0, 0, 0 };
    static const gfx3d_rect_t     one     = { 0, 0, 1, 1 };
    SDL_GPUColorTargetDescription color;
    SDL_GPUDepthStencilState      depth;
    SDL_GPUSamplerCreateInfo      sampler;

    s->draw_vert        = shader(s, SHADER_CODE(draw_vert), SDL_GPU_SHADERSTAGE_VERTEX, 0);
    s->draw_frag        = shader(s, SHADER_CODE(draw_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, GFX3D_MAX_TEXTURES);
    s->clear_vert       = shader(s, SHADER_CODE(clear_vert), SDL_GPU_SHADERSTAGE_VERTEX, 0);
    s->clear_color_frag = shader(s, SHADER_CODE(clear_color_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 0);
    s->clear_depth_frag = shader(s, SHADER_CODE(clear_depth_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 0);
    if (!s->draw_vert || !s->draw_frag || !s->clear_vert || !s->clear_color_frag || !s->clear_depth_frag)
        return 0;

    memset(&color, 0, sizeof(color));
    color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    memset(&depth, 0, sizeof(depth));
    depth.compare_op         = SDL_GPU_COMPAREOP_ALWAYS;
    s->clear_color           = pipeline(s, s->clear_vert, s->clear_color_frag, &color, 1, &depth, 0);
    depth.enable_depth_test  = true;
    depth.enable_depth_write = true;
    s->clear_depth           = pipeline(s, s->clear_vert, s->clear_depth_frag, NULL, 0, &depth, 0);

    memset(&sampler, 0, sizeof(sampler));
    sampler.min_filter     = SDL_GPU_FILTER_NEAREST;
    sampler.mag_filter     = SDL_GPU_FILTER_NEAREST;
    sampler.mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    s->sampler             = SDL_CreateGPUSampler(s->device, &sampler);
    s->no_texture          = (image_t *) sdl_image(s, GFX3D_IMAGE_TEXELS, 1, 1);
    if (!s->clear_color || !s->clear_depth || !s->sampler || !s->no_texture)
        return 0;
    sdl_upload(s, s->no_texture, &one, zero);
    sdl_finish(s);
    return 1;
}

static void *
sdl_open(const char *driver)
{
    sdl_gpu_t *s = (sdl_gpu_t *) calloc(1, sizeof(sdl_gpu_t));

    if (!s)
        return NULL;
    s->started = gfx3d_sdl_start();
    if (s->started)
        s->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, driver);
    if (!s->device || !create_objects(s)) {
        sdl_close(s);
        return NULL;
    }
    return s;
}

const gfx3d_device_t gfx3d_sdl_gpu_device = {
    .y_up     = 1,
    .open     = sdl_open,
    .close    = sdl_close,
    .image    = sdl_image,
    .release  = sdl_release,
    .upload   = sdl_upload,
    .download = sdl_download,
    .clear    = sdl_clear,
    .draw     = sdl_draw,
    .finish   = sdl_finish
};
