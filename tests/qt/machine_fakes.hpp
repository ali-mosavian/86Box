/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Fakes for the machine window's tests: frames painted in one
 *          color, input that keeps what it got, and a machine whose
 *          state the tests set and whose actions it records.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef MACHINE_FAKES_HPP
#define MACHINE_FAKES_HPP

#include "qt_quick_framesource.hpp"
#include "qt_quick_guestinput.hpp"
#include "qt_quick_machine.hpp"
#include "qt_quick_machinelog.hpp"
#include "qt_quick_messages.hpp"

#include <QKeyEvent>
#include <QStringList>

#include <memory>
#include <vector>

/* Frames drawn in one color each, as a monitor's blit would draw them */
class PaintedFrames : public FrameSource {
public:
    const uchar *draw(const QSize &size, QRgb color)
    {
        QImage &frame = backFrame(size);
        frame.fill(color);
        const uchar *bits = frame.constBits();
        publish();
        return bits;
    }

    QList<QSizeF> shownSizes;

protected:
    void shownSizeChanged(const QSizeF &size) override { shownSizes << size; }
};

/* Keeps what a screen passed on */
class RecordedInput : public GuestInput {
public:
    bool key(QKeyEvent *event) override
    {
        keys << event->key();
        return taking;
    }
    bool takesShortcut(QKeyEvent *) override { return taking; }
    bool pointer(const GuestPointer &event) override
    {
        pointers.push_back(event);
        return true;
    }
    void keyboardLost() override { lost++; }

    /* Whether keys are used, as by a running machine */
    bool                      taking = true;
    QList<int>                keys;
    std::vector<GuestPointer> pointers;
    int                       lost = 0;

    const GuestPointer *last(GuestPointer::Kind kind) const
    {
        for (auto it = pointers.rbegin(); it != pointers.rend(); ++it)
            if (it->kind == kind)
                return &*it;
        return nullptr;
    }
};

/* A machine the tests set up, which records what was asked of it as
   "action" or "action:argument" */
class FakeMachine : public Machine {
public:
    explicit FakeMachine(int screenCount = 1)
    {
        for (int i = 0; i < screenCount; i++) {
            frames.push_back(std::make_unique<PaintedFrames>());
            auto *screen = new MachineScreen(i, frames.back().get(), this);
            screen->setCard(i == 0 ? QStringLiteral("Tseng ET4000") : QStringLiteral("Hercules"));
            screens << screen;
        }
    }

    MachineScreen *screen(int index = 0) const { return qobject_cast<MachineScreen *>(screens.at(index)); }

    // What the tests change, then announce with the matching signal
    QString     machineName  = QStringLiteral("MS-DOS 6.22");
    bool        isSupervised = true;
    PauseReason reason       = NotPaused;
    int         percent      = 100;
    bool        forward      = false;
    bool        captured     = false;
    bool        full         = false;
    QVariantMap shortcuts    = {
        { QStringLiteral("release_mouse"), QStringLiteral("Ctrl End") },
        { QStringLiteral("fast_forward"),  QStringLiteral("Ctrl F12") }
    };
    bool             slow       = false;
    bool             barShown   = true;
    bool             strip      = true;
    bool             askRestart = true;
    bool             askTurnOff = true;
    CloseStep        step       = CloseAsks;
    CloseAction      action     = Ask;
    qreal            level      = 0.8;
    bool             isMuted    = false;
    QVariantList     composite;
    QStringList      calls;
    RecordedInput    recorded;
    Messages         shown;
    MachineLog       lines;
    QList<QObject *> screens;
    /* The device strip's model, if the test gives one */
    QObject *deviceList = nullptr;

    QString     name() const override { return machineName; }
    bool        supervised() const override { return isSupervised; }
    bool        paused() const override { return reason != NotPaused; }
    PauseReason pausedBy() const override { return reason; }
    bool        canPause() const override { return true; }
    int         speed() const override { return percent; }
    bool        fastForward() const override { return forward; }
    bool        canFastForward() const override { return true; }
    bool        mouseCaptured() const override { return captured; }
    bool        canCapture() const override { return true; }
    QString     releaseHint() const override { return tr("releases it"); }
    bool        fullScreen() const override { return full; }
    void        setFullScreen(bool on) override
    {
        calls << QStringLiteral("fullScreen:%1").arg(on);
        full = on;
        emit fullScreenChanged();
    }
    QList<QObject *> screenList() const override { return screens; }
    QObject         *devices() const override { return deviceList; }
    QVariantMap      keys() const override { return shortcuts; }
    GuestInput      *input() const override { return const_cast<RecordedInput *>(&recorded); }
    Messages        *messages() const override { return const_cast<Messages *>(&shown); }
    MachineLog      *log() const override { return const_cast<MachineLog *>(&lines); }
    bool             hasComposite() const override { return !composite.isEmpty(); }
    QVariantList     compositeColours() const override { return composite; }
    bool             muted() const override { return isMuted; }
    void             setMuted(bool on) override
    {
        record("muted", on);
        isMuted = on;
        emit soundChanged();
    }
    qreal       volume() const override { return level; }
    void        setVolume(qreal volume) override { level = volume; }
    PointerMode pointerMode() const override { return Mouse; }
    void        setPointerMode(PointerMode mode) override { record("pointerMode", mode); }
    bool        canMouse() const override { return true; }
    bool        canTablet() const override { return false; }
    TabletTool  tabletTool() const override { return Pen; }
    void        setTabletTool(TabletTool tool) override { record("tabletTool", tool); }
    bool        hasTabletTool() const override { return false; }
    bool        keysNeedCapture() const override { return false; }
    void        setKeysNeedCapture(bool on) override { record("keysNeedCapture", on); }
    bool        rightCtrlIsLeftAlt() const override { return false; }
    void        setRightCtrlIsLeftAlt(bool on) override { record("rightCtrlIsLeftAlt", on); }
    bool        mouseEveryFrame() const override { return false; }
    void        setMouseEveryFrame(bool on) override { record("mouseEveryFrame", on); }
    bool        slowCpu() const override { return slow; }
    void        setSlowCpu(bool on) override
    {
        record("slowCpu", on);
        slow = on;
        emit slowCpuChanged();
    }
    bool        canSlowCpu() const override { return true; }
    bool        tracing() const override { return false; }
    bool        canTrace() const override { return false; }
    PowerButton powerButton() const override { return PowerOff; }
    QStringList slotBuses() const override { return { QStringLiteral("ISA"), QStringLiteral("PCI") }; }
    bool        topBarShown() const override { return barShown; }
    void        setTopBarShown(bool on) override
    {
        barShown = on;
        emit barsChanged();
    }
    bool stripShown() const override { return strip; }
    void setStripShown(bool on) override
    {
        strip = on;
        emit barsChanged();
    }
    bool confirmRestart() const override { return askRestart; }
    void setConfirmRestart(bool ask) override
    {
        askRestart = ask;
        emit confirmChanged();
    }
    bool confirmTurnOff() const override { return askTurnOff; }
    void setConfirmTurnOff(bool ask) override
    {
        askTurnOff = ask;
        emit confirmChanged();
    }
    CloseAction closeAction() const override { return action; }

    void setPaused(bool on) override
    {
        record("paused", on);
        reason = on ? ByUser : NotPaused;
        emit runStateChanged();
    }
    void setFastForward(bool on) override
    {
        record("fastForward", on);
        forward = on;
        emit runStateChanged();
    }
    void      restart() override { record("restart"); }
    void      pressPowerButton() override { record("pressPowerButton"); }
    void      turnOff() override { record("turnOff"); }
    void      sendKeys(const QString &name) override { record("sendKeys", name); }
    void      typeClipboard() override { record("typeClipboard"); }
    void      sendNmi() override { record("sendNmi"); }
    void      releaseMouse() override { record("releaseMouse"); }
    void      setDialogOpen(bool open) override { record("dialogOpen", open); }
    void      setComposite(const QString &name, double value) override { record("composite", name + QLatin1Char('=') + QString::number(value)); }
    void      resetComposite() override { record("resetComposite"); }
    void      keepComposite() override { record("keepComposite"); }
    void      revertComposite() override { record("revertComposite"); }
    void      screenshot(bool raw, bool copy, int screen) override { record("screenshot", QStringLiteral("%1,%2,%3").arg(int(raw)).arg(int(copy)).arg(screen)); }
    void      copyPicture(const QString &file) override { record("copyPicture", file); }
    void      openScreenshotFolder() override { record("openScreenshotFolder"); }
    void      openPrinterFolder() override { record("openPrinterFolder"); }
    void      openMachineFolder() override { record("openMachineFolder"); }
    void      openLogFile() override { record("openLogFile"); }
    bool      hasLogFile() const override { return true; }
    void      setTracing(bool on) override { record("tracing", on); }
    void      openDocumentation() override { record("openDocumentation"); }
    CloseStep closeStep() const override { return step; }
    void      close(CloseAction how, bool remember) override { record("close", QStringLiteral("%1,%2").arg(int(how)).arg(int(remember))); }
    void      showLibrary() override { record("showLibrary"); }

    using Machine::fullScreenChanged;
    using Machine::runStateChanged;

private:
    void record(const char *what) { calls << QString::fromLatin1(what); }
    void record(const char *what, const QVariant &value) { calls << QString::fromLatin1(what) + QLatin1Char(':') + value.toString(); }

    std::vector<std::unique_ptr<PaintedFrames>> frames;
};

#endif
