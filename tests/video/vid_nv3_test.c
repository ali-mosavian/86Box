/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the RIVA 128 (NV3) at register level, through the
 *          rig in vid_nv3_rig.h: the card's probe registers, PMC, PTIMER,
 *          real mode access and instance memory; the extended CRTC and
 *          PRAMDAC registers and the cursor; PFIFO's caches, RAMRO, RAMFC
 *          and DMA pusher; PGRAPH's traps, notifiers, 2D classes and
 *          guest-timed work; and Direct3D 5 triangles (class 17h).
 *          Objects and channels are set up as the NVIDIA-written XFree86
 *          driver (riva_hw.c, LoadStateExt) sets them up.
 *
 *          Run with a group name (card, ramdac, pfifo, pgraph, d3d0) for
 *          one group, or without for all of them.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vid_nv3_rig.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

/* BAR0 */
#define PMC_BOOT_0             0x000000u
#define PMC_INTR_0             0x000100u
#define PMC_INTR_EN_0          0x000140u
#define PMC_INTR_LINE          0x000160u
#define PMC_ENABLE             0x000200u
#define PMC_INTR_PFIFO         (1u << 8)
#define PMC_INTR_PTIMER        (1u << 20)
#define PMC_INTR_VBLANK        (1u << 24)
#define PMC_INTR_SOFT          (1u << 31)
#define PMC_ENABLE_PGRAPH      (1u << 12)
#define PBUS_PCI               0x001800u
#define PFIFO_INTR_0           0x002100u
#define PFIFO_INTR_EN_0        0x002140u
#define PFIFO_RAMHT            0x002210u
#define PFIFO_RAMFC            0x002214u
#define PFIFO_RAMRO            0x002218u
#define PFIFO_RUNOUT_STATUS    0x002400u
#define PFIFO_RUNOUT_PUT       0x002410u
#define PFIFO_RUNOUT_GET       0x002420u
#define PFIFO_CACHES           0x002500u
#define PFIFO_DEVICE           0x002800u
#define PFIFO_CACHE0_PUT       0x003010u
#define PFIFO_CACHE0_PULL0     0x003040u
#define PFIFO_CACHE0_CTX       0x003080u
#define PFIFO_CACHE0_ADDR      0x003100u
#define PFIFO_CACHE0_DATA      0x003104u
#define PFIFO_CACHE1_PUSH0     0x003200u
#define PFIFO_CACHE1_PUSH1     0x003204u
#define PFIFO_CACHE1_PUT       0x003210u
#define PFIFO_CACHE1_STATUS    0x003214u
#define PFIFO_CACHE1_DMA_ST    0x003218u
#define PFIFO_CACHE1_DMA_CTRL  0x003220u
#define PFIFO_CACHE1_DMA_COUNT 0x003224u
#define PFIFO_CACHE1_DMA_GET   0x003228u
#define PFIFO_CACHE1_DMA_TGT   0x00322cu
#define PFIFO_CACHE1_TLB_TAG   0x003230u
#define PFIFO_CACHE1_TLB_PTE   0x003234u
#define PFIFO_CACHE1_PT_INST   0x003238u
#define PFIFO_CACHE1_PULL0     0x003240u
#define PFIFO_CACHE1_PULL1     0x003250u
#define PFIFO_CACHE1_GET       0x003270u
#define PFIFO_CACHE1_CTX       0x003280u
#define PFIFO_CACHE1_ENT_ZX    0x003400u
#define PFIFO_INTR_CACHE_ERROR (1u << 0)
#define PFIFO_INTR_RUNOUT      (1u << 4)
#define PFIFO_INTR_DMA_PUSHER  (1u << 12)
#define PFIFO_INTR_DMA_PTE     (1u << 16)
#define PFIFO_PULL0_HASH_FAIL  (1u << 4)
#define PFIFO_PULL0_SOFTWARE   (1u << 8)
#define PTIMER_INTR            0x009100u
#define PTIMER_INTR_EN         0x009140u
#define PTIMER_CLOCK_DIV       0x009200u
#define PTIMER_CLOCK_MUL       0x009210u
#define PTIMER_TIME_LOW        0x009400u
#define PTIMER_TIME_HIGH       0x009410u
#define PTIMER_ALARM           0x009420u
#define PFB_BOOT_0             0x100000u
#define PFB_CONFIG_0           0x100200u
#define PEXTDEV_STRAPS         0x101000u
#define PGRAPH_DEBUG_0         0x400080u
#define PGRAPH_DEBUG_1         0x400084u
#define PGRAPH_DEBUG_2         0x400088u
#define PGRAPH_DEBUG_3         0x40008cu
#define PGRAPH_INTR            0x400100u
#define PGRAPH_INVALID         0x400104u
#define PGRAPH_INTR_EN         0x400140u
#define PGRAPH_INVALID_EN      0x400144u
#define PGRAPH_CTX_SWITCH      0x400180u
#define PGRAPH_CTX_CONTROL     0x400190u
#define PGRAPH_CTX_USER        0x400194u
#define PGRAPH_CTX_CACHE       0x4001a0u
#define PGRAPH_VALID           0x400508u
#define PGRAPH_MISC32_0        0x40050cu
#define PGRAPH_SRC_CANVAS_MIN  0x400550u
#define PGRAPH_SRC_CANVAS_MAX  0x400554u
#define PGRAPH_DST_CANVAS_MIN  0x400558u
#define PGRAPH_DST_CANVAS_MAX  0x40055cu
#define PGRAPH_PATT_MONO_RGB0  0x400600u
#define PGRAPH_PATT_MONO_A0    0x400604u
#define PGRAPH_PATT_MONO_RGB1  0x400608u
#define PGRAPH_PATT_MONO_A1    0x40060cu
#define PGRAPH_PATT_MONO_BMP0  0x400610u
#define PGRAPH_PATT_MONO_BMP1  0x400614u
#define PGRAPH_ROP             0x400624u
#define PGRAPH_PLANE           0x400628u
#define PGRAPH_SURF_OFFSET     0x400630u
#define PGRAPH_BETA            0x400640u
#define PGRAPH_SURF_PITCH      0x400650u
#define PGRAPH_CTX_SWITCH_B    0x400680u
#define PGRAPH_CTX_SWITCH_I    0x400688u
#define PGRAPH_CLIPRECT_CTRL   0x4006a0u
#define PGRAPH_FIFO            0x4006a4u
#define PGRAPH_SURF_FORMAT     0x4006a8u
#define PGRAPH_STATUS          0x4006b0u
#define PGRAPH_TRAPPED_ADDR    0x4006b4u
#define PGRAPH_TRAPPED_DATA    0x4006b8u
#define PGRAPH_TRAPPED_INST    0x4006bcu
#define PGRAPH_DMA_INTR        0x401100u
#define PGRAPH_DMA_CONTINUE    0x401200u
#define PGRAPH_INTR_INVALID    (1u << 0)
#define PGRAPH_INTR_CTX_SWITCH (1u << 4)
#define PGRAPH_INTR_VBLANK     (1u << 8)
#define PGRAPH_INTR_NOTIFY     (1u << 28)
#define PGRAPH_INVALID_METHOD  (1u << 0)
#define PGRAPH_STATUS_BUSY     (1u << 0)
#define PGRAPH_STATUS_M2MF     (1u << 4)
#define PGRAPH_STATUS_NOTIFY   (1u << 8)
#define PGRAPH_STATUS_DMA      (1u << 16)
#define PRAMDAC_CURSOR_POS     0x680300u
#define PRAMDAC_MPLL           0x680504u
#define PRAMDAC_VPLL           0x680508u
#define PRAMDAC_PLL_SELECT     0x68050cu
#define USER_BASE              0x800000u
#define RAMIN_IN_BAR1          0xc00000u

/* RAMHT objects */
#define CTX_ENGINE    (1u << 23)
#define CLASS_ROP     0x02u
#define CLASS_CLIP    0x05u
#define CLASS_PATTERN 0x06u
#define CLASS_RECT    0x07u
#define CLASS_LIN     0x0au
#define CLASS_GDI     0x0cu
#define CLASS_M2MF    0x0du
#define CLASS_BLIT    0x10u
#define CLASS_D3D0    0x17u

/* Handles the driver binds, and a few more for the classes it does not use. */
#define H_ROP     0x80000000u
#define H_CLIP    0x80000001u
#define H_PATTERN 0x80000002u
#define H_BLIT    0x80000011u
#define H_RECT    0x80000020u
#define H_D3D     0x80000021u
#define H_LIN     0x80000016u

#define PITCH     1024u
#define MB4       (4u << 20)
#define MB8       (8u << 20)

static uint32_t
rd(nv3_rig_t *r, uint32_t offset)
{
    return nv3_rig_read(r, offset, 4);
}

static void
wr(nv3_rig_t *r, uint32_t offset, uint32_t value)
{
    nv3_rig_write(r, offset, value, 4);
}

static void
ramin_write(nv3_rig_t *r, uint32_t offset, uint32_t value)
{
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + offset, value, 4);
}

static uint32_t
ramin_read(nv3_rig_t *r, uint32_t offset)
{
    return nv3_rig_bar1_read(r, RAMIN_IN_BAR1 + offset, 4);
}

/* A RAMHT entry (4 KB table at 0) and the object's first instance words. */
static void
object(nv3_rig_t *r, uint32_t handle, uint32_t cls, uint32_t inst, uint32_t word0, uint32_t word1)
{
    const uint32_t hash = (handle ^ (handle >> 8) ^ (handle >> 16) ^ (handle >> 24)) & 0xff;

    ramin_write(r, hash * 16, handle);
    ramin_write(r, hash * 16 + 4, CTX_ENGINE | (cls << 16) | inst);
    ramin_write(r, inst << 4, word0);
    ramin_write(r, (inst << 4) + 4, word1);
}

/* A DMA object over video memory, base and size multiples of 4 KB. */
static void
dma_object(nv3_rig_t *r, uint32_t inst, uint32_t base, uint32_t size)
{
    ramin_write(r, inst << 4, 0x00010000);
    ramin_write(r, (inst << 4) + 4, size - 1);
    for (uint32_t i = 0; i < size / 4096; i++)
        ramin_write(r, (inst << 4) + 8 + 4 * i, (base + 4096 * i) | 3);
}

static void
method(nv3_rig_t *r, unsigned subchannel, uint32_t mthd, uint32_t data)
{
    wr(r, USER_BASE + subchannel * 0x2000 + mthd, data);
}

static uint32_t
free_count(nv3_rig_t *r)
{
    return nv3_rig_read(r, USER_BASE + 0x10, 2);
}

static uint8_t *
vram(nv3_rig_t *r)
{
    return nv3_rig_vram(r);
}

static uint8_t
px8(nv3_rig_t *r, unsigned x, unsigned y)
{
    return vram(r)[y * PITCH + x];
}

static uint16_t
vram16(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = vram(r);

    return (uint16_t) (bytes[address] | (bytes[address + 1] << 8));
}

static void
vram16_write(nv3_rig_t *r, uint32_t address, uint16_t value)
{
    uint8_t *bytes = vram(r);

    bytes[address]     = (uint8_t) value;
    bytes[address + 1] = (uint8_t) (value >> 8);
}

static uint16_t
px16(nv3_rig_t *r, unsigned x, unsigned y)
{
    return vram16(r, y * PITCH + 2 * x);
}

static void
rect(nv3_rig_t *r, unsigned subchannel, int x, int y, unsigned w, unsigned h)
{
    method(r, subchannel, 0x400, (uint32_t) (y & 0xffff) << 16 | (uint32_t) (x & 0xffff));
    method(r, subchannel, 0x404, h << 16 | w);
}

static void
crtc_write(nv3_rig_t *r, uint8_t index, uint8_t value)
{
    nv3_rig_out(r, 0x3d4, index);
    nv3_rig_out(r, 0x3d5, value);
}

static uint8_t
crtc_read(nv3_rig_t *r, uint8_t index)
{
    nv3_rig_out(r, 0x3d4, index);
    return nv3_rig_in(r, 0x3d5);
}

/* SR06: 57h unlocks the extended CRTC registers, anything else locks them. */
static void
lock(nv3_rig_t *r, uint8_t value)
{
    nv3_rig_out(r, 0x3c4, 6);
    nv3_rig_out(r, 0x3c5, value);
}

/* riva_hw.c LoadStateExt, NV3 path, with every surface at offset 0. format 1, 2, 3: 8, 16, 32 bpp. */
static void
driver_init(nv3_rig_t *r, unsigned format)
{
    wr(r, PMC_INTR_EN_0, 0);
    wr(r, PMC_ENABLE, 0xffff00ff);
    wr(r, PMC_ENABLE, 0xffffffff);

    wr(r, PTIMER_CLOCK_DIV, 8);
    wr(r, PTIMER_CLOCK_MUL, 3);
    wr(r, PTIMER_INTR_EN, 0);
    wr(r, PTIMER_INTR, 0xffffffff);

    wr(r, PFB_CONFIG_0, (PITCH / 32) | (format << 8) | 0x1000);

    wr(r, PFIFO_CACHES, 0);
    wr(r, PFIFO_CACHE1_PUSH0, 0);
    wr(r, PFIFO_CACHE1_PULL0, 0);
    wr(r, PFIFO_CACHE1_PULL1, 0);
    wr(r, PFIFO_CACHE1_PUSH1, 0);
    wr(r, PFIFO_RAMHT, 0);
    wr(r, PFIFO_RAMRO, 0x2000);
    wr(r, PFIFO_RAMFC, 0x2200);
    wr(r, PFIFO_CACHE1_PUT, 0);
    wr(r, PFIFO_CACHE1_GET, 0);
    wr(r, PFIFO_RUNOUT_PUT, 0);
    wr(r, PFIFO_RUNOUT_GET, 0);
    wr(r, PFIFO_RUNOUT_STATUS, 0);
    for (uint32_t i = 0; i < 8; i++)
        wr(r, PFIFO_CACHE1_CTX + 0x10 * i, 0);
    wr(r, PFIFO_INTR_EN_0, 0);
    wr(r, PFIFO_INTR_0, 0xffffffff);
    wr(r, PFIFO_CACHE1_PUSH0, 1);
    wr(r, PFIFO_CACHE1_PULL0, 1);
    wr(r, PFIFO_CACHES, 1);

    wr(r, PGRAPH_DEBUG_0, 0x1230001f);
    wr(r, PGRAPH_DEBUG_1, 0x10113000);
    wr(r, PGRAPH_DEBUG_2, 0x1131f101);
    wr(r, PGRAPH_DEBUG_3, 0x0100f531);
    wr(r, PGRAPH_CTX_SWITCH, 0);
    wr(r, PGRAPH_CTX_USER, 0);
    for (uint32_t i = 0; i < 8; i++)
        wr(r, PGRAPH_CTX_CACHE + 4 * i, 0);
    wr(r, PGRAPH_CLIPRECT_CTRL, 0);
    wr(r, PGRAPH_DMA_INTR, 0xffffffff);
    wr(r, PGRAPH_DMA_CONTINUE, 1);
    wr(r, PGRAPH_CTX_SWITCH_B, 0);
    wr(r, PGRAPH_CTX_SWITCH_I, 0);
    wr(r, PGRAPH_PLANE, 0xffffffff);
    wr(r, PGRAPH_BETA, 0);
    wr(r, PGRAPH_VALID, 0);
    wr(r, PGRAPH_SRC_CANVAS_MIN, 0);
    wr(r, PGRAPH_SRC_CANVAS_MAX, 0xffffffff);
    wr(r, PGRAPH_DST_CANVAS_MIN, 0);
    wr(r, PGRAPH_DST_CANVAS_MAX, 0xffffffff);
    wr(r, PGRAPH_CTX_CONTROL, 0x10010002);
    wr(r, PGRAPH_INTR_EN, 0);
    wr(r, PGRAPH_INVALID_EN, 0);
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_INVALID, 0xffffffff);
    wr(r, PGRAPH_DMA_INTR, 0xffffffff);
    wr(r, PGRAPH_FIFO, 1);
    wr(r, PGRAPH_SURF_FORMAT, 0x1111 * format);
    for (uint32_t i = 0; i < 4; i++) {
        wr(r, PGRAPH_SURF_OFFSET + 4 * i, 0);
        wr(r, PGRAPH_SURF_PITCH + 4 * i, PITCH);
    }

    /* objects: SRCCOPY to surface 0; colour format Y8 at 8 bpp, X8R8G8B8 above */
    const uint32_t color_format = format == 1 ? 3 : 1;
    object(r, H_ROP, CLASS_ROP, 0x341, 0, 0);
    object(r, H_CLIP, CLASS_CLIP, 0x342, 0, 0);
    object(r, H_PATTERN, CLASS_PATTERN, 0x343, 0, 0);
    object(r, H_BLIT, CLASS_BLIT, 0x345, 0x17100000 | color_format, 0);
    object(r, H_LIN, CLASS_LIN, 0x34c, 0x17100000 | color_format, 0);
    object(r, H_RECT, CLASS_RECT, 0x350, 0x17100000 | color_format, 0);
    object(r, H_D3D, CLASS_D3D0, 0x352, 0x17100000, 0x360);
}

static nv3_rig_t *
driven(int zx, uint32_t size, int timed, unsigned format)
{
    nv3_rig_t *r = nv3_rig_create(zx, size, timed);

    driver_init(r, format);
    return r;
}

static uint64_t
timer_value(nv3_rig_t *r)
{
    const uint32_t low = rd(r, PTIMER_TIME_LOW);

    return ((uint64_t) rd(r, PTIMER_TIME_HIGH) << 32) | low;
}

/* Card */

static void
test_card_probe_reads(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    CHECK(rd(r, PMC_BOOT_0) == 0x00030110, "PMC_BOOT_0 %08x", rd(r, PMC_BOOT_0));
    const uint32_t boot = rd(r, PFB_BOOT_0);
    CHECK((boot & 3) == 2, "riva_hw.c reads RAM_AMOUNT 2 as 4 MB: %08x", boot);
    CHECK(!(boot & 0x20), "PFB_BOOT_0 %08x", boot);
    CHECK(rd(r, PEXTDEV_STRAPS) & 0x40, "14.318 MHz crystal strap");
    nv3_rig_destroy(r);

    r = nv3_rig_create(1, MB8, 0);
    CHECK(rd(r, PMC_BOOT_0) == 0x00030120, "ZX PMC_BOOT_0 %08x", rd(r, PMC_BOOT_0));
    CHECK(!(rd(r, PFB_BOOT_0) & 0x23), "RAM_AMOUNT 0 without bit 5 is 8 MB");
    CHECK(nv3_rig_config_read(r, 2, 2) == 0x0019, "ZX device ID %04x", nv3_rig_config_read(r, 2, 2));
    nv3_rig_destroy(r);
}

static void
test_card_driver_init_idle(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_ROP);
    method(r, 1, 0, H_CLIP);
    method(r, 2, 0, H_PATTERN);
    CHECK(free_count(r) == 0x7c, "riva_hw.c records this as FifoEmptyCount: %x", free_count(r));
    CHECK(rd(r, PFIFO_INTR_0) == 0, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PGRAPH_INTR) == 0, "PGRAPH_INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(!(rd(r, PGRAPH_STATUS) & 1), "nv3Busy() spins on bit 0");
    nv3_rig_destroy(r);
}

static void
test_card_timer_counts(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PTIMER_CLOCK_DIV, 8);
    wr(r, PTIMER_CLOCK_MUL, 3);
    const uint32_t t0 = rd(r, PTIMER_TIME_LOW);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    const uint32_t t1 = rd(r, PTIMER_TIME_LOW);
    /* MPLL M=9 N=126 P=1 at 14.31818 MHz: 100.227 MHz * 3 / 8 = 37585222 ticks/s, 32 per tick */
    const int64_t delta = (int64_t) (t1 - t0) - 1202727;
    CHECK(delta >= -64 && delta <= 64, "%u ticks in a millisecond", t1 - t0);
    CHECK(!(t1 & 0x1f), "TIME_LOW %08x", t1);
    nv3_rig_destroy(r);
}

static void
test_card_timer_alarm(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PMC_INTR_EN_0, 1);
    wr(r, PTIMER_INTR_EN, 1);
    const uint32_t now = rd(r, PTIMER_TIME_LOW);
    wr(r, PTIMER_ALARM, now + 1000 * 32);
    const uint64_t wakeup = nv3_rig_wakeup(r);
    CHECK(wakeup >= 26604 && wakeup <= 26608, "1000 ticks at 37.585 MHz: %llu ns", (unsigned long long) wakeup);
    CHECK(!nv3_rig_irq(r), "no interrupt before the alarm");

    nv3_rig_run_to(r, nv3_rig_now(r) + wakeup);
    CHECK(nv3_rig_irq(r), "the alarm raises INTA");
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    wr(r, PTIMER_INTR, 1);
    CHECK(!nv3_rig_irq(r), "clearing PTIMER_INTR drops INTA");
    nv3_rig_destroy(r);
}

static void
test_card_vblank_and_soft_interrupts(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PGRAPH_INTR_EN, PGRAPH_INTR_VBLANK);
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_VBLANK, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(!nv3_rig_irq(r), "INTR_EN_0 is 0");
    CHECK((rd(r, PGRAPH_FIFO) & 1) == 1, "vertical blank must not stop the FIFO");

    wr(r, PMC_INTR_EN_0, 1);
    CHECK(nv3_rig_irq(r), "vertical blank raises INTA");
    CHECK(rd(r, PMC_INTR_LINE) == 0, "PMC_INTR_LINE %08x", rd(r, PMC_INTR_LINE));
    wr(r, PGRAPH_INTR, PGRAPH_INTR_VBLANK);
    CHECK(!nv3_rig_irq(r), "clearing the vertical blank drops INTA");

    wr(r, PMC_INTR_0, PMC_INTR_SOFT);
    CHECK(!nv3_rig_irq(r), "software interrupts need INTR_EN_0 bit 1");
    wr(r, PMC_INTR_EN_0, 2);
    CHECK(nv3_rig_irq(r), "a software interrupt raises INTA");
    nv3_rig_destroy(r);
}

static void
test_card_pmc_resets_pfifo(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PFIFO_RAMFC, 0x2200);
    wr(r, PMC_ENABLE, 0xfffffeff);
    CHECK(rd(r, PFIFO_RAMFC) == 0x1c00, "RAMFC %08x", rd(r, PFIFO_RAMFC));
    nv3_rig_destroy(r);
}

static void
rma_put(nv3_rig_t *r, uint8_t cr38, uint32_t value)
{
    crtc_write(r, 0x38, cr38);
    for (unsigned i = 0; i < 4; i++)
        nv3_rig_out(r, 0x3d0 + i, (uint8_t) (value >> (8 * i)));
}

static void
test_card_real_mode_access(void)
{
    static const uint8_t signature[4] = { 0x65, 0xd0, 0x16, 0x2b };
    nv3_rig_t           *r            = nv3_rig_create(0, MB4, 0);

    lock(r, 0x57);
    crtc_write(r, 0x38, 0x01);
    for (unsigned i = 0; i < 4; i++)
        CHECK(nv3_rig_in(r, 0x3d0 + i) == signature[i], "signature byte %u", i);

    rma_put(r, 0x03, PFB_CONFIG_0);
    rma_put(r, 0x05, 0x1234);
    CHECK(rd(r, PFB_CONFIG_0) == 0x1234, "PFB_CONFIG_0 %08x", rd(r, PFB_CONFIG_0));

    rma_put(r, 0x03, 0x01000010);
    rma_put(r, 0x05, 0xa1b2c3d4);
    CHECK(vram(r)[0x10] == 0xd4 && vram(r)[0x13] == 0xa1, "BAR1 through real mode access");
    nv3_rig_destroy(r);
}

static void
test_card_instance_memory(void)
{
    nv3_rig_t     *r       = nv3_rig_create(0, MB4, 0);
    const uint32_t address = 0x14 ^ (MB4 - 16);

    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x14, 0xaabbccdd, 4);
    CHECK(vram(r)[address] == 0xdd && vram(r)[address + 3] == 0xaa, "RAMIN 14h is video memory %06x", address);
    CHECK(nv3_rig_bar1_read(r, RAMIN_IN_BAR1 + 0x14, 4) == 0xaabbccdd, "RAMIN reads back");
    nv3_rig_destroy(r);
}

static void
test_card_pbus_mirror(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    CHECK((rd(r, PBUS_PCI) & 0xffff) == 0x12d2, "vendor %08x", rd(r, PBUS_PCI));
    wr(r, PBUS_PCI + 0x10, 0xe1000000);
    CHECK(nv3_rig_config_read(r, 0x13, 1) == 0xe1, "BAR0 %02x", nv3_rig_config_read(r, 0x13, 1));
    nv3_rig_destroy(r);
}

static void
test_card_byte_writes_clear_only_their_bits(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    nv3_rig_vblank(r, 0, 0);
    wr(r, PGRAPH_INVALID_EN, 0);
    method(r, 0, 0, H_RECT);
    method(r, 0, 0x200, 0); /* invalid method: INTR bit 0 */
    CHECK(rd(r, PGRAPH_INTR) == (PGRAPH_INTR_INVALID | PGRAPH_INTR_VBLANK), "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_write(r, PGRAPH_INTR + 1, 0x01, 1);
    CHECK(rd(r, PGRAPH_INTR) == PGRAPH_INTR_INVALID, "a merged write-back would clear bit 0 too: %08x",
          rd(r, PGRAPH_INTR));
    nv3_rig_destroy(r);
}

static void
test_card_cursor_position_changes_display(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 0);
    const unsigned before = nv3_rig_display_changes(r);

    wr(r, PRAMDAC_CURSOR_POS, 0x00100020);
    CHECK(nv3_rig_display_changes(r) == before + 1, "the host redraws the cursor");
    nv3_rig_destroy(r);
}

/* RAMDAC */

static void
test_ramdac_lock(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x28, 1);
    nv3_rig_display(r, &display);
    CHECK(display.depth == 0, "a locked CR28 ignores writes");
    lock(r, 0x57);
    nv3_rig_out(r, 0x3c4, 6);
    CHECK(nv3_rig_in(r, 0x3c5) == 1, "SR06 reads 1 unlocked");
    crtc_write(r, 0x28, 3);
    nv3_rig_display(r, &display);
    CHECK(display.depth == 3, "depth %u", display.depth);
    lock(r, 0x99);
    CHECK(crtc_read(r, 0x28) == 0, "a locked CR28 reads 0");
    nv3_rig_destroy(r);
}

static void
test_ramdac_start_and_offset(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x19, 0xa5); /* offset bits 10:8 = 5, start bits 20:16 = 5 */
    crtc_write(r, 0x25, 0x20); /* offset bit 11 */
    crtc_write(r, 0x2d, 0x60); /* start bits 22:21 */
    nv3_rig_display(r, &display);
    CHECK(display.start_high == 0x650000, "start %08x", display.start_high);
    CHECK(display.offset_high == 0xd00, "offset %08x", display.offset_high);
    nv3_rig_destroy(r);
}

static void
test_ramdac_extended_timing(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x2d, 0x0f);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 256 && display.hdisp == 256, "CR2D extends htotal and hdisp");
    CHECK(display.vtotal == 1024 && display.dispend == 1024 && display.vsyncstart == 1024 && display.vblankstart == 1024,
          "CR25 extends the vertical timings");
    nv3_rig_destroy(r);
}

static void
test_ramdac_pixel_clock(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    wr(r, PRAMDAC_VPLL, 0x00023f09); /* 14.31818 MHz * 63 / 9 / 4 */
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == 25175000, "VPLL not selected: %u", display.pixel_clock);
    wr(r, PRAMDAC_PLL_SELECT, 0x10010100);
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == 25056815, "VPLL: %u", display.pixel_clock);
    nv3_rig_destroy(r);
}

static void
test_ramdac_cursor(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);
    uint32_t   line[16];

    lock(r, 0x57);
    crtc_write(r, 0x30, 0);
    crtc_write(r, 0x31, 0x79);                                             /* image at instance memory 7800h, enabled */
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 0, 0x801f, 2); /* row 1, column 0: opaque blue */
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 2, 0x7c00, 2); /* column 1: XOR red */
    wr(r, PRAMDAC_CURSOR_POS, (9u << 16) | 4u);

    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x0000ff, "opaque blue %08x", line[4]);
    CHECK((line[5] & 0xffffff) == 0xee1111, "XOR red %08x", line[5]);
    CHECK(line[6] == 0x11111111, "transparent %08x", line[6]);

    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 9, line, 16);
    CHECK(line[4] == 0x11111111, "row 0 is empty: %08x", line[4]);
    nv3_rig_destroy(r);
}

/* PFIFO */

/* CACHE1_PUT steps through every pointer once, one bit at a time, as the puller sees the entries. */
static void
gray_pointers(int zx, unsigned bits)
{
    nv3_rig_t     *r     = driven(zx, zx ? MB8 : MB4, 0, 1);
    const unsigned count = 1u << bits;
    uint8_t        seen[128];
    uint32_t       put = 0;

    memset(seen, 0, sizeof(seen));
    wr(r, PFIFO_CACHE1_PULL0, 0);
    for (unsigned i = 0; i < count; i++) {
        CHECK(!seen[put >> 2], "%u bits: pointer %x again", bits, put);
        seen[put >> 2] = 1;
        wr(r, PFIFO_CACHE1_GET, put);
        method(r, 0, 0x304, i);
        const uint32_t next   = rd(r, PFIFO_CACHE1_PUT);
        const uint32_t change = (next ^ put) >> 2;
        CHECK(change && !(change & (change - 1)), "%u bits: %x to %x changes one bit", bits, put, next);
        put = next;
    }
    CHECK(put == 0, "%u bits: the pointers come back to 0, not %x", bits, put);
    nv3_rig_destroy(r);
}

static void
test_pfifo_gray_pointers(void)
{
    gray_pointers(0, 5);
    gray_pointers(1, 7);
}

static void
test_pfifo_zx_get_phase(void)
{
    nv3_rig_t *r = driven(1, MB8, 0, 1);

    wr(r, PFIFO_CACHE1_PULL0, 0);
    wr(r, PFIFO_CACHE1_GET, 0x180);
    wr(r, PFIFO_CACHE1_PUT, 0x180);
    CHECK(rd(r, PFIFO_CACHE1_GET) == 0x180 && rd(r, PFIFO_CACHE1_PUT) == 0x180, "pointers keep their phase");
    wr(r, PGRAPH_FIFO, 0);
    wr(r, PFIFO_CACHE1_PULL0, 1);
    method(r, 0, 0, H_RECT);
    CHECK(rd(r, PFIFO_CACHE1_PUT) == 0x184, "PUT %x", rd(r, PFIFO_CACHE1_PUT));
    CHECK(rd(r, PFIFO_CACHE1_ENT_ZX + 4) == H_RECT, "entry 0 %08x", rd(r, PFIFO_CACHE1_ENT_ZX + 4));
    CHECK(rd(r, PFIFO_CACHE1_ENT_ZX + 0x104) == 0, "entry 32 %08x", rd(r, PFIFO_CACHE1_ENT_ZX + 0x104));
    wr(r, PGRAPH_FIFO, 1);
    CHECK(rd(r, PFIFO_CACHE1_GET) == 0x184, "GET %x, PFIFO INTR %08x PULL0 %08x PGRAPH INTR %08x",
          rd(r, PFIFO_CACHE1_GET), rd(r, PFIFO_INTR_0), rd(r, PFIFO_CACHE1_PULL0), rd(r, PGRAPH_INTR));
    CHECK(free_count(r) == 0xfc, "free %x", free_count(r));
    nv3_rig_destroy(r);
}

static void
test_pfifo_free_count_while_held(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    wr(r, PGRAPH_FIFO, 0);
    for (unsigned i = 0; i < 3; i++)
        method(r, 0, 0x304, i);
    CHECK(free_count(r) == 0x7c - 12, "free %x", free_count(r));
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 2, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

static void
test_pfifo_unknown_handle(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PFIFO_INTR_EN_0, PFIFO_INTR_CACHE_ERROR);
    method(r, 0, 0, 0x12345678);
    CHECK(rd(r, PFIFO_INTR_0) & PFIFO_INTR_CACHE_ERROR, "a cache error");
    CHECK(rd(r, PFIFO_CACHE1_PULL0) & PFIFO_PULL0_HASH_FAIL, "PULL0 %08x", rd(r, PFIFO_CACHE1_PULL0));
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PFIFO, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    method(r, 0, 0x304, 5);
    CHECK(free_count(r) == 0x7c - 8, "the bind and the method wait in CACHE1: %x", free_count(r));

    object(r, 0x12345678, CLASS_RECT, 0x370, 0x17100003, 0);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_CACHE_ERROR);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 5, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

static void
test_pfifo_partial_write_runs_out(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    nv3_rig_write(r, USER_BASE + 0x304, 0x12, 1);
    CHECK(rd(r, PFIFO_INTR_0) & PFIFO_INTR_RUNOUT, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_RUNOUT_PUT) == 8, "RUNOUT_PUT %x", rd(r, PFIFO_RUNOUT_PUT));
    const uint32_t entry = ramin_read(r, 0x2000);
    CHECK((entry & 0x7fffff) == 0x304, "RAMRO address %08x", entry);
    CHECK(((entry >> 24) & 0xf) == 0xe, "inverted byte enables of a byte write to lane 0: %08x", entry);
    CHECK(free_count(r) == 0, "the cache stays closed while RAMRO holds entries");
    wr(r, PFIFO_RUNOUT_GET, 8);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    nv3_rig_destroy(r);
}

static void
test_pfifo_channel_switch_saves_ramfc(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 2, 0, H_RECT);
    /* channel 1 has nothing bound, so its method is a software method */
    wr(r, USER_BASE + 0x10000 + 2 * 0x2000 + 0x304, 1);
    CHECK((rd(r, PFIFO_DEVICE) & 0x7f) == 1, "channel %x", rd(r, PFIFO_DEVICE));
    CHECK(ramin_read(r, 0x2200 + 2 * 4) == (CTX_ENGINE | CLASS_RECT << 16 | 0x350), "RAMFC %08x",
          ramin_read(r, 0x2200 + 2 * 4));
    CHECK(rd(r, PFIFO_CACHE1_PULL0) & PFIFO_PULL0_SOFTWARE, "PULL0 %08x", rd(r, PFIFO_CACHE1_PULL0));
    nv3_rig_destroy(r);
}

static void
test_pfifo_dma_pusher(void)
{
    static const uint32_t words[] = { (1u << 18) | 0x4304, 0x5a, (2u << 18) | 0x4400, (2u << 16) | 3,
                                      (1u << 16) | 2 };
    nv3_rig_t            *r       = driven(1, MB8, 0, 1);
    uint8_t              *system  = nv3_rig_system(r);
    uint32_t              reads[NV3_RIG_BUS_READS][2];

    method(r, 2, 0, H_RECT);
    wr(r, PFIFO_CACHE1_PUSH0, 0);
    wr(r, PFIFO_INTR_EN_0, PFIFO_INTR_DMA_PUSHER | PFIFO_INTR_DMA_PTE);
    wr(r, PMC_INTR_EN_0, 1);
    for (unsigned i = 0; i < 5; i++)
        for (unsigned b = 0; b < 4; b++)
            system[0x4180 + 4 * i + b] = (uint8_t) (words[i] >> (8 * b));
    ramin_write(r, 0x9888, 0x4001);
    wr(r, PFIFO_CACHE1_PT_INST, 0x9888);
    wr(r, PFIFO_CACHE1_TLB_TAG, 0xffffffff);
    wr(r, PFIFO_CACHE1_TLB_PTE, 1);
    wr(r, PFIFO_CACHE1_DMA_TGT, 2);
    wr(r, PFIFO_CACHE1_DMA_ST, 0);
    wr(r, PFIFO_CACHE1_DMA_GET, 0x180);
    wr(r, PFIFO_CACHE1_DMA_COUNT, sizeof(words));
    wr(r, PFIFO_CACHE1_DMA_CTRL, 1);
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x194, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 0, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));
    CHECK(!(rd(r, PFIFO_CACHE1_DMA_CTRL) & 1), "the pusher stops");
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PUSHER, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(nv3_rig_irq(r), "INTA");
    const unsigned count = nv3_rig_bus_reads(r, reads, NV3_RIG_BUS_READS);
    CHECK(count == 5, "%u reads of system memory", count);
    for (unsigned i = 0; i < count && i < 5; i++)
        CHECK(reads[i][0] == 0x4180 + 4 * i && reads[i][1] == 4, "read %u: %x, %u bytes", i, reads[i][0],
              reads[i][1]);
    CHECK(px8(r, 3, 2) == 0x5a && px8(r, 4, 2) == 0x5a && px8(r, 5, 2) == 0, "the rectangle the packets fill");
    nv3_rig_destroy(r);
}

static void
test_pfifo_dma_page_fault(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PFIFO_CACHE1_PT_INST, 0x9888);
    wr(r, PFIFO_CACHE1_TLB_TAG, 0xffffffff);
    wr(r, PFIFO_CACHE1_DMA_TGT, 2);
    wr(r, PFIFO_CACHE1_DMA_GET, 0x180);
    wr(r, PFIFO_CACHE1_DMA_COUNT, 4);
    wr(r, PFIFO_CACHE1_DMA_CTRL, 1);
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PTE, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x180, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 4, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));

    ramin_write(r, 0x9888, 0x4001);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_DMA_PTE);
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PUSHER, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x184, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 0, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));
    nv3_rig_destroy(r);
}

static void
test_pfifo_page_table_instance(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 0);
    const uint32_t before = rd(r, PFIFO_CACHE1_STATUS);

    wr(r, PFIFO_CACHE1_PT_INST, 1);
    CHECK(rd(r, PFIFO_CACHE1_STATUS) == before, "CACHE1_STATUS %08x", rd(r, PFIFO_CACHE1_STATUS));
    CHECK(rd(r, PFIFO_CACHE1_PT_INST) == 1, "PT_INST %08x", rd(r, PFIFO_CACHE1_PT_INST));
    nv3_rig_destroy(r);
}

static void
test_pfifo_cache0_recovery(void)
{
    nv3_rig_t     *r       = driven(0, MB4, 0, 1);
    const uint32_t context = CTX_ENGINE | (CLASS_M2MF << 16) | 0x500;

    ramin_write(r, 0x5000, 0);
    wr(r, PFIFO_CACHE1_CTX + 7 * 0x10, context);
    wr(r, PFIFO_CACHE0_CTX, context);
    wr(r, PFIFO_CACHE0_ADDR, 0xe30c);
    wr(r, PFIFO_CACHE0_DATA, 0x6414);
    wr(r, PFIFO_CACHE0_PUT, 4);
    wr(r, PFIFO_CACHE0_PULL0, 1);
    CHECK((rd(r, PGRAPH_VALID) & 0xff) == 1, "VALID %08x", rd(r, PGRAPH_VALID));
    method(r, 7, 0x310, 0x14);
    CHECK((rd(r, PGRAPH_VALID) & 0xff) == 3, "VALID %08x", rd(r, PGRAPH_VALID));
    nv3_rig_destroy(r);
}

/* PGRAPH */

/* Each raster operation's truth table on Y8: destination AAh, source CCh and pattern F0h give the operation. */
static void
test_pgraph_rop_truth_tables(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    object(r, 0x80000040, CLASS_RECT, 0x354, 0x16100003, 0); /* operation 16h: the ROP as it is */
    wr(r, PGRAPH_PATT_MONO_RGB0, 0xf0 << 2);
    wr(r, PGRAPH_PATT_MONO_RGB1, 0xf0 << 2);
    wr(r, PGRAPH_PATT_MONO_A0, 0xff);
    wr(r, PGRAPH_PATT_MONO_A1, 0xff);
    wr(r, PGRAPH_PATT_MONO_BMP0, 0xffffffff);
    wr(r, PGRAPH_PATT_MONO_BMP1, 0xffffffff);
    memset(vram(r), 0xaa, 256);
    method(r, 1, 0, H_ROP);
    method(r, 0, 0, 0x80000040);
    for (unsigned rop = 0; rop < 256; rop++) {
        method(r, 1, 0x300, rop);
        method(r, 0, 0x304, 0xcc); /* a subchannel switch clears the colour's VALID bit */
        rect(r, 0, (int) rop, 0, 1, 1);
    }
    for (unsigned rop = 0; rop < 256; rop++)
        CHECK(px8(r, rop, 0) == rop, "ROP %02x gives %02x", rop, px8(r, rop, 0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_rect_fill(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    method(r, 0, 0x304, 0x5a);
    rect(r, 0, 2, 1, 3, 2);
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 7; x++)
            CHECK(px8(r, x, y) == ((x >= 2 && x < 5 && y >= 1 && y < 3) ? 0x5a : 0), "pixel %u,%u", x, y);
    nv3_rig_destroy(r);
}

static void
test_pgraph_user_clip(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    object(r, 0x80000030, CLASS_RECT, 0x354, 0x17108003, 0); /* bit 15: user clip */
    method(r, 1, 0, H_CLIP);
    method(r, 1, 0x300, 0);
    method(r, 1, 0x304, 10u << 16 | 4u);
    method(r, 0, 0, 0x80000030);
    method(r, 0, 0x304, 0x77);
    rect(r, 0, 0, 0, 8, 1);
    CHECK(px8(r, 3, 0) == 0x77 && px8(r, 4, 0) == 0, "the clip ends at x 4");
    nv3_rig_destroy(r);
}

static void
test_pgraph_lin_leaves_last_pixel(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_LIN);
    method(r, 0, 0x304, 0x33);
    method(r, 0, 0x400, 0u << 16 | 1u);
    method(r, 0, 0x404, 0u << 16 | 5u);
    for (unsigned x = 0; x < 7; x++)
        CHECK(px8(r, x, 0) == ((x >= 1 && x < 5) ? 0x33 : 0), "pixel %u", x);
    nv3_rig_destroy(r);
}

static void
test_pgraph_blit(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    for (unsigned i = 0; i < 4; i++)
        vram(r)[i] = (uint8_t) (0x10 + i);
    method(r, 0, 0, H_BLIT);
    method(r, 0, 0x300, 0);
    method(r, 0, 0x304, 2u << 16 | 1u);
    method(r, 0, 0x308, 1u << 16 | 4u);
    for (unsigned i = 0; i < 4; i++)
        CHECK(px8(r, 1 + i, 2) == 0x10 + i, "pixel %u", i);
    nv3_rig_destroy(r);
}

static void
test_pgraph_rgb555_overlapping_copy(void)
{
    for (unsigned high = 0; high < 2; high++) {
        const uint32_t high_bit = high ? 0x8000 : 0;
        nv3_rig_t     *r        = driven(0, MB4, 0, 2);

        object(r, H_BLIT, CLASS_BLIT, 0x345, 0x17100000 | ((high_bit >> 15) << 9), 0);
        for (uint32_t y = 0; y < 3; y++)
            for (uint32_t x = 0; x < 4; x++)
                vram16_write(r, y * PITCH + 2 * x, (uint16_t) ((0x8000 ^ high_bit) | (y * 16 + x)));
        method(r, 0, 0, H_BLIT);
        method(r, 0, 0x300, 0);
        method(r, 0, 0x304, 1u << 16 | 1u);
        method(r, 0, 0x308, 3u << 16 | 4u);
        for (uint32_t y = 0; y < 3; y++)
            for (uint32_t x = 0; x < 4; x++)
                CHECK(px16(r, x + 1, y + 1) == (high_bit | (y * 16 + x)), "high bit %x, pixel %u,%u: %04x", high_bit,
                      x, y, px16(r, x + 1, y + 1));
        nv3_rig_destroy(r);
    }
}

static void
test_pgraph_invalid_method_traps(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    method(r, 0, 0x200, 0xabcd);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_INVALID, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_INVALID) & PGRAPH_INVALID_METHOD, "INVALID %08x", rd(r, PGRAPH_INVALID));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == 0x00070200, "TRAPPED_ADDR %08x", rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == 0xabcd, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(!(rd(r, PGRAPH_FIFO) & 1), "the FIFO is held");

    method(r, 0, 0x304, 9);
    CHECK(free_count(r) == 0x78, "the puller waits for the resource manager: %x", free_count(r));
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_INVALID, 0xffffffff);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 9, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_notify(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);
    uint64_t   stamp;

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 0x20);
    nv3_rig_run_to(r, 5000000);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x304, 0x11);
    memcpy(&stamp, vram(r) + 0x200000, 8);
    CHECK(stamp == timer_value(r), "notifier time %llx", (unsigned long long) stamp);
    for (unsigned i = 8; i < 16; i++)
        CHECK(vram(r)[0x200000 + i] == 0, "status 0: done, byte %u", i);
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "a notify without an interrupt");

    method(r, 0, 0x104, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "a notify with an interrupt");
    nv3_rig_destroy(r);
}

static void
test_pgraph_timed_fill_holds_fifo(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 16);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x304, 0x5a);
    method(r, 0, 0x400, 0);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x404, (100u << 16) | 100u);
    CHECK(nv3_rig_wakeup(r) == 100000, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(rd(r, PGRAPH_STATUS) == 0x101, "STATUS %08x", rd(r, PGRAPH_STATUS));

    const uint32_t free = free_count(r);
    method(r, 0, 0x304, 0x5b);
    CHECK(free_count(r) == free - 4, "the method waits: free %x", free_count(r));
    nv3_rig_run_to(r, 99999);
    CHECK(nv3_rig_wakeup(r) == 1, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(vram(r)[0x20000f] == 0xff, "the notifier waits for the fill");
    CHECK(rd(r, PGRAPH_MISC32_0) == 0x5a, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));

    nv3_rig_run_to(r, 100000);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(vram(r)[0x20000f] == 0, "the notifier is written");
    CHECK(rd(r, PGRAPH_MISC32_0) == 0x5b, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    CHECK(free_count(r) == free, "free %x", free_count(r));
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_destroy(r);
}

static void
test_pgraph_alarm_during_work(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    wr(r, PMC_INTR_EN_0, 1);
    wr(r, PTIMER_INTR_EN, 1);
    wr(r, PTIMER_ALARM, 32000);
    const uint64_t alarm = nv3_rig_wakeup(r);
    method(r, 0, 0, H_RECT);
    method(r, 0, 0x304, 0x5a);
    rect(r, 0, 0, 0, 100, 100);

    CHECK(alarm < 100000, "alarm %llu", (unsigned long long) alarm);
    CHECK(nv3_rig_wakeup(r) == alarm, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, alarm);
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(rd(r, PGRAPH_STATUS) == PGRAPH_STATUS_BUSY, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == 100000 - alarm, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, 100000);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_reset_cancels_work(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    vram(r)[0x20000f] = 0xff;
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x304, 0x5a);
    method(r, 0, 0x400, 0);
    method(r, 0, 0x104, 1);
    method(r, 0, 0x404, (100u << 16) | 100u);
    CHECK(nv3_rig_wakeup(r), "the fill takes time");
    wr(r, PMC_ENABLE, 0xffffffff & ~PMC_ENABLE_PGRAPH);
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, 100000);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(vram(r)[0x20000f] == 0xff, "no notifier");
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "no notify interrupt");
    nv3_rig_destroy(r);
}

static void
test_pgraph_notifier_pages(void)
{
    nv3_rig_t *r      = driven(0, MB4, 0, 1);
    uint8_t   *system = nv3_rig_system(r);

    ramin_write(r, 0x3800, 0x02010ff8);
    ramin_write(r, 0x3804, 11);
    ramin_write(r, 0x3808, 0x4003);
    ramin_write(r, 0x380c, 0x6003);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(system + 0x4ff8, 0xff, 16);
    memset(system + 0x6000, 0xff, 8);
    nv3_rig_run_to(r, 5000000);

    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x304, 0x11);

    const uint64_t stamp = timer_value(r);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(system[0x4ff8 + i] == (uint8_t) (stamp >> (8 * i)), "time byte %u", i);
        CHECK(system[0x5000 + i] == 0xff, "untranslated byte %u", i);
        CHECK(system[0x6000 + i] == (i < 4 ? 0 : 0xff), "second page byte %u: %02x", i, system[0x6000 + i]);
    }
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_readback(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    wr(r, PRAMDAC_MPLL, 0x0101); /* 14.318 MHz, one 16-byte transfer in 70 ns */
    driver_init(r, 1);
    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
    ramin_write(r, (0x500u << 4) + 8, 0x10475);
    ramin_write(r, 0x4720, 0x02010020);
    ramin_write(r, 0x4724, 0x7fdf);
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x4003);
    vram(r)[0x6414] = 0x5a;
    vram(r)[0x6415] = 0xa5;
    system[0x400f]  = 0xff;
    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x6414);
    method(r, 7, 0x310, 0x14);
    method(r, 7, 0x314, 0x500);
    method(r, 7, 0x318, 0);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 1);
    method(r, 7, 0x324, 0x101);
    method(r, 7, 0x328, 0);
    CHECK(system[0x4034] == 0x5a && system[0x4035] == 0xa5, "the bytes reach system memory");
    CHECK(rd(r, PGRAPH_STATUS) == (PGRAPH_STATUS_BUSY | PGRAPH_STATUS_M2MF | PGRAPH_STATUS_DMA | PGRAPH_STATUS_NOTIFY),
          "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == 70, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(system[0x400f] == 0xff, "the buffer notifier waits");
    nv3_rig_run_to(r, 69);
    CHECK(system[0x400f] == 0xff, "the buffer notifier waits");
    nv3_rig_run_to(r, 70);
    CHECK(system[0x400f] == 0, "the buffer notifier is written");
    CHECK(rd(r, PGRAPH_DMA_INTR) == 0, "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));

    nv3_rig_scanout_bandwidth(r, 16000000);
    system[0x400f] = 0xff;
    method(r, 7, 0x328, 1);
    CHECK(nv3_rig_wakeup(r) == 76, "scanout takes memory cycles: wakeup %llu",
          (unsigned long long) nv3_rig_wakeup(r));
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "no interrupt yet");
    nv3_rig_run_to(r, nv3_rig_now(r) + 76);
    CHECK(system[0x400f] == 0, "the buffer notifier is written");
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "the notify interrupt");
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_upload(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x476u << 16) | 0x472);
    ramin_write(r, 0x5008, 0x475); /* upload from main DMA to linear VRAM */
    ramin_write(r, 0x4720, 0x02010000);
    ramin_write(r, 0x4724, 0x10a); /* inclusive: second byte on the second line */
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x5003);
    ramin_write(r, 0x4760, 0x02010000);
    ramin_write(r, 0x4764, 0x1f);
    ramin_write(r, 0x4768, 0x6003);
    system[0x4100] = 0x11;
    system[0x4102] = 0x22;
    system[0x4108] = 0x33;
    system[0x410a] = 0x44;
    system[0x500f] = system[0x501f] = system[0x600f] = 0xff;

    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x100);
    method(r, 7, 0x310, 0x200);
    method(r, 7, 0x314, 8);
    method(r, 7, 0x318, 16);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 2);
    method(r, 7, 0x324, 0x402);
    method(r, 7, 0x328, 0);

    const uint8_t *v = vram(r);
    CHECK(v[0x200] == 0x11 && v[0x204] == 0x22 && v[0x210] == 0x33 && v[0x214] == 0x44 && v[0x201] == 0,
          "each pitch and increment");
    CHECK(system[0x500f] == 0, "the buffer context's notifier");
    CHECK(system[0x501f] == 0xff && system[0x600f] == 0xff, "no other notifier");
    CHECK(rd(r, PGRAPH_DMA_INTR) == 0, "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_limit_fault(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
    ramin_write(r, (0x500u << 4) + 8, 0x10475);
    ramin_write(r, 0x4720, 0x02010020);
    ramin_write(r, 0x4724, 0x14);
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x4003);
    vram(r)[0x6414] = 0x5a;
    vram(r)[0x6415] = 0xa5;
    system[0x400f]  = 0xff;
    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x6414);
    method(r, 7, 0x310, 0x14);
    method(r, 7, 0x314, 0x500);
    method(r, 7, 0x318, 0);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 1);
    method(r, 7, 0x324, 0x101);
    method(r, 7, 0x328, 0);
    CHECK(system[0x4034] == 0 && system[0x4035] == 0, "nothing is copied");
    CHECK(system[0x400f] == 0xff, "no notifier");
    CHECK(rd(r, PGRAPH_DMA_INTR) == (1u << 12), "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_invalid_channel_context(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PGRAPH_CTX_CONTROL, 0x10000000);
    method(r, 0, 0, H_RECT);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(free_count(r) == 0x78, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == CLASS_RECT << 16, "TRAPPED_ADDR %08x", rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == H_RECT, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(rd(r, PGRAPH_TRAPPED_INST) == 0x350, "TRAPPED_INST %08x", rd(r, PGRAPH_TRAPPED_INST));
    wr(r, PGRAPH_CTX_CONTROL, 0x10010000);
    wr(r, PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_channel_switch_keeps_method(void)
{
    nv3_rig_t     *r          = driven(0, MB4, 0, 1);
    const unsigned subchannel = 3;

    method(r, subchannel, 0, H_RECT);
    wr(r, PGRAPH_CTX_USER, 2u << 24);
    method(r, subchannel, 0x304, 0x10);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == (0x304 | (subchannel << 13) | (CLASS_RECT << 16)), "TRAPPED_ADDR %08x",
          rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == 0x10, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(rd(r, PGRAPH_TRAPPED_INST) == 0x350, "TRAPPED_INST %08x", rd(r, PGRAPH_TRAPPED_INST));
    CHECK(free_count(r) == 0x78, "free %x", free_count(r));

    wr(r, PGRAPH_CTX_USER, (CLASS_RECT << 16) | (subchannel << 13));
    wr(r, PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    rect(r, subchannel, 2, 1, 1, 1);
    CHECK(px8(r, 2, 1) == 0x10, "the method kept its colour");
    nv3_rig_destroy(r);
}

/* D3D0 */

static uint32_t
float_bits(float f)
{
    uint32_t u;

    memcpy(&u, &f, sizeof(u));
    return u;
}

static nv3_rig_t *
d3d_setup(int timed, uint32_t fog_color, int zeta)
{
    nv3_rig_t *r = driven(0, MB4, timed, 2);

    if (zeta)
        object(r, H_D3D, CLASS_D3D0, 0x352, 0x17101000, 0x360);
    /* 1x1 white ARGB1555 texture at 100000h */
    dma_object(r, 0x360, 0x100000, 4096);
    vram(r)[0x100000] = 0xff;
    vram(r)[0x100001] = 0xff;
    method(r, 0, 0, H_D3D);
    method(r, 0, 0x304, 0);          /* texture offset */
    method(r, 0, 0x308, 0);          /* ARGB1555, 1x1 */
    method(r, 0, 0x30c, 0);          /* filter */
    method(r, 0, 0x310, fog_color);  /* fog colour */
    method(r, 0, 0x314, 0x04081000); /* cull none, z always, colour always written */
    method(r, 0, 0x318, 0x800);      /* alpha test always */
    return r;
}

/* A triangle (2,2) (30,2) (2,30) into a 16 bpp surface, every vertex at texture coordinates (u, v). */
static void
d3d_vertices_uv(nv3_rig_t *r, uint8_t fog, float u, float v, uint32_t color, float z, float reciprocal_w)
{
    static const float xy[3][2] = {
        { 2,  2  },
        { 30, 2  },
        { 2,  30 }
    };

    for (uint32_t i = 0; i < 3; i++) {
        const uint32_t m = 0x1000 + 0x20 * i;
        method(r, 0, m + 0x00, ((uint32_t) fog << 24) | (i == 2 ? 0x102u : i)); /* vertex 2 closes triangle 2,0,1 */
        method(r, 0, m + 0x04, color);
        method(r, 0, m + 0x08, float_bits(xy[i][0]));
        method(r, 0, m + 0x0c, float_bits(xy[i][1]));
        method(r, 0, m + 0x10, float_bits(z));
        method(r, 0, m + 0x14, float_bits(reciprocal_w));
        method(r, 0, m + 0x18, float_bits(u));
        method(r, 0, m + 0x1c, float_bits(v));
    }
}

static void
d3d_vertices(nv3_rig_t *r, uint8_t fog, float uv, uint32_t color, float z, float reciprocal_w)
{
    d3d_vertices_uv(r, fog, uv, uv, color, z, reciprocal_w);
}

/* A red triangle. */
static nv3_rig_t *
d3d_triangle(int timed, uint8_t fog, uint32_t fog_color)
{
    nv3_rig_t *r = d3d_setup(timed, fog_color, 0);

    d3d_vertices(r, fog, 0, 0xffff0000, 0.5f, 1.0f);
    return r;
}

static uint16_t
bar1_pixel(nv3_rig_t *r, unsigned x, unsigned y)
{
    return (uint16_t) nv3_rig_bar1_read(r, y * PITCH + 2 * x, 2);
}

static void
test_d3d0_timed_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(1, 0, 0);

    CHECK(nv3_rig_wakeup(r) == 3920, "a 28 x 28 right triangle at a pixel a 100 MHz cycle: %llu",
          (unsigned long long) nv3_rig_wakeup(r));
    CHECK(rd(r, PGRAPH_STATUS) == PGRAPH_STATUS_BUSY, "STATUS %08x", rd(r, PGRAPH_STATUS));
    nv3_rig_run_to(r, 3920);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_destroy(r);
}

static void
test_d3d0_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(px16(r, 6, 6) == 0x7c00, "red, modulated by the white texel: %04x", px16(r, 6, 6));
    CHECK(px16(r, 25, 25) == 0, "outside the hypotenuse: %04x", px16(r, 25, 25));
    nv3_rig_destroy(r);
}

/* What a guest reads through BAR1 and what scanout shows has the triangle in it. */
static void
test_d3d0_triangle_reaches_bar1(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "BAR1 %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_vblank_scanout(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    nv3_rig_vblank(r, 0x200000, 0x10000);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_VBLANK, "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_vblank(r, 0, 0x10000);
    CHECK(px16(r, 6, 6) == 0x7c00, "scanout shows the triangle: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_fog_byte(void)
{
    /* NV3DD32 sends a zero fog byte for the DxDiag cube. */
    nv3_rig_t *r = d3d_triangle(0, 0, 0x00ff00);

    CHECK(px16(r, 6, 6) == 0x7c00, "no fog: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
    r = d3d_triangle(0, 0xff, 0x00ff00);
    CHECK(px16(r, 6, 6) == 0x03e0, "all fog: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_morton_texels(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x22000000); /* one 4x4 ARGB1555 level */
    method(r, 0, 0x314, 0x04081001); /* ZOH_MS */
    /* (1,1) is texel 3 in Morton order and texel 5 in row-major order. */
    vram(r)[0x100006] = vram(r)[0x100007] = 0xff;
    vram(r)[0x10000b]                     = 0x80; /* opaque black at the linear address */
    d3d_vertices(r, 0, 0.375f, 0xffff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "Morton texel: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

/* A 2x2 texture whose DMA object pages it across two pages, its last texel past the object's limit. */
static void
test_d3d0_texture_dma_pages(void)
{
    static const float uv[4][2] = {
        { 0.0f, 0.0f },
        { 0.5f, 0.0f },
        { 0.0f, 0.5f },
        { 0.5f, 0.5f }
    };
    static const uint16_t paged[4]  = { 0x001f, 0x03e0, 0x7c00, 0x1234 };
    static const uint16_t linear[4] = { 0x001f, 0x03e0, 0x1234, 0x1234 };
    nv3_rig_t            *r         = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x11000000);    /* 2x2, eight bytes */
    ramin_write(r, 0x3600, 0x00010002); /* two-byte DMA adjustment */
    ramin_write(r, 0x3604, 0x1001);     /* the last texel is beyond the limit */
    ramin_write(r, 0x3608, 0x100003);
    ramin_write(r, 0x360c, 0x180003);
    method(r, 0, 0x304, 0xffc);
    vram16_write(r, 0x100ffe, 0x801f); /* opaque blue */
    vram16_write(r, 0x180000, 0x83e0); /* opaque green */
    vram16_write(r, 0x180002, 0xfc00); /* opaque red */
    vram16_write(r, 0x180004, 0xffff);
    for (unsigned i = 0; i < 4; i++) {
        vram16_write(r, 6 * PITCH + 12, 0x1234);
        d3d_vertices_uv(r, 0, uv[i][0], uv[i][1], 0xffffffff, 0.5f, 1.0f);
        CHECK(px16(r, 6, 6) == paged[i], "paged texel %u: %04x", i, px16(r, 6, 6));
    }
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));

    wr(r, PGRAPH_DMA_INTR, 1u << 12);
    ramin_write(r, 0x3600, 0x00010000);
    ramin_write(r, 0x3604, 3);
    method(r, 0, 0x304, 0);
    vram16_write(r, 0x100000, 0x801f);
    vram16_write(r, 0x100002, 0x83e0);
    vram16_write(r, 0x100004, 0xfc00);
    vram16_write(r, 0x100006, 0xfc00);
    for (unsigned i = 0; i < 4; i++) {
        vram16_write(r, 6 * PITCH + 12, 0x1234);
        d3d_vertices_uv(r, 0, uv[i][0], uv[i][1], 0xffffffff, 0.5f, 1.0f);
        CHECK(px16(r, 6, 6) == linear[i], "contiguous texel %u: %04x", i, px16(r, 6, 6));
    }
    /* A physically contiguous texture still cannot read past its object's limit. */
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_d3d0_texel_origin(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x22000000);
    vram(r)[0x100018] = vram(r)[0x100019] = 0xff; /* Morton (2,2) */
    d3d_vertices(r, 0, 0.375f, 0xffff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "nearest: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);

    r = d3d_setup(0, 0, 0);
    method(r, 0, 0x308, 0x22000000);
    method(r, 0, 0x314, 0x04081002);              /* FOH */
    vram(r)[0x100006] = vram(r)[0x100007] = 0xff; /* Morton (1,1) */
    d3d_vertices(r, 0, 0.25f, 0xffff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "linear: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_coordinates_weighted_once(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x22000000);
    method(r, 0, 0x314, 0x04081001); /* ZOH_MS */
    vram(r)[0x100000] = 0;
    vram(r)[0x100001] = 0x80;                     /* opaque black at the origin */
    vram(r)[0x100006] = vram(r)[0x100007] = 0xff; /* Morton (1,1) */
    d3d_vertices(r, 0, 0.375f, 0xffff0000, 0.5f, 1.0f / 65536.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "%04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_texture_times_vertex_alpha(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x314, 0x04081100); /* A8R8G8B8 vertex colour */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0, "an opaque texture must keep the vertex fade: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_xrgb_vertex(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "the unused alpha byte: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_source_alpha_one(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x314, 0x04081d00);
    method(r, 0, 0x318, 0x500); /* greater than zero */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0, "the alpha test sees alpha 0: %04x", px16(r, 6, 6));
    method(r, 0, 0x318, 0x800); /* always */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "the blend sees alpha 1: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_screen_depth(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 1);

    wr(r, PGRAPH_SURF_OFFSET + 12, 0x200000);
    CHECK(rd(r, PGRAPH_SURF_OFFSET + 12) == 0x200000, "zeta surface %08x", rd(r, PGRAPH_SURF_OFFSET + 12));
    memset(vram(r) + 0x200000, 0xff, PITCH * 32);
    method(r, 0, 0x314, 0x03321000); /* colour and zeta written on less-than */
    d3d_vertices(r, 0, 0, 0xffff0000, 0.75f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "%04x", px16(r, 6, 6));
    d3d_vertices(r, 0, 0, 0xff00ff00, 0.25f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x03e0, "nearer: %04x", px16(r, 6, 6));
    d3d_vertices(r, 0, 0, 0xff0000ff, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x03e0, "further: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_rgb555_blit_keeps_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    wr(r, PGRAPH_SURF_OFFSET + 4, 0x200000);
    wr(r, PGRAPH_SURF_OFFSET + 8, 0x300000);
    vram16_write(r, 0x200000, 0x83e0);
    object(r, H_BLIT, CLASS_BLIT, 0x345, 0x17410000, 0);
    method(r, 1, 0, H_BLIT);
    method(r, 1, 0x300, 0);
    method(r, 1, 0x304, 0);
    method(r, 1, 0x308, 1u << 16 | 1u);
    CHECK(vram16(r, 0x300000) == 0x03e0, "the copy: %04x", vram16(r, 0x300000));
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_system_notifier_keeps_triangle(void)
{
    nv3_rig_t *r      = d3d_triangle(0, 0, 0);
    uint8_t   *system = nv3_rig_system(r);

    ramin_write(r, 0x3800, 0x02010000);
    ramin_write(r, 0x3804, 0xfff);
    ramin_write(r, 0x3808, 0x4003);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(system + 0x4000, 0xff, 16);
    nv3_rig_run_to(r, 5000000);

    method(r, 1, 0, 0x80000031);
    method(r, 1, 0x104, 1);
    method(r, 1, 0x304, 0x11);

    CHECK(system[0x400f] == 0, "the notifier");
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_raster_state_keeps_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    method(r, 1, 0, H_ROP);
    method(r, 1, 0x300, 0xcc);
    method(r, 2, 0, H_CLIP);
    method(r, 2, 0x300, 0);
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_solid_fills_keep_triangle(void)
{
    static const uint32_t cases[3][3] = {
        { CLASS_GDI,  0x17200000, 0x3fc },
        { CLASS_GDI,  0x10202100, 0x3fc },
        { CLASS_RECT, 0x17200000, 0x304 }
    };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t *r = d3d_triangle(0, 0, 0);

        wr(r, PGRAPH_SURF_OFFSET + 4, 0x200000);
        wr(r, PGRAPH_ROP, 0xcc);
        wr(r, PGRAPH_PATT_MONO_A0, 0xff);
        wr(r, PGRAPH_PATT_MONO_A1, 0xff);
        object(r, 0x951, cases[i][0], 0x510, cases[i][1], 0);
        method(r, 1, 0, 0x951);
        method(r, 1, cases[i][2], 0x83e0);
        rect(r, 1, 0, 0, 4, 4);
        CHECK(vram16(r, 0x200000) == 0x03e0, "case %u: the fill %04x", i, vram16(r, 0x200000));
        CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "case %u: the triangle %04x", i, bar1_pixel(r, 6, 6));
        nv3_rig_destroy(r);
    }
}

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t card_tests[] = {
    { "probe reads",                  test_card_probe_reads                       },
    { "driver init idle",             test_card_driver_init_idle                  },
    { "timer counts",                 test_card_timer_counts                      },
    { "timer alarm",                  test_card_timer_alarm                       },
    { "vblank and soft interrupts",   test_card_vblank_and_soft_interrupts        },
    { "PMC resets PFIFO",             test_card_pmc_resets_pfifo                  },
    { "real mode access",             test_card_real_mode_access                  },
    { "instance memory",              test_card_instance_memory                   },
    { "PBUS mirror",                  test_card_pbus_mirror                       },
    { "byte writes clear their bits", test_card_byte_writes_clear_only_their_bits },
    { "cursor position",              test_card_cursor_position_changes_display   },
    { NULL,                           NULL                                        }
};

static const test_t ramdac_tests[] = {
    { "lock",             test_ramdac_lock             },
    { "start and offset", test_ramdac_start_and_offset },
    { "extended timing",  test_ramdac_extended_timing  },
    { "pixel clock",      test_ramdac_pixel_clock      },
    { "cursor",           test_ramdac_cursor           },
    { NULL,               NULL                         }
};

static const test_t pfifo_tests[] = {
    { "gray pointers",              test_pfifo_gray_pointers              },
    { "ZX GET phase",               test_pfifo_zx_get_phase               },
    { "free count while held",      test_pfifo_free_count_while_held      },
    { "unknown handle",             test_pfifo_unknown_handle             },
    { "partial write runs out",     test_pfifo_partial_write_runs_out     },
    { "channel switch saves RAMFC", test_pfifo_channel_switch_saves_ramfc },
    { "DMA pusher",                 test_pfifo_dma_pusher                 },
    { "DMA page fault",             test_pfifo_dma_page_fault             },
    { "page table instance",        test_pfifo_page_table_instance        },
    { "CACHE0 recovery",            test_pfifo_cache0_recovery            },
    { NULL,                         NULL                                  }
};

static const test_t pgraph_tests[] = {
    { "ROP truth tables",                test_pgraph_rop_truth_tables            },
    { "rect fill",                       test_pgraph_rect_fill                   },
    { "user clip",                       test_pgraph_user_clip                   },
    { "LIN leaves its last pixel",       test_pgraph_lin_leaves_last_pixel       },
    { "blit",                            test_pgraph_blit                        },
    { "RGB555 overlapping copy",         test_pgraph_rgb555_overlapping_copy     },
    { "invalid method traps",            test_pgraph_invalid_method_traps        },
    { "notify",                          test_pgraph_notify                      },
    { "timed fill holds the FIFO",       test_pgraph_timed_fill_holds_fifo       },
    { "alarm during work",               test_pgraph_alarm_during_work           },
    { "reset cancels work",              test_pgraph_reset_cancels_work          },
    { "notifier pages",                  test_pgraph_notifier_pages              },
    { "M2MF readback",                   test_pgraph_m2mf_readback               },
    { "M2MF upload",                     test_pgraph_m2mf_upload                 },
    { "M2MF limit fault",                test_pgraph_m2mf_limit_fault            },
    { "invalid channel context",         test_pgraph_invalid_channel_context     },
    { "channel switch keeps the method", test_pgraph_channel_switch_keeps_method },
    { NULL,                              NULL                                    }
};

static const test_t d3d0_tests[] = {
    { "timed triangle",                     test_d3d0_timed_triangle                 },
    { "triangle",                           test_d3d0_triangle                       },
    { "triangle reaches BAR1",              test_d3d0_triangle_reaches_bar1          },
    { "vblank scanout",                     test_d3d0_vblank_scanout                 },
    { "fog byte",                           test_d3d0_fog_byte                       },
    { "Morton texels",                      test_d3d0_morton_texels                  },
    { "texture DMA pages",                  test_d3d0_texture_dma_pages              },
    { "texel origin",                       test_d3d0_texel_origin                   },
    { "coordinates weighted once",          test_d3d0_coordinates_weighted_once      },
    { "texture times vertex alpha",         test_d3d0_texture_times_vertex_alpha     },
    { "XRGB vertex",                        test_d3d0_xrgb_vertex                    },
    { "source alpha one",                   test_d3d0_source_alpha_one               },
    { "screen depth",                       test_d3d0_screen_depth                   },
    { "RGB555 blit keeps the triangle",     test_d3d0_rgb555_blit_keeps_triangle     },
    { "system notifier keeps the triangle", test_d3d0_system_notifier_keeps_triangle },
    { "raster state keeps the triangle",    test_d3d0_raster_state_keeps_triangle    },
    { "solid fills keep the triangle",      test_d3d0_solid_fills_keep_triangle      },
    { NULL,                                 NULL                                     }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
    { "card",   card_tests   },
    { "ramdac", ramdac_tests },
    { "pfifo",  pfifo_tests  },
    { "pgraph", pgraph_tests },
    { "d3d0",   d3d0_tests   }
};

int
main(int argc, char **argv)
{
    int ran = 0;

    for (unsigned g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (argc > 1 && strcmp(argv[1], groups[g].name))
            continue;
        for (const test_t *t = groups[g].tests; t->name; t++) {
            const int before = failures;

            t->run();
            if (failures != before)
                fprintf(stderr, "FAILED: %s: %s\n", groups[g].name, t->name);
            ran++;
        }
    }
    if (!ran) {
        fprintf(stderr, "no test group %s\n", argc > 1 ? argv[1] : "");
        return EXIT_FAILURE;
    }
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
