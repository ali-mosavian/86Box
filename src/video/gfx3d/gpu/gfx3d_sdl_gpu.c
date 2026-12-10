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
 *          No copy reaches a depth and stencil image, whose copies SDL_gpu
 *          makes of both aspects at once: an upload goes through a texture
 *          of its pixels, drawn in as the depth with the stencil zeroed
 *          and then each stencil bit where it is set; a download reads the
 *          depth back by sampling it, and each stencil bit by a draw that
 *          adds the bit where an equal test on it passes.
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
#define SDL_DEPTH_STENCIL SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT
/* SDL_gpu binds a buffer right after an image in the same device memory, heedless of bufferImageGranularity: the
   buffer begins in the page the image ends in, and drawing into the image writes there (pages of 1 KiB on NVIDIA,
   where an 8 by 8 depth and stencil image overwrote the first vertex of a renderer's first draw). The vertices keep
   this far from either end of the vertex buffer, the most the limit may be. */
#define SDL_VERTEX_GUARD 131072

typedef struct image_t {
    SDL_GPUTexture    *texture;
    gfx3d_image_kind_t kind;
    int                width, height;
} image_t;

typedef struct pipeline_t {
    gfx3d_pipeline_t         key; /* its stencil reference 0, which is set per draw */
    SDL_GPUTextureFormat     depth_format;
    SDL_GPUGraphicsPipeline *pipeline;
} pipeline_t;

/* A texture of the device's own that grows as it is asked to. */
typedef struct scratch_t {
    SDL_GPUTexture *texture;
    int             width, height;
} scratch_t;

/* What moves depth and stencil into and out of a depth and stencil image, made at the first one. */
typedef struct stencil_t {
    int                      ready;
    SDL_GPUShader           *upload_frag, *download_frag;
    SDL_GPUGraphicsPipeline *clear;       /* the depth and the stencil */
    SDL_GPUGraphicsPipeline *depth_up;    /* the depth, its stencil zeroed */
    SDL_GPUGraphicsPipeline *bit_up[8];   /* sets a stencil bit */
    SDL_GPUGraphicsPipeline *depth_down;  /* the depth's bits into an R32 image */
    SDL_GPUGraphicsPipeline *bit_down[8]; /* adds a stencil bit into an R8 image where it is set */
    scratch_t                pixels, depth, bits;
} stencil_t;

/* A transfer buffer and what it holds. */
typedef struct transfer_t {
    SDL_GPUTransferBuffer *buffer;
    Uint32                 size;
} transfer_t;

/* What a start sent to run, its downloads landing when its fence is waited for; none in flight with a NULL fence. */
typedef struct sent_t {
    gfx3d_queue_t queue;
    transfer_t    download;
    SDL_GPUFence *fence;
} sent_t;

typedef struct sdl_gpu_t {
    SDL_GPUDevice           *device;
    SDL_GPUShader           *draw_vert, *draw_frag, *clear_vert, *clear_color_frag, *clear_depth_frag, *mc_vert, *mc_frag;
    SDL_GPUGraphicsPipeline *clear_color, *clear_depth, *mc;
    SDL_GPUSampler          *sampler;
    image_t                 *no_texture;
    image_t                 *no_destination;
    pipeline_t               pipelines[SDL_MAX_PIPELINES];
    int                      npipelines;
    stencil_t                stencil;

    int            started; /* SDL's video */
    gfx3d_queue_t  queue;
    SDL_GPUBuffer *vertex_buffer;
    Uint32         vertex_bytes;
    transfer_t     vertex_transfer, upload, download;
    sent_t         sent;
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

static SDL_GPUStencilOp
stencil_op(unsigned int op)
{
    static const SDL_GPUStencilOp ops[] = {
        [GFX3D_STENCIL_KEEP]      = SDL_GPU_STENCILOP_KEEP,
        [GFX3D_STENCIL_ZERO]      = SDL_GPU_STENCILOP_ZERO,
        [GFX3D_STENCIL_REPLACE]   = SDL_GPU_STENCILOP_REPLACE,
        [GFX3D_STENCIL_INCR_SAT]  = SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP,
        [GFX3D_STENCIL_DECR_SAT]  = SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP,
        [GFX3D_STENCIL_INVERT]    = SDL_GPU_STENCILOP_INVERT,
        [GFX3D_STENCIL_INCR_WRAP] = SDL_GPU_STENCILOP_INCREMENT_AND_WRAP,
        [GFX3D_STENCIL_DECR_WRAP] = SDL_GPU_STENCILOP_DECREMENT_AND_WRAP
    };

    return (op < (sizeof(ops) / sizeof(ops[0]))) ? ops[op] : SDL_GPU_STENCILOP_KEEP;
}

/* A stencil test, the same for both faces. */
static void
stencil_state(SDL_GPUDepthStencilState *depth, SDL_GPUCompareOp func, SDL_GPUStencilOp fail, SDL_GPUStencilOp depth_fail,
              SDL_GPUStencilOp pass, Uint8 compare_mask, Uint8 write_mask)
{
    depth->enable_stencil_test               = true;
    depth->front_stencil_state.compare_op    = func;
    depth->front_stencil_state.fail_op       = fail;
    depth->front_stencil_state.depth_fail_op = depth_fail;
    depth->front_stencil_state.pass_op       = pass;
    depth->back_stencil_state                = depth->front_stencil_state;
    depth->compare_mask                      = compare_mask;
    depth->write_mask                        = write_mask;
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
        [GFX3D_BLEND_SRC_ALPHA_SATURATE] = SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE,
        [GFX3D_BLEND_PREFOG_COLOR]       = SDL_GPU_BLENDFACTOR_ONE, /* never: blended in the shader */
        [GFX3D_BLEND_CONST_COLOR]        = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR,
        [GFX3D_BLEND_INV_CONST_COLOR]    = SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR
    };

    return (f < (sizeof(factors) / sizeof(factors[0]))) ? factors[f] : SDL_GPU_BLENDFACTOR_ONE;
}

/* An ARGB8888 blend constant as the device takes it. */
static SDL_FColor
constant_of(uint32_t c)
{
    const SDL_FColor f = { (float) ((c >> 16) & 0xff) / 255.0f, (float) ((c >> 8) & 0xff) / 255.0f, (float) (c & 0xff) / 255.0f,
                           (float) (c >> 24) / 255.0f };

    return f;
}

static SDL_GPUColorComponentFlags
components(unsigned int mask)
{
    return ((mask & 1) ? SDL_GPU_COLORCOMPONENT_R : 0) | ((mask & 2) ? SDL_GPU_COLORCOMPONENT_G : 0)
        | ((mask & 4) ? SDL_GPU_COLORCOMPONENT_B : 0) | ((mask & 8) ? SDL_GPU_COLORCOMPONENT_A : 0);
}

/* A pipeline into ncolors colour images and a depth image of depth_format, or none when it is invalid; with the
   draw shader's vertex input, or none. */
static SDL_GPUGraphicsPipeline *
pipeline(sdl_gpu_t *s, SDL_GPUShader *vert, SDL_GPUShader *frag, const SDL_GPUColorTargetDescription *colors,
         Uint32 ncolors, const SDL_GPUDepthStencilState *depth, SDL_GPUTextureFormat depth_format, int vertex_input)
{
    /* position, colour, specular and fog, each stage's coordinates, each stage's texture */
    static const Uint32               floats[7] = { 4, 4, 4, 3, 3, 4, 4 };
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
    info.target_info.has_depth_stencil_target  = depth_format != SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.depth_stencil_format      = depth_format;
    return SDL_CreateGPUGraphicsPipeline(s->device, &info);
}

/* The format of a draw's depth image, or invalid without one. */
static SDL_GPUTextureFormat
depth_format(const image_t *depth)
{
    if (!depth)
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    return (depth->kind == GFX3D_IMAGE_DEPTH_STENCIL) ? SDL_DEPTH_STENCIL : SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
}

static SDL_GPUGraphicsPipeline *
draw_pipeline(sdl_gpu_t *s, const gfx3d_pipeline_t *state, SDL_GPUTextureFormat format)
{
    const int                     has_depth = format != SDL_GPU_TEXTUREFORMAT_INVALID;
    gfx3d_pipeline_t              key       = *state;
    SDL_GPUColorTargetDescription colors[2];
    SDL_GPUDepthStencilState      depth;
    pipeline_t                   *p;

    key.stencil_ref    = 0;
    key.blend_constant = 0;
    for (int i = 0; i < s->npipelines; i++)
        if ((s->pipelines[i].depth_format == format) && !memcmp(&s->pipelines[i].key, &key, sizeof(gfx3d_pipeline_t)))
            return s->pipelines[i].pipeline;
    if (s->npipelines == SDL_MAX_PIPELINES) {
        for (int i = 0; i < s->npipelines; i++)
            SDL_ReleaseGPUGraphicsPipeline(s->device, s->pipelines[i].pipeline);
        s->npipelines = 0;
    }
    memset(colors, 0, sizeof(colors));
    colors[0].format                              = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    colors[0].blend_state.enable_blend            = key.blend;
    colors[0].blend_state.src_color_blendfactor   = blend_factor(key.src_color);
    colors[0].blend_state.dst_color_blendfactor   = blend_factor(key.dst_color);
    colors[0].blend_state.color_blend_op          = blend_op(key.color_op);
    colors[0].blend_state.src_alpha_blendfactor   = blend_factor(key.src_alpha);
    colors[0].blend_state.dst_alpha_blendfactor   = blend_factor(key.dst_alpha);
    colors[0].blend_state.alpha_blend_op          = blend_op(key.alpha_op);
    colors[0].blend_state.color_write_mask        = components(key.color_mask);
    colors[0].blend_state.enable_color_write_mask = true;
    colors[1].format                              = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    colors[1].blend_state.color_write_mask        = components(key.written_mask);
    colors[1].blend_state.enable_color_write_mask = true;
    memset(&depth, 0, sizeof(depth));
    depth.enable_depth_test  = has_depth;
    depth.enable_depth_write = has_depth && key.depth_write;
    depth.compare_op         = has_depth ? compare_op(key.depth_func) : SDL_GPU_COMPAREOP_ALWAYS;
    if (key.stencil_test)
        stencil_state(&depth, compare_op(key.stencil_func), stencil_op(key.stencil_fail), stencil_op(key.stencil_depth_fail),
                      stencil_op(key.stencil_pass), key.stencil_mask, key.stencil_write_mask);
    p               = &s->pipelines[s->npipelines];
    p->key          = key;
    p->depth_format = format;
    p->pipeline     = pipeline(s, s->draw_vert, s->draw_frag, colors, 2, &depth, format, 1);
    if (!p->pipeline)
        return NULL;
    s->npipelines++;
    return p->pipeline;
}

/* Makes what moves depth and stencil into and out of a depth and stencil image; 0 when the device has none. */
static int
stencil_ready(sdl_gpu_t *s)
{
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    stencil_t                     *t     = &s->stencil;
    SDL_GPUColorTargetDescription  color;
    SDL_GPUDepthStencilState       depth;
    int                            made;

    if (t->ready)
        return t->ready > 0;
    t->ready = -1;
    if (!SDL_GPUTextureSupportsFormat(s->device, SDL_DEPTH_STENCIL, SDL_GPU_TEXTURETYPE_2D, usage))
        return 0;
    t->upload_frag   = shader(s, SHADER_CODE(ds_upload_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    t->download_frag = shader(s, SHADER_CODE(ds_download_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    if (!t->upload_frag || !t->download_frag)
        return 0;

    /* the depth as it comes and the stencil the reference: a clear's, or 0 under an upload's depth */
    memset(&depth, 0, sizeof(depth));
    depth.enable_depth_test  = true;
    depth.enable_depth_write = true;
    depth.compare_op         = SDL_GPU_COMPAREOP_ALWAYS;
    stencil_state(&depth, SDL_GPU_COMPAREOP_ALWAYS, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_REPLACE, 0xff, 0xff);
    t->clear    = pipeline(s, s->clear_vert, s->clear_depth_frag, NULL, 0, &depth, SDL_DEPTH_STENCIL, 0);
    t->depth_up = pipeline(s, s->clear_vert, t->upload_frag, NULL, 0, &depth, SDL_DEPTH_STENCIL, 0);
    made        = t->clear && t->depth_up;

    /* the bit set where the upload's stencil has it, the depth left as it is */
    depth.enable_depth_test  = false;
    depth.enable_depth_write = false;
    for (int b = 0; b < 8; b++) {
        stencil_state(&depth, SDL_GPU_COMPAREOP_ALWAYS, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_REPLACE, 0xff, (Uint8) (1u << b));
        t->bit_up[b] = pipeline(s, s->clear_vert, t->upload_frag, NULL, 0, &depth, SDL_DEPTH_STENCIL, 0);
        made         = made && t->bit_up[b];
    }

    memset(&color, 0, sizeof(color));
    memset(&depth, 0, sizeof(depth));
    color.format     = SDL_GPU_TEXTUREFORMAT_R32_UINT;
    depth.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
    t->depth_down    = pipeline(s, s->clear_vert, t->download_frag, &color, 1, &depth, SDL_GPU_TEXTUREFORMAT_INVALID, 0);
    made             = made && t->depth_down;

    /* the bit's weight added where the stencil has it: an equal test of the bit against a reference of every bit */
    color.format                            = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    color.blend_state.enable_blend          = true;
    color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    color.blend_state.color_blend_op        = SDL_GPU_BLENDOP_ADD;
    color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    color.blend_state.alpha_blend_op        = SDL_GPU_BLENDOP_ADD;
    for (int b = 0; b < 8; b++) {
        stencil_state(&depth, SDL_GPU_COMPAREOP_EQUAL, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, (Uint8) (1u << b), 0);
        t->bit_down[b] = pipeline(s, s->clear_vert, s->clear_color_frag, &color, 1, &depth, SDL_DEPTH_STENCIL, 0);
        made           = made && t->bit_down[b];
    }
    t->ready = made ? 1 : -1;
    return made;
}

static void
release_stencil(sdl_gpu_t *s)
{
    stencil_t                     *t       = &s->stencil;
    SDL_GPUGraphicsPipeline *const pipes[] = { t->clear, t->depth_up, t->depth_down };
    scratch_t *const               held[]  = { &t->pixels, &t->depth, &t->bits };

    for (size_t i = 0; i < (sizeof(pipes) / sizeof(pipes[0])); i++)
        if (pipes[i])
            SDL_ReleaseGPUGraphicsPipeline(s->device, pipes[i]);
    for (int b = 0; b < 8; b++) {
        if (t->bit_up[b])
            SDL_ReleaseGPUGraphicsPipeline(s->device, t->bit_up[b]);
        if (t->bit_down[b])
            SDL_ReleaseGPUGraphicsPipeline(s->device, t->bit_down[b]);
    }
    for (size_t i = 0; i < (sizeof(held) / sizeof(held[0])); i++)
        if (held[i]->texture)
            SDL_ReleaseGPUTexture(s->device, held[i]->texture);
    if (t->upload_frag)
        SDL_ReleaseGPUShader(s->device, t->upload_frag);
    if (t->download_frag)
        SDL_ReleaseGPUShader(s->device, t->download_frag);
    memset(t, 0, sizeof(stencil_t));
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
        case GFX3D_IMAGE_DESTINATION:
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage  = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            break;
        case GFX3D_IMAGE_DEPTH_STENCIL:
            if (!stencil_ready(s)) {
                free(im);
                return NULL;
            }
            info.format = SDL_DEPTH_STENCIL;
            info.usage  = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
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
    if (gfx3d_queue_uses(&s->queue, im) || gfx3d_queue_uses(&s->sent.queue, im))
        sdl_finish(dev);
    SDL_ReleaseGPUTexture(s->device, im->texture);
    free(im);
}

/* ---- Operations ---- */

static size_t
rect_bytes(const image_t *im, const gfx3d_rect_t *r)
{
    return (size_t) (r->right - r->left) * (size_t) (r->bottom - r->top) * gfx3d_pixel_bytes(im->kind);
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
sdl_copy(void *dev, void *color, void *to, const gfx3d_rect_t *r, int x, int y)
{
    gfx3d_queue_copy(&((sdl_gpu_t *) dev)->queue, color, to, r, x, y);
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
        const int stencil = depth->kind == GFX3D_IMAGE_DEPTH_STENCIL;

        depth_target.texture          = depth->texture;
        depth_target.load_op          = SDL_GPU_LOADOP_LOAD;
        depth_target.store_op         = SDL_GPU_STOREOP_STORE;
        depth_target.stencil_load_op  = stencil ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
        depth_target.stencil_store_op = stencil ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
    }
    p->render = SDL_BeginGPURenderPass(p->cmd, colors, ncolors, depth ? &depth_target : NULL);
    return p->render;
}

/* The viewport of an image width by height, and the clip rectangle. */
static void
viewport_of(SDL_GPURenderPass *pass, int width, int height, const gfx3d_rect_t *clip)
{
    SDL_GPUViewport viewport;
    SDL_Rect        scissor;

    memset(&viewport, 0, sizeof(viewport));
    viewport.w         = (float) width;
    viewport.h         = (float) height;
    viewport.max_depth = 1.0f;
    SDL_SetGPUViewport(pass, &viewport);
    scissor.x = clip->left;
    scissor.y = clip->top;
    scissor.w = clip->right - clip->left;
    scissor.h = clip->bottom - clip->top;
    SDL_SetGPUScissor(pass, &scissor);
}

/* A texture of the device's own at least width by height; NULL when there is none. */
static SDL_GPUTexture *
scratch_of(sdl_gpu_t *s, scratch_t *t, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, int width, int height)
{
    SDL_GPUTextureCreateInfo info;

    if (t->texture && (width <= t->width) && (height <= t->height))
        return t->texture;
    if (t->texture)
        SDL_ReleaseGPUTexture(s->device, t->texture); /* once the commands that use it are done */
    memset(&info, 0, sizeof(info));
    info.type                 = SDL_GPU_TEXTURETYPE_2D;
    info.format               = format;
    info.usage                = usage;
    info.width                = (Uint32) ((width > t->width) ? width : t->width);
    info.height               = (Uint32) ((height > t->height) ? height : t->height);
    info.layer_count_or_depth = 1;
    info.num_levels           = 1;
    t->texture                = SDL_CreateGPUTexture(s->device, &info);
    t->width                  = t->texture ? (int) info.width : 0;
    t->height                 = t->texture ? (int) info.height : 0;
    return t->texture;
}

/* A copy of a rectangle's pixels between a transfer buffer, from offset, and a texture, from x, y. */
static void
copy_region(const gfx3d_rect_t *r, SDL_GPUTransferBuffer *buffer, size_t offset, SDL_GPUTexture *texture, int x, int y,
            SDL_GPUTextureTransferInfo *transfer, SDL_GPUTextureRegion *region)
{
    memset(transfer, 0, sizeof(*transfer));
    transfer->transfer_buffer = buffer;
    transfer->offset          = (Uint32) offset;
    transfer->pixels_per_row  = (Uint32) (r->right - r->left);
    transfer->rows_per_layer  = (Uint32) (r->bottom - r->top);
    memset(region, 0, sizeof(*region));
    region->texture = texture;
    region->x       = (Uint32) x;
    region->y       = (Uint32) y;
    region->w       = transfer->pixels_per_row;
    region->h       = transfer->rows_per_layer;
    region->d       = 1;
}

/* The clear shaders take the rectangle in clip space and the value, std140. */
typedef struct clear_t {
    float rect[4];
    float value[4];
} clear_t;

/* A rectangle of an image width by height in clip space; y_up: the first row at the top. */
static void
clip_rect(const gfx3d_rect_t *r, int width, int height, float rect[4])
{
    rect[0] = 2.0f * (float) r->left / (float) width - 1.0f;
    rect[1] = 1.0f - 2.0f * (float) r->top / (float) height;
    rect[2] = 2.0f * (float) r->right / (float) width - 1.0f;
    rect[3] = 1.0f - 2.0f * (float) r->bottom / (float) height;
}

/* The clear shaders' rectangle, drawn by the pipeline. */
static void
rect_draw(pass_t *p, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipe, const clear_t *c)
{
    SDL_BindGPUGraphicsPipeline(pass, pipe);
    SDL_PushGPUVertexUniformData(p->cmd, 0, c, sizeof(clear_t));
    SDL_PushGPUFragmentUniformData(p->cmd, 0, c, sizeof(clear_t));
    SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
}

/* An upload into a depth and stencil image: its pixels into a texture, drawn in as the depth with the stencil zeroed,
   then as each stencil bit where it is set. */
static void
record_depth_stencil_upload(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    stencil_t                   *t      = &s->stencil;
    image_t                     *im     = (image_t *) op->image;
    SDL_GPUTexture              *pixels = scratch_of(s, &t->pixels, SDL_GPU_TEXTUREFORMAT_R32G32_UINT, SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                                     op->r.right - op->r.left, op->r.bottom - op->r.top);
    SDL_GPUTextureTransferInfo   transfer;
    SDL_GPUTextureRegion         region;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPURenderPass           *pass;
    clear_t                      c;

    if (!pixels)
        return;
    copy_region(&op->r, s->upload.buffer, op->at, pixels, 0, 0, &transfer, &region);
    SDL_UploadToGPUTexture(copy_pass(p), &transfer, &region, false);
    pass = render_pass(p, NULL, NULL, im);
    if (!pass)
        return;
    clip_rect(&op->r, im->width, im->height, c.rect);
    c.value[0] = (float) op->r.left;
    c.value[1] = (float) op->r.top;
    c.value[2] = -1.0f;
    c.value[3] = 0.0f;
    viewport_of(pass, im->width, im->height, &op->r);
    binding.texture = pixels;
    binding.sampler = s->sampler;
    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
    SDL_SetGPUStencilReference(pass, 0);
    rect_draw(p, pass, t->depth_up, &c);
    SDL_SetGPUStencilReference(pass, 0xff);
    for (int b = 0; b < 8; b++) {
        c.value[2] = (float) b;
        rect_draw(p, pass, t->bit_up[b], &c);
    }
    end_passes(p);
}

/* A download from a depth and stencil image, into the download buffer as the depth's bits of each pixel and then
   each pixel's stencil byte: the depth sampled into a texture from its first pixel, and each stencil bit's weight
   added into one of the image's size where an equal test of the bit passes. */
static void
record_depth_stencil_download(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    stencil_t                    *t      = &s->stencil;
    image_t                      *im     = (image_t *) op->image;
    const int                     width  = op->r.right - op->r.left;
    const int                     height = op->r.bottom - op->r.top;
    const gfx3d_rect_t            first  = { 0, 0, width, height };
    SDL_GPUTexture               *depth  = scratch_of(s, &t->depth, SDL_GPU_TEXTUREFORMAT_R32_UINT, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);
    SDL_GPUTexture               *bits   = scratch_of(s, &t->bits, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, im->width, im->height);
    SDL_GPUColorTargetInfo        target;
    SDL_GPUDepthStencilTargetInfo depth_stencil;
    SDL_GPUTextureSamplerBinding  binding;
    SDL_GPUTextureTransferInfo    transfer;
    SDL_GPUTextureRegion          region;
    clear_t                       c;

    if (!depth || !bits)
        return;
    end_passes(p);
    memset(&target, 0, sizeof(target));
    target.texture  = depth;
    target.load_op  = SDL_GPU_LOADOP_DONT_CARE;
    target.store_op = SDL_GPU_STOREOP_STORE;
    p->render       = SDL_BeginGPURenderPass(p->cmd, &target, 1, NULL);
    if (!p->render)
        return;
    clip_rect(&first, t->depth.width, t->depth.height, c.rect);
    c.value[0] = (float) op->r.left;
    c.value[1] = (float) op->r.top;
    c.value[2] = c.value[3] = 0.0f;
    viewport_of(p->render, t->depth.width, t->depth.height, &first);
    binding.texture = im->texture;
    binding.sampler = s->sampler;
    SDL_BindGPUFragmentSamplers(p->render, 0, &binding, 1);
    rect_draw(p, p->render, t->depth_down, &c);
    end_passes(p);

    target.texture = bits;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    memset(&depth_stencil, 0, sizeof(depth_stencil));
    depth_stencil.texture          = im->texture;
    depth_stencil.load_op          = SDL_GPU_LOADOP_LOAD;
    depth_stencil.store_op         = SDL_GPU_STOREOP_STORE;
    depth_stencil.stencil_load_op  = SDL_GPU_LOADOP_LOAD;
    depth_stencil.stencil_store_op = SDL_GPU_STOREOP_STORE;
    p->render                      = SDL_BeginGPURenderPass(p->cmd, &target, 1, &depth_stencil);
    if (!p->render)
        return;
    clip_rect(&op->r, im->width, im->height, c.rect);
    viewport_of(p->render, im->width, im->height, &op->r);
    SDL_SetGPUStencilReference(p->render, 0xff);
    for (int b = 0; b < 8; b++) {
        c.value[0] = c.value[1] = c.value[2] = c.value[3] = (float) (1u << b) / 255.0f;
        rect_draw(p, p->render, t->bit_down[b], &c);
    }

    copy_region(&op->r, s->download.buffer, op->at, depth, 0, 0, &transfer, &region);
    SDL_DownloadFromGPUTexture(copy_pass(p), &region, &transfer);
    copy_region(&op->r, s->download.buffer, op->at + 4 * (size_t) width * (size_t) height, bits, op->r.left, op->r.top, &transfer, &region);
    SDL_DownloadFromGPUTexture(copy_pass(p), &region, &transfer);
}

static void
record_transfer(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    const image_t             *im = (const image_t *) op->image;
    SDL_GPUTextureTransferInfo transfer;
    SDL_GPUTextureRegion       region;

    if (im->kind == GFX3D_IMAGE_DEPTH_STENCIL) {
        if (op->kind == GFX3D_OP_UPLOAD)
            record_depth_stencil_upload(s, p, op);
        else
            record_depth_stencil_download(s, p, op);
        return;
    }
    copy_region(&op->r, (op->kind == GFX3D_OP_UPLOAD) ? s->upload.buffer : s->download.buffer, op->at, im->texture, op->r.left,
                op->r.top, &transfer, &region);
    if (op->kind == GFX3D_OP_UPLOAD)
        SDL_UploadToGPUTexture(copy_pass(p), &transfer, &region, false);
    else
        SDL_DownloadFromGPUTexture(copy_pass(p), &region, &transfer);
}

static void
record_clear(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    image_t                       *im     = (image_t *) op->image;
    const int                      color  = im->kind == GFX3D_IMAGE_COLOR;
    SDL_GPURenderPass             *pass   = color ? render_pass(p, im, NULL, NULL) : render_pass(p, NULL, NULL, im);
    SDL_GPUGraphicsPipeline *const pipe[] = { [GFX3D_IMAGE_COLOR] = s->clear_color, [GFX3D_IMAGE_DEPTH] = s->clear_depth, [GFX3D_IMAGE_DEPTH_STENCIL] = s->stencil.clear };
    clear_t                        c;

    if (!pass)
        return;
    clip_rect(&op->r, im->width, im->height, c.rect);
    memcpy(c.value, op->value, sizeof(c.value));
    viewport_of(pass, im->width, im->height, &op->r);
    if (im->kind == GFX3D_IMAGE_DEPTH_STENCIL)
        SDL_SetGPUStencilReference(pass, (Uint8) op->value[1]);
    rect_draw(p, pass, pipe[im->kind], &c);
    end_passes(p); /* the next clear may be of another image */
}

static void
record_copy(pass_t *p, const gfx3d_op_t *op)
{
    SDL_GPUTextureLocation from;
    SDL_GPUTextureLocation to;

    memset(&from, 0, sizeof(from));
    memset(&to, 0, sizeof(to));
    from.texture = ((const image_t *) op->image)->texture;
    from.x       = (Uint32) op->r.left;
    from.y       = (Uint32) op->r.top;
    to.texture   = ((const image_t *) op->to)->texture;
    to.x         = (Uint32) op->x;
    to.y         = (Uint32) op->y;
    SDL_CopyGPUTextureToTexture(copy_pass(p), &from, &to, (Uint32) (op->r.right - op->r.left), (Uint32) (op->r.bottom - op->r.top), 1, false);
}

/* The samplers of a motion-compensation draw: its sources', then its residuals'. */
static Uint32
mc_samplers(const sdl_gpu_t *s, const gfx3d_batch_t *b, SDL_GPUTextureSamplerBinding *textures)
{
    for (int i = 0; i < GFX3D_MC_SOURCES; i++) {
        textures[i].texture = b->source[i] ? ((const image_t *) b->source[i])->texture : s->no_destination->texture;
        textures[i].sampler = s->sampler;
    }
    textures[GFX3D_MC_SOURCES].texture = b->texture[0] ? ((const image_t *) b->texture[0])->texture : s->no_texture->texture;
    textures[GFX3D_MC_SOURCES].sampler = s->sampler;
    return GFX3D_MC_SOURCES + 1;
}

static void
record_draw(sdl_gpu_t *s, pass_t *p, const gfx3d_op_t *op)
{
    const gfx3d_batch_t         *b     = &op->batch;
    const image_t               *color = (const image_t *) b->color;
    const int                    mc    = b->program == GFX3D_PROGRAM_MC;
    SDL_GPUGraphicsPipeline     *pipe  = mc ? s->mc : draw_pipeline(s, &b->pipeline, depth_format((const image_t *) b->depth));
    SDL_GPUTextureSamplerBinding textures[GFX3D_MC_SOURCES + 1]; /* the stages', then the destination's; or mc_samplers' */
    Uint32                       ntextures = GFX3D_GPU_TEXTURES + 1;
    SDL_GPUBufferBinding         vertices;

    if (!pipe)
        return;
    if (!p->render || !p->targets || (p->targets->color != b->color) || (p->targets->written != b->written) || (p->targets->depth != b->depth)) {
        if (!render_pass(p, (image_t *) b->color, (image_t *) b->written, (image_t *) b->depth))
            return;
        p->targets = b;
    }
    SDL_BindGPUGraphicsPipeline(p->render, pipe);
    if (b->pipeline.stencil_test)
        SDL_SetGPUStencilReference(p->render, b->pipeline.stencil_ref);
    if (gfx3d_pipeline_constant(&b->pipeline))
        SDL_SetGPUBlendConstants(p->render, constant_of(b->pipeline.blend_constant));
    viewport_of(p->render, color->width, color->height, &b->clip);
    if (mc)
        ntextures = mc_samplers(s, b, textures);
    else {
        for (int i = 0; i < GFX3D_GPU_TEXTURES; i++) {
            textures[i].texture = b->texture[i] ? ((const image_t *) b->texture[i])->texture : s->no_texture->texture;
            textures[i].sampler = s->sampler;
        }
        textures[GFX3D_GPU_TEXTURES].texture = b->destination ? ((const image_t *) b->destination)->texture : s->no_destination->texture;
        textures[GFX3D_GPU_TEXTURES].sampler = s->sampler;
    }
    SDL_BindGPUFragmentSamplers(p->render, 0, textures, ntextures);
    vertices.buffer = s->vertex_buffer;
    vertices.offset = SDL_VERTEX_GUARD;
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
        info.size        = (Uint32) (2 * bytes + 2 * SDL_VERTEX_GUARD);
        s->vertex_buffer = SDL_CreateGPUBuffer(s->device, &info);
        s->vertex_bytes  = s->vertex_buffer ? (Uint32) (2 * bytes) : 0;
        if (!s->vertex_buffer)
            return 0;
    }
    if (!fill_transfer(s, &s->vertex_transfer, q->vertices, bytes))
        return 0;
    from.transfer_buffer = s->vertex_transfer.buffer;
    from.offset          = 0;
    to.buffer            = s->vertex_buffer;
    to.offset            = SDL_VERTEX_GUARD;
    to.size              = (Uint32) bytes;
    SDL_UploadToGPUBuffer(copy_pass(p), &from, &to, false);
    return 1;
}

/* A download from a depth and stencil image, its depths' bits and then its stencil bytes, as the device gives it. */
static void
land_depth_stencil(const gfx3d_op_t *op, const uint8_t *from)
{
    const size_t n   = (size_t) (op->r.right - op->r.left) * (size_t) (op->r.bottom - op->r.top);
    uint8_t     *out = (uint8_t *) op->pixels;

    for (size_t i = 0; i < n; i++, out += 8) {
        const uint32_t stencil = from[4 * n + i];

        memcpy(out, from + 4 * i, 4);
        memcpy(out + 4, &stencil, 4);
    }
}

/* Puts the downloads of a queue that ran, in a transfer buffer, where they go. */
static void
land_downloads(sdl_gpu_t *s, const gfx3d_queue_t *q, const transfer_t *download)
{
    const uint8_t *from;

    if (!q->downloads)
        return;
    from = (const uint8_t *) SDL_MapGPUTransferBuffer(s->device, download->buffer, false);
    if (!from)
        return;
    for (size_t i = 0; i < q->nops; i++) {
        const gfx3d_op_t *op = &q->ops[i];

        if (op->kind != GFX3D_OP_DOWNLOAD)
            continue;
        if (((const image_t *) op->image)->kind == GFX3D_IMAGE_DEPTH_STENCIL)
            land_depth_stencil(op, from + op->at);
        else
            memcpy(op->pixels, from + op->at, op->bytes);
    }
    SDL_UnmapGPUTransferBuffer(s->device, download->buffer);
}

/* Records and submits what the queue holds; NULL when it could not be. */
static SDL_GPUFence *
submit_queue(sdl_gpu_t *s)
{
    pass_t        p;
    SDL_GPUFence *fence = NULL;

    memset(&p, 0, sizeof(p));
    p.cmd = SDL_AcquireGPUCommandBuffer(s->device);
    if (p.cmd && stage(s, &p)) {
        for (size_t i = 0; i < s->queue.nops; i++) {
            const gfx3d_op_t *op = &s->queue.ops[i];

            if ((op->kind == GFX3D_OP_UPLOAD) || (op->kind == GFX3D_OP_DOWNLOAD))
                record_transfer(s, &p, op);
            else if (op->kind == GFX3D_OP_CLEAR)
                record_clear(s, &p, op);
            else if (op->kind == GFX3D_OP_COPY)
                record_copy(&p, op);
            else
                record_draw(s, &p, op);
        }
        end_passes(&p);
        fence = SDL_SubmitGPUCommandBufferAndAcquireFence(p.cmd);
    } else if (p.cmd) {
        end_passes(&p);
        SDL_CancelGPUCommandBuffer(p.cmd);
    }
    return fence;
}

/* Waits for what a start sent. */
static void
land_sent(sdl_gpu_t *s)
{
    if (!s->sent.fence)
        return;
    SDL_WaitForGPUFences(s->device, true, &s->sent.fence, 1);
    SDL_ReleaseGPUFence(s->device, s->sent.fence);
    s->sent.fence = NULL;
    land_downloads(s, &s->sent.queue, &s->sent.download);
    gfx3d_queue_reset(&s->sent.queue);
}

/* Sends what the queue holds; the empty queue that ran before takes its place. */
static int
sdl_start(void *dev)
{
    sdl_gpu_t    *s = (sdl_gpu_t *) dev;
    SDL_GPUFence *fence;

    if (!s->queue.nops)
        return 0;
    land_sent(s);
    fence = submit_queue(s);
    if (!fence) {
        gfx3d_queue_reset(&s->queue);
        return 0;
    }
    {
        const gfx3d_queue_t queue    = s->sent.queue;
        const transfer_t    download = s->sent.download;

        s->sent.queue    = s->queue;
        s->sent.download = s->download;
        s->queue         = queue;
        s->download      = download;
    }
    s->sent.fence = fence;
    return 1;
}

static int
sdl_ran(void *dev)
{
    sdl_gpu_t *s = (sdl_gpu_t *) dev;

    return !s->sent.fence || SDL_QueryGPUFence(s->device, s->sent.fence);
}

static void
sdl_land(void *dev)
{
    land_sent((sdl_gpu_t *) dev);
}

static void
sdl_finish(void *dev)
{
    sdl_gpu_t    *s = (sdl_gpu_t *) dev;
    SDL_GPUFence *fence;

    land_sent(s);
    if (!s->queue.nops)
        return;
    fence = submit_queue(s);
    if (fence) {
        SDL_WaitForGPUFences(s->device, true, &fence, 1);
        SDL_ReleaseGPUFence(s->device, fence);
        land_downloads(s, &s->queue, &s->download);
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
        if (s->sent.fence)
            SDL_ReleaseGPUFence(s->device, s->sent.fence);
        s->sent.fence = NULL;
        gfx3d_queue_reset(&s->sent.queue);
        for (int i = 0; i < s->npipelines; i++)
            SDL_ReleaseGPUGraphicsPipeline(s->device, s->pipelines[i].pipeline);
        release_stencil(s);
        sdl_release(s, s->no_texture);
        sdl_release(s, s->no_destination);
        SDL_ReleaseGPUGraphicsPipeline(s->device, s->clear_color);
        SDL_ReleaseGPUGraphicsPipeline(s->device, s->clear_depth);
        SDL_ReleaseGPUGraphicsPipeline(s->device, s->mc);
        SDL_ReleaseGPUShader(s->device, s->draw_vert);
        SDL_ReleaseGPUShader(s->device, s->draw_frag);
        SDL_ReleaseGPUShader(s->device, s->clear_vert);
        SDL_ReleaseGPUShader(s->device, s->clear_color_frag);
        SDL_ReleaseGPUShader(s->device, s->clear_depth_frag);
        SDL_ReleaseGPUShader(s->device, s->mc_vert);
        SDL_ReleaseGPUShader(s->device, s->mc_frag);
        SDL_ReleaseGPUSampler(s->device, s->sampler);
        SDL_ReleaseGPUBuffer(s->device, s->vertex_buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->vertex_transfer.buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->upload.buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->download.buffer);
        SDL_ReleaseGPUTransferBuffer(s->device, s->sent.download.buffer);
        SDL_DestroyGPUDevice(s->device);
    }
    if (s->started)
        gfx3d_sdl_stop();
    gfx3d_queue_free(&s->queue);
    gfx3d_queue_free(&s->sent.queue);
    free(s);
}

static int
create_objects(sdl_gpu_t *s)
{
    static const uint16_t         zero[4] = { 0, 0, 0, 0 };
    static const gfx3d_rect_t     one     = { 0, 0, 1, 1 };
    SDL_GPUColorTargetDescription color;
    SDL_GPUColorTargetDescription both[2];
    SDL_GPUDepthStencilState      depth;
    SDL_GPUSamplerCreateInfo      sampler;

    s->draw_vert        = shader(s, SHADER_CODE(draw_vert), SDL_GPU_SHADERSTAGE_VERTEX, 0);
    s->draw_frag        = shader(s, SHADER_CODE(draw_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, GFX3D_GPU_TEXTURES + 1);
    s->clear_vert       = shader(s, SHADER_CODE(clear_vert), SDL_GPU_SHADERSTAGE_VERTEX, 0);
    s->clear_color_frag = shader(s, SHADER_CODE(clear_color_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 0);
    s->clear_depth_frag = shader(s, SHADER_CODE(clear_depth_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, 0);
    s->mc_vert          = shader(s, SHADER_CODE(mc_vert), SDL_GPU_SHADERSTAGE_VERTEX, 0);
    s->mc_frag          = shader(s, SHADER_CODE(mc_frag), SDL_GPU_SHADERSTAGE_FRAGMENT, GFX3D_MC_SOURCES + 1);
    if (!s->draw_vert || !s->draw_frag || !s->clear_vert || !s->clear_color_frag || !s->clear_depth_frag || !s->mc_vert || !s->mc_frag)
        return 0;

    memset(&color, 0, sizeof(color));
    color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    memset(&depth, 0, sizeof(depth));
    depth.compare_op         = SDL_GPU_COMPAREOP_ALWAYS;
    s->clear_color           = pipeline(s, s->clear_vert, s->clear_color_frag, &color, 1, &depth, SDL_GPU_TEXTUREFORMAT_INVALID, 0);
    depth.enable_depth_test  = true;
    depth.enable_depth_write = true;
    s->clear_depth           = pipeline(s, s->clear_vert, s->clear_depth_frag, NULL, 0, &depth, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, 0);
    /* motion compensation: every channel of the colour and of what it wrote, no depth */
    memset(both, 0, sizeof(both));
    for (int i = 0; i < 2; i++) {
        both[i].format                              = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        both[i].blend_state.color_write_mask        = components(15);
        both[i].blend_state.enable_color_write_mask = true;
    }
    memset(&depth, 0, sizeof(depth));
    depth.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
    s->mc            = pipeline(s, s->mc_vert, s->mc_frag, both, 2, &depth, SDL_GPU_TEXTUREFORMAT_INVALID, 1);

    memset(&sampler, 0, sizeof(sampler));
    sampler.min_filter     = SDL_GPU_FILTER_NEAREST;
    sampler.mag_filter     = SDL_GPU_FILTER_NEAREST;
    sampler.mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    s->sampler             = SDL_CreateGPUSampler(s->device, &sampler);
    s->no_texture          = (image_t *) sdl_image(s, GFX3D_IMAGE_TEXELS, 1, 1);
    s->no_destination      = (image_t *) sdl_image(s, GFX3D_IMAGE_DESTINATION, 1, 1);
    if (!s->clear_color || !s->clear_depth || !s->mc || !s->sampler || !s->no_texture || !s->no_destination)
        return 0;
    sdl_upload(s, s->no_texture, &one, zero);
    sdl_upload(s, s->no_destination, &one, zero);
    sdl_finish(s);
    return 1;
}

/* The device on the driver; with hardware, not one of the CPU's: Vulkan leaves those out where SDL can tell it to
   (SDL 3.4), and any device is checked by the name its driver gives. */
static SDL_GPUDevice *
create_device(const char *driver, int hardware)
{
    const SDL_PropertiesID props  = SDL_CreateProperties();
    SDL_GPUDevice         *device = NULL;

    if (!props)
        return NULL;
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, driver);
#ifdef SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN, hardware != 0);
#endif
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    if (device && hardware
        && gfx3d_sdl_cpu_device(SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device), SDL_PROP_GPU_DEVICE_NAME_STRING, NULL))) {
        SDL_DestroyGPUDevice(device);
        device = NULL;
    }
    return device;
}

static void *
sdl_open(const char *driver, int hardware)
{
    sdl_gpu_t *s = (sdl_gpu_t *) calloc(1, sizeof(sdl_gpu_t));

    if (!s)
        return NULL;
    s->started = gfx3d_sdl_start();
    if (s->started)
        s->device = create_device(driver, hardware);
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
    .copy     = sdl_copy,
    .draw     = sdl_draw,
    .start    = sdl_start,
    .finish   = sdl_finish,
    .ran      = sdl_ran,
    .land     = sdl_land
};
