/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the RIVA TNT (NV4), RIVA TNT2 (NV5), GeForce 256
 *          (NV10) and GeForce2 GTS (NV15) at register level, through the
 *          rig in vid_nv3_rig.h with Creative's TNT board, ASUS's TNT2
 *          Ultra, ASUS's GeForce 256 or ASUS's GeForce2 GTS: what their
 *          BIOSes and NVIDIA's drivers program, as their traces show it.
 *
 *          Run as nv4_tests [tnt2|geforce256|geforce2] [group [test]]: the board name picks that board, a group name
 *          (card, pfifo, 2d, 3d, display) one group, and a test name one test of it; without, every test on the
 *          TNT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vid_nv3_driver.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;
/* Set by a test that cannot run here; main reports it skipped. */
static int skipped;

/* What a board's identity tests expect: its PMC_BOOT_0 and the chip nouveau takes it for, PFB_BOOT_0 at reset and as
   its BIOS writes it, the straps, and the AGP capability with its AGP_STATUS. */
typedef struct {
    const char     *name;
    nv3_rig_board_t board;
    uint32_t        pmc_boot_0;
    unsigned        nouveau_chipset;
    uint32_t        pfb_boot_reset, pfb_boot_bios;
    uint32_t        straps;
    uint16_t        pci_status;
    uint32_t        agp_capability, agp_status;
    uint32_t        ctx_control;                       /* PGRAPH_CTX_CONTROL */
    uint32_t        surface2d;                         /* an object's first word: its 2D surface is bound */
    uint32_t        context_methods, operation_method; /* DEBUG_3 bits under which PGRAPH runs them; 0: never */
    uint32_t        error_intr, error_status;          /* PGRAPH_INTR and NSTATUS of an illegal method */
} tnt_board_t;

static const tnt_board_t boards[] = {
    /* Creative's TNT: TSMC, revision 04h; straps and AGP 1.0 from the TNT datasheet (see vid_nv4.c) */
    { "tnt",        NV3_RIG_TNT,        0x20044000, 4,    0x17, 0x1f, 0x5bf,  0x0230, 0x00100002, 0x04000203, 0x400170, 0x01000000,
     0,                                                                                                                                         0,          1,          0x4000     },
    /* ASUS's TNT2 Ultra: revision 11h; straps and AGP 2.0 from the TNT2 datasheet, STATUS from a TNT2 Ultra's lspci
       (see vid_nv5.c) */
    { "tnt2",       NV3_RIG_TNT2,       0x20114000, 5,    0x14, 0x24, 0xd783, 0x02b0, 0x00200002, 0x1f000207, 0x400170,
     0x01000000,                                                                                                                    0x20000000, 0x40000000, 1,          0x4000     },
    /* ASUS's GeForce 256: revision 10h, AGP 2.0 with fast writes (see vid_nv10.c and nvidia-nv10.md) */
    { "geforce256", NV3_RIG_GEFORCE256, 0x01000010, 0x10, 0x1c, 0x1c, 0,      0x02b0, 0x00200002, 0x1f000017,
     0x400144,                                                                                                          0x02000000, 0x20000000, 0x40000000, 0x00100000, 0x04000000 },
    /* ASUS's GeForce2 GTS: revision A3h, the GeForce 256's PGRAPH layout (see vid_nv15.c and nvidia-nv15-bus.md) */
    { "geforce2",   NV3_RIG_GEFORCE2,   0x015000a3, 0x15, 0x1c, 0x1c, 0,      0x02b0, 0x00200002, 0x1f000017,
     0x400144,                                                                                                          0x02000000, 0x20000000, 0x40000000, 0x00100000, 0x04000000 }
};

static const tnt_board_t *tnt = &boards[0];

static int charging; /* tnt_rig's board charges PGRAPH's busy time */

static nv3_rig_t *
tnt_rig(void)
{
    return charging ? nv3_rig_create_charging(tnt->board) : nv3_rig_create(tnt->board, 0, 0);
}

/* Card */

/* 86Box prices host accesses to video memory by the board's bus: in PCI clocks for PCI boards, in AGP clocks (66 MHz)
   for AGP ones (VIDEO_AGP, as its other AGP cards). Every NV4-family board here is AGP. XP's in-box miniport clears
   4 MB through the banked A0000 window with byte writes at start-up; at PCI clocks that took twice as long. */
static void
test_card_bus_timing(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(nv3_rig_agp_timings(r), "%s: PCI access timings on an AGP board", tnt->name);
    nv3_rig_destroy(r);
}

/* A host access to BAR0 or BAR1 waits for the bus once, for its size, at the timings 86Box works out from the
   board's, as svga charges 86Box's other cards: a dword through BAR1 is one access, not four bytes. */
static void
test_card_bus_wait(void)
{
    static const nv3_rig_bus_t bus      = { .read_b = 11, .read_w = 13, .read_l = 17, .write_b = 3, .write_w = 5, .write_l = 7 };
    static const uint32_t      offset[] = { 0x700100, 0x100000 }; /* BAR0 instance memory, BAR1 video memory */
    nv3_rig_t                 *r        = tnt_rig();

    nv3_rig_set_bus(r, &bus);
    for (unsigned bar = 0; bar < 2; bar++)
        for (unsigned size = 1; size <= 4; size *= 2) {
            const int read_timing  = size == 4 ? bus.read_l : size == 2 ? bus.read_w
                                                                        : bus.read_b;
            const int write_timing = size == 4 ? bus.write_l : size == 2 ? bus.write_w
                                                                         : bus.write_b;
            const int read_clocks  = nv3_rig_bus_wait(r, bar, 0, offset[bar], size);
            const int write_clocks = nv3_rig_bus_wait(r, bar, 1, offset[bar], size);
            CHECK(read_clocks == read_timing && write_clocks == write_timing,
                  "%s: BAR%u %u-byte read and write wait %d and %d clocks, not %d and %d", tnt->name, bar, size,
                  read_clocks, write_clocks, read_timing, write_timing);
        }
    nv3_rig_destroy(r);
}

/* The TNT BIOS's memory sizing (C000:75AEh) writes PFB_BOOT_0 = 1Fh (RAM_TYPE 3, 128 bits wide, 16 MB), the TNT2
   Ultra's (ROM 592h) 24h (32 MB, 128 bits wide, from its table for memory type strap 0), checks a pattern in video
   memory and writes the result back; the drivers read what it left. NVIDIA's nv4ref.h marks PFB_BOOT_0 read-write. */
static void
test_card_bios_memory_config(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(rd(r, PFB_BOOT_0) == tnt->pfb_boot_reset, "PFB_BOOT_0 at reset %08x", rd(r, PFB_BOOT_0));
    wr(r, PFB_BOOT_0, tnt->pfb_boot_bios);
    CHECK(rd(r, PFB_BOOT_0) == tnt->pfb_boot_bios, "PFB_BOOT_0 keeps the BIOS's %02xh: %08x", tnt->pfb_boot_bios,
          rd(r, PFB_BOOT_0));
    nv3_rig_destroy(r);
}

/* Clearing an engine's PMC_ENABLE bit resets it, so a 1-0-1 pulse of bit 8 resets PFIFO and of bit 12 PGRAPH
   (envytools pmc.xml and nouveau's nv04 devinit; NVIDIA's drivers pulse them), on every chip. Before, the TNT and the
   TNT2 only stopped the engine and kept its state. */
static void
test_card_pmc_engine_reset(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x400140, 0x11311);
    wr(r, 0x3204, 0x0f);
    wr(r, PMC_ENABLE, 0xffffefff);
    wr(r, PMC_ENABLE, 0xffffffff);
    CHECK(rd(r, 0x400140) == 0 && rd(r, 0x3204) == 0x0f, "after a bit 12 pulse: PGRAPH INTR_EN %08x, PUSH1 %08x",
          rd(r, 0x400140), rd(r, 0x3204));
    wr(r, PMC_ENABLE, 0xfffffeff);
    wr(r, PMC_ENABLE, 0xffffffff);
    CHECK(rd(r, 0x3204) == 0, "after a bit 8 pulse: PUSH1 %08x", rd(r, 0x3204));
    nv3_rig_destroy(r);
}

/* PCI 40h-43h, SUBSYSTEM_ID_WR (envytools pci.xml, every NV chip): a writable alias of the subsystem IDs at 2Ch, which
   are read-only themselves. Before, only the RIVA 128 had it; on the TNT to the GeForce2 40h read 0 and ignored
   writes. */
static void
test_card_subsystem_alias(void)
{
    nv3_rig_t     *r   = tnt_rig();
    const uint32_t ids = nv3_rig_config_read(r, 0x2c, 4);

    nv3_rig_config_write(r, 0x2c, ids ^ 0xffff, 4);
    CHECK(nv3_rig_config_read(r, 0x2c, 4) == ids, "2Ch took a write: %08x", nv3_rig_config_read(r, 0x2c, 4));
    nv3_rig_config_write(r, 0x40, 0x5a5a1234, 4);
    CHECK(nv3_rig_config_read(r, 0x2c, 4) == 0x5a5a1234 && nv3_rig_config_read(r, 0x40, 4) == 0x5a5a1234,
          "after 5A5A1234h at 40h: 2Ch %08x, 40h %08x", nv3_rig_config_read(r, 0x2c, 4),
          nv3_rig_config_read(r, 0x40, 4));
    nv3_rig_destroy(r);
}

/* STRAPS (101000h) bit 31 enables the override (envytools pstraps.rst): a write with it set replaces the straps with
   the written bits 30:0 and reads back with bit 31; a write with it clear returns to the straps sampled at reset. The
   TNT's BIOS writes 9BFh at POST, bit 31 clear; before, any write replaced the straps, so that write turned AGP fast
   writes off (bit 11) and sideband addressing on (bit 10) on the TNT, where the board's straps read 5BFh. */
static void
test_card_straps_override(void)
{
    nv3_rig_t     *r       = tnt_rig();
    const uint32_t flipped = tnt->straps ^ 0xc00;

    wr(r, PEXTDEV_STRAPS, flipped);
    CHECK(rd(r, PEXTDEV_STRAPS) == tnt->straps, "straps after %08x, override off: %08x", flipped,
          rd(r, PEXTDEV_STRAPS));
    wr(r, PEXTDEV_STRAPS, flipped | 0x80000000);
    CHECK(rd(r, PEXTDEV_STRAPS) == (flipped | 0x80000000), "straps after %08x: %08x", flipped | 0x80000000,
          rd(r, PEXTDEV_STRAPS));
    wr(r, PEXTDEV_STRAPS, 0);
    CHECK(rd(r, PEXTDEV_STRAPS) == tnt->straps, "straps after 0: %08x", rd(r, PEXTDEV_STRAPS));
    nv3_rig_destroy(r);
}

/* The RIVA TNT datasheet (NVIDIA, 1997-98): straps on TVD[10:0], bit 5 AGP; with it, STATUS has CAP_LIST, the
   66 MHz bit follows strap bit 0, and an AGP 1.0 capability at 44h ends the list, with RQ 4. riva_hw.c takes the
   memory width from strap bit 4. The RIVA TNT2 datasheet (0.24, 1998): straps on TVD[10:0] and MPD[6:4] in another
   layout, bits 10:9 the AGP rates and sideband; CAP_PTR 60h, power management chained to an AGP 2.0 capability at
   44h, RQ 32. NVIDIA's resource managers (Detonator 3.68 for Win9x, XP's in-box 5.6.7.3) take the
   bus as AGP only when PBUS 1860h, PCI 60h, has 44h in bits 15:8: the next pointer of a capability at 60h, power
   management, as on NV10. Without it both ran the TNT as a PCI card: DxDiag "AGP Texture Acceleration: Not
   Available", Quake III "RIVA TNT/PCI". */
static void
test_card_agp(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(rd(r, PEXTDEV_STRAPS) == tnt->straps, "straps %08x", rd(r, PEXTDEV_STRAPS));
    CHECK(nv3_rig_config_read(r, 0x06, 2) == tnt->pci_status, "STATUS %04x", nv3_rig_config_read(r, 0x06, 2));
    CHECK(nv3_rig_config_read(r, 0x34, 1) == 0x60, "capability pointer %02x", nv3_rig_config_read(r, 0x34, 1));
    CHECK((nv3_rig_config_read(r, 0x60, 4) & 0xffff) == 0x4401, "power management, then AGP: %08x",
          nv3_rig_config_read(r, 0x60, 4));
    CHECK((rd(r, 0x1860) & 0xff00) == 0x4400, "PBUS 1860h %08x: the drivers' AGP test", rd(r, 0x1860));
    CHECK(nv3_rig_config_read(r, 0x44, 4) == tnt->agp_capability, "AGP capability, last in the list: %08x",
          nv3_rig_config_read(r, 0x44, 4));
    CHECK(nv3_rig_config_read(r, 0x48, 4) == tnt->agp_status, "AGP_STATUS %08x", nv3_rig_config_read(r, 0x48, 4));
    nv3_rig_config_write(r, 0x4c, 0x04000302, 4);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x04000302, "AGP_COMMAND %08x", nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PMC_BOOT_0 bits 31:28 are the foundry, TSMC (2) on the TNT, bits 23:20 the mask revision (A) and
   15:12 the architecture (4); bits 23:16 are the PCI revision (04h on the TNT, 11h on this TNT2 Ultra, 20154000h
   read on a revision 15h TNT2). nouveau takes (BOOT_0 & FF00FFF0h) == 20004000h as an NV04 with mask revision 0, and
   as an NV05 with any other. */
static void
test_card_boot_0(void)
{
    nv3_rig_t     *r      = tnt_rig();
    const uint32_t boot_0 = rd(r, PMC_BOOT_0);

    CHECK(boot_0 == tnt->pmc_boot_0, "PMC_BOOT_0 %08x", boot_0);
    CHECK((boot_0 & 0xff00fff0) == 0x20004000 && (boot_0 & 0x00f00000 ? 5u : 4u) == tnt->nouveau_chipset,
          "nouveau's NV%02u test fails on %08x", tnt->nouveau_chipset, boot_0);
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PMC_INTR_0 bit 31 SOFTWARE is read-write, and PMC_INTR_EN_0 = 2 (INTA_SOFTWARE) lets it reach
   INTA. NVIDIA's Linux 71.86 resource manager checks the interrupt line that way at start-up: INTR_EN 2, then
   INTR_0 = 80000000h, and expects an interrupt. */
static void
test_card_software_interrupt(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, PMC_INTR_EN_0, 2);
    wr(r, PMC_INTR_0, 0x80000000);
    CHECK(rd(r, PMC_INTR_0) == 0x80000000, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(nv3_rig_irq(r), "the software interrupt reaches INTA");
    wr(r, PMC_INTR_0, 0);
    CHECK(!nv3_rig_irq(r) && !rd(r, PMC_INTR_0), "cleared: INTA %d, PMC_INTR_0 %08x", nv3_rig_irq(r), rd(r, PMC_INTR_0));
    nv3_rig_destroy(r);
}

/* envytools pmc.rst, INTR_LINE_HOST (160h): "On NV1:GF100, 0 if the output line is active, 1 if inactive". A pending
   software interrupt drives INTA only under INTR_EN 2, so the line reads 1, then 0, then 1 once the interrupt is
   cleared. Before, 160h read 0 on the TNT and later chips whatever INTA did. */
static void
test_card_interrupt_line(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, PMC_INTR_EN_0, 0);
    wr(r, PMC_INTR_0, PMC_INTR_SOFT);
    CHECK(rd(r, PMC_INTR_LINE) == 1 && !nv3_rig_irq(r), "masked: PMC_INTR_LINE %08x, INTA %d",
          rd(r, PMC_INTR_LINE), nv3_rig_irq(r));
    wr(r, PMC_INTR_EN_0, 2);
    CHECK(rd(r, PMC_INTR_LINE) == 0 && nv3_rig_irq(r), "driven: PMC_INTR_LINE %08x, INTA %d", rd(r, PMC_INTR_LINE),
          nv3_rig_irq(r));
    wr(r, PMC_INTR_0, 0);
    CHECK(rd(r, PMC_INTR_LINE) == 1 && !nv3_rig_irq(r), "cleared: PMC_INTR_LINE %08x, INTA %d",
          rd(r, PMC_INTR_LINE), nv3_rig_irq(r));
    nv3_rig_destroy(r);
}

#define NV4_PRAMIN 0x700000u

/* The board ROMs' POST (NV4 on) sets CR1C bit 7, copies its image to A0000h, clears the bit and turns the ROM shadow
   on (1850h bit 0), which reads the image from PRAMIN 0; Bochs's GeForce model (geforce.cc, mem_write) sends the
   window's writes to instance memory at their window offset while the bit is set. A dword and a byte written through
   the window land in PRAMIN with the bit set, and not once it is clear. Before, they went to the VGA's memory. */
static void
test_card_vga_window_ramin(void)
{
    nv3_rig_t *r = tnt_rig();

    crtc_write(r, 0x1c, 0x80);
    nv3_rig_vga_write(r, 0xa0100, 0x12345678, 4);
    nv3_rig_vga_write(r, 0xa0205, 0x5a, 1);
    crtc_write(r, 0x1c, 0x1c); /* what NVIDIA's drivers write */
    nv3_rig_vga_write(r, 0xa0100, 0xcafef00d, 4);
    CHECK(rd(r, NV4_PRAMIN + 0x100) == 0x12345678, "PRAMIN 100h after window writes: %08x", rd(r, NV4_PRAMIN + 0x100));
    CHECK((rd(r, NV4_PRAMIN + 0x204) >> 8 & 0xff) == 0x5a, "PRAMIN 205h after a window byte: %02x",
          rd(r, NV4_PRAMIN + 0x204) >> 8 & 0xff);
    nv3_rig_destroy(r);
}

/* envytools rnndb nv10_pfb.xml, PRAMIN_WR_PROT (100214h, NV10 to NV40): bit 0 ENABLE, bits 7:4 MASK; "If set, all
   writes to VRAM from address VRAM_SIZE-(MASK+1)*0x10000 until the end of VRAM other than via PRAMIN are ignored." XP
   29.57's nvHalFbControl_NV10 sets MASK over its instance memory, then ENABLE, each by read-modify-write. With 11h a
   BAR1 write into the top 128 KiB is dropped, one below it lands, and so does a PRAMIN write; with 0 the BAR1 write
   lands again. Before, 100214h read 0 and nothing was protected. */
/* PBUS and PMEDIA interrupts on NV4 to NV15, PMC_INTR_0 bits 28 and 4 from NV3 on (envytools pmc.xml). PBUS_INTR_EN
   (1140h) keeps bit 0 BUS_ERROR (envytools pbus.xml, NV4:G80) and, on NV10 and NV15, bits 4 and 8, GPIO 0's rising and
   falling edges (NV10:NV31): nouveau's nv04_bus_init writes 111h, NVIDIA's Linux 71.86 sets 10h and 100h. PMEDIA's
   INTR (200100h, write 1 to clear) and INTR_EN (200140h) are the pair NVIDIA's 45.23 media port code acknowledges
   and enables. No emulated source raises either, so the rig latches the events. Before, both read 0 and reached
   nothing. */
static void
test_card_pbus_pmedia_interrupts(void)
{
    nv3_rig_t     *r   = tnt_rig();
    const uint32_t bus = tnt->board >= NV3_RIG_GEFORCE256 ? 0x111u : 0x1u;

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x000140, 1);
    wr(r, 0x001140, 0xffffffff);
    wr(r, 0x200140, 0x11);
    CHECK(rd(r, 0x001140) == bus && rd(r, 0x200140) == 0x11, "PBUS_INTR_EN %x, PMEDIA_INTR_EN %x", rd(r, 0x001140),
          rd(r, 0x200140));

    nv3_rig_pbus_event(r, 0x1);
    CHECK(rd(r, 0x001100) == 1 && (rd(r, 0x000100) & 0x10000000) && nv3_rig_irq(r),
          "bus error: PBUS_INTR %x, PMC_INTR %08x, INTA %d", rd(r, 0x001100), rd(r, 0x000100), nv3_rig_irq(r));
    wr(r, 0x001100, 1);
    CHECK(!rd(r, 0x001100) && !(rd(r, 0x000100) & 0x10000000) && !nv3_rig_irq(r),
          "acknowledged: PBUS_INTR %x, PMC_INTR %08x, INTA %d", rd(r, 0x001100), rd(r, 0x000100), nv3_rig_irq(r));

    nv3_rig_pmedia_event(r, 0x10);
    CHECK((rd(r, 0x000100) & 0x10) && nv3_rig_irq(r), "media port: PMC_INTR %08x, INTA %d", rd(r, 0x000100),
          nv3_rig_irq(r));
    wr(r, 0x200140, 0);
    CHECK(rd(r, 0x200100) == 0x10 && !(rd(r, 0x000100) & 0x10), "disabled: PMEDIA_INTR %x, PMC_INTR %08x",
          rd(r, 0x200100), rd(r, 0x000100));
    wr(r, 0x200100, 0x10);
    CHECK(!rd(r, 0x200100), "acknowledged: PMEDIA_INTR %x", rd(r, 0x200100));
    nv3_rig_destroy(r);
}

/* The PFB registers without behaviour of their own keep what is written, as NVIDIA's resource managers expect when
   they save and restore them around a power change: 6.50's nvHalMcPower_NV04 reads DEBUG_0 (100080h) and writes it
   back, nvHalMcPower_NV10 the timings at 100228h (ORed with FFE0h on the way down) and 1002C0h, 1002C4h and 1002D0h;
   nvHalFbControl_NV04 writes RTL (100300h). The values are the board ROM's POST writes. NV4's and NV5's SCRAMBLE
   table (100400h-10041Ch) is write-only (envytools nv3_pfb.xml). Before, all of them read 0. */
static void
test_card_pfb_registers(void)
{
    static const uint32_t tnt_regs[][2] = {
        { 0x100080, 0x00020002 },
        { 0x100300, 0x00000000 }
    };
    static const uint32_t celsius_regs[][2] = {
        { 0x100080, 0x00020002 },
        { 0x100220, 0x33070a0a },
        { 0x100224, 0x02211150 },
        { 0x100228, 0x000009ff },
        { 0x1002c0, 0x00000131 },
        { 0x1002c4, 0x00000002 },
        { 0x1002d0, 0x00000001 }
    };
    nv3_rig_t     *r       = tnt_rig();
    const int      celsius = tnt->board >= NV3_RIG_GEFORCE256;
    const unsigned count   = celsius ? 7 : 2;

    wr(r, PMC_ENABLE, 0xffffffff);
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *reg = celsius ? celsius_regs[i] : tnt_regs[i];
        wr(r, reg[0], reg[1] ^ 0x10000000);
        CHECK(rd(r, reg[0]) == (reg[1] ^ 0x10000000), "%06x reads %08x after %08x", reg[0], rd(r, reg[0]),
              reg[1] ^ 0x10000000);
    }
    if (celsius) {
        wr(r, 0x100228, rd(r, 0x100228) | 0xffe0);
        CHECK(rd(r, 0x100228) == 0x1000ffff, "100228h ORed with FFE0h: %08x", rd(r, 0x100228));
    } else {
        wr(r, 0x100400, 0x1f1f1f1f);
        CHECK(!rd(r, 0x100400), "SCRAMBLE reads %08x", rd(r, 0x100400));
    }
    nv3_rig_destroy(r);
}

static void
test_card_pramin_write_protect(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256) {
        skipped = 1; /* the TNT and TNT2 have no PRAMIN_WR_PROT */
        return;
    }
    nv3_rig_t     *r      = tnt_rig();
    const uint32_t size   = rd(r, 0x10020c) & 0xfff00000u;
    const uint32_t inside = size - 0x18000, below = size - 0x20010;

    wr(r, 0x100214, (rd(r, 0x100214) & 0xf) | 0x10);
    wr(r, 0x100214, rd(r, 0x100214) | 1);
    CHECK(rd(r, 0x100214) == 0x11, "100214h after MASK 1 and ENABLE: %08x", rd(r, 0x100214));
    nv3_rig_bar1_write(r, inside, 0x12345678, 4);
    nv3_rig_bar1_write(r, below, 0x9abcdef0, 4);
    wr(r, NV4_PRAMIN + 0x18000, 0x0badf00d);
    CHECK(nv3_rig_bar1_read(r, inside, 4) == 0, "BAR1 write at size-18000h: %08x", nv3_rig_bar1_read(r, inside, 4));
    CHECK(nv3_rig_bar1_read(r, below, 4) == 0x9abcdef0, "BAR1 write at size-20010h: %08x",
          nv3_rig_bar1_read(r, below, 4));
    CHECK(rd(r, NV4_PRAMIN + 0x18000) == 0x0badf00d, "PRAMIN write at 18000h: %08x", rd(r, NV4_PRAMIN + 0x18000));
    wr(r, 0x100214, 0);
    nv3_rig_bar1_write(r, inside, 0x12345678, 4);
    CHECK(nv3_rig_bar1_read(r, inside, 4) == 0x12345678, "unprotected BAR1 write at size-18000h: %08x",
          nv3_rig_bar1_read(r, inside, 4));
    nv3_rig_destroy(r);
}

/* The vertex state (envytools hwtest pgraph_state.cc, pgraph_vstate_regs) keeps its writable bits: XY_D
   400500h-400504h, VALID 400508h and 400578h, MISC24 400510h, 400570h and 400574h, XY_A 400514h, XY_B 400518h-40051Ch,
   XY_C 400520h, XY_CLIP 400524h-400530h, DVD_FORMAT and SIFM_MODE (400764h-400768h on the TNT family, 400774h-400778h
   on the NV10 family). The NV10 family adds XY_A bit 24 and VALID[1] bit 31. On the TNT and TNT2 a DEBUG_0 write with
   bit 0 or 1 resets it (Nv4DebugARegister): XY_A to its bit 20, XY_B, VALID and MISC24 to 0, XY_C's bits 8 and 12 and
   XY_D's low byte clear, the XY_CLIP words 55555555h. NVIDIA's drivers pulse DEBUG_0 bit 0 before every context
   restore. On every chip a DEBUG_1 write with bit 4 clears XY_B[0] bit 0 (DebugBRegister). Before, the TNT family kept
   the NV10 family's XY_A and VALID[1] bits and its DVD_FORMAT and SIFM_MODE at 400774h-400778h, the reset cleared only
   VALID[0] and DEBUG_1 bit 4 did nothing. */
static void
test_card_vertex_state_reset(void)
{
    const int celsius = tnt->board >= NV3_RIG_GEFORCE256;
    const struct {
        uint32_t reg, mask, reset;
    } words[] = {
        { 0x400500,                      0x300000ff,                        0x30000000 },
        { 0x400504,                      0x300000ff,                        0x30000000 }, /* XY_D */
        { 0x400508,                      0xf07fffff,                        0          }, /* VALID */
        { 0x400578,                      celsius ? 0xdfffffff : 0x1fffffff, 0          },
        { 0x400510,                      0x00ffffff,                        0          },
        { 0x400570,                      0x00ffffff,                        0          }, /* MISC24 */
        { 0x400574,                      0x00ffffff,                        0          },
        { 0x400514,                      celsius ? 0xf113ffff : 0xf013ffff, 0x00100000 }, /* XY_A */
        { 0x400518,                      0x00111031,                        0          },
        { 0x40051c,                      0x00111031,                        0          }, /* XY_B */
        { 0x400520,                      0x7f7f1111,                        0x7f7f0011 }, /* XY_C */
        { 0x400524,                      0xffffffff,                        0x55555555 },
        { 0x400528,                      0xffffffff,                        0x55555555 }, /* XY_CLIP */
        { 0x40052c,                      0xffffffff,                        0x55555555 },
        { 0x400530,                      0xffffffff,                        0x55555555 },
        { celsius ? 0x400774 : 0x400764, 0x0000033f,                        0x0000033f }, /* DVD_FORMAT */
        { celsius ? 0x400778 : 0x400768, 0x01030000,                        0x01030000 }, /* SIFM_MODE */
    };
    const unsigned count = sizeof(words) / sizeof(words[0]);
    nv3_rig_t     *r     = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x400720, 0); /* FIFO access off, as the resource managers have it around a context restore */
    for (unsigned i = 0; i < count; i++)
        wr(r, words[i].reg, 0xffffffff);
    for (unsigned i = 0; i < count; i++)
        CHECK(rd(r, words[i].reg) == words[i].mask, "%06x: all ones read back %08x, not %08x", words[i].reg,
              rd(r, words[i].reg), words[i].mask);
    if (!celsius) {         /* no source says what the NV10 family's DEBUG_0 resets */
        wr(r, 0x400080, 2); /* bit 1: the vertex state only */
        wr(r, 0x400080, 0);
        for (unsigned i = 0; i < count; i++)
            CHECK(rd(r, words[i].reg) == words[i].reset, "%06x after the DEBUG_0 reset: %08x, not %08x",
                  words[i].reg, rd(r, words[i].reg), words[i].reset);
    }
    wr(r, 0x400518, 0x00111031);
    wr(r, 0x400084, 0x10);
    CHECK(rd(r, 0x400518) == 0x00111030, "XY_B[0] after DEBUG_1 bit 4: %08x", rd(r, 0x400518));
    nv3_rig_destroy(r);
}

/* PGRAPH DEBUG_0 to DEBUG_4 (400080h-400090h) keep the bits envytools' register test finds writable on each chip
   (hwtest pgraph_state.cc, DEBUG_A to DEBUG_E): NV5's context and operation methods (DEBUG_3 bits 29 and 30) and
   NV10's alternative class IDs (DEBUG_3 bit 16) among them. The TNT and TNT2 have no DEBUG_4; on the NV10 family
   DEBUG_0 keeps nothing (it only resets) and DEBUG_1 stores a write's bits 30 and 31 swapped. On the TNT and TNT2 a
   DEBUG_0 write with bit 0 or 4 resets the surfaces (offset, base, pitch and swizzle 0, the limit the offset mask) and
   one with bit 0 or 1 the valid bits (400508h). nouveau and NVIDIA's drivers write the DEBUG registers when they set
   PGRAPH up (DEBUG_3 F5DE0830h on the NV10 family). Before, only DEBUG_3 was kept and the others read 0. */
static void
test_card_pgraph_debug(void)
{
    static const uint32_t masks[][5] = {
        { 0x1337f000, 0x72113101, 0x11d7fff1, 0x11ffff33, 0          }, /* TNT */
        { 0x1337f000, 0xf2ffb701, 0x11d7fff1, 0xfbffff73, 0          }, /* TNT2 */
        { 0,          0xfe11f701, 0xffffffff, 0xfffffc70, 0x00ffffff }, /* GeForce 256 */
        { 0,          0xfe11f701, 0xffffffff, 0xffffff78, 0x00ffffff }  /* GeForce2 GTS */
    };
    const uint32_t *mask    = masks[tnt->board - NV3_RIG_TNT];
    const int       celsius = tnt->board >= NV3_RIG_GEFORCE256;
    nv3_rig_t      *r       = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    for (unsigned i = 0; i < 5; i++) {
        wr(r, 0x400080 + 4 * i, 0xffffffff);
        CHECK(rd(r, 0x400080 + 4 * i) == mask[i], "DEBUG_%u: all ones read back %08x, not %08x", i,
              rd(r, 0x400080 + 4 * i), mask[i]);
    }
    wr(r, 0x40008c, 0xf5de0830);
    CHECK(rd(r, 0x40008c) == (0xf5de0830 & mask[3]), "DEBUG_3: F5DE0830h read back %08x", rd(r, 0x40008c));
    wr(r, 0x400084, 0x40000000);
    CHECK(rd(r, 0x400084) == (celsius ? 0x80000000u : 0x40000000u), "DEBUG_1: 40000000h read back %08x",
          rd(r, 0x400084));
    if (!celsius) {
        const uint32_t limit = tnt->board == NV3_RIG_TNT ? 0x00ffffff : 0x01ffffff;

        wr(r, 0x400640, 0x1000);
        wr(r, 0x400658, 0x2000);
        wr(r, 0x400670, 0x100);
        wr(r, 0x400684, 0x3fff);
        wr(r, 0x400508, 0xf);
        wr(r, 0x400080, 0x10);
        CHECK(!rd(r, 0x400640) && !rd(r, 0x400658) && !rd(r, 0x400670) && rd(r, 0x400684) == limit && rd(r, 0x400508) == 0xf,
              "DEBUG_0 bit 4: offset %08x base %08x pitch %08x limit %08x valid %08x", rd(r, 0x400640),
              rd(r, 0x400658), rd(r, 0x400670), rd(r, 0x400684), rd(r, 0x400508));
        wr(r, 0x400670, 0x100);
        wr(r, 0x400080, 0x2);
        CHECK(!rd(r, 0x400508) && rd(r, 0x400670) == 0x100, "DEBUG_0 bit 1: valid %08x pitch %08x", rd(r, 0x400508),
              rd(r, 0x400670));
    }
    nv3_rig_destroy(r);
}

/* PGRAPH registers with no behaviour of their own keep the bits envytools' register test finds writable (hwtest
   pgraph_state.cc): CTX_CACHE_A and _B on every chip, every cache word of subchannels 0 and 7 ignoring writes while
   FIFO access is set (CtxCacheRegister); the DMA translation units A and B and their data words 401020h-401024h
   (pgraph_dma_nv4_regs); on the NV10 family CTX_USER bit 31 (NV15), 400610h-400614h, the input queue 400730h-400760h,
   ST2_DH 40076Ch and STATE3D 40077Ch, whose bit 28 sets bits 30:28 on NV10 (MMIOWriteControlNv4Test). Before, the
   cache took every bit at any time and the rest read 0. */
static void
test_card_pgraph_state_registers(void)
{
    static const uint32_t cache_a[]  = { 0x0303f0ff, 0x7f73f0ff, 0x7f33f0ff, 0x7fb3f0ff };
    static const uint32_t dma_unit[] = { 0x0000ffff, 0xfff33000, 0xffffffff, 0xfffff002, 0xfffff000,
                                         0xffffffff, 0xffffffff, 0x01ffffff, 0x000007ff };
    const int             celsius    = tnt->board >= NV3_RIG_GEFORCE256;
    const int             nv15       = tnt->board == NV3_RIG_GEFORCE2;
    const uint32_t        cache      = celsius ? 0x400160 : 0x400180;
    nv3_rig_t            *r          = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x400720, 0);
    wr(r, cache, 0xffffffff);
    wr(r, cache + 0x20, 0xffffffff);
    CHECK(rd(r, cache) == cache_a[tnt->board - NV3_RIG_TNT] && rd(r, cache + 0x20) == 0xffff3f03,
          "CTX_CACHE_A, _B: all ones read back %08x, %08x", rd(r, cache), rd(r, cache + 0x20));
    for (unsigned word = 0; word < (celsius ? 5u : 4u); word++)
        for (unsigned subchannel = 0; subchannel < 8; subchannel += 7) {
            const uint32_t address = cache + word * 0x20 + subchannel * 4;
            const uint32_t before  = rd(r, address);
            wr(r, 0x400720, 1);
            wr(r, address, before ^ 0x1001);
            CHECK(rd(r, address) == before, "%06x took a write with FIFO access set: %08x, was %08x", address,
                  rd(r, address), before);
            wr(r, 0x400720, 0);
            wr(r, address, before ^ 0x1001);
            CHECK(rd(r, address) == (before ^ 0x1001), "%06x with FIFO access off: %08x, was %08x", address,
                  rd(r, address), before);
        }
    for (unsigned unit = 0; unit < 2; unit++)
        for (unsigned i = 0; i < 9; i++) {
            const uint32_t reg = 0x401040 + unit * 0x40 + i * 4;
            wr(r, reg, 0xffffffff);
            CHECK(rd(r, reg) == dma_unit[i], "%06x: all ones read back %08x, not %08x", reg, rd(r, reg), dma_unit[i]);
        }
    wr(r, 0x401020, 0x12345678);
    wr(r, 0x401024, 0x9abcdef0);
    CHECK(rd(r, 0x401020) == 0x12345678 && rd(r, 0x401024) == 0x9abcdef0, "401020h-401024h read back %08x, %08x",
          rd(r, 0x401020), rd(r, 0x401024));
    if (celsius) {
        const struct {
            uint32_t reg, mask;
        } words[] = {
            { 0x400148, nv15 ? 0x9f00e000 : 0x1f00e000 }, /* CTX_USER */
            { 0x400610, 0xfffffff0                     },
            { 0x400614, 0xc7fffff0                     },
            { 0x400730, 0x01171ffc                     }, /* FIFO_MTHD[0] */
            { 0x40073c, 0x01171ffc                     },
            { 0x400740, 0xffffffff                     }, /* FIFO_DATA[0] */
            { 0x40075c, 0xffffffff                     }, /* FIFO_DATA[3] high */
            { 0x400760, 0x00000077                     }, /* FFINTFC_FIFO_PTR */
            { 0x40076c, 0xffffffff                     }, /* FFINTFC_ST2_DH */
            { 0x40077c, nv15 ? 0x631fffff : 0x7100ffff }, /* STATE3D */
        };
        for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
            wr(r, words[i].reg, 0xffffffff);
            CHECK(rd(r, words[i].reg) == words[i].mask, "%06x: all ones read back %08x, not %08x", words[i].reg,
                  rd(r, words[i].reg), words[i].mask);
        }
        wr(r, 0x40077c, 0x10001234);
        CHECK(rd(r, 0x40077c) == (nv15 ? 0x00001234u : 0x70001234u), "STATE3D: 10001234h read back %08x",
              rd(r, 0x40077c));
    }
    nv3_rig_destroy(r);
}

/* A warm restart (XP's Start > Restart) resets the chipset, which asserts PCIRST#: the board starts from its power-on
   state. */
static void
test_card_reset(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x680600, 0x00101100); /* PRAMDAC_GENERAL_CONTROL: 8-bit DAC, RGB565 */
    wr(r, 0x600804, 2);          /* PCRTC_CONFIG */
    wr(r, 0x400720, 0);          /* PGRAPH_FIFO: method access off */
    wr(r, 0x002500, 1);          /* PFIFO_CACHES */
    crtc_write(r, 0x28, 0x03);   /* 32 bpp extended scanout */
    crtc_write(r, 0x1a, 0xc4);   /* syncs off */
    nv3_rig_reset(r);
    CHECK(rd(r, PMC_ENABLE) == 0 && rd(r, 0x680600) == 0 && rd(r, 0x600804) == 0,
          "PMC_ENABLE %08x, GENERAL_CONTROL %08x, PCRTC_CONFIG %08x", rd(r, PMC_ENABLE), rd(r, 0x680600),
          rd(r, 0x600804));
    wr(r, PMC_ENABLE, 0xffffffff);
    CHECK(rd(r, 0x400720) == 1 && rd(r, 0x002500) == 0, "PGRAPH_FIFO %08x, PFIFO_CACHES %08x", rd(r, 0x400720),
          rd(r, 0x002500));
    CHECK(crtc_read(r, 0x28) == 0 && crtc_read(r, 0x1a) == 0, "CR28 %02x, CR1A %02x", crtc_read(r, 0x28),
          crtc_read(r, 0x1a));
    nv3_rig_destroy(r);
}

/* PFIFO */

#define NV4_PFIFO_CACHES         0x002500u
#define NV4_PFIFO_CACHE1_PUSH0   0x003200u
#define NV4_PFIFO_CACHE1_PUSH1   0x003204u
#define NV4_PFIFO_CACHE1_DMA_CTL 0x003230u

/* XP's in-box resource manager (nv4_mini.sys 5.6.7.3) loads channel 15 as a PIO channel by hand with the caches
   off: PUSH1 = 0Fh, then DMA_CTL = 0, and polls DMA_CTL for bit 31 (VALID), 250,000 times over about 6 s, before it
   enables PFIFO and its interrupts. */
static void
test_pfifo_pio_channel_dma_ctl_valid(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, NV4_PFIFO_CACHES, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x0f);
    wr(r, NV4_PFIFO_CACHE1_DMA_CTL, 0);
    CHECK(rd(r, NV4_PFIFO_CACHE1_DMA_CTL) & 0x80000000u, "a PIO channel's DMA_CTL reads VALID: %08x",
          rd(r, NV4_PFIFO_CACHE1_DMA_CTL));
    nv3_rig_destroy(r);
}

/* Channel 0 in DMA mode, as nouveau and xf86-video-nv set one up: RAMHT at PRAMIN 10000h with handle 1004h a ROP
   object, and the pushbuffer a linear object (flags `flags`, its page table entry `pte`) over 4 KB of system memory at
   1000h holding `count` words. The board masters the bus; PUT is still 0. */
static void
dma_channel(nv3_rig_t *r, uint32_t flags, uint32_t pte, const uint32_t *words, unsigned count)
{
    uint8_t *system = nv3_rig_system(r);

    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    const unsigned slot = (0x1004 & 0x7ff) ^ (0x1004 >> 11); /* RAMHT's hash: 11-bit chunks of the handle, channel 0 */
    wr(r, 0x700000 + 0x10000 + slot * 8, 0x1004);
    wr(r, 0x700000 + 0x10000 + slot * 8 + 4, 0x80000000u | (1u << 16) | (0x14800 >> 4));
    wr(r, 0x700000 + 0x14800, 0x43);
    wr(r, 0x700000 + 0x14900, flags);
    wr(r, 0x700000 + 0x14904, 0xfff);
    wr(r, 0x700000 + 0x14908, pte);
    wr(r, 0x700000 + 0x1490c, pte);
    for (unsigned i = 0; i < count * 4; i++)
        system[0x1000 + i] = (uint8_t) (words[i / 4] >> (8 * (i % 4)));
    wr(r, tnt->ctx_control, 0x10010000);
    wr(r, 0x400720, 1);
    wr(r, 0x2504, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x100);
    wr(r, 0x322c, 0x1490);
    wr(r, 0x3220, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
}

/* nouveau (Linux 2.6.32 and 3.2) and xf86-video-nv write a linear pushbuffer object's PTE with bit 1 (writable) and bit
   0 (present) clear, and their DMA channels run on the hardware: the pusher reads a linear object without looking at
   the present bit. Here the channel binds the ROP object and sets its ROP from a PCI pushbuffer. */
static void
test_pfifo_linear_pushbuffer_pte(void)
{
    nv3_rig_t     *r       = tnt_rig();
    const uint32_t words[] = { 0x00040000, 0x1004, 0x00040300, 0xab };

    dma_channel(r, 0x0002303d, 0x00001002, words, 4); /* PCI, page table present, linear; PTE as nouveau writes it */
    wr(r, 0x800040, 16);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK(!(rd(r, 0x2100) & 0x00010000), "PFIFO_INTR %08x: DMA_PTE", rd(r, 0x2100));
    CHECK(rd(r, 0x3244) == 16, "DMA_GET %x", rd(r, 0x3244));
    CHECK(rd(r, 0x400604) == 0xab, "ROP %02x", rd(r, 0x400604));
    nv3_rig_destroy(r);
}

/* A data word for a method below 100h that the puller does not know stops the pusher with DMA_PUSHER error 2
   (INVALID_MTHD) and reaches neither CACHE1 nor PGRAPH: the TNT family's puller knows only the bind at 0, the NV10
   family's REF_CNT (50h) too (envytools' DMA pusher and puller documentation). GET stays on the word, as for
   INVALID_CMD. Before, the word went to PGRAPH. */
static void
test_pfifo_invalid_method(void)
{
    static const uint32_t methods[] = { 0x40, 0x50, 0xfc };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t     *r       = tnt_rig();
        const uint32_t words[] = { 0x00040000, 0x1004, 0x00040000 | methods[i], 0xab };
        const int      invalid = methods[i] != 0x50 || tnt->nouveau_chipset < 0x10;

        dma_channel(r, 0x0002303d, 0x00001002, words, 4);
        wr(r, 0x800040, 16);
        nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
        CHECK(!!(rd(r, 0x2100) & 0x1000) == invalid && rd(r, 0x3228) >> 29 == (invalid ? 2u : 0u) && rd(r, 0x3244) == (invalid ? 12u : 16u) && !rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270),
              "method %02xh: PFIFO_INTR %08x, DMA_STATE %08x, DMA_GET %x, PGRAPH_INTR %08x, CACHE1 PUT %03x GET %03x",
              methods[i], rd(r, 0x2100), rd(r, 0x3228), rd(r, 0x3244), rd(r, 0x400100), rd(r, 0x3210),
              rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* NVIDIA's resource managers from 29.57 on free a client whose DMA channel still has commands pending by switching
   CACHE1 to that channel by hand (RmFreeClient, RmIdleClient, nvHalFifoIdleChannel_NV04/_NV10): REASSIGN, PUSH0,
   the pusher and the puller off, the channel's RAMFC record into CACHE1, PUSH1 = 1Fh, then the channel, then the
   channel in DMA mode, DMA_CTL = 21000h, and a poll of DMA_CTL for bit 31 (nvHalFifoContextSwitch_NV04/_NV10). 29.57
   polls for good, 71.84 to 72.14 200,000 times. The chip reloads its copy of the DMA object without the pusher;
   before, the bit stayed clear and the free took the whole poll. */
static void
test_pfifo_manual_switch_dma_ctl(void)
{
    nv3_rig_t     *r       = tnt_rig();
    const uint32_t words[] = { 0x00040000, 0x1004, 0x00040300, 0xab };

    dma_channel(r, 0x0002303d, 0x00001002, words, 4); /* PCI, page table present, linear */
    wr(r, NV4_PFIFO_CACHES, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 0);
    wr(r, 0x3220, 0x100);
    wr(r, 0x3250, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x1f);
    wr(r, 0x3240, 16); /* the channel's record: PUT past its four words, GET 0, its pushbuffer object */
    wr(r, 0x3244, 0);
    wr(r, 0x322c, 0x1490);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x100);
    wr(r, NV4_PFIFO_CACHE1_DMA_CTL, 0x21000);
    CHECK(rd(r, NV4_PFIFO_CACHE1_DMA_CTL) == 0x80023000u, "with the pusher off DMA_CTL reads %08x, not 80023000",
          rd(r, NV4_PFIFO_CACHE1_DMA_CTL));
    CHECK(!rd(r, 0x3244), "the pusher fetched while off: GET %x", rd(r, 0x3244));
    wr(r, 0x3220, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK(rd(r, 0x3244) == 16 && rd(r, 0x400604) == 0xab, "the channel ran on: GET %x, ROP %02x", rd(r, 0x3244),
          rd(r, 0x400604));
    nv3_rig_destroy(r);
}

/* 256 bytes of pushbuffer: the ROP object's bind, then 31 ROPs, the last 3Eh. */
#define PUSH_WORDS 64

static void
rop_pushbuffer(uint32_t *words)
{
    words[0] = 0x00040000;
    words[1] = 0x1004;
    for (unsigned i = 2; i < PUSH_WORDS; i += 2) {
        words[i]     = 0x00040300;
        words[i + 1] = i;
    }
}

/* The pusher takes the words a PUT write posts once the bus has carried them, at the board's bus and what AGP_COMMAND
   enables. AGP transactions queue their requests: a transfer waits 3 AGP clocks, then moves 4 bytes a clock times the
   rate. PCI transactions, and an AGP target's with AGP off, move 32 bytes each in 3 clocks plus one a dword (the rig's
   AGP clock is 15 ns). Before, the pusher started 2 us after any PUT write. */
static void
test_pfifo_pushbuffer_bus_time(void)
{
    static const struct {
        const char *name;
        uint32_t    flags, agp_command, rates; /* rates: the AGP_STATUS rates the case needs */
        uint64_t    ns;
    } cases[] = {
        { "AGP 4x",     0x0003303d, 0x00000104, 4, (3 + 256 / 16) * 15    },
        { "AGP 2x",     0x0003303d, 0x00000102, 2, (3 + 256 / 8) * 15     },
        { "AGP 1x",     0x0003303d, 0x00000101, 1, (3 + 256 / 4) * 15     },
        { "AGP off",    0x0003303d, 0x00000002, 0, (8 * 3 + 256 / 4) * 15 },
        { "PCI target", 0x0002303d, 0x00000102, 0, (8 * 3 + 256 / 4) * 15 },
    };
    uint32_t words[PUSH_WORDS];

    rop_pushbuffer(words);
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if ((tnt->agp_status & cases[c].rates) != cases[c].rates)
            continue;
        nv3_rig_t *r = tnt_rig();
        nv3_rig_config_write(r, 0x4c, cases[c].agp_command, 4);
        dma_channel(r, cases[c].flags, 0x00001003, words, PUSH_WORDS);
        const uint64_t put = nv3_rig_now(r);
        wr(r, 0x800040, sizeof(words));
        nv3_rig_run_to(r, put + cases[c].ns - 1);
        CHECK(rd(r, 0x3244) == 0, "%s: DMA_GET %x %llu ns after PUT", cases[c].name, rd(r, 0x3244),
              (unsigned long long) cases[c].ns - 1);
        nv3_rig_run_to(r, put + cases[c].ns);
        CHECK(rd(r, 0x3244) == sizeof(words), "%s: DMA_GET %x %llu ns after PUT", cases[c].name, rd(r, 0x3244),
              (unsigned long long) cases[c].ns);
        CHECK(rd(r, 0x400604) == 0x3e, "%s: ROP %02x", cases[c].name, rd(r, 0x400604));
        nv3_rig_destroy(r);
    }
}

/* PUT writes share the bus, one transfer after another; AGP pipelines their requests. At AGP 2x, 128 bytes take 3 AGP
   clocks before their data and 16 for them. A second PUT while the first's words are on the bus queues its requests,
   its 3 clocks hidden behind the first's data: the pusher has all 256 bytes 3 + 16 + 16 clocks after the first write.
   A PUT once the bus is idle waits the 3 clocks again. Before, a queued PUT waited them too. */
static void
test_pfifo_pushbuffer_bus_shared(void)
{
    for (unsigned idle = 0; idle < 2; idle++) {
        nv3_rig_t     *r = tnt_rig();
        uint32_t       words[PUSH_WORDS];
        const uint64_t ns = idle ? (3 + 128 / 8) * 15 : (3 + 2 * 128 / 8) * 15;

        rop_pushbuffer(words);
        nv3_rig_config_write(r, 0x4c, 0x00000102, 4);
        dma_channel(r, 0x0003303d, 0x00001003, words, PUSH_WORDS);
        const uint64_t first = nv3_rig_now(r);
        wr(r, 0x800040, 128);
        if (idle)
            nv3_rig_run_to(r, first + (3 + 128 / 8) * 15);
        const uint64_t put = idle ? nv3_rig_now(r) : first;
        wr(r, 0x800040, 256);
        nv3_rig_run_to(r, put + ns - 1);
        CHECK(rd(r, 0x3244) < 256, "%s: DMA_GET %x %llu ns on", idle ? "idle" : "queued", rd(r, 0x3244),
              (unsigned long long) ns - 1);
        nv3_rig_run_to(r, put + ns);
        CHECK(rd(r, 0x3244) == 256, "%s: DMA_GET %x %llu ns on", idle ? "idle" : "queued", rd(r, 0x3244),
              (unsigned long long) ns);
        nv3_rig_destroy(r);
    }
}

/* 2D, set up as the TNT probes (nv4_bios_smoke.asm) set it up, through PIO on channel 0: RAMHT at PRAMIN 10000h
   (03020100h: 2K entries), a DMA object over the first 64 KB of video memory, a class 42 surface pair and the
   drawing object, their instances at PRAMIN 14xxxh. */

#define NV4_RAMHT     0x10000u
#define NV4_USER      0x800000u
#define H_SURFACE     0x1001u
#define H_VRAM        0x1002u
#define H_DRAW        0x1003u
#define SURFACE_PITCH 256u

static void
nv4_ramht(nv3_rig_t *r, uint32_t handle, uint32_t instance)
{
    const unsigned bits  = 11;
    unsigned       index = 0;

    for (uint32_t chunk = handle; chunk; chunk >>= bits)
        index ^= chunk & ((1u << bits) - 1);
    wr(r, NV4_PRAMIN + NV4_RAMHT + index * 8, handle);
    wr(r, NV4_PRAMIN + NV4_RAMHT + index * 8 + 4, 0x80000000u | (1u << 16) | (instance >> 4));
}

static void
nv4_method(nv3_rig_t *r, unsigned subchannel, uint32_t method, uint32_t data)
{
    wr(r, NV4_USER + (subchannel << 13) + method, data);
}

/* PFIFO logs each PIO write it refuses in RAMRO, as NVIDIA's runout handler reads the ring (Linux 71.86 nv-kernel,
   nv004595rm_0, shared by NV4 to NV15): an 8-byte entry at RUNOUT_PUT, word 0 the USER address with the reason in
   bits 31:28 (envytools' NV1_RAMRO), word 1 the data. RUNOUT_PUT advances by 8, RUNOUT_STATUS reads RANOUT, INTR
   bit 4 rises and the channel owning CACHE1 stays refused (CACHE1_STATUS1 bit 0, nv4ref.h) until the ring drains. A
   full ring drops the write and raises bit 8. Before, RUNOUT_STATUS always read 10h and the write was lost. */

#define NV4_RAMRO_AT       0x11200u
#define NV4_RUNOUT_STATUS  0x002400u
#define NV4_RUNOUT_PUT     0x002410u
#define NV4_RUNOUT_GET     0x002420u
#define NV4_CACHE1_STATUS1 0x003218u

static int
ramro_entry(nv3_rig_t *r, unsigned slot, uint32_t word, uint32_t data)
{
    const uint32_t at = NV4_PRAMIN + NV4_RAMRO_AT + slot * 8;
    const int      ok = rd(r, at) == word && rd(r, at + 4) == data;
    if (!ok)
        fprintf(stderr, "    RAMRO slot %u: %08x %08x, not %08x %08x\n", slot, rd(r, at), rd(r, at + 4), word, data);
    return ok;
}

static void
test_pfifo_ramro_runout(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2218, 0x112); /* RAMRO at 11200h, 512 bytes */
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 0);
    nv4_method(r, 1, 0x300, 0xab);
    CHECK(ramro_entry(r, 0, 0x10002300, 0xab), "PUSH0 off: no cache (reason 1)");
    CHECK(rd(r, NV4_RUNOUT_PUT) == 8 && rd(r, NV4_RUNOUT_GET) == 0, "RUNOUT_PUT %x, GET %x", rd(r, NV4_RUNOUT_PUT),
          rd(r, NV4_RUNOUT_GET));
    CHECK(rd(r, NV4_RUNOUT_STATUS) == 0x01 && (rd(r, 0x2100) & 0x10), "RUNOUT_STATUS %x, INTR %x",
          rd(r, NV4_RUNOUT_STATUS), rd(r, 0x2100));
    CHECK(rd(r, NV4_CACHE1_STATUS1) == 1, "CACHE1_STATUS1 %x: channel 0 ran out", rd(r, NV4_CACHE1_STATUS1));

    wr(r, NV4_RUNOUT_GET, 8);
    wr(r, 0x2100, 0x10);
    CHECK(rd(r, NV4_RUNOUT_STATUS) == 0x10 && !rd(r, NV4_CACHE1_STATUS1) && !rd(r, 0x2100),
          "drained: RUNOUT_STATUS %x, CACHE1_STATUS1 %x, INTR %x", rd(r, NV4_RUNOUT_STATUS),
          rd(r, NV4_CACHE1_STATUS1), rd(r, 0x2100));

    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    nv4_method(r, 0, 0x04, 0x5a);
    CHECK(ramro_entry(r, 1, 0x50000004, 0x5a), "a reserved offset (reason 5)");
    wr(r, NV4_RUNOUT_GET, 16);

    // The puller is off: 127 entries fill CACHE1, the next write overruns the free count and the one after it is
    // refused because the channel has run out.
    for (unsigned i = 0; i < 127; i++)
        nv4_method(r, 0, 0x100, i);
    nv4_method(r, 0, 0x104, 0x77);
    nv4_method(r, 0, 0x108, 0x78);
    CHECK(ramro_entry(r, 2, 0x30000104, 0x77) && ramro_entry(r, 3, 0x20000108, 0x78),
          "CACHE1 full: free count overrun (3), then ran out (2)");
    CHECK(!rd(r, NV4_USER + 0x10), "FREE %x while ran out", rd(r, NV4_USER + 0x10));
    wr(r, NV4_RUNOUT_GET, 32);

    // 63 entries fill the 512-byte ring; the 64th is lost.
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 0);
    for (unsigned i = 0; i < 63; i++)
        nv4_method(r, 1, 0x300, i);
    CHECK(rd(r, NV4_RUNOUT_STATUS) == 0x101 && !(rd(r, 0x2100) & 0x100), "63 entries: RUNOUT_STATUS %x, INTR %x",
          rd(r, NV4_RUNOUT_STATUS), rd(r, 0x2100));
    nv4_method(r, 1, 0x300, 0xff);
    CHECK((rd(r, 0x2100) & 0x100) && rd(r, NV4_RUNOUT_PUT) == 24, "full: INTR %x, RUNOUT_PUT %x", rd(r, 0x2100),
          rd(r, NV4_RUNOUT_PUT));
    nv3_rig_destroy(r);
}

/* A drawing object's first word, bit 24 (2D surface bound) as the board's. */
static uint32_t
object_word(uint32_t word)
{
    return word & 0x01000000 ? (word & ~0x01000000u) | tnt->surface2d : word;
}

/* Timeslicing, on the GeForce2 GTS. NVIDIA's XP drivers draw Direct3D on channel 1 a frame ahead: each frame ends in
   FLIP_INCR_WRITE and FLIP_WAIT (class 96h, 12Ch and 130h), which hold the channel until the resource manager's
   vblank flip advances the read index (40071Ch). Channel 1 never runs dry, so the resource manager's channel 30,
   which completes the watchdog's notifier, has to get CACHE1 by timeslice; when it did not, ForceWare 71.89's watchdog
   reset the channel every 8 to 9 s and NFS III's menus went black.

   Channel A (0) here: a class 96h object, FLIP_SET_READ 0, FLIP_SET_WRITE 0, FLIP_MAX 2, FLIP_WAIT (held), 200 NOPs,
   FLIP_INCR_WRITE, FLIP_WAIT (held again), 200 NOPs. Channel B (1) waits with a JUMP to its PUT. Both pushbuffers in
   system memory at 1000h, A at offset 0, B at 1800h. */

#define TS_PUSHBUFFER 0x1000u
#define TS_B          0x1800u
#define TS_RAMFC      0x12000u

static unsigned
ts_words(uint32_t *w)
{
    unsigned n = 0;

    w[n++] = 0x00040000; /* subchannel 0, method 0: bind */
    w[n++] = 0x1005;
    w[n++] = 0x000c0120; /* FLIP_SET_READ 0, FLIP_SET_WRITE 0, FLIP_MAX 2 */
    w[n++] = 0;
    w[n++] = 0;
    w[n++] = 2;
    w[n++] = 0x00040130; /* FLIP_WAIT: write == read, held */
    w[n++] = 0;
    w[n++] = 0x40000000u | (200u << 18) | 0x100; /* 200 NOPs, non-increasing */
    for (unsigned i = 0; i < 200; i++)
        w[n++] = 0;
    w[n++] = 0x0004012c; /* FLIP_INCR_WRITE */
    w[n++] = 0;
    w[n++] = 0x00040130; /* FLIP_WAIT: held until the next flip */
    w[n++] = 0;
    w[n++] = 0x40000000u | (200u << 18) | 0x100;
    for (unsigned i = 0; i < 200; i++)
        w[n++] = 0;
    return n;
}

/* Channel A held on FLIP_WAIT with more than CACHE1 holds behind it, the drivers' DMA_TIMESLICE, and with `other`
   channel B pending too. Returns A's PUT. */
static uint32_t
ts_setup(nv3_rig_t *r, int other)
{
    uint8_t       *system = nv3_rig_system(r);
    uint32_t       w[512];
    const unsigned n = ts_words(w);

    for (unsigned i = 0; i < n * 4; i++)
        system[TS_PUSHBUFFER + i] = (uint8_t) (w[i / 4] >> (8 * (i % 4)));
    const uint32_t jump = 0x20000000u | (TS_B + 4);
    for (unsigned i = 0; i < 4; i++)
        system[TS_PUSHBUFFER + TS_B + i] = (uint8_t) (jump >> (8 * i));
    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    wr(r, 0x2214, TS_RAMFC >> 8);
    wr(r, 0x2044, 0x0101ffff); /* as NVIDIA's drivers and nouveau write it */
    nv4_ramht(r, 0x1005, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x96);
    wr(r, NV4_PRAMIN + 0x14900, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14904, 0x1fff);
    wr(r, NV4_PRAMIN + 0x14908, 0x00001003);
    wr(r, NV4_PRAMIN + TS_RAMFC + 32 + 4, TS_B); /* channel 1's RAMFC: GET, the pushbuffer object */
    wr(r, NV4_PRAMIN + TS_RAMFC + 32 + 12, 0x1490);
    wr(r, tnt->ctx_control, 0x10010000);
    wr(r, 0x400720, 1);
    wr(r, 0x2504, 3);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0x100);
    wr(r, 0x322c, 0x1490);
    wr(r, 0x3220, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, NV4_USER + 0x40, n * 4);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    if (other)
        wr(r, NV4_USER + 0x10000 + 0x40, TS_B + 4);
    nv3_rig_run_to(r, nv3_rig_now(r) + 10000000); /* past the 4.2 ms slice */
    return n * 4;
}

static void
test_pfifo_timeslice_flip_wait(void)
{
    if (tnt->board != NV3_RIG_GEFORCE2)
        return; /* the flip methods are NV15's */
    nv3_rig_t     *r   = tnt_rig();
    const uint32_t put = ts_setup(r, 1);

    CHECK((rd(r, 0x3204) & 0x11f) == 0x100 && rd(r, 0x400704) == 0x130, "A held on FLIP_WAIT: PUSH1 %03x, trapped %08x",
          rd(r, 0x3204), rd(r, 0x400704));
    wr(r, 0x40071c, 2); /* the resource manager's vblank flip */
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK((rd(r, 0x3204) & 0x11f) == 0x101 && rd(r, 0x3244) == TS_B + 4, "channel 1 got CACHE1 and ran: PUSH1 %03x, GET %x",
          rd(r, 0x3204), rd(r, 0x3244));
    const uint32_t saved = rd(r, NV4_PRAMIN + TS_RAMFC + 4);
    CHECK(saved > 0 && saved < put, "channel 0 kept its place: RAMFC GET %x of PUT %x", saved, put);
    wr(r, NV4_USER + 0x40, put); /* channel 0's next PUT write brings it back */
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK((rd(r, 0x3204) & 0x11f) == 0x100 && rd(r, 0x3244) > saved, "channel 0 resumed: PUSH1 %03x, GET %x",
          rd(r, 0x3204), rd(r, 0x3244));
    nv3_rig_destroy(r);
}

/* With one channel busy nothing changes: the pusher keeps fetching past the slice and no switch happens. */
static void
test_pfifo_timeslice_one_channel(void)
{
    if (tnt->board != NV3_RIG_GEFORCE2)
        return;
    nv3_rig_t     *r    = tnt_rig();
    const uint32_t put  = ts_setup(r, 0);
    const uint32_t held = rd(r, 0x3244);

    wr(r, 0x40071c, 2);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    CHECK((rd(r, 0x3204) & 0x11f) == 0x100 && rd(r, 0x3244) > held && rd(r, 0x3244) < put && rd(r, 0x400704) == 0x130,
          "channel 0 fetched on to the next FLIP_WAIT: PUSH1 %03x, GET %x (held at %x, PUT %x), trapped %08x",
          rd(r, 0x3204), rd(r, 0x3244), held, put, rd(r, 0x400704));
    CHECK(!rd(r, NV4_PRAMIN + TS_RAMFC + 4), "no switch: channel 0's RAMFC GET %x", rd(r, NV4_PRAMIN + TS_RAMFC + 4));
    nv3_rig_destroy(r);
}

/* A PIO channel 0 with a surface pair of `format` (class 42 method 300h) at 0, SURFACE_PITCH bytes a row, on
   subchannel 0, and the object of instance words draw0/draw1 on subchannel 1. */
static nv3_rig_t *
nv4_2d_setup(uint32_t format, uint32_t draw0, uint32_t draw1)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    wr(r, 0x2504, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, tnt->ctx_control, 0x10010000);
    wr(r, 0x400720, 1);
    nv4_ramht(r, H_VRAM, 0x14730);
    wr(r, NV4_PRAMIN + 0x14730, 0x0000303d);
    wr(r, NV4_PRAMIN + 0x14734, 0xffff);
    wr(r, NV4_PRAMIN + 0x14738, 3);
    nv4_ramht(r, H_SURFACE, 0x14770);
    wr(r, NV4_PRAMIN + 0x14770, 0x42);
    nv4_ramht(r, H_DRAW, 0x147e0);
    wr(r, NV4_PRAMIN + 0x147e0, object_word(draw0));
    wr(r, NV4_PRAMIN + 0x147e4, draw1);
    nv4_method(r, 0, 0, H_SURFACE);
    nv4_method(r, 0, 0x184, H_VRAM);
    nv4_method(r, 0, 0x188, H_VRAM);
    nv4_method(r, 0, 0x300, format);
    nv4_method(r, 0, 0x304, SURFACE_PITCH << 16 | SURFACE_PITCH);
    nv4_method(r, 0, 0x308, 0);
    nv4_method(r, 0, 0x30c, 0);
    nv4_method(r, 1, 0, H_DRAW);
    /* NVIDIA's drivers and nouveau let PGRAPH run the context and operation methods where it can (DEBUG_3 bits 29
       and 30: F5DE0830h on the NV10 family, FAD4FF31h on the TNT2). */
    wr(r, 0x40008c, tnt->context_methods | tnt->operation_method);
    return r;
}

static uint32_t
vram32(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = nv3_rig_vram(r);

    return bytes[address] | (bytes[address + 1] << 8) | (bytes[address + 2] << 16) | ((uint32_t) bytes[address + 3] << 24);
}

static void
put32(nv3_rig_t *r, uint32_t address, uint32_t value)
{
    memcpy(nv3_rig_vram(r) + address, &value, 4);
}

/* XP's in-box nv4_disp at 32 bpp draws images from the CPU with class 61, X8R8G8B8 (instance word 1 0E00h) into an
   X8R8G8B8 surface pair (SURFACE_FORMAT 77h); the TNT does 32-bit 2D. */
static void
test_2d_ifc_xrgb_into_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);

    nv4_method(r, 1, 0x304, 0x00010002);
    nv4_method(r, 1, 0x308, 0x00010002);
    nv4_method(r, 1, 0x30c, 0x00010002);
    nv4_method(r, 1, 0x400, 0x00ff8040);
    nv4_method(r, 1, 0x404, 0x00102030);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0xff8040 && (vram32(r, SURFACE_PITCH + 12) & 0xffffff) == 0x102030,
          "pixels %08x %08x", vram32(r, SURFACE_PITCH + 8), vram32(r, SURFACE_PITCH + 12));
    CHECK(vram32(r, SURFACE_PITCH + 4) == 0 && vram32(r, SURFACE_PITCH + 16) == 0, "neighbours %08x %08x",
          vram32(r, SURFACE_PITCH + 4), vram32(r, SURFACE_PITCH + 16));
    nv3_rig_destroy(r);
}

/* Detonator 3.68 draws its 8 bpp desktop's images (the GeForce 256's Welcome window, traced) with class 61, X8R8G8B8 words
   (format word 0E00h) that carry four pixels each into a Y8 surface. */
static void
test_2d_ifc_y8(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x01018061, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_method(r, 1, 0x304, 0x00010004);
    nv4_method(r, 1, 0x308, 0x00010007);
    nv4_method(r, 1, 0x30c, 0x00010008);
    nv4_method(r, 1, 0x400, 0x04030201);
    nv4_method(r, 1, 0x404, 0x08070605);
    vram = nv3_rig_vram(r);
    CHECK(vram[SURFACE_PITCH + 4] == 1 && vram[SURFACE_PITCH + 7] == 4 && vram[SURFACE_PITCH + 10] == 7,
          "pixels %02x %02x %02x", vram[SURFACE_PITCH + 4], vram[SURFACE_PITCH + 7], vram[SURFACE_PITCH + 10]);
    CHECK(!vram[SURFACE_PITCH + 3] && !vram[SURFACE_PITCH + 11], "neighbours %02x %02x", vram[SURFACE_PITCH + 3],
          vram[SURFACE_PITCH + 11]);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

#define H_CHROMA 0x1013u

/* NVIDIA's DirectDraw keys blits with 57h's COLOR the key ORed with an alpha where the destination's pixels hold one,
   and 0 for no key (XP 29.57's bltSetSurfaces2D and bltSetBltState: FORMAT 3 and FF00h at one byte a pixel, FORMAT 1
   and FFFF0000h at two, FORMAT 3 and FF000000h at four). So on a Y8 surface the key is a one-byte colour, X16A8Y8:
   its Y in bits 7:0 and its alpha in 15:8. An image's pixels equal to the key leave the destination alone. Before, a
   Y8 key took its alpha from bits 31:24 and the 8-bit desktop's keyed blits copied the key colour. */
static void
test_2d_y8_color_key(void)
{
    static const struct {
        uint32_t color;
        uint8_t  stored[4];
    } cases[] = {
        { 0x0000ff02, { 0, 1, 0xee, 3 } }, /* key 2 */
        { 0x00000000, { 0, 1, 2, 3 }    }, /* no key */
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(1, 0x01019061, 0x0e00);
        uint8_t   *vram;

        nv4_ramht(r, H_CHROMA, 0x14800);
        wr(r, NV4_PRAMIN + 0x14800, 0x57);
        nv4_method(r, 2, 0, H_CHROMA);
        nv4_method(r, 2, 0x300, 3);
        nv4_method(r, 2, 0x304, cases[c].color);
        memset(nv3_rig_vram(r) + SURFACE_PITCH, 0xee, 16);
        nv4_method(r, 1, 0x304, 0x00010004);
        nv4_method(r, 1, 0x308, 0x00010004);
        nv4_method(r, 1, 0x30c, 0x00010004);
        nv4_method(r, 1, 0x400, 0x03020100);
        vram = nv3_rig_vram(r);
        CHECK(!memcmp(vram + SURFACE_PITCH + 4, cases[c].stored, 4), "COLOR %08x: pixels %02x %02x %02x %02x",
              cases[c].color, vram[SURFACE_PITCH + 4], vram[SURFACE_PITCH + 5], vram[SURFACE_PITCH + 6],
              vram[SURFACE_PITCH + 7]);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "COLOR %08x: CACHE1 PUT %03x GET %03x", cases[c].color, rd(r, 0x3210),
              rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* The blit (class 5F) moves 32-bit pixels in an X8R8G8B8 surface pair. */
static void
test_2d_blit_32_bit(void)
{
    nv3_rig_t *r    = nv4_2d_setup(6, 0x0101805f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    for (unsigned i = 0; i < 8; i++)
        vram[i] = (uint8_t) (0x11 * (i + 1));
    nv4_method(r, 1, 0x300, 0x00000000);
    nv4_method(r, 1, 0x304, 0x00020004);
    nv4_method(r, 1, 0x308, 0x00010002);
    CHECK(vram32(r, 2 * SURFACE_PITCH + 16) == 0x44332211 && vram32(r, 2 * SURFACE_PITCH + 20) == 0x88776655,
          "copied %08x %08x", vram32(r, 2 * SURFACE_PITCH + 16), vram32(r, 2 * SURFACE_PITCH + 20));
    CHECK(vram32(r, 2 * SURFACE_PITCH + 24) == 0, "past the copy %08x", vram32(r, 2 * SURFACE_PITCH + 24));
    nv3_rig_destroy(r);
}

/* GDI's monochrome expansion (class 4A, XP's text) of X8R8G8B8 colours into a 32-bit surface. */
static void
test_2d_gdi_mono_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101804a, 0x0e01);

    nv4_method(r, 1, 0x7ec, 0);
    nv4_method(r, 1, 0x7f0, 0x00640064);
    nv4_method(r, 1, 0x7f4, 0x00336699);
    nv4_method(r, 1, 0x7f8, 0x00010008);
    nv4_method(r, 1, 0x7fc, 0x00010000);
    nv4_method(r, 1, 0x800, 0xffffffff);
    CHECK((vram32(r, SURFACE_PITCH) & 0xffffff) == 0x336699 && (vram32(r, SURFACE_PITCH + 28) & 0xffffff) == 0x336699,
          "glyph row %08x .. %08x", vram32(r, SURFACE_PITCH), vram32(r, SURFACE_PITCH + 28));
    CHECK(vram32(r, SURFACE_PITCH + 32) == 0, "past the glyph %08x", vram32(r, SURFACE_PITCH + 32));
    nv3_rig_destroy(r);
}

static uint16_t
vram16_at(nv3_rig_t *r, uint32_t address)
{
    const uint8_t *bytes = nv3_rig_vram(r);

    return (uint16_t) (bytes[address] | (bytes[address + 1] << 8));
}

/* Detonator 3.68's 16-bit desktop draws lines with class 5C: colour (304h), then a point pair (400h, 404h). */
static void
test_2d_line(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101805c, 0x0c00);

    nv4_method(r, 1, 0x304, 0xf800);
    nv4_method(r, 1, 0x400, 0x00010000);
    nv4_method(r, 1, 0x404, 0x00010004);
    CHECK(vram16_at(r, SURFACE_PITCH) == 0xf800 && vram16_at(r, SURFACE_PITCH + 6) == 0xf800, "line %04x .. %04x",
          vram16_at(r, SURFACE_PITCH), vram16_at(r, SURFACE_PITCH + 6));
    CHECK(vram16_at(r, SURFACE_PITCH + 10) == 0 && vram16_at(r, 0) == 0, "around the line %04x %04x",
          vram16_at(r, SURFACE_PITCH + 10), vram16_at(r, 0));
    nv3_rig_destroy(r);
}

/* Class 5Eh has sixteen POINT/SIZE pairs, at 400h + 8i and 404h + 8i. The slots with i odd (408h, 418h, ... 47Ch) are
   rectangles too, and must not stay in CACHE1. */
static void
test_2d_rectangle_slots(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101805e, 0x0c00);

    nv4_method(r, 1, 0x304, 0xf800);
    nv4_method(r, 1, 0x408, 0x00010002); /* slot 1: 1x1 at (2, 1) */
    nv4_method(r, 1, 0x40c, 0x00010001);
    nv4_method(r, 1, 0x478, 0x00020004); /* slot 15: 2x1 at (4, 2) */
    nv4_method(r, 1, 0x47c, 0x00010002);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0xf800, "slot 1 pixel %04x", vram16_at(r, SURFACE_PITCH + 4));
    CHECK(vram16_at(r, 2 * SURFACE_PITCH + 8) == 0xf800 && vram16_at(r, 2 * SURFACE_PITCH + 10) == 0xf800,
          "slot 15 pixels %04x %04x", vram16_at(r, 2 * SURFACE_PITCH + 8), vram16_at(r, 2 * SURFACE_PITCH + 10));
    CHECK(vram16_at(r, 2 * SURFACE_PITCH + 12) == 0 && vram16_at(r, SURFACE_PITCH + 6) == 0, "around %04x %04x",
          vram16_at(r, 2 * SURFACE_PITCH + 12), vram16_at(r, SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
}

/* XP's in-box driver at 32 bpp also uploads A8R8G8B8 images (class 61 format word 0D00h) into an A8R8G8B8 surface
   pair (class 42 format 10, SURFACE_FORMAT CCh). */
static void
test_2d_ifc_argb_into_argb(void)
{
    nv3_rig_t *r = nv4_2d_setup(10, 0x01018061, 0x0d00);

    nv4_method(r, 1, 0x304, 0x00010001);
    nv4_method(r, 1, 0x308, 0x00010001);
    nv4_method(r, 1, 0x30c, 0x00010001);
    nv4_method(r, 1, 0x400, 0x80ff8040);
    CHECK(vram32(r, SURFACE_PITCH + 4) == 0x80ff8040, "pixel %08x", vram32(r, SURFACE_PITCH + 4));
    nv3_rig_destroy(r);
}

/* NVIDIA's 29.57 for XP sends an image to the screen, as 3DMark2000's CPU speed test loads, through NV4's stretched
   image from the CPU (class 76h): COLOR_FORMAT 1 (R5G6B5), SIZE_IN 1024x768, DX_DU and DY_DV 1.0 in 12.20, a clip,
   POINT_12D4, then the pixels two to a word. Refused, SIZE_IN stayed in CACHE1, the pushbuffer stopped, and the
   resource manager spun for good in nvHalFifoIdleChannel_NV04 waiting for CACHE1_DMA_PUSH to empty. */
static void
test_2d_stretched_image(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018076, 0);

    nv4_method(r, 1, 0x300, 1);          /* R5G6B5 */
    nv4_method(r, 1, 0x304, 0x00020002); /* 2x2 */
    nv4_method(r, 1, 0x308, 0x00100000);
    nv4_method(r, 1, 0x30c, 0x00100000);
    nv4_method(r, 1, 0x310, 0);
    nv4_method(r, 1, 0x314, 0x00400040);
    nv4_method(r, 1, 0x318, 0x00400030); /* x 3, y 4 */
    nv4_method(r, 1, 0x400, 0x07e0f800);
    nv4_method(r, 1, 0x404, 0xffff001f);
    const uint32_t row = 4 * SURFACE_PITCH + 3 * 2;
    CHECK(vram16_at(r, row) == 0xf800 && vram16_at(r, row + 2) == 0x07e0 && vram16_at(r, row + SURFACE_PITCH) == 0x001f && vram16_at(r, row + SURFACE_PITCH + 2) == 0xffff,
          "pixels %04x %04x / %04x %04x, CACHE1 PUT %03x GET %03x", vram16_at(r, row), vram16_at(r, row + 2),
          vram16_at(r, row + SURFACE_PITCH), vram16_at(r, row + SURFACE_PITCH + 2), rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* XP 29.57's bltSlowStoVBlt mirrors a blit from system memory with a negative DX_DU or DY_DV and the point past the
   right or bottom edge (DDBLTFX_MIRRORLEFTRIGHT, DDBLTFX_MIRRORUPDOWN). Each pixel then covers the destination pixels
   from the next pixel's position on, up to its own: with steps of -1.0 and the point at the edge, the image drawn
   right to left or bottom to top. A step of 0 covers nothing. Before, a step of 0 or below stayed in CACHE1. */
static void
test_2d_stretched_image_mirrored(void)
{
    static const struct {
        uint32_t    dx_du, dy_dv, point;
        uint16_t    stored[2][2];
        const char *what;
    } cases[] = {
        { 0xfff00000, 0x00100000, 0x00400050, { { 0x07e0, 0xf800 }, { 0xffff, 0x001f } }, "left to right" },
        { 0x00100000, 0xfff00000, 0x00600030, { { 0x001f, 0xffff }, { 0xf800, 0x07e0 } }, "up and down"   },
        { 0xfff00000, 0xfff00000, 0x00600050, { { 0xffff, 0x001f }, { 0x07e0, 0xf800 } }, "both"          },
        { 0,          0x00100000, 0x00400030, { { 0x1234, 0x1234 }, { 0x1234, 0x1234 } }, "step 0"        },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t     *r     = nv4_2d_setup(4, 0x01018076, 0);
        const uint32_t row   = 4 * SURFACE_PITCH + 3 * 2;
        unsigned       wrong = 0;

        for (unsigned y = 0; y < 2; y++)
            for (unsigned x = 0; x < 2; x++)
                memcpy(nv3_rig_vram(r) + row + y * SURFACE_PITCH + x * 2, &(uint16_t) { 0x1234 }, 2);
        nv4_method(r, 1, 0x300, 1);          /* R5G6B5 */
        nv4_method(r, 1, 0x304, 0x00020002); /* 2x2 */
        nv4_method(r, 1, 0x308, cases[c].dx_du);
        nv4_method(r, 1, 0x30c, cases[c].dy_dv);
        nv4_method(r, 1, 0x310, 0);
        nv4_method(r, 1, 0x314, 0x00400040);
        nv4_method(r, 1, 0x318, cases[c].point); /* the destination at x 3, y 4 */
        nv4_method(r, 1, 0x400, 0x07e0f800);
        nv4_method(r, 1, 0x404, 0xffff001f);
        for (unsigned y = 0; y < 2; y++)
            for (unsigned x = 0; x < 2; x++)
                wrong += vram16_at(r, row + y * SURFACE_PITCH + x * 2) != cases[c].stored[y][x];
        CHECK(!wrong, "%s: pixels %04x %04x / %04x %04x", cases[c].what, vram16_at(r, row), vram16_at(r, row + 2),
              vram16_at(r, row + SURFACE_PITCH), vram16_at(r, row + SURFACE_PITCH + 2));
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%s: CACHE1 PUT %03x GET %03x", cases[c].what, rd(r, 0x3210),
              rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* XP 29.57's bltSlowStoVBlt and Win9x 30.82's DirectDraw write DX_DU and DY_DV as (dst << 20) / src + 1, so an
   unstretched blit from system memory steps 1.0 + 2^-20 a pixel (3DMark2000's 1024x768 image, 00100001h). A pixel
   covers the destination pixels whose centres lie in it, and the image lands in place: before, each covered those at
   or after its left edge, the first pixel took two columns and rows and the image moved right and down by one. */
static void
test_2d_stretched_image_driver_steps(void)
{
    nv3_rig_t            *r          = nv4_2d_setup(4, 0x01018076, 0);
    const uint32_t        row        = 4 * SURFACE_PITCH + 3 * 2;
    static const uint16_t want[3][5] = {
        { 0xf800, 0x07e0, 0x001f, 0xffff, 0x1234 },
        { 0x0821, 0x1042, 0x2084, 0x4108, 0x1234 },
        { 0x1234, 0x1234, 0x1234, 0x1234, 0x1234 },
    };
    unsigned wrong = 0;

    for (unsigned y = 0; y < 3; y++)
        for (unsigned x = 0; x < 5; x++)
            memcpy(nv3_rig_vram(r) + row + y * SURFACE_PITCH + x * 2, &(uint16_t) { 0x1234 }, 2);
    nv4_method(r, 1, 0x300, 1);          /* R5G6B5 */
    nv4_method(r, 1, 0x304, 0x00020004); /* 4x2 */
    nv4_method(r, 1, 0x308, 0x00100001);
    nv4_method(r, 1, 0x30c, 0x00100001);
    nv4_method(r, 1, 0x310, 0);
    nv4_method(r, 1, 0x314, 0x00400040);
    nv4_method(r, 1, 0x318, 0x00400030); /* x 3, y 4 */
    nv4_method(r, 1, 0x400, 0x07e0f800);
    nv4_method(r, 1, 0x404, 0xffff001f);
    nv4_method(r, 1, 0x408, 0x10420821);
    nv4_method(r, 1, 0x40c, 0x41082084);
    for (unsigned y = 0; y < 3; y++)
        for (unsigned x = 0; x < 5; x++)
            wrong += vram16_at(r, row + y * SURFACE_PITCH + x * 2) != want[y][x];
    CHECK(!wrong, "rows %04x %04x %04x %04x %04x / %04x %04x %04x %04x %04x / %04x", vram16_at(r, row),
          vram16_at(r, row + 2), vram16_at(r, row + 4), vram16_at(r, row + 6), vram16_at(r, row + 8),
          vram16_at(r, row + SURFACE_PITCH), vram16_at(r, row + SURFACE_PITCH + 2),
          vram16_at(r, row + SURFACE_PITCH + 4), vram16_at(r, row + SURFACE_PITCH + 6),
          vram16_at(r, row + SURFACE_PITCH + 8), vram16_at(r, row + 2 * SURFACE_PITCH));
    nv3_rig_destroy(r);
}

/* Detonator 30.82 for Win9x at 8 bpp draws its desktop through the stretched image (class 76h) too: COLOR_FORMAT 5
   (X8R8G8B8) into a Y8 surface pair, four 8-bit pixels a word, as class 61 takes them. Refused at the first pixels,
   the FIFO stopped and the 1024x768x8 desktop stayed black. */
static void
test_2d_stretched_image_y8(void)
{
    nv3_rig_t *r = nv4_2d_setup(1, 0x01018076, 0);

    nv4_method(r, 1, 0x300, 5);          /* X8R8G8B8 */
    nv4_method(r, 1, 0x304, 0x00010004); /* 4x1 */
    nv4_method(r, 1, 0x308, 0x00100000);
    nv4_method(r, 1, 0x30c, 0x00100000);
    nv4_method(r, 1, 0x310, 0);
    nv4_method(r, 1, 0x314, 0x00400040);
    nv4_method(r, 1, 0x318, 0x00400030); /* x 3, y 4 */
    nv4_method(r, 1, 0x400, 0x44332211);
    const uint8_t *vram = nv3_rig_vram(r);
    const uint32_t row  = 4 * SURFACE_PITCH + 3;
    CHECK(vram[row] == 0x11 && vram[row + 1] == 0x22 && vram[row + 2] == 0x33 && vram[row + 3] == 0x44,
          "pixels %02x %02x %02x %02x, CACHE1 PUT %03x GET %03x", vram[row], vram[row + 1], vram[row + 2], vram[row + 3],
          rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* Xv on the blitter: NVIDIA's Linux 71.86 ("NV05 Video Blitter") and nouveau ("NV Video Blitter") draw each picture
   with the scaled image from memory, NV4's class 77h, from 4:2:2 pixels (COLOR_FORMAT 5: Y0 U Y1 V, object word 1
   1200h; 6: U Y0 V Y1) in a DMA object, into the desktop's linear surface pair, bilinear, centre origin, at 1/2 a
   texel a pixel. Refused at its point (40Ch), CACHE1 stopped and X hung. */
static void
test_2d_scaled_yuv(void)
{
    static const struct {
        uint32_t color_format;
        uint8_t  pixels[8]; /* two white pixels, two red ones */
    } sources[] = {
        { 5, { 235, 128, 235, 128, 81, 90, 81, 240 } },
        { 6, { 128, 235, 128, 235, 90, 81, 240, 81 } }
    };

    for (unsigned i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        nv3_rig_t *r = nv4_2d_setup(6, 0x01018077, 0x1200);

        wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
        nv4_method(r, 1, 0, H_DRAW);
        memcpy(nv3_rig_vram(r) + 0x8000, sources[i].pixels, sizeof(sources[i].pixels));
        nv4_method(r, 1, 0x300, sources[i].color_format);
        nv4_method(r, 1, 0x308, 0);
        nv4_method(r, 1, 0x30c, 0x00400040);
        nv4_method(r, 1, 0x310, 0x00010002); /* x 2, y 1 */
        nv4_method(r, 1, 0x314, 0x00010008); /* 8x1 */
        nv4_method(r, 1, 0x318, 0x00080000);
        nv4_method(r, 1, 0x31c, 0x00100000);
        nv4_method(r, 1, 0x400, 0x00010004);
        nv4_method(r, 1, 0x404, 0x01010008);
        nv4_method(r, 1, 0x408, 0x8000);
        nv4_method(r, 1, 0x40c, 0);
        const uint32_t row = SURFACE_PITCH + 8;
        CHECK((vram32(r, row) & 0xffffff) == 0xffffff && (vram32(r, row + 8) & 0xffffff) == 0xffffff && (vram32(r, row + 20) & 0xfe0000) == 0xfe0000 && (vram32(r, row + 20) & 0x00fcfc) == 0 && (vram32(r, row + 28) & 0xfe0000) == 0xfe0000 && vram32(r, row + 32) == 0 && vram32(r, row - 4) == 0,
              "format %u: %08x %08x %08x %08x, CACHE1 PUT %03x GET %03x", sources[i].color_format, vram32(r, row),
              vram32(r, row + 8), vram32(r, row + 20), vram32(r, row + 28), rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* NVIDIA's Linux 71.86 on the GeForce 256 and the GeForce2 GTS draws X's pictures through NV5's scaled image from
   memory (class 63h) and sets its colour conversion (02FCh) first (traced: method 2FCh data 0, then a stall while it
   was refused). */
static void
test_2d_scaled_63(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* NV5's class: the TNT2 here takes no 63h (not modelled) */
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018063, 0x0e00);

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
    nv4_method(r, 1, 0, H_DRAW);
    put32(r, 0x8000, 0x00123456);
    put32(r, 0x8004, 0x00abcdef);
    nv4_method(r, 1, 0x2fc, 0);
    nv4_method(r, 1, 0x300, 4); /* X8R8G8B8 */
    nv4_method(r, 1, 0x308, 0);
    nv4_method(r, 1, 0x30c, 0x00400040);
    nv4_method(r, 1, 0x310, 0x00010002); /* x 2, y 1 */
    nv4_method(r, 1, 0x314, 0x00010002); /* 2x1 */
    nv4_method(r, 1, 0x318, 0x00100000);
    nv4_method(r, 1, 0x31c, 0x00100000);
    nv4_method(r, 1, 0x400, 0x00010002);
    nv4_method(r, 1, 0x404, 0x00020008); /* pitch 8, corner origin, point sampled */
    nv4_method(r, 1, 0x408, 0x8000);
    nv4_method(r, 1, 0x40c, 0);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x123456 && (vram32(r, SURFACE_PITCH + 12) & 0xffffff) == 0xabcdef,
          "pixels %08x %08x, CACHE1 PUT %03x GET %03x", vram32(r, SURFACE_PITCH + 8), vram32(r, SURFACE_PITCH + 12),
          rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* Win98's Detonator 3.68 and 30.82 and NVIDIA's 71.84 scale a YUY2 overlay's rows through the DVD subpicture (class 38h)
   into the buffer the overlay shows: input and output YUYV, the columns one to one, the overlay picture of format 3
   (TRANSPARENT), which has nothing to blend. The three step the rows and place the input's point differently. Refused
   at its output point (300h), CACHE1 stopped: 3.68 and 30.82 hung while an overlay showed, and 71.84's window stayed
   black. A constant input gives a constant output whatever the filter. NV10's class 88h has the same methods (envytools' pgraph_class_sifm.cc) with an output pitch a multiple of
   64; it took only its binds before. */
static void
test_2d_dvd_transparent(void)
{
    static const struct {
        uint32_t dv_dy, point, overlay_format;
    } draws[] = {
        { 0x055550, 0x00000000, 3 },
        { 0x06db6d, 0xfff8fff8, 3 },
        { 0x06db6d, 0xfffcfff8, 3 }
    };
    static const uint8_t classes[] = { 0x38, 0x88 };

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        const uint32_t pitch = classes[c] == 0x88 ? 0x40 : 0x20;

        if (classes[c] == 0x88 && tnt->board < NV3_RIG_GEFORCE256)
            continue; /* NV10's class */
        for (unsigned i = 0; i < sizeof(draws) / sizeof(draws[0]); i++) {
            nv3_rig_t *r     = nv4_2d_setup(6, 0x01000000 | classes[c], 0);
            unsigned   wrong = 0;

            for (unsigned at = 0; at < 4 * 0x20; at += 4) /* 4x4 at 4000h, the rest of each row as far as the pitch */
                put32(r, 0x4000 + at, 0xf051a551);
            for (unsigned at = 0; at < 10 * pitch; at += 4)
                put32(r, 0x6000 + at, 0x11223344);
            nv4_method(r, 1, 0x184, H_VRAM);
            nv4_method(r, 1, 0x188, H_VRAM);
            nv4_method(r, 1, 0x18c, H_VRAM);
            nv4_method(r, 1, 0x300, 0);
            nv4_method(r, 1, 0x304, 0x00080004); /* 4x8 */
            nv4_method(r, 1, 0x308, 0x00010000 | pitch);
            nv4_method(r, 1, 0x30c, 0x6000);
            nv4_method(r, 1, 0x310, 0x100000);
            nv4_method(r, 1, 0x314, draws[i].dv_dy);
            nv4_method(r, 1, 0x318, 0x00040004); /* 4x4 */
            nv4_method(r, 1, 0x31c, 0x00010020);
            nv4_method(r, 1, 0x320, 0x4000);
            nv4_method(r, 1, 0x324, draws[i].point);
            nv4_method(r, 1, 0x328, 0x100000);
            nv4_method(r, 1, 0x32c, draws[i].dv_dy);
            nv4_method(r, 1, 0x330, 0x00040004);
            nv4_method(r, 1, 0x334, draws[i].overlay_format << 16 | 0x20);
            nv4_method(r, 1, 0x338, 0x4000);
            nv4_method(r, 1, 0x33c, 0);
            for (unsigned y = 0; y < 10; y++)
                for (unsigned x = 0; x < pitch / 4; x++) {
                    const uint32_t expected = y < 8 && x < 2 ? 0xf051a551 : 0x11223344;
                    wrong += vram32(r, 0x6000 + y * pitch + x * 4) != expected;
                }
            CHECK(!wrong, "class %02x draw %u: %u words wrong, the first %08x, the last row's %08x", classes[c], i, wrong,
                  vram32(r, 0x6000), vram32(r, 0x6000 + 7 * pitch));
            CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x draw %u: CACHE1 PUT %03x GET %03x", classes[c], i,
                  rd(r, 0x3210), rd(r, 0x3270));
            nv3_rig_destroy(r);
        }
    }
}

/* VID017, VID034: a DVD draw whose IMAGEOUT point is negative is clipped at the surface's origin as SIFM's is: DVD and
   SIFM take the point through one method (envytools' MthdSifmXy, which stores it with its clip status and makes only
   an odd x a data error). Point (-2, -1), 4x3 pixels of a constant input: pair (0, 1) of rows 0 and 1 is drawn, and
   nothing before the output. Before, the draw waited in CACHE1. */
static void
test_2d_dvd_negative_point(void)
{
    static const uint8_t classes[] = { 0x38, 0x88 };

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        const uint32_t pitch = classes[c] == 0x88 ? 0x40 : 0x20;
        nv3_rig_t     *r;
        unsigned       wrong = 0;

        if (classes[c] == 0x88 && tnt->board < NV3_RIG_GEFORCE256)
            continue; /* NV10's class */
        r = nv4_2d_setup(6, 0x01000000 | classes[c], 0);
        for (unsigned at = 0; at < 4 * 0x20; at += 4)
            put32(r, 0x4000 + at, 0xf051a551);
        for (unsigned at = 0; at < 5 * pitch; at += 4)
            put32(r, 0x6000 - pitch + at, 0x11223344);
        nv4_method(r, 1, 0x184, H_VRAM);
        nv4_method(r, 1, 0x188, H_VRAM);
        nv4_method(r, 1, 0x18c, H_VRAM);
        nv4_method(r, 1, 0x300, 0xfffffffe); /* (-2, -1) */
        nv4_method(r, 1, 0x304, 0x00030004); /* 4x3 */
        nv4_method(r, 1, 0x308, 0x00010000 | pitch);
        nv4_method(r, 1, 0x30c, 0x6000);
        nv4_method(r, 1, 0x310, 0x100000);
        nv4_method(r, 1, 0x314, 0x100000);
        nv4_method(r, 1, 0x318, 0x00040004);
        nv4_method(r, 1, 0x31c, 0x00010020);
        nv4_method(r, 1, 0x320, 0x4000);
        nv4_method(r, 1, 0x324, 0);
        nv4_method(r, 1, 0x328, 0x100000);
        nv4_method(r, 1, 0x32c, 0x100000);
        nv4_method(r, 1, 0x330, 0x00040004);
        nv4_method(r, 1, 0x334, 0x00030020);
        nv4_method(r, 1, 0x338, 0x4000);
        nv4_method(r, 1, 0x33c, 0);
        for (unsigned at = 0; at < 5 * pitch; at += 4) {
            const uint32_t addr     = 0x6000 - pitch + at;
            const uint32_t expected = (addr == 0x6000 || addr == 0x6000 + pitch) ? 0xf051a551 : 0x11223344;
            wrong += vram32(r, addr) != expected;
        }
        CHECK(!wrong && rd(r, 0x3210) == rd(r, 0x3270),
              "class %02x: %u words wrong, (0, 0) %08x, (0, 1) %08x, the word before %08x; CACHE1 PUT %03x GET %03x",
              classes[c], wrong, vram32(r, 0x6000), vram32(r, 0x6000 + pitch), vram32(r, 0x5ffc), rd(r, 0x3210),
              rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* The DVD subpicture steps IMAGEIN's columns by DU_DX from IMAGEIN_POINT's x (rounded to a pixel): each output
   pixel takes the Y at its own step, and each pair the U and V at its first pixel's step in pairs, at half of it,
   filtered as the rows are, and stores them in IMAGEOUT's 4:2:2 order. An 8-pixel ramp (Y 10h + 20h a pixel, U 40h
   + 10h and V 80h + 8 a pair) stretched to 14 pixels gives the ramp at half the steps; an input of the other 4:2:2
   order swaps the bytes; an odd x starts the chroma between two pairs. Before, all three waited in CACHE1. */
static void
test_2d_dvd_columns_scaled(void)
{
    static const struct {
        uint32_t du, out_format, point;
        unsigned width; /* output pixels */
    } draws[] = {
        { 0x80000,  1, 0,    14 },
        { 0x100000, 2, 0,    8  },
        { 0x100000, 1, 0x10, 6  },
    };

    for (unsigned i = 0; i < sizeof(draws) / sizeof(draws[0]); i++) {
        nv3_rig_t *r     = nv4_2d_setup(6, 0x01000038, 0);
        unsigned   wrong = 0;
        uint32_t   expected[8];

        for (unsigned y = 0; y < 2; y++)
            for (unsigned k = 0; k < 4; k++)
                put32(r, 0x4000 + y * 0x20 + 4 * k,
                      (0x80u + 8 * k) << 24 | (0x30u + 0x40 * k) << 16 | (0x40u + 0x10 * k) << 8 | (0x10u + 0x40 * k));
        for (unsigned at = 0; at < 2 * 0x20; at += 4)
            put32(r, 0x6000 + at, 0x11223344);
        nv4_method(r, 1, 0x184, H_VRAM);
        nv4_method(r, 1, 0x188, H_VRAM);
        nv4_method(r, 1, 0x18c, H_VRAM);
        nv4_method(r, 1, 0x300, 0);
        nv4_method(r, 1, 0x304, 0x00020000 | draws[i].width);
        nv4_method(r, 1, 0x308, draws[i].out_format << 16 | 0x20);
        nv4_method(r, 1, 0x30c, 0x6000);
        nv4_method(r, 1, 0x310, draws[i].du);
        nv4_method(r, 1, 0x314, 0x100000);
        nv4_method(r, 1, 0x318, 0x00020008);
        nv4_method(r, 1, 0x31c, 0x00010020);
        nv4_method(r, 1, 0x320, 0x4000);
        nv4_method(r, 1, 0x324, draws[i].point);
        nv4_method(r, 1, 0x328, 0x100000);
        nv4_method(r, 1, 0x32c, 0x100000);
        nv4_method(r, 1, 0x330, 0x00020008);
        nv4_method(r, 1, 0x334, 0x00030020);
        nv4_method(r, 1, 0x338, 0x4000);
        nv4_method(r, 1, 0x33c, 0);
        for (unsigned k = 0; k < 8; k++) {
            /* pixels 2k and 2k + 1 at input pixels c0 / 2 and c1 / 2, the ramps linear between them */
            const unsigned step2 = draws[i].du / 0x80000;
            const unsigned c0 = 2 * (draws[i].point >> 4) + 2 * k * step2, c1 = c0 + step2;
            const unsigned y0 = 0x10 + 0x10 * c0, y1 = 0x10 + 0x10 * c1, u = 0x40 + 4 * c0, v = 0x80 + 2 * c0;
            expected[k] = 2 * k >= draws[i].width ? 0x11223344
                : draws[i].out_format == 2        ? y1 << 24 | v << 16 | y0 << 8 | u
                                                  : v << 24 | y1 << 16 | u << 8 | y0;
        }
        for (unsigned y = 0; y < 2; y++)
            for (unsigned k = 0; k < 8; k++)
                wrong += vram32(r, 0x6000 + y * 0x20 + 4 * k) != expected[k];
        CHECK(!wrong, "draw %u: %u words wrong: %08x %08x %08x, expected %08x %08x %08x; CACHE1 PUT %03x GET %03x", i,
              wrong, vram32(r, 0x6000), vram32(r, 0x6004), vram32(r, 0x6008), expected[0], expected[1], expected[2],
              rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* VID008, VID025: output row y samples IMAGEIN at row y0 + y × DV_DY, y0 IMAGEIN_POINT's y, and blends the two rows
   about it bilinearly by the fraction, as class 77h's centre origin does; above the first row or past the last it
   takes that row. 3.68, 30.82 and 71.84 scale an overlay's rows so, and vppPreScale's bob a field with the point a
   quarter row up or down. At DV_DY 0.5 (80000h), rows of Y 10h + 40h, U 40h + 20h, V 80h + 10h a row make every
   blend exact: sampled at p sixteenths of a row, the output is Y 10h + 4p, U 40h + 2p, V 80h + p. The nearest row
   would give every second output row the row above it. */
static void
test_2d_dvd_rows_scaled(void)
{
    static const uint32_t points[]  = { 0, 0xfffc0000, 0x00040000 }; /* y 0, -1/4, +1/4 row (12.4) */
    static const uint8_t  classes[] = { 0x38, 0x88 };

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        const uint32_t pitch = classes[c] == 0x88 ? 0x40 : 0x20;

        if (classes[c] == 0x88 && tnt->board < NV3_RIG_GEFORCE256)
            continue; /* NV10's class */
        for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
            nv3_rig_t *r     = nv4_2d_setup(6, 0x01000000 | classes[c], 0);
            unsigned   wrong = 0;
            uint32_t   expected[8];

            for (unsigned row = 0; row < 4; row++) /* 4x4, V8YB8U8YA8 */
                for (unsigned k = 0; k < 2; k++)
                    put32(r, 0x4000 + row * 0x20 + 4 * k,
                          (0x80u + 0x10 * row) << 24 | (0x10u + 0x40 * row) << 16 | (0x40u + 0x20 * row) << 8 | (0x10u + 0x40 * row));
            for (unsigned at = 0; at < 9 * pitch; at += 4)
                put32(r, 0x6000 + at, 0x11223344);
            nv4_method(r, 1, 0x184, H_VRAM);
            nv4_method(r, 1, 0x188, H_VRAM);
            nv4_method(r, 1, 0x18c, H_VRAM);
            nv4_method(r, 1, 0x300, 0);
            nv4_method(r, 1, 0x304, 0x00080004); /* 4x8 */
            nv4_method(r, 1, 0x308, 0x00010000 | pitch);
            nv4_method(r, 1, 0x30c, 0x6000);
            nv4_method(r, 1, 0x310, 0x100000);
            nv4_method(r, 1, 0x314, 0x80000);
            nv4_method(r, 1, 0x318, 0x00040004); /* 4x4 */
            nv4_method(r, 1, 0x31c, 0x00010020);
            nv4_method(r, 1, 0x320, 0x4000);
            nv4_method(r, 1, 0x324, points[i]);
            nv4_method(r, 1, 0x328, 0x100000);
            nv4_method(r, 1, 0x32c, 0x80000);
            nv4_method(r, 1, 0x330, 0x00040004);
            nv4_method(r, 1, 0x334, 0x00030020);
            nv4_method(r, 1, 0x338, 0x4000);
            nv4_method(r, 1, 0x33c, 0);
            for (unsigned y = 0; y < 8; y++) {
                const int      at   = (int16_t) (points[i] >> 16) + 8 * (int) y;
                const uint32_t p    = at < 0 ? 0 : at > 48 ? 48
                                                           : (uint32_t) at;
                const uint32_t luma = 0x10 + 4 * p;
                expected[y]         = (0x80 + p) << 24 | luma << 16 | (0x40 + 2 * p) << 8 | luma;
                for (unsigned x = 0; x < pitch / 4; x++)
                    wrong += vram32(r, 0x6000 + y * pitch + 4 * x) != (x < 2 ? expected[y] : 0x11223344);
            }
            for (unsigned x = 0; x < pitch / 4; x++)
                wrong += vram32(r, 0x6000 + 8 * pitch + 4 * x) != 0x11223344;
            CHECK(!wrong, "class %02x point %08x: %u words wrong; rows 0-3 %08x %08x %08x %08x, expected %08x %08x %08x "
                          "%08x",
                  classes[c], points[i], wrong, vram32(r, 0x6000), vram32(r, 0x6000 + pitch),
                  vram32(r, 0x6000 + 2 * pitch), vram32(r, 0x6000 + 3 * pitch), expected[0], expected[1], expected[2],
                  expected[3]);
            nv3_rig_destroy(r);
        }
    }
}

/* Overlay formats 1 (A8V8U8Y8) and 2 (A4V6YB6A4U6YA6, each pixel's alpha above its Y, the 6-bit values and 4-bit
   alphas widened by their top bits again) blend the overlay picture over the scaled input by its alpha: 0 leaves the
   input, full alpha the overlay (Y A0h, U 90h, V B0h; A2h, 92h, B2h from 6 bits). XP 29.57's vppSubPictureEx sends
   both, format 1 as nvAlphaBlendCombination sets it. Before, both waited in CACHE1. */
static void
test_2d_dvd_overlay_formats(void)
{
    static const struct {
        uint32_t format, word, expected;
    } draws[] = {
        { 1, 0xffb090a0, 0xb0a090a0 },
        { 1, 0x00b090a0, 0x80406040 },
        { 2, 0xfb28f928, 0xb2a292a2 },
        { 2, 0x0b28092a, 0x80406040 },
    };

    for (unsigned i = 0; i < sizeof(draws) / sizeof(draws[0]); i++) {
        nv3_rig_t *r     = nv4_2d_setup(6, 0x01000038, 0);
        unsigned   wrong = 0;

        for (unsigned at = 0; at < 4 * 0x20; at += 4) {
            put32(r, 0x4000 + at, 0x80406040); /* Y 40h, U 60h, V 80h */
            put32(r, 0x5000 + at, draws[i].word);
            put32(r, 0x6000 + at, 0x11223344);
        }
        nv4_method(r, 1, 0x184, H_VRAM);
        nv4_method(r, 1, 0x188, H_VRAM);
        nv4_method(r, 1, 0x18c, H_VRAM);
        nv4_method(r, 1, 0x300, 0);
        nv4_method(r, 1, 0x304, 0x00040004);
        nv4_method(r, 1, 0x308, 0x00010020);
        nv4_method(r, 1, 0x30c, 0x6000);
        nv4_method(r, 1, 0x310, 0x100000);
        nv4_method(r, 1, 0x314, 0x100000);
        nv4_method(r, 1, 0x318, 0x00040004);
        nv4_method(r, 1, 0x31c, 0x00010020);
        nv4_method(r, 1, 0x320, 0x4000);
        nv4_method(r, 1, 0x324, 0);
        nv4_method(r, 1, 0x328, 0x100000);
        nv4_method(r, 1, 0x32c, 0x100000);
        nv4_method(r, 1, 0x330, 0x00040004);
        nv4_method(r, 1, 0x334, draws[i].format << 16 | 0x20);
        nv4_method(r, 1, 0x338, 0x5000);
        nv4_method(r, 1, 0x33c, 0);
        for (unsigned y = 0; y < 4; y++)
            for (unsigned x = 0; x < 8; x++)
                wrong += vram32(r, 0x6000 + y * 0x20 + 4 * x) != (x < 2 ? draws[i].expected : 0x11223344);
        CHECK(!wrong, "draw %u: %u words wrong, the first %08x; CACHE1 PUT %03x GET %03x", i, wrong, vram32(r, 0x6000),
              rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* From NV5 on PGRAPH runs the methods that bind a 2D object's surface and context objects with DEBUG_3 bit 29 set,
   and its operation with bit 30 set (envytools' MthdCtx* and MthdOperation); with the bit clear they raise the
   illegal-method error, and the TNT has no such methods. nouveau and NVIDIA's 71.86 set both bits, xf86-video-nv bit
   30 alone (4004FF31h) before its SIFM operation (class 77h, 304h), and neither nv nor Debian 6's nouveau handles the
   interrupt. nouveau (Linux 3.2) sends class 4Ah and 5Fh's on the GeForce 256 with both bits set. Before, the
   GeForce 256 and GeForce2 GTS ran them whatever DEBUG_3 held. */
static void
test_2d_context_methods(void)
{
    static const uint32_t debug_3[] = { 0, 0xf0d4ff31, 0x4004ff31 };

    for (unsigned i = 0; i < sizeof(debug_3) / sizeof(debug_3[0]); i++) {
        const int  context   = (debug_3[i] & tnt->context_methods) != 0;
        const int  operation = (debug_3[i] & tnt->operation_method) != 0;
        nv3_rig_t *r         = nv4_2d_setup(6, 0x0000004a, 0x0e01);

        nv4_ramht(r, 0x1004, 0x14800);
        wr(r, NV4_PRAMIN + 0x14800, 0x44);
        wr(r, 0x40008c, debug_3[i]);
        nv4_method(r, 1, 0x198, H_SURFACE);
        CHECK(((rd(r, 0x400100) & tnt->error_intr) == 0) == context, "DEBUG_3 %08x: SURFACE leaves INTR %08x", debug_3[i],
              rd(r, 0x400100));
        if (context) {
            nv4_method(r, 1, 0x188, 0x1004);
            nv4_method(r, 1, 0x2fc, 3);
            CHECK(rd(r, NV4_PRAMIN + 0x147e0) == 0x0a01804a, "object word A %08x", rd(r, NV4_PRAMIN + 0x147e0));
            nv4_method(r, 1, 0x3fc, 0x336699);
            nv4_method(r, 1, 0x400, 0x00020001); /* x 2, y 1 */
            nv4_method(r, 1, 0x404, 0x00010001);
            CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x336699, "pixel %08x", vram32(r, SURFACE_PITCH + 8));
        }
        nv3_rig_destroy(r);

        r = nv4_2d_setup(6, 0x01000077, 0x1200);
        wr(r, 0x40008c, debug_3[i]);
        nv4_method(r, 1, 0x304, 3);
        CHECK(((rd(r, 0x400100) & tnt->error_intr) == 0) == operation, "DEBUG_3 %08x: OPERATION leaves INTR %08x",
              debug_3[i], rd(r, 0x400100));
        CHECK(!operation || rd(r, NV4_PRAMIN + 0x147e0) == object_word(0x01018077), "SIFM word A %08x",
              rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* xf86-video-nv patches its objects' 2D surface in with bit 24 of the first word on every chip from the TNT on, the
   GeForce 256 too (0100804Ah, class 4Ah; traced); NV5's and later chips' own bind sets bit 25. Either bit binds it. */
static void
test_2d_surface_patched(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0, 0x0e02);

    wr(r, NV4_PRAMIN + 0x147e0, 0x0101804a);
    nv4_method(r, 1, 0, H_DRAW);
    nv4_method(r, 1, 0x3fc, 0x336699);
    nv4_method(r, 1, 0x400, 0x00020001); /* x 2, y 1 */
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x336699, "pixel %08x", vram32(r, SURFACE_PITCH + 8));
    nv3_rig_destroy(r);
}

/* ... and clears with GDI rectangles (class 4A, colour format word 0C01h; points and sizes x in the high half) into a
   Y32 surface pair (class 42 format 11, SURFACE_FORMAT DDh). */
static void
test_2d_gdi_rect_y32(void)
{
    nv3_rig_t *r = nv4_2d_setup(11, 0x0101804a, 0x0c01);

    nv4_method(r, 1, 0x3fc, 0x12345678);
    nv4_method(r, 1, 0x400, 0x00020001); /* x 2, y 1 */
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram32(r, SURFACE_PITCH + 8) == 0x12345678, "pixel %08x", vram32(r, SURFACE_PITCH + 8));
    CHECK(vram32(r, SURFACE_PITCH + 12) == 0 && vram32(r, SURFACE_PITCH + 4) == 0, "around %08x %08x",
          vram32(r, SURFACE_PITCH + 4), vram32(r, SURFACE_PITCH + 12));
    nv3_rig_destroy(r);
}

/* XP's in-box driver at 32 bpp also draws indexed images (class 60) with an A8R8G8B8 palette (format word 0D00h)
   into R5G6B5 surfaces. */
static void
test_2d_indexed_argb_palette_into_565(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018060, 0x0d00);

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* the palette's DMA object: the VRAM one */
    nv4_method(r, 1, 0, H_DRAW);         /* bound again, with it */
    const uint32_t palette[] = { 0x00ffffff, 0x00ff0000, 0x0000ff00, 0x000000ff };
    uint8_t       *vram      = nv3_rig_vram(r);
    for (unsigned i = 0; i < 16; i++)
        vram[0x8000 + i] = (uint8_t) (palette[i / 4] >> (8 * (i % 4)));
    nv4_method(r, 1, 0x3ec, 0);
    nv4_method(r, 1, 0x3f0, 0x8000);
    nv4_method(r, 1, 0x3f4, 0x00010000);
    nv4_method(r, 1, 0x3f8, 0x00010004);
    nv4_method(r, 1, 0x3fc, 0x00010004);
    nv4_method(r, 1, 0x400, 0x03020100);
    CHECK(vram16_at(r, SURFACE_PITCH) == 0xffff && vram16_at(r, SURFACE_PITCH + 2) == 0xf800 && vram16_at(r, SURFACE_PITCH + 4) == 0x07e0 && vram16_at(r, SURFACE_PITCH + 6) == 0x001f,
          "pixels %04x %04x %04x %04x", vram16_at(r, SURFACE_PITCH), vram16_at(r, SURFACE_PITCH + 2),
          vram16_at(r, SURFACE_PITCH + 4), vram16_at(r, SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
}

/* NV5 reuses classes 64h-66h for images: 60h's, 61h's and 76h's methods (envytools' pgraph.cc and
   pgraph_class_ifc.cc). From NV10 on they also take a colour conversion (MthdDither, chipset 10h and later: 3E0h on
   64h, 2F8h on 65h and 66h), which object word A keeps in bits 21:20 as the value + 1, whatever DEBUG_3 holds; on the
   TNT2 the method is not the class's and raises the illegal-method error. Before, the TNT2 took only their format
   methods, and their pixels stayed in CACHE1; then it ran the conversion under DEBUG_3 bit 30. */
static void
test_2d_nv5_images(void)
{
    static const struct {
        uint32_t word0, word1, conversion;
        unsigned format;
    } classes[] = {
        { 0x01018064, 0x0d00, 0x3e0, 4 }, /* 60h's indexed image, A8R8G8B8 palette into R5G6B5 */
        { 0x01018065, 0x0e00, 0x2f8, 6 }, /* 61h's image, X8R8G8B8 into X8R8G8B8 */
        { 0x01018066, 0,      0x2f8, 4 }, /* 76h's stretched image, R5G6B5 into R5G6B5 */
    };

    if (tnt->board < NV3_RIG_TNT2)
        return; /* the TNT's 64h-66h are operation classes */
    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(classes[c].format, classes[c].word0, classes[c].word1);
        uint32_t   got[2];

        if (tnt->board == NV3_RIG_TNT2) {
            wr(r, 0x40008c, 0x4004ff31);
            nv4_method(r, 1, classes[c].conversion, 1);
            CHECK((rd(r, 0x400100) & tnt->error_intr) && rd(r, 0x400108) == 0x40 && rd(r, 0x3210) == rd(r, 0x3270),
                  "class %02x: the conversion leaves INTR %08x NSOURCE %08x, CACHE1 PUT %03x GET %03x",
                  classes[c].word0 & 0xff, rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x3210), rd(r, 0x3270));
            nv3_rig_destroy(r);
            r = nv4_2d_setup(classes[c].format, classes[c].word0, classes[c].word1);
        } else {
            wr(r, 0x40008c, 0);
            nv4_method(r, 1, classes[c].conversion, 1); /* TRUNCATE */
            CHECK(rd(r, NV4_PRAMIN + 0x147e0) == (object_word(classes[c].word0) | 0x200000),
                  "class %02x: word A %08x after the conversion", classes[c].word0 & 0xff,
                  rd(r, NV4_PRAMIN + 0x147e0));
            wr(r, 0x40008c, tnt->context_methods | tnt->operation_method);
        }
        if (c == 0) {
            wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* the palette's DMA object: the VRAM one */
            nv4_method(r, 1, 0, H_DRAW);
            put32(r, 0x8000, 0x00ff0000);
            put32(r, 0x8004, 0x0000ff00);
            nv4_method(r, 1, 0x3ec, 0);
            nv4_method(r, 1, 0x3f0, 0x8000);
            nv4_method(r, 1, 0x3f4, 0x00010001); /* x 1, y 1 */
            nv4_method(r, 1, 0x3f8, 0x00010002);
            nv4_method(r, 1, 0x3fc, 0x00010002);
            nv4_method(r, 1, 0x400, 0x0100);
            got[0] = vram16_at(r, SURFACE_PITCH + 2);
            got[1] = vram16_at(r, SURFACE_PITCH + 4);
            CHECK(got[0] == 0xf800 && got[1] == 0x07e0, "class 64: pixels %04x %04x, CACHE1 PUT %03x GET %03x", got[0],
                  got[1], rd(r, 0x3210), rd(r, 0x3270));
        } else if (c == 1) {
            nv4_method(r, 1, 0x304, 0x00010002);
            nv4_method(r, 1, 0x308, 0x00010002);
            nv4_method(r, 1, 0x30c, 0x00010002);
            nv4_method(r, 1, 0x400, 0x00ff8040);
            nv4_method(r, 1, 0x404, 0x00102030);
            got[0] = vram32(r, SURFACE_PITCH + 8) & 0xffffff;
            got[1] = vram32(r, SURFACE_PITCH + 12) & 0xffffff;
            CHECK(got[0] == 0xff8040 && got[1] == 0x102030, "class 65: pixels %06x %06x, CACHE1 PUT %03x GET %03x",
                  got[0], got[1], rd(r, 0x3210), rd(r, 0x3270));
        } else {
            nv4_method(r, 1, 0x300, 1);          /* R5G6B5 */
            nv4_method(r, 1, 0x304, 0x00010002); /* 2x1 */
            nv4_method(r, 1, 0x308, 0x00100000);
            nv4_method(r, 1, 0x30c, 0x00100000);
            nv4_method(r, 1, 0x310, 0);
            nv4_method(r, 1, 0x314, 0x00400040);
            nv4_method(r, 1, 0x318, 0x00100030); /* x 3, y 1 */
            nv4_method(r, 1, 0x400, 0x07e0f800);
            got[0] = vram16_at(r, SURFACE_PITCH + 6);
            got[1] = vram16_at(r, SURFACE_PITCH + 8);
            CHECK(got[0] == 0xf800 && got[1] == 0x07e0, "class 66: pixels %04x %04x, CACHE1 PUT %03x GET %03x", got[0],
                  got[1], rd(r, 0x3210), rd(r, 0x3270));
        }
        nv3_rig_destroy(r);
    }
}

#define H_CTX_ROP     0x1004u
#define H_CTX_PATTERN 0x1005u

/* A ROP object (class 43) on subchannel 2 set to `rop`, and a monochrome 8x8 pattern (class 44) on subchannel 3,
   every bit set, colour 1 `color`. */
static void
nv4_2d_pattern_rop(nv3_rig_t *r, uint32_t rop, uint32_t color)
{
    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_CTX_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x44);
    wr(r, NV4_PRAMIN + 0x14814, 0x0001);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, rop);
    nv4_method(r, 3, 0, H_CTX_PATTERN);
    nv4_method(r, 3, 0x304, 1);
    nv4_method(r, 3, 0x308, 0);
    nv4_method(r, 3, 0x30c, 1);
    nv4_method(r, 3, 0x310, 0);
    nv4_method(r, 3, 0x314, color);
    nv4_method(r, 3, 0x318, 0xffffffff);
    nv4_method(r, 3, 0x31c, 0xffffffff);
}

/* Detonator 3.68's 32-bit desktop fills GDI rectangles (class 4A, operation ROP_AND) with pattern ROPs into an
   X8R8G8B8 surface pair. */
static void
test_2d_gdi_pattern_rop_32_bit(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0100804a, 0x0e01);

    nv4_2d_pattern_rop(r, 0xf0, 0x00445566);
    nv4_method(r, 1, 0x3fc, 0x00112233);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK((vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x445566, "PATCOPY pixel %08x", vram32(r, SURFACE_PITCH + 8));
    nv3_rig_destroy(r);
}

/* NV1's pattern (class 18h) widens its colours to A8R8G8B8 as it takes them (envytools'
   nv04_pgraph_expand_nv01_ctx_color) and records their format in CTX_FORMAT, as 44h's FORMAT does. A colour reaches a
   16-bit surface by that format: an A8R8G8B8 one by its channels' top bits, R5G6B5 or X1R5G5B5; 44h's A16R5G6B5 and
   X16A1R5G5B5 colours, the ones NVIDIA's drivers send at 16 and 15 bits, as they are. Before, an A8R8G8B8 colour's
   low 16 bits were stored. */
static void
test_2d_nv1_pattern_on_16_bit(void)
{
    static const struct {
        uint32_t surface, pattern, format, color;
        uint16_t expected;
    } cases[] = {
        { 4, 0x18, 3, 0xff8040c0, 0x8218 }, /* R5G6B5 */
        { 3, 0x18, 3, 0xff8040c0, 0x4118 }, /* X1R5G5B5 */
        { 4, 0x44, 3, 0xff8040c0, 0x8218 },
        { 4, 0x44, 1, 0xffff8218, 0x8218 }, /* A16R5G6B5, as the drivers send it */
        { 3, 0x44, 2, 0x00008118, 0x8118 }, /* X16A1R5G5B5 */
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(cases[c].surface, 0x0100804a, 0x0e01);

        nv4_ramht(r, H_CTX_ROP, 0x14800);
        wr(r, NV4_PRAMIN + 0x14800, 0x43);
        nv4_ramht(r, H_CTX_PATTERN, 0x14810);
        wr(r, NV4_PRAMIN + 0x14810, cases[c].pattern);
        wr(r, NV4_PRAMIN + 0x14814, 0x0002);
        nv4_method(r, 2, 0, H_CTX_ROP);
        nv4_method(r, 2, 0x300, 0xf0);
        nv4_method(r, 3, 0, H_CTX_PATTERN);
        nv4_method(r, 3, 0x300, cases[c].format);
        nv4_method(r, 3, 0x304, 2);
        nv4_method(r, 3, 0x308, 0);
        if (cases[c].pattern == 0x44)
            nv4_method(r, 3, 0x30c, 1);
        nv4_method(r, 3, 0x310, 0);
        nv4_method(r, 3, 0x314, cases[c].color);
        nv4_method(r, 3, 0x318, 0xffffffff);
        nv4_method(r, 3, 0x31c, 0xffffffff);
        nv4_method(r, 1, 0x3fc, 0x00112233);
        nv4_method(r, 1, 0x400, 0x00020001);
        nv4_method(r, 1, 0x404, 0x00010001);
        CHECK(vram16_at(r, SURFACE_PITCH + 4) == cases[c].expected, "case %u: pixel %04x, CACHE1 PUT %03x GET %03x", c,
              vram16_at(r, SURFACE_PITCH + 4), rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* ... and blits with them: DSTINVERT is no pattern ROP, but PATINVERT (5Ah) is. */
static void
test_2d_blit_pattern_rop_32_bit(void)
{
    nv3_rig_t *r    = nv4_2d_setup(6, 0x0100805f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    nv4_2d_pattern_rop(r, 0x5a, 0x00ffffff);
    vram[2 * SURFACE_PITCH + 16] = 0x0f;
    nv4_method(r, 1, 0x300, 0x00000000);
    nv4_method(r, 1, 0x304, 0x00020004);
    nv4_method(r, 1, 0x308, 0x00010001);
    CHECK((vram32(r, 2 * SURFACE_PITCH + 16) & 0xffffff) == 0xfffff0, "PATINVERT pixel %08x",
          vram32(r, 2 * SURFACE_PITCH + 16));
    nv3_rig_destroy(r);
}

/* XP's in-box driver and 72.14 (and Win98's 30.82 and 71.84) draw a horizontal dashed pen as class 5C lines (operation
   ROP_AND, ROP CCh) through a 64x1 monochrome pattern (class 44 at A8R8G8B8): a colour of alpha 0 stores nothing. With
   it stored, horizontal dashes came out solid. The bits are XP's dash pattern. */
static void
test_2d_pattern_transparent(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0100805c, 0x0e00);

    for (unsigned i = 0; i < 4 * 64; i++)
        nv3_rig_vram(r)[SURFACE_PITCH + i] = 0x11;
    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_CTX_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x44);
    wr(r, NV4_PRAMIN + 0x14814, 0x0002);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xcc);
    nv4_method(r, 3, 0, H_CTX_PATTERN);
    nv4_method(r, 3, 0x300, 3); /* A8R8G8B8 */
    nv4_method(r, 3, 0x304, 2);
    nv4_method(r, 3, 0x308, 1); /* 64x1 */
    nv4_method(r, 3, 0x30c, 1);
    nv4_method(r, 3, 0x310, 0x00000000); /* alpha 0 */
    nv4_method(r, 3, 0x314, 0xff008000);
    nv4_method(r, 3, 0x318, 0xc0ffffc0);
    nv4_method(r, 3, 0x31c, 0xffc0ffff);
    nv4_method(r, 1, 0x304, 0x00008000);
    nv4_method(r, 1, 0x480, 0);
    nv4_method(r, 1, 0x484, 1);
    nv4_method(r, 1, 0x488, 64);
    nv4_method(r, 1, 0x48c, 1);
    CHECK(vram32(r, SURFACE_PITCH + 4 * 8) == 0x00008000 || (vram32(r, SURFACE_PITCH + 4 * 8) & 0xffffff) == 0x008000,
          "set bit 8 %08x", vram32(r, SURFACE_PITCH + 4 * 8));
    CHECK(vram32(r, SURFACE_PITCH) == 0x11111111, "clear bit 0 stores nothing %08x", vram32(r, SURFACE_PITCH));
    CHECK(vram32(r, SURFACE_PITCH + 4 * 24) == 0x11111111, "clear bit 24 stores nothing %08x",
          vram32(r, SURFACE_PITCH + 4 * 24));

    nv4_method(r, 3, 0x310, 0xff000000); /* opaque: the ROP reads no pattern, so every pixel is the source */
    nv4_method(r, 1, 0x480, 0);
    nv4_method(r, 1, 0x484, 1);
    nv4_method(r, 1, 0x488, 64);
    nv4_method(r, 1, 0x48c, 1);
    CHECK((vram32(r, SURFACE_PITCH) & 0xffffff) == 0x008000, "an opaque pattern %08x", vram32(r, SURFACE_PITCH));
    nv3_rig_destroy(r);
}

/* Into Y8 the alpha is bits 15-8 of the colour: XP's in-box driver and 72.14 write 0000FF02h for an opaque pen and 0 for
   the gaps; Win98's 30.82 and 71.84 write 0202FF02h and FF0000FBh for a transparent background, FF00FFFBh for an opaque
   one. 71.84 leaves 0000FF00h in colour 1 as it goes on to solid lines, which stay solid: the pattern test that
   follows. */
static void
test_2d_pattern_y8_transparent(void)
{
    static const struct {
        uint32_t color[2];
        uint8_t  stored[3]; /* at pixels 0, 8 and 24: pattern bits 0, 1 and 0 */
    } cases[] = {
        { { 0x00000000, 0x0000ff02 }, { 0, 1, 0 } }, /* XP's dashes */
        { { 0x0202ff02, 0xff0000fb }, { 1, 0, 1 } }, /* 71.84's, transparent background */
        { { 0x0202ff02, 0xff00fffb }, { 1, 1, 1 } }, /* opaque background */
        { { 0x0202ff02, 0x0000ff00 }, { 1, 1, 1 } }, /* what 71.84 leaves for solid lines */
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t     *r    = nv4_2d_setup(1, 0x0100805c, 0x0e00);
        const uint8_t *vram = nv3_rig_vram(r);

        memset(nv3_rig_vram(r) + SURFACE_PITCH, 0x11, 64);
        nv4_ramht(r, H_CTX_ROP, 0x14800);
        wr(r, NV4_PRAMIN + 0x14800, 0x43);
        nv4_ramht(r, H_CTX_PATTERN, 0x14810);
        wr(r, NV4_PRAMIN + 0x14810, 0x44);
        wr(r, NV4_PRAMIN + 0x14814, 0x0002);
        nv4_method(r, 2, 0, H_CTX_ROP);
        nv4_method(r, 2, 0x300, 0xcc);
        nv4_method(r, 3, 0, H_CTX_PATTERN);
        nv4_method(r, 3, 0x300, 3);
        nv4_method(r, 3, 0x304, 2);
        nv4_method(r, 3, 0x308, 1);
        nv4_method(r, 3, 0x30c, 1);
        nv4_method(r, 3, 0x310, cases[c].color[0]);
        nv4_method(r, 3, 0x314, cases[c].color[1]);
        nv4_method(r, 3, 0x318, 0xc0ffffc0);
        nv4_method(r, 3, 0x31c, 0xffc0ffff);
        nv4_method(r, 1, 0x304, 0x000000ab);
        nv4_method(r, 1, 0x400, 0x00010000);
        nv4_method(r, 1, 0x404, 0x00010040);
        for (unsigned i = 0; i < 3; i++) {
            const unsigned x = i * 8 + (i == 2 ? 8 : 0);
            CHECK((vram[SURFACE_PITCH + x] == 0xab) == cases[c].stored[i], "case %u: pixel %u %02x", c, x,
                  vram[SURFACE_PITCH + x]);
        }
        nv3_rig_destroy(r);
    }
}

/* At 8 bpp 71.84 leaves 0000FF00h in colour 1 after a dashed line and draws solid lines with ROP CCh. They stay solid. */
static void
test_2d_pattern_y8(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x0100805c, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_CTX_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x44);
    wr(r, NV4_PRAMIN + 0x14814, 0x0002);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xcc);
    nv4_method(r, 3, 0, H_CTX_PATTERN);
    nv4_method(r, 3, 0x300, 3);
    nv4_method(r, 3, 0x304, 2);
    nv4_method(r, 3, 0x308, 1);
    nv4_method(r, 3, 0x30c, 1);
    nv4_method(r, 3, 0x310, 0x0202ff02);
    nv4_method(r, 3, 0x314, 0x0000ff00);
    nv4_method(r, 3, 0x318, 0xfc030000);
    nv4_method(r, 3, 0x31c, 0xfc030000);
    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010000);
    nv4_method(r, 1, 0x404, 0x00010040);
    for (unsigned i = 0; i < 64; i++)
        CHECK(vram[SURFACE_PITCH + i] == 0xab, "pixel %u %02x", i, vram[SURFACE_PITCH + i]);
    nv3_rig_destroy(r);
}

/* rivafb 0.9.2a (Linux 2.4.18) sets its pattern through the NV1-style class 18 on the TNT: shape (308h), colours
   (310h, 314h) and bitmap (318h, 31Ch), which a pattern ROP then draws. */
static void
test_2d_nv1_pattern(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0100804a, 0x0c01);

    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_ramht(r, H_CTX_PATTERN, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x01008018);
    wr(r, NV4_PRAMIN + 0x14814, 0x0202);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xf0);
    nv4_method(r, 3, 0, H_CTX_PATTERN);
    nv4_method(r, 3, 0x308, 0);
    nv4_method(r, 3, 0x310, 0);
    nv4_method(r, 3, 0x314, 0xffffffff);
    nv4_method(r, 3, 0x318, 0xffffffff);
    nv4_method(r, 3, 0x31c, 0xffffffff);
    nv4_method(r, 1, 0x3fc, 0);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0xffff, "PATCOPY pixel %04x", vram16_at(r, SURFACE_PITCH + 4));
    nv3_rig_destroy(r);
}

/* XFree86 3.3.6's riva driver (XF86_SVGA) and rivafb draw the TNT's and TNT2's rectangles and text with NV3's GDI class
   4Bh, objects as their riva_tbl.h gives them (word 0 0100804Bh, word 1 0C02h: R5G6B5, the lowest bit first). Refused at
   its first colour (3FCh), the FIFO stopped: X came up and drew no window, and rivafb spun on the FIFO's free count. */
static void
test_2d_nv3_gdi(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0100804b, 0x0c02);

    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xcc);
    nv4_method(r, 1, 0x3fc, 0xf800); /* A: a rectangle at x 2, y 1, 2x1 */
    nv4_method(r, 1, 0x500, 0x00020001);
    nv4_method(r, 1, 0x504, 0x00020001);
    nv4_method(r, 1, 0x7f4, 0x00020000); /* B: 0,2 to 4,4 inside 1,2 to 64,64 */
    nv4_method(r, 1, 0x7f8, 0x00400040);
    nv4_method(r, 1, 0x7fc, 0x07e0);
    nv4_method(r, 1, 0x800, 0x00020001);
    nv4_method(r, 1, 0x804, 0x00040003);
    nv4_method(r, 1, 0xbec, 0); /* C: the set bits of 8x1 at 0,5 */
    nv4_method(r, 1, 0xbf0, 0x00400040);
    nv4_method(r, 1, 0xbf4, 0x001f);
    nv4_method(r, 1, 0xbf8, 0x00010008);
    nv4_method(r, 1, 0xbfc, 0x00050000);
    nv4_method(r, 1, 0xc00, 0x05);
    nv4_method(r, 1, 0xfe8, 0); /* D: 8 bits a row in, 3x2 out at 0,6 */
    nv4_method(r, 1, 0xfec, 0x00400040);
    nv4_method(r, 1, 0xff0, 0x8410);
    nv4_method(r, 1, 0xff4, 0x00020008);
    nv4_method(r, 1, 0xff8, 0x00020003);
    nv4_method(r, 1, 0xffc, 0x00060000);
    nv4_method(r, 1, 0x1000, 0xfff2);
    nv4_method(r, 1, 0x13e4, 0); /* E: both colours, 8 bits a row in, 3x1 out at 0,8 */
    nv4_method(r, 1, 0x13e8, 0x00400040);
    nv4_method(r, 1, 0x13ec, 0x1111);
    nv4_method(r, 1, 0x13f0, 0x2222);
    nv4_method(r, 1, 0x13f4, 0x00010008);
    nv4_method(r, 1, 0x13f8, 0x00010003);
    nv4_method(r, 1, 0x13fc, 0x00080000);
    nv4_method(r, 1, 0x1400, 0xf2);
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0xf800 && vram16_at(r, SURFACE_PITCH + 6) == 0xf800 && !vram16_at(r, SURFACE_PITCH + 2) && !vram16_at(r, SURFACE_PITCH + 8),
          "A %04x %04x", vram16_at(r, SURFACE_PITCH + 4), vram16_at(r, SURFACE_PITCH + 6));
    CHECK(vram16_at(r, 2 * SURFACE_PITCH + 2) == 0x07e0 && vram16_at(r, 3 * SURFACE_PITCH + 4) == 0x07e0 && !vram16_at(r, 2 * SURFACE_PITCH) && !vram16_at(r, 2 * SURFACE_PITCH + 6),
          "B %04x %04x", vram16_at(r, 2 * SURFACE_PITCH + 2), vram16_at(r, 3 * SURFACE_PITCH + 4));
    CHECK(vram16_at(r, 5 * SURFACE_PITCH) == 0x001f && !vram16_at(r, 5 * SURFACE_PITCH + 2) && vram16_at(r, 5 * SURFACE_PITCH + 4) == 0x001f,
          "C %04x %04x", vram16_at(r, 5 * SURFACE_PITCH), vram16_at(r, 5 * SURFACE_PITCH + 4));
    CHECK(!vram16_at(r, 6 * SURFACE_PITCH) && vram16_at(r, 6 * SURFACE_PITCH + 2) == 0x8410 && !vram16_at(r, 6 * SURFACE_PITCH + 8) && vram16_at(r, 7 * SURFACE_PITCH + 4) == 0x8410 && !vram16_at(r, 7 * SURFACE_PITCH + 6),
          "D %04x %04x", vram16_at(r, 6 * SURFACE_PITCH + 2), vram16_at(r, 7 * SURFACE_PITCH + 4));
    CHECK(vram16_at(r, 8 * SURFACE_PITCH) == 0x1111 && vram16_at(r, 8 * SURFACE_PITCH + 2) == 0x2222 && vram16_at(r, 8 * SURFACE_PITCH + 4) == 0x1111 && !vram16_at(r, 8 * SURFACE_PITCH + 6),
          "E %04x %04x %04x", vram16_at(r, 8 * SURFACE_PITCH), vram16_at(r, 8 * SURFACE_PITCH + 2),
          vram16_at(r, 8 * SURFACE_PITCH + 4));
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);

    /* rivafb's 8 bpp console: word 1 0302h (X24Y8) into a Y8 surface pair */
    r = nv4_2d_setup(1, 0x0100804b, 0x0302);
    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xcc);
    nv4_method(r, 1, 0x3fc, 0x5a);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00020001);
    nv4_method(r, 1, 0x13e4, 0);
    nv4_method(r, 1, 0x13e8, 0x00400040);
    nv4_method(r, 1, 0x13ec, 0x11);
    nv4_method(r, 1, 0x13f0, 0x22);
    nv4_method(r, 1, 0x13f4, 0x00010008);
    nv4_method(r, 1, 0x13f8, 0x00010003);
    nv4_method(r, 1, 0x13fc, 0x00080000);
    nv4_method(r, 1, 0x1400, 0xf2);
    const uint8_t *vram = nv3_rig_vram(r);
    CHECK(vram[SURFACE_PITCH + 2] == 0x5a && vram[SURFACE_PITCH + 3] == 0x5a && !vram[SURFACE_PITCH + 4],
          "Y8 rectangle %02x %02x", vram[SURFACE_PITCH + 2], vram[SURFACE_PITCH + 3]);
    CHECK(vram[8 * SURFACE_PITCH] == 0x11 && vram[8 * SURFACE_PITCH + 1] == 0x22 && vram[8 * SURFACE_PITCH + 2] == 0x11 && !vram[8 * SURFACE_PITCH + 3],
          "Y8 bitmap %02x %02x %02x", vram[8 * SURFACE_PITCH], vram[8 * SURFACE_PITCH + 1], vram[8 * SURFACE_PITCH + 2]);
    nv3_rig_destroy(r);

    /* ... and at depth 15, word 1 0902h (X17R5G5B5) into an X1R5G5B5 pair (class 42 format 2) */
    r = nv4_2d_setup(2, 0x0100804b, 0x0902);
    nv4_ramht(r, H_CTX_ROP, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_method(r, 2, 0, H_CTX_ROP);
    nv4_method(r, 2, 0x300, 0xcc);
    nv4_method(r, 1, 0x3fc, 0x7c1f);
    nv4_method(r, 1, 0x400, 0x00020001);
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0x7c1f && !vram16_at(r, SURFACE_PITCH + 6), "X1R5G5B5 rectangle %04x",
          vram16_at(r, SURFACE_PITCH + 4));
    nv3_rig_destroy(r);
}

/* ... and NV3's surface classes: 58h the 2D destination, 59h its source, 5Ah the colour and 5Bh the zeta surface. Utah-GLX
   sets its back and depth buffers' offsets with 5Ah and 5Bh (30Ch); refused, its glxgears stopped the FIFO. */
static void
test_2d_nv3_surfaces(void)
{
    for (unsigned i = 0; i < 4; i++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x58 + i, 0);

        nv4_method(r, 1, 0x308, 0x400);
        nv4_method(r, 1, 0x30c, 0x12340);
        CHECK(rd(r, 0x400640 + 4 * i) == 0x12340 && rd(r, 0x400670 + 4 * i) == 0x400, "class %02x: offset %08x, pitch %08x",
              0x58 + i, rd(r, 0x400640 + 4 * i), rd(r, 0x400670 + 4 * i));
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x: CACHE1 PUT %03x GET %03x", 0x58 + i, rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* Their FORMAT method (300h) takes four values, which store internal codes 1h (Y8), 2h (X1R5G5B5_Z1R5G5B5), 6h (Y16)
   and 7h (X8R8G8B8_Z8R8G8B8) in the surface's own four bits of 400724h. */
static void
test_2d_nv3_surface_format(void)
{
    static const uint32_t values[] = { 0x01010000, 0x01000000, 0x01010001, 0x00000001 };
    static const uint32_t codes[]  = { 1, 2, 6, 7 };

    for (unsigned i = 0; i < 4; i++)
        for (unsigned v = 0; v < 4; v++) {
            nv3_rig_t     *r      = nv4_2d_setup(4, 0x58 + i, 0);
            const uint32_t before = rd(r, 0x400724);

            nv4_method(r, 1, 0x300, values[v]);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x value %08x: CACHE1 PUT %03x GET %03x", 0x58 + i, values[v],
                  rd(r, 0x3210), rd(r, 0x3270));
            CHECK(rd(r, 0x400724) == ((before & ~(0xfu << 4 * i)) | codes[v] << 4 * i),
                  "class %02x value %08x: 400724h %08x, was %08x", 0x58 + i, values[v], rd(r, 0x400724), before);
            nv3_rig_destroy(r);
        }
}

/* Detonator 3.68's 8-bit desktop draws lines (class 5C, colour format word 0E00h, X8R8G8B8) into a Y8 surface pair
   (class 42 format 1): the colour's low byte. */
static void
test_2d_line_y8(void)
{
    nv3_rig_t *r = nv4_2d_setup(1, 0x0101805c, 0x0e00);

    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010000);
    nv4_method(r, 1, 0x404, 0x00010004);
    const uint8_t *vram = nv3_rig_vram(r);
    CHECK(vram[SURFACE_PITCH] == 0xab && vram[SURFACE_PITCH + 3] == 0xab, "line %02x .. %02x", vram[SURFACE_PITCH],
          vram[SURFACE_PITCH + 3]);
    CHECK(vram[SURFACE_PITCH + 5] == 0, "past the line %02x", vram[SURFACE_PITCH + 5]);
    nv3_rig_destroy(r);
}

/* Detonator 3.68 draws a rounded rectangle's outline with class 5C as a pair (400h, 404h) and then
   polyline points from 500h on, wrapping from 57Ch to 500h: each point draws from the one before, the first one from
   the pair's end. Not taken, the points stayed in CACHE1 and the driver waited for its notify for good. */
static void
test_2d_polyline(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x0101805c, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010001);
    nv4_method(r, 1, 0x404, 0x00010005);
    nv4_method(r, 1, 0x500, 0x00050005);
    CHECK(vram[1 * SURFACE_PITCH + 5] == 0xab && vram[4 * SURFACE_PITCH + 5] == 0xab, "from the pair's end %02x .. %02x",
          vram[1 * SURFACE_PITCH + 5], vram[4 * SURFACE_PITCH + 5]);
    CHECK(vram[5 * SURFACE_PITCH + 5] == 0, "the end is left out %02x", vram[5 * SURFACE_PITCH + 5]);
    nv4_method(r, 1, 0x504, 0x00050009);
    CHECK(vram[5 * SURFACE_PITCH + 5] == 0xab && vram[5 * SURFACE_PITCH + 8] == 0xab, "from the point before %02x .. %02x",
          vram[5 * SURFACE_PITCH + 5], vram[5 * SURFACE_PITCH + 8]);
    for (unsigned i = 2; i < 32; i++)
        nv4_method(r, 1, 0x500 + 4 * i, 0x00050000 | (8 + i));
    nv4_method(r, 1, 0x500, 0x00080027);
    CHECK(vram[5 * SURFACE_PITCH + 38] == 0xab && vram[6 * SURFACE_PITCH + 39] == 0xab, "wrapped %02x, %02x",
          vram[5 * SURFACE_PITCH + 38], vram[6 * SURFACE_PITCH + 39]);
    nv3_rig_destroy(r);
}

/* XP's Detonator 6.50 draws a polyline with class 5C's 32-bit points (580h the x, 584h the y, which draws), on from a
   pair's end too. Not taken, XP's driver stopped and Windows ended in a stop error. */
static void
test_2d_polyline32(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x0101805c, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010001);
    nv4_method(r, 1, 0x404, 0x00010005);
    nv4_method(r, 1, 0x580, 5);
    nv4_method(r, 1, 0x584, 5);
    CHECK(vram[1 * SURFACE_PITCH + 5] == 0xab && vram[4 * SURFACE_PITCH + 5] == 0xab, "from the pair's end %02x .. %02x",
          vram[1 * SURFACE_PITCH + 5], vram[4 * SURFACE_PITCH + 5]);
    nv4_method(r, 1, 0x588, 9);
    nv4_method(r, 1, 0x58c, 5);
    CHECK(vram[5 * SURFACE_PITCH + 5] == 0xab && vram[5 * SURFACE_PITCH + 8] == 0xab, "from the point before %02x .. %02x",
          vram[5 * SURFACE_PITCH + 5], vram[5 * SURFACE_PITCH + 8]);
    nv3_rig_destroy(r);
}

/* The 2D words NVIDIA's resource managers save with a channel on a context switch and write back when it returns
   (nvHalGrUnloadChannelContext_NV04 and nvHalGrLoadChannelContext_NV04 in 29.57; the NV10 pair takes the same 2D
   words): the vertex RAM; 400500h-400584h (the XY logic, VALID1, SOURCE_COLOR, MISC24_0-2, MISC32_1-3, the user and
   object clips); 400600h-40060Ch (MONO_COLOR0, ROP3, BETA_AND, BETA_PREMULT); the DMA registers 401000h-40100Ch; and
   DMA_PITCH, DVD_FORMAT and SIFM_MODE, which are at 400760h on the TNT and TNT2 and at 400770h from the GeForce 256
   on (a first address of 0 below). */
typedef struct {
    uint32_t first, last;
} rm_range_t;

static const rm_range_t rm_2d_ranges[] = {
    { 0x400400, 0x4004fc },
    { 0x400500, 0x400584 },
    { 0x400600, 0x40060c },
    { 0x401000, 0x40100c },
    { 0,        8        },
};

#define RM_2D_WORDS (64 + 34 + 4 + 4 + 3)

/* The TNT family's Direct3D words the resource managers save and load besides those (nvHalGrLoadChannelContext_NV04
   in 6.50): the combiners, texture formats and filters (400590h-4005B4h), the TLV words (4005C0h-4005E0h), CONFIG,
   STENCIL_FUNC, STENCIL_OP and BLEND (400818h-400824h) and the vertex RAM's U, V and RHW (400D00h-400DBCh). */
static const rm_range_t rm_d3d_ranges[] = {
    { 0x400590, 0x40059c },
    { 0x4005a8, 0x4005b4 },
    { 0x4005c0, 0x4005e0 },
    { 0x400818, 0x400824 },
    { 0x400d00, 0x400dbc },
};

#define RM_D3D_WORDS (4 + 4 + 9 + 4 + 48)

static uint32_t
rm_address(const rm_range_t *range, uint32_t offset)
{
    return range->first ? offset : (tnt->board >= NV3_RIG_GEFORCE256 ? 0x400770 : 0x400760) + offset;
}

static void
rm_unload(nv3_rig_t *r, const rm_range_t *ranges, unsigned count, uint32_t *words)
{
    unsigned n = 0;

    for (unsigned i = 0; i < count; i++)
        for (uint32_t addr = ranges[i].first; addr <= ranges[i].last; addr += 4)
            words[n++] = rd(r, rm_address(&ranges[i], addr));
}

static void
rm_load(nv3_rig_t *r, const rm_range_t *ranges, unsigned count, const uint32_t *words)
{
    unsigned n = 0;

    for (unsigned i = 0; i < count; i++)
        for (uint32_t addr = ranges[i].first; addr <= ranges[i].last; addr += 4)
            wr(r, rm_address(&ranges[i], addr), words[n++]);
}

static void
rm_2d_unload(nv3_rig_t *r, uint32_t *words)
{
    rm_unload(r, rm_2d_ranges, sizeof(rm_2d_ranges) / sizeof(rm_2d_ranges[0]), words);
}

static void
rm_2d_load(nv3_rig_t *r, const uint32_t *words)
{
    rm_load(r, rm_2d_ranges, sizeof(rm_2d_ranges) / sizeof(rm_2d_ranges[0]), words);
}

/* Two channels drawing 2D share PGRAPH; the resource manager's save and restore of the words above is all that keeps
   them apart. A line's end point and colour, and the colour and beta registers, come back with the channel: its
   polyline goes on from its own line. Before, the TNT and TNT2 kept no colour registers and no chip kept the line
   in the vertex RAM, so the polyline started at the other channel's point in the other channel's colour. */
static void
test_2d_line_state_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101805c, 0x0e00);
    uint32_t   saved[RM_2D_WORDS];

    nv4_method(r, 1, 0x304, 0x00ff0000);
    nv4_method(r, 1, 0x400, 0x00030002); /* (2, 3) */
    nv4_method(r, 1, 0x404, 0x000a0015); /* to (21, 10) */
    wr(r, 0x400600, 0x00123456);
    wr(r, 0x400608, 0x3f800000);
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x304, 0x000000ff); /* the other channel's line */
    nv4_method(r, 1, 0x400, 0x00100019);
    nv4_method(r, 1, 0x404, 0x001c001e);
    wr(r, 0x400600, 0x00654321);
    wr(r, 0x400608, 0);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x500, 0x001d0003); /* on to (3, 29) */
    CHECK((vram32(r, 10 * SURFACE_PITCH + 21 * 4) & 0xffffff) == 0xff0000 && (vram32(r, 28 * SURFACE_PITCH + 4 * 4) & 0xffffff) == 0xff0000,
          "the polyline from (21, 10): %08x .. %08x", vram32(r, 10 * SURFACE_PITCH + 21 * 4),
          vram32(r, 28 * SURFACE_PITCH + 4 * 4));
    CHECK(rd(r, 0x400600) == 0x00123456 && rd(r, 0x400608) == 0x3f800000, "MONO_COLOR0 %08x, BETA_AND %08x",
          rd(r, 0x400600), rd(r, 0x400608));
    nv3_rig_destroy(r);
}

/* An image from the CPU (61h) goes on where it stopped when its channel comes back, after another channel's image. */
static void
test_2d_image_cursor_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);
    uint32_t   saved[RM_2D_WORDS];

    nv4_method(r, 1, 0x304, 0x00040003); /* 2x3 at (3, 4) */
    nv4_method(r, 1, 0x308, 0x00030002);
    nv4_method(r, 1, 0x30c, 0x00030002);
    nv4_method(r, 1, 0x400, 0x00111111);
    nv4_method(r, 1, 0x404, 0x00222222);
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x304, 0x00160014); /* the other channel's 1x1 at (20, 22) */
    nv4_method(r, 1, 0x308, 0x00010001);
    nv4_method(r, 1, 0x30c, 0x00010001);
    nv4_method(r, 1, 0x400, 0x00999999);
    rm_2d_load(r, saved);
    for (unsigned i = 0; i < 4; i++)
        nv4_method(r, 1, 0x408 + 4 * i, 0x00333333 + 0x00111111 * i);
    CHECK((vram32(r, 22 * SURFACE_PITCH + 20 * 4) & 0xffffff) == 0x999999, "the other image %08x",
          vram32(r, 22 * SURFACE_PITCH + 20 * 4));
    for (unsigned i = 0; i < 4; i++) {
        const uint32_t at = (5 + i / 2) * SURFACE_PITCH + (3 + i % 2) * 4;
        CHECK((vram32(r, at) & 0xffffff) == 0x333333 + 0x111111 * i, "row %u pixel %u: %08x", 1 + i / 2, i % 2,
              vram32(r, at));
    }
    nv3_rig_destroy(r);
}

/* A DVD subpicture (38h) of a 4x4 YUY2 image at `in` into a 4x4 output at `out`, pitch 20h each, the overlay picture
   TRANSPARENT; with `draw` OVERLAY_POINT (33Ch) last. */
static void
dvd_setup(nv3_rig_t *r, uint32_t out, uint32_t in, int draw)
{
    static const uint32_t methods[] = {
        0,
        0x00040004,
        0x00010020,
        0,
        0x100000,
        0x100000,
        0x00040004,
        0x00010020,
        0,
        0,
        0x100000,
        0x100000,
        0x00040004,
        0x00030020,
        0,
    };

    nv4_method(r, 1, 0x184, H_VRAM);
    nv4_method(r, 1, 0x188, H_VRAM);
    nv4_method(r, 1, 0x18c, H_VRAM);
    for (unsigned i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
        nv4_method(r, 1, 0x300 + 4 * i, i == 3 ? out : i == 8 || i == 14 ? in
                                                                         : methods[i]);
    if (draw)
        nv4_method(r, 1, 0x33c, 0);
}

/* The DVD subpicture keeps its methods' values in the PGRAPH words envytools' hwtest maps them to
   (pgraph_class_sifm.cc): the vertex RAM, SOURCE_COLOR, MISC24, MISC32, surface 4, DMA_PITCH, DVD_FORMAT and the DMA
   offsets. NVIDIA's resource managers save all of them with a channel (nvHalGrUnloadChannelContext_NV04 and _NV10), so
   a channel switched out between its setup and its OVERLAY_POINT draws its own picture when it comes back. Before, the
   class kept them apart from PGRAPH, and the draw took the other channel's. */
static void
test_2d_dvd_across_switch(void)
{
    const uint32_t dma_pitch = tnt->board < NV3_RIG_GEFORCE256 ? 0x400760 : 0x400770;
    const struct {
        uint32_t first, last;
    } ranges[] = {
        { 0x400570,  0x400584      },
        { 0x400640,  0x400680      },
        { 0x400724,  0x400724      },
        { dma_pitch, dma_pitch + 4 },
        { 0x401000,  0x401004      },
    };
    nv3_rig_t *r = nv4_2d_setup(6, 0x01000038, 0);
    uint32_t   saved[RM_2D_WORDS], dvd[32];
    unsigned   n = 0, wrong = 0;

    for (unsigned at = 0; at < 4 * 0x20; at += 4) {
        put32(r, 0x4000 + at, 0xf051a551); /* this channel's image */
        put32(r, 0x5000 + at, 0x12345678); /* the other's */
        put32(r, 0x6000 + at, 0x11223344);
        put32(r, 0x7000 + at, 0x11223344);
    }
    dvd_setup(r, 0x6000, 0x4000, 0);
    rm_2d_unload(r, saved);
    for (unsigned i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++)
        for (uint32_t addr = ranges[i].first; addr <= ranges[i].last; addr += 4)
            dvd[n++] = rd(r, addr);
    dvd_setup(r, 0x7000, 0x5000, 1);
    rm_2d_load(r, saved);
    n = 0;
    for (unsigned i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++)
        for (uint32_t addr = ranges[i].first; addr <= ranges[i].last; addr += 4)
            wr(r, addr, dvd[n++]);
    nv4_method(r, 1, 0x33c, 0);
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 2; x++) {
            wrong += vram32(r, 0x6000 + y * 0x20 + x * 4) != 0xf051a551;
            wrong += vram32(r, 0x7000 + y * 0x20 + x * 4) != 0x12345678;
        }
    CHECK(!wrong, "%u words wrong: this channel's first %08x, the other's %08x, CACHE1 PUT %03x GET %03x", wrong,
          vram32(r, 0x6000), vram32(r, 0x7000), rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* Whether `count` 32-bit pixels from (x, y) are all `color`. */
static int
row_is(nv3_rig_t *r, unsigned x, unsigned y, unsigned count, uint32_t color)
{
    for (unsigned i = 0; i < count; i++)
        if ((vram32(r, y * SURFACE_PITCH + (x + i) * 4) & 0xffffff) != color)
            return 0;
    return 1;
}

/* GDI's bitmaps (4Ah) go on in their channel's colours, point, sizes and clip after another channel's bitmap. Group E
   keeps its colours in MONO_COLOR0 and MISC32_1, its point in vertex 4, its sizes in vertices 3 and 5, vertex 7's Y
   and MISC24_0, its clip in OCLIP; group C its one size in vertices 3 and 5 and 7's Y (envytools' MthdBitmapColor0,
   MthdBitmapColor1, MthdVtxXy, MthdIfcSize, MthdClipXy). Vertex 3 counts the bits drawn. The resource manager saves
   them all. Before, the class kept them in a copy of its own, so A's last rows took B's state and drew nothing. */
static void
test_2d_bitmap_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101804a, 0x0e01);
    uint32_t   saved[RM_2D_WORDS];

    /* A, group E: 32x3 at (2, 3), set bits red, clear bits blue */
    nv4_method(r, 1, 0xbe4, 0);
    nv4_method(r, 1, 0xbe8, 0x00400040);
    nv4_method(r, 1, 0xbec, 0x000000ff);
    nv4_method(r, 1, 0xbf0, 0x00ff0000);
    nv4_method(r, 1, 0xbf4, 0x00030020);
    nv4_method(r, 1, 0xbf8, 0x00030020);
    nv4_method(r, 1, 0xbfc, 0x00030002);
    nv4_method(r, 1, 0xc00, 0xffffffff);
    rm_2d_unload(r, saved);
    /* B: 16x1 at (4, 20) in green and yellow, clipped to rows 16-31 */
    nv4_method(r, 1, 0xbe4, 0x00100000);
    nv4_method(r, 1, 0xbe8, 0x00200040);
    nv4_method(r, 1, 0xbec, 0x00ffff00);
    nv4_method(r, 1, 0xbf0, 0x0000ff00);
    nv4_method(r, 1, 0xbf4, 0x00010010);
    nv4_method(r, 1, 0xbf8, 0x00010010);
    nv4_method(r, 1, 0xbfc, 0x00140004);
    nv4_method(r, 1, 0xc00, 0xffffffff);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0xc04, 0);
    nv4_method(r, 1, 0xc08, 0xffffffff);
    CHECK(row_is(r, 4, 20, 16, 0x00ff00), "E: the other bitmap %08x", vram32(r, 20 * SURFACE_PITCH + 16));
    CHECK(row_is(r, 2, 3, 32, 0xff0000) && row_is(r, 2, 4, 32, 0x0000ff) && row_is(r, 2, 5, 32, 0xff0000),
          "E: rows %08x %08x %08x", vram32(r, 3 * SURFACE_PITCH + 8), vram32(r, 4 * SURFACE_PITCH + 8),
          vram32(r, 5 * SURFACE_PITCH + 8));

    /* A, group C: 48x2 at (2, 8) in white; its second word ends 16 bits into the second row, which the save draws */
    nv4_method(r, 1, 0x7ec, 0);
    nv4_method(r, 1, 0x7f0, 0x00400040);
    nv4_method(r, 1, 0x7f4, 0x00ffffff);
    nv4_method(r, 1, 0x7f8, 0x00020030);
    nv4_method(r, 1, 0x7fc, 0x00080002);
    nv4_method(r, 1, 0x800, 0xffffffff);
    nv4_method(r, 1, 0x804, 0xffffffff);
    rm_2d_unload(r, saved);
    /* B: 16x1 at (4, 24) in green, clipped to rows 16-31 */
    nv4_method(r, 1, 0x7ec, 0x00100000);
    nv4_method(r, 1, 0x7f0, 0x00200040);
    nv4_method(r, 1, 0x7f4, 0x0000ff00);
    nv4_method(r, 1, 0x7f8, 0x00010010);
    nv4_method(r, 1, 0x7fc, 0x00180004);
    nv4_method(r, 1, 0x800, 0xffffffff);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x808, 0xffffffff);
    CHECK(row_is(r, 4, 24, 16, 0x00ff00), "C: the other bitmap %08x", vram32(r, 24 * SURFACE_PITCH + 16));
    CHECK(row_is(r, 2, 8, 48, 0xffffff) && row_is(r, 2, 9, 48, 0xffffff), "C: rows %08x .. %08x, %08x .. %08x",
          vram32(r, 8 * SURFACE_PITCH + 8), vram32(r, 8 * SURFACE_PITCH + 49 * 4), vram32(r, 9 * SURFACE_PITCH + 8),
          vram32(r, 9 * SURFACE_PITCH + 49 * 4));
    nv3_rig_destroy(r);
}

/* GDI group C's bitmap takes the sizes the last size methods gave, whichever group's. NVIDIA's XP drivers (29.57,
   6.50, 71.89) send group E's SIZE_IN_E, SIZE_OUT_E and POINT_E before group C's data: rows of SIZE_IN's width, of
   which SIZE_OUT's columns draw; Windows 98's send SIZE_C and POINT_C. Before, group C read its width from vertex 5
   (SIZE_OUT) whichever method set it, and XP's desktop text came out scrambled. */
static void
test_2d_gdi_bitmap_sizes(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101804a, 0x0e01);

    /* XP: rows ff, 81 and ff of 8 bits, 6 drawn, at (2, 2) */
    nv4_method(r, 1, 0x7f4, 0x00ffffff);
    nv4_method(r, 1, 0x7ec, 0);
    nv4_method(r, 1, 0x7f0, 0x00400040);
    nv4_method(r, 1, 0xbf4, 0x00030008);
    nv4_method(r, 1, 0xbf8, 0x00030006);
    nv4_method(r, 1, 0xbfc, 0x00020002);
    nv4_method(r, 1, 0x800, 0x00ff81ff);
    CHECK(row_is(r, 2, 2, 6, 0xffffff) && row_is(r, 8, 2, 2, 0) && row_is(r, 2, 3, 1, 0xffffff) && row_is(r, 3, 3, 7, 0) && row_is(r, 2, 4, 6, 0xffffff) && row_is(r, 8, 4, 2, 0),
          "E's sizes: rows %08x %08x %08x %08x, %08x %08x", vram32(r, 2 * SURFACE_PITCH + 8),
          vram32(r, 2 * SURFACE_PITCH + 32), vram32(r, 3 * SURFACE_PITCH + 8), vram32(r, 3 * SURFACE_PITCH + 12),
          vram32(r, 4 * SURFACE_PITCH + 8), vram32(r, 4 * SURFACE_PITCH + 32));

    /* Windows 98: rows 1001 and 0110 of 4 bits, packed, at (2, 10), MISC24_0 still 8 from SIZE_IN_E */
    nv4_method(r, 1, 0x7f8, 0x00020004);
    nv4_method(r, 1, 0x7fc, 0x000a0002);
    nv4_method(r, 1, 0x800, 0x00000096);
    CHECK(row_is(r, 2, 10, 1, 0xffffff) && row_is(r, 3, 10, 2, 0) && row_is(r, 5, 10, 1, 0xffffff) && row_is(r, 2, 11, 1, 0) && row_is(r, 3, 11, 2, 0xffffff) && row_is(r, 5, 11, 1, 0),
          "SIZE_C: rows %08x %08x %08x %08x, %08x %08x %08x %08x", vram32(r, 10 * SURFACE_PITCH + 8),
          vram32(r, 10 * SURFACE_PITCH + 12), vram32(r, 10 * SURFACE_PITCH + 16), vram32(r, 10 * SURFACE_PITCH + 20),
          vram32(r, 11 * SURFACE_PITCH + 8), vram32(r, 11 * SURFACE_PITCH + 12), vram32(r, 11 * SURFACE_PITCH + 16),
          vram32(r, 11 * SURFACE_PITCH + 20));
    nv3_rig_destroy(r);
}

/* A blit's points come back with its channel: POINT_IN is vertex 0 and POINT_OUT vertex 1 (envytools' Blit,
   MthdVtxXy), which the resource manager saves. Before, the class kept them in a copy of its own. */
static void
test_2d_blit_points_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101805f, 0);
    uint32_t   saved[RM_2D_WORDS];

    put32(r, 0, 0x00112233);
    put32(r, 4, 0x00445566);
    put32(r, SURFACE_PITCH, 0x00778899);
    nv4_method(r, 1, 0x300, 0);          /* from (0, 0) */
    nv4_method(r, 1, 0x304, 0x00040008); /* to (8, 4) */
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x300, 0x00010000); /* the other channel's 1x1, (0, 1) to (16, 6) */
    nv4_method(r, 1, 0x304, 0x00060010);
    nv4_method(r, 1, 0x308, 0x00010001);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x308, 0x00010002);
    CHECK(vram32(r, 6 * SURFACE_PITCH + 64) == 0x00778899, "the other blit %08x", vram32(r, 6 * SURFACE_PITCH + 64));
    CHECK(vram32(r, 4 * SURFACE_PITCH + 32) == 0x00112233 && vram32(r, 4 * SURFACE_PITCH + 36) == 0x00445566,
          "copied %08x %08x", vram32(r, 4 * SURFACE_PITCH + 32), vram32(r, 4 * SURFACE_PITCH + 36));
    nv3_rig_destroy(r);
}

/* A stretched image from the CPU (76h) goes on with its channel's steps, clip and point: SIZE_IN as an image's, the
   steps in vertex 5, the clip in OCLIP and the point in vertex 4 (envytools' MthdIfcSize, MthdSifcDiff, MthdClipXy,
   MthdClipRect, MthdSifcXy). Before, the class kept them in a copy of its own. */
static void
test_2d_stretched_image_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018076, 0);
    uint32_t   saved[RM_2D_WORDS];

    nv4_method(r, 1, 0x300, 1);          /* R5G6B5 */
    nv4_method(r, 1, 0x304, 0x00020002); /* 2x2, each pixel two wide */
    nv4_method(r, 1, 0x308, 0x00200000);
    nv4_method(r, 1, 0x30c, 0x00100000);
    nv4_method(r, 1, 0x310, 0);
    nv4_method(r, 1, 0x314, 0x00400040);
    nv4_method(r, 1, 0x318, 0x02800280); /* x 40, y 40: past the other clip's maximum */
    nv4_method(r, 1, 0x400, 0x07e0f800);
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x304, 0x00010002); /* the other channel's 2x1 at (20, 24), clipped to (16, 16)-(24, 32) */
    nv4_method(r, 1, 0x308, 0x00100000);
    nv4_method(r, 1, 0x30c, 0x00100000);
    nv4_method(r, 1, 0x310, 0x00100010);
    nv4_method(r, 1, 0x314, 0x00100008);
    nv4_method(r, 1, 0x318, 0x01800140);
    nv4_method(r, 1, 0x400, 0x001f001f);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x404, 0xffff001f);
    const uint32_t row = 40 * SURFACE_PITCH + 40 * 2;
    CHECK(vram16_at(r, 24 * SURFACE_PITCH + 40) == 0x001f, "the other image %04x",
          vram16_at(r, 24 * SURFACE_PITCH + 40));
    CHECK(vram16_at(r, row) == 0xf800 && vram16_at(r, row + 6) == 0x07e0 && vram16_at(r, row + SURFACE_PITCH) == 0x001f && vram16_at(r, row + SURFACE_PITCH + 2) == 0x001f && vram16_at(r, row + SURFACE_PITCH + 4) == 0xffff && vram16_at(r, row + SURFACE_PITCH + 6) == 0xffff,
          "pixels %04x %04x / %04x %04x %04x %04x", vram16_at(r, row), vram16_at(r, row + 6),
          vram16_at(r, row + SURFACE_PITCH), vram16_at(r, row + SURFACE_PITCH + 2),
          vram16_at(r, row + SURFACE_PITCH + 4), vram16_at(r, row + SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
}

/* A scaled image from memory (77h) draws at POINT with its channel's other methods: the clip in OCLIP, the output
   point in vertex 0's X and 4's Y, its size in vertex 1, the steps in MISC32_0 and vertex 3's Y, the source's size in
   MISC24_0 and _1, its pitch, origin and filter in DMA_PITCH (in both halves) and SIFM_MODE and its offset in
   DMA_OFFSET_0 (envytools' pgraph_class_sifm.cc). Before, the class kept them in a copy of its own. */
static void
test_2d_scaled_image_across_switch(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018077, 0x0e00);
    uint32_t   saved[RM_2D_WORDS];

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
    nv4_method(r, 1, 0, H_DRAW);
    put32(r, 0x8000, 0x00ff0000); /* A's 2x2 source: red, green / blue, white */
    put32(r, 0x8004, 0x0000ff00);
    put32(r, 0x8008, 0x000000ff);
    put32(r, 0x800c, 0x00ffffff);
    for (unsigned i = 0; i < 8; i++)
        put32(r, 0x9000 + 4 * i, 0x000000ff);
    nv4_method(r, 1, 0x308, 0);
    nv4_method(r, 1, 0x30c, 0x00400040);
    nv4_method(r, 1, 0x310, 0x00010002); /* x 2, y 1 */
    nv4_method(r, 1, 0x314, 0x00020004); /* 4x2 */
    nv4_method(r, 1, 0x318, 0x00080000); /* each source pixel two wide */
    nv4_method(r, 1, 0x31c, 0x00100000);
    nv4_method(r, 1, 0x400, 0x00020002);
    nv4_method(r, 1, 0x404, 0x00020008); /* pitch 8, corner origin, point sampled */
    nv4_method(r, 1, 0x408, 0x8000);
    rm_2d_unload(r, saved);
    /* the other channel's: a 4x1 source at 9000h, 16 bytes a row, 4x1 at (20, 20), clipped to (16, 16)-(32, 32),
       centre origin, bilinear */
    nv4_method(r, 1, 0x308, 0x00100010);
    nv4_method(r, 1, 0x30c, 0x00100010);
    nv4_method(r, 1, 0x310, 0x00140014);
    nv4_method(r, 1, 0x314, 0x00010004);
    nv4_method(r, 1, 0x318, 0x00100000);
    nv4_method(r, 1, 0x31c, 0x00080000);
    nv4_method(r, 1, 0x400, 0x00010004);
    nv4_method(r, 1, 0x404, 0x01010010);
    nv4_method(r, 1, 0x408, 0x9000);
    nv4_method(r, 1, 0x40c, 0);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x40c, 0);
    CHECK(row_is(r, 20, 20, 4, 0x0000ff), "the other image %08x", vram32(r, 20 * SURFACE_PITCH + 80));
    CHECK(row_is(r, 2, 1, 2, 0xff0000) && row_is(r, 4, 1, 2, 0x00ff00) && row_is(r, 2, 2, 2, 0x0000ff) && row_is(r, 4, 2, 2, 0xffffff),
          "pixels %08x %08x %08x %08x / %08x %08x %08x %08x, CACHE1 PUT %03x GET %03x", vram32(r, SURFACE_PITCH + 8),
          vram32(r, SURFACE_PITCH + 12), vram32(r, SURFACE_PITCH + 16), vram32(r, SURFACE_PITCH + 20),
          vram32(r, 2 * SURFACE_PITCH + 8), vram32(r, 2 * SURFACE_PITCH + 12), vram32(r, 2 * SURFACE_PITCH + 16),
          vram32(r, 2 * SURFACE_PITCH + 20), rd(r, 0x3210), rd(r, 0x3270));
    const uint32_t dma_pitch = rd(r, rm_address(&rm_2d_ranges[4], 0));
    const uint32_t sifm_mode = rd(r, rm_address(&rm_2d_ranges[4], 8));
    CHECK(dma_pitch == 0x00080008 && sifm_mode == 0x00020000, "DMA_PITCH %08x, SIFM_MODE %08x", dma_pitch, sifm_mode);
    nv3_rig_destroy(r);
}

/* An indexed image (60h on the TNT, 64h from the TNT2 on) goes on with its channel's palette offset, in DMA_OFFSET_0,
   and index width, in DVD_FORMAT (envytools' MthdPaletteOffset, which also sets VALID1 bit 22, and MthdIndexFormat).
   Before, the class kept them in a copy of its own, so A's second row was read as B's 4-bit indices into B's
   palette. */
static void
test_2d_indexed_image_across_switch(void)
{
    nv3_rig_t     *r = nv4_2d_setup(4, tnt->board >= NV3_RIG_TNT2 ? 0x01018064 : 0x01018060, 0x0d00);
    uint32_t       saved[RM_2D_WORDS];
    const uint32_t palette[] = { 0x00ffffff, 0x00ff0000, 0x0000ff00, 0x000000ff };

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* the palette's DMA object: the VRAM one */
    nv4_method(r, 1, 0, H_DRAW);
    for (unsigned i = 0; i < 4; i++)
        put32(r, 0x8000 + 4 * i, palette[i]);
    for (unsigned i = 0; i < 16; i++)
        put32(r, 0x9000 + 4 * i, 0x00ffff00);
    nv4_method(r, 1, 0x3ec, 0); /* 8-bit indices */
    nv4_method(r, 1, 0x3f0, 0x8000);
    nv4_method(r, 1, 0x3f4, 0x00010000); /* 4x2 at (0, 1) */
    nv4_method(r, 1, 0x3f8, 0x00020004);
    nv4_method(r, 1, 0x3fc, 0x00020004);
    nv4_method(r, 1, 0x400, 0x03020100);
    CHECK(rd(r, 0x400508) & (1u << 22), "VALID1 %08x", rd(r, 0x400508));
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x3ec, 1); /* the other channel's: 4-bit indices into another palette, 8x1 at (0, 10) */
    nv4_method(r, 1, 0x3f0, 0x9000);
    nv4_method(r, 1, 0x3f4, 0x000a0000);
    nv4_method(r, 1, 0x3f8, 0x00010008);
    nv4_method(r, 1, 0x3fc, 0x00010008);
    nv4_method(r, 1, 0x400, 0x11111111);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x404, 0x00010203);
    CHECK(vram16_at(r, 10 * SURFACE_PITCH) == 0xffe0 && vram16_at(r, 10 * SURFACE_PITCH + 14) == 0xffe0,
          "the other image %04x .. %04x", vram16_at(r, 10 * SURFACE_PITCH), vram16_at(r, 10 * SURFACE_PITCH + 14));
    CHECK(vram16_at(r, 2 * SURFACE_PITCH) == 0x001f && vram16_at(r, 2 * SURFACE_PITCH + 2) == 0x07e0 && vram16_at(r, 2 * SURFACE_PITCH + 4) == 0xf800 && vram16_at(r, 2 * SURFACE_PITCH + 6) == 0xffff,
          "second row %04x %04x %04x %04x", vram16_at(r, 2 * SURFACE_PITCH), vram16_at(r, 2 * SURFACE_PITCH + 2),
          vram16_at(r, 2 * SURFACE_PITCH + 4), vram16_at(r, 2 * SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
}

/* Which vertices a triangle mesh (5Dh) has come back with its channel: each vertex sets VALID1 bits 4 + i and 12 + i,
   and a triangle's first vertex clears the others (envytools' MthdVtxXy). Before, the class kept them in a copy of its
   own, and A's mesh drew at its first new vertex with B's set. */
static void
test_2d_mesh_across_switch(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x0101805d, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);
    uint32_t       saved[RM_2D_WORDS];

    nv4_method(r, 1, 0x304, 0x11);
    nv4_method(r, 1, 0x310, 0x00020002); /* (2, 2), (8, 2), (2, 8) */
    nv4_method(r, 1, 0x314, 0x00020008);
    nv4_method(r, 1, 0x318, 0x00080002);
    nv4_method(r, 1, 0x304, 0x22);
    nv4_method(r, 1, 0x310, 0x000c000a); /* a new triangle from (10, 12) */
    rm_2d_unload(r, saved);
    nv4_method(r, 1, 0x304, 0x33); /* the other channel's (18, 22), (30, 22), (18, 30) */
    nv4_method(r, 1, 0x310, 0x00160012);
    nv4_method(r, 1, 0x314, 0x0016001e);
    nv4_method(r, 1, 0x318, 0x001e0012);
    rm_2d_load(r, saved);
    nv4_method(r, 1, 0x400, 0x000c001c); /* (28, 12): two vertices */
    CHECK(!vram[11 * SURFACE_PITCH + 12], "drawn at the second vertex: %02x", vram[11 * SURFACE_PITCH + 12]);
    nv4_method(r, 1, 0x404, 0x0012000e); /* (14, 18): (10, 12), (28, 12), (14, 18) */
    CHECK(vram[14 * SURFACE_PITCH + 16] == 0x22 && vram[24 * SURFACE_PITCH + 20] == 0x33 && vram[3 * SURFACE_PITCH + 3] == 0x11,
          "triangles %02x, %02x, %02x", vram[14 * SURFACE_PITCH + 16], vram[24 * SURFACE_PITCH + 20],
          vram[3 * SURFACE_PITCH + 3]);
    CHECK(!vram[11 * SURFACE_PITCH + 12], "past the mesh %02x", vram[11 * SURFACE_PITCH + 12]);
    nv3_rig_destroy(r);
}

/* An image's progress is in vertex 3: SIZE_IN loads it with the width and the height negated (envytools'
   MthdIfcSize), each pixel counts X down, and a row's end reloads X from MISC24_0 and counts Y up to 0; the height
   stays in vertex 7's Y. Before, the model kept the next pixel's column and row at vertex 6. */
static void
test_2d_image_progress_registers(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);

    nv4_method(r, 1, 0x304, 0x00040003);
    nv4_method(r, 1, 0x308, 0x00020003);
    nv4_method(r, 1, 0x30c, 0x00020003); /* 3x2 at (3, 4) */
    CHECK(rd(r, 0x40040c) == 3 && rd(r, 0x40048c) == (uint32_t) -2 && rd(r, 0x40049c) == 2 && rd(r, 0x400510) == 3,
          "SIZE_IN: vertex 3 (%d, %d), 7's Y %d, MISC24_0 %d", (int) rd(r, 0x40040c), (int) rd(r, 0x40048c),
          (int) rd(r, 0x40049c), (int) rd(r, 0x400510));
    nv4_method(r, 1, 0x400, 0x00111111);
    CHECK(rd(r, 0x40040c) == 2 && rd(r, 0x40048c) == (uint32_t) -2, "a pixel: vertex 3 (%d, %d)", (int) rd(r, 0x40040c),
          (int) rd(r, 0x40048c));
    nv4_method(r, 1, 0x404, 0x00222222);
    nv4_method(r, 1, 0x408, 0x00333333);
    CHECK(rd(r, 0x40040c) == 3 && rd(r, 0x40048c) == (uint32_t) -1, "a row: vertex 3 (%d, %d)", (int) rd(r, 0x40040c),
          (int) rd(r, 0x40048c));
    CHECK(!rd(r, 0x400418) && !rd(r, 0x400498), "vertex 6 (%d, %d)", (int) rd(r, 0x400418), (int) rd(r, 0x400498));
    CHECK((vram32(r, 4 * SURFACE_PITCH + 20) & 0xffffff) == 0x333333, "pixel %08x", vram32(r, 4 * SURFACE_PITCH + 20));
    nv3_rig_destroy(r);
}

/* The object clip (OCLIP, 400560h-40056Ch) that the GDI, the stretched and scaled images and the texture upload
   set: a corner moves the maximum to the minimum, and a size adds to the clip vertex, vertex 13 on the TNT and TNT2
   and 9 from the GeForce 256 on; either sets VALID1 bit 20 (envytools' nv04_pgraph_set_clip). Before, each class
   kept its clip in a copy of its own and only the GDI's was at OCLIP. */
static void
test_2d_object_clip_registers(void)
{
    nv3_rig_t     *r      = nv4_2d_setup(6, 0x01018076, 0);
    const uint32_t vertex = tnt->board >= NV3_RIG_GEFORCE256 ? 9 : 13;

    nv4_method(r, 1, 0x310, 0x00030002); /* (2, 3) */
    nv4_method(r, 1, 0x314, 0x00200010); /* 16x32 */
    CHECK(rd(r, 0x400560) == 2 && rd(r, 0x400564) == 3 && rd(r, 0x400568) == 0x12 && rd(r, 0x40056c) == 0x23,
          "OCLIP %x %x %x %x", rd(r, 0x400560), rd(r, 0x400564), rd(r, 0x400568), rd(r, 0x40056c));
    CHECK(rd(r, 0x400400 + 4 * vertex) == 0x12 && rd(r, 0x400480 + 4 * vertex) == 0x23 && (rd(r, 0x400508) & (1u << 20)),
          "clip vertex (%x, %x), VALID1 %08x", rd(r, 0x400400 + 4 * vertex), rd(r, 0x400480 + 4 * vertex),
          rd(r, 0x400508));
    nv3_rig_destroy(r);
}

static nv3_rig_t *nv4_3d_setup(uint32_t id);

/* Clears XY_B, XY_C, XY_D and the clip statuses (400500h-400504h, 400518h-400530h) and sets the user clip to (10, 20)
   to (100, 200) and the object clip to (0, 0) to (50, 50). */
static void
xy_clear(nv3_rig_t *r)
{
    static const uint32_t clips[] = { 10, 20, 100, 200 };

    wr(r, 0x400500, 0);
    wr(r, 0x400504, 0);
    for (uint32_t addr = 0x400518; addr <= 0x400530; addr += 4)
        wr(r, addr, 0);
    for (unsigned i = 0; i < 4; i++) {
        wr(r, 0x40053c + 4 * i, clips[i]);
        wr(r, 0x400560 + 4 * i, i < 2 ? 0 : 50);
    }
}

/* What a vertex method leaves in the XY logic (envytools' hwtest MthdVtxXy, MthdVtxX32, MthdVtxY32, MthdRect and
   pgraph_set_xy_d): each coordinate's clip status (1 below the minimum, 2 at it, 4 above the maximum, 8 at it) in its
   vertex's nibble of CLIPX_0 and CLIPY_0, against the object clip for the GDI; for the classes envytools calls new
   render classes the carry and out-of-16-bit-range bits in XY_D bits 3:0 and 7:4; a rectangle's or blit's size the
   signs of vertex 8 doubled in XY_D bits 29:28, the unclipped GDI rectangle vertex 2's (X less 20h); XY_B[0] bit 0
   and XY_C bit 8 clear and XY_B[1] bit 0 set. Before, each read back what was last written. */
static void
test_2d_xy_vertex_statuses(void)
{
    nv3_rig_t *r = nv4_2d_setup(1, 0x0101805c, 0x0e00);

    wr(r, 0x400500, 0xffffffff);
    wr(r, 0x400518, 0xffffffff);
    wr(r, 0x400520, 0xffffffff);
    CHECK(rd(r, 0x400500) == 0x300000ff && rd(r, 0x400518) == 0x00111031 && rd(r, 0x400520) == 0x7f7f1111,
          "masks: XY_D %08x, XY_B[0] %08x, XY_C %08x", rd(r, 0x400500), rd(r, 0x400518), rd(r, 0x400520));
    xy_clear(r);
    wr(r, 0x400518, 1);
    wr(r, 0x400520, 0x100);
    nv4_method(r, 1, 0x400, 0x00140005); /* (5, 20): below, at the minimum */
    nv4_method(r, 1, 0x404, 0x012c0064); /* (100, 300): at the maximum, above */
    CHECK(rd(r, 0x400524) == 0x81 && rd(r, 0x40052c) == 0x42 && rd(r, 0x400518) == 0 && rd(r, 0x40051c) == 1 && rd(r, 0x400520) == 0,
          "line: CLIPX_0 %x, CLIPY_0 %x, XY_B %x %x, XY_C %x", rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400518),
          rd(r, 0x40051c), rd(r, 0x400520));
    /* The line runs on to row 299, past the surface's limit from row 256: LIMIT_COLOR, which the RMs acknowledge. */
    wr(r, 0x400100, rd(r, 0x400100));
    wr(r, 0x400720, 1);
    nv4_method(r, 1, 0x480, 0x40005);    /* X out of range; its 18 bits, 5, below */
    nv4_method(r, 1, 0x484, 0xffff0000); /* Y out of range, below */
    CHECK(rd(r, 0x400524) == 0x81 && rd(r, 0x40052c) == 0x41 && rd(r, 0x400500) == 0x10 && rd(r, 0x400504) == 0x10 && rd(r, 0x400514) >> 28 == 1,
          "LINE32's first point: CLIPX_0 %x, CLIPY_0 %x, XY_D %x %x, XY_A %08x", rd(r, 0x400524), rd(r, 0x40052c),
          rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400514));
    nv4_method(r, 1, 0x488, 50);
    nv4_method(r, 1, 0x48c, 200);
    CHECK(rd(r, 0x400524) == 0x01 && rd(r, 0x40052c) == 0x81 && rd(r, 0x400500) == 0x10 && rd(r, 0x400504) == 0x10,
          "LINE32's second point: CLIPX_0 %x, CLIPY_0 %x, XY_D %x %x", rd(r, 0x400524), rd(r, 0x40052c),
          rd(r, 0x400500), rd(r, 0x400504));
    nv3_rig_destroy(r);

    /* 5Eh is no new render class: XY_D keeps its low byte */
    r = nv4_2d_setup(4, 0x0101805e, 0x0c00);
    xy_clear(r);
    wr(r, 0x400500, 0xff);
    wr(r, 0x400420, (uint32_t) -5);
    wr(r, 0x4004a0, 0x40000000);
    nv4_method(r, 1, 0x400, 0x00140005);
    wr(r, 0x40051c, 0);
    nv4_method(r, 1, 0x404, 0x00b4005f); /* 95x180: (100, 200) */
    CHECK(rd(r, 0x400524) == 0x81 && rd(r, 0x40052c) == 0x82 && rd(r, 0x400500) == 0x100000ff && rd(r, 0x400504) == 0x10000000 && rd(r, 0x40051c) == 1 && rd(r, 0x400514) >> 28 == 0 && (rd(r, 0x400508) & 0x303) == 0x303,
          "rectangle: CLIPX_0 %x, CLIPY_0 %x, XY_D %08x %08x, XY_B[1] %x, XY_A %08x, VALID %08x", rd(r, 0x400524),
          rd(r, 0x40052c), rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x40051c), rd(r, 0x400514), rd(r, 0x400508));
    wr(r, 0x400400, 0x7fffffff);
    nv4_method(r, 1, 0x404, 0x00000020); /* past 7FFFFFFFh: held there, its status from the sum wrapped, 1Fh */
    CHECK(rd(r, 0x400404) == 0x7fffffff && rd(r, 0x400524) == 0x01,
          "rectangle past 32 bits: vertex 1's X %08x, CLIPX_0 %x", rd(r, 0x400404), rd(r, 0x400524));
    nv3_rig_destroy(r);

    /* triangles take vertices 0 to 2 */
    r = nv4_2d_setup(1, 0x0101805d, 0x0e00);
    nv4_method(r, 1, 0x310, 0x00140005);
    nv4_method(r, 1, 0x314, 0x00140006);
    CHECK(rd(r, 0x400514) >> 28 == 2, "triangle's second point: XY_A %08x", rd(r, 0x400514));
    nv3_rig_destroy(r);

    /* the blit's points are vertices 0 and 1 by XY_A, and its size adds into vertices 2 and 3 */
    r = nv4_2d_setup(6, 0x0101805f, 0);
    xy_clear(r);
    wr(r, 0x400420, 3);
    nv4_method(r, 1, 0x300, 0x0002ffff); /* (-1, 2) */
    nv4_method(r, 1, 0x304, 0x0028001e); /* (30, 40) */
    CHECK(rd(r, 0x400514) >> 28 == 2, "blit's POINT_OUT: XY_A %08x", rd(r, 0x400514));
    nv4_method(r, 1, 0x308, 0x00050006); /* 6x5: a carry out of -1 + 6 */
    CHECK(rd(r, 0x400524) == 0x0101 && rd(r, 0x40052c) == 0x0101 && rd(r, 0x400500) == 0x20000004 && rd(r, 0x400504) == 0 && rd(r, 0x400514) >> 28 == 0 && (rd(r, 0x400508) & 0xf0f) == 0xf0f && (int) rd(r, 0x400408) == 5 && rd(r, 0x40040c) == 36,
          "blit: CLIPX_0 %x, CLIPY_0 %x, XY_D %08x %08x, XY_A %08x, VALID %08x, vertices 2 and 3's X %d %d",
          rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400514), rd(r, 0x400508),
          (int) rd(r, 0x400408), (int) rd(r, 0x40040c));
    nv3_rig_destroy(r);

    /* the unclipped GDI rectangle: X in the high half, the object clip */
    r = nv4_2d_setup(6, 0x0101804a, 0x0e01);
    xy_clear(r);
    wr(r, 0x400408, 0x20);
    wr(r, 0x400488, (uint32_t) -1);
    nv4_method(r, 1, 0x400, 0x0005012c); /* (5, 300) */
    nv4_method(r, 1, 0x404, 0x002d000a); /* 45x10: (50, 310) */
    CHECK(rd(r, 0x400524) == 0x80 && rd(r, 0x40052c) == 0x44 && rd(r, 0x400500) == 0 && rd(r, 0x400504) == 0x10000000 && rd(r, 0x400408) == 0x20 && (rd(r, 0x400508) & 0x80303) == 0x80303,
          "GDI A: CLIPX_0 %x, CLIPY_0 %x, XY_D %08x %08x, vertex 2's X %x, VALID %08x", rd(r, 0x400524),
          rd(r, 0x40052c), rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400408), rd(r, 0x400508));
    nv3_rig_destroy(r);
}

/* What a size or a point of an image leaves (envytools' MthdIfcSize, MthdSifcDiff, MthdSifcXy): the signs of the
   sizes in XY_D bits 29:28 (SIZE_OUT's from vertex 5, SIZE_IN's width from vertex 3 and height from vertex 7), XY_A
   bit 20 when either sign is zero, XY_C bit 12 for a bitmap narrower than 20h, but under XY_A bit 24 of the GeForce;
   the vertex id, XY_B[0] bit 0 and XY_C bit 8 cleared and XY_B[1] bit 0 set, the stretched image's clear. Its point's
   clip status is its 12.4 integer part's. Before, a size left the XY logic as it was. */
static void
test_2d_xy_image_sizes(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);

    xy_clear(r);
    wr(r, 0x400518, 1);
    wr(r, 0x400520, 0x100);
    wr(r, 0x400514, 0x10000000);
    nv4_method(r, 1, 0x30c, 0x00020003);
    CHECK(rd(r, 0x400500) == 0x20000000 && rd(r, 0x400504) == 0x20000000 && rd(r, 0x400514) == 0 && rd(r, 0x400518) == 0 && rd(r, 0x40051c) == 1 && rd(r, 0x400520) == 0,
          "SIZE_IN: XY_D %08x %08x, XY_A %08x, XY_B %x %x, XY_C %x", rd(r, 0x400500), rd(r, 0x400504),
          rd(r, 0x400514), rd(r, 0x400518), rd(r, 0x40051c), rd(r, 0x400520));
    nv4_method(r, 1, 0x308, 0x00000004);
    CHECK(rd(r, 0x400500) == 0x20000000 && rd(r, 0x400504) == 0, "SIZE_OUT 4x0: XY_D %08x %08x", rd(r, 0x400500),
          rd(r, 0x400504));
    nv4_method(r, 1, 0x30c, 0x00000003);
    CHECK(rd(r, 0x400514) == 0x00100000, "SIZE_IN 3x0: XY_A %08x", rd(r, 0x400514));
    nv4_method(r, 1, 0x304, 0x00320000); /* (0, 50): left of the user clip, inside it vertically */
    CHECK(rd(r, 0x400524) == 0x1 && rd(r, 0x40052c) == 0 && rd(r, 0x400514) >> 28 == 1 && (rd(r, 0x400508) & 0x1010) == 0x1010,
          "POINT: CLIPX_0 %x, CLIPY_0 %x, XY_A %08x, VALID %08x", rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400514),
          rd(r, 0x400508));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x0101804a, 0x0e01);
    wr(r, 0x400520, 0);
    wr(r, 0x400514, 0);
    nv4_method(r, 1, 0x7f8, 0x00080010);
    CHECK(rd(r, 0x400520) == 0x1000, "GDI C 16x8: XY_C %x", rd(r, 0x400520));
    nv4_method(r, 1, 0x7f8, 0x00080040);
    CHECK(rd(r, 0x400520) == 0, "GDI C 64x8: XY_C %x", rd(r, 0x400520));
    if (tnt->board >= NV3_RIG_GEFORCE256) {
        wr(r, 0x400514, 0x01000000);
        nv4_method(r, 1, 0x7f8, 0x00080010);
        CHECK(rd(r, 0x400520) == 0, "GDI C 16x8 under XY_A bit 24: XY_C %x", rd(r, 0x400520));
    }
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018076, 0);
    xy_clear(r);
    wr(r, 0x400500, 0x11);
    wr(r, 0x40051c, 1);
    wr(r, 0x400520, 0x1000);
    nv4_method(r, 1, 0x304, 0x00020003);
    CHECK(rd(r, 0x40051c) == 0 && rd(r, 0x400520) == 0x1000, "SIFC SIZE_IN: XY_B[1] %x, XY_C %x", rd(r, 0x40051c),
          rd(r, 0x400520));
    wr(r, 0x400514, 0x10000000);
    wr(r, 0x400518, 1);
    wr(r, 0x40051c, 1);
    nv4_method(r, 1, 0x308, 0x00100000);
    CHECK(rd(r, 0x400514) == 0 && rd(r, 0x400518) == 0 && rd(r, 0x40051c) == 0, "DX_DU: XY_A %08x, XY_B %x %x",
          rd(r, 0x400514), rd(r, 0x400518), rd(r, 0x40051c));
    wr(r, 0x400514, 0x10000000);
    wr(r, 0x400520, 0x100);
    nv4_method(r, 1, 0x318, 0x03200000); /* (0.0, 50.0) */
    CHECK(rd(r, 0x400524) == 0x2 && rd(r, 0x40052c) == 0x8 && rd(r, 0x400500) == 0x20000000 && rd(r, 0x400504) == 0x10000000 && rd(r, 0x400514) == 0 && rd(r, 0x400520) == 0,
          "POINT12D4: CLIPX_0 %x, CLIPY_0 %x, XY_D %08x %08x, XY_A %08x, XY_C %x", rd(r, 0x400524), rd(r, 0x40052c),
          rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400514), rd(r, 0x400520));
    nv3_rig_destroy(r);
}

/* What a clip method leaves (envytools' nv04_pgraph_set_clip, MthdClipHv, MthdClipSize, MthdSifmXy and
   MthdSifmRect): the coordinate's clip status against the clip as it was, a point's in vertex 0's nibble and a far
   point's or size's in vertex 1's; a size's carry and, for the stretched image, its overflow in XY_D for the new
   render classes, the others' out-of-range bit; XY_B bits 12, 16 and 20 of that clip cleared, a size's or far point's
   bits 4, 5, 8 and 9 too, a point's or far point's XY_B[0] bit 0 and XY_C bit 8, a point setting XY_B[1] bit 0 but
   for the stretched image. Before, the clip methods left all of them as they were. */
static void
test_2d_xy_clip_statuses(void)
{
    const int      geforce = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t vertex  = 0x400400 + 4 * (geforce ? 9 : 13);
    nv3_rig_t     *r       = nv4_2d_setup(6, 0x19, 0);

    xy_clear(r);
    wr(r, 0x400518, 0x00111031);
    wr(r, 0x400520, 0x100);
    nv4_method(r, 1, 0x300, 0x0014ffff); /* (-1, 20) */
    CHECK(rd(r, 0x400524) == 0x1 && rd(r, 0x40052c) == 0x2 && rd(r, 0x400518) == 0x30 && rd(r, 0x40051c) == 1 && rd(r, 0x400520) == 0,
          "clip point: CLIPX_0 %x, CLIPY_0 %x, XY_B %x %x, XY_C %x", rd(r, 0x400524), rd(r, 0x40052c),
          rd(r, 0x400518), rd(r, 0x40051c), rd(r, 0x400520));
    wr(r, 0x400518, 0x00111031);
    nv4_method(r, 1, 0x304, 0x00100010); /* 16x16: (15, 36), against (100, 200) to (-1, 20) */
    CHECK(rd(r, 0x400524) == 0x51 && rd(r, 0x40052c) == 0x52 && rd(r, 0x400518) == 1 && rd(r, 0x400500) == 0,
          "clip size: CLIPX_0 %x, CLIPY_0 %x, XY_B[0] %x, XY_D %x", rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400518),
          rd(r, 0x400500));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018076, 0);
    xy_clear(r);
    wr(r, 0x400500, 0xff);
    wr(r, 0x40051c, 1);
    nv4_method(r, 1, 0x310, 0xffffffff); /* (-1, -1) */
    CHECK(rd(r, 0x400524) == 0x1 && rd(r, 0x40052c) == 0x1 && rd(r, 0x400500) == 0xee && rd(r, 0x40051c) == 0,
          "SIFC clip point: CLIPX_0 %x, CLIPY_0 %x, XY_D %x, XY_B[1] %x", rd(r, 0x400524), rd(r, 0x40052c),
          rd(r, 0x400500), rd(r, 0x40051c));
    nv4_method(r, 1, 0x314, 0x00100010); /* (15, 15): carries */
    CHECK(rd(r, 0x400524) == 0x51 && rd(r, 0x40052c) == 0x51 && rd(r, 0x400500) == 0xce && rd(r, 0x400504) == 0x02,
          "SIFC clip size: CLIPX_0 %x, CLIPY_0 %x, XY_D %x %x", rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400500),
          rd(r, 0x400504));
    wr(r, vertex, 0x10000);
    nv4_method(r, 1, 0x314, 0x00000010); /* X 10010h: no overflow */
    wr(r, vertex, 0x7ffffff0);
    CHECK(!(rd(r, 0x400500) & 0x20), "SIFC clip size past 16 bits: XY_D %x", rd(r, 0x400500));
    nv4_method(r, 1, 0x314, 0x00000020); /* X past 7FFFFFFFh: held there, an overflow */
    CHECK((rd(r, 0x400500) & 0x20) && rd(r, vertex) == 0x7fffffff, "SIFC clip size overflowing: XY_D %x, vertex %x",
          rd(r, 0x400500), rd(r, vertex));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018077, 0x1200);
    xy_clear(r);
    wr(r, vertex, 0x10000);
    nv4_method(r, 1, 0x30c, 0x00000010);
    CHECK(rd(r, 0x400500) & 0x20, "SIFM clip size past 16 bits: XY_D %x", rd(r, 0x400500));
    wr(r, 0x400500, 0);
    wr(r, 0x400524, 0);
    wr(r, 0x40052c, 0);
    wr(r, 0x400560, 0);
    wr(r, 0x400564, 0);
    wr(r, 0x400568, 50);
    wr(r, 0x40056c, 50);
    nv4_method(r, 1, 0x310, 0xfffdffff); /* (-1, -3) */
    nv4_method(r, 1, 0x314, 0x00140010); /* 16x20: X 15, a carry */
    CHECK(rd(r, 0x400524) == 0x01 && rd(r, 0x40052c) == 0x01 && rd(r, 0x400500) == 0x20000002 && rd(r, 0x400504) == 0x20000000 && rd(r, 0x400514) >> 28 == 0 && (int) rd(r, 0x400404) == 15 && rd(r, 0x400484) == 20,
          "SIFM OUT_POINT and OUT_SIZE: CLIPX_0 %x, CLIPY_0 %x, XY_D %08x %08x, XY_A %08x, vertex 1 (%d, %d)",
          rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400514),
          (int) rd(r, 0x400404), (int) rd(r, 0x400484));
    nv3_rig_destroy(r);

    r = nv4_3d_setup(0x54);
    xy_clear(r);
    wr(r, 0x400518, 0x00111031);
    nv4_method(r, 2, 0x304, 0x000a0064); /* CLIP_SIZE 100x10 */
    CHECK(rd(r, 0x400524) == 0x80 && rd(r, 0x40052c) == 0x10 && rd(r, 0x400518) == 0x1,
          "3D CLIP_SIZE: CLIPX_0 %x, CLIPY_0 %x, XY_B[0] %x", rd(r, 0x400524), rd(r, 0x40052c), rd(r, 0x400518));
    if (tnt->board != NV3_RIG_TNT) {
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 25));
        xy_clear(r);
        wr(r, 0x400518, 0x00111031);
        wr(r, 0x400524, 0xf0);
        wr(r, 0x40052c, 0xf0);
        nv4_method(r, 2, 0x2f8, 0x0028001e); /* 30 to 70 */
        CHECK(rd(r, 0x400524) == (geforce ? 0xf0u : 0x50u) && rd(r, 0x40052c) == (geforce ? 0xf0u : 0x00u) && rd(r, 0x400518) == 0x20 && rd(r, 0x40051c) == 1,
              "CLIP_HORIZONTAL: CLIPX_0 %x, CLIPY_0 %x, XY_B %x %x", rd(r, 0x400524), rd(r, 0x40052c),
              rd(r, 0x400518), rd(r, 0x40051c));
        nv4_method(r, 2, 0x2fc, 0x0010012c); /* 300 to 316 */
        CHECK((rd(r, 0x40052c) & 0xf) == 4, "CLIP_VERTICAL: CLIPY_0 %x", rd(r, 0x40052c));
    }
    nv3_rig_destroy(r);
}

/* A data word clears XY_C bit 4 before it draws (envytools' MthdIfcData, MthdIifcData and MthdBitmapData): a
   bitmap's only while XY_C bit 12 is clear, the stretched image's never. Before, the bit stayed. */
static void
test_2d_xy_data_words(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018061, 0x0e00);

    wr(r, 0x400520, 0x1010);
    nv4_method(r, 1, 0x400, 0x00111111);
    CHECK(rd(r, 0x400520) == 0x1000, "IFC: XY_C %x", rd(r, 0x400520));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018076, 0);
    wr(r, 0x400520, 0x10);
    nv4_method(r, 1, 0x400, 0x00111111);
    CHECK(rd(r, 0x400520) == 0x10, "SIFC: XY_C %x", rd(r, 0x400520));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x0101804a, 0x0e01);
    wr(r, 0x400520, 0x1010);
    nv4_method(r, 1, 0x800, 0x80000000);
    CHECK(rd(r, 0x400520) == 0x1010, "GDI C under XY_C bit 12: XY_C %x", rd(r, 0x400520));
    wr(r, 0x400520, 0x10);
    nv4_method(r, 1, 0x804, 0x80000000);
    CHECK(rd(r, 0x400520) == 0, "GDI C: XY_C %x", rd(r, 0x400520));
    nv3_rig_destroy(r);
}

/* Sets the volatile state to values a volatile reset changes, and three words it keeps. */
static void
volatile_fill(nv3_rig_t *r)
{
    static const uint32_t clips[] = { 5, 6, 70, 80 };

    wr(r, 0x400514, 0x10000000);
    wr(r, 0x400518, 0x00111031);
    wr(r, 0x40051c, 0x00111031);
    wr(r, 0x400520, 0x7f7f1111);
    wr(r, 0x400500, 0x300000ff);
    wr(r, 0x400504, 0x300000ff);
    for (uint32_t addr = 0x400524; addr <= 0x400530; addr += 4)
        wr(r, addr, 0);
    for (unsigned i = 0; i < 4; i++)
        wr(r, 0x400560 + 4 * i, clips[i]);
    wr(r, 0x40050c, 0x12345678);
    wr(r, 0x400508, 0xffffffff);
    wr(r, 0x400578, 0xffffffff);
    wr(r, 0x400400, 0x1234);
    wr(r, 0x40057c, 0xabcd);
    wr(r, 0x400510, 0x55);
}

/* Whether the state volatile_fill set was reset: each word as a volatile reset leaves it, else as filled. */
static void
volatile_check(nv3_rig_t *r, int reset, const char *when)
{
    const int      celsius = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t valid   = reset ? (celsius ? 0x50000000 : 0xf0000000) : 0xf07fffff;
    const uint32_t valid2  = celsius ? (reset ? 0xc0000000 : 0xdfffffff) : (reset ? 0 : 0x1fffffff);
    const int      clip    = reset && celsius;
    int            clips   = 1;

    for (uint32_t addr = 0x400524; addr <= 0x400530; addr += 4)
        clips &= rd(r, addr) == (reset ? 0x55555555 : 0);
    CHECK(rd(r, 0x400514) == (reset ? 0 : 0x10000000) && rd(r, 0x400518) == (reset ? 0 : 0x00111031) && rd(r, 0x40051c) == (reset ? 1 : 0x00111031) && rd(r, 0x400520) == (reset ? 0x7f7f1100 : 0x7f7f1111) && rd(r, 0x400500) == (reset ? 0 : 0x300000ff) && rd(r, 0x400504) == (reset ? 0 : 0x300000ff) && clips,
          "%s: XY_A %08x, XY_B %08x %08x, XY_C %08x, XY_D %08x %08x, CLIPX_0 %08x", when, rd(r, 0x400514),
          rd(r, 0x400518), rd(r, 0x40051c), rd(r, 0x400520), rd(r, 0x400500), rd(r, 0x400504), rd(r, 0x400524));
    CHECK(rd(r, 0x40050c) == (reset ? 0 : 0x12345678) && rd(r, 0x400508) == valid && rd(r, 0x400578) == valid2,
          "%s: MISC32_0 %08x, VALID %08x (want %08x), VALID2 %08x (want %08x)", when, rd(r, 0x40050c),
          rd(r, 0x400508), valid, rd(r, 0x400578), valid2);
    CHECK(rd(r, 0x400560) == (clip ? 0 : 5) && rd(r, 0x400564) == (clip ? 0 : 6) && rd(r, 0x400568) == (clip ? 0xffff : 70) && rd(r, 0x40056c) == (clip ? 0xffff : 80),
          "%s: object clip %x %x %x %x", when, rd(r, 0x400560), rd(r, 0x400564), rd(r, 0x400568), rd(r, 0x40056c));
    CHECK(rd(r, 0x400400) == 0x1234 && rd(r, 0x40057c) == 0xabcd && rd(r, 0x400510) == 0x55 && (rd(r, 0x400084) & 1) == (uint32_t) reset,
          "%s: vertex 0's X %x, MISC32_1 %x, MISC24_0 %x, DEBUG_1 %08x", when, rd(r, 0x400400), rd(r, 0x40057c),
          rd(r, 0x400510), rd(r, 0x400084));
}

/* The volatile reset (envytools' hwtest pgraph_volatile_reset): with DEBUG_2 bit 28 on the TNT and TNT2, DEBUG_3 bit
   19 on the NV10 family, a method of another subchannel or method 0 clears XY_A, XY_B[0], MISC32_0, XY_D and XY_C bits
   4 and 0, keeps XY_B[1] bit 0, VALID bits 31:28 (30 and 28 on the NV10 family) and VALID2 bits 31:30, writes
   55555555h to the clip statuses and on the NV10 family opens the object clip to 0-FFFFh; DEBUG_1 bit 0 says whether
   the last switch did it (nv04_pgraph_mthd). A CTX_SWITCH_A write with bit 31 does it too, clears NOTIFY bit 16 and
   stores no bit 31 (CtxSwitchARegister). NVIDIA's resource managers set the enable bit (DEBUG_2 11D5F071h on the TNT,
   DEBUG_3 F5DE0830h on the NV10 family). Before, the state outlived every switch. */
static void
test_2d_volatile_reset(void)
{
    const int      celsius = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t ctx_a   = celsius ? 0x40014c : 0x400160;
    const uint32_t notify  = celsius ? 0x400718 : 0x400714;
    nv3_rig_t     *r       = nv4_2d_setup(4, 0x0101805e, 0x0c00);
    const uint32_t debug_3 = rd(r, 0x40008c);

    if (celsius)
        wr(r, 0x40008c, debug_3 | 1u << 19);
    else
        wr(r, 0x400088, 1u << 28);
    volatile_fill(r);
    nv4_method(r, 0, 0x100, 0);
    volatile_check(r, 1, "another subchannel");
    volatile_fill(r);
    nv4_method(r, 0, 0x100, 0);
    CHECK(rd(r, 0x400514) == 0x10000000 && (rd(r, 0x400084) & 1),
          "the same subchannel: XY_A %08x, DEBUG_1 %08x", rd(r, 0x400514), rd(r, 0x400084));
    nv4_method(r, 0, 0, H_SURFACE);
    volatile_check(r, 1, "method 0");

    if (celsius)
        wr(r, 0x40008c, debug_3);
    else
        wr(r, 0x400088, 0);
    volatile_fill(r);
    nv4_method(r, 1, 0x100, 0);
    volatile_check(r, 0, "a switch with the reset off");

    if (celsius)
        wr(r, 0x40008c, debug_3 | 1u << 19);
    else
        wr(r, 0x400088, 1u << 28);
    wr(r, 0x400720, 0);
    volatile_fill(r);
    wr(r, ctx_a, rd(r, ctx_a));
    volatile_check(r, 0, "CTX_SWITCH_A without bit 31");
    wr(r, notify, 0x10000);
    wr(r, ctx_a, rd(r, ctx_a) | 0x80000000);
    volatile_check(r, 1, "CTX_SWITCH_A with bit 31");
    CHECK(!(rd(r, notify) & 0x10000) && !(rd(r, ctx_a) & 0x80000000), "CTX_SWITCH_A bit 31: NOTIFY %08x, word A %08x",
          rd(r, notify), rd(r, ctx_a));
    nv3_rig_destroy(r);
}

/* A bitmap's data word reaches MISC32_0 (40050Ch) as envytools' pgraph_expand_mono gives it (MthdBitmapData): under
   the object's bitmap format 1 (CGA6, word 1 bits 1:0) each byte's bits reversed, under 2 (LE) as sent; 4Bh's
   words too. Before, MISC32_0 took the word as sent. */
static void
test_2d_bitmap_data_word(void)
{
    static const struct {
        uint32_t cls, format, method, expected;
    } cases[] = {
        { 0x0101804a, 0x0e01, 0x800, 0x010380c0 },
        { 0x0101804a, 0x0e02, 0x800, 0x80c00103 },
        { 0x0101804a, 0x0e01, 0xc00, 0x010380c0 },
        { 0x0101804b, 0x0e01, 0xc00, 0x010380c0 },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv3_rig_t *r = nv4_2d_setup(6, cases[i].cls, cases[i].format);
        nv4_method(r, 1, cases[i].method, 0x80c00103);
        CHECK(rd(r, 0x40050c) == cases[i].expected, "class %02x format %u at %03x: MISC32_0 %08x",
              cases[i].cls & 0xff, cases[i].format & 3, cases[i].method, rd(r, 0x40050c));
        nv3_rig_destroy(r);
    }
}

/* The solid-shape forms envytools' hwtest gives classes 5Ch and 5Dh (pgraph_class_solid.cc) beside the 16-bit ones:
   5Ch's CPOLYLINE (600h + 8i the color, 604h + 8i the point it draws to); 5Dh's TRIANGLE32 (320h-334h, X then Y of three
   vertices, 334h draws), its 32-bit mesh (480h + 8i X, 484h + 8i Y, which draws), CTRIANGLE (500h + 10h·i the color,
   then three points) and the colored mesh (580h + 8i the color, 584h + 8i the point). A mesh vertex replaces the
   oldest of the three. Before, each of them stayed in CACHE1 and the channel stopped. */
static void
test_2d_solid_shape_forms(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x0101805c, 0x0e00);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_method(r, 1, 0x304, 0x000000ab);
    nv4_method(r, 1, 0x400, 0x00010001);
    nv4_method(r, 1, 0x404, 0x00010005);
    nv4_method(r, 1, 0x600, 0x000000cd);
    nv4_method(r, 1, 0x604, 0x00050005);
    nv4_method(r, 1, 0x608, 0x000000ef);
    nv4_method(r, 1, 0x60c, 0x00050009);
    CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270), "CPOLYLINE: INTR %08x PUT %03x GET %03x",
          rd(r, 0x400100), rd(r, 0x3210), rd(r, 0x3270));
    CHECK(vram[1 * SURFACE_PITCH + 2] == 0xab && vram[2 * SURFACE_PITCH + 5] == 0xcd && vram[4 * SURFACE_PITCH + 5] == 0xcd && vram[5 * SURFACE_PITCH + 6] == 0xef && vram[5 * SURFACE_PITCH + 8] == 0xef,
          "CPOLYLINE %02x, %02x .. %02x, %02x .. %02x", vram[1 * SURFACE_PITCH + 2], vram[2 * SURFACE_PITCH + 5],
          vram[4 * SURFACE_PITCH + 5], vram[5 * SURFACE_PITCH + 6], vram[5 * SURFACE_PITCH + 8]);
    nv3_rig_destroy(r);

    r    = nv4_2d_setup(1, 0x0101805d, 0x0e00);
    vram = nv3_rig_vram(r);
    /* (20, -65526) to (30, 30) and (20, 30): rows 0 to 29 from x = 20; at 16 bits the first vertex is (20, 10). */
    nv4_method(r, 1, 0x304, 0x00000011);
    nv4_method(r, 1, 0x320, 20);
    nv4_method(r, 1, 0x324, (uint32_t) -65526);
    nv4_method(r, 1, 0x328, 30);
    nv4_method(r, 1, 0x32c, 30);
    nv4_method(r, 1, 0x330, 20);
    nv4_method(r, 1, 0x334, 30);
    /* The mesh's (25, 40) replaces the first vertex: (30, 30), (20, 30), (25, 40). */
    nv4_method(r, 1, 0x304, 0x00000022);
    nv4_method(r, 1, 0x480, 25);
    nv4_method(r, 1, 0x484, 40);
    nv4_method(r, 1, 0x500, 0x00000033);
    nv4_method(r, 1, 0x504, 0x00000028);
    nv4_method(r, 1, 0x508, 0x00000032);
    nv4_method(r, 1, 0x50c, 0x000a0028);
    nv4_method(r, 1, 0x510, 0x00000044);
    nv4_method(r, 1, 0x514, 0x0000003c);
    nv4_method(r, 1, 0x518, 0x00000046);
    nv4_method(r, 1, 0x51c, 0x000a003c);
    /* (70, 10) replaces (60, 0): the square's lower right half. */
    nv4_method(r, 1, 0x580, 0x00000055);
    nv4_method(r, 1, 0x584, 0x000a0046);
    CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270), "5Dh: INTR %08x PUT %03x GET %03x", rd(r, 0x400100),
          rd(r, 0x3210), rd(r, 0x3270));
    CHECK(vram[2 * SURFACE_PITCH + 25] == 0x11 && vram[28 * SURFACE_PITCH + 21] == 0x11,
          "TRIANGLE32 %02x %02x", vram[2 * SURFACE_PITCH + 25], vram[28 * SURFACE_PITCH + 21]);
    CHECK(vram[32 * SURFACE_PITCH + 25] == 0x22 && !vram[38 * SURFACE_PITCH + 21], "TRIMESH32 %02x %02x",
          vram[32 * SURFACE_PITCH + 25], vram[38 * SURFACE_PITCH + 21]);
    CHECK(vram[2 * SURFACE_PITCH + 42] == 0x33 && vram[2 * SURFACE_PITCH + 62] == 0x44, "CTRIANGLE %02x %02x",
          vram[2 * SURFACE_PITCH + 42], vram[2 * SURFACE_PITCH + 62]);
    CHECK(vram[8 * SURFACE_PITCH + 68] == 0x55 && vram[8 * SURFACE_PITCH + 60] == 0x44, "CTRIMESH %02x %02x",
          vram[8 * SURFACE_PITCH + 68], vram[8 * SURFACE_PITCH + 60]);
    nv3_rig_destroy(r);
}

/* xf86-video-nv 2.1.17's NV4 setup binds no DMA object to its class 42 surfaces (no 184h or 188h): it writes
   CTX_VALID (400710h) = FFFFFFFFh and relies on the surfaces' reset state. NVIDIA's nv4ref.h resets BBASE to 0 and
   BLIMIT's TYPE to NULL, no limit. Its first draw is a 1024x768 GDI clear at 32 bpp, 4096 bytes a row. */
static void
test_2d_unbound_surfaces(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(rd(r, 0x400684) & 0x80000000u, "BLIMIT0 at reset %08x: TYPE_NULL", rd(r, 0x400684));
    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x2210, 0x03020100);
    wr(r, 0x2504, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH1, 0);
    wr(r, NV4_PFIFO_CACHE1_PUSH0, 1);
    wr(r, 0x3250, 1);
    wr(r, NV4_PFIFO_CACHES, 1);
    wr(r, 0x400170, 0x10010100);
    wr(r, 0x400710, 0xffffffff);
    wr(r, 0x400720, 1);
    nv4_ramht(r, 0x80000010, 0x12010);
    wr(r, NV4_PRAMIN + 0x12010, 0x01008042);
    wr(r, NV4_PRAMIN + 0x12018, 0x12001200);
    nv4_ramht(r, 0x80000016, 0x12070);
    wr(r, NV4_PRAMIN + 0x12070, object_word(0x0101804a));
    wr(r, NV4_PRAMIN + 0x12074, 0x00000e02);
    nv4_method(r, 0, 0, 0x80000010);
    nv4_method(r, 0, 0x300, 6);
    nv4_method(r, 0, 0x304, 0x10001000);
    nv4_method(r, 0, 0x308, 0);
    nv4_method(r, 0, 0x30c, 0);
    nv4_method(r, 6, 0, 0x80000016);
    nv4_method(r, 6, 0x3fc, 0x00123456);
    nv4_method(r, 6, 0x400, 0);
    nv4_method(r, 6, 0x404, 0x04000300);
    CHECK(vram32(r, 0) == 0x00123456 && vram32(r, 767 * 4096 + 1023 * 4) == 0x00123456, "cleared %08x .. %08x",
          vram32(r, 0), vram32(r, 767 * 4096 + 1023 * 4));
    nv3_rig_destroy(r);
}

/* PBUS mirrors PCI configuration space at 1800h: XP's in-box resource manager reads the AGP capability at 1844h and
   AGP_STATUS at 1848h through it and writes AGP_COMMAND at 184Ch; reading 0 there, it ran the board without AGP. */
static void
test_card_pbus_agp_mirror(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(rd(r, 0x1844) == tnt->agp_capability, "AGP capability through PBUS %08x", rd(r, 0x1844));
    CHECK(rd(r, 0x1848) == tnt->agp_status, "AGP_STATUS through PBUS %08x", rd(r, 0x1848));
    wr(r, 0x184c, 0x1f000302);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x1f000302, "AGP_COMMAND written through PBUS %08x",
          nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);
}

/* PCI power state D3 through PMCSR (64h, mirrored at 1864h) leaves BAR0 decoding; BAR1 and the VGA memory stay off
   until D0. 29.57's mcPowerEnterL1/L2/L3 end with D3 at 1864h, and mcPowerResume runs through BAR0 and writes D0
   there last (45.23 alike). With BAR0 off, XP 29.57 on the TNT never came back from standby (nvdisp's gsys-pwr). */
static void
test_card_power_state(void)
{
    for (unsigned way = 0; way < 2; way++) {
        nv3_rig_t *r = tnt_rig();

        nv3_rig_config_write(r, 0x13, 0xe0, 1); /* BAR0 at E0000000h */
        nv3_rig_config_write(r, 0x17, 0xd0, 1); /* BAR1 at D0000000h */
        nv3_rig_config_write(r, 0x04, 0x03, 1); /* memory and I/O */
        CHECK(nv3_rig_decodes(r, 0) && nv3_rig_decodes(r, 1) && nv3_rig_decodes(r, 2), "D0: BAR0 %d BAR1 %d VGA %d",
              nv3_rig_decodes(r, 0), nv3_rig_decodes(r, 1), nv3_rig_decodes(r, 2));
        if (way)
            wr(r, 0x1864, 3);
        else
            nv3_rig_config_write(r, 0x64, 3, 1);
        CHECK((nv3_rig_config_read(r, 0x64, 1) & 3) == 3 && nv3_rig_decodes(r, 0) && !nv3_rig_decodes(r, 1) && !nv3_rig_decodes(r, 2),
              "D3 through %s: PMCSR %02x, BAR0 %d BAR1 %d VGA %d", way ? "1864h" : "64h",
              nv3_rig_config_read(r, 0x64, 1), nv3_rig_decodes(r, 0), nv3_rig_decodes(r, 1), nv3_rig_decodes(r, 2));
        wr(r, 0x1864, 0);
        CHECK((nv3_rig_config_read(r, 0x64, 1) & 3) == 0 && nv3_rig_decodes(r, 0) && nv3_rig_decodes(r, 1) && nv3_rig_decodes(r, 2),
              "D0 through 1864h: PMCSR %02x, BAR0 %d BAR1 %d VGA %d", nv3_rig_config_read(r, 0x64, 1),
              nv3_rig_decodes(r, 0), nv3_rig_decodes(r, 1), nv3_rig_decodes(r, 2));
        nv3_rig_destroy(r);
    }
}

/* Registers NVIDIA's drivers write and read back whose effect the model leaves out keep what is written, under the
   fields the sources give (the chip references' register tables; envytools rnndb pbus.xml for ROM_TIMINGS; nouveau
   nvreg.h for TESTPOINT_DATA): the TV block (29.57 initDac sets 680714h bits 31:30), TESTPOINT_DATA; on the NV10
   family the overlay FIFO words 8088h/808Ch (29.57 nvHalDacUpdateArbSettings_NV10), PCRTC 830h/834h,
   PLL_SETUP_CONTROL and the flat-panel words. Before, they read 0. PFB's words are "PFB registers". Each entry: what
   all ones read back as on the TNT family and on the NV10 family, 0 where the chip has no such register. */
static void
test_card_kept_registers(void)
{
    static const struct {
        uint32_t reg, tnt, celsius;
    } regs[] = {
        { 0x001200, 0x0000003f, 0x000000ff }, /* PBUS ROM_TIMINGS */
        { 0x008088, 0,          0xffffffff }, /* PVIDEO overlay FIFO words */
        { 0x00808c, 0,          0xffffffff },
        { 0x600830, 0,          0xffffffff },
        { 0x600834, 0,          0xffffffff },
        { 0x680510, 0,          0xffffffff }, /* PLL_SETUP_CONTROL */
        { 0x680610, 0xbfffffff, 0xbfffffff }, /* TESTPOINT_DATA */
        { 0x680700, 0xffffffff, 0xffffffff }, /* TV_SETUP */
        { 0x680714, 0xffffffff, 0xffffffff },
        { 0x680738, 0xffffffff, 0xffffffff }, /* TV_HSYNC_DELAY2 */
        { 0x68083c, 0,          0xffffffff }, /* FP_DITHER */
        { 0x680844, 0,          0xffffffff }, /* FP_TST_CTRL */
        { 0x68084c, 0,          0xffffffff }, /* FP_MARGIN_COLOR */
        { 0x680884, 0,          0xffffffff }, /* FP_DEBUG_1 */
        { 0x68088c, 0,          0xffffffff }, /* FP_DEBUG_3 */
    };
    const int  celsius = tnt->board >= NV3_RIG_GEFORCE256;
    nv3_rig_t *r       = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    for (size_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        const uint32_t want = celsius ? regs[i].celsius : regs[i].tnt;
        wr(r, regs[i].reg, 0xffffffff);
        CHECK(rd(r, regs[i].reg) == want, "%06x: all ones read back %08x, not %08x", regs[i].reg, rd(r, regs[i].reg),
              want);
        wr(r, regs[i].reg, 0x12345678);
        CHECK(rd(r, regs[i].reg) == (0x12345678 & want), "%06x: 12345678h read back %08x", regs[i].reg,
              rd(r, regs[i].reg));
    }
    nv3_rig_destroy(r);
}

/* The staged method after PGRAPH's input queue keeps its bits (envytools hwtest pgraph_state.cc): on the TNT and TNT2
   FFINTFC_ST2 at 400754h keeps bits 19:0 and its data at 400758h every bit; the NV10 family has them at 400764h and
   400768h, ST2 keeping 3FF71FFCh. At start-up NVIDIA's resource managers write 80000h to 400754h (29.57
   nvHalGrControl_NV04) and nouveau 08000000h to 400764h; both save and restore the words with each channel. Before,
   the TNT family read them as 0. */
static void
test_card_fifo_stage(void)
{
    const int      celsius = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t method  = celsius ? 0x400764 : 0x400754;
    const uint32_t mask    = celsius ? 0x3bf71ffc : 0x000fffff;
    const uint32_t start   = celsius ? 0x08000000 : 0x00080000;
    nv3_rig_t     *r       = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x400720, 0);        /* FIFO access off */
    wr(r, method, 0xfbffffff); /* all but the NV10 family's valid bit 26, which would run the method */
    wr(r, method + 4, 0xffffffff);
    CHECK(rd(r, method) == mask && rd(r, method + 4) == 0xffffffff, "%06x and %06x: all ones read back %08x %08x",
          method, method + 4, rd(r, method), rd(r, method + 4));
    wr(r, method, start);
    CHECK(rd(r, method) == start, "%06x: the start-up %08x read back %08x", method, start, rd(r, method));
    nv3_rig_destroy(r);
}

/* PCI 54h VGA_ENABLE bit 0 (envytools rnndb bus/pci.xml): clear, the board decodes no legacy VGA memory or ports;
   set, it does again. NVIDIA's drivers set it by read-modify-write through the mirror at 1854h at start-up and on
   resume (71.84 for Windows 98, 71.89 for XP, traced). Before, 54h read 0, ignored writes, and VGA always decoded. */
static void
test_card_vga_enable(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK((nv3_rig_config_read(r, 0x54, 1) & 1) && nv3_rig_decodes(r, 2), "power-on: 54h %02x, VGA memory %d",
          nv3_rig_config_read(r, 0x54, 1), nv3_rig_decodes(r, 2));
    wr(r, 0x1854, 0);
    CHECK(!nv3_rig_config_read(r, 0x54, 1) && !nv3_rig_decodes(r, 2), "54h cleared: reads %02x, VGA memory %d",
          nv3_rig_config_read(r, 0x54, 1), nv3_rig_decodes(r, 2));
    wr(r, 0x1854, 0xffffffff);
    CHECK(rd(r, 0x1854) == 1 && nv3_rig_decodes(r, 2), "54h set: 1854h reads %08x, VGA memory %d", rd(r, 0x1854),
          nv3_rig_decodes(r, 2));
    nv3_rig_destroy(r);
}

/* 3D */

#define H_SURFACE_3D 0x1006u

static uint32_t
f32(float value)
{
    uint32_t bits;

    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/* nv4_2d_setup's channel with an object of class `id` (54h or 55h) on subchannel 1, drawing into a class 53 surface
   pair on subchannel 2: R5G6B5 colour at 0, 64x64, 128 bytes a row, no Z. */
static nv3_rig_t *
nv4_3d_setup(uint32_t id)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01000000u | id, 0);

    nv4_ramht(r, H_SURFACE_3D, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x53);
    nv4_method(r, 2, 0, H_SURFACE_3D);
    nv4_method(r, 2, 0x184, H_VRAM);
    nv4_method(r, 2, 0x188, H_VRAM);
    nv4_method(r, 2, 0x300, 0x00000103);
    nv4_method(r, 2, 0x304, 0x00400040);
    nv4_method(r, 2, 0x308, 0x00800080);
    nv4_method(r, 2, 0x30c, 0);
    nv4_method(r, 2, 0x310, 0x2000);
    nv4_method(r, 1, 0x18c, H_SURFACE_3D);
    return r;
}

/* Vertex `vertex` of a 54h (`words` 8) or 55h (10) object on subchannel 1: at `x`, `y`, Z 0.5 and RHW 1 in
   `color`, every word sent as a driver sends them, the last, which stores the vertex, too. */
static void
nv4_d3d_vertex(nv3_rig_t *r, unsigned vertex, uint32_t words, float x, float y, uint32_t color)
{
    const uint32_t base = 0x400 + vertex * words * 4;
    nv4_method(r, 1, base, f32(x));
    nv4_method(r, 1, base + 4, f32(y));
    nv4_method(r, 1, base + 8, f32(0.5f));
    nv4_method(r, 1, base + 12, f32(1.0f));
    nv4_method(r, 1, base + 16, color);
    for (unsigned word = 5; word < words; word++)
        nv4_method(r, 1, base + word * 4, 0); /* specular and texture coordinates */
}

/* A class 54h triangle from (8, 8) to (40, 8) and (8, 40), red, on subchannel 1 of nv4_3d_setup's channel: the
   object of class `id` with its CONTROL method at `control`, `words` words a vertex and its draw method at `draw`. */
static void
nv4_d3d_triangle(nv3_rig_t *r, uint32_t control, uint32_t words, uint32_t draw)
{
    static const float corners[3][2] = {
        { 8,  8  },
        { 40, 8  },
        { 8,  40 }
    };

    nv4_method(r, 1, control, 0x00100000);
    for (unsigned v = 0; v < 3; v++)
        nv4_d3d_vertex(r, v, words, corners[v][0], corners[v][1], 0xffff0000);
    nv4_method(r, 1, draw, 0x210);
}

/* The NV10 family's STATE3D ownership check (envytools' pgraph_state3d_ok and MthdTest::mutate): with DEBUG_3 bit 27
   set, a 3D class's method outside the binds at 180h-1FFh waits, raising INTR bit 13 with FIFO access off, unless
   STATE3D names the object's instance as owner (IV, bit 24) or, with DEBUG_3 bit 13 clear, carries the class's flag
   (54h's D5, bit 29). No driver sets bit 27. Before, nothing was checked. */
static void
test_3d_state3d_check(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return;
    const uint32_t d5 = tnt->board == NV3_RIG_GEFORCE2 ? 0x20000000 : 0x10000000; /* NV10: bit 28 sets 30:28 */
    nv3_rig_t     *r  = nv4_3d_setup(0x54);

    wr(r, 0x40077c, 0);
    wr(r, 0x40008c, rd(r, 0x40008c) | 1u << 27);
    nv4_method(r, 1, 0x184, H_VRAM);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "54h 184h, not the owner: CACHE1 PUT %03x GET %03x, "
                                                              "INTR %08x",
          rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100));
    nv4_method(r, 1, 0x314, 0x00100000);
    CHECK(rd(r, 0x3210) != rd(r, 0x3270) && (rd(r, 0x400100) & 0x2000) && !rd(r, 0x400720),
          "54h CONTROL, not the owner: CACHE1 PUT %03x GET %03x, INTR %08x, access %u", rd(r, 0x3210), rd(r, 0x3270),
          rd(r, 0x400100), rd(r, 0x400720));
    wr(r, 0x40077c, d5);
    wr(r, 0x400100, 0x2000);
    wr(r, 0x400720, 1);
    nv3_rig_run_to(r, nv3_rig_now(r) + 100000);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "54h CONTROL with D5: CACHE1 PUT %03x GET %03x, "
                                                              "INTR %08x",
          rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100));
    /* A bind the object traps (184h, trap bit 2) is checked like any other method. */
    wr(r, 0x40077c, 0);
    wr(r, NV4_PRAMIN + 0x147ec, 1u << 2);
    nv4_method(r, 1, 0, H_DRAW);
    nv4_method(r, 1, 0x184, H_VRAM);
    CHECK(rd(r, 0x3210) != rd(r, 0x3270) && rd(r, 0x400100) == 0x2000 && !rd(r, 0x400720),
          "54h trapped 184h, not the owner: CACHE1 PUT %03x GET %03x, INTR %08x, access %u", rd(r, 0x3210),
          rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400720));
    nv3_rig_destroy(r);
}

/* envytools' MthdD3D56TlvUv: a vertex's last word (54h's V at 41Ch, 55h's V1 at 424h) with no 3D colour format
   (SURF_FORMAT bits 11:8) raises FORMAT_EXCEPTION, NSTATUS INVALID_STATE, under DEBUG_3 bit 22, which NVIDIA's drivers
   set; the vertex is taken. With a 3D surface's format, or without the bit, nothing is raised. Before, the vertex was
   taken without the error. */
static void
test_3d_vertex_format_exception(void)
{
    static const struct {
        uint32_t id, last;
    } classes[] = {
        { 0x54, 0x41c },
        { 0x55, 0x424 }
    };

    for (unsigned c = 0; c < 2; c++)
        for (unsigned k = 0; k < 3; k++) {
            const int  check = k != 1, surface = k == 2, raised = check && !surface;
            nv3_rig_t *r = surface ? nv4_3d_setup(classes[c].id) : nv4_2d_setup(4, 0x01000000u | classes[c].id, 0);

            wr(r, 0x40008c, rd(r, 0x40008c) | (check ? 1u << 22 : 0));
            for (uint32_t m = 0x400; m <= classes[c].last; m += 4) /* a whole vertex: no METHOD_CNT */
                nv4_method(r, 1, m, 0);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == (raised ? 0x200u : 0) && rd(r, 0x400104) == (raised ? tnt->error_status >> 2 : 0) && rd(r, 0x400100) == (raised ? tnt->error_intr : 0),
                  "%02xh, DEBUG_3 bit 22 %u, 3D surface %u: CACHE1 PUT %03x GET %03x, NSOURCE %08x, NSTATUS %08x, "
                  "INTR %08x",
                  classes[c].id, check, surface, rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400108),
                  rd(r, 0x400104), rd(r, 0x400100));
            nv3_rig_destroy(r);
        }
}

/* envytools' MthdD3D56Tlv*: each vertex word sets its VALID2 bit (X 5, Y 4, Z 3, RHW 2, COLOR 1, SPECULAR 0, U 6,
   V 7, 55h's U1 8) and clears the vertex's VALID bit; the last word (54h's V, 55h's V1) completes the vertex when
   VALID2 holds bits 6:0 (8:0 on 55h): VALID gets its bit and its index in bits 19:16, VALID2 loses those bits. An
   incomplete vertex whose predecessor (VALID 19:16) is not valid either raises METHOD_CNT, NSTATUS INVALID_STATE; the
   vertex is taken. Before, vertex words left VALID and VALID2 alone and raised nothing. */
static void
test_3d_vertex_method_count(void)
{
    static const struct {
        uint32_t id, stride, mask;
    } classes[] = {
        { 0x54, 0x20, 0x7f  },
        { 0x55, 0x28, 0x1ff }
    };

    for (unsigned c = 0; c < 2; c++) {
        nv3_rig_t     *r    = nv4_3d_setup(classes[c].id);
        const uint32_t last = 0x400 + classes[c].stride - 4;

        wr(r, 0x400508, 0);
        wr(r, 0x400578, 0);
        for (uint32_t m = 0x400; m < last; m += 4)
            nv4_method(r, 1, m, 0);
        CHECK((rd(r, 0x400578) & classes[c].mask) == classes[c].mask && !(rd(r, 0x400508) & 1),
              "%02xh vertex 0 before its last word: VALID2 %08x, VALID %08x", classes[c].id, rd(r, 0x400578),
              rd(r, 0x400508));
        nv4_method(r, 1, last, 0);
        CHECK(!(rd(r, 0x400578) & classes[c].mask) && (rd(r, 0x400508) & 0xf0001) == 1 && !rd(r, 0x400108),
              "%02xh vertex 0 whole: VALID2 %08x, VALID %08x, NSOURCE %08x", classes[c].id, rd(r, 0x400578),
              rd(r, 0x400508), rd(r, 0x400108));
        for (uint32_t m = 0x400; m <= last; m += 4)
            nv4_method(r, 1, m + classes[c].stride, 0);
        CHECK((rd(r, 0x400508) & 0xf0003) == 0x10003 && !rd(r, 0x400108),
              "%02xh vertex 1 whole: VALID %08x, NSOURCE %08x", classes[c].id, rd(r, 0x400508), rd(r, 0x400108));
        nv4_method(r, 1, last + 2 * classes[c].stride, 0);
        CHECK((rd(r, 0x400508) & 0xf0007) == 0x10003 && !rd(r, 0x400108),
              "%02xh vertex 2's last word alone, vertex 1 named and valid: VALID %08x, NSOURCE %08x", classes[c].id,
              rd(r, 0x400508), rd(r, 0x400108));
        wr(r, 0x400508, 0x30008);
        nv4_method(r, 1, 0x400 + 3 * classes[c].stride, 0); /* vertex 3's X clears its VALID bit */
        nv4_method(r, 1, last + 3 * classes[c].stride, 0);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !(rd(r, 0x400508) & 8) && rd(r, 0x400108) == 0x4000 && rd(r, 0x400104) == tnt->error_status >> 2 && rd(r, 0x400100) == tnt->error_intr,
              "%02xh vertex 3's last word, vertex 3 named and not valid: CACHE1 PUT %03x GET %03x, VALID %08x, "
              "NSOURCE %08x, NSTATUS %08x, INTR %08x",
              classes[c].id, rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400508),
              rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400100));
        nv3_rig_destroy(r);
    }
}

/* Utah-GLX leaves the 3D clip open (16384x16384) over surfaces that end sooner: their rows past the limit draw nothing.
   Refused for the clip, the first triangle stopped the FIFO. */
static void
test_3d_open_clip(void)
{
    nv3_rig_t *r = nv4_3d_setup(0x54);

    nv4_method(r, 2, 0x304, 0x40004000);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    const uint8_t *vram = nv3_rig_vram(r);
    CHECK((vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8) == 0xf800, "pixel %04x",
          vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* A swizzled 3D target: 53h FORMAT type 2 with log2 width and height in bits 23:16 and 31:24, as
   nvSetD3DSurfaceState sends a texture that nvSetRenderTargetDX7 made the target. nv4_d3d_triangle's red triangle on a
   32x32 R5G6B5 target lands in Morton order, clipped to the target. Before, the draw stayed in CACHE1. */
static void
test_3d_swizzled_target(void)
{
    nv3_rig_t *r = nv4_3d_setup(0x54);

    nv4_method(r, 2, 0x300, 0x05050203);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    CHECK(vram16_at(r, 0xf0 * 2) == 0xf800 && vram16_at(r, 0x330 * 2) == 0xf800,
          "pixels (12, 12) and (20, 20) in Morton order: %04x %04x", vram16_at(r, 0xf0 * 2), vram16_at(r, 0x330 * 2));
    CHECK(vram16_at(r, 0) == 0 && vram16_at(r, 0x3ff * 2) == 0, "(0, 0) and (31, 31) outside the triangle: %04x %04x",
          vram16_at(r, 0), vram16_at(r, 0x3ff * 2));
    CHECK(vram16_at(r, 32 * 32 * 2) == 0, "past the target: %04x", vram16_at(r, 32 * 32 * 2));
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

#define H_D3D0_CLIP 0x1014u

/* Class 48h, NV3's Direct3D 5 triangles, which every chip here but the GeForce2 GTS has (envytools' hwtest EmuD3D0
   and EmuEmuD3D0). A 5Ah colour surface, X1R5G5B5 at 0, 128 bytes a row, and a 19h clip of 64x64; a white 4x4
   X1R5G5B5 texture at 8000h through DMA object A; red vertices at (8, 8), (40, 8) and (8, 40), the third's FOG_TRI
   naming triangle (2, 1, 0). Their fog byte 0, which PGRAPH stores inverted, leaves the colour unfogged under the
   blue fog colour. The TNT's RM runs 188h-190h itself (29.57's class048SetContextSurfaceColor) and sets PATCH_VALID
   (class048Validate); the TNT2 and the GeForce 256 bind in PGRAPH. Before, the class's methods raised ILLEGAL_MTHD on
   every chip, and the 3.68 RM's channel stopped there. */
static nv3_rig_t *
d3d0_setup(void)
{
    const int software = !tnt->context_methods;

    nv3_rig_t *r = nv4_2d_setup(4, software ? 0x01000048u : 0x48u, 0);
    if (!software) /* IGNORE_PATCHVALID, as NVIDIA's drivers set DEBUG_3 (FAD4FF31h, F5DE0830h) */
        wr(r, 0x40008c, tnt->context_methods | tnt->operation_method | 0x80000000u);
    nv4_ramht(r, H_SURFACE_3D, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x5a);
    nv4_method(r, 2, 0, H_SURFACE_3D);
    nv4_method(r, 2, 0x184, H_VRAM);
    nv4_method(r, 2, 0x300, 0x01000000);
    nv4_method(r, 2, 0x308, 128);
    nv4_method(r, 2, 0x30c, 0);
    nv4_ramht(r, H_D3D0_CLIP, 0x14810);
    wr(r, NV4_PRAMIN + 0x14810, 0x19);
    nv4_method(r, 3, 0, H_D3D0_CLIP);
    nv4_method(r, 3, 0x300, 0);
    nv4_method(r, 3, 0x304, 64 << 16 | 64);
    nv4_method(r, 1, 0x184, H_VRAM);
    if (!software) {
        nv4_method(r, 1, 0x188, H_D3D0_CLIP);
        nv4_method(r, 1, 0x18c, H_SURFACE_3D);
    }
    return r;
}

/* 48h's texture at 8000h with FORMAT `format`, the fog colour `fog`, CONFIG `config` and ALPHA's test ALWAYS, then a
   triangle of `color` vertices at (8, 8), (40, 8) and (8, 40), the third's FOG_TRI naming (2, 1, 0), fog bytes 0. */
static void
d3d0_triangle(nv3_rig_t *r, uint32_t format, uint32_t fog, uint32_t config, uint32_t color)
{
    static const float corners[3][2] = {
        { 8,  8  },
        { 40, 8  },
        { 8,  40 }
    };

    nv4_method(r, 1, 0x304, 0x8000);
    nv4_method(r, 1, 0x308, format);
    nv4_method(r, 1, 0x30c, 0);
    nv4_method(r, 1, 0x310, fog);
    nv4_method(r, 1, 0x314, config);
    nv4_method(r, 1, 0x318, 0x800);
    for (unsigned v = 0; v < 3; v++) {
        const uint32_t base = 0x1000 + v * 0x20;
        nv4_method(r, 1, base, v == 2 ? 0x00222012u : v * 0x111111u);
        nv4_method(r, 1, base + 4, color);
        nv4_method(r, 1, base + 8, f32(corners[v][0]));
        nv4_method(r, 1, base + 12, f32(corners[v][1]));
        nv4_method(r, 1, base + 16, f32(0.5f));
        nv4_method(r, 1, base + 20, f32(1.0f));
        nv4_method(r, 1, base + 24, f32(0.5f));
        nv4_method(r, 1, base + 28, f32(0.5f));
    }
}

static void
test_3d_d3d0_triangle(void)
{
    if (tnt->board == NV3_RIG_GEFORCE2)
        return; /* no 48h: "hardware class lists" */
    nv3_rig_t *r = d3d0_setup();
    for (unsigned texel = 0; texel < 16; texel += 2)
        put32(r, 0x8000 + texel * 2, 0x7fff7fff);
    d3d0_triangle(r, 1u << 20 | 2u << 24 | 2u << 28, 0x000000ff, 0x440811f0, 0xffff0000);
    CHECK(vram16_at(r, 12 * 128 + 16 * 2) == 0x7c00 && vram16_at(r, 36 * 128 + 10 * 2) == 0x7c00,
          "(16, 12) and (10, 36) inside the triangle: %04x %04x", vram16_at(r, 12 * 128 + 16 * 2),
          vram16_at(r, 36 * 128 + 10 * 2));
    CHECK(vram16_at(r, 44 * 128 + 44 * 2) == 0 && vram16_at(r, 4 * 128 + 4 * 2) == 0,
          "(44, 44) and (4, 4) outside it: %04x %04x", vram16_at(r, 44 * 128 + 44 * 2), vram16_at(r, 4 * 128 + 4 * 2));
    CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270), "INTR %08x, CACHE1 PUT %03x GET %03x", rd(r, 0x400100),
          rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* 48h's texel grids, CONFIG's interpolator through the TNT's translation (envytools' pgraph_class_d3d56.cc, and
   pgraph_class_emu_d3d56.cc on the GeForce 256): ZOH_MS (0) sets ORIGIN_ZOH's corner bit, ZOH (1) and FOH (2) clear it,
   and TEXTURE_FORMAT clears ORIGIN_FOH's, so only ZOH_MS samples Direct3D's grid; the others centre texel i at i, as
   NV3 draws them. A 4x4 X1R5G5B5 texture, rows 0-1 red, green, blue, white by column, rows 2-3 red, red, green,
   green, across the target at 8 pixels a texel with u = (x + 1/4) / 32; v 1/4, or 3/4 for FOH. Row 16: ZOH_MS takes
   texel x / 8, ZOH (x + 4) / 8, clamped, FOH red to x 7 and green from x 16. Before, ZOH and FOH sampled the corner
   grid. */
static void
test_3d_d3d0_origins(void)
{
    static const uint16_t rgbw[4]       = { 0x7c00, 0x03e0, 0x001f, 0x7fff };
    static const float    corners[4][2] = {
        { -8.25f, 4  },
        { 39.75f, 4  },
        { -8.25f, 28 },
        { 39.75f, 28 }
    };
    static const char *names[3] = { "ZOH_MS", "ZOH", "FOH" };

    if (tnt->board == NV3_RIG_GEFORCE2)
        return; /* no 48h: "hardware class lists" */
    for (unsigned interpolator = 0; interpolator < 3; interpolator++) {
        const float v = interpolator == 2 ? 0.75f : 0.25f;
        nv3_rig_t  *r = d3d0_setup();
        uint16_t    texels[16];
        for (unsigned y = 0; y < 4; y++)
            for (unsigned x = 0; x < 4; x++) /* Morton order */
                texels[(x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2] = y < 2 ? rgbw[x] : rgbw[x / 2];
        for (unsigned k = 0; k < 16; k += 2)
            put32(r, 0x8000 + k * 2, (uint32_t) texels[k + 1] << 16 | texels[k]);
        nv4_method(r, 1, 0x304, 0x8000);
        nv4_method(r, 1, 0x308, 1u << 20 | 2u << 24 | 2u << 28);
        nv4_method(r, 1, 0x30c, 0);
        nv4_method(r, 1, 0x310, 0);
        nv4_method(r, 1, 0x314, 0x440811f0 | interpolator);
        nv4_method(r, 1, 0x318, 0x800);
        for (unsigned c = 0; c < 4; c++) {
            const uint32_t        base       = 0x1000 + (c & 3) * 0x20;
            static const uint32_t fog_tri[4] = { 0, 0x111111, 0x222012, 0x333123 }; /* slot 2 closes (2,1,0), 3 (3,2,1) */
            nv4_method(r, 1, base, fog_tri[c]);
            nv4_method(r, 1, base + 4, 0xffffffff);
            nv4_method(r, 1, base + 8, f32(corners[c][0]));
            nv4_method(r, 1, base + 12, f32(corners[c][1]));
            nv4_method(r, 1, base + 16, f32(0.5f));
            nv4_method(r, 1, base + 20, f32(1.0f));
            nv4_method(r, 1, base + 24, f32(c & 1 ? 1.25f : -0.25f));
            nv4_method(r, 1, base + 28, f32(v));
        }
        unsigned wrong = 0, first = 0;
        for (unsigned x = 0; x < 32; x++) {
            uint16_t want;
            if (interpolator == 0)
                want = rgbw[x / 8];
            else if (interpolator == 1)
                want = rgbw[(x + 4) / 8 < 3 ? (x + 4) / 8 : 3];
            else if (x > 7 && x < 16)
                continue;
            else
                want = x < 8 ? rgbw[0] : rgbw[1];
            if (vram16_at(r, 16 * 128 + x * 2) != want && !wrong++)
                first = x;
        }
        CHECK(!wrong, "%s: %u pixels of row 16 wrong, first x %u: %04x", names[interpolator], wrong, first,
              vram16_at(r, 16 * 128 + first * 2));
        nv3_rig_destroy(r);
    }
}

/* 48h's CONFIG on the TNT and TNT2 leaves BLEND's texture map, bits 3:0, as it was (envytools' MthdEmuD3D0Config, a
   hardware test): with DECAL (1) there, a white X1R5G5B5 texture under red vertices still draws red, the texel times
   the vertex, as 48h's own texture blend. Before, CONFIG set the map to MODULATEALPHA (4). */
static void
test_3d_d3d0_texture_map(void)
{
    if (tnt->board >= NV3_RIG_GEFORCE256)
        return; /* the GeForce 256 draws 48h with the combiners CONFIG sets (MthdEmuEmuD3D0Config) */
    nv3_rig_t *r = d3d0_setup();
    for (unsigned texel = 0; texel < 16; texel += 2)
        put32(r, 0x8000 + texel * 2, 0x7fff7fff);
    wr(r, 0x400824, 0xff1111f1u);
    d3d0_triangle(r, 1u << 20 | 2u << 24 | 2u << 28, 0x000000ff, 0x440811f0, 0xffff0000);
    CHECK(rd(r, 0x400824) == 0x15110191u, "BLEND %08x, want 15110191", rd(r, 0x400824));
    CHECK(vram16_at(r, 12 * 128 + 16 * 2) == 0x7c00, "(16, 12) %04x, want 7c00", vram16_at(r, 12 * 128 + 16 * 2));
    CHECK(!rd(r, 0x400100), "INTR %08x", rd(r, 0x400100));
    nv3_rig_destroy(r);
}

/* 48h's source modes (CONFIG bits 11:10): a white A1R5G5B5 texel of alpha 0 times a red vertex of alpha FFh, its alpha
   the texel's times the vertex's (bit 8), blended by the source alpha over blue. Mode 0 leaves the blue; mode 3 takes
   alpha 1 and draws red; mode 2 inverts the alpha, red too; mode 1, NV3's COLOR_INVERSE, the colour as well, cyan.
   The GeForce 256 draws them with the register combiners CONFIG sets (envytools' MthdEmuEmuD3D0Config: RC_IN_ALPHA
   20200000h, RC_FINAL1 bit 13, bits 13 and 5), and its final combiner reads spare 0 alone (RC_FINAL0 Ch), so the green
   fog colour fogs nothing; the TNT and TNT2 from MISC32_3, which alone keeps the mode (pgraph_class_d3d56.cc), with
   NV3's source colour stage, and fog byte 0, which PGRAPH stores inverted, fogs nothing. Before, the TNT drew every
   mode as mode 0. */
static void
test_3d_d3d0_source_modes(void)
{
    static const uint16_t want[4] = { 0x001f, 0x03ff, 0x7c00, 0x7c00 };

    if (tnt->board == NV3_RIG_GEFORCE2)
        return; /* no 48h: "hardware class lists" */
    for (unsigned mode = 0; mode < 4; mode++) {
        nv3_rig_t *r = d3d0_setup();
        for (uint32_t a = 0; a < 64 * 128; a += 4)
            put32(r, a, 0x001f001fu);
        for (unsigned texel = 0; texel < 16; texel += 2)
            put32(r, 0x8000 + texel * 2, 0x7fff7fff);
        d3d0_triangle(r, 2u << 24 | 2u << 28, 0x0000ff00, 0x040811f0u | mode << 10, 0xffff0000);
        CHECK(vram16_at(r, 12 * 128 + 16 * 2) == want[mode] && vram16_at(r, 44 * 128 + 44 * 2) == 0x001f,
              "source mode %u: (16, 12) %04x, want %04x; (44, 44) %04x", mode, vram16_at(r, 12 * 128 + 16 * 2),
              want[mode], vram16_at(r, 44 * 128 + 44 * 2));
        CHECK(!rd(r, 0x400100), "source mode %u: INTR %08x", mode, rd(r, 0x400100));
        nv3_rig_destroy(r);
    }
}

/* The GeForce 256 has the TNT's triangle classes under its own numbers too: 94h (D3D5) and 95h (D3D6) beside 54h and 55h
   (envytools' hardware test). Utah-GLX (Debian 3.0) creates 94h on the GeForce 256 and its first method (300h) was
   refused: glxgears stopped at a black window. 94h draws nv4_d3d_triangle's red triangle; 95h, whose combiners are
   left at zero, takes the same methods. The GeForce2 GTS has both too. */
static void
test_3d_nv10_triangle_classes(void)
{
    static const struct {
        uint32_t id, control, words, draw;
    } classes[] = {
        { 0x94, 0x314, 8,  0x600 },
        { 0x95, 0x33c, 10, 0x540 }
    };
    if (tnt->board != NV3_RIG_GEFORCE256 && tnt->board != NV3_RIG_GEFORCE2)
        return; /* the NV10 family's numbers */
    for (unsigned c = 0; c < 2; c++) {
        nv3_rig_t *r = nv4_3d_setup(classes[c].id);

        if (classes[c].id == 0x94)
            nv4_method(r, 1, 0x300, 0); /* COLOR_KEY, as Utah-GLX sends it */
        nv4_d3d_triangle(r, classes[c].control, classes[c].words, classes[c].draw);
        const uint8_t *vram  = nv3_rig_vram(r);
        const unsigned pixel = vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8;
        CHECK((pixel == 0xf800 || classes[c].id == 0x95) && rd(r, 0x3210) == rd(r, 0x3270),
              "class %02x: pixel %04x, CACHE1 PUT %03x GET %03x",
              classes[c].id, pixel, rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

#define H_TEXTURE_DMA 0x100du
#define H_SURFACE_93  0x100eu

/* The triangle classes' methods never wait (envytools' hwtest pgraph_class_d3d56.cc; the NV10 family's 54h, 55h, 94h
   and 95h, pgraph_class_emu_d3d56.cc). A texture DMA object whose limit does not end on FFh is bound and is a
   protection error (MthdDmaGrobj). A 3D surface object of the wrong class is a data error under DEBUG_3 bit 23
   (MthdCtxSurf3D); without the bit it binds, though the TNT marks only a 53h bound, and the NV10 family's 94h and 95h
   take its 93h. A value a state method does not take is a data error under DEBUG_3 bit 20, taken all the same. A draw
   without a 3D surface bound is taken and draws nothing, as is a 55h triangle naming a vertex past its eight. Before,
   a bind, an offset or such a draw stayed in CACHE1, and the state methods raised nothing. */
static void
test_3d_d3d_methods(void)
{
    const uint32_t data = 1u << 20, dma = 1u << 23;
    const int      tnt4 = tnt->board == NV3_RIG_TNT;
    const struct {
        uint32_t    id, checks, method, value;
        uint32_t    nsource, word, mask, expected;
        int         first_board;
        const char *what;
    } cases[] = {
        { 0x54, data | dma, 0x184, H_TEXTURE_DMA, 4, 8, 0xffff,      0x1488,              NV3_RIG_TNT,        "54h DMA A, limit 1000h"        },
        { 0x55, data | dma, 0x188, H_TEXTURE_DMA, 4, 8, 0xffff0000u, 0x14880000u,         NV3_RIG_TNT,        "55h DMA B, limit 1000h"        },
        { 0x54, data | dma, 0x18c, H_SURFACE,     2, 0, 1u << 25,    1u << 25,            NV3_RIG_TNT,        "54h 3D surface 42h, DMA_CHECK" },
        { 0x54, data,       0x18c, H_SURFACE,     0, 0, 1u << 25,    tnt4 ? 0 : 1u << 25, NV3_RIG_TNT,        "54h 3D surface 42h"            },
        { 0x94, data | dma, 0x18c, H_SURFACE_93,  0, 0, 1u << 25,    1u << 25,            NV3_RIG_GEFORCE256, "94h 3D surface 93h"            },
        { 0x54, data | dma, 0x18c, H_SURFACE_93,  2, 0, 0,           0,                   NV3_RIG_GEFORCE256, "54h 3D surface 93h"            },
        { 0x54, data,       0x304, 0x80,          2, 0, 0,           0,                   NV3_RIG_TNT,        "54h TEXTURE_OFFSET 80h"        },
        { 0x54, data,       0x308, 0,             2, 0, 0,           0,                   NV3_RIG_TNT,        "54h TEXTURE_FORMAT 0"          },
        { 0x54, data,       0x30c, 0,             2, 0, 0,           0,                   NV3_RIG_TNT,        "54h TEXTURE_FILTER 0"          },
        { 0x54, data,       0x310, 0,             2, 0, 0,           0,                   NV3_RIG_TNT,        "54h BLEND 0"                   },
        { 0x54, data,       0x314, 0x00100000,    2, 0, 0,           0,                   NV3_RIG_TNT,        "54h CONTROL 100000h"           },
        { 0x55, data,       0x30c, 0x1,           2, 0, 0,           0,                   NV3_RIG_TNT,        "55h TEXTURE_1_OFFSET 1"        },
        { 0x55, data,       0x320, 0,             2, 0, 0,           0,                   NV3_RIG_TNT,        "55h COMBINE_0_ALPHA 0"         },
        { 0x55, data,       0x340, 0xe,           2, 0, 0,           0,                   NV3_RIG_TNT,        "55h STENCIL_FUNC Eh"           },
        { 0x55, data,       0x344, 0,             2, 0, 0,           0,                   NV3_RIG_TNT,        "55h STENCIL_OP 0"              },
        { 0x55, data,       0x33c, 0x40180800,    0, 0, 0,           0,                   NV3_RIG_TNT,        "55h CONTROL 40180800h"         },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (tnt->board < cases[c].first_board)
            continue;
        nv3_rig_t *r = nv4_3d_setup(cases[c].id);

        nv4_ramht(r, H_TEXTURE_DMA, 0x14880);
        wr(r, NV4_PRAMIN + 0x14880, 0x00003002);
        wr(r, NV4_PRAMIN + 0x14884, 0x1000);
        wr(r, NV4_PRAMIN + 0x14888, 3);
        nv4_ramht(r, H_SURFACE_93, 0x148c0);
        wr(r, NV4_PRAMIN + 0x148c0, 0x93);
        wr(r, 0x40008c, rd(r, 0x40008c) | cases[c].checks);
        nv4_method(r, 1, cases[c].method, cases[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%s: CACHE1 PUT %03x GET %03x", cases[c].what, rd(r, 0x3210),
              rd(r, 0x3270));
        CHECK(rd(r, 0x400108) == cases[c].nsource, "%s: NSOURCE %08x", cases[c].what, rd(r, 0x400108));
        CHECK((rd(r, NV4_PRAMIN + 0x147e0 + cases[c].word) & cases[c].mask) == cases[c].expected, "%s: word %u %08x",
              cases[c].what, cases[c].word / 4, rd(r, NV4_PRAMIN + 0x147e0 + cases[c].word));
        if (cases[c].method == 0x33c) {
            nv4_method(r, 1, 0x540, 0x098);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "55h draw of vertices 8, 9 and 0: CACHE1 PUT "
                                                                      "%03x GET %03x, INTR %08x",
                  rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100));
        }
        nv3_rig_destroy(r);
    }

    nv3_rig_t *r = nv4_2d_setup(4, 0x01000000u | 0x54, 0);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "54h draw, no 3D surface: CACHE1 PUT %03x GET %03x, "
                                                              "INTR %08x",
          rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100));
    nv3_rig_destroy(r);
}

/* Holds r's drawing as on a host GPU; where the renderer cannot hold, destroys r, marks the test skipped and returns
   0. */
static int
nv4_hold(nv3_rig_t *r)
{
    if (nv3_rig_hold_drawing(r))
        return 1;
    nv3_rig_destroy(r);
    skipped = 1;
    return 0;
}

/* On a host GPU the Direct3D classes' state, vertex and draw methods leave VRAM with the renderer: each one that gave
   it back waited for the GPU and copied colour and depth back (49 times slower glxgears under NVIDIA 71.86); CPU and
   scanout reads synchronize their own bytes. */
static void
test_3d_held_across_methods(void)
{
    static const struct {
        uint32_t id, control, words, draw;
    } classes[] = {
        { 0x54, 0x314, 8,  0x600 },
        { 0x55, 0x33c, 10, 0x540 }
    };

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        nv3_rig_t *r = nv4_3d_setup(classes[c].id);

        if (!nv4_hold(r))
            return;
        nv4_d3d_triangle(r, classes[c].control, classes[c].words, classes[c].draw);
        CHECK(nv3_rig_holding(r), "class %02x: the triangle is not held", classes[c].id);
        nv4_method(r, 1, 0x400, f32(9.0f));
        CHECK(nv3_rig_holding(r), "class %02x: a vertex method gave VRAM back", classes[c].id);
        nv4_method(r, 1, classes[c].control, 0x00100000);
        CHECK(nv3_rig_holding(r), "class %02x: a state method gave VRAM back", classes[c].id);
        nv4_method(r, 1, classes[c].draw, 0x210);
        CHECK(nv3_rig_holding(r), "class %02x: a draw method gave VRAM back", classes[c].id);
        if (classes[c].id == 0x54) {
            const uint8_t *vram = nv3_rig_vram(r);
            CHECK((vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8) == 0xf800 && !nv3_rig_holding(r),
                  "a read sees %04x, held %d", vram[12 * 128 + 16 * 2] | vram[12 * 128 + 16 * 2 + 1] << 8,
                  nv3_rig_holding(r));
        }
        nv3_rig_destroy(r);
    }
}

#define H_HELD_2D 0x1007u

/* nv4_3d_setup's channel holding a class 54h triangle, with an object of instance words word0/word1 on subchannel 3
   that draws into the class 42 surface pair (R5G6B5, SURFACE_PITCH bytes a row, at 0); NULL where drawing cannot be
   held (nv4_hold). */
static nv3_rig_t *
nv4_held_setup(uint32_t word0, uint32_t word1)
{
    nv3_rig_t *r = nv4_3d_setup(0x54);

    if (!nv4_hold(r))
        return NULL;
    nv4_ramht(r, H_HELD_2D, 0x14840);
    wr(r, NV4_PRAMIN + 0x14840, object_word(word0));
    wr(r, NV4_PRAMIN + 0x14844, word1);
    nv4_method(r, 3, 0, H_HELD_2D);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    return r;
}

/* Sends `count` methods of {method, data} on subchannel 3; returns 0 when drawing was not held before them or one
   gave VRAM back, the first such method in `gave_back` (0: none was held). */
static int
nv4_held_through(nv3_rig_t *r, const uint32_t (*methods)[2], unsigned count, uint32_t *gave_back)
{
    int held = nv3_rig_holding(r);

    *gave_back = 0;
    for (unsigned i = 0; i < count; i++) {
        nv4_method(r, 3, methods[i][0], methods[i][1]);
        if (held && !nv3_rig_holding(r)) {
            *gave_back = methods[i][0];
            held       = 0;
        }
    }
    return held;
}

/* XP's and the Detonators' desktops send their icons and glyphs as images from the CPU (classes 61h and 60h), a method
   a dword; on a host GPU each one that gave VRAM back waited for the GPU. They draw only through gfx3d, so none
   needs to. */
static void
test_3d_held_across_images(void)
{
    static const uint32_t image[][2] = {
        { 0x304, 0x00640002 },
        { 0x308, 0x00010002 },
        { 0x30c, 0x00010002 },
        { 0x400, 0x00ff0000 },
        { 0x404, 0x0000ff00 }
    };
    static const uint32_t indexed[][2] = {
        { 0x3ec, 0          },
        { 0x3f4, 0x00640002 },
        { 0x3f8, 0x00010004 }
    };
    nv3_rig_t *r = nv4_held_setup(0x01018061, 0x0e00);
    uint32_t   gave_back;

    if (!r)
        return;
    CHECK(nv4_held_through(r, image, 5, &gave_back), "class 61: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 100 * SURFACE_PITCH + 4) == 0xf800 && vram16_at(r, 100 * SURFACE_PITCH + 6) == 0x07e0,
          "image %04x %04x", vram16_at(r, 100 * SURFACE_PITCH + 4), vram16_at(r, 100 * SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x01018060, 0x0d00);
    CHECK(nv4_held_through(r, indexed, 3, &gave_back), "class 60: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* The TNT's drivers upload textures with the scaled image from memory (class 77h) into swizzled surfaces; its state
   methods, like its upload, need nothing back from a host GPU: the upload reads its source through the DMA engine,
   which synchronizes, and draws through gfx3d. */
static void
test_3d_held_across_scaled_images(void)
{
    static const uint32_t scaled[][2] = {
        { 0x308, 0x00640000 },
        { 0x30c, 0x00100010 },
        { 0x310, 0x00640000 },
        { 0x314, 0x00100010 },
        { 0x318, 0x00100000 },
        { 0x31c, 0x00100000 },
        { 0x400, 0x00100010 },
        { 0x404, 0x01010040 },
        { 0x408, 0x8000     }
    };
    nv3_rig_t *r = nv4_held_setup(0x0101c077, 0x0a00);
    uint32_t   gave_back;

    if (!r)
        return;
    CHECK(nv4_held_through(r, scaled, sizeof(scaled) / sizeof(scaled[0]), &gave_back),
          "class 77: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* Detonator 3.68 draws its desktop's lines with class 5Ch, and triangles come through class 5Dh; both draw only
   through gfx3d, so on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_lines_and_triangles(void)
{
    static const uint32_t line[][2] = {
        { 0x304, 0x07e0     },
        { 0x400, 0x00640000 },
        { 0x404, 0x00640004 }
    };
    static const uint32_t triangle[][2] = {
        { 0x304, 0x001f     },
        { 0x310, 0x00700000 },
        { 0x314, 0x00700008 },
        { 0x318, 0x00780000 }
    };
    nv3_rig_t *r = nv4_held_setup(0x0101805c, 0x0c00);
    uint32_t   gave_back;

    if (!r)
        return;
    CHECK(nv4_held_through(r, line, 3, &gave_back), "class 5C: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 100 * SURFACE_PITCH) == 0x07e0 && vram16_at(r, 100 * SURFACE_PITCH + 6) == 0x07e0,
          "line %04x .. %04x", vram16_at(r, 100 * SURFACE_PITCH), vram16_at(r, 100 * SURFACE_PITCH + 6));
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x0101805d, 0x0c00);
    CHECK(nv4_held_through(r, triangle, 4, &gave_back), "class 5D: method %03x gave VRAM back", gave_back);
    CHECK(vram16_at(r, 0x71 * SURFACE_PITCH + 2) == 0x001f, "triangle %04x", vram16_at(r, 0x71 * SURFACE_PITCH + 2));
    nv3_rig_destroy(r);
}

/* NV10's texture from CPU class (7Bh) draws its texels through gfx3d: on a host GPU none of its methods needs VRAM
   back. */
static void
test_3d_held_across_texture_from_cpu(void)
{
    static const uint32_t tfc[][2] = {
        { 0x300, 1 },
        { 0x300, 4 }
    };
    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* NV10's class */
    nv3_rig_t *r = nv4_held_setup(0x0101807b, 0);
    uint32_t   gave_back;

    if (!r)
        return;
    CHECK(nv4_held_through(r, tfc, 2, &gave_back), "class 7B: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

#define H_SWIZZLED 0x100cu

/* NV10's texture from CPU (7Bh) stores its texels as given into a swizzled surface (52h) or a surface pair (62h) of the
   same texel size: COLOR_FORMAT 1-5 (R5G6B5, A1R5G5B5, X1R5G5B5, A8R8G8B8, X8R8G8B8) into any 16- or 32-bit surface
   format. NVIDIA's XP 6.50 OpenGL driver uploads Quake III's textures as A8R8G8B8 into an A8R8G8B8 swizzled surface
   (NV4_TRACE: object word B 18C70D00h, surface format 0Ch); refused, the game stayed at a white screen. One pair fills
   row 0 of a 4x2 swizzled surface: texels (0, 0) and (1, 0) are its first two. */
static void
test_2d_texture_from_cpu_formats(void)
{
    static const struct {
        uint32_t color_format, surface_format, texels[2];
        unsigned bytes;
    } cases[] = {
        { 4, 0xa, { 0x11223344, 0x55667788 }, 4 }, /* A8R8G8B8 into A8R8G8B8 */
        { 5, 6,   { 0x00abcdef, 0x00123456 }, 4 }, /* X8R8G8B8 into X8R8G8B8_Z8R8G8B8 */
        { 2, 2,   { 0x80017c1f, 0x83e0fc00 }, 2 }, /* A1R5G5B5 into X1R5G5B5_Z1R5G5B5 */
        { 1, 4,   { 0x07e0f800, 0xffff001f }, 2 }, /* R5G6B5 into R5G6B5 */
    };
    if (tnt->board != NV3_RIG_GEFORCE256)
        return; /* NV10's class */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x0000c07b, 0);

        nv4_ramht(r, H_SWIZZLED, 0x14850);
        wr(r, NV4_PRAMIN + 0x14850, 0x52);
        nv4_method(r, 2, 0, H_SWIZZLED);
        nv4_method(r, 2, 0x184, H_VRAM);
        nv4_method(r, 2, 0x300, cases[c].surface_format | (2u << 16) | (1u << 24));
        nv4_method(r, 2, 0x304, 0x8000);
        nv4_method(r, 1, 0x184, H_SWIZZLED);
        nv4_method(r, 1, 0x300, cases[c].color_format);
        nv4_method(r, 1, 0x304, 0);
        nv4_method(r, 1, 0x308, 0x00010000 | (8 / cases[c].bytes));
        nv4_method(r, 1, 0x30c, (8 / cases[c].bytes) << 16);
        nv4_method(r, 1, 0x310, 0x00010000);
        nv4_method(r, 1, 0x400, cases[c].texels[0]);
        nv4_method(r, 1, 0x404, cases[c].texels[1]);
        const uint32_t want0 = cases[c].bytes == 4 ? cases[c].texels[0] : cases[c].texels[0] & 0xffff;
        const uint32_t want1 = cases[c].bytes == 4 ? cases[c].texels[1] : cases[c].texels[0] >> 16;
        const uint32_t got0  = cases[c].bytes == 4 ? vram32(r, 0x8000) : vram16_at(r, 0x8000);
        const uint32_t got1  = cases[c].bytes == 4 ? vram32(r, 0x8004) : vram16_at(r, 0x8002);
        CHECK(got0 == want0 && got1 == want1 && rd(r, 0x3210) == rd(r, 0x3270),
              "format %u into %u: texels %08x %08x, CACHE1 PUT %03x GET %03x", cases[c].color_format,
              cases[c].surface_format, got0, got1, rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* C2D307: 7Bh's texels of another size than the surface's convert by channels, as image pixels do: envytools'
   nv04_pgraph_formats gives 7Bh on the NV10 family the source and surface format pair of the IFC classes. R5G6B5
   texels widen into a 32-bit surface, their top bits repeated, and X8R8G8B8 ones are cut to R5G6B5's top bits.
   Before, the upload was refused and waited in CACHE1. Texels (0..3, 0) of a 4x2 swizzled surface lie at Morton
   indices 0, 1, 4 and 5. */
static void
test_2d_texture_from_cpu_conversion(void)
{
    static const struct {
        uint32_t color_format, surface_format, size, texels[2];
        unsigned bytes, count;
        uint32_t want[4];
    } cases[] = {
        /* R5G6B5 red, green, blue and white into X8R8G8B8_Z8R8G8B8 */
        { 1, 6, 0x00010004, { 0x07e0f800, 0xffff001f }, 4, 4, { 0xff0000, 0x00ff00, 0x0000ff, 0xffffff } },
        /* X8R8G8B8 into R5G6B5: 00FF0000h and 00123456h */
        { 5, 4, 0x00010002, { 0x00ff0000, 0x00123456 }, 2, 2, { 0xf800, 0x11aa }                         },
    };
    static const unsigned morton[4] = { 0, 1, 4, 5 };
    if (tnt->board != NV3_RIG_GEFORCE256)
        return; /* NV10's class */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x0000c07b, 0);

        nv4_ramht(r, H_SWIZZLED, 0x14850);
        wr(r, NV4_PRAMIN + 0x14850, 0x52);
        nv4_method(r, 2, 0, H_SWIZZLED);
        nv4_method(r, 2, 0x184, H_VRAM);
        nv4_method(r, 2, 0x300, cases[c].surface_format | (2u << 16) | (1u << 24));
        nv4_method(r, 2, 0x304, 0x8000);
        nv4_method(r, 1, 0x184, H_SWIZZLED);
        nv4_method(r, 1, 0x300, cases[c].color_format);
        nv4_method(r, 1, 0x304, 0);
        nv4_method(r, 1, 0x308, cases[c].size);
        nv4_method(r, 1, 0x30c, 4u << 16);
        nv4_method(r, 1, 0x310, 0x00010000);
        nv4_method(r, 1, 0x400, cases[c].texels[0]);
        nv4_method(r, 1, 0x404, cases[c].texels[1]);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "format %u into %u: CACHE1 PUT %03x GET %03x", cases[c].color_format,
              cases[c].surface_format, rd(r, 0x3210), rd(r, 0x3270));
        for (unsigned i = 0; i < cases[c].count; i++) {
            const uint32_t at  = 0x8000 + morton[i] * cases[c].bytes;
            const uint32_t got = cases[c].bytes == 4 ? vram32(r, at) & 0xffffff : vram16_at(r, at);
            CHECK(got == cases[c].want[i], "format %u into %u: texel %u %08x, not %08x", cases[c].color_format,
                  cases[c].surface_format, i, got, cases[c].want[i]);
        }
        nv3_rig_destroy(r);
    }
}

/* The surface classes set where later drawing goes and the swizzled surface of a texture upload (52h); what is
   already held drew with its own surfaces, so on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_surfaces(void)
{
    static const uint32_t swizzled[][2] = {
        { 0x184, H_VRAM     },
        { 0x300, 0x04040004 },
        { 0x304, 0x8000     }
    };
    static const uint32_t surfaces[][2] = {
        { 0x184, H_VRAM     },
        { 0x300, 0x00000103 },
        { 0x304, 0x00400040 },
        { 0x308, 0x00800080 },
        { 0x30c, 0x4000     }
    };
    nv3_rig_t *r = nv4_held_setup(0x52, 0);
    uint32_t   gave_back;

    if (!r)
        return;
    CHECK(nv4_held_through(r, swizzled, 3, &gave_back), "class 52: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
    r = nv4_held_setup(0x53, 0);
    CHECK(nv4_held_through(r, surfaces, 5, &gave_back), "class 53: method %03x gave VRAM back", gave_back);
    nv3_rig_destroy(r);
}

/* The context classes (ROP 43h, patterns 44h and 18h, chroma key 57h, beta 72h) set state later drawing combines
   with; on a host GPU none of their methods needs VRAM back. */
static void
test_3d_held_across_contexts(void)
{
    static const struct {
        uint32_t word0, word1;
        unsigned count;
        uint32_t methods[6][2];
    } contexts[] = {
        { 0x43, 0, 1, { { 0x300, 0xcc } }                                                                                      },
        { 0x44, 2, 6, { { 0x300, 3 }, { 0x304, 1 }, { 0x308, 0 }, { 0x30c, 1 }, { 0x310, 0x00ff0000 }, { 0x318, 0xaa55aa55 } } },
        { 0x18, 2, 3, { { 0x308, 0 }, { 0x314, 0x0000ff00 }, { 0x31c, 0x55aa55aa } }                                           },
        { 0x57, 0, 2, { { 0x300, 1 }, { 0x304, 0x00123456 } }                                                                  },
        { 0x72, 0, 1, { { 0x300, 0x7f7f7f7f } }                                                                                },
    };

    for (unsigned c = 0; c < sizeof(contexts) / sizeof(contexts[0]); c++) {
        nv3_rig_t *r = nv4_held_setup(contexts[c].word0, contexts[c].word1);
        uint32_t   gave_back;

        if (!r)
            return;
        CHECK(nv4_held_through(r, contexts[c].methods, contexts[c].count, &gave_back),
              "class %02x: method %03x gave VRAM back", contexts[c].word0, gave_back);
        nv3_rig_destroy(r);
    }
}

#define H_SYSTEM      0x1008u
#define H_IN_TRIANGLE 0x1009u
#define H_COPY_BLIT   0x100au

/* H_SYSTEM, a PCI DMA object over the first 64 KB of system memory, and the card a bus master. */
static void
nv4_system_object(nv3_rig_t *r)
{
    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
}

/* nv4_held_setup's channel with an M2MF object (class 39h) on subchannel 3, a DMA object over the first 64 KB of
   system memory and one whose bytes start at row 12 of the held triangle's surface (its notifier slot 1 under the
   triangle from x = 8), and the card a bus master. */
static nv3_rig_t *
nv4_held_m2mf_setup(void)
{
    nv3_rig_t *r = nv4_held_setup(0x39, 0);

    if (!r)
        return NULL;
    nv4_system_object(r);
    nv4_ramht(r, H_IN_TRIANGLE, 0x148c0);
    wr(r, NV4_PRAMIN + 0x148c0, ((12 * 128) << 20) | 0x303d); /* VRAM, linear, from row 12 */
    wr(r, NV4_PRAMIN + 0x148c4, 0xff);
    wr(r, NV4_PRAMIN + 0x148c8, 3);
    return r;
}

/* M2MF moves bytes between VRAM and system memory through gfx3d copies, and writes its notifier itself. On a host GPU
   its methods keep VRAM with the renderer: a copy out of VRAM sees the held triangle, a copy into VRAM is what a later
   blit reads, and the notifier, written after the triangle drew under it, keeps its bytes. */
static void
test_3d_held_across_m2mf(void)
{
    const uint32_t out[][2] = {
        { 0x180, H_IN_TRIANGLE     },
        { 0x184, H_VRAM            },
        { 0x188, H_SYSTEM          },
        { 0x30c, 12 * 128 + 16 * 2 },
        { 0x310, 0x100             },
        { 0x314, 128               },
        { 0x318, 128               },
        { 0x31c, 4                 },
        { 0x320, 1                 },
        { 0x324, 0x101             }
    };
    const uint32_t in[][2] = {
        { 0x180, H_IN_TRIANGLE       },
        { 0x184, H_SYSTEM            },
        { 0x188, H_VRAM              },
        { 0x30c, 0x200               },
        { 0x310, 120 * SURFACE_PITCH },
        { 0x314, 4                   },
        { 0x318, SURFACE_PITCH       },
        { 0x31c, 4                   },
        { 0x320, 1                   },
        { 0x324, 0x101               }
    };
    nv3_rig_t *r = nv4_held_m2mf_setup();
    uint32_t   gave_back;

    if (!r)
        return;
    uint8_t *system = nv3_rig_system(r);
    CHECK(nv4_held_through(r, out, sizeof(out) / sizeof(out[0]), &gave_back), "class 39 out: method %03x gave VRAM back",
          gave_back);
    nv4_method(r, 3, 0x328, 0);
    CHECK((system[0x100] | system[0x101] << 8) == 0xf800 && (system[0x102] | system[0x103] << 8) == 0xf800,
          "copied out %02x%02x %02x%02x", system[0x101], system[0x100], system[0x103], system[0x102]);
    nv3_rig_destroy(r);

    r             = nv4_held_m2mf_setup();
    system        = nv3_rig_system(r);
    system[0x200] = system[0x202] = 0x1f;
    nv4_ramht(r, H_COPY_BLIT, 0x14900);
    wr(r, NV4_PRAMIN + 0x14900, object_word(0x0101805f));
    nv4_method(r, 4, 0, H_COPY_BLIT);
    CHECK(nv4_held_through(r, in, sizeof(in) / sizeof(in[0]), &gave_back), "class 39 in: method %03x gave VRAM back",
          gave_back);
    nv4_method(r, 3, 0x328, 0);
    nv4_method(r, 4, 0x300, 0x00780000);
    nv4_method(r, 4, 0x304, 0x00790000);
    nv4_method(r, 4, 0x308, 0x00010002);
    CHECK(vram16_at(r, 121 * SURFACE_PITCH) == 0x001f && vram16_at(r, 121 * SURFACE_PITCH + 2) == 0x001f,
          "a blit of the bytes copied in reads %04x %04x", vram16_at(r, 121 * SURFACE_PITCH),
          vram16_at(r, 121 * SURFACE_PITCH + 2));
    CHECK(!vram16_at(r, 12 * 128 + 16 + 14), "notifier status %04x under the triangle", vram16_at(r, 12 * 128 + 16 + 14));
    nv3_rig_destroy(r);
}

/* NVIDIA 72.14 on XP keeps NFS III's menu textures in AGP memory and changes texture between draws. Each held draw
   samples the DMA texture it was drawn with. Before, the last texture fetched replaced it, which garbled the menus. */
static void
test_3d_held_dma_textures(void)
{
    static const float corners[2][3][2] = {
        { { 8, 8 },  { 40, 8 }, { 8, 40 }  },
        { { 48, 8 }, { 60, 8 }, { 48, 20 } }
    };
    nv3_rig_t *r      = nv4_3d_setup(0x54);
    uint8_t   *system = nv3_rig_system(r);

    if (!nv4_hold(r))
        return;
    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
    system[0x000] = 0x1f; /* R5G6B5 blue */
    system[0x001] = 0x00;
    system[0x100] = 0xe0; /* green */
    system[0x101] = 0x07;
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x308, 0x00001501); /* DMA A, R5G6B5, one level, 1x1 */
    nv4_method(r, 1, 0x310, 1);          /* decal */
    nv4_method(r, 1, 0x314, 0x00100000);
    for (unsigned t = 0; t < 2; t++) {
        nv4_method(r, 1, 0x304, t * 0x100);
        for (unsigned v = 0; v < 3; v++)
            nv4_d3d_vertex(r, v, 8, corners[t][v][0], corners[t][v][1], 0xffff0000);
        nv4_method(r, 1, 0x600, 0x210);
        CHECK(nv3_rig_holding(r), "triangle %u is not held", t);
    }
    CHECK(vram16_at(r, 12 * 128 + 12 * 2) == 0x001f && vram16_at(r, 10 * 128 + 50 * 2) == 0x07e0,
          "triangles %04x %04x", vram16_at(r, 12 * 128 + 12 * 2), vram16_at(r, 10 * 128 + 50 * 2));
    nv3_rig_destroy(r);
}

/* XP's 72.14 keeps 3DMark2000's textures in AGP memory and draws each of them many times, mostly unchanged. A DMA
   texture in system memory keeps its identity, and the renderer its copy, while its RAM reads the same: drawn again
   after another texture, it is not given to the renderer anew; rewritten, it is, and the next draw samples it as
   written. */
static void
test_3d_dma_texture_cache(void)
{
    static const float corners[4][3][2] = {
        { { 8, 8 },   { 40, 8 },  { 8, 40 }  },
        { { 48, 8 },  { 60, 8 },  { 48, 20 } },
        { { 8, 44 },  { 20, 44 }, { 8, 56 }  },
        { { 48, 44 }, { 60, 44 }, { 48, 56 } }
    };
    static const uint32_t texture[4] = { 0x200, 0x300, 0x200, 0x200 }; /* A, B, A, then A rewritten */
    static const uint16_t blue = 0x001f, green = 0x07e0, red = 0xf800;
    nv3_rig_t            *r = nv4_3d_setup(0x54);
    uint64_t              stagings[4];

    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
    nv3_rig_system_write(r, 0x200, &blue, sizeof(blue));
    nv3_rig_system_write(r, 0x300, &green, sizeof(green));
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x308, 0x00001501); /* DMA A, R5G6B5, one level, 1x1 */
    nv4_method(r, 1, 0x310, 1);          /* decal */
    nv4_method(r, 1, 0x314, 0x00100000);
    for (unsigned t = 0; t < 4; t++) {
        if (t == 3)
            nv3_rig_system_write(r, 0x200, &red, sizeof(red));
        nv4_method(r, 1, 0x304, texture[t]);
        for (unsigned v = 0; v < 3; v++)
            nv4_d3d_vertex(r, v, 8, corners[t][v][0], corners[t][v][1], 0xffff0000);
        nv4_method(r, 1, 0x600, 0x210);
        stagings[t] = nv3_rig_texture_stagings(r);
    }
    CHECK(stagings[1] > stagings[0], "the second texture was not given to the renderer");
    CHECK(stagings[2] == stagings[1], "the unchanged first texture was given to the renderer again after the second");
    CHECK(stagings[3] > stagings[2], "the rewritten texture was not given to the renderer again");
    CHECK(vram16_at(r, 12 * 128 + 12 * 2) == blue && vram16_at(r, 10 * 128 + 50 * 2) == green && vram16_at(r, 46 * 128 + 10 * 2) == blue && vram16_at(r, 46 * 128 + 50 * 2) == red,
          "triangles %04x %04x %04x %04x", vram16_at(r, 12 * 128 + 12 * 2), vram16_at(r, 10 * 128 + 50 * 2),
          vram16_at(r, 46 * 128 + 10 * 2), vram16_at(r, 46 * 128 + 50 * 2));
    nv3_rig_destroy(r);
}

/* A DMA texture in system memory is read over the bus as triangles sample it: a texel a pixel, as many bytes as the
   texture has at most, from this PCI object a PCI transaction at the AGP clock (15 ns). The 1x1 texture under the
   512-pixel triangle reads its 2 bytes in 4 clocks; a 64x64 one under an 8-pixel triangle reads 16 of its 8 KB in 7.
   Before, sampling took no bus time. */
static void
test_3d_dma_texture_bus_time(void)
{
    static const float corners[3][2] = {
        { 8,  8  },
        { 12, 8  },
        { 8,  12 }
    };
    nv3_rig_t *r = nv4_3d_setup(0x54);

    nv4_system_object(r);
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x304, 0);
    nv4_method(r, 1, 0x308, 0x00001501); /* DMA A, R5G6B5, one level, 1x1 */
    nv4_method(r, 1, 0x310, 1);          /* decal */
    const uint64_t start = nv3_rig_now(r);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    CHECK(nv3_rig_bus_free(r) == start + (3 + 1) * 15, "1x1: the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv4_method(r, 1, 0x308, 0x00661501); /* 64x64 */
    for (unsigned v = 0; v < 3; v++)
        nv4_d3d_vertex(r, v, 8, corners[v][0], corners[v][1], 0xffff0000);
    nv4_method(r, 1, 0x600, 0x210);
    CHECK(nv3_rig_bus_free(r) == start + (3 + 1 + 3 + 16 / 4) * 15, "64x64: the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* The time PGRAPH stays busy (STATUS bit 0) after class 54h's triangle on `board`, its core and memory clocks set as
   its BIOS sets them, in ns. */
static uint64_t
nv4_3d_busy_ns(nv3_rig_board_t board, uint32_t nvpll, uint32_t mpll)
{
    const tnt_board_t *saved = tnt;
    tnt                      = board == NV3_RIG_TNT2 ? &boards[1] : &boards[0];
    charging                 = 1;
    nv3_rig_t *r             = nv4_3d_setup(0x54);
    charging                 = 0;
    tnt                      = saved;
    wr(r, 0x680500, nvpll);
    wr(r, 0x680504, mpll);
    const uint64_t start = nv3_rig_now(r);
    nv4_d3d_triangle(r, 0x314, 8, 0x600);
    uint64_t now = start;
    while ((rd(r, 0x400700) & 1) && now - start < 1000000)
        nv3_rig_run_to(r, now += 10);
    nv3_rig_destroy(r);
    return now - start;
}

/* The TNT and the TNT2 draw two pixels a core clock (two pipelines), from the core clock their BIOS programs: Creative's
   TNT BIOS writes NVPLL 17809h (90 MHz) and MPLL 1A30Ah (110 MHz), ASUS's TNT2 Ultra BIOS 12502h (124.875 MHz) and
   6409h (150 MHz). The same triangle, untextured into R5G6B5 with no depth, is bound by the core: the TNT2 takes
   90/124.875 of the TNT's time. The chips have the charge off (graph_busy 0; doc/hardware/nvidia-nv5.md): the rig
   turns it on. */
static void
test_3d_busy_time(void)
{
    const uint64_t tnt_ns  = nv4_3d_busy_ns(NV3_RIG_TNT, 0x00017809, 0x0001a30a);
    const uint64_t tnt2_ns = nv4_3d_busy_ns(NV3_RIG_TNT2, 0x00012502, 0x00006409);
    const double   ratio   = (double) tnt2_ns / (double) tnt_ns;
    CHECK(tnt_ns > 1000 && tnt_ns < 10000, "the TNT's triangle kept PGRAPH busy %llu ns", (unsigned long long) tnt_ns);
    CHECK(ratio > 0.70 && ratio < 0.74, "TNT2 %llu ns against TNT %llu ns: %.3f, not 90/124.875",
          (unsigned long long) tnt2_ns, (unsigned long long) tnt_ns, ratio);
}

/* The TNT, the TNT2 and the GeForce 256 leave drawing time off (graph_busy 0; doc/hardware/nvidia-nv5.md): with it on,
   a busy PGRAPH held back only notifiers and WAIT_IDLE, so a guest queued drawing faster than the card could. On the
   GeForce 256, 3DMark2000's fill-rate test (XP, 6.50) then stopped changing for about 230 emulated s, and nouveau
   (Linux 2.6.32) at X's exit logged "PGRAPH idle timed out with status 0x00000001" and oopsed in its context switch.
   A rectangle drawn at the BIOS's clocks leaves PGRAPH_STATUS idle. */
static void
test_2d_drawing_untimed(void)
{
    nv3_rig_t *r = nv4_2d_setup(11, 0x0101804a, 0x0c01);

    wr(r, 0x680500, 0x0001a009); /* ASUS's GeForce 256 BIOS: NVPLL 120 MHz, MPLL 166 MHz */
    wr(r, 0x680504, 0x00007b0a);
    nv4_method(r, 1, 0x3fc, 0x12345678);
    nv4_method(r, 1, 0x400, 0);
    nv4_method(r, 1, 0x404, 0x00400040);
    CHECK(vram32(r, 0) == 0x12345678, "pixel %08x", vram32(r, 0));
    CHECK(rd(r, 0x400700) == 0, "PGRAPH_STATUS %08x after a 64x64 rectangle", rd(r, 0x400700));
    nv3_rig_destroy(r);
}

/* BLEND's texture map (bits 3-0) is Direct3D 5's TEXTUREMAPBLEND: 1 DECAL and 7 COPY take the texel's colour and
   alpha, 2 MODULATE multiplies the colours and takes the texel's alpha, 3 DECALALPHA blends the vertex colour towards
   the texel by its alpha and keeps the vertex alpha, 4 MODULATEALPHA multiplies both, 5 DECALMASK and 6 MODULATEMASK
   pick by the texel's mask bit and keep the vertex alpha, 8 ADD adds the colours and keeps the vertex alpha. Each case
   draws over grey with SRCALPHA/INVSRCALPHA blending, so the pixel shows the alpha too. 3DMark2000 draws its smoke
   puffs with DECAL, A4R4G4B4 texels fading in alpha over an opaque vertex colour: with the vertex alpha, each puff
   drew as an opaque square. BLEND's mask bit is the alpha MSB (A0h, as 3.68 sends it). */
static void
test_3d_texture_map(void)
{
    static const float corners[3][2] = {
        { 8,  8  },
        { 40, 8  },
        { 8,  40 }
    };
    enum { BLUE       = 0xf00f,
           CLEAR_BLUE = 0x000f }; /* A4R4G4B4 texels: opaque, alpha 0 */
    enum { RED_CLEAR = 0x00ff0000,
           RED       = 0xffff0000,
           WHITE     = 0xffffffff }; /* vertex colours */
    static const struct {
        uint32_t map;
        uint16_t texel;
        uint32_t vertex;
        uint16_t pixel; /* R5G6B5 over grey 8410h */
    } cases[] = {
        { 1, BLUE,       RED_CLEAR, 0x001f },
        { 1, CLEAR_BLUE, RED,       0x8410 }, /* DECAL: Ct, At */
        { 2, BLUE,       WHITE,     0x001f },
        { 2, CLEAR_BLUE, RED,       0x8410 }, /* MODULATE: Ct x Cv, At */
        { 3, BLUE,       RED_CLEAR, 0x8410 },
        { 3, CLEAR_BLUE, RED,       0xf800 }, /* DECALALPHA: Cv + (Ct - Cv) x At, Av */
        { 4, BLUE,       WHITE,     0x001f },
        { 4, BLUE,       RED_CLEAR, 0x8410 }, /* MODULATEALPHA: Ct x Cv, At x Av */
        { 5, BLUE,       RED,       0x001f },
        { 5, BLUE,       RED_CLEAR, 0x8410 }, /* DECALMASK, mask set: Ct, Av */
        { 5, CLEAR_BLUE, RED,       0xf800 }, /* mask clear: Cv */
        { 6, BLUE,       WHITE,     0x001f },
        { 6, BLUE,       RED_CLEAR, 0x8410 }, /* MODULATEMASK, mask set: Ct x Cv, Av */
        { 6, CLEAR_BLUE, RED,       0xf800 }, /* mask clear: Cv */
        { 7, BLUE,       RED_CLEAR, 0x001f },
        { 7, CLEAR_BLUE, RED,       0x8410 }, /* COPY: Ct, At */
        { 8, BLUE,       RED,       0xf81f },
        { 8, BLUE,       RED_CLEAR, 0x8410 }, /* ADD: Ct + Cv, Av */
        { 8, CLEAR_BLUE, RED,       0xf81f },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r      = nv4_3d_setup(0x54);
        uint8_t   *system = nv3_rig_system(r);
        uint8_t   *vram   = nv3_rig_vram(r);

        for (unsigned i = 0; i < 64 * 128; i += 2) {
            vram[i]     = 0x10; /* R5G6B5 grey */
            vram[i + 1] = 0x84;
        }
        nv3_rig_config_write(r, 0x04, 0x0007, 2);
        nv4_ramht(r, H_SYSTEM, 0x14880);
        wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
        wr(r, NV4_PRAMIN + 0x14884, 0xffff);
        wr(r, NV4_PRAMIN + 0x14888, 3);
        system[0] = cases[c].texel & 0xff;
        system[1] = cases[c].texel >> 8;
        nv4_method(r, 1, 0x184, H_SYSTEM);
        nv4_method(r, 1, 0x304, 0);
        nv4_method(r, 1, 0x308, 0x000014a1);                /* DMA A, A4R4G4B4, one level, 1x1 */
        nv4_method(r, 1, 0x310, 0x651001a0 | cases[c].map); /* alpha blend SRCALPHA/INVSRCALPHA */
        nv4_method(r, 1, 0x314, 0x00100000);
        for (unsigned v = 0; v < 3; v++)
            nv4_d3d_vertex(r, v, 8, corners[v][0], corners[v][1], cases[c].vertex);
        nv4_method(r, 1, 0x600, 0x210);
        CHECK(vram16_at(r, 12 * 128 + 12 * 2) == cases[c].pixel, "map %u, texel %04x, vertex %08x: %04x, not %04x",
              cases[c].map, cases[c].texel, cases[c].vertex, vram16_at(r, 12 * 128 + 12 * 2), cases[c].pixel);
        nv3_rig_destroy(r);
    }
}

/* The TNT family's Direct3D registers keep the bits envytools' register test finds writable (hwtest
   pgraph_state.cc, pgraph_d3d56_regs), and a write of a combiner word, CONFIG, STENCIL_FUNC, STENCIL_OP or BLEND sets
   the VALID2 bit its method sets. Before, none was mapped: they read 0. */
static void
test_3d_d3d_registers(void)
{
    static const struct {
        uint32_t reg, mask, valid2;
    } words[] = {
        { 0x400590, 0xfd1d1d1d, 1u << 28 },
        { 0x400594, 0xff1f1f1f, 1u << 27 }, /* RC_ALPHA, RC_COLOR */
        { 0x400598, 0xfd1d1d1d, 1u << 26 },
        { 0x40059c, 0xff1f1f1f, 1u << 25 },
        { 0x4005a8, 0xfffff7a6, 0        },
        { 0x4005ac, 0xfffff7a6, 0        }, /* TEX_FORMAT */
        { 0x4005b0, 0xffff9e1e, 0        },
        { 0x4005b4, 0xffff9e1e, 0        }, /* TEX_FILTER */
        { 0x4005c0, 0xffffffff, 0        },
        { 0x4005c4, 0xffffffc0, 0        }, /* TLV_XY, TLV_UV */
        { 0x4005d0, 0xffffffc0, 0        },
        { 0x4005d4, 0xffffffff, 0        }, /* TLV_Z */
        { 0x4005d8, 0xffffffff, 0        },
        { 0x4005dc, 0xffffffff, 0        }, /* TLV_COLOR, TLV_FOG_TRI_COL1 */
        { 0x4005e0, 0xffffffc0, 0        }, /* TLV_RHW */
        { 0x400818, 0xffff5fff, 1u << 17 },
        { 0x40081c, 0xfffffff1, 1u << 18 }, /* CONFIG, STENCIL_FUNC */
        { 0x400820, 0x00000fff, 1u << 19 },
        { 0x400824, 0xff1111ff, 1u << 20 }, /* STENCIL_OP, BLEND */
        { 0x400d00, 0xffffffc0, 0        },
        { 0x400d7c, 0xffffffc0, 0        }, /* VTX_U, VTX_V */
        { 0x400dbc, 0xffffffc0, 0        }, /* VTX_RHW */
    };
    if (tnt->board >= NV3_RIG_GEFORCE256)
        return;
    nv3_rig_t *r = tnt_rig();

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x400720, 0);
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        wr(r, 0x400578, 0);
        wr(r, words[i].reg, 0xffffffff);
        CHECK(rd(r, words[i].reg) == words[i].mask && rd(r, 0x400578) == words[i].valid2,
              "%06x: all ones read back %08x, not %08x; VALID2 %08x, not %08x", words[i].reg, rd(r, words[i].reg),
              words[i].mask, rd(r, 0x400578), words[i].valid2);
    }
    nv3_rig_destroy(r);
}

#define H_SOLID 0x1015u

/* NVIDIA's Direct3D drivers send a 54h or 55h state word only when it changed (nvSetDx6MultiTextureState, XP 29.57),
   while the surface (53h) and 2D methods go to other subchannels between draws. Each switch of subchannel is a
   volatile reset under DEBUG_2 bit 28, which the resource managers set, and clears MISC32_0, and a solid colour
   writes it (envytools' pgraph_volatile_reset, MthdSolidColor), where TEXTURE_OFFSET puts the offset. So the 3D
   engine keeps its own copy: the triangle takes its texel at 100h, blue, after a 53h FORMAT and, with the reset off,
   after a 5Eh COLOR of 200h, and an MMIO write of MISC32_0, as a resource manager's load, sets the copy (texel 0,
   red). Before, the draw read MISC32_0: the texel at 0 after the switch, at 200h (green) after the colour. */
static void
test_3d_d3d_state_across_subchannels(void)
{
    static const float corners[3][2] = {
        { 8,  8  },
        { 40, 8  },
        { 8,  40 }
    };
    static const struct {
        uint32_t offset;
        uint16_t texel; /* A4R4G4B4 */
    } texels[] = {
        { 0,     0xff00 },
        { 0x100, 0xf00f },
        { 0x200, 0xf0f0 }
    };
    if (tnt->board >= NV3_RIG_GEFORCE256)
        return;
    nv3_rig_t *r      = nv4_3d_setup(0x54);
    uint8_t   *system = nv3_rig_system(r);
    nv3_rig_config_write(r, 0x04, 0x0007, 2);
    nv4_ramht(r, H_SYSTEM, 0x14880);
    wr(r, NV4_PRAMIN + 0x14880, 0x0002303d); /* PCI, linear */
    wr(r, NV4_PRAMIN + 0x14884, 0xffff);
    wr(r, NV4_PRAMIN + 0x14888, 3);
    for (unsigned i = 0; i < 3; i++) {
        system[texels[i].offset]     = texels[i].texel & 0xff;
        system[texels[i].offset + 1] = texels[i].texel >> 8;
    }
    nv4_ramht(r, H_SOLID, 0x14840);
    wr(r, NV4_PRAMIN + 0x14840, object_word(0x0100005e));
    wr(r, 0x400088, rd(r, 0x400088) | 0x10000000); /* a volatile reset at each switch of subchannel */
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x304, 0x100);
    nv4_method(r, 1, 0x308, 0x000014a1); /* DMA A, A4R4G4B4, one level, 1x1 */
    nv4_method(r, 1, 0x310, 0x12000001); /* DECAL, ONE/ZERO */
    nv4_method(r, 1, 0x314, 0x00100000);

    static const char *const steps[3]  = { "53h FORMAT", "5Eh COLOR", "MMIO MISC32_0" };
    static const uint16_t    pixels[3] = { 0x001f, 0x001f, 0xf800 };
    for (unsigned step = 0; step < 3; step++) {
        if (step == 0)
            nv4_method(r, 2, 0x300, 0x00000103);
        else if (step == 1) {
            wr(r, 0x400088, rd(r, 0x400088) & ~0x10000000u); /* no reset: the colour stays in MISC32_0 */
            nv4_method(r, 3, 0, H_SOLID);
            nv4_method(r, 3, 0x304, 0x200);
        } else
            wr(r, 0x40050c, 0);
        for (unsigned v = 0; v < 3; v++)
            nv4_d3d_vertex(r, v, 8, corners[v][0], corners[v][1], 0xffff0000);
        nv4_method(r, 1, 0x600, 0x210);
        CHECK(vram16_at(r, 12 * 128 + 12 * 2) == pixels[step], "after a %s (MISC32_0 %08x): %04x, not %04x",
              steps[step], rd(r, 0x40050c), vram16_at(r, 12 * 128 + 12 * 2), pixels[step]);
    }
    nv3_rig_destroy(r);
}

/* The NV10 family's Celsius words its resource managers save and load besides the 2D ones (6.50's context save and
   load): the bundle (400E00h-400EA8h), XF mode A and B and CONFIG_C (400F40h-400F48h), and for a channel with 94h or
   95h objects PIPE 0800h, the ring of vertices, and 4400h, the current vertex (_nvHalGrInitDx5_NV10's channels). */
static const rm_range_t rm_celsius_ranges[] = {
    { 0x400e00, 0x400ea8 },
    { 0x400f40, 0x400f48 },
};

static const rm_range_t rm_d3d_pipe[] = {
    { 0x0800, 0x0bfc },
    { 0x4400, 0x447c },
};

#define RM_CELSIUS_WORDS (43 + 3 + 256 + 32)

/* The Direct3D words of the chip under test, the TNT's or the Celsius ones and the PIPE rows, out of PGRAPH
   (`load` 0) or back into it. */
static void
rm_d3d_move(nv3_rig_t *r, uint32_t *words, int load)
{
    const int         nv10   = tnt->board >= NV3_RIG_GEFORCE256;
    const unsigned    count  = nv10 ? 2 : sizeof(rm_d3d_ranges) / sizeof(rm_d3d_ranges[0]);
    const rm_range_t *ranges = nv10 ? rm_celsius_ranges : rm_d3d_ranges;
    unsigned          n      = 0;
    if (load)
        rm_load(r, ranges, count, words);
    else
        rm_unload(r, ranges, count, words);
    if (!nv10)
        return;
    n = 43 + 3;
    for (unsigned i = 0; i < 2; i++) {
        wr(r, 0x400f50, rm_d3d_pipe[i].first);
        for (uint32_t addr = rm_d3d_pipe[i].first; addr <= rm_d3d_pipe[i].last; addr += 4, n++) {
            if (load)
                wr(r, 0x400f54, words[n]);
            else
                words[n] = rd(r, 0x400f54);
        }
    }
}

/* Two channels drawing Direct3D share PGRAPH, and the resource manager's save and load of rm_2d_ranges' words and
   the Direct3D ones (the TNT's rm_d3d_ranges, the NV10 family's Celsius words and PIPE rows) keeps them apart: a
   channel's vertices and CONTROL come back with it, and its draw method draws its own triangle, red, where the other
   channel's state culls it and its vertices are green elsewhere. CONTROL lands in the TNT's CONFIG and the NV10
   family's CONFIG_A, the compares less 1. Before, the model kept the state by channel ID behind the registers, the
   switch left it as the other channel set it, and the draw drew nothing. */
static void
test_3d_d3d_state_across_switch(void)
{
    static const float own[3][2] = {
        { 8,  8  },
        { 40, 8  },
        { 8,  40 }
    };
    static const float other[3][2] = {
        { 48, 8  },
        { 60, 8  },
        { 48, 20 }
    };
    const int  nv10 = tnt->board >= NV3_RIG_GEFORCE256;
    uint32_t   saved_2d[RM_2D_WORDS], saved_d3d[RM_CELSIUS_WORDS];
    nv3_rig_t *r = nv4_3d_setup(nv10 ? 0x94 : 0x54);

    nv4_method(r, 1, 0x314, 0x40180800); /* no culling, Z and alpha compares ALWAYS, fixed-point Z */
    for (unsigned v = 0; v < 3; v++)
        nv4_d3d_vertex(r, v, 8, own[v][0], own[v][1], 0xffff0000);
    rm_2d_unload(r, saved_2d);
    rm_d3d_move(r, saved_d3d, 0);
    nv4_method(r, 1, 0x314, 0x40280800); /* the other channel's: clockwise culled */
    for (unsigned v = 0; v < 3; v++)
        nv4_d3d_vertex(r, v, 8, other[v][0], other[v][1], 0xff00ff00);
    rm_2d_load(r, saved_2d);
    rm_d3d_move(r, saved_d3d, 1);
    nv4_method(r, 1, 0x600, 0x210);
    CHECK(vram16_at(r, 12 * 128 + 12 * 2) == 0xf800 && vram16_at(r, 10 * 128 + 50 * 2) == 0,
          "the channel's triangle %04x, the other's %04x", vram16_at(r, 12 * 128 + 12 * 2),
          vram16_at(r, 10 * 128 + 50 * 2));
    CHECK(rd(r, nv10 ? 0x400e70 : 0x400818) == (nv10 ? 0x3c070700u : 0x7c180800u), "CONFIG %08x",
          rd(r, nv10 ? 0x400e70 : 0x400818));
    nv3_rig_destroy(r);
}

/* PIPE word `address`. */
static uint32_t
pipe_rd(nv3_rig_t *r, uint32_t address)
{
    wr(r, 0x400f50, address);
    return rd(r, 0x400f54);
}

/* The NV10 family runs 94h and 95h on Celsius (envytools' pgraph_class_emu_d3d56.cc): their state methods write the
   Celsius registers, packed as the bundle has them, and their vertex words the current vertex (PIPE 4400h), which a
   vertex's last word stores in its ring slot (PIPE 0800h + 40h a slot). Here 95h's: a texture 0 FORMAT (corner
   origins, A8R8G8B8, cylindrical U), texture 1's FILTER, COMBINE_COLOR(0) D3DTOP_SUBTRACT's MAP 6, BLEND, CONTROL0,
   CONTROL1 and CONTROL2, then 94h's COLOR_KEY and FORMAT with the colour key, and a 95h vertex in slot 2. Before,
   PGRAPH kept the methods' words by channel and the registers read 0. */
static void
test_3d_d3d_celsius_registers(void)
{
    static const struct {
        uint32_t method, data;
    } methods[] = {
        { 0x310, 0x395436a1 },
        { 0x31c, 0x26fe0000 },
        { 0x30c, 0x1200     },
        { 0x324, 0xc508050d },
        { 0x334, 0x80402010 },
        { 0x338, 0x651111a0 },
        { 0x33c, 0x7f747580 },
        { 0x340, 0x0fff8051 },
        { 0x344, 0x321      },
        { 0x348, 0x00336699 },
    };
    static const struct {
        uint32_t reg, expected;
    } words[] = {
        { 0x400e10, 0x39543350 }, /* TEX_FORMAT(0): bits 4 and 6 the corners, the format in 11:7 */
        { 0x400e3c, 0x26001fc0 }, /* TEX_FILTER(1): the bias in 12:5 */
        { 0x400e04, 0x1200     },
        { 0x400e1c, 0x4003ffc0 }, /* TEX_OFFSET(1), TEX_CONTROL_A(1) */
        { 0x400e48, 0x24200220 },
        { 0x400e60, 0x00000c00 }, /* RC_IN_RGB(0), RC_OUT_RGB(0) */
        { 0x400e50, 0x80402010 },
        { 0x400e54, 0x80402010 }, /* both constants */
        { 0x400e64, 0x28000000 }, /* RC_OUT_RGB(1): the mux MSB, two stages */
        { 0x400e68, 0x130e0300 },
        { 0x400e6c, 0x00001c80 }, /* the final combiner: fog, spare 0 + specular */
        { 0x400e80, 0x0000054a },
        { 0x400e7c, 0x000001e0 }, /* BLEND, CONFIG_B */
        { 0x400e70, 0x3f435480 },
        { 0x400e88, 0x14400000 }, /* CONFIG_A, RASTER */
        { 0x400e74, 0x0fff8041 },
        { 0x400e78, 0x00000321 }, /* STENCIL_A, STENCIL_B */
        { 0x400e8c, 0x00336699 }, /* FOG_COLOR */
    };
    static const uint32_t vertex[10] = { 0x41200000, 0x41a00000, 0x3f000000, 0x40000000, 0x80ff4020,
                                         0xff102030, 0x3e800000, 0x3f400000, 0x3f000000, 0x3f800000 };
    static const uint32_t ring[16]   = { 0x3f000000, 0x3f800000, 0, 0x3f800000, 0x3e800000, 0x3f400000, 0,
                                         0x3f800000, 0, 0x3f800000, 0x802040ff, 0x30201000, 0x41200000, 0x41a00000,
                                         0x3f000000, 0x40000000 };
    if (tnt->board < NV3_RIG_GEFORCE256)
        return;
    nv3_rig_t *r = nv4_3d_setup(0x95);

    for (unsigned i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
        nv4_method(r, 1, methods[i].method, methods[i].data);
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        CHECK(rd(r, words[i].reg) == words[i].expected, "%06x: %08x, not %08x", words[i].reg, rd(r, words[i].reg),
              words[i].expected);
    /* CONFIG_C: stage 0's colour word reads no TEXTURE1 (17) and complements (21); XF mode A bit 28, bit 29 clear for
       the corner origin; XF mode B bit 16, texture 1's perspective, texture 0's off for its cylindrical U */
    CHECK((rd(r, 0x400f48) & 0x00ff0000) == 0x00220000 && (rd(r, 0x400f40) & 0x30000000) == 0x10000000 && (rd(r, 0x400f44) & 0x10004) == 0x10000, "CONFIG_C %08x, XF mode A %08x, B %08x", rd(r, 0x400f48),
          rd(r, 0x400f40), rd(r, 0x400f44));
    for (unsigned word = 0; word < 10; word++)
        nv4_method(r, 1, 0x400 + 2 * 40 + 4 * word, vertex[word]);
    for (unsigned word = 0; word < 16; word++)
        CHECK(pipe_rd(r, 0x880 + 4 * word) == ring[word], "ring slot 2 word %u: %08x, not %08x", word,
              pipe_rd(r, 0x880 + 4 * word), ring[word]);
    CHECK(pipe_rd(r, 0x4400) == vertex[0] && pipe_rd(r, 0x440c) == vertex[3], "current vertex X %08x, RHW %08x",
          pipe_rd(r, 0x4400), pipe_rd(r, 0x440c));
    /* the colours as floats, a byte each (MthdEmuD3D56TlvColor, TlvFogCol1): red FFh, the fog byte FFh */
    CHECK(pipe_rd(r, 0x4410) == 0x3f800000 && pipe_rd(r, 0x442c) == 0x3f800000, "current red %08x, fog %08x",
          pipe_rd(r, 0x4410), pipe_rd(r, 0x442c));
    nv3_rig_destroy(r);

    r = nv4_3d_setup(0x94);
    nv4_method(r, 1, 0x300, 0xff00ff00);
    nv4_method(r, 1, 0x308, 0x11111565); /* DMA A, colour key, R5G6B5, one level of 2 x 2, wrap */
    CHECK(rd(r, 0x400ea0) == 0xff00ff00 && rd(r, 0x400e18) == 0x4003ffc1 && rd(r, 0x400e1c) == 0x0003ffc1,
          "94h: colour key %08x, TEX_CONTROL_A %08x %08x", rd(r, 0x400ea0), rd(r, 0x400e18), rd(r, 0x400e1c));
    CHECK(rd(r, 0x400e10) == 0x11111290 && rd(r, 0x400e14) == 0x11111290, "94h: TEX_FORMAT %08x %08x",
          rd(r, 0x400e10), rd(r, 0x400e14));
    nv3_rig_destroy(r);
}

/* PIPE 4470h-447Ch on the NV10 family, the staging words of the commands PGRAPH sends on for the legacy classes
   (envytools' pgraph_celsius_raw_icmd, celsius_pipe_junk): the last command times 4 and its word as passed on, and
   after TEXTURE_FORMAT, BLEND, CONTROL and 48h's CONFIG the XF mode words A and B (pgraph_class_emu_d3d56.cc). 95h:
   stage 1's colour passes PREVIOUS on, then stage 0's complements it (MAP 6), so COMBINE_COLOR(0) ends with RC_FINAL1
   (command 1Bh) and bit 5 set in passing, the register left 0; BLEND ends with BLEND (20h), CONTROL0 with RASTER (22h).
   94h's CONTROL ends with RASTER after STENCIL_A, 48h's CONFIG with RASTER. A vertex leaves them. Before, the words
   read 0. */
static void
test_3d_d3d_staging_words(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return;
    nv3_rig_t *r = nv4_3d_setup(0x95);
    nv4_method(r, 1, 0x330, 0x04040510);
    nv4_method(r, 1, 0x324, 0xc508050d);
    CHECK(pipe_rd(r, 0x4470) == 0x6c && pipe_rd(r, 0x4474) == 0x20 && rd(r, 0x400e6c) == 0,
          "95h COMBINE_COLOR(0): staged %08x %08x, RC_FINAL1 %08x", pipe_rd(r, 0x4470), pipe_rd(r, 0x4474),
          rd(r, 0x400e6c));
    nv4_method(r, 1, 0x338, 0x651111a0);
    CHECK(pipe_rd(r, 0x4470) == 0x80 && pipe_rd(r, 0x4474) == rd(r, 0x400e80) && pipe_rd(r, 0x4478) == rd(r, 0x400f40) && pipe_rd(r, 0x447c) == rd(r, 0x400f44), "95h BLEND: staged %08x %08x %08x %08x, BLEND %08x, XF %08x %08x",
          pipe_rd(r, 0x4470), pipe_rd(r, 0x4474), pipe_rd(r, 0x4478), pipe_rd(r, 0x447c), rd(r, 0x400e80),
          rd(r, 0x400f40), rd(r, 0x400f44));
    nv4_method(r, 1, 0x33c, 0x7f747580);
    CHECK(pipe_rd(r, 0x4470) == 0x88 && pipe_rd(r, 0x4474) == rd(r, 0x400e88) && pipe_rd(r, 0x4478) == rd(r, 0x400f40),
          "95h CONTROL0: staged %08x %08x %08x, RASTER %08x", pipe_rd(r, 0x4470), pipe_rd(r, 0x4474),
          pipe_rd(r, 0x4478), rd(r, 0x400e88));
    nv4_method(r, 1, 0x400, 0x41200000);
    CHECK(pipe_rd(r, 0x4470) == 0x88, "a vertex word leaves the staging words: %08x", pipe_rd(r, 0x4470));
    nv3_rig_destroy(r);

    r = nv4_3d_setup(0x94);
    nv4_method(r, 1, 0x314, 0x00100000);
    CHECK(pipe_rd(r, 0x4470) == 0x88 && pipe_rd(r, 0x4474) == rd(r, 0x400e88), "94h CONTROL: staged %08x %08x",
          pipe_rd(r, 0x4470), pipe_rd(r, 0x4474));
    nv3_rig_destroy(r);

    if (tnt->board == NV3_RIG_GEFORCE2)
        return; /* no 48h */
    r = d3d0_setup();
    nv4_method(r, 1, 0x314, 0x040811f0);
    CHECK(pipe_rd(r, 0x4470) == 0x88 && pipe_rd(r, 0x4474) == rd(r, 0x400e88) && pipe_rd(r, 0x447c) == rd(r, 0x400f44),
          "48h CONFIG: staged %08x %08x %08x", pipe_rd(r, 0x4470), pipe_rd(r, 0x4474), pipe_rd(r, 0x447c));
    nv3_rig_destroy(r);
}

/* nouveau's NV04 PGRAPH init never writes PGRAPH_FIFO (400720h): it takes method access as reset leaves it,
   enabled (NVIDIA's nv4ref.h). With access off at reset its kernel channel's first method waited in CACHE1 for good,
   126 methods filled the cache, and fbcon logged a GPU lockup. */
static void
test_2d_fifo_access_at_reset(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(rd(r, 0x400720) == 1, "PGRAPH_FIFO at reset %08x", rd(r, 0x400720));
    nv3_rig_destroy(r);
}

/* Whether the object on subchannel 1 raised an illegal-method error, with FIFO access off and the method taken; then
   acknowledges it as a driver does. */
static int
nv4_illegal_raised(nv3_rig_t *r)
{
    const int raised = rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x40 && rd(r, 0x400104) == tnt->error_status && rd(r, 0x400720) == 0 && rd(r, 0x3210) == rd(r, 0x3270);
    wr(r, 0x400108, rd(r, 0x400108));
    wr(r, 0x400104, rd(r, 0x400104));
    wr(r, 0x400100, rd(r, 0x400100));
    wr(r, 0x400720, 1);
    return raised;
}

/* CACHE0 holds one method that software hands to PGRAPH while it runs a software method (envytools' NV1 PFIFO). 3.68
   and 5.32 replay a method so from their PGRAPH interrupt handler, FIFO access off (9x nvcore C002593Dh, C0021F8Eh):
   GET 0, PUT 4, the channel, HASH, the subchannel's engine, DATA, METHOD, PULL0 = 1, then a poll of STATUS for EMPTY
   and PULL0 = 0. PGRAPH takes the method with FIFO access off, and checks it as any other: an illegal one raises the
   error again. Before, CACHE0 read 0 and the replay polled for good. */
static void
cache0_replay(nv3_rig_t *r, uint32_t method, uint32_t data)
{
    wr(r, 0x3070, 0);
    wr(r, 0x3010, 4);
    wr(r, 0x3004, 0);
    wr(r, 0x3058, 0x10000 | 0x147e);
    wr(r, 0x3080, 1u << 4);
    wr(r, 0x3104, data);
    wr(r, 0x3100, 1u << 13 | method);
    wr(r, 0x3050, 1);
}

static void
test_pfifo_cache0_replay(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101805e, 0x0c00);

    CHECK(rd(r, 0x3014) == 0x10, "CACHE0 STATUS at reset %08x", rd(r, 0x3014));
    nv4_method(r, 1, 0x304, 0xf800);
    nv4_method(r, 1, 0x408, 0x00010002); /* slot 1: 1x1 at (2, 1), its size replayed */
    wr(r, 0x400720, 0);
    cache0_replay(r, 0x40c, 0x00010001);
    CHECK(rd(r, 0x3014) == 0x10 && rd(r, 0x3070) == 4 && rd(r, 0x3010) == 4, "CACHE0 STATUS %08x GET %x PUT %x",
          rd(r, 0x3014), rd(r, 0x3070), rd(r, 0x3010));
    CHECK(vram16_at(r, SURFACE_PITCH + 4) == 0xf800, "replayed size: pixel %04x", vram16_at(r, SURFACE_PITCH + 4));
    CHECK(rd(r, 0x400720) == 0 && !rd(r, 0x400100), "PGRAPH_FIFO %08x, INTR %08x", rd(r, 0x400720), rd(r, 0x400100));
    wr(r, 0x3050, 0);
    cache0_replay(r, 0x480, 0);
    CHECK(rd(r, 0x3014) == 0x10, "CACHE0 STATUS after an illegal method %08x", rd(r, 0x3014));
    CHECK(nv4_illegal_raised(r), "illegal method replayed: INTR %08x NSOURCE %08x", rd(r, 0x400100), rd(r, 0x400108));
    nv3_rig_destroy(r);
}

/* The classes each chip has, from envytools' hardware tests (nv04_pgraph.cc test_invalid_class, pgraph.cc's class
   lists, pgraph_class_op.cc). The TNT alone has the patchcord operation classes 10h, 11h, 13h and 15h, and 64h-67h,
   which the TNT2 reuses for images; 67h comes back on the NV10 family. Their methods are NOP, NOTIFY and the notifier
   DMA; 200h and the next one or two (the former patchcord outputs) raise MISSING_HW (PGRAPH_INTR bit 4) with FIFO
   access off; any other method is illegal. The NV3 D3D0 class 48h is on every chip but the GeForce2 GTS; NV10's
   62h, 7Bh and 89h are on neither the TNT nor the TNT2. */
static void
test_2d_hw_class_lists(void)
{
    enum { SKIP,
           ABSENT,
           OP2,
           OP3 };
    static const struct {
        uint8_t id, kind[4]; /* TNT, TNT2, GeForce 256, GeForce2 GTS */
    } classes[] = {
        { 0x10, { OP2, ABSENT, ABSENT, ABSENT } },
        { 0x11, { OP3, ABSENT, ABSENT, ABSENT } },
        { 0x13, { OP3, ABSENT, ABSENT, ABSENT } },
        { 0x15, { OP2, ABSENT, ABSENT, ABSENT } },
        { 0x64, { OP2, SKIP, SKIP, SKIP }       },
        { 0x65, { OP2, SKIP, SKIP, SKIP }       },
        { 0x66, { OP3, SKIP, SKIP, SKIP }       },
        { 0x67, { OP3, ABSENT, SKIP, SKIP }     },
        { 0x48, { SKIP, SKIP, SKIP, ABSENT }    },
        { 0x62, { ABSENT, ABSENT, SKIP, SKIP }  },
        { 0x7b, { ABSENT, ABSENT, SKIP, SKIP }  },
        { 0x89, { ABSENT, ABSENT, SKIP, SKIP }  }
    };
    const unsigned board = tnt->board == NV3_RIG_TNT ? 0 : tnt->board == NV3_RIG_TNT2 ? 1
        : tnt->board == NV3_RIG_GEFORCE256                                            ? 2
                                                                                      : 3;

    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        const unsigned kind = classes[c].kind[board];
        if (kind == SKIP)
            continue;
        nv3_rig_t *r = nv4_2d_setup(4, classes[c].id, 0);
        if (kind == ABSENT) {
            nv4_method(r, 1, 0x104, 0);
            CHECK(nv4_illegal_raised(r), "class %02x: NOTIFY of an absent class, INTR %08x", classes[c].id, rd(r, 0x400100));
            nv3_rig_destroy(r);
            continue;
        }
        const unsigned missing = kind == OP3 ? 3 : 2;
        nv4_method(r, 1, 0x180, H_VRAM);
        CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270), "class %02x: notifier DMA, INTR %08x PUT %03x GET %03x",
              classes[c].id, rd(r, 0x400100), rd(r, 0x3210), rd(r, 0x3270));
        for (unsigned m = 0; m < missing; m++) {
            nv4_method(r, 1, 0x200 + 4 * m, 0);
            CHECK(rd(r, 0x400100) == 0x10 && !rd(r, 0x400108) && !rd(r, 0x400720) && rd(r, 0x3210) == rd(r, 0x3270),
                  "class %02x method %03x: INTR %08x NSOURCE %08x FIFO %08x", classes[c].id, 0x200 + 4 * m,
                  rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400720));
            wr(r, 0x400100, rd(r, 0x400100));
            wr(r, 0x400720, 1);
        }
        nv4_method(r, 1, 0x200 + 4 * missing, 0);
        CHECK(nv4_illegal_raised(r), "class %02x: method %03x past the missing ones", classes[c].id, 0x200 + 4 * missing);
        nv4_method(r, 1, 0x184, H_VRAM);
        CHECK(nv4_illegal_raised(r), "class %02x: method 184h", classes[c].id);
        nv3_rig_destroy(r);
    }
}

/* WAIT_FOR_IDLE (0108h) of the NV10 family's 62h, 7Bh, 88h, 89h, 8Ah and NV15's 9Fh takes any value (envytools'
   MthdSync, outside the synchronising mode of DEBUG_3 bit 12). The model took only 0, and nothing on 62h or 9Fh: the
   method stayed in CACHE1. */
static void
test_2d_wait_for_idle(void)
{
    static const uint8_t classes[] = { 0x62, 0x7b, 0x88, 0x89, 0x8a, 0x9f };

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* NV10 and later */
    for (unsigned c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
        if (classes[c] == 0x9f && tnt->board < NV3_RIG_GEFORCE2)
            continue;
        for (uint32_t value = 0; value < 2; value++) {
            nv3_rig_t *r = nv4_2d_setup(4, classes[c], 0);

            nv4_method(r, 1, 0x108, value);
            CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270), "class %02x, value %u: INTR %08x PUT %03x GET %03x",
                  classes[c], value, rd(r, 0x400100), rd(r, 0x3210), rd(r, 0x3270));
            nv3_rig_destroy(r);
        }
    }
}

/* The NV10 family's alternative class IDs (envytools' nv04_pgraph_prep_mthd and nvhw/pgraph_class.c): with DEBUG_3
   bit 16 set, 85h, 82h, 67h, 87h and 79h are the classes 56h, 62h, 63h, 89h and 7Bh, and a 2D object binds an 82h
   surface pair where it bound a 62h one. An ID the bit does not select takes no methods, as a class the chip lacks
   (inferred: envytools gives it no class behaviour, and its method tests send the selected ID). nouveau and NVIDIA's
   drivers leave the bit clear. Before, the alternative IDs were classes the model lacked, whose methods past NOTIFY
   stayed in CACHE1. */
static void
test_2d_alt_class_ids(void)
{
    static const uint8_t pairs[][2] = {
        { 0x56, 0x85 },
        { 0x62, 0x82 },
        { 0x63, 0x67 },
        { 0x89, 0x87 },
        { 0x7b, 0x79 }
    };

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* NV10 and later */
    for (unsigned alt = 0; alt < 2; alt++) {
        for (unsigned p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
            for (unsigned which = 0; which < 2; which++) {
                nv3_rig_t *r = nv4_2d_setup(4, pairs[p][which], 0);

                wr(r, 0x40008c, (alt << 16) | tnt->context_methods | tnt->operation_method);
                nv4_method(r, 1, 0x180, H_VRAM);
                if (which == alt)
                    CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270),
                          "bit 16 %u: class %02x takes its notifier DMA, INTR %08x PUT %03x GET %03x", alt,
                          pairs[p][which], rd(r, 0x400100), rd(r, 0x3210), rd(r, 0x3270));
                else
                    CHECK(nv4_illegal_raised(r), "bit 16 %u: class %02x, not selected, raises no error", alt,
                          pairs[p][which]);
                nv3_rig_destroy(r);
            }
        }
    }
    nv3_rig_t *r = nv4_2d_setup(6, 0x0000004a, 0x0e01);

    wr(r, NV4_PRAMIN + 0x14770, 0x82);
    wr(r, 0x40008c, (1u << 16) | tnt->context_methods | tnt->operation_method);
    nv4_method(r, 1, 0x198, H_SURFACE);
    CHECK(!rd(r, 0x400100) && rd(r, 0x3210) == rd(r, 0x3270) && (rd(r, NV4_PRAMIN + 0x147e0) & 0x02000000),
          "an 82h surface pair: INTR %08x PUT %03x GET %03x word A %08x", rd(r, 0x400100), rd(r, 0x3210), rd(r, 0x3270),
          rd(r, NV4_PRAMIN + 0x147e0));
    nv3_rig_destroy(r);
}

/* A class the chip does not have: envytools' hardware test (nv04_pgraph.cc, test_invalid_class) finds that any method of
   it but the bind raises an error with NSOURCE ILLEGAL_MTHD and turns PGRAPH's FIFO access off, PGRAPH_INTR bit 20 and
   NSTATUS bit 26 on the NV10 family, bit 0 and bit 14 before. Linux 2.6.32's nouveau creates class 9Fh (NV15 and later)
   on the GeForce 256; its handler, as 3.2's, logs the error and turns access back on, and PGRAPH goes on with the next
   method. Before, the method stayed in CACHE1 for good. */
static void
test_2d_absent_class(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0000009f, 0);

    nv4_method(r, 1, 0x19c, H_SURFACE);
    CHECK(rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x40 && rd(r, 0x400104) == tnt->error_status && rd(r, 0x400720) == 0,
          "INTR %08x NSOURCE %08x NSTATUS %08x FIFO %08x", rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400104),
          rd(r, 0x400720));
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x: the method was taken", rd(r, 0x3210),
          rd(r, 0x3270));
    wr(r, 0x400100, rd(r, 0x400100));
    wr(r, 0x400720, 1);
    nv4_ramht(r, 0x1004, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x43);
    nv4_method(r, 2, 0, 0x1004);
    nv4_method(r, 2, 0x300, 0x55);
    CHECK(rd(r, 0x400604) == 0x55 && rd(r, 0x3210) == rd(r, 0x3270), "after the driver's acknowledge: ROP %02x, PUT %03x GET %03x",
          rd(r, 0x400604), rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* A subchannel whose object words read 0, as after a resource manager's load of a context it cleared: class 0, which
   no chip has (envytools' test_invalid_class runs it), so NOTIFY raises ILLEGAL_MTHD and NOP is taken as by any class
   the chip lacks. Before, NOP stayed in CACHE1 with no interrupt, and 3.68's sync on it never returned. */
static void
test_2d_class_zero(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0, 0);

    nv4_method(r, 1, 0x104, 0);
    CHECK(nv4_illegal_raised(r), "NOTIFY of class 0: INTR %08x NSOURCE %08x", rd(r, 0x400100), rd(r, 0x400108));
    nv4_method(r, 1, 0x100, 0);
    CHECK(!rd(r, 0x400100) && rd(r, 0x400720) == 1 && rd(r, 0x3210) == rd(r, 0x3270),
          "NOP of class 0: INTR %08x FIFO %08x, CACHE1 PUT %03x GET %03x", rd(r, 0x400100), rd(r, 0x400720),
          rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* nouveau's NV04 EXA (Debian 7) creates NV1's beta class (12h) and sets BETA_1D31 (300h) to 7F800000h; refused, the
   method stayed in CACHE1 and its X server stopped there. */
static void
test_2d_beta1_class(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x00000012, 0);

    nv4_method(r, 1, 0x300, 0x7f800000);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x: BETA_1D31 waits", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* A bind of an object of the wrong class (envytools' hwtest nv04_pgraph_set_ctx, MthdCtxSurf2D and MthdDmaNotify):
   PGRAPH takes it as if the class were right, setting the context word's bound bit or the DMA instance. With DEBUG_3
   bit 23 (DMA_CHECK_ENABLE) set it raises ERROR with NSOURCE DATA_ERROR and NSTATUS BAD_ARGUMENT instead, with FIFO
   access off and its context cache left alone; the TNT2 has written the object's word to RAMIN first, the TNT and the
   NV10 family have not. NVIDIA's drivers set the bit (F5DE0830h on the NV10 family, FAD4FF31h on the TNT2). Before,
   such a bind stayed in CACHE1. Binds a 42h surface as the notifier and the clip, and a 3Dh DMA object as the 2D
   surface, of a class 5Ch object; the context binds where PGRAPH runs them (TNT2 under DEBUG_3 bit 29). */
static void
test_2d_wrong_class_binds(void)
{
    static const struct {
        uint32_t method, handle;
        unsigned word;
        uint32_t mask, bound;
        int      context;
    } binds[] = {
        { 0x180, H_SURFACE, 1, 0xffff0000u, 0x14770u << 12, 0 }, /* notifier: instance 1477h */
        { 0x184, H_SURFACE, 0, 1u << 13,    1u << 13,       1 }, /* clip */
        { 0x198, H_VRAM,    0, 1u << 25,    1u << 25,       1 }  /* 2D surface */
    };

    for (unsigned b = 0; b < sizeof(binds) / sizeof(binds[0]); b++)
        for (unsigned check = 0; check < 2; check++) {
            const uint32_t runs   = tnt->context_methods;
            const int      stored = !check || tnt->board == NV3_RIG_TNT2;
            nv3_rig_t     *r;

            if (binds[b].context && !tnt->context_methods)
                continue;                            /* the TNT raises context binds as software methods */
            r = nv4_2d_setup(1, 0x0001805c, 0x0c00); /* no 2D surface bound yet */
            wr(r, 0x40008c, (check ? 1u << 23 : 0) | runs);
            nv4_method(r, 1, binds[b].method, binds[b].handle);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270), "bind %03x, check %u: CACHE1 PUT %03x GET %03x", binds[b].method,
                  check, rd(r, 0x3210), rd(r, 0x3270));
            CHECK((rd(r, NV4_PRAMIN + 0x147e0 + 4 * binds[b].word) & binds[b].mask) == (stored ? binds[b].bound : 0),
                  "bind %03x, check %u: object word %u %08x", binds[b].method, check, binds[b].word,
                  rd(r, NV4_PRAMIN + 0x147e0 + 4 * binds[b].word));
            if (check)
                CHECK((rd(r, 0x400100) & tnt->error_intr) && (rd(r, 0x400108) & 2) && (rd(r, 0x400104) & tnt->error_status >> 1) && !rd(r, 0x400720),
                      "bind %03x: INTR %08x NSOURCE %08x NSTATUS %08x access %u", binds[b].method, rd(r, 0x400100),
                      rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400720));
            else
                CHECK(!rd(r, 0x400100), "bind %03x: INTR %08x", binds[b].method, rd(r, 0x400100));
            nv3_rig_destroy(r);
        }
}

/* A method a class lacks raises the illegal-method error: ERROR on the NV10 family, NOTIFY on the TNT's, with NSOURCE
   ILLEGAL_MTHD and NSTATUS PROTECTION_FAULT, and FIFO access off; the method is taken (envytools' hwtest
   ClassInvalidTests: every method below 2000h but 0 and those the class's method tests list). The NV1 input slots
   at 200h raise MISSING_HW instead (MthdMissing). PM_TRIGGER (140h), a method of every NV10-family class, raises the
   illegal-method error unless DEBUG_3 bit 15 is set (MthdPmTrigger). Celsius's 72Ch-734h, which NVIDIA's NV10 drivers
   complete as software methods, are no methods of the class either. Before, methods the model lacked stayed in
   CACHE1, and 72Ch raised NOTIFY. */
static void
test_2d_invalid_methods(void)
{
    enum { TAKEN,
           ILLEGAL,
           MISSING };
    const int      nv10    = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t celsius = tnt->board == NV3_RIG_GEFORCE2 ? 0x96 : 0x56;
    const struct {
        uint32_t object, method, debug_3;
        int      expect;
    } cases[] = {
        { 0x0101805c, 0x308,  0,        ILLEGAL                  }, /* 5Ch: between COLOR and the vertices */
        { 0x0101805c, 0x200,  0,        MISSING                  },
        { 0x0101805c, 0x140,  0,        ILLEGAL                  },
        { 0x0101805c, 0x140,  1u << 15, nv10 ? TAKEN : ILLEGAL   },
        { 0x0101805c, 0x10c,  0,        nv10 ? ILLEGAL : MISSING }, /* PATCH: the TNT family's */
        { 0x00000043, 0x304,  0,        ILLEGAL                  }, /* ROP: 300h alone */
        { 0x00000043, 0x184,  0,        ILLEGAL                  },
        { 0x00000042, 0x2fc,  0,        MISSING                  }, /* 2D surface: 200h-2FCh */
        { celsius,    0x72c,  0,        nv10 ? ILLEGAL : TAKEN   },
        { celsius,    0x1638, 0,        nv10 ? ILLEGAL : TAKEN   },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if ((cases[c].object & 0xff) == celsius && !nv10)
            continue; /* no Celsius */
        nv3_rig_t  *r    = nv4_2d_setup(4, cases[c].object, 0);
        const char *what = cases[c].expect == TAKEN ? "taken" : cases[c].expect == ILLEGAL ? "illegal"
                                                                                           : "missing";

        wr(r, 0x40008c, rd(r, 0x40008c) | cases[c].debug_3);
        /* PFIFO looks the data of methods 180h-1FCh up in RAMHT */
        nv4_method(r, 1, cases[c].method, (cases[c].method & 0x1f80) == 0x180 ? H_SURFACE : 0);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%02x:%04x: CACHE1 PUT %03x GET %03x", cases[c].object & 0xff,
              cases[c].method, rd(r, 0x3210), rd(r, 0x3270));
        if (cases[c].expect == ILLEGAL) {
            CHECK(rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x40 && (rd(r, 0x400104) & tnt->error_status) && !rd(r, 0x400720),
                  "%02x:%04x %s: INTR %08x NSOURCE %08x NSTATUS %08x access %u", cases[c].object & 0xff,
                  cases[c].method, what, rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400720));
            /* Acknowledging the error bit clears NSOURCE and NSTATUS, so the next error does not add to them. */
            wr(r, 0x400100, tnt->error_intr);
            CHECK(!rd(r, 0x400100) && !rd(r, 0x400108) && !rd(r, 0x400104),
                  "%02x:%04x acknowledged: INTR %08x NSOURCE %08x NSTATUS %08x", cases[c].object & 0xff,
                  cases[c].method, rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400104));
        } else if (cases[c].expect == MISSING)
            CHECK(rd(r, 0x400100) == 0x10 && !rd(r, 0x400108) && !rd(r, 0x400720),
                  "%02x:%04x %s: INTR %08x NSOURCE %08x access %u", cases[c].object & 0xff, cases[c].method, what,
                  rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400720));
        else
            CHECK(!rd(r, 0x400100) && rd(r, 0x400720), "%02x:%04x %s: INTR %08x access %u", cases[c].object & 0xff,
                  cases[c].method, what, rd(r, 0x400100), rd(r, 0x400720));
        nv3_rig_destroy(r);
    }
}

/* NOTIFY (104h, envytools' hwtest MthdNotify) never waits. A value above 1 is a data error: with DEBUG_3 bit 20 set it
   raises DATA_ERROR (NSTATUS BAD_ARGUMENT) and leaves the notifier alone; without, the TNT family arms it by bit 0 and
   the NV10 family by bits 1:0, below 2 alone. A NOTIFY while one is armed raises DOUBLE_NOTIFY (NSTATUS STATE_IN_USE)
   whatever DEBUG_3 says. Without a notifier DMA object it raises STATE_INVALID (NSTATUS INVALID_STATE) under DEBUG_3
   bit 28 on the TNT family or 24 on the NV10 family, and arms it all the same. Each error turns FIFO access off; the
   method is taken. Before, all three stayed in CACHE1. */
static void
test_2d_notify_errors(void)
{
    enum { NONE,
           DATA,
           DOUBLE,
           STATE };
    const int      nv10     = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t notify   = nv10 ? 0x400718 : 0x400714;
    const unsigned shift    = nv10 ? 12 : 0;
    const uint32_t checks[] = { 0, 1u << 20, 0, nv10 ? 1u << 24 : 1u << 28 }; /* DEBUG_3 bits, by error */
    const struct {
        uint32_t    dma, data;
        int         twice, checked, error, armed;
        const char *what;
    } cases[] = {
        { 0x14730000, 2, 0, 1, DATA,   0,     "NOTIFY 2, data checks"                 },
        { 0x14730000, 2, 0, 0, NONE,   !nv10, "NOTIFY 2"                              }, /* bit 0 clear arms the TNT's; bits 1:0 = 2 not the NV10's */
        { 0x14730000, 0, 1, 0, DOUBLE, 1,     "NOTIFY twice"                          },
        { 0,          0, 0, 1, STATE,  1,     "NOTIFY with no notifier, state checks" },
        { 0,          0, 0, 0, NONE,   1,     "NOTIFY with no notifier"               },
    };
    static const uint32_t nsource[] = { 0, 0x2, 0x1000, 0x800 };
    static const uint32_t nstatus[] = { 0, 0x2000, 0x800, 0x1000 };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r     = nv4_2d_setup(4, 0x0101805c, cases[c].dma);
        const int  error = cases[c].error;

        if (cases[c].checked)
            wr(r, 0x40008c, rd(r, 0x40008c) | checks[error]);
        if (cases[c].twice)
            nv4_method(r, 1, 0x104, cases[c].data);
        nv4_method(r, 1, 0x104, cases[c].data);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%s: CACHE1 PUT %03x GET %03x", cases[c].what, rd(r, 0x3210),
              rd(r, 0x3270));
        if (error == NONE)
            CHECK(!rd(r, 0x400100) && rd(r, 0x400720), "%s: INTR %08x access %u", cases[c].what, rd(r, 0x400100),
                  rd(r, 0x400720));
        else
            CHECK(rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == nsource[error] && rd(r, 0x400104) == nstatus[error] << shift && !rd(r, 0x400720),
                  "%s: INTR %08x NSOURCE %08x NSTATUS %08x access %u", cases[c].what, rd(r, 0x400100),
                  rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400720));
        CHECK(((rd(r, notify) >> 16) & 1) == (uint32_t) cases[c].armed, "%s: NOTIFY %08x", cases[c].what,
              rd(r, notify));
        nv3_rig_destroy(r);
    }
}

/* A notifier armed without a notifier DMA object (NOTIFY with DEBUG_3's state check clear) completes at the next
   method like any other: the notifier is disarmed and WRITE_AND_AWAKEN raises NOTIFY with NSOURCE NOTIFICATION, but
   no record is written, as there is nowhere to write it. envytools leaves a completion with no object untested; this
   is the model's choice. Before, the next method stayed in CACHE1. */
static void
test_2d_notify_without_object(void)
{
    const uint32_t notify = tnt->board >= NV3_RIG_GEFORCE256 ? 0x400718 : 0x400714;
    nv3_rig_t     *r      = nv4_2d_setup(4, 0x0101805c, 0);

    nv4_method(r, 1, 0x104, 1);
    nv4_method(r, 1, 0x100, 0);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    CHECK(rd(r, 0x400100) == 1 && rd(r, 0x400108) == 1, "INTR %08x NSOURCE %08x", rd(r, 0x400100), rd(r, 0x400108));
    CHECK(!(rd(r, notify) & 0x10000), "NOTIFY %08x", rd(r, notify));
    nv3_rig_destroy(r);
}

/* A fresh object of class `cls`, its second word `word1`, on subchannel 1, DEBUG_3 `checks` added; `method` sent with
   `data` and taken. */
static nv3_rig_t *
ctx_object_method(uint32_t cls, uint32_t word1, uint32_t checks, uint32_t method, uint32_t data)
{
    nv3_rig_t *r = nv4_2d_setup(4, cls, word1);

    wr(r, 0x40008c, rd(r, 0x40008c) | checks);
    nv4_method(r, 1, method, data);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%02x:%03x %08x: CACHE1 PUT %03x GET %03x", cls, method, data,
          rd(r, 0x3210), rd(r, 0x3270));
    return r;
}

/* The chroma and pattern objects' methods never wait (envytools' MthdCtxFormat, MthdBitmapFormat, MthdPatternShape,
   MthdPatternSelect, MthdPatternBitmap, MthdChroma and nv04_pgraph_expand_nv01_ctx_color). A value a method does not
   take is a data error, DATA_ERROR under DEBUG_3 bit 20, and is taken all the same: FORMAT (300h) stores the format
   its low two bits select, 0 the invalid one, and sets its valid bit (17 on 57h, 20 on 44h) unless it raised; the
   bitmap format (304h) stores nothing then. The NV1 classes 17h and 18h select X16A8Y8 with 1, and widen their colours
   by the object's format; with none a colour is a state error (STATE_INVALID under DEBUG_3 bit 28, 24 on the NV10
   family) and stays as it is. A pattern bitmap reverses each byte's bits for bitmap format 1 alone. Before, a value
   the model did not take stayed in CACHE1, and class 17h took no methods at all. */
static void
test_2d_context_object_formats(void)
{
    const int      nv10  = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t valid = nv10 ? 0x400714 : 0x400710;
    const uint32_t state = nv10 ? 1u << 24 : 1u << 28;
    const uint32_t data  = 1u << 20;
    const struct {
        uint32_t    cls, word1, checks, method, data;
        uint32_t    nsource, mask, word, valid_bit;
        int         valid_set;
        const char *what;
    } cases[] = {
        { 0x44, 0, data,  0x300, 0,      2,     0x3f00, 0,      1u << 20, 0, "44h FORMAT 0"                   },
        { 0x44, 0, 0,     0x300, 5,      0,     0x3f00, 0x0b00, 1u << 20, 1, "44h FORMAT 5"                   },
        { 0x18, 0, 0,     0x300, 1,      0,     0x3f00, 0x0200, 0,        0, "18h FORMAT 1"                   },
        { 0x57, 0, data,  0x300, 7,      2,     0x3f00, 0x0d00, 1u << 17, 0, "57h FORMAT 7"                   },
        { 0x17, 0, 0,     0x300, 1,      0,     0x3f00, 0x0200, 0,        0, "17h FORMAT 1"                   },
        { 0x44, 0, data,  0x304, 3,      2,     3,      0,      1u << 21, 0, "44h bitmap format 3"            },
        { 0x44, 0, 0,     0x304, 3,      0,     3,      3,      1u << 21, 1, "44h bitmap format 3, no checks" },
        { 0x44, 0, data,  0x30c, 3,      2,     0,      0,      1u << 22, 0, "44h select 3"                   },
        { 0x17, 0, state, 0x304, 0x1234, 0x800, 0,      0,      1u << 16, 0, "17h chroma, no format"          },
        { 0x18, 0, state, 0x318, 0x01,   0x800, 0,      0,      1u << 26, 1, "18h bitmap, no bitmap format"   },
        { 0x44, 0, 0,     0x318, 0x01,   0,     0,      0,      0,        0, "44h bitmap, no bitmap format"   },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = ctx_object_method(cases[c].cls, cases[c].word1, cases[c].checks, cases[c].method, cases[c].data);

        CHECK(rd(r, 0x400108) == cases[c].nsource && (rd(r, 0x400720) == !cases[c].nsource),
              "%s: NSOURCE %08x access %u", cases[c].what, rd(r, 0x400108), rd(r, 0x400720));
        CHECK((rd(r, NV4_PRAMIN + 0x147e4) & cases[c].mask) == cases[c].word, "%s: word 1 %08x", cases[c].what,
              rd(r, NV4_PRAMIN + 0x147e4));
        if (cases[c].valid_bit)
            CHECK(!!(rd(r, valid) & cases[c].valid_bit) == cases[c].valid_set, "%s: valid %08x", cases[c].what,
                  rd(r, valid));
        nv3_rig_destroy(r);
    }

    /* the NV1 classes' colours, widened by the object's format */
    nv3_rig_t *r = ctx_object_method(0x17, 0x0200, 0, 0x304, 0x1234); /* X16A8Y8 */
    CHECK(rd(r, 0x400814) == 0x12343434 && (rd(r, valid) & 1u << 16) && (rd(r, 0x400830) >> 24) == 2,
          "17h chroma X16A8Y8: %08x valid %08x formats %08x", rd(r, 0x400814), rd(r, valid), rd(r, 0x400830));
    nv3_rig_destroy(r);
    r = ctx_object_method(0x18, 0x0800, 0, 0x314, 0x8000 | 31 << 10 | 1 << 5 | 2); /* X16A1R5G5B5 */
    CHECK(rd(r, 0x400804) == 0xfff80810 && (rd(r, valid) & 1u << 25) && ((rd(r, 0x400830) >> 16) & 0xff) == 8,
          "18h colour 1 X16A1R5G5B5: %08x valid %08x formats %08x", rd(r, 0x400804), rd(r, valid), rd(r, 0x400830));
    nv3_rig_destroy(r);
    r = ctx_object_method(0x44, 1, 0, 0x318, 0x01); /* CGA6: each byte's bits reversed */
    CHECK(rd(r, 0x400808) == 0x80, "44h bitmap, CGA6 order: %08x", rd(r, 0x400808));
    nv3_rig_destroy(r);
}

/* DEBUG_3 bit 21 DATA_CHECK_FORCE_FAIL fails the data check of every method but the bind (0000h): with bit 20 set a
   valid value raises DATA_ERROR, and a method that checks its value stores nothing (envytools' hwtest
   MthdTest::mutate). Bit 21 alone raises nothing. Before, the bit was kept and did nothing. */
static void
test_2d_data_force_fail(void)
{
    const uint32_t valid = tnt->board >= NV3_RIG_GEFORCE256 ? 0x400714 : 0x400710;
    nv3_rig_t     *r     = ctx_object_method(0x44, 0, 3u << 20, 0x300, 1);

    CHECK(rd(r, 0x400108) == 2 && !rd(r, 0x400720) && !(rd(r, valid) & 1u << 20),
          "44h FORMAT 1, bits 20 and 21: NSOURCE %08x access %u valid %08x", rd(r, 0x400108), rd(r, 0x400720),
          rd(r, valid));
    nv3_rig_destroy(r);
    r = ctx_object_method(0x44, 0, 1u << 21, 0x300, 1);
    CHECK(!rd(r, 0x400108) && (rd(r, valid) & 1u << 20), "44h FORMAT 1, bit 21 alone: NSOURCE %08x valid %08x",
          rd(r, 0x400108), rd(r, valid));
    nv3_rig_destroy(r);
    r = ctx_object_method(0x44, 0, 3u << 20, 0, H_DRAW);
    CHECK(!rd(r, 0x400108) && rd(r, 0x400720), "bind, bits 20 and 21: NSOURCE %08x access %u", rd(r, 0x400108),
          rd(r, 0x400720));
    nv3_rig_destroy(r);
}

/* The NV10 family's TRAPPED_DATA_HIGH (40070Ch) takes FFINTFC_ST2_DH (40076Ch) at each method, as TRAPPED_DATA takes
   the method's data (envytools' hwtest nv04_pgraph_mthd: trap_data[1] = fifo_data_st2[1]). Before, it read 0. */
static void
test_2d_trapped_data_high(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return;
    nv3_rig_t *r = nv4_2d_setup(4, 0x44, 0);

    wr(r, 0x40076c, 0x12345678);
    nv4_method(r, 1, 0x300, 1);
    wr(r, 0x40076c, 0x9abcdef0);
    CHECK(rd(r, 0x400708) == 1 && rd(r, 0x40070c) == 0x12345678, "TRAPPED_DATA %08x, TRAPPED_DATA_HIGH %08x",
          rd(r, 0x400708), rd(r, 0x40070c));
    nv3_rig_destroy(r);
}

/* The drawing classes' format methods never wait either (envytools' MthdSolidFormat, MthdBitmapFormat, MthdIfcFormat,
   MthdIndexFormat and MthdSifmFormat). A value outside the class's range is a data error, and its low bits select the
   format all the same: four on the solid and GDI classes, three on the images, three on the TNT's scaled images and four
   on the GeForce's, a code without a format giving the invalid one. 4Bh keeps NV1's table (1 X24Y8, 4 X16Y16), and on
   the TNT2 4Ah's FORMAT also writes the low byte of the context formats. Before, a value the model did not take stayed
   in CACHE1, and 4Bh's 1 gave X16R5G6B5. */
static void
test_2d_format_methods(void)
{
    enum { TNT  = 1,
           TNT2 = 2,
           NV10 = 0xc,
           ALL  = 0xf };
    const unsigned board = 1u << (tnt->board - NV3_RIG_TNT);
    const uint32_t data  = 1u << 20;
    const struct {
        uint32_t    cls, word1, checks, method, data;
        uint32_t    nsource, mask, word;
        unsigned    boards;
        const char *what;
    } cases[] = {
        { 0x4a, 0, 0,    0x300, 1,    0, 0x3f00, 0x0c00, ALL,        "4Ah FORMAT 1"                   },
        { 0x4a, 0, data, 0x300, 4,    2, 0x3f00, 0,      ALL,        "4Ah FORMAT 4"                   },
        { 0x4b, 0, 0,    0x300, 1,    0, 0x3f00, 0x0300, ALL,        "4Bh FORMAT 1"                   },
        { 0x4b, 0, data, 0x300, 4,    2, 0x3f00, 0x1100, ALL,        "4Bh FORMAT 4"                   },
        { 0x5c, 0, data, 0x300, 0x13, 2, 0x3f00, 0x0e00, ALL,        "5Ch FORMAT 13h"                 },
        { 0x4a, 2, data, 0x304, 0,    2, 3,      2,      ALL,        "4Ah bitmap format 0"            },
        { 0x4a, 2, 0,    0x304, 5,    0, 3,      1,      ALL,        "4Ah bitmap format 5, no checks" },
        { 0x61, 0, data, 0x300, 6,    2, 0x3f00, 0,      ALL,        "61h FORMAT 6"                   },
        { 0x61, 0, data, 0x300, 0xd,  2, 0x3f00, 0x0e00, ALL,        "61h FORMAT 0Dh"                 },
        { 0x60, 0, 0,    0x3e8, 1,    0, 0x3f00, 0x0a00, ALL,        "60h FORMAT 1"                   },
        { 0x60, 0, data, 0x3ec, 3,    2, 0,      0,      ALL,        "60h index format 3"             },
        { 0x7b, 0, 0,    0x300, 5,    0, 0x3f00, 0x0e00, NV10,       "7Bh FORMAT 5"                   },
        { 0x77, 0, data, 0x300, 8,    2, 0x3f00, 0,      TNT | TNT2, "77h FORMAT 8, TNT"              },
        { 0x77, 0, data, 0x300, 8,    2, 0x3f00, 0x0100, NV10,       "77h FORMAT 8, GeForce"          },
        { 0x89, 0, 0,    0x300, 9,    0, 0x3f00, 0x1500, NV10,       "89h FORMAT 9"                   },
        { 0x89, 0, data, 0x300, 0xa,  2, 0x3f00, 0,      NV10,       "89h FORMAT 0Ah"                 },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (!(cases[c].boards & board))
            continue;
        nv3_rig_t *r = ctx_object_method(cases[c].cls, cases[c].word1, cases[c].checks, cases[c].method, cases[c].data);

        CHECK(rd(r, 0x400108) == cases[c].nsource && (rd(r, 0x400720) == !cases[c].nsource),
              "%s: NSOURCE %08x access %u", cases[c].what, rd(r, 0x400108), rd(r, 0x400720));
        CHECK((rd(r, NV4_PRAMIN + 0x147e4) & cases[c].mask) == cases[c].word, "%s: word 1 %08x", cases[c].what,
              rd(r, NV4_PRAMIN + 0x147e4));
        nv3_rig_destroy(r);
    }

    nv3_rig_t *r = ctx_object_method(0x4a, 0, 0, 0x300, 1);
    CHECK((rd(r, 0x400830) & 0xff) == (board == TNT2 ? 0x0c : 0), "4Ah FORMAT 1: formats %08x", rd(r, 0x400830));
    nv3_rig_destroy(r);
}

/* A draw an object sends before it has a destination surface bound and set up, a format or a bitmap format is taken and
   draws nothing: envytools leaves such draws untested ("XXX test me"), and NVIDIA's drivers set the state first. On
   the TNT and TNT2 an object without word A bit 24 ("no surface") lacks PATCH_VALID and raises PATCH_EXCEPTION as well
   (test_2d_patch_exception). Before, each stayed in CACHE1. */
static void
test_2d_draws_without_state(void)
{
    const int nv10 = tnt->board >= NV3_RIG_GEFORCE256;
    const struct {
        uint32_t    word0, word1;
        uint32_t    methods[4][2];
        const char *what;
    } cases[] = {
        { 0x0001805e, 0x0c00, { { 0x304, 0xf800 }, { 0x400, 0 }, { 0x404, 0x00010001 } },                        "5Eh, no surface"       },
        { 0x0101805e, 0,      { { 0x304, 0xf800 }, { 0x400, 0 }, { 0x404, 0x00010001 } },                        "5Eh, no format"        },
        { 0x0101805c, 0,      { { 0x304, 0xf800 }, { 0x400, 0 }, { 0x404, 0x00000004 } },                        "5Ch, no format"        },
        { 0x0001804a, 0x0c01, { { 0x3fc, 0xf800 }, { 0x400, 0 }, { 0x404, 0x00010001 } },                        "4Ah, no surface"       },
        { 0x0101804a, 0x0c00, { { 0x7f4, 0 }, { 0x7f8, 0x00010020 }, { 0x7fc, 0 }, { 0x800, 0xffffffff } },      "4Ah, no bitmap format" },
        { 0x00018061, 0x0a00, { { 0x304, 0 }, { 0x308, 0x00010001 }, { 0x30c, 0x00010001 }, { 0x400, 0xf800 } }, "61h, no surface"       },
        { 0x00018060, 0x0a00, { { 0x3f4, 0 }, { 0x3f8, 0x00010001 }, { 0x3fc, 0x00010001 }, { 0x400, 0 } },      "60h, no surface"       },
        { 0x00018076, 0x0a00, { { 0x400, 0xf800 } },                                                             "76h, no surface"       },
        { 0x0001805f, 0,      { { 0x300, 0 }, { 0x304, 0x00010001 }, { 0x308, 0x00010001 } },                    "5Fh, no surfaces"      },
        { 0x00018077, 0x0a00, { { 0x40c, 0 } },                                                                  "77h, no surface"       },
        { 0x0001807b, 0x0a00, { { 0x400, 0xf800 }, { 0x404, 0xf800 } },                                          "7Bh, no surface"       },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if ((cases[c].word0 & 0xff) == 0x7b && !nv10)
            continue;
        nv3_rig_t *r = nv4_2d_setup(4, cases[c].word0, cases[c].word1);

        for (unsigned m = 0; m < 4 && cases[c].methods[m][0]; m++)
            nv4_method(r, 1, cases[c].methods[m][0], cases[c].methods[m][1]);
        const int patch = !nv10 && !(cases[c].word0 & 0x01000000);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400100) == (patch ? 1u : 0u) && rd(r, 0x400108) == (patch ? 0x400u : 0u),
              "%s: CACHE1 PUT %03x GET %03x, INTR %08x NSOURCE %08x", cases[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400100), rd(r, 0x400108));
        CHECK(!vram16_at(r, 0) && !vram16_at(r, SURFACE_PITCH + 2), "%s: pixels %04x %04x", cases[c].what,
              vram16_at(r, 0), vram16_at(r, SURFACE_PITCH + 2));
        nv3_rig_destroy(r);
    }
}

/* An NV10-family object's word 3 (TRAPS, CTX_SWITCH_T at 40015Ch) holds a trap bit for each method of its class that
   has one (envytools' hwtest: each method test's trapbit, checked in MthdTest::mutate): a method whose bit is set raises
   MISSING_HW (PGRAPH_INTR bit 4) with FIFO access off and does not run, NSOURCE clear. On 5Ch, COLOR (304h) has bit
   10, the line's first vertex (400h, 8 apart) bit 11 and its second (404h) bit 12; NOP has none. The TNT's objects
   have no word 3. Before, the word was loaded and saved but never checked. */
static void
test_2d_trapped_method(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x5c, 0);

    wr(r, NV4_PRAMIN + 0x147ec, 1u << 10 | 1u << 12);
    nv4_method(r, 1, 0, H_DRAW);
    const uint32_t color = rd(r, 0x40050c);
    nv4_method(r, 1, 0x304, color ^ 0x123456);
    if (tnt->board < NV3_RIG_GEFORCE256) {
        CHECK(!rd(r, 0x400100) && rd(r, 0x40050c) == (color ^ 0x123456), "TNT COLOR: INTR %08x, colour %08x",
              rd(r, 0x400100), rd(r, 0x40050c));
        nv3_rig_destroy(r);
        return;
    }
    CHECK(rd(r, 0x400100) == 0x10 && !rd(r, 0x400108) && !rd(r, 0x400720) && rd(r, 0x3210) == rd(r, 0x3270),
          "COLOR with its trap bit: INTR %08x NSOURCE %08x FIFO %08x", rd(r, 0x400100), rd(r, 0x400108),
          rd(r, 0x400720));
    CHECK(rd(r, 0x40050c) == color, "COLOR with its trap bit ran: colour %08x, was %08x", rd(r, 0x40050c), color);
    CHECK((rd(r, 0x400704) & 0x1ffc) == 0x304 && rd(r, 0x400708) == (color ^ 0x123456),
          "trapped address %08x, data %08x", rd(r, 0x400704), rd(r, 0x400708));
    wr(r, 0x400100, 0x10);
    wr(r, 0x400720, 1);
    static const struct {
        uint32_t method;
        int      trapped;
    } methods[] = {
        { 0x408, 0 },
        { 0x40c, 1 },
        { 0x47c, 1 },
        { 0x478, 0 },
        { 0x100, 0 },
        { 0x300, 0 }
    };
    for (unsigned i = 0; i < sizeof(methods) / sizeof(methods[0]); i++) {
        nv4_method(r, 1, methods[i].method, methods[i].method == 0x300 ? 3 : 0x00020002);
        CHECK(rd(r, 0x400100) == (methods[i].trapped ? 0x10u : 0) && rd(r, 0x400720) == !methods[i].trapped,
              "method %03x: INTR %08x FIFO %08x", methods[i].method, rd(r, 0x400100), rd(r, 0x400720));
        wr(r, 0x400100, rd(r, 0x400100));
        wr(r, 0x400720, 1);
    }
    /* A trapped method skips the data check: DATA_CHECK_FORCE_FAIL raises no DATA_ERROR for it. */
    wr(r, 0x40008c, rd(r, 0x40008c) | 3u << 20);
    nv4_method(r, 1, 0x304, color);
    CHECK(rd(r, 0x400100) == 0x10 && !rd(r, 0x400108), "COLOR trapped under a forced failure: INTR %08x NSOURCE %08x",
          rd(r, 0x400100), rd(r, 0x400108));
    nv3_rig_destroy(r);
}

/* envytools rnndb nv4_pgraph.xml: on the TNT and TNT2, a 2D object that draws without PATCH_VALID (word A bit 24)
   raises PATCH_EXCEPTION (NSOURCE bit 10, "Causes INVALID_STATE status") and draws nothing, unless the TNT2's DEBUG_3
   bit 31 (IGNORE_PATCHVALID: "PATCH_EXCEPTION never happens") is set; the TNT cannot store that bit. A 5Eh rectangle
   with bit 25 alone (SURFACE1, which NVIDIA's TNT2 drivers set under bit 31) raises it with bit 31 clear and draws with
   it set; with bit 24 it draws either way. Under bit 31 no bit of word A gates the draw: the TNT2 RMs of 6.50, 71.84
   and 72.14 clear bit 25 whenever they rewrite word A with DEBUG_3 bits 29-31 set (29.57's
   nvHalGrSetObjectContext_NV04), as for 65h's colour conversion (word A 00200061h), and their objects draw. Before, a
   draw without bit 24 was dropped with no interrupt on the TNT, and on the TNT2 drawn only with bit 25. */
static void
test_2d_patch_exception(void)
{
    const int tnt2 = tnt->board == NV3_RIG_TNT2;
    if (tnt->board >= NV3_RIG_GEFORCE256) {
        skipped = 1; /* the NV10 family's PATCH_VALID is not measured, and its drivers set DEBUG_3 bit 31 */
        return;
    }
    const struct {
        uint32_t    word0, debug3_31;
        int         exception;
        const char *what;
    } cases[] = {
        { 0x0101805e, 0,        0,     "bit 24"                       },
        { 0x0201805e, 0,        1,     "bit 25 alone"                 },
        { 0x0001805e, 0,        1,     "neither"                      },
        { 0x0201805e, 1u << 31, !tnt2, "bit 25 alone, DEBUG_3 bit 31" },
        { 0x0101805e, 1u << 31, 0,     "bit 24, DEBUG_3 bit 31"       },
        { 0x0021805e, 1u << 31, !tnt2, "neither, DEBUG_3 bit 31"      },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, cases[c].word0, 0x0c00);

        wr(r, 0x40008c, rd(r, 0x40008c) | cases[c].debug3_31);
        nv4_method(r, 1, 0x304, 0xf800);
        nv4_method(r, 1, 0x400, 0);
        nv4_method(r, 1, 0x404, 0x00010001);
        const uint32_t nsource = rd(r, 0x400108), nstatus = rd(r, 0x400104), intr = rd(r, 0x400100);
        const int      drawn = vram16_at(r, 0) == 0xf800;
        CHECK(!!(nsource & 0x400) == cases[c].exception && !!(nstatus & 0x1000) == cases[c].exception && !!(intr & 1) == cases[c].exception && drawn == !cases[c].exception,
              "%s: NSOURCE %08x NSTATUS %08x INTR %08x, pixel %04x", cases[c].what, nsource, nstatus, intr,
              vram16_at(r, 0));
        nv3_rig_destroy(r);
    }
}

/* The surface objects' methods never wait (envytools' MthdDmaSurf, MthdSurf2DFormat, MthdSurf2DPitch, MthdSurfFormat,
   MthdSurfPitch, MthdSurfOffset, MthdSurfSwzFormat and MthdSurf3DFormat). A value a method does not take is a data
   error and is taken all the same, masked: FORMAT stores the format its low bits select, 0 for none; PITCH both halves
   and VALID1 bit 2, with their CTX_VALID bits only when it did not raise; an offset its aligned bits and VALID1 bit 3.
   A DMA object of the wrong class is a data error under DEBUG_3 bit 23 and leaves its CTX_VALID bit clear; a misaligned
   base is a protection error (NSOURCE 4; NSTATUS 4000h, 1000000h on the NV10 family), and its base and limit are
   taken. NV15's 9Eh takes 52h's methods, and its FORMAT selects no format. Before, each stayed in CACHE1. */
static void
test_2d_surface_methods(void)
{
    const int      nv10  = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t valid = nv10 ? 0x400714 : 0x400710;
    const uint32_t data  = 1u << 20;
    const struct {
        uint32_t    cls, method, value;
        uint32_t    reg, mask, expected;
        int         geforce2_only;
        const char *what;
    } cases[] = {
        { 0x42, 0x300, 0,          0x400724, 0xff,       0,          0, "42h FORMAT 0"           },
        { 0x42, 0x300, 0x1c,       0x400724, 0xff,       0,          0, "42h FORMAT 1Ch"         },
        { 0x42, 0x304, 0x00010001, 0x400674, 0xffff,     0,          0, "42h PITCH 00010001h"    },
        { 0x42, 0x308, 0x11,       0x400644, 0xffffffff, 0x10,       0, "42h source offset 11h"  },
        { 0x52, 0x300, 0x00000001, 0x400724, 0xf00000,   0x100000,   0, "52h FORMAT 1, no sizes" },
        { 0x52, 0x304, 0x21,       0x400654, 0xffffffff, 0x20,       0, "52h offset 21h"         },
        { 0x53, 0x300, 0x00000111, 0x400724, 0xf00,      0x200,      0, "53h FORMAT 111h"        },
        { 0x53, 0x308, 0x00400041, 0x400678, 0xffff,     0x40,       0, "53h PITCH 00400041h"    },
        { 0x58, 0x300, 5,          0x400724, 0xf,        0,          0, "58h FORMAT 5"           },
        { 0x58, 0x308, 0,          0x400670, 0xffff,     0,          0, "58h PITCH 0"            },
        { 0x58, 0x30c, 8,          0x400640, 0xffffffff, 0,          0, "58h offset 8"           },
        { 0x9e, 0x300, 0x0b0b0001, 0x4006a0, 0xffffffff, 0x0b0b0000, 1, "9Eh FORMAT 0B0B0001h"   },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (cases[c].geforce2_only && tnt->board != NV3_RIG_GEFORCE2)
            continue;
        nv3_rig_t *r = ctx_object_method(cases[c].cls, 0, data, cases[c].method, cases[c].value);

        CHECK(rd(r, 0x400108) == (cases[c].geforce2_only ? 0u : 2u), "%s: NSOURCE %08x", cases[c].what,
              rd(r, 0x400108));
        CHECK((rd(r, cases[c].reg) & cases[c].mask) == cases[c].expected, "%s: %06x %08x", cases[c].what,
              cases[c].reg & 0xffffff, rd(r, cases[c].reg));
        nv3_rig_destroy(r);
    }

    // a pitch the pair takes: both pitches, VALID1 bit 2 and their CTX_VALID bits
    nv3_rig_t *r = ctx_object_method(0x42, 0, data, 0x304, 0x01000040);
    CHECK(rd(r, 0x400670) == 0x100 && rd(r, 0x400674) == 0x40 && (rd(r, valid) & 0x300) == 0x300 && (rd(r, 0x400508) & 4),
          "42h PITCH: %08x %08x valid %08x VALID1 %08x", rd(r, 0x400670), rd(r, 0x400674), rd(r, valid),
          rd(r, 0x400508));
    nv3_rig_destroy(r);
    // one it does not: the CTX_VALID bits clear
    r = ctx_object_method(0x42, 0, data, 0x304, 0x01000041);
    CHECK(!(rd(r, valid) & 0x300), "42h PITCH 01000041h: valid %08x", rd(r, valid));
    nv3_rig_destroy(r);

    // a DMA object of the wrong class, 42h, under DMA_CHECK
    r = ctx_object_method(0x42, 0, 1u << 23, 0x188, H_SURFACE);
    CHECK(rd(r, 0x400108) == 2 && !(rd(r, valid) & 1), "42h wrong DMA class: NSOURCE %08x valid %08x",
          rd(r, 0x400108), rd(r, valid));
    nv3_rig_destroy(r);

    // a DMA object whose base is 24 bytes off: PGRAPH keeps its bits 4 and up
    r = nv4_2d_setup(4, 0x42, 0);
    nv4_ramht(r, 0x1010, 0x14800);
    wr(r, NV4_PRAMIN + 0x14800, 0x0180303d);
    wr(r, NV4_PRAMIN + 0x14804, 0xffff);
    wr(r, NV4_PRAMIN + 0x14808, 3);
    nv4_method(r, 1, 0x188, 0x1010);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "misaligned DMA: CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    CHECK(rd(r, 0x400108) == 4 && rd(r, 0x400104) == (nv10 ? 0x1000000u : 0x4000u) && rd(r, 0x400658) == 0x10 && rd(r, 0x400684) == 0xffff,
          "misaligned DMA: NSOURCE %08x NSTATUS %08x base %08x limit %08x", rd(r, 0x400108), rd(r, 0x400104),
          rd(r, 0x400658), rd(r, 0x400684));
    nv3_rig_destroy(r);
}

/* OPERATION (envytools' MthdOperation) takes 0-5 and the color conversion (MthdDither) 0-2; another value is a data
   error, and PGRAPH takes it all the same: OPERATION's bits 2:0 into word A bits 17:15, the conversion's bits 1:0 as 1-3
   (3 for 3 too) into bits 21:20. The TNT has neither method, the TNT2 no conversion. Before, such a value stayed in
   CACHE1. */
static void
test_2d_operation_values(void)
{
    const uint32_t data = 1u << 20;
    const struct {
        uint32_t    cls, checks, method, value;
        uint32_t    nsource, mask, word;
        int         first_board;
        const char *what;
    } cases[] = {
        { 0x5f, data, 0x2fc, 6, 2, 7u << 15, 6u << 15, NV3_RIG_TNT2,       "5Fh OPERATION 6"  },
        { 0x5f, 0,    0x2fc, 9, 0, 7u << 15, 1u << 15, NV3_RIG_TNT2,       "5Fh OPERATION 9"  },
        { 0x64, data, 0x3e0, 3, 2, 3u << 20, 3u << 20, NV3_RIG_GEFORCE256, "64h conversion 3" },
        { 0x64, 0,    0x3e0, 4, 0, 3u << 20, 1u << 20, NV3_RIG_GEFORCE256, "64h conversion 4" },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (tnt->board < cases[c].first_board)
            continue;
        nv3_rig_t *r = ctx_object_method(cases[c].cls, 0, cases[c].checks, cases[c].method, cases[c].value);

        CHECK(rd(r, 0x400108) == cases[c].nsource, "%s: NSOURCE %08x", cases[c].what, rd(r, 0x400108));
        CHECK((rd(r, NV4_PRAMIN + 0x147e0) & cases[c].mask) == cases[c].word, "%s: word A %08x", cases[c].what,
              rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* The DVD subpicture's methods never wait (envytools' pgraph_class_sifm.cc). A value a method does not take is a data
   error under DEBUG_3 bit 20, taken all the same: an odd output x or width, an output format other than 1-2 or a pitch
   off 32 bytes, an output offset off 32 bytes, an odd or empty size, an input format other than 1-2 or an overlay
   format other than 1-3. A draw (33Ch) without the output surface bound is taken and draws nothing. Before, the draw
   stayed in CACHE1 and the other methods raised nothing. */
static void
test_2d_dvd_methods(void)
{
    const uint32_t data = 1u << 20;
    const struct {
        uint32_t    method, value, nsource;
        const char *what;
    } cases[] = {
        { 0x300, 0x00000001, 2, "output point x 1"       },
        { 0x304, 0x00080001, 2, "output size 1x8"        },
        { 0x308, 0x00000020, 2, "output format 0"        },
        { 0x308, 0x00010010, 2, "output pitch 10h"       },
        { 0x30c, 0x00000010, 2, "output offset 10h"      },
        { 0x318, 0x00040003, 2, "input size 3x4"         },
        { 0x31c, 0x00030020, 2, "input format 3"         },
        { 0x334, 0x00040020, 2, "overlay format 4"       },
        { 0x33c, 0,          0, "draw without a surface" },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = ctx_object_method(0x38, 0, data, cases[c].method, cases[c].value);

        CHECK(rd(r, 0x400108) == cases[c].nsource && !(rd(r, 0x400100) & ~tnt->error_intr), "%s: NSOURCE %08x, INTR %08x",
              cases[c].what, rd(r, 0x400108), rd(r, 0x400100));
        nv3_rig_destroy(r);
    }
}

#define H_BOUND 0x1010u

/* From the TNT2 on, NV3's GDI 4Bh binds NV1's pattern 18h at 184h, the ROP 43h at 188h, the beta 12h at 18Ch and NV3's
   destination surface 58h at 190h, and takes OPERATION 0-2 at 2FCh (envytools' GdiNv3: MthdCtxPattern, MthdCtxRop,
   MthdCtxBeta, MthdCtxSurf and MthdOperation, the old forms). A bind sets its bit of word A, 27, 28, 29 or 25; an
   object of another class is a data error under DEBUG_3 bit 23. OPERATION 3 and above is a data error under bit 20,
   stored all the same. Before, each of them stayed in CACHE1. */
static void
test_2d_nv3_gdi_binds(void)
{
    const uint32_t data = 1u << 20, dma = 1u << 23;
    const struct {
        uint32_t    method, bound_class, value, nsource, mask, expected;
        const char *what;
    } cases[] = {
        { 0x184, 0x18, H_BOUND, 0, 1u << 27, 1u << 27, "pattern 18h"     },
        { 0x184, 0x44, H_BOUND, 2, 1u << 27, 0,        "pattern 44h"     },
        { 0x188, 0x43, H_BOUND, 0, 1u << 28, 1u << 28, "ROP 43h"         },
        { 0x18c, 0x12, H_BOUND, 0, 1u << 29, 1u << 29, "beta 12h"        },
        { 0x190, 0x58, H_BOUND, 0, 1u << 25, 1u << 25, "destination 58h" },
        { 0x190, 0x59, H_BOUND, 2, 1u << 25, 0,        "destination 59h" },
        { 0x2fc, 0,    2,       0, 7u << 15, 2u << 15, "OPERATION 2"     },
        { 0x2fc, 0,    3,       2, 7u << 15, 3u << 15, "OPERATION 3"     },
    };

    if (tnt->board < NV3_RIG_TNT2)
        return; /* the TNT's 4Bh has no binds */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x4b, 0);

        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, cases[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | data | dma);
        nv4_method(r, 1, cases[c].method, cases[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == cases[c].nsource && !(rd(r, 0x400100) & ~tnt->error_intr),
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, INTR %08x", cases[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400108), rd(r, 0x400100));
        if (!cases[c].nsource || cases[c].method == 0x2fc)
            CHECK((rd(r, NV4_PRAMIN + 0x147e0) & cases[c].mask) == cases[c].expected, "%s: word A %08x", cases[c].what,
                  rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* NV1's line (1Ch), triangle (1Dh) and rectangle (1Eh), on every NV4- and NV10-family chip (envytools' pgraph.cc):
   NV4's shape methods, NV1's binds from the TNT2 on (184h clip, 188h pattern 18h, 18Ch ROP, 190h beta, 194h
   destination surface 58h), OPERATION 0-2 and NV1's FORMAT 1-4, 4 X16Y16 (envytools' Line, Tri and Rect with is_new
   false). Before, every method past NOTIFY stayed in CACHE1. */
static void
test_2d_nv1_solid_classes(void)
{
    const struct {
        uint32_t    cls, method[3], data[3];
        uint32_t    pixel;
        const char *what;
    } draws[] = {
        { 0x1c, { 0x400, 0x404, 0 },     { 0x00010000, 0x00010004, 0 }, SURFACE_PITCH + 6, "1Ch line"      },
        { 0x1d, { 0x310, 0x314, 0x318 }, { 0, 0x00000004, 0x00040000 }, SURFACE_PITCH + 2, "1Dh triangle"  },
        { 0x1e, { 0x400, 0x404, 0 },     { 0x00010002, 0x00010001, 0 }, SURFACE_PITCH + 4, "1Eh rectangle" },
    };
    const uint32_t data = 1u << 20, dma = 1u << 23;
    const struct {
        uint32_t    method, bound_class, value, nsource, word, mask, expected;
        const char *what;
    } values[] = {
        { 0x188, 0x18, H_BOUND, 0, 0, 1u << 27, 1u << 27, "pattern 18h"     },
        { 0x188, 0x44, H_BOUND, 2, 0, 0,        0,        "pattern 44h"     },
        { 0x194, 0x58, H_BOUND, 0, 0, 1u << 25, 1u << 25, "destination 58h" },
        { 0x194, 0x42, H_BOUND, 2, 0, 0,        0,        "destination 42h" },
        { 0x2fc, 0,    3,       2, 0, 7u << 15, 3u << 15, "OPERATION 3"     },
        { 0x300, 0,    4,       0, 1, 0x3f00,   0x1100,   "FORMAT 4"        },
        { 0x300, 0,    5,       2, 1, 0,        0,        "FORMAT 5"        },
    };

    for (unsigned c = 0; c < sizeof(draws) / sizeof(draws[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x01018000 | draws[c].cls, 0x0c00);

        nv4_method(r, 1, 0x304, 0xf800);
        for (unsigned m = 0; m < 3 && draws[c].method[m]; m++)
            nv4_method(r, 1, draws[c].method[m], draws[c].data[m]);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram16_at(r, draws[c].pixel) == 0xf800 && !vram16_at(r, 0x40),
              "%s: CACHE1 PUT %03x GET %03x, pixel %04x", draws[c].what, rd(r, 0x3210), rd(r, 0x3270),
              vram16_at(r, draws[c].pixel));
        nv3_rig_destroy(r);
    }
    if (tnt->board < NV3_RIG_TNT2)
        return; /* the TNT's have no binds */
    for (unsigned c = 0; c < sizeof(values) / sizeof(values[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x1c, 0);

        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, values[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | data | dma);
        nv4_method(r, 1, values[c].method, values[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == values[c].nsource && (rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word) & values[c].mask) == values[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, word %u %08x", values[c].what, rd(r, 0x3210),
              rd(r, 0x3270), rd(r, 0x400108), values[c].word, rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word));
        nv3_rig_destroy(r);
    }
}

/* NV1's blit (1Fh), on every NV4- and NV10-family chip (envytools' pgraph.cc): the 5Fh methods, NV1's binds from the
   TNT2 on (184h chroma 57h, 17h on the NV10 family; 188h clip; 18Ch pattern 18h; 190h ROP; 194h beta; 198h source
   surface 59h; 19Ch destination surface 58h) and OPERATION 0-2 (envytools' Blit with is_new false). Before, every
   method past NOTIFY stayed in CACHE1. */
static void
test_2d_nv1_blit(void)
{
    nv3_rig_t *r    = nv4_2d_setup(6, 0x0101801f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    for (unsigned i = 0; i < 8; i++)
        vram[i] = (uint8_t) (0x11 * (i + 1));
    nv4_method(r, 1, 0x300, 0x00000000);
    nv4_method(r, 1, 0x304, 0x00020004);
    nv4_method(r, 1, 0x308, 0x00010002);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram32(r, 2 * SURFACE_PITCH + 16) == 0x44332211 && vram32(r, 2 * SURFACE_PITCH + 20) == 0x88776655 && !vram32(r, 2 * SURFACE_PITCH + 24),
          "CACHE1 PUT %03x GET %03x, copied %08x %08x %08x", rd(r, 0x3210), rd(r, 0x3270),
          vram32(r, 2 * SURFACE_PITCH + 16), vram32(r, 2 * SURFACE_PITCH + 20), vram32(r, 2 * SURFACE_PITCH + 24));
    nv3_rig_destroy(r);
    if (tnt->board < NV3_RIG_TNT2)
        return; /* the TNT's have no binds */

    const uint32_t own_chroma = tnt->board >= NV3_RIG_GEFORCE256 ? 0x17 : 0x57;
    const struct {
        uint32_t    method, bound_class, value, nsource, mask, expected;
        const char *what;
    } values[] = {
        { 0x184, own_chroma,        H_BOUND, 0, 1u << 12, 1u << 12, "chroma of the chip's NV1 class" },
        { 0x184, own_chroma ^ 0x40, H_BOUND, 2, 0,        0,        "chroma of the other class"      },
        { 0x18c, 0x18,              H_BOUND, 0, 1u << 27, 1u << 27, "pattern 18h"                    },
        { 0x198, 0x59,              H_BOUND, 0, 1u << 26, 1u << 26, "source 59h"                     },
        { 0x198, 0x58,              H_BOUND, 2, 0,        0,        "source 58h"                     },
        { 0x19c, 0x58,              H_BOUND, 0, 1u << 25, 1u << 25, "destination 58h"                },
        { 0x2fc, 0,                 3,       2, 7u << 15, 3u << 15, "OPERATION 3"                    },
    };
    for (unsigned c = 0; c < sizeof(values) / sizeof(values[0]); c++) {
        r = nv4_2d_setup(6, 0x1f, 0);
        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, values[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20) | (1u << 23));
        nv4_method(r, 1, values[c].method, values[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == values[c].nsource && (rd(r, NV4_PRAMIN + 0x147e0) & values[c].mask) == values[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, word A %08x", values[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400108), rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* NV1's image from the CPU (21h), on every NV4- and NV10-family chip (envytools' pgraph.cc): 61h's methods with 32
   pixel words at 400h-47Ch, NV1's binds from the TNT2 on (198h destination surface 58h), OPERATION 0-2 and NV1's
   FORMAT 1-5, 1 Y8 (envytools' Ifc with is_new false). Y8 pixels come four to a word; in a Y8 surface they land as
   they are, in R5G6B5 as grey. Before, every method past NOTIFY stayed in CACHE1. */
static void
test_2d_nv1_ifc(void)
{
    nv3_rig_t     *r    = nv4_2d_setup(1, 0x01018021, 0x0100);
    const uint8_t *vram = nv3_rig_vram(r);

    nv4_method(r, 1, 0x304, 0x00010004);
    nv4_method(r, 1, 0x308, 0x00010004);
    nv4_method(r, 1, 0x30c, 0x00010004);
    nv4_method(r, 1, 0x400, 0x04030201);
    vram = nv3_rig_vram(r);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram[SURFACE_PITCH + 4] == 1 && vram[SURFACE_PITCH + 7] == 4 && !vram[SURFACE_PITCH + 3] && !vram[SURFACE_PITCH + 8],
          "Y8 into Y8: CACHE1 PUT %03x GET %03x, pixels %02x %02x %02x %02x", rd(r, 0x3210), rd(r, 0x3270),
          vram[SURFACE_PITCH + 3], vram[SURFACE_PITCH + 4], vram[SURFACE_PITCH + 7], vram[SURFACE_PITCH + 8]);
    nv3_rig_destroy(r);

    r = nv4_2d_setup(4, 0x01018021, 0x0100);
    nv4_method(r, 1, 0x304, 0x00010002);
    nv4_method(r, 1, 0x308, 0x00010004);
    nv4_method(r, 1, 0x30c, 0x00010004);
    nv4_method(r, 1, 0x400, 0x00ff8000);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram16_at(r, SURFACE_PITCH + 4) == 0 && vram16_at(r, SURFACE_PITCH + 6) == 0x8410 && vram16_at(r, SURFACE_PITCH + 8) == 0xffff,
          "Y8 into R5G6B5: CACHE1 PUT %03x GET %03x, pixels %04x %04x %04x", rd(r, 0x3210), rd(r, 0x3270),
          vram16_at(r, SURFACE_PITCH + 4), vram16_at(r, SURFACE_PITCH + 6), vram16_at(r, SURFACE_PITCH + 8));
    nv3_rig_destroy(r);

    const struct {
        uint32_t    method, bound_class, value, nsource, word, mask, expected;
        int         binds;
        const char *what;
    } values[] = {
        { 0x300, 0,    1,       0, 1, 0x3f00,   0x0100,   0, "FORMAT 1"        },
        { 0x300, 0,    5,       0, 1, 0x3f00,   0x0e00,   0, "FORMAT 5"        },
        { 0x300, 0,    6,       2, 1, 0,        0,        0, "FORMAT 6"        },
        { 0x198, 0x58, H_BOUND, 0, 0, 1u << 25, 1u << 25, 1, "destination 58h" },
        { 0x198, 0x59, H_BOUND, 2, 0, 0,        0,        1, "destination 59h" },
        { 0x2fc, 0,    3,       2, 0, 7u << 15, 3u << 15, 1, "OPERATION 3"     },
    };
    for (unsigned c = 0; c < sizeof(values) / sizeof(values[0]); c++) {
        if (values[c].binds && tnt->board < NV3_RIG_TNT2)
            continue; /* the TNT's have no binds */
        r = nv4_2d_setup(4, 0x21, 0);
        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, values[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20) | (1u << 23));
        nv4_method(r, 1, values[c].method, values[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == values[c].nsource && (rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word) & values[c].mask) == values[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, word %u %08x", values[c].what, rd(r, 0x3210),
              rd(r, 0x3270), rd(r, 0x400108), values[c].word, rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word));
        nv3_rig_destroy(r);
    }
}

/* NV3's stretched image from the CPU (36h), on every NV4- and NV10-family chip (envytools' pgraph.cc): 76h's methods,
   NV1's binds from the TNT2 on (184h chroma, 188h pattern 18h, 18Ch ROP, 190h beta, 194h destination surface 58h),
   OPERATION 0-2 and NV1's FORMAT 1-5, 1 Y8 (envytools' Sifc with is_new false). Y8 pixels come four to a word, as in
   21h. Before, every method past NOTIFY stayed in CACHE1. */
static void
test_2d_nv1_sifc(void)
{
    for (unsigned surface = 0; surface < 2; surface++) {
        nv3_rig_t *r = nv4_2d_setup(surface ? 4 : 1, 0x01018036, 0);

        nv4_method(r, 1, 0x300, 1);          /* Y8 */
        nv4_method(r, 1, 0x304, 0x00010004); /* 4x1 */
        nv4_method(r, 1, 0x308, 0x00100000);
        nv4_method(r, 1, 0x30c, 0x00100000);
        nv4_method(r, 1, 0x310, 0);
        nv4_method(r, 1, 0x314, 0x00400040);
        nv4_method(r, 1, 0x318, 0x00400030); /* x 3, y 4 */
        nv4_method(r, 1, 0x400, 0xff802011);
        const uint8_t *vram = nv3_rig_vram(r);
        if (!surface) {
            const uint32_t row = 4 * SURFACE_PITCH + 3;
            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram[row] == 0x11 && vram[row + 3] == 0xff && !vram[row + 4],
                  "Y8 into Y8: CACHE1 PUT %03x GET %03x, pixels %02x %02x %02x", rd(r, 0x3210), rd(r, 0x3270),
                  vram[row], vram[row + 3], vram[row + 4]);
        } else {
            const uint32_t row = 4 * SURFACE_PITCH + 3 * 2;
            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram16_at(r, row + 4) == 0x8410 && vram16_at(r, row + 6) == 0xffff,
                  "Y8 into R5G6B5: CACHE1 PUT %03x GET %03x, pixels %04x %04x", rd(r, 0x3210), rd(r, 0x3270),
                  vram16_at(r, row + 4), vram16_at(r, row + 6));
        }
        nv3_rig_destroy(r);
    }
    if (tnt->board < NV3_RIG_TNT2)
        return; /* the TNT's have no binds */

    const struct {
        uint32_t    method, bound_class, value, nsource, mask, expected;
        const char *what;
    } values[] = {
        { 0x188, 0x18, H_BOUND, 0, 1u << 27, 1u << 27, "pattern 18h"     },
        { 0x194, 0x58, H_BOUND, 0, 1u << 25, 1u << 25, "destination 58h" },
        { 0x194, 0x72, H_BOUND, 2, 0,        0,        "destination 72h" },
        { 0x2fc, 0,    3,       2, 7u << 15, 3u << 15, "OPERATION 3"     },
    };
    for (unsigned c = 0; c < sizeof(values) / sizeof(values[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x36, 0);
        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, values[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20) | (1u << 23));
        nv4_method(r, 1, values[c].method, values[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == values[c].nsource && (rd(r, NV4_PRAMIN + 0x147e0) & values[c].mask) == values[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, word A %08x", values[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400108), rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* NV3's scaled image from memory (37h), on every NV4- and NV10-family chip (envytools' pgraph.cc): 77h's methods,
   NV1's binds from the TNT2 on (188h pattern 18h, 18Ch ROP, 190h beta, 194h destination surface 58h), OPERATION 0-2
   at 304h and FORMAT 1-6 (envytools' Sifm with is_new false). Before, every method past NOTIFY stayed in CACHE1. */
static void
test_2d_nv1_sifm(void)
{
    nv3_rig_t *r = nv4_2d_setup(6, 0x01018037, 0x0e00);

    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
    nv4_method(r, 1, 0, H_DRAW);
    put32(r, 0x8000, 0x00123456);
    put32(r, 0x8004, 0x00abcdef);
    nv4_method(r, 1, 0x300, 4); /* X8R8G8B8 */
    nv4_method(r, 1, 0x308, 0);
    nv4_method(r, 1, 0x30c, 0x00400040);
    nv4_method(r, 1, 0x310, 0x00010002); /* x 2, y 1 */
    nv4_method(r, 1, 0x314, 0x00010002); /* 2x1 */
    nv4_method(r, 1, 0x318, 0x00100000);
    nv4_method(r, 1, 0x31c, 0x00100000);
    nv4_method(r, 1, 0x400, 0x00010002);
    nv4_method(r, 1, 0x404, 0x00020008); /* pitch 8, corner origin, point sampled */
    nv4_method(r, 1, 0x408, 0x8000);
    nv4_method(r, 1, 0x40c, 0);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && (vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x123456 && (vram32(r, SURFACE_PITCH + 12) & 0xffffff) == 0xabcdef && !vram32(r, SURFACE_PITCH + 16),
          "pixels %08x %08x %08x, CACHE1 PUT %03x GET %03x", vram32(r, SURFACE_PITCH + 8),
          vram32(r, SURFACE_PITCH + 12), vram32(r, SURFACE_PITCH + 16), rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);

    const struct {
        uint32_t    method, bound_class, value, nsource, word, mask, expected;
        int         binds;
        const char *what;
    } values[] = {
        { 0x300, 0,    6,       0, 1, 0x3f00,   0x1300,   0, "FORMAT 6"        },
        { 0x300, 0,    7,       2, 1, 0,        0,        0, "FORMAT 7"        },
        { 0x188, 0x18, H_BOUND, 0, 0, 1u << 27, 1u << 27, 1, "pattern 18h"     },
        { 0x194, 0x58, H_BOUND, 0, 0, 1u << 25, 1u << 25, 1, "destination 58h" },
        { 0x194, 0x42, H_BOUND, 2, 0, 0,        0,        1, "destination 42h" },
        { 0x304, 0,    3,       2, 0, 7u << 15, 3u << 15, 1, "OPERATION 3"     },
    };
    for (unsigned c = 0; c < sizeof(values) / sizeof(values[0]); c++) {
        if (values[c].binds && tnt->board < NV3_RIG_TNT2)
            continue; /* the TNT's have no binds */
        r = nv4_2d_setup(4, 0x37, 0);
        nv4_ramht(r, H_BOUND, 0x14940);
        wr(r, NV4_PRAMIN + 0x14940, values[c].bound_class);
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20) | (1u << 23));
        nv4_method(r, 1, values[c].method, values[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == values[c].nsource && (rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word) & values[c].mask) == values[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, word %u %08x", values[c].what, rd(r, 0x3210),
              rd(r, 0x3270), rd(r, 0x400108), values[c].word, rd(r, NV4_PRAMIN + 0x147e0 + 4 * values[c].word));
        nv3_rig_destroy(r);
    }
}

/* GDI's groups F and G (class 4Ah; envytools' GdiNv4): FONT (FF0h, 17F0h) loads the DMA registers M2MF uses, the
   offset into 401000h and a glyph's size, 2^n bytes for bits 31:28 n 3-9 (another n a data error), into 401008h, and
   sets VALID1 (400508h) bit 22 (MthdFont); G has F's clip and color; a character (1000h + 4i, 1804h + 8i) puts its
   code into DMA_MISC bits 15:0 (MthdCharXyc, MthdCharCode) and, without the state a draw needs, draws nothing.
   Before, every method of theirs but F's clip and color stayed in CACHE1, and then FONT set CTX_VALID's bit 22, the
   pattern select's. */
static void
test_2d_gdi_fonts(void)
{
    const uint32_t valid1 = 0x400508;
    const struct {
        uint32_t    method, data, nsource, address, expected;
        const char *what;
    } cases[] = {
        { 0xff0,  0x30001000, 0, 0x401000, 0x30001000, "F FONT offset"     },
        { 0xff0,  0x30001000, 0, 0x401008, 0x8,        "F FONT glyph size" },
        { 0xff0,  0x30001000, 0, valid1,   1u << 22,   "F FONT valid bit"  },
        { 0x17f0, 0xa0000040, 2, 0x401008, 0x140,      "G FONT size 10"    },
        { 0x17f0, 0x20000040, 2, 0x401000, 0x20000040, "G FONT size 2"     },
        { 0x17f4, 0x00020001, 0, 0x400568, 0x0001,     "G clip"            },
        { 0x17fc, 0x00123456, 0, 0,        0,          "G color"           },
        { 0x1800, 0x00040002, 0, 0,        0,          "G point"           },
        { 0x1000, 0x00402041, 0, 0x40100c, 0x41,       "F character"       },
        { 0x13fc, 0x00402041, 0, 0x40100c, 0x41,       "F last character"  },
        { 0x1804, 0x00001234, 0, 0x40100c, 0x1234,     "G character"       },
        { 0x1ffc, 0x0000abcd, 0, 0x40100c, 0xabcd,     "G last character"  },
    };
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x0100004a, 0); /* patched: bit 24, as NVIDIA's drivers leave it */

        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20));
        nv4_method(r, 1, cases[c].method, cases[c].data);
        const uint32_t value = cases[c].address ? rd(r, cases[c].address) : 0;
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == cases[c].nsource && (value & (cases[c].address == valid1 ? 1u << 22 : cases[c].address == 0x40100c ? 0xffff
                                                                                                                                                                      : ~0u))
                      == cases[c].expected,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, %06x %08x", cases[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400108), cases[c].address, value);
        nv3_rig_destroy(r);
    }
}

/* GDI text (class 4Ah groups F and G) from a font in memory, as the NT4 driver's _NV4_DrawFastGlyphs lays it out and
   NV4DmaPushTextOut draws it: glyph i at FONT's offset + (i << n), n FONT bits 31:28; its first word the width (a
   multiple of 8) | the height << 16, then its rows end to end, in the object's monochrome bit order; set bits draw
   COLOR1 through the object's clip. F's character is index | x << 8 | y << 20, G's a point and then the index.
   Before, each stayed in CACHE1. */
static void
test_2d_gdi_text(void)
{
    static const struct {
        int x, y;
    } set[] = {
        { 2,  1 },
        { 9,  1 },
        { 4,  2 },
        { 7,  2 },
        { 10, 5 },
        { 13, 5 },
        { 22, 5 },
        { 25, 5 }
    },
      clear[]    = { { 3, 1 }, { 3, 2 }, { 8, 2 }, { 14, 5 }, { 21, 5 }, { 26, 5 }, { 2, 0 } };
    nv3_rig_t *r = nv4_2d_setup(6, 0x0101804a, 0x0e01);

    put32(r, 0x8000, 0x00020008); /* glyph 0: 8 x 2, rows 81h and 3Ch */
    put32(r, 0x8004, 0x00003c81);
    put32(r, 0x8080, 0x00010010); /* glyph 1: 16 x 1, F0h 0Fh */
    put32(r, 0x8084, 0x00000ff0);
    nv4_method(r, 1, 0x184, H_VRAM);
    nv4_method(r, 1, 0x7ec, 0);
    nv4_method(r, 1, 0x7f0, 0x00640064);
    nv4_method(r, 1, 0x7f4, 0x00336699);
    nv4_method(r, 1, 0xff0, 0x70008000);
    nv4_method(r, 1, 0x1000, 0x00100200); /* glyph 0 at (2, 1) */
    nv4_method(r, 1, 0x17f0, 0x70008000);
    nv4_method(r, 1, 0x1800, 0x0005000a); /* glyph 1 at (10, 5) */
    nv4_method(r, 1, 0x1804, 1);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    for (unsigned i = 0; i < sizeof(set) / sizeof(set[0]); i++)
        CHECK((vram32(r, set[i].y * SURFACE_PITCH + set[i].x * 4) & 0xffffff) == 0x336699, "(%d, %d) %08x", set[i].x,
              set[i].y, vram32(r, set[i].y * SURFACE_PITCH + set[i].x * 4));
    for (unsigned i = 0; i < sizeof(clear) / sizeof(clear[0]); i++)
        CHECK(!vram32(r, clear[i].y * SURFACE_PITCH + clear[i].x * 4), "(%d, %d) %08x", clear[i].x, clear[i].y,
              vram32(r, clear[i].y * SURFACE_PITCH + clear[i].x * 4));
    nv3_rig_destroy(r);
}

/* COLOR0 of the GDI's group E (envytools' MthdBitmapColor0) sets VALID1 bit 17. 4Bh widens it by the object's format,
   as the NV1 classes' colours (nv04_pgraph_set_bitmap_color_0_nv01), and writes the format into the context formats'
   low byte; 4Ah stores it as sent and writes the low byte too, but on the TNT2, whose FORMAT writes it instead. A 4Bh
   bitmap still draws the colour its format gives. Before, both stored the colour as sent and left the formats alone. */
static void
test_2d_gdi_color0(void)
{
    const int tnt2 = tnt->board == NV3_RIG_TNT2;
    const struct {
        uint32_t    cls, format, data, color, low;
        const char *what;
    } cases[] = {
        { 0x4b, 0x09, 0x00007c1f, 0x01f800f8, 0x09,            "4Bh X17R5G5B5"              },
        { 0x4b, 0x08, 0x0000fc00, 0xfff80000, 0x08,            "4Bh X16A1R5G5B5"            },
        { 0x4b, 0x03, 0x00001234, 0x01343434, 0x03,            "4Bh X24Y8"                  },
        { 0x4b, 0x0e, 0xff123456, 0x01123456, 0x0e,            "4Bh X8R8G8B8"               },
        { 0x4b, 0x0c, 0x00001111, 0x00001111, 0x0c,            "4Bh X16R5G6B5, not widened" },
        { 0x4a, 0x0c, 0x00001234, 0x00001234, tnt2 ? 0 : 0x0c, "4Ah X16R5G6B5"              },
    };
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, 0x01000000 | cases[c].cls, cases[c].format << 8 | 2);

        nv4_method(r, 1, cases[c].cls == 0x4b ? 0x13ec : 0xbec, cases[c].data);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400600) == cases[c].color && (rd(r, 0x400830) & 0xff) == cases[c].low && (rd(r, 0x400508) & 1u << 17),
              "%s: CACHE1 PUT %03x GET %03x, BITMAP_COLOR_0 %08x, formats %08x, VALID1 %08x", cases[c].what,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400600), rd(r, 0x400830), rd(r, 0x400508));
        nv3_rig_destroy(r);
    }

    /* a clear bit of 4Bh's opaque bitmap, X17R5G5B5 7C1Fh, onto the R5G6B5 surface */
    nv3_rig_t *r = nv4_2d_setup(4, 0x0100004b, 0x0902);
    nv4_method(r, 1, 0x13e4, 0);
    nv4_method(r, 1, 0x13e8, 0x00400040);
    nv4_method(r, 1, 0x13ec, 0x7c1f);
    nv4_method(r, 1, 0x13f0, 0);
    nv4_method(r, 1, 0x13f4, 0x00010008);
    nv4_method(r, 1, 0x13f8, 0x00010001);
    nv4_method(r, 1, 0x13fc, 0x00020000);
    nv4_method(r, 1, 0x1400, 0);
    CHECK(vram16_at(r, 2 * SURFACE_PITCH) == 0xf81f, "4Bh X17R5G5B5 drawn %04x", vram16_at(r, 2 * SURFACE_PITCH));
    nv3_rig_destroy(r);
}

/* Images from 15-bit pixels: IFC (61h) and SIFC (76h) FORMAT 2 A1R5G5B5 and 3 X1R5G5B5, two to a word, and SIFM (77h)
   FORMAT 1 and 2, convert by their channels into R5G6B5 and 32-bit surfaces, as 16- and 32-bit pixels do. Before, they
   stayed in CACHE1 at the first pixels. */
static void
test_2d_15_bit_images(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018061, 0x0600);

    nv4_method(r, 1, 0x304, 0x00010002);
    nv4_method(r, 1, 0x308, 0x00010002);
    nv4_method(r, 1, 0x30c, 0x00010002);
    nv4_method(r, 1, 0x400, 0x83e0fc00);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram16_at(r, SURFACE_PITCH + 4) == 0xf800 && vram16_at(r, SURFACE_PITCH + 6) == 0x07e0,
          "IFC A1R5G5B5: CACHE1 PUT %03x GET %03x, pixels %04x %04x", rd(r, 0x3210), rd(r, 0x3270),
          vram16_at(r, SURFACE_PITCH + 4), vram16_at(r, SURFACE_PITCH + 6));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018076, 0);
    nv4_method(r, 1, 0x300, 3);          /* X1R5G5B5 */
    nv4_method(r, 1, 0x304, 0x00010002); /* 2x1 */
    nv4_method(r, 1, 0x308, 0x00100000);
    nv4_method(r, 1, 0x30c, 0x00100000);
    nv4_method(r, 1, 0x310, 0);
    nv4_method(r, 1, 0x314, 0x00400040);
    nv4_method(r, 1, 0x318, 0x00400030); /* x 3, y 4 */
    nv4_method(r, 1, 0x400, 0x7c00001f);
    const uint32_t row = 4 * SURFACE_PITCH + 3 * 4;
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && (vram32(r, row) & 0xffffff) == 0x0000ff && (vram32(r, row + 4) & 0xffffff) == 0xff0000,
          "SIFC X1R5G5B5: CACHE1 PUT %03x GET %03x, pixels %08x %08x", rd(r, 0x3210), rd(r, 0x3270), vram32(r, row),
          vram32(r, row + 4));
    nv3_rig_destroy(r);

    r = nv4_2d_setup(6, 0x01018077, 0x0700);
    wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
    nv4_method(r, 1, 0, H_DRAW);
    put32(r, 0x8000, 0x7c0003e0);
    nv4_method(r, 1, 0x308, 0);
    nv4_method(r, 1, 0x30c, 0x00400040);
    nv4_method(r, 1, 0x310, 0x00010002); /* x 2, y 1 */
    nv4_method(r, 1, 0x314, 0x00010002); /* 2x1 */
    nv4_method(r, 1, 0x318, 0x00100000);
    nv4_method(r, 1, 0x31c, 0x00100000);
    nv4_method(r, 1, 0x400, 0x00010002);
    nv4_method(r, 1, 0x404, 0x00020004); /* pitch 4, corner origin, point sampled */
    nv4_method(r, 1, 0x408, 0x8000);
    nv4_method(r, 1, 0x40c, 0);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && (vram32(r, SURFACE_PITCH + 8) & 0xffffff) == 0x00ff00 && (vram32(r, SURFACE_PITCH + 12) & 0xffffff) == 0xff0000,
          "SIFM X1R5G5B5: CACHE1 PUT %03x GET %03x, pixels %08x %08x", rd(r, 0x3210), rd(r, 0x3270),
          vram32(r, SURFACE_PITCH + 8), vram32(r, SURFACE_PITCH + 12));
    nv3_rig_destroy(r);
}

/* Bytes per pixel of 2D surface format method value `surface` (1-0Bh). */
static unsigned
surface_value_bytes(unsigned surface)
{
    return surface == 1 ? 1 : surface <= 5 ? 2
                                           : 4;
}

enum { PIXEL_R5G6B5,
       PIXEL_A1R5G5B5,
       PIXEL_X1R5G5B5,
       PIXEL_A8R8G8B8,
       PIXEL_X8R8G8B8 };

/* Image pixel `pixel` of `kind` as surface format method value `surface` stores it: Y8, Y16 and Y32 take the pixel's
   low bits and a 32-bit RGB surface an A8R8G8B8 pixel's; other pairs convert by channels, a 5- or 6-bit channel
   widened with its top bits repeated, an 8-bit one cut to its top bits, an X1R5G5B5 pixel's top bit 0, and alpha FFh,
   an A1R5G5B5 pixel's A bit as 00h or FFh. */
static uint32_t
image_stored(unsigned kind, unsigned surface, uint32_t pixel)
{
    const int sixteen = kind == PIXEL_R5G6B5 || kind == PIXEL_A1R5G5B5 || kind == PIXEL_X1R5G5B5;
    unsigned  alpha   = 0xff, red, green, blue;

    pixel &= sixteen ? 0xffff : ~0u;
    if (surface == 1)
        return pixel & 0xff;
    if (surface == 5)
        return pixel & 0xffff;
    if (surface == 0xb || (kind == PIXEL_A8R8G8B8 && surface >= 6))
        return pixel;
    if (kind == PIXEL_R5G6B5) {
        red   = (pixel >> 11) & 31;
        green = (pixel >> 5) & 63;
        blue  = pixel & 31;
        red   = red << 3 | red >> 2;
        green = green << 2 | green >> 4;
        blue  = blue << 3 | blue >> 2;
    } else if (sixteen) {
        red   = (pixel >> 10) & 31;
        green = (pixel >> 5) & 31;
        blue  = pixel & 31;
        red   = red << 3 | red >> 2;
        green = green << 3 | green >> 2;
        blue  = blue << 3 | blue >> 2;
        if (kind == PIXEL_A1R5G5B5)
            alpha = pixel >> 15 ? 0xff : 0;
    } else {
        red   = (pixel >> 16) & 0xff;
        green = (pixel >> 8) & 0xff;
        blue  = pixel & 0xff;
    }
    if (surface == 2 || surface == 3)
        return (red >> 3) << 10 | (green >> 3) << 5 | blue >> 3;
    if (surface == 4)
        return (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3;
    return alpha << 24 | red << 16 | green << 8 | blue;
}

/* Solid color `color` of FORMAT `format` (1 X16R5G6B5, 2 X17R5G5B5, 3 X8R8G8B8) as surface format method value
   `surface` stores it: Y8, Y16 and Y32 take the color's low bits, a surface of the color's own layout the color as it
   is (X1R5G5B5 its top bit too), and other pairs convert by channels as image pixels do. */
static uint32_t
solid_stored(unsigned format, unsigned surface, uint32_t color)
{
    if (surface == 1)
        return color & 0xff;
    if (surface == 5)
        return color & 0xffff;
    if (surface == 0xb || (format == 3 && surface >= 6))
        return color;
    if (format == 2 && (surface == 2 || surface == 3))
        return color & 0xffff;
    return image_stored(format == 1 ? PIXEL_R5G6B5 : format == 2 ? PIXEL_X1R5G5B5
                                                                 : PIXEL_X8R8G8B8,
                        surface, color);
}

static uint32_t
vram_pixel(nv3_rig_t *r, uint32_t address, unsigned bytes)
{
    return bytes == 1 ? nv3_rig_vram(r)[address] : bytes == 2 ? vram16_at(r, address)
                                                              : vram32(r, address);
}

/* A solid color of every FORMAT (envytools' MthdSolidFormat) draws into every 2D surface format, through the
   rectangle (5Eh) and GDI's monochrome expansion (4Ah group C) alike. Before, only a color of the surface's own
   layout, X8R8G8B8 into R5G6B5, X24Y8 and X8R8G8B8 into Y8, X16R5G6B5 into Y16, and X16R5G6B5 and X8R8G8B8 into Y32
   drew; every other pair stayed in CACHE1 at its first draw. */
static void
test_2d_solid_color_formats(void)
{
    const uint32_t colors[] = { 0x9a5ac3e7, 0x00f81f07 };

    for (unsigned surface = 1; surface <= 0xb; surface++) {
        const unsigned bytes = surface_value_bytes(surface);
        const uint32_t mask  = bytes == 4 ? ~0u : (1u << (8 * bytes)) - 1;
        for (unsigned format = 1; format <= 3; format++) {
            for (unsigned i = 0; i < 2; i++) {
                const uint32_t expected = solid_stored(format, surface, colors[i]) & mask;
                nv3_rig_t     *r        = nv4_2d_setup(surface, 0x0101805e, 0);

                nv4_method(r, 1, 0x300, format);
                nv4_method(r, 1, 0x304, colors[i]);
                nv4_method(r, 1, 0x400, 0x00010001); /* x 1, y 1 */
                nv4_method(r, 1, 0x404, 0x00010001); /* 1x1 */
                const uint32_t pixel = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && pixel == expected && !vram_pixel(r, SURFACE_PITCH, bytes),
                      "rectangle, surface %x, FORMAT %u, color %08x: CACHE1 PUT %03x GET %03x, pixel %08x, expected %08x",
                      surface, format, colors[i], rd(r, 0x3210), rd(r, 0x3270), pixel, expected);
                nv3_rig_destroy(r);

                r = nv4_2d_setup(surface, 0x0101804a, 0x0001);
                nv4_method(r, 1, 0x300, format);
                nv4_method(r, 1, 0x7ec, 0);
                nv4_method(r, 1, 0x7f0, 0x00640064);
                nv4_method(r, 1, 0x7f4, colors[i]);
                nv4_method(r, 1, 0x7f8, 0x00010001); /* 1x1 */
                nv4_method(r, 1, 0x7fc, 0x00010001); /* x 1, y 1 */
                nv4_method(r, 1, 0x800, 0xffffffff);
                const uint32_t glyph = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && glyph == expected && !vram_pixel(r, SURFACE_PITCH, bytes),
                      "GDI, surface %x, FORMAT %u, color %08x: CACHE1 PUT %03x GET %03x, pixel %08x, expected %08x",
                      surface, format, colors[i], rd(r, 0x3210), rd(r, 0x3270), glyph, expected);
                nv3_rig_destroy(r);
            }
        }
    }
}

/* Image pixels of every FORMAT draw into every 2D surface format, through IFC (61h), SIFC (76h) and SIFM (77h).
   Before, only R5G6B5, X8R8G8B8_Z8R8G8B8 and A8R8G8B8 surfaces took colour pixels, Y8 took Y8 and X8R8G8B8 words, and
   Y32 A8R8G8B8 under SRCCOPY; every other pair stayed in CACHE1 at its first pixels. */
static void
test_2d_image_surface_formats(void)
{
    /* FORMAT values: IFC and SIFC 1-5; SIFM 7, 1, 2, 3 and 4, in the same order of kinds */
    static const uint32_t sifm_formats[] = { 7, 1, 2, 3, 4 };
    const uint32_t        pixels[]       = { 0x9a5ac3e7, 0x00f81f07 };

    for (unsigned surface = 1; surface <= 0xb; surface++) {
        const unsigned bytes = surface_value_bytes(surface);
        const uint32_t mask  = bytes == 4 ? ~0u : (1u << (8 * bytes)) - 1;
        for (unsigned kind = PIXEL_R5G6B5; kind <= PIXEL_X8R8G8B8; kind++) {
            for (unsigned i = 0; i < 2; i++) {
                const uint32_t expected = image_stored(kind, surface, pixels[i]) & mask;
                nv3_rig_t     *r        = nv4_2d_setup(surface, 0x01018061, 0);

                nv4_method(r, 1, 0x300, kind + 1);
                nv4_method(r, 1, 0x304, 0x00010001); /* x 1, y 1 */
                nv4_method(r, 1, 0x308, 0x00010001); /* 1x1 */
                nv4_method(r, 1, 0x30c, 0x00010001);
                nv4_method(r, 1, 0x400, pixels[i]);
                uint32_t drawn = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && drawn == expected && !vram_pixel(r, SURFACE_PITCH, bytes),
                      "IFC, surface %x, FORMAT %u, pixel %08x: CACHE1 PUT %03x GET %03x, drawn %08x, expected %08x",
                      surface, kind + 1, pixels[i], rd(r, 0x3210), rd(r, 0x3270), drawn, expected);
                nv3_rig_destroy(r);

                r = nv4_2d_setup(surface, 0x01018076, 0);
                nv4_method(r, 1, 0x300, kind + 1);
                nv4_method(r, 1, 0x304, 0x00010001); /* 1x1 */
                nv4_method(r, 1, 0x308, 0x00100000);
                nv4_method(r, 1, 0x30c, 0x00100000);
                nv4_method(r, 1, 0x310, 0);
                nv4_method(r, 1, 0x314, 0x00400040);
                nv4_method(r, 1, 0x318, 0x00100010); /* x 1, y 1 */
                nv4_method(r, 1, 0x400, pixels[i]);
                drawn = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && drawn == expected && !vram_pixel(r, SURFACE_PITCH, bytes),
                      "SIFC, surface %x, FORMAT %u, pixel %08x: CACHE1 PUT %03x GET %03x, drawn %08x, expected %08x",
                      surface, kind + 1, pixels[i], rd(r, 0x3210), rd(r, 0x3270), drawn, expected);
                nv3_rig_destroy(r);

                r = nv4_2d_setup(surface, 0x01018077, 0);
                wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
                nv4_method(r, 1, 0, H_DRAW);
                nv4_method(r, 1, 0x300, sifm_formats[kind]);
                put32(r, 0x8000, pixels[i]);
                nv4_method(r, 1, 0x308, 0);
                nv4_method(r, 1, 0x30c, 0x00400040);
                nv4_method(r, 1, 0x310, 0x00010001); /* x 1, y 1 */
                nv4_method(r, 1, 0x314, 0x00010001); /* 1x1 */
                nv4_method(r, 1, 0x318, 0x00100000);
                nv4_method(r, 1, 0x31c, 0x00100000);
                nv4_method(r, 1, 0x400, 0x00010001);
                nv4_method(r, 1, 0x404, 0x00020004); /* pitch 4, corner origin, point sampled */
                nv4_method(r, 1, 0x408, 0x8000);
                nv4_method(r, 1, 0x40c, 0);
                drawn = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && drawn == expected && !vram_pixel(r, SURFACE_PITCH, bytes),
                      "SIFM, surface %x, FORMAT %u, pixel %08x: CACHE1 PUT %03x GET %03x, drawn %08x, expected %08x",
                      surface, sifm_formats[kind], pixels[i], rd(r, 0x3210), rd(r, 0x3270), drawn, expected);
                nv3_rig_destroy(r);
            }
        }
    }
}

/* Source pixel `pixel` of surface format method value `source` as a blit stores it into a surface of value
   `destination`: Y8, Y16 and Y32 destinations, and a Y32 source, take its low bits; a pair of one layout copies it as
   it is, all the 32-bit RGB formats being one; other pairs convert by channels as image pixels do, a Y8 or Y16
   source's top byte in every channel. */
static uint32_t
blit_stored(unsigned source, unsigned destination, uint32_t pixel)
{
    const unsigned bytes     = surface_value_bytes(source);
    const int      rgb555[2] = { source == 2 || source == 3, destination == 2 || destination == 3 };

    pixel &= bytes == 4 ? ~0u : (1u << (8 * bytes)) - 1;
    if (destination == 1 || destination == 5 || destination == 0xb || source == 0xb || (bytes == surface_value_bytes(destination) && source != 1 && source != 5 && rgb555[0] == rgb555[1]))
        return pixel;
    if (source == 1 || source == 5)
        return image_stored(PIXEL_X8R8G8B8, destination, (source == 1 ? pixel : pixel >> 8) * 0x010101u);
    return image_stored(source == 4 ? PIXEL_R5G6B5 : rgb555[0] ? PIXEL_X1R5G5B5
                                                               : PIXEL_X8R8G8B8,
                        destination, pixel);
}

/* A blit (5Fh) whose source and destination overlap with different pitches, one base, is walked by address as one of
   equal pitches: top to bottom when the destination starts below the source, from the end when above it, each pixel
   reading what the pixels before it wrote. No source gives the hardware's draw. Each 4 x 4 blit's last row (first,
   from the end) reads a row a row before it wrote. Before, the blit stayed in CACHE1. */
static void
test_2d_blit_overlap_pitches(void)
{
    static const struct {
        const char *name;
        uint32_t    pitches; /* 304h: destination << 16 | source */
        uint32_t    in;      /* 300h */
        uint32_t    out;     /* 304h */
        uint32_t    row[4];  /* where each destination row starts */
        uint32_t    from[4]; /* the address of the words each takes, as seeded */
    } cases[] = {
        { "forward", 128u << 16 | 64, 0x00010000, 0,          { 0, 128, 256, 384 },  { 64, 128, 192, 192 } },
        { "reverse", 64u << 16 | 128, 0,          0x00010000, { 64, 128, 192, 256 }, { 0, 128, 384, 384 }  },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(6, 0x0101805f, 0);
        uint32_t   want[256];

        for (uint32_t a = 0; a < sizeof(want); a += 4) {
            put32(r, a, 0xa0000000u | a);
            want[a / 4] = 0xa0000000u | a;
        }
        for (unsigned j = 0; j < 4; j++)
            for (unsigned i = 0; i < 4; i++)
                want[cases[c].row[j] / 4 + i] = 0xa0000000u | (cases[c].from[j] + 4 * i);
        nv4_method(r, 0, 0x304, cases[c].pitches);
        nv4_method(r, 1, 0x300, cases[c].in);
        nv4_method(r, 1, 0x304, cases[c].out);
        nv4_method(r, 1, 0x308, 0x00040004);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%s: CACHE1 PUT %03x GET %03x", cases[c].name, rd(r, 0x3210),
              rd(r, 0x3270));
        for (uint32_t a = 0; a < sizeof(want); a += 4)
            if (vram32(r, a) != want[a / 4]) {
                CHECK(0, "%s: word %03x is %08x, expected %08x", cases[c].name, a, vram32(r, a), want[a / 4]);
                break;
            }
        nv3_rig_destroy(r);
    }
}

/* A blit (5Fh) copies between surfaces of every pair of 2D formats, its source surface in one format and its
   destination in another as PGRAPH's SURFACE_FORMAT register (400724h) holds them after an NV1 surface pair (58h,
   59h) or a context switch; and a Y16 pair takes ROPs. Before, only Y8, R5G6B5, X8R8G8B8_Z8R8G8B8, A8R8G8B8 and Y32
   pairs of one format were copied, Y16 by unkeyed SRCCOPY only, and every other blit stayed in CACHE1. */
static void
test_2d_blit_surface_formats(void)
{
    static const uint8_t codes[]  = { 0, 1, 2, 3, 5, 6, 7, 0xb, 9, 0xa, 0xc, 0xd }; /* by FORMAT value */
    const uint32_t       pixels[] = { 0x9a5ac3e7, 0x00f81f07 };

    for (unsigned source = 1; source <= 0xb; source++) {
        const unsigned source_bytes = surface_value_bytes(source);
        for (unsigned destination = 1; destination <= 0xb; destination++) {
            const unsigned bytes = surface_value_bytes(destination);
            const uint32_t mask  = bytes == 4 ? ~0u : (1u << (8 * bytes)) - 1;
            for (unsigned i = 0; i < 2; i++) {
                const uint32_t expected = blit_stored(source, destination, pixels[i]) & mask;
                nv3_rig_t     *r        = nv4_2d_setup(destination, 0x0101805f, 0);
                uint8_t       *vram     = nv3_rig_vram(r);

                wr(r, 0x400724, (rd(r, 0x400724) & ~0xffu) | codes[source] << 4 | codes[destination]);
                for (unsigned b = 0; b < source_bytes; b++)
                    vram[8 * SURFACE_PITCH + source_bytes + b] = (uint8_t) (pixels[i] >> (8 * b));
                nv4_method(r, 1, 0x300, 0x00080001); /* from x 1, y 8 */
                nv4_method(r, 1, 0x304, 0x00010001); /* to x 1, y 1 */
                nv4_method(r, 1, 0x308, 0x00010001); /* 1x1 */
                const uint32_t drawn = vram_pixel(r, SURFACE_PITCH + bytes, bytes);
                CHECK(rd(r, 0x3210) == rd(r, 0x3270) && drawn == expected && !vram_pixel(r, SURFACE_PITCH, bytes) && !vram_pixel(r, SURFACE_PITCH + 2 * bytes, bytes),
                      "blit %x to %x, pixel %08x: CACHE1 PUT %03x GET %03x, drawn %08x, expected %08x", source,
                      destination, pixels[i], rd(r, 0x3210), rd(r, 0x3270), drawn, expected);
                nv3_rig_destroy(r);
            }
        }
    }

    nv3_rig_t *r    = nv4_2d_setup(5, 0x0100805f, 0);
    uint8_t   *vram = nv3_rig_vram(r);

    nv4_2d_pattern_rop(r, 0x5a, 0x00ffffff); /* PATINVERT */
    vram[SURFACE_PITCH + 2] = 0x34;
    vram[SURFACE_PITCH + 3] = 0x12;
    nv4_method(r, 1, 0x300, 0x00080001);
    nv4_method(r, 1, 0x304, 0x00010001);
    nv4_method(r, 1, 0x308, 0x00010001);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && vram16_at(r, SURFACE_PITCH + 2) == 0xedcb,
          "Y16 PATINVERT: CACHE1 PUT %03x GET %03x, pixel %04x", rd(r, 0x3210), rd(r, 0x3270),
          vram16_at(r, SURFACE_PITCH + 2));
    nv3_rig_destroy(r);
}

/* The index of pixel (x, y) in a swizzled surface: x's bits at the even positions, y's at the odd. */
static uint32_t
swizzled_index(unsigned x, unsigned y)
{
    uint32_t index = 0;

    for (unsigned bit = 0; bit < 8; bit++)
        index |= ((x >> bit) & 1u) << (2 * bit) | ((y >> bit) & 1u) << (2 * bit + 1);
    return index;
}

#define SWIZZLED_AT 0xc000u /* a 16x16 A8R8G8B8 swizzled surface, inside the VRAM DMA object's 64 KB */

/* Makes the swizzled surface at SWIZZLED_AT the 2D surface of the object on subchannel 1, through its surface method
   `method`. The TNT's binds are software methods: there word A takes bit 14 as its resource manager writes it. */
static void
bind_swizzled(nv3_rig_t *r, uint32_t method)
{
    if (!tnt->context_methods) {
        wr(r, NV4_PRAMIN + 0x147e0, rd(r, NV4_PRAMIN + 0x147e0) | 0x4000);
        nv4_method(r, 1, 0, H_DRAW);
    }
    nv4_ramht(r, H_SWIZZLED, 0x14850);
    wr(r, NV4_PRAMIN + 0x14850, 0x52);
    nv4_method(r, 2, 0, H_SWIZZLED);
    nv4_method(r, 2, 0x184, H_VRAM);
    nv4_method(r, 2, 0x300, 0x0a | (4u << 16) | (4u << 24)); /* A8R8G8B8, 16x16 */
    nv4_method(r, 2, 0x304, SWIZZLED_AT);
    if (tnt->context_methods)
        nv4_method(r, 1, method, H_SWIZZLED);
}

/* An object whose 2D surface is a swizzled one (52h, word A bit 14) draws into it, in its format, whatever the
   surface pair holds: the indexed images, whose surface method takes a swizzled surface (envytools' SURF2D_SWZOK: 60h
   and 64h), and the others, which take one when DEBUG_3 bit 23 (DMA_CHECK) is clear and keep it. Each class here draws
   pixels (1, 1) to (4, 1) into a 16x16 A8R8G8B8 swizzled surface over an R5G6B5 pair. Before, each stayed in CACHE1
   at its first draw. */
static void
test_2d_swizzled_destinations(void)
{
    static const uint32_t argb[4]   = { 0x80ff0000, 0x4000ff00, 0xc00000ff, 0xff123456 };
    static const uint16_t rgb565[4] = { 0xf800, 0x07e0, 0x001f, 0x1234 };
    enum { SOLID,
           IMAGE,
           PALETTE,
           COPY };
    static const struct {
        uint32_t word0, word1, surface_method;
        unsigned board, kind, count;
        uint32_t methods[11][2];
    } cases[] = {
        { 0x0101805e, 0,      0x198, NV3_RIG_TNT,  SOLID,   4,  { { 0x300, 3 }, { 0x304, 0xff123456 }, { 0x400, 0x00010001 }, { 0x404, 0x00010004 } }                                                                                                                                                         },
        { 0x0101805c, 0,      0x198, NV3_RIG_TNT,  SOLID,   4,  { { 0x300, 3 }, { 0x304, 0xff123456 }, { 0x400, 0x00010001 }, { 0x404, 0x00010005 } }                                                                                                                                                         },
        { 0x0101804a, 0x0001, 0x198, NV3_RIG_TNT,  SOLID,   7,  { { 0x300, 3 }, { 0x7ec, 0 }, { 0x7f0, 0x00640064 }, { 0x7f4, 0xff123456 }, { 0x7f8, 0x00010004 }, { 0x7fc, 0x00010001 }, { 0x800, 0xffffffff } }                                                                                             },
        { 0x01018061, 0x0d00, 0x19c, NV3_RIG_TNT,  IMAGE,   7,  { { 0x304, 0x00010001 }, { 0x308, 0x00010004 }, { 0x30c, 0x00010004 }, { 0x400, 0x80ff0000 }, { 0x404, 0x4000ff00 }, { 0x408, 0xc00000ff }, { 0x40c, 0xff123456 } }                                                                           },
        { 0x01018060, 0x0d00, 0x1a0, NV3_RIG_TNT,  PALETTE, 6,  { { 0x3ec, 0 }, { 0x3f0, 0x8000 }, { 0x3f4, 0x00010001 }, { 0x3f8, 0x00010004 }, { 0x3fc, 0x00010004 }, { 0x400, 0x03020100 } }                                                                                                               },
        { 0x01018076, 0,      0x198, NV3_RIG_TNT,  IMAGE,   11, { { 0x300, 4 }, { 0x304, 0x00010004 }, { 0x308, 0x00100000 }, { 0x30c, 0x00100000 }, { 0x310, 0 }, { 0x314, 0x00400040 }, { 0x318, 0x00100010 }, { 0x400, 0x80ff0000 }, { 0x404, 0x4000ff00 }, { 0x408, 0xc00000ff }, { 0x40c, 0xff123456 } } },
        { 0x0101805f, 0,      0x19c, NV3_RIG_TNT,  COPY,    3,  { { 0x300, 0x00080001 }, { 0x304, 0x00010001 }, { 0x308, 0x00010004 } }                                                                                                                                                                       },
        { 0x01018064, 0x0d00, 0x1a0, NV3_RIG_TNT2, PALETTE, 6,  { { 0x3ec, 0 }, { 0x3f0, 0x8000 }, { 0x3f4, 0x00010001 }, { 0x3f8, 0x00010004 }, { 0x3fc, 0x00010004 }, { 0x400, 0x03020100 } }                                                                                                               },
        { 0x01018065, 0x0d00, 0x19c, NV3_RIG_TNT2, IMAGE,   7,  { { 0x304, 0x00010001 }, { 0x308, 0x00010004 }, { 0x30c, 0x00010004 }, { 0x400, 0x80ff0000 }, { 0x404, 0x4000ff00 }, { 0x408, 0xc00000ff }, { 0x40c, 0xff123456 } }                                                                           },
    };
    const unsigned around[][2] = {
        { 0, 1 },
        { 5, 1 },
        { 1, 0 },
        { 1, 2 }
    };
    const uint32_t surface = SWIZZLED_AT;

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (tnt->board < cases[c].board)
            continue;
        nv3_rig_t     *r    = nv4_2d_setup(4, cases[c].word0, cases[c].word1);
        uint8_t       *vram = nv3_rig_vram(r);
        const unsigned cls  = cases[c].word0 & 0xff;
        uint32_t       expected[4];

        for (unsigned i = 0; i < 4; i++) {
            expected[i] = cases[c].kind == SOLID ? solid_stored(3, 10, argb[3]) : cases[c].kind == COPY ? blit_stored(4, 10, rgb565[i])
                                                                                                        : argb[i];
            if (cases[c].kind == PALETTE)
                put32(r, 0x8000 + 4 * i, argb[i]);
            if (cases[c].kind == COPY)
                memcpy(vram + 8 * SURFACE_PITCH + 2 * (1 + i), &rgb565[i], 2);
        }
        if (cases[c].kind == PALETTE) {
            wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* the palette's DMA object: the VRAM one */
            nv4_method(r, 1, 0, H_DRAW);
        }
        bind_swizzled(r, cases[c].surface_method);
        for (unsigned m = 0; m < cases[c].count; m++)
            nv4_method(r, 1, cases[c].methods[m][0], cases[c].methods[m][1]);

        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x: CACHE1 PUT %03x GET %03x, INTR %08x NSOURCE %08x", cls,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400108));
        for (unsigned i = 0; i < 4; i++) {
            const uint32_t got = vram32(r, surface + 4 * swizzled_index(1 + i, 1));
            CHECK(got == expected[i], "class %02x: pixel (%u, 1) %08x, expected %08x", cls, 1 + i, got, expected[i]);
        }
        for (unsigned i = 0; i < 4; i++) {
            const uint32_t got = vram32(r, surface + 4 * swizzled_index(around[i][0], around[i][1]));
            CHECK(!got, "class %02x: pixel (%u, %u) %08x", cls, around[i][0], around[i][1], got);
        }
        CHECK(!vram16_at(r, SURFACE_PITCH + 2) && !vram16_at(r, SURFACE_PITCH + 8), "class %02x: the pair drawn %04x %04x",
              cls, vram16_at(r, SURFACE_PITCH + 2), vram16_at(r, SURFACE_PITCH + 8));
        nv3_rig_destroy(r);
    }
}

/* SIFM's PITCH (404h) keeps ORIGIN's bits 17:16 and FILTER's bit 24, the pitch below; another ORIGIN or FILTER is a
   data error, and so is a pitch from 2000h on 77h and 63h, and on NV3's 37h, which leaves ORIGIN and FILTER as they
   are (envytools' MthdSifmPitch). ORIGIN 1 samples at the centre of each pixel, any other value at its corner, as
   NV3's SIFM does. Y8 and AY8 sources (89h's FORMAT 8 and 9) give their byte to every color channel, AY8 to alpha
   too. A swizzled destination takes any scale, filter, operation and format. A pitch of 0 reads the first row again,
   and an image of no width or height, a data error at 400h, draws nothing. Before, each of these stayed in CACHE1. */
static void
test_2d_sifm_values(void)
{
    static const uint32_t xrgb[2] = { 0x00ff0000, 0x0000ff00 };
    static const uint8_t  luma[2] = { 0x5a, 0xa5 };
    static const struct {
        const char *what;
        uint32_t    cls, format, in_size, pitch, step, out_size;
        unsigned    board;
        int         swizzled, column, data_error;
        uint32_t    expected[4]; /* pixels from (1, 1) on, along the row, or down the column */
    } cases[] = {
        { "ORIGIN 1",         0x77, 4, 0x00010002, 0x00010008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 0, { 0xf800, 0x07e0, 0x07e0, 0x07e0 }                 },
        { "ORIGIN 2",         0x77, 4, 0x00010002, 0x00020008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 0, { 0xf800, 0xf800, 0x07e0, 0x07e0 }                 },
        { "ORIGIN 0",         0x77, 4, 0x00010002, 0x00000008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 1, { 0xf800, 0xf800, 0x07e0, 0x07e0 }                 },
        { "ORIGIN 3",         0x77, 4, 0x00010002, 0x00030008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 1, { 0xf800, 0xf800, 0x07e0, 0x07e0 }                 },
        { "FILTER 2",         0x77, 4, 0x00010002, 0x02010008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 1, { 0xf800, 0x07e0, 0x07e0, 0x07e0 }                 },
        { "37h's PITCH",      0x37, 4, 0x00010002, 0x01010008, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 1, { 0xf800, 0xf800, 0x07e0, 0x07e0 }                 },
        { "pitch 2000h",      0x77, 4, 0x00010002, 0x00022000, 0x80000,  0x00010004, NV3_RIG_TNT,        0, 0, 1, { 0xf800, 0xf800, 0x07e0, 0x07e0 }                 },
        { "Y8",               0x89, 8, 0x00010002, 0x00020002, 0x100000, 0x00010002, NV3_RIG_GEFORCE256, 1, 0, 0, { 0xff5a5a5a, 0xffa5a5a5 }                         },
        { "AY8",              0x89, 9, 0x00010002, 0x00020002, 0x100000, 0x00010002, NV3_RIG_GEFORCE256, 1, 0, 0, { 0x5a5a5a5a, 0xa5a5a5a5 }                         },
        { "swizzled, scaled", 0x77, 4, 0x00010002, 0x00020008, 0x80000,  0x00010004, NV3_RIG_TNT,        1, 0, 0, { 0xffff0000, 0xffff0000, 0xff00ff00, 0xff00ff00 } },
        { "pitch 0",          0x77, 4, 0x00020002, 0x00020000, 0x100000, 0x00020001, NV3_RIG_TNT,        0, 1, 0, { 0xf800, 0xf800 }                                 },
        { "no width",         0x77, 4, 0x00010000, 0x00020008, 0x100000, 0x00010001, NV3_RIG_TNT,        0, 0, 0, { 0 }                                              },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (tnt->board < cases[c].board)
            continue;
        const int      luma_source = cases[c].format >= 8;
        const unsigned count       = (cases[c].column ? cases[c].out_size >> 16 : cases[c].out_size & 0xffff);
        nv3_rig_t     *r           = nv4_2d_setup(4, 0x01018000 | cases[c].cls, 0);

        wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
        nv4_method(r, 1, 0, H_DRAW);
        if (cases[c].swizzled)
            bind_swizzled(r, 0x198);
        for (unsigned i = 0; i < 2; i++) {
            if (luma_source)
                nv3_rig_vram(r)[0x8000 + i] = luma[i];
            else
                put32(r, 0x8000 + 4 * i, xrgb[i]);
        }
        nv4_method(r, 1, 0x300, cases[c].format);
        nv4_method(r, 1, 0x308, 0);
        nv4_method(r, 1, 0x30c, 0x00400040);
        nv4_method(r, 1, 0x310, 0x00010001); /* x 1, y 1 */
        nv4_method(r, 1, 0x314, cases[c].out_size);
        nv4_method(r, 1, 0x318, cases[c].step);
        nv4_method(r, 1, 0x31c, cases[c].step);
        nv4_method(r, 1, 0x400, cases[c].in_size);
        nv4_method(r, 1, 0x404, cases[c].pitch);
        nv4_method(r, 1, 0x408, 0x8000);
        nv4_method(r, 1, 0x40c, 0);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !(rd(r, 0x400100) & tnt->error_intr),
              "%s: CACHE1 PUT %03x GET %03x, INTR %08x", cases[c].what, rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100));
        for (unsigned i = 0; i < 4; i++) {
            const unsigned x        = 1 + (cases[c].column ? 0 : i);
            const unsigned y        = 1 + (cases[c].column ? i : 0);
            const uint32_t expected = i < count ? cases[c].expected[i] : 0;
            const uint32_t got      = cases[c].swizzled ? vram32(r, SWIZZLED_AT + 4 * swizzled_index(x, y)) : vram16_at(r, y * SURFACE_PITCH + 2 * x);
            CHECK(got == expected, "%s: pixel (%u, %u) %08x, expected %08x", cases[c].what, x, y, got, expected);
        }
        nv3_rig_destroy(r);

        /* With DEBUG_3 bit 20 the value is a data error, or not. */
        r = nv4_2d_setup(4, 0x01018000 | cases[c].cls, 0);
        wr(r, 0x40008c, rd(r, 0x40008c) | (1u << 20));
        nv4_method(r, 1, 0x400, cases[c].in_size);
        nv4_method(r, 1, 0x404, cases[c].pitch);
        const int raised = (rd(r, 0x400100) & tnt->error_intr) && (rd(r, 0x400108) & 2);
        CHECK(raised == (cases[c].data_error || !(cases[c].in_size & 0xffff)), "%s: INTR %08x NSOURCE %08x",
              cases[c].what, rd(r, 0x400100), rd(r, 0x400108));
        nv3_rig_destroy(r);
    }
}

#define H_BETA  0x1011u
#define H_BETA4 0x1012u

/* x * f / 255 rounded to the nearest, half down, as the model weighs a channel. */
static unsigned
weighed(unsigned x, unsigned f)
{
    return (x * f + 127) / 255;
}

/* What the model stores for source s over destination d, both A8R8G8B8, under an operation that blends (2, 4 and 5)
   or under 6 and 7, which keep d. BLEND_AND weighs s by its alpha times beta and d by one less that, its alpha by the
   weighed alpha; SRCCOPY_PREMULT scales each channel by BETA4's; BLEND_PREMULT adds d weighed by one less the scaled
   alpha. Each product rounds, and each sum saturates. */
static uint32_t
blend_stored(unsigned operation, uint32_t s, uint32_t d, unsigned beta, uint32_t beta4)
{
    if (operation > 5)
        return d;
    const unsigned alpha  = weighed(s >> 24, operation == 2 ? beta : beta4 >> 24);
    uint32_t       stored = 0;

    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned channel     = (s >> shift) & 0xff;
        const unsigned source      = shift == 24 ? alpha : operation == 2 ? channel
                                                                          : weighed(channel, (beta4 >> shift) & 0xff);
        const unsigned destination = (d >> shift) & 0xff;
        const unsigned c           = operation == 4 ? source : operation == 2 ? weighed(source, alpha) + weighed(destination, 255 - alpha)
                                                                              : source + weighed(destination, 255 - alpha);
        stored |= (uint32_t) (c > 255 ? 255 : c) << shift;
    }
    return stored;
}

/* Every 2D draw takes every operation (envytools' MthdOperation: 0-5, bits 2:0 kept). The blending ones, BLEND_AND
   (2) with NV1's beta (12h), SRCCOPY_PREMULT (4) and BLEND_PREMULT (5) with BETA4 (72h), weigh a solid color as
   alpha FFh and an image or blit pixel by its own alpha; 6 and 7 leave the destination as it is. Before, a rectangle,
   line, GDI bitmap or blit under 2, 4 or 5, and an image under 2, stayed in CACHE1. Draws one pixel at (1, 1) of an
   A8R8G8B8 pair over a destination of alpha 80h. */
static void
test_2d_blend_operations(void)
{
    static const unsigned operations[] = { 2, 4, 5, 6 };
    static const struct {
        const char *what;
        uint32_t    word0, word1;
        int         solid, blit, scaled;
        unsigned    count;
        uint32_t    methods[12][2];
    } cases[] = {
        { "rectangle 5Eh",  0x0100005e, 0x0e00, 1, 0, 0, 3,  { { 0x304, 0x00ff8000 }, { 0x400, 0x00010001 }, { 0x404, 0x00010001 } }                                                                                                                                                      },
        { "line 5Ch",       0x0100005c, 0x0e00, 1, 0, 0, 3,  { { 0x304, 0x00ff8000 }, { 0x400, 0x00010001 }, { 0x404, 0x00010002 } }                                                                                                                                                      },
        { "GDI bitmap 4Ah", 0x0100004a, 0x0e01, 1, 0, 0, 6,  { { 0x7ec, 0 }, { 0x7f0, 0x00640064 }, { 0x7f4, 0x00ff8000 }, { 0x7f8, 0x00010001 }, { 0x7fc, 0x00010001 }, { 0x800, 0xffffffff } }                                                                                          },
        { "IFC 61h",        0x01000061, 0x0d00, 0, 0, 0, 4,  { { 0x304, 0x00010001 }, { 0x308, 0x00010001 }, { 0x30c, 0x00010001 }, { 0x400, 0x80ff8040 } }                                                                                                                               },
        { "SIFM 77h",       0x01000077, 0,      0, 0, 1, 11, { { 0x300, 3 }, { 0x308, 0 }, { 0x30c, 0x00400040 }, { 0x310, 0x00010001 }, { 0x314, 0x00010001 }, { 0x318, 0x100000 }, { 0x31c, 0x100000 }, { 0x400, 0x00010001 }, { 0x404, 0x00010004 }, { 0x408, 0x8000 }, { 0x40c, 0 } } },
        { "blit 5Fh",       0x0100005f, 0,      0, 1, 0, 3,  { { 0x300, 0x00080001 }, { 0x304, 0x00010001 }, { 0x308, 0x00010001 } }                                                                                                                                                      },
    };
    const uint32_t destination = 0x80204060;
    const uint32_t solid       = 0xffff8000; /* X8R8G8B8 00FF8000h, alpha FFh */
    const uint32_t pixel       = 0x80ff8040;
    const unsigned beta        = 0x80;
    const uint32_t beta4       = 0x80c04020;

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        for (unsigned o = 0; o < sizeof(operations) / sizeof(operations[0]); o++) {
            const unsigned operation = operations[o];
            nv3_rig_t     *r         = nv4_2d_setup(0xa, cases[c].word0 | operation << 15, cases[c].word1);
            const uint32_t expected  = blend_stored(operation, cases[c].solid ? solid : pixel, destination, beta, beta4);

            nv4_ramht(r, H_BETA, 0x14b00);
            wr(r, NV4_PRAMIN + 0x14b00, 0x12);
            nv4_ramht(r, H_BETA4, 0x14b40);
            wr(r, NV4_PRAMIN + 0x14b40, 0x72);
            nv4_method(r, 2, 0, H_BETA);
            nv4_method(r, 2, 0x300, beta << 23);
            nv4_method(r, 3, 0, H_BETA4);
            nv4_method(r, 3, 0x300, beta4);
            for (unsigned x = 0; x < 3; x++)
                put32(r, SURFACE_PITCH + 4 * x, destination);
            if (cases[c].blit)
                put32(r, 8 * SURFACE_PITCH + 4, pixel);
            if (cases[c].scaled) {
                put32(r, 0x8000, pixel);
                wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source */
                nv4_method(r, 1, 0, H_DRAW);
            }
            for (unsigned m = 0; m < cases[c].count; m++)
                nv4_method(r, 1, cases[c].methods[m][0], cases[c].methods[m][1]);

            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !(rd(r, 0x400100) & tnt->error_intr),
                  "%s, operation %u: CACHE1 PUT %03x GET %03x, INTR %08x NSOURCE %08x", cases[c].what, operation,
                  rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400108));
            CHECK(vram32(r, SURFACE_PITCH + 4) == expected, "%s, operation %u: pixel %08x, expected %08x",
                  cases[c].what, operation, vram32(r, SURFACE_PITCH + 4), expected);
            CHECK(vram32(r, SURFACE_PITCH) == destination && vram32(r, SURFACE_PITCH + 8) == destination,
                  "%s, operation %u: around it %08x %08x", cases[c].what, operation, vram32(r, SURFACE_PITCH),
                  vram32(r, SURFACE_PITCH + 8));
            nv3_rig_destroy(r);
        }
    }

    /* Bitmaps of two rows, MSB first, under BLEND_AND: GDI's group C (3 bits a row, clear bits transparent) and group E
       (rows of a byte, clear bits the background), set bits 101 over 010. */
    static const struct {
        const char *what;
        unsigned    count;
        uint32_t    methods[8][2];
    } bitmaps[] = {
        { "group C", 6, { { 0x7ec, 0 }, { 0x7f0, 0x00640064 }, { 0x7f4, 0x00ff8000 }, { 0x7f8, 0x00020003 }, { 0x7fc, 0x00010001 }, { 0x800, 0x000000a8 } }                                               },
        { "group E", 8, { { 0xbe4, 0 }, { 0xbe8, 0x00640064 }, { 0xbec, 0x000080ff }, { 0xbf0, 0x00ff8000 }, { 0xbf4, 0x00020003 }, { 0xbf8, 0x00020003 }, { 0xbfc, 0x00010001 }, { 0xc00, 0x000040a0 } } },
    };
    const uint32_t background = 0xff0080ff;

    for (unsigned b = 0; b < sizeof(bitmaps) / sizeof(bitmaps[0]); b++) {
        nv3_rig_t *r = nv4_2d_setup(0xa, 0x0100004a | 2u << 15, 0x0e01);

        nv4_ramht(r, H_BETA, 0x14b00);
        wr(r, NV4_PRAMIN + 0x14b00, 0x12);
        nv4_method(r, 2, 0, H_BETA);
        nv4_method(r, 2, 0x300, beta << 23);
        for (unsigned y = 1; y < 3; y++)
            for (unsigned x = 0; x < 5; x++)
                put32(r, y * SURFACE_PITCH + 4 * x, destination);
        for (unsigned m = 0; m < bitmaps[b].count; m++)
            nv4_method(r, 1, bitmaps[b].methods[m][0], bitmaps[b].methods[m][1]);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "%s: CACHE1 PUT %03x GET %03x", bitmaps[b].what, rd(r, 0x3210),
              rd(r, 0x3270));
        for (unsigned y = 1; y < 3; y++) {
            for (unsigned x = 0; x < 5; x++) {
                const int      inside   = x >= 1 && x < 4;
                const int      set      = inside && ((x - 1) % 2 == 0) == (y == 1);
                const uint32_t expected = set ? blend_stored(2, solid, destination, beta, beta4) : inside && b == 1 ? blend_stored(2, background, destination, beta, beta4)
                                                                                                                    : destination;
                CHECK(vram32(r, y * SURFACE_PITCH + 4 * x) == expected, "%s: pixel (%u, %u) %08x, expected %08x",
                      bitmaps[b].what, x, y, vram32(r, y * SURFACE_PITCH + 4 * x), expected);
            }
        }
        nv3_rig_destroy(r);
    }
}

/* SRCCOPY_AND (operation 0) drops a source pixel of alpha 0 (envytools' PGRAPH class list: 64h, "source copy with
   0-alpha discard"): a blit from an A8R8G8B8 pair, A8R8G8B8 and A1R5G5B5 images, stretched and scaled ones, and an
   indexed one's palette entries. Each draws pixels of alpha 0 and 80h (A1R5G5B5: 0 and 1) at (1, 1) and (2, 1) of an
   A8R8G8B8 pair; under SRCCOPY (3) both store. X8R8G8B8 pixels have no alpha, in an image or an X8R8G8B8 pair, nor
   do the solid shapes' and the GDI's colours, which come in X formats only (envytools' MthdSolidFormat): a top byte
   of 0 stores under SRCCOPY_AND as under SRCCOPY. Before, SRCCOPY_AND stored every pixel. */
static void
test_2d_srccopy_and(void)
{
    static const struct {
        const char *what;
        uint32_t    word0, word1, surface;
        int         keeps, solid, blit, scaled, palette; /* keeps: SRCCOPY_AND stores what SRCCOPY does */
        uint32_t    pixels[2];                           /* the source's, at its point; a solid colour's at [0] */
        unsigned    count;
        uint32_t    methods[12][2];
    } cases[] = {
        { "IFC 61h A8R8G8B8",          0x01000061, 0x0d00, 0xa, 0, 0, 0, 0, 0, { 0x00ff8040, 0x80ff8040 }, 5,  { { 0x304, 0x00010001 }, { 0x308, 0x00010002 }, { 0x30c, 0x00010002 }, { 0x400, 0x00ff8040 }, { 0x404, 0x80ff8040 } }                                                                                                        },
        { "IFC 61h A1R5G5B5",          0x01000061, 0x0600, 0xa, 0, 0, 0, 0, 0, { 0x7c00, 0xfc00 },         4,  { { 0x304, 0x00010001 }, { 0x308, 0x00010002 }, { 0x30c, 0x00010002 }, { 0x400, 0xfc007c00 } }                                                                                                                               },
        { "SIFC 76h A8R8G8B8",         0x01000076, 0,      0xa, 0, 0, 0, 0, 0, { 0x00ff8040, 0x80ff8040 }, 9,  { { 0x300, 4 }, { 0x304, 0x00010002 }, { 0x308, 0x00100000 }, { 0x30c, 0x00100000 }, { 0x310, 0 }, { 0x314, 0x00400040 }, { 0x318, 0x00100010 }, { 0x400, 0x00ff8040 }, { 0x404, 0x80ff8040 } }                              },
        { "SIFM 77h A8R8G8B8",         0x01000077, 0,      0xa, 0, 0, 0, 1, 0, { 0x00ff8040, 0x80ff8040 }, 11, { { 0x300, 3 }, { 0x308, 0 }, { 0x30c, 0x00400040 }, { 0x310, 0x00010001 }, { 0x314, 0x00010002 }, { 0x318, 0x100000 }, { 0x31c, 0x100000 }, { 0x400, 0x00010002 }, { 0x404, 0x00010008 }, { 0x408, 0x8000 }, { 0x40c, 0 } } },
        { "SIFM 77h A1R5G5B5",         0x01000077, 0,      0xa, 0, 0, 0, 1, 0, { 0x7c00, 0xfc00 },         11, { { 0x300, 1 }, { 0x308, 0 }, { 0x30c, 0x00400040 }, { 0x310, 0x00010001 }, { 0x314, 0x00010002 }, { 0x318, 0x100000 }, { 0x31c, 0x100000 }, { 0x400, 0x00010002 }, { 0x404, 0x00010004 }, { 0x408, 0x8000 }, { 0x40c, 0 } } },
        { "IIFC 60h A8R8G8B8 palette", 0x01000060, 0x0d00, 0xa, 0, 0, 0, 0, 1, { 0x00ff8040, 0x80ff8040 }, 6,  { { 0x3ec, 0 }, { 0x3f0, 0x8000 }, { 0x3f4, 0x00010001 }, { 0x3f8, 0x00010002 }, { 0x3fc, 0x00010002 }, { 0x400, 0x00000100 } }                                                                                              },
        { "blit 5Fh from A8R8G8B8",    0x0100005f, 0,      0xa, 0, 0, 1, 0, 0, { 0x00ff8040, 0x80ff8040 }, 3,  { { 0x300, 0x00080001 }, { 0x304, 0x00010001 }, { 0x308, 0x00010002 } }                                                                                                                                                      },
        { "IFC 61h X8R8G8B8",          0x01000061, 0x0e00, 0xa, 1, 0, 0, 0, 0, { 0x00ff8040, 0x00102030 }, 5,  { { 0x304, 0x00010001 }, { 0x308, 0x00010002 }, { 0x30c, 0x00010002 }, { 0x400, 0x00ff8040 }, { 0x404, 0x00102030 } }                                                                                                        },
        { "blit 5Fh from X8R8G8B8",    0x0100005f, 0,      6,   1, 0, 1, 0, 0, { 0x00ff8040, 0x00102030 }, 3,  { { 0x300, 0x00080001 }, { 0x304, 0x00010001 }, { 0x308, 0x00010002 } }                                                                                                                                                      },
        { "rectangle 5Eh",             0x0100005e, 0x0e00, 0xa, 1, 1, 0, 0, 0, { 0x00ff8000 },             3,  { { 0x304, 0x00ff8000 }, { 0x400, 0x00010001 }, { 0x404, 0x00010001 } }                                                                                                                                                      },
        { "GDI bitmap 4Ah",            0x0100004a, 0x0e01, 0xa, 1, 1, 0, 0, 0, { 0x00ff8000 },             6,  { { 0x7ec, 0 }, { 0x7f0, 0x00640064 }, { 0x7f4, 0x00ff8000 }, { 0x7f8, 0x00010001 }, { 0x7fc, 0x00010001 }, { 0x800, 0xffffffff } }                                                                                          },
    };
    const uint32_t destination = 0x11223344;

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        uint32_t stored[2][2]; /* [SRCCOPY_AND, SRCCOPY][pixel] */
        for (unsigned o = 0; o < 2; o++) {
            nv3_rig_t     *r     = nv4_2d_setup(cases[c].surface, cases[c].word0 | (o ? 3u : 0u) << 15, cases[c].word1);
            const int      half  = cases[c].pixels[0] < 0x10000 && cases[c].pixels[1] < 0x10000 && !cases[c].solid;
            const unsigned bytes = half ? 2 : 4; /* a scaled source's pixels: A1R5G5B5 or A8R8G8B8 */

            for (unsigned x = 0; x < 4; x++)
                put32(r, SURFACE_PITCH + 4 * x, destination);
            for (unsigned i = 0; i < 2 && !cases[c].solid; i++) {
                if (cases[c].blit)
                    put32(r, 8 * SURFACE_PITCH + 4 + 4 * i, cases[c].pixels[i]);
                if (cases[c].palette)
                    put32(r, 0x8000 + 4 * i, cases[c].pixels[i]);
                if (cases[c].scaled)
                    memcpy(nv3_rig_vram(r) + 0x8000 + bytes * i, &cases[c].pixels[i], bytes);
            }
            if (cases[c].scaled || cases[c].palette) {
                wr(r, NV4_PRAMIN + 0x147e8, 0x1473); /* DMA object A: the source, or the palette */
                nv4_method(r, 1, 0, H_DRAW);
            }
            for (unsigned m = 0; m < cases[c].count; m++)
                nv4_method(r, 1, cases[c].methods[m][0], cases[c].methods[m][1]);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !(rd(r, 0x400100) & tnt->error_intr),
                  "%s, operation %u: CACHE1 PUT %03x GET %03x, INTR %08x", cases[c].what, o ? 3 : 0, rd(r, 0x3210),
                  rd(r, 0x3270), rd(r, 0x400100));
            stored[o][0] = vram32(r, SURFACE_PITCH + 4);
            stored[o][1] = vram32(r, SURFACE_PITCH + 8);
            CHECK(vram32(r, SURFACE_PITCH) == destination && vram32(r, SURFACE_PITCH + 12) == destination,
                  "%s, operation %u: around it %08x %08x", cases[c].what, o ? 3 : 0, vram32(r, SURFACE_PITCH),
                  vram32(r, SURFACE_PITCH + 12));
            nv3_rig_destroy(r);
        }
        for (unsigned i = 0; i < (cases[c].solid ? 1u : 2u); i++) {
            const uint32_t expected = !i && !cases[c].keeps ? destination : stored[1][i];
            CHECK(stored[1][i] != destination, "%s: SRCCOPY stores pixel %u (%08x)", cases[c].what, i, stored[1][i]);
            CHECK(stored[0][i] == expected, "%s: SRCCOPY_AND pixel %u %08x, not %08x", cases[c].what, i, stored[0][i],
                  expected);
        }
    }
}

/* Celsius's methods never wait on a value (envytools' pgraph_class_celsius.cc). A state value it does not take, and a
   state method inside a primitive, is a warning: the method is taken without effect and NOTIFY bits 30:28 keep the
   first warning's code (1 a value it does not take, 2 one out of range, 4 inside a primitive). WARNING (108h) arms the
   report, and takes 0-2. VERTEX_DMA (18Ch) and STATE_DMA (190h) of another class are data errors under DEBUG_3 bit 23;
   a vertex DMA object neither paged nor linear raises PGRAPH_INTR bit 10, and an unaligned one is a protection error.
   SYNC (110h) takes any value. Before, each of these stayed in CACHE1. COLOR_MATERIAL checks only its value; the fog
   plane, shininess and light colours load inside a primitive. Before, most state methods took any value, and inside a
   primitive too. */
static void
test_3d_celsius_state_methods(void)
{
    const uint32_t checks = (1u << 20) | (1u << 23);
    const int      nv15   = tnt->board >= NV3_RIG_GEFORCE2;
    const uint32_t cls    = nv15 ? 0x96 : 0x56;
    const struct {
        uint32_t    begin, method, value, nsource, intr, notify;
        int         nv15_only;
        const char *what;
    } cases[] = {
        { 0, 0x108,  2,          0, 0,     0x03000000, 0, "WARNING 2"                              },
        { 0, 0x108,  3,          2, 0,     0,          0, "WARNING 3"                              },
        { 0, 0x110,  1,          0, 0,     0,          0, "SYNC 1"                                 },
        { 0, 0x18c,  H_VRAM,     0, 0,     0,          0, "VERTEX_DMA 3Dh"                         },
        { 0, 0x18c,  H_SURFACE,  6, 0x400, 0,          0, "VERTEX_DMA 42h"                         },
        { 0, 0x190,  H_SURFACE,  2, 0,     0,          0, "STATE_DMA 42h"                          },
        { 0, 0x2ac,  5,          0, 0,     0,          0, "TEX_COLOR_KEY"                          },
        { 0, 0x2b4,  2,          2, 0,     0,          0, "CLIP_RECT_MODE 2"                       },
        { 0, 0x3ec,  0x200,      0, 0,     0x20000000, 0, "POINT_SIZE 200h"                        },
        { 0, 0x3f0,  4,          2, 0,     0,          0, "3F0h 4"                                 },
        { 0, 0x3f4,  2,          2, 0,     0,          0, "FLATSHADE_FIRST 2"                      },
        { 0, 0x3f8,  4,          0, 0,     0x10000000, 0, "3F8h 4"                                 },
        { 0, 0x6f8,  0x3f800000, 0, 0,     0,          0, "POINT_PARAMETER 0"                      },
        { 0, 0x17fc, 11,         0, 0,     0x10000000, 0, "BEGIN 11"                               },
        { 5, 0x17fc, 5,          0, 0,     0x40000000, 0, "BEGIN inside a primitive"               },
        { 5, 0xcf4,  0,          0, 0,     0x40000000, 0, "CF4h inside a primitive"                },
        { 5, 0x3ec,  8,          0, 0,     0x40000000, 0, "POINT_SIZE inside a primitive"          },
        { 5, 0x3f0,  4,          2, 0,     0x40000000, 0, "3F0h 4 inside a primitive"              },
        { 5, 0x358,  0,          0, 0,     0x40000000, 0, "COLOR_MASK inside a primitive"          },
        { 0, 0x30c,  3,          0, 0,     0x10000000, 0, "DEPTH_TEST_ENABLE 3"                    },
        { 5, 0x30c,  3,          0, 0,     0x50000000, 0, "DEPTH_TEST_ENABLE 3 inside a primitive" },
        { 0, 0x298,  0x10,       0, 0,     0x10000000, 0, "COLOR_MATERIAL 10h"                     },
        { 5, 0x298,  1,          0, 0,     0,          0, "COLOR_MATERIAL inside a primitive"      },
        { 0, 0x29c,  0x2600,     0, 0,     0x10000000, 0, "FOG_MODE 2600h"                         },
        { 0, 0x340,  0x100,      0, 0,     0x20000000, 0, "ALPHA_FUNC_REF 100h"                    },
        { 0, 0x344,  0x309,      0, 0,     0x10000000, 0, "BLEND_FUNC_SRC 309h"                    },
        { 0, 0x350,  0x8009,     0, 0,     0x10000000, 0, "BLEND_EQUATION 8009h"                   },
        { 0, 0x370,  0x1e04,     0, 0,     0x10000000, 0, "STENCIL_OP_FAIL 1E04h"                  },
        { 0, 0x380,  0x200,      0, 0,     0x20000000, 0, "LINE_WIDTH 200h"                        },
        { 0, 0x38c,  0x1b03,     0, 0,     0x10000000, 0, "POLYGON_MODE_FRONT 1B03h"               },
        { 0, 0x3c0,  0x855f,     0, 0,     0,          0, "TEX_GEN_MODE_S 855Fh"                   },
        { 0, 0x3c8,  0x2402,     0, 0,     0x10000000, 0, "TEX_GEN_MODE_R SPHERE_MAP"              },
        { 0, 0x3dc,  0x8511,     0, 0,     0x10000000, 0, "TEX_GEN_MODE_Q 1 NORMAL_MAP"            },
        { 0, 0x3e8,  8,          0, 0,     0x10000000, 0, "TL_MODE 8"                              },
        { 5, 0x400,  0,          0, 0,     0x40000000, 0, "MODELVIEW inside a primitive"           },
        { 5, 0x68c,  0,          0, 0,     0,          0, "FOG_PLANE inside a primitive"           },
        { 5, 0x6a0,  0,          0, 0,     0,          0, "MATERIAL_SHININESS inside a primitive"  },
        { 5, 0x800,  0,          0, 0,     0,          0, "LIGHT_AMBIENT inside a primitive"       },
        { 5, 0x824,  0,          0, 0,     0x40000000, 0, "LIGHT_LOCAL_RANGE inside a primitive"   },
        { 5, 0x17fc, 0,          0, 0,     0,          0, "END"                                    },
        { 0, 0x114,  1,          0, 0,     0,          1, "114h"                                   },
        { 0, 0xd44,  0x1600,     0, 0,     0x10000000, 1, "COLOR_LOGIC_OP_OP 1600h"                },
    };

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the NV10 family */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        if (cases[c].nv15_only && !nv15)
            continue;
        nv3_rig_t *r = nv4_2d_setup(4, cls, 0);

        wr(r, 0x40008c, rd(r, 0x40008c) | checks);
        if (cases[c].begin)
            nv4_method(r, 1, 0x17fc, cases[c].begin);
        nv4_method(r, 1, cases[c].method, cases[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == cases[c].nsource && (rd(r, 0x400100) & ~tnt->error_intr) == cases[c].intr && (rd(r, 0x400718) & 0x73000000) == cases[c].notify,
              "%s: CACHE1 PUT %03x GET %03x, NSOURCE %08x, INTR %08x, NOTIFY %08x", cases[c].what, rd(r, 0x3210),
              rd(r, 0x3270), rd(r, 0x400108), rd(r, 0x400100), rd(r, 0x400718));
        nv3_rig_destroy(r);
    }
}

/* WARNING (108h) arms the warning report, NOTIFY bit 24, and its 2 asks for the interrupt, bit 25, as NOTIFY's
   WRITE_AND_AWAKEN does bit 20. The first warning then completes the report: bit 24 clears, and with bit 25 NOTIFY rises
   with NSOURCE NOTIFICATION after the method is taken; NOTIFY's bits 30:28 keep its code. A later warning finds the
   report disarmed. The resource managers take that interrupt as a notification whose NOTIFY bits 16 and 20 are clear
   (nvHalGrGetNotifyData_NV10 in XP 29.57, the same test in Linux 71.86). envytools tests warnings only with the report
   disarmed. Before, an armed warning raised nothing. */
static void
test_3d_celsius_warning_report(void)
{
    const uint32_t cls = tnt->board >= NV3_RIG_GEFORCE2 ? 0x96 : 0x56;

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the NV10 family */
    for (uint32_t warning = 1; warning <= 2; warning++) {
        nv3_rig_t     *r     = nv4_2d_setup(4, cls, 0);
        const uint32_t intr  = warning == 2;
        const uint32_t awake = warning == 2 ? 0x02000000 : 0;

        nv4_method(r, 1, 0x108, warning);
        nv4_method(r, 1, 0x30c, 3); /* DEPTH_TEST_ENABLE 3: code 1 */
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400100) == intr && rd(r, 0x400108) == intr && (rd(r, 0x400718) & 0x73000000) == (0x10000000 | awake),
              "WARNING %u, then a warning: CACHE1 PUT %03x GET %03x, INTR %08x, NSOURCE %08x, NOTIFY %08x", warning,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400718));
        wr(r, 0x400100, rd(r, 0x400100));
        nv4_method(r, 1, 0x30c, 3);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100) && (rd(r, 0x400718) & 0x73000000) == (0x10000000 | awake),
              "WARNING %u, a second warning: CACHE1 PUT %03x GET %03x, INTR %08x, NOTIFY %08x", warning,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400718));
        nv3_rig_destroy(r);
    }
}

/* DMA_NOTIFY (180h) while a Celsius WARNING is armed (NOTIFY bit 24) raises ERROR with NSOURCE NOTIFY_IN_USE and
   NSTATUS STATE_IN_USE, FIFO access off: RAMIN's word B takes the notifier, the context cache keeps the old one
   (envytools' MthdDmaNotify, pgraph_grobj_set_dma_pre and _post, nv04_pgraph_blowup). With WARNING 0 the bind goes
   through. Before, it went through either way. */
static void
test_3d_notify_in_use(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* no WARNING */
    for (uint32_t warning = 0; warning < 2; warning++) {
        nv3_rig_t *r = nv4_2d_setup(4, tnt->board == NV3_RIG_GEFORCE2 ? 0x96 : 0x56, 0);

        nv4_method(r, 1, 0x108, warning);
        nv4_method(r, 1, 0x180, H_VRAM);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400108) == (warning ? 0x2000u : 0) && rd(r, 0x400104) == (warning ? 0x800u << 12 : 0) && rd(r, 0x400100) == (warning ? tnt->error_intr : 0) && rd(r, 0x400720) == !warning,
              "WARNING %u: CACHE1 PUT %03x GET %03x, NSOURCE %08x, NSTATUS %08x, INTR %08x, access %u", warning,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400100), rd(r, 0x400720));
        CHECK(rd(r, NV4_PRAMIN + 0x147e4) == 0x14730000u && rd(r, 0x400184) == (warning ? 0 : 0x14730000u),
              "WARNING %u: RAMIN word B %08x, cached %08x", warning, rd(r, NV4_PRAMIN + 0x147e4), rd(r, 0x400184));
        nv3_rig_destroy(r);
    }
}

/* A Celsius method that warns has no effect (envytools' pgraph_class_celsius.cc): BLEND_FUNC_ENABLE 2 and
   BLEND_EQUATION 8009h leave BLEND (400E80h), BLEND_COLOR inside a primitive leaves 400E84h, and a light's range
   (PIPE 7030h) keeps its value inside a primitive while its ambient colour (6800h) and the fog plane (6780h) load.
   The material factor row (03A8h, PIPE 6AA0h) loads inside a primitive on class 96h and warns on 56h. Before, each
   took the value, the enable's bit 0 and the equation as code 7. */
static void
test_3d_celsius_warnings_ignore(void)
{
    static const struct {
        uint32_t method, pipe;
        int      loads;
    } rows[] = {
        { 0x824, 0x7030, 0  },
        { 0x800, 0x6800, 1  },
        { 0x68c, 0x6780, 1  },
        { 0x3a8, 0x6aa0, -1 },
    };
    const int one = 0x3f800000;

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* no Celsius */
    const int  nv15 = tnt->board >= NV3_RIG_GEFORCE2;
    nv3_rig_t *r    = nv4_2d_setup(4, nv15 ? 0x96 : 0x56, 0);

    nv4_method(r, 1, 0x304, 1);
    nv4_method(r, 1, 0x350, 0x8007); /* MIN */
    const uint32_t blend = rd(r, 0x400e80);
    nv4_method(r, 1, 0x304, 2);
    nv4_method(r, 1, 0x350, 0x8009);
    CHECK(rd(r, 0x400e80) == blend, "BLEND %08x, was %08x", rd(r, 0x400e80), blend);
    nv4_method(r, 1, 0x34c, 0x11223344);
    nv4_method(r, 1, 0x17fc, 5);
    nv4_method(r, 1, 0x34c, 0x55667788);
    CHECK(rd(r, 0x400e84) == 0x11223344, "BLEND_COLOR %08x", rd(r, 0x400e84));
    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        const int loads = rows[i].loads < 0 ? nv15 : rows[i].loads;
        for (unsigned word = 0; word < 4; word++)
            nv4_method(r, 1, rows[i].method + 4 * word, one);
        wr(r, 0x400f50, rows[i].pipe);
        const uint32_t value = rd(r, 0x400f54);
        CHECK((value == (uint32_t) one) == loads, "%03xh inside a primitive: PIPE %04x %08x", rows[i].method,
              rows[i].pipe, value);
    }
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "CACHE1 PUT %03x GET %03x, INTR %08x", rd(r, 0x3210),
          rd(r, 0x3270), rd(r, 0x400100));
    nv3_rig_destroy(r);
}

/* Celsius's array and inline draw data without the state to draw it: outside a primitive, without a vertex DMA object,
   or without a vertex layout the inline stream carries, each is taken and draws nothing (envytools leaves such draws
   untested; NVIDIA's drivers set the arrays up first). Before, each stayed in CACHE1. */
static void
test_3d_celsius_draws_without_state(void)
{
    const uint32_t cls = tnt->board >= NV3_RIG_GEFORCE2 ? 0x96 : 0x56;
    const struct {
        uint32_t    begin, format, method, value;
        const char *what;
    } cases[] = {
        { 0, 0,     0xe00,  0x00010000, "DRAW_IDX16 outside a primitive"          },
        { 0, 0,     0x1100, 0,          "DRAW_IDX32 outside a primitive"          },
        { 0, 0,     0x1400, 0x02000000, "DRAW_ARRAYS outside a primitive"         },
        { 0, 0,     0x1800, 0,          "inline word outside a primitive"         },
        { 5, 0xc32, 0xe00,  0x00010000, "DRAW_IDX16 without a vertex DMA object"  },
        { 5, 0xc32, 0x1100, 0,          "DRAW_IDX32 without a vertex DMA object"  },
        { 5, 0xc32, 0x1400, 0x02000000, "DRAW_ARRAYS without a vertex DMA object" },
        { 5, 0,     0x1800, 0,          "inline word without a vertex layout"     },
    };

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the NV10 family */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = nv4_2d_setup(4, cls, 0);

        if (cases[c].format)
            nv4_method(r, 1, 0xd04, cases[c].format); /* position: three floats, 12 bytes apart */
        if (cases[c].begin)
            nv4_method(r, 1, 0x17fc, cases[c].begin);
        nv4_method(r, 1, cases[c].method, cases[c].value);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100) && !(rd(r, 0x400718) & 0x70000000),
              "%s: CACHE1 PUT %03x GET %03x, INTR %08x, NOTIFY %08x", cases[c].what, rd(r, 0x3210), rd(r, 0x3270),
              rd(r, 0x400100), rd(r, 0x400718));
        nv3_rig_destroy(r);
    }
}

/* Celsius reads its vertex arrays over the bus: from this PCI object, each array vertex's position, three floats, is a
   PCI transaction of 6 AGP clocks (15 ns). Before, the reads took no bus time. */
static void
test_3d_vertex_array_bus_time(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the NV10 family */
    nv3_rig_t *r = nv4_2d_setup(4, tnt->board >= NV3_RIG_GEFORCE2 ? 0x96 : 0x56, 0);

    nv4_system_object(r);
    nv4_method(r, 1, 0x18c, H_SYSTEM); /* VERTEX_DMA */
    nv4_method(r, 1, 0xd00, 0x100);    /* positions from 100h */
    nv4_method(r, 1, 0xd04, 0xc32);    /* three floats, 12 bytes apart */
    nv4_method(r, 1, 0x17fc, 5);       /* triangles */
    const uint64_t start = nv3_rig_now(r);
    nv4_method(r, 1, 0x1400, 0x02000000); /* vertices 0 to 2 */
    nv4_method(r, 1, 0x17fc, 0);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    CHECK(nv3_rig_bus_free(r) == start + 3 * (3 + 12 / 4) * 15, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* NV15's blit 9Fh never waits on a value. FLIP_SET_READ, FLIP_SET_WRITE and FLIP_MAX (120h-128h) take 0-7; from 8 it
   is a data error under DEBUG_3 bit 20, and the low three bits are stored all the same (envytools' MthdFlipSet).
   010Ch and FLIP_HEAD_INCR_READ (134h) for a head the chip lacks are taken without effect, and FLIP_WAIT (130h) does
   not look at its data (envytools leaves those untested). Before, all of them stayed in CACHE1. */
static void
test_2d_flip_values(void)
{
    const uint32_t data = 1u << 20;
    const struct {
        uint32_t    method, value, nsource, shift, field;
        const char *what;
    } cases[] = {
        { 0x120, 9,   2, 12, 1, "FLIP_SET_READ 9"            },
        { 0x124, 0xf, 2, 8,  7, "FLIP_SET_WRITE 0Fh"         },
        { 0x128, 8,   2, 16, 0, "FLIP_MAX 8"                 },
        { 0x10c, 0,   0, 12, 0, "010Ch"                      },
        { 0x134, 1,   0, 12, 0, "FLIP_HEAD_INCR_READ head 1" },
    };

    if (tnt->board < NV3_RIG_GEFORCE2)
        return; /* NV15 */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = ctx_object_method(0x9f, 0, data, cases[c].method, cases[c].value);

        CHECK(rd(r, 0x400108) == cases[c].nsource && !(rd(r, 0x400100) & ~tnt->error_intr) && ((rd(r, 0x400710) >> cases[c].shift) & 7) == cases[c].field,
              "%s: NSOURCE %08x, INTR %08x, SURFACE_TYPE %08x", cases[c].what, rd(r, 0x400108), rd(r, 0x400100),
              rd(r, 0x400710));
        nv3_rig_destroy(r);
    }

    nv3_rig_t *r = nv4_2d_setup(4, 0x9f, 0);

    nv4_method(r, 1, 0x120, 1);
    nv4_method(r, 1, 0x130, 1);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "FLIP_WAIT 1 with the indices apart: PUT %03x GET %03x",
          rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* FLIP_HEAD_INCR_READ (134h) for head 0 advances 9Fh's read index at the head's next vertical blank, so a FLIP_WAIT
   after it holds until then. Linux 71.86's X driver syncs an Xv blit to the vblank so (_nv000906X sets READ 0,
   WRITE 1, MAX 2; _nv000487X sends 12Ch, 134h = 0, NOP and 130h), and Win98 5.32's OpenGL its blit swaps. Before,
   134h advanced the index at once and FLIP_WAIT never held. */
static void
test_2d_flip_head_vblank(void)
{
    if (tnt->board < NV3_RIG_GEFORCE2)
        return; /* NV15 */
    nv3_rig_t *r = nv4_2d_setup(4, 0x9f, 0);

    nv4_method(r, 1, 0x120, 0);
    nv4_method(r, 1, 0x124, 1);
    nv4_method(r, 1, 0x128, 2);
    for (unsigned frame = 0; frame < 2; frame++) {
        nv4_method(r, 1, 0x12c, 0);
        nv4_method(r, 1, 0x134, 0);
        nv4_method(r, 1, 0x100, 0);
        nv4_method(r, 1, 0x130, 0);
        CHECK(rd(r, 0x3210) != rd(r, 0x3270) && ((rd(r, 0x400710) >> 12) & 7) == frame,
              "frame %u: FLIP_WAIT held before the vblank: PUT %03x GET %03x, SURFACE_TYPE %08x", frame, rd(r, 0x3210),
              rd(r, 0x3270), rd(r, 0x400710));
        nv3_rig_vblank(r, 0, 0);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && ((rd(r, 0x400710) >> 12) & 7) == (frame ^ 1),
              "frame %u: the vblank advanced the read index: PUT %03x GET %03x, SURFACE_TYPE %08x", frame,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400710));
    }
    nv3_rig_vblank(r, 0, 0);
    CHECK(((rd(r, 0x400710) >> 12) & 7) == 0, "a vblank with no 134h left the read index: SURFACE_TYPE %08x",
          rd(r, 0x400710));
    nv3_rig_destroy(r);
}

/* M2MF's methods never wait (envytools' pgraph_class_m2mf.cc). BUFFER_NOTIFY takes any value; without its notifier,
   input and output DMA objects it is a state error (STATE_INVALID under DEBUG_3 bit 28, 24 on the NV10 family) and
   copies nothing, as binding the output before the input is a state error. A line length from 400000h, a line count
   from 800h, an increment other than 1, 2 or 4, or from NV5 on a FORMAT bit above 10, is a data error, stored masked
   all the same. Before, BUFFER_NOTIFY without its objects or with a value above 1 stayed in CACHE1, and the other
   methods raised nothing. */
static void
test_2d_m2mf_methods(void)
{
    const int      nv10  = tnt->board >= NV3_RIG_GEFORCE256;
    const uint32_t data  = 1u << 20;
    const uint32_t state = nv10 ? 1u << 24 : 1u << 28;
    const struct {
        uint32_t    method, value, nsource;
        const char *what;
    } cases[] = {
        { 0x328, 0,        0x800,                             "BUFFER_NOTIFY 0 without objects" },
        { 0x328, 3,        0x800,                             "BUFFER_NOTIFY 3 without objects" },
        { 0x188, H_VRAM,   0x800,                             "output before input"             },
        { 0x31c, 0x400000, 2,                                 "LINE_LENGTH_IN 400000h"          },
        { 0x320, 0x800,    2,                                 "LINE_COUNT 800h"                 },
        { 0x324, 0x0103,   2,                                 "FORMAT 103h"                     },
        { 0x324, 0x10101,  tnt->board == NV3_RIG_TNT ? 0 : 2, "FORMAT 10101h"                   },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = ctx_object_method(0x39, 0, data | state, cases[c].method, cases[c].value);

        CHECK(rd(r, 0x400108) == cases[c].nsource, "%s: NSOURCE %08x", cases[c].what, rd(r, 0x400108));
        nv3_rig_destroy(r);
    }
}

/* The pattern's R5G5B5 colours (44h method 600h, two a word, the low half first) widen each 5-bit component by
   repeating its top bits, as R5G6B5's do (envytools' MthdPatternColorR5G5B5: x * 21h >> 2). Before, they went through
   the display's 15-bit table, which rounds x / 31 * 255 down: 16 gave 131, not 132. */
static void
test_2d_pattern_r5g5b5(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x00000044, 0);

    nv4_method(r, 1, 0x604, 0x7fff0000u | 16 << 10 | 4 << 5 | 30);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
    CHECK(rd(r, 0x400908) == (132u << 16 | 33 << 8 | 247), "colour 2 %06x", rd(r, 0x400908));
    CHECK(rd(r, 0x40090c) == 0xffffff, "colour 3 %06x", rd(r, 0x40090c));
    nv3_rig_destroy(r);
}

/* Hardware never holds a method (envytools' hwtest): it takes it or raises an error; only a few wait, on a condition
   (WAIT_FOR_IDLE while drawing, FLIP_WAIT while the indices match). Every method 100h-1FFCh of every class 01h-FFh,
   sent in turn with data 0 to one object of the class, with DEBUG_3 as NVIDIA's drivers write it (10D4FF31h on the
   TNT, FAD4FF31h on the TNT2, F5DE0830h on the NV10 family; the chip docs), leaves CACHE1 or raises a PGRAPH
   interrupt. Context methods bind the 2D surface, which most of them refuse. No object has a surface bound, so
   nothing draws. Before, 9.4k methods on the TNT and up to 20.3k on the GeForce2 stayed in CACHE1. */
static void
test_2d_methods_never_wait(void)
{
    const uint32_t debug_3 = tnt->board == NV3_RIG_TNT ? 0x10d4ff31u
        : tnt->board == NV3_RIG_TNT2                   ? 0xfad4ff31u
                                                       : 0xf5de0830u;
    unsigned       waits   = 0;

    for (unsigned id = 1; id < 0x100; id++) {
        nv3_rig_t *r = nv4_2d_setup(4, id, 0);

        wr(r, 0x40008c, debug_3);
        for (uint32_t method = 0x100; method < 0x2000; method += 4) {
            nv4_method(r, 1, method, (method & 0x1f80) == 0x180 ? H_SURFACE : 0);
            const uint32_t intr = rd(r, 0x400100);
            if (intr) {
                wr(r, 0x400108, rd(r, 0x400108));
                wr(r, 0x400104, rd(r, 0x400104));
                wr(r, 0x400100, intr);
                wr(r, 0x400720, 1);
            } else if (rd(r, 0x3210) != rd(r, 0x3270)) {
                if (waits++ < 16)
                    printf("class %02xh method %04xh waits\n", id, method);
                nv3_rig_destroy(r);
                r = nv4_2d_setup(4, id, 0);
                wr(r, 0x40008c, debug_3);
            }
        }
        nv3_rig_destroy(r);
    }
    CHECK(!waits, "%u methods wait", waits);
}

/* The TNT's PATCH (10Ch, envytools' MthdPatch): 0 with DEBUG_1 bit 8 set clears PATCH_VALID, bit 24 of word A, in the
   context cache; without the bit, or with 1, it raises MISSING_HW, as the TNT2 does for any value. A value above 1 is
   one the TNT does not take: under DEBUG_3 bit 20 it raises DATA_ERROR. Unless it raised MISSING_HW or DATA_ERROR,
   RAMIN's word A takes the cached word's bits 31:25 and PATCH_VALID clear. Before, it stayed in CACHE1, and 2 under
   the data check cleared PATCH_VALID in RAMIN without an error. */
static void
test_2d_patch(void)
{
    static const struct {
        uint32_t debug_1, debug_3, data, word;
        int      missing, error;
    } cases[] = {
        { 1u << 8, 0,        0, 0x0001805c, 0, 0 },
        { 0,       0,        0, 0x0101805c, 1, 0 },
        { 1u << 8, 0,        1, 0x0101805c, 1, 0 },
        { 0,       0,        2, 0x0001805c, 0, 0 },
        { 0,       1u << 20, 2, 0x0101805c, 0, 1 },
    };

    if (tnt->board >= NV3_RIG_GEFORCE256)
        return; /* no PATCH */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r       = nv4_2d_setup(4, 0x0101805c, 0);
        const int  missing = cases[c].missing || tnt->board == NV3_RIG_TNT2;
        const int  error   = cases[c].error && !missing;

        wr(r, 0x400084, cases[c].debug_1);
        wr(r, 0x40008c, rd(r, 0x40008c) | cases[c].debug_3);
        nv4_method(r, 1, 0x10c, cases[c].data);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400100) == (missing ? 0x10u : error ? tnt->error_intr
                                                                                            : 0)
                  && rd(r, 0x400108) == (error ? 2u : 0),
              "PATCH %u, DEBUG_1 %08x, DEBUG_3 %08x: INTR %08x, NSOURCE %08x, CACHE1 PUT %03x GET %03x", cases[c].data,
              cases[c].debug_1, cases[c].debug_3, rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x3210), rd(r, 0x3270));
        CHECK(missing || rd(r, NV4_PRAMIN + 0x147e0) == cases[c].word, "PATCH %u, DEBUG_1 %08x: word A %08x",
              cases[c].data, cases[c].debug_1, rd(r, NV4_PRAMIN + 0x147e0));
        nv3_rig_destroy(r);
    }
}

/* nouveau's NV04 EXA (Debian 7) binds a notifier (180h) to its pattern object (class 44h), as nouveau's class headers
   give it for the ROP and pattern classes; refused, the method stayed in CACHE1 and X hung. */
static void
test_2d_context_notify_bind(void)
{
    static const uint32_t classes[] = { 0x43, 0x44, 0x18 };

    for (unsigned c = 0; c < 3; c++) {
        nv3_rig_t *r = nv4_2d_setup(4, classes[c], 0);

        nv4_method(r, 1, 0x180, H_VRAM);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "class %02x: CACHE1 PUT %03x GET %03x: the notifier bind waits",
              classes[c], rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* NVIDIA 71.86's glReadPixels on the TNT walks the back buffer bottom-up with M2MF (class 39h): PITCH_IN FFFFFB00h,
   -1280 bytes a line. The pitch is signed. Taken as 7B00h, every line read 31488 bytes on instead of 1280 back, and
   Quake III's screenshots came out black with bands of unrelated VRAM. */
static void
test_2d_m2mf_negative_pitch(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x39, 0);
    uint8_t   *vram;

    vram = nv3_rig_vram(r);
    for (unsigned line = 0; line < 3; line++)
        for (unsigned i = 0; i < 4; i++)
            vram[0x1000 + line * 0x100 + i] = (uint8_t) (0x10 * (line + 1) + i);
    nv4_method(r, 1, 0x180, H_VRAM);
    nv4_method(r, 1, 0x184, H_VRAM);
    nv4_method(r, 1, 0x188, H_VRAM);
    nv4_method(r, 1, 0x30c, 0x1200);
    nv4_method(r, 1, 0x310, 0x2000);
    nv4_method(r, 1, 0x314, 0xffffff00);
    nv4_method(r, 1, 0x318, 0x100);
    nv4_method(r, 1, 0x31c, 4);
    nv4_method(r, 1, 0x320, 3);
    nv4_method(r, 1, 0x324, 0x101);
    nv4_method(r, 1, 0x328, 0);
    CHECK(vram32(r, 0x2000) == 0x33323130 && vram32(r, 0x2100) == 0x23222120 && vram32(r, 0x2200) == 0x13121110,
          "lines copied bottom-up %08x %08x %08x", vram32(r, 0x2000), vram32(r, 0x2100), vram32(r, 0x2200));
    nv3_rig_destroy(r);
}

/* M2M014: on the TNT and TNT2 an M2MF copy past its input or output DMA object's limit is a PGRAPH error, NSOURCE
   DMA_R_PROTECTION (bit 7) for the input and DMA_W_PROTECTION (bit 8) for the output (rnndb's nv4_pgraph.xml,
   nouveau's nv04_gr_nsource), with FIFO access off; the method is taken, nothing is copied and no record is written.
   NVIDIA's RM (grService) and nouveau acknowledge it and turn FIFO access on again. Before, the copy waited in CACHE1. */
static void
test_2d_m2mf_fault(void)
{
    static const struct {
        uint32_t in, out, nsource;
    } cases[] = {
        { 0x7fff0000, 0x2000,     0x80  },
        { 0x1000,     0x7fff0000, 0x100 }
    };

    if (tnt->board >= NV3_RIG_GEFORCE256)
        return; /* the NV10 family writes the fault to the transfer's record */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r    = nv4_2d_setup(4, 0x39, 0);
        uint8_t   *vram = nv3_rig_vram(r);

        memset(vram + 0x1000, 0x5a, 0x10);
        put32(r, 0x1c, 0xffffffff); /* notifier 1's status word */
        nv4_method(r, 1, 0x180, H_VRAM);
        nv4_method(r, 1, 0x184, H_VRAM);
        nv4_method(r, 1, 0x188, H_VRAM);
        nv4_method(r, 1, 0x30c, cases[c].in);
        nv4_method(r, 1, 0x310, cases[c].out);
        nv4_method(r, 1, 0x314, 0x10);
        nv4_method(r, 1, 0x318, 0x10);
        nv4_method(r, 1, 0x31c, 0x10);
        nv4_method(r, 1, 0x320, 1);
        nv4_method(r, 1, 0x324, 0x101);
        nv4_method(r, 1, 0x328, 0);
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == cases[c].nsource && !(rd(r, 0x400720) & 1),
              "offsets %08x to %08x: CACHE1 PUT %03x GET %03x, INTR %08x, NSOURCE %08x, FIFO %08x", cases[c].in,
              cases[c].out, rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400720));
        CHECK(vram32(r, 0x1c) == 0xffffffff && vram32(r, 0x2000) == 0, "offsets %08x to %08x: record %08x, output %08x",
              cases[c].in, cases[c].out, vram32(r, 0x1c), vram32(r, 0x2000));
        nv3_rig_destroy(r);
    }
}

/* A fill or a blit whose pixels reach past its colour surface's limit (the surface DMA object ends at FFFFh, row 256
   starts at 10000h) raises LIMIT_COLOR: NSOURCE bit 4, NSTATUS PROTECTION_FAULT, FIFO access off, the method taken
   and nothing drawn. nouveau logs it so for NV25, NV31 and G71 blits (class 9Fh, SIZE). Before, the draw stayed in
   CACHE1 with no interrupt, and the RMs' channel free waited on it for good (nvclass pg-limit-color). */
static void
test_2d_past_limit(void)
{
    static const struct {
        uint32_t    object, format, from, to;
        const char *what;
    } cases[] = {
        { 0x0101805e, 4, 0,          0x00ff0000, "5Eh rectangle"              },
        { 0x0101805f, 6, 0,          0x00ff0000, "5Fh blit into the last row" },
        { 0x0101805f, 6, 0x00ff0000, 0,          "5Fh blit from the last row" },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const int  fill = (cases[c].object & 0xff) == 0x5e;
        nv3_rig_t *r    = nv4_2d_setup(cases[c].format, cases[c].object, fill ? 0x0c00 : 0);
        uint8_t   *vram = nv3_rig_vram(r);

        memset(vram, 0x5a, SURFACE_PITCH);
        memset(vram + 255 * SURFACE_PITCH, 0x5a, SURFACE_PITCH);
        if (fill) {
            nv4_method(r, 1, 0x304, 0xf800);
            nv4_method(r, 1, 0x400, cases[c].to);
            nv4_method(r, 1, 0x404, 0x00020001);
        } else {
            nv4_method(r, 1, 0x300, cases[c].from);
            nv4_method(r, 1, 0x304, cases[c].to);
            nv4_method(r, 1, 0x308, 0x00020001);
        }
        CHECK(rd(r, 0x3210) == rd(r, 0x3270) && rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x10 && rd(r, 0x400104) == tnt->error_status && !(rd(r, 0x400720) & 1),
              "%s: CACHE1 PUT %03x GET %03x, INTR %08x, NSOURCE %08x, NSTATUS %08x, FIFO %08x", cases[c].what,
              rd(r, 0x3210), rd(r, 0x3270), rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400104), rd(r, 0x400720));
        CHECK(vram32(r, 0) == 0x5a5a5a5a && vram32(r, 255 * SURFACE_PITCH) == 0x5a5a5a5a,
              "%s: first row %08x, row 255 %08x", cases[c].what, vram32(r, 0), vram32(r, 255 * SURFACE_PITCH));
        nv3_rig_destroy(r);
    }
}

/* M2MF's FORMAT (rnndb's INPUT_INC and OUTPUT_INC): byte i of a line moves from OFFSET_IN + i x the input increment
   to OFFSET_OUT + i x the output increment, LINE_LENGTH_IN bytes a line, and the bytes between stay. XP 29.57's
   vppConvert packs YV12's planes into YUY2 with 0201h (luma) and 0401h (chroma); vppColourControl takes the luma out
   with 0102h and back with 0202h. Each from and into VRAM and system memory. Before, any FORMAT but 0101h stayed in
   CACHE1. */
static void
test_2d_m2mf_increments(void)
{
    static const uint32_t formats[] = { 0x0201, 0x0401, 0x0102, 0x0202, 0x0104 };
    static const struct {
        uint32_t    in, out;
        const char *what;
    } sides[] = {
        { H_VRAM,   H_VRAM,   "VRAM to VRAM"     },
        { H_SYSTEM, H_VRAM,   "system to VRAM"   },
        { H_VRAM,   H_SYSTEM, "VRAM to system"   },
        { H_SYSTEM, H_SYSTEM, "system to system" },
    };
    const unsigned length = 6, lines = 3, pitch = 0x40;

    for (unsigned f = 0; f < sizeof(formats) / sizeof(formats[0]); f++)
        for (unsigned s = 0; s < sizeof(sides) / sizeof(sides[0]); s++) {
            nv3_rig_t     *r       = nv4_2d_setup(4, 0x39, 0);
            const unsigned in_inc  = formats[f] & 0xff;
            const unsigned out_inc = formats[f] >> 8;
            uint8_t       *in, *out;
            unsigned       wrong = 0;

            nv4_system_object(r);
            in  = sides[s].in == H_SYSTEM ? nv3_rig_system(r) : nv3_rig_vram(r);
            out = sides[s].out == H_SYSTEM ? nv3_rig_system(r) : nv3_rig_vram(r);
            for (unsigned i = 0; i < lines * pitch; i++) {
                in[0x1000 + i]  = (uint8_t) (i * 7 + 3);
                out[0x2000 + i] = 0xee;
            }
            nv4_method(r, 1, 0x180, H_VRAM);
            nv4_method(r, 1, 0x184, sides[s].in);
            nv4_method(r, 1, 0x188, sides[s].out);
            nv4_method(r, 1, 0x30c, 0x1000);
            nv4_method(r, 1, 0x310, 0x2001);
            nv4_method(r, 1, 0x314, pitch);
            nv4_method(r, 1, 0x318, pitch);
            nv4_method(r, 1, 0x31c, length);
            nv4_method(r, 1, 0x320, lines);
            nv4_method(r, 1, 0x324, formats[f]);
            nv4_method(r, 1, 0x328, 0);
            CHECK(rd(r, 0x3210) == rd(r, 0x3270), "FORMAT %04x, %s: CACHE1 PUT %03x GET %03x", formats[f],
                  sides[s].what, rd(r, 0x3210), rd(r, 0x3270));
            in  = sides[s].in == H_SYSTEM ? nv3_rig_system(r) : nv3_rig_vram(r);
            out = sides[s].out == H_SYSTEM ? nv3_rig_system(r) : nv3_rig_vram(r);
            for (unsigned line = 0; line < lines; line++)
                for (unsigned i = 0; i < pitch - 1; i++) {
                    const unsigned moved = !(i % out_inc) && i / out_inc < length;
                    const uint8_t  want  = moved ? in[0x1000 + line * pitch + i / out_inc * in_inc] : 0xee;

                    wrong += out[0x2001 + line * pitch + i] != want;
                }
            CHECK(!wrong, "FORMAT %04x, %s: %u bytes wrong", formats[f], sides[s].what, wrong);
            nv3_rig_destroy(r);
        }
}

#define H_NOTIFY_LINEAR 0x100bu

/* nouveau's NV04 notifier is a linear DMA object over 32 bytes of VRAM whose one PTE, 00040002h, leaves the present
   bit clear, as its pushbuffer object's does (0a7ed783a5). NOTIFY then NOP completes into it; refusing the PTE, PGRAPH
   wrote no record and held the next method for good. */
static void
test_2d_linear_notifier_pte(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101804a, 0x0c01);
    uint8_t   *vram;

    nv4_ramht(r, H_NOTIFY_LINEAR, 0x14a00);
    wr(r, NV4_PRAMIN + 0x14a00, 0x0000303d);
    wr(r, NV4_PRAMIN + 0x14a04, 0x1f);
    wr(r, NV4_PRAMIN + 0x14a08, 0x00040002);
    wr(r, NV4_PRAMIN + 0x14a0c, 0x00040002);
    vram = nv3_rig_vram(r);
    memset(vram + 0x40000, 0xff, 16);
    nv4_method(r, 1, 0x180, H_NOTIFY_LINEAR);
    nv4_method(r, 1, 0x104, 0);
    nv4_method(r, 1, 0x100, 0);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    vram = nv3_rig_vram(r);
    CHECK(!vram[0x4000e] && !vram[0x4000f], "notification status %02x%02x", vram[0x4000f], vram[0x4000e]);
    nv4_method(r, 1, 0x3fc, 0xf800);
    nv4_method(r, 1, 0x400, 0x00080000); /* x 8, y 0 */
    nv4_method(r, 1, 0x404, 0x00010001);
    CHECK(vram16_at(r, 16) == 0xf800, "a rectangle after it %04x", vram16_at(r, 16));
    nv3_rig_destroy(r);
}

/* PGRAPH's transfers to and from system memory take the bus, one after another, as the pusher's do: from a PCI object
   on an AGP board, 32-byte PCI transactions at the AGP clock (15 ns here). M2MF's 256 bytes in, then out, take 88
   clocks each. Before, they took no bus time. */
static void
test_2d_m2mf_bus_time(void)
{
    nv3_rig_t     *r  = nv4_2d_setup(4, 0x39, 0);
    const uint64_t ns = (8 * 3 + 256 / 4) * 15;

    nv4_system_object(r);
    nv4_method(r, 1, 0x180, H_VRAM);
    nv4_method(r, 1, 0x184, H_SYSTEM);
    nv4_method(r, 1, 0x188, H_VRAM);
    nv4_method(r, 1, 0x30c, 0x1000);
    nv4_method(r, 1, 0x310, 0x2000);
    nv4_method(r, 1, 0x314, 256);
    nv4_method(r, 1, 0x318, 256);
    nv4_method(r, 1, 0x31c, 256);
    nv4_method(r, 1, 0x320, 1);
    nv4_method(r, 1, 0x324, 0x101);
    const uint64_t start = nv3_rig_now(r);
    nv4_method(r, 1, 0x328, 0);
    CHECK(nv3_rig_bus_free(r) == start + ns, "into VRAM: the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv4_method(r, 1, 0x184, H_VRAM);
    nv4_method(r, 1, 0x188, H_SYSTEM);
    nv4_method(r, 1, 0x328, 0);
    CHECK(nv3_rig_bus_free(r) == start + 2 * ns, "out of VRAM: the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* An indexed image's palette in system memory: its four pixels read four A8R8G8B8 entries, each a PCI transaction of 4
   AGP clocks, and draw as they do from VRAM. */
static void
test_2d_palette_bus_time(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x01018060, 0x0d00);
    uint8_t   *system;

    nv4_system_object(r);
    wr(r, NV4_PRAMIN + 0x147e8, 0x1488); /* the palette's DMA object: the system memory one */
    nv4_method(r, 1, 0, H_DRAW);         /* bound again, with it */
    const uint32_t palette[] = { 0x00ffffff, 0x00ff0000, 0x0000ff00, 0x000000ff };
    system                   = nv3_rig_system(r);
    for (unsigned i = 0; i < 16; i++)
        system[0x8000 + i] = (uint8_t) (palette[i / 4] >> (8 * (i % 4)));
    nv4_method(r, 1, 0x3ec, 0);
    nv4_method(r, 1, 0x3f0, 0x8000);
    nv4_method(r, 1, 0x3f4, 0x00010000);
    nv4_method(r, 1, 0x3f8, 0x00010004);
    nv4_method(r, 1, 0x3fc, 0x00010004);
    const uint64_t start = nv3_rig_now(r);
    nv4_method(r, 1, 0x400, 0x03020100);
    CHECK(vram16_at(r, SURFACE_PITCH) == 0xffff && vram16_at(r, SURFACE_PITCH + 6) == 0x001f, "pixels %04x %04x",
          vram16_at(r, SURFACE_PITCH), vram16_at(r, SURFACE_PITCH + 6));
    CHECK(nv3_rig_bus_free(r) == start + 4 * (3 + 1) * 15, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* A notifier in system memory: NOTIFY, then NOP writes its 16 bytes, a PCI transaction of 7 AGP clocks. */
static void
test_2d_notifier_bus_time(void)
{
    nv3_rig_t *r = nv4_2d_setup(4, 0x0101804a, 0x0c01);

    nv4_system_object(r);
    nv3_rig_system(r)[0xf] = 0xff;
    nv4_method(r, 1, 0x180, H_SYSTEM);
    nv4_method(r, 1, 0x104, 0);
    const uint64_t start = nv3_rig_now(r);
    nv4_method(r, 1, 0x100, 0);
    CHECK(!nv3_rig_system(r)[0xf], "notification status %02x", nv3_rig_system(r)[0xf]);
    CHECK(nv3_rig_bus_free(r) == start + (3 + 16 / 4) * 15, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* A Celsius light's spot methods (0840h + 80h*i: 40h-48h the three spot coefficients, 4Ch-58h the spot direction) land in
   the pipe as the Celsius chapter maps them: the coefficients in SB[11 + i], SC[4 + i] and SD[3 + i] (70B0h, 7440h and
   7830h + 10h*i), the direction in transform row 2Ch + i (66C0h + 10h*i), committed by 58h. Before, they stayed in
   CACHE1. */
static void
test_3d_celsius_spot_methods(void)
{
    static const uint32_t coefficients[3] = { 0x3f800000, 0xbf000000, 0x40000000 };
    static const uint32_t direction[4]    = { 0x3f000000, 0x3e800000, 0xbf800000, 0x41200000 };
    const unsigned        light = 2, base = 0x800 + 0x80 * light;

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* no Celsius */
    nv3_rig_t *r = nv4_2d_setup(4, tnt->board == NV3_RIG_GEFORCE2 ? 0x96 : 0x56, 0);

    for (unsigned i = 0; i < 3; i++)
        nv4_method(r, 1, base + 0x40 + 4 * i, coefficients[i]);
    for (unsigned i = 0; i < 4; i++)
        nv4_method(r, 1, base + 0x4c + 4 * i, direction[i]);
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "CACHE1 PUT %03x GET %03x, INTR %08x", rd(r, 0x3210),
          rd(r, 0x3270), rd(r, 0x400100));
    static const uint32_t slots[3] = { 0x70b0, 0x7440, 0x7830 };
    for (unsigned i = 0; i < 3; i++) {
        wr(r, 0x400f50, slots[i] + 0x10 * light);
        CHECK(rd(r, 0x400f54) == coefficients[i], "spot coefficient %u at pipe %04x: %08x", i, slots[i] + 0x10 * light,
              rd(r, 0x400f54));
    }
    wr(r, 0x400f50, 0x66c0 + 0x10 * light);
    for (unsigned i = 0; i < 4; i++) {
        const uint32_t word = rd(r, 0x400f54);
        CHECK(word == direction[i], "spot direction %u: %08x", i, word);
    }
    nv3_rig_destroy(r);
}

/* COLOR_LOGIC_OP (0D40h, 0D44h) is NV15's Celsius (96h) only: envytools' method tests give it no class 56h method, and an
   invalid method of a class raises the same illegal-method error as an absent class. Mesa 8.0.5's nouveau_vieux sends
   0D40h = 0 to class 56h on the GeForce 256 (traced); refused into CACHE1, glxgears drew one frame in 6 s. */
static void
test_3d_celsius_logic_op(void)
{
    if (tnt->board != NV3_RIG_GEFORCE256)
        return; /* no Celsius */
    nv3_rig_t *r = nv4_2d_setup(4, 0x00000056, 0);

    nv4_method(r, 1, 0xd40, 0);
    CHECK(rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x40 && rd(r, 0x400720) == 0,
          "INTR %08x NSOURCE %08x FIFO %08x", rd(r, 0x400100), rd(r, 0x400108), rd(r, 0x400720));
    CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x: the method was taken", rd(r, 0x3210), rd(r, 0x3270));
    nv3_rig_destroy(r);
}

/* LINE_WIDTH (380h) keeps 9 bits in RASTER (400E88h) bits 20:12 on the GeForce2 GTS and 8 on the GeForce 256
   (envytools' MthdCelsiusLineWidth: chipset 10h masks the value to FFh); MMIO keeps all 9 on both. Before, the method
   kept 8 bits on both chips: the GTS drew a line of 1ABh eighths 0ABh eighths wide. */
static void
test_3d_celsius_line_width(void)
{
    const int      nv15 = tnt->board >= NV3_RIG_GEFORCE2;
    const uint32_t kept = nv15 ? 0x1ab : 0xab;

    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the NV10 family */
    nv3_rig_t *r = nv4_2d_setup(4, nv15 ? 0x96 : 0x56, 0);

    nv4_method(r, 1, 0x380, 0x1ab);
    CHECK(((rd(r, 0x400e88) >> 12) & 0x1ff) == kept && rd(r, 0x3210) == rd(r, 0x3270),
          "LINE_WIDTH 1ABh: RASTER %08x, CACHE1 PUT %03x GET %03x", rd(r, 0x400e88), rd(r, 0x3210), rd(r, 0x3270));
    wr(r, 0x400e88, 0x1ffu << 12);
    CHECK(((rd(r, 0x400e88) >> 12) & 0x1ff) == 0x1ff, "RASTER written 1FFh: %08x", rd(r, 0x400e88));
    nv3_rig_destroy(r);
}

/* NV15's Celsius (96h) has COLOR_LOGIC_OP: 0D40h enables it, 0D44h takes one of the 16 GL operations (1500h CLEAR to
   150Fh SET), both kept in BLEND (400E80h) bits 16 and 15:12 (envytools). Mesa 8.0.5's nouveau_vieux sends 0D40h = 0
   in its raster state on the GeForce2 GTS; refused, the method stayed in CACHE1 and glxgears drew one frame in 6 s. */
static void
test_3d_celsius96_logic_op(void)
{
    if (tnt->board != NV3_RIG_GEFORCE2)
        return; /* class 96h is NV15's */
    nv3_rig_t *r = nv4_2d_setup(4, 0x00000096, 0);

    nv4_method(r, 1, 0xd40, 0);
    nv4_method(r, 1, 0xd44, 0x1506); /* XOR */
    CHECK(rd(r, 0x3210) == rd(r, 0x3270) && !rd(r, 0x400100), "CACHE1 PUT %03x GET %03x, INTR %08x", rd(r, 0x3210),
          rd(r, 0x3270), rd(r, 0x400100));
    CHECK((rd(r, 0x400e80) & 0x1f000) == 0x6000, "BLEND %08x: logic op XOR, disabled", rd(r, 0x400e80));
    nv4_method(r, 1, 0xd40, 1);
    CHECK((rd(r, 0x400e80) & 0x1f000) == 0x16000, "BLEND %08x: logic op XOR, enabled", rd(r, 0x400e80));
    nv3_rig_destroy(r);
}

/* 53h's and 93h's CLIP_HORIZONTAL and CLIP_VERTICAL (2F8h, 2FCh: x or y in bits 15:0, the width or height in 31:16,
   signed on the TNT2) set the clip rectangle as the clip class does (envytools' MthdClipHv): the NV10 family runs
   them, the TNT2 under DEBUG_3 bit 25, and the TNT has no such methods. Before, the model raised them as software
   methods on every chip. */
static void
test_3d_surface_clip(void)
{
    static const uint32_t debug_3[] = { 0, 1u << 25 };

    for (unsigned i = 0; i < sizeof(debug_3) / sizeof(debug_3[0]); i++) {
        const int  runs = tnt->board >= NV3_RIG_GEFORCE256 || (tnt->board == NV3_RIG_TNT2 && debug_3[i]);
        nv3_rig_t *r    = nv4_2d_setup(4, 0x00000053, 0);

        wr(r, 0x40008c, rd(r, 0x40008c) | debug_3[i]);
        nv4_method(r, 1, 0x2f8, 0x00100008); /* x 8, width 16 */
        if (runs) {
            nv4_method(r, 1, 0x2fc, 0x00200010); /* y 16, height 32 */
            CHECK(!rd(r, 0x400100) && rd(r, 0x40053c) == 8 && rd(r, 0x400540) == 16 && rd(r, 0x400544) == 24 && rd(r, 0x400548) == 48,
                  "DEBUG_3 %08x: INTR %08x, clip %u,%u to %u,%u", debug_3[i], rd(r, 0x400100), rd(r, 0x40053c),
                  rd(r, 0x400540), rd(r, 0x400544), rd(r, 0x400548));
        } else
            CHECK(rd(r, 0x400100) == tnt->error_intr && rd(r, 0x400108) == 0x40,
                  "DEBUG_3 %08x: INTR %08x NSOURCE %08x", debug_3[i], rd(r, 0x400100), rd(r, 0x400108));
        CHECK(rd(r, 0x3210) == rd(r, 0x3270), "CACHE1 PUT %03x GET %03x", rd(r, 0x3210), rd(r, 0x3270));
        nv3_rig_destroy(r);
    }
}

/* Display */

/* The TNT BIOS's VBE mode 107h (1280x1024, 8 bpp) sets CR25 to 15h: vertical total bit 10 (a total of 1066 lines),
   vertical retrace start bit 10 and horizontal blank end bit 6. */
static void
test_display_extended_timing(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x2d, 0x0f);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 256 + 5 && display.hdisp == 256, "CR2D extends htotal %u and hdisp %u", display.htotal,
          display.hdisp);
    CHECK(display.vtotal == 1024 && display.dispend == 1024 && display.vsyncstart == 1024 && display.vblankstart == 1024,
          "CR25 extends the vertical timings: %u %u %u %u", display.vtotal, display.dispend, display.vsyncstart,
          display.vblankstart);
    nv3_rig_destroy(r);
}

/* CR39 other than FFh interlaces: the CRTC's vertical timings stay a frame's and each field scans half of them.
   nouveau, xf86-video-nv and rivafb write half the horizontal total there for an interlaced mode and FFh ("interlace
   off") otherwise; NVIDIA's drivers and the BIOSes write FFh (with CR2D bit 4 set, 1FFh). Linux 71.86's 1200x900i
   writes CR39 = 3Ah with VT 3FFh (1025 lines) and VDE 383h (900), traced. The model ignored CR39 and scanned the
   whole frame in every field. */
static void
test_display_interlace(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x25, 0x0f); /* 1024 lines more of each vertical timing */
    nv3_rig_display(r, &display);
    CHECK(!display.interlace && display.vtotal == 1024 && display.dispend == 1024, "after a reset: interlace %d, %u %u",
          display.interlace, display.vtotal, display.dispend);
    crtc_write(r, 0x39, 0x3a);
    nv3_rig_display(r, &display);
    CHECK(display.interlace && display.vtotal == 512 && display.dispend == 512 && display.vsyncstart == 512 && display.vblankstart == 512,
          "CR39 3Ah: interlace %d, %u %u %u %u", display.interlace, display.vtotal, display.dispend,
          display.vsyncstart, display.vblankstart);
    crtc_write(r, 0x39, 0xff);
    crtc_write(r, 0x2d, 0x10);
    nv3_rig_display(r, &display);
    CHECK(!display.interlace && display.vtotal == 1024, "1FFh: interlace %d, %u", display.interlace, display.vtotal);
    nv3_rig_destroy(r);
}

/* Detonator 3.68's Win98 driver shows its cursor through the CRTC on the TNT and the TNT2: an image in video memory at
   CR2F, CR30 (bit 7 set) and CR31 bits 7:2 (CR31 bit 0 the enable), placed by 680300h. Without it no cursor showed. */
static void
test_display_cursor(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;
    uint8_t          *vram = nv3_rig_vram(r);
    uint32_t          line[16];

    vram[0x4000 + 64 + 0] = 0x1f; /* row 1, column 0: A1R5G5B5 801Fh, opaque blue */
    vram[0x4000 + 64 + 1] = 0x80;
    vram[0x4000 + 64 + 2] = 0x00; /* column 1: 7C00h, XOR red */
    vram[0x4000 + 64 + 3] = 0x7c;
    crtc_write(r, 0x2f, 0x00);
    crtc_write(r, 0x30, 0x80); /* in video memory */
    crtc_write(r, 0x31, 0x21); /* 4000h, enabled */
    wr(r, 0x680300, (9u << 16) | 4u);
    nv3_rig_display(r, &display);
    CHECK(display.cursor, "not enabled");

    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x0000ff, "opaque blue %08x", line[4]);
    CHECK((line[5] & 0xffffff) == 0xee1111, "XOR red %08x", line[5]);
    CHECK(line[6] == 0x11111111, "transparent %08x", line[6]);

    crtc_write(r, 0x31, 0x20);
    nv3_rig_display(r, &display);
    CHECK(!display.cursor, "disabled");

    crtc_write(r, 0x31, 0x21);
    nv3_rig_reset(r); /* a warm restart from Windows */
    nv3_rig_display(r, &display);
    CHECK(!display.cursor, "shown after a reset");
    nv3_rig_destroy(r);
}

/* NVIDIA's own Linux code keeps the TNT's and TNT2's cursor in instance memory: nvidiafb's nv_hw.c (NV_ARCH_04) sets
   CR30 = 00h, CR31 = BCh, CR2F = 00h and writes the 32x32 A1R5G5B5 image at PRAMIN 17800h (rivafb's riva_hw.c at
   1F800h). With CR30 bit 7 clear the CRTC's address is an instance memory offset. Before, no cursor showed. */
static void
test_display_cursor_ramin(void)
{
    if (tnt->board >= NV3_RIG_GEFORCE256) {
        skipped = 1; /* NV_ARCH_10 sets CR30 bit 7: the "cursor address" test */
        return;
    }
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;
    uint32_t          line[16];

    wr(r, NV4_PRAMIN + 0x17800 + 64, 0x7c00801f); /* row 1: opaque blue 801Fh, then XOR red 7C00h */
    crtc_write(r, 0x2f, 0x00);
    crtc_write(r, 0x30, 0x00);
    crtc_write(r, 0x31, 0xbd); /* 17800h, enabled */
    wr(r, 0x680300, (9u << 16) | 4u);
    nv3_rig_display(r, &display);
    CHECK(display.cursor, "not enabled");
    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x0000ff && (line[5] & 0xffffff) == 0xee1111 && line[6] == 0x11111111,
          "pixels %08x %08x %08x", line[4], line[5], line[6]);
    nv3_rig_destroy(r);
}

/* The GeForce 256's cursor address: Detonator 3.68 writes it to 60080Ch, then CR31 = 01h (enable, the address bits 0),
   for each new shape (traced); xf86-video-nv and nouveau (Linux 3.2) write it to CR30, CR31 and then CR2F, and
   600810h = 02000100h, as the TNT's. Both show their 32x32 A1R5G5B5 image. */
static void
test_display_cursor_address(void)
{
    if (tnt->board != NV3_RIG_GEFORCE256)
        return; /* the TNT and TNT2 take the CRTC's address only (the "cursor" test) */
    for (unsigned way = 0; way < 2; way++) {
        nv3_rig_t        *r = tnt_rig();
        nv3_rig_display_t display;
        uint8_t          *vram = nv3_rig_vram(r);
        uint32_t          line[16];
        const uint32_t    address = way ? 0x4000 : 0x8800;

        vram[address + 64 + 0] = 0x1f; /* row 1, column 0: A1R5G5B5 801Fh, opaque blue */
        vram[address + 64 + 1] = 0x80;
        wr(r, 0x600810, 0x02000100);
        if (way) { /* nouveau */
            crtc_write(r, 0x30, 0x80 | (address >> 17));
            crtc_write(r, 0x31, ((address >> 11) << 2) | 1);
            crtc_write(r, 0x2f, address >> 24);
        } else { /* Detonator */
            wr(r, 0x60080c, address);
            crtc_write(r, 0x31, 0x01);
        }
        wr(r, 0x680300, (9u << 16) | 4u);
        nv3_rig_display(r, &display);
        CHECK(display.cursor, "%s: not enabled", way ? "CRTC" : "60080Ch");
        for (unsigned i = 0; i < 16; i++)
            line[i] = 0x11111111;
        nv3_rig_cursor_line(r, 10, line, 16);
        CHECK((line[4] & 0xffffff) == 0x0000ff && line[5] == 0x11111111, "%s: pixels %08x %08x",
              way ? "CRTC" : "60080Ch", line[4], line[5]);
        nv3_rig_destroy(r);
    }
}

/* ForceWare 71.89 (XP) draws the GeForce 256's pointer as a 64x64 A8R8G8B8 image: 600810h = 14011101h (bit 12 32-bit
   pixels, bit 28 blend), the image's address in 60080Ch, CR31 = 00h (traced). The model hid it, and XP had no
   pointer. 45.23's 32x32 A1R5G5B5 cursor (02000100h) is the "cursor address" test. */
static void
test_display_cursor_32bit(void)
{
    if (tnt->board != NV3_RIG_GEFORCE256)
        return; /* the TNT and TNT2 have no 32-bit cursor */
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;
    uint8_t          *vram = nv3_rig_vram(r);
    uint32_t          line[16];
    const uint32_t    blue = 0xff0000ffu, address = 0x8000;

    memcpy(&vram[address + 256], &blue, 4); /* row 1, column 0: opaque blue; the rest transparent */
    wr(r, 0x60080c, address);
    wr(r, 0x600810, 0x14011101);
    wr(r, 0x680300, (9u << 16) | 4u);
    nv3_rig_display(r, &display);
    CHECK(display.cursor, "not enabled");
    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x0000ff && line[5] == 0x11111111, "pixels %08x %08x", line[4], line[5]);
    nv3_rig_destroy(r);
}

/* A double-scanned mode shows each cursor row on two lines, from twice the position's line: NVIDIA's drivers set the
   cursor's double-scan bit with CR09 bit 7, CR31 bit 1 on the TNT and TNT2 (29.57 dacProgramCRTC). The GeForce takes
   CR31 bit 1 too, which 71.89 sets on an NV10 with CURSOR_CONFIG 101h, or CURSOR_CONFIG bit 4, which nouveau's crtc.c
   sets beside it; nouveau and xf86-video-nv's nv_dac.c give the position in the mode's lines. The model ignored the
   bits, and XP's pointer in 320x240 showed half its height and half way up. */
static void
test_display_cursor_double_scan(void)
{
    static const struct {
        uint32_t config; /* 0: the TNT's CR2F-31 address */
        uint8_t  cr31;
    } routes[] = {
        { 0x00000000, 0x23 }, /* 4000h, double scan, enabled */
        { 0x02000110, 0x01 }, /* 32x32 A1R5G5B5, double scan, enabled by CR31 */
        { 0x02000101, 0x02 }, /* enabled by CURSOR_CONFIG, double scan by CR31 */
    };
    const int geforce = tnt->board >= NV3_RIG_GEFORCE256;
    for (unsigned c = geforce ? 1 : 0; c < (geforce ? 3u : 1u); c++) {
        nv3_rig_t     *r    = tnt_rig();
        uint8_t       *vram = nv3_rig_vram(r);
        uint32_t       line[16];
        const uint32_t address = 0x4000;

        vram[address + 64 + 0] = 0x1f; /* row 1, column 0: A1R5G5B5 801Fh, opaque blue */
        vram[address + 64 + 1] = 0x80;
        if (geforce) {
            wr(r, 0x60080c, address);
            wr(r, 0x600810, routes[c].config);
        } else {
            crtc_write(r, 0x2f, 0x00);
            crtc_write(r, 0x30, 0x80);
        }
        crtc_write(r, 0x31, routes[c].cr31);
        wr(r, 0x680300, (9u << 16) | 4u);
        for (int y = 17; y <= 22; y++) {
            const int blue = y == 20 || y == 21; /* the position's line 9 is display line 18; row 1 is lines 20-21 */
            for (unsigned i = 0; i < 16; i++)
                line[i] = 0x11111111;
            nv3_rig_cursor_line(r, y, line, 16);
            CHECK(blue ? (line[4] & 0xffffff) == 0x0000ff : line[4] == 0x11111111,
                  "%s, CURSOR_CONFIG %08x CR31 %02x: line %d column 4: %08x", tnt->name, routes[c].config,
                  routes[c].cr31, y, line[4]);
        }
        nv3_rig_destroy(r);
    }
}

/* The GeForce's 16-bit cursor inverts as the TNT's does: a pixel with A = 0 XORs its colour onto the screen, so 7FFFh
   inverts and 0000h is transparent (Haiku, Bochs). Windows' I-beam is all inverting pixels; the model drew them
   transparent and the I-beam vanished under 45.23 and 71.84 (32x32, 02000100h with CR31 bit 0) and 71.89 (64x64,
   04010101h), traced. */
static void
test_display_cursor_inverting(void)
{
    if (tnt->board < NV3_RIG_GEFORCE256)
        return; /* the TNT's and TNT2's cursor is the "cursor" test's */
    static const struct {
        uint32_t config;
        uint8_t  cr31;
        uint32_t pitch;
    } configs[] = {
        { 0x02000100, 0x01, 64  }, /* 32x32, enabled by CR31 */
        { 0x04010101, 0x00, 128 }, /* 64x64, enabled by CURSOR_CONFIG */
    };
    for (unsigned c = 0; c < sizeof(configs) / sizeof(configs[0]); c++) {
        nv3_rig_t            *r = tnt_rig();
        nv3_rig_display_t     display;
        uint8_t              *vram = nv3_rig_vram(r);
        uint32_t              line[16];
        const uint32_t        address = 0x8000;
        static const uint16_t row[3]  = { 0x801f, 0x7fff, 0x0000 }; /* opaque blue, inverting, transparent */

        memcpy(&vram[address + configs[c].pitch], row, sizeof(row));
        wr(r, 0x60080c, address);
        wr(r, 0x600810, configs[c].config);
        crtc_write(r, 0x31, configs[c].cr31);
        wr(r, 0x680300, (9u << 16) | 4u);
        nv3_rig_display(r, &display);
        CHECK(display.cursor, "%08x: not enabled", configs[c].config);
        for (unsigned i = 0; i < 16; i++)
            line[i] = 0x11111111;
        nv3_rig_cursor_line(r, 10, line, 16);
        CHECK((line[4] & 0xffffff) == 0x0000ff && (line[5] & 0xffffff) == 0xeeeeee && line[6] == 0x11111111,
              "%08x: pixels %08x %08x %08x", configs[c].config, line[4], line[5], line[6]);
        nv3_rig_destroy(r);
    }
}

/* NVIDIA's drivers end the horizontal blank at the line's last character, a seven-bit end with bit 6 in CR25 bit 4.
   XP's in-box 1600x1200 blanks from 199 to 269 (0x10D) in a 270-character line, CR25 bit 4 clear. On six bits the
   blank ended at 205, and the svga core drew the rest of the line as a 512-pixel left border, past its 2048-pixel
   lines: Windows' 1600-wide modes lost their right 64 pixels. VGA text's end fits six bits only. */
static void
test_display_long_horizontal_blank(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x00, 0x5f); /* mode 3 */
    crtc_write(r, 0x02, 0x55);
    crtc_write(r, 0x03, 0x81);
    crtc_write(r, 0x05, 0xbf);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0x55 && display.hblank_end == 0x21 && display.hblank_bits == 6,
          "VGA blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    crtc_write(r, 0x28, 0x02);
    crtc_write(r, 0x2d, 0x11);
    crtc_write(r, 0x25, 0x0f);
    crtc_write(r, 0x00, 0x09);
    crtc_write(r, 0x01, 0xc7);
    crtc_write(r, 0x02, 0xc7);
    crtc_write(r, 0x03, 0x8d);
    crtc_write(r, 0x05, 0x09);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 270 && display.hblank_start == 0xc7 && display.hblank_end == 0x0d && display.hblank_bits == 7,
          "1600x1200 blank %x to %x on %u bits, htotal %u", display.hblank_start, display.hblank_end,
          display.hblank_bits, display.htotal);
    nv3_rig_destroy(r);
}

/* The TNT BIOS's display start (C000:048Eh) puts start address bits 16-20 in CR19 bits 0-4 and bit 21 in CR2D
   bit 5, next to the offset's bits 8-10 in CR19 bits 5-7. */
static void
test_display_start_and_offset(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x19, 0xa5);
    crtc_write(r, 0x2d, 0x20);
    nv3_rig_display(r, &display);
    CHECK(display.start_high == 0x250000, "start %08x", display.start_high);
    CHECK(display.offset_high == 0x500, "offset %08x", display.offset_high);
    nv3_rig_destroy(r);
}

/* NVIDIA's drivers (Detonator 71.84 for Win9x, XP's 5.6.7.3 and 72.14) and nouveau write PCRTC_CONFIG = 2 on the
   TNT, then PCRTC_START: 71.84 puts its desktop at 97000h after DirectDraw's page-flipping test and scans it out from
   there. nouveau's NV04 define for the same latch is 4. */
static void
test_display_pcrtc_config(void)
{
    static const uint32_t configs[] = { 1, 2, 4 };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t        *r = tnt_rig();
        nv3_rig_display_t display;

        crtc_write(r, 0x28, 2); /* a 16 bpp desktop */
        wr(r, 0x600804, configs[i]);
        wr(r, 0x600800, 0x97000);
        nv3_rig_display(r, &display);
        CHECK(display.start == 0x97000 / 4, "PCRTC_CONFIG %u: scanout from %08x", configs[i], display.start * 4);
        CHECK(rd(r, 0x600804) == configs[i], "PCRTC_CONFIG reads %08x", rd(r, 0x600804));
        nv3_rig_destroy(r);
    }
}

/* Detonator 3.68 for Win9x leaves PCRTC_CONFIG at 1 and PCRTC_START at 0 as it hands the board to the VGA's modes, then
   Windows 98's shutdown splash draws from CR0C 80h (TNT2, traced). Scanout without an extended pixel format starts at
   the VGA's own start, extended scanout at PCRTC_START. Before, the splash showed the text font at 0. */
static void
test_display_vga_start(void)
{
    static const uint32_t configs[] = { 1, 2, 4 };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t        *r = tnt_rig();
        nv3_rig_display_t display;

        wr(r, 0x600804, configs[i]);
        wr(r, 0x600800, 0x97000);
        crtc_write(r, 0x0c, 0x80);
        crtc_write(r, 0x0d, 0x00);
        crtc_write(r, 0x28, 0);
        nv3_rig_display(r, &display);
        CHECK(display.start == 0x8000 && display.frame_start == 0x20000, "VGA, PCRTC_CONFIG %u: scanout from %08x, frame %x",
              configs[i], display.start * 4, display.frame_start);
        crtc_write(r, 0x28, 2);
        nv3_rig_display(r, &display);
        CHECK(display.start == 0x97000 / 4, "extended, PCRTC_CONFIG %u: scanout from %08x", configs[i],
              display.start * 4);
        crtc_write(r, 0x28, 0);
        nv3_rig_display(r, &display);
        CHECK(display.start == 0x8000, "VGA again, PCRTC_CONFIG %u: scanout from %08x", configs[i], display.start * 4);
        nv3_rig_destroy(r);
    }
}

/* The TNT BIOS's write pixel (INT 10h 0Ch) in VBE mode 104h (1024x768, 4 bpp planar) sets CR1D-1E to 2 from line
   512, 64 KB into each plane, as the RIVA 128's does: the banks count 32 KB of plane address in planar modes too. */
static void
test_display_planar_banks(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    nv3_rig_out(r, 0x3c4, 4);
    nv3_rig_out(r, 0x3c5, 0x06); /* chain 4 off */
    crtc_write(r, 0x1d, 2);
    crtc_write(r, 0x1e, 3);
    nv3_rig_display(r, &display);
    CHECK(display.write_bank == 0x10000 && display.read_bank == 0x18000, "planar banks at %x and %x",
          display.write_bank, display.read_bank);
    nv3_rig_out(r, 0x3c4, 4);
    nv3_rig_out(r, 0x3c5, 0x0e); /* chain 4 */
    crtc_write(r, 0x1d, 1);
    nv3_rig_display(r, &display);
    CHECK(display.write_bank == 0x8000, "chained bank at %x", display.write_bank);
    nv3_rig_destroy(r);
}

/* NVIDIA's nv4ref.h: PRAMDAC_GENERAL_CONTROL bit 20 picks an 8-bit DAC and bit 12 RGB565 for 16-bit scanout. The TNT
   BIOS writes 00101100h for its 16-bit VBE modes, 00100100h for 32-bit ones and 00000110h for 8-bit ones;
   Detonator 3.68 loads an 8-bit palette for its 8-bit desktop. */
static void
test_display_general_control(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    wr(r, 0x680600, 0x00101100);
    crtc_write(r, 0x28, 2);
    nv3_rig_display(r, &display);
    CHECK(display.dac8 && display.rgb565, "16-bit VBE mode: DAC 8 %d, RGB565 %d", display.dac8, display.rgb565);
    CHECK(rd(r, 0x680600) == 0x00101100, "GENERAL_CONTROL reads %08x", rd(r, 0x680600));
    wr(r, 0x680600, 0x00000110);
    nv3_rig_display(r, &display);
    CHECK(!display.dac8 && !display.rgb565, "8-bit VBE mode: DAC 8 %d, RGB565 %d", display.dac8, display.rgb565);
    nv3_rig_destroy(r);
}

/* What GENERAL_CONTROL bit 4 makes of direct-color pixels. Detonator 3.68, 6.50, 29.57 and 72.14 write
   00101130h at 16 bpp and 00100130h at 32 (3.68 00101110h once it reads its bits back), load a 256-entry identity and
   write SetDeviceGammaRamp's ramp to the DAC; XP's RIVA 128 driver sets bits 5:4 with the ramp. Linux's rivafb calls
   bits 5:4 clear "Truecolor (CLUT cannot be altered)" and sets them for DirectColor; the BIOS's VBE modes leave them
   clear. xf86-video-nv loads a 5- or 6-bit component's entry at the component widened by repeating its top bits. */
static void
test_display_direct_palette(void)
{
    nv3_rig_t     *r      = tnt_rig();
    const uint16_t rgb565 = (26 << 11) | (32 << 5) | 4, rgb555 = (26 << 10) | (16 << 5) | 4;
    for (unsigned ramp = 0; ramp < 2; ramp++) { // the identity, then the negative
        nv3_rig_out(r, 0x3c8, 0);
        for (unsigned i = 0; i < 768; i++)
            nv3_rig_out(r, 0x3c9, ramp ? 255 - i / 3 : i / 3);
        crtc_write(r, 0x28, 3);
        wr(r, 0x680600, 0x00100130);
        CHECK(nv3_rig_shown(r, 0x2040fe) == (ramp ? 0xdfbf01u : 0x2040feu), "32 bpp, ramp %u: %06x", ramp,
              nv3_rig_shown(r, 0x2040fe));
        wr(r, 0x680600, 0x00100100);
        CHECK(nv3_rig_shown(r, 0x2040fe) == 0x2040fe, "32 bpp VBE, ramp %u: %06x", ramp, nv3_rig_shown(r, 0x2040fe));
        crtc_write(r, 0x28, 2);
        for (unsigned i = 0; i < 2; i++) {
            wr(r, 0x680600, i ? 0x00101110 : 0x00101130);
            CHECK(nv3_rig_shown(r, rgb565) == (ramp ? 0x297ddeu : NV3_RIG_SHOWN_16(rgb565)), "16 bpp, ramp %u: %06x",
                  ramp, nv3_rig_shown(r, rgb565));
        }
        wr(r, 0x680600, 0x00100130);
        CHECK(nv3_rig_shown(r, rgb555) == (ramp ? 0x297bdeu : NV3_RIG_SHOWN_15(rgb555)), "15 bpp, ramp %u: %06x",
              ramp, nv3_rig_shown(r, rgb555));
        wr(r, 0x680600, 0x00101100);
        CHECK(nv3_rig_shown(r, rgb565) == NV3_RIG_SHOWN_16(rgb565), "16 bpp VBE, ramp %u: %06x", ramp,
              nv3_rig_shown(r, rgb565));
        crtc_write(r, 0x28, 1);
        wr(r, 0x680600, 0x00100130);
        CHECK(nv3_rig_shown(r, 0x21) == (ramp ? 0xdededeu : 0x212121u), "8 bpp, ramp %u: %06x", ramp,
              nv3_rig_shown(r, 0x21));
    }
    nv3_rig_destroy(r);
}

/* Scanout converts every 15 or 16 bpp pixel of every frame. With a ramp the colours come from the palette's colours
   for the depth, worked out once the palette, the depth or GENERAL_CONTROL changes, not again for each pixel. */
static void
test_display_direct_palette_table(void)
{
    nv3_rig_t *r = tnt_rig();
    nv3_rig_out(r, 0x3c8, 0);
    for (unsigned i = 0; i < 768; i++)
        nv3_rig_out(r, 0x3c9, 255 - i / 3); // the negative
    crtc_write(r, 0x28, 2);
    wr(r, 0x680600, 0x00101130);
    nv3_rig_shown(r, 0);
    for (unsigned frame = 0; frame < 2; frame++) {
        const unsigned lookups = nv3_rig_palette_lookups();
        unsigned       wrong   = 0;
        for (uint32_t pixel = 0; pixel < 0x10000; pixel++) {
            const unsigned red = pixel >> 11, green = (pixel >> 5) & 63, blue = pixel & 31;
            const uint32_t shown = ((255u - ((red << 3) | (red >> 2))) << 16) | ((255u - ((green << 2) | (green >> 4))) << 8) | (255u - ((blue << 3) | (blue >> 2)));
            wrong += nv3_rig_scanout_pixel(r, (uint16_t) pixel) != shown;
        }
        CHECK(!wrong, "frame %u: %u pixels wrong", frame, wrong);
        if (frame)
            CHECK(nv3_rig_palette_lookups() == lookups, "frame %u: %u palette lookups", frame,
                  nv3_rig_palette_lookups() - lookups);
    }
    // Red 16 widens to entry 84h: its new colour shows at the next pixel, at 16 bpp and then at 15.
    CHECK(nv3_rig_scanout_pixel(r, 16 << 11) == 0x7bffff, "16 bpp before the write: %06x",
          nv3_rig_scanout_pixel(r, 16 << 11));
    nv3_rig_out(r, 0x3c8, 0x84);
    for (unsigned i = 1; i <= 3; i++)
        nv3_rig_out(r, 0x3c9, i);
    CHECK(nv3_rig_scanout_pixel(r, 16 << 11) == 0x01ffff, "16 bpp: %06x", nv3_rig_scanout_pixel(r, 16 << 11));
    wr(r, 0x680600, 0x00100130);
    nv3_rig_shown(r, 0);
    CHECK(nv3_rig_scanout_pixel(r, 16 << 10) == 0x01ffff, "15 bpp: %06x", nv3_rig_scanout_pixel(r, 16 << 10));
    nv3_rig_destroy(r);
}

static unsigned
ar13_read(nv3_rig_t *r)
{
    nv3_rig_in(r, 0x3da);
    nv3_rig_out(r, 0x3c0, 0x33);
    const unsigned value = nv3_rig_in(r, 0x3c1);
    nv3_rig_in(r, 0x3da);
    return value;
}

static void
ar13_write(nv3_rig_t *r, uint8_t value)
{
    nv3_rig_in(r, 0x3da);
    nv3_rig_out(r, 0x3c0, 0x33);
    nv3_rig_out(r, 0x3c0, value);
}

/* NVIDIA's Linux 71.86 leaves AR13 at 8 from text mode in its 32 bpp mode. The svga core's 32 bpp renderer panned by
   3 pixels into a left border of 0 and wrote before its line buffer (ASan). Extended scanout (CR28 bits 1:0 set) does
   not pan by AR13; VGA scanout does, and AR13 reads back what was written. */
static void
test_display_extended_pel_panning(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    ar13_write(r, 8);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 8, "VGA scanout pans by %u", display.pel_panning);
    crtc_write(r, 0x28, 3);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 0, "32 bpp scanout pans by %u", display.pel_panning);
    CHECK(ar13_read(r) == 8, "AR13 reads %02x", ar13_read(r));
    ar13_write(r, 4);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 0 && ar13_read(r) == 4, "AR13 4 at 32 bpp: pans by %u, reads %02x",
          display.pel_panning, ar13_read(r));
    crtc_write(r, 0x28, 0);
    nv3_rig_display(r, &display);
    CHECK(display.pel_panning == 4, "VGA scanout again pans by %u", display.pel_panning);
    nv3_rig_destroy(r);
}

/* rivafb (Linux 2.4.18) and xf86-video-nv 2.1.17 (riva_hw.c's SetStartAddress) put the start address in dwords in
   CR0C/0D, CR19 and CR2D and its low two bits in AR13 ((start & 3) << 1); the TNT BIOS's VBE display start writes AR13
   the same way at 8 and 16 bpp. Extended scanout starts that many bytes on, (AR13 >> 1) & 3, and still gives the svga
   core no pel panning, so no renderer writes before its line buffer. 71.86's AR13 of 8 moves nothing. Before, the pan
   was dropped: the RIVA 128's 16 bpp desktop under Utah-GLX's X server sat a pixel right of where it was set. */
static void
test_display_extended_byte_panning(void)
{
    static const struct {
        nv3_rig_board_t kind;
        uint8_t         depth, ar13;
        uint32_t        bytes;
    } cases[] = {
        { NV3_RIG_RIVA128, 2, 4, 2 },
        { NV3_RIG_RIVA128, 1, 6, 3 },
        { NV3_RIG_RIVA128, 1, 2, 1 },
        { NV3_RIG_TNT,     2, 4, 2 },
        { NV3_RIG_TNT,     3, 8, 0 },
        { NV3_RIG_TNT,     0, 4, 0 },
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t        *r = nv3_rig_create(cases[c].kind == NV3_RIG_TNT ? tnt->board : cases[c].kind, 0, 0);
        nv3_rig_display_t display;

        nv3_rig_out(r, 0x3c4, 0x06); /* the RIVA 128's extended CRTC lock */
        nv3_rig_out(r, 0x3c5, 0x57);
        crtc_write(r, 0x0c, 0x12);
        crtc_write(r, 0x0d, 0x34);
        crtc_write(r, 0x28, cases[c].depth);
        ar13_write(r, cases[c].ar13);
        nv3_rig_display(r, &display);
        CHECK(display.frame_start == 0x48d0u + cases[c].bytes && display.pel_panning == (cases[c].depth ? 0u : cases[c].ar13),
              "case %u: CR28 %u, AR13 %u: the frame starts at %x, pel panning %u", c, cases[c].depth, cases[c].ar13,
              display.frame_start, display.pel_panning);
        nv3_rig_destroy(r);
    }
}

/* Windows 98 shows its shutdown splash in a VGA mode of 256 colours, 320x400, which follows the desktop's extended 16
   or 32 bpp scanout (CR28 bits 1:0 set, then clear; Detonator 3.68, 30.82 and 71.84). Without an extended format the
   svga core picks the VGA's renderer by 8 bits a pixel. Before, it kept the desktop's depth and drew the splash's
   bytes as 16 bpp pixels: two copies of it in wrong colours (71.84), or green stripes (3.68). */
static void
test_display_vga_depth(void)
{
    for (unsigned format = 1; format < 4; format++) {
        nv3_rig_t *r = tnt_rig();

        crtc_write(r, 0x28, (uint8_t) format);
        crtc_write(r, 0x28, 0);
        CHECK(nv3_rig_core_depth(r) == 8, "VGA after format %u: depth %u", format, nv3_rig_core_depth(r));
        crtc_write(r, 0x28, (uint8_t) format);
        nv3_rig_reset(r);
        CHECK(nv3_rig_core_depth(r) == 8, "reset after format %u: depth %u", format, nv3_rig_core_depth(r));
        nv3_rig_destroy(r);
    }
}

/* nouveau's DPMS writes CR1A bits 7:6, the sync disables: 80h standby (no horizontal sync), 40h suspend (no vertical
   sync), C0h off; for every state but on it also sets SR01 bit 5 (screen off), and for off clears CR17 bit 7. The
   640x480x16 mode's timings stay. Any sync off puts the svga core in its DPMS state (a black frame), and a screen that
   is off keeps the mode's width. Before, the core kept the last picture as the CRTC stopped, and with the screen off
   took the width in character clocks: 80 pixels, a size its DPMS state then kept. */
static void
test_display_dpms(void)
{
    static const struct {
        uint8_t sr01, cr17, cr1a;
    } states[] = {
        { 0x01, 0xc3, 0x04 },
        { 0x21, 0xc3, 0x84 },
        { 0x21, 0xc3, 0x44 },
        { 0x21, 0x43, 0xc4 }
    };
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x01, 0x4f);
    crtc_write(r, 0x28, 0x02);
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        nv3_rig_out(r, 0x3c4, 1);
        nv3_rig_out(r, 0x3c5, states[i].sr01);
        crtc_write(r, 0x17, states[i].cr17);
        crtc_write(r, 0x1a, states[i].cr1a);
        nv3_rig_display(r, &display);
        CHECK(display.dpms == (i != 0) && display.width == 640, "SR01 %02x CR17 %02x CR1A %02x: DPMS %d, %u pixels",
              states[i].sr01, states[i].cr17, states[i].cr1a, display.dpms, display.width);
    }
    nv3_rig_destroy(r);
}

/* A text or VGA graphics mode with the screen off (SR01 bit 5) keeps its timing, which the monitor still sees: 80
   characters of 9 pixels (8 with SR01 bit 0) or a graphics mode's 8, black. NVIDIA's Linux drivers blank the console
   so for DPMS standby. The model counted that width in character clocks, an 80-pixel frame. */
static void
test_display_screen_off_width(void)
{
    static const struct {
        uint8_t  cr01, gr06, ar10, sr01;
        unsigned width;
    } states[] = {
        { 0x4f, 0x0e, 0x0c, 0x00, 720 },
        { 0x4f, 0x0e, 0x0c, 0x20, 720 },
        { 0x4f, 0x0e, 0x0c, 0x21, 640 },
        { 0x4f, 0x05, 0x01, 0x21, 640 },
        { 0x27, 0x05, 0x01, 0x29, 640 }
    }; /* modes 3, 12h, 0Dh */
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x17, 0xa3);
    crtc_write(r, 0x28, 0x00);
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        crtc_write(r, 0x01, states[i].cr01);
        nv3_rig_out(r, 0x3ce, 0x06);
        nv3_rig_out(r, 0x3cf, states[i].gr06);
        (void) nv3_rig_in(r, 0x3da);
        nv3_rig_out(r, 0x3c0, 0x30);
        nv3_rig_out(r, 0x3c0, states[i].ar10);
        nv3_rig_out(r, 0x3c4, 1);
        nv3_rig_out(r, 0x3c5, states[i].sr01);
        nv3_rig_display(r, &display);
        CHECK(display.width == states[i].width, "CR01 %02x GR06 %02x AR10 %02x SR01 %02x: %u pixels, not %u",
              states[i].cr01, states[i].gr06, states[i].ar10, states[i].sr01, display.width, states[i].width);
    }
    nv3_rig_destroy(r);
}

/* CR24 bit 7 reads the attribute controller's flip-flop (1: the next 3C0h write is data) and CR26 its index as 3C0h
   reads it, palette address source bit 5 included (envytools nv_vga.xml AR_STATE and ARX; nouveau nvreg.h: "ro copy of
   0x60.3c0"). The model kept them as plain storage, so a write read back in place of the state. */
static void
test_display_attribute_state(void)
{
    nv3_rig_t *r = tnt_rig();

    crtc_write(r, 0x24, 0x00);
    crtc_write(r, 0x26, 0x00);
    (void) nv3_rig_in(r, 0x3da);
    nv3_rig_out(r, 0x3c0, 0x33); /* index 13h, palette address source set */
    CHECK((crtc_read(r, 0x24) & 0x80) && crtc_read(r, 0x26) == 0x33, "%s: after an index CR24 %02x CR26 %02x",
          tnt->name, crtc_read(r, 0x24), crtc_read(r, 0x26));
    nv3_rig_out(r, 0x3c0, 0x00);
    CHECK(!(crtc_read(r, 0x24) & 0x80), "%s: after the data CR24 %02x", tnt->name, crtc_read(r, 0x24));
    nv3_rig_out(r, 0x3c0, 0x20);
    (void) nv3_rig_in(r, 0x3da);
    CHECK(!(crtc_read(r, 0x24) & 0x80) && crtc_read(r, 0x26) == 0x20, "%s: after 3DAh CR24 %02x CR26 %02x", tnt->name,
          crtc_read(r, 0x24), crtc_read(r, 0x26));
    nv3_rig_destroy(r);
}

/* PRAMDAC TEST_CONTROL (680608h) keeps bits 12 (test point insert) and 16 (DAC power-down) (nouveau nvreg.h), and
   with bit 16 set the DAC sends no picture. NVIDIA's drivers write 10000h to blank the display for standby and when
   they turn the DAC off, and 0 to bring it back (29.57 dacDisableDac, dacEnableDac, mcPowerEnterL1; 71.84 for
   Windows 98 traced). Before, it read 0 and the picture stayed. */
static void
test_display_dac_power_down(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    nv3_rig_out(r, 0x3c4, 1);
    nv3_rig_out(r, 0x3c5, 0x01);
    crtc_write(r, 0x17, 0xc3);
    crtc_write(r, 0x1a, 0x04);
    crtc_write(r, 0x01, 0x4f);
    crtc_write(r, 0x28, 0x02);
    wr(r, 0x680608, 0xffffffff);
    nv3_rig_display(r, &display);
    CHECK(rd(r, 0x680608) == 0x00011000 && display.dpms && display.width == 640,
          "all ones: TEST_CONTROL %08x, blank %d, %u pixels", rd(r, 0x680608), display.dpms, display.width);
    wr(r, 0x680608, 0);
    nv3_rig_display(r, &display);
    CHECK(!rd(r, 0x680608) && !display.dpms, "0: TEST_CONTROL %08x, blank %d", rd(r, 0x680608), display.dpms);
    nv3_rig_destroy(r);
}

/* PCRTC 600818h. On the GeForce2 GTS the GPIO register keeps what is written: NVIDIA's drivers set bit 16 at start-up
   and clear it by read-modify-write later (71.84 for Windows 98; 66.94 and 71.89 alike). The GeForce 256 has
   no GPIO register there: the address aliases CURSOR_CONFIG (nouveau nvreg.h), and the drivers write it before any
   CURSOR_CONFIG write. The TNT family has neither. Before, it read 0 on every chip. */
static void
test_display_pcrtc_gpio(void)
{
    nv3_rig_t *r = tnt_rig();

    wr(r, 0x600810, 0x02000100);
    wr(r, 0x600818, 0x00010000);
    if (tnt->board == NV3_RIG_GEFORCE256)
        CHECK(rd(r, 0x600818) == 0x00010000 && rd(r, 0x600810) == 0x00010000,
              "GeForce 256: 600818h %08x, CURSOR_CONFIG %08x after 10000h to 600818h", rd(r, 0x600818),
              rd(r, 0x600810));
    else if (tnt->board == NV3_RIG_GEFORCE2)
        CHECK(rd(r, 0x600818) == 0x00010000 && rd(r, 0x600810) == 0x02000100,
              "GeForce2: GPIO %08x, CURSOR_CONFIG %08x after 10000h to 600818h", rd(r, 0x600818), rd(r, 0x600810));
    else
        CHECK(!rd(r, 0x600818), "TNT family: 600818h reads %08x", rd(r, 0x600818));
    nv3_rig_destroy(r);
}

/* Detonator 6.50 for Windows 2000 leaves CR17 at A3h (word mode) in its 1024x768x32 mode, where 72.14 writes E3h;
   both show their desktops on a TNT, so extended scanout reads video memory linearly whatever CR17 and CR14 say.
   Before, the svga core applied word-mode addressing to it: two side-by-side copies of the desktop, lines doubled. */
static void
test_display_extended_linear(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    crtc_write(r, 0x17, 0xa3);
    nv3_rig_display(r, &display);
    CHECK(!display.linear, "VGA scanout with CR17 A3h addresses linearly");
    crtc_write(r, 0x28, 0x03);
    nv3_rig_display(r, &display);
    CHECK(display.linear, "32 bpp scanout with CR17 A3h does not address linearly");
    nv3_rig_destroy(r);
}

/* NVIDIA's 71.84 for Windows 98 hands the screen to a full-screen DOS box with PFB tile region 0 still on (base 0,
   limit 12FFFFh, pitch 800h: its 800x600 desktop) and PCRTC CONFIG 0; the video BIOS's VBE mode 101h then draws
   through the banked A0000h window and is scanned out from CR0C-0D. In an extended mode (CR28 bits 1:0 set) the
   window reaches video memory through the tile regions, as BAR1 and extended scanout do; in a VGA mode neither the
   window nor scanout does. Before, window accesses reached their linear address while scanout read through the
   region: the VBE screen showed each line as four 256-byte pieces (nvdisp gsys-desk, step 3). */
static void
test_display_window_tiles(void)
{
    static const uint32_t offsets[] = { 0x600, 0x804, 0x10a08 };
    nv3_rig_t            *r         = tnt_rig();

    if (tnt->board >= NV3_RIG_GEFORCE256) {
        wr(r, 0x100200, 0x08b11110); /* CFG0 as 71.84 finds it on these boards */
        wr(r, 0x100244, 0x0012ffff);
        wr(r, 0x100248, 0x800);
        wr(r, 0x100240, 0x80000000);
        for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            const uint32_t value = 0x5a000000u | offsets[i];
            nv3_rig_bar1_write(r, offsets[i], value, 4);
            CHECK(*(const uint32_t *) (nv3_rig_vram(r) + offsets[i]) != value, "%s: BAR1 %xh is not tiled", tnt->name,
                  offsets[i]);
            crtc_write(r, 0x28, 1); /* 8 bpp extended scanout */
            CHECK(*(const uint32_t *) (nv3_rig_vram(r) + nv3_rig_window_vram(r, offsets[i])) == value,
                  "%s: 8 bpp, the window at %xh reaches %xh, not BAR1's dword", tnt->name, offsets[i],
                  nv3_rig_window_vram(r, offsets[i]));
            crtc_write(r, 0x28, 0);
            CHECK(nv3_rig_window_vram(r, offsets[i]) == offsets[i], "%s: VGA mode, the window at %xh reaches %xh",
                  tnt->name, offsets[i], nv3_rig_window_vram(r, offsets[i]));
        }
    }
    nv3_rig_destroy(r);
}

/* A byte pan in extended scanout through a tile region: the CRTC fetches whole dwords through the tile map and drops
   the pan's bytes. NVIDIA's Windows 98 drivers leave a tile region on for the full-screen DOS box, and the BIOS's VBE
   display start pans by bytes there (gsys-desk step 3: 101h, a 1024-byte line, (3, 2)). The frame starts in the
   start address's dword and the svga core pans the line by the pan's pixels. Before, scanout started at the panned
   byte and read four bytes through the tile map from there: the last one to three pixels before each 256-byte block
   came from the wrong place, a red column at 253-255 on 71.84. */
static void
test_display_tiled_byte_panning(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;
    uint32_t          line[640];

    if (tnt->board >= NV3_RIG_GEFORCE256) {
        wr(r, 0x100200, 0x08b11110); /* CFG0 as 71.84 finds it on these boards */
        wr(r, 0x100244, 0x0012ffff);
        wr(r, 0x100248, 0x400);
        wr(r, 0x100240, 0x80000000);
        for (uint32_t i = 0; i < 0x800; i += 4) {
            uint32_t value = 0;
            for (unsigned b = 0; b < 4; b++)
                value |= (uint32_t) (((i + b) * 37 + ((i + b) >> 8) * 101) & 0xff) << (8 * b);
            nv3_rig_bar1_write(r, i, value, 4);
        }
        crtc_write(r, 0x01, 0x4f);
        crtc_write(r, 0x0c, 0x00);
        crtc_write(r, 0x0d, 0x00);
        crtc_write(r, 0x17, 0xe3);
        crtc_write(r, 0x28, 1); /* 8 bpp extended scanout */
        CHECK(nv3_rig_window_vram(r, 0x100) != nv3_rig_window_vram(r, 0xff) + 1, "%s: 256-byte blocks not moved",
              tnt->name);
        for (unsigned pan = 0; pan < 4; pan++) {
            unsigned wrong = 0, first = 0;
            ar13_write(r, (uint8_t) (pan << 1));
            nv3_rig_display(r, &display);
            nv3_rig_scan_line(r, line, 640);
            for (unsigned x = 0; x < 640; x++) {
                if (line[x] != (((pan + x) * 37 + ((pan + x) >> 8) * 101) & 0xff) && !wrong++)
                    first = x;
            }
            CHECK(display.frame_start == 0 && !wrong, "%s: pan %u from %xh, %u pixels wrong, the first at %u",
                  tnt->name, pan, display.frame_start, wrong, first);
        }
    }
    nv3_rig_destroy(r);
}

/* The video overlay as NVIDIA's Linux 71.86 drives it for Xv: its resource manager starts with both buffers free
   (OE_STATE 01000000h, SU_STATE 110000h), programs a buffer and hands it over by toggling its SU_STATE bit, sets the
   OVERLAY bits one read-modify-write at a time, and takes the buffer's end from the interrupt and the OE_STATE bits that
   changed. Without the overlay its window showed the color key. */
static void
test_display_overlay(void)
{
    static const uint8_t pictures[2][8] = {
        { 235, 128, 235, 128, 81, 90,  81, 240 },
        { 41,  240, 41,  110, 16, 128, 16, 128 }
    };
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;
    uint32_t          line[16];

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x140, 1);
    crtc_write(r, 0x28, 3); /* the key is a raw pixel of a 32 bpp screen */
    memcpy(nv3_rig_vram(r) + 0x10000, pictures[0], 8);
    memcpy(nv3_rig_vram(r) + 0x20000, pictures[1], 8);
    wr(r, 0x680204, 1);
    wr(r, 0x680208, 0x110);
    wr(r, 0x680224, 0);
    wr(r, 0x680224, 0x01000000);
    wr(r, 0x680228, 0x00110000);
    wr(r, 0x68022c, 0);
    wr(r, 0x680140, 1);
    wr(r, 0x68028c, 0x10000);
    wr(r, 0x680280, 0x69);
    wr(r, 0x680284, 0x3e);
    wr(r, 0x680288, 0x89);
    wr(r, 0x68020c, 0x10000);
    wr(r, 0x680214, 0x10);
    wr(r, 0x680230, 0x00030002); /* x 2, y 3 */
    wr(r, 0x680234, 0x00020008); /* 8x2 */
    wr(r, 0x680200, 0x04000400); /* half a texel a pixel */
    wr(r, 0x680240, 0x000101fe);
    wr(r, 0x680244, rd(r, 0x680244) | 0x10);
    wr(r, 0x680244, rd(r, 0x680244) | 0x100);
    wr(r, 0x680228, rd(r, 0x680228) ^ 0x10000);
    wr(r, 0x680244, rd(r, 0x680244) | 1);
    CHECK(rd(r, 0x680244) == 0x111, "OVERLAY %08x", rd(r, 0x680244));
    nv3_rig_frame(r);
    for (unsigned x = 0; x < 16; x++)
        line[x] = x == 4 ? 0x123456 : 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK(line[1] == 0x0101fe && line[2] == 0xffffff && line[4] == 0x123456 && line[6] >> 16 == 0xff && !(line[6] & 0x00fcfc) && line[10] == 0x0101fe,
          "line %06x %06x %06x %06x %06x", line[1], line[2], line[4], line[6], line[10]);
    CHECK(rd(r, 0x680224) == 0 && !nv3_rig_irq(r), "OE_STATE %08x, irq %d before the frame ends", rd(r, 0x680224),
          nv3_rig_irq(r));
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, 0x680224) == 0x00010001 && (rd(r, 0x680100) & 1) && (rd(r, 0x100) & 0x10000) && nv3_rig_irq(r),
          "OE_STATE %08x, INTR %08x, PMC %08x, irq %d after it", rd(r, 0x680224), rd(r, 0x680100), rd(r, 0x100),
          nv3_rig_irq(r));
    wr(r, 0x680100, 1);
    /* the same picture stays on screen until the other buffer is handed over */
    nv3_rig_frame(r);
    line[2] = 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK(line[2] == 0xffffff, "the next frame shows %06x", line[2]);
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, 0x680224) == 0x00010001, "OE_STATE %08x: nothing new was shown", rd(r, 0x680224));
    wr(r, 0x680210, 0x20000);
    wr(r, 0x680218, 0x10);
    wr(r, 0x680228, rd(r, 0x680228) ^ 0x100000);
    nv3_rig_frame(r);
    line[2] = 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK((line[2] & 0xff) >= 0xfc && !(line[2] & 0xfcfc00) && rd(r, 0x680224) == 0x01010001, "buffer 1 shows %06x, OE_STATE %08x",
          line[2], rd(r, 0x680224));
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, 0x680224) == 0x01110011, "OE_STATE %08x after buffer 1", rd(r, 0x680224));
    /* Win98's 3.68 keeps to one buffer: its interrupt handler clears bit 24 before it hands the buffer over again. A frame
       that starts in between still shows the buffer on screen; with bit 24 read for it, a black frame showed now
       and then (the other buffer, never programmed). */
    wr(r, 0x680224, 0x00110011);
    nv3_rig_frame(r);
    line[2] = 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK((line[2] & 0xff) >= 0xfc && !(line[2] & 0xfcfc00), "OE_STATE bit 24 cleared: %06x", line[2]);
    wr(r, 0x680224, 0x01110011);
    /* under a ramp the key matches the pixels of its colour, as the ramp shows them */
    crtc_write(r, 0x28, 3);
    wr(r, 0x680600, 0x00100130);
    nv3_rig_out(r, 0x3c8, 0);
    for (unsigned i = 0; i < 768; i++)
        nv3_rig_out(r, 0x3c9, 255 - i / 3);
    nv3_rig_display(r, &display);
    nv3_rig_frame(r);
    line[2] = nv3_rig_shown(r, 0x0101fe);
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK((line[2] & 0xff) >= 0xfc && !(line[2] & 0xfcfc00), "the key under a ramp: %06x", line[2]);
    wr(r, 0x680600, 0);
    crtc_write(r, 0x28, 0);
    nv3_rig_display(r, &display);
    wr(r, 0x680244, rd(r, 0x680244) & ~1u);
    nv3_rig_frame(r);
    line[2] = 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK(line[2] == 0x0101fe, "an overlay off shows %06x", line[2]);
    nv3_rig_destroy(r);
}

/* The overlay's filters, which NVIDIA's resource managers turn on for every overlay (29.57's videoInit_NV04, Linux
   71.86, Win98 3.68: CONTROL_Y 680204h = 1, CONTROL_X 680208h = 110h; nouveau CONTROL_X = 111h, "BLUR_ON" and
   "SHARPENING_ON, SMOOTHING_ON"): CONTROL_Y bit 0 mixes a row with the next, CONTROL_X bit 8 a texel with the next,
   each by the step's fraction. A buffer's OFFSET bits 5:4 (68021Ch, 680220h) start its rows that many quarter lines
   down: 29.57's class047KickoffBuffer_NV04 sets bit 5 for a source half a line down, class63KickoffBuffer_NV04 both
   from its pitch's low bits. The model showed the nearest texel and ignored OFFSET: a DirectDraw overlay at twice its
   size showed its one-texel stripes with no shade between black and white (nvdisp's gsys-ovl). */
static void
test_display_overlay_filters(void)
{
    /* two rows of four YUYV texels, grey: black and white in turn, then white */
    static const uint8_t source[2][8] = {
        { 16,  128, 235, 128, 16,  128, 235, 128 },
        { 235, 128, 235, 128, 235, 128, 235, 128 }
    };
    /* the red of pixels (0, 0), (1, 0) and (0, 1) (window x, y), as levels: 0 black, 1 a quarter, 2 half way, 4
       white; -1 unchecked */
    static const struct {
        uint32_t control_y, control_x, offset;
        int      levels[3];
    } cases[] = {
        { 0x001, 0x110, 0x00, { 0, 2, 2 }   }, /* NVIDIA's */
        { 0x001, 0x111, 0x00, { 0, 2, 2 }   }, /* nouveau's */
        { 0x000, 0x000, 0x00, { 0, 0, 0 }   }, /* the texel at or before the place */
        { 0x010, 0x011, 0x00, { 0, 0, 0 }   }, /* the other bits alone */
        { 0x001, 0x110, 0x20, { 2, -1, 4 }  }, /* half a line down */
        { 0x001, 0x110, 0x10, { 1, -1, -1 } }, /* a quarter */
        { 0x000, 0x110, 0x20, { 0, -1, 4 }  }, /* half a line down, unfiltered */
    };
    static const int pixels[3][2] = {
        { 2, 3 },
        { 3, 3 },
        { 2, 4 }
    }; /* screen x, y */

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r = tnt_rig();
        uint32_t   line[16];

        wr(r, PMC_ENABLE, 0xffffffff);
        crtc_write(r, 0x28, 3);
        for (unsigned row = 0; row < 2; row++)
            memcpy(nv3_rig_vram(r) + 0x10000 + 0x10 * row, source[row], sizeof(source[row]));
        wr(r, 0x680204, cases[c].control_y);
        wr(r, 0x680208, cases[c].control_x);
        wr(r, 0x680224, 0x01000000);
        wr(r, 0x680228, 0x00110000);
        wr(r, 0x68020c, 0x10000);
        wr(r, 0x680214, 0x10);
        wr(r, 0x68021c, cases[c].offset);
        wr(r, 0x680230, 0x00030002); /* x 2, y 3 */
        wr(r, 0x680234, 0x00040008); /* 8x4 */
        wr(r, 0x680200, 0x04000400); /* half a texel a pixel */
        wr(r, 0x680244, 0x101);      /* on, YUYV, no key */
        wr(r, 0x680228, rd(r, 0x680228) ^ 0x10000);
        nv3_rig_frame(r);
        for (unsigned p = 0; p < 3; p++) {
            static const int low[5] = { 0, 0x38, 0x78, 0, 0xf8 }, high[5] = { 4, 0x48, 0x88, 0, 0xff };
            const int        level = cases[c].levels[p];
            if (level < 0)
                continue;
            for (unsigned x = 0; x < 16; x++)
                line[x] = 0x0101fe;
            nv3_rig_overlay_line(r, pixels[p][1], line, 16);
            const int red = (line[pixels[p][0]] >> 16) & 0xff;
            CHECK(red >= low[level] && red <= high[level], "CONTROL_Y %03x CONTROL_X %03x OFFSET %02x: pixel %u red %02x",
                  cases[c].control_y, cases[c].control_x, cases[c].offset, p, red);
        }
        nv3_rig_destroy(r);
    }
}

/* The ASUS TNT2 and GeForce2 BIOSes set their 320- and 400-wide VBE modes (10Eh, 10Fh, 130h-136h) with SR01 = 09h,
   the VGA half dot clock, and a VPLL at half the 640-wide modes' rate: mode 10Eh, CR01 = 27h and CR28 = 2, runs a
   12.59 MHz pixel clock over 50 characters of 8 pixels, 31.5 kHz. Extended scanout counts 8 pixels a character
   whatever SR01 says; with 16 the line showed 640 pixels, two rows of the 320-wide picture side by side. */
static void
test_display_half_dot_clock(void)
{
    nv3_rig_t        *r = tnt_rig();
    nv3_rig_display_t display;

    nv3_rig_out(r, 0x3c4, 0x01);
    nv3_rig_out(r, 0x3c5, 0x09);
    crtc_write(r, 0x01, 0x27);
    crtc_write(r, 0x17, 0xe3);
    crtc_write(r, 0x28, 0x02);
    nv3_rig_display(r, &display);
    CHECK(display.width == 320, "320x200x16 with SR01 09h shows %u pixels a line", display.width);
    nv3_rig_destroy(r);
}

/* PRMVGA (envytools MMIO map, NV4 on): BAR0 0A0000h-0BFFFFh is the VGA memory window, a byte at a time, as PRMFB
   on the RIVA 128. Before, the range was not decoded and read 0. */
static void
test_display_prmvga(void)
{
    nv3_rig_t *r = tnt_rig();

    nv3_rig_write(r, 0xb8010, 0x5a, 1);
    nv3_rig_write(r, 0xb8011, 0xa5, 1);
    CHECK(nv3_rig_read(r, 0xb8010, 1) == 0x5a && nv3_rig_read(r, 0xb8010, 2) == 0xa55a,
          "PRMVGA B8010h reads %02x, %04x", nv3_rig_read(r, 0xb8010, 1), nv3_rig_read(r, 0xb8010, 2));
    nv3_rig_destroy(r);
}

/* NV10_CURSYNC (680404h, the NV10 family): bit 25 applies cursor updates in vertical retrace (xf86-video-nv and Haiku
   set it with a read-modify-write). The register keeps what is written. Before, it read 0. */
static void
test_display_cursync(void)
{
    nv3_rig_t *r = tnt_rig();

    if (tnt->board >= NV3_RIG_GEFORCE256) {
        wr(r, 0x680404, rd(r, 0x680404) | 0x02000000);
        CHECK(rd(r, 0x680404) == 0x02000000, "CURSYNC after setting bit 25: %08x", rd(r, 0x680404));
    }
    nv3_rig_destroy(r);
}

/* 600868h (nouveau's nv04 head rgpos, NV4 to NV40): bits 15:0 the scan line, as RASTER (600808h) counts it, 31:16 the
   horizontal position. Before, it read 0. */
static void
test_display_raster_position(void)
{
    nv3_rig_t *r = tnt_rig();

    nv3_rig_set_line(r, 123);
    CHECK((rd(r, 0x600808) & 0x7ff) == 123 && (rd(r, 0x600868) & 0xffff) == 123, "RASTER %08x, 600868h %08x",
          rd(r, 0x600808), rd(r, 0x600868));
    nv3_rig_destroy(r);
}

/* STRAPS bit 6 picks the PLLs' crystal: 14.318 MHz set, 13.5 MHz clear (xf86-video-nv nv_setup.c, envytools
   pstraps.rst). Every board's straps pick the crystal the model had fixed per chip; an override with bit 31 changes it.
   Before, the crystal was fixed per chip and the strap ignored. */
static void
test_display_crystal_strap(void)
{
    nv3_rig_t        *r      = tnt_rig();
    const uint32_t    straps = rd(r, PEXTDEV_STRAPS);
    nv3_rig_display_t display;

    nv3_rig_out(r, 0x3c2, nv3_rig_in(r, 0x3cc) | 0x0c); /* the VPLL */
    wr(r, 0x680508, 0x00023f09);                        /* crystal * 63 / 9 / 4 */
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == ((straps & 0x40) ? 25056815u : 23625000u), "straps %08x: %u Hz", straps,
          display.pixel_clock);
    wr(r, PEXTDEV_STRAPS, (straps ^ 0x40) | 0x80000000);
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == ((straps & 0x40) ? 23625000u : 25056815u), "straps bit 6 flipped: %u Hz",
          display.pixel_clock);
    nv3_rig_destroy(r);
}

/* CR1F locks the extended CRTC registers (CR19 and up): 57h unlocks them, 75h unlocks reads only and any other value
   locks them; it reads 3, 1 and 0 (envytools nv_vga.xml; 45.23's ReadCRTCLock_NV04 decodes those three and writes
   the result back to restore the lock). Before, CR1F locked nothing and read back the last value written. */
static void
test_display_crtc_lock(void)
{
    nv3_rig_t *r = tnt_rig();

    CHECK(crtc_read(r, 0x1f) == 3, "CR1F at power-on %02x", crtc_read(r, 0x1f));
    crtc_write(r, 0x2b, 0x01);
    crtc_write(r, 0x1f, 0x75);
    CHECK(crtc_read(r, 0x1f) == 1, "CR1F after 75h %02x", crtc_read(r, 0x1f));
    crtc_write(r, 0x2b, 0x02);
    CHECK(crtc_read(r, 0x2b) == 0x01, "CR2B took a write unlocked for reads only: %02x", crtc_read(r, 0x2b));
    crtc_write(r, 0x1f, 0x99);
    CHECK(crtc_read(r, 0x1f) == 0, "CR1F after 99h %02x", crtc_read(r, 0x1f));
    crtc_write(r, 0x2b, 0x03);
    crtc_write(r, 0x1f, 0x57);
    CHECK(crtc_read(r, 0x1f) == 3 && crtc_read(r, 0x2b) == 0x01, "CR1F after 57h %02x, CR2B %02x",
          crtc_read(r, 0x1f), crtc_read(r, 0x2b));
    crtc_write(r, 0x01, 0x4f); /* CR00-CR18 ignore the lock */
    crtc_write(r, 0x1f, 0x99);
    crtc_write(r, 0x01, 0x63);
    CHECK(crtc_read(r, 0x01) == 0x63, "CR01 under the lock %02x", crtc_read(r, 0x01));
    crtc_write(r, 0x1f, 0x57);
    nv3_rig_destroy(r);
}

/* 680514h's lock bits: after a VPLL write with a smaller P, NVIDIA's mode set waits for bit 31 to read set twice
   running, up to 100 reads (29.57's nvHalDacProgramPClk_NV04 and _NV10); the NV10 routines also wait for bit 30
   after MPLL and bit 29 after NVPLL. Read as 0, each wait ran out: three runs of 100 reads in a Linux 71.86 mode
   set on the TNT and the TNT2 (traced). */
static void
test_display_pll_lock(void)
{
    nv3_rig_t     *r      = tnt_rig();
    const uint32_t locked = tnt->board >= NV3_RIG_GEFORCE256 ? 0xe0000000u : 0x80000000u;

    wr(r, 0x680508, 0x0003d10d); /* VPLL, P 3 */
    wr(r, 0x680508, 0x0001d10d); /* P 1 */
    for (unsigned i = 0; i < 2; i++)
        CHECK((rd(r, 0x680514) & locked) == locked, "read %u: %08x, lock bits %08x", i, rd(r, 0x680514), locked);
    nv3_rig_destroy(r);
}

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t card_tests[] = {
    { "BIOS memory config",         test_card_bios_memory_config     },
    { "bus timing",                 test_card_bus_timing             },
    { "bus wait",                   test_card_bus_wait               },
    { "PMC_BOOT_0",                 test_card_boot_0                 },
    { "software interrupt",         test_card_software_interrupt     },
    { "interrupt line",             test_card_interrupt_line         },
    { "PRAMIN write protect",       test_card_pramin_write_protect   },
    { "PBUS and PMEDIA interrupts", test_card_pbus_pmedia_interrupts },
    { "PFB registers",              test_card_pfb_registers          },
    { "straps override",            test_card_straps_override        },
    { "subsystem alias",            test_card_subsystem_alias        },
    { "PMC engine reset",           test_card_pmc_engine_reset       },
    { "VGA window onto RAMIN",      test_card_vga_window_ramin       },
    { "PGRAPH DEBUG",               test_card_pgraph_debug           },
    { "vertex state reset",         test_card_vertex_state_reset     },
    { "PGRAPH state registers",     test_card_pgraph_state_registers },
    { "reset",                      test_card_reset                  },
    { "PBUS AGP mirror",            test_card_pbus_agp_mirror        },
    { "power state",                test_card_power_state            },
    { "VGA enable",                 test_card_vga_enable             },
    { "FIFO stage",                 test_card_fifo_stage             },
    { "kept registers",             test_card_kept_registers         },
    { "AGP",                        test_card_agp                    },
    { NULL,                         NULL                             }
};

static const test_t pfifo_tests[] = {
    { "PIO channel DMA_CTL valid", test_pfifo_pio_channel_dma_ctl_valid },
    { "linear pushbuffer PTE",     test_pfifo_linear_pushbuffer_pte     },
    { "invalid method",            test_pfifo_invalid_method            },
    { "manual switch DMA_CTL",     test_pfifo_manual_switch_dma_ctl     },
    { "pushbuffer bus time",       test_pfifo_pushbuffer_bus_time       },
    { "pushbuffer bus shared",     test_pfifo_pushbuffer_bus_shared     },
    { "timeslice FLIP_WAIT",       test_pfifo_timeslice_flip_wait       },
    { "timeslice one channel",     test_pfifo_timeslice_one_channel     },
    { "RAMRO runout",              test_pfifo_ramro_runout              },
    { "CACHE0 replay",             test_pfifo_cache0_replay             },
    { NULL,                        NULL                                 }
};

static const test_t twod_tests[] = {
    { "IFC X8R8G8B8 into 32 bits",             test_2d_ifc_xrgb_into_32_bit          },
    { "IFC into Y8",                           test_2d_ifc_y8                        },
    { "Y8 colour key",                         test_2d_y8_color_key                  },
    { "blit 32 bits",                          test_2d_blit_32_bit                   },
    { "GDI mono 32 bits",                      test_2d_gdi_mono_32_bit               },
    { "line",                                  test_2d_line                          },
    { "rectangle slots",                       test_2d_rectangle_slots               },
    { "IFC A8R8G8B8 into A8R8G8B8",            test_2d_ifc_argb_into_argb            },
    { "GDI rectangle into Y32",                test_2d_gdi_rect_y32                  },
    { "drawing takes no time",                 test_2d_drawing_untimed               },
    { "texture from CPU formats",              test_2d_texture_from_cpu_formats      },
    { "texture from CPU conversion",           test_2d_texture_from_cpu_conversion   },
    { "stretched image (class 76)",            test_2d_stretched_image               },
    { "mirrored stretched image",              test_2d_stretched_image_mirrored      },
    { "stretched image at the drivers' steps", test_2d_stretched_image_driver_steps  },
    { "stretched image into Y8",               test_2d_stretched_image_y8            },
    { "scaled image from YUV",                 test_2d_scaled_yuv                    },
    { "scaled image (class 63)",               test_2d_scaled_63                     },
    { "DVD subpicture",                        test_2d_dvd_transparent               },
    { "DVD methods",                           test_2d_dvd_methods                   },
    { "DVD across a switch",                   test_2d_dvd_across_switch             },
    { "DVD columns scaled",                    test_2d_dvd_columns_scaled            },
    { "DVD rows scaled",                       test_2d_dvd_rows_scaled               },
    { "DVD overlay formats",                   test_2d_dvd_overlay_formats           },
    { "DVD negative point",                    test_2d_dvd_negative_point            },
    { "GDI text",                              test_2d_gdi_text                      },
    { "NV1 pattern on 16-bit",                 test_2d_nv1_pattern_on_16_bit         },
    { "context methods",                       test_2d_context_methods               },
    { "wrong-class binds",                     test_2d_wrong_class_binds             },
    { "invalid methods",                       test_2d_invalid_methods               },
    { "notify errors",                         test_2d_notify_errors                 },
    { "methods never wait",                    test_2d_methods_never_wait            },
    { "notify without object",                 test_2d_notify_without_object         },
    { "pattern R5G5B5 colours",                test_2d_pattern_r5g5b5                },
    { "context object formats",                test_2d_context_object_formats        },
    { "data check forced failure",             test_2d_data_force_fail               },
    { "trapped data high",                     test_2d_trapped_data_high             },
    { "format methods",                        test_2d_format_methods                },
    { "draws without state",                   test_2d_draws_without_state           },
    { "patch exception",                       test_2d_patch_exception               },
    { "trapped method",                        test_2d_trapped_method                },
    { "surface methods",                       test_2d_surface_methods               },
    { "operation values",                      test_2d_operation_values              },
    { "PATCH",                                 test_2d_patch                         },
    { "NV5 images",                            test_2d_nv5_images                    },
    { "patched surface",                       test_2d_surface_patched               },
    { "indexed A8R8G8B8 palette into R5G6B5",  test_2d_indexed_argb_palette_into_565 },
    { "GDI pattern ROP 32 bits",               test_2d_gdi_pattern_rop_32_bit        },
    { "blit pattern ROP 32 bits",              test_2d_blit_pattern_rop_32_bit       },
    { "NV1 pattern (class 18)",                test_2d_nv1_pattern                   },
    { "transparent pattern",                   test_2d_pattern_transparent           },
    { "transparent pattern on Y8",             test_2d_pattern_y8_transparent        },
    { "opaque pattern on Y8",                  test_2d_pattern_y8                    },
    { "NV3 GDI (class 4B)",                    test_2d_nv3_gdi                       },
    { "NV3 surfaces (58h to 5Bh)",             test_2d_nv3_surfaces                  },
    { "NV3 surface format",                    test_2d_nv3_surface_format            },
    { "line into Y8",                          test_2d_line_y8                       },
    { "polyline",                              test_2d_polyline                      },
    { "polyline32",                            test_2d_polyline32                    },
    { "line state across a switch",            test_2d_line_state_across_switch      },
    { "image cursor across a switch",          test_2d_image_cursor_across_switch    },
    { "bitmap across a switch",                test_2d_bitmap_across_switch          },
    { "GDI bitmap sizes",                      test_2d_gdi_bitmap_sizes              },
    { "blit points across a switch",           test_2d_blit_points_across_switch     },
    { "stretched image across a switch",       test_2d_stretched_image_across_switch },
    { "scaled image across a switch",          test_2d_scaled_image_across_switch    },
    { "indexed image across a switch",         test_2d_indexed_image_across_switch   },
    { "mesh across a switch",                  test_2d_mesh_across_switch            },
    { "image progress registers",              test_2d_image_progress_registers      },
    { "object clip registers",                 test_2d_object_clip_registers         },
    { "XY vertex statuses",                    test_2d_xy_vertex_statuses            },
    { "XY image sizes",                        test_2d_xy_image_sizes                },
    { "XY clip statuses",                      test_2d_xy_clip_statuses              },
    { "XY data words",                         test_2d_xy_data_words                 },
    { "volatile reset",                        test_2d_volatile_reset                },
    { "bitmap data word",                      test_2d_bitmap_data_word              },
    { "solid shape forms",                     test_2d_solid_shape_forms             },
    { "unbound surfaces",                      test_2d_unbound_surfaces              },
    { "linear notifier PTE",                   test_2d_linear_notifier_pte           },
    { "FIFO access at reset",                  test_2d_fifo_access_at_reset          },
    { "beta1 class (12h)",                     test_2d_beta1_class                   },
    { "absent class",                          test_2d_absent_class                  },
    { "class 0",                               test_2d_class_zero                    },
    { "hardware class lists",                  test_2d_hw_class_lists                },
    { "alternative class IDs",                 test_2d_alt_class_ids                 },
    { "WAIT_FOR_IDLE",                         test_2d_wait_for_idle                 },
    { "flip values",                           test_2d_flip_values                   },
    { "flip at vblank",                        test_2d_flip_head_vblank              },
    { "NV3 GDI binds",                         test_2d_nv3_gdi_binds                 },
    { "NV1 solid classes",                     test_2d_nv1_solid_classes             },
    { "NV1 blit",                              test_2d_nv1_blit                      },
    { "NV1 IFC",                               test_2d_nv1_ifc                       },
    { "NV1 SIFC",                              test_2d_nv1_sifc                      },
    { "NV1 SIFM",                              test_2d_nv1_sifm                      },
    { "GDI fonts",                             test_2d_gdi_fonts                     },
    { "GDI COLOR0",                            test_2d_gdi_color0                    },
    { "15-bit images",                         test_2d_15_bit_images                 },
    { "solid color formats",                   test_2d_solid_color_formats           },
    { "image surface formats",                 test_2d_image_surface_formats         },
    { "blit surface formats",                  test_2d_blit_surface_formats          },
    { "blit overlap of two pitches",           test_2d_blit_overlap_pitches          },
    { "swizzled destinations",                 test_2d_swizzled_destinations         },
    { "SIFM values",                           test_2d_sifm_values                   },
    { "blend operations",                      test_2d_blend_operations              },
    { "SRCCOPY_AND alpha 0",                   test_2d_srccopy_and                   },
    { "context notifier binds",                test_2d_context_notify_bind           },
    { "M2MF negative pitch",                   test_2d_m2mf_negative_pitch           },
    { "M2MF fault",                            test_2d_m2mf_fault                    },
    { "past the limit",                        test_2d_past_limit                    },
    { "M2MF increments",                       test_2d_m2mf_increments               },
    { "M2MF bus time",                         test_2d_m2mf_bus_time                 },
    { "palette bus time",                      test_2d_palette_bus_time              },
    { "notifier bus time",                     test_2d_notifier_bus_time             },
    { "M2MF methods",                          test_2d_m2mf_methods                  },
    { NULL,                                    NULL                                  }
};

static const test_t threed_tests[] = {
    { "open clip",                         test_3d_open_clip                       },
    { "swizzled target",                   test_3d_swizzled_target                 },
    { "D3D0 triangle",                     test_3d_d3d0_triangle                   },
    { "D3D0 texel origins",                test_3d_d3d0_origins                    },
    { "D3D0 texture map",                  test_3d_d3d0_texture_map                },
    { "D3D0 source modes",                 test_3d_d3d0_source_modes               },
    { "D3D staging words",                 test_3d_d3d_staging_words               },
    { "NV10 triangle classes",             test_3d_nv10_triangle_classes           },
    { "D3D methods",                       test_3d_d3d_methods                     },
    { "STATE3D check",                     test_3d_state3d_check                   },
    { "vertex format exception",           test_3d_vertex_format_exception         },
    { "vertex method count",               test_3d_vertex_method_count             },
    { "Celsius state methods",             test_3d_celsius_state_methods           },
    { "Celsius warnings ignore the value", test_3d_celsius_warnings_ignore         },
    { "Celsius warning report",            test_3d_celsius_warning_report          },
    { "notify in use",                     test_3d_notify_in_use                   },
    { "Celsius draws without state",       test_3d_celsius_draws_without_state     },
    { "vertex array bus time",             test_3d_vertex_array_bus_time           },
    { "held across methods",               test_3d_held_across_methods             },
    { "held across images",                test_3d_held_across_images              },
    { "held across scaled images",         test_3d_held_across_scaled_images       },
    { "held across lines and triangles",   test_3d_held_across_lines_and_triangles },
    { "held across texture from CPU",      test_3d_held_across_texture_from_cpu    },
    { "held across surfaces",              test_3d_held_across_surfaces            },
    { "held across contexts",              test_3d_held_across_contexts            },
    { "held across M2MF",                  test_3d_held_across_m2mf                },
    { "held DMA textures",                 test_3d_held_dma_textures               },
    { "DMA texture cache",                 test_3d_dma_texture_cache               },
    { "DMA texture bus time",              test_3d_dma_texture_bus_time            },
    { "texture map",                       test_3d_texture_map                     },
    { "D3D registers",                     test_3d_d3d_registers                   },
    { "D3D state across a switch",         test_3d_d3d_state_across_switch         },
    { "D3D state across subchannels",      test_3d_d3d_state_across_subchannels    },
    { "D3D Celsius registers",             test_3d_d3d_celsius_registers           },
    { "busy time",                         test_3d_busy_time                       },
    { "Celsius logic op",                  test_3d_celsius_logic_op                },
    { "Celsius line width",                test_3d_celsius_line_width              },
    { "Celsius spot methods",              test_3d_celsius_spot_methods            },
    { "Celsius 96h logic op",              test_3d_celsius96_logic_op              },
    { "3D surface clip",                   test_3d_surface_clip                    },
    { NULL,                                NULL                                    }
};

static const test_t display_tests[] = {
    { "extended timing",           test_display_extended_timing       },
    { "start and offset",          test_display_start_and_offset      },
    { "planar banks",              test_display_planar_banks          },
    { "general control",           test_display_general_control       },
    { "direct palette",            test_display_direct_palette        },
    { "direct palette table",      test_display_direct_palette_table  },
    { "extended pel panning",      test_display_extended_pel_panning  },
    { "PCRTC config",              test_display_pcrtc_config          },
    { "VGA start",                 test_display_vga_start             },
    { "long horizontal blank",     test_display_long_horizontal_blank },
    { "cursor",                    test_display_cursor                },
    { "cursor in instance memory", test_display_cursor_ramin          },
    { "cursor address",            test_display_cursor_address        },
    { "32-bit cursor",             test_display_cursor_32bit          },
    { "inverting cursor",          test_display_cursor_inverting      },
    { "double-scanned cursor",     test_display_cursor_double_scan    },
    { "DPMS",                      test_display_dpms                  },
    { "screen-off width",          test_display_screen_off_width      },
    { "PCRTC GPIO",                test_display_pcrtc_gpio            },
    { "DAC power-down",            test_display_dac_power_down        },
    { "interlace",                 test_display_interlace             },
    { "extended linear",           test_display_extended_linear       },
    { "attribute state",           test_display_attribute_state       },
    { "extended byte panning",     test_display_extended_byte_panning },
    { "VGA depth",                 test_display_vga_depth             },
    { "half dot clock",            test_display_half_dot_clock        },
    { "PLL lock",                  test_display_pll_lock              },
    { "CRTC lock",                 test_display_crtc_lock             },
    { "PRMVGA",                    test_display_prmvga                },
    { "window tiles",              test_display_window_tiles          },
    { "tiled byte panning",        test_display_tiled_byte_panning    },
    { "CURSYNC",                   test_display_cursync               },
    { "raster position",           test_display_raster_position       },
    { "crystal strap",             test_display_crystal_strap         },
    { "overlay",                   test_display_overlay               },
    { "overlay filters",           test_display_overlay_filters       },
    { NULL,                        NULL                               }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
    { "card",    card_tests    },
    { "pfifo",   pfifo_tests   },
    { "2d",      twod_tests    },
    { "3d",      threed_tests  },
    { "display", display_tests }
};

/* nv4_tests [tnt2|geforce256|geforce2] [group [test]] */
int
main(int argc, char **argv)
{
    int ran = 0;

    for (size_t b = 1; b < sizeof(boards) / sizeof(boards[0]); b++)
        if (argc > 1 && !strcmp(argv[1], boards[b].name)) {
            tnt = &boards[b];
            argc--;
            argv++;
            break;
        }
    for (size_t g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (argc > 1 && strcmp(argv[1], groups[g].name))
            continue;
        for (const test_t *t = groups[g].tests; t->name; t++) {
            if (argc > 2 && strcmp(argv[2], t->name))
                continue;
            const int before = failures;
            skipped          = 0;
            t->run();
            printf("%s %s: %s\n", groups[g].name, t->name,
                   failures != before ? "FAILED" : skipped ? "skipped, drawing cannot be held here"
                                                           : "ok");
            ran++;
        }
    }
    if (!ran) {
        fprintf(stderr, "no group %s\n", argc > 1 ? argv[1] : "");
        return 2;
    }
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
