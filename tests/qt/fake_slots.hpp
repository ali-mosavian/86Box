/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          A machine's slots in the test's own cards, for the slot list's
 *          tests: a 440BX board's PCI cards and an EISA bus beside them,
 *          or an MCA machine's adapters. The test can make it busy, change
 *          its cards, and sees each read.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef FAKE_SLOTS_HPP
#define FAKE_SLOTS_HPP

#include "qt_quick_slots.hpp"

#include <QMap>

class FakeSlots final : public MachineSlots {
public:
    /* A PCI function */
    static Card pci(const char *name, int slot, int bus, int device, int function, quint16 vendorId, quint16 deviceId, quint8 baseClass,
                    quint8 subClass, int pin = 0, int irq = -1)
    {
        Card card;
        card.name      = QString::fromUtf8(name);
        card.slot      = slot;
        card.bus       = bus;
        card.device    = device;
        card.function  = function;
        card.vendorId  = vendorId;
        card.deviceId  = deviceId;
        card.baseClass = baseClass;
        card.subClass  = subClass;
        card.pin       = pin;
        card.irq       = irq;
        return card;
    }

    /* An MCA or EISA card */
    static Card adapter(const char *name, int slot, const char *id, const QByteArray &setup = {})
    {
        Card card;
        card.name      = QString::fromUtf8(name);
        card.slot      = slot;
        card.adapterId = QString::fromLatin1(id);
        card.setup     = setup;
        return card;
    }

    /* A 440BX board with an EISA bus too, as the slot list's board shows */
    static FakeSlots *board()
    {
        auto *machine       = new FakeSlots;
        machine->cards[Pci] = {
            pci("Intel 440BX", 0, 0, 0x00, 0, 0x8086, 0x7190, 0x06, 0x00),
            pci("Intel 440BX", 0, 0, 0x01, 0, 0x8086, 0x7191, 0x06, 0x04),
            pci("Intel PIIX4", 0, 0, 0x07, 0, 0x8086, 0x7110, 0x06, 0x01),
            pci("Intel PIIX4", 0, 0, 0x07, 1, 0x8086, 0x7111, 0x01, 0x01),
            pci("Intel PIIX4", 0, 0, 0x07, 2, 0x8086, 0x7112, 0x0c, 0x03, 4, 11),
            pci("Realtek RTL8139C+", 2, 0, 0x0b, 0, 0x10ec, 0x8139, 0x02, 0x00, 1, 10),
            pci("Adaptec AHA-2940", 3, 0, 0x0c, 0, 0x9004, 0x8178, 0x01, 0x00, 1, -1),
            pci("NVIDIA GeForce2 GTS", 0, 1, 0x00, 0, 0x10de, 0x0150, 0x03, 0x00, 1, 11),
        };
        machine->cards[Eisa] = {
            adapter("", 0, "ACR1201"),
            adapter("Adaptec AHA-1740", 1, "ADP0000"),
            adapter("", 3, "CPQ6101"),
        };
        return machine;
    }

    /* An MCA machine with two adapters */
    static FakeSlots *mca()
    {
        auto *machine       = new FakeSlots;
        machine->cards[Mca] = {
            adapter("IBM PS/2 ESDI Fixed Disk Controller", 1, "DDFF", QByteArray::fromHex("013e0000")),
            adapter("", 3, "70E5", QByteArray::fromHex("a1000000")),
        };
        return machine;
    }

    QString machineName() const override { return QStringLiteral("Windows 98 SE gaming"); }
    bool    has(Bus bus) const override { return cards.contains(bus); }

    bool read(Bus bus, QList<Card> &found) override
    {
        reads++;
        if (busy)
            return false;
        found = cards.value(bus);
        return true;
    }

    QMap<Bus, QList<Card>> cards;
    bool                   busy  = false;
    int                    reads = 0;
};

#endif
