/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The size a new hard disk starts at on each bus: one that works
 *          without change on most machines with that bus. The hard disk
 *          form of the Hardware page uses it until the user gives a size.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_DISKSIZE_HPP
#define QT_HARDWARE_DISKSIZE_HPP

#include <cstdint>

namespace hardware {

struct DiskStart {
    uint32_t cylinders = 0;
    uint32_t heads     = 0;
    uint32_t sectors   = 0;
    /* The size to show, in MB, as if typed; 0 to show what the geometry
       gives */
    int megabytes = 0;
};

/* For a bus of hdd.h's HDD_BUS_* */
DiskStart newDiskStart(int bus);

}

#endif
