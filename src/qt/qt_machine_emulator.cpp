/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMachine and EmulatorScreen: the running machine and its
 *          monitors over the emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_emulator.hpp"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <QUrl>

#include <cmath>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/ini.h>
#include <86box/keyboard.h>
#include <86box/machine.h>
#include <86box/mouse.h>
#include <86box/plat.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/version.h>
#include <86box/vid_cga_comp.h>
#include <86box/video.h>

extern void nmi_raise(void);
extern int  qt_nvr_save(void);
}

#ifdef MTR_ENABLED
#    include <minitrace/minitrace.h>
#endif

/* Last: it names its fields by macros as short as "nmi" */
extern "C" {
#include <86box/cpu_events.h>
}

static_assert(MONITORS_NUM == 2, "EmulatorMachine keeps the frames of two monitors");

namespace {

/* The machine whose log the emulator's lines go to */
std::atomic<MachineLog *> logged { nullptr };

void
logLine(const char *line)
{
    if (MachineLog *log = logged.load())
        log->add(QString::fromUtf8(line));
}

/* The volume slider's ends, as the emulator's gain in decibels */
constexpr int quietest = -18;
constexpr int loudest  = 18;

/* Keys typed into the guest go this far apart, so its keyboard buffer
   keeps up */
constexpr int typingGap = 20;

/* Where a closing action is kept for a machine, in its configuration */
constexpr char closeSection[] = "General";
constexpr char closeKey[]     = "close_action";

struct CompositeColour {
    const char *name;
    int        *value;
    int         from;
    int         to;
    int         standard;
};

/* The composite monitor's knobs, as the emulator keeps them */
const std::array<CompositeColour, 5> &
compositeKnobs()
{
    static const std::array<CompositeColour, 5> knobs {
        {
         { "hue", &vid_cga_comp_hue, -360, 360, 0 },
         { "saturation", &vid_cga_comp_saturation, 0, 360, 100 },
         { "brightness", &vid_cga_comp_brightness, -100, 100, 0 },
         { "contrast", &vid_cga_comp_contrast, 0, 360, 100 },
         { "sharpness", &vid_cga_comp_sharpness, -50, 50, 0 },
         }
    };
    return knobs;
}

void
reloadComposite()
{
    cga_comp_reload(vid_cga_comp_brightness, vid_cga_comp_saturation, vid_cga_comp_sharpness, vid_cga_comp_hue,
                    vid_cga_comp_contrast);
}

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

/* Where screenshots go, made if need be */
QString
screenshotFolder()
{
    const QString folder = QDir(QString::fromUtf8(usr_path)).filePath(QStringLiteral(SCREENSHOT_PATH));
    QDir().mkpath(folder);
    return folder;
}

void
openFolder(const QString &folder)
{
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

}

EmulatorScreen::EmulatorScreen(int monitor, MonitorFrames *frames, EmulatorMachine *machine)
    : MachineScreen(monitor, frames, machine)
    , owner(machine)
{
    if (monitor > 0)
        MachineScreen::setShown(show_second_monitors);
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
    if (index() == 0) {
        monitor_settings[0].mon_window_maximized = maximized;
        config_save();
    }
    place();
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
EmulatorScreen::setScale(int step)
{
    vid_resize = 0;
    ::scale    = qBound(0, step, 9);
    redoScreens();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::fitWindow()
{
    vid_resize = 1;
    config_save();
    owner->screenSettingsUpdated();
}

void
EmulatorScreen::setExactSize(int width, int height, bool locked)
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

    if (deviceShape) {
        setPlacing(ScreenFit::Shape, qreal(monitor.mon_device_aspect_x) / monitor.mon_device_aspect_y, snap);
        return;
    }
    if (!stretchMode && !(force_43 && vid_resize)) {
        setPlacing(ScreenFit::Stretch, 0, snap);
        return;
    }

    const int   mode = (force_43 && vid_resize && !stretchMode) ? int(FULLSCR_SCALE_43) : video_fullscreen_scale;
    const qreal tube = 4.0 / 3.0;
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
{
    queue->setLog(&lines);
    logged     = &lines;
    pclog_hook = logLine;
    wasFast    = fastForward();

    addScreen(0);

    connect(&guestInput, &EmulatorInput::capturedChanged, this, [this] {
        emit mouseCapturedChanged();
        if (guestInput.captured())
            emit notice(tr("Mouse captured. %1").append(QLatin1Char(' ') + releaseHint()),
                        guestInput.shortcuts().shown(QStringLiteral("release_mouse")), QStringLiteral("mouse"));
    });
    connect(&guestInput, &EmulatorInput::commandTriggered, this, &Machine::commandTriggered);

    typist.setInterval(typingGap);
    connect(&typist, &QTimer::timeout, this, &EmulatorMachine::typeNext);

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
        guestInput.setCaptured(false);
        keyboard_all_up();
        if (do_auto_pause)
            runctl_pause(RUN_PAUSE_FOCUS);
    });

    for (const CompositeColour &knob : compositeKnobs())
        keptComposite[&knob - compositeKnobs().data()] = *knob.value;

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
EmulatorMachine::mouseCaptured() const
{
    return guestInput.captured();
}

bool
EmulatorMachine::canCapture() const
{
    return kbd_req_capture || (mouse_type != MOUSE_TYPE_NONE) || machine_has_mouse();
}

QString
EmulatorMachine::releaseHint() const
{
    const int buttons = mouse_get_release_buttons();
    if (buttons & MOUSE_RELEASE_MIDDLE)
        return tr("or the middle button frees it");
    if (buttons & MOUSE_RELEASE_THUMB)
        return tr("or a side button frees it");
    return tr("frees it");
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
        /* Full screen holds the mouse, if there is one */
        if ((mouse_type != MOUSE_TYPE_NONE) || machine_has_mouse())
            guestInput.setCaptured(true);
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
    return guestInput.shortcuts().shown();
}

GuestInput *
EmulatorMachine::input() const
{
    return const_cast<EmulatorInput *>(&guestInput);
}

Messages *
EmulatorMachine::messages() const
{
    return queue->messages();
}

MachineLog *
EmulatorMachine::log() const
{
    return const_cast<MachineLog *>(&lines);
}

bool
EmulatorMachine::hasComposite() const
{
    for (const monitor_t &monitor : monitors) {
        if (monitor.mon_composite)
            return true;
    }
    return false;
}

QVariantList
EmulatorMachine::compositeColours() const
{
    const QStringList texts = { tr("Hue"), tr("Saturation"), tr("Brightness"), tr("Contrast"), tr("Sharpness") };
    QVariantList      colours;
    for (const CompositeColour &knob : compositeKnobs()) {
        colours << QVariantMap {
            { QStringLiteral("name"),     QString::fromLatin1(knob.name)                 },
            { QStringLiteral("text"),     texts.at(int(&knob - compositeKnobs().data())) },
            { QStringLiteral("from"),     knob.from                                      },
            { QStringLiteral("to"),       knob.to                                        },
            { QStringLiteral("value"),    *knob.value                                    },
            { QStringLiteral("standard"), knob.standard                                  }
        };
    }
    return colours;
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

Machine::PointerMode
EmulatorMachine::pointerMode() const
{
    return PointerMode(qBound(0, mouse_input_mode, 2));
}

void
EmulatorMachine::setPointerMode(PointerMode mode)
{
    mouse_input_mode         = int(mode);
    mouse_input_mode_initial = int(mode);
    config_save();
    guestInput.updateCursor();
    emit inputChanged();
}

bool
EmulatorMachine::canMouse() const
{
    return mouse_both_enabled() || mouse_type;
}

bool
EmulatorMachine::canTablet() const
{
    return mouse_both_enabled() || tablet_type;
}

Machine::TabletTool
EmulatorMachine::tabletTool() const
{
    return tablet_tool_type == 1 ? Pen : Puck;
}

void
EmulatorMachine::setTabletTool(TabletTool tool)
{
    tablet_tool_type = tool == Pen ? 1 : 0;
    config_save();
    emit inputChanged();
}

bool
EmulatorMachine::hasTabletTool() const
{
    return tablet_type && std::strstr(tablet_get_internal_name(tablet_type), "wacom");
}

bool
EmulatorMachine::keysNeedCapture() const
{
    return kbd_req_capture;
}

void
EmulatorMachine::setKeysNeedCapture(bool need)
{
    kbd_req_capture = need;
    config_save();
    emit inputChanged();
    emit hardwareChanged();
}

bool
EmulatorMachine::rightCtrlIsLeftAlt() const
{
    return rctrl_is_lalt;
}

void
EmulatorMachine::setRightCtrlIsLeftAlt(bool on)
{
    rctrl_is_lalt = on;
    config_save();
    emit inputChanged();
}

bool
EmulatorMachine::mouseEveryFrame() const
{
    return force_constant_mouse;
}

void
EmulatorMachine::setMouseEveryFrame(bool on)
{
    force_constant_mouse = on;
    mouse_update_sample_rate();
    config_save();
    emit inputChanged();
}

bool
EmulatorMachine::slowCpu() const
{
    return cpu_force_interpreter;
}

void
EmulatorMachine::setSlowCpu(bool slow)
{
    if (bool(cpu_force_interpreter) == slow)
        return;
    cpu_force_interpreter = slow;
    emit slowCpuChanged();
}

bool
EmulatorMachine::canSlowCpu() const
{
    return cpu_use_dynarec;
}

bool
EmulatorMachine::canTrace() const
{
#ifdef MTR_ENABLED
    return true;
#else
    return false;
#endif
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

QStringList
EmulatorMachine::slotBuses() const
{
    QStringList buses;
    if (machine_has_bus(machine, MACHINE_BUS_PCI))
        buses << QStringLiteral("PCI");
    if (machine_has_bus(machine, MACHINE_BUS_MCA))
        buses << QStringLiteral("MCA");
    if (machine_has_bus(machine, MACHINE_BUS_EISA))
        buses << QStringLiteral("EISA");
    return buses;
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

bool
EmulatorMachine::confirmRestart() const
{
    return confirm_reset;
}

void
EmulatorMachine::setConfirmRestart(bool ask)
{
    confirm_reset = ask;
    config_save_global_setting("Emulator", "confirm_reset");
    emit confirmChanged();
}

bool
EmulatorMachine::confirmTurnOff() const
{
    return confirm_exit && confirm_exit_cmdl;
}

void
EmulatorMachine::setConfirmTurnOff(bool ask)
{
    confirm_exit = ask;
    config_save_global_setting("Emulator", "confirm_exit");
    emit confirmChanged();
}

Machine::CloseAction
EmulatorMachine::closeAction() const
{
    const char         *kept = ini_get_string(config_get_ini(), closeSection, closeKey, nullptr);
    const QLatin1String action(kept ? kept : "");
    if (action == QLatin1String("keep_running"))
        return KeepRunning;
    if (action == QLatin1String("pause"))
        return PauseIt;
    if (action == QLatin1String("shut_down"))
        return ShutDown;
    return Ask;
}

void
EmulatorMachine::storeCloseAction(CloseAction action)
{
    static const char *const names[] = { nullptr, "keep_running", "pause", "shut_down" };
    if (action == Ask)
        ini_delete_var(config_get_ini(), closeSection, closeKey);
    else
        ini_set_string(config_get_ini(), closeSection, closeKey, names[action]);
    config_save();
    emit closeActionChanged();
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
EmulatorMachine::restart()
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
    close(ShutDown, false);
}

void
EmulatorMachine::sendCombination(const QList<uint16_t> &codes)
{
    /* Down in order, up the other way a moment later, through the same
       special cases as the keys typed */
    EmulatorKeyboard keyboard;
    const KeyRules   rules = EmulatorKeyboard::rules();
    for (uint16_t code : codes)
        sendKey(keyboard, true, code, rules);
    QTimer::singleShot(50, this, [codes, rules] {
        EmulatorKeyboard keyboard;
        for (auto code = codes.crbegin(); code != codes.crend(); ++code)
            sendKey(keyboard, false, *code, rules);
    });
}

void
EmulatorMachine::sendKeys(const QString &combination)
{
    if (combination == QLatin1String("ctrl_alt_del"))
        pc_send_cad();
    else if (combination == QLatin1String("ctrl_alt_esc"))
        pc_send_cae();
    else if (combination == QLatin1String("alt_tab"))
        sendCombination({ 0x38, 0x0f });
    else if (combination == QLatin1String("alt_f4"))
        sendCombination({ 0x38, 0x3e });
    else if (combination == QLatin1String("alt_enter"))
        sendCombination({ 0x38, 0x1c });
    else if (combination == QLatin1String("print_screen"))
        sendCombination({ 0x137 });
}

void
EmulatorMachine::typeClipboard()
{
    typing += keysForText(QGuiApplication::clipboard()->text());
    if (!typing.isEmpty() && !typist.isActive())
        typist.start();
}

void
EmulatorMachine::typeNext()
{
    if (typing.isEmpty()) {
        typist.stop();
        return;
    }
    const TypedKey     key   = typing.takeFirst();
    constexpr uint16_t shift = 0x2a;
    if (key.shift)
        keyboard_input(1, shift);
    keyboard_input(1, key.code);
    keyboard_input(0, key.code);
    if (key.shift)
        keyboard_input(0, shift);
}

void
EmulatorMachine::sendNmi()
{
    nmi_raise();
}

void
EmulatorMachine::releaseMouse()
{
    guestInput.setCaptured(false);
}

void
EmulatorMachine::setDialogOpen(bool open)
{
    /* As the preferences ask, the machine waits while a dialog is open */
    if (open && (do_auto_dialog_pause > 0))
        runctl_pause(RUN_PAUSE_DIALOG);
    else if (!open)
        runctl_resume(RUN_PAUSE_DIALOG);
    guestInput.setBlocked(open);
    emit blockedChanged(open);
}

void
EmulatorMachine::setComposite(const QString &knobName, double value)
{
    for (const CompositeColour &knob : compositeKnobs()) {
        if (knobName == QLatin1String(knob.name))
            *knob.value = qBound(knob.from, int(std::lround(value)), knob.to);
    }
    reloadComposite();
    emit compositeChanged();
}

void
EmulatorMachine::resetComposite()
{
    for (const CompositeColour &knob : compositeKnobs())
        *knob.value = knob.standard;
    reloadComposite();
    emit compositeChanged();
}

void
EmulatorMachine::keepComposite()
{
    for (const CompositeColour &knob : compositeKnobs())
        keptComposite[&knob - compositeKnobs().data()] = *knob.value;
    config_save();
}

void
EmulatorMachine::revertComposite()
{
    for (const CompositeColour &knob : compositeKnobs())
        *knob.value = keptComposite[&knob - compositeKnobs().data()];
    reloadComposite();
    emit compositeChanged();
}

void
EmulatorMachine::savePicture(const QImage &picture, int index, bool copy)
{
    if (picture.isNull())
        return;
    if (copy) {
        QGuiApplication::clipboard()->setImage(picture);
        emit screenshotTaken(QString(), index);
        return;
    }
    /* Named as the emulator names its own */
    char name[256] = {};
    plat_tempfile(name, nullptr, const_cast<char *>(".png"));
    const QString file = QDir(screenshotFolder()).filePath(QStringLiteral("Monitor_%1_%2").arg(index + 1).arg(QString::fromUtf8(name)));
    if (picture.save(file, "png"))
        emit screenshotTaken(file, index);
    else
        lines.markProblem(tr("The screenshot could not be saved as %1").arg(file), MachineLog::Error);
}

void
EmulatorMachine::screenshot(bool raw, bool copy, int index)
{
    MonitorFrames *source = frames(index);
    if (!source)
        return;
    /* The raw picture is the machine's own pixels, as they came */
    if (raw) {
        savePicture(source->frame(), index, copy);
        return;
    }
    const int tag = ++pictureTag;
    pictures.insert(tag, Asked { index, copy });
    source->askForPicture(tag);
}

void
EmulatorMachine::copyPicture(const QString &file)
{
    const QImage picture(file);
    if (!picture.isNull()) {
        QGuiApplication::clipboard()->setImage(picture);
        emit notice(tr("Screenshot copied"), QString(), QStringLiteral("copy"));
    }
}

void
EmulatorMachine::openScreenshotFolder()
{
    openFolder(screenshotFolder());
}

void
EmulatorMachine::openPrinterFolder()
{
    openFolder(QDir(QString::fromUtf8(usr_path)).filePath(QStringLiteral("printer")));
}

void
EmulatorMachine::openMachineFolder()
{
    openFolder(QString::fromUtf8(usr_path));
}

void
EmulatorMachine::openLogFile()
{
    if (hasLogFile())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromUtf8(log_path)));
}

bool
EmulatorMachine::hasLogFile() const
{
    return log_path[0] && QFileInfo::exists(QString::fromUtf8(log_path));
}

void
EmulatorMachine::setTracing(bool on)
{
#ifdef MTR_ENABLED
    if (isTracing == on)
        return;
    if (on) {
        mtr_init("trace.json");
        mtr_start();
    } else {
        mtr_stop();
        mtr_shutdown();
    }
    isTracing = on;
    emit tracingChanged();
    emit notice(on ? tr("Trace begun") : tr("Trace saved"), QString(), QString());
#else
    Q_UNUSED(on);
#endif
}

void
EmulatorMachine::openDocumentation()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(EMU_DOCS_URL)));
}

Machine::CloseStep
EmulatorMachine::closeStep() const
{
    /* The keys to free the mouse are the way out of a held mouse */
    if (guestInput.captured())
        return CloseRefused;
    if (isSupervised)
        return closeAction() == Ask ? CloseAsks : CloseNow;
    /* Nothing keeps it running without the library */
    return confirmTurnOff() && cpu_thread_run ? CloseConfirms : CloseNow;
}

void
EmulatorMachine::close(CloseAction action, bool remember)
{
    if (remember)
        storeCloseAction(action);
    if (!isSupervised || (action == Ask))
        action = ShutDown;

    guestInput.setCaptured(false);
    switch (action) {
        case KeepRunning:
            emit windowHideRequested();
            break;
        case PauseIt:
            runctl_pause(RUN_PAUSE_USER);
            emit windowHideRequested();
            break;
        default:
            qt_nvr_save();
            /* The CPU thread ends, then the app */
            runctl_request_stop();
            leave();
            break;
    }
}

void
EmulatorMachine::showLibrary()
{
    emit libraryRequested();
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
        connect(frames, &FrameSource::pictureTaken, this, [this](const QImage &picture, int tag) {
            if (pictures.contains(tag)) {
                const Asked asked = pictures.take(tag);
                savePicture(picture, asked.screen, asked.copy);
            }
        });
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
        guestInput.keyboardLost();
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
    /* Without a mouse the tablet takes over, and the other way round */
    if (!mouse_both_enabled()) {
        if (!mouse_type && (mouse_input_mode == 0))
            mouse_input_mode = 1;
        if (!tablet_type && (mouse_input_mode > 0))
            mouse_input_mode = 0;
    }
    guestInput.updateCursor();
    screenSettingsUpdated();
    emit hardwareChanged();
    emit compositeChanged();
    emit inputChanged();
    emit slowCpuChanged();
}

void
EmulatorMachine::preferencesUpdated()
{
    guestInput.reloadShortcuts();
    emit keysChanged();
    emit confirmChanged();
    emit barsChanged();
    screenSettingsUpdated();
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
    guestInput.setCaptured(false);
    leave();
}

void
EmulatorMachine::leave()
{
    emit shuttingDown();
    emit windowCloseRequested();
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
