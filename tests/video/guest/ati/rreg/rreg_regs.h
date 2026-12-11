/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's register names: the MMIO offsets the core and more than
 *          one block use, as the M6 Register Reference Guide and Linux's
 *          radeon_reg.h and r100d.h name them. A register only one block
 *          uses is defined in that block's file.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef RREG_REGS_H
#define RREG_REGS_H

/* bus, configuration and memory controller */
#define MM_INDEX         0x0000
#define MM_DATA          0x0004
#define CLOCK_CNTL_INDEX 0x0008 /* [5:0] PLL index, 7 PLL_WR_EN */
#define CLOCK_CNTL_DATA  0x000c
#define BIOS_0_SCRATCH   0x0010
#define BIOS_7_SCRATCH   0x002c /* rreg's case marker */
#define GEN_INT_CNTL     0x0040
#define GEN_INT_STATUS   0x0044
#define CONFIG_CNTL      0x00e0
#define CONFIG_MEMSIZE   0x00f8
#define RBBM_SOFT_RESET  0x00f0
#define HOST_PATH_CNTL   0x0130
#define MEM_CNTL         0x0140
#define MC_FB_LOCATION   0x0148
#define MC_AGP_LOCATION  0x014c
#define AGP_BASE         0x0170
#define SURFACE_CNTL     0x0b00
#define CONFIG_MIRROR    0x0f00 /* PCI configuration space, read only */

/* RBBM_SOFT_RESET bits (Linux r100d.h) */
#define SOFT_RESET_CP  0x00000001
#define SOFT_RESET_HI  0x00000002
#define SOFT_RESET_SE  0x00000004
#define SOFT_RESET_RE  0x00000008
#define SOFT_RESET_PP  0x00000010
#define SOFT_RESET_E2  0x00000020
#define SOFT_RESET_RB  0x00000040
#define SOFT_RESET_HDP 0x00000080

/* command processor */
#define CP_RB_BASE           0x0700
#define CP_RB_CNTL           0x0704
#define CP_RB_RPTR_ADDR      0x070c
#define CP_RB_RPTR           0x0710
#define CP_RB_WPTR           0x0714
#define CP_RB_WPTR_DELAY     0x0718
#define CP_RB_RPTR_WR        0x071c
#define CP_IB_BASE           0x0738
#define CP_IB_BUFSZ          0x073c
#define CP_CSQ_CNTL          0x0740
#define SCRATCH_UMSK         0x0770
#define SCRATCH_ADDR         0x0774
#define CP_STAT              0x07c0
#define CP_ME_CNTL           0x07d0
#define CP_ME_RAM_ADDR       0x07d4
#define CP_ME_RAM_RADDR      0x07d8
#define CP_ME_RAM_DATAH      0x07dc
#define CP_ME_RAM_DATAL      0x07e0
#define CP_CSQ_STAT          0x07f8
#define RBBM_STATUS          0x0e40 /* [6:0] CMDFIFO_AVAIL, 31 GUI_ACTIVE */
#define CP_CSQ_APER_PRIMARY  0x1000
#define CP_CSQ_APER_INDIRECT 0x1300
#define SCRATCH_REG0         0x15e0 /* to SCRATCH_REG5 at 15F4h */
#define WAIT_UNTIL           0x1720
#define ISYNC_CNTL           0x1724

#define RB_NO_UPDATE         0x08000000 /* CP_RB_CNTL */
#define CSQ_PRIBM_INDBM      0x40000000 /* CP_CSQ_CNTL CSQ_MODE 4 */
#define CSQ_PRIPIO_INDDIS    0x10000000 /* CSQ_MODE 1 */
#define ME_MODE              0x40000000 /* CP_ME_CNTL: free running */
#define CMDFIFO_AVAIL        0x0000007f /* RBBM_STATUS [6:0] */
#define GUI_ACTIVE           0x80000000 /* RBBM_STATUS */

/* caches the engines write through */
#define RB3D_DSTCACHE_CTLSTAT 0x325c /* [1:0] flush, clean */
#define RB2D_DSTCACHE_MODE    0x3428
#define RB2D_DSTCACHE_CTLSTAT 0x342c /* [1:0] flush, clean; 31 busy */

#endif
