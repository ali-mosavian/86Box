/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A window holding one list field of the Hardware page's forms,
 *          for the tests of its cells, and a way to find its controls.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef LISTFIELD_HOST_HPP
#define LISTFIELD_HOST_HPP

#include "qt_quick_engine.hpp"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

#include <memory>

struct ListHost {
    QQmlEngine               engine;
    std::unique_ptr<QObject> window;
    QQuickWindow            *quick = nullptr;
    QQuickItem              *list  = nullptr;
    QString                  error;

    /* Shows a list field of the field given as a JavaScript object */
    bool open(const QString &field)
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData(QStringLiteral(R"(
            import QtQuick
            import Beigebox.Ui
            Window {
                width: 700
                height: 240
                visible: true
                property alias list: list
                ListField {
                    id: list
                    width: 680
                    field: (%1)
                }
            }
        )")
                              .arg(field)
                              .toUtf8(),
                          QUrl());
        window.reset(component.create());
        error = component.errorString();
        quick = qobject_cast<QQuickWindow *>(window.get());
        if (!quick || !QTest::qWaitForWindowExposed(quick))
            return false;
        list = window->property("list").value<QQuickItem *>();
        return list != nullptr;
    }
};

/* The items under item whose type starts with the name given, in order */
inline QList<QQuickItem *>
itemsOf(QQuickItem *item, const char *type)
{
    QList<QQuickItem *> found;
    if (QString::fromLatin1(item->metaObject()->className()).startsWith(QLatin1String(type)))
        found << item;
    for (QQuickItem *child : item->childItems())
        found << itemsOf(child, type);
    return found;
}

#endif
