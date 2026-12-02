/*
 * 86Box NVIDIA NV3 to NV15 shared state and prototypes.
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
#include "vid_nv_3d.h"
#include "vid_nv_2d.h"
#include "vid_nv_regs.h"
#include "vid_nv_trace.h"
#include "vid_nv3.h"

struct nv_t;
struct nv_class_t;

/* A class's own methods. Returns 1 when it handled `method`, 0 when the
   method is not one of its own, and -1 when it refused it, which stalls
   the method without the blocked-method report. */
typedef int (*nv_class_method_fn)(struct nv_t *d, const struct nv_class_t *cls, unsigned channel,
                                  unsigned subchannel, unsigned method, uint32_t data);

/* Logs the class state a blocked `method` shows, under NV4_TRACE. */
typedef void (*nv_class_report_fn)(struct nv_t *d, unsigned channel, unsigned subchannel, unsigned method);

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
#define NV_CLASS_SWIZZLED       (1u << 10) /* its 2D surface method also binds a swizzled surface */
#define NV_CLASS_PAIRED         (1u << 11) /* image data arrives 64 bits at a time, in pairs of methods */
#define NV_CLASS_FORMATS_2D     (1u << 12) /* on a chip with graph_2d_formats: NV10's image formats and operations,
                                              and solid fills into Y8, Y16, Y32 and from X8R8G8B8 into R5G6B5 */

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
    uint16_t           gpu_safe[2];       /* methods a host GPU runs without giving VRAM back to the CPU */
    uint16_t           surface2d_method;  /* NV10 rebinds the 2D surface with it */
    uint16_t           context[2];        /* NV10 methods that bind 2D context objects */
    const uint8_t     *context_slots;     /* NV10_2D_* object each context method binds */
    uint16_t           conversion_method; /* NV10 sets the color conversion with it */
    uint16_t           operation_method;  /* NV10 sets the operation with it */
    uint16_t           software[3][2];    /* method ranges trapped to the driver */
    nv_class_method_fn method;
    nv_class_report_fn report;
} nv_class_t;

/* `completes` is set when a read reaches the register's last byte. */
typedef uint32_t (*nv_register_read_fn)(struct nv_t *d, uint32_t addr, int completes);
typedef void (*nv_register_write_fn)(struct nv_t *d, uint32_t addr, uint32_t value);
/* A write of some bytes of a dword: `lanes` holds a bit for each byte written, bit 0 the lowest, and `value` the
   bytes at their places. */
typedef void (*nv_register_partial_fn)(struct nv_t *d, uint32_t addr, uint32_t value, unsigned lanes);

/* Registers one engine owns: a BAR0 range, or a block inside PGRAPH. */
typedef struct nv_register_block_t {
    uint32_t               first, last;
    nv_register_read_fn    read;    /* NULL reads 0 */
    nv_register_write_fn   write;   /* NULL ignores writes */
    nv_register_partial_fn partial; /* writes of some bytes of a dword, where they are more than a merge; NULL */
    uint8_t                bytes;   /* read and written a byte at a time, at the byte's address */
} nv_register_block_t;

/* A PMC interrupt source: PMC_INTR_0 has `mask` set while `pending` says so and PMC_ENABLE has `gate` (0: always). */
typedef struct nv_interrupt_t {
    uint32_t mask;
    uint32_t gate;
    int (*pending)(const struct nv_t *d);
} nv_interrupt_t;

/* A chip's PFIFO and PGRAPH as PMC, scanout and the device reach them; NULL: nothing to do. */
typedef struct nv_engines_t {
    void (*init)(struct nv_t *d);
    void (*fifo_reset)(struct nv_t *d);
    void (*fifo_service)(struct nv_t *d);  /* runs what PFIFO can after a register changed */
    void (*fifo_timer)(void *priv);        /* the DMA timer expired */
    void (*graph_reset)(struct nv_t *d);
    void (*graph_timer)(void *priv);       /* the PGRAPH timer expired */
    void (*graph_vblank)(struct nv_t *d);  /* the start of vertical blank */
    void (*service)(struct nv_t *d);       /* before each host access to BAR0 */
    void (*close)(struct nv_t *d);         /* frees what the engines hold */
} nv_engines_t;

/* Real mode access: the window CR38 opens on ports 3D0h-3D3h. */
typedef uint8_t (*nv_rma_in_fn)(struct nv_t *d, uint16_t port);
typedef void (*nv_rma_out_fn)(struct nv_t *d, uint16_t port, uint8_t value);

/* What one chip is and supports; vid_nv3.c, vid_nv4.c, vid_nv5.c, vid_nv10.c
   and vid_nv15.c define them. */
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
    const nv_class_t *const *classes;             /* the classes PGRAPH accepts, NULL-terminated */
    const nv_register_block_t *const *bar0;       /* the engines BAR0 reaches, NULL-terminated */
    const nv_engines_t *engines;

    /* Bus */
    uint16_t pci_vendor;
    uint8_t  pci_command_mask;    /* writable PCI_COMMAND bits */
    uint8_t  pci_latency_timer;   /* the cache line size and latency timer at 0Ch-0Dh are writable */
    uint8_t  pci_min_grant;       /* 3Eh */
    uint8_t  pci_max_latency;     /* 3Fh */
    uint8_t  pci_subsystem_alias; /* the subsystem IDs at 2Ch are written through these four bytes; 0: none */
    uint8_t  pci_rom_shadow;      /* ROM_SHADOW_ENABLE at 50h */
    uint16_t pci_status;          /* STATUS (06h) at reset, bit 4 set with a capability list */
    uint8_t  pci_pm;              /* a PM capability at 60h, first in the list; PM_CONTROL powers the BARs off */
    uint8_t  pci_agp_version;     /* an AGP capability at 44h of this version (10h AGP 1.0, 20h 2.0); 0: none */
    uint32_t pci_agp_status;      /* its AGP_STATUS; AGP_COMMAND takes the rates, FW and SBA it offers */
    uint16_t pbus_mirror_size;    /* bytes of PCI configuration space PBUS mirrors at 1800h */
    uint8_t  pbus_post;           /* the BIOS POST scratch registers at 1080h-10FFh */
    uint8_t  pbus_intr;           /* PBUS_INTR (1100h) and PBUS_INTR_EN (1140h), on PMC_INTR_0 bit 28 */
    uint32_t prom_base;           /* the video BIOS in BAR0 */
    uint32_t prom_window;         /* the bytes it spans there, the BIOS repeated */
    uint32_t bar1_ramin;          /* instance memory from this BAR1 offset on; 0: none */
    uint8_t  bar0_lanes;          /* byte and word accesses reach every BAR0 register, a write merging into it */
    const uint32_t *bar0_clear_on_write; /* registers a write of 1 clears, which a byte write does not merge;
                                            0-terminated */
    const uint32_t (*vga_aliases)[2];    /* the BAR0 ranges that reach the VGA ports; {0, 0}-terminated */

    /* Master control, straps, timer and memory */
    const nv_interrupt_t *pmc_interrupts; /* PMC_INTR_0's sources; mask 0 ends them */
    uint8_t  pmc_soft_intr;               /* PMC_INTR_0 bit 31 is written, and asserts INTA under INTR_EN bit 1 */
    uint8_t  pmc_intr_line;               /* PMC_INTR_LINE (160h) reads 0 while INTA is asserted */
    uint32_t pmc_enable_reset;            /* PMC_ENABLE at reset */
    uint8_t  pmc_resets;                  /* disabling an engine in PMC_ENABLE resets it */
    uint32_t strap;                       /* PEXTDEV_BOOT_0 at reset */
    uint8_t  strap_override;              /* writes replace the straps */
    uint8_t  ptimer_memory_clock;         /* PTIMER counts MPLL, not NVPLL, times its ratio */
    uint8_t  ptimer_ungated;              /* PTIMER runs and interrupts whatever PMC_ENABLE holds */
    uint8_t  ptimer_wake_on_enable;       /* the alarm wakes the host only while its interrupt is enabled */
    uint16_t ptimer_divider, ptimer_multiplier; /* at reset */
    uint32_t pfb_config_reset;            /* PFB_CONFIG_0 at reset */
    uint8_t  pfb_cstatus;                 /* PFB_CSTATUS reports the VRAM size */
    uint8_t  pfb_boot_writable;           /* the BIOS writes PFB_BOOT_0 once it has sized the memory */
    uint8_t  pfb_refctrl;                 /* PFB_REFCTRL keeps its auto-refresh bit */

    /* Display */
    uint8_t  crtc_lock;               /* SR06 locks CR19 and up and the RMA ports: 57h unlocks them; locked, the CRs
                                         read 0 and ports 3D0h-3D3h read FFh and ignore writes */
    uint8_t  crtc_timing_extensions;  /* CR19, CR25 and CR2D extend the start address, offset and timings */
    uint8_t  crtc_scanline;           /* CR34-35 read the scan line */
    uint8_t  ddc;                     /* DDC on CR3E-3F; without, CR3E reads back the lines CR3F drives */
    uint8_t  vga_bank_planar_32k;     /* CR1D-1E count 32 KB of plane address in planar modes, as in chained ones;
                                         without, 8 KB */
    nv_rma_in_fn  rma_in;             /* real mode access on ports 3D0h-3D3h */
    nv_rma_out_fn rma_out;
    uint8_t  pcrtc_config_mask;       /* PCRTC_CONFIG bits kept; any set scans out from PCRTC_START, bit 1 latches it
                                         per frame (NV4 also keeps nouveau's bit 2) */
    uint32_t crystal;                 /* the PLLs' reference, Hz */
    uint32_t pll_reset[4];            /* NVPLL, MPLL, VPLL and PLL_SELECT at reset */
    uint8_t  pll_select_vpll;         /* PLL_SELECT bit 16 picks VPLL for the pixel clock, else the VGA clock of
                                         MISC bit 2; without, MISC bit 3 picks VPLL */
    uint32_t pramdac_general;         /* writable PRAMDAC_GENERAL_CONTROL bits: DAC width and the 16-bit scanout
                                         format; 0: none */
    uint8_t  pramdac_video_intr;      /* the video interrupt at 680100h-680140h, on PMC_INTR_0 bit 16 */
    uint8_t  flat_panel;              /* flat-panel TG_CONTROL and DEBUG_0 registers */
    uint8_t  cursor;                  /* hardware cursor: CRTC 31h, 60080Ch, 600810h and 680300h */
    uint8_t  cursor_ramin;            /* a 32x32 A1R5G5B5 cursor in instance memory at CR30-31, at 680300h: a clear
                                         alpha bit XORs its colour, channels widen by repeating their top bits */
    uint8_t  cursor_argb;             /* ARGB8888 cursor images */
    uint8_t  pvideo;                  /* video overlay */
    const uint32_t *trace_registers;  /* BAR0 registers a trace logs as the board closes, 0-terminated; NULL: none */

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
    uint8_t  fifo_cache1_entries;  /* NV3's CACHE1: 32 entries, or 64 with 7-bit pointers */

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
    uint32_t graph_surface_limit_reset;   /* the surfaces' limit (BLIMIT) at reset; bit 31 TYPE_NULL: no limit */
    uint8_t  graph_fifo_access_reset;     /* PGRAPH_FIFO method access at reset (nv4ref.h: enabled on NV4) */
    uint8_t  graph_m2mf_fault_notify;     /* a refused M2MF copy still writes a fault notifier */
    uint8_t  graph_2d_formats;            /* 2D draws X8R8G8B8 sources into Y8, R5G6B5 and 32-bit surfaces,
                                             GDI fills Y16 and Y32, and blits move 8- and 32-bit pixels */
    uint8_t  graph_2d_rop3;               /* pattern ROPs on 32-bit fills and on blits */
    uint8_t  tiling;                      /* PFB and PGRAPH tile regions */
    uint8_t  celsius;                     /* Celsius PGRAPH registers */
    uint32_t celsius_blend_mask;          /* writable BLEND bits */
    uint32_t graph_canvas_mask;           /* NV3's writable canvas bits: x in the low half, y in the high */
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

/* PGRAPH keeps the state of each engine and class module in its own
   struct, which only that module touches; the others ask it through
   functions. */

/* vid_nv_surface.c: 0 is the 2D destination, 1 the 2D source, 2 and 3 the
   3D color and zeta, 4 the DVD surface and 5 the swizzled one. */
typedef struct {
    uint32_t offset[6], base[6], pitch[5], limit[6];
    uint32_t format; /* SURFACE_FORMAT */
    uint32_t type;   /* SURFACE_TYPE, with the flip state */
    uint32_t swizzle[2];
} nv_surface_state_t;

/* vid_nv_ctx.c: the clip, pattern, chroma, ROP and beta objects. */
typedef struct {
    uint32_t        clip_min[2], clip_max[2];
    int32_t         clip_vertex[2];
    nv_2d_pattern_t pattern;
    uint32_t        context_format, chroma;
    uint8_t         rop;
    uint32_t        beta, beta4, mono_color0;
} nv_ctx_state_t;

/* vid_nv_shape.c: the solid color and the vertices of lines and triangles,
   which the GDI class shares. */
typedef struct {
    uint32_t color, point;
    int32_t  line[3];
    int16_t  x[3], y[3];
    unsigned next_vertex, vertices;
} nv_shape_state_t;

/* vid_nv_gdi.c: the bitmap of a monochrome expansion streams in 32-bit
   words, which the class holds until they complete a row. */
#define NV_GDI_HELD_WORDS 64

typedef struct {
    uint32_t clip_min[2], clip_max[2];
    uint32_t color, background, position, size, out_size;
    unsigned     bit;  /* the bitmap's next bit to draw */
    nv_2d_mono_t held; /* the expansion the words held belong to */
    uint32_t     words[NV_GDI_HELD_WORDS]; /* from the one with `bit` on */
    unsigned     held_words;
} nv_gdi_state_t;

/* vid_nv_image.c: the stretched image of class 66h. */
typedef struct {
    nv_2d_cursor_t cursor; /* the point is in 12.4 fixed point, and out_size unused */
    uint32_t       clip_point, clip_size;
    int32_t        dx_du, dy_dv;
} nv_stretched_image_t;

/* vid_nv_image.c: the image cursor, which the texture upload shares. The
   pixels of an image stream in a word or two at a time; the class holds them,
   as they arrive, until they complete a row. */
#define NV_IMAGE_HELD_PIXELS 2048

typedef struct {
    nv_2d_cursor_t       cursor;
    uint32_t             low; /* the first word of a 64-bit pair */
    uint32_t             palette_offset, index_format;
    nv_stretched_image_t stretched;
    nv_2d_image_t        held_image;   /* where the pixels held of an image go */
    nv_2d_stretch_t      held_stretch; /* or of a stretched one */
    uint8_t              pixels[NV_IMAGE_HELD_PIXELS * 4];
    unsigned             held; /* pixels */
} nv_image_state_t;

/* vid_nv_tfc.c: texels stream in 64-bit packets, which the class holds
   until they complete a row. */
#define NV_TFC_HELD_PACKETS 512

typedef struct {
    uint32_t       clip[2], low;
    nv_2d_texels_t held; /* the upload the packets held belong to */
    uint64_t       packets[NV_TFC_HELD_PACKETS];
    unsigned       held_packets;
} nv_tfc_state_t;

/* vid_nv_blit.c: the destination's point, then the source's. */
typedef struct {
    uint32_t position[2];
} nv_blit_state_t;

/* vid_nv_scaled.c */
typedef struct {
    uint32_t clip_point, clip_size, output_point, output_size;
    uint32_t du_dx, dv_dy, input_size, input_format, input_offset;
} nv_scaled_state_t;

/* vid_nv_m2mf.c */
typedef struct {
    uint32_t offset[2], pitch[2], width, rows, format;
} nv_m2mf_state_t;

/* vid_nv_d3d.c: the gfx3d state a channel's Direct3D state translates to, but for the surfaces and texels a draw
   reaches, which each draw fills in, and what it was translated for. */
typedef struct {
    gfx3d_state_t state;
    uint32_t      texture_offset[2][GFX3D_MAX_LEVELS]; /* each level's from the texture's first texel */
    uint32_t      texture_bytes[2];
    uint32_t      color_format; /* SURFACE_FORMAT color format */
    uint8_t       units;        /* the textures bound, a bit each */
    uint8_t       multitexture; /* class 55h */
    uint8_t       drawable;     /* 0: the state draws nothing that gfx3d can */
    uint8_t       current;      /* no method changed the state since */
} nv_d3d_draw_t;

/* vid_nv_d3d.c */
typedef struct {
    nv4_triangle_state_t channel[32];
    nv_d3d_draw_t        draw[32];
} nv_d3d_state_t;

/* vid_nv_celsius.c: the gfx3d state a channel's Celsius state translates to, but for the surfaces and texels a draw
   reaches, which each draw fills in, and what it was translated for. */
typedef struct {
    gfx3d_state_t state;
    uint32_t      texture_offset[2][GFX3D_MAX_LEVELS]; /* each level's from the texture's first texel */
    uint64_t      texture_bytes[2];                    /* the bytes a texture reads */
    float         texture_size[2][2];                  /* what its coordinates are divided by */
    uint32_t      color_format;                        /* SURFACE_FORMAT color format */
    uint8_t       depth_bits;
    uint8_t       units;    /* the textures bound, a bit each */
    uint8_t       dma;      /* those of them DMA objects hold */
    uint8_t       texture_ok[2];
    uint8_t       drawable; /* 0: the state draws nothing gfx3d can */
    uint8_t       current;  /* no method changed the state since */
} nv10_celsius_draw_t;

/* vid_nv_celsius.c: the Celsius state of one channel. */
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
    nv10_celsius_draw_t draw;
} nv10_celsius_t;

/* vid_nv_celsius.c */
typedef struct {
    nv10_celsius_t channel[32];
    uint32_t       pipe_address;
} nv10_celsius_state_t;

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

/* vid_nv_pgraph.c: streamed image data a class module holds until its rows complete. */
typedef struct {
    void (*settle)(struct nv_t *d); /* draws what the module holds; NULL: nothing held */
    unsigned channel, subchannel;
    uint16_t first, last; /* the methods that add to it */
    uint32_t begin, end;  /* the PGRAPH addresses it writes */
} nv_held_stream_t;

typedef struct {
    /* vid_nv_pgraph.c */
    nv_held_stream_t held;
    uint32_t intr, intr_enable, ctx_control, ctx_user, access;
    uint32_t trap_addr, trap_data, notify, status, source;
    nv_notifier_t deferred_notifier;
    int notify_deferred;
    uint32_t fifo_stage_method, fifo_stage_data;
    uint32_t current[5], context[8][5];
    uint32_t context_valid, vertex_valid;
    uint32_t saved_words[NV10_GRAPH_SAVED_WORDS];

    nv10_tile_t          tile[NV10_TILE_COUNT]; /* vid_nv_pfb.c */
    nv_surface_state_t   surface;
    nv_ctx_state_t       ctx;
    nv_shape_state_t     shape;
    nv_gdi_state_t       gdi;
    nv_image_state_t     image;
    nv_tfc_state_t       tfc;
    nv_blit_state_t      blit;
    nv_scaled_state_t    scaled;
    nv_m2mf_state_t      m2mf;
    nv_d3d_state_t       d3d;
    nv10_celsius_state_t celsius;
} nv_graph_t;

enum {
    PVIDEO_BASE, PVIDEO_LIMIT, PVIDEO_LUMINANCE, PVIDEO_CHROMINANCE,
    PVIDEO_OFFSET, PVIDEO_SIZE_IN, PVIDEO_POINT_IN, PVIDEO_DS_DX,
    PVIDEO_DT_DY, PVIDEO_POINT_OUT, PVIDEO_SIZE_OUT, PVIDEO_FORMAT,
    PVIDEO_REG_COUNT
};

/* vid_nv_pvideo.c: the overlay's registers, and the active buffer as scanout composes it. */
typedef struct {
    uint32_t buffer[2][PVIDEO_REG_COUNT], active[PVIDEO_REG_COUNT];
    uint32_t intr, intr_enable, pending, scanning, stop, key, active_key;
    unsigned slot;
    int display, dirty;
    gfx3d_overlay_t composite;
    uint32_t        limit;    /* the last byte of the source it reads */
    int             drawable; /* the format and sizes show anything */
} nv10_pvideo_t;

/* vid_nv_cursor.c: the cursor as scanout composes it, and the svga cursor it describes. A cursor in instance memory
   reads its rows through `ramin`, whose 16-byte pages run down video memory. */
#define NV_CURSOR_RAMIN_PAGES 128

typedef struct {
    gfx3d_cursor_t composite;
    hwcursor_t     described;
    gfx3d_memory_t ramin;
    uint32_t       ramin_pages[NV_CURSOR_RAMIN_PAGES];
} nv10_cursor_t;

/* The color surface a 3D draw went to last, for a replay's frames. */
typedef struct {
    uint32_t offset, pitch;
    int      width, height;
    unsigned format; /* SURFACE_FORMAT color format; 0: nothing drawn */
} nv_gfx3d_frame_t;

/* What the textures of a Celsius draw read, for the batch its PGRAPH time joins. */
typedef struct {
    int      apart; /* every one bound is Morton-ordered in VRAM, at a range */
    unsigned count;
    uint64_t range[2][2];
} nv_gfx3d_texels_t;

/* The PGRAPH time of batched Celsius drawing: the batch's draws, what they cover, and their buffers, and what the
   batches completed cover, charged at the next synchronization. */
typedef struct {
    int              exists; /* Celsius drew in batches since the device started */
    unsigned         draws;
    gfx3d_coverage_t queued, done;
    const uint32_t  *pages; /* the tile map it draws through */
    gfx3d_buffer_t   color_buffer, depth_buffer;
    gfx3d_format_t   color_format;
    unsigned         depth_bits, depth_shift;
    int              depth_test, depth_write, stencil;
    uint8_t          stencil_write_mask;
    int              clip[4];
    uint64_t         color[2], depth[2]; /* the VRAM its colour and depth writes reach */
} nv_gfx3d_run_t;

/* A texture fetched from a DMA object, in memory of its own. Its bytes and the memory a draw samples them through
   are one block, so a held draw keeps its texture when a later draw fetches another. */
typedef struct {
    gfx3d_memory_t memory; /* over bytes, as many as the texture has */
    uint32_t       capacity;
    uint64_t       id; /* names its bytes for a renderer that keeps copies */
    uint8_t        bytes[];
} nv_gfx3d_staged_t;

/* The renderer behind vid_nv_gfx3d.c. */
typedef struct {
    gfx3d_memory_t    vram;     /* VRAM as PGRAPH addresses it, through the tile map of a chip that tiles */
    gfx3d_renderer_t *renderer; /* draws everything: 2D, Direct3D and Celsius */
    gfx3d_guard_t    *guard;    /* the CPU's accesses to VRAM the renderer may hold drawing over */
    uint32_t         *logical;  /* over tiled VRAM: the PGRAPH address of each VRAM block */
    int               host;     /* the renderer runs on a host GPU */
    int               holds;    /* it may hold drawing outside VRAM: on a host GPU, or on several threads */
    nv_gfx3d_run_t    run;
    nv_gfx3d_staged_t *staged[2], *fetch; /* each texture unit's DMA texture, and the bytes fetched last */
    uint64_t           staged_id;
    nv_gfx3d_staged_t **retired; /* DMA textures that held draws may still sample */
    unsigned          retired_count, retired_capacity;
    size_t            retired_bytes;
    nv_gfx3d_frame_t  target; /* the last 3D color target */
} nv_gfx3d_t;

#define NV_PGRAPH_BLOCKS 17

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
    uint32_t pbus_post[NV4_PBUS_POST_COUNT], strap, fb_boot, fb_config[2], fb_refctrl;
    uint32_t pbus_intr, pbus_intr_enable;
    uint32_t pmc_soft_intr;       /* PMC_INTR_0 bit 31 */
    int      crtc_unlocked;       /* SR06 */
    uint8_t  ar13;                /* AR13 as written: VGA scanout pans by it, extended scanout does not */
    uint32_t pramdac_video_intr, pramdac_video_intr_enable;
    uint32_t scanout_bandwidth;   /* the bytes a second scanout reads */
    nv3_state_t nv3;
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
    nv10_cursor_t cursor;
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
    int         software_3d; /* the board's "gpu" option is off: 3D draws in software */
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

/* vid_nv3.c */
extern const nv_chip_t nv3_chip;
extern const nv_chip_t nv3t_chip;
extern const nv_chip_t nv3_ct6730_chip;

/* vid_nv3_prm.c */
uint8_t                          nv3_rma_in(nv_t *d, uint16_t port);
void                             nv3_rma_out(nv_t *d, uint16_t port, uint8_t value);
extern const nv_register_block_t nv3_prm_registers;
extern const nv_register_block_t nv3_prma_registers;
extern const nv_register_block_t nv3_prmfb_registers;

/* vid_nv3_pfifo.c */
void                             nv3_pfifo_reset(nv_t *d);
void                             nv3_pfifo_pull(nv_t *d);
int                              nv3_pfifo_pending(const nv_t *d);
extern const nv_register_block_t nv3_pfifo_registers;
extern const nv_register_block_t nv3_user_registers;

/* vid_nv3_pgraph.c */
void                             nv3_pgraph_init(nv_t *d);
void                             nv3_pgraph_reset(nv_t *d);
int                              nv3_pgraph_accept(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method,
                                                   uint32_t data, uint32_t context);
void                             nv3_pgraph_submit(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method,
                                                   uint32_t data, uint32_t context);
uint32_t                         nv3_pgraph_get(const nv_t *d, uint32_t reg);
uint32_t                        *nv3_pgraph_reg(nv_t *d, uint32_t reg);
void                             nv3_pgraph_raise(nv_t *d, uint32_t intr);
void                             nv3_pgraph_charge(nv_t *d, uint64_t engine_cycles, uint64_t vram_bytes,
                                                   uint32_t unit);
void                             nv3_pgraph_notify(nv_t *d, uint32_t instance, unsigned slot, int interrupt);
uint64_t                         nv3_pgraph_now(nv_t *d);
void                             nv3_pgraph_service(nv_t *d);
void                             nv3_pgraph_timer(void *priv);
void                             nv3_pgraph_vblank(nv_t *d);
int                              nv3_pgraph_pending(const nv_t *d);
int                              nv3_pgraph_dma_pending(const nv_t *d);
int                              nv3_pgraph_vblank_pending(const nv_t *d);
nv3_dma_t                        nv3_dma_object(nv_t *d, uint32_t instance);
int                              nv3_dma_translate(nv_t *d, const nv3_dma_t *dma, uint32_t offset, int write,
                                                   uint32_t *address, int *vram);
extern const nv_register_block_t nv3_pgraph_registers;

/* vid_nv3_pme.c */
int                              nv3_pme_pending(const nv_t *d);
extern const nv_register_block_t nv3_pme_registers;

/* vid_nv3_classes.c */
void             nv3_classes_init(nv_t *d);
void             nv3_classes_reset(nv_t *d, int full);
void             nv3_classes_close(nv_t *d);
int              nv3_prep_draw(nv_t *d, uint32_t required, int noclip, uint32_t clear_after);
nv_2d_rect_t     nv3_clip_bounds(const nv_t *d, int canvas_only);
void             nv3_dma_read(nv_t *d, const nv3_dma_t *dma, uint32_t offset, uint8_t *dest, uint32_t size);
extern const nv_class_t nv3_beta_class, nv3_rop_class, nv3_chroma_class, nv3_plane_class, nv3_clip_class,
    nv3_pattern_class, nv3_rect_class, nv3_point_class, nv3_line_class, nv3_lin_class, nv3_triangle_class,
    nv3_gdi_class, nv3_m2mf_class, nv3_sifm_class, nv3_blit_class, nv3_ifc_class, nv3_bitmap_class, nv3_itm_class,
    nv3_sifc_class, nv3_zpoint_class, nv3_surface_class;

/* vid_nv4.c */
extern const nv_chip_t nv4_chip;
extern const nv_class_t *const nv4_classes[];
extern const nv_register_block_t *const nv4_bar0[];
extern const nv_engines_t nv4_engines;
extern const nv_interrupt_t nv4_pmc_interrupts[];

/* vid_nv10.c */
extern const nv_register_block_t *const nv10_bar0[];

/* vid_nv_device.c */
void *nv_device_init(const device_t *info, const nv_chip_t *chip);
void  nv_device_close(void *priv);
void  nv_device_reset(void *priv);
void  nv_device_speed_changed(void *priv);
void  nv_device_force_redraw(void *priv);
void  nv_device_update_mappings(nv_t *d);
uint32_t nv_bar0_read(nv_t *d, uint32_t offset, unsigned size);
void     nv_bar0_write(nv_t *d, uint32_t offset, uint32_t value, unsigned size);
uint8_t  nv_bar1_read(nv_t *d, uint32_t offset);
void     nv_bar1_write(nv_t *d, uint32_t offset, uint8_t value);

/* vid_nv_mmio.c */
void                             nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t                         nv_mmio_read(nv_t *d, uint32_t addr, unsigned size);
uint8_t                          nv_mmio_read_register(nv_t *d, uint32_t addr);
int                              nv_mmio_bytewise(const nv_t *d, uint32_t addr);
uint32_t                         nv_mmio_read_lanes(nv_t *d, uint32_t addr, unsigned size);
void                             nv_mmio_write_lanes(nv_t *d, uint32_t addr, uint32_t value, unsigned size);
void                             nv_mmio_init(nv_t *d);
extern const nv_register_block_t nv_pextdev_registers;

/* vid_nv_pci.c */
uint8_t                          nv_pci_read(int func, int addr, int len, void *priv);
uint32_t                         nv_pbus_read(nv_t *d, uint32_t addr, int completes);
int                              nv_pbus_pending(const nv_t *d);
void                             nv_pbus_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv_pci_write(int func, int addr, int len, uint8_t value, void *priv);
void                             nv_pci_capabilities(nv_t *d);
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
int                              nv_pfb_init(nv_t *d);
void                             nv_pfb_close(nv_t *d);
void                             nv_pfb_reset(nv_t *d);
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
extern const uint32_t nv4_vga_aliases[][2];
uint16_t nv_vga_alias(const nv_t *d, uint32_t addr);
uint8_t  nv4_rma_in(nv_t *d, uint16_t port);
void     nv4_rma_out(nv_t *d, uint16_t port, uint8_t value);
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
int                              nv_pramdac_video_pending(const nv_t *d);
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
int                              nv10_pvideo_source(const nv_t *d, uint32_t *start, uint32_t *size);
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
uint32_t                         nv_ramin_readl(nv_t *d, uint32_t offset);
uint32_t                         nv_ramht_lookup(nv_t *d, uint32_t ramht, unsigned channel, uint32_t handle);
extern const nv_register_block_t nv_ramin_registers;

/* vid_nv_bind.c */
void nv_bind_load(nv_t *d, unsigned subchannel, uint32_t data);
void nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value);
int  nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance);
int  nv10_bind_surface_2d(nv_t *d, unsigned subchannel, int swizzled, uint32_t instance);
int  nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance);
int  nv10_bind_operation(nv_t *d, unsigned subchannel, int operation, uint32_t data);

/* vid_nv_dma.c */
int            nv_dma_load(nv_t *d, unsigned instance, nv_dma_t *dma);
unsigned       nv_dma_span(nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address);
uint8_t        nv_dma_bus_readb(const nv_t *d, uint32_t address);
uint32_t       nv_dma_bus_readl(const nv_t *d, uint32_t address);
const uint8_t *nv_dma_system_ptr(const nv_t *d, uint32_t address, unsigned length);
void           nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length);
void           nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length);
int            nv_dma_read(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size);
int            nv_dma_notifier_address(nv_t *d, unsigned instance, unsigned slot, nv_notifier_t *notifier);
void           nv_dma_store_notifier(nv_t *d, const nv_notifier_t *notifier, uint16_t completion);
int            nv_dma_write_notifier(nv_t *d, unsigned instance, unsigned slot, uint16_t completion);

/* vid_nv_pgraph.c */
uint32_t                        *nv_pgraph_context(nv_t *d, unsigned subchannel);
uint32_t                        *nv_pgraph_object(nv_t *d, unsigned subchannel);
uint32_t                         nv_pgraph_valid(const nv_t *d);
void                             nv_pgraph_set_valid(nv_t *d, uint32_t clear, uint32_t set);
uint32_t                         nv_pgraph_vertex_valid(const nv_t *d);
void                             nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set);
unsigned                         nv_pgraph_channel(const nv_t *d);
void                             nv_pgraph_interrupt(nv_t *d, uint32_t intr);
void                             nv_pgraph_init(nv_t *d);
int                              nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data);
int                              nv10_pgraph_run_stage(nv_t *d);
int                              nv_pgraph_notify_armed(const nv_t *d);
int                              nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry);
void                             nv_pgraph_reset(nv_t *d);
int                              nv_pgraph_pending(const nv_t *d);
void                             nv_pgraph_finish_work(void *priv);
void                             nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes);
void                             nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes,
                                                         uint64_t count);
extern const nv_register_block_t nv_pgraph_registers;

/* vid_nv_held.c */
void nv_pgraph_hold(nv_t *d, unsigned subchannel, unsigned first, unsigned last, void (*settle)(nv_t *d));
void nv_pgraph_hold_bytes(nv_t *d, uint32_t begin, uint32_t end);
int  nv_pgraph_held_continues(const nv_t *d, unsigned channel, uint32_t entry);
void nv_pgraph_draw_held(nv_t *d);
void nv_pgraph_settle_over(nv_t *d, uint32_t address, uint32_t size);

/* Whether a class module holds streamed data. */
static inline int
nv_pgraph_holding(const nv_t *d)
{
    return d->graph.held.settle != NULL;
}

/* Draws the streamed data a class module holds, if any: what each host access and engine read checks first. */
static inline void
nv_pgraph_settle(nv_t *d)
{
    if (nv_pgraph_holding(d))
        nv_pgraph_draw_held(d);
}

/* vid_nv_ctx.c */
int                     nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data);
void                    nv_ctx_clip(const nv_t *d, nv_2d_rect_t *clip);
void                    nv_ctx_clip_3d(const nv_t *d, int32_t clip[4]);
void                    nv_ctx_set_clip_size(nv_t *d, uint32_t data);
void                    nv_ctx_combine(const nv_t *d, uint32_t context_a, nv_2d_combine_t *combine);
void                    nv_ctx_color_key(const nv_t *d, uint32_t context_a, unsigned bytes, nv_2d_key_t *key);
void                    nv_ctx_image(const nv_t *d, uint32_t context_a, nv_2d_image_t *image);
uint32_t                nv_ctx_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_ctx_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv_ctx_clip_class;
extern const nv_class_t nv_ctx_rop_class;
extern const nv_class_t nv_ctx_pattern_class, nv1_ctx_pattern_class;
extern const nv_class_t nv_ctx_chroma_class;
extern const nv_class_t nv1_ctx_beta_class;
extern const nv_class_t nv_ctx_beta4_class;

/* vid_nv_surface.c */
uint32_t                nv_surface_2d_bound_mask(const nv_t *d);
uint32_t                nv_surface_formats(const nv_t *d);
uint32_t                nv_surface_type(const nv_t *d);
void                    nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface);
void                    nv_surface_swizzled(const nv_t *d, unsigned bytes, nv_2d_surface_t *surface);
void                    nv_surface_set_pitch(nv_t *d, unsigned index, uint32_t pitch);
void                    nv_surface_set_offset(nv_t *d, unsigned index, uint32_t offset);
int                     nv_surface_flip_method(nv_t *d, unsigned base, unsigned method, uint32_t data);
void                    nv_surface_flip_increment(nv_t *d, uint32_t value);
uint32_t                nv_surface_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_surface_register_write(nv_t *d, uint32_t addr, uint32_t value);
int                     nv_surface_bind(nv_t *d, unsigned surface, unsigned expected,
                                        unsigned alignment_mask, uint32_t instance);
int                     nv_surface_3d_format(nv_t *d, uint32_t data);
extern const nv_class_t nv_surface_2d_class;
extern const nv_class_t nv10_surface_2d_class;
extern const nv_class_t nv_surface_swizzled_class;
extern const nv_class_t nv_surface_3d_class;
extern const nv_class_t nv10_surface_3d_class;

/* vid_nv_shape.c */
void                    nv_shape_fill(nv_t *d, const nv_class_t *cls, unsigned subchannel, nv_2d_fill_t *fill);
void                    nv_shape_set_color(nv_t *d, uint32_t color);
void                    nv_shape_set_point(nv_t *d, uint32_t point);
uint32_t                nv_shape_point(const nv_t *d);
uint32_t                nv_shape_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_shape_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv4_line_class;
extern const nv_class_t nv10_line_class;
extern const nv_class_t nv4_triangle_class;
extern const nv_class_t nv10_triangle_class;
extern const nv_class_t nv4_rect_class;
extern const nv_class_t nv10_rect_class;

/* vid_nv_gdi.c */
uint32_t                nv_gdi_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_gdi_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv4_gdi_class;
extern const nv_class_t nv10_gdi_class;

/* vid_nv_image.c */
nv_2d_cursor_t         *nv_image_cursor(nv_t *d);
extern const nv_class_t nv_iifc_class, nv4_iifc_class;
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
int  nv_target_surfaces(const nv_t *d, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                        nv4_triangle_target_t *target);
int  nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                       uint32_t offset, nv4_triangle_target_t *target);

/* vid_nv_d3d.c */
int                     nv_d3d_translate(const nv4_triangle_state_t *state, uint32_t color_format, unsigned units,
                                         int multitexture, nv_d3d_draw_t *draw);
extern const nv_class_t nv_d3d5_class;
extern const nv_class_t nv_d3d6_class;
extern const nv_class_t nv3_d3d0_class;

/* vid_nv_celsius.c */
int                     nv10_celsius_translate(const nv10_celsius_raster_t *raster, uint32_t color_format,
                                               unsigned depth_bits, unsigned units, nv10_celsius_draw_t *draw);
uint32_t                nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv10_celsius_class;
extern const nv_class_t nv15_celsius_class;

/* vid_nv_gfx3d.c */
gfx3d_backend_t nv_gfx3d_backend(int inputs, const char *setting);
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
void nv_gfx3d_compose_cursor(const nv_t *d, const gfx3d_cursor_t *cursor, int row, uint32_t *line, int left,
                             int right);
void nv_gfx3d_compose_overlay(const nv_t *d, const gfx3d_overlay_t *overlay, uint32_t limit, int y, uint32_t *line,
                              int left, int right);
void nv_gfx3d_cpu_access_held(const nv_t *d, uint32_t address, uint32_t size);
void nv_gfx3d_cpu_written_held(const nv_t *d, uint32_t address, uint32_t size);
void nv_gfx3d_read_instance(nv_t *d, uint32_t address);
void nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size);
void nv_gfx3d_tiling_changing(const nv_t *d);
void nv_gfx3d_tiling_changed(nv_t *d);
void nv_gfx3d_fill(const nv_t *d, const gfx3d_fill_t *fill);
void nv_gfx3d_blit(const nv_t *d, const gfx3d_blit_t *op);
void nv_gfx3d_blit_line(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk);
void nv_gfx3d_blit_triangle(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_vertex_t vertices[3]);
void nv_gfx3d_note_target(nv_t *d, const nv4_triangle_target_t *target);
gfx3d_coverage_t nv_gfx3d_draw(const nv_t *d, const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3],
                               float pixel_center);
uint8_t *nv_gfx3d_texture_fetch(nv_t *d, uint32_t size);
const gfx3d_memory_t *nv_gfx3d_texture_staged(nv_t *d, unsigned unit, uint32_t size, uint64_t *id);
int      nv_gfx3d_celsius_begin(nv_t *d, int dma);
uint64_t nv_gfx3d_celsius(nv_t *d, int batches, const gfx3d_state_t *state, const nv_gfx3d_texels_t *texels,
                          const nv10_celsius_primitive_t *primitive);
void nv_gfx3d_write_frames(nv_t *d, const char *prefix);

/* Whether the renderer may hold drawing over VRAM the CPU accesses. */
static inline int
nv_gfx3d_holds_vram(const nv_t *d)
{
    return d->gfx3d.holds;
}

/* The CPU is about to read or write `size` bytes of VRAM at `address`, after tiling, as the host does through BAR1:
   what the renderer drew there lands first. */
static inline void
nv_gfx3d_cpu_access(const nv_t *d, uint32_t address, uint32_t size)
{
    if (nv_gfx3d_holds_vram(d))
        nv_gfx3d_cpu_access_held(d, address, size);
}

/* The CPU wrote `size` bytes of VRAM at `address`, after tiling. */
static inline void
nv_gfx3d_cpu_written(const nv_t *d, uint32_t address, uint32_t size)
{
    if (nv_gfx3d_holds_vram(d))
        nv_gfx3d_cpu_written_held(d, address, size);
}

/* vid_nv_dvd.c */
extern const nv_class_t nv_dvd_class;
extern const nv_class_t nv10_dvd_class;

#endif
