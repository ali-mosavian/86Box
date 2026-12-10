/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The NV3 test rig on the NVIDIA device (vid_nv_device.c) with
 *          the RIVA 128 descriptor, over the 86Box services of
 *          vid_nv_device_stubs.c: the guest's accesses go through the
 *          device's BAR handlers, ports and PCI configuration space.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"
#include "vid_nv_device_stubs.h"
#include "vid_nv3_rig.h"

struct nv3_rig_t {
    nv_t    *d;
    device_t info;
    int      video_bus; /* the bus type of the timings the board gave video_inform */
};

static const nv_chip_t *const chips[] = { &nv3_chip, &nv3t_chip, &nv3_ct6730_chip, &nv4_chip, &nv5_chip,
                                          &nv10_chip, &nv15_chip };

static nv3_rig_t *
rig_open(const nv_chip_t *chip, int timed)
{
    nv3_rig_t *rig = calloc(1, sizeof(*rig));

    if (!rig)
        return NULL;
    nv_test_reset();
    rig->info.name  = "RIVA 128";
    rig->info.flags = DEVICE_PCI;
    rig->info.reset = nv_device_reset;
    rig->d          = nv_device_init(&rig->info, chip);
    if (!rig->d) {
        free(rig);
        return NULL;
    }
    rig->d->nv3.graph.untimed = !timed;
    rig->video_bus            = nv_test_video_bus;
    return rig;
}

nv3_rig_t *
nv3_rig_create(nv3_rig_board_t board, uint32_t vram_size, int timed)
{
    (void) vram_size;
    return rig_open(chips[board], timed);
}

nv3_rig_t *
nv3_rig_create_charging(nv3_rig_board_t board)
{
    static nv_chip_t charging[sizeof(chips) / sizeof(chips[0])];

    charging[board]            = *chips[board];
    charging[board].graph_busy = 1;
    return rig_open(&charging[board], 1);
}

void
nv3_rig_destroy(nv3_rig_t *rig)
{
    nv_device_close(rig->d);
    free(rig);
}

void
nv3_rig_reset(nv3_rig_t *rig)
{
    rig->info.reset(rig->d);
}

/* An access as mem.c makes it on a mapping: the handler of its size, else two of half the size, in address order. */
static uint32_t
rig_map_read(const mem_mapping_t *map, uint32_t addr, unsigned size)
{
    if (size == 4 && map->read_l)
        return map->read_l(addr, map->priv);
    if (size == 1)
        return map->read_b(addr, map->priv);
    if (size == 2 && map->read_w)
        return map->read_w(addr, map->priv);
    const unsigned half = size / 2;
    const uint32_t low  = rig_map_read(map, addr, half);
    return low | (rig_map_read(map, addr + half, half) << (8 * half));
}

static void
rig_map_write(const mem_mapping_t *map, uint32_t addr, uint32_t value, unsigned size)
{
    if (size == 4 && map->write_l)
        map->write_l(addr, value, map->priv);
    else if (size == 2 && map->write_w)
        map->write_w(addr, (uint16_t) value, map->priv);
    else if (size == 1)
        map->write_b(addr, (uint8_t) value, map->priv);
    else {
        const unsigned half = size / 2;
        rig_map_write(map, addr, value, half);
        rig_map_write(map, addr + half, value >> (8 * half), half);
    }
}

uint32_t
nv3_rig_read(nv3_rig_t *rig, uint32_t offset, unsigned size)
{
    return rig_map_read(&rig->d->mmio, rig->d->bar[0] + offset, size);
}

void
nv3_rig_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size)
{
    rig_map_write(&rig->d->mmio, rig->d->bar[0] + offset, value, size);
}

uint32_t
nv3_rig_bar1_read(nv3_rig_t *rig, uint32_t offset, unsigned size)
{
    return rig_map_read(&rig->d->linear, rig->d->bar[1] + offset, size);
}

void
nv3_rig_bar1_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size)
{
    rig_map_write(&rig->d->linear, rig->d->bar[1] + offset, value, size);
}

void
nv3_rig_vga_write(nv3_rig_t *rig, uint32_t address, uint32_t value, unsigned size)
{
    rig_map_write(&rig->d->svga.mapping, address, value, size);
}

uint8_t
nv3_rig_in(nv3_rig_t *rig, uint16_t port)
{
    return nv_vga_in(port, rig->d);
}

void
nv3_rig_out(nv3_rig_t *rig, uint16_t port, uint8_t value)
{
    nv_vga_out(port, value, rig->d);
}

uint32_t
nv3_rig_config_read(nv3_rig_t *rig, uint8_t reg, unsigned size)
{
    uint32_t value = 0;

    for (unsigned i = 0; i < size; i++)
        value |= (uint32_t) nv_pci_read(0, (uint8_t) (reg + i), 1, rig->d) << (8 * i);
    return value;
}

void
nv3_rig_config_write(nv3_rig_t *rig, uint8_t reg, uint32_t value, unsigned size)
{
    for (unsigned i = 0; i < size; i++)
        nv_pci_write(0, (uint8_t) (reg + i), 1, (uint8_t) (value >> (8 * i)), rig->d);
}

uint64_t
nv3_rig_now(const nv3_rig_t *rig)
{
    (void) rig;
    return tsc;
}

void
nv3_rig_run_to(nv3_rig_t *rig, uint64_t ns)
{
    (void) rig;
    nv_test_run_to(ns);
}

uint64_t
nv3_rig_wakeup(const nv3_rig_t *rig)
{
    (void) rig;
    return nv_test_wakeup();
}

void
nv3_rig_vblank(nv3_rig_t *rig, uint32_t scanout_offset, uint32_t scanout_size)
{
    (void) scanout_offset;
    (void) scanout_size;
    rig->d->svga.vblank_start(&rig->d->svga);
}

void
nv3_rig_set_line(nv3_rig_t *rig, int line)
{
    rig->d->svga.vc = line;
}

void
nv3_rig_display(nv3_rig_t *rig, nv3_rig_display_t *display)
{
    svga_t *s = &rig->d->svga;

    nv_test_recompute(s);
    memset(display, 0, sizeof(*display));
    display->start_high  = s->memaddr_latch & ~0xffffu;
    display->start       = s->memaddr_latch;
    display->read_bank   = s->read_bank;
    display->write_bank  = s->write_bank;
    display->offset_high = (uint32_t) s->rowoffset & ~0xffu;
    display->pixel_clock = (uint32_t) (cpuclock * (double) (1ull << 32) / s->clock + 0.5);
    if (s->crtc[0x28] & 3)
        display->depth = s->bpp == 8 ? 1 : (s->bpp == 15 || s->bpp == 16) ? 2
            : s->bpp == 32                                                ? 3
                                                                          : 0;
    display->rgb565       = !nv_pramdac_rgb555(rig->d);
    display->dac8         = (rig->d->ramdac_general & NV10_PRAMDAC_DAC_8BIT) != 0;
    display->cursor       = s->hwcursor.ena;
    display->htotal       = (unsigned) s->htotal;
    display->hdisp        = (unsigned) s->hdisp_time;
    display->vtotal       = (unsigned) s->vtotal;
    display->dispend      = (unsigned) s->dispend;
    display->vsyncstart   = (unsigned) s->vsyncstart;
    display->vblankstart  = (unsigned) s->vblankstart;
    display->line_compare = (unsigned) s->split;
    /* as the svga core compares: seven bits when the end has bit 6 or above set, else six */
    const uint32_t mask   = (s->hblank_end_val & ~0x3fu) ? s->hblank_end_mask : 0x3fu;
    display->hblank_start = (unsigned) s->hblankstart;
    display->hblank_end   = (unsigned) (s->hblank_end_val & mask);
    display->hblank_bits  = mask == 0x7f ? 7 : mask == 0x3f ? 6
                                                            : 0;
    display->pel_panning  = s->attrregs[0x13];
    s->memaddr = s->memaddr_backup = s->memaddr_latch << 2;
    nv_vga_frame_start(s);
    display->frame_start = (uint32_t) s->memaddr;
    display->dpms        = s->dpms;
    display->width       = (unsigned) s->hdisp;
    display->linear      = s->fb_only;
    display->interlace   = s->interlace;
}

uint32_t
nv3_rig_shown(nv3_rig_t *rig, uint32_t pixel)
{
    static uint32_t tables[2][0x10000];
    svga_t         *s = &rig->d->svga;

    for (uint32_t c = 0; c < 0x10000; c++) {
        tables[0][c] = NV3_RIG_SHOWN_15(c);
        tables[1][c] = NV3_RIG_SHOWN_16(c);
    }
    video_15to32 = tables[0];
    video_16to32 = tables[1];
    nv_test_recompute(s);
    if (s->bpp == 8)
        return s->pallook[pixel] & 0xffffff;
    return (s->bpp == 32 ? svga_lookup_lut_ram(s, pixel) : s->conv_16to32(s, (uint16_t) pixel, (uint8_t) s->bpp)) & 0xffffff;
}

int
nv3_rig_agp_timings(const nv3_rig_t *rig)
{
    return rig->video_bus == VIDEO_AGP;
}

int
nv3_rig_decodes(const nv3_rig_t *rig, unsigned space)
{
    const mem_mapping_t *maps[] = { &rig->d->mmio, &rig->d->linear, &rig->d->svga.mapping };
    return space < 3 && maps[space]->enable;
}

void
nv3_rig_set_bus(nv3_rig_t *rig, const nv3_rig_bus_t *bus)
{
    monitor_t *m = rig->d->svga.monitor;

    m->mon_video_timing_read_b  = bus->read_b;
    m->mon_video_timing_read_w  = bus->read_w;
    m->mon_video_timing_read_l  = bus->read_l;
    m->mon_video_timing_write_b = bus->write_b;
    m->mon_video_timing_write_w = bus->write_w;
    m->mon_video_timing_write_l = bus->write_l;
}

int
nv3_rig_bus_wait(nv3_rig_t *rig, unsigned bar, int write, uint32_t offset, unsigned size)
{
    const int start = nv_test_bus_clocks();

    if (bar == 0 && write)
        nv3_rig_write(rig, offset, 0, size);
    else if (bar == 0)
        nv3_rig_read(rig, offset, size);
    else if (write)
        nv3_rig_bar1_write(rig, offset, 0, size);
    else
        nv3_rig_bar1_read(rig, offset, size);
    return nv_test_bus_clocks() - start;
}

unsigned
nv3_rig_core_depth(const nv3_rig_t *rig)
{
    (void) rig;
    return (unsigned) nv_test_core_bpp;
}

uint32_t
nv3_rig_scanout_pixel(nv3_rig_t *rig, uint16_t pixel)
{
    svga_t *s = &rig->d->svga;

    return s->conv_16to32(s, pixel, (uint8_t) s->bpp) & 0xffffff;
}

unsigned
nv3_rig_palette_lookups(void)
{
    return nv_test_lut_lookups;
}

unsigned
nv3_rig_display_changes(const nv3_rig_t *rig)
{
    (void) rig;
    return nv_test_recalcs;
}

void
nv3_rig_scanout_bandwidth(nv3_rig_t *rig, uint32_t bytes_per_second)
{
    rig->d->scanout_bandwidth = bytes_per_second;
}

void
nv3_rig_cursor_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width)
{
    const hwcursor_t *cursor = &rig->d->svga.hwcursor;
    const int         row    = y - cursor->y;

    if (cursor->ena && row >= 0 && row < cursor->cur_ysize)
        nv_gfx3d_compose_cursor(rig->d, &rig->d->cursor.composite, nv10_cursor_row(cursor, row), line, 0, (int) width);
}

void
nv3_rig_frame(nv3_rig_t *rig)
{
    nv_vga_frame_start(&rig->d->svga);
}

void
nv3_rig_scan_line(nv3_rig_t *rig, uint32_t *line, unsigned width)
{
    svga_t   *s      = &rig->d->svga;
    bitmap_t *buffer = calloc(1, sizeof(bitmap_t));
    uint32_t *store  = calloc(BITMAP_GUARD + 2048 + 64, sizeof(uint32_t));

    buffer->w     = 2048 + 64;
    buffer->h     = 1;
    buffer->guard = BITMAP_GUARD;
    buffer->dat = buffer->line[0] = store + BITMAP_GUARD;
    s->monitor->target_buffer     = buffer;
    s->displine = s->y_add = 0;
    s->lastline_draw       = 0;
    s->scrollcache         = 0; /* the svga core's latch of AR13 in extended scanout */
    s->x_add               = s->left_overscan;
    nv_gfx3d_finish(rig->d); /* video memory as scanout reads it */
    nv_vga_scanout_line(s);  /* the remap and the pel pan, as each line has them */
    s->render(s);
    memcpy(line, buffer->line[0], width * sizeof(uint32_t));
    s->monitor->target_buffer = NULL;
    s->scrollcache            = 0;
    free(store);
    free(buffer);
}

void
nv3_rig_overlay_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width)
{
    const hwcursor_t *window = &rig->d->svga.overlay;

    if (window->ena && y >= window->y && y < window->y + window->cur_ysize)
        nv_gfx3d_compose_overlay(rig->d, &rig->d->pvideo.composite, rig->d->pvideo.limit, y, line, 0, (int) width);
}

int
nv3_rig_irq(const nv3_rig_t *rig)
{
    (void) rig;
    return nv_test_irq;
}

void
nv3_rig_pbus_event(nv3_rig_t *rig, uint32_t bits)
{
    rig->d->pbus_intr |= bits & rig->d->chip->pbus_intr;
    nv_pmc_update_irq(rig->d);
}

void
nv3_rig_pmedia_event(nv3_rig_t *rig, uint32_t bits)
{
    rig->d->pmedia[0x100 >> 2] |= bits;
    nv_pmc_update_irq(rig->d);
}

uint8_t *
nv3_rig_vram(nv3_rig_t *rig)
{
    nv_gfx3d_finish(rig->d);
    return rig->d->svga.vram;
}

uint32_t
nv3_rig_window_vram(nv3_rig_t *rig, uint32_t offset)
{
    svga_t *s = &rig->d->svga;
    return s->translate_address ? s->translate_address(offset, s) : offset;
}

int
nv3_rig_hold_drawing(nv3_rig_t *rig)
{
    nv_gfx3d_t *gfx3d = &rig->d->gfx3d;
    const char *jit   = getenv("GFX3D_JIT");

    gfx3d_renderer_set_threads(gfx3d->renderer, 4);
    gfx3d->host  = 1;
    gfx3d->holds = 1;
    return !jit || strcmp(jit, "verify");
}

int
nv3_rig_holding(const nv3_rig_t *rig)
{
    return gfx3d_deferred(rig->d->gfx3d.renderer);
}

uint8_t *
nv3_rig_system(nv3_rig_t *rig)
{
    (void) rig;
    return nv_test_system;
}

void
nv3_rig_system_write(nv3_rig_t *rig, uint32_t address, const void *bytes, uint32_t length)
{
    (void) rig;
    mem_write_phys_block(bytes, address, length);
}

unsigned
nv3_rig_bus_reads(const nv3_rig_t *rig, uint32_t reads[][2], unsigned max)
{
    const unsigned count = nv_test_bus_read_count < max ? nv_test_bus_read_count : max;

    (void) rig;
    memcpy(reads, nv_test_bus_reads, count * sizeof(reads[0]));
    return nv_test_bus_read_count;
}

uint64_t
nv3_rig_texture_stagings(const nv3_rig_t *rig)
{
    return rig->d->gfx3d.staged_id;
}

uint64_t
nv3_rig_bus_free(const nv3_rig_t *rig)
{
    return rig->d->bus_free;
}
