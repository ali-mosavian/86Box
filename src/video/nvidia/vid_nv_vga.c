/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 VGA core: extended CRTC, RMA window and
 *          DDC.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "vid_nv.h"

/* The VGA memory window in BAR0, A0000h-BFFFFh of the VGA's address space, a byte at a time: PRMFB on the RIVA 128,
   PRMVGA from NV4 on (envytools' MMIO map). */
static uint32_t
nv_prmvga_read(nv_t *d, uint32_t addr, int completes)
{
    (void) completes;
    nv_gfx3d_finish(d);
    return svga_read(addr, &d->svga);
}

static void
nv_prmvga_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_gfx3d_finish(d);
    svga_write(addr, (uint8_t) value, &d->svga);
}

const nv_register_block_t nv_prmvga_registers = { 0xa0000, 0xbffff, nv_prmvga_read, nv_prmvga_write, NULL, 1 };

/* NV4's VGA ports in BAR0: the CRTC's (PRMCIO), the sequencer's and graphics' (PRMVIO) and the DAC's (PRMDIO). */
const uint32_t nv4_vga_aliases[][2] = {
    { 0x6013b0, 0x6013df },
    { 0x0c03c0, 0x0c03cf },
    { 0x6813c6, 0x6813c9 },
    { 0,        0        }
};

uint16_t
nv_vga_alias(const nv_t *d, uint32_t addr)
{
    for (const uint32_t(*range)[2] = d->chip->vga_aliases; range && (*range)[1]; range++)
        if (addr >= (*range)[0] && addr <= (*range)[1])
            return addr & 0xfff;
    return 0;
}

static uint32_t
nv10_scanout_address(svga_t *s, uint32_t address)
{
    return nv_pfb_aperture_address(s->priv, address);
}

/* The A0000h window's accesses in an extended mode, through the same tile regions as extended scanout. */
static uint32_t
nv10_window_address(uint32_t address, void *priv)
{
    const svga_t *s = priv;
    return nv_pfb_aperture_address(s->priv, address);
}

/* CR19 and CR2D hold start address bits 16-20 and 21-22, CR19 and CR25 offset bits 8-10 and 11, and CR25 and CR2D
   a bit more of each timing: CR25 bit 4 horizontal blank end bit 6, CR2D bit 2 blank start bit 8. The end compare
   starts after the blank's first character, so an end equal to the start blanks a whole cycle of its bits; bit 7,
   past the mask, makes the svga core compare seven bits for that. With bit 6 clear the end also compares seven bits
   when it then comes within the line: NVIDIA's drivers end the blank at the line's last character, which in their
   1600-wide modes is over 64 characters on. The VGA modes' and the BIOSes' 640-wide ends would come only in the next
   line on seven bits, and compare six. A line compare of 3FFh never matches: the BIOS's and the X server's modes
   taller than 1024 lines leave it there. Scanout from PCRTC_START (NV4's PCRTC_CONFIG) takes none of the VGA start
   address. */
static void
nv_vga_extend_timing(svga_t *s)
{
    const nv_t   *d          = s->priv;
    const uint8_t horizontal = s->crtc[0x2d], vertical = s->crtc[0x25];

    if (!nv_pcrtc_selects_start(d))
        s->memaddr_latch |= ((uint32_t) (s->crtc[0x19] & 0x1f) << 16) | ((uint32_t) ((horizontal >> 5) & 3) << 21);
    s->rowoffset |= ((s->crtc[0x19] >> 5) << 8) | (((vertical >> 5) & 1) << 11);
    s->htotal += (horizontal & 1) << 8;
    s->hdisp += (horizontal & 2) << 10;
    s->hdisp_time += (horizontal & 2) << 7;
    s->vtotal += (vertical & 1) << 10;
    s->dispend += (vertical & 2) << 9;
    s->vsyncstart += (vertical & 4) << 8;
    s->vblankstart += (vertical & 8) << 7;
    s->hblankstart += (horizontal & 4) << 6;
    s->hblank_end_val |= (vertical & 0x10) << 2;
    s->hblank_end_mask      = 0x7f;
    const uint32_t end_mask = (s->hblank_end_val & 0x40) ? 0x7f : 0x3f;
    if ((s->hblankstart & end_mask) == ((uint32_t) s->hblank_end_val & end_mask))
        s->hblank_end_val = (int) (((s->hblankstart + end_mask + 1) & 0x7f) | 0x80);
    else if (!(s->hblank_end_val & 0x40) && s->hblankstart + (((uint32_t) s->hblank_end_val - s->hblankstart) & 0x7f) < (uint32_t) s->htotal)
        s->hblank_end_val |= 0x80;
    if (s->split == 0x400)
        s->split = 0xffffff;
}

/* The extended CRTC registers at power-on and reset: 0, but CR39 FFh, interlace off, as every BIOS traced writes it
   at POST. */
void
nv_vga_extended_reset(svga_t *s)
{
    memset(&s->crtc[0x19], 0, sizeof(s->crtc) - 0x19);
    s->crtc[0x39] = 0xff;
}

/* CR39 other than FFh interlaces (nouveau, xf86-video-nv and rivafb write half the horizontal total there, FFh for
   "interlace off"): the vertical timings count a frame's lines and each field scans half of them, the odd field a row
   on, as the svga core's interlace does. */
static void
nv_vga_interlace(svga_t *s)
{
    s->interlace = s->crtc[0x39] != 0xff;
    if (!s->interlace)
        return;
    s->vtotal >>= 1;
    s->dispend >>= 1;
    s->vsyncstart >>= 1;
    s->vblankstart >>= 1;
    if (s->split != 0xffffff)
        s->split >>= 1;
}

/* The bytes a second scanout reads, which PGRAPH's memory shares, at `pixel_clock` Hz. */
static void
nv_vga_scanout_bandwidth(nv_t *d, double pixel_clock)
{
    const svga_t *s = &d->svga;

    d->scanout_bandwidth = 0;
    if (!(s->crtc[0x28] & 3) || s->scrblank || !(s->crtc[0x17] & 0x80) || !s->attr_palette_enable || s->htotal <= 0 || s->hdisp_time <= 0 || s->vtotal <= 0 || s->dispend <= 0)
        return;
    const uint64_t hactive = s->hdisp_time < s->htotal ? s->hdisp_time : s->htotal;
    const uint64_t vactive = s->dispend < s->vtotal ? s->dispend : s->vtotal;
    d->scanout_bandwidth   = (uint32_t) ((uint64_t) pixel_clock * ((s->bpp + 7) / 8) * hactive * vactive / ((uint64_t) s->htotal * s->vtotal));
}

/* The AR13 the attribute controller pans by: what was written in VGA scanout, nothing with CR28 selecting an extended
   pixel format. */
static uint8_t
nv_vga_panning(const nv_t *d)
{
    return (d->svga.crtc[0x28] & 3) ? 0 : d->ar13;
}

/* The bytes extended scanout starts past the start address, which counts dwords: AR13 bits 2:1. The RIVA 128's
   XFree86 driver writes the start's low two bits there, and the TNT BIOS's VBE display start its whole-byte pans. */
static unsigned
nv_vga_byte_panning(const nv_t *d)
{
    return (d->svga.crtc[0x28] & 3) ? (d->ar13 >> 1) & 3 : 0;
}

/* A frame's scanout starts: extended scanout moves on by its byte pan. Through a tile region the CRTC still fetches
   whole dwords through the tile map and drops the pan's bytes, so a pan of whole pixels stays in the start address's
   dword and the svga core pans each line by them (nv_vga_scanout_line); elsewhere the frame starts that many bytes on.
   With deferred 3D, the frame's bytes are synchronized. */
void
nv_vga_frame_start(svga_t *s)
{
    nv_t          *d     = s->priv;
    const unsigned pan   = nv_vga_byte_panning(d);
    const unsigned bytes = (s->bpp + 7) / 8;
    d->scanout_pan       = 0;
    if (d->scanout_remap && pan && !(pan % bytes))
        d->scanout_pan = (int) (pan / bytes) << nv_pixel_shift(d);
    else {
        s->memaddr += pan;
        s->memaddr_backup += pan;
    }
    if (d->chip->pvideo && d->chip->pvideo->frame)
        d->chip->pvideo->frame(d);
    if (nv_gfx3d_deferred(d))
        nv10_pcrtc_sync_scanout(s);
}

/* Vertical sync starts and the svga core has latched the start address. One the HSYNC selects (PCRTC_CONFIG bit 1)
   is latched at the frame's last line instead, by nv_vga_line. */
void
nv_vga_vsync(svga_t *s)
{
    nv_t *d          = s->priv;
    d->start_pending = nv_pcrtc_start_at_frame(d);
    if (!d->start_pending)
        nv_vga_frame_start(s);
}

/* The tiled aperture's scanout remap over the one the svga core picked: the core picks its own each time it
   recalculates the timings. */
void
nv_vga_scanout_remap(svga_t *s)
{
    const nv_t *d = s->priv;
    if (d->scanout_remap && !s->force_old_addr) {
        s->remap_required = 1;
        s->remap_func     = d->scanout_remap;
    }
}

void
nv_vga_recalctimings(nv_t *d)
{
    svga_recalctimings(&d->svga);
    nv_vga_scanout_remap(&d->svga);
}

/* The line the svga core draws next: the tiled aperture's remap, and its byte pan as the line's pel pan, over the 0
   the core latches from AR13 in extended scanout. */
void
nv_vga_scanout_line(svga_t *s)
{
    const nv_t *d = s->priv;
    nv_vga_scanout_remap(s);
    if (d->scanout_pan && d->scanout_remap) {
        s->scrollcache = d->scanout_pan;
        s->x_add       = s->left_overscan - s->scrollcache;
    }
}

/* Each scan line, once the svga core has counted it. At the frame's last line, a start address the HSYNC selects
   (latched at vertical sync then, or selected since) is latched for the frame that starts, as at vertical sync. */
void
nv_vga_line(svga_t *s)
{
    nv_t *d = s->priv;
    nv_vga_scanout_line(s);
    if (s->vc != s->vtotal)
        return;
    if (d->start_pending || nv_pcrtc_start_at_frame(d)) {
        uint32_t address = s->memaddr_latch + s->hblank_sub;
        if (s->interlace && s->oddeven)
            address += s->rowoffset << 1;
        if (!(s->adv_flags & FLAG_NO_SHIFT3))
            address <<= 2;
        s->memaddr = s->memaddr_backup = address;
        nv_vga_frame_start(s);
    }
    d->start_pending = 0;
}

/* A black line of the mode's width, for extended scanout with the screen off: the svga core's blank renderer counts
   the width in character clocks. */
static void
nv_vga_render_off(svga_t *s)
{
    const int line = s->displine + s->y_add;
    if (line < 0 || line >= 2048 || !s->monitor->target_buffer || !s->monitor->target_buffer->line[line])
        return;
    if (s->firstline_draw == 2000)
        s->firstline_draw = s->displine;
    s->lastline_draw = s->displine;
    const int origin = nv_scanout_origin(s);
    const int x      = MAX(origin, 0);
    const int width  = s->hdisp + origin - x;
    if (width > 0)
        memset(&s->monitor->target_buffer->line[line][x], 0, (size_t) width * sizeof(uint32_t));
}

/* A VGA mode's pixels a character clock, as the svga core counts them with the screen on: 9 in a text mode, 8 with
   SR01 bit 0 or in a graphics mode, twice that with the half dot clock (SR01 bit 3). */
static unsigned
nv_vga_character_width(const svga_t *s)
{
    const int text = !(s->gdcreg[6] & 1) && !(s->attrregs[0x10] & 1);
    return (text && !(s->seqregs[1] & 1) ? 9u : 8u) << ((s->seqregs[1] & 8) ? 1 : 0);
}

/* Direct-color pixels pass through the palette when GENERAL_CONTROL bit 4 says so; the identity leaves them as they
   are. */
static void
nv_vga_update_palette(nv_t *d)
{
    svga_t *s           = &d->svga;
    s->lut_map          = 0;
    d->direct_color_bpp = 0;
    if ((s->crtc[0x28] & 3) < 2 || !(d->ramdac_general & NV10_PRAMDAC_PALETTE))
        return;
    for (unsigned i = 0; i < 256 && !s->lut_map; i++)
        s->lut_map = s->pallook[i] != makecol32(i, i, i);
}

/* A 15 or 16 bpp pixel through the palette: each component, widened by repeating its top bits, indexes it
   (xf86-video-nv's MAKE_INDEX). */
static uint32_t
nv_vga_palette_color(svga_t *s, uint16_t color, uint8_t bpp)
{
    const unsigned green_bits = bpp == 15 ? 5 : 6;
    const unsigned red        = (color >> (5 + green_bits)) & 0x1f;
    const unsigned green      = (color >> 5) & ((1u << green_bits) - 1);
    const unsigned blue       = color & 0x1f;
    return svga_lookup_lut_ram(s, makecol32((red << 3) | (red >> 2), (green << (8 - green_bits)) | (green >> (2 * green_bits - 8)), (blue << 3) | (blue >> 2)));
}

/* Works out the colours for the depth and returns the pixel's. Out of line, so the per-pixel path below stays a few
   loads. */
static __attribute__((noinline)) uint32_t
nv_vga_build_direct_color(svga_t *s, nv_t *d, uint16_t color, uint8_t bpp)
{
    for (uint32_t c = 0; c < 0x10000; c++)
        d->direct_color[c] = nv_vga_palette_color(s, (uint16_t) c, bpp);
    d->direct_color_bpp = bpp;
    return d->direct_color[color];
}

/* A 15 or 16 bpp pixel as shown. Scanout converts every pixel of every frame, so with the palette in the path the
   colours for the depth are worked out at the first pixel after the palette or the depth changes. */
uint32_t
nv_vga_direct_color(svga_t *s, uint16_t color, uint8_t bpp)
{
    if (!s->lut_map)
        return bpp == 15 ? video_15to32[color] : video_16to32[color];
    nv_t *d = s->priv;
    if (d->direct_color_bpp != bpp)
        return nv_vga_build_direct_color(s, d, color, bpp);
    return d->direct_color[color];
}

/* CR28 changed: without an extended pixel format the svga core picks the VGA's renderer, which its depth decides: 8 bits,
   not what the extended mode before left. */
void
nv_vga_pixel_format_changed(svga_t *s)
{
    if (!(s->crtc[0x28] & 3))
        s->bpp = 8;
}

void
nv_vga_recalc(svga_t *s)
{
    nv_t *d = s->priv;
    nv_pcrtc_start_changed(d);
    const unsigned bank_shift   = s->chain4 || d->chip->vga_bank_planar_32k ? 15 : 13;
    s->read_bank                = (uint32_t) s->crtc[0x1e] << bank_shift;
    s->write_bank               = (uint32_t) s->crtc[0x1d] << bank_shift;
    const unsigned pixel_format = s->crtc[0x28] & 3;
    d->scanout_remap            = pixel_format && nv10_pfb_aperture_tiled(d) ? nv10_scanout_address : NULL;
    // The window and scanout agree: the video BIOS's VBE modes draw through the window into a tile region a driver
    // left on (71.84's full-screen DOS box) and are scanned out through it.
    s->translate_address = d->scanout_remap ? nv10_window_address : NULL;
    // Extended modes address video memory linearly, whatever CR14 and CR17 say: Detonator 6.50 leaves CR17 in word
    // mode at 32 bpp.
    s->fb_only = pixel_format != 0;
    nv_vga_update_palette(d);
    s->attrregs[0x13] = nv_vga_panning(d);
    // CR1A bits 7:6 turn the horizontal and vertical syncs off: DPMS standby, suspend and off (nouveau's
    // nv_crtc_dpms). With no sync the monitor shows nothing, nor with the DAC powered down (TEST_CONTROL bit 16).
    s->dpms = (s->crtc[0x1a] & 0xc0) != 0 || (d->ramdac_test_control & NV4_PRAMDAC_DAC_POWER_DOWN);
    // The svga core's own DPMS lines count the width in character clocks, which the model keeps in pixels.
    s->dpms_render = nv_vga_render_off;
    if (pixel_format)
        s->scrollcache = s->half_pixel = 0;
    if (pixel_format) {
        const int rgb555 = nv_pramdac_rgb555(d);
        s->lowres        = 0;
        s->bpp           = pixel_format == 1 ? 8 : pixel_format == 2 ? (rgb555 ? 15 : 16)
                                                                     : 32;
        s->render        = pixel_format == 1 ? svga_render_8bpp_highres : pixel_format == 2 ? (rgb555 ? svga_render_15bpp_highres : svga_render_16bpp_highres)
                                                                                            : svga_render_32bpp_highres;
        s->rowoffset |= (s->crtc[0x19] & 0xe0) << 3;
        // Eight pixels a character clock, whatever SR01 bit 3 says: ASUS's TNT2 and GeForce2 BIOSes set it in their
        // 320- and 400-wide modes, with a VPLL at half the 640-wide modes' rate already.
        if (!s->scrblank && (s->crtc[0x17] & 0x80) && s->dots_per_clock != 8) {
            s->hdisp          = s->hdisp / s->dots_per_clock * 8;
            s->dots_per_clock = 8;
        }
    }
    if (s->scrblank || !(s->crtc[0x17] & 0x80)) {
        // The screen is off (SR01 bit 5) or the CRTC stopped: black, at the mode's width, whose timing the monitor
        // still sees. The svga core left the width in character clocks, a size its DPMS state would keep.
        const unsigned dots = pixel_format ? 8 : nv_vga_character_width(s);
        s->hdisp *= dots;
        s->dots_per_clock = dots;
        s->render         = nv_vga_render_off;
    }
    if (d->chip->crtc_timing_extensions) {
        nv_vga_extend_timing(s);
        nv_vga_interlace(s);
    }
    const double frequency = nv_pramdac_pixel_clock(d);
    const int    vpll      = d->chip->pll_select_vpll ? (d->pll[3] & 0x10000) != 0 : (s->miscout & 8) != 0;
    if (vpll && frequency > 0.0)
        s->clock = cpuclock * (double) (1ULL << 32) / frequency;
    nv_vga_scanout_bandwidth(d, vpll && frequency > 0.0 ? frequency : ((s->miscout & 4) ? 28322000.0 : 25175000.0));
    d->line_pixels = s->hdisp;
}

/* NV4's real mode access: CR38 1 shows the signature, 3 the address, 5 reads and 7 writes through it. */
uint8_t
nv4_rma_in(nv_t *d, uint16_t port)
{
    svga_t        *s      = &d->svga;
    const unsigned window = s->crtc[0x38] & 0xf;
    const unsigned lane   = port & 3;
    if (window == 1)
        return 0x2b16d065u >> (lane * 8);
    if (window == 3)
        return d->rma_address >> (lane * 8);
    if (window == 5) {
        const uint32_t address = (d->rma_address & ~3u) + lane;
        const uint8_t  value   = address < NV4_APERTURE_SIZE ? nv_mmio_read_register(d, address) : s->vram[nv_pfb_aperture_address(d, address - NV4_APERTURE_SIZE)];
        if (d->trace_bus)
            always_log("NV MMIO R RMA off=%08x size=1 value=%02x\n", address, value);
        return value;
    }
    return 0;
}

void
nv4_rma_out(nv_t *d, uint16_t port, uint8_t value)
{
    svga_t        *s      = &d->svga;
    const unsigned window = s->crtc[0x38] & 0xf;
    const unsigned lane   = port & 3;
    const unsigned shift  = lane * 8;
    if (window == 3)
        d->rma_address = (d->rma_address & ~(0xffu << shift)) | ((uint32_t) value << shift);
    else if (window == 7) {
        d->rma_data = (d->rma_data & ~(0xffu << shift)) | ((uint32_t) value << shift);
        if (lane == 3) {
            const uint32_t address = d->rma_address & ~3u;
            if (d->trace)
                pclog("NV4 RMA WRITE %08x %08x\n", address, d->rma_data);
            if (d->trace_bus)
                always_log("NV MMIO W RMA off=%08x size=4 value=%08x\n", address, d->rma_data);
            if (address < NV4_APERTURE_SIZE)
                nv_mmio_write(d, address, d->rma_data);
            else {
                const uint32_t offset = nv_pfb_aperture_address(d, address - NV4_APERTURE_SIZE);
                if (!nv_pfb_write_protected(d, offset))
                    nv_pfb_vram_writel(d, offset, d->rma_data);
            }
        }
    }
}

/* The standard CRTC registers, 00h-18h, as a VGA's data port has them: CR11 bit 7 protects 00h-07h but for CR07's
   line compare bit, and a start address write moves the latch the next frame starts at. */
static void
nv_vga_crtc_write(svga_t *s, uint8_t value)
{
    if ((s->crtcreg < 7) && (s->crtc[0x11] & 0x80))
        return;
    if ((s->crtcreg == 7) && (s->crtc[0x11] & 0x80))
        value = (s->crtc[7] & ~0x10) | (value & 0x10);
    const uint8_t old   = s->crtc[s->crtcreg];
    s->crtc[s->crtcreg] = value;
    if ((old == value) || ((s->crtcreg >= 0xe) && (s->crtcreg <= 0x10)))
        return;
    if ((s->crtcreg == 0xc) || (s->crtcreg == 0xd)) {
        s->fullchange    = 3;
        s->memaddr_latch = ((s->crtc[0xc] << 8) | s->crtc[0xd]) + ((s->crtc[8] & 0x60) >> 5);
    } else {
        s->fullchange = s->monitor->mon_changeframecount;
        nv_vga_recalctimings(s->priv);
    }
}

/* The scan line on CR34-35, the attribute controller's flip-flop on CR24 bit 7 and its index on CR26 (envytools
   nv_vga.xml AR_STATE and ARX), CR1F's lock state, and without DDC CR3E reading back the lines CR3F drives. */
static int
nv_vga_extended_in(nv_t *d, uint8_t index, uint8_t *value)
{
    const svga_t *s = &d->svga;

    if (d->chip->crtc_attribute_state && (index == 0x24 || index == 0x26)) {
        *value = index == 0x24 ? (uint8_t) ((s->crtc[0x24] & 0x7f) | ((s->attrff & 1) << 7))
                               : (uint8_t) (s->attraddr | s->attr_palette_enable);
        return 1;
    }
    if (d->chip->crtc_scanline && (index == 0x34 || index == 0x35)) {
        *value = index == 0x34 ? (uint8_t) s->displine : (uint8_t) ((s->displine >> 8) & 7);
        return 1;
    }
    if (d->chip->crtc_lock == NV_CRTC_LOCK_CR1F && index == 0x1f) {
        *value = (uint8_t) d->crtc_unlocked;
        return 1;
    }
    if (!d->chip->ddc && index == 0x3e) {
        *value = (uint8_t) ((((s->crtc[0x3f] >> 4) & 1) << 3) | (((s->crtc[0x3f] >> 5) & 1) << 2));
        return 1;
    }
    return 0;
}

/* Whether the extended CRTC registers take writes: SR06 or CR1F unlocked for writing, or no lock. */
static int
nv_vga_extended_writable(const nv_t *d)
{
    switch (d->chip->crtc_lock) {
        case NV_CRTC_LOCK_SR06:
            return d->crtc_unlocked;
        case NV_CRTC_LOCK_CR1F:
            return d->crtc_unlocked == 3;
        default:
            return 1;
    }
}

uint8_t
nv_vga_in(uint16_t port, void *priv)
{
    nv_t   *d = priv;
    svga_t *s = &d->svga;
    if (port >= 0x3d0 && port <= 0x3d3)
        return d->chip->crtc_lock == NV_CRTC_LOCK_SR06 && !d->crtc_unlocked ? 0xff : d->chip->rma_in(d, port);
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return 0xff;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3c5 && d->chip->crtc_lock == NV_CRTC_LOCK_SR06 && s->seqaddr == 6)
        return d->crtc_unlocked ? 1 : 0;
    if (port == 0x3d4)
        return s->crtcreg;
    if (port == 0x3d5) {
        uint8_t value;
        if (s->crtcreg >= 0x19 && d->chip->crtc_lock == NV_CRTC_LOCK_SR06 && !d->crtc_unlocked)
            return 0;
        if (s->crtcreg >= 0x19 && nv_vga_extended_in(d, s->crtcreg, &value))
            return value;
        void *ddc_gpio = s->crtcreg == 0x3e ? d->ddc_gpio : s->crtcreg == 0x36 ? d->secondary_ddc_gpio
                                                                               : NULL;
        if (ddc_gpio)
            return (i2c_gpio_get_scl(ddc_gpio) << 2) | (i2c_gpio_get_sda(ddc_gpio) << 3);
        return s->crtc[s->crtcreg];
    }
    if (port == 0x3c1 && (s->attraddr & 0x1f) == 0x13)
        return d->ar13;
    return svga_in(port, s);
}

void
nv_vga_out(uint16_t port, uint8_t value, void *priv)
{
    nv_t   *d = priv;
    svga_t *s = &d->svga;
    // Every port write; an attribute write adds the index and the flip-flop it meets (FF=0: this byte is an index).
    if (d->trace && port == 0x3c0)
        pclog("NV VGA OUT %04x %02x CR=%02x SR=%02x AR=%02x FF=%d\n", port, value, s->crtcreg, s->seqaddr, s->attraddr,
              s->attrff & 1);
    else if (d->trace)
        pclog("NV VGA OUT %04x %02x CR=%02x SR=%02x\n", port, value, s->crtcreg, s->seqaddr);
    if (port >= 0x3d0 && port <= 0x3d3) {
        if (d->chip->crtc_lock != NV_CRTC_LOCK_SR06 || d->crtc_unlocked)
            d->chip->rma_out(d, port, value);
        return;
    }
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3c5 && d->chip->crtc_lock == NV_CRTC_LOCK_SR06 && s->seqaddr == 6)
        d->crtc_unlocked = value == 0x57;
    else if (port == 0x3d4)
        s->crtcreg = value;
    else if (port == 0x3d5) {
        if (s->crtcreg == 0x1f && d->chip->crtc_lock == NV_CRTC_LOCK_CR1F) {
            d->crtc_unlocked = value == 0x57 ? 3 : value == 0x75 ? 1
                                                                 : 0;
            return;
        }
        if (s->crtcreg >= 0x19 && !nv_vga_extended_writable(d))
            return;
        if (s->crtcreg < 0x19) {
            nv_vga_crtc_write(s, value);
            if (s->crtcreg == 0x0c || s->crtcreg == 0x0d)
                nv_pcrtc_start_changed(d);
        } else {
            s->crtc[s->crtcreg] = value;
            if (s->crtcreg == 0x28)
                nv_vga_pixel_format_changed(s);
            else if (s->crtcreg == 0x1c)
                nv_device_update_vga_window(d);
            if (d->chip->cursor && (s->crtcreg == 0x2f || s->crtcreg == 0x30 || s->crtcreg == 0x31)) {
                nv10_cursor_crtc_write(d, s->crtcreg);
                return;
            }
            if (((d->chip->cursor_ramin || d->chip->cursor_crtc) && (s->crtcreg == 0x30 || s->crtcreg == 0x31)) || (d->chip->cursor_crtc && s->crtcreg == 0x2f)) {
                nv10_cursor_update(d);
                return;
            }
            void *ddc_gpio = s->crtcreg == 0x3f ? d->ddc_gpio : s->crtcreg == 0x37 ? d->secondary_ddc_gpio
                                                                                   : NULL;
            if (ddc_gpio)
                i2c_gpio_set(ddc_gpio, !!(value & 0x20), !!(value & 0x10));
            else if (s->crtcreg != 0x38 && s->crtcreg != 0x3e)
                nv_vga_recalctimings(d);
        }
    } else if ((port == 0x3c0 || port == 0x3c1) && s->attrff && (s->attraddr & 0x1f) == 0x13) {
        d->ar13 = value;
        svga_out(port, nv_vga_panning(d), s);
        nv_vga_scanout_remap(s);
    } else {
        svga_out(port, value, s);
        nv_vga_scanout_remap(s);
        if (port == 0x3c9)
            nv_vga_update_palette(d);
    }
}
