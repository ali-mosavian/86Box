/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager, the developer gallery, and the windows a
 *          machine's process opens, such as Preferences. It joins the app's
 *          VMManagerLibrary, UserRomSet and global settings to the
 *          Beigebox.Ui module.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_HPP
#define QT_QUICK_HPP

#include <QByteArray>
#include <QString>
#include <QVariantMap>

#include <functional>

class QQmlApplicationEngine;
class QQmlEngine;
class QQuickWindow;
class RunningMachine;

namespace quick {

/* Shows the developer gallery of the Qt Quick controls and runs until it is
   closed. Returns the exit code for main(). */
int runGallery();

/* Shows the library of machines, the VM manager's window, and runs until it
   is closed. Returns the exit code for main(). */
int runLibrary();

/* Shows the Hardware page of the machine this process loaded, while it is
   off: each change is saved at once, and saved is called after it, as to
   tell the VM manager. Runs until it is closed and returns whether Start
   was pressed, so the caller starts the machine. It opens at place,
   HardwarePlace as text, when given. */
bool runHardware(const std::function<void()> &saved = {}, const QString &place = {});

/* Opens the Hardware page of the machine running in this process, or
   brings it to the front: disks change at once, the rest waits for
   "Restart now", which machine does (EmulatorRestart in
   qt_hardware_page.hpp does what the old Settings dialog did). saved is
   called after a change done at once is saved, as to tell the VM manager.
   The window and its page go when it closes; machine must outlive it.
   A place (HardwarePlace as text), such as the section "network", is
   shown first, open or not. */
void openHardware(RunningMachine *machine, const std::function<void()> &saved = {}, const QString &place = {});

/* Loads a window by its type in Beigebox.Ui into the engine, with initial
   values for its properties. Returns it, or null when it can't be loaded. */
QQuickWindow *loadWindow(QQmlApplicationEngine *engine, const QByteArray &type, const QVariantMap &properties = {});

/* Takes the global settings again after they were read again, such as the
   language and the color scheme, for the engine's windows */
void applySettings(QQmlEngine *engine);

/* The pages below open in windows of their own in a machine's process,
   with a Library or without: the machine's window asks for them from its
   More and Tools menus, and AppPages passes them on. A second call brings
   the open window to the front. */

/* Opens Preferences. Each change is saved to the global configuration as
   it is made, then changed is called, for the machine window to take the
   settings and tell the VM manager. section shows one section first, such
   as "keys" for the shortcuts. */
void openPreferences(const std::function<void()> &changed, const QString &section = {});

/* Opens About; checkNow checks for a newer version at once, for "Check for
   updates...", and goes on to the release notes when there is one. Builds
   without an update check leave the check out. */
void openAbout(bool checkNow = false);

/* Opens the memory viewer. It reads this process's machine and only reads,
   so it may stay open while the machine runs, pauses or resets. */
void openMemoryViewer();

/* Opens the slot list, in place of the PCI, MCA and EISA device lists. It
   shows this process's machine's cards a bus at a time, bus first when it
   names one the machine has, such as "PCI", and only reads. */
void openSlotList(const QString &bus = {});
}

#endif
