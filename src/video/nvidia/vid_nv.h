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

struct nv_t;
struct nv_class_t;

/* A class's own methods. Returns 1 when it handled `method`, 0 when the
   method is not one of its own, and -1 when it refused it, which stalls
   the method without the blocked-method report. */
typedef int (*nv_class_method_fn)(struct nv_t *d, const struct nv_class_t *cls, unsigned channel,
                                  unsigned subchannel, unsigned method, uint32_t data);

/* What method 300h (3E8h for indexed images) of a 2D class sets. */
enum {
    NV_FORMAT_NONE,
    NV_FORMAT_CHROMA,  /* chroma key format, and 304h the key */
    NV_FORMAT_SOLID,   /* solid shape source format */
    NV_FORMAT_GDI,     /* solid source format, and 304h the mono bit order */
    NV_FORMAT_UPLOAD,  /* image source format */
    NV_FORMAT_INDEXED, /* palette format at 3E8h */
    NV_FORMAT_SCALED   /* scaled image source format */
};

#define NV_CLASS_NOTIFY_DMA     (1u << 0)  /* method 180h binds the notifier DMA object */
#define NV_CLASS_DMA_A          (1u << 1)  /* method 184h binds DMA object A */
#define NV_CLASS_CELSIUS        (1u << 2)  /* Celsius 3D: inline vertices and array state */
#define NV_CLASS_FLIP_HEAD      (1u << 3)  /* method 134h advances the display head */
#define NV_CLASS_WAIT_IDLE      (1u << 4)  /* method 108h with data 0 waits for PGRAPH to idle */
#define NV_CLASS_SURFACE2D_SOFT (1u << 5)  /* a refused surface rebind traps as a software method */
#define NV_CLASS_ALIGN64        (1u << 6)  /* surfaces bound through the class align to 64 bytes */
#define NV_CLASS_INDEXED        (1u << 7)  /* image of 8- or 4-bit indices into a DMA palette */
#define NV_CLASS_NATIVE_IFC     (1u << 8)  /* NV10 image formats and operations */
#define NV_CLASS_IFC_XRGB       (1u << 9)  /* X8R8G8B8 into 32-bit and Y32 surfaces (NV10 class 61h) */
#define NV_CLASS_SCALED         (1u << 10) /* scaled image, whose state a blocked method reports */
#define NV_CLASS_SWIZZLED       (1u << 11) /* its 2D surface method also binds a swizzled surface */
#define NV_CLASS_PAIRED         (1u << 12) /* image data arrives 64 bits at a time, in pairs of methods */

/* What the solid fills of a class draw into, besides R5G6B5 from R5G6B5. */
#define NV_SOLID_Y8         (1u << 0) /* Y8 surfaces, from X8R8G8B8 */
#define NV_SOLID_Y16        (1u << 1) /* Y16 surfaces */
#define NV_SOLID_Y32        (1u << 2) /* Y32 surfaces */
#define NV_SOLID_Y32_PITCH  (1u << 3) /* Y32 fills run past the surface pitch */
#define NV_SOLID_RGB565     (1u << 4) /* R5G6B5 surfaces, from X8R8G8B8 */

/* How PGRAPH takes one class on one chip. Each chip lists the classes it
   accepts; any other class only takes NOP, NOTIFY and method 0. */
typedef struct nv_class_t {
    uint8_t            id;
    uint8_t            format;            /* NV_FORMAT_* */
    uint8_t            flip_base;         /* SURFACE_TYPE bit of its flip state, with methods 120h-130h */
    uint16_t           rules;             /* NV_CLASS_* */
    uint8_t            solid;             /* NV_SOLID_* */
    uint16_t           gpu_safe[2];       /* methods the GPU lane runs without a VRAM sync */
    uint16_t           surface2d_method;  /* NV10 rebinds the 2D surface with it */
    uint16_t           context[2];        /* NV10 methods that bind 2D context objects */
    const uint8_t     *context_slots;     /* NV10_2D_* object each context method binds */
    uint16_t           conversion_method; /* NV10 sets the color conversion with it */
    uint16_t           operation_method;  /* NV10 sets the operation with it */
    uint16_t           software[3][2];    /* method ranges trapped to the driver */
    nv_class_method_fn method;
} nv_class_t;

/* `completes` is set when a read reaches the register's last byte. */
typedef uint32_t (*nv_register_read_fn)(struct nv_t *d, uint32_t addr, int completes);
typedef void (*nv_register_write_fn)(struct nv_t *d, uint32_t addr, uint32_t value);

/* Registers one engine owns: a BAR0 range, or a block inside PGRAPH. */
typedef struct nv_register_block_t {
    uint32_t             first, last;
    nv_register_read_fn  read;  /* NULL reads 0 */
    nv_register_write_fn write; /* NULL ignores writes */
} nv_register_block_t;

/* The GPU lane that can run 2D fills, blits and Celsius drawing. */
enum {
    NV_GPU_LANE_NONE,
    NV_GPU_LANE_OPENGL, /* opt-in with NV10_OPENGL; NV10_OPENGL_DEFER defers it */
    NV_GPU_LANE_SDL3    /* on unless NV15_GFX3D=software; it also reads DMA textures */
};

/* What one chip is and supports; vid_nv4.c, vid_nv5.c, vid_nv10.c and
   vid_nv15.c each define one. */
typedef struct nv_chip_t {
    uint8_t                  id; /* chip number recorded in input traces */
    uint16_t                 pci_device;
    uint8_t                  pci_revision;
    uint32_t                 pmc_boot; /* PMC_BOOT_0 */
    uint32_t                 pfb_boot; /* PFB_BOOT_0 */
    const char              *rom;      /* video BIOS image */
    unsigned                 rom_size;
    unsigned                 vram_size;
    unsigned                 bar1_size;
    uint32_t                 surface_offset_mask; /* valid bits of surface offsets, bases and limits */
    uint8_t                  secondary_ddc;       /* a second DDC bus on CRTC 36h and 37h */
    uint8_t                  gpu_lane;            /* NV_GPU_LANE_* */
    const nv_class_t *const *classes;             /* the classes PGRAPH accepts, NULL-terminated */
    const nv_register_block_t *const *bar0;       /* the engines BAR0 reaches, NULL-terminated */

    /* Bus, master control and memory */
    uint8_t  pci_capabilities; /* PM and AGP capability lists; PM_CONTROL powers the BARs off */
    uint16_t pbus_mirror_size; /* bytes of PCI configuration space PBUS mirrors at 1800h */
    uint8_t  pmc_resets;       /* disabling an engine in PMC_ENABLE resets it */
    uint8_t  pfb_cstatus;      /* PFB_CSTATUS reports the VRAM size */
    uint8_t  pfb_refctrl;      /* PFB_REFCTRL keeps its auto-refresh bit */

    /* Display */
    uint8_t pcrtc_config_mask; /* PCRTC_CONFIG bits: bit 2 (NV4) or bit 1 picks the start-address latch */
    uint8_t pramdac_general;   /* PRAMDAC_GENERAL_CONTROL: DAC width and the 16-bit scanout format */
    uint8_t flat_panel;        /* flat-panel TG_CONTROL and DEBUG_0 registers */
    uint8_t cursor;            /* hardware cursor: CRTC 31h, 60080Ch, 600810h and 680300h */
    uint8_t cursor_argb;       /* ARGB8888 cursor images */
    uint8_t pvideo;            /* video overlay */

    /* PFIFO */
    uint8_t  fifo_channels;        /* 16 or 32 */
    uint8_t  fifo_vram_pushbuffer; /* DMA pushbuffers can live in VRAM */
    uint8_t  fifo_reference;       /* REF_CNT: method 50h, CACHE1_REF, a RAMFC word and user offset 48h */
    uint8_t  fifo_non_increasing;  /* non-increasing method headers, kept in bit 0 of DMA_STATE and CACHE1 */
    uint8_t  fifo_dma_ctl_valid;   /* DMA_CTL is valid at reset and for PIO channels; valid and empty idles */
    uint8_t  fifo_error_status;    /* 2080h reports a CACHE1 error */
    uint8_t  fifo_timeslices;      /* wait-retry and timeslice registers 2040h-204Ch */
    uint8_t  fifo_restore_full;    /* restoring GET to just behind PUT marks CACHE1 full */
    uint16_t fifo_ramfc_mask;      /* writable bits of the RAMFC register */

    /* PGRAPH */
    uint8_t  graph_ctx_words;             /* words an object context holds: 4, or 5 */
    uint32_t graph_ctx_class_mask;        /* bits of an object's first instance word method 0 loads */
    uint8_t  graph_current_object;        /* the active subchannel's object has its own context copy */
    uint16_t graph_ctx_control;           /* CTX_CONTROL register */
    uint16_t graph_ctx_user;              /* CTX_USER register */
    uint16_t graph_ctx_current;           /* the current object's context words */
    uint16_t graph_ctx_cache;             /* CTX_CACHE: the subchannels' context words, up to 200h */
    uint8_t  graph_saved_words;           /* context words only the driver saves and restores */
    uint8_t  graph_trap_channel_shift;    /* TRAP_ADDR: channel position */
    uint8_t  graph_trap_subchannel_shift; /* TRAP_ADDR: subchannel position */
    uint16_t graph_status;                /* SURFACE_TYPE; CTX_VALID and NOTIFY follow it */
    uint32_t graph_notify_mask;           /* writable NOTIFY bits */
    uint32_t graph_intr_mask;             /* writable INTR_EN bits */
    uint16_t graph_dma_pitch;             /* M2MF DMA_PITCH register */
    uint8_t  graph_color_registers;       /* SOLID_COLOR, MONO_COLOR0 and BETA_AND registers */
    uint8_t  graph_busy;                  /* the STATUS busy bit and the busy time drawing takes */
    uint8_t  graph_fifo_stage;            /* FIFO stage registers 764h and 768h */
    uint8_t  graph_flip;                  /* SURFACE_FLIP increment register 71Ch */
    uint32_t graph_surface_type_mask;     /* writable SURFACE_TYPE bits, with the flip state */
    uint16_t graph_surface_pitch_mask;    /* surface pitch bits */
    uint32_t graph_surface2d_bound;       /* object context bit: a 2D surface is bound */
    uint8_t  graph_m2mf_fault_notify;     /* a refused M2MF copy still writes a fault notifier */
    uint8_t  graph_2d_formats;            /* 2D draws X8R8G8B8 sources into Y8, R5G6B5 and 32-bit surfaces,
                                             GDI fills Y16 and Y32, and blits move 8- and 32-bit pixels */
    uint8_t  graph_2d_rop3;               /* pattern ROPs on 32-bit fills and on blits */
    uint8_t  tiling;                      /* PFB and PGRAPH tile regions */
    uint8_t  celsius;                     /* Celsius PGRAPH registers */
    uint32_t celsius_blend_mask;          /* writable BLEND bits */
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

/* The renderers behind vid_nv_gfx3d.c. */
typedef struct {
    nv10_raster_batch_t *batch; /* Celsius drawing batched for a worker thread */
    nv10_raster_gpu_t   *gpu;   /* the GPU lane */
    int                  defer; /* the GPU lane keeps what it draws until a reader synchronizes */
} nv_gfx3d_t;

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
    nv_register_block_t graph_blocks[NV_PGRAPH_BLOCKS];
    const nv_register_block_t *bar0[NV4_APERTURE_SIZE >> 12]; /* engine of each 4 KB BAR0 page */
    unsigned graph_block_count;
    const nv_class_t *classes[256];
    nv_gfx3d_t gfx3d;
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

/* Which context object each NV10 context method binds. */
extern const uint8_t nv10_context_slots_ifc[6];   /* chroma, clip, pattern, ROP, beta, beta4 */
extern const uint8_t nv10_context_slots_image[5]; /* chroma, pattern, ROP, beta, beta4 */
extern const uint8_t nv10_context_slots_solid[5]; /* clip, pattern, ROP, beta, beta4 */

/* The DMA objects nv_bind_dma binds. */
enum {
    NV_BIND_NOTIFIER,  /* high half of context word 1 */
    NV_BIND_DMA_A,     /* low half of context word 2 */
    NV_BIND_DMA_B,     /* high half of context word 2 */
    NV_BIND_DMA_A_WORD /* all of context word 2, as M2MF binds its input (current behaviour) */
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

/* The VRAM block each 256-byte block of a PGRAPH address reaches, or NULL without tiling. */
static inline const uint32_t *
nv_pfb_graph_blocks(const nv_t *d)
{
    return d->graph_map.active ? d->graph_map.blocks : NULL;
}

/* vid_nv4.c */
extern const nv_class_t *const nv4_classes[];
extern const nv_register_block_t *const nv4_bar0[];

/* vid_nv10.c */
extern const nv_register_block_t *const nv10_bar0[];

/* vid_nv_device.c */
void *nv_device_init(const device_t *info, const nv_chip_t *chip);
void  nv_device_close(void *priv);
void  nv_device_speed_changed(void *priv);
void  nv_device_force_redraw(void *priv);
void  nv_device_update_mappings(nv_t *d);

/* vid_nv_mmio.c */
void                             nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t                         nv_mmio_read(nv_t *d, uint32_t addr, unsigned size);
uint8_t                          nv_mmio_read_register(nv_t *d, uint32_t addr);
void                             nv_mmio_init(nv_t *d);
extern const nv_register_block_t nv_pextdev_registers;

/* vid_nv_pci.c */
uint8_t                          nv_pci_read(int func, int addr, int len, void *priv);
uint32_t                         nv_pbus_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pbus_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv_pci_write(int func, int addr, int len, uint8_t value, void *priv);
extern const nv_register_block_t nv_pbus_registers;

/* vid_nv_pmc.c */
int                              nv_pmc_enabled(const nv_t *d, uint32_t engine);
void                             nv_pmc_update_irq(nv_t *d);
uint32_t                         nv_pmc_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pmc_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pmc_registers;

/* vid_nv_ptimer.c */
void                             nv_ptimer_update(nv_t *d);
void                             nv_ptimer_schedule(nv_t *d);
void                             nv_ptimer_fire(void *priv);
uint64_t                         nv_ptimer_time(nv_t *d);
int                              nv_ptimer_pending(const nv_t *d);
uint32_t                         nv_ptimer_read(nv_t *d, uint32_t addr, int completes);
void                             nv_ptimer_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_ptimer_registers;

/* vid_nv_pfb.c */
void                             nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value);
unsigned                         nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length);
uint32_t                         nv10_pfb_graph_tile_read(nv_t *d, uint32_t addr, int completes);
void                             nv10_pfb_graph_tile_write(nv_t *d, uint32_t addr, uint32_t value);
int                              nv10_pfb_aperture_tiled(const nv_t *d);
int                              nv10_pfb_graph_map_matches(const nv_t *d);
int                              nv10_pfb_graph_aliased(const nv_t *d);
void                             nv10_pfb_clear_graph_map(nv_t *d);
uint32_t                         nv_pfb_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfb_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pfb_registers;

/* vid_nv_vga.c */
uint16_t nv_vga_alias(uint32_t addr);
void     nv_vga_recalc(svga_t *s);
uint8_t  nv_vga_in(uint16_t port, void *priv);
void     nv_vga_out(uint16_t port, uint8_t value, void *priv);

/* vid_nv_pcrtc.c */
void                             nv_pcrtc_scanout_latch(nv_t *d);
void                             nv_pcrtc_start_changed(nv_t *d);
int                              nv_pcrtc_pending(const nv_t *d);
uint32_t                         nv_pcrtc_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pcrtc_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv10_pcrtc_sync_scanout(svga_t *s);
void                             nv_pcrtc_vblank(svga_t *s);
extern const nv_register_block_t nv_pcrtc_registers;

/* vid_nv_pramdac.c */
uint32_t                         nv_pramdac_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pramdac_write(nv_t *d, uint32_t addr, uint32_t value);
double                           nv_pramdac_core_clock(const nv_t *d);
double                           nv_pramdac_memory_clock(const nv_t *d);
double                           nv_pramdac_pixel_clock(const nv_t *d);
int                              nv_pramdac_rgb555(const nv_t *d);
extern const nv_register_block_t nv_pramdac_registers;

/* vid_nv_cursor.c */
void nv10_cursor_update(nv_t *d);
void nv10_cursor_draw(svga_t *svga, int displine);
int  nv10_cursor_read(const nv_t *d, uint32_t addr, uint32_t *value);
int  nv10_cursor_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv_pvideo.c */
uint32_t                         nv10_pvideo_read(nv_t *d, uint32_t addr, int completes);
void                             nv10_pvideo_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv10_pvideo_reset(nv_t *d);
void                             nv10_pvideo_latch(nv_t *d);
void                             nv10_pvideo_draw(svga_t *svga, int displine);
int                              nv10_pvideo_pending(const nv_t *d);
int                              nv10_pvideo_queued(const nv_t *d);
extern const nv_register_block_t nv10_pvideo_registers;

/* vid_nv_pfifo.c */
void                             nv_pfifo_service(nv_t *d);
void                             nv_pfifo_dma_start(void *priv);
uint32_t                         nv_pfifo_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfifo_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t                         nv_pfifo_user_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfifo_user_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv_pfifo_reset(nv_t *d);
int                              nv_pfifo_dma_active(const nv_t *d);
int                              nv_pfifo_pending(const nv_t *d);
extern const nv_register_block_t nv_pfifo_registers;
extern const nv_register_block_t nv_pfifo_user_registers;

/* vid_nv_ramht.c */
uint32_t                         nv_ramin_address(const nv_t *d, uint32_t offset);
uint32_t                         nv_ramin_readl(const nv_t *d, uint32_t offset);
uint32_t                         nv_ramht_lookup(const nv_t *d, uint32_t ramht, unsigned channel, uint32_t handle);
extern const nv_register_block_t nv_ramin_registers;

/* vid_nv_bind.c */
void nv_bind_load(nv_t *d, unsigned subchannel, uint32_t data);
void nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value);
int  nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance);
int  nv10_bind_surface_2d(nv_t *d, unsigned subchannel, int swizzled, uint32_t instance);
int  nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance);
int  nv10_bind_operation(nv_t *d, unsigned subchannel, int operation, uint32_t data);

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
uint32_t                        *nv_pgraph_object(nv_t *d, unsigned subchannel);
void                             nv_pgraph_init(nv_t *d);
int                              nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data);
int                              nv10_pgraph_run_stage(nv_t *d);
int                              nv_pgraph_notify_armed(const nv_t *d);
int                              nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry);
void                             nv_pgraph_reset(nv_t *d);
int                              nv_pgraph_pending(const nv_t *d);
void                             nv_pgraph_finish_work(void *priv);
void                             nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes);
extern const nv_register_block_t nv_pgraph_registers;

/* vid_nv_ctx.c */
int                     nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data);
extern const nv_class_t nv_ctx_clip_class;
extern const nv_class_t nv_ctx_rop_class;
extern const nv_class_t nv_ctx_pattern_class;
extern const nv_class_t nv_ctx_chroma_class;
extern const nv_class_t nv_ctx_beta4_class;

/* vid_nv_surface.c */
uint32_t                nv_surface_2d_bound_mask(const nv_t *d);
int                     nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                                        unsigned alignment_mask, uint32_t instance);
int                     nv_surface_3d_format(nv_t *d, uint32_t data);
extern const nv_class_t nv_surface_2d_class;
extern const nv_class_t nv10_surface_2d_class;
extern const nv_class_t nv_surface_swizzled_class;
extern const nv_class_t nv_surface_3d_class;
extern const nv_class_t nv10_surface_3d_class;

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
int                     nv_shape_solid_rectangle(nv_t *d, const nv_class_t *cls, unsigned subchannel,
                                                 int left, int top, int right, int bottom);
extern const nv_class_t nv4_line_class;
extern const nv_class_t nv10_line_class;
extern const nv_class_t nv4_triangle_class;
extern const nv_class_t nv10_triangle_class;
extern const nv_class_t nv4_rect_class;
extern const nv_class_t nv10_rect_class;

/* vid_nv_gdi.c */
extern const nv_class_t nv4_gdi_class;
extern const nv_class_t nv10_gdi_class;

/* vid_nv_image.c */
extern const nv_class_t nv_iifc_class;
extern const nv_class_t nv4_iifc64_class;
extern const nv_class_t nv10_iifc64_class;
extern const nv_class_t nv4_ifc_class;
extern const nv_class_t nv10_ifc_class;
extern const nv_class_t nv4_ifc65_class;
extern const nv_class_t nv10_ifc65_class;
extern const nv_class_t nv10_ifc8a_class;
extern const nv_class_t nv4_sifc66_class;
extern const nv_class_t nv10_sifc66_class;
extern const nv_class_t nv_sifc76_class;

/* vid_nv_blit.c */
extern const nv_class_t nv4_blit_class;
extern const nv_class_t nv10_blit_class;
extern const nv_class_t nv15_blit_class;

/* vid_nv_tfc.c */
extern const nv_class_t nv4_tfc_class;
extern const nv_class_t nv10_tfc_class;

/* vid_nv_scaled.c */
extern const nv_class_t nv_sifm_class;
extern const nv_class_t nv4_sifm89_class;
extern const nv_class_t nv10_sifm89_class;

/* vid_nv_m2mf.c */
uint32_t                nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_m2mf_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv_m2mf_class;

/* vid_nv_target.c */
int  nv_target_surfaces(const nv_t *d, unsigned color_bytes, unsigned depth_bytes,
                        const int32_t clip[4], nv4_triangle_target_t *target, nv_triangle_bounds_t *bounds);
void nv_target_dirty(nv_t *d, const nv4_triangle_target_t *target, const nv_triangle_bounds_t *bounds,
                     int depth_write);
int  nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                       uint32_t offset, nv4_triangle_target_t *target);

/* vid_nv_d3d.c */
extern const nv_class_t nv_d3d5_class;
extern const nv_class_t nv_d3d6_class;

/* vid_nv_celsius.c */
uint32_t                nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv10_celsius_class;
extern const nv_class_t nv15_celsius_class;

/* vid_nv_gfx3d.c */
void nv_gfx3d_init(nv_t *d);
void nv_gfx3d_close(nv_t *d);
int  nv_gfx3d_active(const nv_t *d);
int  nv_gfx3d_batching(const nv_t *d);
int  nv_gfx3d_deferred(const nv_t *d);
void nv_gfx3d_flush(nv_t *d);
void nv_gfx3d_finish(const nv_t *d);
void nv_gfx3d_release(const nv_t *d);
void nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size);
void nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size);
void nv_gfx3d_scanout(const nv_t *d, uint32_t start, uint32_t size);
void nv_gfx3d_read_aperture(const nv_t *d, uint32_t address, uint32_t size);
void nv_gfx3d_read_instance(const nv_t *d, uint32_t address);
void nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size);
void nv_gfx3d_tiling_changed(const nv_t *d);
int  nv_gfx3d_fill(const nv_t *d, uint32_t offset, unsigned pitch, unsigned bytes,
                   int left, int top, int right, int bottom, uint32_t value);
int  nv_gfx3d_copy(const nv_t *d, uint32_t source, uint32_t destination,
                   unsigned source_pitch, unsigned destination_pitch, int width, int height);
int  nv_gfx3d_triangle_spans(const int16_t x[3], const int16_t y[3], const int clip[4],
                             nv4_solid_span_fn span, void *data);
int  nv_gfx3d_triangles(nv_t *d, const nv4_triangle_state_t *state, const nv4_triangle_target_t *target,
                        uint32_t indices);
int  nv_gfx3d_celsius(nv_t *d, const nv10_celsius_raster_t *raster, const nv4_triangle_target_t *target,
                      const nv10_celsius_vertex_t *vertices, unsigned count);

/* vid_nv_dvd.c */
extern const nv_class_t nv_dvd_class;
extern const nv_class_t nv10_dvd_class;

#endif
