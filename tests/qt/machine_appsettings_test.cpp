/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of what the app's Preferences mean to a running machine's
 *          window: mouse capture, system keys, closing, and the
 *          volume every machine plays at.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_appsettings.hpp"

extern "C" {
#include <86box/sound.h>
}

TEST(AppSettings, TheMouseIsCapturedOnAClickAtStartOrNever)
{
    EXPECT_TRUE(AppSettings::clickCaptures(0));
    EXPECT_FALSE(AppSettings::capturesAtStart(0));
    EXPECT_TRUE(AppSettings::fullScreenCaptures(0));
    EXPECT_TRUE(AppSettings::clickCaptures(1));
    EXPECT_TRUE(AppSettings::capturesAtStart(1));
    EXPECT_TRUE(AppSettings::fullScreenCaptures(1));
}

TEST(AppSettings, NeverLeavesCapturingToTheCommandAlone)
{
    EXPECT_FALSE(AppSettings::clickCaptures(2));
    EXPECT_FALSE(AppSettings::capturesAtStart(2));
    EXPECT_FALSE(AppSettings::fullScreenCaptures(2));
}

TEST(AppSettings, SystemKeysGoWhereTheAppSays)
{
    EXPECT_FALSE(AppSettings::guestTakesSystemKeys(0, false));
    EXPECT_TRUE(AppSettings::guestTakesSystemKeys(0, true));
    EXPECT_TRUE(AppSettings::guestTakesSystemKeys(1, false));
    EXPECT_FALSE(AppSettings::guestTakesSystemKeys(2, true));
}

/* Restart and Turn off now ask by "Ask before Restart and Turn off now";
   closing, which quits the running machine, by the quit setting; a machine
   started not to ask asks neither of those two */
TEST(AppSettings, EachQuestionAsksByItsOwnSetting)
{
    using AppSettings::Question;
    EXPECT_TRUE(AppSettings::asks(Question::TurnOff, { 1, 0, 1 }));
    EXPECT_FALSE(AppSettings::asks(Question::TurnOff, { 0, 1, 1 }));
    EXPECT_FALSE(AppSettings::asks(Question::TurnOff, { 1, 1, 0 }));
    EXPECT_TRUE(AppSettings::asks(Question::Restart, { 1, 0, 0 }));
    EXPECT_FALSE(AppSettings::asks(Question::Restart, { 0, 1, 1 }));
    EXPECT_TRUE(AppSettings::asks(Question::ShutDown, { 0, 1, 1 }));
    EXPECT_FALSE(AppSettings::asks(Question::ShutDown, { 1, 0, 1 }));
    EXPECT_FALSE(AppSettings::asks(Question::ShutDown, { 1, 1, 0 }));
}

TEST(AppSettings, ClosingDoesWhatTheAppSaysWithoutTheMachinesAnswer)
{
    EXPECT_EQ(AppSettings::closeAction(nullptr, 0), CloseFlow::Ask);
    EXPECT_EQ(AppSettings::closeAction(nullptr, 1), CloseFlow::KeepRunning);
    EXPECT_EQ(AppSettings::closeAction(nullptr, 2), CloseFlow::PauseIt);
    EXPECT_EQ(AppSettings::closeAction(nullptr, 3), CloseFlow::ShutDown);
    EXPECT_EQ(AppSettings::closeAction(nullptr, 9), CloseFlow::Ask);
}

TEST(AppSettings, AMachinesOwnClosingAnswerComesFirst)
{
    EXPECT_EQ(AppSettings::closeAction("pause", 1), CloseFlow::PauseIt);
    // Asking each time is an answer of its own where the app does otherwise
    EXPECT_EQ(AppSettings::closeAction("ask", 3), CloseFlow::Ask);
    EXPECT_STREQ(AppSettings::keptCloseAction(CloseFlow::Ask, 3), "ask");
    // The app's answer is kept as none, so the machine follows the app's
    EXPECT_EQ(AppSettings::keptCloseAction(CloseFlow::PauseIt, 2), nullptr);
}

/* Shutting down is never kept as a machine's answer, so a slip on Close in
   the corner of a maximised window can't turn it off: it is asked every
   time, also where an older build kept it */
TEST(AppSettings, ShutItDownIsNeverKeptAsTheMachinesAnswer)
{
    EXPECT_FALSE(AppSettings::keepsCloseAction(CloseFlow::ShutDown));
    for (const CloseFlow::Action kept : { CloseFlow::Ask, CloseFlow::KeepRunning, CloseFlow::PauseIt })
        EXPECT_TRUE(AppSettings::keepsCloseAction(kept)) << kept;
    EXPECT_EQ(AppSettings::closeAction("shut_down", 0), CloseFlow::Ask);
    EXPECT_EQ(AppSettings::closeAction("shut_down", 1), CloseFlow::Ask);
}

TEST(AppSettings, TheAppsVolumeScalesEveryMachinesSound)
{
    EXPECT_DOUBLE_EQ(sound_master_gain(0, 0, 100), 1.0);
    EXPECT_DOUBLE_EQ(sound_master_gain(0, 0, 50), 0.5);
    EXPECT_DOUBLE_EQ(sound_master_gain(-20, 0, 100), 0.1);
    EXPECT_DOUBLE_EQ(sound_master_gain(0, 1, 100), 0.0);
    EXPECT_DOUBLE_EQ(sound_master_gain(0, 0, 0), 0.0);
}
