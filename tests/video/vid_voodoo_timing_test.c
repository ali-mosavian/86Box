/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo chip time: words leave the FIFO a clock
 *          each, commands wait for the engine, swaps for their retrace,
 *          and what the guest reads at a time does not depend on how
 *          far the FIFO thread had got when it read it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/vid_voodoo_timing.h>

#define CLOCK  10 /* CPU cycles a chip clock */
#define WINDOW 4

static int failures;

static void
expect(const char *test, const char *what, uint64_t got, uint64_t want)
{
    if (got != want) {
        fprintf(stderr, "%s: %s is %llu, not %llu\n", test, what, (unsigned long long) got, (unsigned long long) want);
        failures++;
    }
}

static void
start(voodoo_timing_t *t)
{
    voodoo_timing_init(t);
    voodoo_timing_rates(t, (uint64_t) CLOCK << VOODOO_TIMING_SHIFT, WINDOW);
}

/* A word written at tsc, taken and published as a unit of its own: clocks for a command, -1 for none. */
static void
word(voodoo_timing_t *t, int source, uint32_t seq, uint64_t tsc, int clocks)
{
    voodoo_timing_arrive(t, source, seq, tsc);
    voodoo_timing_take(t, source, seq, seq * 4, 1);
    if (clocks >= 0)
        voodoo_timing_charge(t, (uint32_t) clocks);
    voodoo_timing_publish(t);
}

static void
at(voodoo_timing_t *t, uint64_t tsc)
{
    voodoo_timing_advance(t, tsc);
}

static void
test_words(void)
{
    voodoo_timing_t t;

    start(&t);
    word(&t, VOODOO_TIMING_PCI, 1, 100, -1);
    word(&t, VOODOO_TIMING_PCI, 2, 200, -1);
    word(&t, VOODOO_TIMING_PCI, 3, 300, -1);
    at(&t, 109);
    expect("words", "taken at 109", t.taken[VOODOO_TIMING_PCI], 0);
    expect("words", "busy at 109", voodoo_timing_busy(&t), 1);
    at(&t, 110);
    expect("words", "taken at 110", t.taken[VOODOO_TIMING_PCI], 1);
    at(&t, 309);
    expect("words", "taken at 309", t.taken[VOODOO_TIMING_PCI], 2);
    at(&t, 310);
    expect("words", "taken at 310", t.taken[VOODOO_TIMING_PCI], 3);
    expect("words", "busy at 310", voodoo_timing_busy(&t), 0);
    voodoo_timing_close(&t);
}

/* A command FIFO packet's words told at once take the FIFO as long as told one at a time: the unit holds them all, and
   its read pointer is the one after the last. */
static void
test_words_at_once(void)
{
    voodoo_timing_t one;
    voodoo_timing_t all;

    start(&one);
    start(&all);
    voodoo_timing_arrive(&one, VOODOO_TIMING_CMDFIFO0, 4, 100);
    voodoo_timing_arrive(&all, VOODOO_TIMING_CMDFIFO0, 4, 100);
    for (uint32_t seq = 1; seq <= 4; seq++)
        voodoo_timing_take(&one, VOODOO_TIMING_CMDFIFO0, seq, seq * 4, 1);
    voodoo_timing_take(&all, VOODOO_TIMING_CMDFIFO0, 4, 16, 4);
    voodoo_timing_charge(&one, 50);
    voodoo_timing_charge(&all, 50);
    voodoo_timing_publish(&one);
    voodoo_timing_publish(&all);
    for (uint64_t tsc = 130; tsc <= 650; tsc += 10) {
        at(&one, tsc);
        at(&all, tsc);
        expect("words at once", "taken", all.taken[VOODOO_TIMING_CMDFIFO0], one.taken[VOODOO_TIMING_CMDFIFO0]);
        expect("words at once", "read pointer", all.rdptr[VOODOO_TIMING_CMDFIFO0], one.rdptr[VOODOO_TIMING_CMDFIFO0]);
        expect("words at once", "busy", voodoo_timing_busy(&all), voodoo_timing_busy(&one));
        if (tsc == 130)
            expect("words at once", "taken at 130", all.taken[VOODOO_TIMING_CMDFIFO0], 0);
        if (tsc == 140) {
            expect("words at once", "taken at 140", all.taken[VOODOO_TIMING_CMDFIFO0], 4);
            expect("words at once", "read pointer at 140", all.rdptr[VOODOO_TIMING_CMDFIFO0], 16);
        }
        if (tsc == 640)
            expect("words at once", "busy at 640", voodoo_timing_busy(&all), 0);
    }
    voodoo_timing_close(&one);
    voodoo_timing_close(&all);
}

/* Writes close together share their burst's first time; a later write starts a burst of its own. */
static void
test_window(void)
{
    voodoo_timing_t t;

    start(&t);
    voodoo_timing_arrive(&t, VOODOO_TIMING_PCI, 1, 100);
    voodoo_timing_arrive(&t, VOODOO_TIMING_PCI, 2, 103);
    voodoo_timing_arrive(&t, VOODOO_TIMING_PCI, 3, 104);
    voodoo_timing_take(&t, VOODOO_TIMING_PCI, 2, 0, 1);
    voodoo_timing_publish(&t);
    voodoo_timing_take(&t, VOODOO_TIMING_PCI, 3, 0, 1);
    voodoo_timing_publish(&t);
    at(&t, 110);
    expect("window", "taken at 110", t.taken[VOODOO_TIMING_PCI], 2);
    at(&t, 119);
    expect("window", "taken at 119", t.taken[VOODOO_TIMING_PCI], 2);
    at(&t, 120);
    expect("window", "taken at 120", t.taken[VOODOO_TIMING_PCI], 3);
    voodoo_timing_close(&t);
}

/* A triangle runs while the next one's parameters load; the next command waits for it. */
static void
test_engine(void)
{
    voodoo_timing_t t;

    start(&t);
    word(&t, VOODOO_TIMING_PCI, 1, 0, 100);
    word(&t, VOODOO_TIMING_PCI, 2, 20, -1);
    word(&t, VOODOO_TIMING_PCI, 3, 40, 100);
    at(&t, 30);
    expect("engine", "taken at 30", t.taken[VOODOO_TIMING_PCI], 2);
    expect("engine", "busy at 30", voodoo_timing_busy(&t), 1);
    at(&t, 1009);
    expect("engine", "taken at 1009", t.taken[VOODOO_TIMING_PCI], 2);
    at(&t, 1010);
    expect("engine", "taken at 1010", t.taken[VOODOO_TIMING_PCI], 3);
    at(&t, 2009);
    expect("engine", "busy at 2009", voodoo_timing_busy(&t), 1);
    at(&t, 2010);
    expect("engine", "busy at 2010", voodoo_timing_busy(&t), 0);
    voodoo_timing_close(&t);
}

static void
swap_word(voodoo_timing_t *t, uint32_t seq, uint64_t tsc, int flags, int interval)
{
    voodoo_timing_arrive(t, VOODOO_TIMING_PCI, seq, tsc);
    voodoo_timing_take(t, VOODOO_TIMING_PCI, seq, 0, 1);
    voodoo_timing_swap(t, flags, interval);
    voodoo_timing_publish(t);
}

/* A double buffered swap holds the FIFO until its retrace, parameter words too; one with an interval waits that many
   retraces more past the last swap's. */
static void
test_swap(void)
{
    voodoo_timing_t t;

    start(&t);
    voodoo_timing_vsync(&t, 5);
    swap_word(&t, 1, 0, VOODOO_TIMING_SWAP_VSYNC, 0);
    word(&t, VOODOO_TIMING_PCI, 2, 50, -1);
    word(&t, VOODOO_TIMING_PCI, 3, 60, 1);
    at(&t, 999);
    expect("swap", "swaps at 999", t.swaps, 0);
    expect("swap", "taken at 999", t.taken[VOODOO_TIMING_PCI], 1);
    expect("swap", "busy at 999", voodoo_timing_busy(&t), 1);
    expect("swap", "settled at 999", voodoo_timing_settled(&t), 1);
    voodoo_timing_vsync(&t, 1000);
    at(&t, 1000);
    expect("swap", "swaps at 1000", t.swaps, 1);
    expect("swap", "taken at 1000", t.taken[VOODOO_TIMING_PCI], 1);
    at(&t, 1020);
    expect("swap", "taken at 1020", t.taken[VOODOO_TIMING_PCI], 3);
    at(&t, 1030);
    expect("swap", "busy at 1030", voodoo_timing_busy(&t), 0);

    swap_word(&t, 4, 1100, VOODOO_TIMING_SWAP_VSYNC, 1);
    voodoo_timing_vsync(&t, 2000);
    at(&t, 2000);
    expect("swap", "interval swaps at 2000", t.swaps, 1);
    voodoo_timing_vsync(&t, 3000);
    at(&t, 3000);
    expect("swap", "interval swaps at 3000", t.swaps, 2);
    voodoo_timing_close(&t);
}

/* Triple buffered, the engine runs on past a swap; the next swap waits for it. */
static void
test_triple(void)
{
    voodoo_timing_t t;

    start(&t);
    swap_word(&t, 1, 0, VOODOO_TIMING_SWAP_VSYNC | VOODOO_TIMING_SWAP_TRIPLE, 0);
    word(&t, VOODOO_TIMING_PCI, 2, 50, 1);
    swap_word(&t, 3, 100, VOODOO_TIMING_SWAP_VSYNC | VOODOO_TIMING_SWAP_TRIPLE, 0);
    at(&t, 999);
    expect("triple", "taken at 999", t.taken[VOODOO_TIMING_PCI], 2);
    expect("triple", "swaps at 999", t.swaps, 0);
    voodoo_timing_vsync(&t, 1000);
    at(&t, 1010);
    expect("triple", "swaps at 1010", t.swaps, 1);
    expect("triple", "taken at 1010", t.taken[VOODOO_TIMING_PCI], 3);
    voodoo_timing_vsync(&t, 2000);
    at(&t, 2000);
    expect("triple", "swaps at 2000", t.swaps, 2);
    expect("triple", "busy at 2000", voodoo_timing_busy(&t), 0);
    voodoo_timing_close(&t);
}

/* A command FIFO's read pointer is the one after the last word taken. */
static void
test_rdptr(void)
{
    voodoo_timing_t t;

    start(&t);
    word(&t, VOODOO_TIMING_CMDFIFO0, 1, 0, -1);
    word(&t, VOODOO_TIMING_CMDFIFO0, 2, 0, 50);
    word(&t, VOODOO_TIMING_CMDFIFO0, 3, 0, 50);
    at(&t, 20);
    expect("rdptr", "at 20", t.rdptr[VOODOO_TIMING_CMDFIFO0], 8);
    at(&t, 520);
    expect("rdptr", "at 520", t.rdptr[VOODOO_TIMING_CMDFIFO0], 12);
    expect("rdptr", "covered", t.covered[VOODOO_TIMING_CMDFIFO0], 3);
    voodoo_timing_close(&t);
}

/* What the guest reads at a time is the same however far the FIFO thread had got: each unit published as its word
   arrives, or only once the reads cannot be answered without it. */
typedef struct {
    uint64_t tsc;
    int      clocks;
    int      swap;
} script_t;

static const script_t script[] = {
    { 10,   40, 0 },
    { 12,   -1, 0 },
    { 14,   -1, 0 },
    { 300,  5,  0 },
    { 310,  0,  1 },
    { 320,  70, 0 },
    { 330,  -1, 0 },
    { 900,  9,  0 },
    { 905,  0,  1 },
    { 1400, 3,  0 },
    { 2500, -1, 0 }
};
#define SCRIPT (sizeof(script) / sizeof(script[0]))

/* The FIFO's side of a script word, written already. */
static void
script_word(voodoo_timing_t *t, uint32_t i)
{
    voodoo_timing_take(t, VOODOO_TIMING_PCI, i + 1, 0, 1);
    if (script[i].swap)
        voodoo_timing_swap(t, VOODOO_TIMING_SWAP_VSYNC, 0);
    else if (script[i].clocks >= 0)
        voodoo_timing_charge(t, (uint32_t) script[i].clocks);
    voodoo_timing_publish(t);
}

static void
test_order(void)
{
    voodoo_timing_t prompt;
    voodoo_timing_t lazy;
    uint32_t        written     = 0;
    uint32_t        next_prompt = 0;
    uint32_t        next_lazy   = 0;
    uint32_t        deferred    = 0; /* reads answered with written words not yet published */
    uint64_t        vsync       = 500;

    start(&prompt);
    start(&lazy);
    for (uint64_t tsc = 0; tsc < 4000; tsc += 7) {
        if (tsc >= vsync) {
            voodoo_timing_vsync(&prompt, vsync);
            voodoo_timing_vsync(&lazy, vsync);
            vsync += 1000;
        }
        for (; written < SCRIPT && script[written].tsc <= tsc; written++) {
            voodoo_timing_arrive(&prompt, VOODOO_TIMING_PCI, written + 1, script[written].tsc);
            voodoo_timing_arrive(&lazy, VOODOO_TIMING_PCI, written + 1, script[written].tsc);
        }
        while (next_prompt < written)
            script_word(&prompt, next_prompt++);
        at(&prompt, tsc);
        at(&lazy, tsc);
        while (next_lazy < written && !voodoo_timing_settled(&lazy)) {
            script_word(&lazy, next_lazy++);
            at(&lazy, tsc);
        }
        deferred += next_lazy < written;
        if (prompt.taken[VOODOO_TIMING_PCI] != lazy.taken[VOODOO_TIMING_PCI] || prompt.swaps != lazy.swaps
            || voodoo_timing_busy(&prompt) != voodoo_timing_busy(&lazy)) {
            fprintf(stderr, "order: at %llu taken %u/%u swaps %u/%u busy %d/%d\n", (unsigned long long) tsc,
                    prompt.taken[VOODOO_TIMING_PCI], lazy.taken[VOODOO_TIMING_PCI], prompt.swaps, lazy.swaps,
                    voodoo_timing_busy(&prompt), voodoo_timing_busy(&lazy));
            failures++;
            break;
        }
    }
    expect("order", "swaps", prompt.swaps, 2);
    if (!deferred) {
        fprintf(stderr, "order: no read was answered before the FIFO's side caught up\n");
        failures++;
    }
    voodoo_timing_close(&prompt);
    voodoo_timing_close(&lazy);
}

/* Units across many blocks of the queue, the cursors following them. */
static void
test_blocks(void)
{
    voodoo_timing_t t;
    const uint32_t  units = VOODOO_TIMING_BLOCK * 3 + 17;

    start(&t);
    for (uint32_t i = 1; i <= units; i++) {
        word(&t, VOODOO_TIMING_PCI, i, (uint64_t) i * 100, 2);
        if ((i % 333) == 0)
            at(&t, (uint64_t) i * 100);
    }
    at(&t, (uint64_t) units * 100 + 30);
    expect("blocks", "taken", t.taken[VOODOO_TIMING_PCI], units);
    expect("blocks", "busy", voodoo_timing_busy(&t), 0);
    voodoo_timing_close(&t);
}

static void
test_pixels(void)
{
    const int32_t x[3]      = { 0, 160, 0 };
    const int32_t y[3]      = { 0, 0, 160 };
    const int32_t inside[4] = { 0, 5, 0, 5 };
    const int32_t corner[4] = { 5, 10, 5, 10 };
    const int32_t half[4]   = { 0, 10, 0, 5 };

    expect("pixels", "whole", voodoo_timing_triangle_pixels(x, y, NULL), 50);
    expect("pixels", "inside", voodoo_timing_triangle_pixels(x, y, inside), 25);
    expect("pixels", "corner", voodoo_timing_triangle_pixels(x, y, corner), 0);
    expect("pixels", "half", voodoo_timing_triangle_pixels(x, y, half), 38);
}

/* A triangle wholly inside the clip rectangle, its edges on the sides included, counts as if unclipped, and one wholly
   outside counts none; areas a half pixel over round up either way. */
static void
test_pixels_clip_sides(void)
{
    const int32_t x[3]       = { 0, 160, 0 };
    const int32_t y[3]       = { 0, 0, 160 };
    const int32_t sx[3]      = { 0, 48, 0 };
    const int32_t sy[3]      = { 0, 0, 16 };
    const int32_t around[4]  = { -4, 20, -4, 20 };
    const int32_t edges[4]   = { 0, 10, 0, 10 };
    const int32_t right[4]   = { 11, 30, 0, 10 };
    const int32_t below[4]   = { 0, 10, 11, 30 };
    const int32_t through[4] = { 0, 2, 0, 2 };

    expect("pixels", "around", voodoo_timing_triangle_pixels(x, y, around), 50);
    expect("pixels", "on its edges", voodoo_timing_triangle_pixels(x, y, edges), 50);
    expect("pixels", "right of", voodoo_timing_triangle_pixels(x, y, right), 0);
    expect("pixels", "below", voodoo_timing_triangle_pixels(x, y, below), 0);
    expect("pixels", "a half over", voodoo_timing_triangle_pixels(sx, sy, NULL), 2);
    expect("pixels", "a half over, clipped around", voodoo_timing_triangle_pixels(sx, sy, around), 2);
    expect("pixels", "a half over, clipped through", voodoo_timing_triangle_pixels(sx, sy, through), 1);
}

int
main(void)
{
    test_words();
    test_words_at_once();
    test_window();
    test_engine();
    test_swap();
    test_triple();
    test_rdptr();
    test_order();
    test_blocks();
    test_pixels();
    test_pixels_clip_sides();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? 1 : 0;
}
