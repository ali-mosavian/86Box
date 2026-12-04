/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Mach64 draw engine, the overlay and the 3D Rage
 *          II+'s engine timing.
 *
 *          The engine is included as C, for its private functions. The
 *          FIFO thread runs on the test's own thread, and a 1 GHz CPU
 *          clock makes a time stamp tick a nanosecond.
 *
 * Authors: Avastrap2, <https://github.com/Avastrap2>
 *
 *          Copyright 2026 Avastrap2.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../src/video/ati/vid_ati_mach64_2d.c"
#include "../../../src/video/ati/vid_ati_mach64_fifo.c"
#include "../../../src/video/ati/vid_ati_mach64_timing.c"
#include "../../../src/video/ati/vid_ati_mach64_overlay.c"
#include "../../../src/video/ati/vid_ati_mach64_cursor.c"
#include "vid_ati_mach64_y2r_reference.h"

#define VRAM_SIZE (4 << 20)

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

monitor_t   monitors[MONITORS_NUM];
int         monitor_index_global;
cpu_state_t cpu_state;
uint64_t    tsc;
double      cpuclock      = 1000000000.0;
int         cpu_pci_speed = 33333333;
int         cpu_use_dynarec;

static int       failures;
static mach64_t *fifo_owner;
static int       fifo_waits;

void
update_tsc(void)
{
}

void
thread_set_event(event_t *event)
{
    (void) event;
}

void
thread_reset_event(event_t *event)
{
    (void) event;
}

/* The FIFO thread's loop runs once: its second wait ends it. */
int
thread_wait_event(event_t *event, int timeout)
{
    (void) event;
    (void) timeout;

    if (fifo_owner && (++fifo_waits > 1))
        fifo_owner->thread_run = 0;
    return 0;
}

int
thread_wait_mutex(mutex_t *mutex)
{
    (void) mutex;
    return 1;
}

int
thread_release_mutex(mutex_t *mutex)
{
    (void) mutex;
    return 1;
}

/* No thread draws here: gfx3d draws on the thread that calls it. */
thread_t *
thread_create_named(void (*thread_func)(void *param), void *param, const char *name)
{
    (void) thread_func;
    (void) param;
    (void) name;
    return NULL;
}

int
thread_wait(thread_t *thread)
{
    (void) thread;
    return 0;
}

event_t *
thread_create_event(void)
{
    return calloc(1, 1);
}

void
thread_destroy_event(event_t *event)
{
    free(event);
}

mutex_t *
thread_create_mutex(void)
{
    return calloc(1, 1);
}

void
thread_close_mutex(mutex_t *mutex)
{
    free(mutex);
}

void
fatal(const char *fmt, ...)
{
    (void) fmt;
    abort();
}

/* Nor AGP memory, which the 3D engine's textures alone read. */
uint8_t *ram;

const uint8_t *
agpgart_bus_ptr(uint32_t addr, uint32_t len)
{
    (void) addr;
    (void) len;
    return NULL;
}

void
dma_bm_read(uint32_t addr, uint8_t *dst, uint32_t len, int transfer_size)
{
    (void) addr;
    (void) transfer_size;
    memset(dst, 0, len);
}

uint64_t
plat_timer_read(void)
{
    return 0;
}

void
pclog(const char *format, ...)
{
    (void) format;
}

/* No 3D engine: every register belongs to the draw engine. */
int
mach64_3d_write(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    (void) mach64;
    (void) addr;
    (void) val;
    (void) type;
    return 0;
}

/* This suite isolates the legacy 2D/FIFO path. Bus-master transfers and
   Pro setup are covered by the bus-master and 3D suites. */
int
mach64_3d_setup_write(mach64_t *mach64, int reg, uint32_t val)
{
    (void) mach64;
    (void) reg;
    (void) val;
    return 0;
}

int
mach64_ragepro_gui_write(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type)
{
    (void) mach64;
    (void) addr;
    (void) val;
    (void) type;
    return 0;
}

static mach64_t *
card_create(void)
{
    mach64_t *mach64 = calloc(1, sizeof(mach64_t));

    if (mach64) {
        mach64->svga.vram        = calloc(1, VRAM_SIZE);
        mach64->svga.changedvram = calloc(VRAM_SIZE >> 12, 1);
        mach64->svga.monitor     = calloc(1, sizeof(monitor_t));
    }
    if (!mach64 || !mach64->svga.vram || !mach64->svga.changedvram || !mach64->svga.monitor) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    mach64->svga.priv = mach64;
    mach64->vram_size = VRAM_SIZE >> 20;
    mach64->vram_mask = VRAM_SIZE - 1;
    mach64->chip      = &rage2p_chip;
    mach64->gfx3d     = mach64_gfx3d_init(mach64); /* the 2D engine draws through it */
    mach64_2d_init(mach64);
    return mach64;
}

static void
card_close(mach64_t *mach64)
{
    mach64_2d_close(mach64);
    mach64_gfx3d_close(mach64->gfx3d);
    mach64_timing_close(mach64->timing);
    free(mach64->svga.monitor);
    free(mach64->svga.changedvram);
    free(mach64->svga.vram);
    free(mach64);
}

static void
write_reg(mach64_t *mach64, uint32_t addr, uint32_t val)
{
    mach64_queue(mach64, addr, val, FIFO_WRITE_DWORD);
}

/* Runs what is queued, as the FIFO thread does. */
static void
fifo_run(mach64_t *mach64)
{
    fifo_owner         = mach64;
    fifo_waits         = 0;
    mach64->thread_run = 1;
    mach64_fifo_thread(mach64);
    fifo_owner = NULL;
}

static uint32_t
vram_read(const mach64_t *mach64, int bpp, uint32_t addr)
{
    uint32_t val = 0;

    for (int i = 0; i < (bpp >> 3); i++)
        val |= (uint32_t) mach64->svga.vram[(addr + i) & mach64->vram_mask] << (i << 3);
    return val;
}

static void
vram_write(mach64_t *mach64, int bpp, uint32_t addr, uint32_t val)
{
    for (int i = 0; i < (bpp >> 3); i++)
        mach64->svga.vram[(addr + i) & mach64->vram_mask] = val >> (i << 3);
}

/*
 * Color compare: a write is inhibited where the compare is true. Each case
 * is a transparent blit as the Rage II+ DirectDraw driver writes it, from a
 * 128-pixel pitch to the screen: 128x128 pixels to (100, 100) at 640x480,
 * and at 16 bpp 64x64 pixels to (728, 8) at 800x600. The blit has two
 * regions, the left and right halves or the center and the rest.
 */
typedef struct key_case_t {
    const char *name;
    int         bpp;
    int         halves;
    uint32_t    cmp_cntl; /* CLR_CMP_CNTL */
    uint32_t    cmp_msk;  /* CLR_CMP_MSK */
    uint32_t    cmp_clr;  /* CLR_CMP_CLR */
    uint32_t    src[2];   /* in each region */
    uint32_t    dst[2];
    uint32_t    result[2]; /* the destination afterwards */
    const mach64_chip_t *chip; /* the Rage II+ when NULL */
} key_case_t;

static const key_case_t key_cases[] = {
    { "source equal",                  32, 0, 0x01000005, 0xffffffff, 0x00ff00ff, { 0x0000ff00, 0x00ff00ff }, { 0x000000ff, 0x000000ff }, { 0x0000ff00, 0x000000ff } },
    { "source equal, 8 bpp",           8,  0, 0x01000005, 0xffffffff, 0x05,       { 0x02, 0x05 },             { 0x04, 0x04 },             { 0x02, 0x04 }             },
    { "destination not equal, 8 bpp",  8,  0, 0x00000004, 0xffffffff, 0x00,       { 0x01, 0x01 },             { 0x00, 0x04 },             { 0x01, 0x04 }             },
    { "source equal, 16 bpp",          16, 0, 0x01000005, 0xffffffff, 0x7c1f,     { 0x03e0, 0x7c1f },         { 0x001f, 0x001f },         { 0x03e0, 0x001f }         },
    { "destination not equal, 16 bpp", 16, 0, 0x00000004, 0xffffffff, 0x03e0,     { 0x7c00, 0x7c00 },         { 0x03e0, 0x001f },         { 0x7c00, 0x001f }         },
    { "source not equal, masked",      32, 1, 0x01000004, 0x00ffffff, 0x000000ff, { 0xa50000ff, 0x00ff0000 }, { 0x000000ff, 0x000000ff }, { 0xa50000ff, 0x000000ff } },
    { "false",                         32, 1, 0x00000000, 0xffffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0x000000ff, 0x00ff0000 }, { 0x0000ff00, 0x0000ff00 } },
    { "true",                          32, 1, 0x00000001, 0xffffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0x000000ff, 0x00ff0000 }, { 0x000000ff, 0x00ff0000 } },
    { "destination equal",             32, 1, 0x00000005, 0xffffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0x000000ff, 0x00ff0000 }, { 0x000000ff, 0x0000ff00 } },
    { "destination not equal, masked", 32, 1, 0x00000004, 0x00ffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0xa50000ff, 0x00ff0000 }, { 0x0000ff00, 0x00ff0000 } },
    /* CLR_CMP_SRC is 2 bits from the 3D Rage on (RRG-G02700 4-100): 2 keys
       on the texel or scaler source, which a 2D pixel lacks, and 3 is
       reserved. The VT has bit 24 alone. */
    { "texel source",                  32, 1, 0x02000005, 0xffffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0x000000ff, 0x00ff0000 }, { 0x0000ff00, 0x0000ff00 } },
    { "reserved source",               32, 1, 0x03000005, 0xffffffff, 0x000000ff, { 0x000000ff, 0x0000ff00 }, { 0x00ff0000, 0x00ff0000 }, { 0x000000ff, 0x0000ff00 } },
    { "VT: bit 25 is not the source",  32, 1, 0x02000005, 0xffffffff, 0x000000ff, { 0x0000ff00, 0x0000ff00 }, { 0x000000ff, 0x00ff0000 }, { 0x000000ff, 0x0000ff00 }, &mach64vt_chip }
};

typedef struct key_blit_t {
    int      size;
    int      screen_w;
    int      screen_h;
    int      x;
    int      y;
    uint32_t src; /* bytes */
} key_blit_t;

static const key_blit_t key_blit_640 = { 128, 640, 480, 100, 100, 0x12f200 };
static const key_blit_t key_blit_800 = { 64, 800, 600, 728, 8, 0x0ec540 };

static int
key_region(const key_case_t *c, int size, int x, int y)
{
    if (c->halves)
        return x >= (size / 2);
    return (x < (size / 4)) || (x >= (size * 3 / 4)) || (y < (size / 4)) || (y >= (size * 3 / 4));
}

static void
key_blit(mach64_t *mach64, const key_case_t *c, const key_blit_t *b)
{
    uint32_t pix_width = (c->bpp == 8) ? 0x00020202 : ((c->bpp == 16) ? 0x30030303 : 0x60060606);

    write_reg(mach64, 0x130, (c->bpp == 16) ? 0 : 3);           /* DST_CNTL */
    write_reg(mach64, 0x2c8, 0xffffffff);                       /* DP_WRITE_MASK */
    write_reg(mach64, 0x2d0, pix_width);                        /* DP_PIX_WIDTH */
    write_reg(mach64, 0x2a8, (b->screen_w - 1) << 16);          /* SC_LEFT_RIGHT */
    write_reg(mach64, 0x2b4, (b->screen_h - 1) << 16);          /* SC_TOP_BOTTOM */
    write_reg(mach64, 0x180, ((128 / 8) << 22) | (b->src / 8)); /* SRC_OFF_PITCH */
    write_reg(mach64, 0x100, (b->screen_w / 8) << 22);          /* DST_OFF_PITCH */
    write_reg(mach64, 0x198, (b->size << 16) | b->size);        /* SRC_HEIGHT1_WIDTH1 */
    write_reg(mach64, 0x2d8, 0x00000300);                       /* DP_SRC: the blit source */
    write_reg(mach64, 0x2d4, 0x00070003);                       /* DP_MIX: S, else D */
    write_reg(mach64, 0x308, c->cmp_cntl);
    write_reg(mach64, 0x304, c->cmp_msk);
    write_reg(mach64, 0x300, c->cmp_clr);
    if (c->bpp == 16)
        write_reg(mach64, 0x330, 0x00000003);            /* GUI_TRAJ_CNTL */
    write_reg(mach64, 0x18c, 0x00000000);                /* SRC_Y_X */
    write_reg(mach64, 0x10c, (b->x << 16) | b->y);       /* DST_Y_X */
    write_reg(mach64, 0x118, (b->size << 16) | b->size); /* DST_HEIGHT_WIDTH */
    fifo_run(mach64);
}

static void
key_tests(void)
{
    for (size_t i = 0; i < (sizeof(key_cases) / sizeof(key_cases[0])); i++) {
        const key_case_t *c      = &key_cases[i];
        const key_blit_t *b      = (c->bpp == 16) ? &key_blit_800 : &key_blit_640;
        mach64_t         *mach64 = card_create();
        int               bytes  = c->bpp >> 3;
        int               wrong  = 0;

        if (c->chip)
            mach64->chip = c->chip;
        for (int y = 0; y < b->size; y++) {
            for (int x = 0; x < b->size; x++) {
                int r = key_region(c, b->size, x, y);

                vram_write(mach64, c->bpp, b->src + ((y * 128) + x) * bytes, c->src[r]);
                vram_write(mach64, c->bpp, (((b->y + y) * b->screen_w) + b->x + x) * bytes, c->dst[r]);
            }
        }

        key_blit(mach64, c, b);

        for (int y = 0; y < b->size; y++) {
            for (int x = 0; x < b->size; x++) {
                int      r   = key_region(c, b->size, x, y);
                uint32_t src = vram_read(mach64, c->bpp, b->src + ((y * 128) + x) * bytes);
                uint32_t dst = vram_read(mach64, c->bpp, (((b->y + y) * b->screen_w) + b->x + x) * bytes);

                if (((src != c->src[r]) || (dst != c->result[r])) && !wrong++)
                    fprintf(stderr, "Color compare, %s: at %d,%d source %08x, destination %08x, not %08x\n",
                            c->name, x, y, src, dst, c->result[r]);
            }
        }
        CHECK(!wrong, "color compare, %s: %d pixels wrong", c->name, wrong);
        CHECK(!mach64->accel.busy && (mach64->fifo_read_idx == mach64->fifo_write_idx),
              "color compare, %s: the engine did not finish", c->name);
        card_close(mach64);
    }
}

/* The engine set up for a draw at 8 bpp into rows of 8 pixels at 0, the scissors open, S stored. */
static void
draw_setup(mach64_t *mach64, uint32_t dp_src, uint32_t dst_cntl)
{
    write_reg(mach64, 0x100, 1 << 22);    /* DST_OFF_PITCH: 0, 8 pixels */
    write_reg(mach64, 0x2d0, 0x00020202); /* DP_PIX_WIDTH: 8 bpp, host 8 bpp */
    write_reg(mach64, 0x2a8, 0x0fff0000); /* SC_LEFT_RIGHT */
    write_reg(mach64, 0x2b4, 0x3fff0000); /* SC_TOP_BOTTOM */
    write_reg(mach64, 0x2c8, 0xffffffff); /* DP_WRITE_MASK */
    write_reg(mach64, 0x2d4, 0x00070007); /* DP_MIX: S */
    write_reg(mach64, 0x308, 0);          /* CLR_CMP_CNTL */
    write_reg(mach64, 0x2d8, dp_src);
    write_reg(mach64, 0x130, dst_cntl);
}

/* Whether the bytes at addr are those expected; logs the first that is not. */
static int
draw_bytes(const mach64_t *mach64, const char *name, uint32_t addr, const uint8_t *expected, int n)
{
    for (int i = 0; i < n; i++)
        if (mach64->svga.vram[addr + i] != expected[i]) {
            fprintf(stderr, "2D draw, %s: byte %d is %02x, not %02x\n", name, i, mach64->svga.vram[addr + i], expected[i]);
            return 0;
        }
    return 1;
}

/* What the 2D engine draws, byte for byte (RRG 3-35..3-94, PRG 2-35..2-43, 4-7):
   - the mono pattern as PAT_CNTL last latched it, which a write of PAT_REG0 with the pattern off leaves;
   - a source column that wraps at SRC_WIDTH1 without SRC_PATT_EN;
   - packed 24 bpp: FRGD_CLR's and BKGD_CLR's component under each byte from DST_24_ROT, the write mask's alike, the
     mono pattern's column a third of x;
   - mono host data under HOST_BYTE_ALIGN, each row from a byte of its own;
   - a polygon row between boundary bits at 2 and 6, both edges;
   - a line without its last pixel;
   - mix 17h, (1 + 80h) / 2. */
static void
draw_tests(void)
{
    mach64_t *mach64;

    {
        static const uint8_t row[8] = { 0xaa, 0xaa, 0xaa, 0xaa, 0x11, 0x11, 0x11, 0x11 };

        mach64 = card_create();
        draw_setup(mach64, 0x00010100, 3); /* the mono pattern picks FRGD_CLR or BKGD_CLR */
        write_reg(mach64, 0x2c4, 0xaa);
        write_reg(mach64, 0x2c0, 0x11);
        write_reg(mach64, 0x280, 0xf0); /* row 0: pixels 0-3 */
        write_reg(mach64, 0x284, 0);
        write_reg(mach64, 0x288, 1);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x118, (8 << 16) | 1);
        write_reg(mach64, 0x288, 0);    /* the pattern off */
        write_reg(mach64, 0x280, 0x0f); /* not latched */
        write_reg(mach64, 0x10c, 8);
        write_reg(mach64, 0x118, (8 << 16) | 1);
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "mono pattern", 0, row, 8) && draw_bytes(mach64, "mono pattern latched", 64, row, 8),
              "2D draw: the mono pattern");
        card_close(mach64);
    }
    {
        static const uint8_t row[8] = { 1, 2, 3, 1, 2, 3, 1, 2 };

        mach64 = card_create();
        draw_setup(mach64, 0x00000300, 3); /* the blit source */
        for (int i = 0; i < 8; i++)
            mach64->svga.vram[256 + i] = (uint8_t) (i + 1);
        write_reg(mach64, 0x180, (256 / 8) | (1 << 22)); /* SRC_OFF_PITCH */
        write_reg(mach64, 0x18c, 0);
        write_reg(mach64, 0x198, (3 << 16) | 1); /* SRC_WIDTH1 3 */
        write_reg(mach64, 0x1b4, 0);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x118, (8 << 16) | 1);
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "source wrap", 0, row, 8), "2D draw: a source wrapping at SRC_WIDTH1");
        card_close(mach64);
    }
    {
        static const uint8_t row[6]    = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
        static const uint8_t masked[6] = { 0x11, 0x00, 0x33, 0x11, 0x00, 0x33 };

        mach64 = card_create();
        draw_setup(mach64, 0x00010100, 3 | 0x80); /* packed 24 bpp, the mono pattern picking */
        write_reg(mach64, 0x2c4, 0x00332211);
        write_reg(mach64, 0x2c0, 0x00665544);
        write_reg(mach64, 0x280, 0x80); /* column 0: pixels 0-2 */
        write_reg(mach64, 0x284, 0);
        write_reg(mach64, 0x288, 1);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x118, (6 << 16) | 1);
        draw_setup(mach64, 0x00000100, 3 | 0x80); /* FRGD_CLR through a write mask of its components 0 and 2 */
        write_reg(mach64, 0x2c8, 0x00ff00ff);
        write_reg(mach64, 0x10c, 8);
        write_reg(mach64, 0x118, (6 << 16) | 1);
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "packed 24 bpp", 0, row, 6) && draw_bytes(mach64, "packed 24 bpp, masked", 64, masked, 6),
              "2D draw: packed 24 bpp");
        card_close(mach64);
    }
    {
        static const uint8_t rows[2][3] = {
            { 0xaa, 0xaa, 0xaa },
            { 0xaa, 0x11, 0xaa }
        };

        mach64 = card_create();
        draw_setup(mach64, 0x00020100, 3);    /* host bits pick FRGD_CLR or BKGD_CLR */
        write_reg(mach64, 0x2d0, 0x00000202); /* host 1 bpp */
        write_reg(mach64, 0x240, 1);          /* HOST_BYTE_ALIGN */
        write_reg(mach64, 0x2c4, 0xaa);
        write_reg(mach64, 0x2c0, 0x11);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x118, (3 << 16) | 2);
        write_reg(mach64, 0x200, 0x0000a0e5); /* rows from bytes E5h and A0h, MSB first */
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "host bits", 0, rows[0], 3) && draw_bytes(mach64, "host bits, byte aligned", 8, rows[1], 3),
              "2D draw: mono host data");
        card_close(mach64);
    }
    {
        static const uint8_t row[8] = { 0, 0, 0x77, 0x77, 0x77, 0x77, 0x77, 0 };

        mach64 = card_create();
        draw_setup(mach64, 0x00000100, 3 | 0x40); /* a polygon fill */
        mach64->svga.vram[512] = 0x22;
        write_reg(mach64, 0x180, (512 / 8) | (1 << 22));
        write_reg(mach64, 0x18c, 0);
        write_reg(mach64, 0x198, (8 << 16) | 1);
        write_reg(mach64, 0x1b4, 0);
        write_reg(mach64, 0x2c4, 0x77);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x118, (8 << 16) | 1);
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "polygon", 0, row, 8), "2D draw: a polygon row");
        card_close(mach64);
    }
    {
        static const uint8_t row[8] = { 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0 };
        static const uint8_t avg[1] = { 0x40 };

        mach64 = card_create();
        draw_setup(mach64, 0x00000100, 3); /* a line along x, its error never positive */
        write_reg(mach64, 0x2c4, 0x99);
        write_reg(mach64, 0x10c, 0);
        write_reg(mach64, 0x124, 0x3ffff);
        write_reg(mach64, 0x128, 0);
        write_reg(mach64, 0x12c, 0);
        write_reg(mach64, 0x120, 8);
        mach64->svga.vram[64] = 0x80;
        write_reg(mach64, 0x2d4, 0x00170007); /* mix 17h */
        write_reg(mach64, 0x2cc, 0);
        write_reg(mach64, 0x2c4, 0x01);
        write_reg(mach64, 0x10c, 8);
        write_reg(mach64, 0x118, (1 << 16) | 1);
        fifo_run(mach64);
        CHECK(draw_bytes(mach64, "line", 0, row, 8) && draw_bytes(mach64, "mix 17h", 64, avg, 1), "2D draw: a line and mix 17h");
        card_close(mach64);
    }
}

/*
 * DP_SET_GUI_ENGINE (2FCh) sets the engine up in one write; it also turns
 * the color compare off. The Rage II+ Windows 95 driver writes it before
 * each solid fill and then only the color and the rectangle, so the
 * scissors it opens (SC_LEFT_RIGHT 1FFF0000h, "OPEN completely" in
 * RRG-G03300 5-54) must not clip the fill. An SC_RIGHT of 3FFFh, -1 in the GT-B's 14
 * bits, written afterwards still clips all of it. Returns the pixels the
 * 4x2 fill drew.
 */
static int
gui_engine_fill(uint32_t sc_left_right)
{
    mach64_t *mach64 = card_create();
    int       drawn  = 0;

    write_reg(mach64, 0x2fc, 0x0010a070); /* 32 bpp, 1024 pixels a line, a color fill */
    if (sc_left_right)
        write_reg(mach64, 0x2a8, sc_left_right);
    write_reg(mach64, 0x2c4, 0x00c0c0c0); /* DP_FRGD_CLR */
    write_reg(mach64, 0x10c, (16 << 16) | 8);
    write_reg(mach64, 0x118, (4 << 16) | 2);
    fifo_run(mach64);

    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 4; x++) {
            if (vram_read(mach64, 32, (((8 + y) * 1024) + 16 + x) * 4) == 0x00c0c0c0)
                drawn++;
        }
    }
    card_close(mach64);
    return drawn;
}

static void
gui_engine_tests(void)
{
    mach64_t *mach64 = card_create();
    int       drawn;

    /* The source-equal transparent blit of ATI's TBLIT sample. */
    mach64->clr_cmp_cntl = 0x01000005;
    mach64->clr_cmp_clr  = 0x00007c1f;
    mach64->clr_cmp_mask = 0xffffffff;
    write_reg(mach64, 0x2fc, 0x00000000);
    fifo_run(mach64);
    CHECK(mach64->fifo_read_idx == mach64->fifo_write_idx, "DP_SET_GUI_ENGINE stayed in the FIFO");
    CHECK(mach64->clr_cmp_cntl == 0, "DP_SET_GUI_ENGINE left CLR_CMP_CNTL at %08x", mach64->clr_cmp_cntl);
    card_close(mach64);

    drawn = gui_engine_fill(0);
    CHECK(drawn == 8, "a fill after DP_SET_GUI_ENGINE drew %d of 8 pixels", drawn);
    drawn = gui_engine_fill(0x3fff0000);
    CHECK(drawn == 0, "a fill with SC_RIGHT 3FFFh drew %d pixels", drawn);

    /* DP_SET_GUI_ENGINE is the VT-B's: the VT and 3D Rage book (RRG-G02700)
       has no such register, and writing it changes nothing. */
    static const mach64_chip_t *const before_vtb[] = { &mach64vt_chip, &rage_chip };
    for (unsigned c = 0; c < sizeof(before_vtb) / sizeof(before_vtb[0]); c++) {
        mach64               = card_create();
        mach64->chip         = before_vtb[c];
        mach64->clr_cmp_cntl = 0x01000005;
        write_reg(mach64, 0x2fc, 0x00000000);
        fifo_run(mach64);
        CHECK(mach64->clr_cmp_cntl == 0x01000005, "chip %u: DP_SET_GUI_ENGINE set CLR_CMP_CNTL to %08x", c, mach64->clr_cmp_cntl);
        card_close(mach64);
    }
}

/* A 24x16 color fill at the origin, set up as ATI's 5.24 driver does it. */
static void
composite_xor_fill(mach64_t *mach64, uint32_t frgd_clr_mix)
{
    write_reg(mach64, 0x2fc, 0x0010a058); /* DP_SET_GUI_ENGINE: 15 bpp, 1024 pixels a line, a color fill */
    write_reg(mach64, 0x330, 0x00000023); /* GUI_TRAJ_CNTL */
    write_reg(mach64, 0x2dc, frgd_clr_mix);
    write_reg(mach64, 0x10c, 0x00000000);
    write_reg(mach64, 0x118, (24 << 16) | 16);
    fifo_run(mach64);
}

/*
 * DP_FRGD_CLR_MIX (2DCh) and DP_FRGD_BKGD_CLR (2E0h) load colors and mixes
 * in one write (RRG-G03300 5-44, 5-45). ATI's 5.24 Windows 95 driver draws
 * disabled text with them at 15 bpp: an XOR fill with the color, an AND with
 * the text's mask from the host, and the XOR fill again, so the color lands
 * only where the mask is clear. These are its writes for 24x16 pixels of the
 * white part of disabled text over gray; with the registers ignored, the
 * fills painted all of it white (issue 8181). The mask here is clear on the
 * odd lines, so the result does not depend on the order of its bits.
 */
static void
composite_tests(void)
{
    const uint32_t face   = 0x5ef7;
    const uint32_t white  = 0x7fff;
    mach64_t      *mach64 = card_create();
    int            wrong  = 0;

    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 32; x++)
            vram_write(mach64, 16, ((y * 1024) + x) * 2, face);
    }

    composite_xor_fill(mach64, 0x03057fff); /* white; XOR, else D */
    CHECK(mach64->dp_mix == 0x00050003, "DP_FRGD_CLR_MIX left DP_MIX at %08x", mach64->dp_mix);
    CHECK((mach64->dp_frgd_clr & 0xffff) == white, "DP_FRGD_CLR_MIX left DP_FRGD_CLR at %08x", mach64->dp_frgd_clr);

    write_reg(mach64, 0x2fc, 0x00312018); /* 15 bpp, a monochrome expansion from the host */
    write_reg(mach64, 0x330, 0x00000003);
    write_reg(mach64, 0x2d4, 0x000c000c); /* DP_MIX: D AND S */
    write_reg(mach64, 0x2a8, 23 << 16);   /* SC_LEFT_RIGHT */
    write_reg(mach64, 0x2c4, 0x40ffffff); /* DP_FRGD_CLR */
    write_reg(mach64, 0x2c0, 0x40000000); /* DP_BKGD_CLR */
    write_reg(mach64, 0x10c, 0x00000000);
    write_reg(mach64, 0x118, (32 << 16) | 16);
    for (int y = 0; y < 16; y++)
        write_reg(mach64, 0x200, (y & 1) ? 0x00000000 : 0xffffffff);
    fifo_run(mach64);

    composite_xor_fill(mach64, 0x03057fff);

    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 32; x++) {
            uint32_t expect = ((x < 24) && (y & 1)) ? white : face;
            uint32_t got    = vram_read(mach64, 16, ((y * 1024) + x) * 2);

            if ((got != expect) && !wrong++)
                fprintf(stderr, "Disabled text: at %d,%d %04x, not %04x\n", x, y, got, expect);
        }
    }
    CHECK(!wrong, "disabled text: %d pixels wrong", wrong);

    /* DP_FRGD_BKGD_CLR: an expansion in blue on red. */
    write_reg(mach64, 0x2fc, 0x00312018);
    write_reg(mach64, 0x330, 0x00000003);
    write_reg(mach64, 0x2e0, 0x7c00001f);
    write_reg(mach64, 0x10c, 20);
    write_reg(mach64, 0x118, (32 << 16) | 2);
    write_reg(mach64, 0x200, 0xffffffff);
    write_reg(mach64, 0x200, 0x00000000);
    fifo_run(mach64);
    CHECK(((mach64->dp_frgd_clr & 0xffff) == 0x001f) && ((mach64->dp_bkgd_clr & 0xffff) == 0x7c00),
          "DP_FRGD_BKGD_CLR left the colors at %08x and %08x", mach64->dp_frgd_clr, mach64->dp_bkgd_clr);
    wrong = 0;
    for (int x = 0; x < 32; x++) {
        if (vram_read(mach64, 16, ((20 * 1024) + x) * 2) != 0x001f)
            wrong++;
        if (vram_read(mach64, 16, ((21 * 1024) + x) * 2) != 0x7c00)
            wrong++;
    }
    CHECK(!wrong, "DP_FRGD_BKGD_CLR: %d pixels wrong", wrong);
    card_close(mach64);
}

/*
 * The overlay: a source of two lines of four pixels, drawn eight pixels wide
 * on four lines with the video everywhere. That is mixer function 2, or on
 * the GT-B, whose mixer has only functions 0 and Ch, both keys true and
 * function Ch. What follows the source in memory must never reach the
 * screen.
 */
#define OVERLAY_SRC_W   4
#define OVERLAY_SRC_H   2
#define OVERLAY_PITCH   8 /* pixels */
#define OVERLAY_W       8
#define OVERLAY_H       4

#define SCALE_REPLICATE (SCALE_HORZ_MODE | SCALE_VERT_MODE)

static uint32_t overlay_screen[OVERLAY_H][OVERLAY_W];

/* ARGB8888, eight dwords a line. */
static const uint32_t overlay_rgb[(OVERLAY_SRC_H + 1) * OVERLAY_PITCH] = {
    0x100000, 0x200000, 0x300000, 0x400000, 0xbad001, 0xbad002, 0xbad003, 0xbad004,
    0x000100, 0x000200, 0x000300, 0x000400, 0xbad005, 0xbad006, 0xbad007, 0xbad008,
    0xbad009, 0xbad00a, 0xbad00b, 0xbad00c, 0xbad00d, 0xbad00e, 0xbad00f, 0xbad010
};

/* VYUY422, a pair (Y, U, Y, V) a dword and four dwords a line: grey, with
   luma 20h, 60h, A0h and E0h, then 10h more. */
static const uint32_t overlay_grey[(OVERLAY_SRC_H + 1) * (OVERLAY_PITCH / 2)] = {
    0x80608020, 0x80e080a0, 0x0000ff00, 0x00ff00ff,
    0x80708030, 0x80f080b0, 0x0000ff00, 0x00ff00ff,
    0x0000ff00, 0x00ff00ff, 0x0000ff00, 0x00ff00ff
};

/* Luma 80h, U 80h in the first pair and C0h in the second. */
static const uint32_t overlay_blue[(OVERLAY_SRC_H + 1) * (OVERLAY_PITCH / 2)] = {
    0x80808080, 0x8080c080, 0x0000ff00, 0x00ff00ff,
    0x80808080, 0x8080c080, 0x0000ff00, 0x00ff00ff,
    0x0000ff00, 0x00ff00ff, 0x0000ff00, 0x00ff00ff
};

/* Luma 80h, U 60h and V A0h throughout. */
static const uint32_t overlay_red[(OVERLAY_SRC_H + 1) * (OVERLAY_PITCH / 2)] = {
    0xa0806080, 0xa0806080, 0x0000ff00, 0x00ff00ff,
    0xa0806080, 0xa0806080, 0x0000ff00, 0x00ff00ff,
    0x0000ff00, 0x00ff00ff, 0x0000ff00, 0x00ff00ff
};

static void
overlay_draw(const mach64_chip_t *chip, int format, const uint32_t *source, int dwords, int ecp_div, uint32_t scale_cntl, uint32_t scale_inc)
{
    mach64_t *mach64 = card_create();
    bitmap_t *bitmap = calloc(1, sizeof(bitmap_t));

    if (!bitmap) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    for (int i = 0; i < dwords; i++)
        vram_write(mach64, 32, i * 4, source[i]);
    for (int y = 0; y < OVERLAY_H; y++)
        bitmap->line[y] = overlay_screen[y];
    monitors[0].target_buffer = bitmap;
    monitor_index_global      = 0;

    mach64->chip                         = chip;
    mach64->svga.overlay.pitch           = OVERLAY_PITCH;
    mach64->svga.overlay_latch.cur_xsize = OVERLAY_W;
    mach64->scaler_format                = format;
    mach64->scaler_height_width          = (OVERLAY_SRC_W << 16) | OVERLAY_SRC_H;
    mach64->overlay_scale_cntl           = scale_cntl;
    mach64->overlay_scale_inc            = scale_inc;
    mach64->overlay_key_cntl             = (chip->overlay == MACH64_OVERLAY_GTB) ? 0x111 : 0x200;
    mach64->pll_regs[5]                  = ecp_div << 4;

    for (int y = 0; y < OVERLAY_H; y++)
        mach64_overlay_draw(&mach64->svga, y);

    monitors[0].target_buffer = NULL;
    free(bitmap);
    card_close(mach64);
}

static void
overlay_draw_rgb(const mach64_chip_t *chip, int ecp_div, uint32_t scale_inc)
{
    overlay_draw(chip, 6, overlay_rgb, sizeof(overlay_rgb) / 4, ecp_div, 0, scale_inc);
}

static void
overlay_draw_yuv(const mach64_chip_t *chip, const uint32_t *source, uint32_t scale_cntl, uint32_t scale_inc)
{
    overlay_draw(chip, 0xb, source, sizeof(overlay_grey) / 4, 0, scale_cntl, scale_inc);
}

static void
overlay_check(const char *card, const char *name, int y, const uint32_t expect[OVERLAY_W])
{
    int x = 0;

    while ((x < OVERLAY_W) && (overlay_screen[y][x] == expect[x]))
        x++;
    CHECK(x == OVERLAY_W, "%s overlay, %s: line %d pixel %d is %06x, not %06x", card, name, y, x, overlay_screen[y][x],
          expect[x]);
}

/* A line of the scaler's output as Y, U and V (V in 23:16, U in 15:8, Y in
   7:0), converted by PRG-215R3 8-7's equations: at 9300 K, or with red at
   6500 K. */
static void
overlay_check_yuv(const char *card, const char *name, int y, const uint32_t yuv[OVERLAY_W], int all_9300)
{
    uint32_t expect[OVERLAY_W];

    for (int x = 0; x < OVERLAY_W; x++)
        expect[x] = y2r_reference(all_9300, yuv[x] & 0xff, (yuv[x] >> 8) & 0xff, (yuv[x] >> 16) & 0xff);
    overlay_check(card, name, y, expect);
}

static void
overlay_tests(void)
{
    static const struct {
        const mach64_chip_t *chip;
        const char          *name;
    } cards[] = {
        { &mach64vt2_chip, "VT2" },
        { &rage_chip, "3D Rage" },
        { &rage2p_chip, "GT-B" }
    };
    static const uint32_t pairs[OVERLAY_W] = { 0x100000, 0x100000, 0x200000, 0x200000, 0x300000, 0x300000, 0x400000, 0x400000 };
    static const uint32_t quads[OVERLAY_W] = { 0x100000, 0x100000, 0x100000, 0x100000, 0x300000, 0x300000, 0x300000, 0x300000 };
    static const uint32_t edge[OVERLAY_W]  = { 0x100000, 0x200000, 0x300000, 0x400000, 0x400000, 0x400000, 0x400000, 0x400000 };
    static const uint32_t last[OVERLAY_W]  = { 0x000100, 0x000200, 0x000300, 0x000400, 0x000400, 0x000400, 0x000400, 0x000400 };
    /* The grey source at 2x: its lines 0 and 1, the line halfway between,
       and the three with pixels replicated. */
    static const uint32_t grey_0[OVERLAY_W]     = { 0x808020, 0x808040, 0x808060, 0x808080, 0x8080a0, 0x8080c0, 0x8080e0, 0x8080e0 };
    static const uint32_t grey_1[OVERLAY_W]     = { 0x808030, 0x808050, 0x808070, 0x808090, 0x8080b0, 0x8080d0, 0x8080f0, 0x8080f0 };
    static const uint32_t grey_half[OVERLAY_W]  = { 0x808028, 0x808048, 0x808068, 0x808088, 0x8080a8, 0x8080c8, 0x8080e8, 0x8080e8 };
    static const uint32_t grey_0_rep[OVERLAY_W] = { 0x808020, 0x808020, 0x808060, 0x808060, 0x8080a0, 0x8080a0, 0x8080e0, 0x8080e0 };
    static const uint32_t grey_1_rep[OVERLAY_W] = { 0x808030, 0x808030, 0x808070, 0x808070, 0x8080b0, 0x8080b0, 0x8080f0, 0x8080f0 };
    static const uint32_t half_rep[OVERLAY_W]   = { 0x808028, 0x808028, 0x808068, 0x808068, 0x8080a8, 0x8080a8, 0x8080e8, 0x8080e8 };
    /* Halved: pixels 0 and 1 blended 50-50, then pixel 2 and the last. */
    static const uint32_t halved[OVERLAY_W] = { 0x808040, 0x8080a0, 0x8080e0, 0x8080e0, 0x8080e0, 0x8080e0, 0x8080e0, 0x8080e0 };
    /* U at half the rate of Y: 80h, 90h, A0h, B0h, then C0h. */
    static const uint32_t blue[OVERLAY_W] = { 0x808080, 0x809080, 0x80a080, 0x80b080, 0x80c080, 0x80c080, 0x80c080, 0x80c080 };
    static const uint32_t red[OVERLAY_W]  = { 0xa06080, 0xa06080, 0xa06080, 0xa06080, 0xa06080, 0xa06080, 0xa06080, 0xa06080 };

    for (size_t i = 0; i < (sizeof(cards) / sizeof(cards[0])); i++) {
        const mach64_chip_t *chip = cards[i].chip;
        const char          *card = cards[i].name;

        /* A 2x zoom with ECP at VCLK / 2: the driver doubles HORZ_INC to
           1.0, and each step covers two pixels, as the Rage II+ Windows 95
           driver has it at 1280x960. RGB is replicated, blends or not. */
        overlay_draw_rgb(chip, 1, 0x10000800);
        overlay_check(card, "ECP at VCLK / 2", 0, pairs);

        /* ECP at VCLK / 4: HORZ_INC four times as large, a step every four
           pixels. */
        overlay_draw_rgb(chip, 2, 0x20000800);
        overlay_check(card, "ECP at VCLK / 4", 0, quads);

        /* Past the last pixel and line of the source, they are repeated. */
        overlay_draw_rgb(chip, 0, 0x10001000);
        overlay_check(card, "last pixel", 0, edge);
        overlay_check(card, "last line", 2, last);
        overlay_check(card, "last line", 3, last);

        /* YUV at 2x, blended both ways. */
        overlay_draw_yuv(chip, overlay_grey, 0, 0x08000800);
        overlay_check_yuv(card, "blends", 0, grey_0, 0);
        overlay_check_yuv(card, "blends", 1, grey_half, 0);
        overlay_check_yuv(card, "blends", 2, grey_1, 0);
        overlay_check_yuv(card, "blends", 3, grey_1, 0);

        /* Replicated both ways, then one way each. */
        overlay_draw_yuv(chip, overlay_grey, SCALE_REPLICATE, 0x08000800);
        overlay_check_yuv(card, "replication", 0, grey_0_rep, 0);
        overlay_check_yuv(card, "replication", 1, grey_0_rep, 0);
        overlay_check_yuv(card, "replication", 2, grey_1_rep, 0);
        overlay_draw_yuv(chip, overlay_grey, SCALE_HORZ_MODE, 0x08000800);
        overlay_check_yuv(card, "pixel replication", 1, half_rep, 0);
        overlay_draw_yuv(chip, overlay_grey, SCALE_VERT_MODE, 0x08000800);
        overlay_check_yuv(card, "line replication", 1, grey_0, 0);

        /* A step of two pixels takes the 50-50 blend. */
        overlay_draw_yuv(chip, overlay_grey, 0, 0x20001000);
        overlay_check_yuv(card, "2:1", 0, halved, 0);

        overlay_draw_yuv(chip, overlay_blue, 0, 0x08000800);
        overlay_check_yuv(card, "U and V", 0, blue, 0);

        /* SCALE_Y2R_TEMP: clear, red at 6500 K and green and blue at
           9300 K; set, all at 9300 K. */
        overlay_draw_yuv(chip, overlay_red, 0, 0x08000800);
        overlay_check_yuv(card, "red at 6500 K", 0, red, 0);
        overlay_draw_yuv(chip, overlay_red, SCALE_Y2R_TEMP, 0x08000800);
        overlay_check_yuv(card, "all at 9300 K", 0, red, 1);
    }
}

/*
 * The 3D Rage II+'s engine timing.
 */
static int
near(double a, double b, double tolerance)
{
    return ((a - b) <= tolerance) && ((b - a) <= tolerance);
}

static void
timing_push(mach64_timing_t *timing, uint64_t arrival, int queued, int fifo_idx, uint64_t cost)
{
    mach64_timing_entry_t *e = &timing->ring[timing->tail++ & TIMING_RING_MASK];

    e->arrival  = arrival;
    e->start    = 0;
    e->cost     = cost;
    e->fifo_idx = fifo_idx;
    e->queued   = queued;
}

/* The FIFO_STAT and GUI_STAT view at the given time. */
static uint32_t
timing_used(mach64_t *mach64, uint64_t now, int *busy)
{
    uint32_t used = 0;

    tsc   = now;
    *busy = 0;
    mach64_timing_status(mach64, &used, busy);
    return used;
}

/* The card a timing profile models: 0 the II+, 1 the IIC, 2 the Pro. */
static const mach64_chip_t *
profile_chip(int profile)
{
    static const mach64_chip_t *const chips[] = { &rage2p_chip, &rage2c_chip, &ragepro_gb_chip };

    return chips[profile];
}

static void
timing_fifo_tests(int profile)
{
    mach64_t        *mach64 = card_create();
    mach64_timing_t *timing = mach64->timing = mach64_timing_init();
    uint32_t         used;
    int              busy;

    mach64->chip = profile_chip(profile);

    /* The engine takes the first entry at once; the others wait for its
       10 ticks. */
    timing_push(timing, 0, 0, 0, 10);
    timing_push(timing, 0, 0, 0, 0);
    timing_push(timing, 0, 0, 0, 100);
    mach64_timing_fold(mach64);
    CHECK((timing->fold == 3) && (timing->free_at == 110), "fold %u, free at %llu", timing->fold,
          (unsigned long long) timing->free_at);
    used = timing_used(mach64, 5, &busy);
    CHECK((used == 2) && busy, "at 5: %u used, busy %d", used, busy);
    used = timing_used(mach64, 10, &busy);
    CHECK(used == 0, "at 10: %u used", used);
    timing_used(mach64, 109, &busy);
    CHECK(busy, "the engine is idle at 109");
    timing_used(mach64, 110, &busy);
    CHECK(!busy, "the engine is busy at 110");

    /* An entry written to an idle engine starts when it arrives. */
    timing_push(timing, 500, 0, 0, 20);
    mach64_timing_fold(mach64);
    CHECK((timing->ring[3].start == 500) && (timing->free_at == 520), "start %llu, free at %llu",
          (unsigned long long) timing->ring[3].start, (unsigned long long) timing->free_at);
    card_close(mach64);

    /* A draw engine FIFO entry's cost is known once the FIFO thread has run
       it; until then it holds the entries behind it. */
    mach64 = card_create();
    timing = mach64->timing = mach64_timing_init();
    mach64->chip = profile_chip(profile);
    timing_push(timing, 0, 1, 3, 0);
    timing_push(timing, 0, 0, 0, 5);
    used = timing_used(mach64, 1000, &busy);
    CHECK((timing->fold == 0) && (used == 2), "fold %u, %u used before the entry ran", timing->fold, used);
    timing->fifo_ns[3]    = 21.0;
    mach64->fifo_read_idx = mach64->fifo_write_idx = 4;
    mach64_timing_fold(mach64);
    CHECK((timing->fold == 2) && (timing->free_at == 26), "fold %u, free at %llu once it ran", timing->fold,
          (unsigned long long) timing->free_at);
    card_close(mach64);

    /* A write to a full FIFO waits for the engine to take an entry. */
    mach64 = card_create();
    timing = mach64->timing = mach64_timing_init();
    mach64->chip = profile_chip(profile);
    for (int i = 0; i <= mach64_fifo_depth(mach64); i++)
        timing_push(timing, 0, 0, 0, 100);
    tsc    = 0;
    cycles = 0;
    mach64_timing_before_write(mach64);
    CHECK((timing->floor == 100) && (cycles == -100) && ((timing->tail - timing->head) == (mach64_fifo_depth(mach64) - 1)),
          "a full FIFO waited until %llu, %d cycles, %u used", (unsigned long long) timing->floor, cycles,
          timing->tail - timing->head);
    card_close(mach64);

    /* Entries that a reset of the draw engine FIFO took away are dropped. */
    mach64 = card_create();
    timing = mach64->timing = mach64_timing_init();
    mach64->chip = profile_chip(profile);
    for (int i = 0; i < mach64_fifo_depth(mach64); i++)
        timing_push(timing, 0, 1, 100 + i, 0);
    mach64_timing_before_write(mach64);
    CHECK(timing->tail == timing->head, "%u lost entries kept", timing->tail - timing->head);
    card_close(mach64);
}

static void
timing_clock_tests(void)
{
    uint8_t                pll[64] = { 0 };
    mach64_timing_clocks_t c;
    double                 pll_mclk;
    mach64_t              *mach64;

    pll[2]   = 0x21; /* PLL_REF_DIV */
    pll[3]   = 0x10; /* MCLK_SRC_SEL: PLLMCLK / 2 */
    pll[4]   = 0x96; /* MCLK_FB_DIV */
    pll[11]  = 0x00; /* XCLK = MCLK = the source, 2 * MCLK_FB_DIV */
    c        = mach64_timing_pll_clocks(pll, 33333333.0, MACH64_PLL_REF_HZ);
    pll_mclk = MACH64_PLL_REF_HZ * 2.0 * 0x96 / 0x21;
    CHECK(near(c.mclk, pll_mclk / 2.0, 1.0) && near(c.xclk, pll_mclk / 2.0, 1.0), "MCLK %.0f, XCLK %.0f", c.mclk, c.xclk);

    pll[11] = 0x04; /* MFB_TIMES_4_2B */
    pll[3]  = 0x20; /* PLLMCLK / 4 */
    c       = mach64_timing_pll_clocks(pll, 33333333.0, MACH64_PLL_REF_HZ);
    CHECK(near(c.mclk, pll_mclk / 2.0, 1.0), "MFB_TIMES_4_2B: MCLK %.0f", c.mclk);

    pll[11] = 0x06; /* XCLK_MCLK_RATIO 2: XCLK the source / 2, MCLK / 3 */
    c       = mach64_timing_pll_clocks(pll, 33333333.0, MACH64_PLL_REF_HZ);
    CHECK(near(c.xclk, pll_mclk / 4.0, 1.0) && near(c.mclk, pll_mclk / 6.0, 1.0), "ratio 2: XCLK %.0f, MCLK %.0f", c.xclk,
          c.mclk);

    /* An unprogrammed PLL is taken as 60 MHz. */
    memset(pll, 0, sizeof(pll));
    c = mach64_timing_pll_clocks(pll, 33333333.0, MACH64_PLL_REF_HZ);
    CHECK((c.mclk == 60000000.0) && (c.xclk == 60000000.0), "unprogrammed: MCLK %.0f, XCLK %.0f", c.mclk, c.xclk);

    /* 640x480 at 16 bpp and 25.175 MHz: 80 of 100 characters, 480 of 525
       lines, two bytes a pixel of the 8 a memory cycle of 60 MHz moves. */
    mach64                    = card_create();
    mach64->crtc_gen_cntl     = 1 << 24;
    mach64->crtc_h_total_disp = (79 << 16) | 99;
    mach64->crtc_v_total_disp = (479 << 16) | 524;
    mach64->pll_freq[0]       = 25175000.0;
    mach64->svga.bpp          = 16;
    c                         = mach64_timing_measure(mach64);
    CHECK(near(c.crtc_fraction, 25175000.0 * 2.0 * (80.0 * 480.0) / (100.0 * 525.0) / (60000000.0 * 8.0), 1e-9),
          "the display takes %.4f of the memory", c.crtc_fraction);

    /* The card's clocks come from its chip's crystal, the one the PLL's
       pixel clocks come from. */
    mach64->crtc_gen_cntl = 0;
    mach64->pll_regs[2]   = 0x21; /* PLL_REF_DIV */
    mach64->pll_regs[3]   = 0x10; /* MCLK_SRC_SEL: PLLMCLK / 2 */
    mach64->pll_regs[4]   = 0x96; /* MCLK_FB_DIV */
    mach64->pll_regs[11]  = 0x00;
    c                     = mach64_timing_measure(mach64);
    CHECK(near(c.mclk, mach64->chip->pll_ref_hz * 0x96 / 0x21, 1.0), "the chip's crystal gives MCLK %.0f, not %.0f", c.mclk,
          mach64->chip->pll_ref_hz * 0x96 / 0x21);
    card_close(mach64);
}

static void
timing_cost_tests(void)
{
    mach64_timing_clocks_t c = { 60000000.0, 60000000.0, 0.0 };
    mach64_timing_rect_t   r = { 0 };
    mach64_3d_work_t       t = { 0 };
    mach64_timing_work_t   w;
    mach64_timing_work_t   flat;
    mach64_t              *mach64;
    double                 take_ns;
    double                 fill_ns;
    uint64_t               expect;
    uint32_t               used;
    int                    busy;

    /* A 640x480 16 bpp fill with a 1280-byte pitch: 76,800 qwords of one
       cycle each, and 150 pages of 4 KiB opened once each (ATI 7.9.7). */
    r.width     = 640;
    r.height    = 480;
    r.dst_pitch = 1280;
    r.dst_bits  = 16;
    w           = mach64_timing_rect_work(&r);
    CHECK(near(w.memory_cycles, 76800.0 + 6.0 * 150.0, 0.5), "fill: %.1f memory cycles", w.memory_cycles);
    CHECK(near(mach64_timing_seconds(&w, &c), 77700.0 / 60000000.0, 1e-9), "fill: %.9f s", mach64_timing_seconds(&w, &c));

    /* The display's share of the memory slows memory-bound work. */
    c.crtc_fraction = 0.25;
    CHECK(near(mach64_timing_seconds(&w, &c), 77700.0 / 45000000.0, 1e-9), "fill with the display: %.9f s",
          mach64_timing_seconds(&w, &c));
    c.crtc_fraction = 0.0;

    /* An XOR blit reads the source and the destination and writes the
       destination: three accesses a qword in ATI's example. */
    r.width     = 160;
    r.height    = 120;
    r.dst_pitch = 1024;
    r.dst_bits  = 8;
    r.src_bits  = 8;
    r.dst_read  = 1;
    w           = mach64_timing_rect_work(&r);
    CHECK((w.memory_cycles > (120.0 * 20.0 * 3.0)) && (w.memory_cycles < (120.0 * 20.0 * 3.25 * 1.3)),
          "XOR blit: %.1f memory cycles", w.memory_cycles);

    /* An unaligned edge costs a read. */
    memset(&r, 0, sizeof(r));
    r.width     = 10;
    r.height    = 1;
    r.x         = 1;
    r.dst_pitch = 4096;
    r.dst_bits  = 16;
    w           = mach64_timing_rect_work(&r);
    CHECK(near(w.memory_cycles, 3.0 + 2.0 + 6.0, 0.5), "unaligned: %.1f memory cycles", w.memory_cycles);

    /* Nothing to draw: the set-up only. */
    r.width = 0;
    w       = mach64_timing_rect_work(&r);
    CHECK((w.memory_cycles == 0.0) && (w.engine_clocks > 0.0), "empty: %.1f memory cycles", w.memory_cycles);

    /* A flat 16 bpp draw without Z is held by the engine, a pixel a clock;
       a bilinear one with Z by the memory. */
    t.pixels   = 1000;
    t.rows     = 10;
    t.dst_bits = 16;
    flat       = mach64_timing_3d_work(&t);
    CHECK(flat.engine_clocks > flat.memory_cycles, "flat: %.1f engine clocks, %.1f memory cycles", flat.engine_clocks,
          flat.memory_cycles);
    t.z_read   = 1;
    t.z_write  = 1;
    t.tex_bits = 16;
    t.texels   = 4;
    w          = mach64_timing_3d_work(&t);
    CHECK(w.memory_cycles > w.engine_clocks, "bilinear with Z: %.1f engine clocks, %.1f memory cycles", w.engine_clocks,
          w.memory_cycles);
    CHECK(mach64_timing_seconds(&w, &c) > (mach64_timing_seconds(&flat, &c) * 1.5), "bilinear with Z is not slower");

    /* A fill through the FIFO: its four writes take an XCLK each at the 60
       MHz of an unprogrammed PLL, and the 256x128 fill on a 4096-byte pitch
       128 qwords a line and a page a line. */
    mach64         = card_create();
    mach64->timing = mach64_timing_init();
    tsc            = 0;
    write_reg(mach64, 0x2fc, 0x0010a070); /* 32 bpp, 1024 pixels a line, a color fill */
    write_reg(mach64, 0x2c4, 0x00c0c0c0);
    write_reg(mach64, 0x10c, 0x00000000);
    write_reg(mach64, 0x118, (256 << 16) | 128);
    fifo_run(mach64);
    take_ns = 1000000000.0 / 60000000.0;
    fill_ns = ((128.0 * 128.0) + (6.0 * 128.0)) * take_ns;
    expect  = (3 * mach64_timing_ticks(take_ns)) + mach64_timing_ticks(take_ns + fill_ns);
    used    = timing_used(mach64, 0, &busy);
    CHECK((used == 3) && busy && (mach64->timing->free_at == expect), "fill: %u used, busy %d, free at %llu, not %llu",
          used, busy, (unsigned long long) mach64->timing->free_at, (unsigned long long) expect);
    timing_used(mach64, expect, &busy);
    CHECK(!busy, "fill: busy at %llu", (unsigned long long) expect);
    card_close(mach64);
}

/*
 * An engine reset (GEN_GUI_EN to 0) runs the writes queued before it and
 * ends the operation in progress. ATI's Windows NT 3.5 driver for the 3D
 * Rage II+ sets the scissors to its 800x600 screen, opens them over all of
 * video memory and resets the engine at once, the opening still queued;
 * then it caches bitmaps from line 627 down. With the opening dropped,
 * those were clipped away (issue 8188). These are its writes at 8 bpp.
 */
static void
engine_reset_tests(void)
{
    mach64_t        *mach64 = card_create();
    mach64_timing_t *timing;
    uint32_t         used;
    int              busy;
    int              wrong = 0;

    write_reg(mach64, 0x100, 0x1a000000); /* DST_OFF_PITCH: 832 pixels a line */
    write_reg(mach64, 0x130, 0x00000003); /* DST_CNTL */
    write_reg(mach64, 0x2c8, 0xffffffff); /* DP_WRITE_MASK */
    write_reg(mach64, 0x2d0, 0x00020202); /* DP_PIX_WIDTH: 8 bpp */
    write_reg(mach64, 0x2d8, 0x00000100); /* DP_SRC: DP_FRGD_CLR */
    write_reg(mach64, 0x2d4, 0x00070003); /* DP_MIX: S, else D */
    write_reg(mach64, 0x2a8, 0x03200000); /* SC_LEFT_RIGHT: the screen */
    write_reg(mach64, 0x2b4, 0x02580000); /* SC_TOP_BOTTOM */
    fifo_run(mach64);

    write_reg(mach64, 0x2a8, 0x0fff0000);
    write_reg(mach64, 0x2b4, 0x13b10000); /* down to line 5041, the end of video memory */
    mach64_reset_engine(mach64);

    write_reg(mach64, 0x2c4, 0x00000007); /* DP_FRGD_CLR */
    write_reg(mach64, 0x10c, 627);        /* DST_Y_X */
    write_reg(mach64, 0x118, (8 << 16) | 2);
    fifo_run(mach64);
    for (int y = 627; y < 629; y++) {
        for (int x = 0; x < 8; x++) {
            if (vram_read(mach64, 8, (y * 832) + x) != 7)
                wrong++;
        }
    }
    CHECK(!wrong, "a fill at line 627 after the reset: %d of 16 pixels not drawn", wrong);

    /* A host data blit waiting for its data ends; what follows draws nothing. */
    write_reg(mach64, 0x2d8, 0x00000200); /* DP_SRC: host data */
    write_reg(mach64, 0x10c, 640);
    write_reg(mach64, 0x118, (8 << 16) | 1);
    fifo_run(mach64);
    CHECK(mach64->accel.busy, "the host data blit did not start");
    mach64_reset_engine(mach64);
    CHECK(!mach64->accel.busy, "the reset left the engine busy");
    write_reg(mach64, 0x200, 0x0f0f0f0f);
    write_reg(mach64, 0x200, 0x0f0f0f0f);
    fifo_run(mach64);
    wrong = 0;
    for (int x = 0; x < 8; x++) {
        if (vram_read(mach64, 8, (640 * 832) + x) != 0)
            wrong++;
    }
    CHECK(!wrong, "host data after the reset drew %d pixels", wrong);

    /* The GT-B's modeled FIFO is emptied and its engine idle. */
    timing = mach64->timing = mach64_timing_init();
    timing_push(timing, 0, 0, 0, 1000);
    timing_push(timing, 0, 0, 0, 1000);
    mach64_timing_fold(mach64);
    used = timing_used(mach64, 10, &busy);
    CHECK((used == 1) && busy, "before the reset: %u used, busy %d", used, busy);
    mach64_reset_engine(mach64);
    used = timing_used(mach64, 10, &busy);
    CHECK(!used && !busy, "after the reset: %u used, busy %d", used, busy);
    card_close(mach64);
}

/* "If a draw operation expects host data and any other draw engine
   register is written, the draw operation will panic and complete the
   draw operation with a garbage color. This condition is interruptible
   through BUS_CNTL" (RRG-G02700 4-80): here the rest is drawn from zero
   host data and BUS_HOST_ERR_INT (BUS_CNTL 23) sets. */
static void
host_data_cut_tests(void)
{
    mach64_t *m = card_create();

    memset(m->svga.vram, 0x7e, 32);
    write_reg(m, 0x2d0, 0x00060606); /* DP_PIX_WIDTH: 32 bpp */
    write_reg(m, 0x100, (64 / 8) << 22);
    write_reg(m, 0x2a8, 63 << 16);
    write_reg(m, 0x2b4, 63 << 16);
    write_reg(m, 0x2c8, ~0u);
    write_reg(m, 0x2d8, 0x00000200); /* DP_SRC: host data */
    write_reg(m, 0x2d4, 0x00070003); /* DP_MIX: S */
    write_reg(m, 0x130, DST_X_DIR | DST_Y_DIR);
    write_reg(m, 0x10c, 0);
    write_reg(m, 0x118, (4 << 16) | 1); /* four pixels, owed host data */
    write_reg(m, 0x200, 0x11111111);    /* one of them */
    fifo_run(m);
    CHECK(m->accel.busy, "the blit did not wait for host data");
    write_reg(m, 0x2c4, 0x00abcdef); /* DP_FRGD_CLR */
    fifo_run(m);
    CHECK(!m->accel.busy, "another register write left the starved blit running");
    CHECK(m->bus_cntl & (1u << 23), "BUS_HOST_ERR_INT not set: BUS_CNTL %08x", m->bus_cntl);
    CHECK(vram_read(m, 32, 0) == 0x11111111, "the host pixel is %08x", vram_read(m, 32, 0));
    for (int x = 1; x < 4; x++)
        CHECK(vram_read(m, 32, x * 4) == 0, "pixel %d after the cut is %08x", x, vram_read(m, 32, x * 4));
    card_close(m);
}

/* A fill of four pixels in one extended DP_*_PIX_WIDTH format: Y8/RGB332
   and 9 are bytes, aRGB4444 words, the YUV formats and 12 dwords. */
static void
extended_raw_format_fill(unsigned c, const mach64_chip_t *chip, unsigned fmt)
{
    mach64_t *m     = card_create();
    unsigned  bytes = fmt < 10 ? 1 : fmt == 15 ? 2 : 4;

    m->chip = chip;
    memset(m->svga.vram, 0x7e, 64);
    write_reg(m, 0x2d0, fmt | (fmt << 8) | (fmt << 16));
    write_reg(m, 0x100, 1u << 22); /* pitch 8 pixels */
    write_reg(m, 0x2a8, 7u << 16);
    write_reg(m, 0x2b4, 0);
    write_reg(m, 0x2c8, ~0u);
    write_reg(m, 0x2c4, 0x33333333);
    write_reg(m, 0x2d8, 0x100); /* constant foreground */
    write_reg(m, 0x2d4, 0x70007);
    write_reg(m, 0x130, DST_X_DIR | DST_Y_DIR);
    write_reg(m, 0x10c, 0);
    write_reg(m, 0x118, 0x00040001);
    fifo_run(m);
    for (unsigned i = 0; i < 4 * bytes; i++)
        CHECK(m->svga.vram[i] == 0x33, "chip %u format %u byte %u incorrectly addressed", c, fmt, i);
    CHECK(m->svga.vram[4 * bytes] == 0x7e, "chip %u format %u overwrote the guard", c, fmt);
    card_close(m);
}

/* Each extended format the chip has: the 3D Rage and Rage II have 7, 8,
   11 and 14 (RRG-G02700 4-92), the Pro all seven (XL RRG 5-49). */
static void
extended_raw_format_tests(void)
{
    static const unsigned gt_formats[]  = { 7, 8, 11, 14, 0 };
    static const unsigned pro_formats[] = { 7, 8, 9, 11, 12, 14, 15, 0 };
    static const struct {
        const mach64_chip_t *chip;
        const unsigned      *formats;
    } chips[] = {
        { &rage_chip, gt_formats },
        { &rage2c_chip, gt_formats },
        { &ragepro_gb_chip, pro_formats },
    };

    for (unsigned c = 0; c < sizeof(chips) / sizeof(chips[0]); c++) {
        for (unsigned n = 0; chips[c].formats[n]; n++)
            extended_raw_format_fill(c, chips[c].chip, chips[c].formats[n]);
    }
}

/* SRC_8x8x8_BRUSH (SRC_CNTL bit 5) takes an 8 bpp linear blit source as
   an 8x8 brush, tiled on the destination. The VT-B, the Rage II and the
   Pro have it (RRG-G03300 5-20 and 5.2.2); the VT and 3D Rage, without
   the bit (RRG-G02700), read the source on linearly. A 16x8 blit: the
   brush repeats at x = 8 only on the chips that have it. */
static void
brush_8x8x8_blit(unsigned c, const mach64_chip_t *chip, int brush)
{
    mach64_t *m     = card_create();
    int       wrong = 0;

    m->chip = chip;
    for (int i = 0; i < 128; i++)
        m->svga.vram[0x1000 + i] = 0x40 + i;
    write_reg(m, 0x130, DST_X_DIR | DST_Y_DIR);           /* DST_CNTL */
    write_reg(m, 0x2c8, 0xffffffff);                      /* DP_WRITE_MASK */
    write_reg(m, 0x2d0, 0x00020202);                      /* DP_PIX_WIDTH: 8 bpp */
    write_reg(m, 0x2a8, 63 << 16);                        /* SC_LEFT_RIGHT */
    write_reg(m, 0x2b4, 63 << 16);                        /* SC_TOP_BOTTOM */
    write_reg(m, 0x100, (64 / 8) << 22);                  /* DST_OFF_PITCH */
    write_reg(m, 0x180, ((64 / 8) << 22) | (0x1000 / 8)); /* SRC_OFF_PITCH */
    write_reg(m, 0x1b4, SRC_LINEAR_EN | SRC_8x8x8_BRUSH); /* SRC_CNTL */
    write_reg(m, 0x2d8, 0x00000300);                      /* DP_SRC: the blit source */
    write_reg(m, 0x2d4, 0x00070003);                      /* DP_MIX: S */
    write_reg(m, 0x18c, 0);                               /* SRC_Y_X */
    write_reg(m, 0x10c, 0);                               /* DST_Y_X */
    write_reg(m, 0x118, (16 << 16) | 8);                  /* DST_HEIGHT_WIDTH */
    fifo_run(m);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 16; x++) {
            uint8_t want = brush ? (0x40 + (y * 8) + (x & 7)) : (0x40 + (y * 16) + x);

            if ((m->svga.vram[(y * 64) + x] != want) && !wrong++)
                fprintf(stderr, "8x8x8 brush, chip %u: at %d,%d %02x, not %02x\n", c, x, y, m->svga.vram[(y * 64) + x], want);
        }
    }
    CHECK(!wrong, "8x8x8 brush, chip %u: %d pixels wrong", c, wrong);
    card_close(m);
}

static void
brush_8x8x8_tests(void)
{
    static const struct {
        const mach64_chip_t *chip;
        int                  brush;
    } chips[] = {
        { &mach64vt_chip,   0 },
        { &mach64vt3_chip,  1 },
        { &rage_chip,       0 },
        { &rage2c_chip,     1 },
        { &ragepro_gb_chip, 1 },
    };

    for (unsigned c = 0; c < sizeof(chips) / sizeof(chips[0]); c++)
        brush_8x8x8_blit(c, chips[c].chip, chips[c].brush);
}

/* The overlay's screen lines as the next draws' target, the source written as dwords at 0. */
static mach64_t *
overlay_card(const mach64_chip_t *chip, bitmap_t **bitmap)
{
    mach64_t *mach64 = card_create();

    *bitmap = calloc(1, sizeof(bitmap_t));
    if (!*bitmap) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    for (int y = 0; y < OVERLAY_H; y++)
        (*bitmap)->line[y] = overlay_screen[y];
    monitors[0].target_buffer = *bitmap;
    monitor_index_global      = 0;
    mach64->chip              = chip;
    return mach64;
}

static void
overlay_card_close(mach64_t *mach64, bitmap_t *bitmap)
{
    monitors[0].target_buffer = NULL;
    free(bitmap);
    card_close(mach64);
}

/* The blender takes the top five bits of the fraction: at a step of C40h a pixel's alpha is 18h of 20h, where eight
   bits would weigh C4h of 100h. */
static void
overlay_weight_test(void)
{
    static const int luma[4] = { 0x20, 0x60, 0xa0, 0xe0 };
    uint32_t         want[OVERLAY_W];

    overlay_draw_yuv(&rage2p_chip, overlay_grey, SCALE_VERT_MODE, 0x0c401000);
    for (int x = 0; x < OVERLAY_W; x++) {
        const int acc   = (x * 0xc40 < (3 << 12)) ? (x * 0xc40) : (3 << 12);
        const int h     = acc >> 12;
        const int alpha = (acc >> 7) & 0x1f;
        const int y     = ((luma[h] * (32 - alpha)) + (luma[(h < 3) ? (h + 1) : 3] * alpha) + 16) >> 5;

        want[x] = y2r_reference(0, y, 0x80, 0x80);
    }
    overlay_check("GT-B", "five-bit weights", 0, want);
}

/* An RGB565 pixel as the overlay shows it: each channel's top bits repeated below it with SCALE_PIX_EXPAND set, zero
   low bits without. */
static uint32_t
overlay_rgb565(uint16_t pixel, int expand)
{
    const uint32_t r = (uint32_t) (pixel >> 11) << 3;
    const uint32_t g = (uint32_t) ((pixel >> 5) & 0x3f) << 2;
    const uint32_t b = (uint32_t) (pixel & 0x1f) << 3;

    return expand ? (((r | (r >> 5)) << 16) | ((g | (g >> 6)) << 8) | (b | (b >> 5))) : ((r << 16) | (g << 8) | b);
}

/* OVERLAY_SCALE_CNTL's SCALE_PIX_EXPAND (VT/RAGE RRG 5-8): a 15 or 16-bit source widens each channel with zero low
   bits, or with the bit set ("dynamic range correct") its top bits repeated below them. */
static void
overlay_widen_tests(void)
{
    static const struct {
        int      format;
        uint16_t pixel;
        uint32_t zero;
        uint32_t repeat;
    } cases[] = {
        { 3, 0x0200, 0x008000, 0x008400 }, /* green 16 of 31 */
        { 3, 0x7fff, 0xf8f8f8, 0xffffff },
        { 4, 0x0400, 0x008000, 0x008200 }, /* green 32 of 63 */
        { 4, 0xffff, 0xf8fcf8, 0xffffff }
    };
    static const struct {
        const mach64_chip_t *chip;
        const char          *name;
    } cards[] = { { &mach64vt2_chip, "VT2" }, { &rage2p_chip, "GT-B" } };

    for (size_t c = 0; c < (sizeof(cases) / sizeof(cases[0])); c++)
        for (size_t k = 0; k < (sizeof(cards) / sizeof(cards[0])); k++)
            for (int expand = 0; expand < 2; expand++) {
                uint32_t source[(OVERLAY_SRC_H + 1) * (OVERLAY_PITCH / 2)];
                uint32_t want[OVERLAY_W];
                char     name[64];

                for (size_t i = 0; i < (sizeof(source) / sizeof(source[0])); i++)
                    source[i] = cases[c].pixel * 0x10001u;
                for (int x = 0; x < OVERLAY_W; x++)
                    want[x] = expand ? cases[c].repeat : cases[c].zero;
                overlay_draw(cards[k].chip, cases[c].format, source, (int) (sizeof(source) / 4), 0, expand ? SCALE_PIX_EXPAND : 0, 0x10001000);
                snprintf(name, sizeof(name), "type %d pixel %04Xh, SCALE_PIX_EXPAND %s", cases[c].format, cases[c].pixel, expand ? "set" : "clear");
                overlay_check(cards[k].name, name, 0, want);
            }
}

/* OVERLAY_KEY_CNTL: the graphics key on the frame buffer's pixel as stored (here 16 bpp, its row the display line's),
   the video key on the scaled pixel, and OVERLAY_CMP_MIX's 16 functions of the two; the GT-B's mixer, bit 8 alone,
   the graphics key or both, its video key in the source's 15 or 16 bits. Each under both SCALE_PIX_EXPAND settings,
   the source's top bits set so that the two widenings differ. */
static void
overlay_key_tests(void)
{
    /* by function, whether the overlay shows with the graphics key matched (g) and the video key matched (v) */
    static const uint8_t shows[16] = { 0xc, 0x0, 0xf, 0x3, 0x5, 0x6, 0x9, 0xa, 0x7, 0xd, 0xb, 0xe, 0x8, 0x2, 0x4, 0x1 };

    for (int expand = 0; expand < 2; expand++)
        for (int gtb = 0; gtb < 2; gtb++)
            for (int fn = 0; fn < (gtb ? 2 : 16); fn++) {
                bitmap_t *bitmap;
                mach64_t *m = overlay_card(gtb ? &rage2p_chip : &mach64vt2_chip, &bitmap);

                /* RGB565 source: pixel x of every line 8410h | 0841h * x, the video key the colour of pixel 1 */
                for (int x = 0; x < OVERLAY_W; x++)
                    for (int y = 0; y < OVERLAY_H; y++)
                        vram_write(m, 16, (uint32_t) (y * OVERLAY_PITCH + x) * 2, 0x8410u | (0x0841u * (uint32_t) x));
                /* the frame: 16 bpp at 8000h, 8 pixels a row, 1234h where the graphics key matches: row r's pixel r, and
                   pixel 1, where the video key matches too; the overlay from display line 2, its line y on the frame's row
                   y + 2 */
                m->svga.bpp           = 16;
                m->svga.rowoffset     = 2;
                m->svga.memaddr_latch = 0x8000 / 4;
                for (int r = 0; r < OVERLAY_W; r++)
                    for (int x = 0; x < OVERLAY_W; x++)
                        vram_write(m, 16, 0x8000 + (uint32_t) (r * 8 + x) * 2, ((x == r) || (x == 1)) ? 0x1234 : 0x5678);
                for (int y = 0; y < OVERLAY_H; y++)
                    bitmap->line[y + 2] = overlay_screen[y];
                m->svga.overlay.pitch           = OVERLAY_PITCH;
                m->svga.overlay_latch.cur_xsize = OVERLAY_W;
                m->scaler_format                = 4;
                m->scaler_height_width          = (OVERLAY_W << 16) | OVERLAY_H;
                m->overlay_scale_cntl           = expand ? SCALE_PIX_EXPAND : 0;
                m->overlay_scale_inc            = 0x10001000;
                m->overlay_graphics_key_clr     = 0x1234;
                m->overlay_graphics_key_msk     = 0xffff;
                m->overlay_video_key_clr        = gtb ? 0x8c51 : overlay_rgb565(0x8c51, expand);
                m->overlay_video_key_msk        = gtb ? 0xffff : 0xffffff;
                /* graphics and video keys "equal" (5), the mix function in 11:8, the GT-B's bit 8 */
                m->overlay_key_cntl = 0x55 | ((uint32_t) (gtb ? (fn << 8) : (fn << 8)));
                for (int y = 0; y < OVERLAY_H; y++) {
                    for (int x = 0; x < OVERLAY_W; x++)
                        overlay_screen[y][x] = 0x00abcdef;
                    mach64_overlay_draw(&m->svga, y + 2);
                    for (int x = 0; x < OVERLAY_W; x++) {
                        const int      g    = (x == (y + 2)) || (x == 1);
                        const int      v    = x == 1;
                        const int      mix  = gtb ? (fn ? 0xc : 0x0) : fn;
                        const uint32_t want = ((shows[mix] >> (g * 2 + v)) & 1) ? overlay_rgb565((uint16_t) (0x8410u | (0x0841u * (uint32_t) x)), expand) : 0x00abcdef;

                        CHECK((overlay_screen[y][x] & 0xffffff) == want, "%s overlay keys, function %X, SCALE_PIX_EXPAND %d: pixel %d,%d is %06x, not %06x",
                              gtb ? "GT-B" : "VT2", fn, expand, x, y, overlay_screen[y][x] & 0xffffff, want);
                    }
                }
                overlay_card_close(m, bitmap);
            }
}

/* YUV12 and YUV9 are planar from the Rage Pro on (PRG-215R3 8.6): Y a byte a pixel, U and V a byte each of 2 x 2 or
   4 x 4 pixels, their planes at SCALER_BUF0_OFFSET_U and _V, a half or a quarter of the Y plane's pitch. The VT's
   come through the host aperture's packing, which is not modelled, and show nothing. */
static void
planar_overlay_tests(void)
{
    static const struct {
        const mach64_chip_t *chip;
        const char          *name;
        int                  shows;
    } cards[] = { { &ragexl_chip, "Rage XL", 1 }, { &ragepro_gb_chip, "Rage Pro", 1 }, { &mach64vt2_chip, "VT2", 0 } };

    for (size_t c = 0; c < sizeof(cards) / sizeof(cards[0]); c++)
        for (int format = 0x9; format <= 0xa; format++) {
            const int sh = (format == 0x9) ? 2 : 1;
            bitmap_t *bitmap;
            mach64_t *m = overlay_card(cards[c].chip, &bitmap);

            m->scaler_format                = format;
            m->overlay_base                 = 0x100;
            m->svga.overlay.pitch           = 8;
            m->svga.overlay_latch.cur_xsize = 4;
            m->scaler_height_width          = (4 << 16) | 8;
            m->overlay_scale_cntl           = SCALE_REPLICATE;
            m->overlay_scale_inc            = 0x10002000; /* every other line, so that a quarter's pitch shows */
            m->overlay_key_cntl             = (cards[c].chip->overlay == MACH64_OVERLAY_GTB) ? 0x111 : 0x200;
            m->rp.blk1[RP1_SCALER_BUF0_OFFSET_U >> 2] = 0x1000;
            m->rp.blk1[RP1_SCALER_BUF0_OFFSET_V >> 2] = 0x2000;
            for (unsigned y = 0; y < 8; y++)
                for (unsigned x = 0; x < 4; x++) {
                    m->svga.vram[0x100 + y * 8 + x]                           = (uint8_t) (20 + y * 4 + x);
                    m->svga.vram[0x1000 + (y >> sh) * (8 >> sh) + (x >> sh)] = (uint8_t) (80 + (x >> sh) * 10 + (y >> sh) * 8);
                    m->svga.vram[0x2000 + (y >> sh) * (8 >> sh) + (x >> sh)] = (uint8_t) (140 + (x >> sh) * 10 + (y >> sh) * 8);
                }
            for (unsigned y = 0; y < 4; y++) {
                const unsigned r = 2 * y; /* the source's row */

                for (unsigned x = 0; x < OVERLAY_W; x++)
                    overlay_screen[y][x] = 0x123456;
                mach64_overlay_draw(&m->svga, (int) y);
                for (unsigned x = 0; x < 4; x++) {
                    const uint32_t want = cards[c].shows ? y2r_reference(0, 20 + r * 4 + x, 80 + (x >> sh) * 10 + (r >> sh) * 8, 140 + (x >> sh) * 10 + (r >> sh) * 8)
                                                         : 0x123456;

                    CHECK((overlay_screen[y][x] & 0xffffff) == want, "%s overlay type %Xh, pixel %u,%u: %06x, not %06x", cards[c].name, format, x, y,
                          overlay_screen[y][x] & 0xffffff, want);
                }
            }
            overlay_card_close(m, bitmap);
        }
}

/* The cursor's display line: 2 bits a pixel, four to a byte from bit 0 up, or two to a byte in its low nibble in a
   packed 4 bpp mode; 0 CUR_CLR0, 1 CUR_CLR1, 2 the screen, 3 the screen inverted. Its pixels from CUR_HORZ_OFF on are
   shown, the first at CUR_HORZ_POSN, and the line after it is a row of the cursor on. */
static void
cursor_tests(void)
{
    static uint32_t screen[128]; /* a line the 64 pixels of the cursor fit in */

    for (int packed = 0; packed < 2; packed++) {
        bitmap_t *bitmap;
        mach64_t *m    = overlay_card(&rage2p_chip, &bitmap);
        svga_t   *svga = &m->svga;
        uint32_t  want[128];

        m->cur_clr0                    = 0x10203000;
        m->cur_clr1                    = 0x40506000;
        svga->packed_4bpp              = packed;
        svga->hwcursor_latch.x         = 3;
        svga->hwcursor_latch.xoff      = 1;
        svga->hwcursor_latch.cur_xsize = 64;
        svga->hwcursor_latch.addr      = 0x400;
        if (packed) { /* codes 1, 0, 1 and 3 in the bytes' low nibbles: the first, CUR_HORZ_OFF's, hidden */
            svga->vram[0x400] = 0xf0 | (0 << 2) | 1;
            svga->vram[0x401] = 0xf0 | (3 << 2) | 1;
        } else
            svga->vram[0x400] = (3 << 6) | (1 << 4) | (0 << 2) | 1;
        bitmap->line[0] = screen;
        for (int x = 0; x < 128; x++)
            screen[x] = 0x00abcdef;
        mach64_int_hwcursor_draw(svga, 0);
        for (int x = 0; x < 128; x++) /* left of the cursor, its hidden pixel 0 and past it, and the colour 0 of the rest */
            want[x] = ((x >= 6) && (x < 66)) ? 0x102030 : 0x00abcdef;
        want[3] = 0x102030;
        want[4] = 0x405060;
        want[5] = 0x00543210;
        for (int x = 0; x < 128; x++)
            CHECK(screen[x] == want[x], "%s: pixel %d is %06x, not %06x", packed ? "packed cursor" : "cursor", x, screen[x], want[x]);
        CHECK(svga->hwcursor_latch.addr == (packed ? 0x420u : 0x410u), "cursor row %s: %x", packed ? "packed" : "", svga->hwcursor_latch.addr);
        overlay_card_close(m, bitmap);
    }
}

int
main(void)
{
    key_tests();
    draw_tests();
    host_data_cut_tests();
    extended_raw_format_tests();
    brush_8x8x8_tests();
    planar_overlay_tests();
    overlay_weight_test();
    overlay_widen_tests();
    overlay_key_tests();
    cursor_tests();
    gui_engine_tests();
    composite_tests();
    overlay_tests();
    for (int profile = 0; profile < 3; profile++)
        timing_fifo_tests(profile);
    timing_clock_tests();
    timing_cost_tests();
    engine_reset_tests();

    if (failures) {
        fprintf(stderr, "Mach64 draw engine: %d checks failed\n", failures);
        return 1;
    }
    printf("Mach64 draw engine: all checks passed\n");
    return 0;
}
