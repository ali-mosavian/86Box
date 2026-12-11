/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the app's Preferences mean to a running machine's window:
 *          when the mouse is captured, who gets the system keys,
 *          what closing the window does without the machine's own
 *          answer, and which questions the window asks. The machine window's input, mouse and close flow ask
 *          here, with the app's settings as they are now.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_APPSETTINGS_HPP
#define QT_MACHINE_APPSETTINGS_HPP

#include "qt_quick_closeflow.hpp"

namespace AppSettings {

/* mouse_capture_mode: 0 on a click in the screen, 1 also when the machine
   starts, 2 only by the capture command */
bool clickCaptures(int captureMode);
bool capturesAtStart(int captureMode);
bool fullScreenCaptures(int captureMode);

/* system_keys: 0 the machine in full screen only, 1 the machine, 2 this
   computer. Whether keys such as Alt+Tab go to the machine now. */
bool guestTakesSystemKeys(int systemKeys, bool fullScreen);

/* What closing does: the machine's own answer, kept by name in its
   configuration, else window_close_action, 0 asks, 1 keeps it running,
   2 pauses it, 3 turns it off */
CloseFlow::Action closeAction(const char *machinesOwn, int windowCloseAction);
/* The name a machine keeps for an answer, or none where it is the app's */
const char *keptCloseAction(CloseFlow::Action action, int windowCloseAction);
/* Whether an answer may be kept as the machine's own: Shut it down never
   is, so a slip on Close can't turn the machine off unasked */
bool keepsCloseAction(CloseFlow::Action action);

/* The questions the window asks before it acts on the machine */
enum class Question {
    Restart,
    TurnOff,
    /* Closing the window shuts the running machine down: quitting it */
    ShutDown,
};
/* The app's answers as they are now: confirm_reset, confirm_exit, and
   confirm_exit_cmdl, the machine's own (0 when it was started not to ask) */
struct Confirmations {
    int reset;
    int exit;
    int machine;
};
/* Whether the window asks: confirm_reset before Restart and Turn off now,
   confirm_exit before quitting; the machine's own answer for the last two */
bool asks(Question question, const Confirmations &now);
}

#endif
