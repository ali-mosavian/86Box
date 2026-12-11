/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Makes the process quit on SIGTERM and SIGINT. The handler only
 *          writes a byte to a socket; the event loop reads it and ends
 *          every running loop, so the app quits from its own thread. SDL
 *          leaves a handler that is already there alone, so it no longer
 *          swallows the signals.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_signal_quit.hpp"

#include <QCoreApplication>

#ifdef Q_OS_UNIX
#    include <QSocketNotifier>

#    include <csignal>
#    include <fcntl.h>
#    include <sys/socket.h>
#    include <unistd.h>

namespace {

/* [0] is written by the handler, [1] read by the event loop */
int wake[2] = { -1, -1 };

void
onSignal(int)
{
    const char byte = 1;
    (void) !::write(wake[0], &byte, 1);
}

void
catchSignal(int number, bool unlessIgnored)
{
    struct sigaction action { };
    if (unlessIgnored && sigaction(number, nullptr, &action) == 0 && action.sa_handler == SIG_IGN)
        return;
    action            = {};
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    sigaction(number, &action, nullptr);
}

}

void
signalquit::install(QCoreApplication *app)
{
    if (!app || wake[0] >= 0)
        return;
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, wake) != 0)
        return;
    for (const int fd : wake) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }

    auto *notifier = new QSocketNotifier(wake[1], QSocketNotifier::Read, app);
    QObject::connect(notifier, &QSocketNotifier::activated, app, [] {
        char byte;
        while (::read(wake[1], &byte, 1) > 0) { }
        /* exit() ends dialogs' loops too, and asks no window first */
        QCoreApplication::exit(0);
    });

    catchSignal(SIGTERM, false);
    /* A shell starts background jobs with SIGINT ignored; keep it so */
    catchSignal(SIGINT, true);
}
#else
void
signalquit::install(QCoreApplication *)
{
}
#endif
