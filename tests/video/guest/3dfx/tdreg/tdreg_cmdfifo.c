/* tdreg_cmdfifo.c: CMDFIFO 0 of the Banshee and Voodoo3, in their frame buffer, for the suites that send packets.
   It is brought up as 3dfx's NT 4.0 driver brings it up (CmdFifo0Init: off, its base, the read pointer, both
   address bounds a word below the base, depth and hole count cleared, the fetch thresholds, then on with its size
   in pages), and written a word at a time, in order, through the LFB, where the chip counts the words in. A packet that would run past the
   end goes at the base, after a packet 0 jump there and once the chip has read every word before it.

   Source: Banshee spec r1.1 "CMDFIFO" (packet type 0, the jump to a frame buffer address in header bits 29:6). */
#include "tdreg.h"

#define CMD            0x80000u /* the AGP and CMDFIFO registers in BAR0 */
#define CMD_BASE_ADDR0 0x20
#define CMD_BASE_SIZE0 0x24
#define CMD_RDPTR_L0   0x2c
#define CMD_RDPTR_H0   0x30
#define CMD_AMIN0      0x34
#define CMD_AMAX0      0x3c
#define CMD_DEPTH0     0x44
#define CMD_HOLES0     0x48
#define CMD_THRESH     0x80 /* fetch threshold and high water mark */
#define CMD_ENABLE     0x100u
#define POLLS          1000000

static uint32_t fifo_base;
static uint32_t fifo_end;
static uint32_t fifo_wp;
static unsigned fifo_wraps;

void
cf_open(const board_t *b, uint32_t base, uint32_t bytes)
{
    reg_write(b, CMD + CMD_BASE_SIZE0, 0);
    reg_write(b, CMD + CMD_BASE_ADDR0, base >> 12);
    reg_write(b, CMD + CMD_RDPTR_L0, base);
    reg_write(b, CMD + CMD_RDPTR_H0, 0);
    reg_write(b, CMD + CMD_AMIN0, base - 4);
    reg_write(b, CMD + CMD_AMAX0, base - 4);
    reg_write(b, CMD + CMD_DEPTH0, 0);
    reg_write(b, CMD + CMD_HOLES0, 0);
    reg_write(b, CMD + CMD_THRESH, 0x122); /* the driver's */
    reg_write(b, CMD + CMD_BASE_SIZE0, CMD_ENABLE | ((bytes >> 12) - 1));
    fifo_base  = base;
    fifo_end   = base + bytes;
    fifo_wp    = base;
    fifo_wraps = 0;
}

int
cf_drained(const board_t *b)
{
    for (int i = 0; i < POLLS; i++)
        if (!reg_read(b, CMD + CMD_DEPTH0))
            return 1;
    return 0;
}

void
cf_close(const board_t *b)
{
    cf_drained(b);
    reg_write(b, CMD + CMD_BASE_SIZE0, 0);
}

void
cf_put(const board_t *b, uint32_t v)
{
    *(volatile uint32_t *) (b->lfb + fifo_wp) = v;
    fifo_wp += 4;
}

unsigned
cf_wraps(void)
{
    return fifo_wraps;
}

static void
cf_jump(const board_t *b, uint32_t addr)
{
    cf_put(b, (addr << 4) | (3u << 3)); /* packet 0, function 3: jump in the frame buffer */
}

void
cf_room(const board_t *b, unsigned words)
{
    if (fifo_wp + 4 * (words + 1) <= fifo_end)
        return;
    cf_jump(b, fifo_base);
    cf_drained(b);
    fifo_wp = fifo_base;
    fifo_wraps++;
}
