/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: chip time, the schedule of what the
 *          FIFO thread decodes on the chip's own clock. The FIFO's side
 *          builds units and publishes them to a queue of blocks; the
 *          CPU thread schedules them in order and keeps three cursors
 *          over them: the next to schedule, the next whose words are
 *          still in the FIFO, and the next not done. What the guest
 *          reads (busy, FIFO space, read pointers, swaps) follows from
 *          the cursors at the guest's time, so it depends only on what
 *          the guest wrote and when, never on how far the host's
 *          threads have got.
 *
 *          Sources: SST-1 spec r1.61 chapters 2 and 5.1, Voodoo2 spec
 *          r1.16 chapter 2, Banshee spec r1.1 status register.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <86box/vid_voodoo_timing.h>

struct voodoo_timing_block_t {
    voodoo_timing_unit_t           unit[VOODOO_TIMING_BLOCK];
    voodoo_timing_block_t *_Atomic next;
};

static voodoo_timing_block_t *
block_new(void)
{
    voodoo_timing_block_t *block = calloc(1, sizeof(voodoo_timing_block_t));

    if (!block)
        abort();
    atomic_init(&block->next, NULL);
    return block;
}

static uint64_t
max64(uint64_t a, uint64_t b)
{
    return (a > b) ? a : b;
}

void
voodoo_timing_init(voodoo_timing_t *timing)
{
    memset(timing, 0, sizeof(voodoo_timing_t));
    timing->tail           = block_new();
    timing->schedule.block = timing->tail;
    timing->take.block     = timing->tail;
    timing->end.block      = timing->tail;
    atomic_init(&timing->produced, 0);
}

void
voodoo_timing_close(voodoo_timing_t *timing)
{
    voodoo_timing_block_t *block = timing->end.block;

    while (block) {
        voodoo_timing_block_t *next = atomic_load_explicit(&block->next, memory_order_acquire);

        free(block);
        block = next;
    }
    for (int source = 0; source < VOODOO_TIMING_SOURCES; source++)
        free(timing->arrivals[source].entry);
    memset(timing, 0, sizeof(voodoo_timing_t));
}

/* The FIFO's side. Whichever thread runs the FIFO calls these, under its lock, so they run one at a time. */

/* Words of a source enter the chip: seq is the source's sequence number after the last of them, rdptr a command FIFO's
   read pointer after it. A unit holds the words of one source; they may be told one at a time or many at once. */
void
voodoo_timing_take(voodoo_timing_t *timing, int source, uint32_t seq, uint32_t rdptr, uint32_t words)
{
    if (timing->building && timing->unit.words && timing->unit.source != source)
        voodoo_timing_publish(timing);
    timing->unit.source = (uint8_t) source;
    timing->unit.seq    = seq;
    timing->unit.rdptr  = rdptr;
    timing->unit.words += words;
    timing->last_seq[source] = seq;
    timing->building         = 1;
}

/* The unit's command runs for clocks more on the engine; 0 still makes it wait for the engine's earlier commands. */
void
voodoo_timing_charge(voodoo_timing_t *timing, uint32_t clocks)
{
    timing->unit.engine = 1;
    timing->unit.clocks += clocks;
    timing->building = 1;
}

/* The unit swaps buffers. It is published now, as the thread may then wait for the swap. */
void
voodoo_timing_swap(voodoo_timing_t *timing, int flags, int interval)
{
    timing->unit.engine   = 1;
    timing->unit.swap     = (uint8_t) (flags | VOODOO_TIMING_SWAP);
    timing->unit.interval = (uint8_t) interval;
    timing->building      = 1;
    voodoo_timing_publish(timing);
}

void
voodoo_timing_publish(voodoo_timing_t *timing)
{
    voodoo_timing_unit_t *unit;

    if (!timing->building)
        return;
    if (!timing->unit.words) /* work with no word of its own arrived with the last word */
        timing->unit.seq = timing->last_seq[timing->unit.source];
    if (timing->tail_index == VOODOO_TIMING_BLOCK) {
        voodoo_timing_block_t *block = block_new();

        atomic_store_explicit(&timing->tail->next, block, memory_order_release);
        timing->tail       = block;
        timing->tail_index = 0;
    }
    unit  = &timing->tail->unit[timing->tail_index++];
    *unit = timing->unit;
    memset(&timing->unit, 0, sizeof(voodoo_timing_unit_t));
    timing->unit.source = unit->source;
    timing->building    = 0;
    atomic_store_explicit(&timing->produced, ++timing->published, memory_order_release);
}

/* The CPU thread's. */

void
voodoo_timing_rates(voodoo_timing_t *timing, uint64_t period, uint64_t window)
{
    timing->period = period;
    timing->window = window;
}

static voodoo_timing_arrival_t *
last_arrival(voodoo_timing_log_t *log)
{
    return &log->entry[(log->head + log->count - 1) & (log->size - 1)];
}

/* The words of a source up to seq were written at tsc. Writes within the window of a burst's first share its time,
   so a busy stream of writes costs a log entry a window, and a word's time is fixed once written. A seq at or before
   the last one restarts the source past words the guest dropped, which go with their entries. */
void
voodoo_timing_arrive(voodoo_timing_t *timing, int source, uint32_t seq, uint64_t tsc)
{
    voodoo_timing_log_t *log = &timing->arrivals[source];

    while (log->count && (int32_t) (last_arrival(log)->seq - seq) > 0)
        log->count--;
    if (log->count) {
        voodoo_timing_arrival_t *last = last_arrival(log);

        if (last->seq == seq)
            return;
        if ((tsc - last->first) < timing->window) {
            last->seq = seq;
            return;
        }
    }
    if (log->count == log->size) {
        uint32_t                 size  = log->size ? (log->size * 2) : 64;
        voodoo_timing_arrival_t *entry = malloc(size * sizeof(voodoo_timing_arrival_t));

        if (!entry)
            abort();
        for (uint32_t i = 0; i < log->count; i++)
            entry[i] = log->entry[(log->head + i) & (log->size - 1)];
        free(log->entry);
        log->entry = entry;
        log->size  = size;
        log->head  = 0;
    }
    log->entry[(log->head + log->count) & (log->size - 1)] = (voodoo_timing_arrival_t) { seq, tsc };
    log->count++;
}

/* When the word before seq was written. Units come in order, so entries before it are done with. */
static uint64_t
arrival(voodoo_timing_t *timing, int source, uint32_t seq)
{
    voodoo_timing_log_t *log = &timing->arrivals[source];

    while (log->count > 1 && (int32_t) (log->entry[log->head].seq - seq) < 0) {
        log->head = (log->head + 1) & (log->size - 1);
        log->count--;
    }
    return log->count ? (log->entry[log->head].first << VOODOO_TIMING_SHIFT) : timing->now;
}

void
voodoo_timing_vsync(voodoo_timing_t *timing, uint64_t tsc)
{
    timing->vsync[timing->vsyncs % VOODOO_TIMING_VSYNCS] = tsc << VOODOO_TIMING_SHIFT;
    timing->vsyncs++;
}

/* The pending swap takes the first retrace at or after it is ready and more than its interval past the last swap's,
   as the display counts them; one not done without a retrace is done when ready. It stays pending until that retrace
   has been seen. */
static void
resolve_swap(voodoo_timing_t *timing)
{
    uint64_t done;

    if (!timing->swap_pending)
        return;
    if (timing->swap_flags & VOODOO_TIMING_SWAP_VSYNC) {
        uint32_t first = (timing->vsyncs > VOODOO_TIMING_VSYNCS) ? (timing->vsyncs - VOODOO_TIMING_VSYNCS) : 0;
        uint32_t i     = timing->last_swap_vsync ? (timing->last_swap_vsync + timing->swap_interval) : 0;

        if (i < first)
            i = first;
        while (i < timing->vsyncs && timing->vsync[i % VOODOO_TIMING_VSYNCS] < timing->swap_ready)
            i++;
        if (i >= timing->vsyncs)
            return;
        done                    = timing->vsync[i % VOODOO_TIMING_VSYNCS];
        timing->last_swap_vsync = i + 1;
    } else
        done = timing->swap_ready;

    if (timing->swap_count == VOODOO_TIMING_SWAPS) { /* the oldest is past already: count it */
        timing->swap_head = (timing->swap_head + 1) % VOODOO_TIMING_SWAPS;
        timing->swap_count--;
        timing->swaps++;
    }
    timing->swap_done[(timing->swap_head + timing->swap_count) % VOODOO_TIMING_SWAPS] = done;
    timing->swap_count++;
    if (timing->swap_unit) {
        timing->swap_unit->end = done;
        timing->engine         = max64(timing->engine, done);
        timing->front          = max64(timing->front, done);
        timing->swap_unit      = NULL;
    }
    timing->swap_pending = 0;
}

/* Words leave the FIFO a clock each from their arrival, after the words before them. A command's word waits until
   the engine has finished the commands before it, then runs. A swap holds the FIFO until its retrace unless the chip
   is triple buffered, and a second swap waits for the first. Returns 0 for a unit that cannot be scheduled until a
   retrace. */
static int
schedule_unit(voodoo_timing_t *timing, voodoo_timing_unit_t *unit)
{
    uint64_t start;

    if (timing->swap_pending && (unit->swap || !(timing->swap_flags & VOODOO_TIMING_SWAP_TRIPLE)))
        return 0;

    start = max64(arrival(timing, unit->source, unit->seq), timing->front) + (uint64_t) unit->words * timing->period;
    if (!unit->engine) {
        unit->take    = start;
        unit->end     = start;
        timing->front = start;
        return 1;
    }

    unit->take     = max64(start, timing->engine);
    unit->end      = unit->take + (uint64_t) unit->clocks * timing->period;
    timing->front  = unit->take;
    timing->engine = unit->end;
    if (unit->swap) {
        timing->swap_pending  = 1;
        timing->swap_flags    = unit->swap;
        timing->swap_interval = unit->interval;
        timing->swap_ready    = unit->end;
        if (!(unit->swap & VOODOO_TIMING_SWAP_TRIPLE)) { /* the FIFO and the unit wait for the retrace */
            timing->swap_unit = unit;
            unit->end         = UINT64_MAX;
        }
        resolve_swap(timing);
    }
    return 1;
}

/* The unit at a cursor. A cursor at a block's end moves to the next once a unit there is published. */
static voodoo_timing_unit_t *
unit_at(voodoo_timing_cursor_t *cursor)
{
    if (cursor->index == VOODOO_TIMING_BLOCK) {
        cursor->block = atomic_load_explicit(&cursor->block->next, memory_order_acquire);
        cursor->index = 0;
    }
    return &cursor->block->unit[cursor->index];
}

static void
step(voodoo_timing_cursor_t *cursor)
{
    cursor->index++;
    cursor->count++;
}

/* Brings the schedule up to the guest's time: schedules what has been published, then moves the cursors over what is
   done by tsc. The done cursor frees each block it leaves; the other cursors have left it already. */
void
voodoo_timing_advance(voodoo_timing_t *timing, uint64_t tsc)
{
    const uint32_t produced = atomic_load_explicit(&timing->produced, memory_order_acquire);

    timing->now  = tsc << VOODOO_TIMING_SHIFT;
    timing->seen = produced;
    resolve_swap(timing);
    while (timing->schedule.count != produced) {
        voodoo_timing_unit_t *unit = unit_at(&timing->schedule);

        if (!schedule_unit(timing, unit))
            break;
        timing->covered[unit->source] = unit->seq;
        step(&timing->schedule);
    }

    while (timing->take.count != timing->schedule.count) {
        voodoo_timing_unit_t *unit = unit_at(&timing->take);

        if (unit->take > timing->now)
            break;
        timing->taken[unit->source] = unit->seq;
        timing->rdptr[unit->source] = unit->rdptr;
        step(&timing->take);
    }

    while (timing->end.count != timing->take.count) {
        voodoo_timing_unit_t *unit;

        if (timing->end.index == VOODOO_TIMING_BLOCK) {
            voodoo_timing_block_t *block = timing->end.block;

            unit_at(&timing->end);
            free(block);
        }
        unit = &timing->end.block->unit[timing->end.index];
        if (unit->end > timing->now)
            break;
        step(&timing->end);
    }

    while (timing->swap_count && timing->swap_done[timing->swap_head] <= timing->now) {
        timing->swap_head = (timing->swap_head + 1) % VOODOO_TIMING_SWAPS;
        timing->swap_count--;
        timing->swaps++;
    }
}

/* Whether the chip is at work at the time of the last advance: a unit not done, published units it could not schedule
   yet, or a swap not done. */
int
voodoo_timing_busy(const voodoo_timing_t *timing)
{
    return (timing->end.count != timing->seen) || timing->swap_pending || timing->swap_count;
}

/* Whether words not published yet could not change what the guest reads at the time of the last advance: the chip is
   busy, and its FIFO cannot hand another word over by then, as the schedule waits on a retrace or the FIFO is still on
   earlier words. Otherwise the FIFO's side must publish what it has. */
int
voodoo_timing_settled(const voodoo_timing_t *timing)
{
    if (!voodoo_timing_busy(timing))
        return 0;
    return (timing->schedule.count != timing->seen) || (timing->front + timing->period > timing->now);
}

/* The polygon left of a triangle clipped to one side of a rectangle: keep the points where sign * (coordinate - bound)
   is not negative. */
static int
clip_side(double *x, double *y, int n, int axis, double bound, double sign)
{
    double ox[8];
    double oy[8];
    int    out = 0;

    for (int i = 0; i < n; i++) {
        const int    j  = (i + 1) % n;
        const double di = sign * (((axis == 0) ? x[i] : y[i]) - bound);
        const double dj = sign * (((axis == 0) ? x[j] : y[j]) - bound);

        if (di >= 0) {
            ox[out] = x[i];
            oy[out] = y[i];
            out++;
        }
        if ((di >= 0) != (dj >= 0)) {
            const double t = di / (di - dj);

            ox[out] = x[i] + t * (x[j] - x[i]);
            oy[out] = y[i] + t * (y[j] - y[i]);
            out++;
        }
    }
    memcpy(x, ox, sizeof(double) * out);
    memcpy(y, oy, sizeof(double) * out);
    return out;
}

/* The least and greatest of three coordinates. */
static int32_t
min3(const int32_t v[3])
{
    const int32_t m = (v[0] < v[1]) ? v[0] : v[1];

    return (m < v[2]) ? m : v[2];
}

static int32_t
max3(const int32_t v[3])
{
    const int32_t m = (v[0] > v[1]) ? v[0] : v[1];

    return (m > v[2]) ? m : v[2];
}

/* Where a triangle lies against a clip rectangle's sides: -1 wholly outside one of them, 1 wholly inside all of
   them, 0 across one. Vertices are in 12.4 fixed point, the sides in pixels. */
static int
clip_side_of(const int32_t x[3], const int32_t y[3], const int32_t *clip)
{
    const int32_t lo_x   = min3(x);
    const int32_t hi_x   = max3(x);
    const int32_t lo_y   = min3(y);
    const int32_t hi_y   = max3(y);
    const int64_t left   = (int64_t) clip[0] * 16;
    const int64_t right  = (int64_t) clip[1] * 16;
    const int64_t top    = (int64_t) clip[2] * 16;
    const int64_t bottom = (int64_t) clip[3] * 16;

    if (hi_x < left || lo_x > right || hi_y < top || lo_y > bottom)
        return -1;
    return (lo_x >= left && hi_x <= right && lo_y >= top && hi_y <= bottom) ? 1 : 0;
}

/* A triangle's pixels as its area: what the engine draws a pixel a clock. clip holds left, right, top and bottom.
   Most triangles lie wholly inside the clip rectangle or wholly outside it, and take their area straight from the
   vertices: twice the area in 1/256 pixels is an integer, rounded as the clipped polygon's is. */
uint32_t
voodoo_timing_triangle_pixels(const int32_t x[3], const int32_t y[3], const int32_t *clip)
{
    const int side = clip ? clip_side_of(x, y, clip) : 1;
    double    px[8];
    double    py[8];
    double    area = 0.0;
    int       n    = 3;

    if (side < 0)
        return 0;
    if (side > 0) {
        int64_t twice = (int64_t) (x[1] - x[0]) * (y[2] - y[0]) - (int64_t) (x[2] - x[0]) * (y[1] - y[0]);

        if (twice < 0)
            twice = -twice;
        return (uint32_t) ((twice + 256) / 512);
    }
    for (int i = 0; i < 3; i++) {
        px[i] = x[i] / 16.0;
        py[i] = y[i] / 16.0;
    }
    n = clip_side(px, py, n, 0, clip[0], 1.0);
    n = clip_side(px, py, n, 0, clip[1], -1.0);
    n = clip_side(px, py, n, 1, clip[2], 1.0);
    n = clip_side(px, py, n, 1, clip[3], -1.0);
    for (int i = 0; i < n; i++) {
        const int j = (i + 1) % n;

        area += px[i] * py[j] - px[j] * py[i];
    }
    if (area < 0)
        area = -area;
    return (uint32_t) (area / 2.0 + 0.5);
}
