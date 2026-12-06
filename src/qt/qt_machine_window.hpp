/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineWindowHost, the machine process's Qt Quick side: it takes
 *          the emulator's hooks, shows the messages in a window of their
 *          own until the machine's window is open, then opens that window
 *          over the running machine and keeps its place.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_WINDOW_HPP
#define QT_MACHINE_WINDOW_HPP

#include <QObject>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQuickWindow>

#include <atomic>
#include <functional>
#include <memory>

#include "qt_machine_emulator.hpp"
#include "qt_machine_host.hpp"
#include "qt_machine_messages.hpp"
#include "qt_quick_machinescene.hpp"

class MachineWindowHost final : public QObject, public MachineHost {
    Q_OBJECT

public:
    explicit MachineWindowHost(QObject *parent = nullptr);
    ~MachineWindowHost() override;

    /* Whether the machine's window can be the Qt Quick one on this
       platform: where its keys and mouse are taken */
    static bool supported();
    /* How its windows draw, by the machine's renderer settings as they are
       now: once, before the process's first Qt Quick window */
    static void prepareGraphics();

    /* For the questions asked before the machine runs */
    EmulatorMessages *messages() { return &scene.messages; }

    /* Opens the machine's window, before the machine is first reset.
       Returns false when it can't be loaded. */
    bool open();
    /* The machine, once the window is open */
    EmulatorMachine *machine() const { return scene.machine.get(); }
    /* Gets WindowBlocked and WindowUnblocked as the window's dialogs open
       and close: the managers' event filters go on it */
    QObject *managerEvents() { return &blockedEvents; }
    /* Where the status bar hooks go from now on; null for none */
    void setStrip(StripSink *strip);
    /* Another process changed the global settings, which were read again */
    void applyGlobalSettings();

    /* What a save in the Hardware or Preferences window changed */
    enum class Saved {
        MachineSettings,
        GlobalSettings,
    };
    /* The Hardware or Preferences window saved: the managers hear of it,
       and the window follows changed global settings */
    void settingsSaved(Saved what);

    // MachineHost
    int        box(int flags, const QString &header, const QString &text) override;
    bool       confirmUnsupported(const ui_unsupported_hardware_t *items, int count, bool machineMissing) override;
    void       wait(const QString &message, int total, int (*poll)(void *arg), void *arg) override;
    void       blit(int x, int y, int width, int height, int monitor) override;
    void       resize(int width, int height, int monitor) override;
    void       monitorAdded(int monitor) override;
    void       monitorRemoved(int monitor) override;
    void       captureMouse(bool on) override;
    void       runStateChanged() override;
    void       speedChanged() override;
    void       hardResetCompleted() override;
    void       poweredOff() override;
    WId        windowId() const override;
    StripSink *strip() override;

signals:
    /* The machine paused or carried on, for the managers */
    void pausedChanged(bool paused);
    /* This machine's settings were saved, for the managers */
    void configurationChanged();
    /* The global settings were saved here, for the managers */
    void globalConfigurationChanged();

private:
    /* Runs it on the GUI thread, now when already there */
    void onGui(std::function<void()> work);
    /* The messages' own window, while the machine's isn't shown */
    void showMessagesAlone();
    void placeWindow();
    void keepPlace();
    /* Where the frames go: to the window, or to the VNC server when that is
       the renderer */
    void applyRenderer();
    /* Keys such as Alt+Tab go to the machine where the app says */
    void applySystemKeys();
    /* A new output or system reopens the sound */
    void applySoundOutput();
    /* Full screen and the captured mouse, once the first picture is there */
    void startAtFirstPicture();

    /* For the blit thread, which may draw before the window is open */
    std::atomic<EmulatorMachine *> live { nullptr };
    QPointer<QQuickWindow>         window;
    QPointer<QQuickWindow>         messageWindow;
    QObject                        blockedEvents;
    std::atomic<StripSink *>       stripSink;
    /* The FFmpeg the video input runs with */
    QByteArray videoInputFfmpeg;
    /* The sound's system and output it plays through */
    QByteArray soundOutput;
    /* Whether the frames go to the VNC server */
    bool vncServing = false;
    /* Last, so it goes first: the windows, then the machine and its
       messages, before the members above */
    MachineScene<EmulatorMachine, EmulatorMessages> scene;
};

#endif
