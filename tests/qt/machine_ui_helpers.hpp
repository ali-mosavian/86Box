/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the tests of the running machine's window share: making
 *          QML objects, finding what a window shows and clicking it, the
 *          sizes a window takes, and collecting what QML complained about.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef MACHINE_UI_HELPERS_HPP
#define MACHINE_UI_HELPERS_HPP

#include <gtest/gtest.h>

#include "qt_quick_engine.hpp"

#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QResizeEvent>
#include <QStringList>
#include <QTest>

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>

namespace machineui {

/* What QML and Qt complained about while a test ran */
inline QStringList &
complaints()
{
    static QStringList list;
    return list;
}

/* What the offscreen platform says it can't do, such as keep a window's
   size limits or raise it: the platform's, not the UI's */
inline bool
platformLimit(const QString &message)
{
    static const QLatin1String limits[] = { QLatin1String("propagateSizeHints"), QLatin1String("This plugin does not support") };
    return std::any_of(std::begin(limits), std::end(limits), [&message](QLatin1String limit) { return message.contains(limit); });
}

inline void
collect(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (type != QtDebugMsg && type != QtInfoMsg && !platformLimit(message))
        complaints() << message;
}

/* Collects complaints while it lives */
class Complaints {
public:
    Complaints()
    {
        complaints().clear();
        previous = qInstallMessageHandler(collect);
    }
    ~Complaints() { qInstallMessageHandler(previous); }

private:
    QtMessageHandler previous;
};

/* An object from QML that imports the module, with values for its
   properties */
inline std::unique_ptr<QObject>
create(QQmlEngine &engine, const QByteArray &qml, const QVariantMap &properties = {})
{
    bbquick::setupEngine(&engine);
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nimport Beigebox.Ui\n" + qml, QUrl(QStringLiteral("qrc:/test.qml")));
    std::unique_ptr<QObject> object(component.createWithInitialProperties(properties));
    EXPECT_NE(object, nullptr) << qPrintable(component.errorString());
    return object;
}

/* Whether the popups over a window are done fading in or out */
inline bool
popupsSettled(QQuickWindow *window)
{
    for (QQuickItem *item : window->contentItem()->childItems()) {
        if (!item->inherits("QQuickOverlay"))
            continue;
        for (QQuickItem *popup : item->childItems())
            if (popup->inherits("QQuickPopupItem") && popup->isVisible() && popup->opacity() < 1)
                return false;
    }
    return true;
}

/* The sizes a window takes, in order */
class WindowSizes : public QObject {
public:
    explicit WindowSizes(QWindow *window) { window->installEventFilter(this); }

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            seen.append(static_cast<QResizeEvent *>(event)->size());
        return false;
    }

    QList<QSize> seen;
};

/* Lets a window lay itself out and draw, and its popups fade in or out */
inline void
settle(QQuickWindow *window)
{
    QCoreApplication::processEvents();
    window->grabWindow();
    /* Popups still fading after the wait show as they are */
    static_cast<void>(QTest::qWaitFor([window] { return popupsSettled(window); }, 2000));
    QCoreApplication::processEvents();
}

/* The visible texts of an item and the items in it */
inline QStringList
shownTexts(QQuickItem *item)
{
    QStringList texts;
    if (!item || !item->isVisible() || item->opacity() == 0)
        return texts;
    if (item->inherits("QQuickText"))
        texts << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        texts << shownTexts(child);
    return texts;
}

/* The texts a window and the popups over it show */
inline QStringList
shownTexts(QQuickWindow *window)
{
    return shownTexts(window->contentItem());
}

/* Whether the text goes from the window and its popups, given a moment */
inline bool
gone(QQuickWindow *window, const QString &text)
{
    return QTest::qWaitFor(
        [&] {
            settle(window);
            return !shownTexts(window).contains(text);
        },
        2000);
}

/* The first visible item a test looks for, or null */
inline QQuickItem *
findItem(QQuickItem *item, const std::function<bool(const QQuickItem *)> &wanted)
{
    if (!item || !item->isVisible())
        return nullptr;
    if (wanted(item))
        return item;
    for (QQuickItem *child : item->childItems())
        if (QQuickItem *found = findItem(child, wanted))
            return found;
    return nullptr;
}

/* An item of a class, or one made from it, whose property has a value */
inline std::function<bool(const QQuickItem *)>
itemWith(const char *className, const char *property, const QVariant &value)
{
    return [=](const QQuickItem *item) { return item->inherits(className) && item->property(property) == value; };
}

/* Clicks the middle of an item, if there is one */
inline bool
clickItem(QQuickWindow *window, const QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
{
    if (!item)
        return false;
    QTest::mouseClick(window, button, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    return true;
}

/* Rests the pointer on an item, as a user does to read its tip */
inline bool
hover(QQuickWindow *window, const QQuickItem *item)
{
    if (!item)
        return false;
    QTest::mouseMove(window, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    return true;
}

/* Clicks the visible text, as on the button that shows it */
inline bool
clickText(QQuickWindow *window, const QString &text)
{
    return clickItem(window, findItem(window->contentItem(), itemWith("QQuickText", "text", text)));
}

/* Scrolls whatever scrolls around an item until the whole of it shows, as
   the wheel would; the item, or null */
inline QQuickItem *
scrolledTo(QQuickItem *item)
{
    for (QQuickItem *view = item ? item->parentItem() : nullptr; view; view = view->parentItem()) {
        if (!view->inherits("QQuickFlickable"))
            continue;
        const QRectF place = item->mapRectToItem(view, item->boundingRect());
        const qreal  under = std::max<qreal>(place.bottom() - view->height(), 0);
        const qreal  over  = std::min<qreal>(place.top(), 0);
        view->setProperty("contentY", view->property("contentY").toReal() + under + over);
    }
    return item;
}

/* Clicks the item of an open menu that shows the text, scrolling the menu
   to it first. The menu is drawn first, as a user sees it before picking:
   a menu built in code lays its items out for the size it opens at then. */
inline bool
clickMenuItem(QQuickWindow *window, const QString &text)
{
    settle(window);
    return clickItem(window, scrolledTo(findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", text))));
}

/* Clicks the icon, as on the button that shows it */
inline bool
clickIcon(QQuickWindow *window, const QString &name)
{
    return clickItem(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", name)));
}

}

#endif
