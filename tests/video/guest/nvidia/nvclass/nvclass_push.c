/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NV4-style DMA push channel: the method header format, PUT/GET
 *          and the JUMP the NVIDIA drivers use to wrap.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

#define PUT  (0x40 / 4)
#define GET  (0x44 / 4)
#define JUMP 0x20000000u

void
nvc_push_init(nvc_push *p, volatile u32 *buf, u32 bytes, volatile u32 *control, u32 timeout_ms)
{
    p->buf        = buf;
    p->words      = bytes / 4;
    p->cur        = 0;
    p->control    = control;
    p->stalled    = 0;
    p->timeout_ms = timeout_ms ? timeout_ms : 1500;
}

/* Waits until the channel has fetched everything up to PUT. */
static int
drained(nvc_push *p)
{
    u32 start = plat_ms(), put = p->cur * 4;
    while (p->control[GET] != put) {
        if (plat_ms() - start >= p->timeout_ms)
            return 0;
        plat_pause();
    }
    return 1;
}

int
nvc_push_kick(nvc_push *p)
{
    volatile u32 sink;
    if (p->stalled)
        return -1;
    if (p->cur)
        sink = p->buf[p->cur - 1]; /* the drivers read one word back before PUT (write-combining flush) */
    (void) sink;
    p->control[PUT] = p->cur * 4;
    if (p->cur < p->words / 2)
        return 0;
    if (!drained(p)) {
        p->stalled = 1;
        return -1;
    }
    p->buf[p->cur]  = JUMP;
    p->cur          = 0;
    p->control[PUT] = 0;
    return 0;
}

/* Writes PUT as byte offset `put`, wherever the words written end, and waits up to the timeout for GET to reach it.
   Returns GET. The channel takes nothing more: the caller gives it up. */
u32
nvc_push_put(nvc_push *p, u32 put)
{
    volatile u32 sink;
    u32          start = plat_ms();
    if (p->cur)
        sink = p->buf[p->cur - 1];
    (void) sink;
    p->control[PUT] = put;
    while (p->control[GET] != put && plat_ms() - start < p->timeout_ms)
        plat_pause();
    p->stalled = 1;
    return p->control[GET];
}

void
nvc_push_words(nvc_push *p, const u32 *words, unsigned count)
{
    unsigned i;
    if (p->stalled || count + 2 > p->words / 2)
        return;
    if (p->cur + count + 2 > p->words && nvc_push_kick(p) < 0)
        return;
    for (i = 0; i < count; i++)
        p->buf[p->cur++] = words[i];
}

void
nvc_push_methods(nvc_push *p, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    unsigned i;
    while (count && !p->stalled) {
        unsigned n = count > 2047 ? 2047 : count;
        if (p->cur + n + 2 > p->words && nvc_push_kick(p) < 0)
            return;
        p->buf[p->cur++] = (u32) n << 18 | (u32) (subc & 7) << 13 | (mthd & 0x1FFC);
        for (i = 0; i < n; i++)
            p->buf[p->cur++] = data[i];
        data += n;
        mthd += 4 * n;
        count -= n;
    }
}
