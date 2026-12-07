/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The system's Window and Help menus; see qt_quick_menuroles.hpp.
 *          The titles are kept here; the macOS side, which follows the menu
 *          bar and gives the system its menus, is in
 *          qt_quick_menuroles_macos.mm.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_menuroles.hpp"

MenuRoles::MenuRoles(QObject *parent)
    : QObject(parent)
{
    watch();
}

MenuRoles::~MenuRoles()
{
    unwatch();
}

void
MenuRoles::setWindowMenu(const QString &title)
{
    if (title == windowTitle)
        return;
    windowTitle = title;
    apply();
    emit changed();
}

void
MenuRoles::setHelpMenu(const QString &title)
{
    if (title == helpTitle)
        return;
    helpTitle = title;
    apply();
    emit changed();
}

#ifndef Q_OS_MACOS
void
MenuRoles::watch()
{
    /* Only macOS has the roles */
}

void
MenuRoles::unwatch()
{
}

void
MenuRoles::apply()
{
}
#endif
