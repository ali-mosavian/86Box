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
#include "listfield_host.hpp"
#include "qstring_print.hpp"

#include <QJSValue>
#include <QSignalSpy>

#include <gtest/gtest.h>

TEST(ListCheck, ARowTakenAlongShowsHalfTickedAndAClickTicksIt)
{
    ListHost host;
    ASSERT_TRUE(host.open(QStringLiteral(R"({
        key: "devices",
        kind: "list",
        fixedRows: true,
        columns: [ { key: "on", kind: "check", width: 40 }, { key: "location", label: "Location", enabled: false, width: 200 } ],
        value: [ { on: true, location: "0000:01:00.0" }, { on: "partial", location: "0000:01:00.1" }, { on: false, location: "0000:02:00.0" } ]
    })")))
        << qPrintable(host.error);

    const QList<QQuickItem *> boxes = itemsOf(host.quick->contentItem(), "CheckBox");
    ASSERT_EQ(boxes.size(), 3);
    EXPECT_EQ(boxes.at(0)->property("checkState").toInt(), int(Qt::Checked));
    EXPECT_EQ(boxes.at(1)->property("checkState").toInt(), int(Qt::PartiallyChecked));
    EXPECT_EQ(boxes.at(2)->property("checkState").toInt(), int(Qt::Unchecked));

    QSignalSpy edited(host.list, SIGNAL(edited(QVariant)));
    QTest::mouseClick(host.quick, Qt::LeftButton, {}, boxes.at(1)->mapToScene(QPointF(boxes.at(1)->width() / 2, boxes.at(1)->height() / 2)).toPoint());
    ASSERT_EQ(edited.size(), 1);
    const QVariantList rows = edited.at(0).at(0).value<QJSValue>().toVariant().toList();
    ASSERT_EQ(rows.size(), 3);
    EXPECT_EQ(rows.at(1).toMap().value("on"), QVariant(true));
}
