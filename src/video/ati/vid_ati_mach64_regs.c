/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 registers: blocks 0 and 1, read and written a byte, word or
 *          dword at a time, and passed to the engines, the 3D unit, the PLL, the
 *          CRTC, the overlay and the bus master that own them.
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

/* Whether DAC_CNTL carries the DDC lines (bits 24-29): not on the GX, which
   has none, nor on the VT3, whose DDC is on GP_IO. */
static int
mach64_dac_cntl_ddc(const mach64_t *mach64)
{
    return (mach64->chip->ddc != MACH64_DDC_NONE) && (mach64->chip->ddc != MACH64_DDC_GP_IO_VT3);
}

/* A byte of OVERLAY_Y_X_START or _END was written. Bit 31 of either, on the
   chips that keep it, locks or unlocks the pair (RRG-G02700 5-6). */
static void
mach64_overlay_lock_write(mach64_t *mach64, uint32_t addr, uint8_t val)
{
    if (mach64->chip->overlay_lock && ((addr & 3) == 3))
        mach64->overlay_locked = val >> 7;
}

/* The VT's register block 1 (VT/RAGE RRG chapter 5): each register reads
   back only its fields. Widths from the book and from ATI's M64DIAG
   register tables (VT-A3 at image 641BCh, VT-A4 at 64330h): the A4, our
   VT2, adds the overlay lock bit (31) to OVERLAY_Y_X_START and _END. */
static uint32_t
mach64_vt_blk1_mask(const mach64_t *mach64, int reg)
{
    switch (reg) {
        case 0x00: /* OVERLAY_Y_X_START */
        case 0x01: /* OVERLAY_Y_X_END */
            return mach64->chip->overlay_lock ? 0x87ff07ff : 0x07ff07ff;
        case 0x02: /* OVERLAY_VIDEO_KEY_CLR */
        case 0x03: /* OVERLAY_VIDEO_KEY_MSK */
        case 0x04: /* OVERLAY_GRAPHICS_KEY_CLR */
        case 0x05: /* OVERLAY_GRAPHICS_KEY_MSK */
            return 0x00ffffff;
        case 0x06: /* OVERLAY_KEY_CNTL */
            return 0x80000f77;
        case 0x08: /* OVERLAY_SCALE_INC */
            return 0xffffffff;
        case 0x09: /* OVERLAY_SCALE_CNTL: SCALE_BANDWIDTH (26) reads status */
            return 0xe000007f;
        case 0x0a: /* SCALER_HEIGHT_WIDTH */
            return 0x03ff03ff;
        case 0x0b: /* OVERLAY_TEST */
            return 0x000000f2;
        case 0x0c: /* SCALER_THRESHOLD: SCALER_SOURCE_LINE (9:0) is read-only */
            return 0x03ff0000;
        case 0x10: /* CAPTURE_Y_X */
        case 0x11: /* CAPTURE_HEIGHT_WIDTH */
            return 0x03ff03ff;
        case 0x12: /* VIDEO_FORMAT */
            return 0xf00f000f;
        case 0x13: /* VIDEO_CONFIG */
            return 0x0000ff5f;
        case 0x14: /* CAPTURE_CONFIG */
            return 0x000f00bf;
        case 0x15: /* TRIG_CNTL */
            return 0x80000000;
        case 0x16: /* VIDEO_SYNC_TEST */
            return 0x00010f03;
        case 0x18: /* VMC_CONFIG */
            return 0x033600ff;
        case 0x1a: /* VMC_CMD */
            return 0x0c0003ff;
        case 0x1b: /* VMC_ARG0 */
        case 0x1c: /* VMC_ARG1 */
        case 0x1d: /* VMC_SNOOP_ARG0 */
        case 0x1e: /* VMC_SNOOP_ARG1 */
            return 0xffffffff;
        case 0x20: /* BUF0_OFFSET */
        case 0x26: /* BUF1_OFFSET */
        case 0x2b: /* BUF0_CAP_ODD_OFFSET */
        case 0x2c: /* BUF1_CAP_ODD_OFFSET */
            return 0x003ffff8;
        case 0x23: /* BUF0_PITCH */
        case 0x29: /* BUF1_PITCH */
            return 0x00000ffe;
        case 0x50: /* HW_DEBUG (VT RRG 4-19) */
            return 0x0000ffff;
        default:
            return 0; /* VMC_STATUS and the unassigned offsets */
    }
}

/*
 * The 3D Rage II+ (GT-B)'s control registers that the core does not model
 * for it are kept as written. ARS2D sizes its SGRAM by toggling bit 29 of
 * EXT_MEM_CNTL and reading it back; POST stalls if the write is lost. The
 * names are those of the RAGE LT PRO's table 3-1 (RRG-G03300), but for its
 * "LT only" registers; the VT/RAGE RRG calls 7Ch GP_IO_CNTL.
 */
static int
mach64_gtb_latched(uint32_t reg)
{
    switch (reg & 0xfc) {
        case 0x28: /* TIMER_CONFIG */
        case 0x2c: /* MEM_BUF_CNTL */
        case 0x34: /* MEM_ADDR_CONFIG */
        case 0x38: /* CRT_TRAP */
        case 0x3c: /* I2C_CNTL_0 */
        case 0x54:
        case 0x58:
        case 0x5c:
        case 0x74:
        case 0x7c: /* HW_DEBUG */
        case 0x88: /* SCRATCH_REG2 */
        case 0x8c: /* SCRATCH_REG3 */
        case 0x94: /* CONFIG_STAT1 */
        case 0x98: /* CONFIG_STAT2 */
        case 0x9c:
        case 0xa4:
        case 0xa8:
        case 0xac: /* EXT_MEM_CNTL */
        case 0xbc: /* I2C_CNTL_1 */
        case 0xc8:
        case 0xcc:
        case 0xd4: /* CUSTOM_MACRO_CNTL */
        case 0xd8:
        case 0xe8: /* CRC_SIG */
        case 0xfc: /* ECh-F8h are the MPP's (mach64_mpp_readb()) */
            return 1;
        default:
            return 0;
    }
}

/* The GT-B's own registers in block 0: returns 0 for those of the core. */
static int
mach64_gtb_readb(mach64_t *mach64, uint32_t addr, uint8_t *val)
{
    const uint32_t reg = addr & 0x3ff;
    uint32_t       dword;

    if (reg >= 0x100) {
        if (!mach64_3d_read(mach64, addr, &dword))
            return 0;
        *val = dword >> ((addr & 3) * 8);
    } else if ((reg & 0xfc) == 0x78)
        *val = mach64_gtb_gp_io_read(mach64, addr);
    else if (mach64->chip->i2c_engine && (((reg & 0xfc) == 0x3c) || ((reg & 0xfc) == 0xbc)))
        *val = mach64_ragepro_i2c_readb(mach64, reg);
    else if (mach64->chip->lt_crtc2 && (reg < 0x50) && mach64_lt_crtc_reg(mach64, reg))
        *val = *mach64_lt_crtc_reg(mach64, reg) >> ((addr & 3) * 8);
    else if (mach64->chip->lcd_regs && ((reg & 0xfc) == 0xa8))
        /* The Rage XL's LCD_DATA (2Ah), the register LCD_INDEX (29h, kept
           as written) selects (XL/XC RRG 8-1). No panel: MONDET_SENSE and
           GUI_ACTIVE read 0 in LCD_INDEX. */
    {
        uint32_t lcd = mach64->lcd_regs[mach64->gtb_regs[0xa4] & 0x3f];

        if (mach64->chip->lt_pm && ((mach64->gtb_regs[0xa4] & 0x3f) == RAGELT_LCD_POWER_MANAGEMENT))
            lcd = (lcd & ~RAGELT_PWR_MGT_STATUS) | mach64_lt_pm_status(mach64);

        if ((mach64->gtb_regs[0xa4] & 0x3f) == RAGEXL_LCD_LT_GIO) {
            /* The pins read back as the DDC lines are. */
            lcd &= ~(RAGEXL_LT_GIO_15 | RAGEXL_LT_GIO_16);
            if (i2c_gpio_get_sda(mach64->i2c))
                lcd |= mach64->chip->lt_gio_sda;
            if (i2c_gpio_get_scl(mach64->i2c))
                lcd |= mach64->chip->lt_gio_scl;
        }
        *val = lcd >> ((addr & 3) * 8);
    } else if (mach64_gtb_latched(reg))
        *val = mach64->gtb_regs[reg];
    else
        return 0;
    return 1;
}

static int
mach64_gtb_writeb(mach64_t *mach64, uint32_t addr, uint8_t val)
{
    const uint32_t reg = addr & 0xff;

    if ((reg & 0xfc) == 0x78) {
        WRITE8(addr, mach64->gp_io, val);
        mach64_gtb_gp_io_drive(mach64);
    } else if (mach64->chip->lt_crtc2 && (reg < 0x50) && mach64_lt_crtc_reg(mach64, reg)) {
        uint32_t *crtc = mach64_lt_crtc_reg(mach64, reg);

        WRITE8(addr, *crtc, val);
    } else if (mach64->chip->lcd_regs && ((reg & 0xfc) == 0xa8)) {
        WRITE8(addr, mach64->lcd_regs[mach64->gtb_regs[0xa4] & 0x3f], val);
        if ((mach64->gtb_regs[0xa4] & 0x3f) == RAGEXL_LCD_LT_GIO)
            mach64_ragexl_lt_gio_drive(mach64);
        if (mach64->chip->lt_pm && ((mach64->gtb_regs[0xa4] & 0x3f) == RAGELT_LCD_POWER_MANAGEMENT))
            mach64_update_dpms(mach64);
    } else if (mach64->chip->i2c_engine && (((reg & 0xfc) == 0x3c) || ((reg & 0xfc) == 0xbc)))
        mach64_ragepro_i2c_writeb(mach64, reg, val);
    else if (mach64_gtb_latched(reg))
        mach64->gtb_regs[reg] = val;
    else
        return 0;
    return 1;
}

uint8_t
mach64_ext_readb(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint8_t   ret    = 0xff;

    svga_t   *svga   = &mach64->svga;

    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        ret = svga->mapping.read_b(addr, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        if ((mach64->chip->gtb_regs || ((mach64->chip->engine3d != MACH64_3D_NONE) && ((addr & 0x3ff) >= 0x100))) && (addr & 0x400) && mach64_gtb_readb(mach64, addr, &ret))
            return ret;
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400)) {
            uint32_t dword;

            if (mach64_ragepro_blk1_read(mach64, addr & 0x3ff, &dword))
                return dword >> ((addr & 3) * 8);
        }
        if (!(addr & 0x400) && (mach64->chip->overlay == MACH64_OVERLAY_VT)) {
            ret = mach64->vt_blk1[(addr & 0x3ff) >> 2] >> ((addr & 3) * 8);
        } else if (!(addr & 0x400)) {
            mach64_log("mach64_ext_readb: addr=%04x\n", addr);
            switch (addr & 0x3ff) {
                case 0x00 ... 0x03:
                    READ8(addr, mach64->overlay_y_x_start);
                    break;
                case 0x04 ... 0x07:
                    READ8(addr, mach64->overlay_y_x_end);
                    break;
                case 0x08 ... 0x0b:
                    READ8(addr, mach64->overlay_video_key_clr);
                    break;
                case 0x0c ... 0x0f:
                    READ8(addr, mach64->overlay_video_key_msk);
                    break;
                case 0x10 ... 0x13:
                    READ8(addr, mach64->overlay_graphics_key_clr);
                    break;
                case 0x14 ... 0x17:
                    READ8(addr, mach64->overlay_graphics_key_msk);
                    break;
                case 0x18 ... 0x1b:
                    READ8(addr, mach64->overlay_key_cntl);
                    break;
                case 0x20 ... 0x23:
                    READ8(addr, mach64->overlay_scale_inc);
                    break;
                case 0x24 ... 0x27:
                    READ8(addr, mach64->overlay_scale_cntl);
                    break;
                case 0x28 ... 0x2b:
                    READ8(addr, mach64->scaler_height_width);
                    break;
                case 0x34 ... 0x37:
                    READ8(addr, mach64->scaler_buf_offset[0]);
                    break;
                case 0x38 ... 0x3b: // optimise
                    READ8(addr, mach64->scaler_buf_offset[1]);
                    break;
                case 0x3c ... 0x3f:
                    READ8(addr, mach64->scaler_buf_pitch);
                    break;
                case 0x58 ... 0x5b:
                    READ8(addr, mach64->overlay_exclusive_horz);
                    break;
                case 0x5c ... 0x5f:
                    READ8(addr, mach64->overlay_exclusive_vert);
                    break;
                case 0x4a:
                    ret = mach64->scaler_format;
                    break;
                case 0x4b:
                    ret = mach64->scaler_yuv_aper;
                    break;
                case 0x40 ... 0x49:
                case 0x4c ... 0x57:
                case 0x60 ... 0x8f:
                    /* The GT-B's capture registers (CAPTURE_START_END to
                       ONESHOT_BUF_OFFSET, VT/RAGE RRG 4-117): read back as
                       written. ATI's Rage Pro VxD (macxw4 4.11) reads
                       CAPTURE_CONFIG back for the buffer mode and field. */
                    if (mach64->chip->overlay >= MACH64_OVERLAY_VTB) {
                        READ8(addr, mach64->gtb_capture[((addr & 0x3ff) - 0x40) >> 2]);
                    } else
                        ret = 0xff;
                    break;
                default:
                    ret = 0xff;
                    break;
            }
        } else {
            switch (addr & 0x3ff) {
                case 0x00 ... 0x03:
                    READ8(addr, mach64->crtc_h_total_disp);
                    break;
                case 0x04 ... 0x07:
                    READ8(addr, mach64->crtc_h_sync_strt_wid);
                    break;
                case 0x08 ... 0x0b:
                    READ8(addr, mach64->crtc_v_total_disp);
                    break;
                case 0x0c ... 0x0f:
                    READ8(addr, mach64->crtc_v_sync_strt_wid);
                    break;
                case 0x10 ... 0x11:
                    READ8(addr, mach64->crtc_vline); /* CRTC_VLINE, 10:0 RW (RRG 3-25) */
                    break;
                case 0x12 ... 0x13: {
                    uint32_t vline = mach64_crnt_vline(mach64);

                    READ8(addr - 2, vline);
                    break;
                }
                case 0x14 ... 0x17:
                    READ8(addr, mach64->crtc_off_pitch);
                    break;
                case 0x18 ... 0x1b: {
                    uint32_t cntl = mach64_crtc_int_cntl_read(mach64);

                    READ8(addr, cntl);
                    break;
                }
                case 0x1c ... 0x1f:
                    READ8(addr, mach64->crtc_gen_cntl);
                    break;
                case 0x20 ... 0x23:
                    READ8(addr, mach64->dsp_config);
                    break;
                case 0x24 ... 0x27:
                    READ8(addr, mach64->dsp_on_off);
                    break;
                case 0x40 ... 0x43:
                    READ8(addr, mach64->ovr_clr);
                    break;
                case 0x44 ... 0x47:
                    READ8(addr, mach64->ovr_wid_left_right);
                    break;
                case 0x48 ... 0x4b:
                    READ8(addr, mach64->ovr_wid_top_bottom);
                    break;
                case 0x4c ... 0x4f:
                    READ8(addr, mach64->vga_dsp_config);
                    break;
                case 0x50 ... 0x53:
                    READ8(addr, mach64->vga_dsp_on_off);
                    break;
                case 0x60 ... 0x63:
                    READ8(addr, mach64->cur_clr0);
                    break;
                case 0x64 ... 0x67:
                    READ8(addr, mach64->cur_clr1);
                    break;
                case 0x68 ... 0x6b:
                    READ8(addr, mach64->cur_offset);
                    break;
                case 0x6c ... 0x6f:
                    READ8(addr, mach64->cur_horz_vert_posn);
                    break;
                case 0x70 ... 0x73:
                    READ8(addr, mach64->cur_horz_vert_off);
                    break;
                case 0x78 ... 0x7b:
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT) {
                        READ8(addr, mach64->gp_io); /* GP_IO (VT/RAGE RRG 4-4) */
                        break;
                    }
                    if ((addr & 3) == 0)
                        goto gp_io_78;
                    if ((addr & 3) >= 2)
                        goto gp_io_7a;
                    ret = 0x30;
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT3)
                    {
                        ret = (((i2c_gpio_get_scl(mach64->i2c_tv) << 3)) & (~(mach64->gp_io >> 24) & 0xFF)) | ((mach64->gp_io >> 8) & (mach64->gp_io >> 24) & 0xFF);
                        ret &= ~((1 << 4) | (1 << 5));
                        ret |= (i2c_gpio_get_scl(mach64->i2c) << 5) | (i2c_gpio_get_sda(mach64->i2c) << 4);
                        break;
                    }
                    break;
                gp_io_78:
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT3)
                    {
                        ret = ((i2c_gpio_get_sda(mach64->i2c_tv) << 4) & (~(mach64->gp_io >> 16) & 0xFF)) | ((mach64->gp_io & 0xFF) & ((mach64->gp_io >> 16) & 0xFF));
                        break;
                    }
                gp_io_7a:
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT3)
                        READ8(addr, mach64->gp_io);
                    //                pclog("GPIO READ 0x%X, 0x00\n", addr & 0x3ff);
                    break;
                case 0x7c ... 0x7f:
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT)
                        READ8(addr, mach64->gp_io_cntl);
                    break;
                case 0x80 ... 0x83:
                    READ8(addr, mach64->scratch_reg0);
                    break;
                case 0x84 ... 0x87:
                    READ8(addr, mach64->scratch_reg1);
                    break;
                case 0x90 ... 0x93:
                    /* PLL_DATA (23:16) reads the register PLL_ADDR selects
                       (RRG-G02700 B-1). */
                    if ((mach64->chip->pll != MACH64_PLL_ICS2595) && ((addr & 3) == 2))
                        ret = mach64->pll_regs[mach64->pll_addr];
                    else
                        READ8(addr, mach64->clock_cntl);
                    break;
                case 0xb0 ... 0xb3:
                    READ8(addr, mach64->mem_cntl);
                    break;
                case 0xb4:
                    ret = (mach64->bank_w[0] >> 15);
                    break;
                case 0xb6:
                    ret = (mach64->bank_w[1] >> 15);
                    break;
                case 0xb8:
                    ret = (mach64->bank_r[0] >> 15);
                    break;
                case 0xba:
                    ret = (mach64->bank_r[1] >> 15); /* MEM_VGA_RP_SEL's RPS1 */
                    break;
                case 0xc0 ... 0xc3:
                    if (mach64->chip->dac == MACH64_DAC_68860)
                        ret = ati68860_ramdac_in((addr & 3) | ((mach64->dac_cntl & 3) << 2), 0, mach64->svga.ramdac, &mach64->svga);
                    else {
                        uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                        ret = svga_in(port_list[addr & 3], svga);
                    }
                    break;
                case 0xc4 ... 0xc6: // optimise
                    READ8(addr, mach64->dac_cntl);
                    /* DAC_CMP_OUTPUT (7): 1 when all three comparators are below
                       0.28 V (VT RRG 4-40), the same comparators the VGA's
                       switch sense (3C2h bit 4) reads. */
                    if ((addr & 3) == 0)
                        ret = mach64_dac_cntl_low(mach64);
                    break;
                case 0xc7:
                    READ8(addr, mach64->dac_cntl);
                    if (mach64_dac_cntl_ddc(mach64)) {
                        ret &= 0xf9;
                        if (i2c_gpio_get_scl(mach64->i2c))
                            ret |= 0x04;
                        if (i2c_gpio_get_sda(mach64->i2c))
                            ret |= 0x02;
                    }
                    break;
                case 0xa0 ... 0xa3:
                    READ8(addr, mach64->bus_cntl);
                    break;
                case 0xd0 ... 0xd3:
                    READ8(addr, mach64->gen_test_cntl);
                    break;
                case 0xe8 ... 0xeb:
                    /* CONFIG_STAT1: nothing set on this board (CFG_PCI_DAC_CFG 0). */
                    ret = 0x00;
                    break;
                case 0xec ... 0xfb:
                    if (mach64->chip->mpp)
                        ret = mach64_mpp_readb(mach64, addr);
                    break;
                case 0xdc ... 0xdf:
                    /* "All except CONFIG_CNTL have memory mapped register
                       aliases" on the GX (RRG 1-3): reached through I/O only. */
                    if (!mach64->chip->config_ct)
                        break;
                    mach64_sync_ap_loc(mach64);
                    READ8(addr, mach64->config_cntl);
                    break;
                case 0xe0 ... 0xe3:
                    /* CFG_CHIP_CLASS (23:16): 00h, "80h when VGA disabled"
                       (VT/RAGE RRG 4-17). */
                    {
                        const uint32_t id = mach64_vga_enabled(mach64) ? mach64->config_chip_id : (mach64->config_chip_id | 0x00800000);

                        READ8(addr, id);
                    }
                    break;
                case 0xe4 ... 0xe7:
                    READ8(addr, mach64->config_stat0);
                    break;
                case 0x100 ... 0x103:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_off_pitch);
                    break;
                /* DST_Y_X: Y in 14:0, X in 28:16 (RRG 3-55). */
                case 0x104 ... 0x105: /* DST_X */
                case 0x11c ... 0x11d: /* DST_X_WIDTH's X */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr + 2, mach64->dst_y_x);
                    break;
                case 0x108 ... 0x109: /* DST_Y */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_y_x);
                    break;
                case 0x10c ... 0x10f:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_y_x);
                    break;
                case 0x2e8 ... 0x2eb:
                    /* DST_X_Y and DST_WIDTH_HEIGHT (0_BA, 0_BB) are VT-B
                       registers: neither the GX nor the VT book has them.
                       The GT-B (Rage II+) is of the same generation. */
                    ret = 0;
                    if (!mach64->chip->gui_vtb)
                        break;
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr ^ 2, mach64->dst_y_x);
                    break;
                case 0x2ec ... 0x2ef:
                    ret = 0;
                    if (!mach64->chip->gui_vtb)
                        break;
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr ^ 2, mach64->dst_height_width);
                    break;
                case 0x110 ... 0x111: // optimise
                    addr += 2;
                    fallthrough;
                    // probably can be optimised but might be a little slower?
                case 0x114 ... 0x115:
                case 0x118 ... 0x119:
                case 0x11a ... 0x11b:
                case 0x11e ... 0x11f:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_height_width);
                    break;
                case 0x120 ... 0x123:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_bres_lnth);
                    break;
                case 0x124 ... 0x127:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_bres_err);
                    break;
                case 0x128 ... 0x12b:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_bres_inc);
                    break;
                case 0x12c ... 0x12f:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_bres_dec);
                    break;
                case 0x130 ... 0x133:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_cntl);
                    break;
                case 0x180 ... 0x183:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_off_pitch);
                    break;
                case 0x184 ... 0x185: /* SRC_X: SRC_Y_X 28:16 (RRG 3-99) */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr + 2, mach64->src_y_x);
                    break;
                case 0x188 ... 0x189: /* SRC_Y: 14:0 */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_y_x);
                    break;
                case 0x18c ... 0x18f:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_y_x);
                    break;
                case 0x190 ... 0x191:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr + 2, mach64->src_height1_width1);
                    break;
                case 0x194 ... 0x195:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_height1_width1);
                    break;
                case 0x198 ... 0x19b:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_height1_width1);
                    break;
                case 0x19c ... 0x19d: /* SRC_X_START: SRC_Y_X_START 28:16 (RRG 3-100) */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr + 2, mach64->src_y_x_start);
                    break;
                case 0x1a0 ... 0x1a1: /* SRC_Y_START: SRC_Y_X_START 14:0 */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_y_x_start);
                    break;
                case 0x1a4 ... 0x1a7:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_y_x_start);
                    break;
                case 0x1a8 ... 0x1a9:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr + 2, mach64->src_height2_width2);
                    break;
                case 0x1ac ... 0x1ad:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_height2_width2);
                    break;
                case 0x1b0 ... 0x1b3:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_height2_width2);
                    break;
                case 0x1b4 ... 0x1b7:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->src_cntl);
                    break;
                case 0x240 ... 0x243:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->host_cntl);
                    break;
                case 0x280 ... 0x283:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->pat_reg0);
                    break;
                case 0x284 ... 0x287:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->pat_reg1);
                    break;
                case 0x288 ... 0x28b:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->pat_cntl);
                    break;
                case 0x2a0 ... 0x2a1:
                case 0x2a8 ... 0x2a9: // optimise
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->sc_left_right);
                    break;
                case 0x2a4 ... 0x2a5:
                    addr += 2;
                    fallthrough;
                case 0x2aa ... 0x2ab:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->sc_left_right);
                    break;
                case 0x2ac ... 0x2ad:
                case 0x2b4 ... 0x2b5:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->sc_top_bottom);
                    break;
                case 0x2b0 ... 0x2b1:
                    addr += 2;
                    fallthrough;
                case 0x2b6 ... 0x2b7:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->sc_top_bottom);
                    break;
                case 0x2c0 ... 0x2c3:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dp_bkgd_clr);
                    break;
                case 0x2c4 ... 0x2c7:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dp_frgd_clr);
                    break;
                case 0x2c8 ... 0x2cb:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->write_mask);
                    break;
                case 0x2cc ... 0x2cf:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->chain_mask);
                    break;
                case 0x2d0 ... 0x2d3:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dp_pix_width);
                    break;
                case 0x2d4 ... 0x2d7:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dp_mix);
                    break;
                case 0x2d8 ... 0x2db:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dp_src);
                    break;
                case 0x300 ... 0x303:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->clr_cmp_clr);
                    break;
                case 0x304 ... 0x307:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->clr_cmp_mask);
                    break;
                case 0x308 ... 0x30b:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->clr_cmp_cntl);
                    break;
                case 0x310 ... 0x311:
                    /* FIFO_STAT: a '1' for each filled entry of the 16-deep
                       command FIFO (RRG 3-56). */
                    if (!mach64->blitter_busy)
                        mach64_wake_fifo_thread(mach64);
                    {
                        int      n    = FIFO_ENTRIES;
                        uint32_t bits = (n >= 16) ? 0xffff : ((1u << n) - 1);

                        ret = (addr & 1) ? (bits >> 8) : (bits & 0xff);
                    }
                    break;
                case 0x320 ... 0x323:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->context_mask);
                    break;
                case 0x32c ... 0x32f:
                    /* CONTEXT_LOAD_CNTL is read/write (RRG 3-15, VT/RAGE
                       RRG 4-103). */
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->context_load_cntl);
                    break;
                case 0x330 ... 0x331:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr, mach64->dst_cntl);
                    break;
                case 0x332:
                    mach64_wait_fifo_idle(mach64);
                    READ8(addr - 2, mach64->src_cntl);
                    break;
                case 0x333:
                    /* GUI_TRAJ_CNTL 31:24: PAT_CNTL (26:24), HOST_BYTE_ALIGN
                       (28) and, from the CT, HOST_BIG_ENDIAN_EN (29) --
                       HOST_CNTL's two bits (VT/RAGE RRG 4-104). */
                    mach64_wait_fifo_idle(mach64);
                    ret = (mach64->pat_cntl & 7) | ((mach64->host_cntl & HOST_BYTE_ALIGN) ? 0x10 : 0);
                    if (mach64->chip->gui_ct && (mach64->host_cntl & 2))
                        ret |= 0x20;
                    break;
                case 0x338:
                    /* GUI_ACTIVE: the FIFO, or an operation still running --
                       one waiting on host data included (RRG 3-61). */
                    if (!mach64->blitter_busy)
                        mach64_wake_fifo_thread(mach64);
                    ret = (!FIFO_EMPTY || mach64->blitter_busy || mach64->accel.busy) ? 1 : 0;
                    break;
                case 0x339: {
                    /* DSTX/DSTY against the scissors, bits 8-11. */
                    int x  = ((int) (mach64->dst_y_x << 3)) >> 19;
                    int y  = ((int) (mach64->dst_y_x << 17)) >> 17;
                    const int sc_shift = 32 - mach64->chip->sc_x_bits;
                    int sl = ((int) (mach64->sc_left_right << sc_shift)) >> sc_shift;
                    int sr = ((int) ((mach64->sc_left_right >> 16) << sc_shift)) >> sc_shift;
                    int st = ((int) (mach64->sc_top_bottom << 17)) >> 17;
                    int sb = ((int) (mach64->sc_top_bottom << 1)) >> 17;

                    mach64_wait_fifo_idle(mach64);
                    ret = ((x < sl) ? 1 : 0) | ((x > sr) ? 2 : 0) | ((y < st) ? 4 : 0) | ((y > sb) ? 8 : 0);
                    break;
                }
                case 0x33a:
                    /* The CT's FIFO count; nothing there on the GX (RRG 3-61). */
                    ret = mach64->chip->gui_ct ? (FIFO_EMPTY ? 32 : 31) : 0;
                    break;
                default:
                    ret = 0;
                    break;
            }
        }
        if ((addr & 0x3fc) != 0x018)
            mach64_log("mach64_ext_readb : addr %08X ret %02X\n", addr, ret);
    }
    return ret;
}

uint16_t
mach64_ext_readw(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint16_t  ret    = 0xffff;
    uint32_t  dword;

    const svga_t   *svga   = &mach64->svga;

    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        ret = svga->mapping.read_w(addr, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        /* A 3D register in one read, not two halves. */
        if ((mach64->chip->engine3d != MACH64_3D_NONE) && (addr & 0x400) && (addr & 0x300) && ((addr & 3) <= 2) && mach64_3d_read(mach64, addr, &dword))
            return dword >> ((addr & 3) * 8);
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400) && ((addr & 3) <= 2) && mach64_ragepro_blk1_read(mach64, addr & 0x3ff, &dword))
            return dword >> ((addr & 3) * 8);
        if (!(addr & 0x400)) {
            mach64_log("mach64_ext_readw: addr=%04x\n", addr);
            ret = mach64_ext_readb(addr, priv);
            ret |= mach64_ext_readb(addr + 1, priv) << 8;
        } else // optimise
            switch (addr & 0x3fe) {
            case 0xb4: case 0xb6:
                    ret = (mach64->bank_w[(addr & 2) >> 1] >> 15);
                    break;
            case 0xb8: case 0xba:
                    ret = (mach64->bank_r[(addr & 2) >> 1] >> 15);
                    break;
            default:
                    ret = mach64_ext_readb(addr, priv);
                    ret |= mach64_ext_readb(addr + 1, priv) << 8;
                    break;
            }
        if ((addr & 0x3fc) != 0x018)
            mach64_log("mach64_ext_readw : addr %08X ret %04X\n", addr, ret);
    }
    return ret;
}

uint32_t
mach64_ext_readl(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint32_t  ret    = 0xffffffff;

    const svga_t   *svga   = &mach64->svga;

    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        ret = svga->mapping.read_l(addr, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        /* A 3D register in one read, not four bytes. */
        if ((mach64->chip->engine3d != MACH64_3D_NONE) && (addr & 0x400) && (addr & 0x300) && !(addr & 3) && mach64_3d_read(mach64, addr, &ret))
            return ret;
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400) && !(addr & 3) && mach64_ragepro_blk1_read(mach64, addr & 0x3ff, &ret))
            return ret;
        if (!(addr & 0x400)) {
            mach64_log("mach64_ext_readl: addr=%04x\n", addr);
            ret = mach64_ext_readw(addr, priv);
            ret |= mach64_ext_readw(addr + 2, priv) << 16;
        } else
            switch (addr & 0x3fc) {
            case 0x18:
                    ret = mach64_crtc_int_cntl_read(mach64);
                    break;
            case 0xb4:
                    ret = (mach64->bank_w[0] >> 15) | ((mach64->bank_w[1] >> 15) << 16);
                    break;
            case 0xb8:
                    ret = (mach64->bank_r[0] >> 15) | ((mach64->bank_r[1] >> 15) << 16);
                    break;
            default:
                    ret = mach64_ext_readw(addr, priv);
                    ret |= mach64_ext_readw(addr + 2, priv) << 16;
                    break;
            }
        if ((addr & 0x3fc) != 0x018)
            mach64_log("mach64_ext_readl : addr %08X ret %08X\n", addr, ret);
    }
    return ret;
}

void
mach64_ext_writeb(uint32_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;


    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        svga->mapping.write_b(addr, val, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        mach64_log("mach64_ext_writeb : addr %08X val %02X\n", addr, val);

        if (mach64->chip->gtb_regs && ((addr & 0x700) == 0x400) && mach64_gtb_writeb(mach64, addr, val))
            return;
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400) && mach64_ragepro_blk1_write(mach64, addr & 0x3ff, val, 1))
            return;
        if (!(addr & 0x400) && (mach64->chip->overlay == MACH64_OVERLAY_VT)) {
            const int      reg   = (addr & 0x3ff) >> 2;
            const int      shift = (addr & 3) * 8;
            const uint32_t m     = mach64_vt_blk1_mask(mach64, reg);

            val = (val & (m >> shift)) & 0xff;
            mach64->vt_blk1[reg] = (mach64->vt_blk1[reg] & ~(0xffu << shift)) | ((uint32_t) val << shift);
        }
        if (!(addr & 0x400)) {
            if ((mach64->chip->overlay >= MACH64_OVERLAY_VTB) && ((addr & 0x3ff) >= 0x40) && ((addr & 0x3ff) < 0x90))
                WRITE8(addr, mach64->gtb_capture[((addr & 0x3ff) - 0x40) >> 2], val);
            switch (addr & 0x3ff) {
                case 0x00 ... 0x03:
                    WRITE8(addr, mach64->overlay_y_x_start, val);
                    mach64_overlay_lock_write(mach64, addr, val);
                    break;
                case 0x04 ... 0x07:
                    WRITE8(addr, mach64->overlay_y_x_end, val);
                    mach64_overlay_lock_write(mach64, addr, val);
                    break;
                case 0x08 ... 0x0b:
                    WRITE8(addr, mach64->overlay_video_key_clr, val);
                    break;
                case 0x0c ... 0x0f:
                    WRITE8(addr, mach64->overlay_video_key_msk, val);
                    break;
                case 0x10 ... 0x13:
                    WRITE8(addr, mach64->overlay_graphics_key_clr, val);
                    break;
                case 0x14 ... 0x17:
                    WRITE8(addr, mach64->overlay_graphics_key_msk, val);
                    break;
                case 0x18 ... 0x1b:
                    WRITE8(addr, mach64->overlay_key_cntl, val);
                    break;
                case 0x20 ... 0x23:
                    WRITE8(addr, mach64->overlay_scale_inc, val);
                    break;
                case 0x24 ... 0x27:
                    WRITE8(addr, mach64->overlay_scale_cntl, val);
                    break;
                case 0x28 ... 0x2b:
                    WRITE8(addr, mach64->scaler_height_width, val);
                    break;
                case 0x34 ... 0x37:
                    WRITE8(addr, mach64->scaler_buf_offset[0], val);
                    break;
                case 0x38 ... 0x3b: // optimise
                    WRITE8(addr, mach64->scaler_buf_offset[1], val);
                    break;
                case 0x3c ... 0x3f:
                    WRITE8(addr, mach64->scaler_buf_pitch, val);
                    break;
                case 0x4a:
                    mach64->scaler_format = val & 0xf;
                    break;
                case 0x4b:
                    mach64->scaler_yuv_aper = val;
                    break;
                case 0x58 ... 0x5b:
                    WRITE8(addr, mach64->overlay_exclusive_horz, val);
                    break;
                case 0x5c ... 0x5f:
                    WRITE8(addr, mach64->overlay_exclusive_vert, val);
                    break;
                case 0x80 ... 0x83:
                    WRITE8(addr, mach64->buf_offset[0], val);
                    break;
                case 0x8c ... 0x8f:
                    WRITE8(addr, mach64->buf_pitch[0], val);
                    break;
                case 0x98 ... 0x9b:
                    WRITE8(addr, mach64->buf_offset[1], val);
                    break;
                case 0xa4 ... 0xa7:
                    WRITE8(addr, mach64->buf_pitch[1], val);
                    break;
                default:
                    break;
            }

            mach64_log("mach64_ext_writeb: addr=%04x val=%02x\n", addr, val);
        } else if (addr & 0x300) {
            mach64_queue(mach64, addr & 0x3ff, val, FIFO_WRITE_BYTE);
        } else {
            mach64_log("mach64_ext_writeb: addr=%04x val=%02x\n", addr & 0x3ff, val);
            switch (addr & 0x3ff) {
                case 0x00 ... 0x03:
                    WRITE8(addr, mach64->crtc_h_total_disp, val);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x04 ... 0x07:
                    WRITE8(addr, mach64->crtc_h_sync_strt_wid, val);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x08 ... 0x0b:
                    WRITE8(addr, mach64->crtc_v_total_disp, val);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x0c ... 0x0f:
                    WRITE8(addr, mach64->crtc_v_sync_strt_wid, val);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x10 ... 0x11:
                    WRITE8(addr, mach64->crtc_vline, val); /* CRTC_VLINE */
                    mach64->crtc_vline &= 0x7ff;
                    break;
                case 0x14 ... 0x17:
                    WRITE8(addr, mach64->crtc_off_pitch, val);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x18 ... 0x1b: {
                    const uint32_t en   = mach64_crtc_int_en(mach64);
                    const uint32_t lane = 0xffu << ((addr & 3) * 8);
                    const uint32_t v    = (uint32_t) val << ((addr & 3) * 8);

                    mach64->crtc_int_cntl = (mach64->crtc_int_cntl & ~(en & lane)) | (v & en);
                    mach64->crtc_int_cntl &= ~(v & (en << 1)); /* the acknowledges */
                    if (mach64->chip->vblank_bit2_int)
                        mach64->crtc_int_cntl &= ~(v & 0x80000000); /* CRTC_VBLANK_BIT2_INT */
                    mach64_update_irqs(mach64);
                    break;
                }
                case 0x1c ... 0x1f:
                    WRITE8(addr, mach64->crtc_gen_cntl, val);
                    /* The CPU reaches memory linearly, without the VGA's planes,
                       under the accelerator CRTC (CRTC_EXT_DISP_EN and CRTC_EN,
                       bits 24 and 25) and, from the CT, under VGA_ATI_LINEAR (bit
                       27, "linear addressing through VGA aperture"; the GX's
                       register ends at bit 25, RRG 3-17, VT/RAGE RRG 4-28). The
                       SVGA core's fast write path depends on it too. */
                    svga->fb_only = (((mach64->crtc_gen_cntl >> 24) & 3) == 3) ||
                                    (!mach64->chip->ati_vga_ext && (mach64->crtc_gen_cntl & (1u << 27)));
                    svga->fast    = (svga->gdcreg[8] == 0xff && !(svga->gdcreg[3] & 0x18) && !svga->gdcreg[1]) &&
                                    ((svga->chain4 && (svga->packed_chain4 || svga->force_old_addr)) || svga->fb_only) &&
                                    !(svga->adv_flags & FLAG_ADDR_BY8);
                    mach64_update_dpms(mach64);
                    svga_recalctimings(&mach64->svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                    break;
                case 0x20 ... 0x23:
                    WRITE8(addr, mach64->dsp_config, val);
                    break;
                case 0x24 ... 0x27:
                    WRITE8(addr, mach64->dsp_on_off, val);
                    break;
                case 0x4c ... 0x4f:
                    WRITE8(addr, mach64->vga_dsp_config, val);
                    break;
                case 0x50 ... 0x53:
                    WRITE8(addr, mach64->vga_dsp_on_off, val);
                    break;
                case 0x40 ... 0x43:
                    WRITE8(addr, mach64->ovr_clr, val);
                    mach64_update_overscan(mach64);
                    break;
                case 0x44 ... 0x47:
                    WRITE8(addr, mach64->ovr_wid_left_right, val);
                    svga_recalctimings(svga);
                    break;
                case 0x48 ... 0x4b:
                    WRITE8(addr, mach64->ovr_wid_top_bottom, val);
                    svga_recalctimings(svga);
                    break;
                case 0x60 ... 0x63:
                    WRITE8(addr, mach64->cur_clr0, val);
                    break;
                case 0x64 ... 0x67:
                    WRITE8(addr, mach64->cur_clr1, val);
                    break;
                case 0x68 ... 0x6b:
                    WRITE8(addr, mach64->cur_offset, val);
                    if (mach64->chip->dac == MACH64_DAC_68860)
                        svga->dac_hwcursor.addr = (mach64->cur_offset & 0xfffff) << 3;
                    else
                        svga->hwcursor.addr = (mach64->cur_offset & 0xfffff) << 3;
                    break;
                case 0x6c ... 0x6f:
                    WRITE8(addr, mach64->cur_horz_vert_posn, val);
                    if (mach64->chip->dac == MACH64_DAC_68860) {
                        svga->dac_hwcursor.x = mach64->cur_horz_vert_posn & 0x7ff;
                        svga->dac_hwcursor.y = (mach64->cur_horz_vert_posn >> 16) & 0x7ff;
                    } else {
                        svga->hwcursor.x = mach64->cur_horz_vert_posn & 0x7ff;
                        svga->hwcursor.y = (mach64->cur_horz_vert_posn >> 16) & 0x7ff;
                    }
                    break;
                case 0x70 ... 0x73:
                    WRITE8(addr, mach64->cur_horz_vert_off, val);
                    if (mach64->chip->dac == MACH64_DAC_68860) {
                        svga->dac_hwcursor.xoff = mach64->cur_horz_vert_off & 0x3f;
                        svga->dac_hwcursor.yoff = (mach64->cur_horz_vert_off >> 16) & 0x3f;
                    } else {
                        svga->hwcursor.xoff = mach64->cur_horz_vert_off & 0x3f;
                        svga->hwcursor.yoff = (mach64->cur_horz_vert_off >> 16) & 0x3f;
                    }
                    break;
                case 0x7c ... 0x7f:
                    /* GP_IO_CNTL: GP_IO_EN (31), GP_IO_MODE (3:0) (VT/RAGE
                       RRG 4-3). */
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT) {
                        WRITE8(addr, mach64->gp_io_cntl, val);
                        mach64->gp_io_cntl &= 0x8000000f;
                    }
                    break;
                case 0x78 ... 0x7b:
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT)
                        WRITE8(addr, mach64->gp_io, val); /* GP_IO (VT/RAGE RRG 4-4) */
                    if (mach64->chip->gp_io == MACH64_GP_IO_VT3) {
                        WRITE8(addr, mach64->gp_io, val);
                        {
                            i2c_gpio_set(mach64->i2c_tv, !!(mach64->gp_io & (1 << 11)) || !(mach64->gp_io & (1 << (11 + 16))), !!(mach64->gp_io & (1 << 4)) || !(mach64->gp_io & (1 << (4 + 16))));
                            i2c_gpio_set(mach64->i2c, !!(mach64->gp_io & (1 << 13)) || !(mach64->gp_io & (1 << (13 + 16))), !!(mach64->gp_io & (1 << 12)) || !(mach64->gp_io & (1 << (12 + 16))));
                        }
                    }
                    break;
                case 0x80 ... 0x83:
                    WRITE8(addr, mach64->scratch_reg0, val);
                    break;
                case 0x84 ... 0x87:
                    WRITE8(addr, mach64->scratch_reg1, val);
                    break;
                case 0x90 ... 0x93:
                    WRITE8(addr, mach64->clock_cntl, val);
                    /* CLOCK_SEL, CLOCK_DIV and CLOCK_STROBE are all byte 0
                       (RRG 3-4): the other lanes would select clock 0. */
                    if (mach64->chip->pll == MACH64_PLL_ICS2595) {
                        if ((addr & 3) == 0)
                            ics2595_write(svga->clock_gen, val & 0x40, val & 0xf);
                    } else {
                        mach64_pll_write(mach64, addr, val);
                        ics2595_setclock(svga->clock_gen, mach64->pll_freq[mach64->clock_cntl & 3]);
                    }
                    svga_recalctimings(&mach64->svga);
                    break;
                case 0xb0 ... 0xb3:
                    WRITE8(addr, mach64->mem_cntl, val);
                    break;
                    // optimise
                case 0xb4:
                    mach64->bank_w[0] = (val & 0xff) << 15; /* 8-bit page: 32K pages over 8M (RRG 3-70) */
                    mach64_log("mach64 : write bank A0000-A7FFF set to %08X\n", mach64->bank_w[0]);
                    break;
                case 0xb6:
                    mach64->bank_w[1] = (val & 0xff) << 15;
                    mach64_log("mach64 : write bank A8000-AFFFF set to %08X\n", mach64->bank_w[1]);
                    break;
                case 0xb8:
                    mach64->bank_r[0] = (val & 0xff) << 15;
                    mach64_log("mach64 :  read bank A0000-A7FFF set to %08X\n", mach64->bank_r[0]);
                    break;
                case 0xba:
                    mach64->bank_r[1] = (val & 0xff) << 15;
                    mach64_log("mach64 :  read bank A8000-AFFFF set to %08X\n", mach64->bank_r[1]);
                    break;
                case 0xc0 ... 0xc3:
                    if (mach64->chip->dac == MACH64_DAC_68860)
                        ati68860_ramdac_out((addr & 3) | ((mach64->dac_cntl & 3) << 2), val, 0, svga->ramdac, svga);
                    else {
                        uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                        svga_out(port_list[addr & 3], val, svga);
                    }
                    break;
                case 0xc4 ... 0xc7:
                    {
                        const uint32_t type = mach64->dac_cntl & (7u << 16);

                        WRITE8(addr, mach64->dac_cntl, val);
                        /* DAC_TYPE (18:16) can be overwritten only on the GX and
                           CX (VT RRG 4-41). On the VT the read/write fields are
                           31, 29:24, 15:13, 8, 3 and 2, DAC_CMP_OUTPUT (7) is
                           read-only and the rest reserved (4-40). */
                        mach64->dac_cntl &= mach64->chip->dac_cntl_mask;
                        if (mach64->chip->dac == MACH64_DAC_INTERNAL)
                            mach64->dac_cntl = (mach64->dac_cntl & ~(7u << 16)) | type;
                    }
                    mach64_log("Ext RAMDAC TYPE write=%x, bit set=%03x.\n", addr & 0x3ff, mach64->dac_cntl & 0x100);
                    if ((addr & 3) >= 1) {
                        svga_set_ramdac_type(svga, !!(mach64->dac_cntl & 0x100));
                        if (mach64->chip->dac == MACH64_DAC_68860)
                            ati68860_set_ramdac_type(svga->ramdac, !!(mach64->dac_cntl & 0x100));
                    }
                    mach64_update_dpms(mach64);
                    if (mach64_dac_cntl_ddc(mach64))
                        i2c_gpio_set(mach64->i2c, !(mach64->dac_cntl & 0x20000000) || (mach64->dac_cntl & 0x04000000), !(mach64->dac_cntl & 0x10000000) || (mach64->dac_cntl & 0x02000000));
                    break;
                case 0xa0 ... 0xa3:
                    /* BUS_CNTL (RRG 3-2): bits 21 and 23 read as the FIFO and
                       host data error interrupts, and a written 1 acknowledges
                       one; a 0 leaves it (RRG-G02700 4-8). */
                    {
                        const uint32_t status = BUS_FIFO_ERR_INT | BUS_HOST_ERR_INT;
                        const uint32_t ack    = status & ((uint32_t) val << ((addr & 3) * 8));
                        uint32_t       old    = mach64->bus_cntl;

                        WRITE8(addr, mach64->bus_cntl, val);
                        mach64->bus_cntl = (mach64->bus_cntl & ~status) | (old & status & ~ack);
                        mach64_update_irqs(mach64);
                        if ((mach64->bus_cntl ^ old) & (1u << 12))
                            mach64_update_rom(mach64); /* BUS_ROM_DIS */
                        if (mach64->chip->blk1 && ((mach64->bus_cntl ^ old) & (1u << 27)))
                            mach64_updatemapping(mach64); /* BUS_EXT_REG_EN */
                        else if (mach64->chip->aux_aperture && ((mach64->bus_cntl ^ old) & (1u << 4)))
                            mach64_updatemapping(mach64); /* BUS_APER_REG_DIS */
                    }
                    break;
                case 0xe8 ... 0xeb:
                    break; /* CONFIG_STAT1 is read-only */
                case 0xec ... 0xfb:
                    if (mach64->chip->mpp)
                        mach64_mpp_writeb(mach64, addr, val);
                    break;
                case 0xd0 ... 0xd3:
                    /* GEN_GUI_EN (bit 8): "0 = Resets draw engine" (RRG 3-57). */
                    if (((addr & 3) == 1) && (mach64->gen_test_cntl & 0x100) && !(val & 0x01))
                        mach64_reset_engine(mach64);
                    WRITE8(addr, mach64->gen_test_cntl, val);
                    mach64_pll_gen_test_written(mach64);
                    /* GEN_EE_CHIP_SEL (bit 2) is the EEPROM's chip select and
                       GEN_EE_CLOCK (bit 1) its clock; the part sees either only
                       while GEN_EE_EN (bit 4) enables the interface, its pins
                       being shared with the display (Register Reference Guide,
                       GEN_TEST_CNTL). Bit 4 was taken for the chip select. */
                    {
                        int ee_en = !!(mach64->gen_test_cntl & 0x10);

                        ati_eeprom_write(&mach64->eeprom, ee_en && (mach64->gen_test_cntl & 0x04),
                                         ee_en && (mach64->gen_test_cntl & 0x02), mach64->gen_test_cntl & 0x01);
                    }
                    mach64->gen_test_cntl  = (mach64->gen_test_cntl & ~8) | (ati_eeprom_read(&mach64->eeprom) ? 8 : 0);
                    if (mach64->chip->dac == MACH64_DAC_68860)
                        svga->dac_hwcursor.ena = !!(mach64->gen_test_cntl & 0x80);
                    else
                        svga->hwcursor.ena = !!(mach64->gen_test_cntl & 0x80);
                    break;
                case 0xdc ... 0xdf:
                    if (!mach64->chip->config_ct)
                        break; /* no memory mapped alias on the GX (RRG 1-3) */
                    {
                        uint32_t old = mach64->config_cntl;

                        WRITE8(addr, mach64->config_cntl, val);
                        if (mach64->config_cntl != old)
                            mach64_updatemapping(mach64);
                        /* CFG_VGA_DIS moves the VGA's ports. */
                        if (((mach64->config_cntl ^ old) & (1u << 19)) && (!mach64->pci || (mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_IO)))
                            mach64_io_map(mach64);
                    }
                    break;
                case 0xe4 ... 0xe7:
                    if (mach64->chip->config_ct)
                        WRITE8(addr, mach64->config_stat0, val);
                    break;
                default:
                    break;
            }
        }
    }
}

void
mach64_ext_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;

    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        svga->mapping.write_w(addr, val, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        mach64_log("mach64_ext_writew : addr %08X val %04X\n", addr, val);
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400) && ((addr & 3) <= 2) && mach64_ragepro_blk1_write(mach64, addr & 0x3ff, val, 2))
            return;
        if (!(addr & 0x400)) {
            mach64_log("mach64_ext_writew: addr=%04x val=%04x\n", addr, val);
            mach64_ext_writeb(addr, val, priv);
            mach64_ext_writeb(addr + 1, val >> 8, priv);
        } else if (addr & 0x300) {
            mach64_queue(mach64, addr & 0x3fe, val, FIFO_WRITE_WORD);
        } else {
            switch (addr & 0x3fe) {
                case 0xb4:
                case 0xb6:
                    mach64->bank_w[(addr & 2) >> 1] = (val & 0xff) << 15;
                    break;
                case 0xb8:
                case 0xba:
                    mach64->bank_r[(addr & 2) >> 1] = (val & 0xff) << 15;
                    break;
                default:
                    mach64_ext_writeb(addr, val, priv);
                    mach64_ext_writeb(addr + 1, val >> 8, priv);
                    break;
            }
        }
    }
}

void
mach64_ext_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;

    if ((addr >= 0x000a0000) && (addr < 0x000bf800))
        svga->mapping.write_l(addr, val, svga->mapping.priv);
    else if ((addr < 0x000a0000) || ((addr >= 0x000bf800) && (addr <= 0x000bffff)) || (addr >= 0x00100000)) {
        if ((addr & 0x3c0) != 0x200)
            mach64_log("mach64_ext_writel : addr %08X val %08X\n", addr, val);
        if ((mach64->chip->busmaster != MACH64_BM_NONE) && !(addr & 0x400) && !(addr & 3) && mach64_ragepro_blk1_write(mach64, addr & 0x3ff, val, 4))
            return;
        if (!(addr & 0x400)) {
            mach64_log("mach64_ext_writel: addr=%04x val=%08x\n", addr, val);

            mach64_ext_writew(addr, val, priv);
            mach64_ext_writew(addr + 2, val >> 16, priv);
        } else if (addr & 0x300) {
            mach64_queue(mach64, addr & 0x3fc, val, FIFO_WRITE_DWORD);
        } else {
            switch (addr & 0x3fc) {
                case 0xb4:
                    mach64->bank_w[0] = (val & 0xff) << 15;
                    mach64->bank_w[1] = ((val >> 16) & 0xff) << 15;
                    break;
                case 0xb8:
                    mach64->bank_r[0] = (val & 0xff) << 15;
                    mach64->bank_r[1] = ((val >> 16) & 0xff) << 15;
                    break;
                default:
                    mach64_ext_writew(addr, val, priv);
                    mach64_ext_writew(addr + 2, val >> 16, priv);
                    break;
            }
        }
    }
}
