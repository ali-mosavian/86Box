/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI 3D Rage (264GT), 3D Rage II, II+ and IIC (264GT-B), and their boards.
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

/*
 * The 3D Rage family shares the draw engine and front-end scaler. The
 * original GT-A2 uses the VT-style video registers and EDO DRAM. GT-B
 * adds the separate scaler buffers and register aperture; Rage II retains
 * the GT PCI ID, while the II+ DVD identifies as GU and uses SGRAM.
 */
const mach64_chip_t rage_chip = {
    /* Identity */
    .pci_device       = 0x4754,
    .config_chip_id   = 0x40004754,
    .mem_cntl         = MACH64_MEM_CNTL_GT,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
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
    .engine3d         = MACH64_3D_RAGE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_VT,
    .overlay_lock     = 0,
};

/* The 3D Rage II (264GT-B, GT PCI ID). */
const mach64_chip_t rage2_chip = {
    /* Identity */
    .pci_device       = 0x4754,
    .config_chip_id   = 0x9a004754,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_REGS,
    .pci_40h_kept     = 1,
    .rom_bar_64k      = 1,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_4K,
    .gtb_regs         = 1,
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
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_GTB,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_RAGE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

/* The 3D Rage II+ DVD (264GT-B). */
const mach64_chip_t rage2p_chip = {
    /* Identity */
    .pci_device       = 0x4755,
    .config_chip_id   = 0x9a004755,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_REGS,
    .pci_40h_kept     = 1,
    .rom_bar_64k      = 1,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_4K,
    .gtb_regs         = 1,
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
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_GTB,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_RAGE,
    .fifo             = MACH64_FIFO_48,
    .busmaster        = MACH64_BM_NONE,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

/* The 3D Rage IIC (PCI PQFP), "GV". Midway TouchMaster II's kernel only
   attaches to this ID. ATI PRG Appendix B BIOS ASIC code 473Ah: IIC, not
   II+ (479Ah). */
const mach64_chip_t rage2c_chip = {
    /* Identity */
    .pci_device       = 0x4756,
    .config_chip_id   = 0x3a004756,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_REGS,
    .pci_40h_kept     = 1,
    .rom_bar_64k      = 1,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_4K,
    .gtb_regs         = 1,
    .mpp              = 1,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0155028a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_GTB,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_RAGE,
    .fifo             = MACH64_FIFO_128,
    .busmaster        = MACH64_BM_IIC,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

/* The AGP IIC, "GZ": PCI-66/FRAME only (AMD article 18872), so it has
   neither the Pro's AGP capability nor its texture/setup engine. */
const mach64_chip_t rage2c_agp_chip = {
    /* Identity */
    .pci_device       = 0x475a,
    .config_chip_id   = 0x3a00475a,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x20,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .bar2             = MACH64_BAR2_REGS,
    .pci_40h_kept     = 1,
    .rom_bar_64k      = 1,
    /* Registers */
    .config_ct        = 1,
    .blk1             = 1,
    .be_regs          = MACH64_BE_REGS_4K,
    .gtb_regs         = 1,
    .mpp              = 1,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0155028a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_GTB,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_3BIT,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 0,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_RAGE,
    .fifo             = MACH64_FIFO_128,
    .busmaster        = MACH64_BM_IIC,
    .i2c_engine       = 0,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};


/* The 3D Rage family's boards: CFG_MEM_TYPE, EDO DRAM (4) or SGRAM (5),
   and the CFG_VGA_EN strap; an add-in card's NVR and ROM, or an on-board
   one's NVR, its video BIOS being part of the system BIOS. */
static void *
rage_board_init(const device_t *info, const mach64_chip_t *chip, uint32_t mem_type, char *nvr, char *onboard_nvr, const char *rom,
                int rom_size)
{
    mach64_t *mach64 = mach64_device_init(info, chip);

    mach64->config_stat0 = mem_type | (1 << 4);
    if (info->local & MACH64_FLAG_ONBOARD)
        ati_eeprom_load(&mach64->eeprom, onboard_nvr, 1);
    else {
        ati_eeprom_load(&mach64->eeprom, nvr, 1);
        mach64_device_rom(mach64, rom, rom_size);
    }
    return mach64_device_ready(mach64);
}

/* The 3D Rage IIC's boards: CFG_MEM_TYPE goes with the BIOS chosen, the
   block I/O is the user's (Midway TouchMaster II's kernel hard-codes
   D800h), and the card's own BIOS is 32K at the bottom of a 27C512. */
static void *
rage2c_board_init(const device_t *info, const mach64_chip_t *chip, char *nvr)
{
    mach64_t   *mach64 = mach64_device_init(info, chip);
    const char *bios   = device_get_config_bios("bios_ver");

    mach64->config_stat0 = device_get_bios_local(info, bios) | (1 << 4);
    mach64->fixed_io     = device_get_config_hex16("fixed_io") & 0xff00;
    ati_eeprom_load(&mach64->eeprom, nvr, 1);
    mach64_device_rom(mach64, device_get_bios_file(info, bios, 0), 0x8000);
    return mach64_device_ready(mach64);
}

static void *
rage_chip_init(const device_t *info)
{
    return rage_board_init(info, &rage_chip, 4, "mach64rage.nvr", "mach64rage_onboard.nvr", BIOS_ROMGT_PATH, 0x8000);
}

static void *
rage2_chip_init(const device_t *info)
{
    return rage_board_init(info, &rage2_chip, 4, "mach64rage2.nvr", "mach64rage2_onboard.nvr", BIOS_ROMRAGE2_PATH, 0x8000);
}

static void *
rage2p_chip_init(const device_t *info)
{
    /* ARS2D is 36K, 48h blocks of 512 bytes by its PCI data structure. */
    return rage_board_init(info, &rage2p_chip, 5, "mach64rage2p_ars2d.nvr", "mach64rage2p_onboard.nvr", BIOS_ROMGTB_PATH, 0x9000);
}

static void *
rage2c_chip_init(const device_t *info)
{
    return rage2c_board_init(info, &rage2c_chip, "mach64rage2c.nvr");
}

static void *
rage2c_agp_chip_init(const device_t *info)
{
    return rage2c_board_init(info, &rage2c_agp_chip, "mach64rage2c_agp.nvr");
}

static int
mach64gt_available(void)
{
    return rom_present(BIOS_ROMGT_PATH);
}

static int
mach64rage2_available(void)
{
    return rom_present(BIOS_ROMRAGE2_PATH);
}

static int
mach64gtb_available(void)
{
    return rom_present(BIOS_ROMGTB_PATH);
}

static const device_config_t mach64gtb_config[] = {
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
            { .description = "8 MB", .value = 8 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "render_threads",
        .description    = "Render threads",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1", .value = 1 },
            { .description = "2", .value = 2 },
            { .description = "4", .value = 4 },
            { .description = ""              }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

/* The Rage IIC's, the GT-B's plus its BIOS and a fixed block I/O base. */
static const device_config_t mach64gtc_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_61801_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-61801-101 (2000/01/12, BK3.11a)",
                .internal_name = "113_61801_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_61801_PATH, "" }
            },
            {
                .name          = "113-38816-100 (1998/08/21, BK3.10.1)",
                .internal_name = "113_38816_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 5,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_38816_PATH, "" }
            },
            {
                .name          = "113-40605-102 (1998/10/27, BK3.10.1, EDO)",
                .internal_name = "113_40605_102",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_40605_PATH, "" }
            },
            {
                .name          = "113-40606-102 (1998/10/29, BK3.10.1, EDO)",
                .internal_name = "113_40606_102",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_40606_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8, /* Midway TouchMaster II 3.0x keeps images above 4 MB */
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = "8 MB", .value = 8 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "render_threads",
        .description    = "Render threads",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1", .value = 1 },
            { .description = "2", .value = 2 },
            { .description = "4", .value = 4 },
            { .description = ""              }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "fixed_io",
        .description    = "I/O base",
        .type           = CONFIG_HEX16,
        .default_string = NULL,
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "Assigned by the BIOS",          .value = 0x0000 },
            { .description = "D800h (Midway TouchMaster II)", .value = 0xd800 },
            { .description = ""                                               }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

/* Rage IIC PQFP on the AGP connector, using PCI-66 transfers. */
static const device_config_t mach64gtc_agp_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_52805_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-52805-101 (1999/11/23, BK3.11, SDRAM)",
                .internal_name = "113_52805_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_52805_PATH, "" }
            },
            {
                .name          = "113-48301-100 (1998/02/19, BK3.10.0, EDO)",
                .internal_name = "113_48301_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48301_PATH, "" }
            },
            {
                .name          = "113-48301-100 alternate (1998/02/19, BK3.10.0, EDO)",
                .internal_name = "113_48301_100_alt",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48301_ALT_PATH, "" }
            },
            {
                .name          = "113-48303-100 (1998/03/04, BK3.10.0, EDO)",
                .internal_name = "113_48303_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48303_PATH, "" }
            },
            {
                .name          = "113-49302-100 (1998/09/08, BK3.10.1, SDRAM)",
                .internal_name = "113_49302_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_49302_PATH, "" }
            },
            {
                .name          = "113-EV200-H00 evaluation (1998/06/11, BK3.10.1, EDO)",
                .internal_name = "113_ev200_h00",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_EV200_PATH, "" }
            },
            {
                .name          = "113-EV205-S00 evaluation (1998/07/29, BK3.10.1, SDRAM)",
                .internal_name = "113_ev205_s00",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_EV205_PATH, "" }
            },
            {
                .name          = "EDO single cycle (1998/09/23, BK3.10.1/3.096)",
                .internal_name = "edo_3096",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_EDO_3096_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8, /* Midway TouchMaster II 3.0x keeps images above 4 MB */
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = "8 MB", .value = 8 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "render_threads",
        .description    = "Render threads",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1", .value = 1 },
            { .description = "2", .value = 2 },
            { .description = "4", .value = 4 },
            { .description = ""              }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "fixed_io",
        .description    = "I/O base",
        .type           = CONFIG_HEX16,
        .default_string = NULL,
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "Assigned by the BIOS",          .value = 0x0000 },
            { .description = "D800h (Midway TouchMaster II)", .value = 0xd800 },
            { .description = ""                                               }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

static const device_config_t mach64gtb_onboard_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "render_threads",
        .description    = "Render threads",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1", .value = 1 },
            { .description = "2", .value = 2 },
            { .description = "4", .value = 4 },
            { .description = ""              }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

const device_t mach64gt_device = {
    .name          = "ATI 3D Rage",
    .internal_name = "mach64_rage",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = rage_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gt_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64gt_onboard_device = {
    .name          = "ATI 3D Rage (On-Board)",
    .internal_name = "mach64_rage_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = rage_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64rage2_device = {
    .name          = "ATI 3D Rage II",
    .internal_name = "mach64_rage2",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = rage2_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64rage2_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_config
};

const device_t mach64rage2_onboard_device = {
    .name          = "ATI 3D Rage II (On-Board)",
    .internal_name = "mach64_rage2_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = rage2_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64gtb_device = {
    .name          = "ATI 3D Rage II+ DVD",
    .internal_name = "mach64_rage2p",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = rage2p_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gtb_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_config,
    .alias         = "ATI 3D Charger"
};

/* The 3D Rage IIC (PCI). */
const device_t mach64gtc_device = {
    .name          = "ATI Rage IIc PCI",
    .internal_name = "mach64_rage2c",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = rage2c_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtc_config
};

/* The 3D Rage IIC (AGP FRAME/PCI-66). */
const device_t mach64gtc_agp_device = {
    .name          = "ATI Rage IIc AGP",
    .internal_name = "mach64_rage2c_agp",
    .flags         = DEVICE_AGP,
    .local         = 0,
    .init          = rage2c_agp_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtc_agp_config
};

const device_t mach64gtb_onboard_device = {
    .name          = "ATI 3D Rage II+ DVD (On-Board)",
    .internal_name = "mach64_rage2p_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = rage2p_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};
