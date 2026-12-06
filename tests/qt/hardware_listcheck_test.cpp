/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of a list field's tick cells: a row taken along with
 *          another, as a device of an IOMMU group passed through, shows
 *          half ticked, and a click ticks it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qstring_print.hpp"
#include "qt_quick_engine.hpp"

#include <QGuiApplication>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <gtest/gtest.h>

#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c */
extern "C" {
int color_scheme = 0;
}

namespace {

QList<QQuickItem *>
checkBoxes(QQuickItem *item)
{
    QList<QQuickItem *> found;
    if (QString::fromLatin1(item->metaObject()->className()).startsWith(QLatin1String("CheckBox")))
        found << item;
    for (QQuickItem *child : item->childItems())
        found << checkBoxes(child);
    return found;
}

}

TEST(ListCheck, ARowTakenAlongShowsHalfTickedAndAClickTicksIt)
{
    QQmlEngine engine;
    bbquick::setupEngine(&engine);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Beigebox.Ui
        Window {
            width: 400
            height: 200
            visible: true
            property alias list: list
            ListField {
                id: list
                width: 380
                field: ({
                    key: "devices",
                    kind: "list",
                    fixedRows: true,
                    columns: [ { key: "on", kind: "check", width: 40 }, { key: "location", label: "Location", enabled: false, width: 200 } ],
                    value: [ { on: true, location: "0000:01:00.0" }, { on: "partial", location: "0000:01:00.1" }, { on: false, location: "0000:02:00.0" } ]
                })
            }
        }
    )",
                      QUrl());
    std::unique_ptr<QObject> window(component.create());
    ASSERT_NE(window, nullptr) << qPrintable(component.errorString());
    auto *quick = qobject_cast<QQuickWindow *>(window.get());
    ASSERT_NE(quick, nullptr);
    ASSERT_TRUE(QTest::qWaitForWindowExposed(quick));

    const QList<QQuickItem *> boxes = checkBoxes(quick->contentItem());
    ASSERT_EQ(boxes.size(), 3);
    EXPECT_EQ(boxes.at(0)->property("checkState").toInt(), int(Qt::Checked));
    EXPECT_EQ(boxes.at(1)->property("checkState").toInt(), int(Qt::PartiallyChecked));
    EXPECT_EQ(boxes.at(2)->property("checkState").toInt(), int(Qt::Unchecked));

    auto      *list = window->property("list").value<QQuickItem *>();
    QSignalSpy edited(list, SIGNAL(edited(QVariant)));
    QTest::mouseClick(quick, Qt::LeftButton, {}, boxes.at(1)->mapToScene(QPointF(boxes.at(1)->width() / 2, boxes.at(1)->height() / 2)).toPoint());
    ASSERT_EQ(edited.size(), 1);
    const QVariantList rows = edited.at(0).at(0).value<QJSValue>().toVariant().toList();
    ASSERT_EQ(rows.size(), 3);
    EXPECT_EQ(rows.at(1).toMap().value("on"), QVariant(true));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
