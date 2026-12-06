/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the app's Preferences mean to a running machine's window;
 *          see qt_machine_appsettings.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_appsettings.hpp"

#include <Qt>

#include <algorithm>
#include <cstring>
#include <iterator>

namespace {

/* The keys that play, stop, change the volume or open the mail or media
   player: the ones the widget window's keyboard hook kept */
constexpr int mediaKeys[] = {
    Qt::Key_MediaPlay,
    Qt::Key_MediaPause,
    Qt::Key_MediaTogglePlayPause,
    Qt::Key_MediaNext,
    Qt::Key_MediaPrevious,
    Qt::Key_MediaStop,
    Qt::Key_VolumeDown,
    Qt::Key_VolumeUp,
    Qt::Key_VolumeMute,
    Qt::Key_LaunchMedia,
    Qt::Key_LaunchMail,
    Qt::Key_Launch0,
    Qt::Key_Launch1,
};

/* The closing answers by their names in a machine's configuration */
constexpr const char *closeNames[] = { "ask", "keep_running", "pause", "shut_down" };

CloseFlow::Action
appsCloseAction(int windowCloseAction)
{
    return ((windowCloseAction >= CloseFlow::Ask) && (windowCloseAction <= CloseFlow::ShutDown)) ? CloseFlow::Action(windowCloseAction)
                                                                                                 : CloseFlow::Ask;
}

}

bool
AppSettings::clickCaptures(int captureMode)
{
    return captureMode != 2;
}

bool
AppSettings::capturesAtStart(int captureMode)
{
    return captureMode == 1;
}

bool
AppSettings::guestTakesSystemKeys(int systemKeys, bool fullScreen)
{
    switch (systemKeys) {
        case 1:
            return true;
        case 2:
            return false;
        default:
            return fullScreen;
    }
}

bool
AppSettings::keepsMediaKey(int inhibitMediaKeys, int key)
{
    return inhibitMediaKeys && (std::find(std::begin(mediaKeys), std::end(mediaKeys), key) != std::end(mediaKeys));
}

CloseFlow::Action
AppSettings::closeAction(const char *machinesOwn, int windowCloseAction)
{
    for (int i = CloseFlow::Ask; machinesOwn && (i <= CloseFlow::ShutDown); ++i) {
        if (!std::strcmp(machinesOwn, closeNames[i]))
            return CloseFlow::Action(i);
    }
    return appsCloseAction(windowCloseAction);
}

const char *
AppSettings::keptCloseAction(CloseFlow::Action action, int windowCloseAction)
{
    return (action == appsCloseAction(windowCloseAction)) ? nullptr : closeNames[action];
}
