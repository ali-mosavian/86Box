/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ATI register file (vid_ati_regs.c): blocks claiming
 *          ranges, the first table's block winning an offset, a block
 *          declining an offset, declared registers' reset values and
 *          writable bits, undeclared registers kept and traced on first
 *          access, byte lanes, accesses split at a dword, offsets
 *          wrapping, and a chip's queue taking the host's writes.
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
#include <86box/plat_unused.h>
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

static int
line_is(unsigned n, const char *want)
{
    if ((n < nlines) && !strcmp(lines[n], want))
        return 1;
    fprintf(stderr, "line %u: \"%s\", want \"%s\"", n, (n < nlines) ? lines[n] : "(none)", want);
    return 0;
}

/* A block over 10h-1Ch: 10h reads a constant, 14h takes writes, the rest
   it leaves to the file. */
static uint32_t written_val;
static uint32_t written_mask;

static uint32_t read_mask;

static int
blk_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    (void) regs;
    read_mask = mask;
    if (off != 0x10)
        return 0;
    *val = 0xcafe0010;
    return 1;
}

static int
blk_write(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask)
{
    (void) regs;
    if (off != 0x14)
        return 0;
    written_val  = val;
    written_mask = mask;
    return 1;
}

/* A second block that also lists 10h: the first claims it. */
static int
other_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    (void) regs;
    (void) off;
    (void) mask;
    *val = 0xdeadbeef;
    return 1;
}

static const ati_regs_block_t blocks[] = {
    { 0x10, 0x1c, blk_read,   blk_write },
    { 0x00, 0x10, other_read, NULL      },
};

static const ati_regs_def_t defs[] = {
    { 0x40, 0x00000140, 0x00000000 }, /* read only */
    { 0x44, 0x12345678, 0x0000ffff },
};

/* A later block's table: it lists 10h-20h, of which the first table's
   blocks keep 10h-1Ch, and declares 48h. */
static int
late_read(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val)
{
    (void) regs;
    (void) mask;
    *val = 0x1a7e0000 | off;
    return 1;
}

static const ati_regs_block_t late_blocks[] = {
    { 0x10, 0x20, late_read, NULL },
};

static const ati_regs_def_t late_defs[] = {
    { 0x48, 0x00000055, 0x000000ff },
};

static const ati_regs_table_t first_table = { blocks, 2, defs, 2 };
static const ati_regs_table_t late_table  = { late_blocks, 1, late_defs, 1 };

static const ati_regs_table_t *const tables[] = { &first_table, &late_table };

static ati_regs_t  regs;
static ati_trace_t trace;

static void
fresh(void)
{
    ati_regs_close(&regs);
    CHECK(ati_regs_init(&regs, 0x10000, tables, 2, NULL));
    memset(&trace, 0, sizeof(trace));
    trace.chip   = "RADEON";
    trace.on     = 1;
    regs.trace   = &trace;
    nlines       = 0;
    CS           = 0xc000;
    cpu_state.pc = 0x0100;
}

static void
block_tests(void)
{
    fresh();
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x10, 4) == 0xcafe0010);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x12, 2) == 0xcafe && read_mask == 0xffff0000);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x0c, 4) == 0xdeadbeef);

    /* The block sees a byte write in its lane, with the lane's mask. */
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x15, 0xab, 1);
    CHECK(written_val == 0x0000ab00 && written_mask == 0x0000ff00);
    CHECK(ati_regs_stored(&regs, 0x14) == 0);

    /* An offset the block declines is kept by the file, and traced as a
       gap the first time. */
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x18, 0x11223344, 4);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x18, 4) == 0x11223344);
    CHECK(line_is(4, "RADEON MMIO W [c000:00000100] off=0018 size=4 value=11223344 unclaimed\n"));
    CHECK(line_is(5, "RADEON MMIO R [c000:00000100] off=0018 size=4 value=11223344\n"));

    /* The later table's block has only what the first table's leave. */
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x20, 4) == 0x1a7e0020);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x1c, 4) == 0);
}

static void
store_tests(void)
{
    fresh();
    /* Declared registers: reset values, writable bits, never a gap. */
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x40, 4) == 0x140);
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x40, 0xffffffff, 4);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x40, 4) == 0x140);
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x44, 0xffffffff, 4);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x44, 4) == 0x1234ffff);
    for (unsigned i = 0; i < nlines; i++)
        CHECK(!strstr(lines[i], "unclaimed"));

    /* An undeclared register keeps what is written, lane by lane. */
    ati_regs_cpu_write(&regs, ATI_TRACE_IO, 0x81, 0xab, 1);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_IO, 0x80, 4) == 0x0000ab00);
    ati_regs_cpu_write(&regs, ATI_TRACE_IO, 0x82, 0x1234, 2);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_IO, 0x80, 4) == 0x1234ab00);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_IO, 0x81, 2) == 0x34ab);
    CHECK(line_is(5, "RADEON IO W [c000:00000100] off=81 size=1 value=ab unclaimed\n"));
    CHECK(line_is(6, "RADEON IO R [c000:00000100] off=80 size=4 value=0000ab00\n"));

    /* A word across a dword goes a byte at a time. */
    nlines = 0;
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x83, 0x5566, 2);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x80, 4) == 0x6634ab00);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x84, 4) == 0x00000055);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x83, 2) == 0x5566);
    CHECK(line_is(0, "RADEON MMIO W [c000:00000100] off=0083 size=1 value=66\n"));
    CHECK(line_is(1, "RADEON MMIO W [c000:00000100] off=0084 size=1 value=55 unclaimed\n"));

    /* ati_regs_store keeps to the writable bits too. */
    ati_regs_store(&regs, 0x44, 0xabcdabcd, 0xffffffff);
    CHECK(ati_regs_stored(&regs, 0x44) == 0x1234abcd);

    /* Offsets wrap at the file's size. */
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x10044, 4) == 0x1234abcd);

    /* A reset: declared registers to their values, every table's, the
       rest to 0. */
    ati_regs_store(&regs, 0x48, 0xffffffff, 0xffffffff);
    CHECK(ati_regs_stored(&regs, 0x48) == 0xff);
    ati_regs_reset(&regs);
    CHECK(ati_regs_stored(&regs, 0x44) == 0x12345678 && ati_regs_stored(&regs, 0x80) == 0);
    CHECK(ati_regs_stored(&regs, 0x48) == 0x55);
}

/* Without a trace nothing is logged. */
static void
untraced_tests(void)
{
    fresh();
    regs.trace = NULL;
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x200, 1, 4);
    CHECK(ati_regs_cpu_read(&regs, ATI_TRACE_MMIO, 0x200, 4) == 1);
    CHECK(nlines == 0);
}

/* A chip's queue is offered each dword the host writes, at its dword
   offset with the written lanes; a write it takes is not made, one it
   declines is. The chip's own writes do not go through it. */
static uint32_t queued_off;
static uint32_t queued_val;
static uint32_t queued_mask;

static int
queue_odd(UNUSED(ati_regs_t *r), UNUSED(ati_trace_path_t path), uint32_t off, uint32_t val, uint32_t mask)
{
    queued_off  = off;
    queued_val  = val;
    queued_mask = mask;
    return (off & 0x100) != 0;
}

static void
queue_tests(void)
{
    fresh();
    regs.queue = queue_odd;
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x10302, 0xabcd, 2);
    CHECK(queued_off == 0x300 && queued_val == 0xabcd0000 && queued_mask == 0xffff0000);
    CHECK(ati_regs_stored(&regs, 0x300) == 0 && nlines == 0);
    ati_regs_cpu_write(&regs, ATI_TRACE_MMIO, 0x200, 7, 4);
    CHECK(queued_off == 0x200 && ati_regs_stored(&regs, 0x200) == 7);
    ati_regs_write(&regs, ATI_TRACE_ENGINE, 0x300, 9, 0xffffffff);
    CHECK(queued_off == 0x200 && ati_regs_stored(&regs, 0x300) == 9);
}

int
main(void)
{
    block_tests();
    store_tests();
    untraced_tests();
    queue_tests();
    ati_regs_close(&regs);
    printf("ATI register file: %u failures\n", failures);
    return failures != 0;
}
