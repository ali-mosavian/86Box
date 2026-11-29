/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Host services the triangle pipeline's tests share in place of
 *          the emulator's platform layer: what src/thread.cpp calls.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <86box/plat.h>

void
plat_set_thread_name(void *thread, const char *name)
{
    (void) thread;
    (void) name;
}
