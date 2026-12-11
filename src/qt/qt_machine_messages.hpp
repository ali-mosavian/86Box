/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMessages, the emulator's message boxes, questions and
 *          waits as the Qt Quick UI shows them: what each says and offers,
 *          and the thread that asks waiting for its answer. The machine
 *          window shows them, or a window of their own while it is not
 *          there.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_MESSAGES_HPP
#define QT_MACHINE_MESSAGES_HPP

#include <QObject>

#include "qt_quick_machinelog.hpp"
#include <functional>

#include "qt_quick_messages.hpp"

extern "C" {
#include <86box/ui.h>
}

class EmulatorMessages final : public QObject {
    Q_OBJECT

public:
    explicit EmulatorMessages(QObject *parent = nullptr);

    Messages *messages() { return &queue; }

    /* What the messages name: the machine, and whether the library runs
       it, so a fatal error can go back there */
    void setMachine(const QString &name, bool supervised);
    /* How the machine starts again after a fatal error, which offers it.
       keepsProcess: whether the new start keeps the process, so a library
       that runs the machine still follows it; when it doesn't, a machine
       the library runs isn't offered it. */
    void setRestart(std::function<void()> restart, bool keepsProcess);
    /* The log errors and warnings are marked in */
    void setLog(MachineLog *log);

    /* A message box by the emulator's MBX_* flags; for a Yes or No
       question, 1 for Yes. Any thread; a question waits for its answer. */
    int box(int flags, const QString &header, const QString &text);
    /* What the user chose for a machine with parts this version lacks */
    enum class StartAnswer {
        /* Start without them */
        Start,
        /* Open its hardware first, without them */
        ChangeHardware,
        DontStart,
    };
    /* Asks whether to start without the hardware this version lacks */
    StartAnswer confirmUnsupported(const ui_unsupported_hardware_t *items, int count, bool machineMissing);
    /* Shows a wait until poll() reaches total. Any thread; on the GUI
       thread it keeps the window drawn but takes no input meanwhile. */
    void wait(const QString &message, int total, int (*poll)(void *arg), void *arg);

    /* What a message box by these flags says and offers */
    MessageContent content(int flags, const QString &header, const QString &text) const;
    /* What a wait titled so says */
    static MessageContent waitContent(const QString &title);
    /* How far a wait is, done of total in elapsed milliseconds, and how
       long is left once that can be told */
    static void showProgress(Message *wait, int done, int total, qint64 elapsed);

    // Before the machine starts
    /* How the machine came to the folder it is in now */
    enum class Arrival {
        Moved,
        Copied,
        /* The user didn't say */
        Unknown,
    };
    /* There is no ROM set, so no machine can start */
    void noRoms();
    /* Asks how the machine came to its new folder, for its network cards */
    Arrival askArrival();
    /* Whether to start a machine whose CPU isn't one its board takes */
    bool startUnfilteredCpu();
    /* Whether to start a machine the WinBox manager runs, which is no
       longer supported */
    bool startUnderWinBox();

private:
    Messages queue;
    QString  machineName;
    bool     supervised = false;
    /* Starts the machine again; see setRestart() */
    std::function<void()> restart;
    bool                  restartKeepsProcess = false;
    /* Set before the emulator's threads run */
    MachineLog *log = nullptr;
};

#endif
