/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The PCI configuration the Rage Pro, the Rage 128 and the
 *          Radeon share (vid_ati_pci.c). The capability list: the
 *          pointer, the AGP and power management blocks as each board has
 *          them and where each chip puts them, AGP_COMMAND's writable
 *          bits, and the power states a PMC lets in. The header the Rage
 *          128 and the Radeon share: identity, COMMAND, the BARs'
 *          decodes, the expansion ROM, ADAPTER_ID and its straps, and
 *          what each write tells the chip to follow.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/video/ati/vid_ati.h"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

#define RAGE   .agp_at = ATI_PCI_RAGE_AGP_CAP, .pm_at = ATI_PCI_RAGE_PM_CAP
#define RADEON .agp_at = ATI_PCI_RADEON_AGP_CAP, .pm_at = ATI_PCI_RADEON_PM_CAP

/* The Rage 128 PRO's AGP board, an LT Pro AGP board, and boards with one
   block or none. */
static const ati_pci_caps_t rage128_agp = { RAGE, .agp_rev = 0x20, .agp_status = 0x1f000207,
                                            .agp_command = 0xff000107, .agp_command_ones = 0x00000200, .pmc = 0x0202 };
static const ati_pci_caps_t ragelt_agp  = { RAGE, .agp_rev = 0x10, .agp_status = 0x07000203,
                                            .agp_command = 0xff000303, .pmc = 0x0601 };
static const ati_pci_caps_t agp_only    = { RAGE, .agp_rev = 0x10, .agp_status = 0x07000201, .agp_command = 0xff000301 };
static const ati_pci_caps_t pm_only     = { RAGE, .pmc = 0x0602 };
static const ati_pci_caps_t no_d1_d2    = { RAGE, .pmc = 0x0002 };
/* A PCI board as the Mach64 describes one: no AGP revision, but the
   command's bits set. */
static const ati_pci_caps_t pci_mach64 = { RAGE, .agp_status = 0x07000200, .agp_command = 0xff000300, .pmc = 0x0602 };
static const ati_pci_caps_t none       = { RAGE };
/* Radeon boards as lspci shows them: an AGP board lists AGP at 58h, then
   power management at 50h; a PCI board starts at 50h and keeps its AGP
   block, without rates, outside the list. */
static const ati_pci_caps_t radeon_agp = { RADEON, .agp_rev = 0x20, .agp_status = 0x2f000207,
                                           .agp_command = 0xff000307, .pmc = 0x0602 };
static const ati_pci_caps_t radeon_pci = { RADEON, .agp_rev = 0x20, .agp_unlinked = 1, .agp_status = 0x2f000200,
                                           .agp_command = 0xff000307, .pmc = 0x0602 };

static uint8_t regs[256];

static int
rd(const ati_pci_caps_t *caps, int addr)
{
    uint8_t val = 0xaa;

    if (!ati_pci_caps_read(caps, regs, addr, &val))
        return -1;
    return val;
}

static uint32_t
rd32(const ati_pci_caps_t *caps, int addr)
{
    return (uint32_t) rd(caps, addr) | ((uint32_t) rd(caps, addr + 1) << 8) | ((uint32_t) rd(caps, addr + 2) << 16)
        | ((uint32_t) rd(caps, addr + 3) << 24);
}

static void
wr32(const ati_pci_caps_t *caps, int addr, uint32_t val)
{
    for (int i = 0; i < 4; i++)
        CHECK(ati_pci_caps_write(caps, regs, addr + i, (uint8_t) (val >> (i * 8))));
}

static void
list_tests(void)
{
    CHECK(ati_pci_caps_ptr(&rage128_agp) == 0x50 && ati_pci_caps_ptr(&agp_only) == 0x50);
    CHECK(ati_pci_caps_ptr(&pm_only) == 0x5c && ati_pci_caps_ptr(&none) == 0x00);

    /* AGP: ID, next, revision, status. */
    CHECK(rd(&rage128_agp, 0x50) == 0x02 && rd(&rage128_agp, 0x51) == 0x5c && rd(&rage128_agp, 0x52) == 0x20);
    CHECK(rd(&rage128_agp, 0x53) == 0 && rd32(&rage128_agp, 0x54) == 0x1f000207);
    CHECK(rd(&agp_only, 0x51) == 0x00 && rd(&ragelt_agp, 0x52) == 0x10);

    /* Power management: ID, the end of the list, the PMC. */
    CHECK(rd(&rage128_agp, 0x5c) == 0x01 && rd(&rage128_agp, 0x5d) == 0 && rd(&rage128_agp, 0x5e) == 0x02
          && rd(&rage128_agp, 0x5f) == 0x02);
    CHECK(rd(&pm_only, 0x5e) == 0x02 && rd(&pm_only, 0x5f) == 0x06);

    /* A block a board lacks reads 0; outside the blocks nothing answers. */
    memset(regs, 0xff, sizeof(regs));
    for (int addr = 0x50; addr < 0x5c; addr++)
        CHECK(rd(&pm_only, addr) == 0);
    for (int addr = 0x5c; addr < 0x64; addr++)
        CHECK(rd(&agp_only, addr) == 0);
    CHECK(rd(&rage128_agp, 0x4f) == -1 && rd(&rage128_agp, 0x64) == -1);
    CHECK(rd(&rage128_agp, 0x61) == 0 && rd(&rage128_agp, 0x63) == 0);
    memset(regs, 0, sizeof(regs));
}

/* The Radeon's places: power management at 50h, AGP at 58h, the list
   starting at AGP on an AGP board and at power management on a PCI one,
   whose AGP block still answers. */
static void
radeon_list_tests(void)
{
    memset(regs, 0, sizeof(regs));
    CHECK(ati_pci_caps_ptr(&radeon_agp) == 0x58 && ati_pci_caps_ptr(&radeon_pci) == 0x50);

    CHECK(rd(&radeon_agp, 0x58) == 0x02 && rd(&radeon_agp, 0x59) == 0x50 && rd(&radeon_agp, 0x5a) == 0x20);
    CHECK(rd32(&radeon_agp, 0x5c) == 0x2f000207);
    CHECK(rd(&radeon_agp, 0x50) == 0x01 && rd(&radeon_agp, 0x51) == 0x00);
    CHECK(rd(&radeon_agp, 0x52) == 0x02 && rd(&radeon_agp, 0x53) == 0x06);

    CHECK(rd(&radeon_pci, 0x50) == 0x01 && rd(&radeon_pci, 0x51) == 0x00);
    CHECK(rd(&radeon_pci, 0x58) == 0x02 && rd32(&radeon_pci, 0x5c) == 0x2f000200);

    /* PMCSR at 54h, AGP_COMMAND at 60h. */
    CHECK(ati_pci_caps_write(&radeon_agp, regs, 0x54, 3) && (rd(&radeon_agp, 0x54) == 3));
    wr32(&radeon_agp, 0x60, 0xffffffff);
    CHECK(rd32(&radeon_agp, 0x60) == 0xff000307);
    CHECK(!ati_pci_caps_write(&radeon_agp, regs, 0x64, 0xff) && !ati_pci_caps_write(&radeon_agp, regs, 0x4f, 0xff));
    CHECK(rd(&radeon_agp, 0x64) == -1 && rd(&radeon_agp, 0x4f) == -1);
    memset(regs, 0, sizeof(regs));
}

static void
command_tests(void)
{
    /* AGP_COMMAND keeps its writable bits; SBA_EN reads 1 on the Rage
       128, where it is read only. */
    wr32(&rage128_agp, 0x58, 0xffffffff);
    CHECK(rd32(&rage128_agp, 0x58) == 0xff000307);
    wr32(&rage128_agp, 0x58, 0);
    CHECK(rd32(&rage128_agp, 0x58) == 0x00000200);
    wr32(&ragelt_agp, 0x58, 0xffffffff);
    CHECK(rd32(&ragelt_agp, 0x58) == 0xff000303);

    /* The rest is read only, and a board without AGP keeps nothing. */
    memset(regs, 0, sizeof(regs));
    wr32(&rage128_agp, 0x54, 0xffffffff);
    CHECK(rd32(&rage128_agp, 0x54) == 0x1f000207 && !regs[0x54]);
    wr32(&pm_only, 0x58, 0xffffffff);
    wr32(&pci_mach64, 0x58, 0xffffffff);
    CHECK(!regs[0x58] && !regs[0x59] && !regs[0x5b]);
    CHECK(!ati_pci_caps_write(&rage128_agp, regs, 0x64, 0xff) && !ati_pci_caps_write(&rage128_agp, regs, 0x4f, 0xff));
}

/* The states a PMC lets in: D0 and D3 always, D1 and D2 as it says. */
static void
power_state_tests(void)
{
    static const struct {
        const ati_pci_caps_t *caps;
        uint8_t               d1, d2;
    } boards[] = {
        { &rage128_agp, 1, 0 },
        { &ragelt_agp,  1, 1 },
        { &pm_only,     1, 1 },
        { &no_d1_d2,    0, 0 },
    };

    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        const ati_pci_caps_t *caps = boards[i].caps;

        regs[0x60] = 0;
        CHECK(ati_pci_caps_write(caps, regs, 0x60, 0xff) && (rd(caps, 0x60) == 3));
        ati_pci_caps_write(caps, regs, 0x60, 0);
        CHECK(rd(caps, 0x60) == 0);
        ati_pci_caps_write(caps, regs, 0x60, 1);
        CHECK(rd(caps, 0x60) == (boards[i].d1 ? 1 : 0));
        ati_pci_caps_write(caps, regs, 0x60, 0);
        ati_pci_caps_write(caps, regs, 0x60, 2);
        CHECK(rd(caps, 0x60) == (boards[i].d2 ? 2 : 0));
        CHECK(ati_pci_caps_write(caps, regs, 0x61, 0xff) && (rd(caps, 0x61) == 0));
    }

    /* The other bits of PMCSR read 0, whatever the chip keeps there. */
    regs[0x60] = 0xfe;
    CHECK(rd(&rage128_agp, 0x60) == 2);

    /* A board without power management keeps no state. */
    regs[0x60] = 0;
    ati_pci_caps_write(&agp_only, regs, 0x60, 3);
    CHECK(!regs[0x60]);
}

/* The header of a Rage 128 PRO PCI board and of a Radeon 7000 PCI board
   (RRG pp. 3-2 to 3-9; M6 RRG pp. 2-2 to 2-9; lspci of the boards). */
static const ati_pci_desc_t rage128_desc = {
    .device_id = 0x5046,
    .status    = 0x90,
    .command_h = 0x02,
    .lfb_size  = 64 << 20,
    .reg_size  = 16 << 10,
    .caps      = { RAGE, .pmc = 0x0202 }
};
static const ati_pci_desc_t radeon_desc = {
    .device_id       = 0x5159,
    .status          = 0x90,
    .command_h       = 0x03,
    .adapter_id_w_rd = 1,
    .lfb_size        = 128 << 20,
    .reg_size        = 64 << 10,
    .caps            = { RADEON, .agp_rev = 0x20, .agp_unlinked = 1,
                        .agp_status = 0x2f000200, .agp_command = 0xff000307,
                        .pmc = 0x0602 }
};

static uint32_t
cfg32(const ati_pci_t *pci, int addr)
{
    return ati_pci_read(pci, addr) | (ati_pci_read(pci, addr + 1) << 8) | (ati_pci_read(pci, addr + 2) << 16)
        | ((uint32_t) ati_pci_read(pci, addr + 3) << 24);
}

/* The changes the four writes report, together. */
static int
cfg_wr32(ati_pci_t *pci, int addr, uint32_t val)
{
    int changed = 0;

    for (int i = 0; i < 4; i++)
        changed |= ati_pci_write(pci, addr + i, (uint8_t) (val >> (i * 8)));
    return changed;
}

static void
header_tests(void)
{
    ati_pci_t r128   = { .desc = rage128_desc, .has_rom = 1 };
    ati_pci_t radeon = { .desc = radeon_desc, .has_rom = 1 };

    CHECK(cfg32(&r128, 0x00) == 0x50461002 && cfg32(&radeon, 0x00) == 0x51591002);
    CHECK(cfg32(&radeon, 0x08) == 0x03000000 && cfg32(&radeon, 0x0c) == 0);
    radeon.vga_disabled = 1;
    CHECK(cfg32(&radeon, 0x08) == 0x03800000);
    CHECK(ati_pci_read(&radeon, 0x06) == 0x90 && ati_pci_read(&radeon, 0x07) == 0x02);
    CHECK(cfg32(&radeon, 0x3c) == 0x00080100);

    /* COMMAND: the decode and bus master enables, AD_STEPPING reading 1,
       and the high byte's writable bits as each chip has them. */
    CHECK(ati_pci_read(&radeon, 0x04) == 0x80);
    CHECK(ati_pci_write(&radeon, 0x04, 0xff) == (ATI_PCI_DECODE | ATI_PCI_COMMAND));
    CHECK(ati_pci_read(&radeon, 0x04) == 0xa7);
    CHECK(ati_pci_write(&radeon, 0x05, 0xff) == 0 && ati_pci_read(&radeon, 0x05) == 0x03);
    ati_pci_write(&r128, 0x05, 0xff);
    CHECK(ati_pci_read(&r128, 0x05) == 0x02);

    /* Cache line, latency and interrupt line keep what is written. */
    CHECK(ati_pci_write(&radeon, 0x0c, 0x08) == 0 && ati_pci_write(&radeon, 0x0d, 0x40) == 0);
    ati_pci_write(&radeon, 0x3c, 0x0b);
    CHECK(ati_pci_read(&radeon, 0x0c) == 0x08 && ati_pci_read(&radeon, 0x0d) == 0x40 && ati_pci_read(&radeon, 0x3c) == 0x0b);
}

/* A size probe reads each BAR's decode; a base keeps the bits it
   decodes. */
static void
bar_tests(void)
{
    ati_pci_t r128   = { .desc = rage128_desc };
    ati_pci_t radeon = { .desc = radeon_desc };

    CHECK(cfg32(&radeon, 0x10) == 0x00000008 && cfg32(&radeon, 0x14) == 0x00000001 && cfg32(&radeon, 0x18) == 0);
    for (int addr = 0x10; addr < 0x1c; addr += 4) {
        CHECK(cfg_wr32(&radeon, addr, 0xffffffff) == ATI_PCI_DECODE);
        cfg_wr32(&r128, addr, 0xffffffff);
    }
    CHECK(cfg32(&radeon, 0x10) == 0xf8000008 && cfg32(&radeon, 0x14) == 0xffffff01 && cfg32(&radeon, 0x18) == 0xffff0000);
    CHECK(cfg32(&r128, 0x10) == 0xfc000008 && cfg32(&r128, 0x14) == 0xffffff01 && cfg32(&r128, 0x18) == 0xffffc000);

    cfg_wr32(&radeon, 0x10, 0xe0000000);
    cfg_wr32(&radeon, 0x14, 0x0000d001);
    cfg_wr32(&radeon, 0x18, 0xe8012345);
    CHECK(radeon.bar[ATI_PCI_LFB] == 0xe0000000 && radeon.bar[ATI_PCI_IO] == 0xd000);
    CHECK(radeon.bar[ATI_PCI_REGS] == 0xe8010000);
    CHECK(cfg32(&radeon, 0x10) == 0xe0000008 && cfg32(&radeon, 0x14) == 0x0000d001);

    /* Nothing past BAR2 decodes. */
    CHECK(cfg_wr32(&radeon, 0x1c, 0xffffffff) == 0 && cfg32(&radeon, 0x1c) == 0);
}

/* The expansion ROM BAR decodes 128 KB, and reads 0 without a ROM. */
static void
rom_tests(void)
{
    ati_pci_t pci   = { .desc = radeon_desc, .has_rom = 1 };
    ati_pci_t nopci = { .desc = radeon_desc };

    CHECK(cfg_wr32(&pci, 0x30, 0xffffffff) == ATI_PCI_ROM);
    CHECK(cfg32(&pci, 0x30) == 0xfffe0001);
    cfg_wr32(&pci, 0x30, 0xc00c0000);
    CHECK(ati_pci_rom_base(&pci) == 0);
    cfg_wr32(&pci, 0x30, 0xc00c0001);
    CHECK(ati_pci_rom_base(&pci) == 0xc00c0000);

    CHECK(cfg_wr32(&nopci, 0x30, 0xffffffff) == 0 && cfg32(&nopci, 0x30) == 0 && ati_pci_rom_base(&nopci) == 0);
}

/* ADAPTER_ID from the straps and through ADAPTER_ID_W, which reads back on
   the Radeon only. */
static void
adapter_id_tests(void)
{
    static const uint8_t rom[0x80] = { [0x70] = 0x02, 0x10, 0x46, 0x50, [0x74] = 0x02, 0x10, 0x3b, 0x01 };
    ati_pci_t            r128      = { .desc = rage128_desc };
    ati_pci_t            radeon    = { .desc = radeon_desc };

    ati_pci_subsys_straps(&radeon, 0, rom, sizeof(rom), 0x74);
    CHECK(cfg32(&radeon, 0x2c) == 0x013b1002 && cfg32(&radeon, 0x4c) == 0x013b1002);
    ati_pci_subsys_straps(&r128, 0, rom, sizeof(rom), 0x70);
    CHECK(cfg32(&r128, 0x2c) == 0x50461002 && cfg32(&r128, 0x4c) == 0);

    ati_pci_subsys_straps(&radeon, 0x20011002, rom, sizeof(rom), 0x74);
    CHECK(radeon.adapter_id == 0x20011002);
    ati_pci_subsys_straps(&radeon, 0, rom, 0x77, 0x74);
    CHECK(radeon.adapter_id == 0x51591002);
    ati_pci_subsys_straps(&radeon, 0, NULL, 0, 0x74);
    CHECK(radeon.adapter_id == 0x51591002);

    CHECK(cfg_wr32(&r128, 0x4c, 0x00bb1458) == 0);
    CHECK(cfg32(&r128, 0x2c) == 0x00bb1458 && cfg32(&r128, 0x4c) == 0);
    CHECK(cfg_wr32(&r128, 0x2c, 0xffffffff) == 0 && cfg32(&r128, 0x2c) == 0x00bb1458);
}

/* The capabilities through the header: the pointer, and a PMCSR write
   reported to the chip, which reads the state from its own place. Out of
   D0 the analog DAC is down as with DAC_PDWN (Rage 128 RRG p. 3-125; M6
   RRG p. 2-20). */
static void
header_caps_tests(void)
{
    ati_pci_t r128   = { .desc = rage128_desc };
    ati_pci_t radeon = { .desc = radeon_desc };

    CHECK(ati_pci_read(&r128, 0x34) == 0x5c && ati_pci_read(&radeon, 0x34) == 0x50);
    CHECK(ati_pci_power_state(&radeon) == ATI_PCI_D0 && !ati_dac_down(0, ati_pci_power_state(&radeon)));
    CHECK(ati_pci_write(&radeon, 0x54, 3) == ATI_PCI_POWER && ati_pci_read(&radeon, 0x54) == 3);
    CHECK(ati_pci_power_state(&radeon) == ATI_PCI_D3HOT && ati_pci_power_state(&r128) == ATI_PCI_D0);
    CHECK(ati_dac_down(0, ATI_PCI_D3HOT) && ati_dac_down(0, 1) && ati_dac_down(1, ATI_PCI_D0));
    CHECK(ati_pci_write(&radeon, 0x55, 0xff) == 0);
    CHECK(ati_pci_write(&r128, 0x60, 3) == ATI_PCI_POWER && ati_pci_read(&r128, 0x60) == 3);
    CHECK(ati_pci_power_state(&r128) == ATI_PCI_D3HOT);

    /* A board without power management stays in D0. */
    r128.desc.caps.pmc = 0;
    CHECK(ati_pci_power_state(&r128) == ATI_PCI_D0);
    CHECK(cfg_wr32(&radeon, 0x60, 0xffffffff) == 0 && cfg32(&radeon, 0x60) == 0xff000307);
    CHECK(cfg32(&radeon, 0x58) == 0x00205002);
}

int
main(void)
{
    list_tests();
    radeon_list_tests();
    command_tests();
    power_state_tests();
    header_tests();
    bar_tests();
    rom_tests();
    adapter_id_tests();
    header_caps_tests();
    printf("ATI PCI configuration: %u failures\n", failures);
    return failures != 0;
}
