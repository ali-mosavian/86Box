/*
 * 86Box NVIDIA NV4 to NV15 2D executor: fills, lines, triangles, blits,
 * monochrome expansion, image and texel uploads, scaled images and
 * memory-to-memory copies.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

uint32_t
nv_2d_rgb565_to_rgb888(uint16_t color)
{
    const unsigned red = color >> 11;
    const unsigned green = (color >> 5) & 63;
    const unsigned blue = color & 31;
    return ((red << 3) | (red >> 2)) << 16 |
           ((green << 2) | (green >> 4)) << 8 |
           (blue << 3) | (blue >> 2);
}

uint16_t
nv_2d_rgb888_to_rgb565(uint32_t color)
{
    return ((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f);
}

static uint32_t
nv_2d_pattern(const nv_2d_pattern_t *pattern, unsigned x, unsigned y, unsigned bytes)
{
    unsigned bit = ((y & 7) << 3) | (x & 7);
    if ((pattern->config & 3) == 1)
        bit = x & 63;
    else if ((pattern->config & 3) == 2)
        bit = y & 63;
    if (pattern->config & 0x10) {
        const uint32_t color = pattern->colors[bit];
        return bytes == 2 ? nv_2d_rgb888_to_rgb565(color) : color;
    }
    return pattern->color[(pattern->bitmap[bit >> 5] >> (bit & 31)) & 1];
}

static uint32_t
nv4_rop2(unsigned rop, uint32_t source, uint32_t destination)
{
    return ((rop & 1) ? ~source & ~destination : 0) |
           ((rop & 2) ? ~source &  destination : 0) |
           ((rop & 4) ?  source & ~destination : 0) |
           ((rop & 8) ?  source &  destination : 0);
}

static uint32_t
nv_2d_rop(const nv_2d_pattern_t *pattern, int x, int y, unsigned bytes, uint32_t source, uint32_t destination,
          unsigned rop)
{
    uint32_t value = nv4_rop2(rop, source, destination);
    if ((rop >> 4) != (rop & 0xf)) {
        const uint32_t bits = nv_2d_pattern(pattern, x, y, bytes);
        value ^= (value ^ nv4_rop2(rop >> 4, source, destination)) & bits;
    }
    return value;
}

/* The VRAM address of pixel (x, y) of a linear surface, if the surface holds it. */
static int
nv_2d_address(const nv_t *d, const nv_2d_surface_t *surface, int x, int y, uint32_t *address)
{
    const unsigned bytes = surface->bytes;
    const unsigned pitch = surface->pitch;
    if (x < 0 || y < 0 || x >= (int) (pitch / bytes))
        return 0;
    const uint64_t offset = surface->offset + (uint64_t) y * pitch + x * bytes;
    const uint64_t base = surface->base + offset;
    if (offset + bytes - 1 > surface->limit || base + bytes - 1 > d->svga.vram_mask)
        return 0;
    *address = base;
    return 1;
}

static uint32_t
nv_2d_read(nv_t *d, uint32_t address, unsigned bytes)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < bytes; lane++)
        value |= (uint32_t) nv_pfb_graph_readb(d, address + lane) << (lane * 8);
    return value;
}

static void
nv_2d_write(nv_t *d, uint32_t address, unsigned bytes, uint32_t value)
{
    for (unsigned lane = 0; lane < bytes; lane++)
        nv_pfb_graph_writeb(d, address + lane, value >> (lane * 8));
}

static int
nv_2d_keyed(const nv_2d_key_t *key, uint32_t color)
{
    return key->enabled && !((color ^ key->color) & key->mask);
}

static void
nv_2d_write_rop(nv_t *d, const nv_2d_surface_t *surface, const nv_2d_pattern_t *pattern, int x, int y,
                uint32_t source, unsigned rop)
{
    uint32_t address;
    if (!nv_2d_address(d, surface, x, y, &address))
        return;
    uint32_t value = source;
    if (rop != 0xcc)
        value = nv_2d_rop(pattern, x, y, surface->bytes, source, nv_2d_read(d, address, surface->bytes), rop);
    nv_2d_write(d, address, surface->bytes, value);
}

static uint32_t
nv10_graph_premultiplied_pixel(uint32_t source, uint32_t factor, uint32_t destination, int blend)
{
    const unsigned alpha = ((source >> 24) * (factor >> 24) + 127) / 255;
    uint32_t result = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        unsigned value = (((source >> lane) & 255) * ((factor >> lane) & 255) + 127) / 255;
        if (blend)
            value += (((destination >> lane) & 255) * (255 - alpha) + 127) / 255;
        result |= (uint32_t) MIN(value, 255u) << lane;
    }
    return result;
}

/* Writes A8R8G8B8 `color`, or a raw Y8 or Y32 value, to pixel (x, y) of an image. */
static void
nv_2d_write_image(nv_t *d, const nv_2d_image_t *image, int x, int y, uint32_t color)
{
    if (image->clipped && (x < image->clip.left || y < image->clip.top ||
                           image->clip.right <= x || image->clip.bottom <= y))
        return;
    const nv_2d_combine_t *combine = &image->combine;
    const unsigned bytes = image->surface.bytes;
    uint32_t address;
    if (!nv_2d_address(d, &image->surface, x, y, &address))
        return;
    const uint32_t rgb = bytes == 2 ? nv_2d_rgb888_to_rgb565(color) : color;
    if (nv_2d_keyed(&image->key, rgb))
        return;
    uint32_t result = rgb;
    if (combine->mode != NV_2D_ROP) {
        const unsigned blend = combine->mode == NV_2D_BLEND;
        const uint32_t dest = blend ? nv_2d_read(d, address, bytes) : 0;
        const uint32_t old = bytes == 2 ? nv_2d_rgb565_to_rgb888(dest) | 0xff000000u : dest;
        result = nv10_graph_premultiplied_pixel(color, combine->beta4, old, blend);
        if (bytes == 2)
            result = nv_2d_rgb888_to_rgb565(result);
    } else if (combine->rop != 0xcc) {
        result = nv_2d_rop(combine->pattern, x, y, bytes, rgb, nv_2d_read(d, address, bytes), combine->rop);
    }
    nv_2d_write(d, address, bytes, result);
}

static void
nv4_graph_copy_solid_rows(nv_t *d, uint32_t start, unsigned pitch, unsigned row_bytes, unsigned rows,
                          unsigned bytes_per_pixel, uint32_t value)
{
    uint8_t pattern[NV10_TILE_BLOCK];
    for (unsigned i = 0; i < bytes_per_pixel; ++i)
        pattern[i] = value >> (i * 8);
    for (unsigned length = bytes_per_pixel; length < sizeof(pattern); length *= 2)
        memcpy(pattern + length, pattern, length);

    const int uniform = value == 0 || (bytes_per_pixel == 2 ? (uint16_t) value == 0xffff : value == 0xffffffff);
    const uint8_t frame = d->svga.monitor->mon_changeframecount;
    for (unsigned row = 0; row < rows; ++row) {
        const uint32_t first = start + row * pitch;
        for (unsigned written = 0; written < row_bytes;) {
            uint32_t address = first + written;
            const unsigned span = nv_pfb_graph_span(d, &address, row_bytes - written);
            const unsigned count = uniform ? span : MIN(span, sizeof(pattern));
            uint8_t *dest = d->svga.vram + address;
            if (uniform)
                memset(dest, value & 0xff, count);
            else
                memcpy(dest, pattern, count);
            const unsigned first_page = address >> 12;
            const unsigned last_page = (address + count - 1) >> 12;
            memset(d->svga.changedvram + first_page, frame, last_page - first_page + 1);
            written += count;
        }
    }
}

int
nv_2d_fill(nv_t *d, const nv_2d_fill_t *fill, nv_2d_rect_t rect)
{
    const nv_2d_surface_t *surface = &fill->surface;
    const unsigned bytes_per_pixel = surface->bytes;
    if (!bytes_per_pixel)
        return 0;
    const unsigned pitch = surface->pitch;
    const uint32_t source = fill->color;
    const unsigned rop = fill->rop;
    const int use_pattern = (rop >> 4) != (rop & 0xf);
    const int left = MAX(rect.left, 0);
    const int top = MAX(rect.top, 0);
    const int bottom = rect.bottom;
    int right = rect.right;
    if (!fill->past_pitch && right > (int) (pitch / bytes_per_pixel))
        right = pitch / bytes_per_pixel;
    if (left >= right || top >= bottom)
        return 1;

    const uint32_t offset = surface->offset;
    const uint32_t base = surface->base;
    const uint64_t last = offset + (uint64_t) (bottom - 1) * pitch + right * bytes_per_pixel - 1;
    if (last > surface->limit || last + base > d->svga.vram_mask)
        return 0;

    const uint64_t pixels = (uint64_t) (right - left) * (bottom - top);
    if (nv_gfx3d_deferred(d)) {
        if ((rop == 0 || rop == 0xcc) &&
            nv_gfx3d_fill(d, base + offset, pitch, bytes_per_pixel, left, top, right, bottom, rop ? source : 0)) {
            nv10_pgraph_charge(d, pixels, pixels * bytes_per_pixel);
            d->svga.fullchange = d->svga.monitor->mon_changeframecount;
            return 1;
        }
        nv_gfx3d_release(d);
    }
    if (rop == 0 || rop == 0xcc) {
        nv10_pgraph_charge(d, pixels, bytes_per_pixel * pixels);
        nv4_graph_copy_solid_rows(d, base + offset + top * pitch + left * bytes_per_pixel, pitch,
                                  (right - left) * bytes_per_pixel, bottom - top,
                                  bytes_per_pixel, rop ? source : 0);
        return 1;
    }

    uint32_t truth[4];
    for (unsigned i = 0; i < 4; i++) {
        // ROP index order is pattern, source, destination.
        const unsigned entry = (i / 2) * 4 + (i % 2);
        truth[i] = ((rop & (1u << entry)) ? ~source : 0) |
                   ((rop & (4u << entry)) ? source : 0);
    }
    const int use_destination = truth[0] != truth[1] || truth[2] != truth[3];
    nv10_pgraph_charge(d, pixels, pixels * bytes_per_pixel * (1 + use_destination));
    for (int row = top; row < bottom; row++) {
        uint32_t addr = base + offset + row * pitch + left * bytes_per_pixel;
        for (int col = left; col < right; col++, addr += bytes_per_pixel) {
            uint32_t old = 0;
            if (use_destination) {
                for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                    old |= (uint32_t) nv_pfb_graph_readb(d, addr + lane) << (lane * 8);
            }
            uint32_t value = truth[0] ^ ((truth[0] ^ truth[1]) & old);
            if (use_pattern) {
                const uint32_t pattern = nv_2d_pattern(fill->pattern, col, row, bytes_per_pixel);
                const uint32_t high = truth[2] ^ ((truth[2] ^ truth[3]) & old);
                value ^= (value ^ high) & pattern;
            }
            for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                nv_pfb_graph_writeb(d, addr + lane, value >> (lane * 8));
        }
    }
    return 1;
}

int
nv_2d_line(nv_t *d, const nv_2d_fill_t *fill, const int32_t from[2], const int32_t to[2], const nv_2d_rect_t *bounds)
{
    const int32_t x = from[0];
    const int32_t y = from[1];
    const int32_t end_x = to[0];
    const int32_t end_y = to[1];
    const uint64_t dx = llabs((int64_t) end_x - x);
    const uint64_t dy = llabs((int64_t) end_y - y);
    const int step_x = x < end_x ? 1 : -1;
    const int step_y = y < end_y ? 1 : -1;
    const int clip[] = { bounds->left, bounds->top, bounds->right, bounds->bottom };
    if (!dx && !dy)
        return 1;
    if (!dx || !dy) {
        // The second endpoint belongs to the next segment.
        const int64_t last_x = dx ? end_x - step_x : x;
        const int64_t last_y = dy ? end_y - step_y : y;
        const nv_2d_rect_t rect = {
            .left   = MAX(clip[0], MIN(x, last_x)),
            .top    = MAX(clip[1], MIN(y, last_y)),
            .right  = MIN(clip[2], MAX(x, last_x) + 1),
            .bottom = MIN(clip[3], MAX(y, last_y) + 1),
        };
        return nv_2d_fill(d, fill, rect);
    }

    const unsigned axis = dy > dx;
    const int64_t major = axis ? y : x;
    const int64_t minor = axis ? x : y;
    const int step_major = axis ? step_y : step_x;
    const int step_minor = axis ? step_x : step_y;
    const int64_t length = axis ? dy : dx;
    const uint64_t rise = axis ? dx : dy;
    // Evaluate the Bresenham sequence only where the major axis meets the clip.
    const int64_t first = step_major > 0 ? clip[axis] - major : major - clip[axis + 2] + 1;
    const int64_t end = step_major > 0 ? clip[axis + 2] - major : major - clip[axis] + 1;
    for (int64_t i = MAX(0, first); i < MIN(length, end); i++) {
        const int64_t current_minor = minor + step_minor * (int64_t) ((rise * i + length / 2) / length);
        if (current_minor < clip[axis ^ 1] || current_minor >= clip[(axis ^ 1) + 2])
            continue;
        const int current_major = major + step_major * i;
        const int px = axis ? current_minor : current_major;
        const int py = axis ? current_major : current_minor;
        if (!nv_2d_fill(d, fill, (nv_2d_rect_t) { px, py, px + 1, py + 1 }))
            return 0;
    }
    return 1;
}

typedef struct {
    nv_t               *device;
    const nv_2d_fill_t *fill;
} nv_2d_triangle_fill_t;

static int
nv_2d_triangle_span(void *data, int row, int left, int right)
{
    const nv_2d_triangle_fill_t *triangle = data;
    return nv_2d_fill(triangle->device, triangle->fill, (nv_2d_rect_t) { left, row, right, row + 1 });
}

int
nv_2d_triangle(nv_t *d, const nv_2d_fill_t *fill, const int16_t x[3], const int16_t y[3], const nv_2d_rect_t *bounds)
{
    const int clip[] = { bounds->left, bounds->top, bounds->right, bounds->bottom };
    nv_2d_triangle_fill_t triangle = { d, fill };
    return nv_gfx3d_triangle_spans(x, y, clip, nv_2d_triangle_span, &triangle);
}

int
nv_2d_blit(nv_t *d, const nv_2d_blit_t *blit)
{
    const nv_2d_surface_t *surfaces[2] = { &blit->destination, &blit->source };
    const int coords[2][2] = { { blit->x, blit->y }, { blit->source_x, blit->source_y } };
    const unsigned pitch[2] = { blit->destination.pitch, blit->source.pitch };
    const unsigned bytes_per_pixel = blit->destination.bytes;
    const unsigned rop = blit->rop;
    const int keyed = blit->key.enabled;
    const uint32_t bytes = blit->width * bytes_per_pixel;
    uint32_t address[2], last[2];
    for (unsigned surface = 0; surface < 2; surface++) {
        const nv_2d_surface_t *current = surfaces[surface];
        const uint64_t offset = current->offset + (uint64_t) coords[surface][1] * pitch[surface] +
                                coords[surface][0] * bytes_per_pixel;
        const uint64_t limit = offset + (uint64_t) (blit->height - 1) * pitch[surface] + bytes - 1;
        if (limit > current->limit || limit + current->base > d->svga.vram_mask)
            return 0;
        address[surface] = current->base + offset;
        last[surface] = current->base + limit;
    }
    if (nv_gfx3d_deferred(d) && rop == 0xcc && blit->rgb565 && !keyed &&
        nv_gfx3d_copy(d, address[1], address[0], pitch[1], pitch[0], blit->width, blit->height)) {
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
        return 1;
    }
    for (unsigned surface = 0; surface < 2; ++surface)
        nv_gfx3d_sync(d, address[surface], last[surface] - address[surface] + 1);
    const int overlap = address[0] <= last[1] && address[1] <= last[0];
    if (overlap && pitch[0] != pitch[1])
        return 0;
    const int backwards = overlap && address[0] > address[1];
    uint8_t *tiled_row = NULL;
    if (nv_pfb_graph_blocks(d) && rop == 0xcc && !keyed) {
        tiled_row = malloc(bytes);
        if (!tiled_row)
            return 0;
    }
    for (int i = 0; i < blit->height; i++) {
        const int row = backwards ? blit->height - 1 - i : i;
        const uint32_t out = address[0] + row * pitch[0];
        const uint32_t in = address[1] + row * pitch[1];
        uint8_t *pixels = d->svga.vram;
        if (tiled_row) {
            for (unsigned x = 0; x < bytes;) {
                uint32_t src = in + x;
                const unsigned length = nv_pfb_graph_span(d, &src, bytes - x);
                memcpy(tiled_row + x, pixels + src, length);
                x += length;
            }
            for (unsigned x = 0; x < bytes;) {
                uint32_t dst = out + x;
                const unsigned length = nv_pfb_graph_span(d, &dst, bytes - x);
                memcpy(pixels + dst, tiled_row + x, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
                x += length;
            }
        } else if (rop == 0xcc && !keyed) {
            memmove(&pixels[out], &pixels[in], bytes);
        } else {
            for (uint32_t x = 0; x < bytes; x += bytes_per_pixel) {
                const uint32_t shift = backwards ? bytes - bytes_per_pixel - x : x;
                const uint32_t src = in + shift;
                const uint32_t dst = out + shift;
                const uint32_t a = nv_2d_read(d, src, bytes_per_pixel);
                if (nv_2d_keyed(&blit->key, a))
                    continue;
                const uint32_t b = nv_2d_read(d, dst, bytes_per_pixel);
                const uint32_t color = nv_2d_rop(blit->pattern, blit->x + shift / bytes_per_pixel,
                                                 blit->y + row, bytes_per_pixel, a, b, rop);
                nv_2d_write(d, dst, bytes_per_pixel, color);
            }
        }
        for (uint32_t page = out >> 12; page <= ((out + bytes - 1) >> 12); page++)
            d->svga.changedvram[page] = d->svga.monitor->mon_changeframecount;
    }
    free(tiled_row);
    nv_gfx3d_written(d, address[0], last[0] - address[0] + 1);
    return 1;
}

void
nv_2d_mono(nv_t *d, const nv_2d_mono_t *mono, uint32_t bits, unsigned *next_bit)
{
    const unsigned stride = mono->stride;
    const uint64_t bitmap_bits = (uint64_t) stride * mono->height;
    for (unsigned bit = 0; bit < 32 && *next_bit < bitmap_bits; bit++, ++*next_bit) {
        const unsigned lane = mono->msb_first ? bit ^ 7 : bit;
        const int foreground = (bits >> lane) & 1;
        if (!foreground && !mono->opaque)
            continue;
        const unsigned column = *next_bit % stride;
        const unsigned row = *next_bit / stride;
        if (column >= mono->width || column >= mono->out_width || row >= mono->out_height)
            continue;
        const int x = mono->x + (int) column;
        const int y = mono->y + (int) row;
        if (x >= mono->clip.left && x < mono->clip.right && y >= mono->clip.top && y < mono->clip.bottom)
            nv_2d_write_rop(d, &mono->surface, mono->pattern, x, y, mono->colors[foreground], mono->rop);
    }
}

void
nv_2d_upload(nv_t *d, const nv_2d_image_t *image, nv_2d_cursor_t *cursor, const uint32_t *colors, unsigned count)
{
    const unsigned width = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    for (unsigned i = 0; i < count; i++) {
        if (!width || cursor->row >= height)
            continue;

        const unsigned column = cursor->column;
        const unsigned row = cursor->row;
        if (++cursor->column == width) {
            cursor->column = 0;
            cursor->row++;
        }

        const int x = (int16_t) cursor->point + (int) column;
        const int y = (int16_t) (cursor->point >> 16) + (int) row;
        if (column < (cursor->out_size & 0xffff) && row < (cursor->out_size >> 16))
            nv_2d_write_image(d, image, x, y, colors[i]);
    }
}

void
nv_2d_stretch(nv_t *d, const nv_2d_stretch_t *stretch, nv_2d_cursor_t *cursor, const uint32_t *colors,
              unsigned count)
{
    const unsigned width = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    const nv_2d_rect_t *clip = &stretch->clip;
    const int64_t origin_x = (int16_t) cursor->point * 0x10000ll;
    const int64_t origin_y = (int16_t) (cursor->point >> 16) * 0x10000ll;
    for (unsigned i = 0; i < count && width && cursor->row < height; i++) {
        const int64_t x = origin_x + (int64_t) cursor->column * stretch->dx_du;
        const int64_t y = origin_y + (int64_t) cursor->row * stretch->dy_dv;
        const int left = MAX(clip->left, (x + 0xfffff) >> 20);
        const int top = MAX(clip->top, (y + 0xfffff) >> 20);
        const int right = MIN(clip->right, (x + stretch->dx_du + 0xfffff) >> 20);
        const int bottom = MIN(clip->bottom, (y + stretch->dy_dv + 0xfffff) >> 20);
        for (int py = top; py < bottom; py++)
            for (int px = left; px < right; px++)
                nv_2d_write_image(d, &stretch->image, px, py, colors[i]);
        if (++cursor->column == width) {
            cursor->column = 0;
            cursor->row++;
            break;
        }
    }
}

static uint32_t
nv4_scaled_pixel(const uint8_t *pixel, unsigned format)
{
    const uint32_t low = pixel[0] | (uint32_t) pixel[1] << 8;
    if (format == 0xa)
        return nv_2d_rgb565_to_rgb888(low) | 0xff000000u;
    const uint32_t alpha = format == 0xe ? 255 : pixel[3];
    return low | (uint32_t) pixel[2] << 16 | alpha << 24;
}

static unsigned
nv4_scaled_sample(int64_t position, unsigned size)
{
    return MIN(MAX(position, 0) >> 20, (int64_t) size - 1);
}

static uint32_t
nv4_scaled_lerp(uint32_t first, uint32_t second, unsigned fraction)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        const unsigned a = (first >> lane) & 255;
        const unsigned b = (second >> lane) & 255;
        value |= ((a * (256 - fraction) + b * fraction + 128) >> 8) << lane;
    }
    return value;
}

int
nv_2d_scaled(nv_t *d, const nv_2d_scaled_t *scaled)
{
    const nv_2d_surface_t *surface = &scaled->image.surface;
    const nv_2d_rect_t *rect = &scaled->rect;
    const unsigned bytes = scaled->bytes;
    const unsigned format = scaled->format;
    const unsigned filter = scaled->filter;
    const int64_t end_u = scaled->u + (int64_t) (rect->right - rect->left - 1) * scaled->du;
    const int64_t end_v = scaled->v + (int64_t) (rect->bottom - rect->top - 1) * scaled->dv;
    const unsigned src_x = nv4_scaled_sample(MIN(scaled->u, end_u), scaled->width);
    const unsigned src_y = nv4_scaled_sample(MIN(scaled->v, end_v), scaled->height);
    const unsigned src_right = nv4_scaled_sample(MAX(scaled->u, end_u) + filter * 0x100000, scaled->width);
    const unsigned src_bottom = nv4_scaled_sample(MAX(scaled->v, end_v) + filter * 0x100000, scaled->height);
    // A swizzled destination takes source pixels one to one.
    if (surface->swizzled && (scaled->u < 0 || scaled->v < 0 ||
                              src_right - src_x + 1 != (unsigned) (rect->right - rect->left) ||
                              src_bottom - src_y + 1 != (unsigned) (rect->bottom - rect->top)))
        return 0;
    const unsigned row_bytes = (src_right - src_x + 1) * bytes;
    const unsigned rows = src_bottom - src_y + 1;
    nv_dma_t dma;
    if (!nv_dma_load(d, scaled->dma, &dma))
        return 0;
    const uint64_t image_bytes = (uint64_t) row_bytes * rows;
    if (image_bytes > (uint64_t) d->svga.vram_mask + 1)
        return 0;
    uint8_t *pixels = malloc(image_bytes);
    if (!pixels)
        return 0;
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t start = (uint64_t) scaled->offset + (src_y + row) * scaled->pitch + src_x * bytes;
        if (!nv_dma_read(d, &dma, start, pixels + row * row_bytes, row_bytes)) {
            free(pixels);
            return 0;
        }
    }
    for (int y = rect->top; y < rect->bottom; y++) {
        const int64_t v = scaled->v + (int64_t) (y - rect->top) * scaled->dv;
        const unsigned sy = nv4_scaled_sample(v, scaled->height);
        const uint8_t *row = pixels + (sy - src_y) * row_bytes;
        for (int x = rect->left; x < rect->right; x++) {
            const int64_t u = scaled->u + (int64_t) (x - rect->left) * scaled->du;
            const unsigned sx = nv4_scaled_sample(u, scaled->width);
            const uint8_t *pixel = row + (sx - src_x) * bytes;
            uint32_t color = 0;
            if (surface->swizzled) {
                const uint32_t address = surface->base + surface->offset
                    + gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, x, y, surface->log_width, surface->log_height) * bytes;
                for (unsigned lane = 0; lane < bytes; lane++)
                    color |= (uint32_t) pixel[lane] << (lane * 8);
                nv_2d_write(d, address, bytes, color);
            } else {
                color = nv4_scaled_pixel(pixel, format);
                if (filter) {
                    const unsigned nx = nv4_scaled_sample(u + 0x100000, scaled->width);
                    const unsigned ny = nv4_scaled_sample(v + 0x100000, scaled->height);
                    const uint8_t *next = pixels + (ny - src_y) * row_bytes;
                    const unsigned fx = (u >> 12) & 255;
                    const unsigned fy = (v >> 12) & 255;
                    const uint32_t a = nv4_scaled_lerp(color, nv4_scaled_pixel(row + (nx - src_x) * bytes, format), fx);
                    const uint32_t b = nv4_scaled_lerp(nv4_scaled_pixel(next + (sx - src_x) * bytes, format),
                                                       nv4_scaled_pixel(next + (nx - src_x) * bytes, format), fx);
                    color = nv4_scaled_lerp(a, b, fy);
                }
                nv_2d_write_image(d, &scaled->image, x, y, color);
            }
        }
    }
    free(pixels);
    return 1;
}

int
nv_2d_texels(nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, uint64_t packet)
{
    const nv_2d_surface_t *surface = &texels->surface;
    const nv_2d_rect_t *clip = &texels->clip;
    const int swizzled = surface->swizzled;
    const unsigned dest_bytes = surface->bytes;
    const unsigned source_bytes = texels->source_bytes;
    const unsigned width = swizzled ? 1u << surface->log_width : surface->pitch / dest_bytes;
    const unsigned image_width = cursor->in_size & 0xffff;
    const unsigned image_height = cursor->in_size >> 16;
    const unsigned pixels = 8 / source_bytes;
    const uint64_t end = (uint64_t) surface->limit + 1;
    for (unsigned i = 0; i < pixels && cursor->row < image_height; i++) {
        const int x = (int16_t) cursor->point + (int) cursor->column;
        const int y = (int16_t) (cursor->point >> 16) + (int) cursor->row;
        if (++cursor->column == image_width) {
            cursor->column = 0;
            cursor->row++;
        }
        if (x < clip->left || x >= clip->right || y < clip->top || y >= clip->bottom || x >= (int) width ||
            (swizzled && y >= (int) (1u << surface->log_height)))
            continue;

        const uint64_t texel = surface->offset + (swizzled ?
                               (uint64_t) gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, x, y, surface->log_width,
                                                             surface->log_height) * dest_bytes :
                               (uint64_t) y * surface->pitch + x * dest_bytes);
        if (texel + dest_bytes > end || surface->base + texel + dest_bytes > (uint64_t) d->svga.vram_mask + 1)
            return 0;
        const uint32_t address = surface->base + texel;
        const uint32_t color = packet >> (i * source_bytes * 8);
        for (unsigned lane = 0; lane < dest_bytes; lane++)
            nv_pfb_graph_writeb(d, address + lane, color >> (lane * 8));
    }
    return 1;
}

int
nv_2d_copy(nv_t *d, const nv_2d_copy_t *copy)
{
    const unsigned rows = copy->rows;
    nv_dma_t input, output;
    if (!nv_dma_load(d, copy->input, &input) || !nv_dma_load(d, copy->output, &output))
        return 0;
    if (copy->width && rows) {
        const uint64_t last_input = (uint64_t) copy->offset[0] + (uint64_t) (rows - 1) * copy->pitch[0] + copy->width - 1;
        const uint64_t last_output = (uint64_t) copy->offset[1] + (uint64_t) (rows - 1) * copy->pitch[1] + copy->width - 1;
        if (last_input > input.limit || last_output > output.limit)
            return 0;
    }

    uint8_t buffer[4096];
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t src_row = (uint64_t) copy->offset[0] + (uint64_t) row * copy->pitch[0];
        const uint64_t dst_row = (uint64_t) copy->offset[1] + (uint64_t) row * copy->pitch[1];
        for (unsigned copied = 0; copied < copy->width;) {
            uint32_t src, dst;
            const unsigned src_span = nv_dma_span(d, &input, src_row + copied, 0, &src);
            const unsigned dst_span = nv_dma_span(d, &output, dst_row + copied, 1, &dst);
            unsigned length = src_span < dst_span ? src_span : dst_span;
            if (!length)
                return 0;
            if (length > copy->width - copied)
                length = copy->width - copied;
            if (!input.target)
                length = nv_pfb_graph_span(d, &src, length);
            if (!output.target)
                length = nv_pfb_graph_span(d, &dst, length);

            if (input.target) {
                nv_dma_bus_read(d, src, buffer, length);
            } else {
                memcpy(buffer, &d->svga.vram[src], length);
            }
            if (output.target) {
                nv_dma_bus_write(d, dst, buffer, length);
            } else {
                memcpy(&d->svga.vram[dst], buffer, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
            }
            copied += length;
        }
    }
    return 1;
}
