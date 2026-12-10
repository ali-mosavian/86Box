/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's display cases: the vertical blank interrupt (PCRTC on
 *          NV4 and later, PGRAPH on the RIVA 128), PCRTC START, CONFIG
 *          and the raster registers, the overlay's buffer interrupts
 *          (PVIDEO on the NV10 family, PRAMDAC on NV3 to NV5), the cursor
 *          address and sync registers, and the VGA registers NVIDIA's
 *          chips extend: locks, the attribute flip-flop, banks, the port
 *          and memory aliases in BAR0, the second DDC bus; on the RIVA
 *          128 also BAR1 against the banked window and the standard
 *          registers' read-back. They cover the pcrtc, pvideo, cursor and
 *          vga rows of tests/video/guest/nvidia/nvidia-matrix.tsv that
 *          greg owns (row ids in each case's comment). Called from
 *          nvr_run_registers (nvreg.c) with no driver bound, over the
 *          console's VGA text mode; each case puts back what it changes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

/* Waits until the display is active (3DAh bits 0 and 3 clear), bounded by a count of port reads. */
static int
wait_active(void)
{
    for (u32 i = 0; i < 5000000; i++)
        if (!(plat_inb(0x3da) & 9))
            return 1;
    return 0;
}

static void
unlock_ext(nvr *n)
{
    if (n->chipset == 3)
        seq_wr(0x06, 0x57);
    else
        crtc_wr(0x1f, 0x57);
}

/* ---- the vertical blank: PCR001-PCR004, PMC010, PMC011, PMC025 ---- */

/* nvidia-nv15-bus.md "Interrupts" and nvidia-nv15-display.md: on NV4 and later PCRTC INTR_0 (600100h) bit 0 sets at
   each vertical blank and writing 1 clears it, INTR_EN_0 (600140h) bit 0 routes it to PMC bit 24, and PMC_ENABLE bit
   24 gates the latch (29.57 dacService). The RIVA 128 has no PCRTC: PGRAPH INTR (400100h) bit 8 is its vertical
   blank, enabled by 400140h bit 8 onto PMC bit 24 (envytools pmc.xml; NT4 nv3_mini VBlank). */
static void
case_vblank(nvr *n)
{
    static const char *src      = "nvidia-nv15-bus.md Interrupts; 29.57 dacService; NT4 nv3_mini VBlank; envytools pmc.xml";
    const u32          intr_reg = n->chipset == 3 ? 0x400100 : 0x600100, en_reg = n->chipset == 3 ? 0x400140 : 0x600140;
    const u32          bit = n->chipset == 3 ? 0x100 : 1;
    const u32          en = rd32(n, en_reg), pmc = rd32(n, 0x200);
    /* The bit sets where the blank starts, lines before the retrace (3DAh bit 3) wait_retraces sees: a clear in
       between would take that frame's bit and leave the wait none. So the clear happens in the active display. */
    wait_active();
    wr32(n, en_reg, en & ~bit);
    wr32(n, intr_reg, bit);
    const u32 before  = rd32(n, intr_reg) & bit;
    const u32 raster0 = n->chipset == 3 ? 0 : rd32(n, 0x600808);
    wait_retraces(1);
    const u32 latched = rd32(n, intr_reg) & bit, pmc_masked = rd32(n, 0x100) & 0x01000000u;
    nvr_logf("  ENABLE %08x; RASTER %08x before the wait, %08x after", pmc, raster0,
             n->chipset == 3 ? 0 : rd32(n, 0x600808));
    wr32(n, en_reg, en | bit);
    const u32 pmc_routed = rd32(n, 0x100) & 0x01000000u;
    wr32(n, en_reg, en & ~bit);
    wr32(n, intr_reg, bit);
    const u32 cleared = rd32(n, intr_reg) & bit;
    nvr_logf("  INTR bit: after clearing %x, after a retrace %x (PMC bit 24 masked %x, enabled %x), cleared again %x",
             before, latched, pmc_masked, pmc_routed, cleared);
    begin("greg-vblank-intr", src);
    verdict(n, "greg-vblank-intr", latched == bit && cleared == 0, "vertical blank INTR bit after a retrace", bit,
            latched);
    begin("greg-vblank-pmc", src);
    verdict(n, "greg-vblank-pmc", !pmc_masked && pmc_routed, "PMC INTR bit 24: masked, then enabled", 0x01000000u,
            pmc_routed | (pmc_masked ? 1 : 0));
    if (n->chipset >= 4) {
        wr32(n, 0x200, pmc & ~0x01000000u);
        wr32(n, intr_reg, bit);
        wait_retraces(2);
        const u32 gated = rd32(n, intr_reg) & bit;
        wr32(n, 0x200, pmc);
        begin("greg-pmc-enable-pcrtc", src);
        verdict(n, "greg-pmc-enable-pcrtc", gated == 0, "INTR_0 bit 0 over two retraces with ENABLE bit 24 clear", 0,
                gated);
    }
    wr32(n, intr_reg, bit);
    wr32(n, en_reg, en);
}

/* ---- PCRTC: PCR005, PCR007, PCR009, PCR013 ---- */

/* nvidia-nv15-display.md "PCRTC registers": START (600800h) keeps a dword-aligned VRAM offset; CONFIG (600804h) bits
   0-1 on the NV10 family and 0-2 on NV4/NV5 (NVIDIA's TNT drivers write 2 there); RASTER (600808h) bits 10:0 the
   scanline and bit 16 in vertical blank (45.23 masks 7FFh and waits on bit 16); 600868h bits 15:0 the scanline and
   31:16 the horizontal position (nouveau nv04 disp scanoutpos). */
static void
case_pcrtc(nvr *n)
{
    static const char *src = "nvidia-nv15-display.md PCRTC registers; 45.23 RASTER use; nouveau nv04 scanoutpos";
    if (n->chipset == 3)
        return;
    rb_check(n, "greg-pcrtc-start", src, 0x600800, 0x00012347u, 0xffffffffu, 0x00012344u);
    const u32 cfg = rd32(n, 0x600804);
    wr32(n, 0x600804, 7);
    const u32 cfg_rb = rd32(n, 0x600804);
    wr32(n, 0x600804, cfg);
    begin("greg-pcrtc-config", src);
    const u32 cfg_want = is_tnt(n) ? 7 : 3;
    verdict(n, "greg-pcrtc-config", (cfg_rb & cfg_want) == cfg_want, "CONFIG after writing 7", cfg_want, cfg_rb);
    wait_retraces(1);
    const u32 in_blank = rd32(n, 0x600808), pos_blank = rd32(n, 0x600868);
    const int active    = wait_active();
    const u32 in_active = rd32(n, 0x600808), pos_active = rd32(n, 0x600868), in_active2 = rd32(n, 0x600808);
    const u32 vde = (crtc_rd(0x12) | (crtc_rd(0x07) & 2) << 7 | (crtc_rd(0x07) & 0x40) << 3) + 1;
    nvr_logf("  RASTER in retrace %08x, active %08x (%d) then %08x; 600868h %08x, %08x; display end line %u", in_blank,
             in_active, active, in_active2, pos_blank, pos_active, vde);
    begin("greg-pcrtc-raster", src);
    verdict(n, "greg-pcrtc-raster", (in_blank & 0x10000) && (in_blank & 0x7ff) >= vde && !(in_active & 0x10000) && (in_active & 0x7ff) < vde,
            "RASTER bit 16 and line: in retrace, then while displaying", 0x10000, in_blank & 0x10000);
    begin("greg-pcrtc-raster-position", "nouveau nv04 disp scanoutpos: 600868h bits 15:0 the scanline");
    const u32 line = pos_active & 0xffff, lo = in_active & 0x7ff, hi = in_active2 & 0x7ff;
    verdict(n, "greg-pcrtc-raster-position", line >= lo && line <= hi + 1 && line < vde,
            "600868h scanline between two RASTER reads", lo, line);
}

/* ---- the overlay's interrupts: PVI001, PVI002, PVI027, PMC020 (NV10 family); PVI028, PVI029 (NV3-NV5) ---- */

/* NV10 family (nvidia-nv15-display.md, xf86-video-nv NV10PutOverlayImage): a buffer set in BUFFER (8700h) is shown
   from the next frame and handed back at the vertical blank after it, setting INTR (8100h) bit 0 or 4, which INTR_EN
   (8140h) routes to PMC bit 16 and writing 1 clears; PMC_ENABLE bit 28 holds PVIDEO in reset, so nothing is shown
   and its registers return to their reset values. NV3 to NV5 (the model's reading of the RIVA 128 and TNT
   overlay): with the overlay on and a buffer handed over (SU_STATE equal to OE_STATE), the engine shows it for a
   frame and hands it back, setting PRAMDAC VIDEO_INTR (680100h) bit 0, which 680140h routes to PMC bit 16. */
static void
case_overlay(nvr *n)
{
    static const char *src = "nvidia-nv15-display.md overlay; xf86-video-nv NV10PutOverlayImage; 29.57 videoService";
    const u32          pmc = rd32(n, 0x200);
    if (is_celsius(n)) {
        static const u32 setup[][2] = {
            { 0x8900, 0              },
            { 0x8908, 0              },
            { 0x8920, 0x400000       },
            { 0x8928, 16u << 16 | 16 },
            { 0x8930, 0              },
            { 0x8938, 1u << 20       },
            { 0x8940, 1u << 20       },
            { 0x8948, 0              },
            { 0x8950, 16u << 16 | 16 },
            { 0x8958, 0x10000 | 32   },
        };
        const u32 en = rd32(n, 0x8140);
        wr32(n, 0x200, pmc | 0x10000000u); /* PVIDEO out of reset, as the drivers' overlay setup leaves it */
        wr32(n, 0x8704, 0);
        wr32(n, 0x8100, 0x11);
        for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); i++)
            wr32(n, setup[i][0], setup[i][0] == 0x8908 ? n->vram - 1 : setup[i][1]);
        wr32(n, 0x8140, 0x11);
        wr32(n, 0x8700, 1);
        wait_retraces(3);
        const u32 intr = rd32(n, 0x8100), pmc_intr = rd32(n, 0x100);
        wr32(n, 0x8100, 0x11);
        const u32 cleared = rd32(n, 0x8100);
        wr32(n, 0x8704, 1);
        wait_retraces(1);
        wr32(n, 0x8100, 0x11);
        nvr_logf("  BUFFER 0 set: INTR %08x, PMC INTR %08x; after writing 11h %08x", intr, pmc_intr, cleared);
        begin("greg-pvideo-intr", src);
        verdict(n, "greg-pvideo-intr", (intr & 1) && cleared == 0, "INTR bit 0 three retraces after BUFFER 1", 1,
                intr & 1);
        begin("greg-pvideo-pmc", src);
        verdict(n, "greg-pvideo-pmc", (pmc_intr >> 16) & 1, "PMC INTR bit 16 with INTR_EN 11h", 1, (pmc_intr >> 16) & 1);
        /* held in reset: clearing bit 28 resets PVIDEO, INTR_EN with it */
        wr32(n, 0x8140, 0x11);
        wr32(n, 0x200, pmc & ~0x10000000u);
        wr32(n, 0x8704, 0);
        wr32(n, 0x8700, 1);
        wait_retraces(3);
        const u32 held = rd32(n, 0x8100), held_en = rd32(n, 0x8140);
        wr32(n, 0x200, pmc | 0x10000000u);
        const u32 after_en = rd32(n, 0x8140);
        nvr_logf("  ENABLE bit 28 clear: INTR %08x INTR_EN %08x; set again: INTR_EN %08x", held, held_en, after_en);
        begin("greg-pmc-enable-pvideo", src);
        verdict(n, "greg-pmc-enable-pvideo", held == 0 && after_en == 0,
                "INTR with PVIDEO held in reset, and INTR_EN after it", 0, held | after_en);
        wr32(n, 0x8704, 1);
        wr32(n, 0x8100, 0x11);
        wr32(n, 0x8140, en);
        wr32(n, 0x200, pmc);
        return;
    }
    static const u32 regs[] = { 0x680200, 0x680214, 0x680218, 0x68020c, 0x680210, 0x680230, 0x680234, 0x680228,
                                0x680244 };
    u32              saved[sizeof(regs) / sizeof(regs[0])];
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        saved[i] = rd32(n, regs[i]);
    const u32 en = rd32(n, 0x680140);
    wr32(n, 0x680100, 1);
    wr32(n, 0x680140, 1);
    wr32(n, 0x680200, 0x08000800u);
    wr32(n, 0x68020c, 0x200000);
    wr32(n, 0x680210, 0x200000);
    wr32(n, 0x680214, 32);
    wr32(n, 0x680218, 32);
    wr32(n, 0x680230, 0);
    wr32(n, 0x680234, 16u << 16 | 16);
    const u32 oe = rd32(n, 0x680224);
    wr32(n, 0x680228, oe);
    wr32(n, 0x680244, 1);
    wait_retraces(3);
    const u32 intr = rd32(n, 0x680100), pmc_intr = rd32(n, 0x100), oe_after = rd32(n, 0x680224);
    wr32(n, 0x680244, 0);
    wr32(n, 0x680100, 1);
    const u32 cleared = rd32(n, 0x680100);
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++)
        wr32(n, regs[i], saved[i]);
    wr32(n, 0x680140, en);
    nvr_logf("  OE_STATE %08x -> %08x; VIDEO_INTR %08x, PMC INTR %08x; after writing 1 %08x", oe, oe_after, intr,
             pmc_intr, cleared);
    begin("greg-pramdac-video-intr", src);
    verdict(n, "greg-pramdac-video-intr", (intr & 1) && cleared == 0, "VIDEO_INTR bit 0 after a buffer was shown", 1,
            intr & 1);
    begin("greg-pramdac-video-pmc", src);
    verdict(n, "greg-pramdac-video-pmc", (pmc_intr >> 16) & 1, "PMC INTR bit 16 with VIDEO_INTR_EN 1", 1,
            (pmc_intr >> 16) & 1);
}

/* ---- the cursor: CUR009, CUR011, CUR016 ---- */

/* nvidia-nv15-display.md "Hardware cursor": a CR2F or CR30 write replaces PCRTC CURSOR (60080Ch) with the address
   CR2F/CR30/CR31 give, a CR31 write alone leaves it; CURSOR_CONFIG (600810h) bit 8 puts the image in VRAM (29.57
   nvHalDacProgramCursorImage_NV10 also uses instance memory); NV10_CURSYNC (680404h) bit 25 is read-write (nouveau
   and xf86-video-nv set it). */
static void
case_cursor(nvr *n)
{
    static const char *src = "nvidia-nv15-display.md Hardware cursor; xf86-video-nv nv_hw.c; nouveau";
    if (!is_celsius(n))
        return;
    unlock_ext(n);
    const u32 cur = rd32(n, 0x60080c);
    const u8  c2f = crtc_rd(0x2f), c30 = crtc_rd(0x30), c31 = crtc_rd(0x31);
    wr32(n, 0x60080c, 0x00123800u);
    const u32 direct = rd32(n, 0x60080c);
    crtc_wr(0x31, c31);
    const u32 after31 = rd32(n, 0x60080c);
    crtc_wr(0x30, c30);
    const u32 after30 = rd32(n, 0x60080c);
    const u32 want    = (u32) c2f << 24 | (u32) (c30 & 0x7f) << 17 | (u32) (c31 & 0xfc) << 9;
    wr32(n, 0x60080c, cur);
    nvr_logf("  CR2F %02x CR30 %02x CR31 %02x: 60080Ch written %08x, after CR31 %08x, after CR30 %08x (from the CRs "
             "%08x)",
             c2f, c30, c31, direct, after31, after30, want);
    begin("greg-cursor-address-crtc", src);
    verdict(n, "greg-cursor-address-crtc", direct == 0x00123800u && after31 == direct && after30 == want,
            "60080Ch after a CR31 write (kept) and a CR30 write (replaced)", want, after30);
    const u32 cfg = rd32(n, 0x600810);
    info(n, "greg-cursor-config", "CURSOR_CONFIG (bit 8: image in VRAM; instance memory not modelled)", cfg);
    rb_check(n, "greg-cursor-sync", src, 0x680404, rd32(n, 0x680404) | 0x02000000u, 0x02000000u, 0x02000000u);
}

/* ---- VGA: VGA004, VGA013, VGA014, VGA019-VGA025, VGA033, VGA035 (CR22, CR24, CR26), VGA044, VGA047, VGA049 ---- */

/* FreeVGA and the IBM VGA: CR11 bit 7 protects CR00-CR07 but CR07 bit 4; reading 3DAh resets the attribute
   flip-flop, so the next 3C0h write is an index; 3DAh bits 0 and 3 are set in vertical retrace. NVIDIA's extensions
   (nvidia-nv15-display.md "Lock", "Register table", "Ports and MMIO aliases"; envytools nv_vga.xml; 45.23
   ReadCRTCLock_NV04): CR1F 57h unlocks (reads 3), 75h unlocks for reading (1), 99h locks (0); CR24 bit 7 is the
   flip-flop and CR26 the attribute index; CR1D and CR1E bank writes and reads of the VGA window in 32 KiB units;
   the VGA ports at BAR0 0C03xxh (PRMVIO), 6013xxh (PRMCIO) and 6813xxh (PRMDIO), and the VGA window at BAR0 0A0000h
   (PRMFB on the RIVA 128, PRMVGA later). The RIVA 128 locks with SR06 (57h unlocks, reads 1; locked reads 0), which
   also hides ports 3D0h-3D3h. */
static void
case_vga(nvr *n)
{
    static const char *src = "FreeVGA; nvidia-nv15-display.md Lock, Register table, Ports and MMIO aliases";
    /* CR11 bit 7 */
    const u8 c11 = crtc_rd(0x11), c01 = crtc_rd(0x01), c07 = crtc_rd(0x07);
    crtc_wr(0x11, c11 | 0x80);
    crtc_wr(0x01, c01 ^ 1);
    crtc_wr(0x07, c07 ^ 0x11);
    const u8 p01 = crtc_rd(0x01), p07 = crtc_rd(0x07);
    crtc_wr(0x11, c11 & 0x7f);
    crtc_wr(0x01, c01);
    crtc_wr(0x07, c07);
    crtc_wr(0x11, c11);
    begin("greg-vga-cr11-protect", src);
    verdict(n, "greg-vga-cr11-protect", p01 == c01 && p07 == (c07 ^ 0x10),
            "CR01 and CR07 after writes with CR11 bit 7 (CR07 bit 4 only)", (u32) c01 << 8 | (c07 ^ 0x10),
            (u32) p01 << 8 | p07);
    info(n, "greg-vga-retrace-intr", "INP0 (3C2h) with CR11 bits 4/5 as found (vertical retrace interrupt not modelled)",
         plat_inb(0x3c2));

    /* 3DAh and the attribute flip-flop */
    wait_retraces(1);
    const u8 inp1 = plat_inb(0x3da);
    begin("greg-vga-inp1-retrace", src);
    verdict(n, "greg-vga-inp1-retrace", (inp1 & 9) == 9, "3DAh bits 0 and 3 in vertical retrace", 9, inp1 & 9);
    (void) plat_inb(0x3da);
    const u8 ff0 = n->chipset >= 4 ? crtc_rd(0x24) : 0;
    plat_outb(0x3c0, 0x31);
    const u8 ff1 = n->chipset >= 4 ? crtc_rd(0x24) : 0, arx = n->chipset >= 4 ? crtc_rd(0x26) : 0;
    (void) plat_inb(0x3da);
    plat_outb(0x3c0, 0x32);
    const u8 idx = plat_inb(0x3c0);
    (void) plat_inb(0x3da);
    plat_outb(0x3c0, 0x20);
    (void) plat_inb(0x3da);
    begin("greg-vga-flipflop-reset", src);
    verdict(n, "greg-vga-flipflop-reset", idx == 0x32, "3C0h index after 31h, a 3DAh read, then 32h", 0x32, idx);
    if (n->chipset >= 4) {
        unlock_ext(n);
        nvr_logf("  CR24 after a 3DAh read %02x, after an index write %02x; CR26 %02x", ff0, ff1, arx);
        begin("greg-vga-cr24-cr26", "envytools nv_vga.xml AR_STATE (CR24 bit 7) and ARX (CR26)");
        verdict(n, "greg-vga-cr24-cr26", !(ff0 & 0x80) && (ff1 & 0x80) && (arx & 0x3f) == 0x31,
                "CR24 bit 7 before and after an index write, CR26 index", 0x8031, (u32) (ff1 & 0x80) << 8 | (arx & 0x3f));
        // envytools nv_vga.xml names CR22 MEM_LATCH with no fields: what it returns is logged only.
        info(n, "greg-vga-cr22-latch", "CR22 (MEM_LATCH) as found", crtc_rd(0x22));
        /* the CR1F lock */
        const u8 lock = crtc_rd(0x1f);
        crtc_wr(0x1f, 0x57);
        const u8 l57 = crtc_rd(0x1f);
        crtc_wr(0x1f, 0x75);
        const u8 l75 = crtc_rd(0x1f);
        crtc_wr(0x1f, 0x99);
        const u8 l99 = crtc_rd(0x1f);
        crtc_wr(0x1f, 0x57);
        nvr_logf("  CR1F as found %02x; after 57h %02x, 75h %02x, 99h %02x", lock, l57, l75, l99);
        begin("greg-vga-cr1f-lock", "envytools nv_vga.xml; 45.23 ReadCRTCLock_NV04 (0 = 99h, 1 = 75h, 3 = 57h)");
        verdict(n, "greg-vga-cr1f-lock", l57 == 3 && l75 == 1 && l99 == 0, "CR1F after 57h, 75h, 99h", 0x030100,
                (u32) l57 << 16 | (u32) l75 << 8 | l99);
    } else {
        const u8 sr06 = seq_rd(0x06);
        seq_wr(0x06, 0x99);
        const u8 locked      = seq_rd(0x06);
        const u8 port_locked = plat_inb(0x3d0);
        seq_wr(0x06, 0x57);
        const u8 unlocked = seq_rd(0x06);
        const u8 c38      = crtc_rd(0x38);
        crtc_wr(0x38, 1);
        const u32 sig = plat_inl(0x3d0);
        crtc_wr(0x38, c38);
        if (sr06 != 1)
            seq_wr(0x06, sr06 ? sr06 : 0x99);
        nvr_logf("  SR06 as found %02x; locked %02x (port 3D0h %02x), unlocked %02x; RMA signature %08x", sr06, locked,
                 port_locked, unlocked, sig);
        begin("greg-vga-sr06-lock", "nvidia-nv3.md: SR06 57h unlocks, reads 1; locked reads 0");
        verdict(n, "greg-vga-sr06-lock", locked == 0 && unlocked == 1, "SR06 locked then unlocked", 1,
                (u32) locked << 4 | unlocked);
        begin("greg-rma-nv3", "envytools prma.rst and NV3 PCRTC: CR38 bit 0 enables RMA; 3D0h reads FFh while locked");
        verdict(n, "greg-rma-nv3", port_locked == 0xff && sig == 0x2b16d065u, "RMA signature (and FFh while locked)",
                0x2b16d065u, sig);
        unlock_ext(n);
        u32 line_blank, line_active;
        wait_retraces(1);
        line_blank = crtc_rd(0x34) | (u32) (crtc_rd(0x35) & 7) << 8;
        wait_active();
        line_active   = crtc_rd(0x34) | (u32) (crtc_rd(0x35) & 7) << 8;
        const u32 vde = (crtc_rd(0x12) | (crtc_rd(0x07) & 2) << 7 | (crtc_rd(0x07) & 0x40) << 3) + 1;
        if (sr06 != 1)
            seq_wr(0x06, sr06 ? sr06 : 0x99);
        nvr_logf("  CR34/CR35 line in retrace %u, while displaying %u; display end %u", line_blank, line_active, vde);
        begin("greg-vga-nv3-scanline", "nvidia-nv3.md: CR34/CR35 current scan line");
        verdict(n, "greg-vga-nv3-scanline", line_blank >= vde && line_active < vde, "scan line in retrace (>= end)", vde,
                line_blank);
    }

    /* the BAR0 port aliases */
    unlock_ext(n);
    const u8 misc = plat_inb(0x3cc), cr1a_port = crtc_rd(0x1a);
    const u8 misc_vio = rd8(n, 0x0c03cc);
    wr8(n, 0x6013d4, 0x1a);
    const u8 cr1a_cio = rd8(n, 0x6013d5);
    plat_outb(0x3c7, 0x01);
    const u8 dac_port = plat_inb(0x3c9);
    wr8(n, 0x6813c7, 0x01);
    const u8 dac_dio = rd8(n, 0x6813c9);
    nvr_logf("  3CCh %02x via PRMVIO %02x; CR1A %02x via PRMCIO %02x; palette 1 red %02x via PRMDIO %02x", misc,
             misc_vio, cr1a_port, cr1a_cio, dac_port, dac_dio);
    begin("greg-vga-bar0-ports", src);
    verdict(n, "greg-vga-bar0-ports", misc_vio == misc && cr1a_cio == cr1a_port && dac_dio == dac_port,
            "misc output, CR1A and a palette entry through BAR0", (u32) misc << 16 | (u32) cr1a_port << 8 | dac_port,
            (u32) misc_vio << 16 | (u32) cr1a_cio << 8 | dac_dio);
    if (n->chipset == 3) {
        wr8(n, 0x0c03d4, 0x1a);
        const u8 via_vio = rd8(n, 0x0c03d5);
        wr8(n, 0x6813c4, 0x06);
        const u8 sr06_dio = rd8(n, 0x6813c5);
        begin("greg-vga-nv3-port-alias", "nvidia-nv3.md: PRMVIO, PRMCIO and PRMDIO each reach 3B0h-3DFh");
        verdict(n, "greg-vga-nv3-port-alias", via_vio == cr1a_port && sr06_dio == 1,
                "CR1A through PRMVIO and SR06 through PRMDIO", (u32) cr1a_port << 8 | 1, (u32) via_vio << 8 | sr06_dio);
    }

    /* the VGA window through BAR0 and the legacy window: text at B8000h */
    volatile u8 *win = plat_vga_window();
    if (!win) {
        skip(n, "greg-vga-window", "/dev/mem not mapped");
        return;
    }
    u32 differ = 0;
    for (u32 i = 0; i < 64; i++)
        if (rd8(n, 0xb8000 + i) != win[0x18000 + i])
            differ++;
    begin("greg-vga-bar0-window", "envytools MMIO map: PRMFB (NV3) / PRMVGA (NV4+) at BAR0 0A0000h");
    verdict(n, "greg-vga-bar0-window", differ == 0, "bytes of B8000h-B803Fh that differ between BAR0 and the window", 0,
            differ);

    /* banks: chain-4 graphics addressing in the 64 KiB window at A0000h. CR1D picks the bank writes go to and CR1E
       the one reads come from, in 32 KiB units: bank 1's start is bank 0's offset 8000h. Checked through the window
       alone, since where a chain-4 byte lies in VRAM is the VGA addressing's business, not the banks'. */
    const u8 sr02 = seq_rd(0x02), sr04 = seq_rd(0x04), c1d = crtc_rd(0x1d), c1e = crtc_rd(0x1e);
    u8       gr05, gr06;
    plat_outb(0x3ce, 0x05);
    gr05 = plat_inb(0x3cf);
    plat_outb(0x3ce, 0x06);
    gr06 = plat_inb(0x3cf);
    seq_wr(0x02, 0x0f);
    seq_wr(0x04, 0x0e);
    plat_outb(0x3ce, 0x05);
    plat_outb(0x3cf, 0x40);
    plat_outb(0x3ce, 0x06);
    plat_outb(0x3cf, 0x05);
    crtc_wr(0x1e, 1);
    const u8 old1 = win[0x10];
    crtc_wr(0x1e, 2);
    const u8 old2 = win[0x10];
    crtc_wr(0x1d, 1);
    win[0x10] = 0x5a;
    crtc_wr(0x1d, 2);
    win[0x10] = 0xa5;
    crtc_wr(0x1e, 1);
    const u8 b1 = win[0x10], b1_up = win[0x8010];
    crtc_wr(0x1e, 0);
    const u8 b0_up = win[0x8010];
    crtc_wr(0x1d, 1);
    win[0x10] = old1;
    crtc_wr(0x1d, 2);
    win[0x10] = old2;
    crtc_wr(0x1d, c1d);
    crtc_wr(0x1e, c1e);
    plat_outb(0x3ce, 0x06);
    plat_outb(0x3cf, gr06);
    plat_outb(0x3ce, 0x05);
    plat_outb(0x3cf, gr05);
    seq_wr(0x04, sr04);
    seq_wr(0x02, sr02);
    nvr_logf("  writes 5Ah with CR1D 1, A5h with CR1D 2; CR1E 1 reads %02x at 10h and %02x at 8010h, CR1E 0 %02x at "
             "8010h",
             b1, b1_up, b0_up);
    begin("greg-vga-banks", src);
    verdict(n, "greg-vga-banks", b1 == 0x5a && b1_up == 0xa5 && b0_up == 0x5a,
            "bank bytes: CR1E 1 at 10h and 8010h, CR1E 0 at 8010h", 0x5aa55a, (u32) b1 << 16 | (u32) b1_up << 8 | b0_up);
}

/* ---- VGA047: the second DDC bus (TNT2 and later) ---- */

/* nvidiafb nv_i2c.c: bus B is written through CR37 (bit 5 SCL, bit 4 SDA, bit 0 set) and read through CR36 (bit 2
   SCL, bit 3 SDA). The emulated boards have no device on it (nvidia-nv15-display.md): the lines follow what is
   driven, and an address byte gets no acknowledge. */
static void
i2c_set(u8 scl, u8 sda)
{
    crtc_wr(0x37, (u8) ((scl ? 0x20 : 0) | (sda ? 0x10 : 0) | 1));
}

static void
case_ddc_b(nvr *n)
{
    static const char *src = "nvidiafb nv_i2c.c (bus B: CR37 write, CR36 read); nvidia-nv15-display.md DDC";
    if (n->chipset < 5)
        return;
    unlock_ext(n);
    const u8 c37 = crtc_rd(0x37);
    i2c_set(1, 1);
    const u8 idle = crtc_rd(0x36) & 0x0c;
    i2c_set(1, 0);
    const u8 sda_low = crtc_rd(0x36) & 0x0c;
    i2c_set(0, 0);
    const u8 both_low = crtc_rd(0x36) & 0x0c;
    /* a start, address A0h (EDID, write), then the acknowledge bit */
    i2c_set(1, 1);
    i2c_set(1, 0);
    i2c_set(0, 0);
    for (int b = 7; b >= 0; b--) {
        const u8 bit = (0xa0 >> b) & 1;
        i2c_set(0, bit);
        i2c_set(1, bit);
        i2c_set(0, bit);
    }
    i2c_set(0, 1);
    i2c_set(1, 1);
    const u8 ack = crtc_rd(0x36) & 0x08;
    i2c_set(0, 1);
    i2c_set(0, 0);
    i2c_set(1, 0);
    i2c_set(1, 1);
    crtc_wr(0x37, c37);
    nvr_logf("  CR36 lines: idle %02x, SDA low %02x, both low %02x; acknowledge bit %02x", idle, sda_low, both_low, ack);
    begin("greg-ddc-b-lines", src);
    verdict(n, "greg-ddc-b-lines", idle == 0x0c && sda_low == 0x04 && both_low == 0,
            "CR36 bits 3:2 with SCL/SDA high, SDA low, both low", 0x0c0400, (u32) idle << 16 | (u32) sda_low << 8 | both_low);
    begin("greg-ddc-b-nack", src);
    verdict(n, "greg-ddc-b-nack", ack == 0x08, "SDA high in the acknowledge slot of address A0h (no device)", 8, ack);
}

/* ---- the RIVA 128: PRI007 and the standard VGA registers (VGA001, VGA005, VGA006, VGA017) ---- */

static u8
gr_rd(u8 index)
{
    plat_outb(0x3ce, index);
    return plat_inb(0x3cf);
}

static void
gr_wr(u8 index, u8 value)
{
    plat_outb(0x3ce, index);
    plat_outb(0x3cf, value);
}

/* The attribute controller: reading input status 1 sets the flip-flop to the index; registers 00h-0Fh (the palette)
   take an index with bit 5 (palette address source) clear, which blanks the screen until an index with it set. */
static u16
input_status(void)
{
    return (plat_inb(0x3cc) & 1) ? 0x3da : 0x3ba;
}

static u8
ar_rd(u8 index)
{
    const u16 status = input_status();
    (void) plat_inb(status);
    plat_outb(0x3c0, index < 0x10 ? index : (u8) (index | 0x20));
    const u8 value = plat_inb(0x3c1);
    (void) plat_inb(status);
    return value;
}

static void
ar_wr(u8 index, u8 value)
{
    (void) plat_inb(input_status());
    plat_outb(0x3c0, index < 0x10 ? index : (u8) (index | 0x20));
    plat_outb(0x3c0, value);
}

/* PRI007, nvidia-nv15-bus.md "BAR1 linear aperture". The other way to video memory is the VGA window in a VBE
   packed-pixel mode: CR28 pixel format 1, chain-4, the 64 KiB window at A0000h, CR1D (writes) and CR1E (reads)
   selecting 32 KiB banks. VBE's banked window is the linear frame buffer seen 64 KiB at a time, so a word written
   through BAR1 at VRAM v reads back through PRMFB (BAR0 A0000h) at v's offset in bank v / 8000h, and bytes written
   there read back through BAR1. Two places: 7F00h (bank 0) and 100010h (bank 20h). */
static void
case_nv3_bar1_linear(nvr *n)
{
    static const char *id = "greg-nv3-bar1-linear";
    begin(id, "nvidia-nv15-bus.md BAR1 linear aperture; VBE banked window over a CR28 packed-pixel mode");
    if (!n->bar1) {
        skip(n, id, "BAR1 not mapped");
        return;
    }
    const u8 sr06 = seq_rd(0x06);
    unlock_ext(n);
    const u8 sr02 = seq_rd(0x02), sr04 = seq_rd(0x04), gr01 = gr_rd(0x01), gr03 = gr_rd(0x03), gr05 = gr_rd(0x05),
             gr06 = gr_rd(0x06), gr08 = gr_rd(0x08), c1d = crtc_rd(0x1d), c1e = crtc_rd(0x1e), c28 = crtc_rd(0x28);
    seq_wr(0x02, 0x0f);
    seq_wr(0x04, 0x0e);
    gr_wr(0x01, 0);
    gr_wr(0x03, 0);
    gr_wr(0x08, 0xff);
    gr_wr(0x05, 0x40);
    gr_wr(0x06, 0x05);
    crtc_wr(0x28, (u8) ((c28 & ~3u) | 1));
    static const u32 at[2] = { 0x7f00, 0x100010 };
    u32              good  = 0;
    for (unsigned k = 0; k < 2; k++) {
        const u32 v = at[k], window = 0xa0000 + (v & 0x7fff);
        const u32 want = 0x6b5a4d3cu ^ (k * 0x01010101u), back = ~want;
        crtc_wr(0x1d, (u8) (v >> 15));
        crtc_wr(0x1e, (u8) (v >> 15));
        const u32 keep = vrd32(n, v);
        vwr32(n, v, want);
        u32 via = 0;
        for (u32 i = 0; i < 4; i++)
            via |= (u32) rd8(n, window + i) << (8 * i);
        for (u32 i = 0; i < 4; i++)
            wr8(n, window + i, (u8) (back >> (8 * i)));
        const u32 bar1 = vrd32(n, v);
        vwr32(n, v, keep);
        nvr_logf("  VRAM %06x, bank %02x: BAR1 wrote %08x, PRMFB read %08x; PRMFB wrote %08x, BAR1 read %08x", v,
                 v >> 15, want, via, back, bar1);
        good += via == want && bar1 == back;
    }
    crtc_wr(0x28, c28);
    crtc_wr(0x1d, c1d);
    crtc_wr(0x1e, c1e);
    gr_wr(0x06, gr06);
    gr_wr(0x05, gr05);
    gr_wr(0x08, gr08);
    gr_wr(0x03, gr03);
    gr_wr(0x01, gr01);
    seq_wr(0x04, sr04);
    seq_wr(0x02, sr02);
    if (sr06 != 1)
        seq_wr(0x06, sr06 ? sr06 : 0x99);
    verdict(n, id, good == 2, "places where BAR1 and the banked window agree both ways", 2, good);
}

/* FreeVGA: the bits each register defines. Each has those bits flipped and is read back, then put back. */
static void
vga_flip(nvr *n, const char *id, const char *what, u8 (*rd)(u8), void (*wr)(u8, u8), const u8 *index,
         const u8 *mask, unsigned count)
{
    u32 bad = 0;
    for (unsigned i = 0; i < count; i++) {
        const u8 old = rd(index[i]), want = (u8) (old ^ mask[i]);
        wr(index[i], want);
        const u8 got = rd(index[i]);
        wr(index[i], old);
        if ((got ^ want) & mask[i]) {
            bad++;
            nvr_logf("  %s %02x: was %02x, wrote %02x, read %02x (bits %02x)", id, index[i], old, want, got, mask[i]);
        }
    }
    begin(id, "FreeVGA (sequencer, graphics, attribute and CRTC registers): the bits each one defines keep a write");
    verdict(n, id, bad == 0, what, 0, bad);
}

static void
case_nv3_vga_std(nvr *n)
{
    static const u8 seq[] = { 0x01, 0x02, 0x03, 0x04 }, seq_mask[] = { 0x3d, 0x0f, 0x3f, 0x0e };
    static const u8 gr[]      = { 0, 1, 2, 3, 4, 5, 6, 7, 8 },
                    gr_mask[] = { 0x0f, 0x0f, 0x0f, 0x1f, 0x03, 0x7b, 0x0f, 0x0f, 0xff };
    static const u8 ar[]      = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0x10, 0x11, 0x12, 0x14 },
                    ar_mask[] = { 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f,
                                  0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0xef, 0xff, 0x3f, 0x0f };
    static const u8 cr[] = { 0x0a, 0x0b, 0x0e, 0x0f }, cr_mask[] = { 0x3f, 0x7f, 0xff, 0xff };
    vga_flip(n, "greg-nv3-vga-std-seq", "SR01-SR04 that lost a bit", seq_rd, seq_wr, seq, seq_mask, sizeof(seq));
    vga_flip(n, "greg-nv3-vga-std-gr", "GR00-GR08 that lost a bit", gr_rd, gr_wr, gr, gr_mask, sizeof(gr));
    vga_flip(n, "greg-nv3-vga-std-attr", "AR00-AR12 and AR14 that lost a bit", ar_rd, ar_wr, ar, ar_mask, sizeof(ar));
    (void) plat_inb(input_status());
    plat_outb(0x3c0, 0x20);
    vga_flip(n, "greg-nv3-vga-std-cursor", "CR0A, CR0B, CR0E and CR0F that lost a bit", crtc_rd, crtc_wr, cr, cr_mask,
             sizeof(cr));
}

void
nvr_run_display(nvr *n)
{
    case_vblank(n);
    case_pcrtc(n);
    case_overlay(n);
    case_cursor(n);
    case_vga(n);
    case_ddc_b(n);
    if (n->chipset == 3) {
        case_nv3_bar1_linear(n);
        case_nv3_vga_std(n);
    }
}
