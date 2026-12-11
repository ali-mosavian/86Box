/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's bus block (rreg-bus-*, rreg-pm-*): the R100 matrix's B
 *          and P rows that a register or packet shows. PCI configuration
 *          space (through sysfs and the MMIO mirror at F00h), the
 *          register and memory apertures, the CONFIG and bus interface
 *          registers, the PLL file and the engine clocks, the memory
 *          controller's map and the PCI GART, the host data path and
 *          surfaces, the bus-master DMA channels, interrupts, BIOS
 *          scratch registers and power management. It runs after
 *          rreg_core_cases.c and before the CP and engine blocks, and
 *          leaves the MC map, the clocks, SURFACE_CNTL, GEN_INT_CNTL (0)
 *          and the CP ring as it found them.
 *
 *          Expected values come from doc/hardware/ati-radeon-bus.md and
 *          ati-radeon-display.md, the Mobility M6 Register Reference
 *          Guide they quote (ATI RRG-216M6-00-01OEM, 2000), the boards'
 *          video BIOS tables, Linux radeon (2.6.32: r100.c, radeon_reg.h,
 *          radeon_bios.c, radeon_legacy_encoders.c), the X.Org DDX
 *          (xf86-video-ati) and Mesa (radeon_tile.c). The 7000 is the
 *          RV100 on PCI, the 7200 the R100 on AGP; r->tcl tells them
 *          apart.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

/* ---- names only this block uses ---- */

/* PCI configuration space (M6 RRG pp. 2-2 to 2-29) */
#define PCI_COMMAND      0x04
#define PCI_STATUS       0x06
#define PCI_CLASS_REV    0x08
#define PCI_CACHE_LINE   0x0c
#define PCI_LATENCY      0x0d
#define PCI_BAR0         0x10
#define PCI_BAR1         0x14
#define PCI_BAR2         0x18
#define PCI_ADAPTER_ID   0x2c
#define PCI_ROM          0x30
#define PCI_CAP_PTR      0x34
#define PCI_INT          0x3c
#define PCI_ADAPTER_ID_W 0x4c
#define PCI_PM           0x50
#define PCI_PMCSR        0x54
#define PCI_AGP          0x58
#define PCI_AGP_STATUS   0x5c
#define PCI_AGP_COMMAND  0x60
#define CMD_IO           0x0001
#define CMD_MEM          0x0002
#define CMD_BM           0x0004

/* MMIO */
#define BIOS_SCRATCH(n)         (BIOS_0_SCRATCH + 4 * (n))
#define BUS_CNTL                0x0030 /* BIOS_DIS_ROM [12], BUS_MASTER_DIS [6] */
#define BUS_CNTL1               0x0034
#define MEM_VGA_WP_SEL          0x0038
#define MEM_VGA_RP_SEL          0x003c
#define HI_STAT                 0x004c
#define CRTC_EXT_CNTL           0x0054 /* VGA_ATI_LINEAR [3], VGA_MEM_PS_EN [19] */
#define DAC_CNTL                0x0058 /* DAC_PDWN [15] */
#define CONFIG_XSTRAP           0x00e4
#define CONFIG_BONDS            0x00e8
#define CONFIG_APER_0_BASE      0x0100
#define CONFIG_APER_1_BASE      0x0104
#define CONFIG_APER_SIZE        0x0108
#define CONFIG_REG_1_BASE       0x010c
#define CONFIG_REG_APER_SIZE    0x0110
#define CONFIG_MEMSIZE_EMBEDDED 0x0114
#define TEST_DEBUG_MUX          0x0124
#define HDP_DEBUG               0x0138
#define SW_SEMAPHORE            0x013c
#define EXT_MEM_CNTL            0x0144
#define MC_STATUS               0x0150
#define MEM_INIT_LATENCY_TIMER  0x0154
#define MEM_SDRAM_MODE_REG      0x0158
#define NB_TOM                  0x015c
#define BM_STATUS               0x0160
#define PAD_AGPINPUT_DELAY      0x0164
#define PAD_CTLR_STRENGTH       0x0168
#define PAD_CTLR_UPDATE         0x016c
#define AGP_CNTL                0x0174
#define MEM_IO_CNTL_A0          0x0178
#define MEM_IO_CNTL_A1          0x017c
#define MEM_IO_CNTL_B0          0x0180
#define MEM_IO_CNTL_B1          0x0184
#define MC_DEBUG                0x0188
#define MEM_IO_OE_CNTL          0x018c
#define SEPROM_CNTL1            0x01c0
#define AIC_CNTL                0x01d0 /* PCIGART_TRANSLATE_EN [0], DIS_OUT_OF_PCI_GART_ACCESS [1] */
#define AIC_STAT                0x01d4
#define AIC_PT_BASE             0x01d8
#define AIC_LO_ADDR             0x01dc
#define AIC_HI_ADDR             0x01e0
#define AIC_TLB_ADDR            0x01e4
#define AIC_TLB_DATA            0x01e8
#define MEDIA_0_SCRATCH         0x01f0
#define MEDIA_1_SCRATCH         0x01f4
#define DMA_GUI                 0x0780 /* a channel's TABLE_ADDR; the others follow it */
#define DMA_VID                 0x07a0
#define SURF_LOWER(n)           (0x0b04 + 0x10 * (n))
#define SURF_UPPER(n)           (0x0b08 + 0x10 * (n))
#define SURF_INFO(n)            (0x0b0c + 0x10 * (n))
#define SURFACE_ACCESS_FLAGS    0x0bf8
#define SURFACE_ACCESS_CLR      0x0bfc
#define DAC_MACRO_CNTL          0x0d04 /* DAC_PDWN_R, _G, _B [18:16] (Linux radeon_reg.h) */
#define DP_CNTL                 0x16c0
#define DP_WRITE_MSK            0x16cc
#define DEFAULT_SC_BOTTOM_RIGHT 0x16e8

#define BIOS_DIS_ROM            0x00001000
#define BUS_MASTER_DIS          0x00000040
#define HDP_APER_CNTL           0x00800000
#define VGA_ATI_LINEAR          0x00000008
#define VGA_MEM_PS_EN           0x00080000
#define DAC_PDWN                0x00008000
#define PCIGART_TRANSLATE_EN    0x00000001
#define DIS_OUT_OF_PCI_GART     0x00000002

/* a DMA channel's registers from its TABLE_ADDR (M6 RRG pp. 2-135 to 2-137) */
#define DMA_TABLE 0x00
#define DMA_SRC   0x04
#define DMA_DST   0x08
#define DMA_CMD   0x0c
#define DMA_STAT  0x10
#define DMA_ACT   0x14

/* a descriptor's command dword */
#define DMA_SRC_SWAP(n) ((u32) (n) << 22)
#define DMA_DST_SWAP(n) ((u32) (n) << 24)
#define DMA_SAS         0x04000000
#define DMA_DAS         0x08000000
#define DMA_SAIC        0x10000000
#define DMA_DAIC        0x20000000
#define DMA_INTDIS      0x40000000
#define DMA_EOL         0x80000000

/* GEN_INT_CNTL / GEN_INT_STATUS (M6 RRG pp. 2-84 to 2-87; Linux r100d.h) */
#define INT_VBLANK   0x00000001
#define INT_VLINE    0x00000002
#define INT_VSYNC    0x00000004
#define INT_GUI_IDLE 0x00080000
#define INT_SW       0x02000000
#define INT_SW_SET   0x04000000
#define INT_GUIDMA   0x40000000
#define INT_VIDDMA   0x80000000

/* PLL indices (M6 RRG pp. 2-30 to 2-63) */
#define PLL_CLK_PIN_CNTL      0x01
#define PLL_VCLK_ECP_CNTL     0x08
#define PLL_M_SPLL_REF_FB_DIV 0x0a
#define PLL_AGP_PLL_CNTL      0x0b
#define PLL_SPLL_CNTL         0x0c
#define PLL_SCLK_CNTL         0x0d
#define PLL_MPLL_CNTL         0x0e
#define PLL_MDLL_CKO          0x0f
#define PLL_MDLL_RDCKA        0x10
#define PLL_MDLL_11           0x11 /* unnamed; the R100 BIOS writes it like MDLL_RDCKA */
#define PLL_MCLK_CNTL         0x12
#define PLL_TEST_CNTL         0x13 /* PLL_MASK_READ_B [9], TEST_COUNT [31:24] */
#define PLL_CLK_PWRMGT_CNTL   0x14
#define PLL_PLL_PWRMGT_CNTL   0x15
#define PLL_CG_MACRO_WRITE    0x16
#define PLL_CG_MACRO_DATA     0x18
#define PLL_DISP_MACRO_WRITE  0x1a
#define PLL_DISP_MACRO_DATA   0x1c
#define PLL_MCLK_MISC         0x1f
#define PLL_PIXCLKS_CNTL      0x2d
#define PLL_UNDECLARED        0x38 /* in neither the RRG nor the DDX */
#define PLL_WR_EN             0x80

#define PKT3_PAINT_MULTI      0x9a

#define REG_UNDECLARED        0x3ff0 /* no block claims it: the doc's "unclaimed" trace example */
#define SCRATCH2              (SCRATCH_REG0 + 8)
#define XTALIN_KHZ            27000 /* the boards' reference (BIOS PLL_INFO) */
#define PCICLK_KHZ            33333 /* PCICLK on PCI */
#define AGPCLK_KHZ            66667 /* PCICLK on AGP: the AGP CLK (M6 pinout p. 2-9, Table 2-4) */

/* The PCI GART window the cases use: Catalyst 6.2's on the 7000 (doc PCI GART). */
#define GART_LO    0xe4000000u
#define GART_PAGES 4

/* Video memory for the big buffers, above what the cases' small rr_alloc buffers reach from the heap's 4 MB; 8 MB on
   is clear on 32 and 64 MB boards. */
#define BIG_OFF  (8u << 20)
#define LOW_SAVE (256u << 10) /* the VGA planes the text console uses */

/* ---- helpers ---- */

static int
r100(rr *r)
{
    return r->tcl;
}

static void
wr16(rr *r, u32 off, u16 v)
{
    *(volatile u16 *) (r->mmio + off) = v;
}

static u32
cfg32(u32 off)
{
    return plat_cfg_read(off, 4);
}

static u32
cfg16(u32 off)
{
    return plat_cfg_read(off, 2);
}

static u32
cfg8(u32 off)
{
    return plat_cfg_read(off, 1);
}

/* A configuration dword checked through sysfs and through the MMIO mirror at F00h (which also puts the case in the
   trace: sysfs accesses are the kernel's and are not traced). */
static void
cfg_check(rr *r, const char *what, u32 off, u32 mask, u32 expected)
{
    char line[160];
    rr_check_mask(r, what, mask, expected, cfg32(off));
    rr_sprintf(line, sizeof(line), "%s (mirror F%02Xh)", what, off);
    rr_check_mask(r, line, mask, expected, rd(r, CONFIG_MIRROR + off));
}

/* A register, PLL register or configuration field written with v and read back; the old value goes back. */
static u32
rw_reg(rr *r, u32 reg, u32 v)
{
    u32 old = rd(r, reg);
    wr(r, reg, v);
    u32 got = rd(r, reg);
    wr(r, reg, old);
    return got;
}

static u32
rw_pll(rr *r, u32 index, u32 v)
{
    u32 old = rr_pll_rd(r, index);
    rr_pll_wr(r, index, v);
    u32 got = rr_pll_rd(r, index);
    rr_pll_wr(r, index, old);
    return got;
}

static u32
rw_cfg(u32 off, u32 size, u32 v)
{
    u32 old = plat_cfg_read(off, size);
    plat_cfg_write(off, size, v);
    u32 got = plat_cfg_read(off, size);
    plat_cfg_write(off, size, old);
    return got;
}

/* The CPU's time stamp counter, low half, and a busy wait on it: the windows here (a few microseconds) are below
   what gettimeofday resolves. */
static u32
tsc(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    (void) hi;
    return lo;
}

static u32
tsc_per_us(void)
{
    static u32 rate;
    if (!rate) {
        u32 t0 = plat_us();
        while (plat_us() == t0)
            ;
        u32 a = tsc();
        t0    = plat_us();
        while (plat_us() - t0 < 20000)
            ;
        u32 b = tsc(), t1 = plat_us();
        rate = (b - a) / (t1 - t0);
        if (!rate)
            rate = 1;
    }
    return rate;
}

static void
spin_us(u32 us)
{
    u32 n = us * tsc_per_us(), t0 = tsc();
    while (tsc() - t0 < n)
        ;
}

/* Within pct percent of want. */
static int
near(u32 got, u32 want, u32 pct)
{
    return got * 100u >= want * (100u - pct) && got * 100u <= want * (100u + pct);
}

/* VGA indexed registers and the VGA window */
static u8
vga_get(u16 port, u8 index)
{
    plat_outb(port, index);
    return plat_inb((u16) (port + 1));
}

static void
vga_set(u16 port, u8 index, u8 v)
{
    plat_outb(port, index);
    plat_outb((u16) (port + 1), v);
}

/* The first 256 KB of video memory (the text console's planes) kept and put back around a case that may write it
   through another view. */
static u32 low_copy[LOW_SAVE / 4];

static void
low_keep(rr *r)
{
    for (u32 i = 0; i < LOW_SAVE / 4; i++)
        low_copy[i] = vrd32(r, 4 * i);
}

static void
low_back(rr *r)
{
    for (u32 i = 0; i < LOW_SAVE / 4; i++)
        vwr32(r, 4 * i, low_copy[i]);
}

/* All of BAR0 (both 64 MB apertures), mapped once. */
static volatile u8 *
bar0_all(void)
{
    static volatile u8 *all;
    static int          tried;
    if (!tried) {
        u32 start, size;
        tried = 1;
        if (!plat_bar(0, &start, &size) && size >= 0x8000000u)
            all = plat_map_bar(0, 0x8000000u);
    }
    return all;
}

static u32
ap1_rd(rr *r, u32 off)
{
    (void) r;
    return *(volatile u32 *) (bar0_all() + 0x4000000u + off);
}

static void
ap1_wr(rr *r, u32 off, u32 v)
{
    (void) r;
    *(volatile u32 *) (bar0_all() + 0x4000000u + off) = v;
}

/* ---- the memory controller's map and the PCI GART ---- */

typedef struct mc_state {
    u32 fb, agp, agp_base, aic_cntl, pt, lo, hi;
} mc_state;

typedef struct gart {
    volatile u32 *pt;
    volatile u8  *page[GART_PAGES];
} gart;

static void
mc_save(rr *r, mc_state *s)
{
    s->fb       = rd(r, MC_FB_LOCATION);
    s->agp      = rd(r, MC_AGP_LOCATION);
    s->agp_base = rd(r, AGP_BASE);
    s->aic_cntl = rd(r, AIC_CNTL);
    s->pt       = rd(r, AIC_PT_BASE);
    s->lo       = rd(r, AIC_LO_ADDR);
    s->hi       = rd(r, AIC_HI_ADDR);
}

/* Puts the map back with the CP idle, as Linux r100_mc_program moves it. */
static void
mc_restore(rr *r, const mc_state *s)
{
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    wr(r, AIC_CNTL, s->aic_cntl);
    wr(r, AIC_PT_BASE, s->pt);
    wr(r, AIC_LO_ADDR, s->lo);
    wr(r, AIC_HI_ADDR, s->hi);
    wr(r, AGP_BASE, s->agp_base);
    wr(r, MC_AGP_LOCATION, s->agp);
    wr(r, MC_FB_LOCATION, s->fb);
}

/* The first MC address past video memory. */
static u32
fb_top(rr *r)
{
    return r->fb_mc + r->vram_size;
}

/* The FB window cut to video memory (POST leaves it over all 4 GB), so higher MC addresses reach the AGP window,
   the GART or the bus: (top & FFFF0000h) | start >> 16, as Linux r100_mc_program writes it. */
static void
mc_narrow(rr *r)
{
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    wr(r, MC_FB_LOCATION, ((fb_top(r) - 1) & 0xffff0000u) | (r->fb_mc >> 16));
}

/* GART_PAGES locked pages at GART_LO, page i at entry i, in Linux r100_pci_gart_enable's order: DIS_OUT, LO, HI,
   PT_BASE, then TRANSLATE_EN. 0 without system memory. */
static int
gart_on(rr *r, gart *g)
{
    g->pt = (volatile u32 *) rr_sys_alloc(r, 4096);
    if (!g->pt)
        return 0;
    for (u32 i = 0; i < GART_PAGES; i++) {
        g->page[i] = rr_sys_alloc(r, 4096);
        if (!g->page[i])
            return 0;
        g->pt[i] = rr_sys_bus(r, g->page[i]);
    }
    wr(r, AIC_CNTL, rd(r, AIC_CNTL) | DIS_OUT_OF_PCI_GART);
    wr(r, AIC_LO_ADDR, GART_LO);
    wr(r, AIC_HI_ADDR, GART_LO + (GART_PAGES - 1) * 4096);
    wr(r, AIC_PT_BASE, rr_sys_bus(r, g->pt));
    wr(r, AIC_CNTL, rd(r, AIC_CNTL) | PCIGART_TRANSLATE_EN);
    return 1;
}

/* The map saved, the FB window narrowed and a GART set up; 0 (map restored, case skipped) without one. */
static int
bus_begin(rr *r, mc_state *s, gart *g)
{
    mc_save(r, s);
    mc_narrow(r);
    if (!gart_on(r, g)) {
        mc_restore(r, s);
        rr_skip(r, "no locked system memory for the GART");
        return 0;
    }
    return 1;
}

/* A locked page whose bus address is at or above floor (outside the FB window), or 0. */
static volatile u8 *
sys_page_above(rr *r, u32 floor)
{
    for (u32 i = 0; i < 64; i++) {
        volatile u8 *p = rr_sys_alloc(r, 4096);
        if (!p)
            return 0;
        if (rr_sys_bus(r, p) >= floor)
            return p;
    }
    return 0;
}

static void
put32(volatile u8 *p, u32 off, u32 v)
{
    *(volatile u32 *) (p + off) = v;
}

static u32
get32(volatile u8 *p, u32 off)
{
    return *(volatile u32 *) (p + off);
}

/* An IB at an MC address, started from the ring (Linux r100_ring_ib_execute). */
static void
ib_at(rr *r, u32 mc, u32 dwords)
{
    u32 v[2] = { mc, dwords };
    rr_pkt0(r, CP_IB_BASE, 2, v);
}

/* A two-dword IB in system memory: a type-0 write of value to reg. */
static void
ib_put(volatile u8 *p, u32 reg, u32 value)
{
    put32(p, 0, RR_PKT0(reg, 1));
    put32(p, 4, value);
}

/* ---- the DMA channels ---- */

/* n descriptors (four dwords each: source, destination, command, 0) in video memory; the table's offset. */
static u32
dma_table(rr *r, const u32 *d, u32 n)
{
    u32 off = rr_alloc(r, n * 16, 16);
    for (u32 i = 0; i < n * 4; i++)
        vwr32(r, off + 4 * i, d[i]);
    return off;
}

static u32
dma_int(u32 chan)
{
    return chan == DMA_GUI ? INT_GUIDMA : INT_VIDDMA;
}

/* Starts the table at off on chan (a TABLE_ADDR write) and waits up to ms for the channel's GEN_INT_STATUS bit with
   GEN_INT_CNTL 0: 1 when it latched (then acknowledged). */
static int
dma_run(rr *r, u32 chan, u32 off, u32 ms)
{
    u32 bit = dma_int(chan);
    wr(r, GEN_INT_STATUS, bit);
    wr(r, chan + DMA_TABLE, rr_mc(r, off));
    u32 t0 = plat_ms();
    while (!(rd(r, GEN_INT_STATUS) & bit))
        if (plat_ms() - t0 > ms)
            return 0;
    wr(r, GEN_INT_STATUS, bit);
    return 1;
}

/* Waits up to ms for video memory dword off to read v. */
static int
vram_wait(rr *r, u32 off, u32 v, u32 ms)
{
    u32 t0 = plat_ms();
    while (vrd32(r, off) != v)
        if (plat_ms() - t0 > ms)
            return 0;
    return 1;
}

/* Dwords of video memory at off that differ from the count values from first, first + 1, ... */
static u32
vram_diff(rr *r, u32 off, u32 first, u32 count)
{
    u32 bad = 0;
    for (u32 i = 0; i < count; i++)
        bad += vrd32(r, off + 4 * i) != first + i;
    return bad;
}

static void
vram_count(rr *r, u32 off, u32 first, u32 count)
{
    for (u32 i = 0; i < count; i++)
        vwr32(r, off + 4 * i, first + i);
}

/* the endian swaps (M6 RRG: 1 bytes in each half, 2 all four, 3 the halves) */
static u32
swap_of(u32 v, u32 code)
{
    switch (code) {
        case 1:
            return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu);
        case 2:
            return (v << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
        case 3:
            return (v << 16) | (v >> 16);
        default:
            return v;
    }
}

/* ---- surfaces ---- */

typedef struct surf_state {
    u32 cntl, lo[8], up[8], info[8];
} surf_state;

static void
surf_save(rr *r, surf_state *s)
{
    s->cntl = rd(r, SURFACE_CNTL);
    for (u32 n = 0; n < 8; n++) {
        s->lo[n]   = rd(r, SURF_LOWER(n));
        s->up[n]   = rd(r, SURF_UPPER(n));
        s->info[n] = rd(r, SURF_INFO(n));
    }
}

static void
surf_restore(rr *r, const surf_state *s)
{
    wr(r, SURFACE_CNTL, 0x100);
    for (u32 n = 0; n < 8; n++) {
        wr(r, SURF_INFO(n), s->info[n] & 0x00f303ffu);
        wr(r, SURF_LOWER(n), s->lo[n]);
        wr(r, SURF_UPPER(n), s->up[n]);
    }
    wr(r, SURFACE_CNTL, s->cntl);
}

/* Surface n over bytes from lower (aperture offsets, 2 KB aligned). */
static void
surf_set(rr *r, u32 n, u32 lower, u32 bytes, u32 info)
{
    wr(r, SURF_LOWER(n), lower);
    wr(r, SURF_UPPER(n), lower + bytes - 1);
    wr(r, SURF_INFO(n), info);
}

#define SURF_PITCH 768 /* Catalyst 6.2's SURF0_INFO 30h: PITCHSEL x 16 bytes */
#define SURF_ROWS  16

/* ---- the 2D engine, for engine time ---- */

/* A w x h 32 bpp PAINT_MULTI at BIG_OFF with ROP3 rop, as Linux 2.6.32 radeon_state.c clears and the DDX's EXA
   fills: GMC DST_PITCH_OFFSET_CNTL, BRUSH_SOLID, datatype 6, SRC_DATATYPE_COLOR, CLR_CMP_CNTL_DIS. Put on the ring
   with its set-up; not kicked. */
static void
fill_emit(rr *r, u32 rop, u32 w, u32 h, u32 colour)
{
    u32 body[5] = { 0x100036d2u | (rop << 16), ((w * 4 / 64) << 22) | (rr_mc(r, BIG_OFF) >> 10), colour, 0,
                    (w << 16) | h };
    rr_pkt0_one(r, DP_WRITE_MSK, 0xffffffffu);
    rr_pkt0_one(r, DP_CNTL, 3);
    rr_pkt0_one(r, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fffu);
    rr_pkt3(r, PKT3_PAINT_MULTI, 5, body);
}

/* Microseconds from the kick to RBBM_STATUS idle for such a fill; 0 if it stuck. */
static u32
fill_us(rr *r, u32 rop, u32 w, u32 h)
{
    if (!rr_cp_wait(r, 2000))
        return 0;
    fill_emit(r, rop, w, h, 0x00a5c3e1u);
    u32 t0 = plat_us();
    if (!rr_cp_wait(r, 4000))
        return 0;
    return plat_us() - t0;
}

/* ---- interrupts as POST left them (the block's first GEN_INT_STATUS read) ---- */

static void
irq_reset(rr *r)
{
    if (!rr_case(r, "rreg-bus-irq-reset", "M6 RRG p. 2-86 (GUI_IDLE_STAT resets 1); idle RV100 dump GEN_INT_STATUS 00080C07h"))
        return;
    u32 st = rd(r, GEN_INT_STATUS), ev = INT_GUI_IDLE | INT_VBLANK | INT_VLINE | INT_VSYNC;
    rr_check(r, "GEN_INT_CNTL as POST left it", 0, rd(r, GEN_INT_CNTL));
    rr_check_mask(r, "GEN_INT_STATUS: GUI_IDLE and the CRTC's VBLANK, VLINE, VSYNC latched", ev, ev, st);
    /* The one RV100 dump reads 00080C07h: bits 10 and 11 (FP2_DETECT_STAT, VSYNC_DIFF_OVER_LIMIT_STAT, M6 RRG pp. 2-86,
       2-87) are the second head's events, and no source says what raised them on an idle board; no R100 dump gives
       the value. Reported, not checked. */
    rr_note(r, "idle RV100 dump: 00080C07h; bits 10 and 11 raised by an unknown event; no R100 dump");
    rr_info(r, r100(r) ? "GEN_INT_STATUS of the idle R100" : "GEN_INT_STATUS of the idle RV100", st);
    rr_note(r, "SNAPSHOT and GEYSERVILLE need events these boards cannot raise here");
}

/* ---- PCI configuration space ---- */

static void
pci_ids(rr *r)
{
    if (!rr_case(r, "rreg-bus-pci-ids", "M6 RRG pp. 2-2 to 2-9; dumps: 1002:5159 (7000), 1002:5144 (7200), class 030000h"))
        return;
    cfg_check(r, "VENDOR_ID 1002h, DEVICE_ID", 0x00, 0xffffffffu, 0x1002u | ((r100(r) ? 0x5144u : 0x5159u) << 16));
    cfg_check(r, "REVISION_ID 00h, PROG_IF 00h, SUB_CLASS 00h, BASE_CLASS 03h", PCI_CLASS_REV, 0xffffffffu, 0x03000000u);
    cfg_check(r, "HEADER 00h, BIST 00h", PCI_CACHE_LINE, 0xffff0000u, 0);
}

static void
pci_command(rr *r)
{
    if (!rr_case(r, "rreg-bus-pci-command", "M6 RRG p. 2-4: IO, MEM, BM, PAL_SNOOP, SERR, FAST_B2B RW; SPECIAL, MWI, PARITY read 0; AD_STEPPING 1"))
        return;
    u32 cmd = cfg16(PCI_COMMAND), keep = cmd & (CMD_IO | CMD_MEM | CMD_BM);
    rr_check_mask(r, "AD_STEPPING reads 1", 0x80, 0x80, cmd);
    plat_cfg_write(PCI_COMMAND, 2, keep | 0xff78); /* every other bit set, AD_STEPPING written 0 */
    u32 got = cfg16(PCI_COMMAND), mirror = rd(r, CONFIG_MIRROR + PCI_COMMAND) & 0xffff;
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    rr_check(r, "COMMAND after writing FF78h with the decodes kept", keep | 0x03a0, got);
    rr_check(r, "the same through the mirror (F04h)", keep | 0x03a0, mirror);
    rr_check(r, "COMMAND restored", cmd, cfg16(PCI_COMMAND));
}

static void
pci_misc(rr *r)
{
    if (!rr_case(r, "rreg-bus-pci-misc", "M6 RRG p. 2-8; dumps: CACHE_LINE, LATENCY, INTERRUPT_LINE RW; INTERRUPT_PIN 01h, MIN_GNT 08h, MAX_LAT 00h"))
        return;
    rr_check(r, "CACHE_LINE takes 10h", 0x10, rw_cfg(PCI_CACHE_LINE, 1, 0x10));
    rr_check(r, "LATENCY takes 40h", 0x40, rw_cfg(PCI_LATENCY, 1, 0x40));
    rr_check(r, "INTERRUPT_LINE takes 5Ah", 0x5a, rw_cfg(PCI_INT, 1, 0x5a));
    cfg_check(r, "INTERRUPT_PIN 01h (INTA), MIN_GNT 08h, MAX_LAT 00h", PCI_INT, 0xffffff00u, 0x00080100u);
}

static void
cap_chain(rr *r)
{
    if (!rr_case(r, "rreg-bus-cap-chain", "M6 RRG p. 2-6; dumps: 7000 CAP_PTR 50h to PM, AGP block at 58h unlinked; 7200 58h to AGP to PM"))
        return;
    u32 ids = 0, n = 0;
    for (u32 p = cfg8(PCI_CAP_PTR); p && n < 4; p = cfg8(p + 1), n++)
        ids = (ids << 8) | cfg8(p);
    if (r100(r)) {
        cfg_check(r, "CAP_PTR 58h", PCI_CAP_PTR, 0xff, 0x58);
        rr_check(r, "capability IDs along the chain: AGP 02h, PM 01h", 0x0201, ids);
    } else {
        cfg_check(r, "CAP_PTR 50h", PCI_CAP_PTR, 0xff, 0x50);
        rr_check(r, "capability IDs along the chain: PM 01h", 0x01, ids);
    }
    cfg_check(r, "AGP block at 58h: ID 02h, next 50h", PCI_AGP, 0xffff, 0x5002);
    cfg_check(r, "PM block at 50h: ID 01h, next 00h", PCI_PM, 0xffff, 0x0001);
}

static void
agp_status(rr *r)
{
    if (!rr_case(r, "rreg-bus-agp-status", "M6 RRG pp. 2-13, 2-14; dumps: AGP_CAP_ID 00205002h; AGP_STATUS 2F000207h (7200), 2F000200h (7000)"))
        return;
    cfg_check(r, "AGP_CAP_ID", PCI_AGP, 0xffffffffu, 0x00205002u);
    cfg_check(r, "AGP_STATUS", PCI_AGP_STATUS, 0xffffffffu, r100(r) ? 0x2f000207u : 0x2f000200u);
}

static void
agp_command(rr *r)
{
    if (!rr_case(r, "rreg-bus-agp-command", "M6 RRG p. 2-14; dumps: AGP_COMMAND 00000200h after POST; DATA_RATE, AGP_EN, RQ_DEPTH RW; SBA_EN reads 1"))
        return;
    cfg_check(r, "AGP_COMMAND as POST left it", PCI_AGP_COMMAND, 0xffffffffu, 0x00000200u);
    rr_check(r, "AGP_COMMAND after writing FFFFFFFFh", 0xff000307u, rw_cfg(PCI_AGP_COMMAND, 4, 0xffffffffu));
    rr_check(r, "AGP_COMMAND after writing 0: SBA_EN still 1", 0x00000200u, rw_cfg(PCI_AGP_COMMAND, 4, 0));
    rr_note(r, "no AGP driver set the bridge up: the rate and AGP_EN move no transfer here");
}

static void
pm_cap(rr *r)
{
    if (!rr_case(r, "rreg-pm-cap", "M6 RRG pp. 2-28, 2-29; dumps (01 00 02 06): PCI PM 1.1 with D1 and D2, no PME"))
        return;
    cfg_check(r, "PMI_CAP_ID 01h, next 00h, PMI_PMC_REG 0602h", PCI_PM, 0xffffffffu, 0x06020001u);
}

static void
pm_pmcsr(rr *r)
{
    if (!rr_case(r, "rreg-pm-pmcsr", "M6 RRG p. 2-29; PCI PM 1.1 3.2.4: POWER_STATE takes D1 and D2 as the PMC allows; PME and data fields read 0"))
        return;
    u32 csr = cfg16(PCI_PMCSR);
    plat_cfg_write(PCI_PMCSR, 2, 1);
    u32 d1 = cfg16(PCI_PMCSR);
    plat_cfg_write(PCI_PMCSR, 2, 0);
    plat_cfg_write(PCI_PMCSR, 2, 2);
    u32 d2 = cfg16(PCI_PMCSR);
    plat_cfg_write(PCI_PMCSR, 2, 0);
    spin_us(1000); /* PCI PM 1.1 Table 18: 200 us from D2 to D0 */
    u32 d0 = cfg16(PCI_PMCSR);
    plat_cfg_write(PCI_PMCSR, 2, 0xff00); /* PME_EN, DATA_SELECT, DATA_SCALE; PME_STATUS W1C */
    u32 fields = cfg16(PCI_PMCSR);
    plat_cfg_write(PCI_PMCSR, 2, csr & 3);
    rr_check(r, "PMCSR as POST left it (D0)", 0, csr);
    rr_check_mask(r, "POWER_STATE takes D1", 3, 1, d1);
    rr_check_mask(r, "POWER_STATE takes D2", 3, 2, d2);
    rr_check_mask(r, "POWER_STATE back in D0", 3, 0, d0);
    rr_check(r, "PME_EN, DATA_SELECT, DATA_SCALE, PME_STATUS after writing FF00h", 0, fields & 0xff00);
    cfg_check(r, "PMCSR and PMI_DATA in D0, registers decoding again", PCI_PMCSR, 0xff00ffffu, 0);
}

static void
subsys(rr *r)
{
    if (!rr_case(r, "rreg-bus-subsys", "M6 pinout p. 2-27: ADAPTER_ID loaded from ROM 74h-77h (013Bh, 001Ah); ADAPTER_ID_W (4Ch) its writable alias"))
        return;
    u32 id = r100(r) ? 0x001a1002u : 0x013b1002u;
    cfg_check(r, "ADAPTER_ID from the ROM", PCI_ADAPTER_ID, 0xffffffffu, id);
    cfg_check(r, "ADAPTER_ID_W reads the same", PCI_ADAPTER_ID_W, 0xffffffffu, id);
    rr_check(r, "ADAPTER_ID ignores writes to 2Ch", id, rw_cfg(PCI_ADAPTER_ID, 4, 0));
    plat_cfg_write(PCI_ADAPTER_ID_W, 4, 0x5a5a1002u);
    u32 a = cfg32(PCI_ADAPTER_ID), w = cfg32(PCI_ADAPTER_ID_W);
    plat_cfg_write(PCI_ADAPTER_ID_W, 4, id);
    rr_check(r, "ADAPTER_ID after writing 5A5A1002h to 4Ch", 0x5a5a1002u, a);
    rr_check(r, "ADAPTER_ID_W reads it back", 0x5a5a1002u, w);
    cfg_check(r, "ADAPTER_ID restored through 4Ch", PCI_ADAPTER_ID, 0xffffffffu, id);
}

static void
cfg_mirror(rr *r)
{
    if (!rr_case(r, "rreg-bus-cfg-mirror", "M6 RRG p. 2-13: MMIO F00h-FFFh reads configuration space; the mirror (AGP_COMMAND at F60h) is read only"))
        return;
    u32 bad = 0;
    for (u32 off = 0; off < 0x100; off += 4) {
        u32 c = cfg32(off), m = rd(r, CONFIG_MIRROR + off);
        if (c != m && bad++ < 4)
            rr_note(r, "%02Xh: configuration %08x, mirror %08x", off, c, m);
    }
    rr_check(r, "dwords of 00h-FFh where the mirror differs", 0, bad);
    u32 cmd = cfg32(PCI_AGP_COMMAND), line = cfg8(PCI_INT), id = cfg32(PCI_ADAPTER_ID_W);
    wr(r, CONFIG_MIRROR + PCI_AGP_COMMAND, 0xff000307u);
    wr8(r, CONFIG_MIRROR + PCI_INT, (u8) (line ^ 0xff));
    wr(r, CONFIG_MIRROR + PCI_ADAPTER_ID_W, 0x5a5a1002u);
    u32 cmd2 = cfg32(PCI_AGP_COMMAND), line2 = cfg8(PCI_INT), id2 = cfg32(PCI_ADAPTER_ID_W);
    plat_cfg_write(PCI_AGP_COMMAND, 4, cmd);
    plat_cfg_write(PCI_INT, 1, line);
    plat_cfg_write(PCI_ADAPTER_ID_W, 4, id);
    rr_check(r, "AGP_COMMAND after a write to F60h", cmd, cmd2);
    rr_check(r, "INTERRUPT_LINE after a write to F3Ch", line, line2);
    rr_check(r, "ADAPTER_ID_W after a write to F4Ch", id, id2);
}

/* The kernel's address for the expansion ROM (DEVICE/resource line 6), else the BAR's. */
static u32
rom_base(void)
{
    u32 base = 0, size = 0;
    if (plat_bar(6, &base, &size) || !base)
        base = cfg32(PCI_ROM) & 0xfffff800u;
    return base;
}

/* 1 if the ROM window at base shows 55AAh and a PCI data structure ("PCIR", vendor 1002h; PCI 2.2 6.3.1). */
static int
rom_visible(u32 base)
{
    volatile u8 *rom = plat_map_phys(base, 0x20000);
    if (!rom)
        return -1;
    int ok = 0;
    if (rom[0] == 0x55 && rom[1] == 0xaa) {
        u32 p = rom[0x18] | (u32) rom[0x19] << 8;
        ok    = p < 0x1fff0 && rom[p] == 'P' && rom[p + 1] == 'C' && rom[p + 2] == 'I' && rom[p + 3] == 'R'
            && rom[p + 4] == 0x02 && rom[p + 5] == 0x10;
    }
    plat_unmap(rom, 0x20000);
    return ok;
}

static void
rom_bar(rr *r)
{
    if (!rr_case(r, "rreg-bus-rom-bar", "M6 RRG p. 2-8: BIOS_ROM BASE [31:17] and BIOS_ROM_EN [0] place the image; PCI 2.2 6.3.1 header"))
        return;
    u32 base = rom_base(), old = cfg32(PCI_ROM);
    if (!base) {
        rr_skip(r, "the kernel gave the ROM no address");
        return;
    }
    rr_note(r, "ROM BAR %08x, the kernel's address %08x", old, base);
    plat_cfg_write(PCI_ROM, 4, base | 1);
    u32 on_reg = cfg32(PCI_ROM), on_mirror = rd(r, CONFIG_MIRROR + PCI_ROM);
    int on = rom_visible(base);
    plat_cfg_write(PCI_ROM, 4, base);
    int off = rom_visible(base);
    plat_cfg_write(PCI_ROM, 4, old);
    rr_check(r, "BIOS_ROM with the enable", base | 1, on_reg);
    rr_check(r, "the same through the mirror (F30h)", base | 1, on_mirror);
    rr_check(r, "55AAh and a PCIR structure for 1002h with BIOS_ROM_EN", 1, (u32) on);
    rr_check(r, "no image without BIOS_ROM_EN", 0, (u32) off);
}

static void
bios_dis_rom(rr *r)
{
    if (!rr_case(r, "rreg-bus-bios-dis-rom", "M6 RRG pp. 2-10, 2-394; Linux radeon_bios.c: BUS_CNTL BIOS_DIS_ROM hides the ROM; SEPROM_CNTL1 SCK_PRESCALE resets 04h"))
        return;
    u32 base = rom_base(), old = cfg32(PCI_ROM), bus = rd(r, BUS_CNTL);
    if (!base) {
        rr_skip(r, "the kernel gave the ROM no address");
        return;
    }
    plat_cfg_write(PCI_ROM, 4, base | 1);
    wr(r, BUS_CNTL, bus | BIOS_DIS_ROM);
    int hidden = rom_visible(base);
    wr(r, BUS_CNTL, bus & ~BIOS_DIS_ROM);
    int shown = rom_visible(base);
    wr(r, BUS_CNTL, bus);
    plat_cfg_write(PCI_ROM, 4, old);
    rr_check(r, "no image with BIOS_DIS_ROM", 0, (u32) hidden);
    rr_check(r, "the image with BIOS_DIS_ROM clear", 1, (u32) shown);
    u32 se = rd(r, SEPROM_CNTL1);
    rr_check_mask(r, "SEPROM_CNTL1 SCK_PRESCALE 04h (reset; the 7000's ASIC_INIT_1 writes it too)", 0xff000000u, 0x04000000u, se);
    rr_check_mask(r, "SCK_PRESCALE takes 0Ch, as Linux sets it to read the ROM", 0xff000000u, 0x0c000000u,
                  rw_reg(r, SEPROM_CNTL1, (se & 0x00ffffffu) | 0x0c000000u));
}

static void
bar_size(rr *r)
{
    if (!rr_case(r, "rreg-bus-bar-size", "dumps; M6 pinout p. 2-26 (ROM 73h AP_SIZE 00: 128 MB): BAR0 F8000008h, BAR1 FFFFFF01h, BAR2 FFFF0000h / FFF80000h, ROM FFFE0001h"))
        return;
    static const u32 reg[7] = { PCI_BAR0, PCI_BAR1, PCI_BAR2, 0x1c, 0x20, 0x24, PCI_ROM };
    u32              cmd = cfg16(PCI_COMMAND), old[7], got[7], back = 0;
    for (u32 i = 0; i < 7; i++)
        old[i] = cfg32(reg[i]);
    plat_cfg_write(PCI_COMMAND, 2, cmd & ~(CMD_IO | CMD_MEM)); /* no decode while a BAR spans the top */
    for (u32 i = 0; i < 7; i++)
        got[i] = rw_cfg(reg[i], 4, 0xffffffffu);
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    for (u32 i = 0; i < 7; i++)
        back += cfg32(reg[i]) != old[i];
    rr_check(r, "BAR0 sized: 128 MB, prefetchable memory", 0xf8000008u, got[0]);
    rr_check(r, "BAR1 sized: 256 I/O ports", 0xffffff01u, got[1]);
    rr_check(r, "BAR2 sized: 64 KB (RV100) or 512 KB (R100)", r100(r) ? 0xfff80000u : 0xffff0000u, got[2]);
    rr_check(r, "1Ch-24h unused", 0, got[3] | got[4] | got[5]);
    rr_check(r, "ROM BAR sized: 128 KB", 0xfffe0001u, got[6]);
    rr_check(r, "BARs that did not go back", 0, back);
    cfg_check(r, "BAR0 in place", PCI_BAR0, 0xffffffffu, old[0]);
    rr_note(r, "both ROMs strap AP_SIZE 00: the 64 and 256 MB BAR0 cannot be reached on these boards");
}

static void
decode_gate(rr *r)
{
    if (!rr_case(r, "rreg-bus-decode-gate", "PCI 2.2 COMMAND [1:0]; doc Placing the BARs: memory decode with MEM and a non-zero base, I/O with IO"))
        return;
    u32 cmd = cfg16(PCI_COMMAND), bar2 = cfg32(PCI_BAR2), probe = rr_alloc(r, 4096, 4096);
    u16 io   = (u16) (cfg32(PCI_BAR1) & 0xfffcu);
    u32 keep = rd(r, BIOS_SCRATCH(1));
    vwr32(r, probe, 0x5252d3c0u);
    plat_cfg_write(PCI_COMMAND, 2, cmd & ~CMD_MEM);
    u32 reg_off = rd(r, BIOS_SCRATCH(1)), mem_off = vrd32(r, probe);
    wr(r, BIOS_SCRATCH(1), ~keep);
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    u32 lost = rd(r, BIOS_SCRATCH(1));
    plat_cfg_write(PCI_COMMAND, 2, cmd & ~CMD_IO);
    u32 io_off = plat_inl((u16) (io + BIOS_SCRATCH(1)));
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    u32 io_on = plat_inl((u16) (io + BIOS_SCRATCH(1)));
    /* BAR2 at 0 with MEM on: closed, and low memory still RAM */
    volatile u8 *low = plat_map_phys(0, 4096);
    u32          ram = low ? get32(low, BIOS_SCRATCH(1)) : 0;
    plat_cfg_write(PCI_COMMAND, 2, cmd & ~CMD_MEM);
    plat_cfg_write(PCI_BAR2, 4, 0);
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    u32 zero_reg = rd(r, BIOS_SCRATCH(1)), zero_low = low ? get32(low, BIOS_SCRATCH(1)) : 0;
    plat_cfg_write(PCI_COMMAND, 2, cmd & ~CMD_MEM);
    plat_cfg_write(PCI_BAR2, 4, bar2);
    plat_cfg_write(PCI_COMMAND, 2, cmd);
    if (low)
        plat_unmap(low, 4096);
    rr_check(r, "registers with COMMAND MEM clear", 0xffffffffu, reg_off);
    rr_check(r, "video memory with COMMAND MEM clear", 0xffffffffu, mem_off);
    rr_check(r, "a register write with MEM clear is lost", keep, lost);
    rr_check(r, "the I/O BAR with COMMAND IO clear", 0xffffffffu, io_off);
    rr_check(r, "the I/O BAR with IO set", keep, io_on);
    rr_check(r, "registers with BAR2 at 0", 0xffffffffu, zero_reg);
    rr_check(r, "physical 14h still RAM with BAR2 at 0", ram, zero_low);
    rr_check(r, "registers with BAR2 back", keep, rd(r, BIOS_SCRATCH(1)));
}

/* ---- register and memory apertures ---- */

static void
reg_aper1(rr *r)
{
    if (!rr_case(r, "rreg-bus-reg-aper1", "M6 RRG p. 2-7; dumps: register aperture 1 at BAR2 + 8000h reaches the same 32 KB file"))
        return;
    u32 old = rd(r, BIOS_SCRATCH(1));
    wr(r, 0x8000 + BIOS_SCRATCH(1), 0x5252a1a1u);
    u32 via0 = rd(r, BIOS_SCRATCH(1));
    wr(r, BIOS_SCRATCH(1), 0x5252a0a0u);
    u32 via1 = rd(r, 0x8000 + BIOS_SCRATCH(1));
    wr(r, BIOS_SCRATCH(1), old);
    rr_check(r, "a write through aperture 1 read through aperture 0", 0x5252a1a1u, via0);
    rr_check(r, "a write through aperture 0 read through aperture 1", 0x5252a0a0u, via1);
    rr_check(r, "CONFIG_MEMSIZE through aperture 1", rd(r, CONFIG_MEMSIZE), rd(r, 0x8000 + CONFIG_MEMSIZE));
}

static void
bar2_repeat(rr *r)
{
    if (!rr_case(r, "rreg-bus-bar2-repeat", "dumps; Linux radeon_device.c: the R100's 512 KB BAR2 repeats the 32 KB file"))
        return;
    u32 start, size;
    if (plat_bar(2, &start, &size) || size < 0x80000) {
        rr_skip(r, "BAR2 is 64 KB on this board (the row is the R100's)");
        return;
    }
    volatile u8 *bar = plat_map_bar(2, 0x80000);
    if (!bar) {
        rr_skip(r, "cannot map all of BAR2");
        return;
    }
    u32 old = rd(r, BIOS_SCRATCH(1));
    put32(bar, 0x78000 + BIOS_SCRATCH(1), 0x5252b17bu);
    u32 via0 = rd(r, BIOS_SCRATCH(1)), at48 = get32(bar, 0x48000 + BIOS_SCRATCH(0));
    wr(r, BIOS_SCRATCH(1), old);
    plat_unmap(bar, 0x80000);
    rr_check(r, "a write at BAR2 + 78014h read at 14h", 0x5252b17bu, via0);
    rr_check(r, "BIOS_0_SCRATCH at BAR2 + 48010h", rd(r, BIOS_SCRATCH(0)), at48);
}

static void
io_bar(rr *r)
{
    if (!rr_case(r, "rreg-bus-io-bar", "M6 RRG p. 2-14 (IOReg); 7000 POST trace: the 256 ports reach registers 00h-FFh, MM_INDEX/MM_DATA at +0 and +4"))
        return;
    u16 io  = (u16) (cfg32(PCI_BAR1) & 0xfffcu);
    u32 old = rd(r, BIOS_SCRATCH(1)), index = rd(r, MM_INDEX);
    rr_check(r, "BIOS_0_SCRATCH at port +10h", rd(r, BIOS_SCRATCH(0)), plat_inl((u16) (io + BIOS_SCRATCH(0))));
    plat_outl((u16) (io + BIOS_SCRATCH(1)), 0x52521010u);
    rr_check(r, "a port write at +14h read through MMIO", 0x52521010u, rd(r, BIOS_SCRATCH(1)));
    plat_outb((u16) (io + BIOS_SCRATCH(1) + 2), 0xa5);
    rr_check(r, "a byte port write at +16h", 0x52a51010u, rd(r, BIOS_SCRATCH(1)));
    plat_outl((u16) (io + MM_INDEX), MEM_INIT_LATENCY_TIMER);
    rr_check(r, "MEM_INIT_LATENCY_TIMER through the MM_INDEX and MM_DATA ports", rd(r, MEM_INIT_LATENCY_TIMER),
             plat_inl((u16) (io + MM_DATA)));
    wr(r, MM_INDEX, index);
    wr(r, BIOS_SCRATCH(1), old);
}

static void
mm_index(rr *r)
{
    if (!rr_case(r, "rreg-bus-mm-index", "M6 RRG pp. 2-14, 2-15: MM_INDEX selects a register, MM_DATA reaches it by byte lanes"))
        return;
    u32 index = rd(r, MM_INDEX), old = rd(r, BIOS_SCRATCH(2));
    wr(r, MM_INDEX, MEM_INIT_LATENCY_TIMER);
    rr_check(r, "MM_DATA reads MEM_INIT_LATENCY_TIMER", rd(r, MEM_INIT_LATENCY_TIMER), rd(r, MM_DATA));
    wr(r, MM_INDEX, BIOS_SCRATCH(2));
    wr(r, MM_DATA, 0x11223344u);
    rr_check(r, "MM_DATA writes BIOS_2_SCRATCH", 0x11223344u, rd(r, BIOS_SCRATCH(2)));
    wr8(r, MM_DATA + 1, 0xaa);
    wr16(r, MM_DATA + 2, 0xbbcc);
    rr_check(r, "a byte and a word write to MM_DATA", 0xbbccaa44u, rd(r, BIOS_SCRATCH(2)));
    rr_check(r, "byte 2 of MM_DATA read alone", 0xcc, rd8(r, MM_DATA + 2));
    rr_check(r, "MM_INDEX reads back", BIOS_SCRATCH(2), rd(r, MM_INDEX));
    wr(r, BIOS_SCRATCH(2), old);
    wr(r, MM_INDEX, index);
}

static void
mm_aper(rr *r)
{
    if (!rr_case(r, "rreg-bus-mm-aper", "M6 RRG p. 2-14; 7000 POST trace: MM_APER [31] sends MM_DATA to video memory, the dword address plus the lane"))
        return;
    u32 index = rd(r, MM_INDEX), off = rr_alloc(r, 4096, 4096);
    vwr32(r, off, 0x5252a0e0u);
    vwr32(r, off + 4, 0x01020304u);
    wr(r, MM_INDEX, 0x80000000u | off);
    rr_check(r, "MM_DATA reads video memory", 0x5252a0e0u, rd(r, MM_DATA));
    wr(r, MM_DATA, 0x11223344u);
    rr_check(r, "MM_DATA writes video memory", 0x11223344u, vrd32(r, off));
    wr(r, MM_INDEX, 0x80000000u | (off + 5));
    rr_check(r, "an unaligned MM_INDEX reads its dword", 0x01020304u, rd(r, MM_DATA));
    wr8(r, MM_DATA + 2, 0xee);
    rr_check(r, "byte lane 2 of MM_DATA", 0x01ee0304u, vrd32(r, off + 4));
    wr(r, MM_INDEX, index);
}

static void
undeclared(rr *r)
{
    if (!rr_case(r, "rreg-bus-undeclared", "doc Register aperture map (model): an unclaimed offset keeps writes by byte lanes and reads 0 at reset"))
        return;
    u32 old = rd(r, REG_UNDECLARED);
    rr_check(r, "3FF0h at reset", 0, old);
    wr(r, REG_UNDECLARED, 0x11223344u);
    wr8(r, REG_UNDECLARED + 2, 0xaa);
    rr_check(r, "3FF0h after a dword and a byte write", 0x11aa3344u, rd(r, REG_UNDECLARED));
    wr(r, REG_UNDECLARED, old);
    rr_note(r, "the trace names 3FF0h unclaimed, once");
}

static void
bar0_wrap(rr *r)
{
    if (!rr_case(r, "rreg-bus-bar0-wrap", "M6 RRG p. 2-335: BAR0's apertures 0 and 1, 64 MB each, both from MC_FB_START, wrapping on video memory"))
        return;
    if (!bar0_all()) {
        rr_skip(r, "cannot map all of BAR0");
        return;
    }
    u32 off = rr_alloc(r, 4096, 4096);
    vwr32(r, off, 0x5252b022u);
    rr_check(r, "aperture 1 (64 MB on) reads the same byte", 0x5252b022u, ap1_rd(r, off));
    ap1_wr(r, off + 4, 0x5252b122u);
    rr_check(r, "a write through aperture 1", 0x5252b122u, vrd32(r, off + 4));
    if (r->vram_size < 0x4000000u)
        rr_check(r, "aperture 0 past video memory wraps onto it", 0x5252b022u,
                 *(volatile u32 *) (bar0_all() + r->vram_size + off));
}

static void
hdp_aper(rr *r)
{
    if (!rr_case(r, "rreg-bus-hdp-aper", "M6 RRG p. 2-335: HOST_PATH_CNTL HDP_APER_CNTL 1 makes aperture 1 continue where aperture 0 ends"))
        return;
    if (!bar0_all()) {
        rr_skip(r, "cannot map all of BAR0");
        return;
    }
    u32 hp = rd(r, HOST_PATH_CNTL), off = rr_alloc(r, 4096, 4096);
    vwr32(r, off, 0x5252b023u);
    wr(r, HOST_PATH_CNTL, hp | HDP_APER_CNTL);
    u32 got = ap1_rd(r, off);
    wr(r, HOST_PATH_CNTL, hp);
    rr_info(r, "aperture 1 at the offset with HDP_APER_CNTL 1", got);
    rr_note(r, "aperture 1 then starts 64 MB on, which wraps onto the same byte with 32 or 64 MB: no difference to see");
}

/* ---- CONFIG registers ---- */

static void
rev_id(rr *r)
{
    if (!rr_case(r, "rreg-bus-rev-id", "RV100 dump (CONFIG_CNTL 00010100h); M6 RRG p. 2-6: CFG_ATI_REV_ID [19:16] read only"))
        return;
    u32 cc = rd(r, CONFIG_CNTL);
    if (r100(r)) {
        rr_info(r, "CFG_ATI_REV_ID of the R100", (cc >> 16) & 0xf);
        rr_note(r, "no public R100 dump gives it; the model's 3 is a choice");
    } else
        rr_check_mask(r, "CFG_ATI_REV_ID 1 (RV100)", 0x000f0000u, 0x00010000u, cc);
    rr_check_mask(r, "CFG_ATI_REV_ID ignores writes", 0x000f0000u, cc, rw_reg(r, CONFIG_CNTL, cc ^ 0x000f0000u));
}

static void
vga_ram_en(rr *r)
{
    if (!rr_case(r, "rreg-bus-vga-ram-en", "M6 RRG p. 2-6: CONFIG_CNTL CFG_VGA_RAM_EN [8] reads GENMO_WT VGA_RAM_EN (MISC bit 1)"))
        return;
    u8  misc = plat_inb(0x3cc);
    u32 with = rd(r, CONFIG_CNTL);
    plat_outb(0x3c2, (u8) (misc & ~2));
    u32 without = rd(r, CONFIG_CNTL);
    plat_outb(0x3c2, misc);
    rr_check(r, "MISC VGA_RAM_EN as POST left it", 2, misc & 2u);
    rr_check_mask(r, "CFG_VGA_RAM_EN with MISC bit 1 set", 0x100, 0x100, with);
    rr_check_mask(r, "CFG_VGA_RAM_EN with MISC bit 1 clear", 0x100, 0, without);
}

static void
vga_io_dis(rr *r)
{
    if (!rr_case(r, "rreg-bus-vga-io-dis", "M6 RRG p. 2-6; Linux r100_vga_set_state: CFG_VGA_IO_DIS [9] turns the legacy VGA I/O decode off"))
        return;
    u32 cc   = rd(r, CONFIG_CNTL);
    u8  misc = plat_inb(0x3cc);
    wr(r, CONFIG_CNTL, (cc ^ 0x000f0100u) | 0x200); /* read-only fields flipped, APER_REG_ENDIAN kept */
    u32 got = rd(r, CONFIG_CNTL);
    u8  off = plat_inb(0x3cc);
    wr(r, CONFIG_CNTL, cc);
    u8 on = plat_inb(0x3cc);
    rr_check(r, "CONFIG_CNTL with CFG_VGA_IO_DIS set, its read-only fields kept", cc | 0x200, got);
    rr_check(r, "MISC (3CCh) with VGA I/O off", 0xff, off);
    rr_check(r, "MISC (3CCh) with VGA I/O back", misc, on);
}

static void
aper_reg_endian(rr *r)
{
    if (!rr_case(r, "rreg-bus-aper-reg-endian", "M6 RRG p. 2-6 CONFIG_CNTL APER_REG_ENDIAN [5:4], no codes given: codes 1 and 2 logged"))
        return;
    u32 cc = rd(r, CONFIG_CNTL), old = rd(r, BIOS_SCRATCH(3)), got[3];
    wr(r, BIOS_SCRATCH(3), 0x11223344u);
    for (u32 code = 1; code <= 2; code++) {
        wr(r, CONFIG_CNTL, (cc & ~0x30u) | (code << 4));
        got[code] = rd(r, BIOS_SCRATCH(3));
        wr(r, CONFIG_CNTL, 0); /* 0 reads alike swapped or not: the swap goes */
        wr(r, CONFIG_CNTL, cc);
    }
    got[0] = rd(r, BIOS_SCRATCH(3));
    wr(r, BIOS_SCRATCH(3), old);
    /* No source gives APER_REG_ENDIAN's codes: the M6 RRG lists [5:4] with no description (p. 2-6), the Rage 128's
       bit 4 is a 32-bit swap, and no open or ATI driver writes it. What codes 1 and 2 do is logged. */
    rr_info(r, "BIOS_3_SCRATCH (11223344h) with APER_REG_ENDIAN 1", got[1]);
    rr_info(r, "BIOS_3_SCRATCH (11223344h) with APER_REG_ENDIAN 2", got[2]);
    rr_check(r, "BIOS_3_SCRATCH with no swap", 0x11223344u, got[0]);
    rr_check(r, "CONFIG_CNTL restored", cc, rd(r, CONFIG_CNTL));
}

static void
config_aper(rr *r)
{
    if (!rr_case(r, "rreg-bus-config-aper", "M6 RRG p. 2-7; dumps: CONFIG_APER_0/1_BASE, APER_SIZE, REG_1_BASE, REG_APER_SIZE from the BARs, read only; MEMSIZE_EMBEDDED 0"))
        return;
    static const u32   reg[6]  = { CONFIG_APER_0_BASE, CONFIG_APER_1_BASE, CONFIG_APER_SIZE,
                                   CONFIG_REG_1_BASE, CONFIG_REG_APER_SIZE, CONFIG_MEMSIZE_EMBEDDED };
    static const char *name[6] = { "CONFIG_APER_0_BASE = BAR0",
                                   "CONFIG_APER_1_BASE = BAR0 + 64 MB",
                                   "CONFIG_APER_SIZE 64 MB",
                                   "CONFIG_REG_1_BASE = BAR2 + 8000h",
                                   "CONFIG_REG_APER_SIZE 8000h",
                                   "CONFIG_MEMSIZE_EMBEDDED 0" };
    u32                bar0 = cfg32(PCI_BAR0) & 0xfffffff0u, bar2 = cfg32(PCI_BAR2) & 0xfffffff0u;
    u32                want[6] = { bar0 & 0xfe000000u, (bar0 + 0x4000000u) & 0xff000000u, 0x04000000u, (bar2 & 0xffff0000u) | 0x8000u,
                                   0x8000u, 0 };
    u32                kept    = 0;
    for (u32 i = 0; i < 6; i++) {
        rr_check(r, name[i], want[i], rd(r, reg[i]));
        kept += rw_reg(r, reg[i], ~want[i]) == want[i];
    }
    rr_check(r, "of the six, those that ignore a write", 6, kept);
}

static void
memsize(rr *r)
{
    if (!rr_case(r, "rreg-bus-memsize", "M6 RRG p. 2-387; dumps; 7000 POST trace: CONFIG_MEMSIZE [28:24] RW, POST writes 32 MB (7000) or 64 MB (7200)"))
        return;
    rr_check(r, "CONFIG_MEMSIZE after POST", r100(r) ? 0x04000000u : 0x02000000u, rd(r, CONFIG_MEMSIZE));
    rr_check(r, "CONFIG_MEMSIZE after writing FFFFFFFFh", 0x1f000000u, rw_reg(r, CONFIG_MEMSIZE, 0xffffffffu));
}

static void
xstrap(rr *r)
{
    if (!rr_case(r, "rreg-bus-xstrap", "M6 DSG pp. 45-50; M6 pinout pp. 2-25 to 2-27: CONFIG_XSTRAP reads the latched pin straps, read only"))
        return;
    u32 xs = rd(r, CONFIG_XSTRAP), bus = (xs >> 24) & 7, rom = (xs >> 20) & 7;
    rr_info(r, "CONFIG_XSTRAP", xs);
    if (r100(r))
        rr_check(r, "BUSCFG an AGP code (not 4 or 5)", 1, bus != 4 && bus != 5);
    else
        rr_check(r, "BUSCFG a PCI code (4 or 5)", 1, bus == 4 || bus == 5);
    rr_check(r, "ROMIDCFG names a ROM (4-7)", 1, rom >= 4);
    rr_check_mask(r, "AP_SIZE 00 from ROM 73h", 0x00030000u, 0, xs);
    rr_check(r, "CONFIG_XSTRAP ignores writes", xs, rw_reg(r, CONFIG_XSTRAP, ~xs));
}

static void
bonds(rr *r)
{
    if (!rr_case(r, "rreg-bus-bonds", "dumps: CONFIG_BONDS reads 0 on every board, read only"))
        return;
    rr_check(r, "CONFIG_BONDS", 0, rd(r, CONFIG_BONDS));
    rr_check(r, "CONFIG_BONDS ignores writes", 0, rw_reg(r, CONFIG_BONDS, 0xffffffffu));
}

/* ---- the bus interface ---- */

static void
bus_cntl(rr *r)
{
    if (!rr_case(r, "rreg-bus-bus-cntl", "M6 RRG pp. 2-10 to 2-12; ROM ASIC_INIT_1: BUS_CNTL 5133A3B0h, the 7000 clearing [4]; MSTR_RESET, FLUSH_BUF write only; HI_STAT; BM_STATUS read only"))
        return;
    u32 bc = rd(r, BUS_CNTL);
    rr_check(r, "BUS_CNTL after POST", r100(r) ? 0x5133a3b0u : 0x5133a3a0u, bc);
    rr_check_mask(r, "BUS_MSTR_RESET and BUS_FLUSH_BUF read 0 after a write of 1", 6, 0, rw_reg(r, BUS_CNTL, bc | 6));
    rr_check(r, "BUS_CNTL takes PREFETCH_MODE 0", bc & ~0x300u, rw_reg(r, BUS_CNTL, bc & ~0x300u));
    u32 hi = rd(r, HI_STAT);
    rr_check_mask(r, "HI_STAT AGP_BUSY clear while idle", 8, 0, hi);
    rr_check_mask(r, "HI_STAT [2:0] RW, AGP_BUSY read only", 0xf, ((hi ^ 7) & 7) | (hi & 8),
                  rw_reg(r, HI_STAT, (hi ^ 7) | 8));
    u32 bm = rd(r, BM_STATUS);
    rr_info(r, "BM_STATUS", bm);
    rr_check(r, "BM_STATUS ignores writes", bm, rw_reg(r, BM_STATUS, ~bm));
}

static void
pads(rr *r)
{
    if (!rr_case(r, "rreg-bus-pads", "M6 RRG pp. 2-15, 2-16; ROM ASIC_INIT_1: PAD_CTLR_STRENGTH [16] cleared and 1200h set; its readbacks read only; PAD_CTLR_UPDATE resets 08180616h"))
        return;
    u32 st = rd(r, PAD_CTLR_STRENGTH), up = rd(r, PAD_CTLR_UPDATE), dl = rd(r, PAD_AGPINPUT_DELAY);
    rr_check_mask(r, "PAD_CTLR_STRENGTH manual strengths 12h, PAD_MANUAL_OVERRIDE clear", 0x0001ff00u, 0x00001200u, st);
    rr_check_mask(r, "PAD_CTLR_STRENGTH readbacks [7:0], [18:17] ignore writes", 0x000600ffu, st,
                  rw_reg(r, PAD_CTLR_STRENGTH, st ^ 0x000600ffu));
    rr_check_mask(r, "PAD_CTLR_UPDATE at its reset (neither BIOS writes it)", 0x1f1f1f1fu, 0x08180616u, up);
    rr_check_mask(r, "PAD_CTLR_UPDATE RW", 0x1f1f1f1fu, up ^ 0x01010101u, rw_reg(r, PAD_CTLR_UPDATE, up ^ 0x01010101u));
    rr_info(r, "PAD_AGPINPUT_DELAY", dl);
    rr_check(r, "PAD_AGPINPUT_DELAY RW", dl ^ 0x00000f0fu, rw_reg(r, PAD_AGPINPUT_DELAY, dl ^ 0x00000f0fu));
}

static void
vga_page_sel(rr *r)
{
    if (!rr_case(r, "rreg-bus-vga-page-sel", "M6 RRG pp. 2-12, 2-212: with CRTC_EXT_CNTL VGA_MEM_PS_EN, MEM_VGA_WP_SEL/RP_SEL give 32 KB pages for A0000h [11:0] and A8000h [27:16]"))
        return;
    volatile u8 *win = plat_map_phys(0xa0000, 0x10000);
    if (!win) {
        rr_skip(r, "cannot map the VGA window");
        return;
    }
    u32 off = rr_alloc(r, 0x10000, 0x8000), page = off >> 15, sel = ((page + 1) << 16) | page;
    u32 ext = rd(r, CRTC_EXT_CNTL), wp = rd(r, MEM_VGA_WP_SEL), rp = rd(r, MEM_VGA_RP_SEL);
    u8  seq4 = vga_get(0x3c4, 4), gr5 = vga_get(0x3ce, 5), gr6 = vga_get(0x3ce, 6);
    rr_info(r, "MEM_VGA_WP_SEL as POST left it", wp);
    low_keep(r);
    rr_vfill32(r, off, 0x10000, 0);
    vwr32(r, off + 0x30, 0x5252b380u);
    vwr32(r, off + 0x8040, 0x5252b381u);
    vga_set(0x3c4, 4, (u8) (seq4 | 0x0c)); /* chain 4, no odd/even */
    vga_set(0x3ce, 5, (u8) (gr5 & ~0x10));
    vga_set(0x3ce, 6, (u8) ((gr6 & ~0x0c) | 0x04)); /* A0000h, 64 KB */
    wr(r, CRTC_EXT_CNTL, ext | VGA_ATI_LINEAR | VGA_MEM_PS_EN);
    wr(r, MEM_VGA_WP_SEL, sel);
    wr(r, MEM_VGA_RP_SEL, sel);
    put32(win, 0x10, 0x5252b310u);
    put32(win, 0x8020, 0x5252b311u);
    u32 r0 = get32(win, 0x30), r1 = get32(win, 0x8040);
    wr(r, MEM_VGA_WP_SEL, wp);
    wr(r, MEM_VGA_RP_SEL, rp);
    wr(r, CRTC_EXT_CNTL, ext);
    vga_set(0x3ce, 6, gr6);
    vga_set(0x3ce, 5, gr5);
    vga_set(0x3c4, 4, seq4);
    u32 w0 = vrd32(r, off + 0x10), w1 = vrd32(r, off + 0x8020);
    low_back(r);
    plat_unmap(win, 0x10000);
    rr_check(r, "a write at A0010h lands in its write page", 0x5252b310u, w0);
    rr_check(r, "a write at A8020h lands in the next page", 0x5252b311u, w1);
    rr_check(r, "a read at A0030h comes from its read page", 0x5252b380u, r0);
    rr_check(r, "a read at A8040h comes from the next page", 0x5252b381u, r1);
}

static void
agp_cntl(rr *r)
{
    if (!rr_case(r, "rreg-bus-agp-cntl", "M6 RRG p. 2-16 (reset 0); ROM ASIC_INIT_2: the 7000 clears [7:0] and sets [20:17]; DDX and Linux OR in 000E0000h"))
        return;
    u32 ac = rd(r, AGP_CNTL);
    rr_check(r, "AGP_CNTL after POST", r100(r) ? 0 : 0x001e0000u, ac);
    rr_check_mask(r, "AGP_CNTL [7:0] RW", 0xff, ac ^ 0x3f, rw_reg(r, AGP_CNTL, ac ^ 0x3f));
    rr_check_mask(r, "PENDING_SLOTS take 000E0000h", 0x000e0000u, 0x000e0000u, rw_reg(r, AGP_CNTL, ac | 0x000e0000u));
    rr_note(r, "MAX_IDLE_CLK against the DDX's aperture size, and what PENDING_SLOTS does, stay open: storage only");
}

static void
pm_bus_cntl1(rr *r)
{
    if (!rr_case(r, "rreg-pm-bus-cntl1", "M6 RRG p. 2-11 (reset F0h); ROM ASIC_INIT_2: the 7000 does & 73FFFFFFh | 84000000h; PMI disables and MOBILE_PLATFORM_SEL RW"))
        return;
    u32 b1 = rd(r, BUS_CNTL1);
    rr_check(r, "BUS_CNTL1 after POST", r100(r) ? 0x000000f0u : 0x840000f0u, b1);
    rr_check_mask(r, "PMI_IO/MEM/BM/INT_DISABLE RW", 0xf, b1 ^ 0xf, rw_reg(r, BUS_CNTL1, b1 ^ 0xf));
    rr_check_mask(r, "MOBILE_PLATFORM_SEL RW", 0x0c000000u, b1 ^ 0x0c000000u, rw_reg(r, BUS_CNTL1, b1 ^ 0x0c000000u));
}

/* ---- the PLL file and clocks ---- */

static void
pll_index(rr *r)
{
    if (!rr_case(r, "rreg-bus-pll-index", "M6 RRG p. 2-42: CLOCK_CNTL_INDEX PLL_ADDR [5:0], PLL_WR_EN [7], PPLL_DIV_SEL [9:8]; DATA writes reach the PLL only with PLL_WR_EN"))
        return;
    u32 ix = rd(r, CLOCK_CNTL_INDEX), old = rr_pll_rd(r, PLL_CG_MACRO_WRITE), v = old ^ 0x0a5a5a5u;
    rr_check(r, "CLOCK_CNTL_INDEX after writing FFFFFFFFh", 0x3bf, rw_reg(r, CLOCK_CNTL_INDEX, 0xffffffffu));
    wr(r, CLOCK_CNTL_INDEX, PLL_CG_MACRO_WRITE); /* no PLL_WR_EN */
    wr(r, CLOCK_CNTL_DATA, v);
    u32 gated = rr_pll_rd(r, PLL_CG_MACRO_WRITE);
    rr_pll_wr(r, PLL_CG_MACRO_WRITE, v);
    u32 open = rr_pll_rd(r, PLL_CG_MACRO_WRITE);
    rr_pll_wr(r, PLL_CG_MACRO_WRITE, old);
    wr(r, CLOCK_CNTL_INDEX, ix);
    rr_check(r, "a CLOCK_CNTL_DATA write without PLL_WR_EN is lost (CG_TEST_MACRO_RW_WRITE)", old, gated);
    rr_check_mask(r, "the same write with PLL_WR_EN lands", 0x0fffffffu, v, open);
}

static void
pll_undeclared(rr *r)
{
    if (!rr_case(r, "rreg-bus-pll-undeclared", "doc PLL index window (model): a PLL file of 64 dwords; an undeclared index keeps writes"))
        return;
    u32 old = rr_pll_rd(r, PLL_UNDECLARED);
    rr_check(r, "PLL 38h at reset", 0, old);
    rr_check(r, "PLL 38h keeps a write", 0x5252b041u, rw_pll(r, PLL_UNDECLARED, 0x5252b041u));
    rr_note(r, "the trace names PLL 38h unclaimed");
}

/* A register (MMIO offset or PLL index) and the value POST leaves on each board. */
typedef struct post_value {
    u32         at;
    const char *name;
    u32         v7000, v7200;
} post_value;

static void
pll_resets(rr *r)
{
    if (!rr_case(r, "rreg-bus-pll-resets", "M6 RRG pp. 2-30 to 2-63 resets under the ROM PLL_INIT and DYN_CLK_1 writes (POST traces): the 7000 sets CLK_PIN_CNTL [4] over its 8005h reset and its DYN_CLK_1 writes SCLK_CNTL 00000002h last (c000:6948)"))
        return;
    static const post_value v[] = {
        { PLL_SCLK_CNTL,         "SCLK_CNTL",         0x00000002u, 0x1fff0007u },
        { PLL_MCLK_CNTL,         "MCLK_CNTL",         0x0a350012u, 0xaa3f1212u },
        { PLL_CLK_PIN_CNTL,      "CLK_PIN_CNTL",      0x00008015u, 0x00000000u },
        { PLL_SPLL_CNTL,         "SPLL_CNTL",         0x0400bc30u, 0x0400bc30u },
        { PLL_MPLL_CNTL,         "MPLL_CNTL",         0x0400fc30u, 0x0400fc30u },
        { PLL_M_SPLL_REF_FB_DIV, "M_SPLL_REF_FB_DIV", 0x0142420cu, 0x0151510cu },
    };
    for (u32 i = 0; i < sizeof(v) / sizeof(v[0]); i++)
        rr_check(r, v[i].name, r100(r) ? v[i].v7200 : v[i].v7000, rr_pll_rd(r, v[i].at));
}

/* TEST_COUNT restarted as the BIOS delay routine does (a byte write of 0 at CLOCK_CNTL_DATA + 3 with PLL_TEST_CNTL
   selected), read once us later. */
static u32
count_after(rr *r, u32 us)
{
    wr8(r, CLOCK_CNTL_INDEX, PLL_TEST_CNTL | PLL_WR_EN);
    wr8(r, CLOCK_CNTL_DATA + 3, 0);
    wr8(r, CLOCK_CNTL_INDEX, PLL_TEST_CNTL);
    spin_us(us);
    return rd8(r, CLOCK_CNTL_DATA + 3);
}

static void
test_counter(rr *r)
{
    if (!rr_case(r, "rreg-bus-test-counter", "M6 RRG pp. 2-46, 2-392; R128 RRG p. 3-133: TEST_CLK0 1 counts XTALIN (27 MHz), restarts on a write; PLL_MASK_READ_B masks the 3 LSBs"))
        return;
    u32 mux = rd(r, TEST_DEBUG_MUX), tc = rr_pll_rd(r, PLL_TEST_CNTL), us = 7, want = us * XTALIN_KHZ / 1000;
    wr(r, TEST_DEBUG_MUX, (mux & ~0x1f00u) | 0x100);
    rr_pll_wr(r, PLL_TEST_CNTL, tc & ~0x200u);
    u32 n = count_after(r, us);
    rr_pll_wr(r, PLL_TEST_CNTL, tc | 0x200u);
    u32 masked = count_after(r, us);
    rr_pll_wr(r, PLL_TEST_CNTL, tc & ~0x200u);
    static const u32 codes[4] = { 0, 2, 3, 4 };
    u32              other[4];
    for (u32 i = 0; i < 4; i++) {
        wr(r, TEST_DEBUG_MUX, (mux & ~0x1f00u) | (codes[i] << 8));
        other[i] = count_after(r, us);
    }
    u32 mux_rw = rw_reg(r, TEST_DEBUG_MUX, 0x009f9f3fu);
    u32 tc_rw  = rw_pll(r, PLL_TEST_CNTL, 0x00ff93ffu);
    wr(r, TEST_DEBUG_MUX, mux);
    rr_pll_wr(r, PLL_TEST_CNTL, tc);
    rr_info(r, "TEST_COUNT 7 us after a restart", n);
    rr_check(r, "TEST_COUNT within 25% of 7 us of XTALIN (189)", 1, near(n, want, 25));
    rr_check_mask(r, "PLL_MASK_READ_B: TEST_COUNT's 3 LSBs read 0", 7, 0, masked);
    rr_check(r, "PLL_MASK_READ_B: the count still runs (at least 64 in 7 us)", 1, masked >= 64);
    for (u32 i = 0; i < 4; i++) {
        char what[64];
        rr_sprintf(what, sizeof(what), "TEST_CLK0 %u: TEST_COUNT after 7 us", codes[i]);
        rr_info(r, what, other[i]);
    }
    rr_note(r, "codes other than 1 are open: no source lists them");
    rr_check(r, "TEST_DEBUG_MUX after writing 009F9F3Fh", 0x009f9f3fu, mux_rw);
    rr_check_mask(r, "PLL_TEST_CNTL after writing 00FF93FFh", 0x00ffffffu, 0x00ff93ffu, tc_rw);
}

static void
pll_storage(rr *r)
{
    if (!rr_case(r, "rreg-bus-pll-storage", "M6 RRG pp. 2-30 to 2-63 (AGP_PLL_CNTL reset 58000200h, MCLK_MISC 0, test macro RW and R); M6 pinout Tables 2-25, 2-27: ROM byte 70h gives APLL_VCO_GAIN and APLL_PUMP_GAIN; ROM PLL_INIT: MDLL_CKO, MDLL_RDCKA, PLL 11h"))
        return;
    /* Both ROMs hold 47h at 70h: VCO gain [2:0] 7, charge pump gain [6:4] 4, over APLL_REF_SKEW's reset 4. Neither
       POST writes AGP_PLL_CNTL (traces). */
    rr_check(r, "AGP_PLL_CNTL: APLL_VCO_GAIN 7 and APLL_PUMP_GAIN 4 from ROM 70h, APLL_REF_SKEW 4", 0x78000200u,
             rr_pll_rd(r, PLL_AGP_PLL_CNTL));
    rr_check(r, "MDLL_CKO from PLL_INIT", r100(r) ? 0x033c033cu : 0x00000538u, rr_pll_rd(r, PLL_MDLL_CKO));
    rr_check(r, "MDLL_RDCKA from PLL_INIT", 0x08800880u, rr_pll_rd(r, PLL_MDLL_RDCKA));
    if (r100(r))
        rr_check(r, "PLL 11h from PLL_INIT", 0x08800880u, rr_pll_rd(r, PLL_MDLL_11));
    else
        rr_info(r, "PLL 11h (the 7000's BIOS leaves it)", rr_pll_rd(r, PLL_MDLL_11));
    u32 misc = rr_pll_rd(r, PLL_MCLK_MISC);
    rr_check(r, "MCLK_MISC at its reset", 0, misc);
    rr_check_mask(r, "MCLK_MISC CGM_SPARE_RD [21:20] read only", 0x00300000u, misc,
                  rw_pll(r, PLL_MCLK_MISC, misc ^ 0x00300000u));
    static const u32   write[2] = { PLL_CG_MACRO_WRITE, PLL_DISP_MACRO_WRITE }, data[2] = { PLL_CG_MACRO_DATA, PLL_DISP_MACRO_DATA };
    static const char *wname[2] = { "CG_TEST_MACRO_RW_WRITE [27:0] RW", "DISP_TEST_MACRO_RW_WRITE [27:0] RW" };
    static const char *dname[2] = { "CG_TEST_MACRO_RW_DATA read only", "DISP_TEST_MACRO_RW_DATA read only" };
    for (u32 i = 0; i < 2; i++) {
        u32 w = rr_pll_rd(r, write[i]), d = rr_pll_rd(r, data[i]);
        rr_check_mask(r, wname[i], 0x0fffffffu, w ^ 0x05a5c3e1u, rw_pll(r, write[i], w ^ 0x05a5c3e1u));
        rr_check(r, dname[i], d, rw_pll(r, data[i], ~d));
    }
}

static void
pm_clk_pwrmgt(rr *r)
{
    if (!rr_case(r, "rreg-pm-clk-pwrmgt", "M6 RRG p. 2-30; 7200 POST trace and Linux radeon_combios.c wait on them: CLK_PWRMGT_CNTL MC_BUSY [16] 0 and DLL_READY [19] 1, read only"))
        return;
    u32 c = rr_pll_rd(r, PLL_CLK_PWRMGT_CNTL);
    rr_info(r, "CLK_PWRMGT_CNTL", c);
    rr_check_mask(r, "MC_BUSY 0, DLL_READY 1", 0x00090000u, 0x00080000u, c);
    rr_check_mask(r, "MC_BUSY and DLL_READY ignore writes", 0x00090000u, c, rw_pll(r, PLL_CLK_PWRMGT_CNTL, c ^ 0x00090000u));
    rr_check_mask(r, "ACTIVE_HILO_LAT, DISP_DYN_STOP_LAT, DYN_STOP_MODE, CG_NO1_DEBUG RW", 0x3fe0e000u, c ^ 0x3fe0e000u,
                  rw_pll(r, PLL_CLK_PWRMGT_CNTL, c ^ 0x3fe0e000u));
}

static void
pm_pll_pwrmgt(rr *r)
{
    if (!rr_case(r, "rreg-pm-pll-pwrmgt", "M6 RRG p. 2-31; ROM PLL_INIT (0007C000h, 01000007h): APM_PWRSTATE_RD [12:11] and TCL_CLOCK_ACTIVE_RD [21] read only"))
        return;
    u32 p = rr_pll_rd(r, PLL_PLL_PWRMGT_CNTL), ro = 0x00201800u;
    rr_check_mask(r, "PLL_PWRMGT_CNTL from PLL_INIT", ~ro, r100(r) ? 0x01000007u : 0x0007c000u, p);
    rr_info(r, "APM_PWRSTATE_RD and TCL_CLOCK_ACTIVE_RD", p & ro);
    rr_check_mask(r, "APM_PWRSTATE_RD and TCL_CLOCK_ACTIVE_RD ignore writes", ro, p, rw_pll(r, PLL_PLL_PWRMGT_CNTL, p ^ ro));
    rr_check_mask(r, "CG_NO2_DEBUG RW", 0xff000000u, p ^ 0x5a000000u, rw_pll(r, PLL_PLL_PWRMGT_CNTL, p ^ 0x5a000000u));
}

static void
pm_dynclk(rr *r)
{
    if (!rr_case(r, "rreg-pm-dynclk", "M6 RRG pp. 2-46, 2-54, 2-63; ROM DYN_CLK_1; Linux radeon_combios.c: SCLK_CNTL latencies and FORCE bits, MCLK_CNTL FORCE, SCLK_DYN_START_CNTL, PIXCLKS_CNTL"))
        return;
    u32 s = rr_pll_rd(r, PLL_SCLK_CNTL), m = rr_pll_rd(r, PLL_MCLK_CNTL), pin = rr_pll_rd(r, PLL_CLK_PIN_CNTL);
    u32 px = rr_pll_rd(r, PLL_PIXCLKS_CNTL), force = r100(r) ? 0x003f0000u : 0x00350000u;
    rr_check_mask(r, "SCLK_CNTL MAX_DYN_STOP_LAT fields RW", 0x7ff8, s ^ 0x7ff8, rw_pll(r, PLL_SCLK_CNTL, s ^ 0x7ff8));
    rr_check_mask(r, "SCLK_CNTL FORCE bits RW", 0xffff8000u, 0xffff8000u, rw_pll(r, PLL_SCLK_CNTL, s | 0xffff8000u));
    rr_check_mask(r, "MCLK_CNTL FORCE bits RW ([17], [19] the R100's)", force, force, rw_pll(r, PLL_MCLK_CNTL, m | force));
    rr_check_mask(r, "CLK_PIN_CNTL SCLK_DYN_START_CNTL RW", 0x8000, pin ^ 0x8000, rw_pll(r, PLL_CLK_PIN_CNTL, pin ^ 0x8000));
    rr_check_mask(r, "PIXCLKS_CNTL gating fields RW", 0xf9d0, px ^ 0xf9d0, rw_pll(r, PLL_PIXCLKS_CNTL, px ^ 0xf9d0));
    rr_note(r, "the gating itself (a block's clock stopping while idle) has nothing to read back: the fields only");
}

static void
pm_pixclk_gate(rr *r)
{
    if (!rr_case(r, "rreg-pm-pixclk-gate", "M6 RRG p. 2-62: VCLK_ECP_CNTL VCLK_INVERT, PIXCLK_ALWAYS_ONb, PIXCLK_DAC_ALWAYS_ONb, ECP_FORCE_ON, SUBCLK_FORCE_ON"))
        return;
    u32 v = rr_pll_rd(r, PLL_VCLK_ECP_CNTL);
    rr_check_mask(r, "VCLK_SRC_SEL 3 (the PPLL), as PLL_INIT leaves it", 3, 3, v);
    rr_check_mask(r, "the five gating fields RW", 0x000c00d0u, v ^ 0x000c00d0u, rw_pll(r, PLL_VCLK_ECP_CNTL, v ^ 0x000c00d0u));
}

/* ---- the memory controller ---- */

static void
mem_channels(rr *r)
{
    if (!rr_case(r, "rreg-bus-mem-channels", "M6 RRG p. 2-66; Linux r100.c: MEM_NUM_CHANNELS, MEM_USE_B_CH_ONLY; each R100 channel holds half the memory"))
        return;
    u32 mc = rd(r, MEM_CNTL);
    if (!r100(r)) {
        rr_check(r, "MEM_CNTL after POST sizing (32 MB, mapping 2Dh, one channel)", 0x00002d00u, mc);
        rr_note(r, "the RV100 has one channel: the channel bits do not apply");
        return;
    }
    rr_check_mask(r, "MEM_NUM_CHANNELS set by the BIOS, both channels fitted", 1, 1, mc);
    u32 off = BIG_OFF + 0x1000, half = r->vram_size / 2;
    low_keep(r);
    wr(r, MEM_CNTL, mc & ~3u); /* channel A only */
    vwr32(r, off, 0x5252b051u);
    u32 a_wrap = vrd32(r, off + half);
    wr(r, MEM_CNTL, (mc & ~3u) | 2); /* channel B only */
    vwr32(r, off, 0x5252b052u);
    u32 b_wrap = vrd32(r, off + half);
    wr(r, MEM_CNTL, mc & ~3u);
    u32 a_again = vrd32(r, off);
    wr(r, MEM_CNTL, mc);
    low_back(r);
    rr_check(r, "channel A alone wraps at half the memory", 0x5252b051u, a_wrap);
    rr_check(r, "channel B alone wraps at half the memory", 0x5252b052u, b_wrap);
    /* No source gives how the R100 lays addresses over channels A and B: drivers only read MEM_NUM_CHANNELS, so
       whether a write with B alone leaves A's word is logged. */
    rr_info(r, "channel A's word (5252B051h) after a write with B alone", a_again);
}

static void
addr_mapping(rr *r)
{
    if (!rr_case(r, "rreg-bus-addr-mapping", "M6 RRG p. 2-66; ROM MEM_CONFIG: MEM_ADDR_MAPPING 29h (4 banks, 2^11 rows, 256 columns) is 16 MB a channel"))
        return;
    u32 mc = rd(r, MEM_CNTL), two = r100(r) && (mc & 1);
    u32 reach = two ? 32u << 20 : 16u << 20, off = BIG_OFF + 0x2000;
    u32 set = (mc & 0x00ff00ffu) | 0x2900u | (r100(r) ? 0x29000000u : 0);
    low_keep(r);
    vwr32(r, off + reach, 0);
    wr(r, MEM_CNTL, set);
    vwr32(r, off, 0x5252b053u);
    u32 alias = vrd32(r, off + reach);
    wr(r, MEM_CNTL, mc);
    low_back(r);
    /* No source gives MEM_ADDR_MAPPING's decode order, which address bits pick the rank, bank, row and column (M6 RRG
       p. 2-66 names the fields only), so which address aliases under a smaller mapping is logged. */
    rr_info(r, "with mapping 29h, the word 16 MB a channel on (5252B053h if it aliases)", alias);
    rr_note(r, "MEM_CNTL %08x during", set);
}

static void
mc_storage(rr *r)
{
    if (!rr_case(r, "rreg-bus-mc-storage", "M6 RRG pp. 2-66 to 2-76; ROM ASIC_INIT_1/2 and the RAM reset script: the memory timing and pad registers as POST leaves them, RW"))
        return;
    static const post_value v[] = {
        { EXT_MEM_CNTL,           "EXT_MEM_CNTL",           0x1205356bu, 0x1605356au },
        { MEM_INIT_LATENCY_TIMER, "MEM_INIT_LATENCY_TIMER", 0x77777777u, 0x44334244u },
        { MEM_IO_CNTL_A0,         "MEM_IO_CNTL_A0",         0xff1f7fffu, 0xff1f2dddu },
        { MEM_IO_CNTL_A1,         "MEM_IO_CNTL_A1",         0xfecfbfffu, 0xfecf0fffu },
        { MEM_IO_OE_CNTL,         "MEM_IO_OE_CNTL",         0x00010066u, 0x00006666u },
        { NB_TOM,                 "NB_TOM",                 0,           0           },
    };
    for (u32 i = 0; i < sizeof(v) / sizeof(v[0]); i++)
        rr_check(r, v[i].name, r100(r) ? v[i].v7200 : v[i].v7000, rd(r, v[i].at));
    u32 mode = rd(r, MEM_SDRAM_MODE_REG);
    if (r100(r)) {
        /* ASIC_INIT_2 writes 403A0000h; the RAM reset script then sets the mode word and [31:24], MC_INIT_COMPLETE
           among them (the MC takes no request until it is set) */
        rr_check_mask(r, "MEM_SDRAM_MODE_REG: DDR [30], MC_INIT_COMPLETE [28], [23:16] 3Ah from ASIC_INIT_2", 0x50ff0000u,
                      0x503a0000u, mode);
        rr_info(r, "MEM_SDRAM_MODE_REG", mode);
        rr_check(r, "MEM_IO_CNTL_B0 (as A0)", 0xff1f2dddu, rd(r, MEM_IO_CNTL_B0));
        rr_check(r, "MEM_IO_CNTL_B1 (as A1)", 0xfecf0fffu, rd(r, MEM_IO_CNTL_B1));
    } else
        rr_check(r, "MEM_SDRAM_MODE_REG (ASIC_INIT_2)", 0x50320032u, mode);
    rr_info(r, "MC_DEBUG", rd(r, MC_DEBUG));
    u32 lat = rd(r, MEM_INIT_LATENCY_TIMER);
    rr_check(r, "MEM_INIT_LATENCY_TIMER RW", lat ^ 0x11111111u, rw_reg(r, MEM_INIT_LATENCY_TIMER, lat ^ 0x11111111u));
    rr_check(r, "NB_TOM RW", 0x12340000u, rw_reg(r, NB_TOM, 0x12340000u));
}

static void
mc_location(rr *r)
{
    if (!rr_case(r, "rreg-bus-mc-location", "M6 RRG p. 2-69: MC_FB_LOCATION, MC_AGP_LOCATION in 64 KB units, START [5:0] read 0, TOP [5:0] read 1; POST FFFF0000h and 000FFFF0h"))
        return;
    u32 fb = rd(r, MC_FB_LOCATION), last = fb_top(r) - 1;
    rr_check(r, "MC_FB_LOCATION after POST: 0-FFFFFFFFh", 0xffff0000u, fb);
    rr_check(r, "MC_AGP_LOCATION after POST (000FFFF0h written): empty", 0x003fffc0u, rd(r, MC_AGP_LOCATION));
    rr_check(r, "MC_AGP_LOCATION after writing FFFFFFFFh", 0xffffffc0u, rw_reg(r, MC_AGP_LOCATION, 0xffffffffu));
    rr_check(r, "MC_AGP_LOCATION after writing 0", 0x003f0000u, rw_reg(r, MC_AGP_LOCATION, 0));
    if (r->cp_on)
        rr_cp_wait(r, 2000);
    rr_check(r, "MC_FB_LOCATION START [5:0] read 0, TOP [5:0] read 1", (last & 0xffff0000u) | (r->fb_mc >> 16),
             rw_reg(r, MC_FB_LOCATION, (last & 0xffc00000u) | (r->fb_mc >> 16) | 0x3f));
}

static void
mc_status(rr *r)
{
    if (!rr_case(r, "rreg-bus-mc-status", "M6 RRG p. 2-76; DDX radeon_reg.h: MC_STATUS MEM_PWRUP_COMPL_A/B [1:0], MC_IDLE [2] clear while the memory is busy"))
        return;
    u32 st = rd(r, MC_STATUS);
    rr_check_mask(r, "MEM_PWRUP_COMPL_A and MC_IDLE while idle", 5, 5, st);
    if (r100(r))
        rr_check_mask(r, "MEM_PWRUP_COMPL_B (two channels)", 2, 2, st);
    else
        rr_info(r, "MC_STATUS of the one-channel RV100", st);
    if (!r->cp_on) {
        rr_skip(r, "no ring for the busy check");
        return;
    }
    rr_cp_wait(r, 2000);
    fill_emit(r, 0xf0, 1024, 1024, 0x5252b055u);
    rr_cp_kick(r);
    u32 busy = 0, reads = 0, t0 = plat_ms();
    while (((rd(r, RBBM_STATUS) & GUI_ACTIVE) || reads < 16) && plat_ms() - t0 < 2000) {
        busy += !(rd(r, MC_STATUS) & 4);
        reads++;
    }
    rr_cp_wait(r, 2000);
    rr_note(r, "%u MC_STATUS reads during a 4 MB fill", reads);
    rr_check(r, "MC_IDLE read 0 at least once during a 4 MB fill", 1, busy > 0);
}

static void
mc_route(rr *r)
{
    if (!rr_case(r, "rreg-bus-mc-route", "M6 RRG pp. 2-66, 2-69; Linux r100_mc_program: an MC address in the FB window is video memory, else the AGP window, else the PCI GART"))
        return;
    mc_state s;
    gart     g;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    if (!bus_begin(r, &s, &g))
        return;
    u32 ib = rr_alloc(r, 64, 16);
    vwr32(r, ib, RR_PKT0(SCRATCH2, 1));
    vwr32(r, ib + 4, 0x5252b057u);
    wr(r, SCRATCH2, 0);
    ib_at(r, rr_mc(r, ib), 2);
    rr_cp_wait(r, 2000);
    u32 fb = rd(r, SCRATCH2);
    ib_put(g.page[0] + 0x40, SCRATCH2, 0x5252b157u);
    ib_at(r, GART_LO + 0x40, 2);
    rr_cp_wait(r, 2000);
    u32 pci = rd(r, SCRATCH2);
    rr_check(r, "an IB in the FB window (video memory)", 0x5252b057u, fb);
    rr_check(r, "an IB in the GART window (system memory)", 0x5252b157u, pci);
    if (!r100(r)) {
        /* B58: an AGP window over the FB window's upper half */
        u32 lo = r->vram_size / 2;
        vwr32(r, lo + 0x100, RR_PKT0(SCRATCH2, 1));
        vwr32(r, lo + 0x104, 0x5252b058u);
        wr(r, AGP_BASE, rr_sys_bus(r, g.page[1]));
        wr(r, MC_AGP_LOCATION, ((fb_top(r) - 1) & 0xffff0000u) | ((r->fb_mc + lo) >> 16));
        ib_at(r, rr_mc(r, lo + 0x100), 2);
        rr_cp_wait(r, 2000);
        rr_info(r, "an IB where the FB and AGP windows overlap ran from video memory (1)", rd(r, SCRATCH2) == 0x5252b058u);
        rr_note(r, "which window wins an overlap is open: the doc has the model's FB first");
    } else
        rr_note(r, "the overlap runs on the PCI board only: the 7200's AGP window needs the chipset's GART");
    mc_restore(r, &s);
}

static void
agp_window(rr *r)
{
    if (!rr_case(r, "rreg-bus-agp-window", "M6 RRG p. 2-69 (AGP_BASE [21:0] hardwired 0); doc: the PCI board's AGP window reads 0 and drops writes (model)"))
        return;
    if (r100(r)) {
        rr_check(r, "AGP_BASE after POST", 0, rd(r, AGP_BASE));
        rr_check(r, "AGP_BASE after writing 12345678h: [21:0] read 0", 0x12000000u, rw_reg(r, AGP_BASE, 0x12345678u));
        rr_note(r, "register level only: the AGP window reaches memory through the chipset's GART, which no driver set up");
        return;
    }
    mc_state s;
    gart     g;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    if (!bus_begin(r, &s, &g))
        return;
    u32          win  = 0xd0000000u;
    volatile u8 *page = g.page[1];
    ib_put(page, SCRATCH2, 0x5252b060u);
    put32(page, 0x100, 0x5252b160u);
    put32(page, 0x200, 0x11111111u);
    wr(r, AGP_BASE, rr_sys_bus(r, page));
    wr(r, MC_AGP_LOCATION, ((win + 0x3fffffu) & 0xffff0000u) | (win >> 16));
    wr(r, SCRATCH2, 0);
    ib_at(r, win, 2);
    rr_cp_wait(r, 2000);
    u32 ib  = rd(r, SCRATCH2);
    u32 dst = rr_alloc(r, 64, 16), src = rr_alloc(r, 64, 16);
    rr_vfill32(r, dst, 16, 0xdeadbeefu);
    rr_vfill32(r, src, 16, 0x5252b260u);
    u32 d[8] = { win + 0x100, rr_mc(r, dst), 16, 0, rr_mc(r, src), win + 0x200, DMA_EOL | 16, 0 };
    int ran  = dma_run(r, DMA_GUI, dma_table(r, d, 2), 1000);
    rr_check(r, "an IB in the AGP window wrote nothing", 0, ib);
    rr_check(r, "the DMA table through the AGP window ended", 1, (u32) ran);
    rr_check(r, "a DMA read from the AGP window gives 0", 0, vrd32(r, dst));
    rr_check(r, "a DMA write to the AGP window reaches no memory", 0x11111111u, get32(page, 0x200));
    mc_restore(r, &s);
}

static void
pcigart(rr *r)
{
    if (!rr_case(r, "rreg-bus-pcigart", "M6 RRG pp. 2-25 to 2-27; Linux r100_pci_gart_enable: TRANSLATE_EN; the entry at PT_BASE + ((a - LO) >> 12) x 4 names a 4 KB page"))
        return;
    mc_state s;
    gart     g;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    if (!bus_begin(r, &s, &g))
        return;
    g.pt[0] = rr_sys_bus(r, g.page[1]); /* entries 0 and 1 crossed */
    g.pt[1] = rr_sys_bus(r, g.page[0]);
    ib_put(g.page[1] + 0x40, SCRATCH2, 0x5252b063u);
    wr(r, SCRATCH2, 0);
    ib_at(r, GART_LO + 0x40, 2);
    rr_cp_wait(r, 2000);
    u32 ib  = rd(r, SCRATCH2);
    u32 src = rr_alloc(r, 64, 16), dst = rr_alloc(r, 64, 16);
    vram_count(r, src, 0x5252b100u, 4);
    rr_vfill32(r, dst, 16, 0);
    for (u32 i = 0; i < 4; i++)
        put32(g.page[2], 0x100 + 4 * i, 0x5252b200u + i);
    u32 d[8] = { rr_mc(r, src), GART_LO + 0x1080, 16, 0, GART_LO + 0x2100, rr_mc(r, dst), DMA_EOL | 16, 0 };
    int ran  = dma_run(r, DMA_GUI, dma_table(r, d, 2), 2000);
    u32 wbad = 0;
    for (u32 i = 0; i < 4; i++)
        wbad += get32(g.page[0], 0x80 + 4 * i) != 0x5252b100u + i;
    u32 hi = rw_reg(r, AIC_HI_ADDR, GART_LO + 0x3fff), lo = rw_reg(r, AIC_LO_ADDR, GART_LO + 0xfff);
    u32 pt = rw_reg(r, AIC_PT_BASE, rr_sys_bus(r, g.pt) | 0xfff);
    mc_restore(r, &s);
    rr_check(r, "an IB at GART entry 0 ran from the page entry 0 names", 0x5252b063u, ib);
    rr_check(r, "the DMA table ended", 1, (u32) ran);
    rr_check(r, "dwords written through entry 1 missing from its page", 0, wbad);
    rr_check(r, "dwords read through entry 2 that differ", 0, vram_diff(r, dst, 0x5252b200u, 4));
    rr_check(r, "AIC_HI_ADDR keeps [31:12]", GART_LO + 0x3000, hi);
    rr_check(r, "AIC_LO_ADDR keeps [31:12]", GART_LO, lo);
    rr_check(r, "AIC_PT_BASE keeps [31:12]", rr_sys_bus(r, g.pt), pt);
}

static void
pcigart_tlb(rr *r)
{
    if (!rr_case(r, "rreg-bus-pcigart-tlb", "M6 RRG p. 2-26: AIC_TLB_ADDR/DATA show the last translation, AIC_STAT read only; a cached GART entry (Linux r100.c, hedged) logged"))
        return;
    mc_state s;
    gart     g;
    if (!bus_begin(r, &s, &g))
        return;
    put32(g.page[2], 0x10, 0x5252b065u);
    put32(g.page[3], 0x10, 0x5252b066u);
    u32 dst = rr_alloc(r, 64, 16);
    rr_vfill32(r, dst, 16, 0);
    u32 d[4]  = { GART_LO + 0x2010, rr_mc(r, dst), DMA_EOL | 4, 0 };
    u32 t     = dma_table(r, d, 1);
    int ran   = dma_run(r, DMA_GUI, t, 2000);
    u32 first = vrd32(r, dst), addr = rd(r, AIC_TLB_ADDR), data = rd(r, AIC_TLB_DATA), stat = rd(r, AIC_STAT);
    u32 stat_w = rw_reg(r, AIC_STAT, ~stat);
    g.pt[2]    = rr_sys_bus(r, g.page[3]); /* the entry rewritten with no flush, as Linux does */
    vwr32(r, dst, 0);
    dma_run(r, DMA_GUI, t, 2000);
    u32 second = vrd32(r, dst);
    mc_restore(r, &s);
    rr_check(r, "the DMA table ended", 1, (u32) ran);
    rr_check(r, "a read through entry 2", 0x5252b065u, first);
    rr_check_mask(r, "AIC_TLB_ADDR: entry 2's page", 0xfffff000u, GART_LO + 0x2000, addr);
    rr_check(r, "AIC_TLB_DATA: entry 2", rr_sys_bus(r, g.page[2]), data);
    rr_info(r, "AIC_STAT", stat);
    rr_check(r, "AIC_STAT ignores writes", stat, stat_w);
    /* Only a hedged Linux comment says the chip caches one GART entry (r100.c r100_pci_gart_tlb_flush: "It seems hw
       only cache one entry"); no source gives a flush. What a rewritten entry reads is logged. */
    rr_info(r, "entry 2 rewritten without a flush (5252B065h cached, 5252B066h not)", second);
}

/* ---- the host data path and surfaces ---- */

static void
hdp(rr *r)
{
    if (!rr_case(r, "rreg-bus-hdp", "M6 RRG pp. 2-335, 2-336; Linux r100_ring_hdp_flush; DDX HDP reset: HOST_PATH_CNTL mask F7800000h, SW_SEMAPHORE [15:0], HDP_DEBUG"))
        return;
    u32 hp = rd(r, HOST_PATH_CNTL), off = rr_alloc(r, 4096, 4096);
    rr_check(r, "HOST_PATH_CNTL after POST", 0, hp);
    rr_check(r, "HOST_PATH_CNTL after writing FFFFFFFFh", 0xf7800000u, rw_reg(r, HOST_PATH_CNTL, 0xffffffffu));
    wr(r, HOST_PATH_CNTL, hp | 0x04000000u); /* the DDX's HDP_SOFT_RESET pulse */
    (void) rd(r, HOST_PATH_CNTL);
    wr(r, HOST_PATH_CNTL, hp);
    vwr32(r, off, 0x5252b068u);
    rr_check(r, "BAR0 after an HDP reset", 0x5252b068u, vrd32(r, off));
    if (r->cp_on) {
        rr_pkt0_one(r, HOST_PATH_CNTL, hp | 0x08000000u); /* Linux: READ_BUFFER_INVALIDATE, then without */
        rr_pkt0_one(r, HOST_PATH_CNTL, hp);
        rr_cp_wait(r, 2000);
        rr_check(r, "HOST_PATH_CNTL after the ring's HDP flush", hp, rd(r, HOST_PATH_CNTL));
    }
    u32 dbg = rd(r, HDP_DEBUG);
    rr_check(r, "SW_SEMAPHORE at reset", 0, rd(r, SW_SEMAPHORE));
    rr_check(r, "SW_SEMAPHORE after writing FFFFFFFFh: [15:0]", 0xffff, rw_reg(r, SW_SEMAPHORE, 0xffffffffu));
    rr_check(r, "HDP_DEBUG at reset", 0, dbg);
    rr_check_mask(r, "HDP_DEBUG's spare bits [7:0] RW", 0xff, 0xa5, rw_reg(r, HDP_DEBUG, (dbg & ~0xffu) | 0xa5));
    rr_note(r, "the HDP read cache (HP_LIN_RD_CACHE_DIS) shows only in a stale read, which nothing here provokes");
}

static void
surface_cntl(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-cntl", "M6 RRG p. 2-357: SURFACE_CNTL resets 100h (SURF_TRANSLATION_DIS); NONSURF_AP0/AP1_SWP [23:20]"))
        return;
    rr_check(r, "SURFACE_CNTL at reset", 0x100, rd(r, SURFACE_CNTL));
    rr_check(r, "SURFACE_CNTL after writing FFFFFFFFh", 0x00f00100u, rw_reg(r, SURFACE_CNTL, 0xffffffffu));
    rr_check(r, "SURFACE_CNTL after writing 0", 0, rw_reg(r, SURFACE_CNTL, 0));
}

static void
surface_regs(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-regs", "M6 RRG pp. 2-357 to 2-365: SURFn bounds [27:11] (UPPER [10:0] read 1, reset 7FFh), SURFn_INFO PITCHSEL, TILE_MODE, swaps; flags read only"))
        return;
    surf_state s;
    surf_save(r, &s);
    wr(r, SURFACE_CNTL, 0x100);
    u32 reset = 0, ones = 0, zeros = 0;
    for (u32 n = 0; n < 8; n++) {
        reset += s.lo[n] != 0 || s.up[n] != 0x7ff || (s.info[n] & 0x00f303ffu) != 0;
        ones += rw_reg(r, SURF_LOWER(n), 0xffffffffu) != 0x0ffff800u;
        ones += rw_reg(r, SURF_UPPER(n), 0xffffffffu) != 0x0fffffffu;
        ones += (rw_reg(r, SURF_INFO(n), 0xffffffffu) & ~0x03000000u) != 0x00f303ffu;
        zeros += rw_reg(r, SURF_LOWER(n), 0) != 0;
        zeros += rw_reg(r, SURF_UPPER(n), 0) != 0x7ff;
        zeros += (rw_reg(r, SURF_INFO(n), 0) & ~0x03000000u) != 0;
    }
    surf_restore(r, &s);
    rr_check(r, "surfaces not at reset (lower 0, upper 7FFh, info 0)", 0, reset);
    rr_check(r, "registers wrong after writing FFFFFFFFh (0FFFF800h, 0FFFFFFFh, 00F303FFh)", 0, ones);
    rr_check(r, "registers wrong after writing 0 (0, 7FFh, 0)", 0, zeros);
}

/* A 12 KB surface region in the heap, cleared, with its BAR0 offset. */
static u32
surf_region(rr *r)
{
    u32 base = rr_alloc(r, 0x10000, 0x10000);
    rr_vfill32(r, base, 0x10000, 0);
    return base;
}

static void
surface_macro(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-macro", "M6 RRG pp. 2-357 to 2-365; DDX legacy_crtc.c; Catalyst 6.2 trace: PITCHSEL x 16-byte rows in 2 KB macro tiles of 256 bytes x 8 lines, both apertures"))
        return;
    if (!bar0_all()) {
        rr_skip(r, "cannot map all of BAR0");
        return;
    }
    surf_state s;
    surf_save(r, &s);
    u32 base = surf_region(r), size = SURF_PITCH * SURF_ROWS;
    surf_set(r, 0, base, size, SURF_PITCH / 16);
    wr(r, SURFACE_CNTL, 0);
    for (u32 i = 0; i < size; i += 4)
        vwr32(r, base + i, 0x52520000u | i);
    ap1_wr(r, base + 10 * SURF_PITCH + 300, 0x5252b172u);                    /* Catalyst's example: row 10, column 300 */
    *(volatile u32 *) (r->vram + base + 3 * SURF_PITCH + 254) = 0xd4c3b2a1u; /* across a tile edge */
    wr(r, SURFACE_CNTL, 0x100);
    u32 bad = 0, bad8 = 0;
    for (u32 i = 0; i < size; i += 4) {
        u32 x = i % SURF_PITCH, y = i / SURF_PITCH;
        if ((y == 10 && x == 300) || (y == 3 && x >= 252 && x < 260))
            continue;
        int miss = vrd32(r, base + rr_tile_macro(SURF_PITCH, x, y)) != (0x52520000u | i);
        bad += miss;
        bad8 += miss && y >= 8;
    }
    u32 edge = vrd8(r, base + rr_tile_macro(SURF_PITCH, 254, 3)) | (u32) vrd8(r, base + rr_tile_macro(SURF_PITCH, 255, 3)) << 8
        | (u32) vrd8(r, base + rr_tile_macro(SURF_PITCH, 256, 3)) << 16 | (u32) vrd8(r, base + rr_tile_macro(SURF_PITCH, 257, 3)) << 24;
    u32 cat = vrd32(r, base + rr_tile_macro(SURF_PITCH, 300, 10));
    surf_restore(r, &s);
    rr_check(r, "dwords written through SURFACE0 found off the macro tile layout", 0, bad);
    rr_check(r, "row 10, column 300 through aperture 1 at +6144 + 2048 + 512 + 44", 0x5252b172u, cat);
    rr_check(r, "a dword across a tile edge, byte by byte", 0xd4c3b2a1u, edge);
    rr_info(r, "of those off the layout, in rows 8-15 (the 16-line checkerboard)", bad8);
    rr_note(r, "the RRG names a 16-line checkerboard but gives no layout: rows 8-15 are only counted");
}

static void
surface_micro(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-micro", "M6 RRG p. 2-360 TILE_MODE 1; Mesa radeon_tile.c micro_tile_4_x_2_32bit: micro tiles of 16 bytes x 2 lines, 32 bytes each"))
        return;
    surf_state s;
    surf_save(r, &s);
    u32 base = surf_region(r);
    surf_set(r, 0, base, SURF_PITCH * SURF_ROWS, (SURF_PITCH / 16) | 0x10000u);
    wr(r, SURFACE_CNTL, 0);
    vwr32(r, base + SURF_PITCH, 0x5252b173u); /* x 0, y 1 */
    vwr32(r, base + 16, 0x5252b273u);         /* x 16 bytes, y 0 */
    wr(r, SURFACE_CNTL, 0x100);
    u32 row1 = vrd32(r, base + 16), next = vrd32(r, base + 32);
    surf_restore(r, &s);
    rr_check(r, "(0, 1): the micro tile's second line, at +16", 0x5252b173u, row1);
    rr_check(r, "(16 bytes, 0): the next micro tile, at +32", 0x5252b273u, next);
}

/* Where in the 64 KB region a dword landed, or FFFFFFFFh. */
static u32
find_dword(rr *r, u32 base, u32 v)
{
    for (u32 i = 0; i < 0x10000; i += 4)
        if (vrd32(r, base + i) == v)
            return i;
    return 0xffffffffu;
}

static void
surface_depth(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-depth", "M6 RRG p. 2-360: TILE_MODE 2 (32-bit depth, PITCHSEL in steps of 2) and 3 (16-bit, steps of 1) tile the surface"))
        return;
    surf_state s;
    surf_save(r, &s);
    for (u32 mode = 2; mode <= 3; mode++) {
        u32 base = surf_region(r), v = 0x5252b075u + (mode << 8);
        surf_set(r, 0, base, SURF_PITCH * SURF_ROWS, (SURF_PITCH / 16) | (mode << 16));
        wr(r, SURFACE_CNTL, 0);
        vwr32(r, base + 3 * SURF_PITCH + 64, v); /* x 64 bytes, y 3 */
        wr(r, SURFACE_CNTL, 0x100);
        u32 linear = vrd32(r, base + 3 * SURF_PITCH + 64) == v, at = find_dword(r, base, v);
        rr_check(r, mode == 2 ? "TILE_MODE 2: (64, 3) moved off its linear offset" : "TILE_MODE 3: (64, 3) moved off its linear offset", 0,
                 linear);
        rr_info(r, mode == 2 ? "TILE_MODE 2: where (64, 3) landed" : "TILE_MODE 3: where (64, 3) landed", at);
    }
    surf_restore(r, &s);
    rr_note(r, "the depth tile layouts are not documented: only that the address moves is checked");
}

static void
surface_swap(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-swap", "M6 RRG pp. 2-357, 2-360: SURFn AP0_SWP/AP1_SWP and SURFACE_CNTL NONSURF_AP0/AP1_SWP (0 none, 1 16-bit, 2 32-bit); PITCHSEL 0 keeps the surface for swaps"))
        return;
    if (!bar0_all()) {
        rr_skip(r, "cannot map all of BAR0");
        return;
    }
    surf_state s;
    surf_save(r, &s);
    u32 base = surf_region(r), v = 0x11223344u;
    surf_set(r, 0, base, 0x800, (2u << 20) | (1u << 22)); /* AP0 32-bit, AP1 16-bit, no tiling */
    wr(r, SURFACE_CNTL, 0);
    vwr32(r, base, v);
    ap1_wr(r, base + 4, v);
    wr(r, SURFACE_CNTL, (1u << 20) | (2u << 22)); /* outside it: AP0 16-bit, AP1 32-bit */
    vwr32(r, base + 0x1000, v);
    ap1_wr(r, base + 0x1004, v);
    /* The read-back must not swap: SURF_TRANSLATION_DIS still swaps by the surfaces (p. 2-357), so SURF0's swaps go
       first, and NONSURF's are 0. */
    wr(r, SURFACE_CNTL, 0x100);
    wr(r, SURF_INFO(0), 0);
    u32 got[4] = { vrd32(r, base), vrd32(r, base + 4), vrd32(r, base + 0x1000), vrd32(r, base + 0x1004) };
    surf_restore(r, &s);
    rr_check(r, "SURF0 AP0_SWP 2 through aperture 0", swap_of(v, 2), got[0]);
    rr_check(r, "SURF0 AP1_SWP 1 through aperture 1", swap_of(v, 1), got[1]);
    rr_check(r, "NONSURF_AP0_SWP 1 through aperture 0", swap_of(v, 1), got[2]);
    rr_check(r, "NONSURF_AP1_SWP 2 through aperture 1", swap_of(v, 2), got[3]);
}

static void
surface_overlap(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-overlap", "M6 RRG pp. 2-357 to 2-365 (no rule for overlap): two macro-tiled surfaces over the same bytes"))
        return;
    surf_state s;
    surf_save(r, &s);
    u32 base = surf_region(r), size = SURF_PITCH * SURF_ROWS;
    surf_set(r, 0, base, size, SURF_PITCH / 16); /* 768-byte rows */
    surf_set(r, 1, base, size, 1024 / 16);       /* 1024-byte rows */
    wr(r, SURFACE_CNTL, 0);
    vwr32(r, base + SURF_PITCH, 0x5252b077u); /* SURF0's (0, 1), SURF1's (768, 0) */
    wr(r, SURFACE_CNTL, 0x100);
    u32 at0 = vrd32(r, base + rr_tile_macro(SURF_PITCH, 0, 1)) == 0x5252b077u;
    u32 at1 = vrd32(r, base + rr_tile_macro(1024, 768, 0)) == 0x5252b077u;
    surf_restore(r, &s);
    rr_info(r, "the winner: 0 SURF0, 1 SURF1, FFh neither", at0 ? 0 : at1 ? 1
                                                                          : 0xff);
    rr_note(r, "which surface wins is open; the doc has the model's first match");
}

static void
surface_flags(rr *r)
{
    if (!rr_case(r, "rreg-bus-surface-flags", "M6 RRG p. 2-365: SURFACE_ACCESS_FLAGS write [7:0] and read [23:16] flags per surface, SURFn_INFO WRITE_FLAG [24] and READ_FLAG [25], SURFACE_ACCESS_CLR"))
        return;
    surf_state s;
    surf_save(r, &s);
    u32 base = surf_region(r);
    surf_set(r, 0, base, SURF_PITCH * SURF_ROWS, SURF_PITCH / 16);
    wr(r, SURFACE_CNTL, 0);
    wr(r, SURFACE_ACCESS_CLR, 0x07ff07ffu);
    u32 clear = rd(r, SURFACE_ACCESS_FLAGS);
    vwr32(r, base + 0x10, 1);
    u32 fw = rd(r, SURFACE_ACCESS_FLAGS), iw = rd(r, SURF_INFO(0));
    (void) vrd32(r, base + 0x10);
    u32 fr = rd(r, SURFACE_ACCESS_FLAGS), ir = rd(r, SURF_INFO(0));
    wr(r, SURFACE_ACCESS_CLR, 0x07ff07ffu);
    u32 after = rd(r, SURFACE_ACCESS_FLAGS);
    surf_restore(r, &s);
    /* VGA_WRITE_FLAG [10] and VGA_READ_FLAG [26] are left out: the kernel's VGA console may touch the text buffer
       between the clear and the read. */
    rr_check_mask(r, "SURFACE_ACCESS_FLAGS after SURFACE_ACCESS_CLR (VGA flags aside)", 0x03ff03ffu, 0, clear);
    rr_check_mask(r, "SURF0 write flag after a write into it", 1, 1, fw);
    rr_check_mask(r, "SURF0_INFO WRITE_FLAG", 0x01000000u, 0x01000000u, iw);
    rr_check_mask(r, "SURF0 read flag after a read", 0x10000u, 0x10000u, fr);
    rr_check_mask(r, "SURF0_INFO READ_FLAG", 0x02000000u, 0x02000000u, ir);
    rr_check_mask(r, "flags cleared again (VGA flags aside)", 0x03ff03ffu, 0, after);
    rr_note(r, "VGA_WRITE_FLAG and VGA_READ_FLAG are not checked: the VGA console may write or read at any time");
}

/* ---- the bus-master DMA channels ---- */

static void
dma_status(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-status", "Catalyst 6.2 ATI2VXAG.VXD (waits for DTAQ_AVAIL 2 and 8); M6 RRG p. 2-135: ABORT_EN, SWAP RW; the queue, table numbers and ACTIVE read only"))
        return;
    u32 g = rd(r, DMA_GUI + DMA_STAT), v = rd(r, DMA_VID + DMA_STAT);
    rr_check_mask(r, "DMA_GUI_STATUS: DTAQ_AVAIL 2, not ACTIVE", 0x0020001fu, 2, g);
    rr_check_mask(r, "DMA_VID_STATUS: DTAQ_AVAIL 8, not ACTIVE", 0x0020001fu, 8, v);
    rr_check_mask(r, "DMA_GUI_STATUS after writing FFFFFFFFh", 0x00f0ff1fu, 0x00d00000u | (g & 0xff1fu),
                  rw_reg(r, DMA_GUI + DMA_STAT, 0xffffffffu));
}

static void
dma_table_case(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-table", "M6 RRG pp. 2-135 to 2-137; XP in-box trace: a TABLE_ADDR write runs descriptors to EOL, MC addresses through the FB window and the GART"))
        return;
    mc_state s;
    gart     g;
    if (!bus_begin(r, &s, &g))
        return;
    u32 src = rr_alloc(r, 64, 16), dst = rr_alloc(r, 64, 16), dst2 = rr_alloc(r, 64, 16);
    vram_count(r, src, 0x5252c000u, 16);
    rr_vfill32(r, dst, 64, 0);
    rr_vfill32(r, dst2, 64, 0);
    for (u32 i = 0; i < 16; i++)
        put32(g.page[0], 0x100 + 4 * i, 0x5252c100u + i);
    u32 d[8]  = { rr_mc(r, src), rr_mc(r, dst), 64, 0, GART_LO + 0x100, rr_mc(r, dst2), DMA_EOL | 64, 0 };
    u32 t     = dma_table(r, d, 2);
    int ran   = dma_run(r, DMA_GUI, t, 2000);
    u32 table = rd(r, DMA_GUI + DMA_TABLE), act = rd(r, DMA_GUI + DMA_ACT);
    rr_info(r, "DMA_GUI_SRC_ADDR at the end", rd(r, DMA_GUI + DMA_SRC));
    rr_info(r, "DMA_GUI_DST_ADDR at the end", rd(r, DMA_GUI + DMA_DST));
    rr_info(r, "DMA_GUI_COMMAND at the end", rd(r, DMA_GUI + DMA_CMD));
    mc_restore(r, &s);
    rr_check(r, "the table's EOL raised GUIDMA_STAT", 1, (u32) ran);
    rr_check(r, "dwords of the video memory copy that differ", 0, vram_diff(r, dst, 0x5252c000u, 16));
    rr_check(r, "dwords of the GART copy that differ", 0, vram_diff(r, dst2, 0x5252c100u, 16));
    rr_check(r, "DMA_GUI_TABLE_ADDR reads 0", 0, table);
    rr_check(r, "DMA_GUI_ACT_DSCRPTR: the last descriptor", rr_mc(r, t) + 16, act);
}

static void
dma_flags(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-flags", "M6 RRG p. 2-136: SRC_SWAP, DST_SWAP (1, 2, 3), SAS/DAS a register address, SAIC/DAIC hold the address"))
        return;
    static const u32 data[4] = { 0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u };
    u32              src = rr_alloc(r, 16, 16), dst = rr_alloc(r, 6 * 16, 16), b4 = rd(r, BIOS_SCRATCH(4)), b5 = rd(r, BIOS_SCRATCH(5));
    for (u32 i = 0; i < 4; i++)
        vwr32(r, src + 4 * i, data[i]);
    rr_vfill32(r, dst, 6 * 16, 0);
    wr(r, BIOS_SCRATCH(4), 0x5252b081u);
    wr(r, BIOS_SCRATCH(5), 0);
    u32 d[24] = {
        rr_mc(r, src),
        rr_mc(r, dst),
        DMA_SRC_SWAP(1) | 16,
        0,
        rr_mc(r, src),
        rr_mc(r, dst + 16),
        DMA_SRC_SWAP(2) | 16,
        0,
        rr_mc(r, src),
        rr_mc(r, dst + 32),
        DMA_SRC_SWAP(3) | 16,
        0,
        rr_mc(r, src),
        rr_mc(r, dst + 48),
        DMA_DST_SWAP(2) | 16,
        0,
        BIOS_SCRATCH(4),
        rr_mc(r, dst + 64),
        DMA_SAS | DMA_SAIC | 16,
        0,
        rr_mc(r, src),
        BIOS_SCRATCH(5),
        DMA_EOL | DMA_DAS | DMA_DAIC | 16,
        0,
    };
    int ran    = dma_run(r, DMA_GUI, dma_table(r, d, 6), 2000);
    u32 bad[4] = { 0, 0, 0, 0 }, held = 0, last = rd(r, BIOS_SCRATCH(5));
    for (u32 i = 0; i < 4; i++) {
        for (u32 code = 1; code <= 3; code++)
            bad[code] += vrd32(r, dst + 16 * (code - 1) + 4 * i) != swap_of(data[i], code);
        bad[0] += vrd32(r, dst + 48 + 4 * i) != swap_of(data[i], 2);
        held += vrd32(r, dst + 64 + 4 * i) != 0x5252b081u;
    }
    wr(r, BIOS_SCRATCH(4), b4);
    wr(r, BIOS_SCRATCH(5), b5);
    rr_check(r, "the table ended", 1, (u32) ran);
    rr_check(r, "SRC_SWAP 1 (16-bit): dwords that differ", 0, bad[1]);
    rr_check(r, "SRC_SWAP 2 (32-bit): dwords that differ", 0, bad[2]);
    rr_check(r, "SRC_SWAP 3 (halves): dwords that differ", 0, bad[3]);
    rr_check(r, "DST_SWAP 2 (32-bit): dwords that differ", 0, bad[0]);
    rr_check(r, "SAS and SAIC: BIOS_4_SCRATCH four times, dwords that differ", 0, held);
    rr_check(r, "DAS and DAIC: BIOS_5_SCRATCH holds the last dword", data[3], last);
}

static void
dma_irq(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-irq", "M6 RRG p. 2-137: a table's EOL raises GUIDMA_STAT or VIDDMA_STAT unless that descriptor has INTDIS"))
        return;
    static const u32   chan[2]  = { DMA_GUI, DMA_VID };
    static const char *quiet[2] = { "GUI table with INTDIS: GUIDMA_STAT stays clear", "video table with INTDIS: VIDDMA_STAT stays clear" };
    static const char *loud[2]  = { "GUI table without INTDIS: GUIDMA_STAT latches", "video table without INTDIS: VIDDMA_STAT latches" };
    u32                src = rr_alloc(r, 16, 16), dst = rr_alloc(r, 16, 16);
    for (u32 c = 0; c < 2; c++) {
        u32 bit = dma_int(chan[c]), v = 0x5252b082u + (c << 8);
        vwr32(r, src, v);
        vwr32(r, dst, 0);
        u32 d[4] = { rr_mc(r, src), rr_mc(r, dst), DMA_EOL | DMA_INTDIS | 4, 0 };
        wr(r, GEN_INT_STATUS, bit);
        wr(r, chan[c] + DMA_TABLE, rr_mc(r, dma_table(r, d, 1)));
        int moved = vram_wait(r, dst, v, 2000);
        u32 st    = rd(r, GEN_INT_STATUS) & bit;
        d[2] &= ~DMA_INTDIS;
        int raised = dma_run(r, chan[c], dma_table(r, d, 1), 2000);
        rr_check(r, c ? "the video table moved its dword" : "the GUI table moved its dword", 1, (u32) moved);
        rr_check(r, quiet[c], 0, st);
        rr_check(r, loud[c], 1, (u32) raised);
    }
}

static void
dma_edge(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-edge", "M6 RRG p. 2-136 BYTE_COUNT [20:0] (no rule for a count off a dword); doc model: the last dword moves whole"))
        return;
    u32 src = rr_alloc(r, 16, 16), dst = rr_alloc(r, 16, 16);
    vwr32(r, src, 0x11223344u);
    vwr32(r, src + 4, 0x55667788u);
    rr_vfill32(r, dst, 16, 0xdeadbeefu);
    u32 d[4] = { rr_mc(r, src), rr_mc(r, dst), DMA_EOL | 6, 0 };
    int ran  = dma_run(r, DMA_GUI, dma_table(r, d, 1), 2000);
    rr_check(r, "a 6-byte descriptor ended", 1, (u32) ran);
    rr_check(r, "its first dword", 0x11223344u, vrd32(r, dst));
    rr_info(r, "its second dword (55667788h whole, DEAD7788h exact)", vrd32(r, dst + 4));
    rr_note(r, "a table of 65,536 descriptors with no EOL is not run: on hardware it reads 1 MB of descriptors");
}

static void
dma_queue(rr *r)
{
    if (!rr_case(r, "rreg-bus-dma-queue", "M6 RRG p. 2-135 (queue behaviour open): two GUI tables queued back to back both run; ACTIVE, table numbers, ABORT_EN"))
        return;
    u32 src = rr_alloc(r, 16, 16), dst = rr_alloc(r, 48, 16);
    vwr32(r, src, 0x5252b085u);
    rr_vfill32(r, dst, 48, 0);
    u32 d1[4] = { rr_mc(r, src), rr_mc(r, dst), DMA_EOL | 4, 0 }, d2[4] = { rr_mc(r, src), rr_mc(r, dst + 16), DMA_EOL | 4, 0 };
    u32 d3[4] = { rr_mc(r, src), rr_mc(r, dst + 32), DMA_EOL | 4, 0 };
    u32 t1 = dma_table(r, d1, 1), t2 = dma_table(r, d2, 1), t3 = dma_table(r, d3, 1);
    wr(r, GEN_INT_STATUS, INT_GUIDMA);
    wr(r, DMA_GUI + DMA_TABLE, rr_mc(r, t1));
    u32 st1 = rd(r, DMA_GUI + DMA_STAT);
    wr(r, DMA_GUI + DMA_TABLE, rr_mc(r, t2));
    u32 st2  = rd(r, DMA_GUI + DMA_STAT);
    int both = vram_wait(r, dst, 0x5252b085u, 2000) & vram_wait(r, dst + 16, 0x5252b085u, 2000);
    u32 end  = rd(r, DMA_GUI + DMA_STAT);
    wr(r, GEN_INT_STATUS, INT_GUIDMA);
    u32 st = rd(r, DMA_GUI + DMA_STAT);
    wr(r, DMA_GUI + DMA_STAT, st | 0x00100000u); /* ABORT_EN */
    wr(r, DMA_GUI + DMA_TABLE, rr_mc(r, t3));
    int aborted_ran = vram_wait(r, dst + 32, 0x5252b085u, 200);
    wr(r, DMA_GUI + DMA_STAT, st);
    wr(r, GEN_INT_STATUS, INT_GUIDMA);
    rr_check(r, "both tables written back to back ran", 1, (u32) both);
    rr_info(r, "DMA_GUI_STATUS after the first TABLE_ADDR", st1);
    rr_info(r, "DMA_GUI_STATUS after the second", st2);
    rr_info(r, "DMA_GUI_STATUS at the end", end);
    rr_info(r, "a table started with ABORT_EN set ran (1)", (u32) aborted_ran);
}

/* ---- interrupts ---- */

/* Waits up to 100 ms for bit to latch in GEN_INT_STATUS (cleared first); 1 if it did. */
static int
irq_wait(rr *r, u32 bit)
{
    wr(r, GEN_INT_STATUS, bit);
    u32 t0 = plat_ms();
    while (!(rd(r, GEN_INT_STATUS) & bit))
        if (plat_ms() - t0 > 100)
            return 0;
    return 1;
}

static void
irq_cntl(rr *r)
{
    if (!rr_case(r, "rreg-bus-irq-cntl", "M6 RRG p. 2-84; Linux r100d.h: GEN_INT_CNTL keeps [7:0], [11:9], 19, 25, [31:27] (FA080EFFh), bit 31 VIDDMA"))
        return;
    /* Right after VSYNC latches and every event is acknowledged the CRTC raises nothing for most of a frame: the
       enables go on and off inside that window, so INTA (shared with USB on IRQ 11, no handler here) never rises. */
    irq_wait(r, INT_VSYNC);
    wr(r, GEN_INT_STATUS, ~INT_SW_SET);
    u32 pending = rd(r, GEN_INT_STATUS), en = ~pending;
    wr(r, GEN_INT_CNTL, en);
    u32 got = rd(r, GEN_INT_CNTL);
    wr(r, GEN_INT_CNTL, 0);
    rr_check(r, "GEN_INT_STATUS quiet before the write (all acknowledged)", 0, pending & ~INT_SW_SET);
    rr_check_mask(r, "GEN_INT_CNTL after writing every bit with no event pending", en, 0xfa080effu, got);
    rr_check(r, "GEN_INT_CNTL back to 0", 0, rd(r, GEN_INT_CNTL));
}

static void
irq_latch(rr *r)
{
    if (!rr_case(r, "rreg-bus-irq-latch", "M6 RRG pp. 2-84 to 2-87: a GEN_INT_STATUS bit latches whether or not it is enabled; a 1 clears it, a 0 does not"))
        return;
    rr_check(r, "GEN_INT_CNTL 0 throughout", 0, rd(r, GEN_INT_CNTL));
    int latched = irq_wait(r, INT_VBLANK);
    wr(r, GEN_INT_STATUS, 0);
    u32 kept = rd(r, GEN_INT_STATUS) & INT_VBLANK;
    wr(r, GEN_INT_STATUS, INT_VBLANK);
    u32 cleared = rd(r, GEN_INT_STATUS) & INT_VBLANK;
    rr_check(r, "CRTC_VBLANK_STAT latched with its mask clear", 1, (u32) latched);
    rr_check(r, "a write of 0 leaves it", INT_VBLANK, kept);
    rr_check(r, "a write of 1 clears it", 0, cleared);
    rr_note(r, "INTA = GEN_INT_CNTL & GEN_INT_STATUS is not observable: no handler is bound to the board");
}

static void
irq_gui_idle(rr *r)
{
    if (!rr_case(r, "rreg-bus-irq-gui-idle", "M6 RRG p. 2-86: GUI_IDLE_STAT, W1C; when it latches again after reset is open"))
        return;
    wr(r, GEN_INT_STATUS, INT_GUI_IDLE);
    u32 cleared = rd(r, GEN_INT_STATUS) & INT_GUI_IDLE;
    rr_check(r, "GUI_IDLE_STAT clears by a write of 1", 0, cleared);
    if (!r->cp_on) {
        rr_skip(r, "no ring for a busy-to-idle edge");
        return;
    }
    fill_emit(r, 0xf0, 256, 64, 0x5252b088u);
    rr_cp_wait(r, 2000);
    rr_info(r, "GUI_IDLE_STAT after a fill went busy and idle", (rd(r, GEN_INT_STATUS) & INT_GUI_IDLE) != 0);
    wr(r, GEN_INT_STATUS, INT_GUI_IDLE);
}

static void
sw_int(rr *r)
{
    if (!rr_case(r, "rreg-bus-sw-int", "M6 RRG p. 2-86; Linux r100_fence_ring_emit: SW_INT_SET [26] raises SW_INT [25] and reads 0, from MMIO or a type-0 write on the ring"))
        return;
    wr(r, GEN_INT_STATUS, INT_SW);
    wr(r, GEN_INT_STATUS, INT_SW_SET);
    u32 mmio = rd(r, GEN_INT_STATUS);
    wr(r, GEN_INT_STATUS, INT_SW);
    u32 acked = rd(r, GEN_INT_STATUS) & INT_SW;
    rr_check_mask(r, "SW_INT after SW_INT_SET through MMIO", INT_SW, INT_SW, mmio);
    rr_check_mask(r, "SW_INT_SET reads 0", INT_SW_SET, 0, mmio);
    rr_check(r, "SW_INT cleared by a write of 1", 0, acked);
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    rr_pkt0_one(r, GEN_INT_STATUS, INT_SW_SET);
    rr_cp_wait(r, 2000);
    rr_check_mask(r, "SW_INT after SW_INT_SET from the ring", INT_SW, INT_SW, rd(r, GEN_INT_STATUS));
    wr(r, GEN_INT_STATUS, INT_SW);
}

/* ---- BIOS scratch ---- */

static void
bios_scratch(rr *r)
{
    if (!rr_case(r, "rreg-bus-bios-scratch", "M6 RRG p. 2-390; NetBSD radeonfb's 55555555h/AAAAAAAAh probe; DDX radeon_reg.h BIOS_6 DPMS bits; MEDIA_0/1_SCRATCH RW, reset 0"))
        return;
    static const u32 reg[10] = { BIOS_SCRATCH(0), BIOS_SCRATCH(1), BIOS_SCRATCH(2), BIOS_SCRATCH(3), BIOS_SCRATCH(4),
                                 BIOS_SCRATCH(5), BIOS_SCRATCH(6), BIOS_SCRATCH(7), MEDIA_0_SCRATCH, MEDIA_1_SCRATCH };
    u32              bad = 0, media = 0;
    for (u32 i = 0; i < 10; i++) {
        bad += rw_reg(r, reg[i], 0x55555555u) != 0x55555555u;
        bad += rw_reg(r, reg[i], 0xaaaaaaaau) != 0xaaaaaaaau;
        if (i >= 8)
            media |= rd(r, reg[i]);
    }
    u32 b6 = rd(r, BIOS_SCRATCH(6));
    rr_check(r, "scratch registers that did not hold 55555555h and AAAAAAAAh", 0, bad);
    rr_check(r, "MEDIA_0/1_SCRATCH at reset", 0, media);
    rr_check(r, "BIOS_6 DPMS state [25:24] and per-display bits [23:20] as scratch", b6 ^ 0x03f00000u,
             rw_reg(r, BIOS_SCRATCH(6), b6 ^ 0x03f00000u));
    rr_note(r, "BIOS_7 is the case marker: put back as it was");
}

/* ---- the DAC's power-downs: on the screen (tools/rregshots/bus_dac.py checks the shots) ---- */

static void
pm_dac_pdwn(rr *r)
{
    if (!rr_case(r, "rreg-pm-dac-pdwn", "M6 RRG p. 2-151: DAC_CNTL DAC_PDWN [15] powers the DAC down: a black screen, here over the VGA text console"))
        return;
    u32 dc = rd(r, DAC_CNTL);
    rr_check_mask(r, "DAC_PDWN clear after POST", DAC_PDWN, 0, dc);
    rr_vga_retraces(3, 300);
    plat_shot("pm-dac-on");
    wr(r, DAC_CNTL, dc | DAC_PDWN);
    rr_vga_retraces(3, 300);
    plat_shot("pm-dac-pdwn");
    wr(r, DAC_CNTL, dc);
    rr_vga_retraces(3, 300);
    plat_shot("pm-dac-back");
    rr_note(r, "outcome on the screen: pm-dac-on and pm-dac-back lit, pm-dac-pdwn black");
}

static void
pm_dac_macro(rr *r)
{
    if (!rr_case(r, "rreg-pm-dac-macro", "Linux radeon_legacy_encoders.c, radeon_reg.h: DAC_MACRO_CNTL DAC_PDWN_R [16], _G [17], _B [18] power the primary DAC's guns down"))
        return;
    u32 m = rd(r, DAC_MACRO_CNTL);
    rr_check_mask(r, "R, G, B powered up after POST", 0x00070000u, 0, m);
    wr(r, DAC_MACRO_CNTL, m | 0x00010000u);
    rr_vga_retraces(3, 300);
    plat_shot("pm-dac-macro-r");
    wr(r, DAC_MACRO_CNTL, m | 0x00070000u);
    rr_vga_retraces(3, 300);
    plat_shot("pm-dac-macro-rgb");
    wr(r, DAC_MACRO_CNTL, m);
    rr_note(r, "outcome on the screen: pm-dac-macro-r with no red, pm-dac-macro-rgb black");
}

/* ---- engine clocks ---- */

/* SCLK_CNTL [2:0] and MCLK_CNTL [2:0] set to codes, MEM_CNTL to mem; the time of a 1024 x 1024 32 bpp fill. */
static u32
clocked_fill(rr *r, u32 s0, u32 m0, u32 scode, u32 mcode, u32 rop)
{
    rr_cp_wait(r, 2000);
    rr_pll_wr(r, PLL_SCLK_CNTL, (s0 & ~7u) | scode);
    rr_pll_wr(r, PLL_MCLK_CNTL, (m0 & ~7u) | mcode);
    u32 us = fill_us(r, rop, 1024, 1024);
    rr_pll_wr(r, PLL_SCLK_CNTL, s0);
    rr_pll_wr(r, PLL_MCLK_CNTL, m0);
    return us;
}

/* The doc's engine time (Bandwidth) for a 2D fill of 1M pixels moving bytes_px bytes each (4 written, 8 when the ROP
   reads the destination), MCLK at mclk kHz: bytes x SCLK / (bytes a clock x MCLK) SCLK cycles, in us. A 2D fill has
   no fragment term (the doc's 640x480 8 bpp desktop fill takes 19,200 clocks, its bytes / 16), so SCLK cancels. */
static u32
model_us(rr *r, u32 mclk, u32 bytes_px)
{
    u32 mc = rd(r, MEM_CNTL), ddr = (rd(r, MEM_SDRAM_MODE_REG) >> 30) & 1;
    u32 bpc = 8 * (r100(r) && (mc & 1) ? 2 : 1);
    if (!r100(r) && (mc & 8))
        bpc /= 2;
    bpc <<= ddr;
    return ((1u << 20) / bpc) * bytes_px * 10 / (mclk / 100);
}

static void
engine_clock(rr *r)
{
    if (!rr_case(r, "rreg-bus-engine-clock", "M6 RRG pp. 2-36, 2-46, 2-54; M6 pinout p. 2-9 (PCICLK 33 MHz on PCI, 66 MHz on AGP); Linux radeon_clocks.c: SPLL/MPLL = 2 x 27 MHz x FB / REF, codes 1-4 divide by 1, 2, 4, 8, MCLK code 0 PCICLK; doc Bandwidth"))
        return;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    u32 div = rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV), s0 = rr_pll_rd(r, PLL_SCLK_CNTL), m0 = rr_pll_rd(r, PLL_MCLK_CNTL);
    u32 ref = div & 0xff, spll = ref ? 2 * XTALIN_KHZ * ((div >> 16) & 0xff) / ref : 0;
    u32 mpll = ref ? 2 * XTALIN_KHZ * ((div >> 8) & 0xff) / ref : 0, mclk2 = mpll / 2;
    rr_note(r, "SPLL %u kHz, MPLL %u kHz; SCLK_CNTL %08x, MCLK_CNTL %08x", spll, mpll, s0, m0);
    u32 t2 = clocked_fill(r, s0, m0, 2, 2, 0xf0);
    u32 t3 = clocked_fill(r, s0, m0, 3, 3, 0xf0);
    u32 t0 = clocked_fill(r, s0, m0, 2, 0, 0xf0); /* MCLK code 0 is PCICLK; SCLK's is "not PCICLK" (p. 2-54) */
    u32 tm = clocked_fill(r, s0, m0, 2, 4, 0x5a); /* ROP 5Ah reads the destination: memory bound in the model */
    rr_flush_idle(r);
    u32 drawn = vrd32(r, BIG_OFF);
    rr_info(r, "us, SCLK and MCLK code 2", t2);
    rr_info(r, "us, both code 3", t3);
    rr_info(r, "us, SCLK code 2, MCLK code 0", t0);
    rr_check(r, "the fills drew (ROP 5Ah over 00A5C3E1h with 00A5C3E1h)", 0, drawn);
    rr_check(r, "both clocks code 3 against code 2: twice the time, within 15%", 1, t2 && near(t3, 2 * t2, 15));
    rr_check(r, r100(r) ? "MCLK code 0 (PCICLK, the 66.67 MHz AGP clock): the doc's engine time within 15%" : "MCLK code 0 (PCICLK, 33.33 MHz): the doc's engine time within 15%",
             1, near(t0, model_us(r, r100(r) ? AGPCLK_KHZ : PCICLK_KHZ, 4), 15));
    rr_note(r, "SCLK code 0 is not run: the RRG calls it \"not PCICLK\" and names no clock");
    rr_check(r, "SCLK and MCLK code 2: the doc's engine time within 15%", 1, near(t2, model_us(r, mclk2, 4), 15));
    rr_check(r, "MCLK code 4 with a destination read: the doc's engine time within 15%", 1,
             near(tm, model_us(r, mpll / 8, 8), 15));
    if (r100(r)) {
        u32 t7 = clocked_fill(r, s0, m0, 7, 2, 0xf0);
        rr_info(r, "us, SCLK code 7 (MPLL), MCLK code 2", t7);
        rr_note(r, "a 2D fill's time hangs on MCLK alone in the doc's model: code 7 cannot tell 182.25 from 364.5 MHz; open");
        u32 mc = rd(r, MEM_CNTL);
        wr(r, MEM_CNTL, mc & ~3u); /* one channel: the fill at 8 MB is inside channel A's 32 MB */
        u32 t1ch = clocked_fill(r, s0, m0, 2, 4, 0x5a), want = model_us(r, mpll / 8, 8);
        wr(r, MEM_CNTL, mc);
        rr_info(r, "us, one channel, MCLK code 4, destination read", t1ch);
        rr_check(r, "one channel: the doc's engine time within 15%", 1, near(t1ch, want, 15));
    }
    rr_note(r, "SCLK's own divider does not show in a 2D fill's time; MCLK codes 2, 3, 4 and 0 are timed");
    rr_note(r, "codes 1 (memory past its rating), 5 (external) and 6 (test) are not run: no such clock is fitted and a stopped MCLK loses memory");
    rr_check(r, "SCLK_CNTL as found", s0, rr_pll_rd(r, PLL_SCLK_CNTL));
    rr_check(r, "MCLK_CNTL as found", m0, rr_pll_rd(r, PLL_MCLK_CNTL));
}

/* ---- cases that can stop the chip: last ---- */

static void
pcigart_out(rr *r)
{
    if (!rr_case(r, "rreg-bus-pcigart-out", "M6 RRG p. 2-25; Linux r100_pci_gart_enable: DIS_OUT_OF_PCI_GART_ACCESS drops accesses outside the windows and the GART"))
        return;
    mc_state s;
    gart     g;
    if (!bus_begin(r, &s, &g))
        return;
    volatile u8 *page = sys_page_above(r, fb_top(r));
    if (!page) {
        mc_restore(r, &s);
        rr_skip(r, "no locked page above video memory's MC range");
        return;
    }
    u32 bus = rr_sys_bus(r, page), src = rr_alloc(r, 16, 16), dst = rr_alloc(r, 32, 16);
    put32(page, 0, 0x5252b064u);
    put32(page, 0x100, 0x11111111u);
    vwr32(r, src, 0x5252b164u);
    u32 d[8] = { bus, rr_mc(r, dst), 4, 0, rr_mc(r, src), bus + 0x100, DMA_EOL | 4, 0 };
    u32 t    = dma_table(r, d, 2);
    vwr32(r, dst, 0xdeadbeefu);
    int ran_out = dma_run(r, DMA_GUI, t, 1000); /* DIS_OUT set by bus_begin */
    u32 rd_out = vrd32(r, dst), wr_out = get32(page, 0x100);
    wr(r, AIC_CNTL, PCIGART_TRANSLATE_EN);
    vwr32(r, dst, 0xdeadbeefu);
    int ran_in = dma_run(r, DMA_GUI, t, 1000);
    u32 rd_in = vrd32(r, dst), wr_in = get32(page, 0x100);
    mc_restore(r, &s);
    rr_note(r, "page at bus %08x", bus);
    rr_info(r, "the table ended with DIS_OUT set (1)", (u32) ran_out);
    rr_check(r, "DIS_OUT set: the read outside reaches no memory", 0, rd_out == 0x5252b064u);
    rr_check(r, "DIS_OUT set: the write outside reaches no memory", 0x11111111u, wr_out);
    rr_check(r, "DIS_OUT clear: the table ended", 1, (u32) ran_in);
    rr_check(r, "DIS_OUT clear: the read goes to the bus untranslated", 0x5252b064u, rd_in);
    rr_check(r, "DIS_OUT clear: the write goes to the bus untranslated", 0x5252b164u, wr_in);
}

static void
pci_status(rr *r)
{
    if (!rr_case(r, "rreg-bus-pci-status", "M6 RRG p. 2-4; dumps: STATUS 0290h (7000), 02B0h (7200, 66 MHz); RECEIVED_MASTER_ABORT [13] on a bus-master cycle nobody claims, W1C"))
        return;
    u32 st = cfg16(PCI_STATUS);
    rr_check(r, "STATUS", r100(r) ? 0x02b0 : 0x0290, st);
    plat_cfg_write(PCI_STATUS, 2, 0xf900);
    cfg_check(r, "STATUS after writing 1s to the error bits", PCI_COMMAND, 0xffff0000u, st << 16);
    mc_state s;
    mc_save(r, &s);
    mc_narrow(r);
    wr(r, AIC_CNTL, 0); /* no GART, nothing dropped: MC 40000000h goes to the bus as it is */
    u32 dst  = rr_alloc(r, 16, 16);
    u32 d[4] = { 0x40000000u, rr_mc(r, dst), DMA_EOL | 4, 0 };
    int ran  = dma_run(r, DMA_GUI, dma_table(r, d, 1), 1000);
    mc_restore(r, &s);
    u32 abort = cfg16(PCI_STATUS);
    plat_cfg_write(PCI_STATUS, 2, 0x2000);
    u32 acked = cfg16(PCI_STATUS);
    rr_info(r, "the DMA read from 40000000h ended (1)", (u32) ran);
    rr_check_mask(r, "RECEIVED_MASTER_ABORT after a read nobody claims", 0x2000, 0x2000, abort);
    rr_check(r, "STATUS after writing 1 to it", st, acked);
}

static void
bm_disable(rr *r)
{
    if (!rr_case(r, "rreg-bus-bm-disable", "M6 RRG pp. 2-4, 2-10; PCI 2.2: COMMAND BUS_MASTER_EN clear, or BUS_CNTL BUS_MASTER_DIS set, stops the chip's bus mastering"))
        return;
    mc_state s;
    gart     g;
    if (!r->cp_on) {
        rr_skip(r, "no ring");
        return;
    }
    if (!bus_begin(r, &s, &g))
        return;
    u32 cmd = cfg16(PCI_COMMAND), bc = rd(r, BUS_CNTL), during[2], after[2];
    for (u32 way = 0; way < 2; way++) {
        ib_put(g.page[way], SCRATCH2, 0x5252b034u + (way << 8));
        wr(r, SCRATCH2, 0);
        if (way)
            wr(r, BUS_CNTL, bc | BUS_MASTER_DIS);
        else
            plat_cfg_write(PCI_COMMAND, 2, cmd & ~CMD_BM);
        ib_at(r, GART_LO + way * 4096, 2);
        rr_cp_kick(r);
        u32 v = 0;
        for (u32 i = 0; i < 4000 && !v; i++) /* bounded by reads, not time */
            v = rd(r, SCRATCH2);
        during[way] = v;
        wr(r, BUS_CNTL, bc);
        plat_cfg_write(PCI_COMMAND, 2, cmd);
        if (!rr_cp_wait(r, 2000)) {
            rr_engine_reset(r);
            rr_cp_start(r, 4096);
        }
        after[way] = rd(r, SCRATCH2);
    }
    mc_restore(r, &s);
    rr_check(r, "COMMAND BUS_MASTER_EN clear: an IB in system memory does not run", 0, during[0]);
    rr_check(r, "BUS_CNTL BUS_MASTER_DIS: an IB in system memory does not run", 0, during[1]);
    rr_info(r, "the first IB once bus mastering was back", after[0]);
    rr_info(r, "the second IB once bus mastering was back", after[1]);
}

static void
pll_errata(rr *r)
{
    if (!rr_case(r, "rreg-bus-pll-errata", "DDX radeon_driver.c, Linux r100.c CHIP_ERRATA_PLL_DELAY: the RV100 wants a wait after each PLL access or may hang"))
        return;
    if (r100(r)) {
        rr_skip(r, "the erratum is the RV100's");
        return;
    }
    u32 first = rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV), odd = 0;
    for (u32 i = 0; i < 1000; i++)
        odd += rr_pll_rd(r, PLL_M_SPLL_REF_FB_DIV) != first;
    rr_info(r, "of 1000 back-to-back PLL reads, those that disagreed", odd);
    rr_note(r, "a hang is the hardware's risk, not an outcome the sources give: the case ends here or not at all");
}

void
rr_cases_bus(rr *r)
{
    irq_reset(r);
    pci_ids(r);
    pci_command(r);
    pci_misc(r);
    cap_chain(r);
    agp_status(r);
    agp_command(r);
    pm_cap(r);
    pm_pmcsr(r);
    subsys(r);
    cfg_mirror(r);
    rom_bar(r);
    bios_dis_rom(r);
    bar_size(r);
    decode_gate(r);
    reg_aper1(r);
    bar2_repeat(r);
    io_bar(r);
    mm_index(r);
    mm_aper(r);
    undeclared(r);
    bar0_wrap(r);
    hdp_aper(r);
    rev_id(r);
    vga_ram_en(r);
    vga_io_dis(r);
    aper_reg_endian(r);
    config_aper(r);
    memsize(r);
    xstrap(r);
    bonds(r);
    bus_cntl(r);
    pads(r);
    vga_page_sel(r);
    agp_cntl(r);
    pm_bus_cntl1(r);
    pll_index(r);
    pll_undeclared(r);
    pll_resets(r);
    test_counter(r);
    pll_storage(r);
    pm_clk_pwrmgt(r);
    pm_pll_pwrmgt(r);
    pm_dynclk(r);
    pm_pixclk_gate(r);
    mem_channels(r);
    addr_mapping(r);
    mc_storage(r);
    mc_location(r);
    mc_status(r);
    mc_route(r);
    agp_window(r);
    pcigart(r);
    pcigart_tlb(r);
    hdp(r);
    surface_cntl(r);
    surface_regs(r);
    surface_macro(r);
    surface_micro(r);
    surface_depth(r);
    surface_swap(r);
    surface_overlap(r);
    surface_flags(r);
    dma_status(r);
    dma_table_case(r);
    dma_flags(r);
    dma_irq(r);
    dma_edge(r);
    dma_queue(r);
    irq_cntl(r);
    irq_latch(r);
    irq_gui_idle(r);
    sw_int(r);
    bios_scratch(r);
    pm_dac_pdwn(r);
    pm_dac_macro(r);
    engine_clock(r);
    pcigart_out(r);
    pci_status(r);
    bm_disable(r);
    pll_errata(r);
}
