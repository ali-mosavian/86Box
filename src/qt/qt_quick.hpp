/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager unless BEIGEBOX_CLASSIC_UI is set, and the
 *          developer gallery. It joins the app's VMManagerLibrary and
 *          UserRomSet to the Beigebox.Ui module.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_HPP
#define QT_QUICK_HPP

namespace quick {

/* Shows the developer gallery of the Qt Quick controls and runs until it is
   closed. Returns the exit code for main(). */
int runGallery();

/* Shows the library of machines, the VM manager's window, and runs until it
   is closed. Returns the exit code for main(). */
int runLibrary();

/* Developer switch: with BEIGEBOX_UI_STRIP set, shows the running
   machine's device strip in a window of its own */
void showDeviceStrip();
}

#endif
