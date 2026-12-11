/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowFrame, a window's frame as its top bar sees it, for
 *          TitleBar: whether the bar is the window's title bar (merged),
 *          and then the bar's height where the system sets it, the room
 *          the system's own buttons take, the window buttons Beigebox
 *          draws where the system draws none, and the system's ways with a
 *          title bar: dragging moves the window, a double-click does what
 *          the system says, a right-click opens its window menu.
 *
 *          Each window has one NativeFrame, made as its first bar asks:
 *          FramePolicy says whether it merges, by the Window frame setting
 *          then, so a change applies to windows opened afterwards. How a
 *          system merges is its own: qt_quick_windowframe_macos.mm on
 *          macOS, qt_quick_windowframe_windows.cpp on Windows, and
 *          elsewhere a frameless window with Beigebox's buttons
 *          (qt_quick_windowframe_frameless.cpp).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_WINDOWFRAME_HPP
#define QT_QUICK_WINDOWFRAME_HPP

#include "qt_quick_framepolicy.hpp"

#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QRectF>
#include <QStringList>
#include <QQmlParserStatus>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <functional>

/* A window's frame: the system's own, unless a system's piece merges it */
class NativeFrame : public QObject {
    Q_OBJECT

public:
    explicit NativeFrame(QWindow *window);

    /* The window's frame, made as the first of its bars asks: tall for a
       bar such as the Library's, else compact as a machine's */
    static NativeFrame *of(QWindow *window, bool tall);

    /* Reads the Window frame setting; the app gives it, and without it
       frames are Automatic */
    static void readSettingWith(std::function<int()> read);
    /* The system and desktop frames are made for: this one's, unless the
       tests give another; none restores this one's */
    static void pretend(const Host::System *system, const FramePolicy::Desktop *desktop);

    virtual bool merged() const { return false; }
    /* The bar's height where the system sets it, such as a macOS
       toolbar's; 0 where the bar keeps its own */
    virtual qreal barHeight() const { return 0; }
    /* The room the system's own buttons take at the bar's ends */
    virtual qreal leftInset() const { return 0; }
    virtual qreal rightInset() const { return 0; }
    /* The window buttons Beigebox draws at the bar's ends, by name:
       minimize, maximize, close; and how they look */
    virtual QStringList leftButtons() const { return {}; }
    virtual QStringList rightButtons() const { return {}; }
    virtual QString     buttonStyle() const { return {}; }
    /* Where a button Beigebox draws sits in the window, for a system that
       treats it as its own: Windows opens its snap layouts over the
       maximise button */
    virtual void place(const QString &button, const QRectF &inWindow)
    {
        Q_UNUSED(button)
        Q_UNUSED(inWindow)
    }
    /* The drawn button that the pointer is over, or holds down, where the
       system follows the pointer on it in place of the app */
    virtual QString hoveredButton() const { return {}; }
    virtual QString pressedButton() const { return {}; }

    /* What the title bar does, while the mouse holds the bar */
    virtual bool startMove();
    virtual void doubleClicked() { }
    virtual void openSystemMenu(const QPoint &global) { Q_UNUSED(global) }

    /* A window's largest size until it is given one: Qt's QWINDOWSIZE_MAX,
       which only its platform headers name */
    static constexpr int unlimited = (1 << 24) - 1;
    /* Whether a window can be maximised: as Qt has it for the system's
       frame, one without a largest size of its own */
    static bool canMaximize(const QWindow *window);
    /* Maximises a window that can be, or restores it from maximised */
    static void toggleMaximized(QWindow *window);

signals:
    void changed();

protected:
    QWindow *const window;
};

class WindowFrame : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT

    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    /* A tall bar, as the Library's, rather than a compact one, as a
       machine's */
    Q_PROPERTY(bool tall READ tall WRITE setTall NOTIFY tallChanged)
    Q_PROPERTY(bool merged READ merged NOTIFY changed)
    Q_PROPERTY(qreal barHeight READ barHeight NOTIFY changed)
    Q_PROPERTY(qreal leftInset READ leftInset NOTIFY changed)
    Q_PROPERTY(qreal rightInset READ rightInset NOTIFY changed)
    Q_PROPERTY(QStringList leftButtons READ leftButtons NOTIFY changed)
    Q_PROPERTY(QStringList rightButtons READ rightButtons NOTIFY changed)
    /* "windows" or "gnome": the shape of the buttons Beigebox draws */
    Q_PROPERTY(QString buttonStyle READ buttonStyle NOTIFY changed)
    /* The drawn button the system has the pointer over, or held down */
    Q_PROPERTY(QString hoveredButton READ hoveredButton NOTIFY changed)
    Q_PROPERTY(QString pressedButton READ pressedButton NOTIFY changed)
    /* Whether the window can be maximised (NativeFrame::canMaximize) */
    Q_PROPERTY(bool canMaximize READ canMaximize NOTIFY canMaximizeChanged)

public:
    explicit WindowFrame(QObject *parent = nullptr);

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);
    bool     tall() const { return isTall; }
    void     setTall(bool tall);

    bool        merged() const { return native && native->merged(); }
    qreal       barHeight() const { return native ? native->barHeight() : 0; }
    qreal       leftInset() const { return native ? native->leftInset() : 0; }
    qreal       rightInset() const { return native ? native->rightInset() : 0; }
    QStringList leftButtons() const { return native ? native->leftButtons() : QStringList(); }
    QStringList rightButtons() const { return native ? native->rightButtons() : QStringList(); }
    QString     buttonStyle() const { return native ? native->buttonStyle() : QString(); }
    QString     hoveredButton() const { return native ? native->hoveredButton() : QString(); }
    QString     pressedButton() const { return native ? native->pressedButton() : QString(); }
    bool        canMaximize() const { return target && NativeFrame::canMaximize(target); }

    /* Moves the window with the mouse that holds the bar; false where the
       system cannot */
    Q_INVOKABLE bool startMove();
    Q_INVOKABLE void doubleClicked();
    /* At a point on the screen */
    Q_INVOKABLE void openSystemMenu(const QPointF &global);
    /* One of the buttons Beigebox draws, by name */
    Q_INVOKABLE void press(const QString &button);
    /* Where one of them sits, in the window */
    Q_INVOKABLE void place(const QString &button, const QRectF &inWindow);

    void classBegin() override { }
    void componentComplete() override;

signals:
    void windowChanged();
    void tallChanged();
    void changed();
    void canMaximizeChanged();

private:
    void attach();

    QPointer<QWindow>     target;
    QPointer<NativeFrame> native;
    bool                  isTall   = false;
    bool                  complete = false;
};

/* The pieces each system merges with; nullptr where it cannot */
NativeFrame *makeFramelessFrame(QWindow *window, const FramePolicy::Desktop &desktop);
#ifdef Q_OS_MACOS
NativeFrame *makeMacFrame(QWindow *window, bool tall);
#endif
#ifdef Q_OS_WINDOWS
NativeFrame *makeWindowsFrame(QWindow *window);
#endif

#endif
