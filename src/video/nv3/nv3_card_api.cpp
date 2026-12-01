/* NV3 core adapter for 86Box. GPL-2.0-or-later. */
#include "nv3_card_api.h"
#include "nv3_card.h"

struct nv3_card_t : Nv3::Host {
    nv3_host_t host;
    Nv3::Card  core;
    explicit nv3_card_t(const nv3_host_t &h, bool gpu)
        : host(h)
        , core(*this, Gfx3D::RendererFactoryFor(gpu ? Gfx3D::Backend::OpenGL : Gfx3D::Backend::Software))
    {
    }
    void     setInterrupt(bool v) override { host.interrupt(host.priv, v); }
    uint64_t nanoseconds() override { return host.time_ns(host.priv); }
    uint8_t  portRead(uint16_t p) override { return host.port_read(host.priv, p); }
    void     portWrite(uint16_t p, uint8_t v) override { host.port_write(host.priv, p, v); }
    uint32_t configRead(uint8_t p, unsigned n) override { return host.config_read(host.priv, p, n); }
    void     configWrite(uint8_t p, unsigned n, uint32_t v) override { host.config_write(host.priv, p, n, v); }
    uint8_t  systemRead(uint32_t a) override { return host.system_read(host.priv, a); }
    void     systemReadBlock(uint32_t a, uint8_t *dest, uint32_t bytes) override
    {
        host.system_read_block(host.priv, a, dest, bytes);
    }
    void     systemWrite(uint32_t a, uint8_t v) override { host.system_write(host.priv, a, v); }
    uint8_t  romRead(uint32_t a) override { return host.rom_read(host.priv, a); }
    void     displayChanged() override { host.display_changed(host.priv); }
    void     banksChanged() override { displayChanged(); }
    void     scheduleTimer(uint64_t ns) override { host.schedule(host.priv, ns); }
};
extern "C" {
nv3_card_t *
nv3_card_create(const nv3_host_t *h, int zx, uint8_t *vram, uint32_t size, int gpu)
{
    auto *c = new nv3_card_t(*h, gpu);
    c->core.configure(zx, vram, size);
    c->core.reset();
    return c;
}
uint32_t
nv3_card_ramin_read(nv3_card_t *c, uint32_t offset)
{
    return c->core.ramin().read32(offset);
}
void
nv3_card_destroy(nv3_card_t *c)
{
    delete c;
}
void
nv3_card_synchronize(nv3_card_t *c)
{
    c->core.pgraph().flush3D();
}
uint32_t
nv3_card_read(nv3_card_t *c, int bar, uint32_t a, unsigned n)
{
    return bar ? c->core.bar1Read(a, n) : c->core.read(a, n);
}
void
nv3_card_write(nv3_card_t *c, int bar, uint32_t a, uint32_t v, unsigned n)
{
    if (bar)
        c->core.bar1Write(a, v, n);
    else
        c->core.write(a, v, n);
}
uint8_t
nv3_card_port_read(nv3_card_t *c, uint16_t p, uint8_t crtc_index, unsigned scanline)
{
    auto &r = c->core.ramdac();
    if (p == 0x3c5)
        return r.readLock();
    if (p == 0x3d5)
        return r.readCrtc(crtc_index, scanline);
    return c->core.rmaPortRead(p);
}
int
nv3_card_port_write(nv3_card_t *c, uint16_t p, uint8_t crtc_index, uint8_t v)
{
    auto &r = c->core.ramdac();
    if (p == 0x3c5) {
        r.writeLock(v);
        return 1;
    }
    if (p == 0x3d5) {
        r.writeCrtc(crtc_index, v);
        c->displayChanged();
        return 1;
    }
    if (p >= 0x3d0 && p <= 0x3d3 && c->core.rmaEnabled()) {
        c->core.rmaPortWrite(p, v);
        return 1;
    }
    return 0;
}
void
nv3_card_set_scanout_bandwidth(nv3_card_t *c, uint32_t bytes_per_second)
{
    c->core.pgraph().setScanoutBandwidth(bytes_per_second);
}
void
nv3_card_untimed(nv3_card_t *c)
{
    c->core.pgraph().setMemoryClock({});
}
void
nv3_card_display(nv3_card_t *c, nv3_display_t *d, uint32_t clock)
{
    const auto &r     = c->core.ramdac();
    d->start_high     = r.startHigh();
    d->offset_high    = r.offsetHigh();
    d->read_bank      = r.readBank();
    d->write_bank     = r.writeBank();
    d->pixel_clock    = r.pixelClock(clock);
    d->depth          = r.depth();
    d->rgb565         = r.rgb565();
    d->dac8           = r.dac8bit();
    d->cursor_enabled = r.cursorEnabled();
    d->cursor_y       = int(r.read(Nv3::PRAMDAC_CURSOR_POS) << 4) >> 20;
    d->extra          = r.crtc(Nv3::CR_EXTRA);
    d->hextra         = r.crtc(Nv3::CR_HEXTRA);
}
void
nv3_card_cursor(nv3_card_t *c, uint8_t *line, int y, unsigned width)
{
    c->core.ramdac().drawCursorLine(line, y, width, 4);
}
void
nv3_card_vblank(nv3_card_t *c, uint32_t offset, uint32_t size)
{
    c->core.vblank(offset, size);
}

void
nv3_card_synchronize_scanout(nv3_card_t *c, uint32_t offset, uint32_t size)
{
    c->core.synchronizeScanout(offset, size);
}
void
nv3_card_timer(nv3_card_t *c)
{
    c->core.timerEvent();
}
}
