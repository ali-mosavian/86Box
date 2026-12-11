/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The slot list's reads of this process's machine, as the old PCI,
 *          MCA and EISA device lists made them. A PCI card is read straight
 *          from its configuration space, never through 0CF8, a function at
 *          a time: its IDs, class code and interrupt pin. An MCA adapter
 *          gives its ID and setup bytes from its POS registers; an EISA
 *          card's ID is the bus's own copy.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_tools_slots.hpp"
#include "qt_tools_hold.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/eisa.h>
#include <86box/machine.h>
#include <86box/mca.h>
#include <86box/pci.h>
}

namespace {

/* A PCI card has eight functions when its header type says so */
constexpr quint8 multiFunction = 0x80;

/* How a slot wires its pins, from the machine's routing of each: a PIRQ
   line, a direct IRQ above PCI_DIRQ_BASE, one inside the chipset above
   PCI_IIRQ_BASE, or none */
QList<MachineSlots::Route>
routesOf(int index, const uint8_t (&routing)[PCI_INT_PINS_NUM])
{
    QList<MachineSlots::Route> routes;
    for (int pin = 0; pin < PCI_INT_PINS_NUM; pin++) {
        MachineSlots::Route route;
        const uint8_t       to = routing[pin];
        if (to >= PCI_DIRQ_BASE) {
            route.kind = MachineSlots::Route::Direct;
            route.irq  = to & 0x0f;
        } else if (to >= PCI_IIRQ_BASE) {
            route.kind = MachineSlots::Route::Internal;
        } else if ((to > 0) && (to <= PCI_IRQS_NUM)) {
            route.kind         = MachineSlots::Route::Pirq;
            route.pirq         = to;
            const uint8_t line = pci_get_irq_line(uint8_t(index), uint8_t(PCI_INTA + pin));
            route.irq          = (line == 0xff) ? -1 : line;
        }
        routes.append(route);
    }
    return routes;
}

void
readPci(QList<MachineSlots::Card> &cards)
{
    for (int index = 0; index < pci_get_nr_slots(); index++) {
        uint8_t  bus     = 0;
        uint8_t  dev     = 0;
        uint8_t  type    = 0;
        uint16_t vendor  = 0xffff;
        uint16_t product = 0xffff;
        uint8_t  routing[PCI_INT_PINS_NUM] {};
        if (!pci_get_slot_info(index, &bus, &dev, &type, routing, &vendor, &product))
            continue;

        const char *name      = pci_get_slot_device_name(index);
        const int   functions = (pci_get_slot_config(index, 0, 0x0e) & multiFunction) ? 8 : 1;
        for (int function = 0; function < functions; function++) {
            const auto config = [index, function](uint8_t reg) { return pci_get_slot_config(index, uint8_t(function), reg); };

            MachineSlots::Card card;
            card.vendorId = quint16(config(0x00) | (config(0x01) << 8));
            if ((card.vendorId == 0xffff) || (card.vendorId == 0x0000))
                continue;
            card.deviceId  = quint16(config(0x02) | (config(0x03) << 8));
            card.subClass  = config(0x0a);
            card.baseClass = config(0x0b);
            card.name      = name ? QString::fromUtf8(name) : QString();
            card.slot      = pci_get_slot_number(index);
            card.bus       = bus;
            card.device    = dev;
            card.function  = function;
            card.routes    = routesOf(index, routing);

            const uint8_t pin = config(0x3d);
            if ((pin >= PCI_INTA) && (pin <= PCI_INTD)) {
                card.pin           = pin;
                const uint8_t line = pci_get_irq_line(uint8_t(index), pin);
                card.irq           = (line == 0xff) ? -1 : line;
            }
            cards.append(card);
        }
    }
}

void
readMca(QList<MachineSlots::Card> &cards)
{
    for (int index = 0; index < mca_get_nr_cards(); index++) {
        const quint16 id = quint16(mca_read_index(0x00, uint8_t(index)) | (mca_read_index(0x01, uint8_t(index)) << 8));
        if (id == 0xffff)
            continue;

        MachineSlots::Card card;
        const char        *name = mca_get_slot_device_name(uint8_t(index));
        card.name               = name ? QString::fromUtf8(name) : QString();
        card.slot               = index + 1;
        card.adapterId          = QString::asprintf("%04X", id);
        for (uint16_t pos = 0x02; pos <= 0x05; pos++)
            card.setup.append(char(mca_read_index(pos, uint8_t(index))));
        cards.append(card);
    }
}

void
readEisa(QList<MachineSlots::Card> &cards)
{
    const uint8_t last = eisa_slots_present();
    for (uint8_t slot = 0; slot <= last; slot++) {
        if (!eisa_slot_occupied(slot))
            continue;

        uint8_t id[4];
        for (uint8_t byte = 0; byte < 4; byte++)
            id[byte] = eisa_slot_id(slot, byte);
        char text[8];
        eisa_id_string(id, text);

        MachineSlots::Card card;
        const char        *name = eisa_get_slot_device_name(slot);
        card.name               = name ? QString::fromUtf8(name) : QString();
        card.slot               = slot;
        card.adapterId          = QString::fromLatin1(text);
        cards.append(card);
    }
}

}

QString
AppMachineSlots::machineName() const
{
    return QString::fromUtf8(vm_name);
}

bool
AppMachineSlots::has(Bus bus) const
{
    switch (bus) {
        case Mca:
            return machine_has_bus(machine, MACHINE_BUS_MCA);
        case Eisa:
            return machine_has_bus(machine, MACHINE_BUS_EISA);
        default:
            return machine_has_bus(machine, MACHINE_BUS_PCI);
    }
}

bool
AppMachineSlots::read(Bus bus, QList<Card> &cards)
{
    const MachineHold hold;
    if (!hold)
        return false;
    cards.clear();
    switch (bus) {
        case Mca:
            readMca(cards);
            break;
        case Eisa:
            readEisa(cards);
            break;
        default:
            readPci(cards);
            break;
    }
    return true;
}
