/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 register offsets and fields.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_REGS_H
#define VIDEO_NV_REGS_H

#define NV15_SURFACE_FLIP_MASK                 0x77777700u
#define NV4_APERTURE_SIZE                      0x1000000u
#define NV4_PRAMIN_BASE                        0x700000u
#define NV4_PRAMIN_SIZE                        0x100000u
#define NV4_PBUS_PCI_MIRROR                    0x1800u
#define NV4_PCI_ROM_SHADOW                     0x50u
#define NV4_PCI_VGA_ENABLE                     0x54u
#define NV4_PBUS_POST_BASE                     0x1080u
#define NV4_PBUS_POST_COUNT                    32u
#define NV3_PBUS_INTR                          0x1100u
#define NV3_PBUS_INTR_ENABLE                   0x1140u
#define NV4_PFIFO_ENABLE                       0x100u
#define NV4_PFIFO_CACHE_ERROR                  1u
#define NV4_PFIFO_DMA_ERROR                    0x1000u
#define NV4_PFIFO_DMA_PTE                      0x10000u
#define NV4_PFIFO_DMA_CTL_VALID                0x80000000u
#define NV4_PFIFO_CACHE_ENTRIES                128u
#define NV4_PFIFO_CACHE_BASE                   0x3800u
#define NV4_PFIFO_CACHE_END                    0x4000u
#define NV4_PFIFO_USER_BASE                    0x800000u /* the channels' FIFO user areas */
#define NV4_PFIFO_USER_END                     0x9fffffu
#define NV4_PGRAPH_ENABLE                      0x1000u
#define NV4_PGRAPH_NOTIFY                      1u
#define NV4_PGRAPH_MISSING_HW                  0x10u /* a method of hardware the chip no longer has */
#define NV10_PGRAPH_ERROR                      0x100000u
#define NV10_PGRAPH_TLB_PRESENT_VTX            0x400u /* a vertex DMA object neither paged nor linear (envytools' MthdDmaVtx) */
#define NV4_PGRAPH_CONTEXT_SWITCH              0x1000u
#define NV4_PGRAPH_BUFFER_NOTIFY               0x10000u
#define NV4_PGRAPH_NOTIFICATION                1u
#define NV4_PGRAPH_DATA_ERROR                  0x2u  /* NSOURCE: a method's value, or the class of the object it binds, is wrong */
#define NV4_PGRAPH_PROTECTION_ERROR            0x4u  /* NSOURCE: a surface DMA object PGRAPH cannot use */
#define NV4_PGRAPH_LIMIT_COLOR                 0x10u /* NSOURCE: a 2D draw reached past its colour surface's limit */
#define NV4_PGRAPH_ILLEGAL_METHOD              0x40u
#define NV4_PGRAPH_DMA_R_PROTECTION            0x80u   /* NSOURCE: a DMA read past its object (rnndb, nouveau) */
#define NV4_PGRAPH_DMA_W_PROTECTION            0x100u  /* NSOURCE: a DMA write past its object */
#define NV4_PGRAPH_FORMAT_EXCEPTION            0x200u  /* NSOURCE: a vertex finished without a 3D colour format */
#define NV4_PGRAPH_PATCH_EXCEPTION             0x400u  /* NSOURCE: a 2D object drew without PATCH_VALID (TNT family) */
#define NV4_PGRAPH_STATE_INVALID               0x800u  /* NSOURCE: a method arrived without the state it needs */
#define NV4_PGRAPH_DOUBLE_NOTIFY               0x1000u /* NSOURCE: a NOTIFY while one is armed */
#define NV4_PGRAPH_NOTIFY_IN_USE               0x2000u /* NSOURCE: a DMA_NOTIFY while a Celsius warning is armed */
#define NV4_PGRAPH_METHOD_CNT                  0x4000u /* NSOURCE: a vertex ended incomplete after an invalid one */
#define NV4_PGRAPH_STATE_IN_USE                0x0800u /* NSTATUS of a DOUBLE_NOTIFY or NOTIFY_IN_USE */
#define NV4_PGRAPH_INVALID_STATE               0x1000u /* NSTATUS of a STATE_INVALID */
#define NV4_PGRAPH_BAD_ARGUMENT                0x2000u /* NSTATUS of a DATA_ERROR */
#define NV4_PGRAPH_PROTECTION_FAULT            0x4000u /* NSTATUS of an ILLEGAL_MTHD or a LIMIT_COLOR */
#define NV4_NOTIFY_PROTECTION_FAULT            0x4000u
#define NV4_NOTIFY_ARMED                       0x00010000u
#define NV4_NOTIFY_AWAKEN                      0x00100000u
#define NV10_NOTIFY_WARNING_ARMED              0x01000000u /* Celsius WARNING 1 or 2 */
#define NV10_NOTIFY_WARNING_AWAKEN             0x02000000u /* Celsius WARNING 2 */
#define NV10_NOTIFY_WARNING                    0x70000000u /* the first Celsius warning's code */
#define NV10_NOTIFY_WARNING_SHIFT              28
#define NV10_PGRAPH_BUSY                       1u
#define NV5_PGRAPH_DEBUG_3_CTX_METHODS         (1u << 29)
#define NV5_PGRAPH_DEBUG_3_OP_METHODS          (1u << 30)
#define NV5_PGRAPH_DEBUG_3_IGNORE_PATCHVALID   (1u << 31) /* no PATCH_EXCEPTION; the TNT cannot store the bit */
#define NV5_PGRAPH_DEBUG_3_SURF3D_CLIP_METHODS (1u << 25) /* 53h's 2F8h and 2FCh on NV5; the NV10 family always */
#define NV10_PGRAPH_DEBUG_3_PM_TRIGGER         (1u << 15)
#define NV4_PGRAPH_DEBUG_1_PATCH_RESET         (1u << 8)  /* PATCH 0 clears the cached word A's PATCH_VALID */
#define NV4_PGRAPH_DEBUG_1_VOLATILE_RESET      1u         /* the last object switch did a volatile reset */
#define NV4_PGRAPH_DEBUG_2_VOLATILE_RESET      (1u << 28) /* object switches do volatile resets (TNT family) */
#define NV10_PGRAPH_DEBUG_3_VOLATILE_RESET     (1u << 19) /* the same on the NV10 family */
#define NV4_PGRAPH_CTX_SWITCH_A_VOLATILE_RESET (1u << 31) /* a CTX_SWITCH_A write asks for a volatile reset */
#define NV4_PGRAPH_PATCH_VALID                 (1u << 24)
#define NV10_PGRAPH_DEBUG_3_ALT_CLASSES        (1u << 16) /* 85h, 82h, 67h, 87h, 79h for 56h, 62h, 63h, 89h, 7Bh */
#define NV4_PGRAPH_DEBUG_3_DMA_CHECK           (1u << 23) /* a bind of an object of the wrong class raises DATA_ERROR */
#define NV4_PGRAPH_DEBUG_3_DATA_CHECK          (1u << 20) /* a method's bad value raises DATA_ERROR */
#define NV4_PGRAPH_DEBUG_3_FORCE_FAIL          (1u << 21) /* with DATA_CHECK, every method but the bind raises DATA_ERROR */
#define NV4_PGRAPH_DEBUG_3_FORMAT_CHECK        (1u << 22) /* a vertex without a 3D colour format raises FORMAT_EXCEPTION */
#define NV4_PGRAPH_DEBUG_3_VERTEX_SLOT         (1u << 5)  /* a 54h or 55h vertex's second half goes to the vertex VALID names */
#define NV4_PGRAPH_DEBUG_3_STATE_CHECK         (1u << 28) /* a method missing its state raises STATE_INVALID (TNT family) */
#define NV10_PGRAPH_DEBUG_3_STATE_CHECK        (1u << 24) /* the same on the NV10 family */
#define NV10_PGRAPH_DEBUG_3_STATE3D_CHECK      (1u << 27) /* 3D methods need STATE3D's ownership */
#define NV10_PGRAPH_DEBUG_3_STATE3D_INSTANCE   (1u << 13) /* the instance decides, not the class's flag */
#define NV15_PGRAPH_DEBUG_3_STATE3D_CHANNEL    (1u << 9)  /* CV and the channel decide */
#define NV10_PGRAPH_STATE3D_INTR               0x2000u    /* INTR: a 3D method of an object not owning STATE3D */
#define NV10_PGRAPH_FIFO_STAGE_VALID           (1u << 26)
#define NV4_PTIMER_ENABLE                      0x10000u
#define NV4_PTIMER_IRQ                         0x100000u
#define NV4_PCRTC_ENABLE                       0x01000000u
#define NV4_CR1C_RAMIN_WINDOW                  0x80u /* CR1C: the A0000h window's writes go to instance memory */
#define NV4_PTIMER_LOW_MASK                    ((1u << 27) - 1)
#define NV4_PTIMER_MASK                        ((1ULL << 56) - 1)
#define NV10_PFB_REFCTRL                       0x100210u
#define NV10_PFB_AUTO_REFRESH                  0x80000000u
#define NV10_PFB_PRAMIN_WR_PROT                0x100214u
#define NV10_PFB_WR_PROT_ENABLE                0x1u
#define NV10_PFB_WR_PROT_MASK                  0xf0u /* the protected 64 KiB blocks at the top of VRAM, less one */
#define NV10_PFB_TILE_BASE                     0x100240u
#define NV4_PFB_SCRAMBLE                       0x100400u /* eight write-only words, NV4 and NV5 */
#define NV10_PGRAPH_TILE_BASE                  0xb00u
#define NV4_PGRAPH_SAVED_BASE                  0x534u
#define NV4_GRAPH_SAVED_WORDS                  ((0x10a4u - NV4_PGRAPH_SAVED_BASE) / 4) /* up to the DMA translation unit B */
#define NV10_PGRAPH_CELSIUS_DMA                0xf4cu
#define NV10_PGRAPH_PIPE_ADDRESS               0xf50u
#define NV10_PGRAPH_PIPE_DATA                  0xf54u
#define NV10_TILE_COUNT                        8u
#define NV10_TILE_ENABLE                       0x80000000u
#define NV10_TILE_ADDRESS                      0x07ffc000u
#define NV10_TILE_BLOCK_SHIFT                  8u
#define NV10_TILE_BLOCK                        (1u << NV10_TILE_BLOCK_SHIFT)
#define NV10_TILE_DDR_SWAP                     0x10u /* the 16-byte halves of each 32-byte unit change places */
#define NV10_PCI_AGP_CAP                       0x44u
#define NV10_PCI_AGP_COMMAND                   0x4cu
#define NV10_PCI_PM_CAP                        0x60u
#define NV10_PCI_PM_CONTROL                    0x64u
#define NV3_PRAMDAC_VIDEO_INTR                 0x680100u
#define NV3_PRAMDAC_NVPLL_COEFF                0x680500u /* NVPLL, MPLL, VPLL, then PLL_COEFF_SELECT */
#define NV3_PRAMDAC_PLL_END                    0x680510u
#define NV4_PRAMDAC_PLL_LOCK                   0x680514u /* lock bits, as nv_chip_t pll_locked */
#define NV3_PEXTDEV_BOOT_0                     0x101000u /* the boot straps */
#define NV4_PEXTDEV_STRAP_OVERRIDE             0x80000000u
#define NV3_PEXTDEV_STRAP_CRYSTAL              0x40u /* the PLLs' crystal: 14.318 MHz, clear 13.5 MHz */
#define NV3_PRAMDAC_VIDEO_INTR_ENABLE          0x680140u
#define NV10_PRAMDAC_GENERAL                   0x680600u
#define NV4_PRAMDAC_TEST_CONTROL               0x680608u
#define NV4_PRAMDAC_DAC_POWER_DOWN             0x00010000u
#define NV10_PRAMDAC_PALETTE                   0x00000010u
#define NV10_PRAMDAC_RGB565                    0x00001000u
#define NV10_PRAMDAC_DAC_8BIT                  0x00100000u
#define NV10_PRAMDAC_FP_TG_CONTROL             0x680848u
#define NV10_PRAMDAC_FP_TG_CONTROL_MASK        0x31100333u
#define NV10_PRAMDAC_FP_DEBUG_0                0x680880u
#define NV10_PRAMDAC_FP_DEBUG_0_MASK           0x11101191u
#define NV10_CURSOR_OFFSET                     0x60080cu
#define NV10_CURSOR_CONFIG                     0x600810u
#define NV10_CURSOR_POSITION                   0x680300u
#define NV10_CURSYNC                           0x680404u /* bit 25: cursor updates in vertical retrace */
#define NV10_CURSOR_ENABLE                     1u
#define NV10_CURSOR_DOUBLE_SCAN                (1u << 4)
#define NV10_CURSOR_VRAM                       (1u << 8)
#define NV10_CURSOR_BPP32                      (1u << 12)
#define NV10_CURSOR_WIDTH_64                   (1u << 16)
#define NV10_CURSOR_HEIGHT_64                  (4u << 24)

#define NV4_PVIDEO_STEP_SIZE                   0x680200u /* the first of NV4's overlay registers */
#define NV4_PVIDEO_CONTROL_Y                   0x680204u
#define NV4_PVIDEO_CONTROL_X                   0x680208u
#define NV4_PVIDEO_BUFF0_START_ADDRESS         0x68020cu
#define NV4_PVIDEO_BUFF0_PITCH_LENGTH          0x680214u
#define NV4_PVIDEO_BUFF0_OFFSET                0x68021cu
#define NV4_PVIDEO_OE_STATE                    0x680224u
#define NV4_PVIDEO_SU_STATE                    0x680228u
#define NV4_PVIDEO_WINDOW_START                0x680230u
#define NV4_PVIDEO_WINDOW_SIZE                 0x680234u
#define NV4_PVIDEO_KEY                         0x680240u
#define NV4_PVIDEO_OVERLAY                     0x680244u
#define NV4_PVIDEO_OVERLAY_ON                  1u
#define NV4_PVIDEO_OVERLAY_KEY                 0x10u
#define NV4_PVIDEO_OVERLAY_YUYV                0x100u
#define NV4_PVIDEO_RED_CSC_OFFSET              0x680280u
#define NV4_PVIDEO_GREEN_CSC_OFFSET            0x680284u
#define NV4_PVIDEO_BLUE_CSC_OFFSET             0x680288u
#define NV4_PVIDEO_CSC_ADJUST                  0x68028cu /* the last */
#define NV10_PVIDEO_ENABLE                     0x10000000u
#define NV10_PVIDEO_IRQ                        0x10000u
#define NV10_PVIDEO_INTR                       0x8100u
#define NV10_PVIDEO_INTR_ENABLE                0x8140u
#define NV10_PVIDEO_BUFFER                     0x8700u
#define NV10_PVIDEO_STOP                       0x8704u
#define NV10_PVIDEO_BASE                       0x8900u
#define NV10_PVIDEO_COLOR_KEY                  0x8b00u
#define NV10_PVIDEO_BUFFER_MASK                0x11u
#define NV10_PVIDEO_FORMAT_PLANAR              1u
#define NV10_PVIDEO_FORMAT_YUYV                0x10000u
#define NV10_PVIDEO_FORMAT_KEY                 0x100000u
#define NV10_PVIDEO_FORMAT_BT709               0x1000000u

/* PMC registers, BAR0 offsets */
#define NV3_PMC_BOOT_0      0x0u
#define NV3_PMC_INTR        0x100u
#define NV3_PMC_INTR_ENABLE 0x140u
#define NV3_PMC_INTR_LINE   0x160u
#define NV3_PMC_ENABLE      0x200u

/* PTIMER registers, BAR0 offsets */
#define NV3_PTIMER_INTR        0x9100u
#define NV3_PTIMER_INTR_ENABLE 0x9140u
#define NV3_PTIMER_CLOCK_DIV   0x9200u
#define NV3_PTIMER_CLOCK_MUL   0x9210u
#define NV3_PTIMER_TIME_LOW    0x9400u
#define NV3_PTIMER_TIME_HIGH   0x9410u
#define NV3_PTIMER_ALARM       0x9420u

/* PFB registers, BAR0 offsets */
#define NV3_PFB_BOOT_0   0x100000u
#define NV3_PFB_CONFIG_0 0x100200u
#define NV3_PFB_CONFIG_1 0x100204u
#define NV10_PFB_CSTATUS 0x10020cu /* the VRAM size in bytes */

/* PCRTC registers, BAR0 offsets */
#define NV4_PCRTC_INTR            0x600100u
#define NV4_PCRTC_INTR_ENABLE     0x600140u
#define NV4_PCRTC_START           0x600800u
#define NV4_PCRTC_CONFIG          0x600804u
#define NV4_PCRTC_RASTER          0x600808u
#define NV10_PCRTC_GPIO           0x600818u
#define NV4_PCRTC_RASTER_POSITION 0x600868u /* nouveau: 15:0 the line, 31:16 the horizontal position */

/* PFIFO registers, BAR0 offsets */
#define NV4_PFIFO_DELAY               0x2040u
#define NV4_PFIFO_DMA_TIMESLICE       0x2044u
#define NV4_PFIFO_PIO_TIMESLICE       0x2048u
#define NV4_PFIFO_TIMESLICE           0x204cu
#define NV4_PFIFO_DEBUG_0             0x2080u
#define NV4_PFIFO_INTR                0x2100u
#define NV4_PFIFO_INTR_ENABLE         0x2140u
#define NV4_PFIFO_RAMHT               0x2210u
#define NV4_PFIFO_RAMFC               0x2214u
#define NV4_PFIFO_RAMRO               0x2218u
#define NV4_PFIFO_RUNOUT_STATUS       0x2400u
#define NV4_PFIFO_RUNOUT_PUT          0x2410u
#define NV4_PFIFO_RUNOUT_GET          0x2420u
#define NV4_PFIFO_CACHES              0x2500u
#define NV4_PFIFO_CHANNEL_MODE        0x2504u
#define NV4_PFIFO_CHANNEL_DMA_PENDING 0x2508u
#define NV4_PFIFO_CACHE0_PUSH0        0x3000u
#define NV4_PFIFO_CACHE0_PUSH1        0x3004u
#define NV4_PFIFO_CACHE0_PUT          0x3010u
#define NV4_PFIFO_CACHE0_STATUS       0x3014u
#define NV4_PFIFO_CACHE0_PULL0        0x3050u
#define NV4_PFIFO_CACHE0_PULL1        0x3054u
#define NV4_PFIFO_CACHE0_HASH         0x3058u
#define NV4_PFIFO_CACHE0_GET          0x3070u
#define NV4_PFIFO_CACHE0_ENGINE       0x3080u
#define NV4_PFIFO_CACHE0_METHOD       0x3100u
#define NV4_PFIFO_CACHE0_DATA         0x3104u
#define NV4_PFIFO_CACHE1_PUSH0        0x3200u
#define NV4_PFIFO_CACHE1_PUSH1        0x3204u
#define NV4_PFIFO_CACHE1_PUT          0x3210u
#define NV4_PFIFO_CACHE1_STATUS       0x3214u
#define NV4_PFIFO_CACHE1_STATUS1      0x3218u /* bit 0: the channel ran out (nv4ref.h) */
#define NV4_PFIFO_CACHE1_DMA_PUSH     0x3220u
#define NV4_PFIFO_CACHE1_DMA_FETCH    0x3224u
#define NV4_PFIFO_CACHE1_DMA_STATE    0x3228u
#define NV4_PFIFO_CACHE1_DMA_INSTANCE 0x322cu
#define NV4_PFIFO_CACHE1_DMA_CTL      0x3230u
#define NV4_PFIFO_CACHE1_DMA_LIMIT    0x3234u
#define NV4_PFIFO_CACHE1_DMA_TLB_PTE  0x323cu
#define NV4_PFIFO_CACHE1_DMA_PUT      0x3240u
#define NV4_PFIFO_CACHE1_DMA_GET      0x3244u
#define NV10_PFIFO_CACHE1_REF         0x3248u
#define NV4_PFIFO_CACHE1_PULL0        0x3250u
#define NV4_PFIFO_CACHE1_PULL1        0x3254u
#define NV4_PFIFO_CACHE1_HASH         0x3258u
#define NV4_PFIFO_CACHE1_GET          0x3270u
#define NV4_PFIFO_CACHE1_ENGINE       0x3280u

/* FIFO user registers, from each subchannel's window in a channel's page */
#define NV4_PFIFO_USER_FREE    0x10u
#define NV4_PFIFO_USER_DMA_PUT 0x40u
#define NV4_PFIFO_USER_DMA_GET 0x44u
#define NV10_PFIFO_USER_REF    0x48u

/* Pushbuffer commands, under their masks */
#define NV4_PFIFO_CMD_JUMP            0x20000000u
#define NV10_PFIFO_CMD_NON_INCREASING 0x40000000u

/* PGRAPH registers, from 400000h. vid_nv3.h names those NV3 has at the same place (NV3_DEBUG_0, NV3_INTR, ...). */
#define NV10_PGRAPH_DEBUG_4           0x090u
#define NV4_PGRAPH_NSTATUS            0x104u
#define NV4_PGRAPH_NSOURCE            0x108u
#define NV4_PGRAPH_CTX_CACHE_END      0x200u /* the end of the CTX_CACHE arrays */
#define NV4_PGRAPH_STATUS             0x700u
#define NV4_PGRAPH_TRAPPED_ADDR       0x704u
#define NV4_PGRAPH_TRAPPED_DATA       0x708u
#define NV10_PGRAPH_TRAPPED_DATA_HIGH 0x70cu /* the NV10 family: FFINTFC_ST2_DH at the method */
#define NV15_PGRAPH_FLIP_INCREMENT    0x71cu /* advances the flip read indices; no public name */
#define NV4_PGRAPH_FIFO_ACCESS        0x720u
#define NV10_PGRAPH_FFINTFC_ST2       0x764u /* the staged method */
#define NV10_PGRAPH_FFINTFC_ST2_DL    0x768u /* its data */
#define NV10_PGRAPH_FFINTFC_ST2_DH    0x76cu /* its high data word */
#define NV10_PGRAPH_STATE3D           0x77cu /* the owner of the Celsius state */

/* Methods of every object, and those PFIFO takes itself */
#define NV10_SUBCHAN_REF_CNT           0x50u  /* PFIFO sets the channel's REF */
#define NV4_PFIFO_METHODS_END          0x100u /* methods below it are PFIFO's: the bind at 0 and REF_CNT */
#define NV4_GRAPH_NOP                  0x100u
#define NV3_GRAPH_NOTIFY               0x104u
#define NV10_GRAPH_WAIT_FOR_IDLE       0x108u
#define NV15_GRAPH_FLIP_SET_READ       0x120u /* the first of the flip methods */
#define NV15_GRAPH_FLIP_SET_WRITE      0x124u
#define NV15_GRAPH_FLIP_MAX            0x128u
#define NV15_GRAPH_FLIP_INCR_WRITE     0x12cu
#define NV15_GRAPH_FLIP_WAIT           0x130u /* the last of those a class's flip_base takes */
#define NV15_GRAPH_FLIP_CRTC_INCR_READ 0x134u
#define NV4_GRAPH_CONTEXTS             0x180u /* 180h-1FCh bind objects by handle; PFIFO looks them up in RAMHT */
#define NV4_GRAPH_CONTEXTS_END         0x200u
#define NV4_GRAPH_DMA_NOTIFY           0x180u
#define NV4_GRAPH_DMA_A                0x184u
#define NV4_GRAPH_DMA_B                0x188u

/* Celsius methods that read vertex arrays or carry inline vertices */
#define NV10_3D_VTXBUF_ELEMENT_U16     0xe00u
#define NV10_3D_VTXBUF_ELEMENT_U16_END 0x1000u
#define NV10_3D_VTXBUF_ELEMENT_U32     0x1100u
#define NV10_3D_VTXBUF_ELEMENT_U32_END 0x1200u
#define NV10_3D_VTXBUF_BATCH           0x1400u
#define NV10_3D_VTXBUF_BATCH_END       0x1600u
#define NV10_3D_VTXBUF_DATA            0x1800u /* inline vertex words, to the end of the subchannel */

/* PGRAPH's XY registers beyond NV3's (vid_nv3.h's NV3_VTX_X to NV3_MISC24_1): MISC24_2 and MISC32_1 to _3
   (envytools' pgraph_state.cc). The clips' vertex is the chip's graph_clip_vertex, their rectangles NV3_UCLIP_* and
   NV3_OCLIP_*. */
#define NV4_PGRAPH_MISC24_2   0x574u
#define NV4_PGRAPH_MISC32_1   0x57cu /* to 584h: MISC32_1 to _3 */
#define NV4_PGRAPH_MISC32_END 0x588u

/* PGRAPH's context object and surface registers, from 400000h. */
#define NV4_PGRAPH_BITMAP_MONO_COLOR0   0x600u
#define NV4_PGRAPH_ROP                  0x604u
#define NV4_PGRAPH_BETA1                0x608u
#define NV4_PGRAPH_BETA4                0x60cu
#define NV4_PGRAPH_SURF_OFFSET          0x640u /* six */
#define NV4_PGRAPH_SURF_BASE            0x658u /* six */
#define NV4_PGRAPH_SURF_PITCH           0x670u /* five */
#define NV4_PGRAPH_SURF_LIMIT           0x684u /* six */
#define NV4_PGRAPH_SURF_SWIZZLE0        0x69cu
#define NV4_PGRAPH_SURF_SWIZZLE1        0x6a0u
#define NV4_PGRAPH_SURF_FORMAT          0x724u
#define NV4_PGRAPH_PATTERN_MONO_COLOR0  0x800u
#define NV4_PGRAPH_PATTERN_MONO_COLOR1  0x804u
#define NV4_PGRAPH_PATTERN_MONO_BITMAP0 0x808u
#define NV4_PGRAPH_PATTERN_MONO_BITMAP1 0x80cu
#define NV4_PGRAPH_PATTERN_CONFIG       0x810u
#define NV4_PGRAPH_CHROMA               0x814u
#define NV4_PGRAPH_CTX_FORMAT           0x830u
#define NV4_PGRAPH_D3D_VTX_U            0xd00u /* the TNT family's vertex RAM U, V and RHW, 16 each */
#define NV4_PGRAPH_D3D_VTX_END          0xdc0u
#define NV4_PGRAPH_PATTERN_COLOR        0x900u /* 64 */
#define NV4_PGRAPH_PATTERN_COLOR_END    0xa00u

/* PGRAPH's M2MF DMA registers, offsets in PGRAPH: what class 39h's methods, GDI's fonts, the indexed images'
   palettes and the scaled images' sources load. DMA_PITCH, DVD_FORMAT and SIFM_MODE follow each other from the
   chip's graph_dma_pitch. */
#define NV4_PGRAPH_DMA_START_0 0x1000u /* input offset */
#define NV4_PGRAPH_DMA_START_1 0x1004u /* output offset */
#define NV4_PGRAPH_DMA_LENGTH  0x1008u /* line length */
#define NV4_PGRAPH_DMA_MISC    0x100cu /* line count, input and output formats */

/* SURFACE_FORMAT color codes (envytools' NV4_PGRAPH_SURF_FORMAT), named after the surface formats that set them */
#define NV4_PGRAPH_SURF_FORMAT_Y8                    1u
#define NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_Z1R5G5B5     2u
#define NV4_PGRAPH_SURF_FORMAT_X1R5G5B5_X1R5G5B5     3u
#define NV4_PGRAPH_SURF_FORMAT_R5G6B5                5u
#define NV4_PGRAPH_SURF_FORMAT_Y16                   6u
#define NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_Z8R8G8B8     7u
#define NV4_PGRAPH_SURF_FORMAT_X1A7R8G8B8_Z1A7R8G8B8 9u
#define NV4_PGRAPH_SURF_FORMAT_X1A7R8G8B8_X1A7R8G8B8 0xau
#define NV4_PGRAPH_SURF_FORMAT_X8R8G8B8_X8R8G8B8     0xbu
#define NV4_PGRAPH_SURF_FORMAT_A8R8G8B8              0xcu
#define NV4_PGRAPH_SURF_FORMAT_Y32                   0xdu

#endif
