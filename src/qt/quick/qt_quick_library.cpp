/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Library, what the Library window needs from the app: the
 *          machines and setups as models, and what it can do with them. QML
 *          knows only this; VMManagerLibrary implements it and the tests
 *          fake it.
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

namespace {

/* Each role's QML name is its enum name, starting in lower case */
template <typename Roles>
QHash<int, QByteArray>
namesOf()
{
    QHash<int, QByteArray> result;
    const QMetaEnum        roles = QMetaEnum::fromType<Roles>();
    for (int i = 0; i < roles.keyCount(); i++) {
        QByteArray name = roles.key(i);
        name[0]         = char(QChar::toLower(uchar(name[0])));
        result.insert(roles.value(i), name);
    }
    return result;
}

}

QHash<int, QByteArray>
Library::roleNames()
{
    static const QHash<int, QByteArray> names = namesOf<Role>();
    return names;
}

QHash<int, QByteArray>
Library::setupRoleNames()
{
    static const QHash<int, QByteArray> names = namesOf<SetupRoles::Role>();
    return names;
}
