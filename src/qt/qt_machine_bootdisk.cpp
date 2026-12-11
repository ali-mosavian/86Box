/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Reads the first sector of each hard disk for its boot record,
 *          55 AA at its end, through the emulator's own image reader on
 *          the machine's thread.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_bootdisk.hpp"

#include <algorithm>
#include <vector>

extern "C" {
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/hdd.h>
#include <86box/runctl.h>
}

namespace {

/* Whether the disk may start the machine */
bool
starts(uint8_t id)
{
    if (!hdd_image_is_loaded(id))
        return true;

    std::vector<uint8_t> sector(std::max<uint32_t>(hdd_image_get_sector_size(id), 512));
    if (hdd_image_read(id, 0, 1, sector.data()) < 0)
        return true;
    return (sector[510] == 0x55) && (sector[511] == 0xaa);
}

void
look(void *answer)
{
    bool &any = *static_cast<bool *>(answer);
    for (int id = 0; (id < HDD_NUM) && !any; id++)
        any = (hdd[id].bus_type != HDD_BUS_DISABLED) && starts(uint8_t(id));
}

}

bool
hardDiskStarts()
{
    bool any = false;
    runctl_call_wait(look, &any);
    return any;
}
