/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineHost, what the emulator's ui_* and plat_* hooks ask of
 *          the window that runs a machine, and StripSink, where the status
 *          bar hooks go. The Qt Quick machine window installs a host; with
 *          none installed the hooks drive the widget window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_HOST_HPP
#define QT_MACHINE_HOST_HPP

#include <QString>
#include <QtGui/qwindowdefs.h>

extern "C" {
#include <86box/ui.h>
}

/* The emulator's status bar hooks, for the device strip. Calls come on any
   thread. */
class StripSink {
public:
    virtual ~StripSink() = default;

    /* The machine's devices changed, such as after a hard reset */
    virtual void devicesChanged() = 0;
    /* A device's description changed, by its status bar tag (SB_*) */
    virtual void tipChanged(int tag) = 0;
    /* The status text changed: a device's progress, a diagnostic card or
       the MT-32's display */
    virtual void textChanged(const QString &text) = 0;
    /* A device's activity, emptiness or write protection changed; the
       strip reads them from the indicators */
    virtual void indicatorsChanged() = 0;
    /* A drive's medium changed by the machine's own doing, such as a guest
       that ejected it, by its status bar tag; with the image it had */
    virtual void mediaChanged(int tag, const QString &before) = 0;
};

/* What the hooks ask. Unless said otherwise, a call may come on any
   thread. */
class MachineHost {
public:
    virtual ~MachineHost() = default;

    /* The host the hooks go to, or null for the widget window */
    static MachineHost *current();
    static void         install(MachineHost *host);

    // Messages
    /* ui_msgbox_header(): shows a message and, for a question, waits for
       its answer, which it returns as the hook does */
    virtual int box(int flags, const QString &header, const QString &text) = 0;
    /* ui_confirm_unsupported_hardware(): whether to start without them */
    virtual bool confirmUnsupported(const ui_unsupported_hardware_t *items, int count, bool machineMissing) = 0;
    /* ui_progress_wait(): shows a wait until poll() reaches total */
    virtual void wait(const QString &message, int total, int (*poll)(void *arg), void *arg) = 0;

    // Monitors
    /* qt_blit(): a monitor's new picture, on the blit thread */
    virtual void blit(int x, int y, int width, int height, int monitor) = 0;
    /* plat_resize(): the size a monitor's picture wants, in pixels */
    virtual void resize(int width, int height, int monitor) = 0;
    /* ui_init_monitor() and ui_deinit_monitor() */
    virtual void monitorAdded(int monitor)   = 0;
    virtual void monitorRemoved(int monitor) = 0;

    // State, on the GUI thread unless said otherwise
    /* plat_mouse_capture() */
    virtual void captureMouse(bool on) = 0;
    /* The run state changed (runctl.h) */
    virtual void runStateChanged() = 0;
    /* runctl_speed() has a new value */
    virtual void speedChanged() = 0;
    /* ui_hard_reset_completed(), on any thread */
    virtual void hardResetCompleted() = 0;
    /* plat_power_off(): the machine stopped; its window goes */
    virtual void poweredOff() = 0;
    /* The native window the managers know the machine by */
    virtual WId windowId() const = 0;

    /* Where the status bar hooks go */
    virtual StripSink *strip() = 0;
};

#endif
