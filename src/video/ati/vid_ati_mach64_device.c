/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATi Mach64 graphics card emulation.
 *          The ATi Mach64 is a 1994 Windows 2D accelerator.
 *          Technical information is available at: https://bitsavers.org/components/ati/RRG-S00700-05_mach64_Register_Reference_Guide_1999410.pdf
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *          Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 *          Copyright 2026 Avastrap2.
 */

#include "vid_ati_mach64.h"

video_timings_t timing_mach64_isa = { .type = VIDEO_ISA, .write_b = 3, .write_w = 3, .write_l = 6, .read_b = 5, .read_w = 5, .read_l = 10 };
/* In an 8-bit slot every access is an 8-bit ISA cycle, a word two of them:
   the figures of the 8-bit VGA and EGA here. */
video_timings_t timing_mach64_isa8 = { .type = VIDEO_ISA, .write_b = 8, .write_w = 16, .write_l = 32, .read_b = 8, .read_w = 16, .read_l = 32 };
video_timings_t timing_mach64_vlb = { .type = VIDEO_BUS, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
video_timings_t timing_mach64_pci = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
/* The Rage Pro, the same counts at the AGP's clock. */
static video_timings_t timing_mach64_agp = { .type = VIDEO_AGP, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

mach64_t *reset_state[2] = { NULL, NULL };

#ifdef ENABLE_MACH64_LOG
int mach64_do_log = ENABLE_MACH64_LOG;

void
mach64_log(const char *fmt, ...);
{
    va_list ap;

    if (mach64_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#endif



/* A GX card's EEPROM as ATI's INSTALL utility (mach64 driver CD, release
   435) leaves it when it first sets the card up, taken word for word from
   the nvr files it wrote for the VLB and the PCI card, which are the same:
   the ATI88800CX EEPROM data structure (BIOS Kit BIO-888GX0-02, appendix
   B) with a write count of 0, checksum 0BEh in word 1 (the bytes of all
   the words sum to 0), table revision 2 in word 3, word 9 = 0040h, and no
   aperture location, monitor, refresh rates or CRT tables chosen. Written
   when the card has no file, instead of an erased part, which INSTALL and
   M64DIAG report as invalid and which reads aperture location 4095 MB. */
static const uint16_t mach64_gx_eeprom_default[256] = {
    [1] = 0x00be,
    [3] = 0x0002,
    [9] = 0x0040,
};

void
mach64_update_irqs(mach64_t *mach64)
{
    uint32_t       crtc_en = mach64->crtc_int_cntl & mach64_crtc_int_en(mach64);
    /* BUS_CNTL: FIFO error 20/21, host data error 22/23 (RRG 3-2). */
    const uint32_t bus_en  = mach64->bus_cntl & 0x00500000;
    int            pending;

    /* ATI36 bit 5 enables the vertical interrupt from the VGA side (VGA
       Register Guide 5-21). */
    if ((mach64->type == MACH64_GX) && (mach64->regs[0x36] & 0x20))
        crtc_en |= 0x02;
    pending = !!((mach64->crtc_int_cntl & (crtc_en << 1)) || (mach64->bus_cntl & (bus_en << 1)));

    if (mach64->pci) {
        if (pending)
            pci_set_irq(mach64->pci_slot, PCI_INTA, &mach64->irq_state);
        else
            pci_clear_irq(mach64->pci_slot, PCI_INTA, &mach64->irq_state);
        return;
    }

    /* ISA and VLB boards take their interrupt from a jumper: 2, 3, 5 or 10
       on ISA, 2, 3 or 5 on the VLB (mach64 User's Guide, Reference). */
    if (!mach64->isa_irq || (pending == mach64->isa_irq_raised))
        return;
    if (pending)
        picint(1 << mach64->isa_irq);
    else
        picintc(1 << mach64->isa_irq);
    mach64->isa_irq_raised = pending;
}

/* The Rage Pro's bus master reached the end of its list:
   BUSMASTER_EOL_INT, CRTC_INT_CNTL bit 25. */
void
mach64_ragepro_bm_eol(mach64_t *mach64)
{
    mach64->crtc_int_cntl |= 1u << 25;
    mach64_update_irqs(mach64);
}

static void
mach64_disable_handlers(mach64_t *dev)
{
    mach64_io_unmap(dev);

    mem_mapping_disable(&dev->linear_mapping);
    mem_mapping_disable(&dev->linear_mapping_big_endian);
    mem_mapping_disable(&dev->mmio_mapping);
    mem_mapping_disable(&dev->mmio_linear_mapping);
    mem_mapping_disable(&dev->svga.mapping);
    if (dev->pci && !dev->on_board)
        mem_mapping_disable(&dev->bios_rom.mapping);
    if (dev->type >= MACH64_GTB)
        mem_mapping_disable(&dev->aux_mapping);

    /* Save all the mappings and the timers because they are part of linked lists. */
    reset_state[dev->svga.monitor_index]->linear_mapping            = dev->linear_mapping;
    reset_state[dev->svga.monitor_index]->linear_mapping_big_endian = dev->linear_mapping_big_endian;
    reset_state[dev->svga.monitor_index]->mmio_mapping              = dev->mmio_mapping;
    reset_state[dev->svga.monitor_index]->mmio_linear_mapping       = dev->mmio_linear_mapping;
    reset_state[dev->svga.monitor_index]->svga.mapping              = dev->svga.mapping;
    reset_state[dev->svga.monitor_index]->bios_rom.mapping          = dev->bios_rom.mapping;
    reset_state[dev->svga.monitor_index]->aux_mapping               = dev->aux_mapping;

    reset_state[dev->svga.monitor_index]->svga.timer      = dev->svga.timer;
    reset_state[dev->svga.monitor_index]->svga.timer_8514 = dev->svga.timer_8514;
    reset_state[dev->svga.monitor_index]->svga.timer_xga  = dev->svga.timer_xga;
}

void
mach64_reset(void *priv)
{
    mach64_t *dev = (mach64_t *) priv;

    if (reset_state[dev->svga.monitor_index] != NULL) {
        mutex_t *fifo_mutex = dev->fifo_mutex;

        /* The FIFO thread runs entries under this; the struct is rewritten
           whole below, so not while one is running. */
        thread_wait_mutex(fifo_mutex);
        mach64_disable_handlers(dev);
        dev->blitter_busy                              = 0;
        dev->fifo_write_idx                            = 0;
        dev->fifo_read_idx                             = 0;
        reset_state[dev->svga.monitor_index]->eeprom   = dev->eeprom;
        reset_state[dev->svga.monitor_index]->pci_slot = dev->pci_slot;

        *dev = *reset_state[dev->svga.monitor_index];
        mach64_idct_reset(dev);
        mach64_io_map(dev);
        memset(dev->svga.vram, 0, dev->svga.vram_max);
        memset(dev->svga.changedvram, 0, (dev->svga.vram_max >> 12) + 1);
        dev->svga.dpms = 1;
        svga_recalctimings(&dev->svga);
        dev->svga.dpms = 0;
        mach64_updatemapping(dev);
        thread_release_mutex(fifo_mutex);
    }
}

static void *
mach64_common_init(const device_t *info, const mach64_chip_t *chip)
{
    svga_t   *svga;
    mach64_t *mach64 = calloc(1, sizeof(mach64_t));
    reset_state[monitor_index_global] = calloc(1, sizeof(mach64_t));

    svga = &mach64->svga;

    mach64->chip = chip;
    mach64->type = info->local & 0xff;
    /* The ISA card in an 8-bit slot: the bus splits every word into two
       byte cycles, which is what a device with byte handlers alone gets from
       the I/O and memory cores. The card itself is unchanged. */
    if (info->flags & DEVICE_ISA16)
        mach64->isa_8bit = (device_get_config_int("bus_width") == 8);
    mach64->ati_io[0] = 0xce; /* 1CEh, offset 2 (VGA Register Guide 5-1) */
    mach64->ati_io[1] = 0x81;
    if (!info->config)
        mach64->vram_size = 4;
    else
        mach64->vram_size = (mach64->type == MACH64_CT || mach64->type == MACH64_VT || mach64->type == MACH64_VT3) ? 2 : (device_get_config_int("memory"));
    mach64->vram_mask = (mach64->vram_size << 20) - 1;
    mach64->io_base = 0; /* PCI 40h select: 0 = 2ECh */

    if (mach64->type > MACH64_GX)
        svga_init(info, svga, mach64, mach64->vram_size << 20,
                  mach64_recalctimings,
                  mach64_in, mach64_out,
                  mach64_int_hwcursor_draw,
                  mach64_overlay_draw);
    else
        svga_init(info, svga, mach64, mach64->vram_size << 20,
                  mach64_recalctimings,
                  mach64_in, mach64_out,
                  NULL,
                  mach64_overlay_draw);

    mach64_mem_init(mach64);

    mach64_io_map(mach64);
    /* The VGA window's handlers are the card's from the start, not the SVGA
       core's defaults until the BIOS first touches GDC 6. */
    mach64_updatemapping(mach64);

    /* The Rage Pro sits on the AGP, on-board too (BL440ZX:
       bus 1, behind the 82443ZX's AGP bridge). */
    if (info->flags & DEVICE_AGP)
        pci_add_card(PCI_ADD_AGP, mach64_pci_read, mach64_pci_write, mach64, &mach64->pci_slot);
    else if (info->flags & DEVICE_PCI)
        pci_add_card((info->local & MACH64_FLAG_ONBOARD) ? PCI_ADD_VIDEO : PCI_ADD_NORMAL, mach64_pci_read, mach64_pci_write, mach64, &mach64->pci_slot);

    mach64->pci_regs[PCI_REG_COMMAND]       = 3;
    mach64->pci_regs[PCI_REG_ROM_BAR_BYTE0] = 0x00;
    mach64->pci_regs[PCI_REG_ROM_BAR_BYTE2] = 0x0c;
    mach64->pci_regs[PCI_REG_ROM_BAR_BYTE3] = 0x00;

    svga->clock_gen         = device_add(&ics2595_device);
    svga->line_callback     = mach64_line_callback;

    if (mach64->type >= MACH64_VT)
        svga->conv_16to32 = mach64_conv_16to32;

    mach64->dst_cntl = 3;

    mach64->thread_run = 1;
    mach64->wake_fifo_thread = thread_create_event();
    mach64->fifo_mutex = thread_create_mutex();
    mach64->fifo_thread = thread_create(mach64_fifo_thread, mach64);
    mach64->on_board = !!(info->local & MACH64_FLAG_ONBOARD);

    mach64->i2c = i2c_gpio_init("ddc_ati_mach64");
    mach64->i2c_tv = i2c_gpio_init("tv_ati_mach64");
    mach64->ddc = ddc_init(i2c_gpio_get_bus(mach64->i2c));

    return mach64;
}

void *
mach64gx_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;

    svga->ramdac            = device_add(&ati68860_ramdac_device);
    svga->dac_hwcursor_draw = ati68860_hwcursor_draw;

    svga->dac_hwcursor.cur_ysize = 64;
    svga->dac_hwcursor.cur_xsize = 64;
    svga->vblank_start           = mach64gx_vblank_start;

    if (!(info->flags & DEVICE_PCI))
        mach64->isa_irq = device_get_config_int("irq");

    if (info->flags & DEVICE_ISA16)
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, mach64->isa_8bit ? &timing_mach64_isa8 : &timing_mach64_isa);
    else if (info->flags & DEVICE_PCI)
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_pci);
    else
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_vlb);

    mach64->pci            = !!(info->flags & DEVICE_PCI);
    mach64->vlb            = !!(info->flags & DEVICE_VLB);
    mach64->pci_id         = 'X' | ('G' << 8);
    mach64->config_chip_id = 0x000000d7;
    mach64->dac_cntl       = 5 << 16;             /*ATI 68860 RAMDAC*/
    /* CFG_MEM_TYPE (CONFIG_STAT0 bits 5:3, RRG 3-10) is the board's memory:
       1 VRAM (256Kx4, x8, x16) on the Graphics Pro Turbo, 3 DRAM (256Kx16)
       on the Graphics Xpression (mach64 User's Guide). The BIOS takes each
       mode's memory requirement from the VRAM or the DRAM column of its
       table by it. */
    mach64->config_stat0   = (5 << 9) | (((info->local & MACH64_FLAG_DRAM) ? 3 : 1) << 3); /*ATI 68860*/
    /* The board's straps (RRG 3-11): VGA and the chip enabled, the ROM at
       C0000. VLB: local bus DAC writes enabled. ISA: no 4 GB aperture. */
    mach64->config_stat0  |= (1u << 23) | (1u << 25) | (1u << 27);
    if (info->flags & DEVICE_VLB)
        mach64->config_stat0 |= (1u << 29);
    else if (!(info->flags & DEVICE_PCI))
        mach64->config_stat0 |= (1u << 31);
    mach64->bus_cntl = 0x000000ff; /* BUS_WS and BUS_ROM_WS default Fh (RRG 3-2) */
    mach64->mem_cntl = 0x00000400; /* MEM_CYC_LNTH default 2, MEM_SIZE 512K (RRG 3-67) */
    if (info->flags & DEVICE_PCI) {
        mach64->config_stat0 |= 7; /*PCI*/
        ati_eeprom_load_default(&mach64->eeprom, "mach64_pci.nvr", 1,
                                mach64_gx_eeprom_default, sizeof(mach64_gx_eeprom_default) / sizeof(mach64_gx_eeprom_default[0]));
        rom_init(&mach64->bios_rom, BIOS_ROM_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
        mem_mapping_disable(&mach64->bios_rom.mapping);
    } else if (info->flags & DEVICE_VLB) {
        mach64->config_stat0 |= 6; /*VLB*/
        ati_eeprom_load_default(&mach64->eeprom, (info->local & MACH64_FLAG_DRAM) ? "mach64_xpression_vlb.nvr" : "mach64_vlb.nvr", 1,
                                mach64_gx_eeprom_default, sizeof(mach64_gx_eeprom_default) / sizeof(mach64_gx_eeprom_default[0]));
        if (info->local & MACH64_FLAG_DRAM)
            rom_init(&mach64->bios_rom, (char *) device_get_bios_file(info, device_get_config_bios("bios_ver"), 0),
                     0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL); /* Graphics Xpression */
        else
            rom_init(&mach64->bios_rom, BIOS_VLB_ROM_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    } else if (info->flags & DEVICE_ISA16) {
        mach64->config_stat0 |= 0; /*ISA 16-bit*/
        ati_eeprom_load(&mach64->eeprom, "mach64.nvr", 1);
        rom_init(&mach64->bios_rom, BIOS_ISA_ROM_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
        if (mach64->isa_8bit) {
            mem_mapping_set_handler(&mach64->bios_rom.mapping, rom_read, NULL, NULL, NULL, NULL, NULL);
            mem_mapping_set_base_ignore(&mach64->bios_rom.mapping, 0xfff00000);
        }
    }

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}
void *
mach64ct_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;

    svga->dac_hwcursor_draw = NULL;

    svga->hwcursor.cur_ysize = 64;
    svga->hwcursor.cur_xsize = 64;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_pci);

    mach64->pci                  = 1;
    mach64->vlb                  = 0;
    mach64->pci_id               = 'T' | ('C' << 8);
    mach64->config_chip_id       = mach64->pci_id;
    mach64->dac_cntl             = 1 << 16; /*Internal 24-bit DAC*/
    mach64->config_stat0         = 1; /* CFG_MEM_TYPE 1 = DRAM; 4 is reserved on the CT (RRG 3-12) */
    mach64->use_block_decoded_io = 4;

    ati_eeprom_load(&mach64->eeprom, "mach64ct.nvr", 1);

    if (!(info->local & MACH64_FLAG_ONBOARD))
        rom_init(&mach64->bios_rom, BIOS_ROMCT_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);

    mem_mapping_disable(&mach64->bios_rom.mapping);

    svga->vblank_start = mach64_vblank_start;
    svga->adv_flags |= FLAG_PANNING_ATI;

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}
void *
mach64vt_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;

    svga->dac_hwcursor_draw = NULL;

    svga->hwcursor.cur_ysize = 64;
    svga->hwcursor.cur_xsize = 64;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_pci);

    mach64->pci                  = 1;
    mach64->vlb                  = 0;
    mach64->pci_id               = 0x5654;
    mach64->config_chip_id       = 0x08005654;
    mach64->dac_cntl             = 1 << 16; /*Internal 24-bit DAC*/
    mach64->config_stat0         = 4 | (1 << 4); /* CFG_MEM_TYPE, and the CFG_VGA_EN strap: VGA on (VT/RAGE RRG 4-18) */
    mach64->use_block_decoded_io = 4;

    mach64_vt_pll_reset(mach64);

    ati_eeprom_load(&mach64->eeprom, "mach64vt1.nvr", 1);
    rom_init(&mach64->bios_rom, BIOS_ROMVT_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    mem_mapping_disable(&mach64->bios_rom.mapping);

    svga->vblank_start = mach64_vblank_start;
    svga->adv_flags   |= FLAG_PANNING_ATI;

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}
void *
mach64vt2_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;

    svga->dac_hwcursor_draw = NULL;

    svga->hwcursor.cur_ysize = 64;
    svga->hwcursor.cur_xsize = 64;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_pci);

    mach64->pci                  = 1;
    mach64->vlb                  = 0;
    mach64->pci_id               = 0x5654;
    mach64->config_chip_id       = 0x40005654;
    mach64->dac_cntl             = 1 << 16; /*Internal 24-bit DAC*/
    mach64->config_stat0         = 4 | (1 << 4); /* CFG_MEM_TYPE, and the CFG_VGA_EN strap: VGA on (VT/RAGE RRG 4-18) */
    mach64->use_block_decoded_io = 4;

    mach64_vt_pll_reset(mach64);

    ati_eeprom_load(&mach64->eeprom, "mach64vt.nvr", 1);
    rom_init(&mach64->bios_rom, BIOS_ROMVT2_PATH, 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    mem_mapping_disable(&mach64->bios_rom.mapping);

    svga->vblank_start = mach64_vblank_start;
    svga->adv_flags   |= FLAG_PANNING_ATI;

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}

/*
 * The 3D Rage family shares the draw engine and front-end scaler. The
 * original GT-A2 uses the VT-style video registers and EDO DRAM. GT-B
 * adds the separate scaler buffers and register aperture; Rage II retains
 * the GT PCI ID, while the II+ DVD identifies as GU and uses SGRAM.
 */
void *
mach64gtb_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;
    const int original = mach64->type == MACH64_GT;
    const int rage2    = !!(info->local & MACH64_FLAG_RAGE2);

    svga->dac_hwcursor_draw = NULL;

    svga->hwcursor.cur_ysize = 64;
    svga->hwcursor.cur_xsize = 64;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, (info->flags & DEVICE_AGP) ? &timing_mach64_agp : &timing_mach64_pci);

    mach64->pci                           = 1;
    mach64->vlb                           = 0;
    mach64->pci_id                        = (original || rage2) ? 0x4754 : 0x4755;
    mach64->config_chip_id                = ((original ? 0x40u : 0x9au) << 24) | mach64->pci_id;
    if (info->local & MACH64_FLAG_RAGE2C) {
        /* The 3D Rage IIC (PCI PQFP), "GV". Midway TouchMaster II's
           kernel only attaches to this ID, and hard-codes the block I/O at D800h. */
        mach64->rage2c        = 1;
        mach64->agp           = !!(info->flags & DEVICE_AGP);
        mach64->pci_id        = mach64->agp ? 0x475a : 0x4756;
        /* ATI PRG Appendix B BIOS ASIC code 473Ah: IIC, not II+ (479Ah).
           The AGP IIC is PCI-66/FRAME only (AMD article 18872), so it has
           neither the Pro's AGP capability nor its texture/setup engine. */
        mach64->config_chip_id = 0x3a000000 | mach64->pci_id;
        mach64->fixed_io       = device_get_config_hex16("fixed_io") & 0xff00;
        mach64_ragepro_reset(mach64);
    }
    mach64->dac_cntl                      = 1 << 16;      /*Internal 24-bit DAC*/
    mach64->config_stat0                  = ((original || rage2) ? 4 : 5) | (1 << 4); /* EDO DRAM (4) or SGRAM (5), VGA enabled. */
    /* GT encodes 2/4 MiB as 2/3; GT-B counts 512 KiB units minus one (2/4/8 MB = 3/7/F). */
    mach64->mem_cntl                      = original ? (mach64->vram_size == 2 ? 2 : 3) : (mach64->vram_size * 2 - 1);
    if (mach64->rage2c)
        mach64->config_stat0 = device_get_bios_local(info, device_get_config_bios("bios_ver")) | (1 << 4);
    if (info->local & MACH64_FLAG_RAGEPRO) {
        /* The 3D Rage Pro: the GT-B's 2D and 3D engines and
           front-end scaler with its own setup engine, second texture, bus
           master and AGP (vid_ati_mach64_ragepro.c). "GB" (4742h) is the
           BGA part on the AGP 2x, "GD" (4744h) the BGA one on the AGP 1x
           (Controller Specifications 2.3.1, table 2-1), and "GP" (4750h)
           the PQFP one on the PCI (PRG 3.3.1's table of IDs). Revision
           5Ch is what field reports of 4742h boards give; nothing we have
           checks it (diag compares CONFIG_CHIP_ID 15:0, the BIOSes the
           type only). The memory is SDRAM, CFG_MEM_TYPE 4, as on the
           Intel BL440ZX (TPS 1.7, "8 MB SDRAM") and the "MACH64GB...SDU"
           BIOSes, or SGRAM, 5, for the "SGU" ones (113-40212-103, and
           the PCI card's 113-41901-104). Midway's TouchMaster II used
           the AGP chip: diag passes only 4742h and its dl.r2c is built
           -DRAGEPROAGP. */
        mach64->ragepro        = 1;
        mach64->agp            = !!(info->flags & DEVICE_AGP);
        mach64->gd             = !!(info->local & MACH64_FLAG_GD);
        mach64->pci_id         = (info->local & MACH64_FLAG_PQFP) ? 0x4750 :
                                 (info->local & MACH64_FLAG_GD) ? 0x4744 : 0x4742;
        mach64->config_chip_id = 0x5c000000 | mach64->pci_id;
        if (!(info->local & (MACH64_FLAG_RAGEXL | MACH64_FLAG_RAGELT)))
            mach64->fixed_io = device_get_config_hex16("fixed_io") & 0xff00;
        if (info->local & MACH64_FLAG_ONBOARD)
            mach64->config_stat0 = 4 | (1 << 4);
        else
            mach64->config_stat0 = device_get_bios_local(info, device_get_config_bios("bios_ver")) | (1 << 4);
        if (info->local & MACH64_FLAG_RAGEXL) {
            /* The Rage XL, "GR" (4752h), the PCI-33 BGA part (XL/XC
               RRG table 4-4), ASIC ID 27h (TSMC B41, the OEM RRG's table
               4-5, the last of its revisions). SDRAM, as the "...SDU"
               BIOS expects. */
            mach64->ragexl         = 1;
            mach64->pci_id         = 0x4752;
            mach64->config_chip_id = 0x27000000 | mach64->pci_id;
            mach64->config_stat0   = 4 | (1 << 4);
        }
        if (info->local & MACH64_FLAG_RAGELT) {
            /* The Rage LT Pro, "LB" (4C42h), the AGP-133 BGA-312
               part (LT Pro RRG tables 4-4, 6-1), ASIC ID DCh: CFG_CHIP_REV
               3 (the A22 production part), foundry UMC (3), major version
               4 (RRG 4-27). CONFIG_STAT0: SDRAM, as the "...SDU" BIOS
               expects, the VGA, FULLAGP_STRAP (bit 23, the 312-ball
               package), panel ID 0. The subsystem IDs are the chip's
               power-up default, 6987h/1002h (PCI 2Ch, RRG 6-6): the card's
               ROM holds none at 4Ah. */
            mach64->ragelt         = 1;
            mach64->pci_id         = 0x4c42;
            mach64->config_chip_id = 0xdc000000 | mach64->pci_id;
            mach64->config_stat0   = 4 | (1 << 4) | (1 << 23);
            mach64->gtb_regs[0x94] = 0x87;
            mach64->gtb_regs[0x95] = 0x69;
            mach64->gtb_regs[0x96] = 0x02;
            mach64->gtb_regs[0x97] = 0x10;
        }
        mach64_ragepro_reset(mach64);
    }
    mach64->use_block_decoded_io          = 4;
    mach64->pci_regs[MACH64_PCI_IOCONFIG] = 4;
    mach64->genena                        = 0x08;
    mach64->genvs                         = 0x01;

    mach64_vt_pll_reset(mach64);
    /* VGA starts at 25.175 MHz until the BIOS programs the PLL. */
    ics2595_setclock(svga->clock_gen, 25175000.0);

    if (info->local & MACH64_FLAG_ONBOARD)
        /* On-board: the video BIOS is part of the system BIOS. */
        ati_eeprom_load(&mach64->eeprom, (info->local & MACH64_FLAG_RAGEPRO) ? "mach64ragepro_onboard.nvr" :
                                         original ? "mach64rage_onboard.nvr" : rage2 ? "mach64rage2_onboard.nvr" : "mach64rage2p_onboard.nvr", 1);
    else if (info->local & MACH64_FLAG_RAGEXL) {
        /* The Rage XL card's BIOS in the 64K ROM BAR: the whole part is
           there, and the system BIOS copies the image's own length. */
        ati_eeprom_load(&mach64->eeprom, "mach64ragexl.nvr", 1);
        rom_init(&mach64->bios_rom, (char *) device_get_bios_file(info, device_get_config_bios("bios_ver"), 0),
                 0xc0000, 0x10000, 0xffff, 0, MEM_MAPPING_EXTERNAL);
        /* The add-in card's "ROM based straps": the chip reads ROM bytes
           4Ah-4Dh after the PCI reset, the subsystem vendor and ID (Controller
           Specifications 3.10.2, table 3-20), into CONFIG_STAT1. */
        if (mach64->bios_rom.rom) {
            mach64->gtb_regs[0x96] = mach64->bios_rom.rom[0x4a];
            mach64->gtb_regs[0x97] = mach64->bios_rom.rom[0x4b];
            mach64->gtb_regs[0x94] = mach64->bios_rom.rom[0x4c];
            mach64->gtb_regs[0x95] = mach64->bios_rom.rom[0x4d];
        }
    } else if (info->local & MACH64_FLAG_RAGELT) {
        /* Use the full 64K flash image: the shorter shadow dump has already
           removed its one-shot power-on initialization calls. */
        ati_eeprom_load(&mach64->eeprom, "mach64ragelt.nvr", 1);
        rom_init(&mach64->bios_rom, (char *) device_get_bios_file(info, device_get_config_bios("bios_ver"), 0),
                 0xc0000, 0x10000, 0xffff, 0, MEM_MAPPING_EXTERNAL);
    } else if (info->local & MACH64_FLAG_RAGEPRO) {
        /* The Rage Pro card's own BIOS, 32K. */
        ati_eeprom_load(&mach64->eeprom, (info->local & MACH64_FLAG_PQFP) ? "mach64ragepro_pci.nvr" : "mach64ragepro.nvr", 1);
        rom_init(&mach64->bios_rom, (char *) device_get_bios_file(info, device_get_config_bios("bios_ver"), 0),
                 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    } else if (info->local & MACH64_FLAG_RAGE2C) {
        /* The Rage IIC's own BIOS, 32K at the bottom of a 27C512. */
        ati_eeprom_load(&mach64->eeprom, mach64->agp ? "mach64rage2c_agp.nvr" : "mach64rage2c.nvr", 1);
        rom_init(&mach64->bios_rom, (char *) device_get_bios_file(info, device_get_config_bios("bios_ver"), 0),
                 0xc0000, 0x8000, 0x7fff, 0, MEM_MAPPING_EXTERNAL);
    } else {
        ati_eeprom_load(&mach64->eeprom, original ? "mach64rage.nvr" : rage2 ? "mach64rage2.nvr" : "mach64rage2p_ars2d.nvr", 1);
        /* ARS2D is 36K, 48h blocks of 512 bytes by its PCI data structure. */
        const char *bios = original ? BIOS_ROMGT_PATH : rage2 ? BIOS_ROMRAGE2_PATH : BIOS_ROMGTB_PATH;
        const uint32_t size = (original || rage2) ? 0x8000 : 0x9000;
        rom_init(&mach64->bios_rom, bios, 0xc0000, size, size == 0x8000 ? 0x7fff : 0xffff, 0, MEM_MAPPING_EXTERNAL);
    }
    mem_mapping_disable(&mach64->bios_rom.mapping);

    mach64_mem_add_registers(mach64, &mach64->aux_mapping, 0, 0);
    mem_mapping_disable(&mach64->aux_mapping);
    io_sethandler(0x0102, 0x0001, mach64_gtb_genvs_in, NULL, NULL, mach64_gtb_genvs_out, NULL, NULL, mach64);
    io_sethandler(0x46e8, 0x0001, mach64_gtb_genena_in, NULL, NULL, mach64_gtb_genena_out, NULL, NULL, mach64);
    mach64_gtb_gp_io_drive(mach64);

    mach64->render_threads = device_get_config_int("render_threads");
    mach64->gt3d           = mach64_3d_init(mach64);
    mach64->timing         = mach64_timing_init();
    if (mach64->ragexl)
        mach64->idct = mach64_idct_init();

    svga->vblank_start = mach64_vblank_start;
    svga->adv_flags   |= FLAG_PANNING_ATI;

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}

void *
mach64vt3_onboard_init(const device_t *info, const mach64_chip_t *chip)
{
    mach64_t *mach64 = mach64_common_init(info, chip);
    svga_t   *svga   = &mach64->svga;

    svga->dac_hwcursor_draw = NULL;

    svga->hwcursor.cur_ysize = 64;
    svga->hwcursor.cur_xsize = 64;

    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_pci);

    mach64->pci                  = 1;
    mach64->vlb                  = 0;
    mach64->pci_id               = 0x5655;
    mach64->config_chip_id       = 0x9A005655;
    mach64->dac_cntl             = 1 << 16; /*Internal 24-bit DAC*/
    mach64->config_stat0         = 4 | (1 << 4); /* CFG_MEM_TYPE, and the CFG_VGA_EN strap: VGA on (VT/RAGE RRG 4-18) */
    mach64->use_block_decoded_io = 4;

    mem_mapping_disable(&mach64->bios_rom.mapping);

    svga->vblank_start = mach64_vblank_start;
    svga->adv_flags   |= FLAG_PANNING_ATI;

    *reset_state[monitor_index_global] = *mach64;
    return mach64;
}

void
mach64_close(void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    mach64->thread_run = 0;
    thread_set_event(mach64->wake_fifo_thread);
    thread_wait(mach64->fifo_thread);
    thread_destroy_event(mach64->wake_fifo_thread);
    thread_close_mutex(mach64->fifo_mutex);

    if (mach64->gt3d) {
        io_removehandler(0x0102, 0x0001, mach64_gtb_genvs_in, NULL, NULL, mach64_gtb_genvs_out, NULL, NULL, mach64);
        io_removehandler(0x46e8, 0x0001, mach64_gtb_genena_in, NULL, NULL, mach64_gtb_genena_out, NULL, NULL, mach64);
        mach64_3d_close(mach64->gt3d);
        mach64_timing_close(mach64->timing);
        mach64_idct_close(mach64->idct);
    }

    svga_close(&mach64->svga);

    ddc_close(mach64->ddc);
    i2c_gpio_close(mach64->i2c);
    i2c_gpio_close(mach64->i2c_tv);

    free(reset_state[mach64->svga.monitor_index]);
    free(mach64);
}

void
mach64_speed_changed(void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    svga_recalctimings(&mach64->svga);
}

void
mach64_force_redraw(void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    mach64->svga.fullchange = mach64->svga.monitor->mon_changeframecount;
}

// clang-format on
