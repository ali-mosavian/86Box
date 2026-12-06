/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager unless BEIGEBOX_CLASSIC_UI is set, the
 *          developer gallery, and the windows a machine's process opens,
 *          such as Preferences. It joins the app's VMManagerLibrary,
 *          UserRomSet and global settings to the Beigebox.Ui module.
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

namespace quick {

/* Shows the developer gallery of the Qt Quick controls and runs until it is
   closed. Returns the exit code for main(). */
int runGallery();

/* Shows the library of machines, the VM manager's window, and runs until it
   is closed. Returns the exit code for main(). */
int runLibrary();

/* Loads a window by its type in Beigebox.Ui into the engine, with initial
   values for its properties. Returns it, or null when it can't be loaded. */
QQuickWindow *loadWindow(QQmlApplicationEngine *engine, const QByteArray &type, const QVariantMap &properties = {});

/* Takes the global settings again after they were read again, such as the
   language and the color scheme, for the engine's windows */
void applySettings(QQmlEngine *engine);

/* Opens Preferences in a window of its own, for a machine's process: a
   machine window's More menu calls it, in the running app. Each change is
   saved to the global configuration as it is made, then changed is called:
   the machine window applies the settings and tells the VM manager, which
   passes them on to the other machines, as MainWindow does after its
   Preferences dialog:

       quick::openPreferences([this] {
           applyGlobalPreferences();
           emit vmmGlobalConfigurationChanged();
       });

   section shows one section first, such as "keys" for the shortcuts. A
   second call brings the open window to the front. */
void openPreferences(const std::function<void()> &changed, const QString &section = {});

/* Opens About in a window of its own, for a machine's process: a machine
   window's Help menu calls quick::openAbout() for "About", and
   quick::openAbout(true) for "Check for updates...", which checks at once
   and goes on to the release notes when there is a newer version. Builds
   without an update check leave the check out. A second call brings the
   open window to the front. */
void openAbout(bool checkNow = false);

/* Opens the memory viewer in a window of its own, for a machine's process:
   a machine window's Tools menu calls quick::openMemoryViewer(). It reads
   this process's machine and only reads, so it may stay open while the
   machine runs, pauses or resets. A second call brings the open window to
   the front. */
void openMemoryViewer();

/* Opens the slot list in a window of its own, for a machine's process: a
   machine window's Tools menu calls quick::openSlotList(), in place of the
   PCI, MCA and EISA device lists. It shows this process's machine's cards a
   bus at a time and only reads. A second call brings the open window to the
   front. */
void openSlotList();
}

#endif
