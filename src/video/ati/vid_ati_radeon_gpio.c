/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the GPIO pads the display connectors'
 *          DDC lines run on. GPIO_VGA_DDC, GPIO_DVI_DDC, GPIO_MONID and
 *          GPIO_CRT2_DDC each drive one pin pair, data on pin 0 and
 *          clock on pin 1, and read both pins back. Each pair is an I2C
 *          bus; the monitor's EDID answers on the pair the board wires to
 *          its connector, and the others carry nothing.
 *
 *          A pin is open drain: the pad pulls it low while its output is
 *          enabled with a 0 to drive, and the line reads high otherwise
 *          unless a device on the bus pulls it low. The guides' "drive
 *          high, if enabled" is the same high level the pull-up gives.
 *          The video BIOS and ATI's drivers clear the output bit and
 *          toggle the enable, as xf86-video-ati and Linux do.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: GPIO_VGA_DDC
 *              and GPIO_DVI_DDC (p. 2-224), GPIO_MONID (p. 2-225)
 *              and GPIO_CRT2_DDC (p. 2-226).
 *
 *          [2] Linux drivers/gpu/drm/radeon/radeon_combios.c (GPL-2.0),
 *              radeon_get_legacy_connector_info_from_bios: the BIOS's
 *              connector table names the pad pair each connector's DDC
 *              uses.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_ddc.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define PAD_A_0  0x00000001 /* the pins' outputs [1:0]: data, clock */
#define PAD_A_1  0x00000002
#define PAD_Y_0  0x00000100 /* the pins' levels [9:8], read only */
#define PAD_Y_1  0x00000200
#define PAD_EN_0 0x00010000 /* the outputs' enables [17:16] */
#define PAD_EN_1 0x00020000
#define PAD_RW   (PAD_A_0 | PAD_A_1 | PAD_EN_0 | PAD_EN_1)

/* The pad registers in address order, one I2C bus each. */
static const char *const pad_bus_names[RADEON_GPIO_PADS] = {
    "ddc_radeon_vga", "ddc_radeon_dvi", "ddc_radeon_monid", "ddc_radeon_crt2"
};

static unsigned
pad_index(uint32_t off)
{
    return (off - RADEON_GPIO_VGA_DDC) >> 2;
}

/* The level the pad puts on a pin: low only while it drives a 0. */
static uint8_t
pad_drive(uint32_t pad, uint32_t en, uint32_t a)
{
    return !((pad & en) && !(pad & a));
}

static int
radeon_gpio_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    const radeon_t *dev = (radeon_t *) regs->priv;
    void           *bus = dev->ddc_bus[pad_index(off)];

    (void) mask;
    *val = ati_regs_stored(regs, off);
    if (i2c_gpio_get_sda(bus))
        *val |= PAD_Y_0;
    if (i2c_gpio_get_scl(bus))
        *val |= PAD_Y_1;
    return 1;
}

static int
radeon_gpio_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    const radeon_t *dev = (radeon_t *) regs->priv;
    uint32_t        pad;

    ati_regs_store(regs, off, val, mask);
    pad = ati_regs_stored(regs, off);
    i2c_gpio_set(dev->ddc_bus[pad_index(off)], pad_drive(pad, PAD_EN_1, PAD_A_1), pad_drive(pad, PAD_EN_0, PAD_A_0));
    return 1;
}

static const ati_regs_block_t gpio_blocks[] = {
    { RADEON_GPIO_VGA_DDC, RADEON_GPIO_CRT2_DDC, radeon_gpio_read, radeon_gpio_write },
};

/* Every field resets to 0: the outputs off, both pins released [1]. */
static const ati_regs_def_t gpio_defs[] = {
    { RADEON_GPIO_VGA_DDC,  0, PAD_RW },
    { RADEON_GPIO_DVI_DDC,  0, PAD_RW },
    { RADEON_GPIO_MONID,    0, PAD_RW },
    { RADEON_GPIO_CRT2_DDC, 0, PAD_RW },
};

const ati_regs_table_t radeon_gpio_regs = {
    gpio_blocks, sizeof(gpio_blocks) / sizeof(gpio_blocks[0]), gpio_defs, sizeof(gpio_defs) / sizeof(gpio_defs[0])
};

void
radeon_gpio_init(radeon_t *dev, uint32_t monitor_pad)
{
    for (unsigned i = 0; i < RADEON_GPIO_PADS; i++)
        dev->ddc_bus[i] = i2c_gpio_init((char *) pad_bus_names[i]);
    dev->ddc = ddc_init(i2c_gpio_get_bus(dev->ddc_bus[pad_index(monitor_pad)]));
}

/* Both pins of every pair released, as the reset leaves the pads. */
void
radeon_gpio_reset(radeon_t *dev)
{
    for (unsigned i = 0; i < RADEON_GPIO_PADS; i++)
        i2c_gpio_set(dev->ddc_bus[i], 1, 1);
}

void
radeon_gpio_close(radeon_t *dev)
{
    if (dev->ddc)
        ddc_close(dev->ddc);
    for (unsigned i = 0; i < RADEON_GPIO_PADS; i++) {
        if (dev->ddc_bus[i])
            i2c_gpio_close(dev->ddc_bus[i]);
    }
}
