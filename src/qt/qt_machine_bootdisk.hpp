/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Whether a running machine's hard disks hold anything to start
 *          from: a boot record in a disk's first sector. MachineDevices
 *          asks it when no drive holds an image, to say "Nothing to start
 *          from" in the strip.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_BOOTDISK_HPP
#define QT_MACHINE_BOOTDISK_HPP

/* Whether any hard disk may start the machine: one with a boot record, or
   one not opened yet, which cannot be told. Read on the machine's thread. */
bool hardDiskStarts();

#endif
