/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage LT Pro LCD controller: its indexed registers, the shadow
 *          copies of the VGA CRTC registers and power management.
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
 * The Rage LT Pro's shadow and second CRTC registers (LT Pro RRG
 * 4-33..4-37, LCD_GEN_CTRL 8-4). With CRTC_RW_SELECT the accelerator CRTC's
 * timing, VLINE, OFF_PITCH, overscan colour and overscan width registers
 * are the second CRTC's (the BIOS's VBE 4F04h saves and restores both
 * sets); with SHADOW_RW_EN the five timing registers (00h-13h) and the
 * VGA CRTC's timing registers are the panel's shadow copies. Both are kept
 * as written: the second CRTC and the panel are not displayed (CRT only),
 * and the CRT is timed from the normal registers, as with a CRT and no
 * panel. Returns NULL for a register that is the normal one.
 */
uint32_t *
mach64_lt_crtc_reg(mach64_t *mach64, uint32_t reg)
{
    const uint32_t gen = mach64->lcd_regs[RAGELT_LCD_GEN_CTRL];

    if (gen & RAGELT_CRTC_RW_SELECT) {
        if ((reg < 0x18) || ((reg & 0xfc) == 0x40) || ((reg & 0xfc) == 0x44) || ((reg & 0xfc) == 0x48))
            return &mach64->lt_crtc2[reg >> 2];
    } else if ((gen & RAGELT_SHADOW_RW_EN) && (reg < 0x14))
        return &mach64->lt_shadow[reg >> 2];
    return NULL;
}

/* The VGA CRTC registers with shadow copies (RRG 4-33), reached through
   3?5h while SHADOW_RW_EN is set (the second CRTC has no VGA side). */
int
mach64_lt_vga_shadowed(const mach64_t *mach64, uint8_t index)
{
    const uint32_t gen = mach64->lcd_regs[RAGELT_LCD_GEN_CTRL];

    if (!mach64->chip->lt_crtc2 || !(gen & RAGELT_SHADOW_RW_EN) || (gen & RAGELT_CRTC_RW_SELECT))
        return 0;
    switch (index) {
        case 0x00 ... 0x07:
        case 0x09 ... 0x0b:
        case 0x10 ... 0x12:
        case 0x14 ... 0x16:
            return 1;
        default:
            return 0;
    }
}

/* POWER_MANAGEMENT (LCD index 8, RRG 8-16), on the Rage LT Pro and the
   Rage XL: with PWR_MGT_ON, STANDBY_NOW (28) and SUSPEND_NOW (29) put the
   chip in standby or suspend at once; PWR_MGT_STATUS (31:30, read only)
   says which (1 standby, 2 suspend), and the display is off in either. The
   VBE 4F10h code of both BIOSes sets the bits in LCD_DATA's top byte and
   waits on the status there. The timers, pins and the keyboard snoop are
   not emulated. */
uint32_t
mach64_lt_pm_status(const mach64_t *mach64)
{
    const uint32_t pm = mach64->lcd_regs[RAGELT_LCD_POWER_MANAGEMENT];

    if (!(pm & RAGELT_PWR_MGT_ON))
        return 0;
    if (pm & RAGELT_SUSPEND_NOW)
        return 2u << 30;
    if (pm & RAGELT_STANDBY_NOW)
        return 1u << 30;
    return 0;
}
