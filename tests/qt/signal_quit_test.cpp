/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests that SIGTERM and SIGINT end the app's event loop, even
 *          from inside a dialog's loop, and that the handler stays in
 *          place where SDL would put its own.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_signal_quit.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include <gtest/gtest.h>

#include <csignal>
#include <functional>

namespace {

/* What exec() returned, or -1 when the guard had to end it */
int
runUntilQuit(const std::function<void()> &during)
{
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, [] { QCoreApplication::exit(-1); });
    guard.start(5000);
    QTimer::singleShot(0, during);
    return QCoreApplication::exec();
}

}

TEST(SignalQuit, SigtermEndsTheEventLoop)
{
    EXPECT_EQ(runUntilQuit([] { raise(SIGTERM); }), 0);
}

TEST(SignalQuit, SigintEndsTheEventLoop)
{
    EXPECT_EQ(runUntilQuit([] { raise(SIGINT); }), 0);
}

TEST(SignalQuit, SigtermEndsADialogsLoopAndTheApp)
{
    bool       inner  = false;
    const auto dialog = [&inner] {
        QEventLoop loop;
        QTimer::singleShot(0, [] { raise(SIGTERM); });
        loop.exec();
        inner = true;
    };
    EXPECT_EQ(runUntilQuit(dialog), 0);
    EXPECT_TRUE(inner);
}

TEST(SignalQuit, SdlFindsAHandlerAndLeavesIt)
{
    /* SDL puts its own only where the handler is the default one */
    for (const int number : { SIGTERM, SIGINT }) {
        struct sigaction action { };
        ASSERT_EQ(sigaction(number, nullptr, &action), 0);
        EXPECT_NE(action.sa_handler, SIG_DFL);
    }
}

int
main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    signalquit::install(&app);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
