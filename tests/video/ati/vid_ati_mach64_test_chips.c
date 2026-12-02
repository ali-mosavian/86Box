/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Mach64 tests build the chips' files for their definitions
 *          (mach64_chip_t) and set a card's chip to the one it models.
 *          Those files also hold the chips' boards, whose hooks name the
 *          device; the tests make no boards, so these stand in for them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "../../../src/video/ati/vid_ati_mach64.h"

void *
mach64gx_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void *
mach64ct_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void *
mach64vt_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void *
mach64vt2_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void *
mach64gtb_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void *
mach64vt3_onboard_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void
mach64_reset(UNUSED(void *priv))
{
}

void
mach64_close(UNUSED(void *priv))
{
}

void
mach64_speed_changed(UNUSED(void *priv))
{
}

void
mach64_force_redraw(UNUSED(void *priv))
{
}

int
rom_present(UNUSED(const char *fn))
{
    return 0;
}
