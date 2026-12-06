/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Machine and MachineScreen, the running machine as its window
 *          shows it: its state, its screens, how they are shown, and what
 *          the user can do to it. The app implements them over the
 *          emulator; the tests on fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINE_HPP
#define QT_QUICK_MACHINE_HPP

#include <QObject>
#include <QSize>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "qt_quick_framesource.hpp"
#include "qt_quick_guestinput.hpp"
#include "qt_quick_machinelog.hpp"
#include "qt_quick_messages.hpp"
#include "qt_quick_screenfit.hpp"

/* One of the machine's monitors: its frames, and how its window shows them.
   The first one is in the machine's window, the others each in their own. */
class MachineScreen : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its screens")

    Q_PROPERTY(int index READ index CONSTANT)
    /* The video card that draws it */
    Q_PROPERTY(QString card READ card NOTIFY cardChanged)
    Q_PROPERTY(FrameSource *frames READ frames CONSTANT)
    /* The guest's picture size, in its own pixels */
    Q_PROPERTY(QSize size READ size NOTIFY sizeChanged)
    /* The size its window's screen area should have, in the window's
       pixels, while the window is not one the user sizes */
    Q_PROPERTY(QSize wantedSize READ wantedSize NOTIFY wantedSizeChanged)
    /* How the picture fills the screen area, for GuestScreen */
    Q_PROPERTY(ScreenFit::Fill fill READ fill NOTIFY placingChanged)
    Q_PROPERTY(qreal ratio READ ratio NOTIFY placingChanged)
    Q_PROPERTY(int snap READ snap NOTIFY placingChanged)

    // How the user wants it shown
    Q_PROPERTY(Sizing sizing READ sizing NOTIFY sizingChanged)
    /* 0 is 0.5x, 1 is 1x, then 1.5x, 2x, 3x up to 8x at 9 */
    Q_PROPERTY(int scale READ scale NOTIFY sizingChanged)
    Q_PROPERTY(QSize exactSize READ exactSize NOTIFY sizingChanged)
    /* Whether the user may size the window: not while it hugs the picture */
    Q_PROPERTY(bool resizable READ resizable NOTIFY sizingChanged)
    Q_PROPERTY(bool smooth READ smooth WRITE setSmooth NOTIFY pictureChanged)
    Q_PROPERTY(Shape shape READ shape WRITE setShape NOTIFY pictureChanged)
    /* The monitor's own shape in words, such as "5:4", or empty when the
       card doesn't say */
    Q_PROPERTY(QString monitorShape READ monitorShape NOTIFY pictureChanged)
    /* Its refresh rate in words, such as "50 Hz", or "Monitor asleep" while
       the machine blanks it */
    Q_PROPERTY(QString rate READ rate NOTIFY rateChanged)
    /* Whether its window is open; the first screen's always is */
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY shownChanged)
    /* Whether its window fills the display, or is maximised: the stretch
       mode for full screen applies then */
    Q_PROPERTY(bool fullScreen READ fullScreen WRITE setFullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(bool maximized READ maximized WRITE setMaximized NOTIFY maximizedChanged)

public:
    enum Sizing {
        /* The user sizes the window; the picture fits it */
        FitWindow,
        /* The window hugs the picture at a scale */
        Scaled,
        /* The picture is drawn at an exact size */
        Exact,
    };
    Q_ENUM(Sizing)

    enum Shape {
        /* 4:3, like a tube monitor */
        Tube,
        /* The machine's own monitor shape */
        Monitor,
        /* As the machine draws it */
        AsDrawn,
    };
    Q_ENUM(Shape)

    explicit MachineScreen(int index, FrameSource *frames, QObject *parent = nullptr);

    int             index() const { return number; }
    QString         card() const { return cardName; }
    FrameSource    *frames() const { return source; }
    QSize           size() const { return source ? source->size() : QSize(); }
    QSize           wantedSize() const { return wanted; }
    ScreenFit::Fill fill() const { return fillMode; }
    qreal           ratio() const { return shapeRatio; }
    int             snap() const { return snapPixels; }
    QString         rate() const { return rateText; }
    bool            shown() const { return isShown; }
    bool            fullScreen() const { return isFullScreen; }
    bool            maximized() const { return isMaximized; }
    virtual void    setShown(bool shown);
    virtual void    setFullScreen(bool fullScreen);
    virtual void    setMaximized(bool maximized);
    Sizing          sizing() const { return sizingMode; }
    int             scale() const { return scaleStep; }
    QSize           exactSize() const { return exact; }
    bool            resizable() const { return isResizable; }
    bool            smooth() const { return isSmooth; }
    Shape           shape() const { return shapeMode; }
    QString         monitorShape() const { return monitorShapeText; }
    /* These only keep what they are given; the app applies it too */
    virtual void             setSmooth(bool smooth);
    virtual void             setShape(Shape shape);
    Q_INVOKABLE virtual void setScale(int scale);
    Q_INVOKABLE virtual void fitWindow();
    /* Draws the picture at an exact size; locked, the window can't be
       sized either */
    Q_INVOKABLE virtual void setExactSize(int width, int height, bool locked);

    /* For the implementation */
    void setCard(const QString &card);
    void setWantedSize(const QSize &size);
    void setPlacing(ScreenFit::Fill fill, qreal ratio, int snap);
    void setRate(const QString &rate);
    void showSizing(Sizing sizing, int scale, const QSize &exactSize, bool resizable);
    void showPicture(bool smooth, Shape shape, const QString &monitorShape);

signals:
    void cardChanged();
    void sizeChanged();
    void wantedSizeChanged();
    void placingChanged();
    void sizingChanged();
    void pictureChanged();
    void rateChanged();
    void shownChanged();
    void fullScreenChanged();
    void maximizedChanged();
    /* Its window should come to the front, or move beside the first one */
    void raiseRequested();
    void besideRequested();
    /* Its window's screen area should be this large, once, in the window's
       pixels: a size the user may change after, such as an exact size that
       isn't locked */
    void windowSizeRequested(const QSize &size);

private:
    int             number;
    FrameSource    *source;
    QString         cardName;
    QSize           wanted;
    ScreenFit::Fill fillMode   = ScreenFit::Stretch;
    qreal           shapeRatio = 0;
    int             snapPixels = 0;
    QString         rateText;
    bool            isShown      = false;
    bool            isFullScreen = false;
    bool            isMaximized  = false;
    Sizing          sizingMode   = FitWindow;
    int             scaleStep    = 1;
    QSize           exact;
    bool            isResizable = true;
    bool            isSmooth    = false;
    Shape           shapeMode   = Tube;
    QString         monitorShapeText;
};

/* The running machine. Each setting is a property; each action an
   invokable. The app keeps them in the emulator's settings. */
class Machine : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its machine")

    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    /* Whether the library runs it, so it can go back there, and its window
       can close while it carries on */
    Q_PROPERTY(bool supervised READ supervised NOTIFY supervisedChanged)

    // State
    Q_PROPERTY(bool paused READ paused NOTIFY runStateChanged)
    Q_PROPERTY(PauseReason pausedBy READ pausedBy NOTIFY runStateChanged)
    /* While paused ByDialog: what is open on top in words, such as "the
       Hardware page", or empty when that isn't known */
    Q_PROPERTY(QString onTop READ onTop NOTIFY runStateChanged)
    Q_PROPERTY(bool canPause READ canPause NOTIFY runStateChanged)
    /* Speed in percent of the real machine's, or -1 before it is measured */
    Q_PROPERTY(int speed READ speed NOTIFY speedChanged)
    Q_PROPERTY(bool fastForward READ fastForward NOTIFY runStateChanged)
    Q_PROPERTY(bool canFastForward READ canFastForward NOTIFY runStateChanged)
    Q_PROPERTY(bool mouseCaptured READ mouseCaptured NOTIFY mouseCapturedChanged)
    /* Whether the pointer or the keys can be captured at all */
    Q_PROPERTY(bool canCapture READ canCapture NOTIFY hardwareChanged)
    /* What follows the keys that release the mouse, in words: "releases
       it", or with a mouse button that does too, "or the middle button
       releases it" */
    Q_PROPERTY(QString releaseHint READ releaseHint NOTIFY hardwareChanged)
    Q_PROPERTY(bool fullScreen READ fullScreen WRITE setFullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(QList<QObject *> screens READ screenList NOTIFY screensChanged)
    /* Keys of the app's commands by name, as shown, such as { pause: "Ctrl
       Shift P" }; a command without keys is missing */
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY keysChanged)
    /* The key combinations the user can send: { name, text } */
    Q_PROPERTY(QVariantList keyCombinations READ keyCombinations CONSTANT)

    // Parts
    Q_PROPERTY(GuestInput *input READ input CONSTANT)
    Q_PROPERTY(Messages *messages READ messages CONSTANT)
    Q_PROPERTY(MachineLog *log READ log CONSTANT)
    /* The device strip's model, or null while there is none */
    Q_PROPERTY(QObject *devices READ devices NOTIFY devicesChanged)

    // Composite colours, for a CGA card on a composite monitor
    Q_PROPERTY(bool hasComposite READ hasComposite NOTIFY hardwareChanged)
    /* For the composite colours: { name, text, from, to, value, standard }
       each, standard the value a real monitor starts at */
    Q_PROPERTY(QVariantList compositeColours READ compositeColours NOTIFY compositeChanged)

    // Sound
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY soundChanged)
    /* From 0 to 1 */
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY soundChanged)

    // Mouse and keyboard
    Q_PROPERTY(PointerMode pointerMode READ pointerMode WRITE setPointerMode NOTIFY inputChanged)
    Q_PROPERTY(bool canMouse READ canMouse NOTIFY hardwareChanged)
    Q_PROPERTY(bool canTablet READ canTablet NOTIFY hardwareChanged)
    Q_PROPERTY(TabletTool tabletTool READ tabletTool WRITE setTabletTool NOTIFY inputChanged)
    Q_PROPERTY(bool hasTabletTool READ hasTabletTool NOTIFY hardwareChanged)
    Q_PROPERTY(bool keysNeedCapture READ keysNeedCapture WRITE setKeysNeedCapture NOTIFY inputChanged)
    Q_PROPERTY(bool rightCtrlIsLeftAlt READ rightCtrlIsLeftAlt WRITE setRightCtrlIsLeftAlt NOTIFY inputChanged)
    Q_PROPERTY(bool mouseEveryFrame READ mouseEveryFrame WRITE setMouseEveryFrame NOTIFY inputChanged)

    // Speed and tools
    Q_PROPERTY(bool slowCpu READ slowCpu WRITE setSlowCpu NOTIFY slowCpuChanged)
    Q_PROPERTY(bool canSlowCpu READ canSlowCpu NOTIFY hardwareChanged)
    Q_PROPERTY(bool tracing READ tracing NOTIFY tracingChanged)
    Q_PROPERTY(bool canTrace READ canTrace CONSTANT)
    Q_PROPERTY(PowerButton powerButton READ powerButton NOTIFY hardwareChanged)
    /* The buses whose slots can be listed, such as "PCI" */
    Q_PROPERTY(QStringList slotBuses READ slotBuses NOTIFY hardwareChanged)

    // The window
    Q_PROPERTY(bool topBarShown READ topBarShown WRITE setTopBarShown NOTIFY barsChanged)
    Q_PROPERTY(bool stripShown READ stripShown WRITE setStripShown NOTIFY barsChanged)
    /* Whether to ask before a restart or turning it off, or before closing
       when nothing else asks */
    Q_PROPERTY(bool confirmRestart READ confirmRestart WRITE setConfirmRestart NOTIFY confirmChanged)
    Q_PROPERTY(bool confirmTurnOff READ confirmTurnOff WRITE setConfirmTurnOff NOTIFY confirmChanged)
    /* What closing the window does, or Ask */
    Q_PROPERTY(CloseAction closeAction READ closeAction NOTIFY closeActionChanged)

public:
    enum PauseReason {
        NotPaused,
        /* Paused by hand; it stays paused */
        ByUser,
        /* The app went to the background, as the preferences ask */
        InBackground,
        /* A dialog or page of the app is on top */
        ByDialog,
        /* The emulator holds it, such as while a message is open */
        ByEmulator,
    };
    Q_ENUM(PauseReason)

    enum PointerMode {
        Mouse,
        Tablet,
        /* A tablet, with the pointer a crosshair */
        TabletCross,
    };
    Q_ENUM(PointerMode)

    enum TabletTool {
        Pen,
        Puck,
    };
    Q_ENUM(TabletTool)

    enum PowerButton {
        /* The machine has no power button the emulator can press */
        NoPowerButton,
        PowerOff,
        /* The button suspends the machine */
        Suspend,
    };
    Q_ENUM(PowerButton)

    enum CloseAction {
        Ask,
        KeepRunning,
        PauseIt,
        ShutDown,
    };
    Q_ENUM(CloseAction)

    /* What closing the window needs first */
    enum CloseStep {
        /* The machine holds the mouse and keys: they must be freed first */
        CloseRefused,
        /* Ask what should happen to the machine */
        CloseAsks,
        /* Ask whether to shut it down, as nothing can keep it running */
        CloseConfirms,
        /* Do closeAction at once */
        CloseNow,
    };
    Q_ENUM(CloseStep)

    explicit Machine(QObject *parent = nullptr);

    virtual QString          name() const       = 0;
    virtual bool             supervised() const = 0;
    virtual bool             paused() const     = 0;
    virtual PauseReason      pausedBy() const   = 0;
    virtual QString          onTop() const { return {}; }
    virtual bool             canPause() const         = 0;
    virtual int              speed() const            = 0;
    virtual bool             fastForward() const      = 0;
    virtual bool             canFastForward() const   = 0;
    virtual bool             mouseCaptured() const    = 0;
    virtual bool             canCapture() const       = 0;
    virtual QString          releaseHint() const      = 0;
    virtual bool             fullScreen() const       = 0;
    virtual void             setFullScreen(bool full) = 0;
    virtual QList<QObject *> screenList() const       = 0;
    virtual QVariantMap      keys() const             = 0;
    QVariantList             keyCombinations() const;
    virtual GuestInput      *input() const    = 0;
    virtual Messages        *messages() const = 0;
    virtual MachineLog      *log() const      = 0;
    virtual QObject         *devices() const { return nullptr; }
    virtual bool             hasComposite() const             = 0;
    virtual QVariantList     compositeColours() const         = 0;
    virtual bool             muted() const                    = 0;
    virtual void             setMuted(bool muted)             = 0;
    virtual qreal            volume() const                   = 0;
    virtual void             setVolume(qreal volume)          = 0;
    virtual PointerMode      pointerMode() const              = 0;
    virtual void             setPointerMode(PointerMode mode) = 0;
    virtual bool             canMouse() const                 = 0;
    virtual bool             canTablet() const                = 0;
    virtual TabletTool       tabletTool() const               = 0;
    virtual void             setTabletTool(TabletTool tool)   = 0;
    virtual bool             hasTabletTool() const            = 0;
    virtual bool             keysNeedCapture() const          = 0;
    virtual void             setKeysNeedCapture(bool need)    = 0;
    virtual bool             rightCtrlIsLeftAlt() const       = 0;
    virtual void             setRightCtrlIsLeftAlt(bool on)   = 0;
    virtual bool             mouseEveryFrame() const          = 0;
    virtual void             setMouseEveryFrame(bool on)      = 0;
    virtual bool             slowCpu() const                  = 0;
    virtual void             setSlowCpu(bool slow)            = 0;
    virtual bool             canSlowCpu() const               = 0;
    virtual bool             tracing() const                  = 0;
    virtual bool             canTrace() const                 = 0;
    virtual PowerButton      powerButton() const              = 0;
    virtual QStringList      slotBuses() const                = 0;
    virtual bool             topBarShown() const              = 0;
    virtual void             setTopBarShown(bool shown)       = 0;
    virtual bool             stripShown() const               = 0;
    virtual void             setStripShown(bool shown)        = 0;
    virtual bool             confirmRestart() const           = 0;
    virtual void             setConfirmRestart(bool ask)      = 0;
    virtual bool             confirmTurnOff() const           = 0;
    virtual void             setConfirmTurnOff(bool ask)      = 0;
    virtual CloseAction      closeAction() const              = 0;

    // Running
    Q_INVOKABLE virtual void setPaused(bool paused)  = 0;
    Q_INVOKABLE virtual void setFastForward(bool on) = 0;
    /* Presses the reset button */
    Q_INVOKABLE virtual void restart() = 0;
    /* Presses the power button, so the system can close itself */
    Q_INVOKABLE virtual void pressPowerButton() = 0;
    /* Like pulling the plug: the machine stops and its window closes */
    Q_INVOKABLE virtual void turnOff() = 0;
    /* Sends a combination by its name in keyCombinations */
    Q_INVOKABLE virtual void sendKeys(const QString &name) = 0;
    /* Types the clipboard's text into the machine, key by key */
    Q_INVOKABLE virtual void typeClipboard() = 0;
    Q_INVOKABLE virtual void sendNmi()       = 0;
    Q_INVOKABLE virtual void releaseMouse()  = 0;
    /* One of the window's own dialogs opened or closed; the machine may
       pause while one is open, as the preferences ask */
    Q_INVOKABLE virtual void setDialogOpen(bool open) = 0;

    // Composite colours
    Q_INVOKABLE virtual void setComposite(const QString &name, double value) = 0;
    Q_INVOKABLE virtual void resetComposite()                                = 0;
    /* Keeps the composite colours as they are now, or goes back to those
       before the last keep */
    Q_INVOKABLE virtual void keepComposite()   = 0;
    Q_INVOKABLE virtual void revertComposite() = 0;

    // Screenshots and tools
    /* Saves or copies a screenshot of a screen, by its index; raw is the
       machine's own pixels, before size, shape and effects */
    Q_INVOKABLE virtual void screenshot(bool raw, bool copy, int screen = 0) = 0;
    /* Copies a saved picture to the clipboard */
    Q_INVOKABLE virtual void copyPicture(const QString &file) = 0;
    Q_INVOKABLE virtual void openScreenshotFolder()           = 0;
    Q_INVOKABLE virtual void openPrinterFolder()              = 0;
    Q_INVOKABLE virtual void openMachineFolder()              = 0;
    Q_INVOKABLE virtual void openLogFile()                    = 0;
    Q_INVOKABLE virtual bool hasLogFile() const               = 0;
    Q_INVOKABLE virtual void setTracing(bool on)              = 0;
    Q_INVOKABLE virtual void openDocumentation()              = 0;

    // Closing
    Q_INVOKABLE virtual CloseStep closeStep() const = 0;
    /* Does what closing should do to the machine; remember keeps it for
       this machine */
    Q_INVOKABLE virtual void close(CloseAction action, bool remember) = 0;
    /* Goes back to the library, leaving the machine as it is */
    Q_INVOKABLE virtual void showLibrary() = 0;

    // Pages that open elsewhere; they only say so
    Q_INVOKABLE void openHardware() { emit hardwareRequested(); }
    Q_INVOKABLE void openPreferences() { emit preferencesRequested(); }
    Q_INVOKABLE void openScreenEffects() { emit screenEffectsRequested(); }
    Q_INVOKABLE void openMemoryViewer() { emit memoryViewerRequested(); }
    /* The slots of one bus, or of every bus when bus is empty */
    Q_INVOKABLE void openSlotList(const QString &bus = {}) { emit slotListRequested(bus); }
    Q_INVOKABLE void openAbout() { emit aboutRequested(); }
    Q_INVOKABLE void checkForUpdates() { emit updatesRequested(); }

signals:
    void nameChanged();
    void supervisedChanged();
    void runStateChanged();
    void speedChanged();
    void mouseCapturedChanged();
    void hardwareChanged();
    void fullScreenChanged();
    void screensChanged();
    void keysChanged();
    void devicesChanged();
    void compositeChanged();
    void soundChanged();
    void inputChanged();
    void slowCpuChanged();
    void tracingChanged();
    void barsChanged();
    void confirmChanged();
    void closeActionChanged();

    /* One of the app's commands, by its keys or from outside, such as
       "pause" or "hard_reset"; the window carries it out */
    void commandTriggered(const QString &name);
    /* A short notice, such as "Fast forward is on". Keys, when given, go
       where the text has %1, such as "Mouse captured. %1 frees it."; an
       icon name, such as "mouse", may lead it. */
    void notice(const QString &text, const QString &keys, const QString &iconName);
    /* A screenshot of a screen, by its index, was saved to file, or copied
       when file is empty */
    void screenshotTaken(const QString &file, int screen);
    /* The window should close now, the machine taken care of */
    void windowCloseRequested();
    /* The window should hide and the machine carry on */
    void windowHideRequested();
    /* The window should come back and to the front */
    void windowShowRequested();

    void hardwareRequested();
    void preferencesRequested();
    void screenEffectsRequested();
    void memoryViewerRequested();
    void slotListRequested(const QString &bus);
    void aboutRequested();
    void updatesRequested();
};

#endif
