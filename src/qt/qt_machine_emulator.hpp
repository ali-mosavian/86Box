/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMachine and EmulatorScreen, the running machine and its
 *          monitors for the Qt Quick machine window, over the emulator: its
 *          run control, settings, screenshots, log, messages and closing.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_EMULATOR_HPP
#define QT_MACHINE_EMULATOR_HPP

#include <QHash>
#include <QPointer>
#include <QTimer>

#include <array>
#include <atomic>

#include "qt_machine_frames.hpp"
#include "qt_machine_input.hpp"
#include "qt_machine_messages.hpp"
#include "qt_quick_machine.hpp"

class EmulatorMachine;

/* One of the emulator's monitors as its window shows it */
class EmulatorScreen final : public MachineScreen {
    Q_OBJECT

public:
    EmulatorScreen(int monitor, MonitorFrames *frames, EmulatorMachine *machine);

    void setShown(bool shown) override;
    void setFullScreen(bool fullScreen) override;
    void setMaximized(bool maximized) override;
    void setSmooth(bool smooth) override;
    void setShape(Shape shape) override;
    void setScale(int scale) override;
    void fitWindow() override;
    void setExactSize(int width, int height, bool locked) override;

    /* Reads its settings again from the emulator's */
    void refresh();
    /* The size the emulator wants its picture at, in pixels */
    void want(const QSize &pixels);
    /* Its refresh rate, once a second */
    void tick();

private:
    void place();

    EmulatorMachine *owner;
    QSize            wantedPixels;
};

class EmulatorMachine final : public Machine {
    Q_OBJECT

public:
    explicit EmulatorMachine(EmulatorMessages *messages, QObject *parent = nullptr);
    ~EmulatorMachine() override;

    QString          name() const override;
    bool             supervised() const override { return isSupervised; }
    bool             paused() const override;
    PauseReason      pausedBy() const override;
    bool             canPause() const override;
    int              speed() const override;
    bool             fastForward() const override;
    bool             canFastForward() const override;
    bool             mouseCaptured() const override;
    bool             canCapture() const override;
    QString          releaseHint() const override;
    bool             fullScreen() const override;
    void             setFullScreen(bool full) override;
    QList<QObject *> screenList() const override;
    QVariantMap      keys() const override;
    GuestInput      *input() const override;
    Messages        *messages() const override;
    MachineLog      *log() const override;
    bool             hasComposite() const override;
    QVariantList     compositeColours() const override;
    bool             muted() const override;
    void             setMuted(bool muted) override;
    qreal            volume() const override;
    void             setVolume(qreal volume) override;
    PointerMode      pointerMode() const override;
    void             setPointerMode(PointerMode mode) override;
    bool             canMouse() const override;
    bool             canTablet() const override;
    TabletTool       tabletTool() const override;
    void             setTabletTool(TabletTool tool) override;
    bool             hasTabletTool() const override;
    bool             keysNeedCapture() const override;
    void             setKeysNeedCapture(bool need) override;
    bool             rightCtrlIsLeftAlt() const override;
    void             setRightCtrlIsLeftAlt(bool on) override;
    bool             mouseEveryFrame() const override;
    void             setMouseEveryFrame(bool on) override;
    bool             slowCpu() const override;
    void             setSlowCpu(bool slow) override;
    bool             canSlowCpu() const override;
    bool             tracing() const override { return isTracing; }
    bool             canTrace() const override;
    PowerButton      powerButton() const override;
    QStringList      slotBuses() const override;
    bool             topBarShown() const override;
    void             setTopBarShown(bool shown) override;
    bool             stripShown() const override;
    void             setStripShown(bool shown) override;
    bool             confirmRestart() const override;
    void             setConfirmRestart(bool ask) override;
    bool             confirmTurnOff() const override;
    void             setConfirmTurnOff(bool ask) override;
    CloseAction      closeAction() const override;

    void      setPaused(bool paused) override;
    void      setFastForward(bool on) override;
    void      restart() override;
    void      pressPowerButton() override;
    void      turnOff() override;
    void      sendKeys(const QString &name) override;
    void      typeClipboard() override;
    void      sendNmi() override;
    void      releaseMouse() override;
    void      setDialogOpen(bool open) override;
    void      setComposite(const QString &name, double value) override;
    void      resetComposite() override;
    void      keepComposite() override;
    void      revertComposite() override;
    void      screenshot(bool raw, bool copy, int screen = 0) override;
    void      copyPicture(const QString &file) override;
    void      openScreenshotFolder() override;
    void      openPrinterFolder() override;
    void      openMachineFolder() override;
    void      openLogFile() override;
    bool      hasLogFile() const override;
    void      setTracing(bool on) override;
    void      openDocumentation() override;
    CloseStep closeStep() const override;
    void      close(CloseAction action, bool remember) override;
    void      showLibrary() override;

    QObject *devices() const override { return deviceModel; }
    /* The device strip's model, made by the strip */
    void setDevices(QObject *model);

    EmulatorInput *emulatorInput() { return &guestInput; }
    void           setSupervised(bool supervised);
    /* The frames of a monitor, for the blit thread; null for one that
       isn't there */
    MonitorFrames *frames(int monitor) const;

    // From the emulator's hooks
    void monitorAdded(int monitor);
    void monitorRemoved(int monitor);
    void resize(int width, int height, int monitor);
    void runStateUpdated();
    void speedUpdated();
    /* The machine was built again, as after a hard reset */
    void hardwareUpdated();
    /* The global settings were read again, such as the command keys */
    void preferencesUpdated();
    /* The machine turned itself off, with its state saved */
    void poweredOff();

    /* The screens' settings are the emulator's, shared: one changed, so
       all of them show it */
    void screenSettingsUpdated();

signals:
    /* Whether one of the window's dialogs is open, for the managers */
    void blockedChanged(bool blocked);
    /* The window should give way to the library */
    void libraryRequested();
    /* The machine is shutting down: its windows should note their places
       now */
    void shuttingDown();

private:
    EmulatorScreen *screen(int monitor) const;
    void            addScreen(int monitor);
    void            sendCombination(const QList<uint16_t> &codes);
    void            typeNext();
    void            saveSoon();
    void            savePicture(const QImage &picture, int screen, bool copy);
    void            storeCloseAction(CloseAction action);
    /* The window goes; the machine is taken care of */
    void leave();

    /* A screenshot asked of a screen's window: which screen, and whether
       it is copied */
    struct Asked {
        int  screen;
        bool copy;
    };

    EmulatorMessages                           *queue;
    EmulatorInput                               guestInput;
    MachineLog                                  lines;
    std::array<std::atomic<MonitorFrames *>, 2> monitorFrames {};
    QList<QObject *>                            shownScreens;
    QPointer<QObject>                           deviceModel;
    bool                                        isSupervised = false;
    bool                                        isTracing    = false;
    bool                                        wasFast      = false;
    QList<TypedKey>                             typing;
    QTimer                                      typist;
    QTimer                                      saver;
    QTimer                                      second;
    std::array<int, 5>                          keptComposite {};
    int                                         pictureTag = 0;
    QHash<int, Asked>                           pictures;
};

#endif
