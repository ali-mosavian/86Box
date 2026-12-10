/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The 86Box services an NVIDIA device needs, for tests that run
 *          a whole device: a CPU clock of 1 GHz, so that a cycle is a
 *          nanosecond, a PCI clock of 30 ns and an AGP clock of 15 ns,
 *          timers the test runs, system memory with a log of the
 *          device's reads, the interrupt line, memory mappings and an
 *          SVGA core that keeps its registers and timings.
 */
#ifndef VID_NV_DEVICE_STUBS_H
#define VID_NV_DEVICE_STUBS_H

#include <stdint.h>

struct svga_t;

#define NV_TEST_SYSTEM_SIZE 0x10000u
#define NV_TEST_BUS_READS   64u

extern uint8_t  nv_test_system[NV_TEST_SYSTEM_SIZE];
extern uint32_t nv_test_bus_reads[NV_TEST_BUS_READS][2]; /* address and size of each block read */
extern unsigned nv_test_bus_read_count;
extern int      nv_test_irq;
extern unsigned nv_test_recalcs;     /* svga_recalctimings calls */
extern unsigned nv_test_lut_lookups; /* svga_lookup_lut_ram calls */
extern int      nv_test_core_bpp;    /* the depth svga_recalctimings last picked the renderer by */
extern int      nv_test_video_bus;   /* the bus type of the timings the card last gave video_inform; -1: none */

/* Back to time 0 with no timers, no system memory contents, no reads logged, no CPU clocks charged, no host access
   timings, and the bus clocks above. */
void nv_test_reset(void);

/* The CPU clocks the card's bus accesses have charged since the reset. */
int nv_test_bus_clocks(void);

/* Runs the timers due up to `ns`, each at its time, then sets the time to `ns`. */
void nv_test_run_to(uint64_t ns);

/* The time from now to the next timer, 0 for none. */
uint64_t nv_test_wakeup(void);

/* The display timings the SVGA core and the device's own registers give, without counting as a recalculation. */
void nv_test_recompute(struct svga_t *svga);

#endif
