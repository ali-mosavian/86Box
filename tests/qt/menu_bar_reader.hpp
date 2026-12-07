/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Reads a menu bar the system draws, such as a machine's or the
 *          Library's on macOS (MacMenuBar, LibraryMenuBar), as the tests
 *          see it: its menus are reached by their titles' paths, such as
 *          ["Devices", "A: Floppy"], and a line is shown as the system
 *          shows it: a submenu's title and ›, a separator as -, a line's
 *          text with [x] when ticked, (off) when greyed, and its keys. Qt
 *          draws the bar in no system's menu bar in the tests, so the
 *          menus are read as built.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef MENU_BAR_READER_HPP
#define MENU_BAR_READER_HPP

#include <QCoreApplication>
#include <QMultiMap>
#include <QQmlListReference>
#include <QQuickItem>
#include <QStringList>

namespace menubar {

/* The bar's menus, once they have caught up with what they show */
inline QList<QObject *>
menus(QObject *bar)
{
    QCoreApplication::processEvents();
    QList<QObject *>        found;
    const QQmlListReference list(bar, "menus");
    for (qsizetype i = 0; i < list.count(); i++)
        found << list.at(i);
    return found;
}

/* The lines of a menu, as Qt holds them */
inline QList<QQuickItem *>
items(QObject *menu)
{
    QList<QQuickItem *> found;
    for (int i = 0; menu && i < menu->property("count").toInt(); i++) {
        QQuickItem *item = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, i));
        found << item;
    }
    return found;
}

inline QObject *
subMenuOf(const QQuickItem *item)
{
    return item ? item->property("subMenu").value<QObject *>() : nullptr;
}

inline QObject *
actionOf(const QQuickItem *item)
{
    return item ? item->property("action").value<QObject *>() : nullptr;
}

inline QStringList
titles(QObject *bar)
{
    QStringList found;
    for (QObject *menu : menus(bar))
        found << menu->property("title").toString();
    return found;
}

/* The menu at the end of a path of titles; a submenu's title may go on,
   as with what is in a drive */
inline QObject *
menuOf(QObject *bar, const QStringList &path)
{
    QObject *menu = nullptr;
    for (QObject *top : menus(bar)) {
        if (!path.isEmpty() && (top->property("title").toString() == path.first()))
            menu = top;
    }
    for (qsizetype step = 1; menu && step < path.size(); step++) {
        QObject *found = nullptr;
        for (const QQuickItem *item : items(menu)) {
            QObject *sub = subMenuOf(item);
            if (sub && sub->property("title").toString().startsWith(path.at(step)))
                found = sub;
        }
        menu = found;
    }
    return menu;
}

/* A menu's lines as the system shows them */
inline QStringList
lines(QObject *bar, const QStringList &path)
{
    QStringList shown;
    for (const QQuickItem *item : items(menuOf(bar, path))) {
        const QObject *sub    = subMenuOf(item);
        const QObject *action = actionOf(item);
        if (sub) {
            shown << sub->property("title").toString() + QStringLiteral(" ›") + (sub->property("enabled").toBool() ? QString() : QStringLiteral(" (off)"));
        } else if (!action) {
            shown << QStringLiteral("-");
        } else {
            const QString keys = action->property("shortcut").toString();
            shown << action->property("text").toString() + (action->property("checked").toBool() ? QStringLiteral(" [x]") : QString())
                    + (action->property("enabled").toBool() ? QString() : QStringLiteral(" (off)"))
                    + (keys.isEmpty() ? QString() : QStringLiteral(" ") + keys);
        }
    }
    return shown;
}

/* The line of a menu with the text, or none */
inline QQuickItem *
lineOf(QObject *bar, const QStringList &path, const QString &text)
{
    for (QQuickItem *item : items(menuOf(bar, path))) {
        const QObject *action = actionOf(item);
        if (!subMenuOf(item) && action && (action->property("text").toString() == text))
            return item;
    }
    return nullptr;
}

/* Picks a line as the system does, if the menu has it */
inline bool
pick(QObject *bar, const QStringList &path, const QString &text)
{
    const QQuickItem *line = lineOf(bar, path, text);
    if (line)
        QMetaObject::invokeMethod(actionOf(line), "trigger");
    return line != nullptr;
}

/* The text of every line that has keys, by its keys, in a menu and its
   submenus or in the whole bar */
inline QMultiMap<QString, QString>
keyedLines(QObject *bar, QObject *menu = nullptr)
{
    QMultiMap<QString, QString> found;
    if (!menu) {
        for (QObject *top : menus(bar))
            found.unite(keyedLines(bar, top));
        return found;
    }
    for (const QQuickItem *item : items(menu)) {
        if (QObject *sub = subMenuOf(item))
            found.unite(keyedLines(bar, sub));
        else if (const QObject *action = actionOf(item); action && !action->property("shortcut").toString().isEmpty())
            found.insert(action->property("shortcut").toString(), action->property("text").toString());
    }
    return found;
}

/* Every line's text in a menu and its submenus, or in the whole bar */
inline QStringList
allLines(QObject *bar, QObject *menu = nullptr)
{
    QStringList found;
    if (!menu) {
        for (QObject *top : menus(bar))
            found << allLines(bar, top);
        return found;
    }
    for (const QQuickItem *item : items(menu)) {
        if (QObject *sub = subMenuOf(item))
            found << sub->property("title").toString() << allLines(bar, sub);
        else if (const QObject *action = actionOf(item))
            found << action->property("text").toString();
    }
    return found;
}

}

#endif
