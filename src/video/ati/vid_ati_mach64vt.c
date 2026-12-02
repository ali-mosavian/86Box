/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 VT (264VT), VT2 and the on-board VT3 (264VT-B), and their boards.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *          Ali Mosavian
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 *          Copyright 2026 Ali Mosavian.
 */

#include "vid_ati_mach64.h"

/* The mach64 VT (264VT). */
const mach64_chip_t mach64vt_chip = {
    /* Identity */
    .pci_device       = 0x5654,
    .config_chip_id   = 0x08005654,
    .mem_cntl         = MACH64_MEM_CNTL_NONE,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x23,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_NONE,
    .pci_40h_kept     = 0,
    .rom_bar_64k      = 0,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_LE,
    .gtb_regs         = 0,
    .mpp              = 1,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xbf00e10c,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0055000a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VT,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_VT,
    .ddc              = MACH64_DDC_DAC_CNTL,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 0,
    .sc_x_bits        = 13,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_NONE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_VT,
    .overlay_lock     = 0,
};

/* The mach64 VT2 (264VT, rev. A4). */
const mach64_chip_t mach64vt2_chip = {
    /* Identity */
    .pci_device       = 0x5654,
    .config_chip_id   = 0x40005654,
    .mem_cntl         = MACH64_MEM_CNTL_NONE,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x23,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_NONE,
    .pci_40h_kept     = 0,
    .rom_bar_64k      = 0,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_LE,
    .gtb_regs         = 0,
    .mpp              = 1,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xbf00e10c,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0055000a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VT,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_VT,
    .ddc              = MACH64_DDC_DAC_CNTL,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 0,
    .sc_x_bits        = 13,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_NONE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_VT,
    .overlay_lock     = 1,
};

/* The mach64 VT3 (264VT-B, on-board). */
const mach64_chip_t mach64vt3_chip = {
    /* Identity */
    .pci_device       = 0x5655,
    .config_chip_id   = 0x9a005655,
    .mem_cntl         = MACH64_MEM_CNTL_NONE,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_BAR,
    .pci_40h_kept     = 1,
    .rom_bar_64k      = 0,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_4K,
    .gtb_regs         = 0,
    .mpp              = 1,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0055028a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_VT3,
    .ddc              = MACH64_DDC_GP_IO_VT3,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 1,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_NONE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_VTB,
    .overlay_lock     = 0,
};


/* The VT family's boards: CFG_MEM_TYPE 4, and the CFG_VGA_EN strap, VGA on
   (VT/RAGE RRG 4-18); the NVR and ROM of an add-in card, none on board,
   where the system BIOS holds the card's. */
static void *
mach64vt_board_init(const device_t *info, const mach64_chip_t *chip, char *nvr, const char *rom)
{
    mach64_t *mach64 = mach64_device_init(info, chip);

    mach64->config_stat0 = 4 | (1 << 4);
    if (rom) {
        ati_eeprom_load(&mach64->eeprom, nvr, 1);
        mach64_device_rom(mach64, rom, 0x8000);
    }
    return mach64_device_ready(mach64);
}

static void *
mach64vt_chip_init(const device_t *info)
{
    return mach64vt_board_init(info, &mach64vt_chip, "mach64vt1.nvr", BIOS_ROMVT_PATH);
}

static void *
mach64vt2_chip_init(const device_t *info)
{
    return mach64vt_board_init(info, &mach64vt2_chip, "mach64vt.nvr", BIOS_ROMVT2_PATH);
}

static void *
mach64vt3_chip_init(const device_t *info)
{
    return mach64vt_board_init(info, &mach64vt3_chip, NULL, NULL);
}

static int
mach64vt_available(void)
{
    return rom_present(BIOS_ROMVT_PATH);
}

static int
mach64vt2_available(void)
{
    return rom_present(BIOS_ROMVT2_PATH);
}

static const device_config_t mach64vt2_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 4,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

const device_t mach64vt_device = {
    .name          = "ATI Mach64VT",
    .internal_name = "mach64vt",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = mach64vt_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64vt_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};

const device_t mach64vt2_device = {
    .name          = "ATI Mach64VT2",
    .internal_name = "mach64vt2",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = mach64vt2_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64vt2_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64vt2_config
};

const device_t mach64vt3_onboard_device = {
    .name          = "ATI Mach64VT3 (On-Board)",
    .internal_name = "mach64vt3_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = mach64vt3_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};
