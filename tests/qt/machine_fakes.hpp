/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Fakes for the machine window's tests: frames painted in one
 *          color, input that keeps what it got, screen effects kept in
 *          memory, and a machine whose state the tests set and whose
 *          actions it records.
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
#include "qt_quick_screeneffects.hpp"

#include <QFileInfo>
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

/* What the fakes were asked, as "action" or "action:argument" */
class Recorder {
public:
    explicit Recorder(QStringList &into)
        : calls(into)
    {
    }

protected:
    void record(const char *what) { calls << QString::fromLatin1(what); }
    void record(const char *what, const QVariant &value) { calls << QString::fromLatin1(what) + QLatin1Char(':') + value.toString(); }

    QStringList &calls;
};

class FakeMouse : public MachineMouse, Recorder {
public:
    explicit FakeMouse(QStringList &calls)
        : Recorder(calls)
    {
    }

    bool       isCaptured = false;
    bool       captured() const override { return isCaptured; }
    bool       canCapture() const override { return true; }
    QString    releaseHint() const override { return tr("releases it"); }
    Mode       mode() const override { return Mouse; }
    void       setMode(Mode mode) override { record("pointerMode", mode); }
    bool       canMouse() const override { return true; }
    bool       canTablet() const override { return false; }
    TabletTool tabletTool() const override { return Pen; }
    void       setTabletTool(TabletTool tool) override { record("tabletTool", tool); }
    bool       hasTabletTool() const override { return false; }
    bool       everyFrame() const override { return false; }
    void       setEveryFrame(bool on) override { record("mouseEveryFrame", on); }
    void       release() override { record("releaseMouse"); }
};

class FakeKeyboard : public MachineKeyboard, Recorder {
public:
    explicit FakeKeyboard(QStringList &calls)
        : Recorder(calls)
    {
    }

    bool needsCapture() const override { return false; }
    void setNeedsCapture(bool on) override { record("keysNeedCapture", on); }
    bool rightCtrlIsLeftAlt() const override { return false; }
    void setRightCtrlIsLeftAlt(bool on) override { record("rightCtrlIsLeftAlt", on); }
    void send(const QString &name) override { record("sendKeys", name); }
    void typeClipboard() override { record("typeClipboard"); }
};

class FakeComposite : public CompositeColours, Recorder {
public:
    explicit FakeComposite(QStringList &calls)
        : Recorder(calls)
    {
    }

    /* A knob the machine's monitor now has */
    void offer(const QVariantMap &knob)
    {
        knobs << knob;
        emit availableChanged();
        emit coloursChanged();
    }

    QVariantList knobs;
    bool         available() const override { return !knobs.isEmpty(); }
    QVariantList colours() const override { return knobs; }
    void         set(const QString &name, double value) override { record("composite", name + QLatin1Char('=') + QString::number(value)); }
    void         reset() override { record("resetComposite"); }
    void         keep() override { record("keepComposite"); }
    void         revert() override { record("revertComposite"); }
};

class FakeCloseFlow : public CloseFlow, Recorder {
public:
    explicit FakeCloseFlow(QStringList &calls)
        : Recorder(calls)
    {
    }

    Step   kept       = Asks;
    Action closing    = Ask;
    bool   askRestart  = true;
    bool   askTurnOff  = true;
    bool   askShutDown = true;
    Action action() const override { return closing; }
    bool   confirmRestart() const override { return askRestart; }
    void   setConfirmRestart(bool ask) override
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
    bool confirmShutDown() const override { return askShutDown; }
    Step step() const override { return kept; }
    void close(Action how, bool remember) override { record("close", QStringLiteral("%1,%2").arg(int(how)).arg(int(remember))); }
};

class FakeFiles : public MachineFiles, Recorder {
public:
    explicit FakeFiles(QStringList &calls)
        : Recorder(calls)
    {
    }

    void screenshot(bool raw, bool copy, int screen) override { record("screenshot", QStringLiteral("%1,%2,%3").arg(int(raw)).arg(int(copy)).arg(screen)); }
    void copyPicture(const QString &file) override { record("copyPicture", file); }
    void openScreenshotFolder() override { record("openScreenshotFolder"); }
    void openPrinterFolder() override { record("openPrinterFolder"); }
    void openMachineFolder() override { record("openMachineFolder"); }
    void openLogFile() override { record("openLogFile"); }
    bool hasLogFile() const override { return true; }
    void useScreenAsPicture() override { record("useScreenAsPicture"); }
    void useAsPicture(const QString &file) override { record("useAsPicture", file); }
    void undoPicture() override { record("undoPicture"); }
};

class FakeTools : public MachineTools, Recorder {
public:
    explicit FakeTools(QStringList &calls)
        : Recorder(calls)
    {
    }

    bool slow = false;
    bool slowCpu() const override { return slow; }
    void setSlowCpu(bool on) override
    {
        record("slowCpu", on);
        slow = on;
        emit slowCpuChanged();
    }
    bool        canSlowCpu() const override { return true; }
    bool        tracing() const override { return false; }
    void        setTracing(bool on) override { record("tracing", on); }
    bool        canTrace() const override { return false; }
    QStringList slotBuses() const override { return { QStringLiteral("ISA"), QStringLiteral("PCI") }; }
    void        sendNmi() override { record("sendNmi"); }

    /* Set before the window is made, as a build with them has them */
    VeriteDebug *veriteDebug = nullptr;
    VeriteDebug *verite() const override { return veriteDebug; }
};

/* The Vérité's developer options: a switch and a number on one form, a
   clock on the other */
class FakeVerite : public VeriteDebug, Recorder {
public:
    explicit FakeVerite(QStringList &calls)
        : Recorder(calls)
    {
    }

    QVariantList dynarecFields {
        QVariantMap { { "name", "chaining" }, { "text", "Direct block chaining" }, { "kind", "check" }, { "value", true }, { "standard", true } },
        QVariantMap { { "name", "blockLimit" }, { "text", "Maximum instructions per block" }, { "kind", "number" }, { "value", 32 }, { "standard", 64 }, { "from", 2 }, { "to", 64 }, { "decimals", 0 } },
    };
    QVariantList clockFields {
        QVariantMap { { "name", "system" }, { "text", "RISC clock (SClk)" }, { "kind", "number" }, { "value", 0.0 }, { "standard", 0.0 }, { "from", 0.0 }, { "to", 2000.0 }, { "decimals", 1 }, { "unit", "MHz" }, { "zeroText", "Guest PLL" } },
    };
    bool depth = false;

    QVariantList dynarec() const override { return dynarecFields; }
    QVariantList clocks() const override { return clockFields; }
    bool         multipassDepth() const override { return depth; }
    void         setMultipassDepth(bool allowed) override { record("multipassDepth", allowed); }
    void         setDynarec(const QVariantMap &values) override { record("dynarec", inWords(values)); }
    void         setClocks(const QVariantMap &values) override { record("clocks", inWords(values)); }
    void         logStatistics() override { record("logStatistics"); }

    /* "name=value" for each, by name */
    static QString inWords(const QVariantMap &values)
    {
        QStringList words;
        for (auto value = values.begin(); value != values.end(); ++value)
            words << value.key() + QLatin1Char('=') + value.value().toString();
        return words.join(QLatin1Char(','));
    }
};

/* A machine the tests set up, which records what was asked of it and of
   its parts as "action" or "action:argument" */
/* Screen effects kept in memory, with four presets in /effects */
class FakeEffectsStore : public ScreenEffectsStore {
public:
    /* The machine's own list, while it has one */
    Saved       stored;
    bool        ownList = true;
    QStringList every;
    bool        openGL      = true;
    bool        openGLAsked = false;
    int         saves       = 0;
    int         full        = 20;

    QList<EffectPreset> presets = {
        { QStringLiteral("/effects/crt/crt-geom.glslp"), QStringLiteral("crt-geom"), QStringLiteral("OpenGL"),
         { { QStringLiteral("CURVATURE"), QStringLiteral("Curvature"), 0, 1, 0.01, 0.1 },
            { QStringLiteral("SCANLINE"), QStringLiteral("Scanline strength"), 0, 1, 0.05, 0.3 } } },
        { QStringLiteral("/effects/crt/crt-royale.glslp"), QStringLiteral("crt-royale"), QStringLiteral("OpenGL"), {} },
        { QStringLiteral("/effects/scanlines/scanlines-sharp.glslp"), QStringLiteral("scanlines-sharp"), QStringLiteral("OpenGL"),
         { { QStringLiteral("STRENGTH"), QStringLiteral("Strength"), 0, 1, 0.1, 0.5 } } },
        { QStringLiteral("/effects/ntsc-composite.glslp"), QStringLiteral("ntsc-composite"), QStringLiteral("OpenGL"), {} },
    };

    static QString path(int index) { return FakeEffectsStore().presets.at(index).path; }

    Saved load(bool *own) override
    {
        *own = ownList;
        if (ownList)
            return stored;
        Saved shared;
        for (const QString &each : every)
            shared.effects.append({ each, true, {} });
        return shared;
    }
    void save(const Saved &saved) override
    {
        stored  = saved;
        ownList = true;
        saves++;
    }
    QStringList everyMachine() override { return every; }
    void        setEveryMachine(const QStringList &presets_) override { every = presets_; }
    int         most() const override { return full; }

    EffectPreset describe(const QString &file) override
    {
        for (const EffectPreset &each : presets)
            if (each.path == file)
                return each;
        return { file, QFileInfo(file).completeBaseName(), QStringLiteral("OpenGL"), {} };
    }
    QList<EffectPreset> found() override
    {
        QList<EffectPreset> bare = presets;
        for (EffectPreset &each : bare)
            each.settings.clear();
        return bare;
    }
    QString folder() const override { return QStringLiteral("/effects"); }
    bool    draws(const QString &method) const override { return (method != QLatin1String("OpenGL")) || openGL; }
    void    drawWithOpenGL() override { openGLAsked = true; }
};

class FakeMachine : public Machine, Recorder {
public:
    explicit FakeMachine(int screenCount = 1)
        : Recorder(calls)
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
    // The documentation the build names, or none
    QString     docs;
    // Whether the build checks for updates
    bool        checks       = true;
    PowerButton button       = PowerOff;
    bool        isSupervised = true;
    PauseReason reason       = NotPaused;
    int         percent      = 100;
    bool        forward      = false;
    bool        full         = false;
    QVariantMap shortcuts    = {
        { QStringLiteral("release_mouse"), QStringLiteral("Ctrl End") },
        { QStringLiteral("fast_forward"),  QStringLiteral("Ctrl F12") }
    };
    /* The same keys in Qt's portable text */
    QVariantMap      sequences;
    bool             barShown = true;
    bool             strip    = true;
    qreal            level    = 0.8;
    bool             isMuted  = false;
    QStringList      calls;
    RecordedInput    recorded;
    FakeMouse        pointer { calls };
    FakeKeyboard     keys_ { calls };
    FakeComposite    colours { calls };
    FakeCloseFlow    closeFlow { calls };
    FakeFiles        saved { calls };
    FakeTools        toolbox { calls };
    Messages         shown;
    MachineLog       lines;
    FakeEffectsStore effectStore;
    ScreenEffects    screenEffects { &effectStore };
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
    bool        fullScreen() const override { return full; }
    void        setFullScreen(bool on) override
    {
        calls << QStringLiteral("fullScreen:%1").arg(on);
        full = on;
        emit fullScreenChanged();
    }
    QList<QObject *>  screenList() const override { return screens; }
    QObject          *devices() const override { return deviceList; }
    ScreenEffects    *effects() const override { return const_cast<ScreenEffects *>(&screenEffects); }
    QVariantMap       keys() const override { return shortcuts; }
    QVariantMap       keySequences() const override { return sequences; }
    PowerButton       powerButton() const override { return button; }
    GuestInput       *input() const override { return const_cast<RecordedInput *>(&recorded); }
    MachineMouse     *mouse() const override { return const_cast<FakeMouse *>(&pointer); }
    MachineKeyboard  *keyboard() const override { return const_cast<FakeKeyboard *>(&keys_); }
    CompositeColours *composite() const override { return const_cast<FakeComposite *>(&colours); }
    CloseFlow        *closing() const override { return const_cast<FakeCloseFlow *>(&closeFlow); }
    MachineFiles     *files() const override { return const_cast<FakeFiles *>(&saved); }
    MachineTools     *tools() const override { return const_cast<FakeTools *>(&toolbox); }
    Messages         *messages() const override { return const_cast<Messages *>(&shown); }
    MachineLog       *log() const override { return const_cast<MachineLog *>(&lines); }
    bool              muted() const override { return isMuted; }
    void              setMuted(bool on) override
    {
        record("muted", on);
        isMuted = on;
        emit soundChanged();
    }
    qreal volume() const override { return level; }
    void  setVolume(qreal volume) override { level = volume; }
    bool  topBarShown() const override { return barShown; }
    void  setTopBarShown(bool on) override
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
    void pressResetButton() override { record("restart"); }
    void pressPowerButton() override { record("pressPowerButton"); }
    void turnOff() override { record("turnOff"); }
    void setDialogOpen(bool open) override { record("dialogOpen", open); }
    void showLibrary() override { record("showLibrary"); }
    QString documentationUrl() const override { return docs; }
    void    openDocumentation() override { record("openDocumentation"); }
    bool    checksForUpdates() const override { return checks; }

    using Machine::fullScreenChanged;
    using Machine::runStateChanged;

private:
    std::vector<std::unique_ptr<PaintedFrames>> frames;
};

#endif
