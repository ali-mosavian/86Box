/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV10 and NV15 hardware cursor and video
 *          overlay against oracle vectors. Each vector programs the
 *          cursor or PVIDEO registers, latches them as scanout does, and
 *          composes one display line over a video memory and a line
 *          seeded from a number, VRAM read through an aperture tile map
 *          or not; it holds a digest of the line's colors after.
 *
 *          The vectors (nv_scanout_vectors.h) were recorded from the code
 *          that composed each pixel itself, before the cursor and the
 *          overlay moved onto gfx3d's scanout composite: A1R5G5B5 and
 *          premultiplied A8R8G8B8 cursors of 32 and 64 pixels at every
 *          edge of the line, and YUYV and UYVY overlays at their scales,
 *          source points, limits, colour keys, BT.601 and BT.709 and
 *          video controls. Composition keeps the line's top byte, which
 *          the digests leave out. The A1R5G5B5 cursors' digests were
 *          recorded again when a pixel with A = 0 came to XOR its colour:
 *          the code before still gave every old digest, and each pixel
 *          that moved had been the line's and became it XOR a widened
 *          15-bit colour. The ten overlay lines that moved when POINT_IN
 *          Y went from three unsigned fraction bits to signed 12.4 were
 *          recorded again.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

#define VRAM_SIZE (1u << 20)
#define LINE_W    1024

enum {
    SCANOUT_CURSOR,
    SCANOUT_OVERLAY,
    SCANOUTS
};

static const char *const scanout_names[SCANOUTS] = { "cursor", "overlay" };

/* One composed line. run() names the parameters p of each kind. */
typedef struct {
    uint8_t  kind;
    uint32_t world; /* seed of VRAM, its aperture tile map and the line */
    int64_t  p[20];
    uint64_t line; /* digest of the line's colors after */
} nv_scanout_vector_t;

#include "nv_scanout_vectors.h"

static uint8_t   vram[VRAM_SIZE];
static uint8_t   changed[VRAM_SIZE >> 12];
static uint32_t  blocks[2 * VRAM_SIZE / NV10_TILE_BLOCK];
static uint32_t  line[LINE_W];
static bitmap_t  target;
static monitor_t monitor;
static nv_t      nv;
uint32_t        *video_15to32;

static const nv_chip_t chip = { .vram_size = VRAM_SIZE, .cursor = 1, .cursor_argb = 1, .pvideo = &nv10_pvideo };

int
nv_pmc_enabled(const nv_t *d, uint32_t engine)
{
    (void) d;
    (void) engine;
    return 1;
}

void
nv_pmc_update_irq(nv_t *d)
{
    (void) d;
}

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
}

/* The NV10 cursor neither lies in instance memory nor redraws on a move. */
uint32_t
nv_ramin_address(const nv_t *d, uint32_t offset)
{
    (void) d;
    return offset;
}

void
nv_vga_recalctimings(nv_t *d)
{
    (void) d;
}

int
nv10_pfb_graph_aliased(const nv_t *d)
{
    (void) d;
    return 0;
}

static uint64_t
next64(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15ull);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static uint32_t
next32(uint64_t *state)
{
    return (uint32_t) next64(state);
}

/* The 15 to 32-bit table the display keeps, as video.c makes it. */
static uint32_t
calc_15to32(int c)
{
    const int b = c & 31;
    const int g = (c >> 5) & 31;
    const int r = (c >> 10) & 31;

    return (uint32_t) (int) ((double) b / 31.0 * 255.0) | ((uint32_t) (int) ((double) g / 31.0 * 255.0) << 8)
        | ((uint32_t) (int) ((double) r / 31.0 * 255.0) << 16) | 0xff000000u;
}

/* VRAM, an aperture tile map half of the time, and the line, from a seed. */
static void
seed_world(uint32_t seed)
{
    uint64_t state = seed;

    for (uint32_t i = 0; i < VRAM_SIZE; i += 8) {
        const uint64_t value = next64(&state);

        memcpy(vram + i, &value, 8);
    }
    for (uint32_t i = 0; i < VRAM_SIZE / NV10_TILE_BLOCK; i++)
        blocks[i] = i * NV10_TILE_BLOCK;
    nv.fb_map.active = next32(&state) & 1;
    if (nv.fb_map.active)
        for (uint32_t i = VRAM_SIZE / NV10_TILE_BLOCK - 1; i > 0; i--) {
            const uint32_t j = next32(&state) % (i + 1);
            const uint32_t t = blocks[i];

            blocks[i] = blocks[j];
            blocks[j] = t;
        }
    for (unsigned x = 0; x < LINE_W; x++)
        line[x] = next32(&state);
}

static uint64_t
digest(void)
{
    uint64_t hash = 0xcbf29ce484222325ull;

    for (unsigned x = 0; x < LINE_W; x++)
        hash = (hash ^ (line[x] & 0xffffff)) * 0x100000001b3ull;
    return hash;
}

/* Composes a vector's line. */
static void
run(const nv_scanout_vector_t *v)
{
    const int64_t *p     = v->p;
    uint64_t       state = v->world ^ 0x5ca1ab1eu;
    svga_t        *svga  = &nv.svga;

    target.w = (int) p[1];
    target.h = 2048;
    switch (v->kind) {
        case SCANOUT_CURSOR:
            /* config 0, offset 2, position 3, width of the line 1, x_add 4, hdisp 5, rows left 6, line 7 */
            svga->x_add = (int) p[4];
            svga->hdisp = (int) p[5];
            nv10_cursor_write(&nv, NV10_CURSOR_OFFSET, (uint32_t) p[2]);
            nv10_cursor_write(&nv, NV10_CURSOR_POSITION, (uint32_t) p[3]);
            nv10_cursor_write(&nv, NV10_CURSOR_CONFIG, (uint32_t) p[0]);
            svga->hwcursor_latch = svga->hwcursor;
            svga->hwcursor_on    = (int) p[6];
            nv10_cursor_draw(svga, (int) p[7]);
            break;
        case SCANOUT_OVERLAY:
            /* registers 0, 2-12 (PVIDEO_LIMIT to PVIDEO_FORMAT, PVIDEO_BASE in 0), width of the line 1, key 13,
               x_add 14, y_add 15, hdisp 16, line 17, pixels keyed 18 in 256ths */
            nv10_pvideo_reset(&nv);
            for (unsigned reg = 0; reg < PVIDEO_REG_COUNT; reg++)
                nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + reg * 8, (uint32_t) p[reg ? reg + 1 : 0]);
            nv10_pvideo_write(&nv, NV10_PVIDEO_COLOR_KEY, (uint32_t) p[13]);
            nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
            nv10_pvideo_latch(&nv);
            svga->overlay_latch = svga->overlay;
            svga->x_add         = (int) p[14];
            svga->y_add         = (int) p[15];
            svga->hdisp         = (int) p[16];
            for (unsigned x = 0; x < LINE_W; x++)
                if ((next32(&state) & 255) < p[18])
                    line[x] = (line[x] & 0xff000000u) | ((uint32_t) p[13] & 0xffffff);
            nv10_pvideo_draw(svga, (int) p[17]);
            break;
        default:
            break;
    }
}

uint32_t
svga_lookup_lut_ram(svga_t *svga, uint32_t val) /* as vid_svga_render.c's, without a palette */
{
    (void) svga;
    return val;
}

static uint32_t
conv_16to32(svga_t *svga, uint16_t color, uint8_t bpp)
{
    (void) svga;
    return bpp == 16 && color == 0xf81f ? 0xfff800f8u : 0;
}

/* Drivers give PVIDEO_COLOR_KEY as a raw pixel of the screen: F81Fh at 16 bpp, where it matched no pixel shown. */
static unsigned
key_16bpp(void)
{
    svga_t *svga = &nv.svga;

    svga->bpp          = 16;
    svga->conv_16to32  = conv_16to32;
    nv10_pvideo_reset(&nv);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_LIMIT * 8, VRAM_SIZE - 1);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_SIZE_IN * 8, 0x00080008);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_DS_DX * 8, 1u << 20);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_DT_DY * 8, 1u << 20);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_SIZE_OUT * 8, 0x00080008);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_FORMAT * 8, NV10_PVIDEO_FORMAT_KEY | 16);
    nv10_pvideo_write(&nv, NV10_PVIDEO_COLOR_KEY, 0xf81f);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_latch(&nv);
    svga->bpp = 0;
    return nv.pvideo.composite.key.key != 0xf800f8;
}

/* Composes line `row` of an 8x8 YUYV overlay at (x, 0), each source row its own grey, with POINT_IN and DT_DY, over a
   line of 11111111h; doubled, in a 320-pixel mode the svga core draws on 640 columns; in a line the svga core pans by
   `pan` pixels. */
static void
overlay_line(uint32_t point_in, uint32_t dt_dy, int x, int row, int doubled, int pan)
{
    svga_t *svga = &nv.svga;

    seed_world(0x9017);
    nv.fb_map.active = 0;
    for (unsigned i = 0; i < LINE_W; i++)
        line[i] = 0x11111111;
    for (int r = 0; r < 8; r++)
        for (int i = 0; i < 16; i += 2) {
            vram[0x1000 + r * 16 + i]     = (uint8_t) (32 + 24 * r); /* Y */
            vram[0x1000 + r * 16 + i + 1] = 128;                     /* U, V */
        }
    nv10_pvideo_reset(&nv);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_OFFSET * 8, 0x1000);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_SIZE_IN * 8, 0x00080008);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_POINT_IN * 8, point_in);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_DS_DX * 8, 1u << 20);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_DT_DY * 8, dt_dy);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_POINT_OUT * 8, (uint32_t) x);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_SIZE_OUT * 8, 0x00100008);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BASE + PVIDEO_FORMAT * 8, NV10_PVIDEO_FORMAT_YUYV | 16);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_latch(&nv);
    svga->overlay_latch = svga->overlay;
    svga->x_add         = -pan;
    svga->scrollcache   = pan;
    svga->y_add         = 0;
    svga->hdisp         = doubled ? 640 : LINE_W;
    nv.line_pixels      = doubled ? 320 : 0;
    target.w            = LINE_W;
    target.h            = 2048;
    nv10_pvideo_draw(svga, row);
    nv.line_pixels    = 0;
    svga->x_add       = 0;
    svga->scrollcache = 0;
}

/* The first pixel of line `row` of that overlay at (0, 0). */
static uint32_t
overlay_row(uint32_t point_in, uint32_t dt_dy, int row)
{
    overlay_line(point_in, dt_dy, 0, row, 0, 0);
    return line[0] & 0xffffff;
}

/* POINT_IN Y is 12.4 fixed point, as X is, and signed: xf86-video-nv and nouveau's X driver write (y << 4) in 31:16,
   29.57 class177aUpdatePointIn_NV10 a 12.3 Y at bit 17, and 71.89 starts an overlay scaled 2x a quarter line up
   (FFFC0000h). The model took Y unsigned with three fraction bits: XP's overlay under 71.89 was not drawn. */
static unsigned
point_in_rows(void)
{
    static const struct {
        uint32_t point_in, dt_dy;
        int      rows[6]; /* the source row of lines 0-5 */
    } cases[] = {
        { 0xfffc0000, 1u << 19, { 0, 0, 0, 1, 1, 2 } }, /* -0.25 + 0.5 j, the rows before 0 held to it */
        { 0x00080000, 1u << 20, { 0, 1, 2, 3, 4, 5 } }, /* 0.5 + j */
        { 0x00200000, 1u << 20, { 2, 3, 4, 5, 6, 7 } }, /* 2 + j */
    };
    uint32_t grey[8];
    unsigned failed = 0;

    for (int r = 0; r < 8; r++)
        grey[r] = overlay_row(0, 1u << 20, r);
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
        for (int j = 0; j < 6; j++) {
            const uint32_t got = overlay_row(cases[c].point_in, cases[c].dt_dy, j);

            if (got != grey[cases[c].rows[j]]) {
                fprintf(stderr, "POINT_IN %08x DT_DY %08x line %d: %06x, row %d is %06x\n", cases[c].point_in,
                        cases[c].dt_dy, j, got, cases[c].rows[j], grey[cases[c].rows[j]]);
                failed++;
            }
        }
    return failed;
}

/* Whether columns [from, to) of the line, of the first 96, hold the colour `inside` (the others still `outside`);
   counts the columns that do not. */
static unsigned
columns_hold(const char *what, unsigned from, unsigned to, uint32_t inside, uint32_t outside)
{
    unsigned failed = 0;

    for (unsigned x = 0; x < 96; x++) {
        const uint32_t want = x >= from && x < to ? inside : outside;

        if ((line[x] & 0xffffff) != (want & 0xffffff) && failed++ < 4)
            fprintf(stderr, "%s: column %u is %08x, not %06x\n", what, x, line[x], want & 0xffffff);
    }
    return failed;
}

/* The svga core draws a 320-wide mode on 400 lines or more twice as wide (vid_svga.c, "keeping 4:3"); the chip scans
   320 pixels, so its cursor and its overlay cover two columns a pixel from twice their X. The model drew them at
   their X and width in columns: XP's pointer in 320x240 under 71.89 showed half way across and half as wide. Returns
   the failures. */
static unsigned
doubled_line(void)
{
    svga_t  *svga   = &nv.svga;
    unsigned failed = 0;

    seed_world(0x320);
    nv.fb_map.active = 0;
    for (unsigned i = 0; i < 32; i++) {
        vram[0x2000 + 2 * i]     = 0x1f; /* row 0: A1R5G5B5 801Fh, opaque blue */
        vram[0x2000 + 2 * i + 1] = 0x80;
    }
    nv10_cursor_write(&nv, NV10_CURSOR_OFFSET, 0x2000);
    nv10_cursor_write(&nv, NV10_CURSOR_POSITION, 8);
    nv10_cursor_write(&nv, NV10_CURSOR_CONFIG, 0x02000101);
    svga->hwcursor_latch = svga->hwcursor;
    svga->hwcursor_on    = 32;
    svga->x_add          = 0;
    svga->hdisp          = 640;
    nv.line_pixels       = 320;
    target.w             = LINE_W;
    target.h             = 2048;
    for (unsigned x = 0; x < LINE_W; x++)
        line[x] = 0x11111111;
    nv10_cursor_draw(svga, 0);
    failed += columns_hold("a cursor at 8 in a doubled line", 16, 80, 0x0000ff, 0x11111111);
    nv.line_pixels = 0;
    overlay_line(0, 1u << 20, 8, 0, 1, 0);
    failed += columns_hold("an overlay at 8 in a doubled line", 16, 32, line[16], 0x11111111);
    failed += line[16] == 0x11111111;
    return failed;
}

/* A pel pan moves the picture, not the cursor or the overlay, which the chip places on the screen: the svga core
   draws a line panned 3 pixels from x_add -3. The model placed them from x_add, 3 columns left. Returns the
   failures. */
static unsigned
panned_line(void)
{
    svga_t  *svga   = &nv.svga;
    unsigned failed = 0;

    seed_world(0x3a9);
    nv.fb_map.active = 0;
    for (unsigned i = 0; i < 32; i++) {
        vram[0x2000 + 2 * i]     = 0x1f; /* row 0: A1R5G5B5 801Fh, opaque blue */
        vram[0x2000 + 2 * i + 1] = 0x80;
    }
    nv10_cursor_write(&nv, NV10_CURSOR_OFFSET, 0x2000);
    nv10_cursor_write(&nv, NV10_CURSOR_POSITION, 8);
    nv10_cursor_write(&nv, NV10_CURSOR_CONFIG, 0x02000101);
    svga->hwcursor_latch = svga->hwcursor;
    svga->hwcursor_on    = 32;
    svga->x_add          = -3;
    svga->scrollcache    = 3;
    svga->hdisp          = 640;
    target.w             = LINE_W;
    target.h             = 2048;
    for (unsigned x = 0; x < LINE_W; x++)
        line[x] = 0x11111111;
    nv10_cursor_draw(svga, 0);
    svga->x_add       = 0;
    svga->scrollcache = 0;
    failed += columns_hold("a cursor at 8 in a line panned 3", 8, 40, 0x0000ff, 0x11111111);
    overlay_line(0, 1u << 20, 8, 0, 0, 3);
    failed += columns_hold("an overlay at 8 in a line panned 3", 8, 16, line[8], 0x11111111);
    failed += line[8] == 0x11111111;
    return failed;
}

/* An overlay stop ends the buffer shown at the next vblank and raises its interrupt: the RMs' videoStopOverlay_NV10
   writes STOP while BUFFER says a buffer is in use and holds the overlay (PvideoStopActive) until the PVIDEO interrupt
   that follows clears it (videoGetEventStatus_NV10, videoServiceEvent_NV10, XP 29.57). Before, STOP dropped the
   buffer with no interrupt, and the RM refused the client's overlay from then on. Win98 3.68 writes 10h for the
   same stop (and 11h for the other kind, as 29.57) and waits the same way. Returns 1 on a failure. */
static unsigned
stop_interrupt(uint32_t stop)
{
    nv10_pvideo_reset(&nv);
    nv10_pvideo_write(&nv, NV10_PVIDEO_INTR_ENABLE, 0x11);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_latch(&nv); /* shown from this frame */
    nv10_pvideo_latch(&nv); /* the frame ends: buffer 0's interrupt */
    nv10_pvideo_write(&nv, NV10_PVIDEO_INTR, 0x11);
    const uint32_t shown = nv10_pvideo_read(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_write(&nv, NV10_PVIDEO_STOP, stop);
    const uint32_t stopping = nv10_pvideo_read(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_latch(&nv);
    const uint32_t intr = nv10_pvideo_read(&nv, NV10_PVIDEO_INTR, 1), after = nv10_pvideo_read(&nv, NV10_PVIDEO_BUFFER, 1);
    if (shown != 1 || stopping != 1 || intr != 1 || after || !nv10_pvideo_pending(&nv)) {
        fprintf(stderr, "overlay stop %x: BUFFER %x, %x at the stop, %x after; INTR %x after the vblank\n", stop, shown,
                stopping, after, intr);
        return 1;
    }
    return 0;
}

/* A stop of a buffer kicked but not yet shown raises its interrupt too: XP 6.50 and Win98 5.32 write STOP 0, kick
   buffer 0 again and stop it before the next vblank, with BUFFER reading 1, then wait for that buffer's interrupt.
   Before, the queued buffer was dropped silently and the client got 800h from the object from then on. Returns 1 on
   a failure. */
static unsigned
stop_queued_interrupt(uint32_t stop)
{
    nv10_pvideo_reset(&nv);
    nv10_pvideo_write(&nv, NV10_PVIDEO_INTR_ENABLE, 0x11);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_latch(&nv);
    nv10_pvideo_latch(&nv);
    nv10_pvideo_write(&nv, NV10_PVIDEO_INTR, 0x11);
    nv10_pvideo_write(&nv, NV10_PVIDEO_STOP, 0);
    nv10_pvideo_write(&nv, NV10_PVIDEO_BUFFER, 1);
    const uint32_t queued = nv10_pvideo_read(&nv, NV10_PVIDEO_BUFFER, 1);
    nv10_pvideo_write(&nv, NV10_PVIDEO_STOP, stop);
    nv10_pvideo_latch(&nv);
    const uint32_t intr = nv10_pvideo_read(&nv, NV10_PVIDEO_INTR, 1), after = nv10_pvideo_read(&nv, NV10_PVIDEO_BUFFER, 1);
    if (queued != 1 || intr != 1 || after || !nv10_pvideo_pending(&nv)) {
        fprintf(stderr, "overlay stop %x of a queued buffer: BUFFER %x at the stop, %x after; INTR %x after the vblank\n",
                stop, queued, after, intr);
        return 1;
    }
    return 0;
}

static void
attach(void)
{
    video_15to32 = malloc(65536 * sizeof(uint32_t));
    for (int c = 0; c < 65536; c++)
        video_15to32[c] = calc_15to32(c & 0x7fff);
    nv.chip               = &chip;
    nv.svga.priv          = &nv;
    nv.svga.vram          = vram;
    nv.svga.vram_mask     = VRAM_SIZE - 1;
    nv.svga.changedvram   = changed;
    nv.svga.monitor       = &monitor;
    nv.fb_map.blocks      = blocks;
    nv.graph_map.blocks   = blocks + VRAM_SIZE / NV10_TILE_BLOCK;
    monitor.target_buffer = &target;
    for (unsigned y = 0; y < sizeof(target.line) / sizeof(target.line[0]); y++)
        target.line[y] = line;
    for (uint32_t i = 0; i < VRAM_SIZE / NV10_TILE_BLOCK; i++)
        nv.graph_map.blocks[i] = i * NV10_TILE_BLOCK;
}

int
main(void)
{
    const unsigned count              = sizeof(nv_scanout_vectors) / sizeof(nv_scanout_vectors[0]);
    unsigned       cases[SCANOUTS]    = { 0 };
    unsigned       failures[SCANOUTS] = { 0 };
    unsigned       failed             = 0;

    attach();
    for (unsigned i = 0; i < count; i++) {
        const nv_scanout_vector_t *v = &nv_scanout_vectors[i];

        seed_world(v->world);
        run(v);
        cases[v->kind]++;
        if (digest() != v->line) {
            if (failures[v->kind]++ < 5)
                fprintf(stderr, "vector %u (%s): the line differs\n", i, scanout_names[v->kind]);
            failed++;
        }
    }
    if (key_16bpp()) {
        fprintf(stderr, "a 16 bpp color key is %06x\n", nv.pvideo.composite.key.key);
        failed++;
    }
    failed += point_in_rows();
    failed += doubled_line();
    failed += panned_line();
    for (uint32_t stop = 1; stop <= 0x11; stop += 0xf) {
        failed += stop_interrupt(stop);
        failed += stop_queued_interrupt(stop);
    }
    for (unsigned kind = 0; kind < SCANOUTS; kind++)
        printf("%-8s %4u vectors, %u failed\n", scanout_names[kind], cases[kind], failures[kind]);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
