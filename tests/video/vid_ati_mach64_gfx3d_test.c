/* Regressions for how the Gfx3D Rage Pro device drives the SVGA core: dropped CRTC port writes left the
   card without a picture, a frame-start hook that never ran left 3D drawing out of video memory, and VGA
   address remapping scrambled the accelerator display; 4 MB by default was too little for 32 bpp games. VGA
   modes ran at a fixed 25 or 28 MHz whatever the PLL's VCLK0-3 held. Sparse I/O stayed decoded beside block
   I/O, over COM4's 2ECh-2EFh. 4 bpp accelerator modes showed nothing. */
#undef NDEBUG
#include <assert.h>
#include "../../src/video/vid_ati_mach64_gfx3d.c"
#include <86box/vid_svga_render_remap.h>

double    cpuclock = 300000000.0;
int       monitor_index_global;
monitor_t test_monitor = { .mon_changeframecount = 2 };

static char             card_storage;
static mach64_display_t display;
static int              scan_out_syncs;
static int              com4_handlers; /* decoders installed at 2ECh */
static uint8_t          crtc_written = 0xff;
static uint8_t          crtc_written_index = 0xff;

/* The card: a display the test describes, and a count of scan-out synchronizations. */
mach64_card_t *mach64_card_create(UNUSED(mach64_model_t model), UNUSED(const mach64_card_host_t *host), UNUSED(int gpu)) { return (mach64_card_t *) &card_storage; }
void mach64_card_close(UNUSED(mach64_card_t *card)) { }
void mach64_card_reset(UNUSED(mach64_card_t *card), UNUSED(uint8_t *vram), UNUSED(uint32_t size)) { }
void mach64_card_chip(UNUSED(const mach64_card_t *card), mach64_chip_t *chip) { memset(chip, 0, sizeof(*chip)); chip->has_sparse_io = chip->has_block_io = 1; }
void mach64_card_display(UNUSED(const mach64_card_t *card), mach64_display_t *d) { *d = display; }
void mach64_card_decoding(UNUSED(const mach64_card_t *card), mach64_decoding_t *d) { memset(d, 0, sizeof(*d)); }
void mach64_card_cursor(UNUSED(mach64_card_t *card), mach64_cursor_t *c) { memset(c, 0, sizeof(*c)); }
uint32_t mach64_card_read(UNUSED(mach64_card_t *card), UNUSED(unsigned int index), UNUSED(uint32_t offset), UNUSED(int width)) { return 0; }
void mach64_card_write(UNUSED(mach64_card_t *card), UNUSED(unsigned int index), UNUSED(uint32_t offset), UNUSED(uint32_t val), UNUSED(int width)) { }
int mach64_card_sparse_index(UNUSED(const mach64_card_t *card), UNUSED(uint16_t port)) { return -1; }
int mach64_card_aperture_index(UNUSED(const mach64_card_t *card), UNUSED(uint32_t offset)) { return -1; }
int mach64_card_vga_window_index(UNUSED(const mach64_card_t *card), UNUSED(uint32_t offset)) { return -1; }
int mach64_card_aux_index(UNUSED(const mach64_card_t *card), UNUSED(uint32_t offset)) { return -1; }
void mach64_card_aperture_moved(UNUSED(mach64_card_t *card), UNUSED(uint32_t base)) { }
uint8_t mach64_card_ati_index(UNUSED(const mach64_card_t *card)) { return 0; }
void mach64_card_set_ati_index(UNUSED(mach64_card_t *card), UNUSED(uint8_t index)) { }
uint8_t mach64_card_ati_read(UNUSED(mach64_card_t *card)) { return 0; }
void mach64_card_ati_write(UNUSED(mach64_card_t *card), UNUSED(uint8_t val)) { }
void mach64_card_scanline_started(UNUSED(mach64_card_t *card), UNUSED(unsigned int line)) { }
void mach64_card_vblank_started(UNUSED(mach64_card_t *card)) { }
void mach64_card_synchronize(UNUSED(mach64_card_t *card)) { }
int mach64_card_synchronize_scan_out(UNUSED(mach64_card_t *card)) { scan_out_syncs++; return 0; }
void mach64_card_draw_cursor(UNUSED(mach64_card_t *card), UNUSED(uint32_t *line), UNUSED(unsigned int y), UNUSED(unsigned int width)) { }
void mach64_card_overlay(UNUSED(const mach64_card_t *card), mach64_overlay_t *o) { memset(o, 0, sizeof(*o)); }
void mach64_card_draw_overlay(UNUSED(const mach64_card_t *card), UNUSED(uint32_t *line), UNUSED(unsigned int y), UNUSED(unsigned int width)) { }

/* The SVGA core: what init installs, and the CRTC data port. */
int
svga_init(UNUSED(const device_t *info), svga_t *svga, void *priv, int memsize,
          void (*recalctimings_ex)(struct svga_t *svga),
          UNUSED(uint8_t (*video_in)(uint16_t addr, void *priv)),
          UNUSED(void (*video_out)(uint16_t addr, uint8_t val, void *priv)),
          void (*hwcursor_draw)(struct svga_t *svga, int displine),
          UNUSED(void (*overlay_draw)(struct svga_t *svga, int displine)))
{
    svga->priv             = priv;
    svga->monitor          = &test_monitor;
    svga->recalctimings_ex = recalctimings_ex;
    svga->hwcursor_draw    = hwcursor_draw;
    svga->vram             = calloc(1, memsize);
    svga->vram_max         = memsize;
    svga->vram_mask        = memsize - 1;
    svga->miscout          = 1;
    return 0;
}
void svga_crtc_write(svga_t *svga, uint8_t val) { crtc_written_index = svga->crtcreg; crtc_written = val; }
uint8_t svga_crtc_read(UNUSED(const svga_t *svga)) { return 0x5a; }
void svga_recalctimings(svga_t *svga) { svga->recalctimings_ex(svga); svga_recalc_remap_func(svga); }
void svga_close(svga_t *svga) { free(svga->vram); }
void svga_out(UNUSED(uint16_t addr), UNUSED(uint8_t val), UNUSED(void *priv)) { }
uint8_t svga_in(UNUSED(uint16_t addr), UNUSED(void *priv)) { return 0xff; }
uint8_t svga_read(UNUSED(uint32_t addr), UNUSED(void *priv)) { return 0xff; }
uint16_t svga_readw(UNUSED(uint32_t addr), UNUSED(void *priv)) { return 0xffff; }
uint32_t svga_readl(UNUSED(uint32_t addr), UNUSED(void *priv)) { return 0xffffffff; }
void svga_write(UNUSED(uint32_t addr), UNUSED(uint8_t val), UNUSED(void *priv)) { }
void svga_writew(UNUSED(uint32_t addr), UNUSED(uint16_t val), UNUSED(void *priv)) { }
void svga_writel(UNUSED(uint32_t addr), UNUSED(uint32_t val), UNUSED(void *priv)) { }
void svga_set_ramdac_type(UNUSED(svga_t *svga), UNUSED(int type)) { }
void svga_render_blank(UNUSED(svga_t *svga)) { }
void svga_render_8bpp_clone_highres(UNUSED(svga_t *svga)) { }
void svga_render_15bpp_highres(UNUSED(svga_t *svga)) { }
void svga_render_16bpp_highres(UNUSED(svga_t *svga)) { }
void svga_render_24bpp_highres(UNUSED(svga_t *svga)) { }
void svga_render_32bpp_highres(UNUSED(svga_t *svga)) { }

/* The rest of the machine. */
/* The device's own defaults, as a fresh configuration gives them. */
int
device_get_config_int(const char *name)
{
    for (const device_config_t *c = mach64_gfx3d_config; c->name; c++)
        if (!strcmp(c->name, name))
            return c->default_int;
    return 0;
}
int rom_init(UNUSED(rom_t *rom), UNUSED(const char *fn), UNUSED(uint32_t address), UNUSED(int size), UNUSED(int mask), UNUSED(int file_offset), UNUSED(uint32_t flags)) { return 0; }
int rom_present(UNUSED(const char *fn)) { return 1; }
void video_inform_monitor(UNUSED(int type), UNUSED(const video_timings_t *ptr), UNUSED(int monitor_index)) { }
void sub_cycles(UNUSED(int c)) { }
uint32_t mem_readl_phys(UNUSED(uint32_t addr)) { return 0; }
void mem_writel_phys(UNUSED(uint32_t addr), UNUSED(uint32_t val)) { }
void mem_mapping_add(UNUSED(mem_mapping_t *map), UNUSED(uint32_t base), UNUSED(uint32_t size),
                     UNUSED(uint8_t (*read_b)(uint32_t addr, void *priv)), UNUSED(uint16_t (*read_w)(uint32_t addr, void *priv)),
                     UNUSED(uint32_t (*read_l)(uint32_t addr, void *priv)), UNUSED(void (*write_b)(uint32_t addr, uint8_t val, void *priv)),
                     UNUSED(void (*write_w)(uint32_t addr, uint16_t val, void *priv)), UNUSED(void (*write_l)(uint32_t addr, uint32_t val, void *priv)),
                     UNUSED(uint8_t *exec), UNUSED(uint32_t flags), UNUSED(void *priv)) { }
void mem_mapping_set_handler(UNUSED(mem_mapping_t *map),
                             UNUSED(uint8_t (*read_b)(uint32_t addr, void *priv)), UNUSED(uint16_t (*read_w)(uint32_t addr, void *priv)),
                             UNUSED(uint32_t (*read_l)(uint32_t addr, void *priv)), UNUSED(void (*write_b)(uint32_t addr, uint8_t val, void *priv)),
                             UNUSED(void (*write_w)(uint32_t addr, uint16_t val, void *priv)), UNUSED(void (*write_l)(uint32_t addr, uint32_t val, void *priv))) { }
void mem_mapping_set_p(UNUSED(mem_mapping_t *map), UNUSED(void *priv)) { }
void mem_mapping_set_addr(UNUSED(mem_mapping_t *map), UNUSED(uint32_t base), UNUSED(uint32_t size)) { }
void mem_mapping_disable(UNUSED(mem_mapping_t *map)) { }
void io_sethandler(uint16_t base, UNUSED(uint16_t size),
                   UNUSED(uint8_t (*inb)(uint16_t port, void *priv)), UNUSED(uint16_t (*inw)(uint16_t port, void *priv)),
                   UNUSED(uint32_t (*inl)(uint16_t port, void *priv)), UNUSED(void (*outb)(uint16_t port, uint8_t val, void *priv)),
                   UNUSED(void (*outw)(uint16_t port, uint16_t val, void *priv)), UNUSED(void (*outl)(uint16_t port, uint32_t val, void *priv)),
                   UNUSED(void *priv)) { com4_handlers += base == 0x2ec; }
void io_removehandler(uint16_t base, UNUSED(uint16_t size),
                      UNUSED(uint8_t (*inb)(uint16_t port, void *priv)), UNUSED(uint16_t (*inw)(uint16_t port, void *priv)),
                      UNUSED(uint32_t (*inl)(uint16_t port, void *priv)), UNUSED(void (*outb)(uint16_t port, uint8_t val, void *priv)),
                      UNUSED(void (*outw)(uint16_t port, uint16_t val, void *priv)), UNUSED(void (*outl)(uint16_t port, uint32_t val, void *priv)),
                      UNUSED(void *priv)) { com4_handlers -= base == 0x2ec; }
void pci_add_card(UNUSED(uint8_t add_type), UNUSED(uint8_t (*read)(int func, int addr, int len, void *priv)),
                  UNUSED(void (*write)(int func, int addr, int len, uint8_t val, void *priv)), UNUSED(void *priv), UNUSED(uint8_t *slot)) { }
void pci_irq(UNUSED(uint8_t slot), UNUSED(uint8_t pci_int), UNUSED(int level), UNUSED(int set), UNUSED(uint8_t *irq_state)) { }

/* One frame in the order svga_poll runs the hooks: the line counter advances, then line_callback; vertical
   blank and sync start on the lines that match; the counter wraps to 0 only after vtotal. */
static void
scan_frame(svga_t *svga)
{
    do {
        svga->vc++;
        if (svga->line_callback)
            svga->line_callback(svga);
        if ((svga->vc == svga->dispend) && svga->vblank_start)
            svga->vblank_start(svga);
        if ((svga->vc == svga->vsyncstart) && svga->vsync_callback)
            svga->vsync_callback(svga);
    } while (svga->vc != svga->vtotal);
    svga->vc = 0;
}

static mach64_gfx3d_t *
make_device(void)
{
    static const device_t info = { .local = MACH64_MODEL_RAGE_PRO };

    display = (mach64_display_t) { .extended = 1, .bpp = 32, .h_total = 800, .h_disp = 640, .v_total = 525,
                                   .v_disp = 480, .v_sync = 489, .start = 0, .pitch = 2560, .pixel_clock = 25175000.0 };
    return mach64_gfx3d_init(&info);
}

/* The real ATI BIOS sets every mode through 3D4h/3D5h; dropped, the card never showed a frame. */
static void
test_crtc_ports_reach_the_vga_crtc(void)
{
    mach64_gfx3d_t *dev = make_device();

    mach64_gfx3d_out(0x3d4, 0x11, dev);
    assert(dev->svga.crtcreg == 0x11);
    assert(mach64_gfx3d_in(0x3d4, dev) == 0x11);
    mach64_gfx3d_out(0x3d5, 0x0e, dev);
    assert((crtc_written_index == 0x11) && (crtc_written == 0x0e));
    assert(mach64_gfx3d_in(0x3d5, dev) == 0x5a);
    mach64_gfx3d_close(dev);
}

/* The engines draw behind svga's back: each frame must put deferred 3D drawing into video memory and
   redraw. Keyed to line 0, which line_callback never sees, the desktop and every 3D frame stayed black. */
static void
test_each_frame_shows_deferred_drawing(void)
{
    mach64_gfx3d_t *dev  = make_device();
    svga_t         *svga = &dev->svga;

    svga_recalctimings(svga);
    dev->deferred    = 1;
    svga->fullchange = 0;
    scan_out_syncs   = 0;
    scan_frame(svga);
    assert(scan_out_syncs == 1);
    assert(svga->fullchange == test_monitor.mon_changeframecount);
    mach64_gfx3d_close(dev);
}

/* Windows leaves the VGA CRTC in doubleword mode; remapped through it, the accelerator display showed the
   desktop four times across and stray lines of off-screen memory. */
static void
test_accelerator_display_scans_linearly(void)
{
    mach64_gfx3d_t *dev  = make_device();
    svga_t         *svga = &dev->svga;

    svga->crtc[0x14] = 0x40;
    svga->crtc[0x17] = 0xa3;
    svga_recalctimings(svga);
    for (uint32_t addr = 0; addr < 0x400000; addr += 0x10ae4)
        assert(svga->remap_func(svga, addr) == addr);
    mach64_gfx3d_close(dev);
}

/* At 32 bpp two frame buffers and a Z buffer take 3 MB: on a 4 MB card NFS3's menu textures did not fit and
   drew as white quads. */
static void
test_default_memory_fits_a_32bpp_game(void)
{
    mach64_gfx3d_t *dev = make_device();

    assert(dev->svga.vram_max == (8 << 20));
    mach64_gfx3d_close(dev);
}

/* The BIOS's 132-column modes program VCLK2 and pick it with GENMO[3:2]. */
static void
test_vga_mode_clock_comes_from_the_pll(void)
{
    mach64_gfx3d_t *dev  = make_device();
    svga_t         *svga = &dev->svga;

    display.extended     = 0;
    display.vga_clock[2] = 40000000.0;
    svga->miscout        = 0x0b;
    svga->clock          = 0;
    svga_recalctimings(svga);
    assert(svga->clock == (cpuclock * (double) (1ULL << 32)) / 40000000.0);
    mach64_gfx3d_close(dev);
}

/* PCI 40h bit 2 picks block I/O instead of the sparse ports, not as well. */
static void
test_block_io_turns_the_sparse_ports_off(void)
{
    com4_handlers       = 0;
    mach64_gfx3d_t *dev = make_device(); /* block I/O on, as the strap leaves it */

    assert(com4_handlers == 0);
    mach64_gfx3d_pci_write(0, PCI_USER_CONFIG, 1, 0x00, dev);
    assert(com4_handlers == 1);
    mach64_gfx3d_pci_write(0, PCI_USER_CONFIG, 1, USER_CONFIG_BLOCK_IO, dev);
    assert(com4_handlers == 0);
    mach64_gfx3d_close(dev);
}

/* 4 bpp packs two palette indices a byte, the high nibble on the left unless CRTC_BYTE_PIX_ORDER. */
static void
test_4bpp_display_shows_packed_nibbles(void)
{
    static uint32_t map8[256];
    static bitmap_t screen;
    static uint32_t line[64];
    mach64_gfx3d_t *dev  = make_device();
    svga_t         *svga = &dev->svga;

    for (unsigned i = 0; i < 256; i++)
        map8[i] = i * 0x010101u;
    screen.line[0]            = line;
    test_monitor.target_buffer = &screen;
    svga->map8                = map8;
    svga->dac_mask            = 0xff;
    svga->vram[0]             = 0x12;
    svga->vram[1]             = 0x34;

    for (int lsb = 0; lsb < 2; lsb++) {
        display.bpp              = 4;
        display.h_disp           = 4;
        display.low_nibble_first = lsb;
        svga_recalctimings(svga);
        svga->displine   = 0;
        svga->memaddr    = 0;
        svga->fullchange = 1;
        svga->render(svga);
        const uint32_t want[2][4] = { { 1, 2, 3, 4 }, { 2, 1, 4, 3 } };
        for (unsigned x = 0; x < 4; x++)
            assert(line[x] == want[lsb][x] * 0x010101u);
    }
    test_monitor.target_buffer = NULL;
    mach64_gfx3d_close(dev);
}

int
main(void)
{
    test_crtc_ports_reach_the_vga_crtc();
    test_each_frame_shows_deferred_drawing();
    test_accelerator_display_scans_linearly();
    test_default_memory_fits_a_32bpp_game();
    test_vga_mode_clock_comes_from_the_pll();
    test_block_io_turns_the_sparse_ports_off();
    test_4bpp_display_shows_packed_nibbles();
    puts("Mach64 Gfx3D device: all checks passed");
    return 0;
}
