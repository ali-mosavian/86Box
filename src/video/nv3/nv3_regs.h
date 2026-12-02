/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

/* NV3 (RIVA 128) register offsets in BAR0. Unit-local offsets are relative to the unit base. */

#ifndef DOSBOX_NV3_REGS_H
#define DOSBOX_NV3_REGS_H

#include <stdint.h>

namespace Nv3 {

/* BAR0 unit ranges */
const uint32_t PMC_BASE      = 0x000000;
const uint32_t PBUS_BASE     = 0x001000;
const uint32_t PFIFO_BASE    = 0x002000;
const uint32_t PFIFO_END     = 0x004000;
const uint32_t PRM_BASE      = 0x004000;
const uint32_t PRMA_BASE     = 0x007000;
const uint32_t PTIMER_BASE   = 0x009000;
const uint32_t PRMFB_BASE    = 0x0A0000;
const uint32_t PRMFB_END     = 0x0C0000;
const uint32_t PRMVIO_BASE   = 0x0C0000;
const uint32_t PFB_BASE      = 0x100000;
const uint32_t PEXTDEV_BASE  = 0x101000;
const uint32_t PROM_BASE     = 0x110000;
const uint32_t PROM_END      = 0x120000;
const uint32_t PME_BASE      = 0x200000;
const uint32_t PGRAPH_BASE   = 0x400000;
const uint32_t PGRAPH_END    = 0x402000;
const uint32_t PRMCIO_BASE   = 0x601000;
const uint32_t PRAMDAC_BASE  = 0x680000;
const uint32_t PRMDIO_BASE   = 0x681000;
const uint32_t USER_BASE     = 0x800000;
const uint32_t RAMIN_IN_BAR1 = 0xC00000;

/* PMC */
const uint32_t PMC_BOOT_0        = 0x000;
const uint32_t PMC_INTR_0        = 0x100;
const uint32_t PMC_INTR_EN_0     = 0x140;
const uint32_t PMC_INTR_LINE     = 0x160;
const uint32_t PMC_ENABLE        = 0x200;
const uint32_t PMC_INTR_PMEDIA   = 1u << 4;
const uint32_t PMC_INTR_PFIFO    = 1u << 8;
const uint32_t PMC_INTR_PGRAPH   = 1u << 12;
const uint32_t PMC_INTR_PDMA     = 1u << 13;
const uint32_t PMC_INTR_PVIDEO   = 1u << 16;
const uint32_t PMC_INTR_PTIMER   = 1u << 20;
const uint32_t PMC_INTR_VBLANK   = 1u << 24;
const uint32_t PMC_INTR_PBUS     = 1u << 28;
const uint32_t PMC_INTR_SOFT     = 1u << 31;
const uint32_t PMC_ENABLE_PFIFO  = 1u << 8;
const uint32_t PMC_ENABLE_PGRAPH = 1u << 12;

/* PBUS */
const uint32_t PBUS_INTR    = 0x100;
const uint32_t PBUS_INTR_EN = 0x140;
const uint32_t PBUS_PCI     = 0x800; /* configuration space mirror, 0x100 bytes */

/* PRMA (MMIO view of the real mode access window) and RMA (port 0x3D0 view) */
const uint32_t PRMA_SIG      = 0x2B16D065u;
const uint32_t RMA_SIG       = 0x00;
const uint32_t RMA_ADDR      = 0x04;
const uint32_t RMA_DATA      = 0x08;
const uint32_t RMA_DATA_PART = 0x0C;
const uint32_t RMA_DATA_INC  = 0x10;
const uint32_t RMA_PART_INC  = 0x14;

/* PTIMER */
const uint32_t PTIMER_INTR      = 0x100;
const uint32_t PTIMER_INTR_EN   = 0x140;
const uint32_t PTIMER_CLOCK_DIV = 0x200;
const uint32_t PTIMER_CLOCK_MUL = 0x210;
const uint32_t PTIMER_TIME_LOW  = 0x400;
const uint32_t PTIMER_TIME_HIGH = 0x410;
const uint32_t PTIMER_ALARM     = 0x420;

/* PFB */
const uint32_t PFB_BOOT_0   = 0x000;
const uint32_t PFB_DEBUG_0  = 0x080;
const uint32_t PFB_CONFIG_0 = 0x200;
const uint32_t PFB_CONFIG_1 = 0x204;

/* PFIFO */
const uint32_t PFIFO_WAIT_RETRY       = 0x040;
const uint32_t PFIFO_CACHE_ERROR      = 0x080;
const uint32_t PFIFO_INTR_0           = 0x100;
const uint32_t PFIFO_INTR_EN_0        = 0x140;
const uint32_t PFIFO_CONFIG_0         = 0x200;
const uint32_t PFIFO_RAMHT            = 0x210;
const uint32_t PFIFO_RAMFC            = 0x214;
const uint32_t PFIFO_RAMRO            = 0x218;
const uint32_t PFIFO_RUNOUT_STATUS    = 0x400;
const uint32_t PFIFO_RUNOUT_PUT       = 0x410;
const uint32_t PFIFO_RUNOUT_GET       = 0x420;
const uint32_t PFIFO_CACHES           = 0x500;
const uint32_t PFIFO_DEVICE           = 0x800;
const uint32_t PFIFO_CACHE0_PUSH0     = 0x1000;
const uint32_t PFIFO_CACHE0_PUSH1     = 0x1004;
const uint32_t PFIFO_CACHE0_PUT       = 0x1010;
const uint32_t PFIFO_CACHE0_STATUS    = 0x1014;
const uint32_t PFIFO_CACHE0_PULL0     = 0x1040;
const uint32_t PFIFO_CACHE0_GET       = 0x1070;
const uint32_t PFIFO_CACHE0_CTX       = 0x1080;
const uint32_t PFIFO_CACHE0_ADDR      = 0x1100;
const uint32_t PFIFO_CACHE0_DATA      = 0x1104;
const uint32_t PFIFO_CACHE1_PUSH0     = 0x1200;
const uint32_t PFIFO_CACHE1_PUSH1     = 0x1204;
const uint32_t PFIFO_CACHE1_PUT       = 0x1210;
const uint32_t PFIFO_CACHE1_STATUS    = 0x1214;
const uint32_t PFIFO_CACHE1_DMA_ST    = 0x1218;
const uint32_t PFIFO_CACHE1_DMA_CTRL  = 0x1220;
const uint32_t PFIFO_CACHE1_DMA_COUNT = 0x1224;
const uint32_t PFIFO_CACHE1_DMA_GET   = 0x1228;
const uint32_t PFIFO_CACHE1_DMA_TGT   = 0x122C;
const uint32_t PFIFO_CACHE1_TLB_TAG   = 0x1230;
const uint32_t PFIFO_CACHE1_TLB_PTE   = 0x1234;
const uint32_t PFIFO_CACHE1_PT_INST   = 0x1238;
const uint32_t PFIFO_CACHE1_PULL0     = 0x1240;
const uint32_t PFIFO_CACHE1_PULL1     = 0x1250;
const uint32_t PFIFO_CACHE1_GET       = 0x1270;
const uint32_t PFIFO_CACHE1_CTX       = 0x1280; /* + subchannel * 0x10 */
const uint32_t PFIFO_CACHE1_ENTRIES   = 0x1300; /* NV3: 32 entries of {addr, data} */
const uint32_t PFIFO_CACHE1_ENT_ZX    = 0x1400; /* NV3T: 64 entries */

const uint32_t PFIFO_INTR_CACHE_ERROR = 1u << 0;
const uint32_t PFIFO_INTR_RUNOUT      = 1u << 4;
const uint32_t PFIFO_INTR_RUNOUT_OVF  = 1u << 8;
const uint32_t PFIFO_INTR_DMA_PUSHER  = 1u << 12;
const uint32_t PFIFO_INTR_DMA_PTE     = 1u << 16;
const uint32_t PFIFO_PULL0_HASH_FAIL  = 1u << 4;
const uint32_t PFIFO_PULL0_SOFTWARE   = 1u << 8;

/* RAMHT object context */
const uint32_t CTX_INSTANCE = 0x0000FFFFu;
const uint32_t CTX_ENGINE   = 1u << 23;

/* PGRAPH, relative to PGRAPH_BASE */
const uint32_t PGRAPH_DEBUG_0         = 0x080;
const uint32_t PGRAPH_DEBUG_1         = 0x084;
const uint32_t PGRAPH_DEBUG_2         = 0x088;
const uint32_t PGRAPH_DEBUG_3         = 0x08C;
const uint32_t PGRAPH_INTR            = 0x100;
const uint32_t PGRAPH_INVALID         = 0x104;
const uint32_t PGRAPH_INTR_EN         = 0x140;
const uint32_t PGRAPH_INVALID_EN      = 0x144;
const uint32_t PGRAPH_CTX_SWITCH      = 0x180;
const uint32_t PGRAPH_CTX_CONTROL     = 0x190;
const uint32_t PGRAPH_CTX_USER        = 0x194;
const uint32_t PGRAPH_CTX_CACHE       = 0x1A0;
const uint32_t PGRAPH_VTX_X           = 0x400;
const uint32_t PGRAPH_VTX_Y           = 0x480;
const uint32_t PGRAPH_X_MISC          = 0x500;
const uint32_t PGRAPH_Y_MISC          = 0x504;
const uint32_t PGRAPH_VALID           = 0x508;
const uint32_t PGRAPH_MISC32_0        = 0x50C;
const uint32_t PGRAPH_MISC24_0        = 0x510;
const uint32_t PGRAPH_XY_MISC_0       = 0x514;
const uint32_t PGRAPH_XY_MISC_1       = 0x518;
const uint32_t PGRAPH_XY_MISC_3       = 0x520;
const uint32_t PGRAPH_XY_CLIP         = 0x524;
const uint32_t PGRAPH_ICLIP_XMAX      = 0x534;
const uint32_t PGRAPH_ICLIP_YMAX      = 0x538;
const uint32_t PGRAPH_UCLIP_XMIN      = 0x53C;
const uint32_t PGRAPH_UCLIP_YMIN      = 0x540;
const uint32_t PGRAPH_UCLIP_XMAX      = 0x544;
const uint32_t PGRAPH_UCLIP_YMAX      = 0x548;
const uint32_t PGRAPH_MISC32_1        = 0x54C;
const uint32_t PGRAPH_SRC_CANVAS_MIN  = 0x550;
const uint32_t PGRAPH_SRC_CANVAS_MAX  = 0x554;
const uint32_t PGRAPH_DST_CANVAS_MIN  = 0x558;
const uint32_t PGRAPH_DST_CANVAS_MAX  = 0x55C;
const uint32_t PGRAPH_OCLIP_XMIN      = 0x560;
const uint32_t PGRAPH_OCLIP_YMIN      = 0x564;
const uint32_t PGRAPH_OCLIP_XMAX      = 0x568;
const uint32_t PGRAPH_OCLIP_YMAX      = 0x56C;
const uint32_t PGRAPH_MISC24_1        = 0x570;
const uint32_t PGRAPH_VTX_Z           = 0x580;
const uint32_t PGRAPH_TLV_XY          = 0x5C0;
const uint32_t PGRAPH_TLV_UV          = 0x5C4;
const uint32_t PGRAPH_TLV_Z           = 0x5C8;
const uint32_t PGRAPH_TLV_COLOR       = 0x5CC;
const uint32_t PGRAPH_TLV_FOG_TRI     = 0x5D0;
const uint32_t PGRAPH_TLV_RHW         = 0x5D4;
const uint32_t PGRAPH_PATT_MONO_RGB0  = 0x600;
const uint32_t PGRAPH_PATT_MONO_A0    = 0x604;
const uint32_t PGRAPH_PATT_MONO_RGB1  = 0x608;
const uint32_t PGRAPH_PATT_MONO_A1    = 0x60C;
const uint32_t PGRAPH_PATT_MONO_BMP0  = 0x610;
const uint32_t PGRAPH_PATT_MONO_BMP1  = 0x614;
const uint32_t PGRAPH_PATTERN_SHAPE   = 0x618;
const uint32_t PGRAPH_BITMAP_COLOR_0  = 0x61C;
const uint32_t PGRAPH_ROP             = 0x624;
const uint32_t PGRAPH_PLANE           = 0x628;
const uint32_t PGRAPH_CHROMA          = 0x62C;
const uint32_t PGRAPH_SURF_OFFSET     = 0x630;
const uint32_t PGRAPH_BETA            = 0x640;
const uint32_t PGRAPH_D3D0_CONFIG     = 0x644;
const uint32_t PGRAPH_SURF_PITCH      = 0x650;
const uint32_t PGRAPH_CTX_SWITCH_B    = 0x680;
const uint32_t PGRAPH_NOTIFY          = 0x684;
const uint32_t PGRAPH_CTX_SWITCH_I    = 0x688;
const uint32_t PGRAPH_CTX_SWITCH_C    = 0x68C;
const uint32_t PGRAPH_CLIPRECT_MIN0   = 0x690;
const uint32_t PGRAPH_CLIPRECT_MAX0   = 0x694;
const uint32_t PGRAPH_CLIPRECT_CTRL   = 0x6A0;
const uint32_t PGRAPH_FIFO            = 0x6A4;
const uint32_t PGRAPH_SURF_FORMAT     = 0x6A8;
const uint32_t PGRAPH_STATUS          = 0x6B0;
const uint32_t PGRAPH_STATUS_BUSY     = 1u << 0;
const uint32_t PGRAPH_STATUS_M2MF     = 1u << 4;
const uint32_t PGRAPH_STATUS_NOTIFY   = 1u << 8;
const uint32_t PGRAPH_STATUS_DMA      = 1u << 16;
const uint32_t PGRAPH_TRAPPED_ADDR    = 0x6B4;
const uint32_t PGRAPH_TRAPPED_DATA    = 0x6B8;
const uint32_t PGRAPH_TRAPPED_INST    = 0x6BC;
const uint32_t PGRAPH_D3D0_ALPHA      = 0x6C8;
const uint32_t PGRAPH_DMA_INTR        = 0x1100;
const uint32_t PGRAPH_DMA_INTR_EN     = 0x1140;
const uint32_t PGRAPH_DMA_CONTINUE    = 0x1200;
const uint32_t PGRAPH_DMA_FLAGS       = 0x1210;
const uint32_t PGRAPH_DMA_LIMIT       = 0x1220;
const uint32_t PGRAPH_DMA_PTE         = 0x1230;
const uint32_t PGRAPH_DMA_PTE_TAG     = 0x1240;
const uint32_t PGRAPH_DMA_VIRT_ADJ    = 0x1250;
const uint32_t PGRAPH_DMA_PHYS        = 0x1260;
const uint32_t PGRAPH_DMA_BYTES       = 0x1270;
const uint32_t PGRAPH_DMA_INST        = 0x1280;
const uint32_t PGRAPH_M2MF_LINE_COUNT = 0x1290;
const uint32_t PGRAPH_DMA_LIN_LIMIT   = 0x1400;
const uint32_t PGRAPH_DMA_OFFSET      = 0x1800; /* 3 registers, 0x10 apart */
const uint32_t PGRAPH_DMA_PITCH       = 0x1830;
const uint32_t PGRAPH_M2MF_FORMAT     = 0x1840;

const uint32_t PGRAPH_INTR_INVALID     = 1u << 0;
const uint32_t PGRAPH_INTR_CTX_SWITCH  = 1u << 4;
const uint32_t PGRAPH_INTR_VBLANK      = 1u << 8;
const uint32_t PGRAPH_INTR_XY_RANGE    = 1u << 12;
const uint32_t PGRAPH_INTR_MISSING     = 1u << 16;
const uint32_t PGRAPH_INTR_FORMAT      = 1u << 20;
const uint32_t PGRAPH_INTR_CLIP_SW     = 1u << 24;
const uint32_t PGRAPH_INTR_NOTIFY      = 1u << 28;
const uint32_t PGRAPH_INVALID_METHOD   = 1u << 0;
const uint32_t PGRAPH_INVALID_DATA     = 1u << 4;
const uint32_t PGRAPH_INVALID_NOTIFY   = 1u << 8;
const uint32_t PGRAPH_INVALID_DOUBLE   = 1u << 12;
const uint32_t PGRAPH_INVALID_CTXSW_NT = 1u << 16;

/* PRAMDAC, relative to PRAMDAC_BASE */
const uint32_t PRAMDAC_VIDEO_INTR      = 0x100;
const uint32_t PRAMDAC_VIDEO_INTR_EN   = 0x140;
const uint32_t PRAMDAC_CURSOR_POS      = 0x300;
const uint32_t PRAMDAC_NVPLL           = 0x500;
const uint32_t PRAMDAC_MPLL            = 0x504;
const uint32_t PRAMDAC_VPLL            = 0x508;
const uint32_t PRAMDAC_PLL_SELECT      = 0x50C;
const uint32_t PRAMDAC_VPLLB           = 0x578;
const uint32_t PRAMDAC_GENERAL_CONTROL = 0x600;

const uint32_t PLL_SELECT_MPLL_PROG = 1u << 8;
const uint32_t PLL_SELECT_VPLL_PROG = 1u << 16;
const uint32_t GENERAL_CONTROL_565  = 1u << 12;
const uint32_t GENERAL_CONTROL_8BIT = 1u << 20;

/* extended CRTC registers */
const uint8_t CR_REPAINT0  = 0x19;
const uint8_t CR_REPAINT1  = 0x1A;
const uint8_t CR_FIFO_CTRL = 0x1B;
const uint8_t CR_BANK_1D   = 0x1D;
const uint8_t CR_BANK_1E   = 0x1E;
const uint8_t CR_FIFO_WM   = 0x20;
const uint8_t CR_EXTRA     = 0x25;
const uint8_t CR_PIXEL     = 0x28;
const uint8_t CR_HEXTRA    = 0x2D;
const uint8_t CR_CURSOR0   = 0x30;
const uint8_t CR_CURSOR1   = 0x31;
const uint8_t CR_RMA       = 0x38;
const uint8_t CR_I2C_READ  = 0x3E;
const uint8_t CR_I2C_WRITE = 0x3F;

/* the value of SR06 that unlocks the extended CRTC registers */
const uint8_t SR_UNLOCK_VALUE = 0x57;

} // namespace Nv3

#endif
