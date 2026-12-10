/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo chips' PCI configuration space against
 *          their specifications: SST-1 r1.61 and Voodoo2 r1.16 chapter
 *          6, Banshee r1.1 chapter 3, Voodoo3 r1.0 chapter 15. The
 *          tdreg guest program's pci suite checks the same on a board.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <86box/pci.h>
#include <86box/vid_voodoo_cfg.h>

static int failures;

static void
expect(const char *chip, const char *what, uint32_t got, uint32_t want)
{
    if (got != want) {
        fprintf(stderr, "%s %s: %08x, not %08x\n", chip, what, got, want);
        failures++;
    }
}

/* A dword configuration access, a byte at a time as pci.c makes it. */
static uint32_t
read_dword(voodoo_cfg_t *cfg, int addr)
{
    uint32_t value = 0;

    for (int i = 0; i < 4; i++)
        value |= (uint32_t) voodoo_cfg_read(cfg, addr + i, 4) << (8 * i);
    return value;
}

static void
write_dword(voodoo_cfg_t *cfg, int addr, uint32_t value)
{
    for (int i = 0; i < 4; i++)
        voodoo_cfg_write(cfg, addr + i, (uint8_t) (value >> (8 * i)));
}

/* What a register reads after a write of value. */
static uint32_t
after(voodoo_cfg_t *cfg, int addr, uint32_t value)
{
    write_dword(cfg, addr, value);
    return read_dword(cfg, addr);
}

/* A status register that moves on at each read, so a torn read shows. */
static uint32_t
moving_status(void *priv)
{
    uint32_t *status = (uint32_t *) priv;

    return *status += 0x01010101;
}

/* cfgStatus reads the memory-mapped status register, one value across its four bytes. */
static void
check_cfg_status(const char *chip, voodoo_cfg_t *cfg, const uint32_t *status)
{
    const uint32_t got = read_dword(cfg, VOODOO_CFG_STATUS);

    expect(chip, "cfgStatus", got, *status);
}

static void
check_sst(int voodoo2)
{
    const char  *chip   = voodoo2 ? "Voodoo2" : "Voodoo Graphics";
    uint32_t     status = 0x10203040;
    voodoo_cfg_t cfg;

    voodoo_cfg_init_sst(&cfg, voodoo2, moving_status, &status);
    expect(chip, "interrupt pin (6.13)", cfg.value[PCI_REG_INT_PIN], 1);
    expect(chip, "interrupt line (6.12)", after(&cfg, PCI_REG_INT_LINE, 0x000000ff) & 0xff, 0xff);
    check_cfg_status(chip, &cfg, &status);
    if (voodoo2) {
        expect(chip, "cfgScratch (6.19)", after(&cfg, 0x50, 0xdeadbeef), 0xdeadbeef);
        /* 6.16: 15:12 the second revision, 19:16 the fab, read-only; 31:20 scratch */
        expect(chip, "initEnable ones (6.16)", after(&cfg, VOODOO_CFG_INIT_ENABLE, 0xffffffff), 0xfff05fff);
        expect(chip, "initEnable zeros (6.16)", after(&cfg, VOODOO_CFG_INIT_ENABLE, 0), 0x00005000);
    }
}

static void
check_h3(int voodoo3, int agp)
{
    const char  *chip   = voodoo3 ? (agp ? "Voodoo3 AGP" : "Voodoo3 PCI") : (agp ? "Banshee AGP" : "Banshee PCI");
    uint32_t     status = 0x10203040;
    voodoo_cfg_t cfg;

    voodoo_cfg_init_h3(&cfg, voodoo3, agp, 1, moving_status, &status);
    /* 3.4: read-only, new capabilities and, on AGP, 66 MHz */
    expect(chip, "status (3.4)", after(&cfg, PCI_REG_COMMAND_L, 0xffff0000) >> 16, agp ? 0x30 : 0x10);
    expect(chip, "LFB BAR prefetchable (3.12)", after(&cfg, PCI_REG_BAR1_BYTE0, 0xffffffff), 0xfe000008);
    expect(chip, "fabID ones (3.22)", after(&cfg, 0x40, 0xffffffff), 0xfffffff1);
    expect(chip, "fabID zeros (3.22)", after(&cfg, 0x40, 0), 0x00000001);
    expect(chip, "cfgScratch (3.24)", after(&cfg, 0x50, 0xdeadbeef), 0xdeadbeef);
    check_cfg_status(chip, &cfg, &status);
    /* 3.30: the power state takes D0 and D3; the capability offers neither D1 nor D2 */
    expect(chip, "D3 (3.30)", after(&cfg, 0x64, 3) & 3, 3);
    expect(chip, "D1 discarded (3.30)", after(&cfg, 0x64, 1) & 3, 3);
    expect(chip, "D2 discarded (3.30)", after(&cfg, 0x64, 2) & 3, 3);
    expect(chip, "D0 (3.30)", after(&cfg, 0x64, 0) & 3, 0);
}

/* Which bytes place a chip in an address space. */
static void
check_decodes(void)
{
    expect("any", "command", voodoo_cfg_decodes(PCI_REG_COMMAND_L), 1);
    expect("any", "BAR0", voodoo_cfg_decodes(PCI_REG_BAR0_BYTE3), 1);
    expect("any", "BAR2", voodoo_cfg_decodes(PCI_REG_BAR2_BYTE1), 1);
    expect("any", "ROM BAR", voodoo_cfg_decodes(PCI_REG_ROM_BAR_BYTE0), 1);
    expect("any", "interrupt line", voodoo_cfg_decodes(PCI_REG_INT_LINE), 0);
    expect("any", "cfgScratch", voodoo_cfg_decodes(0x50), 0);
}

int
main(void)
{
    check_sst(0);
    check_sst(1);
    for (int agp = 0; agp < 2; agp++) {
        check_h3(0, agp);
        check_h3(1, agp);
    }
    check_decodes();
    printf("%d failures\n", failures);
    return failures != 0;
}
