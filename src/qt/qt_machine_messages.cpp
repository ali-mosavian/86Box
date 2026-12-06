/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMessages: the emulator's message boxes, questions and
 *          waits for the Qt Quick UI.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_messages.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPointer>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <memory>

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/version.h>
}

namespace {

/* A wait the asking thread polls and the GUI thread shows */
struct WaitState {
    std::atomic<int>  done { 0 };
    std::atomic<bool> finished { false };
};

/* A wait shows only once it has taken this long, so a quick one never
   flashes */
constexpr int waitGrace = 250;

}

EmulatorMessages::EmulatorMessages(QObject *parent)
    : QObject(parent)
{
}

void
EmulatorMessages::setMachine(const QString &name, bool isSupervised)
{
    machineName = name;
    supervised  = isSupervised;
}

void
EmulatorMessages::setLog(MachineLog *machineLog)
{
    log = machineLog;
}

MessageContent
EmulatorMessages::content(int flags, const QString &header, const QString &text) const
{
    const QString  product = QStringLiteral(EMU_DISPLAY_NAME);
    MessageContent message;
    message.title = header;
    message.text  = text;

    if (flags & MBX_FATAL) {
        /* The emulator's words go under the details; the machine is gone */
        message.kind    = MessageContent::Fatal;
        message.title   = tr("%1 had to stop").arg(machineName.isEmpty() ? product : machineName);
        message.text    = tr("The emulator met a problem it can't recover from and turned the machine off. Work that wasn't saved inside it is lost.");
        message.details = header.isEmpty() ? text : header + QLatin1Char('\n') + text;
        message.details += QLatin1Char('\n') + product + QLatin1Char(' ') + QStringLiteral(EMU_VERSION_FULL);
        message.choices = { { supervised ? tr("Back to the library") : tr("Close") } };
    } else if (flags & MBX_QUESTION_YN) {
        /* No is the safe answer */
        message.kind    = MessageContent::Question;
        message.choices = {
            { tr("No") },
            { tr("Yes"), false, bool(flags & MBX_WARNING) }
        };
        message.defaultChoice = 0;
        message.escapeChoice  = 0;
    } else if (flags & MBX_ERROR) {
        message.kind = MessageContent::Error;
        if (header.isEmpty())
            message.title = tr("Something went wrong");
    } else if (flags & MBX_WARNING)
        message.kind = MessageContent::Warning;
    else
        message.kind = MessageContent::Info;

    if (message.title.isEmpty())
        message.title = product;
    return message;
}

int
EmulatorMessages::box(int flags, const QString &header, const QString &text)
{
    const MessageContent message = content(flags, header, text);

    if (log && (message.kind == MessageContent::Error || message.kind == MessageContent::Fatal))
        log->markProblem(text, MachineLog::Error);
    else if (log && (message.kind == MessageContent::Warning))
        log->markProblem(text, MachineLog::Warning);

    const int answer = queue.ask(message);
    return ((message.kind == MessageContent::Question) && (answer == 1)) ? 1 : 0;
}

bool
EmulatorMessages::confirmUnsupported(const ui_unsupported_hardware_t *items, int count, bool machineMissing)
{
    if (count <= 0)
        return true;

    MessageContent message;
    message.kind  = MessageContent::Question;
    message.title = tr("This machine has parts this version doesn't know");
    message.text  = tr("Its settings name hardware that %1 %2 can't emulate:").arg(QStringLiteral(EMU_DISPLAY_NAME), QStringLiteral(EMU_VERSION));

    /* Six in full; a longer list shows five and how many more */
    const int listed = count <= 6 ? count : 5;
    for (int i = 0; i < listed; ++i)
        message.items << QString::asprintf(plat_get_string(items[i].kind), items[i].name);
    if (count > listed)
        message.items << QString::asprintf(plat_get_string(STRING_UNSUPPORTED_OTHERS), count - listed);

    if (!machineMissing)
        message.note = tr("Starting it removes them from this machine's settings for good. Don't start it to keep the settings as they are, for a version that knows these parts.");
    else if (count > 1)
        message.note = tr("Starting it gives it another machine type, removes the other parts and rewrites its settings for good. Don't start it to keep the settings as they are, for a version that knows these parts.");
    else
        message.note = tr("Starting it gives it another machine type and rewrites its settings for good. Don't start it to keep the settings as they are, for a version that knows this machine.");

    message.choices = {
        { machineMissing ? tr("Change it and start") : tr("Remove them and start"), false, true },
        { tr("Don't start") }
    };
    message.defaultChoice = 1;
    message.escapeChoice  = 1;
    return queue.ask(message) == 0;
}

void
EmulatorMessages::wait(const QString &text, int total, int (*poll)(void *arg), void *arg)
{
    auto state = std::make_shared<WaitState>();

    /* The GUI thread shows the wait and keeps its progress, by a timer
       that ends once the asking thread is done */
    const auto follow = [this, state, text, total] {
        auto *timer = new QTimer(this);
        auto  shown = std::make_shared<QPointer<Message>>();
        auto  since = std::make_shared<QElapsedTimer>();
        since->start();
        connect(timer, &QTimer::timeout, this, [this, timer, state, shown, since, text, total] {
            if (state->finished) {
                if (*shown)
                    queue.dismiss(*shown);
                timer->deleteLater();
                return;
            }
            if (!*shown && (since->elapsed() >= waitGrace)) {
                MessageContent message;
                message.kind  = MessageContent::Wait;
                message.title = text;
                message.text  = tr("This can't be stopped part-way; it carries on until it is done.");
                *shown        = queue.show(message);
            }
            if (*shown && (total > 0)) {
                const qreal fraction = qBound(0.0, qreal(state->done) / total, 1.0);
                (*shown)->setProgress(fraction, tr("%1%").arg(qRound(fraction * 100)));
            }
        });
        timer->start(50);
    };

    const bool onGui = QThread::currentThread() == thread();
    if (onGui)
        follow();
    else
        QMetaObject::invokeMethod(this, follow, Qt::QueuedConnection);

    int done;
    while ((done = poll(arg)) < total) {
        state->done = done;
        if (onGui) {
            /* Drawn, but no clicks or keys: they would reach half-done work */
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            QThread::msleep(16);
        } else
            QThread::msleep(50);
    }
    state->finished = true;
}

void
EmulatorMessages::noRoms()
{
    MessageContent message;
    message.kind    = MessageContent::Error;
    message.title   = tr("%1 can't find its ROMs").arg(QStringLiteral(EMU_DISPLAY_NAME));
    message.text    = tr("The ROM images hold the machines' own firmware, so no machine starts without them. Download a ROM set and extract it into the \"roms\" folder.");
    message.details = QStringLiteral(EMU_ROMS_URL);
    message.choices = { { tr("Close") } };
    queue.ask(message);
}

EmulatorMessages::Arrival
EmulatorMessages::askArrival()
{
    MessageContent message;
    message.kind    = MessageContent::Question;
    message.title   = tr("Was this machine moved or copied?");
    message.text    = tr("Its folder changed. A copy gets new network addresses, so it and the original can share a network. Choose \"I copied it\" if you aren't sure.");
    message.choices = {
        { tr("I moved it") },
        { tr("I copied it") },
        { tr("Not now"), true }
    };
    message.defaultChoice = 1;
    message.escapeChoice  = 2;
    switch (queue.ask(message)) {
        case 0:
            return Arrival::Moved;
        case 1:
            return Arrival::Copied;
        default:
            return Arrival::Unknown;
    }
}

bool
EmulatorMessages::startUnfilteredCpu()
{
    MessageContent message;
    message.kind    = MessageContent::Question;
    message.title   = tr("Start a machine its board may not take?");
    message.text    = tr("Its CPU was chosen with the board's own list turned off. Its firmware or software may not work, and reports about it may be closed as invalid.");
    message.choices = {
        { tr("Don't start") },
        { tr("Start it"), false, true }
    };
    message.defaultChoice = 0;
    message.escapeChoice  = 0;
    return queue.ask(message) == 1;
}
