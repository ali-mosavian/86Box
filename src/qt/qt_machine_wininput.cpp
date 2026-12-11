/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine's input on Windows. The keys come from a low-level
 *          keyboard hook, or from raw input where the hook is off, read on
 *          a thread of their own so a busy window never holds them up; the
 *          window's own key events only drive the app's commands. The hook
 *          holds back the desktop's shortcuts while the machine takes them,
 *          and the media keys where the app says this computer ignores
 *          them. Raw input also brings the joysticks; the mouse's raw
 *          movement has a thread of its own while it is captured. The
 *          drives' media notices come as window messages too.
 *          See qt_machine_hostinput.hpp and qt_machine_pointer.hpp.
 *
 *          The raw mouse is SDL3's way, as the widget window had it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hostinput.hpp"
#include "qt_machine_pointer.hpp"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QRectF>
#include <QWindow>

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

#include <windows.h>
#include <dbt.h>

/* NEXTRAWINPUTBLOCK aligns by QWORD, which neither Microsoft's windows.h nor
   MinGW's defines (sspi.h does, with this same type) */
typedef ULONG64 QWORD;

extern "C" {
#include <86box/86box.h>
#include <86box/cdrom.h>
#include <86box/mouse.h>
#include <86box/plat.h>

void win_joystick_handle(PRAWINPUT raw);
}

/* In qt_main.cpp: through the registry's scan code map to the emulator */
extern void win_keyboard_handle(uint32_t scancode, int up, int e0, int e1);

namespace {

/* The media keys USB keyboards send with no scan code, and the E0 codes
   the guest gets for them */
struct MediaKey {
    DWORD    virtualKey;
    uint32_t code;
};

constexpr MediaKey mediaKeys[] = {
    { VK_MEDIA_PLAY_PAUSE,    0x22 },
    { VK_MEDIA_STOP,          0x24 },
    { VK_VOLUME_UP,           0x30 },
    { VK_VOLUME_DOWN,         0x2e },
    { VK_VOLUME_MUTE,         0x20 },
    { VK_MEDIA_NEXT_TRACK,    0x19 },
    { VK_MEDIA_PREV_TRACK,    0x10 },
    { VK_LAUNCH_MEDIA_SELECT, 0x6d },
    { VK_LAUNCH_MAIL,         0x6c },
    { VK_LAUNCH_APP1,         0x6b },
    { VK_LAUNCH_APP2,         0x21 },
    { VK_BROWSER_BACK,        0x6a },
    { VK_BROWSER_FORWARD,     0x69 },
    { VK_BROWSER_STOP,        0x68 },
    { VK_BROWSER_HOME,        0x32 },
    { VK_BROWSER_SEARCH,      0x65 },
    { VK_BROWSER_REFRESH,     0x67 },
    { VK_BROWSER_FAVORITES,   0x66 },
    { VK_HELP,                0x3b },
};

const MediaKey *
mediaKey(DWORD virtualKey)
{
    for (const MediaKey &key : mediaKeys) {
        if (key.virtualKey == virtualKey)
            return &key;
    }
    return nullptr;
}

/* The desktop's own shortcuts: Alt or Ctrl with Esc or Tab, Alt with Space
   or F4, the Windows and menu keys */
bool
desktopShortcut(const KBDLLHOOKSTRUCT &key, bool ctrlDown)
{
    const bool press = !(key.flags & (LLKHF_UP | LLKHF_EXTENDED));
    const bool alt   = key.flags & LLKHF_ALTDOWN;
    switch (key.scanCode) {
        case 0x01: /* Esc */
        case 0x0f: /* Tab */
            return press && (alt || ctrlDown);
        case 0x39: /* Space */
        case 0x3e: /* F4 */
            return press && alt;
        case 0x5b: /* Windows keys and the menu key */
        case 0x5c:
        case 0x5d:
            return key.flags & LLKHF_EXTENDED;
        default:
            return false;
    }
}

/* A key to the emulator, which takes keys from one thread at a time */
void
sendKey(uint32_t scancode, int up, int e0, int e1)
{
    std::lock_guard<std::mutex> guard(HostInput::keyLock());
    win_keyboard_handle(scancode, up, e0, e1);
}

void
rawKeyboard(const RAWKEYBOARD &key)
{
    sendKey(key.MakeCode, key.Flags & RI_KEY_BREAK, key.Flags & RI_KEY_E0, key.Flags & RI_KEY_E1);
}

void
notifyDrives(ULONG unitmask, int empty)
{
    if (!(unitmask & cdrom_assigned_letters))
        return;
    for (int i = 0; i < CDROM_NUM; i++) {
        cdrom_t *dev = &cdrom[i];
        if ((dev->host_letter != 0xff) && (unitmask & (1 << dev->host_letter))) {
            if (empty)
                cdrom_set_empty(dev);
            else
                cdrom_update_status(dev);
        }
    }
}

/* A CD or DVD went in or out of one of this computer's drives */
void
deviceChanged(WPARAM wParam, LPARAM lParam)
{
    if ((wParam != DBT_DEVICEARRIVAL) && (wParam != DBT_DEVICEREMOVECOMPLETE))
        return;
    const auto *header = reinterpret_cast<PDEV_BROADCAST_HDR>(lParam);
    if (header->dbch_devicetype != DBT_DEVTYP_VOLUME)
        return;
    const auto *volume = reinterpret_cast<PDEV_BROADCAST_VOLUME>(lParam);
    if (volume->dbcv_flags & DBTF_MEDIA)
        notifyDrives(volume->dbcv_unitmask, wParam == DBT_DEVICEREMOVECOMPLETE);
}

class WindowsInput final : public HostInput, public QAbstractNativeEventFilter {
public:
    explicit WindowsInput(std::function<bool()> guestHasKeyboard)
        : hasKeyboard(std::move(guestHasKeyboard))
    {
        current = this;
        /* A debugger stalls on a low-level hook: raw input instead */
        if (IsDebuggerPresent()) {
            pclog("WARNING: Debugger detected, forcing raw input\n");
            hook_enabled = 0;
        }
        ready  = CreateEvent(nullptr, TRUE, FALSE, nullptr);
        thread = CreateThread(nullptr, 0, readKeys, this, 0, &threadId);
        if (thread)
            WaitForSingleObject(ready, INFINITE);
        else
            warning("Failed to create the keyboard thread.");
        QCoreApplication::instance()->installNativeEventFilter(this);
    }

    ~WindowsInput() override
    {
        QCoreApplication::instance()->removeNativeEventFilter(this);
        if (thread) {
            PostThreadMessage(threadId, WM_QUIT, 0, 0);
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
        CloseHandle(ready);
        current = nullptr;
    }

    Key  key(const QKeyEvent *) override { return {}; }
    bool sendsKey(const QKeyEvent *) const override { return thread != nullptr; }
    void takeSystemKeys(QWindow *, bool take) override { systemKeys = take; }

    void watch(QWindow *window) override
    {
        /* The first is the machine's own window, which hears of the drives */
        if (!mainWindow)
            mainWindow = window;
    }

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *) override
    {
        if (eventType != "windows_generic_MSG")
            return false;
        const MSG *msg = static_cast<MSG *>(message);
        switch (msg->message) {
            case WM_INPUT:
                if (hasKeyboard())
                    rawInput(reinterpret_cast<HRAWINPUT>(msg->lParam));
                return true;
            case WM_SYSKEYDOWN:
                /* Alt+F4 is the machine's while it takes the desktop's keys */
                return (msg->wParam == VK_F4) && systemKeys && hasKeyboard();
            case WM_DEVICECHANGE:
                if (mainWindow && (msg->hwnd == reinterpret_cast<HWND>(mainWindow->winId())))
                    deviceChanged(msg->wParam, msg->lParam);
                return false;
            default:
                return false;
        }
    }

private:
    /* The keyboard thread: Windows calls a low-level hook from the message
       loop of the thread that set it, and sends raw input to a window */
    static DWORD WINAPI readKeys(LPVOID param)
    {
        auto *self = static_cast<WindowsInput *>(param);
        MSG   msg;
        /* The thread's message queue, before anyone posts to it */
        PeekMessage(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

        HWND   sink = nullptr;
        HHOOK  hook = nullptr;
        if (hook_enabled)
            hook = SetWindowsHookEx(WH_KEYBOARD_LL, hookProc, GetModuleHandle(nullptr), 0);
        else {
            sink = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
            /* Even with another window in front: hasKeyboard decides */
            RAWINPUTDEVICE keyboard = { 0x01, 0x06, RIDEV_NOHOTKEYS | RIDEV_INPUTSINK, sink };
            RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
        }
        SetEvent(self->ready);

        while (GetMessage(&msg, nullptr, 0, 0) > 0) {
            if ((msg.message == WM_INPUT) && (msg.hwnd == sink) && self->hasKeyboard())
                self->rawInput(reinterpret_cast<HRAWINPUT>(msg.lParam));
            /* Its window procedure lets Windows clean up after WM_INPUT */
            DispatchMessage(&msg);
        }

        if (hook)
            UnhookWindowsHookEx(hook);
        if (sink) {
            RAWINPUTDEVICE keyboard = { 0x01, 0x06, RIDEV_REMOVE, nullptr };
            RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
            DestroyWindow(sink);
        }
        return 0;
    }

    static LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam)
    {
        WindowsInput *self = current;
        if (is_quit || !self || (code != HC_ACTION) || !self->hasKeyboard())
            return CallNextHookEx(nullptr, code, wParam, lParam);
        return self->hooked(code, wParam, *reinterpret_cast<KBDLLHOOKSTRUCT *>(lParam), lParam);
    }

    /* Every key to the guest; the desktop's shortcuts and the media keys
       held back from this computer as the app says */
    LRESULT hooked(int code, WPARAM wParam, KBDLLHOOKSTRUCT &key, LPARAM lParam)
    {
        const bool up = key.flags & LLKHF_UP;

        if (key.scanCode == 0) {
            const MediaKey *media = mediaKey(key.vkCode);
            const LRESULT   ret   = (media && inhibit_multimedia_keys) ? TRUE : CallNextHookEx(nullptr, code, wParam, lParam);
            if (media)
                sendKey(media->code, up, 1, 0);
            return ret;
        }

        const bool    ctrlDown = GetAsyncKeyState(VK_CONTROL) < 0;
        const bool    held     = (systemKeys && desktopShortcut(key, ctrlDown)) || (inhibit_multimedia_keys && mediaKey(key.vkCode));
        const LRESULT ret      = held ? TRUE : CallNextHookEx(nullptr, code, wParam, lParam);

        if (key.scanCode == 0x45) {
            if ((key.flags & LLKHF_EXTENDED) && ((key.vkCode == VK_NUMLOCK) || (key.vkCode == VK_PAUSE)))
                /* Num Lock */
                key.flags &= ~LLKHF_EXTENDED;
            else if (!(key.flags & LLKHF_EXTENDED) && (key.vkCode == VK_PAUSE)) {
                /* Pause is E1 1D 45 */
                sendKey(0xe1, 0, 0, 0);
                sendKey(0x1d, up, 0, 0);
            }
        } else if (!fakeShift && (key.scanCode == 0x36))
            /* A real right Shift */
            key.flags &= ~LLKHF_EXTENDED;

        if (key.scanCode == 0x236)
            fakeShift = true;
        else if (fakeShift && (key.scanCode == 0x36))
            fakeShift = false;

        if ((key.scanCode == 0xf1) || (key.scanCode == 0xf2))
            /* Hanja and Han/Eng: no extended flag */
            sendKey(key.scanCode, up, 0, 0);
        else
            sendKey(key.scanCode, up, key.flags & LLKHF_EXTENDED, 0);
        return ret;
    }

    void rawInput(HRAWINPUT input)
    {
        UINT size = 0;
        GetRawInputData(input, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
        std::vector<BYTE> data(size);
        if (GetRawInputData(input, RID_INPUT, data.data(), &size, sizeof(RAWINPUTHEADER)) != size)
            return;
        auto *raw = reinterpret_cast<PRAWINPUT>(data.data());
        switch (raw->header.dwType) {
            case RIM_TYPEKEYBOARD:
                rawKeyboard(raw->data.keyboard);
                break;
            case RIM_TYPEHID:
                win_joystick_handle(raw);
                break;
            default:
                break;
        }
    }

    /* The hook procedure has no context of its own */
    static inline WindowsInput *current = nullptr;

    std::function<bool()> hasKeyboard;
    HANDLE                thread   = nullptr;
    DWORD                 threadId = 0;
    HANDLE                ready    = nullptr;
    QPointer<QWindow>     mainWindow;
    std::atomic_bool      systemKeys { false };
    /* The right Shift Windows sends around keypad keys with Num Lock on;
       the keyboard thread's own */
    bool fakeShift = false;
};

/* The mouse's raw movement, buttons and wheel, read on a thread of its own
   while captured; the pointer stays hidden on the guest's screen, kept off
   the window's bars and edges, whose clicks would be the window's */
class RawInputGrab final : public PointerGrab {
public:
    RawInputGrab()
    {
        doneEvent  = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        readyEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        if (!doneEvent || !readyEvent) {
            warning("Failed to create RawInput events.");
            return;
        }
        thread = CreateThread(nullptr, 0, run, this, 0, nullptr);
        if (thread) {
            HANDLE handles[2] = { readyEvent, thread };
            WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        } else
            warning("Failed to create RawInput thread.");
    }

    ~RawInputGrab() override
    {
        release();
        done = true;
        if (doneEvent)
            SetEvent(doneEvent);
        if (thread) {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
        if (doneEvent)
            CloseHandle(doneEvent);
        if (readyEvent)
            CloseHandle(readyEvent);
        free(buffer);
    }

    void capture(QWindow *window, const QRect &screen) override
    {
        held = window;
        clip(screen);
    }

    void release() override
    {
        ClipCursor(nullptr);
        held = nullptr;
    }

    /* The raw input is the movement; the window's own moves only keep the
       clip on a screen that moved or grew */
    bool moved(QWindow *, const QRect &screen, const QPoint &) override
    {
        clip(screen);
        return true;
    }

    void left(QWindow *, const QRect &screen) override { clip(screen); }
    bool takesButtons() const override { return true; }

private:
    /* The screen in Windows' pixels, from the window's client area, which
       Qt's window coordinates start at */
    void clip(const QRect &screen)
    {
        POINT origin { 0, 0 };
        if (!held || !ClientToScreen(reinterpret_cast<HWND>(held->winId()), &origin))
            return;
        const QRect native = QRectF(QPointF(screen.topLeft()) * held->devicePixelRatio(), QSizeF(screen.size()) * held->devicePixelRatio()).toRect();
        const RECT  rect { origin.x + native.left(), origin.y + native.top(), origin.x + native.left() + native.width(), origin.y + native.top() + native.height() };
        ClipCursor(&rect);
    }

    static DWORD WINAPI run(void *param)
    {
        auto          *self  = static_cast<RawInputGrab *>(param);
        RAWINPUTDEVICE mouse = { 0x01, 0x02, 0, nullptr };
        HWND           sink  = CreateWindowEx(0, TEXT("Message"), nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        if (!sink)
            return 0;
        mouse.hwndTarget = sink;
        if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) {
            DestroyWindow(sink);
            return 0;
        }
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        SetEvent(self->readyEvent);

        while (!self->done) {
            if (MsgWaitForMultipleObjects(1, &self->doneEvent, FALSE, INFINITE, QS_RAWINPUT) != (WAIT_OBJECT_0 + 1))
                break;
            /* So the wait waits again */
            (void) GetQueueStatus(QS_RAWINPUT);
            self->poll();
        }

        mouse.dwFlags |= RIDEV_REMOVE;
        mouse.hwndTarget = nullptr;
        RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
        DestroyWindow(sink);
        return 0;
    }

    void poll()
    {
        if (!offset) {
            BOOL wow64 = FALSE;
            offset     = sizeof(RAWINPUTHEADER);
            /* A 32-bit process on 64-bit Windows gets 64-bit headers */
            if (IsWow64Process(GetCurrentProcess(), &wow64) && wow64)
                offset += 8;
        }

        auto *input = reinterpret_cast<RAWINPUT *>(buffer);
        UINT  total = 0;
        for (;;) {
            UINT       size  = UINT(bufferSize - (reinterpret_cast<BYTE *>(input) - buffer));
            const UINT count = GetRawInputBuffer(input, &size, sizeof(RAWINPUTHEADER));
            if ((count == 0) || (count == UINT(-1))) {
                if (!buffer || ((count == UINT(-1)) && (GetLastError() == ERROR_INSUFFICIENT_BUFFER))) {
                    /* Room for two more 64-bit mouse packets */
                    constexpr size_t step  = 96;
                    auto            *grown = static_cast<BYTE *>(realloc(buffer, bufferSize + step));
                    if (!grown)
                        break;
                    input  = reinterpret_cast<RAWINPUT *>(grown + (reinterpret_cast<BYTE *>(input) - buffer));
                    buffer = grown;
                    bufferSize += step;
                } else
                    break;
            } else {
                total += count;
                for (UINT i = 0; i < count; ++i)
                    input = NEXTRAWINPUTBLOCK(input);
            }
        }

        input = reinterpret_cast<RAWINPUT *>(buffer);
        for (UINT i = 0; i < total; ++i, input = NEXTRAWINPUTBLOCK(input)) {
            if ((input->header.dwType == RIM_TYPEMOUSE) && mouse_capture)
                mouseMoved(*reinterpret_cast<RAWMOUSE *>(reinterpret_cast<BYTE *>(input) + offset));
        }
    }

    void mouseMoved(const RAWMOUSE &state)
    {
        /* Each button's flag pair: down sets its bit, up clears it */
        static constexpr struct {
            USHORT down;
            USHORT up;
            int    bit;
        } buttonFlags[] = {
            { RI_MOUSE_LEFT_BUTTON_DOWN,   RI_MOUSE_LEFT_BUTTON_UP,   1  },
            { RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, 4  },
            { RI_MOUSE_RIGHT_BUTTON_DOWN,  RI_MOUSE_RIGHT_BUTTON_UP,  2  },
            { RI_MOUSE_BUTTON_4_DOWN,      RI_MOUSE_BUTTON_4_UP,      8  },
            { RI_MOUSE_BUTTON_5_DOWN,      RI_MOUSE_BUTTON_5_UP,      16 },
        };

        int buttons = mouse_get_buttons_ex();
        for (const auto &flags : buttonFlags) {
            if (state.usButtonFlags & flags.down)
                buttons |= flags.bit;
            else if (state.usButtonFlags & flags.up)
                buttons &= ~flags.bit;
        }
        mouse_set_buttons_ex(buttons);

        if (state.usButtonFlags & RI_MOUSE_WHEEL)
            mouse_set_z(SHORT(state.usButtonData));
        if (state.usButtonFlags & RI_MOUSE_HWHEEL)
            mouse_set_w(SHORT(state.usButtonData));

        int dx;
        int dy;
        if (state.usFlags & MOUSE_MOVE_ABSOLUTE) {
            /* An absolute mouse, such as over RDP or VNC */
            dx        = (state.lLastX - absoluteX) / 25;
            dy        = (state.lLastY - absoluteY) / 25;
            absoluteX = state.lLastX;
            absoluteY = state.lLastY;
        } else {
            dx = state.lLastX;
            dy = state.lLastY;
        }
        mouse_scale(dx, dy);
    }

    HANDLE            doneEvent  = nullptr;
    HANDLE            readyEvent = nullptr;
    HANDLE            thread     = nullptr;
    std::atomic_bool  done { false };
    BYTE             *buffer     = nullptr;
    size_t            bufferSize = 0;
    size_t            offset     = 0;
    LONG              absoluteX  = 0;
    LONG              absoluteY  = 0;
    QPointer<QWindow> held;
};

}

std::unique_ptr<HostInput>
HostInput::make(const Guest &guest)
{
    return std::make_unique<WindowsInput>(guest.hasKeyboard);
}

std::unique_ptr<PointerGrab>
makeRawInputGrab()
{
    return std::make_unique<RawInputGrab>();
}
