/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sending a window's waiting update now, for a guest screen
 *          (qt_quick_guestscreen) whose window would otherwise draw a new
 *          frame at the display's next refresh. It keeps Qt's platform
 *          window API out of the rest of the UI.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_WINDOWUPDATE_HPP
#define QT_QUICK_WINDOWUPDATE_HPP

class QWindow;

namespace WindowUpdate {

/* Sends the update Qt keeps waiting for the window now, instead of when its
   system would. Only for a system that then skips an update already sent,
   as macOS does on the display's refresh: one that sends it anyway draws the
   window twice. */
void sendNow(QWindow *window);

}

#endif
