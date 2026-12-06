/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator under the drive descriptors, stood in for in the
 *          tests: what its drives were asked, in order, and how often the
 *          settings were saved.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef MACHINE_DRIVES_STUBS_HPP
#define MACHINE_DRIVES_STUBS_HPP

#include <QStringList>

namespace stubs {

/* What the drives and the status hooks were asked */
extern QStringList asked;
extern int         saved;

void reset();

}

#endif
