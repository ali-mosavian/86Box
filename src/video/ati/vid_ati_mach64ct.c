/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 CT (264CT) and its boards.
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

/* The mach64 CT (264CT). */
const mach64_chip_t mach64ct_chip = {
    /* Identity */
    .pci_device       = 0x4354,
    .config_chip_id   = 0x00004354,
    .mem_cntl         = MACH64_MEM_CNTL_NONE,
    .mem_bndry        = 1,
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
    .blk1             = 0,
    .be_regs          = MACH64_BE_REGS_NONE,
    .gtb_regs         = 0,
    .mpp              = 0,
    /* VGA */
    .ati_vga_ext      = 0,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_INTERNAL,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 0,
    .crtc_h_9bit      = 0,
    .crtc_int_mask    = 0x0055028a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_CT,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_NONE,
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
    .overlay          = MACH64_OVERLAY_NONE,
    .overlay_lock     = 0,
};

static void *
mach64ct_chip_init(const device_t *info)
{
    mach64_t *mach64 = mach64_device_init(info, &mach64ct_chip);

    mach64->config_stat0 = 1; /* CFG_MEM_TYPE 1 = DRAM; 4 is reserved on the CT (RRG 3-12) */
    ati_eeprom_load(&mach64->eeprom, "mach64ct.nvr", 1);
    if (!(info->local & MACH64_FLAG_ONBOARD))
        mach64_device_rom(mach64, BIOS_ROMCT_PATH, 0x8000);
    return mach64_device_ready(mach64);
}

static int
mach64ct_available(void)
{
    return rom_present(BIOS_ROMCT_PATH);
}

const device_t mach64ct_device = {
    .name          = "ATI Mach64CT",
    .internal_name = "mach64ct",
    .flags         = DEVICE_PCI,
    .local         = 0,
    .init          = mach64ct_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64ct_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};

const device_t mach64ct_onboard_device = {
    .name          = "ATI Mach64CT (On-Board)",
    .internal_name = "mach64ct_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = mach64ct_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};
