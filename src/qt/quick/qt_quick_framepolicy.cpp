/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FramePolicy (qt_quick_framepolicy.hpp): which windows merge
 *          their top bar into the title bar, and what the desktop expects.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framepolicy.hpp"

#include <QProcess>
#include <QStringList>

#ifdef Q_OS_WINDOWS
#    include <windows.h>
#endif

namespace FramePolicy {

Choice
choice(int setting)
{
    switch (setting) {
        case int(Choice::System):
            return Choice::System;
        case int(Choice::Merged):
            return Choice::Merged;
        default:
            return Choice::Automatic;
    }
}

bool
merged(Choice choice, Host::System system, const Desktop &desktop, bool canMerge)
{
    if (!canMerge || (choice == Choice::System))
        return false;
    if (choice == Choice::Merged)
        return true;
    switch (system) {
        case Host::System::MacOS:
            return true;
        case Host::System::Windows:
            return !desktop.highContrast;
        default:
            /* Every desktop, whether its window manager draws frames or
               not, as browsers and editors there do */
            return true;
    }
}

bool
followsGnomeSettings(const QString &currentDesktops)
{
    /* GNOME, and the desktops built on its shell or its window manager's
       settings; the list may name several, such as ubuntu:GNOME */
    static const QStringList gnomes = { QStringLiteral("GNOME"), QStringLiteral("Unity"), QStringLiteral("Pantheon"),
                                        QStringLiteral("Budgie") };
    const QStringList        named  = currentDesktops.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &desktop : named) {
        if (gnomes.contains(desktop, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

Buttons
buttons(const QString &layout)
{
    static const QStringList known = { QStringLiteral("minimize"), QStringLiteral("maximize"), QStringLiteral("close") };
    const QStringList        sides = layout.split(QLatin1Char(':'));
    Buttons                  found;
    for (int side = 0; side < qMin(int(sides.size()), 2); side++) {
        QStringList &named = side == 0 ? found.left : found.right;
        for (const QString &name : sides[side].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (known.contains(name.trimmed()) && !found.left.contains(name.trimmed()) && !found.right.contains(name.trimmed()))
                named.append(name.trimmed());
        }
    }
    return found;
}

Hit
hit(const QPointF &at, qreal edge, const QRectF &maximize)
{
    if (at.y() < edge)
        return Hit::TopEdge;
    return maximize.contains(at) ? Hit::Maximize : Hit::Bar;
}

namespace {

#ifndef Q_OS_WINDOWS
    /* What GNOME's settings say of the window manager's title bars, where
       they can be read */
    void
    readGnomeSettings(Desktop &desktop)
    {
        QProcess settings;
        settings.start(QStringLiteral("gsettings"), { QStringLiteral("list-recursively"), QStringLiteral("org.gnome.desktop.wm.preferences") });
        if (!settings.waitForFinished(2000) || (settings.exitStatus() != QProcess::NormalExit) || (settings.exitCode() != 0))
            return;
        /* Lines such as: org.gnome.desktop.wm.preferences button-layout 'appmenu:close' */
        for (const QString &line : QString::fromUtf8(settings.readAllStandardOutput()).split(QLatin1Char('\n'))) {
            const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (parts.size() < 3)
                continue;
            QString value = parts.mid(2).join(QLatin1Char(' '));
            if (value.startsWith(QLatin1Char('\'')) && value.endsWith(QLatin1Char('\'')) && (value.size() >= 2))
                value = value.mid(1, value.size() - 2);
            if (parts[1] == QLatin1String("button-layout"))
                desktop.buttonLayout = value;
            else if (parts[1] == QLatin1String("action-double-click-titlebar"))
                desktop.doubleClickAction = value;
        }
    }
#endif

}

Desktop
thisDesktop()
{
    /* Read once: a desktop's answers hold for the app's life */
    static const Desktop desktop = [] {
        Desktop read;
#ifdef Q_OS_WINDOWS
        HIGHCONTRASTW contrast { sizeof(contrast) };
        read.highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
            && (contrast.dwFlags & HCF_HIGHCONTRASTON);
#else
        if (followsGnomeSettings(qEnvironmentVariable("XDG_CURRENT_DESKTOP")))
            readGnomeSettings(read);
#endif
        return read;
    }();
    return desktop;
}

}
