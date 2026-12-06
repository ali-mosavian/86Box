/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the Library window needs from the app: the machines,
 *          and what it can do with them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_library.hpp"

#include <QMetaEnum>

Library::Library(QObject *parent)
    : QObject(parent)
{
}

QHash<int, QByteArray>
Library::roleNames()
{
    /* Each role's QML name is its enum name, starting in lower case */
    static const QHash<int, QByteArray> names = [] {
        QHash<int, QByteArray> result;
        const QMetaEnum        roles = QMetaEnum::fromType<Role>();
        for (int i = 0; i < roles.keyCount(); i++) {
            QByteArray name = roles.key(i);
            name[0]         = char(QChar::toLower(uchar(name[0])));
            result.insert(roles.value(i), name);
        }
        return result;
    }();
    return names;
}
