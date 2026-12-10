/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Shortcuts, the keys of the app's commands as one model over a
 *          table of key bindings: what each is, changing one with the
 *          keys pressed, and the clashes that makes. The app fills the
 *          table over the emulator's bindings; the tests over memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_shortcuts.hpp"
#include "qt_quick_keyname.hpp"

#include <QCoreApplication>
#include <QKeySequence>

namespace {

QString
translated(const char *text)
{
    return (text && *text) ? QCoreApplication::translate("Shortcuts", text) : QString();
}

/* A sequence as one spelling, so two spellings of the same keys compare
   equal */
QString
normalized(const QString &sequence)
{
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::PortableText);
}

/* What the system keeps for itself: switching and closing windows, and the
   keys the operating system answers before any program sees them */
const char *const systemKeys[] = {
    "Alt+Tab",
    "Alt+Shift+Tab",
    "Alt+F4",
    "Ctrl+Alt+Del",
    "Meta+L",
    "Meta+Tab",
};

}

Shortcuts::Shortcuts(const QList<GroupTitle> &groups, const QList<KeyBinding> &table, QObject *parent)
    : QAbstractListModel(parent)
    , groupList(groups)
    , table(table)
{
    for (const KeyBinding &binding : table)
        current.append(binding.read ? normalized(binding.read()) : QString());
}

int
Shortcuts::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(table.size());
}

QVariant
Shortcuts::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};

    const KeyBinding &binding = table.at(index.row());
    switch (role) {
        case Name:
            return binding.name;
        case Label:
            return translated(binding.label);
        case Group:
            return binding.group;
        case Sequence:
            return current.at(index.row());
        case Keys:
            return keysOf(current.at(index.row()));
        case IsDefault:
            return current.at(index.row()) == normalized(binding.defaultSequence);
        case Featured:
            return binding.featured;
        default:
            return {};
    }
}

QHash<int, QByteArray>
Shortcuts::roleNames() const
{
    return {
        { Name,      "name"      },
        { Label,     "label"     },
        { Group,     "group"     },
        { Sequence,  "sequence"  },
        { Keys,      "keys"      },
        { IsDefault, "isDefault" },
        { Featured,  "featured"  },
    };
}

QVariantList
Shortcuts::groups() const
{
    QVariantList list;
    for (const GroupTitle &group : groupList)
        list.append(QVariantMap {
            { QStringLiteral("id"),    group.id                                      },
            { QStringLiteral("title"), translated(group.title)                       },
            { QStringLiteral("note"),  group.note ? translated(group.note) : QString() }
        });
    return list;
}

QString
Shortcuts::sequenceOf(int key, int modifiers)
{
    switch (key) {
        case Qt::Key_unknown:
        case Qt::Key_Control:
        case Qt::Key_Shift:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_Meta:
        case Qt::Key_Super_L:
        case Qt::Key_Super_R:
        case Qt::Key_Hyper_L:
        case Qt::Key_Hyper_R:
        case Qt::Key_CapsLock:
        case Qt::Key_NumLock:
        case Qt::Key_ScrollLock:
            return {};
        case Qt::Key_Backtab:
            /* Shift+Tab arrives as its own key */
            key = Qt::Key_Tab;
            modifiers |= Qt::ShiftModifier;
            break;
        default:
            break;
    }

    const auto held = Qt::KeyboardModifiers(modifiers) & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    return QKeySequence(QKeyCombination(held, Qt::Key(key))).toString(QKeySequence::PortableText);
}

QString
Shortcuts::keysOf(const QString &sequence)
{
    const QKeySequence keys = QKeySequence::fromString(sequence, QKeySequence::PortableText);
    if (keys.isEmpty())
        return {};

    QStringList           parts;
    const QKeyCombination first     = keys[0];
    const auto            modifiers = first.keyboardModifiers();
    if (modifiers & Qt::ControlModifier)
        parts << QStringLiteral("Ctrl");
    if (modifiers & Qt::AltModifier)
        parts << QStringLiteral("Alt");
    if (modifiers & Qt::ShiftModifier)
        parts << QStringLiteral("Shift");
    if (modifiers & Qt::MetaModifier)
        parts << QStringLiteral("Meta");
    parts << keyName(first.key());
    return parts.join(QLatin1Char(' '));
}

bool
Shortcuts::reserved(const QString &sequence)
{
    const QString keys = normalized(sequence);
    for (const char *system : systemKeys)
        if (keys == normalized(QLatin1String(system)))
            return true;
    return false;
}

int
Shortcuts::row(const QString &name) const
{
    for (int i = 0; i < table.size(); i++)
        if (table.at(i).name == name)
            return i;
    return -1;
}

QString
Shortcuts::clashWith(const QString &name, const QString &sequence) const
{
    const QString keys = normalized(sequence);
    if (keys.isEmpty())
        return {};
    for (int i = 0; i < table.size(); i++)
        if ((table.at(i).name != name) && (current.at(i) == keys))
            return translated(table.at(i).label);
    return {};
}

bool
Shortcuts::write(int at, const QString &sequence)
{
    const QString keys = normalized(sequence);
    if (current.at(at) == keys)
        return false;

    if (table.at(at).write)
        table.at(at).write(keys);
    current[at] = keys;
    emit dataChanged(index(at), index(at), { Sequence, Keys, IsDefault });
    return true;
}

bool
Shortcuts::set(const QString &name, const QString &sequence)
{
    const int at = row(name);
    if ((at < 0) || reserved(sequence))
        return false;

    const QString keys    = normalized(sequence);
    bool          written = false;
    if (!keys.isEmpty())
        for (int i = 0; i < table.size(); i++)
            if ((i != at) && (current.at(i) == keys))
                written |= write(i, QString());
    written |= write(at, keys);
    if (written)
        emit changed();
    return true;
}

void
Shortcuts::clear(const QString &name)
{
    const int at = row(name);
    if ((at >= 0) && write(at, QString()))
        emit changed();
}

void
Shortcuts::reset(const QString &name)
{
    const int at = row(name);
    if (at >= 0)
        set(name, table.at(at).defaultSequence);
}

void
Shortcuts::resetAll()
{
    /* Another process may have changed some */
    reload();
    bool written = false;
    for (int i = 0; i < table.size(); i++)
        written |= write(i, table.at(i).defaultSequence);
    if (written)
        emit changed();
}

void
Shortcuts::reload()
{
    for (int i = 0; i < table.size(); i++) {
        const QString keys = table.at(i).read ? normalized(table.at(i).read()) : QString();
        if (keys == current.at(i))
            continue;
        current[i] = keys;
        emit dataChanged(index(i), index(i), { Sequence, Keys, IsDefault });
    }
}

void
Shortcuts::retranslate()
{
    if (!table.isEmpty())
        emit dataChanged(index(0), index(int(table.size()) - 1), { Label });
    emit groupsChanged();
}
