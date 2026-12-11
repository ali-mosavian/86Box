/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMachine and EmulatorScreen: the running machine and its
 *          monitors over the emulator; its parts are in their own files.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_emulator.hpp"

#include "qt_machine_appsettings.hpp"
#include "qt_machine_graphics.hpp"
#include "qt_machine_lagmeter.hpp"
#include "qt_quick_lagmeter.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>
#include <QUrl>

#include <algorithm>
#include <cmath>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/indicator.h>
#include <86box/keyboard.h>
#include <86box/machine.h>
#include <86box/mouse.h>
#include <86box/plat.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/version.h>
#include <86box/video.h>
}

static_assert(MONITORS_NUM == 2, "EmulatorMachine keeps the frames of two monitors");

namespace {

/* A count that moves while any of the machine's drives is used */
quint32
driveUse()
{
    quint32 count = 0;
    for (const indicator_kind_t kind : { IND_CASSETTE, IND_FLOPPY, IND_CDROM, IND_RDISK, IND_MO, IND_TAPE, IND_MD, IND_HDD })
        count += indicator_accesses(kind);
    return count;
}

/* The machine whose log the emulator's lines go to */
std::atomic<MachineLog *> logged { nullptr };

void
logLine(const char *line)
{
    if (MachineLog *log = logged.load())
        log->add(QString::fromUtf8(line));
}

/* The volume slider's ends, as the emulator's gain in decibels: the same
   as the sound panel's */
constexpr int quietest = SOUND_GAIN_MIN;
constexpr int loudest  = SOUND_GAIN_MAX;

/* The emulator works the screens' sizes and shapes out again after a
   change to how they are shown */
void
redoScreens()
{
    startblit();
    video_copy = (video_grayscale || invert_display) ? video_transform_copy : memcpy;
    endblit();
    reset_screen_size();
    device_force_redraw();
    for (int i = 0; i < MONITORS_NUM; ++i) {
        if (monitors[i].target_buffer)
            video_force_resize_set_monitor(1, i);
    }
    config_save();
}
}

EmulatorScreen::EmulatorScreen(int monitor, MonitorFrames *frames, EmulatorMachine *machine)
    : MachineScreen(monitor, frames, machine)
    , owner(machine)
{
    if (monitor > 0) {
        MachineScreen::setShown(show_second_monitors);
        MachineScreen::setMaximized(window_remember && monitor_settings[monitor].mon_window_maximized);
    }
    refresh();
}

void
EmulatorScreen::setShown(bool shown)
{
    MachineScreen::setShown(shown);
    /* The emulator keeps one setting for every other screen */
    if (index() > 0) {
        show_second_monitors = shown;
        config_save();
    }
}

void
EmulatorScreen::setFullScreen(bool fullScreen)
{
    MachineScreen::setFullScreen(fullScreen);
    place();
}

void
EmulatorScreen::setMaximized(bool maximized)
{
    MachineScreen::setMaximized(maximized);
    monitor_settings[index()].mon_window_maximized = maximized;
    config_save();
    place();
}

QRect
EmulatorScreen::keptPlace() const
{
    const monitor_settings_t &settings = monitor_settings[index()];
    if (!window_remember || settings.mon_window_w <= 0 || settings.mon_window_h <= 0)
        return {};
    return QRect(settings.mon_window_x, settings.mon_window_y, settings.mon_window_w, settings.mon_window_h);
}

void
EmulatorScreen::keepPlace(const QRect &place)
{
    if (!window_remember)
        return;
    /* Saved with the window's place, when the machine's window closes */
    monitor_settings_t &settings = monitor_settings[index()];
    settings.mon_window_w        = place.width();
    settings.mon_window_h        = place.height();
    /* Wayland places windows itself */
    if (!QGuiApplication::platformName().contains(QLatin1String("wayland"))) {
        settings.mon_window_x = place.x();
        settings.mon_window_y = place.y();
    }
}

void
EmulatorScreen::setSmooth(bool smooth)
{
    video_filter_method = smooth ? 1 : 0;
    config_save();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::setShape(Shape shape)
{
    force_43            = shape == Tube;
    force_device_aspect = shape == Monitor;
    redoScreens();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::scaleTo(int step)
{
    vid_resize = 0;
    ::scale    = qBound(0, step, 9);
    redoScreens();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::fitToWindow()
{
    vid_resize = 1;
    config_save();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::sizeExactly(int width, int height, bool locked)
{
    if (locked) {
        vid_resize      = 2;
        fixed_size_x    = width;
        fixed_size_y    = height;
        window_remember = 0;
        redoScreens();
    } else {
        /* A size to start from, which the user may change */
        vid_resize      = 1;
        window_remember = 1;
        window_w        = width;
        window_h        = height;
        config_save();
    }
    owner->screenSettingsUpdated();
    if (!locked) {
        const qreal ratio = dpi_scale ? 1.0 : qGuiApp->devicePixelRatio();
        emit        windowSizeRequested(ScreenFit::logicalSize(QSize(width, height), ratio));
    }
}

void
EmulatorScreen::refresh()
{
    const monitor_t &monitor = monitors[index()];
    if (index() < GFXCARD_MAX) {
        const device_t *card = video_card_getdevice(gfxcard[index()]);
        setCard(card ? QString::fromUtf8(card->name) : QString());
    }

    const bool    known = (monitor.mon_device_aspect_x > 0) && (monitor.mon_device_aspect_y > 0);
    const QString shape = known ? QStringLiteral("%1:%2").arg(monitor.mon_device_aspect_x).arg(monitor.mon_device_aspect_y) : QString();
    const Shape   kept  = force_43 ? Tube : ((force_device_aspect && known) ? Monitor : AsDrawn);
    showPicture(video_filter_method > 0, kept, shape);
    showFrames(std::max(video_framerate, 0), MachineGraphics::drawsAtOnce(QQuickWindow::graphicsApi(), video_vsync));

    switch (vid_resize) {
        case 0:
            showSizing(Scaled, ::scale, exactSize(), false);
            break;
        case 2:
        case 3:
            showSizing(Exact, ::scale, QSize(fixed_size_x, fixed_size_y), false);
            break;
        default:
            showSizing(FitWindow, ::scale, exactSize(), true);
            break;
    }
    want(vid_resize & 2 ? QSize(fixed_size_x, fixed_size_y) : wantedPixels);
    place();
}

void
EmulatorScreen::want(const QSize &pixels)
{
    wantedPixels = pixels;
    if (pixels.isEmpty())
        return;
    /* Without HiDPI scaling the emulator's size is in device pixels */
    const qreal ratio = dpi_scale ? 1.0 : qGuiApp->devicePixelRatio();
    setWantedSize(ScreenFit::logicalSize(pixels, ratio));
}

void
EmulatorScreen::tick()
{
    const monitor_t &monitor = monitors[index()];
    if (monitor.mon_dpms)
        setRate(tr("Monitor asleep"));
    else
        setRate(tr("%1 Hz").arg(QString::number(monitor.mon_actualrenderedframes.load()) + (monitor.mon_interlace ? QStringLiteral("i") : QString())));
}

void
EmulatorScreen::place()
{
    const monitor_t &monitor = monitors[index()];
    /* The stretch mode applies in full screen and, if asked, maximised */
    const bool stretchMode = fullScreen() || (video_fullscreen_scale_maximized && maximized());
    const bool deviceShape = !force_43 && force_device_aspect && (monitor.mon_device_aspect_x > 0)
        && (monitor.mon_device_aspect_y > 0);

    /* A window sized to the picture without HiDPI scaling can't always be
       exactly as many device pixels, so a pixel or so more shows the
       picture at its own size */
    const int snap = (!stretchMode && !dpi_scale && (vid_resize == 0)) ? int(std::ceil(qGuiApp->devicePixelRatio())) : 0;
    /* At a size of its own the picture keeps it in a window made larger,
       centred; Fit fills the window in the picture's shape */
    const bool  fits      = vid_resize == 1;
    const bool  keepsSize = !stretchMode && !fits;
    const qreal tube      = 4.0 / 3.0;

    if (deviceShape) {
        setPlacing(ScreenFit::Shape, qreal(monitor.mon_device_aspect_x) / monitor.mon_device_aspect_y, snap, keepsSize);
        return;
    }
    if (!stretchMode) {
        if (force_43 && vid_resize)
            setPlacing(ScreenFit::Shape, tube, 0, keepsSize);
        else
            setPlacing(fits ? ScreenFit::Shape : ScreenFit::Stretch, 0, snap, keepsSize);
        return;
    }

    const int mode = video_fullscreen_scale;
    switch (mode) {
        case FULLSCR_SCALE_43:
            setPlacing(ScreenFit::Shape, tube, 0);
            break;
        case FULLSCR_SCALE_KEEPRATIO:
            setPlacing(ScreenFit::Shape, 0, 0);
            break;
        case FULLSCR_SCALE_INT:
            setPlacing(ScreenFit::Whole, 0, 0);
            break;
        case FULLSCR_SCALE_INT43:
            setPlacing(ScreenFit::Whole, tube, 0);
            break;
        case FULLSCR_SCALE_INT43_VERT:
            setPlacing(ScreenFit::WholeLines, tube, 0);
            break;
        case FULLSCR_SCALE_CENTER:
            setPlacing(ScreenFit::Native, 0, 0);
            break;
        case FULLSCR_SCALE_CENTER43:
            setPlacing(ScreenFit::Native, tube, 0);
            break;
        default:
            setPlacing(ScreenFit::Stretch, 0, 0);
            break;
    }
}

EmulatorMachine::EmulatorMachine(EmulatorMessages *messages, QObject *parent)
    : Machine(parent)
    , queue(messages)
    , guestInput(new EmulatorInput(this))
    , lines(new MachineLog(this))
    , mouseParts(new EmulatorMouse(guestInput, this))
    , keyboardParts(new EmulatorKeyboard(this))
    , compositeParts(new EmulatorComposite(this))
    , effectStore([this] { saveSoon(); })
    , effectParts(new ScreenEffects(&effectStore, this))
    , closingParts(new EmulatorCloseFlow(guestInput, this))
    , fileParts(new EmulatorFiles(this, lines, [this](int monitor) { return frames(monitor); }, this))
    , toolParts(new EmulatorTools(this, this))
{
    /* Its picture in the Library, taken once the system inside has started */
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    const auto firstFrame = [this] {
        MonitorFrames *first = frames(0);
        return first ? first->frame() : QImage();
    };
    const auto held = [this] { return paused(); };
    const auto now  = [clock] { return clock->elapsed(); };
    pictureTaker    = new PictureTaker(QString::fromUtf8(usr_path), { firstFrame, held, driveUse, now }, this);
    pictureTaker->watch();
    connect(closingParts, &EmulatorCloseFlow::shuttingDown, pictureTaker, &PictureTaker::leave);
    connect(closingParts, &CloseFlow::windowHideRequested, pictureTaker, &PictureTaker::leave);

    queue->setLog(lines);
    logged     = lines;
    pclog_hook = logLine;
    wasFast    = fastForward();

    addScreen(0);
    if (LagMeter *meter = LagMeter::active())
        new LagReporter(meter, frames(0), this);

    connect(mouseParts, &MachineMouse::capturedChanged, this, [this] {
        if (mouseParts->captured())
            emit notice(tr("Mouse captured. %1").append(QLatin1Char(' ') + mouseParts->releaseHint()),
                        guestInput->shortcuts().shown(QStringLiteral("release_mouse")), QStringLiteral("mouse"));
    });
    /* Keys that need the mouse captured make capturing possible */
    connect(keyboardParts, &MachineKeyboard::optionsChanged, mouseParts, &MachineMouse::abilitiesChanged);
    connect(guestInput, &EmulatorInput::commandTriggered, this, &Machine::commandTriggered);

    /* Settings changed bit by bit, as by a slider, are kept once it rests */
    saver.setSingleShot(true);
    saver.setInterval(500);
    connect(&saver, &QTimer::timeout, this, [] { config_save(); });

    second.setInterval(1000);
    connect(&second, &QTimer::timeout, this, [this] {
        for (QObject *shown : std::as_const(shownScreens))
            static_cast<EmulatorScreen *>(shown)->tick();
    });
    second.start();

    /* Away from the app the guest has no keys, and the machine may pause */
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            runctl_resume(RUN_PAUSE_FOCUS);
            return;
        }
        guestInput->setCaptured(false);
        EmulatorKeyPort::allUp();
        if (do_auto_pause)
            runctl_pause(RUN_PAUSE_FOCUS);
    });

    queue->setMachine(name(), isSupervised);
}

EmulatorMachine::~EmulatorMachine()
{
    pclog_hook = nullptr;
    logged     = nullptr;
}

QString
EmulatorMachine::name() const
{
    const QString named = QString::fromUtf8(vm_name);
    return named.isEmpty() ? QDir(QString::fromUtf8(usr_path)).dirName() : named;
}

void
EmulatorMachine::setSupervised(bool supervised)
{
    if (isSupervised == supervised)
        return;
    isSupervised = supervised;
    closingParts->setSupervised(supervised);
    queue->setMachine(name(), isSupervised);
    emit supervisedChanged();
}

bool
EmulatorMachine::paused() const
{
    return runctl_state() == RUN_PAUSED;
}

Machine::PauseReason
EmulatorMachine::pausedBy() const
{
    if (!paused())
        return NotPaused;
    const uint32_t reasons = runctl_pause_reasons();
    if (reasons & RUN_PAUSE_USER)
        return ByUser;
    if (reasons & RUN_PAUSE_DIALOG)
        return ByDialog;
    if (reasons & RUN_PAUSE_FOCUS)
        return InBackground;
    return ByEmulator;
}

bool
EmulatorMachine::canPause() const
{
    run_status_t status;
    runctl_status(&status);
    return runctl_can_toggle_pause(&status);
}

int
EmulatorMachine::speed() const
{
    return runctl_speed();
}

bool
EmulatorMachine::fastForward() const
{
    return runctl_mode() == RUN_MODE_FAST;
}

bool
EmulatorMachine::canFastForward() const
{
    run_status_t status;
    runctl_status(&status);
    return runctl_can_toggle_fast_forward(&status);
}

bool
EmulatorMachine::fullScreen() const
{
    return video_fullscreen;
}

void
EmulatorMachine::setFullScreen(bool full)
{
    if (bool(video_fullscreen) == full)
        return;
    video_fullscreen = full;
    if (full) {
        /* Full screen holds the mouse, if there is one, unless the app
           leaves capturing to the command */
        if (AppSettings::fullScreenCaptures(mouse_capture_mode) && ((mouse_type != MOUSE_TYPE_NONE) || machine_has_mouse()))
            guestInput->setCaptured(true);
    } else
        fullscreen_ui_visible = 0;
    emit fullScreenChanged();
}

QList<QObject *>
EmulatorMachine::screenList() const
{
    return shownScreens;
}

QVariantMap
EmulatorMachine::keys() const
{
    return guestInput->shortcuts().shown();
}

QVariantMap
EmulatorMachine::keySequences() const
{
    return guestInput->shortcuts().sequences();
}

Messages *
EmulatorMachine::messages() const
{
    return queue->messages();
}

Machine::PowerButton
EmulatorMachine::powerButton() const
{
    switch (machine_power_button_type()) {
        case POWER_BUTTON_ACPI:
            return PowerOff;
        case POWER_BUTTON_CONVERTIBLE_SUSPEND:
            return Suspend;
        default:
            return NoPowerButton;
    }
}

bool
EmulatorMachine::muted() const
{
    return sound_muted;
}

void
EmulatorMachine::setMuted(bool mute)
{
    if (bool(sound_muted) == mute)
        return;
    sound_muted = mute;
    config_save();
    emit soundChanged();
}

qreal
EmulatorMachine::volume() const
{
    return qreal(sound_gain - quietest) / (loudest - quietest);
}

void
EmulatorMachine::setVolume(qreal level)
{
    const int gain = qBound(quietest, int(std::lround(quietest + level * (loudest - quietest))), loudest);
    if (gain == sound_gain)
        return;
    sound_gain = gain;
    saveSoon();
    emit soundChanged();
}

bool
EmulatorMachine::topBarShown() const
{
    return !hide_tool_bar;
}

void
EmulatorMachine::setTopBarShown(bool shown)
{
    hide_tool_bar = !shown;
    config_save();
    emit barsChanged();
}

bool
EmulatorMachine::stripShown() const
{
    return !hide_status_bar;
}

void
EmulatorMachine::setStripShown(bool shown)
{
    hide_status_bar = !shown;
    config_save();
    emit barsChanged();
}

void
EmulatorMachine::setPaused(bool pause)
{
    if (paused() != pause)
        runctl_toggle_pause();
}

void
EmulatorMachine::setFastForward(bool on)
{
    if (fastForward() != on)
        runctl_toggle_fast_forward();
}

void
EmulatorMachine::pressResetButton()
{
    config_changed = 2;
    pc_reset_hard();
}

void
EmulatorMachine::pressPowerButton()
{
    runctl_call_wait([](void *) { machine_power_button_press(); }, nullptr);
}

void
EmulatorMachine::turnOff()
{
    closingParts->close(CloseFlow::ShutDown, false);
}

void
EmulatorMachine::setDialogOpen(bool open)
{
    /* As the preferences ask, the machine waits while a dialog is open */
    if (open && (do_auto_dialog_pause > 0))
        runctl_pause(RUN_PAUSE_DIALOG);
    else if (!open)
        runctl_resume(RUN_PAUSE_DIALOG);
    guestInput->setBlocked(open);
    emit blockedChanged(open);
}

void
EmulatorMachine::showLibrary()
{
    emit libraryRequested();
}

QString
EmulatorMachine::documentationUrl() const
{
    return QStringLiteral(EMU_DOCUMENTATION_URL);
}

void
EmulatorMachine::openDocumentation()
{
    QDesktopServices::openUrl(QUrl(documentationUrl()));
}

bool
EmulatorMachine::checksForUpdates() const
{
#ifdef APP_UPDATE_CHECK
    return true;
#else
    return false;
#endif
}

MonitorFrames *
EmulatorMachine::frames(int monitor) const
{
    return (monitor >= 0) && (monitor < MONITORS_NUM) ? monitorFrames[monitor].load() : nullptr;
}

EmulatorScreen *
EmulatorMachine::screen(int monitor) const
{
    for (QObject *shown : shownScreens) {
        auto *screen = static_cast<EmulatorScreen *>(shown);
        if (screen->index() == monitor)
            return screen;
    }
    return nullptr;
}

void
EmulatorMachine::addScreen(int monitor)
{
    /* The frames stay for good: the blit thread may hold them */
    MonitorFrames *frames = monitorFrames[monitor];
    if (!frames) {
        frames = new MonitorFrames(monitor, this);
        fileParts->watch(frames);
        monitorFrames[monitor] = frames;
    }
    shownScreens << new EmulatorScreen(monitor, frames, this);
}

void
EmulatorMachine::monitorAdded(int monitor)
{
    if ((monitor <= 0) || (monitor >= MONITORS_NUM) || screen(monitor))
        return;
    addScreen(monitor);
    emit screensChanged();
}

void
EmulatorMachine::monitorRemoved(int monitor)
{
    EmulatorScreen *removed = screen(monitor);
    if ((monitor <= 0) || !removed)
        return;
    shownScreens.removeOne(removed);
    emit screensChanged();
    removed->deleteLater();
}

void
EmulatorMachine::resize(int width, int height, int monitor)
{
    if (EmulatorScreen *resized = screen(monitor))
        resized->want(QSize(width, height));
}

void
EmulatorMachine::runStateUpdated()
{
    const bool fast = fastForward();
    if (fast != wasFast) {
        wasFast = fast;
        emit notice(fast ? tr("Fast forward is on") : tr("Fast forward is off"), QString(), QStringLiteral("forward"));
    }
    /* A paused machine takes no keys, so the ones held go up now */
    if (paused())
        guestInput->keyboardLost();
    emit runStateChanged();
}

void
EmulatorMachine::speedUpdated()
{
    emit speedChanged();
}

void
EmulatorMachine::hardwareUpdated()
{
    pictureTaker->restart();
    mouseParts->hardwareUpdated();
    compositeParts->hardwareUpdated();
    toolParts->hardwareUpdated();
    screenSettingsUpdated();
    emit hardwareChanged();
}

void
EmulatorMachine::preferencesUpdated()
{
    guestInput->reloadShortcuts();
    emit keysChanged();
    emit closingParts->confirmChanged();
    emit closingParts->actionChanged();
    emit mouseParts->abilitiesChanged();
    emit barsChanged();
    screenSettingsUpdated();
    /* Every machine's screen effects may have changed */
    effectParts->reload();
}

void
EmulatorMachine::screenSettingsUpdated()
{
    for (QObject *shown : std::as_const(shownScreens))
        static_cast<EmulatorScreen *>(shown)->refresh();
}

void
EmulatorMachine::poweredOff()
{
    closingParts->leave();
}

void
EmulatorMachine::setDevices(QObject *model)
{
    if (deviceModel == model)
        return;
    deviceModel = model;
    emit devicesChanged();
}

void
EmulatorMachine::saveSoon()
{
    saver.start();
}
