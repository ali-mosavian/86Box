/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineWindowHost: the emulator's hooks, the messages' own
 *          window and the machine's window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_window.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <iterator>

#include "qt_machine_appsettings.hpp"
#include "qt_machine_graphics.hpp"
#include "qt_machine_restart.hpp"
#include "qt_quick.hpp"

#if defined __unix__ && !defined __HAIKU__
#    include "x11_util.h"
#    ifdef XKBCOMMON
#        ifdef XKBCOMMON_X11
#            include "xkbcommon_x11_keyboard.hpp"
#        endif
#        ifdef WAYLAND
#            include "xkbcommon_wl_keyboard.hpp"
#        endif
#    endif
#endif

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/midi.h>
#include <86box/plat.h>
#include <86box/renderdefs.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/version.h>
#include <86box/video.h>
#include <86box/vid_video_input.h>
#ifdef USE_VNC
#    include <86box/vnc.h>
#endif

void qt_blit(int x, int y, int w, int h, int monitor_index);

/* Set by qt_main while the machine's thread runs */
extern bool cpu_thread_running;
}

namespace {

/* The status bar hooks go nowhere while there is no device strip */
class NoStrip final : public StripSink {
public:
    void devicesChanged() override { }
    void tipChanged(int) override { }
    void textChanged(const QString &) override { }
    void indicatorsChanged() override { }
    void mediaChanged(int, const QString &) override { }
};

NoStrip noStrip;

/* The sound's system and output, to see them change */
QByteArray
soundOutputNow()
{
    return QByteArray::number(sound_backend_current) + '/' + sound_output_device;
}

bool
platformIs(const char *name)
{
    return QGuiApplication::platformName().contains(QLatin1String(name));
}

QVariant
object(QObject *value)
{
    return QVariant::fromValue(value);
}

}

MachineWindowHost::MachineWindowHost(QObject *parent)
    : QObject(parent)
    , stripSink(&noStrip)
{
    connect(scene.messages.messages(), &Messages::currentChanged, this, &MachineWindowHost::showMessagesAlone);
    scene.messages.setRestart(MachineRestart::prepare(), MachineRestart::keepsProcess());
}

MachineWindowHost::~MachineWindowHost()
{
    if (MachineHost::current() == this)
        MachineHost::install(nullptr);
    live = nullptr;
}

bool
MachineWindowHost::supported()
{
    /* The desktops whose keys and mouse the machine's input takes: each
       platform's own way, in its qt_machine_*input.cpp */
    static const char *const platforms[] = { "xcb", "wayland", "eglfs", "windows", "cocoa", "haiku" };
    return std::any_of(std::begin(platforms), std::end(platforms), platformIs);
}

void
MachineWindowHost::prepareGraphics()
{
    static bool prepared = false;
    if (prepared)
        return;
    prepared = true;
    MachineGraphics::apply(MachineGraphics::choose(config_renderer_name(), MachineGraphics::available), video_vsync, video_vk_device);
}

void
MachineWindowHost::onGui(std::function<void()> work)
{
    if (QThread::currentThread() == thread())
        work();
    else
        QMetaObject::invokeMethod(this, std::move(work), Qt::QueuedConnection);
}

void
MachineWindowHost::showMessagesAlone()
{
    /* While the machine's window is shown, its own dialog shows them */
    const bool alone = !window || !window->isVisible();
    if (messageWindow) {
        messageWindow->setProperty("shownElsewhere", !alone);
        return;
    }
    if (!alone || !scene.messages.messages()->current())
        return;
    /* A message can come before the machine's window */
    prepareGraphics();
    messageWindow = quick::loadWindow(&scene.engine, "MessageWindow",
                                      {
                                          { QStringLiteral("messages"),    object(scene.messages.messages()) },
                                          { QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME)  }
    });
}

bool
MachineWindowHost::open()
{
#ifdef XKBCOMMON
#    ifdef XKBCOMMON_X11
    if (platformIs("xcb"))
        xkbcommon_x11_init();
#    endif
#    ifdef WAYLAND
    if (platformIs("wayland"))
        xkbcommon_wl_init();
#    endif
#endif

    scene.machine    = std::make_unique<EmulatorMachine>(&scene.messages);
    live             = scene.machine.get();
    videoInputFfmpeg = video_input_ffmpeg;
    soundOutput      = soundOutputNow();
    applyRenderer();
    prepareGraphics();

    window = quick::loadWindow(&scene.engine, "MachineWindow",
                               {
                                   { QStringLiteral("machine"),     object(scene.machine.get())      },
                                   { QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME) }
    });
    if (!window)
        return false;

    EmulatorInput *input = scene.machine->emulatorInput();
    input->watch(window);
    /* The other screens' windows take the app's command keys too */
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this, input](QWindow *focused) {
        if (focused && (focused != messageWindow))
            input->watch(focused);
    });

    connect(scene.machine.get(), &EmulatorMachine::blockedChanged, this, [this](bool blocked) {
        QEvent event(blocked ? QEvent::WindowBlocked : QEvent::WindowUnblocked);
        QCoreApplication::sendEvent(&blockedEvents, &event);
    });
    connect(scene.machine->closeFlow(), &EmulatorCloseFlow::shuttingDown, this, &MachineWindowHost::keepPlace);
    connect(window, &QWindow::visibleChanged, this, &MachineWindowHost::showMessagesAlone);
    connect(scene.machine.get(), &Machine::fullScreenChanged, this, &MachineWindowHost::applySystemKeys);
    /* A keyboard grab holds only while the window is the active one */
    connect(window, &QWindow::activeChanged, this, &MachineWindowHost::applySystemKeys);

    placeWindow();
    applySystemKeys();
#if defined __unix__ && !defined __HAIKU__
    /* Each machine groups apart in the desktop's task bar */
    if (platformIs("xcb"))
        set_wm_class(window->winId(), vm_name);
#endif

    startAtFirstPicture();
    return true;
}

void
MachineWindowHost::placeWindow()
{
    if (window_remember) {
        if (window_w == 0)
            window_w = 320;
        if (window_h == 0)
            window_h = 200;
        /* Wayland places windows itself */
        if (!platformIs("wayland"))
            window->setPosition(window_x, window_y);
        if (vid_resize == 1)
            window->resize(window_w, window_h + qRound(window->property("barsHeight").toReal()));
    }
    if (window_remember && monitor_settings[0].mon_window_maximized)
        window->showMaximized();
    else
        window->show();
}

void
MachineWindowHost::keepPlace()
{
    if (!window_remember || video_fullscreen || !window)
        return;
    if (window->visibility() == QWindow::Windowed) {
        window_w = window->width();
        window_h = window->height() - qRound(window->property("barsHeight").toReal());
        if (!platformIs("wayland")) {
            window_x = window->x();
            window_y = window->y();
        }
    }
    /* With the other screens' windows' places, which they keep as they move */
    config_save();
}

void
MachineWindowHost::startAtFirstPicture()
{
    /* Once the first picture is there, so the display mode fits it */
    auto first = std::make_shared<QMetaObject::Connection>();
    *first     = connect(
        scene.machine->frames(0), &FrameSource::frameReady, this, [this, first] {
            disconnect(*first);
            if (AppSettings::capturesAtStart(mouse_capture_mode) && scene.machine->mouse()->canCapture())
                scene.machine->emulatorInput()->setCaptured(true);
            if (!start_in_fullscreen)
                return;
            start_in_fullscreen = 0;
            QTimer::singleShot(100, this, [this] { scene.machine->setFullScreen(true); });
        },
        Qt::QueuedConnection);
}

void
MachineWindowHost::setStrip(StripSink *strip)
{
    stripSink = strip ? strip : &noStrip;
}

void
MachineWindowHost::settingsSaved(Saved what)
{
    switch (what) {
        case Saved::MachineSettings:
            applyRenderer();
            emit configurationChanged();
            break;
        case Saved::GlobalSettings:
            applyGlobalSettings();
            emit globalConfigurationChanged();
            break;
    }
}

void
MachineWindowHost::applyRenderer()
{
#ifdef USE_VNC
    /* The VNC renderer sends the frames to its server instead; the machine
       starts paused until a client connects */
    const bool vnc = vid_api == RENDERER_VNC;
    if (vnc == vncServing)
        return;
    startblit();
    if (vnc)
        vncServing = vnc_init(nullptr);
    else {
        vnc_close();
        vncServing = false;
    }
    if (!vncServing)
        video_setblit(qt_blit);
    endblit();
#else
    video_setblit(qt_blit);
#endif
}

void
MachineWindowHost::applySystemKeys()
{
    if (window && scene.machine)
        scene.machine->emulatorInput()->takeSystemKeys(window, AppSettings::guestTakesSystemKeys(system_keys, video_fullscreen));
}

void
MachineWindowHost::applySoundOutput()
{
    const QByteArray output = soundOutputNow();
    if (output == soundOutput)
        return;
    soundOutput = output;
    if (sound_output_is_open())
        sound_reopen_output();
}

void
MachineWindowHost::applyGlobalSettings()
{
    quick::applySettings(&scene.engine);
    /* A machine without a screen size, shape, renderer and the rest of its
       own takes the app's new ones */
    const int followed = config_follow_app();
    applyRenderer();
    applySystemKeys();
    applySoundOutput();
    /* It plays to the app's new MIDI output at once */
    if ((followed & CONFIG_FOLLOWS_MIDI_OUT) && cpu_thread_running)
        runctl_call_wait([](void *) { midi_config_changed(); }, nullptr);

    /* A new FFmpeg for the video input applies to a running input */
    const QByteArray ffmpeg(video_input_ffmpeg);
    if (videoInputFfmpeg != ffmpeg) {
        videoInputFfmpeg = ffmpeg;
        if (cpu_thread_running && (video_input_mode == VIDEO_INPUT_FILE || video_input_mode == VIDEO_INPUT_STREAM))
            runctl_call_wait([](void *) { video_input_apply(); }, nullptr);
    }

    if (scene.machine)
        scene.machine->preferencesUpdated();
}

int
MachineWindowHost::box(int flags, const QString &header, const QString &text)
{
    return scene.messages.box(flags, header, text);
}

bool
MachineWindowHost::confirmUnsupported(const ui_unsupported_hardware_t *items, int count, bool machineMissing)
{
    switch (scene.messages.confirmUnsupported(items, count, machineMissing)) {
        case EmulatorMessages::StartAnswer::Start:
            return true;
        case EmulatorMessages::StartAnswer::ChangeHardware:
            /* Loaded without them, then the hardware alone, as the
               library's Hardware does */
            settings_only = 1;
            return true;
        default:
            return false;
    }
}

void
MachineWindowHost::wait(const QString &message, int total, int (*poll)(void *arg), void *arg)
{
    scene.messages.wait(message, total, poll, arg);
}

void
MachineWindowHost::blit(int x, int y, int width, int height, int monitor)
{
    EmulatorMachine *machine = live.load();
    MonitorFrames   *frames  = machine ? machine->frames(monitor) : nullptr;
    if (frames)
        frames->blit(x, y, width, height);
    else
        video_blit_complete_monitor(monitor);
}

void
MachineWindowHost::resize(int width, int height, int monitor)
{
    onGui([this, width, height, monitor] {
        if (scene.machine)
            scene.machine->resize(width, height, monitor);
    });
}

void
MachineWindowHost::monitorAdded(int monitor)
{
    onGui([this, monitor] {
        if (scene.machine)
            scene.machine->monitorAdded(monitor);
    });
}

void
MachineWindowHost::monitorRemoved(int monitor)
{
    onGui([this, monitor] {
        if (scene.machine)
            scene.machine->monitorRemoved(monitor);
    });
}

void
MachineWindowHost::captureMouse(bool on)
{
    onGui([this, on] {
        if (scene.machine)
            scene.machine->emulatorInput()->setCaptured(on);
    });
}

void
MachineWindowHost::runStateChanged()
{
    if (scene.machine)
        scene.machine->runStateUpdated();
    emit pausedChanged(runctl_state() == RUN_PAUSED);
}

void
MachineWindowHost::speedChanged()
{
    onGui([this] {
        if (scene.machine)
            scene.machine->speedUpdated();
    });
}

void
MachineWindowHost::hardResetCompleted()
{
    onGui([this] {
        if (scene.machine)
            scene.machine->hardwareUpdated();
    });
}

void
MachineWindowHost::poweredOff()
{
    onGui([this] {
        if (scene.machine)
            scene.machine->poweredOff();
    });
}

WId
MachineWindowHost::windowId() const
{
    return window ? window->winId() : 0;
}

StripSink *
MachineWindowHost::strip()
{
    return stripSink.load();
}
