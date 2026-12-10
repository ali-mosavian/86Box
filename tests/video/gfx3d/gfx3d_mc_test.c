/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a host GPU backend, named on the command line, on
 *          MPEG motion-compensation blits: seeded random frames of
 *          intra, one-reference and two-reference macroblocks over Y8
 *          planes, frame and field, their references drawn by the
 *          blits before them, built as a decoder's chip builds them.
 *          Video memory must end byte for byte as the software
 *          pipeline leaves it, the device must take the blits, and it
 *          must draw them in batches. Skipped on hosts that cannot run
 *          the backend.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/gfx3d.h>

#define SKIPPED 77 /* the exit code ctest counts as skipped */
#define VRAM    (1 << 22)
#define MBS_X   6 /* macroblocks a row */
#define MBS_Y   4
#define FRAMES  4 /* frame buffers */

static int failures;

void
pclog(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static uint8_t        gpu_vram[VRAM];
static uint8_t        cpu_vram[VRAM];
static gfx3d_memory_t gpu_mem = { gpu_vram, VRAM };
static gfx3d_memory_t cpu_mem = { cpu_vram, VRAM };
static uint32_t       rng;

static uint32_t
next(void)
{
    rng = rng * 1103515245 + 12345;
    return rng >> 8;
}

static int
chance(int percent)
{
    return (int) (next() % 100) < percent;
}

/* A plane of a frame: a byte a pixel, pitch bytes a row. */
typedef struct plane_t {
    uint32_t offset;
    uint32_t pitch;
    int      width, height;
} plane_t;

typedef struct frame_t {
    plane_t plane[3]; /* Y, U, V */
} frame_t;

/* How a sequence goes. */
typedef struct sequence_t {
    const char *name;
    uint32_t    seed;
    int         field_blocks;   /* percent of macroblocks predicted by field */
    int         field_pictures; /* each frame two fields, the second reading the first */
    int         shuffled;       /* the first frame's macroblocks in no order, its references never decoded */
    int         display;        /* each frame read back once decoded, as a display reads it */
    int         cpu_writes;     /* the CPU writes a frame before it is decoded into */
    int         adjacent;       /* U and V of a frame back to back at one pitch */
    int         all_held;       /* every blit must be held */
} sequence_t;

typedef struct stats_t {
    int blits;
    int held;
} stats_t;

/* A launch: a block of the destination, its rows rows apart, from up to two references at half-pel positions, and its
   residual, h rows of 16. */
typedef struct launch_t {
    const plane_t *dst;
    int            dx, dy, w, h; /* in the frame's or the field's pixels */
    int            dst_field;    /* -1 the frame; else the field's parity */
    int            refs;         /* 0: intra */
    const plane_t *ref[2];
    int            x[2], y[2]; /* half pels */
    int            ref_field[2];
    uint8_t        still; /* an intra block's prediction */
    int            residual;
    int16_t        resid[16][16];
} launch_t;

/* A plane's surface at offset, pitch bytes a row, wrapping at the end of memory. */
static gfx3d_surface_t
plane_surface(uint32_t offset, uint32_t pitch)
{
    gfx3d_surface_t s;

    memset(&s, 0, sizeof(s));
    s.buffer.offset = offset;
    s.buffer.pitch  = pitch;
    s.format        = GFX3D_FMT_Y8;
    s.wrap          = 1;
    return s;
}

/* The address of row y and column x of a plane, or of its field. */
static uint32_t
place(const plane_t *p, int field, int x, int y)
{
    return (field < 0) ? (p->offset + (uint32_t) y * p->pitch + (uint32_t) x)
                       : (p->offset + (uint32_t) (2 * y + field) * p->pitch + (uint32_t) x);
}

/* A reference at half pels (x, y): the texel at half of each, and the next weighed in by half where it is odd,
   rounded once. */
static void
reference(gfx3d_blit_source_t *src, const plane_t *p, int field, int x, int y)
{
    src->kind       = GFX3D_BLIT_SRC_SURFACE;
    src->surface    = plane_surface(place(p, field, x >> 1, y >> 1), (field < 0) ? p->pitch : 2 * p->pitch);
    src->convert    = GFX3D_CONVERT_CHANNELS;
    src->filter     = GFX3D_FILTER_LINEAR;
    src->round      = 1;
    src->round_once = 1;
    src->x          = (gfx3d_step_t) { (x & 1) ? 0x8000u : 0, 0x10000, 0x10000, INT32_MAX, 0 };
    src->y          = (gfx3d_step_t) { (y & 1) ? 0x8000u : 0, 0x10000, 0x10000, INT32_MAX, 0 };
}

/* A blit into both memories. */
static void
both(gfx3d_renderer_t *gpu, const gfx3d_blit_t *op, stats_t *stats)
{
    gfx3d_blit_memory(&cpu_mem, op);
    if (gfx3d_blit(gpu, op) == GFX3D_BLIT_HELD)
        stats->held++;
    stats->blits++;
}

/* A launch as blits: the prediction, with a second reference averaged in and the residual added in place after, or
   with one or none the residual added to it. */
static void
run(gfx3d_renderer_t *gpu, const launch_t *l, stats_t *stats)
{
    static const gfx3d_step_t copy = { 0, 1, 1, INT32_MAX, 0 };
    static const gfx3d_step_t held = { 0, 0, 1, 0, 0 };
    const gfx3d_memory_t      res  = { (uint8_t *) l->resid, (uint32_t) (l->h * 16 * sizeof(int16_t)) };
    const gfx3d_memory_t      one  = { (uint8_t *) &l->still, 1 };
    gfx3d_blit_rect_t         rect = { 0, 0, l->w, l->h, 0, 0, 0, 0 };
    gfx3d_blit_t              op;

    gfx3d_blit_reset(&op);
    op.dst            = plane_surface(place(l->dst, l->dst_field, l->dx, l->dy), (l->dst_field < 0) ? l->dst->pitch : 2 * l->dst->pitch);
    op.outcome[0].rop = 0xcc;
    op.rects          = &rect;
    op.rect_count     = 1;
    if (!l->refs) {
        op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface               = plane_surface(0, 0);
        op.source.surface.buffer.memory = &one;
        op.source.convert               = GFX3D_CONVERT_CHANNELS;
        op.source.x                     = held;
        op.source.y                     = held;
    } else {
        reference(&op.source, l->ref[0], l->ref_field[0], l->x[0], l->y[0]);
        if (l->refs == 2) {
            both(gpu, &op, stats);
            reference(&op.source, l->ref[1], l->ref_field[1], l->x[1], l->y[1]);
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
            op.average_round     = 1;
            both(gpu, &op, stats);
            memset(&op.source, 0, sizeof(op.source));
            op.source.kind       = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface    = op.dst;
            op.source.convert    = GFX3D_CONVERT_CHANNELS;
            op.source.x          = copy;
            op.source.y          = copy;
            op.outcome[0].action = GFX3D_BLIT_STORE_ROP;
            if (!l->residual)
                return;
        }
    }
    op.source.residual.enable                = l->residual;
    op.source.residual.surface.buffer.memory = &res;
    op.source.residual.surface.buffer.pitch  = 16 * sizeof(int16_t);
    op.source.residual.x                     = copy;
    op.source.residual.y                     = copy;
    both(gpu, &op, stats);
}

/* A half-pel position of a block w by h at random in a plane of width by height. */
static void
motion(int width, int height, int w, int h, int *x, int *y)
{
    *x = (int) (next() % (uint32_t) (2 * (width - w) + 1));
    *y = (int) (next() % (uint32_t) (2 * (height - h) + 1));
    if ((*x >> 1) + w + (*x & 1) > width)
        *x &= ~1;
    if ((*y >> 1) + h + (*y & 1) > height)
        *y &= ~1;
}

/* Fills a launch's prediction from refs references of the frames given, of fields when fields says, the field of
   parity parity or either, and its residual. */
static void
predict(launch_t *l, int plane, int refs, const frame_t *const *from, int fields, int parity)
{
    l->refs = refs;
    for (int r = 0; r < refs; r++) {
        const plane_t *p = &from[r]->plane[plane];

        l->ref[r]       = p;
        l->ref_field[r] = !fields ? -1 : ((parity >= 0) ? parity : (int) (next() & 1));
        motion(p->width, fields ? (p->height / 2) : p->height, l->w, l->h, &l->x[r], &l->y[r]);
    }
    l->still    = (uint8_t) (chance(50) ? 0 : (next() & 0xff));
    l->residual = !refs || !chance(10); /* an intra block always adds its residual */
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++)
            l->resid[j][i] = (int16_t) ((int) (next() % 601) - 300);
}

/* The macroblock at (mx, my) of each plane of a frame: frame or field blocks, of refs references, from the frames in
   from, their fields of parity parity or either. Field pictures decode the field of parity field alone. */
static void
macroblock(gfx3d_renderer_t *gpu, const sequence_t *seq, const frame_t *dst, int mx, int my, int refs,
           const frame_t *const *from, int field, int parity, stats_t *stats)
{
    const int by_field = (field >= 0) || (refs && chance(seq->field_blocks));
    launch_t  l;

    for (int plane = 0; plane < 3; plane++) {
        const int size = plane ? 8 : 16;

        memset(&l, 0, sizeof(l));
        l.dst = &dst->plane[plane];
        l.w   = size;
        if (field >= 0) {
            /* a field picture's block: its rows in the field */
            l.dx        = mx * size;
            l.dy        = my * size;
            l.h         = size;
            l.dst_field = field;
            predict(&l, plane, refs, from, 1, parity);
            run(gpu, &l, stats);
            continue;
        }
        if (!by_field) {
            l.dx        = mx * size;
            l.dy        = my * size;
            l.h         = size;
            l.dst_field = -1;
            predict(&l, plane, refs, from, 0, -1);
            run(gpu, &l, stats);
            continue;
        }
        /* a frame picture's field block: each field's rows of the macroblock apart */
        for (int f = 0; f < 2; f++) {
            l.dx        = mx * size;
            l.dy        = my * size / 2;
            l.h         = size / 2;
            l.dst_field = f;
            predict(&l, plane, refs, from, 1, -1);
            run(gpu, &l, stats);
        }
    }
}

/* The references a macroblock of a picture of type ('I', 'P', 'B') reads: none, the last anchor, or either anchor or
   both. */
static int
references(char type, const frame_t *past, const frame_t *future, const frame_t **from)
{
    if ((type == 'I') || chance(15))
        return 0;
    if (type == 'P') {
        from[0] = past;
        return 1;
    }
    switch (next() % 3) {
        case 0:
            from[0] = past;
            return 1;
        case 1:
            from[0] = future;
            return 1;
        default:
            from[0] = past;
            from[1] = future;
            return 2;
    }
}

/* The bytes a frame's planes span. */
static void
frame_span(const frame_t *f, uint32_t *offset, uint32_t *size)
{
    uint32_t end = 0;

    *offset = UINT32_MAX;
    for (int p = 0; p < 3; p++) {
        const plane_t *pl = &f->plane[p];

        if (pl->offset < *offset)
            *offset = pl->offset;
        if ((pl->offset + pl->pitch * (uint32_t) pl->height) > end)
            end = pl->offset + pl->pitch * (uint32_t) pl->height;
    }
    *size = end - *offset;
}

/* Decodes a picture of a type into a frame, from the anchors before and after it. */
static void
picture(gfx3d_renderer_t *gpu, const sequence_t *seq, const frame_t *dst, char type, const frame_t *past,
        const frame_t *future, int shuffled, stats_t *stats)
{
    int order[MBS_X * MBS_Y];

    for (int i = 0; i < (MBS_X * MBS_Y); i++)
        order[i] = i;
    for (int i = (MBS_X * MBS_Y) - 1; shuffled && (i > 0); i--) {
        const int k = (int) (next() % (uint32_t) (i + 1));
        const int t = order[i];

        order[i] = order[k];
        order[k] = t;
    }
    if (seq->cpu_writes) {
        /* as the CPU stores: after what is drawn over the bytes, which the renderer is told of after */
        const plane_t *p  = &dst->plane[next() % 3];
        const uint32_t at = p->offset + (next() % (uint32_t) p->height) * p->pitch;

        gfx3d_synchronize_range(gpu, at, p->pitch);
        for (uint32_t i = 0; i < p->pitch; i++)
            gpu_vram[at + i] = cpu_vram[at + i] = (uint8_t) next();
        gfx3d_cpu_written(gpu, at, p->pitch);
    }
    for (int field = seq->field_pictures ? 0 : -1; field < (seq->field_pictures ? 2 : 0); field++)
        for (int i = 0; i < (MBS_X * MBS_Y); i++) {
            const frame_t *from[2] = { past, future };
            const frame_t *self[1] = { dst };
            int            refs    = references(type, past, future, from);

            /* the second field of an anchor reads the first */
            if ((field == 1) && (type != 'B') && refs && chance(50)) {
                macroblock(gpu, seq, dst, order[i] % MBS_X, order[i] / MBS_X, 1, self, field, 0, stats);
                continue;
            }
            macroblock(gpu, seq, dst, order[i] % MBS_X, order[i] / MBS_X, refs, from, field, -1, stats);
        }
    if (seq->display) {
        uint32_t offset;
        uint32_t size;

        frame_span(dst, &offset, &size);
        gfx3d_synchronize_range(gpu, offset, size);
    }
}

/* Lays out the frames: planes at odd offsets, their pitches wider than their rows. */
static void
layout(const sequence_t *seq, frame_t *frames)
{
    for (int f = 0; f < FRAMES; f++) {
        plane_t *y = &frames[f].plane[0];
        plane_t *u = &frames[f].plane[1];
        plane_t *v = &frames[f].plane[2];

        y->offset = 0x40000u * (uint32_t) (f + 1) + 37u * (uint32_t) f + 11u;
        y->pitch  = MBS_X * 16 + 24;
        y->width  = MBS_X * 16;
        y->height = MBS_Y * 16;
        u->offset = y->offset + y->pitch * (uint32_t) y->height + 5u;
        u->pitch  = y->pitch / 2;
        u->width  = y->width / 2;
        u->height = y->height / 2;
        *v        = *u;
        v->offset = u->offset + u->pitch * (uint32_t) u->height + (seq->adjacent ? 0u : 3u);
    }
}

static void
sequence(gfx3d_backend_t backend, const sequence_t *seq)
{
    static const char types[] = "IPBBPBBP";
    gfx3d_renderer_t *gpu     = gfx3d_renderer_create(&gpu_mem, backend);
    frame_t           frames[FRAMES];
    gfx3d_transfers_t before;
    stats_t           stats = { 0, 0 };
    int               past  = 0;
    int               diff  = 0;
    int               first = -1;

    if (!gpu)
        return;
    rng = seq->seed;
    for (size_t i = 0; i < VRAM; i++)
        gpu_vram[i] = cpu_vram[i] = (uint8_t) next();
    layout(seq, frames);
    before = gfx3d_transfers(gpu);
    /* anchors go to the frames in turn, each B frame to the frame no anchor holds */
    for (int n = 0, anchor = 0; types[n]; n++) {
        const char type = types[n];

        if (seq->shuffled && !n)
            picture(gpu, seq, &frames[0], 'P', &frames[FRAMES - 1], NULL, 1, &stats);
        else if (type == 'B')
            picture(gpu, seq, &frames[FRAMES - 1], 'B', &frames[past], &frames[anchor], 0, &stats);
        else {
            past   = anchor;
            anchor = n ? ((anchor + 1) % (FRAMES - 1)) : 0;
            picture(gpu, seq, &frames[anchor], type, &frames[past], &frames[past], 0, &stats);
        }
    }
    gfx3d_synchronize(gpu);
    for (size_t i = 0; i < VRAM; i++)
        if (gpu_vram[i] != cpu_vram[i]) {
            if (first < 0)
                first = (int) i;
            diff++;
        }
    if (diff) {
        fprintf(stderr, "%s: %d bytes differ, the first at %06x: %02x, software %02x\n", seq->name, diff, first,
                gpu_vram[first], cpu_vram[first]);
        failures++;
    }
    if ((seq->all_held && (stats.held != stats.blits)) || (stats.held < (stats.blits / 2))) {
        fprintf(stderr, "%s: %d of %d blits held by the device\n", seq->name, stats.held, stats.blits);
        failures++;
    } else if ((gfx3d_transfers(gpu).draws - before.draws) > (uint64_t) (stats.blits / 8)) {
        fprintf(stderr, "%s: %d blits in %d device draws\n", seq->name, stats.blits, (int) (gfx3d_transfers(gpu).draws - before.draws));
        failures++;
    }
    gfx3d_renderer_close(gpu);
}

int
main(int argc, char **argv)
{
    static const sequence_t sequences[] = {
        { "frame pictures",                  1, 0,  0, 0, 1, 0, 0, 1 },
        { "frame pictures, one synchronize", 2, 0,  0, 0, 0, 0, 0, 1 },
        { "field blocks",                    3, 40, 0, 0, 1, 0, 0, 1 },
        { "field pictures",                  4, 0,  1, 0, 1, 0, 0, 1 },
        { "U and V back to back",            5, 20, 0, 0, 0, 0, 1, 1 },
        { "CPU stores between pictures",     6, 20, 0, 0, 1, 1, 0, 1 },
        { "references never decoded",        7, 20, 0, 1, 1, 0, 0, 0 },
    };
    const gfx3d_backend_t backend = gfx3d_backend_named((argc > 1) ? argv[1] : NULL);
    gfx3d_renderer_t     *gpu     = gfx3d_renderer_create(&gpu_mem, backend);

    if (!gpu || (gfx3d_renderer_backend(gpu) != backend)) {
        printf("%s cannot run here: skipped\n", gfx3d_backend_name(backend));
        gfx3d_renderer_close(gpu);
        return SKIPPED;
    }
    gfx3d_renderer_close(gpu);
    for (size_t i = 0; i < (sizeof(sequences) / sizeof(sequences[0])); i++)
        sequence(backend, &sequences[i]);
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
