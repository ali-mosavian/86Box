/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage XL and its board.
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

/* The Rage XL (GR). */
static const mach64_chip_t ragexl_chip = {
    /* Identity */
    .pci_device       = 0x4752,
    .config_chip_id   = 0x27004752,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x90,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0x0602,
    .subsys_alias     = 1,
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
    .cr12_v_disp      = 1,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 1,
    .crtc_h_9bit      = 1,
    .crtc_int_mask    = 0x0155028a,
    .vblank_bit2_int  = 1,
    .lcd_regs         = 1,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = MACH64_EXT_VPLL_DIVIDERS,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_LT_GIO,
    .lt_gio_sda       = RAGEXL_LT_GIO_15,
    .lt_gio_scl       = RAGEXL_LT_GIO_16,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_PRO,
    .brush_8x8x8      = 0,
    .usr_dst_pitch    = 1,
    /* 3D, FIFO and bus master */
    .engine3d         = MACH64_3D_PRO,
    .fifo             = MACH64_FIFO_PRO,
    .busmaster        = MACH64_BM_PRO,
    .i2c_engine       = 1,
    .idct             = 1,
    /* Video */
    .overlay          = MACH64_OVERLAY_GTB,
    .overlay_lock     = 0,
};

static void *
ragexl_chip_init(const device_t *info)
{
    return mach64gtb_init(info, &ragexl_chip);
}

/* The Rage XL PCI card (BGA, 4752h), SDRAM. The XL takes up to 8 MB
   (MEM_CNTL's MEM_SIZE, XL/XC RRG 4-20). */
static const device_config_t mach64ragexl_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_72301_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-72301-101, SDRAM (2001/01/04, BK4.3.04/4.330)",
                .internal_name = "113_72301_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .files         = { BIOS_RAGEXL_72301_PATH, "" }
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

/* The Rage XL (PCI). */
const device_t mach64ragexl_pci_device = {
    .name          = "ATI Rage XL PCI",
    .internal_name = "mach64_ragexl_pci",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_RAGEXL,
    .init          = ragexl_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragexl_config
};
