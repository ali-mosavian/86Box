/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Prints Qt's strings as text in GoogleTest failures, for the Qt
 *          UI's tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QSTRING_PRINT_HPP
#define QSTRING_PRINT_HPP

#include <QString>

#include <ostream>

QT_BEGIN_NAMESPACE
inline void
PrintTo(const QString &string, std::ostream *out)
{
    *out << '"' << string.toStdString() << '"';
}
QT_END_NAMESPACE

#endif
