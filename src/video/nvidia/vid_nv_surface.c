/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 surface objects.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

uint32_t
nv_surface_2d_bound_mask(const nv_t *d)
{
    return d->chip->graph_surface2d_bound;
}

/* SURFACE_FORMAT: the 2D destination format in bits 3:0, the 2D source's
   in 7:4, the 3D color format in 11:8 and the swizzled surface's in 23:20. */
uint32_t
nv_surface_formats(const nv_t *d)
{
    return d->graph.surface.format;
}

/* SURFACE_TYPE: the 3D surface type in bits 1:0, then the flip state. */
uint32_t
nv_surface_type(const nv_t *d)
{
    return d->graph.surface.type;
}

/* Linear surface `index` (0 to 4) at `bytes` per pixel. */
void
nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_surface_state_t *state = &d->graph.surface;
    *surface                        = (nv_2d_surface_t) {
                               .base   = state->base[index],
                               .offset = state->offset[index],
                               .pitch  = state->pitch[index],
                               .limit  = state->limit[index],
                               .bytes  = bytes
    };
}

/* A 2D surface's pixels in format `code` (a SURFACE_FORMAT nibble): Y8 one byte a pixel; X1R5G5B5 (2h, 3h), R5G6B5
   (5h) and Y16 (6h) two; the 32-bit formats four; a code without a format (0h, 4h, 8h, 0Eh, 0Fh) none. A8R8G8B8
   (0Ch) alone has alpha. */
static void
nv_surface_2d_format(unsigned code, nv_2d_surface_t *surface)
{
    static const uint8_t bytes[16] = { 0, 1, 2, 2, 0, 2, 2, 4, 0, 4, 4, 4, 4, 4 };
    surface->bytes                 = bytes[code];
    surface->rgb555                = code == NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_Z1R5G5B5 || code == NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_X1R5G5B5;
    surface->luma                  = code == NV4_PGRAPH_SURF_FORMAT_Y8 || code == NV4_PGRAPH_SURF_FORMAT_Y16 || code == NV4_PGRAPH_SURF_FORMAT_Y32;
    surface->alpha                 = code == NV4_PGRAPH_SURF_FORMAT_A8R8G8B8;
}

/* 2D surface `index`, 0 or 1, in its format (SURFACE_FORMAT bits 3:0 and 7:4). */
static void
nv_surface_2d(const nv_t *d, unsigned index, nv_2d_surface_t *surface)
{
    nv_surface_linear(d, index, 0, surface);
    nv_surface_2d_format((nv_surface_formats(d) >> (4 * index)) & 0xf, surface);
}

/* The 2D destination, surface 0, in its format. */
void
nv_surface_2d_destination(const nv_t *d, nv_2d_surface_t *surface)
{
    nv_surface_2d(d, 0, surface);
}

/* The 2D source of a blit, surface 1, in its format. */
void
nv_surface_2d_source(const nv_t *d, nv_2d_surface_t *surface)
{
    nv_surface_2d(d, 1, surface);
}

/* The surface a 2D object whose word A is `context_a` draws into, in its format: the swizzled surface where bit 14
   says the object's surface is one (52h, or NV15's 9Eh; envytools' MthdCtxSurf2D), in SURFACE_FORMAT bits 23:20, else
   surface 0. Returns the CTX_VALID bits a draw needs of it: the swizzled surface's DMA object (bit 5), or surface 0's
   DMA object and pitch (bits 0 and 8). */
uint32_t
nv_surface_2d_target(const nv_t *d, uint32_t context_a, nv_2d_surface_t *surface)
{
    if (!(context_a & 0x4000)) {
        nv_surface_2d(d, 0, surface);
        return 0x101;
    }
    nv_surface_swizzled(d, 0, surface);
    nv_surface_2d_format((nv_surface_formats(d) >> 20) & 0xf, surface);
    return 0x20;
}

/* The swizzled surface at `bytes` per pixel. */
void
nv_surface_swizzled(const nv_t *d, unsigned bytes, nv_2d_surface_t *surface)
{
    const nv_surface_state_t *state = &d->graph.surface;
    *surface                        = (nv_2d_surface_t) {
                               .base       = state->base[5],
                               .offset     = state->offset[5],
                               .limit      = state->limit[5],
                               .bytes      = bytes,
                               .swizzled   = 1,
                               .log_width  = (state->swizzle[1] >> 16) & 0xf,
                               .log_height = (state->swizzle[1] >> 24) & 0xf
    };
}

/* 3D surface `index`, 2 the color and 3 the zeta, at `bytes` per pixel: in rows, or `swizzled`, 2^log2 width x
   2^log2 height pixels in Morton order with the sizes from SURFACE_3D FORMAT bits 23:16 and 31:24. */
void
nv_surface_3d(const nv_t *d, unsigned index, unsigned bytes, int swizzled, nv_2d_surface_t *surface)
{
    const nv_surface_state_t *state = &d->graph.surface;
    nv_surface_linear(d, index, bytes, surface);
    if (!swizzled)
        return;
    surface->swizzled   = 1;
    surface->log_width  = (state->swizzle[0] >> 16) & 0xf;
    surface->log_height = (state->swizzle[0] >> 24) & 0xf;
}

void
nv_surface_set_pitch(nv_t *d, unsigned index, uint32_t pitch)
{
    d->graph.surface.pitch[index] = pitch;
}

/* The surfaces as a DEBUG_0 reset leaves them: offsets, bases, pitches and swizzles 0, the limits the offset mask. */
void
nv_surface_reset(nv_t *d)
{
    nv_surface_state_t *state = &d->graph.surface;
    for (unsigned i = 0; i < 6; i++) {
        state->offset[i] = 0;
        state->base[i]   = 0;
        state->limit[i]  = d->chip->surface_offset_mask | 0xf;
    }
    for (unsigned i = 0; i < 5; i++)
        state->pitch[i] = 0;
    state->swizzle[0] = state->swizzle[1] = 0;
}

void
nv_surface_set_offset(nv_t *d, unsigned index, uint32_t offset)
{
    d->graph.surface.offset[index] = offset & d->chip->surface_offset_mask;
}

/* Binds DMA object `instance` as surface `index`, also its CTX_VALID bit (envytools' MthdDmaSurf). A class other than
   NULL (30h), 3Dh or `expected` is a data error under DEBUG_3 bit 23 (DMA_CHECK). A base off the surface's alignment
   (`alignment_mask`) or an object outside VRAM is a protection error where nv_dma_faults says the chip checks the
   object. The base and limit are taken all the same, and the valid bit is set for an object other than NULL that
   DMA_CHECK did not refuse. */
void
nv_surface_bind(nv_t *d, unsigned index, unsigned expected, unsigned alignment_mask, uint32_t instance)
{
    nv_surface_state_t *state       = &d->graph.surface;
    const uint32_t      offset_mask = d->chip->surface_offset_mask;
    const unsigned      object      = instance << 4;
    const uint32_t      flags       = nv_ramin_readl(d, object);
    const unsigned      dma_class   = flags & 0xfff;
    const uint32_t      base        = (nv_ramin_readl(d, object + 8) & ~0xfffu) | (flags >> 20);
    const int           null        = dma_class == NV1_NULL_CLASS;
    const int           wrong       = !null && dma_class != NV3_DMA_IN_MEMORY_CLASS && (!expected || dma_class != expected);
    const int           refused     = wrong && (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_DMA_CHECK);
    if (refused)
        nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
    if (((base & alignment_mask) || ((flags >> 16) & 3)) && nv_dma_faults(d, null, wrong))
        nv_pgraph_error(d, NV4_PGRAPH_PROTECTION_ERROR);
    state->base[index]  = base & offset_mask;
    state->limit[index] = (nv_ramin_readl(d, object + 4) & offset_mask) | 0xf | (null ? 0x80000000u : 0);
    nv_pgraph_set_valid(d, 1u << index, !null && !refused ? 1u << index : 0);
}

/* Whether the running method raised no data error, which the valid bits surface methods set follow. */
static int
nv_surface_data_taken(const nv_t *d)
{
    return !(d->graph.source & NV4_PGRAPH_DATA_ERROR);
}

/* PITCH of a surface pair (envytools' MthdSurf2DPitch and MthdSurf3DPitch): both halves nonzero and aligned to 32
   bytes, 64 for `align64`, or a data error. The low half is surface `low`'s pitch and the high half `high`'s, taken
   all the same; VALID1 bit 2 is set, and their CTX_VALID bits unless the method raised. */
void
nv_surface_pitch_pair(nv_t *d, unsigned low, unsigned high, int align64, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    const uint32_t      mask  = d->chip->graph_surface_pitch_mask;
    if (!(data & 0xffff) || !(data >> 16) || (data & (align64 ? 0x003f003fu : 0xe01fe01fu)))
        nv_pgraph_data_error(d);
    state->pitch[low]  = data & mask;
    state->pitch[high] = (data >> 16) & mask;
    nv_pgraph_set_vertex_valid(d, 0, 4);
    const uint32_t valid = (0x100u << low) | (0x100u << high);
    nv_pgraph_set_valid(d, valid, nv_surface_data_taken(d) ? valid : 0);
}

/* OFFSET of surface `index` (envytools' MthdSurfOffset): aligned to `alignment_mask` + 1 bytes, or a data error; taken
   all the same, and VALID1 bit 3 is set. */
void
nv_surface_offset(nv_t *d, unsigned index, uint32_t alignment_mask, uint32_t data)
{
    if (data & alignment_mask)
        nv_pgraph_data_error(d);
    nv_surface_set_offset(d, index, data);
    nv_pgraph_set_vertex_valid(d, 0, 8);
}

/* The surface format codes FORMAT values 1-0Bh of the 2D and swizzled surfaces select (envytools' MthdSurf2DFormat and
   MthdSurfSwzFormat); 0Ch-0Fh select none. */
static const uint8_t nv_surface_2d_formats[16] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd };

static int
nv_surface_2d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_surface_state_t *state          = &d->graph.surface;
    const int           align64        = cls->rules & NV_CLASS_ALIGN64;
    const unsigned      alignment_mask = align64 ? 63 : 31;
    switch (method) {
        case NV4_SURFACE_2D_DMA_IMAGE_SOURCE:
            nv_surface_bind(d, 1, 2, alignment_mask, data);
            return 1;
        case NV4_SURFACE_2D_DMA_IMAGE_DESTIN:
            nv_surface_bind(d, 0, 0, alignment_mask, data);
            return 1;
        case NV4_SURFACE_2D_FORMAT:
            {
                // 1-0Dh are valid, 0Ch and 0Dh selecting no format
                if (!data || data >= 0xe)
                    nv_pgraph_data_error(d);
                const uint32_t format = nv_surface_2d_formats[data & 0xf];
                state->format         = (state->format & ~0xffu) | (format * 0x11);
                return 1;
            }
        case NV4_SURFACE_2D_PITCH:
            nv_surface_pitch_pair(d, 1, 0, align64, data);
            return 1;
        case NV4_SURFACE_2D_OFFSET_SOURCE:
        case NV4_SURFACE_2D_OFFSET_DESTIN:
            nv_surface_offset(d, method == NV4_SURFACE_2D_OFFSET_SOURCE ? 1 : 0, alignment_mask, data);
            return 1;
        default:
            return 0;
    }
}

/* FORMAT of the 3D surfaces (envytools' MthdSurf3DFormat): the color format in bits 3:0, 1-8 (Celsius also 9 Y8 and 0Ah
   Y16); bits 7:4 and 15:12 clear; the type in bits 11:8, 1 pitch or 2 swizzled; and the swizzle sizes, up to 11, in bits
   23:16 and 31:24. Another value is a data error. Bits 3:0 select the format, 0 for a code without one, and the type's
   two bits and the sizes' four are taken all the same. */
void
nv_surface_3d_format(nv_t *d, int celsius, uint32_t data)
{
    nv_surface_state_t  *state       = &d->graph.surface;
    static const uint8_t formats[16] = { 0, 2, 3, 5, 7, 0xb, 9, 0xa, 0xc };
    const unsigned       color       = data & 0xf;
    const unsigned       type        = (data >> 8) & 0xf;
    if (!color || color > (celsius ? NV10_3D_RT_FORMAT_COLOR_Y16 : NV4_SURFACE_3D_FORMAT_COLOR_A8R8G8B8) || (data & 0xf0f0) || !type || type > 2 || ((data >> 16) & 0xff) > 11 || (data >> 24) > 11)
        nv_pgraph_data_error(d);
    uint32_t format = formats[color];
    if (celsius && (color == NV10_3D_RT_FORMAT_COLOR_B8 || color == NV10_3D_RT_FORMAT_COLOR_Y16))
        format = color == NV10_3D_RT_FORMAT_COLOR_B8 ? NV4_PGRAPH_SURF_FORMAT_Y8 : NV4_PGRAPH_SURF_FORMAT_Y16;
    state->format     = (state->format & ~0xf00u) | (format << 8);
    state->type       = (state->type & ~3u) | ((data >> 8) & 3);
    state->swizzle[0] = data & 0x0f0f0000;
}

static int
nv_surface_3d_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const int align64 = cls->rules & NV_CLASS_ALIGN64;
    switch (method) {
        case NV4_SURFACE_3D_DMA_COLOR:
        case NV4_SURFACE_3D_DMA_ZETA:
            nv_surface_bind(d, method == NV4_SURFACE_3D_DMA_COLOR ? 2 : 3, 0, align64 ? 63 : 31, data);
            return 1;
        case NV4_SURFACE_3D_FORMAT:
            nv_surface_3d_format(d, 0, data);
            return 1;
        case NV4_SURFACE_3D_CLIP_HORIZONTAL:
        case NV4_SURFACE_3D_CLIP_VERTICAL:
            nv_ctx_set_clip_axis(d, cls, 0, method == NV4_SURFACE_3D_CLIP_VERTICAL, data);
            return 1;
        case NV4_SURFACE_3D_CLIP_SIZE:
            nv_ctx_set_clip_size(d, cls, data);
            return 1;
        case NV4_SURFACE_3D_PITCH:
            nv_surface_pitch_pair(d, 2, 3, align64, data);
            return 1;
        case NV4_SURFACE_3D_OFFSET_COLOR:
        case NV4_SURFACE_3D_OFFSET_ZETA:
            nv_surface_offset(d, method == NV4_SURFACE_3D_OFFSET_COLOR ? 2 : 3, align64 ? 63 : 31, data);
            return 1;
        default:
            return 0;
    }
}

/* NV3's surface objects, which the TNT still takes: 58h the 2D destination, 59h its source, 5Ah the colour and 5Bh the
   zeta surface. Their DMA object, format, pitch and offset, 16-byte aligned (envytools' MthdDmaSurf, MthdSurfFormat,
   MthdSurfPitch and MthdSurfOffset). */
static int
nv3_surface_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const unsigned index = cls->id - NV3_SURFACE_DST_CLASS;

    switch (method) {
        case NV3_SURFACE_DMA:
            nv_surface_bind(d, index, 0, 15, data);
            return 1;
        case NV3_SURFACE_FORMAT:
            {
                /* Y8, X1R5G5B5_Z1R5G5B5, Y16 and X8R8G8B8_Z8R8G8B8, in the surface's own four bits of SURFACE_FORMAT;
                   another value is a data error and selects none. */
                uint32_t code;
                switch (data) {
                    case NV3_SURFACE_FORMAT_Y8:
                        code = NV4_PGRAPH_SURF_FORMAT_Y8;
                        break;
                    case NV3_SURFACE_FORMAT_X1R5G5B5_Z1R5G5B5:
                        code = NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_Z1R5G5B5;
                        break;
                    case NV3_SURFACE_FORMAT_Y16:
                        code = NV4_PGRAPH_SURF_FORMAT_Y16;
                        break;
                    case NV3_SURFACE_FORMAT_X8R8G8B8_Z8R8G8B8:
                        code = NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_Z8R8G8B8;
                        break;
                    default:
                        nv_pgraph_data_error(d);
                        code = 0;
                        break;
                }
                nv_surface_state_t *state = &d->graph.surface;
                state->format             = (state->format & ~(0xfu << 4 * index)) | code << 4 * index;
                return 1;
            }
        case NV3_SURFACE_PITCH:
            // nonzero, in bits 12:4, or a data error
            if (!data || (data & ~0x1ff0u))
                nv_pgraph_data_error(d);
            nv_surface_set_pitch(d, index, data & d->chip->graph_surface_pitch_mask);
            nv_pgraph_set_vertex_valid(d, 0, 4);
            nv_pgraph_set_valid(d, 0x100u << index, nv_surface_data_taken(d) ? 0x100u << index : 0);
            return 1;
        case NV3_SURFACE_OFFSET:
            nv_surface_offset(d, index, 15, data);
            return 1;
        default:
            return 0;
    }
}

/* The swizzled surface, 52h, and NV15's 9Eh: its DMA object, format and swizzle sizes, and offset (envytools'
   MthdDmaSurf, MthdSurfSwzFormat and MthdSurfOffset). FORMAT takes a color format 1-0Dh in bits 15:0, a width
   exponent 1-11 in bits 23:16 and a height exponent up to 11 in bits 31:24, 0 only on 9Eh; another value is a data
   error. Its low bits select the format, none on 9Eh on the NV10 family, and the exponents' four bits are taken. */
static int
nv_surface_swizzled_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_surface_state_t *state          = &d->graph.surface;
    const unsigned      alignment_mask = (cls->rules & NV_CLASS_ALIGN64) ? 63 : 31;
    switch (method) {
        case NV4_SURFACE_SWZ_DMA_IMAGE:
            nv_surface_bind(d, 5, 0, alignment_mask, data);
            return 1;
        case NV4_SURFACE_SWZ_FORMAT:
            {
                const unsigned color        = data & 0xffff;
                const unsigned width_shift  = (data >> 16) & 0xff;
                const unsigned height_shift = data >> 24;
                if (!color || color > 0xd || !width_shift || width_shift > 11 || height_shift > 11 || (!height_shift && cls->id == NV4_SURFACE_SWZ_CLASS))
                    nv_pgraph_data_error(d);
                const uint32_t format = cls->id == NV15_SURFACE_SWZ_CLASS ? 0 : nv_surface_2d_formats[data & 0xf];
                state->format         = (state->format & ~0xf00000u) | (format << 20);
                state->swizzle[1]     = data & 0x0f0f0000;
                return 1;
            }
        case NV4_SURFACE_SWZ_OFFSET:
            nv_surface_offset(d, 5, alignment_mask, data);
            return 1;
        default:
            return 0;
    }
}

static void
nv15_surface_flip_bump(nv_surface_state_t *state, unsigned base, unsigned shift)
{
    const unsigned modulo = (state->type >> (base + 8)) & 7;
    const unsigned next   = ((state->type >> shift) & 7) + 1;
    const unsigned index  = next == modulo ? 0 : (next & 7);
    state->type           = (state->type & ~(7u << shift)) | (index << shift);
}

/* The SURFACE_FLIP bit (71Ch) of the flip state at SURFACE_TYPE bit `base`: 0 the 2D's at 8, 1 the 3D's at 20. */
static uint32_t
nv15_surface_flip_bit(unsigned base)
{
    return base == 8 ? 1 : 2;
}

/* The flip methods 120h-134h, on the flip state at SURFACE_TYPE bit `base`. */
int
nv_surface_flip_method(nv_t *d, unsigned base, unsigned method, uint32_t data)
{
    nv_surface_state_t *state = &d->graph.surface;
    unsigned            shift;
    switch (method) {
        case NV15_GRAPH_FLIP_SET_READ:
            shift = base + 4;
            break;
        case NV15_GRAPH_FLIP_SET_WRITE:
            shift = base;
            break;
        case NV15_GRAPH_FLIP_MAX:
            shift = base + 8;
            break;
        case NV15_GRAPH_FLIP_INCR_WRITE:
            nv15_surface_flip_bump(state, base, base);
            return 1;
        case NV15_GRAPH_FLIP_WAIT:
            // FLIP_WAIT holds while the indices are equal; PFIFO retries it after the driver advances the display
            // index. envytools leaves the method untested and the drivers send 0, so the data is not looked at.
            return ((state->type >> base) & 7) != ((state->type >> (base + 4)) & 7);
        case NV15_GRAPH_FLIP_CRTC_INCR_READ:
            // FLIP_HEAD_INCR_READ's data is the head, whose next vertical blank advances the read index
            // (nv_surface_flip_vblank), so a FLIP_WAIT after it holds until then: Linux 71.86's X driver syncs Xv
            // blits to the vblank so (_nv000487X), and Win98 5.32's OpenGL its blit swaps. The NV15 has head 0 alone;
            // another head's advance is taken without effect (envytools leaves the method untested).
            if (!data)
                state->flip_vblank |= nv15_surface_flip_bit(base);
            return 1;
        default:
            return 0;
    }
    // envytools' MthdFlipSet: a value from 8 is a data error, and its low three bits are stored all the same.
    if (data > 7)
        nv_pgraph_data_error(d);
    state->type = (state->type & ~(7u << shift)) | ((data & 7) << shift);
    return 1;
}

/* SURFACE_FLIP's increments: bit 0 the 2D and bit 1 the 3D read index. */
void
nv_surface_flip_increment(nv_t *d, uint32_t value)
{
    if (value & 1)
        nv15_surface_flip_bump(&d->graph.surface, 8, 12);
    if (value & 2)
        nv15_surface_flip_bump(&d->graph.surface, 20, 24);
}

/* The start of vertical blank: the read indices FLIP_HEAD_INCR_READ armed advance, and a FLIP_WAIT held on them
   goes on. */
void
nv_surface_flip_vblank(nv_t *d)
{
    nv_surface_state_t *state = &d->graph.surface;
    if (!state->flip_vblank)
        return;
    nv_surface_flip_increment(d, state->flip_vblank);
    state->flip_vblank = 0;
    nv_pfifo_service(d);
}

/* Offsets, bases, pitches, limits and swizzle sizes at 640h-6A0h, SURFACE_FORMAT
   and SURFACE_TYPE. */
uint32_t
nv_surface_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_surface_state_t *state = &d->graph.surface;
    if (addr >= NV4_PGRAPH_SURF_OFFSET && addr < NV4_PGRAPH_SURF_BASE)
        return state->offset[(addr - NV4_PGRAPH_SURF_OFFSET) >> 2];
    if (addr >= NV4_PGRAPH_SURF_BASE && addr < NV4_PGRAPH_SURF_PITCH)
        return state->base[(addr - NV4_PGRAPH_SURF_BASE) >> 2];
    if (addr >= NV4_PGRAPH_SURF_PITCH && addr < NV4_PGRAPH_SURF_LIMIT)
        return state->pitch[(addr - NV4_PGRAPH_SURF_PITCH) >> 2];
    if (addr >= NV4_PGRAPH_SURF_LIMIT && addr < NV4_PGRAPH_SURF_SWIZZLE0)
        return state->limit[(addr - NV4_PGRAPH_SURF_LIMIT) >> 2];
    if (addr == d->chip->graph_status)
        return state->type;
    switch (addr) {
        case NV4_PGRAPH_SURF_SWIZZLE0:
            return state->swizzle[0];
        case NV4_PGRAPH_SURF_SWIZZLE1:
            return state->swizzle[1];
        case NV4_PGRAPH_SURF_FORMAT:
            return state->format;
        default:
            return 0;
    }
}

void
nv_surface_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_surface_state_t *state       = &d->graph.surface;
    const uint32_t      offset_mask = d->chip->surface_offset_mask;
    if (addr >= NV4_PGRAPH_SURF_OFFSET && addr < NV4_PGRAPH_SURF_BASE) {
        nv_surface_set_offset(d, (addr - NV4_PGRAPH_SURF_OFFSET) >> 2, value);
        nv_pgraph_set_vertex_valid(d, 0, 8);
        return;
    }
    if (addr >= NV4_PGRAPH_SURF_BASE && addr < NV4_PGRAPH_SURF_PITCH) {
        state->base[(addr - NV4_PGRAPH_SURF_BASE) >> 2] = value & offset_mask;
        return;
    }
    if (addr >= NV4_PGRAPH_SURF_PITCH && addr < NV4_PGRAPH_SURF_LIMIT) {
        state->pitch[(addr - NV4_PGRAPH_SURF_PITCH) >> 2] = value & d->chip->graph_surface_pitch_mask;
        nv_pgraph_set_vertex_valid(d, 0, 4);
        return;
    }
    if (addr >= NV4_PGRAPH_SURF_LIMIT && addr < NV4_PGRAPH_SURF_SWIZZLE0) {
        state->limit[(addr - NV4_PGRAPH_SURF_LIMIT) >> 2] = (value & (offset_mask | 0x80000000u)) | 0xf;
        return;
    }
    if (addr == d->chip->graph_status) {
        state->type = value & d->chip->graph_surface_type_mask;
        return;
    }
    switch (addr) {
        case NV4_PGRAPH_SURF_SWIZZLE0:
            state->swizzle[0] = value & 0x0f0f0000;
            return;
        case NV4_PGRAPH_SURF_SWIZZLE1:
            state->swizzle[1] = value & 0x0f0f0000;
            return;
        case NV4_PGRAPH_SURF_FORMAT:
            state->format = value & 0xffffff;
            return;
        default:
            return;
    }
}

const nv_class_t nv_surface_2d_class = {
    .id       = NV4_SURFACE_2D_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

/* NV10's 2D surface pair: 42h with 64-byte alignment and WAIT_FOR_IDLE. */
const nv_class_t nv10_surface_2d_class = {
    .id       = NV10_SURFACE_2D_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64 | NV_CLASS_WAIT_IDLE,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_2d_method
};

/* A surface method sets where later drawing goes; held drawing keeps its own surfaces, so on a host GPU none gives VRAM
   back. */
const nv_class_t nv_surface_swizzled_class = {
    .id       = NV4_SURFACE_SWZ_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_swizzled_method
};

/* NV15's swizzled surface: 52h's methods, 64-byte aligned; its FORMAT selects no format on the NV10 family (envytools'
   MthdSurfSwzFormat). */
const nv_class_t nv15_surface_swizzled_class = {
    .id       = NV15_SURFACE_SWZ_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_swizzled_method
};

const nv_class_t nv_surface_3d_class = {
    .id       = NV4_SURFACE_3D_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_3d_method
};

const nv_class_t nv10_surface_3d_class = {
    .id       = NV10_SURFACE_3D_CLASS,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_ALIGN64,
    .gpu_safe = { 0, 0x1ffc },
    .method   = nv_surface_3d_method
};

#define NV3_SURFACE_CLASS(name, class_id)                                                                     \
    const nv_class_t name = {                                                                                 \
        .id = class_id, .rules = NV_CLASS_NOTIFY_DMA, .gpu_safe = { 0, 0x1ffc }, \
                .method = nv3_surface_method \
    }

NV3_SURFACE_CLASS(nv3_surface_destination_class, NV3_SURFACE_DST_CLASS);
NV3_SURFACE_CLASS(nv3_surface_source_class, NV3_SURFACE_SRC_CLASS);
NV3_SURFACE_CLASS(nv3_surface_color_class, NV3_SURFACE_COLOR_CLASS);
NV3_SURFACE_CLASS(nv3_surface_zeta_class, NV3_SURFACE_ZETA_CLASS);
