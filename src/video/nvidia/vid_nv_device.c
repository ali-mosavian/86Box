/*
 * 86Box NVIDIA RIVA TNT and TNT2.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <86box/86box.h>
#include <86box/device.h>
#include <86box/io.h>
#include <86box/i2c.h>
#include <86box/mem.h>
#include <86box/agpgart.h>
#include <86box/pci.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_ddc.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "cpu.h"
#include "../gfx3d/gfx3d_morton.h"
#include "../vid_nv4_render.h"
#include "vid_nv_trace.h"

#define NV4_ROM "roms/video/nvidia/nv4/creative-tnt-agp.rom"
#define NV5_ROM "roms/video/nvidia/nv5/asus-v3800-ultra.rom"
#define NV10_ROM "roms/video/nvidia/nv10/asus-v6600-sdram.rom"
#define NV15_ROM "roms/video/nvidia/nv15/asus-v7700-tvr.rom"
#define NV15_SURFACE_FLIP_MASK 0x77777700u
#define NV4_APERTURE_SIZE 0x1000000u
#define NV4_PRAMIN_BASE 0x700000u
#define NV4_PRAMIN_SIZE 0x100000u
#define NV4_PBUS_PCI_MIRROR 0x1800u
#define NV4_PCI_ROM_SHADOW 0x50u
#define NV4_PBUS_POST_BASE 0x1080u
#define NV4_PBUS_POST_COUNT 32u
#define NV4_PFIFO_ENABLE 0x100u
#define NV4_PFIFO_CACHE_ERROR 1u
#define NV4_PFIFO_DMA_ERROR 0x1000u
#define NV4_PFIFO_DMA_PTE 0x10000u
#define NV4_PFIFO_DMA_CTL_VALID 0x80000000u
#define NV4_PFIFO_CACHE_ENTRIES 128u
#define NV4_PFIFO_CACHE_BASE 0x3800u
#define NV4_PFIFO_CACHE_END 0x4000u
#define NV4_PFIFO_DMA_POST_DELAY (2 * TIMER_USEC)
#define NV4_PGRAPH_ENABLE 0x1000u
#define NV4_PGRAPH_NOTIFY 1u
#define NV4_PGRAPH_CONTEXT_SWITCH 0x1000u
#define NV4_PGRAPH_BUFFER_NOTIFY 0x10000u
#define NV4_PGRAPH_NOTIFICATION 1u
#define NV4_PGRAPH_ILLEGAL_METHOD 0x40u
#define NV4_PGRAPH_PROTECTION_FAULT 0x4000u
#define NV4_NOTIFY_PROTECTION_FAULT 0x4000u
#define NV4_NOTIFY_ARMED 0x00010000u
#define NV4_NOTIFY_AWAKEN 0x00100000u
#define NV10_PGRAPH_BUSY 1u
#define NV10_PGRAPH_FIFO_STAGE_VALID (1u << 26)
#define NV4_PTIMER_ENABLE 0x10000u
#define NV4_PTIMER_IRQ 0x100000u
#define NV4_PCRTC_ENABLE 0x01000000u
#define NV4_PTIMER_LOW_MASK ((1u << 27) - 1)
#define NV4_PTIMER_MASK ((1ULL << 56) - 1)
#define NV10_PFB_REFCTRL 0x100210u
#define NV10_PFB_AUTO_REFRESH 0x80000000u
#define NV10_PFB_TILE_BASE 0x100240u
#define NV10_PGRAPH_TILE_BASE 0xb00u
#define NV10_PGRAPH_SAVED_BASE 0x400u
#define NV10_GRAPH_SAVED_WORDS ((0x780u - NV10_PGRAPH_SAVED_BASE) / 4)
#define NV10_PGRAPH_CELSIUS_DMA  0xf4cu
#define NV10_PGRAPH_PIPE_ADDRESS 0xf50u
#define NV10_PGRAPH_PIPE_DATA 0xf54u
#define NV10_TILE_COUNT 8u
#define NV10_TILE_ENABLE 0x80000000u
#define NV10_TILE_ADDRESS 0x07ffc000u
#define NV10_TILE_BLOCK (1u << NV10_TILE_BLOCK_SHIFT)
#define NV10_PCI_AGP_CAP 0x44u
#define NV10_PCI_AGP_COMMAND 0x4cu
#define NV10_PCI_PM_CAP 0x60u
#define NV10_PCI_PM_CONTROL 0x64u
#define NV10_PRAMDAC_GENERAL 0x680600u
#define NV10_PRAMDAC_RGB565 0x00001000u
#define NV10_PRAMDAC_DAC_8BIT 0x00100000u
#define NV10_PRAMDAC_FP_TG_CONTROL 0x680848u
#define NV10_PRAMDAC_FP_TG_CONTROL_MASK 0x31100333u
#define NV10_PRAMDAC_FP_DEBUG_0 0x680880u
#define NV10_PRAMDAC_FP_DEBUG_0_MASK 0x11101191u
#define NV10_CURSOR_OFFSET 0x60080cu
#define NV10_CURSOR_CONFIG 0x600810u
#define NV10_CURSOR_POSITION 0x680300u
#define NV10_CURSOR_ENABLE 1u
#define NV10_CURSOR_VRAM (1u << 8)
#define NV10_CURSOR_BPP32 (1u << 12)
#define NV10_CURSOR_WIDTH_64 (1u << 16)
#define NV10_CURSOR_HEIGHT_64 (4u << 24)

#define NV10_PVIDEO_ENABLE 0x10000000u
#define NV10_PVIDEO_IRQ 0x10000u
#define NV10_PVIDEO_INTR 0x8100u
#define NV10_PVIDEO_INTR_ENABLE 0x8140u
#define NV10_PVIDEO_BUFFER 0x8700u
#define NV10_PVIDEO_STOP 0x8704u
#define NV10_PVIDEO_BASE 0x8900u
#define NV10_PVIDEO_COLOR_KEY 0x8b00u
#define NV10_PVIDEO_BUFFER_MASK 0x11u
#define NV10_PVIDEO_FORMAT_PLANAR 1u
#define NV10_PVIDEO_FORMAT_YUYV 0x10000u
#define NV10_PVIDEO_FORMAT_KEY 0x100000u
#define NV10_PVIDEO_FORMAT_BT709 0x1000000u

typedef struct {
    const char *rom;
    unsigned rom_size, vram_size, bar1_size;
    uint16_t pci_device;
    uint8_t pci_revision;
    uint8_t secondary_ddc;
    uint32_t pmc_boot, pfb_boot, surface_offset_mask;
    uint8_t chipset;
} nv4_board_t;

enum {
    NV4_CT6710,
    NV5_V3800_ULTRA,
    NV10_V6600,
    NV15_V7700_TVR
};

static const nv4_board_t nv4_boards[] = {
    [NV4_CT6710] = { NV4_ROM, 0x8000, 0x1000000, 0x1000000, 0x0020, 0x04, 0, 0x00044000, 0x17, 0x00fffff0, 4 },
    [NV5_V3800_ULTRA] = { NV5_ROM, 0x10000, 0x2000000, 0x2000000, 0x0029, 0x11, 1, 0x00114000, 0x14, 0x01fffff0, 5 },
    [NV10_V6600] = { NV10_ROM, 0x10000, 0x2000000, 0x8000000, 0x0100, 0x10, 1, 0x01000010, 0x1c, 0x07fffff0, 0x10 },
    [NV15_V7700_TVR] = { NV15_ROM, 0x10000, 0x2000000, 0x8000000, 0x0150, 0xa3, 1, 0x015000a3, 0x1c, 0x07fffff0, 0x15 }
};

typedef struct {
    pc_timer_t dma_timer;
    uint32_t intr, intr_enable, ramht, ramfc, ramro;
    uint32_t wait_retry, dma_timeslice, pio_timeslice, timeslice;
    uint32_t caches, channel_mode, pending, push0, push1, pull0, pull1, hash, engines;
    uint32_t dma_push, dma_fetch, dma_state, dma_instance, dma_ctl, dma_put, dma_get;
    uint32_t dma_limit, dma_tlb_pte;
    uint32_t put, get, ref;
    int cache_full;
    unsigned channel_mask;
    struct {
        uint32_t method, data;
    } cache[NV4_PFIFO_CACHE_ENTRIES];
} nv4_fifo_t;

typedef struct {
    uint32_t object, flags, limit;
    unsigned target;
} nv4_dma_t;

typedef struct {
    uint32_t offset[2], pitch[2], width, rows, format;
} nv4_m2mf_t;

typedef struct {
    uint32_t clip_point, clip_size, output_point, output_size;
    uint32_t du_dx, dv_dy, input_size, input_format, input_offset;
} nv4_scaled_image_t;

typedef struct {
    uint32_t size, point, clip_point, clip_size;
    int32_t dx_du, dy_dv;
    unsigned column, row;
} nv4_stretched_image_t;

enum {
    NV10_PRIMITIVE_POINTS = 1,
    NV10_PRIMITIVE_LINES = 2,
    NV10_PRIMITIVE_LINE_LOOP = 3,
    NV10_PRIMITIVE_LINE_STRIP = 4,
    NV10_PRIMITIVE_TRIANGLES = 5,
    NV10_PRIMITIVE_TRIANGLE_STRIP = 6,
    NV10_PRIMITIVE_TRIANGLE_FAN = 7,
    NV10_PRIMITIVE_QUADS = 8,
    NV10_PRIMITIVE_QUAD_STRIP = 9,
    NV10_PRIMITIVE_POLYGON = 10
};

typedef struct {
    uint16_t vertex_dma, state_dma;
    uint32_t viewport_clip[2][8], viewport_clip_mode;
    int32_t target_clip[4];
    uint32_t config, raster_control, transform_latch, eye_position[4];
    uint32_t light_position_staging[3];
    uint32_t vertex_offset[8], vertex_format[8];
    nv10_celsius_raster_t raster;
    nv10_celsius_vertex_t vertex, assembly[4];
    uint32_t primitive, edge_flag, pipe_vertex_control, pipe_vertex_state, pipe_vertex_components;
    unsigned vertex_count, odd_triangle;
    unsigned inline_words, inline_vertex_words;
    uint32_t inline_data[32];
} nv10_celsius_t;

typedef struct {
    uint32_t base, limit, pitch;
} nv10_tile_t;

typedef struct {
    uint32_t *blocks;
    int active, aliases;
} nv10_tile_map_t;

typedef struct {
    uint32_t address[16];
    int target;
} nv4_notifier_t;

typedef struct {
    uint32_t intr, intr_enable, ctx_control, ctx_user, access;
    uint32_t trap_addr, trap_data, notify, status, source;
    nv4_notifier_t deferred_notifier;
    int notify_deferred;
    uint32_t fifo_stage_method, fifo_stage_data;
    uint32_t pipe_address;
    uint32_t current[5], context[8][5];
    uint32_t surface_offset[6], surface_base[6], surface_pitch[5], surface_limit[6];
    uint32_t surface_format, surface_type, surface_swizzle[2], context_valid;
    uint32_t clip_min[2], clip_max[2], vertex_valid;
    uint32_t object_clip_min[2], object_clip_max[2];
    uint32_t pattern_color[2], pattern_bitmap[2], color_pattern[64], pattern_config, context_format, chroma;
    uint32_t solid_color, rectangle_position, blit_position[2];
    int32_t line32[3];
    int16_t solid_x[3], solid_y[3];
    unsigned solid_next_vertex, solid_vertices;
    uint32_t image_position, image_out_size, image_in_size, image_low;
    uint32_t palette_offset, index_format;
    uint32_t tfc_clip[2], tfc_low;
    uint32_t mono_color, mono_background, mono_position, mono_size, mono_out_size;
    unsigned mono_bit;
    nv4_m2mf_t m2mf;
    nv4_scaled_image_t scaled_image;
    nv4_stretched_image_t stretched_image;
    nv10_tile_t tile[NV10_TILE_COUNT];
    nv4_triangle_state_t triangles[32];
    nv10_celsius_t celsius[32];
    unsigned image_row, image_column;
    uint8_t rop;
    uint32_t beta, beta4, mono_color0;
    int32_t clip_vertex[2];
    uint32_t saved_words[NV10_GRAPH_SAVED_WORDS];
} nv4_graph_t;

enum {
    PVIDEO_BASE, PVIDEO_LIMIT, PVIDEO_LUMINANCE, PVIDEO_CHROMINANCE,
    PVIDEO_OFFSET, PVIDEO_SIZE_IN, PVIDEO_POINT_IN, PVIDEO_DS_DX,
    PVIDEO_DT_DY, PVIDEO_POINT_OUT, PVIDEO_SIZE_OUT, PVIDEO_FORMAT,
    PVIDEO_REG_COUNT
};

typedef struct {
    uint32_t buffer[2][PVIDEO_REG_COUNT], active[PVIDEO_REG_COUNT];
    uint32_t intr, intr_enable, pending, scanning, stop, key, active_key;
    unsigned slot;
    int display, dirty;
} nv10_pvideo_t;

typedef struct {
    svga_t svga;
    rom_t rom;
    const nv4_board_t *board;
    mem_mapping_t mmio;
    mem_mapping_t linear;
    uint8_t pci[256];
    uint8_t slot, irq;
    uint32_t bar[2];
    uint32_t rma_address, rma_data;
    uint32_t pbus_post[NV4_PBUS_POST_COUNT], strap, fb_config[2], fb_refctrl;
    nv10_tile_t fb_tile[NV10_TILE_COUNT];
    nv10_tile_map_t fb_map, graph_map;
    nv10_pvideo_t pvideo;
    uint32_t pll[4];
    uint32_t ramdac_general, fp_tg_control, fp_debug_0;
    uint32_t pmc_enable, pmc_intr_enable, ptimer_alarm;
    uint32_t ptimer_intr, ptimer_intr_enable;
    uint32_t pcrtc_intr, pcrtc_intr_enable;
    uint32_t pcrtc_start, pcrtc_config;
    uint32_t cursor_offset, cursor_config, cursor_position;
    uint16_t ptimer_div, ptimer_mul;
    uint64_t ptimer_tsc, ptimer_ticks;
    double ptimer_fraction;
    pc_timer_t ptimer_event, graph_event;
    int trace, trace_errors, trace_bus;
    int trace_irq_level;
    unsigned trace_reads, trace_celsius_draws;
    int trace_method_blocked;
    void *ddc_gpio, *secondary_ddc_gpio, *ddc;
    nv4_fifo_t fifo;
    nv4_graph_t graph;
    nv10_raster_batch_t *raster_batch;
    nv10_raster_gpu_t *raster_gpu;
    int raster_gpu_defer;
    nv_trace_t *inputs;
} nv4_t;

static video_timings_t nv4_timings = { .type = VIDEO_PCI, .write_b = 2, .write_w = 2,
                                      .write_l = 1, .read_b = 20, .read_w = 20, .read_l = 21 };

static uint8_t nv4_in(uint16_t port, void *priv);
static void nv4_out(uint16_t port, uint8_t value, void *priv);
static void nv4_pci_write(int func, int addr, int len, uint8_t value, void *priv);
static void nv4_ptimer_update(nv4_t *d);
static void nv10_graph_charge(nv4_t *d, uint64_t core_cycles, uint64_t bytes);
static void nv10_graph_charge_raster(nv4_t *d, nv10_raster_work_t work);
static nv10_celsius_t *nv10_graph_current_celsius(nv4_t *d);

static void
nv10_graph_flush_raster(nv4_t *d)
{
    if (d->raster_batch) {
        nv10_raster_batch_flush(d->raster_batch);
        nv10_graph_charge_raster(d, nv10_raster_batch_take_work(d->raster_batch));
    }
}
static uint32_t nv4_aperture_address(const nv4_t *d, uint32_t address);

static uint32_t
nv10_map_address(const nv10_tile_map_t *map, uint32_t addr)
{
    if (!map->active)
        return addr;
    return map->blocks[addr / NV10_TILE_BLOCK] | (addr & (NV10_TILE_BLOCK - 1));
}
static void nv4_update_irq(nv4_t *d);

static uint32_t
nv10_pvideo_read(const nv10_pvideo_t *video, uint32_t addr)
{
    const unsigned offset = addr - NV10_PVIDEO_BASE;
    if (offset < PVIDEO_REG_COUNT * 8)
        return video->buffer[(offset >> 2) & 1][offset >> 3];
    switch (addr) {
        case NV10_PVIDEO_INTR: return video->intr;
        case NV10_PVIDEO_INTR_ENABLE: return video->intr_enable;
        case NV10_PVIDEO_BUFFER: return video->pending | (video->display ? 1u << (video->slot * 4) : 0);
        case NV10_PVIDEO_STOP: return video->stop;
        case NV10_PVIDEO_COLOR_KEY: return video->key;
        default: return 0;
    }
}

static void
nv10_pvideo_write(nv4_t *d, uint32_t addr, uint32_t value)
{
    nv10_pvideo_t *video = &d->pvideo;
    const unsigned offset = addr - NV10_PVIDEO_BASE;
    if (offset < PVIDEO_REG_COUNT * 8) {
        video->buffer[(offset >> 2) & 1][offset >> 3] = value;
    } else {
        switch (addr) {
            case NV10_PVIDEO_INTR:
                video->intr &= ~value;
                nv4_update_irq(d);
                return;
            case NV10_PVIDEO_INTR_ENABLE:
                video->intr_enable = value & NV10_PVIDEO_BUFFER_MASK;
                nv4_update_irq(d);
                return;
            case NV10_PVIDEO_BUFFER:
                video->pending = value & NV10_PVIDEO_BUFFER_MASK & ~video->scanning;
                if ((value & NV10_PVIDEO_BUFFER_MASK) == NV10_PVIDEO_BUFFER_MASK && video->display)
                    video->pending &= ~(1u << (video->slot * 4));
                if (!(value & NV10_PVIDEO_BUFFER_MASK))
                    video->display = 0;
                break;
            case NV10_PVIDEO_STOP:
                video->stop = value & 0x11;
                if (video->stop & 1) {
                    video->pending = 0;
                    video->scanning = 0;
                    video->display = 0;
                } else if (video->stop & 0x10)
                    video->pending = 0;
                else if (!video->pending && !video->scanning)
                    video->display = 0;
                break;
            case NV10_PVIDEO_COLOR_KEY:
                video->key = value & 0xffffff;
                break;
            default:
                return;
        }
    }
    video->dirty = 1;
}

static void
nv10_pvideo_reset(nv4_t *d)
{
    nv10_pvideo_t *video = &d->pvideo;
    memset(video, 0, sizeof(*video));
    for (unsigned i = 0; i < 2; i++) {
        video->buffer[i][PVIDEO_LIMIT] = d->svga.vram_mask;
        video->buffer[i][PVIDEO_LUMINANCE] = 0x1000;
        video->buffer[i][PVIDEO_CHROMINANCE] = 0x1000;
    }
    video->dirty = 1;
}

static void
nv10_pvideo_latch(nv4_t *d)
{
    nv10_pvideo_t *video = &d->pvideo;
    svga_t *svga = &d->svga;
    if (video->scanning) {
        video->intr |= video->scanning;
        video->scanning = 0;
        nv4_update_irq(d);
    }
    if ((video->stop & 0x10) && video->display) {
        video->display = 0;
        video->dirty = 1;
    }
    if (video->pending && (d->pmc_enable & NV10_PVIDEO_ENABLE) && !(video->stop & 1)) {
        video->scanning = (video->pending & 1) ? 1 : 0x10;
        video->pending &= ~video->scanning;
        video->slot = video->scanning == 0x10;
        video->display = 1;
        video->dirty = 1;
    }
    if (!video->dirty)
        return;
    const uint32_t *buffer = video->buffer[video->slot];
    const uint32_t size = buffer[PVIDEO_SIZE_OUT];
    if (svga->overlay.ena || video->display)
        svga->fullchange = svga->monitor->mon_changeframecount;
    memcpy(video->active, buffer, sizeof(video->active));
    video->active_key = video->key;
    svga->overlay.x = buffer[PVIDEO_POINT_OUT] & 0xffff;
    svga->overlay.y = buffer[PVIDEO_POINT_OUT] >> 16;
    svga->overlay.cur_xsize = size & 0xffff;
    svga->overlay.cur_ysize = size >> 16;
    svga->overlay.ena = video->display && (d->pmc_enable & NV10_PVIDEO_ENABLE) &&
                        (size & 0xffff) && (size >> 16);
    video->dirty = 0;
}

static uint32_t
nv10_pvideo_rgb(const uint32_t *buffer, const uint8_t *pair, unsigned x)
{
    const unsigned yuyv = !!(buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_YUYV);
    const uint32_t lum = buffer[PVIDEO_LUMINANCE];
    const uint32_t chroma = buffer[PVIDEO_CHROMINANCE];
    const int cb = pair[yuyv] - 128;
    const int cr = pair[2 + yuyv] - 128;
    const int cosine = (int16_t) chroma;
    const int sine = (int16_t) (chroma >> 16);
    const int u = (cb * cosine - cr * sine) / 4096;
    const int v = (cr * cosine + cb * sine) / 4096;
    const int luma = (pair[(x & 1) * 2 + !yuyv] - 16) * (int) (lum & 0xffff) / 4096;
    const int y = 298 * (luma + (int16_t) (lum >> 16));
    const int bt709 = buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_BT709;
    const int r = (y + (bt709 ? 459 : 409) * v + 128) >> 8;
    const int g = (y - (bt709 ? 55 : 100) * u - (bt709 ? 136 : 208) * v + 128) >> 8;
    const int b = (y + (bt709 ? 541 : 516) * u + 128) >> 8;
    return (MAX(0, MIN(r, 255)) << 16) | (MAX(0, MIN(g, 255)) << 8) | MAX(0, MIN(b, 255));
}

static void
nv10_cursor_update(nv4_t *d)
{
    svga_t *svga = &d->svga;
    hwcursor_t *cursor = &svga->hwcursor;
    const uint32_t config = d->cursor_config;
    const int was_enabled = cursor->ena;
    const int x = d->cursor_position & 0xfff;
    const int y = (d->cursor_position >> 16) & 0xfff;

    cursor->x = x - ((x & 0x800) ? 0x1000 : 0);
    cursor->y = y - ((y & 0x800) ? 0x1000 : 0);
    cursor->yoff = MAX(0, -cursor->y);
    // GeForce 256 has no 32-bit cursor; NVIDIA's XP drivers use it on NV15.
    const int bpp32 = (config & NV10_CURSOR_BPP32) && d->board->chipset > 0x10;
    cursor->cur_xsize = (config & NV10_CURSOR_WIDTH_64) ? 64 : 32;
    cursor->cur_ysize = (config & NV10_CURSOR_HEIGHT_64) ? 64 : 32;
    cursor->pitch = cursor->cur_xsize * (bpp32 ? 4 : 2);
    cursor->addr = d->cursor_offset;
    cursor->ena = ((config & NV10_CURSOR_ENABLE) || (svga->crtc[0x31] & 1)) &&
                  (config & NV10_CURSOR_VRAM) && (bpp32 || !(config & NV10_CURSOR_BPP32));
    if (cursor->ena || was_enabled)
        svga->fullchange = svga->monitor->mon_changeframecount;
}

/* Composites a premultiplied ARGB8888 cursor pixel over the screen. */
static uint32_t
nv10_cursor_blend(uint32_t screen, uint32_t cursor)
{
    const unsigned keep = 255 - (cursor >> 24);
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const unsigned color = ((cursor >> shift) & 255) + ((screen >> shift) & 255) * keep / 255;
        result |= MIN(color, 255u) << shift;
    }
    return result;
}

static void
nv10_cursor_draw(svga_t *svga, int displine)
{
    const nv4_t *d = svga->priv;
    const hwcursor_t *cursor = &svga->hwcursor_latch;
    bitmap_t *target = svga->monitor->target_buffer;
    const int line = cursor->cur_ysize - svga->hwcursor_on;
    // The shared cursor hook subtracts the hidden rows from the output line.
    const int target_y = (displine + cursor->yoff) & 2047;
    if (target_y >= target->h)
        return;

    const int start = MAX(cursor->x, MAX(0, -svga->x_add));
    const int end = MIN(cursor->x + cursor->cur_xsize, MIN(svga->hdisp, target->w - svga->x_add));
    const uint32_t row = cursor->addr + line * cursor->pitch;
    const unsigned bytes = cursor->pitch / cursor->cur_xsize;
    uint32_t *pixels = target->line[target_y];
    for (int x = start; x < end; x++) {
        const uint32_t addr = nv4_aperture_address(d, row + (x - cursor->x) * bytes);
        uint32_t *screen = &pixels[x + svga->x_add];
        if (bytes == 4) {
            const uint8_t *argb = &svga->vram[addr];
            *screen = nv10_cursor_blend(*screen, argb[0] | ((uint32_t) argb[1] << 8) |
                                                 ((uint32_t) argb[2] << 16) | ((uint32_t) argb[3] << 24));
            continue;
        }
        const uint16_t pixel = svga->vram[addr] | ((uint16_t) svga->vram[addr + 1] << 8);
        if (pixel & 0x8000)
            *screen = video_15to32[pixel & 0x7fff];
    }
}

static void
nv10_pvideo_draw(svga_t *svga, int displine)
{
    const nv4_t *d = svga->priv;
    const uint32_t *buffer = d->pvideo.active;
    const hwcursor_t *overlay = &svga->overlay_latch;
    const unsigned width = buffer[PVIDEO_SIZE_IN] & 0xffff;
    const unsigned height = buffer[PVIDEO_SIZE_IN] >> 16;
    const unsigned pitch = buffer[PVIDEO_FORMAT] & 0xfffc;
    bitmap_t *target = svga->monitor->target_buffer;
    const int line = displine - svga->y_add - overlay->y;
    if (buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_PLANAR)
        return;
    if (width < 2 || !height || pitch < 4 || line < 0 || displine < 0 || displine >= target->h)
        return;

    // Convert the source point to the same 20 fractional bits as the increments.
    const uint32_t point = buffer[PVIDEO_POINT_IN];
    const uint64_t start_x = (uint64_t) (point & 0xffff) << 16;
    const uint64_t start_y = (uint64_t) (point >> 16) << 17;
    const uint64_t y = (start_y + (uint64_t) line * buffer[PVIDEO_DT_DY]) >> 20;
    const uint64_t row = (uint64_t) buffer[PVIDEO_BASE] + buffer[PVIDEO_OFFSET] + MIN(y, height - 1) * pitch;
    const uint32_t limit = MIN(buffer[PVIDEO_LIMIT], svga->vram_mask);
    const int start = overlay->x;
    const int end = MIN(start + overlay->cur_xsize, MIN(svga->hdisp, target->w - svga->x_add));
    uint32_t *pixels = target->line[displine];
    for (int x = MAX(start, -svga->x_add); x < end; x++) {
        uint32_t *pixel = &pixels[x + svga->x_add];
        if ((buffer[PVIDEO_FORMAT] & NV10_PVIDEO_FORMAT_KEY) &&
            ((*pixel & 0xffffff) != d->pvideo.active_key))
            continue;
        const uint64_t s = (start_x + (uint64_t) (x - start) * buffer[PVIDEO_DS_DX]) >> 20;
        const unsigned sample = MIN(s, MIN(width - 1, pitch / 2 - 1));
        const uint64_t address = row + (sample & ~1u) * 2;
        if (address + 3 <= limit)
            *pixel = nv10_pvideo_rgb(buffer, &svga->vram[nv4_aperture_address(d, address)], sample);
    }
}

static uint8_t
nv4_pci_read(int func, int addr, int len, void *priv)
{
    nv4_t *d = priv;
    if (func)
        return 0xff;
    return d->pci[addr];
}

/* PBUS mirrors PCI configuration space at MMIO 1800h; NV4 mirrors the header
   and the ROM shadow control. NVIDIA's drivers write COMMAND, the ROM BAR and
   ROM_SHADOW_ENABLE only through the mirror. */
static int
nv4_pbus_pci_mirror(const nv4_t *d, uint32_t addr)
{
    const uint32_t offset = addr - NV4_PBUS_PCI_MIRROR;
    return offset < (d->board->chipset >= 0x10 ? 0x100u : 0x40u) || offset == NV4_PCI_ROM_SHADOW;
}

static uint32_t
nv4_ramin_address(const nv4_t *d, uint32_t offset)
{
    // Instance blocks run down from the end of VRAM. Bytes within a block stay in order.
    return offset ^ (d->svga.vram_mask & ~15u);
}

static void
nv4_vram_writeb(nv4_t *d, uint32_t addr, uint8_t value)
{
    d->svga.vram[addr] = value;
    d->svga.changedvram[addr >> 12] = d->svga.monitor->mon_changeframecount;
}

static void
nv4_vram_writel(nv4_t *d, uint32_t addr, uint32_t value)
{
    for (unsigned lane = 0; lane < 4; lane++)
        nv4_vram_writeb(d, (addr + lane) & d->svga.vram_mask, value >> (lane * 8));
}

static uint32_t
nv4_vram_readl(const nv4_t *d, uint32_t addr)
{
    const uint8_t *bytes = &d->svga.vram[addr];
    return bytes[0] | ((uint32_t) bytes[1] << 8) |
           ((uint32_t) bytes[2] << 16) | ((uint32_t) bytes[3] << 24);
}

static unsigned
nv4_graph_local_span(const nv4_t *d, uint32_t *address, unsigned length)
{
    if (!d->graph_map.active)
        return length;
    const unsigned contiguous = NV10_TILE_BLOCK - (*address & (NV10_TILE_BLOCK - 1));
    *address = nv10_map_address(&d->graph_map, *address);
    return MIN(length, contiguous);
}

static uint8_t
nv4_graph_readb(const nv4_t *d, uint32_t address)
{
    return d->svga.vram[nv10_map_address(&d->graph_map, address)];
}

static void
nv4_graph_writeb(nv4_t *d, uint32_t address, uint8_t value)
{
    nv4_vram_writeb(d, nv10_map_address(&d->graph_map, address), value);
}

static uint32_t
nv4_ramin_readl(const nv4_t *d, uint32_t offset)
{
    const uint32_t address = nv4_ramin_address(d, offset & (NV4_PRAMIN_SIZE - 4));
    if (d->raster_batch)
        nv10_raster_batch_flush_for_read(d->raster_batch, address, 4);
    nv10_raster_gpu_flush_read(d->raster_gpu, address, 4);
    return nv4_vram_readl(d, address);
}

static uint32_t
nv4_pmc_intr(const nv4_t *d)
{
    const uint32_t fifo = (d->fifo.intr & d->fifo.intr_enable) ? 0x100 : 0;
    const uint32_t graph = (d->graph.intr & d->graph.intr_enable) ? 0x1000 : 0;
    const uint32_t timer = (d->pmc_enable & NV4_PTIMER_ENABLE) &&
                           (d->ptimer_intr & d->ptimer_intr_enable) ? NV4_PTIMER_IRQ : 0;
    const uint32_t crtc = (d->pcrtc_intr & d->pcrtc_intr_enable) ? NV4_PCRTC_ENABLE : 0;
    const uint32_t video = (d->pmc_enable & NV10_PVIDEO_ENABLE) &&
                           (d->pvideo.intr & d->pvideo.intr_enable) ? NV10_PVIDEO_IRQ : 0;
    return fifo | graph | timer | crtc | video;
}

static void
nv4_update_irq(nv4_t *d)
{
    const uint32_t pending = nv4_pmc_intr(d);
    const int asserted = (d->pmc_intr_enable & 1) && pending;
    if (d->trace_bus && d->trace_irq_level != asserted) {
        always_log("NV IRQ INTA level=%d pending=%08x\n", asserted, pending);
        d->trace_irq_level = asserted;
    }
    if (asserted)
        pci_set_irq(d->slot, PCI_INTA, &d->irq);
    else
        pci_clear_irq(d->slot, PCI_INTA, &d->irq);
}

static uint32_t
nv4_ramht_lookup(const nv4_t *d, unsigned channel, uint32_t handle)
{
    const uint32_t ramht = d->fifo.ramht;
    const unsigned bits = 9 + ((ramht >> 16) & 3);
    const unsigned mask = (1u << bits) - 1;
    const unsigned base = (ramht & 0x1f0) << 8;
    const unsigned search = 16u << ((ramht >> 24) & 3);
    unsigned index = channel << (bits - 4);
    for (uint32_t chunk = handle; chunk; chunk >>= bits)
        index ^= chunk & mask;
    for (unsigned n = 0; n < search; n++) {
        const unsigned entry = base + ((index + n) & mask) * 8;
        const uint32_t context = nv4_ramin_readl(d, entry + 4);
        if ((context & 0x80000000u) && ((context >> 24) & d->fifo.channel_mask) == channel &&
            nv4_ramin_readl(d, entry) == handle)
            return context;
    }
    return 0;
}

static unsigned
nv4_graph_subchannel(const nv4_graph_t *graph)
{
    return (graph->ctx_user >> 13) & 7;
}

static uint32_t *
nv4_graph_object(nv4_t *d, unsigned subchannel)
{
    nv4_graph_t *graph = &d->graph;
    if (d->board->chipset >= 0x10 && subchannel == nv4_graph_subchannel(graph))
        return graph->current;
    return graph->context[subchannel];
}

static void
nv4_graph_write_object(nv4_t *d, unsigned subchannel, unsigned field)
{
    const uint32_t *context = nv4_graph_object(d, subchannel);
    const uint32_t address = ((context[3] & 0xffff) << 4) + field * 4;
    d->graph.context[subchannel][field] = context[field];
    nv4_vram_writel(d, nv4_ramin_address(d, address), context[field]);
}

static int
nv4_graph_bind_dma(nv4_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    const unsigned dma_class = nv4_ramin_readl(d, instance << 4) & 0xfff;
    if (dma_class != expected && dma_class != 0x3d && dma_class != 0x30)
        return 0;
    if (dma_class == 0x30)
        instance = 0;

    const unsigned field = slot == 0 ? 1 : 2;
    uint32_t *context = nv4_graph_object(d, subchannel);
    if (slot == 1) {
        const int m2mf_input = (context[0] & 0xff) == 0x39;
        context[field] = (m2mf_input ? 0 : context[field] & 0xffff0000) | instance;
    } else {
        context[field] = (context[field] & 0xffff) | (instance << 16);
    }

    nv4_graph_write_object(d, subchannel, field);
    return 1;
}

static int
nv10_graph_bind_surface2d(nv4_t *d, unsigned subchannel, unsigned class_id, uint32_t instance)
{
    const unsigned surface_class = nv4_ramin_readl(d, instance << 4) & 0xfff;
    const int swizzled = (class_id == 0x64 || class_id == 0x7b || class_id == 0x89) && surface_class == 0x52;
    if (surface_class != 0x30 && surface_class != 0x42 && surface_class != 0x62 && !swizzled)
        return 0;

    uint32_t *context = &nv4_graph_object(d, subchannel)[0];
    *context &= ~0x02004000u;
    if (surface_class != 0x30)
        *context |= 0x02000000u;
    if (swizzled)
        *context |= 0x4000;
    nv4_graph_write_object(d, subchannel, 0);
    return 1;
}

enum {
    NV10_2D_CHROMA,
    NV10_2D_PATTERN,
    NV10_2D_ROP,
    NV10_2D_BETA,
    NV10_2D_BETA4,
    NV10_2D_CLIP
};

static int
nv10_graph_bind_2d_context(nv4_t *d, unsigned subchannel, unsigned slot, uint32_t instance)
{
    static const uint8_t classes[] = { 0x57, 0x44, 0x43, 0x12, 0x72, 0x19 };
    static const uint32_t masks[] = { 1u << 12, 1u << 27, 1u << 28, 1u << 29, 1u << 30, 1u << 13 };
    const unsigned object_class = nv4_ramin_readl(d, instance << 4) & 0xfff;
    if (object_class != 0x30 && object_class != classes[slot])
        return 0;

    uint32_t *context = &nv4_graph_object(d, subchannel)[0];
    *context &= ~masks[slot];
    if (object_class != 0x30)
        *context |= masks[slot];
    nv4_graph_write_object(d, subchannel, 0);
    return 1;
}

static int
nv10_graph_image_operation(nv4_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data)
{
    const unsigned operation_method = class_id == 0x89 ? 0x304 : class_id == 0x64 ? 0x3e4 : 0x2fc;
    const int operation = method == operation_method && class_id != 0x7b;
    const unsigned shift = operation ? 15 : 20;
    const uint32_t mask = (operation ? 7u : 3u) << shift;
    if (data >= (operation ? 6u : 3u))
        return 0;

    uint32_t *context = &nv4_graph_object(d, subchannel)[0];
    *context = (*context & ~mask) | ((data + !operation) << shift);
    nv4_graph_write_object(d, subchannel, 0);
    return 1;
}

static uint32_t
nv4_graph_surface2d_bound_mask(const nv4_t *d)
{
    return d->board->chipset >= 0x10 ? 0x02000000 : 0x01000000;
}

static int
nv4_dma_load(const nv4_t *d, unsigned instance, nv4_dma_t *dma)
{
    dma->object = instance << 4;
    dma->flags = nv4_ramin_readl(d, dma->object);
    dma->limit = nv4_ramin_readl(d, dma->object + 4);
    dma->target = (dma->flags >> 16) & 3;
    return instance && (dma->flags & 0x1000) && dma->target != 1 &&
           (!dma->target || (d->pci[4] & PCI_COMMAND_L_BM));
}

static unsigned
nv4_dma_span(const nv4_t *d, const nv4_dma_t *dma, uint64_t offset, int write, uint32_t *address)
{
    const uint64_t adjusted = offset + (dma->flags >> 20);
    if (offset > dma->limit || adjusted > UINT32_MAX)
        return 0;

    const int linear = dma->flags & 0x2000;
    const uint32_t pte_address = dma->object + 8 + (linear ? 0 : (adjusted >> 12) * 4);
    const uint32_t pte = pte_address < NV4_PRAMIN_SIZE ? nv4_ramin_readl(d, pte_address) : 0;
    const uint64_t physical = (pte & ~0xfffu) + (linear ? adjusted : adjusted & 0xfff);
    if (!(pte & 1) || (write && !(pte & 2)) ||
        physical > (dma->target ? UINT32_MAX : d->svga.vram_mask))
        return 0;

    *address = physical;
    const unsigned page_remaining = 4096 - (*address & 0xfff);
    const uint64_t object_remaining = (uint64_t) dma->limit - offset + 1;
    return object_remaining < page_remaining ? object_remaining : page_remaining;
}

static uint8_t
nv4_bus_fetchb(const nv4_t *d, uint32_t address)
{
    const uint8_t value = mem_readb_phys(address);
    if (d->trace_bus)
        always_log("NV DMA R addr=%08x size=1 value=%02x\n", address, value);
    return value;
}

static uint8_t
nv4_bus_readb(const nv4_t *d, uint32_t address)
{
    uint8_t value;
    if (nv_trace_dma_replay(d->inputs, address, &value, 1))
        return value;
    value = nv4_bus_fetchb(d, address);
    nv_trace_dma_record(d->inputs, address, &value, 1);
    return value;
}

static uint32_t
nv4_bus_readl(const nv4_t *d, uint32_t address)
{
    uint32_t value;
    if (nv_trace_dma_replay(d->inputs, address, &value, sizeof(value)))
        return value;
    value = mem_readl_phys(address);
    nv_trace_dma_record(d->inputs, address, &value, sizeof(value));
    if (d->trace_bus)
        always_log("NV DMA R addr=%08x size=4 value=%08x\n", address, value);
    return value;
}

static void
nv4_bus_writeb(const nv4_t *d, uint32_t address, uint8_t value)
{
    if (d->trace_bus)
        always_log("NV DMA W addr=%08x size=1 value=%02x\n", address, value);
    nv_trace_dma_write(d->inputs, address, &value, 1);
    mem_writeb_phys(address, value);
}

static const uint8_t *
nv4_dma_system_ptr(const nv4_t *d, uint32_t address, unsigned length)
{
    if (d->trace_bus || d->inputs)
        return NULL;
    const uint8_t *memory = agpgart_bus_ptr(address, length);
    const uintptr_t offset = (uintptr_t) memory - (uintptr_t) d->svga.vram;
    if (!memory || offset <= d->svga.vram_mask || offset + length - 1 <= d->svga.vram_mask)
        return NULL;
    return memory;
}

static void
nv4_bus_read(const nv4_t *d, uint32_t address, uint8_t *dest, unsigned length)
{
    if (nv_trace_dma_replay(d->inputs, address, dest, length))
        return;
    const uint8_t *memory = nv4_dma_system_ptr(d, address, length);
    if (memory) {
        memcpy(dest, memory, length);
        return;
    }
    const unsigned copied = d->trace_bus ? 0 : mem_read_phys_block(dest, address, length);
    for (unsigned i = copied; i < length; i++)
        dest[i] = nv4_bus_fetchb(d, address + i);
    nv_trace_dma_record(d->inputs, address, dest, length);
}

static void
nv4_bus_write(const nv4_t *d, uint32_t address, const uint8_t *src, unsigned length)
{
    nv_trace_dma_write(d->inputs, address, src, length);
    const unsigned written = d->trace_bus ? 0 : mem_write_phys_block(src, address, length);
    for (unsigned i = written; i < length; i++) {
        if (d->trace_bus)
            always_log("NV DMA W addr=%08x size=1 value=%02x\n", address + i, src[i]);
        mem_writeb_phys(address + i, src[i]);
    }
}

static int
nv4_graph_read_dma(const nv4_t *d, const nv4_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
{
    for (unsigned copied = 0; copied < size;) {
        uint32_t address;
        unsigned length = nv4_dma_span(d, dma, offset + copied, 0, &address);
        if (!length)
            return 0;
        length = MIN(length, size - copied);
        if (dma->target) {
            nv4_bus_read(d, address, dest + copied, length);
        } else {
            length = nv4_graph_local_span(d, &address, length);
            memcpy(dest + copied, d->svga.vram + address, length);
        }
        copied += length;
    }
    return 1;
}

static int
nv4_graph_notifier_address(nv4_t *d, unsigned instance, unsigned slot, nv4_notifier_t *notifier)
{
    nv4_dma_t dma;
    if (!nv4_dma_load(d, instance, &dma))
        return 0;

    for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
        if (!nv4_dma_span(d, &dma, slot * 16 + i, 1, &notifier->address[i]))
            return 0;
    notifier->target = dma.target;
    return 1;
}

static void
nv4_graph_store_notifier(nv4_t *d, const nv4_notifier_t *notifier, uint16_t completion)
{
    nv4_ptimer_update(d);
    const uint64_t timestamp = d->ptimer_ticks << 5;
    for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++) {
        const uint8_t value = i < 8 ? timestamp >> (i * 8) : i >= 14 ? completion >> ((i - 14) * 8) : 0;
        if (notifier->target)
            nv4_bus_writeb(d, notifier->address[i], value);
        else
            nv4_graph_writeb(d, notifier->address[i], value);
    }
    nv_trace_checkpoint(d->inputs);
}

static int
nv4_graph_write_notifier(nv4_t *d, unsigned instance, unsigned slot, uint16_t completion)
{
    nv4_notifier_t notifier;
    if (!nv4_graph_notifier_address(d, instance, slot, &notifier))
        return 0;
    nv4_graph_store_notifier(d, &notifier, completion);
    return 1;
}

static void
nv4_graph_complete_notify(nv4_t *d, const nv4_notifier_t *notifier)
{
    nv4_graph_t *graph = &d->graph;
    if (!notifier->target && d->raster_gpu_defer) {
        for (unsigned i = 0; i < sizeof(notifier->address) / sizeof(notifier->address[0]); i++)
            nv10_raster_gpu_synchronize(d->raster_gpu, notifier->address[i], 1);
    }
    nv4_graph_store_notifier(d, notifier, 0);
    if (!notifier->target && d->raster_gpu_defer)
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
    if (graph->notify & NV4_NOTIFY_AWAKEN) {
        graph->source |= NV4_PGRAPH_NOTIFICATION;
        graph->intr |= NV4_PGRAPH_NOTIFY;
    }
    graph->notify &= ~NV4_NOTIFY_ARMED;
}

static int
nv4_graph_m2mf_copy(nv4_t *d, const nv4_m2mf_t *copy, uint32_t instances)
{
    const unsigned rows = copy->rows & 0x7ff;
    nv4_dma_t input, output;
    if (!nv4_dma_load(d, instances & 0xffff, &input) || !nv4_dma_load(d, instances >> 16, &output))
        return 0;
    if (copy->width && rows) {
        const uint64_t last_input = (uint64_t) copy->offset[0] + (uint64_t) (rows - 1) * copy->pitch[0] + copy->width - 1;
        const uint64_t last_output = (uint64_t) copy->offset[1] + (uint64_t) (rows - 1) * copy->pitch[1] + copy->width - 1;
        if (last_input > input.limit || last_output > output.limit)
            return 0;
    }

    uint8_t buffer[4096];
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t src_row = (uint64_t) copy->offset[0] + (uint64_t) row * copy->pitch[0];
        const uint64_t dst_row = (uint64_t) copy->offset[1] + (uint64_t) row * copy->pitch[1];
        for (unsigned copied = 0; copied < copy->width;) {
            uint32_t src, dst;
            const unsigned src_span = nv4_dma_span(d, &input, src_row + copied, 0, &src);
            const unsigned dst_span = nv4_dma_span(d, &output, dst_row + copied, 1, &dst);
            unsigned length = src_span < dst_span ? src_span : dst_span;
            if (!length)
                return 0;
            if (length > copy->width - copied)
                length = copy->width - copied;
            if (!input.target)
                length = nv4_graph_local_span(d, &src, length);
            if (!output.target)
                length = nv4_graph_local_span(d, &dst, length);

            if (input.target) {
                nv4_bus_read(d, src, buffer, length);
            } else {
                memcpy(buffer, &d->svga.vram[src], length);
            }
            if (output.target) {
                nv4_bus_write(d, dst, buffer, length);
            } else {
                memcpy(&d->svga.vram[dst], buffer, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
            }
            copied += length;
        }
    }
    return 1;
}

static int
nv4_graph_m2mf_transfer(nv4_t *d, unsigned subchannel, unsigned notify)
{
    nv4_graph_t *graph = &d->graph;
    if (notify > 1 || graph->m2mf.format != 0x0101)
        return 0;
    const int copied = nv4_graph_m2mf_copy(d, &graph->m2mf, nv4_graph_object(d, subchannel)[2]);
    if (!copied && d->board->chipset < 0x10)
        return 0;
    if (!nv4_graph_write_notifier(d, nv4_graph_object(d, subchannel)[1] >> 16, 1,
                                  copied ? 0 : NV4_NOTIFY_PROTECTION_FAULT))
        return 0;
    if (notify)
        graph->intr |= NV4_PGRAPH_BUFFER_NOTIFY;
    return 1;
}

static int
nv4_graph_m2mf(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_m2mf_t *copy = &d->graph.m2mf;
    switch (method) {
        case 0x30c: copy->offset[0] = data; return 1;
        case 0x310: copy->offset[1] = data; return 1;
        case 0x314: copy->pitch[0] = data & 0x7fff; return 1;
        case 0x318: copy->pitch[1] = data & 0x7fff; return 1;
        case 0x31c: copy->width = data & 0x3fffff; return 1;
        case 0x320: copy->rows = data & 0x7ff; return 1;
        case 0x324: copy->format = data & 0x707; return 1;
        case 0x328: return nv4_graph_m2mf_transfer(d, subchannel, data);
        default: return 0;
    }
}

static void
nv4_graph_set_clip(nv4_graph_t *graph, unsigned method, uint32_t data)
{
    const int extent = method == 0x304;
    for (unsigned axis = 0; axis < 2; axis++) {
        const uint16_t component = data >> (16 * axis);
        const int64_t coordinate = extent ? (int64_t) graph->clip_vertex[axis] + component :
                                           (int16_t) component;
        graph->clip_vertex[axis] = coordinate > INT32_MAX ? INT32_MAX : (int32_t) coordinate;
        graph->clip_min[axis] = graph->clip_max[axis] & 0xffff;
        graph->clip_max[axis] = graph->clip_vertex[axis] & 0x3ffff;
    }
    if (extent) {
        const uint32_t max_without_origin = (graph->vertex_valid & 0x10000000u) ? 0 : 0x40000000u;
        graph->vertex_valid = (graph->vertex_valid & ~0x50000000u) | max_without_origin;
    } else {
        graph->vertex_valid = (graph->vertex_valid & ~0x40080000u) | 0x10000000u;
    }
}

static void
nv4_graph_set_object_format(nv4_t *d, unsigned subchannel, uint32_t mask, uint32_t value)
{
    uint32_t *context = &nv4_graph_object(d, subchannel)[1];
    *context = (*context & ~mask) | value;
    nv4_graph_write_object(d, subchannel, 1);
}

static const uint8_t nv4_context_color_formats[] = { 0, 0xb, 8, 0xd };

static int
nv4_graph_indexed_class(unsigned class_id)
{
    return class_id == 0x60 || class_id == 0x64;
}

static int
nv4_graph_2d_format(nv4_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data)
{
    static const uint8_t solid_formats[] = { 0, 0xc, 9, 0xe };
    static const uint8_t upload_formats[] = { 0, 0xa, 6, 7, 0xd, 0xe };
    static const uint8_t scaled_formats[] = { 0, 6, 7, 0xd, 0xe, 0x12, 0x13, 0xa };
    if (class_id == 0x57) {
        nv4_graph_t *graph = &d->graph;
        if (method == 0x304) {
            graph->chroma = data;
            return 1;
        }
        if (method == 0x300 && data && data < sizeof(nv4_context_color_formats)) {
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            graph->context_format = (graph->context_format & ~0x3f000000u) | (format << 24);
            graph->context_valid |= 0x20000;
            return 1;
        }
        return 0;
    }
    if ((class_id == 0x4a || (class_id >= 0x5c && class_id <= 0x5e)) &&
        method == 0x300 && data && data < sizeof(solid_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) solid_formats[data] << 8);
        return 1;
    }
    if (class_id == 0x4a && method == 0x304 && (data == 1 || data == 2)) {
        nv4_graph_set_object_format(d, subchannel, 3, data);
        return 1;
    }
    if (((nv4_graph_indexed_class(class_id) && method == 0x3e8) ||
         ((class_id == 0x61 || class_id == 0x65 || class_id == 0x66 || class_id == 0x76 || class_id == 0x7b ||
           (class_id == 0x8a && d->board->chipset >= 0x10)) &&
          method == 0x300)) &&
        data && data < sizeof(upload_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) upload_formats[data] << 8);
        return 1;
    }
    if ((class_id == 0x77 || class_id == 0x89) && method == 0x300 && data && data < sizeof(scaled_formats)) {
        nv4_graph_set_object_format(d, subchannel, 0x3f00, (uint32_t) scaled_formats[data] << 8);
        return 1;
    }
    return 0;
}

static uint32_t
nv4_rgb565_to_rgb888(uint16_t color)
{
    const unsigned red = color >> 11;
    const unsigned green = (color >> 5) & 63;
    const unsigned blue = color & 31;
    return ((red << 3) | (red >> 2)) << 16 |
           ((green << 2) | (green >> 4)) << 8 |
           (blue << 3) | (blue >> 2);
}

static uint16_t
nv4_rgb888_to_rgb565(uint32_t color)
{
    return ((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f);
}

static int
nv4_graph_pattern_method(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method >= 0x400 && method < 0x440) {
        const unsigned index = method - 0x400;
        for (unsigned i = 0; i < 4; i++)
            graph->color_pattern[index + i] = ((data >> (i * 8)) & 0xff) * 0x010101;
        return 1;
    }
    if (method >= 0x500 && method < 0x580) {
        const unsigned index = (method - 0x500) >> 1;
        graph->color_pattern[index] = nv4_rgb565_to_rgb888(data);
        graph->color_pattern[index + 1] = nv4_rgb565_to_rgb888(data >> 16);
        return 1;
    }
    if (method >= 0x600 && method < 0x680) {
        const unsigned index = (method - 0x600) >> 1;
        graph->color_pattern[index] = video_15to32[data & 0x7fff] & 0xffffff;
        graph->color_pattern[index + 1] = video_15to32[(data >> 16) & 0x7fff] & 0xffffff;
        return 1;
    }
    if (method >= 0x700 && method < 0x800) {
        graph->color_pattern[(method - 0x700) >> 2] = data & 0xffffff;
        return 1;
    }
    switch (method) {
        case 0x300: {
            if (!data || data >= sizeof(nv4_context_color_formats))
                return 0;
            const uint32_t format = nv4_context_color_formats[data];
            nv4_graph_set_object_format(d, subchannel, 0x3f00, format << 8);
            graph->context_format = (graph->context_format & ~0x003f3f00u) | (format * 0x10100u);
            graph->context_valid |= 0x100000;
            return 1;
        }
        case 0x304:
            if (data != 1 && data != 2)
                return 0;
            nv4_graph_set_object_format(d, subchannel, 3, data);
            graph->context_valid |= 0x200000;
            return 1;
        case 0x308:
            if (data > 2)
                return 0;
            graph->pattern_config = (graph->pattern_config & ~3u) | data;
            return 1;
        case 0x30c:
            if (data != 1 && data != 2)
                return 0;
            graph->pattern_config = (graph->pattern_config & ~0x10u) | ((data - 1) << 4);
            graph->context_valid |= 0x400000;
            return 1;
        case 0x310:
        case 0x314:
            graph->pattern_color[(method - 0x310) >> 2] = data;
            return 1;
        case 0x318:
        case 0x31c: {
            const uint32_t bit_order = nv4_graph_object(d, subchannel)[1] & 3;
            if (bit_order != 1 && bit_order != 2)
                return 0;
            if (bit_order == 1) {
                data = ((data & 0x55555555u) << 1) | ((data >> 1) & 0x55555555u);
                data = ((data & 0x33333333u) << 2) | ((data >> 2) & 0x33333333u);
                data = ((data & 0x0f0f0f0fu) << 4) | ((data >> 4) & 0x0f0f0f0fu);
            }
            graph->pattern_bitmap[(method - 0x318) >> 2] = data;
            return 1;
        }
        default:
            return 0;
    }
}

static int
nv4_graph_bind_surface(nv4_t *d, unsigned surface, unsigned expected,
                       unsigned alignment_mask, uint32_t instance)
{
    nv4_graph_t *graph = &d->graph;
    const uint32_t offset_mask = d->board->surface_offset_mask;
    const unsigned object = instance << 4;
    const uint32_t flags = nv4_ramin_readl(d, object);
    const unsigned dma_class = flags & 0xfff;
    const uint32_t base = (nv4_ramin_readl(d, object + 8) & ~0xfffu) | (flags >> 20);
    if (dma_class != 0x30 && dma_class != 0x3d && (!expected || dma_class != expected))
        return 0;
    if ((base & alignment_mask) || ((flags >> 16) & 3))
        return 0;

    const uint32_t limit = nv4_ramin_readl(d, object + 4);
    graph->surface_base[surface] = base & offset_mask;
    graph->surface_limit[surface] = (limit & offset_mask) | 0xf;
    graph->context_valid &= ~(1u << surface);
    if (dma_class == 0x30)
        graph->surface_limit[surface] |= 0x80000000u;
    else
        graph->context_valid |= 1u << surface;
    return 1;
}

static int
nv4_graph_surface_method(nv4_t *d, unsigned class_id, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    const unsigned alignment_mask = class_id == 0x62 ? 63 : 31;
    const uint32_t pitch_mask = d->board->chipset >= 0x10 ? 0xfff0 : 0x1ff0;
    switch (method) {
        case 0x184:
            return nv4_graph_bind_surface(d, 1, 2, alignment_mask, data);
        case 0x188:
            return nv4_graph_bind_surface(d, 0, 0, alignment_mask, data);
        case 0x300: {
            static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd };
            if (!data || data >= sizeof(formats))
                return 0;
            const uint32_t format = formats[data];
            graph->surface_format = (graph->surface_format & ~0xffu) | (format * 0x11);
            return 1;
        }
        case 0x304:
            if (!(data & 0xffff) || !(data >> 16) ||
                (data & (class_id == 0x62 ? 0x003f003f : 0xe01fe01f)))
                return 0;
            graph->surface_pitch[0] = (data >> 16) & pitch_mask;
            graph->surface_pitch[1] = data & pitch_mask;
            graph->context_valid |= 0x300;
            return 1;
        case 0x308:
        case 0x30c:
            if (data & alignment_mask)
                return 0;
            graph->surface_offset[method == 0x308 ? 1 : 0] = data & d->board->surface_offset_mask;
            return 1;
        default:
            return 0;
    }
}

static int
nv4_graph_surface3d_method(nv4_t *d, unsigned method, uint32_t data, int native)
{
    nv4_graph_t *graph = &d->graph;
    switch (method) {
        case 0x300: {
            static const uint8_t formats[] = { 0, 2, 3, 5, 7, 0xb, 9, 0xa, 0xc };
            const unsigned color = data & 0xff;
            const unsigned type = (data >> 8) & 0xff;
            const unsigned width_shift = (data >> 16) & 0xff;
            const unsigned height_shift = data >> 24;
            if (!color || color >= sizeof(formats) || (type != 1 && type != 2) ||
                width_shift > 11 || height_shift > 11)
                return 0;
            graph->surface_format = (graph->surface_format & ~0xf00u) | ((uint32_t) formats[color] << 8);
            graph->surface_type = (graph->surface_type & ~3u) | type;
            graph->surface_swizzle[0] = data & 0x0f0f0000;
            return 1;
        }
        case 0x304:
            graph->clip_min[0] = graph->clip_min[1] = 0;
            graph->clip_vertex[0] = graph->clip_max[0] = data & 0xffff;
            graph->clip_vertex[1] = graph->clip_max[1] = data >> 16;
            graph->vertex_valid &= ~0x50000000u;
            return 1;
        case 0x308:
            if (!(data & 0xffff) || !(data >> 16) || (data & (native ? 0x003f003f : 0xe01fe01f)))
                return 0;
            graph->surface_pitch[2] = data & 0xffff;
            graph->surface_pitch[3] = data >> 16;
            graph->vertex_valid |= 4;
            graph->context_valid |= 0xc00;
            return 1;
        case 0x30c:
        case 0x310:
            if (data & (native ? 63 : 31))
                return 0;
            graph->surface_offset[method == 0x30c ? 2 : 3] = data & d->board->surface_offset_mask;
            graph->vertex_valid |= 8;
            return 1;
        default:
            return 0;
    }
}

static int
nv4_graph_swizzled_method(nv4_t *d, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x300) {
        static const uint8_t formats[] = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd, 0, 0 };
        const unsigned color = data & 0xffff;
        const unsigned width_shift = (data >> 16) & 0xff;
        const unsigned height_shift = data >> 24;
        if (!color || color >= sizeof(formats) || !width_shift || width_shift > 11 ||
            !height_shift || height_shift > 11)
            return 0;
        graph->surface_format = (graph->surface_format & ~0xf00000u) | ((uint32_t) formats[color] << 20);
        graph->surface_swizzle[1] = data & 0x0f0f0000;
        return 1;
    }
    if (method == 0x304 && !(data & 31)) {
        graph->surface_offset[5] = data & d->board->surface_offset_mask;
        graph->vertex_valid |= 8;
        return 1;
    }
    return 0;
}

static int
nv4_graph_texture_context(nv4_t *d, unsigned subchannel, unsigned method, uint32_t instance)
{
    const unsigned object = instance << 4;
    const uint32_t flags = nv4_ramin_readl(d, object);
    const unsigned class_id = flags & 0xfff;
    if (method != 0x18c) {
        if (class_id != 0x30 &&
            ((flags & 0x0ff00000) || (nv4_ramin_readl(d, object + 4) & 0xff) != 0xff))
            return 0;
        return nv4_graph_bind_dma(d, subchannel, method == 0x184 ? 1 : 2, 2, instance);
    }
    if (class_id != 0x53 && class_id != 0x30)
        return 0;
    uint32_t *context = &nv4_graph_object(d, subchannel)[0];
    *context &= ~0x02000000u;
    if (class_id == 0x53)
        *context |= 0x02000000u;
    nv4_graph_write_object(d, subchannel, 0);
    return 1;
}

static uint32_t
nv4_graph_pattern_pixel(const nv4_graph_t *graph, unsigned x, unsigned y, unsigned bytes)
{
    unsigned bit = ((y & 7) << 3) | (x & 7);
    if ((graph->pattern_config & 3) == 1)
        bit = x & 63;
    else if ((graph->pattern_config & 3) == 2)
        bit = y & 63;
    if (graph->pattern_config & 0x10) {
        const uint32_t color = graph->color_pattern[bit];
        return bytes == 2 ? nv4_rgb888_to_rgb565(color) : color;
    }
    return graph->pattern_color[(graph->pattern_bitmap[bit >> 5] >> (bit & 31)) & 1];
}

static void
nv4_graph_copy_solid_rows(nv4_t *d, uint32_t start, unsigned pitch, unsigned row_bytes, unsigned rows,
                          unsigned bytes_per_pixel, uint32_t value)
{
    uint8_t pattern[NV10_TILE_BLOCK];
    for (unsigned i = 0; i < bytes_per_pixel; ++i)
        pattern[i] = value >> (i * 8);
    for (unsigned length = bytes_per_pixel; length < sizeof(pattern); length *= 2)
        memcpy(pattern + length, pattern, length);

    const int uniform = value == 0 || (bytes_per_pixel == 2 ? (uint16_t) value == 0xffff : value == 0xffffffff);
    const uint8_t frame = d->svga.monitor->mon_changeframecount;
    for (unsigned row = 0; row < rows; ++row) {
        const uint32_t first = start + row * pitch;
        for (unsigned written = 0; written < row_bytes;) {
            uint32_t address = first + written;
            const unsigned span = nv4_graph_local_span(d, &address, row_bytes - written);
            const unsigned count = uniform ? span : MIN(span, sizeof(pattern));
            uint8_t *dest = d->svga.vram + address;
            if (uniform)
                memset(dest, value & 0xff, count);
            else
                memcpy(dest, pattern, count);
            const unsigned first_page = address >> 12;
            const unsigned last_page = (address + count - 1) >> 12;
            memset(d->svga.changedvram + first_page, frame, last_page - first_page + 1);
            written += count;
        }
    }
}

static int
nv4_graph_solid_rectangle(nv4_t *d, unsigned subchannel, int left, int top, int right, int bottom)
{
    nv4_graph_t *graph = &d->graph;
    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned source_format = (nv4_graph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination_format = graph->surface_format & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned class_id = context_a & 0xff;
    const int raw_y8 = destination_format == 1 && source_format == 0xe &&
                        class_id == 0x4a && d->board->chipset >= 0x10;
    const int raw_y16 = destination_format == 6 &&
                         (class_id == 0x5e || (class_id == 0x4a && d->board->chipset >= 0x10));
    const int raw_y32 = destination_format == 0xd &&
                         (class_id == 0x5e || (class_id == 0x4a && d->board->chipset >= 0x10));
    const int xrgb_fill = (destination_format == 7 ||
                           (destination_format == 0xc && d->board->chipset >= 0x10)) && source_format == 0xe;
    const int xrgb_to_565 = destination_format == 5 && source_format == 0xe &&
                            (class_id == 0x4a || (class_id == 0x5c && d->board->chipset >= 0x10));
    const uint32_t source = xrgb_to_565 ? nv4_rgb888_to_rgb565(graph->solid_color) : graph->solid_color;
    if (!(context_a & nv4_graph_surface2d_bound_mask(d)) ||
        (source_format != 0xc && !raw_y8 && !xrgb_fill && !xrgb_to_565 && !(raw_y32 && source_format == 0xe)) ||
        (destination_format != 5 && !raw_y8 && !raw_y16 && !raw_y32 && !xrgb_fill) || !pitch ||
        (graph->context_valid & 0x101) != 0x101)
        return 0;

    if (operation != 0 && operation != 1 && operation != 3)
        return 0;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const int use_pattern = (rop >> 4) != (rop & 0xf);
    if (xrgb_fill && d->board->chipset < 0x10 && rop != 0 && rop != 0xcc)
        return 0;

    if (left < 0)
        left = 0;
    if (top < 0)
        top = 0;
    const unsigned bytes_per_pixel = raw_y8 ? 1 : raw_y32 || xrgb_fill ? 4 : 2;
    if (!(raw_y32 && class_id == 0x5e) && right > (int) (pitch / bytes_per_pixel))
        right = pitch / bytes_per_pixel;
    if (left >= right || top >= bottom)
        return 1;

    const uint32_t offset = graph->surface_offset[0];
    const uint32_t base = graph->surface_base[0];
    const uint64_t last = offset + (uint64_t) (bottom - 1) * pitch + right * bytes_per_pixel - 1;
    if (last > graph->surface_limit[0] || last + base > d->svga.vram_mask)
        return 0;

    const uint64_t pixels = (uint64_t) (right - left) * (bottom - top);
    if (d->raster_gpu_defer) {
        if ((rop == 0 || rop == 0xcc) &&
            nv10_raster_gpu_fill(d->raster_gpu, base + offset, pitch, bytes_per_pixel,
                                 left, top, right, bottom, rop ? source : 0)) {
            nv10_graph_charge(d, pixels, pixels * bytes_per_pixel);
            d->svga.fullchange = d->svga.monitor->mon_changeframecount;
            return 1;
        }
        nv10_raster_gpu_flush(d->raster_gpu);
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
    }
    if (rop == 0 || rop == 0xcc) {
        nv10_graph_charge(d, pixels, bytes_per_pixel * pixels);
        nv4_graph_copy_solid_rows(d, base + offset + top * pitch + left * bytes_per_pixel, pitch,
                                  (right - left) * bytes_per_pixel, bottom - top,
                                  bytes_per_pixel, rop ? source : 0);
        return 1;
    }

    uint32_t truth[4];
    for (unsigned i = 0; i < 4; i++) {
        // ROP index order is pattern, source, destination.
        const unsigned entry = (i / 2) * 4 + (i % 2);
        truth[i] = ((rop & (1u << entry)) ? ~source : 0) |
                   ((rop & (4u << entry)) ? source : 0);
    }
    const int use_destination = truth[0] != truth[1] || truth[2] != truth[3];
    nv10_graph_charge(d, pixels, pixels * bytes_per_pixel * (1 + use_destination));
    for (int row = top; row < bottom; row++) {
        uint32_t addr = base + offset + row * pitch + left * bytes_per_pixel;
        for (int col = left; col < right; col++, addr += bytes_per_pixel) {
            uint32_t old = 0;
            if (use_destination) {
                for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                    old |= (uint32_t) nv4_graph_readb(d, addr + lane) << (lane * 8);
            }
            uint32_t value = truth[0] ^ ((truth[0] ^ truth[1]) & old);
            if (use_pattern) {
                const uint32_t pattern = nv4_graph_pattern_pixel(graph, col, row, bytes_per_pixel);
                const uint32_t high = truth[2] ^ ((truth[2] ^ truth[3]) & old);
                value ^= (value ^ high) & pattern;
            }
            for (unsigned lane = 0; lane < bytes_per_pixel; lane++)
                nv4_graph_writeb(d, addr + lane, value >> (lane * 8));
        }
    }
    return 1;
}

static void
nv4_graph_object_clip(nv4_graph_t *graph, uint32_t data)
{
    for (unsigned axis = 0; axis < 2; axis++) {
        const int16_t point = data >> (axis * 16);
        graph->object_clip_min[axis] = graph->object_clip_max[axis] & 0xffff;
        graph->object_clip_max[axis] = (uint32_t) point & 0x3ffff;
    }
}

static void
nv4_graph_solid_clip(nv4_t *d, unsigned subchannel, int bounds[4])
{
    const nv4_graph_t *graph = &d->graph;
    if (nv4_graph_object(d, subchannel)[0] & 0x2000) {
        bounds[0] = MAX(bounds[0], (int16_t) graph->clip_min[0]);
        bounds[1] = MAX(bounds[1], (int16_t) graph->clip_min[1]);
        bounds[2] = MIN(bounds[2], (int32_t) (graph->clip_max[0] << 14) >> 14);
        bounds[3] = MIN(bounds[3], (int32_t) (graph->clip_max[1] << 14) >> 14);
    }
}

static int
nv10_graph_draw_line(nv4_t *d, unsigned subchannel, int32_t x, int32_t y, int32_t end_x, int32_t end_y)
{
    const uint64_t dx = llabs((int64_t) end_x - x);
    const uint64_t dy = llabs((int64_t) end_y - y);
    const int step_x = x < end_x ? 1 : -1;
    const int step_y = y < end_y ? 1 : -1;
    int clip[] = { 0, 0, 0x8000, 0x8000 };
    nv4_graph_solid_clip(d, subchannel, clip);
    if (!dx && !dy)
        return 1;
    if (!dx || !dy) {
        // The second endpoint belongs to the next segment.
        const int64_t last_x = dx ? end_x - step_x : x;
        const int64_t last_y = dy ? end_y - step_y : y;
        const int left = MAX(clip[0], MIN(x, last_x));
        const int top = MAX(clip[1], MIN(y, last_y));
        const int right = MIN(clip[2], MAX(x, last_x) + 1);
        const int bottom = MIN(clip[3], MAX(y, last_y) + 1);
        return nv4_graph_solid_rectangle(d, subchannel, left, top, right, bottom);
    }

    const unsigned axis = dy > dx;
    const int64_t major = axis ? y : x;
    const int64_t minor = axis ? x : y;
    const int step_major = axis ? step_y : step_x;
    const int step_minor = axis ? step_x : step_y;
    const int64_t length = axis ? dy : dx;
    const uint64_t rise = axis ? dx : dy;
    // Evaluate the Bresenham sequence only where the major axis meets the clip.
    const int64_t first = step_major > 0 ? clip[axis] - major : major - clip[axis + 2] + 1;
    const int64_t end = step_major > 0 ? clip[axis + 2] - major : major - clip[axis] + 1;
    for (int64_t i = MAX(0, first); i < MIN(length, end); i++) {
        const int64_t current_minor = minor + step_minor * (int64_t) ((rise * i + length / 2) / length);
        if (current_minor < clip[axis ^ 1] || current_minor >= clip[(axis ^ 1) + 2])
            continue;
        const int current_major = major + step_major * i;
        const int px = axis ? current_minor : current_major;
        const int py = axis ? current_major : current_minor;
        if (!nv4_graph_solid_rectangle(d, subchannel, px, py, px + 1, py + 1))
            return 0;
    }
    return 1;
}

static int
nv10_graph_line_method(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    if (method >= 0x480 && method < 0x500) {
        const unsigned coordinate = (method >> 2) & 3;
        if (coordinate == 3)
            return nv10_graph_draw_line(d, subchannel, graph->line32[0], graph->line32[1], graph->line32[2], (int32_t) data);
        graph->line32[coordinate] = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480)
        return 0;
    if (!(method & 4)) {
        graph->rectangle_position = data;
        return 1;
    }
    return nv10_graph_draw_line(d, subchannel, (int16_t) graph->rectangle_position,
                               (int16_t) (graph->rectangle_position >> 16), (int16_t) data, (int16_t) (data >> 16));
}

typedef struct {
    nv4_t *device;
    unsigned subchannel;
} nv4_solid_triangle_t;

static int
nv4_graph_triangle_span(void *data, int row, int left, int right)
{
    const nv4_solid_triangle_t *triangle = data;
    return nv4_graph_solid_rectangle(triangle->device, triangle->subchannel, left, row, right, row + 1);
}

static int
nv4_graph_solid_triangle_method(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    const int mesh = method >= 0x400 && method < 0x480;
    if (!mesh && (method < 0x310 || method > 0x318))
        return 0;
    const unsigned vertex = mesh ? graph->solid_next_vertex : (method - 0x310) >> 2;
    if (method == 0x310)
        graph->solid_vertices = 0;
    graph->solid_x[vertex] = (int16_t) data;
    graph->solid_y[vertex] = (int16_t) (data >> 16);
    graph->solid_next_vertex = (vertex + 1) % 3;
    graph->solid_vertices |= 1u << vertex;
    // A mesh vertex replaces the oldest vertex and reuses the other two.
    if (mesh ? graph->solid_vertices != 7 : vertex != 2)
        return 1;

    int clip[] = { 0, 0, 0x8000, 0x8000 };
    nv4_graph_solid_clip(d, subchannel, clip);
    nv4_solid_triangle_t triangle = { d, subchannel };
    return nv4_walk_solid_triangle(graph->solid_x, graph->solid_y, clip, nv4_graph_triangle_span, &triangle);
}

static int
nv4_graph_rectangle_method(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x304) {
        graph->solid_color = data;
        return 1;
    }
    if (method < 0x400 || method >= 0x480 || (method & 8))
        return 0;
    if (!(method & 4)) {
        graph->rectangle_position = data;
        return 1;
    }
    const int left = (int16_t) graph->rectangle_position;
    const int top = (int16_t) (graph->rectangle_position >> 16);
    int bounds[] = { left, top, left + (int) (data & 0xffff), top + (int) (data >> 16) };
    nv4_graph_solid_clip(d, subchannel, bounds);
    return nv4_graph_solid_rectangle(d, subchannel, bounds[0], bounds[1], bounds[2], bounds[3]);
}

static uint32_t
nv4_rop2(unsigned rop, uint32_t source, uint32_t destination)
{
    return ((rop & 1) ? ~source & ~destination : 0) |
           ((rop & 2) ? ~source &  destination : 0) |
           ((rop & 4) ?  source & ~destination : 0) |
           ((rop & 8) ?  source &  destination : 0);
}

static int
nv4_graph_linear_pixel_address(const nv4_t *d, int x, int y, unsigned bytes, uint32_t *address)
{
    const nv4_graph_t *graph = &d->graph;
    const unsigned pitch = graph->surface_pitch[0];
    if (x < 0 || y < 0 || x >= (int) (pitch / bytes))
        return 0;
    const uint64_t offset = graph->surface_offset[0] + (uint64_t) y * pitch + x * bytes;
    const uint64_t base = graph->surface_base[0] + offset;
    if (offset + bytes - 1 > graph->surface_limit[0] || base + bytes - 1 > d->svga.vram_mask)
        return 0;
    *address = base;
    return 1;
}

static uint32_t
nv4_graph_read_pixel(nv4_t *d, uint32_t address, unsigned bytes)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < bytes; lane++)
        value |= (uint32_t) nv4_graph_readb(d, address + lane) << (lane * 8);
    return value;
}

static void
nv4_graph_write_pixel(nv4_t *d, uint32_t address, unsigned bytes, uint32_t value)
{
    for (unsigned lane = 0; lane < bytes; lane++)
        nv4_graph_writeb(d, address + lane, value >> (lane * 8));
}

static uint32_t
nv4_graph_pixel_rop(nv4_t *d, int x, int y, unsigned bytes, uint32_t source, uint32_t destination, unsigned rop)
{
    uint32_t value = nv4_rop2(rop, source, destination);
    if ((rop >> 4) != (rop & 0xf)) {
        const uint32_t pattern = nv4_graph_pattern_pixel(&d->graph, x, y, bytes);
        value ^= (value ^ nv4_rop2(rop >> 4, source, destination)) & pattern;
    }
    return value;
}

static void
nv4_graph_write_rop_pixel(nv4_t *d, int x, int y, unsigned bytes, uint32_t source, unsigned rop)
{
    uint32_t address;
    if (!nv4_graph_linear_pixel_address(d, x, y, bytes, &address))
        return;
    uint32_t value = source;
    if (rop != 0xcc)
        value = nv4_graph_pixel_rop(d, x, y, bytes, source, nv4_graph_read_pixel(d, address, bytes), rop);
    nv4_graph_write_pixel(d, address, bytes, value);
}

static int
nv4_graph_gdi_mono(nv4_t *d, unsigned subchannel, uint32_t data, int opaque)
{
    nv4_graph_t *graph = &d->graph;
    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const uint32_t context_b = nv4_graph_object(d, subchannel)[1];
    const unsigned bit_order = context_b & 3;
    const unsigned format = (context_b >> 8) & 0x3f;
    const unsigned surface_format = graph->surface_format & 0xf;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const int rgb32 = d->board->chipset >= 0x10 && format == 0xe &&
                      (surface_format == 7 || surface_format == 0xc);
    const int y8 = d->board->chipset >= 0x10 && format == 0xe && surface_format == 1;
    const int convert = d->board->chipset >= 0x10 && format == 0xe && surface_format == 5;
    if (!(context_a & nv4_graph_surface2d_bound_mask(d)) ||
        (!y8 && !rgb32 && !convert && !(format == 0xc && surface_format == 5)) ||
        (bit_order != 1 && bit_order != 2) ||
        (graph->context_valid & 0x101) != 0x101 ||
        (operation != 0 && operation != 1 && operation != 3))
        return 0;

    const unsigned width = graph->mono_size & 0xffff;
    const unsigned height = graph->mono_size >> 16;
    const unsigned out_width = opaque ? graph->mono_out_size & 0xffff : width;
    const unsigned out_height = opaque ? graph->mono_out_size >> 16 : height;
    const unsigned stride = opaque ? (width + 7) & ~7u : width;
    const uint64_t bitmap_bits = (uint64_t) stride * height;
    const int left = (int16_t) graph->object_clip_min[0];
    const int top = (int16_t) graph->object_clip_min[1];
    const int right = (int32_t) (graph->object_clip_max[0] << 14) >> 14;
    const int bottom = (int32_t) (graph->object_clip_max[1] << 14) >> 14;
    for (unsigned bit = 0; bit < 32 && graph->mono_bit < bitmap_bits; bit++, graph->mono_bit++) {
        const unsigned lane = bit_order == 1 ? bit ^ 7 : bit;
        const int foreground = (data >> lane) & 1;
        if (!foreground && !opaque)
            continue;
        const unsigned column = graph->mono_bit % stride;
        const unsigned row = graph->mono_bit / stride;
        if (column >= width || column >= out_width || row >= out_height)
            continue;
        const int x = (int16_t) graph->mono_position + (int) column;
        const int y = (int16_t) (graph->mono_position >> 16) + (int) row;
        if (x >= left && x < right && y >= top && y < bottom) {
            const uint32_t color = foreground ? graph->mono_color : graph->mono_background;
            nv4_graph_write_rop_pixel(d, x, y, y8 ? 1 : rgb32 ? 4 : 2,
                                      convert ? nv4_rgb888_to_rgb565(color) : color, rop);
        }
    }
    return 1;
}

static int
nv4_graph_gdi_draw(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x3fc || method == 0x5fc) {
        graph->solid_color = data;
        return 1;
    }
    switch (method) {
        case 0x5f4:
        case 0x5f8:
        case 0x7ec:
        case 0x7f0:
        case 0xbe4:
        case 0xbe8:
        case 0xff4:
        case 0xff8:
            nv4_graph_object_clip(graph, data);
            return 1;
        case 0xbec:
            graph->mono_background = data;
            return 1;
        case 0x7f4:
        case 0xbf0:
        case 0xffc:
            graph->mono_color = data;
            return 1;
        case 0x7f8:
        case 0xbf4:
            graph->mono_size = data;
            graph->mono_bit = 0;
            return 1;
        case 0xbf8:
            graph->mono_out_size = data;
            return 1;
        case 0x7fc:
        case 0xbfc:
            graph->mono_position = data;
            return 1;
        default:
            break;
    }
    if (method >= 0x800 && method < 0xa00)
        return nv4_graph_gdi_mono(d, subchannel, data, 0);
    if (method >= 0xc00 && method < 0xe00)
        return nv4_graph_gdi_mono(d, subchannel, data, 1);
    if (method >= 0x400 && method < 0x500) {
        if (method & 4) {
            const int x = (int16_t) (graph->rectangle_position >> 16);
            const int y = (int16_t) graph->rectangle_position;
            return nv4_graph_solid_rectangle(d, subchannel, x, y,
                                              x + (int) (data >> 16), y + (int) (data & 0xffff));
        }
        graph->rectangle_position = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x700) {
        if (!(method & 4)) {
            graph->rectangle_position = data;
            return 1;
        }
        const int x0 = (int16_t) graph->rectangle_position;
        const int y0 = (int16_t) (graph->rectangle_position >> 16);
        const int x1 = (int16_t) data;
        const int y1 = (int16_t) (data >> 16);
        const int clip_left = (int16_t) graph->object_clip_min[0];
        const int clip_top = (int16_t) graph->object_clip_min[1];
        const int clip_right = (int32_t) (graph->object_clip_max[0] << 14) >> 14;
        const int clip_bottom = (int32_t) (graph->object_clip_max[1] << 14) >> 14;
        return nv4_graph_solid_rectangle(d, subchannel, x0 > clip_left ? x0 : clip_left,
                                          y0 > clip_top ? y0 : clip_top,
                                          x1 < clip_right ? x1 : clip_right,
                                          y1 < clip_bottom ? y1 : clip_bottom);
    }
    return 0;
}

static int nv4_blit_color_key(const nv4_graph_t *graph, uint16_t *key);

static uint32_t
nv10_graph_premultiplied_pixel(uint32_t source, uint32_t factor, uint32_t destination, int blend)
{
    const unsigned alpha = ((source >> 24) * (factor >> 24) + 127) / 255;
    uint32_t result = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        unsigned value = (((source >> lane) & 255) * ((factor >> lane) & 255) + 127) / 255;
        if (blend)
            value += (((destination >> lane) & 255) * (255 - alpha) + 127) / 255;
        result |= (uint32_t) MIN(value, 255u) << lane;
    }
    return result;
}

static void
nv4_graph_write_image_pixel(nv4_t *d, uint32_t context_a, int x, int y, uint32_t color, unsigned rop)
{
    nv4_graph_t *graph = &d->graph;
    if ((context_a & 0x2000) &&
        (x < (int16_t) graph->clip_min[0] || y < (int16_t) graph->clip_min[1] ||
         (int32_t) (graph->clip_max[0] << 14) >> 14 <= x ||
         (int32_t) (graph->clip_max[1] << 14) >> 14 <= y))
        return;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned format = graph->surface_format & 0xf;
    const unsigned bytes = format == 1 ? 1 : format == 5 ? 2 : 4;
    uint32_t address;
    if (!nv4_graph_linear_pixel_address(d, x, y, bytes, &address))
        return;
    const uint32_t rgb = bytes == 2 ? nv4_rgb888_to_rgb565(color) : color;
    if (context_a & 0x1000) {
        uint16_t key;
        if (bytes == 2 ? nv4_blit_color_key(graph, &key) && rgb == key :
                         (graph->chroma >> 24) && !((color ^ graph->chroma) & (bytes == 1 ? 0xff : 0xffffff)))
            return;
    }
    uint32_t result = rgb;
    if (operation >= 4) {
        const unsigned blend = operation == 5;
        const uint32_t dest = blend ? nv4_graph_read_pixel(d, address, bytes) : 0;
        const uint32_t old = bytes == 2 ? nv4_rgb565_to_rgb888(dest) | 0xff000000u : dest;
        result = nv10_graph_premultiplied_pixel(color, graph->beta4, old, blend);
        if (bytes == 2)
            result = nv4_rgb888_to_rgb565(result);
    } else if (rop != 0xcc) {
        result = nv4_graph_pixel_rop(d, x, y, bytes, rgb, nv4_graph_read_pixel(d, address, bytes), rop);
    }
    nv4_graph_write_pixel(d, address, bytes, result);
}

static void
nv4_graph_upload_pixel(nv4_t *d, uint32_t context_a, uint32_t color, unsigned rop)
{
    nv4_graph_t *graph = &d->graph;
    const unsigned width = graph->image_in_size & 0xffff;
    const unsigned height = graph->image_in_size >> 16;
    if (!width || graph->image_row >= height)
        return;

    const unsigned column = graph->image_column;
    const unsigned row = graph->image_row;
    if (++graph->image_column == width) {
        graph->image_column = 0;
        graph->image_row++;
    }

    const int x = (int16_t) graph->image_position + (int) column;
    const int y = (int16_t) (graph->image_position >> 16) + (int) row;
    if (column < (graph->image_out_size & 0xffff) && row < (graph->image_out_size >> 16))
        nv4_graph_write_image_pixel(d, context_a, x, y, color, rop);
}

static int
nv4_graph_upload_indexed(nv4_t *d, unsigned subchannel, uint32_t context_a, unsigned format, uint32_t data, unsigned rop)
{
    nv4_graph_t *graph = &d->graph;
    nv4_dma_t dma;
    if (!nv4_dma_load(d, nv4_graph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;

    const unsigned bits = graph->index_format ? 4 : 8;
    const unsigned pixels = 32 / bits;
    const unsigned index_mask = (1u << bits) - 1;
    const unsigned entry_bytes = format == 0xa ? 2 : 4;
    uint32_t colors[8];
    for (unsigned i = 0; i < pixels; i++) {
        // I4 consumes the high nibble of each little-endian byte first.
        const unsigned shift = bits == 4 ? (i * 4) ^ 4 : i * 8;
        const unsigned index = (data >> shift) & index_mask;
        const uint64_t offset = (uint64_t) graph->palette_offset + index * entry_bytes;
        uint8_t entry[4];
        if (!nv4_graph_read_dma(d, &dma, offset, entry, entry_bytes))
            return 0;
        uint32_t color = 0;
        for (unsigned lane = 0; lane < entry_bytes; lane++)
            color |= (uint32_t) entry[lane] << (lane * 8);
        colors[i] = format == 0xa ? nv4_rgb565_to_rgb888(color) | 0xff000000u :
                    format == 0xe ? color | 0xff000000u : color;
    }
    for (unsigned i = 0; i < pixels; i++)
        nv4_graph_upload_pixel(d, context_a, colors[i], rop);
    return 1;
}

static int
nv4_graph_cpu_upload(nv4_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    const int indexed = nv4_graph_indexed_class(class_id);
    const unsigned geometry = indexed ? 0x3f4 : 0x304;
    if (indexed && method == 0x3ec && data <= 1) {
        graph->index_format = data;
        return 1;
    }
    if (indexed && method == 0x3f0) {
        graph->palette_offset = data;
        return 1;
    }
    switch (method - geometry) {
        case 0:
            graph->image_position = data;
            return 1;
        case 4:
            graph->image_out_size = data;
            return 1;
        case 8:
            graph->image_in_size = data;
            graph->image_column = graph->image_row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }
    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const unsigned format = (nv4_graph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned surface_format = graph->surface_format & 0xf;
    const int celsius = d->board->chipset >= 0x10;
    const int raw_y32 = surface_format == 0xd && format == 0xd && rop == 0xcc && operation < 4;
    const int legacy_format = (format == (indexed ? 0xe : 0xa) && surface_format == 5) ||
                              (celsius && class_id == 0x61 && ((format == 0xe && surface_format == 7) || raw_y32));
    const int legacy = legacy_format &&
                       !(context_a & 0x1000) && (operation == 0 || operation == 1 || operation == 3);
    const int native = celsius && (class_id == 0x64 || class_id == 0x65 || class_id == 0x8a);
    const int raw_y8 = !indexed && surface_format == 1 && format == 0xe && operation < 4;
    const int native_format = raw_y32 || ((format == 0xa || format == 0xd || format == 0xe) &&
                              (surface_format == 5 || surface_format == 7 || surface_format == 0xc));
    if (!(context_a & nv4_graph_surface2d_bound_mask(d)) || (context_a & 0x4000) ||
        (!legacy && !(native && (native_format || raw_y8) && operation <= 5 && operation != 2)) ||
        (graph->context_valid & 0x101) != 0x101)
        return 0;

    if (indexed)
        return nv4_graph_upload_indexed(d, subchannel, context_a, format, data, rop);
    const int paired = class_id == 0x8a;
    if (paired && !(method & 4)) {
        graph->image_low = data;
        return 1;
    }
    const uint32_t words[] = { graph->image_low, data };
    for (unsigned i = !paired; i < 2; i++) {
        if (raw_y8) {
            for (unsigned lane = 0; lane < 32; lane += 8)
                nv4_graph_upload_pixel(d, context_a, (words[i] >> lane) & 255, rop);
        } else if (format == 0xa) {
            nv4_graph_upload_pixel(d, context_a, nv4_rgb565_to_rgb888(words[i]) | 0xff000000u, rop);
            nv4_graph_upload_pixel(d, context_a, nv4_rgb565_to_rgb888(words[i] >> 16) | 0xff000000u, rop);
        } else {
            const uint32_t color = format == 0xe ? words[i] | 0xff000000u : words[i];
            nv4_graph_upload_pixel(d, context_a, color, rop);
        }
    }
    return 1;
}

static int
nv10_graph_stretched_image(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    nv4_stretched_image_t *image = &graph->stretched_image;
    switch (method) {
        case 0x304: image->size = data; return 1;
        case 0x308: image->dx_du = data; return 1;
        case 0x30c: image->dy_dv = data; return 1;
        case 0x310: image->clip_point = data; return 1;
        case 0x314: image->clip_size = data; return 1;
        case 0x318:
            image->point = data;
            image->column = image->row = 0;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }

    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned format = (nv4_graph_object(d, subchannel)[1] >> 8) & 0x3f;
    const unsigned destination = graph->surface_format & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned bytes = destination == 5 ? 2 : 4;
    if ((context_a & 0x02004000) != 0x02000000 || (graph->context_valid & 0x101) != 0x101 ||
        operation == 2 || operation > 5 || !pitch || image->dx_du <= 0 || image->dy_dv <= 0 ||
        (destination != 5 && destination != 7 && destination != 0xc) ||
        (format != 0xa && format != 0xd && format != 0xe))
        return 0;

    const unsigned width = image->size & 0xffff;
    const unsigned height = image->size >> 16;
    const int clip_x = (int16_t) image->clip_point;
    const int clip_y = (int16_t) (image->clip_point >> 16);
    const int clip_left = MAX(0, clip_x);
    const int clip_top = MAX(0, clip_y);
    const int clip_right = MIN((int) (pitch / bytes), clip_x + (int) (image->clip_size & 0xffff));
    const uint32_t base = graph->surface_base[0];
    const uint32_t offset = graph->surface_offset[0];
    if (base > d->svga.vram_mask)
        return 0;
    const uint32_t limit = MIN(graph->surface_limit[0], d->svga.vram_mask - base);
    if (offset > limit)
        return 0;
    const int clip_bottom = MIN((int) ((limit - offset) / pitch + 1), clip_y + (int) (image->clip_size >> 16));
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned count = format == 0xa ? 2 : 1;
    const int64_t origin_x = (int16_t) image->point * 0x10000ll;
    const int64_t origin_y = (int16_t) (image->point >> 16) * 0x10000ll;
    for (unsigned i = 0; i < count && width && image->row < height; i++) {
        const int64_t x = origin_x + (int64_t) image->column * image->dx_du;
        const int64_t y = origin_y + (int64_t) image->row * image->dy_dv;
        const int left = MAX(clip_left, (x + 0xfffff) >> 20);
        const int top = MAX(clip_top, (y + 0xfffff) >> 20);
        const int right = MIN(clip_right, (x + image->dx_du + 0xfffff) >> 20);
        const int bottom = MIN(clip_bottom, (y + image->dy_dv + 0xfffff) >> 20);
        const uint32_t color = format == 0xa ? nv4_rgb565_to_rgb888((uint16_t) (data >> (i * 16))) | 0xff000000u :
                               format == 0xe ? data | 0xff000000u : data;
        for (int py = top; py < bottom; py++)
            for (int px = left; px < right; px++)
                nv4_graph_write_image_pixel(d, context_a, px, py, color, rop);
        if (++image->column == width) {
            image->column = 0;
            image->row++;
            break;
        }
    }
    return 1;
}

static int
nv4_blit_color_key(const nv4_graph_t *graph, uint16_t *key)
{
    const uint32_t color = graph->chroma;
    switch ((graph->context_format >> 24) & 0x3f) {
        case 0x8:
            // Expand the five-bit green channel when converting A1RGB555 to RGB565.
            *key = ((color & 0x7fe0) << 1) | ((color >> 4) & 0x20) | (color & 0x1f);
            return !!(color & 0x8000);
        case 0xb:
            *key = color;
            return !!(color >> 24);
        default:
            *key = nv4_rgb888_to_rgb565(color);
            return !!(color >> 24);
    }
}

static int
nv4_graph_blit(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (method == 0x300 || method == 0x304) {
        graph->blit_position[method == 0x300 ? 1 : 0] = data;
        return 1;
    }
    if (method != 0x308)
        return 0;
    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned rop = operation == 1 ? graph->rop : 0xcc;
    const unsigned formats = graph->surface_format & 0xff;
    const int nv10 = d->board->chipset >= 0x10;
    const unsigned bytes_per_pixel = nv10 && formats == 0x11 ? 1 :
                                     nv10 && (formats == 0x77 || formats == 0xcc || formats == 0xdd) ? 4 : 2;
    uint16_t key565 = 0;
    const int keyed = (context_a & 0x1000) && (bytes_per_pixel == 2 ?
                      nv4_blit_color_key(graph, &key565) : !!(graph->chroma >> 24));
    if (!(context_a & nv4_graph_surface2d_bound_mask(d)) || (context_a & 0x4000) ||
        (operation != 0 && operation != 1 && operation != 3) ||
        (!nv10 && (rop >> 4) != (rop & 0xf)) ||
        (formats != 0x55 && bytes_per_pixel == 2 && !(formats == 0x66 && rop == 0xcc && !keyed)) ||
        (graph->context_valid & 0x303) != 0x303)
        return 0;

    int coords[2][2], lengths[2];
    for (unsigned axis = 0; axis < 2; axis++) {
        int first = 0;
        int end = (uint16_t) (data >> (axis * 16));
        for (unsigned surface = 0; surface < 2; surface++) {
            const int coord = (int16_t) (graph->blit_position[surface] >> (axis * 16));
            coords[surface][axis] = coord;
            if (coord < -first)
                first = -coord;
            if (axis == 0) {
                const int available = (int) (graph->surface_pitch[surface] / bytes_per_pixel) - coord;
                if (available < end)
                    end = available;
            }
        }
        if (context_a & 0x2000) {
            const int minimum = (int16_t) graph->clip_min[axis] - coords[0][axis];
            const int maximum = ((int32_t) (graph->clip_max[axis] << 14) >> 14) - coords[0][axis];
            if (minimum > first)
                first = minimum;
            if (maximum < end)
                end = maximum;
        }
        if (first >= end)
            return 1;
        lengths[axis] = end - first;
        coords[0][axis] += first;
        coords[1][axis] += first;
    }

    const uint32_t bytes = lengths[0] * bytes_per_pixel;
    uint32_t address[2], last[2];
    for (unsigned surface = 0; surface < 2; surface++) {
        const unsigned pitch = graph->surface_pitch[surface];
        const uint64_t offset = graph->surface_offset[surface] +
                                (uint64_t) coords[surface][1] * pitch + coords[surface][0] * bytes_per_pixel;
        const uint64_t limit = offset + (uint64_t) (lengths[1] - 1) * pitch + bytes - 1;
        if (limit > graph->surface_limit[surface] || limit + graph->surface_base[surface] > d->svga.vram_mask)
            return 0;
        address[surface] = graph->surface_base[surface] + offset;
        last[surface] = graph->surface_base[surface] + limit;
    }
    if (d->raster_gpu_defer && rop == 0xcc && formats == 0x55 && !keyed &&
        nv10_raster_gpu_copy(d->raster_gpu, address[1], address[0], graph->surface_pitch[1],
                            graph->surface_pitch[0], lengths[0], lengths[1])) {
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
        return 1;
    }
    if (d->raster_gpu_defer) {
        for (unsigned surface = 0; surface < 2; ++surface)
            nv10_raster_gpu_synchronize(d->raster_gpu, address[surface], last[surface] - address[surface] + 1);
    }
    const int overlap = address[0] <= last[1] && address[1] <= last[0];
    if (overlap && graph->surface_pitch[0] != graph->surface_pitch[1])
        return 0;
    const int backwards = overlap && address[0] > address[1];
    uint8_t *tiled_row = NULL;
    if (d->graph_map.active && rop == 0xcc && !keyed) {
        tiled_row = malloc(bytes);
        if (!tiled_row)
            return 0;
    }
    for (int i = 0; i < lengths[1]; i++) {
        const int row = backwards ? lengths[1] - 1 - i : i;
        const uint32_t out = address[0] + row * graph->surface_pitch[0];
        const uint32_t in = address[1] + row * graph->surface_pitch[1];
        uint8_t *pixels = d->svga.vram;
        if (tiled_row) {
            for (unsigned x = 0; x < bytes;) {
                uint32_t src = in + x;
                const unsigned length = nv4_graph_local_span(d, &src, bytes - x);
                memcpy(tiled_row + x, pixels + src, length);
                x += length;
            }
            for (unsigned x = 0; x < bytes;) {
                uint32_t dst = out + x;
                const unsigned length = nv4_graph_local_span(d, &dst, bytes - x);
                memcpy(pixels + dst, tiled_row + x, length);
                d->svga.changedvram[dst >> 12] = d->svga.monitor->mon_changeframecount;
                x += length;
            }
        } else if (rop == 0xcc && !keyed) {
            memmove(&pixels[out], &pixels[in], bytes);
        } else {
            for (uint32_t x = 0; x < bytes; x += bytes_per_pixel) {
                const uint32_t shift = backwards ? bytes - bytes_per_pixel - x : x;
                const uint32_t src = in + shift;
                const uint32_t dst = out + shift;
                const uint32_t a = nv4_graph_read_pixel(d, src, bytes_per_pixel);
                if (keyed && (bytes_per_pixel == 2 ? a == key565 :
                             !((a ^ graph->chroma) & (bytes_per_pixel == 1 ? 0xff : 0xffffff))))
                    continue;
                const uint32_t b = nv4_graph_read_pixel(d, dst, bytes_per_pixel);
                const uint32_t color = nv4_graph_pixel_rop(d, coords[0][0] + shift / bytes_per_pixel,
                                                           coords[0][1] + row, bytes_per_pixel, a, b, rop);
                nv4_graph_write_pixel(d, dst, bytes_per_pixel, color);
            }
        }
        for (uint32_t page = out >> 12; page <= ((out + bytes - 1) >> 12); page++)
            d->svga.changedvram[page] = d->svga.monitor->mon_changeframecount;
    }
    free(tiled_row);
    if (d->raster_gpu_defer)
        nv10_raster_gpu_written(d->raster_gpu, address[0], last[0] - address[0] + 1);
    return 1;
}

static int
nv10_graph_texture_upload(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    switch (method) {
        case 0x304:
            graph->image_position = data;
            return 1;
        case 0x308:
            graph->image_in_size = data;
            graph->image_column = graph->image_row = 0;
            return 1;
        case 0x30c:
        case 0x310:
            graph->tfc_clip[(method - 0x30c) >> 2] = data;
            return 1;
        default:
            if (method < 0x400)
                return 0;
            break;
    }

    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const unsigned format = (nv4_graph_object(d, subchannel)[1] >> 8) & 0x3f;
    const int swizzled = (context_a & 0x4000) != 0;
    const unsigned surface = swizzled ? 5 : 0;
    const unsigned surface_format = (graph->surface_format >> (swizzled ? 20 : 0)) & 0xf;
    const unsigned source_bytes = format == 0xa ? 2 : format == 0xe ? 4 : 0;
    const unsigned dest_bytes = surface_format == 1 ? 1 : surface_format == 5 ? 2 : surface_format == 7 ? 4 : 0;
    const unsigned validity = swizzled ? 0x20 : 0x101;
    if (!(context_a & 0x02000000) || (graph->context_valid & validity) != validity ||
        !source_bytes || !dest_bytes || (dest_bytes != 1 && dest_bytes != source_bytes))
        return 0;

    if (!(method & 4)) {
        graph->tfc_low = data;
        return 1;
    }
    const unsigned log_width = (graph->surface_swizzle[1] >> 16) & 0xf;
    const unsigned log_height = (graph->surface_swizzle[1] >> 24) & 0xf;
    const unsigned pitch = graph->surface_pitch[0];
    const unsigned width = swizzled ? 1u << log_width : pitch / dest_bytes;
    const unsigned image_width = graph->image_in_size & 0xffff;
    const unsigned image_height = graph->image_in_size >> 16;
    const unsigned pixels = 8 / source_bytes;
    const uint64_t packet = graph->tfc_low | ((uint64_t) data << 32);
    const uint32_t base = graph->surface_base[surface];
    const uint32_t offset = graph->surface_offset[surface];
    const uint64_t end = (uint64_t) graph->surface_limit[surface] + 1;
    if (base > d->svga.vram_mask || offset >= end ||
        (swizzled && (offset + ((uint64_t) width << log_height) * dest_bytes > end ||
                      base + offset + ((uint64_t) width << log_height) * dest_bytes > (uint64_t) d->svga.vram_mask + 1)))
        return 0;
    if (!image_width)
        return 1;

    const int left = graph->tfc_clip[0] & 0xffff;
    const int top = graph->tfc_clip[1] & 0xffff;
    const int right = left + (graph->tfc_clip[0] >> 16);
    const int bottom = top + (graph->tfc_clip[1] >> 16);
    for (unsigned i = 0; i < pixels && graph->image_row < image_height; i++) {
        const int x = (int16_t) graph->image_position + (int) graph->image_column;
        const int y = (int16_t) (graph->image_position >> 16) + (int) graph->image_row;
        if (++graph->image_column == image_width) {
            graph->image_column = 0;
            graph->image_row++;
        }
        if (x < left || x >= right || y < top || y >= bottom || x >= (int) width ||
            (swizzled && y >= (int) (1u << log_height)))
            continue;

        const uint64_t texel = offset + (swizzled ?
                               (uint64_t) gfx3d_morton_index(x, y, log_width, log_height) * dest_bytes :
                               (uint64_t) y * pitch + x * dest_bytes);
        if (texel + dest_bytes > end || base + texel + dest_bytes > (uint64_t) d->svga.vram_mask + 1)
            return 0;
        const uint32_t address = base + texel;
        const uint32_t color = packet >> (i * source_bytes * 8);
        for (unsigned lane = 0; lane < dest_bytes; lane++)
            nv4_graph_writeb(d, address + lane, color >> (lane * 8));
    }
    return 1;
}

static uint32_t
nv4_scaled_pixel(const uint8_t *pixel, unsigned format)
{
    const uint32_t low = pixel[0] | (uint32_t) pixel[1] << 8;
    if (format == 0xa)
        return nv4_rgb565_to_rgb888(low) | 0xff000000u;
    const uint32_t alpha = format == 0xe ? 255 : pixel[3];
    return low | (uint32_t) pixel[2] << 16 | alpha << 24;
}

static unsigned
nv4_scaled_sample(int64_t position, unsigned size)
{
    return MIN(MAX(position, 0) >> 20, (int64_t) size - 1);
}

static uint32_t
nv4_scaled_lerp(uint32_t first, uint32_t second, unsigned fraction)
{
    uint32_t value = 0;
    for (unsigned lane = 0; lane < 32; lane += 8) {
        const unsigned a = (first >> lane) & 255;
        const unsigned b = (second >> lane) & 255;
        value |= ((a * (256 - fraction) + b * fraction + 128) >> 8) << lane;
    }
    return value;
}

static int
nv4_scaled_upload(nv4_t *d, unsigned subchannel, uint32_t point)
{
    nv4_graph_t *graph = &d->graph;
    const nv4_scaled_image_t *image = &graph->scaled_image;
    const uint32_t context_a = nv4_graph_object(d, subchannel)[0];
    const uint32_t context_b = nv4_graph_object(d, subchannel)[1];
    const unsigned pitch = image->input_format & 0xffff;
    const unsigned source_format = (context_b >> 8) & 0x3f;
    const int native = (context_a & 0xff) == 0x89;
    const int swizzled = context_a & 0x4000;
    const unsigned operation = (context_a >> 15) & 7;
    const unsigned dest_format = (graph->surface_format >> (swizzled ? 20 : 0)) & 0xf;
    const unsigned bytes = source_format == 0xa ? 2 : source_format == 0xd || source_format == 0xe ? 4 : 0;
    const uint32_t surface_bound = native ? 0x02000000 : 0x01000000;
    const unsigned origin = (image->input_format >> 16) & 0xff;
    const unsigned filter = image->input_format >> 24;
    if (!(context_a & surface_bound) || !bytes || !pitch ||
        (origin != 1 && origin != 2) || filter > 1)
        return 0;
    if (swizzled) {
        if (operation != 3 || !(graph->context_valid & 0x20) || filter || (point & 0x000f000f) ||
            image->du_dx != 0x100000 || image->dv_dy != 0x100000 ||
            !((source_format == 0xa && dest_format == 5) || (source_format == 0xd && dest_format == 0xc)))
            return 0;
    } else if (!native || (operation > 5 || operation == 2) ||
               (graph->context_valid & 0x101) != 0x101 ||
               (dest_format != 5 && dest_format != 7 && dest_format != 0xc)) {
        return 0;
    }

    const unsigned log_width = (graph->surface_swizzle[1] >> 16) & 0xf;
    const unsigned log_height = (graph->surface_swizzle[1] >> 24) & 0xf;
    if (swizzled && (log_width > 11 || log_height > 11))
        return 0;
    const unsigned width = swizzled ? 1u << log_width : graph->surface_pitch[0] / (dest_format == 5 ? 2 : 4);
    const unsigned height = swizzled ? 1u << log_height : 0x10000;
    const int out_x = (int16_t) image->output_point;
    const int out_y = (int16_t) (image->output_point >> 16);
    const int clip_x = (int16_t) image->clip_point;
    const int clip_y = (int16_t) (image->clip_point >> 16);
    const int clip_end_x = clip_x + (int) (image->clip_size & 0xffff);
    const int clip_end_y = clip_y + (int) (image->clip_size >> 16);
    int left = out_x > clip_x ? out_x : clip_x;
    int top = out_y > clip_y ? out_y : clip_y;
    int right = out_x + (int) (image->output_size & 0xffff);
    int bottom = out_y + (int) (image->output_size >> 16);
    left = left < 0 ? 0 : left;
    top = top < 0 ? 0 : top;
    right = right < clip_end_x ? right : clip_end_x;
    bottom = bottom < clip_end_y ? bottom : clip_end_y;
    right = right < (int) width ? right : (int) width;
    bottom = bottom < (int) height ? bottom : (int) height;
    if (left >= right || top >= bottom)
        return 1;

    const unsigned input_width = image->input_size & 0xffff;
    const unsigned input_height = image->input_size >> 16;
    if (!input_width || !input_height)
        return 0;
    const int32_t step_x = image->du_dx;
    const int32_t step_y = image->dv_dy;
    // Bilinear interpolation is relative to texel centers. Point sampling
    // selects the nearest center with the configured coordinate origin.
    const int bias = filter ? (origin == 2 ? -0x80000 : 0) : (origin == 1 ? 0x80000 : 0);
    const int64_t start_x = (int16_t) point * 0x10000ll + (int64_t) (left - out_x) * step_x + bias;
    const int64_t start_y = (int16_t) (point >> 16) * 0x10000ll + (int64_t) (top - out_y) * step_y + bias;
    const int64_t end_x = start_x + (int64_t) (right - left - 1) * step_x;
    const int64_t end_y = start_y + (int64_t) (bottom - top - 1) * step_y;
    const unsigned src_x = nv4_scaled_sample(MIN(start_x, end_x), input_width);
    const unsigned src_y = nv4_scaled_sample(MIN(start_y, end_y), input_height);
    const unsigned src_right = nv4_scaled_sample(MAX(start_x, end_x) + filter * 0x100000, input_width);
    const unsigned src_bottom = nv4_scaled_sample(MAX(start_y, end_y) + filter * 0x100000, input_height);
    if (swizzled && (start_x < 0 || start_y < 0 ||
                     src_right - src_x + 1 != (unsigned) (right - left) ||
                     src_bottom - src_y + 1 != (unsigned) (bottom - top)))
        return 0;
    const unsigned row_bytes = (src_right - src_x + 1) * bytes;
    const unsigned rows = src_bottom - src_y + 1;
    const uint32_t offset = graph->surface_offset[5];
    const uint32_t base = graph->surface_base[5];
    if (swizzled) {
        const uint64_t last = offset + (uint64_t) width * height * bytes - 1;
        if (last > graph->surface_limit[5] || base + last > d->svga.vram_mask)
            return 0;
    }

    nv4_dma_t dma;
    if (!nv4_dma_load(d, nv4_graph_object(d, subchannel)[2] & 0xffff, &dma))
        return 0;
    const uint64_t image_bytes = (uint64_t) row_bytes * rows;
    if (image_bytes > (uint64_t) d->svga.vram_mask + 1)
        return 0;
    uint8_t *pixels = malloc(image_bytes);
    if (!pixels)
        return 0;
    for (unsigned row = 0; row < rows; row++) {
        const uint64_t start = (uint64_t) image->input_offset + (src_y + row) * pitch + src_x * bytes;
        if (!nv4_graph_read_dma(d, &dma, start, pixels + row * row_bytes, row_bytes)) {
            free(pixels);
            return 0;
        }
    }
    for (int y = top; y < bottom; y++) {
        const int64_t v = start_y + (int64_t) (y - top) * step_y;
        const unsigned sy = nv4_scaled_sample(v, input_height);
        const uint8_t *row = pixels + (sy - src_y) * row_bytes;
        for (int x = left; x < right; x++) {
            const int64_t u = start_x + (int64_t) (x - left) * step_x;
            const unsigned sx = nv4_scaled_sample(u, input_width);
            const uint8_t *pixel = row + (sx - src_x) * bytes;
            uint32_t color = 0;
            if (swizzled) {
                const uint32_t address = base + offset + gfx3d_morton_index(x, y, log_width, log_height) * bytes;
                for (unsigned lane = 0; lane < bytes; lane++)
                    color |= (uint32_t) pixel[lane] << (lane * 8);
                nv4_graph_write_pixel(d, address, bytes, color);
            } else {
                color = nv4_scaled_pixel(pixel, source_format);
                if (filter) {
                    const unsigned nx = nv4_scaled_sample(u + 0x100000, input_width);
                    const unsigned ny = nv4_scaled_sample(v + 0x100000, input_height);
                    const uint8_t *next = pixels + (ny - src_y) * row_bytes;
                    const unsigned fx = (u >> 12) & 255;
                    const unsigned fy = (v >> 12) & 255;
                    const uint32_t a = nv4_scaled_lerp(color, nv4_scaled_pixel(row + (nx - src_x) * bytes, source_format), fx);
                    const uint32_t b = nv4_scaled_lerp(nv4_scaled_pixel(next + (sx - src_x) * bytes, source_format),
                                                     nv4_scaled_pixel(next + (nx - src_x) * bytes, source_format), fx);
                    color = nv4_scaled_lerp(a, b, fy);
                }
                nv4_graph_write_image_pixel(d, context_a, x, y, color, operation == 1 ? graph->rop : 0xcc);
            }
        }
    }
    free(pixels);
    return 1;
}

static int
nv4_graph_scaled_image(nv4_t *d, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_scaled_image_t *image = &d->graph.scaled_image;
    switch (method) {
        case 0x308: image->clip_point = data; return 1;
        case 0x30c: image->clip_size = data; return 1;
        case 0x310: image->output_point = data; return 1;
        case 0x314: image->output_size = data; return 1;
        case 0x318: image->du_dx = data; return 1;
        case 0x31c: image->dv_dy = data; return 1;
        case 0x400: image->input_size = data; return 1;
        case 0x404: image->input_format = data; return 1;
        case 0x408: image->input_offset = data; return 1;
        case 0x40c: return nv4_scaled_upload(d, subchannel, data);
        default: return 0;
    }
}

typedef struct {
    uint32_t color_end, depth_end;
} nv4_triangle_bounds_t;

static int
nv4_graph_triangle_target(const nv4_t *d, unsigned color_bytes, unsigned depth_bytes,
                          const int32_t clip[4], nv4_triangle_target_t *target, nv4_triangle_bounds_t *bounds)
{
    const nv4_graph_t *graph = &d->graph;
    if ((graph->surface_type & 3) != 1 || !(graph->context_valid & 4) || !graph->surface_pitch[2])
        return -1;

    *target = (nv4_triangle_target_t) {
        .color_offset = graph->surface_base[2] + graph->surface_offset[2],
        .color_pitch = graph->surface_pitch[2],
        .depth_offset = graph->surface_base[3] + graph->surface_offset[3],
        .depth_pitch = graph->surface_pitch[3],
        .color_format = (graph->surface_format >> 8) & 15,
        .left = clip[0],
        .top = clip[1],
        .right = clip[2],
        .bottom = clip[3],
    };
    if (target->left < 0)
        target->left = 0;
    if (target->top < 0)
        target->top = 0;
    if (target->right > (int) (target->color_pitch / color_bytes))
        target->right = target->color_pitch / color_bytes;
    if (target->right <= target->left || target->bottom <= target->top)
        return 0;

    const uint32_t memory_size = d->svga.vram_mask + 1;
    const uint64_t color_end = graph->surface_offset[2] + (uint64_t) (target->bottom - 1) * target->color_pitch +
                               target->right * color_bytes;
    if (color_end > (uint64_t) graph->surface_limit[2] + 1 ||
        graph->surface_base[2] + color_end > memory_size)
        return -1;
    bounds->color_end = graph->surface_base[2] + color_end;

    if (depth_bytes) {
        const uint64_t depth_end = graph->surface_offset[3] + (uint64_t) (target->bottom - 1) * target->depth_pitch +
                                   target->right * depth_bytes;
        if (!(graph->context_valid & 8) || target->depth_pitch < target->right * depth_bytes ||
            depth_end > (uint64_t) graph->surface_limit[3] + 1 ||
            graph->surface_base[3] + depth_end > memory_size)
            return -1;
        bounds->depth_end = graph->surface_base[3] + depth_end;
    }
    return 1;
}

static void
nv4_graph_dirty_triangle(nv4_t *d, const nv4_triangle_target_t *target, const nv4_triangle_bounds_t *bounds,
                         int depth_write)
{
    const unsigned frame = d->svga.monitor->mon_changeframecount;
    if (d->graph_map.active) {
        d->svga.fullchange = frame;
        return;
    }
    for (unsigned page = target->color_offset >> 12; page <= ((bounds->color_end - 1) >> 12); page++)
        d->svga.changedvram[page] = frame;
    if (depth_write) {
        for (unsigned page = target->depth_offset >> 12; page <= ((bounds->depth_end - 1) >> 12); page++)
            d->svga.changedvram[page] = frame;
    }
}

static int
nv4_graph_texture_target(nv4_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                         uint32_t offset, nv4_triangle_target_t *target)
{
    const unsigned slot = (binding & 1) ? 0 : 1;
    const unsigned instance = (nv4_graph_object(d, subchannel)[2] >> (slot * 16)) & 0xffff;
    nv4_dma_t dma;
    if (!binding || !nv4_dma_load(d, instance, &dma) ||
        !nv4_dma_span(d, &dma, offset, 0, &target->texture_offset[unit]))
        return 0;

    const uint64_t available = (uint64_t) dma.limit + 1 - offset;
    if (dma.target || !(dma.flags & 0x2000)) {
        if (!target->texture_dma_read)
            return 0;
        target->texture_offset[unit] = offset;
        target->texture_bytes[unit] = MIN(available, UINT32_MAX);
        target->texture_dma[unit] = instance;
        return 1;
    }
    target->texture_bytes[unit] = d->svga.vram_mask + 1 - target->texture_offset[unit];
    if (target->texture_bytes[unit] > available)
        target->texture_bytes[unit] = available;
    return 1;
}

static int
nv10_graph_read_texture_dma(void *device, unsigned instance, uint32_t offset, uint8_t *dest, uint32_t size)
{
    nv4_t *d = device;
    nv4_dma_t dma;
    return nv4_dma_load(d, instance, &dma) && nv4_graph_read_dma(d, &dma, offset, dest, size);
}

static int
nv4_graph_draw_triangles(nv4_t *d, unsigned channel, unsigned subchannel, unsigned class_id, uint32_t indices)
{
    const nv4_graph_t *graph = &d->graph;
    const nv4_triangle_state_t *state = &graph->triangles[channel];
    if (!(nv4_graph_object(d, subchannel)[0] & 0x02000000))
        return 0;

    const unsigned format = (graph->surface_format >> 8) & 15;
    const unsigned pixel_bytes = format == 2 || format == 3 || format == 5 ? 2 : 4;
    const unsigned depth_bytes = state->control & 0x01004000 ? pixel_bytes : 0;
    nv4_triangle_target_t target;
    nv4_triangle_bounds_t bounds;
    const int32_t clip[4] = {
        (int16_t) graph->clip_min[0], (int16_t) graph->clip_min[1], graph->clip_max[0], graph->clip_max[1],
    };
    const int ready = nv4_graph_triangle_target(d, pixel_bytes, depth_bytes, clip, &target, &bounds);
    if (ready <= 0)
        return ready == 0;

    const uint32_t memory_size = d->svga.vram_mask + 1;
    target.multitexture = class_id == 0x55;
    for (unsigned unit = 0; unit < (target.multitexture ? 2u : 1u); unit++) {
        const nv4_texture_state_t *texture = &state->texture[unit];
        if (!(texture->format & 3))
            continue;
        if (!nv4_graph_texture_target(d, subchannel, unit, texture->format & 3, texture->offset, &target))
            return 0;
    }
    const uint32_t *blocks = d->graph_map.active ? d->graph_map.blocks : NULL;
    const int pixels = nv4_render_triangles(d->svga.vram, memory_size, blocks, state, &target, indices);
    if (pixels < 0)
        return 0;
    if (pixels)
        nv4_graph_dirty_triangle(d, &target, &bounds, state->control & 0x01000000);
    return 1;
}

static int
nv4_graph_triangle_method(nv4_t *d, unsigned channel, unsigned subchannel, unsigned class_id,
                          unsigned method, uint32_t data)
{
    nv4_triangle_state_t *state = &d->graph.triangles[channel];
    if (class_id == 0x55) {
        switch (method) {
            case 0x308:
            case 0x30c:
                if (data & 0xff)
                    return 0;
                state->texture[(method - 0x308) >> 2].offset = data;
                return 1;
            case 0x310:
            case 0x314: state->texture[(method - 0x310) >> 2].format = data; return 1;
            case 0x318:
            case 0x31c: state->texture[(method - 0x318) >> 2].filter = data; return 1;
            case 0x320: state->combine_alpha[0] = data; return 1;
            case 0x324: state->combine_color[0] = data; return 1;
            case 0x32c: state->combine_alpha[1] = data; return 1;
            case 0x330: state->combine_color[1] = data; return 1;
            case 0x334: state->combine_constant = data; return 1;
            case 0x338: state->blend = data; return 1;
            case 0x33c: state->control = data; return 1;
            case 0x340: state->stencil_func = data; return 1;
            case 0x344: state->stencil_operation = data; return 1;
            case 0x348: state->fog = data; return 1;
            default: break;
        }
        if (method >= 0x400 && method < 0x540) {
            const unsigned word = (method - 0x400) >> 2;
            state->vertex[word / 10][word % 10] = data;
            return 1;
        }
        return method >= 0x540 && method < 0x600 &&
               nv4_graph_draw_triangles(d, channel, subchannel, class_id, data);
    }
    switch (method) {
        case 0x300: state->key = data; return 1;
        case 0x304:
            if (data & 0xff)
                return 0;
            state->texture[0].offset = data;
            return 1;
        case 0x308: state->texture[0].format = data; return 1;
        case 0x30c: state->texture[0].filter = data; return 1;
        case 0x310: state->blend = data; return 1;
        case 0x314: state->control = data; return 1;
        case 0x318: state->fog = data; return 1;
        default: break;
    }
    if (method >= 0x400 && method < 0x600) {
        state->vertex[(method - 0x400) >> 5][(method >> 2) & 7] = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x700)
        return nv4_graph_draw_triangles(d, channel, subchannel, class_id, data);
    return 0;
}

static int
nv10_graph_draw_primitive(nv4_t *d, unsigned subchannel, const nv10_celsius_t *celsius,
                          const nv10_celsius_vertex_t *vertices, unsigned count)
{
    const nv4_graph_t *graph = &d->graph;
    const nv10_celsius_raster_t *raster = &celsius->raster;
    const unsigned format = (graph->surface_format >> 8) & 15;
    const unsigned color_bytes = format == 5 ? 2 : 4;
    // NV10 and NV15 derive depth precision from the color surface format.
    const unsigned depth_bits = color_bytes == 2 ? 16 : 24;
    const int stencil = depth_bits == 24 && (raster->raster_enables & NV10_CELSIUS_STENCIL_ENABLE);
    const unsigned depth_bytes = (raster->depth_enable || stencil) ? color_bytes : 0;
    nv4_triangle_target_t target;
    nv4_triangle_bounds_t bounds;
    const int ready = nv4_graph_triangle_target(d, color_bytes, depth_bytes, celsius->target_clip, &target, &bounds);
    if (ready <= 0) {
        if (ready < 0 && d->trace_errors && !d->trace_method_blocked)
            pclog("NV10 CELSIUS TARGET format=%x valid=%x color_pitch=%x zeta_pitch=%x depth_bits=%u\n",
                  format, graph->context_valid, graph->surface_pitch[2], graph->surface_pitch[3], depth_bits);
        return ready == 0;
    }

    const uint32_t memory_size = d->svga.vram_mask + 1;
    target.depth_bits = depth_bits;
    target.texture_dma_read = nv10_graph_read_texture_dma;
    target.texture_device = d;
    for (unsigned unit = 0; unit < 2; unit++) {
        const nv10_celsius_texture_t *texture = &raster->texture[unit];
        if (!(texture->control_a & 0x40000000))
            continue;
        /* The bundle keeps bit 1 of the method's one-hot DMA selector. */
        const unsigned binding = (texture->format & 2) ? 2 : 1;
        if (!nv4_graph_texture_target(d, subchannel, unit, binding, texture->offset, &target)) {
            if (d->trace_errors && !d->trace_method_blocked)
                pclog("NV10 CELSIUS TEXTURE unit=%u format=%08x offset=%08x context_c=%08x\n",
                      unit, texture->format, texture->offset, nv4_graph_object(d, subchannel)[2]);
            return 0;
        }
    }

    const uint32_t *blocks = d->graph_map.active ? d->graph_map.blocks : NULL;
    nv10_raster_batch_t *batch = NULL;
    nv10_raster_gpu_t *gpu = NULL;
    const int dma_texture = target.texture_dma[0] || target.texture_dma[1];
    const int host_dma = d->board->chipset >= 0x15 && d->raster_gpu;
    if ((!dma_texture || host_dma) && !d->trace && (d->fifo.push1 & 0x100) && (!blocks || !d->graph_map.aliases)) {
        if (dma_texture) {
            /* System-memory snapshots are local to nv10_render_primitive. */
            nv10_graph_flush_raster(d);
        } else {
            if (!d->raster_batch)
                d->raster_batch = nv10_raster_batch_create();
            batch = d->raster_batch;
        }
        gpu = d->raster_gpu;
    } else {
        nv10_graph_flush_raster(d);
        nv10_raster_gpu_flush(d->raster_gpu);
        if (dma_texture && d->raster_gpu_defer)
            nv10_raster_gpu_memory_changed(d->raster_gpu, memory_size);
    }
    nv10_raster_work_t work = { 0, 0 };
    const int pixels = nv10_render_primitive(d->svga.vram, memory_size, blocks, raster, &target, vertices,
                                            count, batch, gpu, &work);
    nv10_graph_charge_raster(d, work);
    if (pixels < 0) {
        if (d->trace_errors && !d->trace_method_blocked)
            pclog("NV10 CELSIUS RASTER format=%x texture_formats=%08x,%08x blend=%08x\n",
                  format, raster->texture[0].format, raster->texture[1].format, raster->blend);
        return 0;
    }
    if (d->trace && d->trace_celsius_draws++ < 8) {
        pclog("NV10 CELSIUS DRAW pixels=%d color=%08x scanout=%08x clip=%d,%d,%d,%d\n",
              pixels, target.color_offset, d->pcrtc_start, target.left, target.top, target.right, target.bottom);
    }
    if (pixels)
        nv4_graph_dirty_triangle(d, &target, &bounds, depth_bytes && (raster->depth_write || stencil));
    return 1;
}

static int
nv10_graph_submit_quad(nv4_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                       const nv10_celsius_vertex_t *vertex)
{
    nv10_celsius_vertex_t *quad = celsius->assembly;
    quad[celsius->vertex_count] = *vertex;
    if (celsius->vertex_count < 3) {
        celsius->vertex_count++;
        return 1;
    }

    const int strip = celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP;
    const nv10_celsius_vertex_t first[3] = { quad[0], quad[1], quad[strip ? 3 : 2] };
    const nv10_celsius_vertex_t second[3] = { quad[0], first[2], quad[strip ? 2 : 3] };
    if (!nv10_graph_draw_primitive(d, subchannel, celsius, first, 3) ||
        !nv10_graph_draw_primitive(d, subchannel, celsius, second, 3))
        return 0;

    if (strip) {
        quad[0] = quad[2];
        quad[1] = quad[3];
    }
    celsius->vertex_count = strip ? 2 : 0;
    return 1;
}

static int
nv10_graph_submit_vertex(nv4_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                         const nv10_celsius_vertex_t *vertex)
{
    if (!celsius->primitive)
        return 1;
    if (celsius->primitive == NV10_PRIMITIVE_POINTS) {
        celsius->assembly[0] = *vertex;
        return nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 1);
    }
    if (celsius->primitive == NV10_PRIMITIVE_LINE_LOOP) {
        if (!celsius->vertex_count) {
            /* Keep the first vertex for the edge emitted by END. */
            celsius->assembly[2] = *vertex;
            celsius->vertex_count = 1;
        } else {
            celsius->assembly[1] = *vertex;
            if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 2))
                return 0;
            celsius->vertex_count = 2;
        }
        celsius->assembly[0] = *vertex;
        return 1;
    }
    if (celsius->primitive == NV10_PRIMITIVE_QUADS || celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP)
        return nv10_graph_submit_quad(d, subchannel, celsius, vertex);
    const int line_strip = celsius->primitive == NV10_PRIMITIVE_LINE_STRIP;
    const unsigned count = (line_strip || celsius->primitive == NV10_PRIMITIVE_LINES) ? 2 : 3;
    celsius->assembly[celsius->vertex_count] = *vertex;
    if (celsius->vertex_count < count - 1) {
        celsius->vertex_count++;
        return 1;
    }
    if (count == 2) {
        if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, count))
            return 0;
        if (line_strip)
            celsius->assembly[0] = *vertex;
        else
            celsius->vertex_count = 0;
        return 1;
    }

    const int swap = celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP && celsius->odd_triangle;
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->assembly[0];
        celsius->assembly[0] = celsius->assembly[1];
        celsius->assembly[1] = first;
    }
    const int drawn = nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, count);
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->assembly[0];
        celsius->assembly[0] = celsius->assembly[1];
        celsius->assembly[1] = first;
    }
    if (!drawn)
        return 0;

    if (celsius->primitive == NV10_PRIMITIVE_TRIANGLES) {
        celsius->vertex_count = 0;
    } else {
        if (celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP) {
            celsius->assembly[0] = celsius->assembly[1];
            celsius->odd_triangle ^= 1;
        }
        celsius->assembly[1] = *vertex;
    }
    return 1;
}

static int
nv10_graph_celsius_vertex(nv4_t *d, unsigned subchannel, nv10_celsius_t *celsius, unsigned component,
                          unsigned last_component, uint32_t data)
{
    celsius->vertex.position[component] = data;
    if (component != last_component)
        return 1;
    if (last_component == 2)
        celsius->vertex.position[3] = 0x3f800000;
    return nv10_graph_submit_vertex(d, subchannel, celsius, &celsius->vertex);
}

static int
nv10_graph_vertex_read(const nv4_t *d, const nv4_dma_t *dma, uint64_t offset,
                      unsigned fields, unsigned field_bytes, uint32_t *result)
{
    if (dma->target && !(dma->flags & 0x2000)) {
        // Vertex offsets in paged PCI objects already include the initial page offset.
        const unsigned adjust = dma->flags >> 20;
        if (offset < adjust)
            return 0;
        offset -= adjust;
    }
    const unsigned bytes = fields * field_bytes;
    const unsigned field_shift = field_bytes == 4 ? 2 : 1;
    memset(result, 0, fields * sizeof(*result));
    for (unsigned i = 0; i < bytes;) {
        uint32_t address;
        unsigned length = nv4_dma_span(d, dma, offset + i, 0, &address);
        if (!length)
            return 0;
        if (length > bytes - i)
            length = bytes - i;
        const uint8_t *memory = dma->target ? nv4_dma_system_ptr(d, address, length) : NULL;
        if (d->raster_gpu_defer) {
            if (!dma->target)
                nv10_raster_gpu_synchronize(d->raster_gpu, address, length);
            else if (!memory)
                nv10_raster_gpu_flush(d->raster_gpu);
        }
        for (unsigned lane = 0; lane < length; lane++) {
            const uint32_t value = memory ? memory[lane] :
                                   dma->target ? nv4_bus_readb(d, address + lane) : nv4_graph_readb(d, address + lane);
            const unsigned byte = i + lane;
            result[byte >> field_shift] |= value << ((byte & (field_bytes - 1)) * 8);
        }
        i += length;
    }
    return 1;
}

static unsigned
nv10_vertex_color_byte(uint32_t data)
{
    float scalar;
    memcpy(&scalar, &data, sizeof(scalar));
    return scalar >= 1 ? 255 : scalar > 0 ? (unsigned) (scalar * 255 + 0.5f) : 0;
}

static void
nv10_graph_vertex_attribute(nv10_celsius_vertex_t *vertex, unsigned attr, unsigned type, unsigned fields,
                            uint32_t value[4])
{
    if (type == 0 || type == 4) {
        uint32_t color = value[0];
        if (type == 0)
            color = (color & 0xff00ff00u) | ((color & 255) << 16) | ((color >> 16) & 255);
        if (attr == 1)
            vertex->color = color;
        else
            vertex->secondary = color;
        return;
    }
    if (type == 1) {
        for (unsigned component = 0; component < fields; component++) {
            const int16_t integer = value[component];
            const float normalized = integer == INT16_MIN ? -1.0f : integer / 32767.0f;
            memcpy(&value[component], &normalized, sizeof(normalized));
        }
    }
    switch (attr) {
        case 0: memcpy(vertex->position, value, sizeof(vertex->position)); break;
        case 1:
        case 2: {
            uint32_t color = 0;
            for (unsigned component = 0; component < 4; component++)
                color |= nv10_vertex_color_byte(value[component]) << (component * 8);
            if (attr == 1)
                vertex->color = color;
            else
                vertex->secondary = color;
            break;
        }
        case 3:
        case 4: memcpy(vertex->texture[attr - 3], value, sizeof(vertex->texture[0])); break;
        case 5: memcpy(vertex->normal, value, sizeof(vertex->normal)); break;
        case 6: vertex->weight = value[0]; break;
        case 7: vertex->fog = value[0]; break;
    }
}

static int
nv10_graph_fetch_vertex(nv4_t *d, const nv10_celsius_t *celsius, uint32_t index, nv10_celsius_vertex_t *vertex)
{
    nv4_dma_t dma;
    if (!nv4_dma_load(d, celsius->vertex_dma, &dma))
        return 0;

    *vertex = celsius->vertex;
    for (unsigned attr = 0; attr < 8; attr++) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type = format & 7;
        if (!fields)
            continue;

        const uint64_t offset = celsius->vertex_offset[attr] + (uint64_t) index * ((format >> 8) & 0xfc);
        uint32_t value[4] = { 0, 0, 0, 0x3f800000 };
        if (fields > 4)
            return 0;
        if (type == 0 || type == 4) {
            if ((attr != 1 && attr != 2) || !nv10_graph_vertex_read(d, &dma, offset, 1, 4, value))
                return 0;
        } else {
            if (type != 1 && type != 2)
                return 0;
            if (!nv10_graph_vertex_read(d, &dma, offset, fields, type == 1 ? 2 : 4, value))
                return 0;
        }
        nv10_graph_vertex_attribute(vertex, attr, type, fields, value);
    }
    return 1;
}

static int
nv10_graph_celsius_inline(nv4_t *d, unsigned subchannel, nv10_celsius_t *celsius, uint32_t data)
{
    const unsigned count = celsius->inline_vertex_words;
    if (!celsius->primitive || !count || celsius->inline_words >= count)
        return 0;
    celsius->inline_data[celsius->inline_words] = data;
    if (celsius->inline_words + 1 < count) {
        celsius->inline_words++;
        return 1;
    }

    // The inline stream serializes enabled attributes from fog down to position.
    nv10_celsius_vertex_t vertex = celsius->vertex;
    unsigned word = 0;
    for (int attr = 7; attr >= 0; attr--) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type = format & 7;
        if (!fields)
            continue;
        uint32_t value[4] = { 0, 0, 0, 0x3f800000 };
        if (type == 0 || type == 4) {
            value[0] = celsius->inline_data[word++];
        } else if (type == 1) {
            for (unsigned field = 0; field < fields; field++)
                value[field] = (celsius->inline_data[word + field / 2] >> ((field & 1) * 16)) & 0xffff;
            word += (fields + 1) / 2;
        } else {
            for (unsigned field = 0; field < fields; field++)
                value[field] = celsius->inline_data[word++];
        }
        nv10_graph_vertex_attribute(&vertex, attr, type, fields, value);
    }
    if (!nv10_graph_submit_vertex(d, subchannel, celsius, &vertex))
        return 0;
    celsius->inline_words = 0;
    return 1;
}

static void
nv10_graph_celsius_vertex_layout(nv10_celsius_t *celsius)
{
    unsigned last = 0;
    unsigned words = 0;
    int inline_valid = 1;
    uint32_t components = 0;
    for (unsigned attr = 0; attr < 8; ++attr) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned count = (format >> 4) & 7;
        if (!count)
            continue;
        last = attr;
        components |= count << (attr * 4);
        switch (format & 7) {
            case 0:
            case 4:
                inline_valid &= attr == 1 || attr == 2;
                words++;
                break;
            case 1: words += (count + 1) / 2; break;
            case 2: words += count; break;
            default: inline_valid = 0; break;
        }
        inline_valid &= count <= 4;
    }
    celsius->inline_vertex_words = inline_valid ? words : 0;
    celsius->pipe_vertex_state = (celsius->pipe_vertex_state & ~0x1f1fu) | last;
    celsius->pipe_vertex_components = components;
}

static unsigned
nv10_celsius_blend_factor(uint32_t value)
{
    if (value <= 1)
        return value;
    if (value >= 0x300 && value <= 0x308)
        return value - 0x300 + 2;
    if (value >= 0x8001 && value <= 0x8004)
        return value - 0x8001 + 12;
    return 1;
}

static uint32_t *
nv10_celsius_texture_word(nv10_celsius_texture_t *texture, unsigned word, uint32_t *mask)
{
    static const struct {
        size_t offset;
        uint32_t mask;
    } registers[] = {
        { offsetof(nv10_celsius_texture_t, offset),    0xffffffffu },
        { offsetof(nv10_celsius_texture_t, palette),   0xffffffc1u },
        { offsetof(nv10_celsius_texture_t, format),    0xffffffd6u },
        { offsetof(nv10_celsius_texture_t, control_a), 0x7fffffffu },
        { offsetof(nv10_celsius_texture_t, control_b), 0xffff0000u },
        { offsetof(nv10_celsius_texture_t, control_c), 0xffffffffu },
        { offsetof(nv10_celsius_texture_t, size),      0x07ff07ffu },
        { offsetof(nv10_celsius_texture_t, filter),    0x77001fffu },
    };

    *mask = registers[word].mask;
    return (uint32_t *) ((char *) texture + registers[word].offset);
}

static uint32_t *
nv10_celsius_combiner_word(gfx3d_register_combiner_t *combiner, unsigned word, uint32_t *mask)
{
    const unsigned stage = word & 1;

    *mask = 0xffffffffu;
    switch (word >> 1) {
        case 0: return &combiner->input_alpha[stage];
        case 1: return &combiner->input_color[stage];
        case 2: return &combiner->constant[stage];
        case 3:
            *mask = 0x0003cfff;
            return &combiner->output_alpha[stage];
        case 4:
            *mask = stage ? 0x3803ffff : 0x0003ffff;
            return &combiner->output_color[stage];
        default:
            *mask = stage ? 0x3f3f3fe0 : 0x3f3f3f3f;
            return &combiner->final[stage];
    }
}

static int
nv10_graph_celsius_method(nv4_t *d, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    nv10_celsius_t *celsius = &graph->celsius[channel];
    nv10_celsius_raster_t *raster = &celsius->raster;

    if (method >= 0x1800)
        return nv10_graph_celsius_inline(d, subchannel, celsius, data);

    if (method >= 0x218 && method < 0x258) {
        static const uint8_t bundle_word[] = { 0, 2, 3, 4, 5, 6, 7, 1 };
        nv10_celsius_texture_t *texture = &raster->texture[(method >> 2) & 1];
        const unsigned word = bundle_word[(method - 0x218) >> 3];
        uint32_t mask;
        uint32_t *reg = nv10_celsius_texture_word(texture, word, &mask);
        if (word == 0)
            mask &= ~0x7fu;
        *reg = data & mask;
        return 1;
    }
    if (method >= 0x260 && method < 0x290) {
        gfx3d_register_combiner_t *combiner = &raster->combiner;
        uint32_t mask;
        uint32_t *reg = nv10_celsius_combiner_word(combiner, (method - 0x260) >> 2, &mask);
        *reg = data & mask;
        combiner->enabled = 1;
        return 1;
    }
    if (method >= 0xd00 && method < 0xd40) {
        const unsigned attr = (method - 0xd00) >> 3;
        if (method & 4) {
            celsius->vertex_format[attr] = data & 0x0100fc77;
            nv10_graph_celsius_vertex_layout(celsius);
        } else {
            celsius->vertex_offset[attr] = data & 0x0ffffffc;
            celsius->pipe_vertex_state &= ~0x1f00u;
        }
        return 1;
    }
    if (method >= 0xe00 && method < 0x1000) {
        nv10_celsius_vertex_t vertex[2];
        return nv10_graph_fetch_vertex(d, celsius, data & 0xffff, &vertex[0]) &&
               nv10_graph_fetch_vertex(d, celsius, data >> 16, &vertex[1]) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex[0]) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex[1]);
    }
    if (method >= 0x1100 && method < 0x1200) {
        nv10_celsius_vertex_t vertex;
        return nv10_graph_fetch_vertex(d, celsius, data, &vertex) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex);
    }
    if (method >= 0x1400 && method < 0x1600) {
        const unsigned first = data & 0xffff;
        const unsigned count = (data >> 24) + 1;
        nv10_celsius_vertex_t vertices[256];
        for (unsigned i = 0; i < count; i++) {
            if (!nv10_graph_fetch_vertex(d, celsius, first + i, &vertices[i]))
                return 0;
        }
        for (unsigned i = 0; i < count; i++) {
            if (!nv10_graph_submit_vertex(d, subchannel, celsius, &vertices[i]))
                return 0;
        }
        return 1;
    }
    if (method >= 0x400 && method < 0x500) {
        const unsigned word = (method & 0x3f) >> 2;
        const unsigned matrix = (method >> 6) & 1;
        if (method & 0x80)
            raster->inverse_modelview[matrix][word] = data;
        else
            raster->modelview[matrix][word] = data;
        return 1;
    }
    if (method >= 0x3c0 && method < 0x3e0) {
        const unsigned index = (method - 0x3c0) >> 2;
        raster->texgen_mode[index >> 2][index & 3] = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x680) {
        const unsigned index = (method - 0x600) >> 2;
        raster->texgen_coeff[index >> 4][index & 15] = data;
        return 1;
    }
    if (method >= 0x680 && method <= 0x688) {
        raster->fog_coeff[(method - 0x680) >> 2] = data;
        return 1;
    }
    if (method >= 0x6a0 && method < 0x6b8) {
        raster->shininess[(method - 0x6a0) >> 2] = data;
        return 1;
    }
    if (method >= 0x6c4 && method <= 0x6cc) {
        raster->scene_ambient[(method - 0x6c4) >> 2] = data;
        return 1;
    }
    if (method >= 0x800 && method < 0xc00) {
        nv10_celsius_light_t *light = &raster->light[(method - 0x800) >> 7];
        const unsigned offset = method & 0x7f;
        if (offset < 0xc) {
            light->ambient[offset >> 2] = data;
            return 1;
        }
        if (offset < 0x18) {
            light->diffuse[(offset - 0xc) >> 2] = data;
            return 1;
        }
        if (offset < 0x24) {
            light->specular[(offset - 0x18) >> 2] = data;
            return 1;
        }
        if (offset == 0x24) {
            light->local_range = data;
            return 1;
        }
        if (offset >= 0x28 && offset < 0x34) {
            light->half_vector[(offset - 0x28) >> 2] = data;
            return 1;
        }
        if (offset >= 0x34 && offset < 0x40) {
            light->direction[(offset - 0x34) >> 2] = data;
            return 1;
        }
        if (offset >= 0x5c && offset < 0x68) {
            const unsigned component = (offset - 0x5c) >> 2;
            celsius->light_position_staging[component] = data;
            if (component == 2)
                memcpy(light->position, celsius->light_position_staging, sizeof(light->position));
            return 1;
        }
        if (offset >= 0x68 && offset < 0x74) {
            // Positional lights use the same vector slot as the distant half vector.
            light->half_vector[(offset - 0x68) >> 2] = data;
            return 1;
        }
        return 0;
    }
    if (method >= 0x3a8 && method <= 0x3b4) {
        raster->material_factor[(method - 0x3a8) >> 2] = data;
        return 1;
    }
    if (method >= 0x540 && method < 0x5c0) {
        const unsigned word = (method - 0x540) >> 2;
        raster->texture_matrix[word >> 4][word & 15] = data;
        return 1;
    }
    if (method >= 0x360 && method <= 0x378) {
        raster->stencil[(method - 0x360) >> 2] = data;
        return 1;
    }
    if ((method >= 0xc50 && method <= 0xc68) || (method >= 0xc80 && method <= 0xc88)) {
        const unsigned component = (method & 0xf) >> 2;
        const unsigned shift = component * 8;
        uint32_t *color = method < 0xc80 ? &celsius->vertex.color : &celsius->vertex.secondary;
        *color = (*color & ~(0xffu << shift)) | (nv10_vertex_color_byte(data) << shift);
        if (method == 0xc68)
            *color |= 0xff000000u;
        return 1;
    }
    if ((method >= 0xca0 && method <= 0xcac) || (method >= 0xcc8 && method <= 0xcd4)) {
        const unsigned unit = method >= 0xcc8;
        const unsigned component = (method - (unit ? 0xcc8 : 0xca0)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        return 1;
    }
    if ((method >= 0xc90 && method <= 0xc94) || (method >= 0xcb8 && method <= 0xcbc)) {
        const unsigned unit = method >= 0xcb8;
        const unsigned component = (method - (unit ? 0xcb8 : 0xc90)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        celsius->vertex.texture[unit][2] = 0;
        celsius->vertex.texture[unit][3] = 0x3f800000;
        return 1;
    }
    if (method >= 0xc30 && method <= 0xc38) {
        celsius->vertex.normal[(method - 0xc30) >> 2] = data;
        return 1;
    }
    if (method >= 0x500 && method < 0x540) {
        raster->projection[(method - 0x500) >> 2] = data;
        return 1;
    }
    if (method >= 0x68c && method < 0x69c) {
        raster->fog_plane[(method - 0x68c) >> 2] = data;
        return 1;
    }
    if (method >= 0x718 && method < 0x728) {
        celsius->eye_position[(method - 0x718) >> 2] = data;
        return 1;
    }
    if (method >= 0x6e8 && method < 0x6f8) {
        raster->viewport_translate[(method - 0x6e8) >> 2] = data;
        return 1;
    }
    if (method >= 0xc00 && method <= 0xc08)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - 0xc00) >> 2, 2, data);
    if (method >= 0xc18 && method <= 0xc24)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - 0xc18) >> 2, 3, data);
    if (method >= 0x2c0 && method < 0x300) {
        const unsigned index = (method - 0x2c0) >> 2;
        celsius->viewport_clip[index >> 3][index & 7] = data & 0x0fff0fff;
        return 1;
    }

    switch (method) {
        case 0x110:
            return data == 0;
        case 0x184:
        case 0x188:
            return nv4_graph_bind_dma(d, subchannel, method == 0x184 ? 1 : 2, 2, data);
        case 0x18c:
        case 0x190: {
            const unsigned dma_class = nv4_ramin_readl(d, data << 4) & 0xfff;
            const unsigned expected = method == 0x18c ? 2 : 3;
            if (dma_class != 0x30 && dma_class != 0x3d && dma_class != expected)
                return 0;
            uint16_t *instance = method == 0x18c ? &celsius->vertex_dma : &celsius->state_dma;
            *instance = dma_class == 0x30 ? 0 : data;
            return 1;
        }
        case 0x194:
        case 0x198:
            return nv4_graph_bind_surface(d, method == 0x194 ? 2 : 3, 0, 63, data);
        case 0x200:
        case 0x204: {
            const unsigned axis = (method - 0x200) >> 2;
            const int origin = (int16_t) data;
            celsius->target_clip[axis] = origin;
            celsius->target_clip[axis + 2] = origin + (data >> 16);
            return 1;
        }
        case 0x208:
            return !(data & 0xf0) && nv4_graph_surface3d_method(d, 0x300, data, 0);
        case 0x20c:
            if (data & 0x003f003f)
                return 0;
            graph->surface_pitch[2] = data & 0xffff;
            graph->surface_pitch[3] = data >> 16;
            return 1;
        case 0x210:
        case 0x214:
            if (data & 63)
                return 0;
            graph->surface_offset[method == 0x210 ? 2 : 3] = data & d->board->surface_offset_mask;
            return 1;
        case 0x290:
            celsius->config = data & 0x01111101;
            return 1;
        case 0x294: raster->light_model = data & 0x10007; return 1;
        case 0x298: raster->color_material = data & 0xf; return 1;
        case 0x29c: raster->fog_mode = data; return 1;
        case 0x2a0: raster->fog_source = data; return 1;
        case 0x2a4: raster->fog_enable = data & 1; return 1;
        case 0x2a8: raster->fog_color = data; return 1;
        case 0x2b4:
            if (data > 1)
                return 0;
            celsius->viewport_clip_mode = data;
            return 1;
        case 0x300: raster->alpha_enable = data & 1; return 1;
        case 0x304:
            raster->blend = (raster->blend & ~NV10_CELSIUS_BLEND_ENABLE) |
                            ((data & 1) ? NV10_CELSIUS_BLEND_ENABLE : 0);
            return 1;
        case 0x308: raster->cull_enable = data & 1; return 1;
        case 0x30c: raster->depth_enable = data & 1; return 1;
        case 0x310: raster->dither = data & 1; return 1;
        case 0x314: raster->lighting = data & 1; return 1;
        case 0x318:
        case 0x31c:
        case 0x320:
        case 0x324:
        case 0x328:
        case 0x32c:
        case 0x330:
        case 0x334:
        case 0x338: {
            const unsigned bit = (method - 0x318) >> 2;
            raster->raster_enables = (raster->raster_enables & ~(1u << bit)) | ((data & 1) << bit);
            return 1;
        }
        case 0x33c: raster->alpha_func = data; return 1;
        case 0x340: raster->alpha_ref = data & 0xff; return 1;
        case 0x344:
        case 0x348: {
            const unsigned shift = method - 0x340;
            raster->blend = (raster->blend & ~(15u << shift)) | (nv10_celsius_blend_factor(data) << shift);
            return 1;
        }
        case 0x34c: raster->blend_color = data; return 1;
        case 0x350: {
            static const uint8_t equations[] = { NV10_CELSIUS_BLEND_ADD, 3, 4, 7, 0, 1 };
            const unsigned index = data - 0x8006;
            raster->blend = (raster->blend & ~7u) | (index < sizeof(equations) ? equations[index] : 7);
            return 1;
        }
        case 0x354: raster->depth_func = data; return 1;
        case 0x358: raster->color_mask = data & 0x01010101; return 1;
        case 0x35c: raster->depth_write = data & 1; return 1;
        case 0x37c: raster->shade_model = data; return 1;
        case 0x380: raster->line_width = data & 0xff; return 1;
        case 0x384:
        case 0x388:
            raster->polygon_offset[(method - 0x384) >> 2] = data;
            return 1;
        case 0x38c:
        case 0x390:
            raster->polygon_mode[(method - 0x38c) >> 2] = data;
            return 1;
        case 0x394:
        case 0x398:
            raster->depth_range[(method - 0x394) >> 2] = data;
            return 1;
        case 0x39c: raster->cull_face = data; return 1;
        case 0x3a0: raster->front_face = data; return 1;
        case 0x3a4: raster->normalize = data & 1; return 1;
        case 0x3b8: raster->specular = data & 1; return 1;
        case 0x3bc: raster->lights = data & 0xffff; return 1;
        case 0x3e0:
        case 0x3e4:
            raster->texture_matrix_enable[(method - 0x3e0) >> 2] = data & 1;
            return 1;
        case 0x3e8: raster->tl_mode = data & 7; return 1;
        case 0x3ec:
            if (celsius->primitive || data >= 0x200)
                return 0;
            raster->point_size = data;
            return 1;
        case 0x3f0:
            if (data >= 4 || celsius->primitive)
                return 0;
            celsius->raster_control = data;
            return 1;
        case 0x3f4:
            if (data > 1)
                return 0;
            raster->provoking_vertex = data;
            return 1;
        case 0xc6c: celsius->vertex.color = data; return 1;
        case 0xc8c: celsius->vertex.secondary = data; return 1;
        case 0xce0: celsius->vertex.fog = data; return 1;
        case 0xce4: celsius->vertex.weight = data; return 1;
        case 0xcec: celsius->edge_flag = data & 1; return 1;
        case 0xcf0:
            return data == 0;
        case 0xcf4:
            return !celsius->primitive;
        case 0xcf8:
        case 0xcfc:
            celsius->transform_latch = data;
            return 1;
        case 0xdfc:
        case 0x10fc:
        case 0x13fc:
        case 0x17fc:
            if (data > NV10_PRIMITIVE_POLYGON)
                return 0;
            if (!data && celsius->primitive == NV10_PRIMITIVE_LINE_LOOP && celsius->vertex_count == 2) {
                celsius->assembly[1] = celsius->assembly[2];
                if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 2))
                    return 0;
            }
            celsius->primitive = data;
            celsius->pipe_vertex_state &= ~0x70000000u;
            celsius->vertex_count = celsius->odd_triangle = celsius->inline_words = 0;
            return 1;
        default:
            return 0;
    }
}

static int
nv4_graph_is_blit(const nv4_t *d, unsigned class_id)
{
    return class_id == 0x5f || (class_id == 0x9f && d->board->chipset >= 0x15);
}

static int
nv4_graph_is_celsius(const nv4_t *d, unsigned class_id)
{
    return (class_id == 0x56 && d->board->chipset >= 0x10) ||
           (class_id == 0x96 && d->board->chipset >= 0x15);
}

static void
nv15_graph_flip_bump(nv4_graph_t *graph, unsigned base, unsigned shift)
{
    const unsigned modulo = (graph->surface_type >> (base + 8)) & 7;
    const unsigned next = ((graph->surface_type >> shift) & 7) + 1;
    const unsigned index = next == modulo ? 0 : (next & 7);
    graph->surface_type = (graph->surface_type & ~(7u << shift)) | (index << shift);
}

static int
nv15_graph_flip_method(nv4_graph_t *graph, unsigned class_id, unsigned method, uint32_t data)
{
    const unsigned base = class_id == 0x96 ? 20 : 8;
    unsigned shift;
    switch (method) {
        case 0x120: shift = base + 4; break;
        case 0x124: shift = base; break;
        case 0x128: shift = base + 8; break;
        case 0x12c:
            nv15_graph_flip_bump(graph, base, base);
            return 1;
        case 0x130:
            // PFIFO retries the method after the driver advances the display index.
            return !data && ((graph->surface_type >> base) & 7) != ((graph->surface_type >> (base + 4)) & 7);
        case 0x134:
            // FLIP_HEAD_INCR_READ selects the NV15's single display head.
            if (data)
                return 0;
            nv15_graph_flip_bump(graph, base, base + 4);
            return 1;
        default: return 0;
    }
    if (data > 7)
        return 0;
    graph->surface_type = (graph->surface_type & ~(7u << shift)) | (data << shift);
    return 1;
}

static int
nv4_graph_is_software_method(const nv4_t *d, unsigned class_id, unsigned method)
{
    // PGRAPH forwards these methods to the driver's interrupt handler.
    switch (class_id) {
        case 0x53:
            return method == 0x2f8 || method == 0x2fc;
        case 0x93:
            return d->board->chipset >= 0x10 && (method == 0x2f8 || method == 0x2fc);
        case 0x56:
        case 0x96:
            return nv4_graph_is_celsius(d, class_id) &&
                   ((method >= 0x72c && method <= 0x734) ||
                    (method >= 0x1638 && method <= 0x1644));
        case 0x4a:
            return (method >= 0x188 && method <= 0x198) || method == 0x2fc;
        case 0x5c:
        case 0x5d:
        case 0x5e:
            return (method >= 0x184 && method <= 0x198) || method == 0x2fc;
        case 0x5f:
        case 0x61:
            return (method >= 0x184 && method <= 0x19c) || method == 0x2fc;
        case 0x60:
        case 0x64:
            return (method >= 0x188 && method <= 0x1a0) || method == 0x3e0 || method == 0x3e4;
        case 0x76:
            return (method >= 0x184 && method <= 0x198) || method == 0x2f8 || method == 0x2fc;
        case 0x77:
            return (method >= 0x188 && method <= 0x198) || method == 0x2fc || method == 0x304;
        default:
            return 0;
    }
}

static int
nv4_graph_trap_address(const nv4_t *d, unsigned channel, uint32_t entry)
{
    if (d->board->chipset >= 0x10)
        return (channel << 20) | ((entry & 0xe000) << 3) | (entry & 0x1ffc);
    return (channel << 24) | (entry & 0xfffc);
}

static int
nv4_graph_method(nv4_t *d, unsigned channel, uint32_t entry, uint32_t data)
{
    nv4_graph_t *graph = &d->graph;
    if (!(d->pmc_enable & NV4_PGRAPH_ENABLE) || !graph->access || graph->intr || graph->notify_deferred)
        return 0;

    graph->trap_addr = nv4_graph_trap_address(d, channel, entry);
    graph->trap_data = data;
    const unsigned subchannel = (entry >> 13) & 7;
    if (!(graph->ctx_control & 0x10000) || ((graph->ctx_user >> 24) & d->fifo.channel_mask) != channel) {
        graph->intr |= NV4_PGRAPH_CONTEXT_SWITCH;
        graph->access = 0;
        if (d->trace)
            pclog("NV4 PGRAPH CONTEXT SWITCH addr=%08x data=%08x\n", graph->trap_addr, data);
        return 0;
    }

    const unsigned method = entry & 0x1ffc;
    const int complete_notify = (graph->notify & NV4_NOTIFY_ARMED) && method && method != 0x104 && method != 0x180;
    nv4_notifier_t notifier;
    if (complete_notify) {
        nv10_graph_flush_raster(d);
        if (timer_is_enabled(&d->graph_event) ||
            !nv4_graph_notifier_address(d, nv4_graph_object(d, subchannel)[1] >> 16, 0, &notifier))
            return 0;
    }
    const int notify_method = method == 0x104 || method == 0x100;
    const unsigned bound_class = nv4_graph_object(d, subchannel)[0] & 0xff;
    const int celsius = nv4_graph_is_celsius(d, bound_class);
    const int blit = nv4_graph_is_blit(d, bound_class);
    const int array_read = celsius && ((method >= 0xe00 && method < 0x1000) ||
                         (method >= 0x1100 && method < 0x1200) || (method >= 0x1400 && method < 0x1600));
    if ((d->raster_batch || d->raster_gpu) && (method < 0x200 || !celsius || array_read)) {
        if (!complete_notify && !notify_method)
            nv10_graph_flush_raster(d);
        const int gpu_fill = bound_class == 0x5e || (bound_class == 0x4a && method < 0x7ec);
        const int bind = method == 0;
        // Completion synchronizes the notifier's own bytes; CPU and scanout reads synchronize their ranges.
        const int clip_state = bound_class == 0x19 && (method == 0x300 || method == 0x304);
        // Vertex and state DMA binds only read a descriptor through the RAMIN barrier.
        const int celsius_dma_bind = celsius && (method == 0x18c || method == 0x190);
        const int gpu_safe = bind || notify_method || clip_state || gpu_fill || array_read || celsius_dma_bind ||
                             bound_class == 0x42 || bound_class == 0x62 || blit;
        if (!d->raster_gpu_defer || !gpu_safe) {
            nv10_raster_gpu_flush(d->raster_gpu);
            nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
        }
    }
    if (method == 0) {
        const uint32_t instance = (data & 0xffff) << 4;
        uint32_t *context = graph->context[subchannel];
        const int nv10 = d->board->chipset >= 0x10;
        context[0] = nv4_ramin_readl(d, instance) & (nv10 ? 0x7f33f0ff : 0x0303f0ff);
        context[1] = nv4_ramin_readl(d, instance + 4) & 0xffff3f03;
        context[2] = nv4_ramin_readl(d, instance + 8);
        context[3] = data & 0xffff;
        if (nv10)
            context[4] = nv4_ramin_readl(d, instance + 12);
    } else {
        const unsigned class_id = nv4_graph_object(d, subchannel)[0] & 0xff;
        const int nv10 = d->board->chipset >= 0x10;
        const int native_surface3d = nv10 && class_id == 0x93;
        const int surface3d = class_id == 0x53 || native_surface3d;
        const int dvd = class_id == 0x38 || (nv10 && class_id == 0x88);
        const int scaled = class_id == 0x77 || (nv10 && class_id == 0x89);
        const int solid_shape = class_id >= 0x5c && class_id <= 0x5e;
        const int native_ifc = nv10 && (class_id == 0x65 || class_id == 0x8a);
        const int ifc = class_id == 0x61 || native_ifc;
        const int nv15_blit = blit && class_id == 0x9f;
        if (method == 0x104 && class_id) {
            if (data > 1 || (graph->notify & NV4_NOTIFY_ARMED) || !(nv4_graph_object(d, subchannel)[1] >> 16))
                return 0;
            graph->notify = (graph->notify & ~NV4_NOTIFY_AWAKEN) |
                            NV4_NOTIFY_ARMED | (data ? NV4_NOTIFY_AWAKEN : 0);
        } else if (method == 0x100 && class_id) {
            // Nop has no work. It still completes an armed notifier.
        } else if (((nv15_blit || (celsius && class_id == 0x96)) && method >= 0x120 && method <= 0x130) ||
                   (nv15_blit && method == 0x134)) {
            if (!nv15_graph_flip_method(graph, class_id, method, data))
                return 0;
        } else if (method == 0x180 &&
                   (class_id == 0x19 || dvd || class_id == 0x39 ||
                    class_id == 0x42 || class_id == 0x62 || class_id == 0x4a || class_id == 0x52 || surface3d ||
                    class_id == 0x54 || class_id == 0x55 || class_id == 0x57 || class_id == 0x72 || solid_shape ||
                    blit || nv4_graph_indexed_class(class_id) || class_id == 0x66 ||
                    class_id == 0x76 || class_id == 0x7b || scaled || celsius || ifc)) {
            if (!nv4_graph_bind_dma(d, subchannel, 0, 3, data))
                return 0;
        } else if (method == 0x184 &&
                   (class_id == 0x39 || class_id == 0x4a || nv4_graph_indexed_class(class_id) || scaled)) {
            if (!nv4_graph_bind_dma(d, subchannel, 1, 2, data))
                return 0;
        } else if (class_id == 0x39 && method == 0x188) {
            if (!nv4_graph_bind_dma(d, subchannel, 2, 3, data))
                return 0;
        } else if (dvd && (method == 0x184 || method == 0x188)) {
            if (!nv4_graph_bind_dma(d, subchannel, method == 0x184 ? 2 : 1, 2, data))
                return 0;
        } else if (dvd && method == 0x18c) {
            if (!nv4_graph_bind_surface(d, 4, 3, class_id == 0x88 ? 63 : 31, data))
                return 0;
        } else if (class_id == 0x52 && method == 0x184) {
            if (!nv4_graph_bind_surface(d, 5, 0, 31, data))
                return 0;
        } else if (surface3d && (method == 0x184 || method == 0x188)) {
            const unsigned surface = method == 0x184 ? 2 : 3;
            if (!nv4_graph_bind_surface(d, surface, 0, native_surface3d ? 63 : 31, data))
                return 0;
        } else if ((class_id == 0x54 || class_id == 0x55) &&
                   (method == 0x184 || method == 0x188 || method == 0x18c)) {
            if (!nv4_graph_texture_context(d, subchannel, method, data))
                return 0;
        } else if (class_id == 0x19 && (method == 0x300 || method == 0x304)) {
            nv4_graph_set_clip(graph, method, data);
        } else if (class_id == 0x43 && method == 0x300) {
            graph->rop = data;
        } else if (class_id == 0x72 && method == 0x300) {
            graph->beta4 = data;
        } else if (nv10 && ((class_id == 0x7b || class_id == 0x89 || class_id == 0x8a || nv15_blit) &&
                           method == 0x108 && !data)) {
            if (timer_is_enabled(&d->graph_event))
                return 0;
        } else if (nv10 &&
                   (((class_id == 0x4a || class_id == 0x66 || class_id == 0x89) && method == 0x198) ||
                    ((blit || ifc) && method == 0x19c) ||
                    (class_id == 0x64 && method == 0x1a0) ||
                    (class_id == 0x7b && method == 0x184))) {
            if (!nv10_graph_bind_surface2d(d, subchannel, class_id, data))
                return 0;
        } else if (nv10 && method >= 0x184 &&
                   (((native_ifc || nv15_blit) && method <= 0x198) ||
                    (class_id == 0x64 && method >= 0x188 && method <= 0x19c) ||
                    ((class_id == 0x66 || class_id == 0x89 || solid_shape) && method <= 0x194))) {
            static const uint8_t ifc_slots[] = {
                NV10_2D_CHROMA, NV10_2D_CLIP, NV10_2D_PATTERN, NV10_2D_ROP, NV10_2D_BETA, NV10_2D_BETA4
            };
            unsigned slot = (method - 0x184) >> 2;
            if (class_id == 0x64)
                slot--;
            if (native_ifc || nv15_blit || class_id == 0x64)
                slot = ifc_slots[slot];
            else if (solid_shape && !slot)
                slot = NV10_2D_CLIP;
            if (!nv10_graph_bind_2d_context(d, subchannel, slot, data))
                return 0;
        } else if (nv10 && (((native_ifc || class_id == 0x66) && (method == 0x2f8 || method == 0x2fc)) ||
                            (class_id == 0x64 && (method == 0x3e0 || method == 0x3e4)) ||
                            (class_id == 0x89 && (method == 0x2fc || method == 0x304)) ||
                            ((class_id == 0x7b || solid_shape || nv15_blit) && method == 0x2fc))) {
            if (!nv10_graph_image_operation(d, subchannel, class_id, method, data))
                return 0;
        } else if (nv10 && solid_shape && method == 0x198 &&
                   nv10_graph_bind_surface2d(d, subchannel, class_id, data)) {
            // NV10 patches the linear target for these solid shapes.
        } else if (nv4_graph_is_software_method(d, class_id, method)) {
            graph->status = NV4_PGRAPH_PROTECTION_FAULT;
            graph->source = NV4_PGRAPH_ILLEGAL_METHOD;
            graph->intr |= NV4_PGRAPH_NOTIFY;
            graph->access = 0;
            if (d->trace)
                pclog("NV4 PGRAPH SOFTWARE addr=%08x data=%08x\n", graph->trap_addr, data);
        } else if (!(class_id == 0x44 && nv4_graph_pattern_method(d, subchannel, method, data)) &&
                   !((class_id == 0x42 || class_id == 0x62) && nv4_graph_surface_method(d, class_id, method, data)) &&
                   !(class_id == 0x52 && nv4_graph_swizzled_method(d, method, data)) &&
                   !(surface3d && nv4_graph_surface3d_method(d, method, data, native_surface3d)) &&
                   !((class_id == 0x54 || class_id == 0x55) &&
                     nv4_graph_triangle_method(d, channel, subchannel, class_id, method, data)) &&
                   !(class_id == 0x4a && nv4_graph_gdi_draw(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x5c && nv10_graph_line_method(d, subchannel, method, data)) &&
                   !(class_id == 0x5d && nv4_graph_solid_triangle_method(d, subchannel, method, data)) &&
                   !(class_id == 0x5e && nv4_graph_rectangle_method(d, subchannel, method, data)) &&
                   !(celsius && nv10_graph_celsius_method(d, channel, subchannel, method, data)) &&
                   !(class_id == 0x39 && nv4_graph_m2mf(d, subchannel, method, data)) &&
                   !(blit && nv4_graph_blit(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x7b && nv10_graph_texture_upload(d, subchannel, method, data)) &&
                   !(scaled && nv4_graph_scaled_image(d, subchannel, method, data)) &&
                   !(nv10 && class_id == 0x66 && nv10_graph_stretched_image(d, subchannel, method, data)) &&
                   !((nv4_graph_indexed_class(class_id) || ifc) &&
                     nv4_graph_cpu_upload(d, subchannel, class_id, method, data)) &&
                   !nv4_graph_2d_format(d, subchannel, class_id, method, data)) {
            if (d->trace_errors && !d->trace_method_blocked) {
                pclog("NV4 PGRAPH BLOCKED class=%02x channel=%u subchannel=%u method=%04x data=%08x "
                      "context=%08x/%08x/%08x surface=%08x valid=%08x type=%08x\n",
                      class_id, channel, subchannel, method, data, nv4_graph_object(d, subchannel)[0],
                      nv4_graph_object(d, subchannel)[1], nv4_graph_object(d, subchannel)[2], graph->surface_format,
                      graph->context_valid, graph->surface_type);
                if (scaled && method == 0x40c) {
                    const nv4_scaled_image_t *image = &graph->scaled_image;
                    pclog("NV4 scaled image clip=%08x/%08x output=%08x/%08x step=%08x/%08x input=%08x/%08x/%08x\n",
                          image->clip_point, image->clip_size, image->output_point, image->output_size,
                          image->du_dx, image->dv_dy, image->input_size, image->input_format, image->input_offset);
                }
                if (celsius && method >= 0x1800) {
                    const nv10_celsius_t *state = &graph->celsius[channel];
                    const uint32_t *fmt = state->vertex_format;
                    pclog("NV10 CELSIUS INLINE primitive=%u word=%u/%u format=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
                          state->primitive, state->inline_words, state->inline_vertex_words,
                          fmt[0], fmt[1], fmt[2], fmt[3], fmt[4], fmt[5], fmt[6], fmt[7]);
                }
                d->trace_method_blocked = 1;
            }
            return 0;
        }
    }
    d->trace_method_blocked = 0;
    if (d->board->chipset < 0x10 || !method || subchannel != nv4_graph_subchannel(graph))
        memcpy(graph->current, graph->context[subchannel], sizeof(graph->current));
    graph->ctx_user = (graph->ctx_user & ~0xe000u) | (subchannel << 13);
    if (complete_notify && !graph->intr) {
        nv10_graph_flush_raster(d);
        if (timer_is_enabled(&d->graph_event)) {
            graph->deferred_notifier = notifier;
            graph->notify_deferred = 1;
        } else
            nv4_graph_complete_notify(d, &notifier);
    }
    return 1;
}

static int
nv4_fifo_cache_empty(const nv4_fifo_t *fifo)
{
    return fifo->get == fifo->put && !fifo->cache_full;
}

static void
nv4_fifo_cache_advance(nv4_fifo_t *fifo)
{
    fifo->get = (fifo->get + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    fifo->cache_full = 0;
}

static int
nv4_fifo_pull(nv4_t *d)
{
    nv4_fifo_t *fifo = &d->fifo;
    if (!(d->pmc_enable & NV4_PFIFO_ENABLE) || !(fifo->pull0 & 1) ||
        (fifo->intr & NV4_PFIFO_CACHE_ERROR) || nv4_fifo_cache_empty(fifo))
        return 0;

    const uint32_t entry = fifo->cache[fifo->get].method;
    const unsigned method = entry & 0x1ffc;
    if (method == 0x50 && d->board->chipset >= 0x10) {
        fifo->ref = fifo->cache[fifo->get].data;
        nv4_fifo_cache_advance(fifo);
        return 1;
    }
    const unsigned subch_shift = ((entry >> 13) & 7) * 4;
    const unsigned channel = fifo->push1 & fifo->channel_mask;
    uint32_t context = 0;
    const unsigned bound_engine = (fifo->engines >> subch_shift) & 0xf;
    unsigned engine = bound_engine;
    const int has_handle = method == 0 || (method >= 0x180 && method < 0x200);
    if (has_handle)
        context = nv4_ramht_lookup(d, channel, fifo->cache[fifo->get].data);
    if (method == 0 && context)
        engine = (context >> 16) & 3;

    const int missing = has_handle && !context;
    if (!missing && engine) {
        const uint32_t data = has_handle ? context & 0xffff : fifo->cache[fifo->get].data;
        if (engine != 1 || !nv4_graph_method(d, channel, entry, data))
            return 0;
        fifo->pull1 = engine;
        fifo->engines = (fifo->engines & ~(0xfu << subch_shift)) | (engine << subch_shift);
        nv4_fifo_cache_advance(fifo);
        return 1;
    }

    fifo->pull0 = missing ? 0x10 : 0x100;
    if (!missing)
        fifo->pull1 = bound_engine;
    fifo->hash = context ? ((context & 0xffff) | 0x10000) : 0;
    fifo->intr |= NV4_PFIFO_CACHE_ERROR;
    if (d->trace)
        pclog("NV4 CACHE1 TRAP method=%04x context=%08x\n", entry, context);
    return 0;
}

static void
nv4_fifo_fault(nv4_fifo_t *fifo, unsigned error, uint32_t intr)
{
    fifo->dma_state = (fifo->dma_state & 0x1fffffffu) | (error << 29);
    fifo->dma_push |= 0x1000;
    fifo->intr |= intr;
}

static int
nv4_fifo_enqueue(nv4_t *d, uint32_t method, uint32_t data)
{
    nv4_fifo_t *fifo = &d->fifo;
    const uint32_t next = (fifo->put + 1) & (NV4_PFIFO_CACHE_ENTRIES - 1);
    if (fifo->cache_full || next == fifo->get)
        return 0;

    fifo->cache[fifo->put].method = method;
    fifo->cache[fifo->put].data = data;
    fifo->put = next;
    if (d->trace_bus)
        always_log("NV PFIFO W ch=%u subch=%u method=%04x value=%08x\n",
                   fifo->push1 & fifo->channel_mask, (method >> 13) & 7, method & 0x1ffc, data);
    if (d->trace)
        pclog("NV4 CACHE1 METHOD ch=%u method=%04x data=%08x\n", fifo->push1 & fifo->channel_mask, method, data);
    return 1;
}

static void
nv4_fifo_pump(nv4_t *d)
{
    nv4_fifo_t *fifo = &d->fifo;
    const int nv10 = d->board->chipset >= 0x10;
    const unsigned channel = fifo->push1 & fifo->channel_mask;
    const int empty = fifo->dma_get == fifo->dma_put;
    if (nv10 && (d->pmc_enable & NV4_PFIFO_ENABLE) && !(fifo->push1 & 0x100)) {
        // PIO channels have no pushbuffer descriptor to load.
        fifo->dma_ctl |= NV4_PFIFO_DMA_CTL_VALID;
        return;
    }
    if (!(d->pmc_enable & NV4_PFIFO_ENABLE) || !(d->pci[4] & PCI_COMMAND_L_BM) ||
        !(fifo->push0 & 1) || !(fifo->push1 & 0x100) || !(fifo->channel_mode & (1u << channel)) ||
        (fifo->dma_push & 0x1001) != 1 ||
        (empty && (!nv10 || (fifo->dma_ctl & NV4_PFIFO_DMA_CTL_VALID))))
        return;

    const uint32_t instance = fifo->dma_instance << 4;
    const uint32_t flags = nv4_ramin_readl(d, instance);
    const uint32_t limit = nv4_ramin_readl(d, instance + 4);
    const unsigned target = (flags >> 16) & 3;
    const uint32_t adjust = flags >> 20;
    const int local = target == 0 && d->board->chipset >= 5;
    const uint32_t end = local ? d->svga.vram_mask : UINT32_MAX;
    if ((!local && target < 2) || !(flags & 0x1000)) {
        if (!empty)
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
        return;
    }
    fifo->dma_ctl = NV4_PFIFO_DMA_CTL_VALID | (flags & 0x33000u) | (adjust & 0xffcu);
    fifo->dma_limit = limit;
    for (unsigned budget = 0; budget < 8192 && fifo->dma_get != fifo->dma_put; ++budget) {
        const uint32_t get = fifo->dma_get;
        if ((get & 3) || get > limit || limit - get < 3 || get > UINT32_MAX - adjust) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }

        const uint32_t offset = get + adjust;
        const uint32_t entry = instance + 8 + ((flags & 0x2000) ? 0 : (offset >> 12) * 4);
        const uint32_t pte = entry < NV4_PRAMIN_SIZE ? nv4_ramin_readl(d, entry) : 0;
        fifo->dma_tlb_pte = pte;
        if (!(pte & 1)) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_PTE);
            return;
        }

        const uint32_t base = pte & 0xfffff000u;
        const uint32_t displacement = (flags & 0x2000) ? offset : offset & 0xfff;
        if (base > end || displacement > end - base || end - base - displacement < 3) {
            nv4_fifo_fault(fifo, 6, NV4_PFIFO_DMA_ERROR);
            return;
        }
        const uint32_t addr = base + displacement;
        uint32_t word;
        if (local) {
            if (d->raster_batch) {
                nv10_raster_batch_flush_for_read(d->raster_batch, addr, sizeof(word));
                nv10_graph_charge_raster(d, nv10_raster_batch_take_work(d->raster_batch));
            }
            nv10_raster_gpu_flush_read(d->raster_gpu, addr, sizeof(word));
            word = nv4_vram_readl(d, addr);
        } else if (d->raster_batch) {
            // A DMA pushbuffer can live in the host bridge's AGP aperture.
            const uint8_t *data = nv4_dma_system_ptr(d, addr, sizeof(word));
            if (data) {
                word = (uint32_t) data[0] |
                       ((uint32_t) data[1] << 8) |
                       ((uint32_t) data[2] << 16) |
                       ((uint32_t) data[3] << 24);
            } else {
                nv10_graph_flush_raster(d);
                nv10_raster_gpu_flush(d->raster_gpu);
                word = nv4_bus_readl(d, addr);
            }
        } else {
            word = nv4_bus_readl(d, addr);
        }
        const uint32_t count = (fifo->dma_state >> 18) & 0x7ff;
        if (count) {
            const uint32_t method = fifo->dma_state & 0xfffdu;
            if (!nv4_fifo_enqueue(d, method, word))
                return;
            const uint32_t next = (method & 1) ? method : (method & 0xe000) | ((method + 4) & 0x1ffc);
            fifo->dma_state = next | ((count - 1) << 18);
        } else if ((word & 0xe0000003) == 0x20000000) {
            fifo->dma_get = word & 0x1ffffffc;
            continue;
        } else if ((word & 0xe0030003) == 0) {
            fifo->dma_state = word & 0x1ffcfffcu;
        } else if (nv10 && (word & 0xe0030003) == 0x40000000) {
            fifo->dma_state = (word & 0x1ffcfffcu) | 1;
        } else {
            nv4_fifo_fault(fifo, 4, NV4_PFIFO_DMA_ERROR);
            return;
        }
        fifo->dma_get = get + 4;
    }
}

static uint32_t
nv4_ramfc_offset(const nv4_fifo_t *fifo, unsigned channel)
{
    return (fifo->ramfc << 8) + channel * 32u;
}

static void
nv4_ramfc_writel(nv4_t *d, uint32_t offset, uint32_t value)
{
    nv4_vram_writel(d, nv4_ramin_address(d, offset), value);
}

static void
nv4_fifo_switch(nv4_t *d, unsigned channel)
{
    nv4_fifo_t *fifo = &d->fifo;
    const int nv10 = d->board->chipset >= 0x10;
    const unsigned offset = nv10 ? 4 : 0;
    const uint32_t old = nv4_ramfc_offset(fifo, fifo->push1 & fifo->channel_mask);
    if (fifo->push1 & 0x100) {
        nv4_ramfc_writel(d, old, fifo->dma_put);
        nv4_ramfc_writel(d, old + 4, fifo->dma_get);
        if (nv10)
            nv4_ramfc_writel(d, old + 8, fifo->ref);
        nv4_ramfc_writel(d, old + 8 + offset, fifo->dma_instance);
        nv4_ramfc_writel(d, old + 0xc + offset, fifo->dma_state);
        nv4_ramfc_writel(d, old + 0x10 + offset, fifo->dma_fetch);
    }
    nv4_ramfc_writel(d, old + 0x14 + offset, fifo->engines);
    nv4_ramfc_writel(d, old + 0x18 + offset, fifo->pull1);

    const uint32_t next = nv4_ramfc_offset(fifo, channel);
    fifo->dma_put = nv4_ramin_readl(d, next) & ~3u;
    fifo->dma_get = nv4_ramin_readl(d, next + 4) & ~3u;
    if (nv10)
        fifo->ref = nv4_ramin_readl(d, next + 8);
    fifo->dma_instance = nv4_ramin_readl(d, next + 8 + offset) & 0xffff;
    fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
    fifo->dma_state = nv4_ramin_readl(d, next + 0xc + offset);
    fifo->dma_fetch = nv4_ramin_readl(d, next + 0x10 + offset);
    fifo->engines = nv4_ramin_readl(d, next + 0x14 + offset);
    fifo->pull1 = nv4_ramin_readl(d, next + 0x18 + offset);
    const int dma = (fifo->channel_mode >> channel) & 1;
    fifo->push1 = (dma << 8) | channel;
    fifo->dma_push = dma;
    if (d->trace)
        pclog("NV4 RAMFC SWITCH channel=%u get=%08x put=%08x instance=%04x\n",
              channel, fifo->dma_get, fifo->dma_put, fifo->dma_instance);
}

static void
nv4_fifo_reset(nv4_fifo_t *fifo)
{
    timer_disable(&fifo->dma_timer);
    const nv4_fifo_t reset = {
        .dma_timer = fifo->dma_timer,
        .channel_mask = fifo->channel_mask,
        // NV10 reports a valid default context while the pusher is stopped.
        .dma_ctl = NV4_PFIFO_DMA_CTL_VALID,
    };
    *fifo = reset;
}

static int
nv10_fifo_inline_method(nv4_t *d)
{
    const nv4_fifo_t *fifo = &d->fifo;
    const unsigned method = fifo->cache[fifo->get].method;
    const unsigned subchannel = (method >> 13) & 7;
    return (method & 0x1ffc) >= 0x1800 &&
           nv4_graph_is_celsius(d, nv4_graph_object(d, subchannel)[0] & 0xff);
}

static unsigned
nv10_fifo_inline_budget(nv4_t *d)
{
    const nv4_fifo_t *fifo = &d->fifo;
    const unsigned count = (fifo->dma_state >> 18) & 0x7ff;
    if (d->board->chipset < 0x10 || !count || !(fifo->dma_state & 1) ||
        (fifo->dma_state & 0x1ffc) < 0x1800 || fifo->dma_put <= fifo->dma_get ||
        (d->graph.notify & NV4_NOTIFY_ARMED) || nv4_fifo_cache_empty(fifo) || !nv10_fifo_inline_method(d))
        return 0;

    // Celsius inline methods only write VRAM. Refill within a verified system RAM span after draining them.
    nv4_dma_t dma;
    uint32_t address;
    if (!nv4_dma_load(d, fifo->dma_instance, &dma) || !dma.target)
        return 0;
    const unsigned span = nv4_dma_span(d, &dma, fifo->dma_get, 0, &address);
    const unsigned length = MIN(span, MIN(count * 4, fifo->dma_put - fifo->dma_get)) & ~3u;
    return length && nv4_dma_system_ptr(d, address, length) ? length / 4 : 0;
}

static void
nv4_fifo_retire_cache(nv4_t *d)
{
    nv4_fifo_t *fifo = &d->fifo;
    nv4_fifo_pump(d);
    for (;;) {
        unsigned budget = nv10_fifo_inline_budget(d);
        if (!nv4_fifo_pull(d))
            return;
        while (budget > 1 && !nv4_fifo_cache_empty(fifo) && nv10_fifo_inline_method(d)) {
            if (!nv4_fifo_pull(d))
                break;
            budget--;
        }
        nv4_fifo_pump(d);
    }
}

static void
nv4_fifo_service(nv4_t *d)
{
    nv4_fifo_t *fifo = &d->fifo;
    nv4_graph_t *graph = &d->graph;
    if (graph->fifo_stage_method & NV10_PGRAPH_FIFO_STAGE_VALID) {
        const unsigned channel = (graph->fifo_stage_method >> 20) & fifo->channel_mask;
        const unsigned subchannel = (graph->fifo_stage_method >> 16) & 7;
        const uint32_t entry = (subchannel << 13) | (graph->fifo_stage_method & 0x1ffc);
        // Stage 2 already contains a resolved method and bypasses the PFIFO puller.
        if (nv4_graph_method(d, channel, entry, graph->fifo_stage_data))
            graph->fifo_stage_method &= ~NV10_PGRAPH_FIFO_STAGE_VALID;
        nv4_update_irq(d);
        return;
    }
    if (timer_is_enabled(&fifo->dma_timer)) {
        nv4_update_irq(d);
        return;
    }

    nv4_fifo_retire_cache(d);

    const unsigned active = fifo->push1 & fifo->channel_mask;
    if ((fifo->push1 & 0x100) && fifo->dma_get == fifo->dma_put)
        fifo->pending &= ~(1u << active);

    if ((d->pmc_enable & NV4_PFIFO_ENABLE) && (fifo->caches & 1) && (fifo->push0 & 1) &&
        nv4_fifo_cache_empty(fifo) && !(fifo->intr & NV4_PFIFO_CACHE_ERROR) &&
        (!(fifo->push1 & 0x100) || fifo->dma_get == fifo->dma_put)) {
        uint32_t pending = fifo->pending & fifo->channel_mode;
        if (fifo->push1 & 0x100)
            pending &= ~(1u << active);
        if (pending) {
            unsigned channel = (active + 1) & fifo->channel_mask;
            while (!(pending & (1u << channel)))
                channel = (channel + 1) & fifo->channel_mask;
            nv10_graph_flush_raster(d);
            nv4_fifo_switch(d, channel);
            nv4_fifo_retire_cache(d);
            if (fifo->dma_get == fifo->dma_put)
                fifo->pending &= ~(1u << channel);
        }
    }
    // Publish all writes before guest CPU or scanout can observe VRAM.
    nv10_graph_flush_raster(d);
    if (!d->raster_gpu_defer) {
        nv10_raster_gpu_flush(d->raster_gpu);
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
    }
    nv4_update_irq(d);
}

static void
nv4_fifo_dma_start(void *priv)
{
    nv4_fifo_service(priv);
}

static void
nv4_graph_finish_work(void *priv)
{
    nv4_t *d = priv;
    if (d->graph.notify_deferred) {
        d->graph.notify_deferred = 0;
        nv4_graph_complete_notify(d, &d->graph.deferred_notifier);
    }
    nv4_fifo_service(d);
}

static unsigned
nv4_fifo_pio_free(const nv4_t *d, unsigned channel)
{
    const nv4_fifo_t *fifo = &d->fifo;
    if (!(d->pmc_enable & NV4_PFIFO_ENABLE) || !(fifo->push0 & 1) ||
        (fifo->channel_mode & (1u << channel)) || (fifo->intr & NV4_PFIFO_CACHE_ERROR))
        return 0;

    const unsigned mask = NV4_PFIFO_CACHE_ENTRIES - 1;
    if (fifo->cache_full)
        return 0;
    if ((fifo->push1 & (0x100 | fifo->channel_mask)) == channel)
        return ((fifo->get - fifo->put - 1) & mask) * 4;
    if (!(fifo->caches & 1) || !nv4_fifo_cache_empty(fifo) ||
        ((fifo->push1 & 0x100) && fifo->dma_get != fifo->dma_put))
        return 0;
    return mask * 4;
}

static void
nv4_fifo_pio_write(nv4_t *d, unsigned channel, uint32_t entry, uint32_t data)
{
    const unsigned method = entry & 0x1ffc;
    if ((method && method < 0x100) || !nv4_fifo_pio_free(d, channel))
        return;
    if ((d->fifo.push1 & (0x100 | d->fifo.channel_mask)) != channel)
        nv4_fifo_switch(d, channel);
    nv4_fifo_enqueue(d, entry, data);
    nv4_fifo_service(d);
}

static unsigned
nv4_fifo_cache_index(uint32_t addr)
{
    return ((addr - NV4_PFIFO_CACHE_BASE) >> 3) & (NV4_PFIFO_CACHE_ENTRIES - 1);
}

static uint32_t
nv4_fifo_read(nv4_t *d, uint32_t addr)
{
    nv4_fifo_t *fifo = &d->fifo;
    const int nv10 = d->board->chipset >= 0x10;
    if (addr >= NV4_PFIFO_CACHE_BASE && addr < NV4_PFIFO_CACHE_END) {
        const unsigned index = nv4_fifo_cache_index(addr);
        return addr & 4 ? fifo->cache[index].data : fifo->cache[index].method;
    }
    switch (addr) {
        case 0x2040: return fifo->wait_retry;
        case 0x2044: return fifo->dma_timeslice;
        case 0x2048: return fifo->pio_timeslice;
        case 0x204c: return fifo->timeslice;
        case 0x2080: return nv10 && (fifo->intr & NV4_PFIFO_CACHE_ERROR) ? 0x10 : 0;
        case 0x2100: return fifo->intr;
        case 0x2140: return fifo->intr_enable;
        case 0x2210: return fifo->ramht;
        case 0x2214: return fifo->ramfc;
        case 0x2218: return fifo->ramro;
        case 0x2400: return 0x10;
        case 0x2500: return fifo->caches;
        case 0x2504: return fifo->channel_mode;
        case 0x2508: return fifo->pending;
        case 0x3200: return fifo->push0;
        case 0x3204: return fifo->push1;
        case 0x3210: return fifo->put << 2;
        case 0x3214:
            if (nv4_fifo_cache_empty(fifo))
                return 0x10;
            return fifo->cache_full ? 0x100 : 0;
        case 0x3220: return fifo->dma_push | (fifo->dma_get == fifo->dma_put ? 0x100 : 0);
        case 0x3224: return fifo->dma_fetch;
        case 0x3228: return fifo->dma_state;
        case 0x322c: return fifo->dma_instance;
        case 0x3230: return fifo->dma_ctl;
        case 0x3234: return fifo->dma_limit;
        case 0x323c: return fifo->dma_tlb_pte;
        case 0x3240: return fifo->dma_put;
        case 0x3244: return fifo->dma_get;
        case 0x3248: return fifo->ref;
        case 0x3250: return fifo->pull0;
        case 0x3254: return fifo->pull1;
        case 0x3258: return fifo->hash;
        case 0x3270: return fifo->get << 2;
        case 0x3280: return fifo->engines;
        default: return 0;
    }
}

static void
nv4_fifo_write(nv4_t *d, uint32_t addr, uint32_t value)
{
    nv4_fifo_t *fifo = &d->fifo;
    const int nv10 = d->board->chipset >= 0x10;
    if (addr >= NV4_PFIFO_CACHE_BASE && addr < NV4_PFIFO_CACHE_END) {
        const unsigned index = nv4_fifo_cache_index(addr);
        // Software can replace a cached method and its data before restarting the puller.
        if (addr & 4)
            fifo->cache[index].data = value;
        else
            fifo->cache[index].method = value & (d->board->chipset >= 0x10 ? 0xfffd : 0xfffc);
        return;
    }
    switch (addr) {
        // Retain the timing fields until the emulated scheduler models the retry and slice clocks.
        case 0x2040:
            if (nv10)
                fifo->wait_retry = value & 0x3ff;
            return;
        case 0x2044:
            if (nv10)
                fifo->dma_timeslice = value & 0x0101ffff;
            return;
        case 0x2048:
            if (nv10)
                fifo->pio_timeslice = value & 0x0101ffff;
            return;
        case 0x204c:
            if (nv10)
                fifo->timeslice = value & 0x3ffff;
            return;
        case 0x2100: fifo->intr &= ~value; break;
        case 0x2140: fifo->intr_enable = value & 0x11111; break;
        case 0x2210: fifo->ramht = value & 0x030301f0; break;
        case 0x2214: fifo->ramfc = value & (d->board->chipset >= 0x10 ? 0x1fc : 0x1fe); break;
        case 0x2218: fifo->ramro = value & 0x101fe; break;
        case 0x2500: fifo->caches = value & 1; break;
        case 0x2504: fifo->channel_mode = value & (UINT32_MAX >> (31 - fifo->channel_mask)); break;
        case 0x2508: fifo->pending = value & (UINT32_MAX >> (31 - fifo->channel_mask)); break;
        case 0x3200: fifo->push0 = value & 1; break;
        case 0x3204: fifo->push1 = value & (0x100 | fifo->channel_mask); break;
        case 0x3210:
            fifo->put = (value >> 2) & (NV4_PFIFO_CACHE_ENTRIES - 1);
            fifo->cache_full = 0;
            break;
        case 0x3220: fifo->dma_push = value & 0x1001; break;
        case 0x3224: fifo->dma_fetch = value & 0xfe0f8; break;
        case 0x3228: fifo->dma_state = value & (d->board->chipset >= 0x10 ? 0xfffcfffd : 0xfffcfffc); break;
        case 0x322c:
            if (fifo->dma_instance != (value & 0xffff))
                fifo->dma_ctl &= ~NV4_PFIFO_DMA_CTL_VALID;
            fifo->dma_instance = value & 0xffff;
            break;
        case 0x3230: fifo->dma_ctl = value; break;
        case 0x3234: fifo->dma_limit = value; break;
        case 0x323c: fifo->dma_tlb_pte = value; break;
        case 0x3240: fifo->dma_put = value & ~3u; break;
        case 0x3244: fifo->dma_get = value & ~3u; break;
        case 0x3248:
            if (d->board->chipset >= 0x10)
                fifo->ref = value;
            break;
        case 0x3250: fifo->pull0 = (fifo->pull0 & ~1u) | (value & 1); break;
        case 0x3254: fifo->pull1 = value & 1; break;
        case 0x3258: fifo->hash = value & 0x1ffff; fifo->pull0 &= 1; break;
        case 0x3270: {
            const unsigned mask = NV4_PFIFO_CACHE_ENTRIES - 1;
            const unsigned get = (value >> 2) & mask;
            // A driver can restore the preceding GET after the DMA pusher refills the cache.
            if (get != fifo->get)
                fifo->cache_full = d->board->chipset >= 0x10 && get == fifo->put &&
                                   ((get + 1) & mask) == fifo->get;
            fifo->get = get;
            break;
        }
        case 0x3280: fifo->engines = value & 0x11111111; break;
        default: return;
    }
    nv4_fifo_service(d);
}

/* Context words that only the driver's channel save and restore use. NVIDIA's
   resource manager reads each one on save and writes it back on restore. */
static uint32_t *
nv10_graph_saved_word(nv4_graph_t *graph, uint32_t addr, uint32_t *mask)
{
    static const struct {
        uint16_t first, last;
        uint32_t mask;
    } words[] = {
        { 0x400, 0x430, UINT32_MAX }, // ABS_X_RAM; 434h is the clip vertex
        { 0x438, 0x4b0, UINT32_MAX }, // ABS_Y_RAM; 4B4h is the clip vertex
        { 0x4b8, 0x4fc, UINT32_MAX },
        { 0x500, 0x504, 0x300000ff }, // X_MISC, Y_MISC
        { 0x510, 0x510, 0x00ffffff }, // MISC24_0
        { 0x514, 0x514, 0xf113ffff }, // XY_LOGIC_MISC0
        { 0x518, 0x51c, 0x00111031 }, // XY_LOGIC_MISC1, _2
        { 0x520, 0x520, 0x7f7f1111 }, // XY_LOGIC_MISC3
        { 0x524, 0x530, UINT32_MAX }, // CLIPX_0, _1, CLIPY_0, _1
        { 0x534, 0x538, 0x0003ffff }, // ABS_ICLIP_XMAX, _YMAX
        { 0x570, 0x574, 0x00ffffff }, // MISC24_1, _2
        { 0x578, 0x578, 0xdfffffff }, // VALID2
        { 0x57c, 0x584, UINT32_MAX }, // PASSTHRU_0-2
        { 0x588, 0x588, 0x0000ffff }, // DIMX_TEXTURE
        { 0x58c, 0x58c, 0x0001ffff }, // WDIMX_TEXTURE
        { 0x774, 0x774, 0x0000033f }, // DVD_COLORFMT
        { 0x778, 0x778, 0x01030000 }, // SCALED_FORMAT
    };
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (addr >= words[i].first && addr <= words[i].last && !(addr & 3)) {
            *mask = words[i].mask;
            return &graph->saved_words[(addr - NV10_PGRAPH_SAVED_BASE) >> 2];
        }
    }
    return NULL;
}

static uint32_t *
nv4_graph_context_register(nv4_t *d, uint32_t addr, uint32_t *mask)
{
    nv4_graph_t *graph = &d->graph;
    const int nv10 = d->board->chipset >= 0x10;
    const unsigned current = nv10 ? 0x14c : 0x160;
    const unsigned cache = nv10 ? 0x160 : 0x180;
    *mask = UINT32_MAX;
    if (addr == (nv10 ? 0x144 : 0x170)) {
        *mask = 0x11010103;
        return &graph->ctx_control;
    }
    if (addr == (nv10 ? 0x148 : 0x174)) {
        *mask = (d->fifo.channel_mask << 24) | 0xe000;
        return &graph->ctx_user;
    }
    if (addr >= current && addr < current + (nv10 ? 20 : 16)) {
        const unsigned field = (addr - current) >> 2;
        if (field == 3)
            *mask = 0xffff;
        return &graph->current[field];
    }
    if (addr >= cache && addr < 0x200) {
        const unsigned field = (addr - cache) >> 5;
        if (field == 3)
            *mask = 0xffff;
        return &graph->context[(addr >> 2) & 7][field];
    }
    if (!nv10)
        return NULL;
    if (addr >= 0x550 && addr < 0x560) {
        // Celsius 0200h/0204h keep the target clip here: X and Y minimum, then maximum.
        const unsigned field = (addr - 0x550) >> 2;
        *mask = field < 2 ? 0xffff : 0x3ffff;
        return (uint32_t *) &nv10_graph_current_celsius(d)->target_clip[field];
    }
    return nv10_graph_saved_word(graph, addr, mask);
}

static uint32_t
nv10_tile_status(const nv10_tile_t *tile)
{
    unsigned pitch = tile->pitch >> 8;
    if (!pitch || (pitch & 1))
        return 0;
    unsigned shift = 0;
    while (!(pitch & 1)) {
        pitch >>= 1;
        shift++;
    }
    if (pitch > 7)
        return 0;
    return (tile->base & NV10_TILE_ENABLE) | (shift << 4) | (pitch >> 1);
}


static uint32_t
nv10_tile_read(const nv10_tile_t *tiles, unsigned offset)
{
    const nv10_tile_t *tile = &tiles[offset >> 4];
    switch (offset & 15) {
        case 0: return tile->base;
        case 4: return tile->limit;
        case 8: return tile->pitch;
        default: return nv10_tile_status(tile);
    }
}

static int
nv10_tile_write(nv10_tile_t *tiles, unsigned offset, uint32_t value)
{
    nv10_tile_t *tile = &tiles[offset >> 4];
    uint32_t *field;
    switch (offset & 15) {
        case 0: field = &tile->base; value &= NV10_TILE_ENABLE | NV10_TILE_ADDRESS; break;
        case 4: field = &tile->limit; value &= NV10_TILE_ADDRESS; break;
        case 8: field = &tile->pitch; value &= 0xff00u; break;
        default: return 0;
    }
    if (value == *field)
        return 0;
    *field = value;
    return 1;
}

static void
nv10_update_tile_map(const nv4_t *d, const nv10_tile_t *tiles, nv10_tile_map_t *map)
{
    map->active = 0;
    // CFG0 selects the partition width and the number of column bits.
    const unsigned config = d->fb_config[0];
    const unsigned partition = (config >> 4) & 3;
    const unsigned partition_bits = partition == 2 ? 0 : partition + 1;
    const unsigned bank_shift = 2 + partition_bits + MIN((config >> 24) & 15, 9);
    if (partition == 3 || bank_shift < 8)
        return;

    const unsigned row_bits = bank_shift - 8;
    const uint32_t vram_mask = d->svga.vram_mask;
    for (unsigned i = NV10_TILE_COUNT; i > 0; i--) {
        const nv10_tile_t *tile = &tiles[i - 1];
        const uint32_t status = nv10_tile_status(tile);
        const uint32_t base = tile->base & NV10_TILE_ADDRESS;
        if (!(status & NV10_TILE_ENABLE) || base > tile->limit || base > vram_mask)
            continue;
        if (!map->active) {
            for (uint32_t addr = 0; addr <= vram_mask; addr += NV10_TILE_BLOCK)
                map->blocks[addr / NV10_TILE_BLOCK] = addr;
            map->active = 1;
        }

        const uint32_t limit = MIN(tile->limit | 0x3fff, vram_mask);
        const unsigned pitch_shift = ((status >> 4) & 7) + 8;
        // NV10 arranges each bank as 256-byte rows and swaps adjacent
        // banks on alternating groups of rows.
        for (uint32_t addr = base; addr <= limit; addr += NV10_TILE_BLOCK) {
            const uint32_t offset = addr - base;
            const uint32_t row = (offset / tile->pitch) >> row_bits;
            const uint32_t column = (offset % tile->pitch) >> 8;
            const uint32_t bank = (row * (tile->pitch >> 8) + column) ^ (row & 1);
            const uint32_t bank_row = (offset >> pitch_shift) & ((1u << row_bits) - 1);
            map->blocks[addr / NV10_TILE_BLOCK] = (base + ((bank << bank_shift) | (bank_row << 8))) & vram_mask;
        }
    }
}

static uint32_t
nv4_aperture_address(const nv4_t *d, uint32_t address)
{
    return nv10_map_address(&d->fb_map, address & d->svga.vram_mask);
}

static void
nv10_update_fb_map(nv4_t *d)
{
    const int was_active = d->fb_map.active;
    nv10_update_tile_map(d, d->fb_tile, &d->fb_map);
    if (was_active != d->fb_map.active)
        svga_recalctimings(&d->svga);
    if (was_active || d->fb_map.active)
        d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}

static void
nv10_update_graph_map(nv4_t *d)
{
    nv10_raster_gpu_reset(d->raster_gpu);
    nv10_tile_map_t *map = &d->graph_map;
    nv10_update_tile_map(d, d->graph.tile, map);
    if (!map->active)
        return;

    // Separate raster bands can run in parallel only when no blocks alias.
    const uint32_t size = d->svga.vram_mask + 1;
    uint8_t *seen = calloc(size / NV10_TILE_BLOCK, 1);
    map->aliases = 1;
    if (!seen)
        return;
    map->aliases = 0;
    for (uint32_t block = 0; block < size / NV10_TILE_BLOCK; ++block) {
        const uint32_t mapped = map->blocks[block] / NV10_TILE_BLOCK;
        if (seen[mapped]) {
            map->aliases = 1;
            break;
        }
        seen[mapped] = 1;
    }
    free(seen);
}

static nv10_celsius_t *
nv10_graph_current_celsius(nv4_t *d)
{
    const unsigned channel = (d->graph.ctx_user >> 24) & d->fifo.channel_mask;
    return &d->graph.celsius[channel];
}

static uint32_t *
nv10_graph_texture_register(nv4_t *d, uint32_t addr, uint32_t *mask)
{
    nv10_celsius_texture_t *texture = &nv10_graph_current_celsius(d)->raster.texture[(addr >> 2) & 1];
    return nv10_celsius_texture_word(texture, (addr - 0xe00) >> 3, mask);
}

static uint32_t *
nv10_graph_pipe_word(nv4_t *d)
{
    nv10_celsius_t *celsius = nv10_graph_current_celsius(d);
    const unsigned address = d->graph.pipe_address;
    if (address < 0x40) {
        const unsigned attribute = address >> 3;
        return address & 4 ? &celsius->vertex_format[attribute] : &celsius->vertex_offset[attribute];
    }
    if (address == 0x40)
        return &celsius->primitive;
    if (address == 0x44)
        return &celsius->edge_flag;
    if (address == 0x48)
        return &celsius->pipe_vertex_control;
    if (address == 0x4c)
        return &celsius->pipe_vertex_state;
    if (address == 0x653c)
        return &celsius->pipe_vertex_components;
    if (address >= 0x6640 && address < 0x66c0 && (address & 0xf) < 12)
        return &celsius->raster.light[(address - 0x6640) >> 4].position[(address & 0xf) >> 2];
    if (address >= 0x6830 && address < 0x6a6c && (address - 0x6830) % 0x50 < 12)
        return &celsius->raster.light[(address - 0x6830) / 0x50].half_vector[(address & 0xf) >> 2];
    if (address == 0x6c10)
        return &celsius->raster.light_range_scale;
    if (address >= 0x7030 && address <= 0x70a0 && !(address & 0xf))
        return &celsius->raster.light[(address - 0x7030) >> 4].local_range;
    if (address >= 0x6740 && address < 0x6750)
        return &celsius->eye_position[(address - 0x6740) >> 2];
    if (address >= 0x6780 && address < 0x6790)
        return &celsius->raster.fog_plane[(address - 0x6780) >> 2];
    if (address >= 0x6790 && address < 0x67a0)
        return &celsius->raster.viewport_translate[(address - 0x6790) >> 2];
    if (address >= 0x6a80 && address < 0x6a8c)
        return &celsius->raster.distant_eye[(address - 0x6a80) >> 2];
    return NULL;
}

static uint32_t
nv4_graph_read(nv4_t *d, uint32_t addr)
{
    const nv4_graph_t *graph = &d->graph;
    const int nv10 = d->board->chipset >= 0x10;
    const nv4_m2mf_t *copy = &graph->m2mf;
    if (addr == (nv10 ? 0x770 : 0x760))
        return copy->pitch[0] | (copy->pitch[1] << 16);
    const unsigned tile_offset = addr - NV10_PGRAPH_TILE_BASE;
    if (nv10 && tile_offset < NV10_TILE_COUNT * 16)
        return nv10_tile_read(graph->tile, tile_offset);
    uint32_t mask;
    const uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context)
        return *context;
    if (nv10 && addr >= 0xe00 && addr < 0xe40)
        return *nv10_graph_texture_register(d, addr, &mask);
    if (nv10 && addr >= 0xe40 && addr < 0xe70)
        return *nv10_celsius_combiner_word(&nv10_graph_current_celsius(d)->raster.combiner,
                                         (addr - 0xe40) >> 2, &mask);
    if (addr >= 0x640 && addr < 0x658)
        return graph->surface_offset[(addr - 0x640) >> 2];
    if (addr >= 0x658 && addr < 0x670)
        return graph->surface_base[(addr - 0x658) >> 2];
    if (addr >= 0x670 && addr < 0x684)
        return graph->surface_pitch[(addr - 0x670) >> 2];
    if (addr >= 0x684 && addr < 0x69c)
        return graph->surface_limit[(addr - 0x684) >> 2];
    if (addr >= 0x900 && addr < 0xa00)
        return graph->color_pattern[(addr - 0x900) >> 2];
    switch (addr) {
        case 0x100: return graph->intr;
        case 0x104: return graph->status;
        case 0x108: return graph->source;
        case 0x140: return graph->intr_enable;
        case 0x434: return graph->clip_vertex[0];
        case 0x4b4: return graph->clip_vertex[1];
        case 0x508: return graph->vertex_valid;
        case 0x50c: return nv10 ? graph->solid_color : 0;
        case 0x53c: return graph->clip_min[0];
        case 0x540: return graph->clip_min[1];
        case 0x544: return graph->clip_max[0];
        case 0x548: return graph->clip_max[1];
        case 0x560: return graph->object_clip_min[0];
        case 0x564: return graph->object_clip_min[1];
        case 0x568: return graph->object_clip_max[0];
        case 0x56c: return graph->object_clip_max[1];
        case 0x600: return nv10 ? graph->mono_color0 : 0;
        case 0x604: return graph->rop;
        case 0x608: return nv10 ? graph->beta : 0;
        case 0x60c: return graph->beta4;
        case 0x69c: return graph->surface_swizzle[0];
        case 0x6a0: return graph->surface_swizzle[1];
        case 0x700: return nv10 && timer_is_enabled(&d->graph_event) ? NV10_PGRAPH_BUSY : 0;
        case 0x704: return graph->trap_addr;
        case 0x708: return graph->trap_data;
        case 0x70c: return nv10 ? 0 : graph->surface_type;
        case 0x710: return nv10 ? graph->surface_type : graph->context_valid;
        case 0x714: return nv10 ? graph->context_valid : graph->notify;
        case 0x718: return nv10 ? graph->notify : 0;
        case 0x720: return graph->access;
        case 0x724: return graph->surface_format;
        case 0x764: return nv10 ? graph->fifo_stage_method : 0;
        case 0x768: return nv10 ? graph->fifo_stage_data : 0;
        case 0x800: return graph->pattern_color[0];
        case 0x804: return graph->pattern_color[1];
        case 0x808: return graph->pattern_bitmap[0];
        case 0x80c: return graph->pattern_bitmap[1];
        case 0x810: return graph->pattern_config;
        case 0x814: return graph->chroma;
        case 0x830: return graph->context_format;
        case 0xe80: return nv10 ? nv10_graph_current_celsius(d)->raster.blend : 0;
        case 0xe84: return nv10 ? nv10_graph_current_celsius(d)->raster.blend_color : 0;
        case 0x1000: return copy->offset[0];
        case 0x1004: return copy->offset[1];
        case 0x1008: return copy->width;
        case 0x100c: return copy->rows | ((copy->format & 7) << 16) | ((copy->format & 0x700) << 12);
        case NV10_PGRAPH_CELSIUS_DMA: {
            if (!nv10)
                return 0;
            const nv10_celsius_t *state = nv10_graph_current_celsius(d);
            return state->vertex_dma | ((uint32_t) state->state_dma << 16);
        }
        case NV10_PGRAPH_PIPE_ADDRESS: return nv10 ? graph->pipe_address : 0;
        case NV10_PGRAPH_PIPE_DATA: {
            const uint32_t *word = nv10 ? nv10_graph_pipe_word(d) : NULL;
            return word ? *word : 0;
        }
        default: return 0;
    }
}

static void
nv4_graph_write(nv4_t *d, uint32_t addr, uint32_t value)
{
    nv4_graph_t *graph = &d->graph;
    const int nv10 = d->board->chipset >= 0x10;
    nv4_m2mf_t *copy = &graph->m2mf;
    if (addr == (nv10 ? 0x770 : 0x760)) {
        copy->pitch[0] = value & 0xffff;
        copy->pitch[1] = value >> 16;
        return;
    }
    const unsigned tile_offset = addr - NV10_PGRAPH_TILE_BASE;
    if (nv10 && tile_offset < NV10_TILE_COUNT * 16) {
        if (nv10_tile_write(graph->tile, tile_offset, value))
            nv10_update_graph_map(d);
        return;
    }
    uint32_t mask;
    uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context) {
        *context = value & mask;
        if (context == &graph->ctx_control || context == &graph->ctx_user)
            nv4_fifo_service(d);
        return;
    }
    if (nv10 && addr >= 0xe00 && addr < 0xe40) {
        uint32_t *reg = nv10_graph_texture_register(d, addr, &mask);
        *reg = value & mask;
        return;
    }
    if (nv10 && addr >= 0xe40 && addr < 0xe70) {
        gfx3d_register_combiner_t *combiner = &nv10_graph_current_celsius(d)->raster.combiner;
        uint32_t *reg = nv10_celsius_combiner_word(combiner, (addr - 0xe40) >> 2, &mask);
        *reg = value & mask;
        if (*reg)
            combiner->enabled = 1;
        return;
    }
    if (addr >= 0x640 && addr < 0x658) {
        graph->surface_offset[(addr - 0x640) >> 2] = value & d->board->surface_offset_mask;
        graph->vertex_valid |= 8;
        return;
    }
    if (addr >= 0x658 && addr < 0x670) {
        graph->surface_base[(addr - 0x658) >> 2] = value & d->board->surface_offset_mask;
        return;
    }
    if (addr >= 0x670 && addr < 0x684) {
        graph->surface_pitch[(addr - 0x670) >> 2] = value & (nv10 ? 0xfff0 : 0x1ff0);
        graph->vertex_valid |= 4;
        return;
    }
    if (addr >= 0x684 && addr < 0x69c) {
        graph->surface_limit[(addr - 0x684) >> 2] = (value & (d->board->surface_offset_mask | 0x80000000u)) | 0xf;
        return;
    }
    if (addr >= 0x900 && addr < 0xa00) {
        graph->color_pattern[(addr - 0x900) >> 2] = value & 0xffffff;
        return;
    }
    switch (addr) {
        case 0x100:
            graph->intr &= ~value;
            if (value & NV4_PGRAPH_NOTIFY) {
                graph->status = 0;
                graph->source = 0;
            }
            break;
        case 0x140: graph->intr_enable = value & (nv10 ? 0x01113711 : 0x00011311); break;
        case 0x434: graph->clip_vertex[0] = value; return;
        case 0x4b4: graph->clip_vertex[1] = value; return;
        case 0x508: graph->vertex_valid = value & 0xf07fffff; return;
        case 0x50c:
            if (nv10) {
                graph->solid_color = value;
                graph->vertex_valid |= 1u << 16;
            }
            return;
        case 0x53c: graph->clip_min[0] = value & 0xffff; return;
        case 0x540: graph->clip_min[1] = value & 0xffff; return;
        case 0x544: graph->clip_max[0] = value & 0x3ffff; return;
        case 0x548: graph->clip_max[1] = value & 0x3ffff; return;
        case 0x560: graph->object_clip_min[0] = value & 0xffff; return;
        case 0x564: graph->object_clip_min[1] = value & 0xffff; return;
        case 0x568: graph->object_clip_max[0] = value & 0x3ffff; return;
        case 0x56c: graph->object_clip_max[1] = value & 0x3ffff; return;
        case 0x600:
            if (nv10) {
                graph->mono_color0 = value;
                graph->vertex_valid |= 1u << 17;
            }
            return;
        case 0x604: graph->rop = value; return;
        case 0x608:
            // BETA_AND keeps the beta factor in bits 30:23; a negative factor stores 0.
            if (nv10)
                graph->beta = (value & 0x80000000u) ? 0 : value & 0x7f800000u;
            return;
        case 0x60c: graph->beta4 = value; return;
        case 0x69c: graph->surface_swizzle[0] = value & 0x0f0f0000; return;
        case 0x6a0: graph->surface_swizzle[1] = value & 0x0f0f0000; return;
        case 0x70c:
            if (!nv10)
                graph->surface_type = value & 3;
            return;
        case 0x710:
            if (nv10)
                graph->surface_type = value & (d->board->chipset >= 0x15 ? NV15_SURFACE_FLIP_MASK | 3 : 3);
            else
                graph->context_valid = value & 0x0f731f3f;
            return;
        case 0x714:
            if (nv10) {
                graph->context_valid = value & 0x0f731f3f;
                return;
            }
            graph->notify = value & 0x110101;
            break;
        case 0x718:
            if (!nv10)
                return;
            graph->notify = value & 0x73110101;
            break;
        case 0x71c:
            if (d->board->chipset < 0x15 || !(value & 3))
                return;
            if (value & 1)
                nv15_graph_flip_bump(graph, 8, 12);
            if (value & 2)
                nv15_graph_flip_bump(graph, 20, 24);
            break;
        case 0x720: graph->access = value & 1; break;
        case 0x724: graph->surface_format = value & 0xffffff; return;
        case 0x764:
            if (nv10)
                graph->fifo_stage_method = value & 0x3ff71ffc;
            return;
        case 0x768:
            if (nv10)
                graph->fifo_stage_data = value;
            return;
        case 0x800: graph->pattern_color[0] = value; return;
        case 0x804: graph->pattern_color[1] = value; return;
        case 0x808: graph->pattern_bitmap[0] = value; return;
        case 0x80c: graph->pattern_bitmap[1] = value; return;
        case 0x810: graph->pattern_config = value & 0x13; return;
        case 0x814: graph->chroma = value; return;
        case 0x830: graph->context_format = value & 0x3f3f3f3f; return;
        case 0xe80:
            if (nv10)
                nv10_graph_current_celsius(d)->raster.blend = value & (d->board->chipset >= 0x15 ? 0x1ffff : 0xfff);
            return;
        case 0xe84:
            if (nv10)
                nv10_graph_current_celsius(d)->raster.blend_color = value;
            return;
        case 0x1000: copy->offset[0] = value; return;
        case 0x1004: copy->offset[1] = value; return;
        case 0x1008: copy->width = value & 0x3fffff; return;
        case 0x100c:
            copy->rows = value & 0xffff;
            copy->format = ((value >> 16) & 7) | ((value >> 12) & 0x700);
            return;
        case NV10_PGRAPH_CELSIUS_DMA:
            if (nv10) {
                nv10_celsius_t *state = nv10_graph_current_celsius(d);
                state->vertex_dma = value & 0xffff;
                state->state_dma = value >> 16;
            }
            return;
        case NV10_PGRAPH_PIPE_ADDRESS:
            if (nv10)
                graph->pipe_address = value & ~3u;
            return;
        case NV10_PGRAPH_PIPE_DATA:
            if (nv10) {
                uint32_t *word = nv10_graph_pipe_word(d);
                if (word)
                    *word = value;
                if (graph->pipe_address < 0x40 && (graph->pipe_address & 4))
                    nv10_graph_celsius_vertex_layout(nv10_graph_current_celsius(d));
                graph->pipe_address += 4;
            }
            return;
        default: return;
    }
    nv4_fifo_service(d);
}

static double
nv4_pll_frequency(uint32_t coefficients)
{
    const unsigned m = coefficients & 0xff, n = (coefficients >> 8) & 0xff;
    const unsigned p = (coefficients >> 16) & 7;
    return m ? 13500000.0 * n / (m << p) : 0.0;
}

static void
nv10_graph_charge(nv4_t *d, uint64_t core_cycles, uint64_t bytes)
{
    if (d->board->chipset < 0x10 || !core_cycles)
        return;
    const double core = nv4_pll_frequency(d->pll[0]);
    const double memory = nv4_pll_frequency(d->pll[1]) * 16;
    if (!core || !memory)
        return;

    // The SDR profile transfers up to 16 bytes per memory clock.
    const double scanout = nv4_pll_frequency(d->pll[2]) * ((d->svga.bpp + 7) / 8);
    const double available = scanout < memory ? memory - scanout : memory;
    const double core_us = (double) core_cycles * 1000000.0 / core;
    const double memory_us = (double) bytes * 1000000.0 / available;
    // Each relative timer delay is a signed 32:32 count of guest CPU cycles.
    const uint64_t delay = (uint64_t) MIN(MAX(core_us, memory_us) * TIMER_USEC, (double) (1ull << 62)) + 1;
    if (timer_is_enabled(&d->graph_event))
        timer_advance_u64(&d->graph_event, delay);
    else
        timer_set_delay_u64(&d->graph_event, delay);
}

static void
nv10_graph_charge_raster(nv4_t *d, nv10_raster_work_t work)
{
    // NV10 has four pixel pipelines. Color, depth and texture traffic share SDRAM.
    nv10_graph_charge(d, (work.fragments + 3) / 4, work.bytes);
}

static double
nv4_ptimer_frequency(const nv4_t *d)
{
    if (!d->ptimer_div)
        return 0.0;
    return nv4_pll_frequency(d->pll[0]) * d->ptimer_mul / d->ptimer_div;
}

static uint32_t
nv4_ptimer_alarm_ticks(const nv4_t *d)
{
    // Matching the current tick schedules the next match after one low-word wrap.
    const uint32_t distance = (d->ptimer_alarm >> 5) - (uint32_t) d->ptimer_ticks;
    return ((distance - 1) & NV4_PTIMER_LOW_MASK) + 1;
}

static void
nv4_ptimer_update(nv4_t *d)
{
    const uint64_t now = tsc;
    if (now > d->ptimer_tsc) {
        const double elapsed = (double) (now - d->ptimer_tsc) / cpuclock;
        const double accumulated = d->ptimer_fraction + elapsed * nv4_ptimer_frequency(d);
        const uint64_t whole_ticks = (uint64_t) accumulated;
        if ((d->pmc_enable & NV4_PTIMER_ENABLE) && !d->ptimer_intr && whole_ticks >= nv4_ptimer_alarm_ticks(d)) {
            d->ptimer_intr = 1;
            nv4_update_irq(d);
        }
        d->ptimer_ticks = (d->ptimer_ticks + whole_ticks) & NV4_PTIMER_MASK;
        d->ptimer_fraction = accumulated - whole_ticks;
    }
    d->ptimer_tsc = now;
}

static void
nv4_ptimer_schedule(nv4_t *d)
{
    const double frequency = nv4_ptimer_frequency(d);
    if (!frequency || !(d->pmc_enable & NV4_PTIMER_ENABLE) || d->ptimer_intr) {
        timer_disable(&d->ptimer_event);
        return;
    }
    const double remaining_cycles = (nv4_ptimer_alarm_ticks(d) - d->ptimer_fraction) * cpuclock / frequency;
    // The timer queue accepts a signed 32-bit cycle delta.
    const uint64_t delay = remaining_cycles < 0x40000000u ? (uint64_t) remaining_cycles + 1 : 0x40000000u;
    timer_set_delay_u64(&d->ptimer_event, delay << 32);
}

static void
nv4_ptimer_fire(void *priv)
{
    nv4_t *d = priv;
    nv4_ptimer_update(d);
    nv4_ptimer_schedule(d);
}


static uint32_t
nv4_mmio_read_value(nv4_t *d, uint32_t addr)
{
    if (d->board->chipset >= 0x10) {
        switch (addr) {
            case NV10_CURSOR_OFFSET: return d->cursor_offset;
            case NV10_CURSOR_CONFIG: return d->cursor_config;
            case NV10_CURSOR_POSITION: return d->cursor_position;
        }
    }
    if (d->board->chipset >= 0x10 && addr >= 0x8000 && addr < 0x9000)
        return nv10_pvideo_read(&d->pvideo, addr);
    if (nv4_pbus_pci_mirror(d, addr)) {
        uint32_t data = 0;
        for (unsigned i = 0; i < 4; i++)
            data |= (uint32_t) nv4_pci_read(0, addr - NV4_PBUS_PCI_MIRROR + i, 1, d) << (i * 8);
        return data;
    }
    if (addr - NV4_PBUS_POST_BASE < NV4_PBUS_POST_COUNT * 4)
        return d->pbus_post[(addr - NV4_PBUS_POST_BASE) >> 2];
    if (addr >= 0x400000 && addr < 0x401010)
        return nv4_graph_read(d, addr - 0x400000);
    if (addr >= 0x2000 && addr < 0x4000)
        return nv4_fifo_read(d, addr);
    if (addr >= 0x800000 && addr < 0x800000 + ((d->fifo.channel_mask + 1) << 16)) {
        const nv4_fifo_t *fifo = &d->fifo;
        const unsigned channel = (addr - 0x800000) >> 16;
        const unsigned method = addr & 0x1fff;
        if (method == 0x10)
            return nv4_fifo_pio_free(d, channel);
        if (method == 0x44) {
            if (channel == (fifo->push1 & fifo->channel_mask) && (fifo->push1 & 0x100))
                return fifo->dma_get;
            return nv4_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 4);
        }
        if (method == 0x48 && d->board->chipset >= 0x10) {
            if (channel == (fifo->push1 & fifo->channel_mask) && (fifo->push1 & 0x100))
                return fifo->ref;
            return nv4_ramin_readl(d, nv4_ramfc_offset(fifo, channel) + 8);
        }
        return 0;
    }
    if (addr >= 0x680500 && addr < 0x680510)
        return d->pll[(addr - 0x680500) / 4];
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->board->chipset >= 0x10 && tile_offset < NV10_TILE_COUNT * 16)
        return nv10_tile_read(d->fb_tile, tile_offset);

    switch (addr) {
        case 0: return d->board->pmc_boot;
        case 0x0100: return nv4_pmc_intr(d);
        case 0x0140: return d->pmc_intr_enable;
        case 0x0200: return d->pmc_enable;
        case 0x9100: return d->ptimer_intr;
        case 0x9140: return d->ptimer_intr_enable;
        case 0x9200: return d->ptimer_div;
        case 0x9210: return d->ptimer_mul;
        case 0x9400:
            nv4_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks << 5);
        case 0x9410:
            nv4_ptimer_update(d);
            return (uint32_t) (d->ptimer_ticks >> 27);
        case 0x9420: return d->ptimer_alarm;
        case 0x100000: return d->board->pfb_boot;
        case 0x100200: return d->fb_config[0];
        case 0x100204: return d->fb_config[1];
        case 0x10020c: return d->board->chipset >= 0x10 ? d->board->vram_size : 0;
        case NV10_PFB_REFCTRL: return d->fb_refctrl;
        case 0x101000: return d->strap;
        case 0x600100: return d->pcrtc_intr;
        case 0x600140: return d->pcrtc_intr_enable;
        case 0x600800: return d->pcrtc_start;
        case 0x600804: return d->pcrtc_config;
        case 0x600808: {
            const int line = d->svga.vc;
            const int blank = line >= d->svga.vblankstart && line < d->svga.vblankend;
            return (line & 0x7ff) | (blank ? 0x10000 : 0);
        }
        case NV10_PRAMDAC_GENERAL: return d->ramdac_general;
        case NV10_PRAMDAC_FP_TG_CONTROL: return d->fp_tg_control;
        case NV10_PRAMDAC_FP_DEBUG_0: return d->fp_debug_0;
        default: return 0;
    }
}

static void
nv4_scanout_latch(nv4_t *d)
{
    svga_t *svga = &d->svga;
    if (d->pcrtc_config)
        svga->memaddr_latch = d->pcrtc_start >> 2;
    else
        svga->memaddr_latch = ((svga->crtc[0xc] << 8) | svga->crtc[0xd]) + ((svga->crtc[8] & 0x60) >> 5);
    svga->fullchange = svga->monitor->mon_changeframecount;
}

static void
nv4_mmio_write(nv4_t *d, uint32_t addr, uint32_t value)
{
    if (d->board->chipset >= 0x10) {
        switch (addr) {
            case NV10_CURSOR_OFFSET:
                d->cursor_offset = value & d->svga.vram_mask & ~1u;
                nv10_cursor_update(d);
                return;
            case NV10_CURSOR_CONFIG:
                d->cursor_config = value;
                nv10_cursor_update(d);
                return;
            case NV10_CURSOR_POSITION:
                d->cursor_position = value & 0x0fff0fff;
                nv10_cursor_update(d);
                return;
        }
    }
    if (d->board->chipset >= 0x10 && addr >= 0x8000 && addr < 0x9000) {
        nv10_pvideo_write(d, addr, value);
        return;
    }
    if (nv4_pbus_pci_mirror(d, addr)) {
        for (unsigned i = 0; i < 4; i++)
            nv4_pci_write(0, addr - NV4_PBUS_PCI_MIRROR + i, 1, value >> (i * 8), d);
        return;
    }
    if (addr - NV4_PBUS_POST_BASE < NV4_PBUS_POST_COUNT * 4) {
        d->pbus_post[(addr - NV4_PBUS_POST_BASE) >> 2] = value;
        return;
    }
    if (addr >= NV4_PRAMIN_BASE && addr < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE) {
        nv4_vram_writel(d, nv4_ramin_address(d, addr - NV4_PRAMIN_BASE), value);
        return;
    }
    if (addr >= 0x400000 && addr < 0x401010) {
        nv4_graph_write(d, addr - 0x400000, value);
        return;
    }
    if (addr >= 0x2000 && addr < 0x4000) {
        nv4_fifo_write(d, addr, value);
        return;
    }
    if (addr >= 0x800000 && addr < 0x800000 + ((d->fifo.channel_mask + 1) << 16)) {
        nv4_fifo_t *fifo = &d->fifo;
        const unsigned channel = (addr - 0x800000) >> 16;
        if (!(fifo->channel_mode & (1u << channel))) {
            nv4_fifo_pio_write(d, channel, addr & 0xfffc, value);
        } else if ((addr & 0x1fff) == 0x40) {
            fifo->pending |= 1u << channel;
            if (channel == (fifo->push1 & fifo->channel_mask) && (fifo->push1 & 0x100))
                fifo->dma_put = value & ~3u;
            else
                nv4_ramfc_writel(d, nv4_ramfc_offset(fifo, channel), value & ~3u);
            /* A posted PUT becomes visible to the DMA pusher at its next service event. */
            if (!timer_is_enabled(&fifo->dma_timer))
                timer_set_delay_u64(&fifo->dma_timer, NV4_PFIFO_DMA_POST_DELAY);
        }
        return;
    }
    if (addr >= 0x680500 && addr < 0x680510) {
        if (addr == 0x680500)
            nv4_ptimer_update(d);
        d->pll[(addr - 0x680500) / 4] = value;
        if (addr == 0x680500)
            nv4_ptimer_schedule(d);
        svga_recalctimings(&d->svga);
        return;
    }
    const unsigned tile_offset = addr - NV10_PFB_TILE_BASE;
    if (d->board->chipset >= 0x10 && tile_offset < NV10_TILE_COUNT * 16) {
        if (nv10_tile_write(d->fb_tile, tile_offset, value))
            nv10_update_fb_map(d);
        return;
    }
    switch (addr) {
        case 0x0140:
            d->pmc_intr_enable = value & 3;
            nv4_update_irq(d);
            break;
        case 0x0200: {
            nv4_ptimer_update(d);
            const uint32_t disabled = d->pmc_enable & ~value;
            d->pmc_enable = value;
            nv4_ptimer_schedule(d);
            if (d->board->chipset >= 0x10) {
                if (disabled & NV4_PFIFO_ENABLE)
                    nv4_fifo_reset(&d->fifo);
                if (disabled & NV10_PVIDEO_ENABLE)
                    nv10_pvideo_reset(d);
                if (disabled & NV4_PGRAPH_ENABLE) {
                    timer_disable(&d->graph_event);
                    memset(&d->graph, 0, sizeof(d->graph));
                    d->graph_map.active = 0;
                    d->trace_method_blocked = 0;
                }
            }
            nv4_fifo_service(d);
            break;
        }
        case 0x9100:
            nv4_ptimer_update(d);
            d->ptimer_intr &= ~value;
            nv4_ptimer_schedule(d);
            nv4_update_irq(d);
            break;
        case 0x9140:
            d->ptimer_intr_enable = value & 1;
            nv4_update_irq(d);
            break;
        case 0x9200:
            nv4_ptimer_update(d);
            d->ptimer_div = value & 0xffff;
            nv4_ptimer_schedule(d);
            break;
        case 0x9210:
            nv4_ptimer_update(d);
            d->ptimer_mul = value & 0xffff;
            nv4_ptimer_schedule(d);
            break;
        case 0x9400:
            nv4_ptimer_update(d);
            d->ptimer_ticks = (d->ptimer_ticks & ~(uint64_t) NV4_PTIMER_LOW_MASK) | (value >> 5);
            nv4_ptimer_schedule(d);
            break;
        case 0x9410:
            nv4_ptimer_update(d);
            d->ptimer_ticks = (d->ptimer_ticks & NV4_PTIMER_LOW_MASK) | (((uint64_t) value << 27) & NV4_PTIMER_MASK);
            nv4_ptimer_schedule(d);
            break;
        case 0x9420:
            nv4_ptimer_update(d);
            d->ptimer_alarm = value & ~31u;
            nv4_ptimer_schedule(d);
            break;
        case 0x100200:
            if (d->fb_config[0] != value) {
                d->fb_config[0] = value;
                if (d->board->chipset >= 0x10) {
                    nv10_update_fb_map(d);
                    nv10_update_graph_map(d);
                }
            }
            break;
        case 0x100204: d->fb_config[1] = value; break;
        case NV10_PFB_REFCTRL:
            if (d->board->chipset >= 0x10)
                d->fb_refctrl = value & NV10_PFB_AUTO_REFRESH;
            break;
        case 0x101000: d->strap = value; break;
        case 0x600100:
            d->pcrtc_intr &= ~value;
            nv4_update_irq(d);
            break;
        case 0x600140:
            d->pcrtc_intr_enable = value & 1;
            nv4_update_irq(d);
            break;
        case 0x600800:
            d->pcrtc_start = value & d->svga.vram_mask & ~3u;
            if (d->pcrtc_config)
                nv4_scanout_latch(d);
            nv_trace_checkpoint(d->inputs);
            break;
        case 0x600804:
            // Celsius moves the HSYNC start-address selection from bit 2 to bit 1.
            d->pcrtc_config = value & (d->board->chipset >= 0x10 ? 3u : 5u);
            d->svga.display_start_at_frame = d->board->chipset >= 0x10 && (d->pcrtc_config & 2);
            nv4_scanout_latch(d);
            break;
        case NV10_PRAMDAC_GENERAL:
            if (d->board->chipset >= 0x10) {
                d->ramdac_general = value & 0x201f1130u;
                svga_set_ramdac_type(&d->svga, (value & NV10_PRAMDAC_DAC_8BIT) ? RAMDAC_8BIT : RAMDAC_6BIT);
                svga_recalctimings(&d->svga);
            }
            break;
        case NV10_PRAMDAC_FP_TG_CONTROL:
            if (d->board->chipset >= 0x10)
                d->fp_tg_control = value & NV10_PRAMDAC_FP_TG_CONTROL_MASK;
            break;
        case NV10_PRAMDAC_FP_DEBUG_0:
            if (d->board->chipset >= 0x10)
                d->fp_debug_0 = value & NV10_PRAMDAC_FP_DEBUG_0_MASK;
            break;
        default: break;
    }
}

static uint16_t
nv4_vga_alias(uint32_t addr)
{
    if ((addr >= 0x6013b0 && addr <= 0x6013df) ||
        (addr >= 0x0c03c0 && addr <= 0x0c03cf) ||
        (addr >= 0x6813c6 && addr <= 0x6813c9))
        return addr & 0xfff;
    return 0;
}

static uint32_t
nv4_mmio_read(nv4_t *d, uint32_t addr, unsigned size)
{
    const uint32_t aligned = addr & ~3u;
    const uint32_t value = nv4_mmio_read_value(d, aligned);
    if (d->board->chipset >= 0x10 && aligned == 0x400000 + NV10_PGRAPH_PIPE_DATA &&
        (addr & 3) + size == 4)
        d->graph.pipe_address += 4;
    if (d->trace && !(addr & 3) && d->trace_reads < 256) {
        pclog("NV4 REG READ %08x %08x\n", addr, value);
        d->trace_reads++;
    }
    return value;
}

static uint8_t
nv4_read_register(nv4_t *d, uint32_t addr)
{
    if (addr >= 0x300000 && addr < 0x300000 + d->board->rom_size)
        return d->rom.rom[addr - 0x300000];
    if (addr >= NV4_PRAMIN_BASE && addr < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE)
        return d->svga.vram[nv4_ramin_address(d, addr - NV4_PRAMIN_BASE)];
    const uint16_t port = nv4_vga_alias(addr);
    if (port)
        return nv4_in(port, d);
    return nv4_mmio_read(d, addr, 1) >> ((addr & 3) * 8);
}

static void
nv10_gpu_sync_scanout(svga_t *s)
{
    nv4_t *d = s->priv;
    const int matching_map = d->fb_map.active == d->graph_map.active &&
                             (!d->fb_map.active || (s->remap_scanout && !s->force_old_addr &&
                              !memcmp(d->fb_tile, d->graph.tile, sizeof(d->fb_tile))));
    if (s->bpp < 15 || !matching_map || s->rowoffset <= 0 || s->dispend <= 0 || s->hdisp <= 0 ||
        s->interlace || !(s->crtc[0x28] & 3) || (s->split > 0 && s->split < s->dispend) ||
        s->overlay.ena || d->pvideo.pending || s->hwcursor.ena || s->dac_hwcursor.ena ||
        (s->adv_flags & FLAG_NO_SHIFT3) || s->hblank_sub || s->scrollcache ||
        (s->remap_required && !s->remap_scanout && !s->force_old_addr)) {
        nv10_raster_gpu_flush(d->raster_gpu);
        return;
    }

    // The packed SVGA renderer can read one group past the last visible pixel.
    const unsigned pitch = s->rowoffset << 3;
    const uint64_t extent = (uint64_t) (s->dispend - 1) * pitch + (s->hdisp + 8) * ((s->bpp + 7) / 8);
    const uint64_t start = (uint64_t) s->memaddr_latch << 2;
    if (start + extent > (uint64_t) s->vram_display_mask + 1) {
        nv10_raster_gpu_flush(d->raster_gpu);
        return;
    }
    nv10_raster_gpu_synchronize(d->raster_gpu, start, extent);
}

static void
nv4_vblank(svga_t *s)
{
    nv4_t *d = s->priv;
    if (d->board->chipset >= 0x10)
        nv10_pvideo_latch(d);
    if (s->remap_scanout)
        s->fullchange = s->monitor->mon_changeframecount;
    if ((d->pmc_enable & NV4_PCRTC_ENABLE) && !d->pcrtc_intr) {
        d->pcrtc_intr = 1;
        nv4_update_irq(d);
    }
}

static uint32_t
nv10_scanout_address(svga_t *s, uint32_t address)
{
    return nv4_aperture_address(s->priv, address);
}

static void
nv4_recalc(svga_t *s)
{
    nv4_t *d = s->priv;
    if (d->pcrtc_config)
        nv4_scanout_latch(d);
    const unsigned bank_shift = s->chain4 ? 15 : 13;
    s->read_bank = (uint32_t) s->crtc[0x1e] << bank_shift;
    s->write_bank = (uint32_t) s->crtc[0x1d] << bank_shift;
    const unsigned pixel_format = s->crtc[0x28] & 3;
    s->remap_scanout = pixel_format && d->fb_map.active ? nv10_scanout_address : NULL;
    if (pixel_format) {
        const int rgb555 = d->board->chipset >= 0x10 && !(d->ramdac_general & NV10_PRAMDAC_RGB565);
        s->lowres = 0;
        s->bpp = pixel_format == 1 ? 8 : pixel_format == 2 ? (rgb555 ? 15 : 16) : 32;
        s->render = pixel_format == 1 ? svga_render_8bpp_highres :
                    pixel_format == 2 ? (rgb555 ? svga_render_15bpp_highres : svga_render_16bpp_highres) :
                    svga_render_32bpp_highres;
        s->rowoffset |= (s->crtc[0x19] & 0xe0) << 3;
    }
    const double frequency = nv4_pll_frequency(d->pll[2]);
    if ((s->miscout & 8) && frequency > 0.0)
        s->clock = cpuclock * (double) (1ULL << 32) / frequency;
}

static uint8_t
nv4_in(uint16_t port, void *priv)
{
    nv4_t *d = priv;
    svga_t *s = &d->svga;
    if (port >= 0x3d0 && port <= 0x3d3) {
        const unsigned window = s->crtc[0x38] & 0xf;
        const unsigned lane = port & 3;
        if (window == 1)
            return 0x2b16d065u >> (lane * 8);
        if (window == 3)
            return d->rma_address >> (lane * 8);
        if (window == 5) {
            const uint32_t address = (d->rma_address & ~3u) + lane;
            const uint8_t value = address < NV4_APERTURE_SIZE ? nv4_read_register(d, address) :
                                  s->vram[nv4_aperture_address(d, address - NV4_APERTURE_SIZE)];
            if (d->trace_bus)
                always_log("NV MMIO R RMA off=%08x size=1 value=%02x\n", address, value);
            return value;
        }
        return 0;
    }
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return 0xff;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3d4)
        return s->crtcreg;
    if (port == 0x3d5) {
        void *ddc_gpio = s->crtcreg == 0x3e ? d->ddc_gpio : s->crtcreg == 0x36 ? d->secondary_ddc_gpio : NULL;
        if (ddc_gpio)
            return (i2c_gpio_get_scl(ddc_gpio) << 2) | (i2c_gpio_get_sda(ddc_gpio) << 3);
        return s->crtcreg >= 0x19 ? s->crtc[s->crtcreg] : svga_crtc_read(s);
    }
    return svga_in(port, s);
}

static void
nv4_out(uint16_t port, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    svga_t *s = &d->svga;
    if (port >= 0x3d0 && port <= 0x3d3) {
        const unsigned window = s->crtc[0x38] & 0xf;
        const unsigned lane = port & 3;
        const unsigned shift = lane * 8;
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
                    nv4_mmio_write(d, address, d->rma_data);
                else
                    nv4_vram_writel(d, nv4_aperture_address(d, address - NV4_APERTURE_SIZE), d->rma_data);
            }
        }
        return;
    }
    if ((port & 0xfff0) == 0x3b0 || (port & 0xfff0) == 0x3d0) {
        if (((port & 0xfff0) == 0x3d0) != !!(s->miscout & 1))
            return;
        if (!(s->miscout & 1))
            port ^= 0x60;
    }
    if (port == 0x3d4)
        s->crtcreg = value;
    else if (port == 0x3d5) {
        if (s->crtcreg < 0x19) {
            svga_crtc_write(s, value);
            if ((s->crtcreg == 0x0c || s->crtcreg == 0x0d) && d->pcrtc_config)
                nv4_scanout_latch(d);
        } else {
            s->crtc[s->crtcreg] = value;
            if (d->board->chipset >= 0x10 && s->crtcreg == 0x31) {
                nv10_cursor_update(d);
                return;
            }
            void *ddc_gpio = s->crtcreg == 0x3f ? d->ddc_gpio : s->crtcreg == 0x37 ? d->secondary_ddc_gpio : NULL;
            if (ddc_gpio)
                i2c_gpio_set(ddc_gpio, !!(value & 0x20), !!(value & 0x10));
            else if (s->crtcreg != 0x38 && s->crtcreg != 0x3e)
                svga_recalctimings(s);
        }
    } else
        svga_out(port, value, s);
}

static uint8_t
nv4_bar0_readb(uint32_t addr, void *priv)
{
    nv4_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    const uint8_t value = nv4_read_register(d, offset);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, 1, value);
    return value;
}

static uint32_t
nv4_bar0_readl(uint32_t addr, void *priv)
{
    nv4_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    // The byte-addressed mirrors and unaligned accesses retain lane semantics.
    uint32_t value = 0;
    if ((offset & 3) || offset - 0x300000u < d->board->rom_size ||
        offset - NV4_PRAMIN_BASE < NV4_PRAMIN_SIZE || nv4_vga_alias(offset) || nv4_vga_alias(offset + 3)) {
        for (unsigned i = 0; i < 4; i++)
            value |= (uint32_t) nv4_read_register(d, offset + i) << (8 * i);
    } else
        value = nv4_mmio_read(d, offset, 4);
    if (d->trace_bus)
        always_log("NV MMIO R BAR0 off=%08x size=4 value=%08x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 0, offset, 4, value);
    return value;
}

static void
nv4_bar0_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=1 value=%02x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 1, value);
    if (offset >= NV4_PRAMIN_BASE && offset < NV4_PRAMIN_BASE + NV4_PRAMIN_SIZE) {
        nv4_vram_writeb(d, nv4_ramin_address(d, offset - NV4_PRAMIN_BASE), value);
        return;
    }
    const uint16_t port = nv4_vga_alias(offset);
    if (port)
        nv4_out(port, value, d);
}

static void
nv4_bar0_writel(uint32_t addr, uint32_t value, void *priv)
{
    nv4_t *d = priv;
    const uint32_t offset = addr - d->bar[0];
    if (d->trace)
        pclog("NV4 BAR0 WRITE %08x %08x\n", offset, value);
    if (d->trace_bus)
        always_log("NV MMIO W BAR0 off=%08x size=4 value=%08x\n", offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR0, 1, offset, 4, value);
    nv4_mmio_write(d, offset, value);
}

static uint8_t
nv4_bar1_readb(uint32_t addr, void *priv)
{
    nv4_t *d = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    const uint32_t offset = nv4_aperture_address(d, bar_offset);
    nv10_raster_gpu_flush_read(d->raster_gpu, offset, 1);
    const uint8_t value = d->svga.vram[offset];
    if (d->trace_bus)
        always_log("NV MMIO R BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 0, bar_offset, 1, value);
    return value;
}

static void
nv4_bar1_writeb(uint32_t addr, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    const uint32_t bar_offset = addr - d->bar[1];
    const uint32_t offset = nv4_aperture_address(d, bar_offset);
    if (d->trace_bus)
        always_log("NV MMIO W BAR1 off=%08x size=1 value=%02x\n", bar_offset, value);
    nv_trace_access(d->inputs, NV_TRACE_BAR1, 1, bar_offset, 1, value);
    nv10_raster_gpu_flush_read(d->raster_gpu, offset, 1);
    nv4_vram_writeb(d, offset, value);
    if (d->raster_gpu_defer)
        nv10_raster_gpu_memory_changed(d->raster_gpu, d->svga.vram_mask + 1);
}

/* Every host-side input recorded with NV_TRACE_RECORD enters through these. */
enum {
    NV4_EVENT_DMA,
    NV4_EVENT_PTIMER,
    NV4_EVENT_GRAPH,
    NV4_EVENT_VBLANK
};

static uint8_t
nv4_port_in(uint16_t port, void *priv)
{
    nv4_t *d = priv;
    const uint8_t value = nv4_in(port, d);
    nv_trace_access(d->inputs, NV_TRACE_PORT, 0, port, 1, value);
    return value;
}

static void
nv4_port_out(uint16_t port, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    nv_trace_access(d->inputs, NV_TRACE_PORT, 1, port, 1, value);
    nv4_out(port, value, d);
}

static uint8_t
nv4_config_read(int func, int addr, int len, void *priv)
{
    nv4_t *d = priv;
    const uint8_t value = nv4_pci_read(func, addr, len, d);
    nv_trace_access(d->inputs, NV_TRACE_PCI, 0, ((uint32_t) func << 8) | addr, 1, value);
    return value;
}

static void
nv4_config_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    nv_trace_access(d->inputs, NV_TRACE_PCI, 1, ((uint32_t) func << 8) | addr, 1, value);
    nv4_pci_write(func, addr, len, value, d);
}

static uint8_t
nv4_vga_readb(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint8_t value = s->read(addr, s);
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 1, value);
    return value;
}

static uint16_t
nv4_vga_readw(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint16_t value = s->readw(addr, s);
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 2, value);
    return value;
}

static uint32_t
nv4_vga_readl(uint32_t addr, void *priv)
{
    svga_t *s = priv;
    const uint32_t value = s->readl(addr, s);
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 0, addr, 4, value);
    return value;
}

static void
nv4_vga_writeb(uint32_t addr, uint8_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 1, value);
    s->write(addr, value, s);
}

static void
nv4_vga_writew(uint32_t addr, uint16_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 2, value);
    s->writew(addr, value, s);
}

static void
nv4_vga_writel(uint32_t addr, uint32_t value, void *priv)
{
    svga_t *s = priv;
    nv_trace_access(((nv4_t *) s->priv)->inputs, NV_TRACE_VGA, 1, addr, 4, value);
    s->writel(addr, value, s);
}

static void
nv4_dma_timer(void *priv)
{
    nv4_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_DMA);
    nv4_fifo_dma_start(d);
}

static void
nv4_ptimer_timer(void *priv)
{
    nv4_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_PTIMER);
    nv4_ptimer_fire(d);
}

static void
nv4_graph_timer(void *priv)
{
    nv4_t *d = priv;
    nv_trace_event(d->inputs, NV4_EVENT_GRAPH);
    nv4_graph_finish_work(d);
}

static void
nv4_vblank_event(svga_t *s)
{
    nv_trace_event(((nv4_t *) s->priv)->inputs, NV4_EVENT_VBLANK);
    nv4_vblank(s);
}

/* Replay side: inputs go to the same handlers the recording saw. */
static uint32_t
nv4_replay_read(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size)
{
    nv4_t *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0: return size == 4 ? nv4_bar0_readl(d->bar[0] + addr, d) : nv4_bar0_readb(d->bar[0] + addr, d);
        case NV_TRACE_BAR1: return nv4_bar1_readb(d->bar[1] + addr, d);
        case NV_TRACE_PORT: return nv4_in(addr, d);
        case NV_TRACE_PCI: return nv4_pci_read(addr >> 8, addr & 0xff, 1, d);
        case NV_TRACE_VGA: return size == 4 ? s->readl(addr, s) : size == 2 ? s->readw(addr, s) : s->read(addr, s);
    }
    return 0;
}

static void
nv4_replay_write(void *priv, nv_trace_space_t space, uint32_t addr, unsigned size, uint32_t value)
{
    nv4_t *d = priv;
    svga_t *s = &d->svga;
    switch (space) {
        case NV_TRACE_BAR0:
            if (size == 4)
                nv4_bar0_writel(d->bar[0] + addr, value, d);
            else
                nv4_bar0_writeb(d->bar[0] + addr, value, d);
            break;
        case NV_TRACE_BAR1: nv4_bar1_writeb(d->bar[1] + addr, value, d); break;
        case NV_TRACE_PORT: nv4_out(addr, value, d); break;
        case NV_TRACE_PCI: nv4_pci_write(addr >> 8, addr & 0xff, 1, value, d); break;
        case NV_TRACE_VGA:
            if (size == 4)
                s->writel(addr, value, s);
            else if (size == 2)
                s->writew(addr, value, s);
            else
                s->write(addr, value, s);
            break;
    }
}

/* Runs a handler as the timer queue does: the timer is idle while it runs. */
static void
nv4_replay_event(void *priv, unsigned id)
{
    nv4_t *d = priv;
    switch (id) {
        case NV4_EVENT_DMA:
            timer_disable(&d->fifo.dma_timer);
            nv4_fifo_dma_start(d);
            break;
        case NV4_EVENT_PTIMER:
            timer_disable(&d->ptimer_event);
            nv4_ptimer_fire(d);
            break;
        case NV4_EVENT_GRAPH:
            timer_disable(&d->graph_event);
            nv4_graph_finish_work(d);
            break;
        case NV4_EVENT_VBLANK: nv4_vblank(&d->svga); break;
    }
}

static void
nv4_replay_flush(void *priv)
{
    nv10_graph_flush_raster(priv);
}

static void
nv4_update_mappings(nv4_t *d)
{
    const int powered = !d->pci[NV10_PCI_PM_CONTROL];
    const int memory = powered && (d->pci[4] & PCI_COMMAND_MEM);
    if (memory)
        mem_mapping_enable(&d->svga.mapping);
    else
        mem_mapping_disable(&d->svga.mapping);
    mem_mapping_t *maps[] = { &d->mmio, &d->linear };
    const uint32_t sizes[] = { NV4_APERTURE_SIZE, d->board->bar1_size };
    for (unsigned i = 0; i < 2; i++) {
        if (memory && d->bar[i])
            mem_mapping_set_addr(maps[i], d->bar[i], sizes[i]);
        else
            mem_mapping_disable(maps[i]);
    }

    const uint32_t rom_base = ((uint32_t) d->pci[0x33] << 24) |
                              ((uint32_t) d->pci[0x32] << 16) |
                              ((uint32_t) d->pci[0x31] << 8);
    if (memory && (d->pci[0x30] & 1) && rom_base)
        mem_mapping_set_addr(&d->rom.mapping, rom_base, d->board->rom_size);
    else
        mem_mapping_disable(&d->rom.mapping);

    io_removehandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
    if (powered && (d->pci[4] & PCI_COMMAND_IO))
        io_sethandler(0x3b0, 0x30, nv4_port_in, NULL, NULL, nv4_port_out, NULL, NULL, d);
}

static void
nv4_pci_write(int func, int addr, int len, uint8_t value, void *priv)
{
    nv4_t *d = priv;
    if (func)
        return;
    if (d->board->chipset >= 0x10 && addr >= NV10_PCI_AGP_COMMAND && addr < NV10_PCI_AGP_COMMAND + 4) {
        static const uint8_t mask[] = { 0x17, 1, 0, 0xff };
        d->pci[addr] = value & mask[addr - NV10_PCI_AGP_COMMAND];
        return;
    }
    switch (addr) {
        case 0x04: value &= 0x07; break;
        case 0x13: d->bar[0] = (uint32_t) value << 24; break;
        case 0x17:
            value &= (uint8_t) (~(d->board->bar1_size - 1u) >> 24);
            d->bar[1] = (uint32_t) value << 24;
            break;
        case 0x30: value &= 1; break;
        case 0x31: value &= (uint8_t) (~(d->board->rom_size - 1u) >> 8); break;
        case NV4_PCI_ROM_SHADOW: value &= 1; break;
        case NV10_PCI_PM_CONTROL:
            if (d->board->chipset < 0x10 || ((value & 3) != 0 && (value & 3) != 3))
                return;
            value &= 3;
            break;
        case 0x0c:
        case 0x0d:
        case 0x32:
        case 0x33:
        case 0x3c:
            break;
        default: return;
    }
    d->pci[addr] = value;
    nv4_update_mappings(d);
}

static void *
nv4_init(const device_t *info)
{
    nv4_t *d = calloc(1, sizeof(*d));
    const nv4_board_t *board = &nv4_boards[info->local];
    if (!d)
        return NULL;
    d->board = board;
    if (board->chipset >= 0x10) {
        const unsigned blocks = board->vram_size / NV10_TILE_BLOCK;
        d->fb_map.blocks = malloc(2 * blocks * sizeof(*d->fb_map.blocks));
        if (!d->fb_map.blocks) {
            free(d);
            return NULL;
        }
        d->graph_map.blocks = d->fb_map.blocks + blocks;
    }
    d->fifo.channel_mask = board->chipset >= 0x10 ? 31 : 15;
    if (board->chipset >= 0x10)
        d->fifo.dma_ctl = NV4_PFIFO_DMA_CTL_VALID;
    if (rom_init(&d->rom, board->rom, 0xc0000, board->rom_size, board->rom_size - 1, 0,
                 MEM_MAPPING_EXTERNAL) < 0) {
        free(d->fb_map.blocks);
        free(d);
        return NULL;
    }

    const char *trace = getenv("NV4_TRACE");
    d->trace_errors = trace != NULL;
    d->trace = trace && strcmp(trace, "errors");
    d->trace_bus = getenv("BOX_VIDEO_TRACE") != NULL;
    d->ptimer_tsc = tsc;
    d->pci[0x00] = 0xde;
    d->pci[0x01] = 0x10;
    d->pci[0x02] = board->pci_device & 0xff;
    d->pci[0x03] = board->pci_device >> 8;
    d->pci[0x04] = PCI_COMMAND_IO | PCI_COMMAND_MEM;
    d->pci[0x08] = board->pci_revision;
    d->pci[0x0b] = 3;
    d->pci[0x14] = 8;
    for (unsigned i = 0; i < 4; i++)
        d->pci[0x2c + i] = d->rom.rom[0x54 + i];
    d->pci[0x30] = 1;
    d->pci[0x32] = 0x0c;
    d->pci[0x3d] = PCI_INTA;
    if (board->chipset >= 0x10) {
        d->pci[0x06] = 0xb0;
        d->pci[0x07] = 0x02;
        d->pci[0x34] = NV10_PCI_PM_CAP;
        d->pci[NV10_PCI_PM_CAP] = 0x01;
        d->pci[NV10_PCI_PM_CAP + 1] = NV10_PCI_AGP_CAP;
        d->pci[NV10_PCI_PM_CAP + 2] = 0x01;
        d->pci[NV10_PCI_AGP_CAP] = 0x02;
        d->pci[NV10_PCI_AGP_CAP + 2] = 0x20;
        d->pci[NV10_PCI_AGP_CAP + 4] = 0x17;
        d->pci[NV10_PCI_AGP_CAP + 7] = 0x1f;
    }

    d->ddc_gpio = i2c_gpio_init("ddc_nv4");
    d->ddc = ddc_init(i2c_gpio_get_bus(d->ddc_gpio));
    if (board->secondary_ddc)
        d->secondary_ddc_gpio = i2c_gpio_init("ddc_nv5_secondary");
    svga_init(info, &d->svga, d, board->vram_size, nv4_recalc, nv4_port_in, nv4_port_out,
              board->chipset >= 0x10 ? nv10_cursor_draw : NULL,
              board->chipset >= 0x10 ? nv10_pvideo_draw : NULL);
    const nv_trace_device_t inputs = {
        .priv      = d,
        .board     = ((uint32_t) board->chipset << 16) | board->pci_device,
        .read      = nv4_replay_read,
        .write     = nv4_replay_write,
        .event     = nv4_replay_event,
        .flush     = nv4_replay_flush,
        .vram      = d->svga.vram,
        .vram_size = d->svga.vram_mask + 1
    };
    d->inputs = nv_trace_open(&inputs);
    if (d->inputs)
        mem_mapping_set_handler(&d->svga.mapping, nv4_vga_readb, nv4_vga_readw, nv4_vga_readl, nv4_vga_writeb,
                                nv4_vga_writew, nv4_vga_writel);
    if (board->chipset >= 0x10) {
        nv10_pvideo_reset(d);
        const int sdl3 = board->chipset >= 0x15;
        const char *backend = getenv("NV15_GFX3D");
        /* Recordings and replays draw in software, which is deterministic. */
        if (!d->inputs && (sdl3 ? !backend || strcmp(backend, "software") : getenv("NV10_OPENGL") != NULL)) {
            d->raster_gpu = nv10_raster_gpu_create(sdl3);
            d->raster_gpu_defer = d->raster_gpu && (sdl3 || getenv("NV10_OPENGL_DEFER"));
            if (d->raster_gpu_defer)
                d->svga.display_start_latched = nv10_gpu_sync_scanout;
        }
    }
    d->svga.vblank_start = nv4_vblank_event;
    timer_add(&d->fifo.dma_timer, nv4_dma_timer, d, 0);
    timer_add(&d->ptimer_event, nv4_ptimer_timer, d, 0);
    timer_add(&d->graph_event, nv4_graph_timer, d, 0);
    video_inform(VIDEO_FLAG_TYPE_SPECIAL, &nv4_timings);
    mem_mapping_add(&d->mmio, 0, 0, nv4_bar0_readb, NULL, nv4_bar0_readl, nv4_bar0_writeb, NULL, nv4_bar0_writel,
                    NULL, MEM_MAPPING_EXTERNAL, d);
    mem_mapping_add(&d->linear, 0, 0, nv4_bar1_readb, NULL, NULL, nv4_bar1_writeb, NULL, NULL,
                    NULL, MEM_MAPPING_EXTERNAL, d);
    pci_add_card(PCI_ADD_AGP, nv4_config_read, nv4_config_write, d, &d->slot);
    nv4_update_mappings(d);
    if (nv_trace_replaying(d->inputs))
        exit(nv_trace_replay(d->inputs) ? EXIT_FAILURE : EXIT_SUCCESS);
    return d;
}

static void
nv4_close(void *priv)
{
    nv4_t *d = priv;
    nv_trace_close(d->inputs);
    pci_clear_irq(d->slot, PCI_INTA, &d->irq);
    timer_disable(&d->fifo.dma_timer);
    timer_disable(&d->ptimer_event);
    timer_disable(&d->graph_event);
    ddc_close(d->ddc);
    if (d->secondary_ddc_gpio)
        i2c_gpio_close(d->secondary_ddc_gpio);
    i2c_gpio_close(d->ddc_gpio);
    nv10_raster_batch_destroy(d->raster_batch);
    nv10_raster_gpu_destroy(d->raster_gpu);
    svga_close(&d->svga);
    free(d->rom.rom);
    free(d->fb_map.blocks);
    free(d);
}

static int
nv4_available(void)
{
    return rom_present(NV4_ROM);
}

static int
nv5_available(void)
{
    return rom_present(NV5_ROM);
}

static int
nv10_available(void)
{
    return rom_present(NV10_ROM);
}

static int
nv15_available(void)
{
    return rom_present(NV15_ROM);
}

static void
nv4_speed_changed(void *priv)
{
    nv4_t *d = priv;
    nv4_ptimer_update(d);
    nv4_ptimer_schedule(d);
    svga_recalctimings(&d->svga);
}

static void
nv4_redraw(void *priv)
{
    nv4_t *d = priv;
    d->svga.fullchange = d->svga.monitor->mon_changeframecount;
}

const device_t nv4_creative_tnt_device = {
    .name = "Creative Graphics Blaster RIVA TNT (CT6710)",
    .internal_name = "nv4_creative_tnt",
    .flags = DEVICE_AGP,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv4_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};

const device_t nv5_asus_v3800_ultra_device = {
    .name = "ASUS AGP-V3800 Ultra Deluxe (RIVA TNT2 Ultra)",
    .internal_name = "nv5_asus_v3800_ultra",
    .flags = DEVICE_AGP,
    .local = NV5_V3800_ULTRA,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv5_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};

const device_t nv10_asus_v6600_device = {
    .name = "ASUS AGP-V6600 SDRAM (GeForce 256)",
    .internal_name = "nv10_asus_v6600",
    .flags = DEVICE_AGP,
    .local = NV10_V6600,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv10_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};

const device_t nv15_asus_v7700_tvr_device = {
    .name = "ASUS AGP-V7700/32M TVR (GeForce2 GTS)",
    .internal_name = "nv15_asus_v7700_tvr",
    .flags = DEVICE_AGP,
    .local = NV15_V7700_TVR,
    .init = nv4_init,
    .close = nv4_close,
    .available = nv15_available,
    .speed_changed = nv4_speed_changed,
    .force_redraw = nv4_redraw
};
