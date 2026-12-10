/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 RAMDAC (PRAMDAC): PLLs, general control and
 *          NV3's video interrupt.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

/* The PLLs' reference, from the straps: 14.318 MHz with bit 6 set, 13.5 MHz clear (envytools pstraps.rst;
   xf86-video-nv nv_setup.c reads it so). */
static double
nv_pramdac_pll_frequency(const nv_t *d, uint32_t coefficients)
{
    const unsigned m = coefficients & 0xff, n = (coefficients >> 8) & 0xff;
    const unsigned p       = (coefficients >> 16) & 7;
    const double   crystal = (d->strap & NV3_PEXTDEV_STRAP_CRYSTAL) ? 14318180.0 : 13500000.0;
    return m ? crystal * n / (m << p) : 0.0;
}

/* NVPLL, or MPLL on a chip without one: the core clock in Hz, or 0 while the PLL is unset. */
double
nv_pramdac_core_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d, d->pll[d->chip->core_from_mpll ? 1 : 0]);
}

/* MPLL: the memory clock in Hz. */
double
nv_pramdac_memory_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d, d->pll[1]);
}

/* VPLL: the pixel clock in Hz. */
double
nv_pramdac_pixel_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d, d->pll[2]);
}

/* Whether 16-bit scanout reads X1R5G5B5 rather than R5G6B5. */
int
nv_pramdac_rgb555(const nv_t *d)
{
    return d->chip->pramdac_general && !(d->ramdac_general & NV10_PRAMDAC_RGB565);
}

int
nv_pramdac_video_pending(const nv_t *d)
{
    return (d->pramdac_video_intr & d->pramdac_video_intr_enable) != 0;
}

uint32_t
nv_pramdac_read(nv_t *d, uint32_t addr, int completes)
{
    if (addr >= NV3_PRAMDAC_NVPLL_COEFF && addr < NV3_PRAMDAC_PLL_END)
        return d->pll[(addr - NV3_PRAMDAC_NVPLL_COEFF) / 4];
    if (d->chip->pramdac_video_intr && addr == NV3_PRAMDAC_VIDEO_INTR)
        return d->pramdac_video_intr;
    if (d->chip->pramdac_video_intr && addr == NV3_PRAMDAC_VIDEO_INTR_ENABLE)
        return d->pramdac_video_intr_enable;
    if (d->chip->pvideo == &nv4_pvideo && nv4_pvideo_owns(addr))
        return nv4_pvideo_read(d, addr);
    switch (addr) {
        case NV4_PRAMDAC_PLL_LOCK:
            return d->chip->pll_locked;
        case NV10_PRAMDAC_GENERAL:
            return d->ramdac_general;
        case NV4_PRAMDAC_TEST_CONTROL:
            return d->ramdac_test_control;
        case NV10_PRAMDAC_FP_TG_CONTROL:
            return d->fp_tg_control;
        case NV10_PRAMDAC_FP_DEBUG_0:
            return d->fp_debug_0;
        default:
            return nv_kept_read(d, addr);
    }
}

void
nv_pramdac_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (addr >= NV3_PRAMDAC_NVPLL_COEFF && addr < NV3_PRAMDAC_PLL_END) {
        // PTIMER counts the PLL of NVCLK, or of MCLK.
        const uint32_t timer_pll = NV3_PRAMDAC_NVPLL_COEFF + (d->chip->ptimer_memory_clock ? 4 : 0);
        if (addr == timer_pll)
            nv_ptimer_update(d);
        d->pll[(addr - NV3_PRAMDAC_NVPLL_COEFF) / 4] = value;
        if (addr == timer_pll)
            nv_ptimer_schedule(d);
        nv_vga_recalctimings(d);
        return;
    }
    if (d->chip->pramdac_video_intr && (addr == NV3_PRAMDAC_VIDEO_INTR || addr == NV3_PRAMDAC_VIDEO_INTR_ENABLE)) {
        if (addr == NV3_PRAMDAC_VIDEO_INTR)
            d->pramdac_video_intr &= ~value;
        else
            d->pramdac_video_intr_enable = value;
        nv_pmc_update_irq(d);
        return;
    }
    if (d->chip->pvideo == &nv4_pvideo && nv4_pvideo_owns(addr)) {
        nv4_pvideo_write(d, addr, value);
        return;
    }
    switch (addr) {
        case NV10_PRAMDAC_GENERAL:
            if (d->chip->pramdac_general) {
                d->ramdac_general = value & d->chip->pramdac_general;
                svga_set_ramdac_type(&d->svga, (value & NV10_PRAMDAC_DAC_8BIT) ? RAMDAC_8BIT : RAMDAC_6BIT);
                nv_vga_recalctimings(d);
            }
            break;
        case NV4_PRAMDAC_TEST_CONTROL:
            // Bit 16 powers the DAC down: no picture (nouveau nvreg.h). Bit 28, the test-level sense, reads 0.
            if (d->chip->pramdac_test_control) {
                d->ramdac_test_control = value & d->chip->pramdac_test_control;
                nv_vga_recalctimings(d);
            }
            break;
        case NV10_PRAMDAC_FP_TG_CONTROL:
            if (d->chip->flat_panel)
                d->fp_tg_control = value & NV10_PRAMDAC_FP_TG_CONTROL_MASK;
            break;
        case NV10_PRAMDAC_FP_DEBUG_0:
            if (d->chip->flat_panel)
                d->fp_debug_0 = value & NV10_PRAMDAC_FP_DEBUG_0_MASK;
            break;
        default:
            nv_kept_write(d, addr, value);
            break;
    }
}

const nv_register_block_t nv_pramdac_registers = { 0x680000, 0x680fff, nv_pramdac_read, nv_pramdac_write };
