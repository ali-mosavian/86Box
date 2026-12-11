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

#include <cstring>

namespace {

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
AppSettings::fullScreenCaptures(int captureMode)
{
    return captureMode != 2;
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

CloseFlow::Action
AppSettings::closeAction(const char *machinesOwn, int windowCloseAction)
{
    /* One an older build kept and this one never keeps asks again */
    for (int i = CloseFlow::Ask; machinesOwn && (i <= CloseFlow::ShutDown); ++i) {
        if (!std::strcmp(machinesOwn, closeNames[i]))
            return keepsCloseAction(CloseFlow::Action(i)) ? CloseFlow::Action(i) : CloseFlow::Ask;
    }
    return appsCloseAction(windowCloseAction);
}

const char *
AppSettings::keptCloseAction(CloseFlow::Action action, int windowCloseAction)
{
    return (action == appsCloseAction(windowCloseAction)) ? nullptr : closeNames[action];
}

bool
AppSettings::keepsCloseAction(CloseFlow::Action action)
{
    return action != CloseFlow::ShutDown;
}

bool
AppSettings::asks(Question question, const Confirmations &now)
{
    switch (question) {
        case Question::Restart:
            return now.reset;
        case Question::TurnOff:
            return now.reset && now.machine;
        default:
            return now.exit && now.machine;
    }
}
