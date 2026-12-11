/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 I/O decode: the sparse ports and block I/O to the registers.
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

uint8_t
mach64_ext_inb(uint16_t port, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint8_t   ret    = 0x00; // default value based on invaid port

    // Code is written with the assumption that IO_BASE = 2cc. so we can rewrite it liek this
    /* io_base is the PCI 40h select, 0-2; the decode below is for 2ECh. */
    if (mach64->io_base == 1)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1CC;
    else if (mach64->io_base == 2)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1C8;

    uint8_t port_high = (port >> 8) & 0xFE; // we only care about the upper 5 bits
    uint8_t port_low  = port & 0xFF;

    uint8_t lane = port & 3;

    // the value to or the final address for write into space
    uint8_t addr_or_value = 0;
    // we only care about (ec...ef)
    if ((port_low >= 0xEC) && (port_low <= 0xEF)) {
        // exclude everything we don't want
        switch (port_high) {
            // some special cases
            case 0x56: // 56ec-56ef
            case 0x5a: // 5aec-5aef

                addr_or_value = 0xb4;

                if (port_high == 0x5a)
                    addr_or_value = 0xb8;

                if (port_low == 0xEC)
                    ret = mach64_ext_readb(0x400 | addr_or_value, priv);
                else if (port_low == 0xEE)
                    ret = mach64_ext_readb(0x400 | addr_or_value | 2, priv); /* WPS1 / RPS1 */
                break;
            case 0x5e: // 5eec-5eef
                if (mach64->chip->dac == MACH64_DAC_68860)
                    ret = ati68860_ramdac_in((lane) | ((mach64->dac_cntl & 3) << 2), 0, mach64->svga.ramdac, &mach64->svga);
                else {
                    uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                    ret                   = svga_in(port_list[lane], svga);
                }
                break;
            case 0x6a: // 6eec-6eef
                mach64_sync_ap_loc(mach64);
                READ8(port, mach64->config_cntl);
                break;
            default: // general case
                // there must be a more rational rule here
                if (port_high <= 0x1E)
                    addr_or_value = port_high - 2;
                else if ((port_high >= 0x22) && (port_high <= 0x2A))
                    addr_or_value = port_high + 0x1E; // 0x40 - 0x48
                else if ((port_high >= 0x2E) && (port_high <= 0x3E))
                    addr_or_value = port_high + 0x32;
                else if ((port_high >= 0x42) && (port_high <= 0x46))
                    addr_or_value = port_high + 0x3E;
                else if (port_high == 0x4A)
                    addr_or_value = 0x90;
                else if (port_high == 0x52)
                    addr_or_value = 0xb0;
                else if (port_high == 0x62)
                    addr_or_value = 0xc4;
                else if (port_high == 0x66)
                    addr_or_value = 0xd0;
                else if ((port_high >= 0x6e) && (port_high <= 0x72))
                    addr_or_value = port_high + 0x72;
                else if (port_high == 0x7e)
                    addr_or_value = 0x00; // must be 0
                /* BUS_CNTL is I/O select 13h (4EECh) and CONFIG_STAT1 1Dh
                   (76ECh); select 1Eh (7AECh) is no register (RRG 2-6) but
                   on the chips with GP_IO, from the VT on (VT/RAGE RRG
                   4-4). All three fell through to CRTC_H_TOTAL_DISP. */
                else if (port_high == 0x4E)
                    addr_or_value = 0xa0;
                else if (port_high == 0x76)
                    addr_or_value = 0xe8;
                else if (port_high == 0x7A) {
                    if (mach64->chip->gp_io == MACH64_GP_IO_NONE)
                        break;
                    addr_or_value = 0x78;
                }

                ret = mach64_ext_readb(0x400 | addr_or_value | (lane), priv);
                break;
        }
    }

    mach64_log("mach64_ext_inb : port %04X ret %02X\n", port, ret);
    return ret;
}

uint16_t
mach64_ext_inw(uint16_t port, void *priv)
{
    uint16_t ret;

    ret = mach64_ext_inb(port, priv);
    ret |= (mach64_ext_inb(port + 1, priv) << 8);

    mach64_log("mach64_ext_inw : port %04X ret %04X\n", port, ret);
    return ret;
}

uint32_t
mach64_ext_inl(uint16_t port, void *priv)
{
    uint32_t ret;

    ret = mach64_ext_inw(port, priv);
    ret |= (mach64_ext_inw(port + 2, priv) << 16);

    mach64_log("mach64_ext_inl : port %04X ret %08X\n", port, ret);
    return ret;
}

void
mach64_ext_outb(uint16_t port, uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;

    // Code is written with the assumption that IO_BASE = 2cc. so we can rewrite it for other I/O bases like this
    /* io_base is the PCI 40h select, 0-2; the decode below is for 2ECh. */
    if (mach64->io_base == 1)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1CC;
    else if (mach64->io_base == 2)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1C8;

    uint8_t port_high = (port >> 8) & 0xFE; // we only care about the upper 5 bits
    uint8_t port_low  = port & 0xFF;

    // the value to or the final address for write into

    uint8_t addr_or_value = 0;

    // we only care about (ec...ef)
    if ((port_low >= 0xEC) && (port_low <= 0xEF)) {
        switch (port_high) {
            case 0x56: // 56ec-56ef
                mach64_log("BankWrite portlow=%02x, val=%02x.\n", port_low, val);
                if (port_low == 0xEC)
                    mach64_ext_writeb(0x400 | 0xb4, val, priv);
                else if (port_low == 0xEE)
                    mach64_ext_writeb(0x400 | 0xb6, val, priv);
                break;
            case 0x5a: // 5aec-5aef
                mach64_log("BankRead portlow=%02x, val=%02x.\n", port_low, val);
                if (port_low == 0xEC)
                    mach64_ext_writeb(0x400 | 0xb8, val, priv);
                else if (port_low == 0xEE)
                    mach64_ext_writeb(0x400 | 0xba, val, priv);
                break;
            case 0x5e: // 5eec-5eef
                if (mach64->chip->dac == MACH64_DAC_68860)
                    ati68860_ramdac_out((port & 3) | ((mach64->dac_cntl & 3) << 2), val, 0, svga->ramdac, svga);
                else {
                    uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                    svga_out(port_list[port & 3], val, svga);
                }
                break;
            case 0x6a:
                { // 6eec-6eef
                    /* Rebuilding the memory map flushes the processor's caches:
                       only when the apertures actually move. */
                    uint32_t old = mach64->config_cntl;

                    WRITE8(port, mach64->config_cntl, val);
                    if (!mach64->pci)
                        mach64->linear_base = (mach64->config_cntl & 0x3ff0) << 18;

                    if (mach64->config_cntl != old)
                        mach64_updatemapping(mach64);
                    break;
                }
            default:

                // there must be a more rational rule here
                if (port_high <= 0x1E)
                    addr_or_value = port_high - 2;
                else if ((port_high >= 0x22) && (port_high <= 0x2A))
                    addr_or_value = port_high + 0x1E; // 0x40 - 0x48
                else if ((port_high >= 0x2E) && (port_high <= 0x3E))
                    addr_or_value = port_high + 0x32;
                else if ((port_high >= 0x42) && (port_high <= 0x46))
                    addr_or_value = port_high + 0x3E;
                else if (port_high == 0x4A)
                    addr_or_value = 0x90;
                else if (port_high == 0x52)
                    addr_or_value = 0xb0;
                else if (port_high == 0x62)
                    addr_or_value = 0xc4;
                else if (port_high == 0x66)
                    addr_or_value = 0xd0;
                else if ((port_high >= 0x6e) && (port_high <= 0x72))
                    addr_or_value = port_high + 0x72;
                else if (port_high == 0x7e)
                    addr_or_value = 0x00; // must be 0
                /* BUS_CNTL (13h, 4EECh), CONFIG_STAT1 (1Dh, 76ECh), and 1Eh
                   (7AECh), which is no register (RRG 2-6) but GP_IO on the
                   chips that have it, from the VT on (VT/RAGE RRG 4-4). */
                else if (port_high == 0x4E)
                    addr_or_value = 0xa0;
                else if (port_high == 0x76)
                    addr_or_value = 0xe8;
                else if (port_high == 0x7A) {
                    if (mach64->chip->gp_io == MACH64_GP_IO_NONE)
                        break;
                    addr_or_value = 0x78;
                }

                mach64_ext_writeb(0x400 | addr_or_value | (port & 3), val, priv);

                break;
        }
    }

    mach64_log("mach64_ext_outb : port %04X val %02X\n", port, val);
}

void
mach64_ext_outw(uint16_t port, uint16_t val, void *priv)
{
    mach64_log("mach64_ext_outw : port %04X val %04X\n", port, val);
    mach64_ext_outb(port, val, priv);
    mach64_ext_outb(port + 1, val >> 8, priv);
}

void
mach64_ext_outl(uint16_t port, uint32_t val, void *priv)
{
    mach64_log("mach64_ext_outl : port %04X val %08X\n", port, val);
    mach64_ext_outw(port, val, priv);
    mach64_ext_outw(port + 2, val >> 16, priv);
}

/* Block I/O: the 256 bytes of block 0 at the PCI BAR, which places them on
   any 256-byte boundary. */
static uint8_t
mach64_block_inb(uint16_t port, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint8_t   ret;

    ret = mach64_ext_readb(0x400 | (port & 0xff), mach64);
    mach64_log("mach64_block_inb : port %04X ret %02X\n", port, ret);
    return ret;
}

static uint16_t
mach64_block_inw(uint16_t port, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint16_t  ret;

    ret = mach64_ext_readw(0x400 | (port & 0xff), mach64);
    mach64_log("mach64_block_inw : port %04X ret %04X\n", port, ret);
    return ret;
}

static uint32_t
mach64_block_inl(uint16_t port, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    uint32_t  ret;

    ret = mach64_ext_readl(0x400 | (port & 0xff), mach64);
    mach64_log("mach64_block_inl : port %04X ret %08X\n", port, ret);
    return ret;
}

static void
mach64_block_outb(uint16_t port, uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    mach64_log("mach64_block_outb : port %04X val %02X\n ", port, val);
    mach64_ext_writeb(0x400 | (port & 0xff), val, mach64);
}

static void
mach64_block_outw(uint16_t port, uint16_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    mach64_log("mach64_block_outw : port %04X val %04X\n ", port, val);
    mach64_ext_writew(0x400 | (port & 0xff), val, mach64);
}

static void
mach64_block_outl(uint16_t port, uint32_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    mach64_log("mach64_block_outl : port %04X val %08X\n ", port, val);
    mach64_ext_writel(0x400 | (port & 0xff), val, mach64);
}

/* The block I/O base in use. With a fixed base (for software that
   hard-codes it), whatever address is assigned decodes and reads back as that
   base; the register itself keeps what was written, so a sizing probe (all
   ones) still reads back the size mask. */
uint32_t
mach64_block_io(const mach64_t *mach64)
{
    if (mach64->fixed_io && ((mach64->block_decoded_io & 0xff00) != 0xff00))
        return mach64->fixed_io;
    return mach64->block_decoded_io;
}

void
mach64_io_unmap(mach64_t *mach64)
{
    uint16_t io_base = MACH64_IO_BASE_2EC;

    switch (mach64->io_base) {
        default:
        case 0:
            io_base = MACH64_IO_BASE_2EC;
            break;
        case 1:
            io_base = MACH64_IO_BASE_1CC;
            break;
        case 2:
            io_base = MACH64_IO_BASE_1C8;
            break;
        case 3:
            fatal("Attempting to use the reserved value for I/O Base\n");
            return;
    }

    io_removehandler(0x03a0, 0x0040, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);

    for (uint8_t c = 0; c < 32; c++) // *0x400
        io_removehandler((c << 10) + io_base, 0x0004, mach64_ext_inb, mach64->isa_8bit ? NULL : mach64_ext_inw, mach64->isa_8bit ? NULL : mach64_ext_inl,
                         mach64_ext_outb, mach64->isa_8bit ? NULL : mach64_ext_outw, mach64->isa_8bit ? NULL : mach64_ext_outl, mach64);

    if (mach64->chip->ati_vga_ext)
        io_removehandler(0x01ce, 0x0002, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);

    if (mach64_block_io(mach64) && mach64_block_io(mach64) < 0x10000)
        io_removehandler(mach64_block_io(mach64), 0x0100, mach64_block_inb, mach64_block_inw, mach64_block_inl, mach64_block_outb, mach64_block_outw, mach64_block_outl, mach64);
}

void
mach64_io_map(mach64_t *mach64)
{
    uint16_t io_base = MACH64_IO_BASE_2EC;

    mach64_io_unmap(mach64);

    switch (mach64->io_base) {
        default:
        case 0:
            io_base = MACH64_IO_BASE_2EC;
            break;
        case 1:
            io_base = MACH64_IO_BASE_1CC;
            break;
        case 2:
            io_base = MACH64_IO_BASE_1C8;
            break;
        case 3:
            fatal("Attempting to use the reserved value for I/O Base\n");
            return;
    }

    if (mach64_vga_awake(mach64)) {
        if (!(mach64->svga.miscout & 0x01))
            io_sethandler(0x03a0, 0x0020, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);
        io_sethandler(0x03c0, 0x0020, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);
    }

    if (!mach64->use_block_decoded_io) {

        for (uint8_t c = 0; c < 32; c++) // *0x400
            io_sethandler((c << 10) + io_base, 0x0004, mach64_ext_inb, mach64->isa_8bit ? NULL : mach64_ext_inw, mach64->isa_8bit ? NULL : mach64_ext_inl,
                          mach64_ext_outb, mach64->isa_8bit ? NULL : mach64_ext_outw, mach64->isa_8bit ? NULL : mach64_ext_outl, mach64);
    }

    /* The ATI extended VGA registers are the GX/CX's; "the mach64CT and
       mach64ET do not contain the set of VGA extended registers" (VT/RAGE
       RRG 9-14), the small apertures page their memory instead. */
    if (mach64->chip->ati_vga_ext)
        io_sethandler(0x01ce, 0x0002, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);

    if (mach64->use_block_decoded_io && mach64_block_io(mach64) && mach64_block_io(mach64) < 0x10000)
        io_sethandler(mach64_block_io(mach64), 0x0100, mach64_block_inb, mach64_block_inw, mach64_block_inl, mach64_block_outb, mach64_block_outw, mach64_block_outl, mach64);
}
