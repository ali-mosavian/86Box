/* tdreg_timing.c: suite timing, how long the chip takes by the guest's own clock. A FASTFILL of 640x480 keeps the
   status register busy for its pixels at two a clock of the graphics core, however fast the host runs; a swap that
   waits for a retrace stays pending in the status register until the vertical retrace, and is done in it.

   Sources: SST-1 spec r1.61 chapter 2 (a 50 MHz graphics clock, FASTFILL at two pixels a clock) and 5.1; Voodoo2 spec
   r1.16 5.1 and its performance table (FASTFILL two pixels a clock); Banshee spec r1.1 4.1 and pllCtrl1 (the graphics
   clock's PLL); Voodoo3 spec r1.0 (a 143 MHz core). A Voodoo2 board runs its graphics clock at 90 MHz, as Glide sets
   it; a Banshee whose BIOS left pllCtrl1 unset is taken at 100 MHz. */
#include "tdreg.h"

#define SST_STATUS       0x000
#define SST_FBZ_MODE     0x110
#define SST_CLIP_LR      0x118
#define SST_CLIP_Y       0x11c
#define SST_NOP_CMD      0x120
#define SST_FASTFILL_CMD 0x124
#define SST_SWAPBUFFER   0x128
#define SST_COLOR1       0x148
#define SST_COL_BUFFER   0x1ec /* Banshee core: the colour buffer's address and stride */
#define SST_COL_STRIDE   0x1f0
#define SST_SWAP_PENDING 0x24c     /* Banshee core: counts a swap in the status register */
#define H3_3D            0x200000u /* the Banshee core's 3D registers in BAR0 */
#define H3_PLL_CTRL1     0x44      /* the Banshee core's graphics clock PLL, in BAR0's I/O remap */
#define STATUS_BUSY      0x200
#define STATUS_RETRACE   0x40 /* 0 in vertical retrace */
#define FBZ_RGB_WMASK    0x200
#define FBZ_DRAW_BACK    0x4000
#define WIDTH            640
#define HEIGHT           480
#define FILL_BUFFER      0x200000u /* Banshee core: a colour buffer past the text screen */
#define FILL_CLOCKS      (WIDTH * HEIGHT / 2)
#define POLLS            10000000

static uint32_t tsc_khz;

/* The 3D register at offset on this chip. */
static uint32_t
reg3d(const board_t *b, uint32_t offset)
{
    return ((b->chip & CHIPS_H3) ? H3_3D : 0) + offset;
}

/* The graphics clock in kHz: a Banshee core's from pllCtrl1, 14.318 MHz times (N + 2) / ((M + 2) * 2^K), unless the
   BIOS left it unset. */
static uint32_t
chip_khz(const board_t *b)
{
    uint32_t pll;

    switch (b->chip) {
        case CHIP_V1:
            return 50000;
        case CHIP_V2:
            return 90000;
        default:
            pll = reg_read(b, H3_PLL_CTRL1);
            if (!pll)
                return (b->chip == CHIP_V3) ? 143000 : 100000;
            return (uint32_t) (14318u * (((pll >> 8) & 0xff) + 2) / ((((pll >> 2) & 0x3f) + 2) << (pll & 3)));
    }
}

static int
idle(const board_t *b)
{
    reg_write(b, reg3d(b, SST_NOP_CMD), 0);
    for (int i = 0; i < POLLS; i++)
        if (!(reg_read(b, SST_STATUS) & STATUS_BUSY))
            return 1;
    return 0;
}

/* Microseconds of the guest's clock since start, in 32 bits for up to an hour at 1 GHz. */
static uint32_t
us_since(uint64_t start)
{
    const uint32_t cycles = (uint32_t) (rdtsc() - start);

    return cycles / tsc_khz * 1000u + cycles % tsc_khz * 1000u / tsc_khz;
}

/* A FASTFILL of 640x480 into the back buffer, timed from its write until the status register reads idle. */
static void
check_fastfill(const board_t *b)
{
    const uint32_t want = FILL_CLOCKS * 1000u / chip_khz(b);
    uint64_t       start;
    uint32_t       got;
    int            done = 0;

    tdr_case("timing-fastfill", "SST-1 r1.61 chapter 2 and 5.1, Voodoo2 r1.16's performance table, Banshee r1.1 4.1: busy "
                                "for a FASTFILL's pixels at two a graphics clock");
    if (!idle(b)) {
        tdr_skip("never idle");
        return;
    }
    if (b->chip & CHIPS_H3) {
        reg_write(b, reg3d(b, SST_COL_BUFFER), FILL_BUFFER);
        reg_write(b, reg3d(b, SST_COL_STRIDE), WIDTH * 2);
    }
    reg_write(b, reg3d(b, SST_FBZ_MODE), FBZ_RGB_WMASK | FBZ_DRAW_BACK);
    reg_write(b, reg3d(b, SST_CLIP_LR), WIDTH);
    reg_write(b, reg3d(b, SST_CLIP_Y), HEIGHT);
    reg_write(b, reg3d(b, SST_COLOR1), 0x00204080);
    if (!idle(b)) {
        tdr_skip("never idle");
        return;
    }
    start = rdtsc();
    reg_write(b, reg3d(b, SST_FASTFILL_CMD), 0);
    for (int i = 0; i < POLLS && !done; i++)
        done = !(reg_read(b, SST_STATUS) & STATUS_BUSY);
    got = us_since(start);
    tdr_info("graphics clock, kHz", chip_khz(b));
    tdr_info("expected, us", want);
    tdr_info("busy, us", got);
    tdr_check("went idle", 1, done);
    tdr_check("busy within 10% of the fill's time", 1, (got * 10 >= want * 9) && (got * 10 <= want * 11));
}

/* Whether the display runs: the retrace bit falls and rises within 100 ms. */
static int
video_runs(const board_t *b)
{
    const uint64_t start = rdtsc();
    int            seen  = 0;

    while (us_since(start) < 100000) {
        const int in_retrace = !(reg_read(b, SST_STATUS) & STATUS_RETRACE);

        if (seen == 0 && in_retrace)
            seen = 1;
        else if (seen == 1 && !in_retrace)
            return 1;
    }
    return 0;
}

/* A swap that waits for a retrace, written as the display leaves one: pending until the next retrace, and done in it. */
static void
check_swap(const board_t *b)
{
    uint32_t status = 0;
    uint32_t pending;
    int      done = 0;

    tdr_case("timing-swap", "SST-1 r1.61 5.1 and 5.20, Banshee r1.1 4.1: a swap waiting for a vertical retrace stays "
                            "pending until it");
    if (!idle(b) || !video_runs(b)) {
        tdr_skip("the display does not run");
        return;
    }
    if (b->chip & CHIPS_H3)
        reg_write(b, reg3d(b, SST_SWAP_PENDING), 1);
    reg_write(b, reg3d(b, SST_SWAPBUFFER), 1); /* at the next retrace, none skipped */
    pending = (reg_read(b, SST_STATUS) >> 28) & 7;
    for (int i = 0; i < POLLS && !done; i++) {
        status = reg_read(b, SST_STATUS);
        done   = !((status >> 28) & 7);
    }
    tdr_check("pending once written", 1, pending);
    tdr_check("done", 1, done);
    tdr_check("done in the vertical retrace", 0, status & STATUS_RETRACE);
    idle(b);
}

static void
run(board_t *b)
{
    tsc_khz = dos_tsc_khz();
    tdr_info("guest clock, kHz", tsc_khz);
    check_fastfill(b);
    check_swap(b);
}

const suite_t suite_timing = { "timing", CHIPS_ALL, run };
