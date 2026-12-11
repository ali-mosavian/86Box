/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineShortcuts, the keys of the app's commands while a machine
 *          runs: which command a key press gives, and each command's keys
 *          as the machine window shows them. The emulator keeps the table,
 *          and the system adds its own keys, such as macOS's for full
 *          screen; the tests give their own.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_SHORTCUTS_HPP
#define QT_MACHINE_SHORTCUTS_HPP

#include "qt_host_system.hpp"

#include <QKeySequence>
#include <QList>
#include <QString>
#include <QVariantMap>

class QKeyEvent;
struct accelKey;

/* A command and its keys */
struct Accelerator {
    /* As the window knows the command, such as "pause" */
    QString name;
    /* In Qt's portable text, such as "Ctrl+Shift+P"; empty for none */
    QString keys;
};

class MachineShortcuts {
public:
    MachineShortcuts() = default;
    explicit MachineShortcuts(const QList<Accelerator> &table);

    void setTable(const QList<Accelerator> &table);

    /* The emulator's table as a machine's window takes it: the bindings
       that work in the Library only are left out */
    static QList<Accelerator> machineWindowTable(const accelKey *table, int count, Host::System system = Host::thisSystem);
    /* The keys a system gives every app for the window's commands, such as
       Control Command F for full screen on macOS; the machine's window takes
       them after the user's */
    static QList<Accelerator> systemTable(Host::System system);

    /* The command a key press gives, or empty */
    QString command(const QKeyEvent *event) const;
    /* Whether a key press gives this command */
    bool gives(const QKeyEvent *event, const QString &name) const;
    /* Every command's keys */
    QList<QKeySequence> keys() const;
    /* Each command's first keys as shown, such as { pause: "Ctrl Shift
       P" }; a command without keys is missing */
    QVariantMap shown() const;
    /* A command's keys as shown, or empty */
    QString shown(const QString &name) const;
    /* Each command's first keys in Qt's portable text, such as { pause:
       "Ctrl+Shift+P" }, for menus the system draws; a command without keys
       is missing */
    QVariantMap sequences() const;

    /* Keys as shown: the parts of the combination apart, not joined by
       plus signs, such as "Ctrl Shift P" */
    static QString text(const QKeySequence &keys);

private:
    struct Entry {
        QString      name;
        QKeySequence keys;
    };

    static bool matches(const QKeyEvent *event, const QKeySequence &keys);

    QList<Entry> entries;
};

#endif
