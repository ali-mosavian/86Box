/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 2D executor: fills, lines, triangles,
 *          blits, monochrome expansion, image and texel uploads, scaled
 *          and resampled images and memory-to-memory copies, each drawn
 *          as gfx3d fills and blits on the chip's renderer, with NV's
 *          refusals and PGRAPH time.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

uint32_t
nv_2d_rgb565_to_rgb888(uint16_t color)
{
    const unsigned red   = color >> 11;
    const unsigned green = (color >> 5) & 63;
    const unsigned blue  = color & 31;
    return ((red << 3) | (red >> 2)) << 16 | ((green << 2) | (green >> 4)) << 8 | (blue << 3) | (blue >> 2);
}

/* X1R5G5B5 widened as R5G6B5 is, each component's top bits repeated (envytools' MthdPatternColorR5G5B5). */
uint32_t
nv_2d_rgb555_to_rgb888(uint16_t color)
{
    const unsigned red   = (color >> 10) & 31;
    const unsigned green = (color >> 5) & 31;
    const unsigned blue  = color & 31;
    return ((red << 3) | (red >> 2)) << 16 | ((green << 3) | (green >> 2)) << 8 | (blue << 3) | (blue >> 2);
}

uint16_t
nv_2d_rgb888_to_rgb565(uint32_t color)
{
    return ((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f);
}

/* Solid color `color` of object color format `format` (context word B bits 13:8, or a pattern color's CTX_FORMAT) as
   `surface` stores it. Y8, Y16 and Y32 surfaces take the color's low bits, as NV1 and NV3 write theirs (envytools'
   pgraph_expand_color, its i and i16), and so does a surface of the color's own layout: R5G6B5 from X16R5G6B5 and
   A16R5G6B5, X1R5G5B5 from X17R5G5B5 and X16A1R5G5B5, every 32-bit RGB surface from X8R8G8B8 and A8R8G8B8. Another
   pair converts by channels as image pixels do: each channel widened with its top bits repeated or cut to its top
   bits, Y on red, green and blue, an X1R5G5B5 pixel's top bit 0 and a 32-bit one's alpha FFh. envytools leaves the
   NV4 family's conversion out (its pgraph_expand_color stops at NV3). */
/* The gfx3d format of a solid color's layout, none with alpha. */
static gfx3d_format_t
nv_2d_solid_format(unsigned format)
{
    switch (format) {
        case NV_COLOR_X16A8Y8:
        case NV_COLOR_X24Y8:
            return GFX3D_FMT_Y8;
        case NV_COLOR_X16Y16:
            return GFX3D_FMT_Y16;
        case NV_COLOR_A16R5G6B5:
        case NV_COLOR_X16R5G6B5:
            return GFX3D_FMT_RGB565;
        case NV_COLOR_X16A1R5G5B5:
        case NV_COLOR_X17R5G5B5:
            return GFX3D_FMT_XRGB1555;
        default:
            return GFX3D_FMT_XRGB8888;
    }
}

uint32_t
nv_2d_solid_color(unsigned format, const nv_2d_surface_t *surface, uint32_t color)
{
    const unsigned       bytes  = surface->bytes;
    const gfx3d_format_t stored = bytes == 4 ? GFX3D_FMT_XRGB8888 : surface->rgb555 ? GFX3D_FMT_XRGB1555
                                                                                    : GFX3D_FMT_RGB565;

    if (surface->luma || nv_2d_solid_format(format) == stored)
        return color;
    return gfx3d_pack_color(bytes == 4 ? GFX3D_FMT_ARGB8888 : stored, nv_2d_solid_argb(format, color));
}

uint32_t
nv_2d_solid_argb(unsigned format, uint32_t color)
{
    return gfx3d_unpack_color(nv_2d_solid_format(format), color, NULL);
}

/* Monochrome color `which` of a pattern on `surface`: on a 16-bit surface as a solid color of the format CTX_FORMAT
   records for it, so a 32-bit one by its channels' top bits; on another surface, or with no format (NV3's, which
   converts its colors itself), as it is. */
static uint32_t
nv_2d_pattern_mono(const nv_2d_pattern_t *pattern, unsigned which, const nv_2d_surface_t *surface)
{
    const uint32_t color = pattern->color[which];
    return surface->bytes == 2 && pattern->format[which] ? nv_2d_solid_color(pattern->format[which], surface, color) : color;
}

/* Pixel `bit` of a pattern on `surface`: its colors in 8x8, 64x1 or 1x64, R5G6B5 or X1R5G5B5 on a 16-bit RGB
   surface, or its two monochrome colors. */
static uint32_t
nv_2d_pattern_bit(const nv_2d_pattern_t *pattern, unsigned bit, const nv_2d_surface_t *surface)
{
    if (pattern->config & 0x10) {
        const uint32_t color = pattern->colors[bit];
        return surface->bytes != 2 || surface->luma ? color : gfx3d_pack_color(surface->rgb555 ? GFX3D_FMT_XRGB1555 : GFX3D_FMT_RGB565, color);
    }
    return nv_2d_pattern_mono(pattern, (pattern->bitmap[bit >> 5] >> (bit & 31)) & 1, surface);
}

/* The gfx3d format of 2D pixels of `bytes`, which ROPs, keys and copies take as raw bits. */
static gfx3d_format_t
nv_2d_format(unsigned bytes)
{
    return bytes == 1 ? GFX3D_FMT_Y8 : bytes == 2 ? GFX3D_FMT_RGB565
                                                  : GFX3D_FMT_ARGB8888;
}

/* A surface in the renderer's memory, VRAM as PGRAPH addresses it. */
static void
nv_2d_gfx3d_surface(const nv_2d_surface_t *surface, gfx3d_surface_t *target)
{
    memset(target, 0, sizeof(*target));
    target->format        = surface->rgb555 && surface->bytes == 2 ? GFX3D_FMT_XRGB1555 : nv_2d_format(surface->bytes);
    target->buffer.offset = surface->base + surface->offset;
    target->buffer.pitch  = surface->pitch;
    target->wrap          = surface->wrap;
    if (surface->swizzled) {
        target->buffer.layout      = GFX3D_LAYOUT_COMPACT_MORTON;
        target->buffer.log2_width  = surface->log_width;
        target->buffer.log2_height = surface->log_height;
    }
}

/* A pattern as gfx3d repeats it from the surface's origin: 8x8 monochrome, or 64 pixels in 8x8, 64x1 or 1x64;
   monochrome 64x1 and 1x64 whose clear or set bits store nothing. */
static void
nv_2d_gfx3d_pattern(const nv_2d_pattern_t *pattern, const nv_2d_surface_t *surface, gfx3d_pattern_t *target)
{
    const unsigned shape = pattern->config & 3;
    const int      mono  = !(pattern->config & 0x10);
    if (mono && (pattern->transparent || (shape != 1 && shape != 2))) {
        // A pattern whose set bits store nothing is the turned one whose clear bits do not.
        const uint32_t turned = pattern->transparent == 2 ? 0xffffffffu : 0;
        target->kind          = GFX3D_PATTERN_MONO;
        target->lsb_first     = 1;
        target->transparent   = pattern->transparent != 0;
        target->foreground    = nv_2d_pattern_mono(pattern, turned ? 0 : 1, surface);
        target->background    = nv_2d_pattern_mono(pattern, turned ? 1 : 0, surface);
        if (shape == 1 || shape == 2) {
            target->log2_width  = shape == 1 ? 6 : 0;
            target->log2_height = shape == 1 ? 0 : 6;
            target->rows[0]     = pattern->bitmap[0] ^ turned;
            target->rows[1]     = pattern->bitmap[1] ^ turned;
            return;
        }
        target->log2_width = target->log2_height = 3;
        for (unsigned row = 0; row < 8; row++)
            target->rows[row] = ((pattern->bitmap[row >> 2] >> ((row & 3) * 8)) & 0xff) ^ (turned & 0xff);
        return;
    }
    target->kind        = GFX3D_PATTERN_COLOR;
    target->log2_width  = shape == 1 ? 6 : shape == 2 ? 0
                                                      : 3;
    target->log2_height = shape == 1 ? 0 : shape == 2 ? 6
                                                      : 3;
    for (unsigned bit = 0; bit < 64; bit++)
        target->pixels[bit] = nv_2d_pattern_bit(pattern, bit, surface);
}

/* The blend of an operation that weighs the source over the surface in place of a ROP, each product rounded to the
   nearest 255th and each sum saturated: SRCCOPY_PREMULT scales each channel by BETA4's, BLEND_PREMULT adds the
   destination weighed by one less the scaled alpha, and BLEND_AND weighs the source by its alpha times beta and the
   destination by one less that, the alpha channel by the weighed alpha. envytools gives only NV1's and NV3's
   arithmetic, a beta of NV3's at 5 bits (nv03_pgraph_rop); no driver traced here draws with BLEND_AND. */
static void
nv_2d_blend(gfx3d_blit_t *op, const nv_2d_combine_t *combine)
{
    op->blend.enable             = 1;
    op->blend.alpha.c.source     = GFX3D_SOURCE_COLOR0;
    op->blend.alpha.c.complement = 0;
    if (combine->mode == NV_2D_BETA) {
        op->blend.src    = GFX3D_BLEND_SRC_ALPHA;
        op->blend.dst    = GFX3D_BLEND_INV_SRC_ALPHA;
        op->blend.color0 = (uint32_t) combine->beta << 24;
        return;
    }
    op->blend.src              = GFX3D_BLEND_ONE;
    op->blend.dst              = combine->mode == NV_2D_BLEND ? GFX3D_BLEND_INV_SRC_ALPHA : GFX3D_BLEND_ZERO;
    op->blend.color0           = combine->beta4;
    op->blend.rgb.c.source     = GFX3D_SOURCE_COLOR0;
    op->blend.rgb.c.complement = 0;
}

/* A surface source under SRCCOPY_AND: its pixels of alpha 0 store nothing, by their format's alpha, FFh in a format
   without one (doc/hardware/nvidia-nv15-2d.md, Operations). */
static void
nv_2d_discard_alpha(gfx3d_blit_t *op, const nv_2d_combine_t *combine)
{
    if (combine->alpha_discard)
        op->source.alpha_mask = GFX3D_ALPHA_MASK_DROP_ZERO;
}

/* A blit onto `surface` through the combine's ROP and, when the ROP reads one, its pattern, or through its blend,
   which weighs a surface source alone; and through NV3's pixel pipeline when `pixel` is set; unclipped, without
   rectangles. */
static void
nv_2d_blit_onto(gfx3d_blit_t *op, const nv_2d_surface_t *surface, const nv_2d_combine_t *combine,
                const nv_2d_pixel_t *pixel)
{
    const int              blends  = combine->mode != NV_2D_ROP;
    const uint8_t          rop     = blends ? 0xcc : combine->rop;
    const nv_2d_pattern_t *pattern = combine->pattern;
    gfx3d_blit_reset(op);
    nv_2d_gfx3d_surface(surface, &op->dst);
    // A transparent pattern keeps its pixels from being stored whether or not the ROP reads it.
    if ((rop >> 4) != (rop & 0xf) || (pattern && pattern->transparent))
        nv_2d_gfx3d_pattern(pattern, surface, &op->pattern);
    for (unsigned i = 0; i < 4; i++)
        op->outcome[i].rop = rop;
    if (blends)
        nv_2d_blend(op, combine);
    if (!pixel)
        return;
    op->dst.format   = pixel->format;
    op->precision    = pixel->precision;
    op->dither       = pixel->dither;
    op->result_key   = pixel->result_key;
    op->result_clear = pixel->result_clear;
    op->result_set   = pixel->result_set;
    for (unsigned i = 0; i < pixel->clip_rects; i++)
        op->clip_rect[op->clip_rects++] = pixel->clip_rect[i];
    if (pixel->blend.enable)
        op->blend = pixel->blend;
    op->depth = pixel->depth;
}

/* Whether an object cannot fill; a surface without bytes per pixel cannot either. */
static int
nv_2d_fill_refused(const nv_2d_fill_t *fill)
{
    return fill->refused || !fill->surface.bytes;
}

/* Keeps PGRAPH busy for `count` fills of `pixels` pixels each: the writes, and the reads of the destination where
   the ROP takes them with this color. */
static void
nv_2d_charge_fill(nv_t *d, const nv_2d_fill_t *fill, uint64_t pixels, uint64_t count)
{
    const uint32_t source          = fill->color;
    const unsigned mode            = fill->combine.mode;
    const unsigned rop             = fill->combine.rop;
    int            use_destination = mode == NV_2D_BLEND || mode == NV_2D_BETA;
    if (mode == NV_2D_ROP && rop != 0 && rop != 0xcc) {
        uint32_t truth[4];
        for (unsigned i = 0; i < 4; i++) {
            // ROP index order is pattern, source, destination.
            const unsigned entry = (i / 2) * 4 + (i % 2);
            truth[i]             = ((rop & (1u << entry)) ? ~source : 0) | ((rop & (4u << entry)) ? source : 0);
        }
        use_destination = truth[0] != truth[1] || truth[2] != truth[3];
    }
    nv10_pgraph_charge_each(d, pixels, pixels * fill->surface.bytes * (1 + use_destination), count);
}

int
nv_2d_surface_width(const nv_2d_surface_t *surface)
{
    return surface->swizzled ? 1 << surface->log_width : (int) (surface->pitch / surface->bytes);
}

/* Whether the last byte of pixel (x, y) of a surface is past its limit or the end of VRAM. A swizzled address grows
   with x and with y, as a linear one does, so a box's last pixel holds its last byte. */
static int
nv_2d_pixel_past(const nv_t *d, const nv_2d_surface_t *surface, int64_t x, int64_t y)
{
    if (surface->wrap)
        return 0;
    const uint64_t pixel = surface->swizzled ? (uint64_t) gfx3d_morton_index(GFX3D_LAYOUT_COMPACT_MORTON, (uint32_t) x,
                                                                             (uint32_t) y, surface->log_width,
                                                                             surface->log_height)
            * surface->bytes
                                             : (uint64_t) y * surface->pitch + (uint64_t) x * surface->bytes;
    const uint64_t last  = surface->offset + pixel + surface->bytes - 1;
    return last > surface->limit || last + surface->base > d->svga.vram_mask;
}

/* A draw that reaches past its colour surface's limit or the end of video memory. From the TNT on PGRAPH raises
   LIMIT_COLOR, NSTATUS PROTECTION_FAULT, and takes the method: nouveau logs it so for NV25, NV31 and G71 blits (class
   9Fh at SIZE, 308h), and NVIDIA's RMs take it as any other error (3.68 and 29.57 go on, 71.86 stops the channel).
   A fill or a blit draws none of its pixels, a line, a triangle or a texel stream those before the first past the
   limit; what the hardware draws is not known. The RIVA 128, which has no NSOURCE here, refuses the draw. Returns
   whether the method is taken. */
static int
nv_2d_past_limit(nv_t *d)
{
    if (!d->chip->graph_error_intr)
        return 0;
    nv_pgraph_error(d, NV4_PGRAPH_LIMIT_COLOR);
    return 1;
}

/* Where a fill's pixels are drawn: inside `bounds` and, for an object that can fill, inside the surface's columns
   (and a swizzled surface's rows) and from its first row. */
static nv_2d_rect_t
nv_2d_fill_box(const nv_2d_fill_t *fill, nv_2d_rect_t bounds)
{
    if (nv_2d_fill_refused(fill))
        return bounds;
    bounds.left = MAX(bounds.left, 0);
    bounds.top  = MAX(bounds.top, 0);
    if (!fill->past_pitch)
        bounds.right = MIN(bounds.right, nv_2d_surface_width(&fill->surface));
    if (fill->surface.swizzled)
        bounds.bottom = MIN(bounds.bottom, 1 << fill->surface.log_height);
    return bounds;
}

/* A blit of a fill's color onto its surface; a blend weighs the color as A8R8G8B8 from `texel`, which the blit
   reads at every pixel. */
static void
nv_2d_fill_blit(gfx3d_blit_t *op, const nv_2d_fill_t *fill, nv_2d_rect_t clip, gfx3d_memory_t *texel)
{
    static const gfx3d_step_t still = { 0, 0, 1, INT32_MAX };
    nv_2d_blit_onto(op, &fill->surface, &fill->combine, fill->pixel);
    if (fill->combine.mode == NV_2D_ROP) {
        op->source.kind  = GFX3D_BLIT_SRC_SOLID;
        op->source.value = fill->color;
    } else {
        *texel                           = (gfx3d_memory_t) { (uint8_t *) &fill->argb, sizeof(fill->argb) };
        op->source.kind                  = GFX3D_BLIT_SRC_SURFACE;
        op->source.surface.format        = GFX3D_FMT_ARGB8888;
        op->source.surface.buffer.memory = texel;
        op->source.convert               = GFX3D_CONVERT_CHANNELS;
        op->source.x = op->source.y = still;
    }
    op->clip_left   = clip.left;
    op->clip_top    = clip.top;
    op->clip_right  = clip.right;
    op->clip_bottom = clip.bottom;
}

int
nv_2d_fill(nv_t *d, const nv_2d_fill_t *fill, nv_2d_rect_t rect)
{
    const nv_2d_surface_t *surface = &fill->surface;
    if (fill->idle)
        return 1;
    if (nv_2d_fill_refused(fill))
        return 0;
    const nv_2d_rect_t box = nv_2d_fill_box(fill, rect);
    if (box.left >= box.right || box.top >= box.bottom)
        return 1;
    if (nv_2d_pixel_past(d, surface, box.right - 1, box.bottom - 1))
        return nv_2d_past_limit(d);

    nv_2d_charge_fill(d, fill, (uint64_t) (box.right - box.left) * (box.bottom - box.top), 1);
    const nv_2d_combine_t *combine = &fill->combine;
    if (combine->mode == NV_2D_ROP && (combine->rop == 0 || combine->rop == 0xcc) && !fill->pixel && !surface->wrap && !surface->swizzled && !(combine->pattern && combine->pattern->transparent)) {
        const gfx3d_fill_t solid = {
            .buffer = { .offset = surface->base + surface->offset, .pitch = surface->pitch },
            .bytes  = surface->bytes,
            .left   = box.left,
            .top    = box.top,
            .right  = box.right,
            .bottom = box.bottom,
            .value  = combine->rop ? fill->color : 0,
        };
        nv_gfx3d_fill(d, &solid);
        return 1;
    }
    gfx3d_blit_t            op;
    gfx3d_memory_t          texel;
    const gfx3d_blit_rect_t pixels = { box.left, box.top, box.right, box.bottom, 0, 0 };
    nv_2d_fill_blit(&op, fill, box, &texel);
    op.rects      = &pixels;
    op.rect_count = 1;
    nv_gfx3d_blit(d, &op);
    return 1;
}

/* The minor-axis steps a line has taken at pixel i of its walk, as NV rounds them. */
static int64_t
nv_2d_line_steps(uint64_t rise, uint64_t length, int64_t i)
{
    return (int64_t) ((rise * i + length / 2) / length);
}

/* The first pixel from `first` to before `end` of a line's walk that has taken `steps` minor steps, or `end`. */
static int64_t
nv_2d_line_reaching(uint64_t rise, uint64_t length, int64_t first, int64_t end, int64_t steps)
{
    while (first < end) {
        const int64_t middle = first + (end - first) / 2;
        if (nv_2d_line_steps(rise, length, middle) >= steps)
            end = middle;
        else
            first = middle + 1;
    }
    return first;
}

int
nv_2d_line(nv_t *d, const nv_2d_fill_t *fill, const int32_t from[2], const int32_t to[2], const nv_2d_rect_t *bounds)
{
    if (fill->idle)
        return 1;
    const int32_t  x      = from[0];
    const int32_t  y      = from[1];
    const int32_t  end_x  = to[0];
    const int32_t  end_y  = to[1];
    const uint64_t dx     = llabs((int64_t) end_x - x);
    const uint64_t dy     = llabs((int64_t) end_y - y);
    const int      step_x = x < end_x ? 1 : -1;
    const int      step_y = y < end_y ? 1 : -1;
    const int      clip[] = { bounds->left, bounds->top, bounds->right, bounds->bottom };
    if (!dx && !dy)
        return 1;
    if (!dx || !dy) {
        // The second endpoint belongs to the next segment.
        const int64_t      last_x = dx ? end_x - step_x : x;
        const int64_t      last_y = dy ? end_y - step_y : y;
        const nv_2d_rect_t rect   = {
              .left   = MAX(clip[0], MIN(x, last_x)),
              .top    = MAX(clip[1], MIN(y, last_y)),
              .right  = MIN(clip[2], MAX(x, last_x) + 1),
              .bottom = MIN(clip[3], MAX(y, last_y) + 1),
        };
        return nv_2d_fill(d, fill, rect);
    }

    const nv_2d_rect_t box        = nv_2d_fill_box(fill, *bounds);
    const int          edges[]    = { box.left, box.top, box.right, box.bottom };
    const unsigned     axis       = dy > dx;
    const int64_t      major      = axis ? y : x;
    const int64_t      minor      = axis ? x : y;
    const int          step_major = axis ? step_y : step_x;
    const int          step_minor = axis ? step_x : step_y;
    const int64_t      length     = axis ? dy : dx;
    const uint64_t     rise       = axis ? dx : dy;
    // The pixels inside the box follow one another along the walk: those the major axis puts inside, from the first
    // with the minor axis inside to the first past it.
    const int64_t first = step_major > 0 ? edges[axis] - major : major - edges[axis + 2] + 1;
    const int64_t end   = MIN(length, step_major > 0 ? edges[axis + 2] - major : major - edges[axis] + 1);
    const int64_t low   = step_minor > 0 ? edges[axis ^ 1] - minor : minor - edges[(axis ^ 1) + 2] + 1;
    const int64_t high  = step_minor > 0 ? edges[(axis ^ 1) + 2] - minor : minor - edges[axis ^ 1] + 1;
    const int64_t begin = nv_2d_line_reaching(rise, length, MAX(0, first), end, low);
    int64_t       stop  = nv_2d_line_reaching(rise, length, begin, end, high);
    if (begin >= stop)
        return 1;
    if (nv_2d_fill_refused(fill))
        return 0;

    // A pixel past the surface's limit or VRAM ends the line there.
    int refused = 0;
#define NV_2D_LINE_X(i) (axis ? minor + step_minor * nv_2d_line_steps(rise, length, i) : major + step_major * (i))
#define NV_2D_LINE_Y(i) (axis ? major + step_major * (i) : minor + step_minor * nv_2d_line_steps(rise, length, i))
    if (nv_2d_pixel_past(d, &fill->surface, MAX(NV_2D_LINE_X(begin), NV_2D_LINE_X(stop - 1)),
                         MAX(NV_2D_LINE_Y(begin), NV_2D_LINE_Y(stop - 1)))) {
        for (int64_t i = begin; i < stop; i++)
            if (nv_2d_pixel_past(d, &fill->surface, NV_2D_LINE_X(i), NV_2D_LINE_Y(i))) {
                stop    = i;
                refused = 1;
                break;
            }
    }
    nv_2d_charge_fill(d, fill, 1, stop - begin);
    if (begin == stop)
        return !refused || nv_2d_past_limit(d);

    gfx3d_blit_t op;
    if (length < INT32_MAX) {
        const uint64_t          at   = rise * begin + length / 2;
        const gfx3d_line_walk_t walk = {
            .x            = NV_2D_LINE_X(begin),
            .y            = NV_2D_LINE_Y(begin),
            .pixels       = stop - begin,
            .y_major      = axis,
            .x_step       = step_x,
            .y_step       = step_y,
            .error        = (int32_t) ((int64_t) (at % length) + (int64_t) rise - length),
            .increment    = (int32_t) rise,
            .decrement    = (int32_t) -length,
            .step_on_zero = 1,
        };
        nv_2d_walk(d, fill, &walk, box);
    } else {
        // A walk too long for gfx3d's 32-bit error term: its runs along the major axis, one rectangle each.
        const int64_t      steps = nv_2d_line_steps(rise, length, stop - 1) - nv_2d_line_steps(rise, length, begin) + 1;
        gfx3d_blit_rect_t *runs  = malloc(steps * sizeof(*runs));
        if (!runs)
            return 0;
        int64_t        i = begin;
        gfx3d_memory_t texel;
        nv_2d_fill_blit(&op, fill, box, &texel);
        for (int64_t run = 0; run < steps; run++) {
            const int64_t next = nv_2d_line_reaching(rise, length, i, stop, nv_2d_line_steps(rise, length, i) + 1);
            const int64_t x0 = NV_2D_LINE_X(i), x1 = NV_2D_LINE_X(next - 1);
            const int64_t y0 = NV_2D_LINE_Y(i), y1 = NV_2D_LINE_Y(next - 1);
            runs[run] = (gfx3d_blit_rect_t) { MIN(x0, x1), MIN(y0, y1), MAX(x0, x1) + 1, MAX(y0, y1) + 1, 0, 0 };
            i         = next;
        }
        op.rects      = runs;
        op.rect_count = steps;
        nv_gfx3d_blit(d, &op);
        free(runs);
    }
#undef NV_2D_LINE_X
#undef NV_2D_LINE_Y
    return !refused || nv_2d_past_limit(d);
}

void
nv_2d_walk(nv_t *d, const nv_2d_fill_t *fill, const gfx3d_line_walk_t *walk, nv_2d_rect_t bounds)
{
    if (fill->idle)
        return;
    gfx3d_blit_t   op;
    gfx3d_memory_t texel;
    nv_2d_fill_blit(&op, fill, bounds, &texel);
    nv_gfx3d_blit_line(d, &op, walk);
}

/* The rows of a triangle a fill draws: each charged, up to the first refused. */
typedef struct {
    nv_t               *device;
    const nv_2d_fill_t *fill;
    nv_2d_rect_t        box;
    int                 rows;    /* rows drawn */
    int                 refused; /* the first row refused, or INT_MAX */
} nv_2d_triangle_rows_t;

static void
nv_2d_triangle_row(void *data, int row, int left, int right)
{
    nv_2d_triangle_rows_t *triangle = data;
    left                            = MAX(left, triangle->box.left);
    right                           = MIN(right, triangle->box.right);
    if (row >= triangle->refused || left >= right)
        return;
    if (nv_2d_fill_refused(triangle->fill) || nv_2d_pixel_past(triangle->device, &triangle->fill->surface, right - 1, row)) {
        triangle->refused = row;
        return;
    }
    nv_2d_charge_fill(triangle->device, triangle->fill, right - left, 1);
    triangle->rows++;
}

/* gfx3d walks the triangle's edges in float, exact for vertices within ±2^24; past that the 32-bit vertices of class
   5Dh lose their low bits (no hardware reference for such vertices here). */
int
nv_2d_triangle(nv_t *d, const nv_2d_fill_t *fill, const int32_t x[3], const int32_t y[3], const nv_2d_rect_t *bounds)
{
    if (fill->idle)
        return 1;
    gfx3d_vertex_t vertices[3];
    memset(vertices, 0, sizeof(vertices));
    for (unsigned i = 0; i < 3; i++) {
        vertices[i].x = x[i];
        vertices[i].y = y[i];
    }
    nv_2d_triangle_rows_t triangle = { d, fill, nv_2d_fill_box(fill, *bounds), 0, INT_MAX };
    gfx3d_walk_triangle(&vertices[0], &vertices[1], &vertices[2], triangle.box.top, triangle.box.bottom, 0.0f,
                        nv_2d_triangle_row, &triangle);
    if (triangle.rows) {
        gfx3d_blit_t   op;
        gfx3d_memory_t texel;
        triangle.box.bottom = MIN(triangle.box.bottom, triangle.refused);
        nv_2d_fill_blit(&op, fill, triangle.box, &texel);
        nv_gfx3d_blit_triangle(d, &op, vertices);
    }
    return triangle.refused == INT_MAX || nv_2d_past_limit(d);
}

/* Whether a blit copies its source's bytes: into a Y8, Y16 or Y32 surface, which keeps their low bits, from Y32, and
   between surfaces of one layout, the 32-bit RGB formats being one. Other pairs convert by channels, a Y8 or Y16
   source's top byte in each colour channel, as images convert their pixels. envytools stops at NV3, whose blits read
   and write one format: the conversion is the model's choice. */
static int
nv_2d_blit_raw(const nv_2d_surface_t *source, const nv_2d_surface_t *destination)
{
    return destination->luma || (source->luma && source->bytes == 4) || (!source->luma && source->bytes == destination->bytes && source->rgb555 == destination->rgb555);
}

int
nv_2d_blit(nv_t *d, const nv_2d_blit_t *blit)
{
    const nv_2d_surface_t *surfaces[2]  = { &blit->destination, &blit->source };
    const int              coords[2][2] = {
        { blit->x,        blit->y        },
        { blit->source_x, blit->source_y }
    };
    uint32_t address[2], last[2];
    for (unsigned surface = 0; surface < (blit->source_memory ? 1u : 2u); surface++) {
        const nv_2d_surface_t *current = surfaces[surface];
        if (current->swizzled) {
            // The swizzled destination's pixels lie anywhere in it.
            if (nv_2d_pixel_past(d, current, (1 << current->log_width) - 1, (1 << current->log_height) - 1))
                return nv_2d_past_limit(d);
            address[surface] = current->base + current->offset;
            last[surface]    = (uint32_t) (address[surface] + ((uint64_t) current->bytes << current->log_width << current->log_height) - 1);
            continue;
        }
        const uint64_t offset = current->offset + (uint64_t) coords[surface][1] * current->pitch + coords[surface][0] * current->bytes;
        const uint64_t limit  = offset + (uint64_t) (blit->height - 1) * current->pitch + blit->width * current->bytes - 1;
        if (!current->wrap && (limit > current->limit || limit + current->base > d->svga.vram_mask))
            return nv_2d_past_limit(d);
        address[surface] = current->base + offset;
        last[surface]    = current->base + limit;
    }
    // A source under a swizzled destination is read in gfx3d's order: no traced driver blits so, and the hardware's
    // order for it is not known. Nor is it for an overlap of two pitches, which is walked by address as one of equal
    // pitches is: no source gives the hardware's draw.
    const int overlap = !blit->source_memory && !blit->destination.swizzled && address[0] <= last[1] && address[1] <= last[0] && !blit->as_copied;

    gfx3d_blit_t            op;
    const gfx3d_blit_rect_t pixels = { blit->x, blit->y, blit->x + blit->width, blit->y + blit->height,
                                       blit->source_x, blit->source_y };
    nv_2d_blit_onto(&op, &blit->destination, &blit->combine, blit->pixel);
    nv_2d_gfx3d_surface(&blit->source, &op.source.surface);
    op.source.kind = GFX3D_BLIT_SRC_SURFACE;
    if (blit->combine.mode != NV_2D_ROP) {
        // A blend weighs the source's channels, and its alpha where its format has one, else FFh.
        static const gfx3d_format_t luma[5] = { [1] = GFX3D_FMT_Y8, [2] = GFX3D_FMT_Y16, [4] = GFX3D_FMT_XRGB8888 };
        if (blit->source.luma)
            op.source.surface.format = luma[blit->source.bytes];
        else if (blit->source.bytes == 4 && !blit->source.alpha)
            op.source.surface.format = GFX3D_FMT_XRGB8888;
        op.source.convert       = GFX3D_CONVERT_CHANNELS;
        op.source.key_converted = 1;
    } else if (nv_2d_blit_raw(&blit->source, &blit->destination) && blit->source.bytes == blit->destination.bytes)
        op.source.surface.format = op.dst.format;
    else {
        if (blit->source.luma && blit->source.bytes == 2)
            op.source.surface.format = GFX3D_FMT_Y16;
        op.source.convert       = nv_2d_blit_raw(&blit->source, &blit->destination) ? GFX3D_CONVERT_BYTES : GFX3D_CONVERT_CHANNELS;
        op.source.key_converted = 1;
    }
    // Of the surfaces only an A8R8G8B8 pair's pixels have alpha; X8R8G8B8's and Y32's top bytes are none.
    if (blit->source.alpha)
        nv_2d_discard_alpha(&op, &blit->combine);
    if (blit->source_memory) {
        op.source.surface.buffer.memory = blit->source_memory;
        op.source.surface.wrap          = 0;
    }
    if (blit->key.enabled) {
        op.source_key.mode   = GFX3D_KEY_EQUAL;
        op.source_key.key    = blit->key.color;
        op.source_key.mask   = blit->key.mask;
        op.outcome[2].action = op.outcome[3].action = GFX3D_BLIT_STORE_NOTHING;
    }
    // Overlapping rows go pixel by pixel, from the end when the destination follows the source.
    if (overlap) {
        op.order     = GFX3D_BLIT_WALKED;
        op.x_reverse = op.y_reverse = address[0] > address[1];
    }
    op.rects      = &pixels;
    op.rect_count = 1;
    nv_gfx3d_blit(d, &op);
    return 1;
}

/* The PGRAPH addresses [*begin, *end) of rows `top` to before `bottom` of a surface, whole rows; all of a swizzled
   one. They hold every byte a 2D write to those rows reaches. */
static void
nv_2d_surface_rows(const nv_2d_surface_t *surface, int64_t top, int64_t bottom, uint32_t *begin, uint32_t *end)
{
    const uint64_t start = (uint64_t) surface->base + surface->offset;
    uint64_t       first = start;
    uint64_t       last  = start;
    if (surface->swizzled)
        last = start + ((uint64_t) surface->bytes << (surface->log_width + surface->log_height));
    else if (bottom > MAX(top, 0)) {
        first = start + (uint64_t) MAX(top, 0) * surface->pitch;
        last  = start + (uint64_t) bottom * surface->pitch;
    }
    *begin = (uint32_t) MIN(first, UINT32_MAX);
    *end   = (uint32_t) MIN(last, UINT32_MAX);
}

/* The PGRAPH addresses the rows of pixels [first, first + count) of a stream `width` pixels a row, at row `y` on,
   reach in a surface. */
static void
nv_2d_stream_bytes(const nv_2d_surface_t *surface, int y, uint64_t first, uint64_t count, unsigned width,
                   uint32_t *begin, uint32_t *end)
{
    if (!width || !count) {
        *begin = *end = 0;
        return;
    }
    nv_2d_surface_rows(surface, y + (int64_t) (first / width), y + (int64_t) ((first + count - 1) / width) + 1, begin,
                       end);
}

void
nv_2d_mono_bytes(const nv_2d_mono_t *mono, unsigned from, unsigned to, uint32_t *begin, uint32_t *end)
{
    nv_2d_stream_bytes(&mono->surface, mono->y, from, to > from ? to - from : 0, mono->stride, begin, end);
}

void
nv_2d_upload_bytes(const nv_2d_image_t *image, const nv_2d_cursor_t *cursor, unsigned count, uint32_t *begin,
                   uint32_t *end)
{
    const unsigned width = cursor->in_size & 0xffff;
    nv_2d_stream_bytes(&image->surface, (int16_t) (cursor->point >> 16),
                       (uint64_t) cursor->row * width + cursor->column, count, width, begin, end);
}

void
nv_2d_texels_bytes(const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor, uint64_t count, uint32_t *begin,
                   uint32_t *end)
{
    const unsigned width = cursor->in_size & 0xffff;
    nv_2d_stream_bytes(&texels->surface, (int16_t) (cursor->point >> 16),
                       (uint64_t) cursor->row * width + cursor->column, count, width, begin, end);
}

/* Narrows a blit's clip to the pixels of a surface a 2D write reaches: columns from 0 to the pitch, rows from 0, and
   each pixel's bytes up to the surface's limit and inside VRAM; a swizzled surface's width and height, all of it
   inside. Returns 0 when it reaches none. */
static int
nv_2d_clip_surface(const nv_t *d, const nv_2d_surface_t *surface, gfx3d_blit_t *op)
{
    if (surface->wrap || surface->swizzled) {
        op->clip_left = MAX(op->clip_left, 0);
        op->clip_top  = MAX(op->clip_top, 0);
        if (!surface->swizzled)
            return 1;
        op->clip_right  = MIN(op->clip_right, 1 << surface->log_width);
        op->clip_bottom = MIN(op->clip_bottom, 1 << surface->log_height);
        return !nv_2d_pixel_past(d, surface, (1 << surface->log_width) - 1, (1 << surface->log_height) - 1);
    }
    const int64_t bytes = surface->bytes;
    const int64_t pitch = surface->pitch;
    const int64_t width = pitch / bytes;
    if (!width || surface->base > d->svga.vram_mask)
        return 0;
    // the last byte a pixel may hold, from the surface's offset
    const int64_t last = (int64_t) MIN(surface->limit, d->svga.vram_mask - surface->base) - surface->offset;
    if (last < bytes - 1)
        return 0;
    // the rows wholly inside, then the pixels of the next
    const int64_t rows = last + 1 >= width * bytes ? (last + 1 - width * bytes) / pitch + 1 : 0;
    const int64_t part = MIN(MAX((last + 1 - rows * pitch) / bytes, 0), width);
    op->clip_left      = MAX(op->clip_left, 0);
    op->clip_top       = MAX(op->clip_top, 0);
    op->clip_right     = (int) MIN(op->clip_right, width);
    op->clip_bottom    = (int) MIN(op->clip_bottom, MIN(rows + 1, INT_MAX));
    if (part < width)
        op->clip_rect[op->clip_rects++] = (gfx3d_clip_rect_t) { (int) part, (int) rows, (int) width, (int) rows + 1, 1 };
    return 1;
}

/* The rectangles of pixels [from, to) of an image streamed row after row, `stride` pixels a row, at (x, y): the rest
   of the first row, the rows between and the start of the last, inside `width` columns and `height` rows. The source
   holds the stream from pixel `base`, a row `stride` texels on. Returns how many. */
static unsigned
nv_2d_stream_rects(uint64_t from, uint64_t to, unsigned stride, unsigned width, unsigned height, int x, int y,
                   uint64_t base, gfx3d_blit_rect_t rects[3])
{
    const uint64_t first      = from / stride;
    const uint64_t last       = (to - 1) / stride;
    const uint64_t rows[3][2] = {
        { first,     first + 1 },
        { first + 1, last      },
        { last,      last + 1  }
    };
    const uint64_t columns[3][2] = {
        { from % stride, first == last ? (to - 1) % stride + 1 : stride },
        { 0,             stride                                         },
        { 0,             (to - 1) % stride + 1                          }
    };
    unsigned count = 0;
    for (unsigned i = 0; i < (first == last ? 1u : 3u); i++) {
        const uint64_t left   = columns[i][0];
        const uint64_t right  = MIN(columns[i][1], width);
        const uint64_t top    = rows[i][0];
        const uint64_t bottom = MIN(rows[i][1], height);
        if (left < right && top < bottom)
            rects[count++] = (gfx3d_blit_rect_t) { x + (int) left, y + (int) top, x + (int) right, y + (int) bottom,
                                                   (int) (top * stride + left - base), 0 };
    }
    return count;
}

/* A bitmap's bits [from, end) under a blend, which gfx3d weighs from a surface alone: expanded into its two colors
   as A8R8G8B8, a clear bit of a transparent bitmap alpha 0, which stores nothing, and drawn as a surface of them,
   a row `stride` texels, a piece at a time. */
static void
nv_2d_mono_blend(nv_t *d, const nv_2d_mono_t *mono, const uint32_t *words, unsigned from, uint64_t end)
{
    enum { PIECE = 1024 };
    const unsigned stride     = mono->stride;
    const unsigned first_word = from / 32;
    uint32_t       texels[PIECE];
    for (uint64_t start = from; start < end;) {
        const uint64_t base = start & ~31ull;
        const uint64_t stop = MIN(base + PIECE, end);
        for (uint64_t k = base; k < stop; k++) {
            // bit k is bit k % 8 of byte k / 8, or with the bytes MSB first bit 7 - k % 8
            const unsigned bit = (unsigned) ((mono->msb_first ? k ^ 7 : k) % 32);
            const int      set = (words[k / 32 - first_word] >> bit) & 1;
            texels[k - base]   = set ? mono->argb[1] : mono->opaque ? mono->argb[0]
                                                                    : 0;
        }
        const gfx3d_memory_t memory = { (uint8_t *) texels, (uint32_t) (stop - base) * 4 };
        gfx3d_blit_t         op;
        gfx3d_blit_rect_t    rects[3];
        nv_2d_blit_onto(&op, &mono->surface, &mono->combine, mono->pixel);
        op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface.format        = GFX3D_FMT_ARGB8888;
        op.source.surface.buffer.memory = &memory;
        op.source.surface.buffer.pitch  = stride * 4;
        op.source.convert               = GFX3D_CONVERT_CHANNELS;
        op.source.alpha_mask            = mono->opaque ? GFX3D_ALPHA_MASK_OFF : GFX3D_ALPHA_MASK_DROP;
        op.clip_left                    = mono->clip.left;
        op.clip_top                     = mono->clip.top;
        op.clip_right                   = mono->clip.right;
        op.clip_bottom                  = mono->clip.bottom;
        if (!nv_2d_clip_surface(d, &mono->surface, &op))
            return;
        op.rects      = rects;
        op.rect_count = nv_2d_stream_rects(start, stop, stride, MIN(mono->width, mono->out_width), mono->out_height,
                                           mono->x, mono->y, base, rects);
        nv_gfx3d_blit(d, &op);
        start = stop;
    }
}

void
nv_2d_mono(nv_t *d, const nv_2d_mono_t *mono, const uint32_t *words, unsigned from, unsigned to)
{
    const unsigned stride = mono->stride;
    const uint64_t end    = MIN(to, (uint64_t) stride * mono->height);
    if (from >= end)
        return;
    if (mono->combine.mode != NV_2D_ROP) {
        nv_2d_mono_blend(d, mono, words, from, end);
        return;
    }
    const unsigned       base = from & ~31u;
    const gfx3d_memory_t bits = { (uint8_t *) words, (uint32_t) ((end + 31) / 32 - base / 32) * 4 };
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rects[3];
    nv_2d_blit_onto(&op, &mono->surface, &mono->combine, mono->pixel);
    op.source.kind                  = GFX3D_BLIT_SRC_MONO;
    op.source.surface.format        = GFX3D_FMT_Y8;
    op.source.surface.buffer.memory = &bits;
    op.source.bit_pitch             = stride;
    op.source.lsb_first             = !mono->msb_first;
    op.source.transparent           = !mono->opaque;
    op.source.foreground            = mono->colors[1];
    op.source.background            = mono->colors[0];
    op.clip_left                    = mono->clip.left;
    op.clip_top                     = mono->clip.top;
    op.clip_right                   = mono->clip.right;
    op.clip_bottom                  = mono->clip.bottom;
    if (!nv_2d_clip_surface(d, &mono->surface, &op))
        return;
    op.rects      = rects;
    op.rect_count = nv_2d_stream_rects(from, end, stride, MIN(mono->width, mono->out_width), mono->out_height,
                                       mono->x, mono->y, base, rects);
    nv_gfx3d_blit(d, &op);
}

/* A blit of an image's pixels in `pixels` onto its surface: through its clip, color key and combine, at the pixels a
   2D write reaches. gfx3d converts them: a Y8, Y16 or Y32 surface takes each pixel's low bytes and a 32-bit RGB
   surface A8R8G8B8 bytes as they are; otherwise gfx3d takes the channels of every pixel, a Y8 pixel's Y in each
   colour channel as NV1 and NV3 expand Y8 (envytools' pgraph_expand_color; untested there on the NV4 family). Returns
   0 when it reaches none. */
static int
nv_2d_image_blit(const nv_t *d, const nv_2d_image_t *image, const gfx3d_memory_t *pixels, gfx3d_blit_t *op)
{
    static const gfx3d_format_t formats[] = {
        [NV_2D_PIXELS_Y8]          = GFX3D_FMT_Y8,
        [NV_2D_PIXELS_R5G6B5]      = GFX3D_FMT_RGB565,
        [NV_2D_PIXELS_X8R8G8B8]    = GFX3D_FMT_XRGB8888,
        [NV_2D_PIXELS_A8R8G8B8]    = GFX3D_FMT_ARGB8888,
        [NV_2D_PIXELS_A1R5G5B5]    = GFX3D_FMT_ARGB1555,
        [NV_2D_PIXELS_X1R5G5B5]    = GFX3D_FMT_XRGB1555,
        [NV_2D_PIXELS_A2R10G10B10] = GFX3D_FMT_ARGB2101010,
        [NV_2D_PIXELS_Y16]         = GFX3D_FMT_Y16,
    };
    const nv_2d_combine_t *combine = &image->combine;
    const nv_2d_surface_t *surface = &image->surface;
    const int              raw     = surface->luma || (image->pixels == NV_2D_PIXELS_Y8 ? surface->bytes == 1 : image->pixels == NV_2D_PIXELS_A8R8G8B8 && surface->bytes != 2);
    nv_2d_blit_onto(op, &image->surface, combine, image->pixel);
    op->source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op->source.surface.format        = formats[image->pixels];
    op->source.surface.buffer.memory = pixels;
    op->source.convert               = raw ? GFX3D_CONVERT_BYTES : GFX3D_CONVERT_CHANNELS;
    nv_2d_discard_alpha(op, combine);
    if (image->pixel) {
        op->source.convert = image->pixel->convert;
        if (image->pixel->source_key.mode != GFX3D_KEY_OFF) {
            op->source_key        = image->pixel->source_key;
            op->outcome[2].action = op->outcome[3].action = GFX3D_BLIT_STORE_NOTHING;
        }
    }
    if (image->key.enabled) {
        op->source_key.mode      = GFX3D_KEY_EQUAL;
        op->source_key.key       = image->key.color;
        op->source_key.mask      = image->key.mask;
        op->source.key_converted = 1;
        op->outcome[2].action = op->outcome[3].action = GFX3D_BLIT_STORE_NOTHING;
    }
    if (image->clipped) {
        op->clip_left   = image->clip.left;
        op->clip_top    = image->clip.top;
        op->clip_right  = image->clip.right;
        op->clip_bottom = image->clip.bottom;
    }
    return nv_2d_clip_surface(d, &image->surface, op);
}

void
nv_2d_upload(nv_t *d, const nv_2d_image_t *image, nv_2d_cursor_t *cursor, const void *pixels, unsigned count)
{
    const unsigned width  = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    if (!width || cursor->row >= height || !count)
        return;
    const uint64_t first = (uint64_t) cursor->row * width + cursor->column;
    const uint64_t end   = MIN(first + count, (uint64_t) width * height);
    cursor->row          = end / width;
    cursor->column       = end % width;

    const unsigned       bytes  = nv_2d_pixel_bytes(image->pixels);
    const gfx3d_memory_t source = { (uint8_t *) pixels, (uint32_t) (end - first) * bytes };
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rects[3];
    if (!nv_2d_image_blit(d, image, &source, &op))
        return;
    op.source.surface.buffer.pitch = width * bytes;
    op.rects                       = rects;
    op.rect_count                  = nv_2d_stream_rects(first, end, width, MIN(width, cursor->out_size & 0xffff),
                                                        MIN(height, cursor->out_size >> 16), (int16_t) cursor->point,
                                                        (int16_t) (cursor->point >> 16), first, rects);
    nv_gfx3d_blit(d, &op);
}

/* The first pixel whose centre lies at or after a 12.20 position. */
static int64_t
nv_2d_pixel_at(int64_t position)
{
    return (position + 0x7ffff) >> 20;
}

/* The destination pixels a stretched image's pixels cover along an axis, from `origin`, a 12.20 position, `count`
   steps on: those whose centres lie from the lesser end to before the greater, so that a negative step covers them
   leftwards or upwards, mirrored. The drivers' unstretched steps of 1.0 + 2^-20 land each pixel in place. */
static void
nv_2d_stretch_span(int64_t origin, int32_t step, unsigned count, int64_t *first, int64_t *end)
{
    const int64_t other = origin + (int64_t) count * step;
    *first              = nv_2d_pixel_at(MIN(origin, other));
    *end                = nv_2d_pixel_at(MAX(origin, other));
}

/* The texels of a stretched row from destination pixel x on, `texels` of them from `origin`: pixel x, centre
   c = x * 2^20 + 2^19, takes texel (c - origin) / dx_du rounded down, or with a negative dx_du the texel t whose span
   from origin + (t + 1) dx_du to before origin + t dx_du holds c, (origin - c - 1) / -dx_du rounded down. */
static gfx3d_step_t
nv_2d_stretch_step(int64_t origin, int64_t x, int32_t dx_du, unsigned texels, int *first)
{
    const int64_t centre = x * 0x100000 + 0x80000;
    if (dx_du > 0) {
        const int64_t phase = centre - origin;
        *first              = (int) (phase / dx_du);
        return (gfx3d_step_t) { (uint32_t) (phase % dx_du), 0x100000, (uint32_t) dx_du, INT32_MAX };
    }
    const int64_t back  = -(int64_t) dx_du;
    const int64_t phase = origin - centre - 1;
    *first              = (int) (phase / back);
    return (gfx3d_step_t) { (uint32_t) (phase % back), (uint32_t) -0x100000, (uint32_t) back, (int32_t) texels - 1, 1 };
}

void
nv_2d_stretch_bytes(const nv_2d_stretch_t *stretch, const nv_2d_cursor_t *cursor, uint32_t *begin, uint32_t *end)
{
    const int64_t origin_y = (int16_t) (cursor->point >> 16) * 0x10000ll + (int64_t) cursor->row * stretch->dy_dv;
    int64_t       top, bottom;
    nv_2d_stretch_span(origin_y, stretch->dy_dv, 1, &top, &bottom);
    nv_2d_surface_rows(&stretch->image.surface, top, bottom, begin, end);
}

void
nv_2d_stretch(nv_t *d, const nv_2d_stretch_t *stretch, nv_2d_cursor_t *cursor, const void *pixels, unsigned count)
{
    const unsigned width  = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    if (!width || cursor->row >= height || !count)
        return;
    // A row's last pixel ends the call: the colors after it are dropped.
    const unsigned column = cursor->column;
    const unsigned row    = cursor->row;
    const unsigned drawn  = MIN(count, width - column);
    cursor->column += drawn;
    if (cursor->column == width) {
        cursor->column = 0;
        cursor->row++;
    }

    // Each pixel covers the destination pixels from its position to the next pixel's.
    const int64_t origin_x = (int16_t) cursor->point * 0x10000ll + (int64_t) column * stretch->dx_du;
    const int64_t origin_y = (int16_t) (cursor->point >> 16) * 0x10000ll + (int64_t) row * stretch->dy_dv;
    int64_t       left, right, top, bottom;
    nv_2d_stretch_span(origin_x, stretch->dx_du, drawn, &left, &right);
    nv_2d_stretch_span(origin_y, stretch->dy_dv, 1, &top, &bottom);
    const gfx3d_memory_t texels = { (uint8_t *) pixels, drawn * nv_2d_pixel_bytes(stretch->image.pixels) };
    gfx3d_blit_t         op;
    if (left >= right || top >= bottom || !nv_2d_image_blit(d, &stretch->image, &texels, &op))
        return;
    op.clip_left   = MAX(op.clip_left, stretch->clip.left);
    op.clip_top    = MAX(op.clip_top, stretch->clip.top);
    op.clip_right  = MIN(op.clip_right, stretch->clip.right);
    op.clip_bottom = MIN(op.clip_bottom, stretch->clip.bottom);
    op.source.y    = (gfx3d_step_t) { 0, 0, 1, INT32_MAX };
    // In pieces short enough for the 32-bit step.
    for (int64_t piece = left; piece < right; piece += 4096) {
        gfx3d_blit_rect_t rect = { (int) piece, (int) top, (int) MIN(right, piece + 4096), (int) bottom, 0, 0 };
        op.source.x            = nv_2d_stretch_step(origin_x, piece, stretch->dx_du, drawn, &rect.src_x);
        op.rects               = &rect;
        op.rect_count          = 1;
        nv_gfx3d_blit(d, &op);
    }
}

static unsigned
nv4_scaled_sample(int64_t position, unsigned size)
{
    return MIN(MAX(position, 0) >> 20, (int64_t) size - 1);
}

/* The gfx3d format of a scaled image's source format. */
static gfx3d_format_t
nv_2d_scaled_format(unsigned format)
{
    switch (format) {
        case NV_COLOR_A1R5G5B5:
            return GFX3D_FMT_ARGB1555;
        case NV_COLOR_X1R5G5B5:
            return GFX3D_FMT_XRGB1555;
        case NV_COLOR_R5G6B5:
            return GFX3D_FMT_RGB565;
        case NV_COLOR_X8R8G8B8:
            return GFX3D_FMT_XRGB8888;
        case NV_COLOR_V8YB8U8YA8:
            return GFX3D_FMT_YUYV;
        case NV_COLOR_YB8V8YA8U8:
            return GFX3D_FMT_UYVY;
        case NV_COLOR_Y8:
            return GFX3D_FMT_Y8;
        // AY8's byte is alpha as well as Y, by its name; no source documents it
        case NV_COLOR_AY8:
            return GFX3D_FMT_I8;
        default:
            return GFX3D_FMT_ARGB8888;
    }
}

int
nv_2d_scaled(nv_t *d, const nv_2d_scaled_t *scaled)
{
    const nv_2d_rect_t *rect       = &scaled->rect;
    const unsigned      bytes      = scaled->bytes;
    const unsigned      format     = scaled->format;
    const unsigned      filter     = scaled->filter;
    const int64_t       end_u      = scaled->u + (int64_t) (rect->right - rect->left - 1) * scaled->du;
    const int64_t       end_v      = scaled->v + (int64_t) (rect->bottom - rect->top - 1) * scaled->dv;
    const unsigned      pair       = format == 0x12 || format == 0x13; /* 4:2:2 pixels are read in their pairs */
    const unsigned      src_x      = nv4_scaled_sample(MIN(scaled->u, end_u), scaled->width) & ~pair;
    const unsigned      src_y      = nv4_scaled_sample(MIN(scaled->v, end_v), scaled->height);
    const unsigned      src_right  = nv4_scaled_sample(MAX(scaled->u, end_u) + filter * 0x100000, scaled->width) | pair;
    const unsigned      src_bottom = nv4_scaled_sample(MAX(scaled->v, end_v) + filter * 0x100000, scaled->height);
    const unsigned      row_bytes  = (src_right - src_x + 1) * bytes;
    const unsigned      rows       = src_bottom - src_y + 1;
    nv_dma_t            dma;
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

    // The rows read, as a source of their own, sampled at the steps, held to the texels read, with NV's rounded
    // bilinear filter.
    const gfx3d_memory_t texels   = { pixels, (uint32_t) image_bytes };
    nv_2d_resample_t     resample = {
            .image   = scaled->image,
            .texels  = &texels,
            .pitch   = row_bytes,
            .format  = nv_2d_scaled_format(format),
            .convert = GFX3D_CONVERT_CHANNELS,
            .filter  = filter ? GFX3D_FILTER_LINEAR : GFX3D_FILTER_NEAREST,
            .round   = 1,
            .rect    = *rect,
            .src_x   = (int) ((scaled->u >> 20) - src_x),
            .src_y   = (int) ((scaled->v >> 20) - src_y),
            .x       = { (uint32_t) (scaled->u & 0xfffff), (uint32_t) scaled->du, 0x100000, (int32_t) (src_right - src_x),  1 },
            .y       = { (uint32_t) (scaled->v & 0xfffff), (uint32_t) scaled->dv, 0x100000, (int32_t) (src_bottom - src_y), 1 },
    };
    // The read starts at a pair, so u's pixel within its pair is its bit 20.
    if (pair)
        resample.chroma_x = (gfx3d_step_t) { (uint32_t) (scaled->u & 0x1fffff), (uint32_t) scaled->du, 0x200000,
                                             (int32_t) ((src_right - src_x + 1) / 2 - 1), 1 };
    nv_2d_resample(d, &resample);
    free(pixels);
    return 1;
}

void
nv_2d_resample(nv_t *d, const nv_2d_resample_t *resample)
{
    const nv_2d_rect_t     *rect         = &resample->rect;
    const gfx3d_blit_rect_t pixels_drawn = { rect->left, rect->top, rect->right, rect->bottom, resample->src_x,
                                             resample->src_y };
    gfx3d_blit_t            op;
    if (!nv_2d_image_blit(d, &resample->image, resample->texels, &op))
        return;
    op.source.surface.format       = resample->format;
    op.source.surface.buffer.pitch = resample->pitch;
    op.source.convert              = resample->image.pixel ? resample->image.pixel->convert : resample->image.surface.luma ? GFX3D_CONVERT_BYTES
                                                                                                                           : resample->convert;
    op.source.chroma[0]            = resample->chroma[0];
    op.source.chroma[1]            = resample->chroma[1];
    op.source.filter               = resample->filter;
    op.source.round                = resample->round;
    op.source.x                    = resample->x;
    op.source.y                    = resample->y;
    if (resample->chroma_x.denominator)
        op.source.chroma_x = resample->chroma_x;
    op.rects      = &pixels_drawn;
    op.rect_count = 1;
    nv_gfx3d_blit(d, &op);
}

void
nv_2d_cursor_advance(nv_2d_cursor_t *cursor, uint64_t count)
{
    const unsigned width  = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    if (!width || cursor->row >= height)
        return;
    const uint64_t at = MIN((uint64_t) cursor->row * width + cursor->column + count, (uint64_t) width * height);
    cursor->row       = at / width;
    cursor->column    = at % width;
}

/* The columns and rows of a texel upload's surface its texels land in: its clip, the surface's width, and the rows of a
   swizzled surface. */
static nv_2d_rect_t
nv_2d_texels_box(const nv_2d_texels_t *texels)
{
    const nv_2d_surface_t *surface = &texels->surface;
    nv_2d_rect_t           box     = texels->clip;
    box.right                      = MIN(box.right, nv_2d_surface_width(surface));
    if (surface->swizzled)
        box.bottom = MIN(box.bottom, (int) (1u << surface->log_height));
    return box;
}

int
nv_2d_texels_inside(const nv_t *d, const nv_2d_texels_t *texels, const nv_2d_cursor_t *cursor, uint64_t count)
{
    const unsigned width  = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    if (!width || cursor->row >= height || !count)
        return 1;
    const uint64_t     first   = (uint64_t) cursor->row * width + cursor->column;
    const uint64_t     last    = MIN(first + count, (uint64_t) width * height) - 1;
    const int          one_row = first / width == last / width;
    const nv_2d_rect_t box     = nv_2d_texels_box(texels);
    const int          left    = MAX(box.left, (int16_t) cursor->point + (one_row ? (int) (first % width) : 0));
    const int          right   = MIN(box.right, (int16_t) cursor->point + (one_row ? (int) (last % width) + 1 : (int) width));
    const int          top     = MAX(box.top, (int16_t) (cursor->point >> 16) + (int) (first / width));
    const int          bottom  = MIN(box.bottom, (int16_t) (cursor->point >> 16) + (int) (last / width) + 1);
    if (left >= right || top >= bottom)
        return 1;
    // A swizzled surface's texels lie anywhere in it, a linear one's up to the last of its last row.
    if (texels->surface.swizzled)
        return left >= 0 && top >= 0 && !nv_2d_pixel_past(d, &texels->surface, (1 << texels->surface.log_width) - 1, (1 << texels->surface.log_height) - 1);
    return left >= 0 && top >= 0 && !nv_2d_pixel_past(d, &texels->surface, right - 1, bottom - 1);
}

/* The texels of a packet at the cursor drawn before the first that lies past the surface's limit or VRAM: all of
   them, `per`, when none does. */
static unsigned
nv_2d_texels_before_past(const nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t cursor, unsigned per)
{
    const nv_2d_rect_t box = nv_2d_texels_box(texels);
    for (unsigned i = 0; i < per && cursor.row < (cursor.in_size >> 16); i++) {
        const int x = (int16_t) cursor.point + (int) cursor.column;
        const int y = (int16_t) (cursor.point >> 16) + (int) cursor.row;
        nv_2d_cursor_advance(&cursor, 1);
        if (x >= box.left && x < box.right && y >= box.top && y < box.bottom && nv_2d_pixel_past(d, &texels->surface, x, y))
            return i;
    }
    return per;
}

/* Draws `count` texels of `bytes` at the cursor, moving it: as they are into a surface of their size or a Y surface,
   else converted by channels from their colour format, as image pixels are. */
static void
nv_2d_texels_draw(nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, const uint8_t *bytes, unsigned count)
{
    const unsigned width  = cursor->in_size & 0xffff;
    const unsigned height = cursor->in_size >> 16;
    if (!width || cursor->row >= height || !count)
        return;
    const uint64_t       first = (uint64_t) cursor->row * width + cursor->column;
    const uint64_t       end   = MIN(first + count, (uint64_t) width * height);
    const nv_2d_rect_t   box   = nv_2d_texels_box(texels);
    const gfx3d_memory_t data  = { (uint8_t *) bytes, count * texels->source_bytes };
    const int            raw   = texels->surface.luma || texels->surface.bytes == texels->source_bytes;
    gfx3d_blit_t         op;
    gfx3d_blit_rect_t    rects[3];
    nv_2d_cursor_advance(cursor, count);
    static const nv_2d_combine_t copy = { .mode = NV_2D_ROP, .rop = 0xcc };
    nv_2d_blit_onto(&op, &texels->surface, &copy, NULL);
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.format        = raw ? nv_2d_format(texels->source_bytes) : nv_2d_scaled_format(texels->color);
    op.source.convert               = raw ? GFX3D_CONVERT_BYTES : GFX3D_CONVERT_CHANNELS;
    op.source.surface.buffer.memory = &data;
    op.source.surface.buffer.pitch  = width * texels->source_bytes;
    op.clip_left                    = box.left;
    op.clip_top                     = box.top;
    op.clip_right                   = box.right;
    op.clip_bottom                  = box.bottom;
    op.rects                        = rects;
    op.rect_count                   = nv_2d_stream_rects(first, end, width, width, height, (int16_t) cursor->point,
                                                         (int16_t) (cursor->point >> 16), first, rects);
    nv_gfx3d_blit(d, &op);
}

int
nv_2d_texels(nv_t *d, const nv_2d_texels_t *texels, nv_2d_cursor_t *cursor, const uint64_t *packets, unsigned count)
{
    const unsigned per = 8 / texels->source_bytes;
    if (nv_2d_texels_inside(d, texels, cursor, (uint64_t) count * per)) {
        nv_2d_texels_draw(d, texels, cursor, (const uint8_t *) packets, count * per);
        return 1;
    }
    // Each packet stops at its first texel past the surface, which still moves the cursor.
    int inside = 1;
    for (unsigned i = 0; i < count; i++) {
        const unsigned drawn = nv_2d_texels_before_past(d, texels, *cursor, per);
        nv_2d_texels_draw(d, texels, cursor, (const uint8_t *) &packets[i], drawn);
        if (drawn < per) {
            nv_2d_cursor_advance(cursor, 1);
            inside = 0;
        }
    }
    return inside || nv_2d_past_limit(d);
}

/* Pieces of a byte copy, each `length` bytes from `source` to `destination`: a system memory address, or a PGRAPH
   address in VRAM. Byte i of a piece moves from source + i x the input increment to destination + i x the output
   increment. The bytes a piece reaches on each side are staged `at` their offset in a buffer of system memory bytes,
   [0] the input's and [1] the output's. */
#define NV_2D_COPY_PIECES 256
#define NV_2D_COPY_BYTES  65536

typedef struct {
    uint32_t source, destination, length, at[2];
} nv_2d_copy_piece_t;

struct nv_2d_copier_t {
    unsigned           from_target, to_target;
    unsigned           increment[2];
    nv_2d_copy_piece_t pieces[NV_2D_COPY_PIECES];
    unsigned           count, bytes[2];
    uint8_t            buffer[2][NV_2D_COPY_BYTES];
};

/* The bytes `length` bytes moved `increment` apart reach, from the first to the last. */
static uint32_t
nv_2d_copy_reach(uint32_t length, unsigned increment)
{
    return length ? (length - 1) * increment + 1 : 0;
}

/* How many bytes moved `increment` apart lie in the first `span` bytes. */
static uint32_t
nv_2d_copy_fit(uint32_t span, unsigned increment)
{
    return span ? (span - 1) / increment + 1 : 0;
}

/* Moves a group of pieces: system memory bytes through the bus, as one bus transfer each way, and the bytes as one
   gfx3d copy of bytes, a rectangle a piece, each reading what the ones before it wrote. A piece of increments other
   than 1 is a column of one byte a row, each side's rows its increment apart, and the system memory bytes between
   those it writes are read first, so that they stay. */
static void
nv_2d_copy_pieces(nv_t *d, nv_2d_copier_t *group)
{
    const nv_2d_copy_piece_t *pieces      = group->pieces;
    const unsigned           *increment   = group->increment;
    const int                 from_system = group->from_target != NV_DMA_TARGET_VRAM;
    const int                 to_system   = group->to_target != NV_DMA_TARGET_VRAM;
    const int                 across      = increment[0] == 1 && increment[1] == 1;
    if (from_system) {
        for (unsigned i = 0; i < group->count; i++)
            nv_dma_bus_read(d, pieces[i].source, group->buffer[0] + pieces[i].at[0],
                            nv_2d_copy_reach(pieces[i].length, increment[0]));
        nv_bus_master(d, group->from_target, group->bytes[0]);
    }
    if (to_system && !across) {
        for (unsigned i = 0; i < group->count; i++)
            nv_dma_bus_read(d, pieces[i].destination, group->buffer[1] + pieces[i].at[1],
                            nv_2d_copy_reach(pieces[i].length, increment[1]));
    }
    const gfx3d_memory_t staged[2] = {
        { group->buffer[0], group->bytes[0] },
        { group->buffer[1], group->bytes[1] }
    };
    gfx3d_blit_rect_t rects[NV_2D_COPY_PIECES];
    gfx3d_blit_t      op;
    gfx3d_blit_reset(&op);
    op.dst.format                   = GFX3D_FMT_Y8;
    op.dst.buffer.pitch             = increment[1];
    op.dst.buffer.memory            = to_system ? &staged[1] : NULL;
    op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
    op.source.surface.format        = GFX3D_FMT_Y8;
    op.source.surface.buffer.pitch  = increment[0];
    op.source.surface.buffer.memory = from_system ? &staged[0] : NULL;
    for (unsigned i = 0; i < group->count; i++) {
        const int x      = to_system ? (int) pieces[i].at[1] : (int) pieces[i].destination;
        const int length = (int) pieces[i].length;
        rects[i]         = (gfx3d_blit_rect_t) { x, 0, x + (across ? length : 1), across ? 1 : length,
                                         from_system ? (int) pieces[i].at[0] : (int) pieces[i].source, 0 };
    }
    op.rects      = rects;
    op.rect_count = group->count;
    nv_gfx3d_blit(d, &op);
    if (to_system) {
        for (unsigned i = 0; i < group->count; i++)
            nv_dma_bus_write(d, pieces[i].destination, group->buffer[1] + pieces[i].at[1],
                             nv_2d_copy_reach(pieces[i].length, increment[1]));
        nv_bus_master(d, group->to_target, group->bytes[1]);
    }
    group->count = group->bytes[0] = group->bytes[1] = 0;
}

nv_2d_copier_t *
nv_2d_copier_open_strided(unsigned from_target, unsigned to_target, unsigned input_increment,
                          unsigned output_increment)
{
    nv_2d_copier_t *copier = malloc(sizeof(*copier));
    if (!copier)
        return NULL;
    copier->from_target  = from_target;
    copier->to_target    = to_target;
    copier->increment[0] = input_increment;
    copier->increment[1] = output_increment;
    copier->count = copier->bytes[0] = copier->bytes[1] = 0;
    return copier;
}

nv_2d_copier_t *
nv_2d_copier_open(unsigned from_target, unsigned to_target)
{
    return nv_2d_copier_open_strided(from_target, to_target, 1, 1);
}

/* Adds a piece to a group, moving the group first when it is full. System memory to system memory goes through the
   bus a piece at a time, as one piece may read what another wrote. */
void
nv_2d_copier_add(nv_t *d, nv_2d_copier_t *group, uint32_t source, uint32_t destination, uint32_t length)
{
    const uint32_t reach[2] = { nv_2d_copy_reach(length, group->increment[0]),
                                nv_2d_copy_reach(length, group->increment[1]) };
    if (group->count == NV_2D_COPY_PIECES || group->bytes[0] + reach[0] > NV_2D_COPY_BYTES || group->bytes[1] + reach[1] > NV_2D_COPY_BYTES)
        nv_2d_copy_pieces(d, group);
    group->pieces[group->count++] = (nv_2d_copy_piece_t) {
        source, destination, length, { group->bytes[0], group->bytes[1] }
    };
    group->bytes[0] += reach[0];
    group->bytes[1] += reach[1];
    if (group->from_target != NV_DMA_TARGET_VRAM && group->to_target != NV_DMA_TARGET_VRAM)
        nv_2d_copy_pieces(d, group);
}

void
nv_2d_copier_close(nv_t *d, nv_2d_copier_t *copier)
{
    if (copier->count)
        nv_2d_copy_pieces(d, copier);
    free(copier);
}

int
nv_2d_copy(nv_t *d, const nv_2d_copy_t *copy, unsigned *fault)
{
    const unsigned  rows      = copy->rows;
    const unsigned *increment = copy->increment;
    nv_dma_t        input, output;
    unsigned        refused = 0;
    if (!fault)
        fault = &refused;
    *fault = 0;
    if (!nv_dma_load(d, copy->input, &input))
        *fault = NV_2D_COPY_INPUT_FAULT;
    else if (!nv_dma_load(d, copy->output, &output))
        *fault = NV_2D_COPY_OUTPUT_FAULT;
    if (*fault)
        return 0;
    if (copy->width && rows) {
        for (unsigned side = 0; side < 2; side++) {
            // The first and the last row bound the bytes a side reaches, whichever way its pitch goes.
            const int64_t  first = copy->offset[side];
            const int64_t  last  = first + (int64_t) (rows - 1) * copy->pitch[side];
            const uint32_t limit = side ? output.limit : input.limit;
            if (MIN(first, last) < 0 || (uint64_t) MAX(first, last) + nv_2d_copy_reach(copy->width, increment[side]) - 1 > limit) {
                *fault = side ? NV_2D_COPY_OUTPUT_FAULT : NV_2D_COPY_INPUT_FAULT;
                return 0;
            }
        }
    }

    nv_2d_copier_t *group = nv_2d_copier_open_strided(input.target, output.target, increment[0], increment[1]);
    if (!group)
        return 0;
    int copied = 1;
    for (unsigned row = 0; row < rows && copied; row++) {
        const uint64_t src_row = (uint64_t) ((int64_t) copy->offset[0] + (int64_t) row * copy->pitch[0]);
        const uint64_t dst_row = (uint64_t) ((int64_t) copy->offset[1] + (int64_t) row * copy->pitch[1]);
        for (unsigned done = 0; done < copy->width;) {
            uint32_t       src, dst;
            const unsigned src_span = nv_dma_span(d, &input, src_row + (uint64_t) done * increment[0], 0, &src);
            const unsigned dst_span = nv_dma_span(d, &output, dst_row + (uint64_t) done * increment[1], 1, &dst);
            unsigned       length   = MIN(MIN(nv_2d_copy_fit(src_span, increment[0]), nv_2d_copy_fit(dst_span, increment[1])),
                                          copy->width - done);
            if (!length) {
                *fault = nv_2d_copy_fit(src_span, increment[0]) ? NV_2D_COPY_OUTPUT_FAULT : NV_2D_COPY_INPUT_FAULT;
                copied = 0;
                break;
            }
            // A piece in VRAM stays inside a tile block, which keeps its PGRAPH addresses in a row.
            uint32_t tiled = src;
            if (!input.target)
                length = nv_2d_copy_fit(nv_pfb_graph_span(d, &tiled, nv_2d_copy_reach(length, increment[0])),
                                        increment[0]);
            tiled = dst;
            if (!output.target)
                length = nv_2d_copy_fit(nv_pfb_graph_span(d, &tiled, nv_2d_copy_reach(length, increment[1])),
                                        increment[1]);
            nv_2d_copier_add(d, group, src, dst, length);
            done += length;
        }
    }
    nv_2d_copier_close(d, group);
    return copied;
}
