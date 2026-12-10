/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA TNT2 (NV5).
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

#define NV5_ROM "roms/video/nvidia/nv5/asus-v3800-ultra.rom"

/* ASUS's AGP-V3800 Ultra. Straps (the RIVA TNT2 datasheet 0.24, section 12: TVD[10:0] and MPD[6:4], a layout of its
   own): normal PCI address pinout, subsystem IDs from the BIOS (ROM 54h), memory type 0 (64 Mbit 2Mx32, 4 banks: the
   BIOS's table at ROM 4EAh gives PFB_BOOT_0 24h, 32 MB 128 bits wide), 13.5 MHz crystal, no TV,
   AGP 1x/2x/4x with sideband, device ID bits 1:0 = 1 (0029h), a 32 MB BAR1, and bit 15, which must strap high. The
   BIOS's init script only sets OVERWRITE (bit 31). The datasheet's configuration space: CAP_PTR 60h, power
   management chained to an AGP 2.0 capability at 44h, RQ 32, the rates and sideband from the straps. STATUS is a
   TNT2 Ultra's (revision 11h) as Linux's lspci shows it: capability list, 66 MHz, fast back-to-back, medium DEVSEL. */
const nv_chip_t nv5_chip = {
    .id                  = 5,
    .pci_device          = 0x0029,
    .pci_revision        = 0x11,
    .pmc_boot            = 0x20114000,
    .pfb_boot            = 0x14,
    .rom                 = NV5_ROM,
    .rom_size            = 0x10000,
    .vram_size           = 0x2000000,
    .bar1_size           = 0x2000000,
    .surface_offset_mask = 0x01fffff0,
    .secondary_ddc       = 1,
    .classes             = nv5_classes,
    .bar0                = nv4_bar0,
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
    .pci_agp_status      = 0x1f000207,
    .pbus_mirror_size    = 0x100,
    .pbus_intr           = 0x1,
    .prom_base           = 0x300000,
    .prom_window         = 0x10000,
    .bar1_ramin          = 0,
    .bar0_lanes          = 0,
    .kept                = nv4_kept,
    .bar0_clear_on_write = NULL,
    .vga_aliases         = nv4_vga_aliases,

    /* Master control, straps, timer and memory */
    .pmc_interrupts        = nv4_pmc_interrupts,
    .pmc_soft_intr         = 1,
    .pmc_enable_reset      = 0,
    .pmc_resets            = 1,
    .strap                 = 0xd783,
    .strap_override        = 1,
    .ptimer_memory_clock   = 0,
    .ptimer_ungated        = 0,
    .ptimer_wake_on_enable = 0,
    .ptimer_divider        = 0,
    .ptimer_multiplier     = 0,
    .pfb_config_reset      = 0,
    .pfb_cstatus           = 0,
    .pfb_boot_writable     = 1,
    .pfb_refctrl           = 0,
    .pfb_wr_prot           = 0,
    .pfb_scramble          = 1,

    /* Display */
    .crtc_lock              = NV_CRTC_LOCK_CR1F,
    .vga_ramin_window       = 1,
    .crtc_attribute_state   = 1,
    .crtc_timing_extensions = 1,
    .ddc                    = 1,
    .vga_bank_planar_32k    = 1,
    .rma_in                 = nv4_rma_in,
    .rma_out                = nv4_rma_out,
    .pcrtc_config_mask      = 7,
    .pll_reset              = { 0, 0, 0, 0 },
    .pll_select_vpll        = 0,
    .pll_locked             = 0x80000000, /* VPLL (bit 31): see nvidia-nv4.md */
    .pramdac_general        = 0x11131113,
    .pramdac_test_control   = 0x00011000,
    .pramdac_video_intr     = 1,
    .flat_panel             = 0,
    .cursor                 = 0,
    .cursor_ramin           = 0,
    .cursor_crtc            = 1,
    .cursor_argb            = 0,
    .pvideo                 = &nv4_pvideo,
    .trace_registers        = NULL,

    /* PFIFO */
    .fifo_channels        = 16,
    .fifo_vram_pushbuffer = 1,
    .fifo_reference       = 0,
    .fifo_non_increasing  = 0,
    .fifo_dma_ctl_valid   = 1,
    .fifo_error_status    = 0,
    .fifo_timeslices      = 0,
    .fifo_restore_full    = 0,
    .fifo_ramfc_mask      = 0x1fe,

    /* PGRAPH */
    .graph_ctx_words             = 4,
    .graph_ctx_class_mask        = 0x7f73f0ff,
    .graph_current_object        = 0,
    .graph_ctx_control           = 0x170,
    .graph_ctx_user              = 0x174,
    .graph_ctx_current           = 0x160,
    .graph_ctx_cache             = 0x180,
    .graph_ctx_cache_a_mask      = 0x7f73f0ff,
    .graph_trap_channel_shift    = 24,
    .graph_trap_subchannel_shift = 13,
    .graph_status                = 0x70c,
    .graph_notify_mask           = 0x00110101,
    .graph_intr_mask             = 0x00011311,
    .graph_dma_pitch             = 0x760,
    .graph_clip_vertex           = 13,
    .graph_oclip_valid_29        = 1,
    .graph_busy                  = 0, /* off: see the doc */
    .graph_pipes                 = 2,
    .graph_tmus_per_pipe         = 1,
    .graph_fifo_stage            = 0,
    .graph_flip                  = 0,
    .graph_surface_type_mask     = 3,
    .graph_surface_pitch_mask    = 0x1ff0,
    .graph_surface2d_bound       = 0x03000000,
    .graph_patch_check           = 1,
    .graph_methods               = nv5_methods,
    .graph_debug_mask            = { 0x1337f000, 0xf2ffb701, 0x11d7fff1, 0xfbffff73, 0 },
    .graph_saved                 = nv4_graph_saved,
    .graph_xy_a_mask             = 0xf013ffff,
    .graph_volatile_debug        = 2,
    .graph_volatile_enable       = NV4_PGRAPH_DEBUG_2_VOLATILE_RESET,
    .graph_volatile_valid        = 0xf0000000,
    .graph_debug_0_resets        = 1,
    .graph_bind_stores_first     = 1,
    .graph_surface_limit_reset   = 0x81ffffff,
    .graph_fifo_access_reset     = 1,
    .graph_m2mf_fault_notify     = 0,
    .graph_m2mf_format_reserved  = 0xfffff8f8,
    .graph_2d_formats            = 1,
    .graph_2d_rop3               = 1,
    .graph_hw_classes            = nv5_hw_classes,
    .graph_error_intr            = NV4_PGRAPH_NOTIFY,
    .graph_nv1_chroma            = 0x57,
    .graph_state_check           = NV4_PGRAPH_DEBUG_3_STATE_CHECK,
    .graph_notify_values         = 1,
    .graph_sifm_format_mask      = 7,
    .graph_gdi_context_format    = 1,
    .graph_dma_fault_skip        = NV_DMA_FAULT_SKIP_NULL | NV_DMA_FAULT_SKIP_WRONG,
    .tiling                      = 0,
    .celsius                     = 0,
    .celsius_blend_mask          = 0,
};

static void *
nv5_init(const device_t *info)
{
    return nv_device_init(info, &nv5_chip);
}

static int
nv5_available(void)
{
    return rom_present(NV5_ROM);
}

const device_t nv5_asus_v3800_ultra_device = {
    .name          = "ASUS AGP-V3800 Ultra Deluxe (RIVA TNT2 Ultra)",
    .internal_name = "nv5_asus_v3800_ultra",
    .flags         = DEVICE_AGP,
    .init          = nv5_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv5_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
