/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Mach64 card as a whole: each board made through its
 *          device_t, against stand-ins for the 86Box services it calls
 *          (vid_ati_mach64_card_host.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdlib.h>
#include <string.h>
#include "../../../src/video/ati/vid_ati_mach64.h"
#include "vid_ati_mach64_card_host.h"

static int failures;

/* What a board's init leaves the card as: its identity, straps, memory,
   bus, ROM and NVR, and the engines it has. */
static void
card_describe(const device_t *board, char *out, size_t size)
{
    mach64_t   *mach64;
    uint32_t    pll    = 0;
    uint64_t    ports  = 0;
    const char *vblank = "none";

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = board;
    mach64          = board->init(board);
    for (int i = 0; i < 16; i++)
        pll = (pll * 31u) + mach64->pll_regs[i];
    if (mach64->svga.vblank_start == mach64gx_vblank_start)
        vblank = "gx";
    else if (mach64->svga.vblank_start == mach64_vblank_start)
        vblank = "crtc";
    for (int i = 0; i < card_host.io_count; i++)
        ports = (ports << 16) | card_host.io_ports[i];
    snprintf(out, size,
             "%s: pci %04x chip %08x stat0 %08x mem %08x dac %08x %d MB bus %d%d%d io %d p40 %02x sub %02x%02x%02x%02x "
             "gen %02x/%02x fixed %04x rom %s/%x nvr %s 3d %d timing %d idct %d board %d bus_cntl %08x pll %08x cursor %d "
             "vblank %s panning %d dac_cursor %d conv %d ramdac %d irq %d ports %llx aux %d",
             board->internal_name, mach64->pci_id, mach64->config_chip_id, mach64->config_stat0, mach64->mem_cntl,
             mach64->dac_cntl, mach64->vram_size, mach64->pci, mach64->vlb, mach64->isa_8bit, mach64->use_block_decoded_io,
             mach64->pci_regs[MACH64_PCI_IOCONFIG], mach64->gtb_regs[0x97], mach64->gtb_regs[0x96], mach64->gtb_regs[0x95],
             mach64->gtb_regs[0x94], mach64->genena, mach64->genvs, mach64->fixed_io, card_host.rom, card_host.rom_size,
             card_host.nvr, !!mach64->gt3d, !!mach64->timing, !!mach64->idct, mach64->on_board, mach64->bus_cntl, pll,
             card_host.svga_dac_cursor, vblank, !!(mach64->svga.adv_flags & FLAG_PANNING_ATI),
             !!mach64->svga.dac_hwcursor_draw, !!mach64->svga.conv_16to32, !!mach64->svga.ramdac, mach64->isa_irq,
             (unsigned long long) ports, !!mach64->aux_mapping.priv);
    board->close(mach64);
}

#define BOARD(d) \
    {            \
        &d, #d   \
    }

/* Every board, in the order of vid_ati_mach64_card_boards.h. */
static const struct {
    const device_t *board;
    const char     *name;
} boards[] = {
    BOARD(mach64gx_isa_device), BOARD(mach64gx_vlb_device), BOARD(mach64gx_vlb_onboard_device),
    BOARD(mach64gx_xpression_vlb_device), BOARD(mach64gx_pci_device), BOARD(mach64gx_pci_onboard_device),
    BOARD(mach64ct_device), BOARD(mach64ct_onboard_device), BOARD(mach64vt_device), BOARD(mach64vt2_device),
    BOARD(mach64vt3_onboard_device), BOARD(mach64gt_device), BOARD(mach64gt_onboard_device), BOARD(mach64rage2_device),
    BOARD(mach64rage2_onboard_device), BOARD(mach64gtb_device), BOARD(mach64gtb_onboard_device), BOARD(mach64gtc_device),
    BOARD(mach64gtc_agp_device), BOARD(mach64ragepro_device), BOARD(mach64ragepro_pci_device),
    BOARD(mach64ragepro_onboard_device), BOARD(mach64ragepro_gd_onboard_device), BOARD(mach64ragexl_pci_device),
    BOARD(mach64ragelt_agp_device)
};

/* What each board made when the chips moved into their own definitions:
   the boards' identity, straps, ROM and NVR are the device's to set,
   whatever the code that sets them. --describe prints the lines anew. */
static const char *const made_by[] = {
#include "vid_ati_mach64_card_boards.h"
};

static void
board_tests(void)
{
    char made[1024];

    for (size_t i = 0; i < (sizeof(boards) / sizeof(boards[0])); i++) {
        card_describe(boards[i].board, made, sizeof(made));
        if ((i >= (sizeof(made_by) / sizeof(made_by[0]))) || strcmp(made, made_by[i])) {
            printf("FAIL %s\n  made:     %s\n  expected: %s\n", boards[i].name, made,
                   (i < (sizeof(made_by) / sizeof(made_by[0]))) ? made_by[i] : "(nothing)");
            failures++;
        }
    }
}

int
main(int argc, char **argv)
{
    if ((argc > 1) && !strcmp(argv[1], "--describe")) {
        char made[1024];

        for (size_t i = 0; i < (sizeof(boards) / sizeof(boards[0])); i++) {
            card_describe(boards[i].board, made, sizeof(made));
            printf("    \"%s\",\n", made);
        }
        return 0;
    }
    board_tests();
    printf("Mach64 card: %s\n", failures ? "checks failed" : "all checks passed");
    return failures ? 1 : 0;
}
