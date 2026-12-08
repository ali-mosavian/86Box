/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The merged frame on Windows, which NativeFrame::of makes
 *          (qt_quick_windowframe.cpp). The window keeps the system's frame,
 *          with its shadow, resize edges, snapping, Win+arrow keys and
 *          window menu, but its caption becomes client area for the top
 *          bar (TitleBar.qml), which draws the three buttons
 *          (WindowButtons.qml). The top edge still resizes the window, and
 *          the bar's maximise button stands for the system's, so Windows
 *          opens its snap layouts over it (FramePolicy::hit). Maximised,
 *          the client keeps the edge that hangs over the screen's top, so
 *          the bar starts at the screen's top. Alt+Space opens the window
 *          menu under the bar. A window with a largest size has no maximise
 *          box, so Windows doesn't maximise it either.
 *
 *          After Microsoft's "Custom Window Frame Using DWM" and "Support
 *          snap layouts for desktop apps on Windows 11".
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowframe.hpp"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QMetaObject>
#include <QPlatformSurfaceEvent>

#include <windows.h>
#include <windowsx.h>

namespace {

const QString minimize = QStringLiteral("minimize");
const QString maximize = QStringLiteral("maximize");
const QString close    = QStringLiteral("close");

class WindowsFrame final : public NativeFrame, public QAbstractNativeEventFilter {
public:
    explicit WindowsFrame(QWindow *window)
        : NativeFrame(window)
    {
        QCoreApplication::instance()->installNativeEventFilter(this);
        window->installEventFilter(this);
        connect(window, &QWindow::maximumWidthChanged, this, &WindowsFrame::followLargestSize);
        connect(window, &QWindow::maximumHeightChanged, this, &WindowsFrame::followLargestSize);
        /* A window Windows has made already takes the frame now; the
           others as they are made */
        if (window->handle())
            reframe();
    }

    ~WindowsFrame() override { QCoreApplication::instance()->removeNativeEventFilter(this); }

    bool        merged() const override { return true; }
    QStringList rightButtons() const override { return { minimize, maximize, close }; }
    QString     buttonStyle() const override { return QStringLiteral("windows"); }
    QString     hoveredButton() const override { return hovered; }
    QString     pressedButton() const override { return pressed; }

    void place(const QString &button, const QRectF &inWindow) override
    {
        /* The buttons are the bar's height */
        barBottom = inWindow.bottom();
        if (button == maximize)
            maximizeAt = inWindow;
    }

    void doubleClicked() override { toggleMaximized(window); }

    /* The system's window menu, as a right-click on its caption opens it:
       what the window's state allows enabled, Close the default */
    void openSystemMenu(const QPoint &global) override
    {
        const HWND handle = hwnd();
        HMENU      menu   = handle ? GetSystemMenu(handle, FALSE) : nullptr;
        if (!menu)
            return;
        const bool zoomed  = IsZoomed(handle);
        const bool sizable = GetWindowLongPtrW(handle, GWL_STYLE) & WS_THICKFRAME;
        const auto enable  = [menu](UINT command, bool on) { EnableMenuItem(menu, command, MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED)); };
        enable(SC_RESTORE, zoomed);
        enable(SC_MOVE, !zoomed);
        enable(SC_SIZE, !zoomed && sizable);
        enable(SC_MINIMIZE, true);
        enable(SC_MAXIMIZE, !zoomed && canMaximize(window));
        enable(SC_CLOSE, true);
        SetMenuDefaultItem(menu, SC_CLOSE, FALSE);

        POINT      at    = toNative(window->mapFromGlobal(global));
        const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
        const BOOL chose = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | align, at.x, at.y, 0, handle, nullptr);
        if (chose)
            PostMessageW(handle, WM_SYSCOMMAND, WPARAM(chose), 0);
    }

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override
    {
        if ((type != "windows_generic_MSG") && (type != "windows_dispatcher_MSG"))
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (!msg->hwnd || (msg->hwnd != hwnd()))
            return false;

        LRESULT answer = 0;
        if (!handle(*msg, answer))
            return false;
        if (result)
            *result = answer;
        return true;
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if ((watched == window) && (event->type() == QEvent::PlatformSurface)
            && (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated))
            reframe();
        return false;
    }

private:
    HWND hwnd() const { return window->handle() ? reinterpret_cast<HWND>(window->winId()) : nullptr; }

    /* A point in the window, in Qt's units, on the screen in Windows' */
    POINT toNative(const QPointF &inWindow) const
    {
        const qreal ratio = window->devicePixelRatio();
        POINT       at { LONG(inWindow.x() * ratio), LONG(inWindow.y() * ratio) };
        ClientToScreen(hwnd(), &at);
        return at;
    }

    /* How deep the system's frame is at the window's sides, which its top
       edge has too */
    static LONG sideDepth(HWND handle)
    {
        RECT  frame;
        POINT client { 0, 0 };
        if (!GetWindowRect(handle, &frame) || !ClientToScreen(handle, &client))
            return 0;
        return client.x - frame.left;
    }

    /* The messages that make the caption the bar's; false for the rest,
       which Qt and the system handle */
    bool handle(const MSG &msg, LRESULT &answer)
    {
        switch (msg.message) {
            case WM_NCCALCSIZE:
                {
                    if (!msg.wParam)
                        return false;
                    /* The sides and the bottom as the system has them; the
                       caption is the client's, but for the top edge a
                       maximised window hangs over the screen by */
                    auto      *sizes = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg.lParam);
                    const LONG top   = sizes->rgrc[0].top;
                    const LONG left  = sizes->rgrc[0].left;
                    DefWindowProcW(msg.hwnd, msg.message, msg.wParam, msg.lParam);
                    sizes->rgrc[0].top = top + (IsZoomed(msg.hwnd) ? (sizes->rgrc[0].left - left) : 0);
                    answer             = 0;
                    return true;
                }
            case WM_NCHITTEST:
                {
                    /* The sides, the bottom and the corners stay the
                       system's */
                    answer = DefWindowProcW(msg.hwnd, msg.message, msg.wParam, msg.lParam);
                    if (answer != HTCLIENT)
                        return true;
                    POINT at { GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam) };
                    ScreenToClient(msg.hwnd, &at);
                    const qreal ratio     = window->devicePixelRatio();
                    const bool  resizable = !IsZoomed(msg.hwnd) && (GetWindowLongPtrW(msg.hwnd, GWL_STYLE) & WS_THICKFRAME);
                    const qreal edge      = resizable ? (sideDepth(msg.hwnd) / ratio) : 0;
                    /* A maximise button that is off is the bar's */
                    const QRectF maximizing = (IsZoomed(msg.hwnd) || canMaximize(window)) ? maximizeAt : QRectF();
                    switch (FramePolicy::hit(QPointF(at.x / ratio, at.y / ratio), edge, maximizing)) {
                        case FramePolicy::Hit::TopEdge:
                            answer = HTTOP;
                            break;
                        case FramePolicy::Hit::Maximize:
                            answer = HTMAXBUTTON;
                            break;
                        case FramePolicy::Hit::Bar:
                            answer = HTCLIENT;
                            break;
                    }
                    return true;
                }
            /* The maximise button is the system's while the pointer is on
               it: the bar shows its hover and press, and a click on it
               maximises here rather than in the system's caption code */
            case WM_NCMOUSEMOVE:
                if (msg.wParam == HTMAXBUTTON) {
                    TRACKMOUSEEVENT leave { sizeof(leave), TME_LEAVE | TME_NONCLIENT, msg.hwnd, 0 };
                    TrackMouseEvent(&leave);
                }
                show(msg.wParam == HTMAXBUTTON ? maximize : QString(), msg.wParam == HTMAXBUTTON ? pressed : QString());
                return false;
            case WM_NCMOUSELEAVE:
                show({}, {});
                return false;
            case WM_NCLBUTTONDOWN:
            case WM_NCLBUTTONDBLCLK:
                if (msg.wParam != HTMAXBUTTON)
                    return false;
                show(maximize, maximize);
                answer = 0;
                return true;
            case WM_NCLBUTTONUP:
                if (msg.wParam != HTMAXBUTTON)
                    return false;
                if (pressed == maximize)
                    toggleMaximized(window);
                show(maximize, {});
                answer = 0;
                return true;
            /* Alt+Space: the window menu where the system opens it, under
               the caption, which the bar is. Qt's own enables its items by
               the window's flags, which name no buttons for a plain window */
            case WM_SYSKEYDOWN:
                if ((msg.wParam != VK_SPACE) || !(HIWORD(msg.lParam) & KF_ALTDOWN))
                    return false;
                QMetaObject::invokeMethod(
                    this, [this] { openSystemMenu(window->mapToGlobal(QPointF(0, barBottom)).toPoint()); }, Qt::QueuedConnection);
                answer = 0;
                return true;
            default:
                return false;
        }
    }

    void show(const QString &over, const QString &down)
    {
        if ((over == hovered) && (down == pressed))
            return;
        hovered = over;
        pressed = down;
        emit changed();
    }

    static constexpr UINT still = SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;

    /* The system's maximise box, as the bar's button has it: Windows
       maximises a window that has one, by Win+Up or a snap, whatever its
       largest size, and Qt sets it only as it makes the window. True if it
       changed */
    bool matchMaximizeBox(HWND handle) const
    {
        const LONG_PTR style  = GetWindowLongPtrW(handle, GWL_STYLE);
        const LONG_PTR wanted = canMaximize(window) ? (style | WS_MAXIMIZEBOX) : (style & ~LONG_PTR(WS_MAXIMIZEBOX));
        if (wanted == style)
            return false;
        SetWindowLongPtrW(handle, GWL_STYLE, wanted);
        return true;
    }

    void followLargestSize()
    {
        const HWND handle = hwnd();
        if (handle && matchMaximizeBox(handle))
            SetWindowPos(handle, nullptr, 0, 0, 0, 0, still | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
    }

    /* Has Windows work the frame out again, the caption now the client's.
       The client keeps its size: the window gives back the height the
       caption had */
    void reframe()
    {
        const HWND handle = hwnd();
        RECT       before;
        if (!handle || !GetClientRect(handle, &before))
            return;
        matchMaximizeBox(handle);
        SetWindowPos(handle, nullptr, 0, 0, 0, 0, still | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
        RECT after;
        RECT frame;
        if (IsZoomed(handle) || !GetClientRect(handle, &after) || !GetWindowRect(handle, &frame))
            return;
        const LONG grown = (after.bottom - after.top) - (before.bottom - before.top);
        if (grown > 0)
            SetWindowPos(handle, nullptr, 0, 0, frame.right - frame.left, (frame.bottom - frame.top) - grown, still | SWP_NOMOVE);
    }

    QRectF  maximizeAt;
    qreal   barBottom = 0;
    QString hovered;
    QString pressed;
};

}

NativeFrame *
makeWindowsFrame(QWindow *window)
{
    return new WindowsFrame(window);
}
