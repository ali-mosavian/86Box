/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Voodoo Graphics, 2, Banshee, 3 emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          leilei
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#ifndef VIDEO_VOODOO_COMMON_H
#define VIDEO_VOODOO_COMMON_H

#include <86box/vid_voodoo_cfg.h>
#include <86box/vid_voodoo_dac.h>
#include <86box/vid_voodoo_timing.h>

/* The device option that answers the status register, the command FIFO pointers and the swap count in chip time
   (vid_voodoo_timing.c). Off by default, as it costs the host time and the guest then waits as long as on the chip. */
#define VOODOO_CHIP_TIMING_CONFIG                                                                                    \
    {                                                                                                                \
        .name = "chip_timing", .description = "Accurate chip timing", .type = CONFIG_BINARY, .default_string = NULL, \
        .default_int = 0, .file_filter = NULL, .spinner = { 0 }, .selection = { { 0 } }, .bios = { { 0 } }           \
    }

#ifdef CLAMP
#    undef CLAMP
#endif

#define CLAMP(x)        (((x) < 0) ? 0 : (((x) > 0xff) ? 0xff : (x)))
#define CLAMP16(x)      (((x) < 0) ? 0 : (((x) > 0xffff) ? 0xffff : (x)))

#define LOD_MAX         8

#define TEX_DIRTY_SHIFT 10

#define TEX_CACHE_MAX   64

enum {
    VOODOO_1 = 0,
    VOODOO_SB50,
    VOODOO_2,
    VOODOO_BANSHEE,
    VOODOO_3
};

enum {
    VOODOO_GENERIC = 0,
    VOODOO_DIAMOND_MONSTER_3D,
    VOODOO_DIAMOND_MONSTER_3D_2
};

typedef union int_float {
    uint32_t i;
    float    f;
} int_float;

typedef struct rgbvoodoo_t {
    uint8_t b;
    uint8_t g;
    uint8_t r;
    uint8_t pad;
} rgbvoodoo_t;
typedef struct rgba8_t {
    uint8_t b;
    uint8_t g;
    uint8_t r;
    uint8_t a;
} rgba8_t;

typedef union rgba_u {
    struct
    {
        uint8_t b;
        uint8_t g;
        uint8_t r;
        uint8_t a;
    } rgba;
    uint32_t u;
} rgba_u;

#define FIFO_SIZE       65536
#define FIFO_MASK       (FIFO_SIZE - 1)
#define FIFO_ENTRY_SIZE (1 << 31)

#define FIFO_ENTRIES    (voodoo->fifo_write_idx - voodoo->fifo_read_idx)
#define FIFO_FULL       ((voodoo->fifo_write_idx - voodoo->fifo_read_idx) >= FIFO_SIZE - 4)
#define FIFO_EMPTY      voodoo_fifo_empty(voodoo)

#define VOODOO_BUF_FRONT   0
#define VOODOO_BUF_BACK    1
#define VOODOO_BUF_AUX     2
#define VOODOO_BUF_UNKNOWN 3
#define VOODOO_BUF_COUNT   4
#define VOODOO_BUF_NONE    0xff

#define VOODOO_PENDING_FB_WRITES(v, b) ((int) ((v)->queued_fb_writes_buf[b] - (v)->done_fb_writes_buf[b]))
#define VOODOO_PENDING_DRAW_CMDS(v, b) ((int) ((v)->queued_draw_cmds_buf[b] - (v)->done_draw_cmds_buf[b]))

#define FIFO_TYPE       0xff000000
#define FIFO_ADDR       0x00ffffff

enum {
    FIFO_INVALID      = (0x00 << 24),
    FIFO_WRITEL_REG   = (0x01 << 24),
    FIFO_WRITEW_FB    = (0x02 << 24),
    FIFO_WRITEL_FB    = (0x03 << 24),
    FIFO_WRITEL_TEX   = (0x04 << 24),
    FIFO_WRITEL_2DREG = (0x05 << 24)
};

/* The pixel counters, in the order of their registers, fbiPixelsIn to fbiPixelsOut (SST-1 spec 5.31 to 5.35). */
enum {
    VOODOO_PIXELS_IN,
    VOODOO_CHROMA_FAIL,
    VOODOO_Z_FAIL,
    VOODOO_A_FAIL,
    VOODOO_PIXELS_OUT,
    VOODOO_PIXEL_COUNTERS
};

/* The set of pixel counters the FIFO thread adds to, after the render threads' four. */
#define VOODOO_FIFO_COUNTERS 4

#define PARAM_SIZE       1024
#define PARAM_MASK       (PARAM_SIZE - 1)
#define PARAM_ENTRY_SIZE (1 << 31)

/* On ARM64, params/busy fields are cache-line padded to prevent false sharing
   between render threads. These accessors hide the .value indirection. */
#if (defined __aarch64__ || defined _M_ARM64)
#define PARAMS_READ_IDX(v, x)       ((v)->params_read_idx[x].value)
#define PARAMS_WRITE_IDX(v)         ((v)->params_write_idx.value)
#define RENDER_VOODOO_BUSY(v, x)    ((v)->render_voodoo_busy[x].value)
#else
#define PARAMS_READ_IDX(v, x)       ((v)->params_read_idx[x])
#define PARAMS_WRITE_IDX(v)         ((v)->params_write_idx)
#define RENDER_VOODOO_BUSY(v, x)    ((v)->render_voodoo_busy[x])
#endif

#define PARAM_ENTRIES(x) (PARAMS_WRITE_IDX(voodoo) - PARAMS_READ_IDX(voodoo, x))
#define PARAM_FULL(x)    ((PARAMS_WRITE_IDX(voodoo) - PARAMS_READ_IDX(voodoo, x)) >= PARAM_SIZE)
#define PARAM_EMPTY(x)   (PARAMS_READ_IDX(voodoo, x) == PARAMS_WRITE_IDX(voodoo))

typedef struct
{
    uint32_t addr_type;
    uint32_t val;
    uint8_t  target_buf;
    uint8_t  pad[3];
} fifo_entry_t;

typedef struct voodoo_params_t {
    int command;

    int32_t vertexAx;
    int32_t vertexAy;
    int32_t vertexBx;
    int32_t vertexBy;
    int32_t vertexCx;
    int32_t vertexCy;

    uint32_t startR;
    uint32_t startG;
    uint32_t startB;
    uint32_t startZ;
    uint32_t startA;

    int32_t dBdX;
    int32_t dGdX;
    int32_t dRdX;
    int32_t dAdX;
    int32_t dZdX;

    int32_t dBdY;
    int32_t dGdY;
    int32_t dRdY;
    int32_t dAdY;
    int32_t dZdY;

    int64_t startW;
    int64_t dWdX;
    int64_t dWdY;

    struct
    {
        int64_t startS;
        int64_t startT;
        int64_t startW;
        int64_t p1;
        int64_t dSdX;
        int64_t dTdX;
        int64_t dWdX;
        int64_t p2;
        int64_t dSdY;
        int64_t dTdY;
        int64_t dWdY;
        int64_t p3;
    } tmu[2];

    uint32_t color0;
    uint32_t color1;

    uint32_t fbzMode;
    uint32_t fbzColorPath;

    uint32_t    fogMode;
    rgbvoodoo_t fogColor;
    struct
    {
        uint8_t fog;
        uint8_t dfog;
    } fogTable[64];

    uint32_t alphaMode;

    uint32_t zaColor;

    int      chromaKey_r;
    int      chromaKey_g;
    int      chromaKey_b;
    uint32_t chromaKey;

    uint32_t textureMode[2];
    uint32_t tLOD[2];

    uint32_t texBaseAddr[2];
    uint32_t texBaseAddr1[2];
    uint32_t texBaseAddr2[2];
    uint32_t texBaseAddr38[2];

    uint32_t tex_base[2][LOD_MAX + 2];
    uint32_t tex_end[2][LOD_MAX + 2];
    int      tex_width[2];
    int      tex_w_mask[2][LOD_MAX + 2];
    int      tex_w_nmask[2][LOD_MAX + 2];
    int      tex_h_mask[2][LOD_MAX + 2];
    int      tex_shift[2][LOD_MAX + 2];
    int      tex_lod[2][LOD_MAX + 2];
    int      tex_entry[2];
    int      detail_max[2];
    int      detail_bias[2];
    int      detail_scale[2];

    uint32_t draw_offset;
    uint32_t aux_offset;

    int tformat[2];

    int clipLeft;
    int clipRight;
    int clipLowY;
    int clipHighY;
    int clipLeft1;
    int clipRight1;
    int clipLowY1;
    int clipHighY1;

    int sign;

    uint32_t front_offset;

    uint32_t swapbufferCMD;

    uint32_t stipple;

    int col_tiled;
    int aux_tiled;
    int row_width;
    int aux_row_width;
} voodoo_params_t;

/*The detail bias of tDetail, a signed 6-bit LOD, as an 8.8 LOD*/
static inline int
voodoo_detail_bias(const voodoo_params_t *params, int tmu)
{
    return ((params->detail_bias[tmu] ^ 0x20) - 0x20) * 256;
}

typedef struct texture_t {
    uint32_t   base;
    uint32_t   layout; /* what of tLOD and textureMode its decode read */
    ATOMIC_INT refcount;
    ATOMIC_INT refcount_r[4];
    int        is16;
    uint32_t   lookup; /* the checksum of the palette or NCC table its texels decoded through */
    uint32_t   level_base[LOD_MAX + 1]; /* where each level it decoded lay */
    uint32_t   addr_start[4];
    uint32_t   addr_end[4];
    uint32_t  *data;
    uint64_t   id; /* new each time data is decoded */
} texture_t;

typedef struct vert_t {
    float sVx;
    float sVy;
    float sRed;
    float sGreen;
    float sBlue;
    float sAlpha;
    float sVz;
    float sWb;
    float sW0;
    float sS0;
    float sT0;
    float sW1;
    float sS1;
    float sT1;
} vert_t;

typedef struct clip_t {
    int x_min;
    int x_max;
    int y_min;
    int y_max;
} clip_t;

typedef struct voodoo_t {
    mem_mapping_t mapping;

    int pci_enable;

    uint8_t      pci_slot;
    voodoo_cfg_t cfg; /* Voodoo Graphics, Voodoo2 */

    voodoo_dac_t dac; /* Voodoo Graphics, Voodoo2 */

    float    pixel_clock;
    uint64_t line_time;

    voodoo_params_t params;

    uint32_t fbiInit0;
    uint32_t fbiInit1;
    uint32_t fbiInit2;
    uint32_t fbiInit3;
    uint32_t fbiInit4;
    uint32_t fbiInit5;
    uint32_t fbiInit6;
    uint32_t fbiInit7; /*Voodoo 2*/
    uint32_t intrCtrl;

    /*Voodoo 2 board ID straps, read back through fbiInit5 bits 8:5 and
      fbiInit7 bit 0; read-only, independent of fbiInit writes. OEM drivers
      (Diamond Monster 3D II = 8) gate on this.*/
    uint32_t board_id;

    uint32_t initEnable;

    uint32_t lfbMode;

    uint32_t memBaseAddr;

    int_float fvertexAx;
    int_float fvertexAy;
    int_float fvertexBx;
    int_float fvertexBy;
    int_float fvertexCx;
    int_float fvertexCy;

    uint32_t front_offset;
    uint32_t back_offset;

    uint32_t fb_read_offset;
    uint32_t fb_write_offset;

    int row_width;
    int aux_row_width;
    int block_width;

    int col_tiled;
    int aux_tiled;

    uint8_t  *fb_mem;
    uint8_t  *tex_mem[2];
    uint16_t *tex_mem_w[2];

    int rgb_sel;

    uint32_t trexInit0[2];
    uint32_t trexInit1[2];

    uint32_t tmuConfig;

    mutex_t *swap_mutex;
    uint32_t swaps_written; /* swapbufferCMD writes, or Banshee's swapPending; less timing.swaps, the swaps pending */
    uint32_t swaps_shown;   /* swaps the display has made */

    int        disp_buffer;
    int        draw_buffer;
    pc_timer_t timer;

    int     line;
    svga_t *svga;

    uint32_t backPorch;
    uint32_t videoDimensions;
    uint32_t hSync;
    uint32_t vSync;

    int h_total;
    int v_total;
    int v_disp;
    int h_disp;
    int v_retrace;

    struct {
        uint32_t y[4];
        uint32_t i[4];
        uint32_t q[4];
    } nccTable[2][2];

    rgba_u palette[2][256];

    rgba_u   ncc_lookup[2][2][256];
    uint32_t ncc_checksum[2][2]; /* of each ncc_lookup table */
    int      ncc_dirty[2];

    thread_t *fifo_thread;
    thread_t *render_thread[4];
    event_t  *wake_fifo_thread;
    event_t  *wake_main_thread;
    event_t  *fifo_not_full_event;
    /* Held by whichever thread runs FIFO entries, so they run one thread at
       a time and in order; the CPU thread takes it to drain the FIFO itself
       when an access must see every queued write. */
    mutex_t  *fifo_mutex;
    event_t  *render_not_full_event[4];
    event_t  *wake_render_thread[4];

    int voodoo_busy;
#if (defined __aarch64__ || defined _M_ARM64)
    /* Each render_voodoo_busy entry is on its own 128-byte cache line to
       prevent false sharing between render threads on Apple Silicon. */
    struct {
        int value;
        char pad[128 - sizeof(int)];
    } render_voodoo_busy[4];
#else
    int render_voodoo_busy[4];
#endif

    int render_threads;
    int odd_even_mask;

    int pixel_count[4];
    int texel_count[4];
    int tri_count;
    int frame_count;
    int pixel_count_old[4];
    int texel_count_old[4];
    int wr_count;
    int rd_count;
    int tex_count;

    uint32_t swap_offset;
    int      swap_pending;
    /* an immediate swap of a buffer gfx3d draws: shown from the next retrace, when its read-back lands; under
       swap_mutex, as the swap state is */
    uint32_t flip_offset;
    int      flip_pending;

    int bilinear_enabled;
    int dithersub_enabled;

    int      fb_size;
    uint32_t fb_mask;

    int      texture_size;
    uint32_t texture_mask;

    int dual_tmus;
    int type;

    fifo_entry_t fifo[FIFO_SIZE];
    ATOMIC_INT   fifo_read_idx;
    ATOMIC_INT   fifo_write_idx;
    /* LFB writes and draw commands queued for each buffer, and how many of
       them have run. The CPU thread alone counts them in and whoever holds
       fifo_mutex counts them out, so no update is lost; queued - done is
       what is still pending. */
    ATOMIC_UINT  queued_fb_writes_buf[VOODOO_BUF_COUNT];
    ATOMIC_UINT  done_fb_writes_buf[VOODOO_BUF_COUNT];
    ATOMIC_UINT  queued_draw_cmds_buf[VOODOO_BUF_COUNT];
    ATOMIC_UINT  done_draw_cmds_buf[VOODOO_BUF_COUNT];

    voodoo_params_t params_buffer[PARAM_SIZE];
#if (defined __aarch64__ || defined _M_ARM64)
    /* Each params index is on its own 128-byte cache line to prevent false
       sharing between render threads and the FIFO/CPU thread. */
    struct {
        ATOMIC_INT value;
        char       pad[128 - sizeof(ATOMIC_INT)];
    } params_read_idx[4];
    struct {
        ATOMIC_INT value;
        char       pad[128 - sizeof(ATOMIC_INT)];
    } params_write_idx;
#else
    ATOMIC_INT      params_read_idx[4];
    ATOMIC_INT      params_write_idx;
#endif

    uint32_t   cmdfifo_base;
    uint32_t   cmdfifo_end;
    uint32_t   cmdfifo_size;
    int        cmdfifo_rp;
    int        cmdfifo_ret_addr;
    int        cmdfifo_in_sub;
    int        cmdfifo_in_agp;
    ATOMIC_INT cmdfifo_depth_rd;
    ATOMIC_INT cmdfifo_depth_wr;
    ATOMIC_INT cmdfifo_enabled;
    uint32_t   cmdfifo_amin;
    uint32_t   cmdfifo_amax;
    int        cmdfifo_holecount;

    uint32_t   cmdfifo_base_2;
    uint32_t   cmdfifo_end_2;
    uint32_t   cmdfifo_size_2;
    int        cmdfifo_rp_2;
    int        cmdfifo_ret_addr_2;
    int        cmdfifo_in_sub_2;
    int        cmdfifo_in_agp_2;
    ATOMIC_INT cmdfifo_depth_rd_2;
    ATOMIC_INT cmdfifo_depth_wr_2;
    ATOMIC_INT cmdfifo_enabled_2;
    uint32_t   cmdfifo_amin_2;
    uint32_t   cmdfifo_amax_2;
    int        cmdfifo_holecount_2;

    ATOMIC_UINT cmd_status, cmd_status_2;

    /* The command FIFOs' words as sequence numbers that never reset: fetched by the FIFO thread, made fetchable by
       the CPU thread (on the far side of timing, so the two threads write apart), and whether the FIFO thread waits
       for more of a packet with all of them fetched. */
    ATOMIC_UINT cmdfifo_fetched[2];
    ATOMIC_INT  cmdfifo_waiting[2];
    uint32_t    cmdfifo_untold[2]; /* words fetched, timing not yet told of: see voodoo_cmdfifo_tell() */

    /* Chip time, a device option: what the guest reads follows the chip's clock, timing's schedule of what the FIFO
       thread decodes. Without it, it follows the host's threads, and a swap is due once more retraces than its
       interval have passed since the last swap shown. */
    int             chip_timing;
    int             retraces;
    int             swap_interval;
    uint32_t        queued_at_read; /* the PCI FIFO entries and command FIFO words queued at the guest's last read */
    voodoo_timing_t timing;
    uint32_t        cmdfifo_published[2];
    uint32_t        clock_hz;       /* the core clock */
    uint64_t        clock_usec;     /* TIMER_USEC the chip's rates were taken at */
    event_t        *timing_event;   /* the FIFO thread published units, for a CPU thread waiting on them */
    ATOMIC_INT      timing_waiting; /* a CPU thread waits on timing_event */

    uint32_t     sSetupMode;
    vert_t       verts[4];
    unsigned int vertex_ages[3];
    unsigned int vertex_next_age;
    int          num_verticies;
    int          cull_pingpong;

    int flush;

    int scrfilter;
    int scrfilterEnabled;
    int scrfilterThreshold;
    int scrfilterThresholdOld;

    uint32_t last_write_addr;

    /* the pixel counters: a set for each render thread and one for what the FIFO thread draws, which only that
       thread adds to; voodoo_pixel_counter() sums them */
    uint32_t pixel_counters[VOODOO_FIFO_COUNTERS + 1][VOODOO_PIXEL_COUNTERS];
    uint32_t triangles_out; /* the triangles the FIFO thread handed the walker (fbiTrianglesOut) */

    uint32_t bltSrcBaseAddr;
    uint32_t bltDstBaseAddr;
    int      bltSrcXYStride;
    int      bltDstXYStride;
    uint32_t bltSrcChromaRange;
    uint32_t bltDstChromaRange;
    int      bltSrcChromaMinR;
    int      bltSrcChromaMinG;
    int      bltSrcChromaMinB;
    int      bltSrcChromaMaxR;
    int      bltSrcChromaMaxG;
    int      bltSrcChromaMaxB;
    int      bltDstChromaMinR;
    int      bltDstChromaMinG;
    int      bltDstChromaMinB;
    int      bltDstChromaMaxR;
    int      bltDstChromaMaxG;
    int      bltDstChromaMaxB;

    int bltClipRight;
    int bltClipLeft;
    int bltClipHighY;
    int bltClipLowY;

    int      bltSrcX;
    int      bltSrcY;
    int      bltDstX;
    int      bltDstY;
    int      bltSizeX;
    int      bltSizeY;
    int      bltRop[4];
    uint16_t bltColorFg;
    uint16_t bltColorBg;

    uint32_t bltCommand;

    uint32_t leftOverlayBuf;

    struct {
        int dst_x;
        int dst_y;
        int cur_x;
        int size_x;
        int size_y;
        int x_dir;
        int y_dir;
        int dst_stride;
        /* the pixels of the row under way that are not drawn yet, the last of them at cur_x - 1 */
        int      held;
        uint16_t row[2048];
    } blt;

    struct {
        uint32_t regs[0x80 >> 2]; /* 0x00-0x7c as last written, which reads give back */
        uint32_t bresError0;
        uint32_t bresError1;
        uint32_t colorBack;
        uint32_t colorFore;
        uint32_t command;
        uint32_t commandExtra;
        uint32_t dstBaseAddr;
        uint32_t dstFormat;
        uint32_t dstSize;
        uint32_t dstXY;
        uint32_t lineStipple;
        uint32_t srcBaseAddr;
        uint32_t srcFormat;
        uint32_t srcSize;
        uint32_t srcXY;

        uint32_t colorPattern[64];

        uint32_t colorPattern8[64];
        uint32_t colorPattern16[64];
        uint32_t colorPattern24[64];
        int      cur_y;
        uint32_t dstBaseAddr_tiled;
        uint32_t dstColorkeyMin;
        uint32_t dstColorkeyMax;
        int      dstSizeX;
        int      dstSizeY;
        int      dstX;
        int      dstY;
        int      dst_stride;
        int      patoff_x;
        int      patoff_y;
        uint8_t  rops[4];
        uint32_t srcBaseAddr_tiled;
        uint32_t srcColorkeyMin;
        uint32_t srcColorkeyMax;
        int      srcSizeX;
        int      srcSizeY;
        int      srcX;
        int      srcY;
        int      src_stride;

        /*Polyfill coordinates*/
        int lx[2];
        int rx[2];
        int ly[2];
        int  ry[2];

        /*Polyfill state*/
        int error[2];
        int dx[2];
        int dy[2];
        int x_inc[2]; /*y_inc is always 1 for polyfill*/
        int lx_cur;
        int rx_cur;

        clip_t clip[2];

        uint8_t host_data[16384];
        int     host_data_count;
        /* a host blit's complete rows that wait to be drawn as one blit: how many, the destination row of the
           first, the pixel of a row's bytes its first pixel is, and a row's bytes */
        int     host_rows;
        int     host_rows_y;
        int     host_rows_x;
        int     host_rows_pitch;
        uint8_t host_rows_data[8192];
        int     host_data_size_src;
        int     host_data_size_dest;
        int     src_stride_src;
        int     src_stride_dest;

        int line_pix_pos;
        int line_bit_pos;
        int line_rep_cnt;
        int line_bit_mask_size;
    } banshee_blt;

    struct {
        uint32_t vidOverlayStartCoords;
        uint32_t vidOverlayEndScreenCoords;
        uint32_t vidOverlayDudx;
        uint32_t vidOverlayDudxOffsetSrcWidth;
        uint32_t vidOverlayDvdy;
        uint32_t vidOverlayDvdyOffset;
#if 0
        uint32_t vidDesktopOverlayStride;
#endif

        int start_x;
        int start_y;
        int end_x;
        int end_y;
        int size_x;
        int size_y;
        int overlay_bytes;

        unsigned int src_y;
    } overlay;

    rgbvoodoo_t clutData[33];
    int         clutData_dirty;
    rgbvoodoo_t clutData256[256];
    uint32_t    clut_ramp[256]; /* clutData256 as XRGB8888, the ramp scan-out shows the front buffer through */

    uint8_t dirty_line[2048];
    int     dirty_line_low;
    int     dirty_line_high;

    int fb_write_buffer;
    int fb_draw_buffer;
    int buffer_cutoff;
    int queued_disp_buffer;
    int queued_draw_buffer;
    int queued_fb_write_buffer;
    int queued_fb_draw_buffer;
    uint32_t queued_lfbMode;
    uint32_t queued_fbzMode;

    uint32_t tile_base;
    uint32_t tile_stride;
    int      tile_stride_shift;
    int      tile_x;
    int      tile_x_real;

    int y_origin_swap;

    int read_time;
    int write_time;
    int burst_time;

    pc_timer_t wake_timer;

    /* screen filter tables */
    uint8_t  thefilter[256][256];
    uint8_t  thefilterg[256][256];
    uint8_t  thefilterb[256][256];
    uint16_t purpleline[256][3];

    texture_t texture_cache[2][TEX_CACHE_MAX];
    int                    gpu_renderer; /* the config asks for triangles on the host GPU */
    struct voodoo_gfx3d_t *gfx3d;        /* draws them there; NULL: the renderer here does */
    uint64_t  texture_ids; /* the last texture_t id given */
    uint8_t   texture_present[2][16384];
    int       texture_last_removed;

    uint32_t palette_checksum[2];
    int      palette_dirty[2];

    uint64_t time;
    int      render_time[4];
    uint64_t fifo_full_waits;
    uint64_t fifo_full_wait_ticks;
    uint64_t fifo_full_spin_checks;
    uint64_t fifo_empty_waits;
    uint64_t fifo_empty_wait_ticks;
    uint64_t fifo_empty_spin_checks;
    uint64_t render_waits;
    uint64_t render_wait_ticks;
    uint64_t render_wait_spin_checks;
    uint64_t readl_fb_count;
    uint64_t readl_fb_sync_count;
    uint64_t readl_fb_nosync_count;
    uint64_t readl_fb_relaxed_count;
    uint64_t readl_fb_sync_buf[3];
    uint64_t readl_fb_nosync_buf[3];
    uint64_t readl_fb_relaxed_buf[3];
    uint64_t readl_reg_count;
    uint64_t readl_tex_count;
    int      wait_stats_enabled;
    int      wait_stats_explicit;
    int      lfb_relax_enabled;
    int      lfb_relax_full;
    int      lfb_relax_ignore_cmdfifo;
    int      lfb_relax_ignore_draw;
    int      lfb_relax_ignore_fb_writes;
    int      lfb_relax_front_sync;

    int      force_blit_count;
    int      can_blit;
    int      override; /* Pass-through on a primary display that is not an svga_t */
    mutex_t *force_blit_mutex;

    int   use_recompiler;
    void *codegen_data;

    /* JIT cache state -- per-instance to avoid races between render threads */
    int jit_last_block[4];
    uint64_t jit_generation[4];
    struct voodoo_set_t *set;

    uint32_t launch_pending;

    uint8_t fifo_thread_run;
    uint8_t render_thread_run[4];

    uint32_t vram_max;

    uint8_t *vram;
    uint8_t *changedvram;

    void   *priv;
    uint8_t monitor_index;
} voodoo_t;

/* A pixel counter's register: what every thread has counted, held to its 24 bits. */
static inline uint32_t
voodoo_pixel_counter(const voodoo_t *voodoo, int counter)
{
    uint32_t sum = 0;

    for (int set = 0; set <= VOODOO_FIFO_COUNTERS; set++)
        sum += voodoo->pixel_counters[set][counter];
    return sum & 0xffffff;
}

/* How far apart the colour buffers of a Voodoo Graphics or Voodoo2 are: fbiInit2's buffer offset, in 4 KB pages. */
static inline uint32_t
voodoo_buffer_spacing(const voodoo_t *voodoo)
{
    return ((voodoo->fbiInit2 >> 11) & 511) * 4096;
}

/* The buffer the monitor shows, status bits 11:10 (SST-1 spec 5.1): the one the display starts at. */
static inline uint32_t
voodoo_displayed_buffer(const voodoo_t *voodoo)
{
    const uint32_t spacing = voodoo_buffer_spacing(voodoo);

    return spacing ? (voodoo->front_offset / spacing) & 3 : 0;
}

/* fbiTrianglesOut's register, Voodoo2 on (5.34): the triangles walked, held to its 24 bits. */
static inline uint32_t
voodoo_triangles_out(const voodoo_t *voodoo)
{
    return voodoo->triangles_out & 0xffffff;
}

static inline int
voodoo_fifo_empty(const voodoo_t *voodoo)
{
    return voodoo->fifo_read_idx == voodoo->fifo_write_idx;
}

enum {
    VOODOO_INTRCTRL_ENABLE_MASK            = 0x0030003f,
    VOODOO_INTRCTRL_PENDING_MASK           = 0x800ff800,
    VOODOO_INTRCTRL_READ_MASK              = 0x803ff83f,
    VOODOO_INTRCTRL_INTERRUPT_ACTIVE       = 0x80000000
};

typedef struct voodoo_set_t {
    voodoo_t *voodoos[2];

    mem_mapping_t snoop_mapping;

    int nr_cards;
} voodoo_set_t;

extern rgba8_t rgb332[0x100];
extern rgba8_t ai44[0x100];
extern rgba8_t rgb565[0x10000];
extern rgba8_t argb1555[0x10000];
extern rgba8_t bgr565[0x10000];
extern rgba8_t abgr1555[0x10000];
extern rgba8_t rgba1555[0x10000];
extern rgba8_t bgra1555[0x10000];
extern rgba8_t argb4444[0x10000];
extern rgba8_t ai88[0x10000];

void voodoo_generate_vb_filters(voodoo_t *voodoo, int fcr, int fcg);

void voodoo_recalc(voodoo_t *voodoo);
void voodoo_update_ncc(voodoo_t *voodoo, int tmu);

void *voodoo_2d3d_card_init(int type);
void  voodoo_card_close(voodoo_t *voodoo);

#endif /*VIDEO_VOODOO_COMMON_H*/
