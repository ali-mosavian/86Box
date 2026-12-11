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
 *          run control, screens, sound and window settings, with its parts
 *          (mouse, keyboard, composite colours, closing, files, tools and
 *          the picture it takes for the Library) each in a class of its
 *          own.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_EMULATOR_HPP
#define QT_MACHINE_EMULATOR_HPP

#include <QPointer>
#include <QTimer>

#include <array>
#include <atomic>

#include "qt_machine_closing.hpp"
#include "qt_machine_composite.hpp"
#include "qt_machine_effects.hpp"
#include "qt_machine_files.hpp"
#include "qt_machine_frames.hpp"
#include "qt_machine_input.hpp"
#include "qt_machine_keyboard.hpp"
#include "qt_machine_messages.hpp"
#include "qt_machine_mouse.hpp"
#include "qt_machine_picturetaker.hpp"
#include "qt_machine_tools.hpp"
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
    QRect keptPlace() const override;
    void  keepPlace(const QRect &place) override;

    /* Reads its settings again from the emulator's */
    void refresh();
    /* The size the emulator wants its picture at, in pixels */
    void want(const QSize &pixels);
    /* Its refresh rate, once a second */
    void tick();

protected:
    void scaleTo(int scale) override;
    void fitToWindow() override;
    void sizeExactly(int width, int height, bool locked) override;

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

    QString           name() const override;
    bool              supervised() const override { return isSupervised; }
    bool              paused() const override;
    PauseReason       pausedBy() const override;
    bool              canPause() const override;
    int               speed() const override;
    bool              fastForward() const override;
    bool              canFastForward() const override;
    bool              fullScreen() const override;
    void              setFullScreen(bool full) override;
    QList<QObject *>  screenList() const override;
    QVariantMap       keys() const override;
    QVariantMap       keySequences() const override;
    PowerButton       powerButton() const override;
    bool              muted() const override;
    void              setMuted(bool muted) override;
    qreal             volume() const override;
    void              setVolume(qreal volume) override;
    bool              topBarShown() const override;
    void              setTopBarShown(bool shown) override;
    bool              stripShown() const override;
    void              setStripShown(bool shown) override;
    GuestInput       *input() const override { return guestInput; }
    MachineMouse     *mouse() const override { return mouseParts; }
    MachineKeyboard  *keyboard() const override { return keyboardParts; }
    CompositeColours *composite() const override { return compositeParts; }
    ScreenEffects    *effects() const override { return effectParts; }
    CloseFlow        *closing() const override { return closingParts; }
    MachineFiles     *files() const override { return fileParts; }
    MachineTools     *tools() const override { return toolParts; }
    Messages         *messages() const override;
    MachineLog       *log() const override { return lines; }

    void setPaused(bool paused) override;
    void setFastForward(bool on) override;
    void pressResetButton() override;
    void pressPowerButton() override;
    void turnOff() override;
    void setDialogOpen(bool open) override;
    void showLibrary() override;
    QString documentationUrl() const override;
    void    openDocumentation() override;
    bool    checksForUpdates() const override;

    QObject *devices() const override { return deviceModel; }
    /* The device strip's model, made by the strip */
    void setDevices(QObject *model);

    EmulatorInput     *emulatorInput() { return guestInput; }
    EmulatorCloseFlow *closeFlow() { return closingParts; }
    void               setSupervised(bool supervised);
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

private:
    EmulatorScreen *screen(int monitor) const;
    void            addScreen(int monitor);
    void            saveSoon();

    EmulatorMessages                           *queue;
    EmulatorInput                              *guestInput;
    MachineLog                                 *lines;
    EmulatorMouse                              *mouseParts;
    EmulatorKeyboard                           *keyboardParts;
    EmulatorComposite                          *compositeParts;
    EmulatorEffectsStore                        effectStore;
    ScreenEffects                              *effectParts;
    EmulatorCloseFlow                          *closingParts;
    EmulatorFiles                              *fileParts;
    EmulatorTools                              *toolParts;
    PictureTaker                               *pictureTaker = nullptr;
    std::array<std::atomic<MonitorFrames *>, 2> monitorFrames {};
    QList<QObject *>                            shownScreens;
    QPointer<QObject>                           deviceModel;
    bool                                        isSupervised = false;
    bool                                        wasFast      = false;
    QTimer                                      saver;
    QTimer                                      second;
};

#endif
