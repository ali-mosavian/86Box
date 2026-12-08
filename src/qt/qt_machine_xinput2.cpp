/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The XInput 2 pointer grab for the Qt Quick machine window: a
 *          thread reads the mouse's raw movement while the guest has it
 *          and keeps the pointer in the middle of the window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_pointer.hpp"

#include <QCursor>
#include <QDebug>
#include <QThread>
#include <QWindow>

#include <atomic>
#include <cstring>

#include <poll.h>

extern "C" {
#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>

#include <86box/86box.h>
#include <86box/mouse.h>
#include <86box/plat.h>
}

namespace {

/* The valuators an event carries, by axis. Based on SDL2. */
void
readValuators(const double *values, const unsigned char *mask, int maskLength, double *axes, int axisCount)
{
    const int top = qMin(maskLength * 8, 16);
    std::memset(axes, 0, axisCount * sizeof(axes[0]));
    for (int i = 0, axis = 0; (i < top) && (axis < axisCount); ++i, ++axis) {
        if (XIMaskIsSet(mask, i))
            axes[axis] = *values++;
    }
}

/* The XTEST pointer of a VNC server reports absolute positions though its
   axes say relative; it is found so its movement is taken as absolute.
   TigerVNC moves its own pointer instead; Steam Input on SteamOS uses XTEST
   as meant. */
int
xtestPointer(const XIDeviceInfo *devices, int count)
{
    for (int i = 0; i < count; ++i) {
        if ((devices[i].use == XISlavePointer) && !std::strcmp(devices[i].name, "TigerVNC pointer"))
            return devices[i].deviceid;
    }
    for (int i = 0; i < count; ++i) {
        if ((devices[i].use == XISlavePointer) && !std::strncmp(devices[i].name, "Valve Software Steam Deck", 25))
            return -1;
    }
    for (int i = 0; i < count; ++i) {
        if ((devices[i].use == XISlavePointer) && !std::strcmp(devices[i].name, "Virtual core XTEST pointer"))
            return devices[i].deviceid;
    }
    return -1;
}

const XIDeviceInfo *
findDevice(const XIDeviceInfo *devices, int count, int id)
{
    for (int i = 0; i < count; ++i) {
        if (devices[i].deviceid == id)
            return &devices[i];
    }
    return nullptr;
}

class XInput2Grab final : public PointerGrab {
public:
    XInput2Grab()
    {
        display = XOpenDisplay(nullptr);
        if (!display) {
            qWarning() << "XInput 2: cannot open the X display";
            return;
        }
        int event = 0;
        int error = 0;
        int major = 2;
        int minor = 1;
        if (!XQueryExtension(display, "XInputExtension", &opcode, &event, &error)
            || (XIQueryVersion(display, &major, &minor) != Success)) {
            qWarning() << "XInput 2: the X server lacks it";
            return;
        }
        reader = QThread::create([this] { read(); });
        reader->start();
    }

    ~XInput2Grab() override
    {
        stopping = true;
        if (reader) {
            reader->wait();
            delete reader;
        }
        if (display)
            XCloseDisplay(display);
    }

    void capture(QWindow *window, const QRect &screen) override
    {
        window->setMouseGrabEnabled(true);
        held = window;
        follow(window, screen);
    }

    void release() override
    {
        if (held)
            held->setMouseGrabEnabled(false);
        held = nullptr;
    }

    bool moved(QWindow *window, const QRect &screen, const QPoint &) override
    {
        follow(window, screen);
        QCursor::setPos(window->screen(), QPoint(middleX, middleY));
        return true;
    }

    void left(QWindow *window, const QRect &screen) override
    {
        follow(window, screen);
        QCursor::setPos(window->screen(), QPoint(middleX, middleY));
    }

private:
    /* Where the reader keeps the pointer: the middle of the guest's screen
       in the window, which moves with the window */
    void follow(QWindow *window, const QRect &screen)
    {
        const QPoint middle = window->mapToGlobal(screen.center());
        middleX             = middle.x();
        middleY             = middle.y();
        target              = window->winId();
    }

    /* Takes one motion event's movement to the guest's mouse */
    void move(const XIRawEvent *raw, const double *axes, XIDeviceInfo *&devices, int &count, int &xtest)
    {
        const XIDeviceInfo *device = findDevice(devices, count, raw->deviceid);
        if (!device) {
            /* A queued event may name a device that came after the list */
            if (devices)
                XIFreeDeviceInfo(devices);
            count   = 0;
            devices = XIQueryDevice(display, XIAllDevices, &count);
            if (!devices)
                count = 0;
            xtest  = xtestPointer(devices, count);
            device = findDevice(devices, count, raw->deviceid);
        }
        if (!device)
            return;

        int axis = 0;
        for (int i = 0; (i < device->num_classes) && (axis < 2); ++i) {
            const auto *valuator = reinterpret_cast<const XIValuatorClassInfo *>(device->classes[i]);
            if (valuator->type != XIValuatorClass)
                continue;
            if ((valuator->mode == XIModeRelative) && (raw->sourceid != xtest)) {
                if (axis == 0)
                    mouse_scale_x(axes[axis]);
                else
                    mouse_scale_y(axes[axis]);
            } else {
                /* An absolute axis, or XTEST's, whose values are pixels:
                   the change since the last one is the movement */
                const int    screen = XDefaultScreen(display);
                const double span   = axis == 0 ? XDisplayWidth(display, screen) : XDisplayHeight(display, screen);
                double       at     = axes[axis];
                if (valuator->mode != XIModeRelative) {
                    double step = (valuator->max - valuator->min) / span;
                    if (step <= 0)
                        step = 1;
                    at = (axes[axis] - valuator->min) / step;
                }
                std::atomic<double> &last = axis == 0 ? lastX : lastY;
                if (last != 0) {
                    if (axis == 0)
                        mouse_scale_x(at - last);
                    else
                        mouse_scale_y(at - last);
                }
                last = at;
            }
            previous[axis] = axes[axis];
            ++axis;
        }
        previousTime = raw->time;
    }

    /* Puts the pointer back in the middle of the window */
    void centre(Window &cachedWindow, Window &cachedRoot)
    {
        const Window window = Window(target.load());
        if (!window)
            return;
        /* A window can't change its root; a window on another screen has
           another ID */
        if ((window != cachedWindow) || (cachedRoot == None)) {
            XWindowAttributes attributes {};
            cachedWindow = window;
            cachedRoot   = XGetWindowAttributes(display, window, &attributes) ? attributes.root : None;
        }
        if (cachedRoot != None) {
            XWarpPointer(display, cachedRoot, cachedRoot, 0, 0, 0, 0, middleX, middleY);
            XFlush(display);
        }
    }

    void read()
    {
        unsigned char motion[XIMaskLen(XI_LASTEVENT)] {};
        unsigned char change[XIMaskLen(XI_LASTEVENT)] {};
        XISetMask(motion, XI_RawMotion);
        XISetMask(motion, XI_Motion);
        XISetMask(change, XI_DeviceChanged);
        XISetMask(change, XI_HierarchyChanged);
        XIEventMask masks[] = {
            { XIAllMasterDevices, sizeof(motion), motion },
            { XIAllDevices,       sizeof(change), change },
        };
        XISelectEvents(display, DefaultRootWindow(display), masks, 2);
        XSync(display, False);

        XIDeviceInfo *devices      = nullptr;
        int           count        = 0;
        int           xtest        = -1;
        Window        cachedWindow = None;
        Window        cachedRoot   = None;

        while (!stopping) {
            /* Wakes now and then to see whether to stop */
            if (!XPending(display)) {
                pollfd connection { ConnectionNumber(display), POLLIN, 0 };
                poll(&connection, 1, 100);
                continue;
            }

            XEvent event;
            XNextEvent(display, &event);
            XGenericEventCookie *cookie = &event.xcookie;
            if (!XGetEventData(display, cookie))
                continue;
            if ((cookie->type == GenericEvent) && (cookie->extension == opcode)) {
                switch (cookie->evtype) {
                    case XI_Motion:
                    case XI_RawMotion:
                        if (mouse_capture) {
                            /* XIDeviceEvent and XIRawEvent keep the device
                               at the same place */
                            const auto *raw     = static_cast<const XIRawEvent *>(cookie->data);
                            double      axes[2] = {};
                            if (cookie->evtype == XI_Motion) {
                                const auto *device = static_cast<const XIDeviceEvent *>(cookie->data);
                                readValuators(device->valuators.values, device->valuators.mask, device->valuators.mask_len, axes, 2);
                            } else
                                readValuators(raw->raw_values, raw->valuators.mask, raw->valuators.mask_len, axes, 2);

                            /* Duplicates come too */
                            if ((raw->time != previousTime) || (axes[0] != previous[0]) || (axes[1] != previous[1])) {
                                move(raw, axes, devices, count, xtest);
                                centre(cachedWindow, cachedRoot);
                            }
                        }
                        break;

                    case XI_DeviceChanged:
                    case XI_HierarchyChanged:
                        /* Read again on the next movement */
                        if (devices)
                            XIFreeDeviceInfo(devices);
                        devices = nullptr;
                        count   = 0;
                        xtest   = -1;
                        break;

                    default:
                        break;
                }
            }
            XFreeEventData(display, cookie);
        }
        if (devices)
            XIFreeDeviceInfo(devices);
    }

    Display            *display = nullptr;
    int                 opcode  = 0;
    QThread            *reader  = nullptr;
    std::atomic<bool>   stopping { false };
    std::atomic<WId>    target { 0 };
    std::atomic<int>    middleX { 0 };
    std::atomic<int>    middleY { 0 };
    std::atomic<double> lastX { 0 };
    std::atomic<double> lastY { 0 };
    double              previous[2]  = {};
    Time                previousTime = 0;
    QWindow            *held         = nullptr;
};

}

std::unique_ptr<PointerGrab>
makeXInput2Grab()
{
    return std::make_unique<XInput2Grab>();
}
