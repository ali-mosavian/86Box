/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATi Mach64 graphics card emulation headers.
 *          The ATi Mach64 is a 1994 Windows 2D accelerator.
 *          Technical information is available at: https://bitsavers.org/components/ati/RRG-S00700-05_mach64_Register_Reference_Guide_1999410.pdf
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *          Miran Grca, <mgrca8@gmail.com>
 *          Connor Hyde, <mario64crashed@gmail.com> <https://starfrost.net>
 *
 *          Copyright 2008-2019 Sarah Walker.
 *          Copyright 2016-2019 Miran Grca.
 *          Copyright 2026 Connor Hyde.
 */
#ifndef VIDEO_ATI_MACH64_H
#define VIDEO_ATI_MACH64_H

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#include <stdatomic.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/io.h>
#include <86box/mem.h>
#include "cpu.h"
#include <86box/timer.h>
#include <86box/pci.h>
#include <86box/pic.h>
#include <86box/rom.h>
#include <86box/plat.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/i2c.h>
#include <86box/vid_ddc.h>
#include <86box/vid_xga.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include <86box/vid_ati_eeprom.h>
#include <86box/gfx3d.h>
#include <86box/bswap.h>
#include "vid_ati.h"

#ifdef CLAMP
#    undef CLAMP
#endif

#define BIOS_ROM_PATH                 "roms/video/mach64/bios.bin"
#define BIOS_ISA_ROM_PATH             "roms/video/mach64/M64-1994.VBI"
#define BIOS_VLB_ROM_PATH             "roms/video/mach64/mach64_vlb_vram.bin"
#define BIOS_XPRESSION_VLB_27802_PATH "roms/video/mach64/xpression_vlb_113-27802-101.bin"
#define BIOS_XPRESSION_VLB_27804_PATH "roms/video/mach64/xpression_vlb_113-27804-101.bin"
#define BIOS_ROMCT_PATH               "roms/video/mach64/mach64-68b110b8cddfd546595673.bin"
#define BIOS_ROMVT_PATH               "roms/video/mach64/mach64vt-660c60c135839345779942.bin"
#define BIOS_ROMVT2_PATH              "roms/video/mach64/atimach64vt2pci.bin"
#define BIOS_ROMGT_PATH              "roms/video/mach64/3d_rage.bin"
#define BIOS_ROMRAGE2_PATH           "roms/video/mach64/3d_rage_ii.bin"
#define BIOS_ROMGTB_PATH              "roms/video/mach64/ARS2D.bin"
/* 3D Rage IIC BIOSes: 32K images, some with 32K of EPROM padding. */
#define BIOS_RAGE2C_61801_PATH        "roms/video/mach64/rage2c_pci_113-61801-101.bin"
#define BIOS_RAGE2C_38816_PATH        "roms/video/mach64/rage2c_pci_113-38816-100.bin"
#define BIOS_RAGE2C_40605_PATH "roms/video/mach64/rage2c_pci_113-40605-102.bin"
#define BIOS_RAGE2C_40606_PATH "roms/video/mach64/rage2c_pci_113-40606-102.bin"
#define BIOS_RAGE2C_52805_PATH "roms/video/mach64/rage2c_agp_113-52805-101.bin"
#define BIOS_RAGE2C_48301_PATH "roms/video/mach64/rage2c_agp_113-48301-100.bin"
#define BIOS_RAGE2C_48301_ALT_PATH "roms/video/mach64/rage2c_agp_113-48301-100_alt.bin"
#define BIOS_RAGE2C_48303_PATH "roms/video/mach64/rage2c_agp_113-48303-100.bin"
#define BIOS_RAGE2C_49302_PATH "roms/video/mach64/rage2c_agp_113-49302-100.bin"
#define BIOS_RAGE2C_EV200_PATH "roms/video/mach64/rage2c_agp_113-ev200-h00.bin"
#define BIOS_RAGE2C_EV205_PATH "roms/video/mach64/rage2c_agp_113-ev205-s00.bin"
#define BIOS_RAGE2C_EDO_3096_PATH "roms/video/mach64/rage2c_agp_edo_3.096.bin"
/* 3D Rage Pro (AGP, PCI ID GB, 4742h) BIOSes: 32K images, two from
   27C512 EPROMs (lower half), two read out as 32K. */
#define BIOS_RAGEPRO_TURBO_PATH       "roms/video/mach64/ragepro_agp_turbo_3.091.bin"
#define BIOS_RAGEPRO_49801_2000_PATH  "roms/video/mach64/ragepro_agp_113-49801-101_2000.bin"
#define BIOS_RAGEPRO_49801_1998_PATH  "roms/video/mach64/ragepro_agp_113-49801-101_1998.bin"
#define BIOS_RAGEPRO_40212_PATH       "roms/video/mach64/ragepro_agp_113-40212-103.bin"
/* 3D Rage Pro PCI (PQFP, PCI ID GP, 4750h), SGRAM: ATI 113-41901-104,
   BK3.9.0/3.077, 1997/10/20 ("MACH64GPPCIMTSGU"), read out as 32K. */
#define BIOS_RAGEPRO_PCI_41901_PATH   "roms/video/mach64/ragepro_pci_113-41901-104.bin"
/* Rage XL PCI (BGA, PCI ID GR, 4752h), 8 MB SDRAM: ATI 113-72301-101,
   BK4.3.04/4.330, 2001/01/04 ("MACH64GRPCIMTSDUN8"). The image is a copy
   from shadow RAM after POST with its initialisation entry restored: 32K,
   the size the BIOS leaves itself once it has run. */
#define BIOS_RAGEXL_72301_PATH        "roms/video/mach64/ragexl_pci_113-72301-101.bin"
/* Rage LT Pro AGP (BGA-312, PCI ID LB, 4C42h), SDRAM: ATI 113-55702-100,
   BK4.1.3/4.154T, 1999/04/13 ("MACH64LBPCIMTSDU"), board 109-55700-01:
   the full 64K flash image, with its cold-start initialization intact. */
#define BIOS_RAGELT_55702_PATH        "roms/video/mach64/ragelt_agp_113-55702-100.bin"

#define FIFO_SIZE         65536
#define FIFO_MASK         (FIFO_SIZE - 1)
#define FIFO_ENTRY_SIZE   (1 << 31)

#define FIFO_ENTRIES      (mach64->fifo_write_idx - mach64->fifo_read_idx)
#define FIFO_FULL         ((mach64->fifo_write_idx - mach64->fifo_read_idx) >= FIFO_SIZE)
#define FIFO_EMPTY        mach64_fifo_empty(mach64)

#define FIFO_TYPE         0xff000000
#define FIFO_ADDR         0x00ffffff
#define FIFO_ADDR_SETUP   0x00000800 /* a dword of the Rage Pro's setup engine, block 1 */
#define FIFO_ADDR_IDCT    0x00001000 /* a dword of the Rage XL's IDCT registers, block 1 */
#define FIFO_ADDR_IDCT_END 0x00002000 /* the Rage XL's IDCT end-of-block request */
#define FIFO_ADDR_IDCT_BM 0x00004000 /* IDCT data lane, bypasses the PIO initiator gate */
#define FIFO_ADDR_BLK1    (FIFO_ADDR_SETUP | FIFO_ADDR_IDCT | FIFO_ADDR_IDCT_END)

enum {
    FIFO_INVALID     = (0x00 << 24),
    FIFO_WRITE_BYTE  = (0x01 << 24),
    FIFO_WRITE_WORD  = (0x02 << 24),
    FIFO_WRITE_DWORD = (0x03 << 24)
};

enum
{
    MACH64_IO_BASE_2EC = 0x02EC,    // Sparse I/O Base Address is 0x02ec
    MACH64_IO_BASE_1CC = 0x01CC,    // Sparse I/O Base Address is 0x01cc
    MACH64_IO_BASE_1C8 = 0x01C8,    // Sparse I/O Base Address is 0x01c8
    MACH64_IO_BASE_INVALID
};

typedef struct fifo_entry_t {
    uint32_t addr_type;
    uint32_t val;
} fifo_entry_t;

/* A board's device_t local: it is on a motherboard, whose BIOS holds the
   card's; its memory is DRAM (256Kx16), not VRAM (the GX's Graphics
   Xpression). */
#define MACH64_FLAG_ONBOARD (1 << 19)
#define MACH64_FLAG_DRAM    (1 << 17)
#define MACH64_PCI_IOCONFIG 0x40        // "User Defined Configuration"

/* The Rage LT Pro card's PLL reference, a 29.498928 MHz crystal (as
   on the LT Pro's notebooks; the "29MHz reference clock" of CONFIG_PANEL's
   BL_CLK_SEL, LT Pro RRG 8-3): its BIOS programs the VGA's 25.175 and 28.322
   MHz as 218 and 246 over a reference divider of 64, which only that gives. */
#define RAGELT_PLL_REF_HZ 29498928.0

/* The other chips' PLL reference, a 14.318184 MHz crystal. */
#define MACH64_PLL_REF_HZ 14318184.0

/* Whether gfx3d compiles spans on this host (a span compiler for x86-64 and arm64), so the 3D boards offer their
   "recompiler" option on exactly the hosts that can act on it. */
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__x86_64__) || defined(_M_X64)
#    define MACH64_HAVE_RECOMPILER 1
/* clang-format off */
#    define MACH64_RECOMPILER_CONFIG       \
    {                                      \
        .name           = "recompiler",    \
        .description    = "Dynamic recompiler", \
        .type           = CONFIG_BINARY,   \
        .default_string = NULL,            \
        .default_int    = 1,               \
        .file_filter    = NULL,            \
        .spinner        = { 0 },           \
        .selection      = { { 0 } },       \
        .bios           = { { 0 } }        \
    },
/* clang-format on */
#else
#    define MACH64_HAVE_RECOMPILER 0
#    define MACH64_RECOMPILER_CONFIG
#endif

/* The 3D Rage Pro's register offsets. */
/* Block 1 (byte offsets in the 1K block below block 0). */
#define RP1_MPP_CONFIG         0x0c0 /* MPP_CONFIG ... MPP_DATA again */
#define RP1_MPP_DATA           0x0cc
#define RP1_AGP_BASE           0x148
#define RP1_AGP_CNTL           0x14c
#define RP1_SCALER_COLOUR_CNTL 0x150
#define RP1_SCALER_H_COEFF4    0x164
#define RP1_GUI_CMDFIFO_DEBUG  0x170
#define RP1_GUI_CMDFIFO_DATA   0x174
#define RP1_GUI_CNTL           0x178
#define RP1_BM_FRAME_BUF_OFFSET 0x180
#define RP1_BM_SYSTEM_MEM_ADDR 0x184
#define RP1_BM_COMMAND         0x188
#define RP1_BM_STATUS          0x18c
#define RP1_BM_GUI_TABLE       0x1b8
#define RP1_BM_SYSTEM_TABLE    0x1bc
#define RP1_SCALER_BUF0_OFFSET_U 0x1d4
#define RP1_SCALER_BUF0_OFFSET_V 0x1d8
#define RP1_SCALER_BUF1_OFFSET_V 0x1e0
#define RP1_SETUP_FIRST        0x240 /* VERTEX_1_S */
#define RP1_SETUP_LAST         0x33c /* VERTEX_2_SECONDARY_W */

/* Block 0 (byte offsets in block 0). */
#define RP0_DST_WIDTH        0x110
#define RP0_DST_HEIGHT_WIDTH 0x118
#define RP0_SRC_CNTL         0x1b4
#define RP0_DP_SET_GUI_ENGINE 0x2fc
#define RP0_HOST_DATA0       0x200
#define RP0_BM_HOSTDATA      0x244
#define RP0_BM_ADDR          0x248
#define RP0_BM_GUI_TABLE_CMD 0x24c

/* OVERLAY_EN, OVERLAY_SCALE_CNTL bit 30 (VT/RAGE RRG 5-8). */
#define OVERLAY_EN (1 << 30)

/* The Rage LT Pro's LCD registers (LT Pro RRG 4-33..4-37, 8-4, 8-16). */
#define RAGELT_LCD_GEN_CTRL          1
#define RAGELT_LCD_POWER_MANAGEMENT  8
#define RAGELT_CRTC_RW_SELECT        (1u << 27)
#define RAGELT_SHADOW_RW_EN          (1u << 31)
#define RAGELT_PWR_MGT_ON            (1u << 0)
#define RAGELT_STANDBY_NOW           (1u << 27)
#define RAGELT_SUSPEND_NOW           (1u << 28)
#define RAGELT_PWR_MGT_STATUS        (3u << 29)

/* The Rage XL's DDC is on MONID1/MONID2, GPIO_15 and GPIO_16 of
   LT_GIO (LCD index 7, XL/XC RRG 8-13; MONID(3:0) are GPIO(17:14), Controller
   Specifications table 3-11): data bits 13/14, directions 29/30. MONID1 is
   the data, MONID2 the clock. GP_IO's pins carry no DDC there. The Rage LT
   Pro card has them the other way round: its BIOS's VBE 4F15h starts with
   GPIO_16 falling while GPIO_15 is high, and clocks GPIO_15. */
#define RAGEXL_LCD_LT_GIO      7
#define RAGEXL_LT_GIO_15       (1u << 13)
#define RAGEXL_LT_GIO_16       (1u << 14)


typedef struct mach64_3d_t     mach64_3d_t;
typedef struct mach64_gfx3d_t  mach64_gfx3d_t;

#define MACH64_2D_RECTS  1024 /* rectangles a blit of the 2D engine draws at most */
#define MACH64_2D_STAGED 8192 /* host values and mono bits it reads staged, a row's at most */

/* The 2D engine's operation as a gfx3d blit (vid_ati_mach64_2d_blit.c): the blit, its rectangles so far, and the host
   values and mono bits they read, staged. */
typedef struct mach64_2d_batch_t {
    gfx3d_blit_t      op;
    gfx3d_blit_rect_t rects[MACH64_2D_RECTS];
    unsigned int      count;
    int               line;         /* a line's pixels, not a rectangle's pieces */
    int               walk_line;    /* the line drawn as gfx3d walks it, at its first pixel: of a fixed S, no outline */
    int               stage_values; /* S is host data, staged */
    int               source_bits;  /* S is the staged mono bits, a mono source's */
    int               stage_bits;   /* the mono bit is staged: host data's, or the mono pattern's */
    int               places;       /* the blit reads the source's place: the blit source, its bits or the boundary */
    uint32_t          bias;         /* a staged S under a boundary: its index less the column in video memory */
    unsigned int      staged;
    uint32_t          values[MACH64_2D_STAGED];
    uint8_t           bits[MACH64_2D_STAGED / 8]; /* LSB first */
    gfx3d_memory_t    values_mem;
    gfx3d_memory_t    bits_mem;
} mach64_2d_batch_t;
/* What a chip of the mach64 family is and has: one mach64_chip_t for each,
   in vid_ati_mach64gx.c, vid_ati_mach64ct.c, vid_ati_mach64vt.c,
   vid_ati_rage.c, vid_ati_ragepro.c, vid_ati_ragexl.c and vid_ati_ragelt.c,
   beside the boards built on it. */
typedef enum mach64_mem_cntl_t {
    MACH64_MEM_CNTL_NONE,
    MACH64_MEM_CNTL_GX,
    MACH64_MEM_CNTL_GT, /* 2 and 4 MB as 2 and 3 */
    MACH64_MEM_CNTL_GTB /* 512K units less one */
} mach64_mem_cntl_t;

typedef enum mach64_be_regs_t {
    MACH64_BE_REGS_NONE,
    MACH64_BE_REGS_LE, /* as in the little-endian aperture */
    MACH64_BE_REGS_4K
} mach64_be_regs_t;

typedef enum mach64_dac_t {
    MACH64_DAC_68860,
    MACH64_DAC_INTERNAL
} mach64_dac_t;

typedef enum mach64_pll_t {
    MACH64_PLL_ICS2595,
    MACH64_PLL_CT,
    MACH64_PLL_VT, /* adds VCLK_SRC_SEL and the test registers */
    MACH64_PLL_VTB /* adds the XDIV post dividers */
} mach64_pll_t;

typedef enum mach64_gp_io_t {
    MACH64_GP_IO_NONE,
    MACH64_GP_IO_VT,
    MACH64_GP_IO_VT3,
    MACH64_GP_IO_GTB
} mach64_gp_io_t;

typedef enum mach64_ddc_t {
    MACH64_DDC_NONE,
    MACH64_DDC_DAC_CNTL,
    MACH64_DDC_GP_IO_GTB,
    MACH64_DDC_GP_IO_PRO,
    MACH64_DDC_LT_GIO,
    MACH64_DDC_GP_IO_VT3
} mach64_ddc_t;

typedef enum mach64_dp_pix_width_t {
    MACH64_DP_PIX_WIDTH_3BIT, /* 3 bits */
    MACH64_DP_PIX_WIDTH_GT,   /* 4 bits: adds Y8, YUV422 and aYUV444 */
    MACH64_DP_PIX_WIDTH_PRO   /* 4 bits: also 9, 12 and aRGB4444 */
} mach64_dp_pix_width_t;

typedef enum mach64_engine3d_t {
    MACH64_3D_NONE,
    MACH64_3D_RAGE,
    MACH64_3D_PRO
} mach64_engine3d_t;

typedef enum mach64_fifo_t {
    MACH64_FIFO_48,
    MACH64_FIFO_128,
    MACH64_FIFO_PRO
} mach64_fifo_t;

typedef enum mach64_busmaster_t {
    MACH64_BM_NONE,
    MACH64_BM_IIC,
    MACH64_BM_PRO
} mach64_busmaster_t;

typedef enum mach64_overlay_t {
    MACH64_OVERLAY_NONE,
    MACH64_OVERLAY_VT,  /* masked read-back, BUF0_OFFSET */
    MACH64_OVERLAY_VTB, /* latched, SCALER_BUF */
    MACH64_OVERLAY_GTB  /* VTB with the bit 8 mixer */
} mach64_overlay_t;

typedef struct mach64_chip_t {
    /* Identity */
    uint16_t              pci_device;       /* PCI device ID */
    uint32_t              config_chip_id;   /* CONFIG_CHIP_ID; the PCI revision is its 31:24 */
    mach64_mem_cntl_t     mem_cntl;         /* MEM_CNTL's reset value and memory size code */
    uint8_t               mem_bndry;        /* MEM_BNDRY in MEM_CNTL 18:16 */

    /* Bus */
    uint8_t               pci_status;       /* PCI STATUS, 06h */
    uint8_t               pci_command_mask; /* writable PCI COMMAND bits */
    uint8_t               agp_rates;        /* AGP capability at 50h: its rate bits; 0 none */
    uint16_t              pci_pmc;          /* power management capability at 5Ch: its PMC; 0 none */
    uint8_t               subsys_alias;     /* subsystem IDs at 2Ch from CONFIG_STAT1, written through 4Ch */
    uint8_t               block_io;         /* block I/O in BAR1, PCI 40h bit 2 */
    uint8_t               aux_aperture;     /* the 4K auxiliary register aperture at BAR2 */
    uint8_t               genena;           /* GENENA (46E8h), GENVS (102h), and PCI 40h kept as written with bit 3, the GENENA lock */
    uint8_t               rom_bar_64k;      /* the ROM BAR decodes 31:16 only */

    /* Registers */
    uint8_t               config_ct;        /* the CT's CONFIG registers: CONFIG_CNTL alias, fixed 2x8 MB aperture, CFG_VGA_DIS, writable CONFIG_STAT0 */
    uint8_t               blk1;             /* register block 1 (BUS_EXT_REG_EN) */
    mach64_be_regs_t      be_regs;          /* registers at the top of the big-endian aperture */
    uint8_t               gtb_regs;         /* the GT-B's block 0 additions: latched registers, GP_IO, I2C and LCD decode */
    uint8_t               mpp;              /* the MPP at ECh-FBh */

    /* VGA */
    uint8_t               ati_vga_ext;      /* ATI extended VGA registers at 1CEh; without, CRTC_GEN_CNTL 27 and 30 */
    uint8_t               cr12_v_disp;      /* CR12 writes CRTC_V_DISP (USE_SHADOWED_VEND) */

    /* DAC and CRTC */
    mach64_dac_t          dac;              /* the RAMDAC, and the cursor in it */
    uint32_t              dac_cntl_mask;    /* writable DAC_CNTL bits */
    uint8_t               palette_hicolor;  /* 15, 16 and 24 bpp through the palette */
    uint8_t               crtc_h_9bit;      /* 9-bit CRTC_H_TOTAL and CRTC_H_SYNC_STRT_HI */
    uint32_t              crtc_int_mask;    /* CRTC_INT_CNTL's interrupt enables */
    uint8_t               vblank_bit2_int;  /* CRTC_VBLANK_BIT2_INT, CRTC_INT_CNTL 31 */
    uint8_t               lcd_regs;         /* LCD_INDEX and LCD_DATA */
    uint8_t               lt_crtc2;         /* the Rage LT Pro's shadow and second CRTC registers */
    uint8_t               lt_pm;            /* the Rage LT Pro's POWER_MANAGEMENT */

    /* Clock */
    mach64_pll_t          pll;              /* the pixel clocks' source */
    uint8_t               ext_vpll;         /* the extended VPLL, PLL 19h-1Ch */
    double                pll_ref_hz;       /* the PLL's reference crystal */

    /* General purpose I/O and DDC */
    mach64_gp_io_t        gp_io;            /* GP_IO's decode */
    mach64_ddc_t          ddc;              /* the pins the DDC bus is on */
    uint32_t              lt_gio_sda;       /* LT_GIO's DDC data bit */
    uint32_t              lt_gio_scl;       /* LT_GIO's DDC clock bit */

    /* 2D engine */
    uint8_t               gui_ct;           /* the CT's draw engine additions: HOST_BIG_ENDIAN_EN, POLYGON_RTEDGE_DIS, the GUI_STAT FIFO count */
    uint8_t               gui_vtb;          /* the VT-B's draw engine additions: DST_X_Y, DST_WIDTH_HEIGHT, DP_FRGD_CLR_MIX, DP_FRGD_BKGD_CLR, SRC_8x8x8_BRUSH, DP_SET_GUI_ENGINE */
    uint8_t               sc_x_bits;        /* the scissors' X width */
    mach64_dp_pix_width_t dp_pix_width;     /* DP_PIX_WIDTH's field decode */
    uint8_t               usr_dst_pitch;    /* USR_DST_PITCH, which DP_SET_GUI_ENGINE's pitch 0 takes */

    /* 3D, FIFO and bus master */
    mach64_engine3d_t     engine3d;         /* the 3D engine and front-end scaler; PRO adds the setup engine and the Rage Pro's registers */
    mach64_fifo_t         fifo;             /* the command FIFO; PRO is GUI_CNTL's 192, 128 or 64 */
    mach64_busmaster_t    busmaster;        /* the descriptor bus master */
    uint8_t               i2c_engine;       /* the I2C_CNTL_0/1 engine */
    uint8_t               idct;             /* the IDCT and motion compensation engine */

    /* Video */
    mach64_overlay_t      overlay;          /* the video overlay's registers */
    uint8_t               overlay_lock;     /* OVERLAY_Y_X_START and _END keep bit 31 */
} mach64_chip_t;

typedef struct mach64_timing_t mach64_timing_t;
typedef struct mach64_idct_t   mach64_idct_t;

typedef struct mach64_t {
    mem_mapping_t linear_mapping;
    mem_mapping_t mmio_mapping;
    mem_mapping_t linear_mapping_big_endian;
    mem_mapping_t mmio_linear_mapping;

    ati_eeprom_t eeprom;
    svga_t       svga;

    rom_t bios_rom;

    uint8_t regs[256];
    int     index;
    uint8_t ati_io[2]; /* GDC 50h and 51h: extended register address and offset */

    const mach64_chip_t *chip; /* what the chip is and has */

    int pci;
    int vlb;

    uint8_t pci_slot;
    uint8_t irq_state;
    int     isa_irq;        /* ISA/VLB interrupt jumper; 0 = not fitted */
    int     isa_8bit;       /* ISA card in an 8-bit slot: byte cycles only */
    int     isa_irq_raised;

    uint8_t on_board;

    uint8_t pci_regs[256];
    uint8_t int_line;

    int bank_r[2];
    int bank_w[2];

    uint32_t vram_size;
    uint32_t vram_mask;

    uint32_t config_cntl;

    uint32_t context_load_cntl;
    uint32_t context_mask;

    uint32_t crtc_gen_cntl;
    uint32_t crtc_int_cntl;
    uint32_t crtc_h_sync_strt_wid;
    uint32_t crtc_h_total_disp;
    uint32_t crtc_v_sync_strt_wid;
    uint32_t crtc_v_total_disp;
    uint32_t crtc_off_pitch;

    uint32_t clock_cntl;

    uint32_t clr_cmp_clr;
    uint32_t clr_cmp_cntl;
    uint32_t clr_cmp_mask;

    uint32_t cur_horz_vert_off;
    uint32_t cur_horz_vert_posn;
    uint32_t cur_offset;

    uint32_t gp_io;
    uint32_t gp_io_cntl; /* GP_IO_CNTL (VT) */
    uint32_t vt_blk1[256]; /* the VT's register block 1, as its fields read back */

    uint32_t dac_cntl;

    uint32_t dp_bkgd_clr;
    uint32_t dp_frgd_clr;
    uint32_t dp_mix;
    uint32_t dp_pix_width;
    uint32_t dp_src;
    uint32_t dp_set_gui_engine;
    uint32_t usr_dst_pitch; /* USR_DST_PITCH (Rage Pro), DP_SET_GUI_ENGINE's pitch 0 */

    uint32_t dst_bres_lnth;
    uint32_t dst_bres_dec;
    uint32_t dst_bres_err;
    uint32_t dst_bres_inc;

    uint32_t dst_cntl;
    uint32_t dst_height_width;
    uint32_t dst_off_pitch;
    uint32_t dst_y_x;

    uint32_t gen_test_cntl;

    uint32_t gui_traj_cntl;

    uint32_t host_cntl;

    uint32_t mem_cntl;
    uint32_t bus_cntl;   /* BUS_CNTL */
    uint32_t crtc_vline; /* CRTC_VLINE, 10:0 */

    uint32_t ovr_clr;
    uint32_t ovr_wid_left_right;
    uint32_t ovr_wid_top_bottom;

    uint32_t pat_cntl;
    uint32_t pat_reg0;
    uint32_t pat_reg1;

    uint32_t sc_left_right;
    uint32_t sc_top_bottom;

    uint32_t scratch_reg0;
    uint32_t scratch_reg1;
    uint32_t scratch_reg2;
    uint32_t scratch_reg3;

    uint32_t src_cntl;
    uint32_t src_off_pitch;
    uint32_t src_y_x;
    uint32_t src_y_x_start;
    uint32_t src_height1_width1;
    uint32_t src_height2_width2;

    uint32_t write_mask;
    uint32_t chain_mask;

    uint32_t linear_base;
    uint32_t io_base;

    struct {
        int op;

        int      dst_x;
        int      dst_y;
        int      dst_x_start;
        int      dst_y_start;
        int      src_x;
        int      src_y;
        int      src_x_start;
        int      src_y_start;
        int      xinc;
        int      yinc;
        int      x_count;
        int      y_count;
        int      xx_count;
        int      src_x_count;
        int      src_y_count;
        int      src_width1;
        int      src_height1;
        int      src_width2;
        int      src_height2;
        uint32_t src_offset;
        uint32_t src_pitch;
        uint32_t dst_offset;
        uint32_t dst_pitch;
        int      mix_bg;
        int      mix_fg;
        int      source_bg;
        int      source_fg;
        int      source_mix;
        int      source_host;
        int      dst_width;
        int      dst_height;
        int      busy;
        int      pattern[8][8];
        uint8_t  pattern_clr4x2[2][4];
        uint8_t  pattern_clr8x1[8];
        uint8_t  pattern_clr8x8[8][8];
        int      sc_left;
        int      sc_right;
        int      sc_top;
        int      sc_bottom;
        int      dst_pix_width;
        int      src_pix_width;
        int      host_pix_width;
        int      dst_size;
        int      src_size;
        int      host_size;
        int      temp_cnt;

        uint32_t dp_bkgd_clr;
        uint32_t dp_frgd_clr;
        uint32_t write_mask;

        uint32_t clr_cmp_clr;
        uint32_t clr_cmp_mask;
        int      clr_cmp_fn;
        int      clr_cmp_src;

        int err;
        int inc;           /* Bresenham terms, sign-extended from 18 bits */
        int dec;
        uint32_t poly_offset; /* polygon boundary source, in bits */
        int rot0;          /* packed 24 bpp component at the start of a row */
        int rot;
        int skip_byte;
        int row_ended;     /* for HOST_BYTE_ALIGN */
        int      row_staged;    /* host pixels of the row staged, drawn once it is whole */
        int      row_base;      /* where the row's are staged */
    } accel;

    fifo_entry_t fifo[FIFO_SIZE];
    ATOMIC_INT   fifo_read_idx;
    ATOMIC_INT   fifo_write_idx;
    ATOMIC_INT   blitter_busy;

    thread_t  *fifo_thread;
    event_t   *wake_fifo_thread;
    atomic_int fifo_wake_pending; /* wake_fifo_thread set, the thread not yet up */
    mutex_t   *fifo_mutex; /* held while a FIFO entry runs, by either thread */

    uint64_t blitter_time;
    uint64_t status_time;

    uint16_t pci_id;
    uint32_t config_chip_id;
    uint32_t block_decoded_io;
    int      use_block_decoded_io;
    uint16_t fixed_io; /* Block I/O base pinned for software that hard-codes it (0 = BIOS) */

    int     pll_addr;
    uint8_t pll_regs[64];
    double  pll_freq[4];

    uint32_t config_stat0;

    uint32_t mpp[4]; /* MPP_CONFIG, MPP_STROBE_SEQ, MPP_ADDR, MPP_DATA (VT and later) */

    uint32_t cur_clr0;
    uint32_t cur_clr1;

    uint32_t overlay_graphics_key_clr;
    uint32_t overlay_graphics_key_msk;
    uint32_t overlay_video_key_clr;
    uint32_t overlay_video_key_msk;
    uint32_t overlay_key_cntl;
    uint32_t overlay_scale_inc;
    uint32_t overlay_scale_cntl;
    uint32_t overlay_y_x_start;
    uint32_t overlay_y_x_end;
    uint8_t  overlay_locked; /* OVERLAY_Y_X_LOCK: the pair's last written bit 31 */

    uint32_t scaler_height_width;
    int      scaler_format;
    int      scaler_yuv_aper;

    uint32_t buf_offset[2];
    uint32_t buf_pitch[2];

    uint32_t scaler_buf_offset[2];
    uint32_t scaler_buf_pitch;
    uint32_t overlay_exclusive_horz, overlay_exclusive_vert;
    uint32_t gtb_capture[0x50 >> 2]; /* GT-B and later: block 1 40h-8Fh, the capture registers, kept as written */

    uint32_t vga_dsp_config;
    uint32_t vga_dsp_on_off;
    uint32_t dsp_config;
    uint32_t dsp_on_off;

    uint32_t overlay_line; /* the overlay's lines drawn since the vertical blank */
    uint32_t overlay_base;

    uint8_t thread_run;
    void   *i2c;
    void   *i2c_tv;
    void   *ddc;

    /* 3D Rage II+ (GT-B) */
    mach64_3d_t     *gt3d;        /* 3D engine and scaler, vid_ati_mach64_3d.c */
    mach64_gfx3d_t  *gfx3d;       /* the triangle pipeline and the 2D engine's blits, vid_ati_mach64_gfx3d.c */
    mach64_2d_batch_t *batch2d;     /* the 2D engine's operation as a blit */
    mach64_timing_t *timing;      /* draw engine timing, vid_ati_mach64_timing.c */
    mach64_idct_t   *idct;        /* the Rage XL's MPEG IDCT, vid_ati_mach64_idct.c */
    int              render_threads; /* threads of the triangle pipeline's software renderer */
    int              recompiler;     /* the "recompiler" option: the triangle pipeline compiles its spans */
    mem_mapping_t    aux_mapping; /* the register aperture at BAR2 */
    uint32_t         aux_base;
    uint8_t          gtb_regs[256]; /* control registers kept as written */
    uint32_t         lcd_regs[64];  /* Rage XL, LCD_DATA's indexed registers (LCD_INDEX 5:0) */
    /* Rage LT Pro (LT Pro RRG 4-33..4-37, 6-5..6-9). */
    uint32_t         lt_shadow[5];       /* the panel's shadow CRTC_H_TOTAL_DISP..CRTC_VLINE_CRNT_VLINE */
    uint32_t         lt_crtc2[0x50 / 4]; /* the second CRTC's registers, by block 0 dword (00h-4Ch) */
    uint8_t          lt_vga_shadow[0x18]; /* the shadowed VGA CRTC registers (3?5 00h-17h) */
    uint8_t          lt_pmcsr;           /* PCI 60h: the power state */
    uint8_t          genena;        /* 46E8h */
    uint8_t          genvs;         /* 102h */

    /* The 3D Rage Pro's bus master and its own block 1
       registers (vid_ati_mach64_ragepro.c). */
    struct {
        uint32_t blk1[256];     /* block 1 as it reads back, for the Rage Pro's registers */
        uint32_t src_cntl;      /* SRC_CNTL as written, ahead of the FIFO */
        uint32_t dp_set_gui_engine; /* DP_SET_GUI_ENGINE as written, for its bus master bits */
        uint32_t gui_table;     /* BM_GUI_TABLE: the next descriptor, and the circular buffer size (1:0) */
        uint32_t system_table;  /* BM_SYSTEM_TABLE as written */
        uint32_t frame_buf_offset; /* the descriptor being run: BM_FRAME_BUF_OFFSET */
        uint32_t system_mem_addr;  /* BM_SYSTEM_MEM_ADDR */
        uint32_t command;          /* BM_COMMAND */
        uint32_t status;           /* BM_STATUS */
        uint32_t agp_base;
        uint32_t agp_cntl;
        uint32_t gui_cntl;
        int      pkt_count;     /* GUI master register packet: the writes left */
        uint32_t pkt_reg;       /*   and the next register, as a MM offset index */
        int      pkt_triplets;  /*   a Rage XL IDCT packet of RUN, LEVEL, LEVEL triplets: the next dword's place */
        int      running;       /* a bus master transfer is being run */
        uint64_t descriptors;   /* run since reset, for the debug dump */
        uint64_t triangles;     /* setup engine triangles drawn */
        uint64_t pixels;        /* and their pixels */
        int      trace;         /* log the next N triangles */
        int      wlog;          /* log the next N GUI register writes */
        uint32_t last_dst;      /* the last triangle's destination base and pitch, bytes */
        uint32_t last_pitch;
        uint32_t i2c_cntl0;     /* I2C_CNTL_0 but for GO, which the engine clears */
        uint32_t i2c_cntl1;     /* I2C_CNTL_1; its 7:0 are the data FIFO's port */
        uint8_t  i2c_fifo[16];  /* the I2C engine's data FIFO */
        int      i2c_wptr;      /* where the next byte written goes */
        int      i2c_rptr;      /* and where the next one read comes from */
        uint8_t  i2c_slave;     /* the address byte of the transfer's last start */
    } rp;
} mach64_t;

static inline int
mach64_fifo_empty(const mach64_t *mach64)
{
    return mach64->fifo_read_idx == mach64->fifo_write_idx;
}

extern video_timings_t timing_mach64_isa;
extern video_timings_t timing_mach64_vlb;
extern video_timings_t timing_mach64_pci;

enum {
    SRC_BG      = 0,
    SRC_FG      = 1,
    SRC_HOST    = 2,
    SRC_BLITSRC = 3,
    SRC_PAT     = 4,
    SRC_3D      = 5 /* GT: the scaler or the 3D engine */
};

enum {
    MONO_SRC_1       = 0,
    MONO_SRC_PAT     = 1,
    MONO_SRC_HOST    = 2,
    MONO_SRC_BLITSRC = 3
};

enum {
    BPP_1  = 0,
    BPP_4  = 1,
    BPP_8  = 2,
    BPP_15 = 3,
    BPP_16 = 4,
    BPP_24 = 5,
    BPP_32 = 6
};

enum {
    OP_RECT,
    OP_LINE
};

enum {
    SRC_PATT_EN     = 1,
    SRC_PATT_ROT_EN = 2,
    SRC_LINEAR_EN   = 4,
    SRC_BYTE_ALIGN  = 8,
    SRC_LINE_X_DIR  = 16,
    SRC_8x8x8_BRUSH = 32,

    SRC_8x8x8_BRUSH_LOADED = 1 << 12
};

enum {
    DP_BYTE_PIX_ORDER = (1 << 24)
};

/* CRTC_GEN_CNTL's CRTC_ENABLE: 0 resets the CRTC (RRG-G02700 4-27). */
enum {
    CRTC_ENABLE = (1u << 25)
};

/* BUS_CNTL's interrupt status bits, which a written 1 acknowledges (RRG-G02700
   4-8). */
enum {
    BUS_FIFO_ERR_INT = (1u << 21),
    BUS_HOST_ERR_INT = (1u << 23)
};

#define WIDTH_1BIT 3
#define WIDTH_4BIT 4



enum {
    DST_X_DIR      = 0x01,
    DST_Y_DIR      = 0x02,
    DST_Y_MAJOR    = 0x04,
    DST_X_TILE     = 0x08,
    DST_Y_TILE     = 0x10,
    DST_LAST_PEL   = 0x20,
    DST_POLYGON_EN = 0x40,
    DST_24_ROT_EN  = 0x80,
    DST_BRES_SIGN  = 0x800,
    DST_POLYGON_RTEDGE_DIS = 0x1000 /* CT */
};

enum {
    HOST_BYTE_ALIGN = (1 << 0)
};

/* The chips (vid_ati_mach64gx.c, vid_ati_mach64ct.c, vid_ati_mach64vt.c,
   vid_ati_rage.c, vid_ati_ragepro.c, vid_ati_ragexl.c, vid_ati_ragelt.c). */
extern const mach64_chip_t mach64ct_chip;
extern const mach64_chip_t mach64gx_chip;
extern const mach64_chip_t mach64vt_chip;
extern const mach64_chip_t mach64vt2_chip;
extern const mach64_chip_t mach64vt3_chip;
extern const mach64_chip_t rage_chip;
extern const mach64_chip_t rage2_chip;
extern const mach64_chip_t rage2p_chip;
extern const mach64_chip_t rage2c_chip;
extern const mach64_chip_t rage2c_agp_chip;
extern const mach64_chip_t ragelt_chip;
extern const mach64_chip_t ragepro_gb_chip;
extern const mach64_chip_t ragepro_gd_chip;
extern const mach64_chip_t ragepro_gp_chip;
extern const mach64_chip_t ragexl_chip;

/* The card (vid_ati_mach64_device.c). */
mach64_t *mach64_device_init(const device_t *info, const mach64_chip_t *chip);
void      mach64_device_rom(mach64_t *mach64, const char *rom, int size);
mach64_t *mach64_device_ready(mach64_t *mach64);
void     mach64_update_irqs(mach64_t *mach64);
void     mach64_ragepro_bm_eol(mach64_t *mach64); /* BUSMASTER_EOL_INT */
void     mach64_reset(void *priv);
void     mach64_close(void *priv);
void     mach64_speed_changed(void *priv);
void     mach64_force_redraw(void *priv);

/* Registers (vid_ati_mach64_regs.c). */
uint8_t  mach64_ext_readb(uint32_t addr, void *priv);
uint16_t mach64_ext_readw(uint32_t addr, void *priv);
uint32_t mach64_ext_readl(uint32_t addr, void *priv);
void     mach64_ext_writeb(uint32_t addr, uint8_t val, void *priv);
void     mach64_ext_writew(uint32_t addr, uint16_t val, void *priv);
void     mach64_ext_writel(uint32_t addr, uint32_t val, void *priv);

/* I/O decode (vid_ati_mach64_io.c). */
uint32_t mach64_block_io(const mach64_t *mach64);
uint8_t  mach64_ext_inb(uint16_t port, void *priv);
void     mach64_ext_outb(uint16_t port, uint8_t val, void *priv);
void     mach64_io_map(mach64_t *mach64);
void     mach64_io_unmap(mach64_t *mach64);

/* Memory decode (vid_ati_mach64_mem.c). */
void     mach64_mem_init(mach64_t *mach64);
void     mach64_mem_add_registers(mach64_t *mach64, mem_mapping_t *map, uint32_t base, uint32_t size);
void     mach64_updatemapping(mach64_t *mach64);
void     mach64_update_rom(mach64_t *mach64);
uint8_t  mach64_rom_bar_byte1(const mach64_t *mach64);
void     mach64_sync_ap_loc(mach64_t *mach64);

/* VGA (vid_ati_mach64_vga.c). */
int      mach64_vga_enabled(const mach64_t *mach64);
int      mach64_vga_awake(const mach64_t *mach64);
void     mach64_vga_decode_changed(mach64_t *mach64);
void     mach64_out(uint16_t addr, uint8_t val, void *priv);
uint8_t  mach64_in(uint16_t addr, void *priv);
uint8_t  mach64_vga_read(uint32_t addr, void *priv);
uint16_t mach64_vga_readw(uint32_t addr, void *priv);
uint32_t mach64_vga_readl(uint32_t addr, void *priv);
void     mach64_vga_write(uint32_t addr, uint8_t val, void *priv);
void     mach64_vga_writew(uint32_t addr, uint16_t val, void *priv);
void     mach64_vga_writel(uint32_t addr, uint32_t val, void *priv);
void     mach64_vga_sleep_init(mach64_t *mach64);
void     mach64_vga_sleep_close(mach64_t *mach64);

/* The CRTC (vid_ati_mach64_crtc.c). */
void     mach64_recalctimings(svga_t *svga);
void     mach64_update_overscan(mach64_t *mach64);
uint32_t mach64_crtc_int_en(const mach64_t *mach64);
uint32_t mach64_crnt_vline(const mach64_t *mach64);
uint32_t mach64_crtc_int_cntl_read(const mach64_t *mach64);
void     mach64_line_callback(svga_t *svga);
void     mach64gx_vblank_start(svga_t *svga);
void     mach64_vblank_start(svga_t *svga);
void     mach64_vsync(svga_t *svga);
void     mach64_update_dpms(mach64_t *mach64);
uint32_t mach64_conv_16to32(svga_t* svga, uint16_t color, uint8_t bpp);

/* The PLL (vid_ati_mach64_pll.c). */
void     mach64_pll_write(mach64_t *mach64, uint32_t addr, uint8_t val);
void     mach64_pll_gen_test_written(mach64_t *mach64);
void     mach64_vt_pll_reset(mach64_t *mach64);

/* The hardware cursor (vid_ati_mach64_cursor.c). */
void     mach64_int_hwcursor_draw(svga_t *svga, int displine);

/* The Rage LT Pro's LCD controller (vid_ati_mach64_lcd.c). */
uint32_t *mach64_lt_crtc_reg(mach64_t *mach64, uint32_t reg);
int      mach64_lt_vga_shadowed(const mach64_t *mach64, uint8_t index);
uint32_t mach64_lt_pm_status(const mach64_t *mach64);

/* General purpose I/O and DDC (vid_ati_mach64_gpio.c). */
void     mach64_ragexl_lt_gio_drive(mach64_t *mach64);
void     mach64_gtb_gp_io_drive(mach64_t *mach64);
uint8_t  mach64_gtb_gp_io_read(mach64_t *mach64, uint32_t addr);

/* PCI configuration space (vid_ati_mach64_pci.c). */
uint8_t  mach64_pci_read(int func, int addr, int len, void *priv);
void     mach64_pci_write(int func, int addr, int len, uint8_t val, void *priv);

/* The 2D engine (vid_ati_mach64_2d.c). */
void     mach64_accel_write_fifo(mach64_t *mach64, uint32_t addr, uint8_t val);
void     mach64_accel_write_fifo_w(mach64_t *mach64, uint32_t addr, uint16_t val);
void     mach64_accel_write_fifo_l(mach64_t *mach64, uint32_t addr, uint32_t val);
void     mach64_accel_host_data_cut(mach64_t *mach64, uint32_t addr);
void     mach64_reset_engine(mach64_t *mach64);
int      mach64_pix_bits(int size);

/* A field of bits bits, sign-extended. */
static inline int
mach64_sext(uint32_t v, int bits)
{
    return (int) (v << (32 - bits)) >> (32 - bits);
}

/* vid_ati_mach64_2d_blit.c: the 2D engine's operations as gfx3d blits. mach64_2d_begin makes the blit of the operation
   started, of a line's pixels or a rectangle's pieces; mach64_2d_rect adds a rectangle of pixels at column u and row
   v of the source and the boundary, reading what is staged from staged_at on, and draws a full batch;
   mach64_2d_flush draws what is batched. mach64_2d_room tells whether staged more fit, else flush first. */
void mach64_2d_init(mach64_t *mach64);
void mach64_2d_close(mach64_t *mach64);
void mach64_2d_begin(mach64_t *mach64, int line);
int  mach64_2d_room(const mach64_t *mach64, unsigned int staged);
void mach64_2d_stage(mach64_t *mach64, unsigned int at, uint32_t value, int bit);
void mach64_2d_rect(mach64_t *mach64, int left, int top, int right, int bottom, int u, int v, int staged_at);
void mach64_2d_flush(mach64_t *mach64);
void mach64_2d_line(mach64_t *mach64);

/* The command FIFO (vid_ati_mach64_fifo.c). */
void     mach64_queue(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type);
void     mach64_fifo_thread(void *param);
void     mach64_wake_fifo_thread(mach64_t *mach64);
void     mach64_wait_fifo_idle(mach64_t *mach64);
void     mach64_wait_fifo_entry(mach64_t *mach64, int idx);

/* What a 3D draw takes from the GT-B's memory, for the timing model. */
typedef struct mach64_3d_work_t {
    uint32_t pixels;
    uint32_t rows;
    uint32_t dst_bits;
    uint32_t tex_bits;
    uint32_t texels; /* fetched per pixel */
    int      z_read;
    int      z_write;
    int      dst_read;
} mach64_3d_work_t;

/* Engine timing (vid_ati_mach64_timing.c). */
mach64_timing_t *mach64_timing_init(void);
void             mach64_timing_close(mach64_timing_t *timing);
void     mach64_timing_reset(mach64_t *mach64);
void     mach64_timing_entry(mach64_t *mach64, uint32_t idx);
void     mach64_timing_before_write(mach64_t *mach64);
void     mach64_timing_after_write(mach64_t *mach64, int queued, int fifo_idx);
void     mach64_timing_op(mach64_t *mach64, int op);
void             mach64_timing_3d(mach64_t *mach64, const mach64_3d_work_t *work);
int              mach64_timing_status(mach64_t *mach64, uint32_t *used, int *busy);
void     mach64_timing_dump(mach64_t *mach64);

/* The video overlay (vid_ati_mach64_overlay.c). */
void     mach64_overlay_draw(svga_t *svga, int displine);
void     mach64_overlay_access(mach64_t *mach64);

/* The 3D engine (vid_ati_mach64_3d.c). */
mach64_3d_t     *mach64_3d_init(mach64_t *mach64);
void             mach64_3d_close(mach64_3d_t *ctx);

/* vid_ati_mach64_gfx3d.c: the triangle pipeline, which draws the 3D engines' triangles and spans and the 2D engine's
   blits */
mach64_gfx3d_t *mach64_gfx3d_init(mach64_t *mach64);
void            mach64_gfx3d_close(mach64_gfx3d_t *g);
/* Draws a triangle of vertices in pixels by their centers: the pixels covered, and in *rows the rows it spans. */
uint32_t         mach64_gfx3d_triangle(mach64_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_vertex_t v[3], uint32_t *rows);
/* Draws the 3D Rage's scan lines, spans of a span state, in video memory on return, carry its X error diffusion's. */
/* the 2D engine's blits, as the triangles are drawn */
void mach64_gfx3d_blit(mach64_gfx3d_t *g, const gfx3d_blit_t *op);
void mach64_gfx3d_blit_line(mach64_gfx3d_t *g, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk);
/* the cursor and the overlay onto a display line, from video memory as it holds them */
void mach64_gfx3d_compose_cursor(mach64_gfx3d_t *g, const gfx3d_cursor_t *cursor, int y, uint32_t *line, int left, int right);
void mach64_gfx3d_compose_overlay(mach64_gfx3d_t *g, const gfx3d_overlay_t *overlay, int y, uint32_t *line, int left, int right);
void mach64_gfx3d_spans(mach64_gfx3d_t *g, const gfx3d_state_t *st, const gfx3d_fixed_span_t *spans, unsigned int count,
                        gfx3d_dither_carry_t *carry);
/* Before a triangle's state is made: the copies of its AGP textures start anew. */
void mach64_gfx3d_begin(mach64_gfx3d_t *g);
/* Puts a texture whose levels' offsets are from AGP_BASE, base, and size bytes long each in AGP memory: the GART's pages,
   or a copy where one is not plain memory. */
void mach64_gfx3d_agp(mach64_gfx3d_t *g, uint32_t base, const uint32_t *size, gfx3d_texture_t *t);
/* The triangles drawn so far. */
uint64_t         mach64_gfx3d_triangles(const mach64_gfx3d_t *g);
/* How the pipeline's software backend draws spans: the "recompiler" option, which MACH64_JIT (0, 1 or verify)
   overrides. */
gfx3d_jit_mode_t mach64_gfx3d_jit_mode(const mach64_t *mach64);
/* Puts every triangle drawn into video memory. */
void mach64_gfx3d_synchronize(mach64_gfx3d_t *g);
/* The engine is idle to the guest, which may change the textures it drew with: triangles that have yet to read theirs
   are drawn. */
void mach64_gfx3d_idle(mach64_gfx3d_t *g);
/* Whether triangles drawn wait outside video memory. */
int  mach64_gfx3d_holds(const mach64_gfx3d_t *g);
void mach64_gfx3d_access(mach64_gfx3d_t *g, uint32_t addr, uint32_t size);
void mach64_gfx3d_written(mach64_gfx3d_t *g, uint32_t addr, uint32_t size);

/* Before anything but the triangle pipeline reads or writes size bytes of video memory at addr, on any thread: the
   triangles drawn over them are put there first. */
static inline void
mach64_vram_access(mach64_t *mach64, uint32_t addr, uint32_t size)
{
    if (mach64->gfx3d)
        mach64_gfx3d_access(mach64->gfx3d, addr & mach64->vram_mask, size);
}

/* After it wrote them. */
static inline void
mach64_vram_written(mach64_t *mach64, uint32_t addr, uint32_t size)
{
    if (mach64->gfx3d)
        mach64_gfx3d_written(mach64->gfx3d, addr & mach64->vram_mask, size);
}

/* The same of all of video memory, for an access whose addresses are not known. After mach64_vram_access_all nothing
   is held, and the thread that draws need not tell of what it writes before it draws again. */
static inline void
mach64_vram_access_all(mach64_t *mach64)
{
    mach64_vram_access(mach64, 0, mach64->vram_mask + 1);
}

static inline void
mach64_vram_written_all(mach64_t *mach64)
{
    mach64_vram_written(mach64, 0, mach64->vram_mask + 1);
}

/* DP_MIX's mixes 0-Fh as raster operations of S and D (RRG 3-35). */
static inline uint8_t
mach64_mix_rop(int mix)
{
    static const uint8_t rops[16] = { 0x55, 0x00, 0xff, 0xaa, 0x33, 0x66, 0x99, 0xcc, 0x77, 0xbb, 0xdd, 0xee, 0x88, 0x44, 0x22, 0x11 };

    return rops[mix & 15];
}

/* The engine reads as idle to the guest. */
static inline void
mach64_vram_idle(mach64_t *mach64)
{
    if (mach64->gfx3d)
        mach64_gfx3d_idle(mach64->gfx3d);
}

/*
 * YUV to RGB, U and V about 80h (PRG-215R3 8-7, CCIR-601). At 9300 K
 * R = 9Y/8 + 25V/16 - 218, G = 9Y/8 - 13V/16 - 25U/64 + 136 and
 * B = 9Y/8 + 2U - 274; red at 6500 K is R = 9Y/8 + 25V/8 - 418. The
 * overlay's SCALE_Y2R_TEMP and the draw engine's DP_CONVERSION_TEMP pick:
 * clear, red at 6500 K with green and blue at 9300 K; set, all at 9300 K.
 * Here in 64ths, rounded down; the guide does not say how the chip rounds.
 */
static inline const gfx3d_yuv_matrix_t *
mach64_y2r(int all_9300)
{
    static const gfx3d_yuv_matrix_t y2r[2] = {
        { .coef = { { 72, 0, 200 }, { 72, -25, -52 }, { 72, 128, 0 } }, .offset = { -418 * 64, 136 * 64, -274 * 64 }, .shift = 6 },
        { .coef = { { 72, 0, 100 }, { 72, -25, -52 }, { 72, 128, 0 } }, .offset = { -218 * 64, 136 * 64, -274 * 64 }, .shift = 6 }
    };

    return &y2r[all_9300 != 0];
}

/* RGB888 of a pixel by mach64_y2r(), for the overlay and the scaler. */
static inline uint32_t
mach64_y2r_rgb(int all_9300, int y, int u, int v)
{
    const gfx3d_yuv_matrix_t *m   = mach64_y2r(all_9300);
    uint32_t                  rgb = 0;

    for (int c = 0; c < 3; c++) {
        const int sum = m->coef[c][0] * y + m->coef[c][1] * u + m->coef[c][2] * v + m->offset[c];
        const int x   = (sum < 0) ? 0 : (sum >> m->shift);

        rgb |= (uint32_t) ((x > 255) ? 255 : x) << (16 - 8 * c);
    }
    return rgb;
}

/* The 3D engine's registers (vid_ati_mach64_3d.c). */
int              mach64_3d_read(mach64_t *mach64, uint32_t addr, uint32_t *val);
int              mach64_3d_write(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type);

/* The Rage Pro's setup engine (vid_ati_mach64_3d.c). reg is the dword index
   of the block 1 register, 90h-CFh (VERTEX_1_S at 90h, as 190h in ATI's MM
   index). */
int      mach64_3d_setup_write(mach64_t *mach64, int reg, uint32_t val);
int      mach64_3d_setup_read(mach64_t *mach64, int reg, uint32_t *val);
void     mach64_3d_ragepro_dump(mach64_t *mach64);

/* The 3D Rage Pro's own registers (vid_ati_mach64_ragepro.c). Block 1
   offsets are within the 1K block, 0-3FCh; the writes return 0 for a register
   that is not the Rage Pro's own. */
void     mach64_ragepro_reset(mach64_t *mach64);
int      mach64_ragepro_blk1_write(mach64_t *mach64, uint32_t addr, uint32_t val, int bytes);
int      mach64_ragepro_blk1_read(mach64_t *mach64, uint32_t addr, uint32_t *val);
int      mach64_ragepro_gui_write(mach64_t *mach64, uint32_t addr, uint32_t val, uint32_t type);
void     mach64_ragepro_dump(mach64_t *mach64);

/* The bus master (vid_ati_mach64_bm.c). */
void     mach64_ragepro_gui_master(mach64_t *mach64);
void     mach64_ragepro_system_master(mach64_t *mach64, uint32_t table);
void     mach64_ragepro_gui_copy(mach64_t *mach64, int to_host);
int      mach64_ragepro_bm_enabled(const mach64_t *mach64);

/* The Rage Pro's I2C engine (vid_ati_mach64_i2c.c). */
uint8_t  mach64_ragepro_i2c_readb(mach64_t *mach64, uint32_t reg);
void     mach64_ragepro_i2c_writeb(mach64_t *mach64, uint32_t reg, uint8_t val);

/* The Rage XL's IDCT engine (vid_ati_mach64_idct.c). reg is the byte
   offset in block 1. The writes and the draws reach it through the FIFO. */
mach64_idct_t *mach64_idct_init(void);
void           mach64_idct_close(mach64_idct_t *idct);
void           mach64_idct_reset(mach64_t *mach64);
int            mach64_idct_auth_read(mach64_t *mach64, uint32_t reg, uint32_t *val);
int            mach64_idct_auth_write(mach64_t *mach64, uint32_t reg, uint32_t val);
int            mach64_idct_authenticated(const mach64_t *mach64);
int            mach64_idct_intra(const mach64_t *mach64);
int            mach64_idct_defer(mach64_t *mach64, void *state, unsigned blocks,
                                void (*render)(mach64_t *, const void *));
int            mach64_idct_reg(const mach64_t *mach64, uint32_t reg);
void           mach64_idct_write(mach64_t *mach64, uint32_t reg, uint32_t val);
void           mach64_idct_bm_write(mach64_t *mach64, uint32_t reg, uint32_t val);
void           mach64_idct_end_block(mach64_t *mach64);
void           mach64_idct_draw_begin(mach64_t *mach64, int width, int height);
int            mach64_idct_residual(const mach64_t *mach64, int dx, int dy);
void           mach64_idct_draw_end(mach64_t *mach64);
int            mach64_idct_draw_rows(const mach64_t *mach64);

#ifdef ENABLE_MACH64_LOG
extern int mach64_do_log;

void
mach64_log(const char *fmt, ...);
#else
#    define mach64_log(fmt, ...)
#endif

extern mach64_t* reset_state[2];




/* The IIC and Pro share a descriptor bus master (PRG 8.10). */
static inline int
mach64_has_busmaster(const mach64_t *mach64)
{
    return mach64->chip->busmaster != MACH64_BM_NONE;
}

/* The command FIFO's entries. The II+ has 48, the IIC has 128; the Pro's
   GUI_CNTL CMDFIFO_SIZE_MODE (1:0) makes it 192 (0, the default), 128 or 64
   (the DRI driver's mach64_drv.h), and its Direct3D HAL waits for 128 free
   in GUI_STAT. */
static inline uint32_t
mach64_fifo_depth(const mach64_t *mach64)
{
    if (mach64->chip->fifo == MACH64_FIFO_128)
        return 128;
    if (mach64->chip->fifo == MACH64_FIFO_48)
        return 48;
    switch (mach64->rp.gui_cntl & 3) {
        case 1:
            return 128;
        case 2:
            return 64;
        default:
            return 192;
    }
}

/* MEM_BNDRY (MEM_CNTL 17:16): 0, 256K, 512K or 1M, enabled by
   MEM_BNDRY_EN (bit 18), on the GX and CT (RRG 3-67). The VT's MEM_CNTL
   has no boundary: those bits are its refresh rate and DLL reset
   (VT/RAGE RRG 4-10). */
static inline int
mach64_mem_bndry_en(const mach64_t *mach64)
{
    return mach64->chip->mem_bndry && (mach64->mem_cntl & (1 << 18));
}

static inline uint32_t
mach64_mem_bndry(const mach64_t *mach64)
{
    const uint32_t n = (mach64->mem_cntl >> 16) & 3;

    return n ? (0x20000u << n) : 0;
}

#define READ8(addr, var)                \
    switch ((addr) &3) {                \
        case 0:                         \
            ret = (var) &0xff;          \
            break;                      \
        case 1:                         \
            ret = ((var) >> 8) & 0xff;  \
            break;                      \
        case 2:                         \
            ret = ((var) >> 16) & 0xff; \
            break;                      \
        case 3:                         \
            ret = ((var) >> 24) & 0xff; \
            break;                      \
    }

/* The multimedia peripheral port (MPP_CONFIG ... MPP_DATA, block 0 ECh-FBh;
   the Rage Pro's block 1 has them again at C0h-CFh). Nothing is on the port:
   a transfer is over at once (MPP_BUSY, bit 30, never set) and data reads
   float high. ATI's Rage Pro drivers (ati2vxae, 4.13) write MPP_CONFIG and
   MPP_STROBE_SEQ, read them back and wait for MPP_BUSY to clear. */
static inline uint32_t
mach64_mpp_read(const mach64_t *mach64, int reg)
{
    return (reg == 3) ? 0xffffffff : mach64->mpp[reg];
}

static inline void
mach64_mpp_write(mach64_t *mach64, int reg, uint32_t val, uint32_t mask)
{
    mach64->mpp[reg] = (mach64->mpp[reg] & ~mask) | (val & mask);
    mach64->mpp[0] &= ~0x40000000;
}

/* Block 0's ECh-FBh, a byte at a time. */
static inline uint8_t
mach64_mpp_readb(const mach64_t *mach64, uint32_t addr)
{
    return mach64_mpp_read(mach64, ((addr + 4) & 0x0f) >> 2) >> ((addr & 3) * 8);
}

static inline void
mach64_mpp_writeb(mach64_t *mach64, uint32_t addr, uint8_t val)
{
    const int shift = (addr & 3) * 8;

    mach64_mpp_write(mach64, ((addr + 4) & 0x0f) >> 2, (uint32_t) val << shift, 0xffu << shift);
}

#define WRITE8(addr, var, val)                        \
    switch ((addr) &3) {                              \
        case 0:                                       \
            var = (var & 0xffffff00) | (val);         \
            break;                                    \
        case 1:                                       \
            var = (var & 0xffff00ff) | ((val) << 8);  \
            break;                                    \
        case 2:                                       \
            var = (var & 0xff00ffff) | ((val) << 16); \
            break;                                    \
        case 3:                                       \
            var = (var & 0x00ffffff) | ((val) << 24); \
            break;                                    \
    }

/* The on-chip DAC's comparator is present from CT onward, including
 * Rage Pro/XL/LT Pro. Their BIOS uses it to detect the attached CRT before
 * programming a display mode (LT Pro RRG 4-84). Bit 7 is read-only. */
static inline uint8_t
mach64_dac_cntl_low(mach64_t *mach64)
{
    uint8_t value = mach64->dac_cntl;

    if (mach64->chip->dac == MACH64_DAC_INTERNAL) {
        value &= ~0x80;
        if (svga_in(0x3c2, &mach64->svga) & 0x10)
            value |= 0x80;
    }
    return value;
}

#endif /*VIDEO_ATI_MACH64_H*/
