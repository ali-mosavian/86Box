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
             "gen %02x/%02x fixed %04x rom %s/%x nvr %s 3d %d idct %d board %d bus_cntl %08x pll %08x cursor %d "
             "vblank %s panning %d dac_cursor %d conv %d ramdac %d irq %d ports %llx aux %d",
             board->internal_name, mach64->pci_id, mach64->config_chip_id, mach64->config_stat0, mach64->mem_cntl,
             mach64->dac_cntl, mach64->vram_size, mach64->pci, mach64->vlb, mach64->isa_8bit, mach64->use_block_decoded_io,
             mach64->pci_regs[MACH64_PCI_IOCONFIG], mach64->gtb_regs[0x97], mach64->gtb_regs[0x96], mach64->gtb_regs[0x95],
             mach64->gtb_regs[0x94], mach64->genena, mach64->genvs, mach64->fixed_io, card_host.rom, card_host.rom_size,
             card_host.nvr, !!mach64->gt3d, !!mach64->idct, mach64->on_board, mach64->bus_cntl, pll,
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

/* A byte from or to one of the ports card_host keeps, or -1 when the
   board gave it no handler. */
static int
host_port(uint16_t port, int val)
{
    for (int i = 0; i < card_host.io_count; i++) {
        if (card_host.io_ports[i] != port)
            continue;
        if (val < 0)
            return card_host.io_in[i](port, card_host.io_priv[i]);
        card_host.io_out[i](port, val, card_host.io_priv[i]);
        return val;
    }
    return -1;
}

/* A PLL register write through CLOCK_CNTL (block 0, 24h): PLL_ADDR in
   15:10 with PLL_WR_EN (bit 9), then PLL_DATA in 23:16. */
static void
pll_write(mach64_t *mach64, uint8_t reg, uint8_t val)
{
    mach64_ext_writeb(0x491, (reg << 2) | 0x02, mach64);
    mach64_ext_writeb(0x492, val, mach64);
}

/* In VGA modes the dot clock is the PLL's VCLK that GENMO bits 3:2 pick,
   CLOCK_SEL picking it only outside them (VT RRG 4-38): the BIOS's
   132-column modes program VCLK2 and select it there. */
static void
vga_clock_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64ct_device), BOARD(mach64vt_device), BOARD(mach64ragepro_device)
    };
    extern double cpuclock;

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        double    vclk2;
        double    got;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        pll_write(mach64, 0x02, 33);   /* PLL_REF_DIV */
        pll_write(mach64, 0x05, 0x03); /* PLL_VCLK_CNTL: VCLK from the PLL */
        pll_write(mach64, 0x06, 0x10); /* VCLK_POST_DIV: VCLK2 by 2 */
        pll_write(mach64, 0x09, 0xa0); /* VCLK2_FB_DIV */
        vclk2                 = mach64->pll_freq[2];
        mach64->crtc_gen_cntl = 0; /* VGA mode */
        mach64->svga.miscout  = 0x0b;
        mach64->svga.clock    = 0;
        mach64_recalctimings(&mach64->svga);
        got = (mach64->svga.clock > 0.0) ? (cpuclock * (double) (1ULL << 32)) / mach64->svga.clock : 0.0;
        if ((vclk2 <= 0.0) || (got < (vclk2 - 1.0)) || (got > (vclk2 + 1.0))) {
            printf("FAIL %s: a VGA mode on VCLK2 runs at %.0f Hz, not %.0f\n", cards[i].name, got, vclk2);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* Every Rage Pro clocks its modes from the extended VPLL: ATI's 4.13
   Windows 9x driver sets EXT_VPLL_EN (PLL 19h bit 2) and writes 640x480 as
   reference 31, feedback 437 (1Ah-1Ch) and post divider 8, 25.23 MHz from
   the 14.318 MHz crystal with the feedback not doubled. */
static void
ext_vpll_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } pros[] = {
        BOARD(mach64ragepro_device), BOARD(mach64ragepro_gd_onboard_device), BOARD(mach64ragexl_pci_device),
        BOARD(mach64ragelt_agp_device)
    };

    for (size_t i = 0; i < (sizeof(pros) / sizeof(pros[0])); i++) {
        mach64_t *mach64;
        double    want;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = pros[i].board;
        mach64          = pros[i].board->init(pros[i].board);
        want            = (mach64->chip->pll_ref_hz * 437.0) / (31.0 * 8.0);
        pll_write(mach64, 0x05, 0x03); /* PLL_VCLK_CNTL: VCLK from the PLL */
        pll_write(mach64, 0x06, 0x03); /* VCLK_POST_DIV: VCLK0 by 8 */
        pll_write(mach64, 0x19, 0x04); /* EXT_VPLL_CNTL: EXT_VPLL_EN */
        pll_write(mach64, 0x1a, 31);
        pll_write(mach64, 0x1b, 437 & 0xff);
        pll_write(mach64, 0x1c, (437 >> 8) << 4);
        if ((mach64->pll_freq[0] < (want - 1.0)) || (mach64->pll_freq[0] > (want + 1.0))) {
            printf("FAIL %s: the extended VPLL gives %.0f Hz, not %.0f\n", pros[i].name, mach64->pll_freq[0], want);
            failures++;
        }
        pros[i].board->close(mach64);
    }
}

/* The extended VPLL clocks the VGA CRTC's modes only with EXT_VPLL_VGA_EN
   (PLL 19h bit 3, LT Pro RRG EXT_VPLL_CNTL): without it a VGA mode on VCLK2
   takes VCLK2's own dividers, while the accelerator CRTC's VCLK2 takes the
   extended ones. */
static void
ext_vpll_vga_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } pros[] = {
        BOARD(mach64ragepro_device), BOARD(mach64ragexl_pci_device), BOARD(mach64ragelt_agp_device)
    };
    extern double cpuclock;

    for (size_t i = 0; i < (sizeof(pros) / sizeof(pros[0])); i++) {
        for (int vga_en = 0; vga_en < 2; vga_en++) {
            mach64_t *mach64;
            double    ext;
            double    own;
            double    want;
            double    got;

            memset(&card_host, 0, sizeof(card_host));
            card_host.board = pros[i].board;
            mach64          = pros[i].board->init(pros[i].board);
            ext             = (mach64->chip->pll_ref_hz * 437.0) / (31.0 * 2.0);
            own             = (mach64->chip->pll_ref_hz * 2.0 * 0xa0) / (33.0 * 2.0);
            want            = vga_en ? ext : own;
            pll_write(mach64, 0x02, 33);                   /* PLL_REF_DIV */
            pll_write(mach64, 0x05, 0x03);                 /* PLL_VCLK_CNTL: VCLK from the PLL */
            pll_write(mach64, 0x06, 0x10);                 /* VCLK_POST_DIV: VCLK2 by 2 */
            pll_write(mach64, 0x09, 0xa0);                 /* VCLK2_FB_DIV */
            pll_write(mach64, 0x19, vga_en ? 0x0c : 0x04); /* EXT_VPLL_EN, and EXT_VPLL_VGA_EN */
            pll_write(mach64, 0x1a, 31);
            pll_write(mach64, 0x1b, 437 & 0xff);
            pll_write(mach64, 0x1c, (437 >> 8) << 4);
            mach64->crtc_gen_cntl = 0; /* VGA mode */
            mach64->svga.miscout  = 0x0b;
            mach64->svga.clock    = 0;
            mach64_recalctimings(&mach64->svga);
            got = (mach64->svga.clock > 0.0) ? (cpuclock * (double) (1ULL << 32)) / mach64->svga.clock : 0.0;
            if ((got < (want - 1.0)) || (got > (want + 1.0)) || (mach64->pll_freq[2] < (ext - 1.0)) || (mach64->pll_freq[2] > (ext + 1.0))) {
                printf("FAIL %s, EXT_VPLL_VGA_EN %d: a VGA mode on VCLK2 runs at %.0f Hz and the accelerator's VCLK2 at %.0f, "
                       "not %.0f and %.0f\n",
                       pros[i].name, vga_en, got, mach64->pll_freq[2], want, ext);
                failures++;
            }
            pros[i].board->close(mach64);
        }
    }
}

/* The 4K auxiliary register aperture at BAR2, from the VT-B on: the X
   driver turns BUS_APER_REG_DIS on for the 264VTB and later and then takes
   the registers from BAR2 alone (xf86-video-mach64 atimach64.c,
   atiprobe.c). Earlier chips have no BAR2. */
static void
aux_aperture_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        int             aux;
    } cards[] = {
        { &mach64gt_device,          "mach64gt_device",          0 },
        { &mach64vt3_onboard_device, "mach64vt3_onboard_device", 1 },
        { &mach64gtb_device,         "mach64gtb_device",         1 },
        { &mach64ragepro_device,     "mach64ragepro_device",     1 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        uint32_t  bar2 = 0;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, PCI_REG_COMMAND, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, mach64);
        for (int b = 0; b < 4; b++)
            mach64_pci_write(0, PCI_REG_BAR2_BYTE0 + b, 1, (0xe0001000u >> (b * 8)) & 0xff, mach64);
        for (int b = 0; b < 4; b++)
            bar2 |= (uint32_t) mach64_pci_read(0, PCI_REG_BAR2_BYTE0 + b, 1, mach64) << (b * 8);
        if (cards[i].aux && ((bar2 != 0xe0001000u) || !mach64->aux_mapping.enable || (mach64->aux_mapping.base != 0xe0001000u) || (mach64->aux_mapping.size != 0x1000) || (mach64->aux_mapping.priv != mach64))) {
            printf("FAIL %s: BAR2 %08x, registers %s at %08x\n", cards[i].name, bar2,
                   mach64->aux_mapping.enable ? "on" : "off", mach64->aux_mapping.base);
            failures++;
        }
        if (!cards[i].aux && (bar2 || mach64->aux_mapping.enable)) {
            printf("FAIL %s: BAR2 %08x on a chip without one\n", cards[i].name, bar2);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* The VGA's vertical retrace interrupt on INTA: CR11 bit 4 clear holds it
   clear, and bit 5 set disables it (VT RRG 10-13); GENS0 bit 7 shows it
   pending (10-27). */
static void
vga_retrace_interrupt_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64gx_pci_device), BOARD(mach64vt_device), BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        svga_t   *svga;
        int       raised;
        int       disabled;
        int       cleared;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        svga            = &mach64->svga;
        /* Colour emulation, so the CRTC is at 3D5h; 3D4h is svga's, which
           card_host stands in for. */
        svga->miscout = 0x01;
        svga->crtcreg = 0x11;
        mach64_out(0x3d5, 0x10, mach64); /* armed, enabled */
        if (svga->vert_int_update) {
            svga->vert_int = 1; /* as svga sets it when the display ends */
            svga->vert_int_update(svga);
        }
        raised = card_host.inta;
        mach64_out(0x3d5, 0x30, mach64);
        disabled = card_host.inta;
        mach64_out(0x3d5, 0x00, mach64);
        cleared = card_host.inta || svga->vert_int;
        if (!raised || disabled || cleared) {
            printf("FAIL %s: retrace interrupt raised %d, disabled %d, cleared %d\n", cards[i].name, raised, !disabled,
                   !cleared);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* DAC_PDWN (DAC_CNTL bit 15) powers the internal DAC down, and the
   picture goes off as under DPMS (VT RRG 4-34); the GX's external DAC has
   no such bit. */
static void
dac_power_down_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        int             blanks;
    } cards[] = {
        { &mach64gx_pci_device, "mach64gx_pci_device", 0 },
        { &mach64ct_device,     "mach64ct_device",     1 },
        { &mach64vt_device,     "mach64vt_device",     1 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       off;
        int       on;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64->crtc_gen_cntl |= CRTC_ENABLE; /* out of reset, as the BIOS leaves it */
        mach64_ext_writeb(0x4c5, (mach64->dac_cntl >> 8) | 0x80, mach64);
        off = mach64->svga.dpms;
        mach64_ext_writeb(0x4c5, (mach64->dac_cntl >> 8) & 0x7f, mach64);
        on = !mach64->svga.dpms;
        if ((off != cards[i].blanks) || !on) {
            printf("FAIL %s: DAC_PDWN set the picture %s, and clear %s\n", cards[i].name, off ? "off" : "on",
                   on ? "on" : "off");
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* POWER_MANAGEMENT (LCD index 8) on the Rage LT Pro and the Rage XL, as
   both BIOSes' VBE 4F10h code uses it through LCD_DATA's top byte: with
   PWR_MGT_ON (0), STANDBY_NOW (28) and SUSPEND_NOW (29) read back in
   PWR_MGT_STATUS (31:30) as 1 and 2, and the display is off in either. */
static void
power_management_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64ragexl_pci_device), BOARD(mach64ragelt_agp_device)
    };
    static const struct {
        uint8_t     now;    /* LCD_DATA 31:24 written */
        uint8_t     status; /* and read */
        int         off;
        const char *state;
    } legs[] = {
        { 0x10, 0x50, 1, "standby" },
        { 0x20, 0xa0, 1, "suspend" },
        { 0x00, 0x00, 0, "on"      },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64->crtc_gen_cntl |= CRTC_ENABLE; /* out of reset, as the BIOS leaves it */
        mach64_ext_writeb(0x4a4, RAGELT_LCD_POWER_MANAGEMENT, mach64);
        mach64_ext_writeb(0x4a8, RAGELT_PWR_MGT_ON, mach64);
        for (size_t j = 0; j < (sizeof(legs) / sizeof(legs[0])); j++) {
            uint8_t status;

            mach64_ext_writeb(0x4ab, legs[j].now, mach64);
            status = mach64_ext_readb(0x4ab, mach64);
            if ((status != legs[j].status) || (mach64->svga.dpms != legs[j].off)) {
                printf("FAIL %s %s: LCD_DATA 31:24 %02x and the display %s, not %02x and %s\n", cards[i].name,
                       legs[j].state, status, mach64->svga.dpms ? "off" : "on", legs[j].status,
                       legs[j].off ? "off" : "on");
                failures++;
            }
        }
        cards[i].board->close(mach64);
    }
}

/* From the VT, 15 and 16 bpp go through the palette: each component
   through its own channel of the entry it indexes, red through the red,
   blue through the blue, as VBE 4F09h loads them apart. */
static void
hicolor_palette_tests(void)
{
    static uint32_t conv15[0x10000];
    static uint32_t conv16[0x10000];
    static const struct {
        uint8_t     bpp;
        uint16_t    color;
        int         r; /* the entries each component indexes */
        int         g;
        int         b;
        const char *name;
    } legs[] = {
        { 15, (3 << 10) | (5 << 5) | 7, 3 << 3, 5 << 3, 7 << 3, "15 bpp" },
        { 16, (3 << 11) | (5 << 5) | 7, 3 << 3, 5 << 2, 7 << 3, "16 bpp" },
    };
    mach64_t *mach64;
    svga_t   *svga;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64vt_device;
    mach64          = mach64vt_device.init(&mach64vt_device);
    svga            = &mach64->svga;
    video_15to32    = conv15;
    video_16to32    = conv16;
    svga->lut_map   = 1;
    for (int n = 0; n < 256; n++)
        svga->pallook[n] = makecol(n ^ 0x55, n ^ 0xaa, n ^ 0x0f); /* no entry grey */
    for (size_t i = 0; i < (sizeof(legs) / sizeof(legs[0])); i++) {
        const uint32_t got  = svga->conv_16to32(svga, legs[i].color, legs[i].bpp);
        const uint32_t want = makecol(getcolr(svga->pallook[legs[i].r]), getcolg(svga->pallook[legs[i].g]),
                                      getcolb(svga->pallook[legs[i].b]));

        if ((got & 0xffffff) != (want & 0xffffff)) {
            printf("FAIL %s through the palette: %06x, not %06x\n", legs[i].name, got & 0xffffff, want & 0xffffff);
            failures++;
        }
    }
    video_15to32 = video_16to32 = NULL;
    mach64vt_device.close(mach64);
}

/* MEM_CNTL's MEM_SIZE at power-on, from the GT-B: 512K steps to 4 MB, 1 MB
   steps to 8 MB and 2 MB steps to 16 MB, so 2, 4, 8 and 16 MB are 3, 7, Bh
   and Fh. A Rage Pro, XL or LT Pro BIOS that does not size the memory at
   POST decodes it so for VBE 4F00h. */
static void
mem_size_tests(void)
{
    static const struct {
        int     mb;
        uint8_t size;
    } sizes[] = {
        { 2,  0x3 },
        { 4,  0x7 },
        { 8,  0xb },
        { 16, 0xf }
    };

    for (size_t i = 0; i < (sizeof(sizes) / sizeof(sizes[0])); i++) {
        mach64_t *mach64;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board  = &mach64ragepro_device;
        card_host.memory = sizes[i].mb;
        mach64           = mach64ragepro_device.init(&mach64ragepro_device);
        if ((mach64->mem_cntl & 0xf) != sizes[i].size) {
            printf("FAIL %d MB: MEM_SIZE %xh, not %xh\n", sizes[i].mb, mach64->mem_cntl & 0xf, sizes[i].size);
            failures++;
        }
        mach64ragepro_device.close(mach64);
    }
}

/* With CRTC_RW_SELECT (LCD_GEN_CTRL 27) the Rage LT Pro's accelerator CRTC
   registers are the second CRTC's, OVR_CLR (block 0, 40h) among them: the
   BIOS's VBE 4F04h saves and restores both sets. */
static void
lt_second_crtc_tests(void)
{
    mach64_t *mach64;
    uint32_t  second;
    uint32_t  first;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64ragelt_agp_device;
    mach64          = mach64ragelt_agp_device.init(&mach64ragelt_agp_device);
    mach64_ext_writeb(0x4a4, RAGELT_LCD_GEN_CTRL, mach64);
    mach64_ext_writeb(0x4ab, RAGELT_CRTC_RW_SELECT >> 24, mach64);
    mach64_ext_writel(0x440, 0x12345678, mach64); /* OVR_CLR */
    second = mach64_ext_readl(0x440, mach64);
    mach64_ext_writeb(0x4ab, 0, mach64);
    first = mach64_ext_readl(0x440, mach64);
    if ((second != 0x12345678) || (first != 0)) {
        printf("FAIL LT Pro OVR_CLR: %08x under CRTC_RW_SELECT and %08x without, not 12345678 and 0\n", second, first);
        failures++;
    }
    mach64ragelt_agp_device.close(mach64);
}

/* GDC 6 bit 0, graphics or alphanumeric, picks the renderer: a change of
   it recalculates the timings, as the VGA core's own GDC write does. The
   memory map (3:2) alone does not. */
static void
gdc6_tests(void)
{
    static const struct {
        uint8_t     val;
        int         recalcs;
        const char *name;
    } legs[] = {
        { 0x01, 1, "graphics"       },
        { 0x05, 0, "the memory map" },
        { 0x04, 1, "alphanumeric"   },
    };
    mach64_t *mach64;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board      = &mach64vt_device;
    mach64               = mach64vt_device.init(&mach64vt_device);
    mach64->svga.gdcaddr = 6;
    for (size_t i = 0; i < (sizeof(legs) / sizeof(legs[0])); i++) {
        card_host.recalcs = 0;
        mach64_out(0x3cf, legs[i].val, mach64);
        if (card_host.recalcs != legs[i].recalcs) {
            printf("FAIL GDC 6 %s: %d recalculations, not %d\n", legs[i].name, card_host.recalcs, legs[i].recalcs);
            failures++;
        }
    }
    mach64vt_device.close(mach64);
}

/* The 113-49801-101 Rage Pro BIOSes write MEM_SIZE 0Bh (8 MB) at POST
   without sizing the memory, and their VBE functions take it: with either,
   the card has 8 MB whatever the memory option says, their entries' limits
   holding it from below and above. Another BIOS keeps the option. */
static void
bios_memory_tests(void)
{
    static const struct {
        const char *bios;
        int         option;
        uint32_t    mb;
        uint8_t     size; /* MEM_SIZE */
    } legs[] = {
        { "113_49801_101_2000", 2,  8, 0xb },
        { "113_49801_101_1998", 4,  8, 0xb },
        { "113_49801_101_2000", 16, 8, 0xb },
        { "turbo_3_091",        2,  2, 0x3 },
    };

    for (size_t i = 0; i < (sizeof(legs) / sizeof(legs[0])); i++) {
        mach64_t *mach64;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board  = &mach64ragepro_device;
        card_host.bios   = legs[i].bios;
        card_host.memory = legs[i].option;
        mach64           = mach64ragepro_device.init(&mach64ragepro_device);
        if ((mach64->vram_size != legs[i].mb) || ((mach64->mem_cntl & 0xf) != legs[i].size)) {
            printf("FAIL %s with %d MB chosen: %u MB, MEM_SIZE %xh, not %u MB and %xh\n", legs[i].bios, legs[i].option,
                   mach64->vram_size, mach64->mem_cntl & 0xf, legs[i].mb, legs[i].size);
            failures++;
        }
        mach64ragepro_device.close(mach64);
    }
}

/* BUS_HOST_ERR_INT (BUS_CNTL 23) reads its status, a written 1
   acknowledges it and a 0 leaves it, and with BUS_HOST_ERR_INT_EN (22) it
   holds INTA (RRG-G02700 4-8). */
static void
bus_error_ack_tests(void)
{
    mach64_t *mach64;
    uint8_t   byte2;
    int       kept;
    int       held;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64vt_device;
    mach64          = mach64vt_device.init(&mach64vt_device);
    byte2           = (mach64->bus_cntl >> 16) & 0x7f;
    mach64_ext_writeb(0x4a2, byte2 | 0x40, mach64); /* BUS_HOST_ERR_INT_EN */
    mach64->bus_cntl |= BUS_HOST_ERR_INT;           /* as a cut-short draw raises it */
    mach64_update_irqs(mach64);
    held = card_host.inta;
    mach64_ext_writeb(0x4a2, byte2 | 0x40, mach64);
    mach64_ext_writeb(0x4a0, mach64->bus_cntl & 0xff, mach64); /* another byte */
    kept = !!(mach64->bus_cntl & BUS_HOST_ERR_INT) && card_host.inta;
    mach64_ext_writeb(0x4a2, byte2 | 0xc0, mach64);
    if (!held || !kept || (mach64->bus_cntl & BUS_HOST_ERR_INT) || card_host.inta) {
        printf("FAIL BUS_HOST_ERR_INT: INTA %d, kept by a 0 %d, %s by a 1\n", held, kept,
               (mach64->bus_cntl & BUS_HOST_ERR_INT) ? "kept" : "cleared");
        failures++;
    }
    mach64vt_device.close(mach64);
}

/* OVERLAY_Y_X_LOCK, bit 31 of OVERLAY_Y_X_START and _END on the VT2 (VT-A4):
   writing either with it set locks the pair, so the overlay keeps the
   window it has; writing either with it clear unlocks them, and the next
   vertical sync takes both (RRG-G02700 5-6). */
static void
overlay_lock_tests(void)
{
    mach64_t *mach64;
    svga_t   *svga;
    int       before;
    int       locked;
    int       after;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64vt2_device;
    mach64          = mach64vt2_device.init(&mach64vt2_device);
    svga            = &mach64->svga;
    mach64_ext_writel(0x000, (10 << 16) | 20, mach64); /* OVERLAY_Y_X_START */
    mach64_ext_writel(0x004, (110 << 16) | 120, mach64);
    svga->vblank_start(svga);
    before = svga->overlay.x;
    mach64_ext_writel(0x000, 0x80000000u | (50 << 16) | 60, mach64);
    svga->vblank_start(svga);
    locked = svga->overlay.x;
    mach64_ext_writel(0x004, (150 << 16) | 160, mach64);
    svga->vblank_start(svga);
    after = svga->overlay.x;
    if ((before != 10) || (locked != 10) || (after != 50) || (svga->overlay.cur_xsize != 101)) {
        printf("FAIL OVERLAY_Y_X_LOCK: x %d, then %d locked and %d unlocked, %d wide\n", before, locked, after,
               svga->overlay.cur_xsize);
        failures++;
    }
    mach64vt2_device.close(mach64);
}

/* CRTC_ENABLE (CRTC_GEN_CNTL bit 25) clear resets the CRTC, which the
   integrated VGA shares from the CT on: no picture, CRTC_CRNT_VLINE reads
   0, and no blank or line status or interrupts (VT RRG 4-27). Its default
   is 0, so the picture is off until the BIOS sets it. The GX's VGA has a
   CRTC of its own. */
static void
crtc_reset_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        int             resets;
    } cards[] = {
        { &mach64gx_pci_device,  "mach64gx_pci_device",  0 },
        { &mach64vt_device,      "mach64vt_device",      1 },
        { &mach64ragepro_device, "mach64ragepro_device", 1 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        svga_t   *svga;
        int       off;
        int       vline;
        int       blank;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board    = cards[i].board;
        mach64             = cards[i].board->init(cards[i].board);
        svga               = &mach64->svga;
        off                = svga->dpms; /* at power-on, CRTC_ENABLE is 0 */
        svga->vtotal       = 525;
        svga->vc           = 100;
        svga->dispon       = 0;
        mach64->crtc_vline = 100;
        mach64_line_callback(svga);
        svga->vblank_start(svga);
        vline = mach64_crnt_vline(mach64);
        blank = !!(mach64_crtc_int_cntl_read(mach64) & 0x15); /* VBLANK, VBLANK_INT, VLINE_INT */
        if ((off != cards[i].resets) || ((vline == 0) != cards[i].resets) || (blank == cards[i].resets)) {
            printf("FAIL %s: with CRTC_ENABLE clear, picture %s, CRTC_CRNT_VLINE %d, status %s\n", cards[i].name,
                   off ? "off" : "on", vline, blank ? "raised" : "quiet");
            failures++;
        }
        mach64_ext_writeb(0x41f, (mach64->crtc_gen_cntl >> 24) | 0x02, mach64); /* CRTC_ENABLE */
        if (svga->dpms || (mach64_crnt_vline(mach64) != 100)) {
            printf("FAIL %s: with CRTC_ENABLE set, picture %s, CRTC_CRNT_VLINE %d\n", cards[i].name,
                   svga->dpms ? "off" : "on", mach64_crnt_vline(mach64));
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* CRTC_VLINE_INT (CRTC_INT_CNTL bit 4) as each line starts, line 0
   included: svga starts a frame's first line with its counter still at
   vtotal, and wraps it after the line callback. */
static void
vline_tests(void)
{
    static const struct {
        int vc;    /* svga's counter in the line callback */
        int vline; /* CRTC_VLINE */
        int fires;
    } lines[] = {
        { 525, 0,   1 }, /* the frame's first line */
        { 1,   1,   1 },
        { 525, 525, 0 }, /* no line 525 in a frame of 525 */
        { 2,   1,   0 },
    };
    mach64_t *mach64;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board     = &mach64vt_device;
    mach64              = mach64vt_device.init(&mach64vt_device);
    mach64->crtc_gen_cntl |= CRTC_ENABLE; /* out of reset, as the BIOS leaves it */
    mach64->svga.vtotal = 525;
    for (size_t i = 0; i < (sizeof(lines) / sizeof(lines[0])); i++) {
        mach64->crtc_int_cntl = 0;
        mach64->crtc_vline    = lines[i].vline;
        mach64->svga.vc       = lines[i].vc;
        mach64_line_callback(&mach64->svga);
        if (!!(mach64->crtc_int_cntl & 0x10) != lines[i].fires) {
            printf("FAIL CRTC_VLINE %d at svga line %d: the interrupt %s\n", lines[i].vline, lines[i].vc,
                   lines[i].fires ? "did not latch" : "latched");
            failures++;
        }
    }
    mach64vt_device.close(mach64);
}

/* The integrated VGA's sequencer index is three bits wide and its DAC
   state at 3C7h one (VT RRG 10-25, 10-29): the index keeps no bits 7:3,
   and the state reads 1 after a write to 3C7h and 0 after 3C8h, not the
   VGA's 3. */
static void
vga_width_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64ct_device), BOARD(mach64vt_device), BOARD(mach64gt_device), BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        uint8_t   state;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_out(0x3c4, 0x0a, mach64);
        card_host.svga_in = 0x03;
        state             = mach64_in(0x3c7, mach64);
        if ((card_host.svga_out_addr != 0x3c4) || (card_host.svga_out_val != 0x02) || (state != 0x01)) {
            printf("FAIL %s: sequencer index %02x, DAC state %02x, not 02 and 01\n", cards[i].name,
                   card_host.svga_out_val, state);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* DAC_CNTL carries the DDC lines (bits 24-29) on the CT, VT and 3D Rage
   alone: a write drives them and a read shows them. The GX has none (its
   RRG); on the VT3 and from the GT-B (3D Rage II to LT Pro) they are on
   GP_IO or LT_GIO, and DAC_CNTL leaves the bus alone. */
static void
dac_cntl_ddc_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        int             ddc;
    } cards[] = {
        { &mach64gx_pci_device,      "mach64gx_pci_device",      0 },
        { &mach64vt3_onboard_device, "mach64vt3_onboard_device", 0 },
        { &mach64vt_device,          "mach64vt_device",          1 },
        { &mach64gt_device,          "mach64gt_device",          1 },
        { &mach64rage2_device,       "mach64rage2_device",       0 },
        { &mach64ragepro_device,     "mach64ragepro_device",     0 },
        { &mach64ragexl_pci_device,  "mach64ragexl_pci_device",  0 },
        { &mach64ragelt_agp_device,  "mach64ragelt_agp_device",  0 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       drove;
        int       reads;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board    = cards[i].board;
        mach64             = cards[i].board->init(cards[i].board);
        card_host.ddc_sets = 0;
        mach64_ext_writeb(0x4c7, 0x24, mach64); /* DAC_CNTL 31:24: SCL driven low, SDA in 0 */
        drove = !!card_host.ddc_sets;
        reads = !!(mach64_ext_readb(0x4c7, mach64) & 0x02); /* SDA in: the idle bus's 1 */
        if ((drove != cards[i].ddc) || (reads != cards[i].ddc)) {
            printf("FAIL %s: a DAC_CNTL write %s the DDC bus, and a read %s it\n", cards[i].name,
                   drove ? "drove" : "did not drive", reads ? "showed" : "did not show");
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* CFG_VGA_DIS (CONFIG_CNTL bit 19) turns the VGA off, from the CT on: its
   ports and its memory window stop answering, and the class code, PCI
   06h's subclass and CONFIG_CHIP_ID 23:16, reads 80h (RRG-G02700 4-16,
   4-17). A BIOS sets it to make its card a secondary one. */
static void
vga_disable_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64ct_device), BOARD(mach64vt_device), BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       on;
        int       window;
        uint8_t   subclass;
        uint8_t   chip_class;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, PCI_REG_COMMAND, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, mach64);
        on = card_host.vga_ports && mach64->svga.mapping.enable;
        mach64_ext_writeb(0x4de, ((mach64->config_cntl >> 16) & 0xff) | 0x08, mach64); /* CFG_VGA_DIS */
        window     = mach64->svga.mapping.enable;
        subclass   = mach64_pci_read(0, PCI_REG_SUBCLASS, 1, mach64);
        chip_class = mach64_ext_readb(0x4e2, mach64);
        if (!on || card_host.vga_ports || window || (subclass != 0x80) || (chip_class != 0x80)) {
            printf("FAIL %s: VGA on %d; with CFG_VGA_DIS ports %d, window %d, subclass %02x, class %02x\n",
                   cards[i].name, on, card_host.vga_ports, window, subclass, chip_class);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* VGA sleep, from the VT on: the VGA answers only while GENENA (46E8h) bit
   3 and GENVS (102h) bit 0 are set, and GENVS takes writes only while
   GENENA bit 4 is set (VT RRG 10-22, 10-24). The two ports stay decoded,
   to wake it. */
static void
vga_sleep_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64vt_device), BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       awake;
        int       slept;
        int       vs_off;
        int       woke;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, PCI_REG_COMMAND, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, mach64);
        awake = card_host.vga_ports && mach64->svga.mapping.enable;
        host_port(0x46e8, 0x00); /* GENENA: video off */
        slept = !card_host.vga_ports && !mach64->svga.mapping.enable;
        host_port(0x46e8, 0x10); /* setup: GENVS writable */
        host_port(0x0102, 0x00);
        host_port(0x46e8, 0x08);
        vs_off = !card_host.vga_ports && !mach64->svga.mapping.enable;
        host_port(0x46e8, 0x10);
        host_port(0x0102, 0x01);
        host_port(0x46e8, 0x08);
        woke = card_host.vga_ports && mach64->svga.mapping.enable;
        if (!awake || !slept || !vs_off || !woke) {
            printf("FAIL %s: VGA awake %d, slept by GENENA %d, by GENVS %d, woke %d\n", cards[i].name, awake, slept,
                   vs_off, woke);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* GP_IO through sparse I/O select 1Eh, 7AECh at the 2ECh base: the VT and
   the 3D Rage have it there (VT/RAGE RRG 4-4), as do the later chips. */
static void
gp_io_sparse_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64vt_device), BOARD(mach64gt_device), BOARD(mach64gtb_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_ext_outb(0x7aec, 0x5a, mach64);
        if ((mach64->gp_io & 0xff) != 0x5a) {
            printf("FAIL %s: a write to 7AECh left GP_IO at %08x\n", cards[i].name, mach64->gp_io);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* The writable PCI COMMAND bits: the VT and the 3D Rage have no bus
   master, whose enable is "Always 0" (VT RRG 7-1); the Rage Pro has one. */
static void
pci_command_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        uint8_t         command;
    } cards[] = {
        { &mach64vt_device,      "mach64vt_device",      0x23 },
        { &mach64gt_device,      "mach64gt_device",      0x23 },
        { &mach64ragepro_device, "mach64ragepro_device", 0x27 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        uint8_t   command;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, PCI_REG_COMMAND, 1, 0x27, mach64);
        command = mach64_pci_read(0, PCI_REG_COMMAND, 1, mach64);
        if (command != cards[i].command) {
            printf("FAIL %s: PCI COMMAND reads %02x after 27h, not %02x\n", cards[i].name, command, cards[i].command);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* BUS_APER_REG_DIS (BUS_CNTL bit 4) takes the register blocks out of the
   linear aperture, whose top 2K is then memory (RRG-G03300 2-13): the chips
   with the auxiliary aperture have it, and the X driver sets it when it
   uses that aperture. The VT keeps its registers there. */
static void
aperture_register_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
        int             drops;
    } cards[] = {
        { &mach64vt_device,      "mach64vt_device",      0 },
        { &mach64ragepro_device, "mach64ragepro_device", 1 },
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       regs;
        uint32_t  memory;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, PCI_REG_COMMAND, 1, PCI_COMMAND_IO | PCI_COMMAND_MEM, mach64);
        mach64_pci_write(0, 0x13, 1, 0xe0, mach64);                        /* BAR0 at E0000000h */
        mach64_ext_writeb(0x4a3, (mach64->bus_cntl >> 24) | 0x08, mach64); /* BUS_EXT_REG_EN: block 1 too */
        mach64_ext_writeb(0x4a0, (mach64->bus_cntl & 0xff) | 0x10, mach64);
        regs   = mach64->mmio_linear_mapping.enable;
        memory = mach64->linear_mapping.size;
        if ((regs == cards[i].drops) || (memory != (cards[i].drops ? (8u << 20) : ((8u << 20) - 0x800)))) {
            printf("FAIL %s: BUS_APER_REG_DIS left the registers %s, memory %08x\n", cards[i].name,
                   regs ? "in the aperture" : "out", memory);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* PCI 40h at power-up on the chips with block I/O: bit 2, block I/O,
   follows the strap, which these boards set (VT RRG 7-4). */
static void
pci_40h_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64ct_device), BOARD(mach64vt_device), BOARD(mach64vt3_onboard_device), BOARD(mach64gt_device),
        BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        uint8_t   ioconfig;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        ioconfig        = mach64_pci_read(0, MACH64_PCI_IOCONFIG, 1, mach64);
        if (ioconfig != 0x04) {
            printf("FAIL %s: PCI 40h reads %02x at power-up, not 04\n", cards[i].name, ioconfig);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* GENENA (46E8h) and its lock, PCI 40h bit 3, which turns its decoding
   off: the VT and the 3D Rage have both (VT RRG 7-4, 10-24), as do the
   later chips. A read of GENENA has GENVS bit 0 in bit 3. */
static void
genena_tests(void)
{
    static const struct {
        const device_t *board;
        const char     *name;
    } cards[] = {
        BOARD(mach64vt_device), BOARD(mach64vt3_onboard_device), BOARD(mach64gt_device), BOARD(mach64ragepro_device)
    };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        mach64_t *mach64;
        int       locked;
        int       open;
        uint8_t   ioconfig;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = cards[i].board;
        mach64          = cards[i].board->init(cards[i].board);
        mach64_pci_write(0, MACH64_PCI_IOCONFIG, 1, 0x0c, mach64);
        ioconfig = mach64_pci_read(0, MACH64_PCI_IOCONFIG, 1, mach64);
        host_port(0x46e8, 0x18);
        locked = host_port(0x46e8, -1);
        mach64_pci_write(0, MACH64_PCI_IOCONFIG, 1, 0x04, mach64);
        host_port(0x46e8, 0x18);
        open = host_port(0x46e8, -1);
        if ((ioconfig != 0x0c) || (locked != 0x08) || (open != 0x18)) {
            printf("FAIL %s: 40h %02x, GENENA %d locked and %d open, not 0c, 8 and 24\n", cards[i].name, ioconfig, locked,
                   open);
            failures++;
        }
        cards[i].board->close(mach64);
    }
}

/* A card reset empties the FIFO: GUI_STAT reads idle after one, whatever
   was queued before. */
static void
reset_fifo_tests(void)
{
    mach64_t *mach64;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64ragepro_device;
    mach64          = mach64ragepro_device.init(&mach64ragepro_device);
    mach64_ext_writel(0x6c4, 0x12345678, mach64); /* DP_FRGD_CLR, left in the FIFO */
    mach64_reset(mach64);
    if (mach64_ext_readl(0x738, mach64) & 1) {
        printf("FAIL GUI_STAT busy after a reset\n");
        failures++;
    }
    mach64ragepro_device.close(mach64);
}

/* A guest spinning on the engine's status: a status read with no FIFO
   write since the last one runs what is queued, so it reads the engine
   idle; a single read leaves the FIFO as it is. The FIFO thread does not
   run here. */
static void
status_poll_tests(void)
{
    static const struct {
        const char     *name;
        const device_t *board;
        uint32_t        addr; /* the byte read */
        uint8_t         mask;
        uint8_t         busy; /* with one entry queued */
        uint8_t         idle;
    } polls[] = {
        { "VT FIFO_STAT",       &mach64vt_device,      0x710, 0xff, 0x01, 0x00 },
        { "VT GUI_ACTIVE",      &mach64vt_device,      0x738, 0x01, 0x01, 0x00 },
        { "VT FIFO count",      &mach64vt_device,      0x73a, 0xff, 31,   32   },
        { "Rage Pro GUI_STAT",  &mach64ragepro_device, 0x738, 0x01, 0x01, 0x00 },
        { "Rage Pro FIFO_STAT", &mach64ragepro_device, 0x710, 0xff, 0x01, 0x00 }
    };

    for (size_t i = 0; i < (sizeof(polls) / sizeof(polls[0])); i++) {
        mach64_t *mach64;
        uint8_t   first;
        uint8_t   second;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = polls[i].board;
        mach64          = polls[i].board->init(polls[i].board);
        mach64_ext_writel(0x6c4, 0x12345678, mach64); /* DP_FRGD_CLR, left in the FIFO */
        first  = mach64_ext_readb(polls[i].addr, mach64) & polls[i].mask;
        second = mach64_ext_readb(polls[i].addr, mach64) & polls[i].mask;
        if ((first != polls[i].busy) || (second != polls[i].idle) || (mach64->fifo_read_idx != mach64->fifo_write_idx)) {
            printf("FAIL %s: %02x then %02x, %d queued, not %02x then %02x and none\n", polls[i].name, first, second,
                   (int) (mach64->fifo_write_idx - mach64->fifo_read_idx), polls[i].busy, polls[i].idle);
            failures++;
        }
        polls[i].board->close(mach64);
    }
}

/* A 4 bpp line of the accelerator CRTC (CRTC_PIX_WIDTH 1, RRG 3-20): two pixels a byte, the high nibble first, or the
   low one with CRTC_BYTE_PIX_ORDER (CRTC_GEN_CNTL 11), each through the palette entry DAC_MASK leaves of it; a line
   of H_DISP 7, 64 pixels, steps 32 bytes. */
static void
scanout_4bpp_tests(void)
{
    static const struct {
        uint32_t order;
        uint8_t  mask;
        uint8_t  want[4]; /* the palette entries of pixels 0 to 3 */
    } legs[] = {
        { 0,        0xff, { 0x1, 0xc, 0x9, 0xa } },
        { 1u << 11, 0xff, { 0xc, 0x1, 0xa, 0x9 } },
        { 0,        0x07, { 0x1, 0x4, 0x1, 0x2 } }
    };
    static uint32_t pixels[2048];
    static bitmap_t bitmap;

    for (size_t i = 0; i < (sizeof(legs) / sizeof(legs[0])); i++) {
        mach64_t *mach64;
        svga_t   *svga;
        int       wrong = 0;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board           = &mach64vt_device;
        mach64                    = mach64vt_device.init(&mach64vt_device);
        svga                      = &mach64->svga;
        mach64->crtc_gen_cntl     = CRTC_ENABLE | (3u << 24) | (BPP_4 << 8) | legs[i].order;
        mach64->crtc_h_total_disp = (7u << 16) | 20u;
        mach64_recalctimings(svga);
        for (int n = 0; n < 16; n++)
            svga->pallook[n] = 0xff000000u | (uint32_t) (n * 0x0a0b0c); /* no I4 grey */
        svga->map8                = svga->pallook;
        svga->dac_mask            = legs[i].mask;
        svga->vram[0x100]         = 0x1c;
        svga->vram[0x101]         = 0x9a;
        bitmap.line[0]            = pixels;
        monitors[0].target_buffer = &bitmap;
        svga->displine            = 0;
        svga->y_add = svga->x_add = 0;
        svga->fullchange          = 1;
        svga->memaddr             = 0x100;
        for (int x = 0; x < 2048; x++)
            pixels[x] = 0x5a5a5a5au;
        svga->render(svga);
        for (int x = 0; x < 4; x++)
            wrong += pixels[x] != svga->pallook[legs[i].want[x]];
        wrong += (pixels[4] != svga->pallook[0]) + (pixels[63] != svga->pallook[0]) + (pixels[64] != 0x5a5a5a5au);
        if (wrong || (svga->memaddr != 0x120)) {
            printf("FAIL 4 bpp leg %zu: %d pixels wrong (%08x %08x %08x %08x), memaddr %x\n", i, wrong, pixels[0],
                   pixels[1], pixels[2], pixels[3], svga->memaddr);
            failures++;
        }
        mach64vt_device.close(mach64);
    }
}

/* The accelerator CRTC's line is CRTC_PITCH units of 8 pixels, and it starts CRTC_OFFSET qwords in (RRG 3-23). At 4 bpp
   a unit is 4 bytes, so an odd pitch is a whole number of dwords but not of qwords: svga counts that line and its start
   in bytes (FLAG_NO_SHIFT3), the other depths in qwords. */
static void
crtc_pitch_tests(void)
{
    static const struct {
        uint32_t    bpp;
        uint32_t    line; /* bytes, for a pitch of 5 */
        const char *name;
    } legs[] = {
        { BPP_4,  5 * 4,  "4 bpp"  },
        { BPP_8,  5 * 8,  "8 bpp"  },
        { BPP_16, 5 * 16, "16 bpp" },
    };
    mach64_t *mach64;
    svga_t   *svga;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board = &mach64vt_device;
    mach64          = mach64vt_device.init(&mach64vt_device);
    svga            = &mach64->svga;
    for (size_t i = 0; i < (sizeof(legs) / sizeof(legs[0])); i++) {
        uint32_t line;
        uint32_t start;

        mach64->crtc_gen_cntl  = CRTC_ENABLE | (3u << 24) | (legs[i].bpp << 8);
        mach64->crtc_off_pitch = (5u << 22) | 3; /* pitch 5, offset 3 qwords */
        mach64_recalctimings(svga);
        line  = (svga->adv_flags & FLAG_NO_SHIFT3) ? (uint32_t) svga->rowoffset : ((uint32_t) svga->rowoffset << 3);
        start = (svga->adv_flags & FLAG_NO_SHIFT3) ? svga->memaddr_latch : (svga->memaddr_latch << 2);
        if ((line != legs[i].line) || (start != 24)) {
            printf("FAIL %s: a line of %u bytes from byte %u, not %u from 24\n", legs[i].name, line, start, legs[i].line);
            failures++;
        }
        if ((mach64_crtc_line_bytes(svga) != line) || (mach64_crtc_start_bytes(svga) != start)) {
            printf("FAIL %s: the card takes a line of %u bytes from byte %u, svga %u from %u\n", legs[i].name,
                   mach64_crtc_line_bytes(svga), mach64_crtc_start_bytes(svga), line, start);
            failures++;
        }
    }
    mach64vt_device.close(mach64);
}

/* Every board with a 3D engine compiles its triangle pipeline's spans by default, where gfx3d compiles them at all. */
static void
recompiler_tests(void)
{
    for (size_t i = 0; i < (sizeof(boards) / sizeof(boards[0])); i++) {
        mach64_t *mach64;

        memset(&card_host, 0, sizeof(card_host));
        card_host.board = boards[i].board;
        mach64          = boards[i].board->init(boards[i].board);
        if (mach64->gt3d && (mach64->recompiler != ATI_HAVE_RECOMPILER)) {
            printf("FAIL %s: recompiler %d\n", boards[i].name, mach64->recompiler);
            failures++;
        }
        boards[i].board->close(mach64);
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
    ext_vpll_tests();
    vga_clock_tests();
    ext_vpll_vga_tests();
    aux_aperture_tests();
    pci_command_tests();
    gp_io_sparse_tests();
    vga_disable_tests();
    vga_sleep_tests();
    dac_cntl_ddc_tests();
    vga_width_tests();
    vline_tests();
    crtc_reset_tests();
    overlay_lock_tests();
    bus_error_ack_tests();
    vga_retrace_interrupt_tests();
    dac_power_down_tests();
    power_management_tests();
    hicolor_palette_tests();
    mem_size_tests();
    lt_second_crtc_tests();
    gdc6_tests();
    bios_memory_tests();
    pci_40h_tests();
    aperture_register_tests();
    genena_tests();
    reset_fifo_tests();
    status_poll_tests();
    recompiler_tests();
    scanout_4bpp_tests();
    crtc_pitch_tests();
    printf("Mach64 card: %s\n", failures ? "checks failed" : "all checks passed");
    return failures ? 1 : 0;
}
