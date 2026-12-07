/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MenuRoles, which of a menu bar's menus are the system's Window
 *          and Help menus, by their titles: on macOS the system lists the
 *          open windows, with Bring All to Front, in the one and puts its
 *          search in the other. AppKit adds no full-screen line to a View
 *          menu, which has the program's. MacMenuBar sets it whenever its
 *          menus are the ones in the menu bar; elsewhere it does nothing.
 *          The macOS side is in qt_quick_menuroles_macos.mm.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MENUROLES_HPP
#define QT_QUICK_MENUROLES_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class MenuRoles : public QObject {
    Q_OBJECT
    QML_ELEMENT

    /* The titles of the menus that are the Window and the Help menu */
    Q_PROPERTY(QString windowMenu READ windowMenu WRITE setWindowMenu NOTIFY changed)
    Q_PROPERTY(QString helpMenu READ helpMenu WRITE setHelpMenu NOTIFY changed)

public:
    explicit MenuRoles(QObject *parent = nullptr);
    ~MenuRoles() override;

    QString windowMenu() const { return windowTitle; }
    void    setWindowMenu(const QString &title);
    QString helpMenu() const { return helpTitle; }
    void    setHelpMenu(const QString &title);

    /* Gives the system the menus of these titles in the menu bar now, if
       they are there */
    void apply();

signals:
    void changed();

private:
    /* Follows the system's menu bar as windows come to the front */
    void watch();
    void unwatch();

    QString windowTitle;
    QString helpTitle;
    /* What the system's side keeps */
    void *native = nullptr;
};

#endif
