/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI bus trace: under BOX_VIDEO_TRACE, a line for each access a
 *          chip takes, with the guest's CS:EIP, so a firmware or driver
 *          run shows what it touches. A loop that repeats the same
 *          accesses, a poll waiting for a bit or a counter, is shown
 *          twice and then counted, and a count that keeps growing is
 *          reported, so a wait the model never ends stands out. The
 *          accesses are the bring-up runbook's taps T3 (VGA and index
 *          windows) and T4 (registers and video memory); the format
 *          follows the NVIDIA devices' BOX_VIDEO_TRACE lines.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include "vid_ati.h"
#include "cpu.h"

/* How each path is shown: its name, what an address is, its digits. */
static const struct {
    const char *name;
    const char *key;
    int         digits;
    int         indexed; /* an index space of dwords: the index, then the byte */
} paths[ATI_TRACE_PATHS] = {
    [ATI_TRACE_MMIO]   = { "MMIO",   "off",   4, 0 },
    [ATI_TRACE_IO]     = { "IO",     "off",   2, 0 },
    [ATI_TRACE_INDEX]  = { "INDEX",  "off",   8, 0 },
    [ATI_TRACE_PLL]    = { "PLL",    "index", 2, 1 },
    [ATI_TRACE_VGA]    = { "VGA",    "port",  3, 0 },
    [ATI_TRACE_FB]     = { "FB",     "addr",  8, 0 },
    [ATI_TRACE_ENGINE] = { "ENGINE", "off",   4, 0 },
    [ATI_TRACE_CP]     = { "CP",     "addr",  8, 0 },
};

/* A loop still running is reported each time its count reaches another
   power of ten from this one up. */
#define REPORT_FROM 1000

static int
same(const ati_trace_access_t *a, const ati_trace_access_t *b)
{
    return (a->path == b->path) && (a->write == b->write) && (a->size == b->size) && (a->addr == b->addr)
        && (a->val == b->val) && (a->code_seg == b->code_seg) && (a->pc == b->pc);
}

/* The access n accesses before the next: 1 is the latest. */
static const ati_trace_access_t *
back(const ati_trace_t *t, unsigned n)
{
    return &t->ring[(t->head + ATI_TRACE_RING - n) % ATI_TRACE_RING];
}

static void
push(ati_trace_t *t, const ati_trace_access_t *a)
{
    t->ring[t->head] = *a;
    t->head          = (t->head + 1) % ATI_TRACE_RING;
    if (t->count < ATI_TRACE_RING)
        t->count++;
}

/* The shortest period p with a and the p - 1 accesses before it equal to
   the p accesses before those: the loop has just run twice. 0: none. */
static unsigned
loop_ending_with(const ati_trace_t *t, const ati_trace_access_t *a)
{
    for (unsigned p = 1; p <= ATI_TRACE_LOOP; p++) {
        unsigned i;

        if (t->count < ((2 * p) - 1) || !same(a, back(t, p)))
            continue;
        for (i = 1; i < p; i++) {
            if (!same(back(t, i), back(t, i + p)))
                break;
        }
        if (i == p)
            return p;
    }
    return 0;
}

static void
print(const ati_trace_t *t, const ati_trace_access_t *a, int unclaimed)
{
    const int indexed = paths[a->path].indexed;
    char      byte[8] = "";

    if (indexed && (a->addr & 3))
        snprintf(byte, sizeof(byte), ".%u", a->addr & 3);
    always_log("%s %s %c [%04x:%08x] %s=%0*x%s size=%u value=%0*x%s\n", t->chip, paths[a->path].name,
               a->write ? 'W' : 'R', a->code_seg, a->pc, paths[a->path].key, paths[a->path].digits,
               indexed ? (a->addr >> 2) : a->addr, byte, a->size, a->size * 2, a->val, unclaimed ? " unclaimed" : "");
}

void
ati_trace_flush(ati_trace_t *t)
{
    if (!t->period)
        return;
    if (t->matched)
        always_log("%s the last %u accesses repeated %llu more times%s\n", t->chip, t->period,
                   (unsigned long long) (t->matched / t->period), (t->matched % t->period) ? ", the last partly" : "");
    t->period  = 0;
    t->matched = 0;
}

void
ati_trace_access(ati_trace_t *t, ati_trace_path_t path, int write, uint32_t addr, unsigned size, uint32_t val,
                 int unclaimed)
{
    const ati_trace_access_t a = { .code_seg = CS,
                                   .pc       = cpu_state.pc,
                                   .path     = path,
                                   .write    = !!write,
                                   .size     = size,
                                   .addr     = addr,
                                   .val      = val };

    if (!t->on)
        return;

    if (t->period) {
        if (same(&a, back(t, t->period))) {
            push(t, &a);
            t->matched++;
            if (!(t->matched % t->period)) {
                const uint64_t runs = t->matched / t->period;

                if (runs >= REPORT_FROM) {
                    uint64_t power = REPORT_FROM;

                    while (power < runs)
                        power *= 10;
                    if (power == runs)
                        always_log("%s the last %u accesses still repeating, %llu times so far\n", t->chip, t->period,
                                   (unsigned long long) runs);
                }
            }
            return;
        }
        ati_trace_flush(t);
    }

    t->period = loop_ending_with(t, &a);
    push(t, &a);
    print(t, &a, unclaimed);
}
