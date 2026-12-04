/*
 * 86Box NVIDIA RIVA 128 (NV3) state and prototypes: the engines only NV3 has.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VIDEO_NV3_H
#define VIDEO_NV3_H

#include <stdint.h>
#include <86box/gfx3d.h>

struct nv_t;

#define NV3_BAR1_RAMIN 0xc00000u /* instance memory in BAR1 */

/* PGRAPH registers, from its base (400000h) */
enum {
    NV3_DEBUG_0          = 0x080,
    NV3_DEBUG_1          = 0x084,
    NV3_DEBUG_2          = 0x088,
    NV3_DEBUG_3          = 0x08c,
    NV3_INTR             = 0x100,
    NV3_INVALID          = 0x104,
    NV3_INTR_ENABLE      = 0x140,
    NV3_INVALID_ENABLE   = 0x144,
    NV3_CTX_SWITCH       = 0x180,
    NV3_CTX_CONTROL      = 0x190,
    NV3_CTX_USER         = 0x194,
    NV3_CTX_CACHE        = 0x1a0,
    NV3_VTX_X            = 0x400,
    NV3_VTX_Y            = 0x480,
    NV3_VTX_Z            = 0x580,
    NV3_X_MISC           = 0x500,
    NV3_Y_MISC           = 0x504,
    NV3_VALID            = 0x508,
    NV3_MISC32_0         = 0x50c,
    NV3_MISC24_0         = 0x510,
    NV3_XY_MISC_0        = 0x514,
    NV3_XY_MISC_1        = 0x518,
    NV3_XY_MISC_3        = 0x520,
    NV3_XY_CLIP          = 0x524,
    NV3_ICLIP_XMAX       = 0x534,
    NV3_ICLIP_YMAX       = 0x538,
    NV3_UCLIP_XMIN       = 0x53c,
    NV3_UCLIP_YMIN       = 0x540,
    NV3_UCLIP_XMAX       = 0x544,
    NV3_UCLIP_YMAX       = 0x548,
    NV3_MISC32_1         = 0x54c,
    NV3_SRC_CANVAS_MIN   = 0x550,
    NV3_SRC_CANVAS_MAX   = 0x554,
    NV3_DST_CANVAS_MIN   = 0x558,
    NV3_DST_CANVAS_MAX   = 0x55c,
    NV3_OCLIP_XMIN       = 0x560,
    NV3_OCLIP_YMIN       = 0x564,
    NV3_OCLIP_XMAX       = 0x568,
    NV3_OCLIP_YMAX       = 0x56c,
    NV3_MISC24_1         = 0x570,
    NV3_TLV_XY           = 0x5c0,
    NV3_TLV_UV           = 0x5c4,
    NV3_TLV_Z            = 0x5c8,
    NV3_TLV_COLOR        = 0x5cc,
    NV3_TLV_FOG_TRI      = 0x5d0,
    NV3_TLV_RHW          = 0x5d4,
    NV3_PATT_MONO_RGB0   = 0x600,
    NV3_PATT_MONO_A0     = 0x604,
    NV3_PATT_MONO_RGB1   = 0x608,
    NV3_PATT_MONO_A1     = 0x60c,
    NV3_PATT_MONO_BMP0   = 0x610,
    NV3_PATT_MONO_BMP1   = 0x614,
    NV3_PATTERN_SHAPE    = 0x618,
    NV3_BITMAP_COLOR_0   = 0x61c,
    NV3_ROP              = 0x624,
    NV3_CHROMA           = 0x62c,
    NV3_SURF_OFFSET      = 0x630,
    NV3_BETA             = 0x640,
    NV3_D3D0_CONFIG      = 0x644,
    NV3_SURF_PITCH       = 0x650,
    NV3_CTX_SWITCH_B     = 0x680,
    NV3_NOTIFY           = 0x684,
    NV3_CTX_SWITCH_I     = 0x688,
    NV3_CTX_SWITCH_C     = 0x68c,
    NV3_CLIPRECT_MIN0    = 0x690,
    NV3_CLIPRECT_MAX0    = 0x694,
    NV3_CLIPRECT_CTRL    = 0x6a0,
    NV3_FIFO             = 0x6a4,
    NV3_SURF_FORMAT      = 0x6a8,
    NV3_STATUS           = 0x6b0,
    NV3_TRAPPED_ADDR     = 0x6b4,
    NV3_TRAPPED_DATA     = 0x6b8,
    NV3_TRAPPED_INST     = 0x6bc,
    NV3_D3D0_ALPHA       = 0x6c8,
    NV3_DMA_INTR         = 0x1100,
    NV3_DMA_INTR_ENABLE  = 0x1140,
    NV3_DMA_FLAGS        = 0x1210,
    NV3_DMA_PTE          = 0x1230,
    NV3_DMA_PTE_TAG      = 0x1240,
    NV3_DMA_INST         = 0x1280,
    NV3_M2MF_LINE_COUNT  = 0x1290,
    NV3_DMA_LINEAR_LIMIT = 0x1400,
    NV3_DMA_OFFSET       = 0x1800, /* three, 10h apart */
    NV3_DMA_PITCH        = 0x1830,
    NV3_M2MF_FORMAT      = 0x1840
};

#define NV3_INTR_INVALID        (1u << 0)
#define NV3_INTR_CONTEXT_SWITCH (1u << 4)
#define NV3_INTR_VBLANK         (1u << 8)
#define NV3_INTR_NOTIFY         (1u << 28)
#define NV3_INVALID_METHOD      (1u << 0)
#define NV3_INVALID_DATA        (1u << 4)
#define NV3_INVALID_DOUBLE      (1u << 12)
#define NV3_INVALID_SWITCH      (1u << 16) /* a notify was pending at an object switch */
#define NV3_STATUS_BUSY         (1u << 0)
#define NV3_STATUS_NOTIFY       (1u << 8)

/* PGRAPH classes, as RAMHT contexts name them */
#define NV3_CLASS_BETA     0x01u
#define NV3_CLASS_ROP      0x02u
#define NV3_CLASS_CHROMA   0x03u
#define NV3_CLASS_PLANE    0x04u
#define NV3_CLASS_CLIP     0x05u
#define NV3_CLASS_PATTERN  0x06u
#define NV3_CLASS_RECT     0x07u
#define NV3_CLASS_POINT    0x08u
#define NV3_CLASS_LINE     0x09u
#define NV3_CLASS_LIN      0x0au
#define NV3_CLASS_TRI      0x0bu
#define NV3_CLASS_GDI      0x0cu
#define NV3_CLASS_M2MF     0x0du
#define NV3_CLASS_SIFM     0x0eu
#define NV3_CLASS_BLIT     0x10u
#define NV3_CLASS_IFC      0x11u
#define NV3_CLASS_BITMAP   0x12u
#define NV3_CLASS_ITM      0x14u
#define NV3_CLASS_SIFC     0x15u
#define NV3_CLASS_D3D0     0x17u
#define NV3_CLASS_ZPOINT   0x18u
#define NV3_CLASS_SURFACE  0x1cu

#define NV3_CACHE1_ENTRIES 64 /* at most */

/* vid_nv3_pfifo.c: the caches, the error log in RAMRO and the channel contexts in RAMFC, the DMA pusher feeding
   CACHE1. CACHE1's pointers are Gray codes. */
typedef struct {
    uint32_t wait_retry, intr, intr_enable, config_0;
    uint32_t ramht, ramfc, ramro, runout_put, runout_get;
    uint32_t caches, cache_error;
    uint32_t cache0_push0, cache0_channel, cache0_put, cache0_get, cache0_pull0;
    uint32_t cache0_context, cache0_address, cache0_data;
    uint32_t cache1_push0, cache1_push1, cache1_put, cache1_get, cache1_pull0, cache1_pull1;
    uint32_t cache1_context[8];
    uint32_t cache1_address[NV3_CACHE1_ENTRIES], cache1_data[NV3_CACHE1_ENTRIES];
    uint32_t cache1_dma[9]; /* 3218h-3238h: DMA state, control, count, get, target, TLB tag and PTE, page table */
    int      cache1_runout; /* the current channel ran out into RAMRO */
} nv3_fifo_t;

/* A DMA object: its instance, flags and limit; ok unless the instance is 0. */
typedef struct {
    uint32_t instance, flags, limit;
    int      ok;
} nv3_dma_t;

/* A notifier PGRAPH writes once its work completes. */
typedef struct {
    uint32_t instance;
    unsigned slot;
    int      interrupt;
} nv3_completion_t;

/* vid_nv3_pgraph.c: the register file, and work that takes guest time: PGRAPH is busy until `deadline` and holds
   the notifiers of its work until then. */
typedef struct {
    uint32_t         regs[0x800];
    uint32_t         previous_context; /* CTX_SWITCH before the current method's object switch */
    unsigned         vertices;         /* since the start of a polyline or mesh */
    int              line_end;         /* a LINE or LINE32 pair ended in vertex 1 */
    uint64_t         deadline;         /* ns; 0: idle */
    uint32_t         busy;             /* STATUS bits */
    nv3_completion_t completions[2];   /* a method may complete an M2MF buffer and its object */
    unsigned         completion_count;
    double           now; /* ns of guest time */
    uint64_t         now_tsc;
    int              untimed; /* the work takes no time, as tests run it */
} nv3_graph_t;

/* vid_nv3_classes.c: how an image streams in: its pixels, or its bits, at the cursor (cx, cy) of w_in x h_in from
   (x, y), those inside w_out drawn; a stretched image is held whole until its last pixel. */
enum {
    NV3_IMAGE_NONE,
    NV3_IMAGE_COLOR,
    NV3_IMAGE_MONO_TRANSPARENT,
    NV3_IMAGE_MONO_OPAQUE,
    NV3_IMAGE_STRETCHED
};

typedef struct {
    unsigned  kind;
    int       x, y;
    int       w_in, h_in, w_out, h_out;
    int       cx, cy;
    int       noclip;
    int32_t   dx_du, dy_dv; /* stretched: 12.20 */
    int32_t   fx, fy;       /* and 12.4 */
    uint32_t *pixels;
    unsigned  pixel_count, pixel_capacity;
} nv3_image_t;

/* The parameters of the classes that reach memory, which have no registers of their own. */
typedef struct {
    uint32_t out_point, out_size, du_dx, dv_dy;
    uint32_t src_size, src_pitch, src_offset[3], src_point;
    uint32_t itm_point, itm_size, itm_pitch;
} nv3_transfer_t;

/* vid_nv_d3d.c: the gfx3d state of D3D0 (class 17h) but for its surfaces and texels, translated again when a
   register it comes from changes. */
typedef struct {
    gfx3d_state_t state;
    uint32_t      source[6]; /* D3D0_CONFIG, D3D0_ALPHA, the texture format, the fog colour, DEBUG_3, CTX_SWITCH */
    int           current;
    uint32_t      texture_bytes;
    uint32_t      level_offset[GFX3D_MAX_LEVELS]; /* from the texture's first texel */
} nv3_d3d_t;

typedef struct {
    uint32_t       color0; /* the bitmap and GDI colour 0 as written */
    nv3_image_t    image;
    nv3_transfer_t transfer;
} nv3_classes_t;

/* NV3's own engines; PRM and PME are register files the driver and BIOS keep values in. */
typedef struct {
    uint32_t      prm[0x400]; /* PRM, 4000h-4FFFh */
    uint32_t      pme[0x400]; /* PME, 200000h-200FFFh; 200100h is its interrupt, 200140h the enable */
    nv3_fifo_t    fifo;
    nv3_graph_t   graph;
    nv3_classes_t classes;
    nv3_d3d_t     d3d;
} nv3_state_t;

#endif
