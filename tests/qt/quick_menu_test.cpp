/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the shared Menu, offscreen: a menu taller than its
 *          window scrolls, and shows that it does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"

#include <QQmlProperty>

using namespace machineui;

namespace {

/* A window of that height with a menu of that many items, open at its top */
std::unique_ptr<QObject>
openMenu(QQmlEngine &engine, int height, int items)
{
    QByteArray menuItems;
    for (int i = 1; i <= items; ++i)
        menuItems += "        MenuItem { text: \"Item " + QByteArray::number(i) + "\" }\n";
    auto  object = create(engine, "Window {\n"
                                   "    property alias menu: menu\n"
                                   "    width: 400; height: "
                              + QByteArray::number(height) + "\n    Menu {\n        id: menu\n" + menuItems + "    }\n}\n");
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    EXPECT_NE(window, nullptr);
    window->show();
    QMetaObject::invokeMethod(object->property("menu").value<QObject *>(), "open");
    settle(window);
    return object;
}

/* The list the menu holds its items in */
QQuickItem *
listOf(QObject *window)
{
    return qvariant_cast<QQuickItem *>(window->property("menu").value<QObject *>()->property("contentItem"));
}

}

TEST(Menu, AMenuThatFitsDoesNotScroll)
{
    Complaints  collecting;
    QQmlEngine  engine;
    auto        object = openMenu(engine, 600, 4);
    QQuickItem *list   = listOf(object.get());
    ASSERT_NE(list, nullptr);
    EXPECT_FALSE(list->property("interactive").toBool());
    EXPECT_EQ(findItem(list, [](const QQuickItem *item) { return item->inherits("QQuickScrollIndicator"); }), nullptr);
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

TEST(Menu, AMenuTallerThanItsWindowScrollsAndShowsIt)
{
    Complaints  collecting;
    QQmlEngine  engine;
    auto        object = openMenu(engine, 240, 20);
    auto       *window = qobject_cast<QQuickWindow *>(object.get());
    QQuickItem *list   = listOf(object.get());
    ASSERT_NE(list, nullptr);

    EXPECT_TRUE(list->property("interactive").toBool());
    EXPECT_LE(object->property("menu").value<QObject *>()->property("height").toReal(), window->height());

    // A bar says there is more
    const QQuickItem *indicator = findItem(window->contentItem(), [](const QQuickItem *item) {
        return item->inherits("QQuickScrollIndicator") && item->opacity() > 0;
    });
    ASSERT_NE(indicator, nullptr);
    EXPECT_GT(indicator->height(), 0);

    // The next item peeks out at the bottom, cut through
    const qreal top    = list->property("contentY").toReal();
    const qreal bottom = top + list->height();
    bool        peeks  = false;
    for (QQuickItem *item : qvariant_cast<QQuickItem *>(list->property("contentItem"))->childItems())
        peeks |= item->isVisible() && (item->y() + 6 < bottom) && (item->y() + item->height() - 6 > bottom);
    EXPECT_TRUE(peeks);

    // The wheel brings the rest
    QWheelEvent wheel(list->mapToScene(QPointF(list->width() / 2, list->height() / 2)), window->mapToGlobal(QPointF()), {}, { 0, -360 }, Qt::NoButton, {},
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &wheel);
    EXPECT_TRUE(QTest::qWaitFor([list, top] { return list->property("contentY").toReal() > top; }, 2000));
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}
