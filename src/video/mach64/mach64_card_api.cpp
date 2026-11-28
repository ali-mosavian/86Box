/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          C interface to the Mach64 card.
 */
#include "mach64_card_api.h"

#include "mach64_card.h"
#include "mach64_crtc.h"
#include "mach64_regs.h"
#include "mach64_vga.h"

using namespace Mach64;

namespace {

const uint32_t kBlockSize = 0x400;
const uint32_t kVgaPage   = 0x8000; /* MEM_VGA_WP_SEL / MEM_VGA_RP_SEL granularity */

/* Sparse I/O index (port bits 14:10) to block 0 index. */
const uint8_t kSparseToBlock[32] = {
    CRTC_H_TOTAL_DISP, CRTC_H_SYNC_STRT_WID, CRTC_V_TOTAL_DISP, CRTC_V_SYNC_STRT_WID,
    CRTC_VLINE_CRNT_VLINE, CRTC_OFF_PITCH, CRTC_INT_CNTL, CRTC_GEN_CNTL,
    OVR_CLR, OVR_WID_LEFT_RIGHT, OVR_WID_TOP_BOTTOM, CUR_CLR0,
    CUR_CLR1, CUR_OFFSET, CUR_HORZ_VERT_POSN, CUR_HORZ_VERT_OFF,
    SCRATCH_REG0, SCRATCH_REG1, CLOCK_CNTL, BUS_CNTL,
    MEM_CNTL, MEM_VGA_WP_SEL, MEM_VGA_RP_SEL, DAC_REGS,
    DAC_CNTL, GEN_TEST_CNTL, CONFIG_CNTL, CONFIG_CHIP_ID,
    CONFIG_STAT0, CONFIG_STAT1, GP_IO, CRTC_H_TOTAL_DISP
};

const Model kModels[] = { Model::RagePro };

/* Byte lanes of a sub-dword access to a dword register. */
uint32_t
ByteMask(uint32_t offset, int width)
{
    return (width >= 4 ? 0xFFFFFFFFu : ((1u << (width * 8)) - 1u)) << ((offset & 3u) * 8);
}

bool
IsDisplayRegister(unsigned int index)
{
    switch (index) {
        case CRTC_H_TOTAL_DISP:
        case CRTC_H_SYNC_STRT_WID:
        case CRTC_V_TOTAL_DISP:
        case CRTC_V_SYNC_STRT_WID:
        case CRTC_OFF_PITCH:
        case CRTC_GEN_CNTL:
        case CLOCK_CNTL:
        case CUR_CLR0:
        case CUR_CLR1:
        case CUR_OFFSET:
        case CUR_HORZ_VERT_POSN:
        case CUR_HORZ_VERT_OFF:
        case GEN_TEST_CNTL:
            return true;
        default:
            return false;
    }
}

bool
IsDecodingRegister(unsigned int index)
{
    switch (index) {
        case CRTC_GEN_CNTL: /* the VGA DAC ports follow the display */
        case BUS_CNTL:
        case CONFIG_CNTL:
        case MEM_VGA_WP_SEL:
        case MEM_VGA_RP_SEL:
        case DAC_CNTL:
            return true;
        default:
            return false;
    }
}

} // namespace

/* The card and what its host supplies through the C callbacks. */
struct mach64_card_t final : public CardHost {
    mach64_card_t(Model model, const mach64_card_host_t &h, bool gpu)
        : host(h)
        , card(model, *this, Gfx3D::RendererFactoryFor(gpu ? Gfx3D::Backend::OpenGL : Gfx3D::Backend::Software))
    {
    }

    unsigned int scanline() override
    {
        return host.scanline(host.priv);
    }
    bool verticalBlanking() override
    {
        return host.vertical_blanking(host.priv) != 0;
    }
    uint8_t readDac(unsigned int rs) override
    {
        return host.dac_read(host.priv, rs);
    }
    void writeDac(unsigned int rs, uint8_t value) override
    {
        host.dac_write(host.priv, rs, value);
    }
    bool dac8Bit() override
    {
        return host.dac_8bit(host.priv) != 0;
    }
    void setDac8Bit(bool enable) override
    {
        host.set_dac_8bit(host.priv, enable);
    }
    /* The register is what the display runs: the guest's own BIOS programs it. */
    uint32_t displayOffPitch(uint32_t written) override
    {
        return written;
    }
    void registerWritten(unsigned int index) override
    {
        if (IsDisplayRegister(index))
            host.display_changed(host.priv);
        if (IsDecodingRegister(index))
            host.decoding_changed(host.priv);
    }
    void setInterrupt(bool asserted) override
    {
        host.set_interrupt(host.priv, asserted);
    }
    const uint32_t *palette() override
    {
        return host.palette(host.priv);
    }
    void drawingDeferred() override
    {
        host.drawing_deferred(host.priv);
    }
    /* Scan-out renders each line as it is displayed, so a frame is out by vertical blank. */
    void finishFrame() override
    {
    }
    bool busMasterEnabled() override
    {
        return host.bus_master_enabled(host.priv) != 0;
    }
    uint32_t readSystem(uint32_t addr) override
    {
        return host.read_system(host.priv, addr);
    }
    void writeSystem(uint32_t addr, uint32_t value) override
    {
        host.write_system(host.priv, addr, value);
    }

    /* Register index at in_window bytes into a window whose register blocks end it: block 0 last, block 1 below
       it when BUS_EXT_REG_EN is set. */
    int topBlockIndex(uint32_t in_window, uint32_t window_size) const
    {
        const uint32_t block0 = window_size - kBlockSize;
        const uint32_t block1 = window_size - 2 * kBlockSize;

        if (in_window >= block0 && in_window < window_size)
            return (int) ((in_window - block0) >> 2);
        if (card.chip().hasBlock1() && (card.reg(BUS_CNTL) & BUS_EXT_REG_EN) && in_window >= block1 && in_window < block0)
            return (int) (0x100 + ((in_window - block1) >> 2));
        return -1;
    }

    uint32_t apertureSize() const
    {
        if (card.chip().generation == Generation::GX && (card.reg(CONFIG_CNTL) & MEM_AP_SIZE_MASK) == 1u)
            return 4u << 20;
        return 8u << 20;
    }

    mach64_card_host_t host;
    Card               card;
    VgaExtensions      vga;
};

mach64_card_t *
mach64_card_create(mach64_model_t model, const mach64_card_host_t *host, int gpu)
{
    return new mach64_card_t(kModels[model], *host, gpu != 0);
}

void
mach64_card_close(mach64_card_t *card)
{
    delete card;
}

void
mach64_card_reset(mach64_card_t *card, uint8_t *vram, uint32_t size)
{
    card->card.reset(vram, size);
}

void
mach64_card_chip(const mach64_card_t *card, mach64_chip_t *chip)
{
    const ChipInfo &info = card->card.chip();

    chip->name             = info.name;
    chip->pci_device       = info.pci_device;
    chip->revision         = (uint8_t) (info.config_chip_id >> 24);
    chip->has_aux_aperture = info.hasAuxAperture();
    chip->has_block_io     = info.hasBlockIO();
    chip->has_sparse_io    = info.hasSparseIO();
    chip->has_bus_master   = info.hasBusMaster();
}

void
mach64_card_display(const mach64_card_t *card, mach64_display_t *display)
{
    const Display d = DescribeDisplay(card->card);

    display->extended    = d.extended;
    display->blanked     = d.blanked;
    display->bpp         = d.bpp;
    display->h_total     = d.h_total;
    display->h_disp      = d.h_disp;
    display->v_total     = d.v_total;
    display->v_disp      = d.v_disp;
    display->v_sync      = d.v_sync;
    display->interlaced  = d.interlaced;
    display->double_scan = d.double_scan;
    display->vga_full_memory = d.vga_full_memory;
    display->start       = d.start;
    display->pitch       = d.pitch;
    display->pixel_clock = d.pixel_clock;
    display->low_nibble_first = d.low_nibble_first;
    for (unsigned i = 0; i < 4; i++)
        display->vga_clock[i] = d.vga_clock[i];
}

void
mach64_card_decoding(const mach64_card_t *card, mach64_decoding_t *decoding)
{
    const Card    &c  = card->card;
    const uint32_t rp = c.reg(MEM_VGA_RP_SEL);
    const uint32_t wp = c.reg(MEM_VGA_WP_SEL);

    decoding->aperture_size     = card->apertureSize();
    decoding->vga_aperture      = (c.reg(CONFIG_CNTL) & CFG_MEM_VGA_AP_EN) != 0;
    decoding->vga_read_page[0]  = (rp & 0xFFFFu) * kVgaPage;
    decoding->vga_read_page[1]  = (rp >> 16) * kVgaPage;
    decoding->vga_write_page[0] = (wp & 0xFFFFu) * kVgaPage;
    decoding->vga_write_page[1] = (wp >> 16) * kVgaPage;
    decoding->vga_dac           = !DescribeDisplay(c).extended || (c.reg(DAC_CNTL) & DAC_VGA_ADR_EN);
    decoding->rom_enabled       = !(c.reg(BUS_CNTL) & BUS_ROM_DIS);
}

void
mach64_card_cursor(mach64_card_t *card, mach64_cursor_t *cursor)
{
    const Cursor c = DescribeCursor(card->card, card->palette());

    cursor->enabled = c.enabled;
    cursor->x       = c.x;
    cursor->y       = c.y;
    cursor->width   = kCursorSize - c.h_off;
    cursor->height  = kCursorSize - c.v_off;
}

void
mach64_card_overlay(const mach64_card_t *card, mach64_overlay_t *overlay)
{
    const OverlayFrame f = card->card.overlayFrame();

    overlay->enabled = f.enabled;
    overlay->x       = f.x0;
    overlay->y       = f.y0;
    overlay->width   = f.enabled ? f.x1 - f.x0 + 1 : 0;
    overlay->height  = f.enabled ? f.y1 - f.y0 + 1 : 0;
}

uint32_t
mach64_card_read(mach64_card_t *card, unsigned int index, uint32_t offset, int width)
{
    const uint32_t mask = ByteMask(offset, width);

    return (card->card.readRegister(index, mask) & mask) >> ((offset & 3u) * 8);
}

void
mach64_card_write(mach64_card_t *card, unsigned int index, uint32_t offset, uint32_t val, int width)
{
    card->card.writeRegister(index, val << ((offset & 3u) * 8), ByteMask(offset, width));
}

int
mach64_card_sparse_index(const mach64_card_t *card, uint16_t port)
{
    return card->card.chip().hasSparseIO() ? kSparseToBlock[(port >> 10) & 0x1Fu] : -1;
}

/* The Rage II and later can drop the registers from the aperture with BUS_APER_REG_DIS. */
int
mach64_card_aperture_index(const mach64_card_t *card, uint32_t offset)
{
    const uint32_t size = card->apertureSize();

    if (card->card.chip().generation >= Generation::GTB && (card->card.reg(BUS_CNTL) & BUS_APER_REG_DIS))
        return -1;
    return card->topBlockIndex(offset & (size - 1), size);
}

int
mach64_card_vga_window_index(const mach64_card_t *card, uint32_t offset)
{
    if (!(card->card.reg(CONFIG_CNTL) & CFG_MEM_VGA_AP_EN))
        return -1;
    return card->topBlockIndex(offset, 0x10000);
}

/* Block 1 at 0, block 0 at 400h. */
int
mach64_card_aux_index(const mach64_card_t *card, uint32_t offset)
{
    if (!card->card.chip().hasAuxAperture() || offset >= 2 * kBlockSize)
        return -1;
    return (int) (offset < kBlockSize ? 0x100 + (offset >> 2) : (offset - kBlockSize) >> 2);
}

void
mach64_card_aperture_moved(mach64_card_t *card, uint32_t base)
{
    card->card.apertureMoved(base);
}

uint8_t
mach64_card_ati_index(const mach64_card_t *card)
{
    return card->vga.index();
}

void
mach64_card_set_ati_index(mach64_card_t *card, uint8_t index)
{
    card->vga.setIndex(index);
}

uint8_t
mach64_card_ati_read(mach64_card_t *card)
{
    return card->vga.read(card->host.scanline(card->host.priv));
}

void
mach64_card_ati_write(mach64_card_t *card, uint8_t val)
{
    card->vga.write(val);
}

void
mach64_card_scanline_started(mach64_card_t *card, unsigned int line)
{
    card->card.scanlineStarted(line);
}

void
mach64_card_vblank_started(mach64_card_t *card)
{
    card->card.verticalBlankStarted();
}

void
mach64_card_synchronize(mach64_card_t *card)
{
    card->card.engine3D().synchronize();
}

int
mach64_card_synchronize_scan_out(mach64_card_t *card)
{
    Engine3D     &engine  = card->card.engine3D();
    const Display display = DescribeDisplay(card->card);

    if (!display.extended) {
        engine.synchronize();
        return 0;
    }
    const Span frame   = DisplayedBytes(display);
    bool       waiting = engine.synchronize(frame.offset, frame.size);
    const Cursor cursor = DescribeCursor(card->card, card->palette());
    if (waiting && cursor.enabled)
        waiting = engine.synchronize(cursor.offset, kCursorBytes);
    const Span overlay = OverlayBytes(card->card.overlayFrame());
    if (waiting && overlay.size)
        waiting = engine.synchronize(overlay.offset, overlay.size);
    return waiting;
}

void
mach64_card_draw_overlay(const mach64_card_t *card, uint32_t *line, unsigned int y, unsigned int width)
{
    const Card &c = card->card;

    DrawOverlayLine(c.overlayFrame(), DescribeDisplay(c), c.vram(), c.memorySize() - 1u, line, y, width);
}

void
mach64_card_draw_cursor(mach64_card_t *card, uint32_t *line, unsigned int y, unsigned int width)
{
    const Card &c = card->card;

    DrawCursorLine(DescribeCursor(c, card->palette()), c.vram(), c.memorySize() - 1u, line, y, width);
}
