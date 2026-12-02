/*
 * 86Box NVIDIA NV4 to NV15 image uploads: IFC, indexed IFC and SIFC.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

/* The image cursor, which the texture upload class 7Bh moves too. */
nv_2d_cursor_t *
nv_image_cursor(nv_t *d)
{
    return &d->graph.image.cursor;
}

/* The pixels of an image that arrive in `format`. */
static unsigned
nv_image_pixels(unsigned format)
{
    return format == 0xa ? NV_2D_PIXELS_R5G6B5 : format == 0xe ? NV_2D_PIXELS_X8R8G8B8 : NV_2D_PIXELS_A8R8G8B8;
}

/* Fetches the palette entries the 8- or 4-bit indices of `data` pick into `entries`, their bytes as the palette holds
   them. Returns how many, 0 when a fetch fails. */
static int
nv4_graph_upload_indexed(nv_t *d, unsigned subchannel, unsigned format, uint32_t data, uint8_t *entries)
{
    const nv_image_state_t *state = &d->graph.image;
    nv_dma_t dma;
    if (!nv_dma_load(d, nv_pgraph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;

    const unsigned bits = state->index_format ? 4 : 8;
    const unsigned pixels = 32 / bits;
    const unsigned index_mask = (1u << bits) - 1;
    const unsigned entry_bytes = nv_2d_pixel_bytes(nv_image_pixels(format));
    for (unsigned i = 0; i < pixels; i++) {
        // I4 consumes the high nibble of each little-endian byte first.
        const unsigned shift = bits == 4 ? (i * 4) ^ 4 : i * 8;
        const unsigned index = (data >> shift) & index_mask;
        const uint64_t offset = (uint64_t) state->palette_offset + index * entry_bytes;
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

/* Draws the pixels held of an image. */
static void
nv_image_settle(nv_t *d)
{
    nv_image_state_t *state = &d->graph.image;
    if (state->held) {
        nv_2d_upload(d, &state->held_image, &state->cursor, state->pixels, state->held);
        state->held = 0;
    }
}

/* Holds `count` pixels of an image drawn into `image`, as they arrived, and draws them once they complete a row. */
static void
nv_image_hold(nv_t *d, unsigned subchannel, const nv_2d_image_t *image, const uint8_t *pixels, unsigned count)
{
    nv_image_state_t *state = &d->graph.image;
    const unsigned bytes = nv_2d_pixel_bytes(image->pixels);
    if (!state->held) {
        state->held_image = *image;
        nv_pgraph_hold(d, subchannel, 0x400, 0x1ffc, nv_image_settle);
    }
    memcpy(state->pixels + state->held * bytes, pixels, count * bytes);
    state->held += count;
    if (state->cursor.column + state->held >= (state->cursor.in_size & 0xffff) ||
        state->held > NV_IMAGE_HELD_PIXELS - 8)
        nv_image_settle(d);
    uint32_t begin, end;
    nv_2d_upload_bytes(&state->held_image, &state->cursor, state->held, &begin, &end);
    nv_pgraph_hold_bytes(d, begin, end);
}

/* Draws the pixels held of a stretched image. */
static void
nv_image_settle_stretched(nv_t *d)
{
    nv_image_state_t *state = &d->graph.image;
    if (state->held) {
        nv_2d_stretch(d, &state->held_stretch, &state->stretched.cursor, state->pixels, state->held);
        state->held = 0;
    }
}

/* Holds `count` pixels of a stretched image, as they arrived, and draws them once they complete a row; the pixels of
   a word past the end of its row are dropped there. */
static void
nv_image_hold_stretched(nv_t *d, unsigned subchannel, const nv_2d_stretch_t *stretch, const uint8_t *pixels,
                        unsigned count)
{
    nv_image_state_t *state = &d->graph.image;
    const nv_2d_cursor_t *cursor = &state->stretched.cursor;
    const unsigned bytes = nv_2d_pixel_bytes(stretch->image.pixels);
    if (!state->held) {
        state->held_stretch = *stretch;
        nv_pgraph_hold(d, subchannel, 0x400, 0x1ffc, nv_image_settle_stretched);
    }
    memcpy(state->pixels + state->held * bytes, pixels, count * bytes);
    state->held += count;
    if (cursor->column + state->held >= (cursor->in_size & 0xffff) || state->held > NV_IMAGE_HELD_PIXELS - 2)
        nv_image_settle_stretched(d);
    uint32_t begin = 0, end = 0;
    if (state->held)
        nv_2d_stretch_bytes(&state->held_stretch, cursor, &begin, &end);
    nv_pgraph_hold_bytes(d, begin, end);
}

static int
nv_image_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_image_state_t *state = &d->graph.image;
    const int indexed = cls->rules & NV_CLASS_INDEXED;
    const unsigned geometry = indexed ? 0x3f4 : 0x304;
    if (indexed && method == 0x3ec && data <= 1) {
        state->index_format = data;
        return 1;
    }
    if (indexed && method == 0x3f0) {
        state->palette_offset = data;
        return 1;
    }
    switch (method - geometry) {
        case 0:
            state->cursor.point = data;
            return 1;
        case 4:
            state->cursor.out_size = data;
            return 1;
        case 8:
            state->cursor.in_size = data;
            state->cursor.column = state->cursor.row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned operation = (context_a >> 15) & 7;
    nv_2d_combine_t combine;
    nv_ctx_combine(d, context_a, &combine);
    const unsigned rop = combine.rop;
    const unsigned surface_format = nv_surface_formats(d) & 0xf;
    const int raw_y32 = surface_format == 0xd && format == 0xd && rop == 0xcc && operation < 4;
    const int legacy_format = (format == (indexed ? 0xe : 0xa) && surface_format == 5) ||
                              ((cls->rules & NV_CLASS_IFC_XRGB) && ((format == 0xe && surface_format == 7) || raw_y32));
    const int legacy = legacy_format &&
                       !(context_a & 0x1000) && (operation == 0 || operation == 1 || operation == 3);
    const int native = (cls->rules & NV_CLASS_NATIVE_IFC) ||
                       ((cls->rules & NV_CLASS_FORMATS_2D) && d->chip->graph_2d_formats);
    const int raw_y8 = !indexed && surface_format == 1 && format == 0xe && operation < 4;
    const int native_format = raw_y32 || ((format == 0xa || format == 0xd || format == 0xe) &&
                              (surface_format == 5 || surface_format == 7 || surface_format == 0xc));
    if (!(context_a & nv_surface_2d_bound_mask(d)) || (context_a & 0x4000) ||
        (!legacy && !(native && (native_format || raw_y8) && operation <= 5 && operation != 2)) ||
        (nv_pgraph_valid(d) & 0x101) != 0x101)
        return 0;

    nv_2d_image_t image;
    uint8_t pixels[8 * 4];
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
    const int paired = (cls->rules & NV_CLASS_PAIRED) != 0;
    if (paired && !(method & 4)) {
        state->low = data;
        return 1;
    }
    const uint32_t words[] = { state->low, data };
    nv_ctx_image(d, context_a, &image);
    image.pixels = raw_y8 ? NV_2D_PIXELS_Y8 : nv_image_pixels(format);
    nv_image_word_bytes(words + !paired, 1 + paired, pixels);
    nv_image_hold(d, subchannel, &image, pixels, (1 + paired) * 4 / nv_2d_pixel_bytes(image.pixels));
    return 1;
}

static int
nv10_image_stretched_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_stretched_image_t *image = &d->graph.image.stretched;
    switch (method) {
        case 0x304: image->cursor.in_size = data; return 1;
        case 0x308: image->dx_du = data; return 1;
        case 0x30c: image->dy_dv = data; return 1;
        case 0x310: image->clip_point = data; return 1;
        case 0x314: image->clip_size = data; return 1;
        case 0x318:
            image->cursor.point = data;
            image->cursor.column = image->cursor.row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }

    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination = nv_surface_formats(d) & 0xf;
    const unsigned bytes = destination == 5 ? 2 : 4;
    nv_2d_surface_t surface;
    nv_surface_linear(d, 0, bytes, &surface);
    const unsigned pitch = surface.pitch;
    if ((context_a & 0x02004000) != 0x02000000 || (nv_pgraph_valid(d) & 0x101) != 0x101 ||
        operation == 2 || operation > 5 || !pitch || image->dx_du <= 0 || image->dy_dv <= 0 ||
        (destination != 5 && destination != 7 && destination != 0xc) ||
        (format != 0xa && format != 0xd && format != 0xe))
        return 0;

    const int clip_x = (int16_t) image->clip_point;
    const int clip_y = (int16_t) (image->clip_point >> 16);
    const uint32_t base = surface.base;
    const uint32_t offset = surface.offset;
    if (base > d->svga.vram_mask)
        return 0;
    const uint32_t limit = MIN(surface.limit, d->svga.vram_mask - base);
    if (offset > limit)
        return 0;
    nv_2d_stretch_t stretch = {
        .clip  = {
            .left   = MAX(0, clip_x),
            .top    = MAX(0, clip_y),
            .right  = MIN((int) (pitch / bytes), clip_x + (int) (image->clip_size & 0xffff)),
            .bottom = MIN((int) ((limit - offset) / pitch + 1), clip_y + (int) (image->clip_size >> 16)),
        },
        .dx_du = image->dx_du,
        .dy_dv = image->dy_dv,
    };
    uint8_t pixels[4];
    nv_ctx_image(d, context_a, &stretch.image);
    stretch.image.pixels = nv_image_pixels(format);
    nv_image_word_bytes(&data, 1, pixels);
    nv_image_hold_stretched(d, subchannel, &stretch, pixels, 4 / nv_2d_pixel_bytes(stretch.image.pixels));
    return 1;
}

/* Image classes draw only through gfx3d, and read palettes through the DMA engine, which synchronizes: on a host GPU no
   method of theirs gives VRAM back. */
const nv_class_t nv_iifc_class = {
    .id       = 0x60,
    .format   = NV_FORMAT_INDEXED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method   = nv_image_method
};

/* NV4's and NV5's class 60: NV10's palette formats on a chip whose 2D takes NV10's formats. */
const nv_class_t nv4_iifc_class = {
    .id       = 0x60,
    .format   = NV_FORMAT_INDEXED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_FORMATS_2D,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method   = nv_image_method
};

/* NV4 and NV5 take the NV10 class as an NV4 indexed image (current behaviour). */
const nv_class_t nv4_iifc64_class = {
    .id       = 0x64,
    .format   = NV_FORMAT_INDEXED,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method   = nv_image_method
};

const nv_class_t nv10_iifc64_class = {
    .id                = 0x64,
    .format            = NV_FORMAT_INDEXED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x1a0,
    .context           = { 0x188, 0x19c },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x3e0,
    .operation_method  = 0x3e4,
    .software          = { { 0x188, 0x1a0 }, { 0x3e0, 0x3e4 } },
    .method            = nv_image_method
};

const nv_class_t nv4_ifc_class = {
    .id       = 0x61,
    .format   = NV_FORMAT_UPLOAD,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method   = nv_image_method
};

const nv_class_t nv10_ifc_class = {
    .id               = 0x61,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_IFC_XRGB,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .software         = { { 0x184, 0x19c }, { 0x2fc, 0x2fc } },
    .method           = nv_image_method
};

/* NV4 and NV5 take only the format method of the NV10 class (current behaviour). */
const nv_class_t nv4_ifc65_class = {
    .id       = 0x65,
    .format   = NV_FORMAT_UPLOAD,
    .gpu_safe = { 0, 0x1ffc }
};

const nv_class_t nv10_ifc65_class = {
    .id                = 0x65,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198 },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv_image_method
};

const nv_class_t nv10_ifc8a_class = {
    .id                = 0x8a,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_NATIVE_IFC | NV_CLASS_WAIT_IDLE | NV_CLASS_PAIRED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x19c,
    .context           = { 0x184, 0x198 },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv_image_method
};

/* NV4 and NV5 bind the notifier of the NV10 class and take its format method (current behaviour). */
const nv_class_t nv4_sifc66_class = {
    .id       = 0x66,
    .format   = NV_FORMAT_UPLOAD,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc }
};

const nv_class_t nv10_sifc66_class = {
    .id                = 0x66,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv10_image_stretched_method
};

const nv_class_t nv_sifc76_class = {
    .id       = 0x76,
    .format   = NV_FORMAT_UPLOAD,
    .rules    = NV_CLASS_NOTIFY_DMA,
    .gpu_safe = { 0, 0x1ffc },
    .software = { { 0x184, 0x198 }, { 0x2f8, 0x2fc } }
};
