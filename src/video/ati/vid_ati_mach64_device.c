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
video_timings_t timing_mach64_vlb  = { .type = VIDEO_BUS, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
video_timings_t timing_mach64_pci  = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2, .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };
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

static void mach64_vert_int_update(svga_t *svga);

void
mach64_update_irqs(mach64_t *mach64)
{
    uint32_t crtc_en = mach64->crtc_int_cntl & mach64_crtc_int_en(mach64);
    /* BUS_CNTL: FIFO error 20/21, host data error 22/23 (RRG 3-2). */
    const uint32_t bus_en = mach64->bus_cntl & 0x00500000;
    int            pending;

    /* ATI36 bit 5 enables the vertical interrupt from the VGA side (VGA
       Register Guide 5-21). */
    if (mach64->chip->ati_vga_ext && (mach64->regs[0x36] & 0x20))
        crtc_en |= 0x02;
    /* The VGA's vertical retrace interrupt shares the line (GENS0 bit 7,
       VT RRG 10-27). */
    pending = !!((mach64->crtc_int_cntl & (crtc_en << 1)) || (mach64->bus_cntl & (bus_en << 1)) || svga_vert_int_active(&mach64->svga));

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

/* The VGA's vertical retrace interrupt changed. */
static void
mach64_vert_int_update(svga_t *svga)
{
    mach64_update_irqs((mach64_t *) svga->priv);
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
    if (dev->chip->aux_aperture)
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
        mach64_vram_access_all(dev);
        memset(dev->svga.vram, 0, dev->svga.vram_max);
        memset(dev->svga.changedvram, 0, (dev->svga.vram_max >> 12) + 1);
        dev->svga.dpms = 1;
        svga_recalctimings(&dev->svga);
        mach64_update_dpms(dev);
        mach64_updatemapping(dev);
        thread_release_mutex(fifo_mutex);
    }
}

/* The card's MEM_CNTL at reset: the GX's MEM_CYC_LNTH 2 and 512K (RRG 3-67),
   the 3D Rage's memory size as 2 (2 MB) or 3 (4 MB). From the GT-B, MEM_SIZE
   counts 512K steps to 4 MB (0-7), 1 MB steps to 8 MB (8-Bh) and 2 MB steps
   to 16 MB (C-Fh): 2/4/8/16 MB = 3/7/B/F, as the Rage Pro, XL and LT Pro
   BIOSes decode it for VBE 4F00h when POST does not size the memory. */
static uint32_t
mach64_mem_cntl_reset(const mach64_t *mach64)
{
    switch (mach64->chip->mem_cntl) {
        case MACH64_MEM_CNTL_GX:
            return 0x00000400;
        case MACH64_MEM_CNTL_GT:
            return (mach64->vram_size == 2) ? 2 : 3;
        case MACH64_MEM_CNTL_GTB:
            if (mach64->vram_size <= 4)
                return (mach64->vram_size * 2) - 1;
            if (mach64->vram_size <= 8)
                return mach64->vram_size + 3;
            return 11 + ((mach64->vram_size - 8) / 2);
        default:
            return 0;
    }
}

/* The 3D Rage family's own: the VGA's first clock, the DDC on GP_IO, and
   the 3D, timing, IDCT and bus master engines. */
static void
mach64_device_rage(mach64_t *mach64)
{
    svga_t *svga = &mach64->svga;

    /* VGA starts at 25.175 MHz until the BIOS programs the PLL. */
    ics2595_setclock(svga->clock_gen, 25175000.0);
    mach64_gtb_gp_io_drive(mach64);
    mach64->render_threads = device_get_config_int("render_threads");
#if ATI_HAVE_RECOMPILER
    mach64->recompiler = device_get_config_int("recompiler");
#endif
    mach64->gt3d = mach64_3d_init(mach64);
    if (mach64->chip->idct)
        mach64->idct = mach64_idct_init();
    if (mach64->chip->busmaster != MACH64_BM_NONE)
        mach64_ragepro_reset(mach64);
}

/* Makes a card of the chip on the board info describes: all that the chip
   gives every board. The board's own, its straps, NVR and ROM, follow in
   the chip's file, which then calls mach64_device_ready. */
mach64_t *
mach64_device_init(const device_t *info, const mach64_chip_t *chip)
{
    svga_t   *svga;
    mach64_t *mach64                  = calloc(1, sizeof(mach64_t));
    reset_state[monitor_index_global] = calloc(1, sizeof(mach64_t));

    svga = &mach64->svga;

    mach64->chip = chip;
    /* The ISA card in an 8-bit slot: the bus splits every word into two
       byte cycles, which is what a device with byte handlers alone gets from
       the I/O and memory cores. The card itself is unchanged. */
    if (info->flags & DEVICE_ISA16)
        mach64->isa_8bit = (device_get_config_int("bus_width") == 8);
    mach64->ati_io[0] = 0xce; /* 1CEh, offset 2 (VGA Register Guide 5-1) */
    mach64->ati_io[1] = 0x81;
    if (!info->config)
        mach64->vram_size = 4;
    else {
        /* The memory option, within the limits the board's BIOS entry
           states for a BIOS that sets the size at POST itself. */
        int vram = device_get_config_int("memory");

        video_clamp_vram(device_get_bios_flags(info, device_get_config_bios("bios_ver")), &vram);
        mach64->vram_size = (uint32_t) vram;
    }
    mach64->vram_mask = (mach64->vram_size << 20) - 1;
    mach64->io_base   = 0; /* PCI 40h select: 0 = 2ECh */

    if (mach64->chip->dac == MACH64_DAC_INTERNAL)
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

    svga->clock_gen       = device_add(&ics2595_device);
    svga->line_callback   = mach64_line_callback;
    svga->vert_int_update = mach64_vert_int_update;

    if (mach64->chip->palette_hicolor)
        svga->conv_16to32 = mach64_conv_16to32;

    mach64->dst_cntl = 3;

    mach64->thread_run       = 1;
    mach64->wake_fifo_thread = thread_create_event();
    mach64->fifo_mutex       = thread_create_mutex();
    mach64->fifo_thread      = thread_create(mach64_fifo_thread, mach64);
    mach64->on_board         = !!(info->local & MACH64_FLAG_ONBOARD);

    mach64->i2c    = i2c_gpio_init("ddc_ati_mach64");
    mach64->i2c_tv = i2c_gpio_init("tv_ati_mach64");
    mach64->ddc    = ddc_init(i2c_gpio_get_bus(mach64->i2c));

    if (chip->dac == MACH64_DAC_68860) {
        /* The GX's ATI 68860 RAMDAC, and the cursor in it. */
        svga->ramdac                 = device_add(&ati68860_ramdac_device);
        svga->dac_hwcursor_draw      = ati68860_hwcursor_draw;
        svga->dac_hwcursor.cur_ysize = 64;
        svga->dac_hwcursor.cur_xsize = 64;
        svga->vblank_start           = mach64gx_vblank_start;
        mach64->dac_cntl             = 5 << 16; /* ATI 68860 */
    } else {
        svga->dac_hwcursor_draw  = NULL;
        svga->hwcursor.cur_ysize = 64;
        svga->hwcursor.cur_xsize = 64;
        svga->vblank_start       = mach64_vblank_start;
        svga->vsync_callback     = mach64_vsync;
        svga->adv_flags |= FLAG_PANNING_ATI;
        mach64->dac_cntl = 1 << 16; /* the internal 24-bit DAC */
    }

    mach64->pci = !!(info->flags & (DEVICE_PCI | DEVICE_AGP));
    mach64->vlb = !!(info->flags & DEVICE_VLB);
    if (!mach64->pci)
        mach64->isa_irq = device_get_config_int("irq");
    if (info->flags & DEVICE_ISA16)
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, mach64->isa_8bit ? &timing_mach64_isa8 : &timing_mach64_isa);
    else if (mach64->vlb)
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, &timing_mach64_vlb);
    else
        video_inform(VIDEO_FLAG_TYPE_SPECIAL, (info->flags & DEVICE_AGP) ? &timing_mach64_agp : &timing_mach64_pci);

    mach64->pci_id         = chip->pci_device;
    mach64->config_chip_id = chip->config_chip_id;
    mach64->mem_cntl       = mach64_mem_cntl_reset(mach64);
    /* Block I/O, PCI 40h bit 2, follows the strap these boards set (VT RRG
       7-4). */
    if (chip->block_io) {
        mach64->use_block_decoded_io          = 4;
        mach64->pci_regs[MACH64_PCI_IOCONFIG] = 4;
    }
    if (chip->pll >= MACH64_PLL_VT)
        mach64_vt_pll_reset(mach64);
    if (chip->genena)
        mach64_vga_sleep_init(mach64);
    if (chip->engine3d != MACH64_3D_NONE)
        mach64_device_rage(mach64);
    /* the 2D engine draws through it on every chip, the 3D engine too on the 3D ones */
    mach64->gfx3d = mach64_gfx3d_init(mach64);
    mach64_2d_init(mach64);

    return mach64;
}

/* Maps the board's ROM image of size bytes at C0000h. */
void
mach64_device_rom(mach64_t *mach64, const char *rom, int size)
{
    int mask = 1;

    while (mask < size)
        mask <<= 1;
    rom_init(&mach64->bios_rom, rom, 0xc0000, size, mask - 1, 0, MEM_MAPPING_EXTERNAL);
}

/* The board is made: a PCI or AGP board's ROM waits for its ROM BAR, and the
   card as it is now is what a reset brings back. */
mach64_t *
mach64_device_ready(mach64_t *mach64)
{
    if (mach64->pci)
        mem_mapping_disable(&mach64->bios_rom.mapping);
    mach64_update_dpms(mach64);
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

    if (mach64->chip->genena)
        mach64_vga_sleep_close(mach64);
    mach64_2d_close(mach64);
    mach64_gfx3d_close(mach64->gfx3d);
    if (mach64->gt3d) {
        mach64_3d_close(mach64->gt3d);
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
