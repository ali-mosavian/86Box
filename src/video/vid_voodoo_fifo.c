/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include <wchar.h>
#include <math.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include "cpu.h"
#include <86box/machine.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/device.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_voodoo_common.h>
#include <86box/vid_voodoo_banshee.h>
#include <86box/vid_voodoo_banshee_blitter.h>
#include <86box/vid_voodoo_fb.h>
#include <86box/vid_voodoo_fifo.h>
#include <86box/vid_voodoo_reg.h>
#include <86box/vid_voodoo_regs.h>
#include <86box/vid_voodoo_render.h>
#include <86box/vid_voodoo_texture.h>

#ifdef ENABLE_VOODOO_FIFO_LOG
int voodoo_fifo_do_log = ENABLE_VOODOO_FIFO_LOG;

static void
voodoo_fifo_log(const char *fmt, ...)
{
    va_list ap;

    if (voodoo_fifo_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define voodoo_fifo_log(fmt, ...)
#endif

#define WAKE_DELAY_DEFAULT (TIMER_USEC * 100)

/* Per-card wake delay: keep all Voodoo cards at the default */
#define WAKE_DELAY_OF(v) (WAKE_DELAY_DEFAULT)

static __inline uint8_t
voodoo_queue_color_buf_tag(const voodoo_t *voodoo, int buf)
{
    if (buf == voodoo->queued_disp_buffer)
        return VOODOO_BUF_FRONT;
    if (buf == voodoo->queued_draw_buffer)
        return VOODOO_BUF_BACK;
    return VOODOO_BUF_UNKNOWN;
}

static __inline void
voodoo_queue_recalc_buffers(voodoo_t *voodoo)
{
    switch (voodoo->queued_lfbMode & LFB_WRITE_MASK) {
        case LFB_WRITE_FRONT:
            voodoo->queued_fb_write_buffer = voodoo->queued_disp_buffer;
            break;
        case LFB_WRITE_BACK:
            voodoo->queued_fb_write_buffer = voodoo->queued_draw_buffer;
            break;
        default:
            voodoo->queued_fb_write_buffer = voodoo->queued_disp_buffer;
            break;
    }

    switch (voodoo->queued_fbzMode & FBZ_DRAW_MASK) {
        case FBZ_DRAW_FRONT:
            voodoo->queued_fb_draw_buffer = voodoo->queued_disp_buffer;
            break;
        case FBZ_DRAW_BACK:
            voodoo->queued_fb_draw_buffer = voodoo->queued_draw_buffer;
            break;
        default:
            voodoo->queued_fb_draw_buffer = voodoo->queued_draw_buffer;
            break;
    }
}

static __inline void
voodoo_queue_apply_reg(voodoo_t *voodoo, uint32_t addr, uint32_t val)
{
    switch (addr & 0x3fc) {
        case SST_lfbMode:
            voodoo->queued_lfbMode = val;
            voodoo_queue_recalc_buffers(voodoo);
            break;
        case SST_fbzMode:
            voodoo->queued_fbzMode = val;
            voodoo_queue_recalc_buffers(voodoo);
            break;
        case SST_swapbufferCMD:
            if (TRIPLE_BUFFER) {
                voodoo->queued_disp_buffer = (voodoo->queued_disp_buffer + 1) % 3;
                voodoo->queued_draw_buffer = (voodoo->queued_draw_buffer + 1) % 3;
            } else {
                voodoo->queued_disp_buffer = !voodoo->queued_disp_buffer;
                voodoo->queued_draw_buffer = !voodoo->queued_draw_buffer;
            }
            voodoo_queue_recalc_buffers(voodoo);
            break;
        default:
            break;
    }
}

static __inline uint8_t
voodoo_queue_reg_target_buf(voodoo_t *voodoo, uint32_t addr)
{
    switch (addr & 0x3fc) {
        case SST_triangleCMD:
        case SST_ftriangleCMD:
        case SST_fastfillCMD:
            return voodoo_queue_color_buf_tag(voodoo, voodoo->queued_fb_draw_buffer);
        case SST_lfbMode:
        case SST_fbzMode:
        case SST_swapbufferCMD:
            return VOODOO_BUF_UNKNOWN;
        default:
            return VOODOO_BUF_NONE;
    }
}

static __inline void
voodoo_cmdfifo_reg_writel(voodoo_t *voodoo, uint32_t addr, uint32_t val)
{
    voodoo_reg_writel(addr, val, voodoo);
    voodoo_queue_apply_reg(voodoo, addr, val);
}
void
voodoo_wake_fifo_thread(voodoo_t *voodoo)
{
    if (!timer_is_enabled(&voodoo->wake_timer)) {
        /*Don't wake FIFO thread immediately - if we do that it will probably
          process one word and go back to sleep, requiring it to be woken on
          almost every write. Instead, wait a short while so that the CPU
          emulation writes more data so we have more batched-up work.*/
        timer_set_delay_u64(&voodoo->wake_timer, WAKE_DELAY_OF(voodoo));
    }
}

void
voodoo_wake_fifo_thread_now(voodoo_t *voodoo)
{
    thread_set_event(voodoo->wake_fifo_thread); /*Wake up FIFO thread if moving from idle*/
}

void
voodoo_wake_timer(void *priv)
{
    voodoo_t *voodoo = (voodoo_t *) priv;

    thread_set_event(voodoo->wake_fifo_thread); /*Wake up FIFO thread if moving from idle*/
}

/* Chip time. Whichever thread runs the FIFO tells timing what it decodes; the CPU thread brings timing to the guest's
   time before it answers a read, waiting for the FIFO thread only when what it would decode next could change the
   answer. So the status register, the command FIFO pointers and the swap count follow the chip's clock.

   It is a device option, off by default as it costs the host time. Off, timing is told nothing and the answers follow
   the host's threads: the FIFO entries they have not run, busy while any of them has work, and a swap due once more
   retraces than its interval have passed since the last one shown. A guest that reads again without writing in
   between lets an idle FIFO thread run what it holds first. */

/* A board's core clock until its driver programs one: Voodoo Graphics' 50 MHz (SST-1 r1.61 chapter 2), Voodoo2's
   90 MHz, Banshee's 100 MHz and Voodoo3 2000's 143 MHz. */
static uint32_t
voodoo_default_clock(int type)
{
    switch (type) {
        case VOODOO_2:
            return 90000000;
        case VOODOO_BANSHEE:
            return 100000000;
        case VOODOO_3:
            return 143000000;
        default:
            return 50000000;
    }
}

/* A chip clock in CPU cycles, and the microsecond in which writes share an arrival; taken again only once the core
   clock or the CPU's speed has changed, as every status read comes here. */
static void
voodoo_chip_rates(voodoo_t *voodoo)
{
    double period;

    if (voodoo->clock_usec == TIMER_USEC)
        return;
    voodoo->clock_usec = TIMER_USEC;
    period             = (double) TIMER_USEC * 1000000.0 / (double) voodoo->clock_hz / 65536.0;
    voodoo_timing_rates(&voodoo->timing, (uint64_t) period, TIMER_USEC >> 32);
}

/* The core clock its PLL makes, in Hz; 0 for one software has not programmed, which runs at the board's. The CPU
   thread sets it, from the PLL or DAC register write. */
void
voodoo_chip_set_clock(voodoo_t *voodoo, uint32_t hz)
{
    voodoo->clock_hz   = hz ? hz : voodoo_default_clock(voodoo->type);
    voodoo->clock_usec = 0;
}

void
voodoo_chip_time_init(voodoo_t *voodoo)
{
    voodoo_timing_init(&voodoo->timing);
    voodoo_chip_set_clock(voodoo, 0);
    voodoo->timing_event = thread_create_event();
    voodoo_chip_rates(voodoo);
}

void
voodoo_chip_time_close(voodoo_t *voodoo)
{
    thread_destroy_event(voodoo->timing_event);
    voodoo_timing_close(&voodoo->timing);
}

static void
voodoo_chip_signal(voodoo_t *voodoo)
{
    if (ATOMIC_LOAD(voodoo->timing_waiting))
        thread_set_event(voodoo->timing_event);
}

/* Tells timing of the command FIFO words fetched since it last did. Word by word would cost each of the hundreds of
   millions of words a game sends, and what timing is told counts only from a published unit or a swap, or once the
   FIFO thread waits for more words and lets the CPU thread run the PCI FIFO: it is told then. A unit's read pointer
   is the one after its packet, a jump's target too. */
static void
voodoo_cmdfifo_tell(voodoo_t *voodoo)
{
    for (int f = 0; f < 2; f++) {
        if (voodoo->cmdfifo_untold[f] && voodoo->chip_timing)
            voodoo_timing_take(&voodoo->timing, VOODOO_TIMING_CMDFIFO0 + f, ATOMIC_LOAD(voodoo->cmdfifo_fetched[f]),
                               (uint32_t) (f ? voodoo->cmdfifo_rp_2 : voodoo->cmdfifo_rp), voodoo->cmdfifo_untold[f]);
        voodoo->cmdfifo_untold[f] = 0;
    }
}

/* The FIFO's side publishes the unit it has decoded. */
void
voodoo_chip_publish(voodoo_t *voodoo)
{
    voodoo_cmdfifo_tell(voodoo);
    if (voodoo->chip_timing)
        voodoo_timing_publish(&voodoo->timing);
    voodoo_chip_signal(voodoo);
}

/* The unit under way swaps buffers, at a retrace or at once; it is published before the thread waits for the swap. */
void
voodoo_chip_swap(voodoo_t *voodoo, int vsync, int interval)
{
    voodoo_cmdfifo_tell(voodoo);
    voodoo->swap_interval = interval;
    if (!voodoo->chip_timing)
        return;
    voodoo_timing_swap(&voodoo->timing,
                       (vsync ? VOODOO_TIMING_SWAP_VSYNC : 0) | (TRIPLE_BUFFER ? VOODOO_TIMING_SWAP_TRIPLE : 0),
                       interval);
    voodoo_chip_signal(voodoo);
}

/* The CPU thread makes words of command FIFO f fetchable. */
void
voodoo_cmdfifo_publish(voodoo_t *voodoo, int f, uint32_t words)
{
    if (f)
        voodoo->cmdfifo_depth_wr_2 += words;
    else
        voodoo->cmdfifo_depth_wr += words;
    voodoo->cmdfifo_published[f] += words;
    if (voodoo->chip_timing)
        voodoo_timing_arrive(&voodoo->timing, VOODOO_TIMING_CMDFIFO0 + f, voodoo->cmdfifo_published[f], tsc);
    voodoo_wake_fifo_thread(voodoo);
}

/* The guest sets command FIFO f's depth: that many words from the read pointer become fetchable, and any written and
   not fetched are dropped. */
void
voodoo_cmdfifo_set_depth(voodoo_t *voodoo, int f, uint32_t depth)
{
    if (f) {
        voodoo->cmdfifo_depth_rd_2 = 0;
        voodoo->cmdfifo_depth_wr_2 = depth;
    } else {
        voodoo->cmdfifo_depth_rd = 0;
        voodoo->cmdfifo_depth_wr = depth;
    }
    voodoo->cmdfifo_published[f] = ATOMIC_LOAD(voodoo->cmdfifo_fetched[f]) + depth;
    if (voodoo->chip_timing)
        voodoo_timing_arrive(&voodoo->timing, VOODOO_TIMING_CMDFIFO0 + f, voodoo->cmdfifo_published[f], tsc);
    voodoo_wake_fifo_thread(voodoo);
}

/* Whether the FIFO's side has words it could still decode past what timing has scheduled: PCI FIFO entries, or
   command FIFO words other than those of a packet waiting for the rest of it. */
static int
voodoo_chip_behind(voodoo_t *voodoo)
{
    if (voodoo->timing.covered[VOODOO_TIMING_PCI] != (uint32_t) voodoo->fifo_write_idx)
        return 1;
    for (int f = 0; f < 2; f++) {
        const uint32_t published = voodoo->cmdfifo_published[f];

        if (voodoo->timing.covered[VOODOO_TIMING_CMDFIFO0 + f] != published
            && !(ATOMIC_LOAD(voodoo->cmdfifo_waiting[f]) && ATOMIC_LOAD(voodoo->cmdfifo_fetched[f]) == published))
            return 1;
    }
    return 0;
}

static void voodoo_fifo_run(voodoo_t *voodoo);

/* Wakes the FIFO thread now and waits for it to publish a unit or to stop, a millisecond at most. */
static void
voodoo_chip_wait_fifo_thread(voodoo_t *voodoo)
{
    voodoo_wake_fifo_thread_now(voodoo);
    thread_wait_event(voodoo->timing_event, 1);
}

/* Whether command FIFO f has words for the FIFO thread to run. */
static int
voodoo_cmdfifo_has_work(const voodoo_t *voodoo, int f)
{
    if (f)
        return voodoo->cmdfifo_enabled_2 && (voodoo->cmdfifo_depth_rd_2 != voodoo->cmdfifo_depth_wr_2 || voodoo->cmdfifo_in_sub_2);
    return voodoo->cmdfifo_enabled && (voodoo->cmdfifo_depth_rd != voodoo->cmdfifo_depth_wr || voodoo->cmdfifo_in_sub);
}

/* Whether the FIFO thread has work to run: PCI FIFO entries or command FIFO words. */
static int
voodoo_fifo_has_work(const voodoo_t *voodoo)
{
    return !FIFO_EMPTY || voodoo_cmdfifo_has_work(voodoo, 0) || voodoo_cmdfifo_has_work(voodoo, 1);
}

/* Whether the FIFO thread waits on a swap or on the rest of a command FIFO packet, which only the guest's time or its
   writes bring. */
static int
voodoo_fifo_stalled(const voodoo_t *voodoo)
{
    return voodoo->swap_pending || ATOMIC_LOAD(voodoo->cmdfifo_waiting[0]) || ATOMIC_LOAD(voodoo->cmdfifo_waiting[1]);
}

/* Without chip time an idle FIFO thread runs what the guest queues once its wake timer fires, to batch the writes that
   follow. A guest that reads again without writing in between waits on the chip, which would have run them by then,
   so the read has the thread run them first, unless it waits on a swap or on the rest of a packet. */
static void
voodoo_chip_catch_up(voodoo_t *voodoo)
{
    const uint32_t queued = (uint32_t) voodoo->fifo_write_idx + voodoo->cmdfifo_published[0] + voodoo->cmdfifo_published[1];
    const int      again  = (queued == voodoo->queued_at_read);

    voodoo->queued_at_read = queued;
    if (!again || voodoo->voodoo_busy || !voodoo_fifo_has_work(voodoo) || voodoo_fifo_stalled(voodoo))
        return;
    ATOMIC_STORE(voodoo->timing_waiting, 1);
    do {
        voodoo_chip_wait_fifo_thread(voodoo);
        thread_reset_event(voodoo->timing_event);
    } while (voodoo->fifo_thread_run && (voodoo->voodoo_busy || voodoo_fifo_has_work(voodoo)) && !voodoo_fifo_stalled(voodoo));
    ATOMIC_STORE(voodoo->timing_waiting, 0);
}

/* Brings timing to the guest's time. While the answer could still change with what the FIFO thread has not decoded,
   it wakes the thread and waits for it to publish more; any swap the thread waits on is done in timing by then, so
   flush lets it swap at once. A FIFO thread waiting for the rest of a command FIFO packet runs no PCI FIFO entries,
   so this thread runs them, as voodoo_flush() does. An idle chip lets the guest read what it drew straight from
   memory, so the render threads finish first. Without chip time it lets the FIFO thread catch up. */
void
voodoo_chip_time(voodoo_t *voodoo)
{
    voodoo_timing_t *timing = &voodoo->timing;

    if (!voodoo->chip_timing) {
        voodoo_chip_catch_up(voodoo);
        return;
    }
#ifdef USE_DYNAREC
    if (cpu_use_dynarec) /* the machine's clock moves only between blocks unless brought up to date */
        update_tsc();
#endif
    voodoo_chip_rates(voodoo);
    voodoo_timing_advance(timing, tsc);
    if (!voodoo_timing_settled(timing) && voodoo_chip_behind(voodoo)) {
        ATOMIC_STORE(voodoo->timing_waiting, 1);
        voodoo->flush = 1;
        do {
            if (!FIFO_EMPTY && (ATOMIC_LOAD(voodoo->cmdfifo_waiting[0]) || ATOMIC_LOAD(voodoo->cmdfifo_waiting[1]))) {
                thread_wait_mutex(voodoo->fifo_mutex);
                voodoo_fifo_run(voodoo);
                thread_release_mutex(voodoo->fifo_mutex);
            } else
                voodoo_chip_wait_fifo_thread(voodoo);
            thread_reset_event(voodoo->timing_event);
            voodoo_timing_advance(timing, tsc);
        } while (!voodoo_timing_settled(timing) && voodoo_chip_behind(voodoo));
        voodoo->flush = 0;
        ATOMIC_STORE(voodoo->timing_waiting, 0);
    }
    if (!voodoo_timing_busy(timing))
        voodoo_wait_for_render_thread_idle(voodoo);
}

/* A vertical retrace: a swap waiting for it is done in timing at its time, and the display shows the next buffer
   once timing has made the swap. Returns whether it should. */
int
voodoo_chip_retrace(voodoo_t *voodoo)
{
    if (voodoo->chip_timing) {
        voodoo_chip_rates(voodoo);
        voodoo_timing_vsync(&voodoo->timing, tsc);
        voodoo_timing_advance(&voodoo->timing, tsc);
    } else
        voodoo->retraces++;
    return voodoo->swap_pending && voodoo_chip_swap_ready(voodoo);
}

/* Whether the swap the display waits on is due: made in timing, or past its interval of retraces. */
int
voodoo_chip_swap_ready(const voodoo_t *voodoo)
{
    if (!voodoo->chip_timing)
        return voodoo->retraces > voodoo->swap_interval;
    return (int32_t) (voodoo->swaps_shown - voodoo->timing.swaps) < 0;
}

/* The guest resets the video: no swap is pending any more. */
void
voodoo_chip_swaps_reset(voodoo_t *voodoo)
{
    if (voodoo->chip_timing) {
        voodoo_chip_time(voodoo);
        voodoo->swaps_written = voodoo->timing.swaps;
    } else
        voodoo->swaps_written = voodoo->swaps_shown;
    voodoo->retraces = 0;
}

/* Whether the chip is at work by the guest's time. Without chip time, while the FIFO holds entries or command FIFO
   words, the FIFO thread runs or a render thread has triangles (SST-1 r1.61 5.1, Banshee r1.1 4.1: any unit active
   or any FIFO not empty). */
int
voodoo_chip_busy(voodoo_t *voodoo)
{
    if (voodoo->chip_timing)
        return voodoo_timing_busy(&voodoo->timing);
    for (int f = 0; f < 2; f++) {
        if (voodoo->cmdfifo_published[f] != ATOMIC_LOAD(voodoo->cmdfifo_fetched[f]))
            return 1;
    }
    return !FIFO_EMPTY || voodoo->voodoo_busy || voodoo_render_busy(voodoo);
}

/* The PCI FIFO's entries the chip has not taken by the guest's time. */
uint32_t
voodoo_chip_fifo_entries(const voodoo_t *voodoo)
{
    const uint32_t taken = voodoo->chip_timing ? voodoo->timing.taken[VOODOO_TIMING_PCI] : (uint32_t) voodoo->fifo_read_idx;

    return (uint32_t) voodoo->fifo_write_idx - taken;
}

/* The swaps written and not yet made by the guest's time. */
uint32_t
voodoo_chip_swaps_pending(const voodoo_t *voodoo)
{
    const uint32_t done    = voodoo->chip_timing ? voodoo->timing.swaps : voodoo->swaps_shown;
    const int32_t  pending = (int32_t) (voodoo->swaps_written - done);

    return (pending > 0) ? (uint32_t) pending : 0;
}

/* The sequence number after the last word of command FIFO f the chip has taken by the guest's time. An idle chip has
   fetched the words of a packet waiting for the rest of it, too. */
uint32_t
voodoo_chip_cmdfifo_taken(const voodoo_t *voodoo, int f)
{
    if (!voodoo->chip_timing || (!voodoo_timing_busy(&voodoo->timing) && ATOMIC_LOAD(voodoo->cmdfifo_waiting[f])))
        return ATOMIC_LOAD(voodoo->cmdfifo_fetched[f]);
    return voodoo->timing.taken[VOODOO_TIMING_CMDFIFO0 + f];
}

/* Command FIFO f's read pointer by the guest's time. */
uint32_t
voodoo_chip_cmdfifo_rdptr(const voodoo_t *voodoo, int f)
{
    if (!voodoo->chip_timing || (!voodoo_timing_busy(&voodoo->timing) && ATOMIC_LOAD(voodoo->cmdfifo_waiting[f])))
        return f ? voodoo->cmdfifo_rp_2 : voodoo->cmdfifo_rp;
    return voodoo->timing.rdptr[VOODOO_TIMING_CMDFIFO0 + f];
}

/* The guest sets command FIFO f's read pointer. */
void
voodoo_chip_cmdfifo_set_rdptr(voodoo_t *voodoo, int f, uint32_t rdptr)
{
    voodoo->timing.rdptr[VOODOO_TIMING_CMDFIFO0 + f] = rdptr;
}

void
voodoo_queue_command(voodoo_t *voodoo, uint32_t addr_type, uint32_t val)
{
    fifo_entry_t *fifo = &voodoo->fifo[voodoo->fifo_write_idx & FIFO_MASK];
    uint64_t      fifo_wait_start = 0;
    uint64_t      fifo_wait_spins = 0;
    int           fifo_wait_active = 0;

    while (FIFO_FULL) {
        if (voodoo->wait_stats_enabled) {
            if (!fifo_wait_active) {
                fifo_wait_active = 1;
                fifo_wait_start  = plat_timer_read();
                voodoo->fifo_full_waits++;
            }
            fifo_wait_spins++;
        }
        thread_reset_event(voodoo->fifo_not_full_event);
        if (FIFO_FULL) {
            thread_wait_event(voodoo->fifo_not_full_event, 1); /*Wait for room in ringbuffer*/
            if (FIFO_FULL)
                voodoo_wake_fifo_thread_now(voodoo);
        }
    }

    if (fifo_wait_active) {
        voodoo->fifo_full_wait_ticks += plat_timer_read() - fifo_wait_start;
        voodoo->fifo_full_spin_checks += fifo_wait_spins;
    }

    fifo->val        = val;
    fifo->addr_type  = addr_type;
    fifo->target_buf = VOODOO_BUF_NONE;

    if (((addr_type & FIFO_TYPE) == FIFO_WRITEW_FB) ||
        ((addr_type & FIFO_TYPE) == FIFO_WRITEL_FB)) {
        fifo->target_buf = voodoo_queue_color_buf_tag(voodoo, voodoo->queued_fb_write_buffer);
        ATOMIC_INC(voodoo->queued_fb_writes_buf[fifo->target_buf]);
    } else if ((addr_type & FIFO_TYPE) == FIFO_WRITEL_REG) {
        uint8_t reg_buf = voodoo_queue_reg_target_buf(voodoo, addr_type & FIFO_ADDR);

        if (reg_buf != VOODOO_BUF_NONE) {
            fifo->target_buf = reg_buf;
            ATOMIC_INC(voodoo->queued_draw_cmds_buf[fifo->target_buf]);
        }
        voodoo_queue_apply_reg(voodoo, addr_type & FIFO_ADDR, val);
    }

    voodoo->fifo_write_idx++;
    if (voodoo->chip_timing)
        voodoo_timing_arrive(&voodoo->timing, VOODOO_TIMING_PCI, (uint32_t) voodoo->fifo_write_idx, tsc);
    voodoo->cmd_status &= ~(1 << 24);

    if (FIFO_ENTRIES > 0xe000)
        voodoo_wake_fifo_thread(voodoo);
}

/* The PCI FIFO entry at the read index enters the chip. */
static __inline void
voodoo_chip_take_entry(voodoo_t *voodoo)
{
    if (voodoo->chip_timing)
        voodoo_timing_take(&voodoo->timing, VOODOO_TIMING_PCI, (uint32_t) voodoo->fifo_read_idx + 1, 0, 1);
}

/* Runs every queued FIFO entry. The caller holds fifo_mutex, so the entries
   run one thread at a time and in order whichever thread runs them; the
   read index moves only after an entry is done, so an empty FIFO means
   every write has taken effect. */
static void
voodoo_fifo_run(voodoo_t *voodoo)
{
    while (!FIFO_EMPTY) {
        uint64_t      start_time = plat_timer_read();
        uint64_t      end_time;
        fifo_entry_t *fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];

        switch (fifo->addr_type & FIFO_TYPE) {
            case FIFO_WRITEL_REG:
                while ((fifo->addr_type & FIFO_TYPE) == FIFO_WRITEL_REG) {
                    uint32_t reg_addr  = fifo->addr_type & FIFO_ADDR;
                    uint8_t  target_buf = fifo->target_buf;

                    voodoo_chip_take_entry(voodoo);
                    voodoo_reg_writel(reg_addr, fifo->val, voodoo);
                    fifo->addr_type = FIFO_INVALID;
                    voodoo->fifo_read_idx++;
                    voodoo_chip_publish(voodoo);
                    if (target_buf < VOODOO_BUF_COUNT) {
                        ATOMIC_INC(voodoo->done_draw_cmds_buf[target_buf]);
                    }
                    if (FIFO_EMPTY)
                        break;
                    fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];
                }
                break;
            case FIFO_WRITEW_FB:
                voodoo_wait_for_video_memory(voodoo);
                while ((fifo->addr_type & FIFO_TYPE) == FIFO_WRITEW_FB) {
                    uint8_t target_buf = fifo->target_buf;

                    voodoo_chip_take_entry(voodoo);
                    voodoo_fb_writew(fifo->addr_type & FIFO_ADDR, fifo->val, voodoo);
                    fifo->addr_type = FIFO_INVALID;
                    voodoo->fifo_read_idx++;
                    voodoo_chip_publish(voodoo);
                    if (target_buf < VOODOO_BUF_COUNT) {
                        ATOMIC_INC(voodoo->done_fb_writes_buf[target_buf]);
                    }
                    if (FIFO_EMPTY)
                        break;
                    fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];
                }
                break;
            case FIFO_WRITEL_FB:
                voodoo_wait_for_video_memory(voodoo);
                while ((fifo->addr_type & FIFO_TYPE) == FIFO_WRITEL_FB) {
                    uint8_t target_buf = fifo->target_buf;

                    voodoo_chip_take_entry(voodoo);
                    voodoo_fb_writel(fifo->addr_type & FIFO_ADDR, fifo->val, voodoo);
                    fifo->addr_type = FIFO_INVALID;
                    voodoo->fifo_read_idx++;
                    voodoo_chip_publish(voodoo);
                    if (target_buf < VOODOO_BUF_COUNT) {
                        ATOMIC_INC(voodoo->done_fb_writes_buf[target_buf]);
                    }
                    if (FIFO_EMPTY)
                        break;
                    fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];
                }
                break;
            case FIFO_WRITEL_TEX:
                while ((fifo->addr_type & FIFO_TYPE) == FIFO_WRITEL_TEX) {
                    voodoo_chip_take_entry(voodoo);
                    if (!(fifo->addr_type & 0x400000))
                        voodoo_tex_writel(fifo->addr_type & FIFO_ADDR, fifo->val, voodoo);
                    fifo->addr_type = FIFO_INVALID;
                    voodoo->fifo_read_idx++;
                    voodoo_chip_publish(voodoo);
                    if (FIFO_EMPTY)
                        break;
                    fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];
                }
                break;
            case FIFO_WRITEL_2DREG:
                while ((fifo->addr_type & FIFO_TYPE) == FIFO_WRITEL_2DREG) {
                    voodoo_chip_take_entry(voodoo);
                    voodoo_2d_reg_writel(voodoo, fifo->addr_type & FIFO_ADDR, fifo->val);
                    fifo->addr_type = FIFO_INVALID;
                    voodoo->fifo_read_idx++;
                    voodoo_chip_publish(voodoo);
                    if (FIFO_EMPTY)
                        break;
                    fifo = &voodoo->fifo[voodoo->fifo_read_idx & FIFO_MASK];
                }
                voodoo_2d_flush(voodoo); /* ahead of whatever comes next, and of the FIFO running dry */
                break;

            default:
                fatal("Unknown fifo entry %08x\n", fifo->addr_type);
        }

        if (FIFO_ENTRIES > 0xe000)
            thread_set_event(voodoo->fifo_not_full_event);

        end_time = plat_timer_read();
        voodoo->time += end_time - start_time;
    }

    voodoo->cmd_status |= (1 << 24);
    voodoo->cmd_status_2 |= (1 << 24);
}

/* An access needs every queued write to have taken effect (a register read,
   an LFB read of a buffer with work queued for it): the CPU thread runs the
   queued entries itself rather than waking the FIFO thread and sleeping
   until it has, which cost two thread hand-offs on every such read; menus
   that read back what they have just written ran at a few percent.

   flush is raised before the lock is taken: the FIFO thread may hold the
   lock while waiting for a vsync swap, and flush makes it swap at once. */
void
voodoo_flush(voodoo_t *voodoo)
{
    voodoo->flush = 1;
    if (voodoo->swap_pending)
        thread_set_event(voodoo->wake_fifo_thread);
    if (!FIFO_EMPTY) {
        thread_wait_mutex(voodoo->fifo_mutex);
        voodoo_fifo_run(voodoo);
        thread_release_mutex(voodoo->fifo_mutex);
    }
    voodoo_wait_for_render_thread_idle(voodoo);
    voodoo->flush = 0;
}

void
voodoo_wake_fifo_threads(voodoo_set_t *set, voodoo_t *voodoo)
{
    voodoo_wake_fifo_thread(voodoo);
    if (SLI_ENABLED && voodoo->type != VOODOO_2 && set->voodoos[0] == voodoo)
        voodoo_wake_fifo_thread(set->voodoos[1]);
}

void
voodoo_wait_for_swap_complete(voodoo_t *voodoo)
{
    voodoo_chip_signal(voodoo); /* a CPU thread waiting on this one stops waiting */
    while (voodoo->swap_pending) {
        thread_wait_mutex(voodoo->swap_mutex);
        if ((voodoo->swap_pending && voodoo->flush) || FIFO_FULL) {
            /*Main thread is waiting for FIFO to empty, so skip vsync wait and just swap*/
            memset(voodoo->dirty_line, 1, sizeof(voodoo->dirty_line));
            voodoo->front_offset = voodoo->params.front_offset;
            voodoo_chip_swap_shown(voodoo);
            voodoo->swap_pending = 0;
            thread_release_mutex(voodoo->swap_mutex);
            break;
        } else
            thread_release_mutex(voodoo->swap_mutex);
        /* The vsync swap and voodoo_flush() both signal this event, so this thread
           resumes at once: a late resume after each swap costs frame rate. Only the
           FIFO thread gets here, as flush is set whenever the CPU thread runs the
           FIFO, so the reset can't clear a wake-up meant for it. Testing after the
           reset means a signal can't be lost; the timeout is only a backstop. */
        thread_reset_event(voodoo->wake_fifo_thread);
        if (voodoo->swap_pending && !voodoo->flush)
            thread_wait_event(voodoo->wake_fifo_thread, 1);
    }
}

/*The bytes of a packet 5 data word that land, as a mask: bits 29:26 of the header disable bytes of the first word and
  bits 25:22 bytes of the last, a set bit keeping the byte unwritten (Voodoo2 spec 11.3.8, Voodoo3 spec 12.1.8)*/
static uint32_t
packet5_kept(uint32_t header, int word, int words)
{
    uint32_t disabled = 0;
    uint32_t kept     = 0;

    if (word == 0)
        disabled |= (header >> 26) & 0xf;
    if (word == words - 1)
        disabled |= (header >> 22) & 0xf;
    for (int byte = 0; byte < 4; byte++) {
        if (!(disabled & (1 << byte)))
            kept |= 0xffu << (8 * byte);
    }
    return kept;
}

/*A packet 5's base address: a 32-bit word, the low two bits dropped (Voodoo3 spec 12.1.8 has it aligned; MAME's
  packet_type_5 takes it so)*/
static uint32_t
packet5_base(uint32_t word)
{
    return word & 0xfffffc;
}

/*One word of a packet 5 into its space (header bits 31:30), the bytes kept alone*/
static void
packet5_write(voodoo_t *voodoo, uint32_t space, uint32_t addr, uint32_t val, uint32_t kept)
{
    switch (space) {
        case 0: /*Linear framebuffer (Banshee)*/
        case 1: /*Planar YUV*/
            for (int tmu = 0; tmu < 2; tmu++) {
                if (voodoo->texture_present[tmu][(addr & voodoo->texture_mask) >> TEX_DIRTY_SHIFT])
                    flush_texture_cache(voodoo, addr & voodoo->texture_mask, tmu);
            }
            if (addr <= voodoo->fb_mask) {
                uint32_t *p = (uint32_t *) &voodoo->fb_mem[addr];

                *p = (*p & ~kept) | (val & kept);
            }
            break;
        case 2: /*Framebuffer: the 3D LFB takes 16-bit halves, a half goes in when both its bytes are kept*/
            if (kept == 0xffffffff)
                voodoo_fb_writel(addr, val, voodoo);
            else {
                if ((kept & 0xffff) == 0xffff)
                    voodoo_fb_writew(addr, val & 0xffff, voodoo);
                if ((kept >> 16) == 0xffff)
                    voodoo_fb_writew(addr + 2, val >> 16, voodoo);
            }
            break;
        default: /*Texture*/
            voodoo_tex_write_kept(voodoo, addr, val, kept);
            break;
    }
}

static uint32_t
cmdfifo_get(voodoo_t *voodoo)
{
    uint32_t val;

    if (!voodoo->fifo_thread_run)
        return 0;

    if (!voodoo->cmdfifo_in_sub) {
        if (voodoo->cmdfifo_depth_rd == voodoo->cmdfifo_depth_wr) {
            voodoo_cmdfifo_tell(voodoo);
            while (voodoo->fifo_thread_run && (voodoo->cmdfifo_depth_rd == voodoo->cmdfifo_depth_wr)) {
                /* The CPU thread must be able to drain the FIFO while this
                   waits for it to write the rest of the packet. */
                ATOMIC_STORE(voodoo->cmdfifo_waiting[0], 1);
                voodoo_chip_signal(voodoo);
                thread_release_mutex(voodoo->fifo_mutex);
                thread_wait_event(voodoo->wake_fifo_thread, -1);
                thread_reset_event(voodoo->wake_fifo_thread);
                thread_wait_mutex(voodoo->fifo_mutex);
            }
            ATOMIC_STORE(voodoo->cmdfifo_waiting[0], 0);
        }

        /* During card teardown, stop consuming an unpublished CMDFIFO tail. */
        if (!voodoo->fifo_thread_run && (voodoo->cmdfifo_depth_rd >= voodoo->cmdfifo_depth_wr))
            return 0;
    }

    if (voodoo->cmdfifo_in_agp)
        val = mem_readl_phys(voodoo->cmdfifo_rp);
    else
        val = *(uint32_t *) &voodoo->fb_mem[voodoo->cmdfifo_rp & voodoo->fb_mask];

    if (!voodoo->cmdfifo_in_sub) {
        voodoo->cmdfifo_depth_rd++;
        ATOMIC_INC(voodoo->cmdfifo_fetched[0]);
    }
    voodoo->cmdfifo_rp += 4;
    voodoo->cmdfifo_untold[0]++;

    //        voodoo_fifo_log("  CMDFIFO get %08x\n", val);
    return val;
}

static inline float
cmdfifo_get_f(voodoo_t *voodoo)
{
    union {
        uint32_t i;
        float    f;
    } tempif;

    tempif.i = cmdfifo_get(voodoo);
    return tempif.f;
}

static uint32_t
cmdfifo_get_2(voodoo_t *voodoo)
{
    uint32_t val;

    if (!voodoo->fifo_thread_run)
        return 0;

    if (!voodoo->cmdfifo_in_sub_2) {
        if (voodoo->cmdfifo_depth_rd_2 == voodoo->cmdfifo_depth_wr_2) {
            voodoo_cmdfifo_tell(voodoo);
            while (voodoo->fifo_thread_run && (voodoo->cmdfifo_depth_rd_2 == voodoo->cmdfifo_depth_wr_2)) {
                /* The CPU thread must be able to drain the FIFO while this
                   waits for it to write the rest of the packet. */
                ATOMIC_STORE(voodoo->cmdfifo_waiting[1], 1);
                voodoo_chip_signal(voodoo);
                thread_release_mutex(voodoo->fifo_mutex);
                thread_wait_event(voodoo->wake_fifo_thread, -1);
                thread_reset_event(voodoo->wake_fifo_thread);
                thread_wait_mutex(voodoo->fifo_mutex);
            }
            ATOMIC_STORE(voodoo->cmdfifo_waiting[1], 0);
        }

        /* During card teardown, stop consuming an unpublished CMDFIFO tail. */
        if (!voodoo->fifo_thread_run && (voodoo->cmdfifo_depth_rd_2 >= voodoo->cmdfifo_depth_wr_2))
            return 0;
    }

    if (voodoo->cmdfifo_in_agp_2)
        val = mem_readl_phys(voodoo->cmdfifo_rp_2);
    else
        val = *(uint32_t *) &voodoo->fb_mem[voodoo->cmdfifo_rp_2 & voodoo->fb_mask];

    if (!voodoo->cmdfifo_in_sub_2) {
        voodoo->cmdfifo_depth_rd_2++;
        ATOMIC_INC(voodoo->cmdfifo_fetched[1]);
    }
    voodoo->cmdfifo_rp_2 += 4;
    voodoo->cmdfifo_untold[1]++;

    //        voodoo_fifo_log("  CMDFIFO get %08x\n", val);
    return val;
}

static inline float
cmdfifo_get_f_2(voodoo_t *voodoo)
{
    union {
        uint32_t i;
        float    f;
    } tempif;

    tempif.i = cmdfifo_get_2(voodoo);
    return tempif.f;
}

enum {
    CMDFIFO3_PC_MASK_RGB   = (1 << 10),
    CMDFIFO3_PC_MASK_ALPHA = (1 << 11),
    CMDFIFO3_PC_MASK_Z     = (1 << 12),
    CMDFIFO3_PC_MASK_Wb    = (1 << 13),
    CMDFIFO3_PC_MASK_W0    = (1 << 14),
    CMDFIFO3_PC_MASK_S0_T0 = (1 << 15),
    CMDFIFO3_PC_MASK_W1    = (1 << 16),
    CMDFIFO3_PC_MASK_S1_T1 = (1 << 17),

    CMDFIFO3_PC = (1 << 28)
};

void
voodoo_fifo_thread(void *param)
{
    voodoo_t *voodoo = (voodoo_t *) param;

    while (voodoo->fifo_thread_run) {
        thread_set_event(voodoo->fifo_not_full_event);
        thread_wait_event(voodoo->wake_fifo_thread, -1);
        thread_reset_event(voodoo->wake_fifo_thread);
        voodoo->voodoo_busy = 1;
        thread_wait_mutex(voodoo->fifo_mutex);
        voodoo_fifo_run(voodoo);
        while (voodoo->fifo_thread_run && voodoo_cmdfifo_has_work(voodoo, 0)) {
            uint64_t start_time = plat_timer_read();
            uint64_t end_time;
            uint32_t header = cmdfifo_get(voodoo);
            uint32_t addr;
            uint32_t mask;
            int      smode;
            int      num;
            int      num_verticies;
            int      v_num;

#if 0
            voodoo_fifo_log(" CMDFIFO header %08x at %08x\n", header, voodoo->cmdfifo_rp);
#endif

            voodoo->cmd_status &= ~7;
            voodoo->cmd_status |= (header & 7);
            voodoo->cmd_status |= (1 << 11);
            switch (header & 7) {
                case 0:
#if 0
                    voodoo_fifo_log("CMDFIFO0\n");
#endif
                    voodoo->cmd_status = (voodoo->cmd_status & 0xffff8fff) | (((header >> 3) & 7) << 12);
                    switch ((header >> 3) & 7) {
                        case 0: /*NOP*/
                            break;

                        case 1: /*JSR*/
#if 0
                            voodoo_fifo_log("JSR %08x\n", (header >> 4) & 0xfffffc);
#endif
                            voodoo->cmdfifo_ret_addr = voodoo->cmdfifo_rp;
                            voodoo->cmdfifo_rp       = (header >> 4) & 0xfffffc;
                            voodoo->cmdfifo_in_sub   = 1;
                            break;

                        case 2: /*RET*/
                            voodoo->cmdfifo_rp     = voodoo->cmdfifo_ret_addr;
                            voodoo->cmdfifo_in_sub = 0;
                            break;

                        case 3: /*JMP local frame buffer*/
                            voodoo->cmdfifo_rp     = (header >> 4) & 0xfffffc;
                            voodoo->cmdfifo_in_agp = 0;
#if 0
                            voodoo_fifo_log("JMP LFB to %08x %04x\n", voodoo->cmdfifo_rp, header);
#endif
                            break;

                        case 4: /*JMP AGP*/
                            if (UNLIKELY(voodoo->type < VOODOO_BANSHEE)) {
                                voodoo_fifo_log("CMDFIFO0: Not Banshee %08x\n", header);
                                break;
                            }

                            voodoo->cmdfifo_rp     = ((header >> 4) & 0x1fffffc) | (cmdfifo_get(voodoo) << 25);
                            voodoo->cmdfifo_in_agp = 1;
#if 0
                            voodoo_fifo_log("JMP AGP to %08x %04x\n", voodoo->cmdfifo_rp, header);
#endif
                            break;

                        default:
                            voodoo_fifo_log("Bad CMDFIFO0 %08x\n", header);
                    }
                    voodoo->cmd_status = (voodoo->cmd_status & ~(1 << 27)) | (voodoo->cmdfifo_in_sub << 27);
                    break;

                case 1:
                    num  = header >> 16;
                    addr = (header & 0x7ff8) >> 1;
#if 0
                    voodoo_fifo_log("CMDFIFO1 addr=%08x\n",addr);
#endif
                    while (num--) {
                        uint32_t val = cmdfifo_get(voodoo);
                        if ((addr & (1 << 13)) && voodoo->type >= VOODOO_BANSHEE) {
#if 0
                            if (voodoo->type != VOODOO_BANSHEE)
                                fatal("CMDFIFO1: Not Banshee\n");
#endif

#if 0
                            voodoo_fifo_log("CMDFIFO1: write %08x %08x\n", addr, val);
#endif
                            voodoo_2d_reg_writel(voodoo, addr, val);
                        } else {
                            voodoo_cmdfifo_reg_writel(voodoo, addr, val);
                        }

                        if (header & (1 << 15))
                            addr += 4;
                    }
                    break;

                case 2:
                    if (voodoo->type < VOODOO_2) {
                        voodoo_fifo_log("CMDFIFO2: Not Voodoo 2\n");
                        break;
                    }
                    mask = (header >> 3);
                    addr = (voodoo->type >= VOODOO_BANSHEE) ? 8 : SST_bltSrcBaseAddr;
                    while (mask) {
                        if (mask & 1) {
                            uint32_t val = cmdfifo_get(voodoo);

                            if (voodoo->type >= VOODOO_BANSHEE)
                                voodoo_2d_reg_writel(voodoo, addr, val);
                            else
                                voodoo_cmdfifo_reg_writel(voodoo, addr, val);
                        }

                        addr += 4;
                        mask >>= 1;
                    }
                    break;

                case 3:
                    num   = (header >> 29) & 7;
                    mask  = header; //(header >> 10) & 0xff;
                    smode = (header >> 22) & 0xf;
                    voodoo_cmdfifo_reg_writel(voodoo, SST_sSetupMode, ((header >> 10) & 0xff) | (smode << 16));
                    num_verticies = (header >> 6) & 0xf;
                    v_num         = 0;
                    if (((header >> 3) & 7) == 2)
                        v_num = 1;
#if 0
                    voodoo_fifo_log("CMDFIFO3: num=%i verts=%i mask=%02x\n", num, num_verticies, (header >> 10) & 0xff);
                    voodoo_fifo_log("CMDFIFO3 %02x %i\n", (header >> 10), (header >> 3) & 7);
#endif

                    while (num_verticies--) {
                        voodoo->verts[3].sVx = cmdfifo_get_f(voodoo);
                        voodoo->verts[3].sVy = cmdfifo_get_f(voodoo);
                        /* Packed alpha-only vertices still carry one ARGB word. */
                        if ((mask & CMDFIFO3_PC_MASK_RGB) ||
                            ((header & CMDFIFO3_PC) && (mask & CMDFIFO3_PC_MASK_ALPHA))) {
                            if (header & CMDFIFO3_PC) {
                                uint32_t val            = cmdfifo_get(voodoo);
                                voodoo->verts[3].sBlue  = (float) (val & 0xff);
                                voodoo->verts[3].sGreen = (float) ((val >> 8) & 0xff);
                                voodoo->verts[3].sRed   = (float) ((val >> 16) & 0xff);
                                voodoo->verts[3].sAlpha = (float) ((val >> 24) & 0xff);
                            } else {
                                voodoo->verts[3].sRed   = cmdfifo_get_f(voodoo);
                                voodoo->verts[3].sGreen = cmdfifo_get_f(voodoo);
                                voodoo->verts[3].sBlue  = cmdfifo_get_f(voodoo);
                            }
                        }
                        if ((mask & CMDFIFO3_PC_MASK_ALPHA) && !(header & CMDFIFO3_PC))
                            voodoo->verts[3].sAlpha = cmdfifo_get_f(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_Z)
                            voodoo->verts[3].sVz = cmdfifo_get_f(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_Wb)
                            voodoo->verts[3].sWb = cmdfifo_get_f(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_W0)
                            voodoo->verts[3].sW0 = cmdfifo_get_f(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_S0_T0) {
                            voodoo->verts[3].sS0 = cmdfifo_get_f(voodoo);
                            voodoo->verts[3].sT0 = cmdfifo_get_f(voodoo);
                        }
                        if (mask & CMDFIFO3_PC_MASK_W1)
                            voodoo->verts[3].sW1 = cmdfifo_get_f(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_S1_T1) {
                            voodoo->verts[3].sS1 = cmdfifo_get_f(voodoo);
                            voodoo->verts[3].sT1 = cmdfifo_get_f(voodoo);
                        }
                        if (v_num)
                            voodoo_cmdfifo_reg_writel(voodoo, SST_sDrawTriCMD, 0);
                        else
                            voodoo_cmdfifo_reg_writel(voodoo, SST_sBeginTriCMD, 0);
                        v_num++;
                        if (v_num == 3 && ((header >> 3) & 7) == 0)
                            v_num = 0;
                    }
                    while (num--)
                        cmdfifo_get(voodoo);
                    break;

                case 4:
                    num  = (header >> 29) & 7;
                    mask = (header >> 15) & 0x3fff;
                    addr = (header & 0x7ff8) >> 1;
#if 0
                    voodoo_fifo_log("CMDFIFO4 addr=%08x\n",addr);
#endif
                    while (mask) {
                        if (mask & 1) {
                            uint32_t val = cmdfifo_get(voodoo);

                            if ((addr & (1 << 13)) && voodoo->type >= VOODOO_BANSHEE) {
                                if (voodoo->type < VOODOO_BANSHEE)
                                    fatal("CMDFIFO1: Not Banshee\n");
#if 0
                                voodoo_fifo_log("CMDFIFO1: write %08x %08x\n", addr, val);
#endif

                                voodoo_2d_reg_writel(voodoo, addr, val);
                            } else {
                                voodoo_cmdfifo_reg_writel(voodoo, addr, val);
                            }
                        }

                        addr += 4;
                        mask >>= 1;
                    }
                    while (num--)
                        cmdfifo_get(voodoo);
                    break;

                case 5:
                    num  = (header >> 3) & 0x7ffff;
                    addr = packet5_base(cmdfifo_get(voodoo));
                    if (!num)
                        num = 1;
                    for (int word = 0; word < num; word++, addr += 4)
                        packet5_write(voodoo, header >> 30, addr, cmdfifo_get(voodoo), packet5_kept(header, word, num));
                    break;

                case 6:
                    if (UNLIKELY(voodoo->type < VOODOO_BANSHEE)) {
                        voodoo_fifo_log("CMDFIFO6: Not Banshee %08x %08x\n", header, voodoo->cmdfifo_rp);
                    } else {
                        /* The header holds size and space. Four payload words follow. */
                        uint32_t val = header;
                        banshee_cmd_write(voodoo->priv, 0x00, val >> 5);            /* agpReqSize */
                        banshee_cmd_write(voodoo->priv, 0x04, cmdfifo_get(voodoo)); /* agpHostAddressLow */
                        banshee_cmd_write(voodoo->priv, 0x08, cmdfifo_get(voodoo)); /* agpHostAddressHigh */
                        banshee_cmd_write(voodoo->priv, 0x0c, cmdfifo_get(voodoo)); /* agpGraphicsAddress */
                        banshee_cmd_write(voodoo->priv, 0x10, cmdfifo_get(voodoo)); /* agpGraphicsStride */
                        banshee_cmd_write(voodoo->priv, 0x14, (val & 0x18) | 0x00); /* agpMoveCMD - start transfer */
#if 0
                        voodoo_fifo_log("CMDFIFO6 addr=%08x num=%i\n", addr, banshee->agpReqSize);
#endif
                    }
                    break;

                default:
                    voodoo_fifo_log("Bad CMDFIFO packet %08x %08x\n", header, voodoo->cmdfifo_rp);
            }
            voodoo_2d_flush(voodoo); /* a packet's host blit rows, ahead of the next packet */
            voodoo_chip_publish(voodoo);

            end_time = plat_timer_read();
            voodoo->time += end_time - start_time;
        }

        while (voodoo->fifo_thread_run && voodoo_cmdfifo_has_work(voodoo, 1)) {
            uint64_t start_time = plat_timer_read();
            uint64_t end_time;
            uint32_t header = cmdfifo_get_2(voodoo);
            uint32_t addr;
            uint32_t mask;
            int      smode;
            int      num;
            int      num_verticies;
            int      v_num;

#if 0
            voodoo_fifo_log(" CMDFIFO header %08x at %08x\n", header, voodoo->cmdfifo_rp);
#endif

            voodoo->cmd_status_2 &= ~7;
            voodoo->cmd_status_2 |= (header & 7);
            voodoo->cmd_status_2 |= (1 << 11);
            switch (header & 7) {
                case 0:
#if 0
                    voodoo_fifo_log("CMDFIFO0\n");
#endif
                    voodoo->cmd_status_2 = (voodoo->cmd_status_2 & 0xffff8fff) | (((header >> 3) & 7) << 12);
                    switch ((header >> 3) & 7) {
                        case 0: /*NOP*/
                            break;

                        case 1: /*JSR*/
#if 0
                            voodoo_fifo_log("JSR %08x\n", (header >> 4) & 0xfffffc);
#endif
                            voodoo->cmdfifo_ret_addr_2 = voodoo->cmdfifo_rp_2;
                            voodoo->cmdfifo_rp_2       = (header >> 4) & 0xfffffc;
                            voodoo->cmdfifo_in_sub_2   = 1;
                            break;

                        case 2: /*RET*/
                            voodoo->cmdfifo_rp_2     = voodoo->cmdfifo_ret_addr_2;
                            voodoo->cmdfifo_in_sub_2 = 0;
                            break;

                        case 3: /*JMP local frame buffer*/
                            voodoo->cmdfifo_rp_2     = (header >> 4) & 0xfffffc;
                            voodoo->cmdfifo_in_agp_2 = 0;
#if 0
                            voodoo_fifo_log("JMP LFB to %08x %04x\n", voodoo->cmdfifo_rp_2, header);
#endif
                            break;

                        case 4: /*JMP AGP*/
                            if (UNLIKELY(voodoo->type < VOODOO_BANSHEE)) {
                                voodoo_fifo_log("CMDFIFO0: Not Banshee %08x\n", header);
                                break;
                            }

                            voodoo->cmdfifo_rp_2     = ((header >> 4) & 0x1fffffc) | (cmdfifo_get_2(voodoo) << 25);
                            voodoo->cmdfifo_in_agp_2 = 1;
#if 0
                            voodoo_fifo_log("JMP AGP to %08x %04x\n", voodoo->cmdfifo_rp_2, header);
#endif
                            break;

                        default:
                            voodoo_fifo_log("Bad CMDFIFO0 %08x\n", header);
                    }
                    voodoo->cmd_status_2 = (voodoo->cmd_status_2 & ~(1 << 27)) | (voodoo->cmdfifo_in_sub_2 << 27);
                    break;

                case 1:
                    num  = header >> 16;
                    addr = (header & 0x7ff8) >> 1;
#if 0
                    voodoo_fifo_log("CMDFIFO1 addr=%08x\n",addr);
#endif
                    while (num--) {
                        uint32_t val = cmdfifo_get_2(voodoo);
                        if ((addr & (1 << 13)) && voodoo->type >= VOODOO_BANSHEE) {
#if 0
                            if (voodoo->type != VOODOO_BANSHEE)
                                fatal("CMDFIFO1: Not Banshee\n");
#endif

#if 0
                            voodoo_fifo_log("CMDFIFO1: write %08x %08x\n", addr, val);
#endif
                            voodoo_2d_reg_writel(voodoo, addr, val);
                        } else {
                            voodoo_cmdfifo_reg_writel(voodoo, addr, val);
                        }

                        if (header & (1 << 15))
                            addr += 4;
                    }
                    break;

                case 2:
                    if (voodoo->type < VOODOO_2) {
                        voodoo_fifo_log("CMDFIFO2: Not Voodoo 2\n");
                        break;
                    }
                    mask = (header >> 3);
                    addr = 8;
                    while (mask) {
                        if (mask & 1) {
                            uint32_t val = cmdfifo_get_2(voodoo);

                            voodoo_2d_reg_writel(voodoo, addr, val);
                        }

                        addr += 4;
                        mask >>= 1;
                    }
                    break;

                case 3:
                    num   = (header >> 29) & 7;
                    mask  = header; //(header >> 10) & 0xff;
                    smode = (header >> 22) & 0xf;
                    voodoo_cmdfifo_reg_writel(voodoo, SST_sSetupMode, ((header >> 10) & 0xff) | (smode << 16));
                    num_verticies = (header >> 6) & 0xf;
                    v_num         = 0;
                    if (((header >> 3) & 7) == 2)
                        v_num = 1;
#if 0
                    voodoo_fifo_log("CMDFIFO3: num=%i verts=%i mask=%02x\n", num, num_verticies, (header >> 10) & 0xff);
                    voodoo_fifo_log("CMDFIFO3 %02x %i\n", (header >> 10), (header >> 3) & 7);
#endif

                    while (num_verticies--) {
                        voodoo->verts[3].sVx = cmdfifo_get_f_2(voodoo);
                        voodoo->verts[3].sVy = cmdfifo_get_f_2(voodoo);
                        if ((mask & CMDFIFO3_PC_MASK_RGB) ||
                            ((header & CMDFIFO3_PC) && (mask & CMDFIFO3_PC_MASK_ALPHA))) {
                            if (header & CMDFIFO3_PC) {
                                uint32_t val            = cmdfifo_get_2(voodoo);
                                voodoo->verts[3].sBlue  = (float) (val & 0xff);
                                voodoo->verts[3].sGreen = (float) ((val >> 8) & 0xff);
                                voodoo->verts[3].sRed   = (float) ((val >> 16) & 0xff);
                                voodoo->verts[3].sAlpha = (float) ((val >> 24) & 0xff);
                            } else {
                                voodoo->verts[3].sRed   = cmdfifo_get_f_2(voodoo);
                                voodoo->verts[3].sGreen = cmdfifo_get_f_2(voodoo);
                                voodoo->verts[3].sBlue  = cmdfifo_get_f_2(voodoo);
                            }
                        }
                        if ((mask & CMDFIFO3_PC_MASK_ALPHA) && !(header & CMDFIFO3_PC))
                            voodoo->verts[3].sAlpha = cmdfifo_get_f_2(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_Z)
                            voodoo->verts[3].sVz = cmdfifo_get_f_2(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_Wb)
                            voodoo->verts[3].sWb = cmdfifo_get_f_2(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_W0)
                            voodoo->verts[3].sW0 = cmdfifo_get_f_2(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_S0_T0) {
                            voodoo->verts[3].sS0 = cmdfifo_get_f_2(voodoo);
                            voodoo->verts[3].sT0 = cmdfifo_get_f_2(voodoo);
                        }
                        if (mask & CMDFIFO3_PC_MASK_W1)
                            voodoo->verts[3].sW1 = cmdfifo_get_f_2(voodoo);
                        if (mask & CMDFIFO3_PC_MASK_S1_T1) {
                            voodoo->verts[3].sS1 = cmdfifo_get_f_2(voodoo);
                            voodoo->verts[3].sT1 = cmdfifo_get_f_2(voodoo);
                        }
                        if (v_num)
                            voodoo_cmdfifo_reg_writel(voodoo, SST_sDrawTriCMD, 0);
                        else
                            voodoo_cmdfifo_reg_writel(voodoo, SST_sBeginTriCMD, 0);
                        v_num++;
                        if (v_num == 3 && ((header >> 3) & 7) == 0)
                            v_num = 0;
                    }
                    while (num--)
                        cmdfifo_get_2(voodoo);
                    break;

                case 4:
                    num  = (header >> 29) & 7;
                    mask = (header >> 15) & 0x3fff;
                    addr = (header & 0x7ff8) >> 1;
#if 0
                    voodoo_fifo_log("CMDFIFO4 addr=%08x\n",addr);
#endif
                    while (mask) {
                        if (mask & 1) {
                            uint32_t val = cmdfifo_get_2(voodoo);

                            if ((addr & (1 << 13)) && voodoo->type >= VOODOO_BANSHEE) {
                                if (voodoo->type < VOODOO_BANSHEE)
                                    fatal("CMDFIFO1: Not Banshee\n");
#if 0
                                voodoo_fifo_log("CMDFIFO1: write %08x %08x\n", addr, val);
#endif

                                voodoo_2d_reg_writel(voodoo, addr, val);
                            } else {
                                voodoo_cmdfifo_reg_writel(voodoo, addr, val);
                            }
                        }

                        addr += 4;
                        mask >>= 1;
                    }
                    while (num--)
                        cmdfifo_get_2(voodoo);
                    break;

                case 5:
                    num  = (header >> 3) & 0x7ffff;
                    addr = packet5_base(cmdfifo_get_2(voodoo));
                    if (!num)
                        num = 1;
                    for (int word = 0; word < num; word++, addr += 4)
                        packet5_write(voodoo, header >> 30, addr, cmdfifo_get_2(voodoo), packet5_kept(header, word, num));
                    break;

                case 6:
                    if (UNLIKELY(voodoo->type < VOODOO_BANSHEE)) {
                        voodoo_fifo_log("CMDFIFO6: Not Banshee %08x %08x\n", header, voodoo->cmdfifo_rp);
                    } else {
                        uint32_t val = header;
                        banshee_cmd_write(voodoo->priv, 0x00, val >> 5);              /* agpReqSize */
                        banshee_cmd_write(voodoo->priv, 0x04, cmdfifo_get_2(voodoo)); /* agpHostAddressLow */
                        banshee_cmd_write(voodoo->priv, 0x08, cmdfifo_get_2(voodoo)); /* agpHostAddressHigh */
                        banshee_cmd_write(voodoo->priv, 0x0c, cmdfifo_get_2(voodoo)); /* agpGraphicsAddress */
                        banshee_cmd_write(voodoo->priv, 0x10, cmdfifo_get_2(voodoo)); /* agpGraphicsStride */
                        banshee_cmd_write(voodoo->priv, 0x14, (val & 0x18) | 0x20);   /* agpMoveCMD - start transfer */
#if 0
                        voodoo_fifo_log("CMDFIFO6 addr=%08x num=%i\n", addr, banshee->agpReqSize);
#endif
                    }
                    break;

                default:
                    voodoo_fifo_log("Bad CMDFIFO packet %08x %08x\n", header, voodoo->cmdfifo_rp);
            }
            voodoo_2d_flush(voodoo); /* a packet's host blit rows, ahead of the next packet */
            voodoo_chip_publish(voodoo);

            end_time = plat_timer_read();
            voodoo->time += end_time - start_time;
        }

        thread_release_mutex(voodoo->fifo_mutex);
        voodoo->voodoo_busy = 0;
        voodoo_chip_signal(voodoo);
    }
}
