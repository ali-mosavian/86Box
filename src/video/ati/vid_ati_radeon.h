/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the chip's state and the registers
 *          its blocks share. Offsets and fields follow the Mobility M6
 *          Register Reference Guide and xf86-video-ati's radeon_reg.h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_RADEON_H
#define VIDEO_ATI_RADEON_H

#include <stdint.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati.h"
#include "vid_ati_2d.h"

/* The apertures. BAR0 decodes the size ROM strap AP_SIZE gives, whatever
   the memory fitted (vid_ati_radeon.c), 128 MB on the shipped boards;
   BAR2 64 KB on the RV100; BAR1 256 bytes of I/O, the registers' first
   256 bytes (lspci of the boards). */
#define RADEON_LFB_SIZE       0x08000000 /* BAR0 under AP_SIZE 00 */
#define RADEON_REGS_SIZE      0x00010000
#define RADEON_R100_REGS_SIZE 0x00080000 /* the R100's BAR2: the register file repeats through it */
#define RADEON_IO_SIZE        0x00000100
#define RADEON_ROM_SIZE       0x00020000 /* the flash: 128 KB */
#define RADEON_PLL_SIZE       0x00000100 /* 64 PLL registers */

/* The ROM based straps: the AGP PLL's VCO and charge pump gains in 70h
   [2:0] and [6:4], AP_SIZE in 73h [5:4], the subsystem ids at 74h-77h
   (M6 pinout specification, Table 2-25). */
#define RADEON_ROM_STRAP_AGP_GAINS 0x70
#define RADEON_ROM_STRAP_AP_SIZE   0x73
#define RADEON_ROM_STRAP_SUBSYS    0x74

/* CONFIG_XSTRAP: the straps as latched (M6 pinout Table 2-27). */
#define RADEON_XSTRAP_VGA_DISABLE   0x00000001 /* [0] pin GPIO[7] */
#define RADEON_XSTRAP_AP_SIZE_SHIFT 16         /* [17:16] from ROM 73h [5:4] */
#define RADEON_XSTRAP_ROMIDCFG_ST   0x00600000 /* [22:20] pins GPIO[13:11]: 6, an ST serial ROM */
#define RADEON_XSTRAP_BUSCFG_PCI33  0x05000000 /* [26:24] pins GPIO[6:4]: 5, PCI 33 MHz; 0, AGP */

/* The register windows (M6 RRG: MM_INDEX, MM_DATA, CLOCK_CNTL_INDEX and
   CLOCK_CNTL_DATA). */
#define RADEON_MM_INDEX                0x0000
#define RADEON_MM_DATA                 0x0004
#define RADEON_CLOCK_CNTL_INDEX        0x0008
#define RADEON_CLOCK_CNTL_DATA         0x000c
#define RADEON_CONFIG_MIRROR           0x0f00 /* PCI configuration space, read only */
#define RADEON_CONFIG_MIRROR_END       0x0fff

#define RADEON_BIOS_0_SCRATCH          0x0010 /* to BIOS_7_SCRATCH at 2Ch */
#define RADEON_BUS_CNTL                0x0030
#define RADEON_BUS_CNTL1               0x0034
#define RADEON_MEM_VGA_WP_SEL          0x0038 /* the VGA window's write pages */
#define RADEON_MEM_VGA_RP_SEL          0x003c /* and read pages */
#define RADEON_GEN_INT_CNTL            0x0040
#define RADEON_GEN_INT_STATUS          0x0044
#define RADEON_HI_STAT                 0x004c
#define RADEON_CRTC_GEN_CNTL           0x0050
#define RADEON_CRTC_EXT_CNTL           0x0054
#define RADEON_DAC_CNTL                0x0058
#define RADEON_CRTC_STATUS             0x005c
#define RADEON_GPIO_VGA_DDC            0x0060 /* the GPIO pads, in this order */
#define RADEON_GPIO_DVI_DDC            0x0064
#define RADEON_GPIO_MONID              0x0068
#define RADEON_GPIO_CRT2_DDC           0x006c
#define RADEON_GPIO_PADS               4
#define RADEON_DAC_CNTL2               0x007c
#define RADEON_PALETTE_INDEX           0x00b0
#define RADEON_PALETTE_DATA            0x00b4
#define RADEON_PALETTE_30_DATA         0x00b8
#define RADEON_CONFIG_CNTL             0x00e0
#define RADEON_CONFIG_XSTRAP           0x00e4
#define RADEON_CONFIG_BONDS            0x00e8
#define RADEON_CONFIG_MEMSIZE          0x00f8
#define RADEON_CONFIG_APER_0_BASE      0x0100
#define RADEON_CONFIG_APER_1_BASE      0x0104
#define RADEON_CONFIG_APER_SIZE        0x0108
#define RADEON_CONFIG_REG_1_BASE       0x010c
#define RADEON_CONFIG_REG_APER_SIZE    0x0110
#define RADEON_CONFIG_MEMSIZE_EMBEDDED 0x0114
#define RADEON_HOST_PATH_CNTL          0x0130
#define RADEON_HDP_DEBUG               0x0138
#define RADEON_SW_SEMAPHORE            0x013c
#define RADEON_TEST_DEBUG_MUX          0x0124
#define RADEON_MEM_CNTL                0x0140
#define RADEON_MC_FB_LOCATION          0x0148
#define RADEON_MC_AGP_LOCATION         0x014c
#define RADEON_AGP_BASE                0x0170
#define RADEON_MC_STATUS               0x0150
#define RADEON_MEM_SDRAM_MODE_REG      0x0158
#define RADEON_BM_STATUS               0x0160
#define RADEON_PAD_AGPINPUT_DELAY      0x0164
#define RADEON_PAD_CTLR_STRENGTH       0x0168
#define RADEON_PAD_CTLR_UPDATE         0x016c
#define RADEON_SEPROM_CNTL1            0x01c0
#define RADEON_AIC_CNTL                0x01d0 /* the PCI GART, to AIC_TLB_DATA */
#define RADEON_AIC_STAT                0x01d4
#define RADEON_AIC_PT_BASE             0x01d8
#define RADEON_AIC_LO_ADDR             0x01dc
#define RADEON_AIC_HI_ADDR             0x01e0
#define RADEON_AIC_TLB_ADDR            0x01e4
#define RADEON_AIC_TLB_DATA            0x01e8
#define RADEON_MEDIA_0_SCRATCH         0x01f0 /* then MEDIA_1_SCRATCH */
#define RADEON_CRTC_H_TOTAL_DISP       0x0200 /* then H_SYNC_STRT_WID, V_TOTAL_DISP, V_SYNC_STRT_WID */
#define RADEON_CRTC_VLINE_CRNT_VLINE   0x0210
#define RADEON_CRTC_CRNT_FRAME         0x0214
#define RADEON_CRTC_GUI_TRIG_VLINE     0x0218
#define RADEON_CRTC_OFFSET_RIGHT       0x0220
#define RADEON_CRTC_OFFSET             0x0224
#define RADEON_CRTC_OFFSET_CNTL        0x0228
#define RADEON_CRTC_PITCH              0x022c
#define RADEON_OVR_CLR                 0x0230
#define RADEON_OVR_WID_LEFT_RIGHT      0x0234 /* then OVR_WID_TOP_BOTTOM */
#define RADEON_DISPLAY_BASE_ADDR       0x023c
#define RADEON_CUR_OFFSET              0x0260 /* then CUR_HORZ_VERT_POSN and CUR_HORZ_VERT_OFF */
#define RADEON_CUR_HORZ_VERT_POSN      0x0264
#define RADEON_CUR_HORZ_VERT_OFF       0x0268
#define RADEON_CUR_CLR0                0x026c
#define RADEON_CUR_CLR1                0x0270
#define RADEON_CRTC_MORE_CNTL          0x027c
#define RADEON_DAC_EXT_CNTL            0x0280
#define RADEON_FP_HORZ_STRETCH         0x028c
#define RADEON_FP_VERT_STRETCH         0x0290
#define RADEON_ICON_OFFSET             0x02b0
#define RADEON_GRPH_BUFFER_CNTL        0x02f0
#define RADEON_DMA_GUI_TABLE_ADDR      0x0780 /* the GUI DMA channel's registers */
#define RADEON_DMA_VID_TABLE_ADDR      0x07a0 /* the video DMA channel's, alike */
#define RADEON_DMA_SRC_ADDR            0x04   /* a channel's registers from its TABLE_ADDR */
#define RADEON_DMA_DST_ADDR            0x08
#define RADEON_DMA_COMMAND             0x0c
#define RADEON_DMA_STATUS              0x10
#define RADEON_DMA_ACT_DSCRPTR         0x14
#define RADEON_DMA_CHANNELS            2
#define RADEON_CP_PAYLOAD              0x4000 /* the longest type-3 body: COUNT's 14 bits */
#define RADEON_RBBM_CNTL               0x00ec
#define RADEON_RBBM_SOFT_RESET         0x00f0
#define RADEON_CP_RB_BASE              0x0700 /* the command processor's */
#define RADEON_CP_RB_CNTL              0x0704
#define RADEON_CP_RB_RPTR_ADDR         0x070c
#define RADEON_CP_RB_RPTR              0x0710
#define RADEON_CP_RB_WPTR              0x0714
#define RADEON_CP_RB_WPTR_DELAY        0x0718
#define RADEON_CP_RB_RPTR_WR           0x071c
#define RADEON_CP_IB_BASE              0x0738
#define RADEON_CP_IB_BUFSZ             0x073c
#define RADEON_CP_CSQ_CNTL             0x0740
#define RADEON_SCRATCH_UMSK            0x0770
#define RADEON_SCRATCH_ADDR            0x0774
#define RADEON_CP_STAT                 0x07c0
#define RADEON_CP_ME_CNTL              0x07d0
#define RADEON_CP_ME_RAM_ADDR          0x07d4 /* then ME_RAM_RADDR and ME_RAM_DATAH */
#define RADEON_CP_ME_RAM_DATAL         0x07e0
#define RADEON_CP_DEBUG                0x07ec
#define RADEON_CP_CSQ_STAT             0x07f8
#define RADEON_CP_CSQ_APER_PRIMARY     0x1000 /* to 11FCh */
#define RADEON_CP_CSQ_APER_INDIRECT    0x1300 /* to 13FCh */
#define RADEON_DAC_MACRO_CNTL          0x0d04
#define RADEON_DISP_PWR_MAN            0x0d08
#define RADEON_DAC_CRC_SIG1            0x0d18 /* then DAC_CRC_SIG2 */
#define RADEON_RBBM_STATUS             0x0e40
#define RADEON_RBBM_CNTL_MIRROR        0x0e44
#define RADEON_RBBM_SOFT_RESET_MIRROR  0x0e48
#define RADEON_SURFACE_CNTL            0x0b00
#define RADEON_SURFACE0_LOWER_BOUND    0x0b04 /* then UPPER_BOUND and INFO; SURFACE1 16 bytes on */
#define RADEON_SURFACES                8
#define RADEON_SURFACE_ACCESS_FLAGS    0x0bf8
#define RADEON_SURFACE_ACCESS_CLR      0x0bfc
#define RADEON_SCRATCH_REG0            0x15e0 /* to SCRATCH_REG5 at 15F4h */
#define RADEON_WAIT_UNTIL              0x1720
#define RADEON_ISYNC_CNTL              0x1724
#define RADEON_RBBM_STATUS_MIRROR      0x1740

/* PLL registers, by index (M6 RRG: CLKIND). */
#define RADEON_PLL_CLK_PIN_CNTL      0x01
#define RADEON_PLL_PPLL_CNTL         0x02
#define RADEON_PLL_PPLL_REF_DIV      0x03 /* then PPLL_DIV_0 to PPLL_DIV_3 */
#define RADEON_PLL_PPLL_DIV_0        0x04
#define RADEON_PLL_VCLK_ECP_CNTL     0x08
#define RADEON_PLL_HTOTAL_CNTL       0x09
#define RADEON_PLL_M_SPLL_REF_FB_DIV 0x0a
#define RADEON_PLL_AGP_PLL_CNTL      0x0b
#define RADEON_PLL_SPLL_CNTL         0x0c
#define RADEON_PLL_SCLK_CNTL         0x0d
#define RADEON_PLL_MPLL_CNTL         0x0e
#define RADEON_PLL_MDLL_CKO          0x0f
#define RADEON_PLL_MDLL_RDCKA        0x10
#define RADEON_PLL_MDLL_RDCKB        0x11
#define RADEON_PLL_MCLK_CNTL         0x12
#define RADEON_PLL_TEST_CNTL         0x13
#define RADEON_PLL_CLK_PWRMGT_CNTL   0x14
#define RADEON_PLL_PLL_PWRMGT_CNTL   0x15
#define RADEON_PLL_CG_TEST_MACRO     0x16 /* CG_TEST_MACRO_RW_WRITE, _READ, _DATA, _CNTL */
#define RADEON_PLL_DISP_TEST_MACRO   0x1a /* DISP_TEST_MACRO_RW_WRITE, _READ, _DATA, _CNTL */
#define RADEON_PLL_MCLK_MISC         0x1f
#define RADEON_PLL_TV_PLL_FINE_CNTL  0x20 /* then TV_PLL_CNTL, TV_PLL_CNTL1, TV_DTO_INCREMENTS */
#define RADEON_PLL_P2PLL_CNTL        0x2a /* then P2PLL_REF_DIV, P2PLL_DIV_0 */
#define RADEON_PLL_PIXCLKS_CNTL      0x2d
#define RADEON_PLL_HTOTAL2_CNTL      0x2e

#define RADEON_CRTC_EXT_DISP_EN      0x01000000 /* CRTC_GEN_CNTL: the extended display, not VGA */
#define RADEON_VGA_ATI_LINEAR        0x00000008 /* CRTC_EXT_CNTL: VGA memory addressed linearly */
#define RADEON_VGA_MEM_PS_EN         0x00080000 /* CRTC_EXT_CNTL: MEM_VGA_WP_SEL and _RP_SEL page the window */

/* BAR0 holds two frame-buffer apertures of half its size, BAR2 two
   register apertures of 32 KB; CONFIG_APER_SIZE and CONFIG_REG_APER_SIZE
   report them (M6 RRG p. 2-6, and the registers of two boards,
   hardware-evidence.md). */
#define RADEON_REG_APER_SIZE     0x00008000

#define RADEON_BUS_MASTER_DIS    0x00000040 /* BUS_CNTL: no bus mastering */
#define RADEON_BIOS_DIS_ROM      0x00001000 /* BUS_CNTL: the expansion ROM hidden */
#define RADEON_CFG_VGA_RAM_EN    0x00000100 /* CONFIG_CNTL: MISC's RAM enable, mirrored */
#define RADEON_CFG_VGA_IO_DIS    0x00000200 /* CONFIG_CNTL: no legacy VGA I/O decode */
#define RADEON_CONFIG_CNTL_RW    0x00000230 /* APER_REG_ENDIAN [5:4], CFG_VGA_IO_DIS */
#define RADEON_CFG_ATI_REV_SHIFT 16         /* CONFIG_CNTL [19:16], read only */
#define RADEON_HOST_PATH_CNTL_RW 0xf7800000 /* HDP_APER_CNTL [23] to HDP_SOFT_RESET [26], [31:28] */
#define RADEON_HDP_APER_CNTL     0x00800000 /* HOST_PATH_CNTL: aperture 1 above aperture 0 */
#define RADEON_MM_APER           0x80000000 /* MM_INDEX: MM_DATA reaches video memory */
#define RADEON_MM_ADDR           0x7fffffff
#define RADEON_CONFIG_MEMSIZE_RW 0x1f000000 /* video memory in 16 MB units [28:24] */
#define RADEON_PLL_ADDR          0x0000003f /* CLOCK_CNTL_INDEX */
#define RADEON_PLL_WR_EN         0x00000080
#define RADEON_PLL_INDEX_RW      0x000003bf /* PLL_ADDR, PLL_WR_EN and PPLL_DIV_SEL */
#define RADEON_TEST_CLK0_SHIFT   8          /* TEST_DEBUG_MUX [12:8]: the clock TEST_COUNT counts */
#define RADEON_TEST_CLK0_MASK    0x1f
#define RADEON_PLL_MASK_READ_B   0x00000200 /* PLL_TEST_CNTL: TEST_COUNT reads hold */
#define RADEON_TEST_COUNT_SHIFT  24

/* GEN_INT_STATUS's events, each enabled by the same bit of GEN_INT_CNTL
   (M6 RRG pp. 2-31 to 2-35). */
#define RADEON_INT_VBLANK   0x00000001 /* CRTC_VBLANK_STAT */
#define RADEON_INT_VLINE    0x00000002 /* CRTC_VLINE_STAT */
#define RADEON_INT_VSYNC    0x00000004 /* CRTC_VSYNC_STAT */
#define RADEON_INT_GUI_IDLE 0x00080000 /* GUI_IDLE_STAT */
#define RADEON_INT_SW       0x02000000 /* SW_INT */
#define RADEON_INT_GUIDMA   0x40000000 /* GUIDMA_STAT */
#define RADEON_INT_VIDDMA   0x80000000 /* VIDDMA_STAT */
#define RADEON_INT_EVENTS   0xfa080eff /* every event bit: [7:0], [11:9], 19, 25, [31:27] */

/* The command FIFO's entries, and a host write one holds
   (vid_ati_radeon_fifo.c). */
#define RADEON_CMDFIFO_ENTRIES 64
typedef struct radeon_cmdfifo_entry_t {
    uint32_t         off, val, mask;
    ati_trace_path_t path;
} radeon_cmdfifo_entry_t;

/* A chip's Z mask as 3D_CLEAR_ZMASK counts it: an entry covers a block
   of tiles side by side, and each tile has its own state field in the
   packet's mask, 32 / tiles bits from the low end; any of the field's
   keep bits set keeps that tile's depth (vid_ati_radeon_3d.c). */
typedef struct radeon_zmask_t {
    uint8_t  width;  /* pixels an entry covers across */
    uint8_t  height; /* and down */
    uint8_t  tiles;  /* tiles across an entry */
    uint8_t  first;  /* the packet's first entry counts this many an entry */
    uint32_t keep;
} radeon_zmask_t;

/* A chip of the family: what its registers report. */
typedef struct radeon_chip_t {
    uint8_t        ati_rev;   /* CONFIG_CNTL.CFG_ATI_REV_ID */
    uint8_t        pipes;     /* pixel pipelines */
    uint8_t        channels;  /* 64-bit memory channels, each with an equal share of the memory: the R100's A and B */
    uint8_t        half_mode; /* MEM_CNTL bit 3 halves the one channel's bus (RV100) */
    uint8_t        tcl;       /* a TCL unit: the R100's; the RV100 has none */
    uint8_t        ov0_coef;  /* OV0_LIN_TRANS's coefficient field bits: S3.11 (15) on the R100, S3.8 (12) on the RV100 */
    radeon_zmask_t zmask;
    uint8_t        stencil_bug; /* the R100's stencil ops: DEC and INC_WRAP do DEC_WRAP, DEC_WRAP and INVERT do INVERT */
    uint8_t        depth_tiled; /* the 3D engine's depth in the depth tiles (the R100's), not in rows */
    uint8_t        pal6_vga;    /* PALETTE_DATA's 6-bit DAC only while the VGA drives the display (RV100); 8 bits in extended modes */
} radeon_chip_t;

#define RADEON_TCL_VECTORS 512 /* the TCL's vector memory, octwords of four floats */
#define RADEON_TCL_SCALARS 512 /* its scalar memory, floats */
#define RADEON_TCL_UCPS    6   /* user clip planes */
#define RADEON_TCL_BLENDS  4   /* matrices the TCL blends a vertex by, a weight each */
#define RADEON_OV0_BUFFERS 4   /* the overlay's: the source, its U and V planes, the subpicture */

typedef struct radeon_t {
    const radeon_chip_t *chip;

    svga_t        svga;
    rom_t         bios_rom;
    mem_mapping_t lfb_mapping;  /* BAR0 */
    mem_mapping_t mmio_mapping; /* BAR2 */

    ati_vga_window_t vga_win; /* A0000h as MEM_VGA_WP_SEL and _RP_SEL page it (vid_ati_radeon.c) */

    ati_pci_t   pci; /* the configuration space (vid_ati_pci.c) */
    ati_regs_t  regs;
    ati_regs_t  pll; /* the PLL registers behind CLOCK_CNTL_INDEX and _DATA */
    ati_trace_t trace;
    int         trace_fb; /* BOX_VIDEO_TRACE=fb: video memory too */

    double          ref_freq_hz; /* the board's reference clock, Xtalin */
    uint8_t         agp;         /* an AGP board: the AGP window reaches the bus at AGP_BASE */
    uint32_t        pin_straps;  /* CONFIG_XSTRAP's fields the board's pins set */
    ati_pll_count_t pll_test;    /* PLL_TEST_CNTL.TEST_COUNT (vid_ati_clock.c) */
    ati_ppll_t      ppll;        /* the pixel clock PLL's working dividers (vid_ati_clock.c) */

    void *ddc_bus[RADEON_GPIO_PADS]; /* an I2C bus per pad pair (vid_ati_radeon_gpio.c) */
    void *ddc;                       /* the monitor's EDID on one of them */

    ati_i2c_master_t mm_i2c; /* the multimedia I2C master at 90h (vid_ati_radeon_i2c.c) */

    uint32_t int_status; /* GEN_INT_STATUS's latched events (vid_ati_radeon_irq.c) */
    uint8_t  irq_state;  /* INTA as pci_set_irq last drove it */

    uint32_t gart_tlb[2];  /* AIC_TLB_ADDR and _DATA: the last page translated (vid_ati_radeon_gart.c) */
    uint8_t  gart_tlb_vld; /* AIC_STAT.AIC_TLB_VLD: they hold one */

    struct {
        uint32_t src, dst, command, act; /* the last descriptor run, as it ended */
        uint32_t tables;                 /* tables queued since reset */
    } dma[RADEON_DMA_CHANNELS];          /* vid_ati_radeon_dma.c */

    struct {
        uint32_t       rptr;         /* CP_RB_RPTR: the next ring dword */
        uint32_t       wptr;         /* CP_RB_WPTR */
        uint32_t       wptr_written; /* CP_RB_WPTR as last written, ahead of wptr while held */
        uint32_t       wptr_held;    /* the writes CP_RB_WPTR_DELAY holds */
        ati_timeline_t wptr_line;    /* until PRE_WRITE_TIMER runs out */
        pc_timer_t     wptr_timer;   /* when it does */
        int            ring_busy;    /* running the primary stream */
        int            ib_busy;      /* running an indirect buffer */
        uint32_t       wait;         /* the WAIT_UNTIL conditions the stream is held on */
        int            vline;        /* the VLINE signal as the wait last saw it */
        uint32_t       csq_taken[2]; /* the dwords the ME took from each queue: CP_CSQ_STAT's RPTRs */
        struct {
            uint32_t q[128]; /* by the dwords put, modulo 128 */
            uint32_t put;    /* the dwords put on the queue, by PIO or the bus master */
        } pio[2];            /* the primary and indirect queues' PIO dwords */
        struct {
            uint32_t base, pos, end; /* its first dword's address, the next dword, its length */
            unsigned swap;
            int      held;     /* a wait stopped it with dwords left */
        } ib;                  /* the indirect buffer being run */
        ati_pm4_ucode_t ucode; /* the micro engine's RAM */
        /* The build in the RAM; NULL: not looked up since the RAM was written. */
        const struct radeon_ucode_build_t *build;
        uint32_t                           pl[RADEON_CP_PAYLOAD]; /* a type-3 packet's body */
    } cp;                                                         /* vid_ati_radeon_cp.c */

    struct {
        radeon_cmdfifo_entry_t q[RADEON_CMDFIFO_ENTRIES]; /* the writes held, the bottom at head */
        unsigned               head, n;
        uint32_t               wait;  /* the bottom's WAIT_UNTIL while its conditions hold it */
        int                    vline; /* the VLINE signal as that wait last saw it */
        int                    isync; /* ISYNC_CNTL held the bottom write at the last look */
        int                    busy;  /* letting writes go */
    } fifo;                           /* vid_ati_radeon_fifo.c */

    struct {
        ati_timeline_t line;   /* the work the engines were given */
        uint32_t       blocks; /* RBBM_STATUS's busy bits of that work */
        pc_timer_t     timer;  /* at its end, for a stream that waits */
    } eng;                     /* vid_ati_radeon_engine.c */

    uint8_t  surfaces;   /* the surfaces the host apertures translate (vid_ati_radeon_surface.c) */
    uint8_t  swaps;      /* a surface or SURFACE_CNTL sets a byte swap */
    uint8_t  surf_held;  /* the surface that holds surf_block, or RADEON_SURFACES */
    uint32_t surf_block; /* the 2 KB block of the aperture last looked up */

    /* The 2D engine (vid_ati_2d.c, its R100 parts in vid_ati_radeon_2d.c).
       Its surfaces hold an engine address and the pitch in bytes [13:0]
       with the tiling in [31:30], as DST_PITCH and DST_TILE give them. */
    ati_2d_t   gui;
    ati_lane_t lane; /* what it draws video memory through */
    /* The MPEG-2 macroblock engine (vid_ati_mpeg.c, placed by
       vid_ati_radeon_mpeg.c). */
    ati_mpeg_t mpeg;
    /* A window outside video memory, or one whose dwords the side's
       DP_DST_ENDIAN or DP_SRC_ENDIAN swaps: its bytes, copied in through
       the memory controller and written back when drawn; one for the
       destination, one for the source. */
    struct radeon_2d_stage {
        uint8_t *buf;
        uint32_t room;
        uint32_t addr; /* the engine address of buf[0] */
        uint32_t len;
        unsigned swap; /* radeon_mc_swap's mode of each dword, both ways */
    } stage[2];
    /* The source CLUT, entries in the destination format, and the entry
       SRC_CLUT_DATA and SRC_CLUT_DATA_RD go to next. */
    uint32_t src_clut[256];
    uint8_t  src_clut_addr;
    /* DST_LINE_START and DST_LINE_END, y [29:16] and x [13:0], and the
       line pattern counter, DST_LINE_PATCOUNT [4:0]. */
    uint32_t line_start;
    uint32_t line_end;
    uint8_t  line_patcount;
    /* The polygon stipple RAM's 32 rows and the row RE_STIPPLE_DATA goes
       to next (vid_ati_radeon_3d.c). */
    uint32_t stipple[32];
    uint8_t  stipple_addr;
    /* The fog table's 256 entries and the one FOG_TABLE_DATA goes to next
       (vid_ati_radeon_3d.c). */
    uint32_t fog_table[256];
    uint8_t  fog_table_addr;

    /* The 3D engine's state on gfx3d, as radeon_gfx3d_begin translated
       the registers at the draw packet (vid_ati_radeon_gfx3d.c). */
    struct {
        gfx3d_state_t         state;
        float                 pixel_center; /* SE_CNTL's PIX_CENTER: 0 Direct3D's, 0.5 OpenGL's */
        float                 w_scale;      /* 1/W's for the W buffer: SE_W0_RANGE under W0_NORMALIZE, else 1 */
        struct radeon_orders *orders;       /* the tiled textures' texel orders, a set a shape */
        int8_t                slot[3];      /* each texture unit's gfx3d texture; -1, R3D_SLOT_ONE: none */
        int8_t                bump_coord;   /* the slot the bump map's own coordinates take; -1: none */
        ati_stage_t           stage;        /* the textures outside video memory, copied in */
        int                   counting;     /* draws add to RB3D_ZPASS_DATA's count, from its write to a store */
    } r3d;

    /* The setup engine's vertex input: the arrays LOAD_VBPNTR loads,
       and the vertices of the draw at hand (vid_ati_radeon_3d.c). */
    struct {
        struct radeon_array {
            uint32_t addr;   /* vertex 0's */
            uint8_t  size;   /* dwords a vertex */
            uint8_t  stride; /* dwords from a vertex to the next */
        } array[12];
        uint8_t                      arrays;
        struct radeon_vertex_t      *vertex;
        struct radeon_clip_vertex_t *clip;                      /* a TCL draw's, in clip space */
        uint32_t                    *code;                      /* and their outcodes */
        uint32_t                     room;                      /* vertices each holds */
        float                        weight[RADEON_TCL_BLENDS]; /* the weights the last vertex that carried them gave */
        /* An MMIO draw's vertex dwords from SE_PORT_DATA0: those its
           SE_VF_CNTL wants, those written, and the room for them. */
        struct {
            uint32_t *dword;
            uint32_t  want;
            uint32_t  at;
            uint32_t  room;
        } port;
    } vtx;

    /* The TCL's memories, and where each data port goes next
       (vid_ati_radeon_tcl.c). */
    struct {
        float    vector[RADEON_TCL_VECTORS][4];
        float    scalar[RADEON_TCL_SCALARS];
        uint16_t vector_at; /* octword */
        uint8_t  vector_dword;
        uint8_t  vector_stride;
        uint16_t scalar_at;
        uint8_t  scalar_stride;
    } tcl;

    struct {
        ati_palette_t     palette;
        ati_cursor_regs_t cur;
        int               cur_en;      /* CRTC_CUR_EN, as CUR_LOCK last let it through */
        uint32_t          offset;      /* CRTC_OFFSET as written */
        uint32_t          taken;       /* the offset the display scans from */
        int               pending;     /* CRTC_GUI_TRIG_OFFSET: one written, not yet taken */
        int               lock;        /* CRTC_OFFSET_LOCK */
        int               vblank_save; /* CRTC_STATUS.CRTC_VBLANK_SAVE */
        uint32_t          frame;       /* CRTC_CRNT_FRAME */
        uint32_t          scan_vram;   /* where the display scans from in video memory */
        int               scan_shown;  /* and that it is in video memory */
        gfx3d_format_t    format;      /* the display's, its bits a pixel, its bytes a line */
        uint32_t          bits;
        uint32_t          pitch;
        int               tiled;    /* CRTC_TILE_EN */
        int               odd_band; /* CRTC_TILE_LINE's bit 3: a tiled start on an odd band */
        int               shown;    /* the extended display scans out: radeon_render draws its lines */
        uint32_t          left;     /* the border's left width and top height */
        uint32_t          top;
        int               crc_state;   /* the DAC CRC: idle, armed, running or holding */
        uint32_t          crc_sig[2];  /* DAC_CRC_SIG1 and DAC_CRC_SIG2 */
        pc_timer_t        vline_timer; /* CRTC_VLINE's line */
        pc_timer_t        take_timer;  /* the retrace's last line, where CRTC_VSTAT_MODE 0x takes the offset */
    } disp;                            /* vid_ati_radeon_display.c */

    ati_ov0_t    ov0;    /* vid_ati_radeon_ov0.c */
    ati_subpic_t subpic; /* the DVD subpicture beside it */
    struct {
        uint32_t regs[7];   /* OV0_GAMMA_SEL and OV0_GAMMA_0_F to _3C0_3FF it was built from */
        int      built;     /* 0: build it at the next use */
        int      linear;    /* it gives every channel back: none applies */
        uint32_t ramp[256]; /* each channel's 8-bit value through the gamma unit, in each byte */
    } ov0_gamma;            /* vid_ati_radeon_ov0.c */
    /* The overlay's buffers outside video memory, copied in through the
       memory controller once a frame, one after another: the engine
       addresses and sizes they came from and the vertical blank count
       they were copied at (vid_ati_radeon_ov0.c). */
    struct {
        gfx3d_memory_t memory;
        uint32_t       room;
        unsigned       n; /* 0: nothing copied */
        uint32_t       addr[RADEON_OV0_BUFFERS];
        uint32_t       bytes[RADEON_OV0_BUFFERS];
        uint32_t       seq;
    } ov0_stage;
    gfx3d_scanout_t *ov0_scanout; /* the overlay's lines composed on workers (vid_ati_radeon_ov0.c) */

    uint8_t  pci_slot;
    uint32_t io_mapped; /* the I/O BAR's base while it decodes; 0: none */
    uint32_t vram_size;
    uint32_t vram_mask;
    int      render_threads; /* the lane's software renderer's threads, the option's */
} radeon_t;

/* A ROM strap byte, which the chip reads from its ROM after reset; -1
   with no ROM (vid_ati_radeon.c). */
int radeon_rom_strap(const radeon_t *dev, uint32_t at);
/* Each frame-buffer aperture's size: half of BAR0. */
uint32_t radeon_aper_size(const radeon_t *dev);
/* The VGA window's pages from CRTC_EXT_CNTL and the selects (vid_ati_radeon.c). */
void radeon_vga_page(radeon_t *dev);

/* vid_ati_radeon_clock.c: the clock generator. Its registers in the
   register file (the CLOCK_CNTL window, TEST_DEBUG_MUX) and its PLL
   file. */
extern const ati_regs_table_t radeon_clock_regs;
extern const ati_regs_table_t radeon_clock_pll;
void                          radeon_clock_reset(radeon_t *dev);
/* The pixel clock the CRTC runs at; 0 for none it can give a rate for. */
double radeon_pixel_clock_hz(const radeon_t *dev);
/* Whether the pixel clock comes from the PPLL, which clocks VGA modes
   too then. */
int radeon_pixel_clock_ppll(const radeon_t *dev);
/* The CRTC's vertical sync: the PPLL update that waits for it. */
void radeon_clock_vsync(radeon_t *dev);
/* The engine clock, SCLK, and the memory clock, MCLK; 0 while their PLL
   is not set up. */
double radeon_engine_clock_hz(const radeon_t *dev);
double radeon_memory_clock_hz(const radeon_t *dev);

/* vid_ati_radeon_mc.c: the memory controller's registers, and the
   chip's memory address space as its engines reach it: video memory in
   MC_FB_LOCATION's window, the rest on the bus through the PCI GART. */
extern const ati_regs_table_t radeon_mc_regs;
void                          radeon_mc_read(radeon_t *dev, uint32_t addr, uint8_t *buf, uint32_t len);
void                          radeon_mc_write(radeon_t *dev, uint32_t addr, const uint8_t *buf, uint32_t len);
/* The video memory MEM_CNTL's channels reach, from the register's
   reset value. */
void radeon_mc_reset(radeon_t *dev);
/* The bytes video memory moves in a memory clock, as MEM_CNTL and
   MEM_SDRAM_MODE_REG set its bus up. */
double radeon_mc_bytes_per_clock(const radeon_t *dev);
/* The video memory offset of addr; 0 when it is outside MC_FB_LOCATION's
   window. */
int radeon_mc_vram(const radeon_t *dev, uint32_t addr, uint32_t *off);
/* Whether an access to len bytes from addr would wait: some of them go
   out on the bus while the chip may not master it. */
int radeon_mc_held(radeon_t *dev, uint32_t addr, uint32_t len);
/* A dword's bytes as an engine's swap field turns them: 1 swaps within
   each half, 2 end for end, 3 the halves. */
uint32_t radeon_mc_swap(uint32_t v, unsigned mode);
/* The swap of a mode as the xor that moves each byte of a dword: gfx3d's
   byte_xor of a buffer or texture the 3D engine swaps. */
uint32_t radeon_mc_swap_xor(unsigned mode);

/* vid_ati_radeon_gart.c: the PCI GART. A bus address the engines reach,
   as the GART passes it on: */
typedef enum radeon_gart_route_t {
    RADEON_GART_PASS,      /* untranslated, onto the bus */
    RADEON_GART_TRANSLATE, /* a page of system memory */
    RADEON_GART_DISCARD    /* outside its window, which it discards */
} radeon_gart_route_t;
extern const ati_regs_table_t radeon_gart_regs;
radeon_gart_route_t           radeon_gart_translate(radeon_t *dev, uint32_t addr, uint32_t *phys);
void                          radeon_gart_reset(radeon_t *dev);

/* vid_ati_radeon_dma.c: the GUI and video DMA channels. */
extern const ati_regs_table_t radeon_dma_regs;
void                          radeon_dma_reset(radeon_t *dev);

/* vid_ati_radeon_cp.c: the command processor, its scratch registers,
   and the RBBM's status of the engines it feeds. */
extern const ati_regs_table_t radeon_cp_regs;
void                          radeon_cp_init(radeon_t *dev);
void                          radeon_cp_reset(radeon_t *dev);
/* A micro engine build: what it uploads, and how it lays out the packets
   whose layout differs between builds. */
typedef struct radeon_ucode_build_t {
    const char *name;
    unsigned    words;         /* the entries it uploads from 0 */
    uint32_t    hash;          /* their ati_pm4_ucode_hash */
    unsigned    glyph_headers; /* the header dwords before each SMALLTEXT glyph's rows */
} radeon_ucode_build_t;
/* The build in the micro engine's RAM, or the layout of a build not known. */
const radeon_ucode_build_t *radeon_cp_ucode_build(radeon_t *dev);
/* A block whose state a held stream or the command FIFO waits on changed
   it, a WAIT_UNTIL condition or the engines' work: the FIFO's writes go
   on, then the stream, once nothing holds them. */
void radeon_cp_wait_check(radeon_t *dev);
/* The raster started a line: a stream held on the VLINE signal looks at
   it. */
void radeon_cp_line(radeon_t *dev);
/* The conditions of the WAIT_UNTIL value wait not met yet; vline is the
   VLINE signal as its waiter last saw it. */
uint32_t radeon_cp_wait_unmet(radeon_t *dev, uint32_t wait, int *vline);

/* vid_ati_radeon_fifo.c: the RBBM's command FIFO for the host's writes. */
void radeon_fifo_reset(radeon_t *dev);
/* The register file's queue: 1 when the FIFO holds the host's write. */
int radeon_fifo_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask);
/* The writes at the bottom go on, in order, until one stalls. */
void radeon_fifo_drain(radeon_t *dev);
/* The writes held. */
unsigned radeon_fifo_entries(const radeon_t *dev);
/* The WAIT_UNTIL at the bottom while its conditions hold it; 0: none. */
uint32_t radeon_fifo_wait(const radeon_t *dev);

/* vid_ati_radeon_engine.c: the engines' time: the 2D engine's blocks
   and the 3D pipeline's in RBBM_STATUS. */
#define RADEON_ENGINE_2D 0x00060000 /* E2_BUSY, RB2D_BUSY */
#define RADEON_ENGINE_3D 0x01f80000 /* RB3D_BUSY, SE_BUSY, RE_BUSY, TAM_BUSY, TDM_BUSY, PB_BUSY */
void radeon_engine_init(radeon_t *dev);
void radeon_engine_reset(radeon_t *dev);
/* An op of the blocks drawn: its fragments and bytes go on the line. */
void radeon_engine_draw(radeon_t *dev, uint32_t blocks, gfx3d_coverage_t work);
/* Whether the work given is not done yet. */
int radeon_engine_busy(radeon_t *dev);
/* RBBM_STATUS's busy bits and GUI_ACTIVE for the work not done yet. */
uint32_t radeon_engine_status(radeon_t *dev);
/* A stream waits for the work: radeon_cp_wait_check runs when it is
   done. */
void radeon_engine_wake(radeon_t *dev);

/* vid_ati_radeon_surface.c: how a colour or depth surface lies in
   video memory, and the host apertures' surfaces. */
typedef enum radeon_tiling_t {
    RADEON_TILE_LINEAR,
    RADEON_TILE_MACRO,       /* 256 bytes by 8 lines */
    RADEON_TILE_MICRO,       /* 16 bytes by 2 lines */
    RADEON_TILE_MACRO_MICRO, /* micro tiles in macro tiles of 128 bytes by 16 lines */
    RADEON_TILE_DEPTH32,     /* the 32-bit depth tiles: 16 x 16 pixels */
    RADEON_TILE_DEPTH16      /* the 16-bit depth tiles: 32 x 16 pixels */
} radeon_tiling_t;
/* A surface of pitch bytes a line from offset, of pixels bytes wide, as
   gfx3d addresses it. */
void                          radeon_tile_buffer(gfx3d_buffer_t *b, radeon_tiling_t tiling, uint32_t offset, uint32_t pitch, unsigned bytes);
extern const ati_regs_table_t radeon_surface_regs;
void                          radeon_surface_reset(radeon_t *dev);
/* The video memory offset a host access to BAR0 offset addr reaches
   before the surfaces; then the offset a surface translates it to. */
uint32_t radeon_aper_offset(const radeon_t *dev, uint32_t addr);
uint32_t radeon_surface_translate(const radeon_t *dev, uint32_t offset);
/* The byte lanes a host access to aperture offset addr flips: 0, 1 (a
   16-bit swap) or 3 (a 32-bit swap). */
uint32_t radeon_surface_swap(radeon_t *dev, uint32_t addr);
/* A host access to aperture offset addr, or to the VGA window, raises
   its SURFACE_ACCESS_FLAGS. */
void radeon_surface_access(radeon_t *dev, uint32_t addr, int write);
void radeon_surface_vga_access(radeon_t *dev, int write);

/* vid_ati_radeon_2d.c: the 2D engine's R100 parts, its registers, the
   CP's 2D packets, and the lane the engines draw video memory through.
   Before the CPU reads or writes video memory, and after it wrote it,
   radeon_2d_access and radeon_2d_written; before it only reads it,
   radeon_2d_read_access. */
extern const ati_regs_table_t radeon_2d_regs;
int                           radeon_2d_init(radeon_t *dev); /* 0: no backend */
void                          radeon_2d_close(radeon_t *dev);
void                          radeon_2d_reset(radeon_t *dev);
void                          radeon_2d_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count);
void                          radeon_2d_access(radeon_t *dev, uint32_t off, uint32_t size);
void                          radeon_2d_read_access(radeon_t *dev, uint32_t off, uint32_t size);
void                          radeon_2d_written(radeon_t *dev, uint32_t off, uint32_t size);
/* All the lane holds back lands in video memory. */
void radeon_2d_synchronize(radeon_t *dev);

/* vid_ati_radeon_mpeg.c: the MPEG-2 macroblock engine's registers and
   packet 31h (vid_ati_mpeg.c). */
extern const ati_regs_table_t radeon_mpeg_regs;
int                           radeon_mpeg_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count);
void                          radeon_mpeg_reset(radeon_t *dev);

/* vid_ati_radeon_3d.c: the 3D engine's registers and the CP's 3D
   packets, drawn through the 2D engine's lane (vid_ati_radeon_gfx3d.c);
   radeon_3d_packet3 returns 0 for a packet that is not the 3D engine's. */
extern const ati_regs_table_t radeon_3d_regs;
int                           radeon_3d_packet3(radeon_t *dev, uint32_t hdr, const uint32_t *pl, uint32_t count);
void                          radeon_3d_close(radeon_t *dev); /* after radeon_2d_close */

/* vid_ati_radeon_tcl.c: the TCL unit's registers, 2200h to 2284h, with
   the ports to its memories. */
extern const ati_regs_table_t radeon_tcl_regs;

/* vid_ati_radeon_display.c: the primary display. radeon_recalctimings
   is the svga core's hook. */
extern const ati_regs_table_t radeon_display_regs;
void                          radeon_display_init(radeon_t *dev);
void                          radeon_display_reset(radeon_t *dev);
void                          radeon_recalctimings(svga_t *svga);
/* The VGA DAC wrote a palette entry. */
void radeon_display_palette_touched(radeon_t *dev);
/* The PCI power state written: the DAC powers down outside D0. */
void radeon_display_power(radeon_t *dev);
/* VGA CRTC register crt written: its mirror bits in the extended CRTC,
   the start address it may have moved. */
void radeon_display_vga_crtc(radeon_t *dev, uint8_t crt);
/* Whether the VGA DAC ports 3C7h to 3C9h reach the palette. */
int radeon_display_vga_dac(const radeon_t *dev);
/* A CRTC_OFFSET written and not yet taken: WAIT_UNTIL's pending flip. */
int radeon_display_flip_pending(const radeon_t *dev);
/* CRTC_GUI_TRIG_VLINE's signal on the raster's line: WAIT_UNTIL's VLINE. */
int radeon_display_vline(const radeon_t *dev);
/* The frame the display shows on the line being drawn, as the overlay's
   graphics key compares it: its pixels in k->frame, k->frame_dx and
   frame_dy, and how the DAC widens its channels. 0 while the display
   shows nothing, which hides the overlay with it. */
int radeon_display_key_frame(const radeon_t *dev, gfx3d_overlay_keys_t *k, gfx3d_widen_t *widen);
/* What the display shows changed outside its registers: every line is
   drawn again. */
void radeon_display_redraw(radeon_t *dev);

/* vid_ati_radeon_ov0.c: the OV0 video overlay, on the block the Rage 128
   shares (vid_ati_ov0.c), with its colour transform, keys and merge.
   radeon_ov0_draw is the svga core's overlay hook; it queues lines on
   gfx3d_scanout workers, which radeon_ov0_finish waits for. */
extern const ati_regs_table_t radeon_ov0_regs;
void                          radeon_ov0_init(radeon_t *dev);
void                          radeon_ov0_reset(radeon_t *dev);
void                          radeon_ov0_finish(radeon_t *dev);
void                          radeon_ov0_close(radeon_t *dev);
void                          radeon_ov0_vblank(radeon_t *dev);
void                          radeon_ov0_draw(svga_t *svga, int displine);
/* The display's frame f onto line, the line being drawn, as
   DISP_MERGE_CNTL merges it with the overlay. */
void radeon_ov0_compose_frame(const radeon_t *dev, const gfx3d_memory_t *vram, const gfx3d_frame_t *f, uint32_t *line);

/* vid_ati_radeon_gpio.c: the GPIO pads, an I2C bus on each pin pair,
   the monitor's EDID on the pair at monitor_pad. */
extern const ati_regs_table_t radeon_gpio_regs;
void                          radeon_gpio_init(radeon_t *dev, uint32_t monitor_pad);
void                          radeon_gpio_reset(radeon_t *dev);
void                          radeon_gpio_close(radeon_t *dev);

/* vid_ati_radeon_i2c.c: the multimedia I2C master's registers, on a bus
   of its own. */
extern const ati_regs_table_t radeon_i2c_regs;
void                          radeon_i2c_init(radeon_t *dev);
void                          radeon_i2c_reset(radeon_t *dev);
void                          radeon_i2c_close(radeon_t *dev);

/* vid_ati_radeon_irq.c: GEN_INT_CNTL and GEN_INT_STATUS, and INTA. */
extern const ati_regs_table_t radeon_irq_regs;
void                          radeon_irq_reset(radeon_t *dev);
/* Latch events in GEN_INT_STATUS. */
void radeon_irq_raise(radeon_t *dev, uint32_t events);

#endif /*VIDEO_ATI_RADEON_H*/
