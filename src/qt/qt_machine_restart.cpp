/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineRestart: the process starts again as it exits. Where it
 *          can, the process image is replaced, so it keeps its ID; else a
 *          new process starts.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_restart.hpp"

#include <QCoreApplication>
#include <QStringList>

#include <atomic>
#include <cstdlib>

#ifdef Q_OS_UNIX
#    include <QFile>

#    include <string>
#    include <vector>

#    include <unistd.h>
#else
#    include <QProcess>
#endif

namespace {

/* The program and its arguments, taken while Qt is whole */
QStringList &
commandLine()
{
    static QStringList line;
    return line;
}

#ifdef Q_OS_UNIX
/* The same, as exec takes them */
std::vector<std::string> &
execLine()
{
    static std::vector<std::string> line;
    return line;
}
#endif

/* Runs as the process exits, before what was set up earlier goes */
void
startAgain()
{
#ifdef Q_OS_UNIX
    std::vector<char *> argv;
    for (std::string &part : execLine())
        argv.push_back(part.data());
    argv.push_back(nullptr);
    execv(argv.front(), argv.data());
#else
    const QStringList &line = commandLine();
    QProcess::startDetached(line.first(), line.mid(1));
#endif
}

}

bool
MachineRestart::keepsProcess()
{
#ifdef Q_OS_UNIX
    return true;
#else
    return false;
#endif
}

std::function<void()>
MachineRestart::prepare()
{
    QStringList &line = commandLine();
    line              = QCoreApplication::arguments();
    if (line.isEmpty())
        return {};
    line.first() = QCoreApplication::applicationFilePath();
#ifdef Q_OS_UNIX
    execLine().clear();
    for (const QString &part : line)
        execLine().push_back(QFile::encodeName(part).toStdString());
#endif
    return [] {
        static std::atomic<bool> arranged { false };
        if (!arranged.exchange(true))
            std::atexit(startAgain);
    };
}
