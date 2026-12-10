/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV3 to NV15 shared state and prototypes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_NV_H
#define VIDEO_NV_H

#include <stdint.h>
#include <stdio.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_nv_3d.h"
#include "vid_nv_2d.h"
#include "vid_nv_regs.h"
#include "vid_nv_trace.h"
#include "vid_nv3.h"
#include "vid_nv_runout.h"

struct nv_t;
struct nv_class_t;

/* A class's own methods. Returns 1 when it handled `method`, 0 when the
   method is not one of its own, and -1 when it refused it, which stalls
   the method without the blocked-method report. */
typedef int (*nv_class_method_fn)(struct nv_t *d, const struct nv_class_t *cls, unsigned channel,
                                  unsigned subchannel, unsigned method, uint32_t data);

/* Logs the class state a blocked `method` shows, under NV4_TRACE. */
typedef void (*nv_class_report_fn)(struct nv_t *d, unsigned channel, unsigned subchannel, unsigned method);

/* DMA binds that raise no protection error for an object the bind checks (envytools' check_prot in MthdDmaSurf and
   MthdDmaGrobj): a NULL object (NV5 and the NV10 family), and one of the wrong class (NV5). */
enum {
    NV_DMA_FAULT_SKIP_NULL  = 1,
    NV_DMA_FAULT_SKIP_WRONG = 2
};

/* PGRAPH's colour formats, as objects and the context formats register store them (rnndb NV4_PGRAPH_COLOR_FORMAT). */
enum {
    NV_COLOR_INVALID     = 0x00,
    NV_COLOR_Y8          = 0x01,
    NV_COLOR_X16A8Y8     = 0x02,
    NV_COLOR_X24Y8       = 0x03,
    NV_COLOR_A1R5G5B5    = 0x06,
    NV_COLOR_X1R5G5B5    = 0x07,
    NV_COLOR_X16A1R5G5B5 = 0x08,
    NV_COLOR_X17R5G5B5   = 0x09,
    NV_COLOR_R5G6B5      = 0x0a,
    NV_COLOR_A16R5G6B5   = 0x0b,
    NV_COLOR_X16R5G6B5   = 0x0c,
    NV_COLOR_A8R8G8B8    = 0x0d,
    NV_COLOR_X8R8G8B8    = 0x0e,
    NV_COLOR_Y16         = 0x0f,
    NV_COLOR_X16Y16      = 0x11,
    NV_COLOR_V8YB8U8YA8  = 0x12,
    NV_COLOR_YB8V8YA8U8  = 0x13,
    NV_COLOR_Y32         = 0x14,
    NV_COLOR_AY8         = 0x15
};

/* What method 300h (3E8h for indexed images) of a 2D class sets. */
enum {
    NV_FORMAT_NONE,
    NV_FORMAT_SOLID,   /* solid shape source format */
    NV_FORMAT_GDI,     /* solid source format, and 304h the mono bit order */
    NV_FORMAT_UPLOAD,  /* image source format */
    NV_FORMAT_INDEXED, /* palette format at 3E8h */
    NV_FORMAT_SCALED   /* scaled image source format */
};

/* The format methods of the 2D drawing classes */
#define NV4_2D_COLOR_FORMAT       0x300u /* COLOR_FORMAT of each but the indexed images */
#define NV4_GDI_MONOCHROME_FORMAT 0x304u /* 4Ah and 4Bh */
#define NV4_IIFC_COLOR_FORMAT     0x3e8u

/* Methods of the context objects. The clip, ROP, beta, chroma and pattern methods NV3 has are vid_nv3.h's
   NV3_CLIP_*, NV3_ROP_ROP, NV3_BETA_BETA_1D31, NV3_CHROMA_COLOR and NV3_PATTERN_*. */
#define NV4_PATTERN_SELECT             0x30cu
#define NV4_PATTERN_COLOR_Y8           0x400u /* 16 words, four pixels each */
#define NV4_PATTERN_COLOR_Y8_END       0x440u
#define NV4_PATTERN_COLOR_R5G6B5       0x500u /* 32 words, two pixels each */
#define NV4_PATTERN_COLOR_R5G6B5_END   0x580u
#define NV4_PATTERN_COLOR_X1R5G5B5     0x600u
#define NV4_PATTERN_COLOR_X1R5G5B5_END 0x680u
#define NV4_PATTERN_COLOR_X8R8G8B8     0x700u /* 64 words */
#define NV4_PATTERN_COLOR_X8R8G8B8_END 0x800u
#define NV4_BETA4_BETA_FACTOR          0x300u

/* Methods of the 2D surface pairs (42h, 62h) and the swizzled surfaces (52h, 9Eh). */
#define NV4_SURFACE_2D_DMA_IMAGE_SOURCE 0x184u
#define NV4_SURFACE_2D_DMA_IMAGE_DESTIN 0x188u
#define NV4_SURFACE_2D_FORMAT           0x300u
#define NV4_SURFACE_2D_PITCH            0x304u
#define NV4_SURFACE_2D_OFFSET_SOURCE    0x308u
#define NV4_SURFACE_2D_OFFSET_DESTIN    0x30cu
#define NV4_SURFACE_SWZ_DMA_IMAGE       0x184u
#define NV4_SURFACE_SWZ_FORMAT          0x300u
#define NV4_SURFACE_SWZ_OFFSET          0x304u

/* Object classes, by envytools' names (rnndb fifo/nv_object.xml). 64h-67h are operation classes before NV5 and
   image classes from NV5 on; the _ALT classes are the ones NV10_PGRAPH_DEBUG_3_ALT_CLASSES selects in place of
   56h, 62h, 63h, 89h and 7Bh. envytools lists 9Eh from NV20 on; NV15 has it too. */
enum {
    NV1_DMA_FROM_MEMORY_CLASS    = 0x02,
    NV1_DMA_TO_MEMORY_CLASS      = 0x03,
    NV1_OP_CLIP_CLASS            = 0x10,
    NV1_OP_BLEND_AND_CLASS       = 0x11,
    NV1_BETA_CLASS               = 0x12,
    NV1_OP_ROP_AND_CLASS         = 0x13,
    NV1_OP_CHROMA_CLASS          = 0x15,
    NV1_CHROMA_CLASS             = 0x17,
    NV1_PATTERN_CLASS            = 0x18,
    NV1_CLIP_CLASS               = 0x19,
    NV1_LIN_CLASS                = 0x1c,
    NV1_TRI_CLASS                = 0x1d,
    NV1_RECT_CLASS               = 0x1e,
    NV1_BLIT_CLASS               = 0x1f,
    NV1_IFC_CLASS                = 0x21,
    NV1_NULL_CLASS               = 0x30,
    NV3_SIFC_CLASS               = 0x36,
    NV3_SIFM_CLASS               = 0x37,
    NV4_DVD_SUBPICTURE_CLASS     = 0x38,
    NV3_M2MF_CLASS               = 0x39,
    NV3_DMA_IN_MEMORY_CLASS      = 0x3d,
    NV4_SURFACE_2D_CLASS         = 0x42,
    NV3_ROP_CLASS                = 0x43,
    NV4_PATTERN_CLASS            = 0x44,
    NV3_TEXTURED_TRIANGLE_CLASS  = 0x48,
    NV4_GDI_CLASS                = 0x4a,
    NV3_GDI_CLASS                = 0x4b,
    NV4_SURFACE_SWZ_CLASS        = 0x52,
    NV4_SURFACE_3D_CLASS         = 0x53,
    NV4_TEXTURED_TRIANGLE_CLASS  = 0x54,
    NV4_MULTITEX_TRIANGLE_CLASS  = 0x55,
    NV10_3D_CLASS                = 0x56,
    NV4_CHROMA_CLASS             = 0x57,
    NV3_SURFACE_DST_CLASS        = 0x58,
    NV3_SURFACE_SRC_CLASS        = 0x59,
    NV3_SURFACE_COLOR_CLASS      = 0x5a,
    NV3_SURFACE_ZETA_CLASS       = 0x5b,
    NV4_LIN_CLASS                = 0x5c,
    NV4_TRI_CLASS                = 0x5d,
    NV4_RECT_CLASS               = 0x5e,
    NV4_BLIT_CLASS               = 0x5f,
    NV4_INDEX_CLASS              = 0x60,
    NV4_IFC_CLASS                = 0x61,
    NV10_SURFACE_2D_CLASS        = 0x62,
    NV5_SIFM_CLASS               = 0x63,
    NV1_OP_SRCCOPY_AND_CLASS     = 0x64,
    NV5_INDEX_CLASS              = 0x64,
    NV3_OP_SRCCOPY_CLASS         = 0x65,
    NV5_IFC_CLASS                = 0x65,
    NV4_OP_SRCCOPY_PREMULT_CLASS = 0x66,
    NV5_SIFC_CLASS               = 0x66,
    NV4_OP_BLEND_PREMULT_CLASS   = 0x67,
    NV5_SIFM_ALT_CLASS           = 0x67,
    NV4_BETA4_CLASS              = 0x72,
    NV4_SIFC_CLASS               = 0x76,
    NV4_SIFM_CLASS               = 0x77,
    NV10_TEXUPLOAD_ALT_CLASS     = 0x79,
    NV10_TEXUPLOAD_CLASS         = 0x7b,
    NV10_SURFACE_2D_ALT_CLASS    = 0x82,
    NV10_3D_ALT_CLASS            = 0x85,
    NV10_SIFM_ALT_CLASS          = 0x87,
    NV10_DVD_SUBPICTURE_CLASS    = 0x88,
    NV10_SIFM_CLASS              = 0x89,
    NV10_IFC_CLASS               = 0x8a,
    NV10_SURFACE_3D_CLASS        = 0x93,
    NV10_TEXTURED_TRIANGLE_CLASS = 0x94,
    NV10_MULTITEX_TRIANGLE_CLASS = 0x95,
    NV15_3D_CLASS                = 0x96,
    NV15_SURFACE_SWZ_CLASS       = 0x9e,
    NV15_BLIT_CLASS              = 0x9f
};

#define NV_CLASS_NOTIFY_DMA (1u << 0)  /* method 180h binds the notifier DMA object */
#define NV_CLASS_DMA_A      (1u << 1)  /* method 184h binds DMA object A */
#define NV_CLASS_CELSIUS    (1u << 2)  /* Celsius 3D: inline vertices and array state */
#define NV_CLASS_FLIP_HEAD  (1u << 3)  /* method 134h advances the display head */
#define NV_CLASS_WAIT_IDLE  (1u << 4)  /* method 108h, any value, waits for PGRAPH to idle */
#define NV_CLASS_NV1_STYLE  (1u << 5)  /* an NV1-style object (envytools' is_new false): NV1's pattern, OPERATION \
                                          0-2 and NV1's solid formats */
#define NV_CLASS_ALIGN64    (1u << 6)  /* surfaces bound through the class align to 64 bytes */
#define NV_CLASS_INDEXED    (1u << 7)  /* image of 8- or 4-bit indices into a DMA palette */
#define NV_CLASS_NATIVE_IFC (1u << 8)  /* NV10 image formats and operations */
#define NV_CLASS_SWIZZLED   (1u << 10) /* its 2D surface method also binds a swizzled surface */
#define NV_CLASS_PAIRED     (1u << 11) /* image data arrives 64 bits at a time, in pairs of methods */
#define NV_CLASS_ABSENT     (1u << 13) /* a class the chip does not have: its methods raise an illegal-method error */
#define NV_CLASS_FORMATS_2D (1u << 12) /* on a chip with graph_2d_formats: NV10's image formats and operations */

/* How the solid fills of a class draw. */
#define NV_SOLID_Y32_PITCH (1u << 3) /* Y32 fills run past the surface pitch */

/* How a class's methods run PGRAPH's XY logic (envytools' nv04_pgraph_is_new_render_class, nv04_pgraph_is_oclip_class,
   pgraph_is_class_sifc, pgraph_is_class_line and _tri, and pgraph_bump_vtxid). */
#define NV_XY_RENDER   (1u << 0) /* XY_D keeps each vertex's carry and out-of-range bits */
#define NV_XY_OCLIP    (1u << 1) /* clip statuses against the object clip, not the user clip */
#define NV_XY_SIFC     (1u << 2) /* the stretched image: out of range is an overflow, its clip point clears XY_B[1] bit 0 */
#define NV_XY_MESH     (1u << 3) /* lines and triangles: VALID keeps the shape's vertices */
#define NV_XY_TRIANGLE (1u << 4) /* vertex ids run 0 to 2 */
#define NV_XY_BLIT     (1u << 5) /* vertex ids run 0 to 3 */
#define NV_XY_IFC_8A   (1u << 6) /* under DEBUG_3's alternative classes, none of 8Ah's XY_D bits, vertex ids stay 0 and \
                                    a size keeps XY_B[0] bit 0 */

/* How PGRAPH takes a method of a class (envytools' hwtest method tests). */
enum {
    NV_METHOD_ILLEGAL,   /* not a method of the class: the illegal-method error */
    NV_METHOD_HARDWARE,  /* PGRAPH runs it */
    NV_METHOD_MISSING,   /* the NV1's hardware, gone: MISSING_HW, FIFO access off */
    NV_METHOD_CONTEXT,   /* PGRAPH runs it with DEBUG_3 bit 29 set; else illegal (context object binds) */
    NV_METHOD_OPERATION, /* the same under DEBUG_3 bit 30 (OPERATION) */
    NV_METHOD_CLIP,      /* the same under DEBUG_3 bit 25 (the 3D surfaces' CLIP_HORIZONTAL and CLIP_VERTICAL) */
    NV_METHOD_PERFMON,   /* the same under DEBUG_3 bit 15 (PM_TRIGGER) */
    NV_METHOD_PATCH      /* the TNT's PATCH */
};

/* Methods `first` to `last`, 4 apart, of one kind. */
typedef struct nv_method_range_t {
    uint16_t first, last;
    uint8_t  kind; /* NV_METHOD_* */
} nv_method_range_t;

/* The methods a class has on a chip, but 0, in order; none listed: the chip lacks the class or the list. */
typedef struct nv_method_list_t {
    const nv_method_range_t *ranges;
    uint8_t                  count;
} nv_method_list_t;

/* Methods `first` to `last`, `stride` bytes apart, that an NV10-family object traps: with bit `bit` of its word 3
   (TRAPS) set they raise MISSING_HW and do not run (envytools' hwtest, each method test's trapbit). */
typedef struct nv_method_trap_t {
    uint16_t first, last;
    uint8_t  stride, bit;
} nv_method_trap_t;

/* The trapped methods of a class on a chip, by first method. */
typedef struct nv_trap_list_t {
    const nv_method_trap_t *traps;
    uint8_t                 count;
} nv_trap_list_t;

/* vid_nv_methods.c: each chip's lists, by class ID. */
extern const nv_method_list_t nv4_methods[256];
extern const nv_method_list_t nv5_methods[256];
extern const nv_method_list_t nv10_methods[256];
extern const nv_method_list_t nv15_methods[256];
extern const nv_trap_list_t   nv10_traps[256];
extern const nv_trap_list_t   nv15_traps[256];

/* How PGRAPH takes one class on one chip. Each chip lists the classes it
   accepts; any other class only takes NOP, NOTIFY and method 0. */
typedef struct nv_class_t {
    uint8_t            id;
    uint8_t            format;            /* NV_FORMAT_* */
    uint8_t            flip_base;         /* SURFACE_TYPE bit of its flip state, with methods 120h-130h */
    uint16_t           rules;             /* NV_CLASS_* */
    uint8_t            solid;             /* NV_SOLID_* */
    uint8_t            xy;                /* NV_XY_* */
    uint16_t           gpu_safe[2];       /* methods a host GPU runs without giving VRAM back to the CPU */
    uint16_t           surface2d_method;  /* where PGRAPH runs context methods, it rebinds the 2D surface with it */
    uint16_t           context[2];        /* there, the methods that bind 2D context objects */
    const uint8_t     *context_slots;     /* NV10_2D_* object each context method binds */
    uint16_t           conversion_method; /* where PGRAPH runs operation methods, it sets the color conversion with it */
    uint16_t           operation_method;  /* there, it sets the operation with it */
    nv_class_method_fn method;
    nv_class_report_fn report;
} nv_class_t;

/* `completes` is set when a read reaches the register's last byte. */
typedef uint32_t (*nv_register_read_fn)(struct nv_t *d, uint32_t addr, int completes);
typedef void (*nv_register_write_fn)(struct nv_t *d, uint32_t addr, uint32_t value);
/* A write of some bytes of a dword: `lanes` holds a bit for each byte written, bit 0 the lowest, and `value` the
   bytes at their places. */
typedef void (*nv_register_partial_fn)(struct nv_t *d, uint32_t addr, uint32_t value, unsigned lanes);

/* Registers one engine owns: a BAR0 range, or a block inside PGRAPH. */
typedef struct nv_register_block_t {
    uint32_t               first, last;
    nv_register_read_fn    read;    /* NULL reads 0 */
    nv_register_write_fn   write;   /* NULL ignores writes */
    nv_register_partial_fn partial; /* writes of some bytes of a dword, where they are more than a merge; NULL */
    uint8_t                bytes;   /* read and written a byte at a time, at the byte's address */
} nv_register_block_t;

/* A PMC interrupt source: PMC_INTR_0 has `mask` set while `pending` says so and PMC_ENABLE has `gate` (0: always). */
typedef struct nv_interrupt_t {
    uint32_t mask;
    uint32_t gate;
    int (*pending)(const struct nv_t *d);
} nv_interrupt_t;

/* A chip's video overlay: its reset, and what a vblank and, where not NULL, a frame start do to it. */
typedef struct nv_overlay_t {
    void (*reset)(struct nv_t *d);
    void (*vblank)(struct nv_t *d);
    void (*frame)(struct nv_t *d);
} nv_overlay_t;

/* A chip's PFIFO and PGRAPH as PMC, scanout and the device reach them; NULL: nothing to do. */
typedef struct nv_engines_t {
    void (*init)(struct nv_t *d);
    void (*fifo_reset)(struct nv_t *d);
    void (*fifo_service)(struct nv_t *d); /* runs what PFIFO can after a register changed */
    void (*fifo_timer)(void *priv);       /* the DMA timer expired */
    void (*graph_reset)(struct nv_t *d);
    void (*graph_timer)(void *priv);      /* the PGRAPH timer expired */
    void (*graph_vblank)(struct nv_t *d); /* the start of vertical blank */
    void (*service)(struct nv_t *d);      /* before each host access to BAR0 */
    void (*close)(struct nv_t *d);        /* frees what the engines hold */
} nv_engines_t;

/* Real mode access: the window CR38 opens on ports 3D0h-3D3h. */
typedef uint8_t (*nv_rma_in_fn)(struct nv_t *d, uint16_t port);
typedef void (*nv_rma_out_fn)(struct nv_t *d, uint16_t port, uint8_t value);

/* A run of PGRAPH context words that only the resource managers' channel save and restore use, and the bits each
   keeps (envytools' hwtest pgraph_state.cc, pgraph_vstate_regs); a table ends at a run whose `last` is 0. The words
   all chips share are vid_nv_pgraph.c's; these tables hold each family's own. */
typedef struct {
    uint16_t first, last;
    uint32_t mask;
} nv_graph_saved_t;

extern const nv_graph_saved_t nv4_graph_saved[];  /* the TNT and TNT2 */
extern const nv_graph_saved_t nv10_graph_saved[]; /* the NV10 family */

/* What locks the extended CRTC registers (CR19 and up). */
enum {
    NV_CRTC_LOCK_NONE,
    NV_CRTC_LOCK_SR06, /* NV3: SR06 57h unlocks them; locked, the CRs read 0 and ports 3D0h-3D3h read FFh and ignore
                          writes */
    NV_CRTC_LOCK_CR1F  /* NV4 on: CR1F 57h unlocks them, 75h for reads only, other values lock them against writes;
                          CR1F reads 3, 1 and 0 (envytools nv_vga.xml; 45.23's ReadCRTCLock_NV04) */
};

/* A run of BAR0 registers the chip keeps whose effect the model leaves out: each word reads back what was last
   written, under `mask`. A table ends at a run whose `last` is 0; the block handlers fall back on it for the
   addresses they do not take (vid_nv_mmio.c). */
typedef struct {
    uint32_t first, last;
    uint32_t mask;
} nv_kept_t;

#define NV_KEPT_WORDS 64 /* the words of a chip's table, at most */

/* What PCRTC 600818h is: the GeForce2's GPIO register, or on the GeForce 256 an alias of CURSOR_CONFIG (nouveau). */
#define NV_PCRTC_GPIO_REGISTER 1
#define NV_PCRTC_GPIO_ALIAS    2

extern const nv_kept_t nv4_kept[];  /* the TNT and TNT2 */
extern const nv_kept_t nv10_kept[]; /* the NV10 family */

/* What one chip is and supports; vid_nv3.c, vid_nv4.c, vid_nv5.c, vid_nv10.c
   and vid_nv15.c define them. */
typedef struct nv_chip_t {
    uint8_t                           id; /* chip number recorded in input traces */
    uint16_t                          pci_device;
    uint8_t                           pci_revision;
    uint32_t                          pmc_boot; /* PMC_BOOT_0 */
    uint32_t                          pfb_boot; /* PFB_BOOT_0 */
    const char                       *rom;      /* video BIOS image */
    unsigned                          rom_size;
    unsigned                          vram_size;
    unsigned                          bar1_size;
    uint32_t                          surface_offset_mask; /* valid bits of surface offsets, bases and limits */
    uint8_t                           secondary_ddc;       /* a second DDC bus on CRTC 36h and 37h */
    const nv_class_t *const          *classes;             /* the classes PGRAPH accepts, NULL-terminated */
    const nv_register_block_t *const *bar0;                /* the engines BAR0 reaches, NULL-terminated */
    const nv_engines_t               *engines;

    /* Bus */
    uint16_t         pci_vendor;
    uint8_t          pci_command_mask;    /* writable PCI_COMMAND bits */
    uint8_t          pci_latency_timer;   /* the cache line size and latency timer at 0Ch-0Dh are writable */
    uint8_t          pci_min_grant;       /* 3Eh */
    uint8_t          pci_max_latency;     /* 3Fh */
    uint8_t          pci_subsystem_alias; /* the subsystem IDs at 2Ch are written through these four bytes; 0: none */
    uint8_t          pci_rom_shadow;      /* ROM_SHADOW_ENABLE at 50h */
    uint8_t          pci_vga_enable;      /* VGA_ENABLE at 54h: bit 0 decodes the legacy VGA ports and memory */
    uint16_t         pci_status;          /* STATUS (06h) at reset, bit 4 set with a capability list */
    uint8_t          pci_pm;              /* a PM capability at 60h, first in the list; in D3 only BAR0 decodes */
    uint8_t          pci_agp_version;     /* an AGP capability at 44h of this version (10h AGP 1.0, 20h 2.0); 0: none */
    uint32_t         pci_agp_status;      /* its AGP_STATUS; AGP_COMMAND takes the rates, FW and SBA it offers */
    uint16_t         pbus_mirror_size;    /* bytes of PCI configuration space PBUS mirrors at 1800h */
    uint32_t         pbus_intr;           /* PBUS_INTR (1100h) and PBUS_INTR_EN (1140h) bits, on PMC_INTR_0 bit 28 */
    uint32_t         prom_base;           /* the video BIOS in BAR0 */
    uint32_t         prom_window;         /* the bytes it spans there, the BIOS repeated */
    uint32_t         bar1_ramin;          /* instance memory from this BAR1 offset on; 0: none */
    uint8_t          bar0_lanes;          /* byte and word accesses reach every BAR0 register, a write merging into it */
    const nv_kept_t *kept;                /* registers kept without effect; NULL: none */
    const uint32_t  *bar0_clear_on_write; /* registers a write of 1 clears, which a byte write does not merge;
                                             0-terminated */
    const uint32_t (*vga_aliases)[2];     /* the BAR0 ranges that reach the VGA ports; {0, 0}-terminated */

    /* Master control, straps, timer and memory */
    const nv_interrupt_t *pmc_interrupts;                    /* PMC_INTR_0's sources; mask 0 ends them */
    uint8_t               pmc_soft_intr;                     /* PMC_INTR_0 bit 31 is written, and asserts INTA under INTR_EN bit 1 */
    uint32_t              pmc_enable_reset;                  /* PMC_ENABLE at reset */
    uint8_t               pmc_resets;                        /* disabling an engine in PMC_ENABLE resets it */
    uint32_t              strap;                             /* PEXTDEV_BOOT_0 at reset */
    uint8_t               strap_override;                    /* STRAPS bit 31: writes with it override the straps */
    uint8_t               ptimer_memory_clock;               /* PTIMER counts MPLL, not NVPLL, times its ratio */
    uint8_t               ptimer_ungated;                    /* PTIMER runs and interrupts whatever PMC_ENABLE holds */
    uint8_t               ptimer_wake_on_enable;             /* the alarm wakes the host only while its interrupt is enabled */
    uint16_t              ptimer_divider, ptimer_multiplier; /* at reset */
    uint32_t              pfb_config_reset;                  /* PFB_CONFIG_0 at reset */
    uint8_t               pfb_cstatus;                       /* PFB_CSTATUS reports the VRAM size */
    uint8_t               pfb_boot_writable;                 /* the BIOS writes PFB_BOOT_0 once it has sized the memory */
    uint8_t               pfb_refctrl;                       /* PFB_REFCTRL keeps its auto-refresh bit */
    uint8_t               pfb_wr_prot;                       /* PFB_PRAMIN_WR_PROT guards the top of VRAM */
    uint8_t               pfb_scramble;                      /* PFB_SCRAMBLE (100400h-10041Ch) is write-only */

    /* Display */
    uint8_t crtc_lock;                  /* NV_CRTC_LOCK_* */
    uint8_t crtc_timing_extensions;     /* CR19, CR25 and CR2D extend the start address, offset and timings */
    uint8_t crtc_scanline;              /* CR34-35 read the scan line */
    uint8_t ddc;                        /* DDC on CR3E-3F; without, CR3E reads back the lines CR3F drives */
    uint8_t vga_bank_planar_32k;        /* CR1D-1E count 32 KB of plane address in planar modes, as in chained ones;
                                           without, 8 KB */
    uint8_t       vga_ramin_window;     /* CR1C bit 7 sends the A0000h window's writes to instance memory */
    uint8_t       crtc_attribute_state; /* CR24 bit 7 reads the attribute flip-flop, CR26 the attribute index */
    nv_rma_in_fn  rma_in;               /* real mode access on ports 3D0h-3D3h */
    nv_rma_out_fn rma_out;
    uint8_t       pcrtc_gpio;                   /* 600818h: NV_PCRTC_GPIO_REGISTER, NV_PCRTC_GPIO_ALIAS (CURSOR_CONFIG); 0: none */
    uint8_t       pcrtc_config_mask;            /* PCRTC_CONFIG bits kept; any set scans out from PCRTC_START, bit 1 latches it
                                                   per frame (NV4 also keeps nouveau's bit 2) */
    uint32_t pll_reset[4];                      /* NVPLL, MPLL, VPLL and PLL_SELECT at reset */
    uint8_t  core_from_mpll;                    /* no NVPLL: the core runs from MPLL, as the RIVA 128's does */
    uint8_t  pll_select_vpll;                   /* PLL_SELECT bit 16 picks VPLL for the pixel clock, else the VGA clock of
                                                   MISC bit 2; without, MISC bit 3 picks VPLL */
    uint32_t pll_locked;                        /* 680514h's lock bits, every one set: the PLLs lock as they are written */
    uint32_t pramdac_general;                   /* writable PRAMDAC_GENERAL_CONTROL bits: DAC width and the 16-bit scanout
                                                   format; 0: none */
    uint32_t pramdac_test_control;              /* writable TEST_CONTROL bits: 12 test point insert, 16 DAC power-down; 0: none */
    uint8_t  pramdac_video_intr;                /* the video interrupt at 680100h-680140h, on PMC_INTR_0 bit 16 */
    uint8_t  flat_panel;                        /* flat-panel TG_CONTROL and DEBUG_0 registers */
    uint8_t  cursor;                            /* hardware cursor: CRTC 31h, 60080Ch, 600810h and 680300h */
    uint8_t  cursor_ramin;                      /* a 32x32 A1R5G5B5 cursor in instance memory at CR30-31, at 680300h: a clear
                                                   alpha bit XORs its colour, channels widen by repeating their top bits */
    uint8_t cursor_crtc;                        /* the same cursor at CR2F, CR30 and CR31: in video memory with CR30 bit 7 set,
                                                   in instance memory with it clear */
    uint8_t                    cursor_argb;     /* ARGB8888 cursor images */
    const struct nv_overlay_t *pvideo;          /* the video overlay; NULL: none */
    const uint32_t            *trace_registers; /* BAR0 registers a trace logs as the board closes, 0-terminated; NULL: none */

    /* PFIFO */
    uint8_t  fifo_channels;        /* 16 or 32 */
    uint8_t  fifo_vram_pushbuffer; /* DMA pushbuffers can live in VRAM */
    uint8_t  fifo_reference;       /* REF_CNT: method 50h, CACHE1_REF, a RAMFC word and user offset 48h */
    uint8_t  fifo_non_increasing;  /* non-increasing method headers, kept in bit 0 of DMA_STATE and CACHE1 */
    uint8_t  fifo_dma_ctl_valid;   /* DMA_CTL is valid at reset and for PIO channels; valid and empty idles */
    uint8_t  fifo_error_status;    /* 2080h reports a CACHE1 error */
    uint8_t  fifo_timeslices;      /* timeslice registers 2040h-204Ch, and DMA channels switch by timeslice */
    uint8_t  fifo_restore_full;    /* restoring GET to just behind PUT marks CACHE1 full */
    uint16_t fifo_ramfc_mask;      /* writable bits of the RAMFC register */
    uint8_t  fifo_cache1_entries;  /* NV3's CACHE1: 32 entries, or 64 with 7-bit pointers */
    uint8_t  fifo_cache1_free;     /* the most methods it takes, which USER FREE counts down from */

    /* PGRAPH */
    uint8_t  graph_ctx_words;                           /* words an object context holds: 4, or 5 */
    uint32_t graph_ctx_class_mask;                      /* bits of an object's first instance word method 0 loads */
    uint8_t  graph_current_object;                      /* the active subchannel's object has its own context copy */
    uint16_t graph_ctx_control;                         /* CTX_CONTROL register */
    uint16_t graph_ctx_user;                            /* CTX_USER register */
    uint16_t graph_ctx_current;                         /* the current object's context words */
    uint16_t graph_ctx_cache;                           /* CTX_CACHE: the subchannels' context words, up to 200h */
    uint32_t graph_ctx_cache_a_mask;                    /* writable CTX_CACHE_A bits */
    uint32_t graph_ctx_user_bits;                       /* writable CTX_USER bits besides the channel and subchannel */
    uint32_t graph_state3d_mask;                        /* writable STATE3D bits; 0 without the register */
    uint8_t  graph_trap_channel_shift;                  /* TRAP_ADDR: channel position */
    uint8_t  graph_trap_subchannel_shift;               /* TRAP_ADDR: subchannel position */
    uint16_t graph_status;                              /* SURFACE_TYPE; CTX_VALID and NOTIFY follow it */
    uint32_t graph_notify_mask;                         /* writable NOTIFY bits */
    uint32_t graph_intr_mask;                           /* writable INTR_EN bits */
    uint16_t graph_dma_pitch;                           /* M2MF DMA_PITCH register; DVD_FORMAT and SIFM_MODE follow it */
    uint8_t  graph_clip_vertex;                         /* the vertex a clip's corner or size goes through: 13 on the TNT family, 9
                                                           on the NV10's (envytools' nv04_pgraph_set_clip) */
    uint8_t                 graph_oclip_valid_29;       /* the object clip sets VALID bit 20 only while bit 29 is set (NV5) */
    uint8_t                 graph_busy;                 /* the STATUS busy bit and the busy time drawing takes */
    uint8_t                 graph_pipes;                /* pixel pipelines: a draw's core clocks are its fragments over them */
    uint8_t                 graph_tmus_per_pipe;        /* texture units a pipeline: each more as many textures take a pass more */
    uint8_t                 graph_fifo_stage;           /* FIFO stage registers 764h and 768h */
    uint8_t                 graph_flip;                 /* SURFACE_FLIP increment register 71Ch */
    uint32_t                graph_surface_type_mask;    /* writable SURFACE_TYPE bits, with the flip state */
    uint16_t                graph_surface_pitch_mask;   /* surface pitch bits */
    uint32_t                graph_surface2d_bound;      /* object context bits, any of them: a 2D surface is bound (NV10+ draws) */
    uint8_t                 graph_patch_check;          /* a 2D draw without PATCH_VALID raises PATCH_EXCEPTION (TNT family) */
    const nv_method_list_t *graph_methods;              /* each class's methods by class ID (vid_nv_methods.c) */
    const nv_trap_list_t   *graph_traps;                /* each class's trapped methods by class ID (NV10 family) */
    uint32_t                graph_debug_mask[5];        /* writable DEBUG_0-DEBUG_4 bits (envytools' DEBUG_A-DEBUG_E) */
    uint8_t                 graph_debug_0_resets;       /* DEBUG_0 bits 0 and 1 reset the vertex state, 0 and 4 the surfaces (NV4,
                                                           NV5) */
    const nv_graph_saved_t *graph_saved;                /* the family's own context words that only channel switches use */
    uint32_t                graph_xy_a_mask;            /* writable XY_A (400514h) bits */
    uint8_t                 graph_volatile_debug;       /* the DEBUG register whose bit graph_volatile_enable allows volatile resets */
    uint32_t                graph_volatile_enable;      /* DEBUG_2 bit 28 on the TNT family, DEBUG_3 bit 19 on the NV10's */
    uint32_t                graph_volatile_valid;       /* the VALID bits a volatile reset keeps */
    uint8_t                 graph_volatile_clip;        /* a volatile reset opens the object clip (NV10 family) */
    uint8_t                 graph_debug_1_swapped;      /* DEBUG_1 keeps a write's bits 30 and 31 swapped (NV10 family) */
    uint8_t                 graph_alt_classes;          /* DEBUG_3 bit 16 moves five classes to other IDs (NV10 family) */
    uint8_t                 graph_bind_stores_first;    /* a wrong-class bind that DMA_CHECK refuses still writes RAMIN (NV5) */
    uint32_t                graph_surface_limit_reset;  /* the surfaces' limit (BLIMIT) at reset; bit 31 TYPE_NULL: no limit */
    uint8_t                 graph_fifo_access_reset;    /* PGRAPH_FIFO method access at reset (nv4ref.h: enabled on NV4) */
    uint8_t                 graph_m2mf_fault_notify;    /* a faulting M2MF copy writes 4000h to its record, else raises a PGRAPH error */
    uint32_t                graph_m2mf_format_reserved; /* M2MF FORMAT bits that must be clear: 7:3 on the TNT, all but the
                                                           increments from NV5 on (envytools' MthdM2mfFormat) */
    uint8_t graph_2d_formats;                           /* images draw X8R8G8B8 pixels into Y8, R5G6B5 and 32-bit surfaces, and
                                                           blits move 8- and 32-bit pixels */
    uint8_t        graph_2d_rop3;                       /* pattern ROPs on 32-bit fills and on blits */
    const uint8_t *graph_hw_classes;                    /* the classes the chip has (envytools' hwtest), 0-terminated; the methods of
                                                           any other raise an illegal-method error. NULL: none do */
    uint32_t graph_error_intr;                          /* the PGRAPH_INTR bit errors raise */
    uint8_t  graph_nstatus_shift;                       /* NSTATUS bits sit this far up (12 on the NV10 family) */
    uint8_t  graph_nv1_chroma;                          /* the chroma class NV1's objects bind: 57h, 17h on the NV10 family
                                                           (envytools' MthdCtxChroma) */
    uint32_t graph_state_check;                         /* the DEBUG_3 bit under which a method missing its state raises
                                                           STATE_INVALID (envytools' pgraph_state_error) */
    uint8_t graph_notify_values;                        /* the NOTIFY value bits PGRAPH takes: 1 on the TNT family, 3 on the NV10's */
    uint8_t graph_sifm_format_mask;                     /* the scaled images' FORMAT bits PGRAPH decodes: 7 on the TNT family, Fh on
                                                           the NV10's */
    uint8_t graph_gdi_context_format;                   /* 4Ah's FORMAT, not its COLOR0, writes the context formats' low byte (NV5) */
    uint8_t graph_dma_fault_skip;                       /* DMA binds that raise no protection error: NV_DMA_FAULT_SKIP_* */
    uint8_t graph_surface3d_53_only;                    /* 54h and 55h mark only a 53h surface bound, also in the context cache
                                                           when DMA_CHECK refuses the class (TNT) */
    uint8_t tiling;                                     /* PFB and PGRAPH tile regions */
    uint8_t tile_ddr_swap;                              /* 128-bit DDR swaps the 16-byte halves of each 32-byte unit in odd
                                                           tile blocks (chips after NV10) */
    uint8_t  celsius;                                   /* Celsius PGRAPH registers */
    uint32_t celsius_blend_mask;                        /* writable BLEND bits */
    uint8_t  celsius_short_min_zero;                    /* a vertex short of -32768 becomes -0.0 (NV10; envytools'
                                                           pgraph_idx_short_to_float) */
    uint16_t celsius_line_width_mask;                   /* the LINE_WIDTH bits the method keeps: 8 on NV10, 9 from NV15
                                                           (envytools' MthdCelsiusLineWidth) */
    uint8_t celsius_legacy_nv15;                        /* the legacy classes translate as NV15's PGRAPH does: address modes 0, 5
                                                           and 6 otherwise, and an X or U word clears Y or V (envytools'
                                                           pgraph_class_emu_d3d56.cc) */
    uint32_t graph_canvas_mask;                         /* NV3's writable canvas bits: x in the low half, y in the high */
} nv_chip_t;

/* A puller's registers, CACHE1's and CACHE0's alike: PULL0, PULL1, HASH and the subchannels' engines. */
typedef struct {
    uint32_t pull0, pull1, hash, engines;
} nv_puller_t;

typedef struct {
    uint32_t    intr, intr_enable, ramht, ramfc;
    nv_runout_t runout; /* RAMRO */
    uint32_t    wait_retry, dma_timeslice, pio_timeslice, timeslice;
    uint32_t    caches, channel_mode, pending, push0, push1;
    nv_puller_t pull; /* CACHE1's */
    uint32_t    dma_push, dma_fetch, dma_state, dma_instance, dma_ctl, dma_put, dma_get;
    uint32_t    dma_limit, dma_tlb_pte;
    uint32_t    put, get, ref;
    uint64_t    slice_start; /* tsc when the active channel got CACHE1 */
    int         cache_full;
    struct {
        uint32_t method, data;
    } cache[NV4_PFIFO_CACHE_ENTRIES];
    /* CACHE0: one entry that software fills to hand an engine a method */
    struct {
        uint32_t    push0, chid, put, get, method, data;
        nv_puller_t pull;
    } cache0;
} nv_fifo_t;

/* Where a DMA object's or a pusher's bytes are: bits 17:16 of a DMA object's flags. 1 is no target. NV3's, in bits
   25:24, are 0 or 1 for VRAM (nv3_dma_target). */
enum {
    NV_DMA_TARGET_VRAM = 0,
    NV_DMA_TARGET_PCI  = 2,
    NV_DMA_TARGET_AGP  = 3
};

typedef struct {
    uint32_t object, flags, limit;
    unsigned target;
} nv_dma_t;

/* PGRAPH keeps the state of each engine and class module in its own
   struct, which only that module touches; the others ask it through
   functions. */

/* vid_nv_surface.c: 0 is the 2D destination, 1 the 2D source, 2 and 3 the
   3D color and zeta, 4 the DVD surface and 5 the swizzled one. */
typedef struct {
    uint32_t offset[6], base[6], pitch[5], limit[6];
    uint32_t format; /* SURFACE_FORMAT */
    uint32_t type;   /* SURFACE_TYPE, with the flip state */
    uint32_t swizzle[2];
    uint32_t flip_vblank; /* the read indices, as SURFACE_FLIP's bits, the next vertical blank advances */
} nv_surface_state_t;

/* vid_nv_ctx.c: the clip, pattern, chroma, ROP and beta objects. The clips' corners are [0] the user clip's
   (UCLIP, 40053Ch-400548h), which the clip object and the 3D surfaces set, and [1] the object clip's (OCLIP,
   400560h-40056Ch), which the GDI, the stretched and scaled images and the texture upload set; each by axis. */
typedef struct {
    uint32_t        clip_min[2][2], clip_max[2][2];
    nv_2d_pattern_t pattern;
    uint32_t        context_format, chroma;
    uint8_t         rop;
    uint32_t        beta, beta4, mono_color0;
} nv_ctx_state_t;

/* vid_nv_xy.c: the vertex RAM, XY_A to XY_D, the clip statuses, MISC24_0-2 and MISC32_0-3. */
typedef struct {
    int32_t  vertex[32][2]; /* X, Y */
    uint32_t xy_a;          /* bits 31:28: the vertex written next */
    uint32_t xy_b[2];       /* XY_LOGIC_MISC1 and _2 */
    uint32_t xy_c;          /* XY_LOGIC_MISC3 */
    uint32_t xy_d[2];       /* X_MISC, Y_MISC: by axis */
    uint32_t clip[2][2];    /* CLIPX_0, _1, CLIPY_0, _1: by axis, a nibble a vertex */
    uint32_t misc24[3], misc32[4];
    uint8_t  joint; /* the last SIZE_IN came with SIZE_OUT in one method; no register known keeps it */
} nv_xy_state_t;

/* vid_nv_gdi.c: the bitmap of a monochrome expansion streams in 32-bit
   words, which the class holds until they complete a row. */
#define NV_GDI_HELD_WORDS 64

typedef struct {
    nv_2d_mono_t held;                     /* the expansion the words held belong to */
    uint32_t     words[NV_GDI_HELD_WORDS]; /* from the one with `bit` on */
    unsigned     held_words;
} nv_gdi_state_t;

/* vid_nv_image.c: the pixels of an image stream in a word or two at a time;
   the class holds them, as they arrive, until they complete a row. */
#define NV_IMAGE_HELD_PIXELS 2048

typedef struct {
    nv_2d_image_t   held_image;   /* where the pixels held of an image go */
    nv_2d_stretch_t held_stretch; /* or of a stretched one */
    uint8_t         pixels[NV_IMAGE_HELD_PIXELS * 4];
    unsigned        held; /* pixels */
} nv_image_state_t;

/* vid_nv_tfc.c: texels stream in 64-bit packets, which the class holds
   until they complete a row. */
#define NV_TFC_HELD_PACKETS 512

typedef struct {
    nv_2d_texels_t held; /* the upload the packets held belong to */
    uint64_t       packets[NV_TFC_HELD_PACKETS];
    unsigned       held_packets;
} nv_tfc_state_t;

/* vid_nv_m2mf.c: the DMA registers, which M2MF copies by and other classes
   load: DMA_OFFSET_0 and _1, DMA_LENGTH, DMA_MISC (rows and format),
   DMA_PITCH, DVD_FORMAT and SIFM_MODE. */
typedef struct {
    uint32_t offset[2], pitch[2], width, rows, format;
    uint32_t dvd_format, sifm_mode;
} nv_m2mf_state_t;

/* vid_nv_d3d.c: the gfx3d state the Direct3D state translates to, but for the surfaces and texels a draw reaches,
   which each draw fills in, and what it was translated from and for. */
typedef struct {
    gfx3d_state_t        state;
    uint32_t             texture_offset[2][GFX3D_MAX_LEVELS]; /* each level's from the texture's first texel */
    uint32_t             texture_bytes[2];
    nv4_triangle_state_t source;       /* the state it was translated from */
    uint32_t             color_format; /* SURFACE_FORMAT color format */
    uint8_t              units;        /* the textures bound, a bit each */
    uint8_t              multitexture; /* class 55h */
    int8_t               drawable;     /* nv_d3d_translate's result */
    uint8_t              translated;   /* a draw translated it */
} nv_d3d_draw_t;

/* vid_nv_d3d.c: the TNT family's registers and the last translation. */
typedef struct {
    nv4_d3d_registers_t regs;
    nv_d3d_draw_t       draw;
} nv_d3d_state_t;

/* vid_nv_celsius.c: the gfx3d state the Celsius state translates to, but for the surfaces and texels a draw
   reaches, which each draw fills in, and what it was translated for. */
typedef struct {
    gfx3d_state_t state;
    uint32_t      texture_offset[2][GFX3D_MAX_LEVELS]; /* each level's from the texture's first texel */
    uint64_t      texture_bytes[2];                    /* the bytes a texture reads */
    float         texture_size[2][2];                  /* what its coordinates are divided by */
    uint32_t      palette[2][256];                     /* an INDEX8 texture's, read by each draw */
    uint32_t      color_format;                        /* SURFACE_FORMAT color format */
    uint8_t       depth_bits;
    uint8_t       units; /* the textures bound, a bit each */
    uint8_t       dma;   /* those of them DMA objects hold */
    uint8_t       texture_ok[2];
    uint8_t       drawable; /* 0: the state draws nothing gfx3d can */
    uint8_t       current;  /* no method changed the state since */
} nv10_celsius_draw_t;

/* vid_nv_celsius.c: the vertices of an open primitive and the words of an inline vertex not yet complete. The chip
   keeps them transformed in PIPE 0200h and in the current vertex, which the RMs save and restore with a channel; the
   model keeps them untransformed, past PIPE 0200h's 48 words, so it keeps them for each channel. */
typedef struct {
    nv10_celsius_vertex_t assembly[4];
    unsigned              vertex_count, odd_triangle;
    unsigned              inline_words;
    uint32_t              inline_data[32];
} nv10_celsius_open_t;

/* vid_nv_celsius.c: the Celsius state: PGRAPH's registers and PIPE, and the open primitive. */
typedef struct {
    uint16_t              vertex_dma, state_dma;
    uint32_t              viewport_clip[2][8], viewport_clip_mode;
    int32_t               target_clip[4];
    uint32_t              raster_control, transform_latch;
    uint32_t              raster_3f8;    /* 3F8h, of unknown use (envytools' old_unk3f8) */
    uint32_t              xf_staging[4]; /* PIPE 4470h: a transform row's words before its last (envytools' celsius_pipe_junk) */
    uint32_t              vertex_offset[8], vertex_format[8];
    nv10_celsius_raster_t raster;
    nv10_celsius_vertex_t vertex;
    uint32_t              primitive, pipe_vertex_control, pipe_vertex_state, pipe_vertex_components;
    uint32_t              primitive_open; /* 400F48h bit 8: BEGIN_END's flag, which state methods warn on */
    uint32_t              bundle_kept[2]; /* 400E7Ch bit 4 and 400F48h's class 55h bits: kept, of no known use here */
    uint32_t              ring[16][16];   /* PIPE 0800h, the ring of transformed vertices: the legacy classes' vertex slots */
    unsigned              inline_vertex_words;
    nv10_celsius_open_t   open;
    nv10_celsius_draw_t   draw;
} nv10_celsius_t;

/* vid_nv_celsius.c: PGRAPH has one set of Celsius registers and one PIPE, which the RMs switch between channels by
   MMIO; the open primitives of the channels it does not hold wait in `parked`. */
typedef struct {
    nv10_celsius_t      current;
    uint32_t            pipe_address;
    unsigned            open_channel; /* the channel whose open primitive current.open is */
    nv10_celsius_open_t parked[32];
} nv10_celsius_state_t;

typedef struct {
    uint32_t base, limit, pitch;
} nv10_tile_t;

typedef struct {
    uint32_t *blocks;
    int       active, aliases;
} nv10_tile_map_t;

typedef struct {
    uint32_t address[16];
    int      target;
    int      stored; /* the record is written; 0: its DMA object cannot take it */
} nv_notifier_t;

/* vid_nv_pgraph.c: streamed image data a class module holds until its rows complete. */
typedef struct {
    void (*settle)(struct nv_t *d); /* draws what the module holds; NULL: nothing held */
    unsigned channel, subchannel;
    uint16_t first, last; /* the methods that add to it */
    uint32_t begin, end;  /* the PGRAPH addresses it writes */
} nv_held_stream_t;

typedef struct {
    /* vid_nv_pgraph.c */
    nv_held_stream_t held;
    uint32_t         intr, intr_enable, ctx_control, ctx_user, access, state3d;
    uint32_t         debug[5]; /* DEBUG_0-DEBUG_4's writable bits; NV5 runs the 2D context and operation methods by DEBUG_3 */
    uint32_t         trap_addr, trap_data, trap_data_high, notify, status, source;
    nv_notifier_t    deferred_notifier;
    int              notify_deferred;
    uint32_t         fifo_stage_method, fifo_stage_data;
    uint32_t         current[5], context[8][5];
    uint32_t         context_valid, vertex_valid;
    uint32_t         saved_words[NV4_GRAPH_SAVED_WORDS];

    nv10_tile_t          tile[NV10_TILE_COUNT]; /* vid_nv_pfb.c */
    nv_surface_state_t   surface;
    nv_ctx_state_t       ctx;
    nv_xy_state_t        xy;
    nv_gdi_state_t       gdi;
    nv_image_state_t     image;
    nv_tfc_state_t       tfc;
    nv_m2mf_state_t      m2mf;
    nv_d3d_state_t       d3d;
    nv10_celsius_state_t celsius;
} nv_graph_t;

enum {
    PVIDEO_BASE,
    PVIDEO_LIMIT,
    PVIDEO_LUMINANCE,
    PVIDEO_CHROMINANCE,
    PVIDEO_OFFSET,
    PVIDEO_SIZE_IN,
    PVIDEO_POINT_IN,
    PVIDEO_DS_DX,
    PVIDEO_DT_DY,
    PVIDEO_POINT_OUT,
    PVIDEO_SIZE_OUT,
    PVIDEO_FORMAT,
    PVIDEO_REG_COUNT
};

/* vid_nv_pvideo.c: the overlay's registers, and the active buffer as scanout composes it. */
typedef struct {
    uint32_t        buffer[2][PVIDEO_REG_COUNT], active[PVIDEO_REG_COUNT];
    uint32_t        intr, intr_enable, pending, scanning, stop, key, active_key;
    uint32_t        stopping; /* the buffer a STOP ends at the next vblank, with its interrupt */
    unsigned        slot;
    int             display, dirty;
    gfx3d_overlay_t composite;
    uint32_t        limit;    /* the last byte of the source it reads */
    int             drawable; /* the format and sizes show anything */
} nv10_pvideo_t;

/* vid_nv4_pvideo.c: NV3's, NV4's and NV5's overlay registers as written (680200h-68028Ch), the buffers the frame on screen
   took when they were handed over, the buffer on screen, and whether one shows. */
typedef struct {
    uint32_t registers[(NV4_PVIDEO_CSC_ADJUST - NV4_PVIDEO_STEP_SIZE) / 4 + 1];
    unsigned scanning, shown;
    int      display;
} nv4_pvideo_t;

/* vid_nv_cursor.c: the cursor as scanout composes it, and the svga cursor it describes. A cursor in instance memory
   reads its rows through `ramin`, whose 16-byte pages run down video memory. */
#define NV_CURSOR_RAMIN_PAGES 128

typedef struct {
    gfx3d_cursor_t composite;
    hwcursor_t     described;
    gfx3d_memory_t ramin;
    uint32_t       ramin_pages[NV_CURSOR_RAMIN_PAGES];
    uint8_t        in_ramin; /* the rows come through `ramin` */
} nv10_cursor_t;

/* The color surface a 3D draw went to last, for a replay's frames. */
typedef struct {
    uint32_t offset, pitch;
    int      width, height;
    unsigned format; /* SURFACE_FORMAT color format; 0: nothing drawn */
} nv_gfx3d_frame_t;

/* What the textures of a Celsius draw read, for the batch its PGRAPH time joins. */
typedef struct {
    int      apart; /* every one bound is Morton-ordered in VRAM, at a range */
    unsigned count;
    uint64_t range[2][2];
} nv_gfx3d_texels_t;

/* The PGRAPH time of batched Celsius drawing: the batch's draws, what they cover, and their buffers, and what the
   batches completed cover, charged at the next synchronization. */
typedef struct {
    int              exists; /* Celsius drew in batches since the device started */
    unsigned         draws;
    gfx3d_coverage_t queued, done;
    const uint32_t  *pages; /* the tile map it draws through */
    gfx3d_buffer_t   color_buffer, depth_buffer;
    gfx3d_format_t   color_format;
    unsigned         depth_bits, depth_shift;
    int              depth_test, depth_write, stencil;
    uint8_t          stencil_write_mask;
    int              clip[4];
    uint64_t         color[2], depth[2]; /* the VRAM its colour and depth writes reach */
} nv_gfx3d_run_t;

/* The VRAM the PGRAPH addresses [begin, end) reach through the tile map, kept until the map changes. */
typedef struct {
    int      valid;
    uint64_t begin, end, vram[2];
} nv_gfx3d_run_vram_t;

/* A texture fetched from a DMA object, in memory of its own. Its bytes and the memory a draw samples them through
   are one block, so a held draw keeps its texture when a later draw fetches another. */
typedef struct {
    gfx3d_memory_t memory; /* over bytes, as many as the texture has */
    uint32_t       capacity;
    uint64_t       id; /* names its bytes for a renderer that keeps copies */
    uint8_t        bytes[];
} nv_gfx3d_staged_t;

/* A DMA texture kept across draws (nv_dma_texture): the key it was fetched under, and its bytes while the RAM they
   came from reads the same. */
typedef struct {
    uint32_t           instance, offset, bytes;
    uint64_t           used; /* when a draw last took it; 0: free */
    nv_gfx3d_staged_t *staged;
} nv_gfx3d_cached_t;

/* The DMA texture a texture unit fetched last, and the DMA target it came from (NV_DMA_TARGET_*). */
typedef struct {
    const gfx3d_memory_t *memory;
    unsigned              target;
} nv_gfx3d_fetched_t;

#define NV_GFX3D_CACHED       64
#define NV_GFX3D_CACHED_BYTES (64u << 20)

/* The renderer behind vid_nv_gfx3d.c. */
typedef struct {
    gfx3d_memory_t      vram;     /* VRAM as PGRAPH addresses it, through the tile map of a chip that tiles */
    gfx3d_renderer_t   *renderer; /* draws everything: 2D, Direct3D and Celsius */
    gfx3d_guard_t      *guard;    /* the CPU's accesses to VRAM the renderer may hold drawing over */
    uint32_t           *logical;  /* over tiled VRAM: the PGRAPH address of each VRAM block */
    int                 host;     /* the renderer runs on a host GPU */
    int                 holds;    /* it may hold drawing outside VRAM: on a host GPU, or on several threads */
    nv_gfx3d_run_t      run;
    nv_gfx3d_run_vram_t run_vram[2];       /* for colour rows, for depth rows */
    nv_gfx3d_staged_t  *staged[2], *fetch; /* each texture unit's DMA texture, and the bytes fetched last */
    nv_gfx3d_fetched_t  fetched[2];        /* where each texture unit's DMA texture came from */
    uint64_t            staged_id;
    nv_gfx3d_staged_t **retired; /* DMA textures that held draws may still sample */
    unsigned            retired_count, retired_capacity;
    size_t              retired_bytes;
    nv_gfx3d_cached_t   cached[NV_GFX3D_CACHED]; /* DMA textures in system memory, kept across draws */
    uint64_t            cached_clock;
    size_t              cached_bytes;
    nv_gfx3d_frame_t    target; /* the last 3D color target */
} nv_gfx3d_t;

#define NV_PGRAPH_BLOCKS 22

typedef struct nv_t {
    svga_t           svga;
    rom_t            rom;
    const nv_chip_t *chip;
    mem_mapping_t    mmio;
    mem_mapping_t    linear;
    uint8_t          pci[256];
    uint8_t          slot, irq;
    unsigned         channel_mask; /* PFIFO and PGRAPH channel IDs */
    uint32_t         bar[2];
    uint32_t         rma_address, rma_data;
    uint32_t         pbus_post[NV4_PBUS_POST_COUNT], strap, fb_boot, fb_config[2], fb_refctrl, fb_wr_prot;
    uint32_t         kept[NV_KEPT_WORDS]; /* the chip's kept registers, in its table's order */
    uint32_t         pbus_intr, pbus_intr_enable;
    uint32_t         pmedia[0x400]; /* PMEDIA, 200000h-200FFFh */
    uint32_t         pfb[0x400];    /* PFB, 100000h-100FFFh: the registers without behaviour of their own */
    uint32_t         pmc_soft_intr; /* PMC_INTR_0 bit 31 */
    int              crtc_unlocked; /* SR06: 1 unlocked; CR1F: what it reads, 3 unlocked */
    uint8_t          ar13;          /* AR13 as written: VGA scanout pans by it, extended scanout does not */
    uint32_t         pramdac_video_intr, pramdac_video_intr_enable;
    uint32_t         scanout_bandwidth; /* the bytes a second scanout reads */
    nv3_state_t      nv3;
    nv10_tile_t      fb_tile[NV10_TILE_COUNT];
    nv10_tile_map_t  fb_map, graph_map;
    nv10_pvideo_t    pvideo; /* and, before NV10, the composite of their overlay */
    nv4_pvideo_t     overlay;
    uint32_t         pll[4];
    uint32_t         ramdac_general, ramdac_test_control, fp_tg_control, fp_debug_0;
    uint32_t         direct_color[0x10000]; /* each 15 or 16 bpp pixel through the palette, at depth direct_color_bpp */
    uint8_t          direct_color_bpp;      /* 0 until the next pixel after a palette or depth change */
    uint32_t         pmc_enable, pmc_intr_enable, ptimer_alarm;
    uint32_t         ptimer_intr, ptimer_intr_enable;
    uint32_t         pcrtc_intr, pcrtc_intr_enable;
    uint32_t         pcrtc_start, pcrtc_config;
    int              line_pixels;   /* a line's pixels as the CRTC scans them, before the svga core doubles a low-res mode */
    uint32_t         pcrtc_gpio;    /* the GPIO register, where the chip has one */
    uint8_t          start_pending; /* the start address the HSYNC selects waits for the frame's last line */
    /* a tiled aperture's scanout address remap (nv10_scanout_address), put over the svga core's own */
    uint32_t (*scanout_remap)(svga_t *s, uint32_t address);
    int                        scanout_pan; /* the frame's byte pan through that remap, in pixels the svga core pans by (scrollcache) */
    uint32_t                   cursor_offset, cursor_config, cursor_position, cursor_sync;
    nv10_cursor_t              cursor;
    uint16_t                   ptimer_div, ptimer_mul;
    uint64_t                   ptimer_tsc, ptimer_ticks;
    double                     ptimer_fraction;
    pc_timer_t                 ptimer_event, graph_event;
    pc_timer_t                 dma_event; /* the DMA pusher may run: the bus has carried the words it was started on */
    uint64_t                   bus_free;  /* tsc when the card's transfers as a bus master end */
    int                        trace, trace_errors, trace_bus;
    int                        trace_irq_level;
    unsigned                   trace_reads, trace_celsius_draws;
    int                        trace_method_blocked;
    void                      *ddc_gpio, *secondary_ddc_gpio, *ddc;
    nv_fifo_t                  fifo;
    nv_graph_t                 graph;
    nv_register_block_t        graph_blocks[NV_PGRAPH_BLOCKS];
    const nv_register_block_t *bar0[NV4_APERTURE_SIZE >> 12]; /* engine of each 4 KB BAR0 page */
    unsigned                   graph_block_count;
    const nv_class_t          *classes[256];
    nv_gfx3d_t                 gfx3d;
    nv_trace_t                *inputs;
    int                        software_3d; /* the board's "gpu" option is off: 3D draws in software */
} nv_t;

enum {
    NV10_2D_CHROMA,
    NV10_2D_PATTERN,
    NV10_2D_ROP,
    NV10_2D_BETA,
    NV10_2D_BETA4,
    NV10_2D_CLIP,
    NV1_2D_PATTERN, /* NV1's pattern 18h, at the pattern's bit */
    NV3_2D_DST,     /* NV3's destination surface 58h */
    NV3_2D_SRC,     /* NV3's source surface 59h */
    NV1_2D_CHROMA,  /* NV1's chroma: 57h, 17h on the NV10 family */
    NV3_3D_COLOR,   /* NV3's colour surface 5Ah, at the 3D colour surface's bit */
    NV3_3D_ZETA     /* NV3's zeta surface 5Bh */
};

/* Which context object each NV10 context method binds. */
extern const uint8_t nv10_context_slots_ifc[6];   /* chroma, clip, pattern, ROP, beta, beta4 */
extern const uint8_t nv10_context_slots_image[5]; /* chroma, pattern, ROP, beta, beta4 */
extern const uint8_t nv10_context_slots_solid[5]; /* clip, pattern, ROP, beta, beta4 */
extern const uint8_t nv4_context_slots_gdi[4];    /* pattern, ROP, beta, beta4 */
extern const uint8_t nv3_context_slots_gdi[4];    /* NV1 pattern, ROP, beta, NV3 destination */
extern const uint8_t nv1_context_slots_solid[5];  /* clip, NV1 pattern, ROP, beta, NV3 destination */
extern const uint8_t nv1_context_slots_ifc[6];    /* NV1 chroma, clip, NV1 pattern, ROP, beta, NV3 destination */
extern const uint8_t nv1_context_slots_sifc[5];   /* NV1 chroma, NV1 pattern, ROP, beta, NV3 destination */
extern const uint8_t nv3_context_slots_d3d0[3];   /* clip, NV3 colour, NV3 zeta */
extern const uint8_t nv1_context_slots_blit[7];   /* NV1 chroma, clip, NV1 pattern, ROP, beta, NV3 source and
                                                     destination */

/* The DMA objects nv_bind_dma binds. */
enum {
    NV_BIND_NOTIFIER,  /* high half of context word 1 */
    NV_BIND_DMA_A,     /* low half of context word 2 */
    NV_BIND_DMA_B,     /* high half of context word 2 */
    NV_BIND_DMA_A_WORD /* all of context word 2, as M2MF binds its input (current behaviour) */
};

/* PFB: the VRAM accesses drawing loops make per byte (vid_nv_pfb.c has the rest). */
static inline uint32_t
nv10_pfb_map_address(const nv10_tile_map_t *map, uint32_t addr)
{
    if (!map->active)
        return addr;
    // The entry's low bits swap the parts of the block they name (NV15's 128-bit DDR swap).
    return map->blocks[addr / NV10_TILE_BLOCK] ^ (addr & (NV10_TILE_BLOCK - 1));
}

static inline void
nv_pfb_vram_writeb(nv_t *d, uint32_t addr, uint8_t value)
{
    d->svga.vram[addr]              = value;
    d->svga.changedvram[addr >> 12] = d->svga.monitor->mon_changeframecount;
}

/* PFB_PRAMIN_WR_PROT (envytools nv10_pfb.xml): with ENABLE set, VRAM from its size less (MASK + 1) * 64 KiB to the
   end takes writes through PRAMIN only; the host's and PGRAPH's writes there are dropped. */
static inline int
nv_pfb_write_protected(const nv_t *d, uint32_t addr)
{
    const uint32_t blocks = ((d->fb_wr_prot & NV10_PFB_WR_PROT_MASK) >> 4) + 1;
    return (d->fb_wr_prot & NV10_PFB_WR_PROT_ENABLE) && addr >= d->svga.vram_mask + 1 - blocks * 0x10000u;
}

static inline uint32_t
nv_pfb_vram_readl(const nv_t *d, uint32_t addr)
{
    const uint8_t *bytes = &d->svga.vram[addr];
    return bytes[0] | ((uint32_t) bytes[1] << 8) | ((uint32_t) bytes[2] << 16) | ((uint32_t) bytes[3] << 24);
}

static inline uint8_t
nv_pfb_graph_readb(const nv_t *d, uint32_t address)
{
    return d->svga.vram[nv10_pfb_map_address(&d->graph_map, address)];
}

static inline void
nv_pfb_graph_writeb(nv_t *d, uint32_t address, uint8_t value)
{
    const uint32_t offset = nv10_pfb_map_address(&d->graph_map, address);
    if (!nv_pfb_write_protected(d, offset))
        nv_pfb_vram_writeb(d, offset, value);
}

static inline uint32_t
nv_pfb_aperture_address(const nv_t *d, uint32_t address)
{
    return nv10_pfb_map_address(&d->fb_map, address & d->svga.vram_mask);
}

/* The VRAM block each 256-byte block of a PGRAPH address reaches, its low bits the swap, or NULL without tiling. */
static inline const uint32_t *
nv_pfb_graph_blocks(const nv_t *d)
{
    return d->graph_map.active ? d->graph_map.blocks : NULL;
}

/* vid_nv3.c */
extern const nv_chip_t nv3_chip;
extern const nv_chip_t nv3t_chip;
extern const nv_chip_t nv3_ct6730_chip;

/* vid_nv3_prm.c */
uint8_t                          nv3_rma_in(nv_t *d, uint16_t port);
void                             nv3_rma_out(nv_t *d, uint16_t port, uint8_t value);
extern const nv_register_block_t nv3_prm_registers;
extern const nv_register_block_t nv3_prma_registers;
extern const nv_register_block_t nv_prmvga_registers; /* vid_nv_vga.c */

/* vid_nv3_pfifo.c */
void                             nv3_pfifo_reset(nv_t *d);
void                             nv3_pfifo_pull(nv_t *d);
void                             nv3_pfifo_dma_start(void *priv);
int                              nv3_pfifo_pending(const nv_t *d);
extern const nv_register_block_t nv3_pfifo_registers;
extern const nv_register_block_t nv3_user_registers;

/* vid_nv3_pgraph.c */
void                             nv3_pgraph_init(nv_t *d);
void                             nv3_pgraph_reset(nv_t *d);
int                              nv3_pgraph_accept(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method,
                                                   uint32_t data, uint32_t context);
void                             nv3_pgraph_submit(nv_t *d, uint32_t channel, unsigned subchannel, uint32_t method,
                                                   uint32_t data, uint32_t context);
uint32_t                         nv3_pgraph_get(const nv_t *d, uint32_t reg);
uint32_t                        *nv3_pgraph_reg(nv_t *d, uint32_t reg);
void                             nv3_pgraph_raise(nv_t *d, uint32_t intr);
void                             nv3_pgraph_charge(nv_t *d, uint64_t engine_cycles, uint64_t vram_bytes,
                                                   uint32_t unit);
void                             nv3_pgraph_notify(nv_t *d, uint32_t instance, unsigned slot, nv3_awaken_t awaken);
uint64_t                         nv3_pgraph_now(nv_t *d);
void                             nv3_pgraph_service(nv_t *d);
void                             nv3_pgraph_timer(void *priv);
void                             nv3_pgraph_vblank(nv_t *d);
int                              nv3_pgraph_pending(const nv_t *d);
int                              nv3_pgraph_dma_pending(const nv_t *d);
int                              nv3_pgraph_vblank_pending(const nv_t *d);
nv3_dma_t                        nv3_dma_object(nv_t *d, uint32_t instance);
unsigned                         nv3_dma_target(const nv3_dma_t *dma);
int                              nv3_dma_translate(nv_t *d, const nv3_dma_t *dma, uint32_t offset, int write,
                                                   uint32_t *address, int *vram);
extern const nv_register_block_t nv3_pgraph_registers;

/* vid_nv_pmedia.c */
int                              nv_pmedia_pending(const nv_t *d);
extern const nv_register_block_t nv_pmedia_registers;

/* vid_nv3_classes.c */
void                    nv3_classes_init(nv_t *d);
void                    nv3_classes_reset(nv_t *d, int full);
int                     nv3_prep_draw(nv_t *d, uint32_t required, int noclip, uint32_t clear_after);
nv_2d_rect_t            nv3_clip_bounds(const nv_t *d, int canvas_only);
void                    nv3_dma_read(nv_t *d, const nv3_dma_t *dma, uint32_t offset, uint8_t *dest, uint32_t size);
extern const nv_class_t nv3_beta_class, nv3_rop_class, nv3_chroma_class, nv3_plane_class, nv3_clip_class,
    nv3_pattern_class, nv3_rect_class, nv3_point_class, nv3_line_class, nv3_lin_class, nv3_triangle_class,
    nv3_gdi_class, nv3_m2mf_class, nv3_sifm_class, nv3_blit_class, nv3_ifc_class, nv3_bitmap_class, nv3_itm_class,
    nv3_sifc_class, nv3_zpoint_class, nv3_surface_class;

/* vid_nv4.c */
extern const nv_chip_t         nv4_chip;
extern const nv_class_t *const nv4_classes[], *const nv5_classes[];
extern const nv_register_block_t *const nv4_bar0[];
extern const nv_engines_t               nv4_engines;
extern const nv_interrupt_t             nv4_pmc_interrupts[];
extern const nv_interrupt_t             nv10_pmc_interrupts[];
/* The classes every chip from NV4 on has, by envytools' hardware test of invalid classes (hwtest/nv04_pgraph.cc).
   64h-66h are the TNT's operation classes and image classes from the TNT2 on. */
#define NV4_HW_CLASSES                                                                                                   \
    NV1_BETA_CLASS, NV1_CHROMA_CLASS, NV1_PATTERN_CLASS, NV1_CLIP_CLASS, NV1_LIN_CLASS, NV1_TRI_CLASS,                   \
        NV1_RECT_CLASS, NV1_BLIT_CLASS, NV1_IFC_CLASS, NV3_SIFC_CLASS, NV3_SIFM_CLASS, NV4_DVD_SUBPICTURE_CLASS,         \
        NV3_M2MF_CLASS, NV4_SURFACE_2D_CLASS, NV3_ROP_CLASS, NV4_PATTERN_CLASS, NV4_GDI_CLASS, NV3_GDI_CLASS,            \
        NV4_SURFACE_SWZ_CLASS, NV4_SURFACE_3D_CLASS, NV4_TEXTURED_TRIANGLE_CLASS, NV4_MULTITEX_TRIANGLE_CLASS,           \
        NV4_CHROMA_CLASS, NV3_SURFACE_DST_CLASS, NV3_SURFACE_SRC_CLASS, NV3_SURFACE_COLOR_CLASS, NV3_SURFACE_ZETA_CLASS, \
        NV4_LIN_CLASS, NV4_TRI_CLASS, NV4_RECT_CLASS, NV4_BLIT_CLASS, NV4_INDEX_CLASS, NV4_IFC_CLASS, NV5_INDEX_CLASS,   \
        NV5_IFC_CLASS, NV5_SIFC_CLASS, NV4_BETA4_CLASS, NV4_SIFC_CLASS, NV4_SIFM_CLASS
extern const uint8_t nv4_hw_classes[], nv5_hw_classes[];

/* vid_nv5.c */
extern const nv_chip_t nv5_chip;

/* vid_nv10.c, vid_nv15.c */
extern const nv_chip_t                  nv10_chip, nv15_chip;
extern const uint8_t                    nv10_hw_classes[], nv15_hw_classes[];
extern const nv_register_block_t *const nv10_bar0[];

/* vid_nv_bus.c */
void     nv_bus_init(const nv_t *d);
void     nv_bus_wait(const nv_t *d, int write, unsigned size);
uint64_t nv_bus_master(nv_t *d, unsigned target, uint32_t bytes);

/* vid_nv_device.c */
void    *nv_device_init(const device_t *info, const nv_chip_t *chip);
void     nv_device_close(void *priv);
void     nv_device_reset(void *priv);
void     nv_device_speed_changed(void *priv);
void     nv_device_force_redraw(void *priv);
void     nv_device_update_mappings(nv_t *d);
void     nv_device_update_vga_window(nv_t *d);
uint32_t nv_bar0_read(nv_t *d, uint32_t offset, unsigned size);
void     nv_bar0_write(nv_t *d, uint32_t offset, uint32_t value, unsigned size);
uint8_t  nv_bar1_read(nv_t *d, uint32_t offset);
void     nv_bar1_write(nv_t *d, uint32_t offset, uint8_t value);

/* vid_nv_mmio.c */
void                             nv_mmio_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t                         nv_mmio_read(nv_t *d, uint32_t addr, unsigned size);
uint8_t                          nv_mmio_read_register(nv_t *d, uint32_t addr);
int                              nv_mmio_bytewise(const nv_t *d, uint32_t addr);
int                              nv_mmio_write_byte(nv_t *d, uint32_t addr, uint8_t value);
uint32_t                         nv_mmio_read_lanes(nv_t *d, uint32_t addr, unsigned size);
void                             nv_mmio_write_lanes(nv_t *d, uint32_t addr, uint32_t value, unsigned size);
void                             nv_mmio_init(nv_t *d);
uint32_t                         nv_kept_read(const nv_t *d, uint32_t addr);
void                             nv_kept_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pextdev_registers;

/* vid_nv_pci.c */
uint8_t                          nv_pci_read(int func, int addr, int len, void *priv);
uint32_t                         nv_pbus_read(nv_t *d, uint32_t addr, int completes);
int                              nv_pbus_pending(const nv_t *d);
void                             nv_pbus_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv_pci_write(int func, int addr, int len, uint8_t value, void *priv);
void                             nv_pci_capabilities(nv_t *d);
extern const nv_register_block_t nv_pbus_registers;

/* vid_nv_pmc.c */
int                              nv_pmc_enabled(const nv_t *d, uint32_t engine);
void                             nv_pmc_update_irq(nv_t *d);
uint32_t                         nv_pmc_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pmc_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pmc_registers;

/* vid_nv_ptimer.c */
void                             nv_ptimer_update(nv_t *d);
void                             nv_ptimer_schedule(nv_t *d);
void                             nv_ptimer_fire(void *priv);
uint64_t                         nv_ptimer_time(nv_t *d);
int                              nv_ptimer_pending(const nv_t *d);
uint32_t                         nv_ptimer_read(nv_t *d, uint32_t addr, int completes);
void                             nv_ptimer_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_ptimer_registers;

/* vid_nv_pfb.c */
int                              nv_pfb_init(nv_t *d);
void                             nv_pfb_close(nv_t *d);
void                             nv_pfb_reset(nv_t *d);
void                             nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value);
unsigned                         nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length);
uint32_t                         nv10_pfb_graph_tile_read(nv_t *d, uint32_t addr, int completes);
void                             nv10_pfb_graph_tile_write(nv_t *d, uint32_t addr, uint32_t value);
int                              nv10_pfb_aperture_tiled(const nv_t *d);
int                              nv10_pfb_graph_map_matches(const nv_t *d);
int                              nv10_pfb_graph_aliased(const nv_t *d);
void                             nv10_pfb_clear_graph_map(nv_t *d);
uint32_t                         nv_pfb_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfb_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pfb_registers;

/* vid_nv_vga.c */
extern const uint32_t nv4_vga_aliases[][2];
uint16_t              nv_vga_alias(const nv_t *d, uint32_t addr);
uint8_t               nv4_rma_in(nv_t *d, uint16_t port);
void                  nv4_rma_out(nv_t *d, uint16_t port, uint8_t value);
void                  nv_vga_recalc(svga_t *s);
void                  nv_vga_extended_reset(svga_t *s);
void                  nv_vga_pixel_format_changed(svga_t *s);
uint32_t              nv_vga_direct_color(svga_t *s, uint16_t color, uint8_t bpp);
void                  nv_vga_frame_start(svga_t *s);
void                  nv_vga_vsync(svga_t *s);
void                  nv_vga_line(svga_t *s);
void                  nv_vga_scanout_remap(svga_t *s);
void                  nv_vga_scanout_line(svga_t *s);
void                  nv_vga_recalctimings(nv_t *d);
uint8_t               nv_vga_in(uint16_t port, void *priv);
void                  nv_vga_out(uint16_t port, uint8_t value, void *priv);

/* vid_nv_pcrtc.c */
int                              nv_pcrtc_selects_start(const nv_t *d);
int                              nv_pcrtc_start_at_frame(const nv_t *d);
void                             nv_pcrtc_scanout_latch(nv_t *d);
void                             nv_pcrtc_start_changed(nv_t *d);
int                              nv_pcrtc_pending(const nv_t *d);
uint32_t                         nv_pcrtc_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pcrtc_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv10_pcrtc_sync_scanout(svga_t *s);
void                             nv_pcrtc_vblank(svga_t *s);
extern const nv_register_block_t nv_pcrtc_registers;

/* vid_nv_pramdac.c */
uint32_t                         nv_pramdac_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pramdac_write(nv_t *d, uint32_t addr, uint32_t value);
double                           nv_pramdac_core_clock(const nv_t *d);
double                           nv_pramdac_memory_clock(const nv_t *d);
double                           nv_pramdac_pixel_clock(const nv_t *d);
int                              nv_pramdac_rgb555(const nv_t *d);
int                              nv_pramdac_video_pending(const nv_t *d);
extern const nv_register_block_t nv_pramdac_registers;

/* vid_nv_cursor.c */
int  nv_has_cursor(const nv_t *d);
void nv10_cursor_update(nv_t *d);
void nv10_cursor_crtc_write(nv_t *d, uint8_t index);
void nv10_cursor_draw(svga_t *svga, int displine);
/* The image row a cursor shows on its line `line` (from its first): a double-scanned cursor's rows take two lines. */
int nv10_cursor_row(const hwcursor_t *cursor, int line);
/* 1 where the svga core draws each pixel the CRTC scans on two columns (a 320-wide mode on 400 lines or more, as
   vid_svga.c doubles it to keep 4:3), else 0: the cursor and the overlay cover as many. */
static inline unsigned
nv_pixel_shift(const nv_t *d)
{
    return d->line_pixels > 0 && d->svga.hdisp >= 2 * d->line_pixels;
}
/* Where the screen's first pixel lands in the svga core's line: a pel pan (scrollcache) draws the picture that far
   left of it; the cursor and the overlay are placed on the screen. */
static inline int
nv_scanout_origin(const svga_t *s)
{
    return s->x_add + s->scrollcache;
}
int nv10_cursor_read(const nv_t *d, uint32_t addr, uint32_t *value);
int nv10_cursor_write(nv_t *d, uint32_t addr, uint32_t value);

/* vid_nv4_pvideo.c */
int                       nv4_pvideo_owns(uint32_t addr);
uint32_t                  nv4_pvideo_read(nv_t *d, uint32_t addr);
void                      nv4_pvideo_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_overlay_t nv4_pvideo;

/* vid_nv_pvideo.c */
uint32_t                         nv10_pvideo_read(nv_t *d, uint32_t addr, int completes);
void                             nv10_pvideo_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv10_pvideo_reset(nv_t *d);
uint32_t                         nv_pvideo_key(nv_t *d, uint32_t key);
void                             nv10_pvideo_latch(nv_t *d);
void                             nv10_pvideo_draw(svga_t *svga, int displine);
int                              nv10_pvideo_pending(const nv_t *d);
int                              nv10_pvideo_queued(const nv_t *d);
int                              nv10_pvideo_source(const nv_t *d, uint32_t *start, uint32_t *size);
extern const nv_register_block_t nv10_pvideo_registers;
extern const nv_overlay_t        nv10_pvideo;

/* vid_nv_pfifo.c */
void                             nv_pfifo_service(nv_t *d);
void                             nv_pfifo_dma_start(void *priv);
uint32_t                         nv_pfifo_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfifo_write(nv_t *d, uint32_t addr, uint32_t value);
uint32_t                         nv_pfifo_user_read(nv_t *d, uint32_t addr, int completes);
void                             nv_pfifo_user_write(nv_t *d, uint32_t addr, uint32_t value);
void                             nv_pfifo_reset(nv_t *d);
int                              nv_pfifo_dma_active(const nv_t *d);
int                              nv_pfifo_pending(const nv_t *d);
extern const nv_register_block_t nv_pfifo_registers;
extern const nv_register_block_t nv_pfifo_user_registers;

/* vid_nv_ramht.c */
uint32_t                         nv_ramin_address(const nv_t *d, uint32_t offset);
uint32_t                         nv_ramin_readl(nv_t *d, uint32_t offset);
uint32_t                         nv_ramht_lookup(nv_t *d, uint32_t ramht, unsigned channel, uint32_t handle);
extern const nv_register_block_t nv_ramin_registers;

/* vid_nv_bind.c */
void nv_bind_load(nv_t *d, unsigned subchannel, uint32_t data);
void nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value);
void nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance);
void nv_bind_dma_aligned(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance);
int  nv_dma_faults(const nv_t *d, int null, int wrong);
int  nv_dma_unaligned(nv_t *d, uint32_t instance);
void nv_bind_surface_3d(nv_t *d, unsigned subchannel, int nv10, uint32_t instance);
void nv10_bind_surface_2d(nv_t *d, unsigned subchannel, int swizzled, uint32_t instance);
void nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance);
void nv10_bind_operation(nv_t *d, unsigned subchannel, unsigned operations, uint32_t data);
void nv4_bind_patch(nv_t *d, unsigned subchannel, uint32_t data);

/* vid_nv_dma.c */
int                   nv_dma_load(nv_t *d, unsigned instance, nv_dma_t *dma);
unsigned              nv_dma_span(nv_t *d, const nv_dma_t *dma, uint64_t offset, int write, uint32_t *address);
uint8_t               nv_dma_bus_readb(const nv_t *d, uint32_t address);
uint32_t              nv_dma_bus_readl(const nv_t *d, uint32_t address);
const uint8_t        *nv_dma_system_ptr(const nv_t *d, uint32_t address, unsigned length);
void                  nv_dma_bus_read(const nv_t *d, uint32_t address, uint8_t *dest, unsigned length);
void                  nv_dma_bus_write(const nv_t *d, uint32_t address, const uint8_t *src, unsigned length);
int                   nv_dma_read(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size);
const gfx3d_memory_t *nv_dma_texture(nv_t *d, unsigned unit, uint32_t instance, uint32_t offset, uint32_t bytes,
                                     uint64_t *id);
int                   nv_dma_notifier_address(nv_t *d, unsigned instance, unsigned slot, nv_notifier_t *notifier);
void                  nv_dma_store_notifier(nv_t *d, const nv_notifier_t *notifier, uint16_t completion);
int                   nv_dma_write_notifier(nv_t *d, unsigned instance, unsigned slot, uint16_t completion);

/* vid_nv_pgraph.c */
uint32_t                        *nv_pgraph_context(nv_t *d, unsigned subchannel);
uint32_t                        *nv_pgraph_object(nv_t *d, unsigned subchannel);
uint32_t                         nv_pgraph_valid(const nv_t *d);
void                             nv_pgraph_set_valid(nv_t *d, uint32_t clear, uint32_t set);
void                             nv_pgraph_error(nv_t *d, uint32_t source);
void                             nv_pgraph_missing_hw(nv_t *d);
void                             nv_pgraph_data_error(nv_t *d);
int                              nv_pgraph_data_valid(nv_t *d, int valid);
void                             nv_pgraph_state_error(nv_t *d);
void                             nv_pgraph_warning(nv_t *d, unsigned code);
void                             nv_pgraph_warning_method(nv_t *d, unsigned subchannel, uint32_t data);
const nv_class_t                *nv_pgraph_class(const nv_t *d, unsigned id);
uint32_t                         nv_pgraph_vertex_valid(const nv_t *d);
void                             nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set);
uint32_t                         nv_pgraph_valid2(nv_t *d);
void                             nv_pgraph_set_valid2(nv_t *d, uint32_t clear, uint32_t set);
unsigned                         nv_pgraph_channel(const nv_t *d);
int                              nv_pgraph_loaded(const nv_t *d);
void                             nv_pgraph_interrupt(nv_t *d, uint32_t intr);
void                             nv_pgraph_init(nv_t *d);
int                              nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data, int gated);
int                              nv10_pgraph_run_stage(nv_t *d);
int                              nv_pgraph_notify_armed(const nv_t *d);
int                              nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry);
void                             nv_pgraph_reset(nv_t *d);
int                              nv_pgraph_pending(const nv_t *d);
void                             nv_pgraph_finish_work(void *priv);
void                             nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes);
void                             nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes,
                                                         uint64_t count);
uint32_t                         nv_pgraph_register(nv_t *d, uint32_t addr);
void                             nv_pgraph_set_register(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_register_block_t nv_pgraph_registers;

/* vid_nv_held.c */
void nv_pgraph_hold(nv_t *d, unsigned subchannel, unsigned first, unsigned last, void (*settle)(nv_t *d));
void nv_pgraph_hold_bytes(nv_t *d, uint32_t begin, uint32_t end);
int  nv_pgraph_held_continues(const nv_t *d, unsigned channel, uint32_t entry);
void nv_pgraph_draw_held(nv_t *d);
void nv_pgraph_settle_over(nv_t *d, uint32_t address, uint32_t size);

/* Whether a class module holds streamed data. */
static inline int
nv_pgraph_holding(const nv_t *d)
{
    return d->graph.held.settle != NULL;
}

/* Draws the streamed data a class module holds, if any: what each host access and engine read checks first. */
static inline void
nv_pgraph_settle(nv_t *d)
{
    if (nv_pgraph_holding(d))
        nv_pgraph_draw_held(d);
}

/* vid_nv_ctx.c */
int                     nv_ctx_2d_format(nv_t *d, const nv_class_t *cls, unsigned subchannel, unsigned method, uint32_t data);
void                    nv_ctx_clip(const nv_t *d, nv_2d_rect_t *clip);
void                    nv_ctx_object_clip(const nv_t *d, nv_2d_rect_t *clip);
void                    nv_ctx_open_object_clip(nv_t *d);
void                    nv_ctx_clip_3d(const nv_t *d, int32_t clip[4]);
void                    nv_ctx_set_clip(nv_t *d, const nv_class_t *cls, unsigned which, unsigned corner, uint32_t data);
void                    nv_ctx_set_clip_size(nv_t *d, const nv_class_t *cls, uint32_t data);
void                    nv_ctx_set_clip_axis(nv_t *d, const nv_class_t *cls, unsigned which, unsigned axis, uint32_t data);
uint32_t                nv_ctx_mono_word(nv_t *d, unsigned subchannel, uint32_t word);
uint32_t                nv_ctx_bitmap_color0(const nv_t *d);
void                    nv_ctx_set_bitmap_color0(nv_t *d, uint32_t color);
void                    nv_ctx_bitmap_color0_method(nv_t *d, const nv_class_t *cls, unsigned subchannel, uint32_t data);
unsigned                nv_ctx_nv1_format(unsigned format);
void                    nv_ctx_combine(nv_t *d, uint32_t context_a, nv_2d_combine_t *combine);
int                     nv_ctx_can_draw(nv_t *d, uint32_t context_a, uint32_t bound, uint32_t valid, unsigned format);
void                    nv_ctx_color_key(const nv_t *d, uint32_t context_a, const nv_2d_surface_t *surface, nv_2d_key_t *key);
uint32_t                nv_ctx_image(nv_t *d, uint32_t context_a, nv_2d_image_t *image);
uint32_t                nv_ctx_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_ctx_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv_ctx_clip_class;
extern const nv_class_t nv_ctx_rop_class;
extern const nv_class_t nv_ctx_pattern_class, nv1_ctx_pattern_class;
extern const nv_class_t nv_ctx_chroma_class, nv1_ctx_chroma_class;
extern const nv_class_t nv1_ctx_beta_class;
extern const nv_class_t nv4_op_clip_class, nv4_op_blend_and_class, nv4_op_rop_and_class, nv4_op_chroma_class,
    nv4_op_srccopy_and_class, nv4_op_srccopy_class, nv4_op_srccopy_premult_class, nv4_op_blend_premult_class;
extern const nv_class_t nv_ctx_beta4_class;

/* vid_nv_surface.c */
uint32_t                nv_surface_2d_bound_mask(const nv_t *d);
uint32_t                nv_surface_formats(const nv_t *d);
uint32_t                nv_surface_type(const nv_t *d);
void                    nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface);
void                    nv_surface_2d_destination(const nv_t *d, nv_2d_surface_t *surface);
void                    nv_surface_2d_source(const nv_t *d, nv_2d_surface_t *surface);
uint32_t                nv_surface_2d_target(const nv_t *d, uint32_t context_a, nv_2d_surface_t *surface);
void                    nv_surface_swizzled(const nv_t *d, unsigned bytes, nv_2d_surface_t *surface);
void                    nv_surface_3d(const nv_t *d, unsigned index, unsigned bytes, int swizzled,
                                      nv_2d_surface_t *surface);
void                    nv_surface_set_pitch(nv_t *d, unsigned index, uint32_t pitch);
void                    nv_surface_set_offset(nv_t *d, unsigned index, uint32_t offset);
void                    nv_surface_reset(nv_t *d);
int                     nv_surface_flip_method(nv_t *d, unsigned base, unsigned method, uint32_t data);
void                    nv_surface_flip_increment(nv_t *d, uint32_t value);
void                    nv_surface_flip_vblank(nv_t *d);
uint32_t                nv_surface_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_surface_register_write(nv_t *d, uint32_t addr, uint32_t value);
void                    nv_surface_bind(nv_t *d, unsigned index, unsigned expected, unsigned alignment_mask,
                                        uint32_t instance);
void                    nv_surface_pitch_pair(nv_t *d, unsigned low, unsigned high, int align64, uint32_t data);
void                    nv_surface_offset(nv_t *d, unsigned index, uint32_t alignment_mask, uint32_t data);
void                    nv_surface_3d_format(nv_t *d, int celsius, uint32_t data);
extern const nv_class_t nv_surface_2d_class;
extern const nv_class_t nv10_surface_2d_class;
extern const nv_class_t nv_surface_swizzled_class, nv15_surface_swizzled_class;
extern const nv_class_t nv_surface_3d_class;
extern const nv_class_t nv10_surface_3d_class;

/* vid_nv_xy.c: nv_xy_set_size's sizes and nv_xy_cursor's form. A joint size is one method's SIZE_IN and SIZE_OUT
   at once (GDI group C, the texture upload); a stretched image keeps its point in 12.4 in vertex 4's high halves. */
enum {
    NV_XY_SIZE_IN     = 1,
    NV_XY_SIZE_OUT    = 2,
    NV_XY_SIZE_BITMAP = 4, /* a bitmap's: one narrower than 20h sets XY_C bit 12 */
    NV_XY_STRETCHED   = 2
};
/* How a vertex method takes its point (envytools' VTX_FIRST, VTX_POLY, VTX_IFC and VTX_NOCLIP), with the coordinates
   it gives: a packed point, or a 32-bit X or Y. */
enum {
    NV_VTX_X      = 1,
    NV_VTX_Y      = 2,
    NV_VTX_XY     = 3,
    NV_VTX_FIRST  = 4,  /* starts a shape: the vertex id clears */
    NV_VTX_POLY   = 8,  /* continues a polyline or mesh */
    NV_VTX_IMAGE  = 16, /* an image's point, vertex 4 */
    NV_VTX_NOCLIP = 32  /* the unclipped GDI rectangle: Y in bits 15:0, X in 31:16 */
};
/* What a data word does (nv_xy_set_data). */
enum {
    NV_XY_DATA_DRAWS  = 1, /* it draws: a pair's second word, or any other */
    NV_XY_DATA_BITMAP = 2  /* a bitmap's */
};
int32_t       *nv_xy_vertex(nv_t *d, unsigned index);
unsigned       nv_xy_vertex_id(const nv_t *d);
void           nv_xy_set_vertex_id(nv_t *d, unsigned id);
void           nv_xy_change_b(nv_t *d, unsigned which, uint32_t clear, uint32_t set);
void           nv_xy_change_c(nv_t *d, uint32_t clear, uint32_t set);
unsigned       nv_xy_clip_status(const nv_t *d, const nv_class_t *cls, unsigned axis, int32_t coordinate);
void           nv_xy_set_status(nv_t *d, const nv_class_t *cls, unsigned axis, unsigned index, int carry, int out,
                                int overflow, unsigned status);
unsigned       nv_xy_take_vertex(nv_t *d, const nv_class_t *cls, unsigned how, int32_t x, int32_t y);
unsigned       nv_xy_take_point(nv_t *d, const nv_class_t *cls, unsigned how, uint32_t point);
void           nv_xy_take_size(nv_t *d, const nv_class_t *cls, unsigned how, uint32_t size);
uint32_t       nv_xy_misc24(const nv_t *d, unsigned index);
void           nv_xy_set_misc24(nv_t *d, unsigned index, uint32_t value);
uint32_t       nv_xy_misc32(const nv_t *d, unsigned index);
void           nv_xy_set_misc32(nv_t *d, unsigned index, uint32_t value);
void           nv_xy_set_size(nv_t *d, const nv_class_t *cls, unsigned sizes, uint32_t size);
void           nv_xy_set_step(nv_t *d, unsigned axis, uint32_t step);
void           nv_xy_set_stretched_point(nv_t *d, const nv_class_t *cls, uint32_t point);
void           nv_xy_set_scaled_point(nv_t *d, const nv_class_t *cls, uint32_t point);
void           nv_xy_set_scaled_size(nv_t *d, const nv_class_t *cls, uint32_t size);
void           nv_xy_set_data(nv_t *d, const nv_class_t *cls, unsigned which, uint32_t word, unsigned how);
void           nv_xy_progress(const nv_t *d, unsigned width, unsigned height, unsigned stride, unsigned *column,
                              unsigned *row);
void           nv_xy_set_progress(nv_t *d, unsigned width, unsigned height, unsigned column, unsigned row);
nv_2d_cursor_t nv_xy_cursor(const nv_t *d, unsigned form);
void           nv_xy_set_cursor(nv_t *d, const nv_2d_cursor_t *cursor);
uint32_t       nv_xy_register_read(nv_t *d, uint32_t addr, int completes);
void           nv_xy_register_write(nv_t *d, uint32_t addr, uint32_t value);
void           nv_xy_reset(nv_t *d);
void           nv_xy_volatile_reset(nv_t *d);

/* vid_nv_shape.c */
void                    nv_shape_fill(nv_t *d, const nv_class_t *cls, unsigned subchannel, nv_2d_fill_t *fill);
void                    nv_shape_set_color(nv_t *d, uint32_t color);
extern const nv_class_t nv4_line_class;
extern const nv_class_t nv10_line_class;
extern const nv_class_t nv4_triangle_class;
extern const nv_class_t nv10_triangle_class;
extern const nv_class_t nv4_rect_class;
extern const nv_class_t nv10_rect_class;
extern const nv_class_t nv1_line_class;
extern const nv_class_t nv1_triangle_class;
extern const nv_class_t nv1_rect_class;

/* vid_nv_gdi.c */
extern const nv_class_t nv_gdi_class;
extern const nv_class_t nv3_gdi_4b_class;
extern const nv_class_t nv3_surface_destination_class;
extern const nv_class_t nv3_surface_source_class;
extern const nv_class_t nv3_surface_color_class;
extern const nv_class_t nv3_surface_zeta_class;

/* vid_nv_image.c */
extern const nv_class_t nv_iifc_class;
extern const nv_class_t nv5_iifc64_class;
extern const nv_class_t nv_ifc_class;
extern const nv_class_t nv1_ifc_class;
extern const nv_class_t nv1_sifc_class;
extern const nv_class_t nv1_sifm_class;
extern const nv_class_t nv5_ifc65_class;
extern const nv_class_t nv10_ifc8a_class;
extern const nv_class_t nv5_sifc66_class;
extern const nv_class_t nv_sifc76_class;

/* vid_nv_blit.c */
extern const nv_class_t nv_blit_class;
extern const nv_class_t nv15_blit_class;
extern const nv_class_t nv1_blit_class;

/* vid_nv_tfc.c */
extern const nv_class_t nv10_tfc_class;

/* vid_nv_scaled.c */
extern const nv_class_t nv_sifm_class;
extern const nv_class_t nv_sifm63_class;
extern const nv_class_t nv10_sifm89_class;

/* vid_nv_m2mf.c: nv_m2mf_dma's registers, in their order from 401000h, then from the chip's DMA_PITCH. */
enum {
    NV_M2MF_OFFSET_0,
    NV_M2MF_OFFSET_1,
    NV_M2MF_LENGTH,
    NV_M2MF_MISC,
    NV_M2MF_PITCH,
    NV_M2MF_DVD_FORMAT,
    NV_M2MF_SIFM_MODE
};
uint32_t                nv_m2mf_dma(nv_t *d, unsigned reg);
void                    nv_m2mf_set_dma(nv_t *d, unsigned reg, uint32_t value);
uint32_t                nv_m2mf_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv_m2mf_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv_m2mf_class;

/* vid_nv_target.c */
int nv_target_surfaces(const nv_t *d, unsigned type, unsigned color_bytes, unsigned depth_bytes,
                       const int32_t clip[4], nv4_triangle_target_t *target);
int nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding,
                      uint32_t offset, nv4_triangle_target_t *target);
int nv_target_read(nv_t *d, unsigned subchannel, unsigned binding, uint32_t offset, uint8_t *dest, unsigned bytes);

/* vid_nv_d3d.c */
uint32_t                nv4_d3d_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv4_d3d_register_write(nv_t *d, uint32_t addr, uint32_t value);
void                    nv4_d3d_load_copy(nv_t *d, nv4_d3d_copy_t word, uint32_t value);
int                     nv_d3d_translate(const nv4_triangle_state_t *state, uint32_t color_format, unsigned units,
                                         int multitexture, nv_d3d_draw_t *draw);
extern const nv_class_t nv_d3d5_class;
extern const nv_class_t nv_d3d6_class;
extern const nv_class_t nv10_d3d5_class, nv10_d3d6_class;
extern const nv_class_t nv3_d3d0_class, nv4_d3d0_class;

/* vid_nv_celsius.c */
int                     nv10_celsius_translate(const nv10_celsius_raster_t *raster, uint32_t color_format,
                                               unsigned depth_bits, unsigned units, nv10_celsius_draw_t *draw);
uint32_t                nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes);
void                    nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value);
extern const nv_class_t nv10_celsius_class;
extern const nv_class_t nv15_celsius_class;

/* vid_nv_gfx3d.c */
gfx3d_backend_t       nv_gfx3d_backend(int inputs, const char *setting);
void                  nv_gfx3d_init(nv_t *d);
void                  nv_gfx3d_close(nv_t *d);
int                   nv_gfx3d_active(const nv_t *d);
int                   nv_gfx3d_batching(const nv_t *d);
int                   nv_gfx3d_deferred(const nv_t *d);
void                  nv_gfx3d_flush(nv_t *d);
void                  nv_gfx3d_finish(const nv_t *d);
void                  nv_gfx3d_release(const nv_t *d);
void                  nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size);
void                  nv_gfx3d_written(const nv_t *d, uint32_t address, uint32_t size);
void                  nv_gfx3d_scanout(const nv_t *d, uint32_t start, uint32_t size);
void                  nv_gfx3d_compose_cursor(const nv_t *d, const gfx3d_cursor_t *cursor, int row, uint32_t *line, int left,
                                              int right);
void                  nv_gfx3d_compose_overlay(const nv_t *d, const gfx3d_overlay_t *overlay, uint32_t limit, int y, uint32_t *line,
                                               int left, int right);
void                  nv_gfx3d_cpu_access_held(const nv_t *d, uint32_t address, uint32_t size);
void                  nv_gfx3d_cpu_written_held(const nv_t *d, uint32_t address, uint32_t size);
void                  nv_gfx3d_read_instance(nv_t *d, uint32_t address);
void                  nv_gfx3d_read_pushbuffer(nv_t *d, uint32_t address, unsigned size);
void                  nv_gfx3d_tiling_changing(const nv_t *d);
void                  nv_gfx3d_tiling_changed(nv_t *d);
void                  nv_gfx3d_fill(const nv_t *d, const gfx3d_fill_t *fill);
void                  nv_gfx3d_blit(const nv_t *d, const gfx3d_blit_t *op);
void                  nv_gfx3d_blit_line(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_line_walk_t *walk);
void                  nv_gfx3d_blit_triangle(const nv_t *d, const gfx3d_blit_t *op, const gfx3d_vertex_t vertices[3]);
void                  nv_gfx3d_note_target(nv_t *d, const nv4_triangle_target_t *target);
gfx3d_coverage_t      nv_gfx3d_draw(nv_t *d, const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3],
                                    float pixel_center);
uint64_t              nv_gfx3d_triangle_pixels(const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3]);
uint8_t              *nv_gfx3d_texture_fetch(nv_t *d, uint32_t size);
void                  nv_gfx3d_charge_draw(nv_t *d, const gfx3d_state_t *state, gfx3d_coverage_t covered);
const gfx3d_memory_t *nv_gfx3d_texture_staged(nv_t *d, unsigned unit, uint32_t size, uint64_t *id);
void                  nv_gfx3d_texture_from(nv_t *d, unsigned unit, const gfx3d_memory_t *memory, unsigned target);
nv_gfx3d_cached_t    *nv_gfx3d_texture_cache(nv_t *d, uint32_t instance, uint32_t offset, uint32_t bytes);
const gfx3d_memory_t *nv_gfx3d_texture_cached(nv_t *d, nv_gfx3d_cached_t *cached, uint32_t size, uint64_t *id);
void                  nv_gfx3d_texture_cache_clear(nv_t *d);
int                   nv_gfx3d_celsius_begin(nv_t *d, int dma);
uint64_t              nv_gfx3d_celsius(nv_t *d, int batches, const gfx3d_state_t *state, const nv_gfx3d_texels_t *texels,
                                       const nv10_celsius_primitive_t *primitive);
void                  nv_gfx3d_write_frames(nv_t *d, const char *prefix);

/* Whether the renderer may hold drawing over VRAM the CPU accesses. */
static inline int
nv_gfx3d_holds_vram(const nv_t *d)
{
    return d->gfx3d.holds;
}

/* The CPU is about to read or write `size` bytes of VRAM at `address`, after tiling, as the host does through BAR1:
   what the renderer drew there lands first. */
static inline void
nv_gfx3d_cpu_access(const nv_t *d, uint32_t address, uint32_t size)
{
    if (nv_gfx3d_holds_vram(d))
        nv_gfx3d_cpu_access_held(d, address, size);
}

/* The CPU wrote `size` bytes of VRAM at `address`, after tiling. */
static inline void
nv_gfx3d_cpu_written(const nv_t *d, uint32_t address, uint32_t size)
{
    if (nv_gfx3d_holds_vram(d))
        nv_gfx3d_cpu_written_held(d, address, size);
}

/* vid_nv_dvd.c */
extern const nv_class_t nv_dvd_class;
extern const nv_class_t nv10_dvd_class;

#endif
