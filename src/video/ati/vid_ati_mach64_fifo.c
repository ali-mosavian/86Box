/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 command FIFO: the engine register writes queued to the FIFO
 *          thread, and the waits for room and for idle.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 */

#include "vid_ati_mach64.h"

/* Wakes the FIFO thread once: a guest polling GUI_STAT calls this between
   every two reads. The thread clears the flag before it looks at the FIFO,
   so an entry it might miss sets the event again. */
__inline void
mach64_wake_fifo_thread(mach64_t *mach64)
{
    if (!atomic_exchange(&mach64->fifo_wake_pending, 1))
        thread_set_event(mach64->wake_fifo_thread); /*Wake up FIFO thread if moving from idle*/
}

/* Runs the oldest FIFO entry. The caller holds fifo_mutex, so the entries
   run one at a time and in order, whichever thread runs them; the read
   index moves only after the entry is done, so an empty FIFO means every
   write has reached the engine. */
static void
mach64_fifo_run_one(mach64_t *mach64)
{
    uint64_t      start_time = plat_timer_read();
    fifo_entry_t *fifo       = &mach64->fifo[mach64->fifo_read_idx & FIFO_MASK];
    uint32_t      val        = fifo->val;
    uint32_t      addr       = fifo->addr_type & FIFO_ADDR;
    uint32_t      type       = fifo->addr_type & FIFO_TYPE;

    /* The 3D engine's registers, the setup engine's among them, are taken
       here in turn with the 2D ones: a triangle is drawn by whichever thread
       runs the write that starts it. */
    if (mach64->gt3d && (addr & FIFO_ADDR_SETUP))
        mach64_3d_setup_write(mach64, (addr & 0x3fc) >> 2, val);
    else if (addr & FIFO_ADDR_IDCT_BM)
        mach64_idct_bm_write(mach64, addr & 0x3fc, val);
    else if (addr & FIFO_ADDR_IDCT)
        mach64_idct_write(mach64, addr & 0x3fc, val);
    else if (addr & FIFO_ADDR_IDCT_END)
        mach64_idct_end_block(mach64);
    else if (!mach64->gt3d || (type == FIFO_INVALID) || !mach64_3d_write(mach64, addr, val, type)) {
        if (type != FIFO_INVALID)
            mach64_accel_host_data_cut(mach64, addr);
        switch (type) {
            case FIFO_WRITE_BYTE:
                mach64_accel_write_fifo(mach64, addr, val);
                break;
            case FIFO_WRITE_WORD:
                mach64_accel_write_fifo_w(mach64, addr, val);
                break;
            case FIFO_WRITE_DWORD:
                mach64_accel_write_fifo_l(mach64, addr, val);
                break;
            default:
                break;
        }
    }

    fifo->addr_type = FIFO_INVALID;
    mach64->fifo_read_idx++;

    mach64->blitter_time += plat_timer_read() - start_time;
}

/* A short wait in a spin loop. */
static inline void
mach64_pause(void)
{
#if defined(__i386__) || defined(__x86_64__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

/*
 * Waits until the engine thread has run FIFO entry idx, or the FIFO has
 * emptied under it, running nothing itself: the CPU needs only that entry
 * done, and the engine thread goes on with those after it while the CPU
 * runs again.
 */
void
mach64_wait_fifo_entry(mach64_t *mach64, int idx)
{
    while (!FIFO_EMPTY && ((int) ((unsigned) mach64->fifo_read_idx - (unsigned) idx) <= 0)) {
        mach64_wake_fifo_thread(mach64);
        mach64_pause();
    }
}

/* The emulated CPU needs the engine to have taken every queued write (a
   register read, a reset, a full queue): it runs them itself rather than
   waking the FIFO thread and sleeping until it has. A sleep is a whole
   host timer tick on Windows, and on ISA every byte of an engine register
   read came here, so M64DIAG's register tests ran at a few percent. */
void
mach64_wait_fifo_idle(mach64_t *mach64)
{
    if (!FIFO_EMPTY) {
        thread_wait_mutex(mach64->fifo_mutex);
        while (!FIFO_EMPTY)
            mach64_fifo_run_one(mach64);
        thread_release_mutex(mach64->fifo_mutex);
    }
    mach64_vram_idle(mach64);
}

void
mach64_fifo_thread(void *param)
{
    mach64_t *mach64 = (mach64_t *) param;

    while (mach64->thread_run) {
        thread_wait_event(mach64->wake_fifo_thread, -1);
        thread_reset_event(mach64->wake_fifo_thread);
        atomic_store(&mach64->fifo_wake_pending, 0);
        mach64->blitter_busy = 1;
        while (!FIFO_EMPTY) {
            thread_wait_mutex(mach64->fifo_mutex);
            if (!FIFO_EMPTY)
                mach64_fifo_run_one(mach64);
            thread_release_mutex(mach64->fifo_mutex);
        }
        mach64->blitter_busy = 0;
    }
}

static void
mach64_queue_fifo(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    fifo_entry_t *fifo = &mach64->fifo[mach64->fifo_write_idx & FIFO_MASK];
    int limit = 0;

    /*FIXME: I know it's a hack, but the way the threading is done causes some desyncs in the FIFO queue on some stuff
      (particularly accelerated 24bpp using Calculator on NT 3.x), so, until a proper solution is found, slow down only on
      initialization of the bitblt engine when the FIFO entries are more than 16.*/
    switch (type) {
        case FIFO_WRITE_BYTE:
            switch (addr & 0x3ff) {
                case 0x11b:
                    limit = 1;
                    break;
                default:
                    break;
            }
            break;
        case FIFO_WRITE_WORD:
            switch (addr & 0x3fe) {
                case 0x11a:
                    limit = 1;
                    break;
                default:
                    break;
            }
            break;
        case FIFO_WRITE_DWORD:
            switch (addr & 0x3fc) {
                case 0x118:
                    limit = 1;
                    break;
                default:
                    break;
            }
            break;
        default:
            break;
    }

    /* Room in the ring, and the 16 entries above: the caller runs what is
       queued itself, as mach64_wait_fifo_idle does. */
    if ((limit && (FIFO_ENTRIES >= 16)) || FIFO_FULL)
        mach64_wait_fifo_idle(mach64);

    fifo->val       = val;
    fifo->addr_type = (addr & FIFO_ADDR) | type;

    mach64->fifo_write_idx++;

    if (FIFO_ENTRIES > 0xe000)
        mach64_wake_fifo_thread(mach64);
    if (FIFO_ENTRIES > 0xe000 || FIFO_ENTRIES < 8)
        mach64_wake_fifo_thread(mach64);
}

/*
 * A register write to the draw engine, through the FIFO: the 2D and 3D
 * registers alike, and with FIFO_ADDR_SETUP a dword of the Rage Pro's setup
 * engine. The Rage Pro's bus master settings are followed here, ahead of
 * the FIFO, and a GUI master operation starts here
 * (mach64_ragepro_gui_write). The timing model sees each write as an entry
 * of the chip's own FIFO.
 */
void
mach64_queue(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    int idx;

    if (!mach64->timing) {
        if (!mach64_has_busmaster(mach64) || (addr & FIFO_ADDR_BLK1) || !mach64_ragepro_gui_write(mach64, addr, val, type))
            mach64_queue_fifo(mach64, addr, val, type);
        return;
    }

    mach64_timing_before_write(mach64);
    if (mach64_has_busmaster(mach64) && !(addr & FIFO_ADDR_BLK1) && mach64_ragepro_gui_write(mach64, addr, val, type)) {
        mach64_timing_after_write(mach64, 0, 0);
        return;
    }
    /* The engine adds the operation's cost to this entry when it runs it. */
    idx = mach64->fifo_write_idx;
    mach64_timing_entry(mach64, idx);
    mach64_queue_fifo(mach64, addr, val, type);
    mach64_timing_after_write(mach64, 1, idx);
}
