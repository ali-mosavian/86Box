/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the multimedia I2C master's registers.
 *
 *          The master (vid_ati_i2c_master.c) sits at I2C_CNTL_0,
 *          I2C_CNTL_1 and I2C_DATA, 90h to 98h, on its own bus, as on the
 *          Rage 128. The boards modeled carry no Rage Theatre, tuner or
 *          other multimedia part, so every address byte goes
 *          unacknowledged. ATI's Windows 98 driver for the Radeon 7200
 *          (4.13.7189) stops this bus at start-up and polls I2C_GO until
 *          it falls (trace); without the master it polls for ever.
 *
 *          GEN_INT_STATUS lists no interrupt for this master, only one
 *          for the DVI copy of the block that the M6 adds at 2E0h [1], so
 *          a transfer's end raises nothing. That DVI copy is not modeled:
 *          ATI's drivers do not touch 2E0h to 2E8h on the Radeon 7000 or
 *          7200 (traces), and the open drivers use it from the R200 on
 *          [2].
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: GEN_INT_STATUS
 *              (pp. 2-86 to 2-88), DVI_I2C_CNTL_0 to DVI_I2C_DATA (pp. 2-287,
 *              2-288).
 *
 *          [2] Linux drivers/gpu/drm/radeon/radeon_reg.h (MIT):
 *              R200_DVI_I2C_PIN_SEL.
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
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define RADEON_I2C_CNTL_0 0x0090
#define RADEON_I2C_DATA   0x0098

static ati_i2c_reg_t
i2c_reg(uint32_t off)
{
    return (ati_i2c_reg_t) ((off - RADEON_I2C_CNTL_0) >> 2);
}

static int
radeon_i2c_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    (void) mask;
    *val = ati_i2c_master_read(&dev->mm_i2c, i2c_reg(off));
    return 1;
}

static int
radeon_i2c_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    radeon_t *dev = (radeon_t *) regs->priv;

    (void) ati_i2c_master_write(&dev->mm_i2c, i2c_reg(off), val, mask);
    return 1;
}

static const ati_regs_block_t i2c_blocks[] = {
    { RADEON_I2C_CNTL_0, RADEON_I2C_DATA, radeon_i2c_read, radeon_i2c_write },
};

const ati_regs_table_t radeon_i2c_regs = { i2c_blocks, sizeof(i2c_blocks) / sizeof(i2c_blocks[0]), NULL, 0 };

void
radeon_i2c_init(radeon_t *dev)
{
    ati_i2c_master_init(&dev->mm_i2c, "ati_radeon_mm_i2c");
}

void
radeon_i2c_reset(radeon_t *dev)
{
    ati_i2c_master_reset(&dev->mm_i2c);
}

void
radeon_i2c_close(radeon_t *dev)
{
    ati_i2c_master_close(&dev->mm_i2c);
}
