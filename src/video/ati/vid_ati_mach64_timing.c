/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 draw engine timing: the 3D Rage II+'s engine and memory in
 *          emulated time, which GUI_STAT and the FIFO report.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 */

#include "vid_ati_mach64.h"

/*
 * The 3D Rage II+'s draw engine in emulated time.
 *
 * The engine above draws an operation as soon as it is queued, in no
 * emulated time at all. Software that measures the engine, or keeps it
 * busy for a while, then sees an impossibly fast chip; 3D WinBench 98's
 * Z-buffer clear reported 7600 Mpixels/s and took six real minutes for nine
 * emulated seconds. On the 3D Rage II+ every register write is an entry of a
 * model of the chip's 48-entry command FIFO, which leaves the FIFO when the
 * modeled engine is free (The Rage Pro's is 64 to 192 entries,
 * mach64_fifo_depth). GUI_STAT and FIFO_STAT show its occupancy, and a
 * write to a full FIFO makes the CPU wait, as a PCI retry does on the card.
 * The pixels are still drawn at once; only time is modeled.
 *
 * Memory costs follow ATI's own method (RAGE PRO and Derivatives
 * Programmer's Guide 7.9.7 and table 7-1, the RAGE II+ column): 64-bit
 * memory, one cycle per access to an open page and seven for a page change,
 * pages of 512 qwords, one access per qword for a write-only operation and
 * two for a read-modify-write one, screen to screen blits changing page at
 * every load of the 32x32-bit source FIFO, and the display taking its share
 * of the bandwidth. ATI gives no figures for the 3D engine, which takes the
 * same memory rule and a pixel per engine clock.
 */
#define TIMING_RING       256 /* Room for the Rage Pro's 192 entries */
#define TIMING_RING_MASK  (TIMING_RING - 1)
#define TIMING_MAX_WAIT   50000000.0   /* ns charged to the CPU in one wait */
#define TIMING_LOST       1000000000.0 /* ns of backlog the card cannot have */
#define PLL_REF_HZ        14318180.0

#define PAGE_SHIFT        12  /* 512 qwords */
#define PAGE_MISS_EXTRA   6.0 /* 7 cycles less the access itself */
#define SRC_FIFO_QWORDS   16.0
#define OP_SETUP_CLOCKS   16.0 /* ATI calls the set-up costly but gives no figure */
#define ROW_CLOCKS_2D     2.0
#define SETUP_CLOCKS_3D   20.0
#define ROW_CLOCKS_3D     2.0

typedef struct mach64_timing_entry_t {
    uint64_t arrival; /* when the CPU wrote it */
    uint64_t start;   /* when the engine took it, once known */
    uint64_t cost;    /* engine time, known on arrival for a 3D register */
    int      fifo_idx;
    int      queued; /* a draw engine FIFO entry: the cost is known once it ran */
} mach64_timing_entry_t;

/* Work in engine clocks (XCLK) and memory cycles (MCLK). */
typedef struct mach64_timing_work_t {
    double engine_clocks;
    double memory_cycles;
} mach64_timing_work_t;

typedef struct mach64_timing_clocks_t {
    double mclk;
    double xclk;
    double crtc_fraction; /* of the memory bandwidth, taken by the display */
} mach64_timing_clocks_t;

typedef struct mach64_timing_rect_t {
    uint32_t width;
    uint32_t height;
    int32_t  x;
    uint32_t dst_offset; /* bytes */
    uint32_t dst_pitch;  /* bytes */
    uint32_t dst_bits;
    uint32_t src_bits; /* 0: no source in video memory */
    int      dst_read;
} mach64_timing_rect_t;

struct mach64_timing_t {
    mach64_timing_entry_t  ring[TIMING_RING];
    uint32_t               head; /* the oldest entry still in the FIFO */
    uint32_t               fold; /* the first whose start is not known */
    uint32_t               tail;
    uint64_t               free_at;              /* the engine is busy until then */
    double                 fifo_ns[TIMING_RING]; /* by draw engine FIFO index */
    uint64_t               floor;                /* time already charged */
    uint32_t               clock_key;
    mach64_timing_clocks_t clocks;
};

static double
mach64_timing_seconds(const mach64_timing_work_t *work, const mach64_timing_clocks_t *clocks)
{
    double fraction = clocks->crtc_fraction;
    double mclk;
    double engine = 0.0;
    double memory = 0.0;

    if (fraction < 0.0)
        fraction = 0.0;
    if (fraction > 0.6)
        fraction = 0.6;
    mclk = clocks->mclk * (1.0 - fraction);

    if (clocks->xclk > 0.0)
        engine = work->engine_clocks / clocks->xclk;
    if (mclk > 0.0)
        memory = work->memory_cycles / mclk;
    return (engine > memory) ? engine : memory;
}

/*
 * MCLK and XCLK from the PLL (VT/RAGE RRG B-2, B-3): PLLMCLK is the
 * reference times 2 or, with MFB_TIMES_4_2b, 4 times MCLK_FB_DIV over
 * PLL_REF_DIV; MCLK_SRC_SEL picks it, a division of it, the bus clock or
 * the reference, and XCLK_MCLK_RATIO divides that. Anything unprogrammed
 * or out of reach of the chip is taken as 60 MHz.
 */
static mach64_timing_clocks_t
mach64_timing_pll_clocks(const uint8_t *pll_regs, double cpu_bus_hz, double ref_hz)
{
    const mach64_timing_clocks_t fallback = { 60000000.0, 60000000.0, 0.0 };
    mach64_timing_clocks_t       c        = fallback;
    unsigned                     ref_div  = pll_regs[2];
    unsigned                     gen_cntl = pll_regs[3];
    unsigned                     fb_div   = pll_regs[4];
    unsigned                     xclk     = pll_regs[11];
    double                       pll_mclk;
    double                       src;

    if (!ref_div || !fb_div)
        return fallback;

    pll_mclk = ref_hz * ((xclk & 4) ? 4.0 : 2.0) * fb_div / ref_div;
    switch ((gen_cntl >> 4) & 7) {
        case 0:
            src = pll_mclk;
            break;
        case 1:
            src = pll_mclk / 2.0;
            break;
        case 2:
            src = pll_mclk / 4.0;
            break;
        case 3:
            src = pll_mclk / 8.0;
            break;
        case 4:
            src = cpu_bus_hz;
            break;
        case 6:
        case 7:
            src = ref_hz;
            break;
        default:
            return fallback;
    }

    switch (xclk & 3) {
        case 0:
            c.xclk = src;
            c.mclk = src;
            break;
        case 1:
            c.xclk = src / 2.0;
            c.mclk = src / 4.0;
            break;
        case 2:
            c.xclk = src / 2.0;
            c.mclk = src / 3.0;
            break;
        default:
            c.xclk = src / 3.0;
            c.mclk = src / 4.0;
            break;
    }

    if ((c.mclk < 20000000.0) || (c.mclk > 150000000.0) || (c.xclk < 20000000.0) || (c.xclk > 150000000.0))
        return fallback;
    return c;
}

static uint64_t
mach64_timing_div_up(uint64_t a, uint64_t b)
{
    return (a + b - 1) / b;
}

/*
 * A rectangle: a fill or a blit. An unaligned edge qword is read and written
 * even by a fill. A blit's source and destination take turns at each source
 * FIFO load, each turn opening a page; any other walks its rows across the
 * pages.
 */
static mach64_timing_work_t
mach64_timing_rect_work(const mach64_timing_rect_t *r)
{
    mach64_timing_work_t work   = { OP_SETUP_CLOCKS, 0.0 };
    int32_t              x      = (r->x < 0) ? 0 : r->x;
    double               misses = 0.0;
    uint64_t             left;
    uint64_t             right;
    uint64_t             qwords_row;
    double               accesses_row;

    if (!r->width || !r->height || !r->dst_bits)
        return work;

    left         = (uint64_t) x * r->dst_bits;
    right        = left + (uint64_t) r->width * r->dst_bits;
    qwords_row   = mach64_timing_div_up(right, 64) - left / 64;
    accesses_row = (double) qwords_row * (r->dst_read ? 2.0 : 1.0);
    if (!r->dst_read)
        accesses_row += ((left & 63) ? 1.0 : 0.0) + ((right & 63) ? 1.0 : 0.0);
    if (r->src_bits)
        accesses_row += (double) mach64_timing_div_up((uint64_t) r->width * r->src_bits, 64) + 1.0;

    if (r->src_bits)
        misses = 2.0 * (double) mach64_timing_div_up(qwords_row * r->height, (uint64_t) SRC_FIFO_QWORDS);
    else {
        uint64_t row_bytes = qwords_row * 8;
        uint64_t base      = (uint64_t) r->dst_offset + (left / 64) * 8;
        uint64_t last      = UINT64_MAX;
        uint32_t walked    = (r->height > 2048) ? 2048 : r->height;

        for (uint32_t y = 0; y < walked; y++) {
            uint64_t start = base + (uint64_t) y * r->dst_pitch;
            uint64_t p0    = start >> PAGE_SHIFT;
            uint64_t p1    = (start + row_bytes - 1) >> PAGE_SHIFT;

            if (p0 != last)
                misses += 1.0;
            misses += (double) (p1 - p0);
            last = p1;
        }
        if (walked < r->height)
            misses *= (double) r->height / (double) walked;
    }

    work.memory_cycles = accesses_row * r->height + PAGE_MISS_EXTRA * misses;
    work.engine_clocks += ROW_CLOCKS_2D * r->height;
    return work;
}

/* A line: each pixel of a Y-major one is on another row; an X-major one
   is taken to change row every other pixel. */
static mach64_timing_work_t
mach64_timing_line_work(uint32_t length, uint32_t dst_bits, uint32_t dst_pitch, int y_major, int dst_read)
{
    mach64_timing_work_t work        = { OP_SETUP_CLOCKS, 0.0 };
    double               pitch_share = (double) dst_pitch / (double) (1u << PAGE_SHIFT);
    double               accesses;
    double               misses;

    if (!length)
        return work;
    if (pitch_share > 1.0)
        pitch_share = 1.0;

    if (y_major) {
        accesses = (double) length * (dst_read ? 2.0 : 1.0);
        misses   = (double) length * pitch_share;
    } else {
        accesses = ((double) mach64_timing_div_up((uint64_t) length * dst_bits, 64) + length / 2.0) * (dst_read ? 2.0 : 1.0);
        misses   = (length / 2.0) * pitch_share;
    }
    work.engine_clocks += (double) length;
    work.memory_cycles = accesses + PAGE_MISS_EXTRA * misses;
    return work;
}

/*
 * A 3D draw: qword accesses per pixel for the color write, the destination
 * read of blending, the 16-bit Z read and write and the texels, a 2x2 filter
 * sharing half of its texels with the next pixel. Each stream past the first
 * changes page at every source FIFO load.
 */
static mach64_timing_work_t
mach64_timing_3d_work(const mach64_3d_work_t *t)
{
    mach64_timing_work_t work    = { SETUP_CLOCKS_3D + ROW_CLOCKS_3D * t->rows, 0.0 };
    int                  streams = 1;
    double               per_pixel;

    if (!t->pixels)
        return work;

    per_pixel = t->dst_bits / 64.0;
    if (t->dst_read)
        per_pixel += t->dst_bits / 64.0;
    if (t->z_read)
        per_pixel += 16.0 / 64.0;
    if (t->z_write)
        per_pixel += 16.0 / 64.0;
    if (t->z_read || t->z_write)
        streams++;
    if (t->tex_bits) {
        double fetched = (t->texels <= 1) ? 1.0 : ((t->texels <= 2) ? 2.0 : (t->texels / 2.0));

        per_pixel += (t->tex_bits / 64.0) * fetched;
        streams++;
    }

    work.memory_cycles = t->pixels * per_pixel * (1.0 + (PAGE_MISS_EXTRA / SRC_FIFO_QWORDS) * (streams - 1));
    work.engine_clocks += (double) t->pixels;
    return work;
}

static uint64_t
mach64_timing_ticks(double ns)
{
    return (uint64_t) (ns * cpuclock / 1000000000.0 + 0.5);
}

static uint64_t
mach64_timing_now(mach64_timing_t *timing)
{
#ifdef USE_DYNAREC
    if (cpu_use_dynarec)
        update_tsc();
#endif
    return (tsc > timing->floor) ? tsc : timing->floor;
}

/*
 * The clocks, and the display's share of the memory: its bytes per pixel at
 * the pixel clock, while the CRTC is in its displayed part of the frame.
 */
static mach64_timing_clocks_t
mach64_timing_measure(const mach64_t *mach64)
{
    mach64_timing_clocks_t clocks = mach64_timing_pll_clocks(mach64->pll_regs, (double) cpu_pci_speed,
                                                             mach64->ragelt ? RAGELT_PLL_REF_HZ : PLL_REF_HZ);

    if (mach64->crtc_gen_cntl & (1u << 24)) {
        double pixel_clock = mach64->pll_freq[mach64->clock_cntl & 3];
        double h_total     = (double) ((mach64->crtc_h_total_disp & 0x1ff) + 1);
        double h_disp      = (double) (((mach64->crtc_h_total_disp >> 16) & 0xff) + 1);
        double v_total     = (double) ((mach64->crtc_v_total_disp & 0x7ff) + 1);
        double v_disp      = (double) (((mach64->crtc_v_total_disp >> 16) & 0x7ff) + 1);
        double active      = (h_disp * v_disp) / (h_total * v_total);

        if (active > 1.0)
            active = 1.0;
        if (pixel_clock > 0.0)
            clocks.crtc_fraction = pixel_clock * ((mach64->svga.bpp + 7) / 8) * active / (clocks.mclk * 8.0);
    }
    return clocks;
}

/* The CPU thread's clocks, measured again when the PLL or the mode change. */
static const mach64_timing_clocks_t *
mach64_timing_clocks(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;
    uint32_t         key    = 2166136261u;

    for (int i = 2; i <= 11; i++)
        key = (key ^ mach64->pll_regs[i]) * 16777619u;
    key = (key ^ (mach64->clock_cntl & 3) ^ ((mach64->crtc_gen_cntl >> 20) & 0x10) ^ ((uint32_t) mach64->svga.bpp << 8)) * 16777619u;
    key = (key ^ mach64->crtc_h_total_disp) * 16777619u;
    key = (key ^ mach64->crtc_v_total_disp) * 16777619u;
    if ((key != timing->clock_key) || (timing->clocks.mclk == 0.0)) {
        timing->clocks    = mach64_timing_measure(mach64);
        timing->clock_key = key;
        mach64_log("Rage II+ engine timing: MCLK %.1f MHz, XCLK %.1f MHz, display %.0f%% of memory\n",
                   timing->clocks.mclk / 1000000.0, timing->clocks.xclk / 1000000.0, timing->clocks.crtc_fraction * 100.0);
    }
    return &timing->clocks;
}

/* Puts every entry whose cost is known on the engine's time line. A 2D
   FIFO entry's cost is known once the engine thread has run it. */
static void
mach64_timing_fold(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;

    while (timing->fold != timing->tail) {
        mach64_timing_entry_t *e = &timing->ring[timing->fold & TIMING_RING_MASK];
        uint64_t               cost;

        if (!e->queued)
            cost = e->cost;
        else if ((int) ((unsigned) mach64->fifo_read_idx - (unsigned) e->fifo_idx) <= 0)
            break;
        else
            cost = mach64_timing_ticks(timing->fifo_ns[e->fifo_idx & TIMING_RING_MASK]);

        e->start        = (e->arrival > timing->free_at) ? e->arrival : timing->free_at;
        timing->free_at = e->start + cost;
        timing->fold++;
    }
}

/* Entries the engine has taken by now leave the FIFO. */
static void
mach64_timing_depart(mach64_timing_t *timing, uint64_t now)
{
    while ((timing->head != timing->fold) && (timing->ring[timing->head & TIMING_RING_MASK].start <= now))
        timing->head++;
}

static uint64_t
mach64_timing_update(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;
    uint64_t         now    = mach64_timing_now(timing);

    mach64_timing_fold(mach64);
    if (timing->free_at > (now + mach64_timing_ticks(TIMING_LOST))) {
        timing->head = timing->fold = timing->tail = 0;
        timing->free_at                            = 0;
        timing->floor                              = 0;
        now                                        = mach64_timing_now(timing);
    }
    mach64_timing_depart(timing, now);
    return now;
}

/* The CPU waits until the given time, as a write held off by a PCI retry. */
static uint64_t
mach64_timing_wait(mach64_timing_t *timing, uint64_t until)
{
    uint64_t now = mach64_timing_now(timing);

    if (until > now) {
        uint64_t wait  = until - now;
        uint64_t limit = mach64_timing_ticks(TIMING_MAX_WAIT);

        if (wait > limit)
            wait = limit;
        cycles -= (int) wait;
        timing->floor = now + wait;
        now           = mach64_timing_now(timing);
    }
    return now;
}

/* Before a register write: room in the FIFO for it. */
void
mach64_timing_before_write(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;
    uint64_t         now    = mach64_timing_update(mach64);

    while ((timing->tail - timing->head) >= mach64_fifo_depth(mach64)) {
        if (timing->head == timing->fold) {
            /* The oldest entry's cost is known only once the engine thread
               has run it. */
            mach64_wait_fifo_entry(mach64, timing->ring[timing->head & TIMING_RING_MASK].fifo_idx);
            mach64_timing_fold(mach64);
            if (timing->head == timing->fold) {
                /* The 2D FIFO was reset under these entries. */
                timing->tail = timing->fold;
                break;
            }
        }
        now = mach64_timing_wait(timing, timing->ring[timing->head & TIMING_RING_MASK].start);
        mach64_timing_depart(timing, now);
    }
}

/* After it: the write as an entry. One the engine never sees, a bus master
   setting, costs it a clock; a queued one's cost is known once it has run. */
void
mach64_timing_after_write(mach64_t *mach64, int queued, int fifo_idx)
{
    mach64_timing_t       *timing  = mach64->timing;
    double                 take_ns = 1000000000.0 / mach64_timing_clocks(mach64)->xclk;
    mach64_timing_entry_t *e       = &timing->ring[timing->tail & TIMING_RING_MASK];

    e->arrival         = mach64_timing_now(timing);
    e->start           = 0;
    e->cost            = queued ? 0 : mach64_timing_ticks(take_ns);
    e->fifo_idx        = fifo_idx;
    e->queued          = queued;
    timing->tail++;
}

static uint32_t
mach64_timing_bits(int size)
{
    switch (size) {
        case 0:
            return 8;
        case 1:
            return 16;
        case 2:
            return 32;
        case WIDTH_4BIT:
            return 4;
        default:
            return 1;
    }
}

/* The mixes that read the destination: all but "0", "1", DST, not SRC
   and SRC (VT/RAGE RRG 4-95). */
static int
mach64_timing_mix_reads_dst(int mix)
{
    switch (mix & 0x1f) {
        case 1:
        case 2:
        case 3:
        case 4:
        case 7:
            return 0;
        default:
            return 1;
    }
}

/* The cost of a 2D operation, added to its FIFO entry where it runs: on the
   engine thread or the CPU thread. */
void
mach64_timing_op(mach64_t *mach64, int op)
{
    mach64_timing_t       *timing   = mach64->timing;
    mach64_timing_clocks_t clocks   = mach64_timing_measure(mach64);
    uint32_t               dst_bits = mach64_timing_bits(mach64->accel.dst_size);
    uint32_t               pixel    = (dst_bits >= 32) ? 0xffffffff : ((1u << ((dst_bits < 8) ? 8 : dst_bits)) - 1);
    uint32_t               pitch    = (((mach64->dst_off_pitch >> 22) & 0x3ff) << 3) * dst_bits / 8;
    int                    dst_read = mach64_timing_mix_reads_dst(mach64->accel.mix_fg) ||
                                      ((mach64->accel.source_mix != MONO_SRC_1) && mach64_timing_mix_reads_dst(mach64->accel.mix_bg)) ||
                                      ((mach64->accel.write_mask & pixel) != pixel) ||
                                      (!mach64->accel.clr_cmp_src && (mach64->accel.clr_cmp_fn > 1));
    mach64_timing_work_t   work;

    if (op == OP_RECT) {
        mach64_timing_rect_t r = { 0 };

        r.width      = mach64->accel.dst_width;
        r.height     = mach64->accel.dst_height;
        r.x          = mach64->accel.dst_x_start;
        r.dst_offset = (mach64->dst_off_pitch & 0xfffff) << 3;
        r.dst_pitch  = pitch;
        r.dst_bits   = dst_bits;
        r.dst_read   = dst_read;
        if ((mach64->accel.source_fg == SRC_BLITSRC) || (mach64->accel.source_bg == SRC_BLITSRC))
            r.src_bits = mach64_timing_bits(mach64->accel.src_size);
        else if (mach64->accel.source_mix == MONO_SRC_BLITSRC)
            r.src_bits = 1;
        work = mach64_timing_rect_work(&r);
    } else
        work = mach64_timing_line_work(mach64->accel.x_count, dst_bits, pitch, !!(mach64->dst_cntl & DST_Y_MAJOR), dst_read);

    timing->fifo_ns[mach64->fifo_read_idx & TIMING_RING_MASK] += mach64_timing_seconds(&work, &clocks) * 1000000000.0;
}

/* The cost of a 3D draw, added to the FIFO entry that started it, as a 2D
   operation's is. */
void
mach64_timing_3d(mach64_t *mach64, const mach64_3d_work_t *work)
{
    mach64_timing_work_t   engine = mach64_timing_3d_work(work);
    mach64_timing_clocks_t clocks;

    if (!mach64->timing)
        return;
    clocks = mach64_timing_measure(mach64);
    mach64->timing->fifo_ns[mach64->fifo_read_idx & TIMING_RING_MASK] += mach64_timing_seconds(&engine, &clocks) * 1000000000.0;
}

/* The modeled FIFO's entries in use and whether the engine is busy, for
   GUI_STAT and FIFO_STAT. Returns 0 without a model. */
int
mach64_timing_status(mach64_t *mach64, uint32_t *used, int *busy)
{
    mach64_timing_t *timing = mach64->timing;
    uint64_t         now;

    if (!timing)
        return 0;
    /* A guest polling the FIFO waits for entries the engine has yet to run. */
    if ((mach64->fifo_write_idx != mach64->fifo_read_idx) && !mach64->blitter_busy)
        mach64_wake_fifo_thread(mach64);
    /* The next entry to leave has no cost until the engine thread has run
       it. That wait is the host's: spent in polls, which take emulated time,
       it would make the engine seem slower the slower the host is. */
    mach64_timing_fold(mach64);
    if ((timing->head == timing->fold) && (timing->fold != timing->tail) && timing->ring[timing->fold & TIMING_RING_MASK].queued)
        mach64_wait_fifo_entry(mach64, timing->ring[timing->fold & TIMING_RING_MASK].fifo_idx);
    now   = mach64_timing_update(mach64);
    *used = timing->tail - timing->head;
    *busy = (timing->tail != timing->head) || (timing->free_at > now);
    return 1;
}

mach64_timing_t *
mach64_timing_init(void)
{
    return calloc(1, sizeof(mach64_timing_t));
}

void
mach64_timing_close(mach64_timing_t *timing)
{
    free(timing);
}

/* The timing model's state, to the log. */
void
mach64_timing_dump(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;
    uint64_t         now;

    if (!timing)
        return;
    now = mach64_timing_update(mach64);
    pclog("Mach64 timing: MCLK %.1f MHz XCLK %.1f MHz display %.0f%%, head %u fold %u tail %u, free_at %+.3f ms from now\n",
          mach64_timing_clocks(mach64)->mclk / 1000000.0, mach64_timing_clocks(mach64)->xclk / 1000000.0,
          mach64_timing_clocks(mach64)->crtc_fraction * 100.0, (unsigned) timing->head, (unsigned) timing->fold, (unsigned) timing->tail,
          ((double) (int64_t) (timing->free_at - now)) * 1000.0 / cpuclock);
}

/* An entry is queued in FIFO slot idx: it takes an engine clock to leave
   the FIFO, to which the engine adds its operation's cost when it runs it. */
void
mach64_timing_entry(mach64_t *mach64, uint32_t idx)
{
    mach64->timing->fifo_ns[idx & TIMING_RING_MASK] = 1000000000.0 / mach64_timing_clocks(mach64)->xclk;
}

/* The engine was reset: the modeled FIFO is empty and the engine free. */
void
mach64_timing_reset(mach64_t *mach64)
{
    mach64_timing_t *timing = mach64->timing;

    if (!timing)
        return;
    timing->head = timing->fold = timing->tail;
    timing->free_at = mach64_timing_now(timing);
}
