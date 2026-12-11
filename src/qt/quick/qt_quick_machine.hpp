/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Machine and MachineScreen, the running machine as its window
 *          shows it: its state, its screens, how they are shown and the
 *          effects they are drawn through, and what the user can do to
 *          it. The app implements them over the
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

#include "qt_quick_closeflow.hpp"
#include "qt_quick_compositecolours.hpp"
#include "qt_quick_framesource.hpp"
#include "qt_quick_guestinput.hpp"
#include "qt_quick_machinefiles.hpp"
#include "qt_quick_machinekeyboard.hpp"
#include "qt_quick_machinelog.hpp"
#include "qt_quick_machinemouse.hpp"
#include "qt_quick_machinetools.hpp"
#include "qt_quick_messages.hpp"
#include "qt_quick_screeneffects.hpp"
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
       pixels, while the window hugs the picture */
    Q_PROPERTY(QSize wantedSize READ wantedSize NOTIFY wantedSizeChanged)
    /* How the picture fills the screen area, for GuestScreen */
    Q_PROPERTY(ScreenFit::Fill fill READ fill NOTIFY placingChanged)
    Q_PROPERTY(qreal ratio READ ratio NOTIFY placingChanged)
    Q_PROPERTY(int snap READ snap NOTIFY placingChanged)
    /* Whether the picture keeps the wanted size, centred, in a window the
       user made larger or maximised */
    Q_PROPERTY(bool keepsSize READ keepsSize NOTIFY placingChanged)

    // How the user wants it shown
    Q_PROPERTY(Sizing sizing READ sizing NOTIFY sizingChanged)
    /* 0 is 0.5x, 1 is 1x, then 1.5x, 2x, 3x up to 8x at 9 */
    Q_PROPERTY(int scale READ scale NOTIFY sizingChanged)
    Q_PROPERTY(QSize exactSize READ exactSize NOTIFY sizingChanged)
    /* Whether the picture fits whatever size the window has; otherwise the
       window hugs the picture, until the user sizes it */
    Q_PROPERTY(bool resizable READ resizable NOTIFY sizingChanged)
    Q_PROPERTY(bool smooth READ smooth WRITE setSmooth NOTIFY pictureChanged)
    Q_PROPERTY(Shape shape READ shape WRITE setShape NOTIFY pictureChanged)
    /* The monitor's own shape in words, such as "5:4", or empty when the
       card doesn't say */
    Q_PROPERTY(QString monitorShape READ monitorShape NOTIFY pictureChanged)
    /* At most this many new frames a second, or 0 for each as it comes */
    Q_PROPERTY(int framesPerSecond READ framesPerSecond NOTIFY pictureChanged)
    /* Whether a new frame is drawn as soon as it comes, not at the window's
       next update: with VSync off */
    Q_PROPERTY(bool drawsAtOnce READ drawsAtOnce NOTIFY pictureChanged)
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
    bool            keepsSize() const { return keepsWanted; }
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
    int             framesPerSecond() const { return perSecond; }
    bool            drawsAtOnce() const { return atOnce; }
    /* These only keep what they are given; the app applies it too */
    virtual void setSmooth(bool smooth);
    virtual void setShape(Shape shape);
    /* The user picks a size: its window hugs the picture again, whatever
       size the user gave it since */
    Q_INVOKABLE void setScale(int scale);
    Q_INVOKABLE void fitWindow();
    /* Draws the picture at an exact size; locked, the window hugs it */
    Q_INVOKABLE void setExactSize(int width, int height, bool locked);
    /* Where its own window was left: the screen area's place and size in
       the desktop's pixels, without the bars. Empty when nothing is kept. */
    Q_INVOKABLE virtual QRect keptPlace() const { return kept; }
    Q_INVOKABLE virtual void  keepPlace(const QRect &place) { kept = place; }

    /* For the implementation */
    void setCard(const QString &card);
    void setWantedSize(const QSize &size);
    void setPlacing(ScreenFit::Fill fill, qreal ratio, int snap, bool keepsSize = false);
    void setRate(const QString &rate);
    void showSizing(Sizing sizing, int scale, const QSize &exactSize, bool resizable);
    void showPicture(bool smooth, Shape shape, const QString &monitorShape);
    void showFrames(int framesPerSecond, bool drawsAtOnce);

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
    /* The user picked a size; its window should hug the picture again */
    void sizePicked();

protected:
    /* The picked size, kept; the app applies it too */
    virtual void scaleTo(int scale);
    virtual void fitToWindow();
    virtual void sizeExactly(int width, int height, bool locked);

private:
    int             number;
    FrameSource    *source;
    QString         cardName;
    QSize           wanted;
    ScreenFit::Fill fillMode   = ScreenFit::Stretch;
    qreal           shapeRatio = 0;
    int             snapPixels = 0;
    bool            keepsWanted = false;
    QString         rateText;
    bool            isShown      = false;
    bool            isFullScreen = false;
    bool            isMaximized  = false;
    QRect           kept;
    Sizing          sizingMode   = FitWindow;
    int             scaleStep    = 1;
    QSize           exact;
    bool            isResizable = true;
    bool            isSmooth    = false;
    Shape           shapeMode   = Tube;
    QString         monitorShapeText;
    int             perSecond = 0;
    bool            atOnce    = false;
};

/* The running machine. Each setting is a property; each action an
   invokable. Its parts each have their own: the mouse, the keyboard, the
   composite colours, closing, its files and its tools. The app keeps them
   in the emulator's settings. */
class Machine : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its machine")

    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    /* Whether the library runs it, so it can go back there, and its window
       can close while it carries on */
    Q_PROPERTY(bool supervised READ supervised NOTIFY supervisedChanged)
    /* The documentation the build names, or empty for none */
    Q_PROPERTY(QString documentationUrl READ documentationUrl CONSTANT)
    /* Whether the build checks for newer versions */
    Q_PROPERTY(bool checksForUpdates READ checksForUpdates CONSTANT)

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
    Q_PROPERTY(bool fullScreen READ fullScreen WRITE setFullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(QList<QObject *> screens READ screenList NOTIFY screensChanged)
    /* Keys of the app's commands by name, as shown, such as { pause: "Ctrl
       Shift P" }; a command without keys is missing */
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY keysChanged)
    /* The same keys in Qt's portable text, such as { pause: "Ctrl+Shift+P"
       }, for menus the system draws, as the macOS menu bar */
    Q_PROPERTY(QVariantMap keySequences READ keySequences NOTIFY keysChanged)
    Q_PROPERTY(PowerButton powerButton READ powerButton NOTIFY hardwareChanged)
    /* Its power button was pressed and it has not gone off or restarted:
       a system that ignores the button leaves it so */
    Q_PROPERTY(bool powerAsked READ powerAsked NOTIFY powerAskedChanged)

    // Sound
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY soundChanged)
    /* From 0 to 1 */
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY soundChanged)

    // The window
    Q_PROPERTY(bool topBarShown READ topBarShown WRITE setTopBarShown NOTIFY barsChanged)
    Q_PROPERTY(bool stripShown READ stripShown WRITE setStripShown NOTIFY barsChanged)

    // Parts
    Q_PROPERTY(GuestInput *input READ input CONSTANT)
    Q_PROPERTY(MachineMouse *mouse READ mouse CONSTANT)
    Q_PROPERTY(MachineKeyboard *keyboard READ keyboard CONSTANT)
    Q_PROPERTY(CompositeColours *composite READ composite CONSTANT)
    Q_PROPERTY(CloseFlow *closing READ closing CONSTANT)
    Q_PROPERTY(MachineFiles *files READ files CONSTANT)
    Q_PROPERTY(MachineTools *tools READ tools CONSTANT)
    Q_PROPERTY(Messages *messages READ messages CONSTANT)
    Q_PROPERTY(MachineLog *log READ log CONSTANT)
    /* The effects its screens are drawn through, or null for none */
    Q_PROPERTY(ScreenEffects *effects READ effects CONSTANT)
    /* The device strip's model, or null while there is none */
    Q_PROPERTY(QObject *devices READ devices NOTIFY devicesChanged)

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

    enum PowerButton {
        /* The machine has no power button the emulator can press */
        NoPowerButton,
        PowerOff,
        /* The button suspends the machine */
        Suspend,
    };
    Q_ENUM(PowerButton)

    explicit Machine(QObject *parent = nullptr);

    virtual QString           name() const       = 0;
    virtual bool              supervised() const = 0;
    virtual bool              paused() const     = 0;
    virtual PauseReason       pausedBy() const   = 0;
    virtual QString           onTop() const { return {}; }
    virtual bool              canPause() const           = 0;
    virtual int               speed() const              = 0;
    virtual bool              fastForward() const        = 0;
    virtual bool              canFastForward() const     = 0;
    virtual bool              fullScreen() const         = 0;
    virtual void              setFullScreen(bool full)   = 0;
    virtual QList<QObject *>  screenList() const         = 0;
    virtual QVariantMap       keys() const               = 0;
    virtual QVariantMap       keySequences() const       = 0;
    virtual PowerButton       powerButton() const        = 0;
    virtual bool              muted() const              = 0;
    virtual void              setMuted(bool muted)       = 0;
    virtual qreal             volume() const             = 0;
    virtual void              setVolume(qreal volume)    = 0;
    virtual bool              topBarShown() const        = 0;
    virtual void              setTopBarShown(bool shown) = 0;
    virtual bool              stripShown() const         = 0;
    virtual void              setStripShown(bool shown)  = 0;
    virtual GuestInput       *input() const              = 0;
    virtual MachineMouse     *mouse() const              = 0;
    virtual MachineKeyboard  *keyboard() const           = 0;
    virtual CompositeColours *composite() const          = 0;
    virtual CloseFlow        *closing() const            = 0;
    virtual MachineFiles     *files() const              = 0;
    virtual MachineTools     *tools() const              = 0;
    virtual Messages         *messages() const           = 0;
    virtual MachineLog       *log() const                = 0;
    virtual QObject          *devices() const { return nullptr; }
    virtual ScreenEffects    *effects() const { return nullptr; }

    Q_INVOKABLE virtual void setPaused(bool paused)  = 0;
    Q_INVOKABLE virtual void setFastForward(bool on) = 0;
    /* Presses the reset button, which answers a pressed power button */
    Q_INVOKABLE void restart();
    /* Presses the power button, so the system can close itself, and says
       so until it goes off or restarts */
    Q_INVOKABLE void shutDown();
    bool             powerAsked() const { return asked; }
    /* Like pulling the plug: the machine stops and its window closes */
    Q_INVOKABLE virtual void turnOff() = 0;
    /* One of the window's own dialogs opened or closed; the machine may
       pause while one is open, as the preferences ask */
    Q_INVOKABLE virtual void setDialogOpen(bool open) = 0;
    /* Goes back to the library, leaving the machine as it is */
    Q_INVOKABLE virtual void showLibrary()       = 0;
    /* The documentation the build names, or empty for none */
    virtual QString          documentationUrl() const = 0;
    Q_INVOKABLE virtual void openDocumentation()      = 0;
    virtual bool             checksForUpdates() const = 0;

    // Pages that open elsewhere; they only say so
    /* At one of its sections first, such as "network", at a place the
       Library names (HardwarePlace as text), or at the top */
    Q_INVOKABLE void openHardware(const QString &section = {}) { emit hardwareRequested(section); }
    /* At one of its sections first, such as "start", or at the top */
    Q_INVOKABLE void openPreferences(const QString &section = {}) { emit preferencesRequested(section); }
    /* Every keyboard shortcut: Preferences' full list, alone */
    Q_INVOKABLE void openShortcuts() { emit preferencesRequested(QStringLiteral("shortcuts")); }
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
    void hardwareChanged();
    void powerAskedChanged();
    void fullScreenChanged();
    void screensChanged();
    void keysChanged();
    void devicesChanged();
    void soundChanged();
    void barsChanged();

    /* One of the app's commands, by its keys or from outside, such as
       "pause" or "hard_reset"; the window carries it out */
    void commandTriggered(const QString &name);
    /* A short notice, such as "Fast forward is on". Keys, when given, go
       where the text has %1, such as "Mouse captured. %1 frees it."; an
       icon name, such as "mouse", may lead it. */
    void notice(const QString &text, const QString &keys, const QString &iconName);
    /* The window should come back and to the front */
    void windowShowRequested();

    void hardwareRequested(const QString &section);
    void preferencesRequested(const QString &section);
    void screenEffectsRequested();
    void memoryViewerRequested();
    void slotListRequested(const QString &bus);
    void aboutRequested();
    /* The Library asks for an image in a drive, by its id in the strip:
       the image given, or one the drive's own chooser asks for */
    void imageAsked(const QString &drive, const QString &image);
    void updatesRequested();

protected:
    /* The machine's own buttons */
    virtual void pressResetButton() = 0;
    virtual void pressPowerButton() = 0;

private:
    bool asked = false;
};

#endif
