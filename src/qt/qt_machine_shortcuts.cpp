/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineShortcuts: which command a key press gives, and how each
 *          command's keys are shown. Besides the user's keys, a machine's
 *          window takes the system's own for its commands, such as macOS's
 *          for full screen.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_shortcuts.hpp"
#include "qt_quick_keyname.hpp"

#include <QKeyEvent>

extern "C" {
#include <86box/86box.h>
}

MachineShortcuts::MachineShortcuts(const QList<Accelerator> &table)
{
    setTable(table);
}

void
MachineShortcuts::setTable(const QList<Accelerator> &table)
{
    entries.clear();
    for (const Accelerator &accelerator : table)
        entries.append({ accelerator.name, QKeySequence(accelerator.keys, QKeySequence::PortableText) });
}

QList<Accelerator>
MachineShortcuts::machineWindowTable(const accelKey *table, int count, Host::System system)
{
    /* The Library's keys, such as the command palette's, go to the program
       in the machine */
    QList<Accelerator> taken;
    for (int at = 0; at < count; at++) {
        if (table[at].where != ACCEL_LIBRARY)
            taken.append({ QString::fromUtf8(table[at].name), QString::fromUtf8(table[at].seq) });
    }
    /* After the user's, which come first where they share keys */
    taken.append(systemTable(system));
    return taken;
}

QList<Accelerator>
MachineShortcuts::systemTable(Host::System system)
{
    /* Control Command F, as Qt names it on macOS: Ctrl is the Command key
       there and Meta the Control key */
    if (system == Host::System::MacOS)
        return {
            { QStringLiteral("fullscreen"), QStringLiteral("Meta+Ctrl+F") }
        };
    return {};
}

bool
MachineShortcuts::matches(const QKeyEvent *event, const QKeySequence &keys)
{
    /* A key event may carry no key, such as the second character of a
       doubled dead key, and would otherwise match every empty sequence */
    if (keys.isEmpty() || (event->key() == 0) || (event->key() == Qt::Key_unknown))
        return false;

    /* The keypad's keys match whether or not the table names the keypad */
    const auto key = Qt::Key(event->key());
    return (QKeySequence(QKeyCombination(event->modifiers() & ~Qt::KeypadModifier, key)) == keys)
        || (QKeySequence(QKeyCombination(event->modifiers(), key)) == keys);
}

QString
MachineShortcuts::command(const QKeyEvent *event) const
{
    for (const Entry &entry : entries) {
        if (matches(event, entry.keys))
            return entry.name;
    }
    return {};
}

bool
MachineShortcuts::gives(const QKeyEvent *event, const QString &name) const
{
    for (const Entry &entry : entries) {
        if (entry.name == name)
            return matches(event, entry.keys);
    }
    return false;
}

QList<QKeySequence>
MachineShortcuts::keys() const
{
    QList<QKeySequence> all;
    for (const Entry &entry : entries)
        all.append(entry.keys);
    return all;
}

QVariantMap
MachineShortcuts::shown() const
{
    /* A command's first keys, the user's before the system's */
    QVariantMap keys;
    for (const Entry &entry : entries) {
        if (!entry.keys.isEmpty() && !keys.contains(entry.name))
            keys.insert(entry.name, text(entry.keys));
    }
    return keys;
}

QVariantMap
MachineShortcuts::sequences() const
{
    QVariantMap keys;
    for (const Entry &entry : entries) {
        if (!entry.keys.isEmpty() && !keys.contains(entry.name))
            keys.insert(entry.name, entry.keys.toString(QKeySequence::PortableText));
    }
    return keys;
}

QString
MachineShortcuts::shown(const QString &name) const
{
    for (const Entry &entry : entries) {
        if (entry.name == name)
            return text(entry.keys);
    }
    return {};
}

QString
MachineShortcuts::text(const QKeySequence &keys)
{
    if (keys.isEmpty())
        return {};

    /* The key's own name goes last, whatever it is, a plus sign too; the
       modifiers before it, as the system writes them, lose the signs that
       join them */
    const QKeyCombination combination = keys[0];
    const QString         key         = QKeySequence(QKeyCombination(combination.key())).toString(QKeySequence::NativeText);
    const QString         all         = QKeySequence(combination).toString(QKeySequence::NativeText);
    QStringList           parts       = all.left(all.size() - key.size()).split(QLatin1Char('+'), Qt::SkipEmptyParts);
    parts.append(keyName(combination.key()));
    return parts.join(QLatin1Char(' '));
}
