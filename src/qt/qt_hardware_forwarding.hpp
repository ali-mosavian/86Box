/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Port forwarding of a SLiRP connection for the Hardware page:
 *          the rules the emulator keeps per network card or PC Card, the
 *          row that counts them and the dialog that lists them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_FORWARDING_HPP
#define QT_HARDWARE_FORWARDING_HPP

#include "qt_hardware_table.hpp"

namespace hardware {

/* A Port forwarding row under key in section, for the emulator's network
   card nic: a card's slot, or NET_CARD_MAX and a PC Card's socket. owner
   names it in the dialog; tailor sets more of its part, such as when a
   change applies. */
void addForwarding(Table &table, Host &host, const QString &key, const QString &section, int nic, const QString &owner,
                   const std::function<bool(const parts::Draft &)> &shown,
                   const std::function<void(parts::Part &)>        &tailor = {});
}

#endif
