/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A RIVA 128 (NV3) on a fake host, for the NV3 tests: the card
 *          reached as a guest reaches it, through BAR0, BAR1, the VGA
 *          ports and PCI configuration space, with the host's time,
 *          system memory, interrupt line and display.
 */
#ifndef VID_NV3_RIG_H
#define VID_NV3_RIG_H

#include <stdint.h>

typedef struct nv3_rig_t nv3_rig_t;

#define NV3_RIG_SYSTEM_SIZE 0x10000u /* bytes of system memory the card's DMA reaches */
#define NV3_RIG_BUS_READS   64u      /* system memory reads a rig records */

/* The boards: the RIVA 128 and RIVA 128ZX on PCI, Creative's RIVA 128ZX on AGP, and for the NV4 tests Creative's
   RIVA TNT (NV4) on AGP. */
typedef enum {
    NV3_RIG_RIVA128,
    NV3_RIG_RIVA128ZX,
    NV3_RIG_CT6730,
    NV3_RIG_TNT
} nv3_rig_board_t;

/* A board with vram_size bytes of video memory. With timed, PGRAPH takes guest time for its work, as on the
   hardware; without, its work is done at once. */
nv3_rig_t *nv3_rig_create(nv3_rig_board_t board, uint32_t vram_size, int timed);
void       nv3_rig_destroy(nv3_rig_t *rig);
void       nv3_rig_reset(nv3_rig_t *rig); /* PCIRST#, as a warm restart asserts it through the chipset */

/* Accesses of size 1, 2 or 4 bytes, aligned to their size. */
uint32_t nv3_rig_read(nv3_rig_t *rig, uint32_t offset, unsigned size); /* BAR0 */
void     nv3_rig_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size);
uint32_t nv3_rig_bar1_read(nv3_rig_t *rig, uint32_t offset, unsigned size);
void     nv3_rig_bar1_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size);
uint8_t  nv3_rig_in(nv3_rig_t *rig, uint16_t port); /* VGA ports, in colour mode */
void     nv3_rig_out(nv3_rig_t *rig, uint16_t port, uint8_t value);
uint32_t nv3_rig_config_read(nv3_rig_t *rig, uint8_t reg, unsigned size);
void     nv3_rig_config_write(nv3_rig_t *rig, uint8_t reg, uint32_t value, unsigned size);

/* Guest time in nanoseconds. nv3_rig_run_to sets it and delivers the wakeups the card asked for up to then;
   nv3_rig_wakeup is the time from now to the next one, 0 for none. */
uint64_t nv3_rig_now(const nv3_rig_t *rig);
void     nv3_rig_run_to(nv3_rig_t *rig, uint64_t ns);
uint64_t nv3_rig_wakeup(const nv3_rig_t *rig);

/* The start of vertical blank, scanning out size bytes of video memory from offset. */
void nv3_rig_vblank(nv3_rig_t *rig, uint32_t scanout_offset, uint32_t scanout_size);

/* What the extended CRTC and PRAMDAC registers make of the display. */
typedef struct {
    uint32_t start_high;  /* start address bits 16-22, in dwords */
    uint32_t start;       /* the whole start address scanout latches, in dwords */
    uint32_t read_bank, write_bank; /* where CR1E and CR1D put the A0000h window, in the svga core's VRAM bytes */
    uint32_t offset_high; /* row offset bits 8-11 */
    uint32_t pixel_clock; /* Hz */
    unsigned depth;       /* CR28: 0 VGA, 1 8 bpp, 2 16 bpp, 3 32 bpp */
    int      rgb565;
    int      dac8;
    int      cursor; /* the cursor is on */
    /* added to the VGA timings: character clocks, then scan lines */
    unsigned htotal, hdisp;
    unsigned vtotal, dispend, vsyncstart, vblankstart;
    unsigned line_compare; /* the scan line the VGA split restarts the scanout at; past vtotal for none */
    unsigned hblank_start, hblank_end, hblank_bits; /* character clocks; the end compares its low hblank_bits */
    unsigned pel_panning; /* the AR13 the svga core pans the scanout by */
    int      dpms;        /* the svga core's DPMS state: a black frame of the screen's last size */
    unsigned width;       /* pixels a scan line shows */
    int      linear;      /* scanout and the A0000h window address video memory linearly, whatever CR14 and CR17 say */
} nv3_rig_display_t;

void     nv3_rig_display(nv3_rig_t *rig, nv3_rig_display_t *display);
unsigned nv3_rig_display_changes(const nv3_rig_t *rig); /* times the card told the host the display changed */
void     nv3_rig_scanout_bandwidth(nv3_rig_t *rig, uint32_t bytes_per_second);

/* Composes the hardware cursor onto display line y, XRGB8888 pixels from column 0. */
void nv3_rig_cursor_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width);

/* The interrupt line, asserted or not. */
int nv3_rig_irq(const nv3_rig_t *rig);

/* Video memory, with the card's drawing in it, and system memory. */
uint8_t *nv3_rig_vram(nv3_rig_t *rig);
uint8_t *nv3_rig_system(nv3_rig_t *rig);

/* The card's reads of system memory, as address and size, oldest first; returns their count. */
unsigned nv3_rig_bus_reads(const nv3_rig_t *rig, uint32_t reads[][2], unsigned max);

/* PGRAPH draws as on a host GPU: the renderer keeps what it draws until a reader synchronizes (the software renderer
   on threads stands in). nv3_rig_holding says whether it keeps any. */
void nv3_rig_hold_drawing(nv3_rig_t *rig);
int  nv3_rig_holding(const nv3_rig_t *rig);

#endif
