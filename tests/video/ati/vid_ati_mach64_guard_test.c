/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of what reads and writes a Rage Pro's video memory while
 *          the triangle pipeline holds triangles outside it: each sees the
 *          triangles drawn before it, and what it writes lands after them.
 *          The FIFO thread and the threads that draw are real.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdlib.h>
#include <string.h>
#include "../../../src/video/ati/vid_ati_mach64.h"
#include "vid_ati_mach64_card_host.h"

#define BLK0 0x400u

#define PITCH     128u /* bytes a row: 64 pixels of 16 bits */
#define OTHER     0x100000u
#define ELSEWHERE 0x140000u
#define TEXTURE   0x180000u
#define LOW_TEXTURE 0x8000u /* one the VGA window reaches */
#define TABLE     0x1000u /* bus master descriptors, and a block they move */
#define BLOCK     0x2000u
#define AGP_TEX   0x4000u
#define AGP_TEX2  0x6000u
#define WHITE     0xffffu
#define GROUND    0x5a5au
#define INK       0x1234u

#define Z_ENABLE (1u << 0)
#define Z_WRITE  (1u << 8)

#define FCN_SCALE   (1u << 6)
#define FCN_TEXTURE (2u << 6)
#define FCN_SHADE   (3u << 6)

#define SRC_3D_DATA 0x00000500u
#define SRC_INK     0x00000100u

static int failures;

static void
reg(mach64_t *m, uint32_t addr, uint32_t val)
{
    mach64_ext_writel(BLK0 | addr, val, m);
}

/* Waits for the FIFO thread to have taken every write, reading nothing of the card. */
static void
drain(mach64_t *m)
{
    while ((m->fifo_write_idx != m->fifo_read_idx) || m->blitter_busy)
        mach64_wake_fifo_thread(m);
}

static uint16_t
word(const mach64_t *m, uint32_t addr)
{
    uint16_t v;

    memcpy(&v, m->svga.vram + addr, 2);
    return v;
}

/* Video memory once every triangle is there. */
static uint16_t
landed(mach64_t *m, uint32_t addr)
{
    mach64_gfx3d_synchronize(m->gfx3d);
    return word(m, addr);
}

static mach64_t *the_card;

/* The card as its reset leaves it but for a state to draw with and the ground in its memory. */
static mach64_t *
ready(mach64_t *m)
{
    for (uint32_t i = 0; i < m->svga.vram_max; i += 2) {
        const uint16_t ground = GROUND;

        memcpy(m->svga.vram + i, &ground, 2);
    }
    reg(m, 0x100, (64u / 8) << 22);          /* DST_OFF_PITCH */
    reg(m, 0x130, 3);                        /* DST_CNTL: right and down */
    reg(m, 0x2a8, 63u << 16);                /* SC_LEFT_RIGHT */
    reg(m, 0x2b4, 63u << 16);                /* SC_TOP_BOTTOM: what is held ends before LOW_TEXTURE */
    reg(m, 0x2c8, 0xffffffffu);              /* DP_WRITE_MASK */
    reg(m, 0x2d0, 0x40040444u);              /* DP_PIX_WIDTH: 565 */
    reg(m, 0x2d4, 0x00070007u);              /* DP_MIX: the source */
    reg(m, 0x2d8, SRC_3D_DATA);              /* DP_SRC */
    reg(m, 0x14c, 0);                        /* Z_CNTL */
    reg(m, 0x1fc, FCN_SHADE);                /* SCALE_3D_CNTL */
    reg(m, 0x150, 4u << 8);                  /* ALPHA_TST_CNTL */
    reg(m, 0x374, 0);                        /* TEX_CNTL */
    reg(m, 0x370, 0x03333333u);              /* TEX_SIZE_PITCH: 8x8 */
    return m;
}

/* A card of memory MB, 0 for the board's default, made ready. */
static mach64_t *
new_card(int memory)
{
    mach64_t *m;

    memset(&card_host, 0, sizeof(card_host));
    card_host.board          = &mach64ragepro_device;
    card_host.render_threads = 4;
    card_host.memory         = memory;
    m                        = mach64ragepro_device.init(&mach64ragepro_device);
    return ready(m);
}

/* The card of the board's default memory. One is made: a host GPU takes long to start. */
static mach64_t *
card(void)
{
    mach64_t *m = the_card;

    if (!m) {
        the_card = new_card(0);
        return the_card;
    }
    drain(m);
    mach64_reset(m);
    card_host.agp_plain = 0;
    card_host.agp_shift = 0;
    return ready(m);
}

static uint32_t
bits(float f)
{
    uint32_t v;

    memcpy(&v, &f, 4);
    return v;
}

/* Draws a square of 16x16 pixels of a colour, one texel to a pixel of a texture of 8x8, with its top row at row y. */
static void
square_of(mach64_t *m, uint32_t y, uint32_t argb)
{
    static const uint32_t corners[2][3][2] = {
        { { 0, 0 },  { 16, 0 },  { 0, 16 } },
        { { 16, 0 }, { 16, 16 }, { 0, 16 } }
    };

    for (int k = 0; k < 2; k++) {
        for (uint32_t i = 0; i < 3; i++) {
            const uint32_t vertex = RP1_SETUP_FIRST + i * 0x20;

            mach64_ext_writel(vertex + 0x00, bits((float) corners[k][i][0] / 8.0f), m);
            mach64_ext_writel(vertex + 0x04, bits((float) corners[k][i][1] / 8.0f), m);
            mach64_ext_writel(vertex + 0x08, bits(1.0f), m);
            mach64_ext_writel(vertex + 0x0c, 0, m);
            mach64_ext_writel(vertex + 0x10, 0, m);
            mach64_ext_writel(vertex + 0x14, argb, m);
            mach64_ext_writel(vertex + 0x18, ((corners[k][i][0] * 4) << 16) | ((corners[k][i][1] + y) * 4), m);
        }
        mach64_ext_writel(RP1_SETUP_FIRST + 0x1c, bits(1.0f / 256.0f), m);
    }
}

static void
square(mach64_t *m, uint32_t y)
{
    square_of(m, y, 0xffffffffu);
    drain(m);
}

static void
check(const char *what, uint32_t is, uint32_t want)
{
    if (is != want) {
        printf("FAIL %s: %08x, not %08x\n", what, is, want);
        failures++;
    }
}

/* The CPU's reads through the apertures and the VGA window. */

static uint32_t
linear_read_b(mach64_t *m)
{
    return m->linear_mapping.read_b(0, m->linear_mapping.priv);
}

static uint32_t
linear_read_w(mach64_t *m)
{
    return m->linear_mapping.read_w(0, m->linear_mapping.priv);
}

static uint32_t
linear_read_l(mach64_t *m)
{
    return m->linear_mapping.read_l(0, m->linear_mapping.priv);
}

static uint32_t
be_read_l(mach64_t *m)
{
    return m->linear_mapping_big_endian.read_l(0, m->linear_mapping_big_endian.priv);
}

static uint32_t
vga_read_b(mach64_t *m)
{
    return m->svga.mapping.read_b(0xa0000, m->svga.mapping.priv);
}

static uint32_t
vga_read_w(mach64_t *m)
{
    return m->svga.mapping.read_w(0xa0000, m->svga.mapping.priv);
}

static uint32_t
vga_read_l(mach64_t *m)
{
    return m->svga.mapping.read_l(0xa0000, m->svga.mapping.priv);
}

/* The window's small apertures. */
static void
small_apertures(mach64_t *m)
{
    m->config_cntl |= 4;
    mach64_updatemapping(m);
}

static uint32_t
small_read_b(mach64_t *m)
{
    small_apertures(m);
    return vga_read_b(m);
}

static uint32_t
small_read_w(mach64_t *m)
{
    small_apertures(m);
    return vga_read_w(m);
}

static uint32_t
small_read_l(mach64_t *m)
{
    small_apertures(m);
    return vga_read_l(m);
}

/* Stores at addr, below 64K, of what makes the word there INK, or where it says so one byte of it 34h. */

static void
linear_write_b(mach64_t *m, uint32_t addr)
{
    m->linear_mapping.write_b(addr, 0x34, m->linear_mapping.priv);
}

static void
linear_write_w(mach64_t *m, uint32_t addr)
{
    m->linear_mapping.write_w(addr, INK, m->linear_mapping.priv);
}

static void
linear_write_l(mach64_t *m, uint32_t addr)
{
    m->linear_mapping.write_l(addr, (INK << 16) | INK, m->linear_mapping.priv);
}

static void
be_write_l(mach64_t *m, uint32_t addr)
{
    m->linear_mapping_big_endian.write_l(addr, 0x34123412u, m->linear_mapping_big_endian.priv);
}

static void
yuv_aperture_y(mach64_t *m, uint32_t addr)
{
    m->scaler_yuv_aper = 0x40 | 0x20;
    m->linear_mapping.write_l(addr >> 1, (INK << 16) | INK, m->linear_mapping.priv);
}

/* The bytes U and V go to are the second word's. */
static void
yuv_aperture_u(mach64_t *m, uint32_t addr)
{
    m->scaler_yuv_aper = 0x80 | 0x20;
    m->linear_mapping.write_l(addr >> 2, 0x34343434u, m->linear_mapping.priv);
}

static void
yuv_aperture_v(mach64_t *m, uint32_t addr)
{
    m->scaler_yuv_aper = 0xc0 | 0x20;
    m->linear_mapping.write_l(addr >> 2, 0x34343434u, m->linear_mapping.priv);
}

static void
vga_write_b(mach64_t *m, uint32_t addr)
{
    m->svga.mapping.write_b(0xa0000 + addr, 0x34, m->svga.mapping.priv);
}

static void
vga_write_b_fast(mach64_t *m, uint32_t addr)
{
    m->svga.fb_only = 1;
    m->svga.fast    = 1;
    m->svga.mapping.write_b(addr, 0x34, m->svga.mapping.priv);
}

static void
vga_write_w(mach64_t *m, uint32_t addr)
{
    m->svga.mapping.write_w(0xa0000 + addr, INK, m->svga.mapping.priv);
}

static void
vga_write_l(mach64_t *m, uint32_t addr)
{
    m->svga.mapping.write_l(0xa0000 + addr, (INK << 16) | INK, m->svga.mapping.priv);
}

/* The window's second half is paged apart: both halves show memory as it lies. */
static void
small_write_b(mach64_t *m, uint32_t addr)
{
    small_apertures(m);
    m->bank_w[1] = 0x8000 << 2;
    vga_write_b(m, addr);
}

static void
small_write_w(mach64_t *m, uint32_t addr)
{
    small_apertures(m);
    m->bank_w[1] = 0x8000 << 2;
    vga_write_w(m, addr);
}

static void
small_write_l(mach64_t *m, uint32_t addr)
{
    small_apertures(m);
    m->bank_w[1] = 0x8000 << 2;
    vga_write_l(m, addr);
}

/* The bus master: a descriptor of a dword between BLOCK of system memory and video memory. */
static void
descriptor(mach64_t *m, uint32_t frame_buffer)
{
    const uint32_t d[4]  = { frame_buffer, BLOCK, 4u | (1u << 31), 0 };
    const uint32_t value = (INK << 16) | INK;

    memcpy(card_host.system_memory + TABLE, d, sizeof(d));
    memcpy(card_host.system_memory + BLOCK, &value, 4);
    m->rp.gui_table = TABLE;
}

static void
bm_to_frame_buffer(mach64_t *m, uint32_t addr)
{
    descriptor(m, addr);
    mach64_ragepro_gui_copy(m, 0);
}

static void
bm_gui_run(mach64_t *m, uint32_t addr)
{
    descriptor(m, addr);
    mach64_ragepro_gui_master(m);
}

static uint32_t
block_word(void)
{
    uint16_t v;

    memcpy(&v, card_host.system_memory + BLOCK, 2);
    return v;
}

static uint32_t
bm_to_host(mach64_t *m)
{
    descriptor(m, 0);
    mach64_ragepro_gui_copy(m, 1);
    return block_word();
}

/* A copy to the host of 8 bytes from 2 before the end of video memory, which wrap to its start, the square's. The copy
   keeps the source's byte offset: the bytes go to BLOCK + 2 on, video memory's first word to BLOCK + 4. */
static uint32_t
bm_to_host_wrapping(mach64_t *m)
{
    const uint32_t d[4] = { m->vram_mask - 1, BLOCK, 8u | (1u << 31), 0 };
    uint16_t       v;

    memcpy(card_host.system_memory + TABLE, d, sizeof(d));
    m->rp.gui_table = TABLE;
    mach64_ragepro_gui_copy(m, 1);
    memcpy(&v, card_host.system_memory + BLOCK + 4, 2);
    return v;
}

static uint32_t
bm_system(mach64_t *m)
{
    descriptor(m, 0);
    mach64_ragepro_system_master(m, TABLE | 1);
    return block_word();
}

static const struct {
    const char *what;
    void (*store)(mach64_t *m, uint32_t addr);
    uint32_t at;   /* the word it changes, from addr */
    uint16_t want; /* the word white before it */
} stores[] = {
    { "linear aperture byte write",           linear_write_b,     0, 0xff34 },
    { "linear aperture word write",           linear_write_w,     0, INK    },
    { "linear aperture dword write",          linear_write_l,     2, INK    },
    { "big-endian aperture write",            be_write_l,         0, INK    },
    { "YUV aperture, Y",                      yuv_aperture_y,     0, INK    },
    { "YUV aperture, U",                      yuv_aperture_u,     2, 0x34ff },
    { "YUV aperture, V",                      yuv_aperture_v,     2, 0xff34 },
    { "VGA window byte write",                vga_write_b,        0, 0xff34 },
    { "VGA window byte write, linear",        vga_write_b_fast,   0, 0xff34 },
    { "VGA window word write",                vga_write_w,        0, INK    },
    { "VGA window dword write",               vga_write_l,        2, INK    },
    { "small aperture byte write",            small_write_b,      0, 0xff34 },
    { "small aperture word write",            small_write_w,      0, INK    },
    { "small aperture dword write",           small_write_l,      2, INK    },
    { "bus master copy to the frame buffer",  bm_to_frame_buffer, 2, INK    },
    { "bus master run into the frame buffer", bm_gui_run,         2, INK    },
};

/* The engines that draw in memory. */

static void
ink(mach64_t *m)
{
    reg(m, 0x2c4, INK); /* DP_FRGD_CLR */
    reg(m, 0x2d8, SRC_INK);
}

static uint32_t
engine_fill(mach64_t *m)
{
    ink(m);
    reg(m, 0x10c, 0);               /* DST_Y_X */
    reg(m, 0x118, (4u << 16) | 4u); /* DST_HEIGHT_WIDTH */
    drain(m);
    return landed(m, 0);
}

static uint32_t
engine_line(mach64_t *m)
{
    ink(m);
    reg(m, 0x10c, 0);
    reg(m, 0x124, 0);                  /* DST_BRES_ERR */
    reg(m, 0x128, 0);                  /* DST_BRES_INC */
    reg(m, 0x12c, (uint32_t) -2 & 0x3ffff); /* DST_BRES_DEC */
    reg(m, 0x120, 4);                  /* DST_BRES_LNTH */
    drain(m);
    return landed(m, 0);
}

/* Copies the square's corner below it. */
static uint32_t
engine_copy(mach64_t *m)
{
    reg(m, 0x2d8, 0x00000300u); /* DP_SRC: video memory */
    reg(m, 0x180, (64u / 8) << 22); /* SRC_OFF_PITCH */
    reg(m, 0x18c, 0);               /* SRC_Y_X */
    reg(m, 0x198, (4u << 16) | 4u); /* SRC_HEIGHT1_WIDTH1 */
    reg(m, 0x1b4, 0);               /* SRC_CNTL */
    reg(m, 0x10c, 32);              /* DST_Y_X */
    reg(m, 0x118, (4u << 16) | 4u);
    drain(m);
    return landed(m, 32 * PITCH);
}

/* A fill that waits for host data, with a triangle between it and its data. */
static uint32_t
engine_host_data(mach64_t *m)
{
    reg(m, 0x2d8, 0x00000200u); /* DP_SRC: host data */
    reg(m, 0x10c, 0);
    reg(m, 0x118, (2u << 16) | 1u);
    square(m, 0);
    check("a triangle held while host data is waited for", (uint32_t) mach64_gfx3d_holds(m->gfx3d), 1);
    reg(m, 0x200, (INK << 16) | INK);
    drain(m);
    return landed(m, 0);
}

static uint32_t
engine_brush(mach64_t *m)
{
    ink(m);
    reg(m, 0x180, (64u / 8) << 22);
    reg(m, 0x1b4, SRC_8x8x8_BRUSH);
    reg(m, 0x10c, 64);
    reg(m, 0x118, (1u << 16) | 1u);
    drain(m);
    return m->accel.pattern_clr8x8[0][0];
}

/* The context at the start of memory, the square's first row: its mask. */
static uint32_t
engine_context(mach64_t *m)
{
    const uint32_t chunks = (uint32_t) (m->vram_size << 20) >> 8;

    reg(m, 0x32c, (1u << 16) | (chunks - 1)); /* CONTEXT_LOAD_CNTL: load */
    drain(m);
    return m->context_mask;
}

static void
no_shade(mach64_t *m)
{
    for (uint32_t addr = 0x3c0; addr <= 0x3fc; addr += 4)
        reg(m, addr, 0);
}

static uint32_t
engine_trapezoid(mach64_t *m)
{
    no_shade(m);
    reg(m, 0x130, 3u | (1u << 14)); /* DST_CNTL: TRAP_FILL_DIR */
    reg(m, 0x10c, 0);
    reg(m, 0x124, 0);
    reg(m, 0x128, 0);
    reg(m, 0x12c, 0);
    reg(m, 0x120, (1u << 31) | (8u << 16) | (1u << 15) | 4u);
    drain(m);
    return landed(m, 0);
}

static uint32_t
engine_line_3d(mach64_t *m)
{
    no_shade(m);
    reg(m, 0x10c, 0);
    reg(m, 0x124, 0);
    reg(m, 0x128, 0);
    reg(m, 0x12c, (uint32_t) -2 & 0x3ffff);
    reg(m, 0x120, 4);
    drain(m);
    return landed(m, 0);
}

static void
scaled(mach64_t *m, uint32_t from, uint32_t row)
{
    reg(m, 0x1fc, FCN_SCALE);
    reg(m, 0x1c0, from);    /* SCALE_Y_OFF */
    reg(m, 0x1ec, 64);      /* SCALE_Y_PITCH */
    reg(m, 0x1dc, 8);       /* SCALE_WIDTH */
    reg(m, 0x1e0, 8);       /* SCALE_HEIGHT */
    reg(m, 0x1f0, 0x10000); /* SCALE_X_INC */
    reg(m, 0x1f4, 0x10000); /* SCALE_Y_INC */
    reg(m, 0x3c8, 0);       /* SCALE_HACC */
    reg(m, 0x1f8, 0);       /* SCALE_VACC */
    reg(m, 0x10c, row);
    reg(m, 0x118, (4u << 16) | 4u);
    drain(m);
}

static uint32_t
scaler_write(mach64_t *m)
{
    scaled(m, OTHER, 0);
    return landed(m, 0);
}

static uint32_t
scaler_read(mach64_t *m)
{
    scaled(m, 0, 32);
    return landed(m, 32 * PITCH);
}

/* The display. */

static void
display(mach64_t *m, uint32_t memaddr)
{
    m->crtc_gen_cntl |= 3u << 24;
    m->svga.memaddr   = memaddr;
    m->svga.rowoffset = PITCH / 8;
    m->svga.dispend   = 64;
}

/* The display starts a frame. */
static void
frame(mach64_t *m)
{
    if (m->svga.vsync_callback)
        m->svga.vsync_callback(&m->svga);
}

static uint32_t
scan_out(mach64_t *m)
{
    display(m, 0);
    frame(m);
    check("the shown page marked changed", m->svga.changedvram[0] != 0, 1);
    return word(m, 0);
}

static uint32_t
scan_out_vga(mach64_t *m)
{
    display(m, OTHER);
    m->crtc_gen_cntl &= ~(3u << 24);
    frame(m);
    return word(m, 0);
}

static uint32_t
scan_out_interlaced(mach64_t *m)
{
    display(m, 0);
    m->svga.interlace = 1;
    m->svga.dispend   = 8; /* of the square's rows half, every other one */
    frame(m);
    return word(m, 14 * PITCH);
}

static uint32_t
scan_out_elsewhere(mach64_t *m)
{
    display(m, OTHER);
    frame(m);
    return (uint32_t) mach64_gfx3d_holds(m->gfx3d);
}

static uint32_t
cursor(mach64_t *m)
{
    display(m, OTHER);
    m->svga.hwcursor.ena  = 1;
    m->svga.hwcursor.addr = 0;
    frame(m);
    return word(m, 0);
}

static uint32_t
overlay(mach64_t *m)
{
    display(m, OTHER);
    m->svga.overlay.ena    = 1;
    m->svga.overlay.addr   = 0;
    m->svga.overlay.pitch  = 64;
    m->scaler_format       = 4;
    m->scaler_height_width = (16u << 16) | 16u;
    frame(m);
    return word(m, 0);
}

/* A Rage XL's overlay of three planes, one of them where the square is. */
static uint32_t
overlay_planar(mach64_t *m, uint32_t y, uint32_t u, uint32_t v)
{
    mach64_idct_t *idct = mach64_idct_init();

    display(m, OTHER);
    m->idct                    = idct;
    m->svga.overlay.ena        = 1;
    m->svga.overlay.addr       = y;
    m->svga.overlay.pitch      = 64;
    m->scaler_format           = 0xa;
    m->scaler_height_width     = (16u << 16) | 16u;
    m->rp.blk1[0x1d4 >> 2]     = u;
    m->rp.blk1[0x1d8 >> 2]     = v;
    frame(m);
    m->idct = NULL;
    mach64_idct_close(idct);
    return word(m, 0);
}

static uint32_t
overlay_y(mach64_t *m)
{
    return overlay_planar(m, 0, OTHER, OTHER);
}

static uint32_t
overlay_u(mach64_t *m)
{
    return overlay_planar(m, OTHER, 0, OTHER);
}

static uint32_t
overlay_v(mach64_t *m)
{
    return overlay_planar(m, OTHER, OTHER, 0);
}

static uint32_t
reset(mach64_t *m)
{
    mach64_reset(m);
    return landed(m, 0);
}

static const struct {
    const char *what;
    uint32_t (*act)(mach64_t *m);
    uint32_t want;
} cases[] = {
    { "linear aperture byte read",                linear_read_b,       0xff       },
    { "linear aperture word read",                linear_read_w,       WHITE      },
    { "linear aperture dword read",               linear_read_l,       0xffffffff },
    { "big-endian aperture read",                 be_read_l,           0xffffffff },
    { "VGA window byte read",                     vga_read_b,          0xff       },
    { "VGA window word read",                     vga_read_w,          WHITE      },
    { "VGA window dword read",                    vga_read_l,          0xffffffff },
    { "small aperture byte read",                 small_read_b,        0xff       },
    { "small aperture word read",                 small_read_w,        WHITE      },
    { "small aperture dword read",                small_read_l,        0xffffffff },
    { "bus master copy to the host",              bm_to_host,          WHITE      },
    { "bus master copy to the host, wrapping",    bm_to_host_wrapping, WHITE      },
    { "bus master system transfer to the host",   bm_system,           WHITE      },
    { "2D fill",                                  engine_fill,         INK        },
    { "2D line",                                  engine_line,         INK        },
    { "2D copy",                                  engine_copy,         WHITE      },
    { "2D host data after a triangle",            engine_host_data,    INK        },
    { "2D brush load",                            engine_brush,        0xff       },
    { "context load",                             engine_context,      0xffffffff },
    { "trapezoid",                                engine_trapezoid,    0          },
    { "3D line",                                  engine_line_3d,      0          },
    { "scaler over the square",                   scaler_write,        GROUND     },
    { "scaler from the square",                   scaler_read,         WHITE      },
    { "scan-out",                                 scan_out,            WHITE      },
    { "scan-out of a VGA mode",                   scan_out_vga,        WHITE      },
    { "scan-out of an interlaced mode",           scan_out_interlaced, WHITE      },
    { "held through a scan-out of other memory",  scan_out_elsewhere,  1          },
    { "hardware cursor",                          cursor,              WHITE      },
    { "overlay",                                  overlay,             WHITE      },
    { "overlay of planes, Y",                     overlay_y,           WHITE      },
    { "overlay of planes, U",                     overlay_u,           WHITE      },
    { "overlay of planes, V",                     overlay_v,           WHITE      },
    { "reset",                                    reset,               0          },
};

/* A card that holds a white square over the start of its memory, on ground. */
static mach64_t *
holding(const char *what, uint16_t ground)
{
    mach64_t *m = card();

    for (uint32_t i = 0; i < 0x10000; i += 2)
        memcpy(m->svga.vram + i, &ground, 2);
    square(m, 0);
    if (!mach64_gfx3d_holds(m->gfx3d) || (word(m, 0) != ground)) {
        printf("FAIL %s: the square is not held\n", what);
        failures++;
    }
    return m;
}

static void
access_tests(void)
{
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        /* a context's other dwords are 0, its chain's end */
        mach64_t *m = holding(cases[i].what, (cases[i].act == engine_context) ? 0 : GROUND);

        check(cases[i].what, cases[i].act(m), cases[i].want);
    }
    for (size_t i = 0; i < sizeof(stores) / sizeof(stores[0]); i++) {
        mach64_t *m = holding(stores[i].what, GROUND);

        stores[i].store(m, 0);
        check(stores[i].what, landed(m, stores[i].at), stores[i].want);
        check("beside it", landed(m, 16), WHITE);
    }
}

/* A store over depths that are held, while a square is held elsewhere too, so that they alone go to memory: a square of
   the same depths is drawn only where they are still equal. */
static void
depth_store_tests(void)
{
    for (size_t i = 0; i < sizeof(stores) / sizeof(stores[0]); i++) {
        mach64_t      *m      = card();
        const uint32_t stored = OTHER + stores[i].at;

        reg(m, 0x148, (64u / 8) << 22);                  /* Z_OFF_PITCH: at 0 */
        reg(m, 0x14c, Z_ENABLE | Z_WRITE | (7u << 4));   /* Z_CNTL: always */
        reg(m, 0x100, ((64u / 8) << 22) | (OTHER >> 3)); /* DST_OFF_PITCH */
        square(m, 0);
        reg(m, 0x14c, 0);
        reg(m, 0x100, ((64u / 8) << 22) | (ELSEWHERE >> 3));
        square(m, 0);
        stores[i].store(m, 0);
        reg(m, 0x14c, Z_ENABLE | (3u << 4)); /* equal */
        reg(m, 0x100, ((64u / 8) << 22) | (OTHER >> 3));
        square_of(m, 0, 0);
        drain(m);
        if (landed(m, stored) != WHITE)
            printf("%s, over depths: ", stores[i].what);
        check("a square where a depth was stored", landed(m, stored), WHITE);
        check("and beside it", landed(m, OTHER + 16), 0);
        check("a square held elsewhere", landed(m, ELSEWHERE), WHITE);
    }
}

/* Textures that change between draws that are held. */

/* Waits for the engine to be idle, as a driver does, by GUI_STAT or by a register. */
static void
wait_idle(mach64_t *m, int status)
{
    if (!status) {
        (void) mach64_ext_readl(BLK0 | 0x2d0, m);
        return;
    }
    do
        tsc += 1000000;
    while (mach64_ext_readl(BLK0 | 0x338, m) & 1);
}

static void
textured(mach64_t *m, uint32_t tex_cntl, uint32_t offset)
{
    reg(m, 0x1fc, FCN_TEXTURE | (1u << 24)); /* SCALE_3D_CNTL: the largest map alone */
    reg(m, 0x374, tex_cntl);                 /* TEX_CNTL */
    reg(m, 0x1c0 + 3 * 4, offset);           /* TEX_3_OFF */
}

/* A white texture stored to once the engine is idle: the square before has it as it was, the one after as it is. */
static void
texture_store_tests(void)
{
    for (size_t i = 0; i < sizeof(stores) / sizeof(stores[0]); i++) {
        mach64_t      *m    = card();
        const uint32_t row  = stores[i].at / 2; /* the texel's column, at the row it is drawn in */

        memset(m->svga.vram + LOW_TEXTURE, 0xff, 0x80);
        textured(m, 0, LOW_TEXTURE);
        square(m, 0);
        wait_idle(m, i & 1);
        stores[i].store(m, LOW_TEXTURE);
        square(m, 16);
        if (landed(m, row * 2) != WHITE)
            printf("%s, a texture: ", stores[i].what);
        check("the square before the store", landed(m, row * 2), WHITE);
        if (landed(m, 16 * PITCH + row * 2) != stores[i].want)
            printf("%s, a texture: ", stores[i].what);
        check("the square after it", landed(m, 16 * PITCH + row * 2), stores[i].want);
    }
}

/* A texture at the start of video memory, stored to by a bus master copy that wraps there from the end of it. A board
   of 4 MB: on one of 8 the bus master's register window is at the end. */
static void
wrapping_texture_store_tests(void)
{
    mach64_t *m = new_card(4);
    uint32_t  d[4];

    memset(m->svga.vram, 0xff, 0x80);
    reg(m, 0x100, ((64u / 8) << 22) | (OTHER >> 3)); /* DST_OFF_PITCH */
    textured(m, 0, 0);
    square(m, 0);
    wait_idle(m, 1);
    d[0] = m->vram_mask - 1; /* 2 bytes before the end, as the source's offset, BLOCK + 2, has it */
    d[1] = BLOCK + 2;
    d[2] = 8u | (1u << 31);
    d[3] = 0;
    memcpy(card_host.system_memory + TABLE, d, sizeof(d));
    memset(card_host.system_memory + BLOCK, 0, 16);
    m->rp.gui_table = TABLE;
    mach64_ragepro_gui_copy(m, 0);
    square(m, 16);
    check("the square before a store that wraps to its texture", landed(m, OTHER), WHITE);
    check("the square after it", landed(m, OTHER + 16 * PITCH), 0);
    mach64ragepro_device.close(m);
}

/* The same of AGP memory, which the card does not see stored to. */
static void
agp_store_tests(void)
{
    for (int status = 0; status < 2; status++)
        for (int plain = 0; plain < 2; plain++) {
            mach64_t *m = card();

            memset(card_host.system_memory + AGP_TEX, 0xff, 0x80);
            card_host.agp_plain = plain;
            textured(m, 1u << 20, AGP_TEX); /* TEX_SRC_AGP */
            square(m, 0);
            wait_idle(m, status);
            memset(card_host.system_memory + AGP_TEX, 0, 0x80);
            square(m, 16);
            check("the square before an AGP texture was stored to", landed(m, 0), WHITE);
            check("the square after it", landed(m, 16 * PITCH), 0);
        }
}

/* Textures in AGP memory that is not plain: each is copied where the next one's copy goes. */
static void
agp_copy_tests(void)
{
    mach64_t *m = card();

    memset(card_host.system_memory + AGP_TEX, 0xff, 0x80);
    memset(card_host.system_memory + AGP_TEX2, 0x00, 0x80);
    textured(m, 1u << 20, AGP_TEX); /* TEX_SRC_AGP */
    square(m, 0);
    textured(m, 1u << 20, AGP_TEX2);
    square(m, 16);
    check("the first of two copied AGP textures", landed(m, 0), WHITE);
    check("the second", landed(m, 16 * PITCH), 0);
}

/* A texture in plain AGP memory whose page the GART moves. */
static void
agp_page_tests(void)
{
    mach64_t *m = card();

    memset(card_host.system_memory + AGP_TEX, 0xff, 0x80);
    memset(card_host.system_memory + AGP_TEX2, 0x00, 0x80);
    card_host.agp_plain = 1;
    textured(m, 1u << 20, AGP_TEX);
    square(m, 0);
    card_host.agp_shift = AGP_TEX2 - AGP_TEX;
    square(m, 16);
    check("a texture before its page moved", landed(m, 0), WHITE);
    check("and after", landed(m, 16 * PITCH), 0);
}

/* Fills the texture palette RAM with a word, as a driver does through the scaler, which draws nothing. */
static void
palette(mach64_t *m, uint16_t value)
{
    const uint32_t staging = TEXTURE + 0x8000;

    for (uint32_t i = 0; i < 0x1000; i += 2)
        memcpy(m->svga.vram + staging + i, &value, 2);
    reg(m, 0x2d0, 0x80000003u);
    reg(m, 0x2d8, 0x00000505u);
    reg(m, 0x2c8, 0);
    reg(m, 0x1fc, FCN_SCALE);
    reg(m, 0x374, 0x40800000u);
    reg(m, 0x1c0, staging + 4);
    reg(m, 0x1ec, 0x3fc);
    reg(m, 0x1dc, 0x400);
    reg(m, 0x1e0, 2);
    reg(m, 0x3c8, 0);
    reg(m, 0x1f8, 0x8000);
    reg(m, 0x1f0, 0x200000);
    reg(m, 0x1f4, 0x10000);
    reg(m, 0x118, 0x200001);
    reg(m, 0x2c8, 0xffffffffu);
    reg(m, 0x2d8, SRC_3D_DATA);
    drain(m);
}

/* A VQ texture's codebook read as another type: the triangle before has its own. */
static void
codebook_tests(void)
{
    mach64_t *m = card();

    palette(m, 0x8000); /* black of ARGB1555, red of RGB565 */
    memset(m->svga.vram + TEXTURE, 0, 0x1000);
    textured(m, 1u << 21, TEXTURE); /* TEX_VQ */
    reg(m, 0x2d0, 0x30000004u);
    square(m, 0);
    reg(m, 0x2d0, 0x40000004u);
    square(m, 16);
    check("a triangle of the codebook before it was read as another type", landed(m, 0), 0);
    check("and one after", landed(m, 16 * PITCH) != 0, 1);
}

/* The CPU reads the squares and stores beside them, in the same rows, while the FIFO thread draws them. */
static void
concurrent_tests(void)
{
    mach64_t *m     = card();
    int       wrong = 0;

    for (uint32_t pass = 0; pass < 64; pass++)
        for (uint32_t y = 0; y < 48; y += 16) {
            square_of(m, y, 0xffffffffu);
            for (uint32_t x = 32; x < 64; x++) {
                const uint32_t at = (y + (pass & 15)) * PITCH + x * 2;
                const uint32_t in = m->linear_mapping.read_w(at - 64, m->linear_mapping.priv);

                m->linear_mapping.write_w(at, INK, m->linear_mapping.priv);
                wrong += (in != WHITE) && (in != GROUND);
            }
        }
    drain(m);
    mach64_gfx3d_synchronize(m->gfx3d);
    for (uint32_t y = 0; y < 48; y++)
        for (uint32_t x = 0; x < 64; x++)
            wrong += word(m, y * PITCH + x * 2) != ((x < 16) ? WHITE : ((x < 32) ? GROUND : INK));
    check("pixels wrong of squares drawn and memory stored to at once", (uint32_t) wrong, 0);
}

int
main(void)
{
    for (int i = 0; i < MONITORS_NUM; i++)
        monitors[i].mon_changeframecount = 2;
    ram = card_host.system_memory;
    access_tests();
    depth_store_tests();
    texture_store_tests();
    agp_store_tests();
    agp_copy_tests();
    agp_page_tests();
    codebook_tests();
    concurrent_tests();
    mach64ragepro_device.close(the_card);
    wrapping_texture_store_tests();
    printf("Mach64 guard: %s\n", failures ? "checks failed" : "all checks passed");
    return failures ? 1 : 0;
}
