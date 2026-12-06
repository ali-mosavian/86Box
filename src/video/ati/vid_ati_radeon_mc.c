/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Radeon R100 family: the memory controller, as far as
 *          traces have shown it.
 *
 *          MC_STATUS: the video BIOS's memory init script waits for
 *          MEM_PWRUP_COMPL_A and _B after each SDRAM reset (RE: Radeon
 *          7000 PCI 113-85534-101, script opcode 0Fh @c000:6a26), and
 *          xf86-video-ati waits for MC_IDLE. Emulated memory needs no
 *          power-up time and nothing yet queues frame buffer requests, so
 *          the controller is always powered up and idle: 7, the value
 *          boards read when idle.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: MC_STATUS
 *              (p. 2-76).
 *
 *          [2] Register dumps of Radeon 7000 boards (linux-hardware.org
 *              probes): MC_STATUS 7 when idle.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/rom.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_radeon.h"

#define MEM_PWRUP_COMPL_A 0x00000001
#define MEM_PWRUP_COMPL_B 0x00000002
#define MC_IDLE           0x00000004

/* MC_STATUS is read only [1]. */
static const ati_regs_def_t mc_defs[] = {
    { RADEON_MC_STATUS, MEM_PWRUP_COMPL_A | MEM_PWRUP_COMPL_B | MC_IDLE, 0 },
};

const ati_regs_table_t radeon_mc_regs = { NULL, 0, mc_defs, sizeof(mc_defs) / sizeof(mc_defs[0]) };
