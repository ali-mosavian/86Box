/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the tests set in the stand-ins for the emulator under
 *          MachineDevices, beyond the drives' (machine_drives_stubs).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef MACHINE_DEVICES_STUBS_HPP
#define MACHINE_DEVICES_STUBS_HPP

#include <cstdint>
#include <QMap>

#include <map>
#include <utility>

namespace stubs {

/* Each indicator's flags, by kind and index; taking clears its access */
extern std::map<std::pair<int, int>, uint32_t> indicators;
/* How many network cards the machine has, each an NE2000 */
extern int networkCards;
/* Whether each hard disk the machine opened has a boot record, by id;
   one not listed is not open */
extern QMap<int, bool> bootRecords;

void resetDevices();

}

#endif
