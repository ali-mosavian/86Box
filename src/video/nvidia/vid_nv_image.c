/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 image uploads: IFC, indexed IFC and SIFC.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The pixels of an image that arrive in `format`: NV1's Y8 four to a word, as envytools' MthdIfcData swaps their
   bytes. */
static unsigned
nv_image_pixels(unsigned format)
{
    switch (format) {
        case NV_COLOR_Y8:
            return NV_2D_PIXELS_Y8;
        case NV_COLOR_A1R5G5B5:
            return NV_2D_PIXELS_A1R5G5B5;
        case NV_COLOR_X1R5G5B5:
            return NV_2D_PIXELS_X1R5G5B5;
        case NV_COLOR_R5G6B5:
            return NV_2D_PIXELS_R5G6B5;
        case NV_COLOR_X8R8G8B8:
            return NV_2D_PIXELS_X8R8G8B8;
        default:
            return NV_2D_PIXELS_A8R8G8B8;
    }
}

/* Fetches the palette entries the 8- or 4-bit indices of `data` pick into `entries`, their bytes as the palette holds
   them: the palette at DMA_OFFSET_0, 4-bit indices when DVD_FORMAT's bit 0 is set. Returns how many, 0 when a fetch
   fails. */
static int
nv4_graph_upload_indexed(nv_t *d, unsigned subchannel, unsigned format, uint32_t data, uint8_t *entries)
{
    nv_dma_t dma;
    if (!nv_dma_load(d, nv_pgraph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;

    const uint32_t palette     = nv_m2mf_dma(d, NV_M2MF_OFFSET_0);
    const unsigned bits        = nv_m2mf_dma(d, NV_M2MF_DVD_FORMAT) & 1 ? 4 : 8;
    const unsigned pixels      = 32 / bits;
    const unsigned index_mask  = (1u << bits) - 1;
    const unsigned entry_bytes = nv_2d_pixel_bytes(nv_image_pixels(format));
    for (unsigned i = 0; i < pixels; i++) {
        // I4 consumes the high nibble of each little-endian byte first.
        const unsigned shift  = bits == 4 ? (i * 4) ^ 4 : i * 8;
        const unsigned index  = (data >> shift) & index_mask;
        const uint64_t offset = (uint64_t) palette + index * entry_bytes;
        if (!nv_dma_read(d, &dma, offset, entries + i * entry_bytes, entry_bytes))
            return 0;
    }
    return pixels;
}

/* The bytes of `count` words, as a class receives them. */
static void
nv_image_word_bytes(const uint32_t *words, unsigned count, uint8_t *bytes)
{
    for (unsigned i = 0; i < count * 4; i++)
        bytes[i] = words[i / 4] >> ((i % 4) * 8);
}

/* Draws the pixels held of an image, from the progress vertex 3 keeps, in the `form` nv_xy_cursor takes. */
static void
nv_image_draw_held(nv_t *d, unsigned form)
{
    nv_image_state_t *state  = &d->graph.image;
    nv_2d_cursor_t    cursor = nv_xy_cursor(d, form);
    const unsigned    count  = state->held;
    if (!count)
        return;
    state->held = 0;
    if (form & NV_XY_STRETCHED)
        nv_2d_stretch(d, &state->held_stretch, &cursor, state->pixels, count);
    else
        nv_2d_upload(d, &state->held_image, &cursor, state->pixels, count);
    nv_xy_set_cursor(d, &cursor);
}

static void
nv_image_settle(nv_t *d)
{
    nv_image_draw_held(d, 0);
}

/* Holds `count` pixels of an image drawn into `image`, as they arrived, and draws them once they complete a row. */
static void
nv_image_hold(nv_t *d, unsigned subchannel, const nv_2d_image_t *image, const uint8_t *pixels, unsigned count)
{
    nv_image_state_t *state = &d->graph.image;
    const unsigned    bytes = nv_2d_pixel_bytes(image->pixels);
    if (!state->held) {
        state->held_image = *image;
        nv_pgraph_hold(d, subchannel, 0x400, 0x1ffc, nv_image_settle);
    }
    memcpy(state->pixels + state->held * bytes, pixels, count * bytes);
    state->held += count;
    nv_2d_cursor_t cursor = nv_xy_cursor(d, 0);
    if (cursor.column + state->held >= (cursor.in_size & 0xffff) || state->held > NV_IMAGE_HELD_PIXELS - 8) {
        nv_image_settle(d);
        cursor = nv_xy_cursor(d, 0);
    }
    uint32_t begin, end;
    nv_2d_upload_bytes(&state->held_image, &cursor, state->held, &begin, &end);
    nv_pgraph_hold_bytes(d, begin, end);
}

/* Draws the pixels held of a stretched image. */
static void
nv_image_settle_stretched(nv_t *d)
{
    nv_image_draw_held(d, NV_XY_STRETCHED);
}

/* Holds `count` pixels of a stretched image, as they arrived, and draws them once they complete a row; the pixels of
   a word past the end of its row are dropped there. */
static void
nv_image_hold_stretched(nv_t *d, unsigned subchannel, const nv_2d_stretch_t *stretch, const uint8_t *pixels,
                        unsigned count)
{
    nv_image_state_t *state = &d->graph.image;
    const unsigned    bytes = nv_2d_pixel_bytes(stretch->image.pixels);
    if (!state->held) {
        state->held_stretch = *stretch;
        nv_pgraph_hold(d, subchannel, 0x400, 0x1ffc, nv_image_settle_stretched);
    }
    memcpy(state->pixels + state->held * bytes, pixels, count * bytes);
    state->held += count;
    nv_2d_cursor_t cursor = nv_xy_cursor(d, NV_XY_STRETCHED);
    if (cursor.column + state->held >= (cursor.in_size & 0xffff) || state->held > NV_IMAGE_HELD_PIXELS - 2) {
        nv_image_settle_stretched(d);
        cursor = nv_xy_cursor(d, NV_XY_STRETCHED);
    }
    uint32_t begin = 0, end = 0;
    if (state->held)
        nv_2d_stretch_bytes(&state->held_stretch, &cursor, &begin, &end);
    nv_pgraph_hold_bytes(d, begin, end);
}

/* The image's registers (envytools' pgraph_class_ifc.cc): POINT vertex 4, SIZE_OUT and SIZE_IN as nv_xy_set_size
   keeps them, an indexed image's palette offset DMA_OFFSET_0, which sets VALID bit 22 (MthdPaletteOffset), and its
   index width DVD_FORMAT bits 5:0 (MthdIndexFormat). Each data word passes through MISC32_0, or a pair's high word
   MISC32_1 (MthdIfcData), so a pair's low word waits for its high one there. */
static int
nv_image_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    const int      indexed  = cls->rules & NV_CLASS_INDEXED;
    const unsigned geometry = indexed ? NV4_IIFC_POINT : NV4_IFC_POINT;
    if (indexed && method == NV4_IIFC_INDEX_FORMAT) {
        // INDEX_FORMAT: above 1 is a data error, and bit 0 is taken all the same
        if (data > 1)
            nv_pgraph_data_error(d);
        nv_m2mf_set_dma(d, NV_M2MF_DVD_FORMAT, (nv_m2mf_dma(d, NV_M2MF_DVD_FORMAT) & ~0x3fu) | (data & 1));
        return 1;
    }
    if (indexed && method == NV4_IIFC_LUT_OFFSET) {
        nv_m2mf_set_dma(d, NV_M2MF_OFFSET_0, data);
        nv_pgraph_set_vertex_valid(d, 0, 1u << 22);
        return 1;
    }
    switch (method - geometry) {
        case 0:
            nv_xy_take_point(d, cls, NV_VTX_FIRST | NV_VTX_IMAGE, data);
            return 1;
        case 4:
            nv_xy_set_size(d, cls, NV_XY_SIZE_OUT, data);
            return 1;
        case 8:
            nv_xy_set_size(d, cls, NV_XY_SIZE_IN, data);
            return 1;
        default:
            if (method < NV4_IFC_COLOR)
                return 0;
            break;
    }
    const int      paired = (cls->rules & NV_CLASS_PAIRED) != 0;
    const unsigned half   = paired && (method & 4);
    const uint32_t low    = nv_xy_misc32(d, 0);
    nv_xy_set_data(d, cls, half, data, !paired || half ? NV_XY_DATA_DRAWS : 0);
    const uint32_t  context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned  format    = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    nv_2d_surface_t surface;
    const uint32_t  valid = nv_surface_2d_target(d, context_a, &surface);
    // X8R8G8B8 words into a Y8 surface carry four 8-bit pixels (Detonator 30.82's 8 bpp desktop)
    const int raw_y8 = !indexed && surface.luma && surface.bytes == 1 && format == NV_COLOR_X8R8G8B8;
    // a surface without a format is state the draw lacks, as nv_ctx_can_draw's
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !surface.bytes)
        return 1;

    nv_2d_image_t image;
    uint8_t       pixels[8 * 4];
    if (indexed) {
        const int count = nv4_graph_upload_indexed(d, subchannel, format, data, pixels);
        if (!count) {
            nv_pgraph_settle(d);
            return 0;
        }
        nv_ctx_image(d, context_a, &image);
        image.pixels = nv_image_pixels(format);
        nv_image_hold(d, subchannel, &image, pixels, count);
        return 1;
    }
    if (paired && !half)
        return 1;
    const uint32_t words[] = { low, data };
    nv_ctx_image(d, context_a, &image);
    image.pixels = raw_y8 ? NV_2D_PIXELS_Y8 : nv_image_pixels(format);
    nv_image_word_bytes(words + !paired, 1 + paired, pixels);
    nv_image_hold(d, subchannel, &image, pixels, (1 + paired) * 4 / nv_2d_pixel_bytes(image.pixels));
    return 1;
}

/* The stretched image's registers (envytools' pgraph_class_ifc.cc): SIZE_IN as an image's, DX_DU and DY_DV vertex 5
   with VALID bits 5 and 13 (MthdSifcDiff), the clip the object clip (MthdClipXy, MthdClipRect), and the 12.4 point
   vertex 4's high halves, which also start the rows again (MthdSifcXy). Each data word passes through MISC32_0. */
static int
nv_image_stretched_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    switch (method) {
        case NV4_SIFC_SIZE_IN:
            nv_xy_set_size(d, cls, NV_XY_SIZE_IN, data);
            return 1;
        case NV4_SIFC_DX_DU:
        case NV4_SIFC_DY_DV:
            {
                const unsigned axis = method == NV4_SIFC_DY_DV;
                nv_xy_set_step(d, axis, data);
                nv_pgraph_set_vertex_valid(d, 0, 0x20u << (8 * axis));
                return 1;
            }
        case NV4_SIFC_CLIP_POINT:
            nv_ctx_set_clip(d, cls, 1, 0, data);
            return 1;
        case NV4_SIFC_CLIP_SIZE:
            nv_ctx_set_clip(d, cls, 1, 2, data);
            return 1;
        case NV4_SIFC_POINT12D4:
            nv_xy_set_stretched_point(d, cls, data);
            nv_pgraph_set_vertex_valid(d, 0x80000u, 0x9018u);
            return 1;
        default:
            if (method < NV4_SIFC_COLOR)
                return 0;
            break;
    }

    nv_xy_set_data(d, cls, 0, data, NV_XY_DATA_DRAWS);
    const int32_t  *steps     = nv_xy_vertex(d, 5);
    const uint32_t  context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned  format    = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    nv_2d_surface_t surface;
    const uint32_t  valid = nv_surface_2d_target(d, context_a, &surface);
    // X8R8G8B8 words into a Y8 surface carry four 8-bit pixels, as for class 61 (Detonator 30.82's 8 bpp desktop)
    const int      raw_y8 = surface.luma && surface.bytes == 1 && format == NV_COLOR_X8R8G8B8;
    const unsigned bytes  = surface.bytes;
    const unsigned pitch  = surface.pitch;
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !bytes)
        return 1;
    if (!pitch && !surface.swizzled)
        return 0;

    nv_2d_rect_t clip;
    nv_ctx_object_clip(d, &clip);
    const uint32_t base   = surface.base;
    const uint32_t offset = surface.offset;
    if (base > d->svga.vram_mask)
        return 0;
    const uint32_t limit = MIN(surface.limit, d->svga.vram_mask - base);
    if (offset > limit)
        return 0;
    nv_2d_stretch_t stretch = {
        .clip = {
                 .left   = MAX(0, clip.left),
                 .top    = MAX(0, clip.top),
                 .right  = MIN(nv_2d_surface_width(&surface), clip.right),
                 .bottom = MIN(surface.swizzled ? 1 << surface.log_height : (int) ((limit - offset) / pitch + 1),
                 clip.bottom),
                 },
        .dx_du = steps[0],
        .dy_dv = steps[1],
    };
    uint8_t pixels[4];
    nv_ctx_image(d, context_a, &stretch.image);
    stretch.image.pixels = raw_y8 ? NV_2D_PIXELS_Y8 : nv_image_pixels(format);
    nv_image_word_bytes(&data, 1, pixels);
    nv_image_hold_stretched(d, subchannel, &stretch, pixels, 4 / nv_2d_pixel_bytes(stretch.image.pixels));
    return 1;
}

/* NV3's stretched image from the CPU (36h): 76h's methods, NV1's binds from the TNT2 on (184h chroma, 188h pattern
   18h, 18Ch ROP, 190h beta, 194h destination surface 58h), OPERATION 0-2 and NV1's FORMAT, Y8 at 1 (envytools' Sifc
   with is_new false). */
const nv_class_t nv1_sifc_class = {
    .id               = NV3_SIFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0,     0x1ffc },
    .context          = { 0x184, 0x194  },
    .context_slots    = nv1_context_slots_sifc,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP | NV_XY_SIFC,
    .method           = nv_image_stretched_method
};

/* Image classes draw only through gfx3d, and read palettes through the DMA engine, which synchronizes: on a host GPU no
   method of theirs gives VRAM back. */
/* Class 60: NV10's palette formats on a chip whose 2D takes NV10's formats. */
const nv_class_t nv_iifc_class = {
    .id               = NV4_INDEX_CLASS,
    .format           = NV_FORMAT_INDEXED,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_FORMATS_2D | NV_CLASS_SWIZZLED,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x1a0,
    .context          = { 0x188, 0x19c  },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x3e4,
    .xy               = NV_XY_RENDER,
    .method           = nv_image_method
};

/* NV5's indexed image from the CPU, which NV10 and NV15 keep: class 60h's methods and a colour conversion at 3E0h
   (envytools' pgraph_class_ifc.cc). The TNT has an operation class under this ID. */
const nv_class_t nv5_iifc64_class = {
    .id                = NV5_INDEX_CLASS,
    .format            = NV_FORMAT_INDEXED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x1a0,
    .context           = { 0x188, 0x19c  },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x3e0,
    .operation_method  = 0x3e4,
    .xy                = NV_XY_RENDER,
    .method            = nv_image_method
};

const nv_class_t nv_ifc_class = {
    .id               = NV4_IFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198  },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER,
    .method           = nv_image_method
};

/* NV1's image from the CPU (21h): 61h's methods, 32 pixel words at 400h-47Ch, NV1's binds from the TNT2 on (184h
   chroma, 188h clip, 18Ch pattern 18h, 190h ROP, 194h beta, 198h destination surface 58h), OPERATION 0-2 and NV1's
   FORMAT, Y8 at 1 (envytools' Ifc with is_new false). */
const nv_class_t nv1_ifc_class = {
    .id               = NV1_IFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0,     0x1ffc },
    .context          = { 0x184, 0x198  },
    .context_slots    = nv1_context_slots_ifc,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER,
    .method           = nv_image_method
};

/* NV5's image from the CPU, which NV10 and NV15 keep: class 61h's methods and a colour conversion at 2F8h. */
const nv_class_t nv5_ifc65_class = {
    .id                = NV5_IFC_CLASS,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198  },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .xy                = NV_XY_RENDER,
    .method            = nv_image_method
};

const nv_class_t nv10_ifc8a_class = {
    .id                = NV10_IFC_CLASS,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC | NV_CLASS_WAIT_IDLE | NV_CLASS_PAIRED,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198  },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .xy                = NV_XY_RENDER | NV_XY_IFC_8A,
    .method            = nv_image_method
};

/* NV5's stretched image from the CPU, which NV10 and NV15 keep: class 76h's methods and a colour conversion at
   2F8h. */
const nv_class_t nv5_sifc66_class = {
    .id                = NV5_SIFC_CLASS,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA,
    .gpu_safe          = { 0,     0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194  },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .xy                = NV_XY_RENDER | NV_XY_OCLIP | NV_XY_SIFC,
    .method            = nv_image_stretched_method
};

/* NV4's stretched image from the CPU: NV5's class 66h without its colour conversion. */
const nv_class_t nv_sifc76_class = {
    .id               = NV4_SIFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA,
    .gpu_safe         = { 0,     0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x184, 0x194  },
    .context_slots    = nv10_context_slots_image,
    .operation_method = 0x2fc,
    .xy               = NV_XY_RENDER | NV_XY_OCLIP | NV_XY_SIFC,
    .method           = nv_image_stretched_method
};
