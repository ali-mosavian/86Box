/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Regression for BIOS CRT detection through the on-chip DAC
 *          comparator.
 *
 * Authors: Cacodemon345, Ali Mosavian
 *
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 Ali Mosavian.
 */
#undef NDEBUG
#include <assert.h>
#include "../../../src/video/ati/vid_ati_mach64.h"
static uint8_t sense;
static int     reads;
uint8_t
svga_in(uint16_t port, void *priv)
{
    assert(port == 0x3c2);
    assert(priv != NULL);
    reads++;
    return sense;
}
int
main(void)
{
    mach64_t                   card    = { 0 };
    const mach64_chip_t *const chips[] = { &mach64ct_chip, &mach64vt_chip, &mach64vt2_chip, &mach64vt3_chip, &rage2p_chip };
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
        card.chip     = chips[i];
        card.dac_cntl = 0x0000010c;
        sense         = 0x10;
        assert(mach64_dac_cntl_low(&card) == 0x8c);
        /* A write cannot pin the read-only comparator high. */
        card.dac_cntl |= 0x80;
        sense = 0;
        assert(mach64_dac_cntl_low(&card) == 0x0c);
    }
    /* GX uses its external RAMDAC; leave its control bits alone. */
    card.chip     = &mach64gx_chip;
    card.dac_cntl = 0x85;
    reads         = 0;
    assert(mach64_dac_cntl_low(&card) == 0x85);
    assert(reads == 0);
    puts("Mach64 DAC monitor detection: all checks passed");
    return 0;
}
