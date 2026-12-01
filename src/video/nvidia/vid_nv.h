/*
 * 86Box NVIDIA NV4 to NV15 shared state and prototypes.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV_H
#define VIDEO_NV_H

#include <stdint.h>
#include <stdio.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "../vid_nv4_render.h"
#include "vid_nv_regs.h"
#include "vid_nv_trace.h"

/* What one chip is and supports; vid_nv4.c, vid_nv5.c, vid_nv10.c and
   vid_nv15.c each define one. */
typedef struct nv_chip_t {
    const char *rom;
    unsigned rom_size, vram_size, bar1_size;
    uint16_t pci_device;
    uint8_t pci_revision;
    uint8_t secondary_ddc;
    uint32_t pmc_boot, pfb_boot, surface_offset_mask;
    uint8_t chipset;
} nv_chip_t;

typedef struct {
    pc_timer_t dma_timer;
    uint32_t intr, intr_enable, ramht, ramfc, ramro;
    uint32_t wait_retry, dma_timeslice, pio_timeslice, timeslice;
    uint32_t caches, channel_mode, pending, push0, push1, pull0, pull1, hash, engines;
    uint32_t dma_push, dma_fetch, dma_state, dma_instance, dma_ctl, dma_put, dma_get;
    uint32_t dma_limit, dma_tlb_pte;
    uint32_t put, get, ref;
    int cache_full;
    struct {
        uint32_t method, data;
    } cache[NV4_PFIFO_CACHE_ENTRIES];
} nv_fifo_t;

typedef struct {
    uint32_t object, flags, limit;
    unsigned target;
} nv_dma_t;

typedef struct {
    uint32_t offset[2], pitch[2], width, rows, format;
} nv_m2mf_t;

typedef struct {
    uint32_t clip_point, clip_size, output_point, output_size;
    uint32_t du_dx, dv_dy, input_size, input_format, input_offset;
} nv_scaled_image_t;

typedef struct {
    uint32_t size, point, clip_point, clip_size;
    int32_t dx_du, dy_dv;
    unsigned column, row;
} nv_stretched_image_t;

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
} nv_notifier_t;

typedef struct {
    uint32_t intr, intr_enable, ctx_control, ctx_user, access;
    uint32_t trap_addr, trap_data, notify, status, source;
    nv_notifier_t deferred_notifier;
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
    nv_m2mf_t m2mf;
    nv_scaled_image_t scaled_image;
    nv_stretched_image_t stretched_image;
    nv10_tile_t tile[NV10_TILE_COUNT];
    nv4_triangle_state_t triangles[32];
    nv10_celsius_t celsius[32];
    unsigned image_row, image_column;
    uint8_t rop;
    uint32_t beta, beta4, mono_color0;
    int32_t clip_vertex[2];
    uint32_t saved_words[NV10_GRAPH_SAVED_WORDS];
} nv_graph_t;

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

struct nv_t;

typedef uint32_t (*nv_pgraph_read_fn)(struct nv_t *d, uint32_t addr, int completes);
typedef void (*nv_pgraph_write_fn)(struct nv_t *d, uint32_t addr, uint32_t value);

/* A block of PGRAPH registers that another module owns. */
typedef struct {
    uint16_t first, last;
    nv_pgraph_read_fn read;
    nv_pgraph_write_fn write;
} nv_pgraph_block_t;

#define NV_PGRAPH_BLOCKS 6

typedef struct nv_t {
    svga_t svga;
    rom_t rom;
    const nv_chip_t *chip;
    mem_mapping_t mmio;
    mem_mapping_t linear;
    uint8_t pci[256];
    uint8_t slot, irq;
    unsigned channel_mask; /* PFIFO and PGRAPH channel IDs */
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
    nv_fifo_t fifo;
    nv_graph_t graph;
    nv_pgraph_block_t graph_blocks[NV_PGRAPH_BLOCKS];
    unsigned graph_block_count;
    nv10_raster_batch_t *raster_batch;
    nv10_raster_gpu_t *raster_gpu;
    int raster_gpu_defer;
    nv_trace_t *inputs;
} nv_t;

enum {
    NV10_2D_CHROMA,
    NV10_2D_PATTERN,
    NV10_2D_ROP,
    NV10_2D_BETA,
    NV10_2D_BETA4,
    NV10_2D_CLIP
};

typedef struct {
    uint32_t color_end, depth_end;
} nv_triangle_bounds_t;

/* PFB: the VRAM accesses drawing loops make per byte (vid_nv_pfb.c has the rest). */
static inline uint32_t
nv10_pfb_map_address(const nv10_tile_map_t *map, uint32_t addr)
{
    if (!map->active)
        return addr;
    return map->blocks[addr / NV10_TILE_BLOCK] | (addr & (NV10_TILE_BLOCK - 1));
}

static inline void
nv_pfb_vram_writeb(nv_t *d, uint32_t addr, uint8_t value)
{
    d->svga.vram[addr] = value;
    d->svga.changedvram[addr >> 12] = d->svga.monitor->mon_changeframecount;
}

static inline uint32_t
nv_pfb_vram_readl(const nv_t *d, uint32_t addr)
{
    const uint8_t *bytes = &d->svga.vram[addr];
    return bytes[0] | ((uint32_t) bytes[1] << 8) |
           ((uint32_t) bytes[2] << 16) | ((uint32_t) bytes[3] << 24);
}

static inline uint8_t
nv_pfb_graph_readb(const nv_t *d, uint32_t address)
{
    return d->svga.vram[nv10_pfb_map_address(&d->graph_map, address)];
}

static inline void
nv_pfb_graph_writeb(nv_t *d, uint32_t address, uint8_t value)
{
    nv_pfb_vram_writeb(d, nv10_pfb_map_address(&d->graph_map, address), value);
}

static inline uint32_t
nv_pfb_aperture_address(const nv_t *d, uint32_t address)
{
    return nv10_pfb_map_address(&d->fb_map, address & d->svga.vram_mask);
}

/* vid_nv_device.c */
void *nv_device_init(const device_t *info, const nv_chip_t *chip);
void  nv_device_close(void *priv);
void  nv_device_speed_changed(void *priv);
void  nv_device_force_redraw(void *priv);
void  nv_device_update_mappings(nv_t *d);

/* vid_nv_mmio.c */
void     nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t nv_mmio_read(nv_t *d, uint32_t addr, unsigned size);
uint8_t  nv_mmio_read_register(nv_t *d, uint32_t addr);

/* vid_nv_pci.c */
uint8_t  nv_pci_read(int func, int addr, int len, void *priv);
uint32_t nv_pbus_read(nv_t *d, uint32_t addr);
void     nv_pbus_write(nv_t *d, uint32_t addr, uint32_t value);
void     nv_pci_write(int func, int addr, int len, uint8_t value, void *priv);

/* vid_nv_pmc.c */
void     nv_pmc_update_irq(nv_t *d);
uint32_t nv_pmc_read(const nv_t *d, uint32_t addr);
void     nv_pmc_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_ptimer.c */
void     nv_ptimer_update(nv_t *d);
void     nv_ptimer_schedule(nv_t *d);
void     nv_ptimer_fire(void *priv);
uint64_t nv_ptimer_time(nv_t *d);
int      nv_ptimer_pending(const nv_t *d);
uint32_t nv_ptimer_read(nv_t *d, uint32_t addr);
void     nv_ptimer_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_pfb.c */
void     nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value);
unsigned nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length);
uint32_t nv10_pfb_graph_tile_read(nv_t *d, uint32_t addr, int completes);
void     nv10_pfb_graph_tile_write(nv_t *d, uint32_t addr, uint32_t value);
int      nv10_pfb_aperture_tiled(const nv_t *d);
int      nv10_pfb_graph_map_matches(const nv_t *d);
void     nv10_pfb_clear_graph_map(nv_t *d);
uint32_t nv_pfb_read(const nv_t *d, uint32_t addr);
void     nv_pfb_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_vga.c */
uint16_t nv_vga_alias(uint32_t addr);
void     nv_vga_recalc(svga_t *s);
uint8_t  nv_vga_in(uint16_t port, void *priv);
void     nv_vga_out(uint16_t port, uint8_t value, void *priv);

/* vid_nv_pcrtc.c */
void     nv_pcrtc_scanout_latch(nv_t *d);
void     nv_pcrtc_start_changed(nv_t *d);
int      nv_pcrtc_pending(const nv_t *d);
uint32_t nv_pcrtc_read(const nv_t *d, uint32_t addr);
void     nv_pcrtc_write(nv_t *d, uint32_t addr, uint32_t value);
void     nv10_pcrtc_sync_scanout(svga_t *s);
void     nv_pcrtc_vblank(svga_t *s);

/* vid_nv_pramdac.c */
uint32_t nv_pramdac_read(const nv_t *d, uint32_t addr);
void     nv_pramdac_write(nv_t *d, uint32_t addr, uint32_t value);
double   nv_pramdac_core_clock(const nv_t *d);
double   nv_pramdac_memory_clock(const nv_t *d);
double   nv_pramdac_pixel_clock(const nv_t *d);
int      nv_pramdac_rgb555(const nv_t *d);

/* vid_nv_cursor.c */
void nv10_cursor_update(nv_t *d);
void nv10_cursor_draw(svga_t *svga, int displine);
int  nv10_cursor_read(const nv_t *d, uint32_t addr, uint32_t *value);
int  nv10_cursor_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_pvideo.c */
uint32_t nv10_pvideo_read(const nv10_pvideo_t *video, uint32_t addr);
void     nv10_pvideo_write(nv_t *d, uint32_t addr, uint32_t value);
void     nv10_pvideo_reset(nv_t *d);
void     nv10_pvideo_latch(nv_t *d);
void     nv10_pvideo_draw(svga_t *svga, int displine);
int      nv10_pvideo_pending(const nv_t *d);
int      nv10_pvideo_queued(const nv_t *d);

/* vid_nv_pfifo.c */
void     nv_pfifo_service(nv_t *d);
void     nv_pfifo_dma_start(void *priv);
uint32_t nv_pfifo_read(nv_t *d, uint32_t addr);
void     nv_pfifo_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t nv_pfifo_user_read(const nv_t *d, uint32_t addr);
void     nv_pfifo_user_write(nv_t *d, uint32_t addr, uint32_t value);
void     nv_pfifo_reset(nv_t *d);
int      nv_pfifo_dma_active(const nv_t *d);
int      nv_pfifo_pending(const nv_t *d);

/* vid_nv_ramht.c */
uint32_t nv_ramin_address(const nv_t *d, uint32_t offset);
uint32_t nv_ramin_readl(const nv_t *d, uint32_t offset);
uint32_t nv_ramht_lookup(const nv_t *d, uint32_t ramht, unsigned channel, uint32_t handle);

/* vid_nv_bind.c */
void nv_bind_load(nv_t *d, unsigned subchannel, uint32_t data);
void nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value);
int  nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance);
int  nv10_bind_surface_2d(nv_t *d, unsigned subchannel, unsigned class_id, uint32_t instance);
int  nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance);
int  nv10_bind_operation(nv_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data);

/* vid_nv_dma.c */
int            nv_dma_load(const nv_t *d, unsigned instance, nv_dma_t *dma);
unsigned       nv_dma_span(const nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address);
uint8_t        nv_dma_bus_readb(const nv_t *d, uint32_t address);
uint32_t       nv_dma_bus_readl(const nv_t *d, uint32_t address);
const uint8_t *nv_dma_system_ptr(const nv_t *d, uint32_t address, unsigned length);
void           nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length);
void           nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length);
int            nv_dma_read(const nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size);
int            nv_dma_notifier_address(nv_t *d, unsigned instance, unsigned slot, nv_notifier_t *notifier);
void           nv_dma_store_notifier(nv_t *d, const nv_notifier_t *notifier, uint16_t completion);
int            nv_dma_write_notifier(nv_t *d, unsigned instance, unsigned slot, uint16_t completion);

/* vid_nv_pgraph.c */
void      nv10_pgraph_flush_raster(nv_t *d);
uint32_t *nv_pgraph_object(nv_t *d, unsigned subchannel);
void      nv_pgraph_init(nv_t *d);
int       nv_pgraph_indexed_class(unsigned class_id);
int       nv_pgraph_is_celsius(const nv_t *d, unsigned class_id);
int       nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data);
int       nv10_pgraph_run_stage(nv_t *d);
int       nv_pgraph_notify_armed(const nv_t *d);
int       nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry);
void      nv10_pgraph_sync_read(nv_t *d, uint32_t addr, unsigned size);
void      nv_pgraph_reset(nv_t *d);
int       nv_pgraph_pending(const nv_t *d);
void      nv_pgraph_finish_work(void *priv);
uint32_t  nv_pgraph_read(nv_t *d, uint32_t addr, int completes);
void      nv_pgraph_write(nv_t *d, uint32_t addr, uint32_t value);
void      nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes);
void      nv10_pgraph_charge_raster(nv_t *d, nv10_raster_work_t work);

/* vid_nv_ctx.c */
void nv_ctx_set_clip(nv_graph_t *graph, unsigned method, uint32_t data);
int  nv_ctx_2d_format(nv_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data);
int  nv_ctx_pattern_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_surface.c */
uint32_t nv_surface_2d_bound_mask(const nv_t *d);
int      nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                         unsigned alignment_mask, uint32_t instance);
int      nv_surface_method(nv_t *d, unsigned class_id, unsigned method, uint32_t data);
int      nv_surface_3d_method(nv_t *d, unsigned method, uint32_t data, int native);
int      nv_surface_swizzled_method(nv_t *d, unsigned method, uint32_t data);

/* vid_nv_pixel.c */
uint32_t nv_pixel_rgb565_to_rgb888(uint16_t color);
uint16_t nv_pixel_rgb888_to_rgb565(uint32_t color);
uint32_t nv_pixel_pattern(const nv_graph_t *graph, unsigned x, unsigned y, unsigned bytes);
uint32_t nv_pixel_read(nv_t *d, uint32_t address, unsigned bytes);
void     nv_pixel_write(nv_t *d, uint32_t address, unsigned bytes, uint32_t value);
uint32_t nv_pixel_rop(nv_t *d, int x, int y, unsigned bytes, uint32_t source, uint32_t destination, unsigned rop);
void     nv_pixel_write_rop(nv_t *d, int x, int y, unsigned bytes, uint32_t source, unsigned rop);
void     nv_pixel_write_image(nv_t *d, uint32_t context_a, int x, int y, uint32_t color, unsigned rop);
int      nv_pixel_color_key(const nv_graph_t *graph, uint16_t *key);

/* vid_nv_shape.c */
int nv_shape_solid_rectangle(nv_t *d, unsigned subchannel, int left, int top, int right, int bottom);
int nv10_shape_line_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);
int nv_shape_triangle_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);
int nv_shape_rectangle_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_gdi.c */
int nv_gdi_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_image.c */
int nv_image_method(nv_t *d, unsigned subchannel, unsigned class_id, unsigned method, uint32_t data);
int nv10_image_stretched_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_blit.c */
int nv_blit_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_tfc.c */
int nv10_tfc_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_scaled.c */
int nv_scaled_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);

/* vid_nv_m2mf.c */
int      nv_m2mf_method(nv_t *d, unsigned subchannel, unsigned method, uint32_t data);
uint32_t nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes);
void     nv_m2mf_register_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_d3d.c */
int  nv_d3d_texture_context(nv_t *d, unsigned subchannel, unsigned method, uint32_t instance);
int  nv_d3d_triangle_target(const nv_t *d, unsigned color_bytes, unsigned depth_bytes,
                            const int32_t clip[4], nv4_triangle_target_t *target, nv_triangle_bounds_t *bounds);
void nv_d3d_dirty_triangle(nv_t *d, const nv4_triangle_target_t *target, const nv_triangle_bounds_t *bounds,
                           int depth_write);
int  nv_d3d_texture_target(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                           uint32_t offset, nv4_triangle_target_t *target);
int  nv_d3d_method(nv_t *d, unsigned channel, unsigned subchannel, unsigned class_id,
                   unsigned method, uint32_t data);

/* vid_nv_celsius.c */
int      nv10_celsius_method(nv_t *d, unsigned channel, unsigned subchannel, unsigned method, uint32_t data);
uint32_t nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes);
void     nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value);

#endif
