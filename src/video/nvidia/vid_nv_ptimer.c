/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 timer (PTIMER).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/timer.h>
#include <86box/video.h>
#include "cpu.h"
#include "vid_nv.h"

static double
nv4_ptimer_frequency(const nv_t *d)
{
    if (!d->ptimer_div)
        return 0.0;
    const double clock = d->chip->ptimer_memory_clock ? nv_pramdac_memory_clock(d) : nv_pramdac_core_clock(d);
    return clock * d->ptimer_mul / d->ptimer_div;
}

/* Whether PTIMER counts and interrupts, as PMC_ENABLE gates it. */
static int
nv4_ptimer_running(const nv_t *d)
{
    return d->chip->ptimer_ungated || nv_pmc_enabled(d, NV4_PTIMER_ENABLE);
}

static uint32_t
nv4_ptimer_alarm_ticks(const nv_t *d)
{
    // Matching the current tick schedules the next match after one low-word wrap.
    const uint32_t distance = (d->ptimer_alarm >> 5) - (uint32_t) d->ptimer_ticks;
    return ((distance - 1) & NV4_PTIMER_LOW_MASK) + 1;
}

void
nv_ptimer_update(nv_t *d)
{
    const uint64_t now = tsc;
    if (now > d->ptimer_tsc) {
        const double   elapsed     = (double) (now - d->ptimer_tsc) / cpuclock;
        const double   accumulated = d->ptimer_fraction + elapsed * nv4_ptimer_frequency(d);
        const uint64_t whole_ticks = (uint64_t) accumulated;
        if (nv4_ptimer_running(d) && !d->ptimer_intr && whole_ticks >= nv4_ptimer_alarm_ticks(d)) {
            d->ptimer_intr = 1;
            nv_pmc_update_irq(d);
        }
        d->ptimer_ticks    = (d->ptimer_ticks + whole_ticks) & NV4_PTIMER_MASK;
        d->ptimer_fraction = accumulated - whole_ticks;
    }
    d->ptimer_tsc = now;
}

void
nv_ptimer_schedule(nv_t *d)
{
    const double frequency = nv4_ptimer_frequency(d);
    if (!frequency || !nv4_ptimer_running(d) || d->ptimer_intr || (d->chip->ptimer_wake_on_enable && !(d->ptimer_intr_enable & 1))) {
        timer_disable(&d->ptimer_event);
        return;
    }
    const double remaining_cycles = (nv4_ptimer_alarm_ticks(d) - d->ptimer_fraction) * cpuclock / frequency;
    // The timer queue accepts a signed 32-bit cycle delta.
    const uint64_t delay = remaining_cycles < 0x40000000u ? (uint64_t) remaining_cycles + 1 : 0x40000000u;
    timer_set_delay_u64(&d->ptimer_event, delay << 32);
}

void
nv_ptimer_fire(void *priv)
{
    nv_t *d = priv;
    nv_ptimer_update(d);
    nv_ptimer_schedule(d);
}

/* The current time as PTIMER_TIME reads it: nanoseconds with bits 4:0 clear. */
uint64_t
nv_ptimer_time(nv_t *d)
{
    nv_ptimer_update(d);
    return d->ptimer_ticks << 5;
}

int
nv_ptimer_pending(const nv_t *d)
{
    return (d->ptimer_intr & d->ptimer_intr_enable) != 0;
}

uint32_t
nv_ptimer_read(nv_t *d, uint32_t addr, int completes)
{
    switch (addr) {
        case NV3_PTIMER_INTR:
            // A timer that wakes only for an enabled interrupt sees a passed alarm when read.
            if (d->chip->ptimer_wake_on_enable)
                nv_ptimer_update(d);
            return d->ptimer_intr;
        case NV3_PTIMER_INTR_ENABLE:
            return d->ptimer_intr_enable;
        case NV3_PTIMER_CLOCK_DIV:
            return d->ptimer_div;
        case NV3_PTIMER_CLOCK_MUL:
            return d->ptimer_mul;
        case NV3_PTIMER_TIME_LOW:
            nv_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks << 5);
        case NV3_PTIMER_TIME_HIGH:
            nv_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks >> 27);
        case NV3_PTIMER_ALARM:
            return d->ptimer_alarm;
        default:
            return 0;
    }
}

void
nv_ptimer_write(nv_t *d, uint32_t addr, uint32_t value)
{
    switch (addr) {
        case NV3_PTIMER_INTR:
            nv_ptimer_update(d);
            d->ptimer_intr &= ~value;
            nv_ptimer_schedule(d);
            nv_pmc_update_irq(d);
            break;
        case NV3_PTIMER_INTR_ENABLE:
            if (d->chip->ptimer_wake_on_enable)
                nv_ptimer_update(d);
            d->ptimer_intr_enable = value & 1;
            if (d->chip->ptimer_wake_on_enable)
                nv_ptimer_schedule(d);
            nv_pmc_update_irq(d);
            break;
        case NV3_PTIMER_CLOCK_DIV:
            nv_ptimer_update(d);
            d->ptimer_div = value & 0xffff;
            nv_ptimer_schedule(d);
            break;
        case NV3_PTIMER_CLOCK_MUL:
            nv_ptimer_update(d);
            d->ptimer_mul = value & 0xffff;
            nv_ptimer_schedule(d);
            break;
        case NV3_PTIMER_TIME_LOW:
            nv_ptimer_update(d);
            d->ptimer_ticks = (d->ptimer_ticks & ~(uint64_t) NV4_PTIMER_LOW_MASK) | (value >> 5);
            nv_ptimer_schedule(d);
            break;
        case NV3_PTIMER_TIME_HIGH:
            nv_ptimer_update(d);
            d->ptimer_ticks = (d->ptimer_ticks & NV4_PTIMER_LOW_MASK) | (((uint64_t) value << 27) & NV4_PTIMER_MASK);
            nv_ptimer_schedule(d);
            break;
        case NV3_PTIMER_ALARM:
            nv_ptimer_update(d);
            d->ptimer_alarm = value & ~31u;
            nv_ptimer_schedule(d);
            break;
        default:
            break;
    }
}

const nv_register_block_t nv_ptimer_registers = { 0x009000, 0x009fff, nv_ptimer_read, nv_ptimer_write };
