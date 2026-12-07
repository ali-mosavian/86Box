/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VSync off on macOS for windows drawn with Metal; see
 *          qt_machine_metallayer.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_metallayer.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QQuickWindow>

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

namespace {

/* On the render thread as a frame begins, before Qt Quick takes the
   layer's next drawable. Qt Quick sets the layer up again as the window
   changes size, so each frame checks it. */
void
showAtOnce(NSView *view)
{
    CALayer *layer = view.layer;
    if ([layer isKindOfClass:[CAMetalLayer class]] && ((CAMetalLayer *) layer).displaySyncEnabled)
        ((CAMetalLayer *) layer).displaySyncEnabled = NO;
}

/* Watches each Qt Quick window's frames while it has a platform window,
   whose view holds the layer */
class Windows final : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::PlatformSurface)
            return false;
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (!window)
            return false;
        if (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated) {
            NSView *view = reinterpret_cast<NSView *>(window->winId());
            connect(window, &QQuickWindow::beforeFrameBegin, this, [view] { showAtOnce(view); }, Qt::DirectConnection);
        } else
            disconnect(window, &QQuickWindow::beforeFrameBegin, this, nullptr);
        return false;
    }
};

}

void
MetalLayer::showFramesAtOnce()
{
    QCoreApplication *application = QCoreApplication::instance();
    application->installEventFilter(new Windows(application));
}
