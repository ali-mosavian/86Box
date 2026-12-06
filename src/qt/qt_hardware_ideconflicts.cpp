/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Which IDE conflicts a Hardware page section's warning lists.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_ideconflicts.hpp"

namespace hardware {

QList<int>
ownConflicts(const QList<QList<const void *>> &conflicts, const QList<const void *> &own)
{
    QList<int> listed;
    for (int i = 0; i < conflicts.size(); i++) {
        for (const void *device : conflicts.at(i)) {
            if (own.contains(device)) {
                listed.append(i);
                break;
            }
        }
    }
    return listed;
}

}
