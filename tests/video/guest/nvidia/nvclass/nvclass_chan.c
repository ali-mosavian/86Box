/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Two-channel cases: two DMA channels of one client take turns
 *          on PGRAPH and PFIFO, as the display driver and an OpenGL
 *          program do. They check what the chip and NVIDIA's RM keep
 *          apart per channel, and what the RM does when a channel or the
 *          client goes. The second channel comes from the front end
 *          (nvc_channel); the core keeps each channel's objects apart.
 *
 *          Driver facts the cases follow (XP 29.57 nv4_mini, NVIDIA's own
 *          names):
 *          - nvHalGrUnloadChannelContext_NV04 /
 *            nvHalGrLoadChannelContext_NV04 save and load the 2D state of
 *            a channel at every PGRAPH context switch: the colour
 *            registers, vertex RAM (400400h-4004FCh), the XY logic of
 *            image transfers and the rest of 322 words. A drawing begun
 *            in one channel finishes right after another channel drew.
 *          - nvHalGrInitCelsius_NV10 clears a channel's saved Celsius
 *            context when the channel's first Celsius object is made
 *            (5.32 and 71.86 do the same); nvHalGrLoadHW loads it at the
 *            next context switch. A fresh channel starts with the logic
 *            op off whatever an earlier channel left.
 *          - RmFreeClient idles every channel of the client
 *            (RmIdleClient). nvHalFifoIdleChannel_NV04/_NV10 switch
 *            CACHE1 to a channel by hand when it is a DMA channel with
 *            work pending that is not in CACHE1;
 *            nvHalFifoContextSwitch_NV04/_NV10 then clear CACHE1_DMA_CTL
 *            (3230h) bit 31 and wait for the chip to set it with the
 *            pusher off. 29.57 polls for good; 71.84, 71.86, 71.89 and
 *            72.14 give up after 200,000 polls paced by PTIMER (45.23's
 *            code has a bound too); 3.68, 5.32 and 6.50 have no such
 *            wait.
 *          Method numbers: doc/hardware/nvidia-nv15-2d.md (5Ch, 5Eh, 61h,
 *          4Ah) and nvidia-nv15-celsius.md (56h, 96h); context switching:
 *          nvidia-nv15-pgraph.md.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

#define OBJ  0 /* the drawing object */
#define SURF 1 /* the 2D surface pair */
#define CLIP 7 /* the clip object the core binds for its trace marks */

/* Object index for this file's objects, apart from the other scripts' ones in channel 0. */
#define CHAN_INDEX 0x40

/* The chip's time stamp counter against the guest's clock, from the start of the suite. */
static u64 clock_cycles;
static u32 clock_ms;

/* Leaves channel 0 selected and marks the case skipped. */
static void
skip(nvc *n, const char *why)
{
    nvc_channel(n, 0);
    nvc_case_skip(n, why);
}

/* ---- D13: a 2D drawing split by another channel's drawing ---- */

/* Channel A begins a drawing, channel B draws one of its own, channel A finishes. Each step writes its methods and
   its part of the reference. B sets the same state as A except the piece under test. The class is `cls`, or `alt`
   where the RM refuses `cls`; `surf` is its surface method and `op` its OPERATION method (0 for 2FCh). */
typedef struct split_case {
    const char *id;
    u32         cls, alt, surf, op;
    void (*a_begin)(nvc *n, nvc_target *t, const nvc_pipe *p);
    void (*b_draw)(nvc *n, nvc_target *t, const nvc_pipe *p);
    void (*a_end)(nvc *n, nvc_target *t, const nvc_pipe *p);
} split_case;

/* The drawing object of the case's class in the selected channel on a 2D surface pair over `t`, with SRCCOPY (3).
   0 when the RM refuses the class. */
static u32
draw_object(nvc *n, const split_case *s, u32 cls, const nvc_target *t)
{
    u32 h;
    if (nvc_surf2d(n, SURF, t->fmt, t->pitch, t->offset, t->offset))
        return 0;
    h = nvc_object_get(n, cls, CHAN_INDEX);
    if (!h)
        return 0;
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, s->surf, nvc_object_get(n, nvc_surf2d_class(n), 0));
    nvc_m(n, OBJ, s->op ? s->op : 0x2FC, 3);
    return h;
}

/* The case's class: `cls`, else `alt` when the RM refuses `cls` and the case has one. */
static u32
split_class(nvc *n, const split_case *s)
{
    if (s->alt && !nvc_object_try(n, s->cls, CHAN_INDEX))
        return s->alt;
    return s->cls;
}

/* 5Eh: COLOR (304h) in A, B's rectangle in its own colour, then A's POINT and SIZE. The colour is SOURCE_COLOR
   (40050Ch), which the RM saves per channel. */
static void
rect_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) t;
    (void) p;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x00FF0000u);
}

static void
rect_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x000000FFu);
    nvc_m(n, OBJ, 0x400, 18u << 16 | 18);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 10);
    nvc_ref_rect(t, p, 18, 18, 10, 10, 0xFF0000FFu);
}

static void
rect_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 14);
    nvc_ref_rect(t, p, 2, 3, 14, 10, 0xFFFF0000u);
}

/* 5Ch: a LIN pair in A, B's line in the same colour, then A's POLYLIN vertex, which continues from A's last vertex
   (vertex RAM, saved per channel). */
#define LINE_COLOR 0x00FF00FFu

static void
line_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, LINE_COLOR);
    nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 21);
    nvc_ref_line(t, p, 2, 3, 21, 10, 0xFF000000u | LINE_COLOR);
}

static void
line_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, LINE_COLOR);
    nvc_m(n, OBJ, 0x400, 16u << 16 | 25);
    nvc_m(n, OBJ, 0x404, 28u << 16 | 30);
    nvc_ref_line(t, p, 25, 16, 30, 28, 0xFF000000u | LINE_COLOR);
}

static void
line_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x500, 29u << 16 | 3);
    nvc_ref_line(t, p, 21, 10, 3, 29, 0xFF000000u | LINE_COLOR);
}

/* 61h: A's image header and its first three rows, B's whole image, then A's last three rows. Where the next word
   lands is the XY logic (400514h-400520h), saved per channel. X8R8G8B8 (format 5), one pixel a word. */
static const u32 ifc_colors[8] = { 0xFF000000u, 0xFFFFFFFFu, 0xFFFF0000u, 0xFF00FF00u,
                                   0xFF0000FFu, 0xFFFFFF00u, 0xFF00FFFFu, 0xFFFF00FFu };

static u32
ifc_pixel(int x, int y, int seed)
{
    return ifc_colors[(x + 3 * y + seed) & 7];
}

/* Rows [y0, y1) of a w-wide image at (dx, dy), data words from method 400h + 4 * y0 * w on. */
static void
ifc_rows(nvc *n, nvc_target *t, const nvc_pipe *p, int dx, int dy, int w, int y0, int y1, int seed)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            nvc_m(n, OBJ, 0x400 + 4 * (u32) (y * w + x), ifc_pixel(x, y, seed) & 0x00FFFFFFu);
            nvc_ref_plot(t, p, dx + x, dy + y, ifc_pixel(x, y, seed));
        }
}

static void
ifc_header(nvc *n, int dx, int dy, int w, int h)
{
    nvc_m(n, OBJ, 0x300, 5);
    nvc_m(n, OBJ, 0x304, (u32) dy << 16 | (u32) dx);
    nvc_m(n, OBJ, 0x308, (u32) h << 16 | (u32) w);
    nvc_m(n, OBJ, 0x30C, (u32) h << 16 | (u32) w);
}

static void
ifc_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_header(n, 3, 4, 8, 6);
    ifc_rows(n, t, p, 3, 4, 8, 0, 3, 0);
}

static void
ifc_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_header(n, 20, 22, 6, 4);
    ifc_rows(n, t, p, 20, 22, 6, 0, 4, 5);
}

static void
ifc_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_rows(n, t, p, 3, 4, 8, 3, 6, 0);
}

/* 4Ah: COLOR1_A (3FCh) in A, B's group A rectangle in its own colour, then A's rectangle. Point and size words
   hold Y and H in the low half. */
static void
gdi_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) t;
    (void) p;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2);
    nvc_m(n, OBJ, 0x3FC, 0x00FF0000u);
}

static void
gdi_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2);
    nvc_m(n, OBJ, 0x3FC, 0x000000FFu);
    nvc_m(n, OBJ, 0x400, 18u << 16 | 18);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 10);
    nvc_ref_rect(t, p, 18, 18, 10, 10, 0xFF0000FFu);
}

static void
gdi_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x400, 2u << 16 | 3);
    nvc_m(n, OBJ, 0x404, 14u << 16 | 10);
    nvc_ref_rect(t, p, 2, 3, 14, 10, 0xFFFF0000u);
}

/* ---- the rest of the 2D state a channel keeps ----

   Driver facts and where the chip keeps each piece (envytools' hwtest method tests, pgraph_class_solid.cc,
   pgraph_class_ifc.cc and pgraph_class_sifm.cc; all of it in the words nvHalGrUnloadChannelContext_NV04 and _NV10
   save: the vertex RAM, 400500h-40058Ch, 400600h, 400760h-400768h (NV10: 400770h-400778h) and 401000h-40100Ch):
   - 4Ah groups C and E: the colours (COLOR1 in MISC32_1, COLOR0 in BITMAP_COLOR_0), the point (vertex 4), the sizes
     (vertices 3, 5 and 7) and where the bitmap's next bit goes.
   - 5Fh: POINT_IN in vertex 0, POINT_OUT in vertex 1, kept until SIZE draws.
   - 66h and 76h: SIZE_IN, DX_DU and DY_DV (vertices 3, 5 and 7), the clip (the object clip at 400560h-40056Ch) and
     the point (vertex 4), with the next pixel.
   - 77h: every method before POINT, which draws: the clip, the output point and size, the steps (MISC32_0 and vertex
     3), SIZE (MISC24_0 and _1), PITCH (DMA_PITCH, SIFM_MODE) and OFFSET (DMA_OFFSET_0).
   - 60h and 64h: LUT_OFFSET (DMA_OFFSET_0) and INDEX_FORMAT (DVD_FORMAT).
   - 5Dh: which of the mesh's vertices are in (VALID bits 4-6): a mesh draws once it has three. */

/* 4Ah groups C (transparent) and E (opaque): 32-pixel rows, one word a row, LE bit order (304h = 2). */
static const u32 gdi_bits[6] = { 0x0F0F00FFu, 0x80000001u, 0x12345678u, 0xFFFF0000u, 0x55AA55AAu, 0x01020408u };

/* Rows [y0, y1) of a bitmap at (x, y) from method `data` on, `w` pixels of each drawn; clear bits draw `c0` unless
   it is 0. */
static void
gdi_rows(nvc *n, nvc_target *t, const nvc_pipe *p, u32 data, int x, int y, int w, int y0, int y1,
         u32 c1, u32 c0)
{
    int i, j;
    for (i = y0; i < y1; i++) {
        nvc_m(n, OBJ, data + 4 * (u32) i, gdi_bits[i]);
        for (j = 0; j < w; j++)
            if (((gdi_bits[i] >> j) & 1) || c0)
                nvc_ref_plot(t, p, x + j, y + i, ((gdi_bits[i] >> j) & 1) ? c1 : c0);
    }
}

static void
gdi_format(nvc *n)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2);
}

/* Group C: CLIP (7ECh, 7F0h), COLOR1_C (7F4h), SIZE_C (7F8h), POINT_C (7FCh), the bits from 800h. */
static void
gdi_c_header(nvc *n, u32 clip_y, u32 color, int x, int y, int h)
{
    gdi_format(n);
    nvc_m(n, OBJ, 0x7EC, clip_y << 16);
    nvc_m(n, OBJ, 0x7F0, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x7F4, color);
    nvc_m(n, OBJ, 0x7F8, (u32) h << 16 | 32);
    nvc_m(n, OBJ, 0x7FC, (u32) y << 16 | (u32) x);
}

static void
gdi_c_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_c_header(n, 0, 0x00FF0000u, 0, 3, 6);
    gdi_rows(n, t, p, 0x800, 0, 3, 32, 0, 3, 0xFFFF0000u, 0);
}

static void
gdi_c_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_c_header(n, 16, 0x000000FFu, 0, 20, 4);
    gdi_rows(n, t, p, 0x800, 0, 20, 32, 0, 4, 0xFF0000FFu, 0);
}

static void
gdi_c_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_rows(n, t, p, 0x800, 0, 3, 32, 3, 6, 0xFFFF0000u, 0);
}

/* Group E: CLIP (BE4h, BE8h), COLOR0_E (BECh), COLOR1_E (BF0h), SIZE_IN_E (BF4h), SIZE_OUT_E (BF8h), POINT_E (BFCh),
   the bits from C00h. */
static void
gdi_e_header(nvc *n, u32 color0, u32 color1, int x, int y, int w_out, int h)
{
    gdi_format(n);
    nvc_m(n, OBJ, 0xBE4, 0);
    nvc_m(n, OBJ, 0xBE8, 32u << 16 | 32);
    nvc_m(n, OBJ, 0xBEC, color0);
    nvc_m(n, OBJ, 0xBF0, color1);
    nvc_m(n, OBJ, 0xBF4, (u32) h << 16 | 32);
    nvc_m(n, OBJ, 0xBF8, (u32) h << 16 | (u32) w_out);
    nvc_m(n, OBJ, 0xBFC, (u32) y << 16 | (u32) x);
}

static void
gdi_e_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_e_header(n, 0x000000FFu, 0x00FF0000u, 2, 3, 24, 6);
    gdi_rows(n, t, p, 0xC00, 2, 3, 24, 0, 3, 0xFFFF0000u, 0xFF0000FFu);
}

static void
gdi_e_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_e_header(n, 0x00FFFF00u, 0x0000FF00u, 6, 22, 16, 4);
    gdi_rows(n, t, p, 0xC00, 6, 22, 16, 0, 4, 0xFF00FF00u, 0xFFFFFF00u);
}

static void
gdi_e_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    gdi_rows(n, t, p, 0xC00, 2, 3, 24, 3, 6, 0xFFFF0000u, 0xFF0000FFu);
}

/* 5Fh: A's POINT_IN and POINT_OUT, B's blit, then A's SIZE. Source and destination are the target; no copy reads
   pixels another one wrote. */
static u32 blit_src[32 * 32];

static void
blit_copy(nvc_target *t, const nvc_pipe *p, int sx, int sy, int dx, int dy, int w, int h)
{
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            nvc_ref_plot(t, p, dx + x, dy + y, nvc_decode(t->fmt, blit_src[(sy + y) * 32 + sx + x]));
}

static void
blit_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) p;
    nvc_copy(blit_src, t->ref, sizeof(blit_src));
    nvc_m(n, OBJ, 0x300, 2u << 16 | 1);  /* from (1, 2) */
    nvc_m(n, OBJ, 0x304, 3u << 16 | 15); /* to (15, 3) */
}

static void
blit_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 20u << 16 | 2);
    nvc_m(n, OBJ, 0x304, 22u << 16 | 20);
    nvc_m(n, OBJ, 0x308, 6u << 16 | 8);
    blit_copy(t, p, 2, 20, 20, 22, 8, 6);
}

static void
blit_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x308, 8u << 16 | 10);
    blit_copy(t, p, 1, 2, 15, 3, 10, 8);
}

/* 66h (76h on the TNT): X8R8G8B8 (format 5) at twice the width, from 310h CLIP_POINT, 314h CLIP_SIZE and the 12.4
   point at 318h; A's first three rows, B's image, A's last three. */
static void
sifc_header(nvc *n, u32 cls, int w, int h, u32 dx_du, u32 clip, int x, int y)
{
    if (cls == 0x66)
        nvc_m(n, OBJ, 0x2F8, 1);
    nvc_m(n, OBJ, 0x300, 5);
    nvc_m(n, OBJ, 0x304, (u32) h << 16 | (u32) w);
    nvc_m(n, OBJ, 0x308, dx_du);
    nvc_m(n, OBJ, 0x30C, 0x00100000u);
    nvc_m(n, OBJ, 0x310, clip);
    nvc_m(n, OBJ, 0x314, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x318, ((u32) y << 4) << 16 | ((u32) x << 4));
}

/* Rows [y0, y1) of a w-wide image drawn `scale` times as wide at (dx, dy), data words from 400h + 4 * y0 * w on. */
static void
sifc_rows(nvc *n, nvc_target *t, const nvc_pipe *p, int dx, int dy, int w, int scale, int y0, int y1,
          int seed)
{
    int x, y, k;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            nvc_m(n, OBJ, 0x400 + 4 * (u32) (y * w + x), ifc_pixel(x, y, seed) & 0x00FFFFFFu);
            for (k = 0; k < scale; k++)
                nvc_ref_plot(t, p, dx + scale * x + k, dy + y, ifc_pixel(x, y, seed));
        }
}

static u32 sifc_class;

static void
sifc_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    sifc_header(n, sifc_class, 8, 6, 0x00200000u, 0, 3, 4);
    sifc_rows(n, t, p, 3, 4, 8, 2, 0, 3, 0);
}

static void
sifc_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    sifc_header(n, sifc_class, 6, 4, 0x00100000u, 16u << 16 | 16, 20, 22);
    sifc_rows(n, t, p, 20, 22, 6, 1, 0, 4, 5);
}

static void
sifc_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    sifc_rows(n, t, p, 3, 4, 8, 2, 3, 6, 0);
}

/* 77h: A sends every method but POINT (40Ch), B scales an image of its own, then A's POINT draws A's. 16 x 16
   X8R8G8B8 images (format 4) in VRAM, one pixel a step, point sampling from the corner (404h ORIGIN 2). */
#define SIFM_PITCH 64

static u32
sifm_image(nvc *n, int seed)
{
    static u32 image[16 * 16];
    u32        offset;
    int        x, y;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++)
            image[y * 16 + x] = ifc_pixel(x, y, seed) & 0x00FFFFFFu;
    offset = nvc_vram_alloc(n, sizeof(image), 256);
    nvc_vram_write(n, offset, image, sizeof(image));
    return offset;
}

static void
sifm_setup(nvc *n, u32 image, u32 clip_point, int x, int y, int w, int h)
{
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x300, 4);
    nvc_m(n, OBJ, 0x308, clip_point);
    nvc_m(n, OBJ, 0x30C, 32u << 16 | 32);
    nvc_m(n, OBJ, 0x310, (u32) y << 16 | (u32) x);
    nvc_m(n, OBJ, 0x314, (u32) h << 16 | (u32) w);
    nvc_m(n, OBJ, 0x318, 0x00100000u);
    nvc_m(n, OBJ, 0x31C, 0x00100000u);
    nvc_m(n, OBJ, 0x400, 16u << 16 | 16);
    nvc_m(n, OBJ, 0x404, 2u << 16 | SIFM_PITCH);
    nvc_m(n, OBJ, 0x408, image);
}

static void
sifm_ref(nvc_target *t, const nvc_pipe *p, int dx, int dy, int w, int h, int seed)
{
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            nvc_ref_plot(t, p, dx + x, dy + y, ifc_pixel(x, y, seed));
}

static void
sifm_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) t;
    (void) p;
    sifm_setup(n, sifm_image(n, 0), 0, 2, 4, 16, 8);
}

static void
sifm_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    sifm_setup(n, sifm_image(n, 5), 16u << 16 | 16, 18, 20, 12, 10);
    nvc_m(n, OBJ, 0x40C, 0);
    sifm_ref(t, p, 18, 20, 12, 10, 5);
}

static void
sifm_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x40C, 0);
    sifm_ref(t, p, 2, 4, 16, 8, 0);
}

/* 60h (64h from NV5 on, with its conversion at 3E0h): R5G6B5 palettes (3E8h = 1) in VRAM. A: 8-bit indices
   (3ECh = 0) into its palette at 3F0h, a 16 x 6 image at (3, 4), the first three rows; B: 4-bit indices into
   another palette, a 16 x 4 image; A: the last three rows. B's index bytes hold the same index in both nibbles, so
   the nibble order does not matter. */
static u32 iifc_class;
static u16 iifc_palette[2][256];

static void
iifc_header(nvc *n, u32 lut, u32 index_format, int x, int y, int w, int h)
{
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    if (iifc_class == 0x64)
        nvc_m(n, OBJ, 0x3E0, 1);
    nvc_m(n, OBJ, 0x3E8, 1);
    nvc_m(n, OBJ, 0x3EC, index_format);
    nvc_m(n, OBJ, 0x3F0, lut);
    nvc_m(n, OBJ, 0x3F4, (u32) y << 16 | (u32) x);
    nvc_m(n, OBJ, 0x3F8, (u32) h << 16 | (u32) w);
    nvc_m(n, OBJ, 0x3FC, (u32) h << 16 | (u32) w);
}

static u32
iifc_lut(nvc *n, unsigned which)
{
    u32 lut, i;
    for (i = 0; i < 256; i++)
        iifc_palette[which][i] = (u16) (((i * 0x1F3u) ^ (which ? 0xFFFFu : 0)) & 0xFFFFu);
    lut = nvc_vram_alloc(n, sizeof(iifc_palette[which]), 256);
    nvc_vram_write(n, lut, iifc_palette[which], sizeof(iifc_palette[which]));
    return lut;
}

/* Rows [y0, y1) of A's 16-wide 8-bit image at (3, 4). */
static void
iifc_a_rows(nvc *n, nvc_target *t, const nvc_pipe *p, int y0, int y1)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < 16; x += 4) {
            u32 word = 0, k;
            for (k = 0; k < 4; k++) {
                u32 index = ((u32) (x + (int) k) * 37 + (u32) y * 101) & 0xFF;
                word |= index << (8 * k);
                nvc_ref_plot(t, p, 3 + x + (int) k, 4 + y, nvc_color_argb(NVC_K_R5G6B5, iifc_palette[0][index]));
            }
            nvc_m(n, OBJ, 0x400 + 4 * (u32) ((y * 16 + x) / 4), word);
        }
}

static void
iifc_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    iifc_header(n, iifc_lut(n, 0), 0, 3, 4, 16, 6);
    iifc_a_rows(n, t, p, 0, 3);
}

static void
iifc_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    int x, y;
    iifc_header(n, iifc_lut(n, 1), 1, 8, 22, 16, 4);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 16; x += 8) {
            u32 word = 0, k;
            for (k = 0; k < 8; k++) {
                u32 index = ((u32) (x + (int) k) / 2 + (u32) y * 3) & 0xF;
                word |= (index * 0x11u) << (8 * (k / 2));
                nvc_ref_plot(t, p, 8 + x + (int) k, 22 + y, nvc_color_argb(NVC_K_R5G6B5, iifc_palette[1][index]));
            }
            nvc_m(n, OBJ, 0x400 + 4 * (u32) ((y * 16 + x) / 8), word);
        }
}

static void
iifc_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    iifc_a_rows(n, t, p, 3, 6);
}

/* 5Dh: A draws a triangle, then begins a mesh with TRIANGLE's first vertex (310h); B draws a triangle; A sends two
   mesh vertices (400h), which draw one triangle once the third is in. Had A's mesh taken B's vertices as in, its
   second vertex would draw with the first triangle's third. */
static const int mesh_first[6] = { 2, 2, 8, 2, 2, 8 };
static const int mesh_a[6]     = { 10, 12, 28, 12, 14, 18 };
static const int mesh_b[6]     = { 18, 22, 30, 22, 18, 30 };

static void
mesh_point(nvc *n, u32 method, const int *xy, unsigned i)
{
    nvc_m(n, OBJ, method, (u32) xy[2 * i + 1] << 16 | (u32) xy[2 * i]);
}

static void
mesh_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    unsigned i;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x0000FF00u);
    for (i = 0; i < 3; i++)
        mesh_point(n, 0x310 + 4 * i, mesh_first, i);
    nvc_ref_triangle(t, p, mesh_first, 0xFF00FF00u);
    mesh_point(n, 0x310, mesh_a, 0);
}

static void
mesh_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    unsigned i;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x000000FFu);
    for (i = 0; i < 3; i++)
        mesh_point(n, 0x310 + 4 * i, mesh_b, i);
    nvc_ref_triangle(t, p, mesh_b, 0xFF0000FFu);
}

static void
mesh_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    mesh_point(n, 0x400, mesh_a, 1);
    mesh_point(n, 0x404, mesh_a, 2);
    nvc_ref_triangle(t, p, mesh_a, 0xFF00FF00u);
}

static const split_case splits[] = {
    { "5E-chan-split-color",    0x5E, 0,    0x198, 0,     rect_a_begin,  rect_b_draw,  rect_a_end  },
    { "5C-chan-split-polyline", 0x5C, 0,    0x198, 0,     line_a_begin,  line_b_draw,  line_a_end  },
    { "61-chan-split-ifc-rows", 0x61, 0,    0x19C, 0,     ifc_a_begin,   ifc_b_draw,   ifc_a_end   },
    { "4A-chan-split-color1a",  0x4A, 0,    0x198, 0,     gdi_a_begin,   gdi_b_draw,   gdi_a_end   },
    { "4A-chan-split-bitmap-c", 0x4A, 0,    0x198, 0,     gdi_c_a_begin, gdi_c_b_draw, gdi_c_a_end },
    { "4A-chan-split-bitmap-e", 0x4A, 0,    0x198, 0,     gdi_e_a_begin, gdi_e_b_draw, gdi_e_a_end },
    { "5F-chan-split-points",   0x5F, 0,    0x19C, 0,     blit_a_begin,  blit_b_draw,  blit_a_end  },
    { "66-chan-split-sifc",     0x66, 0x76, 0x198, 0,     sifc_a_begin,  sifc_b_draw,  sifc_a_end  },
    { "77-chan-split-sifm",     0x77, 0,    0x198, 0x304, sifm_a_begin,  sifm_b_draw,  sifm_a_end  },
    { "64-chan-split-palette",  0x64, 0x60, 0x1A0, 0x3E4, iifc_a_begin,  iifc_b_draw,  iifc_a_end  },
    { "5D-chan-split-mesh",     0x5D, 0,    0x198, 0,     mesh_a_begin,  mesh_b_draw,  mesh_a_end  },
};

/* PFIFO takes a channel's commands in order and moves to another pending channel once the one in CACHE1 has none
   left. So with A synced last (A holds CACHE1), A's first part is taken before B's drawing even with both kicked:
   B's methods then reach PGRAPH with A's context loaded, and the RM switches contexts both ways. */
static void
split(nvc *n, const split_case *s)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               cls;
    nvc_case_begin(n, "%s", s->id);
    nvc_kick(n); /* the trace mark goes ahead of B's methods */
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (nvc_channel(n, 1)) {
        skip(n, "no second channel");
        return;
    }
    cls        = split_class(n, s);
    sifc_class = iifc_class = cls;
    if (!draw_object(n, s, cls, &t)) {
        skip(n, "class refused in channel B");
        return;
    }
    nvc_sync(n, OBJ, "B set-up");
    nvc_channel(n, 0);
    if (!draw_object(n, s, cls, &t)) {
        skip(n, "class refused in channel A");
        return;
    }
    nvc_sync(n, OBJ, "A set-up");
    s->a_begin(n, &t, &p);
    nvc_kick(n);
    nvc_channel(n, 1);
    s->b_draw(n, &t, &p);
    nvc_sync(n, OBJ, "B draws");
    nvc_channel(n, 0);
    s->a_end(n, &t, &p);
    nvc_sync(n, OBJ, "A ends");
    nvc_case_end(n, &t);
}

/* ---- C26: the logic op and a fresh channel ---- */

/* Channel B turns the logic op on with 96h (D40h = 1, D44h = 1506h XOR, as glLogicOp(GL_XOR) does) and is freed.
   Channel A then uses PGRAPH, so the RM saves B's context and loads A's. A fresh channel draws with 56h, which has
   no logic op method: its saved context was cleared when its first Celsius object was made, so the RM loads the
   logic op off and the triangle is plain green. Without channel A's turn, PGRAPH would still hold B's live state
   for a fresh channel of the same ID; that order is not tested. */
static void
fresh_logic_op(nvc *n)
{
    static nvc_target t;
    u32               h;
    nvc_case_begin(n, "56-chan-fresh-after-96-xor");
    nvc_kick(n);
    if (nvc_channel(n, 1)) {
        skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, 0x96, CHAN_INDEX);
    if (!h) {
        skip(n, "class 96h refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0xD40, 1);
    nvc_m(n, OBJ, 0xD44, 0x1506);
    nvc_sync(n, OBJ, "B logic op XOR");
    nvc_channel(n, 0);
    nvc_channel_close(n, 1);
    nvc_sync(n, CLIP, "A takes PGRAPH");
    if (nvc_channel(n, 1)) {
        skip(n, "no fresh channel");
        return;
    }
    if (nvc_celsius_flat(n, 0x56, &t)) {
        skip(n, "class 56h refused");
        return;
    }
    nvc_channel(n, 0);
    nvc_case_end(n, &t);
}

/* ---- F1: freeing a client while its channel's commands wait for CACHE1 ---- */

static double
as_double(u64 v)
{
    return (double) (u32) (v >> 32) * 4294967296.0 + (double) (u32) v;
}

/* Channel B queues NOPs on its clip object, as much as its push buffer takes without waiting, while channel A holds
   CACHE1; the kick is still on the bus when the client is freed. RmFreeClient then idles B: from 29.57 on the RM
   switches CACHE1 to B by hand and waits for DMA_CTL bit 31 with the pusher off. On the chip the bit comes back at
   once (the driver's loop expects it); a free that takes a second or more is STUCK. The guest clock times it; the
   time stamp counter, which runs on where the RM holds the CPU with interrupts off, is logged with it and scaled by
   the guest clock since the suite began. The case frees the client, so it ends the run. */
static void
free_client_pending(nvc *n)
{
    struct nvc_push *b;
    u32              clip, room, i, get, put, status, ms0, ms1, took = 0, ticks;
    u64              c0, c1;
    nvc_case_begin(n, "fifo-chan-free-client-pending");
    nvc_kick(n);
    if (!n->rm->release || nvc_channel(n, 1)) {
        skip(n, "no second channel");
        return;
    }
    clip = nvc_object_get(n, 0x19, 0);
    if (!clip) {
        skip(n, "clip refused in channel B");
        return;
    }
    nvc_use(n, CLIP, clip);
    nvc_sync(n, CLIP, "B ready");
    nvc_channel(n, 0);
    nvc_sync(n, CLIP, "A holds CACHE1");
    nvc_channel(n, 1);
    b = n->push;
    if (n->case_lost || n->dead || !b || b->cur + 64 >= b->words / 2) {
        skip(n, "channel B lost or its push buffer full");
        return;
    }
    room = b->words / 2 - b->cur - 64;
    for (i = 0; i + 2 <= room; i += 2)
        nvc_m(n, CLIP, 0x100, 0);
    ms0 = plat_ms();
    c0  = nvc_cycles();
    nvc_kick(n);
    get    = b->control[0x44 / 4];
    put    = b->cur * 4;
    status = nvc_release(n);
    c1     = nvc_cycles();
    ms1    = plat_ms();
    ticks  = ms0 - clock_ms;
    nvc_log(n, "  channel B GET %08X PUT %08X at the free (%u NOPs queued)", get, put, room / 2);
    nvc_log(n, "  free client: RM status %08X", status);
    nvc_log(n, "  the free took %u ms by the guest clock and %u thousand time stamp counter cycles", ms1 - ms0,
            (u32) (s32) (as_double(c1 - c0) / 1000.0));
    /* The counter's rate comes from the guest clock since the suite began; too short a span gives none. */
    if (ticks >= 200) {
        took = (u32) (s32) (as_double(c1 - c0) * (double) ticks / as_double(c0 - clock_cycles));
        nvc_log(n, "  that is %u ms at the counter's rate over the %u ms before it", took, ticks);
    }
    if (get == put) {
        nvc_case_skip(n, "precondition not met: channel B's commands were taken before the free");
        return;
    }
    if (took >= 1000 || ms1 - ms0 >= 1000)
        n->case_methods = -1;
    nvc_case_end(n, 0);
}

/* ---- the DVD subpicture across a switch ---- */

/* 38h, as NVIDIA's drivers draw on every chip: A sends every method but OVERLAY_POINT (33Ch), B draws a picture of its
   own, then A's OVERLAY_POINT draws A's. PGRAPH keeps the values in context words the RM saves (envytools'
   Dvd::mthds: the vertex RAM, MISC24, MISC32, surface 4, DMA_PITCH, DVD_FORMAT and DMA_OFFSET; see
   nvidia-nv15-2d.md). 4x4 YUY2 images of one pair word each, steps 1.0, the overlay TRANSPARENT (3), into the target's
   pairs 0-1 (A) and 4-5 (B), one 32-bit word a pair. */
static void
dvd_methods(nvc *n, const nvc_target *t, u32 in, u32 x)
{
    u32 m[15];
    nvc_m(n, OBJ, 0x184, n->vram.handle);
    nvc_m(n, OBJ, 0x188, n->vram.handle);
    nvc_m(n, OBJ, 0x18C, n->vram.handle);
    m[0]  = x;
    m[1]  = 4u << 16 | 4;
    m[2]  = 1u << 16 | t->pitch;
    m[3]  = t->offset;
    m[4]  = 0x100000;
    m[5]  = 0x100000;
    m[6]  = 4u << 16 | 4;
    m[7]  = 1u << 16 | 64;
    m[8]  = in;
    m[9]  = 0;
    m[10] = 0x100000;
    m[11] = 0x100000;
    m[12] = 4u << 16 | 4;
    m[13] = 3u << 16 | 64;
    m[14] = in;
    nvc_mv(n, OBJ, 0x300, m, 15);
}

/* A 4x4 picture of `word` at 64-byte pitch, and its reference at pairs `pair` and `pair` + 1. */
static u32
dvd_picture(nvc *n, nvc_target *t, u32 word, int pair)
{
    u32 in = nvc_vram_alloc(n, 64 * 4, 256), x, y;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 16; x++)
            nvc_vram_write(n, in + y * 64 + 4 * x, &word, 4);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 2; x++)
            nvc_ref_raw(t, pair + (int) x, (int) y, word);
    return in;
}

static void
dvd_split(nvc *n)
{
    static nvc_target t;
    u32               h, in_a, in_b;
    nvc_case_begin(n, "38-chan-split-dvd");
    nvc_kick(n);
    nvc_target_init(n, &t, NVC_S_Y32, 8, 4, 0x80108010u);
    in_a = dvd_picture(n, &t, 0xF051A551u, 0);
    in_b = dvd_picture(n, &t, 0x80408040u, 4);
    if (nvc_channel(n, 1)) {
        skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, 0x38, CHAN_INDEX);
    if (!h) {
        skip(n, "class refused in channel B");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_sync(n, OBJ, "B set-up");
    nvc_channel(n, 0);
    h = nvc_object_get(n, 0x38, CHAN_INDEX);
    if (!h) {
        skip(n, "class refused in channel A");
        return;
    }
    nvc_use(n, OBJ, h);
    dvd_methods(n, &t, in_a, 0);
    nvc_kick(n);
    nvc_channel(n, 1);
    dvd_methods(n, &t, in_b, 8);
    nvc_m(n, OBJ, 0x33C, 0);
    nvc_sync(n, OBJ, "B draws");
    nvc_channel(n, 0);
    nvc_m(n, OBJ, 0x33C, 0);
    nvc_sync(n, OBJ, "A ends");
    nvc_case_end(n, &t);
}

static void
s_dvd_chan(nvc *n, int phase)
{
    if (n->chip >= 4 && phase == 0)
        dvd_split(n);
}

/* ---- suite ---- */

static void
s_chan(nvc *n, int phase)
{
    unsigned i;
    if (n->chip < 4)
        return;
    if (phase == 0) {
        clock_cycles = nvc_cycles();
        clock_ms     = plat_ms();
        for (i = 0; i < sizeof(splits) / sizeof(splits[0]); i++)
            split(n, &splits[i]);
        return;
    }
    /* Class 96h is NV15's. A program that turns the logic op on and ends is something drivers allow, but no traced
       driver frees a channel and then draws with 56h on NV15: phase 1. */
    if (n->chip >= 0x15)
        fresh_logic_op(n);
    free_client_pending(n);
}

const nvc_suite nvc_suites_chan[] = {
    { "chan",     s_chan     },
    { "dvd-chan", s_dvd_chan },
    { 0,          0          }
};
