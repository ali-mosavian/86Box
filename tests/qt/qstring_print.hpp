/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Prints Qt's strings and sizes as text in GoogleTest failures,
 *          for the Qt UI's tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QSTRING_PRINT_HPP
#define QSTRING_PRINT_HPP

#include <QSize>
#include <QString>

#include <ostream>

QT_BEGIN_NAMESPACE
inline void
PrintTo(const QString &string, std::ostream *out)
{
    *out << '"' << string.toStdString() << '"';
}

inline void
PrintTo(const QSize &size, std::ostream *out)
{
    *out << size.width() << 'x' << size.height();
}
QT_END_NAMESPACE

#endif
