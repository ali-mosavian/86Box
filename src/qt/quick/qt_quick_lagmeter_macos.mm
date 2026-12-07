/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The lag meter's present times on macOS: each Metal drawable of
 *          the watched window tells when it reached the screen. Qt Quick
 *          takes the drawables itself, so the layer's nextDrawable is
 *          wrapped, and only while the meter is on. See
 *          qt_quick_lagmeter.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_lagmeter.hpp"

#include <QQuickWindow>

#include <atomic>
#include <mutex>

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <objc/runtime.h>

namespace {

IMP                 originalNextDrawable = nullptr;
std::atomic<void *> watchedLayer { nullptr };

/* On the render thread as a frame begins, after the window took the frame
   it draws */
id<CAMetalDrawable>
nextDrawable(id self, SEL command)
{
    id<CAMetalDrawable> drawable = ((id<CAMetalDrawable>(*)(id, SEL)) originalNextDrawable)(self, command);
    LagMeter           *meter    = LagMeter::active();
    if (drawable && meter && ((__bridge void *) self == watchedLayer.load())) {
        const quint64 frame = meter->lastTaken();
        [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
            /* Core Animation's seconds; 0 for a drawable never shown */
            meter->presented(frame, qint64(shown.presentedTime * 1e6));
        }];
    }
    return drawable;
}

}

void
LagMeter::watchPresents(QQuickWindow *window)
{
    watchedLayer = (__bridge void *) reinterpret_cast<NSView *>(window->winId()).layer;
    static std::once_flag wrapped;
    std::call_once(wrapped, [] {
        Method method        = class_getInstanceMethod([CAMetalLayer class], @selector(nextDrawable));
        originalNextDrawable = method_setImplementation(method, (IMP) nextDrawable);
    });
}
