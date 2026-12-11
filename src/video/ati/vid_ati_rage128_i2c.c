/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- the hardware-assisted I2C master's
 *          registers and its interrupt.
 *
 *          The master (vid_ati_i2c_master.c) sits at I2C_CNTL_0, I2C_CNTL_1
 *          and I2C_DATA, 90h to 98h, on its own bus: the board has no
 *          tuner, decoder or other multimedia part, so every address byte
 *          goes unacknowledged. A transfer that ends without an
 *          acknowledge raises I2C_INT.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 Programmer's Guide Supplement,
 *              Video Capture", 1999, section 8.2, Inter IC Bus (I2C)
 *              Programming. Cited as "Video Capture: <section title>".
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/thread.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

/* The register at off, if it is one of the master's. */
static int
i2c_reg(uint32_t off, ati_i2c_reg_t *reg)
{
    if ((off < RAGE128_I2C_CNTL_0) || (off > RAGE128_I2C_DATA))
        return 0;
    *reg = (ati_i2c_reg_t) ((off - RAGE128_I2C_CNTL_0) >> 2);
    return 1;
}

int
rage128_i2c_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    ati_i2c_reg_t reg;

    if (!i2c_reg(off, &reg))
        return 0;
    *val = ati_i2c_master_read(&dev->mm_i2c, reg);
    return 1;
}

/* The interrupt is raised after the master has released its mutex, the
   way every CCE-reachable status source does it: the status bit is set
   with one atomic step and rage128_gen_int_update drives INTA on the CPU
   thread or, on the CCE thread, only marks the line stale for the CPU
   thread to pick up. So the master never holds its mutex while it calls
   into the interrupt block, and the interrupt block takes no lock of its
   own. */
int
rage128_i2c_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    ati_i2c_reg_t reg;

    if (!i2c_reg(off, &reg))
        return 0;

    /* I2C_INT, GEN_INT_STATUS bit 17 (RRG: GEN_INT_STATUS, p. 3-195 /
       PDF 213), with its enable in GEN_INT_CNTL bit 17 (RRG:
       GEN_INT_CNTL, p. 3-193 / PDF 211). The supplement issues the
       interrupt when a slave does not acknowledge, on a time-out and on
       an abort (Video Capture: Hardware Assisted I2C); it does not say a
       normal completion interrupts, so that does not. */
    if (ati_i2c_master_write(&dev->mm_i2c, reg, val, mask)) {
        atomic_fetch_or(&dev->gen_int_status, RAGE128_GIS_I2C);
        rage128_gen_int_update(dev);
    }
    return 1;
}

void
rage128_i2c_reset(rage128_t *dev)
{
    ati_i2c_master_reset(&dev->mm_i2c);
}

void
rage128_i2c_init(rage128_t *dev)
{
    ati_i2c_master_init(&dev->mm_i2c, "ati_rage128_mm_i2c");
}

void
rage128_i2c_close(rage128_t *dev)
{
    ati_i2c_master_close(&dev->mm_i2c);
}
