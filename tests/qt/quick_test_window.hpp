/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A base for tests of a Beigebox.Ui window drawn offscreen: it
 *          opens the window from QML with its initial properties, in the
 *          light scheme, and keeps what the QML engine and Qt complained
 *          about meanwhile. The test defines color_scheme, as the emulator
 *          does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QUICK_TEST_WINDOW_HPP
#define QUICK_TEST_WINDOW_HPP

#include <gtest/gtest.h>

#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "quick_test_items.hpp"

#include <QQmlComponent>
#include <QQmlEngine>

#include <memory>

extern "C" int color_scheme;

namespace quicktest {

class QuickWindowTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints().clear();
        previous     = qInstallMessageHandler(collect);
        color_scheme = ColorSchemeSetting::Light;
        bbquick::setupEngine(&engine);
    }

    void TearDown() override
    {
        window.reset();
        qInstallMessageHandler(previous);
        color_scheme = ColorSchemeSetting::System;
    }

    /* Opens a window made from QML that imports QtQuick and Beigebox.Ui,
       laid out and drawn; null when it can't be made */
    QQuickWindow *open(const QByteArray &qml, const QVariantMap &properties = {})
    {
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\n" + qml, QUrl(QStringLiteral("qrc:/test.qml")));
        if (component.isError()) {
            ADD_FAILURE() << qPrintable(component.errorString());
            return nullptr;
        }
        window.reset(component.createWithInitialProperties(properties));
        EXPECT_NE(window, nullptr) << qPrintable(component.errorString());
        auto *quick = qobject_cast<QQuickWindow *>(window.get());
        if (quick) {
            quick->requestActivate();
            settle(quick);
        }
        return quick;
    }

    /* What the QML engine and Qt complained about since the test began */
    static QStringList &complaints()
    {
        static QStringList said;
        return said;
    }

    QQmlEngine               engine;
    std::unique_ptr<QObject> window;

private:
    static void collect(QtMsgType type, const QMessageLogContext &, const QString &message)
    {
        /* The offscreen platform can't fix a window's size, as some ask */
        if ((type != QtDebugMsg) && (type != QtInfoMsg) && !message.contains(QStringLiteral("propagateSizeHints")))
            complaints() << message;
    }

    QtMessageHandler previous = nullptr;
};

}

#endif
