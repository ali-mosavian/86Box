/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the RIVA 128 (NV3) at register level, through the
 *          rig in vid_nv3_rig.h: the card's probe registers, PMC, PTIMER,
 *          real mode access and instance memory; the extended CRTC and
 *          PRAMDAC registers and the cursor; PFIFO's caches, RAMRO, RAMFC
 *          and DMA pusher; PGRAPH's traps, notifiers, 2D classes and
 *          guest-timed work; and Direct3D 5 triangles (class 17h).
 *          Objects and channels are set up as the NVIDIA-written XFree86
 *          driver (riva_hw.c, LoadStateExt) sets them up.
 *
 *          Run with a group name (card, ramdac, pfifo, pgraph, d3d0) for
 *          one group, or without for all of them; after a group,
 *          --pending names the tests the code under test does not pass
 *          yet, which are skipped.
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

/* Card */

static void
test_card_probe_reads(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    CHECK(rd(r, PMC_BOOT_0) == 0x00030110, "PMC_BOOT_0 %08x", rd(r, PMC_BOOT_0));
    const uint32_t boot = rd(r, PFB_BOOT_0);
    CHECK((boot & 3) == 2, "riva_hw.c reads RAM_AMOUNT 2 as 4 MB: %08x", boot);
    CHECK(!(boot & 0x20), "PFB_BOOT_0 %08x", boot);
    CHECK(rd(r, PEXTDEV_STRAPS) & 0x40, "14.318 MHz crystal strap");
    nv3_rig_destroy(r);

    r = nv3_rig_create(1, MB8, 0);
    CHECK(rd(r, PMC_BOOT_0) == 0x00030120, "ZX PMC_BOOT_0 %08x", rd(r, PMC_BOOT_0));
    CHECK(!(rd(r, PFB_BOOT_0) & 0x23), "RAM_AMOUNT 0 without bit 5 is 8 MB");
    CHECK(nv3_rig_config_read(r, 2, 2) == 0x0019, "ZX device ID %04x", nv3_rig_config_read(r, 2, 2));
    nv3_rig_destroy(r);
}

/* 86Box prices host accesses to video memory by the board's bus: the PCI RIVA 128 and RIVA 128ZX in PCI clocks,
   Creative's AGP CT6730 in AGP clocks (VIDEO_AGP, as 86Box's other AGP cards). */
static void
test_card_bus_timing(void)
{
    static const struct {
        nv3_rig_board_t board;
        const char     *name;
        int             agp;
    } boards[] = {
        { NV3_RIG_RIVA128,   "RIVA 128",   0 },
        { NV3_RIG_RIVA128ZX, "RIVA 128ZX", 0 },
        { NV3_RIG_CT6730,    "CT6730",     1 }
    };

    for (size_t i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        nv3_rig_t *r = nv3_rig_create(boards[i].board, MB8, 0);
        CHECK(nv3_rig_agp_timings(r) == boards[i].agp, "%s: %s access timings", boards[i].name,
              nv3_rig_agp_timings(r) ? "AGP" : "PCI");
        nv3_rig_destroy(r);
    }
}

/* A host access to BAR0 or BAR1 waits for the bus once, for its size, at the timings 86Box works out from the
   board's, as svga charges 86Box's other cards: a dword through BAR1 is one access, not four bytes. */
static void
test_card_bus_wait(void)
{
    static const nv3_rig_bus_t bus      = { .read_b = 11, .read_w = 13, .read_l = 17, .write_b = 3, .write_w = 5, .write_l = 7 };
    static const uint32_t      offset[] = { PGRAPH_INVALID_EN, 0x100000 }; /* a BAR0 register, BAR1 video memory */
    nv3_rig_t                 *r        = nv3_rig_create(NV3_RIG_RIVA128, MB4, 0);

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
                  "BAR%u %u-byte read and write wait %d and %d clocks, not %d and %d", bar, size, read_clocks,
                  write_clocks, read_timing, write_timing);
        }
    nv3_rig_destroy(r);
}

/* NVIDIA 3.37 takes the host bus from strap bit 5 (envytools: 1 AGP) and, on AGP, writes AGP_COMMAND through
   MMIO 184Ch; strap bit 3 on the RIVA 128ZX gives PCI ID 0019h, so Creative's 0018h board has it clear. The board
   signals AGP 2x (The Retro Web), which the RIVA 128ZX takes from strap bit 9. */
static void
test_card_ct6730_agp(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_CT6730, MB8, 0);

    const uint32_t straps = rd(r, PEXTDEV_STRAPS);
    CHECK(straps & 0x20, "AGP strap: %08x", straps);
    CHECK(!(straps & 0x08), "strap bit 3 picks PCI ID 0019h: %08x", straps);
    CHECK(straps & 0x200, "AGP 2x strap: %08x", straps);
    CHECK(nv3_rig_config_read(r, 0x02, 2) == 0x0018, "device ID %04x", nv3_rig_config_read(r, 0x02, 2));
    CHECK(nv3_rig_config_read(r, 0x06, 2) & 0x10, "STATUS %04x", nv3_rig_config_read(r, 0x06, 2));
    CHECK(nv3_rig_config_read(r, 0x34, 1) == 0x44, "capability pointer %02x", nv3_rig_config_read(r, 0x34, 1));
    CHECK(nv3_rig_config_read(r, 0x44, 4) == 0x00100002, "AGP 1.0, last in the list: %08x",
          nv3_rig_config_read(r, 0x44, 4));
    CHECK(nv3_rig_config_read(r, 0x48, 4) == 0x04000003, "AGP_STATUS %08x", nv3_rig_config_read(r, 0x48, 4));
    wr(r, PBUS_PCI + 0x4c, 0x04000101);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x04000101, "AGP_COMMAND %08x", nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_config_write(r, 0x4c, 0x00000316, 4);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0x00000102, "1x and 2x, no SBA or FW: %08x",
          nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);

    r = nv3_rig_create(NV3_RIG_RIVA128, MB4, 0);
    CHECK(!(rd(r, PEXTDEV_STRAPS) & 0x20), "PCI strap: %08x", rd(r, PEXTDEV_STRAPS));
    CHECK(!(nv3_rig_config_read(r, 0x06, 2) & 0x10), "no capability list");
    nv3_rig_config_write(r, 0x4c, 0x04000101, 4);
    CHECK(nv3_rig_config_read(r, 0x4c, 4) == 0, "no AGP_COMMAND on PCI: %08x", nv3_rig_config_read(r, 0x4c, 4));
    nv3_rig_destroy(r);
}

/* The BIOS sizes the memory and writes PFB_BOOT_0, which the drivers read (riva_hw.c's nv3GetConfig): ELSA's RIVA
   128 BIOS writes 06h (4 MB SGRAM, 128-bit), Creative's CT6730 BIOS 23h (SDRAM, RAM_AMOUNT 3: 8 MB). */
static void
test_card_bios_memory_config(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_CT6730, MB8, 0);

    wr(r, PFB_BOOT_0, 0x23);
    CHECK(rd(r, PFB_BOOT_0) == 0x23, "PFB_BOOT_0 after the CT6730 BIOS: %08x", rd(r, PFB_BOOT_0));
    nv3_rig_destroy(r);

    r = nv3_rig_create(NV3_RIG_RIVA128, MB4, 0);
    wr(r, PFB_BOOT_0, 0x06);
    CHECK(rd(r, PFB_BOOT_0) == 0x06, "PFB_BOOT_0 after the ELSA BIOS: %08x", rd(r, PFB_BOOT_0));
    nv3_rig_destroy(r);
}

/* envytools nv3_pfb.xml lists DEBUG_0 (100080h) and the unknown 044h, 0C0h and 100h as NV3 registers; they keep what
   is written, as the PFB registers of later chips do. */
static void
test_card_pfb_registers(void)
{
    nv3_rig_t     *r       = nv3_rig_create(NV3_RIG_RIVA128, MB4, 0);
    const uint32_t regs[]  = { 0x100044, 0x100080, 0x1000c0, 0x100100 };
    const uint32_t value[] = { 0x00000101, 0x00020002, 0x12345678, 0x0000a5a5 };

    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        wr(r, regs[i], value[i]);
        CHECK(rd(r, regs[i]) == value[i], "PFB %06x %08x", regs[i], rd(r, regs[i]));
    }
    nv3_rig_destroy(r);
}

static void
test_card_driver_init_idle(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_ROP);
    method(r, 1, 0, H_CLIP);
    method(r, 2, 0, H_PATTERN);
    CHECK(free_count(r) == 0x7c, "riva_hw.c records this as FifoEmptyCount: %x", free_count(r));
    CHECK(rd(r, PFIFO_INTR_0) == 0, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PGRAPH_INTR) == 0, "PGRAPH_INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(!(rd(r, PGRAPH_STATUS) & 1), "nv3Busy() spins on bit 0");
    nv3_rig_destroy(r);
}

static void
test_card_timer_counts(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PTIMER_CLOCK_DIV, 8);
    wr(r, PTIMER_CLOCK_MUL, 3);
    const uint32_t t0 = rd(r, PTIMER_TIME_LOW);
    nv3_rig_run_to(r, nv3_rig_now(r) + 1000000);
    const uint32_t t1 = rd(r, PTIMER_TIME_LOW);
    /* MPLL M=9 N=126 P=1 at 14.31818 MHz: 100.227 MHz * 3 / 8 = 37585222 ticks/s, 32 per tick */
    const int64_t delta = (int64_t) (t1 - t0) - 1202727;
    CHECK(delta >= -64 && delta <= 64, "%u ticks in a millisecond", t1 - t0);
    CHECK(!(t1 & 0x1f), "TIME_LOW %08x", t1);
    nv3_rig_destroy(r);
}

static void
test_card_timer_alarm(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PMC_INTR_EN_0, 1);
    wr(r, PTIMER_INTR_EN, 1);
    const uint32_t now = rd(r, PTIMER_TIME_LOW);
    wr(r, PTIMER_ALARM, now + 1000 * 32);
    const uint64_t wakeup = nv3_rig_wakeup(r);
    CHECK(wakeup >= 26604 && wakeup <= 26608, "1000 ticks at 37.585 MHz: %llu ns", (unsigned long long) wakeup);
    CHECK(!nv3_rig_irq(r), "no interrupt before the alarm");

    nv3_rig_run_to(r, nv3_rig_now(r) + wakeup);
    CHECK(nv3_rig_irq(r), "the alarm raises INTA");
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    wr(r, PTIMER_INTR, 1);
    CHECK(!nv3_rig_irq(r), "clearing PTIMER_INTR drops INTA");
    nv3_rig_destroy(r);
}

static void
test_card_vblank_and_soft_interrupts(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PGRAPH_INTR_EN, PGRAPH_INTR_VBLANK);
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_VBLANK, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(!nv3_rig_irq(r), "INTR_EN_0 is 0");
    CHECK((rd(r, PGRAPH_FIFO) & 1) == 1, "vertical blank must not stop the FIFO");

    wr(r, PMC_INTR_EN_0, 1);
    CHECK(nv3_rig_irq(r), "vertical blank raises INTA");
    CHECK(rd(r, PMC_INTR_LINE) == 0, "PMC_INTR_LINE %08x", rd(r, PMC_INTR_LINE));
    wr(r, PGRAPH_INTR, PGRAPH_INTR_VBLANK);
    CHECK(!nv3_rig_irq(r), "clearing the vertical blank drops INTA");

    wr(r, PMC_INTR_0, PMC_INTR_SOFT);
    CHECK(!nv3_rig_irq(r), "software interrupts need INTR_EN_0 bit 1");
    wr(r, PMC_INTR_EN_0, 2);
    CHECK(nv3_rig_irq(r), "a software interrupt raises INTA");
    nv3_rig_destroy(r);
}

static void
test_card_pmc_resets_pfifo(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PFIFO_RAMFC, 0x2200);
    wr(r, PMC_ENABLE, 0xfffffeff);
    CHECK(rd(r, PFIFO_RAMFC) == 0x1c00, "RAMFC %08x", rd(r, PFIFO_RAMFC));
    nv3_rig_destroy(r);
}

/* A warm restart from Win98 with NVIDIA's 3.37 resets the chipset, which asserts PCIRST#. Without a board reset,
   PRAMDAC_GENERAL_CONTROL kept the driver's 00100100h and the boot logo came up garbled. */
static void
test_card_reset(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, 0x680600, 0x00100100);
    wr(r, PFIFO_RAMFC, 0x2200);
    crtc_write(r, 0x28, 0x02);
    nv3_rig_reset(r);
    CHECK(rd(r, 0x680600) == 0 && rd(r, PFIFO_RAMFC) == 0x1c00 && crtc_read(r, 0x28) == 0,
          "GENERAL_CONTROL %08x, RAMFC %08x, CR28 %02x", rd(r, 0x680600), rd(r, PFIFO_RAMFC), crtc_read(r, 0x28));
    nv3_rig_destroy(r);
}

static void
rma_put(nv3_rig_t *r, uint8_t cr38, uint32_t value)
{
    crtc_write(r, 0x38, cr38);
    for (unsigned i = 0; i < 4; i++)
        nv3_rig_out(r, 0x3d0 + i, (uint8_t) (value >> (8 * i)));
}

static void
test_card_real_mode_access(void)
{
    static const uint8_t signature[4] = { 0x65, 0xd0, 0x16, 0x2b };
    nv3_rig_t           *r            = nv3_rig_create(0, MB4, 0);

    lock(r, 0x57);
    crtc_write(r, 0x38, 0x01);
    for (unsigned i = 0; i < 4; i++)
        CHECK(nv3_rig_in(r, 0x3d0 + i) == signature[i], "signature byte %u", i);

    rma_put(r, 0x03, PFB_CONFIG_0);
    rma_put(r, 0x05, 0x1234);
    CHECK(rd(r, PFB_CONFIG_0) == 0x1234, "PFB_CONFIG_0 %08x", rd(r, PFB_CONFIG_0));

    rma_put(r, 0x03, 0x01000010);
    rma_put(r, 0x05, 0xa1b2c3d4);
    CHECK(vram(r)[0x10] == 0xd4 && vram(r)[0x13] == 0xa1, "BAR1 through real mode access");
    nv3_rig_destroy(r);
}

/* The ELSA and Creative BIOSes save the window by reading DATA's low half at the old address, then read a dword
   high half first (3D2h, then 3D0h): each read reaches the address, or VBE PhysBasePtr gets PMC_BOOT_0's high half. */
static void
test_card_real_mode_access_high_half_first(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, PBUS_PCI + 0x14, 0xe5000000);
    lock(r, 0x57);
    rma_put(r, 0x03, PMC_BOOT_0);
    crtc_write(r, 0x38, 0x05);
    (void) nv3_rig_in(r, 0x3d0);
    (void) nv3_rig_in(r, 0x3d1);
    rma_put(r, 0x03, PBUS_PCI + 0x14);
    crtc_write(r, 0x38, 0x05);
    uint32_t value = (uint32_t) nv3_rig_in(r, 0x3d2) << 16;
    value |= (uint32_t) nv3_rig_in(r, 0x3d3) << 24;
    value |= nv3_rig_in(r, 0x3d0);
    value |= (uint32_t) nv3_rig_in(r, 0x3d1) << 8;
    CHECK(value == nv3_rig_config_read(r, 0x14, 4), "BAR1 %08x read as %08x", nv3_rig_config_read(r, 0x14, 4),
          value);
    nv3_rig_destroy(r);
}

static void
test_card_instance_memory(void)
{
    nv3_rig_t     *r       = nv3_rig_create(0, MB4, 0);
    const uint32_t address = 0x14 ^ (MB4 - 16);

    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x14, 0xaabbccdd, 4);
    CHECK(vram(r)[address] == 0xdd && vram(r)[address + 3] == 0xaa, "RAMIN 14h is video memory %06x", address);
    CHECK(nv3_rig_bar1_read(r, RAMIN_IN_BAR1 + 0x14, 4) == 0xaabbccdd, "RAMIN reads back");
    nv3_rig_destroy(r);
}

static void
test_card_pbus_mirror(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    CHECK((rd(r, PBUS_PCI) & 0xffff) == 0x12d2, "vendor %08x", rd(r, PBUS_PCI));
    wr(r, PBUS_PCI + 0x10, 0xe1000000);
    CHECK(nv3_rig_config_read(r, 0x13, 1) == 0xe1, "BAR0 %02x", nv3_rig_config_read(r, 0x13, 1));
    nv3_rig_destroy(r);
}

/* PBUS 1080h-10FFh keep what is written on the RIVA 128 too: nv3rm 3.37 clears 1084h bits 4:3 by read-modify-write,
   and its PBUSOverride registry value goes to 1084h (both decompiled; NT4's nv3_mini does the same). Before, the
   block read 0 on the RIVA 128. */
static void
test_card_pbus_registers(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    wr(r, 0x1084, 0x18);
    wr(r, 0x10fc, 0x12345678);
    CHECK(rd(r, 0x1084) == 0x18 && rd(r, 0x10fc) == 0x12345678, "1084h %08x, 10FCh %08x", rd(r, 0x1084),
          rd(r, 0x10fc));
    wr(r, 0x1084, rd(r, 0x1084) & ~0x18u);
    CHECK(rd(r, 0x1084) == 0, "1084h after clearing bits 4:3: %08x", rd(r, 0x1084));
    nv3_rig_destroy(r);
}

static void
test_card_byte_writes_clear_only_their_bits(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    nv3_rig_vblank(r, 0, 0);
    wr(r, PGRAPH_INVALID_EN, 0);
    method(r, 0, 0, H_RECT);
    method(r, 0, 0x200, 0); /* invalid method: INTR bit 0 */
    CHECK(rd(r, PGRAPH_INTR) == (PGRAPH_INTR_INVALID | PGRAPH_INTR_VBLANK), "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_write(r, PGRAPH_INTR + 1, 0x01, 1);
    CHECK(rd(r, PGRAPH_INTR) == PGRAPH_INTR_INVALID, "a merged write-back would clear bit 0 too: %08x",
          rd(r, PGRAPH_INTR));
    nv3_rig_destroy(r);
}

static void
test_card_cursor_position_changes_display(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 0);
    const unsigned before = nv3_rig_display_changes(r);

    wr(r, PRAMDAC_CURSOR_POS, 0x00100020);
    CHECK(nv3_rig_display_changes(r) == before + 1, "the host redraws the cursor");
    nv3_rig_destroy(r);
}

/* RAMDAC */

/* XP's in-box RIVA 128 driver loads an identity with GENERAL_CONTROL 00100100h at 32 bpp, and sets bits 5:4 with a gamma
   ramp (00100130h; 00100030h at 15 bpp): the ramp shows then. */
static void
test_ramdac_direct_palette(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);

    lock(r, 0x57);
    nv3_rig_out(r, 0x3c8, 0);
    for (unsigned i = 0; i < 768; i++)
        nv3_rig_out(r, 0x3c9, i / 3 < 128 ? 2 * (i / 3) : 255);
    crtc_write(r, 0x28, 3);
    wr(r, 0x680600, 0x00100100);
    CHECK(nv3_rig_shown(r, 0x2040fe) == 0x2040fe, "bits 5:4 clear: %06x", nv3_rig_shown(r, 0x2040fe));
    wr(r, 0x680600, 0x00100130);
    CHECK(nv3_rig_shown(r, 0x2040fe) == 0x4080ff, "bits 5:4 set: %06x", nv3_rig_shown(r, 0x2040fe));
    nv3_rig_destroy(r);
}

static void
test_ramdac_lock(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    crtc_write(r, 0x28, 1);
    nv3_rig_display(r, &display);
    CHECK(display.depth == 0, "a locked CR28 ignores writes");
    lock(r, 0x57);
    nv3_rig_out(r, 0x3c4, 6);
    CHECK(nv3_rig_in(r, 0x3c5) == 1, "SR06 reads 1 unlocked");
    crtc_write(r, 0x28, 3);
    nv3_rig_display(r, &display);
    CHECK(display.depth == 3, "depth %u", display.depth);
    lock(r, 0x99);
    CHECK(crtc_read(r, 0x28) == 0, "a locked CR28 reads 0");
    nv3_rig_destroy(r);
}

static void
test_ramdac_start_and_offset(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x19, 0xa5); /* offset bits 10:8 = 5, start bits 20:16 = 5 */
    crtc_write(r, 0x25, 0x20); /* offset bit 11 */
    crtc_write(r, 0x2d, 0x60); /* start bits 22:21 */
    nv3_rig_display(r, &display);
    CHECK(display.start_high == 0x650000, "start %08x", display.start_high);
    CHECK(display.offset_high == 0xd00, "offset %08x", display.offset_high);
    nv3_rig_destroy(r);
}

static void
test_ramdac_extended_timing(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x2d, 0x0f);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.htotal == 256 + 5 && display.hdisp == 256, "CR2D extends htotal and hdisp");
    CHECK(display.vtotal == 1024 && display.dispend == 1024 && display.vsyncstart == 1024 && display.vblankstart == 1024,
          "CR25 extends the vertical timings");
    nv3_rig_destroy(r);
}

/* The CRTC answers at 3D4h-3D5h in colour mode and at 3B4h-3B5h in mono mode (Miscellaneous Output bit 0); the
   other pair reads FFh and ignores writes, and a data read returns the register. Creative's POST probes the inactive
   pair for another adapter, and Win98's boot logo read-modify-writes CR09, CR14 and CR17. */
static void
test_ramdac_crtc_banks(void)
{
    nv3_rig_t *r = nv3_rig_create(NV3_RIG_RIVA128, MB4, 0);

    nv3_rig_out(r, 0x3c2, 0x01);
    nv3_rig_out(r, 0x3d4, 0x09);
    nv3_rig_out(r, 0x3d5, 0x41);
    CHECK(nv3_rig_in(r, 0x3d5) == 0x41, "CR09 reads back %02x", nv3_rig_in(r, 0x3d5));
    nv3_rig_out(r, 0x3b4, 0x14);
    CHECK(nv3_rig_in(r, 0x3b4) == 0xff && nv3_rig_in(r, 0x3b5) == 0xff, "the mono pair answers in colour mode");
    CHECK(nv3_rig_in(r, 0x3d4) == 0x09, "a write to 3B4h moved the index: %02x", nv3_rig_in(r, 0x3d4));

    nv3_rig_out(r, 0x3c2, 0x00);
    CHECK(nv3_rig_in(r, 0x3d5) == 0xff, "the colour pair answers in mono mode");
    nv3_rig_out(r, 0x3d4, 0x17);
    nv3_rig_out(r, 0x3b4, 0x14);
    nv3_rig_out(r, 0x3b5, 0x40);
    CHECK(nv3_rig_in(r, 0x3b5) == 0x40, "CR14 through 3B5h: %02x", nv3_rig_in(r, 0x3b5));

    nv3_rig_out(r, 0x3c2, 0x01);
    CHECK(nv3_rig_in(r, 0x3d4) == 0x14 && nv3_rig_in(r, 0x3d5) == 0x40, "the mono pair reached the CRTC");
    nv3_rig_destroy(r);
}

/* The ELSA BIOS's write pixel (INT 10h 0Ch) in VBE mode 104h (1024x768, 4 bpp planar) sets CR1D-1E to 2 from line
   512, 64 KB into each plane: the banks count 32 KB of plane address in planar modes too. */
static void
test_ramdac_planar_banks(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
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

/* The ELSA BIOS's VBE mode 146h (1600x1200) leaves the line compare at 3FFh, as vgaHWInit does, and its picture goes
   past line 1023: a line compare of 3FFh never restarts the scanout. */
static void
test_ramdac_line_compare_off(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x07, 0x10);
    crtc_write(r, 0x09, 0x40);
    crtc_write(r, 0x18, 0xff);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.line_compare > display.vtotal, "the split at line %u of %u", display.line_compare, display.vtotal);
    crtc_write(r, 0x18, 0x7f);
    nv3_rig_display(r, &display);
    CHECK(display.line_compare == 0x380, "a VGA split still at line %u", display.line_compare);
    nv3_rig_destroy(r);
}

/* xf86-video-nv's riva_dac.c puts horizontal blank end bit 6 in CR25 bit 4 and blank start bit 8 in CR2D bit 2. The
   BIOS's VBE mode 146h blanks from character 199 to 7 in a 264-character line, 64 characters: the end compare starts
   after the first blanked character. Its 640-wide modes and the VGA modes compare six bits. */
static void
test_ramdac_horizontal_blank(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    lock(r, 0x57);
    crtc_write(r, 0x11, 0x00);
    crtc_write(r, 0x02, 0x55); /* mode 3 */
    crtc_write(r, 0x03, 0x81);
    crtc_write(r, 0x05, 0xbf);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0x55 && display.hblank_end == 0x21 && display.hblank_bits == 6,
          "VGA blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    crtc_write(r, 0x28, 0x02);
    crtc_write(r, 0x02, 0x50); /* 640x480 */
    crtc_write(r, 0x03, 0x82);
    crtc_write(r, 0x05, 0x80);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0x50 && display.hblank_end == 0x22 && display.hblank_bits == 6,
          "640 blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    crtc_write(r, 0x02, 0xc7);
    crtc_write(r, 0x03, 0x87);
    crtc_write(r, 0x05, 0x09);
    crtc_write(r, 0x25, 0x0f);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0xc7 && display.hblank_end == 0x07 && display.hblank_bits == 7,
          "blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    crtc_write(r, 0x25, 0x1f);
    crtc_write(r, 0x2d, 0x04);
    nv3_rig_display(r, &display);
    CHECK(display.hblank_start == 0x1c7 && display.hblank_end == 0x47 && display.hblank_bits == 7,
          "extended blank %x to %x on %u bits", display.hblank_start, display.hblank_end, display.hblank_bits);
    nv3_rig_destroy(r);
}

/* DDC as the ELSA BIOS's VBE 4F15h drives it: CR3F bit 5 SCL and bit 4 SDA out (bit 0 set while it runs), CR3E bit 2
   SCL and bit 3 SDA in. */
static void
ddc_drive(nv3_rig_t *r, int scl, int sda)
{
    crtc_write(r, 0x3f, (uint8_t) (0x01 | (scl ? 0x20 : 0) | (sda ? 0x10 : 0)));
}

static int
ddc_sda(nv3_rig_t *r)
{
    return (crtc_read(r, 0x3e) >> 3) & 1;
}

/* Sends a byte; returns the acknowledge bit, 0 when the device took it. */
static int
ddc_put(nv3_rig_t *r, uint8_t byte)
{
    for (int bit = 7; bit >= 0; bit--) {
        const int sda = (byte >> bit) & 1;
        ddc_drive(r, 0, sda);
        ddc_drive(r, 1, sda);
        ddc_drive(r, 0, sda);
    }
    ddc_drive(r, 0, 1);
    ddc_drive(r, 1, 1);
    const int ack = ddc_sda(r);
    ddc_drive(r, 0, 1);
    return ack;
}

static uint8_t
ddc_get(nv3_rig_t *r, int last)
{
    uint8_t byte = 0;

    for (int bit = 7; bit >= 0; bit--) {
        ddc_drive(r, 1, 1);
        byte |= (uint8_t) (ddc_sda(r) << bit);
        ddc_drive(r, 0, 1);
    }
    ddc_drive(r, 0, last);
    ddc_drive(r, 1, last);
    ddc_drive(r, 0, last);
    return byte;
}

static void
ddc_start(nv3_rig_t *r)
{
    ddc_drive(r, 1, 1);
    ddc_drive(r, 1, 0);
    ddc_drive(r, 0, 0);
}

/* A monitor answers at I2C address 50h with an EDID: VBE 4F15h, Linux vesa and XP's monitor detection read it. */
static void
test_ramdac_ddc_edid(void)
{
    static const uint8_t header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    nv3_rig_t           *r         = nv3_rig_create(0, MB4, 0);

    lock(r, 0x57);
    ddc_drive(r, 1, 1);
    ddc_start(r);
    CHECK(ddc_put(r, 0xa0) == 0, "no acknowledge at address 50h");
    CHECK(ddc_put(r, 0x00) == 0, "no acknowledge of the offset");
    ddc_start(r);
    CHECK(ddc_put(r, 0xa1) == 0, "no acknowledge of the read");
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t byte = ddc_get(r, i == 7);
        CHECK(byte == header[i], "EDID byte %u %02x", i, byte);
    }
    ddc_drive(r, 0, 0);
    ddc_drive(r, 1, 0);
    ddc_drive(r, 1, 1);
    nv3_rig_destroy(r);
}

/* xf86-video-nv locks the chip when it exits (SR06 = 99h). The ELSA BIOS's unlock (ROM 428Eh) then reads 3D0h:
   FFFFh means the chip is locked, so it unlocks through SR06; anything else, and it writes 5706h to 3D0h instead.
   The real mode access ports answer only while the chip is unlocked, so Linux vesa started after nv still reads
   the EDID through VBE 4F15h. */
static void
test_ramdac_rma_follows_lock(void)
{
    static const uint8_t header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    nv3_rig_t           *r         = nv3_rig_create(0, MB4, 0);

    lock(r, 0x57);
    crtc_write(r, 0x38, 0x01);
    lock(r, 0x99);
    const unsigned probe = nv3_rig_in(r, 0x3d0) | (unsigned) nv3_rig_in(r, 0x3d1) << 8;
    CHECK(probe == 0xffff, "3D0h reads %04x while locked", probe);
    if (probe == 0xffff) { /* the BIOS's two branches, as it takes them */
        nv3_rig_out(r, 0x3c4, 0x06);
        nv3_rig_out(r, 0x3c5, 0x57);
    } else {
        nv3_rig_out(r, 0x3d0, 0x06);
        nv3_rig_out(r, 0x3d1, 0x57);
    }
    CHECK(nv3_rig_in(r, 0x3d0) == 0x65, "the signature once unlocked: %02x", nv3_rig_in(r, 0x3d0));
    ddc_drive(r, 1, 1);
    ddc_start(r);
    CHECK(ddc_put(r, 0xa0) == 0, "no acknowledge at address 50h");
    CHECK(ddc_put(r, 0x00) == 0, "no acknowledge of the offset");
    ddc_start(r);
    CHECK(ddc_put(r, 0xa1) == 0, "no acknowledge of the read");
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t byte = ddc_get(r, i == 7);
        CHECK(byte == header[i], "EDID byte %u %02x", i, byte);
    }
    nv3_rig_destroy(r);
}

static void
test_ramdac_pixel_clock(void)
{
    nv3_rig_t        *r = nv3_rig_create(0, MB4, 0);
    nv3_rig_display_t display;

    wr(r, PRAMDAC_VPLL, 0x00023f09); /* 14.31818 MHz * 63 / 9 / 4 */
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == 25175000, "VPLL not selected: %u", display.pixel_clock);
    wr(r, PRAMDAC_PLL_SELECT, 0x10010100);
    nv3_rig_display(r, &display);
    CHECK(display.pixel_clock == 25056815, "VPLL: %u", display.pixel_clock);
    nv3_rig_destroy(r);
}

static void
test_ramdac_cursor(void)
{
    nv3_rig_t *r = nv3_rig_create(0, MB4, 0);
    uint32_t   line[16];

    lock(r, 0x57);
    crtc_write(r, 0x30, 0);
    crtc_write(r, 0x31, 0x79);                                             /* image at instance memory 7800h, enabled */
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 0, 0x801f, 2); /* row 1, column 0: opaque blue */
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 2, 0x7c00, 2); /* column 1: XOR red */
    wr(r, PRAMDAC_CURSOR_POS, (9u << 16) | 4u);

    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x0000ff, "opaque blue %08x", line[4]);
    CHECK((line[5] & 0xffffff) == 0xee1111, "XOR red %08x", line[5]);
    CHECK(line[6] == 0x11111111, "transparent %08x", line[6]);

    for (unsigned i = 0; i < 16; i++)
        line[i] = 0x11111111;
    nv3_rig_cursor_line(r, 9, line, 16);
    CHECK(line[4] == 0x11111111, "row 0 is empty: %08x", line[4]);

    /* 5-bit channels widen by repeating their top bits */
    nv3_rig_bar1_write(r, RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 0, 0x8000 | (16u << 10) | (1u << 5) | 30u, 2);
    nv3_rig_cursor_line(r, 10, line, 16);
    CHECK((line[4] & 0xffffff) == 0x8408f7, "(16, 1, 30): %06x", line[4] & 0xffffff);
    nv3_rig_destroy(r);
}

/* PFIFO */

/* CACHE1_PUT steps through every pointer once, one bit at a time, as the puller sees the entries. */
static void
gray_pointers(int zx, unsigned bits)
{
    nv3_rig_t     *r     = driven(zx, zx ? MB8 : MB4, 0, 1);
    const unsigned count = 1u << bits;
    uint8_t        seen[128];
    uint32_t       put = 0;

    memset(seen, 0, sizeof(seen));
    wr(r, PFIFO_CACHE1_PULL0, 0);
    for (unsigned i = 0; i < count; i++) {
        CHECK(!seen[put >> 2], "%u bits: pointer %x again", bits, put);
        seen[put >> 2] = 1;
        wr(r, PFIFO_CACHE1_GET, put);
        method(r, 0, 0x304, i);
        const uint32_t next   = rd(r, PFIFO_CACHE1_PUT);
        const uint32_t change = (next ^ put) >> 2;
        CHECK(change && !(change & (change - 1)), "%u bits: %x to %x changes one bit", bits, put, next);
        put = next;
    }
    CHECK(put == 0, "%u bits: the pointers come back to 0, not %x", bits, put);
    nv3_rig_destroy(r);
}

static void
test_pfifo_gray_pointers(void)
{
    gray_pointers(0, 5);
    gray_pointers(1, 7);
}

static void
test_pfifo_zx_get_phase(void)
{
    nv3_rig_t *r = driven(1, MB8, 0, 1);

    wr(r, PFIFO_CACHE1_PULL0, 0);
    wr(r, PFIFO_CACHE1_GET, 0x180);
    wr(r, PFIFO_CACHE1_PUT, 0x180);
    CHECK(rd(r, PFIFO_CACHE1_GET) == 0x180 && rd(r, PFIFO_CACHE1_PUT) == 0x180, "pointers keep their phase");
    wr(r, PGRAPH_FIFO, 0);
    wr(r, PFIFO_CACHE1_PULL0, 1);
    method(r, 0, 0, H_RECT);
    CHECK(rd(r, PFIFO_CACHE1_PUT) == 0x184, "PUT %x", rd(r, PFIFO_CACHE1_PUT));
    CHECK(rd(r, PFIFO_CACHE1_ENT_ZX + 4) == H_RECT, "entry 0 %08x", rd(r, PFIFO_CACHE1_ENT_ZX + 4));
    CHECK(rd(r, PFIFO_CACHE1_ENT_ZX + 0x104) == 0, "entry 32 %08x", rd(r, PFIFO_CACHE1_ENT_ZX + 0x104));
    wr(r, PGRAPH_FIFO, 1);
    CHECK(rd(r, PFIFO_CACHE1_GET) == 0x184, "GET %x, PFIFO INTR %08x PULL0 %08x PGRAPH INTR %08x",
          rd(r, PFIFO_CACHE1_GET), rd(r, PFIFO_INTR_0), rd(r, PFIFO_CACHE1_PULL0), rd(r, PGRAPH_INTR));
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    nv3_rig_destroy(r);
}

static void
test_pfifo_free_count_while_held(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    wr(r, PGRAPH_FIFO, 0);
    for (unsigned i = 0; i < 3; i++)
        method(r, 0, 0x304, i);
    CHECK(free_count(r) == 0x7c - 12, "free %x", free_count(r));
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 2, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

/* NVIDIA's 3.37 and XP's nv3.dll wait for idle until USER FREE reads 7Ch or more, on the RIVA 128ZX as on the RIVA 128:
   the count of an empty CACHE1 of 32. Counting the ZX's 64 entries, FREE read FCh when empty, the wait passed with 32
   methods queued, and fills still queued drew over what the CPU wrote next (Explorer's pane lost rows). */
static void
test_pfifo_zx_free_count(void)
{
    nv3_rig_t *r = driven(1, MB8, 0, 1);

    CHECK(free_count(r) == 0x7c, "empty: free %x", free_count(r));
    method(r, 0, 0, H_RECT);
    wr(r, PGRAPH_FIFO, 0);
    for (unsigned i = 0; i < 3; i++)
        method(r, 0, 0x304, i);
    CHECK(free_count(r) == 0x7c - 12, "3 queued: free %x", free_count(r));
    for (unsigned i = 3; i < 31; i++)
        method(r, 0, 0x304, i);
    CHECK(free_count(r) == 0 && (rd(r, PFIFO_CACHE1_STATUS) & 0x100), "31 queued: free %x, STATUS %08x", free_count(r),
          rd(r, PFIFO_CACHE1_STATUS));
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "drained: free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 30, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

static void
test_pfifo_unknown_handle(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PFIFO_INTR_EN_0, PFIFO_INTR_CACHE_ERROR);
    method(r, 0, 0, 0x12345678);
    CHECK(rd(r, PFIFO_INTR_0) & PFIFO_INTR_CACHE_ERROR, "a cache error");
    CHECK(rd(r, PFIFO_CACHE1_PULL0) & PFIFO_PULL0_HASH_FAIL, "PULL0 %08x", rd(r, PFIFO_CACHE1_PULL0));
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PFIFO, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    method(r, 0, 0x304, 5);
    CHECK(free_count(r) == 0x7c - 8, "the bind and the method wait in CACHE1: %x", free_count(r));

    object(r, 0x12345678, CLASS_RECT, 0x370, 0x17100003, 0);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_CACHE_ERROR);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 5, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

/* CACHE_ERROR (2080h), which no write reaches, shows the pullers that hold an error: CACHE1 in bit 4, CACHE0 in bit 0,
   which mcService loops on. Each clears when the handler writes the cache's PULL0 again, as fifoService does for
   CACHE1 and a CACHE0 resend does at its end. */
static void
test_pfifo_cache_error_clears(void)
{
    nv3_rig_t     *r       = driven(0, MB4, 0, 1);
    const uint32_t context = (CLASS_M2MF << 16) | 0x500; /* without the engine bit */

    method(r, 0, 0, 0x12345678);
    CHECK(rd(r, PFIFO_CACHE_ERROR) == 0x10, "CACHE1's error: %08x", rd(r, PFIFO_CACHE_ERROR));
    object(r, 0x12345678, CLASS_RECT, 0x370, 0x17100003, 0);
    wr(r, PFIFO_CACHE1_PULL0, 0);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_CACHE_ERROR);
    CHECK(rd(r, PFIFO_CACHE_ERROR) == 0, "cleared with CACHE1_PULL0: %08x", rd(r, PFIFO_CACHE_ERROR));
    wr(r, PFIFO_CACHE1_PULL0, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));

    wr(r, PFIFO_CACHE0_CTX, context);
    wr(r, PFIFO_CACHE0_ADDR, 0xe30c);
    wr(r, PFIFO_CACHE0_DATA, 0x6414);
    wr(r, PFIFO_CACHE0_PUT, 4);
    wr(r, PFIFO_CACHE0_PULL0, 1);
    CHECK(rd(r, PFIFO_CACHE_ERROR) == 0x01, "CACHE0's error: %08x", rd(r, PFIFO_CACHE_ERROR));
    wr(r, PFIFO_CACHE0_PULL0, 0);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_CACHE_ERROR);
    CHECK(rd(r, PFIFO_CACHE_ERROR) == 0, "cleared with CACHE0_PULL0: %08x", rd(r, PFIFO_CACHE_ERROR));
    nv3_rig_destroy(r);
}

static void
test_pfifo_partial_write_runs_out(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    nv3_rig_write(r, USER_BASE + 0x304, 0x12, 1);
    CHECK(rd(r, PFIFO_INTR_0) & PFIFO_INTR_RUNOUT, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_RUNOUT_PUT) == 8, "RUNOUT_PUT %x", rd(r, PFIFO_RUNOUT_PUT));
    const uint32_t entry = ramin_read(r, 0x2000);
    CHECK((entry & 0x7fffff) == 0x304, "RAMRO address %08x", entry);
    CHECK(((entry >> 24) & 0xf) == 0xe, "inverted byte enables of a byte write to lane 0: %08x", entry);
    CHECK(free_count(r) == 0, "the cache stays closed while RAMRO holds entries");
    wr(r, PFIFO_RUNOUT_GET, 8);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    nv3_rig_destroy(r);
}

static void
test_pfifo_channel_switch_saves_ramfc(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 2, 0, H_RECT);
    /* channel 1 has nothing bound, so its method is a software method */
    wr(r, USER_BASE + 0x10000 + 2 * 0x2000 + 0x304, 1);
    CHECK((rd(r, PFIFO_DEVICE) & 0x7f) == 1, "channel %x", rd(r, PFIFO_DEVICE));
    CHECK(ramin_read(r, 0x2200 + 2 * 4) == (CTX_ENGINE | CLASS_RECT << 16 | 0x350), "RAMFC %08x",
          ramin_read(r, 0x2200 + 2 * 4));
    CHECK(rd(r, PFIFO_CACHE1_PULL0) & PFIFO_PULL0_SOFTWARE, "PULL0 %08x", rd(r, PFIFO_CACHE1_PULL0));
    nv3_rig_destroy(r);
}

/* The pusher fetches a pushbuffer from the host bus: PCI (target 2), or AGP (3), where the bridge's GART translates
   the page table's aperture addresses. NVIDIA 3.37 puts Direct3D's pushbuffer in AGP memory on an AGP board. */
static void
dma_pusher_run(unsigned target)
{
    static const uint32_t words[] = { (1u << 18) | 0x4304, 0x5a, (2u << 18) | 0x4400, (2u << 16) | 3,
                                      (1u << 16) | 2 };
    nv3_rig_t            *r       = driven(1, MB8, 0, 1);
    uint8_t              *system  = nv3_rig_system(r);
    uint32_t              reads[NV3_RIG_BUS_READS][2];

    method(r, 2, 0, H_RECT);
    wr(r, PFIFO_CACHE1_PUSH0, 0);
    wr(r, PFIFO_INTR_EN_0, PFIFO_INTR_DMA_PUSHER | PFIFO_INTR_DMA_PTE);
    wr(r, PMC_INTR_EN_0, 1);
    for (unsigned i = 0; i < 5; i++)
        for (unsigned b = 0; b < 4; b++)
            system[0x4180 + 4 * i + b] = (uint8_t) (words[i] >> (8 * b));
    ramin_write(r, 0x9888, 0x4001);
    wr(r, PFIFO_CACHE1_PT_INST, 0x9888);
    wr(r, PFIFO_CACHE1_TLB_TAG, 0xffffffff);
    wr(r, PFIFO_CACHE1_TLB_PTE, 1);
    wr(r, PFIFO_CACHE1_DMA_TGT, target);
    wr(r, PFIFO_CACHE1_DMA_ST, 0);
    wr(r, PFIFO_CACHE1_DMA_GET, 0x180);
    wr(r, PFIFO_CACHE1_DMA_COUNT, sizeof(words));
    wr(r, PFIFO_CACHE1_DMA_CTRL, 1);
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x180, "DMA_GET %x before the bus carried the words",
          rd(r, PFIFO_CACHE1_DMA_GET));
    nv3_rig_run_to(r, nv3_rig_now(r) + (3 + sizeof(words) / 4) * 30); /* one PCI transaction */
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x194, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 0, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));
    CHECK(!(rd(r, PFIFO_CACHE1_DMA_CTRL) & 1), "the pusher stops");
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PUSHER, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(nv3_rig_irq(r), "INTA");
    const unsigned count = nv3_rig_bus_reads(r, reads, NV3_RIG_BUS_READS);
    CHECK(count == 5, "%u reads of system memory", count);
    for (unsigned i = 0; i < count && i < 5; i++)
        CHECK(reads[i][0] == 0x4180 + 4 * i && reads[i][1] == 4, "read %u: %x, %u bytes", i, reads[i][0],
              reads[i][1]);
    CHECK(px8(r, 3, 2) == 0x5a && px8(r, 4, 2) == 0x5a && px8(r, 5, 2) == 0, "the rectangle the packets fill");
    nv3_rig_destroy(r);
}

static void
test_pfifo_dma_pusher(void)
{
    dma_pusher_run(2);
}

/* The pusher takes the words it was started on once the bus has carried them, at the board's bus and what
   AGP_COMMAND enables: on the CT6730, AGP transactions queue their requests and wait 3 AGP clocks, then move 4 bytes
   a clock times the rate; PCI transactions, and an AGP target's with AGP off, move 32 bytes each in 3 clocks plus
   one a dword, at the AGP clock, or at the PCI clock on the PCI RIVA 128 (the rig's clocks are 15 and 30 ns). 252
   bytes: 30 colours and a rectangle. Before, the pusher took them as it was started. */
static void
test_pfifo_dma_pusher_bus_time(void)
{
    static const struct {
        const char     *name;
        nv3_rig_board_t board;
        uint32_t        target, agp_command;
        uint64_t        ns;
    } cases[] = {
        { "AGP 2x",     NV3_RIG_CT6730,  3, 0x00000102, (3 + (252 + 7) / 8) * 15 },
        { "AGP 1x",     NV3_RIG_CT6730,  3, 0x00000101, (3 + 252 / 4) * 15       },
        { "AGP off",    NV3_RIG_CT6730,  3, 0x00000002, (8 * 3 + 252 / 4) * 15   },
        { "PCI target", NV3_RIG_CT6730,  2, 0x00000102, (8 * 3 + 252 / 4) * 15   },
        { "PCI board",  NV3_RIG_RIVA128, 2, 0,          (8 * 3 + 252 / 4) * 30   },
    };
    uint32_t words[63];

    for (unsigned i = 0; i < 60; i += 2) {
        words[i]     = (1u << 18) | 0x4304;
        words[i + 1] = 0x5a;
    }
    words[60] = (2u << 18) | 0x4400;
    words[61] = (2u << 16) | 3;
    words[62] = (1u << 16) | 2;
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        nv3_rig_t *r      = driven(cases[c].board, MB4, 0, 1);
        uint8_t   *system = nv3_rig_system(r);

        nv3_rig_config_write(r, 0x4c, cases[c].agp_command, 4);
        method(r, 2, 0, H_RECT);
        wr(r, PFIFO_CACHE1_PUSH0, 0);
        for (unsigned i = 0; i < sizeof(words); i++)
            system[0x4000 + i] = (uint8_t) (words[i / 4] >> (8 * (i % 4)));
        ramin_write(r, 0x9888, 0x4001);
        wr(r, PFIFO_CACHE1_PT_INST, 0x9888);
        wr(r, PFIFO_CACHE1_TLB_TAG, 0xffffffff);
        wr(r, PFIFO_CACHE1_TLB_PTE, 1);
        wr(r, PFIFO_CACHE1_DMA_TGT, cases[c].target);
        wr(r, PFIFO_CACHE1_DMA_ST, 0);
        wr(r, PFIFO_CACHE1_DMA_GET, 0);
        wr(r, PFIFO_CACHE1_DMA_COUNT, sizeof(words));
        const uint64_t start = nv3_rig_now(r);
        wr(r, PFIFO_CACHE1_DMA_CTRL, 1);
        nv3_rig_run_to(r, start + cases[c].ns - 1);
        CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0, "%s: DMA_GET %x %llu ns after the start", cases[c].name,
              rd(r, PFIFO_CACHE1_DMA_GET), (unsigned long long) cases[c].ns - 1);
        nv3_rig_run_to(r, start + cases[c].ns);
        CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == sizeof(words), "%s: DMA_GET %x %llu ns after the start",
              cases[c].name, rd(r, PFIFO_CACHE1_DMA_GET), (unsigned long long) cases[c].ns);
        CHECK(px8(r, 3, 2) == 0x5a, "%s: the rectangle the packets fill", cases[c].name);
        nv3_rig_destroy(r);
    }
}

static void
test_pfifo_dma_pusher_agp(void)
{
    dma_pusher_run(3);
}

static void
test_pfifo_dma_page_fault(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PFIFO_CACHE1_PT_INST, 0x9888);
    wr(r, PFIFO_CACHE1_TLB_TAG, 0xffffffff);
    wr(r, PFIFO_CACHE1_DMA_TGT, 2);
    wr(r, PFIFO_CACHE1_DMA_GET, 0x180);
    wr(r, PFIFO_CACHE1_DMA_COUNT, 4);
    wr(r, PFIFO_CACHE1_DMA_CTRL, 1);
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PTE, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x180, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 4, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));

    ramin_write(r, 0x9888, 0x4001);
    wr(r, PFIFO_INTR_0, PFIFO_INTR_DMA_PTE);
    nv3_rig_run_to(r, nv3_rig_now(r) + (3 + 1) * 30); /* the word's PCI transaction */
    CHECK(rd(r, PFIFO_INTR_0) == PFIFO_INTR_DMA_PUSHER, "PFIFO_INTR_0 %08x", rd(r, PFIFO_INTR_0));
    CHECK(rd(r, PFIFO_CACHE1_DMA_GET) == 0x184, "DMA_GET %x", rd(r, PFIFO_CACHE1_DMA_GET));
    CHECK(rd(r, PFIFO_CACHE1_DMA_COUNT) == 0, "DMA_COUNT %x", rd(r, PFIFO_CACHE1_DMA_COUNT));
    nv3_rig_destroy(r);
}

static void
test_pfifo_page_table_instance(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 0);
    const uint32_t before = rd(r, PFIFO_CACHE1_STATUS);

    wr(r, PFIFO_CACHE1_PT_INST, 1);
    CHECK(rd(r, PFIFO_CACHE1_STATUS) == before, "CACHE1_STATUS %08x", rd(r, PFIFO_CACHE1_STATUS));
    CHECK(rd(r, PFIFO_CACHE1_PT_INST) == 1, "PT_INST %08x", rd(r, PFIFO_CACHE1_PT_INST));
    nv3_rig_destroy(r);
}

static void
test_pfifo_cache0_recovery(void)
{
    nv3_rig_t     *r       = driven(0, MB4, 0, 1);
    const uint32_t context = CTX_ENGINE | (CLASS_M2MF << 16) | 0x500;

    ramin_write(r, 0x5000, 0);
    wr(r, PFIFO_CACHE1_CTX + 7 * 0x10, context);
    wr(r, PFIFO_CACHE0_CTX, context);
    wr(r, PFIFO_CACHE0_ADDR, 0xe30c);
    wr(r, PFIFO_CACHE0_DATA, 0x6414);
    wr(r, PFIFO_CACHE0_PUT, 4);
    wr(r, PFIFO_CACHE0_PULL0, 1);
    CHECK((rd(r, PGRAPH_VALID) & 0xff) == 1, "VALID %08x", rd(r, PGRAPH_VALID));
    method(r, 7, 0x310, 0x14);
    CHECK((rd(r, PGRAPH_VALID) & 0xff) == 3, "VALID %08x", rd(r, PGRAPH_VALID));
    nv3_rig_destroy(r);
}

/* PGRAPH */

/* Each raster operation's truth table on Y8: destination AAh, source CCh and pattern F0h give the operation. */
static void
test_pgraph_rop_truth_tables(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    object(r, 0x80000040, CLASS_RECT, 0x354, 0x16100003, 0); /* operation 16h: the ROP as it is */
    wr(r, PGRAPH_PATT_MONO_RGB0, 0xf0 << 2);
    wr(r, PGRAPH_PATT_MONO_RGB1, 0xf0 << 2);
    wr(r, PGRAPH_PATT_MONO_A0, 0xff);
    wr(r, PGRAPH_PATT_MONO_A1, 0xff);
    wr(r, PGRAPH_PATT_MONO_BMP0, 0xffffffff);
    wr(r, PGRAPH_PATT_MONO_BMP1, 0xffffffff);
    memset(vram(r), 0xaa, 256);
    method(r, 1, 0, H_ROP);
    method(r, 0, 0, 0x80000040);
    for (unsigned rop = 0; rop < 256; rop++) {
        method(r, 1, 0x300, rop);
        method(r, 0, 0x304, 0xcc); /* a subchannel switch clears the colour's VALID bit */
        rect(r, 0, (int) rop, 0, 1, 1);
    }
    for (unsigned rop = 0; rop < 256; rop++)
        CHECK(px8(r, rop, 0) == rop, "ROP %02x gives %02x", rop, px8(r, rop, 0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_rect_fill(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    method(r, 0, 0x304, 0x5a);
    rect(r, 0, 2, 1, 3, 2);
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 7; x++)
            CHECK(px8(r, x, y) == ((x >= 2 && x < 5 && y >= 1 && y < 3) ? 0x5a : 0), "pixel %u,%u", x, y);
    nv3_rig_destroy(r);
}

static void
test_pgraph_user_clip(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    object(r, 0x80000030, CLASS_RECT, 0x354, 0x17108003, 0); /* bit 15: user clip */
    method(r, 1, 0, H_CLIP);
    method(r, 1, 0x300, 0);
    method(r, 1, 0x304, 10u << 16 | 4u);
    method(r, 0, 0, 0x80000030);
    method(r, 0, 0x304, 0x77);
    rect(r, 0, 0, 0, 8, 1);
    CHECK(px8(r, 3, 0) == 0x77 && px8(r, 4, 0) == 0, "the clip ends at x 4");
    nv3_rig_destroy(r);
}

static void
test_pgraph_lin_leaves_last_pixel(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_LIN);
    method(r, 0, 0x304, 0x33);
    method(r, 0, 0x400, 0u << 16 | 1u);
    method(r, 0, 0x404, 0u << 16 | 5u);
    for (unsigned x = 0; x < 7; x++)
        CHECK(px8(r, x, 0) == ((x >= 1 && x < 5) ? 0x33 : 0), "pixel %u", x);
    nv3_rig_destroy(r);
}

/* A polyline's points go on from a LINE or LINE32 pair: NVIDIA's 3.37 draws GDI's polylines that way on LIN (0400h,
   0404h, then 0500h, or 0600h and 0604h with a colour each). Taken as a new start, the point after the pair lost its
   segment. */
static void
test_pgraph_polyline_after_line(void)
{
    static const uint32_t classes[] = { CLASS_LIN, CLASS_LINE };

    for (unsigned i = 0; i < 4; i++) {
        nv3_rig_t *r   = driven(0, MB4, 0, 1);
        const int  lin = classes[i / 2] == CLASS_LIN;

        object(r, 0x80000050, classes[i / 2], 0x354, 0x17100003, 0);
        method(r, 0, 0, 0x80000050);
        method(r, 0, 0x304, 0x33);
        if (i & 1) { /* LINE32 */
            method(r, 0, 0x480, 1);
            method(r, 0, 0x484, 0);
            method(r, 0, 0x488, 5);
            method(r, 0, 0x48c, 0);
        } else {
            method(r, 0, 0x400, 0u << 16 | 1u);
            method(r, 0, 0x404, 0u << 16 | 5u);
        }
        method(r, 0, 0x500, 4u << 16 | 5u);
        method(r, 0, 0x504, 4u << 16 | 9u);
        for (unsigned x = 1; x < 5; x++)
            CHECK(px8(r, x, 0) == 0x33, "case %u: 1,0 to 5,0 at %u: %02x", i, x, px8(r, x, 0));
        for (unsigned y = 0; y < 4; y++)
            CHECK(px8(r, 5, y) == 0x33, "case %u: 5,0 to 5,4 at %u: %02x", i, y, px8(r, 5, y));
        for (unsigned x = 5; x < 9; x++)
            CHECK(px8(r, x, 4) == 0x33, "case %u: 5,4 to 9,4 at %u: %02x", i, x, px8(r, x, 4));
        CHECK(px8(r, 9, 4) == (lin ? 0 : 0x33), "case %u: the last pixel %02x", i, px8(r, 9, 4));
        nv3_rig_destroy(r);
    }
}

static void
test_pgraph_blit(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    for (unsigned i = 0; i < 4; i++)
        vram(r)[i] = (uint8_t) (0x10 + i);
    method(r, 0, 0, H_BLIT);
    method(r, 0, 0x300, 0);
    method(r, 0, 0x304, 2u << 16 | 1u);
    method(r, 0, 0x308, 1u << 16 | 4u);
    for (unsigned i = 0; i < 4; i++)
        CHECK(px8(r, 1 + i, 2) == 0x10 + i, "pixel %u", i);
    nv3_rig_destroy(r);
}

static void
test_pgraph_rgb555_overlapping_copy(void)
{
    for (unsigned high = 0; high < 2; high++) {
        const uint32_t high_bit = high ? 0x8000 : 0;
        nv3_rig_t     *r        = driven(0, MB4, 0, 2);

        object(r, H_BLIT, CLASS_BLIT, 0x345, 0x17100000 | ((high_bit >> 15) << 9), 0);
        for (uint32_t y = 0; y < 3; y++)
            for (uint32_t x = 0; x < 4; x++)
                vram16_write(r, y * PITCH + 2 * x, (uint16_t) ((0x8000 ^ high_bit) | (y * 16 + x)));
        method(r, 0, 0, H_BLIT);
        method(r, 0, 0x300, 0);
        method(r, 0, 0x304, 1u << 16 | 1u);
        method(r, 0, 0x308, 3u << 16 | 4u);
        for (uint32_t y = 0; y < 3; y++)
            for (uint32_t x = 0; x < 4; x++)
                CHECK(px16(r, x + 1, y + 1) == (high_bit | (y * 16 + x)), "high bit %x, pixel %u,%u: %04x", high_bit,
                      x, y, px16(r, x + 1, y + 1));
        nv3_rig_destroy(r);
    }
}

static void
test_pgraph_invalid_method_traps(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    method(r, 0, 0, H_RECT);
    method(r, 0, 0x200, 0xabcd);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_INVALID, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_INVALID) & PGRAPH_INVALID_METHOD, "INVALID %08x", rd(r, PGRAPH_INVALID));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == 0x00070200, "TRAPPED_ADDR %08x", rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == 0xabcd, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(!(rd(r, PGRAPH_FIFO) & 1), "the FIFO is held");

    method(r, 0, 0x304, 9);
    CHECK(free_count(r) == 0x78, "the puller waits for the resource manager: %x", free_count(r));
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_INVALID, 0xffffffff);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_MISC32_0) == 9, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_notify(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);
    uint64_t   stamp;

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 0x20);
    nv3_rig_run_to(r, 5000000);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x304, 0x11);
    memcpy(&stamp, vram(r) + 0x200000, 8);
    CHECK(stamp == timer_value(r), "notifier time %llx", (unsigned long long) stamp);
    for (unsigned i = 8; i < 16; i++)
        CHECK(vram(r)[0x200000 + i] == 0, "status 0: done, byte %u", i);
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "a notify without an interrupt");

    method(r, 0, 0x104, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "a notify with an interrupt");
    nv3_rig_destroy(r);
}

/* The notify interrupt leaves its style in NOTIFY bits 23:20: grService (NT4 nv3_mini, 9x nv3rm.vxd) reads them on
   INTR bit 28 to pick the client's event, after the pending bit went. */
static void
test_pgraph_notify_keeps_style(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK((rd(r, PGRAPH_NOTIFY) & 0x00f10000) == 0x00100000, "style 1, no longer pending: NOTIFY %08x",
          rd(r, PGRAPH_NOTIFY));
    nv3_rig_destroy(r);
}

/* A trapped method takes the pending notify with it. grService reads NOTIFY bit 16 while it handles the trap, marks
   the object and delivers the notification with the software method; it never writes NOTIFY back. The method after
   the trap completes without one. grForceContext writes NOTIFY pending again before it resends a method, and that
   method notifies. */
static void
test_pgraph_trap_spends_notify(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 0x10);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x300, 1); /* the colour format, which the resource manager takes */
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_INVALID, "the method traps: INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_NOTIFY) & 0x10000, "the handler sees the notify pending: NOTIFY %08x", rd(r, PGRAPH_NOTIFY));
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_INVALID, 0xffffffff);
    wr(r, PGRAPH_FIFO, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(vram(r)[0x20000f] == 0xff, "no notifier after the trap");
    CHECK(!(rd(r, PGRAPH_NOTIFY) & 0x10000), "nothing pending: NOTIFY %08x", rd(r, PGRAPH_NOTIFY));

    method(r, 0, 0x104, 0);
    method(r, 0, 0x300, 1);
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_INVALID, 0xffffffff);
    wr(r, PGRAPH_NOTIFY, 0x10000 | 0x380);
    wr(r, PGRAPH_FIFO, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(vram(r)[0x20000f] == 0, "the notify armed again is written");
    nv3_rig_destroy(r);
}

/* A draw the draw check refuses keeps the pending notify for grService: on INTR bit 16 it reads NOTIFY bit 16, marks
   the object and notifies the client itself with 06010113h (NT4 nv3_mini, 9x nv3rm.vxd). PGRAPH writes no record of
   its own, and the method after the refused one completes without one, as after a trap. */
static void
test_pgraph_draw_check_keeps_notify(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 0x10);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x400, 0x00020002);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x404, 0x00040004); /* no colour since the bind: VALID bit 16 is clear */
    CHECK(rd(r, PGRAPH_INTR) & (1u << 16), "the draw check refuses: INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_NOTIFY) & 0x10000, "grService sees the notify pending: NOTIFY %08x", rd(r, PGRAPH_NOTIFY));
    CHECK(vram(r)[0x20000f] == 0xff, "PGRAPH wrote no notifier");
    wr(r, PGRAPH_INTR, 0xffffffff);
    wr(r, PGRAPH_VALID, 0x33);
    wr(r, PGRAPH_FIFO, 1);
    method(r, 0, 0x304, 0x12);
    CHECK(vram(r)[0x20000f] == 0xff, "no notifier after the refused draw");
    CHECK(!(rd(r, PGRAPH_NOTIFY) & 0x10000), "nothing pending: NOTIFY %08x", rd(r, PGRAPH_NOTIFY));
    nv3_rig_destroy(r);
}

/* A 100 x 100 fill, a pixel a core clock: the RIVA 128's core runs from MPLL, 17E09h at reset (100.227 MHz, as ELSA's
   BIOS programs 1C40Eh). */
#define FILL_NS 99774u

static void
test_pgraph_timed_fill_holds_fifo(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(vram(r) + 0x200000, 0xff, 16);
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x304, 0x5a);
    method(r, 0, 0x400, 0);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x404, (100u << 16) | 100u);
    CHECK(nv3_rig_wakeup(r) == FILL_NS, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(rd(r, PGRAPH_STATUS) == 0x101, "STATUS %08x", rd(r, PGRAPH_STATUS));

    const uint32_t free = free_count(r);
    method(r, 0, 0x304, 0x5b);
    CHECK(free_count(r) == free - 4, "the method waits: free %x", free_count(r));
    nv3_rig_run_to(r, FILL_NS - 1);
    CHECK(nv3_rig_wakeup(r) == 1, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(vram(r)[0x20000f] == 0xff, "the notifier waits for the fill");
    CHECK(rd(r, PGRAPH_MISC32_0) == 0x5a, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));

    nv3_rig_run_to(r, FILL_NS);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(vram(r)[0x20000f] == 0, "the notifier is written");
    CHECK(rd(r, PGRAPH_MISC32_0) == 0x5b, "MISC32_0 %08x", rd(r, PGRAPH_MISC32_0));
    CHECK(free_count(r) == free, "free %x", free_count(r));
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_destroy(r);
}

/* The time a 100 x 100 fill keeps PGRAPH busy on `board` with MPLL programmed to `mpll`, in ns. */
static uint64_t
fill_ns(nv3_rig_board_t board, uint32_t size, uint32_t mpll)
{
    nv3_rig_t *r = driven(board, size, 1, 1);

    wr(r, 0x680504, mpll);
    method(r, 0, 0, H_RECT);
    method(r, 0, 0x304, 0x5a);
    rect(r, 0, 0, 0, 100, 100);
    const uint64_t ns = nv3_rig_wakeup(r);
    nv3_rig_destroy(r);
    return ns;
}

/* The RIVA 128 draws a pixel a core clock, and its core runs from MPLL, the only core PLL its BIOSes program: ELSA's
   writes 1C40Eh (100.2 MHz), Creative's CT6730 1920Bh (95.0 MHz). The CT6730 takes 100.2/95 of the ELSA board's time
   for the same fill. Before, both drew at a fixed 100 MHz, and 3DMark2000's fill rate on the CT6730 came out above
   its clock. */
static void
test_pgraph_core_clock(void)
{
    const uint64_t elsa   = fill_ns(NV3_RIG_RIVA128, MB4, 0x0001c40e);
    const uint64_t ct6730 = fill_ns(NV3_RIG_CT6730, MB8, 0x0001920b);
    const double   ratio  = (double) ct6730 / (double) elsa;
    CHECK(ratio > 1.050 && ratio < 1.060, "CT6730 %llu ns against ELSA %llu ns: %.4f, not 100.2/95",
          (unsigned long long) ct6730, (unsigned long long) elsa, ratio);
}

static void
test_pgraph_alarm_during_work(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    wr(r, PMC_INTR_EN_0, 1);
    wr(r, PTIMER_INTR_EN, 1);
    wr(r, PTIMER_ALARM, 32000);
    const uint64_t alarm = nv3_rig_wakeup(r);
    method(r, 0, 0, H_RECT);
    method(r, 0, 0x304, 0x5a);
    rect(r, 0, 0, 0, 100, 100);

    CHECK(alarm < FILL_NS, "alarm %llu", (unsigned long long) alarm);
    CHECK(nv3_rig_wakeup(r) == alarm, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, alarm);
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(rd(r, PGRAPH_STATUS) == PGRAPH_STATUS_BUSY, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == FILL_NS - alarm, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, FILL_NS);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PTIMER, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_reset_cancels_work(void)
{
    nv3_rig_t *r = driven(0, MB4, 1, 1);

    dma_object(r, 0x380, 0x200000, 4096);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    vram(r)[0x20000f] = 0xff;
    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x304, 0x5a);
    method(r, 0, 0x400, 0);
    method(r, 0, 0x104, 1);
    method(r, 0, 0x404, (100u << 16) | 100u);
    CHECK(nv3_rig_wakeup(r), "the fill takes time");
    wr(r, PMC_ENABLE, 0xffffffff & ~PMC_ENABLE_PGRAPH);
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_run_to(r, 100000);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(vram(r)[0x20000f] == 0xff, "no notifier");
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "no notify interrupt");
    nv3_rig_destroy(r);
}

static void
test_pgraph_notifier_pages(void)
{
    nv3_rig_t *r      = driven(0, MB4, 0, 1);
    uint8_t   *system = nv3_rig_system(r);

    ramin_write(r, 0x3800, 0x02010ff8);
    ramin_write(r, 0x3804, 11);
    ramin_write(r, 0x3808, 0x4003);
    ramin_write(r, 0x380c, 0x6003);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(system + 0x4ff8, 0xff, 16);
    memset(system + 0x6000, 0xff, 8);
    nv3_rig_run_to(r, 5000000);

    method(r, 0, 0, 0x80000031);
    method(r, 0, 0x104, 0);
    method(r, 0, 0x304, 0x11);

    const uint64_t stamp = timer_value(r);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(system[0x4ff8 + i] == (uint8_t) (stamp >> (8 * i)), "time byte %u", i);
        CHECK(system[0x5000 + i] == 0xff, "untranslated byte %u", i);
        CHECK(system[0x6000 + i] == (i < 4 ? 0 : 0xff), "second page byte %u: %02x", i, system[0x6000 + i]);
    }
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_readback(void)
{
    nv3_rig_t     *r      = nv3_rig_create(0, MB4, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    wr(r, PRAMDAC_MPLL, 0x0101); /* 14.318 MHz, one 16-byte transfer in 70 ns */
    driver_init(r, 1);
    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
    ramin_write(r, (0x500u << 4) + 8, 0x10475);
    ramin_write(r, 0x4720, 0x02010020);
    ramin_write(r, 0x4724, 0x7fdf);
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x4003);
    vram(r)[0x6414] = 0x5a;
    vram(r)[0x6415] = 0xa5;
    system[0x400f]  = 0xff;
    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x6414);
    method(r, 7, 0x310, 0x14);
    method(r, 7, 0x314, 0x500);
    method(r, 7, 0x318, 0);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 1);
    method(r, 7, 0x324, 0x101);
    method(r, 7, 0x328, 0);
    CHECK(system[0x4034] == 0x5a && system[0x4035] == 0xa5, "the bytes reach system memory");
    CHECK(rd(r, PGRAPH_STATUS) == (PGRAPH_STATUS_BUSY | PGRAPH_STATUS_M2MF | PGRAPH_STATUS_DMA | PGRAPH_STATUS_NOTIFY),
          "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == 70, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    CHECK(system[0x400f] == 0xff, "the buffer notifier waits");
    nv3_rig_run_to(r, 69);
    CHECK(system[0x400f] == 0xff, "the buffer notifier waits");
    nv3_rig_run_to(r, 70);
    CHECK(system[0x400f] == 0, "the buffer notifier is written");
    CHECK(rd(r, PGRAPH_DMA_INTR) == 0, "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));

    /* Write then awaken: grDmaService (PMC bit 13) takes DMA_INTR bit 16 with the method in TRAPPED_*, writes the
       record again for 328h and signals the event, acks the bit and writes 401200h = 1, which lets PGRAPH go on. */
    nv3_rig_scanout_bandwidth(r, 16000000);
    system[0x400f] = 0xff;
    wr(r, PGRAPH_DMA_INTR_EN, 0x11111);
    method(r, 7, 0x328, 1);
    CHECK(nv3_rig_wakeup(r) == 76, "scanout takes memory cycles: wakeup %llu",
          (unsigned long long) nv3_rig_wakeup(r));
    CHECK(!rd(r, PGRAPH_DMA_INTR), "no interrupt yet: DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_run_to(r, nv3_rig_now(r) + 76);
    CHECK(system[0x400f] == 0, "the buffer notifier is written");
    CHECK(rd(r, PGRAPH_DMA_INTR) == PGRAPH_DMA_INTR_NOTIFY, "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    CHECK(rd(r, PMC_INTR_0) & PMC_INTR_PGRAPH_DMA, "PMC_INTR_0 %08x", rd(r, PMC_INTR_0));
    CHECK(!(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY), "not PGRAPH's notify: INTR %08x", rd(r, PGRAPH_INTR));
    CHECK((rd(r, PGRAPH_TRAPPED_ADDR) & 0x1ffc) == 0x328, "TRAPPED_ADDR %08x", rd(r, PGRAPH_TRAPPED_ADDR));
    method(r, 7, 0x320, 1);
    CHECK(free_count(r) == 0x78, "PGRAPH waits for 401200h: free %x", free_count(r));
    wr(r, PGRAPH_DMA_INTR, PGRAPH_DMA_INTR_NOTIFY);
    wr(r, PGRAPH_DMA_CONTINUE, 1);
    CHECK(free_count(r) == 0x7c, "then goes on: free %x", free_count(r));
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_upload(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x476u << 16) | 0x472);
    ramin_write(r, 0x5008, 0x475); /* upload from main DMA to linear VRAM */
    ramin_write(r, 0x4720, 0x02010000);
    ramin_write(r, 0x4724, 0x10a); /* inclusive: second byte on the second line */
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x5003);
    ramin_write(r, 0x4760, 0x02010000);
    ramin_write(r, 0x4764, 0x1f);
    ramin_write(r, 0x4768, 0x6003);
    system[0x4100] = 0x11;
    system[0x4102] = 0x22;
    system[0x4108] = 0x33;
    system[0x410a] = 0x44;
    system[0x500f] = system[0x501f] = system[0x600f] = 0xff;

    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x100);
    method(r, 7, 0x310, 0x200);
    method(r, 7, 0x314, 8);
    method(r, 7, 0x318, 16);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 2);
    method(r, 7, 0x324, 0x402);
    const uint64_t start = nv3_rig_now(r);
    method(r, 7, 0x328, 0);

    const uint8_t *v = vram(r);
    CHECK(v[0x200] == 0x11 && v[0x204] == 0x22 && v[0x210] == 0x33 && v[0x214] == 0x44 && v[0x201] == 0,
          "each pitch and increment");
    CHECK(system[0x500f] == 0, "the buffer context's notifier");
    /* The 4 bytes read, then the 16-byte notifier, take the PCI bus one after the other: 4 and 7 PCI clocks. */
    CHECK(nv3_rig_bus_free(r) == start + (4 + 7) * 30, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    CHECK(system[0x501f] == 0xff && system[0x600f] == 0xff, "no other notifier");
    CHECK(rd(r, PGRAPH_DMA_INTR) == 0, "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

/* SIFM reads its texels from system memory, which takes the bus: the 16×2 window's 32 bytes as one PCI transfer, 11
   PCI clocks on the RIVA 128. Before, it took no bus time. */
static void
test_pgraph_sifm_bus_time(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1030;

    object(r, handle, CLASS_SIFM, 0x500, 0x17100003, 0x472);
    ramin_write(r, 0x4720, 0x02010000); /* PCI, through a page table */
    ramin_write(r, 0x4724, 0xfff);
    ramin_write(r, 0x4728, 0x4003);
    for (unsigned i = 0; i < 32; i++)
        system[0x4000 + i] = (uint8_t) (0x40 + i);
    method(r, 7, 0, handle);
    method(r, 7, 0x308, 0);
    method(r, 7, 0x30c, 256u << 16 | 256u);
    method(r, 7, 0x310, 3u << 16 | 4u);
    method(r, 7, 0x314, 2u << 16 | 16u);
    method(r, 7, 0x318, 0x100000);
    method(r, 7, 0x31c, 0x100000);
    method(r, 7, 0x400, 2u << 16 | 16u);
    method(r, 7, 0x404, 16);
    method(r, 7, 0x408, 0);
    const uint64_t start = nv3_rig_now(r);
    method(r, 7, 0x40c, 0);
    CHECK(px8(r, 4, 3) == 0x40 && px8(r, 19, 4) == 0x5f, "pixels %02x %02x", px8(r, 4, 3), px8(r, 19, 4));
    CHECK(nv3_rig_bus_free(r) == start + (3 + 32 / 4) * 30, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* The registers of the resource manager's channel switch (grUnloadCurrentChannelContext saves them,
   grLoadChannelContext restores them) that the classes keep their parameters and the image stream in: the
   vertices, the XY and clip state with MISC32 and MISC24, the outer clip, the colour registers, and the DMA offsets
   and pitch. */
static const uint32_t rm_context[][2] = {
    { 0x400400, 0x400550 },
    { 0x400560, 0x400574 },
    { 0x400600, 0x400660 },
    { 0x401800, 0x401834 }
};

#define RM_CONTEXT_WORDS 128

static void
rm_context_switch(nv3_rig_t *r, uint32_t *saved, int load)
{
    unsigned n = 0;

    for (unsigned i = 0; i < sizeof(rm_context) / sizeof(rm_context[0]); i++)
        for (uint32_t offset = rm_context[i][0]; offset < rm_context[i][1]; offset += 4, n++) {
            if (load)
                wr(r, offset, saved[n]);
            else
                saved[n] = rd(r, offset);
        }
}

/* A channel's SIFM parameters survive another channel's SIFM across the resource manager's channel switches
   (37-sifm-two-channels): they are PGRAPH registers. */
static void
test_pgraph_sifm_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1030;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_SIFM, 0x500, 0x17100003, 0x472);
    ramin_write(r, 0x4720, 0x02010000);
    ramin_write(r, 0x4724, 0xfff);
    ramin_write(r, 0x4728, 0x4003);
    for (unsigned i = 0; i < 64; i++)
        system[0x4000 + i] = (uint8_t) (0x40 + i);
    method(r, 7, 0, handle);
    method(r, 7, 0x308, 0);
    method(r, 7, 0x30c, 256u << 16 | 256u);
    method(r, 7, 0x310, 3u << 16 | 4u);
    method(r, 7, 0x314, 2u << 16 | 16u);
    method(r, 7, 0x318, 0x100000);
    method(r, 7, 0x31c, 0x100000);
    method(r, 7, 0x400, 2u << 16 | 16u);
    method(r, 7, 0x404, 16);
    method(r, 7, 0x408, 0);
    rm_context_switch(r, first, 0);

    method(r, 7, 0x310, 20u << 16 | 40u);
    method(r, 7, 0x314, 1u << 16 | 8u);
    method(r, 7, 0x318, 0x200000);
    method(r, 7, 0x31c, 0x200000);
    method(r, 7, 0x400, 1u << 16 | 16u);
    method(r, 7, 0x404, 32);
    method(r, 7, 0x408, 0x10);
    method(r, 7, 0x40c, 0);
    CHECK(px8(r, 41, 20) == 0x52, "the second channel's image: %02x", px8(r, 41, 20));

    rm_context_switch(r, first, 1);
    method(r, 7, 0x40c, 0);
    CHECK(px8(r, 5, 3) == 0x41 && px8(r, 19, 4) == 0x5f, "the first channel's image: %02x %02x", px8(r, 5, 3),
          px8(r, 19, 4));
    nv3_rig_destroy(r);
}

/* As SIFM's, a channel's image-to-memory point, size and pitch survive another channel's (25-itm-two-channels). */
static void
test_pgraph_itm_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1040;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_ITM, 0x500, 0x17100003, 0x472);
    ramin_write(r, 0x4720, 0x02010000);
    ramin_write(r, 0x4724, 0xfff);
    ramin_write(r, 0x4728, 0x4003);
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 16; x++)
            vram(r)[y * PITCH + x] = (uint8_t) (y << 4 | x);
    method(r, 7, 0, handle);
    method(r, 7, 0x308, 1u << 16 | 2u);
    method(r, 7, 0x30c, 2u << 16 | 4u);
    method(r, 7, 0x310, 8);
    rm_context_switch(r, first, 0);

    method(r, 7, 0x308, 5u << 16 | 10u);
    method(r, 7, 0x30c, 1u << 16 | 2u);
    method(r, 7, 0x310, 4);
    method(r, 7, 0x314, 0x100);
    CHECK(system[0x4100] == 0x5a && system[0x4101] == 0x5b, "the second channel's copy: %02x %02x", system[0x4100],
          system[0x4101]);

    rm_context_switch(r, first, 1);
    method(r, 7, 0x314, 0x40);
    CHECK(system[0x4040] == 0x12 && system[0x4043] == 0x15 && system[0x4048] == 0x22 && system[0x404b] == 0x25,
          "the first channel's copy: %02x %02x %02x %02x", system[0x4040], system[0x4043], system[0x4048],
          system[0x404b]);
    nv3_rig_destroy(r);
}

/* ITM keeps its size in vertex 3 and its far corner in vertex 2 (envytools' hwtest), so a rectangle between the size
   and the store, which moves vertices 0 and 1, leaves the size alone; only the point needs sending again. */
static void
test_pgraph_itm_size_outlives_rect(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t itm = 0x1040, rect = 0x1050;

    object(r, itm, CLASS_ITM, 0x500, 0x17100003, 0x472);
    object(r, rect, CLASS_RECT, 0x510, 0x17100003, 0);
    ramin_write(r, 0x4720, 0x02010000);
    ramin_write(r, 0x4724, 0xfff);
    ramin_write(r, 0x4728, 0x4003);
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 16; x++)
            vram(r)[y * PITCH + x] = (uint8_t) (y << 4 | x);
    method(r, 7, 0, itm);
    method(r, 6, 0, rect);
    method(r, 7, 0x308, 1u << 16 | 2u);
    method(r, 7, 0x30c, 2u << 16 | 4u);
    method(r, 7, 0x310, 8);
    method(r, 6, 0x304, 0);
    method(r, 6, 0x400, 0);
    method(r, 6, 0x404, 0);
    method(r, 7, 0x308, 1u << 16 | 2u);
    method(r, 7, 0x314, 0x40);
    CHECK(system[0x4040] == 0x12 && system[0x4043] == 0x15 && system[0x4048] == 0x22 && system[0x404b] == 0x25,
          "the copy: %02x %02x %02x %02x", system[0x4040], system[0x4043], system[0x4048], system[0x404b]);
    nv3_rig_destroy(r);
}

/* An image from CPU split between two channels: the first sends its point, sizes and first row of an 8x2 Y8 image,
   the second a whole image of its own, the first then the rest. Its second row lands under its first: the image
   stream in flight (sizes, point, cursor) is PGRAPH state the resource manager's channel switch saves (R4). */
static void
test_pgraph_ifc_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    const uint32_t handle = 0x1060;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_IFC, 0x500, 0x17100003, 0);
    method(r, 7, 0, handle);
    method(r, 7, 0x304, 3u << 16 | 4u);
    method(r, 7, 0x308, 2u << 16 | 8u);
    method(r, 7, 0x30c, 2u << 16 | 8u);
    method(r, 7, 0x400, 0x13121110);
    method(r, 7, 0x404, 0x17161514);
    rm_context_switch(r, first, 0);

    method(r, 7, 0x304, 20u << 16 | 40u);
    method(r, 7, 0x308, 1u << 16 | 4u);
    method(r, 7, 0x30c, 1u << 16 | 4u);
    method(r, 7, 0x400, 0x53525150);
    CHECK(px8(r, 40, 20) == 0x50 && px8(r, 43, 20) == 0x53, "the second channel's image: %02x %02x",
          px8(r, 40, 20), px8(r, 43, 20));

    rm_context_switch(r, first, 1);
    method(r, 7, 0x408, 0x23222120);
    method(r, 7, 0x40c, 0x27262524);
    CHECK(px8(r, 4, 3) == 0x10 && px8(r, 11, 3) == 0x17 && px8(r, 4, 4) == 0x20 && px8(r, 11, 4) == 0x27,
          "the first channel's image: %02x %02x %02x %02x", px8(r, 4, 3), px8(r, 11, 3), px8(r, 4, 4),
          px8(r, 11, 4));
    nv3_rig_destroy(r);
}

/* As the image from CPU, a stretched one at 1:1 split between two channels: the first channel's first row, the
   second channel's image, then the first channel's second row, which lands under its first. */
static void
test_pgraph_sifc_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    const uint32_t handle = 0x1070;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_SIFC, 0x500, 0x17100003, 0);
    method(r, 7, 0, handle);
    method(r, 7, 0x304, 2u << 16 | 4u);
    method(r, 7, 0x308, 1u << 20);
    method(r, 7, 0x30c, 1u << 20);
    method(r, 7, 0x310, 0);
    method(r, 7, 0x314, 64u << 16 | 64u);
    method(r, 7, 0x318, (3u * 16) << 16 | 4u * 16);
    method(r, 7, 0x400, 0x13121110);
    rm_context_switch(r, first, 0);

    method(r, 7, 0x304, 1u << 16 | 4u);
    method(r, 7, 0x318, (20u * 16) << 16 | 40u * 16);
    method(r, 7, 0x400, 0x53525150);
    CHECK(px8(r, 40, 20) == 0x50 && px8(r, 43, 20) == 0x53, "the second channel's image: %02x %02x",
          px8(r, 40, 20), px8(r, 43, 20));

    rm_context_switch(r, first, 1);
    method(r, 7, 0x404, 0x23222120);
    CHECK(px8(r, 4, 3) == 0x10 && px8(r, 7, 3) == 0x13 && px8(r, 4, 4) == 0x20 && px8(r, 7, 4) == 0x23,
          "the first channel's image: %02x %02x %02x %02x", px8(r, 4, 3), px8(r, 7, 3), px8(r, 4, 4),
          px8(r, 7, 4));
    nv3_rig_destroy(r);
}

/* A GDI type D monochrome image (set bits colour 1, clear bits nothing; bit 0 leftmost) split between two channels
   as the image from CPU is. */
static void
test_pgraph_gdi_image_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    const uint32_t handle = 0x1080;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_GDI, 0x500, 0x17100003, 0);
    method(r, 7, 0, handle);
    method(r, 7, 0xfe8, 0);
    method(r, 7, 0xfec, 64u << 16 | 64u);
    method(r, 7, 0xff0, 0x77);
    method(r, 7, 0xff4, 2u << 16 | 32u);
    method(r, 7, 0xff8, 2u << 16 | 32u);
    method(r, 7, 0xffc, 3u << 16 | 4u);
    method(r, 7, 0x1000, 0x5);
    rm_context_switch(r, first, 0);

    method(r, 7, 0xff4, 1u << 16 | 8u);
    method(r, 7, 0xff8, 1u << 16 | 8u);
    method(r, 7, 0xffc, 20u << 16 | 40u);
    method(r, 7, 0x1000, 0x1);
    CHECK(px8(r, 40, 20) == 0x77 && px8(r, 41, 20) == 0, "the second channel's image: %02x %02x", px8(r, 40, 20),
          px8(r, 41, 20));

    rm_context_switch(r, first, 1);
    method(r, 7, 0x1004, 0x3);
    CHECK(px8(r, 4, 3) == 0x77 && px8(r, 5, 3) == 0 && px8(r, 6, 3) == 0x77 && px8(r, 4, 4) == 0x77
              && px8(r, 5, 4) == 0x77 && px8(r, 6, 4) == 0,
          "the first channel's image: %02x %02x %02x, %02x %02x %02x", px8(r, 4, 3), px8(r, 5, 3), px8(r, 6, 3),
          px8(r, 4, 4), px8(r, 5, 4), px8(r, 6, 4));
    nv3_rig_destroy(r);
}

/* GDI type E's colour 0 lives in BITMAP_COLOR_0 only (envytools hwtest MthdBitmapColor0): an opaque image's clear
   bits after another channel's own colour 0 take the first channel's. */
static void
test_pgraph_gdi_color0_context(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    const uint32_t handle = 0x1080;
    uint32_t       first[RM_CONTEXT_WORDS];

    object(r, handle, CLASS_GDI, 0x500, 0x17100003, 0);
    method(r, 7, 0, handle);
    method(r, 7, 0x13e4, 0);
    method(r, 7, 0x13e8, 64u << 16 | 64u);
    method(r, 7, 0x13ec, 0x11);
    method(r, 7, 0x13f0, 0x77);
    method(r, 7, 0x13f4, 2u << 16 | 32u);
    method(r, 7, 0x13f8, 2u << 16 | 32u);
    method(r, 7, 0x13fc, 3u << 16 | 4u);
    method(r, 7, 0x1400, 0x5);
    rm_context_switch(r, first, 0);

    method(r, 7, 0x13ec, 0x22);
    method(r, 7, 0x13f4, 1u << 16 | 8u);
    method(r, 7, 0x13f8, 1u << 16 | 8u);
    method(r, 7, 0x13fc, 20u << 16 | 40u);
    method(r, 7, 0x1400, 0x1);
    CHECK(px8(r, 40, 20) == 0x77 && px8(r, 41, 20) == 0x22, "the second channel's image: %02x %02x", px8(r, 40, 20),
          px8(r, 41, 20));

    rm_context_switch(r, first, 1);
    method(r, 7, 0x1404, 0x3);
    CHECK(px8(r, 4, 4) == 0x77 && px8(r, 5, 4) == 0x77 && px8(r, 6, 4) == 0x11,
          "the first channel's second row: %02x %02x %02x", px8(r, 4, 4), px8(r, 5, 4), px8(r, 6, 4));
    nv3_rig_destroy(r);
}

/* A polyline goes on after another channel started a line of its own: the vertex index and the slots that hold a
   vertex are PGRAPH registers (XY_MISC_0 bits 31:28, VALID), so its next point draws from its last one. */
static void
test_pgraph_polyline_context(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);
    uint32_t   first[RM_CONTEXT_WORDS];

    method(r, 0, 0, H_LIN);
    method(r, 0, 0x304, 0x33);
    method(r, 0, 0x400, 0u << 16 | 1u);
    method(r, 0, 0x404, 0u << 16 | 5u);
    method(r, 0, 0x500, 4u << 16 | 5u);
    rm_context_switch(r, first, 0);

    method(r, 0, 0x304, 0x44);
    method(r, 0, 0x400, 30u << 16 | 30u);
    rm_context_switch(r, first, 1);
    method(r, 0, 0x500, 4u << 16 | 9u);
    for (unsigned x = 5; x < 9; x++)
        CHECK(px8(r, x, 4) == 0x33, "5,4 to 9,4 at %u: %02x", x, px8(r, x, 4));
    nv3_rig_destroy(r);
}

static void
test_pgraph_m2mf_limit_fault(void)
{
    nv3_rig_t     *r      = driven(0, MB4, 0, 1);
    uint8_t       *system = nv3_rig_system(r);
    const uint32_t handle = 0x1020;

    object(r, handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
    ramin_write(r, (0x500u << 4) + 8, 0x10475);
    ramin_write(r, 0x4720, 0x02010020);
    ramin_write(r, 0x4724, 0x14);
    ramin_write(r, 0x4728, 0x4003);
    ramin_write(r, 0x4750, 0x02010000);
    ramin_write(r, 0x4754, 0x1f);
    ramin_write(r, 0x4758, 0x4003);
    vram(r)[0x6414] = 0x5a;
    vram(r)[0x6415] = 0xa5;
    system[0x400f]  = 0xff;
    method(r, 7, 0, handle);
    method(r, 7, 0x30c, 0x6414);
    method(r, 7, 0x310, 0x14);
    method(r, 7, 0x314, 0x500);
    method(r, 7, 0x318, 0);
    method(r, 7, 0x31c, 2);
    method(r, 7, 0x320, 1);
    method(r, 7, 0x324, 0x101);
    method(r, 7, 0x328, 0);
    CHECK(system[0x4034] == 0 && system[0x4035] == 0, "nothing is copied");
    CHECK(system[0x400f] == 0xff, "no notifier");
    CHECK(rd(r, PGRAPH_DMA_INTR) == (1u << 12), "DMA_INTR %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_invalid_channel_context(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    wr(r, PGRAPH_CTX_CONTROL, 0x10000000);
    method(r, 0, 0, H_RECT);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(free_count(r) == 0x78, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == CLASS_RECT << 16, "TRAPPED_ADDR %08x", rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == H_RECT, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(rd(r, PGRAPH_TRAPPED_INST) == 0x350, "TRAPPED_INST %08x", rd(r, PGRAPH_TRAPPED_INST));
    wr(r, PGRAPH_CTX_CONTROL, 0x10010000);
    wr(r, PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_destroy(r);
}

static void
test_pgraph_channel_switch_keeps_method(void)
{
    nv3_rig_t     *r          = driven(0, MB4, 0, 1);
    const unsigned subchannel = 3;

    method(r, subchannel, 0, H_RECT);
    wr(r, PGRAPH_CTX_USER, 2u << 24);
    method(r, subchannel, 0x304, 0x10);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(rd(r, PGRAPH_TRAPPED_ADDR) == (0x304 | (subchannel << 13) | (CLASS_RECT << 16)), "TRAPPED_ADDR %08x",
          rd(r, PGRAPH_TRAPPED_ADDR));
    CHECK(rd(r, PGRAPH_TRAPPED_DATA) == 0x10, "TRAPPED_DATA %08x", rd(r, PGRAPH_TRAPPED_DATA));
    CHECK(rd(r, PGRAPH_TRAPPED_INST) == 0x350, "TRAPPED_INST %08x", rd(r, PGRAPH_TRAPPED_INST));
    CHECK(free_count(r) == 0x78, "free %x", free_count(r));

    wr(r, PGRAPH_CTX_USER, (CLASS_RECT << 16) | (subchannel << 13));
    wr(r, PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
    wr(r, PGRAPH_FIFO, 1);
    CHECK(free_count(r) == 0x7c, "free %x", free_count(r));
    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    rect(r, subchannel, 2, 1, 1, 1);
    CHECK(px8(r, 2, 1) == 0x10, "the method kept its colour");
    nv3_rig_destroy(r);
}

/* The 2D pixel pipeline: colours at 10 bits a channel, dithered into 15 bits, beta blends, the chroma key on the
   result and the context's high bit. */

static void
solid_fill(nv3_rig_t *r, uint32_t context, uint32_t color, int x, int y, unsigned w, unsigned h)
{
    object(r, 0x80000040, CLASS_RECT, 0x354, context, 0);
    method(r, 0, 0, 0x80000040);
    method(r, 0, 0x304, color);
    rect(r, 0, x, y, w, h);
}

static void
test_pgraph_dither_into_15_bits(void)
{
    static const uint16_t expected[2] = { 0x4631, 0x4210 };
    nv3_rig_t            *r           = driven(0, MB4, 0, 2);

    /* X8R8G8B8 84h: 210h at 10 bits, between 5-bit 16 and 17 on a checkerboard */
    solid_fill(r, 0x17100001, 0x00848484, 0, 0, 8, 4);
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 8; x++)
            CHECK(px16(r, x, y) == expected[(x ^ y) & 1], "pixel %u,%u: %04x", x, y, px16(r, x, y));
    nv3_rig_destroy(r);
}

static void
test_pgraph_beta_blend(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 2);

    for (unsigned x = 0; x < 4; x++)
        vram16_write(r, 2 * x, 0x001f);
    object(r, 0x80000041, CLASS_BETA, 0x355, 0, 0);
    method(r, 1, 0, 0x80000041);
    method(r, 1, 0x300, 0x40000000);                   /* beta one half */
    solid_fill(r, 0x19100001, 0x00ff0000, 0, 0, 4, 1); /* operation 19h: blend by alpha times beta */
    for (unsigned x = 0; x < 4; x++)
        CHECK(px16(r, x, 0) == ((x & 1) ? 0x400f : 0x4010), "red half over blue, pixel %u: %04x", x, px16(r, x, 0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_chroma_keys_the_result(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 1);

    vram(r)[0] = 0x33;
    vram(r)[1] = 0x44;
    object(r, 0x80000041, CLASS_CHROMA, 0x355, 3, 0);
    method(r, 1, 0, 0x80000041);
    method(r, 1, 0x304, 0xff3c); /* Y8 3Ch, alpha FFh: the key is on */
    method(r, 2, 0, H_ROP);
    method(r, 2, 0x300, 0x66);                   /* S xor D */
    solid_fill(r, 0x16102003, 0x0f, 0, 0, 2, 1); /* bit 13: the chroma key */
    CHECK(px8(r, 0, 0) == 0x33, "0Fh xor 33h is the key 3Ch: %02x", px8(r, 0, 0));
    CHECK(px8(r, 1, 0) == 0x4b, "0Fh xor 44h: %02x", px8(r, 1, 0));
    nv3_rig_destroy(r);
}

static void
test_pgraph_context_high_bit(void)
{
    for (unsigned high = 0; high < 2; high++) {
        nv3_rig_t     *r        = driven(0, MB4, 0, 2);
        const uint16_t expected = high ? 0x8000 : 0;

        vram16_write(r, 0, 0x8000);
        vram16_write(r, 2, 0x0000);
        wr(r, PGRAPH_PATT_MONO_A0, 0xff);
        wr(r, PGRAPH_PATT_MONO_A1, 0xff);
        method(r, 2, 0, H_ROP);
        method(r, 2, 0x300, 0x5a); /* P xor D, the pattern 0 */
        solid_fill(r, 0x16100000 | (high << 9), 0x1234, 0, 0, 2, 1);
        CHECK(px16(r, 0, 0) == expected && px16(r, 1, 0) == expected,
              "bit 15 is context bit 9 (%u), not the destination's: %04x %04x", high, px16(r, 0, 0), px16(r, 1, 0));
        nv3_rig_destroy(r);
    }
}

static void
test_pgraph_32_bpp_keeps_10_bits(void)
{
    nv3_rig_t *r = driven(0, MB4, 0, 3);

    /* A2R10G10B10: red 3FFh, green and blue 1; their low two bits go to bits 29-24 */
    solid_fill(r, 0x17100002, 0x3ff00401, 0, 0, 1, 1);
    CHECK(nv3_rig_bar1_read(r, 0, 4) == 0x35ff0000, "%08x", nv3_rig_bar1_read(r, 0, 4));
    nv3_rig_destroy(r);
}

/* D3D0 */

static uint32_t
float_bits(float f)
{
    uint32_t u;

    memcpy(&u, &f, sizeof(u));
    return u;
}

static nv3_rig_t *
d3d_setup(int timed, uint32_t fog_color, int zeta)
{
    nv3_rig_t *r = driven(0, MB4, timed, 2);

    if (zeta)
        object(r, H_D3D, CLASS_D3D0, 0x352, 0x17101000, 0x360);
    /* 1x1 white ARGB1555 texture at 100000h */
    dma_object(r, 0x360, 0x100000, 4096);
    vram(r)[0x100000] = 0xff;
    vram(r)[0x100001] = 0xff;
    method(r, 0, 0, H_D3D);
    method(r, 0, 0x304, 0);          /* texture offset */
    method(r, 0, 0x308, 0);          /* ARGB1555, 1x1 */
    method(r, 0, 0x30c, 0);          /* filter */
    method(r, 0, 0x310, fog_color);  /* fog colour */
    method(r, 0, 0x314, 0x04081000); /* cull none, z always, colour always written */
    method(r, 0, 0x318, 0x800);      /* alpha test always */
    return r;
}

/* A triangle (2,2) (30,2) (2,30) into a 16 bpp surface, every vertex at texture coordinates (u, v). */
static void
d3d_vertices_uv(nv3_rig_t *r, uint8_t fog, float u, float v, uint32_t color, float z, float reciprocal_w)
{
    static const float xy[3][2] = {
        { 2,  2  },
        { 30, 2  },
        { 2,  30 }
    };

    for (uint32_t i = 0; i < 3; i++) {
        const uint32_t m = 0x1000 + 0x20 * i;
        method(r, 0, m + 0x00, ((uint32_t) fog << 24) | (i == 2 ? 0x102u : i)); /* vertex 2 closes triangle 2,0,1 */
        method(r, 0, m + 0x04, color);
        method(r, 0, m + 0x08, float_bits(xy[i][0]));
        method(r, 0, m + 0x0c, float_bits(xy[i][1]));
        method(r, 0, m + 0x10, float_bits(z));
        method(r, 0, m + 0x14, float_bits(reciprocal_w));
        method(r, 0, m + 0x18, float_bits(u));
        method(r, 0, m + 0x1c, float_bits(v));
    }
}

static void
d3d_vertices(nv3_rig_t *r, uint8_t fog, float uv, uint32_t color, float z, float reciprocal_w)
{
    d3d_vertices_uv(r, fog, uv, uv, color, z, reciprocal_w);
}

/* A red triangle. */
static nv3_rig_t *
d3d_triangle(int timed, uint8_t fog, uint32_t fog_color)
{
    nv3_rig_t *r = d3d_setup(timed, fog_color, 0);

    d3d_vertices(r, fog, 0, 0xffff0000, 0.5f, 1.0f);
    return r;
}

static uint16_t
bar1_pixel(nv3_rig_t *r, unsigned x, unsigned y)
{
    return (uint16_t) nv3_rig_bar1_read(r, y * PITCH + 2 * x, 2);
}

static void
test_d3d0_timed_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(1, 0, 0);

    CHECK(nv3_rig_wakeup(r) == 3912, "a 28 x 28 right triangle at a pixel a cycle of MPLL's 100.227 MHz: %llu",
          (unsigned long long) nv3_rig_wakeup(r));
    CHECK(rd(r, PGRAPH_STATUS) == PGRAPH_STATUS_BUSY, "STATUS %08x", rd(r, PGRAPH_STATUS));
    nv3_rig_run_to(r, 3920);
    CHECK(rd(r, PGRAPH_STATUS) == 0, "STATUS %08x", rd(r, PGRAPH_STATUS));
    CHECK(nv3_rig_wakeup(r) == 0, "wakeup %llu", (unsigned long long) nv3_rig_wakeup(r));
    nv3_rig_destroy(r);
}

static void
test_d3d0_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    CHECK(rd(r, PGRAPH_INTR) == 0, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(px16(r, 6, 6) == 0x7c00, "red, modulated by the white texel: %04x", px16(r, 6, 6));
    CHECK(px16(r, 25, 25) == 0, "outside the hypotenuse: %04x", px16(r, 25, 25));
    nv3_rig_destroy(r);
}

/* What a guest reads through BAR1 and what scanout shows has the triangle in it. */
static void
test_d3d0_triangle_reaches_bar1(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "BAR1 %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_vblank_scanout(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    nv3_rig_vblank(r, 0x200000, 0x10000);
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_VBLANK, "INTR %08x", rd(r, PGRAPH_INTR));
    nv3_rig_vblank(r, 0, 0x10000);
    CHECK(px16(r, 6, 6) == 0x7c00, "scanout shows the triangle: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_fog_byte(void)
{
    /* NV3DD32 sends a zero fog byte for the DxDiag cube. */
    nv3_rig_t *r = d3d_triangle(0, 0, 0x00ff00);

    CHECK(px16(r, 6, 6) == 0x7c00, "no fog: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
    r = d3d_triangle(0, 0xff, 0x00ff00);
    CHECK(px16(r, 6, 6) == 0x03e0, "all fog: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_morton_texels(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x22000000); /* one 4x4 ARGB1555 level */
    method(r, 0, 0x314, 0x04081000); /* ZOH_MS */
    /* (1,1) is texel 3 in Morton order and texel 5 in row-major order. */
    vram(r)[0x100006] = vram(r)[0x100007] = 0xff;
    vram(r)[0x10000b]                     = 0x80; /* opaque black at the linear address */
    d3d_vertices(r, 0, 0.375f, 0xffff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "Morton texel: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

/* A 2x2 texture whose DMA object pages it across two pages, its last texel past the object's limit. */
static void
test_d3d0_texture_dma_pages(void)
{
    static const float uv[4][2] = {
        { 0.0f, 0.0f },
        { 0.5f, 0.0f },
        { 0.0f, 0.5f },
        { 0.5f, 0.5f }
    };
    static const uint16_t paged[4]  = { 0x001f, 0x03e0, 0x7c00, 0x1234 };
    static const uint16_t linear[4] = { 0x001f, 0x03e0, 0x1234, 0x1234 };
    nv3_rig_t            *r         = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x11000000);    /* 2x2, eight bytes */
    ramin_write(r, 0x3600, 0x00010002); /* two-byte DMA adjustment */
    ramin_write(r, 0x3604, 0x1001);     /* the last texel is beyond the limit */
    ramin_write(r, 0x3608, 0x100003);
    ramin_write(r, 0x360c, 0x180003);
    method(r, 0, 0x304, 0xffc);
    vram16_write(r, 0x100ffe, 0x801f); /* opaque blue */
    vram16_write(r, 0x180000, 0x83e0); /* opaque green */
    vram16_write(r, 0x180002, 0xfc00); /* opaque red */
    vram16_write(r, 0x180004, 0xffff);
    for (unsigned i = 0; i < 4; i++) {
        vram16_write(r, 6 * PITCH + 12, 0x1234);
        d3d_vertices_uv(r, 0, uv[i][0], uv[i][1], 0xffffffff, 0.5f, 1.0f);
        CHECK(px16(r, 6, 6) == paged[i], "paged texel %u: %04x", i, px16(r, 6, 6));
    }
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));

    wr(r, PGRAPH_DMA_INTR, 1u << 12);
    ramin_write(r, 0x3600, 0x00010000);
    ramin_write(r, 0x3604, 3);
    method(r, 0, 0x304, 0);
    vram16_write(r, 0x100000, 0x801f);
    vram16_write(r, 0x100002, 0x83e0);
    vram16_write(r, 0x100004, 0xfc00);
    vram16_write(r, 0x100006, 0xfc00);
    for (unsigned i = 0; i < 4; i++) {
        vram16_write(r, 6 * PITCH + 12, 0x1234);
        d3d_vertices_uv(r, 0, uv[i][0], uv[i][1], 0xffffffff, 0.5f, 1.0f);
        CHECK(px16(r, 6, 6) == linear[i], "contiguous texel %u: %04x", i, px16(r, 6, 6));
    }
    /* A physically contiguous texture still cannot read past its object's limit. */
    CHECK(rd(r, PGRAPH_DMA_INTR) & (1u << 12), "the limit fault latches: %08x", rd(r, PGRAPH_DMA_INTR));
    nv3_rig_destroy(r);
}

/* A texture in system memory is read over the bus as the triangle samples it: a texel a pixel, as many bytes as the
   texture has at most. The 1x1 texture under the 392-pixel triangle reads its 2 bytes, a PCI transaction of 4 clocks
   (30 ns) on the RIVA 128. Before, sampling took no bus time. */
static void
test_d3d0_texture_bus_time(void)
{
    nv3_rig_t *r      = d3d_setup(0, 0, 0);
    uint8_t   *system = nv3_rig_system(r);

    ramin_write(r, 0x3600, 0x02010000); /* PCI, through a page table */
    ramin_write(r, 0x3604, 0xfff);
    ramin_write(r, 0x3608, 0x4003);
    system[0x4000] = 0x1f; /* opaque blue */
    system[0x4001] = 0x80;
    method(r, 0, 0x304, 0);
    const uint64_t start = nv3_rig_now(r);
    d3d_vertices(r, 0, 0, 0xffffffff, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x001f, "texel %04x", px16(r, 6, 6));
    CHECK(nv3_rig_bus_free(r) == start + (3 + 1) * 30, "the bus free %llu ns on",
          (unsigned long long) (nv3_rig_bus_free(r) - start));
    nv3_rig_destroy(r);
}

/* CONFIG bits 1:0 against a 4x4 texture, opaque blue at Morton (1,1), opaque green at (2,2), the rest transparent.
   ZOH_MS (0) is Direct3D's grid, the one 48h's translation gives CORNER: 1.5 texels reads texel 1. ZOH (1) and FOH
   (2) centre texel i at i, half a texel on: nearest at 1.5 reads texel 2, bilinear at 1 reads texel 1 alone. */
static void
test_d3d0_texel_origin(void)
{
    static const struct {
        uint32_t    config;
        float       uv;
        uint16_t    pixel;
        const char *name;
    } cases[] = {
        { 0x04081000, 0.375f, 0x001f, "ZOH_MS" },
        { 0x04081001, 0.375f, 0x03e0, "ZOH"    },
        { 0x04081002, 0.25f,  0x001f, "FOH"    },
    };

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv3_rig_t *r = d3d_setup(0, 0, 0);

        method(r, 0, 0x308, 0x22000000);
        method(r, 0, 0x314, cases[i].config);
        vram16_write(r, 0x100006, 0x801f); /* Morton (1,1) */
        vram16_write(r, 0x100018, 0x83e0); /* Morton (2,2) */
        d3d_vertices(r, 0, cases[i].uv, 0xffffffff, 0.5f, 1.0f);
        CHECK(px16(r, 6, 6) == cases[i].pixel, "%s at %g texels: %04x, not %04x", cases[i].name, cases[i].uv * 4.0f,
              px16(r, 6, 6), cases[i].pixel);
        nv3_rig_destroy(r);
    }
}

static void
test_d3d0_coordinates_weighted_once(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x308, 0x22000000);
    method(r, 0, 0x314, 0x04081000); /* ZOH_MS */
    vram(r)[0x100000] = 0;
    vram(r)[0x100001] = 0x80;                     /* opaque black at the origin */
    vram(r)[0x100006] = vram(r)[0x100007] = 0xff; /* Morton (1,1) */
    d3d_vertices(r, 0, 0.375f, 0xffff0000, 0.5f, 1.0f / 65536.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "%04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_texture_times_vertex_alpha(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x314, 0x04081100); /* A8R8G8B8 vertex colour */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0, "an opaque texture must keep the vertex fade: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_xrgb_vertex(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "the unused alpha byte: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_source_alpha_one(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 0);

    method(r, 0, 0x314, 0x04081d00);
    method(r, 0, 0x318, 0x500); /* greater than zero */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0, "the alpha test sees alpha 0: %04x", px16(r, 6, 6));
    method(r, 0, 0x318, 0x800); /* always */
    d3d_vertices(r, 0, 0, 0x00ff0000, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "the blend sees alpha 1: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_screen_depth(void)
{
    nv3_rig_t *r = d3d_setup(0, 0, 1);

    wr(r, PGRAPH_SURF_OFFSET + 12, 0x200000);
    CHECK(rd(r, PGRAPH_SURF_OFFSET + 12) == 0x200000, "zeta surface %08x", rd(r, PGRAPH_SURF_OFFSET + 12));
    memset(vram(r) + 0x200000, 0xff, PITCH * 32);
    method(r, 0, 0x314, 0x03321000); /* colour and zeta written on less-than */
    d3d_vertices(r, 0, 0, 0xffff0000, 0.75f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x7c00, "%04x", px16(r, 6, 6));
    d3d_vertices(r, 0, 0, 0xff00ff00, 0.25f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x03e0, "nearer: %04x", px16(r, 6, 6));
    d3d_vertices(r, 0, 0, 0xff0000ff, 0.5f, 1.0f);
    CHECK(px16(r, 6, 6) == 0x03e0, "further: %04x", px16(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_rgb555_blit_keeps_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    wr(r, PGRAPH_SURF_OFFSET + 4, 0x200000);
    wr(r, PGRAPH_SURF_OFFSET + 8, 0x300000);
    vram16_write(r, 0x200000, 0x83e0);
    object(r, H_BLIT, CLASS_BLIT, 0x345, 0x17410000, 0);
    method(r, 1, 0, H_BLIT);
    method(r, 1, 0x300, 0);
    method(r, 1, 0x304, 0);
    method(r, 1, 0x308, 1u << 16 | 1u);
    CHECK(vram16(r, 0x300000) == 0x03e0, "the copy: %04x", vram16(r, 0x300000));
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_system_notifier_keeps_triangle(void)
{
    nv3_rig_t *r      = d3d_triangle(0, 0, 0);
    uint8_t   *system = nv3_rig_system(r);

    ramin_write(r, 0x3800, 0x02010000);
    ramin_write(r, 0x3804, 0xfff);
    ramin_write(r, 0x3808, 0x4003);
    object(r, 0x80000031, CLASS_RECT, 0x356, 0x17100003, 0x380u << 16);
    memset(system + 0x4000, 0xff, 16);
    nv3_rig_run_to(r, 5000000);

    method(r, 1, 0, 0x80000031);
    method(r, 1, 0x104, 1);
    method(r, 1, 0x304, 0x11);

    CHECK(system[0x400f] == 0, "the notifier");
    CHECK(rd(r, PGRAPH_INTR) & PGRAPH_INTR_NOTIFY, "INTR %08x", rd(r, PGRAPH_INTR));
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_raster_state_keeps_triangle(void)
{
    nv3_rig_t *r = d3d_triangle(0, 0, 0);

    method(r, 1, 0, H_ROP);
    method(r, 1, 0x300, 0xcc);
    method(r, 2, 0, H_CLIP);
    method(r, 2, 0x300, 0);
    CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "the triangle: %04x", bar1_pixel(r, 6, 6));
    nv3_rig_destroy(r);
}

static void
test_d3d0_solid_fills_keep_triangle(void)
{
    static const uint32_t cases[3][3] = {
        { CLASS_GDI,  0x17200000, 0x3fc },
        { CLASS_GDI,  0x10202100, 0x3fc },
        { CLASS_RECT, 0x17200000, 0x304 }
    };

    for (unsigned i = 0; i < 3; i++) {
        nv3_rig_t *r = d3d_triangle(0, 0, 0);

        wr(r, PGRAPH_SURF_OFFSET + 4, 0x200000);
        wr(r, PGRAPH_ROP, 0xcc);
        wr(r, PGRAPH_PATT_MONO_A0, 0xff);
        wr(r, PGRAPH_PATT_MONO_A1, 0xff);
        object(r, 0x951, cases[i][0], 0x510, cases[i][1], 0);
        method(r, 1, 0, 0x951);
        method(r, 1, cases[i][2], 0x83e0);
        rect(r, 1, 0, 0, 4, 4);
        CHECK(vram16(r, 0x200000) == 0x03e0, "case %u: the fill %04x", i, vram16(r, 0x200000));
        CHECK(bar1_pixel(r, 6, 6) == 0x7c00, "case %u: the triangle %04x", i, bar1_pixel(r, 6, 6));
        nv3_rig_destroy(r);
    }
}

/* The video overlay, on the registers and with the protocol NV4 keeps: NVIDIA's 3.37 for Windows 9x and XP's nv3 hand
   buffer 0 of a YUY2 overlay surface over with SU_STATE bit 16, wait for PRAMDAC_VIDEO_INTR and read OE_STATE. Without
   it the window showed the color key. */
static void
test_ramdac_overlay(void)
{
    static const uint8_t picture[8] = { 235, 128, 235, 128, 81, 90, 81, 240 };
    nv3_rig_t           *r          = nv3_rig_create(0, MB4, 0);
    uint32_t             line[16];

    wr(r, PMC_ENABLE, 0xffffffff);
    wr(r, 0x140, 1);
    lock(r, 0x57);
    crtc_write(r, 0x28, 3); /* the key is a raw pixel of a 32 bpp screen */
    memcpy(nv3_rig_vram(r) + 0x57740, picture, 8);
    wr(r, 0x680244, 0);
    wr(r, 0x680280, 0x69);
    wr(r, 0x680284, 0x3e);
    wr(r, 0x680288, 0x89);
    wr(r, 0x680224, 0x01000000);
    wr(r, 0x680228, 0x00110000);
    wr(r, 0x68022c, 0);
    wr(r, 0x680140, 1);
    wr(r, 0x68028c, 0x10000);
    wr(r, 0x68020c, 0x57740);
    wr(r, 0x680214, 0x280);
    wr(r, 0x680230, 0x00030002);
    wr(r, 0x680234, 0x00020008);
    wr(r, 0x680200, 0x04000400);
    wr(r, 0x680240, 0x000101fe);
    wr(r, 0x680244, rd(r, 0x680244) | 0x100);
    wr(r, 0x680244, rd(r, 0x680244) | 0x10);
    wr(r, 0x680228, rd(r, 0x680228) ^ 0x10000);
    wr(r, 0x680244, rd(r, 0x680244) | 1);
    nv3_rig_frame(r);
    for (unsigned x = 0; x < 16; x++)
        line[x] = x == 4 ? 0x123456 : 0x0101fe;
    nv3_rig_overlay_line(r, 3, line, 16);
    CHECK(line[1] == 0x0101fe && line[2] == 0xffffff && line[4] == 0x123456 && line[6] >> 16 == 0xff && line[10] == 0x0101fe,
          "line %06x %06x %06x %06x %06x", line[1], line[2], line[4], line[6], line[10]);
    nv3_rig_vblank(r, 0, 0);
    CHECK(rd(r, 0x680224) == 0x00010001 && (rd(r, 0x680100) & 1) && (rd(r, 0x100) & 0x10000) && nv3_rig_irq(r),
          "OE_STATE %08x, INTR %08x, PMC %08x, irq %d", rd(r, 0x680224), rd(r, 0x680100), rd(r, 0x100),
          nv3_rig_irq(r));
    nv3_rig_destroy(r);
}

typedef struct {
    const char *name;
    void (*run)(void);
} test_t;

static const test_t card_tests[] = {
    { "probe reads",                  test_card_probe_reads                       },
    { "bus timing",                   test_card_bus_timing                        },
    { "bus wait",                     test_card_bus_wait                          },
    { "CT6730 AGP",                   test_card_ct6730_agp                        },
    { "BIOS memory config",           test_card_bios_memory_config                },
    { "PFB registers",                test_card_pfb_registers                     },
    { "driver init idle",             test_card_driver_init_idle                  },
    { "timer counts",                 test_card_timer_counts                      },
    { "timer alarm",                  test_card_timer_alarm                       },
    { "vblank and soft interrupts",   test_card_vblank_and_soft_interrupts        },
    { "PMC resets PFIFO",             test_card_pmc_resets_pfifo                  },
    { "reset",                        test_card_reset                             },
    { "real mode access",             test_card_real_mode_access                  },
    { "real mode access high half",   test_card_real_mode_access_high_half_first  },
    { "instance memory",              test_card_instance_memory                   },
    { "PBUS mirror",                  test_card_pbus_mirror                       },
    { "PBUS registers",               test_card_pbus_registers                    },
    { "byte writes clear their bits", test_card_byte_writes_clear_only_their_bits },
    { "cursor position",              test_card_cursor_position_changes_display   },
    { NULL,                           NULL                                        }
};

static const test_t ramdac_tests[] = {
    { "lock",                 test_ramdac_lock             },
    { "direct palette",       test_ramdac_direct_palette   },
    { "start and offset",     test_ramdac_start_and_offset },
    { "extended timing",      test_ramdac_extended_timing  },
    { "CRTC banks",           test_ramdac_crtc_banks       },
    { "planar banks",         test_ramdac_planar_banks     },
    { "line compare 3FFh",    test_ramdac_line_compare_off },
    { "horizontal blank",     test_ramdac_horizontal_blank },
    { "RMA follows the lock", test_ramdac_rma_follows_lock },
    { "DDC EDID",             test_ramdac_ddc_edid         },
    { "pixel clock",          test_ramdac_pixel_clock      },
    { "cursor",               test_ramdac_cursor           },
    { "overlay",              test_ramdac_overlay          },
    { NULL,                   NULL                         }
};

static const test_t pfifo_tests[] = {
    { "gray pointers",              test_pfifo_gray_pointers              },
    { "ZX GET phase",               test_pfifo_zx_get_phase               },
    { "free count while held",      test_pfifo_free_count_while_held      },
    { "ZX free count",              test_pfifo_zx_free_count              },
    { "unknown handle",             test_pfifo_unknown_handle             },
    { "partial write runs out",     test_pfifo_partial_write_runs_out     },
    { "cache error clears",         test_pfifo_cache_error_clears         },
    { "channel switch saves RAMFC", test_pfifo_channel_switch_saves_ramfc },
    { "DMA pusher",                 test_pfifo_dma_pusher                 },
    { "DMA pusher from AGP",        test_pfifo_dma_pusher_agp             },
    { "DMA pusher bus time",        test_pfifo_dma_pusher_bus_time        },
    { "DMA page fault",             test_pfifo_dma_page_fault             },
    { "page table instance",        test_pfifo_page_table_instance        },
    { "CACHE0 recovery",            test_pfifo_cache0_recovery            },
    { NULL,                         NULL                                  }
};

static const test_t pgraph_tests[] = {
    { "ROP truth tables",                test_pgraph_rop_truth_tables            },
    { "rect fill",                       test_pgraph_rect_fill                   },
    { "user clip",                       test_pgraph_user_clip                   },
    { "LIN leaves its last pixel",       test_pgraph_lin_leaves_last_pixel       },
    { "polyline after a line",           test_pgraph_polyline_after_line         },
    { "blit",                            test_pgraph_blit                        },
    { "RGB555 overlapping copy",         test_pgraph_rgb555_overlapping_copy     },
    { "invalid method traps",            test_pgraph_invalid_method_traps        },
    { "notify",                          test_pgraph_notify                      },
    { "notify keeps its style",          test_pgraph_notify_keeps_style          },
    { "trap spends the notify",          test_pgraph_trap_spends_notify          },
    { "draw check keeps the notify",     test_pgraph_draw_check_keeps_notify     },
    { "timed fill holds the FIFO",       test_pgraph_timed_fill_holds_fifo       },
    { "core clock",                      test_pgraph_core_clock                  },
    { "alarm during work",               test_pgraph_alarm_during_work           },
    { "reset cancels work",              test_pgraph_reset_cancels_work          },
    { "notifier pages",                  test_pgraph_notifier_pages              },
    { "M2MF readback",                   test_pgraph_m2mf_readback               },
    { "M2MF upload",                     test_pgraph_m2mf_upload                 },
    { "SIFM bus time",                   test_pgraph_sifm_bus_time               },
    { "SIFM context",                    test_pgraph_sifm_context                },
    { "ITM context",                     test_pgraph_itm_context                 },
    { "ITM size outlives a rect",        test_pgraph_itm_size_outlives_rect      },
    { "IFC context",                     test_pgraph_ifc_context                 },
    { "SIFC context",                    test_pgraph_sifc_context                },
    { "GDI image context",               test_pgraph_gdi_image_context           },
    { "GDI colour 0 context",            test_pgraph_gdi_color0_context          },
    { "polyline context",                test_pgraph_polyline_context            },
    { "M2MF limit fault",                test_pgraph_m2mf_limit_fault            },
    { "invalid channel context",         test_pgraph_invalid_channel_context     },
    { "channel switch keeps the method", test_pgraph_channel_switch_keeps_method },
    { "dither into 15 bits",             test_pgraph_dither_into_15_bits         },
    { "beta blend",                      test_pgraph_beta_blend                  },
    { "chroma keys the result",          test_pgraph_chroma_keys_the_result      },
    { "context high bit",                test_pgraph_context_high_bit            },
    { "32 bpp keeps 10 bits",            test_pgraph_32_bpp_keeps_10_bits        },
    { NULL,                              NULL                                    }
};

static const test_t d3d0_tests[] = {
    { "timed triangle",                     test_d3d0_timed_triangle                 },
    { "triangle",                           test_d3d0_triangle                       },
    { "triangle reaches BAR1",              test_d3d0_triangle_reaches_bar1          },
    { "vblank scanout",                     test_d3d0_vblank_scanout                 },
    { "fog byte",                           test_d3d0_fog_byte                       },
    { "Morton texels",                      test_d3d0_morton_texels                  },
    { "texture DMA pages",                  test_d3d0_texture_dma_pages              },
    { "texture bus time",                   test_d3d0_texture_bus_time               },
    { "texel origin",                       test_d3d0_texel_origin                   },
    { "coordinates weighted once",          test_d3d0_coordinates_weighted_once      },
    { "texture times vertex alpha",         test_d3d0_texture_times_vertex_alpha     },
    { "XRGB vertex",                        test_d3d0_xrgb_vertex                    },
    { "source alpha one",                   test_d3d0_source_alpha_one               },
    { "screen depth",                       test_d3d0_screen_depth                   },
    { "RGB555 blit keeps the triangle",     test_d3d0_rgb555_blit_keeps_triangle     },
    { "system notifier keeps the triangle", test_d3d0_system_notifier_keeps_triangle },
    { "raster state keeps the triangle",    test_d3d0_raster_state_keeps_triangle    },
    { "solid fills keep the triangle",      test_d3d0_solid_fills_keep_triangle      },
    { NULL,                                 NULL                                     }
};

static const struct {
    const char   *name;
    const test_t *tests;
} groups[] = {
    { "card",   card_tests   },
    { "ramdac", ramdac_tests },
    { "pfifo",  pfifo_tests  },
    { "pgraph", pgraph_tests },
    { "d3d0",   d3d0_tests   }
};

/* Whether `name` is in the comma-separated `list`. */
static int
listed(const char *list, const char *name)
{
    const size_t length = strlen(name);

    for (const char *item = list; item && *item;) {
        const char  *end  = strchr(item, ',');
        const size_t size = end ? (size_t) (end - item) : strlen(item);

        if (size == length && !strncmp(item, name, length))
            return 1;
        item = end ? end + 1 : NULL;
    }
    return 0;
}

/* nv3_tests [group [--pending test,test,...]]: the pending tests of the group, which the code under test does not
   do yet, are named and skipped. */
int
main(int argc, char **argv)
{
    const char *pending = argc > 3 && !strcmp(argv[2], "--pending") ? argv[3] : NULL;
    int         ran     = 0;

    for (unsigned g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (argc > 1 && strcmp(argv[1], groups[g].name))
            continue;
        for (const test_t *t = groups[g].tests; t->name; t++) {
            const int before = failures;

            if (listed(pending, t->name)) {
                fprintf(stderr, "pending: %s: %s\n", groups[g].name, t->name);
                continue;
            }
            t->run();
            if (failures != before)
                fprintf(stderr, "FAILED: %s: %s\n", groups[g].name, t->name);
            ran++;
        }
    }
    if (!ran && !pending) {
        fprintf(stderr, "no test group %s\n", argc > 1 ? argv[1] : "");
        return EXIT_FAILURE;
    }
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
