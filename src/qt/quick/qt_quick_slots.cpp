/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The slot list's model: the cards MachineSlots reads on one bus,
 *          each column in words, the columns each bus has, and the list as
 *          plain text to paste into a report.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_slots.hpp"

#include <QClipboard>
#include <QGuiApplication>

#include <algorithm>
#include <tuple>

namespace {

/* Reads a second while live */
constexpr int refreshMs = 1000;

QString
busName(int bus)
{
    switch (bus) {
        case MachineSlots::Mca:
            return QStringLiteral("MCA");
        case MachineSlots::Eisa:
            return QStringLiteral("EISA");
        default:
            return QStringLiteral("PCI");
    }
}

/* A bus's columns, by role, in order */
QList<int>
rolesOf(int bus)
{
    switch (bus) {
        case MachineSlots::Mca:
            return { SlotList::SlotRole, SlotList::NameRole, SlotList::IdsRole, SlotList::SetupRole, SlotList::FileRole };
        case MachineSlots::Eisa:
            return { SlotList::SlotRole, SlotList::NameRole, SlotList::IdsRole, SlotList::FileRole };
        default:
            return { SlotList::SlotRole, SlotList::NameRole, SlotList::IdsRole, SlotList::IrqRole, SlotList::KindRole };
    }
}

QString
titleOf(int bus, int role)
{
    switch (role) {
        case SlotList::SlotRole:
            return SlotList::tr("Slot");
        case SlotList::NameRole:
            return SlotList::tr("Card");
        case SlotList::IdsRole:
            return (bus == MachineSlots::Pci) ? SlotList::tr("Maker and device") : SlotList::tr("Adapter ID");
        case SlotList::IrqRole:
            return SlotList::tr("IRQ");
        case SlotList::KindRole:
            return SlotList::tr("Kind");
        case SlotList::SetupRole:
            return SlotList::tr("Setup bytes");
        case SlotList::FileRole:
            return SlotList::tr("Setup file");
        default:
            return {};
    }
}

/* Where a card sits: PCI by bus, device and function, the others by slot */
bool
before(const MachineSlots::Card &a, const MachineSlots::Card &b)
{
    return std::tie(a.bus, a.device, a.function, a.slot) < std::tie(b.bus, b.device, b.function, b.slot);
}
}

bool
MachineSlots::Card::operator==(const Card &other) const
{
    return (name == other.name) && (slot == other.slot) && (bus == other.bus) && (device == other.device) && (function == other.function)
        && (vendorId == other.vendorId) && (deviceId == other.deviceId) && (baseClass == other.baseClass) && (subClass == other.subClass)
        && (pin == other.pin) && (irq == other.irq) && (adapterId == other.adapterId) && (setup == other.setup);
}

SlotList::SlotList(QObject *parent)
    : QAbstractListModel(parent)
{
    connect(&timer, &QTimer::timeout, this, &SlotList::refresh);
}

int
SlotList::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant
SlotList::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || (index.row() >= cards.size()))
        return {};
    return cell(cards.at(index.row()), role);
}

QHash<int, QByteArray>
SlotList::roleNames() const
{
    return {
        { SlotRole,  "slot"  },
        { PlaceRole, "place" },
        { NameRole,  "name"  },
        { IdsRole,   "ids"   },
        { IrqRole,   "irq"   },
        { KindRole,  "kind"  },
        { SetupRole, "setup" },
        { FileRole,  "file"  },
    };
}

void
SlotList::setMachine(MachineSlots *machine)
{
    if (source == machine)
        return;
    source = machine;
    emit machineChanged();

    /* The first bus it has */
    for (const int bus : { MachineSlots::Pci, MachineSlots::Mca, MachineSlots::Eisa }) {
        if (has(bus)) {
            if (bus != shownBus) {
                shownBus = bus;
                emit busChanged();
            }
            break;
        }
    }
    beginResetModel();
    cards.clear();
    endResetModel();
    hasRead = false;
    emit countChanged();
    refresh();
}

void
SlotList::setBus(int bus)
{
    if ((bus == shownBus) || !has(bus))
        return;
    shownBus = bus;
    beginResetModel();
    cards.clear();
    endResetModel();
    hasRead = false;
    emit busChanged();
    emit countChanged();
    refresh();
}

QVariantList
SlotList::columns() const
{
    QVariantList                 list;
    const QHash<int, QByteArray> names = roleNames();
    for (const int role : rolesOf(shownBus))
        list.append(QVariantMap {
            { QStringLiteral("role"), QString::fromLatin1(names.value(role)) },
            { QStringLiteral("title"), titleOf(shownBus, role) }
        });
    return list;
}

void
SlotList::setLive(bool live)
{
    if (live == isLive)
        return;
    isLive = live;
    emit liveChanged();
    if (isLive) {
        refresh();
        timer.start(refreshMs);
    } else
        timer.stop();
}

bool
SlotList::has(int bus) const
{
    return source && (bus >= MachineSlots::Pci) && (bus <= MachineSlots::Eisa) && source->has(MachineSlots::Bus(bus));
}

void
SlotList::refresh()
{
    if (!has(shownBus))
        return;

    QList<MachineSlots::Card> found;
    if (!source->read(MachineSlots::Bus(shownBus), found)) {
        setBusy(true);
        return;
    }
    std::stable_sort(found.begin(), found.end(), before);
    const int before = count();
    if (found != cards) {
        beginResetModel();
        cards = found;
        endResetModel();
    }
    if (!hasRead) {
        hasRead = true;
        emit busyChanged();
    }
    setBusy(false);
    if (count() != before)
        emit countChanged();
}

void
SlotList::setBusy(bool busy)
{
    if (busy == isBusy)
        return;
    isBusy = busy;
    emit busyChanged();
}

QString
SlotList::cell(const MachineSlots::Card &card, int role) const
{
    const bool pci = (shownBus == MachineSlots::Pci);
    switch (role) {
        case SlotRole:
            return pci ? QString::asprintf("%02X:%02X.%X", card.bus, card.device, card.function) : QString::number(card.slot);
        case PlaceRole:
            return (pci && card.slot) ? tr("slot %1").arg(card.slot) : QString();
        case NameRole:
            if (card.name.isEmpty() && (shownBus == MachineSlots::Eisa) && (card.slot == 0))
                return tr("System board");
            return card.name;
        case IdsRole:
            return pci ? QString::asprintf("%04X:%04X", card.vendorId, card.deviceId) : card.adapterId;
        case IrqRole:
            if (!pci || (card.pin == 0))
                return {};
            return (card.irq < 0) ? tr("Not routed") : QString::number(card.irq);
        case KindRole:
            return pci ? kindOf(card.baseClass, card.subClass) : QString();
        case SetupRole:
            return QString::fromLatin1(card.setup.toHex(' ').toUpper());
        case FileRole:
            if (card.adapterId.isEmpty())
                return {};
            if (shownBus == MachineSlots::Mca)
                return QStringLiteral("@%1.ADF").arg(card.adapterId);
            if (shownBus == MachineSlots::Eisa)
                return QStringLiteral("!%1.CFG").arg(card.adapterId);
            return {};
        default:
            return {};
    }
}

QString
SlotList::kindOf(quint8 baseClass, quint8 subClass)
{
    switch (baseClass) {
        case 0x00:
            /* From before class codes, where only a VGA one says what it is */
            return (subClass == 0x01) ? tr("Display") : tr("Other");
        case 0x01:
            return tr("Storage");
        case 0x02:
            return tr("Network");
        case 0x03:
            return tr("Display");
        case 0x04:
            return tr("Multimedia");
        case 0x05:
            return tr("Memory");
        case 0x06:
            return tr("Bridge");
        case 0x07:
            return tr("Communication");
        case 0x08:
            return tr("System");
        case 0x09:
            return tr("Input");
        case 0x0a:
            return tr("Docking station");
        case 0x0b:
            return tr("Processor");
        case 0x0c:
            return (subClass == 0x03) ? tr("USB") : tr("Serial bus");
        case 0x0d:
            return tr("Wireless");
        case 0x0e:
            return tr("Intelligent I/O");
        case 0x0f:
            return tr("Satellite");
        case 0x10:
            return tr("Encryption");
        case 0x11:
            return tr("Signal processing");
        default:
            return tr("Other");
    }
}

QString
SlotList::text() const
{
    const QList<int>   roles = rolesOf(shownBus);
    QList<QStringList> rows;
    QStringList        titles;
    for (const int role : roles)
        titles.append(titleOf(shownBus, role));
    rows.append(titles);
    for (const MachineSlots::Card &card : cards) {
        QStringList row;
        for (const int role : roles) {
            QString       text  = cell(card, role);
            const QString place = cell(card, PlaceRole);
            if ((role == SlotRole) && !place.isEmpty())
                text += QLatin1Char(' ') + place;
            row.append(text);
        }
        rows.append(row);
    }

    QList<int> widths(roles.size(), 0);
    for (const QStringList &row : rows)
        for (int column = 0; column < row.size(); column++)
            widths[column] = std::max(widths[column], int(row.at(column).size()));

    QStringList   lines;
    const QString machine = source ? source->machineName() : QString();
    lines.append(tr("%1, %2 slots").arg(machine, busName(shownBus)));
    for (const QStringList &row : rows) {
        QString line;
        for (int column = 0; column < row.size(); column++)
            line += row.at(column).leftJustified(widths.at(column) + 2);
        lines.append(line.trimmed());
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void
SlotList::copyText() const
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text());
}
