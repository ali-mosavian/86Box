/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator under the drive descriptors, stood in for in the
 *          tests: what its drives were asked, in order, how often the
 *          settings were saved, and the PC Cards it offers.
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

/* The PC Card sockets: whether the machine set them up, the cards by type
   (type 0 is none), which type is a CompactFlash card and its image */
extern bool        slotsActive;
extern QStringList cardNames;
extern int         cfType;
extern QString     cfImage;

/* Every floppy drive: its tracks, and whether it is 5.25 inch, high or
   extra density and double-sided */
struct Floppy {
    int  maxTrack = 0;
    bool is525    = false;
    bool hd       = false;
    bool ed       = false;
    bool sides    = false;
    int  type     = 0; /* none, as fdd_get_type() answers */
};
extern Floppy floppy;

void reset();

}

#endif
