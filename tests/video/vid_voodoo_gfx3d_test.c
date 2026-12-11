/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo front-end of the triangle pipeline: what it
 *          draws through the software pipeline against what the Voodoo
 *          renderer, included as C, draws interpreted.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* before the renderer, whose shorthands name gfx3d fields */
#include <86box/gfx3d.h>
#include "../../src/video/vid_voodoo_render.c"
#include "../../src/video/vid_voodoo_fb.c"
#include "../../src/video/vid_voodoo_blitter.c"
#include "../../src/video/vid_voodoo_banshee_blitter.c"
#include <86box/vid_voodoo_fifo.h>
#include <86box/vid_voodoo_gfx3d.h>
#include <86box/vid_voodoo_scanout.h>
#include <86box/vid_voodoo_vin.h>

#define FB_SIZE   (1 << 21)
#define ROW_BYTES 1024
#define WIDTH     160
#define HEIGHT    96
#define TEX_WORDS (256 * 256 + 256 * 256 + 128 * 128 + 64 * 64 + 32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2)
#define SKIPPED   77 /* the exit code ctest counts as skipped */
/* pixels a case may differ in by more than a step: an edge or a rounding right on a boundary */
#define OUTLIERS 8

static int      failures;
static uint8_t *reference;

static void
fail(const char *what)
{
    fprintf(stderr, "%s\n", what);
    failures++;
}

/* Stubs for what the renderer calls outside this test. */
rgba8_t rgb565[0x10000];
rgba8_t argb1555[0x10000];
rgba8_t bgr565[0x10000];
rgba8_t abgr1555[0x10000];
rgba8_t rgba1555[0x10000];
rgba8_t bgra1555[0x10000];
/* the frame count the Banshee's 2D engine marks the pages it writes with */
monitor_t monitors[MONITORS_NUM];
int       monitor_index_global;
int     tris;

uint64_t
plat_timer_read(void)
{
    return 0;
}

/* and for what the FIFO calls, which this test runs for the 2D engine alone */
uint64_t tsc;
uint64_t TIMER_USEC;

void
timer_enable(UNUSED(pc_timer_t *timer))
{
}

uint32_t
mem_readl_phys(UNUSED(uint32_t addr))
{
    return 0;
}

void
banshee_cmd_write(UNUSED(void *priv), UNUSED(uint32_t addr), UNUSED(uint32_t val))
{
}

void
flush_texture_cache(UNUSED(voodoo_t *voodoo), UNUSED(uint32_t dirty_addr), UNUSED(int tmu))
{
}

/* A register write the FIFO runs does nothing here but a swap at a retrace, which waits for it as the chip's does. */
void
voodoo_reg_writel(uint32_t addr, uint32_t val, void *priv)
{
    voodoo_t *voodoo = (voodoo_t *) priv;

    if (((addr & 0x3fc) == SST_swapbufferCMD) && (val & 1)) {
        voodoo->swap_pending = 1;
        voodoo_wait_for_swap_complete(voodoo);
    }
}

void
voodoo_tex_writel(UNUSED(uint32_t addr), UNUSED(uint32_t val), UNUSED(void *priv))
{
}

void
voodoo_tex_write_kept(UNUSED(voodoo_t *voodoo), UNUSED(uint32_t addr), UNUSED(uint32_t val), UNUSED(uint32_t kept))
{
}

void
voodoo_use_texture(UNUSED(voodoo_t *voodoo), UNUSED(voodoo_params_t *params), UNUSED(int tmu))
{
}

void
pclog(UNUSED(const char *fmt), ...)
{
}

void
fatal(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    abort();
}

static voodoo_t *
voodoo_create(void)
{
    voodoo_t *voodoo = calloc(1, sizeof(voodoo_t));

    voodoo->type             = VOODOO_3;
    voodoo->dual_tmus        = 1;
    voodoo->bilinear_enabled  = 1;
    voodoo->dithersub_enabled = 1;
    voodoo->render_threads   = 1;
    voodoo->v_disp           = HEIGHT;
    voodoo->y_origin_swap    = HEIGHT - 1;
    voodoo->fb_mem           = calloc(1, FB_SIZE);
    voodoo->fb_mask          = FB_SIZE - 1;
    for (int tmu = 0; tmu < 2; tmu++)
        for (int c = 0; c < TEX_CACHE_MAX; c++)
            voodoo->texture_cache[tmu][c].data = calloc(TEX_WORDS, sizeof(uint32_t));
    /* a 256 by 256 map 0 and its smaller maps on each TMU, TMU1's with alpha */
    for (uint32_t i = 0; i < TEX_WORDS; i++) {
        voodoo->texture_cache[0][0].data[i] = (i * 2654435761u) | 0xff000000;
        voodoo->texture_cache[1][0].data[i] = i * 40503u + (i << 24);
    }
    voodoo->texture_cache[0][0].id = 1;
    voodoo->texture_cache[1][0].id = 2;
    voodoo_chip_time_init(voodoo); /* what the FIFO tells of the work it runs */
    return voodoo;
}

/* The Banshee's and the Voodoo3's 2D engine drawing into the test's memory: through the renderer g, or at once with
   none. */
static void
banshee_2d_begin(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    voodoo->gfx3d       = g;
    voodoo->vram        = voodoo->fb_mem;
    voodoo->vram_max    = FB_SIZE; /* past which a blit reads no source */
    voodoo->changedvram = calloc((FB_SIZE >> 12) + 1, 1);
    changeframecount    = 2; /* what the engine marks a page it wrote with */
    memset(&voodoo->banshee_blt, 0, sizeof(voodoo->banshee_blt));
}

static void
banshee_2d_end(voodoo_t *voodoo)
{
    free(voodoo->changedvram);
    voodoo->changedvram = NULL;
    voodoo->vram        = NULL;
    voodoo->vram_max    = 0;
    voodoo->gfx3d       = NULL;
}

/* A render worker that draws a queued triangle gives up its texture cache entries, through either renderer, or the
   cache fills with entries in use and voodoo_use_texture() waits for them forever. */
static void
check_queued_releases_textures(voodoo_t *voodoo, voodoo_gfx3d_t *g, voodoo_params_t *params)
{
    for (int with_gfx3d = 0; with_gfx3d < 2; with_gfx3d++) {
        voodoo->gfx3d = with_gfx3d ? g : NULL;
        for (int tmu = 0; tmu < 2; tmu++) {
            params->tex_entry[tmu]                      = 1;
            voodoo->texture_cache[tmu][1].refcount      = 1;
            voodoo->texture_cache[tmu][1].refcount_r[0] = 0;
        }
        voodoo_render_queued(voodoo, params, 0);
        for (int tmu = 0; tmu < 2; tmu++)
            if (voodoo->texture_cache[tmu][1].refcount_r[0] != 1) {
                fprintf(stderr, "queued %s: TMU%d's texture still in use\n", with_gfx3d ? "gfx3d" : "voodoo", tmu);
                failures++;
            }
    }
    voodoo->gfx3d = NULL;
}

/* A triangle from integer pixel positions, its colour and depth iterated in X and Y. */
static void
params_triangle(voodoo_params_t *params)
{
    memset(params, 0, sizeof(*params));
    params->vertexAx      = 10 << 4;
    params->vertexAy      = 4 << 4;
    params->vertexBx      = 150 << 4;
    params->vertexBy      = 40 << 4;
    params->vertexCx      = 30 << 4;
    params->vertexCy      = 90 << 4;
    params->startR        = 0x20 << 12;
    params->startG        = 0x80 << 12;
    params->startB        = 0xe0 << 12;
    params->startA        = 0xff << 12;
    params->dRdX          = 0x1800;
    params->dGdY          = -0x1400;
    params->dBdX          = -0x0c00;
    params->dBdY          = 0x0400;
    params->startZ        = 0x3000 << 12;
    params->dZdX          = 0x40 << 12;
    params->dZdY          = 0x90 << 12;
    params->fbzMode       = FBZ_RGB_WMASK | 1;
    params->clipRight     = WIDTH;
    params->clipHighY     = HEIGHT;
    params->row_width     = ROW_BYTES;
    params->aux_row_width = ROW_BYTES;
    params->aux_offset    = FB_SIZE / 2;
    for (int tmu = 0; tmu < 2; tmu++) {
        params->tmu[tmu].startW = 1LL << 32;
        for (int lod = 0; lod <= LOD_MAX; lod++) {
            params->tex_w_mask[tmu][lod] = (256 >> lod) - 1;
            params->tex_h_mask[tmu][lod] = (256 >> lod) - 1;
            params->tex_shift[tmu][lod]  = 8 - lod;
            params->tex_lod[tmu][lod]    = lod;
        }
    }
}

/* TMU0's map 0 for the colour and alpha, with S and T over it at a slant, TMU1's likewise. */
static void
params_textured(voodoo_params_t *params)
{
    params_triangle(params);
    params->fbzColorPath   = FBZCP_TEXTURE_ENABLED | CC_LOCALSELECT_TEX | (CC_LOCALSELECT_TEX << 2);
    params->textureMode[0] = TEXTUREMODE_LOCAL;
    params->textureMode[1] = TEXTUREMODE_LOCAL;
    /* S and T a thousandth of a texel off the texel edges their steps would put pixel centres on, where a host GPU's
       interpolation in floats rounds either way */
    for (int tmu = 0; tmu < 2; tmu++) {
        params->tmu[tmu].startS = ((3LL + tmu) << 32) + (1LL << 32) / 1000;
        params->tmu[tmu].dSdX   = 0x18000000LL;
        params->tmu[tmu].dSdY   = 0x08000000LL >> tmu;
        params->tmu[tmu].startT = (5LL << 32) + (1LL << 32) / 1000;
        params->tmu[tmu].dTdX   = -0x04000000LL;
        params->tmu[tmu].dTdY   = 0x14000000LL + (tmu << 26);
    }
}

/* Both TMUs' tLOD and their level of detail, by S's step in X and T's in Y, in texels with 32 fraction bits. */
static void
params_lod(voodoo_params_t *params, uint32_t tlod, int64_t dsdx, int64_t dtdy)
{
    for (int tmu = 0; tmu < 2; tmu++) {
        params->tLOD[tmu]     = tlod;
        params->tmu[tmu].dSdX = dsdx;
        params->tmu[tmu].dTdY = dtdy;
    }
}

/* tc or tca bits of textureMode, at shift 12 or 21: other times local, as Q3 lights its walls */
#define MODULATE(shift) ((TC_MSELECT_CLOCAL << ((shift) + 2)) | (1u << ((shift) + 5)))
/* (other - local) * fraction + local, blending TMU1's map into TMU0's by the level of detail fraction */
#define TRILINEAR(shift) ((1u << ((shift) + 1)) | (TC_MSELECT_LOD_FRAC << ((shift) + 2)) | (1u << ((shift) + 5)) | (1u << ((shift) + 6)))
/* (other - local) * detail factor + local, fading TMU1's detail map into TMU0's as Glide's detail textures do */
#define DETAIL(shift) ((1u << ((shift) + 1)) | (TC_MSELECT_DETAIL << ((shift) + 2)) | (1u << ((shift) + 5)) | (1u << ((shift) + 6)))

/* Map 0 to 8 split across the TMUs as voodoo_recalc_tex12() splits them: TMU0 holds the even maps, TMU1 the odd
   ones, and an entry for a map a TMU lacks holds the next one. Texels depend on the map alone, as the texture cache
   decodes the same map into both of its entries. */
static void
split_maps(voodoo_t *voodoo, voodoo_params_t *params)
{
    for (int tmu = 0; tmu < 2; tmu++) {
        params->tLOD[tmu] = (8 << 8) | LOD_SPLIT | (tmu ? LOD_ODD : 0);
        for (int lod = 0; lod <= LOD_MAX; lod++) {
            const int map  = tmu ? (lod | 1) : ((lod + 1) & ~1);
            const int side = (256 >> map) ? (256 >> map) : 1;

            params->tex_w_mask[tmu][lod] = side - 1;
            params->tex_h_mask[tmu][lod] = side - 1;
            params->tex_shift[tmu][lod]  = 8 - map;
            params->tex_lod[tmu][lod]    = map;
            for (int i = 0; i < 256 * side; i++)
                voodoo->texture_cache[tmu][0].data[texture_offset[lod] + i] = ((uint32_t) (map * 977 + i) * 2654435761u) | 0xff000000;
        }
    }
}

static uint16_t
load16(const uint8_t *fb, uint32_t at)
{
    return (uint16_t) (fb[at & (FB_SIZE - 1)] | (fb[(at + 1) & (FB_SIZE - 1)] << 8));
}

static uint32_t
load32(const uint8_t *fb, uint32_t at)
{
    return (uint32_t) load16(fb, at) | ((uint32_t) load16(fb, at + 2) << 16);
}

static void
store16(uint8_t *fb, uint32_t at, uint16_t v)
{
    fb[at & (FB_SIZE - 1)]       = (uint8_t) v;
    fb[(at + 1) & (FB_SIZE - 1)] = (uint8_t) (v >> 8);
}

static uint32_t
address(int tiled, uint32_t offset, int pitch, int x, int y)
{
    if (tiled)
        return offset + (uint32_t) ((y >> 5) * pitch + (y & 31) * 128 + (x >> 6) * 4096 + (x & 63) * 2);
    return offset + (uint32_t) (y * pitch + x * 2);
}

/* Pixels whose RGB565 channels or depth differ by more than a step. */
static int
differences(const voodoo_t *voodoo, const voodoo_params_t *params, int steps)
{
    const int aux_pitch = params->aux_tiled ? params->aux_row_width : params->row_width;
    int       count     = 0;

    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            const uint32_t ca = address(params->col_tiled, params->draw_offset, params->row_width, x, y);
            const uint32_t za = address(params->aux_tiled, params->aux_offset, aux_pitch, x, y);
            const int      c0 = load16(reference, ca);
            const int      c1 = load16(voodoo->fb_mem, ca);
            const int      dr = (c0 >> 11) - (c1 >> 11);
            const int      dg = ((c0 >> 5) & 0x3f) - ((c1 >> 5) & 0x3f);
            const int      db = (c0 & 0x1f) - (c1 & 0x1f);
            const int      dz = load16(reference, za) - load16(voodoo->fb_mem, za);

            count += (abs(dr) > steps) || (abs(dg) > steps) || (abs(db) > steps) || (abs(dz) > steps);
        }
    return count;
}

/* The pixel counters' registers, in their order. */
static const char *const counter_names[VOODOO_PIXEL_COUNTERS] = { "fbiPixelsIn", "fbiChromaFail", "fbiZFuncFail",
                                                                  "fbiAFuncFail", "fbiPixelsOut" };

/* The triangle drawn both ways, its pixels within steps of each other in every channel and the depth, and each pixel
   counter within as many pixels as may differ. */
static void
check_within(voodoo_t *voodoo, voodoo_gfx3d_t *g, const char *name, const voodoo_params_t *params, int steps)
{
    voodoo_params_t copy = *params;
    uint32_t        counted[VOODOO_PIXEL_COUNTERS];
    int             diff;

    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
    voodoo_triangle(voodoo, &copy, 0);
    memcpy(reference, voodoo->fb_mem, FB_SIZE);

    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    voodoo_gfx3d_clear_pixel_counters(g);
    voodoo_gfx3d_triangle(g, voodoo, params);
    voodoo_gfx3d_pixel_counters(g, counted);

    diff = differences(voodoo, params, steps);
    if (diff > OUTLIERS) {
        fprintf(stderr, "%s: %d pixels differ\n", name, diff);
        failures++;
    }
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        if (abs((int) (counted[c] - voodoo_pixel_counter(voodoo, c))) > OUTLIERS) {
            fprintf(stderr, "%s: %s %u, the renderer here %u\n", name, counter_names[c], counted[c],
                    voodoo_pixel_counter(voodoo, c));
            failures++;
        }
}

static void
check(voodoo_t *voodoo, voodoo_gfx3d_t *g, const char *name, const voodoo_params_t *params)
{
    check_within(voodoo, g, name, params, 1);
}

/* A triangle into the colour buffer at offset. */
static void
draw_into(voodoo_t *voodoo, voodoo_gfx3d_t *g, uint32_t offset)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.draw_offset = offset;
    voodoo_gfx3d_triangle(g, voodoo, &params);
}

/* Retraces until one leaves nothing behind, as the display's do frame after frame, or ten seconds of them have gone:
   VOODOO_GFX3D_LANDED when video memory took drawing on the way, with VOODOO_GFX3D_DESKTOP when the desktop's, and with
   VOODOO_GFX3D_BEHIND when some never came. */
static int
retraces(voodoo_gfx3d_t *g, const voodoo_t *voodoo)
{
    const clock_t end   = clock() + 10 * CLOCKS_PER_SEC;
    int           state = voodoo_gfx3d_retrace(g, voodoo);
    int           all   = state;

    while ((state & VOODOO_GFX3D_BEHIND) && (clock() < end)) {
        state = voodoo_gfx3d_retrace(g, voodoo);
        all |= state;
    }
    return (state & VOODOO_GFX3D_BEHIND) | (all & (VOODOO_GFX3D_LANDED | VOODOO_GFX3D_DESKTOP));
}

/* On a renderer that holds draws back: the CPU touching a buffer drawn into sees the drawing and its write lands on
   it; showing a buffer starts its read-back, which the retrace finishes, and a retrace finishes again only after drawing
   into it. */
static void
check_held_drawing(voodoo_t *voodoo)
{
    voodoo_gfx3d_t *g      = voodoo_gfx3d_open(voodoo, "software");
    const uint32_t  at     = address(0, 0, ROW_BYTES, 40, 30);
    const uint32_t  beside = ROW_BYTES * HEIGHT;
    voodoo_params_t params;
    uint16_t        drawn;

    params_triangle(&params);
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_triangle(voodoo, &params, 0);
    drawn = load16(voodoo->fb_mem, at);
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo->row_width = ROW_BYTES;
    gfx3d_renderer_set_threads(voodoo_gfx3d_renderer(g), 4);

    draw_into(voodoo, g, 0);
    if (load16(voodoo->fb_mem, at) != 0x5555) { /* no worker threads on this host: nothing is held */
        voodoo_gfx3d_close(g);
        return;
    }
    voodoo_gfx3d_cpu_access(g, voodoo, at, 2);
    if (load16(voodoo->fb_mem, at) != drawn)
        fail("held: a CPU read missed the drawing under it");

    draw_into(voodoo, g, 0);
    voodoo_gfx3d_cpu_access(g, voodoo, at, 2);
    voodoo->fb_mem[at] ^= 0xff;
    voodoo_gfx3d_cpu_written(g, voodoo, at, 2);
    voodoo_gfx3d_synchronize(g);
    if (load16(voodoo->fb_mem, at) != (drawn ^ 0xff))
        fail("held: a CPU write under the drawing was drawn over");

    memset(voodoo->fb_mem, 0x55, beside);
    draw_into(voodoo, g, 0);
    voodoo_gfx3d_show(g, voodoo, 0);
    if ((retraces(g, voodoo) != VOODOO_GFX3D_LANDED) || (load16(voodoo->fb_mem, at) != drawn))
        fail("held: the retraces after showing a buffer left its drawing out");
    draw_into(voodoo, g, beside);
    if (voodoo_gfx3d_retrace(g, voodoo))
        fail("held: a retrace after drawing beside the shown buffer");
    voodoo_gfx3d_synchronize(g);
    memset(voodoo->fb_mem, 0x55, beside);
    draw_into(voodoo, g, 0);
    if ((retraces(g, voodoo) != VOODOO_GFX3D_LANDED) || (load16(voodoo->fb_mem, at) != drawn))
        fail("held: the retraces left the drawing into the shown buffer out");
    if (voodoo_gfx3d_retrace(g, voodoo))
        fail("held: a retrace twice for one drawing");

    /* the words of a command FIFO that is on are commands: the CPU touching them waits for no drawing */
    voodoo_gfx3d_synchronize(g);
    memset(voodoo->fb_mem, 0x55, beside);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, beside);
    draw_into(voodoo, g, 0);
    voodoo->cmdfifo_end     = beside;
    voodoo->cmdfifo_enabled = 1;
    voodoo_gfx3d_cpu_access(g, voodoo, at, 4);
    voodoo->cmdfifo_enabled   = 0;
    voodoo->cmdfifo_end_2     = beside;
    voodoo->cmdfifo_enabled_2 = 1;
    voodoo_gfx3d_cpu_access(g, voodoo, at, 4);
    voodoo->cmdfifo_enabled_2 = 0;
    if (load16(voodoo->fb_mem, at) != 0x5555)
        fail("held: an access to a command FIFO waited for the drawing");
    voodoo->cmdfifo_base    = beside;
    voodoo->cmdfifo_end     = 2 * beside;
    voodoo->cmdfifo_enabled = 1;
    voodoo_gfx3d_cpu_access(g, voodoo, at, 4);
    voodoo->cmdfifo_enabled = 0;
    if (load16(voodoo->fb_mem, at) != drawn)
        fail("held: an access beside the command FIFO missed the drawing");
    voodoo_gfx3d_close(g);
}

/* On a renderer that holds draws back: a row the video-in port captures over a drawing lands on it, as a CPU write
   does, and the drawing beside it stays. */
static void
check_video_in_held(voodoo_t *voodoo)
{
    voodoo_gfx3d_t *g      = voodoo_gfx3d_open(voodoo, "software");
    const uint32_t  at     = address(0, 0, ROW_BYTES, 40, 30);
    const uint8_t   row[4] = { 0x12, 0x34, 0x56, 0x78 };
    voodoo_params_t params;
    uint16_t        drawn;

    params_triangle(&params);
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_triangle(voodoo, &params, 0);
    drawn = load16(voodoo->fb_mem, at + 4);
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo->row_width = ROW_BYTES;
    gfx3d_renderer_set_threads(voodoo_gfx3d_renderer(g), 4);
    banshee_2d_begin(voodoo, g);

    draw_into(voodoo, g, 0);
    if (load16(voodoo->fb_mem, at) == 0x5555) { /* held: with no worker threads on this host nothing is */
        voodoo_vin_store_row(voodoo, at, 0, row, sizeof(row), 30);
        voodoo_gfx3d_synchronize(g);
        if (memcmp(&voodoo->fb_mem[at], row, sizeof(row)) || (load16(voodoo->fb_mem, at + 4) != drawn))
            fail("video in: a row captured over a held drawing was drawn over");
    }
    banshee_2d_end(voodoo);
    voodoo_gfx3d_close(g);
}

/* A swap starts the read-back of the buffer it shows and does not wait for it, where the host GPU can start one; the
   retrace lands it, waiting, as it does what is drawn into the shown buffer with no swap. On a renderer of its own,
   whose triangles no counter read has the renderer in memory count. */
static void
check_show_starts(voodoo_t *voodoo, const char *backend, int starts)
{
    voodoo_gfx3d_t *g      = voodoo_gfx3d_open(voodoo, backend);
    const uint64_t  before = gfx3d_transfers(voodoo_gfx3d_renderer(g)).started;
    uint64_t        started;

    voodoo->row_width = ROW_BYTES;
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    draw_into(voodoo, g, 0);
    voodoo_gfx3d_show(g, voodoo, 0);
    started = gfx3d_transfers(voodoo_gfx3d_renderer(g)).started - before;
    if (started != (uint64_t) starts) {
        fprintf(stderr, "show: %d read-backs started, not %d\n", (int) started, starts);
        failures++;
    }
    if ((voodoo_gfx3d_retrace(g, voodoo) != VOODOO_GFX3D_LANDED) || (load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, 40, 30)) == 0x5555))
        fail("show: the retrace left its drawing out");
    if (voodoo_gfx3d_retrace(g, voodoo))
        fail("show: a retrace after its drawing was taken");

    /* drawn into the buffer shown, with no swap */
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    draw_into(voodoo, g, 0);
    if ((voodoo_gfx3d_retrace(g, voodoo) != VOODOO_GFX3D_LANDED) || (load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, 40, 30)) == 0x5555))
        fail("show: the retrace left the drawing into the shown buffer out");
    voodoo_gfx3d_close(g);
}

/* With no buffer that is drawn into shown, as with a Banshee's overlay off, a retrace brings nothing of what is drawn
   and starts nothing; shown again, the retraces bring it. */
static void
check_show_nothing(voodoo_t *voodoo, voodoo_gfx3d_t *g, int host)
{
    const uint32_t at = address(0, 0, ROW_BYTES, 40, 30);
    uint64_t       started;

    voodoo->row_width = ROW_BYTES;
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    voodoo_gfx3d_show(g, voodoo, 0); /* the buffer drawn into is shown, and then is not */
    retraces(g, voodoo);
    voodoo_gfx3d_show(g, voodoo, VOODOO_GFX3D_NOTHING);
    started = gfx3d_transfers(voodoo_gfx3d_renderer(g)).started;
    draw_into(voodoo, g, 0);
    if (voodoo_gfx3d_retrace(g, voodoo) || (gfx3d_transfers(voodoo_gfx3d_renderer(g)).started != started)
        || (host && (load16(voodoo->fb_mem, at) != 0x5555)))
        fail("show nothing: a retrace brought or began drawing that is not shown");
    voodoo_gfx3d_show(g, voodoo, 0);
    if ((retraces(g, voodoo) & VOODOO_GFX3D_BEHIND) || (load16(voodoo->fb_mem, at) == 0x5555))
        fail("show nothing: the retraces after showing the buffer left its drawing out");
}

/* A copy from a buffer into the desktop, as a swap by the 2D engine's screen-to-screen blit: the pixels drawn into
   the first reach the second. A host GPU that holds the first's drawing copies there and brings nothing back for it;
   the retraces after bring the copy, and say that the desktop took pixels. */
static void
check_copy(voodoo_t *voodoo, voodoo_gfx3d_t *g, int host)
{
    const uint32_t  to      = 4 * ROW_BYTES * HEIGHT;
    const uint32_t  at      = address(0, 0, ROW_BYTES, 40, 30);
    const uint32_t  command = COMMAND_CMD_SCREEN_TO_SCREEN_BLT | COMMAND_INITIATE | (0xccu << 24);
    voodoo_params_t params;
    uint16_t        first;
    int             landed;
    int             state;
    int             wrong = 0;

    banshee_2d_begin(voodoo, g);
    voodoo_2d_reg_writel(voodoo, 0x10, to);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x0c, WIDTH | (HEIGHT << 16));
    voodoo_2d_reg_writel(voodoo, 0x68, WIDTH | (HEIGHT << 16));

    voodoo->row_width = ROW_BYTES;
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    voodoo_gfx3d_show(g, voodoo, VOODOO_GFX3D_NOTHING);
    voodoo_gfx3d_scan_out(g, to, ROW_BYTES * HEIGHT);
    draw_into(voodoo, g, 0);
    /* the first copy takes in what video memory holds of the rectangle beside the triangle, which is in memory then */
    voodoo_2d_reg_writel(voodoo, 0x70, command);
    voodoo_gfx3d_synchronize(g);
    first = load16(voodoo->fb_mem, at);

    params_triangle(&params);
    params.startR = 0xe0 << 12;
    params.startB = 0x20 << 12;
    voodoo_gfx3d_triangle(g, voodoo, &params);
    memset(voodoo->changedvram, 0, FB_SIZE >> 12);
    voodoo_2d_reg_writel(voodoo, 0x70, command);
    landed = voodoo->changedvram[(to + at) >> 12] != 0; /* the engine marks what video memory holds */
    if (host && (landed || (load16(voodoo->fb_mem, at) != first) || (load16(voodoo->fb_mem, to + at) != first)))
        fail("copy: a host GPU brought the buffer back to copy it");
    state = retraces(g, voodoo);
    if (host && ((state != (VOODOO_GFX3D_LANDED | VOODOO_GFX3D_DESKTOP)) || (load16(voodoo->fb_mem, to + at) == first)))
        fail("copy: the retraces after did not bring the copy");
    if (!host && (!landed || state))
        fail("copy: not in video memory at once without a host GPU");
    voodoo_gfx3d_synchronize(g);
    if (load16(voodoo->fb_mem, at) == first)
        fail("copy: the second triangle is the first");
    for (int y = 0; y < HEIGHT; y++)
        wrong += memcmp(&voodoo->fb_mem[address(0, 0, ROW_BYTES, 0, y)], &voodoo->fb_mem[address(0, to, ROW_BYTES, 0, y)], WIDTH * 2) != 0;
    if (wrong) {
        fprintf(stderr, "copy: %d rows differ from their source\n", wrong);
        failures++;
    }
    voodoo_gfx3d_scan_out(g, 0, 0);
    voodoo_gfx3d_show(g, voodoo, 0);
    banshee_2d_end(voodoo);
}

/* A row the video-in port captures into a buffer is what the renderer reads of it after, on a host GPU that drew into
   and copied the buffer before too: a triangle blended over it that keeps the destination leaves the row, and a copy
   of the buffer, as a player's blit of each capture, carries it. */
static void
check_video_in_seen(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint32_t  to      = 4 * ROW_BYTES * HEIGHT;
    const uint32_t  at      = address(0, 0, ROW_BYTES, 40, 30);
    const uint32_t  command = COMMAND_CMD_SCREEN_TO_SCREEN_BLT | COMMAND_INITIATE | (0xccu << 24);
    const uint8_t   row[4]  = { 0x12, 0x34, 0x56, 0x78 };
    voodoo_params_t keep;

    banshee_2d_begin(voodoo, g);
    voodoo_2d_reg_writel(voodoo, 0x10, to);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x0c, WIDTH | (HEIGHT << 16));
    voodoo_2d_reg_writel(voodoo, 0x68, WIDTH | (HEIGHT << 16));

    voodoo->row_width = ROW_BYTES;
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    draw_into(voodoo, g, 0);
    voodoo_2d_reg_writel(voodoo, 0x70, command);
    voodoo_vin_store_row(voodoo, at, 0, row, sizeof(row), 30);
    params_triangle(&keep);
    keep.alphaMode = (1 << 4) | (AFUNC_AZERO << 8) | (AFUNC_AONE << 12);
    voodoo_gfx3d_triangle(g, voodoo, &keep);
    voodoo_2d_reg_writel(voodoo, 0x70, command);
    voodoo_gfx3d_synchronize(g);
    if (memcmp(&voodoo->fb_mem[at], row, sizeof(row)))
        fail("video in: a triangle keeping the destination drew over a captured row");
    if (memcmp(&voodoo->fb_mem[to + at], row, sizeof(row)))
        fail("video in: a copy of a buffer misses the row captured into it");
    banshee_2d_end(voodoo);
}

/* A buffer made the desktop once it is drawn, as DirectDraw flips to it by the desktop's start address, with no swap
   and no copy to say so: the retraces bring its drawing all the same, and say that the desktop took pixels. A host
   GPU that starts read-backs is behind at the first. */
static void
check_desktop_flip(voodoo_t *voodoo, voodoo_gfx3d_t *g, int host, int starts)
{
    const uint32_t at = address(0, 0, ROW_BYTES, 40, 30);
    int            state;

    voodoo->row_width = ROW_BYTES;
    memset(voodoo->fb_mem, 0x55, FB_SIZE);
    voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
    voodoo_gfx3d_show(g, voodoo, VOODOO_GFX3D_NOTHING);
    draw_into(voodoo, g, 0);
    if (voodoo_gfx3d_retrace(g, voodoo))
        fail("desktop flip: a retrace brought a buffer that is not shown yet");
    voodoo_gfx3d_scan_out(g, 0, ROW_BYTES * HEIGHT);
    state = voodoo_gfx3d_retrace(g, voodoo);
    if (starts && ((state != VOODOO_GFX3D_BEHIND) || (load16(voodoo->fb_mem, at) != 0x5555)))
        fail("desktop flip: the first retrace waited for the desktop's drawing");
    state |= retraces(g, voodoo);
    if (host && (((state & (VOODOO_GFX3D_LANDED | VOODOO_GFX3D_DESKTOP)) != (VOODOO_GFX3D_LANDED | VOODOO_GFX3D_DESKTOP)) || (load16(voodoo->fb_mem, at) == 0x5555)))
        fail("desktop flip: the retraces did not bring the desktop's drawing");
    if (voodoo_gfx3d_retrace(g, voodoo))
        fail("desktop flip: a retrace with nothing new in the desktop");
    voodoo_gfx3d_scan_out(g, 0, 0);
    voodoo_gfx3d_show(g, voodoo, 0);
}

/* An immediate swap of a buffer gfx3d draws waits for the retrace, which shows it once; the last of several swaps is the
   one shown. */
static void
check_flip_at_retrace(voodoo_t *voodoo)
{
    uint32_t offset = 0;

    voodoo->swap_mutex = thread_create_mutex();
    if (voodoo_flip_due(voodoo, &offset))
        fail("flip: a buffer waits before any swap");
    voodoo_flip_at_retrace(voodoo, 0x1000);
    voodoo_flip_at_retrace(voodoo, 0x2000);
    if (!voodoo_flip_due(voodoo, &offset) || (offset != 0x2000))
        fail("flip: the retrace does not show the last buffer swapped");
    if (voodoo_flip_due(voodoo, &offset))
        fail("flip: a buffer shown twice");
    thread_close_mutex(voodoo->swap_mutex);
}

/* The config asking for no host GPU renderer opens none. */
static void
check_open_host_unasked(voodoo_t *voodoo)
{
    voodoo_gfx3d_t *g;

    voodoo->gpu_renderer = 0;
    if ((g = voodoo_gfx3d_open_host(voodoo))) {
        fail("open host: opened a renderer the config does not ask for");
        voodoo_gfx3d_close(g);
    }
}

/* The front end on the backend the first argument names, software by default; skipped where that does not start. */
/* The colours of 16-bit pixels, as voodoo_card_init() makes them. */
static void
fill_color_tables(void)
{
    for (int c = 0; c < 0x10000; c++) {
        rgb565[c].r   = (uint8_t) (((c >> 8) & 0xf8) | (c >> 13));
        rgb565[c].g   = (uint8_t) (((c >> 3) & 0xfc) | ((c >> 9) & 3));
        rgb565[c].b   = (uint8_t) (((c << 3) & 0xf8) | ((c >> 2) & 7));
        rgb565[c].a   = 0xff;
        argb1555[c].r = (uint8_t) (((c >> 7) & 0xf8) | ((c >> 12) & 7));
        argb1555[c].g = (uint8_t) (((c >> 2) & 0xf8) | ((c >> 7) & 7));
        argb1555[c].b = (uint8_t) (((c << 3) & 0xf8) | ((c >> 2) & 7));
        argb1555[c].a = (c & 0x8000) ? 0xff : 0;
    }
}

/* The address of the pixel at x, y in the linear frame buffer of a Banshee or Voodoo3; lfb_wide() is the writer's. */
static uint32_t
lfb_address(int format, int x, int y)
{
    return lfb_wide(format) ? (((uint32_t) y << 13) | ((uint32_t) x << 2)) : (((uint32_t) y << 12) | ((uint32_t) x << 1));
}

/* Linear frame buffer writes through the pixel pipeline into a colour buffer at 0 and an aux buffer after it, the
   colour written passing the colour path as it is. */
static void
lfb_setup(voodoo_t *voodoo, int format, int tiled)
{
    memset(&voodoo->params, 0, sizeof(voodoo->params));
    voodoo->lfbMode           = 0x100 | (uint32_t) format;
    voodoo->fb_write_offset   = 0;
    voodoo->params.aux_offset = 0x40000;
    voodoo->row_width         = tiled ? (4 * 4096) : ROW_BYTES;
    voodoo->aux_row_width     = voodoo->row_width;
    voodoo->col_tiled         = tiled;
    voodoo->aux_tiled         = tiled;
    voodoo->params.fbzMode    = FBZ_RGB_WMASK;
}

/* The pixel pipeline both ways: the renderer's, then gfx3d's. */
#define LFB_PATHS 2
static const char *const lfb_paths[LFB_PATHS] = { "voodoo", "gfx3d" };

static void
lfb_path_begin(voodoo_t *voodoo, voodoo_gfx3d_t *g, int with_gfx3d)
{
    voodoo->gfx3d = with_gfx3d ? g : NULL;
    if (with_gfx3d)
        voodoo_gfx3d_synchronize(g); /* as voodoo_wait_for_video_memory() does before a write */
}

/* The stipple's pattern mode on pixels written through the pixel pipeline: byte y & 3 of the register at bit
   7 - (x & 7), x the pixel's column, as a triangle's pixels read it. The renderer read it at the write's byte offset
   in the row, twice the column, and at that plus one for the second pixel of a 32-bit write. */
static void
check_lfb_stipple(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint32_t pattern = 0x96c3a50f;

    for (int path = 0; path < LFB_PATHS; path++)
        for (int pairs = 0; pairs < 2; pairs++) {
            lfb_setup(voodoo, LFB_FORMAT_RGB565, 0);
            voodoo->params.fbzMode |= FBZ_STIPPLE | FBZ_STIPPLE_PATT;
            voodoo->params.stipple = pattern;
            memset(voodoo->fb_mem, 0, FB_SIZE);
            lfb_path_begin(voodoo, g, path);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 16; x += pairs + 1) {
                    if (pairs)
                        voodoo_fb_writel(lfb_address(LFB_FORMAT_RGB565, x, y), 0xffffffff, voodoo);
                    else
                        voodoo_fb_writew(lfb_address(LFB_FORMAT_RGB565, x, y), 0xffff, voodoo);
                }
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 16; x++) {
                    const int      drawn = (pattern >> (((y & 3) << 3) | (7 - (x & 7)))) & 1;
                    const uint16_t got   = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, x, y));

                    if (got != (drawn ? 0xffff : 0)) {
                        fprintf(stderr, "lfb stipple, %s, %s, pixel %d,%d: %04x, expected %s\n", lfb_paths[path],
                                pairs ? "pairs" : "words", x, y, got, drawn ? "drawn" : "dropped");
                        failures++;
                        y = 8;
                        break;
                    }
                }
        }
    voodoo->gfx3d = NULL;
}

/* Fog by alpha on a pixel written through the pixel pipeline takes the alpha written, which is the iterated one, as a
   triangle's fog takes the iterated alpha, not the alpha the alpha combine made of it: here its complement. A fog
   of 64 moves 40, 80, 120 by 65 256ths of the way to 200. The renderer fogged by the combine's 191. */
static void
check_lfb_fog_by_alpha(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint16_t expected = (uint16_t) (((80 >> 3) << 11) | ((110 >> 2) << 5) | (140 >> 3));

    for (int path = 0; path < LFB_PATHS; path++) {
        uint16_t got;

        lfb_setup(voodoo, LFB_FORMAT_ARGB8888, 0);
        voodoo->params.fbzColorPath = 1u << 25; /* the alpha path's output inverted */
        voodoo->params.fogMode      = FOG_ENABLE | FOG_ALPHA;
        voodoo->params.fogColor.r = voodoo->params.fogColor.g = voodoo->params.fogColor.b = 200;
        memset(voodoo->fb_mem, 0, FB_SIZE);
        lfb_path_begin(voodoo, g, path);
        voodoo_fb_writel(lfb_address(LFB_FORMAT_ARGB8888, 5, 3), 0x40285078, voodoo);
        got = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, 5, 3));
        if (got != expected) {
            fprintf(stderr, "lfb fog by alpha, %s: %04x, expected %04x\n", lfb_paths[path], got, expected);
            failures++;
        }
    }
    voodoo->gfx3d = NULL;
}

/* A constant fog colour added to a pixel written through the pixel pipeline is held to 255, as a triangle's: 200, 100
   and 20 with 100 added are 255, 200 and 120. The renderer added it in the pixel's bytes, where 300 wrapped to 44. */
static void
check_lfb_constant_fog(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint16_t expected = (uint16_t) (((255 >> 3) << 11) | ((200 >> 2) << 5) | (120 >> 3));

    for (int path = 0; path < LFB_PATHS; path++) {
        uint16_t got;

        lfb_setup(voodoo, LFB_FORMAT_ARGB8888, 0);
        voodoo->params.fogMode    = FOG_ENABLE | FOG_CONSTANT;
        voodoo->params.fogColor.r = voodoo->params.fogColor.g = voodoo->params.fogColor.b = 100;
        memset(voodoo->fb_mem, 0, FB_SIZE);
        lfb_path_begin(voodoo, g, path);
        voodoo_fb_writel(lfb_address(LFB_FORMAT_ARGB8888, 5, 3), 0xffc86414, voodoo);
        got = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, 5, 3));
        if (got != expected) {
            fprintf(stderr, "lfb constant fog, %s: %04x, expected %04x\n", lfb_paths[path], got, expected);
            failures++;
        }
    }
    voodoo->gfx3d = NULL;
}

/* Leaves bytes that are not 0 where the next call's variables lie. */
static void
dirty_the_stack(void)
{
    volatile uint8_t bytes[1024];

    for (unsigned int i = 0; i < sizeof(bytes); i++)
        bytes[i] = 0xa5;
}

/* A 32-bit write of two depths through the pixel pipeline draws color1 with them, as two 16-bit writes do: the
   format carries no colour, and the pipeline takes color1's (SST-1 spec 5.30). The renderer drew what its stack
   held, then black. */
static void
check_lfb_depth_pair_colour(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    for (int path = 0; path < LFB_PATHS; path++) {
        lfb_setup(voodoo, LFB_FORMAT_DEPTH, 0);
        voodoo->params.color1 = 0x00f8fc00; /* 565 ffe0 */
        memset(voodoo->fb_mem, 0xff, FB_SIZE);
        lfb_path_begin(voodoo, g, path);
        dirty_the_stack();
        voodoo_fb_writel(lfb_address(LFB_FORMAT_DEPTH, 6, 3), 0x12345678, voodoo);
        for (int x = 6; x < 8; x++) {
            const uint16_t got = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, x, 3));

            if (got != 0xffe0) {
                fprintf(stderr, "lfb depth pair, %s, pixel %d: colour %04x, expected color1's ffe0\n", lfb_paths[path], x,
                        got);
                failures++;
            }
        }
    }
    voodoo->gfx3d = NULL;
}

/* A pixel's colour and aux after writes, against what is expected; names the check, the path and the pixel. */
static void
lfb_expect(const voodoo_t *voodoo, const char *what, int path, int x, int y, int color, int aux)
{
    const uint16_t got     = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, x, y));
    const uint16_t got_aux = load16(voodoo->fb_mem, address(0, voodoo->params.aux_offset, ROW_BYTES, x, y));

    if ((color >= 0 && got != color) || (aux >= 0 && got_aux != aux)) {
        char want[2][12];

        snprintf(want[0], sizeof(want[0]), color >= 0 ? "%04x" : "any", color);
        snprintf(want[1], sizeof(want[1]), aux >= 0 ? "%04x" : "any", aux);
        fprintf(stderr, "lfb %s, %s, pixel %d,%d: colour %04x aux %04x, expected %s %s\n", what, lfb_paths[path], x, y,
                got, got_aux, want[0], want[1]);
        failures++;
    }
}

/* A write's bytes swizzled, then its 16-bit halves swapped, as lfbMode bits 12 and 11 say, before the format takes
   it apart (SST-1 spec 5.20); a 16-bit write is the half of a 32-bit word its address names, and the swaps can move
   it to the other pixel. Formats 4 and 5 are never swapped. The renderer did neither. */
static void
check_lfb_write_swaps(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const struct {
        int      format, swaps, wide, x;
        uint32_t val;
        int      color[2], aux[2]; /* pixels x and x + 1, -1 where unchanged */
    } cases[] = {
        { LFB_FORMAT_RGB565,       1 << 12, 1, 4, 0x11223344, { 0x2211, 0x4433 }, { -1, -1 }         },
        { LFB_FORMAT_RGB565,       1 << 11, 1, 4, 0x11223344, { 0x1122, 0x3344 }, { -1, -1 }         },
        { LFB_FORMAT_RGB565,       3 << 11, 1, 4, 0x11223344, { 0x4433, 0x2211 }, { -1, -1 }         },
        { LFB_FORMAT_RGB565,       1 << 11, 0, 5, 0x0000beef, { 0xbeef, 0x0000 }, { -1, -1 }         },
        { LFB_FORMAT_DEPTH,        1 << 11, 1, 4, 0x11223344, { -1, -1 },         { 0x1122, 0x3344 } },
        { LFB_FORMAT_ARGB8888,     1 << 11, 1, 4, 0x00f80000, { 0xf800, -1 },     { -1, -1 }         },
        { LFB_FORMAT_ARGB8888,     1 << 12, 1, 4, 0x0000f800, { 0xf800, -1 },     { -1, -1 }         },
        { LFB_FORMAT_DEPTH_RGB565, 1 << 11, 1, 4, 0x1234abcd, { 0x1234, -1 },     { 0xabcd, -1 }     },
    };

    for (unsigned int i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const uint32_t addr = lfb_address(cases[i].format, cases[i].x, 3);

        lfb_setup(voodoo, cases[i].format, 0);
        voodoo->lfbMode = (uint32_t) cases[i].format | (uint32_t) cases[i].swaps;
        memset(voodoo->fb_mem, 0, FB_SIZE);
        lfb_path_begin(voodoo, g, 0);
        if (cases[i].wide)
            voodoo_fb_writel(addr, cases[i].val, voodoo);
        else
            voodoo_fb_writew(addr, (uint16_t) cases[i].val, voodoo);
        for (int p = 0; p < 2; p++) {
            const int x = (cases[i].x & ~1) + p;

            lfb_expect(voodoo, "write swaps", 0, x, 3, cases[i].color[p] < 0 ? 0 : cases[i].color[p],
                       cases[i].aux[p] < 0 ? 0 : cases[i].aux[p]);
        }
    }
    voodoo->gfx3d = NULL;
}

/* Writes that bypass the pixel pipeline put a format's alpha into the alpha planes when they are on, its depth into
   the aux buffer otherwise; format 14 carries both and writes one (SST-1 spec 5.20). The renderer wrote the depth or
   nothing. */
static void
check_lfb_bypass_alpha_planes(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const struct {
        int      format, planes;
        uint32_t val;
        int      aux;
    } cases[] = {
        { LFB_FORMAT_ARGB8888,       1, 0x5a102030, 0x005a },
        { LFB_FORMAT_ARGB1555,       1, 0x00008000, 0x00ff },
        { LFB_FORMAT_DEPTH_ARGB1555, 1, 0x12348000, 0x00ff },
        { LFB_FORMAT_DEPTH_ARGB1555, 0, 0x12348000, 0x1234 },
        { LFB_FORMAT_DEPTH_RGB565,   1, 0x12348000, 0x1234 },
        { LFB_FORMAT_RGB565,         1, 0x00008000, 0x0777 },
    };

    for (unsigned int i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        lfb_setup(voodoo, cases[i].format, 0);
        voodoo->lfbMode = (uint32_t) cases[i].format;
        voodoo->params.fbzMode |= cases[i].planes ? FBZ_ALPHA_ENABLE : 0;
        memset(voodoo->fb_mem, 0, FB_SIZE);
        for (int x = 0; x < 16; x++)
            store16(voodoo->fb_mem, address(0, voodoo->params.aux_offset, ROW_BYTES, x, 3), 0x0777);
        lfb_path_begin(voodoo, g, 0);
        voodoo_fb_writel(lfb_address(cases[i].format, 4, 3), cases[i].val, voodoo);
        lfb_expect(voodoo, "bypass alpha planes", 0, 4, 3, -1, cases[i].aux);
    }
    voodoo->gfx3d = NULL;
}

/* A pixel written through the pixel pipeline is clipped as a triangle's (fbzMode bit 0), on its position as
   addressed. Both paths drew every pixel. */
static void
check_lfb_pipeline_clip(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const int at[][3] = {
        { 3, 3, 0 },
        { 4, 3, 1 },
        { 7, 4, 1 },
        { 8, 4, 0 },
        { 5, 1, 0 },
        { 5, 2, 1 },
        { 5, 5, 0 }
    };

    for (int path = 0; path < LFB_PATHS; path++) {
        lfb_setup(voodoo, LFB_FORMAT_RGB565, 0);
        voodoo->params.fbzMode |= FBZ_CLIP;
        voodoo->params.clipLeft  = 4;
        voodoo->params.clipRight = 8;
        voodoo->params.clipLowY  = 2;
        voodoo->params.clipHighY = 5;
        memset(voodoo->fb_mem, 0, FB_SIZE);
        lfb_path_begin(voodoo, g, path);
        for (unsigned int i = 0; i < sizeof(at) / sizeof(at[0]); i++)
            voodoo_fb_writew(lfb_address(LFB_FORMAT_RGB565, at[i][0], at[i][1]), 0xabcd, voodoo);
        for (unsigned int i = 0; i < sizeof(at) / sizeof(at[0]); i++)
            lfb_expect(voodoo, "pipeline clip", path, at[i][0], at[i][1], at[i][2] ? 0xabcd : 0, -1);
    }
    voodoo->gfx3d = NULL;
}

/* The depth of a pixel written through the pixel pipeline: with W buffering, the depth buffer's float of a W whose
   fraction's top 16 bits are the depth written, or zaColor's with lfbMode bit 14 (SST-1 spec 5.20): 6789h makes
   161eh, 0100h makes 8000h. Compared with zaColor's depth when fbzMode bit 20 says so, the pixel's own written.
   The paths wrote the depth as it came and compared it. */
static void
check_lfb_pipeline_depth(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const struct {
        uint32_t fbz, lfb, za;
        uint16_t before;
        int      color, aux;
    } cases[] = {
        { FBZ_W_BUFFER,     0,       0,      0x2000, 0x1234, 0x161e },
        { FBZ_W_BUFFER,     1 << 14, 0x0100, 0x9000, 0x1234, 0x8000 },
        { FBZ_DEPTH_SOURCE, 0,       0x1000, 0x2000, 0x1234, 0x6789 },
        { 0,                0,       0x1000, 0x2000, 0,      0x2000 },
    };

    for (int path = 0; path < LFB_PATHS; path++)
        for (unsigned int i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            lfb_setup(voodoo, LFB_FORMAT_DEPTH_RGB565, 0);
            voodoo->lfbMode |= cases[i].lfb;
            voodoo->params.zaColor = cases[i].za;
            /* less than: 6789h fails against 2000h, the W floats and zaColor's 1000h pass */
            voodoo->params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | (DEPTHOP_LESSTHAN << 5) | cases[i].fbz;
            memset(voodoo->fb_mem, 0, FB_SIZE);
            store16(voodoo->fb_mem, address(0, voodoo->params.aux_offset, ROW_BYTES, 4, 3), cases[i].before);
            lfb_path_begin(voodoo, g, path);
            voodoo_fb_writel(lfb_address(LFB_FORMAT_DEPTH_RGB565, 4, 3), 0x67891234, voodoo);
            lfb_expect(voodoo, "pipeline depth", path, 4, 3, cases[i].color, cases[i].aux);
        }
    voodoo->gfx3d = NULL;
}

/* With the alpha planes on, a pixel written through the pixel pipeline blends with their alpha and leaves its own in
   them, as a triangle's does: 200 at destination alpha 80h is 100, and the alpha written stays. The paths blended
   with 255 and wrote the depth. */
static void
check_lfb_pipeline_alpha_planes(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint16_t expected = (uint16_t) (((100 >> 3) << 11) | ((100 >> 2) << 5) | (100 >> 3));

    for (int path = 0; path < LFB_PATHS; path++) {
        lfb_setup(voodoo, LFB_FORMAT_ARGB8888, 0);
        voodoo->params.fbzMode |= FBZ_ALPHA_ENABLE | FBZ_DEPTH_WMASK;
        /* source times the destination alpha, destination times zero; the alpha as it is */
        voodoo->params.alphaMode = (1u << 4) | ((uint32_t) AFUNC_ADST_ALPHA << 8) | ((uint32_t) AFUNC_AZERO << 12)
            | ((uint32_t) AFUNC_AONE << 16);
        memset(voodoo->fb_mem, 0, FB_SIZE);
        store16(voodoo->fb_mem, address(0, voodoo->params.aux_offset, ROW_BYTES, 5, 3), 0x0080);
        lfb_path_begin(voodoo, g, path);
        voodoo_fb_writel(lfb_address(LFB_FORMAT_ARGB8888, 5, 3), 0x5ac8c8c8, voodoo);
        lfb_expect(voodoo, "pipeline alpha planes", path, 5, 3, expected, 0x005a);
    }
    voodoo->gfx3d = NULL;
}

/* The fog table fogs a pixel written through the pixel pipeline at its W's float, as a triangle's: a depth of 6789h
   is a W float of 161eh, entry 5, whose 45 takes black 46 256ths of the way to 200, 35. The paths read the table at
   the depth. */
static void
check_lfb_table_fog(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    const uint16_t expected = (uint16_t) (((35 >> 3) << 11) | ((35 >> 2) << 5) | (35 >> 3));

    for (int path = 0; path < LFB_PATHS; path++) {
        lfb_setup(voodoo, LFB_FORMAT_DEPTH_RGB565, 0);
        voodoo->params.fogMode    = FOG_ENABLE;
        voodoo->params.fogColor.r = voodoo->params.fogColor.g = voodoo->params.fogColor.b = 200;
        for (int i = 0; i < 64; i++) {
            voodoo->params.fogTable[i].fog  = (uint8_t) (40 + i);
            voodoo->params.fogTable[i].dfog = 0;
        }
        memset(voodoo->fb_mem, 0, FB_SIZE);
        lfb_path_begin(voodoo, g, path);
        voodoo_fb_writel(lfb_address(LFB_FORMAT_DEPTH_RGB565, 4, 3), 0x67890000, voodoo);
        lfb_expect(voodoo, "table fog", path, 4, 3, expected, -1);
    }
    voodoo->gfx3d = NULL;
}

/* LFB writes count as the SST-1 spec 5.32 to 5.35 says: fbiPixelsOut each pixel written into the colour buffer, by
   the pipeline or around it, fbiChromaFail each one the chroma key drops; fbiPixelsIn none, the triangle engine's.
   The renderer counted nothing but depth and alpha test fails. gfx3d counts nothing yet. */
static void
check_lfb_counters(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    lfb_setup(voodoo, LFB_FORMAT_RGB565, 0);
    voodoo->lfbMode     = LFB_FORMAT_RGB565;
    memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
    memset(voodoo->fb_mem, 0, FB_SIZE);
    lfb_path_begin(voodoo, g, 0);
    voodoo_fb_writel(lfb_address(LFB_FORMAT_RGB565, 4, 3), 0x12345678, voodoo);
    voodoo->lfbMode |= 0x100;
    voodoo->params.fbzMode |= FBZ_CHROMAKEY;
    voodoo->params.chromaKey_r = rgb565[0x5678].r;
    voodoo->params.chromaKey_g = rgb565[0x5678].g;
    voodoo->params.chromaKey_b = rgb565[0x5678].b;
    voodoo_fb_writel(lfb_address(LFB_FORMAT_RGB565, 6, 3), 0x12345678, voodoo);
    if (voodoo_pixel_counter(voodoo, VOODOO_PIXELS_OUT) != 3 || voodoo_pixel_counter(voodoo, VOODOO_CHROMA_FAIL) != 1
        || voodoo_pixel_counter(voodoo, VOODOO_PIXELS_IN) != 0) {
        fprintf(stderr, "lfb counters: pixels out %u, chroma fails %u, pixels in %u; expected 3, 1, 0\n",
                voodoo_pixel_counter(voodoo, VOODOO_PIXELS_OUT), voodoo_pixel_counter(voodoo, VOODOO_CHROMA_FAIL),
                voodoo_pixel_counter(voodoo, VOODOO_PIXELS_IN));
        failures++;
    }
    voodoo->gfx3d = NULL;
}

static uint32_t
lfb_random(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

/* A write of a sweep's case: 16 or 32 bits at an address. */
typedef struct lfb_write_t {
    uint32_t addr, val;
    int      wide;
} lfb_write_t;

#define LFB_WRITES 48

/* A state of the pixel pipeline for pixels written through it, and writes of the format into it, some of the key
   colour. Every register bit is taken at random, but an alpha local select of 3, which selects nothing, blend factors
   the register does not name, and a fog table that passes 255, which gfx3d holds there. */
static void
lfb_case(voodoo_t *voodoo, uint32_t *seed, lfb_write_t writes[LFB_WRITES])
{
    static const int formats[]  = { LFB_FORMAT_RGB565, LFB_FORMAT_ARGB1555, LFB_FORMAT_XRGB8888, LFB_FORMAT_ARGB8888,
                                    LFB_FORMAT_DEPTH_RGB565, LFB_FORMAT_DEPTH_ARGB1555, LFB_FORMAT_DEPTH };
    static const int sources[9] = { AFUNC_AZERO, AFUNC_ASRC_ALPHA, AFUNC_A_COLOR, AFUNC_ADST_ALPHA, AFUNC_AONE,
                                    AFUNC_AOMSRC_ALPHA, AFUNC_AOM_COLOR, AFUNC_AOMDST_ALPHA, AFUNC_ASATURATE };
    static const int dests[9]   = { AFUNC_AZERO, AFUNC_ASRC_ALPHA, AFUNC_A_COLOR, AFUNC_ADST_ALPHA, AFUNC_AONE,
                                    AFUNC_AOMSRC_ALPHA, AFUNC_AOM_COLOR, AFUNC_AOMDST_ALPHA, AFUNC_ACOLORBEFOREFOG };
    const int        format     = formats[lfb_random(seed) % (sizeof(formats) / sizeof(formats[0]))];
    const uint16_t   key16      = (uint16_t) lfb_random(seed);
    voodoo_params_t *p          = &voodoo->params;

    lfb_setup(voodoo, format, lfb_random(seed) & 1);
    p->fbzColorPath = lfb_random(seed) & 0x03ffffff;
    if (((p->fbzColorPath >> 5) & 3) == 3)
        p->fbzColorPath &= ~(1u << 5);
    p->fbzMode   = lfb_random(seed) & ~(FBZ_DRAW_MASK);
    p->alphaMode = (lfb_random(seed) & 0xff0000ff) | ((uint32_t) sources[lfb_random(seed) % 9] << 8)
        | ((uint32_t) dests[lfb_random(seed) % 9] << 12);
    p->fogMode    = lfb_random(seed) & (FOG_ENABLE | FOG_ADD | FOG_MULT | FOG_CONSTANT | FOG_Z | FOG_ALPHA);
    p->fogColor.r = (uint8_t) lfb_random(seed);
    p->fogColor.g = (uint8_t) lfb_random(seed);
    p->fogColor.b = (uint8_t) lfb_random(seed);
    for (int i = 0; i < 64; i++) {
        p->fogTable[i].fog  = (uint8_t) (lfb_random(seed) % 192);
        p->fogTable[i].dfog = (uint8_t) lfb_random(seed);
    }
    p->color0      = lfb_random(seed);
    p->zaColor     = lfb_random(seed);
    p->stipple     = lfb_random(seed);
    p->chromaKey_r = rgb565[key16].r;
    p->chromaKey_g = rgb565[key16].g;
    p->chromaKey_b = rgb565[key16].b;
    p->chromaKey   = ((uint32_t) p->chromaKey_r << 16) | ((uint32_t) p->chromaKey_g << 8) | (uint32_t) p->chromaKey_b;

    for (int i = 0; i < LFB_WRITES; i++) {
        const int x     = (int) (lfb_random(seed) % WIDTH);
        const int y     = (int) (lfb_random(seed) % HEIGHT);
        const int keyed = !(lfb_random(seed) & 3);

        writes[i].val  = lfb_random(seed);
        writes[i].wide = (lfb_random(seed) & 1) || (format == LFB_FORMAT_XRGB8888) || (format == LFB_FORMAT_ARGB8888);
        writes[i].addr = lfb_address(format, (writes[i].wide && !lfb_wide(format)) ? (x & ~1) : x, y); /* a pair */
        /* a 16-bit write of a format with a depth and a colour takes one of the two */
        if (!writes[i].wide && lfb_wide(format))
            writes[i].addr |= lfb_random(seed) & 2;
        if (keyed && lfb_wide(format) && (format != LFB_FORMAT_DEPTH_RGB565) && (format != LFB_FORMAT_DEPTH_ARGB1555))
            writes[i].val = (writes[i].val & 0xff000000) | p->chromaKey;
        else if (keyed && (format == LFB_FORMAT_RGB565 || format == LFB_FORMAT_DEPTH_RGB565))
            writes[i].val = (writes[i].val & 0xffff0000) | key16;
    }
}

/* The first count writes of a case into video memory as it was before, through one of the paths. */
static void
lfb_write_some(voodoo_t *voodoo, voodoo_gfx3d_t *g, int path, const uint8_t *before, uint32_t stipple,
               const lfb_write_t writes[LFB_WRITES], int count)
{
    memcpy(voodoo->fb_mem, before, FB_SIZE);
    voodoo->params.stipple = stipple; /* which the rotate mode turns */
    lfb_path_begin(voodoo, g, path);
    for (int i = 0; i < count; i++) {
        if (writes[i].wide)
            voodoo_fb_writel(writes[i].addr, writes[i].val, voodoo);
        else
            voodoo_fb_writew(writes[i].addr, (uint16_t) writes[i].val, voodoo);
    }
}

/* Whether the first count writes of a case leave video memory alike through both paths. */
static int
lfb_alike(voodoo_t *voodoo, voodoo_gfx3d_t *g, const uint8_t *before, uint32_t stipple, const lfb_write_t writes[LFB_WRITES],
          int count)
{
    lfb_write_some(voodoo, g, 0, before, stipple, writes, count);
    memcpy(reference, voodoo->fb_mem, FB_SIZE);
    lfb_write_some(voodoo, g, 1, before, stipple, writes, count);
    return !memcmp(reference, voodoo->fb_mem, FB_SIZE);
}

/* Pixels written through the pixel pipeline come out of gfx3d as out of the renderer, in every byte of video memory,
   over states and writes taken at random. */
static void
check_lfb_pipeline(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    uint8_t    *before = malloc(FB_SIZE);
    uint32_t    seed   = 0x2545f491;
    lfb_write_t writes[LFB_WRITES];
    int         reported = 0;

    for (uint32_t i = 0; i < FB_SIZE; i += 4) {
        const uint32_t v = lfb_random(&seed);

        memcpy(before + i, &v, 4);
    }
    for (int n = 0; (n < 2000) && (reported < 4); n++) {
        uint32_t stipple;
        uint32_t at    = 0;
        int      count = 1;

        lfb_case(voodoo, &seed, writes);
        stipple = voodoo->params.stipple;
        if (lfb_alike(voodoo, g, before, stipple, writes, LFB_WRITES))
            continue;
        /* the first write that comes out differently, and its first word that does */
        while (lfb_alike(voodoo, g, before, stipple, writes, count))
            count++;
        while (reference[at] == voodoo->fb_mem[at])
            at++;
        at &= ~1u;
        fprintf(stderr,
                "lfb pipeline, case %d, write %d of %s %08x at %06x: %04x at %06x, the renderer's %04x, was %04x; lfbMode %x "
                "fbzMode %08x path %08x alphaMode %08x fogMode %02x zaColor %08x color0 %08x chromaKey %06x\n",
                n, count, writes[count - 1].wide ? "32 bits" : "16 bits", writes[count - 1].val, writes[count - 1].addr,
                load16(voodoo->fb_mem, at), at, load16(reference, at), load16(before, at), voodoo->lfbMode, voodoo->params.fbzMode,
                voodoo->params.fbzColorPath, voodoo->params.alphaMode, voodoo->params.fogMode, voodoo->params.zaColor,
                voodoo->params.color0, voodoo->params.chromaKey);
        failures++;
        reported++;
    }
    voodoo->gfx3d = NULL;
    free(before);
}

/* The Voodoo2's 2D engine by its rules, into a memory of its own: the model voodoo_v2_blit_start() and
   voodoo_v2_blit_data() are held to. Rows lie stride bytes apart from a base, both in bytes, or with the command's
   tiled bits in pages of 4096 bytes and rows of 64; a pixel's address wraps at the memory's size. */
typedef struct blt_model_t {
    uint8_t *fb;
    int      dst_x, dst_y, cur_x, size_x, size_y, x_dir, y_dir; /* a CPU-to-screen blit under way */
    int      launched;
} blt_model_t;

static uint32_t
blt_base(const voodoo_t *v, int dst)
{
    const uint32_t base = dst ? v->bltDstBaseAddr : v->bltSrcBaseAddr;

    return (v->bltCommand & (dst ? BLTCMD_DST_TILED : BLTCMD_SRC_TILED)) ? ((base & 0x3ff) << 12) : (base & 0x3ffff8);
}

static int
blt_stride(const voodoo_t *v, int dst)
{
    const int stride = dst ? v->bltDstXYStride : v->bltSrcXYStride;

    return (v->bltCommand & (dst ? BLTCMD_DST_TILED : BLTCMD_SRC_TILED)) ? ((stride & 0x3f) * 64) : (stride & 0xff8);
}

static uint32_t
blt_at(const voodoo_t *v, int dst, int x, int y)
{
    return blt_base(v, dst) + (uint32_t) (y * blt_stride(v, dst)) + (uint32_t) (x * 2);
}

/* Whether the other board of an SLI pair draws row y: the odd rows are the slave's. A board keeps its own rows a row
   apart, row y at y / 2, in a rectangle fill and a CPU-to-screen blit; the clip rectangle's rows are the blit's. */
static int
blt_others_row(const voodoo_t *voodoo, int y)
{
    return SLI_ENABLED && (((voodoo->initEnable & INITENABLE_SLI_MASTER_SLAVE) != 0) == !(y & 1));
}

static int
blt_row(const voodoo_t *voodoo, int y)
{
    return SLI_ENABLED ? (y >> 1) : y;
}

/* Whether the clip rectangle, when on, drops the pixel. */
static int
blt_clipped(const voodoo_t *v, int x, int y)
{
    return (v->bltCommand & BLIT_CLIPPING_ENABLED)
        && ((x < v->bltClipLeft) || (x >= v->bltClipRight) || (y < v->bltClipLowY) || (y >= v->bltClipHighY));
}

static int
blt_in_range(uint16_t p, uint32_t range)
{
    const int r = p >> 11;
    const int g = (p >> 5) & 0x3f;
    const int b = p & 0x1f;

    return (r >= (int) ((range >> 11) & 0x1f)) && (r <= (int) ((range >> 27) & 0x1f)) && (g >= (int) ((range >> 5) & 0x3f))
        && (g <= (int) ((range >> 21) & 0x3f)) && (b >= (int) (range & 0x1f)) && (b <= (int) ((range >> 16) & 0x1f));
}

/* A source pixel onto the destination's: one of the four raster operations, by whether each lies in its chroma range,
   a raster operation the four results of source and destination bits 11, 10, 01 and 00. */
static void
blt_mix(const voodoo_t *v, uint8_t *fb, uint32_t at, uint16_t src)
{
    const uint16_t dst  = load16(fb, at);
    const int      pass = (((v->bltCommand & BLIT_SRC_CHROMA) && blt_in_range(src, v->bltSrcChromaRange)) ? 2 : 0)
        | (((v->bltCommand & BLIT_DST_CHROMA) && blt_in_range(dst, v->bltDstChromaRange)) ? 1 : 0);
    const int rop = v->bltRop[pass];
    uint16_t  out = 0;

    for (int bit = 0; bit < 16; bit++)
        out |= (uint16_t) (((rop >> ((((src >> bit) & 1) << 1) | ((dst >> bit) & 1))) & 1) << bit);
    store16(fb, at, out);
}

static void
blt_model_start(const voodoo_t *v, blt_model_t *m)
{
    const int size_x = abs(v->bltSizeX);
    const int size_y = abs(v->bltSizeY);
    const int x_dir  = (v->bltSizeX > 0) ? 1 : -1;
    const int y_dir  = (v->bltSizeY > 0) ? 1 : -1;

    switch (v->bltCommand & BLIT_COMMAND_MASK) {
        case BLIT_COMMAND_SCREEN_TO_SCREEN: /* size + 1 pixels each way, each reading what those before it wrote */
            for (int y = 0; y <= size_y; y++)
                for (int x = 0; x <= size_x; x++) {
                    const int dx = v->bltDstX + x * x_dir;
                    const int dy = (v->bltDstY & 0x7ff) + y * y_dir;

                    if (!blt_clipped(v, dx, dy))
                        blt_mix(v, m->fb, blt_at(v, 1, dx, dy),
                                load16(m->fb, blt_at(v, 0, v->bltSrcX + x * x_dir, (v->bltSrcY & 0x7ff) + y * y_dir)));
                }
            break;
        case BLIT_COMMAND_CPU_TO_SCREEN:
            m->launched = 1;
            break;
        case BLIT_COMMAND_RECT_FILL: /* size + 1 rows of size pixels, of the foreground */
            for (int y = 0; y <= size_y; y++)
                for (int x = 0; x < size_x; x++) {
                    const int dx = v->bltDstX + x * x_dir;
                    const int dy = (v->bltDstY & 0x7ff) + y * y_dir;

                    if (!blt_others_row(v, dy) && !blt_clipped(v, dx, dy))
                        store16(m->fb, blt_at(v, 1, dx, blt_row(v, dy)), v->bltColorFg);
                }
            break;
        case BLIT_COMMAND_SGRAM_FILL: /* whole pages of 4096 bytes from page Y, size + 1 of them */
            for (int y = 0; y <= (v->bltSizeY & 0x3ff); y++)
                for (uint32_t x = 0; x < 4096; x += 2)
                    store16(m->fb, (uint32_t) ((v->bltDstY & 0x3ff) + y) * 4096 + x, v->bltColorFg);
            break;
        default:
            break;
    }
}

/* A word of a CPU-to-screen blit: 32 pixels of a bit each from bit 0, the foreground where set, two of 16 bits, or one
   of 24 in the order the command names, truncated to RGB565 or dithered into it by the destination's column and row.
   A row takes pixels up to its size, counted from 0; the word that passes it ends the row, and its other bits are
   lost. A size below 0 takes none. */
static void
blt_model_data(const voodoo_t *v, blt_model_t *m, uint32_t data)
{
    const uint32_t format = v->bltCommand & BLIT_SRC_FORMAT;
    const int      swap   = ((v->bltCommand & BLIT_SRC_RGB_FORMAT) == BLIT_SRC_RGB_ABGR)
        || ((v->bltCommand & BLIT_SRC_RGB_FORMAT) == BLIT_SRC_RGB_BGRA);
    int bits = 32;

    if ((v->bltCommand & BLIT_COMMAND_MASK) != BLIT_COMMAND_CPU_TO_SCREEN)
        return;
    if (m->launched) {
        m->dst_x    = v->bltDstX;
        m->dst_y    = v->bltDstY;
        m->cur_x    = 0;
        m->size_x   = v->bltSizeX;
        m->size_y   = v->bltSizeY;
        m->x_dir    = (v->bltSizeX > 0) ? 1 : -1;
        m->y_dir    = (v->bltSizeY > 0) ? 1 : -1;
        m->launched = 0;
    }
    while (bits && (m->cur_x <= m->size_x)) {
        const int x   = m->dst_x + m->cur_x * m->x_dir;
        uint16_t  src = 0;

        if ((format == BLIT_SRC_1BPP) || (format == BLIT_SRC_1BPP_BYTE_PACKED)) {
            src = (data & 1) ? v->bltColorFg : v->bltColorBg;
            data >>= 1;
            bits--;
        } else if (format == BLIT_SRC_16BPP) {
            src = swap ? (uint16_t) (((data & 0xf800) >> 11) | (data & 0x07c0) | ((data & 0x0038) << 11)) : (uint16_t) data;
            data >>= 16;
            bits -= 16;
        } else if (format <= BLIT_SRC_24BPP_DITHER_4X4) {
            const int at = ((v->bltCommand & BLIT_SRC_RGB_FORMAT) >= BLIT_SRC_RGB_RGBA) ? 8 : 0; /* past the alpha */
            int       r  = (int) ((data >> (at + (swap ? 0 : 16))) & 0xff);
            int       g  = (int) ((data >> (at + 8)) & 0xff);
            int       b  = (int) ((data >> (at + (swap ? 16 : 0))) & 0xff);

            if (format == BLIT_SRC_24BPP_DITHER_2X2) {
                r = dither_rb2x2[r][m->dst_y & 1][x & 1];
                g = dither_g2x2[g][m->dst_y & 1][x & 1];
                b = dither_rb2x2[b][m->dst_y & 1][x & 1];
            } else if (format == BLIT_SRC_24BPP_DITHER_4X4) {
                r = dither_rb[r][m->dst_y & 3][x & 3];
                g = dither_g[g][m->dst_y & 3][x & 3];
                b = dither_rb[b][m->dst_y & 3][x & 3];
            }
            src  = (uint16_t) ((b >> 3) | ((g & 0xfc) << 3) | ((r & 0xf8) << 8));
            bits = 0;
        }
        if (!blt_others_row(v, m->dst_y) && !blt_clipped(v, x, m->dst_y))
            blt_mix(v, m->fb, blt_at(v, 1, x, blt_row(v, m->dst_y)), src);
        m->cur_x++;
    }
    if (m->cur_x > m->size_x) {
        m->size_y--;
        if (m->size_y >= 0) {
            m->cur_x = 0;
            m->dst_y += m->y_dir;
        }
    }
}

/* Registers of the 2D engine taken at random, as the register writes store them, for blits of a few dozen pixels;
   one case in four on a board of an SLI pair. */
static void
blt_case(voodoo_t *v, uint32_t *seed)
{
    static voodoo_set_t pair = { .nr_cards = 2 };

    const uint32_t used = BLIT_COMMAND_MASK | BLIT_SRC_FORMAT | BLIT_SRC_RGB_FORMAT | BLIT_SRC_CHROMA | BLIT_DST_CHROMA
        | BLTCMD_SRC_TILED | BLTCMD_DST_TILED | BLIT_CLIPPING_ENABLED;
    const uint32_t sizes = lfb_random(seed);
    uint32_t       val;

    v->bltCommand     = lfb_random(seed) & used & ~4u; /* the four commands */
    v->set            = (lfb_random(seed) & 3) ? NULL : &pair;
    v->fbiInit1       = FBIINIT1_SLI_ENABLE;
    v->initEnable     = lfb_random(seed) & INITENABLE_SLI_MASTER_SLAVE;
    v->bltSrcBaseAddr = lfb_random(seed) & 0x3fffff;
    v->bltDstBaseAddr = lfb_random(seed) & 0x3fffff;
    v->bltSrcXYStride = (int) (lfb_random(seed) & 0xfff);
    v->bltDstXYStride = (int) (lfb_random(seed) & 0xfff);
    v->bltSrcX        = (int) (lfb_random(seed) & 0x7ff);
    v->bltSrcY        = (int) (lfb_random(seed) & 0x7ff);
    v->bltDstX        = (int) (lfb_random(seed) & 0x7ff);
    v->bltDstY        = (int) (lfb_random(seed) & 0x7ff);
    v->bltSizeX       = (int) (sizes % 81) - 40;
    v->bltSizeY       = (int) ((sizes >> 8) % 25) - 12;
    if ((v->bltCommand & BLIT_COMMAND_MASK) == BLIT_COMMAND_SGRAM_FILL)
        v->bltSizeY &= 3;
    for (int i = 0; i < 4; i++)
        v->bltRop[i] = (int) (lfb_random(seed) & 0xf);
    v->bltColorFg   = (uint16_t) lfb_random(seed);
    v->bltColorBg   = (uint16_t) lfb_random(seed);
    /* the clip rectangle about where the blit starts, its edges on either side of it */
    v->bltClipLeft  = v->bltDstX - 40 + (int) (lfb_random(seed) % 48);
    v->bltClipRight = v->bltDstX - 8 + (int) (lfb_random(seed) % 48);
    v->bltClipLowY  = (v->bltDstY & 0x7ff) - 12 + (int) (lfb_random(seed) % 16);
    v->bltClipHighY = (v->bltDstY & 0x7ff) - 4 + (int) (lfb_random(seed) % 16);
    /* one case in three copies within one buffer over itself, a few pixels along */
    if (!(lfb_random(seed) % 3)) {
        v->bltCommand &= ~(uint32_t) BLTCMD_SRC_TILED;
        v->bltCommand |= (v->bltCommand & BLTCMD_DST_TILED) ? BLTCMD_SRC_TILED : 0;
        v->bltSrcBaseAddr = v->bltDstBaseAddr;
        v->bltSrcXYStride = v->bltDstXYStride;
        v->bltSrcX        = (v->bltDstX - 6 + (int) (lfb_random(seed) % 13)) & 0x7ff;
        v->bltSrcY        = (v->bltDstY - 3 + (int) (lfb_random(seed) % 7)) & 0x7ff;
    }
    /* the ranges as the two registers hold them, a channel's low bound mostly below its high one */
    val                  = lfb_random(seed);
    v->bltSrcChromaRange = (lfb_random(seed) & 1) ? val : ((val & 0x0000ffff) | 0xffff0000u);
    val                  = lfb_random(seed);
    v->bltDstChromaRange = (lfb_random(seed) & 1) ? val : ((val & 0x0000ffff) | 0xffff0000u);
    v->bltSrcChromaMinB  = (int) (v->bltSrcChromaRange & 0x1f);
    v->bltSrcChromaMinG  = (int) ((v->bltSrcChromaRange >> 5) & 0x3f);
    v->bltSrcChromaMinR  = (int) ((v->bltSrcChromaRange >> 11) & 0x1f);
    v->bltSrcChromaMaxB  = (int) ((v->bltSrcChromaRange >> 16) & 0x1f);
    v->bltSrcChromaMaxG  = (int) ((v->bltSrcChromaRange >> 21) & 0x3f);
    v->bltSrcChromaMaxR  = (int) ((v->bltSrcChromaRange >> 27) & 0x1f);
    v->bltDstChromaMinB  = (int) (v->bltDstChromaRange & 0x1f);
    v->bltDstChromaMinG  = (int) ((v->bltDstChromaRange >> 5) & 0x3f);
    v->bltDstChromaMinR  = (int) ((v->bltDstChromaRange >> 11) & 0x1f);
    v->bltDstChromaMaxB  = (int) ((v->bltDstChromaRange >> 16) & 0x1f);
    v->bltDstChromaMaxG  = (int) ((v->bltDstChromaRange >> 21) & 0x3f);
    v->bltDstChromaMaxR  = (int) ((v->bltDstChromaRange >> 27) & 0x1f);
}

#define BLT_WORDS 40

/* The Voodoo2's blits leave video memory as the model's rules do, in every byte, over registers and data taken at
   random: a launch, then for a CPU-to-screen blit words enough for a few rows. Into video memory at once, as without
   a host GPU, then through gfx3d's renderer. */
static void
check_v2_blits(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const char *const ways[2]  = { "in memory", "through the renderer" };
    uint8_t                 *before   = malloc(FB_SIZE);
    uint32_t                 seed     = 0x9e3779b9;
    int                      reported = 0;
    uint32_t                 data[BLT_WORDS];
    blt_model_t              model;

    for (uint32_t i = 0; i < FB_SIZE; i += 4) {
        const uint32_t v = lfb_random(&seed);

        memcpy(before + i, &v, 4);
    }
    for (int n = 0; (n < 3000) && (reported < 4); n++) {
        const int words = (int) (lfb_random(&seed) % BLT_WORDS);

        blt_case(voodoo, &seed);
        for (int i = 0; i < words; i++)
            data[i] = lfb_random(&seed);
        memcpy(reference, before, FB_SIZE);
        memset(&model, 0, sizeof(model));
        model.fb = reference;
        blt_model_start(voodoo, &model);
        for (int i = 0; i < words; i++)
            blt_model_data(voodoo, &model, data[i]);

        for (int way = 0; way < 2; way++) {
            uint32_t at = 0;

            voodoo->gfx3d = way ? g : NULL;
            voodoo_gfx3d_synchronize(g);
            memcpy(voodoo->fb_mem, before, FB_SIZE);
            voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
            voodoo_v2_blit_start(voodoo);
            for (int i = 0; i < words; i++)
                voodoo_v2_blit_data(voodoo, data[i]);
            voodoo_v2_blit_flush(voodoo); /* a row the words left under way */
            voodoo_gfx3d_synchronize(g);
            if (!memcmp(reference, voodoo->fb_mem, FB_SIZE))
                continue;
            while (reference[at] == voodoo->fb_mem[at])
                at++;
            at &= ~1u;
            fprintf(stderr,
                    "v2 blit %s, case %d: %04x at %06x, the model's %04x, was %04x; command %08x src %d,%d dst %d,%d size "
                    "%d,%d rops %x %x %x %x, %d words, SLI %d\n",
                    ways[way], n, load16(voodoo->fb_mem, at), at, load16(reference, at), load16(before, at), voodoo->bltCommand,
                    voodoo->bltSrcX, voodoo->bltSrcY, voodoo->bltDstX, voodoo->bltDstY, voodoo->bltSizeX, voodoo->bltSizeY,
                    voodoo->bltRop[0], voodoo->bltRop[1], voodoo->bltRop[2], voodoo->bltRop[3], words, voodoo->set != NULL);
            failures++;
            reported++;
        }
    }
    voodoo->gfx3d    = NULL;
    voodoo->set      = NULL;
    voodoo->fbiInit1 = 0;
    free(before);
}

/* A CPU-to-screen blit's pixels wait for their row to end, and a flush, which every register write but a data word
   starts with, draws those that wait, where the row left off: two words of a row of ten pixels, a flush after each,
   are its first four pixels, and a flush with nothing waiting draws nothing. */
static void
check_v2_blit_flush(voodoo_t *voodoo)
{
    static const uint16_t expected[6] = { 0x1111, 0x2222, 0x3333, 0x4444, 0, 0 };

    memset(voodoo->fb_mem, 0, FB_SIZE);
    voodoo->gfx3d          = NULL;
    voodoo->set            = NULL;
    voodoo->bltCommand     = BLIT_COMMAND_CPU_TO_SCREEN | BLIT_SRC_16BPP;
    voodoo->bltDstBaseAddr = 0;
    voodoo->bltDstXYStride = ROW_BYTES;
    voodoo->bltDstX        = 4;
    voodoo->bltDstY        = 3;
    voodoo->bltSizeX       = 9;
    voodoo->bltSizeY       = 0;
    for (int i = 0; i < 4; i++)
        voodoo->bltRop[i] = 0xc;
    voodoo_v2_blit_start(voodoo);
    voodoo_v2_blit_data(voodoo, 0x22221111);
    voodoo_v2_blit_flush(voodoo);
    voodoo_v2_blit_flush(voodoo);
    voodoo_v2_blit_data(voodoo, 0x44443333);
    voodoo_v2_blit_flush(voodoo);
    for (int x = 0; x < 6; x++) {
        const uint16_t got = load16(voodoo->fb_mem, address(0, 0, ROW_BYTES, 4 + x, 3));

        if (got != expected[x]) {
            fprintf(stderr, "v2 blit flush, pixel %d: %04x, expected %04x\n", x, got, expected[x]);
            failures++;
        }
    }
}

#define B2D_BASE 0x10000u

static uint32_t
b2d_xy(int x, int y)
{
    return ((uint32_t) x & 0x1fff) | (((uint32_t) y & 0x1fff) << 16);
}

/* The engine's registers as a reset leaves them, but for a destination of 16-bit pixels in rows of ROW_BYTES at
   B2D_BASE, zeroed, with nothing clipped. */
static void
b2d_canvas(voodoo_t *voodoo)
{
    memset(&voodoo->banshee_blt, 0, sizeof(voodoo->banshee_blt));
    memset(voodoo->fb_mem + B2D_BASE, 0, 64 * ROW_BYTES);
    voodoo_2d_reg_writel(voodoo, 0x10, B2D_BASE);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | (3 << 16));
    voodoo_2d_reg_writel(voodoo, 0x0c, 0x0fff0fff);
}

static void
b2d_expect(const voodoo_t *voodoo, const char *what, int x, int y, uint16_t expected)
{
    uint16_t got;

    memcpy(&got, voodoo->fb_mem + B2D_BASE + (uint32_t) y * ROW_BYTES + (uint32_t) x * 2, 2);
    if (got != expected) {
        fprintf(stderr, "banshee 2d, %s: pixel %d, %d is %04x, expected %04x\n", what, x, y, got, expected);
        failures++;
    }
}

/* Every 2D register the Banshee spec's map gives R/W reads back its bit fields (r1.1 "2D Register Map"): colorPattern
   and its two aliases are one store, and lineStyle reads the stipple position a line left. Found by tdreg's 2d
   suite: reads of ten registers gave all ones, and the base addresses lost their tiled bit. */
static void
check_banshee_reg_readback(voodoo_t *voodoo)
{
    static const struct {
        uint32_t addr;
        uint32_t mask;
    } regs[] = {
        { 0x08, 0x0fff0fff },
        { 0x0c, 0x0fff0fff },
        { 0x10, 0x80ffffff },
        { 0x14, 0x00073fff },
        { 0x18, 0x00ffffff },
        { 0x1c, 0x00ffffff },
        { 0x20, 0x00ffffff },
        { 0x24, 0x00ffffff },
        { 0x28, 0x8000ffff },
        { 0x2c, 0x8000ffff },
        { 0x30, 0x00ffffff },
        { 0x34, 0x80ffffff },
        { 0x38, 0x0000000f },
        { 0x3c, 0xffffffff },
        { 0x40, 0x1fff1fff },
        { 0x4c, 0x0fff0fff },
        { 0x50, 0x0fff0fff },
        { 0x54, 0x00ff3fff },
        { 0x58, 0x1fff1fff },
        { 0x5c, 0x1fff1fff },
        { 0x60, 0xffffffff },
        { 0x64, 0xffffffff },
        { 0x68, 0x1fff1fff },
        { 0x6c, 0x1fff1fff },
        { 0x70, 0xffffff00 },
    };
    char what[96];

    memset(&voodoo->banshee_blt, 0, sizeof(voodoo->banshee_blt));
    for (unsigned int i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        const uint32_t probe = (0x9e3779b1u * (i + 1)) & regs[i].mask;
        uint32_t       got;

        voodoo_2d_reg_writel(voodoo, regs[i].addr, probe);
        got = voodoo_2d_reg_readl(voodoo, regs[i].addr) & regs[i].mask;
        if (got != probe) {
            snprintf(what, sizeof(what), "2D register %03x reads %08x, not %08x", regs[i].addr, got, probe);
            fail(what);
        }
    }
    voodoo_2d_reg_writel(voodoo, 0x44, 0x01234567);
    voodoo_2d_reg_writel(voodoo, 0x104, 0x89abcdef);
    if ((voodoo_2d_reg_readl(voodoo, 0x100) != 0x01234567) || (voodoo_2d_reg_readl(voodoo, 0x48) != 0x89abcdef))
        fail("2D pattern0Alias and pattern1Alias read other than colorPattern 0 and 1");

    /* a stippled line of 20 pixels from position 3 + 1/5 of a 10-bit mask, each bit 5 pixels: the next starts at 4 */
    voodoo_2d_reg_writel(voodoo, 0x10, 0x1000);
    voodoo_2d_reg_writel(voodoo, 0x14, 1024 | (3 << 16));
    voodoo_2d_reg_writel(voodoo, 0x08, 0);
    voodoo_2d_reg_writel(voodoo, 0x0c, 0x0fff0fff);
    voodoo_2d_reg_writel(voodoo, 0x3c, 0x2b7);
    voodoo_2d_reg_writel(voodoo, 0x40, 0x03010904);
    voodoo_2d_reg_writel(voodoo, 0x5c, 1 | (1 << 16));
    voodoo_2d_reg_writel(voodoo, 0x70, 0xf0001006); /* PATCOPY, stippled line */
    voodoo_2d_reg_writel(voodoo, 0x80, 20 | (1 << 16));
    if ((voodoo_2d_reg_readl(voodoo, 0x40) & 0x1fff1fff) != 0x07010904) {
        snprintf(what, sizeof(what), "2D lineStyle after a line reads %08x, not 07010904",
                 voodoo_2d_reg_readl(voodoo, 0x40));
        fail(what);
    }
}

/* Command bits 11:10 move dstXY on by dstSize after a blt or a fill (Banshee r1.1 command register). Found by tdreg's
   2d suite: dstXY stayed where the fill began. */
static void
check_banshee_dst_advance(voodoo_t *voodoo)
{
    memset(&voodoo->banshee_blt, 0, sizeof(voodoo->banshee_blt));
    voodoo_2d_reg_writel(voodoo, 0x10, 0x1000);
    voodoo_2d_reg_writel(voodoo, 0x14, 1024 | (3 << 16));
    voodoo_2d_reg_writel(voodoo, 0x34, 0x1000);
    voodoo_2d_reg_writel(voodoo, 0x54, 1024 | (3 << 16));
    voodoo_2d_reg_writel(voodoo, 0x0c, 0x0fff0fff);
    voodoo_2d_reg_writel(voodoo, 0x68, 6 | (4 << 16));
    voodoo_2d_reg_writel(voodoo, 0x6c, 2 | (1 << 16));
    voodoo_2d_reg_writel(voodoo, 0x70, 0xcc000d05); /* fill, both bits */
    voodoo_2d_reg_writel(voodoo, 0x70, 0xcc000505); /* fill, x only */
    if (voodoo_2d_reg_readl(voodoo, 0x6c) != (14 | (5 << 16)))
        fail("2D dstXY after fills that move it on is not past them");
    voodoo_2d_reg_writel(voodoo, 0x70, 0xcc000901); /* screen-to-screen blt, y only */
    if (voodoo_2d_reg_readl(voodoo, 0x6c) != (14 | (9 << 16)))
        fail("2D dstXY after a blt that moves it down is not below it");
}

/* The source key has no say in a fill, a line, a polygon or a blit of a monochrome source, which the specification
   has under commandExtra: "Enabling source colorkeying with monochrome source, or in line, polyline, polygon, or
   rectangle modes has no effect." With the key on and every colour in its range, each still draws by ROP0. */
static void
check_banshee_source_key(voodoo_t *voodoo)
{
    static const struct {
        const char *name;
        uint32_t    command;
        uint32_t    launch[2];
        int         launches;
        int         y; /* of the row a pixel is looked for in, at column 20 */
    } modes[5] = {
        { "fill",            COMMAND_CMD_RECTFILL,                    { 0x000a0014, 0 },          1, 10 },
        { "line",            COMMAND_CMD_LINE,                        { 0x000a001b, 0 },          1, 10 },
        { "polyline",        COMMAND_CMD_POLYLINE,                    { 0x000a001b, 0 },          1, 10 },
        /* from 20, 10 down to 20, 14 on the left and to 28, 14 on the right */
        { "polygon",         COMMAND_CMD_POLYFILL | COMMAND_INITIATE, { 0x000e0014, 0x000e001c }, 2, 11 },
        { "monochrome blit", COMMAND_CMD_HOST_TO_SCREEN_BLT,          { 0x000000ff, 0 },          1, 10 }
    };

    for (int m = 0; m < 5; m++) {
        b2d_canvas(voodoo);
        voodoo_2d_reg_writel(voodoo, 0x1c, 0xffffff); /* the source key's range: every colour */
        voodoo_2d_reg_writel(voodoo, 0x38, CMDEXTRA_SRC_COLORKEY);
        voodoo_2d_reg_writel(voodoo, 0x30, 0x555555); /* a key that matched would invert the destination */
        voodoo_2d_reg_writel(voodoo, 0x64, 0x1234);
        voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_1_BPP | SRC_FORMAT_PACKING_BYTE);
        voodoo_2d_reg_writel(voodoo, 0x5c, (modes[m].command == COMMAND_CMD_HOST_TO_SCREEN_BLT) ? 0 : b2d_xy(20, 10));
        voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(8, 1));
        voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
        voodoo_2d_reg_writel(voodoo, 0x70, modes[m].command | (0xccu << 24));
        for (int i = 0; i < modes[m].launches; i++)
            voodoo_2d_reg_writel(voodoo, 0x80, modes[m].launch[i]);
        b2d_expect(voodoo, modes[m].name, 20, modes[m].y, 0x1234);
    }
}

/* A line's stipple picks its source, the colour the ROP takes as S: the foreground where the stipple's bit is set,
   else the background, or with TRANS_MONO nothing; P is the pattern at each pixel, as a fill's ("colorFore will be
   used in the ROP in place of source data"). 3dfx's Windows 9x driver draws styled pens so, by ROPs of S. A line by
   P xor S over 0, and a transparent one by the pattern alone, through a colour pattern of a value a pixel. Found by
   tdreg's 2d suite: the stipple stood in for the pattern, and dashed pens drew solid. */
static void
check_banshee_line_source(voodoo_t *voodoo)
{
    b2d_canvas(voodoo);
    for (uint32_t i = 0; i < 32; i++)
        voodoo_2d_reg_writel(voodoo, 0x100 + i * 4, (0x4000 + i * 2) | ((0x4001 + i * 2) << 16));
    voodoo_2d_reg_writel(voodoo, 0x64, 0x07ff);
    voodoo_2d_reg_writel(voodoo, 0x60, 0xf800);
    voodoo_2d_reg_writel(voodoo, 0x3c, 0x5);
    for (int t = 0; t < 2; t++) {
        const int y = 5 + 2 * t;

        voodoo_2d_reg_writel(voodoo, 0x40, 3 << 8); /* four bits of a pixel each, from bit 0 */
        voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(10, y));
        voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(25, y));
        voodoo_2d_reg_writel(voodoo, 0x70,
                             COMMAND_CMD_LINE | COMMAND_INITIATE | COMMAND_STIPPLE_LINE | (t ? (COMMAND_TRANS_MONO | (0xf0u << 24)) : (0x96u << 24)));
        for (int x = 10; x <= 25; x++) {
            const int      set = (0x5 >> ((x - 10) % 4)) & 1;
            const uint16_t pat = (uint16_t) (0x4000 + (y % 8) * 8 + x % 8);

            b2d_expect(voodoo, t ? "transparent stippled line by P" : "stippled line by P xor S", x, y,
                       t ? (set ? pat : 0) : (uint16_t) (pat ^ (set ? 0x07ff : 0xf800)));
        }
    }
}

#define B2D_SOURCE 0x80000u

/* Without chip time, the device option's default, what the guest reads follows the host's threads: the FIFO entries
   they have not run, busy while the FIFO holds any or a command FIFO words, and a swap due once more retraces than its
   interval have passed since the last one shown. */
static void
check_answers_without_chip_time(voodoo_t *voodoo)
{
    voodoo->fifo_write_idx = 5;
    voodoo->fifo_read_idx  = 2;
    if (voodoo_chip_fifo_entries(voodoo) != 3 || !voodoo_chip_busy(voodoo))
        fail("untimed: 3 FIFO entries not run, and busy");
    voodoo->fifo_read_idx = 5;
    if (voodoo_chip_fifo_entries(voodoo) || voodoo_chip_busy(voodoo))
        fail("untimed: no FIFO entries, and idle");
    voodoo->cmdfifo_published[1] = ATOMIC_LOAD(voodoo->cmdfifo_fetched[1]) + 2;
    if (!voodoo_chip_busy(voodoo) || voodoo_chip_cmdfifo_taken(voodoo, 1) != ATOMIC_LOAD(voodoo->cmdfifo_fetched[1]))
        fail("untimed: busy with command FIFO words not fetched, and those fetched taken");
    voodoo->cmdfifo_published[1] = ATOMIC_LOAD(voodoo->cmdfifo_fetched[1]);

    voodoo->swaps_written = voodoo->swaps_shown + 1;
    voodoo->swap_pending  = 1;
    voodoo_chip_swap(voodoo, 1, 1);
    if (voodoo_chip_swaps_pending(voodoo) != 1 || voodoo_chip_retrace(voodoo))
        fail("untimed: a swap of interval 1 pending, not due at the first retrace");
    if (!voodoo_chip_retrace(voodoo))
        fail("untimed: a swap of interval 1 due at the second retrace");
    voodoo_chip_swap_shown(voodoo);
    voodoo->swap_pending = 0;
    if (voodoo_chip_swaps_pending(voodoo) || voodoo->retraces)
        fail("untimed: a swap shown, none pending and its retraces counted afresh");
    voodoo->fifo_write_idx = voodoo->fifo_read_idx = 0;
}

/* The clocks a 2D command charges chip time, from none. */
static uint32_t
b2d_charged(voodoo_t *voodoo, uint32_t command)
{
    memset(&voodoo->timing.unit, 0, sizeof(voodoo->timing.unit));
    voodoo_2d_reg_writel(voodoo, 0x70, command | COMMAND_INITIATE | (0xccu << 24));
    return voodoo->timing.unit.clocks;
}

static void
b2d_expect_clocks(const char *what, uint32_t got, uint32_t expected)
{
    if (got != expected) {
        fprintf(stderr, "banshee 2d, %s: %u clocks, expected %u\n", what, got, expected);
        failures++;
    }
}

/* The 2D engine runs in chip time at its datapath's rate, 128 bits a clock, "8 16-bit pixels are written per clock"
   (Banshee r1.1, Memory Architecture): each pixel written, and read from a source in video memory, a monochrome one
   a bit. A 40x10 fill of 16-bit pixels takes 50 clocks, a copy 100, an expansion of 1 bpp 54; a line a pixel a
   clock. */
static void
check_banshee_2d_costs(voodoo_t *voodoo)
{
    voodoo->chip_timing = 1;
    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x34, B2D_BASE);
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(0, 0));
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(40, 10));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(0, 20));
    b2d_expect_clocks("a 40x10 fill", b2d_charged(voodoo, COMMAND_CMD_RECTFILL), 40 * 10 * 16 / 128);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_16_BPP);
    b2d_expect_clocks("a 40x10 copy", b2d_charged(voodoo, COMMAND_CMD_SCREEN_TO_SCREEN_BLT), 40 * 10 * 32 / 128);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_1_BPP);
    b2d_expect_clocks("a 40x10 expansion", b2d_charged(voodoo, COMMAND_CMD_SCREEN_TO_SCREEN_BLT), (40 * 10 * 17 + 127) / 128);
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(10, 5));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(25, 5));
    b2d_expect_clocks("a line of 16 pixels", b2d_charged(voodoo, COMMAND_CMD_LINE), 16);
    voodoo->chip_timing = 0;
}

/* The texel pixel i along an axis of a stretch reads, by the engine's count: the error falls by the source's size a
   pixel, and each time it is below 0 it takes the destination's size and the texel steps. */
static int
b2d_stretch_texel(int i, int src_size, int dst_size, int error)
{
    int texel = 0;

    for (; i > 0; i--)
        for (error -= src_size; error < 0; error += dst_size)
            texel++;
    return texel;
}

/* b2d_canvas() with a stretch's registers: a source of 16-bit pixels in rows at B2D_SOURCE, pixel x, y of its first
   four by four holding y + 1 above x + 1, and two by two of them onto four by four at x, y. */
static void
b2d_stretch_canvas(voodoo_t *voodoo, int x, int y)
{
    b2d_canvas(voodoo);
    for (int v = 0; v < 4; v++)
        for (int u = 0; u < 4; u++) {
            const uint16_t texel = (uint16_t) (((v + 1) << 8) | (u + 1));

            memcpy(voodoo->fb_mem + B2D_SOURCE + (uint32_t) v * ROW_BYTES + (uint32_t) u * 2, &texel, 2);
        }
    voodoo_2d_reg_writel(voodoo, 0x34, B2D_SOURCE);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x58, b2d_xy(2, 2));
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(4, 4));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(x, y));
}

/* The texel pixel i along an axis of a stretch reads by the engine's own error term: the one under the pixel's
   centre, (i + 1/2) * src_size / dst_size rounded down. */
static int
b2d_stretch_centre(int i, int src_size, int dst_size)
{
    return ((2 * i + 1) * src_size) / (2 * dst_size);
}

/* The texel pixel i along an axis of b2d_stretch_canvas()'s stretch, two onto four, reads by an error register. */
static int
b2d_stretch_axis(int i, uint32_t error)
{
    return (error & 0x80000000u) ? b2d_stretch_texel(i, 2, 4, (int) (error & 0xffff)) : b2d_stretch_centre(i, 2, 4);
}

/* A stretch starts every blit from its own error terms: the engine's own along each axis, or the term of bresError0
   (down) and bresError1 (across) where the register's bit 31 says to use it ("If this bit is 0, the line and stretch
   blt engines will generate the initial error term automatically"). Two by two pixels onto four by four, twice with
   the registers as a reset leaves them and once with terms of their own. */
static void
check_banshee_stretch_error(voodoo_t *voodoo)
{
    static const struct {
        const char *name;
        uint32_t    error[2]; /* bresError0, bresError1 */
    } passes[3] = {
        { "stretch",             { 0, 0 }                   },
        { "stretch, again",      { 0, 0 }                   },
        { "stretch, with terms", { 0x80000001, 0x80000003 } }
    };

    b2d_stretch_canvas(voodoo, 20, 10);
    for (int p = 0; p < 3; p++) {
        voodoo_2d_reg_writel(voodoo, 0x28, passes[p].error[0]);
        voodoo_2d_reg_writel(voodoo, 0x2c, passes[p].error[1]);
        voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | COMMAND_INITIATE | (0xccu << 24));
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
                b2d_expect(voodoo, passes[p].name, 20 + x, 10 + y,
                           (uint16_t) (((b2d_stretch_axis(y, passes[p].error[0]) + 1) << 8) | (b2d_stretch_axis(x, passes[p].error[1]) + 1)));
    }
}

/* By its own error terms a stretch reads the texel under each pixel's centre, and so only texels inside its source:
   3dfx's NT 4.0 driver repeats a row it has stretched on the CPU by a stretch of that one row onto the rows below it
   (srcSize w by 1). One to four texels square onto one to eight pixels square. Found by tdreg's 2d suite: from half
   the destination's size a stretch of one row onto 20 read the row below it from the eleventh row on. */
static void
check_banshee_stretch_centres(voodoo_t *voodoo)
{
    b2d_stretch_canvas(voodoo, 20, 10);
    voodoo_2d_reg_writel(voodoo, 0x28, 0);
    voodoo_2d_reg_writel(voodoo, 0x2c, 0);
    for (int s = 1; s <= 4; s++)
        for (int d = 1; d <= 8; d++) {
            char what[48];

            snprintf(what, sizeof(what), "stretch of %d onto %d by its own terms", s, d);
            voodoo_2d_reg_writel(voodoo, 0x58, b2d_xy(s, s));
            voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(d, d));
            voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
            voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | COMMAND_INITIATE | (0xccu << 24));
            for (int y = 0; y < d; y++)
                for (int x = 0; x < d; x++)
                    b2d_expect(voodoo, what, 20 + x, 10 + y,
                               (uint16_t) (((b2d_stretch_centre(y, s, d) + 1) << 8) | (b2d_stretch_centre(x, s, d) + 1)));
        }
}

/* A write to the launch area starts a stretch from the source corner it holds, as it starts a blit ("The write to the
   launch area will be used to fill the srcXY register"). */
static void
check_banshee_stretch_launch(voodoo_t *voodoo)
{
    b2d_stretch_canvas(voodoo, 20, 10);
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | (0xccu << 24));
    voodoo_2d_reg_writel(voodoo, 0x80, b2d_xy(1, 1));
    b2d_expect(voodoo, "stretch from the launch area", 20, 10, 0x0202);
    b2d_expect(voodoo, "stretch from the launch area", 23, 13, 0x0303);
}

/* A stretch reads a colour pattern as the destination's pixels, as every command does: 16-bit pixels two a pattern
   register, the pattern's pixel 0, 0 at a destination column and row that are multiples of 8. */
static void
check_banshee_stretch_pattern(voodoo_t *voodoo)
{
    b2d_stretch_canvas(voodoo, 16, 8);
    for (uint32_t i = 0; i < 32; i++)
        voodoo_2d_reg_writel(voodoo, 0x100 + i * 4, (0x4000 + i * 2) | ((0x4001 + i * 2) << 16));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | COMMAND_INITIATE | (0xf0u << 24));
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            b2d_expect(voodoo, "stretch of a colour pattern", 16 + x, 8 + y, (uint16_t) (0x4000 + y * 8 + x));
}

/* What b2d_stretch_canvas() leaves at column x and row y of its stretch, by the engine's own error terms. */
static uint16_t
b2d_stretched(int x, int y)
{
    return (uint16_t) (((b2d_stretch_centre(y, 2, 4) + 1) << 8) | (b2d_stretch_centre(x, 2, 4) + 1));
}

/* A stretch with the command's DY goes up the screen from dstXY, its source up from srcXY, as a blit does: 3dfx's
   Voodoo3 driver for Windows 9x draws an icon so, 32 by 32 pixels onto 16 by 16 from the bottom row up, where the
   specification has the direction bits not apply to a stretch. DX does not turn it: it draws to the right. */
static void
check_banshee_stretch_direction(voodoo_t *voodoo)
{
    b2d_stretch_canvas(voodoo, 20, 13);
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(0, 1));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | COMMAND_INITIATE | COMMAND_DX | COMMAND_DY | (0xccu << 24));
    /* row y of the destination is the count's row 3 - y from the bottom, of the source's row 1 less its texel */
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            b2d_expect(voodoo, "stretch up the screen", 20 + x, 10 + y,
                       (uint16_t) (((2 - b2d_stretch_centre(3 - y, 2, 4)) << 8) | (b2d_stretch_centre(x, 2, 4) + 1)));
}

/* A stretch reads a tiled source by its tiles, as a blit does: the texel past a tile's last column is the first of
   the tile beside it, 4096 bytes on, not of the tile's next row. Two by two texels either side of the first tile's
   edge, 64 texels of 16 bits along. */
static void
check_banshee_stretch_tiles(voodoo_t *voodoo)
{
    b2d_stretch_canvas(voodoo, 20, 10);
    for (int v = 0; v < 2; v++)
        for (int u = 0; u < 2; u++) {
            const uint16_t texel = (uint16_t) (((v + 1) << 8) | (u + 1));

            memcpy(voodoo->fb_mem + B2D_SOURCE + (uint32_t) v * 128 + (u ? 4096 : 126), &texel, 2);
        }
    voodoo_2d_reg_writel(voodoo, 0x34, B2D_SOURCE | 0x80000000u);
    voodoo_2d_reg_writel(voodoo, 0x54, 8 | SRC_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(63, 0));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT | COMMAND_INITIATE | (0xccu << 24));
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            b2d_expect(voodoo, "stretch of a tiled source", 20 + x, 10 + y, b2d_stretched(x, y));
}

/* A host stretch of a bit a pixel waits for all of a row's bits, as a host blit does: a row of 8 from bit 25 of its
   first word ends in the second word, whose top bit of its first byte is the row's last pixel. */
static void
check_banshee_host_stretch_row(voodoo_t *voodoo)
{
    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, 4 | SRC_FORMAT_COL_1_BPP);
    voodoo_2d_reg_writel(voodoo, 0x58, b2d_xy(8, 1));
    voodoo_2d_reg_writel(voodoo, 0x5c, 25);
    voodoo_2d_reg_writel(voodoo, 0x64, 0x1234);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(8, 1));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT | (0xccu << 24));
    voodoo_2d_reg_writel(voodoo, 0x80, 0x7f000000); /* bits 25 to 31: the low seven of the word's last byte */
    voodoo_2d_reg_writel(voodoo, 0x80, 0x00000080);
    b2d_expect(voodoo, "host stretch of bits across two words", 20, 10, 0x1234);
    b2d_expect(voodoo, "host stretch of bits across two words", 27, 10, 0x1234);
}

/* b2d_canvas() with a blit's source: a row of bytes of a format in video memory at B2D_SOURCE, width pixels of
   which go onto 20, 10. */
static void
b2d_source(voodoo_t *voodoo, uint32_t format, const uint8_t *bytes, size_t len, int width)
{
    b2d_canvas(voodoo);
    memcpy(voodoo->fb_mem + B2D_SOURCE, bytes, len);
    voodoo_2d_reg_writel(voodoo, 0x34, B2D_SOURCE);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | format);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(width, 1));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
}

#define B2D_COPY (COMMAND_CMD_SCREEN_TO_SCREEN_BLT | COMMAND_INITIATE | (0xccu << 24))

/* The source key compares a source pixel as its own format holds it, whatever the blit converts it to: a grey of
   32 bits inside the key's range of 24, onto 16-bit pixels. */
static void
check_banshee_convert_key(voodoo_t *voodoo)
{
    static const uint8_t grey[4] = { 0x80, 0x80, 0x80, 0x00 };

    b2d_source(voodoo, SRC_FORMAT_COL_32_BPP, grey, sizeof(grey), 1);
    voodoo_2d_reg_writel(voodoo, 0x18, 0x707070);
    voodoo_2d_reg_writel(voodoo, 0x1c, 0x909090);
    voodoo_2d_reg_writel(voodoo, 0x38, CMDEXTRA_SRC_COLORKEY);
    voodoo_2d_reg_writel(voodoo, 0x30, 0xffffff); /* a pixel inside the range draws white */
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    b2d_expect(voodoo, "a converted pixel inside the source key", 20, 10, 0xffff);
}

/* A pixel converted to 32 bits has a top byte of 0 ("When any non-32bpp format is converted to 32bpp, the 8msbs of
   each pixel (i.e. the alpha channel) are filled with zeros"), and one of 16 bits fills its low bits from its top
   ones. */
static void
check_banshee_convert_wider(voodoo_t *voodoo)
{
    static const uint8_t packed[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
    static const uint8_t word[2]   = { 0x10, 0x84 }; /* 16 of 31 red, 32 of 63 green, 16 of 31 blue */
    const uint32_t       at        = B2D_BASE + 10 * ROW_BYTES + 20 * 4;
    uint32_t             got;

    b2d_source(voodoo, SRC_FORMAT_COL_24_BPP, packed, sizeof(packed), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    memcpy(&got, voodoo->fb_mem + at, 4);
    if (got != 0x00332211) {
        fprintf(stderr, "banshee 2d, 24 bits to 32: %08x, expected 00332211\n", got);
        failures++;
    }
    b2d_source(voodoo, SRC_FORMAT_COL_16_BPP, word, sizeof(word), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    memcpy(&got, voodoo->fb_mem + at, 4);
    if (got != 0x00848284) {
        fprintf(stderr, "banshee 2d, 16 bits to 32: %08x, expected 00848284\n", got);
        failures++;
    }
}

/* Format code 2 is 15 bpp, ARRR_RRGG_GGGB_BBBB, which 3dfx's NT 4.0 and 2000 drivers write for a 15 bpp desktop: the
   specification's code table leaves it out, but its text ("8, 15, 16, 24, or 32") and its conversion table have it.
   A fill writes the foreground as it is; a blit of 15 bpp onto itself is direct, top bit and all; 16 bpp onto 15
   drops green's low bit, and 15 onto 16 and 32 widens each channel by its top bits, with a top byte of 0. */
static void
check_banshee_15bpp(voodoo_t *voodoo)
{
    static const uint8_t pixel15[2] = { 0x10, 0xc2 }; /* the top bit, red 16, green 16, blue 16 */
    static const uint8_t pixel16[2] = { 0x30, 0x84 }; /* red 16, green 33, blue 16 */
    const uint32_t       at         = B2D_BASE + 10 * ROW_BYTES + 20 * 4;
    uint32_t             got;

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | (2 << 16));
    voodoo_2d_reg_writel(voodoo, 0x64, 0xc210);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(2, 1));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_RECTFILL | COMMAND_INITIATE | (0xccu << 24));
    b2d_expect(voodoo, "a fill at 15 bpp", 21, 10, 0xc210);

    b2d_source(voodoo, 2 << 16, pixel15, sizeof(pixel15), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | (2 << 16));
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    b2d_expect(voodoo, "15 bpp onto 15 bpp", 20, 10, 0xc210);

    b2d_source(voodoo, SRC_FORMAT_COL_16_BPP, pixel16, sizeof(pixel16), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | (2 << 16));
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    b2d_expect(voodoo, "16 bpp onto 15 bpp", 20, 10, 0x4210);

    b2d_source(voodoo, 2 << 16, pixel15, sizeof(pixel15), 1);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    b2d_expect(voodoo, "15 bpp onto 16 bpp", 20, 10, 0x8430);

    b2d_source(voodoo, 2 << 16, pixel15, sizeof(pixel15), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    memcpy(&got, voodoo->fb_mem + at, 4);
    if (got != 0x00848484) {
        fprintf(stderr, "banshee 2d, 15 bpp onto 32: %08x, expected 00848484\n", got);
        failures++;
    }
}

/* The engine converts neither indices of 8 bits into colours nor colours into indices (the specification's table
   has both "not supported"): such a blit draws nothing. */
static void
check_banshee_convert_indices(voodoo_t *voodoo)
{
    static const uint8_t ones[2] = { 0xff, 0xff };

    b2d_source(voodoo, SRC_FORMAT_COL_8_BPP, ones, sizeof(ones), 1);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    b2d_expect(voodoo, "indices onto 16-bit pixels", 20, 10, 0);
    b2d_source(voodoo, SRC_FORMAT_COL_16_BPP, ones, sizeof(ones), 1);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_8_BPP);
    voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
    if (voodoo->fb_mem[B2D_BASE + 10 * ROW_BYTES + 20]) {
        fprintf(stderr, "banshee 2d, 16-bit pixels onto indices: drew %02x\n", voodoo->fb_mem[B2D_BASE + 10 * ROW_BYTES + 20]);
        failures++;
    }
}

/* A 4:2:2 pixel as the RGB565 the engine makes of it: red, green and blue by ITU-R BT.601 over the whole of 0 to
   255 in 8 fraction bits, each held to a byte and cut to the format's bits. */
static uint16_t
b2d_yuv565(int y, int u, int v)
{
    int r = (256 * y + 359 * (v - 128)) >> 8;
    int g = (256 * y - 88 * (u - 128) - 183 * (v - 128)) >> 8;
    int b = (256 * y + 453 * (u - 128)) >> 8;

    r = (r < 0) ? 0 : ((r > 255) ? 255 : r);
    g = (g < 0) ? 0 : ((g > 255) ? 255 : g);
    b = (b < 0) ? 0 : ((b > 255) ? 255 : b);
    return (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* A blit from 4:2:2 draws a pixel for each of the source's, of 16 bits there, with the chroma of the pair it is in:
   four pixels of two pairs, as YUYV and as UYVY, and no fifth. */
static void
check_banshee_convert_yuv(voodoo_t *voodoo)
{
    static const uint8_t luma[4]      = { 0x40, 0x80, 0xc0, 0xff };
    static const uint8_t chroma[2][2] = {
        { 0xc0, 0x40 },
        { 0x80, 0x80 }
    }; /* U and V of each pair */

    for (int uyvy = 0; uyvy < 2; uyvy++) {
        uint8_t source[8];

        for (int pair = 0; pair < 2; pair++) {
            source[pair * 4 + (uyvy ? 1 : 0)] = luma[pair * 2];
            source[pair * 4 + (uyvy ? 0 : 1)] = chroma[pair][0];
            source[pair * 4 + (uyvy ? 3 : 2)] = luma[pair * 2 + 1];
            source[pair * 4 + (uyvy ? 2 : 3)] = chroma[pair][1];
        }
        b2d_source(voodoo, uyvy ? SRC_FORMAT_COL_UYVY : SRC_FORMAT_COL_YUYV, source, sizeof(source), 4);
        voodoo_2d_reg_writel(voodoo, 0x70, B2D_COPY);
        for (int x = 0; x < 4; x++)
            b2d_expect(voodoo, uyvy ? "UYVY onto 16-bit pixels" : "YUYV onto 16-bit pixels", 20 + x, 10,
                       b2d_yuv565(luma[x], chroma[x / 2][0], chroma[x / 2][1]));
        b2d_expect(voodoo, uyvy ? "UYVY onto 16-bit pixels, past its width" : "YUYV onto 16-bit pixels, past its width", 24, 10, 0);
    }
}

/* A host blit's row is held to what the engine keeps of one, 16384 bytes: the words of a longer row are dropped, and
   write over nothing that follows the row, neither the size of a row, right after it, nor the stipple's mask size,
   last. A row packed to no bytes, of no pixels, is dropped too, and does not hold the engine in it for ever. */
static void
check_banshee_host_row_bound(voodoo_t *voodoo)
{
    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x14, ROW_BYTES | DST_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x40, 5 << 8);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(8000, 1));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (int word = 0; word < 4200; word++)
        voodoo_2d_reg_writel(voodoo, 0x80, sizeof(voodoo->banshee_blt.host_data) + 4); /* a count that would run on */
    if ((voodoo->banshee_blt.host_data_size_dest != 8000 * 4) || (voodoo->banshee_blt.line_bit_mask_size != 5))
        fail("banshee 2d: a host blit's row ran past what the engine holds of one");

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_16_BPP | SRC_FORMAT_PACKING_BYTE);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(0, 1));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    voodoo_2d_reg_writel(voodoo, 0x80, 0);
}

/* A packed host blit starts where srcXY's x says in the first word, as one by the stride does: its bit of the 32 or
   its byte of the 4, and the rows follow on in the words from there (Banshee r1.1 srcXY: "the alignment of the
   initial pixel in the blt within the first dword sent from the host", and the byte-packed example: "the srcXY
   register must be set in order to specify the initial alignment of the bitmask"). The last row's padding to its
   packing is never sent: the row is drawn once its pixels have come. Found by tdreg's 2d suite: the blitter started a
   packed blit at the first word's first byte, and then waited for the last row's padding. */
static void
check_banshee_host_packed_align(voodoo_t *voodoo)
{
    /* two rows of 12 bits packed to bytes, 2 a row, from bit 13: the stream sets bits 13-24 and 29-40 */
    static const uint32_t mono[2] = { 0x87ff0700, 0x000080ff };
    /* two rows of 3 16-bit pixels packed to words, from byte 2: 1111h to 6666h after a pad of 0eeeh */
    static const uint32_t rgb[4] = { 0x11110eee, 0x33332222, 0x55554444, 0x00006666 };
    /* the same packed to double words: each row padded by 0eeeh, the last row's padding not sent */
    static const uint32_t rgb_dword[4] = { 0x11110eee, 0x33332222, 0x44440eee, 0x66665555 };

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_1_BPP | SRC_FORMAT_PACKING_BYTE);
    voodoo_2d_reg_writel(voodoo, 0x60, 0x0f0f);
    voodoo_2d_reg_writel(voodoo, 0x64, 0x1234);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(12, 2));
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(13, 0));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (int i = 0; i < 2; i++)
        voodoo_2d_reg_writel(voodoo, 0x80, mono[i]);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 12; x++)
            b2d_expect(voodoo, "1 bpp packed to bytes from bit 13", 20 + x, 10 + y, 0x1234);

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_16_BPP | SRC_FORMAT_PACKING_WORD);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(3, 2));
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(2, 0));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (int i = 0; i < 4; i++)
        voodoo_2d_reg_writel(voodoo, 0x80, rgb[i]);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 3; x++)
            b2d_expect(voodoo, "16 bpp packed to words from byte 2", 20 + x, 10 + y, (uint16_t) (0x1111 * (1 + y * 3 + x)));

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_16_BPP | SRC_FORMAT_PACKING_DWORD);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(3, 2));
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(2, 0));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (int i = 0; i < 4; i++)
        voodoo_2d_reg_writel(voodoo, 0x80, rgb_dword[i]);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 3; x++)
            b2d_expect(voodoo, "16 bpp packed to double words from byte 2", 20 + x, 10 + y, (uint16_t) (0x1111 * (1 + y * 3 + x)));
}

/* b2d_canvas() with a host blit's registers: two rows of eight pixels of a bit each, a row a word, the foreground
   1234h, onto 20, 10. */
static void
b2d_host_rows(voodoo_t *voodoo)
{
    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_1_BPP | SRC_FORMAT_PACKING_DWORD);
    voodoo_2d_reg_writel(voodoo, 0x64, 0x1234);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(8, 2));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
}

/* A host blit's rows wait to be drawn together, and nothing gets ahead of them: a write to a register draws the
   rows that wait by the registers as they stood, here the foreground colour of the first of two rows, and
   voodoo_2d_flush() draws them with the blit short of its rows. */
static void
check_banshee_host_rows_wait(voodoo_t *voodoo)
{
    b2d_host_rows(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x80, 0xff);
    voodoo_2d_reg_writel(voodoo, 0x64, 0x5678);
    voodoo_2d_reg_writel(voodoo, 0x80, 0xff);
    b2d_expect(voodoo, "a host blit's row before the foreground changed", 20, 10, 0x1234);
    b2d_expect(voodoo, "a host blit's row after the foreground changed", 20, 11, 0x5678);

    b2d_host_rows(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x80, 0xff);
    voodoo_2d_flush(voodoo);
    b2d_expect(voodoo, "a host blit's first row of two, flushed", 27, 10, 0x1234);

    /* more rows than wait at once, 600 of 16 bytes: every one is drawn, in its place */
    b2d_host_rows(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x10, 0);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_16_BPP | SRC_FORMAT_PACKING_DWORD);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(8, 600));
    voodoo_2d_reg_writel(voodoo, 0x6c, 0);
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (uint32_t row = 0; row < 600; row++)
        for (uint32_t word = 0; word < 4; word++)
            voodoo_2d_reg_writel(voodoo, 0x80, (row + 1) * 0x00010001u);
    for (uint32_t row = 0; row < 600; row += 7)
        if (load16(voodoo->fb_mem, row * ROW_BYTES + 14) != (row + 1)) {
            fprintf(stderr, "banshee 2d: row %u of a host blit of 600 is %04x\n", row, load16(voodoo->fb_mem, row * ROW_BYTES + 14));
            failures++;
            break;
        }

    /* a row too long to wait, 2100 pixels of 32 bits, is drawn at once */
    b2d_host_rows(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x10, 0);
    voodoo_2d_reg_writel(voodoo, 0x14, 16384 | DST_FORMAT_COL_32_BPP);
    voodoo_2d_reg_writel(voodoo, 0x54, SRC_FORMAT_COL_32_BPP | SRC_FORMAT_PACKING_DWORD);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(2100, 2));
    voodoo_2d_reg_writel(voodoo, 0x6c, 0);
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_HOST_TO_SCREEN_BLT | (0xccu << 24));
    for (uint32_t word = 0; word < 2100; word++)
        voodoo_2d_reg_writel(voodoo, 0x80, 0x00c0ffee + word);
    voodoo_2d_flush(voodoo);
    if ((load16(voodoo->fb_mem, 0) != 0xffee) || (load16(voodoo->fb_mem, 2099 * 4) != (uint16_t) (0xffee + 2099)))
        fail("banshee 2d: a host blit's row too long to wait was not drawn");
}

#define B2D_CMDFIFO 0x1f0000u

/* The events the FIFO and its thread wait on, for the checks that run it. */
static void
fifo_events_create(voodoo_t *voodoo)
{
    voodoo->fifo_mutex          = thread_create_mutex();
    voodoo->wake_fifo_thread    = thread_create_event();
    voodoo->fifo_not_full_event = thread_create_event();
}

static void
fifo_events_destroy(voodoo_t *voodoo)
{
    thread_destroy_event(voodoo->fifo_not_full_event);
    thread_destroy_event(voodoo->wake_fifo_thread);
    thread_close_mutex(voodoo->fifo_mutex);
}

static void
fifo_thread_start(voodoo_t *voodoo)
{
    voodoo->fifo_thread_run = 1;
    voodoo->fifo_thread     = thread_create(voodoo_fifo_thread, voodoo);
}

static void
fifo_thread_stop(voodoo_t *voodoo)
{
    voodoo->fifo_thread_run = 0;
    thread_set_event(voodoo->wake_fifo_thread);
    thread_wait(voodoo->fifo_thread);
}

/* Runs a packet's words through the first or the second command FIFO on the FIFO's own thread, until the thread has
   read them and gone idle, however long a busy host keeps it from running. */
static void
run_cmdfifo(voodoo_t *voodoo, int second, const uint32_t *packet, uint32_t words)
{
    memcpy(voodoo->fb_mem + B2D_CMDFIFO, packet, words * sizeof(uint32_t));
    voodoo->cmdfifo_rp = voodoo->cmdfifo_rp_2 = B2D_CMDFIFO;
    voodoo->cmdfifo_depth_rd = voodoo->cmdfifo_depth_rd_2 = 0;
    voodoo->cmdfifo_depth_wr                              = second ? 0 : words;
    voodoo->cmdfifo_depth_wr_2                            = second ? words : 0;
    voodoo->cmdfifo_enabled                               = !second;
    voodoo->cmdfifo_enabled_2                             = second;
    fifo_thread_start(voodoo);
    thread_set_event(voodoo->wake_fifo_thread);
    for (int waited = 0; waited < 20000; waited++) {
        const struct timespec a_millisecond = { 0, 1000000 };

        if ((voodoo->cmdfifo_depth_rd == voodoo->cmdfifo_depth_wr) && (voodoo->cmdfifo_depth_rd_2 == voodoo->cmdfifo_depth_wr_2) && !voodoo->voodoo_busy)
            break;
        nanosleep(&a_millisecond, NULL);
    }
    fifo_thread_stop(voodoo);
    voodoo->cmdfifo_enabled = voodoo->cmdfifo_enabled_2 = 0;
}

/* Without chip time a guest that reads again without writing in between waits on the chip: the FIFO thread, idle as it
   batches writes, runs what it holds first, and the read finds the chip idle. Glide's sst1InitResetTmus polls status a
   hundred times after its last writes and needs it idle. A read right after a write does not wait, nor one while the
   thread waits on a swap's retrace, which only the guest's time brings. */
static void
check_untimed_reads_catch_up(voodoo_t *voodoo)
{
    fifo_events_create(voodoo);
    voodoo->swap_mutex  = thread_create_mutex();
    voodoo->chip_timing = 0;
    fifo_thread_start(voodoo);

    voodoo_queue_command(voodoo, FIFO_WRITEL_REG | SST_fogColor, 0x123456);
    voodoo_chip_time(voodoo);
    if (!voodoo_chip_busy(voodoo))
        fail("untimed: a read right after a write finds it queued");
    voodoo_chip_time(voodoo);
    if (voodoo_chip_busy(voodoo) || (voodoo->fifo_read_idx != voodoo->fifo_write_idx))
        fail("untimed: a read again without a write finds the write run and the chip idle");

    voodoo_queue_command(voodoo, FIFO_WRITEL_REG | SST_swapbufferCMD, 1); /* at the next retrace */
    voodoo_chip_time(voodoo);
    voodoo_chip_time(voodoo);
    if (!voodoo->swap_pending || !voodoo_chip_busy(voodoo))
        fail("untimed: a read again leaves the FIFO thread waiting on a swap's retrace, busy");
    voodoo->flush = 1; /* the swap is made at once */
    thread_set_event(voodoo->wake_fifo_thread);
    fifo_thread_stop(voodoo);
    voodoo->flush         = 0;
    voodoo->swaps_written = voodoo->swaps_shown;

    thread_close_mutex(voodoo->swap_mutex);
    voodoo->swap_mutex = NULL;
    fifo_events_destroy(voodoo);
    voodoo->fifo_write_idx = voodoo->fifo_read_idx = 0;
}

/* The FIFO draws a host blit's rows that wait once it has run the writes it holds, with the blit short of its rows,
   so that an idle engine has drawn what it was sent: after a run of 2D register writes, which the thread that
   flushes the FIFO runs here, and after a packet of the command FIFO, on the FIFO's own thread. */
static void
check_fifo_draws_waiting_rows(voodoo_t *voodoo)
{
    const uint32_t packet[2] = { (1u << 16) | ((0x2000u | 0x80u) << 1) | 1u, 0xff }; /* a word for the launch area */

    fifo_events_create(voodoo);

    b2d_host_rows(voodoo);
    voodoo_queue_command(voodoo, FIFO_WRITEL_2DREG | 0x80, 0xff);
    voodoo_flush(voodoo);
    b2d_expect(voodoo, "a host blit's first row of two, after the FIFO's writes", 20, 10, 0x1234);

    for (int second = 0; second < 2; second++) { /* each of the two command FIFOs */
        b2d_host_rows(voodoo);
        run_cmdfifo(voodoo, second, packet, 2);
        b2d_expect(voodoo, second ? "a host blit's first row of two, after the second command FIFO's packet" : "a host blit's first row of two, after the command FIFO's packet",
                   20, 10, 0x1234);
    }

    fifo_events_destroy(voodoo);
}

/* A packet 5 writes only the bytes its header leaves on: bits 29:26 disable bytes of its first data word, bits 25:22
   bytes of its last (Voodoo2 spec 11.3.8, Voodoo3 spec 12.1.8). Voodoo3's Glide sends the last bytes of a narrow
   8-bit mip level so, and a whole word would overwrite the level beside it. In linear frame buffer space, through
   each command FIFO, for a packet of two words and of one. */
static void
check_packet5_byte_disables(voodoo_t *voodoo)
{
    const uint32_t at          = 0x100000u;
    const uint32_t two[4]      = { (0x3u << 26) | (0x8u << 22) | (2u << 3) | 5u, at, 0xa1a2a3a4u, 0xb1b2b3b4u };
    const uint32_t one[3]      = { (0x9u << 26) | (1u << 3) | 5u, at, 0xc1c2c3c4u };
    const uint32_t two_want[2] = { 0xa1a25555u, 0x55b2b3b4u };

    fifo_events_create(voodoo);
    for (int second = 0; second < 2; second++) {
        memset(voodoo->fb_mem + at, 0x55, 8);
        run_cmdfifo(voodoo, second, two, 4);
        if ((load32(voodoo->fb_mem, at) != two_want[0]) || (load32(voodoo->fb_mem, at + 4) != two_want[1]))
            fail("packet 5: a byte its header disables in the first or the last of two words was written");
        memset(voodoo->fb_mem + at, 0x55, 8);
        run_cmdfifo(voodoo, second, one, 3);
        if (load32(voodoo->fb_mem, at) != 0x55c2c355u)
            fail("packet 5: a byte its header disables in a word alone was written");
    }
    fifo_events_destroy(voodoo);
}

/* A packet 5's base address names a 32-bit word (Voodoo3 spec 12.1.8: it must be aligned): the chip drops its low
   two bits, as MAME's packet_type_5 does. Voodoo3's Glide 2 sends a 16-bit two-texel-wide level's rows from a first
   row past 0 at 2 bytes a row, so the base of such a band is off a word. Through each command FIFO. */
static void
check_packet5_word_base(voodoo_t *voodoo)
{
    const uint32_t at     = 0x100000u;
    const uint32_t off[4] = { (2u << 3) | 5u, at + 6, 0xa1a2a3a4u, 0xb1b2b3b4u };

    fifo_events_create(voodoo);
    for (int second = 0; second < 2; second++) {
        memset(voodoo->fb_mem + at, 0x55, 16);
        run_cmdfifo(voodoo, second, off, 4);
        if ((load32(voodoo->fb_mem, at) != 0x55555555u) || (load32(voodoo->fb_mem, at + 4) != 0xa1a2a3a4u)
            || (load32(voodoo->fb_mem, at + 8) != 0xb1b2b3b4u) || (load32(voodoo->fb_mem, at + 12) != 0x55555555u))
            fail("packet 5: a base off a word did not write the words from the word it lies in");
    }
    fifo_events_destroy(voodoo);
}

/* An address past the end of video memory wraps to its start, a destination's and a source's alike: a fill of 16
   pixels from 8 before the end, and a copy of 16 from there. */
static void
check_banshee_wrap(voodoo_t *voodoo)
{
    b2d_canvas(voodoo);
    memset(voodoo->fb_mem, 0, 64);
    memset(voodoo->fb_mem + FB_SIZE - 64, 0, 64);
    voodoo_2d_reg_writel(voodoo, 0x10, FB_SIZE - 16);
    voodoo_2d_reg_writel(voodoo, 0x64, 0x1234);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(16, 1));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_RECTFILL | (0xccu << 24));
    voodoo_2d_reg_writel(voodoo, 0x80, 0);
    if ((load16(voodoo->fb_mem, FB_SIZE - 16) != 0x1234) || (load16(voodoo->fb_mem, FB_SIZE - 2) != 0x1234) || (load16(voodoo->fb_mem, 0) != 0x1234)
        || (load16(voodoo->fb_mem, 14) != 0x1234) || load16(voodoo->fb_mem, 16) || load16(voodoo->fb_mem, FB_SIZE - 18))
        fail("banshee 2d, wrap: a fill across the end of video memory is not 8 pixels at its end and 8 at its start");

    b2d_canvas(voodoo);
    voodoo_2d_reg_writel(voodoo, 0x34, FB_SIZE - 16);
    voodoo_2d_reg_writel(voodoo, 0x54, ROW_BYTES | SRC_FORMAT_COL_16_BPP);
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(16, 1));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(20, 10));
    voodoo_2d_reg_writel(voodoo, 0x70, COMMAND_CMD_SCREEN_TO_SCREEN_BLT | COMMAND_INITIATE | (0xccu << 24));
    b2d_expect(voodoo, "a copy from across the end of video memory", 27, 10, 0x1234);
    b2d_expect(voodoo, "a copy from across the end of video memory", 28, 10, 0x1234);
    b2d_expect(voodoo, "a copy from across the end of video memory", 35, 10, 0x1234);
}

/* A row the video-in port captured goes into its buffer in rows, or a tile's 128 bytes then the next tile's, and the
   pages it wrote and its display line are marked; what lies past video memory is dropped. */
static void
check_banshee_video_in(voodoo_t *voodoo)
{
    const uint32_t base = 3 * 4096 + 5 * 128;
    const uint32_t end  = voodoo->vram_max;
    uint8_t        row[300];
    int            wrong = 0;

    for (uint32_t k = 0; k < sizeof(row); k++)
        row[k] = (uint8_t) (k * 7 + 1);

    memset(voodoo->fb_mem, 0, FB_SIZE);
    memset(voodoo->changedvram, 0, (FB_SIZE >> 12) + 1);
    memset(voodoo->dirty_line, 0, sizeof(voodoo->dirty_line));
    voodoo_vin_store_row(voodoo, base, 0, row, sizeof(row), 17);
    if (memcmp(&voodoo->fb_mem[base], row, sizeof(row)) || voodoo->fb_mem[base - 1] || voodoo->fb_mem[base + sizeof(row)])
        fail("video in: a row is not its bytes in a row");
    if ((voodoo->changedvram[3] != 2) || voodoo->changedvram[2] || voodoo->changedvram[4] || !voodoo->dirty_line[17])
        fail("video in: a row's page or line is not marked");

    memset(voodoo->fb_mem, 0, FB_SIZE);
    memset(voodoo->changedvram, 0, (FB_SIZE >> 12) + 1);
    voodoo_vin_store_row(voodoo, base, 1, row, sizeof(row), 18);
    for (uint32_t k = 0; k < sizeof(row); k++)
        wrong |= voodoo->fb_mem[base + (k & 127) + (k >> 7) * 4096] != row[k];
    if (wrong || voodoo->fb_mem[base + 128] || voodoo->fb_mem[base + 2 * 4096 + 44])
        fail("video in: a tiled row is not 128 bytes a tile");
    if ((voodoo->changedvram[3] != 2) || (voodoo->changedvram[4] != 2) || (voodoo->changedvram[5] != 2) || voodoo->changedvram[6])
        fail("video in: a tiled row's pages are not marked");

    memset(voodoo->fb_mem, 0, FB_SIZE);
    voodoo->vram_max = 2 * 4096;
    voodoo_vin_store_row(voodoo, voodoo->vram_max - 8, 0, row, 16, 19);
    voodoo->vram_max = end;
    if (memcmp(&voodoo->fb_mem[2 * 4096 - 8], row, 8) || voodoo->fb_mem[2 * 4096])
        fail("video in: a row past video memory is not dropped there");
}

/* Channel c (red 0, green 1, blue 2) of the CLUT the board's 33 clutData entries make at value v: each 8 values from
   one entry to the next interpolated, rounding down. */
static int
clut_model(const voodoo_t *voodoo, int c, int v)
{
    const rgbvoodoo_t *lo = &voodoo->clutData[v >> 3];
    const rgbvoodoo_t *hi = &voodoo->clutData[(v >> 3) + 1];
    const int          a  = (c == 0) ? lo->r : ((c == 1) ? lo->g : lo->b);
    const int          b  = (c == 0) ? hi->r : ((c == 1) ? hi->g : hi->b);

    return (a * (8 - (v & 7)) + b * (v & 7)) >> 3;
}

/* A Voodoo 1 or 2 shows its front buffer through its CLUT, as the board's clutData registers make it: a pixel's 5- and
   6-bit channels take their top bits (zero low bits), each channel goes through the CLUT, and the pixel is stored
   opaque (top byte FFh). Every value of the CLUT is held to the model too. The screen filter takes the row's texels
   the same way but not through the CLUT, and its 24-bit pixels through it. Random CLUTs, buffers and rows, a row now
   and then across the end of video memory, where the address wraps. */
static void
check_voodoo_scanout(voodoo_t *voodoo)
{
    static uint32_t line[2048];
    static uint32_t texels[2048];
    static uint8_t  rgb[2048 * 3];
    uint32_t        seed = 0x3c6ef372;

    for (int n = 0; n < 200; n++) {
        const int across = !(n % 10);

        for (int e = 0; e < 33; e++) {
            const uint32_t v = lfb_random(&seed);

            voodoo->clutData[e].r = (uint8_t) (v >> 16);
            voodoo->clutData[e].g = (uint8_t) (v >> 8);
            voodoo->clutData[e].b = (uint8_t) v;
        }
        voodoo_scanout_clut(voodoo);
        for (int v = 0; v < 256; v++)
            if ((voodoo->clutData256[v].r != clut_model(voodoo, 0, v)) || (voodoo->clutData256[v].g != clut_model(voodoo, 1, v))
                || (voodoo->clutData256[v].b != clut_model(voodoo, 2, v))) {
                fprintf(stderr, "voodoo scan-out case %d: the CLUT at %d is not the model's\n", n, v);
                failures++;
                break;
            }
        for (uint32_t i = 0; i < FB_SIZE; i += 4) {
            const uint32_t v = lfb_random(&seed);

            memcpy(voodoo->fb_mem + i, &v, 4);
        }
        voodoo->h_disp       = 64 + (int) (lfb_random(&seed) % 1200);
        voodoo->row_width    = 2 * voodoo->h_disp + 64 * (int) (lfb_random(&seed) % 8);
        voodoo->front_offset = across ? (FB_SIZE - (uint32_t) voodoo->h_disp) : (lfb_random(&seed) % (FB_SIZE / 2));
        for (int r = 0; r < 4; r++) {
            const int y = across ? 0 : (int) (lfb_random(&seed) % 400);

            memset(line, 0, sizeof(line));
            memset(texels, 0, sizeof(texels));
            voodoo_scanout_line(voodoo, y, voodoo->h_disp, line);
            voodoo_scanout_texels(voodoo, y, voodoo->h_disp, texels);
            for (int x = 0; x < voodoo->h_disp; x++) {
                const uint32_t at       = (voodoo->front_offset + (uint32_t) y * (uint32_t) voodoo->row_width + 2 * (uint32_t) x) & (FB_SIZE - 1);
                const uint32_t pix      = voodoo->fb_mem[at] | ((uint32_t) voodoo->fb_mem[(at + 1) & (FB_SIZE - 1)] << 8);
                const int      v[3]     = { (int) ((pix >> 8) & 0xf8), (int) ((pix >> 3) & 0xfc), (int) ((pix << 3) & 0xf8) };
                uint32_t       expected = 0xff000000u;

                for (int c = 0; c < 3; c++)
                    expected |= (uint32_t) clut_model(voodoo, c, v[c]) << (16 - 8 * c);
                if (line[x] != expected) {
                    fprintf(stderr, "voodoo scan-out case %d: row %d pixel %d is %08x, expected %08x\n", n, y, x, line[x], expected);
                    failures++;
                    break;
                }
                if (texels[x] != (0xff000000u | ((uint32_t) v[0] << 16) | ((uint32_t) v[1] << 8) | (uint32_t) v[2])) {
                    fprintf(stderr, "voodoo scan-out case %d: row %d texel %d is %08x\n", n, y, x, texels[x]);
                    failures++;
                    break;
                }
            }
        }
        for (int i = 0; i < voodoo->h_disp * 3; i++)
            rgb[i] = (uint8_t) lfb_random(&seed);
        memset(line, 0, sizeof(line));
        voodoo_scanout_filtered(voodoo, rgb, voodoo->h_disp, line);
        for (int x = 0; x < voodoo->h_disp; x++) {
            uint32_t expected = 0xff000000u;

            for (int c = 0; c < 3; c++)
                expected |= (uint32_t) clut_model(voodoo, c, rgb[x * 3 + 2 - c]) << (16 - 8 * c);
            if (line[x] != expected) {
                fprintf(stderr, "voodoo scan-out case %d: filtered pixel %d is %08x, expected %08x\n", n, x, line[x], expected);
                failures++;
                break;
            }
        }
    }
}

/* A Banshee's or a Voodoo 3's cursor row against a model of its two modes, at random places across and past a line's
   ends: Windows mode's AND and XOR bits, X11 mode's mask and colour bits, its pixels drawn only inside the line. */
static void
check_banshee_cursor(voodoo_t *voodoo)
{
    enum { LINE = 200,
           EDGE = 8 };
    uint32_t line[LINE + 2 * EDGE];
    uint32_t expected[LINE + 2 * EDGE];
    uint32_t seed = 0x510e527f;

    for (int n = 0; n < 400; n++) {
        voodoo_cursor_row_t row;

        for (uint32_t i = 0; i < 4096; i += 4) {
            const uint32_t v = lfb_random(&seed);

            memcpy(voodoo->fb_mem + 0x20000 + i, &v, 4);
        }
        row.addr      = 0x20000 + 16 * (lfb_random(&seed) % 200);
        row.x         = (int) (lfb_random(&seed) % (LINE + 140)) - 70;
        row.x11       = n & 1;
        row.colors[0] = lfb_random(&seed) & 0xffffff;
        row.colors[1] = lfb_random(&seed) & 0xffffff;
        for (int k = 0; k < LINE + 2 * EDGE; k++)
            line[k] = expected[k] = lfb_random(&seed);
        for (int i = 0; i < 64; i++) {
            const int k      = EDGE + row.x + i;
            const int plane0 = (voodoo->fb_mem[row.addr + i / 8] >> (7 - i % 8)) & 1;
            const int plane1 = (voodoo->fb_mem[row.addr + 8 + i / 8] >> (7 - i % 8)) & 1;

            if ((k < EDGE) || (k >= EDGE + LINE))
                continue;
            if (row.x11 ? plane0 : !plane0)
                expected[k] = (expected[k] & 0xff000000) | row.colors[plane1];
            else if (!row.x11 && plane1)
                expected[k] ^= 0xffffff;
        }
        voodoo_scanout_cursor(voodoo, &row, line + EDGE, 0, LINE);
        if (memcmp(line, expected, sizeof(line))) {
            fprintf(stderr, "banshee cursor case %d: %s mode at %d not as the model\n", n, row.x11 ? "X11" : "Windows", row.x);
            failures++;
        }
    }
}

/* Byte address of pixel (u, v), bytes wide, of a Banshee buffer: rows a pitch apart, or tiles of 128 bytes by 32
   rows in bands a pitch apart; wrapping at the end of video memory. */
static uint32_t
banshee_address(uint32_t base, uint32_t pitch, int tiled, int u, int v, int bytes)
{
    const uint32_t in_row = (uint32_t) u * (uint32_t) bytes;

    if (!tiled)
        return (base + (uint32_t) v * pitch + in_row) & (FB_SIZE - 1);
    return (base + ((uint32_t) v >> 5) * pitch + (in_row >> 7) * 4096 + ((uint32_t) v & 31) * 128 + (in_row & 127)) & (FB_SIZE - 1);
}

static uint32_t
fb_load(const voodoo_t *voodoo, uint32_t at, int bytes)
{
    uint32_t v = 0;

    for (int b = 0; b < bytes; b++)
        v |= (uint32_t) voodoo->fb_mem[(at + (uint32_t) b) & (FB_SIZE - 1)] << (8 * b);
    return v;
}

static int
yuv_channel(int64_t sum)
{
    const int64_t v = sum >> 8;

    return (v < 0) ? 0 : ((v > 255) ? 255 : (int) v);
}

/* The overlay's colour at source texel (u, v), before its CLUT: RGB565 widened by zero low bits, or 4:2:2 by
   ITU-R BT.601 over 0 to 255 in 8 fraction bits. */
static uint32_t
banshee_overlay_colour(const voodoo_t *voodoo, const voodoo_overlay_t *ov, int u, int v)
{
    if ((ov->format == 5) || (ov->format == 6)) {
        const uint32_t pair = fb_load(voodoo, banshee_address(ov->addr, ov->pitch, ov->tiled, u & ~1, v, 2), 2)
            | (fb_load(voodoo, banshee_address(ov->addr, ov->pitch, ov->tiled, u | 1, v, 2), 2) << 16);
        const int yuyv = ov->format == 5;
        const int y    = (int) (pair >> ((yuyv ? 0 : 8) + ((u & 1) ? 16 : 0))) & 0xff;
        const int cb   = (int) (pair >> (yuyv ? 8 : 0)) & 0xff;
        const int cr   = (int) (pair >> (yuyv ? 24 : 16)) & 0xff;

        return ((uint32_t) yuv_channel(256 * y + 359 * (cr - 128)) << 16) | ((uint32_t) yuv_channel(256 * y - 88 * (cb - 128) - 183 * (cr - 128)) << 8)
            | (uint32_t) yuv_channel(256 * y + 453 * (cb - 128));
    } else {
        const uint32_t pix = fb_load(voodoo, banshee_address(ov->addr, ov->pitch, ov->tiled, u, v, 2), 2);

        return (((pix >> 8) & 0xf8) << 16) | (((pix >> 3) & 0xfc) << 8) | ((pix << 3) & 0xf8);
    }
}

/* The overlay's pixel at source texel (u, v), unfiltered, as a model of the Banshee's: its colour, each channel then
   through the RAMDAC's CLUT unless the overlay bypasses it (vidProcCfg bit 11), a YUV source's as well. */
static uint32_t
banshee_overlay_model(const voodoo_t *voodoo, const voodoo_overlay_t *ov, int u, int v)
{
    const uint32_t c = banshee_overlay_colour(voodoo, ov, u, v);

    if (!ov->clut)
        return c;
    return (ov->clut[(c >> 16) & 0xff] & 0xff0000) | (ov->clut[(c >> 8) & 0xff] & 0xff00) | (ov->clut[c & 0xff] & 0xff);
}

/* Whether the overlay shows over the desktop's pixel at screen column x, by its chroma key: each channel of the
   desktop's pixel, as its format stores it, inside the key's, the result inverted at will. */
static int
banshee_key_model(const voodoo_t *voodoo, const voodoo_overlay_t *ov, int x)
{
    static const int bytes[4] = { 1, 2, 3, 4 };
    uint32_t         d;
    int              in = 1;

    if (!ov->key)
        return 1;
    d = fb_load(voodoo, banshee_address(ov->desktop.addr, ov->desktop.pitch, ov->desktop.tiled, x, ov->desktop.row, bytes[ov->desktop.format]),
                bytes[ov->desktop.format]);
    if (ov->desktop.format == 0)
        in = ((d & 0xff) >= (ov->key_min & 0xff)) && ((d & 0xff) <= (ov->key_max & 0xff));
    else if (ov->desktop.format == 1) {
        static const int shift[3] = { 11, 5, 0 };
        static const int mask[3]  = { 31, 63, 31 };

        for (int c = 0; c < 3; c++) {
            const uint32_t v = (d >> shift[c]) & (uint32_t) mask[c];

            in = in && (v >= ((ov->key_min >> shift[c]) & (uint32_t) mask[c])) && (v <= ((ov->key_max >> shift[c]) & (uint32_t) mask[c]));
        }
    } else
        for (int c = 0; c < 3; c++) {
            const uint32_t v = (d >> (8 * c)) & 0xff;

            in = in && (v >= ((ov->key_min >> (8 * c)) & 0xff)) && (v <= ((ov->key_max >> (8 * c)) & 0xff));
        }
    return in != ov->key_invert;
}

/* The desktop's pixel at screen column x, as a model of the Banshee's: 8 bpp an index into its CLUT, or a grey without
   one; RGB565 widened by zero low bits, or without a CLUT as 86Box's video_16to32 (v * 255 / 31 and / 63, rounding
   down); then each channel through the CLUT as a gamma ramp. */
static uint32_t
banshee_desktop_model(const voodoo_t *voodoo, const voodoo_desktop_t *d, int x)
{
    static const int bytes[4] = { 1, 2, 3, 4 };
    const uint32_t   pix      = fb_load(voodoo, banshee_address(d->addr, d->pitch, d->tiled, x, d->row, bytes[d->format]), bytes[d->format]);
    uint32_t         ch[3]; /* red, green and blue */

    if (d->format == 0)
        return d->clut ? (d->clut[pix] & 0xffffff) : (pix * 0x010101);
    for (int c = 0; c < 3; c++) {
        if (d->format == 1) {
            static const int shift[3] = { 11, 5, 0 };
            static const int bits[3]  = { 5, 6, 5 };
            const uint32_t   v        = (pix >> shift[c]) & ((1u << bits[c]) - 1);

            ch[c] = d->clut ? (v << (8 - bits[c])) : (v * 255 / ((1u << bits[c]) - 1));
        } else
            ch[c] = (pix >> (16 - 8 * c)) & 0xff;
        if (d->clut)
            ch[c] = (d->clut[ch[c]] >> (16 - 8 * c)) & 0xff;
    }
    return (ch[0] << 16) | (ch[1] << 8) | ch[2];
}

/* A Banshee's or a Voodoo 3's desktop row against a model of it: each depth, in rows or tiles, through a CLUT or
   bypassing it, now and then across the end of video memory, over a random part of the line, its pixels stored opaque
   (top byte FFh) and the rest of the line as it was. The CLUTs are random, so that each channel shows its own channel
   of its entry. */
static void
check_banshee_desktop(voodoo_t *voodoo)
{
    enum { LINE = 600 };
    static uint32_t clut[256];
    uint32_t        line[LINE];
    uint32_t        expected[LINE];
    uint32_t        seed = 0x9b05688c;

    for (uint32_t i = 0; i < FB_SIZE; i += 4) {
        const uint32_t v = lfb_random(&seed);

        memcpy(voodoo->fb_mem + i, &v, 4);
    }
    for (int n = 0; n < 800; n++) {
        const int        width = 1 + (int) (lfb_random(&seed) % LINE);
        const int        left  = (int) (lfb_random(&seed) % LINE);
        const int        right = left + (int) (lfb_random(&seed) % (uint32_t) (LINE - left + 1));
        voodoo_desktop_t d;

        for (int e = 0; e < 256; e++)
            clut[e] = lfb_random(&seed);
        memset(&d, 0, sizeof(d));
        d.format = n % 4;
        d.clut   = ((n / 4) % 2) ? clut : NULL;
        d.tiled  = !(lfb_random(&seed) % 3);
        d.addr   = !(n % 10) ? (FB_SIZE - 64) : (lfb_random(&seed) % FB_SIZE);
        d.pitch  = d.tiled ? (uint32_t) (1 + lfb_random(&seed) % 8) * 4096 : (uint32_t) (64 + lfb_random(&seed) % 4096);
        d.row    = !(n % 10) ? 0 : (int) (lfb_random(&seed) % 600);
        for (int k = 0; k < LINE; k++)
            line[k] = expected[k] = lfb_random(&seed);
        for (int x = left; (x < right) && (x < width); x++)
            expected[x] = 0xff000000u | banshee_desktop_model(voodoo, &d, x);
        voodoo_scanout_desktop(voodoo, &d, width, line, left, right);
        for (int k = 0; k < LINE; k++)
            if (line[k] != expected[k]) {
                fprintf(stderr, "banshee desktop case %d: %d bpp%s%s, pixel %d is %08x, expected %08x\n", n, 8 * (d.format + 1), d.tiled ? " tiled" : "",
                        d.clut ? " through its CLUT" : "", k, line[k], expected[k]);
                failures++;
                break;
            }
    }
}

/* A Banshee's or a Voodoo 3's overlay row against a model of it: RGB565, YUYV and UYVY, through its CLUT or bypassing
   it, in rows or tiles, scaled along x, keyed on desktops of each depth, in rows or tiles, pixel by pixel. And a
   red desktop pixel and a red key range: the key compares red with red, at 16 and at 32 bpp. */
static void
check_banshee_overlay(voodoo_t *voodoo)
{
    enum { LINE = 400 };
    static const int formats[3] = { 1, 5, 6 };
    static uint32_t  clut[256];
    uint32_t         line[LINE];
    uint32_t         expected[LINE];
    uint32_t         seed = 0x1f83d9ab;

    for (int n = 0; n < 600; n++) {
        voodoo_overlay_t ov;

        for (uint32_t i = 0; i < FB_SIZE; i += 4) {
            const uint32_t v = lfb_random(&seed);

            memcpy(voodoo->fb_mem + i, &v, 4);
        }
        for (int e = 0; e < 256; e++)
            clut[e] = lfb_random(&seed);
        memset(&ov, 0, sizeof(ov));
        ov.addr           = (lfb_random(&seed) % (FB_SIZE / 2)) & ~3u;
        ov.tiled          = !(lfb_random(&seed) % 3);
        ov.pitch          = ov.tiled ? (uint32_t) (1 + lfb_random(&seed) % 8) * 4096 : (uint32_t) (4 * (64 + lfb_random(&seed) % 512));
        ov.format         = formats[n % 3];
        ov.clut           = (lfb_random(&seed) % 2) ? clut : NULL;
        ov.x              = (int) (lfb_random(&seed) % 300) - 20;
        ov.width          = 1 + (int) (lfb_random(&seed) % 300);
        ov.src_y          = lfb_random(&seed) % (200u << 20);
        ov.dudx           = (lfb_random(&seed) % 2) ? (1u << 20) : ((1u << 19) + lfb_random(&seed) % (3u << 19));
        ov.key            = lfb_random(&seed) % 2;
        ov.key_invert     = lfb_random(&seed) % 2;
        ov.key_min        = lfb_random(&seed) & 0x3f3f3f;
        ov.key_max        = lfb_random(&seed) | 0xc0c0c0;
        ov.desktop.format = (int) (lfb_random(&seed) % 4);
        ov.desktop.tiled  = !(lfb_random(&seed) % 3);
        ov.desktop.addr   = lfb_random(&seed) % (FB_SIZE / 2);
        ov.desktop.pitch  = ov.desktop.tiled ? (uint32_t) (1 + lfb_random(&seed) % 8) * 4096 : (uint32_t) (64 + lfb_random(&seed) % 4096);
        ov.desktop.row    = (int) (lfb_random(&seed) % 600);
        for (int k = 0; k < LINE; k++)
            line[k] = expected[k] = lfb_random(&seed);
        for (int i = 0; i < ov.width; i++) {
            const int x = ov.x + i;

            if ((x < 0) || (x >= LINE) || !banshee_key_model(voodoo, &ov, x))
                continue;
            expected[x] = (expected[x] & 0xff000000)
                | banshee_overlay_model(voodoo, &ov, (int) (((uint64_t) i * ov.dudx) >> 20), (int) (ov.src_y >> 20));
        }
        voodoo_scanout_overlay(voodoo, &ov, line, 0, LINE);
        for (int k = 0; k < LINE; k++)
            if (line[k] != expected[k]) {
                fprintf(stderr, "banshee overlay case %d: format %d%s, key %d on %d bpp desktop: pixel %d is %08x, expected %08x\n", n, ov.format,
                        ov.tiled ? " tiled" : "", ov.key, ov.desktop.format, k, line[k], expected[k]);
                failures++;
                break;
            }

        /* the texels of the row, and of the next, one a pixel, for the emulator's own filter */
        for (int on = 0; on < 2; on++) {
            memset(line, 0, sizeof(line));
            voodoo_scanout_overlay_texels(voodoo, &ov, on, line, LINE);
            for (int k = 0; k < LINE; k++)
                if (line[k] != banshee_overlay_model(voodoo, &ov, k, (int) (ov.src_y >> 20) + on)) {
                    fprintf(stderr, "banshee overlay case %d: texel %d of row %d+%d is %08x\n", n, k, (int) (ov.src_y >> 20), on, line[k]);
                    failures++;
                    break;
                }
        }
        /* and such a filter's pixels through the key */
        {
            uint32_t pixels[LINE];

            for (int k = 0; k < LINE; k++) {
                pixels[k] = lfb_random(&seed) & 0xffffff;
                line[k] = expected[k] = lfb_random(&seed);
            }
            for (int i = 0; i < ov.width; i++) {
                const int x = ov.x + i;

                if ((x >= 0) && (x < LINE) && (i < LINE) && banshee_key_model(voodoo, &ov, x))
                    expected[x] = (expected[x] & 0xff000000) | pixels[i];
            }
            if (ov.width <= LINE) {
                voodoo_scanout_overlay_pixels(voodoo, &ov, pixels, line, 0, LINE);
                if (memcmp(line, expected, sizeof(line))) {
                    fprintf(stderr, "banshee overlay case %d: a filter's pixels not keyed as the model\n", n);
                    failures++;
                }
            }
        }
    }

    /* red with red: a desktop pixel of pure red and a key range of red alone */
    for (int depth = 1; depth <= 3; depth += 2) {
        voodoo_overlay_t ov;

        memset(&ov, 0, sizeof(ov));
        memset(voodoo->fb_mem, 0, 0x2000);
        ov.addr           = 0x1000;
        ov.pitch          = 1024;
        ov.format         = 1;
        ov.width          = 1;
        ov.dudx           = 1u << 20;
        ov.key            = 1;
        ov.desktop.format = depth;
        ov.desktop.pitch  = 1024;
        ov.key_min = ov.key_max = (depth == 1) ? 0xf800 : 0xff0000;
        if (depth == 1)
            voodoo->fb_mem[1] = 0xf8;
        else
            voodoo->fb_mem[2] = 0xff;
        line[0] = 0x123456;
        voodoo_scanout_overlay(voodoo, &ov, line, 0, 1);
        if (line[0] == 0x123456) {
            fprintf(stderr, "banshee overlay: a red key range did not match a red desktop at %d bpp\n", (depth == 1) ? 16 : 32);
            failures++;
        }
    }
}

/* The Banshee's and the Voodoo3's 2D engine against vectors: a case writes the engine's registers and its launch
   area as a driver does, from numbers taken at random, and video memory after every 16 cases is digested with the
   positions the engine keeps. The digests in vid_voodoo_banshee_2d_vectors.h are the engine's as it was when they
   were taken, so they pin what it draws, right or not: a change that means to draw otherwise says so, and takes them
   again. */
#define B2D_CASES 2048
#define B2D_GROUP 16

#include "vid_voodoo_banshee_2d_vectors.h"

static uint64_t
b2d_digest(const uint8_t *bytes, size_t len, uint64_t h)
{
    for (size_t i = 0; i < len; i += 8) {
        uint64_t w = 0;

        for (unsigned int k = 0; k < 8; k++)
            w |= (uint64_t) bytes[i + k] << (8 * k);
        h = (h ^ w) * UINT64_C(0x100000001b3);
        h ^= h >> 29;
    }
    return h;
}

/* A case: every register a blit reads, a command, and what its launch area takes: a source or destination corner, a
   line's ends, a polygon's vertices down the screen, or a host blit's data words. Rectangles of up to 48 by 10
   pixels in a canvas of 1024 bytes a row, at 8, 16, 24 and 32 bits a pixel, in rows or in tiles. Returns the
   command, for the count of each. */
static uint32_t
b2d_case(voodoo_t *voodoo, uint32_t *seed)
{
    static const uint32_t dst_formats[4] = { 1, 3, 4, 5 };
    static const uint32_t src_formats[7] = { 0, 1, 3, 4, 5, 8, 9 };
    static const uint32_t commands[11]   = { COMMAND_CMD_SCREEN_TO_SCREEN_BLT, COMMAND_CMD_SCREEN_TO_SCREEN_BLT,
                                             COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT, COMMAND_CMD_HOST_TO_SCREEN_BLT,
                                             COMMAND_CMD_HOST_TO_SCREEN_BLT, COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT,
                                             COMMAND_CMD_RECTFILL, COMMAND_CMD_RECTFILL, COMMAND_CMD_LINE,
                                             COMMAND_CMD_POLYLINE, COMMAND_CMD_POLYFILL };
    const uint32_t        cmd            = commands[lfb_random(seed) % 11];
    const int             host           = (cmd == COMMAND_CMD_HOST_TO_SCREEN_BLT) || (cmd == COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT);
    /* a blit of a surface onto itself a few pixels away, as a scroll, in a case of three */
    const int             scroll         = ((cmd == COMMAND_CMD_SCREEN_TO_SCREEN_BLT) || (cmd == COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT)) && !(lfb_random(seed) % 3);
    const uint32_t        dst_fmt        = dst_formats[lfb_random(seed) % 4];
    const uint32_t        src_fmt        = (scroll || (lfb_random(seed) & 1)) ? dst_fmt : src_formats[lfb_random(seed) % 7];
    const uint32_t        src_bits       = (src_fmt == 0) ? 1 : ((src_fmt == 1) ? 8 : ((src_fmt == 3) ? 16 : ((src_fmt == 4) ? 24 : 32)));
    const uint32_t        dst_tiled      = !(lfb_random(seed) % 4) ? 0x80000000u : 0;
    const uint32_t        src_tiled      = scroll ? dst_tiled : (!(lfb_random(seed) % 4) ? 0x80000000u : 0);
    const uint32_t        dst_base       = 0x10000u * (1 + lfb_random(seed) % 3);
    const uint32_t        src_base       = (!scroll && (lfb_random(seed) % 4)) ? (0x80000u + 0x10000u * (lfb_random(seed) % 3)) : dst_base;
    const int             w              = 1 + (int) (lfb_random(seed) % 48);
    const int             h              = 1 + (int) (lfb_random(seed) % 10);
    const int             sw             = (cmd == COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT) || (cmd == COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT)
                                ? (1 + (int) (lfb_random(seed) % 48))
                                : w;
    const int             sh             = (cmd == COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT) ? (1 + (int) (lfb_random(seed) % 10)) : h;
    const int             dx             = 16 + (int) (lfb_random(seed) % 164);
    const int             dy             = 8 + (int) (lfb_random(seed) % 92);
    const int             sx             = host ? (int) (lfb_random(seed) % 32) : (scroll ? (dx - 8 + (int) (lfb_random(seed) % 17)) : (16 + (int) (lfb_random(seed) % 164)));
    /* a polygon's two edges start on one row */
    const int      sy        = host ? 0
                                    : ((cmd == COMMAND_CMD_POLYFILL) ? dy : (scroll ? (dy - 3 + (int) (lfb_random(seed) % 7)) : (8 + (int) (lfb_random(seed) % 92))));
    const uint32_t row_bytes = (((uint32_t) sw * src_bits + 31) / 32) * 4;
    const int      initiate  = !host && !(lfb_random(seed) % 3);
    uint32_t       command;
    int            launches = 0;

    voodoo_2d_reg_writel(voodoo, 0x10, dst_base | dst_tiled);
    voodoo_2d_reg_writel(voodoo, 0x14, (dst_tiled ? 8 : 1024) | (dst_fmt << 16));
    voodoo_2d_reg_writel(voodoo, 0x34, src_base | src_tiled);
    /* host data in rows of its stride, or packed to bytes, words or double words, its words' bytes swapped at times;
       video memory */
    if (host)
        voodoo_2d_reg_writel(voodoo, 0x54, (row_bytes + 4 * (lfb_random(seed) % 2)) | (src_fmt << 16) | ((lfb_random(seed) & 0xf) << 20));
    else /* in rows of its stride, or in a case of four of rows the stride its packing bits give a row of the blit */
        voodoo_2d_reg_writel(voodoo, 0x54, (src_tiled ? 8 : 1024) | (src_fmt << 16) | ((src_tiled || (lfb_random(seed) % 4)) ? 0 : ((lfb_random(seed) & 3) << 22)));
    voodoo_2d_reg_writel(voodoo, 0x58, b2d_xy(sw, sh));
    voodoo_2d_reg_writel(voodoo, 0x5c, b2d_xy(sx, sy));
    voodoo_2d_reg_writel(voodoo, 0x68, b2d_xy(w, h));
    voodoo_2d_reg_writel(voodoo, 0x6c, b2d_xy(dx, dy));
    for (int c = 0; c < 2; c++) {
        const int open = !(lfb_random(seed) % 4);
        const int x0   = open ? 0 : (dx - 8 + (int) (lfb_random(seed) % 24));
        const int y0   = open ? 0 : (dy - 4 + (int) (lfb_random(seed) % 8));
        const int x1   = open ? 4095 : (x0 + (int) (lfb_random(seed) % 60));
        const int y1   = open ? 4095 : (y0 + (int) (lfb_random(seed) % 14));

        voodoo_2d_reg_writel(voodoo, c ? 0x4c : 0x08, ((uint32_t) x0 & 0xfff) | (((uint32_t) y0 & 0xfff) << 16));
        voodoo_2d_reg_writel(voodoo, c ? 0x50 : 0x0c, ((uint32_t) x1 & 0xfff) | (((uint32_t) y1 & 0xfff) << 16));
    }
    /* the keys' ranges about the middle of each channel, on in a case of three */
    voodoo_2d_reg_writel(voodoo, 0x18, lfb_random(seed) & 0x5f5f5f);
    voodoo_2d_reg_writel(voodoo, 0x1c, lfb_random(seed) | 0xa0a0a0);
    voodoo_2d_reg_writel(voodoo, 0x20, lfb_random(seed) & 0x5f5f5f);
    voodoo_2d_reg_writel(voodoo, 0x24, lfb_random(seed) | 0xa0a0a0);
    voodoo_2d_reg_writel(voodoo, 0x38, (lfb_random(seed) % 3) ? (lfb_random(seed) & 8) : (lfb_random(seed) & 0xb));
    voodoo_2d_reg_writel(voodoo, 0x30, lfb_random(seed) & 0xffffff);
    voodoo_2d_reg_writel(voodoo, 0x60, lfb_random(seed));
    voodoo_2d_reg_writel(voodoo, 0x64, lfb_random(seed));
    for (uint32_t i = 0; i < 64; i++)
        voodoo_2d_reg_writel(voodoo, 0x100 + i * 4, lfb_random(seed));
    voodoo_2d_reg_writel(voodoo, 0x3c, lfb_random(seed));
    /* a stipple's position inside its repeat count and its mask: past either, the engine is undefined */
    {
        const uint32_t repeat = lfb_random(seed) % 4;
        const uint32_t mask   = lfb_random(seed) % 32;

        voodoo_2d_reg_writel(voodoo, 0x40, repeat | (mask << 8) | ((lfb_random(seed) % (repeat + 1)) << 16) | ((lfb_random(seed) % (mask + 1)) << 24));
    }
    /* a stretch's error terms, its own in a case of four */
    voodoo_2d_reg_writel(voodoo, 0x28, (lfb_random(seed) % 12) | ((lfb_random(seed) % 4) ? 0 : BRES_ERROR_USE));
    voodoo_2d_reg_writel(voodoo, 0x2c, (lfb_random(seed) % 50) | ((lfb_random(seed) % 4) ? 0 : BRES_ERROR_USE));

    command = cmd | (lfb_random(seed) & 0x00fffc00) | (lfb_random(seed) & 0xff000000) | (initiate ? COMMAND_INITIATE : 0);
    voodoo_2d_reg_writel(voodoo, 0x70, command);
    switch (cmd) {
        case COMMAND_CMD_SCREEN_TO_SCREEN_BLT:
        case COMMAND_CMD_SCREEN_TO_SCREEN_STRETCH_BLT:
            launches = (int) (lfb_random(seed) % 2) + !initiate;
            break;
        case COMMAND_CMD_RECTFILL:
        case COMMAND_CMD_LINE:
        case COMMAND_CMD_POLYLINE:
            launches = 1 + (int) (lfb_random(seed) % 3);
            break;
        case COMMAND_CMD_POLYFILL:
            launches = 3 + (int) (lfb_random(seed) % 4);
            break;
        case COMMAND_CMD_HOST_TO_SCREEN_BLT:
        case COMMAND_CMD_HOST_TO_SCREEN_STRETCH_BLT:
            launches = (int) (lfb_random(seed) % ((uint32_t) h * (row_bytes / 4 + 2) + 8));
            break;
        default:
            break;
    }
    for (int i = 0, y = dy; i < launches; i++) {
        if (host)
            voodoo_2d_reg_writel(voodoo, 0x80, lfb_random(seed));
        else if (cmd == COMMAND_CMD_POLYFILL) {
            y += 1 + (int) (lfb_random(seed) % 5); /* each vertex below the last, so no edge is level */
            voodoo_2d_reg_writel(voodoo, 0x80, b2d_xy(16 + (int) (lfb_random(seed) % 164), y));
        } else
            voodoo_2d_reg_writel(voodoo, 0x80, b2d_xy(16 + (int) (lfb_random(seed) % 164), 8 + (int) (lfb_random(seed) % 92)));
    }
    return cmd;
}

/* The engine's vectors, and the pages it marks for the display: a case marks every page of video memory it changes.
   With BANSHEE_2D_VECTORS naming a file, writes the vectors the engine gives there and checks none: for taking them
   again. */
static void
check_banshee_2d(voodoo_t *voodoo)
{
    const char *path     = getenv("BANSHEE_2D_VECTORS");
    FILE       *out      = path ? fopen(path, "w") : NULL;
    uint8_t    *before   = malloc(FB_SIZE);
    uint8_t    *held     = malloc(FB_SIZE);
    uint32_t    seed     = 0x6a09e667;
    uint64_t    h        = 0;
    int         wrong    = 0;
    int         unmarked = 0;

    for (uint32_t i = 0; i < FB_SIZE; i += 4) {
        const uint32_t v = lfb_random(&seed);

        memcpy(before + i, &v, 4);
    }
    memset(&voodoo->banshee_blt, 0, sizeof(voodoo->banshee_blt));
    if (out)
        fprintf(out, "/* The Banshee 2D engine's digests, a group of %d cases each: vid_voodoo_gfx3d_test.c takes them with\n"
                     "   BANSHEE_2D_VECTORS naming this file. */\n"
                     "static const uint64_t banshee_2d_vectors[%d] = {\n",
                B2D_GROUP, B2D_CASES / B2D_GROUP);
    for (int n = 0; n < B2D_CASES; n++) {
        if (!(n % B2D_GROUP)) {
            memcpy(voodoo->fb_mem, before, FB_SIZE);
            h = 0;
        }
        memcpy(held, voodoo->fb_mem, FB_SIZE);
        memset(voodoo->changedvram, 0, FB_SIZE >> 12);
        b2d_case(voodoo, &seed);
        voodoo_2d_flush(voodoo); /* as the FIFO does after a run of writes */
        for (uint32_t page = 0; page < (FB_SIZE >> 12); page++)
            if (!voodoo->changedvram[page] && memcmp(held + (page << 12), voodoo->fb_mem + (page << 12), 4096) && (unmarked++ < 4)) {
                fprintf(stderr, "banshee 2d: case %d changed page %u and did not mark it\n", n, page);
                failures++;
            }
        if ((n % B2D_GROUP) != (B2D_GROUP - 1))
            continue;
        h = b2d_digest(voodoo->fb_mem, FB_SIZE, h);
        h = b2d_digest((const uint8_t *) &voodoo->banshee_blt.srcXY, 8, h) ^ voodoo->banshee_blt.dstXY;
        h = (h * 31) + (uint64_t) voodoo->banshee_blt.line_pix_pos * 64 + (uint64_t) voodoo->banshee_blt.line_bit_pos;
        if (out)
            fprintf(out, "    UINT64_C(0x%016llx),\n", (unsigned long long) h);
        else if (h != banshee_2d_vectors[n / B2D_GROUP]) {
            if (wrong++ < 4)
                fprintf(stderr, "banshee 2d: cases %d to %d give %016llx, the vector %016llx\n", n - B2D_GROUP + 1, n,
                        (unsigned long long) h, (unsigned long long) banshee_2d_vectors[n / B2D_GROUP]);
            failures++;
        }
    }
    if (out) {
        fprintf(out, "};\n");
        fclose(out);
    }
    free(held);
    free(before);
}

/* A board of an SLI pair draws its own rows of the screen, the even ones with initEnable's master/slave bit clear,
   screen row y at its row y >> 1: triangles depth tested, dithered through a stipple and textured, either way up, as
   voodoo_triangle() draws them; and a fast fill, from clip bounds of either parity, either way up, fills its own rows
   of the clip alone, colour and depth together or either alone. */
static void
check_sli(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static voodoo_set_t pair     = { .nr_cards = 2 };
    const uint16_t      colour   = (0xc0 >> 3) << 11 | (0x80 >> 2) << 5 | (0x40 >> 3); /* color1's, 0x00c08040 */
    uint8_t            *expected = malloc(FB_SIZE);
    voodoo_params_t     params;
    char                name[64];

    voodoo->set           = &pair;
    voodoo->fbiInit1      = FBIINIT1_SLI_ENABLE;
    voodoo->row_width     = ROW_BYTES;
    voodoo->aux_row_width = ROW_BYTES;
    for (int n = 0; n < 4; n++) {
        const int      board = n & 1;
        const uint32_t up    = (n & 2) ? FBZ_Y_ORIGIN : 0;

        voodoo->initEnable = board ? INITENABLE_SLI_MASTER_SLAVE : 0;
        params_triangle(&params);
        params.fbzMode |= up | FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | (DEPTHOP_LESSTHAN << 5);
        snprintf(name, sizeof(name), "SLI board %d%s: depth", board, up ? ", y origin" : "");
        check(voodoo, g, name, &params);
        params_triangle(&params);
        params.fbzMode |= up | FBZ_DITHER | FBZ_STIPPLE | FBZ_STIPPLE_PATT;
        params.stipple = 0x5a3cf00f;
        snprintf(name, sizeof(name), "SLI board %d%s: dither, stipple", board, up ? ", y origin" : "");
        check(voodoo, g, name, &params);
        params_textured(&params);
        params.fbzMode |= up;
        snprintf(name, sizeof(name), "SLI board %d%s: textured", board, up ? ", y origin" : "");
        check(voodoo, g, name, &params);
    }
    for (int n = 0; n < 64; n++) {
        /* the alpha planes take zaColor's alpha */
        static const uint32_t masks[4] = { FBZ_RGB_WMASK | FBZ_DEPTH_WMASK, FBZ_RGB_WMASK, FBZ_DEPTH_WMASK,
                                           FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE };
        const int             board    = n & 1;
        const uint32_t        mask     = masks[n >> 4];
        int                   top;
        int                   bottom;

        voodoo->initEnable = board ? INITENABLE_SLI_MASTER_SLAVE : 0;
        params_triangle(&params);
        params.fbzMode   = mask | ((n & 2) ? FBZ_Y_ORIGIN : 0);
        params.clipLeft  = 3 + n;
        params.clipRight = 40 + n;
        params.clipLowY  = 10 + ((n >> 2) & 1);
        params.clipHighY = 40 + ((n >> 3) & 1);
        params.color1    = 0x00c08040;
        params.zaColor   = 0x5a001234;
        top              = (n & 2) ? (HEIGHT - params.clipHighY) : params.clipLowY;
        bottom           = (n & 2) ? (HEIGHT - params.clipLowY) : params.clipHighY;
        memset(expected, 0x55, FB_SIZE);
        for (int y = top; y < bottom; y++)
            for (int x = params.clipLeft; (x < params.clipRight) && ((y & 1) == board); x++) {
                const uint32_t at = (uint32_t) (y >> 1) * ROW_BYTES + 2 * (uint32_t) x;

                if (mask & FBZ_RGB_WMASK) {
                    expected[at]     = colour & 0xff;
                    expected[at + 1] = colour >> 8;
                }
                if (mask & FBZ_DEPTH_WMASK) {
                    expected[params.aux_offset + at]     = (mask & FBZ_ALPHA_ENABLE) ? 0x5a : 0x34;
                    expected[params.aux_offset + at + 1] = (mask & FBZ_ALPHA_ENABLE) ? 0x00 : 0x12;
                }
            }
        memset(voodoo->fb_mem, 0x55, FB_SIZE);
        voodoo_gfx3d_cpu_written(g, voodoo, 0, FB_SIZE);
        voodoo_gfx3d_fastfill(g, voodoo, &params);
        voodoo_gfx3d_synchronize(g);
        if (memcmp(voodoo->fb_mem, expected, FB_SIZE)) {
            fprintf(stderr, "SLI board %d%s: fast fill %d of rows %d to %d not the board's rows of them\n", board,
                    (n & 2) ? ", y origin" : "", n >> 4, params.clipLowY, params.clipHighY);
            failures++;
        }
    }
    voodoo->set        = NULL;
    voodoo->fbiInit1   = 0;
    voodoo->initEnable = 0;
    free(expected);
}

/* Every TMU's combine by all nine bits of its colour and alpha combine but the LOD factors and both adds at once, the
   same for each, whichever TMUs sample: TMU0 on a one-TMU board, TMU1 through a TMU0 that passes it on, TMU0 over a
   TMU1 that passes its texel, and TMU1 under a TMU0 that inverts it. The lane mapped TMU1 only where it subtracts
   its texel, never inverted it, and passed a TMU that samples alone on as it is. */
static void
check_tmu_combines(voodoo_t *voodoo, voodoo_gfx3d_t *g)
{
    static const uint32_t texel  = 1 | (1 << 6); /*zero_other, add_clocal*/
    static const uint32_t invert = 1 << 8;
    voodoo_params_t       params;
    char                  name[48];

    for (int arrangement = 0; arrangement < 4; arrangement++)
        for (uint32_t bits = 0; bits < 0x200; bits++) {
            const uint32_t mode = (bits << 12) | (bits << 21) | 6;

            if (((bits >> 2) & 7) > TC_MSELECT_ALOCAL || (bits & 0xc0) == 0xc0)
                continue;
            params_textured(&params);
            voodoo->dual_tmus     = arrangement != 0;
            params.textureMode[0] = (arrangement == 1) ? 6 : ((arrangement == 3) ? ((invert << 12) | (invert << 21) | 6) : mode);
            params.textureMode[1] = (arrangement == 2) ? ((texel << 12) | (texel << 21) | 6) : mode;
            sprintf(name, "tmu combine %d, bits %03x", arrangement, bits);
            check(voodoo, g, name, &params);
        }
    voodoo->dual_tmus = 1;
}

int
main(int argc, char **argv)
{
    const char     *backend = (argc > 1) ? argv[1] : "software";
    const int       host    = strcmp(backend, "software") != 0;
    voodoo_t       *voodoo  = voodoo_create();
    voodoo_gfx3d_t *g       = voodoo_gfx3d_open(voodoo, backend);
    voodoo_params_t params;

    if (!g || strcmp(voodoo_gfx3d_backend(g), backend)) {
        printf("%s cannot run here: skipped\n", backend);
        voodoo_gfx3d_close(g);
        return SKIPPED;
    }
    reference              = malloc(FB_SIZE);
    voodoo->use_recompiler = 0;
    voodoo_lod_table_init();
    fill_color_tables();

    params_triangle(&params);
    check_queued_releases_textures(voodoo, g, &params);

    check_copy(voodoo, g, host);
    check_video_in_seen(voodoo, g);
    check_show_nothing(voodoo, g, host);
    check_desktop_flip(voodoo, g, host, !strcmp(backend, "vulkan"));

    params_triangle(&params);
    check(voodoo, g, "iterated", &params);

    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | (DEPTHOP_LESSTHAN << 5);
    check(voodoo, g, "depth", &params);

    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | FBZ_DEPTH_BIAS | (DEPTHOP_LESSTHAN << 5);
    params.zaColor = 0x0800;
    check(voodoo, g, "depth bias", &params);

    /* the depth from W, which runs from 1/16 to about 1/2, as the W buffer stores it; then biased */
    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | FBZ_W_BUFFER | (DEPTHOP_LESSTHAN << 5);
    params.startW = 1LL << 28;
    params.dWdX   = 1LL << 21;
    params.dWdY   = 1LL << 22;
    check(voodoo, g, "w buffer", &params);
    params.fbzMode |= FBZ_DEPTH_BIAS;
    params.zaColor = 0xf000; /* -4096 */
    check(voodoo, g, "w buffer bias", &params);

    /* the depth test on zaColor in place of the pixel's depth, writing none */
    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_SOURCE | (DEPTHOP_LESSTHAN << 5);
    params.zaColor = 0x5000;
    check(voodoo, g, "depth source", &params);
    params.zaColor = 0x6000;
    check(voodoo, g, "depth source failing", &params);

    /* the depth write mask without the depth test writes no depth */
    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_WMASK;
    check(voodoo, g, "depth mask without depth", &params);

    params_triangle(&params);
    params.fbzMode |= 1 << 17;
    check(voodoo, g, "y origin", &params);

    /* the stipple's 4x8 pattern, by the frame buffer's row and column, with the origin at the top and at the bottom */
    params_triangle(&params);
    params.fbzMode |= FBZ_STIPPLE | FBZ_STIPPLE_PATT;
    params.stipple = 0x5a3cf00f;
    check(voodoo, g, "stipple pattern", &params);
    params.fbzMode |= 1 << 17;
    check(voodoo, g, "stipple pattern y origin", &params);

    /* one colour, so that every pixel is exact: dithered by either matrix */
    for (int two = 0; two < 2; two++) {
        params_triangle(&params);
        params.fbzMode |= FBZ_DITHER | (two ? FBZ_DITHER_2x2 : 0);
        params.startR = 0x8c << 12;
        params.startG = 0x5a << 12;
        params.startB = 0xd3 << 12;
        params.dRdX = params.dGdY = params.dBdX = params.dBdY = 0;
        check_within(voodoo, g, two ? "dither 2x2" : "dither", &params, 0);

        /* blended at half alpha over the destination, each term truncated as Glide's blend equation has it; the GPU's
           own blending rounds it, within a step */
        params.startA    = 0x80 << 12;
        params.alphaMode = (1 << 4) | (AFUNC_ASRC_ALPHA << 8) | (AFUNC_AOMSRC_ALPHA << 12);
        check_within(voodoo, g, two ? "blend 2x2" : "blend", &params, host);

        /* the destination kept by a blend, with the dither taken back from it by the same matrix, then dithered */
        params.fbzMode |= FBZ_DITHER_SUB;
        params.alphaMode = (1 << 4) | (AFUNC_AZERO << 8) | (AFUNC_AONE << 12);
        check_within(voodoo, g, two ? "dither subtract 2x2" : "dither subtract", &params, 0);
    }

    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | FBZ_DEPTH_WMASK | (DEPTHOP_ALWAYS << 5);
    params.col_tiled     = 1;
    params.aux_tiled     = 1;
    params.row_width     = 3 * 4096;
    params.aux_row_width = 3 * 4096;
    check(voodoo, g, "tiled", &params);

    params_triangle(&params);
    params.vertexAx = (10 << 4) | 5;
    params.vertexAy = (4 << 4) | 11;
    params.fbzColorPath |= FBZ_PARAM_ADJUST;
    check(voodoo, g, "parameter adjust", &params);

    params_triangle(&params);
    params.clipLeft  = 20;
    params.clipRight = 100;
    params.clipLowY  = 15;
    params.clipHighY = 60;
    check(voodoo, g, "clip", &params);

    /* with clipping off only the vertices limit the rows, whatever the display height: 0, as Glide probes before it
       sets a mode, and half of the triangle's */
    params_triangle(&params);
    params.fbzMode &= ~FBZ_CLIP;
    voodoo->v_disp = 0;
    check(voodoo, g, "no clip before a display mode", &params);
    voodoo->v_disp = HEIGHT / 2;
    check(voodoo, g, "no clip below the display", &params);
    voodoo->v_disp = HEIGHT;

    params_textured(&params);
    check(voodoo, g, "texture point", &params);

    params_textured(&params);
    params.textureMode[0] |= TEXTUREMODE_TCLAMPS | TEXTUREMODE_TCLAMPT | 6;
    check(voodoo, g, "texture bilinear clamp", &params);

    /* S and T run 4 texels a pixel over map 0 again and again, every other time mirrored */
    params_textured(&params);
    params.tLOD[0] |= LOD_TMIRROR_S | LOD_TMIRROR_T;
    params.tmu[0].dSdX = 4LL << 32;
    params.tmu[0].dTdY = 4LL << 32;
    check(voodoo, g, "texture point mirror", &params);
    /* filtered, a quarter texel a pixel across the edges where the mirror turns: the taps wrap there */
    params.textureMode[0] |= 6;
    params.tmu[0].dSdX = 1LL << 30;
    params.tmu[0].dTdY = 1LL << 30;
    params.tmu[0].startS += 250LL << 32;
    check(voodoo, g, "texture bilinear mirror", &params);

    /* texture times the iterated colour, alpha from colour 1 inverted, blended by it */
    params_textured(&params);
    params.fbzColorPath = FBZCP_TEXTURE_ENABLED | CC_LOCALSELECT_TEX | (CC_LOCALSELECT_COLOR1 << 2) | (CC_MSELECT_CLOCAL << 10) | (1 << 13)
        | (1 << 25);
    params.color1    = 0x30000000;
    params.alphaMode = (1 << 4) | (AFUNC_ASRC_ALPHA << 8) | (AFUNC_AOMSRC_ALPHA << 12);
    check(voodoo, g, "texture modulate alpha blend", &params);

    /* TMU0's texels in stripes of the chroma key, dropped; the cache entry under a new id, as for other texels, and the
       key as SST_chromaKey sets it */
    for (uint32_t i = 0; i < TEX_WORDS; i++)
        if ((i >> 3) & 1)
            voodoo->texture_cache[0][0].data[i] = 0xff123456;
    voodoo->texture_cache[0][0].id = 3;
    params_textured(&params);
    params.fbzMode |= FBZ_CHROMAKEY;
    params.chromaKey   = 0x123456;
    params.chromaKey_r = 0x12;
    params.chromaKey_g = 0x34;
    params.chromaKey_b = 0x56;
    check(voodoo, g, "chroma key", &params);
    for (uint32_t i = 0; i < TEX_WORDS; i++)
        voodoo->texture_cache[0][0].data[i] = (i * 2654435761u) | 0xff000000;
    voodoo->texture_cache[0][0].id = 1;

    /* the iterated alpha a step a pixel, half a step off each, so that every other pixel has bit 0 clear, dropped */
    params_triangle(&params);
    params.fbzMode |= FBZ_ALPHA_MASK;
    params.startA = (0x40 << 12) + 0x800;
    params.dAdX   = 1 << 12;
    check(voodoo, g, "alpha mask", &params);

    /* the alpha planes: the iterated alpha, from 0x40 up half a step a pixel, written to the aux buffer in place of the
       depth; added to the aux alpha by a blend with both alpha factors one; read by a blend as the destination alpha;
       and under a depth test, which reads the aux words as depths */
    params_triangle(&params);
    params.fbzMode |= FBZ_ALPHA_ENABLE | FBZ_DEPTH_WMASK;
    params.startA = 0x40 << 12;
    params.dAdX   = 1 << 11;
    check(voodoo, g, "alpha planes", &params);
    params.alphaMode = (1 << 4) | (AFUNC_ASRC_ALPHA << 8) | (AFUNC_AOMSRC_ALPHA << 12) | (AFUNC_AONE << 16) | (AFUNC_AONE << 20);
    check(voodoo, g, "alpha planes added", &params);
    params.alphaMode = (1 << 4) | (AFUNC_ADST_ALPHA << 8) | (AFUNC_AOMDST_ALPHA << 12) | (AFUNC_AONE << 16);
    check(voodoo, g, "alpha planes read", &params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | (DEPTHOP_LESSTHAN << 5);
    check(voodoo, g, "alpha planes under a depth test", &params);

    params_textured(&params);
    params.textureMode[0] = MODULATE(12) | MODULATE(21) | 6;
    params.textureMode[1] |= 6;
    check(voodoo, g, "two tmus modulate", &params);

    params_textured(&params);
    params.textureMode[0] = 0;
    check(voodoo, g, "tmu1 passed through", &params);

    /* TMU1's texel alpha less its texel, which TMU0 passes on as other * 255, out of pass-through by its alpha */
    params.textureMode[0] = 1u << 21;
    params.textureMode[1] = (1u << 13) | (1u << 19);
    check(voodoo, g, "tmu1 add local alpha", &params);
    check_tmu_combines(voodoo, g);

    /* the texture weighed by the alpha of colour 1, not by its colour */
    params_textured(&params);
    params.fbzColorPath = FBZCP_TEXTURE_ENABLED | CC_LOCALSELECT_TEX | (CC_LOCALSELECT_COLOR1 << 2) | (CC_MSELECT_AOTHER << 10) | (1 << 13);
    params.color1       = 0x6010c0f0;
    check(voodoo, g, "weighed by other alpha", &params);

    /* both TMUs with every map, the level of detail about 1.7: between maps, at an odd one, where TMU0's blend flips */
    params_textured(&params);
    params.textureMode[0] = TRILINEAR(12) | TRILINEAR(21) | TEXTUREMODE_TRILINEAR | 6;
    params.textureMode[1] |= 6;
    params_lod(&params, 8 << 8, 0x330000000LL, 0x200000000LL); /* lod_min 0, lod_max 8 */
    check(voodoo, g, "trilinear", &params);

    /* TMU1's detail map faded into TMU0's by the detail factor, below a detail bias of 2 at a level of detail about
       1.7; past a bias of 1, and of -1, where the factor is 0 */
    params.textureMode[0]  = DETAIL(12) | DETAIL(21) | 6;
    params.detail_bias[0]  = 2;
    params.detail_scale[0] = 6;
    params.detail_max[0]   = 0xc0;
    check(voodoo, g, "detail", &params);
    params.detail_bias[0] = 1;
    check(voodoo, g, "detail past the bias", &params);
    params.detail_bias[0] = 0x3f;
    check(voodoo, g, "detail below a negative bias", &params);

    /* the detail factor counts from the level of detail before the LOD bias and the clamp: magnified to about -0.3
       under lod_min 2 and a bias of 1.5, where the biased and clamped level of detail, 2, gives 0 */
    params.detail_bias[0] = 2;
    params_lod(&params, (8 << 8) | 8 | (6 << 12), 0x0cc000000LL, 0x080000000LL); /* lod_min 2, lod_max 8, bias 1.5 */
    check(voodoo, g, "detail before the bias and clamp", &params);
    params_lod(&params, 8 << 8, 0x330000000LL, 0x200000000LL);

    /* TMU1's own texel weighed by its detail factor, as TMU1 combines it, then times TMU0's */
    params.textureMode[0]  = MODULATE(12) | MODULATE(21) | 6;
    params.textureMode[1]  = DETAIL(12) | DETAIL(21) | 6;
    params.detail_bias[1]  = 3;
    params.detail_scale[1] = 5;
    params.detail_max[1]   = 0xff;
    check(voodoo, g, "detail on tmu1", &params);

    /* as 3DMark99 draws: the maps split across the TMUs, the level of detail about 1.7 */
    params.textureMode[0] = TRILINEAR(12) | TRILINEAR(21) | TEXTUREMODE_TRILINEAR | 6;
    params.textureMode[1] = TEXTUREMODE_LOCAL | 6;
    split_maps(voodoo, &params);
    check(voodoo, g, "trilinear split", &params);

    /* 3DMark99's floor: TMU1 passes its texel on with its trilinear flip set, which must not touch it */
    params_textured(&params);
    params.fbzColorPath   = 0x0c002401;
    params.textureMode[0] = 0x4ec76a07;
    params.textureMode[1] = 0x48241a07;
    params.tLOD[0]        = 0x00000804;
    params.tLOD[1]        = 0x00040804;
    for (int tmu = 0; tmu < 2; tmu++) {
        params.tmu[tmu].dSdX = 0x330000000LL;
        params.tmu[tmu].dTdY = 0x200000000LL;
    }
    check(voodoo, g, "3dmark99 floor", &params);

    /* the TMU sending its configuration, a Voodoo2's, in place of its texels; textured and not */
    voodoo->trexInit1[0] = TREXINIT1_SEND_CONFIG;
    voodoo->tmuConfig    = 0x8d1;
    params_textured(&params);
    check_within(voodoo, g, "tmu config", &params, 0);
    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_TEX;
    check_within(voodoo, g, "tmu config untextured", &params, 0);
    voodoo->trexInit1[0] = 0;

    /* fog from W, which runs from 60 to about 240 over the triangle, towards a colour */
    params_textured(&params);
    params.fogMode    = FOG_ENABLE | FOG_W;
    params.fogColor.r = 0x20;
    params.fogColor.g = 0x80;
    params.fogColor.b = 0xc0;
    params.startW     = 60LL << 32;
    params.dWdX       = 1LL << 32;
    params.dWdY       = 1LL << 31;
    check(voodoo, g, "fog w", &params);

    params.fogMode = FOG_ENABLE | FOG_ALPHA | FOG_ADD;
    params.dAdX    = -0x1000;
    check(voodoo, g, "fog alpha add", &params);

    params.fogMode = FOG_ENABLE | FOG_Z | FOG_MULT;
    check(voodoo, g, "fog z mult", &params);

    params.fogMode = FOG_ENABLE | FOG_CONSTANT;
    check(voodoo, g, "fog constant", &params);

    /* the destination weighed by the colour before the fog, as Glide's GR_BLEND_PREFOG_COLOR */
    params.alphaMode = (1 << 4) | (AFUNC_AONE << 8) | (AFUNC_ACOLORBEFOREFOG << 12);
    check(voodoo, g, "blend prefog colour", &params);
    params.alphaMode = 0;

    /* the constant without the fog enable fogs nothing */
    params.fogMode = FOG_CONSTANT;
    check(voodoo, g, "fog constant without fog", &params);

    /* the fog table at W, which runs from 1/16 to about 1/2 over the triangle, its deltas Glide's: the step to the
       next entry, times four */
    params.fogMode = FOG_ENABLE;
    params.startW  = 1LL << 28;
    params.dWdX    = 1LL << 21;
    params.dWdY    = 1LL << 22;
    for (int i = 0; i < 64; i++) {
        params.fogTable[i].fog  = (uint8_t) (255 - i * 3);
        params.fogTable[i].dfog = (uint8_t) (3 << 2);
    }
    check(voodoo, g, "fog table", &params);

    check_lfb_stipple(voodoo, g);
    check_lfb_fog_by_alpha(voodoo, g);
    check_lfb_constant_fog(voodoo, g);
    check_lfb_depth_pair_colour(voodoo, g);
    check_lfb_write_swaps(voodoo, g);
    check_lfb_bypass_alpha_planes(voodoo, g);
    check_lfb_pipeline_clip(voodoo, g);
    check_lfb_pipeline_depth(voodoo, g);
    check_lfb_pipeline_alpha_planes(voodoo, g);
    check_lfb_table_fog(voodoo, g);
    check_lfb_counters(voodoo, g);
    check_lfb_pipeline(voodoo, g);
    check_v2_blits(voodoo, g);
    check_v2_blit_flush(voodoo);
    check_sli(voodoo, g);

    voodoo_gfx3d_close(g);
    if (host)
        check_show_starts(voodoo, backend, !strcmp(backend, "vulkan"));
    if (!host) { /* in memory, whatever the renderer */
        check_voodoo_scanout(voodoo);
        check_banshee_cursor(voodoo);
        check_banshee_desktop(voodoo);
        check_banshee_overlay(voodoo);
        banshee_2d_begin(voodoo, NULL);
        check_banshee_reg_readback(voodoo);
        check_banshee_dst_advance(voodoo);
        check_banshee_source_key(voodoo);
        check_banshee_line_source(voodoo);
        check_banshee_2d_costs(voodoo);
        check_answers_without_chip_time(voodoo);
        check_untimed_reads_catch_up(voodoo);
        check_banshee_stretch_error(voodoo);
        check_banshee_stretch_centres(voodoo);
        check_banshee_stretch_launch(voodoo);
        check_banshee_stretch_pattern(voodoo);
        check_banshee_stretch_direction(voodoo);
        check_banshee_stretch_tiles(voodoo);
        check_banshee_host_stretch_row(voodoo);
        check_banshee_convert_key(voodoo);
        check_banshee_convert_wider(voodoo);
        check_banshee_convert_indices(voodoo);
        check_banshee_15bpp(voodoo);
        check_banshee_convert_yuv(voodoo);
        check_banshee_host_row_bound(voodoo);
        check_banshee_host_packed_align(voodoo);
        check_banshee_host_rows_wait(voodoo);
        check_fifo_draws_waiting_rows(voodoo);
        check_packet5_byte_disables(voodoo);
        check_packet5_word_base(voodoo);
        check_banshee_wrap(voodoo);
        check_banshee_video_in(voodoo);
        check_banshee_2d(voodoo);
        banshee_2d_end(voodoo);
    }
    if (!host) { /* on a renderer of their own */
        check_held_drawing(voodoo);
        check_video_in_held(voodoo);
        check_flip_at_retrace(voodoo);
        check_open_host_unasked(voodoo);
    }
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
