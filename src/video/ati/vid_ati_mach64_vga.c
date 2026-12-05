/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 VGA: the VGA and ATI extended ports, the CRTC write
 *          protects, banking and the 3D Rage family's GENENA/GENVS sleep registers.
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

/* The VGA answers, its ports and memory window, unless CFG_VGA_DIS
   (CONFIG_CNTL bit 19) turns it off, from the CT on (VT/RAGE RRG 4-16). A
   BIOS sets it to make its card a secondary one. */
int
mach64_vga_enabled(const mach64_t *mach64)
{
    return !(mach64->chip->config_ct && (mach64->config_cntl & (1u << 19)));
}

/* Whether the VGA decodes its ports and memory: enabled, and from the VT on
   awake, GENENA bit 3 and GENVS bit 0 both set (VT/RAGE RRG 10-22, 10-24). */
int
mach64_vga_awake(const mach64_t *mach64)
{
    if (mach64->chip->genena && (!(mach64->genena & 0x08) || !(mach64->genvs & 0x01)))
        return 0;
    return mach64_vga_enabled(mach64);
}

/* CFG_VGA_DIS, GENENA or GENVS changed: the VGA's ports and window follow. */
void
mach64_vga_decode_changed(mach64_t *mach64)
{
    mach64_updatemapping(mach64);
    if (!mach64->pci || (mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_IO))
        mach64_io_map(mach64);
}

// x86 I/O port output function
/* In accelerator mode (CRTC_EXT_DISP_EN) the DAC answers at the VGA
   addresses 3C6-3C9 only while DAC_VGA_ADR_EN (DAC_CNTL bit 13) is set;
   DAC_REGS reaches it always (RRG 3-32). */
static int
mach64_vga_dac_decoded(const mach64_t *mach64)
{
    return !(mach64->crtc_gen_cntl & (1 << 24)) || (mach64->dac_cntl & (1 << 13));
}

/* The VGA's CPU paging (VGA Register Guide 5-17, 5-26, 5-27): ATI32 bits
   4:1 page writes, and reads as well unless ATI3E bit 3 splits them, when
   bits 7:5 page reads. Bit 0 "must be set to logical zero" and pages
   nothing; the BIOS's VESA window call keeps whatever is there, so it
   cannot be read as a page bit. The pages are 64K, or 128K while ATI3D
   bit 2 opens A0000-BFFFF. */
static void
mach64_update_vga_banks(mach64_t *mach64)
{
    svga_t        *svga  = &mach64->svga;
    const uint8_t  ati32 = mach64->regs[0x32];
    const uint32_t size  = (mach64->regs[0x3d] & 0x04) ? 0x20000 : 0x10000;
    const uint32_t wpage = (ati32 >> 1) & 0x0f;
    const uint32_t rpage = (mach64->regs[0x3e] & 0x08) ? (ati32 >> 5) : wpage;

    svga->write_bank = wpage * size;
    svga->read_bank  = rpage * size;
}

/* The CRTC write protects a GX adds to CRT11 bit 7 (VGA Register Guide
   5-14, 5-19, 5-23). Returns 0 to drop the write; otherwise *val keeps the
   old value in the bits that are protected. */
static int
mach64_crtc_write_filter(const mach64_t *mach64, int reg, uint8_t old, uint8_t *val)
{
    const uint8_t ati34  = mach64->regs[0x34];
    /* ATI34 bit 5 replaces CRT11 bit 7 as the CRT00-CRT07 protect; bit 7
       has CRT11 bit 7 ignored (5-19). */
    const int     prot07 = (ati34 & 0x20) ? 1 : ((mach64->svga.crtc[0x11] & 0x80) && !(ati34 & 0x80));
    uint8_t       keep   = 0;

    if ((reg < 7) && prot07)
        return 0;
    if ((reg == 7) && prot07)
        keep |= ~0x10; /* bit 4 stays writable */
    switch (reg) {
        case 0x06:
        case 0x10:
        case 0x12:
        case 0x15:
        case 0x16:
            if (ati34 & 0x08) /* bit 3: the vertical timing registers */
                return 0;
            break;
        case 0x07:
            if (ati34 & 0x08)
                keep |= ~0x10;
            break;
        case 0x08:
            if (ati34 & 0x40) /* bit 6: CRT08 bits 6:0, CRT14 bits 4:0 */
                keep |= 0x7f;
            break;
        case 0x09:
            if (ati34 & 0x04) /* bit 2: CRT09 bits 4:0 and 7 */
                keep |= 0x9f;
            if (ati34 & 0x08)
                keep |= 0x20;
            if (mach64->regs[0x2b] & 0x08) /* the double scan lock */
                keep |= 0x80;
            break;
        case 0x0a:
        case 0x0b:
            if (ati34 & 0x10) /* bit 4: the cursor registers */
                return 0;
            break;
        case 0x11:
            if (ati34 & 0x08)
                keep |= 0x0f;
            break;
        case 0x14:
            if (ati34 & 0x40)
                keep |= 0x1f;
            break;
        case 0x18:
            if (mach64->regs[0x39] & 0x80)
                return 0;
            break;
        default:
            break;
    }
    *val = (old & keep) | (*val & ~keep);
    return 1;
}

/* ATIX bits 7:6 carry the index offset, which must match the one GDC 51h
   set (VGA Register Guide 5-4); anything else addresses no register. */
static int
mach64_ati_index_ok(const mach64_t *mach64)
{
    return ((mach64->index >> 6) & 3) == ((mach64->ati_io[1] >> 6) & 3);
}

void
mach64_out(uint16_t addr, uint8_t val, void *priv)
{
    mach64_t *mach64 = priv;
    svga_t   *svga   = &mach64->svga;
    uint8_t   old;

    if (((addr & 0xFFF0) == 0x3D0 || (addr & 0xFFF0) == 0x3B0) && !(svga->miscout & 1))
        addr ^= 0x60;

    if (mach64->chip->ati_vga_ext) {
        const uint8_t ati38 = mach64->regs[0x38];

        /* ATI38 bit 2 write-protects the VGA registers but CRT0A-CRT0D, bit
           3 the register at 3C2h (VGA Register Guide 5-22). The attribute
           controller's flip-flop still turns. */
        if ((ati38 & 0x04) && ((((addr == 0x3c0) || (addr == 0x3c1)) && svga->attrff) || (addr == 0x3c2) ||
                               (addr == 0x3c5) || (addr == 0x3cf) ||
                               ((addr == 0x3d5) && ((svga->crtcreg < 0x0a) || (svga->crtcreg > 0x0d))))) {
            if ((addr == 0x3c0) || (addr == 0x3c1))
                svga->attrff = 0;
            return;
        }
        if ((ati38 & 0x08) && (addr == 0x3c2))
            return;
    }

    switch (addr) {
        case 0x1ce:
            mach64->index = val;
            break;
        case 0x1cf:
            if (!mach64_ati_index_ok(mach64))
                break;
            if (((mach64->index & 0x3f) == 0x28) || ((mach64->index & 0x3f) == 0x29))
                break; /* the vertical line counter, read only (5-12, 5-13) */
            mach64->regs[mach64->index & 0x3f] = val;
            switch (mach64->index & 0x3f) {
                case 0x32: /* ATI32: CPU paging */
                case 0x3d: /* ATI3D bit 2: 128K pages */
                case 0x3e: /* ATI3E bit 3: separate read and write pages */
                    mach64_update_vga_banks(mach64);
                    if ((mach64->index & 0x3f) == 0x3d)
                        mach64_updatemapping(mach64);
                    if ((mach64->index & 0x3f) == 0x3e)
                        svga_recalctimings(svga); /* ATI3E bit 1: interlace */
                    break;
                case 0x23: /* ATI23 bit 4: start address bit 17 */
                case 0x30: /* ATI30 bit 6: start address bit 16; bit 5: 256 colours */
                case 0x31: /* ATI31: scan function, vertical timings halved */
                case 0x33: /* ATI33 bit 7: double scan */
                case 0x38: /* ATI38 bit 6: video clock halved */
                    svga_recalctimings(svga);
                    break;
                case 0x36: /* ATI36 bit 0: display counter past 64K; bit 5: vertical interrupt */
                    svga_recalctimings(svga);
                    mach64_update_irqs(mach64);
                    break;
                case 0x39: /* ATI39 bit 1: clock select bit 2; bits 3:2: ROM size */
                    svga_recalctimings(svga);
                    mach64_update_rom(mach64);
                    break;
                case 0x05: /* ATI05 bit 7: the cursor blinks at half rate */
                case 0x35: /* ATI35 bit 5: the cursor does not blink */
                    svga->cursor_blink_half = !!(mach64->regs[0x05] & 0x80);
                    svga->cursor_noblink    = !!(mach64->regs[0x35] & 0x20);
                    break;
                /* ATI24 and ATI25 (ROM pages 0-3) are kept: the ROMs here are
                   the 32K the window shows, there is nothing to page in. */
                default:
                    break;
            }
            break;
        case 0x3c0:
        case 0x3c1:
            /* ATI's Windows 95 driver blanks through CRTC_DISPLAY_DIS before
               a mode switch, then enables the display through ATTRX bit 5.
               Clearing the palette address source does not set the bit: the
               Windows XP Rage II driver saves and restores the attribute
               registers around its BIOS calls, leaving bit 5 clear, then
               writes CRTC_GEN_CNTL back as it reads it, so the accelerator
               mode it sets would stay blanked. */
            if (!svga->attrff && (val & 0x20)) {
                uint32_t old_cntl = mach64->crtc_gen_cntl;

                mach64->crtc_gen_cntl = old_cntl & ~0x40u;
                if (mach64->crtc_gen_cntl != old_cntl) {
                    svga_recalctimings(svga);
                    svga->fullchange = svga->monitor->mon_changeframecount;
                }
            }
            /* ATI38 bits 0 and 1 write-protect the palette registers ATTR00-0F
               and the overscan register ATTR11 (5-22). */
            if (mach64->chip->ati_vga_ext && svga->attrff &&
                (((svga->attraddr < 0x10) && (mach64->regs[0x38] & 0x01)) ||
                 ((svga->attraddr == 0x11) && (mach64->regs[0x38] & 0x02)))) {
                svga->attrff = 0;
                return;
            }
            break;
        case 0x3c4:
            /* The integrated VGA's sequencer index, SEQ_IDX, is bits 2:0
               (VT RRG 10-25). */
            if (!mach64->chip->ati_vga_ext)
                val &= 0x07;
            break;
        case 0x3C6 ... 0x3C9:
            if (!mach64_vga_dac_decoded(mach64))
                return;
            if (mach64->chip->dac == MACH64_DAC_68860) {
                if (mach64->regs[0x2b] & 0x10)
                    return; /* ATI2B bit 4 locks the DAC's write select (5-14) */
                /* Through the VGA ports the 68860's RS3:2 come from ATI20 bits
                   6:5 (5-7): the ISA BIOS sets them 40h and 60h around its DAC
                   set-up (C000:5B00). DAC_REGS uses DAC_EXT_SEL instead. */
                ati68860_ramdac_out((addr & 3) | (((mach64->regs[0x20] >> 5) & 3) << 2), val, 0, svga->ramdac, svga);
            } else
                svga_out(addr, val, svga);
            return;
        case 0x3cf:
            /* GDC 50h and 51h are the ATI extended registers' I/O address
               A7:A0, and offset 01:00 over A11:A8 (VGA Register Guide
               5-1), write only; a GX takes them whole, they are not GR0
               and GR1. They are kept, not decoded: every BIOS writes the
               default (1CEh, offset 2), and whether a GX latches them
               depends on its revision (GX-2 has the address fixed). */
            if (mach64->chip->ati_vga_ext && ((svga->gdcaddr == 0x50) || (svga->gdcaddr == 0x51))) {
                mach64->ati_io[svga->gdcaddr & 1] = val;
                return;
            }
            if (svga->gdcaddr == 6) {
                uint8_t old_val = svga->gdcreg[6];
                svga->gdcreg[6] = val;
                if ((svga->gdcreg[6] & 0xc) != (old_val & 0xc))
                    mach64_updatemapping(mach64);
                /* Graphics or alphanumeric (bit 0) picks the renderer, as
                   in svga_out(). */
                if ((svga->gdcreg[6] ^ old_val) & 1)
                    svga_recalctimings(svga);
                return;
            }
            break;
        case 0x3D4:
            svga->crtcreg = val & 0x3f;
            return;
        case 0x3D5:
            if (svga->crtcreg > 0x20)
                return;
            if (mach64_lt_vga_shadowed(mach64, svga->crtcreg)) {
                mach64->lt_vga_shadow[svga->crtcreg] = val;
                return;
            }
            old = svga->crtc[svga->crtcreg];
            if (mach64->chip->ati_vga_ext) {
                if (!mach64_crtc_write_filter(mach64, svga->crtcreg, old, &val))
                    return;
            } else {
                if ((svga->crtcreg < 7) && (svga->crtc[0x11] & 0x80))
                    return;
                if ((svga->crtcreg == 7) && (svga->crtc[0x11] & 0x80))
                    val = (old & ~0x10) | (val & 0x10);
            }
            svga->crtc[svga->crtcreg] = val;
            /* CR11 bits 4 and 5 hold clear and disable the vertical retrace
               interrupt (VT RRG 10-13). */
            if (svga->crtcreg == 0x11)
                svga_vert_int_crtc_write(svga);
            /* On the Rage LT Pro and Rage XL the VGA's vertical display
               end (CR12) is the accelerator's too, CRTC_V_DISP 7:0
               (CRTC_V_TOTAL_DISP 23:16; XL/XC RRG 4-43, USE_SHADOWED_VEND:
               "3?5 index 12 or CRTC_V_TOTAL_DISP bits 26:16"): their BIOSes'
               mode set writes CR12 and reads it back there to tell a
               working VGA, and only then turns the accelerator display
               (CRTC_EXT_DISP_EN) off. On a mismatch the XL BIOS sets
               SCRATCH_REG1 bit 18 and leaves it on at the next mode set
               (113-72301-101 at 16A6h, tested at 15E8h) -- without it,
               mode 3 after a Windows driver's mode stayed in the driver's
               mode (a full-screen DOS box stayed blank). */
            if (mach64->chip->cr12_v_disp && (svga->crtcreg == 0x12))
                mach64->crtc_v_total_disp = (mach64->crtc_v_total_disp & ~0x00ff0000) | ((uint32_t) val << 16);

            if (old != val) {
                if (svga->crtcreg < 0xe || svga->crtcreg > 0x10) {
                    if ((svga->crtcreg == 0xc) || (svga->crtcreg == 0xd)) {
                        svga->fullchange = 3;
                        svga->memaddr_latch   = ((svga->crtc[0xc] << 8) | svga->crtc[0xd]) + ((svga->crtc[8] & 0x60) >> 5);
                    } else {
                        svga->fullchange = svga->monitor->mon_changeframecount;
                        svga_recalctimings(svga);
                    }
                }
            }
            break;

        default:
            break;
    }
    svga_out(addr, val, svga);
}

uint8_t
mach64_in(uint16_t addr, void *priv)
{
    mach64_t *mach64 = priv;
    svga_t   *svga   = &mach64->svga;

    if (((addr & 0xFFF0) == 0x3D0 || (addr & 0xFFF0) == 0x3B0) && !(svga->miscout & 1))
        addr ^= 0x60;

    switch (addr) {
        case 0x1ce:
            return mach64->index;
        case 0x1cf:
            if (!mach64_ati_index_ok(mach64))
                return 0xff;
            /* ATI28 and ATI29: the vertical line counter, bits 9:8 and
               7:0, read only (VGA Register Guide 5-12, 5-13). */
            if ((mach64->index & 0x3f) == 0x28)
                return (svga->vc >> 8) & 3;
            if ((mach64->index & 0x3f) == 0x29)
                return svga->vc & 0xff;
            return mach64->regs[mach64->index & 0x3f];
        case 0x3C6 ... 0x3C9:
            if (!mach64_vga_dac_decoded(mach64))
                return 0xff;
            if (mach64->chip->dac == MACH64_DAC_68860)
                return ati68860_ramdac_in((addr & 3) | (((mach64->regs[0x20] >> 5) & 3) << 2), 0, svga->ramdac, svga);
            /* The integrated DAC's state at 3C7h is bit 0 alone: 1 after a
               write to 3C7h, 0 after 3C8h (VT RRG 10-29). */
            if (addr == 0x3c7)
                return svga_in(addr, svga) & 0x01;
            return svga_in(addr, svga);
        case 0x3cc:
            /* ATI26 bit 7 forces GENMO bits 7:1 to read as 0 (5-11). */
            if (mach64->chip->ati_vga_ext && (mach64->regs[0x26] & 0x80))
                return svga->miscout & 0x01;
            break;
        case 0x3cf:
            if (mach64->chip->ati_vga_ext && ((svga->gdcaddr == 0x50) || (svga->gdcaddr == 0x51)))
                return 0xff; /* write only */
            break;
        case 0x3D4:
            return svga->crtcreg;
        case 0x3D5:
            if (svga->crtcreg > 0x20)
                return 0xff;
            if (mach64_lt_vga_shadowed(mach64, svga->crtcreg))
                return mach64->lt_vga_shadow[svga->crtcreg];
            return svga->crtc[svga->crtcreg];

        default:
            break;
    }
    return svga_in(addr, svga);
}

/* The VGA window. The SVGA core finds the bytes by the mode, so an access is
   one to all of video memory. */
uint8_t
mach64_vga_read(uint32_t addr, void *priv)
{
    mach64_vram_access_all((mach64_t *) ((svga_t *) priv)->priv);
    return svga_read(addr, priv);
}

uint16_t
mach64_vga_readw(uint32_t addr, void *priv)
{
    mach64_vram_access_all((mach64_t *) ((svga_t *) priv)->priv);
    return svga_readw(addr, priv);
}

uint32_t
mach64_vga_readl(uint32_t addr, void *priv)
{
    mach64_vram_access_all((mach64_t *) ((svga_t *) priv)->priv);
    return svga_readl(addr, priv);
}

void
mach64_vga_writew(uint32_t addr, uint16_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) ((svga_t *) priv)->priv;

    mach64_vram_access_all(mach64);
    svga_writew(addr, val, priv);
    mach64_vram_written_all(mach64);
}

void
mach64_vga_writel(uint32_t addr, uint32_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) ((svga_t *) priv)->priv;

    mach64_vram_access_all(mach64);
    svga_writel(addr, val, priv);
    mach64_vram_written_all(mach64);
}

/* A byte write to the VGA window. Reaching memory linearly (fb_only)
   with the raster operations off (fast), a byte goes straight to video memory
   as a word or dword already does: the sequencer's map mask does not apply.
   The Rage XL's BIOS leaves it at 3 in its accelerator modes, and Windows
   2000's ATI miniport (atimpab.sys) tests a few bytes of VGA memory one at a
   time there before each mode set through the BIOS, failing them otherwise
   (and the mode set with them, for ever). */
void
mach64_vga_write(uint32_t addr, uint8_t val, void *priv)
{
    svga_t   *svga   = (svga_t *) priv;
    mach64_t *mach64 = (mach64_t *) svga->priv;

    if (!svga->fb_only || !svga->fast) {
        mach64_vram_access_all(mach64);
        svga_write(addr, val, priv);
        mach64_vram_written_all(mach64);
        return;
    }
    cycles -= svga->monitor->mon_video_timing_write_b;
    addr = svga_decode_addr(svga, addr, 1);
    if (addr == 0xffffffff)
        return;
    addr &= svga->decode_mask;
    if (svga->translate_address)
        addr = svga->translate_address(addr, priv);
    if (addr >= svga->vram_max)
        return;
    addr &= svga->vram_mask;
    mach64_vram_access(mach64, addr, 1);
    svga->changedvram[addr >> 12] = svga->monitor->mon_changeframecount;
    svga->vram[addr]              = val;
    mach64_vram_written(mach64, addr, 1);
}

/*
 * GENVS (102h) and GENENA (46E8h), the VGA's sleep and enable registers
 * (VT/RAGE RRG 10-22, 10-24), which ARS2D sets before it uses the VGA's
 * ports: GENENA bit 4 lets GENVS be written, and GENENA bit 3 and GENVS
 * bit 0 enable the VGA. IOCONFIG bit 3 (PCI 40h, 7-4) turns the decoding
 * of GENENA off; here its writes are ignored. A read of GENENA has GENVS
 * bit 0 in bit 3.
 */
static uint8_t
mach64_genvs_in(UNUSED(uint16_t port), void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    return mach64->genvs;
}

static void
mach64_genvs_out(UNUSED(uint16_t port), uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    if (mach64->genena & 0x10) {
        mach64->genvs = val & 0x01;
        mach64_vga_decode_changed(mach64);
    }
}

static uint8_t
mach64_genena_in(UNUSED(uint16_t port), void *priv)
{
    const mach64_t *mach64 = (mach64_t *) priv;

    return (mach64->genena & ~0x08) | (mach64->genvs ? 0x08 : 0x00);
}

static void
mach64_genena_out(UNUSED(uint16_t port), uint8_t val, void *priv)
{
    mach64_t *mach64 = (mach64_t *) priv;

    if (!(mach64->pci_regs[MACH64_PCI_IOCONFIG] & 0x08)) {
        mach64->genena = val;
        mach64_vga_decode_changed(mach64);
    }
}

/* GENENA and GENVS at power-up, the VGA enabled, and their ports. */
void
mach64_vga_sleep_init(mach64_t *mach64)
{
    mach64->genena = 0x08;
    mach64->genvs  = 0x01;
    io_sethandler(0x0102, 0x0001, mach64_genvs_in, NULL, NULL, mach64_genvs_out, NULL, NULL, mach64);
    io_sethandler(0x46e8, 0x0001, mach64_genena_in, NULL, NULL, mach64_genena_out, NULL, NULL, mach64);
}

void
mach64_vga_sleep_close(mach64_t *mach64)
{
    io_removehandler(0x0102, 0x0001, mach64_genvs_in, NULL, NULL, mach64_genvs_out, NULL, NULL, mach64);
    io_removehandler(0x46e8, 0x0001, mach64_genena_in, NULL, NULL, mach64_genena_out, NULL, NULL, mach64);
}
