/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 general purpose I/O pins (GP_IO, and the Rage XL's and
 *          Rage LT Pro's LT_GIO) and the DDC bus on them.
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
 * GP_IO (VT/RAGE RRG 4-4). ATI's software for the GT-B bit-bangs I2C on
 * its pins, the clock on B or A and the data on 4 or C; a pin's direction
 * bit is its data bit's plus 16, and a pin not driven floats high. The card
 * has one DDC bus, so both pairs drive it, wired-AND. The Rage Pro's BIOS
 * (Turbo 3.091, its VBE 4F15h) has the clock on D and the data on C, as the
 * VT3's; it waits for the clock to read high after letting it go.
 */
#define GTB_GP_IO_SDA_4     (1 << 4)
#define GTB_GP_IO_SCL_A     (1 << 10)
#define GTB_GP_IO_SCL_B     (1 << 11)
#define GTB_GP_IO_SDA_C     (1 << 12)
#define GTB_GP_IO_SCL_D     (1 << 13)
#define GTB_GP_IO_DIR_SDA_4 (1 << 20)
#define GTB_GP_IO_DIR_SCL_A (1 << 26)
#define GTB_GP_IO_DIR_SCL_B (1 << 27)
#define GTB_GP_IO_DIR_SDA_C (1 << 28)
#define GTB_GP_IO_DIR_SCL_D (1 << 29)

static int
mach64_gtb_gp_io_pin(uint32_t gp_io, uint32_t data, uint32_t dir)
{
    return !(gp_io & dir) || (gp_io & data);
}

void
mach64_ragexl_lt_gio_drive(mach64_t *mach64)
{
    const uint32_t gio = mach64->lcd_regs[RAGEXL_LCD_LT_GIO];

    /* A pin's direction bit is its data bit's plus 16. */
    i2c_gpio_set(mach64->i2c, mach64_gtb_gp_io_pin(gio, mach64->chip->lt_gio_scl, mach64->chip->lt_gio_scl << 16),
                 mach64_gtb_gp_io_pin(gio, mach64->chip->lt_gio_sda, mach64->chip->lt_gio_sda << 16));
}

void
mach64_gtb_gp_io_drive(mach64_t *mach64)
{
    const uint32_t gp_io = mach64->gp_io;

    if (mach64->chip->ddc == MACH64_DDC_LT_GIO)
        return;
    if (mach64->chip->ddc == MACH64_DDC_GP_IO_PRO) {
        i2c_gpio_set(mach64->i2c, mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SCL_D, GTB_GP_IO_DIR_SCL_D),
                     mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SDA_C, GTB_GP_IO_DIR_SDA_C));
        return;
    }
    i2c_gpio_set(mach64->i2c,
                 mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SCL_A, GTB_GP_IO_DIR_SCL_A) &&
                     mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SCL_B, GTB_GP_IO_DIR_SCL_B),
                 mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SDA_4, GTB_GP_IO_DIR_SDA_4) &&
                     mach64_gtb_gp_io_pin(gp_io, GTB_GP_IO_SDA_C, GTB_GP_IO_DIR_SDA_C));
}

uint8_t
mach64_gtb_gp_io_read(mach64_t *mach64, uint32_t addr)
{
    uint8_t ret = mach64->gp_io >> ((addr & 3) * 8);
    int     scl = i2c_gpio_get_scl(mach64->i2c);
    int     sda = i2c_gpio_get_sda(mach64->i2c);

    if (mach64->chip->ddc == MACH64_DDC_LT_GIO)
        return ret;
    if (mach64->chip->ddc == MACH64_DDC_GP_IO_PRO) {
        if ((addr & 3) == 1) /* GP_IO_C, GP_IO_D */
            ret = (ret & ~0x30) | (sda ? 0x10 : 0x00) | (scl ? 0x20 : 0x00);
        return ret;
    }
    switch (addr & 3) {
        case 0: /* GP_IO_4 */
            ret = (ret & ~0x10) | (sda ? 0x10 : 0x00);
            break;
        case 1: /* GP_IO_A and B, GP_IO_C */
            ret = (ret & ~0x1c) | (scl ? 0x0c : 0x00) | (sda ? 0x10 : 0x00);
            break;
        default:
            break;
    }
    return ret;
}
