/* The PCI capability list the Rage Pro and the Rage 128 share
   (vid_ati_pci.c): the pointer, the AGP and power management blocks as
   each board has them, AGP_COMMAND's writable bits, and the power states a
   PMC lets in. */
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

/* The Rage 128 PRO's AGP board, an LT Pro AGP board, and boards with one
   block or none. */
static const ati_pci_caps_t rage128_agp = { 0x20, 0x1f000207, 0xff000107, 0x00000200, 0x0202 };
static const ati_pci_caps_t ragelt_agp  = { 0x10, 0x07000203, 0xff000303, 0, 0x0601 };
static const ati_pci_caps_t agp_only    = { 0x10, 0x07000201, 0xff000301, 0, 0 };
static const ati_pci_caps_t pm_only     = { 0, 0, 0, 0, 0x0602 };
static const ati_pci_caps_t no_d1_d2    = { 0, 0, 0, 0, 0x0002 };
/* A PCI board as the Mach64 describes one: no AGP revision, but the
   command's bits set. */
static const ati_pci_caps_t pci_mach64 = { 0, 0x07000200, 0xff000300, 0, 0x0602 };
static const ati_pci_caps_t none       = { 0, 0, 0, 0, 0 };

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

int
main(void)
{
    list_tests();
    command_tests();
    power_state_tests();
    printf("ATI PCI capabilities: %u failures\n", failures);
    return failures != 0;
}
