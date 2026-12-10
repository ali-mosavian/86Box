/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's cases: register-level checks of what NVIDIA's chips do
 *          where no class object reaches, each against a stated source
 *          (envytools rnndb and hwtest, NVIDIA's own code: the board ROMs
 *          and riva_hw.c, nouveau). One RESULT line per case: PASS, FAIL,
 *          INFO (the source leaves the outcome open; the value is logged)
 *          or SKIP.
 *
 *          Rows of the gap list: F3 (the DMA pusher's TLB), F5 (INTR_LN),
 *          F6 (PRAMIN_WR_PROT), F7 (NV15 128-bit DDR tile swizzle), F8
 *          (PBUS 1080h-10FFh), F9 (DEBUG_0 reset), F10 (NV5 DEBUG_3 bit
 *          31 and PATCH_VALID), F11 (CR1C bit 7: the ROM copy POST leaves
 *          at PRAMIN 0), V2 (TNT/TNT2 cursor in instance memory,
 *          nvr_cursor). Everything a case changes is put back before the
 *          next one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

void
verdict(nvr *n, const char *id, int ok, const char *what, u32 expected, u32 got)
{
    if (ok)
        n->pass++;
    else
        n->fail++;
    nvr_logf("RESULT %s %s %s expected %08x got %08x", id, ok ? "PASS" : "FAIL", what, expected, got);
}

void
begin(const char *id, const char *source)
{
    nvr_logf("CASE %s", id);
    nvr_logf("  source: %s", source);
}

void
skip(nvr *n, const char *id, const char *why)
{
    n->skip++;
    nvr_logf("RESULT %s SKIP %s", id, why);
}

u8
crtc_rd(u8 index)
{
    plat_outb(0x3d4, index);
    return plat_inb(0x3d5);
}

void
crtc_wr(u8 index, u8 value)
{
    plat_outb(0x3d4, index);
    plat_outb(0x3d5, value);
}

u8
seq_rd(u8 index)
{
    plat_outb(0x3c4, index);
    return plat_inb(0x3c5);
}

void
seq_wr(u8 index, u8 value)
{
    plat_outb(0x3c4, index);
    plat_outb(0x3c5, value);
}

void
check(nvr *n, const char *id, int ok, const char *what)
{
    if (ok)
        n->pass++;
    else
        n->fail++;
    nvr_logf("RESULT %s %s %s", id, ok ? "PASS" : "FAIL", what);
}

void
rb_check(nvr *n, const char *id, const char *source, u32 off, u32 value, u32 mask, u32 expect)
{
    begin(id, source);
    const u32 saved = rd32(n, off);
    wr32(n, off, value);
    const u32 got = rd32(n, off);
    wr32(n, off, saved);
    nvr_logf("  %06x was %08x; wrote %08x, read %08x; put back: %08x", off, saved, value, got, rd32(n, off));
    verdict(n, id, (got & mask) == expect, "readback", expect, got & mask);
}

void
info(nvr *n, const char *id, const char *what, u32 got)
{
    n->info++;
    nvr_logf("RESULT %s INFO %s: %08x", id, what, got);
}

u32
poll32(nvr *n, u32 off, u32 mask, u32 want, u32 reads)
{
    u32 v = rd32(n, off);
    while ((v & mask) != want && reads--)
        v = rd32(n, off);
    return v;
}

/* Waits until `frames` vertical retraces have begun (input status 1, 3DAh bit 3), so that a screenshot the job takes
   after the program exits shows a frame scanned out after the change. Each wait is bounded by a count of port reads,
   not a time: a display that never retraces is logged. */
void
wait_retraces(unsigned frames)
{
    enum { SPINS = 5000000 };
    for (unsigned f = 0; f < frames; f++) {
        u32 spins = 0;
        while ((plat_inb(0x3da) & 8) && ++spins < SPINS)
            ;
        while (!(plat_inb(0x3da) & 8) && ++spins < SPINS)
            ;
        if (spins >= SPINS) {
            nvr_logf("  no vertical retrace after %u port reads", (unsigned) SPINS);
            return;
        }
    }
}

/* ---- F5: PMC INTR_LN (160h) ---- */

/* envytools docs/hw/bus/pmc.rst: INTR_LINE_HOST "provides a way to peek at the status of the output interrupt line.
   On NV1:GF100, 0 if the output line is active, 1 if inactive". INTR_EN bit 1 lets INTR bit 31 (the software
   interrupt, read-write) drive the line, bit 0 bits 30:0. The CPU's interrupts are off while the line is driven. */
static void
case_intr_line(nvr *n)
{
    static const char *src = "envytools pmc.rst INTR_LINE_HOST: 0 while INTA is active, 1 while inactive (NV1:GF100)";
    const u32          en = rd32(n, 0x140), soft = rd32(n, 0x100) & 0x80000000u;

    begin("greg-pmc-intr-ln-masked", src);
    plat_cli();
    wr32(n, 0x140, 0);
    wr32(n, 0x100, 0x80000000u);
    const u32 pending = rd32(n, 0x100);
    const u32 masked  = rd32(n, 0x160);
    wr32(n, 0x140, 2);
    const u32 driven = rd32(n, 0x160);
    wr32(n, 0x100, 0);
    const u32 cleared = rd32(n, 0x160);
    wr32(n, 0x100, soft);
    wr32(n, 0x140, en);
    plat_sti();
    nvr_logf("  INTR_EN was %08x; INTR with the software bit set %08x", en, pending);
    nvr_logf("  INTR_LN: INTR_EN 0 %08x, INTR_EN 2 %08x, software bit cleared %08x", masked, driven, cleared);
    verdict(n, "greg-pmc-intr-ln-masked", (masked & 1) == 1, "INTR_LN bit 0 (software interrupt pending, INTR_EN 0)",
            1, masked & 1);
    begin("greg-pmc-intr-ln-soft", src);
    verdict(n, "greg-pmc-intr-ln-soft", (driven & 1) == 0, "INTR_LN bit 0 (software interrupt pending, INTR_EN 2)",
            0, driven & 1);
    begin("greg-pmc-intr-ln-soft-cleared", src);
    verdict(n, "greg-pmc-intr-ln-soft-cleared", (cleared & 1) == 1,
            "INTR_LN bit 0 (software interrupt cleared, INTR_EN 2)", 1, cleared & 1);
}

/* ---- F11: CR1C bit 7, the ROM copy at PRAMIN 0 ---- */

/* The board ROMs' POST (Creative TNT, ASUS V3800 Ultra, V6600, V7700; read from the images): VBE mode 101h, CR1C
   |= 80h, 4000h dwords of the ROM to A000:0 (from PROM when it runs at C000h, else from its own segment), CR1C &=
   7Fh, then MMIO 1850h bit 0 (the ROM shadow, which then serves the PCI ROM BAR from that copy). So with CR1C bit 7
   set the VGA window writes RAMIN, and after POST PRAMIN 0 holds the ROM. The RIVA 128 ROMs do not do this. The
   copy is compared with PROM, read with the shadow off as NVIDIA's drivers and nouveau read it; POST patches a few
   bytes of its running image (far pointers, checksum), so up to 1% may differ. */
static void
case_rom_copy(nvr *n)
{
    static const char *id = "greg-pramin-rom-copy";
    begin(id, "board ROM POST: CR1C bit 7 set, ROM copied to A000:0, cleared, 1850h bit 0 set (static disassembly)");
    if (n->chipset < 4) {
        skip(n, id, "the RIVA 128 ROMs make no copy");
        return;
    }
    plat_outb(0x3d4, 0x1f);
    plat_outb(0x3d5, 0x57); /* unlock the extended CRTC registers, as POST and every driver do */
    nvr_logf("  CR1C %02x", crtc_rd(0x1c));
    const u32 shadow = rd32(n, 0x1850);
    wr32(n, 0x1850, shadow & ~1u);
    const u32 blocks = rd8(n, 0x300002);
    if (rd8(n, 0x300000) != 0x55 || rd8(n, 0x300001) != 0xaa || !blocks) {
        wr32(n, 0x1850, shadow);
        skip(n, id, "PROM holds no ROM image");
        return;
    }
    const u32 len    = blocks * 512 > 0x10000 ? 0x10000 : blocks * 512;
    u32       differ = 0, first = 0xffffffffu;
    for (u32 i = 0; i < len; i++)
        if (rd8(n, 0x300000 + i) != rd8(n, NV_PRAMIN + i)) {
            if (first == 0xffffffffu)
                first = i;
            differ++;
        }
    wr32(n, 0x1850, shadow);
    nvr_logf("  1850h %08x; ROM %u bytes; PRAMIN 0: %02x %02x %02x %02x; %u bytes differ, the first at %x", shadow, len,
             rd8(n, NV_PRAMIN), rd8(n, NV_PRAMIN + 1), rd8(n, NV_PRAMIN + 2), rd8(n, NV_PRAMIN + 3), differ, first);
    const u32 sig  = rd8(n, NV_PRAMIN) | (u32) rd8(n, NV_PRAMIN + 1) << 8 | (u32) rd8(n, NV_PRAMIN + 2) << 16;
    const u32 want = 0xaa55u | blocks << 16;
    verdict(n, id, sig == want && differ * 100 <= len, "PRAMIN 0 signature and size byte (and <= 1% bytes off PROM)",
            want, sig);
}

/* ---- F6: PFB PRAMIN_WR_PROT (100214h), NV10 and NV15 ---- */

/* envytools rnndb memory/nv10_pfb.xml, PRAMIN_WR_PROT (NV10:NV40): "If set, all writes to VRAM from address
   VRAM_SIZE-(MASK+1)*0x10000 until the end of VRAM other than via PRAMIN are ignored." Bit 0 ENABLE, bits 7:4
   MASK. MASK 1 protects the top 128 KiB, which PRAMIN 0-1FFFFh falls in whatever its block order. */
static void
case_wr_prot(nvr *n)
{
    static const char *src = "envytools rnndb nv10_pfb.xml PRAMIN_WR_PROT: non-PRAMIN writes from size-(MASK+1)*64K ignored";
    if (n->chipset < 0x10 || !n->bar1) {
        skip(n, "greg-pfb-wr-prot", "PRAMIN_WR_PROT is listed for NV10 to NV40 only");
        return;
    }
    const u32 size   = n->vram;
    const u32 inside = size - 0x18000, below = size - 0x20000 - 0x10, ramin = 0x18000;
    const u32 saved = rd32(n, 0x100214);
    const u32 v_in = vrd32(n, inside), v_below = vrd32(n, below), v_ramin = ramin_rd(n, ramin);

    wr32(n, 0x100214, 0x11);
    const u32 readback = rd32(n, 0x100214);
    vwr32(n, inside, ~v_in);
    vwr32(n, below, ~v_below);
    ramin_wr(n, ramin, ~v_ramin);
    const u32 g_in = vrd32(n, inside), g_below = vrd32(n, below), g_ramin = ramin_rd(n, ramin);
    wr32(n, 0x100214, saved);
    vwr32(n, inside, v_in);
    vwr32(n, below, v_below);
    ramin_wr(n, ramin, v_ramin);

    nvr_logf("  VRAM %x; 100214h was %08x; BAR1 %x and %x, PRAMIN %x", size, saved, inside, below, ramin);
    begin("greg-pfb-wr-prot-readback", src);
    verdict(n, "greg-pfb-wr-prot-readback", (readback & 0xf1) == 0x11, "100214h ENABLE and MASK after writing 11h",
            0x11, readback);
    begin("greg-pfb-wr-prot-bar1-inside", src);
    verdict(n, "greg-pfb-wr-prot-bar1-inside", g_in == v_in, "BAR1 write at size-18000h ignored (old value kept)",
            v_in, g_in);
    begin("greg-pfb-wr-prot-bar1-below", src);
    verdict(n, "greg-pfb-wr-prot-bar1-below", g_below == ~v_below, "BAR1 write at size-20010h lands", ~v_below,
            g_below);
    begin("greg-pfb-wr-prot-pramin-inside", src);
    verdict(n, "greg-pfb-wr-prot-pramin-inside", g_ramin == ~v_ramin, "PRAMIN write at 18000h lands", ~v_ramin,
            g_ramin);
}

/* ---- F7: PFB tile regions and the NV15 128-bit DDR swizzle ---- */

/* envytools nvhw/tile.c tile_translate_addr, PFB_NV10 branch, which hwtest/nv10_tile.cc test_format checked on the
   hardware: a pattern written untiled, read back through tile region 0 over BAR1, must be the pattern at the
   translated address. CFG0 (hwtest get_mc_config): WIDTH 20h = 32-bit (0 partition bits), 0 = 64-bit (1), 10h =
   128-bit (2); COLBITS 27:24 capped at 9; burst bit = TYPE (bit 0, DDR). Chips after NV10 swap the 16-byte halves
   of each 32-byte unit of a block with address bit 8 set when 2 + partition bits + burst bit > 4: 128-bit DDR. */
static u32
tile_translate(u32 o, u32 pitch, u32 cfg0, u32 chipset, int swizzle_allowed)
{
    const u32 width    = (cfg0 >> 4) & 3;
    const u32 partbits = width == 2 ? 0 : width == 0 ? 1
                                                     : 2;
    u32       colbits  = (cfg0 >> 24) & 0xf;
    if (colbits > 9)
        colbits = 9;
    const u32 bankshift = 2 + partbits + colbits;
    u32       p = pitch >> 8, shift = 0;
    while (!(p & 1))
        p >>= 1, shift++;
    u32       x = o % pitch, y = o / pitch;
    const u32 ix = x & 0xff;
    x >>= 8;
    y >>= bankshift - 8;
    const u32 iy    = (o >> (shift + 8)) & ((1u << (bankshift - 8)) - 1);
    u32       iaddr = ix | iy << 8;
    u32       baddr = y * (pitch >> 8) + x;
    if (y & 1)
        baddr ^= 1;
    if (swizzle_allowed && chipset > 0x10 && 2 + partbits + (cfg0 & 1) > 4 && (o & 0x100))
        iaddr ^= 0x10;
    return iaddr | baddr << bankshift;
}

/* envytools tested a region at 0, so its formula takes the absolute address. Region 0 here covers 960 KiB at 3C0000h:
   the base is a multiple of each tested pitch times 64 rows and of 40000h, so every term (row group, its parity, the
   row in the group) is the same for the absolute address and the offset in the region; the size is a whole number
   of 32-row groups for each pitch, so every word read through the region comes from the pattern. */
#define TILE_BASE 0x3c0000u
#define TILE_SIZE 0xf0000u
static u32 tile_save[TILE_SIZE / 4];

static void
tile_pass(nvr *n, u32 cfg0, const char *cfgname)
{
    static const u32 pitches[] = { 0x200, 0x600, 0x800, 0xa00 };
    for (unsigned k = 0; k < sizeof(pitches) / sizeof(pitches[0]); k++) {
        const u32   pitch = pitches[k];
        char        id[64];
        const char *hex = "0123456789abcdef";
        unsigned    l   = 0;
        for (const char *s = "greg-pfb-tile-"; *s; s++)
            id[l++] = *s;
        for (const char *s = cfgname; *s; s++)
            id[l++] = *s;
        id[l++] = '-';
        id[l++] = 'p';
        id[l++] = hex[(pitch >> 8) & 15];
        id[l++] = '0';
        id[l++] = '0';
        id[l]   = 0;
        begin(id, "envytools nvhw/tile.c (PFB_NV10), checked on hardware by hwtest nv10_tile.cc test_format");
        wr32(n, 0x100244, TILE_BASE + TILE_SIZE - 1);
        wr32(n, 0x100248, pitch);
        wr32(n, 0x100240, TILE_BASE | 0x80000000u);
        u32 bad = 0, bad_swizzled = 0, as_unswizzled = 0, swizzled = 0, first = 0xffffffffu, first_got = 0;
        for (u32 o = 0; o < TILE_SIZE; o += 4) {
            const u32 phys  = tile_translate(o, pitch, cfg0, n->chipset, 1);
            const u32 plain = tile_translate(o, pitch, cfg0, n->chipset, 0);
            const u32 got   = vrd32(n, TILE_BASE + o);
            if (phys != plain)
                swizzled++;
            if (got != (0xc0000000u | (TILE_BASE + phys))) {
                bad++;
                if (phys != plain)
                    bad_swizzled++;
                if (got == (0xc0000000u | (TILE_BASE + plain)))
                    as_unswizzled++;
                if (first == 0xffffffffu) {
                    first     = o;
                    first_got = got;
                }
            }
        }
        wr32(n, 0x100240, 0);
        nvr_logf("  CFG0 %08x pitch %x STATUS %08x: %u of %u words differ (%u of the %u the swizzle moves; %u read "
                 "the unswizzled layout); first at +%x: %08x, expected %08x",
                 cfg0, pitch, rd32(n, 0x10024c), bad, TILE_SIZE / 4, bad_swizzled, swizzled, as_unswizzled, first,
                 first_got, first == 0xffffffffu ? 0 : 0xc0000000u | (TILE_BASE + tile_translate(first, pitch, cfg0, n->chipset, 1)));
        verdict(n, id, bad == 0, "words read through the tile region that differ from envytools' layout", 0, bad);
    }
}

static void
case_tiling(nvr *n)
{
    if (n->chipset < 0x10 || !n->bar1 || n->bar1_size < TILE_BASE + TILE_SIZE) {
        skip(n, "greg-pfb-tile", "PFB tile regions are NV10 and later");
        return;
    }
    for (u32 i = 0; i < 8; i++)
        if (rd32(n, 0x100240 + 16 * i) & 0x80000000u) {
            nvr_logf("  tile region %u is enabled: %08x", i, rd32(n, 0x100240 + 16 * i));
            skip(n, "greg-pfb-tile", "a tile region is in use");
            return;
        }
    const u32 cfg0 = rd32(n, 0x100200);
    if (((cfg0 >> 4) & 3) == 3 || ((cfg0 >> 24) & 0xf) < 6) {
        nvr_logf("  CFG0 %08x: no memory layout the formula covers", cfg0);
        skip(n, "greg-pfb-tile", "CFG0 WIDTH or COLBITS out of range");
        return;
    }
    const u32 t0 = rd32(n, 0x100240), t1 = rd32(n, 0x100244), t2 = rd32(n, 0x100248);
    for (u32 o = 0; o < TILE_SIZE; o += 4)
        tile_save[o / 4] = vrd32(n, TILE_BASE + o);
    for (u32 o = 0; o < TILE_SIZE; o += 4)
        vwr32(n, TILE_BASE + o, 0xc0000000u | (TILE_BASE + o));
    const char *name = (cfg0 & 1) ? (((cfg0 >> 4) & 3) == 1 ? "ddr128" : "ddr") : (((cfg0 >> 4) & 3) == 1 ? "sdr128" : "sdr");
    nvr_logf("  CFG0 %08x as found (%s)", cfg0, name);
    tile_pass(n, cfg0, name);
    /* The AGP-V7700 has 128-bit DDR memory (its ROM's DDR entries, CFG0 08B10111h); where the board's straps picked
       an SDR entry, CFG0 TYPE is set for the pass, as on the real board, and put back. Only on NV15: the GeForce 256
       here is an SDR board, and envytools' rule leaves NV10 unswizzled either way. */
    if (n->chipset == 0x15 && !(cfg0 & 1) && ((cfg0 >> 4) & 3) == 1) {
        wr32(n, 0x100200, cfg0 | 1);
        nvr_logf("  CFG0 %08x for the 128-bit DDR pass", rd32(n, 0x100200));
        tile_pass(n, cfg0 | 1, "ddr128");
        wr32(n, 0x100200, cfg0);
    }
    /* PFB021: regions 0 and 1 over the same range at different pitches; the lower-numbered one decides
       (nvidia-nv15-bus.md "Tile regions", model choice from envytools nvhw/tile.c's order). */
    {
        static const char *id = "greg-pfb-tile-overlap";
        begin(id, "nvidia-nv15-bus.md Tile regions: the lower-numbered of overlapping regions wins");
        const u32 r1[3] = { rd32(n, 0x100250), rd32(n, 0x100254), rd32(n, 0x100258) };
        wr32(n, 0x100244, TILE_BASE + TILE_SIZE - 1);
        wr32(n, 0x100248, 0x200);
        wr32(n, 0x100240, TILE_BASE | 0x80000000u);
        wr32(n, 0x100254, TILE_BASE + TILE_SIZE - 1);
        wr32(n, 0x100258, 0x800);
        wr32(n, 0x100250, TILE_BASE | 0x80000000u);
        u32 bad = 0;
        for (u32 o = 0; o < 0x10000; o += 4)
            if (vrd32(n, TILE_BASE + o) != (0xc0000000u | (TILE_BASE + tile_translate(o, 0x200, cfg0, n->chipset, 1))))
                bad++;
        wr32(n, 0x100250, 0);
        wr32(n, 0x100240, 0);
        wr32(n, 0x100254, r1[1]);
        wr32(n, 0x100258, r1[2]);
        wr32(n, 0x100250, r1[0]);
        verdict(n, id, bad == 0, "words of the first 64 KiB not in region 0's layout (pitch 200h; region 1 800h)", 0,
                bad);
    }
    wr32(n, 0x100244, t1);
    wr32(n, 0x100248, t2);
    wr32(n, 0x100240, t0);
    for (u32 o = 0; o < TILE_SIZE; o += 4)
        vwr32(n, TILE_BASE + o, tile_save[o / 4]);
}

/* ---- F10: PATCH_VALID and NV5's DEBUG_3 bit 31 ---- */

/* envytools rnndb graph/nv4_pgraph.xml: object word A bit 24 PATCH_VALID (bit 25 SURFACE1, NV5 and later); DEBUG_3
   bit 31 IGNORE_PATCHVALID (NV5-): "Causes PATCH_VALID bit to be ignored, PATCH_EXCEPTION never happens"; NSOURCE
   bit 10 PATCH_EXCEPTION: "You tried to render with 2d object without PATCH_VALID set and without IGNORE_PATCHVALID
   flag set. Causes INVALID_STATE status." xf86-video-nv runs the TNT2 with DEBUG_3 4004FF31h (bit 31 clear) and
   objects carrying bit 24 alone, and draws (doc/hardware/nvidia-nv5.md). With bit 31 set, whether the chip then
   checks bit 25 or nothing is not stated anywhere: those draws are INFO. The channel: PIO channel 0, RAMHT at
   10000h (nouveau's NV04 layout), a VRAM DMA object (3Dh), a 42h surface pair at 400000h (X8R8G8B8, pitch 100h),
   and a 4Ah GDI rectangle (word A operation SRCCOPY, word B 0E02h) filling 4x2 at (2,1). */
#define H_VRAM     0x00001001u
#define H_SURF     0x00001002u
#define H_GDI      0x00001003u
#define I_VRAM     0x12000u
#define I_SURF     0x12010u
#define I_GDI      0x12020u
#define SURF_BASE  0x400000u
#define SURF_PITCH 0x100u
static u32 ramin_save[0x3000 / 4];

void
ramht_put(nvr *n, u32 handle, u32 instance)
{
    u32 h = 0;
    for (u32 c = handle; c; c >>= 9)
        h ^= c & 0x1ff;
    ramin_wr(n, RAMHT + h * 8, handle);
    ramin_wr(n, RAMHT + h * 8 + 4, 0x80000000u | (1u << 16) | (instance >> 4));
}

int
wait_graph(nvr *n)
{
    const u32 t0 = plat_ms();
    for (;;) {
        if (rd32(n, 0x400100) || rd32(n, 0x2100))
            return 1;
        if ((rd32(n, 0x3214) & 0x10) && !rd32(n, 0x400700))
            return 0;
        if (plat_ms() - t0 > 500)
            return 2;
    }
}

void
graph_reset(nvr *n)
{
    const u32 en = rd32(n, 0x200);
    wr32(n, 0x200, en & ~0x1100u);
    wr32(n, 0x200, en | 0x1100u);
}

static u32       chan_ramin[0x3000 / 4];
static const u32 chan_reg_list[] = { 0x140, 0x2140, 0x2210, 0x2214, 0x2218, 0x400080, 0x400084, 0x400088, 0x40008c,
                                     0x400140 };
static u32       chan_regs[sizeof(chan_reg_list) / sizeof(chan_reg_list[0])], chan_pmc;

/* PFIFO for PIO channel 0 (nouveau nv04_fifo): the caches, pusher and puller go off before GET and then PUT are
   zeroed, so no stale CACHE1 entry is pulled whatever the reset left. */
static void
fifo_channel(nvr *n)
{
    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3250, 0);
    wr32(n, 0x3270, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x2140, 0);
    wr32(n, 0x2100, 0xffffffffu);
    wr32(n, 0x2210, 0x03000100);
    wr32(n, 0x2218, RAMRO_BASE >> 8);
    wr32(n, 0x2214, 0x114);
    wr32(n, 0x2504, 0);
    wr32(n, 0x3204, 0);
    wr32(n, 0x3200, 1);
    wr32(n, 0x3250, 1);
    wr32(n, 0x2500, 1);
}

void
chan_open(nvr *n)
{
    chan_pmc = rd32(n, 0x200);
    for (unsigned i = 0; i < sizeof(chan_reg_list) / sizeof(chan_reg_list[0]); i++)
        chan_regs[i] = rd32(n, chan_reg_list[i]);
    for (u32 o = 0; o < 0x3000; o += 4)
        chan_ramin[o / 4] = ramin_rd(n, RAMHT + o);
    for (u32 o = 0; o < 0x1000; o += 4)
        ramin_wr(n, RAMHT + o, 0);
    graph_reset(n);
    fifo_channel(n);
}

void
chan_close(nvr *n)
{
    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3250, 0);
    wr32(n, 0x3270, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x2410, 0);
    wr32(n, 0x2420, 0);
    graph_reset(n);
    wr32(n, 0x2100, 0xffffffffu);
    wr32(n, 0x400100, 0xffffffffu);
    for (unsigned i = 0; i < sizeof(chan_reg_list) / sizeof(chan_reg_list[0]); i++)
        wr32(n, chan_reg_list[i], chan_regs[i]);
    for (u32 o = 0; o < 0x3000; o += 4)
        ramin_wr(n, RAMHT + o, chan_ramin[o / 4]);
    wr32(n, 0x200, chan_pmc);
}

/* nouveau nv04_gr_init and nv10_gr_init: DEBUG_0-2, CTX_CONTROL with the channel valid, CTX_USER channel 0, FIFO
   access on. The TNT keeps CTX_CONTROL and CTX_USER at 400170h/400174h, the NV10 family at 400144h/400148h. */
void
graph_channel(nvr *n, u32 debug3)
{
    wr32(n, 0x400100, 0xffffffffu);
    wr32(n, 0x400140, 0);
    if (is_celsius(n)) {
        wr32(n, 0x400080, 0);
        wr32(n, 0x400084, 0x00118700);
        wr32(n, 0x400088, 0x25f92ad9);
        wr32(n, 0x40008c, debug3);
        wr32(n, 0x400144, 0x10010100);
        wr32(n, 0x400148, 0);
    } else {
        wr32(n, 0x400080, 0x1231c000);
        wr32(n, 0x400084, 0x72111100);
        wr32(n, 0x400088, 0x11d5f071);
        wr32(n, 0x40008c, debug3);
        wr32(n, 0x400170, 0x10010100);
        wr32(n, 0x400174, 0);
    }
    wr32(n, 0x400720, 1);
}

/* expect_patch: PATCH_EXCEPTION wanted (1) or not (0); expect_draw: 1, 0, or -1 when the source leaves it open. */
static void
patch_case(nvr *n, const char *id, u32 debug3, u32 word_a, int expect_patch, int expect_draw)
{
    begin(id, "envytools rnndb nv4_pgraph.xml: PATCH_VALID, IGNORE_PATCHVALID (NV5-), NSOURCE PATCH_EXCEPTION");
    graph_reset(n);
    fifo_channel(n);
    /* PGRAPH: nouveau's defaults with the case's DEBUG_3 (no state, data, format or DMA checks, so only the patch
       check can trap). */
    graph_channel(n, debug3);
    for (u32 o = 0; o < 0x1000; o += 4)
        ramin_wr(n, RAMHT + o, 0);
    const u32 objects[3][5] = {
        { I_VRAM, 0x0000303d, n->bar1_size - 1, 3, 3 },
        { I_SURF, 0x00000042, 0,                0, 0 },
        { I_GDI,  word_a,     0x00000e02,       0, 0 },
    };
    for (unsigned i = 0; i < 3; i++)
        for (unsigned w = 0; w < 4; w++)
            ramin_wr(n, objects[i][0] + 4 * w, objects[i][1 + w]);
    ramht_put(n, H_VRAM, I_VRAM);
    ramht_put(n, H_SURF, I_SURF);
    ramht_put(n, H_GDI, I_GDI);
    for (u32 y = 0; y < 4; y++)
        for (u32 x = 0; x < 16; x++)
            vwr32(n, SURF_BASE + y * SURF_PITCH + x * 4, 0xdeadbeefu);

    wr32(n, USER(0, 0), H_SURF);
    wr32(n, USER(0, 0x184), H_VRAM);
    wr32(n, USER(0, 0x188), H_VRAM);
    wr32(n, USER(0, 0x300), 6);
    wr32(n, USER(0, 0x304), SURF_PITCH << 16 | SURF_PITCH);
    wr32(n, USER(0, 0x308), SURF_BASE);
    wr32(n, USER(0, 0x30c), SURF_BASE);
    const int surf = wait_graph(n);
    wr32(n, USER(1, 0), H_GDI);
    wr32(n, USER(1, 0x3fc), 0x00123456);
    wr32(n, USER(1, 0x400), 2u << 16 | 1);
    wr32(n, USER(1, 0x404), 4u << 16 | 2);
    const int done = wait_graph(n);
    const u32 intr = rd32(n, 0x400100), nstatus = rd32(n, 0x400104), nsource = rd32(n, 0x400108);
    const u32 fifo = rd32(n, 0x2100), status = rd32(n, 0x400700);
    const u32 pixel = vrd32(n, SURF_BASE + SURF_PITCH + 8), outside = vrd32(n, SURF_BASE);
    wr32(n, 0x400100, 0xffffffffu);
    wr32(n, 0x2100, 0xffffffffu);
    const int drawn = (pixel & 0xffffff) == 0x123456;
    nvr_logf("  DEBUG_3 %08x (read %08x) word A %08x: surface wait %d, draw wait %d; PGRAPH INTR %08x NSTATUS %08x "
             "NSOURCE %08x STATUS %08x; PFIFO INTR %08x; pixel (2,1) %08x, (0,0) %08x",
             debug3, rd32(n, 0x40008c), word_a, surf, done, intr, nstatus, nsource, status, fifo, pixel, outside);
    const int patch          = (nsource & 0x400) != 0;
    const u32 expect_nsource = expect_patch ? 0x400 : 0;
    if (expect_draw < 0) {
        verdict(n, id, patch == expect_patch, "NSOURCE bit 10 PATCH_EXCEPTION", expect_nsource, nsource & 0x400);
        n->info++;
        nvr_logf("RESULT %s-draw INFO the draw (source open): %s", id, drawn ? "drawn" : "not drawn");
        return;
    }
    const int ok = patch == expect_patch && drawn == expect_draw && outside == 0xdeadbeefu;
    if (ok)
        n->pass++;
    else
        n->fail++;
    nvr_logf("RESULT %s %s PATCH_EXCEPTION and draw: expected NSOURCE bit 10 %s, pixel (2,1) %s; got NSOURCE %08x, "
             "pixel (2,1) %08x, (0,0) %08x",
             id, ok ? "PASS" : "FAIL", expect_patch ? "set" : "clear", expect_draw ? "00123456" : "deadbeef (kept)",
             nsource, pixel, outside);
}

static void
case_patch(nvr *n)
{
    if ((n->chipset != 4 && n->chipset != 5) || !n->bar1 || n->bar1_size <= SURF_BASE + 4 * SURF_PITCH) {
        skip(n, "greg-pgraph-patch", "PATCH_VALID as a draw check: TNT and TNT2");
        return;
    }
    const u32 pmc = rd32(n, 0x200);
    for (u32 o = 0; o < 0x3000; o += 4)
        ramin_save[o / 4] = ramin_rd(n, RAMHT + o);
    /* word A: class 4Ah, operation 3 (SRCCOPY) in bits 17:15, then bits 24 and 25 as named. */
    if (n->chipset == 4) {
        patch_case(n, "greg-pgraph-patch-nv4-a24off", 0x0004ff31, 0x0001804a, 1, 0);
        patch_case(n, "greg-pgraph-patch-nv4-a24on", 0x0004ff31, 0x0101804a, 0, 1);
    } else {
        patch_case(n, "greg-pgraph-patch-nv5-d31off-a24off-a25on", 0x4004ff31, 0x0201804a, 1, 0);
        patch_case(n, "greg-pgraph-patch-nv5-d31off-a24off-a25off", 0x4004ff31, 0x0001804a, 1, 0);
        patch_case(n, "greg-pgraph-patch-nv5-d31off-a24on-a25off", 0x4004ff31, 0x0101804a, 0, 1);
        patch_case(n, "greg-pgraph-patch-nv5-d31on-a24off-a25on", 0xc004ff31, 0x0201804a, 0, 1);
        patch_case(n, "greg-pgraph-patch-nv5-d31on-a24on-a25off", 0xc004ff31, 0x0101804a, 0, -1);
        patch_case(n, "greg-pgraph-patch-nv5-d31on-a24off-a25off", 0xc004ff31, 0x0001804a, 0, -1);
    }
    graph_reset(n);
    for (u32 o = 0; o < 0x3000; o += 4)
        ramin_wr(n, RAMHT + o, ramin_save[o / 4]);
    wr32(n, 0x200, pmc);
}

/* ---- F8: PBUS 1080h-10FFh ---- */

/* The board ROMs' POST fills 1080h-10E0h from their memory tables (doc/hardware/nvidia-nv15-bus.md); envytools names
   only 1084h (DEBUG_1, NV17 and later) and no public source gives a function for any of them on these chips. What
   NVIDIA's drivers need is that they keep what is written: the RIVA 128 resource manager (Win9x 3.37 nv3rm) clears
   1084h bits 4:3 by read-modify-write, and the XP resource manager (29.57 nv4_mini, RMVideoResetDevice) sets 1084h
   bit 28 the same way. The case sets the driver's bits, reads them back and puts the register back. */
static void
case_pbus(nvr *n)
{
    static const char *id = "greg-pbus-1084-rmw";
    begin(id, "nv3rm 3.37 (1084h bits 4:3) and nv4_mini 29.57 RMVideoResetDevice (bit 28): read-modify-write of 1084h");
    u32 post[32];
    for (u32 i = 0; i < 32; i++)
        post[i] = rd32(n, 0x1080 + 4 * i);
    for (u32 i = 0; i < 32; i += 8)
        nvr_logf("  %04x: %08x %08x %08x %08x %08x %08x %08x %08x", 0x1080 + 4 * i, post[i], post[i + 1], post[i + 2],
                 post[i + 3], post[i + 4], post[i + 5], post[i + 6], post[i + 7]);
    const u32 bits = n->chipset < 4 ? 0x18u : 0x10000000u;
    wr32(n, 0x1084, post[1] | bits);
    const u32 set = rd32(n, 0x1084);
    wr32(n, 0x1084, post[1]);
    nvr_logf("  1084h %08x, with the driver's bits %08x: %08x; put back: %08x", post[1], bits, set, rd32(n, 0x1084));
    verdict(n, id, (set & bits) == bits && (set & ~bits) == (post[1] & ~bits), "1084h after OR-ing the driver's bits",
            post[1] | bits, set);
}

/* ---- F9: PGRAPH DEBUG_0 reset ---- */

/* envytools hwtest pgraph_state.cc, Nv4DebugARegister (NV4, NV5): a DEBUG_0 write with bit 0 or 1 clears VALID
   (400508h) and sets the XY clip codes (400524h) to 55555555h; with bit 0 or 4 it zeroes the surface offsets
   (400640h). For the NV10 family envytools has no model ("XXX DEBUG_A"; the register reads 0) and no source says
   what the reset clears; NVIDIA's drivers pulse bit 0 before every context restore (45.23: 1 then 0) and nouveau
   writes FFFFFFFFh then 0 at init. The case writes the three registers with FIFO access off, pulses DEBUG_0 as 45.23
   does and reads them back: checked on NV4 and NV5, logged (INFO) on NV10 and NV15. */
static void
case_debug0(nvr *n)
{
    static const char *id = "greg-pgraph-debug0-reset";
    begin(id, "envytools hwtest pgraph_state.cc Nv4DebugARegister; NV10 family: no source (INFO)");
    if (n->chipset < 4) {
        skip(n, id, "the RIVA 128's DEBUG_0 reset is NV1-style (envytools pgraph_reset), outside F9");
        return;
    }
    static const u32 regs[3] = { 0x400508, 0x400524, 0x400640 };
    static const u32 vals[3] = { 0x00030000u, 0x12345678u, 0x00100000u };
    const u32        access = rd32(n, 0x400720), debug0 = rd32(n, 0x400080);
    u32              saved[3], before[3], after[3];
    wr32(n, 0x400720, 0);
    for (unsigned i = 0; i < 3; i++) {
        saved[i] = rd32(n, regs[i]);
        wr32(n, regs[i], vals[i]);
    }
    for (unsigned i = 0; i < 3; i++)
        before[i] = rd32(n, regs[i]); /* after every write: a SURF_OFFSET write sets a VALID bit */
    wr32(n, 0x400080, 1);
    wr32(n, 0x400080, 0);
    for (unsigned i = 0; i < 3; i++) {
        after[i] = rd32(n, regs[i]);
        wr32(n, regs[i], saved[i]);
    }
    wr32(n, 0x400080, debug0);
    wr32(n, 0x400720, access);
    nvr_logf("  written: VALID %08x CLIP %08x SURF_OFFSET %08x; after DEBUG_0 1 then 0: %08x %08x %08x", before[0],
             before[1], before[2], after[0], after[1], after[2]);
    if (n->chipset >= 0x10) {
        n->info++;
        nvr_logf("RESULT %s INFO VALID %s, CLIP %s, SURF_OFFSET %s (no source for the NV10 family)", id,
                 after[0] == before[0] ? "kept" : "changed", after[1] == before[1] ? "kept" : "changed",
                 after[2] == before[2] ? "kept" : "changed");
        return;
    }
    const int ok = after[0] == 0 && after[1] == 0x55555555u && after[2] == 0;
    if (ok)
        n->pass++;
    else
        n->fail++;
    nvr_logf("RESULT %s %s VALID, CLIP, SURF_OFFSET after the pulse: expected 00000000 55555555 00000000; got %08x %08x "
             "%08x",
             id, ok ? "PASS" : "FAIL", after[0], after[1], after[2]);
}

/* ---- F3: the DMA pusher's TLB (3238h tag, 323Ch PTE), NV5 to NV15; the TNT's fault on the same buffer ---- */

/* envytools rnndb nv4_pfifo.xml names CACHE1 DMA_TLB_TAG (3238h) and DMA_TLB_PTE (323Ch) with no fields; NVIDIA's
   resource managers never touch 3238h on NV4 and later and read or clear 323Ch when they save or reset a channel
   (29.57 nv4_mini, 71.86 nv-kernel). The pusher shows the page-table entry it fetched with at 323Ch
   (doc/hardware/nvidia-nv10.md). The case runs channel 0 in DMA mode with the puller off, from a paged pushbuffer
   object in VRAM (NV5 and later fetch from VRAM; the TNT only over the bus): page 0 at A, page 1 at B, each word pair
   a method 0200h with its own data. Checked: the words fetched and the PTE after a fetch from each page. Logged
   (INFO; no source): the tag, which page the pusher reads after page 0's PTE changes to C under a cached entry, the
   same after software clears 323Ch as the resource managers do, and 3238h's readback. On the TNT (envytools
   dma-pusher.rst: "On NV4, the DMA object has to be located in PCI or AGP memory") the same start must raise
   DMA_PUSHER (PFIFO INTR bit 12) with error 6, MEM_FAULT (DMA_STATE bits 31:29), suspend the pusher (DMA_PUSH bit
   12) and leave GET at 0. */
#define PB_A 0x420000u
#define PB_B 0x421000u
#define PB_C 0x422000u
#define I_PB 0x12030u
static u32 pb_save[3 * 1024];

static u32
pb_wait(nvr *n, u32 put)
{
    wr32(n, 0x3240, put);
    const u32 t0 = plat_ms();
    while (rd32(n, 0x3244) != put && plat_ms() - t0 < 500)
        ;
    return rd32(n, 0x3244);
}

/* The pusher, PFIFO and the pushbuffer object as they were before the case, its three pages too. */
static void
pb_restore(nvr *n, u32 pmc, const u32 *obj)
{
    wr32(n, 0x2500, 0);
    wr32(n, 0x3220, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3204, 0);
    wr32(n, 0x2504, 0);
    wr32(n, 0x2100, 0xffffffffu);
    graph_reset(n);
    wr32(n, 0x200, pmc);
    for (unsigned w = 0; w < 4; w++)
        ramin_wr(n, I_PB + 4 * w, obj[w]);
    for (u32 o = 0; o < 3 * 0x1000; o += 4)
        vwr32(n, PB_A + o, pb_save[o / 4]);
}

static void
case_dma_tlb(nvr *n)
{
    static const char *src = "envytools rnndb nv4_pfifo.xml DMA_TLB_TAG/PTE; 323Ch as NVIDIA's RMs save and clear it";
    if (n->chipset < 4 || !n->bar1 || n->bar1_size < PB_C + 0x1000) {
        skip(n, "greg-pfifo-dma-tlb", n->chipset < 4 ? "F3 is NV4 to NV15 (the RIVA 128 has its own TLB)" : "BAR1 does not reach the pushbuffer pages");
        return;
    }
    const u32 pmc = rd32(n, 0x200);
    u32       obj[4];
    for (unsigned w = 0; w < 4; w++)
        obj[w] = ramin_rd(n, I_PB + 4 * w);
    for (u32 o = 0; o < 3 * 0x1000; o += 4)
        pb_save[o / 4] = vrd32(n, PB_A + o);
    for (u32 o = 0; o < 0x1000; o += 8) {
        vwr32(n, PB_A + o, 0x00040200u);
        vwr32(n, PB_A + o + 4, 0xa0000000u | o);
        vwr32(n, PB_B + o, 0x00040200u);
        vwr32(n, PB_B + o + 4, 0xb0000000u | o);
        vwr32(n, PB_C + o, 0x00040200u);
        vwr32(n, PB_C + o + 4, 0xc0000000u | o);
    }
    /* the old jump to page 1, in A and in C, so the pusher takes it whichever page it reads */
    vwr32(n, PB_A + 0x30, 0x20000000u | 0x1000);
    vwr32(n, PB_C + 0x30, 0x20000000u | 0x1000);
    /* class 3Dh, PT_PRESENT, target 0 (VRAM), not linear; limit 1FFFh; the two PTEs, present and writable */
    ramin_wr(n, I_PB, 0x0000103d);
    ramin_wr(n, I_PB + 4, 0x1fff);
    ramin_wr(n, I_PB + 8, PB_A | 3);
    ramin_wr(n, I_PB + 12, PB_B | 3);

    graph_reset(n);
    wr32(n, 0x2500, 0);
    wr32(n, 0x3200, 0);
    wr32(n, 0x3250, 0);
    wr32(n, 0x3210, 0);
    wr32(n, 0x3270, 0);
    wr32(n, 0x2100, 0xffffffffu);
    wr32(n, 0x2504, 1);
    wr32(n, 0x3204, 0x100);
    wr32(n, 0x322c, I_PB >> 4);
    wr32(n, 0x3228, 0);
    wr32(n, 0x3244, 0);
    wr32(n, 0x3240, 0);
    wr32(n, 0x3220, 1);
    wr32(n, 0x3200, 1);
    wr32(n, 0x2500, 1);

    const u32 get1 = pb_wait(n, 0x10);
    if (n->chipset == 4) {
        const u32 intr = rd32(n, 0x2100), push = rd32(n, 0x3220), state = rd32(n, 0x3228);
        pb_restore(n, pmc, obj);
        nvr_logf("  PFIFO INTR %08x DMA_PUSH %08x DMA_STATE %08x GET %x", intr, push, state, get1);
        begin("greg-pfifo-dma-tlb-vram-nv4", "envytools docs/hw/fifo/dma-pusher.rst: on NV4 the pushbuffer's DMA object "
                                             "has to be in PCI or AGP memory; a failed read is MEM_FAULT (6)");
        verdict(n, "greg-pfifo-dma-tlb-vram-nv4",
                (intr & 0x1000) && (push & 0x1000) && (state >> 29) == 6 && get1 == 0,
                "a VRAM pushbuffer: INTR bit 12 << 16 | DMA_PUSH bit 12 | DMA_STATE error | GET moved << 31", 0x10001006u,
                (intr & 0x1000) << 16 | (push & 0x1000) | (state >> 29) | (get1 ? 0x80000000u : 0));
        return;
    }
    const u32 tag1 = rd32(n, 0x3238), pte1 = rd32(n, 0x323c);
    const u32 d0 = rd32(n, 0x3804), d1 = rd32(n, 0x380c);
    ramin_wr(n, I_PB + 8, PB_C | 3);
    const u32 get2 = pb_wait(n, 0x20);
    const u32 tag2 = rd32(n, 0x3238), pte2 = rd32(n, 0x323c), d2 = rd32(n, 0x3814);
    wr32(n, 0x323c, 0);
    const u32 get3 = pb_wait(n, 0x30);
    const u32 tag3 = rd32(n, 0x3238), pte3 = rd32(n, 0x323c), d4 = rd32(n, 0x3824);
    const u32 get4 = pb_wait(n, 0x1010);
    const u32 tag4 = rd32(n, 0x3238), pte4 = rd32(n, 0x323c), d6 = rd32(n, 0x3834);
    wr32(n, 0x3238, 0x12345000u);
    const u32 tag_rb = rd32(n, 0x3238);
    const u32 intr = rd32(n, 0x2100), state = rd32(n, 0x3228);
    pb_restore(n, pmc, obj);

    nvr_logf("  PFIFO INTR %08x DMA_STATE %08x; GET %x %x %x %x", intr, state, get1, get2, get3, get4);
    nvr_logf("  page 0 fetched: data %08x %08x, TAG %08x PTE %08x", d0, d1, tag1, pte1);
    nvr_logf("  page 0's PTE changed to C: data %08x, TAG %08x PTE %08x", d2, tag2, pte2);
    nvr_logf("  323Ch cleared: data %08x, TAG %08x PTE %08x", d4, tag3, pte3);
    nvr_logf("  after the jump to page 1: data %08x, TAG %08x PTE %08x; 3238h after writing 12345000h: %08x", d6,
             tag4, pte4, tag_rb);
    begin("greg-pfifo-dma-tlb-fetch", src);
    verdict(n, "greg-pfifo-dma-tlb-fetch", get1 == 0x10 && d0 == 0xa0000000u && d1 == 0xa0000008u,
            "the first data word from page 0", 0xa0000000u, d0);
    begin("greg-pfifo-dma-tlb-pte0", src);
    verdict(n, "greg-pfifo-dma-tlb-pte0", (pte1 & 0xfffff000u) == PB_A, "323Ch page after fetching page 0", PB_A,
            pte1 & 0xfffff000u);
    begin("greg-pfifo-dma-tlb-pte1", src);
    verdict(n, "greg-pfifo-dma-tlb-pte1", get4 == 0x1010 && (pte4 & 0xfffff000u) == PB_B,
            "323Ch page after the jump to page 1", PB_B, pte4 & 0xfffff000u);
    n->info += 4;
    nvr_logf("RESULT greg-pfifo-dma-tlb-tag INFO 3238h after page 0 %08x, after page 1 %08x", tag1, tag4);
    nvr_logf("RESULT greg-pfifo-dma-tlb-stale INFO after page 0's PTE changed under the cached entry: page %c",
             (d2 >> 28) == 0xa ? 'A' : (d2 >> 28) == 0xc ? 'C'
                                                         : '?');
    nvr_logf("RESULT greg-pfifo-dma-tlb-cleared INFO after software cleared 323Ch: page %c",
             (d4 >> 28) == 0xa ? 'A' : (d4 >> 28) == 0xc ? 'C'
                                                         : '?');
    nvr_logf("RESULT greg-pfifo-dma-tlb-tag-write INFO 3238h after writing 12345000h: %08x", tag_rb);
}

/* ---- the RIVA 128's real mode blocks: RMA, PRMFB and byte lanes ---- */

/* RMA, envytools docs/hw/bus/prma.rst: SIG (always 2B16D065h), ADDR, DATA, DATA_PARTIAL and, on NV3 only, DATA_INC
   and DATA_PARTIAL_INC, at BAR0 7100h-7117h; docs/hw/display/nv3/pcrtc.rst: ports 3D0h-3D3h reach the one CR38 bits
   3:1 pick, bit 0 enabling the port. The ELSA BIOS (C000:3663h-3736h) reads BAR0 through them: ADDR with CR38 3,
   DATA with CR38 5 from 3D2h before 3D0h, bytes back through DATA_PARTIAL (CR38 7). It unlocks the extended
   registers (SR06 57h) when 3D0h-3D1h read FFFFh, the ports' answer while SR06 locks them (riva_hw.c locks with
   99h). Reads use CR38 values with bit 0 set, as the BIOS's do. The scratch dwords are PGRAPH's two pattern bitmaps
   (400610h, 400614h: plain 32-bit storage on NV1 and NV3, envytools hwtest pgraph_state.cc; the RIVA 128 has no
   PRAMIN at 700000h, mmio.rst) and video memory 1 MiB on, unused with no driver bound; each is put back. */
enum { RMA_SIG,
       RMA_ADDR,
       RMA_DATA,
       RMA_PART,
       RMA_DATA_INC,
       RMA_PART_INC };

#define RMA_SIGNATURE 0x2b16d065u
#define RMA_SCRATCH   0x400610u
#define VRAM_SCRATCH  0x100000u

static void
rma_select(unsigned reg, int write)
{
    crtc_wr(0x38, (u8) (reg << 1 | (write ? 1 : 0)));
}

static u32
rma_in32(void)
{
    return plat_inb(0x3d0) | (u32) plat_inb(0x3d1) << 8 | (u32) plat_inb(0x3d2) << 16 | (u32) plat_inb(0x3d3) << 24;
}

static void
rma_out32(u32 v)
{
    for (unsigned i = 0; i < 4; i++)
        plat_outb((u16) (0x3d0 + i), (u8) (v >> (8 * i)));
}

/* DATA at `addr` as the BIOS reads it: the high half first. */
static u32
rma_read_bios(u32 addr)
{
    rma_select(RMA_ADDR, 1);
    rma_out32(addr);
    rma_select(RMA_DATA, 1);
    const u32 hi = plat_inb(0x3d2) | (u32) plat_inb(0x3d3) << 8;
    return plat_inb(0x3d0) | (u32) plat_inb(0x3d1) << 8 | hi << 16;
}

/* DATA_PARTIAL and DATA_INC on the scratch registers, skipped where they hold nothing. */
static void
rma_scratch_cases(nvr *n)
{
    const u32 keep0 = rd32(n, RMA_SCRATCH), keep1 = rd32(n, RMA_SCRATCH + 4);
    begin("greg-nv3-rma-partial", "envytools prma.rst DATA_PARTIAL (8/16-bit accesses); the BIOS writes bytes with it");
    wr32(n, RMA_SCRATCH, 0x11223344u);
    if (rd32(n, RMA_SCRATCH) != 0x11223344u) {
        nvr_logf("  %06x read %08x after 11223344h (PMC ENABLE %08x)", RMA_SCRATCH, rd32(n, RMA_SCRATCH), rd32(n, 0x200));
        skip(n, "greg-nv3-rma-partial", "the scratch register holds no value");
        skip(n, "greg-nv3-rma-data-inc", "the scratch register holds no value");
        wr32(n, RMA_SCRATCH, keep0);
        return;
    }
    rma_select(RMA_ADDR, 1);
    rma_out32(RMA_SCRATCH);
    rma_select(RMA_PART, 1);
    const u8 lane2 = plat_inb(0x3d2);
    plat_outb(0x3d1, 0xab);
    const u32 merged = rd32(n, RMA_SCRATCH);
    nvr_logf("  %06x 11223344h: DATA_PARTIAL 3D2h reads %02x; after ABh to 3D1h %08x", RMA_SCRATCH, lane2, merged);
    verdict(n, "greg-nv3-rma-partial", lane2 == 0x22 && merged == 0x1122ab44u, "the dword after a byte to 3D1h",
            0x1122ab44u, merged);

    begin("greg-nv3-rma-data-inc", "envytools prma.rst DATA_INC (NV3:NV4); the step of a dword inferred from its name");
    wr32(n, RMA_SCRATCH, 0x5a5a0001u);
    wr32(n, RMA_SCRATCH + 4, 0x5a5a0002u);
    rma_select(RMA_ADDR, 1);
    rma_out32(RMA_SCRATCH);
    rma_select(RMA_DATA_INC, 1);
    const u32 first = rma_in32(), second = rma_in32();
    rma_select(RMA_ADDR, 1);
    const u32 moved = rma_in32();
    nvr_logf("  two DATA_INC reads from %06x: %08x %08x; ADDR then %08x", RMA_SCRATCH, first, second, moved);
    verdict(n, "greg-nv3-rma-data-inc", first == 0x5a5a0001u && second == 0x5a5a0002u, "the second DATA_INC read",
            0x5a5a0002u, second);
    wr32(n, RMA_SCRATCH, keep0);
    wr32(n, RMA_SCRATCH + 4, keep1);
}

static void
case_rma(nvr *n)
{
    static const char *src = "envytools prma.rst (SIG, ADDR, DATA, DATA_PARTIAL, *_INC on NV3) and nv3 pcrtc.rst (CR38)";
    if (n->chipset != 3) {
        skip(n, "greg-nv3-rma", "the real mode access window is the RIVA 128's");
        return;
    }
    crtc_wr(0x1f, 0x57);
    seq_wr(6, 0x57);
    const u8 cr38 = crtc_rd(0x38);

    begin("greg-nv3-rma-sig", src);
    const u32 sig_bar0 = rd32(n, 0x7100);
    rma_select(RMA_SIG, 1);
    const u32 sig_port = rma_in32();
    nvr_logf("  7100h %08x, 3D0h-3D3h (CR38 1) %08x", sig_bar0, sig_port);
    verdict(n, "greg-nv3-rma-sig", sig_bar0 == RMA_SIGNATURE && sig_port == RMA_SIGNATURE,
            "SIG at 7100h and through the ports", RMA_SIGNATURE, sig_bar0 != RMA_SIGNATURE ? sig_bar0 : sig_port);

    begin("greg-nv3-rma-lock", "ELSA BIOS: unlocks (SR06 57h) when 3D0h-3D1h read FFFFh; riva_hw.c locks with 99h");
    seq_wr(6, 0x99);
    const u32 locked = rma_in32();
    seq_wr(6, 0x57);
    const u32 unlocked = rma_in32();
    nvr_logf("  SIG through the ports: locked %08x, unlocked again %08x", locked, unlocked);
    verdict(n, "greg-nv3-rma-lock", locked == 0xffffffffu && unlocked == RMA_SIGNATURE,
            "3D0h-3D3h while SR06 locks them", 0xffffffffu, locked);

    begin("greg-nv3-rma-read", "ELSA BIOS C000:3663h-3736h: ADDR (CR38 3), DATA (CR38 5) from 3D2h before 3D0h");
    static const u32 regs[3] = { 0x000000, 0x100000, 0x101000 }; /* BOOT_0, PFB_BOOT_0, the straps */
    int              same    = 1;
    u32              want = 0, got = 0;
    for (unsigned i = 0; i < 3; i++) {
        const u32 bios    = rma_read_bios(regs[i]);
        const u32 ordered = rma_in32();
        const u32 direct  = rd32(n, regs[i]);
        nvr_logf("  %06x: BAR0 %08x, DATA high half first %08x, low byte first %08x", regs[i], direct, bios, ordered);
        if (same && (bios != direct || ordered != direct)) {
            same = 0;
            want = direct;
            got  = bios != direct ? bios : ordered;
        }
    }
    verdict(n, "greg-nv3-rma-read", same, "DATA against BAR0", want, got);

    begin("greg-nv3-rma-write-enable", "envytools nv3 pcrtc.rst: CR38 bit 0 enables port 3D0h");
    rma_select(RMA_ADDR, 1);
    rma_out32(0x101000);
    rma_select(RMA_ADDR, 0);
    rma_out32(0x000200);
    rma_select(RMA_ADDR, 1);
    const u32 addr = rma_in32();
    verdict(n, "greg-nv3-rma-write-enable", addr == 0x101000, "ADDR after writes with CR38 bit 0 clear", 0x101000,
            addr);

    rma_scratch_cases(n);

    /* No source says where an ADDR of 16 MiB and up goes; the model takes BAR1. */
    begin("greg-nv3-rma-bar1", "no source: ADDR from 16 MiB (the model: BAR1)");
    if (!n->bar1) {
        skip(n, "greg-nv3-rma-bar1", "BAR1 not mapped");
    } else {
        const u32 keep = vrd32(n, VRAM_SCRATCH);
        vwr32(n, VRAM_SCRATCH, 0);
        rma_select(RMA_ADDR, 1);
        rma_out32((16u << 20) + VRAM_SCRATCH);
        rma_select(RMA_DATA, 1);
        rma_out32(0xc33c5aa5u);
        const u32 landed = vrd32(n, VRAM_SCRATCH);
        vwr32(n, VRAM_SCRATCH, keep);
        n->info++;
        nvr_logf("RESULT greg-nv3-rma-bar1 INFO C33C5AA5h written at ADDR %08x: BAR1 %06x reads %08x",
                 (16u << 20) + VRAM_SCRATCH, VRAM_SCRATCH, landed);
    }
    crtc_wr(0x38, cr38);
}

/* PRMFB: envytools rnndb nv_vga.xml has it at BAR0 A0000h-BFFFFh from NV3 on, and nv1-vram.rst names it the host's
   access to the VGA memory area. A byte written through it must read back through the legacy window at the same
   address (/dev/mem), and the other way round. The address is 7F00h into the window GR06 maps (past an 80x25 text
   screen), put back after. */
static void
case_prmfb(nvr *n)
{
    static const char *id = "greg-nv3-prmfb";
    begin(id, "envytools rnndb nv_vga.xml PRMFB (A0000h, NV3-), nv1-vram.rst: host access to the VGA memory area");
    if (n->chipset != 3) {
        skip(n, id, "a RIVA 128 case (the later chips' PRMFB is not in the matrix)");
        return;
    }
    if (!n->vga) {
        skip(n, id, "/dev/mem's VGA window not mapped");
        return;
    }
    static const u32 bases[4] = { 0, 0, 0x10000, 0x18000 };
    plat_outb(0x3ce, 6);
    const u8  gr06 = plat_inb(0x3cf);
    const u32 off  = bases[(gr06 >> 2) & 3] + 0x7f00;
    const u8  keep = n->vga[off];
    wr8(n, 0xa0000 + off, 0x5a);
    const u8 legacy = n->vga[off];
    n->vga[off]     = 0xa5;
    const u8 bar0   = rd8(n, 0xa0000 + off);
    n->vga[off]     = keep;
    nvr_logf("  GR06 %02x, window offset %05x: 5Ah through BAR0 reads %02x at A0000h + offset; A5h there reads %02x "
             "through BAR0",
             gr06, off, legacy, bar0);
    verdict(n, id, legacy == 0x5a && bar0 == 0xa5, "the legacy window and BAR0's PRMFB", 0x5aa5,
            (u32) legacy << 8 | bar0);
}

/* Byte and word writes into a register: the ELSA BIOS's POST writes PFB_BOOT_0, PBUS 1084h and the PLLs at
   680504h-68050Fh a byte at a time (DATA_PARTIAL; NV4_TRACE of POST), and the drivers read the whole values back, so
   a register takes a byte lane alone (inferred). The case writes lane 2 of 1084h, which keeps every bit
   (greg-pbus-1084-rmw), then lanes 2-3 as a word, and puts it back. */
static void
case_lanes(nvr *n)
{
    static const char *id = "greg-nv3-bar0-lanes";
    begin(id, "ELSA BIOS POST writes 100000h, 1084h, 680504h-68050Fh by bytes; the drivers read them whole (inferred)");
    if (n->chipset != 3) {
        skip(n, id, "a RIVA 128 case");
        return;
    }
    const u32 keep = rd32(n, 0x1084);
    wr8(n, 0x1086, 0x5a);
    const u32 byte = rd32(n, 0x1084);
    wr16(n, 0x1086, 0xa55a);
    const u32 word = rd32(n, 0x1084);
    wr32(n, 0x1084, keep);
    const u32 want_byte = (keep & 0xff00ffffu) | 0x005a0000u, want_word = (keep & 0x0000ffffu) | 0xa55a0000u;
    nvr_logf("  1084h %08x; after 5Ah to 1086h %08x; after A55Ah to 1086h %08x", keep, byte, word);
    verdict(n, id, byte == want_byte && word == want_word, "1084h after a byte and a word to its upper half",
            want_word, byte != want_byte ? byte : word);
}

/* N3M012: the RIVA 128's PMC_ENABLE from reset is 11111111h, every engine on (NT4 nv3_mini stateMc). Read before
   any case writes the board; the BIOS's POST may have written it since, and then the value is logged (INFO). */
static void
case_nv3_enable_boot(nvr *n)
{
    static const char *id = "greg-nv3-pmc-enable-boot";
    if (n->chipset != 3)
        return;
    begin(id, "NT4 nv3_mini stateMc: PMC_ENABLE 11111111h from reset");
    const u32 enable = rd32(n, 0x200);
    if (enable == 0x11111111u)
        verdict(n, id, 1, "PMC_ENABLE before any case", 0x11111111u, enable);
    else
        info(n, id, "PMC_ENABLE before any case, not the reset value (POST wrote it)", enable);
}

void
nvr_run_registers(nvr *n)
{
    case_nv3_enable_boot(n); /* first: PMC_ENABLE as no case has written it */
    case_rom_copy(n);        /* then PRAMIN as POST left it */
    case_intr_line(n);
    case_wr_prot(n);
    case_tiling(n);
    case_patch(n);
    case_pbus(n);
    case_debug0(n);
    case_dma_tlb(n);
    case_rma(n);
    case_prmfb(n);
    case_lanes(n);
    nvr_run_bus(n);
    nvr_run_fifo(n);
    nvr_run_graph(n);
    nvr_run_display(n);
    nvr_run_class(n);
}

/* ---- V2: the cursor image in instance memory ---- */

/* NVIDIA's own code in Linux keeps the TNT and TNT2 cursor in instance memory. In riva_hw.c (rivafb, "Copyright
   1993-1999 NVIDIA, Corporation"), NV_ARCH_04 sets CR30 = 00h, CR31 = FCh, CR2F = 00h and writes the 32x32 A1R5G5B5
   image at PRAMIN[10000h/4 - 800h/4], with PRAMIN at BAR0 + 710000h: instance memory 1F800h. In nv_hw.c and
   nv_setup.c (nvidiafb, "Copyright 1993-2003 NVIDIA, Corporation"), NV_ARCH_04 sets CR31 = BCh and the image goes
   at PRAMIN[1E00h]: instance memory 17800h. Either way CR31 bits 7:2 give address bits 16:11, and CR30 bit 7 is
   clear. ShowHideCursor sets CR31 bit 0, and the position, x | y << 16, goes to PRAMDAC 680300h. NV_ARCH_10 sets CR30
   bit 7 and keeps the image in video memory. With the fbdev driver's mode up, this shows a 32x32 opaque red image
   (A1R5G5B5 FC00h) at (64,64) from the address the driver programmed, for the host to find in a screenshot, or
   hides it; either way it returns after two vertical retraces, so the job's screenshot is not a race. */
void
nvr_cursor(nvr *n, int on)
{
    static const char *id = "greg-cursor-image";
    begin(id, "riva_hw.c/nv_hw.c NV_ARCH_04: CR30 bit 7 clear, image in instance memory at CR31 bits 7:2 << 11");
    if (n->chipset < 4) {
        skip(n, id, "the RIVA 128's cursor is in instance memory by design (modelled)");
        return;
    }
    crtc_wr(0x1f, 0x57);
    const u8  cr2f = crtc_rd(0x2f), cr30 = crtc_rd(0x30), cr31 = crtc_rd(0x31);
    const u32 addr  = (u32) cr2f << 24 | (u32) (cr30 & 0x7f) << 17 | (u32) (cr31 & 0xfc) << 9;
    const int ramin = !(cr30 & 0x80);
    nvr_logf("  CR2F %02x CR30 %02x CR31 %02x: the image at %s %x; 680300h %08x", cr2f, cr30, cr31,
             ramin ? "instance memory" : "VRAM", addr, rd32(n, 0x680300));
    if (!on) {
        crtc_wr(0x31, cr31 & ~1);
        wait_retraces(2);
        n->info++;
        nvr_logf("RESULT %s INFO hidden", id);
        return;
    }
    if (!ramin && (!n->bar1 || addr + 2048 > n->bar1_size)) {
        skip(n, id, "the VRAM address is outside BAR1");
        return;
    }
    for (u32 o = 0; o < 2048; o += 4) {
        if (ramin)
            ramin_wr(n, addr + o, 0xfc00fc00u);
        else
            vwr32(n, addr + o, 0xfc00fc00u);
    }
    wr32(n, 0x680300, 64u << 16 | 64);
    crtc_wr(0x31, cr31 | 1);
    wait_retraces(2);
    n->info++;
    nvr_logf("RESULT %s INFO shown: 32x32 FC00h at (64,64) from %s %x (the screenshot decides)", id,
             ramin ? "instance memory" : "VRAM", addr);
}
