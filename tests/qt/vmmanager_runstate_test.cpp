/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of what the VM manager makes of a machine's process: a
 *          machine opened for its Hardware page, then started from it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_vmmanager_librarystate.hpp"

namespace {

using State = VMManagerProtocol::RunningState;

/* A process launched for its Hardware page, which says it waits paused */
VMManagerRunState
openForHardware()
{
    VMManagerRunState run;
    run.launched(true);
    run.processRunning();
    run.received(State::PausedWaiting);
    return run;
}

}

TEST(VMManagerRunState, AMachineOpenForItsHardwareIsChangingHardware)
{
    const VMManagerRunState run = openForHardware();
    EXPECT_TRUE(run.settingsOnly());
    EXPECT_EQ(libraryState(run), Library::ChangingHardware);
}

TEST(VMManagerRunState, StartedFromItsHardwareItRunsOnceItsWindowShows)
{
    VMManagerRunState run = openForHardware();
    run.windowShown();
    EXPECT_FALSE(run.settingsOnly());
    run.received(State::Running);
    EXPECT_EQ(libraryState(run), Library::Running);
    run.received(State::Paused);
    EXPECT_EQ(libraryState(run), Library::Paused);
}

/* A dialog open in its window, running or paused, makes it wait */
TEST(VMManagerRunState, AMachineWithADialogOpenIsWaiting)
{
    VMManagerRunState run;
    run.launched(false);
    run.processRunning();
    run.received(State::RunningWaiting);
    EXPECT_EQ(libraryState(run), Library::Waiting);
    run.received(State::PausedWaiting);
    EXPECT_EQ(libraryState(run), Library::Waiting);
    run.received(State::Running);
    EXPECT_EQ(libraryState(run), Library::Running);
}

TEST(VMManagerRunState, AnEndedProcessIsOff)
{
    VMManagerRunState run = openForHardware();
    run.processEnded();
    EXPECT_FALSE(run.settingsOnly());
    EXPECT_EQ(libraryState(run), Library::Off);
}

TEST(VMManagerRunState, AStartedMachineRunsUntilItSaysOtherwise)
{
    VMManagerRunState run;
    run.launched(false);
    run.processRunning();
    EXPECT_EQ(libraryState(run), Library::Running);
    run.received(State::Paused);
    EXPECT_EQ(libraryState(run), Library::Paused);
}
