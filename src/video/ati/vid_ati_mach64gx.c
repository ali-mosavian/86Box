/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 GX (88800GX) and its ISA, VLB and PCI boards.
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

/* The mach64 GX (88800GX). */
const mach64_chip_t mach64gx_chip = {
    /* Identity */
    .pci_device       = 0x4758,
    .config_chip_id   = 0x000000d7,
    .mem_cntl         = MACH64_MEM_CNTL_GX,
    .mem_bndry        = 1,
    /* Bus */
    .pci_status       = 0x00,
    .pci_command_mask = 0x27,
    .agp_rates        = 0,
    .pci_pmc          = 0,
    .subsys_alias     = 0,
    .block_io         = 0,
    .bar2             = MACH64_BAR2_NONE,
    .pci_40h_kept     = 0,
    .rom_bar_64k      = 0,
    /* Registers */
    .config_ct        = 0,
    .blk1             = 0,
    .be_regs          = MACH64_BE_REGS_NONE,
    .gtb_regs         = 0,
    .mpp              = 0,
    /* VGA */
    .ati_vga_ext      = 1,
    .cr12_v_disp      = 0,
    /* DAC and CRTC */
    .dac              = MACH64_DAC_68860,
    .dac_cntl_mask    = 0xffffffff,
    .palette_hicolor  = 0,
    .crtc_h_9bit      = 0,
    .crtc_int_mask    = 0x0000000a,
    .vblank_bit2_int  = 0,
    .lcd_regs         = 0,
    .lt_crtc2         = 0,
    .lt_pm            = 0,
    /* Clock */
    .pll              = MACH64_PLL_ICS2595,
    .ext_vpll         = MACH64_EXT_VPLL_NONE,
    .pll_ref_hz       = MACH64_PLL_REF_HZ,
    /* General purpose I/O and DDC */
    .gp_io            = MACH64_GP_IO_NONE,
    .ddc              = MACH64_DDC_NONE,
    .lt_gio_sda       = 0,
    .lt_gio_scl       = 0,
    /* 2D engine */
    .gui_ct           = 0,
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

/* A GX card's EEPROM as ATI's INSTALL utility (mach64 driver CD, release
   435) leaves it when it first sets the card up, taken word for word from
   the nvr files it wrote for the VLB and the PCI card, which are the same:
   the ATI88800CX EEPROM data structure (BIOS Kit BIO-888GX0-02, appendix
   B) with a write count of 0, checksum 0BEh in word 1 (the bytes of all
   the words sum to 0), table revision 2 in word 3, word 9 = 0040h, and no
   aperture location, monitor, refresh rates or CRT tables chosen. Written
   when the card has no file, instead of an erased part, which INSTALL and
   M64DIAG report as invalid and which reads aperture location 4095 MB. */
static const uint16_t mach64gx_eeprom_default[256] = {
    [1] = 0x00be,
    [3] = 0x0002,
    [9] = 0x0040,
};

static void *
mach64gx_chip_init(const device_t *info)
{
    mach64_t *mach64 = mach64_device_init(info, &mach64gx_chip);
    const int dram   = !!(info->local & MACH64_FLAG_DRAM);
    const int words  = sizeof(mach64gx_eeprom_default) / sizeof(mach64gx_eeprom_default[0]);

    /* CFG_MEM_TYPE (CONFIG_STAT0 bits 5:3, RRG 3-10) is the board's memory:
       1 VRAM (256Kx4, x8, x16) on the Graphics Pro Turbo, 3 DRAM (256Kx16)
       on the Graphics Xpression (mach64 User's Guide). The BIOS takes each
       mode's memory requirement from the VRAM or the DRAM column of its
       table by it. */
    mach64->config_stat0 = (5 << 9) | ((dram ? 3 : 1) << 3); /*ATI 68860*/
    /* The board's straps (RRG 3-11): VGA and the chip enabled, the ROM at
       C0000. VLB: local bus DAC writes enabled. ISA: no 4 GB aperture. */
    mach64->config_stat0 |= (1u << 23) | (1u << 25) | (1u << 27);
    if (info->flags & DEVICE_VLB)
        mach64->config_stat0 |= (1u << 29);
    else if (!(info->flags & DEVICE_PCI))
        mach64->config_stat0 |= (1u << 31);
    mach64->bus_cntl = 0x000000ff; /* BUS_WS and BUS_ROM_WS default Fh (RRG 3-2) */

    if (info->flags & DEVICE_PCI) {
        mach64->config_stat0 |= 7; /*PCI*/
        ati_eeprom_load_default(&mach64->eeprom, "mach64_pci.nvr", 1, mach64gx_eeprom_default, words);
        mach64_device_rom(mach64, BIOS_ROM_PATH, 0x8000);
    } else if (info->flags & DEVICE_VLB) {
        mach64->config_stat0 |= 6; /*VLB*/
        ati_eeprom_load_default(&mach64->eeprom, dram ? "mach64_xpression_vlb.nvr" : "mach64_vlb.nvr", 1,
                                mach64gx_eeprom_default, words);
        /* The Graphics Xpression's BIOS is the user's choice. */
        mach64_device_rom(mach64, dram ? device_get_bios_file(info, device_get_config_bios("bios_ver"), 0) : BIOS_VLB_ROM_PATH,
                          0x8000);
    } else {
        ati_eeprom_load(&mach64->eeprom, "mach64.nvr", 1);
        mach64_device_rom(mach64, BIOS_ISA_ROM_PATH, 0x8000);
        if (mach64->isa_8bit) {
            mem_mapping_set_handler(&mach64->bios_rom.mapping, rom_read, NULL, NULL, NULL, NULL, NULL);
            mem_mapping_set_base_ignore(&mach64->bios_rom.mapping, 0xfff00000);
        }
    }
    return mach64_device_ready(mach64);
}

static int
mach64gx_available(void)
{
    return rom_present(BIOS_ROM_PATH);
}

static int
mach64gx_isa_available(void)
{
    return rom_present(BIOS_ISA_ROM_PATH);
}

static int
mach64gx_vlb_available(void)
{
    return rom_present(BIOS_VLB_ROM_PATH);
}

// clang-format off
/* The Graphics Pro Turbo (ISA and VLB BIOSes): 2 or 4 MB VRAM, and the
   interrupt jumper: 2, 3 or 5 on the VLB, and 10 as well on ISA, where
   IRQ 2 is IRQ 9 on an AT (mach64 User's Guide). Left unfitted, as ATI
   reserved it for future use. */
static const device_config_t mach64gx_vram_config[] = {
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
    {
        .name           = "irq",
        .description    = "IRQ",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "Disabled", .value = 0  },
            { .description = "IRQ 2",    .value = 9  },
            { .description = "IRQ 3",    .value = 3  },
            { .description = "IRQ 5",    .value = 5  },
            { .description = ""                      }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

static const device_config_t mach64gx_vram_isa_config[] = {
    {
        .name           = "bus_width",
        .description    = "Bus width",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 16,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "8-bit",  .value = 8  },
            { .description = "16-bit", .value = 16 },
            { .description = ""                    }
        },
        .bios           = { { 0 } }
    },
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
    {
        .name           = "irq",
        .description    = "IRQ",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "Disabled", .value = 0  },
            { .description = "IRQ 2",    .value = 9  },
            { .description = "IRQ 3",    .value = 3  },
            { .description = "IRQ 5",    .value = 5  },
            { .description = "IRQ 10",   .value = 10 },
            { .description = ""                      }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

/* The Graphics Xpression VLB: 1 or 2 MB DRAM, and its BIOS revisions. */
static const device_config_t mach64gx_xpression_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1 MB", .value = 1 },
            { .description = "2 MB", .value = 2 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_27804_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-27804-101 (01/20/1995)",
                .internal_name = "113_27804_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 0,
                .size          = 32768,
                .files         = { BIOS_XPRESSION_VLB_27804_PATH, "" }
            },
            {
                .name          = "113-27802-101 (08/24/1994)",
                .internal_name = "113_27802_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 0,
                .size          = 32768,
                .files         = { BIOS_XPRESSION_VLB_27802_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "irq",
        .description    = "IRQ",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "Disabled", .value = 0  },
            { .description = "IRQ 2",    .value = 9  },
            { .description = "IRQ 3",    .value = 3  },
            { .description = "IRQ 5",    .value = 5  },
            { .description = ""                      }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

/* PCI: a BIOS for more than one board; DRAM, as before. */
static const device_config_t mach64gx_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 4,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = {
            { .description = "1 MB", .value = 1 },
            { .description = "2 MB", .value = 2 },
            { .description = "4 MB", .value = 4 },
            { .description = ""                 }
        },
        .bios           = { { 0 } }
    },
    { .name = "", .description = "", .type = CONFIG_END }
};

const device_t mach64gx_isa_device = {
    .name          = "ATI Mach64GX (Graphics Pro Turbo) ISA",
    .internal_name = "mach64gx_isa",
    .flags         = DEVICE_ISA16,
    .local         = 0,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gx_isa_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_vram_isa_config
};

const device_t mach64gx_vlb_device = {
    .name          = "ATI Mach64GX (Graphics Pro Turbo) VLB",
    .internal_name = "mach64gx_vlb",
    .flags         = DEVICE_VLB,
    .local         = 0,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gx_vlb_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_vram_config
};

const device_t mach64gx_vlb_onboard_device = {
    .name          = "ATI Mach64GX (On-Board) VLB",
    .internal_name = "mach64gx_vlb_onboard",
    .flags         = DEVICE_VLB,
    .local         = MACH64_FLAG_ONBOARD,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_vram_config
};

const device_t mach64gx_xpression_vlb_device = {
    .name          = "ATI Mach64GX (Graphics Xpression) VLB",
    .internal_name = "mach64gx_xpression_vlb",
    .flags         = DEVICE_VLB,
    .local         = MACH64_FLAG_DRAM,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_xpression_config
};

const device_t mach64gx_pci_device = {
    .name          = "ATI Mach64GX PCI",
    .internal_name = "mach64gx_pci",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_DRAM,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gx_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_config,
    .alias         = "ATI WinTurbo"
};

const device_t mach64gx_pci_onboard_device = {
    .name          = "ATI Mach64GX (On-Board) PCI",
    .internal_name = "mach64gx_pci_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_FLAG_DRAM | MACH64_FLAG_ONBOARD,
    .init          = mach64gx_chip_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_config,
};
