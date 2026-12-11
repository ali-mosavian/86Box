/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys in an X11 session, read on a thread of their
 *          own; see qt_machine_x11keys.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_x11keys.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include <poll.h>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>

namespace {

int64_t
nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/* How long the thread waits at most, so it sees that it should stop */
constexpr int longestWait = 100;

}

X11Keys::X11Keys(KeyFeed &feed, std::function<bool()> hasKeyboard)
    : feed(feed)
    , hasKeyboard(std::move(hasKeyboard))
{
}

X11Keys::~X11Keys()
{
    done = true;
    if (thread.joinable())
        thread.join();
    if (display)
        XCloseDisplay(static_cast<Display *>(display));
}

bool
X11Keys::start(const Codes &table)
{
    Display *connection = XOpenDisplay(nullptr);
    if (!connection)
        return false;

    /* Raw events come while another client grabs the keyboard from 2.1 on */
    int event;
    int error;
    int major = 2;
    int minor = 1;
    if (!XQueryExtension(connection, "XInputExtension", &opcode, &event, &error)
        || (XIQueryVersion(connection, &major, &minor) != Success) || (major < 2) || ((major == 2) && (minor < 1))) {
        XCloseDisplay(connection);
        return false;
    }

    /* The server's own repeat rate for the repeats raw events don't have */
    unsigned int delay    = 0;
    unsigned int interval = 0;
    if (XkbGetAutoRepeatRate(connection, XkbUseCoreKbd, &delay, &interval))
        feed.setRepeat(int(delay), int(interval));

    unsigned char bits[XIMaskLen(XI_LASTEVENT)] = {};
    XISetMask(bits, XI_RawKeyPress);
    XISetMask(bits, XI_RawKeyRelease);
    XIEventMask mask { XIAllMasterDevices, int(sizeof(bits)), bits };
    XISelectEvents(connection, DefaultRootWindow(connection), &mask, 1);
    XFlush(connection);

    codes   = table;
    display = connection;
    thread  = std::thread([this] { run(); });
    return true;
}

void
X11Keys::run()
{
    auto  *connection = static_cast<Display *>(display);
    pollfd events { ConnectionNumber(connection), POLLIN, 0 };

    while (!done) {
        while (XPending(connection)) {
            XEvent next;
            XNextEvent(connection, &next);
            XGenericEventCookie *cookie = &next.xcookie;
            if ((cookie->type != GenericEvent) || (cookie->extension != opcode) || !XGetEventData(connection, cookie))
                continue;
            if ((cookie->evtype == XI_RawKeyPress) || (cookie->evtype == XI_RawKeyRelease)) {
                const auto *raw = static_cast<const XIRawEvent *>(cookie->data);
                feed.key(cookie->evtype == XI_RawKeyPress, codes[raw->detail & 0xff], hasKeyboard(), nowMs());
            }
            XFreeEventData(connection, cookie);
        }
        const int64_t repeat = feed.tick(hasKeyboard(), nowMs());
        poll(&events, 1, (repeat < 0) ? longestWait : int(std::min<int64_t>(repeat, longestWait)));
    }
}
