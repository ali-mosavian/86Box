/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's short names put in plain words for the Hardware
 *          page and the Library's parts: "ISA16" reads "16-bit ISA", "VLB"
 *          "VESA local bus".
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_WORDS_HPP
#define QT_HARDWARE_WORDS_HPP

#include <QString>

namespace hardware {

/* A bus as device_get_bus_name() gives it, in words; a name it does not
   know comes back as it is */
QString busWords(const QString &bus);

}

#endif
