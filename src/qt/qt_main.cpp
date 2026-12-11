/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Qt app's entry point: sets up Qt and the emulator, then runs
 *          a machine in its Qt Quick window, its Hardware page, or the
 *          Library, the VM manager.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *          Cacodemon345
 *          Teemu Korhonen
 *
 *          Copyright 2021 Joakim L. Gilje
 *          Copyright 2021-2022 Cacodemon345
 *          Copyright 2021-2022 Teemu Korhonen
 */
#include <QGuiApplication>
#include <QSurfaceFormat>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QIcon>
#include <QThread>
#include <QTimer>
#include <QString>
#include <QFile>

#ifdef Q_OS_MACOS
#    include <pthread/qos.h>
#endif

#ifdef QT_STATIC
/* Static builds need plugin imports */
#    include <QtPlugin>
Q_IMPORT_PLUGIN(QICOPlugin)
#    ifdef HAVE_QT_GIF_PLUGIN
Q_IMPORT_PLUGIN(QGifPlugin)
#    endif
#    ifdef HAVE_QT_JPEG_PLUGIN
Q_IMPORT_PLUGIN(QJpegPlugin)
#    endif
#    ifdef Q_OS_WINDOWS
Q_IMPORT_PLUGIN(QWindowsIntegrationPlugin)
#        ifdef USE_AUTOMATION
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#        endif
#    endif
#endif

extern "C" {
#include <86box/fs_name.h>
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/plat.h>
#include <86box/ui.h>
#include <86box/runctl.h>
#include <86box/video.h>
#include <86box/version.h>
#include <86box/renderdefs.h>
}

#ifdef Q_OS_WINDOWS
#    include "qt_winmanagerfilter.hpp"
#    include <86box/win.h>
#    include <shobjidl.h>
#    include <windows.h>
#endif

#include <thread>
#include <iostream>
#include <memory>

#include "qt_defs.hpp"
#include "qt_languages.hpp"
#include "qt_machine_host.hpp"
#include "qt_quick.hpp"
#include "qt_quick_appfront.hpp"
#include "qt_machine_window.hpp"
#include "qt_machine_strip.hpp"
#include "qt_hardware_page.hpp"
#include "qt_app_pages.hpp"
#include "qt_signal_quit.hpp"
#include "cocoa_mouse.hpp"
#include "qt_unixmanagerfilter.hpp"
#include "qt_util.hpp"
#include "qt_video_input.hpp"
#include "qt_vmmanager_clientsocket.hpp"
#include "qt_vmmanager_config.hpp"

extern QElapsedTimer elapsed_timer;

extern "C" {
#include <86box/keyboard.h>
#include <86box/timer.h>
#include <86box/nvr.h>
#ifndef Q_OS_MACOS
extern void exit_pause(void);
#endif

bool cpu_thread_running = false;
}

#ifdef Q_OS_MACOS
extern void exit_pause(void);
#endif

#include <locale.h>

extern int cpu_override;

#ifdef Q_OS_WINDOWS
bool acp_utf8 = false;

static void
keyboard_getkeymap()
{
    const LPCSTR  keyName   = "SYSTEM\\CurrentControlSet\\Control\\Keyboard Layout";
    const LPCSTR  valueName = "Scancode Map";
    unsigned char buf[32768];
    DWORD         bufSize;
    HKEY          hKey;
    int           j;
    UINT32       *bufEx2;
    int           scMapCount;
    UINT16       *bufEx;
    int           scancode_unmapped;
    int           scancode_mapped;

    /* First, prepare the default scan code map list which is 1:1.
     * Remappings will be inserted directly into it.
     * 512 bytes so this takes less memory, bit 9 set means E0
     * prefix.
     */
    for (j = 0; j < 512; j++)
        scancode_map[j] = j;

    /* Get the scan code remappings from:
    HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Keyboard Layout */
    bufSize = 32768;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, keyName, 0, 1, &hKey) == ERROR_SUCCESS) {
        if (RegQueryValueExA(hKey, valueName, NULL, NULL, buf, &bufSize) == ERROR_SUCCESS) {
            bufEx2     = (UINT32 *) buf;
            scMapCount = bufEx2[2];
            if ((bufSize != 0) && (scMapCount != 0)) {
                bufEx = (UINT16 *) (buf + 12);
                for (j = 0; j < scMapCount * 2; j += 2) {
                    /* Each scan code is 32-bit: 16 bits of remapped scan code,
                    and 16 bits of original scan code. */
                    scancode_unmapped = bufEx[j + 1];
                    scancode_mapped   = bufEx[j];

                    scancode_unmapped = convert_scan_code(scancode_unmapped);
                    scancode_mapped   = convert_scan_code(scancode_mapped);

                    /* Ignore source scan codes with prefixes other than E1
                       that are not E1 1D. */
                    if (scancode_unmapped != 0xFFFF)
                        scancode_map[scancode_unmapped] = scancode_mapped;
                }
            }
        }
        RegCloseKey(hKey);
    }
}

void
win_keyboard_handle(uint32_t scancode, int up, int e0, int e1)
{
    /* If it's not a scan code that starts with 0xE1 */
    if (e1) {
        if (scancode == 0x1D) {
            scancode = scancode_map[0x100]; /* Translate E1 1D to 0x100 (which would
                                               otherwise be E0 00 but that is invalid
                                               anyway).
                                               Also, take a potential mapping into
                                               account. */
        } else
            scancode = 0xFFFF;
        if (scancode != 0xFFFF)
            keyboard_input(!up, scancode);
    } else {
        if (e0)
            scancode |= 0x100;

        /* Translate the scan code to 9-bit */
        scancode = convert_scan_code(scancode);

        /* Remap it according to the list from the Registry */
        if ((scancode < (sizeof(scancode_map) / sizeof(scancode_map[0]))) && (scancode != scancode_map[scancode])) {
            // pclog("Scan code remap: %03X -> %03X\n", scancode, scancode_map[scancode]);
            scancode = scancode_map[scancode];
        }

        /* If it's not 0xFFFF, send it to the emulated
           keyboard.
           We use scan code 0xFFFF to mean a mapping that
           has a prefix other than E0 and that is not E1 1D,
           which is, for our purposes, invalid. */

        /* Translate right CTRL to left ALT if the user has so
           chosen. */
        if ((scancode == 0x11d) && rctrl_is_lalt)
            scancode = 0x038;

        /* Normal scan code pass through, pass it through as is if
           it's not an invalid scan code. */
        if (scancode != 0xFFFF)
            keyboard_input(!up, scancode);
    }
}
#endif

void
main_thread_fn()
{
    QThread::currentThread()->setPriority(QThread::HighestPriority);
#ifdef Q_OS_MACOS
    /* QoS class, not just pthread priority: without it this thread is
       E-core-eligible and its sleeps are coalescible, which measurably
       destabilizes realtime pacing under render load. */
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    plat_set_thread_name(nullptr, "main_thread");
    runctl_thread_run_loop(nullptr);

    cpu_thread_running = false;
    for (uint8_t i = 1; i < GFXCARD_MAX; i++) {
        if (gfxcard[i]) {
            ui_deinit_monitor(i);
            plat_delay_ms(500);
        }
    }
    QTimer::singleShot(0, QCoreApplication::instance(), []() { QCoreApplication::processEvents(); QCoreApplication::quit(); });
}

static std::thread *main_thread;

/* Runs the machine until its window closes: resets it, starts its thread,
   then stops it once the app ends. started() runs once it is reset. */
static int
runEmulator(QGuiApplication &app, const std::function<void()> &started)
{
    QTimer onesec;
    QObject::connect(&onesec, &QTimer::timeout, &app, [] {
        pc_onesec();
    });
    onesec.setTimerType(Qt::PreciseTimer);
    onesec.start(1000);

    /* Initialize the rendering window, or fullscreen. */
    QTimer::singleShot(0, &app, [started] {
        plat_set_thread_name(nullptr, "qt_thread");

        pc_reset_hard_init();
        started();

        /* The VNC renderer starts paused until a client connects. */
#ifdef USE_VNC
        if (vid_api == RENDERER_VNC)
            runctl_pause(RUN_PAUSE_REMOTE);
#endif

        cpu_thread_running = true;
        runctl_thread_starting();
        main_thread = new std::thread(main_thread_fn);
    });

    const auto ret = app.exec();
    runctl_request_stop();
    main_thread->join();
    pc_close(nullptr);
    endblit();
    return ret;
}

/* What a VM manager asks of the machine, by the app's command names where
   the window asks first */
template <typename Socket, typename Reset>
static void
followManager(Socket &socket, EmulatorMachine *machine, Reset reset)
{
    QObject::connect(&socket, &Socket::showsettings, machine, [machine] { machine->openHardware(); });
    QObject::connect(&socket, &Socket::pause, machine, [machine] { machine->setPaused(!machine->paused()); });
    QObject::connect(&socket, reset, machine, [machine] { emit machine->commandTriggered(QStringLiteral("hard_reset")); });
    QObject::connect(&socket, &Socket::request_shutdown, machine, [machine] { emit machine->commandTriggered(QStringLiteral("shut_down")); });
    QObject::connect(&socket, &Socket::force_shutdown, machine, [machine] { emit machine->commandTriggered(QStringLiteral("turn_off")); });
    QObject::connect(&socket, &Socket::ctrlaltdel, machine, [] { pc_send_cad(); });
}

/* The machine in its Qt Quick window, with the VM managers' sockets */
static int
runQuickMachine(QGuiApplication &app, MachineWindowHost &host)
{
    if (!host.open())
        return 1;
    EmulatorMachine *machine = host.machine();

    /* The device strip: the devices the window shows, and the hooks they hear */
    MachineStrip strip(machine);
    machine->setDevices(strip.devices());
    host.setStrip(&strip);

    UnixManagerSocket socket;
    if (qgetenv("86BOX_MANAGER_SOCKET").size()) {
        followManager(socket, machine, &UnixManagerSocket::resetVM);
        host.managerEvents()->installEventFilter(&socket);
        socket.connectToServer(qgetenv("86BOX_MANAGER_SOCKET"));
    }

#ifdef Q_OS_WINDOWS
    /* The Windows VM manager's messages, which name the machine's window */
    WindowsManagerFilter windowsManager;
    if (source_hwnd) {
        const auto manager = HWND(uintptr_t(source_hwnd));
        const auto handle  = LPARAM(host.windowId());
        followManager(windowsManager, machine, &WindowsManagerFilter::reset);
        QObject::connect(&windowsManager, &WindowsManagerFilter::dialogstatus, [manager, handle](bool open) {
            PostMessage(manager, WM_SENDDLGSTATUS, WPARAM(open ? 1 : 0), handle);
        });
        app.installNativeEventFilter(&windowsManager);
        /* The window's dialogs block it as the manager hears */
        host.managerEvents()->installEventFilter(&windowsManager);
        /* And hears when it pauses or goes on */
        QObject::connect(&host, &MachineWindowHost::pausedChanged, [manager, handle](bool paused) {
            PostMessage(manager, WM_SENDSTATUS, WPARAM(paused ? 1 : 0), handle);
        });
        PostMessage(manager, WM_SENDHWND, WPARAM(unique_id), handle);
        QObject::connect(&app, &QCoreApplication::destroyed, [manager, handle](QObject *) { PostMessage(manager, WM_HAS_SHUTDOWN, 0, handle); });
    }
#endif

    VMManagerClientSocket manager_socket;
    if (qgetenv("VMM_86BOX_SOCKET").size()) {
        manager_socket.IPCConnect(qgetenv("VMM_86BOX_SOCKET"));
        followManager(manager_socket, machine, &VMManagerClientSocket::resetVM);
        QObject::connect(&manager_socket, &VMManagerClientSocket::vmmSupervisedChanged, machine, &EmulatorMachine::setSupervised);
        QObject::connect(&manager_socket, &VMManagerClientSocket::globalConfigurationReloaded, &host, &MachineWindowHost::applyGlobalSettings);
        QObject::connect(&manager_socket, &VMManagerClientSocket::showWindow, machine, &Machine::windowShowRequested);
        /* The Library's Change hardware… at a part */
        QObject::connect(&manager_socket, &VMManagerClientSocket::showHardwareAt, machine, &EmulatorMachine::openHardware);
        /* The Library's Insert an image…, which the window does over the
           machine, as from its own drive menu */
        QObject::connect(&manager_socket, &VMManagerClientSocket::insertImage, machine, [machine](const QString &drive, const QString &image) {
            emit machine->windowShowRequested();
            emit machine->imageAsked(drive, image);
        });
        QObject::connect(machine, &EmulatorMachine::libraryRequested, &manager_socket, &VMManagerClientSocket::showManager);
        QObject::connect(&host, &MachineWindowHost::configurationChanged, &manager_socket, &VMManagerClientSocket::configurationChanged);
        QObject::connect(&host, &MachineWindowHost::globalConfigurationChanged, &manager_socket, &VMManagerClientSocket::globalConfigurationChanged);
        QObject::connect(&host, &MachineWindowHost::pausedChanged, &manager_socket, [&manager_socket](bool paused) {
            manager_socket.clientRunningStateChanged(paused ? VMManagerProtocol::RunningState::Paused : VMManagerProtocol::RunningState::Running);
        });
        host.managerEvents()->installEventFilter(&manager_socket);
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &manager_socket, [&manager_socket](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive)
                manager_socket.windowActivated();
        });

        manager_socket.sendWinIdMessage(host.windowId());
        /* From its Hardware page it said it waits; now it runs */
        manager_socket.clientRunningStateChanged(machine->paused() ? VMManagerProtocol::RunningState::Paused
                                                                   : VMManagerProtocol::RunningState::Running);
    }

    /* Preferences, About and the tools open in this process, with a
       Library or without. After each saved change the machine's window
       takes the settings, and the VM manager passes them on. */
    AppPages pages;
    pages.preferences = [&host](const QString &section) {
        /* The machine window's after-save entry; the manager hears of it
           through the host */
        quick::openPreferences([&host] { host.settingsSaved(MachineWindowHost::Saved::GlobalSettings); }, section);
    };
    pages.about        = quick::openAbout;
    pages.memoryViewer = quick::openMemoryViewer;
    pages.slotList     = quick::openSlotList;
    pages.follow(machine);

    /* AppPages leaves Hardware to the machine's window. The single call
       site of Change hardware…, from the window or a manager's
       showsettings: the Hardware page in this process, which saves as the
       old Settings did. */
    EmulatorRestart restart([&host] { host.settingsSaved(MachineWindowHost::Saved::MachineSettings); });
    QObject::connect(machine, &Machine::hardwareRequested, &host, [&restart, &host](const QString &section) {
        quick::openHardware(&restart, [&host] { host.settingsSaved(MachineWindowHost::Saved::MachineSettings); }, section);
    });

    const int ret = runEmulator(app, [] {});
    host.setStrip(nullptr);
    socket.close();
    return ret;
}

#ifdef Q_OS_WINDOWS
/* Whether the WinBox manager, which is no longer supported, runs this
   machine: its main window with its toolbar, list, status bar and pages */
static bool
underWinBox()
{
#    if defined(EMU_BUILD_NUM) && (EMU_BUILD_NUM == 5624)
    return true;
#    else
    HWND winbox = FindWindowW(L"TWinBoxMain", NULL);
    return winbox && FindWindowExW(winbox, NULL, L"TToolBar", NULL) && FindWindowExW(winbox, NULL, L"TListBox", NULL)
        && FindWindowExW(winbox, NULL, L"TStatusBar", NULL)
        /* Holds a TTabSheet even on machine pages */
        && (winbox = FindWindowExW(winbox, NULL, L"TPageControl", NULL)) && FindWindowExW(winbox, NULL, L"TTabSheet", NULL);
#    endif
}
#endif

int
main(int argc, char *argv[])
{
    fs_codepage_init();
#ifdef Q_OS_WINDOWS
    /* Check if Windows supports UTF-8 */
    if (GetACP() == CP_UTF8)
        acp_utf8 = 1;
    else
        acp_utf8 = 0;
#endif
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication::setAttribute(Qt::AA_UseDesktopOpenGL);

    QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
    fmt.setSwapInterval(0);
    fmt.setProfile(QSurfaceFormat::OpenGLContextProfile::CoreProfile);
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
#ifdef Q_OS_MACOS
    fmt.setVersion(4, 1);
#else
    fmt.setVersion(3, 2);
#endif
    QSurfaceFormat::setDefaultFormat(fmt);

    QGuiApplication app(argc, argv);
    /* Before pc_init_modules() starts SDL, which would take the signals */
    signalquit::install(&app);
    QLocale::setDefault(QLocale::C);
    setlocale(LC_NUMERIC, "C");

#ifdef Q_OS_WINDOWS
    if (QFile(QGuiApplication::applicationDirPath() + "/opengl32.dll").exists()) {
        qputenv("QT_OPENGL_DLL", QFileInfo(QGuiApplication::applicationDirPath() + "/opengl32.dll").absoluteFilePath().toUtf8());
    }
#endif

    app.setApplicationName(EMU_NAME);
    Q_INIT_RESOURCE(qt_resources);
    Q_INIT_RESOURCE(qt_translations);

#ifdef __APPLE__
    CocoaEventFilter cocoafilter;
    app.installNativeEventFilter(&cocoafilter);
#endif
    elapsed_timer.start();

    for (size_t i = 0; i < sizeof(scancode_map) / sizeof(scancode_map[0]); i++)
        scancode_map[i] = i;

#ifdef Q_OS_WINDOWS
    keyboard_getkeymap();
#endif

    /* The machine's window; it shows the emulator's messages from the start */
    auto quickMachine = std::make_unique<MachineWindowHost>();
    MachineHost::install(quickMachine.get());

    if (!pc_init(argc, argv)) {
        return 0;
    }

    /* The library and the gallery have their own windows. The Hardware page
       alone keeps the machine's, for Start. */
    if (start_vmm || qEnvironmentVariableIsSet("BEIGEBOX_UI_GALLERY"))
        quickMachine.reset();
    /* Started by the Library, which let it in: its first window shows in
       front */
    else if (qEnvironmentVariableIsSet("VMM_86BOX_SOCKET"))
        AppFront::take();
    /* Its settings are loaded now: they decide how all its windows draw,
       the Hardware page's for Start too */
    if (quickMachine)
        MachineWindowHost::prepareGraphics();

    qt_video_input_init();

#ifdef HAS_COLOR_SCHEME_HINT
    /* The configuration is loaded now, so apply the color scheme from it */
    util::applyColorScheme();
#endif

#ifndef RELEASE_BUILD
    fprintf(stderr, "Qt: version %s, platform \"%s\"\n", qVersion(), QGuiApplication::platformName().toUtf8().data());
#endif
    Languages::loadTranslators(&app);
#ifdef Q_OS_WINDOWS
    QGuiApplication::setFont(Languages::uiFont());
    SetCurrentProcessExplicitAppUserModelID(L"86Box.86Box");
#endif

#ifndef Q_OS_MACOS
    app.setWindowIcon(QIcon(EMU_ICON_PATH));
#    ifdef Q_OS_UNIX
    app.setDesktopFileName("net.86box.86Box");
#    endif
#endif

    /* Developer switch: show the gallery of the Qt Quick controls instead */
    if (qEnvironmentVariableIsSet("BEIGEBOX_UI_GALLERY"))
        return quick::runGallery();

    /* The Library gets a missing ROM set itself */
    if (start_vmm) {
        VMManagerConfig::migratePreferences();
        return quick::runLibrary();
    }

    if (!pc_init_roms()) {
        quickMachine->messages()->noRoms();
        return 6;
    }

    pc_init_modules();

    for (int i = 0; i < argc; i++) {
        if (!strcasecmp(argv[i], "--assume_copied_vm")) {
            util::storeCurrentUuid();
            util::generateNewMacAdresses();
            break;
        }
        if (!strcasecmp(argv[i], "--assume_moved_vm")) {
            util::storeCurrentUuid();
            break;
        }
    }

    // UUID / copy / move detection
    if (!util::compareUuid()) {
        switch (quickMachine->messages()->askArrival()) {
            case EmulatorMessages::Arrival::Copied:
                util::storeCurrentUuid();
                util::generateNewMacAdresses();
                break;
            case EmulatorMessages::Arrival::Moved:
                util::storeCurrentUuid();
                break;
            default:
                break;
        }
    }

#ifdef Q_OS_WINDOWS
    if (underWinBox() && !quickMachine->messages()->startUnderWinBox())
        return 0;
#endif

    if (settings_only) {
        VMManagerClientSocket manager_socket;
        std::function<void()> saved;
        if (qgetenv("VMM_86BOX_SOCKET").size()) {
            manager_socket.IPCConnect(qgetenv("VMM_86BOX_SOCKET"));
            manager_socket.clientRunningStateChanged(VMManagerProtocol::RunningState::PausedWaiting);
            /* The manager shows each change as it is saved */
            saved = [&manager_socket] { manager_socket.configurationChanged(); };
        }
        /* The Hardware page saves each change itself; Start goes on to run
           the machine as if --settings had not been given */
        if (!quick::runHardware(saved, settings_at ? QString::fromLocal8Bit(settings_at) : QString()))
            return 0;
        settings_only = 0;
    }

    /* Warn the user about unsupported configs */
    if (cpu_override && !quickMachine->messages()->startUnfilteredCpu())
        return 0;

#ifdef Q_OS_MACOS
    exit_pause();
#endif

#ifdef Q_OS_WINDOWS
    // On Win32 the accuracy of Sleep() depends on the timer resolution, which can be set by calling timeBeginPeriod
    // https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timebeginperiod
    exit_pause();
    timeBeginPeriod(1);
    atexit([]() -> void { timeEndPeriod(1); });
#endif

    return runQuickMachine(app, *quickMachine);
}

/* The machine's input lets go of the keyboard in qt_machine_*input.cpp */
void
plat_clean_up(void)
{
}
