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
#include <86box/vid_ati_eeprom.h>

mach64_t *
mach64_device_init(UNUSED(const device_t *info), UNUSED(const mach64_chip_t *chip))
{
    return NULL;
}

void
mach64_device_rom(UNUSED(mach64_t *mach64), UNUSED(const char *rom), UNUSED(int size))
{
}

mach64_t *
mach64_device_ready(mach64_t *mach64)
{
    return mach64;
}

void
mach64_update_irqs(UNUSED(mach64_t *mach64))
{
}

void
ati_eeprom_load(UNUSED(ati_eeprom_t *eeprom), UNUSED(char *fn), UNUSED(int type))
{
}

void
ati_eeprom_load_default(UNUSED(ati_eeprom_t *eeprom), UNUSED(char *fn), UNUSED(int type), UNUSED(const uint16_t *image),
                        UNUSED(int words))
{
}

int
device_get_config_hex16(UNUSED(const char *name))
{
    return 0;
}

const char *
device_get_config_bios(UNUSED(const char *name))
{
    return NULL;
}

const char *
device_get_bios_file(UNUSED(const device_t *dev), UNUSED(const char *internal_name), UNUSED(unsigned int file_no))
{
    return NULL;
}

uint32_t
device_get_bios_local(UNUSED(const device_t *dev), UNUSED(const char *internal_name))
{
    return 0;
}

uint8_t
rom_read(UNUSED(uint32_t addr), UNUSED(void *priv))
{
    return 0xff;
}

void
mem_mapping_set_handler(UNUSED(mem_mapping_t *map), UNUSED(uint8_t (*read_b)(uint32_t addr, void *priv)),
                        UNUSED(uint16_t (*read_w)(uint32_t addr, void *priv)),
                        UNUSED(uint32_t (*read_l)(uint32_t addr, void *priv)),
                        UNUSED(void (*write_b)(uint32_t addr, uint8_t val, void *priv)),
                        UNUSED(void (*write_w)(uint32_t addr, uint16_t val, void *priv)),
                        UNUSED(void (*write_l)(uint32_t addr, uint32_t val, void *priv)))
{
}

void
mem_mapping_set_base_ignore(UNUSED(mem_mapping_t *map), UNUSED(uint32_t base_ignore))
{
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
