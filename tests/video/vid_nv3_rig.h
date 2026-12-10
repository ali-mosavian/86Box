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
   RIVA TNT (NV4) and ASUS's RIVA TNT2 Ultra (NV5), both on AGP, ASUS's GeForce 256 (NV10) and ASUS's GeForce2 GTS (NV15),
   on AGP too. */
typedef enum {
    NV3_RIG_RIVA128,
    NV3_RIG_RIVA128ZX,
    NV3_RIG_CT6730,
    NV3_RIG_TNT,
    NV3_RIG_TNT2,
    NV3_RIG_GEFORCE256,
    NV3_RIG_GEFORCE2
} nv3_rig_board_t;

/* A board with vram_size bytes of video memory. With timed, PGRAPH takes guest time for its work, as on the
   hardware; without, its work is done at once. */
nv3_rig_t *nv3_rig_create(nv3_rig_board_t board, uint32_t vram_size, int timed);
/* As nv3_rig_create with PGRAPH's busy time charged by the board's pipelines, whether or not its chip has it on. */
nv3_rig_t *nv3_rig_create_charging(nv3_rig_board_t board);
void       nv3_rig_destroy(nv3_rig_t *rig);
void       nv3_rig_reset(nv3_rig_t *rig); /* PCIRST#, as a warm restart asserts it through the chipset */

/* Accesses of size 1, 2 or 4 bytes, aligned to their size, made as 86Box's memory makes them: the BAR's handler of
   that size, or else its narrower handlers in address order. */
uint32_t nv3_rig_read(nv3_rig_t *rig, uint32_t offset, unsigned size); /* BAR0 */
void     nv3_rig_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size);
uint32_t nv3_rig_bar1_read(nv3_rig_t *rig, uint32_t offset, unsigned size);
void     nv3_rig_bar1_write(nv3_rig_t *rig, uint32_t offset, uint32_t value, unsigned size);
void     nv3_rig_vga_write(nv3_rig_t *rig, uint32_t address, uint32_t value, unsigned size); /* A0000h-BFFFFh */
uint8_t  nv3_rig_in(nv3_rig_t *rig, uint16_t port);                                          /* VGA ports, in colour mode */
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
/* Puts the display on scan line `line`, as the svga core counts it. */
void nv3_rig_set_line(nv3_rig_t *rig, int line);

/* What the extended CRTC and PRAMDAC registers make of the display. */
typedef struct {
    uint32_t start_high;            /* start address bits 16-22, in dwords */
    uint32_t start;                 /* the whole start address scanout latches, in dwords */
    uint32_t read_bank, write_bank; /* where CR1E and CR1D put the A0000h window, in the svga core's VRAM bytes */
    uint32_t offset_high;           /* row offset bits 8-11 */
    uint32_t pixel_clock;           /* Hz */
    unsigned depth;                 /* CR28: 0 VGA, 1 8 bpp, 2 16 bpp, 3 32 bpp */
    int      rgb565;
    int      dac8;
    int      cursor; /* the cursor is on */
    /* added to the VGA timings: character clocks, then scan lines */
    unsigned htotal, hdisp;
    unsigned vtotal, dispend, vsyncstart, vblankstart;
    unsigned line_compare;                          /* the scan line the VGA split restarts the scanout at; past vtotal for none */
    unsigned hblank_start, hblank_end, hblank_bits; /* character clocks; the end compares its low hblank_bits */
    unsigned pel_panning;                           /* the AR13 the svga core pans the scanout by */
    uint32_t frame_start;                           /* the byte a frame's scanout starts at, as the svga core latches it */
    int      dpms;                                  /* the svga core's DPMS state: a black frame of the screen's last size */
    unsigned width;                                 /* pixels a scan line shows */
    int      linear;                                /* scanout and the A0000h window address video memory linearly, whatever CR14 and CR17 say */
    int      interlace;                             /* two fields a frame, the vertical timings each field's */
} nv3_rig_display_t;

void nv3_rig_display(nv3_rig_t *rig, nv3_rig_display_t *display);

/* The depth the svga core picked its renderer by at the last recalculation, before the card's own timings. */
unsigned nv3_rig_core_depth(const nv3_rig_t *rig);

/* Whether the board gave the host 86Box's AGP access timings (VIDEO_AGP) rather than the PCI ones. */
int nv3_rig_agp_timings(const nv3_rig_t *rig);

/* Whether the card's mappings decode BAR0 (0), BAR1 (1) or the VGA memory (2) now: the rig's accesses reach the
   handlers either way. */
int nv3_rig_decodes(const nv3_rig_t *rig, unsigned space);

/* The CPU clocks a host access to the card waits for the bus, by size, as 86Box works them out from the board's
   timings; a rig starts with none. */
typedef struct {
    int read_b, read_w, read_l;
    int write_b, write_w, write_l;
} nv3_rig_bus_t;
void nv3_rig_set_bus(nv3_rig_t *rig, const nv3_rig_bus_t *bus);
/* One access of `size` bytes at `offset` in BAR0 or BAR1 (`bar`), a read or a write of 0: the CPU clocks it waited
   for the bus. */
int nv3_rig_bus_wait(nv3_rig_t *rig, unsigned bar, int write, uint32_t offset, unsigned size);

/* The X8R8G8B8 a raw pixel of the screen shows; the svga core's tables show 15 and 16 bpp pixels as these. */
#define NV3_RIG_SHOWN_15(pixel) (0x500000u | (pixel))
#define NV3_RIG_SHOWN_16(pixel) (0xa00000u | (pixel))
uint32_t nv3_rig_shown(nv3_rig_t *rig, uint32_t pixel);

/* A 15 or 16 bpp pixel as scanout converts it, in the display state nv3_rig_shown last took; and the palette lookups
   made so far. */
uint32_t nv3_rig_scanout_pixel(nv3_rig_t *rig, uint16_t pixel);
unsigned nv3_rig_palette_lookups(void);

unsigned nv3_rig_display_changes(const nv3_rig_t *rig); /* times the card told the host the display changed */
void     nv3_rig_scanout_bandwidth(nv3_rig_t *rig, uint32_t bytes_per_second);

/* Composes the hardware cursor onto display line y, XRGB8888 pixels from column 0. */
void nv3_rig_cursor_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width);

/* The start of a frame, and the video overlay composed onto its display line y, XRGB8888 pixels from column 0. */
void nv3_rig_frame(nv3_rig_t *rig);
void nv3_rig_overlay_line(nv3_rig_t *rig, int y, uint32_t *line, unsigned width);

/* The screen's first line as scanout draws it from where nv3_rig_display left the address, into a buffer with
   create_bitmap's band before it: at 8 bpp, each pixel its palette index. */
void nv3_rig_scan_line(nv3_rig_t *rig, uint32_t *line, unsigned width);

/* The interrupt line, asserted or not. */
int nv3_rig_irq(const nv3_rig_t *rig);

/* Events no emulated source raises, latched as the hardware latches them: PBUS_INTR bits (a bus error, a GPIO edge)
   and PMEDIA_INTR bits (the media port). */
void nv3_rig_pbus_event(nv3_rig_t *rig, uint32_t bits);
void nv3_rig_pmedia_event(nv3_rig_t *rig, uint32_t bits);

/* Video memory, with the card's drawing in it, and system memory. */
uint8_t *nv3_rig_vram(nv3_rig_t *rig);
/* The video memory byte an A0000h window access reaches at `offset` past its bank, through the address translation
   the card gives the svga core (the rig's svga stubs keep the window's bytes apart). */
uint32_t nv3_rig_window_vram(nv3_rig_t *rig, uint32_t offset);
uint8_t *nv3_rig_system(nv3_rig_t *rig);
/* Writes system memory as a bus master or the processor does. */
void nv3_rig_system_write(nv3_rig_t *rig, uint32_t address, const void *bytes, uint32_t length);

/* The card's reads of system memory, as address and size, oldest first; returns their count. */
unsigned nv3_rig_bus_reads(const nv3_rig_t *rig, uint32_t reads[][2], unsigned max);

/* How many texture contents the renderer has been given new, each under a new identity. */
uint64_t nv3_rig_texture_stagings(const nv3_rig_t *rig);

/* When the card's transfers to and from system memory as a bus master end, in the rig's ns. */
uint64_t nv3_rig_bus_free(const nv3_rig_t *rig);

/* PGRAPH draws as on a host GPU: the renderer keeps what it draws until a reader synchronizes (the software renderer
   on threads stands in). Returns 0 where it cannot hold: GFX3D_JIT=verify draws on one thread. nv3_rig_holding says
   whether it keeps any. */
int nv3_rig_hold_drawing(nv3_rig_t *rig);
int nv3_rig_holding(const nv3_rig_t *rig);

#endif
