/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The RIVA 128 (NV3) as its driver programs it, for the NV3
 *          tests: the registers they reach, and the setup the
 *          NVIDIA-written XFree86 driver (riva_hw.c, LoadStateExt) makes
 *          of PMC, PTIMER, PFB, PFIFO and PGRAPH, its objects and their
 *          methods, on the rig of vid_nv3_rig.h.
 */
#ifndef VID_NV3_DRIVER_H
#define VID_NV3_DRIVER_H

#include <stdint.h>

#include "vid_nv3_rig.h"

/* BAR0 */
#define PMC_BOOT_0             0x000000u
#define PMC_INTR_0             0x000100u
#define PMC_INTR_EN_0          0x000140u
#define PMC_INTR_LINE          0x000160u
#define PMC_ENABLE             0x000200u
#define PMC_INTR_PFIFO         (1u << 8)
#define PMC_INTR_PGRAPH_DMA    (1u << 13)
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
#define PFIFO_CACHE_ERROR      0x002080u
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
#define PGRAPH_NOTIFY          0x400684u
#define PGRAPH_CTX_SWITCH_I    0x400688u
#define PGRAPH_CLIPRECT_CTRL   0x4006a0u
#define PGRAPH_FIFO            0x4006a4u
#define PGRAPH_SURF_FORMAT     0x4006a8u
#define PGRAPH_STATUS          0x4006b0u
#define PGRAPH_TRAPPED_ADDR    0x4006b4u
#define PGRAPH_TRAPPED_DATA    0x4006b8u
#define PGRAPH_TRAPPED_INST    0x4006bcu
#define PGRAPH_DMA_INTR        0x401100u
#define PGRAPH_DMA_INTR_EN     0x401140u
#define PGRAPH_DMA_CONTINUE    0x401200u
#define PGRAPH_DMA_INTR_NOTIFY (1u << 16)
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
#define CLASS_BETA    0x01u
#define CLASS_ROP     0x02u
#define CLASS_CHROMA  0x03u
#define CLASS_PLANE   0x04u
#define CLASS_CLIP    0x05u
#define CLASS_PATTERN 0x06u
#define CLASS_RECT    0x07u
#define CLASS_POINT   0x08u
#define CLASS_LINE    0x09u
#define CLASS_LIN     0x0au
#define CLASS_TRI     0x0bu
#define CLASS_GDI     0x0cu
#define CLASS_M2MF    0x0du
#define CLASS_SIFM    0x0eu
#define CLASS_BLIT    0x10u
#define CLASS_IFC     0x11u
#define CLASS_BITMAP  0x12u
#define CLASS_ITM     0x14u
#define CLASS_SIFC    0x15u
#define CLASS_D3D0    0x17u
#define CLASS_ZPOINT  0x18u
#define CLASS_SURF    0x1cu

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

static inline uint32_t
rd(nv3_rig_t *r, uint32_t offset)
{
    return nv3_rig_read(r, offset, 4);
}

static inline void
wr(nv3_rig_t *r, uint32_t offset, uint32_t value)
{
    nv3_rig_write(r, offset, value, 4);
}

static inline void
ramin_write(nv3_rig_t *r, uint32_t offset, uint32_t value)
{
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + offset, value, 4);
}

static inline uint32_t
ramin_read(nv3_rig_t *r, uint32_t offset)
{
    return nv3_rig_bar1_read(r, RAMIN_IN_BAR1 + offset, 4);
}

/* A RAMHT entry (4 KB table at 0) and the object's first instance words. */
static inline void
object(nv3_rig_t *r, uint32_t handle, uint32_t cls, uint32_t inst, uint32_t word0, uint32_t word1)
{
    const uint32_t hash = (handle ^ (handle >> 8) ^ (handle >> 16) ^ (handle >> 24)) & 0xff;

    ramin_write(r, hash * 16, handle);
    ramin_write(r, hash * 16 + 4, CTX_ENGINE | (cls << 16) | inst);
    ramin_write(r, inst << 4, word0);
    ramin_write(r, (inst << 4) + 4, word1);
}

/* A DMA object over video memory, base and size multiples of 4 KB. */
static inline void
dma_object(nv3_rig_t *r, uint32_t inst, uint32_t base, uint32_t size)
{
    ramin_write(r, inst << 4, 0x00010000);
    ramin_write(r, (inst << 4) + 4, size - 1);
    for (uint32_t i = 0; i < size / 4096; i++)
        ramin_write(r, (inst << 4) + 8 + 4 * i, (base + 4096 * i) | 3);
}

static inline void
method(nv3_rig_t *r, unsigned subchannel, uint32_t mthd, uint32_t data)
{
    wr(r, USER_BASE + subchannel * 0x2000 + mthd, data);
}

static inline uint32_t
free_count(nv3_rig_t *r)
{
    return nv3_rig_read(r, USER_BASE + 0x10, 2);
}

static inline uint8_t *
vram(nv3_rig_t *r)
{
    return nv3_rig_vram(r);
}

static inline uint8_t
px8(nv3_rig_t *r, unsigned x, unsigned y)
{
    return vram(r)[y * PITCH + x];
}

static inline uint16_t
vram16(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = vram(r);

    return (uint16_t) (bytes[address] | (bytes[address + 1] << 8));
}

static inline void
vram16_write(nv3_rig_t *r, uint32_t address, uint16_t value)
{
    uint8_t *bytes = vram(r);

    bytes[address]     = (uint8_t) value;
    bytes[address + 1] = (uint8_t) (value >> 8);
}

static inline uint16_t
px16(nv3_rig_t *r, unsigned x, unsigned y)
{
    return vram16(r, y * PITCH + 2 * x);
}

static inline void
rect(nv3_rig_t *r, unsigned subchannel, int x, int y, unsigned w, unsigned h)
{
    method(r, subchannel, 0x400, (uint32_t) (y & 0xffff) << 16 | (uint32_t) (x & 0xffff));
    method(r, subchannel, 0x404, h << 16 | w);
}

static inline void
crtc_write(nv3_rig_t *r, uint8_t index, uint8_t value)
{
    nv3_rig_out(r, 0x3d4, index);
    nv3_rig_out(r, 0x3d5, value);
}

static inline uint8_t
crtc_read(nv3_rig_t *r, uint8_t index)
{
    nv3_rig_out(r, 0x3d4, index);
    return nv3_rig_in(r, 0x3d5);
}

/* SR06: 57h unlocks the extended CRTC registers, anything else locks them. */
static inline void
lock(nv3_rig_t *r, uint8_t value)
{
    nv3_rig_out(r, 0x3c4, 6);
    nv3_rig_out(r, 0x3c5, value);
}

/* riva_hw.c LoadStateExt, NV3 path, with every surface at offset 0. format 1, 2, 3: 8, 16, 32 bpp. */
static inline void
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

static inline nv3_rig_t *
driven(int zx, uint32_t size, int timed, unsigned format)
{
    nv3_rig_t *r = nv3_rig_create(zx, size, timed);

    driver_init(r, format);
    return r;
}

static inline uint64_t
timer_value(nv3_rig_t *r)
{
    const uint32_t low = rd(r, PTIMER_TIME_LOW);

    return ((uint64_t) rd(r, PTIMER_TIME_HIGH) << 32) | low;
}

#endif
