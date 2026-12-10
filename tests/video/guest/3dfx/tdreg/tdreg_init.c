/* tdreg_init.c: suite init, what a driver does before it draws. On Voodoo Graphics and Voodoo2: initEnable's gate on
   the fbiInit registers, an external DAC register written through dacData and read back through fbiInit2's remap, and
   the status register of an idle chip. On Banshee and Voodoo3: the idle status register.

   Sources: SST-1 spec r1.61 5.1, 5.45, 5.48 and 6.16; Voodoo2 spec r1.16 5.1 and 6.16; Banshee spec r1.1 4.1. */
#include "tdreg.h"

#define SST_STATUS     0x000
#define SST_NOP_CMD    0x120
#define SST_FBI_INIT1  0x214
#define SST_FBI_INIT2  0x218
#define SST_FBI_INIT3  0x21c
#define SST_DAC_DATA   0x22c
#define INIT_ENABLE    0x40
#define INIT_WRITES    0x1 /* fbiInit0-3 take writes */
#define INIT_REMAP     0x4 /* fbiInit2 and 3 read dacRead and videoChecksum */
#define DAC_READ       0x800
#define STATUS_BUSY    0x200
#define STATUS_RETRACE 0x40  /* 0 in vertical retrace */
#define VIDEO_RESET    0x100 /* fbiInit1: the video unit held in reset */
#define POLLS          1000000

/* Waits for the chip to go idle after a NOP flushes its pipeline (SST-1 12.3: the NOP first). */
static int
idle(const board_t *b)
{
    if (b->chip & CHIPS_SST)
        reg_write(b, SST_NOP_CMD, 0);
    for (int i = 0; i < POLLS; i++)
        if (!(reg_read(b, SST_STATUS) & STATUS_BUSY))
            return 1;
    return 0;
}

/* SST-1 5.48: the external DAC's register bus is the memory bus, so it is touched idle, with the video unit in reset
   or in vertical retrace. */
static int
dac_ready(const board_t *b)
{
    if (reg_read(b, SST_FBI_INIT1) & VIDEO_RESET)
        return idle(b);
    for (int i = 0; i < POLLS; i++)
        if (!(reg_read(b, SST_STATUS) & STATUS_RETRACE))
            return idle(b);
    return 0;
}

static void
check_gate(const board_t *b)
{
    const uint32_t enable = pci_read(b->fn, INIT_ENABLE, 4);
    const uint32_t old    = reg_read(b, SST_FBI_INIT3);
    const uint32_t probe  = old ^ 0xffc00000; /* 31:22, the Y origin swap value */
    uint32_t       closed;
    uint32_t       open;

    pci_write(b->fn, INIT_ENABLE, 4, enable & ~INIT_WRITES);
    reg_write(b, SST_FBI_INIT3, probe);
    closed = reg_read(b, SST_FBI_INIT3);
    pci_write(b->fn, INIT_ENABLE, 4, enable | INIT_WRITES);
    reg_write(b, SST_FBI_INIT3, probe);
    open = reg_read(b, SST_FBI_INIT3);
    reg_write(b, SST_FBI_INIT3, old);
    pci_write(b->fn, INIT_ENABLE, 4, enable);

    tdr_case("init-gate", "SST-1 5.45 and 6.16, Voodoo2 6.16: fbiInit3 takes writes only with initEnable bit 0");
    tdr_check("closed gate keeps fbiInit3", old, closed);
    tdr_check("open gate writes fbiInit3", probe & 0xffc00000, open & 0xffc00000);
}

/* An external DAC register round trip: the write address register (RS 0) of a VGA DAC reads back what was written. */
static void
check_dac(const board_t *b)
{
    const uint32_t enable = pci_read(b->fn, INIT_ENABLE, 4);
    uint32_t       normal;
    uint32_t       remapped;
    uint32_t       after;

    tdr_case("init-dac-read", "SST-1 5.48 and 6.16: a DAC read lands in fbiInit2 7:0 under initEnable bit 2");
    if (!dac_ready(b)) {
        tdr_skip("video running and no vertical retrace");
        return;
    }
    normal = reg_read(b, SST_FBI_INIT2);
    reg_write(b, SST_DAC_DATA, (0 << 8) | 0x5a);
    reg_write(b, SST_DAC_DATA, DAC_READ | (0 << 8));
    idle(b);
    pci_write(b->fn, INIT_ENABLE, 4, enable | INIT_REMAP);
    remapped = reg_read(b, SST_FBI_INIT2);
    tdr_info("fbiInit3 remapped to videoChecksum", reg_read(b, SST_FBI_INIT3));
    pci_write(b->fn, INIT_ENABLE, 4, enable & ~INIT_REMAP);
    after = reg_read(b, SST_FBI_INIT2);
    pci_write(b->fn, INIT_ENABLE, 4, enable);

    tdr_check("write address read back", 0x5a, remapped & 0xff);
    tdr_check("fbiInit2 without the remap", normal, after);
}

static void
check_status(const board_t *b)
{
    const int sst = (b->chip & CHIPS_SST) != 0;
    uint32_t  status;

    tdr_case("init-status-idle", sst ? "SST-1 5.1, Voodoo2 5.1: an idle chip's FIFOs empty, nothing busy, no swaps" : "Banshee 4.1: an idle chip's FIFO empty, nothing busy, no swaps");
    if (!idle(b)) {
        tdr_skip("never idle");
        return;
    }
    status = reg_read(b, SST_STATUS);
    if (sst) {
        tdr_check("PCI FIFO free", 0x3f, status & 0x3f);
        tdr_check("busy", 0, status & 0x380);
        tdr_check("memory FIFO free", 0xffff, (status >> 12) & 0xffff);
        tdr_info("displayed buffer", (status >> 10) & 3);
    } else {
        tdr_check("PCI FIFO free and not busy", 0x1f, status & 0x3f);
        tdr_check("busy, 2D and command FIFOs", 0, status & 0x1f80);
    }
    tdr_check("swaps pending", 0, (status >> 28) & 7);
}

static void
run(board_t *b)
{
    if (b->chip & CHIPS_SST) {
        check_gate(b);
        check_dac(b);
    }
    check_status(b);
}

const suite_t suite_init = { "init", CHIPS_ALL, run };
