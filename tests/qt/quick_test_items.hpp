/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Finds, reads and clicks the items of a Qt Quick window, for the
 *          tests of the Qt Quick UI's windows. Walks the visual tree, as a
 *          Repeater's items are no QObject children.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QUICK_TEST_ITEMS_HPP
#define QUICK_TEST_ITEMS_HPP

#include <QCoreApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

#include <functional>

namespace quicktest {

using Wanted = std::function<bool(const QQuickItem *)>;

/* Lets a window lay itself out and draw */
inline void
settle(QQuickWindow *window)
{
    QCoreApplication::processEvents();
    window->grabWindow();
}

/* The first visible item, in an item and the items in it, that is what a
   test looks for, or null */
inline QQuickItem *
findItem(QQuickItem *item, const Wanted &wanted)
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

/* Every visible item, in an item and the items in it, that a test looks for */
inline QList<QQuickItem *>
findItems(QQuickItem *item, const Wanted &wanted)
{
    QList<QQuickItem *> found;
    if (!item || !item->isVisible())
        return found;
    if (wanted(item))
        found << item;
    for (QQuickItem *child : item->childItems())
        found << findItems(child, wanted);
    return found;
}

/* An item of a class, or one made from it, whose property has a value */
inline Wanted
itemWith(const char *className, const char *property, const QVariant &value)
{
    return [=](const QQuickItem *item) { return item->inherits(className) && (item->property(property) == value); };
}

/* An item that has a property with a value, whatever its class */
inline Wanted
itemHaving(const char *property, const QVariant &value)
{
    return [=](const QQuickItem *item) { return item->property(property) == value; };
}

/* The texts of the visible items of a class with room to show them */
inline QStringList
textsOf(QQuickItem *item, const char *className)
{
    QStringList texts;
    for (const QQuickItem *found : findItems(item, [className](const QQuickItem *item) {
             return item->inherits(className) && (item->width() > 0) && (item->height() > 0);
         }))
        texts << found->property("text").toString();
    return texts;
}

/* The texts an item and the items in it show */
inline QStringList
shownTexts(QQuickItem *item)
{
    return textsOf(item, "QQuickText");
}

/* The texts a window shows, its popups' too */
inline QStringList
shownTexts(QQuickWindow *window)
{
    return shownTexts(window->contentItem());
}

/* The visible text item showing text, or null */
inline QQuickItem *
textItem(QQuickItem *item, const QString &text)
{
    return findItem(item, itemWith("QQuickText", "text", text));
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

/* Clicks the middle of the text, as on the button or link that shows it */
/* Picks a path in the picker of that object name, as the system's dialog
   would, once it was asked */
inline bool
pickPath(QQuickWindow *window, const char *picker, const QString &path)
{
    QObject *dialog = nullptr;
    const bool asked = QTest::qWaitFor([&] {
        /* The one asked, where several have the name */
        const auto loaders = window->findChildren<QObject *>(QLatin1String(picker));
        for (const bool waiting : { true, false })
            for (QObject *loader : loaders)
                if ((!waiting || loader->property("waiting").toBool()) && (dialog = loader->property("item").value<QObject *>()))
                    return true;
        return false;
    },
                    2000);
    return asked && QMetaObject::invokeMethod(dialog, "picked", Q_ARG(QUrl, QUrl::fromLocalFile(path)));
}

inline bool
clickText(QQuickWindow *window, const QString &text, QQuickItem *in = nullptr)
{
    return clickItem(window, textItem(in ? in : window->contentItem(), text));
}

/* What stands between a bar's last control and the system's buttons Beigebox
   draws, where the frame is merged: the room to Minimise, past the system's
   own 8 px, and whether the bar's divider stands in it. A room of -1 when
   the control, Minimise or the divider is not shown. */
struct SystemButtonsGap {
    qreal room           = -1;
    bool  dividerBetween = false;
};

inline SystemButtonsGap
gapBeforeSystemButtons(QQuickWindow *window, const QQuickItem *last)
{
    const QQuickItem *minimize = findItem(window->contentItem(), itemWith("QQuickAbstractButton", "modelData", QStringLiteral("minimize")));
    const QQuickItem *divider  = findItem(window->contentItem(), itemWith("QQuickItem", "objectName", QStringLiteral("systemDivider")));
    if (!last || !minimize || !divider)
        return {};
    const qreal lastEnd = last->mapToScene(QPointF(last->width(), 0)).x();
    const qreal line    = divider->mapToScene(QPointF(divider->width() / 2, 0)).x();
    const qreal buttons = minimize->mapToScene({}).x() - 8;
    return { buttons - lastEnd, (line > lastEnd) && (line < buttons) };
}

}

#endif
