/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the macOS pieces (the merged frame, the full-screen
 *          control, the menu roles) share, for Objective-C++ only: whether
 *          Qt's windows are AppKit's, as under Qt's cocoa platform but not
 *          under another, such as the offscreen one the tests use, and a
 *          window's NSWindow then.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_APPKIT_HPP
#define QT_QUICK_APPKIT_HPP

#include <QGuiApplication>
#include <QWindow>

#import <AppKit/AppKit.h>

/* Whether Qt's windows and menu bar are AppKit's */
inline bool
appKitInUse()
{
    return QGuiApplication::platformName() == QLatin1String("cocoa");
}

/* A window's NSWindow, or nil while it has none or is not AppKit's */
inline NSWindow *
appKitWindow(const QWindow *window)
{
    if (!window || !window->handle() || !appKitInUse())
        return nil;
    return reinterpret_cast<NSView *>(window->winId()).window;
}

#endif
