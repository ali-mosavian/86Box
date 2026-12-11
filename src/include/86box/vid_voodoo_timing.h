/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: chip time. When the chip, run at its
 *          own clock, takes each FIFO word and finishes each command,
 *          in emulated time, so that the status register, the command
 *          FIFO pointers and the swap count follow the chip's clock
 *          and not how fast the host's threads draw.
 *
 *          The FIFO thread decodes words into units and says what each
 *          costs; the CPU thread schedules the units in order as its
 *          reads need them. A unit's words leave their FIFO one a clock
 *          and wait while the engine is still on an earlier command;
 *          its command then runs for its clocks. A swap waits for the
 *          vertical retrace its interval asks for, and the FIFO with it
 *          unless the chip is triple buffered.
 *
 *          Sources: SST-1 spec r1.61 chapters 2 and 5.1, Voodoo2 spec
 *          r1.16 chapter 2, Banshee spec r1.1 status register.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_TIMING_H
#define VIDEO_VOODOO_TIMING_H

#include <stdatomic.h>
#include <stdint.h>

/* Times are CPU timestamp counter cycles in 48.16 fixed point. */
#define VOODOO_TIMING_SHIFT 16

/* Chip clocks, from the specs' performance chapters. */
#define VOODOO_CLOCKS_SETUP          7  /* a triangle's setup, pipelined with the previous one's pixels */
#define VOODOO_CLOCKS_SETUP_SUBPIXEL 16 /* with subpixel correction (fbzColorPath bit 26) */
#define VOODOO_FASTFILL_PIXELS       2  /* fastfill pixels a clock; triangles and LFB writes draw one */

#define VOODOO_TIMING_BLOCK          1024

enum {
    VOODOO_TIMING_PCI,      /* the PCI FIFO: a register, frame buffer or texture write a word */
    VOODOO_TIMING_CMDFIFO0, /* the command FIFOs in memory, a word a sequence number */
    VOODOO_TIMING_CMDFIFO1,
    VOODOO_TIMING_SOURCES
};

enum {
    VOODOO_TIMING_SWAP        = 1,
    VOODOO_TIMING_SWAP_VSYNC  = 2, /* waits for a vertical retrace */
    VOODOO_TIMING_SWAP_TRIPLE = 4  /* triple buffered: the engine runs on into the third buffer */
};

typedef struct voodoo_timing_unit_t {
    uint64_t take;   /* when its words have left their FIFO */
    uint64_t end;    /* when its command is done */
    uint32_t seq;    /* its source's sequence number after its last word */
    uint32_t words;  /* words it takes from its source */
    uint32_t clocks; /* engine clocks its command runs */
    uint32_t rdptr;  /* the command FIFO's read pointer after its words */
    uint8_t  source;
    uint8_t  engine;   /* it waits for the engine to finish earlier commands */
    uint8_t  swap;     /* VOODOO_TIMING_SWAP flags, 0 for none */
    uint8_t  interval; /* retraces a swap waits past the previous swap's */
} voodoo_timing_unit_t;

typedef struct voodoo_timing_block_t voodoo_timing_block_t;

typedef struct voodoo_timing_cursor_t {
    voodoo_timing_block_t *block;
    uint32_t               index;
    uint32_t               count; /* units passed */
} voodoo_timing_cursor_t;

/* When the words of a source were written: one entry a burst within the window. */
typedef struct voodoo_timing_arrival_t {
    uint32_t seq;   /* the sequence number after the burst's last word */
    uint64_t first; /* the burst's first write */
} voodoo_timing_arrival_t;

typedef struct voodoo_timing_log_t {
    voodoo_timing_arrival_t *entry;
    uint32_t                 size;
    uint32_t                 head;
    uint32_t                 count;
} voodoo_timing_log_t;

#define VOODOO_TIMING_VSYNCS 16
#define VOODOO_TIMING_SWAPS  8

/* A host cache line. The two threads' fields keep this far apart, so that neither thread's writes take the line the
   other works in: the CPU thread advances at every status read, the FIFO's side publishes a unit a command. */
#define VOODOO_TIMING_APART 64

typedef struct voodoo_timing_t {
    char apart_before[VOODOO_TIMING_APART];

    /* The FIFO's side: whichever thread runs the FIFO, under its lock. */
    voodoo_timing_unit_t   unit; /* the unit under way */
    int                    building;
    uint32_t               last_seq[VOODOO_TIMING_SOURCES];
    voodoo_timing_block_t *tail;
    uint32_t               tail_index;
    uint32_t               published; /* units published; one thread at a time writes produced */

    char             apart_fifo[VOODOO_TIMING_APART];
    _Atomic uint32_t produced; /* units published, as the CPU thread reads them */
    char             apart_produced[VOODOO_TIMING_APART];

    /* The CPU thread's. */
    voodoo_timing_cursor_t schedule; /* the next unit to schedule */
    voodoo_timing_cursor_t take;     /* the next unit whose words are still in the FIFO */
    voodoo_timing_cursor_t end;      /* the next unit not done */
    voodoo_timing_log_t    arrivals[VOODOO_TIMING_SOURCES];
    uint64_t               front;  /* when the FIFO can hand the next word over */
    uint64_t               engine; /* when the engine has finished its commands */

    int                   swap_pending; /* a swap waits for its retrace */
    uint8_t               swap_flags;
    uint8_t               swap_interval;
    uint64_t              swap_ready;                     /* when the commands before it are done */
    voodoo_timing_unit_t *swap_unit;                      /* a double buffered swap's unit, the FIFO waiting with it */
    uint64_t              swap_done[VOODOO_TIMING_SWAPS]; /* swaps done at these times, not yet reached */
    uint32_t              swap_head;
    uint32_t              swap_count;
    uint32_t              swaps; /* swaps done by now */

    uint64_t vsync[VOODOO_TIMING_VSYNCS]; /* the last retraces' starts */
    uint32_t vsyncs;                      /* retraces seen */
    uint32_t last_swap_vsync;             /* the retrace the last swap took, plus one; 0 for none */

    uint32_t taken[VOODOO_TIMING_SOURCES];   /* the sequence number after the last word taken by now */
    uint32_t rdptr[VOODOO_TIMING_SOURCES];   /* the command FIFOs' read pointers by now */
    uint32_t covered[VOODOO_TIMING_SOURCES]; /* the sequence number after the last scheduled unit's words */

    uint64_t now;
    uint32_t seen;   /* the units published by the last advance; what the answers at now come from */
    uint64_t period; /* a chip clock */
    uint64_t window; /* writes this close in time share an arrival */

    char apart_after[VOODOO_TIMING_APART];
} voodoo_timing_t;

void voodoo_timing_init(voodoo_timing_t *timing);
void voodoo_timing_close(voodoo_timing_t *timing);

/* The FIFO's side. */
void voodoo_timing_take(voodoo_timing_t *timing, int source, uint32_t seq, uint32_t rdptr, uint32_t words);
void voodoo_timing_charge(voodoo_timing_t *timing, uint32_t clocks);
void voodoo_timing_swap(voodoo_timing_t *timing, int flags, int interval);
void voodoo_timing_publish(voodoo_timing_t *timing);

/* The CPU thread's. */
void voodoo_timing_rates(voodoo_timing_t *timing, uint64_t period, uint64_t window);
void voodoo_timing_arrive(voodoo_timing_t *timing, int source, uint32_t seq, uint64_t tsc);
void voodoo_timing_vsync(voodoo_timing_t *timing, uint64_t tsc);
void voodoo_timing_advance(voodoo_timing_t *timing, uint64_t tsc);
int  voodoo_timing_busy(const voodoo_timing_t *timing);
int  voodoo_timing_settled(const voodoo_timing_t *timing);

/* The pixels of a triangle, vertices in 12.4 fixed point, within a clip rectangle in pixels, or all of them without one. */
uint32_t voodoo_timing_triangle_pixels(const int32_t x[3], const int32_t y[3], const int32_t *clip);

#endif /*VIDEO_VOODOO_TIMING_H*/
