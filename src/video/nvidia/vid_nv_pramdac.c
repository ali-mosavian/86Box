/*
 * 86Box NVIDIA NV4 to NV15 RAMDAC (PRAMDAC): PLLs and general control.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv.h"

static double
nv_pramdac_pll_frequency(uint32_t coefficients)
{
    const unsigned m = coefficients & 0xff, n = (coefficients >> 8) & 0xff;
    const unsigned p = (coefficients >> 16) & 7;
    return m ? 13500000.0 * n / (m << p) : 0.0;
}

/* NVPLL: the core clock in Hz, or 0 while the PLL is unset. */
double
nv_pramdac_core_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d->pll[0]);
}

/* MPLL: the memory clock in Hz. */
double
nv_pramdac_memory_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d->pll[1]);
}

/* VPLL: the pixel clock in Hz. */
double
nv_pramdac_pixel_clock(const nv_t *d)
{
    return nv_pramdac_pll_frequency(d->pll[2]);
}

/* Whether 16-bit scanout reads X1R5G5B5 rather than R5G6B5. */
int
nv_pramdac_rgb555(const nv_t *d)
{
    return d->chip->pramdac_general && !(d->ramdac_general & NV10_PRAMDAC_RGB565);
}

uint32_t
nv_pramdac_read(nv_t *d, uint32_t addr, int completes)
{
    if (addr >= 0x680500 && addr < 0x680510)
        return d->pll[(addr - 0x680500) / 4];
    switch (addr) {
        case NV10_PRAMDAC_GENERAL: return d->ramdac_general;
        case NV10_PRAMDAC_FP_TG_CONTROL: return d->fp_tg_control;
        case NV10_PRAMDAC_FP_DEBUG_0: return d->fp_debug_0;
        default: return 0;
    }
}

void
nv_pramdac_write(nv_t *d, uint32_t addr, uint32_t value)
{
    if (addr >= 0x680500 && addr < 0x680510) {
        if (addr == 0x680500)
            nv_ptimer_update(d);
        d->pll[(addr - 0x680500) / 4] = value;
        if (addr == 0x680500)
            nv_ptimer_schedule(d);
        svga_recalctimings(&d->svga);
        return;
    }
    switch (addr) {
        case NV10_PRAMDAC_GENERAL:
            if (d->chip->pramdac_general) {
                d->ramdac_general = value & 0x201f1130u;
                svga_set_ramdac_type(&d->svga, (value & NV10_PRAMDAC_DAC_8BIT) ? RAMDAC_8BIT : RAMDAC_6BIT);
                svga_recalctimings(&d->svga);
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
        default: break;
    }
}

const nv_register_block_t nv_pramdac_registers = { 0x680000, 0x680fff, nv_pramdac_read, nv_pramdac_write };
