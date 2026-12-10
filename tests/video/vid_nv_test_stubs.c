/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stubs shared by the NVIDIA NV4 to NV15 tests, for what the
 *          renderer bridge (vid_nv_gfx3d.c) and the 2D executor reach
 *          besides gfx3d: PFIFO's DMA state, PGRAPH's channel and
 *          errors, and the host bus,
 *          which these tests run without a clock for: they count the
 *          transfers it takes.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

void
fatal(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(EXIT_FAILURE);
}

/* Whether PFIFO runs a DMA pushbuffer, as a test sets it. */
int nv_test_dma_active;

int
nv_pfifo_dma_active(const nv_t *d)
{
    (void) d;
    return nv_test_dma_active;
}

unsigned
nv_pgraph_channel(const nv_t *d)
{
    (void) d;
    return 0;
}

/* The bus-master transfers from system memory: how many, and their bytes in all. */
unsigned nv_test_bus_transfers;
uint64_t nv_test_bus_bytes;

uint64_t
nv_bus_master(nv_t *d, unsigned target, uint32_t bytes)
{
    (void) d;
    if (target >= NV_DMA_TARGET_PCI && bytes) {
        nv_test_bus_transfers++;
        nv_test_bus_bytes += bytes;
    }
    return 0;
}

/* The kept registers (vid_nv_mmio.c), which these tests do not reach. */
uint32_t
nv_kept_read(const nv_t *d, uint32_t addr)
{
    (void) d;
    (void) addr;
    return 0;
}

void
nv_kept_write(nv_t *d, uint32_t addr, uint32_t value)
{
    (void) d;
    (void) addr;
    (void) value;
}

/* PGRAPH's errors (vid_nv_pgraph.c): these tests' chips, with no error interrupt, raise none. */
void
nv_pgraph_error(nv_t *d, uint32_t source)
{
    (void) d;
    (void) source;
}
