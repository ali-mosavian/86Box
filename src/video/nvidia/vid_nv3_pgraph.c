/*
 * 86Box NVIDIA RIVA 128 (NV3) PGRAPH: its registers, object contexts,
 * traps, interrupts, notifiers and DMA objects, and the guest time its work
 * takes. Register masks, resets and method processing follow envytools
 * (hwtest/pgraph_state.cc, hwtest/pgraph_mthd.cc, nvhw/pgraph.c); the classes'
 * methods are vid_nv3_classes.c's.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include "vid_nv.h"

#define NV3_PGRAPH_BASE      0x400000u
#define NV3_CONTEXT_MASK     0x3ff3f71fu
#define NV3_NOTIFY_PENDING   (1u << 16)
#define NV3_CORE_CLOCK       100000000u /* NVIDIA's nominal 100 MHz, a pixel a cycle */
#define NV3_CONTEXT_INSTANCE 0xffffu

/* PGRAPH registers, from its base */
enum {
    NV3_DEBUG_0          = 0x080,
    NV3_DEBUG_1          = 0x084,
    NV3_DEBUG_2          = 0x088,
    NV3_DEBUG_3          = 0x08c,
    NV3_INTR             = 0x100,
    NV3_INVALID          = 0x104,
    NV3_INTR_ENABLE      = 0x140,
    NV3_INVALID_ENABLE   = 0x144,
    NV3_CTX_SWITCH       = 0x180,
    NV3_CTX_CONTROL      = 0x190,
    NV3_CTX_USER         = 0x194,
    NV3_CTX_CACHE        = 0x1a0,
    NV3_VTX_X            = 0x400,
    NV3_VTX_Z            = 0x580,
    NV3_X_MISC           = 0x500,
    NV3_Y_MISC           = 0x504,
    NV3_VALID            = 0x508,
    NV3_MISC32_0         = 0x50c,
    NV3_MISC24_0         = 0x510,
    NV3_XY_MISC_0        = 0x514,
    NV3_XY_MISC_1        = 0x518,
    NV3_XY_MISC_3        = 0x520,
    NV3_XY_CLIP          = 0x524,
    NV3_ICLIP_XMAX       = 0x534,
    NV3_ICLIP_YMAX       = 0x538,
    NV3_UCLIP_XMIN       = 0x53c,
    NV3_UCLIP_YMIN       = 0x540,
    NV3_UCLIP_XMAX       = 0x544,
    NV3_UCLIP_YMAX       = 0x548,
    NV3_SRC_CANVAS_MIN   = 0x550,
    NV3_SRC_CANVAS_MAX   = 0x554,
    NV3_DST_CANVAS_MIN   = 0x558,
    NV3_DST_CANVAS_MAX   = 0x55c,
    NV3_OCLIP_XMIN       = 0x560,
    NV3_OCLIP_YMIN       = 0x564,
    NV3_OCLIP_XMAX       = 0x568,
    NV3_OCLIP_YMAX       = 0x56c,
    NV3_MISC24_1         = 0x570,
    NV3_TLV_XY           = 0x5c0,
    NV3_TLV_Z            = 0x5c8,
    NV3_PATT_MONO_RGB0   = 0x600,
    NV3_PATT_MONO_A0     = 0x604,
    NV3_PATT_MONO_RGB1   = 0x608,
    NV3_PATT_MONO_A1     = 0x60c,
    NV3_PATTERN_SHAPE    = 0x618,
    NV3_BITMAP_COLOR_0   = 0x61c,
    NV3_ROP              = 0x624,
    NV3_CHROMA           = 0x62c,
    NV3_SURF_OFFSET      = 0x630,
    NV3_BETA             = 0x640,
    NV3_D3D0_CONFIG      = 0x644,
    NV3_SURF_PITCH       = 0x650,
    NV3_CTX_SWITCH_B     = 0x680,
    NV3_NOTIFY           = 0x684,
    NV3_CTX_SWITCH_I     = 0x688,
    NV3_CTX_SWITCH_C     = 0x68c,
    NV3_CLIPRECT_MIN0    = 0x690,
    NV3_CLIPRECT_CTRL    = 0x6a0,
    NV3_FIFO             = 0x6a4,
    NV3_SURF_FORMAT      = 0x6a8,
    NV3_STATUS           = 0x6b0,
    NV3_TRAPPED_ADDR     = 0x6b4,
    NV3_TRAPPED_DATA     = 0x6b8,
    NV3_TRAPPED_INST     = 0x6bc,
    NV3_D3D0_ALPHA       = 0x6c8,
    NV3_DMA_INTR         = 0x1100,
    NV3_DMA_INTR_ENABLE  = 0x1140,
    NV3_DMA_FLAGS        = 0x1210,
    NV3_DMA_PTE          = 0x1230,
    NV3_DMA_PTE_TAG      = 0x1240,
    NV3_DMA_INST         = 0x1280,
    NV3_M2MF_LINE_COUNT  = 0x1290,
    NV3_DMA_LINEAR_LIMIT = 0x1400,
    NV3_M2MF_FORMAT      = 0x1840
};

#define NV3_INTR_INVALID        (1u << 0)
#define NV3_INTR_CONTEXT_SWITCH (1u << 4)
#define NV3_INTR_VBLANK         (1u << 8)
#define NV3_INTR_NOTIFY         (1u << 28)
#define NV3_INVALID_METHOD      (1u << 0)
#define NV3_INVALID_DATA        (1u << 4)
#define NV3_INVALID_DOUBLE      (1u << 12)
#define NV3_INVALID_SWITCH      (1u << 16) /* a notify was pending at an object switch */
#define NV3_STATUS_BUSY         (1u << 0)
#define NV3_STATUS_NOTIFY       (1u << 8)

static uint32_t *
nv3_reg(nv_t *d, uint32_t reg)
{
    return &d->nv3.graph.regs[(reg & 0x1fff) >> 2];
}

static uint32_t
nv3_get(const nv_t *d, uint32_t reg)
{
    return d->nv3.graph.regs[(reg & 0x1fff) >> 2];
}

static int
nv3_bit(const nv_t *d, uint32_t reg, unsigned bit)
{
    return (nv3_get(d, reg) >> bit) & 1;
}

uint32_t
nv3_pgraph_get(const nv_t *d, uint32_t reg)
{
    return nv3_get(d, reg);
}

uint32_t *
nv3_pgraph_reg(nv_t *d, uint32_t reg)
{
    return nv3_reg(d, reg);
}

/* The bits a register keeps of a write. */
static uint32_t
nv3_write_mask(const nv_t *d, uint32_t reg)
{
    if (reg >= NV3_CTX_CACHE && reg < NV3_CTX_CACHE + 0x20)
        return NV3_CONTEXT_MASK;
    if (reg >= NV3_VTX_X && reg < NV3_X_MISC)
        return 0xffffffffu;
    if (reg >= NV3_VTX_Z && reg < NV3_TLV_XY)
        return 0xffffffu;
    if (reg >= NV3_SURF_OFFSET && reg < NV3_SURF_OFFSET + 0x10)
        return d->chip->surface_offset_mask;
    if (reg >= NV3_SURF_PITCH && reg < NV3_SURF_PITCH + 0x10)
        return 0x1ff0;
    if (reg >= NV3_CLIPRECT_MIN0 && reg < NV3_CLIPRECT_CTRL)
        return 0xffffffffu;
    switch (reg) {
        case NV3_DEBUG_0:
            return 0x13311110;
        case NV3_DEBUG_1:
            return 0x10113301;
        case NV3_DEBUG_2:
            return 0x1133f111;
        case NV3_DEBUG_3:
            return 0x1173ff31;
        case NV3_INTR_ENABLE:
            return 0x11111111;
        case NV3_INVALID_ENABLE:
            return 0x00011111;
        case NV3_CTX_SWITCH:
            return NV3_CONTEXT_MASK;
        case NV3_CTX_CONTROL:
            return 0x11010003;
        case NV3_CTX_USER:
            return 0x7f1fe000;
        case NV3_X_MISC:
        case NV3_Y_MISC:
            return 0x300000ff;
        case NV3_MISC24_0:
        case NV3_MISC24_1:
            return 0xffffff;
        case NV3_XY_MISC_0:
            return 0xf013ffff;
        case NV3_XY_MISC_1:
        case NV3_XY_MISC_1 + 4:
            return 0x0f177331;
        case NV3_XY_MISC_3:
            return 0x7f7f1111;
        case NV3_ICLIP_XMAX:
        case NV3_ICLIP_YMAX:
        case NV3_UCLIP_XMIN:
        case NV3_UCLIP_YMIN:
        case NV3_UCLIP_XMAX:
        case NV3_UCLIP_YMAX:
        case NV3_OCLIP_XMIN:
        case NV3_OCLIP_YMIN:
        case NV3_OCLIP_XMAX:
        case NV3_OCLIP_YMAX:
            return 0x3ffff;
        case NV3_SRC_CANVAS_MIN:
        case NV3_SRC_CANVAS_MAX:
        case NV3_DST_CANVAS_MIN:
        case NV3_DST_CANVAS_MAX:
            return d->chip->graph_canvas_mask;
        case NV3_TLV_Z:
            return 0xffff;
        case NV3_PATT_MONO_RGB0:
        case NV3_PATT_MONO_RGB1:
            return 0x3fffffff;
        case NV3_PATT_MONO_A0:
        case NV3_PATT_MONO_A1:
        case NV3_ROP:
            return 0xff;
        case NV3_PATTERN_SHAPE:
            return 3;
        case NV3_BITMAP_COLOR_0:
        case NV3_CHROMA:
            return 0x7fffffff;
        case NV3_BETA:
            return 0x7f800000;
        case NV3_D3D0_CONFIG:
            return 0xf77fbdf3;
        case NV3_CTX_SWITCH_B:
        case NV3_CTX_SWITCH_I:
        case NV3_DMA_INST:
            return 0xffff;
        case NV3_NOTIFY:
            return 0x00f1ffff;
        case NV3_CTX_SWITCH_C:
            return 0x1ffff;
        case NV3_CLIPRECT_CTRL:
            return 0x113;
        case NV3_FIFO:
            return 1;
        case NV3_SURF_FORMAT:
            return 0x7777;
        case NV3_STATUS:
        case NV3_TRAPPED_ADDR:
        case NV3_TRAPPED_DATA:
        case NV3_TRAPPED_INST:
            return 0;
        case NV3_D3D0_ALPHA:
            return 0xfff;
        case NV3_DMA_INTR_ENABLE:
            return 0x11111;
        case NV3_DMA_FLAGS:
            return 0x03010fff;
        case NV3_DMA_PTE:
            return 0xfffff003;
        case NV3_DMA_PTE_TAG:
            return 0xfffff000;
        case NV3_M2MF_LINE_COUNT:
            return 0x7ff;
        case NV3_DMA_LINEAR_LIMIT:
            return 0x3fffff;
        case NV3_M2MF_FORMAT:
            return 0x707;
        default:
            return 0xffffffffu;
    }
}

/* Guest time in nanoseconds, from the CPU's cycles. */
uint64_t
nv3_pgraph_now(nv_t *d)
{
    nv3_graph_t *g = &d->nv3.graph;

    if (tsc >= g->now_tsc)
        g->now += (double) (tsc - g->now_tsc) * 1000000000.0 / cpuclock;
    g->now_tsc = tsc;
    return (uint64_t) g->now;
}

/* Asks for the PGRAPH timer at the deadline, in whole CPU cycles, at least one. */
static void
nv3_schedule(nv_t *d)
{
    const nv3_graph_t *g = &d->nv3.graph;

    if (!g->deadline) {
        timer_disable(&d->graph_event);
        return;
    }
    const uint64_t now    = nv3_pgraph_now(d);
    const uint64_t ns     = g->deadline > now ? g->deadline - now : 1;
    const double   cycles = (double) TIMER_USEC * ns / (1000.0 * (double) (1ull << 32));
    uint64_t       whole  = cycles >= INT32_MAX ? INT32_MAX : (uint64_t) cycles;

    if (!whole || (double) whole < cycles)
        whole++;
    timer_set_delay_u64(&d->graph_event, whole << 32);
}

void
nv3_pgraph_reset(nv_t *d)
{
    nv3_graph_t   *g       = &d->nv3.graph;
    const double   now     = g->now;
    const uint64_t now_tsc = g->now_tsc;
    const int      untimed = g->untimed;

    memset(g, 0, sizeof(*g));
    g->now                      = now;
    g->now_tsc                  = now_tsc;
    g->untimed                  = untimed;
    *nv3_reg(d, NV3_FIFO)       = 1;
    *nv3_reg(d, NV3_D3D0_ALPHA) = 0x800;
    for (unsigned i = 0; i < 4; i++)
        *nv3_reg(d, NV3_XY_CLIP + 4 * i) = 0x55555555u;
    timer_disable(&d->graph_event);
}

/* DEBUG_0 bit 0 resets the drawing state. */
static void
nv3_reset_state(nv_t *d)
{
    *nv3_reg(d, NV3_BITMAP_COLOR_0) &= 0x3fffffff;
    *nv3_reg(d, NV3_DMA_INTR_ENABLE) = 0;
    *nv3_reg(d, NV3_XY_MISC_0) &= 0x100000;
    *nv3_reg(d, NV3_XY_MISC_1) &= 0x0f000000;
    *nv3_reg(d, NV3_XY_MISC_1 + 4) &= 0x0f000000;
    *nv3_reg(d, NV3_XY_MISC_3) &= ~0x1100u;
    *nv3_reg(d, NV3_X_MISC) &= 0x30000000;
    *nv3_reg(d, NV3_Y_MISC) &= 0x30000000;
    for (unsigned i = 0; i < 4; i++) {
        *nv3_reg(d, NV3_SURF_OFFSET + 4 * i) = 0;
        *nv3_reg(d, NV3_XY_CLIP + 4 * i)     = 0x55555555u;
    }
    *nv3_reg(d, NV3_D3D0_CONFIG) = 0;
    *nv3_reg(d, NV3_MISC24_0)    = 0;
    *nv3_reg(d, NV3_MISC24_1)    = 0;
    *nv3_reg(d, NV3_VALID)       = 0;
}

/* An object switch with DEBUG_2 bit 28, or a CTX_SWITCH write with bit 31, resets what does not outlive an object. */
static void
nv3_reset_volatile(nv_t *d)
{
    *nv3_reg(d, NV3_XY_MISC_0) = 0;
    *nv3_reg(d, NV3_BITMAP_COLOR_0) &= 0x3fffffff;
    *nv3_reg(d, NV3_XY_MISC_1) &= ~0x001440ffu;
    *nv3_reg(d, NV3_XY_MISC_1 + 4) &= ~0x001440feu;
    *nv3_reg(d, NV3_D3D0_ALPHA) = 0x800;
    *nv3_reg(d, NV3_MISC32_0) &= 0x00ff00ff;
    *nv3_reg(d, NV3_XY_MISC_3) &= ~0x11u;
    *nv3_reg(d, NV3_X_MISC) = 0;
    *nv3_reg(d, NV3_Y_MISC) = 0;
    *nv3_reg(d, NV3_VALID) &= 0xf0000000u;
    for (unsigned i = 0; i < 4; i++)
        *nv3_reg(d, NV3_XY_CLIP + 4 * i) = 0x55555555u;
}

/* An interrupt PGRAPH raises stops its FIFO until the resource manager restarts it. */
void
nv3_pgraph_raise(nv_t *d, uint32_t intr)
{
    *nv3_reg(d, NV3_INTR) |= intr;
    *nv3_reg(d, NV3_FIFO) &= ~1u;
}

int
nv3_pgraph_pending(const nv_t *d)
{
    return (nv3_get(d, NV3_INTR) & nv3_get(d, NV3_INTR_ENABLE) & ~NV3_INTR_VBLANK) != 0;
}

/* PDMA: invalid-method causes and the DMA engine. */
int
nv3_pgraph_dma_pending(const nv_t *d)
{
    return (nv3_get(d, NV3_INVALID) & nv3_get(d, NV3_INVALID_ENABLE)) || (nv3_get(d, NV3_DMA_INTR) & nv3_get(d, NV3_DMA_INTR_ENABLE));
}

int
nv3_pgraph_vblank_pending(const nv_t *d)
{
    return (nv3_get(d, NV3_INTR) & nv3_get(d, NV3_INTR_ENABLE) & NV3_INTR_VBLANK) != 0;
}

void
nv3_pgraph_vblank(nv_t *d)
{
    *nv3_reg(d, NV3_INTR) |= NV3_INTR_VBLANK;
    nv_pmc_update_irq(d);
}

/* DMA objects: a flags word (the adjustment in bits 11-0, a page table in bit 16, the target in bits 25-24), the
   limit, and the page table. */
nv3_dma_t
nv3_dma_object(nv_t *d, uint32_t instance)
{
    nv3_dma_t dma;

    dma.instance = instance & 0xffff;
    dma.flags    = nv_ramin_readl(d, dma.instance << 4);
    dma.limit    = nv_ramin_readl(d, (dma.instance << 4) + 4);
    dma.ok       = dma.instance != 0;
    return dma;
}

/* Translates a DMA offset into VRAM or system memory; 0 on a fault, which DMA_INTR latches. */
int
nv3_dma_translate(nv_t *d, const nv3_dma_t *dma, uint32_t offset, int write, uint32_t *address, int *vram)
{
    uint32_t physical;

    if (!dma->ok) {
        *nv3_reg(d, NV3_DMA_INTR) |= 1u << 0;
        return 0;
    }
    if (offset > dma->limit) {
        *nv3_reg(d, NV3_DMA_INTR) |= 1u << 12;
        return 0;
    }
    const uint32_t adjusted = offset + (dma->flags & 0xfff);
    if (dma->flags & (1u << 16)) {
        const uint32_t pte = nv_ramin_readl(d, (dma->instance << 4) + 8 + (adjusted >> 12) * 4);
        if (!(pte & 1)) {
            *nv3_reg(d, NV3_DMA_INTR) |= 1u << 4;
            return 0;
        }
        if (write && !(pte & 2)) {
            *nv3_reg(d, NV3_DMA_INTR) |= 1u << 8;
            return 0;
        }
        physical = (pte & 0xfffff000u) | (adjusted & 0xfff);
    } else
        physical = adjusted;
    *vram    = ((dma->flags >> 24) & 3) < 2;
    *address = *vram ? physical & d->svga.vram_mask : physical;
    return 1;
}

/* The work of a method: engine cycles at the core clock and bytes of memory traffic, overlapping, at the memory clock
   less what scanout takes. PGRAPH is busy, with `unit`'s STATUS bits, until it is done. */
void
nv3_pgraph_charge(nv_t *d, uint64_t engine_cycles, uint64_t vram_bytes, uint32_t unit)
{
    nv3_graph_t *g = &d->nv3.graph;

    if (g->untimed || (!engine_cycles && !vram_bytes))
        return;
    const uint64_t memory_clock   = (uint32_t) nv_pramdac_memory_clock(d);
    const uint64_t scanout_cycles = (d->scanout_bandwidth + 15ull) / 16;
    // Oversubscribed transient mode settings while the guest reprograms scanout leave the memory clock alone.
    const uint64_t available_clock = scanout_cycles < memory_clock ? memory_clock - scanout_cycles : memory_clock;
    const uint64_t memory_cycles   = (vram_bytes + 15) / 16;
    const uint64_t engine_ns       = (engine_cycles * 1000000000 + NV3_CORE_CLOCK - 1) / NV3_CORE_CLOCK;
    const uint64_t memory_ns       = available_clock ? (memory_cycles * 1000000000 + available_clock - 1) / available_clock : 0;

    if (!engine_ns && !memory_ns)
        return;
    g->busy |= NV3_STATUS_BUSY | unit;
    if (!g->deadline)
        g->deadline = nv3_pgraph_now(d);
    g->deadline += engine_ns > memory_ns ? engine_ns : memory_ns;
    nv3_schedule(d);
}

/* Writes notifier `slot` of DMA object `instance`: the time, and status 0, done. */
static void
nv3_write_notifier(nv_t *d, uint32_t instance, unsigned slot)
{
    const nv3_dma_t dma  = nv3_dma_object(d, instance);
    const uint64_t  time = nv_ptimer_time(d);
    const uint32_t  base = slot * 0x10;
    uint8_t         record[16];

    if (!dma.ok) {
        *nv3_reg(d, NV3_DMA_INTR) |= 1u << 16;
        return;
    }
    memset(record, 0, sizeof(record));
    for (unsigned i = 0; i < 8; i++)
        record[i] = (uint8_t) (time >> (8 * i));
    for (uint32_t done = 0; done < sizeof(record);) {
        const uint32_t offset = base + done;
        uint32_t       address;
        int            vram;

        if (!nv3_dma_translate(d, &dma, offset, 1, &address, &vram)) {
            done++;
            continue;
        }
        uint64_t count = sizeof(record) - done;
        if ((uint64_t) dma.limit - offset + 1 < count)
            count = (uint64_t) dma.limit - offset + 1;
        if (0x1000 - (address & 0xfff) < count)
            count = 0x1000 - (address & 0xfff);
        if (vram) {
            if (d->svga.vram_mask + 1 - address < count)
                count = d->svga.vram_mask + 1 - address;
            nv_gfx3d_cpu_access(d, address, (uint32_t) count);
            for (uint32_t i = 0; i < count; i++)
                nv_pfb_vram_writeb(d, address + i, record[done + i]);
            nv_gfx3d_cpu_written(d, address, (uint32_t) count);
        } else
            nv_dma_bus_write(d, address, record + done, (unsigned) count);
        done += (uint32_t) count;
    }
}

/* A notifier written now, or when PGRAPH's work completes; with `interrupt`, the notify interrupt with it. */
void
nv3_pgraph_notify(nv_t *d, uint32_t instance, unsigned slot, int interrupt)
{
    nv3_graph_t *g = &d->nv3.graph;

    if (g->deadline) {
        g->completions[g->completion_count++] = (nv3_completion_t) { instance, slot, interrupt };
        return;
    }
    nv3_write_notifier(d, instance, slot);
    if (interrupt)
        nv3_pgraph_raise(d, NV3_INTR_NOTIFY);
}

/* The work done by `now`: the notifiers it held are written, and PGRAPH is idle. */
static int
nv3_retire(nv_t *d, uint64_t now)
{
    nv3_graph_t *g = &d->nv3.graph;

    if (!g->deadline || now < g->deadline)
        return 0;
    g->deadline = 0;
    g->busy     = 0;
    for (unsigned i = 0; i < g->completion_count; i++) {
        const nv3_completion_t *completion = &g->completions[i];
        nv3_write_notifier(d, completion->instance, completion->slot);
        if (completion->interrupt)
            nv3_pgraph_raise(d, NV3_INTR_NOTIFY);
    }
    g->completion_count = 0;
    timer_disable(&d->graph_event);
    return 1;
}

/* Before each host access, and when the PGRAPH timer expires: work done by now completes, and PFIFO feeds PGRAPH
   on. */
void
nv3_pgraph_service(nv_t *d)
{
    if (d->nv3.graph.deadline && nv3_retire(d, nv3_pgraph_now(d)))
        nv3_pfifo_pull(d);
}

void
nv3_pgraph_timer(void *priv)
{
    nv_t *d = priv;

    nv3_pgraph_service(d);
    if (d->nv3.graph.deadline)
        nv3_schedule(d);
}

/* Whether PGRAPH takes a method of the channel now: it is idle, its FIFO runs and the channel's context is loaded.
   A channel without a valid context traps for the resource manager to load it. */
int
nv3_pgraph_accept(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method, uint32_t data, uint32_t context)
{
    if (d->nv3.graph.deadline || !(nv3_get(d, NV3_FIFO) & 1))
        return 0;
    if (nv3_bit(d, NV3_CTX_CONTROL, 16) && ((nv3_get(d, NV3_CTX_USER) >> 24) & 0x7f) == channel)
        return 1;
    *nv3_reg(d, NV3_TRAPPED_ADDR) = (method & 0x1ffc) | ((subchannel & 7) << 13) | (context & 0x1f0000) | ((channel & 0x7f) << 24);
    *nv3_reg(d, NV3_TRAPPED_DATA) = data;
    *nv3_reg(d, NV3_TRAPPED_INST) = context & NV3_CONTEXT_INSTANCE;
    nv3_pgraph_raise(d, NV3_INTR_CONTEXT_SWITCH);
    return 0;
}

/* A method no class takes. */
static void
nv3_trap(nv_t *d)
{
    if (nv3_bit(d, NV3_INVALID, 16))
        return;
    *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_METHOD;
    uint32_t       intr   = NV3_INTR_INVALID;
    const uint32_t notify = nv3_get(d, NV3_NOTIFY);
    if (!nv3_bit(d, NV3_INVALID, 4) && (notify & NV3_NOTIFY_PENDING) && ((notify >> 20) & 0xf))
        intr |= NV3_INTR_NOTIFY;
    nv3_pgraph_raise(d, intr);
}

/* The data a class's method refuses, with DEBUG_3 bit 20. */
static int
nv3_valid_data(uint32_t cls, uint32_t method, uint32_t data)
{
    switch (cls) {
        case NV3_CLASS_PATTERN:
            return method != 0x308 || data <= 2;
        case NV3_CLASS_SURFACE:
            return method != 0x300 || data == 0x1 || data == 0x01000000 || data == 0x01010000 || data == 0x01010001;
        case NV3_CLASS_D3D0:
            if (method == 0x308)
                return !(data & ~0xff31ffffu) && ((data >> 24) & 0xf) <= 0xb && (data >> 28) <= 0xb;
            if (method == 0x314)
                return (data & 3) <= 2 && ((data >> 12) & 3) && ((data >> 16) & 0xf) >= 1 && ((data >> 16) & 0xf) <= 8 && ((data >> 20) & 7) <= 4 && ((data >> 24) & 7) <= 4;
            if (method == 0x318)
                return ((data >> 8) & 0xf) >= 1 && ((data >> 8) & 0xf) <= 8;
            return 1;
        case NV3_CLASS_ZPOINT:
            return method != 0x304 || !(data & 0xffff);
        default:
            return 1;
    }
}

/* Method 104h: notify when the next method completes, type 1 with an interrupt. */
static void
nv3_notify_method(nv_t *d, uint32_t data)
{
    uint32_t *notify = nv3_reg(d, NV3_NOTIFY);

    if (data >= 0x10 && nv3_bit(d, NV3_DEBUG_3, 20) && !nv3_bit(d, NV3_INVALID, 16)) {
        *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_DATA;
        nv3_pgraph_raise(d, NV3_INTR_INVALID);
    }
    if (*notify & NV3_NOTIFY_PENDING) {
        if (!nv3_bit(d, NV3_INVALID, 16)) {
            *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_DOUBLE;
            nv3_pgraph_raise(d, NV3_INTR_INVALID);
        }
        return;
    }
    if (!nv3_bit(d, NV3_INVALID, 16) && !nv3_bit(d, NV3_INVALID, 4))
        *notify = (*notify & 0xffff) | NV3_NOTIFY_PENDING | ((data & 0xf) << 20);
}

static void
nv3_complete_notify(nv_t *d)
{
    uint32_t *notify = nv3_reg(d, NV3_NOTIFY);

    if (!(*notify & NV3_NOTIFY_PENDING))
        return;
    const unsigned type = (*notify >> 20) & 0xf;
    nv3_pgraph_notify(d, *notify & 0xffff, type == 1 ? 0 : type, type == 1);
    *notify &= ~(NV3_NOTIFY_PENDING | 0xf00000u);
}

/* The method of the object `context` names, on a subchannel of a channel: method 0 binds the object, switching the
   object contexts as DEBUG_1 and DEBUG_2 say; 104h notifies; the class takes the others or traps them. */
void
nv3_pgraph_submit(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method, uint32_t data, uint32_t context)
{
    nv3_graph_t   *g        = &d->nv3.graph;
    const uint32_t cls      = (context >> 16) & 0x1f;
    const uint32_t instance = context & NV3_CONTEXT_INSTANCE;

    g->previous_context           = nv3_get(d, NV3_CTX_SWITCH);
    *nv3_reg(d, NV3_TRAPPED_ADDR) = (method & 0x1ffc) | (subchannel << 13) | (cls << 16) | ((channel & 0x7f) << 24);
    *nv3_reg(d, NV3_TRAPPED_DATA) = data;
    *nv3_reg(d, NV3_TRAPPED_INST) = instance;

    if (subchannel != ((nv3_get(d, NV3_CTX_USER) >> 13) & 7) || !method) {
        if (!method)
            *nv3_reg(d, NV3_CTX_CACHE + 4 * subchannel) = nv_ramin_readl(d, instance << 4) & NV3_CONTEXT_MASK;
        *nv3_reg(d, NV3_CTX_USER) = (context & 0x1f0000) | (subchannel << 13) | ((channel & 0x7f) << 24);
        if (nv3_bit(d, NV3_DEBUG_1, 20))
            *nv3_reg(d, NV3_CTX_SWITCH) = nv3_get(d, NV3_CTX_CACHE + 4 * subchannel);
        if (nv3_bit(d, NV3_DEBUG_2, 28)) {
            nv3_reset_volatile(d);
            *nv3_reg(d, NV3_DEBUG_1) |= 1;
        } else
            *nv3_reg(d, NV3_DEBUG_1) &= ~1u;
        g->vertices = 0;
        if (nv3_get(d, NV3_NOTIFY) & NV3_NOTIFY_PENDING) {
            *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_SWITCH;
            nv3_pgraph_raise(d, NV3_INTR_INVALID);
        }
    }

    if (!nv3_get(d, NV3_INVALID) && ((nv3_get(d, NV3_DEBUG_3) >> 20) & 3) == 3 && method) {
        *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_DATA;
        nv3_pgraph_raise(d, NV3_INTR_INVALID);
    }

    // The DMA objects of the classes that reach memory, and of a notify, come from the object's instance.
    if (nv3_bit(d, NV3_DEBUG_1, 16) && instance != nv3_get(d, NV3_CTX_SWITCH_I) && (cls == NV3_CLASS_M2MF || cls == NV3_CLASS_SIFM || cls == NV3_CLASS_ITM || cls == NV3_CLASS_D3D0 || method == 0x104)) {
        const uint32_t word1          = nv_ramin_readl(d, (instance << 4) + 4);
        const uint32_t word2          = nv_ramin_readl(d, (instance << 4) + 8);
        *nv3_reg(d, NV3_CTX_SWITCH_I) = instance;
        *nv3_reg(d, NV3_CTX_SWITCH_B) = word1 & 0xffff;
        *nv3_reg(d, NV3_NOTIFY)       = (nv3_get(d, NV3_NOTIFY) & 0xf10000) | (word1 >> 16);
        *nv3_reg(d, NV3_CTX_SWITCH_C) = word2 & 0x1ffff;
    }

    if (!method)
        return;
    if (method == 0x104) {
        nv3_notify_method(d, data);
        return;
    }
    if (!nv3_valid_data(cls, method, data) && nv3_bit(d, NV3_DEBUG_3, 20) && !nv3_bit(d, NV3_INVALID, 16)) {
        *nv3_reg(d, NV3_INVALID) |= NV3_INVALID_DATA;
        nv3_pgraph_raise(d, NV3_INTR_INVALID);
    }

    const nv_class_t *object = d->classes[cls];
    if (!object || !object->method || object->method(d, object, channel, subchannel, method, data) <= 0) {
        nv3_trap(d);
        return;
    }
    nv3_complete_notify(d);
}

static uint32_t
nv3_pgraph_read(nv_t *d, uint32_t addr, int completes)
{
    const uint32_t reg = (addr - NV3_PGRAPH_BASE) & 0x1ffc;

    (void) completes;
    if (reg == NV3_STATUS)
        return d->nv3.graph.busy | (d->nv3.graph.completion_count ? NV3_STATUS_NOTIFY : 0);
    return nv3_get(d, reg);
}

static void
nv3_pgraph_write(nv_t *d, uint32_t addr, uint32_t value)
{
    const uint32_t reg = (addr - NV3_PGRAPH_BASE) & 0x1ffc;

    switch (reg) {
        case NV3_INTR:
        case NV3_INVALID:
        case NV3_DMA_INTR:
            *nv3_reg(d, reg) &= ~value;
            nv3_pfifo_pull(d);
            return;
        case NV3_DEBUG_0:
            if (value & 1)
                nv3_reset_state(d);
            break;
        case NV3_DEBUG_1:
            if (value & 0x10)
                *nv3_reg(d, NV3_XY_MISC_1) &= ~1u;
            break;
        case NV3_CTX_SWITCH:
            if ((value & 0x80000000u) && nv3_bit(d, NV3_DEBUG_2, 28)) {
                nv3_reset_volatile(d);
                *nv3_reg(d, NV3_DEBUG_1) |= 1;
            } else
                *nv3_reg(d, NV3_DEBUG_1) &= ~1u;
            break;
        case NV3_BETA:
            if (value & 0x80000000u)
                value = 0;
            break;
        default:
            if (reg >= NV3_CTX_CACHE && reg < NV3_CTX_CACHE + 0x20 && (nv3_get(d, NV3_FIFO) & 1)) {
                nv3_pfifo_pull(d);
                return;
            }
            break;
    }
    const uint32_t mask = nv3_write_mask(d, reg);
    *nv3_reg(d, reg)    = (nv3_get(d, reg) & ~mask) | (value & mask);
    nv3_pfifo_pull(d);
}

const nv_register_block_t nv3_pgraph_registers = { NV3_PGRAPH_BASE, NV3_PGRAPH_BASE + 0x1fff, nv3_pgraph_read,
                                                   nv3_pgraph_write };

/* At device init: PFIFO and PGRAPH from reset, and the classes PGRAPH takes. */
void
nv3_pgraph_init(nv_t *d)
{
    for (const nv_class_t *const *cls = d->chip->classes; *cls; cls++)
        d->classes[(*cls)->id] = *cls;
    d->nv3.graph.now_tsc = tsc;
    nv3_pfifo_reset(d);
    nv3_pgraph_reset(d);
}
