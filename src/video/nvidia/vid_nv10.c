/*
 * 86Box NVIDIA GeForce 256 (NV10).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include "vid_nv.h"

#define NV10_ROM "roms/video/nvidia/nv10/asus-v6600-sdram.rom"

/* NV10 BAR0 engines, which NV15 shares. */
const nv_register_block_t *const nv10_bar0[] = {
    &nv_pmc_registers,
    &nv_pbus_registers,
    &nv_pfifo_registers,
    &nv10_pvideo_registers,
    &nv_ptimer_registers,
    &nv_pfb_registers,
    &nv_pextdev_registers,
    &nv_pgraph_registers,
    &nv_pcrtc_registers,
    &nv_pramdac_registers,
    &nv_ramin_registers,
    &nv_pfifo_user_registers,
    NULL
};

/* NV10 classes. */
static const nv_class_t *const nv10_classes[] = {
    &nv_ctx_clip_class,
    &nv_dvd_class,
    &nv_m2mf_class,
    &nv_surface_2d_class,
    &nv_ctx_rop_class,
    &nv_ctx_pattern_class,
    &nv10_gdi_class,
    &nv_surface_swizzled_class,
    &nv_surface_3d_class,
    &nv_d3d5_class,
    &nv_d3d6_class,
    &nv10_celsius_class,
    &nv_ctx_chroma_class,
    &nv10_line_class,
    &nv10_triangle_class,
    &nv10_rect_class,
    &nv10_blit_class,
    &nv_iifc_class,
    &nv10_ifc_class,
    &nv10_surface_2d_class,
    &nv10_iifc64_class,
    &nv10_ifc65_class,
    &nv10_sifc66_class,
    &nv_ctx_beta4_class,
    &nv_sifc76_class,
    &nv_sifm_class,
    &nv10_tfc_class,
    &nv10_dvd_class,
    &nv10_sifm89_class,
    &nv10_ifc8a_class,
    &nv10_surface_3d_class,
    NULL
};

static const nv_chip_t nv10_chip = {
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
    .pci_subsystem_alias = 0,
    .pci_rom_shadow      = 1,
    .pci_status          = 0x02b0,
    .pci_pm              = 1,
    .pci_agp_version     = 0x20,
    .pci_agp_status      = 0x1f000017,
    .pbus_mirror_size    = 0x100,
    .pbus_post           = 1,
    .pbus_intr           = 0,
    .prom_base           = 0x300000,
    .prom_window         = 0x10000,
    .bar1_ramin          = 0,
    .bar0_lanes          = 0,
    .bar0_clear_on_write = NULL,
    .vga_aliases         = nv4_vga_aliases,

    /* Master control, straps, timer and memory */
    .pmc_interrupts        = nv4_pmc_interrupts,
    .pmc_soft_intr         = 0,
    .pmc_intr_line         = 0,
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

    /* Display */
    .crtc_lock              = 0,
    .crtc_timing_extensions = 0,
    .ddc                    = 1,
    .rma_in                 = nv4_rma_in,
    .rma_out                = nv4_rma_out,
    .pcrtc_config_mask      = 3,
    .crystal                = 13500000,
    .pll_reset              = { 0, 0, 0, 0 },
    .pll_select_vpll        = 0,
    .pramdac_general        = 0x201f1130,
    .pramdac_video_intr     = 0,
    .flat_panel             = 1,
    .cursor                 = 1,
    .cursor_ramin           = 0,
    .cursor_argb            = 0,
    .pvideo                 = 1,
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
    .graph_saved_words           = 1,
    .graph_trap_channel_shift    = 20,
    .graph_trap_subchannel_shift = 16,
    .graph_status                = 0x710,
    .graph_notify_mask           = 0x73110101,
    .graph_intr_mask             = 0x01113711,
    .graph_dma_pitch             = 0x770,
    .graph_color_registers       = 1,
    .graph_busy                  = 1,
    .graph_fifo_stage            = 1,
    .graph_flip                  = 0,
    .graph_surface_type_mask     = 3,
    .graph_surface_pitch_mask    = 0xfff0,
    .graph_surface2d_bound       = 0x02000000,
    .graph_m2mf_fault_notify     = 1,
    .graph_2d_formats            = 1,
    .graph_2d_rop3               = 1,
    .tiling                      = 1,
    .celsius                     = 1,
    .celsius_blend_mask          = 0xfff,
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
