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

/* DP_*_PIX_WIDTH: 0 mono, 1 4 bpp, 2 8 bpp, 3 15 bpp, 4 16 bpp, 6 32 bpp (RRG 3-39). */
int mach64_width[8] = { WIDTH_1BIT, WIDTH_4BIT, 0, 1, 1, 2, 2, 0 };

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

/* Each mem_mapping call below rebuilds the memory map and flushes the
   processor's caches, even when the window is already where it is asked
   to be; register writes reach here often (on ISA, once per byte), so a
   window already in place is left alone. */
static void
mach64_mapping_set(mem_mapping_t *map, uint32_t base, uint32_t size)
{
    if (!map->enable || (map->base != base) || (map->size != size))
        mem_mapping_set_addr(map, base, size);
}

static void
mach64_mapping_off(mem_mapping_t *map)
{
    if (map->enable)
        mem_mapping_disable(map);
}

/* The registers at the top of an aperture: block 0 is the top 1K on every
   chip, and the VT family has block 1 in the 1K below it while
   BUS_EXT_REG_EN (BUS_CNTL bit 27) is set; cleared, that 1K is memory
   (VT RRG 2-1, 2-2, 4-9). The CT has block 0 only (2-1). */
static uint32_t
mach64_reg_window(const mach64_t *mach64)
{
    return ((mach64->type >= MACH64_VT) && (mach64->bus_cntl & (1u << 27))) ? 0x800 : 0x400;
}

/* Places a piece of the linear aperture, `off` bytes into it.
   CFG_MEM_AP_LOC gives the aperture's location in 4 MB steps, and "with
   8M apertures, bit 4 is ignored" (Register Reference Guide, CONFIG_CNTL):
   an 8 MB aperture sits on 8 MB, whatever that bit says. The card decodes
   32 address lines, so a piece at or past 4 GB -- the second of the 2 x 8 MB
   pair at the top -- is on no address and is not mapped. Taking the field
   as it stood put an 8 MB aperture at FFC00000h through 1003FC000h: the
   memory tables were indexed past 4 GB, and the register window at its
   end, added in 32 bits, wrapped round to 003FC000h over guest RAM. */
static void
mach64_map_aperture(mach64_t *mach64, mem_mapping_t *map, int ap_8m, uint32_t off, uint32_t size)
{
    uint32_t base  = mach64->linear_base & (ap_8m ? ~((8u << 20) - 1) : ~((4u << 20) - 1));
    uint64_t start = (uint64_t) base + off;

    if ((start + size) > 0x100000000ULL) {
        mach64_mapping_off(map);
        return;
    }
    mach64_mapping_set(map, (uint32_t) start, size);
}

/* The address bits of the PCI ROM BAR's second byte: bit 15, as a 32K ROM
   needs (PCI 2.1, 6.2.5.2), but none on the 3D Rage II+. It decodes bits
   31:16, bits 15:8 being "Reserved. Always 00h" (VT/RAGE RRG 7-3), so its 36K
   ROM gets a 64K window and stays below 4 GB wherever the BAR is put. */
uint8_t
mach64_rom_bar_byte1(const mach64_t *mach64)
{
    return mach64->pci_regs[0x31] & ((mach64->type == MACH64_GTB) ? 0x00 : 0x80);
}

/* The video BIOS ROM: at the PCI ROM BAR while it is enabled on PCI, at
   C0000 otherwise, and on no address at all while BUS_ROM_DIS (BUS_CNTL
   bit 12, "ROM disabled", RRG 3-2) is set -- how a second card's BIOS gets
   out of the first one's way. BUS_ROM_PAGE (11:8) selects a page of a ROM
   larger than the window; the ROMs here fit their window, so it is stored
   and nothing more. */
void
mach64_update_rom(mach64_t *mach64)
{
    if (mach64->on_board)
        return;
    if (mach64->bus_cntl & (1u << 12)) {
        mach64_mapping_off(&mach64->bios_rom.mapping);
        return;
    }
    if (mach64->pci) {
        if (mach64->pci_regs[PCI_REG_ROM_BAR_BYTE0] & 0x01) {
            uint32_t biosaddr = (mach64_rom_bar_byte1(mach64) << 8) | (mach64->pci_regs[0x32] << 16) | (mach64->pci_regs[0x33] << 24);

            mach64_log("Mach64 bios_rom enabled at %08x\n", biosaddr);
            mach64_mapping_set(&mach64->bios_rom.mapping, biosaddr, mach64->bios_rom.sz);
        } else {
            mach64_log("Mach64 bios_rom disabled\n");
            mach64_mapping_off(&mach64->bios_rom.mapping);
        }
    } else {
        /* ATI39 bits 3:2 shorten the decode from 32K to 28K or 24K at C0000
           (VGA Register Guide 5-23). */
        static const uint32_t sizes[4] = { 0x8000, 0x7000, 0x6000, 0x6000 };

        mach64_mapping_set(&mach64->bios_rom.mapping, 0xc0000,
                           (mach64->type == MACH64_GX) ? sizes[(mach64->regs[0x39] >> 2) & 3] : 0x8000);
    }
}

/* CFG_MEM_AP_LOC (CONFIG_CNTL 13:4) reads back where the aperture is, in
   4M units on every chip: the VT's is on a 16M boundary, so "for VT, bits
   5:0 = 00" (VT/RAGE RRG 4-16), and its BIOS reads the field as bits 13:4
   times 4M (113-34004-104, C000:4D49), as ATI's M64DIAG does. The I/O and
   MMIO reads agree. On
   the CT and later CFG_MEM_AP_SIZE (1:0) is fixed at 2, "2 x 8M
   apertures", the other values being reserved (RRG 3-9, CT column); "in
   PCI systems the aperture size is always set to 2x8 MB ... read-only"
   (VT/RAGE RRG 4-16). */
void
mach64_sync_ap_loc(mach64_t *mach64)
{
    mach64->config_cntl = (mach64->config_cntl & ~0x3ff0) | (((mach64->linear_base >> 22) << 4) & 0x3ff0);
    if (mach64->type != MACH64_GX)
        mach64->config_cntl = (mach64->config_cntl & ~3) | 2;
}

void
mach64_updatemapping(mach64_t *mach64)
{
    svga_t *svga = &mach64->svga;
    xga_t *xga   = (xga_t *) svga->xga;

    if (mach64->pci && !(mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_MEM)) {
        mach64_log("Update mapping - PCI disabled\n");
        mach64_mapping_off(&svga->mapping);
        mach64_mapping_off(&mach64->linear_mapping);
        mach64_mapping_off(&mach64->linear_mapping_big_endian);
        mach64_mapping_off(&mach64->mmio_mapping);
        mach64_mapping_off(&mach64->mmio_linear_mapping);
        mach64_mapping_off(&mach64->aux_mapping);
        return;
    }

    /* The 128K and 64K windows at A0000 share one mapping over A0000-BFFFF:
       svga_decode_addr and mach64_decode_addr turn away whatever GDC 6 does
       not open, on every access. M64DIAG flips GDC 6 between the two around
       each access to the registers at B000:FC00, and a remap per flip ran
       the machine at a few percent. */
    switch (svga->gdcreg[6] & 0xc) {
        case 0x0: /*128k at A0000*/
            mach64_mapping_set(&svga->mapping, 0xa0000, 0x20000);
            /* ATI3D bit 2 pages all 128K at once (VGA Register Guide 5-26). */
            svga->banked_mask = ((mach64->type == MACH64_GX) && (mach64->regs[0x3d] & 0x04)) ? 0x1ffff : 0xffff;
            break;
        case 0x4: /*64k at A0000*/
            mach64_mapping_set(&svga->mapping, 0xa0000, 0x20000);
            svga->banked_mask = 0xffff;
            if (xga_active && (svga->xga != NULL))
                xga->on = 0;
            break;
        case 0x8: /*32k at B0000*/
            mach64_mapping_set(&svga->mapping, 0xb0000, 0x08000);
            svga->banked_mask = 0x7fff;
            break;
        case 0xC: /*32k at B8000*/
            mach64_mapping_set(&svga->mapping, 0xb8000, 0x08000);
            svga->banked_mask = 0x7fff;
            break;

        default:
            break;
    }

    /*
       The small apertures, with the registers in the 1K at B000:FC00, are
       enabled by CFG_MEM_VGA_AP_EN (CONFIG_CNTL bit 2), in any display mode:
       the BIOS clears video memory through them on a mode set before the
       CRTC is in accelerator mode (VLB BIOS 113-26900-103, 0BDFh).
     */
    if (mach64->config_cntl & 4) {
        if ((svga->mapping.read_b != mach64_read) || (svga->mapping.priv != mach64)) {
            mem_debug_add(mach64_read, mach64_write, mach64_debug_ptr);
            mem_mapping_set_handler(&svga->mapping, mach64_read, mach64->isa_8bit ? NULL : mach64_readw, mach64->isa_8bit ? NULL : mach64_readl,
                                    mach64_write, mach64->isa_8bit ? NULL : mach64_writew, mach64->isa_8bit ? NULL : mach64_writel);
            mem_mapping_set_p(&svga->mapping, mach64);
        }
        mach64_mapping_set(&mach64->mmio_mapping, 0xc0000 - mach64_reg_window(mach64), mach64_reg_window(mach64));
    } else {
        if ((svga->mapping.write_b != mach64_vga_write) || (svga->mapping.priv != svga)) {
            mem_mapping_set_handler(&svga->mapping, svga_read, mach64->isa_8bit ? NULL : svga_readw, mach64->isa_8bit ? NULL : svga_readl,
                                    mach64_vga_write, mach64->isa_8bit ? NULL : svga_writew, mach64->isa_8bit ? NULL : svga_writel);
            mem_mapping_set_p(&svga->mapping, svga);
        }
        mach64_mapping_off(&mach64->mmio_mapping);
    }

    /* No LA17-LA23 in an 8-bit slot: nothing above 1 MB reaches the card,
       whatever CONFIG_CNTL says. */
    if (mach64->linear_base && !mach64->isa_8bit) {
        if (mach64->type == MACH64_GX) {
            /* CFG_MEM_AP_SIZE: 0 = disabled, 1 = 4M, 2 = 8M, 3 reserved (RRG
               3-9). On PCI the BAR places the aperture and 8M it stays unless
               4M is asked for, as before. */
            int ap = mach64->config_cntl & 3;

            if (mach64->pci)
                ap = (ap == 1) ? 1 : 2;
            if ((ap != 1) && (ap != 2)) {
                mach64_mapping_off(&mach64->linear_mapping);
                mach64_mapping_off(&mach64->mmio_linear_mapping);
            } else {
                uint32_t size = (ap == 2) ? (8 << 20) : (4 << 20);

                /* Video memory is at the offset into the aperture, wherever
                   the aperture sits; the registers are its top 1K, "at
                   +0x3FFC00 for a 4M aperture or 0x7FFC00 for an 8M" (RRG
                   1-3). */
                svga->decode_mask = size - 1;
                mach64_log("Mach64 linear aperture=%08x size %i MB, VGAAP=%x.\n", mach64->linear_base, size >> 20, mach64->config_cntl & 4);
                mach64_map_aperture(mach64, &mach64->linear_mapping, ap == 2, 0, size - 0x400);
                mach64_map_aperture(mach64, &mach64->mmio_linear_mapping, ap == 2, size - 0x400, 0x400);
            }
        } else {
            /*2*8 MB aperture*/
            const uint32_t win = mach64_reg_window(mach64);

            mach64_map_aperture(mach64, &mach64->linear_mapping, 1, 0, (8 << 20) - win);
            mach64_map_aperture(mach64, &mach64->mmio_linear_mapping, 1, (8 << 20) - win, win);
            /* The big-endian aperture, the second 8M, is memory (VT RRG
               figure 2.1), but for the registers again at its top on the VT
               and the 3D Rage II+ (mach64_be_regs). */
            mach64_map_aperture(mach64, &mach64->linear_mapping_big_endian, 1, 8 << 20, 8 << 20);
        }
    } else {
        mach64_mapping_off(&mach64->linear_mapping);
        mach64_mapping_off(&mach64->mmio_linear_mapping);
        mach64_mapping_off(&mach64->linear_mapping_big_endian);
    }

    /* The 3D Rage II+'s third BAR: its registers again, 4K, block 1 at the
       start and block 0 at 400h, as the RAGE LT PRO's auxiliary register
       aperture (RRG-G03300 2-15). FFFFF000h is what a BAR sizing probe
       leaves there, not an address. */
    if (mach64->type == MACH64_GTB) {
        if (mach64->aux_base && (mach64->aux_base != 0xfffff000))
            mach64_mapping_set(&mach64->aux_mapping, mach64->aux_base, 0x1000);
        else
            mach64_mapping_off(&mach64->aux_mapping);
    }
}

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
    uint8_t port_low = port & 0xFF;

    uint8_t lane = port & 3;

    // the value to or the final address for write into space
    uint8_t addr_or_value = 0;
    // we only care about (ec...ef)
    if ((port_low >= 0xEC) && (port_low <= 0xEF))
    {
        // exclude everything we don't want
        switch (port_high)
        {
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
                if (mach64->type == MACH64_GX)
                    ret = ati68860_ramdac_in((lane) | ((mach64->dac_cntl & 3) << 2), 0, mach64->svga.ramdac, &mach64->svga);
                else {
                    uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                    ret = svga_in(port_list[lane], svga);
                }
                break;
            case 0x6a: // 6eec-6eef
                mach64_sync_ap_loc(mach64);
                READ8(port, mach64->config_cntl);
                break;
            default:  // general case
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
                   on the GT-B, where it is GP_IO as in the VT/RAGE RRG
                   (4-4). All three fell through to CRTC_H_TOTAL_DISP. */
                else if (port_high == 0x4E)
                    addr_or_value = 0xa0;
                else if (port_high == 0x76)
                    addr_or_value = 0xe8;
                else if (port_high == 0x7A) {
                    if (mach64->type != MACH64_GTB)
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
    svga_t *svga = &mach64->svga;

    // Code is written with the assumption that IO_BASE = 2cc. so we can rewrite it for other I/O bases like this
    /* io_base is the PCI 40h select, 0-2; the decode below is for 2ECh. */
    if (mach64->io_base == 1)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1CC;
    else if (mach64->io_base == 2)
        port += MACH64_IO_BASE_2EC - MACH64_IO_BASE_1C8;

    uint8_t port_high = (port >> 8) & 0xFE; // we only care about the upper 5 bits
    uint8_t port_low = port & 0xFF;

    // the value to or the final address for write into

    uint8_t addr_or_value = 0;

    // we only care about (ec...ef)
    if ((port_low >= 0xEC) && (port_low <= 0xEF))
    {
        switch (port_high)
        {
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
                if (mach64->type == MACH64_GX)
                    ati68860_ramdac_out((port & 3) | ((mach64->dac_cntl & 3) << 2), val, 0, svga->ramdac, svga);
                else {
                    uint16_t port_list[4] = { 0x3c8, 0x3c9, 0x3c6, 0x3c7 };
                    svga_out(port_list[port & 3], val, svga);
                }
                break;
            case 0x6a: { // 6eec-6eef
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
                   (7AECh), which is no register (RRG 2-6) but the GT-B's
                   GP_IO (VT/RAGE RRG 4-4). */
                else if (port_high == 0x4E)
                    addr_or_value = 0xa0;
                else if (port_high == 0x76)
                    addr_or_value = 0xe8;
                else if (port_high == 0x7A) {
                    if (mach64->type != MACH64_GTB)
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

static uint32_t
mach64_decode_addr(mach64_t *mach64, uint32_t addr, int write)
{
    const svga_t * svga            = &mach64->svga;
    const int      memory_map_mode = (svga->gdcreg[6] >> 2) & 3;
    uint32_t       page;

    addr &= 0x1ffff;

    switch (memory_map_mode) {
        case 0:
            break;
        case 1:
            if (addr >= 0x10000)
                return 0xffffffff;
            break;
        case 2:
            addr -= 0x10000;
            if (addr >= 0x8000)
                return 0xffffffff;
            break;
        default:
        case 3:
            addr -= 0x18000;
            if (addr >= 0x8000)
                return 0xffffffff;
            break;
    }

    /* MEM_VGA_WP_SEL and MEM_VGA_RP_SEL point into video memory in 32K pages
       (RRG 3-70, VT/RAGE RRG 4-12), while the offset in the window is a CPU
       address that the SVGA core spreads over the four planes in the planar
       and odd/even modes. There a page is a quarter of the CPU address: the
       VT BIOS's VESA window call pages 64K of those modes as bank * 8 and
       bank * 8 + 4 (113-34004-104, C000:467C). With the CPU reaching memory
       linearly (fb_only: the accelerator CRTC or VGA_ATI_LINEAR) it pages
       them as bank * 2 and bank * 2 + 1, the choice it makes on
       VGA_ATI_LINEAR (C000:463B). */
    page = write ? mach64->bank_w[(addr >> 15) & 1] : mach64->bank_r[(addr >> 15) & 1];
    if (!svga->chain4 && !svga->fb_only)
        page >>= 2;

    return (addr & 0x7fff) + page;
}

/* MEM_BNDRY_EN (MEM_CNTL bit 18): the VGA apertures, the standard one and
   the two small ones, reach only the memory below MEM_BNDRY; the linear
   aperture is not affected (Programmer's Guide 2-18, 2-65). An address
   past the end of video memory is one svga drops. */
static uint32_t
mach64_vga_translate(uint32_t addr, void *priv)
{
    const svga_t   *svga   = (svga_t *) priv;
    const mach64_t *mach64 = (mach64_t *) svga->priv;

    if (mach64_mem_bndry_en(mach64) && (addr >= mach64_mem_bndry(mach64)))
        return 0xffffffff;
    return addr;
}

void
mach64_write(uint32_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr = mach64_decode_addr(mach64, addr, 1);
    /* Bytes take the fast path as words and dwords do (see
       mach64_vga_write()). */
    if (addr != 0xffffffff)
        svga_writeb_linear(addr, val, svga);
}
void
mach64_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr = mach64_decode_addr(mach64, addr, 1);
    if (addr != 0xffffffff)
        svga_writew_linear(addr, val, svga);
}
void
mach64_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr = mach64_decode_addr(mach64, addr, 1);
    if (addr != 0xffffffff)
        svga_writel_linear(addr, val, svga);
}

uint8_t
mach64_read(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint8_t   ret    = 0xff;
    addr = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff)
        ret  = svga_read_linear(addr, svga);
    return ret;
}
/* For the memory viewer: the byte mach64_read() returns, without its side
   effects. */
uint8_t *
mach64_debug_ptr(uint32_t addr, int write, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    addr = mach64_decode_addr(mach64, addr, 0);
    if (addr == 0xffffffff)
        return NULL;
    return svga_debug_ptr_common(addr, 1, write, &mach64->svga);
}
uint16_t
mach64_readw(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint16_t  ret    = 0xffff;
    addr = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff)
        ret  = svga_readw_linear(addr, svga);
    return ret;
}
uint32_t
mach64_readl(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint32_t  ret    = 0xffffffff;
    addr = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff)
        ret  = svga_readl_linear(addr, svga);
    return ret;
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

    if (mach64->type == MACH64_GX)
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

    if (!(mach64->svga.miscout & 0x01))
        io_sethandler(0x03a0, 0x0020, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);
    io_sethandler(0x03c0, 0x0020, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);

    if (!mach64->use_block_decoded_io) {

        for (uint8_t c = 0; c < 32; c++) // *0x400
            io_sethandler((c << 10) + io_base, 0x0004, mach64_ext_inb, mach64->isa_8bit ? NULL : mach64_ext_inw, mach64->isa_8bit ? NULL : mach64_ext_inl,
                          mach64_ext_outb, mach64->isa_8bit ? NULL : mach64_ext_outw, mach64->isa_8bit ? NULL : mach64_ext_outl, mach64);
    }

    /* The ATI extended VGA registers are the GX/CX's; "the mach64CT and
       mach64ET do not contain the set of VGA extended registers" (VT/RAGE
       RRG 9-14), the small apertures page their memory instead. */
    if (mach64->type == MACH64_GX)
        io_sethandler(0x01ce, 0x0002, mach64_in, NULL, NULL, mach64_out, NULL, NULL, mach64);

    if (mach64->use_block_decoded_io && mach64_block_io(mach64) && mach64_block_io(mach64) < 0x10000)
        io_sethandler(mach64_block_io(mach64), 0x0100, mach64_block_inb, mach64_block_inw, mach64_block_inl, mach64_block_outb, mach64_block_outw, mach64_block_outl, mach64);
}

static uint8_t
mach64_read_linear(uint32_t addr, void *priv)
{
    const svga_t *svga = (svga_t *) priv;

    cycles -= svga->monitor->mon_video_timing_read_b;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return 0xff;

    return svga->vram[addr & svga->vram_mask];
}

static uint16_t
mach64_readw_linear(uint32_t addr, void *priv)
{
    svga_t *svga = (svga_t *) priv;

    cycles -= svga->monitor->mon_video_timing_read_w;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return 0xffff;

    return *(uint16_t *) &svga->vram[addr & svga->vram_mask];
}

static uint32_t
mach64_readl_linear(uint32_t addr, void *priv)
{
    svga_t *svga = (svga_t *) priv;

    cycles -= svga->monitor->mon_video_timing_read_l;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return 0xffffffff;

    return *(uint32_t *) &svga->vram[addr & svga->vram_mask];
}

static void
mach64_write_linear(uint32_t addr, uint8_t val, void *priv)
{
    svga_t *svga = (svga_t *) priv;
    cycles -= svga->monitor->mon_video_timing_write_b;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    svga->changedvram[addr >> 12] = svga->monitor->mon_changeframecount;
    svga->vram[addr]              = val;
}

static void
mach64_writew_linear(uint32_t addr, uint16_t val, void *priv)
{
    svga_t *svga = (svga_t *) priv;

    cycles -= svga->monitor->mon_video_timing_write_w;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    svga->changedvram[addr >> 12]   = svga->monitor->mon_changeframecount;
    *(uint16_t *) &svga->vram[addr] = val;
}

static void
mach64_writel_linear(uint32_t addr, uint32_t val, void *priv)
{
    svga_t   *svga   = (svga_t *) priv;
    mach64_t *mach64 = (mach64_t *) svga->priv;

    cycles -= svga->monitor->mon_video_timing_write_l;

    if (((mach64->scaler_yuv_aper >> 4) & 0xc) && !!(addr & 0x800000) == !(mach64->scaler_yuv_aper & 0x20)) {
        uint32_t offset_from_base = addr & 0x7FFFFF;
        if (addr & 0x800000)
            bswap32s(&val);
        if (((mach64->scaler_yuv_aper >> 4) & 0xc) == 0x4) { // Y plane
            offset_from_base <<= 1;
            svga->vram[offset_from_base & svga->vram_mask] = (val & 0xFF);
            svga->vram[(offset_from_base + 1) & svga->vram_mask] = ((val >> 8) & 0xFF);
            svga->vram[(offset_from_base + 4) & svga->vram_mask] = ((val >> 16) & 0xFF);
            svga->vram[(offset_from_base + 5) & svga->vram_mask] = ((val >> 24) & 0xFF);
        }
        else if (((mach64->scaler_yuv_aper >> 4) & 0xc) == 0x8 || ((mach64->scaler_yuv_aper >> 4) & 0xc) == 0xc) {
            offset_from_base <<= 2;
            if (((mach64->scaler_yuv_aper >> 4) & 0xc) == 0x8) { // U plane
                svga->vram[(offset_from_base + 3) & svga->vram_mask] = (val & 0xFF);
                svga->vram[(offset_from_base + 7) & svga->vram_mask] = ((val >> 8) & 0xFF);
                svga->vram[(offset_from_base + 11) & svga->vram_mask] = ((val >> 16) & 0xFF);
                svga->vram[(offset_from_base + 15) & svga->vram_mask] = ((val >> 24) & 0xFF);
            } else { // V plane
                svga->vram[(offset_from_base + 2) & svga->vram_mask] = (val & 0xFF);
                svga->vram[(offset_from_base + 6) & svga->vram_mask] = ((val >> 8) & 0xFF);
                svga->vram[(offset_from_base + 10) & svga->vram_mask] = ((val >> 16) & 0xFF);
                svga->vram[(offset_from_base + 14) & svga->vram_mask] = ((val >> 24) & 0xFF);
            }
        }
        return;
    }

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    svga->changedvram[addr >> 12]   = svga->monitor->mon_changeframecount;
    *(uint32_t *) &svga->vram[addr] = val;
}

/*
 * A read of the registers through memory takes the bus as long as one of
 * the frame buffer does. Without it a guest polling GUI_STAT spun about
 * fifty times for each read real hardware could have made, and the polling
 * took most of the emulation thread's time. The read is charged once, here,
 * as mach64_ext_readl reads in words and mach64_ext_readw in bytes.
 */
static uint8_t
mach64_reg_readb(uint32_t addr, void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    cycles -= mach64->svga.monitor->mon_video_timing_read_b;
    return mach64_ext_readb(addr, priv);
}

static uint16_t
mach64_reg_readw(uint32_t addr, void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    cycles -= mach64->svga.monitor->mon_video_timing_read_w;
    return mach64_ext_readw(addr, priv);
}

static uint32_t
mach64_reg_readl(uint32_t addr, void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    cycles -= mach64->svga.monitor->mon_video_timing_read_l;
    return mach64_ext_readl(addr, priv);
}

/*
 * The 3D Rage II+ has its registers in the top 4K of the big-endian
 * aperture too, as they are, and ATI's Windows 95 driver uses them there:
 * with that window read as memory, it rejects the card ("The adapter type
 * is incorrect"). The VT has them at the top of the big-endian aperture as
 * well, the same window as at the top of the little-endian one: the
 * Windows 98 ATIM64 mini-VDD reads them there, and with that window read as
 * memory it polls a status bit forever while installing the card.
 */
static mach64_t *
mach64_be_regs(uint32_t addr, void *priv)
{
    mach64_t            *mach64 = (mach64_t *) ((svga_t *) priv)->priv;
    const mem_mapping_t *map    = &mach64->linear_mapping_big_endian;
    const uint32_t       win    = (mach64->type >= MACH64_GTB) ? 0x1000 : mach64_reg_window(mach64);

    if ((mach64->type >= MACH64_VT) && ((addr - map->base) >= (map->size - win)))
        return mach64;
    return NULL;
}

uint8_t
mach64_readb_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readb(addr, mach64);
    return mach64_read_linear(addr, priv);
}

uint16_t
mach64_readw_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readw(addr, mach64);
    return bswap16(mach64_readw_linear(addr, priv));
}

uint32_t
mach64_readl_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readl(addr, mach64);
    return bswap32(mach64_readl_linear(addr, priv));
}

void
mach64_writeb_be(uint32_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writeb(addr, val, mach64);
    else
        mach64_write_linear(addr, val, priv);
}

void
mach64_writew_be(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writew(addr, val, mach64);
    else
        mach64_writew_linear(addr, bswap16(val), priv);
}

void
mach64_writel_be(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writel(addr, val, mach64);
    else
        mach64_writel_linear(addr, bswap32(val), priv);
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

static void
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
mach64_common_init(const device_t *info)
{
    svga_t   *svga;
    mach64_t *mach64 = calloc(1, sizeof(mach64_t));
    reset_state[monitor_index_global] = calloc(1, sizeof(mach64_t));

    svga = &mach64->svga;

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

    mem_mapping_add(&mach64->linear_mapping, 0, 0, mach64_read_linear, mach64_readw_linear, mach64_readl_linear, mach64_write_linear, mach64_writew_linear, mach64_writel_linear, NULL, MEM_MAPPING_EXTERNAL, svga);
    mem_mapping_add(&mach64->linear_mapping_big_endian, 0, 0, mach64_readb_be, mach64_readw_be, mach64_readl_be, mach64_writeb_be, mach64_writew_be, mach64_writel_be, NULL, MEM_MAPPING_EXTERNAL, svga);
    mem_mapping_add(&mach64->mmio_linear_mapping, 0, 0, mach64_reg_readb, mach64_reg_readw, mach64_reg_readl, mach64_ext_writeb, mach64_ext_writew, mach64_ext_writel, NULL, MEM_MAPPING_EXTERNAL, mach64);
    /* The registers in the VGA window, 1K at BFC00 and on the VT family 2K
       at BF800 while block 1 is on (mach64_reg_window); the video memory
       below them stays in the window. */
    mem_mapping_add(&mach64->mmio_mapping, 0xbfc00, 0x400, mach64_reg_readb, mach64_reg_readw, mach64_reg_readl, mach64_ext_writeb, mach64_ext_writew, mach64_ext_writel, NULL, MEM_MAPPING_EXTERNAL, mach64);
    if (mach64->isa_8bit) {
        /* An 8-bit slot wires SA0-SA19 and SD0-SD7 only. The card decodes
           the address lines it has, so its window and register block answer
           at every 1 MB alias; LA17-LA23 are missing, so the linear aperture
           cannot exist (below). The word and dword handlers go with SD8-15. */
        mem_mapping_set_handler(&mach64->mmio_mapping, mach64_reg_readb, NULL, NULL, mach64_ext_writeb, NULL, NULL);
        mem_mapping_set_base_ignore(&mach64->mmio_mapping, 0xfff00000);
        mem_mapping_set_base_ignore(&svga->mapping, 0xfff00000);
    }
    mem_mapping_disable(&mach64->mmio_mapping);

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
    svga->translate_address = mach64_vga_translate;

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

#ifdef DMA_BM
    mach64->dma.lock = thread_create_mutex();
#endif

    return mach64;
}

static void *
mach64gx_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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
static void *
mach64ct_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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
static void *
mach64vt_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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
static void *
mach64vt2_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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
static void *
mach64gtb_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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

    mem_mapping_add(&mach64->aux_mapping, 0, 0, mach64_reg_readb, mach64_reg_readw, mach64_reg_readl, mach64_ext_writeb, mach64_ext_writew, mach64_ext_writel, NULL, MEM_MAPPING_EXTERNAL, mach64);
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

static void *
mach64vt3_onboard_init(const device_t *info)
{
    mach64_t *mach64 = mach64_common_init(info);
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

int
mach64gx_available(void)
{
    return rom_present(BIOS_ROM_PATH);
}
int
mach64gx_isa_available(void)
{
    return rom_present(BIOS_ISA_ROM_PATH);
}

int
mach64gx_vlb_available(void)
{
    return rom_present(BIOS_VLB_ROM_PATH);
}
int
mach64ct_available(void)
{
    return rom_present(BIOS_ROMCT_PATH);
}
int
mach64vt_available(void)
{
    return rom_present(BIOS_ROMVT_PATH);
}
static int
mach64gt_available(void)
{
    return rom_present(BIOS_ROMGT_PATH);
}

static int
mach64rage2_available(void)
{
    return rom_present(BIOS_ROMRAGE2_PATH);
}

static int
mach64gtb_available(void)
{
    return rom_present(BIOS_ROMGTB_PATH);
}

int
mach64vt2_available(void)
{
    return rom_present(BIOS_ROMVT2_PATH);
}

void
mach64_close(void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

#ifdef DMA_BM
    mach64->dma.state = 0;
#endif
    mach64->thread_run = 0;
    thread_set_event(mach64->wake_fifo_thread);
    thread_wait(mach64->fifo_thread);
    thread_destroy_event(mach64->wake_fifo_thread);
    thread_close_mutex(mach64->fifo_mutex);
#ifdef DMA_BM
    thread_close_mutex(mach64->dma.lock);
#endif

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

static const device_config_t mach64vt2_config[] = {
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
    { .name = "", .description = "", .type = CONFIG_END }
};

static const device_config_t mach64gtb_config[] = {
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

/* The Rage IIC's, the GT-B's plus its BIOS and a fixed block I/O base. */
static const device_config_t mach64gtc_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_61801_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-61801-101 (2000/01/12, BK3.11a)",
                .internal_name = "113_61801_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_61801_PATH, "" }
            },
            {
                .name          = "113-38816-100 (1998/08/21, BK3.10.1)",
                .internal_name = "113_38816_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 5,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_38816_PATH, "" }
            },
            {
                .name          = "113-40605-102 (1998/10/27, BK3.10.1, EDO)",
                .internal_name = "113_40605_102",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_40605_PATH, "" }
            },
            {
                .name          = "113-40606-102 (1998/10/29, BK3.10.1, EDO)",
                .internal_name = "113_40606_102",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_40606_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8, /* Midway TouchMaster II 3.0x keeps images above 4 MB */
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

/* Rage IIC PQFP on the AGP connector, using PCI-66 transfers. */
static const device_config_t mach64gtc_agp_config[] = {
    {
        .name           = "bios_ver",
        .description    = "BIOS Revision",
        .type           = CONFIG_BIOS,
        .default_string = "113_52805_101",
        .default_int    = 0,
        .file_filter    = NULL,
        .spinner        = { 0 },
        .selection      = { { 0 } },
        .bios           = {
            {
                .name          = "113-52805-101 (1999/11/23, BK3.11, SDRAM)",
                .internal_name = "113_52805_101",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_52805_PATH, "" }
            },
            {
                .name          = "113-48301-100 (1998/02/19, BK3.10.0, EDO)",
                .internal_name = "113_48301_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48301_PATH, "" }
            },
            {
                .name          = "113-48301-100 alternate (1998/02/19, BK3.10.0, EDO)",
                .internal_name = "113_48301_100_alt",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48301_ALT_PATH, "" }
            },
            {
                .name          = "113-48303-100 (1998/03/04, BK3.10.0, EDO)",
                .internal_name = "113_48303_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_48303_PATH, "" }
            },
            {
                .name          = "113-49302-100 (1998/09/08, BK3.10.1, SDRAM)",
                .internal_name = "113_49302_100",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_49302_PATH, "" }
            },
            {
                .name          = "113-EV200-H00 evaluation (1998/06/11, BK3.10.1, EDO)",
                .internal_name = "113_ev200_h00",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_EV200_PATH, "" }
            },
            {
                .name          = "113-EV205-S00 evaluation (1998/07/29, BK3.10.1, SDRAM)",
                .internal_name = "113_ev205_s00",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 65536,
                .files         = { BIOS_RAGE2C_EV205_PATH, "" }
            },
            {
                .name          = "EDO single cycle (1998/09/23, BK3.10.1/3.096)",
                .internal_name = "edo_3096",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 2,
                .size          = 32768,
                .files         = { BIOS_RAGE2C_EDO_3096_PATH, "" }
            },
            { .files_no = 0 }
        }
    },
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 8, /* Midway TouchMaster II 3.0x keeps images above 4 MB */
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
                .files         = { BIOS_RAGEPRO_49801_2000_PATH, "" }
            },
            {
                .name          = "113-49801-101, SDRAM (1998/05/25, BK3.9.2/3.086)",
                .internal_name = "113_49801_101_1998",
                .bios_type     = BIOS_NORMAL,
                .files_no      = 1,
                .local         = 4,
                .size          = 32768,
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
        .default_int    = 4,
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

static const device_config_t mach64gtb_onboard_config[] = {
    {
        .name           = "memory",
        .description    = "Memory size",
        .type           = CONFIG_SELECTION,
        .default_string = NULL,
        .default_int    = 2,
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

// clang-format on

const device_t mach64gx_isa_device = {
    .name          = "ATI Mach64GX (Graphics Pro Turbo) ISA",
    .internal_name = "mach64gx_isa",
    .flags         = DEVICE_ISA16,
    .local         = MACH64_GX,
    .init          = mach64gx_init,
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
    .local         = MACH64_GX,
    .init          = mach64gx_init,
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
    .local         = MACH64_GX | MACH64_FLAG_ONBOARD,
    .init          = mach64gx_init,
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
    .local         = MACH64_GX | MACH64_FLAG_DRAM,
    .init          = mach64gx_init,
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
    .local         = MACH64_GX | MACH64_FLAG_DRAM,
    .init          = mach64gx_init,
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
    .local         = MACH64_GX | MACH64_FLAG_DRAM | MACH64_FLAG_ONBOARD,
    .init          = mach64gx_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gx_config,
};

const device_t mach64ct_device = {
    .name          = "ATI Mach64CT",
    .internal_name = "mach64ct",
    .flags         = DEVICE_PCI,
    .local         = MACH64_CT,
    .init          = mach64ct_init,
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
    .local         = MACH64_CT | MACH64_FLAG_ONBOARD,
    .init          = mach64ct_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};

const device_t mach64vt_device = {
    .name          = "ATI Mach64VT",
    .internal_name = "mach64vt",
    .flags         = DEVICE_PCI,
    .local         = MACH64_VT,
    .init          = mach64vt_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64vt_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};

const device_t mach64vt2_device = {
    .name          = "ATI Mach64VT2",
    .internal_name = "mach64vt2",
    .flags         = DEVICE_PCI,
    .local         = MACH64_VT2,
    .init          = mach64vt2_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64vt2_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64vt2_config
};

const device_t mach64gt_device = {
    .name          = "ATI 3D Rage",
    .internal_name = "mach64_rage",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GT,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gt_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64gt_onboard_device = {
    .name          = "ATI 3D Rage (On-Board)",
    .internal_name = "mach64_rage_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GT | MACH64_FLAG_ONBOARD,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64rage2_device = {
    .name          = "ATI 3D Rage II",
    .internal_name = "mach64_rage2",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_RAGE2,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64rage2_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_config
};

const device_t mach64rage2_onboard_device = {
    .name          = "ATI 3D Rage II (On-Board)",
    .internal_name = "mach64_rage2_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_RAGE2 | MACH64_FLAG_ONBOARD,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64gtb_device = {
    .name          = "ATI 3D Rage II+ DVD",
    .internal_name = "mach64_rage2p",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = mach64gtb_available,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_config,
    .alias         = "ATI 3D Charger"
};

/* The 3D Rage IIC (PCI). */
const device_t mach64gtc_device = {
    .name          = "ATI Rage IIc PCI",
    .internal_name = "mach64_rage2c",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_RAGE2C,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtc_config
};

/* The 3D Rage IIC (AGP FRAME/PCI-66). */
const device_t mach64gtc_agp_device = {
    .name          = "ATI Rage IIc AGP",
    .internal_name = "mach64_rage2c_agp",
    .flags         = DEVICE_AGP,
    .local         = MACH64_GTB | MACH64_FLAG_RAGE2C,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtc_agp_config
};

/* The 3D Rage Pro (AGP). */
const device_t mach64ragepro_device = {
    .name          = "ATI 3D Rage Pro AGP",
    .internal_name = "mach64_ragepro",
    .flags         = DEVICE_AGP,
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO,
    .init          = mach64gtb_init,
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
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_PQFP,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_pci_config
};

/* The Rage XL (PCI). */
const device_t mach64ragexl_pci_device = {
    .name          = "ATI Rage XL PCI",
    .internal_name = "mach64_ragexl_pci",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_RAGEXL,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragexl_config
};

/* The Rage LT Pro (AGP). */
const device_t mach64ragelt_agp_device = {
    .name          = "ATI Rage LT Pro AGP",
    .internal_name = "mach64_ragelt_agp",
    .flags         = DEVICE_AGP,
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_RAGELT,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragelt_config
};

const device_t mach64ragepro_onboard_device = {
    .name          = "ATI Rage Pro Turbo AGP (On-Board)",
    .internal_name = "mach64_ragepro_onboard",
    .flags         = DEVICE_AGP,
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_ONBOARD,
    .init          = mach64gtb_init,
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
    .local         = MACH64_GTB | MACH64_FLAG_RAGEPRO | MACH64_FLAG_GD | MACH64_FLAG_ONBOARD,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64ragepro_onboard_config
};

const device_t mach64gtb_onboard_device = {
    .name          = "ATI 3D Rage II+ DVD (On-Board)",
    .internal_name = "mach64_rage2p_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_GTB | MACH64_FLAG_ONBOARD,
    .init          = mach64gtb_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = mach64gtb_onboard_config
};

const device_t mach64vt3_onboard_device = {
    .name          = "ATI Mach64VT3 (On-Board)",
    .internal_name = "mach64vt3_onboard",
    .flags         = DEVICE_PCI,
    .local         = MACH64_VT3 | MACH64_FLAG_ONBOARD,
    .init          = mach64vt3_onboard_init,
    .close         = mach64_close,
    .reset         = mach64_reset,
    .available     = NULL,
    .speed_changed = mach64_speed_changed,
    .force_redraw  = mach64_force_redraw,
    .config        = NULL
};
