/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The PCI, MCA and EISA slots of the machine this process runs,
 *          for the slot list: read from the buses' own tables and from the
 *          cards' identification registers, while the emulator is held.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_TOOLS_SLOTS_HPP
#define QT_TOOLS_SLOTS_HPP

#include "qt_quick_slots.hpp"

class AppMachineSlots final : public MachineSlots {
    Q_OBJECT

public:
    using MachineSlots::MachineSlots;

    QString machineName() const override;
    bool    has(Bus bus) const override;
    bool    read(Bus bus, QList<Card> &cards) override;
};

#endif
