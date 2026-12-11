/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys on macOS, read from the keyboards on a thread
 *          of their own; see qt_machine_mackeys.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_mackeys.hpp"

#include <chrono>
#include <utility>

#import <AppKit/AppKit.h>
#include <IOKit/hid/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDLib.h>

#include "cocoa_keyboard.hpp"
#include "qt_machine_hidkeys.hpp"

namespace {

int64_t
nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/* How long the thread waits at most, in seconds, so it sees that it
   should stop */
constexpr double longestWait = 0.1;

constexpr uint32_t keyboardPage = 0x07;
constexpr uint32_t leftCommand  = 0xe3;
constexpr uint32_t rightCommand = 0xe7;
/* The keys the window sends: see leftToWindow */
constexpr uint32_t isoSectionUsage = 0x64;
constexpr uint32_t graveUsage      = 0x35;

/* Devices of the generic desktop page with this usage */
CFDictionaryRef
devices(int usage)
{
    const int   page     = 0x01;
    CFNumberRef values[] = { CFNumberCreate(nullptr, kCFNumberIntType, &page), CFNumberCreate(nullptr, kCFNumberIntType, &usage) };
    const void *keys[]   = { CFSTR(kIOHIDDeviceUsagePageKey), CFSTR(kIOHIDDeviceUsageKey) };
    CFDictionaryRef match = CFDictionaryCreate(nullptr, keys, reinterpret_cast<const void **>(values), 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFRelease(values[0]);
    CFRelease(values[1]);
    return match;
}

void
hidValue(void *context, IOReturn, void *, IOHIDValueRef value)
{
    IOHIDElementRef element = IOHIDValueGetElement(value);
    static_cast<MacKeys *>(context)->hidKey(IOHIDElementGetUsagePage(element), IOHIDElementGetUsage(element),
                                            IOHIDValueGetIntegerValue(value) != 0);
}

}

MacKeys::MacKeys(KeyFeed &feed, std::function<bool()> hasKeyboard)
    : feed(feed)
    , hasKeyboard(std::move(hasKeyboard))
{
}

MacKeys::~MacKeys()
{
    done = true;
    if (thread.joinable())
        thread.join();
    if (manager) {
        IOHIDManagerClose(static_cast<IOHIDManagerRef>(manager), kIOHIDOptionsTypeNone);
        CFRelease(manager);
    }
}

bool
MacKeys::start()
{
    /* The system's prompt comes the first time only; a grant takes effect
       from the next start */
    if ((IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) != kIOHIDAccessTypeGranted)
        && !IOHIDRequestAccess(kIOHIDRequestTypeListenEvent))
        return false;

    IOHIDManagerRef hid = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hid)
        return false;
    CFDictionaryRef keyboards = devices(0x06);
    CFDictionaryRef keypads   = devices(0x07);
    const void     *both[]    = { keyboards, keypads };
    CFArrayRef      matching  = CFArrayCreate(nullptr, both, 2, &kCFTypeArrayCallBacks);
    IOHIDManagerSetDeviceMatchingMultiple(hid, matching);
    CFRelease(matching);
    CFRelease(keypads);
    CFRelease(keyboards);
    IOHIDManagerRegisterInputValueCallback(hid, hidValue, this);
    if (IOHIDManagerOpen(hid, kIOHIDOptionsTypeNone) != kIOReturnSuccess) {
        CFRelease(hid);
        return false;
    }

    /* The keys the window would repeat repeat at the same rate */
    feed.setRepeat(int([NSEvent keyRepeatDelay] * 1000), int([NSEvent keyRepeatInterval] * 1000));
    manager = hid;
    thread  = std::thread([this] { run(); });
    return true;
}

bool
MacKeys::leftToWindow(uint32_t virtualKey)
{
    /* kVK_ISO_Section and kVK_ANSI_Grave */
    return (virtualKey == 0x0a) || (virtualKey == 0x32);
}

void
MacKeys::hidKey(uint32_t page, uint32_t usage, bool down)
{
    if (((page == HidKeys::appleTopCasePage) || (page == HidKeys::appleKeyboardPage)) && (usage == HidKeys::appleFn)) {
        fn = down;
        return;
    }
    if ((page != keyboardPage) || (usage >= held.size()) || (usage == isoSectionUsage) || (usage == graveUsage)
        || (held[usage] == down))
        return;
    held[usage] = down;

    uint16_t code = sentAs[usage];
    if (down) {
        int key = HidKeys::macKey(fn ? HidKeys::withFn(usage) : usage);
        /* Command with forward Delete is Insert, as in the window */
        if ((key == nvk_Delete) && (held[leftCommand] || held[rightCommand]))
            key = nvk_Insert;
        code          = ((key >= 0) && (size_t(key) < cocoa_keycodes.size())) ? cocoa_keycodes[key] : 0;
        sentAs[usage] = code;
    }
    feed.key(down, code, hasKeyboard(), nowMs());
}

void
MacKeys::run()
{
    auto *hid = static_cast<IOHIDManagerRef>(manager);
    IOHIDManagerScheduleWithRunLoop(hid, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);

    while (!done) {
        const int64_t repeat = feed.tick(hasKeyboard(), nowMs());
        const double  wait   = ((repeat < 0) || (repeat > longestWait * 1000)) ? longestWait : (repeat / 1000.0);
        /* Back after each key, for its repeat */
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, wait, true);
    }

    IOHIDManagerUnscheduleFromRunLoop(hid, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
}
