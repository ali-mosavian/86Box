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
#include "qt_hardware_disksize.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/hdd.h>
}

namespace hardware {

DiskStart
newDiskStart(int bus)
{
    switch (bus) {
        case HDD_BUS_MFM:
        case HDD_BUS_XTA:
            /* IBM type 2: the Xebec's largest, and known to the AT BIOS and
               the PS/1's controller; a geometry outside their tables fails */
            return { 615, 4, 17, 0 };
        case HDD_BUS_SASI:
            /* The largest clean size the PC-9801-27's BIOS offers */
            return { 615, 8, 33, 0 };
        default:
            break;
    }

    /* As much as the bus takes, up to the 2 GB every DOS and Windows 9x
       takes whole */
    constexpr int most = 2048;
    DiskStart     start;
    start.megabytes = most;
    hdd_image_calc_chs(&start.cylinders, &start.heads, &start.sectors, most);
    return start;
}

}
