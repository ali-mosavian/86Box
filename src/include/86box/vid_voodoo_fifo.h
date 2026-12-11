/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Voodoo Graphics, 2, Banshee, 3 emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          leilei
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#ifndef VIDEO_VOODOO_FIFO_H
#define VIDEO_VOODOO_FIFO_H

void voodoo_wake_fifo_thread(voodoo_t *voodoo);
void voodoo_wake_fifo_thread_now(voodoo_t *voodoo);
void voodoo_wake_timer(void *priv);
void voodoo_queue_command(voodoo_t *voodoo, uint32_t addr_type, uint32_t val);
void voodoo_flush(voodoo_t *voodoo);
void voodoo_wake_fifo_threads(voodoo_set_t *set, voodoo_t *voodoo);
void voodoo_wait_for_swap_complete(voodoo_t *voodoo);
void voodoo_fifo_thread(void *param);

void     voodoo_chip_set_clock(voodoo_t *voodoo, uint32_t hz);
void     voodoo_chip_time_init(voodoo_t *voodoo);
void     voodoo_chip_time_close(voodoo_t *voodoo);
void     voodoo_chip_publish(voodoo_t *voodoo);
void     voodoo_chip_swap(voodoo_t *voodoo, int vsync, int interval);
void     voodoo_cmdfifo_publish(voodoo_t *voodoo, int f, uint32_t words);
void     voodoo_cmdfifo_set_depth(voodoo_t *voodoo, int f, uint32_t depth);
void     voodoo_chip_time(voodoo_t *voodoo);
int      voodoo_chip_retrace(voodoo_t *voodoo);
uint32_t voodoo_chip_fifo_entries(const voodoo_t *voodoo);
uint32_t voodoo_chip_swaps_pending(const voodoo_t *voodoo);
uint32_t voodoo_chip_cmdfifo_taken(const voodoo_t *voodoo, int f);
uint32_t voodoo_chip_cmdfifo_rdptr(const voodoo_t *voodoo, int f);
void     voodoo_chip_cmdfifo_set_rdptr(voodoo_t *voodoo, int f, uint32_t rdptr);
int      voodoo_chip_busy(voodoo_t *voodoo);
int      voodoo_chip_swap_ready(const voodoo_t *voodoo);
void     voodoo_chip_swaps_reset(voodoo_t *voodoo);

/* The command under way runs for clocks more on the engine, in chip time. */
static inline void
voodoo_chip_charge(voodoo_t *voodoo, uint32_t clocks)
{
    if (voodoo->chip_timing)
        voodoo_timing_charge(&voodoo->timing, clocks);
}

/* The display shows a swapped buffer; the next swap's interval counts from here. */
static inline void
voodoo_chip_swap_shown(voodoo_t *voodoo)
{
    voodoo->swaps_shown++;
    voodoo->retraces = 0;
}

#endif /*VIDEO_VOODOO_FIFO_H*/
