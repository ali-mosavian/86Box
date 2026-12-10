/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA RIVA 128 and RIVA 128ZX (NV3).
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

#define NV3_ROM    "roms/video/nvidia/nv3/ver15500._rv"
#define NV3T_ROM   "roms/video/nvidia/nv3/nv3t182b.rom"
#define CT6730_ROM "roms/video/nvidia/nv3/creative-ct6730.vbi"

/* NV3's PFIFO and PGRAPH. */
static const nv_engines_t nv3_engines = {
    .init         = nv3_pgraph_init,
    .fifo_reset   = nv3_pfifo_reset,
    .fifo_service = nv3_pfifo_pull,
    .fifo_timer   = nv3_pfifo_dma_start,
    .graph_reset  = nv3_pgraph_reset,
    .graph_timer  = nv3_pgraph_timer,
    .graph_vblank = nv3_pgraph_vblank,
    .service      = nv3_pgraph_service,
    .close        = NULL
};

/* PMC_INTR_0 on NV3: PME, PFIFO, PGRAPH, PDMA, the video interrupt, PTIMER, the vertical blank PGRAPH raises, and
   PBUS. */
static const nv_interrupt_t nv3_pmc_interrupts[] = {
    { 0x10,       0, nv_pmedia_pending         },
    { 0x100,      0, nv3_pfifo_pending         },
    { 0x1000,     0, nv3_pgraph_pending        },
    { 0x2000,     0, nv3_pgraph_dma_pending    },
    { 0x10000,    0, nv_pramdac_video_pending  },
    { 0x100000,   0, nv_ptimer_pending         },
    { 0x1000000,  0, nv3_pgraph_vblank_pending },
    { 0x10000000, 0, nv_pbus_pending           },
    { 0,          0, NULL                      }
};

/* The registers a write of 1 clears: PBUS, PFIFO, PTIMER, PME and PGRAPH interrupts, PGRAPH_INVALID and the video
   interrupt. */
static const uint32_t nv3_clear_on_write[] = {
    0x1100, 0x2100, 0x9100, 0x200100, 0x400100, 0x400104, 0x401100, 0x680100, 0
};

/* Each of PRMVIO, PRMCIO and PRMDIO reaches every VGA port from 3B0h to 3DFh. */
static const uint32_t nv3_vga_aliases[][2] = {
    { 0x0c03b0, 0x0c03df },
    { 0x6013b0, 0x6013df },
    { 0x6813b0, 0x6813df },
    { 0,        0        }
};

static const nv_register_block_t *const nv3_bar0[] = {
    &nv_pmc_registers,
    &nv_pbus_registers,
    &nv3_pfifo_registers,
    &nv3_prm_registers,
    &nv3_prma_registers,
    &nv_ptimer_registers,
    &nv_prmvga_registers,
    &nv_pfb_registers,
    &nv_pextdev_registers,
    &nv_pmedia_registers,
    &nv3_pgraph_registers,
    &nv_pramdac_registers,
    &nv3_user_registers,
    NULL
};

static const nv_class_t *const nv3_classes[] = {
    &nv3_beta_class, &nv3_rop_class, &nv3_chroma_class, &nv3_plane_class, &nv3_clip_class, &nv3_pattern_class,
    &nv3_rect_class, &nv3_point_class, &nv3_line_class, &nv3_lin_class, &nv3_triangle_class, &nv3_gdi_class,
    &nv3_m2mf_class, &nv3_sifm_class, &nv3_blit_class, &nv3_ifc_class, &nv3_bitmap_class, &nv3_itm_class,
    &nv3_sifc_class, &nv3_d3d0_class, &nv3_zpoint_class, &nv3_surface_class,
    NULL
};

/* What a trace logs as the board closes: PFIFO's interrupt and CACHE1 state, PGRAPH's interrupts, context, VALID,
   notifier and FIFO, the DMA interrupt, and the surfaces. */
static const uint32_t nv3_trace_registers[] = {
    0x2100, 0x2140, 0x3280, 0x3284, 0x3210, 0x3270, 0x3240, 0x400100, 0x400104, 0x400140, 0x400190,
    0x400194, 0x400508, 0x400684, 0x4006a4, 0x401100, 0x400630, 0x400634, 0x400638, 0x40063c, 0x400650, 0x400654,
    0x400658, 0x40065c, 0x4006a8, 0
};

/* What the three boards share; each sets its PCI ID, revision, PMC_BOOT_0, memory, straps and BIOS. */
#define NV3_CHIP                                          \
    .id        = 3,                                       \
    .rom_size  = 0x8000,                                  \
    .bar1_size = 0x1000000,                               \
    .classes   = nv3_classes,                             \
    .bar0      = nv3_bar0,                                \
    .engines   = &nv3_engines,                            \
                                                          \
    .pci_vendor          = 0x12d2,                        \
    .pci_command_mask    = 0x27,                          \
    .pci_latency_timer   = 0,                             \
    .pci_min_grant       = 3,                             \
    .pci_max_latency     = 1,                             \
    .pci_subsystem_alias = 0x40,                          \
    .pci_rom_shadow      = 0,                             \
    .pci_vga_enable      = 0,                             \
    .pbus_mirror_size    = 0x100,                         \
    .pbus_intr           = 1,                             \
    .prom_base           = 0x110000,                      \
    .prom_window         = 0x10000,                       \
    .bar1_ramin          = NV3_BAR1_RAMIN,                \
    .bar0_lanes          = 1,                             \
    .bar0_clear_on_write = nv3_clear_on_write,            \
    .vga_aliases         = nv3_vga_aliases,               \
                                                          \
    .pmc_interrupts        = nv3_pmc_interrupts,          \
    .pmc_soft_intr         = 1,                           \
    .pmc_enable_reset      = 0x11111111,                  \
    .pmc_resets            = 1,                           \
    .strap_override        = 0,                           \
    .ptimer_memory_clock   = 1,                           \
    .ptimer_ungated        = 1,                           \
    .ptimer_wake_on_enable = 1,                           \
    .ptimer_divider        = 8,                           \
    .ptimer_multiplier     = 3,                           \
    .pfb_config_reset      = 0x1114,                      \
    .pfb_cstatus           = 0,                           \
    .pfb_refctrl           = 0,                           \
    .pfb_wr_prot           = 0,                           \
    .pfb_boot_writable     = 1,                           \
                                                          \
    .crtc_lock              = NV_CRTC_LOCK_SR06,          \
    .vga_ramin_window       = 0,                          \
    .crtc_timing_extensions = 1,                          \
    .crtc_scanline          = 1,                          \
    .ddc                    = 1,                          \
    .vga_bank_planar_32k    = 1,                          \
    .rma_in                 = nv3_rma_in,                 \
    .rma_out                = nv3_rma_out,                \
    .pcrtc_config_mask      = 0,                          \
    .core_from_mpll         = 1,                          \
    .pll_reset              = { 0, 0x17e09, 0x23f09, 0 }, \
    .pll_select_vpll        = 1,                          \
    .pramdac_general        = 0x11131113,                 \
    .pramdac_video_intr     = 1,                          \
    .flat_panel             = 0,                          \
    .cursor                 = 0,                          \
    .cursor_ramin           = 1,                          \
    .cursor_argb            = 0,                          \
    .pvideo                 = &nv4_pvideo,                \
    .trace_registers        = nv3_trace_registers,        \
                                                          \
    .graph_pipes         = 1,                             \
    .graph_tmus_per_pipe = 1,                             \
                                                          \
    .fifo_channels    = 128,                              \
    .fifo_cache1_free = 31

/* The straps: a BIOS ROM, 128-bit memory, a 14.318 MHz crystal and PCI; bit 3 the RIVA 128ZX. PFB_BOOT_0: RAM_AMOUNT
   2 for 4 MB and 0 for 8 MB, bit 2 a 128-bit bus. The RIVA 128ZX has wider surface offsets and canvas, and
   CACHE1's 64-entry registers and pointers (3.37's resource manager); USER FREE counts 31 on both (3.37's and XP's
   idle wait). */
const nv_chip_t nv3_chip = {
    NV3_CHIP,
    .pci_device          = 0x0018,
    .pci_revision        = 0x10,
    .pmc_boot            = 0x00030110,
    .pfb_boot            = 0x6,
    .rom                 = NV3_ROM,
    .vram_size           = 0x400000,
    .strap               = 0x52,
    .surface_offset_mask = 0x3ffff0,
    .graph_canvas_mask   = 0x3fff07ff,
    .fifo_cache1_entries = 32,
};

const nv_chip_t nv3t_chip = {
    NV3_CHIP,
    .pci_device          = 0x0019,
    .pci_revision        = 0x20,
    .pmc_boot            = 0x00030120,
    .pfb_boot            = 0x4,
    .rom                 = NV3T_ROM,
    .vram_size           = 0x800000,
    .strap               = 0x5a,
    .surface_offset_mask = 0x7ffff0,
    .graph_canvas_mask   = 0x7fff07ff,
    .fifo_cache1_entries = 64,
};

/* Creative's AGP RIVA 128ZX keeps the RIVA 128's device ID: strap bit 3 clear, bit 5 AGP, bit 9 AGP 2x. An AGP 1.0
   capability at 44h offers 1x and 2x and a queue of 5 requests (RQ 4, what NVIDIA 3.37 writes to AGP_COMMAND). */
const nv_chip_t nv3_ct6730_chip = {
    NV3_CHIP,
    .pci_device          = 0x0018,
    .pci_revision        = 0x20,
    .pci_status          = 0x0010,
    .pci_agp_version     = 0x10,
    .pci_agp_status      = 0x04000003,
    .pmc_boot            = 0x00030120,
    .pfb_boot            = 0x4,
    .rom                 = CT6730_ROM,
    .vram_size           = 0x800000,
    .strap               = 0x272,
    .surface_offset_mask = 0x7ffff0,
    .graph_canvas_mask   = 0x7fff07ff,
    .fifo_cache1_entries = 64,
};

static void *
nv3_init(const device_t *info)
{
    return nv_device_init(info, &nv3_chip);
}

static void *
nv3t_init(const device_t *info)
{
    return nv_device_init(info, &nv3t_chip);
}

static void *
nv3_ct6730_init(const device_t *info)
{
    return nv_device_init(info, &nv3_ct6730_chip);
}

static int
nv3_available(void)
{
    return rom_present(NV3_ROM);
}

static int
nv3t_available(void)
{
    return rom_present(NV3T_ROM);
}

static int
nv3_ct6730_available(void)
{
    return rom_present(CT6730_ROM);
}

static const device_config_t nv3_config[] = {
    { .name = "gpu", .description = "Draw 3D on the host GPU", .type = CONFIG_BINARY, .default_int = 1 },
    { .name = "", .description = "", .type = CONFIG_END }
};

const device_t nv3_pci_device = {
    .name          = "NVIDIA RIVA 128 PCI (Gfx3D)",
    .internal_name = "nv3_pci",
    .flags         = DEVICE_PCI,
    .init          = nv3_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv3_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw,
    .config        = nv3_config
};

const device_t nv3t_pci_device = {
    .name          = "NVIDIA RIVA 128ZX PCI (Gfx3D)",
    .internal_name = "nv3t_pci",
    .flags         = DEVICE_PCI,
    .local         = 1,
    .init          = nv3t_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv3t_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw,
    .config        = nv3_config
};

const device_t nv3_ct6730_device = {
    .name          = "Creative Graphics Blaster RIVA 128ZX (CT6730)",
    .internal_name = "nv3_ct6730",
    .flags         = DEVICE_AGP,
    .local         = 1,
    .init          = nv3_ct6730_init,
    .close         = nv_device_close,
    .reset         = nv_device_reset,
    .available     = nv3_ct6730_available,
    .speed_changed = nv_device_speed_changed,
    .force_redraw  = nv_device_force_redraw,
    .config        = nv3_config
};
