/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 to NV15 2D executor against oracle
 *          vectors. Each vector is one operation drawn into a memory
 *          seeded from a number: video memory, tiled or not, system
 *          memory, and DMA objects paging into either. It holds the
 *          digests of the memory before and after, what the executor
 *          returned, where a streamed image left its cursor, and a hash
 *          of the PGRAPH time it charged.
 *
 *          The vectors (nv_2d_vectors.h) were recorded from the CPU
 *          executor that drew every pixel itself, before the 2D
 *          operations moved onto gfx3d, from seeded random operations of
 *          every kind: fills, lines and triangles crossing clips, surface
 *          limits and the end of video memory, blits that overlap, the
 *          formats, raster operations, patterns, colour keys, clips,
 *          beta, steps and filters of each, swizzled targets, tiled
 *          video memory and paged DMA objects.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

#define VRAM_SIZE (1u << 18)
#define SYS_SIZE  (1u << 18)
#define DMAS      4
#define DMA_PAGES 64

enum {
    OP_FILL,
    OP_LINE,
    OP_TRIANGLE,
    OP_BLIT,
    OP_MONO,
    OP_UPLOAD,
    OP_STRETCH,
    OP_SCALED,
    OP_TEXELS,
    OP_COPY,
    OPS
};

static const char *const op_names[OPS] = { "fill", "line", "triangle", "blit", "mono",
                                           "upload", "stretch", "scaled", "texels", "copy" };

/* One operation and what it did. run() names the parameters p of each operation. */
typedef struct {
    uint8_t  op;
    uint32_t world; /* seed of the memory */
    uint32_t data;  /* seed of the pattern and of the data streamed */
    int64_t  p[36];
    uint64_t before;
    uint64_t after;
    uint32_t charges;
    int32_t  result; /* returned; for texels, the packets refused */
    uint32_t cursor; /* where a streamed image left its column, and its row in the high half */
} nv_2d_vector_t;

#include "nv_2d_vectors.h"

/* A DMA object: instance i is dma[i - 1], of pages present and writable. */
typedef struct {
    unsigned target; /* 0 video memory, 2 system memory */
    uint32_t adjust;
    int      linear;
    uint32_t limit;
    uint32_t pte[DMA_PAGES];
} dma_object_t;

static uint8_t      vram[VRAM_SIZE];
static uint8_t      sys[SYS_SIZE];
static uint8_t      changed[VRAM_SIZE >> 12];
static uint32_t     blocks[VRAM_SIZE / NV10_TILE_BLOCK];
static dma_object_t dma[DMAS];
static monitor_t    monitor;
static nv_t         nv;
static uint32_t     charges;

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

static uint64_t
next64(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15ull);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static uint32_t
next32(uint64_t *state)
{
    return (uint32_t) next64(state);
}

static void
fill_random(uint8_t *bytes, uint32_t size, uint64_t *state)
{
    for (uint32_t i = 0; i < size; i += 8) {
        const uint64_t value = next64(state);

        memcpy(bytes + i, &value, 8);
    }
}

/* The memory of a seed: both memories' bytes, whether video memory is tiled and its blocks, and the DMA objects. */
static void
seed_world(uint32_t seed)
{
    uint64_t state = seed;

    fill_random(vram, VRAM_SIZE, &state);
    fill_random(sys, SYS_SIZE, &state);
    for (uint32_t i = 0; i < VRAM_SIZE / NV10_TILE_BLOCK; i++)
        blocks[i] = i * NV10_TILE_BLOCK;
    nv.graph_map.active = (next32(&state) % 100) < 40;
    if (nv.graph_map.active)
        for (uint32_t i = VRAM_SIZE / NV10_TILE_BLOCK - 1; i > 0; i--) {
            const uint32_t j = next32(&state) % (i + 1);
            const uint32_t t = blocks[i];

            blocks[i] = blocks[j];
            blocks[j] = t;
        }
    for (unsigned i = 0; i < DMAS; i++) {
        dma_object_t  *o     = &dma[i];
        const uint32_t pages = (i & 1) ? (SYS_SIZE / 4096) : (VRAM_SIZE / 4096);

        o->target = (i & 1) ? 2 : 0;
        o->adjust = (next32(&state) & 1) ? (next32(&state) & 0xfff) : 0;
        o->linear = (next32(&state) % 100) < 30;
        o->limit  = 1 + next32(&state) % (DMA_PAGES * 4096 - 4096 - 2);
        for (unsigned p = 0; p < DMA_PAGES; p++)
            o->pte[p] = ((next32(&state) % pages) * 4096) | 3;
        if (o->linear)
            o->pte[0] = ((next32(&state) % (pages / 2)) * 4096) | 3;
    }
    memset(changed, 0, sizeof(changed));
    charges = 0x811c9dc5;
}

static uint64_t
digest(void)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    uint64_t word;

    for (uint32_t i = 0; i < VRAM_SIZE; i += 8) {
        memcpy(&word, vram + i, 8);
        hash = (hash ^ word) * 0x100000001b3ull;
    }
    for (uint32_t i = 0; i < SYS_SIZE; i += 8) {
        memcpy(&word, sys + i, 8);
        hash = (hash ^ word) * 0x100000001b3ull;
    }
    return hash;
}

/* The engines the executor reaches, over the seeded memory. */

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    const uint64_t words[2] = { core_cycles, bytes };

    (void) d;
    for (unsigned i = 0; i < 2; i++)
        for (unsigned b = 0; b < 64; b += 8)
            charges = (charges ^ (uint8_t) (words[i] >> b)) * 0x01000193u;
}

unsigned
nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length)
{
    if (!d->graph_map.active)
        return length;
    const unsigned contiguous = NV10_TILE_BLOCK - (*address & (NV10_TILE_BLOCK - 1));
    *address                  = nv10_pfb_map_address(&d->graph_map, *address);
    return MIN(length, contiguous);
}

int
nv_dma_load(const nv_t *d, unsigned instance, nv_dma_t *object)
{
    (void) d;
    if (!instance || (instance > DMAS))
        return 0;
    object->object = instance;
    object->flags  = (dma[instance - 1].adjust << 20) | (dma[instance - 1].linear ? 0x2000 : 0) | 0x1000
        | (dma[instance - 1].target << 16);
    object->limit  = dma[instance - 1].limit;
    object->target = dma[instance - 1].target;
    return 1;
}

unsigned
nv_dma_span(const nv_t *d, const nv_dma_t *object, uint64_t offset, int write, uint32_t *address)
{
    const dma_object_t *o        = &dma[object->object - 1];
    const uint64_t      adjusted = offset + (object->flags >> 20);
    const int           linear   = object->flags & 0x2000;
    const uint64_t      page     = linear ? 0 : (adjusted >> 12);
    const uint32_t      pte      = (page < DMA_PAGES) ? o->pte[page] : 0;
    const uint64_t      physical = (pte & ~0xfffu) + (linear ? adjusted : (adjusted & 0xfff));

    if ((offset > object->limit) || (adjusted > UINT32_MAX))
        return 0;
    if (!(pte & 1) || (write && !(pte & 2)) || (physical > (object->target ? (SYS_SIZE - 1) : d->svga.vram_mask)))
        return 0;
    *address = (uint32_t) physical;
    return MIN(4096 - (*address & 0xfff), (uint64_t) object->limit - offset + 1);
}

void
nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length)
{
    (void) d;
    for (unsigned i = 0; i < length; i++)
        dest[i] = sys[(address + i) % SYS_SIZE];
}

void
nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length)
{
    (void) d;
    for (unsigned i = 0; i < length; i++)
        sys[(address + i) % SYS_SIZE] = src[i];
}

int
nv_dma_read(const nv_t *d, const nv_dma_t *object, uint64_t offset, uint8_t *dest, unsigned size)
{
    for (unsigned copied = 0; copied < size;) {
        uint32_t address;
        unsigned length = nv_dma_span(d, object, offset + copied, 0, &address);

        if (!length)
            return 0;
        length = MIN(length, size - copied);
        if (object->target)
            nv_dma_bus_read(d, address, dest + copied, length);
        else {
            length = nv_pfb_graph_span(d, &address, length);
            memcpy(dest + copied, d->svga.vram + address, length);
        }
        copied += length;
    }
    return 1;
}

/* The renderer bridge as the CPU executor sees it without a GPU lane. */

int
nv_gfx3d_deferred(const nv_t *d)
{
    (void) d;
    return 0;
}

void
nv_gfx3d_release(const nv_t *d)
{
    (void) d;
}

void
nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size)
{
    (void) d;
    (void) address;
    (void) size;
}

void
nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size)
{
    (void) d;
    (void) address;
    (void) size;
}

int
nv_gfx3d_fill(const nv_t *d, uint32_t offset, unsigned pitch, unsigned bytes, int left, int top, int right, int bottom,
              uint32_t value)
{
    (void) d;
    (void) offset;
    (void) pitch;
    (void) bytes;
    (void) left;
    (void) top;
    (void) right;
    (void) bottom;
    (void) value;
    return 0;
}

int
nv_gfx3d_copy(const nv_t *d, uint32_t source, uint32_t destination, unsigned source_pitch, unsigned destination_pitch,
              int width, int height)
{
    (void) d;
    (void) source;
    (void) destination;
    (void) source_pitch;
    (void) destination_pitch;
    (void) width;
    (void) height;
    return 0;
}

typedef struct {
    nv4_solid_span_fn span;
    void             *data;
    int               clip_left;
    int               clip_right;
    int               completed;
} triangle_spans_t;

static void
triangle_span(void *priv, int y, int x0, int x1)
{
    triangle_spans_t *t = (triangle_spans_t *) priv;

    x0 = MAX(x0, t->clip_left);
    x1 = MIN(x1, t->clip_right);
    if (t->completed && (x0 < x1))
        t->completed = t->span(t->data, y, x0, x1);
}

int
nv_gfx3d_triangle_spans(const int16_t x[3], const int16_t y[3], const int clip[4], nv4_solid_span_fn span, void *data)
{
    triangle_spans_t spans = { span, data, clip[0], clip[2], 1 };
    gfx3d_vertex_t   v[3];

    memset(v, 0, sizeof(v));
    for (int i = 0; i < 3; i++) {
        v[i].x = x[i];
        v[i].y = y[i];
    }
    gfx3d_walk_triangle(&v[0], &v[1], &v[2], clip[1], clip[3], 0.0f, triangle_span, &spans);
    return spans.completed;
}

/* The operations, from their parameters and the data seed. */

static void
surface_at(const int64_t *p, nv_2d_surface_t *s)
{
    s->base       = (uint32_t) p[0];
    s->offset     = (uint32_t) p[1];
    s->pitch      = (uint32_t) p[2];
    s->limit      = (uint32_t) p[3];
    s->bytes      = (unsigned) p[4];
    s->swizzled   = (int) p[5];
    s->log_width  = (unsigned) p[6];
    s->log_height = (unsigned) p[7];
}

static nv_2d_rect_t
rect_at(const int64_t *p)
{
    return (nv_2d_rect_t) { (int) p[0], (int) p[1], (int) p[2], (int) p[3] };
}

static void
key_at(const int64_t *p, nv_2d_key_t *key)
{
    key->enabled = (int) p[0];
    key->color   = (uint32_t) p[1];
    key->mask    = (uint32_t) p[2];
}

static void
pattern_of(uint32_t config, uint64_t *state, nv_2d_pattern_t *pattern)
{
    pattern->config = config;
    for (unsigned i = 0; i < 2; i++) {
        pattern->color[i]  = next32(state);
        pattern->bitmap[i] = next32(state);
    }
    for (unsigned i = 0; i < 64; i++)
        pattern->colors[i] = next32(state) & 0xffffff;
}

/* surface 0-7, color 8, rop 9, pattern 10, past pitch 11 */
static void
fill_at(const int64_t *p, uint64_t *state, nv_2d_pattern_t *pattern, nv_2d_fill_t *fill)
{
    surface_at(p, &fill->surface);
    fill->color = (uint32_t) p[8];
    fill->rop   = (uint8_t) p[9];
    pattern_of((uint32_t) p[10], state, pattern);
    fill->pattern    = pattern;
    fill->past_pitch = (int) p[11];
}

/* surface 0-7, mode 8, rop 9, beta4 10, pattern 11, key 12-14, clipped 15, clip 16-19 */
static void
image_at(const int64_t *p, uint64_t *state, nv_2d_pattern_t *pattern, nv_2d_image_t *image)
{
    surface_at(p, &image->surface);
    image->combine.mode  = (unsigned) p[8];
    image->combine.rop   = (uint8_t) p[9];
    image->combine.beta4 = (uint32_t) p[10];
    pattern_of((uint32_t) p[11], state, pattern);
    image->combine.pattern = pattern;
    key_at(p + 12, &image->key);
    image->clipped = (int) p[15];
    image->clip    = rect_at(p + 16);
}

static nv_2d_cursor_t
cursor_of(uint32_t point, uint32_t out_size, uint32_t in_size)
{
    return (nv_2d_cursor_t) { point, out_size, in_size, 0, 0 };
}

/* Runs a vector's operation on the memory of its seed. */
static void
run(const nv_2d_vector_t *v, int32_t *result, uint32_t *cursor)
{
    const int64_t  *p     = v->p;
    uint64_t        state = v->data;
    nv_2d_pattern_t pattern;
    nv_2d_fill_t    fill;

    *result = 1;
    *cursor = 0;
    switch (v->op) {
        case OP_FILL:
            /* fill 0-11, rect 12-15 */
            fill_at(p, &state, &pattern, &fill);
            *result = nv_2d_fill(&nv, &fill, rect_at(p + 12));
            break;
        case OP_LINE:
            {
                /* fill 0-11, from 12-13, to 14-15, bounds 16-19 */
                const int32_t      from[2] = { (int32_t) p[12], (int32_t) p[13] };
                const int32_t      to[2]   = { (int32_t) p[14], (int32_t) p[15] };
                const nv_2d_rect_t bounds  = rect_at(p + 16);

                fill_at(p, &state, &pattern, &fill);
                *result = nv_2d_line(&nv, &fill, from, to, &bounds);
                break;
            }
        case OP_TRIANGLE:
            {
                /* fill 0-11, x 12-14, y 15-17, bounds 18-21 */
                const int16_t      x[3]   = { (int16_t) p[12], (int16_t) p[13], (int16_t) p[14] };
                const int16_t      y[3]   = { (int16_t) p[15], (int16_t) p[16], (int16_t) p[17] };
                const nv_2d_rect_t bounds = rect_at(p + 18);

                fill_at(p, &state, &pattern, &fill);
                *result = nv_2d_triangle(&nv, &fill, x, y, &bounds);
                break;
            }
        case OP_BLIT:
            {
                /* destination 0-7, source 8-15, source x 16, y 17, x 18, y 19, width 20, height 21, rop 22,
                   pattern 23, key 24-26, R5G6B5 27 */
                nv_2d_blit_t blit;

                surface_at(p, &blit.destination);
                surface_at(p + 8, &blit.source);
                blit.source_x = (int) p[16];
                blit.source_y = (int) p[17];
                blit.x        = (int) p[18];
                blit.y        = (int) p[19];
                blit.width    = (int) p[20];
                blit.height   = (int) p[21];
                blit.rop      = (uint8_t) p[22];
                pattern_of((uint32_t) p[23], &state, &pattern);
                blit.pattern = &pattern;
                key_at(p + 24, &blit.key);
                blit.rgb565 = (int) p[27];
                *result     = nv_2d_blit(&nv, &blit);
                break;
            }
        case OP_MONO:
            {
                /* surface 0-7, rop 8, pattern 9, colors 10-11, opaque 12, MSB first 13, width 14, height 15, stride 16,
                   out width 17, out height 18, x 19, y 20, clip 21-24; the bitmap's words from the seed */
                nv_2d_mono_t mono;
                unsigned     words;
                unsigned     next_bit = 0;

                surface_at(p, &mono.surface);
                mono.rop = (uint8_t) p[8];
                pattern_of((uint32_t) p[9], &state, &pattern);
                mono.pattern    = &pattern;
                mono.colors[0]  = (uint32_t) p[10];
                mono.colors[1]  = (uint32_t) p[11];
                mono.opaque     = (int) p[12];
                mono.msb_first  = (int) p[13];
                mono.width      = (unsigned) p[14];
                mono.height     = (unsigned) p[15];
                mono.stride     = (unsigned) p[16];
                mono.out_width  = (unsigned) p[17];
                mono.out_height = (unsigned) p[18];
                mono.x          = (int) p[19];
                mono.y          = (int) p[20];
                mono.clip       = rect_at(p + 21);
                words           = (mono.stride * mono.height + 31) / 32;
                for (unsigned i = 0; i < words; i++)
                    nv_2d_mono(&nv, &mono, next32(&state), &next_bit);
                *cursor = next_bit;
                break;
            }
        case OP_UPLOAD:
            {
                /* image 0-19, point 20, out size 21, in size 22, color mask 23; the colors from the seed, in runs of 1
                   to 8 */
                nv_2d_image_t  image;
                nv_2d_cursor_t at     = cursor_of((uint32_t) p[20], (uint32_t) p[21], (uint32_t) p[22]);
                const unsigned pixels = (at.in_size & 0xffff) * (at.in_size >> 16);
                uint32_t      *colors = malloc((pixels + 8) * sizeof(uint32_t));

                image_at(p, &state, &pattern, &image);
                for (unsigned i = 0; i < pixels; i++)
                    colors[i] = next32(&state) & (uint32_t) p[23];
                for (unsigned i = 0; i < pixels;) {
                    const unsigned run = MIN(1 + next32(&state) % 8, pixels - i);

                    nv_2d_upload(&nv, &image, &at, colors + i, run);
                    i += run;
                }
                free(colors);
                *cursor = at.column | (at.row << 16);
                break;
            }
        case OP_STRETCH:
            {
                /* image 0-19, clip 20-23, dx/du 24, dy/dv 25, point 26, in size 27, colors a call 28; the colors from
                   the seed */
                nv_2d_stretch_t stretch;
                nv_2d_cursor_t  at     = cursor_of((uint32_t) p[26], 0, (uint32_t) p[27]);
                const unsigned  per    = (unsigned) p[28];
                const unsigned  pixels = (at.in_size & 0xffff) * (at.in_size >> 16) * per;
                uint32_t       *colors = malloc((pixels + 2) * sizeof(uint32_t));

                image_at(p, &state, &pattern, &stretch.image);
                stretch.clip  = rect_at(p + 20);
                stretch.dx_du = (int32_t) p[24];
                stretch.dy_dv = (int32_t) p[25];
                for (unsigned i = 0; i < pixels; i++)
                    colors[i] = next32(&state);
                for (unsigned i = 0; (i < pixels) && (at.row < (at.in_size >> 16)); i += per)
                    nv_2d_stretch(&nv, &stretch, &at, colors + i, per);
                free(colors);
                *cursor = at.column | (at.row << 16);
                break;
            }
        case OP_SCALED:
            {
                /* DMA object 0, offset 1, pitch 2, format 3, bytes 4, width 5, height 6, filter 7, u 8, v 9, du 10,
                   dv 11, rect 12-15, image 16-35 */
                nv_2d_scaled_t scaled;

                scaled.dma    = (uint16_t) p[0];
                scaled.offset = (uint32_t) p[1];
                scaled.pitch  = (uint32_t) p[2];
                scaled.format = (unsigned) p[3];
                scaled.bytes  = (unsigned) p[4];
                scaled.width  = (unsigned) p[5];
                scaled.height = (unsigned) p[6];
                scaled.filter = (unsigned) p[7];
                scaled.u      = p[8];
                scaled.v      = p[9];
                scaled.du     = (int32_t) p[10];
                scaled.dv     = (int32_t) p[11];
                scaled.rect   = rect_at(p + 12);
                image_at(p + 16, &state, &pattern, &scaled.image);
                *result = nv_2d_scaled(&nv, &scaled);
                break;
            }
        case OP_TEXELS:
            {
                /* surface 0-7, source bytes 8, clip 9-12, point 13, in size 14; the packets from the seed */
                nv_2d_texels_t texels;
                nv_2d_cursor_t at = cursor_of((uint32_t) p[13], 0, (uint32_t) p[14]);
                unsigned       packets;

                surface_at(p, &texels.surface);
                texels.source_bytes = (unsigned) p[8];
                texels.clip         = rect_at(p + 9);
                packets             = ((at.in_size & 0xffff) * (at.in_size >> 16) * texels.source_bytes + 7) / 8;
                *result             = 0;
                for (unsigned i = 0; i < packets; i++)
                    *result += !nv_2d_texels(&nv, &texels, &at, next64(&state));
                *cursor = at.column | (at.row << 16);
                break;
            }
        case OP_COPY:
            {
                /* input 0, output 1, offsets 2-3, pitches 4-5, width 6, rows 7 */
                const nv_2d_copy_t copy = {
                    .input  = (uint16_t) p[0],
                    .output = (uint16_t) p[1],
                    .offset = { (uint32_t) p[2], (uint32_t) p[3] },
                    .pitch  = { (uint32_t) p[4], (uint32_t) p[5] },
                    .width  = (uint32_t) p[6],
                    .rows   = (uint32_t) p[7],
                };

                *result = nv_2d_copy(&nv, &copy);
                break;
            }
        default:
            break;
    }
}

static void
attach(void)
{
    nv.svga.vram        = vram;
    nv.svga.vram_mask   = VRAM_SIZE - 1;
    nv.svga.changedvram = changed;
    nv.svga.monitor     = &monitor;
    nv.graph_map.blocks = blocks;
}

int
main(void)
{
    const unsigned count         = sizeof(nv_2d_vectors) / sizeof(nv_2d_vectors[0]);
    unsigned       cases[OPS]    = { 0 };
    unsigned       failures[OPS] = { 0 };
    unsigned       failed        = 0;

    attach();
    for (unsigned i = 0; i < count; i++) {
        const nv_2d_vector_t *v = &nv_2d_vectors[i];
        int32_t               result;
        uint32_t              cursor;
        uint64_t              before;
        uint64_t              after;

        seed_world(v->world);
        before = digest();
        run(v, &result, &cursor);
        after = digest();
        cases[v->op]++;
        if ((before != v->before) || (after != v->after) || (result != v->result) || (cursor != v->cursor)
            || (charges != v->charges)) {
            if (failures[v->op] < 5)
                fprintf(stderr,
                        "vector %u (%s): memory before %s, after %s, result %d (expected %d), cursor %08x (%08x), "
                        "charges %s\n",
                        i, op_names[v->op], (before == v->before) ? "same" : "differs",
                        (after == v->after) ? "same" : "differs", result, v->result, cursor, v->cursor,
                        (charges == v->charges) ? "same" : "differ");
            failures[v->op]++;
            failed++;
        }
    }
    for (unsigned op = 0; op < OPS; op++)
        printf("%-8s %4u vectors, %u failed\n", op_names[op], cases[op], failures[op]);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
