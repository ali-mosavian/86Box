/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA GeForce 256 (NV10).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV10_ROM "roms/video/nvidia/nv10/asus-v6600-sdram.rom"

/* PMC_INTR_0 on NV10 and NV15: PMEDIA, PFIFO, PGRAPH, the video overlay, PTIMER, PCRTC and PBUS. */
const nv_interrupt_t nv10_pmc_interrupts[] = {
    { 0x10,             0,                  nv_pmedia_pending   },
    { 0x100,            0,                  nv_pfifo_pending    },
    { 0x1000,           0,                  nv_pgraph_pending   },
    { NV10_PVIDEO_IRQ,  NV10_PVIDEO_ENABLE, nv10_pvideo_pending },
    { NV4_PTIMER_IRQ,   NV4_PTIMER_ENABLE,  nv_ptimer_pending   },
    { NV4_PCRTC_ENABLE, 0,                  nv_pcrtc_pending    },
    { 0x10000000,       0,                  nv_pbus_pending     },
    { 0,                0,                  NULL                }
};

/* NV10 BAR0 engines, which NV15 shares. */
const nv_register_block_t *const nv10_bar0[] = {
    &nv_pmc_registers,
    &nv_pbus_registers,
    &nv_pfifo_registers,
    &nv10_pvideo_registers,
    &nv_ptimer_registers,
    &nv_pfb_registers,
    &nv_pextdev_registers,
    &nv_pmedia_registers,
    &nv_prmvga_registers,
    &nv_pgraph_registers,
    &nv_pcrtc_registers,
    &nv_pramdac_registers,
    &nv_ramin_registers,
    &nv_pfifo_user_registers,
    NULL
};

/* The classes the GeForce 256 has (envytools' hardware test of invalid classes, nv04_pgraph.cc test_invalid_class);
   the GeForce2 GTS adds 96h, 9Eh and 9Fh and drops NV3's D3D0 48h. */
#define NV10_HW_CLASSES                                                                                         \
    NV4_HW_CLASSES, NV10_3D_CLASS, NV10_SURFACE_2D_CLASS, NV5_SIFM_CLASS, NV5_SIFM_ALT_CLASS,                   \
        NV10_TEXUPLOAD_ALT_CLASS, NV10_TEXUPLOAD_CLASS, NV10_SURFACE_2D_ALT_CLASS, NV10_3D_ALT_CLASS,           \
        NV10_SIFM_ALT_CLASS, NV10_DVD_SUBPICTURE_CLASS, NV10_SIFM_CLASS, NV10_IFC_CLASS, NV10_SURFACE_3D_CLASS, \
        NV10_TEXTURED_TRIANGLE_CLASS, NV10_MULTITEX_TRIANGLE_CLASS
const uint8_t nv10_hw_classes[] = { NV10_HW_CLASSES, NV3_TEXTURED_TRIANGLE_CLASS, 0 };
const uint8_t nv15_hw_classes[] = { NV10_HW_CLASSES, NV15_3D_CLASS, NV15_SURFACE_SWZ_CLASS, NV15_BLIT_CLASS, 0 };

/* NV10 classes. */
static const nv_class_t *const nv10_classes[] = {
    &nv_ctx_clip_class,
    &nv_dvd_class,
    &nv_m2mf_class,
    &nv_surface_2d_class,
    &nv_ctx_rop_class,
    &nv_ctx_pattern_class,
    &nv1_ctx_pattern_class,
    &nv_gdi_class,
    &nv3_gdi_4b_class,
    &nv_surface_swizzled_class,
    &nv_surface_3d_class,
    &nv_d3d5_class,
    &nv_d3d6_class,
    &nv4_d3d0_class,
    &nv10_d3d5_class,
    &nv10_d3d6_class,
    &nv10_celsius_class,
    &nv_ctx_chroma_class,
    &nv1_ctx_chroma_class,
    &nv10_line_class,
    &nv10_triangle_class,
    &nv10_rect_class,
    &nv1_line_class,
    &nv1_triangle_class,
    &nv1_rect_class,
    &nv1_blit_class,
    &nv1_ifc_class,
    &nv1_sifc_class,
    &nv1_sifm_class,
    &nv3_surface_destination_class,
    &nv3_surface_source_class,
    &nv3_surface_color_class,
    &nv3_surface_zeta_class,
    &nv_blit_class,
    &nv_iifc_class,
    &nv_ifc_class,
    &nv10_surface_2d_class,
    &nv5_iifc64_class,
    &nv5_ifc65_class,
    &nv5_sifc66_class,
    &nv1_ctx_beta_class,
    &nv_ctx_beta4_class,
    &nv_sifc76_class,
    &nv_sifm_class,
    &nv_sifm63_class,
    &nv10_tfc_class,
    &nv10_dvd_class,
    &nv10_sifm89_class,
    &nv10_ifc8a_class,
    &nv10_surface_3d_class,
    NULL
};

const nv_chip_t nv10_chip = {
    .id                  = 0x10,
    .pci_device          = 0x0100,
    .pci_revision        = 0x10,
    .pmc_boot            = 0x01000010,
    .pfb_boot            = 0x1c,
    .rom                 = NV10_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x8000000,
    .surface_offset_mask = 0x07fffff0,
    .secondary_ddc       = 1,
    .classes             = nv10_classes,
    .bar0                = nv10_bar0,
    .engines             = &nv4_engines,

    /* Bus */
    .pci_vendor          = 0x10de,
    .pci_command_mask    = 0x07,
    .pci_latency_timer   = 1,
    .pci_min_grant       = 0,
    .pci_max_latency     = 0,
    .pci_subsystem_alias = 0x40,
    .pci_rom_shadow      = 1,
    .pci_vga_enable      = 1,
    .pci_status          = 0x02b0,
    .pci_pm              = 1,
    .pci_agp_version     = 0x20,
    .pci_agp_status      = 0x1f000017,
    .pbus_mirror_size    = 0x100,
    .pbus_intr           = 0x111, /* BUS_ERROR, GPIO 0 rising and falling (envytools pbus.xml, NV10:NV31) */
    .prom_base           = 0x300000,
    .prom_window         = 0x10000,
    .bar1_ramin          = 0,
    .bar0_lanes          = 0,
    .kept                = nv10_kept,
    .bar0_clear_on_write = NULL,
    .vga_aliases         = nv4_vga_aliases,

    /* Master control, straps, timer and memory */
    .pmc_interrupts        = nv10_pmc_interrupts,
    .pmc_soft_intr         = 1,
    .pmc_enable_reset      = 0,
    .pmc_resets            = 1,
    .strap                 = 0,
    .strap_override        = 1,
    .ptimer_memory_clock   = 0,
    .ptimer_ungated        = 0,
    .ptimer_wake_on_enable = 0,
    .ptimer_divider        = 0,
    .ptimer_multiplier     = 0,
    .pfb_config_reset      = 0,
    .pfb_cstatus           = 1,
    .pfb_refctrl           = 1,
    .pfb_wr_prot           = 1,

    /* Display */
    .crtc_lock              = NV_CRTC_LOCK_CR1F,
    .vga_ramin_window       = 1,
    .crtc_attribute_state   = 1,
    .crtc_timing_extensions = 1,
    .ddc                    = 1,
    .vga_bank_planar_32k    = 1,
    .rma_in                 = nv4_rma_in,
    .rma_out                = nv4_rma_out,
    .pcrtc_gpio             = NV_PCRTC_GPIO_ALIAS,
    .pcrtc_config_mask      = 3,
    .pll_reset              = { 0, 0, 0, 0 },
    .pll_select_vpll        = 0,
    .pll_locked             = 0xe0000000, /* VPLL, MPLL, NVPLL (bits 31-29) */
    .pramdac_general        = 0x201f1130,
    .pramdac_test_control   = 0x00011000,
    .pramdac_video_intr     = 0,
    .flat_panel             = 1,
    .cursor                 = 1,
    .cursor_ramin           = 0,
    .cursor_argb            = 1, /* 71.89 uses it: see nvidia-nv10.md */
    .pvideo                 = &nv10_pvideo,
    .trace_registers        = NULL,

    /* PFIFO */
    .fifo_channels        = 32,
    .fifo_vram_pushbuffer = 1,
    .fifo_reference       = 1,
    .fifo_non_increasing  = 1,
    .fifo_dma_ctl_valid   = 1,
    .fifo_error_status    = 1,
    .fifo_timeslices      = 1,
    .fifo_restore_full    = 1,
    .fifo_ramfc_mask      = 0x1fc,

    /* PGRAPH */
    .graph_ctx_words             = 5,
    .graph_ctx_class_mask        = 0x7f33f0ff,
    .graph_current_object        = 1,
    .graph_ctx_control           = 0x144,
    .graph_ctx_user              = 0x148,
    .graph_ctx_current           = 0x14c,
    .graph_ctx_cache             = 0x160,
    .graph_ctx_cache_a_mask      = 0x7f33f0ff,
    .graph_state3d_mask          = 0x1100ffff,
    .graph_trap_channel_shift    = 20,
    .graph_trap_subchannel_shift = 16,
    .graph_status                = 0x710,
    .graph_notify_mask           = 0x73110101,
    .graph_intr_mask             = 0x01113711,
    .graph_dma_pitch             = 0x770,
    .graph_clip_vertex           = 9,
    .graph_busy                  = 0, /* off: see nvidia-nv10.md */
    .graph_pipes                 = 4,
    .graph_tmus_per_pipe         = 1,
    .graph_fifo_stage            = 1,
    .graph_flip                  = 0,
    .graph_surface_type_mask     = 3,
    .graph_surface_pitch_mask    = 0xfff0,
    .graph_surface2d_bound       = 0x03000000,
    .graph_patch_check           = 0,
    .graph_fifo_access_reset     = 1,
    .graph_m2mf_fault_notify     = 1,
    .graph_m2mf_format_reserved  = 0xfffff8f8,
    .graph_2d_formats            = 1,
    .graph_debug_mask            = { 0, 0xfe11f701, 0xffffffff, 0xfffffc70, 0x00ffffff },
    .graph_saved                 = nv10_graph_saved,
    .graph_xy_a_mask             = 0xf113ffff,
    .graph_volatile_debug        = 3,
    .graph_volatile_enable       = NV10_PGRAPH_DEBUG_3_VOLATILE_RESET,
    .graph_volatile_valid        = 0x50000000,
    .graph_volatile_clip         = 1,
    .graph_debug_1_swapped       = 1,
    .graph_alt_classes           = 1,
    .graph_2d_rop3               = 1,
    .graph_hw_classes            = nv10_hw_classes,
    .graph_methods               = nv10_methods,
    .graph_traps                 = nv10_traps,
    .graph_error_intr            = NV10_PGRAPH_ERROR,
    .graph_nstatus_shift         = 12,
    .graph_nv1_chroma            = 0x17,
    .graph_state_check           = NV10_PGRAPH_DEBUG_3_STATE_CHECK,
    .graph_notify_values         = 3,
    .graph_sifm_format_mask      = 0xf,
    .graph_dma_fault_skip        = NV_DMA_FAULT_SKIP_NULL,
    .tiling                      = 1,
    .celsius                     = 1,
    .celsius_blend_mask          = 0xfff,
    .celsius_short_min_zero      = 1,
    .celsius_line_width_mask     = 0xff,
};

static void *
nv10_init(const device_t *info)
{
    return nv_device_init(info, &nv10_chip);
}

static int
nv10_available(void)
{
    return rom_present(NV10_ROM);
}

const device_t nv10_asus_v6600_device = {
    .name          = "ASUS AGP-V6600 SDRAM (GeForce 256)",
    .internal_name = "nv10_asus_v6600",
    .flags         = DEVICE_AGP,
    .init          = nv10_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv10_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
