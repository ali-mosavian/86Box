/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorCloseFlow: the closing action kept in the machine's
 *          configuration, the questions kept in the global one, and the
 *          machine stopped, paused or left running as closing asks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_closing.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/ini.h>
#include <86box/runctl.h>

extern int qt_nvr_save(void);
}

namespace {

/* Where a closing action is kept for a machine, in its configuration */
constexpr char section[] = "General";
constexpr char key[]     = "close_action";

/* The actions by their names there; Ask is kept as no name */
constexpr const char *names[] = { nullptr, "keep_running", "pause", "shut_down" };

}

EmulatorCloseFlow::EmulatorCloseFlow(EmulatorInput *guestInput, QObject *parent)
    : CloseFlow(parent)
    , input(guestInput)
{
}

CloseFlow::Action
EmulatorCloseFlow::action() const
{
    const char *kept = ini_get_string(config_get_ini(), section, key, nullptr);
    for (int i = KeepRunning; i <= ShutDown; ++i) {
        if (kept && !qstrcmp(kept, names[i]))
            return Action(i);
    }
    return Ask;
}

void
EmulatorCloseFlow::store(Action kept)
{
    if (kept == Ask)
        ini_delete_var(config_get_ini(), section, key);
    else
        ini_set_string(config_get_ini(), section, key, names[kept]);
    config_save();
    emit actionChanged();
}

bool
EmulatorCloseFlow::confirmRestart() const
{
    return confirm_reset;
}

void
EmulatorCloseFlow::setConfirmRestart(bool ask)
{
    confirm_reset = ask;
    config_save_global_setting("Emulator", "confirm_reset");
    emit confirmChanged();
}

bool
EmulatorCloseFlow::confirmTurnOff() const
{
    return confirm_exit && confirm_exit_cmdl;
}

void
EmulatorCloseFlow::setConfirmTurnOff(bool ask)
{
    confirm_exit = ask;
    config_save_global_setting("Emulator", "confirm_exit");
    emit confirmChanged();
}

CloseFlow::Step
EmulatorCloseFlow::step() const
{
    /* The keys to free the mouse are the way out of a held mouse */
    if (input->captured())
        return Refused;
    if (supervised)
        return action() == Ask ? Asks : Now;
    /* Nothing keeps it running without the library */
    return confirmTurnOff() && cpu_thread_run ? Confirms : Now;
}

void
EmulatorCloseFlow::close(Action how, bool remember)
{
    if (remember)
        store(how);
    if (!supervised || (how == Ask))
        how = ShutDown;

    input->setCaptured(false);
    switch (how) {
        case KeepRunning:
            emit windowHideRequested();
            break;
        case PauseIt:
            runctl_pause(RUN_PAUSE_USER);
            emit windowHideRequested();
            break;
        default:
            qt_nvr_save();
            /* The CPU thread ends, then the app */
            runctl_request_stop();
            leave();
            break;
    }
}

void
EmulatorCloseFlow::setSupervised(bool isSupervised)
{
    supervised = isSupervised;
}

void
EmulatorCloseFlow::leave()
{
    input->setCaptured(false);
    emit shuttingDown();
    emit windowCloseRequested();
}
