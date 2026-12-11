/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 memory decode: the linear and big-endian apertures, the VGA
 *          window and its pages, the register windows in memory and the ROM.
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
    return (mach64->chip->blk1 && (mach64->bus_cntl & (1u << 27))) ? 0x800 : 0x400;
}

/* The registers at the top of the linear aperture: none while
   BUS_APER_REG_DIS (BUS_CNTL bit 4) leaves them to the auxiliary aperture,
   and the addresses are memory (RRG-G03300 2-13). */
static uint32_t
mach64_linear_reg_window(const mach64_t *mach64)
{
    if (mach64->chip->aux_aperture && (mach64->bus_cntl & (1u << 4)))
        return 0;
    return mach64_reg_window(mach64);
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
    return mach64->pci_regs[0x31] & (mach64->chip->rom_bar_64k ? 0x00 : 0x80);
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
                           mach64->chip->ati_vga_ext ? sizes[(mach64->regs[0x39] >> 2) & 3] : 0x8000);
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
    if (mach64->chip->config_ct)
        mach64->config_cntl = (mach64->config_cntl & ~3) | 2;
}

static uint32_t
mach64_decode_addr(mach64_t *mach64, uint32_t addr, int write)
{
    const svga_t *svga            = &mach64->svga;
    const int     memory_map_mode = (svga->gdcreg[6] >> 2) & 3;
    uint32_t      page;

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

static void
mach64_write(uint32_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr             = mach64_decode_addr(mach64, addr, 1);
    /* Bytes take the fast path as words and dwords do (see
       mach64_vga_write()). */
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        svga_writeb_linear(addr, val, svga);
        mach64_vram_written_all(mach64);
    }
}

static void
mach64_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr             = mach64_decode_addr(mach64, addr, 1);
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        svga_writew_linear(addr, val, svga);
        mach64_vram_written_all(mach64);
    }
}

static void
mach64_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    addr             = mach64_decode_addr(mach64, addr, 1);
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        svga_writel_linear(addr, val, svga);
        mach64_vram_written_all(mach64);
    }
}

static uint8_t
mach64_read(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint8_t   ret    = 0xff;
    addr             = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        ret = svga_read_linear(addr, svga);
    }
    return ret;
}

/* For the memory viewer: the byte mach64_read() returns, without its side
   effects. */
static uint8_t *
mach64_debug_ptr(uint32_t addr, int write, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    addr = mach64_decode_addr(mach64, addr, 0);
    if (addr == 0xffffffff)
        return NULL;
    return svga_debug_ptr_common(addr, 1, write, &mach64->svga);
}

static uint16_t
mach64_readw(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint16_t  ret    = 0xffff;
    addr             = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        ret = svga_readw_linear(addr, svga);
    }
    return ret;
}

static uint32_t
mach64_readl(uint32_t addr, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;
    svga_t   *svga   = &mach64->svga;
    uint32_t  ret    = 0xffffffff;
    addr             = mach64_decode_addr(mach64, addr, 0);
    if (addr != 0xffffffff) {
        mach64_vram_access_all(mach64);
        ret = svga_readl_linear(addr, svga);
    }
    return ret;
}

void
mach64_updatemapping(mach64_t *mach64)
{
    svga_t *svga = &mach64->svga;
    xga_t  *xga  = (xga_t *) svga->xga;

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
            svga->banked_mask = (mach64->chip->ati_vga_ext && (mach64->regs[0x3d] & 0x04)) ? 0x1ffff : 0xffff;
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
            mem_mapping_set_handler(&svga->mapping, mach64_vga_read, mach64->isa_8bit ? NULL : mach64_vga_readw, mach64->isa_8bit ? NULL : mach64_vga_readl,
                                    mach64_vga_write, mach64->isa_8bit ? NULL : mach64_vga_writew, mach64->isa_8bit ? NULL : mach64_vga_writel);
            mem_mapping_set_p(&svga->mapping, svga);
        }
        mach64_mapping_off(&mach64->mmio_mapping);
    }

    /* With the VGA off or asleep, the window answers for the small
       apertures alone. */
    if (!mach64_vga_awake(mach64) && !(mach64->config_cntl & 4))
        mach64_mapping_off(&svga->mapping);

    /* No LA17-LA23 in an 8-bit slot: nothing above 1 MB reaches the card,
       whatever CONFIG_CNTL says. */
    if (mach64->linear_base && !mach64->isa_8bit) {
        if (!mach64->chip->config_ct) {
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
            const uint32_t win = mach64_linear_reg_window(mach64);

            mach64_map_aperture(mach64, &mach64->linear_mapping, 1, 0, (8 << 20) - win);
            if (win)
                mach64_map_aperture(mach64, &mach64->mmio_linear_mapping, 1, (8 << 20) - win, win);
            else
                mach64_mapping_off(&mach64->mmio_linear_mapping);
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

    /* The third BAR of the VT-B and later: the registers again, 4K, block
       1 at the start and block 0 at 400h, as the RAGE LT PRO's auxiliary
       register aperture (RRG-G03300 2-15). FFFFF000h is what a BAR sizing
       probe leaves there, not an address. */
    if (mach64->chip->aux_aperture) {
        if (mach64->aux_base && (mach64->aux_base != 0xfffff000))
            mach64_mapping_set(&mach64->aux_mapping, mach64->aux_base, 0x1000);
        else
            mach64_mapping_off(&mach64->aux_mapping);
    }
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

static uint8_t
mach64_read_linear(uint32_t addr, void *priv)
{
    const svga_t *svga = (svga_t *) priv;

    cycles -= svga->monitor->mon_video_timing_read_b;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return 0xff;

    mach64_vram_access((mach64_t *) svga->priv, addr, 1);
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

    mach64_vram_access((mach64_t *) svga->priv, addr, 2);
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

    mach64_vram_access((mach64_t *) svga->priv, addr, 4);
    return *(uint32_t *) &svga->vram[addr & svga->vram_mask];
}

static void
mach64_write_linear(uint32_t addr, uint8_t val, void *priv)
{
    svga_t   *svga   = (svga_t *) priv;
    mach64_t *mach64 = (mach64_t *) svga->priv;

    cycles -= svga->monitor->mon_video_timing_write_b;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    mach64_vram_access(mach64, addr, 1);
    svga->changedvram[addr >> 12] = svga->monitor->mon_changeframecount;
    svga->vram[addr]              = val;
    mach64_vram_written(mach64, addr, 1);
}

static void
mach64_writew_linear(uint32_t addr, uint16_t val, void *priv)
{
    svga_t   *svga   = (svga_t *) priv;
    mach64_t *mach64 = (mach64_t *) svga->priv;

    cycles -= svga->monitor->mon_video_timing_write_w;

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    mach64_vram_access(mach64, addr, 2);
    svga->changedvram[addr >> 12]   = svga->monitor->mon_changeframecount;
    *(uint16_t *) &svga->vram[addr] = val;
    mach64_vram_written(mach64, addr, 2);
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
            mach64_vram_access(mach64, offset_from_base, 6);
            svga->vram[offset_from_base & svga->vram_mask]       = (val & 0xFF);
            svga->vram[(offset_from_base + 1) & svga->vram_mask] = ((val >> 8) & 0xFF);
            svga->vram[(offset_from_base + 4) & svga->vram_mask] = ((val >> 16) & 0xFF);
            svga->vram[(offset_from_base + 5) & svga->vram_mask] = ((val >> 24) & 0xFF);
        } else if (((mach64->scaler_yuv_aper >> 4) & 0xc) == 0x8 || ((mach64->scaler_yuv_aper >> 4) & 0xc) == 0xc) {
            offset_from_base <<= 2;
            mach64_vram_access(mach64, offset_from_base, 16);
            if (((mach64->scaler_yuv_aper >> 4) & 0xc) == 0x8) { // U plane
                svga->vram[(offset_from_base + 3) & svga->vram_mask]  = (val & 0xFF);
                svga->vram[(offset_from_base + 7) & svga->vram_mask]  = ((val >> 8) & 0xFF);
                svga->vram[(offset_from_base + 11) & svga->vram_mask] = ((val >> 16) & 0xFF);
                svga->vram[(offset_from_base + 15) & svga->vram_mask] = ((val >> 24) & 0xFF);
            } else { // V plane
                svga->vram[(offset_from_base + 2) & svga->vram_mask]  = (val & 0xFF);
                svga->vram[(offset_from_base + 6) & svga->vram_mask]  = ((val >> 8) & 0xFF);
                svga->vram[(offset_from_base + 10) & svga->vram_mask] = ((val >> 16) & 0xFF);
                svga->vram[(offset_from_base + 14) & svga->vram_mask] = ((val >> 24) & 0xFF);
            }
        }
        mach64_vram_written(mach64, offset_from_base, 16);
        return;
    }

    addr &= svga->decode_mask;
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    mach64_vram_access(mach64, addr, 4);
    svga->changedvram[addr >> 12]   = svga->monitor->mon_changeframecount;
    *(uint32_t *) &svga->vram[addr] = val;
    mach64_vram_written(mach64, addr, 4);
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
    const uint32_t       win    = (mach64->chip->be_regs == MACH64_BE_REGS_4K) ? 0x1000 : mach64_reg_window(mach64);

    if ((mach64->chip->be_regs != MACH64_BE_REGS_NONE) && ((addr - map->base) >= (map->size - win)))
        return mach64;
    return NULL;
}

static uint8_t
mach64_readb_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readb(addr, mach64);
    return mach64_read_linear(addr, priv);
}

static uint16_t
mach64_readw_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readw(addr, mach64);
    return bswap16(mach64_readw_linear(addr, priv));
}

static uint32_t
mach64_readl_be(uint32_t addr, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        return mach64_reg_readl(addr, mach64);
    return bswap32(mach64_readl_linear(addr, priv));
}

static void
mach64_writeb_be(uint32_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writeb(addr, val, mach64);
    else
        mach64_write_linear(addr, val, priv);
}

static void
mach64_writew_be(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writew(addr, val, mach64);
    else
        mach64_writew_linear(addr, bswap16(val), priv);
}

static void
mach64_writel_be(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = mach64_be_regs(addr, priv);

    if (mach64)
        mach64_ext_writel(addr, val, mach64);
    else
        mach64_writel_linear(addr, bswap32(val), priv);
}

/* Adds a mapping of the register blocks at base, size bytes long. */
void
mach64_mem_add_registers(mach64_t *mach64, mem_mapping_t *map, uint32_t base, uint32_t size)
{
    mem_mapping_add(map, base, size, mach64_reg_readb, mach64_reg_readw, mach64_reg_readl, mach64_ext_writeb, mach64_ext_writew, mach64_ext_writel, NULL, MEM_MAPPING_EXTERNAL, mach64);
}

/* Adds the card's memory windows, each placed later by
   mach64_updatemapping, and its translation of VGA window addresses. */
void
mach64_mem_init(mach64_t *mach64)
{
    svga_t *svga = &mach64->svga;

    mem_mapping_add(&mach64->linear_mapping, 0, 0, mach64_read_linear, mach64_readw_linear, mach64_readl_linear, mach64_write_linear, mach64_writew_linear, mach64_writel_linear, NULL, MEM_MAPPING_EXTERNAL, svga);
    mem_mapping_add(&mach64->linear_mapping_big_endian, 0, 0, mach64_readb_be, mach64_readw_be, mach64_readl_be, mach64_writeb_be, mach64_writew_be, mach64_writel_be, NULL, MEM_MAPPING_EXTERNAL, svga);
    mach64_mem_add_registers(mach64, &mach64->mmio_linear_mapping, 0, 0);
    /* The registers in the VGA window, 1K at BFC00 and on the VT family 2K
       at BF800 while block 1 is on (mach64_reg_window); the video memory
       below them stays in the window. */
    mach64_mem_add_registers(mach64, &mach64->mmio_mapping, 0xbfc00, 0x400);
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
    if (mach64->chip->aux_aperture) {
        mach64_mem_add_registers(mach64, &mach64->aux_mapping, 0, 0);
        mem_mapping_disable(&mach64->aux_mapping);
    }
    svga->translate_address = mach64_vga_translate;
}
