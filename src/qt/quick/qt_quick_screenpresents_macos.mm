/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          When a window's frames reach the screen on macOS: each Metal
 *          drawable a watched window takes tells when it was shown. Qt
 *          Quick takes the drawables itself, so the layer's nextDrawable is
 *          wrapped, once a window is watched; the window's frame on its
 *          render thread says whose drawable it is. See
 *          qt_quick_screenpresents.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screenpresents.hpp"

#include <QQuickWindow>

#include <mutex>

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <objc/runtime.h>

namespace {

IMP originalNextDrawable = nullptr;

/* The watched window whose frame this render thread draws now */
thread_local ScreenPresents *drawingFor = nullptr;

/* On a render thread, as a frame begins drawing to its layer */
id<CAMetalDrawable>
nextDrawable(id self, SEL command)
{
    id<CAMetalDrawable> drawable = ((id<CAMetalDrawable>(*)(id, SEL)) originalNextDrawable)(self, command);
    /* Older macOS does not tell, and its windows never count as behind */
    if (@available(macOS 10.15.4, *)) {
        if (drawable && drawingFor) {
            const ScreenPresents::Shown shown = drawingFor->drawing();
            [drawable addPresentedHandler:^(id<MTLDrawable> presented) {
                /* Core Animation's seconds; 0 for a drawable never shown */
                shown((presented.presentedTime > 0) ? qint64(presented.presentedTime * 1e6) : 0);
            }];
        }
    }
    return drawable;
}

}

void
ScreenPresents::feedFromSystem(QQuickWindow *window, ScreenPresents *presents)
{
    static std::once_flag wrapped;
    std::call_once(wrapped, [] {
        Method method        = class_getInstanceMethod([CAMetalLayer class], @selector(nextDrawable));
        originalNextDrawable = method_setImplementation(method, (IMP) nextDrawable);
    });
    /* Qt Quick takes the drawable within the frame, on the thread that
       draws it */
    connect(window, &QQuickWindow::beforeFrameBegin, presents, [presents] { drawingFor = presents; }, Qt::DirectConnection);
    connect(window, &QQuickWindow::afterFrameEnd, presents, [] { drawingFor = nullptr; }, Qt::DirectConnection);
}
