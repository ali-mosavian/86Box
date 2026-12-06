/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The names of machine folders.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_vmmanager_folders.hpp"

#include <QCoreApplication>

QString
MachineFolders::notAllowed()
{
#ifdef Q_OS_WINDOWS
    return QStringLiteral("\\/:*?\"<>|");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("/:");
#else
    return QStringLiteral("/");
#endif
}

QString
MachineFolders::freeName(const QString &wanted, const std::function<bool(const QString &name)> &taken)
{
    QString base = wanted;
    for (const QChar character : notAllowed())
        base.replace(character, QLatin1Char('-'));
    /* No dots at the end either: Windows drops them, and "." and ".." are
       not new folders */
    base = base.simplified();
    while (base.endsWith(QLatin1Char('.')))
        base = base.chopped(1).trimmed();
    if (base.isEmpty())
        base = QCoreApplication::translate("MachineFolders", "Machine");

    QString name = base;
    for (int number = 2; taken(name); number++)
        name = QStringLiteral("%1 %2").arg(base).arg(number);
    return name;
}
