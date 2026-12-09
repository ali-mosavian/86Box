/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: a display's overlay and cursor lines
 *          composed on worker threads.
 *
 *          A chip describes an overlay or cursor line as its display
 *          scans it and hands it here; a worker composes it from its own
 *          copy of the description, the palette and kernels it points at
 *          and the memory, so the emulation thread only describes. A
 *          line goes to the worker of its row, so lines over one row
 *          compose in order, a cursor over the overlay under it. Deferred, there is no worker: the lines wait for
 *          the finish, which composes them, so a finish missing shows
 *          on every run rather than on a slow one. Its pixels are the
 *          chip's again once
 *          gfx3d_scanout_finish returns: the chip finishes before
 *          anything else draws over them, before the frame is shown and
 *          before memory other than the one composed from that a
 *          description points at changes. A queued line reads memory as
 *          it holds when a worker reaches it, as a display reads the
 *          stores landing while it scans: within about a line of its
 *          scan, and never past the frame's end.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/thread.h>
#include "gfx3d_internal.h"

#define SCANOUT_WORKERS 8
#define SCANOUT_LINES   512 /* a worker's queue */
#define SCANOUT_DEFAULT 2

/* A queued line, with the description's tables and memory its own. */
typedef struct scanout_line_t {
    gfx3d_memory_t          mem;
    int                     is_cursor; /* the cursor's, else the overlay's */
    gfx3d_cursor_t          cursor;
    gfx3d_overlay_t         overlay;
    gfx3d_overlay_kernels_t kernels;
    uint32_t                palette[256];
    uint32_t               *line;
    int                     y;
    int                     left;
    int                     right;
} scanout_line_t;

/* A worker and its queue: line n at n mod SCANOUT_LINES, those from done to queued waiting. Without a thread the
   finish composes them. */
typedef struct scanout_worker_t {
    thread_t       *thread;
    event_t        *wake;    /* a line queued, or closing */
    event_t        *drained; /* the lines queued composed */
    scanout_line_t *lines;
    atomic_uint     queued;
    atomic_uint     done;
    atomic_int      sleeping;
    atomic_int      closing;
} scanout_worker_t;

struct gfx3d_scanout_t {
    unsigned int     workers; /* 0: each line at once */
    int              deferred;
    scanout_worker_t worker[SCANOUT_WORKERS];
};

/* Composes a worker's next line. */
static void
compose_next(scanout_worker_t *w, unsigned int done)
{
    const scanout_line_t *l = &w->lines[done % SCANOUT_LINES];

    if (l->is_cursor)
        gfx3d_compose_cursor(&l->mem, &l->cursor, l->y, l->line, l->left, l->right);
    else
        gfx3d_compose_overlay(&l->mem, &l->overlay, l->y, l->line, l->left, l->right);
    atomic_store(&w->done, done + 1);
}

static void
scanout_thread(void *param)
{
    scanout_worker_t *w = (scanout_worker_t *) param;

    for (;;) {
        const unsigned int done = atomic_load(&w->done);

        if (done != atomic_load(&w->queued)) {
            compose_next(w, done);
            if ((done + 1) == atomic_load(&w->queued))
                thread_set_event(w->drained);
            continue;
        }
        if (atomic_load(&w->closing))
            return;
        /* asleep before looking again, so a line queued after the look wakes it */
        atomic_store(&w->sleeping, 1);
        thread_reset_event(w->wake);
        if ((atomic_load(&w->done) == atomic_load(&w->queued)) && !atomic_load(&w->closing))
            thread_wait_event(w->wake, -1);
        atomic_store(&w->sleeping, 0);
    }
}

/* Waits for the lines queued on a worker, or composes them when it has no thread. */
static void
worker_finish(scanout_worker_t *w)
{
    const unsigned int queued = atomic_load(&w->queued);

    if (!w->thread) {
        for (unsigned int done = atomic_load(&w->done); done != queued; done++)
            compose_next(w, done);
        return;
    }
    while (atomic_load(&w->done) != queued) {
        thread_reset_event(w->drained);
        if (atomic_load(&w->done) == queued)
            break;
        thread_wait_event(w->drained, -1);
    }
}

static void
worker_close(scanout_worker_t *w)
{
    if (w->thread) {
        atomic_store(&w->closing, 1);
        thread_set_event(w->wake);
        thread_wait(w->thread);
    }
    if (w->wake)
        thread_destroy_event(w->wake);
    if (w->drained)
        thread_destroy_event(w->drained);
    free(w->lines);
}

static int
worker_open(scanout_worker_t *w, int threaded)
{
    w->lines = (scanout_line_t *) calloc(SCANOUT_LINES, sizeof(scanout_line_t));
    if (!threaded)
        return w->lines != NULL;
    w->wake    = thread_create_event();
    w->drained = thread_create_event();
    if (!w->lines || !w->wake || !w->drained)
        return 0;
    w->thread = thread_create_named(scanout_thread, w, "gfx3d_scanout");
    return w->thread != NULL;
}

/* What GFX3D_SCANOUT asks for: a count of workers, 0 composing each line at once, or "defer". */
static int
scanout_setting(void)
{
    const char *env = getenv("GFX3D_SCANOUT");

    if (env && !strcmp(env, "defer"))
        return GFX3D_SCANOUT_DEFERRED;
    return (env && (*env >= '0') && (*env <= '9')) ? atoi(env) : SCANOUT_DEFAULT;
}

gfx3d_scanout_t *
gfx3d_scanout_create(int threads)
{
    gfx3d_scanout_t *s = (gfx3d_scanout_t *) calloc(1, sizeof(gfx3d_scanout_t));

    if (!s)
        return NULL;
    if (threads == GFX3D_SCANOUT_SETTING)
        threads = scanout_setting();
    if (threads == GFX3D_SCANOUT_DEFERRED) {
        s->deferred = 1;
        threads     = 1;
    }
    threads = (threads < 0) ? 0 : (threads > SCANOUT_WORKERS) ? SCANOUT_WORKERS : threads;
    for (int i = 0; i < threads; i++) {
        if (!worker_open(&s->worker[i], !s->deferred)) {
            worker_close(&s->worker[i]);
            memset(&s->worker[i], 0, sizeof(s->worker[i]));
            break;
        }
        s->workers++;
    }
    return s;
}

void
gfx3d_scanout_close(gfx3d_scanout_t *s)
{
    if (!s)
        return;
    for (unsigned int i = 0; i < s->workers; i++)
        worker_close(&s->worker[i]);
    free(s);
}

/* A buffer of the description in the caller's memory, in the line's copy of it. */
static void
own_memory(const gfx3d_buffer_t *b, gfx3d_buffer_t *own, const gfx3d_memory_t *mem, const gfx3d_memory_t *copy)
{
    if (b->memory == mem)
        own->memory = copy;
}

/* The worker of row y, and its next line, for the caller to fill: its memory, row and span set. */
static scanout_line_t *
queue_line(gfx3d_scanout_t *s, scanout_worker_t **worker, const gfx3d_memory_t *mem, int y, uint32_t *line, int left,
           int right)
{
    scanout_worker_t  *w      = &s->worker[((uint32_t) y >> 1) % s->workers];
    const unsigned int queued = atomic_load(&w->queued);
    scanout_line_t    *l;

    if ((queued - atomic_load(&w->done)) >= SCANOUT_LINES)
        worker_finish(w);
    l        = &w->lines[queued % SCANOUT_LINES];
    l->mem   = *mem;
    l->line  = line;
    l->y     = y;
    l->left  = left;
    l->right = right;
    *worker  = w;
    return l;
}

/* The worker's next line queued, the worker woken where it sleeps. */
static void
queued_line(scanout_worker_t *w)
{
    atomic_store(&w->queued, atomic_load(&w->queued) + 1);
    if (atomic_load(&w->sleeping))
        thread_set_event(w->wake);
}

void
gfx3d_scanout_overlay(gfx3d_scanout_t *s, const gfx3d_memory_t *mem, const gfx3d_overlay_t *overlay, int y,
                      uint32_t *line, int left, int right)
{
    const gfx3d_overlay_t *o = overlay;
    scanout_worker_t      *w;
    scanout_line_t        *l;

    if (!s || !s->workers) {
        gfx3d_compose_overlay(mem, overlay, y, line, left, right);
        return;
    }
    l            = queue_line(s, &w, mem, y, line, left, right);
    l->is_cursor = 0;
    l->overlay   = *o;
    if (o->palette) {
        memcpy(l->palette, o->palette, sizeof(l->palette));
        l->overlay.palette = l->palette;
    }
    if (o->kernels) {
        l->kernels         = *o->kernels;
        l->overlay.kernels = &l->kernels;
    }
    own_memory(&o->source.buffer, &l->overlay.source.buffer, mem, &l->mem);
    own_memory(&o->chroma[0], &l->overlay.chroma[0], mem, &l->mem);
    own_memory(&o->chroma[1], &l->overlay.chroma[1], mem, &l->mem);
    own_memory(&o->keys.frame.buffer, &l->overlay.keys.frame.buffer, mem, &l->mem);
    own_memory(&o->subpicture.pixels, &l->overlay.subpicture.pixels, mem, &l->mem);
    queued_line(w);
}

void
gfx3d_scanout_cursor(gfx3d_scanout_t *s, const gfx3d_memory_t *mem, const gfx3d_cursor_t *cursor, int y, uint32_t *line,
                     int left, int right)
{
    scanout_worker_t *w;
    scanout_line_t   *l;

    if (!s || !s->workers) {
        gfx3d_compose_cursor(mem, cursor, y, line, left, right);
        return;
    }
    l            = queue_line(s, &w, mem, y, line, left, right);
    l->is_cursor = 1;
    l->cursor    = *cursor;
    own_memory(&cursor->buffer, &l->cursor.buffer, mem, &l->mem);
    queued_line(w);
}

void
gfx3d_scanout_finish(gfx3d_scanout_t *s)
{
    if (!s)
        return;
    for (unsigned int i = 0; i < s->workers; i++)
        worker_finish(&s->worker[i]);
}
