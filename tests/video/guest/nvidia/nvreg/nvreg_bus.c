/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's bus cases: PMC, PBUS, PMEDIA, PTIMER, the PCI header,
 *          PROM and the RAMIN windows, the straps and PFB. They cover the
 *          pmc, pbus, ptimer, pci, pramin, pextdev and pfb rows of
 *          tests/video/guest/nvidia/nvidia-matrix.tsv (row ids in each
 *          case's comment), and the greg side of gaps F5 (PBUS and PMEDIA
 *          interrupts) and F6 (PFB registers). Called from
 *          nvr_run_registers (nvreg.c); each case puts back what it
 *          changes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

/* ---- PMC001: BOOT_0 ---- */

/* nouveau nvkm/engine/device/base.c decodes BOOT_0 (nvreg_linux.c chipset_of); the PCI device IDs of pci.ids give the
   family each board must decode to: 0018h/0019h RIVA 128 (03h), 0020h TNT (04h), 0028h-002Fh TNT2 (05h),
   0100h-0103h GeForce 256 (10h), 0150h-0153h GeForce2 GTS (15h). */
static void
case_boot0(nvr *n)
{
    static const char *id = "greg-pmc-boot0";
    begin(id, "nouveau device/base.c BOOT_0 decoding against the board's PCI device ID (pci.ids)");
    const u32 dev  = plat_cfg_rd(2, 2);
    u32       want = 0;
    if (dev == 0x18 || dev == 0x19)
        want = 3;
    else if (dev == 0x20)
        want = 4;
    else if (dev >= 0x28 && dev <= 0x2f)
        want = 5;
    else if (dev >= 0x100 && dev <= 0x103)
        want = 0x10;
    else if (dev >= 0x150 && dev <= 0x153)
        want = 0x15;
    nvr_logf("  BOOT_0 %08x, PCI device %04x", n->boot0, dev);
    verdict(n, id, want && n->chipset == want, "chipset decoded from BOOT_0 for the PCI device", want, n->chipset);
}

/* ---- PTIMER: PTM001-PTM008, PMC009, PMC015, PMC024, PDA009 ---- */

/* PLL output in Hz: crystal * N / M >> P, coefficients M 7:0, N 15:8, P 18:16 (envytools pramdac, xf86-video-nv
   nv_hw.c). The product fits 32 bits for an 8-bit N. */
static u32
pll_hz(nvr *n, u32 reg, u32 crystal)
{
    const u32 c = rd32(n, reg), m = c & 0xff, nn = (c >> 8) & 0xff, p = (c >> 16) & 7;
    return m ? (crystal / m * nn) >> p : 0;
}

/* TIME advance per millisecond of guest time, over at least `ms` of PTIMER reads (the reads are the activity). */
static u32
time_per_ms(nvr *n, u32 ms)
{
    const u32 t0 = plat_ms(), l0 = rd32(n, 0x9400);
    u32       t1 = t0;
    while (t1 - t0 < ms)
        (void) rd32(n, 0x9400), t1 = plat_ms();
    const u32 l1 = rd32(n, 0x9400);
    return (l1 - l0) / (t1 - t0);
}

/* Reads INTR (9100h) until bit 0 sets or `ms` pass; returns the last value. */
static u32
alarm_wait(nvr *n, u32 ms)
{
    const u32 t0 = plat_ms();
    u32       v  = rd32(n, 0x9100);
    while (!(v & 1) && plat_ms() - t0 < ms)
        v = rd32(n, 0x9100);
    return v;
}

/* nvidia-nv15-bus.md "PTIMER: timer" and envytools ptimer.xml: DIV and MUL keep bits 15:0, MUL 0 stops the count,
   TIME_LOW keeps bits 31:5, TIME_HIGH bits 28:0, the count rate is clock * MUL / DIV and TIME advances 32 per count,
   ALARM bits 31:5 match TIME_LOW (across a wrap) and set INTR bit 0, which INTR_EN routes to PMC bit 20 and writing 1
   clears. The clock is the memory clock on the RIVA 128 (NT4 nv3_mini initTmr) and the core clock later (29.57
   initTmr); the crystal is 14.318 MHz with strap bit 6 set, else 13.5 MHz (xf86-video-nv nv_setup.c). PMC_ENABLE
   bit 16 gates the alarm latch on NV4 and later while TIME keeps counting (nvidia-nv15-bus.md "Engine enables").
   PMC INTR_EN bit 0 drives INTA (160h reads 0) from a pending engine interrupt (envytools pmc.rst). */
static void
case_ptimer(nvr *n)
{
    static const char *src = "nvidia-nv15-bus.md PTIMER; envytools ptimer.xml; 29.57 initTmr/tmrService; NT4 nv3_mini";
    const u32          div = rd32(n, 0x9200), mul = rd32(n, 0x9210), en = rd32(n, 0x9140), alarm = rd32(n, 0x9420);
    const u32          pmc_en = rd32(n, 0x140), pmc = rd32(n, 0x200);
    nvr_logf("  PTIMER as found: DIV %08x MUL %08x INTR_EN %08x ALARM %08x INTR %08x", div, mul, en, alarm,
             rd32(n, 0x9100));

    /* the count stopped: MUL 0 */
    wr32(n, 0x9210, 0);
    const u32 s0 = rd32(n, 0x9400);
    for (unsigned i = 0; i < 20000; i++)
        (void) rd32(n, 0x9410);
    const u32 s1 = rd32(n, 0x9400);
    begin("greg-ptimer-mul0-stops", src);
    verdict(n, "greg-ptimer-mul0-stops", s0 == s1, "TIME_LOW across 20000 reads with CLOCK_MUL 0", s0, s1);
    const u32 hi = rd32(n, 0x9410), lo = rd32(n, 0x9400);
    wr32(n, 0x9400, 0x12345678);
    const u32 lo_rb = rd32(n, 0x9400);
    wr32(n, 0x9410, 0xffffffffu);
    const u32 hi_rb = rd32(n, 0x9410);
    wr32(n, 0x9410, hi);
    wr32(n, 0x9400, lo);
    begin("greg-ptimer-time-low", src);
    verdict(n, "greg-ptimer-time-low", lo_rb == 0x12345660u, "TIME_LOW after writing 12345678h (stopped)", 0x12345660u,
            lo_rb);
    begin("greg-ptimer-time-high", src);
    verdict(n, "greg-ptimer-time-high", hi_rb == 0x1fffffffu, "TIME_HIGH after writing FFFFFFFFh (stopped)",
            0x1fffffffu, hi_rb);

    /* DIV and MUL fields, then a rate of clock / 8 */
    wr32(n, 0x9200, 0xabcd0008u);
    const u32 div_rb = rd32(n, 0x9200);
    wr32(n, 0x9210, 0xabcd0001u);
    const u32 mul_rb = rd32(n, 0x9210);
    begin("greg-ptimer-clock-div", src);
    verdict(n, "greg-ptimer-clock-div", div_rb == 8, "CLOCK_DIV after writing ABCD0008h", 8, div_rb);
    begin("greg-ptimer-clock-mul", src);
    verdict(n, "greg-ptimer-clock-mul", mul_rb == 1, "CLOCK_MUL after writing ABCD0001h", 1, mul_rb);

    const u32 straps  = rd32(n, 0x101000);
    const u32 crystal = (straps & 0x40) ? 14318180u : 13500000u;
    const u32 nvclk = pll_hz(n, 0x680500, crystal), mclk = pll_hz(n, 0x680504, crystal);
    const u32 got = time_per_ms(n, 40);
    /* time per ms = 32 * clock * MUL / DIV / 1000 = clock / 250 */
    const u32 clock = n->chipset == 3 ? mclk : nvclk, other = n->chipset == 3 ? nvclk : mclk;
    const u32 want = clock / 250;
    const int near = got * 10 >= want * 9 && got * 10 <= want * 11;
    nvr_logf("  straps %08x crystal %u Hz; NVPLL %08x = %u Hz, MPLL %08x = %u Hz; TIME per ms %u (from the %s %u)",
             straps, crystal, rd32(n, 0x680500), nvclk, rd32(n, 0x680504), mclk, got,
             n->chipset == 3 ? "MPLL" : "NVPLL", want);
    begin("greg-ptimer-rate", src);
    verdict(n, "greg-ptimer-rate", near, "TIME per ms with MUL/DIV 1/8 (within 10% of 32 * clock / 8)", want, got);
    if (other / 250 * 10 >= want * 9 && other / 250 * 10 <= want * 11)
        info(n, "greg-ptimer-rate-source", "the other PLL gives the same rate; the source is not told apart", other);
    begin("greg-pramdac-crystal-strap", "xf86-video-nv nv_setup.c: strap bit 6 selects 14.318 or 13.5 MHz");
    /* the crystal the rate implies, assuming the chip's PLL: got * 250 / clock * crystal */
    const u32 implied = want >= 100 ? (crystal / 1000u) * (got / 100u) / (want / 100u) * 1000u : 0;
    nvr_logf("  crystal implied by the rate: about %u kHz", implied / 1000u);
    verdict(n, "greg-pramdac-crystal-strap", near, "PLL reference matches strap bit 6 (rate within 10%)", crystal,
            near ? crystal : implied);
    if (n->chipset != 3) {
        /* the same with bit 6 flipped by an override (bit 31, envytools pstraps.rst): the rate moves by 14.318/13.5 */
        wr32(n, 0x101000, (straps ^ 0x40) | 0x80000000u);
        const u32 flipped = time_per_ms(n, 100);
        wr32(n, 0x101000, straps);
        const u32 strapped = time_per_ms(n, 100);
        const u32 fast = (straps & 0x40) ? strapped : flipped, slow = (straps & 0x40) ? flipped : strapped;
        nvr_logf("  TIME per ms: %u as strapped, %u with bit 6 flipped", strapped, flipped);
        begin("greg-pramdac-crystal-override", "xf86-video-nv nv_setup.c; envytools pstraps.rst (override bit 31)");
        verdict(n, "greg-pramdac-crystal-override", slow && fast * 100 >= slow * 103 && fast * 100 <= slow * 109,
                "PTIMER rate at 14.318 MHz over 13.5 MHz, x100 (106 within 3)", 106, slow ? fast * 100 / slow : 0);
    }

    /* the alarm across a TIME_LOW wrap */
    wr32(n, 0x9100, 1);
    wr32(n, 0x9140, 1);
    wr32(n, 0x9400, 0xfffff000u);
    wr32(n, 0x9420, 0x00001000u);
    const u32 alarm_rb = rd32(n, 0x9420);
    const u32 intr     = alarm_wait(n, 100);
    const u32 at = rd32(n, 0x9400), pmc_intr = rd32(n, 0x100);
    nvr_logf("  ALARM %08x (read %08x): INTR %08x with TIME_LOW %08x, PMC INTR %08x", 0x1000, alarm_rb, intr, at,
             pmc_intr);
    begin("greg-ptimer-alarm-wrap", src);
    verdict(n, "greg-ptimer-alarm-wrap", (intr & 1) && at >= 0x1000 && at < 0x80000000u,
            "INTR bit 0 once TIME_LOW wrapped past ALARM 1000h", 1, intr & 1);
    begin("greg-pmc-intr-ptimer", src);
    verdict(n, "greg-pmc-intr-ptimer", (pmc_intr >> 20) & 1, "PMC INTR bit 20 with the alarm pending and enabled", 1,
            (pmc_intr >> 20) & 1);
    begin("greg-ptimer-intr-en", src);
    wr32(n, 0x9140, 0);
    const u32 masked = rd32(n, 0x100);
    wr32(n, 0x9140, 1);
    verdict(n, "greg-ptimer-intr-en", !((masked >> 20) & 1), "PMC INTR bit 20 with PTIMER INTR_EN 0", 0,
            (masked >> 20) & 1);
    /* INTA from the pending alarm, with the CPU's interrupts off while it is driven */
    plat_cli();
    wr32(n, 0x140, 1);
    const u32 line_on = rd32(n, 0x160);
    wr32(n, 0x140, 0);
    const u32 line_off = rd32(n, 0x160);
    wr32(n, 0x140, pmc_en);
    plat_sti();
    begin("greg-pmc-intr-en-hardware", "envytools pmc.rst INTR_EN bit 0 HARDWARE and INTR_LINE_HOST");
    verdict(n, "greg-pmc-intr-en-hardware", !(line_on & 1) && (line_off & 1),
            "160h bit 0 with the alarm pending, INTR_EN 1 (bit 0) then 0 (bit 4); 0 = INTA driven", 0x10,
            (line_on & 1) | (line_off & 1) << 4);
    wr32(n, 0x9100, 1);
    const u32 cleared = rd32(n, 0x9100);
    begin("greg-ptimer-intr-w1c", src);
    verdict(n, "greg-ptimer-intr-w1c", !(cleared & 1), "INTR bit 0 after writing 1", 0, cleared & 1);

    /* PMC_ENABLE bit 16 (NV4 and later): no latch while clear, TIME keeps counting */
    if (n->chipset >= 4) {
        const u32 t0 = rd32(n, 0x9400);
        wr32(n, 0x9420, t0 + 0x4000);
        wr32(n, 0x200, pmc & ~0x10000u);
        u32       t     = rd32(n, 0x9400);
        const u32 start = plat_ms();
        while (t - t0 < 0x10000 && plat_ms() - start < 100)
            t = rd32(n, 0x9400);
        const u32 gated = rd32(n, 0x9100);
        wr32(n, 0x200, pmc);
        wr32(n, 0x9100, 1);
        nvr_logf("  PMC_ENABLE bit 16 clear: TIME_LOW %08x -> %08x past ALARM %08x, INTR %08x", t0, t, t0 + 0x4000,
                 gated);
        begin("greg-pmc-enable-ptimer", "nvidia-nv15-bus.md Engine enables: bit 16 gates the alarm latch");
        verdict(n, "greg-pmc-enable-ptimer", !(gated & 1) && t - t0 >= 0x10000,
                "INTR bit 0 (alarm passed, PTIMER disabled; TIME counting)", 0, gated & 1);
    }
    wr32(n, 0x9140, en);
    wr32(n, 0x9420, alarm);
    wr32(n, 0x9200, div);
    wr32(n, 0x9210, mul);
    wr32(n, 0x9100, 1);
}

/* ---- F5: PBUS and PMEDIA interrupts; PBUS009-PBUS012, PMC012 ---- */

/* envytools pbus.xml: INTR (1100h, write 1 to clear) and INTR_EN (1140h), bit 0 BUS_ERROR on every chip; NVIDIA's
   Linux 71.86 resource manager also enables and acknowledges bits 4 and 8 (the model keeps them on the NV10
   family). INTR & INTR_EN reaches PMC bit 28. No guest action raises a PBUS cause, so the routing is shown with the
   bits clear. 1104h/1144h (GPIO, nouveau gpio/nv10.c) are not modelled: logged. PMEDIA (envytools pmc.xml, PMC bit
   4): INTR 200100h is write-1-to-clear and INTR_EN 200140h keeps the bits NVIDIA's 45.23 media port code enables
   (0, 4, 8, 12). */
static void
case_pbus_pmedia(nvr *n)
{
    static const char *src = "envytools pbus.xml INTR/INTR_EN; 71.86 nv-kernel PBUS code (bits 4, 8)";
    const u32          en  = rd32(n, 0x1140);
    wr32(n, 0x1140, 0xffffffffu);
    const u32 all = rd32(n, 0x1140);
    wr32(n, 0x1140, en);
    nvr_logf("  PBUS INTR %08x INTR_EN %08x; INTR_EN after FFFFFFFFh %08x", rd32(n, 0x1100), en, all);
    begin("greg-pbus-intr-en", src);
    verdict(n, "greg-pbus-intr-en", all & 1, "INTR_EN bit 0 BUS_ERROR after writing FFFFFFFFh", 1, all & 1);
    if (is_celsius(n)) {
        begin("greg-pbus-intr-en-nv10", src);
        verdict(n, "greg-pbus-intr-en-nv10", (all & 0x111) == 0x111, "INTR_EN bits 0, 4, 8 (71.86)", 0x111, all & 0x111);
    }
    wr32(n, 0x1100, 0xffffffffu);
    const u32 intr = rd32(n, 0x1100), pmc = rd32(n, 0x100);
    begin("greg-pbus-intr-w1c", src);
    verdict(n, "greg-pbus-intr-w1c", intr == 0, "PBUS INTR after writing FFFFFFFFh (no cause pending)", 0, intr);
    begin("greg-pmc-intr-pbus", src);
    verdict(n, "greg-pmc-intr-pbus", !(pmc & 0x10000000u), "PMC INTR bit 28 with no PBUS cause", 0, pmc & 0x10000000u);
    if (is_celsius(n)) {
        const u32 g = rd32(n, 0x1144);
        wr32(n, 0x1144, 0xffffffffu);
        info(n, "greg-pbus-gpio-intr-en", "1144h after FFFFFFFFh (GPIO interrupts, not modelled)", rd32(n, 0x1144));
        wr32(n, 0x1144, g);
        info(n, "greg-pbus-gpio-intr", "1104h", rd32(n, 0x1104));
    }

    static const char *msrc = "envytools pmc.xml PMEDIA (PMC bit 4); 45.23 media port code INTR/INTR_EN";
    const u32          men  = rd32(n, 0x200140);
    wr32(n, 0x200140, 0x1111);
    const u32 men_rb = rd32(n, 0x200140);
    wr32(n, 0x200100, 0xffffffffu);
    const u32 mintr = rd32(n, 0x200100), mpmc = rd32(n, 0x100);
    wr32(n, 0x200140, men);
    begin("greg-pmedia-intr-en", msrc);
    verdict(n, "greg-pmedia-intr-en", men_rb == 0x1111, "PMEDIA INTR_EN after writing 1111h", 0x1111, men_rb);
    begin("greg-pmedia-intr-w1c", msrc);
    verdict(n, "greg-pmedia-intr-w1c", mintr == 0 && !(mpmc & 0x10), "PMEDIA INTR after FFFFFFFFh, PMC bit 4", 0,
            mintr | (mpmc & 0x10));
}

/* ---- PMC_ENABLE: PMC020 (in the display cases), PMC021, PMC022, PMC026 ---- */

/* envytools pmc.xml: ENABLE (200h) is read-write; clearing an engine's bit holds it in reset. What the reset leaves
   in each register is not documented (29.57 mcPowerChipSoftReset and NT4 nv3_mini stateMc only toggle the bits), so
   the state after a toggle is logged. Bit 20 (PFB) is not toggled: the board's memory sits behind it. */
static void
case_pmc_enable(nvr *n)
{
    static const char *id = "greg-pmc-enable-readback";
    begin(id, "envytools pmc.xml ENABLE: read-write engine bits");
    const u32 pmc = rd32(n, 0x200);
    wr32(n, 0x200, pmc & ~0x10u);
    const u32 off    = rd32(n, 0x200);
    const u32 pmedia = rd32(n, 0x200140);
    wr32(n, 0x200, pmc | 0x10u);
    const u32 on = rd32(n, 0x200);
    wr32(n, 0x200, pmc);
    nvr_logf("  ENABLE %08x; bit 4 cleared %08x, set %08x; PMEDIA INTR_EN while held %08x", pmc, off, on, pmedia);
    verdict(n, id, !(off & 0x10) && (on & 0x10), "ENABLE bit 4 (PMEDIA) cleared then set", 0x10, on & 0x10);
    /* PGRAPH state across its reset: INTR_EN */
    const u32 ien      = rd32(n, 0x400140);
    const u32 ien_mask = n->chipset == 3 ? 0x11111111u : is_tnt(n) ? 0x11311u
                                                                   : 0x1113711u;
    wr32(n, 0x400140, ien_mask);
    wr32(n, 0x200, pmc & ~0x1000u);
    const u32 held = rd32(n, 0x400140);
    wr32(n, 0x400140, 0x1);
    const u32 held_write = rd32(n, 0x400140);
    wr32(n, 0x200, pmc);
    const u32 after = rd32(n, 0x400140);
    wr32(n, 0x400140, ien);
    nvr_logf("  PGRAPH INTR_EN %08x; with ENABLE bit 12 clear: reads %08x, after writing 1 %08x; after the bit is set "
             "again %08x",
             ien_mask, held, held_write, after);
    info(n, "greg-pmc-enable-pgraph-reset", "PGRAPH INTR_EN after an ENABLE bit 12 toggle (reset values undocumented)",
         after);
    info(n, "greg-pmc-enable-pgraph-held", "PGRAPH INTR_EN write while ENABLE bit 12 is clear", held_write);
}

/* ---- PCI: PCI001-PCI011, PCI017 ---- */

/* The PCI header through the sysfs config file (plat_cfg_*): COMMAND bit 0 I/O decodes the VGA ports, bit 1 memory
   decodes BAR0 (PCI 2.2; nvidia-nv15-bus.md "Header and NVIDIA registers"); BAR sizes by writing all ones (BAR0 16
   MiB; BAR1 16 MiB on NV3/NV4, 32 MiB on NV5, 128 MiB on NV10/NV15; the ROM BAR 32 KiB on NV3/NV4, 64 KiB later).
   40h is a writable alias of the subsystem ID at 2Ch (envytools pci.xml SUBSYSTEM_ID_WR). */
static void
case_pci(nvr *n)
{
    static const char *src = "PCI 2.2 header; nvidia-nv15-bus.md Header and NVIDIA registers; envytools pci.xml";
    const u32          cmd = plat_cfg_rd(4, 2);
    if (cmd == 0xffffffffu) {
        skip(n, "greg-pci", "no configuration space access");
        return;
    }
    const u8 misc = plat_inb(0x3cc);
    plat_cfg_wr(4, cmd & ~1u, 2);
    const u8 misc_off = plat_inb(0x3cc);
    plat_cfg_wr(4, cmd, 2);
    const u8 misc_on = plat_inb(0x3cc);
    nvr_logf("  COMMAND %04x; port 3CCh %02x, with I/O decode off %02x, back on %02x", cmd, misc, misc_off, misc_on);
    begin("greg-pci-command-io", src);
    verdict(n, "greg-pci-command-io", misc_off == 0xff && misc_on == misc, "3CCh with COMMAND bit 0 clear (no decode)",
            0xff, misc_off);
    plat_cfg_wr(4, cmd & ~2u, 2);
    const u32 boot_off = rd32(n, 0);
    plat_cfg_wr(4, cmd, 2);
    const u32 boot_on = rd32(n, 0);
    begin("greg-pci-command-memory", src);
    verdict(n, "greg-pci-command-memory", boot_off == 0xffffffffu && boot_on == n->boot0,
            "BOOT_0 through BAR0 with COMMAND bit 1 clear", 0xffffffffu, boot_off);
    plat_cfg_wr(4, cmd ^ 4u, 2);
    const u32 bm = plat_cfg_rd(4, 2);
    plat_cfg_wr(4, cmd, 2);
    begin("greg-pci-command-master", src);
    verdict(n, "greg-pci-command-master", (bm & 4) == ((cmd ^ 4u) & 4), "COMMAND bit 2 toggled", (cmd ^ 4u) & 4, bm & 4);
    if (n->chipset == 3) {
        plat_cfg_wr(4, cmd ^ 0x20u, 2);
        const u32 snoop = plat_cfg_rd(4, 2);
        plat_cfg_wr(4, cmd, 2);
        begin("greg-pci-command-snoop", src);
        verdict(n, "greg-pci-command-snoop", (snoop & 0x20) == ((cmd ^ 0x20u) & 0x20), "COMMAND bit 5 toggled",
                (cmd ^ 0x20u) & 0x20, snoop & 0x20);
    }

    /* BAR sizing with decode off, as the kernel does it */
    static const u32 bar_reg[3] = { 0x10, 0x14, 0x30 };
    u32              size[3];
    plat_cfg_wr(4, cmd & ~3u, 2);
    for (unsigned i = 0; i < 3; i++) {
        const u32 old = plat_cfg_rd(bar_reg[i], 4);
        plat_cfg_wr(bar_reg[i], i == 2 ? 0xfffffffeu : 0xffffffffu, 4);
        size[i] = plat_cfg_rd(bar_reg[i], 4);
        plat_cfg_wr(bar_reg[i], old, 4);
    }
    plat_cfg_wr(4, cmd, 2);
    const u32 bar1_want = n->chipset <= 4 ? 0xff000008u : n->chipset == 5 ? 0xfe000008u
                                                                          : 0xf8000008u;
    const u32 rom_want  = n->chipset <= 4 ? 0xffff8000u : 0xffff0000u;
    nvr_logf("  sized: BAR0 %08x BAR1 %08x ROM %08x; BOOT_0 after %08x", size[0], size[1], size[2], rd32(n, 0));
    begin("greg-pci-bar0-size", src);
    verdict(n, "greg-pci-bar0-size", size[0] == 0xff000000u, "BAR0 after writing FFFFFFFFh (16 MiB, memory)",
            0xff000000u, size[0]);
    begin("greg-pci-bar1-size", src);
    verdict(n, "greg-pci-bar1-size", size[1] == bar1_want, "BAR1 after writing FFFFFFFFh", bar1_want, size[1]);
    begin("greg-pci-rom-size", src);
    verdict(n, "greg-pci-rom-size", (size[2] & ~1u) == rom_want, "ROM BAR after writing FFFFFFFEh", rom_want,
            size[2] & ~1u);

    /* 40h: the subsystem ID alias */
    const u32 sub = plat_cfg_rd(0x2c, 4), alias = plat_cfg_rd(0x40, 4);
    plat_cfg_wr(0x40, 0x5a5a1234u, 4);
    const u32 sub_new = plat_cfg_rd(0x2c, 4);
    plat_cfg_wr(0x40, sub, 4);
    nvr_logf("  2Ch %08x, 40h %08x; 2Ch after writing 5A5A1234h to 40h: %08x; put back: %08x", sub, alias, sub_new,
             plat_cfg_rd(0x2c, 4));
    begin("greg-pci-subsystem-alias", "envytools pci.xml SUBSYSTEM_ID_WR (40h) sets SUBSYSTEM_ID (2Ch)");
    verdict(n, "greg-pci-subsystem-alias", sub_new == 0x5a5a1234u, "2Ch after writing 40h", 0x5a5a1234u, sub_new);

    const u32 status = plat_cfg_rd(6, 2);
    u32       caps   = 0;
    if (status & 0x10)
        for (u32 p = plat_cfg_rd(0x34, 1) & 0xfc, k = 0; p && k < 8; p = plat_cfg_rd(p + 1, 1) & 0xfc, k++)
            caps = caps << 8 | plat_cfg_rd(p, 1);
    info(n, "greg-pci-capabilities", "capability IDs in list order (01h PM, 02h AGP), STATUS bit 4 gates the list",
         caps);
}

/* ---- PRAMIN and PROM: PRI002, PRI006, PRI010, VGA048, VGA049 ---- */

/* NV3 (NT4 nv3_mini NVIsPresent, envytools bars.rst): PROM at BAR0 110000h holds the ROM, its 32 KiB repeated over
   the 64 KiB block; instance memory is reached at BAR1 C00000h. NV4 and later (envytools prma.rst): CR38 selects
   what ports 3D0h-3D3h reach, 1 the signature 2B16D065h, 3 the address, 5 a read and 7 a write of BAR0 (address
   bit 24 clear) or VRAM. */
static void
case_pramin(nvr *n)
{
    if (n->chipset == 3) {
        begin("greg-prom-nv3", "NT4 nv3_mini NVIsPresent: PROM 110000h holds the 32 KiB ROM, repeated");
        const u32 sig = rd8(n, 0x110000) | (u32) rd8(n, 0x110001) << 8;
        const u32 a = rd32(n, 0x110100), b = rd32(n, 0x118100);
        nvr_logf("  PROM %04x; 110100h %08x, 118100h %08x", sig, a, b);
        verdict(n, "greg-prom-nv3", sig == 0xaa55 && a == b, "55AAh signature and the image repeated at +8000h",
                0xaa55, sig);
        begin("greg-ramin-bar1-nv3", "envytools bars.rst: NV3 BAR1 C00000h-FFFFFFh is RAMIN");
        if (!n->bar1) {
            skip(n, "greg-ramin-bar1-nv3", "BAR1 not mapped");
            return;
        }
        const u32 off = 0x7ff0, old = ramin3_rd(n, off), vold = vrd32(n, off);
        ramin3_wr(n, off, 0x5aa5c33cu);
        const u32 got = ramin3_rd(n, off), vram = vrd32(n, off);
        ramin3_wr(n, off, old);
        nvr_logf("  RAMIN %x %08x -> %08x; VRAM %x before %08x after %08x", off, old, got, off, vold, vram);
        verdict(n, "greg-ramin-bar1-nv3", got == 0x5aa5c33cu && vram == vold,
                "RAMIN word through BAR1 C00000h (VRAM at the same offset untouched)", 0x5aa5c33cu, got);
        return;
    }
    static const char *src  = "envytools prma.rst: CR38 1 signature, 3 address, 5 read, 7 write over ports 3D0h-3D3h";
    const u8           lock = crtc_rd(0x1f), cr38 = (crtc_wr(0x1f, 0x57), crtc_rd(0x38));
    crtc_wr(0x38, 1);
    const u32 sig = plat_inl(0x3d0);
    crtc_wr(0x38, 3);
    plat_outl(0x3d0, 0x000000);
    crtc_wr(0x38, 5);
    const u32 boot = plat_inl(0x3d0);
    crtc_wr(0x38, 3);
    plat_outl(0x3d0, 0x400140);
    const u32 ien = rd32(n, 0x400140);
    crtc_wr(0x38, 7);
    plat_outl(0x3d0, ien ^ 0x1u);
    const u32 written = rd32(n, 0x400140);
    wr32(n, 0x400140, ien);
    crtc_wr(0x38, cr38);
    /* 45.23's RestoreLock: a read of 0 means 99h, 1 means 75h, 3 means 57h, others pass through */
    crtc_wr(0x1f, lock == 0 ? 0x99 : lock == 1 ? 0x75
                : lock == 3                    ? 0x57
                                               : lock);
    nvr_logf("  CR38 %02x: signature %08x, BOOT_0 %08x (BAR0 %08x); write to 400140h: %08x -> %08x", cr38, sig, boot,
             n->boot0, ien, written);
    begin("greg-rma-signature", src);
    verdict(n, "greg-rma-signature", sig == 0x2b16d065u, "3D0h with CR38 1", 0x2b16d065u, sig);
    begin("greg-rma-read", src);
    verdict(n, "greg-rma-read", boot == n->boot0, "BOOT_0 read through RMA", n->boot0, boot);
    begin("greg-rma-write", src);
    verdict(n, "greg-rma-write", written == (ien ^ 1u), "PGRAPH INTR_EN written through RMA", ien ^ 1u, written);
}

/* ---- the RIVA 128: PBUS016, PRI005, N3M003 ---- */

/* PBUS016, nvidia-nv15-bus.md "PBUS: bus interface": BAR0 1800h-18FFh reads PCI configuration space and its writes
   go through. Each dword is read both ways; then 40h, the subsystem ID alias (envytools pci.xml SUBSYSTEM_ID_WR,
   greg-pci-subsystem-alias), written through 1840h must show at 2Ch in both. */
static void
case_nv3_pci_mirror(nvr *n)
{
    static const char *id = "greg-nv3-pci-mirror";
    begin(id, "nvidia-nv15-bus.md PBUS: 1800h-18FFh mirror configuration space; envytools pci.xml SUBSYSTEM_ID_WR");
    u32 differ = 0;
    for (u32 o = 0; o < 0x100; o += 4) {
        const u32 cfg = plat_cfg_rd(o, 4), mirror = rd32(n, 0x1800 + o);
        if (cfg != mirror) {
            differ++;
            nvr_logf("  %02xh: configuration %08x, BAR0 %04xh %08x", o, cfg, 0x1800 + o, mirror);
        }
    }
    const u32 sub = plat_cfg_rd(0x2c, 4);
    wr32(n, 0x1840, 0x5a5a1234u);
    const u32 sub_cfg = plat_cfg_rd(0x2c, 4), sub_mirror = rd32(n, 0x182c);
    wr32(n, 0x1840, sub);
    nvr_logf("  %u of 64 dwords differ; 2Ch %08x; after 5A5A1234h to 1840h: configuration %08x, 182Ch %08x; put back "
             "%08x",
             differ, sub, sub_cfg, sub_mirror, plat_cfg_rd(0x2c, 4));
    verdict(n, id, differ == 0 && sub_cfg == 0x5a5a1234u && sub_mirror == 0x5a5a1234u,
            "dwords that differ (0), then 2Ch after a write to 1840h", 0x5a5a1234u, differ ? differ : sub_cfg);
}

/* PRI005, nvidia-nv15-bus.md "PRAMIN and the VRAM address rule": instance memory offset o is VRAM o XOR (size - 16),
   16-byte blocks counted from the top, each keeping its byte order. The size is PFB_BOOT_0's RAM_AMOUNT
   (nvidia-nv3.md: the ELSA BIOS writes 2 for 4 MB; riva_hw.c reads 1 as 2 MB, 0 and 3 as 8 MB). A word and a byte
   written through BAR1 C00000h must show at their VRAM addresses through BAR1 0. */
static void
case_nv3_ramin_rule(nvr *n)
{
    static const char *id = "greg-nv3-ramin-rule";
    begin(id, "nvidia-nv15-bus.md PRAMIN and the VRAM address rule; nvidia-nv3.md PFB_BOOT_0");
    if (!n->bar1) {
        skip(n, id, "BAR1 not mapped");
        return;
    }
    static const u32 sizes[4] = { 8u << 20, 2u << 20, 4u << 20, 8u << 20 };
    const u32        boot = rd32(n, 0x100000), size = sizes[boot & 3], mask = size - 16;
    const u32        o = 0x7f24, keep = ramin3_rd(n, o);
    ramin3_wr(n, o, 0xc35a7e81u);
    const u32 word = vrd32(n, o ^ mask);
    ramin3_wr(n, o, keep);
    const u32 b                 = 0x19;
    const u8  keep_byte         = n->bar1[NV3_BAR1_RAMIN + b];
    n->bar1[NV3_BAR1_RAMIN + b] = 0x6c;
    const u8 byte               = n->bar1[b ^ mask];
    n->bar1[NV3_BAR1_RAMIN + b] = keep_byte;
    nvr_logf("  PFB_BOOT_0 %08x: %u MiB; RAMIN %x -> VRAM %x reads %08x; RAMIN %x -> VRAM %x reads %02x", boot,
             size >> 20, o, o ^ mask, word, b, b ^ mask, byte);
    verdict(n, id, word == 0xc35a7e81u && byte == 0x6c, "a RAMIN word and byte at VRAM offset XOR (size - 16)",
            0xc35a7e81u, word);
}

/* N3M003: PRM (4000h-4FFFh). nvidia-nv3.md: envytools lists it as UNK004000 and nv3_mini reaches none of it; the
   model keeps what is written. Each word takes a pattern and is read back, then put back; PMC INTR must not move. */
static void
case_nv3_prm(nvr *n)
{
    static const char *id = "greg-nv3-prm";
    static u32         keep[0x1000 / 4];
    begin(id, "nvidia-nv3.md PRM: kept as written (envytools UNK004000; no driver reaches it)");
    const u32 intr = rd32(n, 0x100);
    for (u32 i = 0; i < 0x400; i++)
        keep[i] = rd32(n, 0x4000 + 4 * i);
    for (u32 i = 0; i < 0x400; i++)
        wr32(n, 0x4000 + 4 * i, 0x9e3779b9u * (i + 1));
    u32 differ = 0;
    for (u32 i = 0; i < 0x400; i++)
        if (rd32(n, 0x4000 + 4 * i) != 0x9e3779b9u * (i + 1))
            differ++;
    const u32 intr_after = rd32(n, 0x100);
    for (u32 i = 0; i < 0x400; i++)
        wr32(n, 0x4000 + 4 * i, keep[i]);
    nvr_logf("  4000h as found %08x, 4FFCh %08x; %u of 1024 words differ; PMC INTR %08x, after %08x", keep[0],
             keep[0x3ff], differ, intr, intr_after);
    verdict(n, id, differ == 0 && intr_after == intr, "words that differ from what was written (PMC INTR unchanged)", 0,
            differ);
}

/* ---- PEX001: the straps ---- */

/* nvidia-nv15-bus.md "PEXTDEV: straps" and the chip docs: the boards' straps (RIVA 128 52h, TNT 5BFh, TNT2 D783h,
   GeForce 256 and GeForce2 GTS 0), the PCI or AGP bus type, crystal and memory width envytools pstraps.xml decodes. */
static void
case_straps(nvr *n)
{
    static const char *src  = "nvidia-nv15-bus.md PEXTDEV: straps; envytools pstraps.rst";
    const u32          want = n->chipset == 3 ? 0x52 : n->chipset == 4 ? 0x5bf
                 : n->chipset == 5                                     ? 0xd783
                                                                       : 0;
    const u32          got  = rd32(n, 0x101000);
    begin("greg-pextdev-straps", src);
    verdict(n, "greg-pextdev-straps", (got & 0x7fffffffu) == want,
            "STRAPS (101000h) bits 30:0 of the emulated board (bit 31: POST froze them)", want, got);
    if (n->chipset == 3)
        return;
    /* envytools pstraps.rst: bit 31 set overrides the straps with bits 30:0; clear returns to the sampled straps */
    const u32 flipped = want ^ 0xc00u;
    wr32(n, 0x101000, flipped | 0x80000000u);
    const u32 over = rd32(n, 0x101000);
    wr32(n, 0x101000, flipped);
    const u32 back = rd32(n, 0x101000);
    wr32(n, 0x101000, got);
    nvr_logf("  STRAPS %08x; after %08x %08x, after %08x %08x; restored %08x", got, flipped | 0x80000000u, over,
             flipped, back, rd32(n, 0x101000));
    begin("greg-pextdev-override", src);
    verdict(n, "greg-pextdev-override", over == (flipped | 0x80000000u) && back == want,
            "STRAPS after an override write, then after a write with bit 31 clear", want, back);
}

/* ---- F6: PFB registers; PFB003, PFB021 (the overlap in nvreg.c's tiling case) ---- */

/* NVIDIA's 6.50 driver (nvHalMcPower_NV10) saves 100228h, ORs in FFE0h before a power change and writes the saved
   value back after; it saves and restores DEBUG_0, CFG0/1, the timings and the DRAM mode registers, so those keep
   what is written, and the values POST left (the ROM's memory table) read back. NV4's and NV5's SCRAMBLE table
   (100400h-10041Ch) is write-only (envytools nv3_pfb.xml): POST writes it and it reads 0. The NV10 family's PFB
   BOOT_0 is read-only and reads 1Ch (nvidia-nv15-bus.md). */
static void
case_pfb(nvr *n)
{
    static const char *src    = "6.50 nvHalMcPower_NV04/NV10 save and restore; envytools nv3_pfb.xml and nv10_pfb.xml";
    static const u32   regs[] = { 0x100080, 0x100200, 0x100204, 0x100220, 0x100224, 0x100228, 0x1002c0, 0x1002c4,
                                  0x100300 };
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i += 3)
        nvr_logf("  %06x %08x  %06x %08x  %06x %08x", regs[i], rd32(n, regs[i]), regs[i + 1], rd32(n, regs[i + 1]),
                 regs[i + 2], rd32(n, regs[i + 2]));
    if (is_celsius(n)) {
        /* The boards' POST writes DEBUG_0 from the init script: 00020002h on the AGP-V7700, 0 on the AGP-V6600
           (ZM_REG 100080h), so the case writes the GeForce2's value and puts the POST value back. */
        const u32 d0 = rd32(n, 0x100080);
        wr32(n, 0x100080, 0x00020002u);
        const u32 d0_set = rd32(n, 0x100080);
        wr32(n, 0x100080, d0);
        const u32 d0_back = rd32(n, 0x100080);
        nvr_logf("  DEBUG_0 %08x, after writing 00020002h %08x, put back %08x", d0, d0_set, d0_back);
        begin("greg-pfb-debug0-post", src);
        verdict(n, "greg-pfb-debug0-post", d0_set == 0x00020002u && d0_back == d0,
                "DEBUG_0 after writing 00020002h (AGP-V7700 POST value), then the POST value put back", 0x00020002u,
                d0_set);
        const u32 t = rd32(n, 0x100228);
        wr32(n, 0x100228, t | 0xffe0u);
        const u32 set = rd32(n, 0x100228);
        wr32(n, 0x100228, t);
        const u32 back = rd32(n, 0x100228);
        nvr_logf("  100228h %08x, |FFE0h %08x, put back %08x", t, set, back);
        begin("greg-pfb-timing-rmw", src);
        verdict(n, "greg-pfb-timing-rmw", set == (t | 0xffe0u) && back == t, "100228h after OR-ing FFE0h (6.50)",
                t | 0xffe0u, set);
        begin("greg-pfb-mode-post", src);
        verdict(n, "greg-pfb-mode-post", rd32(n, 0x1002c0) != 0, "1002C0h as POST left it (nonzero)", 1,
                rd32(n, 0x1002c0) != 0);
        const u32 boot = rd32(n, 0x100000);
        wr32(n, 0x100000, 0);
        const u32 boot_rb = rd32(n, 0x100000);
        wr32(n, 0x100000, boot);
        begin("greg-pfb-boot0-nv10", "nvidia-nv15-bus.md PFB: BOOT_0 read-only, 1Ch");
        verdict(n, "greg-pfb-boot0-nv10", boot == 0x1c && boot_rb == 0x1c, "PFB BOOT_0 before and after writing 0",
                0x1c, boot_rb);
    } else if (is_tnt(n)) {
        u32 any = 0;
        for (u32 o = 0; o < 0x20; o += 4)
            any |= rd32(n, 0x100400 + o);
        begin("greg-pfb-scramble", src);
        verdict(n, "greg-pfb-scramble", any == 0, "SCRAMBLE 100400h-10041Ch (written by POST, write-only)", 0, any);
    }
}

void
nvr_run_bus(nvr *n)
{
    case_boot0(n);
    case_ptimer(n);
    case_pbus_pmedia(n);
    case_pmc_enable(n);
    case_pci(n);
    case_pramin(n);
    case_straps(n);
    case_pfb(n);
    if (n->chipset == 3) {
        case_nv3_pci_mirror(n);
        case_nv3_ramin_rule(n);
        case_nv3_prm(n);
    }
}
