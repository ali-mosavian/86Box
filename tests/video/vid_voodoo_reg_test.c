/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo's register file, included as C: what a
 *          register write does to the board's state, against the SST-1
 *          and Voodoo2 specifications and what 3dfx's Glide writes.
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

/* before the register file, whose shorthands name gfx3d fields */
#include <86box/gfx3d.h>
#include "../../src/video/vid_voodoo_reg.c"
#include "../../src/video/vid_voodoo_blitter.c"

#define FB_SIZE   (1 << 20)
#define ROW_BYTES 2048

static int failures;

/* Stubs for what the register file calls outside this test. */
void
voodoo_update_ncc(UNUSED(voodoo_t *voodoo), UNUSED(int tmu))
{
}

void
voodoo_triangle_setup(UNUSED(voodoo_t *voodoo))
{
}

void
voodoo_recalc(UNUSED(voodoo_t *voodoo))
{
}

void
voodoo_queue_triangle(UNUSED(voodoo_t *voodoo), UNUSED(voodoo_params_t *params))
{
}

void
voodoo_wait_for_swap_complete(UNUSED(voodoo_t *voodoo))
{
}

/* The last swap the register file told timing of. */
static struct {
    int calls, vsync, interval;
} swapped;

void
voodoo_chip_swap(UNUSED(voodoo_t *voodoo), int vsync, int interval)
{
    swapped.calls++;
    swapped.vsync    = vsync;
    swapped.interval = interval;
}

void
voodoo_gfx3d_show(UNUSED(voodoo_gfx3d_t *g), UNUSED(const voodoo_t *voodoo), UNUSED(uint32_t offset))
{
}

void
voodoo_gfx3d_fastfill(UNUSED(voodoo_gfx3d_t *g), UNUSED(const voodoo_t *voodoo),
                      UNUSED(const voodoo_params_t *params))
{
}

/* What the triangles drawn through gfx3d counted, for a stand-in renderer. */
static uint32_t gfx3d_counted[VOODOO_PIXEL_COUNTERS];

void
voodoo_gfx3d_pixel_counters(UNUSED(voodoo_gfx3d_t *g), uint32_t counts[VOODOO_PIXEL_COUNTERS])
{
    memcpy(counts, gfx3d_counted, sizeof(gfx3d_counted));
}

void
voodoo_gfx3d_clear_pixel_counters(UNUSED(voodoo_gfx3d_t *g))
{
    memset(gfx3d_counted, 0, sizeof(gfx3d_counted));
}

void
voodoo_recalc_tex(UNUSED(voodoo_t *voodoo), UNUSED(int tmu))
{
}

void
banshee_set_overlay_addr(UNUSED(void *priv), UNUSED(uint32_t addr))
{
}

uint32_t
banshee_shown(UNUSED(void *priv), uint32_t addr)
{
    return addr;
}

int
voodoo_gfx3d_blit(UNUSED(voodoo_t *voodoo), UNUSED(const struct gfx3d_blit_t *op))
{
    return 0;
}

void
voodoo_gfx3d_rect(struct gfx3d_blit_rect_t *r, UNUSED(int x), UNUSED(int x_dir), UNUSED(int count), UNUSED(int y),
                  UNUSED(int y_dir), UNUSED(int rows))
{
    memset(r, 0, sizeof(*r));
}

void
gfx3d_blit_reset(UNUSED(gfx3d_blit_t *op))
{
}

void
thread_set_event(UNUSED(event_t *arg))
{
}

void
thread_reset_event(UNUSED(event_t *arg))
{
}

/* The board whose queued triangle a render thread draws while the FIFO waits for it, adding 7 to each counter. */
static voodoo_t *rendering;

static void
render_queued(voodoo_t *voodoo)
{
    if (PARAMS_READ_IDX(voodoo, 0) == PARAMS_WRITE_IDX(voodoo))
        return;
    PARAMS_READ_IDX(voodoo, 0) = PARAMS_WRITE_IDX(voodoo);
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        voodoo->pixel_counters[0][c] += 7;
}

int
thread_wait_event(UNUSED(event_t *arg), UNUSED(int timeout))
{
    if (rendering)
        render_queued(rendering);
    return 0;
}

int
thread_wait_mutex(UNUSED(mutex_t *arg))
{
    return 1;
}

int
thread_release_mutex(UNUSED(mutex_t *mutex))
{
    return 1;
}

void
pclog(UNUSED(const char *fmt), ...)
{
}

static voodoo_t *
voodoo_create(int type)
{
    voodoo_t *voodoo = calloc(1, sizeof(voodoo_t));

    voodoo->type           = type;
    voodoo->render_threads = 1;
    voodoo->v_disp         = 480;
    voodoo->fb_mem         = calloc(1, FB_SIZE);
    voodoo->fb_mask        = FB_SIZE - 1;
    voodoo->row_width      = ROW_BYTES;
    voodoo->aux_row_width  = ROW_BYTES;
    return voodoo;
}

static void
expect(const char *what, uint32_t got, uint32_t want)
{
    if (got != want) {
        fprintf(stderr, "%s: %u, not %u\n", what, got, want);
        failures++;
    }
}

static void
set_counters(voodoo_t *voodoo, uint32_t v)
{
    memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        voodoo->pixel_counters[VOODOO_FIFO_COUNTERS][c] = v;
}

static uint32_t
counters_sum(const voodoo_t *voodoo)
{
    uint32_t sum = 0;

    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        sum += voodoo_pixel_counter(voodoo, c);
    return sum;
}

/* Bit 0 of nopCMD alone clears the pixel counters: Glide writes 0 to it to wait for idle, between a triangle and
   its grSstPerfStats. */
static void
check_nop_clears_counters_on_bit_0(voodoo_t *voodoo)
{
    set_counters(voodoo, 7);
    voodoo_reg_writel(SST_nopCMD, 0, voodoo);
    expect("nopCMD 0: the counters", counters_sum(voodoo), 5 * 7);
    voodoo_reg_writel(SST_nopCMD, 2, voodoo);
    expect("nopCMD 2: the pixel counters", counters_sum(voodoo), 5 * 7);
    voodoo_reg_writel(SST_nopCMD, 1, voodoo);
    expect("nopCMD 1: the counters", counters_sum(voodoo), 0);
}

/* nopCMD clears the counters once the triangles before it are drawn, as the command FIFO runs it after them. It
   cleared them while the render threads were still drawing, whose pixels then counted into the next reading. */
static void
check_nop_clears_counters_after_queued_triangles(voodoo_t *voodoo)
{
    set_counters(voodoo, 0);
    PARAMS_WRITE_IDX(voodoo) = PARAMS_READ_IDX(voodoo, 0) + 1;
    rendering                = voodoo;
    voodoo_reg_writel(SST_nopCMD, 1, voodoo);
    render_queued(voodoo); /* the render thread goes on with what is left */
    rendering = NULL;
    expect("nopCMD 1 after a queued triangle: the counters", counters_sum(voodoo), 0);
}

/* With the triangles drawn through gfx3d, a counter's register adds what they counted to what the threads here
   counted, in its 24 bits, and nopCMD bit 0 clears both. */
static void
check_counters_through_gfx3d(voodoo_t *voodoo)
{
    static char stand_in;

    voodoo->gfx3d = (voodoo_gfx3d_t *) &stand_in;
    set_counters(voodoo, 7);
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        gfx3d_counted[c] = 0xfffff0 + (uint32_t) c;
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        expect("a counter with gfx3d's", voodoo_reg_pixel_counter(voodoo, c), (7 + 0xfffff0 + (uint32_t) c) & 0xffffff);
    voodoo_reg_writel(SST_nopCMD, 1, voodoo);
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        expect("nopCMD 1: a counter with gfx3d's", voodoo_reg_pixel_counter(voodoo, c), 0);
    voodoo->gfx3d = NULL;
}

/* fbiTrianglesOut counts each triangle the FIFO hands the walker, by either command, in 24 bits; nopCMD bit 1 clears
   it and bit 0 leaves it (Voodoo2 5.21, 5.34). */
static void
check_triangles_out(void)
{
    voodoo_t *voodoo = voodoo_create(VOODOO_2);

    voodoo_reg_writel(SST_triangleCMD, 0, voodoo);
    voodoo_reg_writel(SST_ftriangleCMD, 0, voodoo);
    voodoo_reg_writel(SST_triangleCMD, 1u << 31, voodoo);
    expect("three triangles: fbiTrianglesOut", voodoo_triangles_out(voodoo), 3);
    voodoo_reg_writel(SST_nopCMD, 1, voodoo);
    expect("nopCMD 1: fbiTrianglesOut", voodoo_triangles_out(voodoo), 3);
    voodoo_reg_writel(SST_nopCMD, 2, voodoo);
    expect("nopCMD 2: fbiTrianglesOut", voodoo_triangles_out(voodoo), 0);
    voodoo->triangles_out = 0xffffff;
    voodoo_reg_writel(SST_triangleCMD, 0, voodoo);
    expect("past 24 bits: fbiTrianglesOut", voodoo_triangles_out(voodoo), 0);
}

/* status bits 11:10 name the buffer the monitor shows (SST-1 spec 5.1): the one of the buffers fbiInit2 spaces that
   the display starts at. Glide's sst1InitClearSwapPending reads them to leave buffer 0 shown. */
static void
check_displayed_buffer(void)
{
    voodoo_t *voodoo = voodoo_create(VOODOO_2);

    voodoo->fbiInit2 = 75u << 11; /* buffers 300 KB apart */
    for (uint32_t buffer = 0; buffer < 3; buffer++) {
        voodoo->front_offset = buffer * 75u * 4096u;
        expect("the displayed buffer", voodoo_displayed_buffer(voodoo), buffer);
    }
}

static void
fastfill(voodoo_t *voodoo, uint32_t fbz, int left, int right, int low, int high, uint32_t za)
{
    voodoo_reg_writel(SST_fbzMode, fbz, voodoo);
    voodoo_reg_writel(SST_clipLeftRight, (uint32_t) (left << 16) | (uint32_t) right, voodoo);
    voodoo_reg_writel(SST_clipLowYHighY, (uint32_t) (low << 16) | (uint32_t) high, voodoo);
    voodoo_reg_writel(SST_zaColor, za, voodoo);
    voodoo_reg_writel(SST_color1, 0x00804020, voodoo);
    voodoo_reg_writel(SST_fastfillCMD, 0, voodoo);
}

/* A FASTFILL's pixels count in fbiPixelsOut whatever the RGB mask; an SLI board counts the rows it keeps. */
static void
check_fastfill_counts_pixels_out(voodoo_t *voodoo)
{
    static voodoo_set_t pair = { .nr_cards = 2 };
    static const struct {
        uint32_t fbz;
        int      sli, board;
        uint32_t want;
    } fills[] = {
        { FBZ_RGB_WMASK,                0, 0, 40 * 10 },
        { FBZ_DEPTH_WMASK,              0, 0, 40 * 10 },
        { 0,                            0, 0, 40 * 10 },
        { FBZ_RGB_WMASK | FBZ_Y_ORIGIN, 0, 0, 40 * 10 },
        { FBZ_RGB_WMASK,                1, 0, 40 * 5  },
        { FBZ_RGB_WMASK,                1, 1, 40 * 5  },
        { FBZ_RGB_WMASK | FBZ_Y_ORIGIN, 1, 0, 40 * 5  },
    };
    char what[64];

    for (int n = 0; n < (int) (sizeof(fills) / sizeof(fills[0])); n++) {
        voodoo->set        = fills[n].sli ? &pair : NULL;
        voodoo->fbiInit1   = fills[n].sli ? FBIINIT1_SLI_ENABLE : 0;
        voodoo->initEnable = fills[n].board ? INITENABLE_SLI_MASTER_SLAVE : 0;
        voodoo_reg_writel(SST_nopCMD, 1, voodoo);
        fastfill(voodoo, fills[n].fbz, 10, 50, 20, 30, 0x1234);
        snprintf(what, sizeof(what), "fill %d: fbiPixelsOut", n);
        expect(what, voodoo_pixel_counter(voodoo, VOODOO_PIXELS_OUT), fills[n].want);
    }
    voodoo->set        = NULL;
    voodoo->fbiInit1   = 0;
    voodoo->initEnable = 0;
}

/* A FASTFILL of the alpha planes writes zaColor's alpha, where Glide's grBufferClear puts it, not its depth. */
static uint16_t
aux_at(const voodoo_t *voodoo, int x, int y)
{
    return *(const uint16_t *) &voodoo->fb_mem[voodoo->params.aux_offset + (uint32_t) (y * ROW_BYTES + 2 * x)];
}

static void
check_fastfill_alpha_planes(voodoo_t *voodoo)
{
    voodoo->params.aux_offset = FB_SIZE / 2;
    fastfill(voodoo, FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE, 10, 50, 20, 30, 0x5a001234);
    expect("alpha planes fill", aux_at(voodoo, 30, 25), 0x5a);
    fastfill(voodoo, FBZ_DEPTH_WMASK, 10, 50, 20, 30, 0x5a001234);
    expect("depth fill", aux_at(voodoo, 30, 25), 0x1234);
}

/* The clocks the commands charge the unit timing builds, from none. */
static uint32_t
charged(voodoo_t *voodoo, uint32_t addr, uint32_t val)
{
    memset(&voodoo->timing.unit, 0, sizeof(voodoo->timing.unit));
    voodoo_reg_writel(addr, val, voodoo);
    expect("a command is the engine's", voodoo->timing.unit.engine, 1);
    return voodoo->timing.unit.clocks;
}

static void
triangle_at(voodoo_t *voodoo, int ax, int ay, int bx, int by, int cx, int cy)
{
    voodoo_reg_writel(SST_vertexAx, (uint32_t) (ax << 4), voodoo);
    voodoo_reg_writel(SST_vertexAy, (uint32_t) (ay << 4), voodoo);
    voodoo_reg_writel(SST_vertexBx, (uint32_t) (bx << 4), voodoo);
    voodoo_reg_writel(SST_vertexBy, (uint32_t) (by << 4), voodoo);
    voodoo_reg_writel(SST_vertexCx, (uint32_t) (cx << 4), voodoo);
    voodoo_reg_writel(SST_vertexCy, (uint32_t) (cy << 4), voodoo);
}

/* Each command charges the engine its clocks (SST-1 r1.61 chapter 2 and 5.18, Voodoo2 r1.16's performance table): a
   FASTFILL two pixels a clock, a triangle a pixel a clock or its setup, 7 clocks or 16 with subpixel correction,
   whichever is longer, an SLI board half the lines, and a NOP none, though it waits for the commands before it. A
   swap tells timing whether it waits for a retrace and how many more. */
static void
check_command_costs(void)
{
    static voodoo_set_t pair   = { .nr_cards = 2 };
    voodoo_t           *voodoo = voodoo_create(VOODOO_2);

    voodoo->chip_timing = 1;
    voodoo_reg_writel(SST_fbzMode, 0, voodoo);
    voodoo_reg_writel(SST_clipLeftRight, (10u << 16) | 50u, voodoo);
    voodoo_reg_writel(SST_clipLowYHighY, (20u << 16) | 30u, voodoo);
    expect("a 40x10 FASTFILL's clocks", charged(voodoo, SST_fastfillCMD, 0), 40 * 10 / 2);

    triangle_at(voodoo, 0, 0, 32, 0, 0, 32);
    expect("a triangle of 512 pixels' clocks", charged(voodoo, SST_triangleCMD, 0), 512);
    triangle_at(voodoo, 0, 0, 2, 0, 0, 2);
    expect("a triangle of 2 pixels' clocks: its setup", charged(voodoo, SST_triangleCMD, 0), 7);
    voodoo_reg_writel(SST_fbzColorPath, FBZ_PARAM_ADJUST, voodoo);
    expect("its setup with subpixel correction", charged(voodoo, SST_triangleCMD, 0), 16);
    voodoo_reg_writel(SST_fbzColorPath, 0, voodoo);

    voodoo_reg_writel(SST_fbzMode, 1, voodoo); /* clipped to the 40x10 window */
    triangle_at(voodoo, 0, 0, 100, 0, 0, 100);
    expect("a triangle clipped to 40x10's clocks", charged(voodoo, SST_triangleCMD, 0), 40 * 10);
    voodoo->set      = &pair;
    voodoo->fbiInit1 = FBIINIT1_SLI_ENABLE;
    expect("an SLI board's half", charged(voodoo, SST_triangleCMD, 0), 40 * 10 / 2);
    voodoo->set      = NULL;
    voodoo->fbiInit1 = 0;

    expect("a NOP's clocks", charged(voodoo, SST_nopCMD, 0), 0);

    voodoo_reg_writel(SST_swapbufferCMD, (3u << 1) | 1u, voodoo);
    expect("a swap tells timing", swapped.calls, 1);
    expect("a swap's retrace", swapped.vsync, 1);
    expect("a swap's interval", swapped.interval, 3);
    voodoo_reg_writel(SST_swapbufferCMD, 0, voodoo);
    expect("an immediate swap's retrace", swapped.vsync, 0);
}

/* Voodoo2's blits charge the rates of its performance table (r1.16): a pixel every 2 clocks screen to screen, one a
   clock filled or from the CPU, and 16 a clock by SGRAM fill, a page of 2048 a row. */
static void
check_blit_costs(void)
{
    voodoo_t *voodoo = voodoo_create(VOODOO_2);

    voodoo->chip_timing = 1;
    voodoo_reg_writel(SST_bltDstXY, 0, voodoo);
    voodoo_reg_writel(SST_bltSize, (9u << 16) | 39u, voodoo); /* 40x10 copied, 39x10 filled */
    expect("a 40x10 screen to screen blit's clocks",
           charged(voodoo, SST_bltCommand, (1u << 31) | BLIT_COMMAND_SCREEN_TO_SCREEN), 2 * 40 * 10);
    expect("a 39x10 fill's clocks", charged(voodoo, SST_bltCommand, (1u << 31) | BLIT_COMMAND_RECT_FILL), 39 * 10);
    expect("10 pages of SGRAM fill's clocks", charged(voodoo, SST_bltCommand, (1u << 31) | BLIT_COMMAND_SGRAM_FILL),
           10 * 2048 / 16);

    voodoo_reg_writel(SST_bltSize, 3u, voodoo); /* a row of 4 */
    voodoo_reg_writel(SST_bltCommand, (1u << 31) | BLIT_COMMAND_CPU_TO_SCREEN | BLIT_SRC_16BPP, voodoo);
    memset(&voodoo->timing.unit, 0, sizeof(voodoo->timing.unit));
    voodoo_reg_writel(SST_bltData, 0x12345678, voodoo);
    voodoo_reg_writel(SST_bltData, 0x12345678, voodoo);
    expect("a CPU row of 4's clocks", voodoo->timing.unit.clocks, 4);
}

/* Without chip time, the device option's default, the commands tell timing nothing. */
static void
check_untimed_commands_charge_nothing(void)
{
    voodoo_t *voodoo = voodoo_create(VOODOO_2);

    voodoo_reg_writel(SST_clipLeftRight, (10u << 16) | 50u, voodoo);
    voodoo_reg_writel(SST_clipLowYHighY, (20u << 16) | 30u, voodoo);
    voodoo_reg_writel(SST_fastfillCMD, 0, voodoo);
    triangle_at(voodoo, 0, 0, 32, 0, 0, 32);
    voodoo_reg_writel(SST_triangleCMD, 0, voodoo);
    voodoo_reg_writel(SST_nopCMD, 0, voodoo);
    voodoo_reg_writel(SST_bltSize, (9u << 16) | 39u, voodoo);
    voodoo_reg_writel(SST_bltCommand, (1u << 31) | BLIT_COMMAND_RECT_FILL, voodoo);
    expect("an untimed chip's clocks", voodoo->timing.unit.clocks, 0);
    expect("an untimed chip's engine", voodoo->timing.unit.engine, 0);
}

int
main(void)
{
    voodoo_t *voodoo = voodoo_create(VOODOO_1);

    check_nop_clears_counters_on_bit_0(voodoo);
    check_nop_clears_counters_after_queued_triangles(voodoo);
    check_counters_through_gfx3d(voodoo);
    check_fastfill_counts_pixels_out(voodoo);
    check_fastfill_alpha_planes(voodoo);
    check_command_costs();
    check_blit_costs();
    check_untimed_commands_charge_nothing();
    check_triangles_out();
    check_displayed_buffer();
    printf("%d failures\n", failures);
    return failures != 0;
}
