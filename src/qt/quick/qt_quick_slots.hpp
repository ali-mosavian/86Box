/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The slot list's C++ side. MachineSlots is the interface to a
 *          machine's PCI, MCA and EISA slots, which a machine's process
 *          implements over the emulator and the tests over cards of their
 *          own. SlotList is the model SlotListWindow shows: a row per card
 *          on one bus, in words, read again while the window is open.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SLOTS_HPP
#define QT_QUICK_SLOTS_HPP

#include <QAbstractListModel>
#include <QByteArray>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

/* A machine's expansion buses and what sits in their slots */
class MachineSlots : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A machine's process gives the slot list its slots")

    Q_PROPERTY(QString machineName READ machineName CONSTANT)

public:
    enum Bus {
        Pci,
        Mca,
        Eisa,
    };
    Q_ENUM(Bus)

    /* How a PCI slot wires one of its interrupt pins: to one of the
       chipset's PIRQ lines, straight to an IRQ, inside the chipset, or not
       at all */
    struct Route {
        enum Kind {
            Unwired,
            Pirq,
            Direct,
            Internal,
        };
        Kind kind = Unwired;
        /* Pirq: the line, 1 for PIRQA# */
        int pirq = 0;
        /* Pirq and Direct: the IRQ it reaches now, -1 for none */
        int irq = -1;

        bool operator==(const Route &other) const { return (kind == other.kind) && (pirq == other.pirq) && (irq == other.irq); }
    };

    /* A card as the machine sees it; a PCI card has one per function */
    struct Card {
        /* Its device's name, empty when no device claims it */
        QString name;
        /* The add-in slot it sits in, as the board numbers them; 0 for a
           PCI device on the board, and for EISA the system board */
        int slot = 0;

        /* PCI: where configuration cycles reach it, its IDs and class
           code, its interrupt pin (1 to 4 for INTA# to INTD#, 0 for none)
           and the IRQ that pin reaches now, -1 for none */
        int     bus       = 0;
        int     device    = 0;
        int     function  = 0;
        quint16 vendorId  = 0xffff;
        quint16 deviceId  = 0xffff;
        quint8  baseClass = 0xff;
        quint8  subClass  = 0xff;
        int     pin       = 0;
        int     irq       = -1;
        /* PCI: how its slot wires INTA# to INTD#, in order */
        QList<Route> routes;

        /* MCA and EISA: the adapter ID, as its setup file is named; MCA's
           setup bytes, POS registers 2 to 5 */
        QString    adapterId;
        QByteArray setup;

        bool operator==(const Card &other) const;
        bool operator!=(const Card &other) const { return !(*this == other); }
    };

    using QObject::QObject;

    virtual QString machineName() const = 0;
    /* Whether the machine has the bus */
    virtual bool has(Bus bus) const = 0;
    /* Reads what sits in the bus's slots into cards, or returns false with
       nothing read when the machine can't be read now, as while it resets */
    virtual bool read(Bus bus, QList<Card> &cards) = 0;
};

/* The cards on one of a machine's buses, a row each, with each column's
   text. It reads them again once a second while live, and changes only
   when what it read did. */
class SlotList : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(MachineSlots *machine READ machine WRITE setMachine NOTIFY machineChanged)
    /* The bus shown: the first one the machine has, until another is set */
    Q_PROPERTY(int bus READ bus WRITE setBus NOTIFY busChanged)
    /* The bus's columns, in order: each { role, title } */
    Q_PROPERTY(QVariantList columns READ columns NOTIFY busChanged)
    Q_PROPERTY(bool live READ live WRITE setLive NOTIFY liveChanged)
    /* Whether the last read found the machine busy, so the rows are older */
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    /* Whether any read has worked yet */
    Q_PROPERTY(bool loaded READ loaded NOTIFY busyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        /* Where it is: 00:0B.0 on PCI, the slot's number on MCA and EISA */
        SlotRole = Qt::UserRole + 1,
        /* The add-in slot of a PCI card, such as "slot 2"; empty for one
           on the board */
        PlaceRole,
        NameRole,
        /* PCI's vendor and device, such as 10EC:8139; MCA's and EISA's
           adapter ID */
        IdsRole,
        IrqRole,
        KindRole,
        SetupRole,
        /* The setup file the machine's setup program asks for */
        FileRole,
        /* PCI: how the slot wires each interrupt pin, a text a pin, on the
           first row of its card; none on the others */
        RoutingRole,
    };

    explicit SlotList(QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    MachineSlots *machine() const { return source.data(); }
    void          setMachine(MachineSlots *machine);
    int           bus() const { return shownBus; }
    void          setBus(int bus);
    QVariantList  columns() const;
    bool          live() const { return isLive; }
    void          setLive(bool live);
    bool          busy() const { return isBusy; }
    bool          loaded() const { return hasRead; }
    int           count() const { return int(cards.size()); }

    /* Whether the machine has the bus */
    Q_INVOKABLE bool has(int bus) const;
    /* Reads the cards again */
    Q_INVOKABLE void refresh();
    /* The rows as plain text in aligned columns, with their titles */
    Q_INVOKABLE QString text() const;
    Q_INVOKABLE void    copyText() const;

    /* A PCI base and sub class in a word, such as Network */
    static QString kindOf(quint8 baseClass, quint8 subClass);
    /* How a PCI slot wires its pins, a text a pin such as "INTA → PIRQ B →
       IRQ 11", the pins it does not wire left out */
    static QStringList routingOf(const QList<MachineSlots::Route> &routes);

signals:
    void machineChanged();
    void busChanged();
    void liveChanged();
    void busyChanged();
    void countChanged();

private:
    /* A cell's text, of the card in a row */
    QString cell(int row, int role) const;
    /* The pins' wiring a row shows: its card's, on the card's first row */
    QStringList routing(int row) const;
    void    setBusy(bool busy);

    QPointer<MachineSlots>    source;
    QList<MachineSlots::Card> cards;
    QTimer                    timer;
    int                       shownBus = MachineSlots::Pci;
    bool                      isLive   = false;
    bool                      isBusy   = false;
    bool                      hasRead  = false;
};

#endif
