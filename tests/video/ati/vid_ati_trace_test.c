/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ATI bus trace (vid_ati_trace.c): each access's line, a
 *          loop shown twice and then counted, its count when it ends or
 *          keeps running, and what breaks a loop.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include "../../../src/video/ati/vid_ati.h"
#include "cpu.h"

cpu_state_t cpu_state;

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

/* The lines logged, in order. */
static char     lines[64][160];
static unsigned nlines;

void
always_log(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    if (nlines < (sizeof(lines) / sizeof(lines[0])))
        vsnprintf(lines[nlines++], sizeof(lines[0]), fmt, ap);
    va_end(ap);
}

static void
fresh(ati_trace_t *t)
{
    memset(t, 0, sizeof(ati_trace_t));
    t->chip      = "RADEON";
    t->on        = 1;
    nlines       = 0;
    CS           = 0xc000;
    cpu_state.pc = 0x1234;
}

static int
line_is(unsigned n, const char *want)
{
    if ((n < nlines) && !strcmp(lines[n], want))
        return 1;
    fprintf(stderr, "line %u: \"%s\", want \"%s\"", n, (n < nlines) ? lines[n] : "(none)", want);
    return 0;
}

static void
line_tests(void)
{
    ati_trace_t t;

    fresh(&t);
    t.on = 0;
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0xe40, 4, 0x140, 0);
    CHECK(nlines == 0);

    fresh(&t);
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0xe40, 4, 0x140, 0);
    ati_trace_access(&t, ATI_TRACE_IO, 1, 0x09, 1, 0x0d, 1);
    ati_trace_access(&t, ATI_TRACE_PLL, 1, 0x37, 1, 0x07, 0);
    ati_trace_access(&t, ATI_TRACE_PLL, 0, 0x34, 4, 0xffff8000, 0);
    ati_trace_access(&t, ATI_TRACE_VGA, 0, 0x3da, 1, 0x09, 0);
    ati_trace_access(&t, ATI_TRACE_INDEX, 0, 0x80000010, 2, 0xbeef, 0);
    CHECK(line_is(0, "RADEON MMIO R [c000:00001234] off=0e40 size=4 value=00000140\n"));
    CHECK(line_is(1, "RADEON IO W [c000:00001234] off=09 size=1 value=0d unclaimed\n"));
    CHECK(line_is(2, "RADEON PLL W [c000:00001234] index=0d.3 size=1 value=07\n"));
    CHECK(line_is(3, "RADEON PLL R [c000:00001234] index=0d size=4 value=ffff8000\n"));
    CHECK(line_is(4, "RADEON VGA R [c000:00001234] port=3da size=1 value=09\n"));
    CHECK(line_is(5, "RADEON INDEX R [c000:00001234] off=80000010 size=2 value=beef\n"));
    CHECK(nlines == 6);
}

/* A poll of one register: shown twice, then counted until its value
   changes. */
static void
poll_tests(void)
{
    ati_trace_t t;

    fresh(&t);
    for (int i = 0; i < 5; i++)
        ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x150, 4, 0, 0);
    CHECK(nlines == 2);
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x150, 4, 4, 0);
    CHECK(line_is(2, "RADEON the last 1 accesses repeated 3 more times\n"));
    CHECK(line_is(3, "RADEON MMIO R [c000:00001234] off=0150 size=4 value=00000004\n"));
    CHECK(nlines == 4);

    /* The same access from elsewhere in the code is another poll. */
    fresh(&t);
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x150, 4, 0, 0);
    cpu_state.pc = 0x1240;
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x150, 4, 0, 0);
    cpu_state.pc = 0x1250;
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x150, 4, 0, 0);
    CHECK(nlines == 3);
}

/* A loop of an index write and a data read, run ten times: two runs
   shown, eight counted. */
static void
loop_tests(void)
{
    ati_trace_t t;

    fresh(&t);
    for (int i = 0; i < 10; i++) {
        ati_trace_access(&t, ATI_TRACE_MMIO, 1, 0x008, 1, 0x14, 0);
        ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x00c, 4, 0, 0);
    }
    CHECK(nlines == 4);
    ati_trace_access(&t, ATI_TRACE_MMIO, 1, 0x008, 1, 0x14, 0);
    ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0x00c, 4, 0x80000, 0);
    CHECK(line_is(4, "RADEON the last 2 accesses repeated 8 more times, the last partly\n"));
    CHECK(line_is(5, "RADEON MMIO R [c000:00001234] off=000c size=4 value=00080000\n"));
    CHECK(nlines == 6);
    ati_trace_flush(&t);
    CHECK(nlines == 6);

    /* A loop longer than ATI_TRACE_LOOP is shown in full. */
    fresh(&t);
    for (int run = 0; run < 3; run++) {
        for (uint32_t i = 0; i <= ATI_TRACE_LOOP; i++)
            ati_trace_access(&t, ATI_TRACE_MMIO, 0, i * 4, 4, 0, 0);
    }
    CHECK(nlines == (3 * (ATI_TRACE_LOOP + 1)));
}

/* A loop that keeps running is reported at 1000 runs and each power of
   ten after, and its count given when it is flushed. */
static void
report_tests(void)
{
    ati_trace_t t;

    fresh(&t);
    for (int i = 0; i < 2 + 1000; i++)
        ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0xe40, 4, 0x80000000, 0);
    CHECK(line_is(2, "RADEON the last 1 accesses still repeating, 1000 times so far\n"));
    CHECK(nlines == 3);
    for (int i = 0; i < 9000; i++)
        ati_trace_access(&t, ATI_TRACE_MMIO, 0, 0xe40, 4, 0x80000000, 0);
    CHECK(line_is(3, "RADEON the last 1 accesses still repeating, 10000 times so far\n"));
    CHECK(nlines == 4);
    ati_trace_flush(&t);
    CHECK(line_is(4, "RADEON the last 1 accesses repeated 10000 more times\n"));
    CHECK(nlines == 5);
}

int
main(void)
{
    line_tests();
    poll_tests();
    loop_tests();
    report_tests();
    printf("ATI bus trace: %u failures\n", failures);
    return failures != 0;
}
