/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATi Mach64 graphics card 2D-accelerated portion.
 *          The ATi Mach64 is a 1994 Windows 2D accelerator.
 *          Technical information is available at: https://bitsavers.org/components/ati/RRG-S00700-05_mach64_Register_Reference_Guide_1999410.pdf
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 */

#include "vid_ati_mach64.h"

static void mach64_start_fill(mach64_t *mach64);
static void mach64_start_line(mach64_t *mach64);
static void mach64_blit(uint32_t cpu_dat, int count, mach64_t *mach64);
static void mach64_load_context(mach64_t *mach64);
static void mach64_rect_pieces(mach64_t *mach64, int n, int staged);

static void
mach64_recalc_dp_set_engine(mach64_t *mach64)
{
    static const unsigned int pitches[16] = {
        [0]  = 320, // fallback
        [1]  = 320,
        [2]  = 352,
        [3]  = 384,
        [4]  = 640,
        [5]  = 800,
        [6]  = 896,
        [7]  = 512,
        [8]  = 1024,
        [9]  = 1152,
        [10] = 1280,
        [11] = 400,
        [12] = 832,
        [13] = 1600,
        [14] = 448,
        [15] = 2048
    };

    mach64->dst_y_x          = 0;
    mach64->dst_height_width = 0;
    mach64->src_y_x          = 0;
    mach64->sc_top_bottom    = 0x3FFF0000;
    mach64->sc_left_right    = 0x1FFF0000;
    mach64->write_mask       = ~0u;
    mach64->clr_cmp_clr      = 0;
    mach64->clr_cmp_cntl     = 0;
    mach64->src_y_x_start    = 0;
    mach64->src_cntl &= ~((3 << 13) | (1 << 5) | (1 << 12));
    mach64->dst_cntl &= ~(7 << 13);
    mach64->dp_pix_width &= (1 << 13);

    mach64->dp_pix_width = (mach64->dp_pix_width & ~7) | ((mach64->dp_set_gui_engine >> 3) & 7);
    mach64->dp_pix_width = (mach64->dp_pix_width & ~(0xf << 8)) | ((mach64->dp_set_gui_engine & (1 << 6)) ? ((mach64->dp_pix_width & 7) << 8) : 0);

    mach64->dst_off_pitch = (262144 * ((mach64->dp_set_gui_engine >> 7) & 3)) & ((1 << 20) - 1);
    if (mach64->chip->usr_dst_pitch && !((mach64->dp_set_gui_engine >> 10) & 0xf))
        /* On the Rage Pro pitch 0 is USR_DST_PITCH's, in units of
           8 pixels as DST_PITCH: its Windows driver sets 80h at 1024 wide. */
        mach64->dst_off_pitch |= ((mach64->usr_dst_pitch * ((mach64->dp_set_gui_engine & (1 << 14)) ? 2 : 1)) & 0x3ff) << 22;
    else
        mach64->dst_off_pitch |= (((pitches[(mach64->dp_set_gui_engine >> 10) & 0xF]) * ((mach64->dp_set_gui_engine & (1 << 14)) ? 2 : 1)) / 8) << 22;

    mach64->src_off_pitch = 0;
    if (mach64->dp_set_gui_engine & (1 << 15))
        mach64->src_off_pitch = mach64->dst_off_pitch;

    switch ((mach64->dp_set_gui_engine >> 16) & 3) {
        case 0:
            mach64->src_height1_width1 = mach64->src_height2_width2 = (0x00080008);
            break;
        case 1:
            mach64->src_height1_width1 = mach64->src_height2_width2 = (0x00200001);
            break;
        case 2:
            mach64->src_height1_width1 = mach64->src_height2_width2 = (0x00180008);
            break;
    }

    switch ((mach64->dp_set_gui_engine >> 20) & 0xf) {
        case 0:
            pclog("unknown drawing combo2\n");
            break;
        case 1:
            mach64->dp_mix        = 0x070003;
            mach64->dp_src        = 0x0000100;
            mach64->gui_traj_cntl = 0x23;
            break;
        case 2:
            mach64->dp_src        = 0x200;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x3;
            break;
        case 3:
            mach64->dp_src        = 0x20100;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x3;
            break;
        case 4:
            mach64->dp_src        = 0x100;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x3;
            break;
        case 5:
            mach64->dp_src        = 0x10100;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x01000003;
            break;
        case 6:
            mach64->dp_src        = 0x100;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x3;
            break;
        case 7:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x30003;
            break;
        case 8:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0;
            break;
        case 9:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 1;
            break;
        case 10:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 2;
            break;
        case 11:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 3;
            break;
        case 12:
            mach64->dp_src        = 0x20100;
            mach64->dp_mix        = 0x70003;
            mach64->gui_traj_cntl = 0x1004001B;
            break;
        case 13:
            mach64->dp_src        = 0x20100;
            mach64->dp_mix        = 0x70003;
            mach64->gui_traj_cntl = 0x0004001B;
            break;
        case 14:
            pclog("unknown drawing combo\n");
            break;
        case 15:
            mach64->dp_src        = 0x300;
            mach64->dp_mix        = 0x70007;
            mach64->gui_traj_cntl = 0x0004001B;
            break;
    }
    mach64_accel_write_fifo_l(mach64, 0x330, mach64->gui_traj_cntl);
}

/* A write of the bits of DP_SET_GUI_ENGINE (0_BF) under mask. The register
   is the VT-B's: the VT and 3D Rage book (RRG-G02700) has none, and the
   earlier chips ignore the write. */
static void
mach64_dp_set_gui_engine_write(mach64_t *mach64, uint32_t val, uint32_t mask)
{
    if (!mach64->chip->gui_vtb)
        return;
    mach64->dp_set_gui_engine = (mach64->dp_set_gui_engine & ~mask) | (val & mask);
    mach64_recalc_dp_set_engine(mach64);
}

/* A draw engine register at addr was written. While a draw waits for host
   data, any other one but HOST_DATA (200h-23Fh) makes it "panic and
   complete the draw operation with a garbage color", which BUS_CNTL can
   interrupt on (RRG-G02700 4-80): the rest is drawn from zero host data
   and BUS_HOST_ERR_INT sets. */
void
mach64_accel_host_data_cut(mach64_t *mach64, uint32_t addr)
{
    if (!mach64->accel.busy || !mach64->accel.source_host || ((addr >= 0x200) && (addr < 0x240)))
        return;
    mach64_blit(0, -1, mach64);
    mach64->bus_cntl |= BUS_HOST_ERR_INT;
    mach64_update_irqs(mach64);
}

void
mach64_accel_write_fifo(mach64_t *mach64, uint32_t addr, uint8_t val)
{
    switch (addr & 0x3ff) {
        case 0x100 ... 0x103:
            WRITE8(addr, mach64->dst_off_pitch, val);
            break;
        case 0x104 ... 0x105:
        case 0x11c ... 0x11d:
            WRITE8(addr + 2, mach64->dst_y_x, val);
            break;
        case 0x108 ... 0x109:
            WRITE8(addr, mach64->dst_y_x, val);
            break;
        case 0x10c ... 0x10f:
            WRITE8(addr, mach64->dst_y_x, val);
            break;
        case 0x2e8 ... 0x2eb:
            /* DST_X_Y (0_BA) and DST_WIDTH_HEIGHT (0_BB) are VT-B registers,
               in neither the GX nor the VT book. The GT-B (Rage II+) is of
               the same generation and keeps them. */
            if (mach64->chip->gui_vtb)
                WRITE8(addr ^ 2, mach64->dst_y_x, val);
            break;
        case 0x110 ... 0x111:
            WRITE8(addr + 2, mach64->dst_height_width, val);
            /* Writing DST_WIDTH also writes DST_BRES_LNTH (RRG 3-51). */
            mach64->dst_bres_lnth = (mach64->dst_bres_lnth & ~0x7fff) | ((mach64->dst_height_width >> 16) & 0x1fff);
            break;
        case 0x114 ... 0x115:
        case 0x118 ... 0x11b:
        case 0x11e ... 0x11f:
            WRITE8(addr, mach64->dst_height_width, val);
            mach64->dst_bres_lnth = (mach64->dst_bres_lnth & ~0x7fff) | ((mach64->dst_height_width >> 16) & 0x1fff);
            fallthrough;
        case 0x113:
            if (((addr & 0x3ff) == 0x11b || (addr & 0x3ff) == 0x11f || (addr & 0x3ff) == 0x113) && !(val & 0x80)) {
start_blit_op:
                mach64_start_fill(mach64);
                /* DST_WIDTH is 13 bits and DST_HEIGHT 15 (RRG 3-48, 3-51). */
                if ((mach64->dst_height_width & 0x7fff) && (mach64->dst_height_width & 0x1fff0000) && !mach64->accel.source_host)
                    mach64_blit(0, -1, mach64);
                else if (!(mach64->dst_height_width & 0x7fff) || !(mach64->dst_height_width & 0x1fff0000))
                    mach64->accel.busy = 0;
            }
            break;

        case 0x2ec ... 0x2ef:
            if (!mach64->chip->gui_vtb)
                break;
            WRITE8(addr ^ 2, mach64->dst_height_width, val);
            mach64->dst_bres_lnth = (mach64->dst_bres_lnth & ~0x7fff) | ((mach64->dst_height_width >> 16) & 0x1fff);
            if ((addr & 0x3ff) == 0x2ef) {
                goto start_blit_op;
            }
            break;
        case 0x120 ... 0x123:
            WRITE8(addr, mach64->dst_bres_lnth, val);
            /* ... and DST_BRES_LNTH, DST_WIDTH (RRG 3-45). */
            mach64->dst_height_width = (mach64->dst_height_width & 0x7fff) | ((mach64->dst_bres_lnth & 0x1fff) << 16);
            if ((addr & 0x3ff) == 0x123 && !(val & 0x80)) {
                mach64_start_line(mach64);

                if ((mach64->dst_bres_lnth & 0x7fff) && !mach64->accel.source_host)
                    mach64_blit(0, -1, mach64);
                else if (!(mach64->dst_bres_lnth & 0x7fff))
                    mach64->accel.busy = 0;
            }
            break;
        case 0x124 ... 0x127:
            WRITE8(addr, mach64->dst_bres_err, val);
            break;
        case 0x128 ... 0x12b:
            WRITE8(addr, mach64->dst_bres_inc, val);
            break;
        case 0x12c ... 0x12f:
            WRITE8(addr, mach64->dst_bres_dec, val);
            break;
        case 0x130 ... 0x133:
            WRITE8(addr, mach64->dst_cntl, val);
            break;
        case 0x180 ... 0x183:
            WRITE8(addr, mach64->src_off_pitch, val);
            break;
        /* SRC_Y_X: Y in 14:0, X in 28:16 (RRG 3-99); SRC_X and SRC_Y are its
           halves, as SRC_X_START and SRC_Y_START are SRC_Y_X_START's. */
        case 0x184 ... 0x185:
            WRITE8(addr + 2, mach64->src_y_x, val);
            break;
        case 0x188 ... 0x189:
            WRITE8(addr, mach64->src_y_x, val);
            break;
        case 0x18c ... 0x18f:
            WRITE8(addr, mach64->src_y_x, val);
            break;
        case 0x190 ... 0x191:
            WRITE8(addr + 2, mach64->src_height1_width1, val);
            break;
        case 0x194 ... 0x195:
            WRITE8(addr, mach64->src_height1_width1, val);
            break;
        case 0x198 ... 0x19b:
            WRITE8(addr, mach64->src_height1_width1, val);
            break;
        case 0x19c ... 0x19d:
            WRITE8(addr + 2, mach64->src_y_x_start, val);
            break;
        case 0x1a0 ... 0x1a1:
            WRITE8(addr, mach64->src_y_x_start, val);
            break;
        case 0x1a4 ... 0x1a7:
            WRITE8(addr, mach64->src_y_x_start, val);
            break;
        case 0x1a8 ... 0x1a9:
            WRITE8(addr + 2, mach64->src_height2_width2, val);
            break;
        case 0x1ac ... 0x1ad:
            WRITE8(addr, mach64->src_height2_width2, val);
            break;
        case 0x1b0 ... 0x1b3:
            WRITE8(addr, mach64->src_height2_width2, val);
            break;
        case 0x1b4 ... 0x1b7:
            WRITE8(addr, mach64->src_cntl, val);
            break;
        case 0x200 ... 0x23f:
            mach64_blit(val, 8, mach64);
            break;
        case 0x240 ... 0x243:
            WRITE8(addr, mach64->host_cntl, val);
            break;
        case 0x280 ... 0x283:
            WRITE8(addr, mach64->pat_reg0, val);
            break;
        case 0x284 ... 0x287:
            WRITE8(addr, mach64->pat_reg1, val);
            break;
        case 0x288 ... 0x28b:
            WRITE8(addr, mach64->pat_cntl, val);
            break;
        case 0x2a0 ... 0x2a1:
        case 0x2a8 ... 0x2a9:
            WRITE8(addr, mach64->sc_left_right, val);
            break;
        case 0x2a4 ... 0x2a5: // doesn't seem right.
            addr += 2;
            fallthrough;
        case 0x2aa ... 0x2ab:
            WRITE8(addr, mach64->sc_left_right, val);
            break;
        case 0x2ac ... 0x2ad:
        case 0x2b4 ... 0x2b5:
            WRITE8(addr, mach64->sc_top_bottom, val);
            break;
        case 0x2b0 ... 0x2b1:
            addr += 2;
            fallthrough;
        case 0x2b6 ... 0x2b7:
            WRITE8(addr, mach64->sc_top_bottom, val);
            break;
        case 0x2c0 ... 0x2c3:
            WRITE8(addr, mach64->dp_bkgd_clr, val);
            break;
        case 0x2c4 ... 0x2c7:
            WRITE8(addr, mach64->dp_frgd_clr, val);
            break;
        case 0x2c8 ... 0x2cb:
            WRITE8(addr, mach64->write_mask, val);
            break;
        case 0x2cc ... 0x2cf:
            WRITE8(addr, mach64->chain_mask, val);
            break;
        case 0x2d0 ... 0x2d3:
            WRITE8(addr, mach64->dp_pix_width, val);
            break;
        case 0x2d4 ... 0x2d7:
            WRITE8(addr, mach64->dp_mix, val);
            break;
        case 0x2d8 ... 0x2db:
            WRITE8(addr, mach64->dp_src, val);
            break;
        /* DP_FRGD_CLR_MIX (0_B7) loads the foreground color's low 16 bits
           and both mixes, DP_FRGD_BKGD_CLR (0_B8) both colors' low 16 bits,
           for 16 bpp and below (RRG-G03300 5-44, 5-45). The GT-B is given
           them as it is DST_X_Y from the same block: ATI's 5.24 Windows 95
           driver, which lists the RAGE IIC (a Rage II+ with AGP), draws
           disabled text with them at 15 bpp. */
        case 0x2dc ... 0x2dd:
        case 0x2e0 ... 0x2e1:
            if (mach64->chip->gui_vtb)
                WRITE8(addr, mach64->dp_frgd_clr, val);
            break;
        case 0x2de:
            if (mach64->chip->gui_vtb)
                mach64->dp_mix = (mach64->dp_mix & ~(0x1f << 16)) | ((val & 0x1f) << 16);
            break;
        case 0x2df:
            if (mach64->chip->gui_vtb)
                mach64->dp_mix = (mach64->dp_mix & ~0x1f) | (val & 0x1f);
            break;
        case 0x2e2 ... 0x2e3:
            if (mach64->chip->gui_vtb)
                WRITE8(addr - 2, mach64->dp_bkgd_clr, val);
            break;
        case 0x2f0 ... 0x2f3:
            /* USR_DST_PITCH, the Rage Pro's. */
            if (mach64->chip->usr_dst_pitch)
                WRITE8(addr, mach64->usr_dst_pitch, val);
            break;
        case 0x2fc ... 0x2ff:
            mach64_dp_set_gui_engine_write(mach64, (uint32_t) val << ((addr & 3) * 8), 0xffu << ((addr & 3) * 8));
            break;
        case 0x300 ... 0x303:
            WRITE8(addr, mach64->clr_cmp_clr, val);
            break;
        case 0x304 ... 0x307:
            WRITE8(addr, mach64->clr_cmp_mask, val);
            break;
        case 0x308 ... 0x30b:
            WRITE8(addr, mach64->clr_cmp_cntl, val);
            break;
        case 0x320 ... 0x323:
            WRITE8(addr, mach64->context_mask, val);
            break;
        case 0x330 ... 0x331:
            WRITE8(addr, mach64->dst_cntl, val);
            break;
        case 0x332:
            WRITE8(addr - 2, mach64->src_cntl, val);
            break;
        case 0x333:
            WRITE8(addr - 3, mach64->pat_cntl, val & 7);
            if (val & 0x10)
                mach64->host_cntl |= HOST_BYTE_ALIGN;
            else
                mach64->host_cntl &= ~HOST_BYTE_ALIGN;
            /* HOST_BIG_ENDIAN_EN, bit 29, on the CT and later (RRG 4-105). */
            if (mach64->chip->gui_ct)
                mach64->host_cntl = (mach64->host_cntl & ~2) | ((val & 0x20) ? 2 : 0);
            break;

        default:
            break;
    }
}
void
mach64_accel_write_fifo_w(mach64_t *mach64, uint32_t addr, uint16_t val)
{
    // if the address is word aligned and we are between 200-23e, do a 16 pixel blit.

    addr &= 0x3fe;

    if (addr >= 0x200 && addr <= 0x23e)
        mach64_blit(val, 16, mach64);
    else {
        switch (addr & 0x3fe) {
            case 0x2fc:
                mach64_dp_set_gui_engine_write(mach64, val, 0x0000ffff);
                break;
            case 0x2fe:
                mach64_dp_set_gui_engine_write(mach64, (uint32_t) val << 16, 0xffff0000);
                break;
            case 0x32c:
                mach64->context_load_cntl = (mach64->context_load_cntl & 0xffff0000) | val;
                break;
            case 0x32e:
                mach64->context_load_cntl = (mach64->context_load_cntl & 0x0000ffff) | ((uint32_t) val << 16);
                if ((mach64->context_load_cntl >> 16) & 3)
                    mach64_load_context(mach64);
                break;
            default:
                mach64_accel_write_fifo(mach64, addr, val);
                mach64_accel_write_fifo(mach64, addr + 1, val >> 8);
                break;
        }
    }
}

void
mach64_accel_write_fifo_l(mach64_t *mach64, uint32_t addr, uint32_t val)
{
    addr &= 0x3fc;

    if (addr >= 0x200 && addr <= 0x23c)
        mach64_blit(val, 32, mach64); /* consumed in the order of PRG 2-35 (mach64_host_pixels) */
    else {
        switch (addr & 0x3fc) {
            case 0x32c:
                mach64->context_load_cntl = val;
                if ((val >> 16) & 3)
                    mach64_load_context(mach64);
                break;
            case 0x2fc:
                mach64_dp_set_gui_engine_write(mach64, val, 0xffffffff);
                break;
            default:
                mach64_accel_write_fifo_w(mach64, addr, val);
                mach64_accel_write_fifo_w(mach64, addr + 2, val >> 16);
                break;
        }
    }
}

/* GEN_GUI_EN going to 0 resets the draw engine, which is how software
   recovers from a locked FIFO (RRG 3-55, 3-59). The writes queued before it
   run first: the chip takes a register write in a clock or two, and this
   engine draws an operation as soon as it gets it, so they are writes the
   chip has done; the queue only trails the CPU because the engine runs on
   its own thread. ATI's Windows NT 3.5 driver for the 3D Rage II+ opens the
   scissors over all of video memory just before its reset, and with those
   writes dropped, the bitmaps it then cached below the screen were clipped
   away and came back black (issue 8188). The reset ends the operation in
   progress. */
void
mach64_reset_engine(mach64_t *mach64)
{
    mach64_wait_fifo_idle(mach64);

    thread_wait_mutex(mach64->fifo_mutex);
    /* the host pixels of a row begun, which the engine drew as they came */
    if (mach64->accel.busy && (mach64->accel.op == OP_RECT) && mach64->accel.row_staged) {
        mach64_rect_pieces(mach64, mach64->accel.row_staged, 1);
        mach64_2d_flush(mach64);
    }
    mach64->accel.busy     = 0;
    mach64->stat_poll_busy = 0;
    thread_release_mutex(mach64->fifo_mutex);
}

/* DP_*_PIX_WIDTH: 0 mono, 1 4 bpp, 2 8 bpp, 3 15 bpp, 4 16 bpp, 6 32 bpp (RRG 3-39). */
static const int mach64_width[8] = { WIDTH_1BIT, WIDTH_4BIT, 0, 1, 1, 2, 2, 0 };

/* The bits one pixel of this width takes. */
int
mach64_pix_bits(int size)
{
    switch (size) {
        case WIDTH_1BIT:
            return 1;
        case WIDTH_4BIT:
            return 4;
        case 0:
            return 8;
        case 1:
            return 16;
        default:
            return 32;
    }
}

/* Offsets are in 64-bit units; the engine addresses pixels. */
static uint32_t
mach64_offset_pixels(uint32_t off_pitch, int size)
{
    uint32_t bytes = (off_pitch & 0xfffff) << 3;

    if (size == WIDTH_1BIT)
        return bytes << 3;
    if (size == WIDTH_4BIT)
        return bytes << 1;
    return bytes >> size;
}

/* The pixels a HOST_DATA write of `bits` bits carries, in the order the
   engine consumes them (PRG 2-35). Bytes go lowest first left to right,
   highest first right to left; within a byte, 1 bpp and 4 bpp pixels go
   from the top when the pixel order is 0 left to right, or 1 right to
   left, and from the bottom otherwise. Lines consume as left to right. The
   CT's HOST_BIG_ENDIAN_EN swaps the bytes of each word (15/16 bpp) or
   dword (32 bpp) first (RRG 3-64). Returns the count; byte_of[] gives the
   byte each came from, for HOST_BYTE_ALIGN. */
static int
mach64_host_pixels(mach64_t *mach64, uint32_t val, int bits, uint32_t *out, uint8_t *byte_of)
{
    int w      = (mach64->accel.source_mix == MONO_SRC_HOST) ? 1 : mach64_pix_bits(mach64->accel.host_size);
    int ltr    = (mach64->accel.op == OP_LINE) || (mach64->accel.xinc > 0);
    int order  = !!(mach64->dp_pix_width & DP_BYTE_PIX_ORDER);
    int nbytes = bits >> 3;
    int n      = 0;

    if (mach64->chip->gui_ct && (mach64->host_cntl & 2) && (w >= 16)) {
        if (w == 16)
            val = ((val & 0x00ff00ff) << 8) | ((val & 0xff00ff00) >> 8);
        else
            val = (val >> 24) | ((val >> 8) & 0xff00) | ((val << 8) & 0xff0000) | (val << 24);
    }

    if (w >= 8) {
        int per = w >> 3;
        int cnt = nbytes / per;

        if (!cnt)
            cnt = 1, w = bits; /* narrower than a pixel: the bits written */
        for (int i = 0; i < cnt; i++) {
            int idx = ltr ? i : (cnt - 1 - i);

            out[n]     = (w >= 32) ? val : ((val >> (idx * w)) & ((1u << w) - 1));
            byte_of[n] = idx * (w >> 3);
            n++;
        }
    } else {
        int      per = 8 / w;
        int      hi  = (!order && ltr) || (order && !ltr);
        uint32_t m   = (1u << w) - 1;

        for (int b = 0; b < nbytes; b++) {
            int     bi   = ltr ? b : (nbytes - 1 - b);
            uint8_t byte = (val >> (bi * 8)) & 0xff;

            for (int k = 0; k < per; k++) {
                int pos    = hi ? (per - 1 - k) : k;
                out[n]     = (byte >> (pos * w)) & m;
                byte_of[n] = b;
                n++;
            }
        }
    }
    return n;
}

/* The engine draws the 4-bit formats as raw bytes, words and dwords: from
   the 3D Rage on Y8 (8) as bytes, YUV422 (11) and aYUV444 (14) as dwords
   (RRG-G02700 4-92); the Pro also RGB332 (7) and 9 as bytes, 12 as dwords
   and aRGB4444 (15) as words (XL RRG 5-49). The extended nibble must not
   be truncated into mono, 4-bit or 16-bit access. */
static int
mach64_draw_width(const mach64_t *mach64, unsigned format)
{
    const mach64_dp_pix_width_t decode = mach64->chip->dp_pix_width;

    if (decode != MACH64_DP_PIX_WIDTH_3BIT) {
        switch (format & 15) {
            case 8:
                return 2;
            case 11:
            case 14:
                return 6;
            default:
                break;
        }
    }
    if (decode == MACH64_DP_PIX_WIDTH_PRO) {
        switch (format & 15) {
            case 7:
            case 9:
                return 2;
            case 12:
                return 6;
            case 15:
                return 4;
            default:
                break;
        }
    }
    return format & 7;
}

static void
mach64_accel_common(mach64_t *mach64)
{
    mach64->accel.dst_pix_width  = mach64_draw_width(mach64, mach64->dp_pix_width);
    mach64->accel.src_pix_width  = mach64_draw_width(mach64, mach64->dp_pix_width >> 8);
    mach64->accel.host_pix_width = mach64_draw_width(mach64, mach64->dp_pix_width >> 16);

    mach64->accel.dst_size  = mach64_width[mach64->accel.dst_pix_width];
    mach64->accel.src_size  = mach64_width[mach64->accel.src_pix_width];
    mach64->accel.host_size = mach64_width[mach64->accel.host_pix_width];

    mach64->accel.src_pitch  = (mach64->src_off_pitch >> 22) << 3;
    mach64->accel.src_offset = mach64_offset_pixels(mach64->src_off_pitch, mach64->accel.src_size);
    mach64->accel.dst_pitch  = (mach64->dst_off_pitch >> 22) << 3;
    mach64->accel.dst_offset = mach64_offset_pixels(mach64->dst_off_pitch, mach64->accel.dst_size);
    /* The polygon boundary is an implicit 1 bpp source (PRG 2-43). */
    mach64->accel.poly_offset = mach64_offset_pixels(mach64->src_off_pitch, WIDTH_1BIT);

    mach64->accel.mix_fg = (mach64->dp_mix >> 16) & 0x1f;
    mach64->accel.mix_bg = mach64->dp_mix & 0x1f;

    mach64->accel.source_bg   = mach64->dp_src & 7;
    mach64->accel.source_fg   = (mach64->dp_src >> 8) & 7;
    mach64->accel.source_mix  = (mach64->dp_src >> 16) & 7;
    mach64->accel.source_host = ((mach64->dp_src & 7) == SRC_HOST) || (((mach64->dp_src >> 8) & 7) == SRC_HOST) || (((mach64->dp_src >> 16) & 7) == MONO_SRC_HOST);

    /* Mono 8x8 pattern, by DP_BYTE_PIX_ORDER (PRG 2-36): order 0 takes
       column n from bit 7-n of each byte, order 1 from bit n. */
    if (mach64->pat_cntl & 1) {
        for (uint8_t y = 0; y < 8; y++) {
            for (uint8_t x = 0; x < 8; x++) {
                uint32_t temp = (y & 4) ? mach64->pat_reg1 : mach64->pat_reg0;
                int      bit  = (mach64->dp_pix_width & DP_BYTE_PIX_ORDER) ? x : (7 - x);

                mach64->accel.pattern[y][x] = (temp >> (bit + ((y & 3) << 3))) & 1;
            }
        }
    }
    if (mach64->pat_cntl & 2) {
        for (int i = 0; i < 4; i++) {
            mach64->accel.pattern_clr4x2[0][i] = (mach64->pat_reg0 >> (i * 8)) & 0xff;
            mach64->accel.pattern_clr4x2[1][i] = (mach64->pat_reg1 >> (i * 8)) & 0xff;
        }
    }
    if (mach64->pat_cntl & 4) {
        for (int i = 0; i < 4; i++) {
            mach64->accel.pattern_clr8x1[i]     = (mach64->pat_reg0 >> (i * 8)) & 0xff;
            mach64->accel.pattern_clr8x1[i + 4] = (mach64->pat_reg1 >> (i * 8)) & 0xff;
        }
    }

    /* Scissors are signed: 13 bits across, 15 down (RRG 3-78..3-83). The
       GT-B's are 14 bits across, as on the RAGE LT PRO (RRG-G03300 5-40): its
       DP_SET_GUI_ENGINE opens them with SC_RIGHT 1FFFh (5-54), which as 13
       bits would be -1 and clip everything the Rage II+ driver draws. */
    {
        const int      sc_bits = mach64->chip->sc_x_bits;
        const uint32_t sc_mask = (1u << sc_bits) - 1;

        mach64->accel.sc_left  = mach64_sext(mach64->sc_left_right & sc_mask, sc_bits);
        mach64->accel.sc_right = mach64_sext((mach64->sc_left_right >> 16) & sc_mask, sc_bits);
    }
    mach64->accel.sc_top    = mach64_sext(mach64->sc_top_bottom & 0x7fff, 15);
    mach64->accel.sc_bottom = mach64_sext((mach64->sc_top_bottom >> 16) & 0x7fff, 15);

    mach64->accel.dp_frgd_clr = mach64->dp_frgd_clr;
    mach64->accel.dp_bkgd_clr = mach64->dp_bkgd_clr;
    mach64->accel.write_mask  = mach64->write_mask;

    /* CLR_CMP_SRC: 0 the destination, 1 the source; from the 3D Rage on 2
       bits, where 2 is the texel or scaler source (RRG-G02700 4-100). */
    mach64->accel.clr_cmp_clr  = mach64->clr_cmp_clr & mach64->clr_cmp_mask;
    mach64->accel.clr_cmp_mask = mach64->clr_cmp_mask;
    mach64->accel.clr_cmp_fn   = mach64->clr_cmp_cntl & 7;
    mach64->accel.clr_cmp_src  = (mach64->clr_cmp_cntl >> 24) & ((mach64->chip->engine3d != MACH64_3D_NONE) ? 3 : 1);

    mach64->accel.xinc = (mach64->dst_cntl & DST_X_DIR) ? 1 : -1;
    mach64->accel.yinc = (mach64->dst_cntl & DST_Y_DIR) ? 1 : -1;

    mach64->accel.skip_byte = -1;
}

static void
mach64_start_fill(mach64_t *mach64)
{
    mach64_accel_common(mach64);

    mach64->accel.dst_x = 0;
    mach64->accel.dst_y = 0;

    /* DST_X signed 13 bits, DST_Y signed 15 (RRG 3-52, 3-54). */
    mach64->accel.dst_x_start = mach64_sext((mach64->dst_y_x >> 16) & 0x1fff, 13);
    mach64->accel.dst_y_start = mach64_sext(mach64->dst_y_x & 0x7fff, 15);

    /* DST_WIDTH 13 bits, DST_HEIGHT 15 (RRG 3-48, 3-51). */
    mach64->accel.dst_width  = (mach64->dst_height_width >> 16) & 0x1fff;
    mach64->accel.dst_height = mach64->dst_height_width & 0x7fff;
    mach64->accel.x_count    = mach64->accel.dst_width;

    mach64->accel.src_x       = 0;
    mach64->accel.src_y       = 0;
    mach64->accel.src_x_start = mach64_sext((mach64->src_y_x >> 16) & 0x1fff, 13);
    mach64->accel.src_y_start = mach64_sext(mach64->src_y_x & 0x7fff, 15);

    if (mach64->src_cntl & SRC_LINEAR_EN)
        mach64->accel.src_x_count = 0x7ffffff; /*Essentially infinite*/
    else
        mach64->accel.src_x_count = (mach64->src_height1_width1 >> 16) & 0x1fff;
    if (!(mach64->src_cntl & SRC_PATT_EN))
        mach64->accel.src_y_count = 0x7ffffff; /*Essentially infinite*/
    else
        mach64->accel.src_y_count = mach64->src_height1_width1 & 0x7fff;

    mach64->accel.src_width1  = (mach64->src_height1_width1 >> 16) & 0x1fff;
    mach64->accel.src_height1 = mach64->src_height1_width1 & 0x7fff;
    mach64->accel.src_width2  = (mach64->src_height2_width2 >> 16) & 0x1fff;
    mach64->accel.src_height2 = mach64->src_height2_width2 & 0x7fff;

    if ((mach64->src_cntl & SRC_8x8x8_BRUSH) && !(mach64->src_cntl & SRC_8x8x8_BRUSH_LOADED)) {
        mach64_vram_access(mach64, mach64->accel.src_offset & ~7, 64);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                mach64->accel.pattern_clr8x8[y][x] = mach64->svga.vram[((mach64->accel.src_offset & ~7) + (y * 8) + x) & mach64->vram_mask];
    }

    /* Packed 24 bpp: the colour component under the first byte, from
       DST_24_ROT -- the dword of the starting byte mod 6 -- and the byte
       within its dword (PRG 4-7). */
    mach64->accel.rot0 = (((((mach64->dst_cntl >> 8) & 7) * 4) + (mach64->accel.dst_x_start & 3)) % 3);
    mach64->accel.rot  = mach64->accel.rot0;

    mach64->accel.row_staged = 0;
    mach64->accel.busy       = 1;
    mach64->accel.op         = OP_RECT;
    mach64_2d_begin(mach64, 0);
}

static void
mach64_start_line(mach64_t *mach64)
{
    mach64_accel_common(mach64);

    mach64->accel.dst_x = mach64_sext((mach64->dst_y_x >> 16) & 0x1fff, 13);
    mach64->accel.dst_y = mach64_sext(mach64->dst_y_x & 0x7fff, 15);
    mach64->accel.src_x = mach64_sext((mach64->src_y_x >> 16) & 0x1fff, 13);
    mach64->accel.src_y = mach64_sext(mach64->src_y_x & 0x7fff, 15);

    /* The Bresenham terms are signed 18 bits (RRG 3-42..3-44). */
    mach64->accel.x_count = mach64->dst_bres_lnth & 0x7fff;
    mach64->accel.err     = mach64_sext(mach64->dst_bres_err & 0x3ffff, 18);
    mach64->accel.inc     = mach64_sext(mach64->dst_bres_inc & 0x3ffff, 18);
    mach64->accel.dec     = mach64_sext(mach64->dst_bres_dec & 0x3ffff, 18);

    mach64->accel.busy = 1;
    mach64->accel.op   = OP_LINE;
    mach64_2d_begin(mach64, 1);
}

/* The engine's walk (RRG 3-91..3-94). A rectangle's rows go DST_HEIGHT on from DST_Y, each DST_WIDTH pixels on from
   DST_X, by DST_X_DIR and DST_Y_DIR. Its source column steps with each pixel from SRC_X and wraps at SRC_WIDTH1, or
   to SRC_X_START at SRC_WIDTH2 under SRC_PATT_ROT_EN, a linear source counting on through the rows; its source row
   steps with each row from SRC_Y and wraps under SRC_PATT_EN at SRC_HEIGHT1, or to SRC_Y_START at SRC_HEIGHT2. The
   walk is drawn as gfx3d rectangles (vid_ati_mach64_2d_blit.c): a piece of a row up to where its source wraps, or a
   block of whole rows across which nothing wraps. */

/* The mono pattern's bit at (x, y), its column a third of x in packed 24 bpp (PRG 4-7). */
static int
mach64_pattern_bit(const mach64_t *mach64, int x, int y)
{
    if (mach64->dst_cntl & DST_24_ROT_EN)
        x = (x - ((x < 0) ? 2 : 0)) / 3;
    return mach64->accel.pattern[y & 7][x & 7];
}

/* The source column past a wrap. */
static void
mach64_source_x_wrap(mach64_t *mach64)
{
    mach64->accel.src_x = 0;
    if ((mach64->src_cntl & (SRC_PATT_ROT_EN | SRC_PATT_EN)) == (SRC_PATT_ROT_EN | SRC_PATT_EN)) {
        mach64->accel.src_x_start = mach64_sext((mach64->src_y_x_start >> 16) & 0x1fff, 13);
        mach64->accel.src_x_count = mach64->accel.src_width2;
    } else
        mach64->accel.src_x_count = mach64->accel.src_width1;
}

/* Adds the pieces of the next n pixels of the engine's row, the source stepped past them. Their host values and mono
   bits are staged by column in the row when staged; else the mono pattern's bits are staged here, where the blit
   stages them. */
static void
mach64_rect_pieces(mach64_t *mach64, int n, int staged)
{
    const int linear   = !!(mach64->src_cntl & SRC_LINEAR_EN);
    const int wraps    = !linear && mach64->batch2d->places; /* where nothing reads the source, it wraps unseen */
    const int xinc     = mach64->accel.xinc;
    const int y        = mach64->accel.dst_y_start + mach64->accel.dst_y;
    const int row_left = (xinc > 0) ? mach64->accel.dst_x_start : (mach64->accel.dst_x_start - mach64->accel.dst_width + 1);

    while (n > 0) {
        const int first = mach64->accel.dst_x_start + mach64->accel.dst_x;
        int       run   = n;
        int       left;
        int       u;
        int       at = 0;

        if (wraps && (mach64->accel.src_x_count < run))
            run = (mach64->accel.src_x_count > 0) ? mach64->accel.src_x_count : 1;
        left = (xinc > 0) ? first : (first - run + 1);
        if (linear) /* counting up as the destination walks either way */
            u = mach64->accel.src_x + ((xinc > 0) ? 0 : (run - 1));
        else
            u = mach64->accel.src_x_start + mach64->accel.src_x + (left - first);
        if (staged)
            at = mach64->accel.row_base + left - row_left;
        else if (mach64->batch2d->stage_bits) {
            if (!mach64_2d_room(mach64, (unsigned int) run))
                mach64_2d_flush(mach64);
            at = (int) mach64->batch2d->staged;
            for (int k = 0; k < run; k++)
                mach64_2d_stage(mach64, (unsigned int) (at + k), 0, mach64_pattern_bit(mach64, left + k, y));
        }
        mach64_2d_rect(mach64, left, y, left + run, y + 1, u, mach64->accel.src_y_start + mach64->accel.src_y, at);
        mach64->accel.dst_x += run * xinc;
        mach64->accel.x_count -= run;
        n -= run;
        if (linear)
            mach64->accel.src_x += run;
        else if (wraps) {
            mach64->accel.src_x += run * xinc;
            mach64->accel.src_x_count -= run;
            if (mach64->accel.src_x_count <= 0)
                mach64_source_x_wrap(mach64);
        }
    }
}

/* Past a row: the next, or the operation's end and its side effects. */
static void
mach64_rect_row_end(mach64_t *mach64)
{
    mach64->accel.x_count = mach64->accel.dst_width;
    mach64->accel.rot     = mach64->accel.rot0;
    mach64->accel.dst_x   = 0;
    mach64->accel.dst_y += mach64->accel.yinc;
    mach64->accel.src_x_start = mach64_sext((mach64->src_y_x >> 16) & 0x1fff, 13);
    mach64->accel.src_x_count = (mach64->src_cntl & SRC_LINEAR_EN) ? 0x7ffffff : mach64->accel.src_width1;
    mach64->accel.row_staged  = 0;

    if (mach64->src_cntl & SRC_LINEAR_EN) {
        /* SRC_BYTE_ALIGN: a 1 bpp or 4 bpp linear source skips to the next
           byte as the destination steps down (RRG 3-86). */
        if (mach64->src_cntl & SRC_BYTE_ALIGN) {
            int sz = ((mach64->accel.source_mix == MONO_SRC_BLITSRC) || (mach64->accel.src_size == WIDTH_1BIT)) ? WIDTH_1BIT : mach64->accel.src_size;

            if ((sz == WIDTH_1BIT) || (sz == WIDTH_4BIT)) {
                uint32_t per = (sz == WIDTH_1BIT) ? 8 : 2;
                uint32_t a   = mach64->accel.src_offset + mach64->accel.src_x;

                a                   = (a + per - 1) & ~(per - 1);
                mach64->accel.src_x = a - mach64->accel.src_offset;
            }
        }
    } else {
        mach64->accel.src_x = 0;
        mach64->accel.src_y += mach64->accel.yinc;
        if (--mach64->accel.src_y_count <= 0) {
            mach64->accel.src_y = 0;
            if ((mach64->src_cntl & (SRC_PATT_ROT_EN | SRC_PATT_EN)) == (SRC_PATT_ROT_EN | SRC_PATT_EN)) {
                mach64->accel.src_y_start = mach64_sext(mach64->src_y_x_start & 0x7fff, 15);
                mach64->accel.src_y_count = mach64->accel.src_height2;
            } else
                mach64->accel.src_y_count = mach64->accel.src_height1;
        }
    }

    /* HOST_BYTE_ALIGN: the rest of the current host byte is skipped. */
    mach64->accel.row_ended = 1;

    if (--mach64->accel.dst_height > 0)
        return;

    /*Blit finished*/
    mach64_log("mach64 blit finished\n");
    mach64->accel.busy = 0;
    /* Side effects (RRG 3-47): DST_X moves by DST_WIDTH, DST_Y by
       DST_HEIGHT, in the direction drawn, when tiling. */
    if (mach64->dst_cntl & DST_X_TILE) {
        int x = mach64_sext((mach64->dst_y_x >> 16) & 0x1fff, 13) + mach64->accel.xinc * (int) ((mach64->dst_height_width >> 16) & 0x1fff);

        mach64->dst_y_x = (mach64->dst_y_x & 0x7fff) | (((uint32_t) x & 0x1fff) << 16);
    }
    if (mach64->dst_cntl & DST_Y_TILE) {
        int y = mach64_sext(mach64->dst_y_x & 0x7fff, 15) + mach64->accel.yinc * (int) (mach64->dst_height_width & 0x7fff);

        mach64->dst_y_x = (mach64->dst_y_x & 0x1fff0000) | ((uint32_t) y & 0x7fff);
    }
}

/* Whole rows from the engine's place, as many as its source row walks without a wrap, as one rectangle: of a
   source whose column wraps not within a row and that is not linear, its mono bits not staged. */
static int
mach64_rect_block(mach64_t *mach64)
{
    const int width = mach64->accel.dst_width;
    int       rows  = mach64->accel.dst_height;
    int       left;
    int       first;
    int       last;

    if (mach64->batch2d->places
        && ((mach64->src_cntl & SRC_LINEAR_EN) || (mach64->accel.src_width1 < width) || (mach64->accel.src_x_count < width)))
        return 0;
    if ((mach64->accel.x_count != width) || mach64->batch2d->stage_bits)
        return 0;
    if (mach64->batch2d->places && (mach64->src_cntl & SRC_PATT_EN) && (mach64->accel.src_y_count < rows))
        rows = (mach64->accel.src_y_count > 0) ? mach64->accel.src_y_count : 1;
    left  = (mach64->accel.xinc > 0) ? mach64->accel.dst_x_start : (mach64->accel.dst_x_start - width + 1);
    first = mach64->accel.dst_y_start + mach64->accel.dst_y;
    last  = first + (rows - 1) * mach64->accel.yinc;
    mach64_2d_rect(mach64, left, (first < last) ? first : last, left + width, ((first < last) ? last : first) + 1,
                   mach64->accel.src_x_start + (left - mach64->accel.dst_x_start),
                   mach64->accel.src_y_start + mach64->accel.src_y + (((first < last) ? first : last) - first), 0);
    while (rows--) {
        mach64->accel.x_count = 0;
        mach64_rect_row_end(mach64);
    }
    return 1;
}

/* The rest of a rectangle that reads no host data. */
static void
mach64_rect_run(mach64_t *mach64)
{
    while (mach64->accel.busy)
        if (!mach64_rect_block(mach64)) {
            mach64_rect_pieces(mach64, mach64->accel.x_count, 0);
            mach64_rect_row_end(mach64);
        }
    mach64_2d_flush(mach64);
}

/* A host pixel of a rectangle, staged by its column, with the mono bit it gives or the mono pattern's: the row is
   drawn once it is whole. */
static void
mach64_rect_host(mach64_t *mach64, uint32_t host)
{
    const int m   = mach64->accel.row_staged++;
    const int x   = mach64->accel.dst_x_start + m * mach64->accel.xinc;
    const int y   = mach64->accel.dst_y_start + mach64->accel.dst_y;
    int       bit = 0;

    if (!m) { /* rows staged one after another, drawn together as the staging fills or the operation ends */
        if (!mach64_2d_room(mach64, (unsigned int) mach64->accel.dst_width))
            mach64_2d_flush(mach64);
        mach64->accel.row_base = (int) mach64->batch2d->staged;
    }
    if (mach64->accel.source_mix == MONO_SRC_HOST)
        bit = host & 1;
    else if (mach64->accel.source_mix == MONO_SRC_PAT)
        bit = mach64_pattern_bit(mach64, x, y);
    mach64_2d_stage(mach64, (unsigned int) (mach64->accel.row_base + ((mach64->accel.xinc > 0) ? m : (mach64->accel.dst_width - 1 - m))),
                    host, bit);
    if (mach64->accel.row_staged < mach64->accel.dst_width)
        return;
    mach64_rect_pieces(mach64, mach64->accel.x_count, 1);
    mach64_rect_row_end(mach64);
    if (!mach64->accel.busy)
        mach64_2d_flush(mach64);
}

/* One pixel of a Bresenham line, a rectangle of its own. There is no 24 bpp line: "the line draw engine does not
   function in 24bpp packed mode" (PRG 4-7). The source is rectangular and never advances in Y; its X goes by
   SRC_LINE_X_DIR (RRG 3-86, 3-87). The mono pattern's bit is staged, at the walked pixel, which a polygon outline
   draws at the left scissor when it lies left of it. */
static void
mach64_line_pixel(mach64_t *mach64, uint32_t host)
{
    const int err_pos = (mach64->accel.err > 0) || ((mach64->accel.err == 0) && !(mach64->dst_cntl & DST_BRES_SIGN));
    int       draw    = 1;
    int       dx      = mach64->accel.dst_x;

    /* Polygon outline: one pixel a scan line, none for horizontal lines,
       saturated to the left scissor (RRG 3-47). */
    if (mach64->dst_cntl & DST_POLYGON_EN) {
        draw = (mach64->dst_cntl & DST_Y_MAJOR) || err_pos;
        if (dx < mach64->accel.sc_left)
            dx = mach64->accel.sc_left;
    }

    if ((mach64->accel.x_count == 1) && !(mach64->dst_cntl & DST_LAST_PEL))
        draw = 0;

    if (mach64->batch2d->walk_line) { /* the whole line at its first pixel, the walk stepped on for where it ends */
        if (mach64->accel.x_count == (int) (mach64->dst_bres_lnth & 0x7fff))
            mach64_2d_line(mach64);
    } else if (draw) {
        int          bit = 0;
        unsigned int at;

        if (mach64->accel.source_mix == MONO_SRC_HOST)
            bit = host & 1;
        else if (mach64->accel.source_mix == MONO_SRC_PAT)
            bit = mach64->accel.pattern[mach64->accel.dst_y & 7][mach64->accel.dst_x & 7];
        if (!mach64_2d_room(mach64, 1))
            mach64_2d_flush(mach64);
        at = mach64->batch2d->staged;
        mach64_2d_stage(mach64, at, host, bit);
        mach64_2d_rect(mach64, dx, mach64->accel.dst_y, dx + 1, mach64->accel.dst_y + 1, mach64->accel.src_x, mach64->accel.src_y,
                       (int) at);
    }

    if (--mach64->accel.x_count <= 0) {
        /*Blit finished: DST_X and DST_Y rest on the last pixel (PRG 2-43).*/
        mach64_log("mach64 line finished\n");
        mach64->accel.busy = 0;
        mach64->dst_y_x    = (((uint32_t) mach64->accel.dst_x & 0x1fff) << 16) | ((uint32_t) mach64->accel.dst_y & 0x7fff);
        return;
    }

    mach64->accel.src_x += (mach64->src_cntl & SRC_LINE_X_DIR) ? 1 : -1;
    if (mach64->dst_cntl & DST_Y_MAJOR) {
        mach64->accel.dst_y += mach64->accel.yinc;
        if (err_pos) {
            mach64->accel.err += mach64->accel.dec;
            mach64->accel.dst_x += mach64->accel.xinc;
        } else
            mach64->accel.err += mach64->accel.inc;
    } else {
        mach64->accel.dst_x += mach64->accel.xinc;
        if (err_pos) {
            mach64->accel.err += mach64->accel.dec;
            mach64->accel.dst_y += mach64->accel.yinc;
        } else
            mach64->accel.err += mach64->accel.inc;
    }
}

/* A pixel of the operation under way, with its host pixel. */
static void
mach64_pixel(mach64_t *mach64, uint32_t host)
{
    if (mach64->accel.op == OP_LINE)
        mach64_line_pixel(mach64, host);
    else
        mach64_rect_host(mach64, host);
}

/* Runs the operation under way. count is -1 when nothing comes from the
   host: it runs to its end. Otherwise cpu_dat is a HOST_DATA write of
   count bits, whose pixels are consumed one a destination pixel; what is
   left when the operation ends is dropped. */
static void
mach64_blit(uint32_t cpu_dat, int count, mach64_t *mach64)
{
    uint32_t pix[32];
    uint8_t  byte_of[32];
    int      n;

    if (!mach64->accel.busy) {
        mach64_log("mach64_blit : return as not busy\n");
        return;
    }

    if (count == -1) {
        if ((mach64->accel.op == OP_RECT) && !mach64->accel.source_host)
            mach64_rect_run(mach64);
        else
            while (mach64->accel.busy)
                mach64_pixel(mach64, 0);
        mach64_2d_flush(mach64);
        return;
    }

    n = mach64_host_pixels(mach64, cpu_dat, count, pix, byte_of);
    for (int i = 0; (i < n) && mach64->accel.busy; i++) {
        /* HOST_BYTE_ALIGN: after a row, 1 bpp and 4 bpp host data resumes at
           the next byte (RRG 3-64). */
        if (mach64->accel.row_ended) {
            mach64->accel.row_ended = 0;
            if ((mach64->host_cntl & HOST_BYTE_ALIGN) && (mach64->accel.op == OP_RECT) && (i > 0)) {
                int w = (mach64->accel.source_mix == MONO_SRC_HOST) ? 1 : mach64_pix_bits(mach64->accel.host_size);

                if (w < 8) {
                    while ((i < n) && (byte_of[i] == byte_of[i - 1]))
                        i++;
                    if (i >= n)
                        break;
                }
            }
        }
        /* In packed 24 bpp (DST_24_ROT_EN) a mono host bit is a
           whole pixel, its three bytes, as the pattern's bits are (PRG 4-7).
           ATI's NT 4.0 miniport sends 32 bits for a 96-byte-wide glyph row and
           then waits for the engine. */
        if ((mach64->accel.source_mix == MONO_SRC_HOST) && (mach64->dst_cntl & DST_24_ROT_EN) && (mach64->accel.op == OP_RECT)) {
            for (int k = 0; (k < 3) && mach64->accel.busy; k++)
                mach64_pixel(mach64, pix[i]);
        } else
            mach64_pixel(mach64, pix[i]);
    }
    if (mach64->accel.op == OP_LINE)
        mach64_2d_flush(mach64);
}

/* Loads a context from the save area and runs its command: 1 load only,
   2 load and fill a rectangle, 3 load and draw a line; each entry's own
   CONTEXT_LOAD_CNTL chains to the next. CONTEXT_LOAD_DIS stops the
   command written, and is ignored in the chain (RRG 3-15). */
static void
mach64_load_context(mach64_t *mach64)
{
    svga_t               *svga   = &mach64->svga;
    uint32_t              cntl   = mach64->context_load_cntl;
    uint32_t              chunks = (uint32_t) (mach64->vram_size << 20) >> 8;
    uint32_t              addr;
    int                   cmd;
    static const uint16_t regs[28] = {
        [2] = 0x100, [3] = 0x10c, [4] = 0x118, [5] = 0x124, [6] = 0x128, [7] = 0x12c, [8] = 0x180, [9] = 0x18c, [10] = 0x198, [11] = 0x1a4, [12] = 0x1b0, [13] = 0x280, [14] = 0x284, [15] = 0x2a8, [16] = 0x2b4, [17] = 0x2c0, [18] = 0x2c4, [19] = 0x2c8, [20] = 0x2cc, [21] = 0x2d0, [22] = 0x2d4, [23] = 0x2d8, [24] = 0x300, [25] = 0x304, [26] = 0x308, [27] = 0x330
    };

    if (cntl & (1u << 31))
        return;
    cmd = (cntl >> 16) & 3;
    while (cmd) {
        addr = ((chunks - 1 - ((cntl & 0xffff) % chunks)) * 256) & mach64->vram_mask;
        mach64_vram_access(mach64, addr, 256);
        mach64->context_mask = *(uint32_t *) &svga->vram[addr];
        mach64_log("mach64_load_context %08X from %08X : mask %08X\n", cntl, addr, mach64->context_mask);

        for (int e = 2; e < 28; e++) {
            uint32_t v;

            if (!(mach64->context_mask & (1u << e)))
                continue;
            v = *(uint32_t *) &svga->vram[(addr + e * 4) & mach64->vram_mask];
            if (e == 4) {
                /* DST_HEIGHT_WIDTH is stored, not written: a write would
                   start a fill before the rest is loaded. */
                mach64->dst_height_width = v;
                mach64->dst_bres_lnth    = (mach64->dst_bres_lnth & ~0x7fff) | ((v >> 16) & 0x1fff);
            } else
                mach64_accel_write_fifo_l(mach64, regs[e], v);
        }

        if (cmd == 2) {
            mach64_start_fill(mach64);
            if (!mach64->accel.source_host && (mach64->dst_height_width & 0x7fff) && (mach64->dst_height_width & 0x1fff0000))
                mach64_blit(0, -1, mach64);
        } else if (cmd == 3) {
            mach64_start_line(mach64);
            if (!mach64->accel.source_host && (mach64->dst_bres_lnth & 0x7fff))
                mach64_blit(0, -1, mach64);
        }

        cntl = *(uint32_t *) &svga->vram[(addr + 0x70) & mach64->vram_mask];
        cmd  = (cntl >> 16) & 3;
    }
    mach64->context_load_cntl = cntl;
}
