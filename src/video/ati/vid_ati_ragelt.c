/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage LT Pro and its board.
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

/* The Rage LT Pro, "LB" (4C42h), the AGP-133 BGA-312 part (LT Pro RRG
   tables 4-4, 6-1), ASIC ID DCh: CFG_CHIP_REV 3 (the A22 production part),
   foundry UMC (3), major version 4 (RRG 4-27). */
const mach64_chip_t ragelt_chip = {
    /* Identity */
    .pci_device       = 0x4c42,
    .config_chip_id   = 0xdc004c42,
    .mem_cntl         = MACH64_MEM_CNTL_GTB,
    .mem_bndry        = 0,
    /* Bus */
    .pci_status       = 0x30,
    .pci_command_mask = 0x27,
    .agp_rates        = 3,
    .pci_pmc          = 0x0601,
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
    .lt_crtc2         = 1,
    .lt_pm            = 1,
    /* Clock */
    .pll              = MACH64_PLL_VTB,
    .ext_vpll         = MACH64_EXT_VPLL_DIVIDERS,
    .pll_ref_hz       = RAGELT_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_GTB,
    .ddc              = MACH64_DDC_LT_GIO,
    .lt_gio_sda       = RAGEXL_LT_GIO_16,
    .lt_gio_scl       = RAGEXL_LT_GIO_15,
    /* 2D engine */
    .gui_ct           = 1,
    .vtb_packed       = 1,
    .sc_x_bits        = 14,
    .dp_pix_width     = MACH64_DP_PIX_WIDTH_PRO,
    .brush_8x8x8      = 1,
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

static void *
ragelt_chip_init(const device_t *info)
{
    mach64_t *mach64 = mach64_device_init(info, &ragelt_chip);

    /* CONFIG_STAT0: SDRAM, as the "...SDU" BIOS expects, the VGA,
       FULLAGP_STRAP (bit 23, the 312-ball package), panel ID 0. The
       subsystem IDs are the chip's power-up default, 6987h/1002h (PCI 2Ch,
       RRG 6-6): the card's ROM holds none at 4Ah. */
    mach64->config_stat0   = 4 | (1 << 4) | (1 << 23);
    mach64->gtb_regs[0x94] = 0x87;
    mach64->gtb_regs[0x95] = 0x69;
    mach64->gtb_regs[0x96] = 0x02;
    mach64->gtb_regs[0x97] = 0x10;
    ati_eeprom_load(&mach64->eeprom, "mach64ragelt.nvr", 1);
    /* The full 64K flash image: the shorter shadow dump has already removed
       its one-shot power-on initialization calls. */
    mach64_device_rom(mach64, device_get_bios_file(info, device_get_config_bios("bios_ver"), 0), 0x10000);
    return mach64_device_ready(mach64);
}

/* The Rage LT Pro AGP card (BGA-312, 4C42h), SDRAM. The LT Pro
   takes up to 16 MB (MEM_CNTL's MEM_SIZE, LT Pro RRG 4-18); the cards
   had 4 or 8 MB. */
static const device_config_t mach64ragelt_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_55702_100",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-55702-100, SDRAM (1999/04/13, BK4.1.3/4.154T)",
                .internal_name = "113_55702_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGELT_55702_PATH, "" }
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

/* The Rage LT Pro (AGP). */
const device_t mach64ragelt_agp_device = {
    .name          = "ATI Rage LT Pro AGP",
    .internal_name = "mach64_ragelt_agp",
    .flags         = DEVICE_AGP,
    .local         = 0,
    .init          = ragelt_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragelt_config
};
