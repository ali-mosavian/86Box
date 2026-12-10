/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA TNT (NV4).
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

#define NV4_ROM "roms/video/nvidia/nv4/creative-tnt-agp.rom"

/* NV4's PFIFO and PGRAPH, which NV5 to NV15 share. */
const nv_engines_t nv4_engines = {
    .init         = nv_pgraph_init,
    .fifo_reset   = nv_pfifo_reset,
    .fifo_service = nv_pfifo_service,
    .fifo_timer   = nv_pfifo_dma_start,
    .graph_reset  = nv_pgraph_reset,
    .graph_timer  = nv_pgraph_finish_work,
    .graph_vblank = nv_surface_flip_vblank,
    .service      = NULL,
    .close        = NULL
};

/* PMC_INTR_0 on NV4 and NV5: PMEDIA, PFIFO, PGRAPH, the video overlay, PTIMER, PCRTC and PBUS. */
const nv_interrupt_t nv4_pmc_interrupts[] = {
    { 0x10,             0,                 nv_pmedia_pending        },
    { 0x100,            0,                 nv_pfifo_pending         },
    { 0x1000,           0,                 nv_pgraph_pending        },
    { NV10_PVIDEO_IRQ,  0,                 nv_pramdac_video_pending },
    { NV4_PTIMER_IRQ,   NV4_PTIMER_ENABLE, nv_ptimer_pending        },
    { NV4_PCRTC_ENABLE, 0,                 nv_pcrtc_pending         },
    { 0x10000000,       0,                 nv_pbus_pending          },
    { 0,                0,                 NULL                     }
};

/* NV4 BAR0 engines, which NV5 shares. */
const nv_register_block_t *const nv4_bar0[] = {
    &nv_pmc_registers,
    &nv_pbus_registers,
    &nv_pfifo_registers,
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

/* The classes the TNT and the TNT2 share. */
#define NV4_FAMILY_CLASSES                                                                                            \
    &nv_ctx_clip_class, &nv_dvd_class, &nv_m2mf_class, &nv_surface_2d_class, &nv_ctx_rop_class,                       \
        &nv_ctx_pattern_class, &nv1_ctx_pattern_class, &nv_gdi_class, &nv3_gdi_4b_class, &nv_surface_swizzled_class,  \
        &nv_surface_3d_class, &nv_d3d5_class, &nv_d3d6_class, &nv4_d3d0_class, &nv_ctx_chroma_class,                  \
        &nv1_ctx_chroma_class,                                                                                        \
        &nv1_ctx_beta_class, &nv4_line_class, &nv4_triangle_class, &nv4_rect_class, &nv3_surface_destination_class,   \
        &nv3_surface_source_class, &nv3_surface_color_class, &nv3_surface_zeta_class, &nv_blit_class, &nv_iifc_class, \
        &nv_ifc_class, &nv_ctx_beta4_class, &nv_sifc76_class, &nv_sifm_class, &nv1_line_class, &nv1_triangle_class,   \
        &nv1_rect_class, &nv1_blit_class, &nv1_ifc_class, &nv1_sifc_class, &nv1_sifm_class

/* NV4 classes: the shared ones and the TNT's patchcord operations (envytools' pgraph.cc, chipset 4). */
const nv_class_t *const nv4_classes[] = {
    NV4_FAMILY_CLASSES,
    &nv4_op_clip_class,
    &nv4_op_blend_and_class,
    &nv4_op_rop_and_class,
    &nv4_op_chroma_class,
    &nv4_op_srccopy_and_class,
    &nv4_op_srccopy_class,
    &nv4_op_srccopy_premult_class,
    &nv4_op_blend_premult_class,
    NULL
};

/* NV5 classes: the shared ones, and 64h-66h as images, which the TNT2 reuses them for. */
const nv_class_t *const nv5_classes[] = {
    NV4_FAMILY_CLASSES,
    &nv5_iifc64_class,
    &nv5_ifc65_class,
    &nv5_sifc66_class,
    NULL
};

/* The classes the TNT and the TNT2 have, from envytools' hardware test of invalid classes (nv04_pgraph.cc,
   test_invalid_class): NV3's D3D0 48h, which the GeForce2 GTS drops, and the TNT alone the patchcord operations 10h,
   11h, 13h, 15h and 67h. */
const uint8_t nv4_hw_classes[] = { NV4_HW_CLASSES, NV3_TEXTURED_TRIANGLE_CLASS, NV1_OP_CLIP_CLASS,
                                   NV1_OP_BLEND_AND_CLASS, NV1_OP_ROP_AND_CLASS, NV1_OP_CHROMA_CLASS,
                                   NV4_OP_BLEND_PREMULT_CLASS, 0 };
const uint8_t nv5_hw_classes[] = { NV4_HW_CLASSES, NV3_TEXTURED_TRIANGLE_CLASS, 0 };

/* Creative's AGP TNT. Straps (the TNT datasheet's TVD[10:0], NVIDIA's nv4ref.h): 66 MHz bus, subsystem IDs from the
   BIOS, 1024K 2-bank memory 128 bits wide, AGP, 13.5 MHz crystal, no TV, AGP 2x pipelined, which the BIOS turns into
   2x with sideband (bit 10 clear). Strapped for AGP, the chip has an AGP 1.0 capability at 44h, RQ 4, after a power
   management capability at 60h: NVIDIA's resource managers take the bus as AGP only when PCI 61h (PBUS 1861h) is 44h. */
const nv_chip_t nv4_chip = {
    .id                  = 4,
    .pci_device          = 0x0020,
    .pci_revision        = 0x04,
    .pmc_boot            = 0x20044000,
    .pfb_boot            = 0x17,
    .rom                 = NV4_ROM,
    .rom_size            = 0x8000,
    .vram_size           = 0x1000000,
    .bar1_size           = 0x1000000,
    .surface_offset_mask = 0x00fffff0,
    .secondary_ddc       = 0,
    .classes             = nv4_classes,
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
    .pci_status          = 0x0230,
    .pci_pm              = 1,
    .pci_agp_version     = 0x10,
    .pci_agp_status      = 0x04000203,
    .pbus_mirror_size    = 0x100,
    .pbus_intr           = 0x1, /* BUS_ERROR (envytools pbus.xml, NV4:G80) */
    .prom_base           = 0x300000,
    .prom_window         = 0x8000,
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
    .strap                 = 0x5bf,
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
    .fifo_vram_pushbuffer = 0,
    .fifo_reference       = 0,
    .fifo_non_increasing  = 0,
    .fifo_dma_ctl_valid   = 1,
    .fifo_error_status    = 0,
    .fifo_timeslices      = 0,
    .fifo_restore_full    = 0,
    .fifo_ramfc_mask      = 0x1fe,

    /* PGRAPH */
    .graph_ctx_words             = 4,
    .graph_ctx_class_mask        = 0x0303f0ff,
    .graph_current_object        = 0,
    .graph_ctx_control           = 0x170,
    .graph_ctx_user              = 0x174,
    .graph_ctx_current           = 0x160,
    .graph_ctx_cache             = 0x180,
    .graph_ctx_cache_a_mask      = 0x0303f0ff,
    .graph_trap_channel_shift    = 24,
    .graph_trap_subchannel_shift = 13,
    .graph_status                = 0x70c,
    .graph_notify_mask           = 0x00110101,
    .graph_intr_mask             = 0x00011311,
    .graph_dma_pitch             = 0x760,
    .graph_clip_vertex           = 13,
    .graph_busy                  = 0, /* off: see the doc */
    .graph_pipes                 = 2,
    .graph_tmus_per_pipe         = 1,
    .graph_fifo_stage            = 0,
    .graph_flip                  = 0,
    .graph_surface_type_mask     = 3,
    .graph_surface_pitch_mask    = 0x1ff0,
    .graph_surface2d_bound       = 0x01000000,
    .graph_patch_check           = 1,
    .graph_methods               = nv4_methods,
    .graph_debug_mask            = { 0x1337f000, 0x72113101, 0x11d7fff1, 0x11ffff33, 0 },
    .graph_saved                 = nv4_graph_saved,
    .graph_xy_a_mask             = 0xf013ffff,
    .graph_volatile_debug        = 2,
    .graph_volatile_enable       = NV4_PGRAPH_DEBUG_2_VOLATILE_RESET,
    .graph_volatile_valid        = 0xf0000000,
    .graph_debug_0_resets        = 1,
    .graph_surface_limit_reset   = 0x80ffffff,
    .graph_fifo_access_reset     = 1,
    .graph_m2mf_fault_notify     = 0,
    .graph_m2mf_format_reserved  = 0xf8,
    .graph_2d_formats            = 1,
    .graph_2d_rop3               = 1,
    .graph_hw_classes            = nv4_hw_classes,
    .graph_error_intr            = NV4_PGRAPH_NOTIFY,
    .graph_nv1_chroma            = 0x57,
    .graph_state_check           = NV4_PGRAPH_DEBUG_3_STATE_CHECK,
    .graph_notify_values         = 1,
    .graph_sifm_format_mask      = 7,
    .graph_surface3d_53_only     = 1,
    .tiling                      = 0,
    .celsius                     = 0,
    .celsius_blend_mask          = 0,
};

static void *
nv4_init(const device_t *info)
{
    return nv_device_init(info, &nv4_chip);
}

static int
nv4_available(void)
{
    return rom_present(NV4_ROM);
}

const device_t nv4_creative_tnt_device = {
    .name          = "Creative Graphics Blaster RIVA TNT (CT6710)",
    .internal_name = "nv4_creative_tnt",
    .flags         = DEVICE_AGP,
    .init          = nv4_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv4_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw
};
