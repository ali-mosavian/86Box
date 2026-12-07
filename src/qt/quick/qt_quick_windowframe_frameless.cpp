/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The merged frame where the desktop's apps draw their own title
 *          bars, as on GNOME: a NativeFrame (qt_quick_windowframe.hpp) for
 *          a window without the system's frame. The bar draws the window
 *          buttons the desktop's layout names, on the sides it names them;
 *          a double-click does what the desktop says; the window's edges
 *          resize it, and the desktop still moves, resizes and tiles it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowframe.hpp"

#include <QCursor>
#include <QMouseEvent>

namespace {

class FramelessFrame final : public NativeFrame {
public:
    FramelessFrame(QWindow *window, const FramePolicy::Desktop &desktop)
        : NativeFrame(window)
        , layout(FramePolicy::buttons(desktop.buttonLayout))
        , doubleClick(desktop.doubleClickAction)
    {
        window->setFlag(Qt::FramelessWindowHint, true);
        window->installEventFilter(this);
    }

    bool        merged() const override { return true; }
    QStringList leftButtons() const override { return layout.left; }
    QStringList rightButtons() const override { return layout.right; }
    QString     buttonStyle() const override { return QStringLiteral("gnome"); }

    void doubleClicked() override
    {
        if (doubleClick.startsWith(QLatin1String("toggle-maximize")))
            (window->windowStates() & Qt::WindowMaximized) ? window->showNormal() : window->showMaximized();
        else if (doubleClick == QLatin1String("minimize"))
            window->showMinimized();
        else if (doubleClick == QLatin1String("lower"))
            window->lower();
    }

protected:
    /* The window's edges resize it: the pointer shows how, and a press
       hands the window to the desktop to resize */
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched != window)
            return false;
        switch (event->type()) {
            case QEvent::MouseMove:
                {
                    /* What is under an edge sees no hover, so its pointer
                       shape does not fight the edge's */
                    const auto *mouse = static_cast<QMouseEvent *>(event);
                    if (mouse->buttons() != Qt::NoButton)
                        return false;
                    showEdges(edgesAt(mouse->position()));
                    return bool(shown);
                }
            case QEvent::MouseButtonPress:
                {
                    const auto     *mouse = static_cast<QMouseEvent *>(event);
                    const Qt::Edges edges = edgesAt(mouse->position());
                    if (!edges || (mouse->button() != Qt::LeftButton))
                        return false;
                    window->startSystemResize(edges);
                    return true;
                }
            case QEvent::Leave:
                showEdges({});
                return false;
            default:
                return false;
        }
    }

private:
    /* How near an edge the pointer resizes, in the window's pixels */
    static constexpr qreal reach = 5;

    Qt::Edges edgesAt(const QPointF &at) const
    {
        if (window->windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen))
            return {};
        if ((window->minimumSize() == window->maximumSize()) && !window->minimumSize().isEmpty())
            return {};
        Qt::Edges edges;
        if (at.x() < reach)
            edges |= Qt::LeftEdge;
        if (at.x() >= (window->width() - reach))
            edges |= Qt::RightEdge;
        if (at.y() < reach)
            edges |= Qt::TopEdge;
        if (at.y() >= (window->height() - reach))
            edges |= Qt::BottomEdge;
        return edges;
    }

    void showEdges(Qt::Edges edges)
    {
        if (edges == shown)
            return;
        shown = edges;
        if (!edges) {
            window->unsetCursor();
            return;
        }
        const bool across = (edges & (Qt::LeftEdge | Qt::RightEdge)) != 0;
        const bool down   = (edges & (Qt::TopEdge | Qt::BottomEdge)) != 0;
        if (across && down)
            window->setCursor(((edges == (Qt::TopEdge | Qt::LeftEdge)) || (edges == (Qt::BottomEdge | Qt::RightEdge))) ? Qt::SizeFDiagCursor
                                                                                                                       : Qt::SizeBDiagCursor);
        else
            window->setCursor(across ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    }

    const FramePolicy::Buttons layout;
    const QString              doubleClick;
    Qt::Edges                  shown;
};

}

NativeFrame *
makeFramelessFrame(QWindow *window, const FramePolicy::Desktop &desktop)
{
    return new FramelessFrame(window, desktop);
}
