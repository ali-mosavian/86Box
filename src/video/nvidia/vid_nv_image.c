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

/* SIZE_IN of an image from the CPU or a texture upload: the cursor starts again at its first pixel, and vertex 3 holds
   the width and the height negated (envytools' MthdIfcSize). */
void
nv_image_set_size(nv_t *d, uint32_t data)
{
    nv_image_state_t *state = &d->graph.image;
    state->cursor.in_size = data;
    state->cursor.column = state->cursor.row = 0;
    state->vertex3[0] = data & 0xffff;
    state->vertex3[1] = -(data >> 16);
}

/* Sets the low (`half` 0) or high 16 bits of `word`. */
static void
nv_image_set_half(uint32_t *word, unsigned half, uint32_t value)
{
    const unsigned shift = half * 16;
    *word = (*word & ~(0xffffu << shift)) | (value & 0xffff) << shift;
}

/* The image cursor as vertices 3-7 of the vertex RAM hold it (X at 40040Ch + 4i, Y at 40048Ch + 4i), after
   envytools' MthdIfcSize and MthdVtxXy: SIZE_IN at vertex 3 (the width, the height negated) and the height again at
   vertex 7's Y, POINT at vertex 4, SIZE_OUT at vertex 5. envytools leaves open where NV4 counts the pixels; the
   emulator keeps the next one's column and row at vertex 6. NVIDIA's resource managers save these words with a
   channel and write them back when it returns, so an image goes on where its channel stopped. */
uint32_t
nv_image_register_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_2d_cursor_t *cursor = &d->graph.image.cursor;
    const unsigned        axis   = (addr >> 7) & 1;
    nv_pgraph_settle(d);
    switch ((addr >> 2) & 0x1f) {
        case 3: return d->graph.image.vertex3[axis];
        case 4: return (uint32_t) (int16_t) (cursor->point >> (axis * 16));
        case 5: return (cursor->out_size >> (axis * 16)) & 0xffff;
        case 6: return axis ? cursor->row : cursor->column;
        default: return cursor->in_size >> 16; /* vertex 7's Y */
    }
}

void
nv_image_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_2d_cursor_t *cursor = &d->graph.image.cursor;
    const unsigned  axis   = (addr >> 7) & 1;
    nv_pgraph_settle(d);
    switch ((addr >> 2) & 0x1f) {
        case 3:
            d->graph.image.vertex3[axis] = value;
            nv_image_set_half(&cursor->in_size, axis, axis ? -value : value);
            return;
        case 4: nv_image_set_half(&cursor->point, axis, value); return;
        case 5: nv_image_set_half(&cursor->out_size, axis, value); return;
        case 6: *(axis ? &cursor->row : &cursor->column) = value; return;
        default: nv_image_set_half(&cursor->in_size, 1, value); return;
    }
}

/* The pixels of an image that arrive in `format`: NV1's Y8 four to a word, as envytools' MthdIfcData swaps their
   bytes. */
static unsigned
nv_image_pixels(unsigned format)
{
    switch (format) {
        case NV_COLOR_Y8: return NV_2D_PIXELS_Y8;
        case NV_COLOR_A1R5G5B5: return NV_2D_PIXELS_A1R5G5B5;
        case NV_COLOR_X1R5G5B5: return NV_2D_PIXELS_X1R5G5B5;
        case NV_COLOR_R5G6B5: return NV_2D_PIXELS_R5G6B5;
        case NV_COLOR_X8R8G8B8: return NV_2D_PIXELS_X8R8G8B8;
        default: return NV_2D_PIXELS_A8R8G8B8;
    }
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
    const unsigned geometry = indexed ? NV4_IIFC_POINT : NV4_IFC_POINT;
    if (indexed && method == NV4_IIFC_INDEX_FORMAT) {
        // INDEX_FORMAT (envytools' MthdIndexFormat): above 1 is a data error, and bit 0 is taken all the same
        if (data > 1)
            nv_pgraph_data_error(d);
        state->index_format = data & 1;
        return 1;
    }
    if (indexed && method == NV4_IIFC_LUT_OFFSET) {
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
            nv_image_set_size(d, data);
            return 1;
        default:
            if (method < NV4_IFC_COLOR)
                return 0;
            break;
    }
    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    nv_2d_surface_t surface;
    const uint32_t valid = nv_surface_2d_target(d, context_a, &surface);
    // X8R8G8B8 words into a Y8 surface carry four 8-bit pixels (Detonator 30.82's 8 bpp desktop)
    const int raw_y8 = !indexed && surface.luma && surface.bytes == 1 && format == NV_COLOR_X8R8G8B8;
    // a surface without a format is state the draw lacks, as nv_ctx_can_draw's
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !surface.bytes)
        return 1;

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
nv_image_stretched_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_stretched_image_t *image = &d->graph.image.stretched;
    switch (method) {
        case NV4_SIFC_SIZE_IN: image->cursor.in_size = data; return 1;
        case NV4_SIFC_DX_DU: image->dx_du = data; return 1;
        case NV4_SIFC_DY_DV: image->dy_dv = data; return 1;
        case NV4_SIFC_CLIP_POINT: image->clip_point = data; return 1;
        case NV4_SIFC_CLIP_SIZE: image->clip_size = data; return 1;
        case NV4_SIFC_POINT12D4:
            image->cursor.point = data;
            image->cursor.column = image->cursor.row = 0;
            return 1;
        default:
            if (method < NV4_SIFC_COLOR)
                return 0;
            break;
    }

    const uint32_t context_a = nv_pgraph_object(d, subchannel)[0];
    const unsigned format = (nv_pgraph_object(d, subchannel)[1] >> 8) & 0x3f;
    nv_2d_surface_t surface;
    const uint32_t valid = nv_surface_2d_target(d, context_a, &surface);
    // X8R8G8B8 words into a Y8 surface carry four 8-bit pixels, as for class 61 (Detonator 30.82's 8 bpp desktop)
    const int raw_y8 = surface.luma && surface.bytes == 1 && format == NV_COLOR_X8R8G8B8;
    const unsigned bytes = surface.bytes;
    const unsigned pitch = surface.pitch;
    if (!nv_ctx_can_draw(d, context_a, nv_surface_2d_bound_mask(d), valid, format) || !bytes)
        return 1;
    if (!pitch && !surface.swizzled)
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
            .right  = MIN(nv_2d_surface_width(&surface), clip_x + (int) (image->clip_size & 0xffff)),
            .bottom = MIN(surface.swizzled ? 1 << surface.log_height : (int) ((limit - offset) / pitch + 1),
                          clip_y + (int) (image->clip_size >> 16)),
        },
        .dx_du = image->dx_du,
        .dy_dv = image->dy_dv,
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
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x184, 0x194 },
    .context_slots    = nv1_context_slots_sifc,
    .operation_method = 0x2fc,
    .method           = nv_image_stretched_method
};

/* Image classes draw only through gfx3d, and read palettes through the DMA engine, which synchronizes: on a host GPU no
   method of theirs gives VRAM back. */
/* Class 60: NV10's palette formats on a chip whose 2D takes NV10's formats. */
const nv_class_t nv_iifc_class = {
    .id               = NV4_INDEX_CLASS,
    .format           = NV_FORMAT_INDEXED,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_FORMATS_2D | NV_CLASS_SWIZZLED,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x1a0,
    .context          = { 0x188, 0x19c },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x3e4,
    .method           = nv_image_method
};

/* NV5's indexed image from the CPU, which NV10 and NV15 keep: class 60h's methods and a colour conversion at 3E0h
   (envytools' pgraph_class_ifc.cc). The TNT has an operation class under this ID. */
const nv_class_t nv5_iifc64_class = {
    .id                = NV5_INDEX_CLASS,
    .format            = NV_FORMAT_INDEXED,
    .rules             = NV_CLASS_NOTIFY_DMA | NV_CLASS_DMA_A | NV_CLASS_INDEXED | NV_CLASS_NATIVE_IFC | NV_CLASS_SWIZZLED,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x1a0,
    .context           = { 0x188, 0x19c },
    .context_slots     = nv10_context_slots_ifc,
    .conversion_method = 0x3e0,
    .operation_method  = 0x3e4,
    .method            = nv_image_method
};

const nv_class_t nv_ifc_class = {
    .id               = NV4_IFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x19c,
    .context          = { 0x184, 0x198 },
    .context_slots    = nv10_context_slots_ifc,
    .operation_method = 0x2fc,
    .method           = nv_image_method
};

/* NV1's image from the CPU (21h): 61h's methods, 32 pixel words at 400h-47Ch, NV1's binds from the TNT2 on (184h
   chroma, 188h clip, 18Ch pattern 18h, 190h ROP, 194h beta, 198h destination surface 58h), OPERATION 0-2 and NV1's
   FORMAT, Y8 at 1 (envytools' Ifc with is_new false). */
const nv_class_t nv1_ifc_class = {
    .id               = NV1_IFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA | NV_CLASS_FORMATS_2D | NV_CLASS_NV1_STYLE,
    .gpu_safe         = { 0, 0x1ffc },
    .context          = { 0x184, 0x198 },
    .context_slots    = nv1_context_slots_ifc,
    .operation_method = 0x2fc,
    .method           = nv_image_method
};

/* NV5's image from the CPU, which NV10 and NV15 keep: class 61h's methods and a colour conversion at 2F8h. */
const nv_class_t nv5_ifc65_class = {
    .id                = NV5_IFC_CLASS,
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
    .id                = NV10_IFC_CLASS,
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

/* NV5's stretched image from the CPU, which NV10 and NV15 keep: class 76h's methods and a colour conversion at
   2F8h. */
const nv_class_t nv5_sifc66_class = {
    .id                = NV5_SIFC_CLASS,
    .format            = NV_FORMAT_UPLOAD,
    .rules             = NV_CLASS_NOTIFY_DMA,
    .gpu_safe          = { 0, 0x1ffc },
    .surface2d_method  = 0x198,
    .context           = { 0x184, 0x194 },
    .context_slots     = nv10_context_slots_image,
    .conversion_method = 0x2f8,
    .operation_method  = 0x2fc,
    .method            = nv_image_stretched_method
};

/* NV4's stretched image from the CPU: NV5's class 66h without its colour conversion. */
const nv_class_t nv_sifc76_class = {
    .id               = NV4_SIFC_CLASS,
    .format           = NV_FORMAT_UPLOAD,
    .rules            = NV_CLASS_NOTIFY_DMA,
    .gpu_safe         = { 0, 0x1ffc },
    .surface2d_method = 0x198,
    .context          = { 0x184, 0x194 },
    .context_slots    = nv10_context_slots_image,
    .operation_method = 0x2fc,
    .method           = nv_image_stretched_method
};
