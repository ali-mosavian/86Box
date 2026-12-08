/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Two-channel cases: two DMA channels of one client take turns on PGRAPH and PFIFO, as the display driver and an
   OpenGL program do. They check what the chip and NVIDIA's RM keep apart per channel, and what the RM does when a
   channel or the client goes. The second channel comes from the front end (nvc_channel); the core keeps each
   channel's objects apart.

   Driver facts the cases follow (XP 29.57 nv4_mini, NVIDIA's own names):
   - nvHalGrUnloadChannelContext_NV04 / nvHalGrLoadChannelContext_NV04 save and load the 2D state of a channel at
     every PGRAPH context switch: the colour registers, vertex RAM (400400h-4004FCh), the XY logic of image
     transfers and the rest of 322 words. A drawing begun in one channel finishes right after another channel drew.
   - nvHalGrInitCelsius_NV10 clears a channel's saved Celsius context when the channel's first Celsius object is
     made (5.32 and 71.86 do the same); nvHalGrLoadHW loads it at the next context switch. A fresh channel starts
     with the logic op off whatever an earlier channel left.
   - RmFreeClient idles every channel of the client (RmIdleClient). nvHalFifoIdleChannel_NV04/_NV10 switch CACHE1
     to a channel by hand when it is a DMA channel with work pending that is not in CACHE1;
     nvHalFifoContextSwitch_NV04/_NV10 then clear CACHE1_DMA_CTL (3230h) bit 31 and wait for the chip to set it
     with the pusher off. 29.57 polls for good; 71.84, 71.86, 71.89 and 72.14 give up after 200,000 polls paced
     by PTIMER (45.23's code has a bound too); 3.68, 5.32 and 6.50 have no such wait.
   Method numbers: doc/hardware/nvidia-nv15-2d.md (5Ch, 5Eh, 61h, 4Ah) and nvidia-nv15-celsius.md (56h, 96h);
   context switching: nvidia-nv15-pgraph.md. */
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
static void skip(nvc *n, const char *why)
{
    nvc_channel(n, 0);
    nvc_case_skip(n, why);
}

/* The drawing object of `cls` in the selected channel on a 2D surface pair over `t`, with SRCCOPY (3). The
   class's surface method is `surf`. 0 when the RM refuses a class. */
static u32 draw_object(nvc *n, u32 cls, u32 surf, const nvc_target *t)
{
    u32 h;
    if (nvc_surf2d(n, SURF, t->fmt, t->pitch, t->offset, t->offset))
        return 0;
    h = nvc_object_get(n, cls, CHAN_INDEX);
    if (!h)
        return 0;
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, surf, nvc_object_get(n, nvc_surf2d_class(n), 0));
    nvc_m(n, OBJ, 0x2FC, 3);
    return h;
}

/* ---- D13: a 2D drawing split by another channel's drawing ---- */

/* Channel A begins a drawing, channel B draws one of its own, channel A finishes. Each step writes its methods and
   its part of the reference. B sets the same state as A except the piece under test. */
typedef struct split_case {
    const char *id;
    u32         cls, surf;
    void      (*a_begin)(nvc *n, nvc_target *t, const nvc_pipe *p);
    void      (*b_draw)(nvc *n, nvc_target *t, const nvc_pipe *p);
    void      (*a_end)(nvc *n, nvc_target *t, const nvc_pipe *p);
} split_case;

/* 5Eh: COLOR (304h) in A, B's rectangle in its own colour, then A's POINT and SIZE. The colour is SOURCE_COLOR
   (40050Ch), which the RM saves per channel. */
static void rect_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) t;
    (void) p;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x00FF0000u);
}

static void rect_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 0x000000FFu);
    nvc_m(n, OBJ, 0x400, 18u << 16 | 18);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 10);
    nvc_ref_rect(t, p, 18, 18, 10, 10, 0xFF0000FFu);
}

static void rect_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 14);
    nvc_ref_rect(t, p, 2, 3, 14, 10, 0xFFFF0000u);
}

/* 5Ch: a LIN pair in A, B's line in the same colour, then A's POLYLIN vertex, which continues from A's last vertex
   (vertex RAM, saved per channel). */
#define LINE_COLOR 0x00FF00FFu

static void line_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, LINE_COLOR);
    nvc_m(n, OBJ, 0x400, 3u << 16 | 2);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 21);
    nvc_ref_line(t, p, 2, 3, 21, 10, 0xFF000000u | LINE_COLOR);
}

static void line_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, LINE_COLOR);
    nvc_m(n, OBJ, 0x400, 16u << 16 | 25);
    nvc_m(n, OBJ, 0x404, 28u << 16 | 30);
    nvc_ref_line(t, p, 25, 16, 30, 28, 0xFF000000u | LINE_COLOR);
}

static void line_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x500, 29u << 16 | 3);
    nvc_ref_line(t, p, 21, 10, 3, 29, 0xFF000000u | LINE_COLOR);
}

/* 61h: A's image header and its first three rows, B's whole image, then A's last three rows. Where the next word
   lands is the XY logic (400514h-400520h), saved per channel. X8R8G8B8 (format 5), one pixel a word. */
static const u32 ifc_colors[8] = { 0xFF000000u, 0xFFFFFFFFu, 0xFFFF0000u, 0xFF00FF00u,
                                   0xFF0000FFu, 0xFFFFFF00u, 0xFF00FFFFu, 0xFFFF00FFu };

static u32 ifc_pixel(int x, int y, int seed)
{
    return ifc_colors[(x + 3 * y + seed) & 7];
}

/* Rows [y0, y1) of a w-wide image at (dx, dy), data words from method 400h + 4 * y0 * w on. */
static void ifc_rows(nvc *n, nvc_target *t, const nvc_pipe *p, int dx, int dy, int w, int y0, int y1, int seed)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            nvc_m(n, OBJ, 0x400 + 4 * (u32) (y * w + x), ifc_pixel(x, y, seed) & 0x00FFFFFFu);
            nvc_ref_plot(t, p, dx + x, dy + y, ifc_pixel(x, y, seed));
        }
}

static void ifc_header(nvc *n, int dx, int dy, int w, int h)
{
    nvc_m(n, OBJ, 0x300, 5);
    nvc_m(n, OBJ, 0x304, (u32) dy << 16 | (u32) dx);
    nvc_m(n, OBJ, 0x308, (u32) h << 16 | (u32) w);
    nvc_m(n, OBJ, 0x30C, (u32) h << 16 | (u32) w);
}

static void ifc_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_header(n, 3, 4, 8, 6);
    ifc_rows(n, t, p, 3, 4, 8, 0, 3, 0);
}

static void ifc_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_header(n, 20, 22, 6, 4);
    ifc_rows(n, t, p, 20, 22, 6, 0, 4, 5);
}

static void ifc_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    ifc_rows(n, t, p, 3, 4, 8, 3, 6, 0);
}

/* 4Ah: COLOR1_A (3FCh) in A, B's group A rectangle in its own colour, then A's rectangle. Point and size words
   hold Y and H in the low half. */
static void gdi_a_begin(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    (void) t;
    (void) p;
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2);
    nvc_m(n, OBJ, 0x3FC, 0x00FF0000u);
}

static void gdi_b_draw(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x300, 3);
    nvc_m(n, OBJ, 0x304, 2);
    nvc_m(n, OBJ, 0x3FC, 0x000000FFu);
    nvc_m(n, OBJ, 0x400, 18u << 16 | 18);
    nvc_m(n, OBJ, 0x404, 10u << 16 | 10);
    nvc_ref_rect(t, p, 18, 18, 10, 10, 0xFF0000FFu);
}

static void gdi_a_end(nvc *n, nvc_target *t, const nvc_pipe *p)
{
    nvc_m(n, OBJ, 0x400, 2u << 16 | 3);
    nvc_m(n, OBJ, 0x404, 14u << 16 | 10);
    nvc_ref_rect(t, p, 2, 3, 14, 10, 0xFFFF0000u);
}

static const split_case splits[] = {
    { "5E-chan-split-color", 0x5E, 0x198, rect_a_begin, rect_b_draw, rect_a_end },
    { "5C-chan-split-polyline", 0x5C, 0x198, line_a_begin, line_b_draw, line_a_end },
    { "61-chan-split-ifc-rows", 0x61, 0x19C, ifc_a_begin, ifc_b_draw, ifc_a_end },
    { "4A-chan-split-color1a", 0x4A, 0x198, gdi_a_begin, gdi_b_draw, gdi_a_end },
};

/* PFIFO takes a channel's commands in order and moves to another pending channel once the one in CACHE1 has none
   left. So with A synced last (A holds CACHE1), A's first part is taken before B's drawing even with both kicked:
   B's methods then reach PGRAPH with A's context loaded, and the RM switches contexts both ways. */
static void split(nvc *n, const split_case *s)
{
    static nvc_target t;
    nvc_pipe          p;
    nvc_case_begin(n, "%s", s->id);
    nvc_kick(n); /* the trace mark goes ahead of B's methods */
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (nvc_channel(n, 1)) {
        skip(n, "no second channel");
        return;
    }
    if (!draw_object(n, s->cls, s->surf, &t)) {
        skip(n, "class refused in channel B");
        return;
    }
    nvc_sync(n, OBJ, "B set-up");
    nvc_channel(n, 0);
    if (!draw_object(n, s->cls, s->surf, &t)) {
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
static void fresh_logic_op(nvc *n)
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

static double as_double(u64 v)
{
    return (double) (u32) (v >> 32) * 4294967296.0 + (double) (u32) v;
}

/* Channel B queues NOPs on its clip object, as much as its push buffer takes without waiting, while channel A holds
   CACHE1; the kick is still on the bus when the client is freed. RmFreeClient then idles B: from 29.57 on the RM
   switches CACHE1 to B by hand and waits for DMA_CTL bit 31 with the pusher off. On the chip the bit comes back at
   once (the driver's loop expects it); a free that takes a second or more is STUCK. The guest clock times it; the
   time stamp counter, which runs on where the RM holds the CPU with interrupts off, is logged with it and scaled by
   the guest clock since the suite began. The case frees the client, so it ends the run. */
static void free_client_pending(nvc *n)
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

/* ---- suite ---- */

static void s_chan(nvc *n, int phase)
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
    { "chan", s_chan },
    { 0, 0 }
};
