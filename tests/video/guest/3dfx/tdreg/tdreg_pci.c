/* tdreg_pci.c: suite pci, the PCI configuration space of each chip as its specification lays it out: which bits keep
   what is written, which read fixed values, the BAR sizes and the capability list. A register is written with all
   ones (or the value the specification probes it with), then with zeros where that is safe, and put back before
   anything else touches the board. A BAR is never written with zeros: it would decode over system memory.

   Sources: SST-1 spec r1.61 and Voodoo2 spec r1.16 chapter 6, Banshee spec r1.1 chapter 3, Voodoo3 spec r1.0
   chapter 15; 3dfx's INF files where a specification copied another chip's value. */
#include "tdreg.h"

typedef struct row_t {
    unsigned int chips;
    uint8_t      reg;
    uint8_t      bytes;
    uint8_t      zero;       /* also written with zeros */
    uint32_t     probe;      /* written first; all ones when 0 */
    uint32_t     rw;         /* bits that keep what is written */
    uint32_t     fixed_mask; /* bits that read fixed_value, or fixed_alt where a strap picks between two */
    uint32_t     fixed_value;
    uint32_t     fixed_alt;
    const char  *id;
    const char  *source;
} row_t;

#define ONE(v) (v), (v)

static const row_t rows[] = {
    { CHIPS_ALL, 0x00, 2, 0, 0, 0, 0xffff, ONE(0x121a), "pci-vendor", "SST-1 6.1, Voodoo2 6.1, Banshee 3.1, Voodoo3 15.1" },
    { CHIP_V1, 0x02, 2, 0, 0, 0, 0xffff, ONE(0x0001), "pci-device", "SST-1 6.2; voodoo.inf DEV_0001" },
    { CHIP_V2, 0x02, 2, 0, 0, 0, 0xffff, ONE(0x0002), "pci-device", "voodoo2.inf DEV_0002 (the Voodoo2 spec's 6.2 copies SST-1's 1)" },
    { CHIP_BANSHEE, 0x02, 2, 0, 0, 0, 0xffff, ONE(0x0003), "pci-device", "Banshee 3.2" },
    { CHIP_V3, 0x02, 2, 0, 0, 0, 0xffff, ONE(0x0005), "pci-device", "Voodoo3.inf DEV_0005 (the Voodoo3 spec's 15.2 copies Banshee's 3)" },
    { CHIPS_SST, 0x04, 2, 1, 0, 0x0002, 0xfffd, ONE(0), "pci-command", "SST-1 6.3, Voodoo2 6.3: bit 1 read/write, the rest read-only 0" },
    { CHIPS_H3, 0x04, 2, 1, 0, 0x0023, 0xff58, ONE(0), "pci-command",
     "Banshee 3.3, Voodoo3 15.3: bits 0, 1 and 5 read/write, 15:6 and 4:3 read-only 0 (7 strapped; 2, bus master, "
      "left out: the specification copies SST-1's, and AGP boards master)" },
    { CHIP_V1, 0x06, 2, 0, 0, 0, 0xffff, ONE(0), "pci-status", "SST-1 6.4: hardwired 0" },
    { CHIP_V2, 0x06, 2, 0, 0, 0, 0xf95f, ONE(0), "pci-status", "Voodoo2 6.4: 0 but the strapped 5, 7 and 10:9" },
    { CHIPS_H3, 0x06, 2, 0, 0, 0, 0xf95f, ONE(0x0010), "pci-status",
     "Banshee 3.4, Voodoo3 15.4: new capabilities 1, the abort and error bits 0 after a write of ones (5, 7 and 10:9 strapped)" },
    { CHIP_V1, 0x08, 4, 0, 0, 0, 0, ONE(0), "pci-class", "SST-1 6.6 has 0; boards report Voodoo2's 040000h (no source decides)" },
    { CHIP_V2, 0x08, 4, 0, 0, 0, 0xffffff00, 0x03800000, 0x04000000, "pci-class",
     "Voodoo2 6.6: 038000h (display, not VGA) or 040000h (video multimedia) by strap" },
    { CHIPS_H3, 0x08, 4, 0, 0, 0, 0xffffff00, ONE(0x03000000), "pci-class", "Banshee 3.6, Voodoo3 15.6: VGA display controller" },
    { CHIPS_ALL, 0x0c, 1, 0, 0, 0, 0xff, ONE(0), "pci-cache-line", "SST-1 6.7, Banshee 3.7: hardwired 0" },
    { CHIPS_SST, 0x0d, 1, 0, 0, 0, 0xff, ONE(0), "pci-latency", "SST-1 6.8, Voodoo2 6.8: hardwired 0" },
    { CHIPS_H3, 0x0d, 1, 0, 0, 0, 0, ONE(0), "pci-latency", "Banshee 3.8 has it hardwired 0; AGP boards keep a latency (no source decides)" },
    { CHIPS_ALL, 0x0e, 1, 0, 0, 0, 0xff, ONE(0), "pci-header", "SST-1 6.9, Banshee 3.9: single function, type 0" },
    { CHIPS_ALL, 0x0f, 1, 0, 0, 0, 0xff, ONE(0), "pci-bist", "SST-1 6.10, Banshee 3.10: hardwired 0" },
    { CHIPS_SST, 0x10, 4, 0, 0, 0xff000000, 0x00ffffff, ONE(0), "pci-bar0", "SST-1 6.11, Voodoo2 6.11: 16 MiB of memory" },
    { CHIPS_H3, 0x10, 4, 0, 0, 0xfe000000, 0x01ffffff, ONE(0), "pci-bar0", "Banshee 3.11, Voodoo3 15.11: 32 MiB of memory (registers)" },
    { CHIPS_H3, 0x14, 4, 0, 0, 0xfe000000, 0x01ffffff, ONE(0x8), "pci-bar1",
     "Banshee 3.12, Voodoo3 15.12: 32 MiB of prefetchable memory (LFB)" },
    { CHIPS_H3, 0x18, 4, 0, 0, 0xffffff00, 0xff, ONE(0x01), "pci-bar2", "Banshee 3.13, Voodoo3 15.13: 256 bytes of I/O" },
    { CHIPS_H3, 0x2c, 4, 0, 0, 0, 0, ONE(0), "pci-subsystem", "Banshee 3.14-3.15: loaded from the ROM" },
    { CHIPS_H3, 0x30, 4, 0, 0xfffffffe, 0xffff0000, 0x7fff, ONE(0), "pci-rom-bar",
     "Banshee 3.16, Voodoo3 15.16: 32 or 64 KiB by strap, probed with fffffffeh" },
    { CHIPS_H3, 0x34, 1, 0, 0, 0, 0xff, 0x54, 0x60, "pci-capabilities", "Banshee 3.17, Voodoo3 15.17: 54h with AGP, else 60h" },
    { CHIPS_ALL, 0x3c, 1, 1, 0, 0xff, 0, ONE(0), "pci-interrupt-line", "SST-1 6.12, Banshee 3.18: read/write" },
    { CHIPS_ALL, 0x3d, 1, 0, 0, 0, 0xff, ONE(0x01), "pci-interrupt-pin", "SST-1 6.13, Banshee 3.19: INTA#" },
    { CHIPS_SST, 0x3e, 1, 0, 0, 0, 0xff, ONE(0), "pci-min-gnt", "SST-1 6.14, Voodoo2 6.14: hardwired 0" },
    { CHIPS_SST, 0x3f, 1, 0, 0, 0, 0xff, ONE(0), "pci-max-lat", "SST-1 6.15, Voodoo2 6.15: hardwired 0" },
    { CHIPS_H3, 0x3e, 2, 0, 0, 0, 0, ONE(0), "pci-min-gnt-max-lat",
     "Banshee 3.20-3.21 have them hardwired 0; AGP boards report bursts (no source decides)" },
    { CHIPS_H3, 0x40, 4, 1, 0, 0xfffffff0, 0, ONE(0), "pci-fab-id", "Banshee 3.22, Voodoo3 15.22: 3:0 the fab, 31:4 scratch" },
    { CHIP_V2 | CHIPS_H3, 0x50, 4, 1, 0, 0xffffffff, 0, ONE(0), "pci-cfg-scratch", "Voodoo2 6.19, Banshee 3.24: scratch" },
};

static void
check_row(const board_t *b, const row_t *r)
{
    const uint32_t width = (r->bytes == 4) ? 0xffffffff : ((1u << (8 * r->bytes)) - 1);
    const uint32_t probe = (r->probe ? r->probe : 0xffffffff) & width;
    const uint32_t saved = pci_read(b->fn, r->reg, r->bytes);
    uint32_t       ones;
    uint32_t       zeros = 0;

    pci_write(b->fn, r->reg, r->bytes, probe);
    ones = pci_read(b->fn, r->reg, r->bytes);
    if (r->zero) {
        pci_write(b->fn, r->reg, r->bytes, 0);
        zeros = pci_read(b->fn, r->reg, r->bytes);
    }
    pci_write(b->fn, r->reg, r->bytes, saved);

    tdr_case(r->id, r->source);
    tdr_note("%02xh was %08x, %08x after %08x", r->reg, saved, ones, probe);
    if (!r->rw && !r->fixed_mask)
        tdr_info("value", saved);
    if (r->rw) {
        tdr_check("written bits keep ones", r->rw & probe, ones & r->rw);
        if (r->zero)
            tdr_check("written bits keep zeros", 0, zeros & r->rw);
    }
    if (r->fixed_mask) {
        const uint32_t got  = ones & r->fixed_mask;
        const uint32_t want = (got == (r->fixed_alt & r->fixed_mask)) ? r->fixed_alt : r->fixed_value;

        tdr_check("fixed bits", want & r->fixed_mask, got);
        if (r->zero)
            tdr_check("fixed bits after zeros", want & r->fixed_mask, zeros & r->fixed_mask);
    }
}

/* The capability list of a Banshee or Voodoo3: AGP at 54h when strapped for it, then ACPI at 60h, the end. The ACPI
   power state takes only D0 and D3. */
static void
check_capabilities(const board_t *b)
{
    const uint32_t at    = pci_read(b->fn, 0x34, 1);
    const uint32_t acpi  = pci_read(b->fn, 0x60, 4);
    const uint32_t state = pci_read(b->fn, 0x64, 4);
    uint32_t       d1;
    uint32_t       d3;

    if (at == 0x54) {
        const uint32_t agp = pci_read(b->fn, 0x54, 4);
        const uint32_t sts = pci_read(b->fn, 0x58, 4);

        tdr_case("pci-agp", "Banshee 3.26-3.27, Voodoo3 15.26-15.27: AGP capability 2, next 60h; 4 GiB; 7 requests");
        tdr_check("capability id and next", 0x6002, agp & 0xffff);
        tdr_info("revision", (agp >> 16) & 0xff);
        tdr_check("4 GiB", 0x20, sts & 0x20);
        tdr_check("request depth", 0x07000000, sts & 0xff000000);
        tdr_info("rates", sts & 3);
        tdr_info("sideband", (sts >> 9) & 1);
    }
    tdr_case("pci-acpi", "Banshee 3.29, Voodoo3 15.29: ACPI capability 1, the list's end, version 1, DSI");
    tdr_check("capability id and next", 0x0001, acpi & 0xffff);
    tdr_check("version", 1, (acpi >> 16) & 7);
    tdr_check("DSI", 1, (acpi >> 21) & 1);

    pci_write(b->fn, 0x64, 4, (state & ~3u) | 1);
    d1 = pci_read(b->fn, 0x64, 4);
    pci_write(b->fn, 0x64, 4, (state & ~3u) | 3);
    d3 = pci_read(b->fn, 0x64, 4);
    pci_write(b->fn, 0x64, 4, state & ~3u);
    tdr_case("pci-acpi-power", "Banshee 3.30, Voodoo3 15.30: the power state takes writes of 0 and 3 only");
    tdr_check("a write of D1 is not taken", state & 3, d1 & 3);
    tdr_check("D3 is taken", 3, d3 & 3);
    tdr_check("D0 again", 0, pci_read(b->fn, 0x64, 4) & 3);
}

/* cfgStatus reads what the memory-mapped status register reads, taken between two reads of it that agree. */
static void
check_cfg_status(const board_t *b)
{
    tdr_case("pci-cfg-status", "SST-1 6.18, Voodoo2 6.18, Banshee 3.23, Voodoo3 15.23: the memory-mapped status register");
    for (int i = 0; i < 1000; i++) {
        const uint32_t before = reg_read(b, 0);
        const uint32_t alias  = pci_read(b->fn, 0x4c, 4);

        if (reg_read(b, 0) == before) {
            tdr_check("status", before, alias);
            return;
        }
    }
    tdr_skip("the status register never held still");
}

static void
run(board_t *b)
{
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
        if (rows[i].chips & b->chip)
            check_row(b, &rows[i]);
    check_cfg_status(b);
    if (b->chip & CHIPS_H3)
        check_capabilities(b);
}

const suite_t suite_pci = { "pci", CHIPS_ALL, run };
