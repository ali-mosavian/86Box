/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI 3D Rage Pro (GB, GD and GP packages) and its boards.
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

/* The 3D Rage Pro: the GT-B's 2D and 3D engines and front-end scaler with
   its own setup engine, second texture, bus master and AGP. "GB" (4742h) is
   the BGA part on the AGP 2x, "GD" (4744h) the BGA one on the AGP 1x
   (Controller Specifications 2.3.1, table 2-1), and "GP" (4750h) the PQFP
   one on the PCI (PRG 3.3.1's table of IDs). Revision 5Ch is what field
   reports of 4742h boards give; nothing we have checks it (diag compares
   CONFIG_CHIP_ID 15:0, the BIOSes the type only). The memory is SDRAM,
   CFG_MEM_TYPE 4, as on the Intel BL440ZX (TPS 1.7, "8 MB SDRAM") and the
   "MACH64GB...SDU" BIOSes, or SGRAM, 5, for the "SGU" ones (113-40212-103,
   and the PCI card's 113-41901-104). Midway's TouchMaster II used the AGP
   chip: diag passes only 4742h and its dl.r2c is built -DRAGEPROAGP. */
const mach64_chip_t ragepro_gb_chip = {
    /* Identity */
    .pci_device       = 0x4742,
    .config_chip_id   = 0x5c004742,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x30,
    .pci_command_mask = 0x27,
    .agp_rates        = 3,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .aux_aperture     = 1,
    .genena           = 1,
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
    .vblank_bit2_int  = 1,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = 1,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_PRO,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .gui_vtb          = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_PRO,
    .usr_dst_pitch    = 1,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_PRO,
    .fifo             = MACH64_FIFO_PRO,
    .busmaster        = MACH64_BM_PRO,
    .i2c_engine       = 1,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

/* The 3D Rage Pro, AGP 1x BGA (GD). */
const mach64_chip_t ragepro_gd_chip = {
    /* Identity */
    .pci_device       = 0x4744,
    .config_chip_id   = 0x5c004744,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x30,
    .pci_command_mask = 0x27,
    .agp_rates        = 1,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .aux_aperture     = 1,
    .genena           = 1,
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
    .vblank_bit2_int  = 1,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = 1,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_PRO,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .gui_vtb          = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_PRO,
    .usr_dst_pitch    = 1,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_PRO,
    .fifo             = MACH64_FIFO_PRO,
    .busmaster        = MACH64_BM_PRO,
    .i2c_engine       = 1,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

/* The 3D Rage Pro, PCI PQFP (GP). */
const mach64_chip_t ragepro_gp_chip = {
    /* Identity */
    .pci_device       = 0x4750,
    .config_chip_id   = 0x5c004750,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 1,
    .aux_aperture     = 1,
    .genena           = 1,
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
    .vblank_bit2_int  = 1,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = 1,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_GP_IO_PRO,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 1,
    .gui_vtb          = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_PRO,
    .usr_dst_pitch    = 1,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_PRO,
    .fifo             = MACH64_FIFO_PRO,
    .busmaster        = MACH64_BM_PRO,
    .i2c_engine       = 1,
    .idct             = 0,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};


/* The Rage Pro's boards: the block I/O is the user's; an on-board one has
   SDRAM and its NVR, its video BIOS being part of the system BIOS; an
   add-in card's CFG_MEM_TYPE goes with the BIOS chosen, its own 32K. */
static void *
ragepro_board_init(const device_t *info, const mach64_chip_t *chip, char *nvr)
{
    mach64_t *mach64 = mach64_device_init(info, chip);

    mach64->fixed_io = device_get_config_hex16("fixed_io") & 0xff00;
    if (info->local & MACH64_FLAG_ONBOARD) {
        mach64->config_stat0 = 4 | (1 << 4);
        ati_eeprom_load(&mach64->eeprom, "mach64ragepro_onboard.nvr", 1);
    } else {
        const char *bios = device_get_config_bios("bios_ver");

        mach64->config_stat0 = device_get_bios_local(info, bios) | (1 << 4);
        ati_eeprom_load(&mach64->eeprom, nvr, 1);
        mach64_device_rom(mach64, device_get_bios_file(info, bios, 0), 0x8000);
    }
    return mach64_device_ready(mach64);
}

static void *
ragepro_gb_chip_init(const device_t *info)
{
    return ragepro_board_init(info, &ragepro_gb_chip, "mach64ragepro.nvr");
}

static void *
ragepro_gd_chip_init(const device_t *info)
{
    return ragepro_board_init(info, &ragepro_gd_chip, "mach64ragepro.nvr");
}

static void *
ragepro_gp_chip_init(const device_t *info)
{
    return ragepro_board_init(info, &ragepro_gp_chip, "mach64ragepro_pci.nvr");
}

/* The 113-49801-101 BIOSes do not size the memory at POST: they write
   MEM_SIZE 0Bh (8 MB, from 50EEh) whatever is fitted, and their VBE
   functions take that, so the card has 8 MB with either of them. */
#define RAGEPRO_BIOS_8MB (BIOS_LIMIT_MIN_MEMORY | BIOS_LIMIT_MAX_MEMORY | (8 << 8) | 8)

/* The 3D Rage Pro AGP card. */
static const device_config_t mach64ragepro_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "turbo_3_091",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "Rage Pro Turbo, SDRAM (2000/08/14, BK3.9.4/3.091)",
                .internal_name = "turbo_3_091",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .files         = { BIOS_RAGEPRO_TURBO_PATH, "" }
            },
            {
                .name          = "113-49801-101, SDRAM (2000/05/04, BK3.9.2/3.086)",
                .internal_name = "113_49801_101_2000",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .flags         = RAGEPRO_BIOS_8MB,
                .files         = { BIOS_RAGEPRO_49801_2000_PATH, "" }
            },
            {
                .name          = "113-49801-101, SDRAM (1998/05/25, BK3.9.2/3.086)",
                .internal_name = "113_49801_101_1998",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .flags         = RAGEPRO_BIOS_8MB,
                .files         = { BIOS_RAGEPRO_49801_1998_PATH, "" }
            },
            {
                .name          = "113-40212-103, SGRAM (1998/09/29, BK3.9.2/3.088)",
                .internal_name = "113_40212_103",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 5,
                .size          = 32768,
                .files         = { BIOS_RAGEPRO_40212_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8,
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
    ATI_RECOMPILER_CONFIG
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

/* The 3D Rage Pro PCI card (PQFP, 4750h), SGRAM. */
static const device_config_t mach64ragepro_pci_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_41901_104",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-41901-104, SGRAM (1997/10/20, BK3.9.0/3.077)",
                .internal_name = "113_41901_104",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 5,
                .size          = 32768,
                .files         = { BIOS_RAGEPRO_PCI_41901_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8,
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
    ATI_RECOMPILER_CONFIG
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

/* The on-board Rage Pro Turbo; 4mb of video memory by default,
   it can be upgraded to 8mb by settings. */
static const device_config_t mach64ragepro_onboard_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 4,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "4 MB", .value = 4 },
            { .description = "8 MB", .value = 8 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    ATI_RECOMPILER_CONFIG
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

/* The 3D Rage Pro (AGP). */
const device_t mach64ragepro_device = {
    .name          = "ATI 3D Rage Pro AGP",
    .internal_name = "mach64_ragepro",
    .flags         = DEVICE_AGP,
    .local         = 0,
    .init          = ragepro_gb_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_config,
    .alias         = "ATI Rage Pro Turbo AGP"
};

/* The 3D Rage Pro (PCI). */
const device_t mach64ragepro_pci_device = {
    .name          = "ATI 3D Rage Pro PCI",
    .internal_name = "mach64_ragepro_pci",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = ragepro_gp_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_pci_config
};

const device_t mach64ragepro_onboard_device = {
    .name          = "ATI Rage Pro Turbo AGP (On-Board)",
    .internal_name = "mach64_ragepro_onboard",
    .flags         = DEVICE_AGP,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = ragepro_gb_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_onboard_config
};

/* The 3D Rage Pro (AGP 1x, on-board): the GD part (4744h), the OEM
   boards' BGA chip with the 1x-only AGP (Controller Specifications
   2.3.1, table 2-1), on a motherboard. */
const device_t mach64ragepro_gd_onboard_device = {
    .name          = "ATI 3D Rage Pro AGP 1x (On-Board)",
    .internal_name = "mach64_ragepro_gd_onboard",
    .flags         = DEVICE_AGP,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = ragepro_gd_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_onboard_config
};
